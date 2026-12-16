#version 450
// Port of kMainFrag in src/glrender.cpp: the PlayStation's texture lookup (palettes, texture windows, 4/8/15-bit pages)
// done in the shader against the VRAM as a 16-bit integer texture.
layout(location = 0) in vec2 vUv;
layout(location = 1) noperspective in vec3 vCol;
layout(location = 2) flat in ivec4 vA;
layout(location = 3) flat in ivec4 vB;
layout(location = 4) flat in vec4 vBounds;

layout(location = 0) out vec4 o;

layout(set = 0, binding = 0) uniform usampler2D vram;
layout(set = 0, binding = 1) uniform usampler2D propTex;   // textures of props (flag 32): four 256 x 256 pictures side by side

layout(push_constant) uniform PC {
    int texFilter;   // 0 nearest (the console's own look), 1 bilinear
} pc;

uint fetchVram(int x, int y) { return texelFetch(vram, ivec2(x & 1023, y & 511), 0).r; }

// One texel of the polygon's texture page (palette and texture window applied); 0 = transparent.
uint texel(int u, int v) {
    if ((vA.w & 32) != 0) return texelFetch(propTex, ivec2(clamp(u, 0, 1023), clamp(v, 0, 255)), 0).r;
    u &= 255; v &= 255;
    int mx = vB.z & 255, my = (vB.z >> 8) & 255, ox = vB.w & 255, oy = (vB.w >> 8) & 255;
    u = (u & ~(mx * 8)) | ((ox & mx) * 8);
    v = (v & ~(my * 8)) | ((oy & my) * 8);
    int base = vA.x * 64, row = vA.y * 256 + v;
    if (vA.z == 0) {
        uint word = fetchVram(base + u / 4, row);
        return fetchVram(vB.x + int((word >> uint((u & 3) * 4)) & 15u), vB.y);
    } else if (vA.z == 1) {
        uint word = fetchVram(base + u / 2, row);
        return fetchVram(vB.x + int((word >> uint((u & 1) * 8)) & 255u), vB.y);
    }
    return fetchVram(base + u, row);
}

vec3 rgb555(uint t) { return vec3(float(t & 31u), float((t >> 5) & 31u), float((t >> 10) & 31u)) / 31.0; }

void main() {
    vec3 c = vCol;
    if ((vA.w & 1) != 0) {
        int u = int(floor(vUv.x + 0.002));
        int v = int(floor(vUv.y + 0.002));
        uint t = texel(u, v);
        vec3 tc;
        if (pc.texFilter == 0) {
            if (t == 0u) discard;
            tc = rgb555(t);
        } else {
            // four texels around the sample point, weighted; transparent ones do not count (so edges of cut-outs stay clean)
            // and the texel indices stay inside the polygon's own texture coordinates
            vec2 p = vUv - 0.5;
            ivec2 i0 = ivec2(floor(p));
            vec2 f = p - vec2(i0);
            ivec2 lo = ivec2(floor(vBounds.xy)), hi = ivec2(max(ceil(vBounds.zw) - 1.0, floor(vBounds.xy)));
            ivec2 ia = clamp(i0, lo, hi), ib = clamp(i0 + 1, lo, hi);
            uint t00 = texel(ia.x, ia.y), t10 = texel(ib.x, ia.y), t01 = texel(ia.x, ib.y), t11 = texel(ib.x, ib.y);
            float w00 = (1.0 - f.x) * (1.0 - f.y), w10 = f.x * (1.0 - f.y), w01 = (1.0 - f.x) * f.y, w11 = f.x * f.y;
            float a00 = t00 == 0u ? 0.0 : w00, a10 = t10 == 0u ? 0.0 : w10, a01 = t01 == 0u ? 0.0 : w01, a11 = t11 == 0u ? 0.0 : w11;
            float sum = a00 + a10 + a01 + a11;
            if (sum < 0.5) discard;
            tc = (rgb555(t00) * a00 + rgb555(t10) * a10 + rgb555(t01) * a01 + rgb555(t11) * a11) / sum;
            t = f.x < 0.5 ? (f.y < 0.5 ? t00 : t01) : (f.y < 0.5 ? t10 : t11);   // the nearest texel decides the semi-transparency pass
            if (t == 0u) t = t00 | t10 | t01 | t11;
        }
        bool semiTexel = (t & 0x8000u) != 0u;
        if ((vA.w & 4) != 0 && semiTexel) discard;
        if ((vA.w & 8) != 0 && !semiTexel) discard;
        if ((vA.w & 2) == 0) tc = min(tc * vCol * 2.0, vec3(1.0));
        c = tc;
    }
    int ab = (vA.w >> 16) & 255;
    o = vec4(c, ab == 0 ? 1.0 : float(ab) / 255.0);
}
