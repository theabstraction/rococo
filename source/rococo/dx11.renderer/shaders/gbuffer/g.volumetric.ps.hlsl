// The volumetric fog and light shafts. One fog texel at 1/fog.downscale of the G-buffer span ray marches from the eye to the surface of its representative G-buffer pixel, or to
// fog.maxDistance, through height fog (HeightFogOpticalDepth). At each of fog.stepCount samples it gathers the ambient light and the light of the first fog.maxLights scene lights,
// each through the Henyey-Greenstein phase, with the shadow caster, sceneLights[0] when hasShadowCaster is non-zero, tested against the shadow map, which cuts its light into shafts.
// The other lights have no shadows, so their cones show whole. The sample positions are dithered per texel by interleaved gradient noise, so few steps give noise rather than bands.
// Writes rgb = the light scattered towards the eye and a = the transmittance, for g.final_pass.ps to upsample and apply. Run by RAL_G_Buffer_3D_Object_Renderer::RenderVolumetricFog
#include "..\mplat.api.hlsl"
#include "..\shadow.api.hlsl"
#include "..\lights.api.hlsl"
#include "g.volumetric.api.hlsl"

static const uint FOG_MAX_STEPS = 64;

// The light of a scene light arriving at P, before its colour, and without any shadow. Legacy lights fall off as R^(2 attenuationRate), which is capped, as the fog can sample right by the light
float GetFogLightArriving(SceneLight sl, float3 P)
{
    float3 L = P - sl.position.xyz;
    float3 Ldir = normalize(L);

    float2 terms;
    if (sl.direction.w < 0.5f)
    {
        terms = GetLegacySceneLightTerms(sl, L, Ldir);
    }
    else
    {
        terms = GetConeSceneLightTerms(sl, L, Ldir);
    }

    return terms.x * min(terms.y, 16.0f);
}

// 1 where P sees the shadow caster, 0 where the shadow map says something is between them. One hardware filtered tap. Outside the shadow map counts as lit
float GetFogShadowVisibility(float3 P)
{
    ShadowCoord c = ToShadowCoord(mul(light.worldToShadowBufferMatrix, float4(P, 1.0f)));
    float lit = LitTap(c, float2(0.0f, 0.0f));
    return c.inside ? lit : 1.0f;
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 texel = int2(spec.position.xy);
    int2 pixel = FogTexelToGPixel(texel);
    float depth = GetFogDepth(pixel);

    // The ray goes through the centre of the fog texel's block of pixels, where the upsample reads the texel, not through the pixel the depth is read from
    float2 uv = FogTexelCentreUV(texel);
    float2 ndc = float2(2.0f * uv.x - 1.0f, 1.0f - 2.0f * uv.y);
    float3 ray = fog.rayCentre.xyz + ndc.x * fog.rayDX.xyz + ndc.y * fog.rayDY.xyz;
    float rayLength = max(length(ray), 1.0e-6f);
    float3 dir = ray / rayLength;

    // The ray goes from the eye to the surface, or to fog.maxDistance if that is nearer. The sky lies beyond any distance
    float maxDistance = max(fog.maxDistance, 0.0f);
    float marchLength = depth >= FOG_SKY_DEPTH ? maxDistance : min(depth * rayLength, maxDistance);

    float3 eye = fog.rayOrigin.xyz;

    uint nSteps = clamp(fog.stepCount, 1u, FOG_MAX_STEPS);
    float stepFraction = 1.0f / float(nSteps);
    // One step of dither, see Maths::VolumetricFog::GetFogFrameJitter: interleaved gradient noise at the texel, shifted by 5.588238 per frame, mod 64, when the noise is animated.
    // The blur of g.volumetric.blur.ps and the upsample smooth it
    float frameShift = fog.isNoiseAnimated != 0 ? 5.588238f * float(fog.frameIndex & 63u) : 0.0f;
    float jitter = InterleavedGradientNoise(float2(texel) + frameShift.xx);

    uint nLights = min(min(sceneLightCount, fog.maxLights), (uint)MAX_SCENE_LIGHTS);
    float g = fog.scattering.w;

    // Isotropic ambient light scatters the same every way, and the phase integrates to 1 over the sphere, so the ambient light the fog scatters is the ambient light itself
    float3 ambient = light.ambient.xyz * (ambientScale * fog.ambientIntensity);

    float3 inscatter = float3(0.0f, 0.0f, 0.0f);
    float transmittance = 1.0f;

    [loop]
    for (uint i = 0; i < nSteps; i++)
    {
        // Step i covers the fraction [i, i + 1] / nSteps of the ray, and its light is sampled at (i + jitter) / nSteps, see Maths::VolumetricFog::GetRayMarchSampleFraction
        float3 segmentStart = eye + dir * (marchLength * float(i) * stepFraction);
        float3 segmentEnd = eye + dir * (marchLength * float(i + 1) * stepFraction);
        float3 P = eye + dir * (marchLength * (float(i) + jitter) * stepFraction);

        float opticalDepth = HeightFogOpticalDepth(segmentStart, segmentEnd, fog.density, fog.heightFalloff, fog.baseHeight);

        float3 arriving = ambient;

        [loop]
        for (uint k = 0; k < nLights; k++)
        {
            SceneLight sl = sceneLights[k];
            float3 Ldir = normalize(P - sl.position.xyz);

            // The phase is scaled by 4 pi, so that isotropic fog scatters a light's own intensity, and the intensities read as they do in the lighting
            float phase = HenyeyGreensteinPhase(dot(Ldir, -dir), g) * (4.0f * PI);

            // An if rather than ?:, so that only the shadow caster pays for the shadow tap
            float visibility = 1.0f;
            if (k == 0 && hasShadowCaster != 0)
            {
                visibility = GetFogShadowVisibility(P);
            }
            float intensity = (k == 0 ? fog.mainLightIntensity : fog.otherLightIntensity) * max(sl.colour.w, 0.0f);

            arriving += sl.colour.xyz * (GetFogLightArriving(sl, P) * phase * visibility * intensity);
        }

        // See Maths::VolumetricFog::AddScatteringStep
        float stepTransmittance = exp(-max(opticalDepth, 0.0f));
        inscatter += arriving * fog.scattering.xyz * (transmittance * (1.0f - stepTransmittance));
        transmittance *= stepTransmittance;
    }

    return float4(min(inscatter, float3(65504.0f, 65504.0f, 65504.0f)), transmittance);
}
