#pragma once
// GLSL ES 3.00 versions of render/Shaders.h. Keep the two in step.
namespace at::shaders {

#define AT_FRAME "uniform mat4 viewProj; uniform vec4 camPos; uniform vec4 lightDir; uniform vec4 fog;\n"
// Direct3D depth runs 0..1, OpenGL's -1..1.
#define AT_CLIP "vec4 toClip(vec4 p) { p.z = 2.0 * p.z - p.w; return p; }\n"

inline const char kWorldVs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME AT_CLIP R"(
layout(location=0) in vec3 pos; layout(location=1) in vec3 nrm;
layout(location=2) in vec4 centerGlow; layout(location=3) in vec4 size; layout(location=4) in vec4 color;
out vec3 wpos; out vec3 n0; out vec3 local; out vec3 size0; out vec3 color0; out float glow;
void main() {
    wpos = centerGlow.xyz + pos * size.xyz;
    gl_Position = toClip(viewProj * vec4(wpos, 1));
    n0 = nrm; local = pos; size0 = size.xyz; color0 = color.rgb; glow = centerGlow.w;
})";
inline const char kWorldFs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME R"(
in vec3 wpos; in vec3 n0; in vec3 local; in vec3 size0; in vec3 color0; in float glow; out vec4 frag;
void main() {
    vec3 n = normalize(n0), an = abs(n);
    vec3 d = (0.5 - abs(local)) * size0;
    float e = an.x > 0.5 ? min(d.y, d.z) : (an.y > 0.5 ? min(d.x, d.z) : min(d.x, d.y));
    float edge = 1.0 - smoothstep(0.03, 0.08, e);
    float ndl = clamp(dot(n, -lightDir.xyz), 0.0, 1.0);
    vec3 base = color0 * (0.18 + 0.22 * (0.5 + 0.5 * n.y) + 0.6 * ndl);
    float grid = 0.0;
    if (n.y > 0.5) { vec2 g = abs(fract(wpos.xz) - 0.5); grid = smoothstep(0.475, 0.495, max(g.x, g.y)); }
    vec3 neon = mix(color0, vec3(1), 0.35) * glow;
    vec3 c = base + neon * edge * 1.6 + color0 * grid * 0.5 * glow;
    frag = vec4(mix(c, fog.rgb, 1.0 - exp(-length(wpos - camPos.xyz) * fog.w)), 1);
})";

inline const char kFxVs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME AT_CLIP R"(
layout(location=0) in vec3 pos; layout(location=1) in vec3 nrm; layout(location=2) in vec4 color; layout(location=3) in vec4 params;
out vec3 wpos; out vec3 n0; out vec4 color0; out vec4 params0;
void main() { gl_Position = toClip(viewProj * vec4(pos, 1)); wpos = pos; n0 = nrm; color0 = color; params0 = params; })";
inline const char kFxFs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME R"(
in vec3 wpos; in vec3 n0; in vec4 color0; in vec4 params0; out vec4 frag;
void main() {
    vec3 n = normalize(n0), v = normalize(camPos.xyz - wpos);
    float rim = 1.0 - abs(dot(n, v)), t = camPos.w, a = color0.a;
    int pattern = int(params0.x + 0.5);
    if (pattern == 1) {
        a *= (0.22 + 1.4 * rim * rim) * (0.45 + 0.55 * step(0.45, fract(wpos.y * 9.0 - t * 1.2)));
    } else if (pattern == 4) {
        a *= (0.25 + 0.9 * rim) * step(0.7, fract(wpos.y * 7.0));
    } else if (pattern == 6) {
        a *= (0.22 + 1.4 * rim * rim) * (0.45 + 0.55 * step(0.45, fract(wpos.y * 9.0 + t * 1.2))) * (0.88 + 0.12 * sin(t * 23.0 + wpos.y * 5.0));
    } else if (pattern == 2 || pattern == 3) {
        a *= smoothstep(0.0, 0.6, 1.0 - abs(params0.y * 2.0 - 1.0));
        if (pattern == 3) a *= step(0.45, fract(params0.z * 2.5));
    } else if (pattern == 5) {
        a *= smoothstep(0.0, 0.8, 1.0 - abs(params0.y * 2.0 - 1.0));
    } else if (pattern == 7) {
        float bands = 0.5 + 0.5 * step(0.55, fract(wpos.y * 1.6 - t * 0.9));
        float grid = max(step(0.94, fract(params0.y * 40.0)), step(0.92, fract(params0.z)));
        a *= (0.06 + 0.55 * rim * rim * rim) * bands + grid * 0.18;
    }
    a = clamp(a * exp(-length(wpos - camPos.xyz) * fog.w * 0.3), 0.0, 1.0);
    frag = vec4(color0.rgb * a * 1.8, a);
})";

inline const char kMeshVs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME AT_CLIP R"(
uniform mat4 world; uniform vec4 params;
layout(std140) uniform Bones { mat4 bones[128]; };
layout(location=0) in vec3 pos; layout(location=1) in vec3 nrm; layout(location=2) in vec2 uv; layout(location=3) in vec4 vcol;
layout(location=4) in uvec4 joints; layout(location=5) in vec4 weights;
out vec3 wpos; out vec3 n0; out vec2 uv0; out vec3 vcol0;
void main() {
    vec4 p = vec4(pos, 1); vec3 n = nrm;
    if (params.x > 0.5) {
        mat4 skin = bones[joints.x] * weights.x + bones[joints.y] * weights.y + bones[joints.z] * weights.z + bones[joints.w] * weights.w;
        p = skin * p; n = (skin * vec4(n, 0)).xyz;
    }
    vec4 w = world * p;
    gl_Position = toClip(viewProj * w);
    wpos = w.xyz; n0 = (world * vec4(n, 0)).xyz; uv0 = uv; vcol0 = vcol.rgb;
    if (params.x < 0.5 && weights.w > 1.5) vcol0 *= weights.xyz;
})";
inline const char kMeshFs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME R"(
uniform vec4 color; uniform vec4 params; uniform sampler2D tex;
in vec3 wpos; in vec3 n0; in vec2 uv0; in vec3 vcol0; out vec4 frag;
void main() {
    vec3 n = normalize(n0), base = color.rgb * vcol0;
    if (params.w > 0.5) { vec4 t = texture(tex, uv0); if (t.a < 0.5) discard; base *= t.rgb; }
    float ndl = clamp(dot(n, -lightDir.xyz), 0.0, 1.0);
    vec3 sun = vec3(1.0, 0.80, 0.58) * 1.25;
    vec3 sky = mix(vec3(0.09, 0.08, 0.09), vec3(0.20, 0.27, 0.48), 0.5 + 0.5 * n.y);
    float ao = mix(0.5, 1.0, clamp(wpos.y * 0.55 + 0.2, 0.0, 1.0));
    vec3 c = base * (sky * ao + sun * ndl) + base * params.z;
    frag = vec4(mix(c, fog.rgb, 1.0 - exp(-length(wpos - camPos.xyz) * fog.w)), 1);
})";
inline const char kHoloFs[] = "#version 300 es\nprecision highp float;\n" AT_FRAME R"(
uniform vec4 color; uniform vec4 params;
in vec3 wpos; in vec3 n0; in vec2 uv0; in vec3 vcol0; out vec4 frag;
void main() {
    vec3 n = normalize(n0), v = normalize(camPos.xyz - wpos);
    float rim = 1.0 - abs(dot(n, v)), t = camPos.w, a = color.a;
    int pattern = int(params.y + 0.5);
    if (pattern == 4) a *= (0.25 + 0.9 * rim) * step(0.7, fract(wpos.y * 7.0));
    else if (pattern == 6) a *= (0.16 + 1.5 * rim * rim) * (0.45 + 0.55 * step(0.45, fract(wpos.y * 9.0 + t * 1.2))) * (0.88 + 0.12 * sin(t * 23.0 + wpos.y * 5.0));
    else a *= (0.16 + 1.5 * rim * rim) * (0.45 + 0.55 * step(0.45, fract(wpos.y * 9.0 - t * 1.2)));
    a = clamp(a * exp(-length(wpos - camPos.xyz) * fog.w * 0.3), 0.0, 1.0);
    frag = vec4(color.rgb * a * 1.8, a);
})";

// The 3D picture is blended in linear light in an sRGB texture, like on Windows; this shows it on the canvas.
inline const char kPresentVs[] = "#version 300 es\nout vec2 uv; void main() { uv = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0; gl_Position = vec4(uv * 2.0 - 1.0, 0, 1); }";
inline const char kPresentFs[] = R"(#version 300 es
precision mediump float; uniform sampler2D tex; in vec2 uv; out vec4 frag;
void main() { vec3 c = texture(tex, uv).rgb; frag = vec4(mix(c * 12.92, 1.055 * pow(max(c, 0.0001), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)), 1); })";

} // namespace at::shaders
