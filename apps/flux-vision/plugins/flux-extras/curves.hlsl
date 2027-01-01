// An effect: the tones in four parts, each up or down; half is as it was.
float3 to_screen(float3 c) { return pow(saturate(c), 1.0 / 2.2); }
float curve(float v)
{
    float4 by = (params - 0.5) * 0.5;
    // Bells that fade into one another, zero at black and at white.
    float4 middle = float4(0.15, 0.38, 0.62, 0.85);
    float4 bell = exp(-pow((v - middle) / 0.14, 2.0));
    return v + dot(by, bell) * saturate(v * 12.0) * saturate((1.0 - v) * 12.0);
}
float4 effect(float2 uv)
{
    float4 c = sample_image(uv);
    float3 s = to_screen(c.rgb);
    s = float3(curve(s.r), curve(s.g), curve(s.b));
    return float4(pow(saturate(s), 2.2), c.a);
}
