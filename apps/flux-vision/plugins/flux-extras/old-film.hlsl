// An effect: the picture at `uv`. sample_image(uv): what it is put on (linear
// light, straight alpha). params: the sliders, 0 to 1. time: seconds.
float hash(float2 v) { return frac(sin(dot(v, float2(127.1, 311.7))) * 43758.5453); }
float4 effect(float2 uv)
{
    float turn = floor(time * 18.0); // an old camera's frames
    float2 shake = (float2(hash(float2(turn, 1.0)), hash(float2(turn, 2.0))) - 0.5) * 0.008 * params.z;
    float4 c = sample_image(uv + shake);
    float grey = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
    c.rgb = lerp(c.rgb, grey * float3(1.12, 0.95, 0.72), params.x);
    float grain = hash(floor(uv * float2(width, height) / 2.0) + turn * 17.0) - 0.5;
    c.rgb *= 1.0 + grain * params.y * 0.9;
    c.rgb *= 1.0 - (hash(float2(turn, 5.0)) * 0.12) * params.x;
    float2 d = uv - 0.5;
    c.rgb *= 1.0 - dot(d, d) * 1.1 * params.x;
    return float4(max(c.rgb, 0.0), c.a);
}
