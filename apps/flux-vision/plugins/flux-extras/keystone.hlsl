// An effect: each side of the picture shorter or longer, as a wall seen from
// its side; half is as it was.
float4 effect(float2 uv)
{
    float4 by = (params - 0.5) * 1.2; // top, bottom, left, right
    float2 d = uv - 0.5;
    float across = 1.0 + lerp(by.x, by.y, uv.y), down = 1.0 + lerp(by.z, by.w, uv.x);
    float2 from = d / max(float2(across, down), 0.05) + 0.5;
    if (any(from < 0.0) || any(from > 1.0))
        return float4(0.0, 0.0, 0.0, 0.0);
    return sample_image(from);
}
