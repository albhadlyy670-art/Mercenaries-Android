#include "gfx/vu.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx/gl.h"
#include "gfx/vif.h"

/* Row-major PS2 matrices uploaded as they are: GL reads them transposed, which makes u_lv * v the VU's v x LV. */
static const char nw_vu_vs[] =
    "#if PROGRAM == SKIN || PROGRAM == SKINXUV || PROGRAM == SKNGLASS || PROGRAM == SKNGEM\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec3 a_nrm;\n"
    "layout(location = 2) in vec2 a_uv;\n"
    "layout(location = 3) in uvec4 a_weight0;\n" /* FTOI15 */
    "layout(location = 4) in uvec4 a_weight1;\n"
    "layout(location = 5) in uvec4 a_joint0;\n"
    "layout(location = 6) in uvec4 a_joint1;\n"
    "layout(location = 7) in uvec2 a_nrmjoint;\n" /* the normal's joint, the delta count */
    "layout(location = 8) in uint a_delta;\n"
    "uniform samplerBuffer u_pool;\n"             /* the packet's palettes, a matrix as its four rows */
    "uniform samplerBuffer u_weights;\n"
    "uniform samplerBuffer u_deltas;\n"           /* the geom's deltas: x, y, z, shape */
    "uniform int u_joints;\n"                     /* the draw's first row */
    "uniform ivec2 u_blend;\n"                    /* the draw's first weight and their count */
    "#else\n"
    "layout(location = 0) in vec4 a_pos;\n" /* VF06: x, y, z, the normal's x */
    "layout(location = 1) in vec4 a_tex;\n" /* VF08 before ITOF12: u, v, the normal's y, z */
    "layout(location = 2) in vec4 a_col;\n" /* VF31 before ITOF0 */
    "#endif\n"
    "uniform mat4 u_lv;\n"
    "uniform vec4 u_diffuse;\n"
    "uniform vec4 u_ambient;\n"
    "uniform vec4 u_lightdir[3];\n"
    "uniform vec4 u_lightcol[3];\n"
    "uniform vec4 u_uvoff;\n" /* VU 0x14 u, v; the STROW row u, v (x4096) the texcoords add under STMOD 1 */
    "uniform vec4 u_sprite;\n"
    "uniform vec4 u_uv[4];\n" /* the xuv programs' VF24-27 */
    "uniform vec4 u_vu[2];\n" /* VU 0x14-0x15 */
    "#if PARTICLE\n"
    "uniform uvec4 u_ptl[132];\n" /* VU 0x3C-0xBF */
    "uniform ivec4 u_atest;\n"
    "uniform ivec2 u_texalpha;\n" /* conservative GS alpha range of the particle texture */
    "uniform int u_zero;\n" /* this pass leaves all writable buffers unchanged when As is zero */
    "#elif PROGRAM == WATER || PROGRAM == WATERUV\n"
    "uniform vec4 u_wave[32];\n" /* VU 0x1B2-0x1D1 */
    "#endif\n"
    "out vec4 v_col;\n"
    "out vec2 v_uv;\n"
    "#if GEMS\n"
    "uniform mat4 u_world;\n"
    "out vec3 v_wpos;\n"
    "out vec3 v_wnrm;\n"
    "out vec3 v_lnrm;\n"
    "#endif\n"
    "#if PROGRAM == SKIN || PROGRAM == SKINXUV || PROGRAM == SKNGLASS || PROGRAM == SKNGEM\n"
    "vec3 row(uint joint, int r)\n"
    "{\n"
    "    return texelFetch(u_pool, u_joints + int(joint) * 4 + r).xyz;\n"
    "}\n"
    "#endif\n"
    "void main()\n"
    "{\n"
    /* ptl.vsm: entry rate * (time - birth) gives corner offsets (GS units), lerped; dead before birth or past 62.9. */
    "#if PARTICLE\n"
    "    const int strip[6] = int[6](0, 1, 2, 1, 2, 3);\n"
    "    int corner = strip[gl_VertexID];\n"
    "    vec4 head = uintBitsToFloat(u_ptl[0]);\n"
    "    float t = head.w - a_pos.w;\n"
    "    float k = a_tex.w * t;\n"
    "    if (t < 0.0 || k > 62.9) {\n"
    "        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    int i = int(k) & 63;\n"
    "    float f = k - float(int(k));\n"
    "    vec4 v01 = mix(uintBitsToFloat(u_ptl[4 + 2 * i]), uintBitsToFloat(u_ptl[4 + 2 * min(i + 1, 63)]), f);\n"
    "    vec2 v2 = mix(uintBitsToFloat(u_ptl[5 + 2 * i].xy), uintBitsToFloat(u_ptl[5 + 2 * min(i + 1, 63)].xy), f);\n"
    "    vec2 offset = (corner & 1) != 0 ? v2 : v01.xy;\n"
    "    if (corner >= 2) {\n"
    "        offset += v01.zw;\n"
    "    }\n"
    "    vec3 p = a_pos.xyz + a_tex.xyz * t + vec3(0.0, head.y * t * t, 0.0);\n"
    "    gl_Position = u_lv * vec4(p, 1.0);\n"
    "    gl_Position.xy += offset * u_sprite.xy;\n"
    "    const ivec2 uv[4] = ivec2[4](ivec2(1, 0), ivec2(2, 0), ivec2(1, 2), ivec2(2, 2));\n"
    "    uvec4 corners = u_ptl[uv[corner].x];\n"
    "    uvec2 st = uv[corner].y == 0 ? corners.xy : corners.zw;\n"
    "    v_uv = vec2(st & 0x3FFFu) * u_sprite.zw;\n"
    "    v_col = vec4(u_ptl[4 + 2 * i] & 0xFFu);\n"
    /* A fading particle often cannot pass AREF: reject its primitive rather than discard every fragment of it. */
    "    int lo = min(int(v_col.a) * u_texalpha.x / 128, 255);\n"
    "    int hi = min(int(v_col.a) * u_texalpha.y / 128, 255);\n"
    "    bool anypass, allpass;\n"
    "    switch (u_atest.x) {\n"
    "    case 0: anypass = false; allpass = false; break;\n"
    "    case 1: anypass = true; allpass = true; break;\n"
    "    case 2: anypass = lo < u_atest.y; allpass = hi < u_atest.y; break;\n"
    "    case 3: anypass = lo <= u_atest.y; allpass = hi <= u_atest.y; break;\n"
    "    case 4: anypass = lo <= u_atest.y && hi >= u_atest.y; allpass = lo == u_atest.y && hi == lo; break;\n"
    "    case 5: anypass = hi >= u_atest.y; allpass = lo >= u_atest.y; break;\n"
    "    case 6: anypass = hi > u_atest.y; allpass = lo > u_atest.y; break;\n"
    "    default: anypass = lo != u_atest.y || hi != u_atest.y; allpass = hi < u_atest.y || lo > u_atest.y; break;\n"
    "    }\n"
    "    if ((u_atest.z != 0 ? allpass : !anypass) || (u_zero != 0 && hi == 0))\n"
    "        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n"
    /* faceon adds its corners in GS units before the divide; facey spans its quad along VF15 and the object's y. */
    "#elif PROGRAM == FACEON || PROGRAM == FACEY\n"
    "    vec2 corner = 1.0 - 2.0 * a_tex.xy;\n"
    "#if PROGRAM == FACEON\n"
    "    gl_Position = u_lv * vec4(a_pos.xyz, 1.0);\n"
    "    gl_Position.xy += corner * a_tex.zw * u_sprite.xy;\n"
    "#else\n"
    "    vec3 p = a_pos.xyz - corner.x * a_tex.z * u_sprite.xyz + vec3(0.0, corner.y * a_tex.w, 0.0);\n"
    "    gl_Position = u_lv * vec4(p, 1.0);\n"
    "#endif\n"
    "    v_uv = a_tex.xy;\n"
    "    v_col = a_col;\n"
    "#elif PROGRAM == SKIN || PROGRAM == SKINXUV || PROGRAM == SKNGLASS || PROGRAM == SKNGEM\n"
    /* skinmod.vsm, skin.vsm: weights are not normalised; the normal turns under the heaviest joint alone. */
    "    vec3 q = a_pos;\n"
    "    for (uint k = 0u; k < a_nrmjoint.y && u_blend.y > 0; k++) {\n"
    "        vec4 d = texelFetch(u_deltas, int(a_delta + k));\n"
    "        if (int(d.w) < u_blend.y) {\n"
    "            q += texelFetch(u_weights, u_blend.x + int(d.w)).x * d.xyz;\n"
    "        }\n"
    "    }\n"
    "    vec3 p = vec3(0.0);\n"
    "    for (int k = 0; k < 8; k++) {\n"
    "        uint j = k < 4 ? a_joint0[k] : a_joint1[k - 4];\n"
    "        float w = float(k < 4 ? a_weight0[k] : a_weight1[k - 4]) / 32768.0;\n"
    "        p += w * (q.x * row(j, 0) + q.y * row(j, 1) + q.z * row(j, 2) + row(j, 3));\n"
    "    }\n"
    "    gl_Position = u_lv * vec4(p, 1.0);\n"
    "    vec3 n = a_nrm.x * row(a_nrmjoint.x, 0) + a_nrm.y * row(a_nrmjoint.x, 1) + a_nrm.z * row(a_nrmjoint.x, 2);\n"
    "#if PROGRAM == SKNGEM\n"
    "    v_wpos = (u_world * vec4(p, 1.0)).xyz;\n"
    "    v_wnrm = mat3(u_world) * n;\n"
    "    v_lnrm = a_nrm;\n"
    "    v_col = u_diffuse;\n"
    "    v_uv = a_uv;\n"
    "#elif PROGRAM == SKIN\n"
    "    vec3 nl = max(vec3(dot(u_lightdir[0].xyz, n), dot(u_lightdir[1].xyz, n), dot(u_lightdir[2].xyz, n)), 0.0);\n"
    "    vec4 lit = u_lightcol[0] * nl.x + u_lightcol[1] * nl.y + u_lightcol[2] * nl.z;\n"
    "    v_col = vec4(min(u_diffuse.rgb * (u_ambient.rgb + lit.rgb), 255.0), u_diffuse.a);\n"
    "    v_uv = a_uv + u_uvoff.xy;\n"
    "#else\n"
    "    v_col = u_diffuse;\n"
    "    v_uv = vec2(dot(u_uv[0].xyz, n), dot(u_uv[1].xyz, n)) + u_uv[3].xy;\n"
    "#if PROGRAM == SKNGLASS\n"
    "    v_uv *= u_vu[0].z;\n"
    "#endif\n"
    "#endif\n"
    /* water.vsm (material colour, frame copy), wateruv.vsm (vertex colour, texcoords); normal's y picks the wave. */
    "#elif PROGRAM == WATER || PROGRAM == WATERUV\n"
    "    vec4 wave = u_wave[int(a_tex.z) & 31];\n"
    "    gl_Position = u_lv * vec4(a_pos.x, a_pos.y + wave.w, a_pos.z, 1.0);\n"
    "    v_uv = wave.xy * u_vu[0].z;\n"
    "#if PROGRAM == WATER\n"
    "    v_col = u_diffuse;\n"
    "#else\n"
    "    v_uv += (a_tex.xy + u_uvoff.zw) / 4096.0;\n"
    "    v_col = a_col;\n"
    "#endif\n"
    "#elif PROGRAM == GEM\n"
    "    gl_Position = u_lv * vec4(a_pos.xyz, 1.0);\n"
    "    vec3 n = vec3(a_pos.w, a_tex.zw / 4096.0);\n"
    "    v_wpos = (u_world * vec4(a_pos.xyz, 1.0)).xyz;\n"
    "    v_wnrm = mat3(u_world) * n;\n"
    "    v_lnrm = n;\n"
    "    v_col = a_col;\n"
    "    v_uv = (a_tex.xy + u_uvoff.zw) / 4096.0;\n"
    "#elif PROGRAM == TRIXUV || PROGRAM == TRIGLASS\n"
    /* trixuv.vsm: material colour, texcoords = normal in the UV matrix; triglass.vsm: those times VU 0x14.z. */
    "    gl_Position = u_lv * vec4(a_pos.xyz, 1.0);\n"
    "    vec3 n = vec3(a_pos.w, a_tex.zw / 4096.0);\n"
    "    v_col = u_diffuse;\n"
    "    v_uv = vec2(dot(u_uv[0].xyz, n), dot(u_uv[1].xyz, n)) + u_uv[3].xy;\n"
    "#if PROGRAM == TRIGLASS\n"
    "    v_uv *= u_vu[0].z;\n"
    "#endif\n"
    "#else\n"
    "    gl_Position = u_lv * vec4(a_pos.xyz, 1.0);\n"
    "    vec3 n = vec3(a_pos.w, a_tex.zw / 4096.0);\n"
    "    vec3 nl = max(vec3(dot(u_lightdir[0].xyz, n), dot(u_lightdir[1].xyz, n), dot(u_lightdir[2].xyz, n)), 0.0);\n"
    "    vec4 lit = u_lightcol[0] * nl.x + u_lightcol[1] * nl.y + u_lightcol[2] * nl.z;\n"
    "    v_uv = (a_tex.xy + u_uvoff.zw) / 4096.0;\n"
    "#if PROGRAM == TRIC\n" /* tri, tric: vertex colour plus the lit material diffuse */
    "    v_col = vec4(min(a_col.rgb + u_diffuse.rgb * (u_ambient.rgb + lit.rgb), 255.0), a_col.a);\n"
    "#elif PROGRAM == TRICU\n" /* tricu: unlit */
    "    v_col = a_col;\n"
    "#elif PROGRAM == TRICA\n" /* trica: the lights' w scale the alpha */
    "    v_col = vec4(a_col.rgb, a_col.a * min(lit.a, 1.0));\n"
    "    v_uv += u_uvoff.xy;\n"
    "#else\n" /* tricdv: the light modulates the vertex colour */
    "    v_col = vec4(min((u_ambient.rgb + lit.rgb) * a_col.rgb, 255.0), a_col.a);\n"
    "    v_uv += u_uvoff.xy;\n"
    "#endif\n"
    "#endif\n"
    "}\n";

/* The GS texture unit: CLUT lookups in GS units, CLAMP/REPEAT, the TEX1 filters and LOD over the mip levels. */
static const char nw_vu_fs[] =
    "in vec4 v_col;\n"
    "in vec2 v_uv;\n"
    "uniform usampler2D u_tex;\n"
    "uniform usampler2D u_clut;\n"
    "uniform sampler2D u_surf;\n"
    "uniform sampler2D u_depth;\n" /* a depth CLUT's: the target's Z */
    "uniform usampler2D u_zpal;\n"
    "uniform uvec4 u_zclut;\n"     /* shift, base, far, near */
    "uniform uvec3 u_zclear;\n"    /* NuLightFogClear: on, the two Z */
    "uniform int u_zalpha;\n"      /* its alpha alone over the texture's */
    "uniform int u_zad;\n"         /* the blend's Ad from it: the fog composite's vertex alpha; -1 none */
    "uniform sampler2D u_dst;\n"   /* the target, for the GS blend */
    "uniform ivec4 u_gsblend;\n"   /* ALPHA's A, B, C, D; -1: GL's blend */
    "uniform ivec4 u_texmode;\n" /* 0 untextured, 1 CLUT, 2 direct colour, 3 surface, 4 depth CLUT; MMAG; CLAMP u, v */
    "uniform ivec4 u_texlod;\n"  /* MMIN, MXL, L, K (1/16) */
    "uniform int u_filter;\n"    /* NwTexFilter */
    "uniform int u_tcc;\n"
    "uniform int u_ascolour;\n" /* the blend needs As as the source colour */
    "uniform ivec4 u_atest;\n"  /* ATST (1 ALWAYS without ATE), AREF, the pass keeps the failing pixels */
    "uniform vec4 u_vu[2];\n"   /* VU 0x14-0x15 */
    "uniform vec4 u_frag;\n"    /* the pixel's GS coordinates */
    "out vec4 o_col;\n"
    "ivec2 tex_size(int lod)\n"
    "{\n"
    "#if PARTICLE\n"
    "    return textureSize(u_tex, lod);\n"
    "#else\n"
    "    return u_texmode.x == 3 ? textureSize(u_surf, 0) : textureSize(u_tex, lod);\n"
    "#endif\n"
    "}\n"
    /* % of a negative is undefined; a surface at an internal scale of 3 is no power of two. */
    "int wrap(int p, int n)\n"
    "{\n"
    "#if PROGRAM == PTL\n"
    "    return p & (n - 1);\n"
    "#else\n"
    "    return p >= 0 ? p % n : n - 1 - (-1 - p) % n;\n"
    "#endif\n"
    "}\n"
    "vec4 texel(ivec2 p, int lod)\n"
    "{\n"
    "    ivec2 size = tex_size(lod);\n"
    "    p = ivec2(u_texmode.z != 0 ? clamp(p.x, 0, size.x - 1) : wrap(p.x, size.x),\n"
    "              u_texmode.w != 0 ? clamp(p.y, 0, size.y - 1) : wrap(p.y, size.y));\n"
    "#if PARTICLE\n"
    "    return vec4(texelFetch(u_tex, p, lod));\n"
    "#else\n"
    "    if (u_texmode.x == 3) {\n"
    "        vec4 s = texelFetch(u_surf, ivec2(p.x, size.y - 1 - p.y), 0);\n"
    "        return floor(vec4(s.rgb * 255.0, s.a * 128.0) + 0.5);\n"
    "    }\n"
    "    uvec4 c = texelFetch(u_tex, p, lod);\n"
    "    return vec4(u_texmode.x == 2 ? c : texelFetch(u_clut, ivec2(int(c.r), 0), 0));\n"
    "#endif\n"
    "}\n"
    "vec4 sample_level(vec2 uv, int lod, bool bilinear)\n"
    "{\n"
    "    vec2 t = uv * vec2(tex_size(lod));\n"
    "    if (!bilinear) {\n"
    "        return texel(ivec2(floor(t)), lod);\n"
    "    }\n"
    "    t -= 0.5;\n"
    "    ivec2 i = ivec2(floor(t));\n"
    "    vec2 f = t - floor(t);\n"
    "    return mix(mix(texel(i, lod), texel(i + ivec2(1, 0), lod), f.x),\n"
    "               mix(texel(i + ivec2(0, 1), lod), texel(i + 1, lod), f.x), f.y);\n"
    "}\n"
    "bool bilerp(bool gs)\n"
    "{\n"
    "    return u_filter == 0 || u_texmode.x >= 3 ? gs : u_filter == 2;\n"
    "}\n"
    /* TEX1 with LCM 0: LOD = log2(1/Q) << L + K; MMAG up to LOD 0, MMIN past it. */
    "vec4 sample_gs(vec2 uv)\n"
    "{\n"
    "#if PROGRAM == PTL\n"
    "    return sample_level(uv, 0, true);\n"
    "#else\n"
    "    float lod = log2(1.0 / gl_FragCoord.w) * float(1 << u_texlod.z) + float(u_texlod.w) / 16.0;\n"
    "    if (lod <= 0.0 || u_texlod.x < 2) {\n"
    "        return sample_level(uv, 0, bilerp((lod <= 0.0 ? u_texmode.y : u_texlod.x) == 1));\n"
    "    }\n"
    "    bool bilinear = bilerp(u_texlod.x >= 4);\n"
    "    lod = min(lod, float(u_texlod.y));\n"
    "    if (u_texlod.x == 3 || u_texlod.x == 5) {\n"
    "        int l0 = int(lod);\n"
    "        return mix(sample_level(uv, l0, bilinear), sample_level(uv, min(l0 + 1, u_texlod.y), bilinear),\n"
    "                   fract(lod));\n"
    "    }\n"
    "    return sample_level(uv, min(int(lod + 0.5), u_texlod.y), bilinear);\n"
    "#endif\n"
    "}\n"
    "vec4 filtered(vec2 st)\n"
    "{\n"
    "    return floor(texture(u_surf, vec2(st.x, 1.0 - st.y)) * vec4(255.0, 255.0, 255.0, 128.0) + 0.5);\n"
    "}\n"
    /* The GS Z under the pixel, back from the depth the GS matrix (src/gfx/backend.c) gave it. */
    "vec4 zclut()\n"
    "{\n"
    "    float d = texelFetch(u_depth, ivec2(gl_FragCoord.xy), 0).r;\n"
    "    uint z = uint((1.0 - d) * 8388607.0 + 0.5);\n"
    "    uint i = z < u_zclut.y ? u_zclut.z\n"
    "           : z - u_zclut.y >= (256u << u_zclut.x) ? u_zclut.w : (z >> u_zclut.x) & 0xFFu;\n"
    "    vec4 t = vec4(texelFetch(u_zpal, ivec2(int(i & 0xFFu), 0), 0));\n"
    "    if (i == 0x100u) {\n"
    "        t = vec4(0.0);\n"
    "    } else if (i == 0x200u) {\n"
    "        t = vec4(texelFetch(u_zpal, ivec2(int((z >> u_zclut.x) & 0xFFu), 0), 0));\n"
    "    }\n"
    "    if (u_zclear.x == 1u && t.a < 128.0 && z <= u_zclear.y) {\n"
    "        t.a = 128.0;\n"
    "    }\n"
    "    if (u_zclear.x == 1u && t.a >= 128.0 && z >= u_zclear.z) {\n"
    "        t.a = 0.0;\n"
    "    }\n"
    "    if (u_zclear.x == 2u && t.a >= 128.0 && ((u_zclear.y != 0u && z <= u_zclear.y) ||\n"
    "                                           (u_zclear.z != 0u && z >= u_zclear.z))) {\n"
    "        t = vec4(0.0);\n"
    "    }\n"
    "    return t;\n"
    "}\n"
    "bool atest(int a)\n"
    "{\n"
    "    switch (u_atest.x) {\n"
    "    case 0: return false;\n"
    "    case 1: return true;\n"
    "    case 2: return a < u_atest.y;\n"
    "    case 3: return a <= u_atest.y;\n"
    "    case 4: return a == u_atest.y;\n"
    "    case 5: return a >= u_atest.y;\n"
    "    case 6: return a > u_atest.y;\n"
    "    default: return a != u_atest.y;\n"
    "    }\n"
    "}\n"
    /* TFX MODULATE in GS units (0x80 = 1.0): Cf = Cv * Ct >> 7, Af the same with TCC; untextured Cf = Cv. */
    "void main()\n"
    "{\n"
    "    vec4 c = clamp(floor(v_col + 1.0 / 256.0), 0.0, 255.0);\n"
    /* Per pixel rather than per vertex as the VU, so the frame-copy texcoords hold on vertices GPU clipping makes. */
    "#if PROGRAM == WATER || PROGRAM == TRIGLASS || PROGRAM == SKNGLASS\n"
    "    vec2 gs = gl_FragCoord.xy * u_frag.xy + u_frag.zw;\n"
    "#if PROGRAM == WATER\n"
    "    vec2 st = min((gs + u_vu[1].zw * 8.0 - 32768.0) * u_vu[1].xy + v_uv, (u_vu[1].zw - 1.0) * u_vu[1].xy * 16.0);\n"
    "#else\n"
    "    vec2 st = min(gs * u_vu[1].xy + u_vu[0].xy + v_uv, u_vu[1].zw);\n"
    "#endif\n"
    "#else\n"
    "    vec2 st = v_uv;\n"
    "#endif\n"
    "    if (u_texmode.x != 0) {\n"
    "#if PARTICLE\n"
    "        vec4 t = floor(sample_gs(st));\n"
    "#else\n"
    "        vec4 t = u_texmode.x == 4 ? zclut() : u_texmode.x == 5 ? filtered(st) : floor(sample_gs(st));\n"
    "        if (u_zalpha != 0) {\n"
    "            t.a = zclut().a;\n"
    "        }\n"
    "#endif\n"
    "        c.rgb = min(floor(c.rgb * t.rgb / 128.0), 255.0);\n"
    "        c.a = u_tcc != 0 ? min(floor(c.a * t.a / 128.0), 255.0) : c.a;\n"
    "    }\n"
    "    if (atest(int(c.a)) == (u_atest.z != 0)) {\n"
    "        discard;\n"
    "    }\n"
    /* ((A - B) * C >> 7) + D clamped, A, B and D Cs, Cd or 0, C As, Ad or FIX (0 here); the frame keeps As. */
    "#if !PARTICLE\n"
    "    if (u_gsblend.x >= 0) {\n"
    "        vec4 d = texelFetch(u_dst, ivec2(gl_FragCoord.xy), 0);\n"
    "        vec3 cd = floor(d.rgb * 255.0 + 0.5);\n"
    "        vec3 col[3] = vec3[3](c.rgb, cd, vec3(0.0));\n"
    "        float ad = u_zad >= 0 ? min(floor(float(u_zad) * zclut().a / 128.0), 255.0) : floor(d.a * 128.0 + 0.5);\n"
    "        float k[3] = float[3](c.a, ad, 0.0);\n"
    "        vec3 r = floor((col[u_gsblend.x] - col[u_gsblend.y]) * k[u_gsblend.z] / 128.0) + col[u_gsblend.w];\n"
    "        o_col = vec4(clamp(r, 0.0, 255.0) / 255.0, c.a / 128.0);\n"
    "        return;\n"
    "    }\n"
    "#endif\n"
    "    o_col = vec4(u_ascolour != 0 ? vec3(c.a / 128.0) : c.rgb / 255.0, c.a / 128.0);\n"
    "}\n";

static const char nw_gem_fs[] =
    "in vec3 v_wpos;\n"
    "in vec3 v_wnrm;\n"
    "in vec3 v_lnrm;\n"
    "uniform sampler2D u_dst;\n"
    "uniform mat4 u_world;\n"
    "uniform mat4 u_vp;\n"
    "uniform vec3 u_eye;\n"
    "uniform mat3 u_cam;\n"
    "uniform vec3 u_tint;\n"
    "uniform ivec3 u_gem;\n"
    "uniform vec4 u_viewport;\n"
    "out vec4 o_col;\n"
    "\n"
    "const int CRYSTAL = 1, CLEAR = 2, COLOUR = 3, RELIC = 4;\n"
    "const int BODY = 1, METAL = 2;\n"
    "\n"
    /* A world point's pixel on the target, kept inside the view. */
    "vec2 screen_of(vec3 p)\n"
    "{\n"
    "    vec4 c = u_vp * vec4(p, 1.0);\n"
    "    vec2 ndc = c.xy / max(c.w, 1e-4);\n"
    "    return clamp(u_viewport.xy + (ndc * 0.5 + 0.5) * u_viewport.zw, u_viewport.xy + 1.0,\n"
    "                 u_viewport.xy + u_viewport.zw - 2.0);\n"
    "}\n"
    "\n"
    "vec3 backdrop(vec2 px)\n"
    "{\n"
    "    return texelFetch(u_dst, ivec2(px), 0).rgb;\n"
    "}\n"
    "\n"
    "vec3 backdrop_soft(vec2 px, float r)\n"
    "{\n"
    "    vec3 c = backdrop(px) * 0.4;\n"
    "    c += (backdrop(px + vec2(r, 0.0)) + backdrop(px - vec2(r, 0.0))) * 0.15;\n"
    "    c += (backdrop(px + vec2(0.0, r)) + backdrop(px - vec2(0.0, r))) * 0.15;\n"
    "    return c;\n"
    "}\n"
    "\n"
    "float shine = 1.0;\n"
    "\n"
    "float box(vec3 v, vec3 dir, float soft, float hot)\n"
    "{\n"
    "    float d = dot(v, normalize(dir));\n"
    "    return (smoothstep(soft, 0.985, d) * 0.6 + smoothstep(hot, 0.997, d) * 2.4) * shine;\n"
    "}\n"
    "\n"
    /* A camera-turned studio: a floor, a sky warmer to the left and tinted by the level, three soft boxes. */
    "vec3 studio(vec3 d, vec3 level)\n"
    "{\n"
    "    vec3 v = vec3(dot(d, u_cam[0]), dot(d, u_cam[1]), dot(d, u_cam[2]));\n"
    "    vec3 c = mix(vec3(0.10, 0.10, 0.13), vec3(0.62, 0.66, 0.78), smoothstep(-0.6, 0.9, v.y));\n"
    "    c *= mix(vec3(1.08, 0.98, 0.88), vec3(0.88, 0.97, 1.10), 0.5 + 0.5 * v.x);\n"
    "    c = mix(c, level * (0.5 + 0.9 * smoothstep(-0.6, 0.9, v.y)), 0.3);\n"
    "    c += vec3(2.6, 2.5, 2.3) * box(v, vec3(-0.55, 0.62, -0.55), 0.80, 0.975);\n"
    "    c += vec3(1.5, 1.7, 2.0) * box(v, vec3(0.72, 0.32, -0.42), 0.84, 0.98);\n"
    "    c += vec3(1.8) * box(v, vec3(0.1, 0.35, 0.93), 0.86, 0.985);\n"
    "    c += vec3(0.5) * exp(-abs(v.y - 0.05) * 14.0);\n"
    "    return c;\n"
    "}\n"
    "\n"
    "float hash(vec3 p)\n"
    "{\n"
    "    return fract(sin(dot(p, vec3(12.9898, 78.233, 37.719))) * 43758.5453);\n"
    "}\n"
    "\n"
    /* Highlights past white spill into the other channels, then roll off. */
    "vec3 knee(vec3 c)\n"
    "{\n"
    "    vec3 over = max(c - 1.0, 0.0);\n"
    "    c += vec3(over.r + over.g + over.b) * 0.25;\n"
    "    return mix(c, 0.85 + 0.15 * (1.0 - exp(-(c - 0.85) * 4.0)), step(0.85, c));\n"
    "}\n"
    "\n"
    "void main()\n"
    "{\n"
    "    int kind = u_gem.x, role = u_gem.y;\n"
        /* menus and the HUD: dimmer, with soft highlights */
    "    bool panel = u_gem.z != 0;\n"
    "    shine = panel ? 0.35 : 1.0;\n"
    "    vec3 P = v_wpos;\n"
    "    vec3 V = normalize(u_eye - P);\n"
        /* The flat facet the pixel is on, and a slight dome over the whole stone so a facet is not one colour. */
    "    vec3 Ng = cross(dFdx(P), dFdy(P));\n"
    "    Ng = dot(Ng, Ng) > 0.0 ? normalize(Ng) : V;\n"
    "    Ng = dot(Ng, V) < 0.0 ? -Ng : Ng;\n"
    "    vec3 Nv = normalize(v_wnrm);\n"
    "    Nv = dot(Nv, V) < 0.0 ? -Nv : Nv;\n"
    "    vec3 dome = P - (u_world * vec4(0.0, 0.0, 0.0, 1.0)).xyz;\n"
    "    dome = dot(dome, dome) > 0.0 ? normalize(dome) : Ng;\n"
    "    float NdotV = clamp(dot(Ng, V), 0.0, 1.0);\n"
    "    float r = u_viewport.w * 0.06;\n"
    "    vec2 lo = u_viewport.xy + 1.0, hi = u_viewport.xy + u_viewport.zw - 2.0;\n"
    "    vec3 level = (backdrop(clamp(gl_FragCoord.xy + vec2(r, 0.0), lo, hi)) +\n"
    "                  backdrop(clamp(gl_FragCoord.xy - vec2(r, 0.0), lo, hi)) +\n"
    "                  backdrop(clamp(gl_FragCoord.xy + vec2(0.0, r), lo, hi)) +\n"
    "                  backdrop(clamp(gl_FragCoord.xy - vec2(0.0, r), lo, hi))) * 0.25;\n"
    "    vec3 col;\n"
    "\n"
    "    if (role == METAL) {\n"
    "        vec3 N = normalize(mix(Ng, Nv, 0.8) + dome * 0.15);\n"
    "        float nv = clamp(dot(N, V), 0.0, 1.0);\n"
    "        vec3 R = reflect(-V, N);\n"
            /* the relic tiers by their diffuse: platinum grey, gold, sapphire */
    "        vec3 t = u_tint / max(max(u_tint.r, u_tint.g), max(u_tint.b, 0.05));\n"
    "        bool platinum = t.g > 0.95 && t.b > 0.95, gold = t.r > 0.95 && t.b < 0.3;\n"
    "        vec3 f0 = platinum ? vec3(0.92, 0.92, 0.95) : gold ? vec3(1.0, 0.66, 0.06) : vec3(0.10, 0.30, 1.0);\n"
    "        vec3 F = f0 + (mix(vec3(1.0), f0, platinum ? 0.0 : 0.65) - f0) * pow(1.0 - nv, 5.0);\n"
    "        float env = dot(studio(R, level), vec3(0.3, 0.5, 0.2));\n"
    "        vec3 around = backdrop_soft(screen_of(P + R * 0.9), 3.0);\n"
    "        col = F * (env * 1.2 + dot(around, vec3(0.3, 0.5, 0.2)) * 0.35);\n"
    "        if (platinum) {\n"
    "            col += f0 * around * 0.12;\n"
    "        } else {\n"
    "            col = max(mix(vec3(dot(col, vec3(0.3, 0.5, 0.2))), col, gold ? 1.5 : 1.8), 0.0) * 1.15;\n"
    "            float top = max(col.r, max(col.g, col.b));\n"
    "            col = top > 1.0 ? mix(col, col / top, 0.7) : col;\n"
    "        }\n"
    "        o_col = vec4(knee(col * (panel ? 0.82 : 1.0)), 1.0);\n"
    "        return;\n"
    "    }\n"
    "\n"
    "    vec3 N = normalize(Ng + dome * 0.28);\n"
    "    vec3 R = reflect(-V, N);\n"
    "    vec3 tint = kind == CLEAR ? vec3(1.0, 0.985, 0.96) : u_tint / max(max(u_tint.r, u_tint.g), max(u_tint.b, 0.05));\n"
        /* a coloured stone a little deeper than its material */
    "    if (kind != CLEAR) {\n"
    "        tint = clamp(mix(vec3(dot(tint, vec3(0.3, 0.5, 0.2))), tint, 1.25), 0.0, 1.0);\n"
    "        tint /= max(max(tint.r, tint.g), max(tint.b, 0.05));\n"
    "    }\n"
    "    float f0 = kind == CLEAR ? 0.17 : 0.09;\n"
    "    float F = f0 + (1.0 - f0) * pow(1.0 - NdotV, 5.0);\n"
    "    float thick = kind == CRYSTAL ? 0.25 : 0.18;\n"
        /* the backdrop through the stone, each channel bent a little more (dispersion) */
    "    float spread = kind == CLEAR ? 0.08 : 0.04;\n"
    "    vec3 through;\n"
    "    through.r = backdrop(screen_of(P + refract(-V, Ng, 1.0 / 1.52) * thick)).r;\n"
    "    through.g = backdrop(screen_of(P + refract(-V, Ng, 1.0 / (1.52 + spread)) * thick)).g;\n"
    "    through.b = backdrop(screen_of(P + refract(-V, Ng, 1.0 / (1.52 + 2.0 * spread)) * thick)).b;\n"
        /* light bounced off a pavilion facet and out through the crown */
    "    float facet = hash(floor(normalize(v_lnrm) * 7.0 + 0.5));\n"
    "    vec3 T = refract(-V, N, 1.0 / 1.6);\n"
    "    vec3 Nb = normalize(vec3(-Ng.x, -abs(Ng.y) - 0.6, -Ng.z) + (facet - 0.5) * 0.6);\n"
    "    vec3 inner = studio(reflect(T, Nb), level);\n"
    "    vec3 absorb = mix(vec3(1.0), tint, 0.6 + 0.25 * (1.0 - NdotV));\n"
    "    vec3 body = (through * 0.78 + inner * 0.3) * absorb;\n"
        /* a coloured stone shows the light behind it in its own colour: see-through, not tinted glass */
    "    if (kind != CLEAR) {\n"
    "        vec3 deep = mix(vec3(1.0), tint, 0.85 + 0.15 * (1.0 - NdotV));\n"
    "        body = tint * dot(through, vec3(0.3, 0.5, 0.2)) * 1.4 + through * deep * 0.25 + inner * tint * 0.28 +\n"
    "               tint * 0.07;\n"
    "    }\n"
    "    vec3 refl = studio(R, level);\n"
    "    vec3 around = backdrop_soft(screen_of(P + R * 0.6), 2.0);\n"
    "    col = mix(body, mix(refl, around * 1.3, 0.2), F) + refl * 0.04;\n"
    "    o_col = vec4(knee(col * (panel ? 0.82 : 1.0)), 1.0);\n"
    "}\n";

static struct {
    GLuint prog;
    GLint lv, diffuse, ambient, lightdir, lightcol, uvoff, sprite, texmode, texlod, tcc, ascolour, atest, joints, blend,
        uv, ptl, zclut, zclear, zalpha, zad, gsblend, vu, frag, wave, filter, texalpha, zero;
    GLint world, vp, eye, cam, tint, gem, viewport;
} nw_vu[NW_VU_PROGRAMS];
static NwTexFilter nw_vu_filter_mode;

static GLuint nw_vu_shader(GLenum type, NwVuProgram program, const char *src)
{
    static const char *const names[NW_VU_PROGRAMS] = { "TRIC",    "TRICU", "TRICA", "TRICDV",  "FACEON",
                                                       "FACEY",   "SKIN",  "TRIXUV", "SKINXUV", "PTL",
                                                       "WATER", "WATERUV", "TRIGLASS", "SKNGLASS", "PTL_GENERAL",
                                                       "GEM",     "SKNGEM" };
    char head[1024];
    int n = SDL_snprintf(head, sizeof(head), NW_GLSL_HEADER);
    for (int i = 0; i < NW_VU_PROGRAMS; i++) {
        n += SDL_snprintf(head + n, sizeof(head) - (size_t)n, "#define %s %d\n", names[i], i);
    }
    SDL_snprintf(head + n, sizeof(head) - (size_t)n,
                  "#define PROGRAM %d\n#define PARTICLE (PROGRAM == PTL || PROGRAM == PTL_GENERAL)\n"
                  "#define GEMS (PROGRAM == GEM || PROGRAM == SKNGEM)\n", (int)program);
    const GLchar *parts[2] = { head, src };
    GLuint s = glCreateShader(type);
    GLint ok = 0;
    glShaderSource(s, 2, parts, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        SDL_SetError("vu: shader: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static bool nw_vu_link(NwVuProgram program)
{
    GLuint vs = nw_vu_shader(GL_VERTEX_SHADER, program, nw_vu_vs);
    bool gem = program == NW_VU_GEM || program == NW_VU_SKNGEM;
    GLuint fs = vs ? nw_vu_shader(GL_FRAGMENT_SHADER, program, gem ? nw_gem_fs : nw_vu_fs) : 0;
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    GLint ok = 0;
    GLuint p = nw_vu[program].prog = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        return SDL_SetError("vu: program: %s", log);
    }
    nw_vu[program].lv = glGetUniformLocation(p, "u_lv");
    nw_vu[program].diffuse = glGetUniformLocation(p, "u_diffuse");
    nw_vu[program].ambient = glGetUniformLocation(p, "u_ambient");
    nw_vu[program].lightdir = glGetUniformLocation(p, "u_lightdir");
    nw_vu[program].lightcol = glGetUniformLocation(p, "u_lightcol");
    nw_vu[program].uvoff = glGetUniformLocation(p, "u_uvoff");
    nw_vu[program].sprite = glGetUniformLocation(p, "u_sprite");
    nw_vu[program].texmode = glGetUniformLocation(p, "u_texmode");
    nw_vu[program].texlod = glGetUniformLocation(p, "u_texlod");
    nw_vu[program].tcc = glGetUniformLocation(p, "u_tcc");
    nw_vu[program].ascolour = glGetUniformLocation(p, "u_ascolour");
    nw_vu[program].atest = glGetUniformLocation(p, "u_atest");
    nw_vu[program].joints = glGetUniformLocation(p, "u_joints");
    nw_vu[program].blend = glGetUniformLocation(p, "u_blend");
    nw_vu[program].uv = glGetUniformLocation(p, "u_uv");
    nw_vu[program].ptl = glGetUniformLocation(p, "u_ptl");
    nw_vu[program].zclut = glGetUniformLocation(p, "u_zclut");
    nw_vu[program].zclear = glGetUniformLocation(p, "u_zclear");
    nw_vu[program].zalpha = glGetUniformLocation(p, "u_zalpha");
    nw_vu[program].zad = glGetUniformLocation(p, "u_zad");
    nw_vu[program].gsblend = glGetUniformLocation(p, "u_gsblend");
    nw_vu[program].vu = glGetUniformLocation(p, "u_vu");
    nw_vu[program].frag = glGetUniformLocation(p, "u_frag");
    nw_vu[program].wave = glGetUniformLocation(p, "u_wave");
    nw_vu[program].filter = glGetUniformLocation(p, "u_filter");
    nw_vu[program].texalpha = glGetUniformLocation(p, "u_texalpha");
    nw_vu[program].zero = glGetUniformLocation(p, "u_zero");
    nw_vu[program].world = glGetUniformLocation(p, "u_world");
    nw_vu[program].vp = glGetUniformLocation(p, "u_vp");
    nw_vu[program].eye = glGetUniformLocation(p, "u_eye");
    nw_vu[program].cam = glGetUniformLocation(p, "u_cam");
    nw_vu[program].tint = glGetUniformLocation(p, "u_tint");
    nw_vu[program].gem = glGetUniformLocation(p, "u_gem");
    nw_vu[program].viewport = glGetUniformLocation(p, "u_viewport");
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "u_tex"), 0);
    glUniform1i(glGetUniformLocation(p, "u_clut"), 1);
    glUniform1i(glGetUniformLocation(p, "u_surf"), 2);
    glUniform1i(glGetUniformLocation(p, "u_pool"), 3);
    glUniform1i(glGetUniformLocation(p, "u_weights"), 4);
    glUniform1i(glGetUniformLocation(p, "u_deltas"), 5);
    glUniform1i(glGetUniformLocation(p, "u_depth"), 6);
    glUniform1i(glGetUniformLocation(p, "u_zpal"), 7);
    glUniform1i(glGetUniformLocation(p, "u_dst"), 8);
    return true;
}

static const char nw_vu_silhouette_fs[] =
    "out vec4 o_col;\n"
    "void main()\n"
    "{\n"
    "    o_col = vec4(1.0, 1.0, 1.0, 0.25);\n"
    "}\n";

static struct {
    GLuint prog;
    GLint lv, joints, blend;
} nw_vu_sil[2];

static bool nw_vu_silhouette_link(bool skin)
{
    NwVuProgram program = skin ? NW_VU_SKIN : NW_VU_TRICU;
    GLuint vs = nw_vu_shader(GL_VERTEX_SHADER, program, nw_vu_vs);
    GLuint fs = vs ? nw_vu_shader(GL_FRAGMENT_SHADER, program, nw_vu_silhouette_fs) : 0;
    if (!fs) {
        glDeleteShader(vs);
        return false;
    }
    GLint ok = 0;
    GLuint p = nw_vu_sil[skin].prog = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        return SDL_SetError("vu: program: %s", log);
    }
    nw_vu_sil[skin].lv = glGetUniformLocation(p, "u_lv");
    nw_vu_sil[skin].joints = glGetUniformLocation(p, "u_joints");
    nw_vu_sil[skin].blend = glGetUniformLocation(p, "u_blend");
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "u_pool"), 3);
    glUniform1i(glGetUniformLocation(p, "u_weights"), 4);
    glUniform1i(glGetUniformLocation(p, "u_deltas"), 5);
    return true;
}

bool nw_vu_init(void)
{
    for (int i = 0; i < NW_VU_PROGRAMS; i++) {
        if (!nw_vu_link((NwVuProgram)i)) {
            nw_vu_shutdown();
            return false;
        }
    }
    if (!nw_vu_silhouette_link(false) || !nw_vu_silhouette_link(true)) {
        nw_vu_shutdown();
        return false;
    }
    return true;
}

void nw_vu_shutdown(void)
{
    for (int i = 0; i < NW_VU_PROGRAMS; i++) {
        glDeleteProgram(nw_vu[i].prog);
        nw_vu[i].prog = 0;
    }
    for (int i = 0; i < 2; i++) {
        glDeleteProgram(nw_vu_sil[i].prog);
        nw_vu_sil[i].prog = 0;
    }
}

void nw_vu_silhouette(bool skin, const float lv[16], uint32_t joints)
{
    glUseProgram(nw_vu_sil[skin].prog);
    glUniformMatrix4fv(nw_vu_sil[skin].lv, 1, GL_FALSE, lv);
    if (skin) {
        glUniform1i(nw_vu_sil[skin].joints, (GLint)joints * 4);
        glUniform2i(nw_vu_sil[skin].blend, 0, 0);
    }
}

NwVuProgram nw_vu_program(const char *package)
{
    static const struct {
        const char *name;
        NwVuProgram program;
    } map[] = {
        { "vu_load_tricu_mpg", NW_VU_TRICU },
        { "vu_load_trica_mpg", NW_VU_TRICA },
        { "vu_load_tricdv_mpg", NW_VU_TRICDV },
        { "vu_load_xformuv_mpg", NW_VU_TRIXUV },
        { "vu_load_fx2_mpg", NW_VU_TRICU }, /* its triangles at MSCAL 0x306: vertex colour, unlit */
        { "vu_load_water_mpg", NW_VU_WATER },
        { "vu_load_wateruv_mpg", NW_VU_WATERUV },
        { "vu_load_glass_mpg", NW_VU_TRIGLASS },
    };
    for (size_t i = 0; package && i < SDL_arraysize(map); i++) {
        if (strcmp(package, map[i].name) == 0) {
            return map[i].program;
        }
    }
    return NW_VU_TRIC;
}

NwVuProgram nw_vu_skin_program(const char *package)
{
    if (package && strcmp(package, "vu_load_tri_mpg") == 0) {
        return NW_VU_SKIN;
    }
    if (package && strcmp(package, "vu_load_glass_mpg") == 0) {
        return NW_VU_SKNGLASS;
    }
    return package && strcmp(package, "vu_load_xformuv_mpg") == 0 ? NW_VU_SKINXUV : NW_VU_PROGRAMS;
}

void nw_vu_skin(NwVuProgram program, uint32_t joints, uint32_t weights, uint32_t nweights)
{
    glUniform1i(nw_vu[program].joints, (GLint)joints * 4);
    glUniform2i(nw_vu[program].blend, (GLint)weights, (GLint)nweights);
}

void nw_vu_waves(const float waves[32][4])
{
    for (int program = NW_VU_WATER; program <= NW_VU_WATERUV; program++) {
        glUseProgram(nw_vu[program].prog);
        glUniform4fv(nw_vu[program].wave, 32, waves[0]);
    }
}

void nw_vu_ptl(NwVuProgram program, const uint32_t image[132][4])
{
    glUniform4uiv(nw_vu[program].ptl, 132, image[0]);
}

NwVuProgram nw_vu_particle_program(const NwVuTexture *texture, const NwMtlState *state)
{
    bool bilinear = nw_vu_filter_mode == NW_FILTER_BILINEAR ||
                    (nw_vu_filter_mode == NW_FILTER_RETAIL && state->mmag == 1 && state->mmin == 1);
    return texture && texture->power_of_two && state->mmin < 2 && bilinear ? NW_VU_PTL : NW_VU_PTL_GENERAL;
}

uint32_t nw_vu_use(NwVuProgram program, const NwVuObject *o, const NwVuMaterial *m, NwMtlPass pass[2])
{
    glUseProgram(nw_vu[program].prog);
    glUniformMatrix4fv(nw_vu[program].lv, 1, GL_FALSE, o->lv);
    glUniform4fv(nw_vu[program].diffuse, 1, m->diffuse);
    glUniform4fv(nw_vu[program].ambient, 1, o->ambient);
    glUniform4fv(nw_vu[program].lightdir, 3, o->lightdir[0]);
    glUniform4fv(nw_vu[program].lightcol, 3, o->lightcol[0]);
    glUniform4fv(nw_vu[program].uvoff, 1, m->uvoff);
    glUniform4fv(nw_vu[program].sprite, 1, o->sprite);
    glUniform4fv(nw_vu[program].uv, 4, o->uv[0]);
    glUniform4fv(nw_vu[program].vu, 2, m->vu);
    glUniform4fv(nw_vu[program].frag, 1, o->frag);
    const NwVuZClut *z = m->zclut;
    bool zonly = z && !z->alpha && !z->ad;
    bool textured = !zonly && m->tex && m->tex->index;
    glUniform4i(nw_vu[program].texmode,
                zonly      ? 4
                : textured ? (m->tex->surface ? (m->tex->filtered ? 5 : 3) : m->tex->clut ? 1 : 2)
                           : 0,
                m->state.mmag, m->state.wms == 1, m->state.wmt == 1);
    glUniform4i(nw_vu[program].texlod, m->state.mmin, m->state.mxl, m->state.l, m->state.k);
    glUniform1i(nw_vu[program].filter, (GLint)nw_vu_filter_mode);
    glUniform1i(nw_vu[program].tcc, (z && !z->ad) || (textured && m->tex->tcc));
    bool particle = program == NW_VU_PTL || program == NW_VU_PTL_GENERAL;
    if (particle) {
        bool alpha = textured && m->tex->tcc;
        glUniform2i(nw_vu[program].texalpha, alpha ? m->tex->alpha_min : 128, alpha ? m->tex->alpha_max : 128);
    }
    glUniform1i(nw_vu[program].zalpha, z && z->alpha);
    glUniform1i(nw_vu[program].zad, z && z->ad ? z->ad - 1 : -1);
    if (z) {
        glUniform4ui(nw_vu[program].zclut, z->shift, z->base, z->far, z->near);
        glUniform3ui(nw_vu[program].zclear, z->clear[0], z->clear[1], z->clear[2]);
        glActiveTexture(GL_TEXTURE0 + 6);
        glBindTexture(GL_TEXTURE_2D, z->depth);
        glActiveTexture(GL_TEXTURE0 + 7);
        glBindTexture(GL_TEXTURE_2D, z->clut);
        glActiveTexture(GL_TEXTURE0);
    }
    NwMtlBlend b = { 0 };
    uint8_t a = m->state.alpha;
    if (m->state.abe && m->dst) {
        glDisable(GL_BLEND);
        glUniform4i(nw_vu[program].gsblend, a & 3, (a >> 2) & 3, (a >> 4) & 3, (a >> 6) & 3);
        glActiveTexture(GL_TEXTURE0 + 8);
        glBindTexture(GL_TEXTURE_2D, m->dst->index);
        glActiveTexture(GL_TEXTURE0);
    } else if (m->state.abe && nw_mtl_blend(m->state.alpha, &b)) {
        static const GLenum ops[] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT };
        static const GLenum factors[] = { GL_ZERO,      GL_ONE,       GL_SRC_ALPHA,          GL_ONE_MINUS_SRC_ALPHA,
                                          GL_DST_COLOR, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA };
        glEnable(GL_BLEND);
        glBlendEquationSeparate(ops[b.op], GL_FUNC_ADD);
        /* The GS writes As to the frame's alpha unblended. */
        glBlendFuncSeparate(factors[b.src], factors[b.dst], GL_ONE, GL_ZERO);
    } else {
        glDisable(GL_BLEND);
    }
    if (!m->state.abe || !m->dst) {
        glUniform4i(nw_vu[program].gsblend, -1, -1, -1, -1);
    }
    glUniform1i(nw_vu[program].ascolour, m->state.abe && b.as_colour);
    /* The GS keeps the larger z; the screen matrices give GL the smaller one for the nearer point. */
    static const GLenum ztst[4] = { GL_NEVER, GL_ALWAYS, GL_LEQUAL, GL_LESS };
    glDepthFunc(ztst[m->state.ztst & 3]);
    if (textured && particle && m->tex->rgba) {
        glBindTexture(GL_TEXTURE_2D, m->tex->rgba);
    } else if (textured && m->tex->surface) {
        glActiveTexture(GL_TEXTURE0 + 2);
        glBindTexture(GL_TEXTURE_2D, m->tex->index);
        glActiveTexture(GL_TEXTURE0);
    } else if (textured) {
        glActiveTexture(GL_TEXTURE0 + 1);
        glBindTexture(GL_TEXTURE_2D, m->tex->clut);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m->tex->index);
    }
    return nw_mtl_passes(&m->state, pass);
}

static bool nw_vu_alpha = true;

void nw_vu_gem(NwVuProgram program, const NwVuGem *g)
{
    glUniformMatrix4fv(nw_vu[program].world, 1, GL_FALSE, g->world);
    glUniformMatrix4fv(nw_vu[program].vp, 1, GL_FALSE, g->vp);
    glUniform3fv(nw_vu[program].eye, 1, g->eye);
    glUniformMatrix3fv(nw_vu[program].cam, 1, GL_FALSE, g->cam);
    glUniform3fv(nw_vu[program].tint, 1, g->tint);
    glUniform3i(nw_vu[program].gem, g->kind, g->role, g->panel);
    glUniform4f(nw_vu[program].viewport, (float)g->viewport[0], (float)g->viewport[1], (float)g->viewport[2],
                (float)g->viewport[3]);
}

void nw_vu_alpha_writes(bool on)
{
    nw_vu_alpha = on;
}

void nw_vu_filter(NwTexFilter filter)
{
    nw_vu_filter_mode = filter;
}

void nw_vu_pass(NwVuProgram program, const NwVuMaterial *m, const NwMtlPass *pass)
{
    glUniform4i(nw_vu[program].atest, m->state.ate ? m->state.atst : 1, m->state.aref, pass->failed, 0);
    if (program == NW_VU_PTL || program == NW_VU_PTL_GENERAL) {
        NwMtlBlend blend;
        uint8_t a = m->state.alpha;
        bool keep = m->state.abe && ((a >> 4) & 3) == 0 && (a >> 6) == 1 && nw_mtl_blend(a, &blend);
        glUniform1i(nw_vu[program].zero, keep && !pass->z && !(pass->alpha && nw_vu_alpha));
    }
    glColorMask(pass->rgb, pass->rgb, pass->rgb, pass->alpha && nw_vu_alpha);
    glDepthMask(pass->z);
}

/* Integer textures are only read by texelFetch; a mip chain needs a mipmap MIN_FILTER to be complete. */
static void nw_vu_upload(GLuint name, GLint format, GLenum layout, const NwTexLevel *levels, uint32_t n)
{
    glBindTexture(GL_TEXTURE_2D, name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, n > 1 ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)n - 1);
    for (uint32_t i = 0; i < n; i++) {
        glTexImage2D(GL_TEXTURE_2D, (GLint)i, format, (GLsizei)levels[i].width, (GLsizei)levels[i].height, 0, layout,
                     GL_UNSIGNED_BYTE, levels[i].texels);
    }
}

/* A texture of no levels is a CLUT alone, which a draw puts over its material texture's. */
void nw_vu_texture(NwVuTexture *tex, const NwTex *t)
{
    GLuint names[2] = { 0, 0 };
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glActiveTexture(GL_TEXTURE0);
    if (t->nlevels) {
        glGenTextures(1, &names[0]);
        nw_vu_upload(names[0], t->ncolours ? GL_R8UI : GL_RGBA8UI, t->ncolours ? GL_RED_INTEGER : GL_RGBA_INTEGER,
                     t->levels, t->nlevels);
    }
    if (t->ncolours) {
        const NwTexLevel clut = { 256, 1, (uint8_t *)t->clut };
        glGenTextures(1, &names[1]);
        nw_vu_upload(names[1], GL_RGBA8UI, GL_RGBA_INTEGER, &clut, 1);
    }
    *tex = (NwVuTexture){ .index = names[0], .clut = names[1], .tcc = t->tcc };
}

void nw_vu_texture_free(NwVuTexture *tex)
{
    const GLuint names[3] = { tex->index, tex->clut, tex->rgba == tex->index ? 0 : tex->rgba };
    glDeleteTextures(3, names);
    tex->index = tex->clut = tex->rgba = 0;
}

bool nw_vu_texture_rgba(NwVuTexture *tex, const NwTex *t)
{
    if (tex->rgba || !t->nlevels) {
        return true;
    }
    GLuint name = tex->index;
    if (t->ncolours) {
        glGenTextures(1, &name);
        glActiveTexture(GL_TEXTURE0 + 2);
        glBindTexture(GL_TEXTURE_2D, name);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)t->nlevels - 1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    unsigned alpha_min = 255, alpha_max = 0;
    tex->power_of_two = true;
    for (uint32_t l = 0; l < t->nlevels; l++) {
        const NwTexLevel *level = &t->levels[l];
        size_t pixels = (size_t)level->width * level->height;
        tex->power_of_two &= !(level->width & (level->width - 1)) && !(level->height & (level->height - 1));
        uint8_t *rgba = t->ncolours ? SDL_malloc(pixels * 4) : level->texels;
        if (!rgba) {
            glDeleteTextures(1, &name);
            glActiveTexture(GL_TEXTURE0);
            return false;
        }
        if (t->ncolours) {
            for (size_t i = 0; i < pixels; i++) {
                memcpy(rgba + i * 4, t->clut[level->texels[i]], 4);
            }
        }
        for (size_t i = 0; i < pixels; i++) {
            alpha_min = SDL_min(alpha_min, rgba[i * 4 + 3]);
            alpha_max = SDL_max(alpha_max, rgba[i * 4 + 3]);
        }
        if (t->ncolours) {
            glTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGBA8UI, (GLsizei)level->width, (GLsizei)level->height, 0,
                         GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, rgba);
            SDL_free(rgba);
        }
    }
    tex->rgba = name;
    tex->alpha_min = alpha_min;
    tex->alpha_max = alpha_max;
    glActiveTexture(GL_TEXTURE0);
    return true;
}

void nw_vu_attribs(void)
{
    const GLsizei stride = sizeof(NwVifVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(NwVifVertex, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_SHORT, GL_FALSE, stride, (const void *)offsetof(NwVifVertex, tex));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, (const void *)offsetof(NwVifVertex, col));
}

/* The weights as FTOI15 integers. */
void nw_vu_skin_attribs(void)
{
    const GLsizei stride = sizeof(NwVifSkinVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(NwVifSkinVertex, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(NwVifSkinVertex, nrm));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(NwVifSkinVertex, uv));
    for (GLuint i = 0; i < 2; i++) {
        glEnableVertexAttribArray(3 + i);
        glVertexAttribIPointer(3 + i, 4, GL_UNSIGNED_SHORT, stride,
                               (const void *)(offsetof(NwVifSkinVertex, weight) + i * 8));
        glEnableVertexAttribArray(5 + i);
        glVertexAttribIPointer(5 + i, 4, GL_UNSIGNED_BYTE, stride,
                               (const void *)(offsetof(NwVifSkinVertex, joint) + i * 4));
    }
    glEnableVertexAttribArray(7);
    glVertexAttribIPointer(7, 2, GL_UNSIGNED_BYTE, stride, (const void *)offsetof(NwVifSkinVertex, nrmjoint));
    glEnableVertexAttribArray(8);
    glVertexAttribIPointer(8, 1, GL_UNSIGNED_INT, stride, (const void *)offsetof(NwVifSkinVertex, delta));
}

void nw_vu_ptl_attribs(size_t offset)
{
    const GLsizei stride = 8 * sizeof(float);
    for (GLuint i = 0; i < 2; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, stride, (const void *)(offset + i * 4 * sizeof(float)));
        glVertexAttribDivisor(i, 1);
    }
}

void nw_vu_sprite_attribs(void)
{
    const GLsizei stride = sizeof(NwVuSpriteVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(NwVuSpriteVertex, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(NwVuSpriteVertex, tex));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, (const void *)offsetof(NwVuSpriteVertex, col));
}
