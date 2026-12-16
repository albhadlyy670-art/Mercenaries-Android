#version 450
// A rectangle of VRAM pixels (port of kBlitVert): used for uploads into the high-resolution picture.
layout(push_constant) uniform PC {
    vec4 rect;     // x y w h in VRAM pixels
    vec4 region;   // normalised sub-rectangle of the source texture
} pc;
layout(location = 0) out vec2 uv;
void main() {
    vec2 p = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1));
    uv = p;
    vec2 px = pc.rect.xy + p * pc.rect.zw;
    gl_Position = vec4(px.x / 1024.0 * 2.0 - 1.0, px.y / 512.0 * 2.0 - 1.0, 0.0, 1.0);
}
