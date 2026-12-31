#pragma once

namespace at::shaders {

// Arena surfaces: lit flat colour, neon lines along box edges, 1 m grid on walkable tops,
// exponential distance fog. Shaders are compiled at startup (d3dcompiler_47 ships with Windows 10).
inline const char kWorld[] = R"HLSL(
cbuffer Frame : register(b0) {
    float4x4 viewProj;
    float4 camPos;    // xyz = camera position, w = time
    float4 lightDir;  // xyz = direction light travels
    float4 fog;       // rgb = fog colour (linear), w = density
};

struct VSIn {
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float4 centerGlow : TEXCOORD1;
    float4 size : TEXCOORD2;
    float4 color : TEXCOORD3;
};

struct PSIn {
    float4 pos : SV_Position;
    float3 wpos : TEXCOORD0;
    float3 nrm : NORMAL;
    float3 local : TEXCOORD1;
    float3 size : TEXCOORD2;
    float4 color : TEXCOORD3;
    float glow : TEXCOORD4;
};

PSIn VSMain(VSIn i) {
    PSIn o;
    float3 w = i.centerGlow.xyz + i.pos * i.size.xyz;
    o.pos = mul(float4(w, 1), viewProj);
    o.wpos = w;
    o.nrm = i.nrm;
    o.local = i.pos;
    o.size = i.size.xyz;
    o.color = i.color;
    o.glow = i.centerGlow.w;
    return o;
}

float4 PSMain(PSIn i) : SV_Target {
    float3 n = normalize(i.nrm);
    float3 an = abs(n);

    // Distance (metres) from this pixel to the box's edges on the current face.
    float3 d = (0.5 - abs(i.local)) * i.size;
    float e = an.x > 0.5 ? min(d.y, d.z) : (an.y > 0.5 ? min(d.x, d.z) : min(d.x, d.y));
    float edge = 1.0 - smoothstep(0.03, 0.08, e);

    float ndl = saturate(dot(n, -lightDir.xyz));
    float sky = 0.5 + 0.5 * n.y;
    float3 base = i.color.rgb * (0.18 + 0.22 * sky + 0.6 * ndl);

    float grid = 0;
    if (n.y > 0.5) {
        float2 g = abs(frac(i.wpos.xz) - 0.5);
        grid = smoothstep(0.475, 0.495, max(g.x, g.y));
    }

    float3 neon = lerp(i.color.rgb, float3(1, 1, 1), 0.35) * i.glow;
    float3 c = base + neon * edge * 1.6 + i.color.rgb * grid * 0.5 * i.glow;

    float dist = length(i.wpos - camPos.xyz);
    float f = 1.0 - exp(-dist * fog.w);
    c = lerp(c, fog.rgb, f);
    return float4(c, 1);
}
)HLSL";

// Echo effects: additive glow. Patterns make clue types readable without relying on colour alone.
inline const char kFx[] = R"HLSL(
cbuffer Frame : register(b0) {
    float4x4 viewProj;
    float4 camPos;
    float4 lightDir;
    float4 fog;
};

struct VSIn {
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float4 color : COLOR;
    float4 params : TEXCOORD0;
};

struct PSIn {
    float4 pos : SV_Position;
    float3 wpos : TEXCOORD0;
    float3 nrm : NORMAL;
    float4 color : COLOR;
    float4 params : TEXCOORD1;
};

PSIn VSMain(VSIn i) {
    PSIn o;
    o.pos = mul(float4(i.pos, 1), viewProj);
    o.wpos = i.pos;
    o.nrm = i.nrm;
    o.color = i.color;
    o.params = i.params;
    return o;
}

float4 PSMain(PSIn i) : SV_Target {
    float3 n = normalize(i.nrm);
    float3 v = normalize(camPos.xyz - i.wpos);
    float rim = 1.0 - abs(dot(n, v));
    float t = camPos.w;
    int pattern = (int)(i.params.x + 0.5);
    float a = i.color.a;

    if (pattern == 1) {         // hologram body: bright rim + drifting horizontal scanlines
        float scan = 0.45 + 0.55 * step(0.45, frac(i.wpos.y * 9.0 - t * 1.2));
        a *= (0.22 + 1.4 * rim * rim) * scan;
    } else if (pattern == 4) {  // own echo: sparse dotted lines, clearly "you"
        float lines = step(0.7, frac(i.wpos.y * 7.0));
        a *= (0.25 + 0.9 * rim) * lines;
    } else if (pattern == 6) {  // Phantom Clone tell: scanlines drift UP (real echoes: down), faint shimmer
        float scan = 0.45 + 0.55 * step(0.45, frac(i.wpos.y * 9.0 + t * 1.2));
        float flick = 0.88 + 0.12 * sin(t * 23.0 + i.wpos.y * 5.0);
        a *= (0.22 + 1.4 * rim * rim) * scan * flick;
    } else if (pattern == 2 || pattern == 3) {  // ribbons: soft edges across, dashes along (3)
        float edge = 1.0 - abs(i.params.y * 2.0 - 1.0);
        a *= smoothstep(0.0, 0.6, edge);
        if (pattern == 3) a *= step(0.45, frac(i.params.z * 2.5));
    } else if (pattern == 5) {  // ring: thin bright band
        float edge = 1.0 - abs(i.params.y * 2.0 - 1.0);
        a *= smoothstep(0.0, 0.8, edge);
    } else if (pattern == 7) {  // Snare zone dome: bright rim, rising bands, faint grid
        float bands = 0.5 + 0.5 * step(0.55, frac(i.wpos.y * 1.6 - t * 0.9));
        float grid = max(step(0.94, frac(i.params.y * 40.0)), step(0.92, frac(i.params.z * 1.0)));
        a *= (0.06 + 0.55 * rim * rim * rim) * bands + grid * 0.18;
    }

    float dist = length(i.wpos - camPos.xyz);
    a *= exp(-dist * fog.w * 0.3);   // echoes cut through the haze more than walls do
    a = saturate(a);
    // Over-bright core so the additive result saturates towards the player's colour (neon look).
    return float4(i.color.rgb * a * 1.8, a);
}
)HLSL";

// Models: optional GPU skinning (up to 128 bones, 4 weights), lit with the arena's light and fog,
// or drawn as an additive hologram (echoes) with the same patterns as kFx.
inline const char kMesh[] = R"HLSL(
cbuffer Frame : register(b0) {
    float4x4 viewProj;
    float4 camPos;
    float4 lightDir;
    float4 fog;
};
cbuffer Object : register(b1) {
    row_major float4x4 world;
    float4 color;    // material colour * tint (Lit) or hologram colour + alpha
    float4 params;   // x = skinned, y = hologram pattern, z = emissive, w = has texture
};
cbuffer Bones : register(b2) {
    row_major float4x4 bones[128];
};
Texture2D baseTex : register(t0);
SamplerState samp : register(s0);

struct VSIn {
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float2 uv : TEXCOORD0;
    float4 vcol : COLOR;
    uint4 joints : BLENDINDICES;
    float4 weights : BLENDWEIGHT;
};
struct PSIn {
    float4 pos : SV_Position;
    float3 wpos : TEXCOORD0;
    float3 nrm : NORMAL;
    float2 uv : TEXCOORD1;
    float4 vcol : COLOR;
};

PSIn VSMain(VSIn i) {
    float4 p = float4(i.pos, 1);
    float3 n = i.nrm;
    if (params.x > 0.5) {
        float4x4 skin = bones[i.joints.x] * i.weights.x + bones[i.joints.y] * i.weights.y +
                        bones[i.joints.z] * i.weights.z + bones[i.joints.w] * i.weights.w;
        p = mul(p, skin);
        n = mul(float4(n, 0), skin).xyz;
    }
    float4 w = mul(p, world);
    PSIn o;
    o.pos = mul(w, viewProj);
    o.wpos = w.xyz;
    o.nrm = mul(float4(n, 0), world).xyz;
    o.uv = i.uv;
    o.vcol = i.vcol;
    if (params.x < 0.5 && i.weights.w > 1.5) o.vcol.rgb *= i.weights.xyz;  // map scenes: colour per vertex
    return o;
}

float4 PSMain(PSIn i, bool front : SV_IsFrontFace) : SV_Target {
    float3 n = normalize(i.nrm);
    float3 base = color.rgb * i.vcol.rgb;
    if (params.w > 0.5) {
        float4 tex = baseTex.Sample(samp, i.uv);
        clip(tex.a - 0.5);  // cut-out: decals and signs are drawn from textures with transparent parts
        base *= tex.rgb;
    }
    // Dusk: warm low sun, blue sky light, darker at the foot of walls (cheap ambient occlusion).
    float ndl = saturate(dot(n, -lightDir.xyz));
    float3 sun = float3(1.0, 0.80, 0.58) * 1.25;
    float3 sky = lerp(float3(0.09, 0.08, 0.09), float3(0.20, 0.27, 0.48), 0.5 + 0.5 * n.y);
    float ao = lerp(0.5, 1.0, saturate(i.wpos.y * 0.55 + 0.2));
    float3 c = base * (sky * ao + sun * ndl) + base * params.z;
    float dist = length(i.wpos - camPos.xyz);
    c = lerp(c, fog.rgb, 1.0 - exp(-dist * fog.w));
    return float4(c, 1);
}

float4 HoloMain(PSIn i) : SV_Target {
    float3 n = normalize(i.nrm);
    float3 v = normalize(camPos.xyz - i.wpos);
    float rim = 1.0 - abs(dot(n, v));
    float t = camPos.w;
    int pattern = (int)(params.y + 0.5);
    float a = color.a;
    float scan = 0.45 + 0.55 * step(0.45, frac(i.wpos.y * 9.0 - t * 1.2));
    if (pattern == 4) {          // own echo: sparse dotted lines
        a *= (0.25 + 0.9 * rim) * step(0.7, frac(i.wpos.y * 7.0));
    } else if (pattern == 6) {   // Phantom Clone tell: scanlines drift UP (real echoes: down), faint shimmer
        float up = 0.45 + 0.55 * step(0.45, frac(i.wpos.y * 9.0 + t * 1.2));
        a *= (0.16 + 1.5 * rim * rim) * up * (0.88 + 0.12 * sin(t * 23.0 + i.wpos.y * 5.0));
    } else {                     // hologram body
        a *= (0.16 + 1.5 * rim * rim) * scan;
    }
    float dist = length(i.wpos - camPos.xyz);
    a = saturate(a * exp(-dist * fog.w * 0.3));
    return float4(color.rgb * a * 1.8, a);
}
)HLSL";

} // namespace at::shaders
