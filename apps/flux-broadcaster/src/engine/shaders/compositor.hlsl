// Flux Broadcaster compositor shaders. Compiled at build time by fxc into
// headers (one per entry point); see CMakeLists.txt.

cbuffer Draw : register(b0)
{
    // Affine map from the unit quad (u, v in 0..1, v down) to NDC.
    float4 row0;     // ndc.x = row0.x * u + row0.y * v + row0.z
    float4 row1;     // ndc.y = row1.x * u + row1.y * v + row1.z
    float4 uvRect;   // source crop: u0, v0, u1, v1
    float4 params;   // x opacity, y time (s), z mix, w target aspect
    float4 color;    // encoder input: x transfer (0 SDR, 1 PQ, 2 HLG), y 1 for 10-bit, z SDR white (nits);
                     // scRGB layer: x scale to canvas units
};

Texture2D tex0 : register(t0);
Texture2D tex1 : register(t1);
SamplerState linearClamp : register(s0);

// ---- Colour ----
// Canvases are linear light, Rec.709 primaries, 1.0 = SDR reference white.
// SDR sources are sRGB-encoded; they are decoded after filtering, and
// outputs encode with the exact inverse, so SDR in gives SDR out unchanged.

float3 srgb_to_linear(float3 c)
{
    c = saturate(c);
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

float3 linear_to_srgb(float3 c)
{
    c = saturate(c);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

// Above white, scale the colour down to fit instead of clipping each
// channel, so a bright colour keeps its hue in SDR.
float3 fit_sdr(float3 c)
{
    c = max(c, 0.0);
    float m = max(c.r, max(c.g, c.b));
    return m > 1.0 ? c / m : c;
}

static const float3x3 kRec709To2020 = {
    0.6274040, 0.3292820, 0.0433136,
    0.0690970, 0.9195400, 0.0113612,
    0.0163916, 0.0880132, 0.8955950 };

float3 pq_oetf(float3 nits)
{
    const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    float3 y = pow(saturate(nits / 10000.0), m1);
    return pow(max((c1 + c2 * y) / (1.0 + c3 * y), 0.0), m2);
}

float3 hlg_oetf(float3 e)
{
    const float a = 0.17883277, b = 0.28466892, c = 0.55991073;
    e = saturate(e);
    return e <= 1.0 / 12.0 ? sqrt(3.0 * e) : a * log(12.0 * e - b) + c;
}

// Luma weights of the output: Rec.709 for SDR, Rec.2020 for HDR.
float3 output_luma_weights()
{
    return color.x < 0.5 ? float3(0.2126, 0.7152, 0.0722) : float3(0.2627, 0.6780, 0.0593);
}

// Linear canvas colour to the output's non-linear R'G'B'. HLG has a
// 1000-nit nominal peak: scene light is scaled so that the reference
// display (OOTF gamma 1.2) shows SDR white at color.z nits.
float3 encode_output(float3 rgb)
{
    // color.x is the same for every pixel of the pass: a real branch, so
    // each pixel evaluates only its output's transfer function.
    float3 result;
    [branch] if (color.x < 0.5) {
        result = linear_to_srgb(fit_sdr(rgb));
    } else {
        float3 wide = max(mul(kRec709To2020, max(rgb, 0.0)), 0.0);
        [branch] if (color.x < 1.5)
            result = pq_oetf(wide * color.z);
        else
            result = hlg_oetf(wide * pow(max(color.z, 0.0) / 1000.0, 1.0 / 1.2));
    }
    return result;
}

// A code value of the output's bit depth, limited range, as the render
// target stores it: R8 directly; R16 for P010, whose top 10 bits the
// encoder reads, so the value is rounded to 10 bits first.
float quantize(float v, float black, float range)
{
    float code8 = (black + range * v) / 255.0;
    float code10 = floor(4.0 * black + 4.0 * range * v + 0.5) * 64.0 / 65535.0;
    return color.y < 0.5 ? code8 : code10;
}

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
    return float4(srgb_to_linear(c.rgb), c.a * params.x);
}

// Premultiplied alpha (Flux Motion titles): back to straight alpha after
// filtering, so the layer blends like every other one.
float4 ps_rgba_premultiplied(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.uv);
    float3 rgb = c.a > 0.0 ? saturate(c.rgb / c.a) : 0.0.xxx;
    return float4(srgb_to_linear(rgb), c.a * params.x);
}

// Same, ignoring source alpha (display/window capture has undefined alpha).
float4 ps_rgbx(VSOut i) : SV_Target
{
    float3 c = tex0.Sample(linearClamp, i.uv).rgb;
    return float4(srgb_to_linear(c), params.x);
}

float pq_from_nits(float nits)
{
    const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    float y = pow(saturate(nits / 10000.0), m1);
    return pow(max((c1 + c2 * y) / (1.0 + c3 * y), 0.0), m2);
}

float nits_from_pq(float e)
{
    const float m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const float c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    float p = pow(saturate(e), 1.0 / m2);
    return 10000.0 * pow(max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}

// HDR into SDR range (ITU-R BT.2390 EETF): from [0, peak] to [0, 1] in
// canvas units, in PQ space, on the largest channel so hues are kept.
// Dark and mid tones pass unchanged; the knee is where the curve starts
// rolling off towards the peak.
float3 tone_map_sdr(float3 c, float peak)
{
    const float W = 203.0; // any reference: PQ needs absolute values
    float m = max(c.r, max(c.g, c.b));
    float srcPeak = pq_from_nits(peak * W);
    float maxLum = pq_from_nits(W) / srcPeak;
    float ks = max(1.5 * maxLum - 0.5, 0.0);
    float e1 = min(pq_from_nits(m * W) / srcPeak, 1.0);
    float t = (e1 - ks) / max(1.0 - ks, 1e-4);
    float t2 = t * t, t3 = t2 * t;
    float rolled = (2.0 * t3 - 3.0 * t2 + 1.0) * ks + (t3 - 2.0 * t2 + t) * (1.0 - ks) + (-2.0 * t3 + 3.0 * t2) * maxLum;
    float e2 = e1 > ks ? rolled : e1;
    float m2 = nits_from_pq(e2 * srcPeak) / W;
    return m > 1e-6 && peak > 1.0 ? c * (m2 / m) : c;
}

// Linear FP16 (HDR display or window capture, scRGB): already linear with
// Rec.709 primaries; scaled so the desktop's SDR white becomes 1.0. For
// SDR canvases (color.y) tone mapped from the display's peak (color.z).
float4 ps_scrgb(VSOut i) : SV_Target
{
    float3 c = max(tex0.Sample(linearClamp, i.uv).rgb, 0.0) * color.x;
    float3 mapped = tone_map_sdr(c, color.z);
    return float4(color.y > 0.5 ? mapped : c, params.x);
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
    return float4(srgb_to_linear(rgb), params.x);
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

// Monitors: the linear canvas as 8-bit sRGB for the interface (HDR above
// white is fitted, not tone mapped, for now).
float4 ps_monitor(VSOut i) : SV_Target
{
    float3 c = tex0.Sample(linearClamp, i.local).rgb;
    return float4(linear_to_srgb(fit_sdr(c)), 1.0);
}

// Encoder input: linear canvas to Y'CbCr 4:2:0, limited range, NV12 (8-bit)
// or P010 (10-bit). Luma renders to plane 0 at full size; chroma to plane 1
// at half size from the four pixels of each 2x2 block, each encoded first,
// so a flat area gives exactly the code values of its colour.
float ps_luma(VSOut i) : SV_Target
{
    float3 e = encode_output(tex0.Sample(linearClamp, i.local).rgb);
    return quantize(dot(e, output_luma_weights()), 16.0, 219.0);
}

float2 ps_chroma(VSOut i) : SV_Target
{
    float w0, h0;
    tex0.GetDimensions(w0, h0);
    float2 texel = 1.0 / float2(w0, h0);
    float3 w = output_luma_weights();
    float3 e = 0.0;
    [unroll] for (int k = 0; k < 4; ++k) {
        float2 offset = float2(k & 1 ? 0.5 : -0.5, k & 2 ? 0.5 : -0.5) * texel;
        e += encode_output(tex0.Sample(linearClamp, i.local + offset).rgb);
    }
    e *= 0.25;
    float y = dot(e, w);
    float kb = 2.0 * (1.0 - w.b), kr = 2.0 * (1.0 - w.r);
    return float2(quantize((e.b - y) / kb, 128.0, 224.0), quantize((e.r - y) / kr, 128.0, 224.0));
}
