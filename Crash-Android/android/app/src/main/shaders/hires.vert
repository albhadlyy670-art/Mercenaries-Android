#version 450
// The polygon pass of the high-resolution renderer (port of kMainVert in src/glrender.cpp).
layout(location = 0) in vec2 pos;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 col;
layout(location = 3) in ivec4 a;
layout(location = 4) in ivec4 b;
layout(location = 5) in vec4 bounds;
layout(location = 6) in float w;

layout(location = 0) out vec2 vUv;
layout(location = 1) noperspective out vec3 vCol;
layout(location = 2) flat out ivec4 vA;
layout(location = 3) flat out ivec4 vB;
layout(location = 4) flat out vec4 vBounds;

void main() {
    vUv = uv; vCol = col; vA = a; vB = b; vBounds = bounds;
    // w is the polygon's depth (1 where unknown): the position is multiplied by it so that the hardware interpolates
    // the texture coordinates perspective-correctly. Row 0 of VRAM is row 0 of the image (Vulkan's -1 is the top).
    gl_Position = vec4((pos.x / 1024.0 * 2.0 - 1.0) * w, (pos.y / 512.0 * 2.0 - 1.0) * w, 0.0, w);
}
