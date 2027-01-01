// An effect: the bars of a wider film, above and below.
float4 effect(float2 uv)
{
    float4 c = sample_image(uv);
    float wide = lerp(1.78, 2.76, params.x);
    float tall = (width / height) / wide;
    float away = abs(uv.y - 0.5) * 2.0;
    return away > tall ? float4(0.0, 0.0, 0.0, 1.0) : c;
}
