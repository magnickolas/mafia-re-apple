// The vehicles' paint and chrome (--car-reflections), appended to water.metal: the reflection worked out at every pixel
// instead of every vertex, with the map's own sky in it, stronger the lower the surface is looked along, and the sun's
// or the moon's highlight.

// The headlights' shine on the lacquer: a small bright spot for each lamp in a faint wide one
float3 glints(constant Spot *spots, float3 normal, float3 fromEye) {
    float3 light = 0, toEye = -normalize(fromEye);
    for (uint i = 0; i < 4 && spots[i].on != 0; ++i) {
        constant Spot &s = spots[i];
        float3 to = float3(s.pos) - fromEye;
        float distance = length(to);
        to /= max(distance, 0.0001f);
        float facing = saturate(dot(normal, normalize(toEye + to)));
        float shine = 0.8 * pow(facing, 400) + 0.12 * pow(facing, 40);
        light += float3(s.color) * (shine * smoothstep(0.0, 0.2, dot(normal, to)) * reaching(s, to, distance));
    }
    return light;
}
fragment float4 shadeCar(SpotRaster v [[stage_in]], constant Uniforms &u [[buffer(0)]],
                         constant Spot *spots [[buffer(1)]], constant Water &w [[buffer(2)]],
                         texture2d<float> t0 [[texture(0)]], texture2d<float> t1 [[texture(1)]],
                         texture2d<float> sky [[texture(2)]],
                         sampler s0 [[sampler(0)]], sampler s1 [[sampler(1)]]) {
    constexpr sampler clamped(filter::linear, mip_filter::linear, address::clamp_to_edge);
    float3x3 axes(w.axes[0].xyz, w.axes[1].xyz, w.axes[2].xyz);
    float3 own = normalize(v.normal);     // in the model's space, as the spots are
    float3 light = v.diffuse.rgb + spotlight(spots, own, v.fromEye);
    float4 c = combined(u, float4(saturate(light), v.diffuse.a), v.coords, t0, t1, s0, s1, 0, false);

    float3 normal = normalize(axes * v.normal), toEye = -normalize(axes * v.fromEye);
    // Between vertices the normal can turn away from the eye though the face doesn't
    float away = dot(normal, toEye);
    if (away < 0.02) normal = normalize(normal + toEye * (0.02 - away));
    float cosine = saturate(dot(normal, toEye));
    float3 mirrored = reflect(-toEye, normal);

    // The original's picture (EnvProcess, ENVMODE_REFLECT_Y): straight up in the middle, the horizon around it
    float2 place = 0.5 + mirrored.xz / (2.828427 * sqrt(max(1 + mirrored.y, 0.0001)));
    float3 picture = t1.sample(clamped, place).rgb;
    // Under a roof it is all there is to reflect, as much of it as in the original where the surface faces the eye
    float grazing = pow(1 - cosine, 3);
    float3 plain = mix(c.rgb, picture, argb(u.factor).a + 0.35 * grazing);

    // Its bright part is the sky, whose place the map's own takes; the rest, a dark skyline and the ground, gets as
    // bright as that sky makes it
    float3 above = skyTowards(normalize(float3(mirrored.x, max(mirrored.y, 0.05), mirrored.z)), sky);
    float3 overhead = skyTowards(float3(0, 1, 0), sky);
    float day = saturate(1.3 * dot(0.5 * (above + overhead), float3(0.299, 0.587, 0.114)));
    float bright = dot(picture, float3(0.299, 0.587, 0.114));
    float3 around = mix(picture * day, above * (0.75 + 0.5 * bright), smoothstep(0.32, 0.6, bright));
    float share = 0.20 + 0.60 * grazing;
    float3 open = mix(c.rgb, around, share);

    // The highlight: a tight one from the lacquer in a faint wide one. Dark clouds leave little of it
    float clear = smoothstep(0.32, 0.6, dot(skyTowards(w.sun.xyz, sky), float3(0.299, 0.587, 0.114)));
    float3 halfway = normalize(toEye + w.sun.xyz);
    float facing = saturate(dot(normal, halfway));
    float lit = smoothstep(0.0, 0.2, dot(normal, w.sun.xyz));
    open += w.sunColor.rgb * clear * lit * (0.8 * pow(facing, 300) + 0.16 * pow(facing, 35));

    c.rgb = mix(plain, open, w.sunColor.w) + glints(spots, own, v.fromEye);
    return fogged(u, saturate(c), v.position.w, v.fog);
}
