// The G-buffer pixel shader of a textured doll section. It is not compiled by itself, as the name does not end in .ps.hlsl. Each variant, doll.g.<maps>[.clip].ps.hlsl, defines the macros below then includes this file:
//   DOLL_NORMAL_MAP 1 - perturbs the normal with the tangent space normal map in tx_dollNormal
//   DOLL_SRMF_MAP 1   - takes the gloss and the metalness from the SRMF map in tx_dollSRMF
//   DOLL_ALPHA_CLIP 1 - discards the pixels whose colour map alpha is under DOLL_ALPHA_CLIP_THRESHOLD, for alpha tested cards such as eyelashes
//   DOLL_HAIR_TANGENT 1 - hair shading: reads the strand direction from the map in tx_dollHairTangent and writes it, in world space, to the y of the depth target, so the final pass lights
//                         the pixel with the anisotropic sheen of hair. See hair.api.hlsl. Optional, 0 if not defined, so the variants without it do not define it
// Every variant turns the normal of a back face to the viewer. Only two sided sections (IDollHouse.SetSectionTwoSided) draw back faces, as the others are culled, so one sided sections are unchanged and no variant is needed for it
// The colour map in tx_dollColour is always sampled. The variant is chosen per section on the CPU, by Rococo::Dolls::Texturing::GetSectionPixelShader in rococo.dolls.texturing.cpp,
// so a section without a normal map never samples one or builds a tangent frame, and a section without an SRMF map never samples one. Sections without maps use g.object.ps as before.
// Like g.object.ps it writes all four G-buffer targets.

#include "mplat.api.hlsl"
#include "hair.api.hlsl"

#ifndef DOLL_EYE
#define DOLL_EYE 0
#endif

#ifndef DOLL_HAIR_BRAID_RELIEF
#define DOLL_HAIR_BRAID_RELIEF 0
#endif

#ifndef DOLL_HAIR_TANGENT
#define DOLL_HAIR_TANGENT 0
#endif

#ifndef DOLL_HAIR_COLOUR_SCALES
#define DOLL_HAIR_COLOUR_SCALES 0
#endif

#if DOLL_HAIR_COLOUR_SCALES
#include "hair.scales.api.hlsl"
#endif

#ifndef DOLL_NORMAL_MAP
#error "Define DOLL_NORMAL_MAP as 0 or 1 before including doll.g.api.hlsl"
#endif

#ifndef DOLL_SRMF_MAP
#error "Define DOLL_SRMF_MAP as 0 or 1 before including doll.g.api.hlsl"
#endif

#ifndef DOLL_ALPHA_CLIP
#error "Define DOLL_ALPHA_CLIP as 0 or 1 before including doll.g.api.hlsl"
#endif

// Colour map alpha under this is discarded by the alpha clipped variants
static const float DOLL_ALPHA_CLIP_THRESHOLD = 0.5f;

// Written to the w of the position target by skin sections, and read by g.final_pass.ps. Below 1, so it is not an emissive value
static const float DOLL_SKIN_POSITION_W = 0.5f;

// Written to the w of the position target by the eyeball sections (doll.g.cn.eye.ps), and read by g.final_pass.ps, which lights them as a wet cornea
static const float DOLL_EYE_POSITION_W = 0.875f;

#if DOLL_EYE
// Where the lids meet the eyeball, as the z of the unit direction from the centre of the eyeball to the surface point, in the doll's model space (+z up).
// A sphere keeps its surface when the eye turns, so these heights stay at the lids as she looks about. Measured on MarySue's bind pose:
// the upper lid margin is near 0.17 and the lower lid margin near -0.50 over the middle of the eye
static const float EYE_UPPER_LID_HEIGHT = 0.17f;
static const float EYE_UPPER_SHADOW_SPAN = 0.12f;    // the upper lid shadow fades to nothing this far below the upper lid margin, in height units
static const float EYE_UPPER_SHADOW_STRENGTH = 0.18f; // fraction of the light taken away at the upper lid margin by the soft shadow band
static const float EYE_CONTACT_SPAN = 0.04f;         // the contact darkening of the lid margins reaches this far onto the eyeball, in height units
static const float EYE_CONTACT_STRENGTH = 0.08f;     // fraction of the light taken away at either lid margin by the contact darkening
static const float EYE_LOWER_LID_HEIGHT = -0.47f;
static const float EYE_TEAR_HALF_WIDTH = 0.045f;     // half width of the tear line strip, in height units, about 0.6 mm on a 12.5 mm eyeball
static const float EYE_CORNER_FADE_START = 0.55f;    // |y| of the direction from the centre, beyond which the tear line fades towards the corners
static const float EYE_CORNER_FADE_END = 0.85f;

// The soft shadow of the upper lid and lashes, with contact darkening at both lid margins. 0 is unshadowed, 1 black
float GetEyeLidShadow(float height)
{
    float belowUpper = EYE_UPPER_LID_HEIGHT - height;
    float band = 1.0f - smoothstep(0.0f, EYE_UPPER_SHADOW_SPAN, belowUpper);
    float upperContact = 1.0f - smoothstep(0.0f, EYE_CONTACT_SPAN, abs(belowUpper));
    float lowerContact = 1.0f - smoothstep(0.0f, EYE_CONTACT_SPAN, abs(height - EYE_LOWER_LID_HEIGHT));
    return saturate(band * EYE_UPPER_SHADOW_STRENGTH + max(upperContact, lowerContact) * EYE_CONTACT_STRENGTH);
}

// The eyeball texture is dull outside the iris. The eyeball UV is centred on the pupil, and the sclera starts outside the dark ring around the iris.
// The radii below are in the texture, so measuring them with the remapped UV keeps the brightening at the edge of the resized iris
static const float2 EYE_TEXTURE_CENTRE = float2(0.5f, 0.5f); // UV of the centre of the pupil and iris
static const float EYE_IRIS_UV_SCALE = 1.12f;    // dimensionless: scales the pupil and iris about the centre, dividing their visible size by this value. 1 leaves the texture as it is
static const float EYE_IRIS_SCALED_TEXTURE_RADIUS = 0.20f; // texture UV radius within which the pupil, iris and inner sclera are scaled uniformly
static const float EYE_SCLERA_UNSCALED_RADIUS = 0.32f;     // mesh UV radius where the outer sclera returns to its original coordinates, keeping it away from the redder texture border
static const float EYE_SCLERA_START = 0.135f;    // UV radius where the sclera brightening begins, outside the iris fibres
static const float EYE_SCLERA_FULL = 0.180f;     // UV radius where the sclera is fully brightened
static const float EYE_SCLERA_GAIN = 1.8f;       // multiplies the linear sclera colour, keeping its veins, to separate the white of the eye from the iris
static const float EYE_SCLERA_MAX = 0.75f;       // largest linear albedo, below pure white

// The tear line (meniscus) along the lower lid margin: 1 in the middle of the strip, 0 outside it and towards the corners of the eye
float GetEyeTearLine(float height, float sideways)
{
    float strip = 1.0f - smoothstep(EYE_TEAR_HALF_WIDTH * 0.5f, EYE_TEAR_HALF_WIDTH, abs(height - EYE_LOWER_LID_HEIGHT));
    float corner = 1.0f - smoothstep(EYE_CORNER_FADE_START, EYE_CORNER_FADE_END, abs(sideways));
    return strip * corner;
}
#endif

// Gloss sets how sharp the specular highlight and the reflection of the environment are, and the Fresnel term how strong, see g.final_pass.ps. This scales the gloss that comes from the SRMF map.
// At 0.5, a surface with Unreal's default specular of 0.5 and a roughness of 0.5 has a gloss of 0.125, close to the 0.1 that untextured doll sections have.
static const float DOLL_SRMF_GLOSS_SCALE = 0.5f;

// The gloss of the variants without an SRMF map. It is about what the SRMF variants give for typical skin (0.125 for specular 0.5 and roughness 0.5),
// so a section looks much the same with or without its SRMF map. Higher is smoother: a tighter, brighter highlight and a sharper reflection of the environment
static const float DOLL_DEFAULT_GLOSS = 0.15f;

// Scales the metalness from the B channel of the SRMF map, which goes to the G-buffer. Metalness tints the reflection with the colour map and removes the diffuse light.
// Skin, teeth and eyes are not metal, so the channel should be black. If the B channel turns out not to be metalness, and the doll looks dark with coloured reflections, set this to 0
static const float DOLL_SRMF_METALNESS_SCALE = 1.0f;

#if DOLL_NORMAL_MAP
float3 GetDollBumpedWorldNormal(ObjectPixelVertex p, float3 N, float2 uv)
{
    // Rebuild z from xy, so two channel BC5 maps (B = 0) work as well as RGB maps
    float3 tn;
    tn.xy = tx_dollNormal.Sample(normalSampler, uv).xy * 2.0f - 1.0f;
    tn.z = sqrt(saturate(1.0f - dot(tn.xy, tn.xy)));
    // tn.y = -tn.y; // uncomment if the bumps look lit from the wrong side (an OpenGL convention map). Unreal maps are DirectX convention, as for the material normal maps

    // ObjectVertex has no tangents, so the frame comes from the screen space derivatives of the position and uv, as for material normal maps, see GetBumpedWorldNormal in mplat.api.hlsl
    float3x3 TBN = CotangentFrame(N, p.worldPosition, uv);
    return normalize(mul(tn, TBN));
}
#endif

#if DOLL_HAIR_TANGENT
// The world space direction of the strand at the pixel, from root to tip, at right angles to N. The map holds the direction in the tangent space of the card, whose U and V axes come from
// the screen space derivatives, as for normal maps. The strands of the card atlas run along V, from the root at low V, so the direction is turned to point along +V, whatever sign the map uses
float3 GetDollStrandTangent(ObjectPixelVertex p, float3 N, float2 uv)
{
    float3 tn = tx_dollHairTangent.Sample(matSampler, uv).xyz * 2.0f - 1.0f;
    float3x3 TBN = CotangentFrame(N, p.worldPosition, uv);
    float3 alongV = TBN[1];

    float3 t = mul(tn, TBN);
#if DOLL_HAIR_BRAID_RELIEF
    // Braids store the strand slope over the relief in blue, so the direction keeps its component along the surface normal
    t = dot(t, alongV) < 0.0f ? -t : t;
#else
    t -= N * dot(t, N);
    t = dot(t, alongV) < 0.0f ? -t : t;
#endif

    float3 fallback = alongV - N * dot(alongV, N);
    t = dot(t, t) > 1.0e-8f ? t : fallback;
    return t * rsqrt(max(dot(t, t), 1.0e-12f));
}
#endif

GBufferOutput main(ObjectPixelVertex p, bool isFrontFace : SV_IsFrontFace)
{
    // A translucent doll (IBody.SetTransparency) drops a dithered fraction of its pixels, so what is inside or behind it, such as its bones, shows through
    ClipScreenDoor(p.position);

    float2 uv = p.uv_and_gloss.xy;
#if DOLL_EYE
    // Shrink the pupil and iris together, then spread the outer sclera back to its original texture coordinates without reaching further towards the border
    {
        float2 eyeOffset = uv - EYE_TEXTURE_CENTRE;
        float eyeMeshRadius = length(eyeOffset);
        float eyeInnerRadius = EYE_IRIS_SCALED_TEXTURE_RADIUS / EYE_IRIS_UV_SCALE;
        if (eyeMeshRadius <= eyeInnerRadius)
        {
            uv = EYE_TEXTURE_CENTRE + eyeOffset * EYE_IRIS_UV_SCALE;
        }
        else if (eyeMeshRadius < EYE_SCLERA_UNSCALED_RADIUS)
        {
            float eyeOuterT = (eyeMeshRadius - eyeInnerRadius) / (EYE_SCLERA_UNSCALED_RADIUS - eyeInnerRadius);
            float eyeSampleRadius = lerp(EYE_IRIS_SCALED_TEXTURE_RADIUS, EYE_SCLERA_UNSCALED_RADIUS, eyeOuterT);
            uv = EYE_TEXTURE_CENTRE + eyeOffset * (eyeSampleRadius / eyeMeshRadius);
        }
    }
#endif
#if DOLL_HAIR_COLOUR_SCALES
    // The colour map holds the main colour scale and the third colour blend, see hair.scales.api.hlsl
    HairScaleSample hairScales = SampleHairScales(uv);
    float4 texel = float4(0.0f, 0.0f, 0.0f, hairScales.coverage);
#else
    float4 texel = tx_dollColour.Sample(matSampler, uv);
#endif

#if DOLL_ALPHA_CLIP
    clip(texel.w - DOLL_ALPHA_CLIP_THRESHOLD);
#endif

    float3 N = normalize(p.worldNormal.xyz);

    // A back face of a two sided section, such as the far side of a hair card, is lit as if it faced the viewer. The normal map frame is built from the turned normal
    N = isFrontFace ? N : -N;

#if DOLL_EYE
    // The wet cornea is smooth over the iris, so the eye does not sample its normal map
    float3 normal = N;
#elif DOLL_NORMAL_MAP
    float3 normal = GetDollBumpedWorldNormal(p, N, uv);
#else
    float3 normal = N;
#endif

#if DOLL_SRMF_MAP
    // SRMF: R = specular, G = roughness, B = metallic, A = the fourth channel. Specular times smoothness drives the gloss. The fourth channel is the fuzz mask and is not used
    float4 srmf = tx_dollSRMF.Sample(matSampler, uv);
    float gloss = saturate(DOLL_SRMF_GLOSS_SCALE * srmf.x * (1.0f - srmf.y));
    float metalness = saturate(DOLL_SRMF_METALNESS_SCALE * srmf.z);
#else
    float gloss = DOLL_DEFAULT_GLOSS;
    float metalness = 0.0f;
#endif

    GBufferOutput output;
#if DOLL_HAIR_COLOUR_SCALES
    // Per strand shade is in the alpha of the normal map, and the ambient occlusion in the alpha of the SRMF map
    float hairShade = tx_dollNormal.Sample(normalSampler, uv).w * 1.25f;
    output.colour = float4(ComposeHairScaleColour(hairScales, hairShade, srmf.w), gloss);
#else
    output.colour = float4(texel.xyz, gloss);
#endif
    output.normal = float4(normal, metalness);
#if DOLL_EYE
    // The smooth cornea keeps the catchlight coherent. The radial fibres of the eye normal map would break it up and spread iris-like streaks over the reflection
    {
        float eyeRadius = length(uv - EYE_TEXTURE_CENTRE);
        float sclera = smoothstep(EYE_SCLERA_START, EYE_SCLERA_FULL, eyeRadius);
        output.colour.xyz = lerp(output.colour.xyz, min(output.colour.xyz * EYE_SCLERA_GAIN, max(output.colour.xyz, EYE_SCLERA_MAX.xxx)), sclera);
    }
#endif
#if DOLL_HAIR_TANGENT
    // The y of the depth target carries the strand direction instead of a material occlusion, see hair.api.hlsl
#if DOLL_HAIR_BRAID_RELIEF
    output.depth = float4(p.position.w, EncodeBraidHairTangent(GetDollStrandTangent(p, N, uv)), 0.0f, 0.0f);
#else
    output.depth = float4(p.position.w, EncodeHairTangent(GetDollStrandTangent(p, N, uv)), 0.0f, 0.0f);
#endif
#else
    output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
#endif

#if DOLL_EYE
    // The tear line mask goes to normal.w, which is metalness for other pixels. The eyeball is not metal, and the final pass reads it only for eye pixels
    {
        // The up and left of the doll in the world, from the instance matrix, which takes model space (+z up, +y left) to the world.
        // So the lids stay put when the doll turns or falls, though not when the head nods on the neck
        float3 worldNormal = N * rsqrt(max(dot(N, N), 1.0e-8f));
        float3 up = mul((float3x3) instance.modelToWorldMatrix, float3(0.0f, 0.0f, 1.0f));
        float3 left = mul((float3x3) instance.modelToWorldMatrix, float3(0.0f, 1.0f, 0.0f));
        up *= rsqrt(max(dot(up, up), 1.0e-8f));
        left *= rsqrt(max(dot(left, left), 1.0e-8f));
        float height = dot(worldNormal, up);
        float sideways = dot(worldNormal, left);
        output.normal.w = GetEyeTearLine(height, sideways);
        output.depth.y = GetEyeLidShadow(height);
    }
#endif

#if DOLL_EYE
    // An eyeball section, marked for the cornea shading of the final pass
    output.position = float4(p.worldPosition.xyz, instance.emissive > 0.0f ? 1.0f + instance.emissive : DOLL_EYE_POSITION_W);
#elif DOLL_SRMF_MAP && !DOLL_HAIR_TANGENT && !DOLL_HAIR_COLOUR_SCALES
    // Doll sections with an SRMF map that are not hair are skin. The w of the position target marks non-emissive skin with DOLL_SKIN_POSITION_W.
    // SRMF alpha is the fuzz mask (MetaHuman SRMF: Specular, Roughness, Metallic, Fuzz), not cavity or ambient occlusion, so it is not used to darken the skin.
    output.position = float4(p.worldPosition.xyz, instance.emissive > 0.0f ? 1.0f + instance.emissive : DOLL_SKIN_POSITION_W);
    if (instance.emissive <= 0.0f)
    {
        // Marked skin stores the SRMF roughness in colour.w and the SRMF specular in depth.y, separately. The final pass reads depth.y only as skin specular for these pixels.
        // Skin is dielectric. An emissive instance keeps the ordinary gloss, metalness and shading.
        output.colour.w = saturate(srmf.y);
        output.depth.y = saturate(srmf.x);
        output.normal.w = 0.0f;
    }
#else
    // The w of the position target is 1 + the emissive of the instance, see g.final_pass.ps
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
#endif
    return output;
}
