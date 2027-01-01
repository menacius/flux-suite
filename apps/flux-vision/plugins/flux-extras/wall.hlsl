// An effect: the picture many times, as a wall of screens.
float4 effect(float2 uv)
{
    float many = 1.0 + floor(params.x * 7.0 + 0.5);
    float2 at = uv * many;
    float2 inside = frac(at);
    float gap = params.y * 0.1;
    if (any(inside < gap) || any(inside > 1.0 - gap))
        return float4(0.0, 0.0, 0.0, 1.0);
    return sample_image((inside - gap) / (1.0 - 2.0 * gap));
}
