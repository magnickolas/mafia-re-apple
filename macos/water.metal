// Moving water (--water), appended to fixed.metal: the surface's own colour, stirred by ripples, with the sky's over it
// the more the lower it is looked along, and the sun's or the moon's glints.

// Mirrored by display.h
struct Water {
    float4 axes[3];    // the model's, in the world
    float4 eye;        // in the world; w: the game's seconds
    float4 sun;        // towards it
    float4 sunColor;
};
struct WaterRaster {
    float4 position [[position, invariant]];
    float4 diffuse;
    float4 coords;
    float fog;
    float3 fromEye;    // in the world
};
vertex WaterRaster transformWater(uint index [[vertex_id]], device const uint *data [[buffer(0)]],
                                  constant Uniforms &u [[buffer(1)]], constant Water &w [[buffer(2)]]) {
    Raster v = transformed(index, data, u);
    device const uint *p = data + (index - u.first) * u.stride;
    float3 pos = as_type<float3>(uint3(p[0], p[1], p[2])) - u.eye.xyz;
    return {v.position, v.diffuse, v.coords, v.fog,
            pos.x * w.axes[0].xyz + pos.y * w.axes[1].xyz + pos.z * w.axes[2].xyz};
}

// Smooth noise's slope at p, whose cells are 1 wide and repeat after 256
float2 noiseSlope(float2 p, uint layer) {
    float2 cell = floor(p), f = p - cell;
    uint2 c = uint2(int2(cell));
    float2 g[4];
    for (uint i = 0; i < 4; ++i) {
        uint2 q = (c + uint2(i & 1, i >> 1)) & 255;
        uint h = (q.x + q.y * 256 + layer * 65536) * 2654435769u;
        h = (h ^ (h >> 15)) * 2246822519u;
        h ^= h >> 13;
        g[i] = float2(h & 65535, h >> 16) / 32767.5 - 1;
    }
    float2 u = f * f * f * (f * (f * 6 - 15) + 10), du = 30 * f * f * (f * (f - 2) + 1);
    float a = dot(g[0], f), b = dot(g[1], f - float2(1, 0)), d = dot(g[2], f - float2(0, 1)), e = dot(g[3], f - 1);
    return mix(mix(g[0], g[1], u.x), mix(g[2], g[3], u.x), u.y) +
           du * float2(mix(b - a, e - d, u.y), mix(d - a, e - b, u.x));
}
struct Ripples {
    float2 slope;      // the surface's, along x and z
    float hidden;      // the mean square of the slopes too fine for a pixel to show
};
// The ripples at a place on level water, in metres, and dx and dy from its neighbours in the picture: ever smaller
// waves, each size in two layers that drift across each other. A size fades out before a pixel gets as wide as half a
// wave, so nothing shimmers in the distance; what fades is counted in hidden instead.
Ripples ripples(float2 place, float2 dx, float2 dy, float seconds) {
    const float period = 1000;  // waterPeriod in water.h
    Ripples r = {float2(0), 0};
    // Gusts: broad patches of rougher and of smoother water
    float2 g = place * 2 * M_PI_F / float2(83, 61) + 2 * M_PI_F * seconds * float2(9, -7) / period;
    float gust = 1 + 0.35 * sin(g.x + 1.7 * sin(g.y * 0.6)) * sin(g.y + 1.3 * sin(g.x * 0.7));
    float pixel = max(length_squared(dx), length_squared(dy));
    const float cells[] = {5.3, 2.3, 1.03, 0.47, 0.21};         // metres
    const float steep[] = {0.030, 0.046, 0.052, 0.046, 0.034};
    const float drift[] = {1, 1, 2, 3, 5};                      // times 256 cells a period, which the noise repeats after
    for (uint i = 0; i < 5; ++i) {
        float wide = sqrt(pixel) / cells[i];
        float shown = 1 - smoothstep(0.15, 0.55, wide);
        float s = steep[i] * gust;
        r.hidden += s * s * 0.62 * (1 - shown * shown);
        if (shown == 0) continue;
        for (uint j = 0; j < 2; ++j) {
            float turn = i * 1.9 + (j ? 0.45 : -0.45);
            float2 along = float2(cos(turn), sin(turn)), across = float2(-along.y, along.x);
            // Crests longer than they are apart
            float2 p = float2(dot(place, along), dot(place, across) * 0.62) / cells[i];
            p.x -= (j ? 1 : 0) * drift[i] * 256 * seconds / period;
            p.y -= (j ? 0 : 1) * drift[i] * 256 * seconds / period;
            float2 n = noiseSlope(p, i * 2 + j);
            r.slope += (along * n.x + across * n.y * 0.62) * (s * shown);
        }
    }
    return r;
}

// The sky's colour towards d, from water.h's table
float3 skyTowards(float3 d, texture2d<float> sky) {
    constexpr sampler s(filter::linear, s_address::repeat, t_address::clamp_to_edge);
    float turn = atan2(d.x, d.z) / (2 * M_PI_F);
    return sky.sample(s, float2(turn, sqrt(saturate(d.y))), level(0)).rgb;
}
// How much of the light a surface sends back, seen at this cosine, with its slopes' mean square
float fresnel(float cosine, float slopes) {
    float rough = sqrt(slopes);
    return 0.02 + 0.98 * pow(1 - cosine, 5 * exp(-2.69 * rough)) / (1 + 22.7 * rough * sqrt(rough));
}

fragment float4 shadeWater(WaterRaster v [[stage_in]], constant Uniforms &u [[buffer(0)]],
                           constant Water &w [[buffer(1)]],
                           texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]],
                           texture2d<float> sky [[texture(2)]],
                           sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]]) {
    // The picture's own drawn ripples, small and repeating, only faintly
    float4 c = combined(u, v.diffuse, v.coords, t0, t1, s0, s1, 0);
    c.rgb = mix(combined(u, v.diffuse, v.coords, t0, t1, s0, s1, 4).rgb, c.rgb, 0.35);

    float2 place = w.eye.xz + v.fromEye.xz;
    Ripples r = ripples(place, dfdx(v.fromEye.xz), dfdy(v.fromEye.xz), w.eye.w);
    float3 normal = normalize(float3(-r.slope.x, 1, -r.slope.y));
    float3 toEye = -normalize(v.fromEye);
    toEye.y = abs(toEye.y);
    float cosine = max(dot(normal, toEye), 0.02);

    // What the water itself scatters, brighter on the slopes that face the light. The pictures have the sky's light in
    // them already, which the reflection now adds: so darker, and red goes first in water
    float3 body = c.rgb * float3(0.66, 0.79, 0.83) * max(1 + 0.9 * dot(normal.xz, w.sun.xz), 0.3);
    float3 mirrored = reflect(-toEye, normal);
    mirrored.y = abs(mirrored.y) + 0.35 * sqrt(r.hidden);
    float share = fresnel(cosine, r.hidden);
    c.rgb = mix(body, skyTowards(normalize(mirrored), sky), share);

    // The glints: how much of the pixel's water is tilted just so
    float3 halfway = normalize(toEye + w.sun.xyz);
    float spread = r.hidden + 0.0012;
    float2 off = halfway.xz / max(halfway.y, 0.05) + r.slope;
    float tilted = exp(-dot(off, off) / (2 * spread)) / (2 * M_PI_F * spread);
    float glint = tilted * fresnel(max(dot(toEye, halfway), 0.0), 0) / (4 * cosine);
    c.rgb += w.sunColor.rgb * (1 - exp(-0.4 * glint));
    return fogged(u, saturate(c), v.position.w, v.fog);
}
