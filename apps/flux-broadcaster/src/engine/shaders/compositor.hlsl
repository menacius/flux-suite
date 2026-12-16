// Flux Broadcaster compositor shaders. Compiled at build time by fxc into
// headers (one per entry point); see CMakeLists.txt.

cbuffer Draw : register(b0)
{
    // Affine map from the unit quad (u, v in 0..1, v down) to NDC.
    float4 row0;     // ndc.x = row0.x * u + row0.y * v + row0.z
    float4 row1;     // ndc.y = row1.x * u + row1.y * v + row1.z
    float4 uvRect;   // source crop: u0, v0, u1, v1
    float4 params;   // x opacity, y time (s), z mix, w target aspect
};

Texture2D tex0 : register(t0);
Texture2D tex1 : register(t1);
SamplerState linearClamp : register(s0);

struct VSOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;   // source uv (cropped)
    float2 local : TEXCOORD1; // 0..1 across the quad
};

// Triangle strip, 4 vertices.
VSOut vs_quad(uint id : SV_VertexID)
{
    float2 q = float2(id & 1, id >> 1);
    VSOut o;
    o.position = float4(row0.x * q.x + row0.y * q.y + row0.z,
                        row1.x * q.x + row1.y * q.y + row1.z, 0.0, 1.0);
    o.uv = lerp(uvRect.xy, uvRect.zw, q);
    o.local = q;
    return o;
}

float4 ps_rgba(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.uv);
    return float4(c.rgb, c.a * params.x);
}

// Premultiplied alpha (Flux Motion titles): back to straight alpha after
// filtering, so the layer blends like every other one.
float4 ps_rgba_premultiplied(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.uv);
    float3 rgb = c.a > 0.0 ? saturate(c.rgb / c.a) : 0.0.xxx;
    return float4(rgb, c.a * params.x);
}

// Same, ignoring source alpha (display/window capture has undefined alpha).
float4 ps_rgbx(VSOut i) : SV_Target
{
    float3 c = tex0.Sample(linearClamp, i.uv).rgb;
    return float4(c, params.x);
}

// NV12 camera frames: Y in tex0 (R8), CbCr in tex1 (R8G8), BT.709 limited range.
float4 ps_nv12(VSOut i) : SV_Target
{
    float y = tex0.Sample(linearClamp, i.uv).r;
    float2 cbcr = tex1.Sample(linearClamp, i.uv).rg;
    y = (y - 16.0 / 255.0) * (255.0 / 219.0);
    cbcr = (cbcr - 128.0 / 255.0) * (255.0 / 224.0);
    float3 rgb = float3(y + 1.5748 * cbcr.y,
                        y - 0.1873 * cbcr.x - 0.4681 * cbcr.y,
                        y + 1.8556 * cbcr.x);
    return float4(saturate(rgb), params.x);
}

// Colour bars with a moving sweep and ring, so a stall shows at once.
float4 ps_test_pattern(VSOut i) : SV_Target
{
    static const float3 top[7] = {
        float3(0.75, 0.75, 0.75), float3(0.75, 0.75, 0.0), float3(0.0, 0.75, 0.75), float3(0.0, 0.75, 0.0),
        float3(0.75, 0.0, 0.75), float3(0.75, 0.0, 0.0), float3(0.0, 0.0, 0.75) };
    float2 uv = i.local;
    int index = clamp(int(uv.x * 7.0), 0, 6);
    float3 color;
    if (uv.y < 0.67)
        color = top[index];
    else if (uv.y < 0.75)
        color = top[6 - index] * ((uint(index) & 1u) == 0u ? 1.0 : 0.15);
    else
        color = uv.xxx;

    float sweep = frac(params.y * 0.25);
    color += 0.6 * (1.0 - smoothstep(0.0, 0.004, abs(uv.x - sweep)));
    float aspect = params.w;
    float2 centre = float2(0.5 + 0.3 * cos(params.y), 0.5 + 0.3 * sin(params.y) * aspect);
    float2 d = (uv - centre) * float2(aspect, 1.0);
    float ring = 1.0 - smoothstep(0.004, 0.008, abs(length(d) - 0.06));
    color = lerp(color, 1.0.xxx, ring);

    // Sync flash: a white square for the first 100 ms of every second of the
    // engine clock, when the test tone beeps, to measure audio/video offset.
    if (frac(params.y) < 0.1 && uv.x > 0.02 && uv.x < 0.1 && uv.y > 0.79 && uv.y < 0.79 + 0.08 * aspect)
        color = 1.0.xxx;
    return float4(color, 1.0);
}

float4 ps_copy(VSOut i) : SV_Target
{
    return float4(tex0.Sample(linearClamp, i.local).rgb, 1.0);
}

// Transition: from tex0 to tex1 by params.z.
float4 ps_crossfade(VSOut i) : SV_Target
{
    float3 a = tex0.Sample(linearClamp, i.local).rgb;
    float3 b = tex1.Sample(linearClamp, i.local).rgb;
    return float4(lerp(a, b, params.z), 1.0);
}

// Encoder input: RGB to NV12, BT.709 limited range. Luma renders to plane 0
// (R8) at full size; chroma to plane 1 (R8G8) at half size, where one
// bilinear tap at the centre of each 2x2 block averages the four pixels.
static const float3 kLuma709 = float3(0.2126, 0.7152, 0.0722);

float ps_luma(VSOut i) : SV_Target
{
    float3 rgb = tex0.Sample(linearClamp, i.local).rgb;
    return 16.0 / 255.0 + (219.0 / 255.0) * dot(rgb, kLuma709);
}

float2 ps_chroma(VSOut i) : SV_Target
{
    float3 rgb = tex0.Sample(linearClamp, i.local).rgb;
    float y = dot(rgb, kLuma709);
    float2 cbcr = float2((rgb.b - y) / 1.8556, (rgb.r - y) / 1.5748);
    return 128.0 / 255.0 + (224.0 / 255.0) * cbcr;
}
