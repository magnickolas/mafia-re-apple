// --sun-rays (sun.cpp). In the camera's space: x to the right, y up, z ahead.
struct Sun {
    float4 viewport;
    float2 scale;       // of the projection
    float2 depth;       // z = depth.x / (depth.y + the depth buffer's)
    float4 sun;         // towards it in the sky; w: how strong it is
    float4 light;       // towards what casts the shadows; w: 0 without one
    float4 color;
};
float ahead(constant Sun &s, float depth) { return s.depth.x / (s.depth.y + depth); }
// Pixel centres are Direct3D 8's: half a pixel off
float3 seen(constant Sun &s, float2 pixel, float z) {
    float2 xy = (pixel - 0.5 - s.viewport.xy) * 2 / s.viewport.zw - 1;
    return float3(xy.x, -xy.y, 1) / float3(s.scale, 1) * z;
}
float2 pixelOf(constant Sun &s, float3 p) {
    float2 xy = p.xy * s.scale / p.z;
    return (float2(xy.x, -xy.y) + 1) * 0.5 * s.viewport.zw + s.viewport.xy + 0.5;
}
// A pattern whose every 4 by 4 pixels have all the values, for the blur to even out
float dither(uint2 p) {
    constexpr uchar order[] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    return (order[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16;
}

// How much of the sun each pixel gets, and how far ahead it is
fragment float4 sunShadows(Blit v [[stage_in]], constant Sun &s [[buffer(0)]],
                           depth2d<float> depth [[texture(0)]], texture2d<float> picture [[texture(1)]]) {
    uint2 at = uint2(v.position.xy);
    float d = depth.read(at);
    float z = ahead(s, d);
    constexpr float far = 90;
    if (d <= 0) return float4(1, 60000, 0, 1);
    if (z > far) return float4(1, z, 0, 1);
    float3 p = seen(s, v.position.xy, z);
    // The surface's direction, from the neighbours that belong to it
    uint2 last = uint2(s.viewport.xy + s.viewport.zw) - 1, first = uint2(s.viewport.xy);
    uint2 l = uint2(max(at.x, first.x + 1) - 1, at.y), r = uint2(min(at.x + 1, last.x), at.y);
    uint2 a = uint2(at.x, max(at.y, first.y + 1) - 1), b = uint2(at.x, min(at.y + 1, last.y));
    float zl = ahead(s, depth.read(l)), zr = ahead(s, depth.read(r));
    float za = ahead(s, depth.read(a)), zb = ahead(s, depth.read(b));
    float3 across = abs(zl - z) < abs(zr - z) ? p - seen(s, float2(l) + 0.5, zl) : seen(s, float2(r) + 0.5, zr) - p;
    float3 down = abs(za - z) < abs(zb - z) ? p - seen(s, float2(a) + 0.5, za) : seen(s, float2(b) + 0.5, zb) - p;
    float3 normal = normalize(cross(across, down));
    if (dot(normal, p) > 0) normal = -normal;
    // What faces away from the sun is dark already
    float facing = smoothstep(0.05, 0.3, dot(normal, s.light.xyz)) * s.light.w;
    // So is what the map's own shade, or a shadow of the original's, lies on
    float lit = smoothstep(0.14, 0.32, dot(picture.read(at).rgb, float3(0.299, 0.587, 0.114)));
    float most = facing * lit * (1 - smoothstep(far * 0.5, far, z));
    if (most <= 0) return float4(1, z, 0, 1);

    constexpr int steps = 28;
    constexpr float reach = 7;      // metres
    float3 from = p + normal * (0.01 + 0.0015 * z);
    float shadow = 0, before = 0;
    for (int i = 0; i < steps; ++i) {
        float share = (i + dither(at)) / steps, t = reach * share * sqrt(share);
        float3 q = from + s.light.xyz * t;
        if (q.z < 0.1) break;
        float2 to = pixelOf(s, q);
        float2 edge = min(to - s.viewport.xy, s.viewport.xy + s.viewport.zw - to);
        if (min(edge.x, edge.y) < 1) break;
        float behind = q.z - ahead(s, depth.read(uint2(to)));
        // Behind what is seen there, but not so far that the ray passes behind it
        if (behind > 0.01 + 0.001 * z && behind < 0.25 + (t - before)) {
            shadow = (1 - smoothstep(0.5, 1.0, share)) * smoothstep(0.0, 0.05 * min(s.viewport.z, s.viewport.w), min(edge.x, edge.y));
            break;
        }
        before = t;
    }
    return float4(1 - shadow * most, z, 0, 1);
}

// The light that comes through between what stands before the sun, gathered along the way to it
fragment float4 sunBeams(Blit v [[stage_in]], constant Sun &s [[buffer(0)]], constant float2 &size [[buffer(1)]],
                         depth2d<float> depth [[texture(0)]], texture2d<float> picture [[texture(1)]]) {
    if (s.sun.z < 0.05) return 0;
    float2 pixel = v.position.xy / size * float2(depth.get_width(), depth.get_height());
    float2 to = pixelOf(s, s.sun.xyz), low = s.viewport.xy, high = low + s.viewport.zw - 1;
    float unit = s.viewport.w;
    constexpr int steps = 48;
    float3 sum = 0;
    float start = dither(uint2(v.position.xy));
    for (int i = 0; i < steps; ++i) {
        float2 q = mix(pixel, to, (i + start) / steps);
        if (any(q < low) || any(q > high)) continue;
        uint2 at = uint2(q);
        if (depth.read(at) > 0) continue;
        float away = length(q - to) / unit;
        float bright = dot(picture.read(at).rgb, float3(0.299, 0.587, 0.114));
        sum += smoothstep(0.35, 0.9, bright) * exp(-away * away * 5);
    }
    // Less of it further from the sun, and as the sun leaves the picture
    float2 out = max(max(low - to, to - high), 0) / unit;
    float near = exp(-1.6 * length(pixel - to) / unit) * saturate(1 - 2.5 * max(out.x, out.y));
    return float4(sum / steps * near * s.color.rgb, 1);
}

// Both over the picture, which is multiplied by the alpha
fragment float4 sunLight(Blit v [[stage_in]], constant Sun &s [[buffer(0)]],
                         texture2d<float> shadows [[texture(0)]], texture2d<float> beams [[texture(1)]]) {
    constexpr sampler smooth(filter::linear, address::clamp_to_edge);
    int2 at = int2(v.position.xy), high = int2(shadows.get_width(), shadows.get_height()) - 1;
    float z = shadows.read(uint2(at)).g, sum = 0, all = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i) {
            float2 q = shadows.read(uint2(clamp(at + int2(i, j), int2(0), high))).rg;
            float weight = abs(q.g - z) < 0.05 + 0.02 * z ? 1 : 0.001;
            sum += weight * q.r;
            all += weight;
        }
    float2 uv = v.position.xy / float2(high + 1);
    float2 texel = 1 / float2(beams.get_width(), beams.get_height());
    float3 beam = 0;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) beam += beams.sample(smooth, uv + (float2(i, j) * 2 - 1) * texel).rgb;
    // The sky has the sun's own glow already
    beam *= 0.25 * (z > 50000 ? 0.18 : 0.75) * s.sun.w;
    float shade = mix(1.0, sum / all, 0.55 * s.sun.w);
    return float4(beam, shade * (1 - 0.6 * max3(beam.r, beam.g, beam.b)));
}
