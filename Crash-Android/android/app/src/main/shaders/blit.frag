#version 450
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform PC {
    vec4 rect;
    vec4 region;
} pc;
void main() { o = vec4(texture(tex, pc.region.xy + uv * pc.region.zw).rgb, 1.0); }
