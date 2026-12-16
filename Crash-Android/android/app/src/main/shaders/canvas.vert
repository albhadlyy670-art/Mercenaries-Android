#version 450
// Menu / HUD triangles on the 640 x 480 menu screen (port of the shader in src/ui.cpp).
layout(location = 0) in vec2 p;
layout(location = 1) in vec2 t;
layout(location = 2) in vec4 c;
layout(push_constant) uniform PC { vec2 screen; } pc;
layout(location = 0) out vec4 col;
layout(location = 1) out vec2 uv;
void main() {
    col = c; uv = t;
    gl_Position = vec4(p.x / pc.screen.x * 2.0 - 1.0, p.y / pc.screen.y * 2.0 - 1.0, 0.0, 1.0);
}
