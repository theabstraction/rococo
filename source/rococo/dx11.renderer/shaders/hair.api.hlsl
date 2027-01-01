#ifndef HAIR_API_HLSL
#define HAIR_API_HLSL

// Hair shading in the G-buffer renderer: the doll hair pixel shaders (doll.g.*.hair.ps, see DOLL_HAIR_TANGENT in doll.g.api.hlsl) write the world space direction of the strand,
// from root to tip, into the y of the depth target, and g.final_pass.ps lights those pixels with an anisotropic Kajiya-Kay sheen instead of the round highlight of other surfaces.
//
// The y of the depth target (R32G32_FLOAT) is otherwise the occlusion of a material's ORM map, 0 to 1, see CreateDynamicDepthTargetObject in dx11.texture.manager.cpp.
// A hair pixel stores HAIR_TANGENT_BASE + 2048 ix + iy instead, with ix and iy the 11 bit octahedral code of the strand direction. Every such value is an integer under 2^24,
// so a 32 bit float holds it exactly, and every one is at least HAIR_TANGENT_BASE, so it cannot be mistaken for an occlusion. Hair pixels have no material occlusion.
// This keeps the G-buffer layout as it is: no new target and no new channel. It assumes, as the final pass does for the rest of the G-buffer, one G-buffer texel per lit pixel,
// and the final pass reads it with Load, so the code is never filtered

static const float HAIR_TANGENT_BASE = 2.0f;
static const float HAIR_TANGENT_FLAG = 1.5f; // a y at or above this is a hair pixel
static const float HAIR_TANGENT_STEPS = 2047.0f;

// Offset added to the encoded strand tangent for braided buns and ponytails so g.final_pass.ps can distinguish braids from hair cards
// without abusing gloss/roughness. Max card code is 2 + 2047*2048 + 2047 = 4,194,305; with this offset the max braid code is 8,388,611 < 2^24 (exact in float32)
static const float HAIR_BRAID_OFFSET = 4194306.0f;
static const float HAIR_BRAID_FLAG = 4194305.5f;
// Second offset marks braid fibres, so the final pass can tighten their white lobe without changing card hair or braided cards
static const float HAIR_FIBRE_OFFSET = 8388612.0f;
static const float HAIR_FIBRE_FLAG = 8388611.5f;

float2 HairSignNotZero(float2 v)
{
    return float2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
}

// The y of the depth target for a hair pixel whose strand runs along the unit vector t
float EncodeHairTangent(float3 t)
{
    float l1 = max(abs(t.x) + abs(t.y) + abs(t.z), 1.0e-6f);
    float2 e = t.xy / l1;
    if (t.z < 0.0f)
    {
        e = (float2(1.0f, 1.0f) - abs(e.yx)) * HairSignNotZero(e);
    }

    float2 q = round(saturate(e * 0.5f + 0.5f) * HAIR_TANGENT_STEPS);
    return HAIR_TANGENT_BASE + q.x * 2048.0f + q.y;
}

float EncodeBraidHairTangent(float3 t)
{
    return EncodeHairTangent(t) + HAIR_BRAID_OFFSET;
}

float EncodeFibreHairTangent(float3 t)
{
    return EncodeHairTangent(t) + HAIR_FIBRE_OFFSET;
}

bool IsFibreHairPixel(float depthY)
{
    return depthY >= HAIR_FIBRE_FLAG;
}

bool IsHairPixel(float depthY)
{
    return depthY >= HAIR_TANGENT_FLAG;
}

bool IsBraidHairPixel(float depthY)
{
    return depthY >= HAIR_BRAID_FLAG;
}

// The unit strand direction of a hair pixel, from the y of its depth target. The division by 2048 is exact, so the code comes back as it was written
float3 DecodeHairTangent(float depthY)
{
    float adjusted = depthY;
    if (depthY >= HAIR_FIBRE_FLAG)
    {
        adjusted = depthY - HAIR_FIBRE_OFFSET;
    }
    else if (depthY >= HAIR_BRAID_FLAG)
    {
        adjusted = depthY - HAIR_BRAID_OFFSET;
    }
    float code = adjusted - HAIR_TANGENT_BASE;
    float ix = floor(code / 2048.0f);
    float iy = code - ix * 2048.0f;
    float2 e = float2(ix, iy) * (2.0f / HAIR_TANGENT_STEPS) - 1.0f;

    float3 t = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (t.z < 0.0f)
    {
        t.xy = (float2(1.0f, 1.0f) - abs(t.yx)) * HairSignNotZero(t.xy);
    }

    return t * rsqrt(max(dot(t, t), 1.0e-12f));
}

// Kajiya-Kay strand highlight: sin(T, H)^exponent, faded out as H turns to the root end of the strand
float GetStrandHighlight(float3 T, float3 H, float exponent)
{
    float TdotH = dot(T, H);
    float sinTH = sqrt(saturate(1.0f - TdotH * TdotH));
    float fade = smoothstep(-1.0f, 0.0f, TdotH);
    // pow as exp2 and log2 of a value kept positive, so fxc sees no pow of a value it cannot prove is positive
    return fade * exp2(exponent * log2(max(sinTH, 1.0e-4f)));
}

// The sheen of one light on a hair pixel, the dual lobe model of Scheuermann (ATI, 2004), before the light colour, its cone and the fog.
//   T         unit strand direction, root to tip, in world space
//   N         unit normal of the card, turned to the viewer
//   incident  unit direction from the eye to the pixel
//   Ldir      unit direction from the light to the pixel
//   albedo    the hair colour, which tints the second lobe
//   sheen     x = strength, y = shift, z = exponent, see LightingSettings::hairSheen* in rococo.renderer.types.h
//   primaryTint  scales the first lobe, 1 for hair cards
// The first lobe, the light reflected off the surface of the strand, is white and sharp, with its tangent tilted by +shift along the normal, which moves the highlight towards the root.
// The second, the light that enters the strand and leaves after one internal reflection, is tinted by the albedo, half as strong, four times as broad, and shifted the other way by 1.5 x shift
float3 GetHairSheen(float3 T, float3 N, float3 incident, float3 Ldir, float3 albedo, float3 sheen, float3 primaryTint)
{
    float3 H = normalize(-Ldir - incident);
    float3 T1 = normalize(T + sheen.y * N);
    float3 T2 = normalize(T - 1.5f * sheen.y * N);

    float primary = GetStrandHighlight(T1, H, sheen.z);
    float secondary = GetStrandHighlight(T2, H, 0.25f * sheen.z);

    // A wrapped N.L, so the sheen fades across the card rather than stopping at its silhouette, and is dark on the side away from the light
    float wrap = saturate((0.5f - dot(N, Ldir)) / 1.5f);
    // Small stable sparkle on the coloured lobe, from the strand direction, so neighbouring fibres glint differently
    float sparkle = frac(sin(dot(T, float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
    secondary *= lerp(0.82f, 1.22f, sparkle);

    return sheen.x * wrap * (primary * primaryTint + 0.5f * secondary * albedo);
}

// The colour of the hair with its brightest channel at 1, so reflections take the hue of the hair without taking its darkness
float3 GetFibreHairHue(float3 albedo)
{
    float peak = max(albedo.r, max(albedo.g, albedo.b));
    return peak > 1.0e-5f ? saturate(albedo / peak) : float3(1.0f, 1.0f, 1.0f);
}

// The sheen of braid fibre pixels only. A warm, narrow-to-medium band with soft edges, broken into glints per fibre, and a coloured secondary lobe
float3 GetFibreHairSheen(float3 T, float3 N, float3 incident, float3 Ldir, float3 albedo, float3 sheen, float glint)
{
    float3 H = normalize(-Ldir - incident);
    float3 T1 = normalize(T + sheen.y * N);        // Full normal shift, so the band bends with the curved bundle
    float3 T2 = normalize(T - 1.5f * sheen.y * N);

    float a = dot(T1, H);
    float b = dot(T2, H);
    float sin1 = sqrt(saturate(1.0f - a * a));
    float sin2 = sqrt(saturate(1.0f - b * b));
    float primary = exp2(5.0f * sheen.z * log2(max(sin1, 1.0e-4f)));
    float secondary = exp2(sheen.z * log2(max(sin2, 1.0e-4f)));

    float wrap = saturate((0.5f - dot(N, Ldir)) / 1.5f);
    // Small stable sparkle on the coloured lobe
    float sparkle = frac(sin(dot(T, float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
    secondary *= lerp(0.82f, 1.22f, sparkle);

    float3 primaryTint = lerp(float3(1.0f, 1.0f, 1.0f), GetFibreHairHue(albedo), 0.80f); // Mostly the hair hue, so the band stays warm and never goes white
    return sheen.x * wrap * (1.0f * primary * primaryTint * glint + 0.25f * secondary * albedo); // Peak about 0.20 with the default sheen strength 0.2, down from 0.30
}

#endif
