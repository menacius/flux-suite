// Flux Broadcaster's built-in video effects (video-effects.cpp). Compiled at
// build time by fxc into headers, one per entry point; see CMakeLists.txt.
//
// Pictures are linear light in canvas units. They come in and go out with
// straight alpha; anything that averages neighbouring pixels works on
// premultiplied colour, so transparent pixels add no colour to the result.

cbuffer Effect : register(b0)
{
    float4 f[12]; // each effect's own values, as its comment says
};

Texture2D tex0 : register(t0);
Texture2D tex1 : register(t1);
SamplerState linearClamp : register(s0);

struct VSOut
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0; // 0..1 across the target
};

// One triangle over the whole target.
VSOut vs_full(uint id : SV_VertexID)
{
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float2 size_of(Texture2D tex)
{
    float w, h;
    tex.GetDimensions(w, h);
    return float2(w, h);
}

float4 sample0(float2 uv) { return tex0.SampleLevel(linearClamp, uv, 0); }

float4 straight(float4 p) { return float4(p.a > 1e-5 ? p.rgb / p.a : 0.0.xxx, saturate(p.a)); }

// ---- Blur ----

float4 ps_premultiply(VSOut i) : SV_Target
{
    float4 c = tex0.Load(int3(i.position.xy, 0));
    return float4(c.rgb * c.a, c.a);
}

// Half size: four bilinear taps over the 4x4 texels around each target pixel.
float4 ps_down(VSOut i) : SV_Target
{
    float2 t = 1.0 / size_of(tex0);
    return 0.25 * (sample0(i.uv + float2(-t.x, -t.y)) + sample0(i.uv + float2(t.x, -t.y)) +
                   sample0(i.uv + float2(-t.x, t.y)) + sample0(i.uv + float2(t.x, t.y)));
}

// One direction of a Gaussian or box blur, every texel within the radius
// weighed: two neighbours share one bilinear tap. f[0]: xy the direction (1,0
// or 0,1), z the radius in texels, w 1 for a box.
float blur_weight(float x, float radius, bool box)
{
    float sigma = max(radius / 3.0, 0.3);
    float gauss = x > ceil(radius) ? 0.0 : exp(-0.5 * x * x / (sigma * sigma));
    return box ? saturate(radius - x + 1.0) : gauss;
}

float4 ps_blur(VSOut i) : SV_Target
{
    float2 step = f[0].xy / size_of(tex0);
    float radius = f[0].z;
    bool box = f[0].w > 0.5;
    float4 sum = sample0(i.uv);
    float total = 1.0;
    int last = int(ceil(radius));
    [loop] for (int k = 1; k <= last; k += 2) {
        float a = blur_weight(k, radius, box);
        float b = blur_weight(k + 1, radius, box);
        float w = a + b;
        if (w <= 0.0)
            break;
        float off = k + b / w;
        sum += (sample0(i.uv + step * off) + sample0(i.uv - step * off)) * w;
        total += 2.0 * w;
    }
    return sum / total;
}

// Dual Kawase (Bjorge, "Bandwidth-efficient rendering"): down, then up.
// f[0].x the offset.
float4 ps_kawase_down(VSOut i) : SV_Target
{
    float2 o = f[0].x * 0.5 / (size_of(tex0) * 0.5);
    float4 sum = sample0(i.uv) * 4.0;
    sum += sample0(i.uv - o);
    sum += sample0(i.uv + o);
    sum += sample0(i.uv + float2(o.x, -o.y));
    sum += sample0(i.uv - float2(o.x, -o.y));
    return sum / 8.0;
}

float4 ps_kawase_up(VSOut i) : SV_Target
{
    float2 o = f[0].x * 0.5 / size_of(tex0);
    float4 sum = sample0(i.uv + float2(-o.x * 2.0, 0.0));
    sum += sample0(i.uv + float2(-o.x, o.y)) * 2.0;
    sum += sample0(i.uv + float2(0.0, o.y * 2.0));
    sum += sample0(i.uv + float2(o.x, o.y)) * 2.0;
    sum += sample0(i.uv + float2(o.x * 2.0, 0.0));
    sum += sample0(i.uv + float2(o.x, -o.y)) * 2.0;
    sum += sample0(i.uv + float2(0.0, -o.y * 2.0));
    sum += sample0(i.uv + float2(-o.x, -o.y)) * 2.0;
    return sum / 12.0;
}

// Directional, zoom and rotation blur: taps along a path through the pixel.
// f[0]: x the kind (0 directional, 1 zoom, 2 rotation), y the path's half
// length (directional: pixels; zoom: scale; rotation: radians), z the taps, w 1
// for Gaussian weights. f[1]: xy the centre (uv), zw the direction.
float4 ps_motion(VSOut i) : SV_Target
{
    float2 size = size_of(tex0);
    int kind = int(f[0].x + 0.5);
    int taps = max(int(f[0].z + 0.5), 2);
    float4 sum = 0.0;
    float total = 0.0;
    float2 rel = (i.uv - f[1].xy) * size;
    [loop] for (int k = 0; k < taps; ++k) {
        float s = 2.0 * k / (taps - 1) - 1.0; // -1..1
        float t = s * f[0].y;
        float2 uv;
        if (kind == 0) {
            uv = i.uv + f[1].zw * t / size;
        } else if (kind == 1) {
            uv = f[1].xy + (i.uv - f[1].xy) * (1.0 + t);
        } else {
            float c = cos(t), n = sin(t);
            uv = f[1].xy + float2(rel.x * c - rel.y * n, rel.x * n + rel.y * c) / size;
        }
        float w = f[0].w > 0.5 ? exp(-2.0 * s * s) : 1.0;
        sum += sample0(uv) * w;
        total += w;
    }
    return sum / total;
}

// Cubic B-spline upsampling in four bilinear taps: a small blurred picture
// back to full size without the bilinear creases.
float4 sample1_bicubic(float2 uv)
{
    float2 size = size_of(tex1);
    float2 p = uv * size - 0.5;
    float2 base = floor(p);
    float2 t = p - base;
    float2 t2 = t * t, t3 = t2 * t;
    float2 w0 = (1.0 - 3.0 * t + 3.0 * t2 - t3) / 6.0;
    float2 w1 = (4.0 - 6.0 * t2 + 3.0 * t3) / 6.0;
    float2 w2 = (1.0 + 3.0 * t + 3.0 * t2 - 3.0 * t3) / 6.0;
    float2 w3 = t3 / 6.0;
    float2 g0 = w0 + w1, g1 = w2 + w3;
    float2 h0 = (base - 0.5 + w1 / g0) / size;
    float2 h1 = (base + 1.5 + w3 / g1) / size;
    return tex1.SampleLevel(linearClamp, float2(h0.x, h0.y), 0) * g0.x * g0.y +
           tex1.SampleLevel(linearClamp, float2(h1.x, h0.y), 0) * g1.x * g0.y +
           tex1.SampleLevel(linearClamp, float2(h0.x, h1.y), 0) * g0.x * g1.y +
           tex1.SampleLevel(linearClamp, float2(h1.x, h1.y), 0) * g1.x * g1.y;
}

// Signed distance (pixels, negative inside) to a rounded rectangle.
float rounded_box(float2 p, float2 half_size, float radius)
{
    float r = min(radius, min(half_size.x, half_size.y));
    float2 q = abs(p) - half_size + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float ellipse(float2 p, float2 half_size)
{
    float2 r = max(half_size, 0.5);
    float k0 = length(p / r);
    float k1 = length(p / (r * r));
    return k1 > 1e-6 ? k0 * (k0 - 1.0) / k1 : -min(r.x, r.y);
}

// How much of a pixel a shape covers, from its distance and the feather.
float coverage(float d, float feather)
{
    float half_width = max(feather, 1.0) * 0.5;
    return saturate((half_width - d) / (2.0 * half_width));
}

// The blurred picture (tex1, premultiplied) over the original (tex0).
// f[0]: x mix, y mask (0 none, 1 rectangle, 2 ellipse), z feather (px), w 1
// inverts. f[1]: the mask's left, top, width, height (px). f[2]: x 1 when tex1
// is smaller than the picture.
float4 ps_blur_composite(VSOut i) : SV_Target
{
    float4 c = tex0.Load(int3(i.position.xy, 0));
    float4 original = float4(c.rgb * c.a, c.a);
    float4 blurred = f[2].x > 0.5 ? sample1_bicubic(i.uv) : tex1.SampleLevel(linearClamp, i.uv, 0);
    float amount = f[0].x;
    int mask = int(f[0].y + 0.5);
    if (mask != 0) {
        float2 half_size = f[1].zw * 0.5;
        float2 p = i.position.xy - (f[1].xy + half_size);
        float d = mask == 1 ? rounded_box(p, half_size, 0.0) : ellipse(p, half_size);
        float inside = coverage(d, f[0].z);
        amount *= f[0].w > 0.5 ? 1.0 - inside : inside;
    }
    return straight(lerp(original, blurred, amount));
}

// ---- Shape mask ----
// f[0]: x shape (0 rectangle, 1 ellipse, 2 circle), y corner radius (px), z
// feather (px), w 1 inverts. f[1]: the shape's left, top, width, height (px).
float4 ps_shape_mask(VSOut i) : SV_Target
{
    float4 c = tex0.Load(int3(i.position.xy, 0));
    float2 half_size = f[1].zw * 0.5;
    float2 p = i.position.xy - (f[1].xy + half_size);
    int shape = int(f[0].x + 0.5);
    float d = shape == 0 ? rounded_box(p, half_size, f[0].y)
              : shape == 1 ? ellipse(p, half_size)
                           : length(p) - min(half_size.x, half_size.y);
    float inside = coverage(d, f[0].z);
    c.a *= f[0].w > 0.5 ? 1.0 - inside : inside;
    return c;
}

// ---- Shadow, glow and outline ----

// The picture made smaller about its centre, leaving room around it for what
// is drawn outside it. f[0].x the scale (0..1).
float4 ps_inset(VSOut i) : SV_Target
{
    float2 size = size_of(tex0);
    float scale = max(f[0].x, 0.05);
    float4 sum = 0.0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            float2 pixel = i.position.xy + (float2(x, y) + 0.5) / 4.0 - 0.5;
            float2 uv = (pixel / size - 0.5) / scale + 0.5;
            if (all(uv >= 0.0) && all(uv <= 1.0)) {
                float4 c = sample0(uv);
                sum += float4(c.rgb * c.a, c.a);
            }
        }
    return straight(sum / 16.0);
}

// A part of the picture from f[0].xy on, the size of the target; transparent
// where it is not (a negative start adds a margin around it).
float4 ps_window(VSOut i) : SV_Target
{
    int2 size = int2(size_of(tex0));
    int2 p = int2(i.position.xy) + int2(f[0].xy);
    if (any(p < 0) || any(p >= size))
        return 0.0;
    return tex0.Load(int3(p, 0));
}

// The distance field by jump flooding (Rong and Tan). Each pixel keeps the
// offset to the nearest pixel inside the shape (xy) and outside it (zw).
static const float kNone = 4096.0;

float4 ps_sdf_seed(VSOut i) : SV_Target
{
    bool inside = tex0.Load(int3(i.position.xy, 0)).a >= 0.5;
    return inside ? float4(0.0, 0.0, kNone, kNone) : float4(kNone, kNone, 0.0, 0.0);
}

// f[0].x the step (px).
float4 ps_sdf_flood(VSOut i) : SV_Target
{
    int2 size = int2(size_of(tex0));
    int2 p = int2(i.position.xy);
    int step = int(f[0].x + 0.5);
    float4 best = float4(kNone, kNone, kNone, kNone);
    float2 best_d = 1e12;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            int2 delta = int2(x, y) * step;
            int2 q = p + delta;
            if (any(q < 0) || any(q >= size))
                continue;
            float4 s = tex0.Load(int3(q, 0));
            if (s.x < kNone - 0.5) {
                float2 o = s.xy + delta;
                if (dot(o, o) < best_d.x) {
                    best_d.x = dot(o, o);
                    best.xy = o;
                }
            }
            if (s.z < kNone - 0.5) {
                float2 o = s.zw + delta;
                if (dot(o, o) < best_d.y) {
                    best_d.y = dot(o, o);
                    best.zw = o;
                }
            }
        }
    return best;
}

// Signed distance to the edge (negative inside), sub-pixel from the alpha. The
// frame's own border is an edge too. tex0 the flood, tex1 the picture.
float4 ps_sdf_distance(VSOut i) : SV_Target
{
    int2 size = int2(size_of(tex0));
    int2 p = int2(i.position.xy);
    float4 s = tex0.Load(int3(p, 0));
    float a = tex1.Load(int3(p, 0)).a;
    bool inside = a >= 0.5;
    float2 o = inside ? s.zw : s.xy;
    float d = kNone;
    if (o.x < kNone - 0.5) {
        float seed = tex1.Load(int3(clamp(p + int2(round(o)), 0, size - 1), 0)).a;
        d = inside ? length(o) - 0.5 + seed : length(o) - (seed - 0.5);
    }
    if (inside) {
        float2 border = min(float2(p) + 0.5, float2(size - p) - 0.5);
        d = min(d, min(border.x, border.y));
    }
    if (a > 0.004 && a < 0.996 && d <= 1.5)
        return float4(0.5 - a, 0, 0, 1);
    return float4(inside ? -d : d, 0, 0, 1);
}

// The distance at a pixel position, also beyond the frame.
float distance_at(float2 pixel)
{
    float2 size = size_of(tex1);
    float2 held = clamp(pixel, 0.5, size - 0.5);
    float d = tex1.SampleLevel(linearClamp, held / size, 0).r;
    float beyond = length(pixel - held);
    return beyond > 0.0 ? max(d, 0.0) + beyond : d;
}

// tex0 the picture, tex1 its distance field.
// f[0]: shadow offset x, y, spread, softness (px). f[1]: shadow colour, opacity.
// f[2]: glow colour, opacity. f[3]: inner glow colour, opacity.
// f[4]: outline colour, opacity. f[5]: x glow size, y inner size, z outline
// width, w outline position (0 outside, 1 centre, 2 inside).
float4 ps_sdf_composite(VSOut i) : SV_Target
{
    float2 pixel = i.position.xy;
    float4 c = tex0.Load(int3(pixel, 0));
    float d = distance_at(pixel);
    float4 content = float4(c.rgb * c.a, c.a);

    // Behind the picture: shadow, then glow, then an outside outline.
    float4 behind = 0.0;
    if (f[1].a > 0.0) {
        float soft = max(f[0].w, 0.5);
        float ds = distance_at(pixel - f[0].xy) - f[0].z;
        float cover = smoothstep(soft, -soft, ds) * f[1].a;
        behind = float4(f[1].rgb * cover, cover);
    }
    if (f[2].a > 0.0 && f[5].x > 0.0) {
        float g = saturate(1.0 - max(d, 0.0) / f[5].x);
        float cover = g * g * f[2].a;
        behind = float4(f[2].rgb * cover, cover) + behind * (1.0 - cover);
    }
    float width = f[5].z;
    int where = int(f[5].w + 0.5);
    float line_cover = 0.0;
    if (f[4].a > 0.0 && width > 0.0) {
        if (where == 0)
            line_cover = saturate(width - d + 0.5);
        else if (where == 1)
            line_cover = saturate(width * 0.5 - abs(d) + 0.5);
        else
            line_cover = saturate(0.5 - d) * saturate(d + width + 0.5);
        line_cover *= f[4].a;
    }
    if (where == 0)
        behind = float4(f[4].rgb * line_cover, line_cover) + behind * (1.0 - line_cover);

    // The inner glow only tints the picture where it is.
    if (f[3].a > 0.0 && f[5].y > 0.0) {
        float g = saturate(1.0 - max(-d, 0.0) / f[5].y);
        content.rgb = lerp(content.rgb, f[3].rgb * content.a, g * g * f[3].a);
    }
    float4 result = content + behind * (1.0 - content.a);
    if (where != 0)
        result = float4(f[4].rgb * line_cover, line_cover) + result * (1.0 - line_cover);
    return straight(result);
}

// ---- Colour grade ----

// sRGB without clipping, so HDR values above white survive the grade.
float3 encode_extended(float3 c)
{
    c = max(c, 0.0);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}

float3 decode_extended(float3 c)
{
    c = max(c, 0.0);
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

// f[0]: x exposure gain, y temperature, z tint, w contrast. f[1]: x shadows,
// y highlights, z saturation, w vibrance. f[2]: lift per channel. f[3]: gamma
// exponent per channel. f[4]: gain per channel. f[5].x amount.
float4 ps_color_grade(VSOut i) : SV_Target
{
    float4 c = tex0.Load(int3(i.position.xy, 0));
    static const float3 kLuma = float3(0.2126, 0.7152, 0.0722);

    // Exposure and white balance in linear light, keeping the luminance.
    float3 balance = float3(1.0 + 0.3 * f[0].y + 0.15 * f[0].z, 1.0 - 0.3 * f[0].z,
                            1.0 - 0.3 * f[0].y + 0.15 * f[0].z);
    balance /= dot(balance, kLuma);
    float3 e = encode_extended(c.rgb * balance * f[0].x);

    // Lift, gain, then gamma.
    e = e * f[4].rgb + f[2].rgb * saturate(1.0 - e);
    e = pow(max(e, 0.0), f[3].rgb);

    // Shadows and highlights by the pixel's own brightness.
    float y = dot(e, kLuma);
    float dark = 1.0 - smoothstep(0.0, 0.55, y);
    float light = smoothstep(0.45, 1.0, y);
    e += 0.25 * (f[1].x * dark * (1.0 - saturate(e)) + (f[1].x < 0.0 ? f[1].x * dark * e : 0.0));
    e += 0.25 * f[1].y * light;

    // Contrast as an S-curve about middle grey.
    float k = f[0].w;
    if (k > 0.0) {
        float3 s = saturate(e);
        s = s * s * (3.0 - 2.0 * s);
        e += (s - saturate(e)) * k;
    } else {
        e = lerp(e, 0.5.xxx, -k * 0.6);
    }

    y = dot(e, kLuma);
    float chroma = max(e.r, max(e.g, e.b)) - min(e.r, min(e.g, e.b));
    float sat = f[1].z * (1.0 + f[1].w * (1.0 - saturate(chroma)));
    e = max(y + (e - y) * sat, 0.0);

    return float4(lerp(c.rgb, decode_extended(e), f[5].x), c.a);
}

// ---- 3D transform ----
// f[0..2].xyz: the rows of the map from screen coordinates (x across by the
// aspect, y down, -1..1 high) to the picture's (u, v in -1..1) with its
// depth; f[3].x the picture's aspect, f[3].yz the margin around it (px), which
// is part of what is mapped and of where it may land.
float4 ps_transform(VSOut i) : SV_Target
{
    float2 size = size_of(tex0);
    float aspect = f[3].x;
    float4 sum = 0.0;
    // 4 x 4 samples a pixel: smooth edges, and no shimmer where it shrinks.
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            float2 pixel = i.position.xy + (float2(x, y) + 0.5) / 4.0 - 0.5;
            float2 inner = size - 2.0 * f[3].yz;
            float3 screen = float3(((pixel - f[3].yz) / inner * 2.0 - 1.0) * float2(aspect, 1.0), 1.0);
            float3 r = float3(dot(f[0].xyz, screen), dot(f[1].xyz, screen), dot(f[2].xyz, screen));
            if (r.z <= 1e-6)
                continue;
            float2 uv = ((r.xy / r.z * 0.5 + 0.5) * inner + f[3].yz) / size;
            if (all(uv >= 0.0) && all(uv <= 1.0)) {
                float4 c = sample0(uv);
                sum += float4(c.rgb * c.a, c.a);
            }
        }
    return straight(sum / 16.0);
}

// ---- Single-pass effects ----
// One entry for all of them: f[0].x says which (the order of VideoEffects'
// Style), f[0].y is the time in seconds, f[1] and f[2] the effect's values.

static const float3 kWeights = float3(0.2126, 0.7152, 0.0722);

float hash(float2 p)
{
    float3 q = frac(float3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

// The pixel at `uv` as seen (sRGB), taking the centre's colour where it is
// transparent, so that hidden pixels add no edges.
float3 seen(float2 uv, float3 centre)
{
    float4 c = sample0(uv);
    return lerp(centre, encode_extended(c.rgb), saturate(c.a));
}

float4 sharpen(float2 uv, float4 c, float2 t)
{
    float3 e = encode_extended(c.rgb);
    float2 r = t * f[1].z;
    float3 n = seen(uv + float2(0, -r.y), e), s = seen(uv + float2(0, r.y), e);
    float3 w = seen(uv + float2(-r.x, 0), e), east = seen(uv + float2(r.x, 0), e);
    float amount = f[1].y;
    if (f[1].x < 0.5) {
        // Unsharp mask; differences under the threshold (noise) stay.
        float2 d = r * 0.7071;
        float3 blurred = (2.0 * (n + s + w + east) + seen(uv + d, e) + seen(uv - d, e) +
                          seen(uv + float2(d.x, -d.y), e) + seen(uv - float2(d.x, -d.y), e)) / 12.0;
        float3 detail = e - blurred;
        float keep = smoothstep(f[1].w * 0.5, f[1].w + 1e-4, abs(dot(detail, kWeights)));
        e += detail * amount * 4.0 * keep;
    } else {
        // Contrast-adaptive sharpening (after AMD CAS): less where the
        // neighbourhood already spans black to white, so no halos.
        float3 lo = min(e, min(min(n, s), min(w, east)));
        float3 hi = max(e, max(max(n, s), max(w, east)));
        float3 room = sqrt(saturate(min(lo, 1.0 - hi) / max(hi, 1e-4)));
        float3 k = room * lerp(0.0, -0.2, saturate(amount));
        e = (e + (n + s + w + east) * k) / (1.0 + 4.0 * k);
    }
    return float4(decode_extended(e), c.a);
}

float4 emboss(float2 uv, float4 c, float2 t)
{
    float3 e = encode_extended(c.rgb);
    float2 d = f[1].xy * t;
    float relief = 0.0;
    // Two distances, for a rounder relief.
    relief += dot(seen(uv - d, e) - seen(uv + d, e), kWeights);
    relief += dot(seen(uv - d * 0.5, e) - seen(uv + d * 0.5, e), kWeights);
    relief *= 0.5 * f[1].z;
    float3 result = f[1].w > 0.5 ? e + relief : (0.5 + relief).xxx;
    return float4(lerp(c.rgb, decode_extended(saturate(result)), f[2].x), c.a);
}

float sobel(float2 uv, float2 r, float3 e)
{
    float tl = dot(seen(uv + float2(-r.x, -r.y), e), kWeights), tc = dot(seen(uv + float2(0, -r.y), e), kWeights);
    float tr = dot(seen(uv + float2(r.x, -r.y), e), kWeights), ml = dot(seen(uv + float2(-r.x, 0), e), kWeights);
    float mr = dot(seen(uv + float2(r.x, 0), e), kWeights), bl = dot(seen(uv + float2(-r.x, r.y), e), kWeights);
    float bc = dot(seen(uv + float2(0, r.y), e), kWeights), br = dot(seen(uv + float2(r.x, r.y), e), kWeights);
    float gx = (tr + 2.0 * mr + br) - (tl + 2.0 * ml + bl);
    float gy = (bl + 2.0 * bc + br) - (tl + 2.0 * tc + tr);
    return sqrt(gx * gx + gy * gy);
}

float4 edges(float2 uv, float4 c, float2 t)
{
    float g = sobel(uv, t * f[1].x, encode_extended(c.rgb));
    float line_amount = saturate((g - f[1].z) * f[1].y);
    int background = int(f[1].w + 0.5);
    float3 under = background == 0 ? 0.0.xxx : c.rgb;
    float4 result = float4(lerp(under, f[2].rgb, line_amount), c.a);
    if (background == 2)
        result = float4(f[2].rgb, line_amount * c.a);
    return result;
}

// The mean of a block, from 4 x 4 taps.
float4 block_mean(float2 centre, float2 extent)
{
    float4 sum = 0.0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            float4 s = sample0(centre + extent * ((float2(x, y) + 0.5) / 4.0 - 0.5));
            sum += float4(s.rgb * s.a, s.a);
        }
    return straight(sum / 16.0);
}

float4 pixelate(float2 pixel, float2 size)
{
    float cell = max(f[1].x, 1.0);
    float2 centre;
    if (f[1].y < 0.5) {
        centre = (floor((pixel - size * 0.5) / cell) + 0.5) * cell + size * 0.5;
    } else {
        // The nearer of two rectangular lattices: hexagons.
        float2 step = float2(cell, cell * 1.7320508);
        float2 a = (floor(pixel / step) + 0.5) * step;
        float2 b = (floor((pixel - step * 0.5) / step) + 1.0) * step;
        centre = distance(pixel, a) < distance(pixel, b) ? a : b;
    }
    return block_mean(centre / size, cell / size);
}

float4 posterize(float4 c)
{
    float levels = max(f[1].x, 2.0) - 1.0;
    float3 e = saturate(encode_extended(c.rgb));
    e = floor(e * levels + 0.5) / levels;
    return float4(lerp(c.rgb, decode_extended(e), f[1].y), c.a);
}

// Smoothing that keeps edges: neighbours weigh less the more they differ.
float3 bilateral(float2 uv, float2 t, float3 e, int radius, float spread, float range)
{
    float3 sum = e;
    float total = 1.0;
    [loop] for (int y = -radius; y <= radius; ++y)
        [loop] for (int x = -radius; x <= radius; ++x) {
            if (x == 0 && y == 0)
                continue;
            float3 s = seen(uv + float2(x, y) * t * spread, e);
            float3 d = s - e;
            float w = exp(-dot(d, d) / (2.0 * range * range) -
                          float(x * x + y * y) / max(float(radius * radius), 1.0));
            sum += s * w;
            total += w;
        }
    return sum / total;
}

float4 cartoon(float2 uv, float4 c, float2 t)
{
    float3 e = encode_extended(c.rgb);
    float3 flat_colour = bilateral(uv, t, e, 4, 1.5, 0.12);
    float levels = max(f[1].x, 2.0);
    float y = dot(flat_colour, kWeights);
    float stepped = (floor(y * levels) + 0.5) / levels;
    flat_colour = saturate(flat_colour * (stepped / max(y, 1e-3)));
    float ink = smoothstep(0.25, 0.6, sobel(uv, t * f[1].z, e)) * f[1].y;
    return float4(decode_extended(flat_colour * (1.0 - ink)), c.a);
}

// Kuwahara: the mean of whichever quarter around the pixel varies least.
float4 oil_paint(float2 uv, float4 c, float2 t)
{
    float3 e = encode_extended(c.rgb);
    int radius = clamp(int(f[1].x + 0.5), 1, 8);
    float spread = max(f[1].x / radius, 1.0);
    float3 best = e;
    float least = 1e9;
    for (int q = 0; q < 4; ++q) {
        float2 side = float2(q & 1 ? 1.0 : -1.0, q & 2 ? 1.0 : -1.0);
        float3 sum = 0.0, squares = 0.0;
        [loop] for (int y = 0; y <= radius; ++y)
            [loop] for (int x = 0; x <= radius; ++x) {
                float3 s = seen(uv + float2(x, y) * side * t * spread, e);
                sum += s;
                squares += s * s;
            }
        float n = float((radius + 1) * (radius + 1));
        float3 mean = sum / n;
        float variance = dot(abs(squares / n - mean * mean), 1.0.xxx);
        if (variance < least) {
            least = variance;
            best = mean;
        }
    }
    return float4(decode_extended(best), c.a);
}

float4 color_effect(float4 c)
{
    float3 e = saturate(encode_extended(c.rgb));
    float y = dot(e, kWeights);
    int type = int(f[1].x + 0.5);
    float3 result;
    if (type == 0)
        result = decode_extended(y.xxx);
    else if (type == 1)
        result = decode_extended(saturate(float3(dot(e, float3(0.393, 0.769, 0.189)),
                                                 dot(e, float3(0.349, 0.686, 0.168)),
                                                 dot(e, float3(0.272, 0.534, 0.131)))));
    else if (type == 2)
        result = decode_extended(1.0 - e);
    else
        result = lerp(f[2].rgb, f[3].rgb, y);
    return float4(lerp(c.rgb, result, f[1].y), c.a);
}

float4 vignette(float2 uv, float4 c, float2 size)
{
    // Roundness 0 follows the frame's shape, 1 is a circle.
    float2 p = (uv - 0.5) * 2.0;
    float2 round_p = p * float2(size.x / size.y, 1.0) / max(size.x / size.y, 1.0);
    float d = length(lerp(p, round_p * 1.25, f[1].w)) / 1.4142136;
    float soft = max(f[1].z, 0.01);
    float v = smoothstep(f[1].y - soft * 0.5, f[1].y + soft * 0.5, d) * f[1].x;
    return float4(lerp(c.rgb, f[2].rgb, v), c.a);
}

float4 chromatic(float2 uv, float4 c, float2 t)
{
    float2 offset;
    if (f[1].y < 0.5) {
        float2 from_centre = uv - 0.5;
        offset = from_centre * length(from_centre) * 2.0 * f[1].x * t;
    } else {
        offset = f[2].xy * f[1].x * t;
    }
    // A short spectrum, so that wide shifts stay smooth.
    float3 sum = 0.0, total = 0.0;
    float alpha = 0.0;
    for (int k = 0; k < 9; ++k) {
        float s = k / 4.0 - 1.0; // -1..1
        float3 w = saturate(float3(s + 0.5, 1.0 - abs(s) * 1.5, 0.5 - s));
        float4 tap = sample0(uv + offset * s);
        sum += tap.rgb * tap.a * w;
        total += w;
        alpha = max(alpha, tap.a);
    }
    float3 rgb = sum / total;
    return float4(alpha > 1e-5 ? rgb / alpha : 0.0.xxx, alpha);
}

float4 grain(float2 pixel, float4 c)
{
    float2 p = floor(pixel / max(f[1].y, 1.0));
    float frame = floor(f[0].y * 30.0);
    float3 n;
    n.x = hash(p + frame * 17.31) + hash(p.yx + frame * 5.77) - 1.0; // triangular
    n.y = hash(p + frame * 11.13 + 41.0) + hash(p.yx + frame * 3.19 + 7.0) - 1.0;
    n.z = hash(p + frame * 7.51 + 97.0) + hash(p.yx + frame * 13.9 + 23.0) - 1.0;
    float3 e = encode_extended(c.rgb);
    float y = saturate(dot(e, kWeights));
    float strength = f[1].x * (1.0 - 0.6 * abs(2.0 * y - 1.0)); // most in the mid tones
    e += (f[1].z > 0.5 ? n : n.xxx) * strength * 0.3;
    return float4(decode_extended(max(e, 0.0)), c.a);
}

float4 old_screen(float2 uv, float2 pixel)
{
    float2 p = uv * 2.0 - 1.0;
    p *= 1.0 + f[1].z * 0.12 * p.yx * p.yx; // the glass's curve
    float2 q = p * 0.5 + 0.5;
    float4 c = sample0(q);
    float period = max(f[1].y, 2.0);
    float scan = 0.5 + 0.5 * cos(6.2831853 * (q.y * size_of(tex0).y / period));
    float roll = smoothstep(0.85, 1.0, frac(q.y - f[0].y * 0.15)) * f[1].w;
    float3 rgb = c.rgb * (1.0 - f[1].x * 0.8 * scan) * (1.0 + roll * 0.5);
    float edge = saturate(min(min(q.x, 1.0 - q.x), min(q.y, 1.0 - q.y)) * 40.0);
    float4 result = float4(rgb * lerp(1.0, edge, saturate(f[1].z * 4.0)), c.a);
    if (any(q < 0.0) || any(q > 1.0))
        result = float4(0, 0, 0, 1); // beyond the glass
    return result;
}

float4 glitch(float2 uv, float2 pixel, float2 t)
{
    float tick = floor(f[0].y * max(f[1].z, 0.1) * 10.0);
    float band = floor(pixel.y / max(f[1].y, 1.0));
    float shift = 0.0;
    if (hash(float2(band, tick)) < f[1].x * 0.5)
        shift = (hash(float2(band + 7.0, tick)) - 0.5) * f[1].x * 0.3;
    float split = (hash(float2(tick, 3.0)) * 0.6 + 0.4) * f[1].x * 30.0 * t.x * step(hash(float2(tick, 9.0)), 0.6);
    float2 at = float2(frac(uv.x + shift), uv.y);
    float4 g = sample0(at);
    float4 r = sample0(at + float2(split, 0)), b = sample0(at - float2(split, 0));
    return float4(r.r, g.g, b.b, max(g.a, max(r.a, b.a)));
}

float4 wave(float2 uv, float2 pixel, float2 size)
{
    float amplitude = f[1].x, length_px = max(f[1].y, 2.0);
    float phase = f[0].y * f[1].z * 6.2831853;
    int type = int(f[1].w + 0.5);
    float2 offset = 0.0;
    if (type == 0)
        offset.x = sin(pixel.y / length_px * 6.2831853 + phase) * amplitude;
    else if (type == 1)
        offset.y = sin(pixel.x / length_px * 6.2831853 + phase) * amplitude;
    else {
        float2 d = pixel - size * 0.5;
        float r = length(d);
        offset = (r > 1e-3 ? d / r : 0.0.xx) * sin(r / length_px * 6.2831853 - phase) * amplitude;
    }
    return sample0(uv + offset / size);
}

float4 mirror(float2 uv, float2 size)
{
    int type = int(f[1].x + 0.5);
    float2 q = uv;
    if (type == 0)
        q.x = min(q.x, 1.0 - q.x);
    else if (type == 1)
        q.x = max(q.x, 1.0 - q.x);
    else if (type == 2)
        q.y = min(q.y, 1.0 - q.y);
    else if (type == 3)
        q.y = max(q.y, 1.0 - q.y);
    else if (type == 4)
        q = min(q, 1.0 - q);
    else {
        float2 d = (uv - 0.5) * size;
        float wedge = 6.2831853 / max(f[1].y, 2.0);
        float a = atan2(d.y, d.x) + f[1].z;
        a = abs(a - wedge * floor(a / wedge) - wedge * 0.5);
        a -= f[1].z;
        q = 0.5 + float2(cos(a), sin(a)) * length(d) / size;
        q = 1.0 - abs(1.0 - frac(q * 0.5) * 2.0); // reflected past the border
    }
    return sample0(q);
}

// Only what is brighter than the threshold, premultiplied, for the blur.
float4 bloom_bright(float4 c)
{
    float y = dot(encode_extended(c.rgb), kWeights);
    float keep = smoothstep(f[1].x - 0.15, f[1].x + 0.15, y) * c.a;
    return float4(c.rgb * keep, keep);
}

// Screen of the glow (tex1) over the picture.
float4 bloom_add(float2 uv, float4 c)
{
    float3 glow = sample1_bicubic(uv).rgb * f[2].rgb * f[1].x;
    float3 rgb = c.rgb + glow * saturate(1.0 - c.rgb * 0.5);
    return float4(rgb, saturate(c.a + max(glow.r, max(glow.g, glow.b)) * (1.0 - c.a)));
}

float4 denoise(float2 uv, float4 c, float2 t)
{
    float3 e = encode_extended(c.rgb);
    float3 smooth_colour = bilateral(uv, t, e, clamp(int(f[1].x + 0.5), 1, 6), 1.0, max(f[1].y * 0.2, 0.005));
    return float4(decode_extended(smooth_colour), c.a);
}

// The picture seen through another source (tex1).
float4 dynamic_mask(float2 uv, float4 c)
{
    float4 m = tex1.SampleLevel(linearClamp, uv, 0);
    int channel = int(f[1].x + 0.5);
    float3 e = saturate(encode_extended(m.rgb));
    float v = channel == 0 ? m.a : channel == 1 ? dot(e, kWeights) * m.a : channel == 2 ? e.r : channel == 3 ? e.g : e.b;
    v = saturate((v - f[1].z) / max(f[1].w - f[1].z, 1e-3));
    c.a *= f[1].y > 0.5 ? 1.0 - v : v;
    return c;
}

float4 ps_stylize(VSOut i) : SV_Target
{
    float2 size = size_of(tex0);
    float2 t = 1.0 / size;
    float2 pixel = i.position.xy;
    float4 c = tex0.Load(int3(pixel, 0));
    int mode = int(f[0].x + 0.5);
    float4 result = c;
    [branch] switch (mode) {
    case 0: result = sharpen(i.uv, c, t); break;
    case 1: result = emboss(i.uv, c, t); break;
    case 2: result = edges(i.uv, c, t); break;
    case 3: result = pixelate(pixel, size); break;
    case 4: result = posterize(c); break;
    case 5: result = cartoon(i.uv, c, t); break;
    case 6: result = oil_paint(i.uv, c, t); break;
    case 7: result = color_effect(c); break;
    case 8: result = vignette(i.uv, c, size); break;
    case 9: result = chromatic(i.uv, c, t); break;
    case 10: result = grain(pixel, c); break;
    case 11: result = old_screen(i.uv, pixel); break;
    case 12: result = glitch(i.uv, pixel, t); break;
    case 13: result = wave(i.uv, pixel, size); break;
    case 14: result = mirror(i.uv, size); break;
    case 15: result = bloom_bright(c); break;
    case 16: result = bloom_add(i.uv, c); break;
    case 17: result = denoise(i.uv, c, t); break;
    case 18: result = dynamic_mask(i.uv, c); break;
    }
    return result;
}
