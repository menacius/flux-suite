// An effect: one colour of the picture changed, the others left alone.
float3 to_hsv(float3 c)
{
    float high = max(c.r, max(c.g, c.b)), low = min(c.r, min(c.g, c.b)), d = high - low;
    float h = 0.0;
    if (d > 1e-5)
        h = high == c.r ? (c.g - c.b) / d : high == c.g ? 2.0 + (c.b - c.r) / d : 4.0 + (c.r - c.g) / d;
    return float3(frac(h / 6.0 + 1.0), high > 1e-5 ? d / high : 0.0, high);
}
float3 to_rgb(float3 c)
{
    float3 p = abs(frac(c.x + float3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0);
    return c.z * lerp(1.0, saturate(p - 1.0), c.y);
}
float4 effect(float2 uv)
{
    float4 c = sample_image(uv);
    float3 hsv = to_hsv(pow(saturate(c.rgb), 1.0 / 2.2));
    float away = abs(frac(hsv.x - params.x + 0.5) - 0.5);
    float wide = lerp(0.01, 0.25, params.y);
    float here = smoothstep(wide * 1.5, wide * 0.7, away) * smoothstep(0.05, 0.2, hsv.y);
    hsv.x = frac(hsv.x + (params.z - 0.5) * here + 1.0);
    hsv.y = saturate(hsv.y * lerp(1.0, params.w * 2.0, here));
    return float4(pow(saturate(to_rgb(hsv)), 2.2), c.a);
}
