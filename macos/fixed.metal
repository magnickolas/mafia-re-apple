#include <metal_stdlib>
using namespace metal;

struct Stage {
    uint color, first, second, alpha, alphaFirst, alphaSecond, uv;
    float bias;
};
struct Uniforms {
    float4x4 transform;
    float4 eye;
    float4 viewport;
    uint stride, first, screen, color, specular, uv, pairs, factor;
    Stage stage[2];
    uint alphaTest, alphaRef, fog, fogColor;
    float fogStart, fogEnd, density, depthOffset;
};
struct Raster {
    float4 position [[position, invariant]];  // the same in every pipeline, for the depth test
    float4 diffuse;
    float4 coords;
    float fog;
    float size [[point_size]];
};
float4 argb(uint c) {
    return float4((c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24) / 255.0;
}
Raster transformed(uint index, device const uint *data, constant Uniforms &u) {
    device const uint *p = data + (index - u.first) * u.stride;
    float3 pos = as_type<float3>(uint3(p[0], p[1], p[2]));
    Raster v;
    if (u.screen) {
        float rhw = as_type<float>(p[3]);
        float w = rhw == 0 ? 1 : 1 / rhw;
        float2 xy = (pos.xy - u.viewport.xy) * 2 / u.viewport.zw - 1;
        v.position = float4(xy.x, -xy.y, 1 - pos.z, 1) * w;  // the depth is reversed
    } else {
        v.position = u.transform * float4(pos - u.eye.xyz, 1);
    }
    // D3DRS_ZBIAS's constant part, exact in depth (draw sets it).
    v.position.z += u.depthOffset * v.position.w;
    // D3D8 places the first pixel center at (0,0).
    v.position.xy += v.position.w * float2(1, -1) / u.viewport.zw;
    v.diffuse = u.color ? argb(p[u.color]) : float4(1);
    v.fog = u.specular ? float(p[u.specular] >> 24) / 255.0 : 1;
    v.coords = 0;
    if (u.pairs) v.coords.xy = as_type<float2>(uint2(p[u.uv], p[u.uv+1]));
    if (u.pairs > 1) v.coords.zw = as_type<float2>(uint2(p[u.uv+2], p[u.uv+3]));
    if (u.stage[0].uv == 2) v.coords.xyz = pos;  // TEXCOORD_PROJECTED
    v.size = 1;
    return v;
}
vertex Raster transform(uint index [[vertex_id]], device const uint *data [[buffer(0)]],
                        constant Uniforms &u [[buffer(1)]]) {
    return transformed(index, data, u);
}

// D3DTA_* and D3DTOP_* values from the DX8 SDK. LS3D supplies prelit colors.
float4 argument(uint value, float4 diffuse, float4 current, float4 texel, float4 factor) {
    float4 a;
    switch (value & 15) {
        case 0: a = diffuse; break;
        case 1: a = current; break;
        case 2: a = texel; break;
        default: a = factor; break;
    }
    if (value & 16) a = 1 - a;
    if (value & 32) a = a.aaaa;
    return a;
}
float4 combine(uint op, float4 a, float4 b, float4 current, float4 factor) {
    switch (op) {
        case 2: return a;
        case 3: return b;
        case 4: return a * b;
        case 5: return saturate(2 * a * b);
        case 7: return saturate(a + b);
        case 14: return mix(b, a, factor.a);
        case 16: return mix(b, a, current.a);
        default: return current;
    }
}
float4 stage(thread const Stage &s, float4 current, float4 diffuse, float4 texel, float4 factor) {
    float4 result = combine(s.color, argument(s.first, diffuse, current, texel, factor),
                            argument(s.second, diffuse, current, texel, factor), current, factor);
    result.a = combine(s.alpha, argument(s.alphaFirst, diffuse, current, texel, factor),
                       argument(s.alphaSecond, diffuse, current, texel, factor), current, factor).a;
    return result;
}
// The settings a pipeline was compiled for (metal.mm's Variant), or all of them read from the uniforms while it isn't
// ready. Without the switches, and the discard where nothing is tested, a pixel costs much less.
constant bool fixedState [[function_constant(0)]];
constant uint k1 [[function_constant(1)]];
constant uint k2 [[function_constant(2)]];
constant uint k3 [[function_constant(3)]];
constant uint k4 [[function_constant(4)]];
constant uint k5 [[function_constant(5)]];
constant uint k6 [[function_constant(6)]];
constant uint k7 [[function_constant(7)]];
constant uint k8 [[function_constant(8)]];
constant uint k9 [[function_constant(9)]];
constant uint k10 [[function_constant(10)]];
constant uint k11 [[function_constant(11)]];
constant uint k12 [[function_constant(12)]];
constant uint k13 [[function_constant(13)]];
constant uint k14 [[function_constant(14)]];
constant uint k15 [[function_constant(15)]];
constant uint k16 [[function_constant(16)]];
// With --sun-rays the frame's alpha is for sunShadows: 1 outdoors and 0.2 indoors, both less 0.1 in one of the original's
// shadows, and from 0.6 to 0.3 for what moves from one to the other.
constant uint mark [[function_constant(17)]];       // 1: solid, 2: one of those shadows
// The texture stages, or only the first, and the alpha test; blur is added to the textures' level of detail
float4 combined(constant Uniforms &u, float4 diffuse, float4 coords, texture2d<float> t0, texture2d<float> t1,
                sampler s0, sampler s1, float blur, bool both = true) {
    Stage first = u.stage[0], second = u.stage[1];
    uint alphaTest = u.alphaTest;
    if (fixedState) {
        first = {k1, k2, k3, k4, k5, k6, k7, first.bias};
        second = {k8, k9, k10, k11, k12, k13, k14, second.bias};
        alphaTest = k15;
    }
    float4 c = diffuse;
    float4 factor = argb(u.factor);
    if (first.color > 1) {
        float2 uv = first.uv ? coords.zw : coords.xy;
        if (first.uv == 2) uv = 0.5 + float2(0.5, -0.5) * coords.xy / max(coords.z, 0.00001f);
        c = stage(first, c, diffuse, t0.sample(s0, uv, bias(first.bias + blur)), factor);
        if (both && second.color > 1) {
            uv = second.uv ? coords.zw : coords.xy;
            c = stage(second, c, diffuse, t1.sample(s1, uv, bias(second.bias + blur)), factor);
        }
    }
    if (alphaTest == 7 && round(c.a * 255) < u.alphaRef) discard_fragment();
    if (alphaTest == 3 && round(c.a * 255) != u.alphaRef) discard_fragment();
    return c;
}
// position is the pixel's w, vertexFog the vertices' own
float4 fogged(constant Uniforms &u, float4 c, float position, float vertexFog) {
    uint fog = fixedState ? k16 : u.fog;
    if (fog) {
        float z = 1 / position;
        float f = vertexFog;
        if (fog == 1) f = exp(-z * u.density);
        if (fog == 2) f = exp(-z * z * u.density * u.density);
        if (fog == 3) f = (u.fogEnd - z) / max(u.fogEnd - u.fogStart, 0.00001f);
        c.rgb = mix(argb(u.fogColor).rgb, c.rgb, saturate(f));
    }
    if (mark == 1) c.a = u.eye.w;
    if (mark == 2) c.a *= 0.1;
    return c;
}
fragment float4 shade(Raster v [[stage_in]], constant Uniforms &u [[buffer(0)]],
                      texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]],
                      sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]]) {
    return fogged(u, combined(u, v.diffuse, v.coords, t0, t1, s0, s1, 0), v.position.w, v.fog);
}

// The same with the player's headlights by the pixel (g_steadyHeadlights). headlights.h mirrors Spot.
struct Spot {
    packed_float3 pos; float near;       // relative to the eye
    packed_float3 dir; float far;
    packed_float3 color; float fade;
    float outer, inner, cone, on;
};
struct SpotRaster {
    float4 position [[position, invariant]];
    float4 diffuse;
    float4 coords;
    float fog;
    float3 fromEye, normal;              // in the model's space
};
vertex SpotRaster transformSpots(uint index [[vertex_id]], device const uint *data [[buffer(0)]],
                                 constant Uniforms &u [[buffer(1)]], device const packed_float3 *normals [[buffer(2)]]) {
    Raster v = transformed(index, data, u);
    device const uint *p = data + (index - u.first) * u.stride;
    return {v.position, v.diffuse, v.coords, v.fog, as_type<float3>(uint3(p[0], p[1], p[2])) - u.eye.xyz,
            float3(normals[index - u.first])};
}
// How much of the spot's light gets this far and this far aside, to being the direction towards it
float reaching(constant Spot &s, float3 to, float distance) {
    float cosine = dot(float3(s.dir), to);
    return saturate(min(1.0f, (s.far - distance) * s.fade)) *
           (cosine >= s.inner ? 1 : saturate((cosine - s.outer) * s.cone));
}
// LightVertex's sum (T_l.cpp)
float3 spotlight(constant Spot *spots, float3 normal, float3 fromEye) {
    float3 light = 0;
    for (uint i = 0; i < 4 && spots[i].on != 0; ++i) {
        constant Spot &s = spots[i];
        float3 to = float3(s.pos) - fromEye;
        float distance = length(to);
        to /= max(distance, 0.0001f);
        light += float3(s.color) * (saturate(dot(normal, to)) * reaching(s, to, distance));
    }
    return light;
}
fragment float4 shadeSpots(SpotRaster v [[stage_in]], constant Uniforms &u [[buffer(0)]],
                           constant Spot *spots [[buffer(1)]],
                           texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]],
                           sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]]) {
    float3 light = spotlight(spots, normalize(v.normal), v.fromEye);
    float4 diffuse = float4(saturate(v.diffuse.rgb + light), v.diffuse.a);
    return fogged(u, combined(u, diffuse, v.coords, t0, t1, s0, s1, 0), v.position.w, v.fog);
}

struct Blit { float4 position [[position]]; float2 uv; };
vertex Blit fullscreen(uint i [[vertex_id]]) {
    float2 p = float2((i << 1) & 2, i & 2);
    return {float4(p * float2(2, -2) + float2(-1, 1), 0, 1), p};
}
fragment float4 display(Blit v [[stage_in]], texture2d<float> frame [[texture(0)]],
                        constant float *curve [[buffer(0)]]) {
    constexpr sampler linearFilter(filter::linear, address::clamp_to_edge);
    uint3 c = uint3(round(frame.sample(linearFilter, v.uv).rgb * 255));
    return float4(curve[c.r], curve[256 + c.g], curve[512 + c.b], 1);
}
// The touch controls (iOS), premultiplied, over the whole screen
fragment float4 overlay(Blit v [[stage_in]], texture2d<float> controls [[texture(0)]]) {
    constexpr sampler linearFilter(filter::linear, address::clamp_to_edge);
    return controls.sample(linearFilter, v.uv);
}
