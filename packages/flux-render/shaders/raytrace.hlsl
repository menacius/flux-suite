// Flux Render: trace, denoise, lens and composite.
//
// The denoiser works on light without the surfaces' own colour: it carries
// light along with the surface it fell on (reflections: with what they show),
// measures how noisy each pixel still is, smooths by that much along the
// surface, and settles the outlines over a few frames (cs_antialias).
// All passes are compute shaders over one root signature (renderer.cpp).

#define MAX_CARDS 8
// Frames after the camera stops: an external denoiser begins to hand over to our
// own, and is done (kRests, kSettled in renderer.cpp).
#define RESTS 12
#define LOOSE 0.01f
#define DULL 0.4f
#define ROOM 1.0f
#define SETTLED 32
#define NEAR 0.1f
// Rougher surfaces mirror nothing.
#define REFLECTS 0.5f
static const float PI = 3.14159265f;
static const float FAR_T = 1000.0f;

struct Vertex { float3 position; float3 normal; float2 uv; };
struct Geometry { uint firstIndex; uint material; };
struct Material {
    float3 baseColor; float roughness;
    float3 emission;  float metallic;
    int baseColorMap; int roughnessMap; int metallicMap; int normalMap;
    int emissionMap;  int name; // the first material called as this one
    int2 pad;
};
struct Light {
    float3 position;  float radius;
    float3 color;     float intensity;
    float3 direction; float cosOuter;
    float3 across;    int profile; // -1, or where its samples start in `profiles`
    float2 span; float2 pad;       // the angles from `direction` they are for, radians
};
struct Card {
    float3 center; float width;
    float3 right;  float height;
    float3 tint; uint castsShadow;
    uint hasTexture; float lightWrap; float contactShadow; uint premultiplied;
    // Not -1: the picture is on the surfaces of the materials of this name, by
    // their uv. They are in the box `center` +- `right`; `width` and `height`
    // say how much of the picture 0..1 of the uv shows, `shift` where.
    int material; float2 shift; uint pad;
};

cbuffer Frame : register(b0)
{
    float3 camEye;     float tanHalfFov;
    float3 camRight;   float aspect;
    float3 camUp;      float exposure;
    float3 camForward; uint frameIndex;
    float3 prevEye;     float prevTanHalfFov;
    float3 prevRight;   uint history;       // 0: no usable history
    float3 prevUp;      uint maxHistory;
    float3 prevForward; uint lightCount;
    float3 environment; uint cardCount;
    uint2 size;         uint flags;         // 1 GI, 2 reflections, 4 sRGB, 8 clear misses, 16 guides,
                                            // 32 for an upscaler, 64 pictures on surfaces,
                                            // 128 cards with a shadow, 256 bodies moved,
                                            // 512 something other than the camera changed
    float aperture;                         // diameter of the lens, metres; 0: all is sharp
    float focus;                            // distance of what is sharp
    float2 jitter;                          // where in its pixel this frame looks, 0..1
    uint stillFrames;                       // frames before this one from the same camera
    float2 prevJitter;
    uint2 outSize;                          // of the picture; size: of what is traced
    uint2 prevSize;                         // traced in the frame before
    float2 pad0;
    Card cards[MAX_CARDS];
};

cbuffer Pass : register(b1)
{
    uint parity;     // which history buffer is written
    uint stepSize;   // filter: distance between taps
    uint filterFrom; // filter: 0 accumulated, 1 ping, 2 pong
    uint filterTo;   // filter: 1 ping, 2 pong; resolve: where to read
    uint firstRow;   // of the band of the picture that is made
};

RaytracingAccelerationStructure scene : register(t0);
StructuredBuffer<Vertex> vertices : register(t1);
StructuredBuffer<uint> indices : register(t2);
StructuredBuffer<Geometry> geometries : register(t3);
StructuredBuffer<Material> materials : register(t4);
StructuredBuffer<Light> lights : register(t5);
Texture2D<float4> cardTextures[MAX_CARDS] : register(t6);
// From where a body is to where it was in the frame before: a matrix's rows.
struct Body { float4 toPrevious[3]; };
StructuredBuffer<Body> bodies : register(t15); // only read with flag 256
// IES profiles (ies.h): PROFILE_AROUND x PROFILE_ALONG samples each, 0..1.
#define PROFILE_AROUND 72
#define PROFILE_ALONG 180
StructuredBuffer<float> profiles : register(t16); // only read by a light with one
Texture2DArray<float4> liveSoft : register(t14);
Texture2D<float4> textures[] : register(t0, space1);
SamplerState wrapSampler : register(s0);
SamplerState clampSampler : register(s1);

RWTexture2D<float4> noisyDiffuse : register(u0);
RWTexture2D<float4> noisySpecular : register(u1); // w: the body seen
RWTexture2D<float4> noisyAlbedo : register(u2);
RWTexture2D<float4> noisyEmission : register(u3);
RWTexture2D<uint4> normalDepth[2] : register(u4); // normal, roughness, distance: keepSurface()
RWTexture2D<float4> accumDiffuse[2] : register(u6);
RWTexture2D<float4> accumSpecular[2] : register(u8);
RWTexture2D<float4> accumAlbedo[2] : register(u10);
RWTexture2D<float4> accumEmission[2] : register(u12);
RWTexture2D<float4> filterDiffuse[2] : register(u14);
RWTexture2D<float4> filterSpecular[2] : register(u16);
RWTexture2D<float4> outputTexture : register(u18);
// The set's picture without the cards, in linear light: as traced (w: radius of
// its blur in pixels) and as the lens shows it (blur, glow).
RWTexture2D<float4> resolvedTexture : register(u19);
RWTexture2D<float4> lensTexture : register(u20);
// A quarter of the size: the picture, scratch, a narrow and a wide glow.
RWTexture2D<float4> glow[4] : register(u21);
// The denoised picture and the one before it: linear light, w as above.
RWTexture2D<float4> steady[2] : register(u25);
// What an external denoiser is told of the surfaces (only there with one).
RWTexture2D<float4> guideSpecular : register(u27); // reflectance of the shine
RWTexture2D<float4> guideNormal : register(u28);   // w: roughness
RWTexture2D<float2> guideMotion : register(u29);   // pixels to the previous frame
RWTexture2D<float> guideDepth : register(u30);     // along the view axis; an upscaler's: NEAR over that
RWTexture2D<float> guideHit : register(u31);       // length of the reflected ray
RWTexture2D<float4> reconstructed : register(u32);
// Where the camera sees a surface with a live picture, or its reflection, in a
// pixel (cs_live, liveAt()). Only there with one.
RWTexture2D<uint4> liveSurface : register(u33);
// Those pictures over the uv of their surfaces, a slice each, softer with every
// level: what shows in surfaces that are not quite mirrors.
#define SOFT_SIZE 128
#define SOFT_LEVELS 6
RWTexture2DArray<float4> liveSoftLevel[SOFT_LEVELS] : register(u34);

// ---------------------------------------------------------------- random

static uint rngState;
uint hash(uint v)
{
    v = v * 747796405u + 2891336453u;
    v = ((v >> ((v >> 28u) + 4u)) ^ v) * 277803737u;
    return (v >> 22u) ^ v;
}
// No likeness between neighbours or between frames: denoisers count on it.
void seedRng(uint2 p) { rngState = hash(p.x + hash(p.y + hash(frameIndex))); }
float rnd()
{
    rngState = rngState * 747796405u + 2891336453u;
    uint w = ((rngState >> ((rngState >> 28u) + 4u)) ^ rngState) * 277803737u;
    return ((w >> 22u) ^ w) * (1.0f / 4294967296.0f);
}

void basis(float3 n, out float3 t, out float3 b)
{
    float s = n.z >= 0 ? 1.0f : -1.0f;
    float a = -1.0f / (s + n.z);
    float c = n.x * n.y * a;
    t = float3(1.0f + s * n.x * n.x * a, s * c, -s * n.x);
    b = float3(c, s + n.y * n.y * a, -n.y);
}

// A direction in two numbers, -1..1.
float2 fold(float3 n)
{
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    float2 sides = select(n.xy >= 0, 1.0f, -1.0f);
    return n.z >= 0 ? n.xy : (1 - abs(n.yx)) * sides;
}
float3 unfold(float2 e)
{
    float3 n = float3(e, 1 - abs(e.x) - abs(e.y));
    float t = saturate(-n.z);
    n.xy += select(n.xy >= 0, -t, t);
    return normalize(n);
}

// What the camera sees at a pixel: its normal (12 bits each way), roughness (8)
// and distance (a float). Read many times over, so it is small.
void keepSurface(uint2 q, float3 n, float roughness, float distance_)
{
    const uint2 e = uint2(saturate(fold(n) * 0.5f + 0.5f) * 4094 + 0.5f);
    const uint r = uint(saturate(roughness) * 255 + 0.5f), d = asuint(distance_);
    normalDepth[parity][q] = uint4(e.x | (r & 15) << 12, e.y | (r >> 4) << 12, d & 0xFFFF, d >> 16);
}
float distanceOf(uint4 packed) { return asfloat(packed.z | packed.w << 16); }
float roughnessOf(uint4 packed) { return (packed.x >> 12 | (packed.y >> 12) << 4) / 255.0f; }
float distanceAt(uint which, int2 q) { return distanceOf(normalDepth[which][q]); }
float roughnessAt(uint which, int2 q) { return roughnessOf(normalDepth[which][q]); }
float4 surfaceAt(uint which, int2 q, out float roughness)
{
    const uint4 packed = normalDepth[which][q];
    const float distance_ = distanceOf(packed);
    roughness = roughnessOf(packed);
    return float4(distance_ < FAR_T ? unfold(float2(packed.xy & 4095) / 2047.0f - 1) : float3(0, 0, 0), distance_);
}
float4 surfaceAt(uint which, int2 q)
{
    float roughness;
    return surfaceAt(which, q, roughness);
}

float3 cosineDirection(float3 n)
{
    float r = sqrt(rnd()), a = 2 * PI * rnd();
    float3 t, b;
    basis(n, t, b);
    return normalize(t * (r * cos(a)) + b * (r * sin(a)) + n * sqrt(saturate(1 - r * r)));
}

float3 spherePoint()
{
    float z = 1 - 2 * rnd(), a = 2 * PI * rnd(), r = sqrt(saturate(1 - z * z));
    return float3(r * cos(a), r * sin(a), z);
}

// ---------------------------------------------------------------- cards

// Distance to the card and where it is hit, or -1.
float hitCard(Card card, float3 origin, float3 direction, out float2 uv)
{
    uv = 0;
    if (card.material >= 0)
        return -1;
    float3 up = float3(0, 1, 0);
    float3 n = cross(card.right, up);
    float d = dot(direction, n);
    if (abs(d) < 1e-5f)
        return -1;
    float t = dot(card.center - origin, n) / d;
    float3 p = origin + direction * t - card.center;
    uv = float2(dot(p, card.right) / card.width + 0.5f, 0.5f - p.y / card.height);
    return (t > 0 && all(uv >= 0) && all(uv <= 1)) ? t : -1;
}

float4 cardColor(uint i, float2 uv)
{
    if (!cards[i].hasTexture)
        return float4(0.02f, 0.02f, 0.03f, 1);
    float4 c = cardTextures[NonUniformResourceIndex(i)].SampleLevel(clampSampler, uv, 0);
    if (cards[i].premultiplied && c.a > 0.0001f)
        c.rgb /= c.a;
    return float4(c.rgb * cards[i].tint, c.a);
}

// ---------------------------------------------------------------- pictures on surfaces

// The card whose picture is on the materials of this name, or -1.
int liveCard(int name)
{
    if (flags & 64)
        [loop] for (uint i = 0; i < cardCount; ++i)
            if (cards[i].material == name)
                return int(i);
    return -1;
}

// Does a ray come near a surface with a picture? `margin`: metres around it.
bool nearLive(float3 origin, float3 direction, float margin)
{
    [loop] for (uint i = 0; i < cardCount; ++i) {
        if (cards[i].material < 0)
            continue;
        float3 inverse = 1 / select(abs(direction) > 1e-6f, direction, 1e-6f);
        float3 middle = (cards[i].center - origin) * inverse, half_ = (cards[i].right + margin) * abs(inverse);
        float3 enters = middle - half_, leaves = middle + half_;
        if (min(leaves.x, min(leaves.y, leaves.z)) > max(max(enters.x, 0), max(enters.y, enters.z)))
            return true;
    }
    return false;
}

// What a ray meets first, when that is a surface with a picture: its card, or -1.
// `density`: uv per metre there.
int hitLive(float3 origin, float3 direction, out float2 uv, out float t, out float density)
{
    uv = 0;
    density = 0;
    t = FAR_T;
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = 0.0005f;
    ray.TMax = FAR_T;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, ray);
    query.Proceed();
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        return -1;
    Geometry g = geometries[query.CommittedInstanceID() + query.CommittedGeometryIndex()];
    int card = liveCard(materials[g.material].name);
    if (card < 0)
        return -1;
    uint first = g.firstIndex + query.CommittedPrimitiveIndex() * 3;
    float2 bary = query.CommittedTriangleBarycentrics();
    Vertex a = vertices[indices[first]], b = vertices[indices[first + 1]], c = vertices[indices[first + 2]];
    uv = a.uv * (1 - bary.x - bary.y) + b.uv * bary.x + c.uv * bary.y;
    float2 d1 = b.uv - a.uv, d2 = c.uv - a.uv;
    float3x3 turn = (float3x3)query.CommittedObjectToWorld3x4();
    density = sqrt(abs(d1.x * d2.y - d2.x * d1.y) /
                   max(length(cross(mul(turn, b.position - a.position), mul(turn, c.position - a.position))), 1e-8f));
    t = query.CommittedRayT();
    return card;
}

// The light a surface's picture gives; dark where there is no picture.
float3 liveColor(uint i, float2 uv)
{
    float2 at = (uv - 0.5f) * float2(cards[i].width, cards[i].height) + 0.5f - cards[i].shift;
    if (any(at < 0) || any(at > 1))
        return 0;
    float4 c = cardColor(i, at);
    return c.rgb * c.a;
}

// The same, softened over `wide` of the uv.
float3 softColor(uint i, float2 uv, float wide)
{
    float level = log2(max(wide * SOFT_SIZE, 1e-4f));
    float3 color = 0;
    if (level < 0)
        color = liveColor(i, uv) * min(-level, 1);
    if (level > -1)
        color += liveSoft.SampleLevel(clampSampler, float3(uv, i), max(level, 0)).rgb * min(level + 1, 1);
    return color;
}

// What is known of a live picture in a pixel.
struct Live {
    int card;        // -1: none is seen
    float2 uv;
    float cover;     // how much of the pixel it fills
    float distance_; // to it; of a reflection: from the surface that mirrors
    float3 mirrored; // how much of it that surface returns; 0: it is seen itself
    float2 wide;     // of a reflection: what part of the uv it is spread over
};

uint4 pack(Live live)
{
    uint2 at = uint2(saturate(live.uv) * 65535 + 0.5f);
    uint4 bits = uint4(at.x | (at.y << 16), uint(live.card + 1) | (uint(live.cover * 255 + 0.5f) << 8) |
                       (f32tof16(live.distance_) << 16), 0, f32tof16(live.wide.x) | (f32tof16(live.wide.y) << 16));
    // Eleven, eleven and ten bits of a square root.
    uint3 m = uint3(sqrt(saturate(live.mirrored)) * float3(2047, 2047, 1023) + 0.5f);
    bits.z = m.x | (m.y << 11) | (m.z << 22);
    return bits;
}

Live liveAt(int2 q)
{
    uint4 bits = liveSurface[q];
    Live live;
    live.card = int(bits.y & 255) - 1;
    live.uv = float2(bits.x & 0xffff, bits.x >> 16) / 65535.0f;
    live.cover = ((bits.y >> 8) & 255) / 255.0f;
    live.distance_ = f16tof32(bits.y >> 16);
    float3 m = float3(bits.z & 2047, (bits.z >> 11) & 2047, bits.z >> 22) / float3(2047, 2047, 1023);
    live.mirrored = m * m;
    live.wide = float2(f16tof32(bits.w & 0xffff), f16tof32(bits.w >> 16));
    return live;
}
// The same, of what is seen itself.
Live screenAt(int2 q)
{
    Live live = liveAt(q);
    if (any(live.mirrored > 0))
        live.card = -1;
    return live;
}

// The picture in a pixel that sees such a surface, as sharp as the pixels are.
float3 livePixel(int2 q)
{
    Live here = screenAt(q);
    if (here.card < 0)
        return 0;
    float2 step_[2];
    [unroll] for (int k = 0; k < 2; ++k) {
        int2 to = int2(k == 0, k == 1);
        Live after = screenAt(q + to), before = screenAt(max(q - to, 0));
        step_[k] = after.card == here.card    ? after.uv - here.uv
                   : before.card == here.card ? here.uv - before.uv
                                              : float2(0, 0);
    }
    float3 sum = 0;
    [unroll] for (int n = 0; n < 4; ++n)
        sum += liveColor(here.card, here.uv + step_[0] * ((n & 1) ? 0.25f : -0.25f) + step_[1] * ((n & 2) ? 0.25f : -0.25f));
    return sum * 0.25f * here.cover;
}

// ---------------------------------------------------------------- surfaces

struct Surface {
    float t;
    float3 position;
    float3 normal;
    float3 geometricNormal;
    float3 albedo;   // diffuse reflectance
    float3 f0;       // specular reflectance at normal incidence
    float3 emission;
    float roughness;
    int live;        // the card whose picture is on it, or -1
    uint body;
};

float4 sampleMap(int map, float2 uv, float footprint)
{
    Texture2D<float4> texture_ = textures[NonUniformResourceIndex(map)];
    float w, h, levels;
    texture_.GetDimensions(0, w, h, levels);
    float lod = clamp(log2(max(footprint * max(w, h), 1.0f)), 0, levels - 1);
    return texture_.SampleLevel(wrapSampler, uv, lod);
}

// `spread` is the growth of the ray's width per metre, for the texture level.
// `plain`: only what light scattered evenly takes (no bumps, no roughness map).
bool trace(float3 origin, float3 direction, float spread, out Surface s, bool plain = false)
{
    s = (Surface)0;
    s.t = FAR_T;
    s.live = -1;
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = 0.0005f;
    ray.TMax = FAR_T;
    RayQuery<RAY_FLAG_FORCE_OPAQUE> query;
    query.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, ray);
    query.Proceed();
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        return false;

    Geometry g = geometries[query.CommittedInstanceID() + query.CommittedGeometryIndex()];
    uint first = g.firstIndex + query.CommittedPrimitiveIndex() * 3;
    Vertex a = vertices[indices[first]];
    Vertex b = vertices[indices[first + 1]];
    Vertex c = vertices[indices[first + 2]];
    float2 bary = query.CommittedTriangleBarycentrics();
    float3 w = float3(1 - bary.x - bary.y, bary.x, bary.y);
    Material m = materials[g.material];

    s.live = liveCard(m.name);
    s.body = query.CommittedInstanceIndex();
    s.t = query.CommittedRayT();
    s.position = origin + direction * s.t;
    float2 uv = a.uv * w.x + b.uv * w.y + c.uv * w.z;
    float3x3 turn = (float3x3)query.CommittedObjectToWorld3x4();
    float3 e1 = mul(turn, b.position - a.position), e2 = mul(turn, c.position - a.position);
    float3 face = normalize(cross(e1, e2));
    float3 n = normalize(mul(a.normal * w.x + b.normal * w.y + c.normal * w.z,
                             (float3x3)query.CommittedWorldToObject3x4()));
    if (dot(face, direction) > 0)
        face = -face;
    if (dot(n, face) < 0)
        n = -n;
    s.geometricNormal = face;

    float2 d1 = b.uv - a.uv, d2 = c.uv - a.uv;
    float det = d1.x * d2.y - d2.x * d1.y;
    float density = sqrt(abs(det) / max(length(cross(e1, e2)), 1e-8f)); // uv per metre
    float footprint = s.t * spread * density / max(sqrt(abs(dot(face, direction))), 0.2f);

    if (!plain && m.normalMap >= 0 && abs(det) > 1e-12f) {
        float3 tangent = (e1 * d2.y - e2 * d1.y) / det;
        float3 bitangent = (e2 * d1.x - e1 * d2.x) / det;
        tangent = normalize(tangent - n * dot(n, tangent));
        // V runs down, the map's green up.
        float3 bent = cross(n, tangent);
        if (dot(bent, -bitangent) < 0)
            bent = -bent;
        float3 t = sampleMap(m.normalMap, uv, footprint).xyz * 2 - 1;
        n = normalize(tangent * t.x + bent * t.y + n * max(t.z, 0.1f));
    }
    s.normal = n;

    float3 base = m.baseColor;
    if (m.baseColorMap >= 0)
        base *= sampleMap(m.baseColorMap, uv, footprint).rgb;
    float roughness = m.roughness, metallic = m.metallic;
    if (!plain && m.roughnessMap >= 0)
        roughness *= sampleMap(m.roughnessMap, uv, footprint).r;
    if (m.metallicMap >= 0)
        metallic *= sampleMap(m.metallicMap, uv, footprint).r;
    s.emission = m.emission;
    if (m.emissionMap >= 0)
        s.emission = sampleMap(m.emissionMap, uv, footprint).rgb * max(max(m.emission.r, max(m.emission.g, m.emission.b)), 1.0f);
    s.roughness = clamp(roughness, 0.04f, 1.0f);
    s.albedo = base * (1 - metallic);
    s.f0 = lerp(float3(0.04f, 0.04f, 0.04f), base, metallic);
    return true;
}

float visibility(float3 from, float3 to)
{
    float3 d = to - from;
    float distance_ = length(d);
    d /= distance_;
    RayDesc ray;
    ray.Origin = from;
    ray.Direction = d;
    ray.TMin = 0.0005f;
    ray.TMax = distance_ - 0.001f;
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, ray);
    query.Proceed();
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        return 0;
    return 1;
}

float ggxD(float nh, float a2)
{
    float d = nh * nh * (a2 - 1) + 1;
    return a2 / max(PI * d * d, 1e-7f);
}

float smithV(float nv, float nl, float a2)
{
    float v = nl * sqrt(nv * nv * (1 - a2) + a2);
    float l = nv * sqrt(nl * nl * (1 - a2) + a2);
    return 0.5f / max(v + l, 1e-7f);
}

float3 fresnel(float3 f0, float vh) { return f0 + (1 - f0) * pow(saturate(1 - vh), 5); }

float luminance(float3 c) { return dot(c, float3(0.2126f, 0.7152f, 0.0722f)); }

// The share of its strongest that a source with a profile sends along `away`.
float profileShare(Light light, float3 away)
{
    if (light.profile < 0)
        return 1;
    const float angle = acos(clamp(dot(away, light.direction), -1.0f, 1.0f));
    const float along = (angle - light.span.x) / max(light.span.y - light.span.x, 1e-5f);
    if (along < 0 || along > 1)
        return 0;
    const float turn = atan2(dot(away, cross(light.direction, light.across)), dot(away, light.across)) / (2 * PI);
    const float2 at = float2(frac(turn + 1) * PROFILE_AROUND, along * (PROFILE_ALONG - 1));
    const uint2 low = uint2(at);
    const float2 share = at - low;
    const uint row0 = light.profile + low.x % PROFILE_AROUND * PROFILE_ALONG;
    const uint row1 = light.profile + (low.x + 1) % PROFILE_AROUND * PROFILE_ALONG;
    const uint next = min(low.y + 1, PROFILE_ALONG - 1);
    return lerp(lerp(profiles[row0 + low.y], profiles[row0 + next], share.y),
                lerp(profiles[row1 + low.y], profiles[row1 + next], share.y), share.x);
}

// About what a source would give a surface with nothing in between. Its cone is
// taken a little wider: the source has a size, so its edge is soft.
float unshadowed(Light light, Surface s)
{
    float3 l = light.position - s.position;
    float distance2 = max(dot(l, l), light.radius * light.radius + 0.01f);
    l = normalize(l);
    float cone = light.cosOuter > -0.999f
        ? smoothstep(light.cosOuter - 0.2f, lerp(light.cosOuter, 1.0f, 0.35f) - 0.2f, dot(-l, light.direction)) : 1;
    cone *= profileShare(light, -l);
    return luminance(light.color) * light.intensity * cone * saturate(dot(s.normal, l) + 0.1f) / distance2;
}

// Direct light of every source; those that hardly matter here are looked at
// now and then, and count for more when they are. `diffuse` is per unit albedo.
void directLight(Surface s, float3 v, out float3 diffuse, out float3 specular)
{
    diffuse = 0;
    specular = 0;
    float3 from = s.position + s.geometricNormal * 0.002f;
    float total = 0;
    [loop] for (uint k = 0; k < lightCount; ++k)
        total += unshadowed(lights[k], s);
    [loop] for (uint i = 0; i < lightCount; ++i) {
        Light light = lights[i];
        float chance = saturate(max(unshadowed(light, s) / max(total * 0.15f, 1e-6f), 0.3f));
        if (rnd() > chance)
            continue;
        float3 target = light.position + spherePoint() * light.radius;
        float3 l = target - s.position;
        float distance2 = max(dot(l, l), light.radius * light.radius + 0.01f);
        l = normalize(l);
        float nl = dot(s.normal, l);
        if (nl <= 0 || dot(s.geometricNormal, l) <= 0)
            continue;
        float cone = 1;
        if (light.cosOuter > -0.999f)
            cone = smoothstep(light.cosOuter, lerp(light.cosOuter, 1.0f, 0.35f), dot(-l, light.direction));
        cone *= profileShare(light, -l);
        if (cone <= 0)
            continue;
        float3 e = light.color * (light.intensity * cone / distance2) * nl;
        e *= visibility(from, target) / chance;
        diffuse += e / PI;
        float3 h = normalize(v + l);
        float a = s.roughness * s.roughness, a2 = a * a;
        float nv = max(dot(s.normal, v), 1e-4f);
        specular += e * fresnel(s.f0, saturate(dot(v, h))) *
                    (ggxD(saturate(dot(s.normal, h)), a2) * smithV(nv, nl, a2));
    }
}

// The light of all sources by one shadow ray: a source is picked by what it
// would give unshadowed. `highlights`: its shine too, seen from v.
float3 sampledLight(Surface s, float3 v, bool highlights, out float3 specular)
{
    specular = 0;
    float3 from = s.position + s.geometricNormal * 0.002f;
    float total = 0, picked = 0;
    float3 light = 0, target = 0;
    [loop] for (uint i = 0; i < lightCount; ++i) {
        Light source = lights[i];
        float3 at = source.position + spherePoint() * source.radius;
        float3 l = at - s.position;
        float distance2 = max(dot(l, l), source.radius * source.radius + 0.01f);
        l = normalize(l);
        float nl = dot(s.normal, l);
        if (nl <= 0 || dot(s.geometricNormal, l) <= 0)
            continue;
        float cone = 1;
        if (source.cosOuter > -0.999f)
            cone = smoothstep(source.cosOuter, lerp(source.cosOuter, 1.0f, 0.35f), dot(-l, source.direction));
        cone *= profileShare(source, -l);
        float3 e = source.color * (source.intensity * cone / distance2) * nl;
        float weight = dot(e, float3(0.2126f, 0.7152f, 0.0722f));
        if (weight <= 0)
            continue;
        total += weight;
        if (rnd() * total <= weight) {
            picked = weight;
            light = e;
            target = at;
        }
    }
    if (picked <= 0)
        return 0;
    light *= total / picked * visibility(from, target);
    if (highlights) {
        float3 l = normalize(target - s.position), h = normalize(v + l);
        float a = s.roughness * s.roughness, a2 = a * a;
        specular = light * fresnel(s.f0, saturate(dot(v, h))) *
                   (ggxD(saturate(dot(s.normal, h)), a2) *
                    smithV(max(dot(s.normal, v), 1e-4f), saturate(dot(s.normal, l)), a2));
    }
    return light / PI;
}

// What comes back along a ray that left a visible surface, over two bounces.
// `mirror`: the ray is a reflection, so the first surface it meets is seen and
// has highlights. `distance_`: how far that is.
// `own`: how much of its own light a surface with a live picture still gives: where
// the composite mirrors the picture instead, none.
float3 radianceAlong(float3 origin, float3 direction, float spread, bool mirror, float own, out float distance_)
{
    distance_ = FAR_T;
    float3 radiance = 0, through = 1;
    [loop] for (uint bounce = 0; bounce < 2; ++bounce) {
        Surface s;
        if (!trace(origin, direction, spread, s, !mirror || bounce > 0))
            return radiance + through * environment;
        if (bounce == 0) {
            distance_ = s.t;
            if (s.live >= 0)
                s.emission *= own;
        }
        float3 sp;
        float3 d = sampledLight(s, -direction, mirror && bounce == 0, sp);
        // Metal passes light on too; its colour is in f0.
        float3 reflectance = s.albedo + s.f0 * 0.5f;
        radiance += through * (s.emission + reflectance * d + sp);
        through *= reflectance;
        if (bounce == 0) {
            // What a dark surface passes on hardly shows: it is followed now and
            // then, and counts for more when it is.
            float chance = clamp(max(through.r, max(through.g, through.b)), 0.25f, 1.0f);
            if (rnd() > chance)
                return radiance;
            through /= chance;
        }
        origin = s.position + s.geometricNormal * 0.002f;
        direction = cosineDirection(s.normal);
        if (dot(direction, s.geometricNormal) <= 0)
            break;
        spread = 0.1f;
    }
    // Stands in for the bounces that are not traced.
    return radiance + through * environment * 0.5f;
}

// ---------------------------------------------------------------- trace

float3 primaryDirection(float2 pixel)
{
    float2 ndc = pixel / float2(size) * 2 - 1;
    return normalize(camForward + camRight * (ndc.x * tanHalfFov * aspect) - camUp * (ndc.y * tanHalfFov));
}
// The same for a place in the picture, and the traced pixel there.
float3 outputDirection(float2 pixel) { return primaryDirection(pixel * float2(size) / float2(outSize)); }
int2 tracedAt(float2 pixel) { return clamp(int2(pixel * float2(size) / float2(outSize)), int2(0, 0), int2(size) - 1); }
bool upscaled() { return (flags & 32) != 0; }

// About how much of the light around a surface its shine returns towards the
// viewer (B. Karis' fit).
float3 shine(float3 f0, float roughness, float nv)
{
    float4 r = roughness * float4(-1, -0.0275f, -0.572f, 0.022f) + float4(1, 0.0425f, 1.04f, -0.04f);
    float a = min(r.x * r.x, exp2(-9.28f * nv)) * r.x + r.y;
    float2 ab = float2(-1.04f, 1.04f) * a + r.zw;
    return saturate(f0 * ab.x + ab.y);
}

[numthreads(8, 8, 1)]
void cs_trace(uint3 id : SV_DispatchThreadID)
{
    id.y += firstRow;
    if (any(id.xy >= size))
        return;
    seedRng(id.xy);
    float3 direction = primaryDirection(id.xy + jitter);
    float spread = 2 * tanHalfFov / outSize.y; // textures as fine as the picture

    Surface s;
    if (!trace(camEye, direction, spread, s)) {
        noisyDiffuse[id.xy] = 0;
        noisySpecular[id.xy] = 0;
        noisyAlbedo[id.xy] = float4(0.5f, 0.5f, 0.5f, 0); // no light falls on it
        noisyEmission[id.xy] = float4(environment, 0);
        keepSurface(id.xy, float3(0, 0, 1), 1, FAR_T);
        if (flags & 16)
            guideSpecular[id.xy] = 0;
        return;
    }
    if (s.live >= 0) { // a screen: the composite adds its picture
        s.emission = 0;
        s.albedo = 0;
    }
    float2 flat = fold(s.geometricNormal); // of the triangle, without the bumps
    float3 v = -direction;
    float3 diffuse, specular;
    directLight(s, v, diffuse, specular);
    float3 from = s.position + s.geometricNormal * 0.002f;

    if (flags & 1) {
        float3 l = cosineDirection(s.normal);
        if (dot(l, s.geometricNormal) > 0)
        {
            float ignored;
            diffuse += min(radianceAlong(from, l, 0.05f, false, 1, ignored), 4.0f);
        }
    } else {
        diffuse += environment;
    }

    float nv = max(dot(s.normal, v), 1e-4f);
    float reflected = 0; // length of the reflected ray
    if ((flags & 2) && s.roughness < REFLECTS) {
        // A half vector from GGX, mirrored.
        float a = s.roughness * s.roughness;
        float u = rnd(), phi = 2 * PI * rnd();
        float cosTheta = sqrt((1 - u) / (1 + (a * a - 1) * u));
        float sinTheta = sqrt(saturate(1 - cosTheta * cosTheta));
        float3 t, b;
        basis(s.normal, t, b);
        float3 h = normalize(t * (sinTheta * cos(phi)) + b * (sinTheta * sin(phi)) + s.normal * cosTheta);
        float3 l = reflect(direction, h);
        float nl = dot(s.normal, l), nh = saturate(dot(s.normal, h)), vh = saturate(dot(v, h));
        if (nl > 0 && dot(l, s.geometricNormal) > 0) {
            float weight = smithV(nv, nl, a * a) * 4 * nl * vh / max(nh, 1e-4f);
            specular += min(radianceAlong(from, l, spread + a, true, 0, reflected), 16.0f) * fresnel(s.f0, vh) * weight;
        }
    } else {
        specular += fresnel(s.f0, nv) * environment * (1 - s.roughness * 0.5f);
    }

    noisyDiffuse[id.xy] = float4(min(diffuse, 32.0f), flat.x);
    noisySpecular[id.xy] = float4(min(specular, 32.0f), s.body);
    noisyAlbedo[id.xy] = float4(s.albedo, flat.y);
    noisyEmission[id.xy] = float4(s.emission, reflected);
    keepSurface(id.xy, s.normal, s.roughness, s.t);
    if (flags & 16)
        guideSpecular[id.xy] = float4(shine(s.f0, s.roughness, nv), 1);
}

// ---------------------------------------------------------------- temporal

// Where in a previous picture of this size a point was, in pixels; false: behind it.
bool previousPlace(float3 position, uint2 of, out float2 pixel)
{
    float3 p = position - prevEye;
    float z = dot(p, prevForward);
    pixel = float2(dot(p, prevRight) / (z * prevTanHalfFov * aspect), -dot(p, prevUp) / (z * prevTanHalfFov));
    pixel = (pixel * 0.5f + 0.5f) * float2(of);
    return z > 0;
}
bool previousPixel(float3 position, out float2 pixel) { return previousPlace(position, prevSize, pixel); }

float3 previousDirection(float2 pixel)
{
    float2 ndc = pixel / float2(prevSize) * 2 - 1;
    return normalize(prevForward + prevRight * (ndc.x * prevTanHalfFov * aspect) - prevUp * (ndc.y * prevTanHalfFov));
}

bool sameCamera() { return stillFrames != 0; }

// Where a point of a body was in the frame before, and a normal of it.
float3 pointBefore(float3 position, uint body)
{
    if (!(flags & 256))
        return position;
    Body b = bodies[body];
    float4 p = float4(position, 1);
    return float3(dot(b.toPrevious[0], p), dot(b.toPrevious[1], p), dot(b.toPrevious[2], p));
}
float3 normalBefore(float3 n, uint body)
{
    if (!(flags & 256))
        return n;
    Body b = bodies[body];
    float3x3 turn = float3x3(b.toPrevious[0].xyz, b.toPrevious[1].xyz, b.toPrevious[2].xyz);
    // Its cofactors turn normals, also of a body that is stretched.
    float3 turned = float3(dot(cross(turn[1], turn[2]), n), dot(cross(turn[2], turn[0]), n), dot(cross(turn[0], turn[1]), n));
    return dot(turned, turned) > 1e-20f ? normalize(turned) : n;
}

struct Past {
    float weight;     // 0: this surface was not seen
    float4 diffuse;   // w: frames in it
    float3 specular;
    float2 squares;   // mean squared brightness of the samples: diffuse, specular
};

// How far from a surface's plane its neighbours may lie. Slats and what is
// behind them are two surfaces.
float thickness(float distance_) { return 0.0007f * distance_ + 0.001f; }

void take(inout Past past, int2 q, float w, float3 position, float4 nd, float3 plane, float roughness,
          float tightness)
{
    if (w <= 0 || any(q < 0) || any(q >= int2(prevSize)))
        return;
    uint previous = 1 - parity;
    float oldRoughness;
    float4 old = surfaceAt(previous, q, oldRoughness);
    if (nd.w >= FAR_T) {
        if (old.w < FAR_T)
            return;
    } else {
        // On the same plane, facing the same way.
        float3 there = prevEye + previousDirection(q + prevJitter) * old.w;
        if (old.w >= FAR_T || abs(dot(there - position, plane)) > thickness(nd.w) ||
            dot(old.xyz, nd.xyz) < tightness)
            return;
    }
    // Another material has another shine.
    if (abs(oldRoughness - roughness) > 0.08f)
        return;
    past.weight += w;
    past.diffuse += accumDiffuse[previous][q] * w;
    past.specular += accumSpecular[previous][q].rgb * w;
    past.squares += float2(accumAlbedo[previous][q].a, accumEmission[previous][q].a) * w;
}

// The history around a place of the previous picture, of this surface only.
Past recall(float2 pixel, float3 position, float4 nd, float3 plane, float roughness, float tightness)
{
    Past past = (Past)0;
    float2 p = pixel - prevJitter;
    int2 q = int2(floor(p));
    float2 f = p - q;
    take(past, q, (1 - f.x) * (1 - f.y), position, nd, plane, roughness, tightness);
    take(past, q + int2(1, 0), f.x * (1 - f.y), position, nd, plane, roughness, tightness);
    take(past, q + int2(0, 1), (1 - f.x) * f.y, position, nd, plane, roughness, tightness);
    take(past, q + int2(1, 1), f.x * f.y, position, nd, plane, roughness, tightness);
    if (past.weight < 0.05f) {
        // Along an outline the surface may be one pixel further.
        past = (Past)0;
        int2 c = int2(floor(pixel));
        [loop] for (int i = 0; i < 9; ++i)
            take(past, c + int2(i % 3 - 1, i / 3 - 1), 1, position, nd, plane, roughness, tightness);
    }
    if (past.weight > 0.01f) {
        past.diffuse /= past.weight;
        past.specular /= past.weight;
        past.squares /= past.weight;
    } else {
        past.weight = 0;
    }
    return past;
}

// What a group's pixels and the two around them received this frame.
#define AROUND 12
groupshared float4 freshLit[AROUND * AROUND];   // w: length of the reflected ray
groupshared float4 freshShone[AROUND * AROUND]; // w: distance; below 0: outside
groupshared float3 freshNormal[AROUND * AROUND], freshPosition[AROUND * AROUND];

// The history of a light, brought to what this frame shows around the pixel as
// far as chance does not explain the difference. Where light comes seldom but
// strong (small lamps), the frame alone would not know its own noise: what the
// history knows of it counts too.
// Less so while what is lit or lights moves than for the camera alone.
#define TOLERANCE ((flags & 512) ? 1.5f : 3.0f)
float3 believed(float3 old, float oldSquare, float3 mean, float square, float count, float tolerance)
{
    float l = luminance(mean), o = luminance(old);
    float noise = sqrt(max(max(square - l * l, oldSquare - o * o), 0) / count) * tolerance + 0.002f + 0.02f * l;
    float3 away = abs(old - mean);
    return lerp(mean, old, min(1, noise / max(max(away.r, max(away.g, away.b)), 1e-6f)));
}

[numthreads(8, 8, 1)]
void cs_temporal(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint thread : SV_GroupIndex)
{
    id.y += firstRow;
    const bool resting = history != 0 && sameCamera();
    if (!resting) {
        const int2 corner = int2(id.xy - local.xy) - 2;
        [unroll] for (uint part = 0; part < 3; ++part) {
            const uint cell = thread + part * 64;
            if (cell >= AROUND * AROUND)
                break;
            int2 q = corner + int2(cell % AROUND, cell / AROUND);
            const bool inside = all(q >= 0) && all(q < int2(size));
            q = clamp(q, int2(0, 0), int2(size) - 1);
            const float4 there = surfaceAt(parity, q);
            freshLit[cell] = float4(noisyDiffuse[q].rgb, noisyEmission[q].a);
            freshShone[cell] = float4(noisySpecular[q].rgb, inside ? there.w : -1);
            freshNormal[cell] = there.xyz;
            freshPosition[cell] = camEye + primaryDirection(q + jitter) * there.w;
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (any(id.xy >= size))
        return;
    uint previous = 1 - parity;
    float roughness;
    float4 nd = surfaceAt(parity, id.xy, roughness);
    float4 d = noisyDiffuse[id.xy], sp = noisySpecular[id.xy];
    float4 al = noisyAlbedo[id.xy], em = noisyEmission[id.xy];
    if (nd.w >= FAR_T)
        roughness = 0;
    const uint body = uint(sp.a);
    sp.a = roughness;
    float2 squares;

    if (resting) {
        // The mean of all samples of this pixel.
        float4 old = accumDiffuse[previous][id.xy];
        float n = min(old.a, float(maxHistory)), k = 1.0f / (n + 1);
        squares = float2(luminance(d.rgb), luminance(sp.rgb));
        squares = lerp(float2(accumAlbedo[previous][id.xy].a, accumEmission[previous][id.xy].a), squares * squares, k);
        d.rgb = lerp(old.rgb, d.rgb, k);
        sp.rgb = lerp(accumSpecular[previous][id.xy].rgb, sp.rgb, k);
        sp.a = lerp(accumSpecular[previous][id.xy].a, roughness, 1.0f / (min(stillFrames, 255u) + 1));
        // What does not come from the light starts with the shot.
        // (Not for ever: their textures cannot hold a finer mean.)
        float ka = 1.0f / min(stillFrames + 1, 64u);
        al.rgb = lerp(accumAlbedo[previous][id.xy].rgb, al.rgb, ka);
        em.rgb = lerp(accumEmission[previous][id.xy].rgb, em.rgb, ka);
        d.a = n + 1;
    } else {
        float3 direction = primaryDirection(id.xy + jitter);
        float3 position = camEye + direction * nd.w;
        float3 plane = unfold(float2(noisyDiffuse[id.xy].a, noisyAlbedo[id.xy].a));
        float reach = 0, reaches = 0;
        float3 litMean = 0, shoneMean = 0; // of this surface only
        float litSquare = 0, shoneSquare = 0, litCount = 0;
        const uint middle = (local.y + 2) * AROUND + local.x + 2;
        [loop] for (int i = 0; i < 25; ++i) {
            const int2 o = int2(i % 5, i / 5) - 2;
            const uint cell = uint(int(middle) + o.y * AROUND + o.x);
            const float4 light = freshLit[cell], shone = freshShone[cell];
            if (shone.w < 0)
                continue;
            if (light.w > 0 && all(abs(o) < 2)) {
                reach += min(light.w, 50.0f);
                ++reaches;
            }
            if (dot(freshNormal[cell], nd.xyz) > 0.8f &&
                abs(dot(freshPosition[cell] - position, plane)) < thickness(nd.w)) {
                litMean += light.rgb;
                shoneMean += shone.rgb;
                const float l = luminance(light.rgb), h = luminance(shone.rgb);
                litSquare += l * l;
                shoneSquare += h * h;
                ++litCount;
            }
        }
        if (litCount > 0) {
            litMean /= litCount;
            shoneMean /= litCount;
            litSquare /= litCount;
            shoneSquare /= litCount;
        }
        // (Bright strays stay: taken away, small lamps would light less.)
        squares = float2(luminance(d.rgb), luminance(sp.rgb));
        squares *= squares;
        d.a = 1;

        float2 pixel;
        // All of the history is where the surface was then.
        const float3 before = pointBefore(position, body), planeBefore = normalBefore(plane, body);
        const float4 ndBefore = float4(nd.w < FAR_T ? normalBefore(nd.xyz, body) : nd.xyz, nd.w);
        if (history != 0 && previousPixel(before, pixel)) {
            Past past = recall(pixel, before, ndBefore, planeBefore, roughness, 0.8f);
            if (past.weight > 0) {
                float n = min(past.diffuse.a, float(maxHistory)), k = 1.0f / (n + 1);
                // Taken from between pixels again and again, a history blurs:
                // it may not leave what the surface shows here by much.
                if (litCount >= 3)
                    past.diffuse.rgb = believed(past.diffuse.rgb, past.squares.x, litMean, litSquare, litCount, TOLERANCE);
                d.rgb = lerp(past.diffuse.rgb, d.rgb, k);
                d.a = n + 1;
                squares.x = lerp(past.squares.x, squares.x, k);

                // A reflection moves like what is seen in it, not like the
                // surface: the smoother that is, the more so.
                float3 old = past.specular;
                float oldSquare = past.squares.y;
                float mirror = reaches > 0 ? smoothstep(0.4f, 0.15f, roughness) : 0;
                if (mirror > 0 && previousPixel(before + direction * (reach / reaches), pixel)) {
                    // Its place on the surface, as it was seen then.
                    Past seen = (Past)0;
                    float2 p = pixel - prevJitter;
                    int2 q = int2(floor(p));
                    float2 f = p - q;
                    take(seen, q, (1 - f.x) * (1 - f.y), before, ndBefore, planeBefore, roughness, 0.95f);
                    take(seen, q + int2(1, 0), f.x * (1 - f.y), before, ndBefore, planeBefore, roughness, 0.95f);
                    take(seen, q + int2(0, 1), (1 - f.x) * f.y, before, ndBefore, planeBefore, roughness, 0.95f);
                    take(seen, q + int2(1, 1), f.x * f.y, before, ndBefore, planeBefore, roughness, 0.95f);
                    if (seen.weight > 0.01f) {
                        old = lerp(old, seen.specular / seen.weight, mirror);
                        oldSquare = lerp(oldSquare, seen.squares.y / seen.weight, mirror);
                    }
                }
                // What moves in it, or lights it, moved away from the history.
                if ((flags & 512) && litCount >= 3)
                    old = believed(old, oldSquare, shoneMean, shoneSquare, litCount, TOLERANCE);
                float ks = max(k, lerp(0.12f, 0.05f, saturate(roughness * 2)));
                // Shine is for the eye that saw it. From elsewhere it is another,
                // the sooner the narrower it is; and what the picture had
                // gathered counts for no more than it is worth now, or the shine
                // of the place before would stay in the finished picture.
                const float turned = length(direction - normalize(before - prevEye)) /
                                     max(roughness * roughness, 0.02f);
                const float other = 1 - exp(-turned * turned * 2);
                ks = max(ks, other);
                d.a = min(d.a, 1 / max(other, 1e-3f));
                sp.rgb = lerp(old, sp.rgb, ks);
                squares.y = lerp(oldSquare, squares.y, ks);
            }
        }
    }
    accumDiffuse[parity][id.xy] = d;
    accumSpecular[parity][id.xy] = sp;
    accumAlbedo[parity][id.xy] = float4(al.rgb, squares.x);
    accumEmission[parity][id.xy] = float4(em.rgb, squares.y);
}

// ---------------------------------------------------------------- filter

// How far the means of a pixel's light may still be off (variance of the mean).
float2 uncertainty(int2 q, float n)
{
    float l = luminance(accumDiffuse[parity][q].rgb), s = luminance(accumSpecular[parity][q].rgb);
    float2 v = max(float2(accumAlbedo[parity][q].a, accumEmission[parity][q].a) - float2(l * l, s * s), 0);
    // While the view moves, reflections hold fewer frames than the rest.
    return v / float2(max(n, 1), max(sameCamera() ? n : min(n, 12.0f), 1));
}

// One à-trous step along the surface. A neighbour counts if its light differs
// by no more than the noise explains, so the filter fades out by itself as the
// picture converges. Textures are never filtered. w of its pictures: variance.
// A group takes 8x8 pixels that lie stepSize apart: they share their neighbours,
// so that each is loaded about once instead of nine times.
#define SHARED 10
groupshared float4 sharedLit[SHARED * SHARED], sharedShone[SHARED * SHARED], sharedSurface[SHARED * SHARED];
groupshared float sharedRough[SHARED * SHARED];

[numthreads(8, 8, 1)]
void cs_filter(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint thread : SV_GroupIndex)
{
    const int2 corner = int2((group.xy / stepSize * 8) * stepSize + group.xy % stepSize) + int2(0, firstRow);
    [unroll] for (uint part = 0; part < 2; ++part) {
        const uint cell = thread + part * 64;
        if (cell >= SHARED * SHARED)
            break;
        int2 q = corner + (int2(cell % SHARED, cell / SHARED) - 1) * int(stepSize);
        const bool inside = all(q >= 0) && all(q < int2(size));
        q = clamp(q, int2(0, 0), int2(size) - 1);
        float rough_;
        const float4 there = surfaceAt(parity, q, rough_);
        sharedSurface[cell] = inside ? there : float4(0, 0, 0, -1);
        sharedRough[cell] = rough_;
        if (filterFrom == 0) {
            float4 light = accumDiffuse[parity][q];
            float2 v = uncertainty(q, light.a);
            sharedLit[cell] = float4(light.rgb, v.x);
            sharedShone[cell] = float4(accumSpecular[parity][q].rgb, v.y);
        } else {
            sharedLit[cell] = filterDiffuse[filterFrom - 1][q];
            sharedShone[cell] = filterSpecular[filterFrom - 1][q];
        }
    }
    GroupMemoryBarrierWithGroupSync();

    const uint2 id = uint2(corner) + local.xy * stepSize;
    if (any(id >= size))
        return;
    const uint middle = (local.y + 1) * SHARED + local.x + 1;
    float4 nd = sharedSurface[middle];
    if (nd.w >= FAR_T) { // nothing is lit here
        filterDiffuse[filterTo - 1][id] = 0;
        filterSpecular[filterTo - 1][id] = 0;
        return;
    }
    float4 lit[9], shone[9], surface[9];
    float rough[9];
    float2 variance = 0;
    float total = 0;
    [unroll] for (int i = 0; i < 9; ++i) {
        int2 o = int2(i % 3 - 1, i / 3 - 1);
        const uint cell = uint(int(middle) + o.y * SHARED + o.x);
        surface[i] = sharedSurface[cell];
        rough[i] = sharedRough[cell];
        lit[i] = sharedLit[cell];
        shone[i] = sharedShone[cell];
        float w = surface[i].w >= 0 ? (o.x == 0 ? 2 : 1) * (o.y == 0 ? 2 : 1) : 0;
        variance += float2(lit[i].w, shone[i].w) * w;
        total += w;
    }
    variance /= total;
    float n = accumDiffuse[parity][id].a;
    if (filterFrom == 0 && n < 4) {
        // Too new to know its own noise: that of the surface around it.
        float2 mean = 0, square = 0;
        float count = 0;
        [loop] for (int k = 0; k < 25; ++k) {
            int2 q = clamp(int2(id) + int2(k % 5 - 2, k / 5 - 2), int2(0, 0), int2(size) - 1);
            float4 other = surfaceAt(parity, q);
            float w = saturate(dot(nd.xyz, other.xyz) * 4 - 3) * exp(-abs(nd.w - other.w) / (0.02f * nd.w + 0.01f));
            float2 l = float2(luminance(accumDiffuse[parity][q].rgb), luminance(accumSpecular[parity][q].rgb));
            mean += l * w;
            square += l * l * w;
            count += w;
        }
        mean /= max(count, 1e-4f);
        variance = max(variance, max(square / max(count, 1e-4f) - mean * mean, 0));
        lit[4].w = max(lit[4].w, variance.x);
        shone[4].w = max(shone[4].w, variance.y);
    }

    float3 plane = unfold(float2(noisyDiffuse[id].a, noisyAlbedo[id].a));
    // Distance from that plane along each neighbour's ray, from few products.
    float2 perPixel = 2 * tanHalfFov / size.y;
    float3 acrossRay = camRight * perPixel.x, downRay = -camUp * perPixel.y;
    float3 ray = camForward + acrossRay * (id.x + jitter.x - 0.5f * size.x) + downRay * (id.y + jitter.y - 0.5f * size.y);
    float3 facingPlane = float3(dot(ray, plane), dot(acrossRay, plane), dot(downRay, plane));
    float2 offCentre = float2(id + jitter - 0.5f * float2(size)) * perPixel;
    float level = facingPlane.x * rsqrt(1 + dot(offCentre, offCentre)) * nd.w;
    float thin = 1 / thickness(nd.w);
    float roughness = rough[4];
    // How wide a reflection is smeared here, in pixels.
    float hit = max(noisyEmission[id].a, 0.3f);
    float lobe = roughness >= 0.5f ? 1000
                                   : 1.0f + roughness * roughness * hit / (nd.w + hit) * size.y / (2 * tanHalfFov);
    float facing = lerp(256.0f, 32.0f, saturate(roughness * 2));
    float2 allowed = 3.5f * sqrt(variance) + 1e-3f;
    float tellD = 1 / allowed.x, tellS = 1 / allowed.y;
    float spreadS = 0.5f * stepSize * stepSize / (lobe * lobe);
    float centreD = luminance(lit[4].rgb), centreS = luminance(shone[4].rgb);
    float4 sumD = lit[4], sumS = shone[4];
    float wD = 1, wS = 1;
    [unroll] for (int j = 0; j < 9; ++j) {
        if (j == 4)
            continue;
        float4 other = surface[j];
        if (other.w < 0 || other.w >= FAR_T)
            continue;
        float2 o = float2(j % 3 - 1, j / 3 - 1);
        float2 off = offCentre + o * stepSize * perPixel;
        float there = (facingPlane.x + dot(facingPlane.yz, o) * stepSize) * rsqrt(1 + dot(off, off)) * other.w;
        float apart = abs(there - level) * thin;
        float turned = 1 - saturate(dot(nd.xyz, other.xyz));
        float shape = (o.x == 0 || o.y == 0) ? 0.5f : 0.25f;
        float kd = shape * exp(-(apart + 48 * turned + abs(luminance(lit[j].rgb) - centreD) * tellD));
        float ks = shape * exp(-(apart + facing * turned + abs(luminance(shone[j].rgb) - centreS) * tellS +
                                 dot(o, o) * spreadS + abs(rough[j] - roughness) * 12));
        sumD += float4(lit[j].rgb * kd, lit[j].w * kd * kd);
        wD += kd;
        sumS += float4(shone[j].rgb * ks, shone[j].w * ks * ks);
        wS += ks;
    }
    filterDiffuse[filterTo - 1][id] = float4(sumD.rgb / wD, sumD.w / (wD * wD));
    filterSpecular[filterTo - 1][id] = float4(sumS.rgb / wS, sumS.w / (wS * wS));
}

// ---------------------------------------------------------------- lens

// Radius in pixels of the picture of the disc a point at this distance spreads to.
float blurRadius(float distance_)
{
    if (aperture <= 0)
        return 0;
    return 0.25f * aperture * abs(distance_ - focus) / max(distance_, 0.01f) / (tanHalfFov * focus) * outSize.y;
}

static const float MAX_BLUR = 28;

// The filtered light put together, before the lens.
[numthreads(8, 8, 1)]
void cs_resolve(uint3 id : SV_DispatchThreadID)
{
    id.y += firstRow;
    if (any(id.xy >= size))
        return;
    float3 d, s;
    if (filterTo == 0) {
        d = accumDiffuse[parity][id.xy].rgb;
        s = accumSpecular[parity][id.xy].rgb;
    } else {
        d = filterDiffuse[filterTo - 1][id.xy].rgb;
        s = filterSpecular[filterTo - 1][id.xy].rgb;
    }
    // An upscaler makes its picture of what each frame saw where it looked.
    float3 c = upscaled() ? d * noisyAlbedo[id.xy].rgb + s + noisyEmission[id.xy].rgb
                          : d * accumAlbedo[parity][id.xy].rgb + s + accumEmission[parity][id.xy].rgb;
    float z = distanceAt(parity, id.xy) * dot(primaryDirection(id.xy + 0.5f), camForward);
    resolvedTexture[id.xy] = float4(c, min(blurRadius(z), MAX_BLUR * outSize.y / 1080.0f));
}

// ---------------------------------------------------------------- outlines

float3 compress(float3 c) { return c / (1 + luminance(c)); }
float3 expand(float3 c) { return c / max(1 - luminance(c), 1e-3f); }

// The picture before, between its pixels (Catmull-Rom: it stays sharp).
float4 steadyAt(float2 pixel)
{
    float2 p = pixel - 0.5f;
    int2 q = int2(floor(p));
    float2 f = p - q;
    float2 w[4];
    w[0] = f * (-0.5f + f * (1 - 0.5f * f));
    w[1] = 1 + f * f * (-2.5f + 1.5f * f);
    w[2] = f * (0.5f + f * (2 - 1.5f * f));
    w[3] = f * f * (-0.5f + 0.5f * f);
    float4 sum = 0;
    [unroll] for (int y = 0; y < 4; ++y)
        [unroll] for (int x = 0; x < 4; ++x) {
            float4 c = steady[1 - parity][clamp(q + int2(x, y) - 1, int2(0, 0), int2(outSize) - 1)];
            sum += float4(compress(c.rgb), c.w) * w[x].x * w[y].y;
        }
    return max(sum, 0);
}

// Each frame looks at another place inside the pixels; together they draw
// smooth outlines, also while the view moves. (Of fewer traced pixels than the
// picture has it makes a softer one: while an upscaler is not at hand.)
[numthreads(8, 8, 1)]
void cs_antialias(uint3 id : SV_DispatchThreadID)
{
    id.y += firstRow;
    if (any(id.xy >= outSize))
        return;
    const float2 place = (id.xy + 0.5f) * float2(size) / float2(outSize);
    const int2 traced = tracedAt(id.xy + 0.5f);
    float4 centre = resolvedTexture[traced];
    if (history == 0) {
        steady[parity][id.xy] = centre;
        return;
    }
    if (sameCamera() && !upscaled()) {
        // The light behind it is a mean already, and settles.
        float4 old = steady[1 - parity][id.xy];
        steady[parity][id.xy] = float4(expand(lerp(compress(old.rgb), compress(centre.rgb), 0.12f)),
                                       lerp(old.w, centre.w, 0.12f));
        return;
    }
    float3 mean = 0, square = 0, sum = 0;
    float total = 0, nearest = FAR_T, blur = 0, rough = 1, near_ = 0;
    uint body = 0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            int2 q = clamp(traced + int2(x, y), int2(0, 0), int2(size) - 1);
            float4 r = resolvedTexture[q];
            float3 c = compress(r.rgb);
            mean += c / 9;
            square += c * c / 9;
            float2 o = traced + int2(x, y) + jitter - place;
            float w = exp(-2.3f * dot(o, o));
            float2 fine = o * float2(outSize) / float2(size);
            near_ = max(near_, exp(-2.3f * dot(fine, fine)));
            sum += c * w;
            blur += r.w * w;
            total += w;
            const uint4 seen = normalDepth[parity][q];
            if (distanceOf(seen) < nearest) {
                nearest = distanceOf(seen);
                rough = roughnessOf(seen);
                body = uint(noisySpecular[q].a);
            }
        }
    }
    float4 now = float4(sum, blur) / total;
    // Outlines move with what is in front.
    float2 pixel;
    const float3 front = pointBefore(camEye + outputDirection(id.xy + 0.5f) * nearest, body);
    if (previousPlace(front, outSize, pixel) && all(pixel >= 0) && all(pixel < float2(outSize))) {
        float4 old = steadyAt(pixel);
        // What was in front there then: the same surface has the same picture
        // but for its reflections, also of gaps too thin for every frame.
        float before = FAR_T;
        [unroll] for (int j = 0; j < 9; ++j) {
            int2 q = clamp(int2(pixel * float2(prevSize) / float2(outSize)) + int2(j % 3 - 1, j / 3 - 1), int2(0, 0),
                           int2(prevSize) - 1);
            before = min(before, distanceAt(1 - parity, q));
        }
        const float expected = distance(front, prevEye);
        const float same = nearest < FAR_T && !(flags & 512) ? saturate(2 - abs(before - expected) / (LOOSE * expected)) : 0;
        const float dull = saturate((rough - DULL) * 8);
        float3 deviation = sqrt(max(square - mean * mean, 0)) * 1.25f + 0.002f + ROOM * same * dull;
        float3 offset = old.rgb - mean, ratio = abs(offset) / deviation;
        old.rgb = mean + offset / max(max(ratio.x, max(ratio.y, ratio.z)), 1);
        // A sample far from this pixel says little about it.
        now = lerp(old, now, 0.1f * (upscaled() ? max(near_, 0.1f) : 1));
    }
    steady[parity][id.xy] = float4(expand(max(now.rgb, 0)), now.w);
}

// ---------------------------------------------------------------- external denoiser

// This frame's samples as they are, and what is known of the surfaces.
// stepSize 1: only what an upscaler asks for.
#define guideAlbedo filterDiffuse[0] // free until the filter runs
[numthreads(8, 8, 1)]
void cs_guides(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= size))
        return;
    float4 nd = surfaceAt(parity, id.xy), albedo = noisyAlbedo[id.xy], emission = noisyEmission[id.xy];
    float4 specular = noisySpecular[id.xy];
    float3 direction = primaryDirection(id.xy + jitter);
    float z = nd.w * dot(direction, camForward);
    float2 pixel;
    bool seen = previousPlace(pointBefore(camEye + direction * nd.w, uint(specular.a)), size, pixel);
    guideMotion[id.xy] = seen && history != 0 && !sameCamera() ? pixel - (id.xy + jitter) : float2(0, 0);
    if (stepSize) {
        guideDepth[id.xy] = nd.w >= FAR_T ? 0 : NEAR / max(z, NEAR);
        return;
    }
    resolvedTexture[id.xy] = float4(noisyDiffuse[id.xy].rgb * albedo.rgb + specular.rgb + emission.rgb,
                                    min(blurRadius(z), MAX_BLUR * outSize.y / 1080.0f));
    // The picture on a screen is texture too.
    guideAlbedo[id.xy] = float4(saturate(albedo.rgb + compress(emission.rgb)), 1);
    guideNormal[id.xy] = float4(nd.xyz, nd.w >= FAR_T ? 0 : roughnessAt(parity, id.xy));
    guideDepth[id.xy] = z;
    guideHit[id.xy] = nd.w >= FAR_T ? 65504.0f : emission.a;
}

// Its picture, with the blur of the lens beside it again. stepSize 1: on the
// way over to our own, which comes closer to the truth once the camera rests.
[numthreads(8, 8, 1)]
void cs_reconstructed(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= outSize))
        return;
    float3 c = reconstructed[id.xy].rgb;
    const int2 traced = tracedAt(id.xy + 0.5f);
    float4 own = resolvedTexture[traced];
    c = any(isnan(c)) ? float3(0, 0, 0) : max(c, 0);
    if (stepSize)
        c = lerp(c, own.rgb, saturate((stillFrames - RESTS) / float(SETTLED - RESTS)));
    steady[parity][id.xy] = float4(c, own.w);
}

[numthreads(8, 8, 1)]
void cs_glow_down(uint3 id : SV_DispatchThreadID)
{
    uint2 small = (outSize + 3) / 4;
    if (any(id.xy >= small))
        return;
    float3 sum = 0;
    [unroll] for (uint y = 0; y < 4; ++y)
        [unroll] for (uint x = 0; x < 4; ++x)
            sum += min(steady[parity][min(id.xy * 4 + uint2(x, y), outSize - 1)].rgb, 12.0f) / 16;
    glow[0][id.xy] = float4(sum, 1);
}

// One direction of a Gaussian: stepSize 0 across, 1 down; filterFrom and
// filterTo name the glow textures; the wide one is made of the narrow one.
[numthreads(8, 8, 1)]
void cs_glow_blur(uint3 id : SV_DispatchThreadID)
{
    int2 small = int2((outSize + 3) / 4);
    if (any(int2(id.xy) >= small))
        return;
    float sigma = (filterTo == 3 || filterFrom == 2 ? 0.045f : 0.009f) * small.y;
    int reach = int(ceil(sigma * 2.5f));
    int2 along = stepSize == 0 ? int2(1, 0) : int2(0, 1);
    float3 sum = 0;
    float total = 0;
    [loop] for (int k = -reach; k <= reach; ++k) {
        float w = exp(-0.5f * k * k / (sigma * sigma));
        sum += glow[filterFrom][clamp(int2(id.xy) + along * k, int2(0, 0), small - 1)].rgb * w;
        total += w;
    }
    glow[filterTo][id.xy] = float4(sum / total, 1);
}

float3 glowAt(uint which, float2 pixel)
{
    int2 last = int2((outSize + 3) / 4) - 1;
    float2 p = pixel / 4 - 0.5f;
    int2 q = int2(floor(p));
    float2 f = p - q;
    float3 a = glow[which][clamp(q, int2(0, 0), last)].rgb, b = glow[which][clamp(q + int2(1, 0), int2(0, 0), last)].rgb;
    float3 c = glow[which][clamp(q + int2(0, 1), int2(0, 0), last)].rgb, d = glow[which][clamp(q + 1, int2(0, 0), last)].rgb;
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Depth of field by gathering: a neighbour counts where its own disc reaches
// this pixel, and what lies behind never spreads over what is sharp before it.
[numthreads(8, 8, 1)]
void cs_lens(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= outSize))
        return;
    float4 centre = steady[parity][id.xy];
    float depth = distanceAt(parity, tracedAt(id.xy + 0.5f));
    float3 color = centre.rgb;
    float reach = MAX_BLUR * outSize.y / 1080.0f;
    if (aperture > 0) {
        // Is anything near here out of focus?
        float most = centre.w;
        [unroll] for (uint k = 0; k < 8; ++k) {
            float a = k * 0.78539816f;
            int2 q = clamp(int2(id.xy) + int2(float2(cos(a), sin(a)) * reach * 0.6f), int2(0, 0), int2(outSize) - 1);
            most = max(most, steady[parity][q].w);
        }
        if (most > 0.6f) {
            float total = 1;
            float turn = frac(52.9829189f * frac(dot(float2(id.xy), float2(0.06711056f, 0.00583715f)))) * 2 * PI;
            float span = min(most + 1, reach);
            uint taps = uint(clamp(span * span * 0.5f, 8.0f, 44.0f)); // a small disc needs few
            [loop] for (uint i = 0; i < taps; ++i) {
                float r = sqrt((i + 0.5f) / taps) * span, a = turn + i * 2.39996323f;
                int2 q = int2(id.xy) + int2(round(float2(cos(a), sin(a)) * r));
                if (any(q < 0) || any(q >= int2(outSize)))
                    continue;
                float4 tap = steady[parity][q];
                float disc = tap.w;
                if (distanceAt(parity, tracedAt(q + 0.5f)) > depth * 1.01f)
                    disc = min(disc, centre.w * 2);
                float m = smoothstep(r - 0.5f, r + 0.5f, disc);
                color += lerp(color / total, tap.rgb, m);
                total += 1;
            }
            color /= total;
        }
    }
    // The glow a real lens gives lamps and screens.
    color = color * 0.92f + glowAt(2, id.xy + 0.5f) * 0.045f + glowAt(3, id.xy + 0.5f) * 0.035f;
    lensTexture[id.xy] = float4(color, 1);
}

// ---------------------------------------------------------------- live cards

// Is there set geometry along the ray before distance t?
bool setBefore(float3 origin, float3 direction, float t)
{
    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = direction;
    ray.TMin = 0.0005f;
    ray.TMax = t - 0.001f;
    RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;
    query.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, ray);
    query.Proceed();
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

// How far inside its own outline a point of a card is: 0 inside, 1 where all
// around it is empty. The frame's own border is no outline (clamped).
float cardEdge(uint i, float2 uv)
{
    float2 step_ = 0.03f / float2(cards[i].width, cards[i].height);
    float around = 0;
    [loop] for (uint k = 0; k < 12; ++k) {
        float a = k * 2.39996323f, r = sqrt((k + 0.5f) / 12);
        around += cardColor(i, saturate(uv + float2(cos(a), sin(a)) * r * step_)).a / 12;
    }
    return saturate((1 - around) * 1.6f);
}

// Whether a cone of rays, so wide a unit away, can meet a card: by its sphere.
bool nearCards(float3 origin, float3 direction, float wide)
{
    [loop] for (uint i = 0; i < cardCount; ++i) {
        const float3 to = cards[i].center - origin;
        const float along = dot(to, direction), far_ = length(to);
        const float radius = 0.5f * length(float2(cards[i].width, cards[i].height));
        if (cards[i].material < 0 && along > -radius &&
            far_ * far_ - along * along < (radius + far_ * wide) * (radius + far_ * wide))
            return true;
    }
    return false;
}

// The cards a ray sees before any geometry, back to front: premultiplied
// colour and coverage.
// `behind` is the set around the pixel, blurred; its w says it is there.
// `lens`: leave out the screens that are blurred.
float4 cardsAlong(float3 origin, float3 direction, float4 behind, bool lens)
{
    float4 sum = 0;
    uint used = 0;
    [loop] for (uint pass_ = 0; pass_ < cardCount; ++pass_) {
        float farthest = -1;
        uint pick = 0;
        float2 pickUv = 0;
        [loop] for (uint i = 0; i < cardCount; ++i) {
            float2 uv;
            float t = hitCard(cards[i], origin, direction, uv);
            if (lens && !cards[i].castsShadow && blurRadius(dot(cards[i].center - camEye, camForward)) > 1)
                continue;
            if (!(used & (1u << i)) && t > farthest) {
                farthest = t;
                pick = i;
                pickUv = uv;
            }
        }
        if (farthest < 0)
            break;
        used |= 1u << pick;
        float4 c = cardColor(pick, pickUv);
        if (c.a > 0.004f && !setBefore(origin, direction, farthest))
        {
            if (behind.w > 0 && cards[pick].lightWrap > 0) {
                float wrap = cardEdge(pick, pickUv) * cards[pick].lightWrap;
                c.rgb = lerp(c.rgb, 1 - (1 - c.rgb) * (1 - behind.rgb), wrap);
            }
            sum = float4(c.rgb * c.a, c.a) + sum * (1 - c.a);
        }
    }
    return sum;
}

// How much light passes the cards along a segment.
float cardTransmission(float3 origin, float3 direction, float maxT)
{
    float through = 1;
    [loop] for (uint i = 0; i < cardCount; ++i) {
        if (!cards[i].castsShadow)
            continue;
        float2 uv;
        float t = hitCard(cards[i], origin, direction, uv);
        if (t > 0 && t < maxT)
            through *= 1 - cardColor(i, uv).a;
    }
    return through;
}

// The share of a surface's direct light that the cards take away. Stable from
// frame to frame: fixed points over each light, turned by the pixel.
float cardShadow(float3 position, float3 n, uint2 pixel)
{
    const uint taps = 8;
    float turn = frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f)))) * 2 * PI;
    float3 from = position + n * 0.002f;
    float lit = dot(environment, float3(1, 1, 1)), blocked = 0;
    [loop] for (uint i = 0; i < lightCount; ++i) {
        Light light = lights[i];
        float3 l = light.position - position;
        float distance2 = max(dot(l, l), 0.01f);
        l = normalize(l);
        float nl = dot(n, l);
        if (nl <= 0)
            continue;
        float cone = 1;
        if (light.cosOuter > -0.999f)
            cone = smoothstep(light.cosOuter, lerp(light.cosOuter, 1.0f, 0.35f), dot(-l, light.direction));
        cone *= profileShare(light, -l);
        float e = luminance(light.color) * light.intensity * cone * nl / distance2;
        if (e <= 0)
            continue;
        // Does any card come near the way to the source?
        const float3 way = light.position - from;
        const float far2 = max(dot(way, way), 1e-6f);
        bool near_ = false;
        [loop] for (uint c = 0; c < cardCount && !near_; ++c) {
            if (!cards[c].castsShadow)
                continue;
            const float3 to = cards[c].center - from;
            const float half_ = 0.5f * length(float2(cards[c].width, cards[c].height));
            const float along = saturate(dot(to, way) / far2);
            // The rays to the source's outline are that much wider there.
            const float wide = half_ + light.radius * saturate(along + (half_ + light.radius) / sqrt(far2));
            const float3 off = to - way * along;
            near_ = dot(off, off) < wide * wide * 1.02f;
        }
        if (!near_) {
            lit += e;
            continue;
        }
        float3 t, b;
        basis(l, t, b);
        float cover = 0;
        float3 through = 0;
        [loop] for (uint k = 0; k < taps; ++k) {
            float r = sqrt((k + 0.5f) / taps) * light.radius, a = turn + k * 2.39996323f;
            float3 to = light.position + (t * cos(a) + b * sin(a)) * r - from;
            float length_ = length(to);
            float blockedHere = 1 - cardTransmission(from, to / length_, length_);
            cover += blockedHere / taps;
        }
        // Light the set already keeps away casts no second shadow.
        if (cover > 0 && !setBefore(from, normalize(light.position - from), length(light.position - from)))
            blocked += e * cover;
        lit += e;
    }
    return blocked / max(lit, 1e-4f);
}

// ---------------------------------------------------------------- composite

// Fitted ACES (Narkowicz), linear in and out.
float3 tonemap(float3 x)
{
    x *= exposure;
    return saturate((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f));
}

// The light that shows as this colour: tonemap() the other way round, up to what a
// white screen gives (the brightest colours are many times the light).
float3 untonemap(float3 v)
{
    v = clamp(v, 0, 0.8f);
    float3 a = 2.51f - 2.43f * v, b = 0.03f - 0.59f * v;
    return (sqrt(b * b + 4 * a * 0.14f * v) - b) / (2 * a) / max(exposure, 1e-4f);
}

// The set's own picture at a pixel, tone mapped, with the pictures on its surfaces.
float3 setColor(uint2 q)
{
    float3 color = tonemap(lensTexture[q].rgb);
    return (flags & 64) ? color + livePixel(q) : color;
}

// How much a surface is closed in by a presenter standing against it: a desk
// top or a floor just in front of the picture's opaque parts.
float contactShadow(float3 position, float3 n)
{
    float closed = 0;
    if (n.y < 0.5f)
        return 0;
    [loop] for (uint i = 0; i < cardCount; ++i) {
        Card card = cards[i];
        if (card.contactShadow <= 0 || !card.hasTexture)
            continue;
        float3 normal = cross(card.right, float3(0, 1, 0));
        float3 offset = position - card.center;
        float distance_ = abs(dot(offset, normal));
        if (distance_ > 0.75f)
            continue;
        float covered = 0;
        [loop] for (uint k = 0; k < 9; ++k) {
            // A little above the surface, spread wider the farther it is.
            float x = dot(offset, card.right) + (int(k % 3) - 1) * (0.03f + distance_ * 0.35f);
            float y = offset.y + 0.03f + (k / 3) * (0.04f + distance_ * 0.15f);
            float2 uv = float2(x / card.width + 0.5f, 0.5f - y / card.height);
            if (all(uv >= 0) && all(uv <= 1))
                covered += cardColor(i, uv).a / 9;
        }
        float near_ = 1 - saturate((distance_ - 0.2f) / 0.55f);
        closed = max(closed, covered * near_ * card.contactShadow);
    }
    return closed;
}

// The surface a pixel of an upscaled picture shows, and the traced pixel around
// `traced` that saw the same one.
float4 finer(float3 direction, inout int2 traced)
{
    Surface s;
    float4 nd = float4(0, 0, 0, FAR_T);
    if (trace(camEye, direction, 2 * tanHalfFov / outSize.y, s))
        nd = float4(s.normal, s.t);
    const int2 middle = traced;
    float best = 1e9f;
    [loop] for (int i = 0; i < 9; ++i) {
        // The middle one first: it stays where others are no better.
        const int k = (i + 4) % 9;
        const int2 q = clamp(middle + int2(k % 3 - 1, k / 3 - 1), int2(0, 0), int2(size) - 1);
        const float4 other = surfaceAt(parity, q);
        const float apart = min(abs(other.w - nd.w) / (0.02f * nd.w), 4) + 2 * (1 - saturate(dot(other.xyz, nd.xyz)));
        if (apart < best - 0.1f) {
            best = apart;
            traced = q;
        }
    }
    return nd;
}

// How much of a ray the cards leave free before distance t.
float pastCards(float3 origin, float3 direction, float t)
{
    float through = 1;
    [loop] for (uint i = 0; i < cardCount; ++i) {
        float2 uv;
        float at = hitCard(cards[i], origin, direction, uv);
        if (at > 0 && at < t)
            through *= 1 - cardColor(i, uv).a;
    }
    return through;
}

// Which picture a surface mirrors, by some rays of its lobe: where in the picture
// they end on average, how far apart, and how many of them do.
Live mirroredBy(uint2 pixel, Surface s, float3 direction, uint taps)
{
    Live live = (Live)0;
    live.card = -1;
    const float a = s.roughness * s.roughness;
    // Turned by the pixel: else all rays pass the picture's edge at once.
    const float turn = frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f))));
    const float3 origin = s.position + s.geometricNormal * 0.002f;
    float3 t, b;
    basis(s.normal, t, b);
    float2 mean = 0, square = 0;
    float hits = 0, far_ = 0;
    [loop] for (uint k = 0; k < taps; ++k) {
        float u = (k + turn) / taps, phi = k * 2.39996323f + turn * 2 * PI;
        float cosTheta = sqrt((1 - u) / (1 + (a * a - 1) * u)), sinTheta = sqrt(saturate(1 - cosTheta * cosTheta));
        float3 way = reflect(direction, normalize(t * (sinTheta * cos(phi)) + b * (sinTheta * sin(phi)) + s.normal * cosTheta));
        float2 uv;
        float to, density;
        if (dot(way, s.geometricNormal) <= 0 || !nearLive(origin, way, 0))
            continue;
        int card = hitLive(origin, way, uv, to, density);
        if (card < 0 || (live.card >= 0 && card != live.card))
            continue;
        live.card = card;
        mean += uv;
        square += uv * uv;
        far_ += to;
        live.wide += to * a * density;
        ++hits;
    }
    if (live.card < 0)
        return live;
    live.uv = mean / hits;
    live.distance_ = far_ / hits;
    float2 apart = sqrt(max(square / hits - live.uv * live.uv, 0));
    // As far as the rays lie apart, and what is between them.
    live.wide = max(live.wide / (hits * sqrt(hits)), apart);
    live.cover = hits / taps;
    // Fading out where the tracing of reflections ends.
    live.mirrored = max(shine(s.f0, s.roughness, saturate(dot(s.normal, -direction))) *
                            saturate((REFLECTS - s.roughness) / 0.15f), 0.002f);
    return live;
}

// The light of the picture that the surface at a pixel mirrors. With its
// neighbours of the same surface: each has sent its rays another way.
float3 mirroredLight(uint2 pixel, float3 position, float3 n, float3 direction, float distance_, float roughness)
{
    float3 sum = 0;
    float total = 0, hits = 0, far_ = 0;
    [loop] for (int k = 0; k < 9; ++k) {
        int2 q = int2(pixel) + int2(k % 3, k / 3) - 1;
        if (any(q < 0) || any(q >= int2(outSize)))
            continue;
        Live live = liveAt(q);
        if (k != 4) {
            int2 traced = tracedAt(q + 0.5f);
            if (abs(distanceAt(parity, traced) - distance_) > 0.03f * distance_ ||
                abs(accumSpecular[parity][traced].a - roughness) > 0.1f)
                continue;
        }
        if (live.card >= 0 && !any(live.mirrored > 0))
            continue; // the screen itself
        ++total;
        if (live.card < 0)
            continue;
        ++hits;
        far_ += live.distance_;
        // Reflections are longer than they are wide: two places along them.
        const bool upright = live.wide.y > live.wide.x;
        const float along = max(live.wide.x, live.wide.y), across = max(min(live.wide.x, live.wide.y) * 2, along * 0.8f);
        const float2 aside = (upright ? float2(0, 1) : float2(1, 0)) * (0.8f * along);
        sum += (untonemap(softColor(live.card, saturate(live.uv + aside), across)) +
                untonemap(softColor(live.card, saturate(live.uv - aside), across))) * live.mirrored * (0.5f * live.cover);
    }
    if (hits == 0)
        return 0;
    // The cards that stand before it.
    float3 mirrored = reflect(direction, n), t, b;
    basis(mirrored, t, b);
    float free = 0;
    const float turn = frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f)))) * 2 * PI;
    [loop] for (uint m = 0; m < 5; ++m) {
        float r = sqrt(m / 5.0f) * roughness * 0.12f, a = m * 2.39996323f + turn;
        free += pastCards(position + n * 0.002f, normalize(mirrored + (t * cos(a) + b * sin(a)) * r), far_ / hits) / 5;
    }
    return sum * (free / total);
}

// The soft copies: the first level from the picture itself, each other from the
// one before. stepSize: the card, filterTo: the level.
[numthreads(8, 8, 1)]
void cs_live_soft(uint3 id : SV_DispatchThreadID)
{
    const uint edge = uint(SOFT_SIZE) >> filterTo;
    if (any(id.xy >= edge))
        return;
    float3 sum = 0;
    if (filterTo == 0) {
        [unroll] for (uint n = 0; n < 64; ++n)
            sum += liveColor(stepSize, (id.xy + (float2(n % 8, n / 8) + 0.5f) / 8) / edge) / 64;
    } else {
        // A little wider than its four, for no squares to show.
        static const float weight[4] = {0.125f, 0.375f, 0.375f, 0.125f};
        [unroll] for (uint y = 0; y < 4; ++y)
            [unroll] for (uint x = 0; x < 4; ++x) {
                int2 q = clamp(int2(id.xy) * 2 + int2(x, y) - 1, 0, int(edge) * 2 - 1);
                sum += liveSoftLevel[filterTo - 1][uint3(q, stepSize)].rgb * weight[x] * weight[y];
            }
    }
    liveSoftLevel[filterTo][uint3(id.xy, stepSize)] = float4(sum, 1);
}

// What the camera sees of the surfaces with a live picture, and which others
// mirror them, by `stepSize` rays. Made again only when the view changes: their
// pictures then cost no rays, however often they change.
[numthreads(8, 8, 1)]
void cs_live(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= outSize))
        return;
    Live live = (Live)0;
    live.card = -1;
    const float3 direction = outputDirection(id.xy + 0.5f);
    if (nearLive(camEye, direction, 0.02f)) {
        uint count = 0;
        [loop] for (uint n = 0; n < 4; ++n) { // each at another row and column
            float2 offset = float2((n & 1) ? 0.875f : 0.375f, (n & 2) ? 0.875f : 0.375f) - ((n == 1 || n == 2) ? float2(0, 0.25f) : float2(0.25f, 0));
            float2 at;
            float t, density;
            int hit = hitLive(camEye, outputDirection(id.xy + offset), at, t, density);
            if (hit < 0 || (live.card >= 0 && hit != live.card))
                continue;
            live.card = hit;
            live.uv += at;
            live.distance_ += t;
            ++count;
        }
        live.uv /= max(count, 1);
        live.distance_ /= max(count, 1);
        live.cover = count / 4.0f;
    }
    Surface s;
    if (live.card < 0 && (flags & 2) && trace(camEye, direction, 2 * tanHalfFov / outSize.y, s) && s.roughness < REFLECTS)
        live = mirroredBy(id.xy, s, direction, stepSize);
    liveSurface[id.xy] = pack(live);
}

// The pictures on surfaces at a pixel, through the lens: a neighbour counts where
// its own disc reaches this pixel (as in cs_lens).
float3 liveLight(uint2 pixel, float3 direction, float distance_)
{
    // The widest disc of the surfaces: at the near or the far end of their box.
    float widest = 0, farthest = 0;
    [loop] for (uint i = 0; i < cardCount; ++i) {
        if (cards[i].material < 0)
            continue;
        float middle = dot(cards[i].center - camEye, camForward), half_ = dot(cards[i].right, abs(camForward));
        farthest = max(farthest, middle + half_);
        widest = max(widest, max(blurRadius(max(middle - half_, 0.05f)), blurRadius(max(middle + half_, 0.05f))));
    }
    const float limit = MAX_BLUR * outSize.y / 1080.0f;
    widest = min(widest, limit);
    if (widest <= 1)
        return livePixel(pixel);
    if (!nearLive(camEye, direction, 0.02f + widest * farthest * 2 * tanHalfFov / outSize.y))
        return 0;
    const Live here = screenAt(pixel);
    const bool on = here.card >= 0;
    // The disc of what is at this pixel itself.
    const float along = dot(direction, camForward);
    const float own = blurRadius(distance_ * along);
    const float reach = on ? min(widest, max(blurRadius(here.distance_ * along) * 1.2f, 1)) : widest;
    const float turn = frac(52.9829189f * frac(dot(float2(pixel), float2(0.06711056f, 0.00583715f)))) * 2 * PI;
    const uint taps = uint(clamp(reach * reach * 0.6f, 12.0f, 40.0f));
    float3 sum = 0;
    float total = 0;
    [loop] for (uint k = 0; k < taps; ++k) {
        float r = sqrt((k + 0.5f) / taps) * reach, a = turn + k * 2.39996323f;
        int2 q = int2(pixel) + int2(round(float2(cos(a), sin(a)) * r));
        if (any(q < 0) || any(q >= int2(outSize)))
            continue;
        Live tap = screenAt(q);
        if (tap.card < 0) {
            // What stands before the screen hides none of it from the lens.
            if (!on || distanceAt(parity, tracedAt(q + 0.5f)) > here.distance_ * 0.97f)
                total += 1;
            continue;
        }
        total += 1;
        float disc = clamp(blurRadius(tap.distance_ * along), 1, limit);
        float spread = reach * reach / (disc * disc);
        if (tap.distance_ > distance_ * 1.02f)
            disc = min(disc, own * 2);
        float m = smoothstep(r - 0.5f, r + 0.5f, disc);
        if (m > 0)
            sum += liveColor(tap.card, tap.uv) * (tap.cover * m * spread);
    }
    return total > 0 ? sum / total : 0;
}

[numthreads(8, 8, 1)]
void cs_composite(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= outSize))
        return;
    float3 direction = outputDirection(id.xy + 0.5f);
    int2 traced = tracedAt(id.xy + 0.5f); // the traced pixel that tells of this one
    float4 nd = surfaceAt(parity, traced);
    // Where its ray went, not the middle of the pixel: else the point is as
    // often under a flat surface as on it, and sees nothing of the cards.
    float3 position = camEye + primaryDirection(traced + jitter) * nd.w;
    if (any(size != outSize) && (cardCount || (flags & 8))) {
        nd = finer(direction, traced);
        position = camEye + direction * nd.w;
    }
    bool surface = cardCount && nd.w < FAR_T;
    float3 light = lensTexture[id.xy].rgb;
    if (surface) {
        // The share of the light that reflects off the surface keeps more.
        float3 s = accumSpecular[parity][traced].rgb, e = accumEmission[parity][traced].rgb;
        float3 d = accumDiffuse[parity][traced].rgb * accumAlbedo[parity][traced].rgb;
        float shadow = (flags & 128) ? cardShadow(position, nd.xyz, id.xy) : 0;
        float contact = contactShadow(position, nd.xyz);
        float3 left = d * ((1 - 0.85f * shadow) * (1 - 0.85f * contact)) +
                      s * ((1 - 0.5f * shadow) * (1 - 0.7f * contact)) + e;
        light *= saturate((left + 1e-4f) / (d + s + e + 1e-4f));
    }
    float roughness = accumSpecular[parity][traced].a;
    if ((flags & 64) && nd.w < FAR_T && roughness < REFLECTS)
        light += mirroredLight(id.xy, position, nd.xyz, direction, nd.w, roughness);
    float3 color = tonemap(light);
    if (flags & 64)
        color += liveLight(id.xy, direction, nd.w);

    // A presenter's picture is already exposed: cards are added after the tone
    // mapping, as they are. Their reflection on glossy surfaces first.
    const float3 mirrored = reflect(direction, nd.xyz);
    if (surface && roughness < 0.35f && nearCards(position, mirrored, roughness * 0.13f)) {
        float3 t, b;
        basis(mirrored, t, b);
        float4 seen = 0;
        // Turned by the pixel: else as many copies of a card show as there are rays.
        const float turn = frac(52.9829189f * frac(dot(float2(id.xy), float2(0.06711056f, 0.00583715f))));
        const uint taps = 12;
        [loop] for (uint k = 0; k < taps; ++k) {
            float r = sqrt((k + turn) / taps) * roughness * 0.12f, a = k * 2.39996323f + turn * 2 * PI;
            float3 origin = position + nd.xyz * 0.002f, way = normalize(mirrored + (t * cos(a) + b * sin(a)) * r);
            seen += cardsAlong(origin, way, 0, false) / taps;
        }
        float f = fresnel(0.04f, saturate(dot(nd.xyz, -direction))).x * saturate((0.35f - roughness) / 0.2f);
        color = color * (1 - f * seen.a) + f * seen.rgb;
    }

    // Then the cards themselves, unjittered, the farthest first.
    if (cardCount) {
        // The set around the pixel, for the light that wraps a presenter.
        float4 behind = 0;
        [loop] for (uint i = 0; i < cardCount; ++i) {
            float2 uv;
            if (cards[i].lightWrap > 0 && hitCard(cards[i], camEye, direction, uv) > 0 &&
                cardColor(i, uv).a > 0.004f && cardEdge(i, uv) > 0.01f) {
                float3 around = 0;
                [loop] for (uint k = 0; k < 16; ++k) {
                    float a = k * 2.39996323f, r = sqrt((k + 0.5f) / 16) * 0.025f * outSize.y;
                    int2 q = clamp(int2(id.xy) + int2(float2(cos(a), sin(a)) * r), int2(0, 0), int2(outSize) - 1);
                    around += setColor(q) / 16;
                }
                behind = float4(around, 1);
                break;
            }
        }
        // A screen out of focus is blurred as the set around it. A presenter
        // never is: people are what the camera is on.
        [loop] for (uint j = 0; j < cardCount; ++j) {
            if (cards[j].castsShadow || cards[j].material >= 0)
                continue;
            float z = dot(cards[j].center - camEye, camForward);
            float radius = min(blurRadius(z), MAX_BLUR * outSize.y / 1080.0f);
            if (z <= 0 || radius <= 1)
                continue;
            float turn = frac(52.9829189f * frac(dot(float2(id.xy), float2(0.06711056f, 0.00583715f)))) * 2 * PI;
            float4 c = 0;
            const uint taps = 24;
            [loop] for (uint k = 0; k < taps; ++k) {
                float r = sqrt((k + 0.5f) / taps) * radius, a = turn + k * 2.39996323f;
                float2 at = id.xy + 0.5f + float2(cos(a), sin(a)) * r;
                float2 uv;
                float t = hitCard(cards[j], camEye, outputDirection(at), uv);
                int2 q = clamp(int2(at), int2(0, 0), int2(outSize) - 1);
                if (t < 0 || distanceAt(parity, tracedAt(q + 0.5f)) < t - 0.01f || nd.w < t - 0.5f)
                    continue;
                float4 one = cardColor(j, uv);
                c += float4(one.rgb * one.a, one.a) / taps;
            }
            color = color * (1 - c.a) + c.rgb;
        }
        // 2x2 samples smooth the outline of the others and the edge of
        // whatever stands in front of them.
        float3 sum = 0;
        [unroll] for (int n = 0; n < 4; ++n) {
            float2 offset = float2((n & 1) ? 0.75f : 0.25f, (n & 2) ? 0.75f : 0.25f);
            float4 c = cardsAlong(camEye, outputDirection(id.xy + offset), behind, true);
            sum += color * (1 - c.a) + c.rgb;
        }
        color = sum * 0.25f;
    }
    float alpha = 1;
    if ((flags & 8) && nd.w >= FAR_T) {
        // Only the cards cover what no geometry does.
        float4 c = cardsAlong(camEye, direction, 0, false);
        alpha = c.a;
        color = c.rgb;
    }
    if (flags & 4) {
        color = saturate(color);
        color = select(color <= 0.0031308f, color * 12.92f, 1.055f * pow(color, 1 / 2.4f) - 0.055f);
    }
    outputTexture[id.xy] = float4(color, alpha);
}
