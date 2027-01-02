#pragma once

/* The transitions, one function each: the picture at `uv` when the transition
 * is `t` (0 to 1) through. A plugin's shader is the same thing, a function
 * called `transition` after the same prelude (README, "Transitions of your
 * own").
 *
 * Colours are linear and premultiplied: nothing is transparent black. */

namespace flux::vision {

inline constexpr const char *kTransitionPrelude = R"hlsl(
cbuffer Transition : register(b0)
{
    float progress;  // 0 to 1
    float aspect;    // width / height
    float2 size;     // pixels
    float seconds;   // how long the transition is
    float hasFrom;   // 0: comes from nothing
    float hasTo;     // 0: goes to nothing
    float unused;
    float4 p[3];     // the parameters, in order: p[0].x, p[0].y, ...
};
Texture2D texFrom : register(t0);
Texture2D texTo : register(t1);
Texture2D texLuma : register(t2);
SamplerState smp : register(s0);

float4 load_picture(Texture2D tex, float2 uv, float has)
{
    if (has < 0.5 || any(uv < 0.0) || any(uv > 1.0))
        return 0;
    float4 c = tex.SampleLevel(smp, uv, 0);
    return float4(max(c.rgb, 0.0) * c.a, c.a);
}
float4 from(float2 uv) { return load_picture(texFrom, uv, hasFrom); }
float4 to(float2 uv) { return load_picture(texTo, uv, hasTo); }
// b over a.
float4 over(float4 a, float4 b) { return b + a * (1.0 - b.a); }
// Mixed as the eye sees it, not as light adds up.
float4 blend(float4 a, float4 b, float t)
{
    float4 m = lerp(sqrt(max(a, 0.0)), sqrt(max(b, 0.0)), t);
    return float4(m.rgb * m.rgb, lerp(a.a, b.a, t));
}
float ease(float t) { return t * t * (3.0 - 2.0 * t); }
float hash(float2 v) { return frac(sin(dot(v, float2(127.1, 311.7))) * 43758.5453); }
// "#rrggbb" as a number, to light.
float3 rgb_of(float packed)
{
    uint c = uint(packed + 0.5);
    float3 s = float3((c >> 16) & 255, (c >> 8) & 255, c & 255) / 255.0;
    return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
}
// 0 before the edge has come, 1 after: `order` (0 to 1) is when it reaches here.
float reached(float order, float t, float soft)
{
    soft = max(soft, 0.0015);
    return saturate((t * (1.0 + soft) - order) / soft);
}
// 0 right, 1 left, 2 down, 3 up
float2 direction(float d) { return d < 0.5 ? float2(1, 0) : d < 1.5 ? float2(-1, 0) : d < 2.5 ? float2(0, 1) : float2(0, -1); }
)hlsl";

inline constexpr const char *kTransitionShaders1 = R"hlsl(
float4 dissolve(float2 uv, float t) { return blend(from(uv), to(uv), t); }
float4 film_dissolve(float2 uv, float t) { return lerp(from(uv), to(uv), t); }
float4 additive_dissolve(float2 uv, float t)
{
    float4 a = from(uv) * saturate(2.0 - 2.0 * t), b = to(uv) * saturate(2.0 * t);
    return float4(a.rgb + b.rgb, saturate(a.a + b.a));
}
float4 dip(float2 uv, float t)
{
    float4 c = float4(rgb_of(p[0].x), 1.0);
    return t < 0.5 ? blend(from(uv), c, ease(t * 2.0)) : blend(c, to(uv), ease(t * 2.0 - 1.0));
}
float4 blur_dissolve(float2 uv, float t)
{
    float r = p[0].x * 0.01 * (1.0 - abs(2.0 * t - 1.0));
    float4 a = 0, b = 0;
    [loop] for (int i = 0; i < 48; ++i) {
        float k = sqrt((i + 0.5) / 48.0), w = i * 2.39996;
        float2 at = uv + float2(cos(w) / aspect, sin(w)) * k * r;
        at = clamp(at, 0.0, 1.0);
        a += from(at);
        b += to(at);
    }
    return blend(a / 48.0, b / 48.0, ease(t));
}
float4 wipe(float2 uv, float t)
{
    float2 d = direction(p[0].x);
    float order = dot(uv - 0.5, d) + 0.5;
    return lerp(from(uv), to(uv), reached(order, t, p[0].y * 0.01));
}
float4 angle_wipe(float2 uv, float t)
{
    float a = radians(p[0].x);
    float2 d = float2(cos(a), sin(a)), q = (uv - 0.5) * float2(aspect, 1.0);
    float reach = 0.5 * (abs(d.x) * aspect + abs(d.y));
    return lerp(from(uv), to(uv), reached(dot(q, d) / (2.0 * reach) + 0.5, t, p[0].y * 0.01));
}
float4 barn_doors(float2 uv, float t)
{
    float order = abs((p[0].x < 0.5 ? uv.x : uv.y) - 0.5) * 2.0;
    if (p[0].z > 0.5)
        order = 1.0 - order;
    return lerp(from(uv), to(uv), reached(order, t, p[0].y * 0.01));
}
float4 iris(float2 uv, float t)
{
    float2 q = (uv - 0.5) * float2(aspect, 1.0);
    float order;
    if (p[0].x < 0.5)
        order = length(q) / (0.5 * length(float2(aspect, 1.0)));
    else if (p[0].x < 1.5)
        order = (abs(q.x) + abs(q.y)) / (0.5 * (aspect + 1.0));
    else if (p[0].x < 2.5)
        order = max(abs(uv.x - 0.5), abs(uv.y - 0.5)) * 2.0;
    else {
        float w = atan2(q.x, -q.y), r = length(q);
        float star = cos(floor(0.5 + w * 5.0 / 6.28318) * 6.28318 / 5.0 - w) * r;
        order = lerp(star, r, 0.35) / (0.42 * length(float2(aspect, 1.0)) );
    }
    if (p[0].z > 0.5)
        order = 1.0 - order;
    return lerp(from(uv), to(uv), reached(saturate(order), t, p[0].y * 0.01));
}
float4 clock_wipe(float2 uv, float t)
{
    float2 q = (uv - 0.5) * float2(aspect, 1.0);
    float w = atan2(q.x, -q.y) / 6.2831853;
    w = frac(w + 1.0);
    if (p[0].x > 0.5)
        w = 1.0 - w;
    return lerp(from(uv), to(uv), reached(w, t, p[0].y * 0.01));
}
float4 blinds(float2 uv, float t)
{
    float n = max(1.0, round(p[0].y));
    float order = frac((p[0].x < 0.5 ? uv.y : uv.x) * n);
    return lerp(from(uv), to(uv), reached(order, t, p[0].z * 0.01));
}
float4 checker(float2 uv, float t)
{
    float n = max(2.0, round(p[0].x));
    float2 cell = floor(uv * float2(n, max(1.0, round(n / aspect))));
    float late = fmod(cell.x + cell.y, 2.0) * 0.5;
    float inside = frac(uv.x * n) * 0.5;
    return lerp(from(uv), to(uv), reached(inside + late, t, p[0].y * 0.01));
}
float4 random_blocks(float2 uv, float t)
{
    float n = max(2.0, round(p[0].x));
    float2 cell = floor(uv * float2(n, max(1.0, round(n / aspect))));
    return lerp(from(uv), to(uv), reached(hash(cell), t, p[0].y * 0.01));
}
float4 luma_wipe(float2 uv, float t)
{
    float order = texLuma.SampleLevel(smp, uv, 0).r;
    if (p[0].z > 0.5)
        order = 1.0 - order;
    return lerp(from(uv), to(uv), reached(order, t, p[0].y * 0.01));
}
float4 push(float2 uv, float t)
{
    float2 d = direction(p[0].x);
    float e = ease(t);
    return over(from(uv - d * e), to(uv + d * (1.0 - e)));
}
float4 cover(float2 uv, float t)
{
    float2 d = direction(p[0].x);
    float e = ease(t);
    float2 at = uv + d * (1.0 - e);
    // The shadow the new picture throws on the old one, ahead of it.
    float ahead = p[0].x < 1.5 ? (d.x > 0 ? -(at.x - 1.0) : at.x) : (d.y > 0 ? -(at.y - 1.0) : at.y);
    float shade = ahead < 0.0 ? 1.0 - 0.45 * exp(ahead * 26.0) * saturate((1.0 - e) * 12.0) : 1.0;
    float4 a = from(uv);
    a.rgb *= shade;
    return over(a, to(at));
}
float4 reveal(float2 uv, float t)
{
    float2 d = direction(p[0].x);
    float e = ease(t);
    float2 at = uv - d * e;
    float behind = p[0].x < 1.5 ? (d.x > 0 ? at.x : 1.0 - at.x) : (d.y > 0 ? at.y : 1.0 - at.y);
    float shade = behind < 0.0 ? 1.0 - 0.45 * exp(behind * 26.0) * saturate(e * 12.0) : 1.0;
    float4 b = to(uv);
    b.rgb *= shade;
    return over(b, from(at));
}
float4 split(float2 uv, float t)
{
    float e = ease(t) * 0.5;
    bool across = p[0].x < 0.5;
    float c = across ? uv.x : uv.y;
    float2 off = across ? float2(e, 0) : float2(0, e);
    float2 at = c < 0.5 ? uv + off : uv - off;
    bool gone = abs(c - 0.5) < e;
    return gone ? to(uv) : over(to(uv), from(at));
}
)hlsl";

inline constexpr const char *kTransitionShaders2 = R"hlsl(
float2 scaled(float2 uv, float s) { return (uv - 0.5) / max(s, 1e-4) + 0.5; }
float4 zoom(float2 uv, float t)
{
    float k = p[0].x * 0.01, e = ease(t);
    bool inward = p[0].y < 0.5;
    float4 a = from(scaled(uv, inward ? 1.0 + k * e : 1.0 - 0.6 * min(k, 1.0) * e));
    float4 b = to(scaled(uv, inward ? 1.0 - 0.6 * min(k, 1.0) * (1.0 - e) : 1.0 + k * (1.0 - e)));
    float m = smoothstep(0.25, 0.75, t);
    return inward ? over(b, a * (1.0 - m)) : over(a, b * m);
}
float4 zoom_blur(float2 uv, float t)
{
    float4 sum = 0;
    float amount = p[0].x * 0.01, e = ease(t);
    float za = 1.0 + amount * e * 2.0, zb = 1.0 + amount * (1.0 - e) * 2.0;
    float spread = 0.35 * amount * sin(t * 3.14159265);
    float noise = hash(uv * size);
    [loop] for (int i = 0; i < 32; ++i) {
        float s = 1.0 + spread * ((i + noise) / 32.0);
        float2 a = scaled(uv, za * s), b = scaled(uv, zb * s);
        sum += lerp(from(saturate(a)), to(saturate(b)), smoothstep(0.35, 0.65, t));
    }
    return sum / 32.0;
}
float4 whip(float2 uv, float t)
{
    float2 d = direction(p[0].x);
    // Fast in the middle: the two pictures are one long strip, several over.
    float e = t < 0.5 ? 8.0 * pow(t, 4.0) : 1.0 - 8.0 * pow(1.0 - t, 4.0);
    float laps = 3.0, x = e * laps, speed = p[0].y * 0.01 * 0.6 * pow(sin(t * 3.14159265), 2.0);
    float noise = hash(uv * size);
    float4 sum = 0;
    [loop] for (int i = 0; i < 40; ++i) {
        float2 at = uv - d * (x + speed * ((i + noise) / 40.0 - 0.5));
        float along = dot(at, d);
        float lap = -floor(abs(d.x) > 0.5 ? at.x : at.y) * (d.x + d.y > 0 ? 1.0 : -1.0);
        float2 in_ = frac(at);
        sum += lap < laps * 0.5 ? from(in_) : to(in_);
    }
    return sum / 40.0;
}
float4 spin(float2 uv, float t)
{
    float turn = radians(p[0].x), e = ease(t), noise = hash(uv * size);
    float blur = turn * 0.12 * sin(t * 3.14159265);
    float4 sum = 0;
    [loop] for (int i = 0; i < 24; ++i) {
        float w = -(turn * e + blur * ((i + noise) / 24.0 - 0.5));
        float s = sin(w), c = cos(w), grow = 1.0 + 0.8 * sin(t * 3.14159265);
        float2 q = (uv - 0.5) * float2(aspect, 1.0) / grow;
        q = float2(c * q.x - s * q.y, s * q.x + c * q.y);
        float2 a = q / float2(aspect, 1.0) + 0.5;
        // The new one lands upright.
        s = sin(turn);
        c = cos(turn);
        q = float2(c * q.x - s * q.y, s * q.x + c * q.y);
        float2 b = q / float2(aspect, 1.0) + 0.5;
        sum += lerp(from(1.0 - abs(1.0 - abs(a))), to(1.0 - abs(1.0 - abs(b))), smoothstep(0.4, 0.6, t));
    }
    return sum / 24.0;
}
// Where the ray through uv meets a picture turned about a vertical axis at
// (ax, az), whose own middle is `out` in front of the axis.
bool turned(float2 uv, float angle, float centre, float out_, out float2 at, out float depth)
{
    const float eye = 2.2;
    float x = (uv.x - 0.5) * aspect, y = uv.y - 0.5;
    float s = sin(angle), c = cos(angle);
    // plane: points P = axis + n * out + u * r ; n = (s, -c), r = (c, s), z into the screen
    float2 n = float2(s, -c), r = float2(c, s), axis = float2(0, centre);
    float2 dir = float2(x, eye), origin = float2(0, -eye);
    float down = dot(dir, n);
    at = 0;
    depth = 1e9;
    if (abs(down) < 1e-5)
        return false;
    float k = dot(axis + n * out_ - origin, n) / down;
    float2 hit = origin + dir * k;
    float u = dot(hit - axis - n * out_, r);
    at = float2(u / aspect + 0.5, y * k + 0.5);
    depth = k;
    return k > 0 && down < 0 && all(at >= 0.0) && all(at <= 1.0);
}
float4 cube(float2 uv, float t)
{
    float way = p[0].x < 0.5 ? 1.0 : -1.0, e = ease(t), half_ = aspect * 0.5;
    float back = half_ + 0.35 * sin(t * 3.14159265);
    float2 a, b;
    float da, db;
    bool ha = turned(uv, -way * e * 1.5707963, back, half_, a, da);
    bool hb = turned(uv, way * (1.0 - e) * 1.5707963, back, half_, b, db);
    float4 bg = float4(rgb_of(p[0].y), 1.0);
    float4 ca = from(a) * float4((1.0 - 0.6 * e).xxx, 1.0), cb = to(b) * float4((0.4 + 0.6 * e).xxx, 1.0);
    if (ha && (!hb || da < db))
        return over(bg, ca);
    return hb ? over(bg, cb) : bg;
}
float4 flip(float2 uv, float t)
{
    float way = p[0].x < 0.5 ? 1.0 : -1.0, angle = ease(t) * 3.14159265;
    float2 at;
    float d;
    float back = 0.5 * sin(t * 3.14159265);
    float4 bg = float4(rgb_of(p[0].y), 1.0);
    if (angle < 1.5707963)
        return turned(uv, way * angle, back, 0.0, at, d) ? over(bg, from(at)) : bg;
    return turned(uv, way * (angle - 3.14159265), back, 0.0, at, d) ? over(bg, to(at)) : bg;
}
float4 page_turn(float2 uv, float t)
{
    // The page rolls about a slanted line, over a cylinder.
    float2 d = normalize(float2(1.0, p[0].x < 0.5 ? 0.35 : -0.35));
    float2 q = float2(uv.x * aspect, p[0].x < 0.5 ? uv.y : uv.y);
    float2 corner = float2(aspect, p[0].x < 0.5 ? 1.0 : 0.0), start = float2(0, p[0].x < 0.5 ? 0.0 : 1.0);
    const float r = 0.09;
    float far_ = dot(corner, d) , near_ = dot(start, d) - 4.0 * r;
    float line_ = lerp(far_ + r * 0.05, near_, ease(t));
    float x = dot(q, d) - line_;
    float4 under = to(uv);
    if (x > r) {
        under.rgb *= 1.0 - 0.5 * exp(-(x - r) * 14.0) * saturate((1.0 - t) * 6.0);
        return under;
    }
    float4 result = from(uv);
    if (x > 0.0) {
        // On the way up the cylinder, and behind it what is on its way over.
        float w = asin(x / r);
        float2 up = q + d * (w * r - x), back_ = q + d * ((3.14159265 - w) * r - x);
        float2 a = float2(up.x / aspect, up.y), b = float2(back_.x / aspect, back_.y);
        float4 front = from(a);
        front.rgb *= 0.6 + 0.4 * cos(w);
        result = over(under, front);
        float4 rear = from(b);
        rear.rgb = lerp(rear.rgb, rear.a * 0.75, 0.75) * (0.55 + 0.45 * sin(w));
        result = over(result, rear);
    } else {
        // Flat; the turned part may lie over it.
        float2 back_ = q + d * (3.14159265 * r - 2.0 * x + x);
        back_ = q + d * (3.14159265 * r - 2.0 * x);
        float2 b = float2(back_.x / aspect, back_.y);
        float4 rear = from(b);
        rear.rgb = lerp(rear.rgb, rear.a * 0.75, 0.75);
        result = over(result, rear);
    }
    return result;
}
float4 glitch(float2 uv, float t)
{
    float power = p[0].x * 0.01 * sin(t * 3.14159265), step_ = floor(t * seconds * 24.0);
    float row = floor(uv.y * 28.0), shift = 0.0;
    if (hash(float2(row, step_)) < power)
        shift = (hash(float2(row * 3.1, step_ + 7.0)) - 0.5) * 0.35 * power;
    float2 block = floor(uv * float2(14.0, 9.0));
    bool swap_ = hash(block + step_ * 1.7) < smoothstep(0.2, 0.8, t);
    float split_ = 0.012 * power;
    float4 c = 0;
    float2 at = frac(float2(uv.x + shift, uv.y));
    float2 l = float2(split_, 0);
    float4 a = swap_ ? to(saturate(at + l)) : from(saturate(at + l));
    float4 g = swap_ ? to(at) : from(at);
    float4 b = swap_ ? to(saturate(at - l)) : from(saturate(at - l));
    c = float4(a.r, g.g, b.b, max(g.a, max(a.a, b.a)));
    return c;
}
float4 light_leak(float2 uv, float t)
{
    float4 c = blend(from(uv), to(uv), smoothstep(0.3, 0.7, t));
    float x = lerp(-0.6, 1.6, t);
    float a = exp(-pow((uv.x + 0.25 * (uv.y - 0.5) - x) * 2.2, 2.0));
    float b = exp(-pow((uv.x - 0.4 * (uv.y - 0.5) - x + 0.25) * 3.5, 2.0));
    float3 warm = rgb_of(p[0].x), light = warm * a * 2.2 + lerp(warm, 1.0.xxx, 0.5) * b * 1.3;
    float amount = p[0].y * 0.01 * sin(t * 3.14159265);
    return float4(c.rgb + light * amount, saturate(c.a + max(light.r, light.g) * amount));
}
float4 ripple(float2 uv, float t)
{
    float2 q = (uv - 0.5) * float2(aspect, 1.0);
    float r = length(q), front = t * 1.3 * length(float2(aspect, 1.0)) * 0.5 * 1.25;
    float wave = sin((r - front) * 46.0) * exp(-abs(r - front) * 7.0) * p[0].x * 0.01 * 0.06 * sin(t * 3.14159265);
    float2 at = saturate(uv + q / max(r, 1e-3) / float2(aspect, 1.0) * wave);
    return lerp(from(at), to(at), smoothstep(0.06, -0.06, r - front));
}
)hlsl";

} // namespace flux::vision
