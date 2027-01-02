// A transition: the picture at `uv` when it is `t` (0 to 1) through.
// from(uv), to(uv): the two pictures, premultiplied. hash(v): a random number. p[0].x, p[0].y, ...: the parameters.
float noise(float2 v)
{
    float2 i = floor(v), f = frac(v);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + 1.0), f.x), f.y);
}
float4 transition(float2 uv, float t)
{
    float2 v = uv * float2(aspect, 1.0) * p[0].x;
    float n = noise(v) * 0.6 + noise(v * 2.7 + 9.0) * 0.28 + noise(v * 6.1 + 3.0) * 0.12;
    float soft = 0.01 + p[0].y / 100.0 * 0.5;
    return lerp(from(uv), to(uv), smoothstep(n, n + soft, t * (1.0 + soft)));
}
