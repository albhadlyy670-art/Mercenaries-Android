#version 450
layout(location = 0) in vec4 col;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 o;
layout(set = 0, binding = 0) uniform sampler2D tex;
void main() {
    float a = uv.x < 0.0 ? 1.0 : texture(tex, uv).r;
    o = vec4(col.rgb, col.a * a);
}
