/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "scenerenderer.h"

#include "../uicore/depthsort.h"

#include <rhi/qrhi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

// defined in the generated shaders_embed.cpp (shaders/embed_shaders.py)
QShader burrtoolsShader(const char * name);

namespace {

  // uniform blocks, std140; must match the shaders
  struct MeshUniforms {
    float mvp[16];
    float modelView[16];
    float light[4];
    float dim[4];
    float outline[4];
    float misc[4];
    float proj[16];
  };
  static_assert(sizeof(MeshUniforms) == 256);

  /* the face outline of the flat voxel style (C06, the mock: a 1 dp stroke
   * centred on each side). Each face draws its own half, so a side shared by
   * two faces gets both halves; dashes as the mock's 3/3. */
  constexpr float kOutlineHalfWidthDp = 0.6f;
  constexpr float kOutlineDashDp = 3.0f;

  /* For the nearest translucent surface only, the translucent voxels are
   * drawn twice: depth only, then colour where the depth is still the same.
   * The second pass is pulled this much (in clip-space depth, times w)
   * toward the viewer, so a driver that computes the position a hair
   * differently in the two pipelines cannot make the colour fail its own
   * depth -- which shows as stray lines. */
  constexpr float kTranslucentBias = 2e-6f;

  constexpr float kLinearOverlayScale = 0.4f;
  /* a ghost where voxels hide it: this much of its strength, so a cell
   * inside the shape still shows where it is */
  constexpr float kGhostHidden = 0.35f;

  /* The scene targets grow in steps of this many pixels and are kept while
   * the view still fits in them, so resizing the window does not make the
   * (multisampled, half-float) targets anew for every pixel of the drag. */
  constexpr int kTargetStep = 64;

  QSize roundedUp(QSize s) {
    auto up = [](int v) { return std::max(kTargetStep, (v + kTargetStep - 1) / kTargetStep * kTargetStep); };
    return QSize(up(s.width()), up(s.height()));
  }

  qint64 area(QSize s) {
    return qint64(s.width()) * s.height();
  }

  struct LineUniforms {
    float mvp[16];
    float viewport[4];
    float proj[16];
    float modelView[16];
  };
  static_assert(sizeof(LineUniforms) == 208);

  struct CompositeUniforms {
    float target[4];
  };
  static_assert(sizeof(CompositeUniforms) == 16);

  struct LineVertex {
    float p0[3] {};
    float p1[3] {};
    float corner[2] {};
    btui::Rgba8 color;
    float style[4] {};
    float offset[3] {};
    float shift[2] {};            // pixels on the view after the projection (LineSeg::shift, in dp there)
  };
  static_assert(sizeof(LineVertex) == 72);

  constexpr int kMeshStride = sizeof(btui::MeshVertex);

  /* The key each triangle is sorted by, back to front: the centre of its
   * face -- the run of triangles of one voxel facing one way, a fan and the
   * Classic style's variable marker over it -- so a face's triangles stay
   * together in the mesh's order, the marker after its face. Each
   * triangle's own centre would put one of a face's triangles in front of
   * the marker as often as not, and hide half of it. */
  void faceCentres(const std::vector<btui::MeshVertex> & t, std::vector<btui::Vec3> & out) {
    auto centre = [&](size_t i) {
      return btui::Vec3{ t[i].pos[0] + t[i + 1].pos[0] + t[i + 2].pos[0], t[i].pos[1] + t[i + 1].pos[1] + t[i + 2].pos[1],
                         t[i].pos[2] + t[i + 1].pos[2] + t[i + 2].pos[2] } * (1.0f / 3.0f);
    };
    auto sameFace = [&](size_t a, size_t b) {
      for (int k = 0; k < 3; k++)
        if (t[a].cell[k] != t[b].cell[k] || t[a].normal[k] != t[b].normal[k])
          return false;
      return true;
    };
    for (size_t i = 0; i + 2 < t.size();) {
      size_t end = i + 3;
      while (end + 2 < t.size() && sameFace(i, end))
        end += 3;
      btui::Vec3 c{ 0, 0, 0 };
      for (size_t j = i; j < end; j += 3)
        c = c + centre(j);
      c = c * (3.0f / float(end - i));
      for (size_t j = i; j < end; j += 3)
        out.push_back(c);
      i = end;
    }
  }

  // the spec's light direction, in view space (C13; the mock uses it for the scene too)
  constexpr const float (&kLight)[3] = btui::kSceneLight;

  void copyMat(float * dst, const btui::Mat4 & m) {
    std::memcpy(dst, m.m.data(), 16 * sizeof(float));
  }

  btui::Mat4 fromQt(const QMatrix4x4 & q) {
    btui::Mat4 m;
    std::memcpy(m.m.data(), q.constData(), 16 * sizeof(float));
    return m;
  }

  float toLinear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
  }

  /* a dynamic vertex buffer that grows to fit */
  struct GrowBuffer {
    std::unique_ptr<QRhiBuffer> buf;
    quint32 capacity = 0;

    void ensure(QRhi * rhi, quint32 bytes, QRhiBuffer::Type type, QRhiBuffer::UsageFlags usage) {
      if (buf && capacity >= bytes)
        return;
      capacity = std::max<quint32>(bytes, 4096);
      buf.reset(rhi->newBuffer(type, usage, capacity));
      buf->create();
    }
  };
}

struct SceneRenderer::Impl {
  QRhi * rhi = nullptr;
  QRhiRenderPassDescriptor * outRp = nullptr;   // the caller's targets
  int wantedSamples = 1;

  /* The scene's own target: linear-light RGBA16F where the device renders
   * to it (else RGBA8, blended as stored), multisampled into a renderbuffer
   * and resolved into sceneTex, which the composite pass reads. */
  bool linear = false;
  int samples = 1;                               // what the target got
  QSize sceneSize;                               // the targets' size, at least the view's
  std::unique_ptr<QRhiTexture> sceneTex;
  std::unique_ptr<QRhiRenderBuffer> sceneMsaa;
  std::unique_ptr<QRhiRenderBuffer> sceneDepth;
  std::unique_ptr<QRhiTextureRenderTarget> sceneRt;
  std::unique_ptr<QRhiRenderPassDescriptor> sceneRp;

  std::unique_ptr<QRhiBuffer> meshUbo, translucentUbo, overlayUbo, ghostUbo, ghostHiddenUbo, lineUbo, lineCoreUbo,
                              compositeUbo;
  std::unique_ptr<QRhiShaderResourceBindings> meshSrb, translucentSrb, overlaySrb, ghostSrb, ghostHiddenSrb, lineSrb,
                                              lineCoreSrb, compositeSrb;
  std::unique_ptr<QRhiSampler> sampler;
  std::unique_ptr<QRhiBuffer> triangle;          // the composite pass's one big triangle
  bool triangleUploaded = false;

  std::unique_ptr<QRhiGraphicsPipeline> opaque, opaqueBothSides, depthOnly, translucent, layered, xray, overlay, lines,
                                        linesFirst, composite, layeredBothSides, ghost, ghostHidden, linesHidden,
                                        layeredDepth, layeredDepthBothSides;
  QRhiRenderPassDescriptor * compositeRp = nullptr;   // what `composite` was made for

  // the mesh, uploaded once per mesh object and revision: revisions alone
  // repeat between controllers. Held, so its address is not reused.
  std::unique_ptr<QRhiBuffer> meshVbuf;
  quint64 meshRev = ~quint64(0);
  std::shared_ptr<const btui::ShapeMesh> meshUploaded;
  quint32 opaqueCount = 0, translucentCount = 0;

  /* every translucent layer, farthest first: the triangles' centres, and
   * their indices sorted by view depth for the view they were sorted for.
   * The sorter and the index list keep their storage, so an orbit -- a sort
   * per frame -- allocates nothing. */
  std::vector<btui::Vec3> translucentCentres;
  /* While Dim other layers is on, every triangle is drawn that way (the
   * dimmed ones are see-through): the opaque triangles' centres, then the
   * translucent ones', in the mesh's order. Where the translucent voxels
   * show only their nearest surface (SceneFrame::translucentLayers off),
   * only the opaque triangles go that way, and allCentres holds theirs. */
  std::vector<btui::Vec3> allCentres;
  bool allCentresOpaqueOnly = false;
  enum class Sorted { Translucent, All, Opaque };
  Sorted sortedSet = Sorted::Translucent;        // which triangles layeredIdx holds
  btui::DepthSorter sorter;
  std::vector<quint32> layeredIdx;
  GrowBuffer layeredIndex;
  btui::Mat4 sortedView;
  bool sorted = false;

  GrowBuffer overlayVbuf, lineVbuf;
  std::vector<LineVertex> lineVertices;          // rebuilt every frame, its storage kept
  /* the mesh's own lines (the variable voxels' dashed edges), uploaded only
   * when the mesh, the screen's ratio or the light model changes: thousands
   * of them, a copy every frame would cost megabytes */
  std::unique_ptr<QRhiBuffer> edgeVbuf;
  quint32 edgeCount = 0;
  bool edgesStale = true;
  float edgeDpr = 0;
  bool edgeLinear = false;

  void createShared(void);
  bool ensureSceneTarget(QSize size);
  bool makeSceneTarget(QSize size, QRhiTexture::Format format, int count);
  void createScenePipelines(void);
  void createComposite(void);
  void releaseScene(void);
};

SceneRenderer::SceneRenderer(void) : d(std::make_unique<Impl>()) {}
SceneRenderer::~SceneRenderer(void) = default;

void SceneRenderer::release(void) {
  auto * keep = d.release();
  delete keep;
  d = std::make_unique<Impl>();
}

void SceneRenderer::initialize(QRhi * rhi, QRhiRenderPassDescriptor * rp, int sampleCount) {
  if (d->rhi != rhi) {
    release();
    d->rhi = rhi;
  }
  d->outRp = rp;
  if (sampleCount != d->wantedSamples) {
    d->wantedSamples = sampleCount;
    d->releaseScene();            // remade, with its pipelines, at the next frame
  }
}

int SceneRenderer::sampleCount(void) const {
  return d->samples;
}

bool SceneRenderer::linearLight(void) const {
  return d->linear;
}

QSize SceneRenderer::targetSize(void) const {
  return d->sceneSize;
}

qint64 SceneRenderer::targetBytes(QSize size, bool linear, int samples) {
  const qint64 px = qint64(size.width()) * size.height();
  const qint64 colour = linear ? 8 : 4;      // RGBA16F or RGBA8
  const qint64 depth = 4;                    // 24-bit depth, 8-bit stencil
  // the multisampled colour (only when multisampling), the texture it
  // resolves into (which the composite pass reads), the depth buffer
  return px * ((samples > 1 ? colour * samples : 0) + colour + depth * samples);
}

qint64 SceneRenderer::targetBytes(void) const {
  return d->sceneTex ? targetBytes(d->sceneSize, d->linear, d->samples) : 0;
}

void SceneRenderer::Impl::releaseScene(void) {
  opaque.reset();
  opaqueBothSides.reset();
  depthOnly.reset();
  translucent.reset();
  layered.reset();
  layeredBothSides.reset();
  layeredDepth.reset();
  layeredDepthBothSides.reset();
  xray.reset();
  overlay.reset();
  ghost.reset();
  ghostHidden.reset();
  lines.reset();
  linesFirst.reset();
  linesHidden.reset();
  composite.reset();
  compositeSrb.reset();
  sceneRt.reset();
  sceneRp.reset();
  sceneDepth.reset();
  sceneMsaa.reset();
  sceneTex.reset();
  sceneSize = QSize();
}

void SceneRenderer::Impl::createShared(void) {
  if (meshUbo)
    return;
  auto ubo = [this](int size) {
    std::unique_ptr<QRhiBuffer> b(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, quint32(size)));
    b->create();
    return b;
  };
  meshUbo = ubo(sizeof(MeshUniforms));
  translucentUbo = ubo(sizeof(MeshUniforms));
  overlayUbo = ubo(sizeof(MeshUniforms));
  ghostUbo = ubo(sizeof(MeshUniforms));
  ghostHiddenUbo = ubo(sizeof(MeshUniforms));
  lineUbo = ubo(sizeof(LineUniforms));
  lineCoreUbo = ubo(sizeof(LineUniforms));
  compositeUbo = ubo(sizeof(CompositeUniforms));

  const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
  auto srb = [this, stages](QRhiBuffer * b) {
    std::unique_ptr<QRhiShaderResourceBindings> r(rhi->newShaderResourceBindings());
    r->setBindings({ QRhiShaderResourceBinding::uniformBuffer(0, stages, b) });
    r->create();
    return r;
  };
  meshSrb = srb(meshUbo.get());
  translucentSrb = srb(translucentUbo.get());
  overlaySrb = srb(overlayUbo.get());
  ghostSrb = srb(ghostUbo.get());
  ghostHiddenSrb = srb(ghostHiddenUbo.get());
  lineSrb = srb(lineUbo.get());
  lineCoreSrb = srb(lineCoreUbo.get());

  sampler.reset(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
  sampler->create();

  triangle.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 6 * sizeof(float)));
  triangle->create();
  triangleUploaded = false;
}

bool SceneRenderer::Impl::makeSceneTarget(QSize size, QRhiTexture::Format format, int count) {
  sceneRt.reset();
  sceneDepth.reset();
  sceneMsaa.reset();
  sceneTex.reset(rhi->newTexture(format, size, 1, QRhiTexture::RenderTarget));
  if (!sceneTex->create())
    return false;
  QRhiColorAttachment colour(sceneTex.get());
  if (count > 1) {
    sceneMsaa.reset(rhi->newRenderBuffer(QRhiRenderBuffer::Color, size, count, {}, format));
    if (!sceneMsaa->create())
      return false;
    colour = QRhiColorAttachment(sceneMsaa.get());
    colour.setResolveTexture(sceneTex.get());
  }
  sceneDepth.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, count));
  if (!sceneDepth->create())
    return false;
  QRhiTextureRenderTargetDescription desc{ colour };
  desc.setDepthStencilBuffer(sceneDepth.get());
  sceneRt.reset(rhi->newTextureRenderTarget(desc));
  // one render pass layout for every size of the same format and count
  if (!sceneRp)
    sceneRp.reset(sceneRt->newCompatibleRenderPassDescriptor());
  sceneRt->setRenderPassDescriptor(sceneRp.get());
  return sceneRt->create();
}

/* Scene targets this frame's size fits in. Their format and sample count
 * are settled at the first frame: RGBA16F (linear light) if the device
 * renders to it, the wanted multisampling or the most below it that works.
 * They are kept while the view fits and still uses half of them or more. */
bool SceneRenderer::Impl::ensureSceneTarget(QSize view) {
  const QSize size = roundedUp(view);
  if (sceneRt && view.width() <= sceneSize.width() && view.height() <= sceneSize.height() &&
      area(sceneSize) <= 2 * area(size))
    return true;
  if (sceneRt) {
    // same format and count, a new size: the pipelines stay
    if (!makeSceneTarget(size, linear ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8, samples))
      return false;
  } else {
    bool made = false;
    const bool canFloat = rhi->isTextureFormatSupported(QRhiTexture::RGBA16F);
    const bool canMsaa = rhi->isFeatureSupported(QRhi::MultisampleRenderBuffer);
    const QList<int> supported = rhi->supportedSampleCounts();
    for (bool lin : { true, false }) {
      if (lin && !canFloat)
        continue;
      for (int n : { wantedSamples, 8, 4, 2, 1 }) {
        if (n > wantedSamples || (n > 1 && (!canMsaa || !supported.contains(n))))
          continue;
        sceneRp.reset();
        if (makeSceneTarget(size, lin ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8, n)) {
          linear = lin;
          samples = n;
          made = true;
          break;
        }
      }
      if (made)
        break;
    }
    if (!made)
      return false;
    createScenePipelines();
  }
  sceneSize = size;
  compositeSrb.reset(rhi->newShaderResourceBindings());
  compositeSrb->setBindings({
    QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::FragmentStage, compositeUbo.get()),
    QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, sceneTex.get(), sampler.get()),
  });
  compositeSrb->create();
  return true;
}

void SceneRenderer::Impl::createScenePipelines(void) {
  QRhiVertexInputLayout meshLayout;
  meshLayout.setBindings({ { kMeshStride } });
  meshLayout.setAttributes({
    { 0, 0, QRhiVertexInputAttribute::Float3, offsetof(btui::MeshVertex, pos) },
    { 0, 1, QRhiVertexInputAttribute::Float3, offsetof(btui::MeshVertex, normal) },
    { 0, 2, QRhiVertexInputAttribute::UNormByte4, offsetof(btui::MeshVertex, color) },
    { 0, 3, QRhiVertexInputAttribute::Float3, offsetof(btui::MeshVertex, cell) },
    { 0, 4, QRhiVertexInputAttribute::Float4, offsetof(btui::MeshVertex, edge) },
    { 0, 5, QRhiVertexInputAttribute::Float2, offsetof(btui::MeshVertex, shift) },
  });

  QRhiVertexInputLayout lineLayout;
  lineLayout.setBindings({ { sizeof(LineVertex) } });
  lineLayout.setAttributes({
    { 0, 0, QRhiVertexInputAttribute::Float3, offsetof(LineVertex, p0) },
    { 0, 1, QRhiVertexInputAttribute::Float3, offsetof(LineVertex, p1) },
    { 0, 2, QRhiVertexInputAttribute::Float2, offsetof(LineVertex, corner) },
    { 0, 3, QRhiVertexInputAttribute::UNormByte4, offsetof(LineVertex, color) },
    { 0, 4, QRhiVertexInputAttribute::Float4, offsetof(LineVertex, style) },
    { 0, 5, QRhiVertexInputAttribute::Float3, offsetof(LineVertex, offset) },
    { 0, 6, QRhiVertexInputAttribute::Float2, offsetof(LineVertex, shift) },
  });

  const QShader meshVs = burrtoolsShader("mesh.vert.qsb");
  const QShader meshFs = burrtoolsShader("mesh.frag.qsb");
  const QShader lineVs = burrtoolsShader("line.vert.qsb");
  const QShader lineFs = burrtoolsShader("line.frag.qsb");

  // premultiplied alpha: the fragment shaders output colour * alpha
  QRhiGraphicsPipeline::TargetBlend blend;
  blend.enable = true;
  blend.srcColor = QRhiGraphicsPipeline::One;
  blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
  blend.srcAlpha = QRhiGraphicsPipeline::One;
  blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;

  QRhiGraphicsPipeline::TargetBlend noColor;
  noColor.colorWrite = {};

  auto make = [&](const QShader & vs, const QShader & fs, const QRhiVertexInputLayout & layout,
                  QRhiShaderResourceBindings * srb, QRhiGraphicsPipeline::CullMode cull, bool depthWrite,
                  QRhiGraphicsPipeline::CompareOp depthOp, const QRhiGraphicsPipeline::TargetBlend * tb) {
    std::unique_ptr<QRhiGraphicsPipeline> p(rhi->newGraphicsPipeline());
    p->setShaderStages({ { QRhiShaderStage::Vertex, vs }, { QRhiShaderStage::Fragment, fs } });
    p->setVertexInputLayout(layout);
    p->setShaderResourceBindings(srb);
    p->setRenderPassDescriptor(sceneRp.get());
    p->setSampleCount(samples);
    p->setCullMode(cull);
    p->setFrontFace(QRhiGraphicsPipeline::CCW);
    p->setDepthTest(true);
    p->setDepthWrite(depthWrite);
    p->setDepthOp(depthOp);
    if (tb)
      p->setTargetBlends({ *tb });
    p->create();
    return p;
  };

  using GP = QRhiGraphicsPipeline;
  opaque = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::Back, true, GP::Less, nullptr);
  opaqueBothSides = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::None, true, GP::Less, nullptr);
  depthOnly = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::Back, true, GP::Less, &noColor);
  translucent = make(meshVs, meshFs, meshLayout, translucentSrb.get(), GP::Back, false, GP::LessOrEqual, &blend);
  // every layer, back to front, in front of the opaque voxels
  layered = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::Back, false, GP::LessOrEqual, &blend);
  layeredBothSides = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::None, false, GP::LessOrEqual, &blend);
  // the same, writing depth: the opaque voxels while dimming, before the nearest translucent surface
  layeredDepth = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::Back, true, GP::LessOrEqual, &blend);
  layeredDepthBothSides = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::None, true, GP::LessOrEqual, &blend);
  xray = make(meshVs, meshFs, meshLayout, meshSrb.get(), GP::None, false, GP::Always, &blend);
  overlay = make(meshVs, meshFs, meshLayout, overlaySrb.get(), GP::None, false, GP::LessOrEqual, &blend);
  lines = make(lineVs, lineFs, lineLayout, lineSrb.get(), GP::None, false, GP::LessOrEqual, &blend);
  /* the ghosts: their front faces where nothing is in front of them, and
   * faint where something is (the depth test reversed) */
  ghost = make(meshVs, meshFs, meshLayout, ghostSrb.get(), GP::Back, false, GP::LessOrEqual, &blend);
  ghostHidden = make(meshVs, meshFs, meshLayout, ghostHiddenSrb.get(), GP::Back, false, GP::Greater, &blend);
  linesHidden = make(lineVs, lineFs, lineLayout, lineSrb.get(), GP::None, false, GP::Greater, &blend);
  /* before every translucent layer: a line inside a translucent block is
   * seen through the voxels in front of it, one in front stays on top. Its
   * depth only, and only its solid core's (cover >= 0.5): the fading fringe
   * writing depth would cut a hole into a voxel behind it, the background
   * showing through as a halo. The colour goes first, with `lines`. */
  linesFirst = make(lineVs, lineFs, lineLayout, lineCoreSrb.get(), GP::None, true, GP::LessOrEqual, &noColor);
}

/* The copy into the caller's target, made for its render pass layout. */
void SceneRenderer::Impl::createComposite(void) {
  QRhiVertexInputLayout layout;
  layout.setBindings({ { 2 * sizeof(float) } });
  layout.setAttributes({ { 0, 0, QRhiVertexInputAttribute::Float2, 0 } });
  composite.reset(rhi->newGraphicsPipeline());
  composite->setShaderStages({ { QRhiShaderStage::Vertex, burrtoolsShader("composite.vert.qsb") },
                               { QRhiShaderStage::Fragment, burrtoolsShader("composite.frag.qsb") } });
  composite->setVertexInputLayout(layout);
  composite->setShaderResourceBindings(compositeSrb.get());
  composite->setRenderPassDescriptor(outRp);
  composite->create();
  compositeRp = outRp;
}

bool SceneRenderer::render(QRhiCommandBuffer * cb, QRhiRenderTarget * rt, const SceneFrame & f) {
  QRhi * rhi = d->rhi;
  const QSize px = rt->pixelSize();
  d->createShared();
  if (!d->ensureSceneTarget(px))
    return false;
  if (!d->composite || d->compositeRp != d->outRp)
    d->createComposite();

  QRhiResourceUpdateBatch * u = rhi->nextResourceUpdateBatch();
  if (!d->triangleUploaded) {
    static const float tri[] = { -1, -1, 3, -1, -1, 3 };
    u->uploadStaticBuffer(d->triangle.get(), tri);
    d->triangleUploaded = true;
  }

  // --- the mesh, when it changed ---
  if (f.meshRevision != d->meshRev || f.mesh != d->meshUploaded) {
    d->meshRev = f.meshRevision;
    d->meshUploaded = f.mesh;
    d->edgesStale = true;
    d->opaqueCount = d->translucentCount = 0;
    if (!f.mesh || f.mesh->empty())
      d->meshVbuf.reset();
    else {
      const auto & o = f.mesh->opaque;
      const auto & t = f.mesh->translucent;
      const quint32 bytes = quint32((o.size() + t.size()) * kMeshStride);
      /* the buffer kept while the mesh fits it and fills a quarter: a move
       * eased or a stroke drawn brings a mesh of much the same size every frame */
      if (!d->meshVbuf || d->meshVbuf->size() < bytes || d->meshVbuf->size() / 4 > bytes) {
        // room to grow: a stroke adds a few faces at a time
        d->meshVbuf.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, bytes + bytes / 8));
        d->meshVbuf->create();
      }
      if (!o.empty())
        u->uploadStaticBuffer(d->meshVbuf.get(), 0, quint32(o.size() * kMeshStride), o.data());
      if (!t.empty())
        u->uploadStaticBuffer(d->meshVbuf.get(), quint32(o.size() * kMeshStride), quint32(t.size() * kMeshStride), t.data());
      d->opaqueCount = quint32(o.size());
      d->translucentCount = quint32(t.size());
    }
    d->translucentCentres.clear();
    d->allCentres.clear();
    d->sorted = false;
    if (f.mesh) {
      d->translucentCentres.reserve(f.mesh->translucent.size() / 3);
      faceCentres(f.mesh->translucent, d->translucentCentres);
    }
  }

  // --- every translucent layer: the triangles farthest first, re-sorted
  // when the view turns -- panning and zooming keep the order ---
  /* Dim other layers draws the dimmed voxels see-through (C06: at 28 %):
   * every triangle goes the translucent layers' way, farthest first and
   * blended, so a dimmed voxel shows what is behind it -- the active layer
   * among them -- in every voxel style. Written into an opaque pass, its
   * alpha would only reach the destination, which the window ignores. */
  const bool dimming = f.dimAxis >= 0 && !f.xray && d->opaqueCount + d->translucentCount > 0;
  const bool layers = !f.xray && ((f.translucentLayers && d->translucentCount) || dimming);
  /* dimming where the translucent voxels show their nearest surface only:
   * the opaque triangles back to front, writing depth, then the translucent
   * ones as without dimming, so dimming the active layer changes nothing */
  const bool dimNearest = dimming && !f.translucentLayers;
  if (dimming && f.mesh && (d->allCentres.empty() || d->allCentresOpaqueOnly != dimNearest)) {
    d->allCentres.clear();
    d->allCentres.reserve((d->opaqueCount + d->translucentCount) / 3);
    faceCentres(f.mesh->opaque, d->allCentres);
    if (!dimNearest)
      faceCentres(f.mesh->translucent, d->allCentres);
    d->allCentresOpaqueOnly = dimNearest;
  }
  const Impl::Sorted want =
    !dimming ? Impl::Sorted::Translucent : dimNearest ? Impl::Sorted::Opaque : Impl::Sorted::All;
  if (layers && (!d->sorted || d->sortedSet != want || !btui::sameRotation(f.view, d->sortedView))) {
    if (dimming)
      d->sorter.sort(d->allCentres, f.view, 0, d->layeredIdx);
    else
      d->sorter.sort(d->translucentCentres, f.view, d->opaqueCount, d->layeredIdx);
    d->sortedSet = want;
    const quint32 bytes = quint32(d->layeredIdx.size() * sizeof(quint32));
    if (bytes) {
      d->layeredIndex.ensure(rhi, bytes, QRhiBuffer::Dynamic, QRhiBuffer::IndexBuffer);
      u->updateDynamicBuffer(d->layeredIndex.buf.get(), 0, bytes, d->layeredIdx.data());
    }
    d->sortedView = f.view;
    d->sorted = true;
  }

  // --- uniforms ---
  const btui::Mat4 proj = fromQt(rhi->clipSpaceCorrMatrix()) * f.projection;
  const btui::Mat4 mvp = proj * f.view;
  const float lin = d->linear ? 1.0f : 0.0f;

  MeshUniforms mu{};
  copyMat(mu.mvp, mvp);
  copyMat(mu.modelView, f.view);
  mu.light[0] = kLight[0]; mu.light[1] = kLight[1]; mu.light[2] = kLight[2];
  mu.light[3] = f.lighting ? 1.0f : 0.0f;
  mu.dim[0] = float(f.dimAxis);
  mu.dim[1] = f.dimLayer;
  mu.dim[2] = f.dimAlpha;
  mu.dim[3] = 1.0f;
  mu.outline[0] = kOutlineHalfWidthDp * f.devicePixelRatio;
  /* outlineStrength is how much darker the mock's stroke makes a face, in
   * sRGB; in linear light the same darkening takes more black */
  mu.outline[1] = d->linear ? 1.0f - std::pow(1.0f - f.outlineStrength, 2.2f) : f.outlineStrength;
  mu.outline[2] = kOutlineDashDp * f.devicePixelRatio;
  mu.misc[0] = lin;
  mu.misc[1] = f.anchored ? 1.0f : 0.0f;
  // a vertex's shift, dp, in normalized device units (mesh.vert)
  mu.misc[2] = 2.0f * float(f.devicePixelRatio) / float(std::max(1, px.width()));
  mu.misc[3] = 2.0f * float(f.devicePixelRatio) / float(std::max(1, px.height()));
  copyMat(mu.proj, proj);
  u->updateDynamicBuffer(d->meshUbo.get(), 0, sizeof(mu), &mu);

  MeshUniforms tu = mu;
  tu.outline[3] = kTranslucentBias;
  u->updateDynamicBuffer(d->translucentUbo.get(), 0, sizeof(tu), &tu);

  MeshUniforms ou = mu;
  ou.light[3] = 0;          // overlays are flat
  ou.dim[0] = -1;           // and never dimmed
  ou.outline[1] = 0;        // nor outlined
  ou.outline[3] = 5e-4f;    // and drawn just in front of the faces they lie on
  /* the slab's 11 % accent (C06) is the mock's sRGB mix; blended in linear
   * light a light tint over dark voxels comes out about three times as
   * strong, so it is scaled back to read like the mock's */
  ou.dim[3] = d->linear ? kLinearOverlayScale : 1.0f;
  u->updateDynamicBuffer(d->overlayUbo.get(), 0, sizeof(ou), &ou);

  // the ghosts at the strength C06 gives them, and faint behind voxels
  MeshUniforms gu = ou;
  gu.dim[3] = 1.0f;
  u->updateDynamicBuffer(d->ghostUbo.get(), 0, sizeof(gu), &gu);
  gu.dim[3] = kGhostHidden;
  u->updateDynamicBuffer(d->ghostHiddenUbo.get(), 0, sizeof(gu), &gu);

  LineUniforms lu{};
  copyMat(lu.mvp, mvp);
  lu.viewport[0] = float(px.width());
  lu.viewport[1] = float(px.height());
  lu.viewport[2] = lin;
  copyMat(lu.proj, proj);
  copyMat(lu.modelView, f.view);
  u->updateDynamicBuffer(d->lineUbo.get(), 0, sizeof(lu), &lu);
  // the depth of the lines' solid core alone (linesFirst)
  lu.viewport[3] = 0.5f;
  u->updateDynamicBuffer(d->lineCoreUbo.get(), 0, sizeof(lu), &lu);

  CompositeUniforms cu{};
  cu.target[0] = float(d->sceneSize.width());     // the scene texture, which the view may not fill
  cu.target[1] = float(d->sceneSize.height());
  cu.target[2] = lin;
  u->updateDynamicBuffer(d->compositeUbo.get(), 0, sizeof(cu), &cu);

  // --- overlay geometry (rebuilt every frame; a few dozen vertices): the slab, then the ghosts ---
  const quint32 overlayCount = quint32(f.overlayFaces.size());
  const quint32 ghostCount = quint32(f.ghostFaces.size());
  if (overlayCount + ghostCount) {
    d->overlayVbuf.ensure(rhi, (overlayCount + ghostCount) * kMeshStride, QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer);
    if (overlayCount)
      u->updateDynamicBuffer(d->overlayVbuf.buf.get(), 0, overlayCount * kMeshStride, f.overlayFaces.data());
    if (ghostCount)
      u->updateDynamicBuffer(d->overlayVbuf.buf.get(), overlayCount * kMeshStride, ghostCount * kMeshStride,
                             f.ghostFaces.data());
  }

  auto addLine = [&](std::vector<LineVertex> & to, const btui::LineSeg & s, std::uint8_t alpha) {
    const float corners[6][2] = { { 0, -1 }, { 1, -1 }, { 1, 1 }, { 0, -1 }, { 1, 1 }, { 0, 1 } };
    for (const auto & c : corners) {
      LineVertex v;
      v.p0[0] = s.a.x; v.p0[1] = s.a.y; v.p0[2] = s.a.z;
      v.p1[0] = s.b.x; v.p1[1] = s.b.y; v.p1[2] = s.b.z;
      v.corner[0] = c[0]; v.corner[1] = c[1];
      v.color = s.color;
      v.color.a = alpha;
      v.style[0] = s.widthDp * f.devicePixelRatio;
      v.style[1] = s.dashDp * f.devicePixelRatio;
      v.style[2] = s.gapDp * f.devicePixelRatio;
      v.style[3] = 0;
      v.offset[0] = s.offset.x; v.offset[1] = s.offset.y; v.offset[2] = s.offset.z;
      v.shift[0] = s.shift[0] * f.devicePixelRatio;
      v.shift[1] = s.shift[1] * f.devicePixelRatio;
      to.push_back(v);
    }
  };

  /* the mesh's own lines (the variable voxels' dashed edges), whose black
   * was chosen for blending in sRGB: in linear light the same darkening
   * takes more of it, as the face outline's strength; the wireframe lines
   * drawn over the solids take the same */
  auto edgeAlpha = [&](std::uint8_t c) {
    const float a = c / 255.0f;
    return std::uint8_t(std::lround(255.0f * (d->linear ? 1.0f - std::pow(1.0f - a, 2.2f) : a)));
  };
  if (d->edgesStale || d->edgeDpr != float(f.devicePixelRatio) || d->edgeLinear != d->linear) {
    d->edgesStale = false;
    d->edgeDpr = float(f.devicePixelRatio);
    d->edgeLinear = d->linear;
    d->edgeVbuf.reset();
    d->edgeCount = 0;
    if (f.mesh && !f.mesh->edges.empty()) {
      std::vector<LineVertex> ev;
      ev.reserve(f.mesh->edges.size() * 6);
      for (const btui::LineSeg & s : f.mesh->edges)
        addLine(ev, s, edgeAlpha(s.color.a));
      const quint32 bytes = quint32(ev.size() * sizeof(LineVertex));
      d->edgeVbuf.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, bytes));
      d->edgeVbuf->create();
      u->uploadStaticBuffer(d->edgeVbuf.get(), 0, bytes, ev.data());
      d->edgeCount = quint32(ev.size());
    }
  }
  const quint32 edgeLineCount = f.xray ? 0 : d->edgeCount;

  // the frame's lines
  std::vector<LineVertex> & lv = d->lineVertices;
  lv.clear();
  lv.reserve((f.lines.size() + 2 * (f.ghostLines.size() + f.hintLines.size() + f.wireLines.size())) * 6);
  for (const btui::LineSeg & s : f.lines)
    addLine(lv, s, s.color.a);
  const quint32 frameLineCount = quint32(lv.size());
  const quint32 lineCount = frameLineCount;
  /* the ghosts' outlines, the hint and the wireframe lines, then the same
   * for where voxels hide them: the outlines faint, the hint as strong */
  for (const auto * list : { &f.ghostLines, &f.hintLines })
    for (const btui::LineSeg & s : *list)
      addLine(lv, s, s.color.a);
  for (const btui::LineSeg & s : f.wireLines)
    addLine(lv, s, edgeAlpha(s.color.a));
  for (const btui::LineSeg & s : f.ghostLines)
    addLine(lv, s, std::uint8_t(std::lround(s.color.a * kGhostHidden)));
  for (const btui::LineSeg & s : f.hintLines)
    addLine(lv, s, s.color.a);
  for (const btui::LineSeg & s : f.wireLines)
    addLine(lv, s, std::uint8_t(std::lround(edgeAlpha(s.color.a) * kGhostHidden)));
  const quint32 ghostLineCount = quint32((f.ghostLines.size() + f.hintLines.size() + f.wireLines.size()) * 6);
  if (!lv.empty()) {
    const quint32 bytes = quint32(lv.size() * sizeof(LineVertex));
    d->lineVbuf.ensure(rhi, bytes, QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer);
    u->updateDynamicBuffer(d->lineVbuf.buf.get(), 0, bytes, lv.data());
  }

  // --- the scene, into its own (linear, multisampled) target ---
  QColor clear = f.clear;
  if (d->linear)
    clear = QColor::fromRgbF(toLinear(clear.redF()), toLinear(clear.greenF()), toLinear(clear.blueF()), clear.alphaF());
  // premultiplied, like everything drawn on it
  clear = QColor::fromRgbF(clear.redF() * clear.alphaF(), clear.greenF() * clear.alphaF(),
                           clear.blueF() * clear.alphaF(), clear.alphaF());
  cb->beginPass(d->sceneRt.get(), clear, { 1.0f, 0 }, u);
  /* The view's corner of the (possibly larger) scene texture: the rows the
   * composite pass reads back at the same fragment coordinates -- the
   * bottom ones where framebuffers are y-up (OpenGL), the top ones elsewhere
   * (a viewport's origin is its bottom left). */
  const float sceneY = rhi->isYUpInFramebuffer() ? 0.0f : float(d->sceneSize.height() - px.height());
  const QRhiViewport vp(0, sceneY, float(px.width()), float(px.height()));

  if (d->meshVbuf && d->opaqueCount && !dimming) {
    cb->setGraphicsPipeline(f.cullBackFaces ? d->opaque.get() : d->opaqueBothSides.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    const QRhiCommandBuffer::VertexInput vi(d->meshVbuf.get(), 0);
    cb->setVertexInput(0, 1, &vi);
    cb->draw(d->opaqueCount);
  }

  if (lineCount && layers) {
    // the colour first, hidden only by the opaque voxels: lines on one
    // another (an axis on the slab's edge) then overlap in their order, as
    // when drawn last, not each pixel to whichever depth is nearer
    const QRhiCommandBuffer::VertexInput vi(d->lineVbuf.buf.get(), 0);
    cb->setGraphicsPipeline(d->lines.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(lineCount);
    cb->setGraphicsPipeline(d->linesFirst.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(lineCount);
  }

  if (d->meshVbuf && layers && !d->layeredIdx.empty()) {
    const QRhiCommandBuffer::VertexInput vi(d->meshVbuf.get(), 0);
    if (dimNearest)
      cb->setGraphicsPipeline(f.cullBackFaces ? d->layeredDepth.get() : d->layeredDepthBothSides.get());
    else
      cb->setGraphicsPipeline(f.cullBackFaces ? d->layered.get() : d->layeredBothSides.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi, d->layeredIndex.buf.get(), 0, QRhiCommandBuffer::IndexUInt32);
    cb->drawIndexed(quint32(d->layeredIdx.size()));
  }
  // the translucent triangles, unless the layers above held them: a
  // translucent voxel behind a dimmed one is hidden by its depth then
  const bool translucentInLayers = layers && !dimNearest;
  if (!translucentInLayers && d->meshVbuf && d->translucentCount && f.xray) {
    const QRhiCommandBuffer::VertexInput vi(d->meshVbuf.get(), d->opaqueCount * kMeshStride);
    cb->setGraphicsPipeline(d->xray.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(d->translucentCount);
  } else if (!translucentInLayers && d->meshVbuf && d->translucentCount) {
    const QRhiCommandBuffer::VertexInput vi(d->meshVbuf.get(), d->opaqueCount * kMeshStride);
    // depth first, then colour on that depth: only the nearest translucent
    // surface is blended (legacy voxelframe.cpp, run 1)
    cb->setGraphicsPipeline(d->depthOnly.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(d->translucentCount);
    cb->setGraphicsPipeline(d->translucent.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(d->translucentCount);
  }

  /* the variable voxels' dashed edges over every face, translucent ones
   * included -- drawn before them, the faces would veil their own outline --
   * and behind the opaque voxels, whose depth hides them */
  if (edgeLineCount) {
    cb->setGraphicsPipeline(d->lines.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    const QRhiCommandBuffer::VertexInput vi(d->edgeVbuf.get(), 0);
    cb->setVertexInput(0, 1, &vi);
    cb->draw(edgeLineCount);
  }

  if (overlayCount) {
    cb->setGraphicsPipeline(d->overlay.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    const QRhiCommandBuffer::VertexInput vi(d->overlayVbuf.buf.get(), 0);
    cb->setVertexInput(0, 1, &vi);
    cb->draw(overlayCount);
  }

  if (lineCount && !layers) {
    cb->setGraphicsPipeline(d->lines.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    const QRhiCommandBuffer::VertexInput vi(d->lineVbuf.buf.get(), 0);
    cb->setVertexInput(0, 1, &vi);
    cb->draw(lineCount);
  }

  /* the hover preview's ghosts last, over everything: faint where voxels
   * hide them, then at full strength where nothing does */
  if (ghostCount) {
    const QRhiCommandBuffer::VertexInput vi(d->overlayVbuf.buf.get(), overlayCount * kMeshStride);
    cb->setGraphicsPipeline(d->ghostHidden.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(ghostCount);
    cb->setGraphicsPipeline(d->ghost.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &vi);
    cb->draw(ghostCount);
  }
  if (ghostLineCount) {
    const quint32 first = frameLineCount * quint32(sizeof(LineVertex));
    const QRhiCommandBuffer::VertexInput visible(d->lineVbuf.buf.get(), first);
    const QRhiCommandBuffer::VertexInput hidden(d->lineVbuf.buf.get(), first + ghostLineCount * quint32(sizeof(LineVertex)));
    cb->setGraphicsPipeline(d->linesHidden.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &hidden);
    cb->draw(ghostLineCount);
    cb->setGraphicsPipeline(d->lines.get());
    cb->setViewport(vp);
    cb->setShaderResources();
    cb->setVertexInput(0, 1, &visible);
    cb->draw(ghostLineCount);
  }
  cb->endPass();

  // --- into the caller's target, encoded to sRGB ---
  cb->beginPass(rt, Qt::transparent, { 1.0f, 0 });
  cb->setGraphicsPipeline(d->composite.get());
  cb->setViewport(QRhiViewport(0, 0, float(px.width()), float(px.height())));
  cb->setShaderResources(d->compositeSrb.get());
  const QRhiCommandBuffer::VertexInput tvi(d->triangle.get(), 0);
  cb->setVertexInput(0, 1, &tvi);
  cb->draw(3);
  cb->endPass();
  return true;
}
