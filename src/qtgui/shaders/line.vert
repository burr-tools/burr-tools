#version 440

// Overlay lines (axes, grid boundary, slab edges) as screen-space quads:
// Direct3D, Metal and Vulkan have no wide lines, and the spec asks for
// 1 to 2.5 dp lines, some dashed. Each segment is six vertices; `corner`
// says which end (x: 0 or 1) and which side (y: -1 or +1) a vertex is.

layout(location = 0) in vec3 p0;
layout(location = 1) in vec3 p1;
layout(location = 2) in vec2 corner;
layout(location = 3) in vec4 color;
layout(location = 4) in vec4 style;     // x: width px, y: dash px, z: gap px
layout(location = 5) in vec3 offset;    // added after the view's rotation (SceneFrame::anchored)
layout(location = 6) in vec2 shift;     // pixels on the view (x right, y down) after the projection

layout(location = 0) out vec4 vColor;
layout(location = 1) out float vDist;
layout(location = 2) out vec2 vDash;
layout(location = 3) out float vAcross;   // pixels from the line's centre, signed
layout(location = 4) out float vHalf;     // half the line's width in pixels

layout(std140, binding = 0) uniform Buf {
    mat4 mvp;
    vec4 viewport;   // xy: target size in pixels, z: 1 when drawing in linear light,
                     // w: the least coverage drawn (line.frag)
    mat4 proj;
    mat4 modelView;
} ubuf;

/* a point with the offset added as mesh.vert adds an object's place: x and y
 * on the view at the target's depth, z only in the depth */
vec4 place(vec3 p)
{
    vec4 c = ubuf.mvp * vec4(p, 1.0);
    c.xy += (ubuf.proj * vec4(offset.xy, 0.0, 0.0)).xy;
    vec4 d = ubuf.proj * vec4(0.0, 0.0, (ubuf.modelView * vec4(p, 1.0)).z + offset.z, 1.0);
    c.z = d.z / d.w * c.w;
    // as mesh.vert: the room for the text, which does not scale with the zoom
    c.xy += shift * 2.0 / ubuf.viewport.xy * vec2(1.0, -sign(ubuf.proj[1][1])) * c.w;
    return c;
}

void main()
{
    vec4 a = place(p0);
    vec4 b = place(p1);
    vec2 half_ = 0.5 * ubuf.viewport.xy;
    vec2 sa = a.xy / a.w * half_;
    vec2 sb = b.xy / b.w * half_;
    vec2 d = sb - sa;
    float len = length(d);
    vec2 dir = len > 1e-4 ? d / len : vec2(1.0, 0.0);
    vec2 n = vec2(-dir.y, dir.x);

    // one pixel wider on each side than the line, for the shader to fade
    // its edges out smoothly (multisampling alone leaves thin lines stepped)
    float halfWidth = style.x * 0.5;
    float reach = halfWidth + 1.0;
    vec4 p = corner.x < 0.5 ? a : b;
    p.xy += n * corner.y * reach / half_ * p.w;
    // a hair toward the viewer: the grid box and slab edges lie exactly on
    // voxel faces (the flat style has no bevels), and coincident depths
    // would let the face win or lose pixel by pixel
    p.z -= 5e-4 * p.w;
    gl_Position = p;

    vColor = color;
    vDist = corner.x * len;
    vDash = style.yz;
    vAcross = corner.y * reach;
    vHalf = halfWidth;
}
