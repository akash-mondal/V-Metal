// gtav - native renderer: raster shadows for the game's unshadowed local lights (lamps, vehicle
// headlights). Drawn into the light target's alpha just before the light's own draw, which then
// blends src * dst alpha + dst: the light's colour times this visibility. The maps (R16F, distance
// / range from the light, the nearest caster; 1.0 where nothing is) come from raytrace.mm
// (RenderLightShadows): a spot's frustum over the whole texture, or a point light's six cube faces
// in a 3x2 grid. The views' bases must match raytrace.mm's Basis().

struct LsPush {
    float4 Inv0, Inv1, Inv2, Inv3;  // clip -> world relative to the camera (row vectors)
    float4 Light;                   // xyz the light relative to the camera, w its range
    float4 Spot;                    // xyz a spot's direction, w tan(half angle)
    uint Depth;                     // the scene depth's descriptor (as the light shaders' s12)
    uint Shadow;                    // the light's map's descriptor
    uint Size;                      // the target's pixels: width | height << 16
    uint Flags;                     // 0-3 debug, 4 cube, 8-15 the filter radius (texels x 16), 16-31 sampler
    float4 Misc;                    // x 1 / face size, y near, z strength (fade), w unused
};

[[vk::push_constant]] ConstantBuffer<LsPush> g_Ls;
Texture2D<float4> g_Textures[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space3);

void Basis(float3 f, out float3 r, out float3 u) {
    float3 a = abs(f.z) < 0.9 ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
    r = normalize(cross(a, f));
    u = cross(f, r);
}

static const float2 kPoisson[12] = {
    float2(-0.326, -0.406), float2(-0.840, -0.074), float2(-0.696, 0.457), float2(-0.203, 0.621),
    float2(0.962, -0.195), float2(0.473, -0.480), float2(0.519, 0.767), float2(0.185, -0.893),
    float2(0.507, 0.064), float2(0.896, 0.412), float2(-0.322, -0.933), float2(-0.792, -0.598)};

float4 PSLightShadow(float4 position : SV_Position) : SV_Target {
    const float2 size = float2(g_Ls.Size & 0xFFFF, g_Ls.Size >> 16);
    const float2 uv = position.xy / size;
    Texture2D<float4> depth_tex = g_Textures[g_Ls.Depth];
    uint dw, dh;
    depth_tex.GetDimensions(dw, dh);
    const float d = depth_tex.Load(int3(min(int2(uv * float2(dw, dh)), int2(dw, dh) - 1), 0)).x;
    const float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
    const float4 w = clip.x * g_Ls.Inv0 + clip.y * g_Ls.Inv1 + clip.z * g_Ls.Inv2 + clip.w * g_Ls.Inv3;
    const float3 rel = w.xyz / w.w;  // relative to the camera
    // (the surface's normal from its neighbours, facing the camera)
    float3 n = cross(ddy(rel), ddx(rel));
    n *= rsqrt(max(dot(n, n), 1e-20));
    if (dot(n, rel) > 0.0) n = -n;
    const uint debug = g_Ls.Flags & 15;
    const float range = g_Ls.Light.w;
    float3 p = rel - g_Ls.Light.xyz;
    float dist = length(p);
    if (debug == 2) return float4(0.0, 0.0, 0.0, frac(dist));
    if (!(dist < range) || !(dist > 1e-3) || d <= 0.0 || d >= 1.0) return float4(0.0, 0.0, 0.0, 1.0);
    // (facing away from the light: the light's own shading leaves it dark)
    const float facing = dot(n, -p) / dist;
    if (facing <= 0.0) return float4(0.0, 0.0, 0.0, 1.0);
    const bool cube = (g_Ls.Flags & 16) != 0;
    float3 f;
    uint face = 0;
    if (cube) {
        const float3 a = abs(p);
        if (a.x >= a.y && a.x >= a.z) face = p.x >= 0.0 ? 0 : 1, f = float3(sign(p.x), 0.0, 0.0);
        else if (a.y >= a.z) face = p.y >= 0.0 ? 2 : 3, f = float3(0.0, sign(p.y), 0.0);
        else face = p.z >= 0.0 ? 4 : 5, f = float3(0.0, 0.0, sign(p.z));
    } else {
        f = normalize(g_Ls.Spot.xyz);
    }
    const float t = cube ? 1.0 + 8.0 * g_Ls.Misc.x : g_Ls.Spot.w;
    float3 r, u;
    Basis(f, r, u);
    // One texel's size in the world here: the normal offset and the bias scale with it.
    const float z0 = dot(p, f);
    const float texel = 2.0 * max(z0, 0.05) * t * g_Ls.Misc.x;
    const float slope = min(sqrt(saturate(1.0 - facing * facing)) / max(facing, 0.05), 6.0);
    // (off the surface by more than the filter's reach: at a grazing light, as a headlight on the
    // road, a tap nearer the light otherwise lands on the surface itself and shimmers)
    const float radius = float((g_Ls.Flags >> 8) & 255) / 16.0;
    p += n * texel * (0.8 + radius * (0.6 + 0.25 * slope) + 0.4 * slope);
    dist = length(p);
    const float z = dot(p, f);
    if (z < g_Ls.Misc.y) return float4(0.0, 0.0, 0.0, 1.0);
    const float2 ndc = float2(dot(p, r), dot(p, u)) / (z * t);
    if (any(abs(ndc) > 1.0)) return float4(0.0, 0.0, 0.0, 1.0);
    float2 suv = ndc * float2(0.5, -0.5) + 0.5;
    if (cube) suv = (suv + float2(face % 3, face / 3)) * float2(1.0 / 3.0, 0.5);
    const float ref = (dist - (0.02 + texel * (0.6 + 0.6 * slope))) / range;
    Texture2D<float4> map = g_Textures[g_Ls.Shadow];
    SamplerState smp = g_Samplers[g_Ls.Flags >> 16];
    uint mw, mh;
    map.GetDimensions(mw, mh);
    const float2 step_uv = float2(1.0 / mw, 1.0 / mh) * radius;
    float lit = 0.0;
    [unroll] for (int k = 0; k < 12; k++) {
        const float4 g = map.GatherRed(smp, suv + kPoisson[k] * step_uv);
        lit += dot(step(ref, g), 0.25);
    }
    float vis = lit / 12.0;
    if (debug != 1) vis = lerp(1.0, vis, g_Ls.Misc.z);
    return float4(0.0, 0.0, 0.0, vis);
}
