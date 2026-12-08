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
#ifndef __VOXEL_FRAME_H__
#define __VOXEL_FRAME_H__

#include "BlockList.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define GL_SILENCE_DEPRECATION 1

#include <FL/Fl_Gl_Window.H>
#include <FL/gl.h>
#pragma GCC diagnostic pop

#include "../lib/rotationgeometry.h"
#include "../lib/symmetries.h"

#include <array>
#include <optional>
#include <vector>

class voxel_c;
class gridType_c;
class puzzle_c;
class problem_c;
class assembly_c;
class piecePositions_c;

class rotater_c;
class viewCube_c;

class Polyhedron;

/* this callback class defines 2 functions that are called, when
 * the draw function is called in VoxelView
 */
class VoxelViewCallbacks {
  public:

    virtual ~VoxelViewCallbacks(void) {}

    /* this function gets called before the the setup of the camera
     * and rotation of the object. If you return true
     * here the draw function will NOT setup its own camera and rotation
     * but you can continue using the light setup as its done before
     * this function is called
     */
    virtual bool PreDraw(void) { return false; }

    /* this is called AFTER the data has been drawn
     */
    virtual void PostDraw(void) { }
};

/** this class draws a 3d view of a voxel space.
 * there are 2 modes:
 * single piece: here the value of PieceNumber gives the piecenumber
 * multipiece: here the value of the voxel gives the piecenumber
 *
 * single piece mode is extremely simple, only one parameter: the piece number
 * cubes are either empty, filled or variable, variable cubes
 * are drawn as a ...
 *
 * single cube allows to place markers: mark the plane, and additionally one single
 * voxel. The marked plane is always the z-plane.
 *
 * multi mode is a bit more complex. Here each peace can be shifted by a vector of 3
 * real values to make shifting pieces possible
 *
 * additionally pieces can be transparent
 */
class voxelFrame_c : public Fl_Gl_Window {

  public:

    voxelFrame_c(int x,int y,int w,int h);
    virtual ~voxelFrame_c(void);

    typedef enum {
      pieceColor,
      paletteColor,
      anaglyphColor,
      anaglyphColorL
    } colorMode;
    void setColorMode(colorMode color);

    typedef enum {
      normal,          // draw normal cubes with a grate at outer edges
      gridline,        // draw only the outer edges
      invisible        // draw nothing
    } drawingMode;
    void setDrawingMode(unsigned int nr, drawingMode mode);

    /* how the shapes drawn in mode normal look, this applies to
     * all shapes of the frame at once
     */
    typedef enum {
      styleVoxel,      // each voxel painted with its own bevel lines
      styleEdges,      // flat faces with black lines at the real shape edges
      styleSTL         // the mesh the STL export produces: bevels and gaps between pieces
    } renderStyle;
    void setRenderStyle(renderStyle style);
    renderStyle getRenderStyle(void) const { return curStyle; }

    /* only active in single mode
     * the marker has 2 parts, a white part that shows the complete z layer
     * and a black part that is only drawn between the given coordinates
     * if you don't want the black part make x1 >= x2
     */
    void setMarker(int x1, int y1, int x2, int y2, int z, int markerType);
    /* the cursor as a set of voxels (the described grids' editor) */
    void setMarkerCells(const std::vector<std::array<int, 3>> & cells);
    void hideMarker(void);

    void useLightning(bool val) {
      _useLightning = val;
      redraw();
    }

    void showNothing(void);
    void showSingleShape(const puzzle_c * puz, unsigned int shapeNum);
    /* Takes ownership of vx and overlays it as a translucent (50% alpha) preview
     * on top of whatever is already shown; a later call replaces the previous preview.
     * kind/axis/angleDeg (in the piece's own local, pre-transform coordinate frame)
     * describe an optional hint drawn around the piece: 0 none, 1 rotation (arc),
     * 2 mirror (double-headed arrow along the mirror normal), 3 translation
     * (single arrow along the move direction). */
    void showTransformPreview(voxel_c * vx, unsigned int colorIndex, int kind = 0,
                               float axisX = 0, float axisY = 0, float axisZ = 1, float angleDeg = 0);
    void clearTransformPreview(void);
    void showColors(const puzzle_c * puz, colorMode mode);
    void showAssembly(const problem_c * puz, unsigned int solNum);
    void updatePositions(piecePositions_c *shifting);
    void updatePositionsOverlap(piecePositions_c *shifting);
    void dimStaticPieces(piecePositions_c *shifting);
    void updateVisibility(PieceVisibility * pcvis);
    void showProblem(const puzzle_c * puz, unsigned int problem, unsigned int selShape);
    void showPlacement(const problem_c * puz, unsigned int piece, trans_t trans, int x, int y, int z);
    void showMesh(Polyhedron * poly);

    // this value determines the scaling factor used to draw the cube.
    void setSize(double sz);

    /* Computes the camera distance ("size") needed so that everything currently
     * in `shapes` fits inside the (narrow, fixed 15 degree) field of view, based
     * on each shape's position and bounding radius. */
    double computeFitSize(void) const;

    /* near/far clip planes, derived from where the actual content in `shapes` sits
     * relative to the camera rather than from a blanket multiple of "size" - keeps
     * the near plane from clipping the front of the model when zoomed in close, and
     * keeps the near:far ratio from blowing out (and eating depth-buffer precision)
     * when zoomed far out. image_c::prepareOpenGlImagePart() must call this too, so
     * the tiled PNG/vector export uses the identical projection as draw(). */
    void getNearFar(double * nearPlane, double * farPlane) const;

    void setCallback(VoxelViewCallbacks *c = 0) { cb = c; }
    bool pickShape(int x, int y, unsigned int *shape, unsigned long *voxel, unsigned int *face);

    typedef enum {

      VFT_PS = 0,
      VFT_EPS = 1,
      VFT_TEX = 2,
      VFT_PDF = 3,
      VFT_SVG = 4,
      VFT_PGF = 5
    } VectorFiletype;

    void exportToVector(const char * fname, VectorFiletype vt);

    void setRotaterMethod(int method);

    void setInsideVisible(bool on);
 
    void setHomeCallback(Fl_Callback * cb, void * user) { homeCb = cb; homeUser = user; }
    void resetViewRotation(void);

    /* Smoothly animate pan→(0,0) and size→targetSize over kHomeAnimDuration. */
    void startHomeAnim(double targetSize);
    /* Called each frame during home animation with the current interpolated size,
     * so the caller can keep its zoom slider in sync. */
    void setZoomAnimCallback(void (*cb)(void *, double), void * user) { zoomAnimCb = cb; zoomAnimUser = user; }

    /* Fl_Gl_Window is a real, separate native subwindow on most platforms, so
     * FL_MOUSEWHEEL events over it never reach the enclosing Fl_Group's handle()
     * at all; the group has to be told about them through this callback instead. */
    void setWheelCallback(void (*cb)(void * user, int dy), void * user) { wheelCb = cb; wheelUser = user; }

  private:

    assembly_c * curAssembly; // the currently shown assembly (if there is one)

    /* For disassemblies with rotation moves: every piece entry's untransformed
     * shape and the orientation its mesh currently has, so updatePositions()
     * can re-orient pieces. Empty when no assembly is shown. */
    const gridType_c * entryGrid = nullptr;
    std::vector<const voxel_c *> entryBase;
    std::vector<int> entryOrient;
    void orientEntry(unsigned int piece, int trans);

    /* Draws the voxelspace. */
    void drawVoxelSpace();

    unsigned int addSpace(const voxel_c * vx);
    void clearSpaces(void);

    void setSpaceColor(unsigned int nr, float r, float g, float b, float a);
    void setSpaceColor(unsigned int nr, float a);
    void setSpaceLayer(unsigned int nr, unsigned int layer);

    void setSpacePosition(unsigned int nr, float x, float y, float z, float scale);

    typedef enum {
      ScaleRotateTranslate,      // for showing problems
      TranslateRoateScale,       // for showing pieces
      CenterTranslateRoateScale  // for showing disassembly
    } transformationType;
    transformationType trans = ScaleRotateTranslate;

    void setCenter(float x, float y, float z) {
      centerX = x;
      centerY = y;
      centerZ = z;
      redraw();
    }

    struct shapeInfo {

      float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;

      /* translucent compositing layer, see drawVoxelSpace(): the translucent
       * entries of one layer form a single body that occludes itself, and a
       * higher layer is blended over the lower ones everywhere. Opaque
       * entries ignore it. */
      unsigned int layer = 0;

      const voxel_c * shape = nullptr;
      drawingMode mode = normal;
      float x = 0.0f, y = 0.0f, z = 0.0f, scale = 1.0f;
      bool dim = false;
      bool useChecker = false;
      Polyhedron * poly = nullptr;
      /* the edge-line and STL styles mesh the shape's variable voxels as a
       * solid of their own, drawn in the variable tint as a translucent
       * layer (see drawVoxelSpace): `poly` then holds only the fixed voxels.
       * The voxel style and the gridline mode put everything in `poly` and
       * leave this null. */
      Polyhedron * polyVar = nullptr;
      Polyhedron * pickPoly = nullptr;  // the flat mesh of the edge-line style, used to pick in the other styles
      /* the STL style's pieces: the play and bevel rotation moves are
       * checked for (voxel_c::getSTLMeshFor); unset, the view's own */
      std::optional<rotationGeometry::model_t> stlModel;
      GLuint list = 0;     // the display list for this shape's `poly`, 0 means no list defined
      GLuint listVar = 0;  // and for its `polyVar`

      /* The entry's own geometry bounds, in its local drawing units, before the
       * position, scale and centring transforms drawVoxelSpace() applies: a voxel
       * shape spans [0, calculateSize()], a mesh its vertices' bounding box. This
       * is the one place an entry's size lives. Centring it for display, the
       * fit-to-content zoom, the clip planes and the preview hint all read it,
       * so none of them has to know what kind of geometry the entry holds --
       * which is how the STL preview mesh once fell through every size
       * computation and was clipped to a slab. */
      float bboxMin[3] = { 0.0f, 0.0f, 0.0f };
      float bboxMax[3] = { 0.0f, 0.0f, 0.0f };

      /* the hotspot in drawing units; CenterTranslateRoateScale positions the
       * entry by it. A mesh has none. */
      float hot[3] = { 0.0f, 0.0f, 0.0f };

      /* a piece in the middle of a rotation move, see piecePositions_c::turn_t */
      bool turning = false;
      float turnAngle = 0.0f;
      unsigned int turnAxis = 0;
      float turnPivot[3] = { 0.0f, 0.0f, 0.0f };
      float turnShift[3] = { 0.0f, 0.0f, 0.0f };

    };

    struct colorInfo {
      float r = 0.0f, g = 0.0f, b = 0.0f;
    };

    std::vector<colorInfo> palette;

    /* the two parts of a shape entry: its fixed voxels (everything, in the
     * styles that have no separate variable mesh) and its variable voxels */
    enum shapePart { partFixed, partVariable };
    void drawShape(shapeInfo * shape, shapePart part);

    /* whether the entry's variable voxels are drawn as their own layer in
     * the current style: the edge-line and STL styles, for a shape with
     * variable voxels */
    bool hasVariableLayer(const shapeInfo & s) const;

    /* the translucent layer the variable voxels of every entry are composited
     * in, above the pieces' own layers */
    static constexpr unsigned int variableLayer = 0xffffffffu;

    /* the meshes of a shape entry in the current style: `poly`, and `polyVar`
     * for the styles that mesh the variable voxels separately */
    void buildShapeMeshes(shapeInfo * shape);

    /* drop an entry's meshes (not the pick mesh) and display list, so the next
     * draw rebuilds them */
    static void dropMeshes(shapeInfo & s);

    /* give an entry a voxel shape, recording its bounds and hotspot; the only
     * way `shape` is ever set */
    static void setEntryShape(shapeInfo & s, const voxel_c * vx);

    /* the entry's geometry as a bounding sphere, mirroring the transform chain
     * drawVoxelSpace() applies under the current `trans` mode: `centre` in the
     * space the view rotation acts on, `offset` the camera-space translation
     * ScaleRotateTranslate applies outside the rotation (zero in the other
     * modes), radius with the entry's scale applied. */
    void entryBounds(const shapeInfo & s, double centre[3], double offset[3], double * radius) const;

    /* the marker position */
    int mX1 = 0, mY1 = 0, mZ = 0, mX2 = 0, mY2 = 0;
    int markerType;
    /* when set (setMarkerCells), the voxels the cursor marks, sorted, in
     * place of the box above */
    bool markerByCells = false;
    std::vector<std::array<int, 3>> markerCells;

    rotater_c * rotater;
    int rotMethod;
    double size;

    VoxelViewCallbacks * cb;
 
    viewCube_c * viewCube;
    Fl_Callback * homeCb;
    void * homeUser;

    void (*wheelCb)(void * user, int dy) = nullptr;
    void * wheelUser = nullptr;

    std::vector<shapeInfo> shapes;
    /* the model the entries added next take (addSpace): the one the shown
     * problem stores, or the problems using the shown shape all store;
     * cleared with them */
    std::optional<rotationGeometry::model_t> spaceModel;

    colorMode colors;

    renderStyle curStyle;

    bool _showCoordinateSystem = false;

    float centerX = 0.0f, centerY = 0.0f, centerZ = 0.0f;

    bool _useLightning;

    // when picking shapes, this is the coordinate to use
    int pickx = -1, picky = -1;

    void draw();
    void draw(bool withViewCube);
    int handle(int event);

    bool insideVisible;

    // panning offset, applied before rotation so it moves the view independent of orientation
    double panX = 0.0, panY = 0.0;
    bool panning = false;
    int panStartMouseX = 0, panStartMouseY = 0;
    double panStartX = 0.0, panStartY = 0.0;

    void resetPan(void) { panX = 0.0; panY = 0.0; }

    // index into shapes of the translucent transform preview overlay, -1 if none
    int previewShapeIndex = -1;

    // preview hint drawn around the overlay, in the piece's local coordinate frame:
    // 0 none, 1 rotation (arc), 2 mirror (double arrow), 3 translation (single arrow)
    int previewHintKind = 0;
    float previewRotAxis[3] = { 0.0f, 0.0f, 1.0f };
    float previewRotAngleDeg = 0.0f;

    float previewHintRadius(void) const;
    void drawPreviewHint(void) const;
    void drawPreviewRotationArc(void) const;
    void drawPreviewStraightArrow(bool doubleHeaded) const;

    // conservative bounding-sphere radius (from the origin) of everything in `shapes`
    double computeContentRadius(void) const;

    /* View-cube snap animation driver: called by the FLTK timer. */
    static void cubeAnimCb(void * v);
    void advanceCubeAnim();

    /* Home pan+zoom smooth animation (driven by the same cubeAnimCb timer). */
    double homeAnimPanX0 = 0, homeAnimPanY0 = 0;
    double homeAnimSize0 = 1, homeAnimSize1 = 1;
    Fl_Timestamp homeAnimStart{};
    bool homeAnimating = false;
    void (*zoomAnimCb)(void *, double) = nullptr;
    void * zoomAnimUser = nullptr;
    static constexpr double kHomeAnimDuration = 0.30;
};

#endif
