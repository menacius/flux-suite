// An effect: the darks in one colour, the lights in another.
float3 hue(float h) { return pow(saturate(abs(frac(h + float3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0), 2.2); }
float4 effect(float2 uv)
{
    float4 c = sample_image(uv);
    float bright = pow(saturate(dot(c.rgb, float3(0.2126, 0.7152, 0.0722))), 1.0 / 2.2);
    float3 dark = hue(params.x) * 0.12, light = lerp(hue(params.y), 1.0, params.z);
    return float4(lerp(c.rgb, lerp(dark, light, bright * bright), params.w), c.a);
}
