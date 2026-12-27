// An example for Flux Broadcaster's "Custom shader" filter. Choose this file
// in the filter; saving it in an editor applies it at once.
//
// Define float4 effect(float2 uv). You have:
//   float4 sample_image(float2 uv)  the picture: linear light, straight alpha
//   float time                      seconds
//   float width, height             the picture's size in pixels
//   float4 params                   the filter's four sliders, 0..1

float4 effect(float2 uv)
{
    // A soft wave of light crossing the picture: params.x its speed,
    // params.y its width, params.z its strength.
    float4 c = sample_image(uv);
    float at = frac(time * params.x * 0.5) * 2.0 - 0.5;
    float band = saturate(1.0 - abs(uv.x + uv.y * 0.2 - at) / (params.y * 0.3 + 0.02));
    c.rgb += band * band * params.z;
    return c;
}
