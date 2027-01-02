// An effect: the picture as printed dots.
float4 effect(float2 uv)
{
    float cell = lerp(4.0, 40.0, params.x) * height / 1080.0;
    float2 pixel = uv * float2(width, height);
    float2 turned = float2(pixel.x + pixel.y, pixel.y - pixel.x) * 0.7071;
    float2 middle = (floor(turned / cell) + 0.5) * cell;
    float2 back = float2(middle.x - middle.y, middle.x + middle.y) * 0.7071;
    float4 here = sample_image(uv);
    float4 dot_colour = sample_image(back / float2(width, height));
    float bright = sqrt(saturate(dot(dot_colour.rgb, float3(0.2126, 0.7152, 0.0722))));
    float ring = length(turned - middle) / cell;
    float ink = smoothstep(0.02, -0.02, ring - bright * 0.75);
    float3 colour = dot_colour.rgb / max(bright * bright, 0.05) * ink;
    return float4(lerp(here.rgb, saturate(colour), params.y), here.a);
}
