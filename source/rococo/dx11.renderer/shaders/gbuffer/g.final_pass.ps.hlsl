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
static const float SKIN_POSITION_W = 0.5f;
static const float SKIN_SCATTER_STRENGTH = 1.0f;   // 0 is the old Lambert diffuse, 1 the full pre-integrated scatter
static const float SKIN_SPEC_STRENGTH = 1.0f;      // scales both specular lobes of skin
static const float SKIN_LOBE_MIX = 0.18f;          // weight of the broad lobe. The sharp lobe gets the rest

// Pre-integrated skin diffuse, Penner style, evaluated in the shader rather than read from a texture.
// u is NdotL mapped to 0..1, curvature widens the red channel so the terminator turns warm.
float3 PreintegratedSkinDiffuse(float ndotl, float curvature)
{
    float u = saturate(ndotl * 0.5f + 0.5f);
    float c = saturate(curvature);
    // Widths grow with curvature. Red scatters furthest, blue least, which is the warm terminator.
    float wr = 0.18f + 0.55f * c;
    float wg = 0.08f + 0.22f * c;
    float wb = 0.04f + 0.10f * c;
    float3 rgb;
    rgb.r = saturate((u - (0.5f - wr)) / max(wr * 2.0f, 1.0e-3f));
    rgb.g = saturate((u - (0.5f - wg)) / max(wg * 2.0f, 1.0e-3f));
    rgb.b = saturate((u - (0.5f - wb)) / max(wb * 2.0f, 1.0e-3f));
    // Keep the lit side near 1 and let the shadow side fall, but not as a hard Lambert cut
    rgb = rgb * rgb * (3.0f - 2.0f * rgb);
    return rgb;
}

float SkinCurvature(float3 normal, float3 worldPosition)
{
    float3 dn = abs(ddx(normal)) + abs(ddy(normal));
    float3 dp = abs(ddx(worldPosition)) + abs(ddy(worldPosition));
    float curvature = length(dn) / max(length(dp), 1.0e-4f);
    // A face is a few tens of centimetres across, so this lands around the middle of the range. No curvature map was exported.
    return saturate(curvature * 0.035f);
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    float4 rawColourWithGloss = tx_GBuffer_Colour.Sample(spriteSampler, spec.uv);
    float3 albedo = rawColourWithGloss.xyz;

    float4 depthAndNg = tx_GBuffer_Depth.Sample(spriteSampler, spec.uv);
    float depth = depthAndNg.x;

    // The y is the material occlusion, or, at or above HAIR_TANGENT_FLAG, the strand direction of a hair pixel, see hair.api.hlsl. Loaded, not sampled, so a code is never blended with its neighbours
    float depthY = tx_GBuffer_Depth.Load(int3(spec.position.xy, 0)).y;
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
    if (isFibrePixel)
    {
        // Loaded, not sampled, so a neighbouring pixel's glint is never filtered in. Fibre pixels do not emit
        fibreGlint = lerp(0.55f, 1.15f, saturate(tx_GBuffer_Position.Load(int3(spec.position.xy, 0)).w));
        emissive = 0.0f;
    }
    float4 normalAndMetalness = tx_GBuffer_Normal.Sample(spriteSampler, spec.uv);
    float3 normal = normalize(normalAndMetalness.xyz);   // bumped
    float metalness = saturate(normalAndMetalness.w);
	
    // The face normal from the neighbouring positions is shared by the lighting, as Ng (the same as ReconstructGeometricNormal gives), and by the AO upsample
    float3 faceNormal = ReconstructFaceNormal(int2(spec.position.xy), worldPosition, normal);
    float3 Ng = normalize(lerp(faceNormal, normal, 0.5f));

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

    // Fluid surfaces, see g.fluid.ps, write -(0.5 + 0.5 F) to the w of the normal, below any metalness, with F their own Fresnel term, rippled and with the fluid's F0 and power.
    // A step and a lerp, not a branch, so every pixel takes the same path. Twins Maths::Fluid::IsFluid and DecodeFresnel. Metalness, saturate(w), is 0 for them
    float fluidMask = step(normalAndMetalness.w, -0.25f);
    float fluidFresnel = saturate(-2.0f * normalAndMetalness.w - 1.0f);
    Fenv = lerp(Fenv, fluidFresnel.xxx, fluidMask);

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
        float3 skinTint = float3(1.0f, 1.0f, 1.0f);
        if (isSkin)
        {
            float3 Ldir = normalize(worldPosition - sceneLights[i].position.xyz);
            float ndotl = -dot(Ldir, normal);
            float curvature = SkinCurvature(normal, worldPosition);
            float3 sss = PreintegratedSkinDiffuse(ndotl, curvature);
            float lambert = saturate(ndotl);
            float sssLum = dot(sss, float3(0.30f, 0.59f, 0.11f));
            // Replace the Lambert shape with the scattered one, and tint the terminator towards red
            float scatter = lerp(lambert, sssLum, SKIN_SCATTER_STRENGTH);
            skinTint = lerp(float3(1.0f, 1.0f, 1.0f), min(sss / max(sssLum, 1.0e-3f), float3(2.2f, 1.4f, 1.2f)), SKIN_SCATTER_STRENGTH);
            float scale = lambert > 1.0e-4f ? scatter / lambert : (scatter > 0.0f ? 1.0f : 0.0f);
            diffuse *= scale;
            if (lambert <= 1.0e-4f)
            {
                diffuse = scatter * clarity;
            }

            // Dual lobe specular, Unreal skin style: a sharp lobe and a broad lobe, both from the gloss the SRMF map wrote
            float cavity = depthY < 0.98f ? saturate(1.0f - depthY) : 1.0f;
            if (depthY <= 0.0f)
            {
                cavity = 1.0f;
            }
            float sharpGloss = saturate(gloss + 0.28f);
            float broadGloss = saturate(gloss * 0.45f);
            float3 sharp = GetNormalisedSpecular(normal, incident, Ldir, sharpGloss, F0);
            float3 broad = GetNormalisedSpecular(normal, incident, Ldir, broadGloss, F0);
            float3 dual = lerp(sharp, broad, SKIN_LOBE_MIX);
            // Keep the attenuation, cone and terminator fade that the single lobe already carries
            float3 baseSpec = specular;
            float baseLum = dot(baseSpec, float3(0.30f, 0.59f, 0.11f));
            float dualLum = dot(GetNormalisedSpecular(normal, incident, Ldir, gloss, F0), float3(0.30f, 0.59f, 0.11f));
            float atten = dualLum > 1.0e-5f ? baseLum / dualLum : 1.0f;
            specular = dual * atten * cavity * SKIN_SPEC_STRENGTH;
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
        float3 contribution = (diffuseColour * diffuse * skinTint + specular) * sceneLights[i].colour.xyz;
        float visibility = i == 0 ? 1.0f - shadowDensity : 1.0f;
        lit += contribution * visibility;
    }

    // The environment is added, not blended: it is the light reflected from the surroundings, which the shadow of the light does not block
    float3 reflected = SampleEnvironment(incident, normal, gloss) * Fenv * reflectionScale;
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

    // The ambient occlusion of the material's ORM map, baked into the texture, darkens the ambient term only, as the screen space AO does. The G-buffer stores the occlusion,
    // 1 - AO, in the y of the depth target, which is 0 for materials without an ORM map and for every other G-buffer shader, so the factor is then exactly 1
    float materialVisibility = isHair ? 1.0f : 1.0f - saturate(depthY);
    ambient *= materialVisibility;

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