#include "..\mplat.api.hlsl"
#include "..\shadow.api.hlsl"
#include "..\lights.api.hlsl"
#include "..\hair.api.hlsl"
#include "g.api.hlsl"
#include "g.volumetric.api.hlsl"

// normal element range is -1 to 1, so add + 1 and halve to normalize to [0,1]
float3 NormalizeSignedValues(float3 s)
{
    return 0.5f * (s + float3(1.0f, 1.0f, 1.0f));
}


// Skin pixels are marked by doll.g.api.hlsl with 0.5 in the w of the position target. Fibre hair also writes a glint there, so hair is excluded.
static const float SKIN_SCATTER_STRENGTH = 1.0f;   // 0 is the old Lambert diffuse, 1 the full pre-integrated scatter
static const float SKIN_SPEC_STRENGTH = 1.0f;      // scales both specular lobes of skin
static const float SKIN_DEFAULT_F0 = 0.028f;         // reflectance head on for MetaHuman's default specular of 0.5
static const float SKIN_MIN_F0 = 0.02f;
static const float SKIN_MAX_F0 = 0.05f;
static const float SKIN_MIN_ROUGHNESS = 0.35f;       // prevents a wet or polished highlight on skin
static const float SKIN_LOBE0_ROUGHNESS = 0.75f;     // scales the base roughness for the tighter lobe
static const float SKIN_LOBE1_ROUGHNESS = 1.30f;     // scales the base roughness for the broader lobe
static const float SKIN_LOBE0_WEIGHT = 0.85f;        // the broader lobe gets the remainder, so both together have the energy of one
static const float BUTTON_CONTACT_DIRECT_SHARE = 0.3f; // Of the button contact shadow, the share that also darkens direct light and reflections
static const float SKIN_AMBIENT_SPEC_SCALE = 0.35f;  // reduces the environment reflection of skin, further reduced by roughness
static const float SKIN_MIN_NDOTV = 0.001f;          // avoids the singularity of the visibility term at grazing angles

static const float SKIN_CURVATURE_SCALE = 0.025f;    // metres: converts inverse metres of surface curvature to a dimensionless value
static const float SKIN_CURVATURE_MAX = 0.60f;       // bounds curvature at silhouettes and sharp geometric discontinuities
static const float SKIN_SCATTER_WIDTH_MIN = 0.08f;   // half width of the scattering transition on flat skin, in NdotL units
static const float SKIN_SCATTER_WIDTH_MAX = 0.22f;   // half width on tightly curved skin such as the nose and ears, in NdotL units
static const float SKIN_TINT_GREEN = 0.025f;         // largest fraction of green light moved to red at the terminator
static const float SKIN_TINT_BLUE = 0.080f;          // largest fraction of blue light moved to red at the terminator
static const float3 SKIN_LUMINANCE = float3(0.2126f, 0.7152f, 0.0722f); // Rec. 709 linear luminance weights

// The reconstructed face normal excludes the normal map, whose pores would otherwise print their detail into the scatter.
// Flat skin has no added curvature; only curved features widen the scattering.
float SkinCurvature(float3 surfaceNormal, float3 worldPosition)
{
    float change = length(ddx(surfaceNormal)) + length(ddy(surfaceNormal));
    float spacing = length(ddx(worldPosition)) + length(ddy(worldPosition));
    float curvature = change / max(spacing, 1.0e-3f) * SKIN_CURVATURE_SCALE;
    return clamp(curvature / (1.0f + curvature), 0.0f, SKIN_CURVATURE_MAX);
}

// Pre-integrated skin diffuse, Penner style. Softens Lambert lighting around the terminator and moves a small amount of green and blue light to red there.
// Over NdotL from -1 to 1 the softened Lambert integrates to the same value as Lambert, and the colour shift preserves luminance at every pixel.
float3 PreintegratedSkinDiffuse(float ndotl, float curvature)
{
    float c = saturate(curvature / SKIN_CURVATURE_MAX);
    float width = lerp(SKIN_SCATTER_WIDTH_MIN, SKIN_SCATTER_WIDTH_MAX, c);

    // A quadratic transition joins the dark side and Lambert with matching slopes
    float transition = saturate((ndotl + width) / (2.0f * width));
    float softened = ndotl >= width ? ndotl : width * transition * transition;

    // The transition adds width^2 / 6 of light. Remove exactly that amount across the lit side, leaving fully lit skin unchanged.
    float litSide = saturate((ndotl - width) / (1.0f - width));
    float compensation = litSide * (1.0f - litSide);
    softened -= (width * width / 6.0f) / (1.0f - width) * 30.0f * compensation * compensation;

    // Compact band centred on the terminator, zero on fully lit skin and in deep shadow
    float band = 1.0f - smoothstep(0.0f, 1.0f, abs(ndotl) / width);
    float tint = band * lerp(0.5f, 1.0f, c);
    float movedGreen = softened * SKIN_TINT_GREEN * tint;
    float movedBlue = softened * SKIN_TINT_BLUE * tint;
    float movedRed = (movedGreen * SKIN_LUMINANCE.y + movedBlue * SKIN_LUMINANCE.z) / SKIN_LUMINANCE.x;
    float3 scattered = float3(softened + movedRed, softened - movedGreen, softened - movedBlue);
    return lerp(saturate(ndotl).xxx, scattered, SKIN_SCATTER_STRENGTH);
}

// One GGX lobe, with height-correlated Smith visibility. Returns D * G / (4 * NdotL * NdotV), before Fresnel
float SkinGGX(float roughness, float NdotH, float NdotL, float NdotV)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float d = (NdotH * NdotH) * (a2 - 1.0f) + 1.0f;
    float D = a2 / (PI * d * d);
    float visibilityL = NdotV * sqrt(NdotL * NdotL * (1.0f - a2) + a2);
    float visibilityV = NdotL * sqrt(NdotV * NdotV * (1.0f - a2) + a2);
    float visibility = 0.5f / max(visibilityL + visibilityV, 1.0e-6f);
    return D * visibility;
}

// Cook-Torrance specular of skin from its normal-mapped normal. The two lobes are a weighted average, so the mixture is normalised like a single lobe.
// The renderer leaves out the 1 / PI of Lambert diffuse, so the specular BRDF is multiplied by PI to use the same light units
float3 GetSkinSpecular(float3 N, float3 V, float3 L, float roughness, float3 skinF0, out float3 skinFresnel)
{
    float3 halfVector = V + L;
    halfVector *= rsqrt(max(dot(halfVector, halfVector), 1.0e-8f));
    float NdotL = saturate(dot(N, L));
    float NdotV = max(saturate(dot(N, V)), SKIN_MIN_NDOTV);
    float NdotH = saturate(dot(N, halfVector));
    skinFresnel = FresnelSchlick(dot(V, halfVector), skinF0);
    if (NdotL <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    float r = clamp(roughness, SKIN_MIN_ROUGHNESS, 1.0f);
    float lobe0 = SkinGGX(r * SKIN_LOBE0_ROUGHNESS, NdotH, NdotL, NdotV);
    float lobe1 = SkinGGX(min(r * SKIN_LOBE1_ROUGHNESS, 1.0f), NdotH, NdotL, NdotV);
    float dual = lobe0 * SKIN_LOBE0_WEIGHT + lobe1 * (1.0f - SKIN_LOBE0_WEIGHT);
    return dual * skinFresnel * (PI * NdotL);
}


// Eye pixels are marked by doll.g.cn.eye.ps with DOLL_EYE_POSITION_W in the w of the position target. They store the lid shadow in depth.y and the tear line mask in normal.w
static const float EYE_CORNEA_F0 = 0.025f;            // reflectance of the wet cornea head on, between water and glass
static const float EYE_CORNEA_ROUGHNESS = 0.10f;      // a tight catchlight, wide enough to cover pixels of a distant eye
static const float EYE_CORNEA_SPEC_STRENGTH = 1.0f;   // scales the cornea highlight of the scene lights
static const float EYE_CORNEA_ENV_STRENGTH = 1.0f;    // scales the cornea's reflection of the environment
static const float EYE_TEAR_F0 = 0.03f;               // reflectance of the tear fluid head on
static const float EYE_TEAR_ROUGHNESS = 0.08f;        // the tear line is smoother still than the cornea
static const float EYE_TEAR_SPEC_STRENGTH = 1.5f;     // scales the tear line highlight, brighter than the cornea so the strip reads as wet
static const float EYE_TEAR_ENV_STRENGTH = 1.5f;      // scales the tear line's reflection of the environment
static const float EYE_SHADOW_SPEC_SCALE = 0.5f;      // share of the lid shadow that also dims the cornea highlight
static const float EYE_DIRECT_SHADOW_SCALE = 0.5f;    // share of the lid shadow that dims direct light, which already has the shadow map of the brow and lashes
static const float EYE_ENV_FRESNEL_GLOSS = 0.15f;     // limits the grazing environment Fresnel to the old value, so the corners of the sclera keep their diffuse colour
static const float EYE_CATCHLIGHT_TO_VIEW = 0.65f;    // fraction of the way the highlight light is turned towards the viewer, bringing a high key light's catchlight down from under the upper lid
static const float EYE_FRONT_LIGHT_FADE = 4.0f;       // 1 / N dot L, fades in the catchlight over the first quarter of the front hemisphere
static const float EYE_MIN_NDOTV = 0.001f;

// One GGX lobe of the wet eye surface, as the skin lobes, times PI so it uses the same light units as the diffuse. Returns the specular with its Fresnel
float3 EyeGGX(float3 N, float3 V, float3 L, float roughness, float f0)
{
    float3 H = V + L;
    H *= rsqrt(max(dot(H, H), 1.0e-8f));
    float NdotL = saturate(dot(N, L));
    if (NdotL <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    float NdotV = max(saturate(dot(N, V)), EYE_MIN_NDOTV);
    float NdotH = saturate(dot(N, H));
    float3 fresnel = FresnelSchlick(saturate(dot(V, H)), f0.xxx);
    return SkinGGX(roughness, NdotH, NdotL, NdotV) * fresnel * (PI * NdotL);
}

// Knit fabric marks written by g.leotard.ps and by g.tights.ps for low sheerness
static const float LEOTARD_POSITION_W = 0.25f;
static const float OPAQUE_TIGHTS_POSITION_W = 0.75f;
static const float FABRIC_SHEEN_ROUGHNESS = 0.55f;
static const float FABRIC_SHEEN_STRENGTH = 0.22f;
static const float FABRIC_ANISO_STRENGTH = 0.06f;
static const float TIGHTS_SHEEN_STRENGTH = 0.10f;

// Charlie sheen: bright at grazing angles, no round hotspot. N is the shading normal
float CharlieSheen(float NdotH, float roughness)
{
    float invR = 1.0f / max(roughness, 0.07f);
    float sin2 = saturate(1.0f - NdotH * NdotH);
    return (2.0f + invR) * pow(max(sin2, 1.0e-4f), invR * 0.5f) / (2.0f * PI);
}

// Weak anisotropic GGX. T is the wale direction, along the body
float AnisoGGX(float3 N, float3 H, float3 T, float ax, float ay)
{
    float3 B = normalize(cross(N, T));
    T = normalize(cross(B, N));
    float TdotH = dot(T, H);
    float BdotH = dot(B, H);
    float NdotH = saturate(dot(N, H));
    float d = TdotH * TdotH / (ax * ax) + BdotH * BdotH / (ay * ay) + NdotH * NdotH;
    return 1.0f / max(PI * ax * ay * d * d, 1.0e-5f);
}

float3 FabricSheen(float3 N, float3 V, float3 L, float gloss, float strength)
{
    float3 H = V + L;
    H *= rsqrt(max(dot(H, H), 1.0e-8f));
    float NdotL = saturate(dot(N, L));
    float NdotV = saturate(dot(N, V));
    float NdotH = saturate(dot(N, H));
    if (NdotL <= 0.0f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    float sheen = CharlieSheen(NdotH, FABRIC_SHEEN_ROUGHNESS);
    // Grazing lift, so the sheen follows the contour rather than sitting as a disc
    float graze = pow(saturate(1.0f - NdotV), 1.5f);
    float3 up = WORLD_UP - N * dot(WORLD_UP, N);
    float3 T = dot(up, up) > 1.0e-4f ? normalize(up) : normalize(cross(N, float3(1.0f, 0.0f, 0.0f)));
    float aniso = AnisoGGX(N, H, T, 0.18f, 0.55f);
    float glossAdd = 0.65f + 0.70f * saturate(gloss);
    float amount = (sheen * (0.35f + 0.65f * graze) * strength + aniso * FABRIC_ANISO_STRENGTH * strength) * glossAdd * NdotL;
    return amount.xxx;
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    float4 rawColourWithGloss = tx_GBuffer_Colour.Sample(spriteSampler, spec.uv);
    float3 albedo = rawColourWithGloss.xyz;

    float4 depthAndNg = tx_GBuffer_Depth.Sample(spriteSampler, spec.uv);
    float depth = depthAndNg.x;

    // The y is the material occlusion, or, at or above HAIR_TANGENT_FLAG, the strand direction of a hair pixel, see hair.api.hlsl. Loaded, not sampled, so a code is never blended with its neighbours
    float depthY = tx_GBuffer_Depth.Load(int3(spec.position.xy, 0)).y;
    // Negative values pack the material occlusion with a button contact shadow, see g.button.shadow.hlsl
    float buttonContactShadow = 0.0f;
    if (depthY < 0.0f)
    {
        uint contactCode = (uint)(-depthY - 1.0f);
        depthY = (float)(contactCode & 4095u) / 4095.0f;
        buttonContactShadow = (float)(contactCode >> 12) / 2047.0f;
    }
    bool isHair = IsHairPixel(depthY);

    if (IsGBufferSky(depth))
    {
        // We sampled a skybox pixel, so we only use the skybox pixel in raw form, scaled by the sky lighting, which is 0 at night. The sky is unoccluded, so the AO debug view shows it white
        if (ao.isDebugView != 0)
        {
            return float4(1.0f, 1.0f, 1.0f, 1.0f);
        }

        // The fog in front of the sky, out to fog.maxDistance, hazes it, and at night shows the light the fog scatters against the black
        return float4(ApplyVolumetricFog(albedo * skyScale, int2(spec.position.xy), FOG_SKY_DEPTH), 1.0f);
    }

    float gloss = rawColourWithGloss.w;
    // Braid fibres store a per-fibre glint in position.w (hair.fibres.ps), because colour.w carries the coverage alpha of the blended fibre edges. All other pixels keep their gloss
    float fibreGlint = 1.0f;
    bool isFibrePixel = IsFibreHairPixel(depthY);
    if (isFibrePixel)
    {
        gloss = 0.35f;
    }
    // The w of the position target is 1 + the emissive of the object, see g.object.ps. 1 means no emission, which is also the clear value
    // Loaded, not sampled: the G-buffer is one texel per pixel, and a filtered position would pull in neighbours, whose w is a fibre glint on braid fibres
    float4 positionAndEmission = tx_GBuffer_Position.Load(int3(spec.position.xy, 0));
    float3 worldPosition = positionAndEmission.xyz;
    float emissive = max(positionAndEmission.w - 1.0f, 0.0f);
    bool isSkin = !isHair && positionAndEmission.w > 0.4f && positionAndEmission.w < 0.6f;
    bool isLeotard = !isHair && positionAndEmission.w > 0.18f && positionAndEmission.w < 0.32f;
    bool isOpaqueTights = !isHair && positionAndEmission.w > 0.68f && positionAndEmission.w < 0.82f;
    bool isEye = !isHair && positionAndEmission.w > 0.84f && positionAndEmission.w < 0.91f;
    // The lid shadow (0 unshadowed) and the tear line mask, stored by the eye shader. Loaded, so neither is filtered across the edge of the eyeball
    float eyeLidShadow = isEye ? saturate(depthY) : 0.0f;
    float eyeTear = isEye ? saturate(tx_GBuffer_Normal.Load(int3(spec.position.xy, 0)).w) : 0.0f;
    if (isFibrePixel)
    {
        // Loaded, not sampled, so a neighbouring pixel's glint is never filtered in. Fibre pixels do not emit
        fibreGlint = lerp(0.55f, 1.15f, saturate(tx_GBuffer_Position.Load(int3(spec.position.xy, 0)).w));
        emissive = 0.0f;
    }
    float4 normalAndMetalness = tx_GBuffer_Normal.Sample(spriteSampler, spec.uv);
    float3 normal = normalize(normalAndMetalness.xyz);   // bumped
    float metalness = isEye ? 0.0f : saturate(normalAndMetalness.w);
	
    // The face normal from the neighbouring positions is shared by the lighting, as Ng (the same as ReconstructGeometricNormal gives), and by the AO upsample
    float3 faceNormal = ReconstructFaceNormal(int2(spec.position.xy), worldPosition, normal);
    float3 Ng = normalize(lerp(faceNormal, normal, 0.5f));
    float skinCurvature = SkinCurvature(faceNormal, worldPosition);

    // Normal offset along Ng (reconstructed from the position buffer), then the box filter of ShadowSettings, see GetShadowDensity_Box. Only sceneLights[0] casts a shadow,
    // and only if hasShadowCaster is set, as otherwise the shadow map was not rendered this frame. An if, so that frames without a caster skip the taps
    float shadowDensity = 0.0f;

    if (hasShadowCaster != 0)
    {
        float4 shadowPos = GetShadowPosNormalOffsetScaled(worldPosition, Ng, shadow.normalOffset);
        shadowDensity = GetShadowDensity_Box(shadowPos, shadow.filterRadius);
    }

    float3 incident = ComputeEyeToWorldDirectionG(spec, worldPosition);

    // Gloss sets how sharp the highlight and the reflection are. How strong they are comes from F0 through the Fresnel term:
    // 4% head on for dielectrics, rising at grazing angles, and the albedo for metals, which have no diffuse
    float3 F0 = lerp(DIELECTRIC_F0.xxx, albedo, metalness);
    float3 Fenv = GetEnvironmentFresnel(dot(normal, -incident), F0, gloss);

    float skinRoughness = 1.0f;
    if (isSkin)
    {
        // Exact texels, so roughness and specular are not filtered across the edge of a skin section
        skinRoughness = clamp(tx_GBuffer_Colour.Load(int3(spec.position.xy, 0)).w, SKIN_MIN_ROUGHNESS, 1.0f);
        float skinSpecular = saturate(depthY);
        F0 = clamp(SKIN_DEFAULT_F0 * skinSpecular * 2.0f, SKIN_MIN_F0, SKIN_MAX_F0).xxx;
        metalness = 0.0f;
        Fenv = GetEnvironmentFresnel(dot(normal, -incident), F0, 1.0f - skinRoughness);
    }

    // Fluid surfaces, see g.fluid.ps, write -(0.5 + 0.5 F) to the w of the normal, below any metalness, with F their own Fresnel term, rippled and with the fluid's F0 and power.
    // A step and a lerp, not a branch, so every pixel takes the same path. Twins Maths::Fluid::IsFluid and DecodeFresnel. Metalness, saturate(w), is 0 for them
    float fluidMask = step(normalAndMetalness.w, -0.25f);
    float fluidFresnel = saturate(-2.0f * normalAndMetalness.w - 1.0f);
    Fenv = lerp(Fenv, fluidFresnel.xxx, fluidMask);

    if (isEye)
    {
        F0 = EYE_CORNEA_F0.xxx;
        Fenv = GetEnvironmentFresnel(dot(normal, -incident), F0, EYE_ENV_FRESNEL_GLOSS);
    }

    // What is reflected is not diffused
    float3 diffuseColour = albedo * (1.0f - Fenv) * (1.0f - metalness);

    // Every scene light the renderer chose this frame, see SelectSceneLights in RAL.g-buffer.renderer.cpp. sceneLights[0] is the light of b1, the shadow caster when there is one.
    // The fog of the light of b1 applies to all of them, as it depends only on the distance from the eye
    float clarity = GetClarityAcrossSpan(worldPosition - global.eye.xyz);
    uint nLights = min(sceneLightCount, (uint)MAX_SCENE_LIGHTS);

    float3 lit = float3(0.0f, 0.0f, 0.0f);

    float3 strand = isHair ? DecodeHairTangent(depthY) : float3(0.0f, 0.0f, 1.0f);

    [loop]
    for (uint i = 0; i < nLights; i++)
    {
        float3 specular;
        float diffuse = GetSceneLightDiffuseAndSpecularG(sceneLights[i], normal, Ng, worldPosition, incident, gloss, F0, clarity, specular);
        float3 skinDiffuse = float3(0.0f, 0.0f, 0.0f);
        if (isSkin)
        {
            float3 L = worldPosition - sceneLights[i].position.xyz;
            float3 Ldir = normalize(L);
            float2 terms = sceneLights[i].direction.w < 0.5f ? GetLegacySceneLightTerms(sceneLights[i], L, Ldir) : GetConeSceneLightTerms(sceneLights[i], L, Ldir);
            float ndotl = -dot(Ldir, normal);
            float3 scattered = PreintegratedSkinDiffuse(ndotl, skinCurvature);

            // The scattering profile already ends just past the terminator. Only block light where the underlying surface faces further away,
            // so normal-map detail cannot light the back side, while the lit side keeps its energy.
            float skinFade = smoothstep(-SKIN_SCATTER_WIDTH_MAX - 0.10f, -SKIN_SCATTER_WIDTH_MAX + 0.02f, -dot(faceNormal, Ldir));

            // Dual lobe GGX from the normal-mapped normal. Both lobes receive the same cone, distance falloff and fog as the diffuse light;
            // the combined contribution below applies the same shadow to both.
            float3 skinFresnel = float3(0.0f, 0.0f, 0.0f);
            float3 dual = GetSkinSpecular(normal, -incident, -Ldir, skinRoughness, F0, skinFresnel);
            float skinAttenuation = terms.x * terms.y * clarity;
            float horizon = smoothstep(-0.05f, 0.05f, dot(faceNormal, -Ldir));
            skinDiffuse = albedo * scattered * (1.0f - skinFresnel) * skinAttenuation * skinFade;
            specular = dual * horizon * skinAttenuation * SKIN_SPEC_STRENGTH;
        }

        // Hair has the sheen of its strands instead of the round highlight, with the same cone, fog and terminator fade as the specular
        if (isHair)
        {
            // Braided buns and ponytails set the braid flag in depthY (see hair.api.hlsl), so they keep a matt hair gloss while tinting the broad primary sheen lobe towards the hair colour
            float3 primaryTint = (IsBraidHairPixel(depthY) && !IsFibreHairPixel(depthY)) ? 0.25f * lerp(albedo, float3(1.0f, 1.0f, 1.0f), 0.35f) : float3(1.0f, 1.0f, 1.0f);
            // Fibre pixels have their own bright, narrow white band. Card hair and braided cards keep hairSheen
            if (IsFibreHairPixel(depthY))
            {
                specular = GetSceneLightFibreSheenG(sceneLights[i], strand, normal, worldPosition, incident, albedo, hairSheen, clarity, fibreGlint);
            }
            else
            {
                specular = GetSceneLightHairSheenG(sceneLights[i], strand, normal, Ng, worldPosition, incident, albedo, hairSheen, primaryTint, clarity);
            }
        }
        if (isLeotard || isOpaqueTights)
        {
            float3 Ldir = normalize(worldPosition - sceneLights[i].position.xyz);
            float strength = isLeotard ? FABRIC_SHEEN_STRENGTH : TIGHTS_SHEEN_STRENGTH;
            specular = FabricSheen(normal, -incident, -Ldir, gloss, strength) * clarity * GetTerminatorFade(Ng, Ldir);
        }

        // The wet cornea: a tight GGX catchlight, with the brighter, smoother tear line along the lower lid mixed in by its mask
        if (isEye)
        {
            float3 L = worldPosition - sceneLights[i].position.xyz;
            float3 Ldir = normalize(L);
            float2 terms = sceneLights[i].direction.w < 0.5f ? GetLegacySceneLightTerms(sceneLights[i], L, Ldir) : GetConeSceneLightTerms(sceneLights[i], L, Ldir);
            // Legacy lights apply their distance falloff to the diffuse light only, as GetSceneLightDiffuseAndSpecularG does for its specular
            float eyeFalloff = sceneLights[i].direction.w < 0.5f ? 1.0f : terms.y;
            float eyeAttenuation = terms.x * eyeFalloff * clarity * GetTerminatorFade(Ng, Ldir);

            // The cornea is a separate, more curved cap. Its catchlight from a high light sits lower than a sphere's would, inside the visible eye.
            // Only a light in front of the eyeball gives this catchlight
            float3 toLight = -Ldir;
            float frontLight = saturate(dot(normal, toLight) * EYE_FRONT_LIGHT_FADE);
            float3 catchDirection = lerp(toLight, -incident, EYE_CATCHLIGHT_TO_VIEW);
            catchDirection *= rsqrt(max(dot(catchDirection, catchDirection), 1.0e-8f));
            float3 cornea = EyeGGX(normal, -incident, catchDirection, EYE_CORNEA_ROUGHNESS, EYE_CORNEA_F0) * EYE_CORNEA_SPEC_STRENGTH * frontLight;
            float3 tear = EyeGGX(normal, -incident, catchDirection, EYE_TEAR_ROUGHNESS, EYE_TEAR_F0) * EYE_TEAR_SPEC_STRENGTH * frontLight;
            specular = lerp(cornea, tear, eyeTear) * eyeAttenuation * (1.0f - eyeLidShadow * EYE_SHADOW_SPEC_SCALE);
        }

        // The upper lid and lash shadow and the contact darkening at the lid margins dim the light that reaches the eyeball, mostly the ambient light
        float3 surfaceDiffuse = (isSkin ? skinDiffuse : diffuseColour * diffuse) * (isEye ? 1.0f - eyeLidShadow * EYE_DIRECT_SHADOW_SCALE : 1.0f);
        float3 contribution = (surfaceDiffuse + specular) * sceneLights[i].colour.xyz;
        float visibility = i == 0 ? 1.0f - shadowDensity : 1.0f;
        lit += contribution * visibility;
    }

    // The environment is added, not blended: it is the light reflected from the surroundings, which the shadow of the light does not block
    float3 reflected = float3(0.0f, 0.0f, 0.0f);
    if (isSkin)
    {
        // SampleEnvironment squares (1 - gloss) to choose the mip. Passing this value makes the mip follow skin roughness, keeping the reflection blurred
        float skinEnvironmentGloss = 1.0f - sqrt(skinRoughness);
        reflected = SampleEnvironment(incident, normal, skinEnvironmentGloss) * Fenv * reflectionScale * SKIN_AMBIENT_SPEC_SCALE * (1.0f - skinRoughness);
    }
    else if (isLeotard)
    {
        // A broad, dim reflection, so the environment does not put a round highlight back on the knit
        reflected = SampleEnvironment(incident, normal, 0.15f) * Fenv * reflectionScale * 0.25f;
    }
    else if (isEye)
    {
        // A sharp reflection of the surroundings on the wet cornea, sharper and brighter still on the tear line
        float corneaGloss = 1.0f - EYE_CORNEA_ROUGHNESS;
        float tearGloss = 1.0f - EYE_TEAR_ROUGHNESS;
        float3 corneaReflection = SampleEnvironment(incident, normal, corneaGloss) * EYE_CORNEA_ENV_STRENGTH;
        float3 tearReflection = SampleEnvironment(incident, normal, tearGloss) * EYE_TEAR_ENV_STRENGTH;
        reflected = lerp(corneaReflection, tearReflection, eyeTear) * Fenv * reflectionScale * (1.0f - eyeLidShadow * EYE_SHADOW_SPEC_SCALE);
    }
    else
    {
        reflected = SampleEnvironment(incident, normal, gloss) * Fenv * reflectionScale;
    }
    // Braid fibres reflect little of the environment, and what remains takes the colour of the hair rather than the grey of the sky
    if (IsFibreHairPixel(depthY))
    {
        float reflectedLuma = dot(reflected, float3(0.2126f, 0.7152f, 0.0722f));
        float3 fibreHue = GetFibreHairHue(albedo);
        reflected = reflectedLuma * fibreHue * 0.10f;
    }

    float3 ambient = light.ambient.xyz * diffuseColour * GetAmbientScale(normal, Ng) * ambientScale;

    // Ambient occlusion darkens the ambient term only. Direct light has its own shadow, and the environment reflection is left alone for now.
    // At half resolution the AO is upsampled with weights that respect silhouettes and creases, see SampleAmbientVisibility in g.api.hlsl. It compares the compact AO texels
    // with the face normal turned to face the eye, as the AO passes do, and reads nothing from the full resolution G-buffer beyond what this pass has already read
    float3 aoNormal = SafeNormalize(faceNormal, -incident);
    if (dot(aoNormal, incident) > 0.0f)
    {
        aoNormal = -aoNormal;
    }

    float ambientVisibility = SampleAmbientVisibility(int2(spec.position.xy), depth, aoNormal);
    ambient *= ambientVisibility;
    if (isSkin)
    {
        reflected *= ambientVisibility;
    }

    // The ambient occlusion of the material's ORM map, baked into the texture, darkens the ambient term only, as the screen space AO does. The G-buffer stores the occlusion,
    // 1 - AO, in the y of the depth target, which is 0 for materials without an ORM map and for every other G-buffer shader, so the factor is then exactly 1
    // Skin stores its SRMF specular in depth.y, not material occlusion
    // Eye pixels store their lid shadow in depth.y, which is applied to their ambient below
    float materialVisibility = (isHair || isSkin || isEye) ? 1.0f : 1.0f - saturate(depthY);
    if (isEye)
    {
        ambient *= 1.0f - eyeLidShadow;
    }
    ambient *= materialVisibility;
    // Button contact shadows mostly darken the ambient light and only slightly the direct light and its highlights
    ambient *= 1.0f - buttonContactShadow;
    float buttonDirectVisibility = 1.0f - buttonContactShadow * BUTTON_CONTACT_DIRECT_SHARE;
    lit *= buttonDirectVisibility;
    reflected *= buttonDirectVisibility;

    if (ao.isDebugView != 0)
    {
        return float4(ambientVisibility.xxx, 1.0f);
    }

    // Emission is added after the shadow and AO: the surface gives off its own light. A value well above 1 is what the bloom bright pass picks up
    float3 emitted = albedo * emissive;

    // The output is a 16 bit float HDR target, see RenderGBuffersToScreen, so the colour is kept below the largest 16 bit float rather than saturated. g.tonemap.ps maps it to the display
    float3 colour = lit + reflected + ambient + emitted;

    // The volumetric fog between the eye and the surface dims it and adds the light the fog scatters towards the eye: the light shafts and the visible cones of the spotlights
    colour = ApplyVolumetricFog(colour, int2(spec.position.xy), depth);

    return float4(min(colour, float3(65504.0f, 65504.0f, 65504.0f)), 1.0f);
}