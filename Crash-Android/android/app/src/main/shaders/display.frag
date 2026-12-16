#version 450
// Port of kFrag in src/play.cpp: shows the displayed area of the picture, with the three filter modes.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 c;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform PC {
    vec4 rect;       // xy = offset, zw = size of the displayed area in normalised texture coordinates
    vec2 area;       // displayed area in texels
    int mode;        // 0 nearest, 1 bilinear, 2 sharp bilinear (integer pre-scale, smooth edges only)
    float prescale;  // window pixels per console pixel
} pc;
void main() {
    vec2 t = uv * pc.area;
    if (pc.mode == 2) {
        vec2 fl = floor(t), fr = fract(t);
        vec2 region = vec2(0.5 - 0.5 / max(pc.prescale, 1.0));
        vec2 d = fr - 0.5;
        t = fl + (d - clamp(d, -region, region)) * max(pc.prescale, 1.0) + 0.5;
    }
    t = clamp(t, vec2(0.5), pc.area - 0.5);
    c = vec4(texture(tex, pc.rect.xy + t / pc.area * pc.rect.zw).rgb, 1.0);
}
