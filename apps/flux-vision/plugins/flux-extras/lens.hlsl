// An effect: the bend of a wide lens, taken away or put on; half is none.
float4 effect(float2 uv)
{
    float2 shape = float2(width / height, 1.0);
    float2 d = (uv - 0.5) * shape;
    float bend = (params.x - 0.5) * 1.2;
    float zoom = lerp(0.5, 1.5, params.y);
    float2 from = d / zoom * (1.0 + bend * dot(d, d)) / shape + 0.5;
    if (any(from < 0.0) || any(from > 1.0))
        return float4(0.0, 0.0, 0.0, 0.0);
    return sample_image(from);
}
