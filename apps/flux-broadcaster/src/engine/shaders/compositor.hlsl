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
Texture2D tex2 : register(t2); // a luma wipe's image (ps_crossfade)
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

// A layer's colour as its blending mode needs it (color.w; 0 Normal and the
// decode passes: straight alpha). The fixed blend of the other modes takes no
// alpha, so it is in the colour: 1 premultiplied (add, subtract, lighten), 2
// faded towards white, which changes nothing (multiply, darken), 3
// premultiplied and kept in 0..1 (screen).
float4 layer_output(float3 rgb, float a)
{
    int mode = int(color.w + 0.5);
    if (mode == 1)
        rgb *= saturate(a);
    else if (mode == 2)
        rgb = lerp(1.0.xxx, rgb, saturate(a));
    else if (mode == 3)
        rgb = saturate(rgb) * saturate(a);
    return float4(rgb, a);
}

float4 ps_rgba(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.uv);
    return layer_output(srgb_to_linear(c.rgb), c.a * params.x);
}

// Premultiplied alpha (Flux Motion titles): back to straight alpha after
// filtering, so the layer blends like every other one.
float4 ps_rgba_premultiplied(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.uv);
    float3 rgb = c.a > 0.0 ? saturate(c.rgb / c.a) : 0.0.xxx;
    return layer_output(srgb_to_linear(rgb), c.a * params.x);
}

// Same, ignoring source alpha (display/window capture has undefined alpha).
float4 ps_rgbx(VSOut i) : SV_Target
{
    float3 c = tex0.Sample(linearClamp, i.uv).rgb;
    return layer_output(srgb_to_linear(c), params.x);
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
    return layer_output(color.y > 0.5 ? mapped : c, params.x);
}

// NV12 camera and media frames: Y in tex0 (R8), CbCr in tex1 (R8G8). color.z
// holds the picture's flags (SourcePicture::yuv): 1 full range, 2 BT.601,
// 4 upside down, 8 BT.2020, 16 PQ, 32 HLG; none is BT.709 limited range. The
// planes of P010 are read the same way (R16, R16G16). HDR pictures are tone
// mapped into SDR range.
float3 hdr_to_linear(float3 e, uint flags)
{
    float3 nits;
    if (flags & 16) {
        nits = float3(nits_from_pq(e.r), nits_from_pq(e.g), nits_from_pq(e.b));
    } else {
        const float a = 0.17883277, b = 0.28466892, c = 0.55991073;
        e = saturate(e);
        float3 light = float3(e.r <= 0.5 ? e.r * e.r / 3.0 : (exp((e.r - c) / a) + b) / 12.0,
                              e.g <= 0.5 ? e.g * e.g / 3.0 : (exp((e.g - c) / a) + b) / 12.0,
                              e.b <= 0.5 ? e.b * e.b / 3.0 : (exp((e.b - c) / a) + b) / 12.0);
        float y = dot(light, float3(0.2627, 0.6780, 0.0593));
        nits = 1000.0 * light * pow(max(y, 1e-6), 0.2);
    }
    const float3x3 k2020To709 = {
        1.6604910, -0.5876411, -0.0728499,
        -0.1245505, 1.1328999, -0.0083494,
        -0.0181508, -0.1005789, 1.1187297 };
    return tone_map_sdr(max(mul(k2020To709, nits / 203.0), 0.0), 1000.0 / 203.0);
}

float4 ps_nv12(VSOut i) : SV_Target
{
    uint flags = uint(color.z + 0.5);
    float2 uv = (flags & 4) ? float2(i.uv.x, 1.0 - i.uv.y) : i.uv;
    float y = tex0.Sample(linearClamp, uv).r;
    float2 cbcr = tex1.Sample(linearClamp, uv).rg - 128.0 / 255.0;
    if (!(flags & 1)) {
        y = (y - 16.0 / 255.0) * (255.0 / 219.0);
        cbcr *= 255.0 / 224.0;
    }
    float3 rgb = (flags & 2) ? float3(y + 1.4020 * cbcr.y, y - 0.3441 * cbcr.x - 0.7141 * cbcr.y, y + 1.7720 * cbcr.x)
                             : float3(y + 1.5748 * cbcr.y, y - 0.1873 * cbcr.x - 0.4681 * cbcr.y, y + 1.8556 * cbcr.x);
    if (flags & 8)
        rgb = float3(y + 1.4746 * cbcr.y, y - 0.16455 * cbcr.x - 0.57135 * cbcr.y, y + 1.8814 * cbcr.x);
    if (flags & 48)
        return layer_output(hdr_to_linear(rgb, flags), params.x);
    return layer_output(srgb_to_linear(rgb), params.x);
}

// UYVY (NDI) to 8-bit sRGB, drawn 1:1 into a picture as wide as the frame:
// tex0 holds a pair of pixels per texel (R Cb, G Y0, B Cr, A Y1), limited
// range; color.x is 1 for BT.601 (SD), else BT.709. Chroma is sited with the
// even pixel, so an odd pixel takes the mean of its pair's and the next one's.
float4 ps_uyvy(VSOut i) : SV_Target
{
    uint width, height;
    tex0.GetDimensions(width, height);
    int2 p = int2(i.position.xy);
    int pair = p.x >> 1;
    float4 c = tex0.Load(int3(pair, p.y, 0));
    float y = (p.x & 1) ? c.a : c.g;
    float2 cbcr = c.rb;
    if (p.x & 1)
        cbcr = 0.5 * (cbcr + tex0.Load(int3(min(pair + 1, int(width) - 1), p.y, 0)).rb);
    y = (y - 16.0 / 255.0) * (255.0 / 219.0);
    cbcr = (cbcr - 128.0 / 255.0) * (255.0 / 224.0);
    float3 rgb = color.x > 0.5 ? float3(y + 1.4020 * cbcr.y, y - 0.3441 * cbcr.x - 0.7141 * cbcr.y, y + 1.7720 * cbcr.x)
                               : float3(y + 1.5748 * cbcr.y, y - 0.1873 * cbcr.x - 0.4681 * cbcr.y, y + 1.8556 * cbcr.x);
    return float4(saturate(rgb), 1.0);
}

// A filtered picture: canvas units with straight alpha.
float4 ps_linear(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.uv);
    return layer_output(c.rgb, c.a * params.x);
}

// A picture that layers added up on a transparent target (colour premultiplied
// by its alpha) into straight alpha, for the filters.
float4 ps_unpremultiply(VSOut i) : SV_Target
{
    float4 c = tex0.Sample(linearClamp, i.local);
    return float4(c.a > 1e-5 ? c.rgb / c.a : 0.0.xxx, c.a);
}

// Nothing: drawn with a "largest of the two" blend over what a Subtract layer
// covered, so the canvas does not stay below black.
float4 ps_zero(VSOut i) : SV_Target
{
    return 0.0.xxxx;
}

// ---- Scale filtering (point, bicubic, Lanczos, area) ----
// Two passes, one per axis, on sRGB values with premultiplied alpha, as OBS
// scales; values above white keep their curve. uvRect: the part read (x, y,
// w, h, in texels); params.xy: the size written; params.z: 1 for the vertical
// (second) pass; color.w: 1 point, 2 bicubic, 3 Lanczos, 4 area.

float3 to_perceptual(float3 c) { c = max(c, 0.0); return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055; }
float3 from_perceptual(float3 c) { c = max(c, 0.0); return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4); }

float scale_weight(float x, int mode)
{
    float result = 0.0;
    x = abs(x);
    if (mode == 2) { // Catmull-Rom
        if (x < 1.0)
            result = (1.5 * x - 2.5) * x * x + 1.0;
        else if (x < 2.0)
            result = ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0;
    } else if (x < 1e-4) {
        result = 1.0;
    } else if (x < 3.0) {
        float a = 3.14159265 * x;
        result = 3.0 * sin(a) * sin(a / 3.0) / (a * a);
    }
    return result;
}

float4 ps_resample(VSOut i) : SV_Target
{
    int mode = int(color.w + 0.5);
    bool vertical = params.z > 0.5;
    int axisStart = int(vertical ? uvRect.y : uvRect.x);
    int axisSize = int(vertical ? uvRect.w : uvRect.z);
    int2 out_ = int2(i.position.xy);
    // Texels of the source for one pixel written, and its centre in them.
    float ratio = (vertical ? uvRect.w : uvRect.z) / (vertical ? params.y : params.x);
    float centre = (vertical ? i.position.y : i.position.x) * ratio;
    // The vertical pass reads what the horizontal one wrote: from the origin.
    int2 other = vertical ? int2(out_.x, 0) : int2(0, out_.y + int(uvRect.y));
    int2 step_ = vertical ? int2(0, 1) : int2(1, 0);
    if (vertical)
        axisStart = 0;
    float4 sum = 0.0;
    float total = 0.0;
    if (mode == 1) {
        int at = clamp(int(centre), 0, axisSize - 1);
        sum = tex0.Load(int3(other + step_ * (axisStart + at), 0));
        if (!vertical)
            sum = float4(to_perceptual(sum.rgb) * sum.a, sum.a);
        total = 1.0;
    } else {
        // Shrinking widens the filter, so that nothing between is skipped
        // (to four times: further down it is a matter of taste).
        float wide = clamp(ratio, 1.0, 4.0);
        float radius = mode == 4 ? max(ratio, 1.0) * 0.5 : (mode == 2 ? 2.0 : 3.0) * wide;
        radius = min(radius, 12.0);
        int first = int(floor(centre - radius)), last = int(ceil(centre + radius));
        [loop] for (int n = first; n < last; ++n) {
            float w = mode == 4 ? max(0.0, min(n + 1.0, centre + radius) - max(float(n), centre - radius))
                                : scale_weight((n + 0.5 - centre) / wide, mode);
            if (w == 0.0)
                continue;
            float4 c = tex0.Load(int3(other + step_ * (axisStart + clamp(n, 0, axisSize - 1)), 0));
            if (!vertical)
                c = float4(to_perceptual(c.rgb) * c.a, c.a);
            sum += c * w;
            total += w;
        }
    }
    sum /= max(total, 1e-5);
    if (!vertical)
        return sum;
    float a = saturate(sum.a);
    return float4(from_perceptual(a > 1e-5 ? sum.rgb / a : 0.0.xxx), a);
}

// ---- Filters ----
// Each filter pass reads the picture so far (tex0, canvas units, straight
// alpha) whole and writes the next one. Its values are in uvRect (p0-p3),
// params (p4-p7) and color (p8-p10); color.w is the kind.

float3 rgb_from_hex(float hex)
{
    uint h = uint(hex);
    return float3((h >> 16) & 255u, (h >> 8) & 255u, h & 255u) / 255.0;
}

float3 hue_rotate(float3 c, float degrees)
{
    // Rotation about the grey axis.
    float a = radians(degrees);
    float cosA = cos(a), sinA = sin(a);
    float3 k = 0.57735026919;
    return c * cosA + cross(k, c) * sinA + k * dot(k, c) * (1.0 - cosA);
}

// BT.709 Cb/Cr of a non-linear colour.
float2 chroma_of(float3 e)
{
    float y = dot(e, float3(0.2126, 0.7152, 0.0722));
    return float2((e.b - y) / 1.8556, (e.r - y) / 1.5748);
}

// How far a pixel's Cb/Cr is from the key colour's.
float key_distance(float2 uv, float2 keyChroma)
{
    float3 e = linear_to_srgb(fit_sdr(tex0.SampleLevel(linearClamp, uv, 0).rgb));
    return length(chroma_of(e) - keyChroma);
}

// The mean of the picture over one cell of a plugin filter's region, 4 x 4 taps.
float4 cell_mean(float2 origin, float2 cell)
{
    float4 sum = 0.0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            sum += tex0.SampleLevel(linearClamp, origin + cell * (float2(x, y) + 0.5) / 4.0, 0);
    return sum / 16.0;
}

// A region of a plugin's video filter (kind 7), drawn inside its scissor:
// uvRect is the region (x, y, w, h in uv), params.x the cells across its longer
// side (0: unchanged), params.y 1 for blocks, 2 for a blur of the same cells.
float4 region_pixel(float2 uv)
{
    float4 result = tex0.SampleLevel(linearClamp, uv, 0);
    float cells = params.x;
    if (cells > 0.0) {
        float w0, h0;
        tex0.GetDimensions(w0, h0);
        float2 cell = max(max(uvRect.z * w0, uvRect.w * h0) / cells, 2.0) / float2(w0, h0);
        float2 at = (uv - uvRect.xy) / cell;
        if (params.y < 1.5) {
            result = cell_mean(uvRect.xy + floor(at) * cell, cell);
        } else {
            float2 g = at - 0.5;
            float2 base = floor(g);
            float2 f = smoothstep(0.0, 1.0, g - base);
            float2 origin = uvRect.xy + base * cell;
            float4 top = lerp(cell_mean(origin, cell), cell_mean(origin + float2(cell.x, 0), cell), f.x);
            float4 bottom = lerp(cell_mean(origin + float2(0, cell.y), cell), cell_mean(origin + cell, cell), f.x);
            result = lerp(top, bottom, f.y);
        }
    }
    return result;
}

float4 ps_filter(VSOut i) : SV_Target
{
    [branch] if (color.w > 6.5)
        return region_pixel(i.local);
    float4 c = tex0.Sample(linearClamp, i.local);
    float w0, h0;
    tex0.GetDimensions(w0, h0);
    float2 texel = 1.0 / float2(w0, h0);
    float kind = color.w;
    float4 p0 = uvRect, p1 = params;
    float3 p2 = color.xyz;

    [branch] if (kind < 1.5) {
        // Colour correction, on the non-linear values as the eye sees them:
        // gamma, contrast, brightness, saturation, hue, then multiply and opacity.
        float3 e = linear_to_srgb(fit_sdr(c.rgb));
        e = pow(max(e, 0.0), exp2(-p0.x));
        e = (e - 0.5) * (p0.y + 1.0) + 0.5 + p0.z;
        float y = dot(e, float3(0.2126, 0.7152, 0.0722));
        e = lerp(y.xxx, e, p0.w + 1.0);
        e = hue_rotate(e, p1.x);
        e *= rgb_from_hex(p1.z);
        return float4(srgb_to_linear(saturate(e)), c.a * p1.y);
    } else if (kind < 2.5) {
        // Chroma key: the distance from the key colour in Cb/Cr gives the
        // matte, whose black and white points are clipped (0-255), then
        // solidified; the key colour is taken out of the picture (spill), most
        // on the edge, where the matte is partly open.
        float3 e = linear_to_srgb(fit_sdr(c.rgb));
        float2 keyChroma = chroma_of(rgb_from_hex(p0.x));
        float y = dot(e, float3(0.2126, 0.7152, 0.0722));
        float2 pixelChroma = float2((e.b - y) / 1.8556, (e.r - y) / 1.5748);
        float distance = length(pixelChroma - keyChroma);
        float threshold = p0.y * 0.005; // 0-100 on the 0-0.5 span of the chroma plane
        float ramp = max(threshold, 0.02);
        // Smoothness, as OBS's chroma key: the distance is averaged with the
        // pixels around, and the matte opens more gradually.
        float smoothness = p2.z * 0.01;
        [branch] if (smoothness > 0.0) {
            float2 near0 = texel * float2(1.0, 0.5), near1 = texel * float2(0.5, -1.0);
            float around = key_distance(i.local + near0, keyChroma) + key_distance(i.local - near0, keyChroma) +
                           key_distance(i.local + near1, keyChroma) + key_distance(i.local - near1, keyChroma);
            float average = (around * 2.0 + distance) / 9.0;
            distance = lerp(distance, average, saturate(smoothness * 10.0));
            ramp += smoothness * 0.3;
        }
        float matte = saturate((distance - threshold) / ramp);
        matte = lerp(matte, pow(matte, 1.5), saturate(smoothness * 10.0));
        float level = matte * 255.0;
        // Black clip: up to its low end is transparent, from its high end untouched.
        matte = smoothstep(p0.z, max(p0.w, p0.z + 0.5), level) * matte;
        // White clip: from its low end the matte opens up to full at its high end.
        level = matte * 255.0;
        matte = lerp(matte, 1.0, smoothstep(p1.x, max(p1.y, p1.x + 0.5), level));
        // Solidify: what is partly open leans to opaque.
        matte = saturate(matte / max(1.0 - p1.w, 1e-3));
        // Spill: the part of the colour that points to the key colour goes, with more
        // of it on the edge.
        float2 keyDir = keyChroma / max(length(keyChroma), 1e-4);
        float edge = 4.0 * matte * (1.0 - matte);
        float amount = saturate(p1.z + edge * p2.x * 0.5);
        float2 cleaned = pixelChroma - amount * max(dot(pixelChroma, keyDir), 0.0) * keyDir;
        float3 d = float3(0.0, 0.0, 0.0);
        d.b = y + cleaned.x * 1.8556;
        d.r = y + cleaned.y * 1.5748;
        d.g = (y - 0.2126 * d.r - 0.0722 * d.b) / 0.7152;
        float alpha = c.a * matte;
        // Display: 0 the result, 1 the matte (opaque white), 2 the matte reversed.
        [branch] if (p2.y > 0.5) {
            float shown = p2.y > 1.5 ? 1.0 - matte : matte;
            return float4(srgb_to_linear(shown.xxx), c.a);
        }
        return float4(srgb_to_linear(saturate(d)), alpha);
    } else if (kind < 3.5) {
        // Colour key: distance from the key colour in RGB.
        float3 e = linear_to_srgb(fit_sdr(c.rgb));
        float distance = length(e - rgb_from_hex(p0.x));
        float mask = saturate((distance - p0.y) / max(p0.z, 1e-4));
        return float4(c.rgb, c.a * mask);
    } else {
        // LUT (.cube) in tex1: size N, laid out N*N wide (red, then blue
        // slices) by N high (green), on the non-linear values.
        float n = max(p0.y, 2.0);
        float3 e = saturate(linear_to_srgb(fit_sdr(c.rgb)));
        float3 at = e * (n - 1.0);
        float slice = floor(at.b);
        float t = at.b - slice;
        float2 uv0 = float2((at.r + 0.5 + slice * n) / (n * n), (at.g + 0.5) / n);
        float2 uv1 = uv0 + float2(min(1.0, n - 1.0 - slice) / n, 0.0);
        float3 looked = lerp(tex1.Sample(linearClamp, uv0).rgb, tex1.Sample(linearClamp, uv1).rgb, t);
        return float4(srgb_to_linear(saturate(lerp(e, looked, p0.x))), c.a);
    }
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

// Downscale of an opaque canvas picture to params.xy (the target's size):
// the mean of the source area under each target pixel, from n x n bilinear
// taps spread over it, each the mean of 2x2 texels (exact for 2x and 4x).
float4 ps_downscale(VSOut i) : SV_Target
{
    float w0, h0;
    tex0.GetDimensions(w0, h0);
    float2 ratio = max(float2(w0, h0) / max(params.xy, 1.0), 1.0);
    int2 n = int2(min(ceil(ratio * 0.5), 8.0));
    float2 footprint = ratio / float2(w0, h0);
    float3 sum = 0.0;
    for (int y = 0; y < n.y; ++y)
        for (int x = 0; x < n.x; ++x) {
            float2 offset = ((float2(x, y) + 0.5) / float2(n) - 0.5) * footprint;
            sum += tex0.SampleLevel(linearClamp, i.local + offset, 0).rgb;
        }
    return float4(sum / float(n.x * n.y), 1.0);
}

// Transition: from tex0 to tex1 by params.z, in the kind params.w
// (TransitionKind), as OBS Studio's obs-transitions draw them: 1 Fade, 2
// Fade to Color (the colour params.x, 0xRRGGBB, all of it at params.y), 3
// Swipe, 4 Slide, 5 Luma Wipe, 6 a stinger's track matte (tex2; color.z
// inverts it). color.x: the direction (0 left, 1 right, 2 up,
// 3 down), or the wipe's older pattern (-1: its image, tex2); color.y: the
// wipe's softness, or 1 to fade in sRGB values (OBS on an SDR canvas);
// color.z: swipe in / invert / (Fade to Color) evenly to the colour;
// color.w: the picture's aspect ratio. params.z is already eased by kind
// (scene.h transition_picture); Fade to Color eases here.

// The older wipe patterns: when (0..1) the new scene reaches a point. The
// same are in wipe-patterns.h (the transition editor's preview): keep the
// two the same.
float wipe_hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }

float wipe_luma(float2 uv, int pattern, float aspect)
{
    float2 d = uv - 0.5;
    float u = uv.x, v = uv.y;
    float at = u;
    [branch] switch (pattern) {
    case 1: at = 1.0 - u; break;
    case 2: at = v; break;
    case 3: at = 1.0 - v; break;
    case 4: at = (u + v) * 0.5; break;
    case 6: at = max(abs(d.x), abs(d.y)) * 2.0; break;
    case 8: at = abs(d.x) * 2.0; break;
    case 9: at = frac(v * 10.0); break;
    case 10: {
        float across = round(8.0 * aspect);
        float2 cell = floor(uv * float2(across, 8.0));
        at = frac((cell.x + cell.y) * 0.5) + frac(u * across) * 0.5;
        break;
    }
    case 11: at = wipe_hash(floor(uv * float2(180.0 * aspect, 180.0))); break;
    default: break;
    }
    return saturate(at);
}

float3 wipe_sample(Texture2D tex, float2 uv)
{
    return tex.SampleLevel(linearClamp, uv, 0).rgb;
}

// OBS's smoothstep (transition-fade-to-color.c).
float obs_smoothstep(float lo, float hi, float x)
{
    float t = hi != lo ? saturate((x - lo) / (hi - lo)) : (x >= hi ? 1.0 : 0.0);
    return t * t * (3.0 - 2.0 * t);
}

// From a to b by t, in sRGB values when `encoded` (OBS's "nonlinear fade").
float3 fade_mix(float3 a, float3 b, float t, bool encoded)
{
    return encoded ? srgb_to_linear(lerp(linear_to_srgb(a), linear_to_srgb(b), t)) : lerp(a, b, t);
}

float4 ps_crossfade(VSOut i) : SV_Target
{
    float2 uv = i.local;
    float amount = params.z;
    int kind = int(params.w + 0.5);
    int direction = int(color.x + 0.5);
    float2 step = direction == 0 ? float2(1, 0) : direction == 1 ? float2(-1, 0)
                : direction == 2 ? float2(0, 1) : float2(0, -1);
    if (kind == 3) {
        if (color.z > 0.5) {
            // Swipe in: the new scene comes over the old one, which stays.
            float2 p = uv - step * (1.0 - amount);
            bool inside = all(p >= 0.0) && all(p <= 1.0);
            return float4(inside ? wipe_sample(tex1, p) : wipe_sample(tex0, uv), 1.0);
        }
        // The old scene leaves, uncovering the new one.
        float2 p = uv + step * amount;
        bool inside = all(p >= 0.0) && all(p <= 1.0);
        return float4(inside ? wipe_sample(tex0, p) : wipe_sample(tex1, uv), 1.0);
    }
    if (kind == 4) {
        float2 p = uv + step * amount;
        bool old = all(p >= 0.0) && all(p <= 1.0);
        return float4(old ? wipe_sample(tex0, p) : wipe_sample(tex1, p - step), 1.0);
    }
    float3 a = wipe_sample(tex0, uv);
    float3 b = wipe_sample(tex1, uv);
    bool encoded = color.y > 0.5;
    if (kind == 2) {
        uint packed = uint(params.x + 0.5);
        float3 through = srgb_to_linear(float3((packed >> 16) & 255u, (packed >> 8) & 255u, packed & 255u) / 255.0);
        if (color.z > 0.5)
            return float4(fade_mix(a, through, amount, encoded), 1.0);
        float sp = params.y;
        bool first = amount < sp;
        float swp = first ? obs_smoothstep(0.0, sp, amount) : 1.0 - obs_smoothstep(sp, 1.0, amount);
        return float4(fade_mix(first ? a : b, through, swp, encoded), 1.0);
    }
    if (kind == 6) {
        // A stinger's track matte (OBS's stinger_matte_transition.effect):
        // the matte's Rec. 709 brightness, of its sRGB values on an SDR
        // canvas, takes the old scene to the new.
        float3 m = tex2.SampleLevel(linearClamp, uv, 0).rgb;
        if (encoded)
            m = linear_to_srgb(m);
        float luma = dot(m, float3(0.2126, 0.7152, 0.0722));
        if (color.z > 0.5)
            luma = 1.0 - luma;
        return float4(fade_mix(a, b, luma, encoded), 1.0);
    }
    if (kind == 5) {
        // OBS's luma_wipe_transition.effect.
        float luma = color.x < -0.5 ? tex2.SampleLevel(linearClamp, uv, 0).r : wipe_luma(uv, direction, color.w);
        if (color.z > 0.5)
            luma = 1.0 - luma;
        float softness = color.y;
        float time = lerp(0.0, 1.0 + softness, amount);
        if (luma <= time - softness)
            return float4(b, 1.0);
        if (luma >= time)
            return float4(a, 1.0);
        return float4(lerp(a, b, (time - luma) / softness), 1.0);
    }
    return float4(fade_mix(a, b, amount, encoded), 1.0);
}

// Monitors: the linear canvas as 8-bit sRGB for the interface (HDR above
// white is fitted, not tone mapped, for now).
float4 ps_monitor(VSOut i) : SV_Target
{
    float3 c = tex0.Sample(linearClamp, i.local).rgb;
    return float4(linear_to_srgb(fit_sdr(c)), 1.0);
}

// Source previews: as ps_monitor, keeping the source's own transparency (the
// canvas is premultiplied; the interface takes straight alpha).
float4 ps_monitor_alpha(VSOut i) : SV_Target
{
    float4 p = tex0.Sample(linearClamp, i.local);
    float3 c = p.a > 0.0 ? p.rgb / p.a : 0.0;
    return float4(linear_to_srgb(fit_sdr(c)), saturate(p.a));
}

// Mask scene feeds: as ps_monitor_alpha, the colour premultiplied again after
// the sRGB encoding, which is what the graphics renderer blends with.
float4 ps_scene_feed(VSOut i) : SV_Target
{
    float4 p = ps_monitor_alpha(i);
    return float4(p.rgb * p.a, p.a);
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

// ---- FSR 1 upscaling ----
// AMD FidelityFX Super Resolution 1 (MIT): EASU, an edge-adaptive
// Lanczos-like upscale, then RCAS, a contrast-adaptive sharpen. Written
// here after AMD's published algorithm, for linear canvas pictures with
// straight alpha: both passes work on premultiplied colour in a perceptual
// space (square root of linear), and RCAS returns linear, straight alpha.

// Input texel at integer position p, clamped to the crop rectangle,
// premultiplied and perceptual; alpha separate.
float4 fsr_load(int2 p, int4 rect)
{
    float4 c = tex0.Load(int3(clamp(p, rect.xy, rect.zw), 0));
    return float4(sqrt(max(c.rgb * c.a, 0.0)), c.a);
}

float fsr_luma(float3 c) { return c.r * 0.5 + c.g + c.b * 0.5; }

// Direction and edge length from one of the four centre texels and its
// cross of neighbours (a up, b left, c centre, d right, e down).
void fsr_set(inout float2 dir, inout float len, float w, float a, float b, float c, float d, float e)
{
    float lenX = max(abs(d - c), abs(c - b));
    float dirX = d - b;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) / max(lenX, 1e-5));
    len += lenX * lenX * w;

    float lenY = max(abs(e - c), abs(c - a));
    float dirY = e - a;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) / max(lenY, 1e-5));
    len += lenY * lenY * w;
}

// One tap of the kernel: offset from the sample point, rotated to the edge
// and stretched along it; a Lanczos-2 approximation whose negative lobe
// strength follows the edge.
void fsr_tap(inout float3 acc, inout float accW, float2 off, float2 dir, float2 len2, float lob, float clp, float3 c)
{
    float2 v = float2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len2;
    float d2 = min(dot(v, v), clp);
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    float w = wB * wA;
    acc += c * w;
    accW += w;
}

// EASU: uvRect = crop (x, y, width, height) in input pixels; params.xy =
// output size. Output: perceptual premultiplied colour, alpha.
float4 ps_fsr_easu(VSOut i) : SV_Target
{
    int4 rect = int4(int2(uvRect.xy), int2(uvRect.xy + uvRect.zw) - 1);
    float2 pp = uvRect.xy + i.position.xy * (uvRect.zw / params.xy) - 0.5;
    float2 fp = floor(pp);
    pp -= fp;
    int2 o = int2(fp);

    //    b c
    //  e f g h
    //  i j k l
    //    n o
    float4 b = fsr_load(o + int2(0, -1), rect), c = fsr_load(o + int2(1, -1), rect);
    float4 e = fsr_load(o + int2(-1, 0), rect), f = fsr_load(o + int2(0, 0), rect);
    float4 g = fsr_load(o + int2(1, 0), rect), h = fsr_load(o + int2(2, 0), rect);
    float4 ii = fsr_load(o + int2(-1, 1), rect), j = fsr_load(o + int2(0, 1), rect);
    float4 k = fsr_load(o + int2(1, 1), rect), l = fsr_load(o + int2(2, 1), rect);
    float4 n = fsr_load(o + int2(0, 2), rect), oo = fsr_load(o + int2(1, 2), rect);

    float bL = fsr_luma(b.rgb), cL = fsr_luma(c.rgb), eL = fsr_luma(e.rgb), fL = fsr_luma(f.rgb);
    float gL = fsr_luma(g.rgb), hL = fsr_luma(h.rgb), iL = fsr_luma(ii.rgb), jL = fsr_luma(j.rgb);
    float kL = fsr_luma(k.rgb), lL = fsr_luma(l.rgb), nL = fsr_luma(n.rgb), oL = fsr_luma(oo.rgb);

    float2 dir = 0.0;
    float len = 0.0;
    fsr_set(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    fsr_set(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    fsr_set(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    fsr_set(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);

    float dir2 = dot(dir, dir);
    bool flat = dir2 < 1.0 / 32768.0;
    dir = flat ? float2(1.0, 0.0) : dir * rsqrt(dir2);
    len = len * 0.5;
    len *= len;
    float stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    float3 acc = 0.0;
    float accW = 0.0;
    fsr_tap(acc, accW, float2(0.0, -1.0) - pp, dir, len2, lob, clp, b.rgb);
    fsr_tap(acc, accW, float2(1.0, -1.0) - pp, dir, len2, lob, clp, c.rgb);
    fsr_tap(acc, accW, float2(-1.0, 1.0) - pp, dir, len2, lob, clp, ii.rgb);
    fsr_tap(acc, accW, float2(0.0, 1.0) - pp, dir, len2, lob, clp, j.rgb);
    fsr_tap(acc, accW, float2(0.0, 0.0) - pp, dir, len2, lob, clp, f.rgb);
    fsr_tap(acc, accW, float2(-1.0, 0.0) - pp, dir, len2, lob, clp, e.rgb);
    fsr_tap(acc, accW, float2(1.0, 1.0) - pp, dir, len2, lob, clp, k.rgb);
    fsr_tap(acc, accW, float2(2.0, 1.0) - pp, dir, len2, lob, clp, l.rgb);
    fsr_tap(acc, accW, float2(2.0, 0.0) - pp, dir, len2, lob, clp, h.rgb);
    fsr_tap(acc, accW, float2(1.0, 0.0) - pp, dir, len2, lob, clp, g.rgb);
    fsr_tap(acc, accW, float2(1.0, 2.0) - pp, dir, len2, lob, clp, oo.rgb);
    fsr_tap(acc, accW, float2(0.0, 2.0) - pp, dir, len2, lob, clp, n.rgb);

    // Deringing: within the four nearest texels.
    float3 lo = min(min(f.rgb, g.rgb), min(j.rgb, k.rgb));
    float3 hi = max(max(f.rgb, g.rgb), max(j.rgb, k.rgb));
    float3 rgb = clamp(acc / accW, lo, hi);
    float a = lerp(lerp(f.a, g.a, pp.x), lerp(j.a, k.a, pp.x), pp.y);
    return float4(rgb, a);
}

// RCAS: uvRect.x = sharpness (1 the most, 0.25 the least). Input: EASU's
// output at the same size. Output: linear, straight alpha.
float4 ps_fsr_rcas(VSOut i) : SV_Target
{
    int2 p = int2(i.position.xy);
    float w0, h0;
    tex0.GetDimensions(w0, h0);
    int2 last = int2(w0, h0) - 1;
    //   b
    // d e f
    //   h
    float4 e = tex0.Load(int3(p, 0));
    float3 b = tex0.Load(int3(clamp(p + int2(0, -1), 0, last), 0)).rgb;
    float3 d = tex0.Load(int3(clamp(p + int2(-1, 0), 0, last), 0)).rgb;
    float3 f = tex0.Load(int3(clamp(p + int2(1, 0), 0, last), 0)).rgb;
    float3 h = tex0.Load(int3(clamp(p + int2(0, 1), 0, last), 0)).rgb;

    float3 mn4 = min(min(b, d), min(f, h));
    float3 mx4 = max(max(b, d), max(f, h));
    // The most negative lobe that keeps the result inside the neighbours'
    // range (the peak is 1 in SDR; brighter HDR neighbours lift it).
    float3 peak = max(1.0, max(mx4, e.rgb));
    float3 hitMin = min(mn4, e.rgb) / (4.0 * max(mx4, 1e-5));
    float3 hitMax = (peak - max(mx4, e.rgb)) / min(4.0 * mn4 - 4.0 * peak, -1e-5);
    float3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-(0.25 - 1.0 / 16.0), min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * uvRect.x;
    float3 rgb = (lobe * (b + d + f + h) + e.rgb) / (4.0 * lobe + 1.0);

    rgb = max(rgb, 0.0);
    rgb *= rgb; // back to linear, premultiplied
    return float4(e.a > 0.0 ? rgb / e.a : 0.0.xxx, e.a);
}
