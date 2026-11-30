#include "..\mplat.api.hlsl"
#include "..\shadow.api.hlsl"
#include "..\lights.api.hlsl"

// normal element range is -1 to 1, so add + 1 and halve to normalize to [0,1]
float3 NormalizeSignedValues(float3 s)
{
    return 0.5f * (s + float3(1.0f, 1.0f, 1.0f));
}

float3 ReconstructGeometricNormal(int2 pixel, float3 P, float3 bumped)
{
    float3 pR = tx_GBuffer_Position.Load(int3(pixel + int2( 1,  0), 0)).xyz;
    float3 pL = tx_GBuffer_Position.Load(int3(pixel + int2(-1,  0), 0)).xyz;
    float3 pD = tx_GBuffer_Position.Load(int3(pixel + int2( 0,  1), 0)).xyz;
    float3 pU = tx_GBuffer_Position.Load(int3(pixel + int2( 0, -1), 0)).xyz;

    // choose the shorter difference on each axis so we never span a silhouette
    float3 dx = (dot(pR - P, pR - P) < dot(P - pL, P - pL)) ? (pR - P) : (P - pL);
    float3 dy = (dot(pD - P, pD - P) < dot(P - pU, P - pU)) ? (pD - P) : (P - pU);

    float3 n = cross(dy, dx);
    float len2 = dot(n, n);
    if (len2 < 1e-12f) return bumped;          // degenerate, so fall back
    n *= rsqrt(len2);
    if (dot(n, bumped) < 0) n = -n;            // flip before blending, so the lerp never cancels out
    return normalize(lerp(n, bumped, 0.5f));
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    float4 rawColourWithGloss = tx_GBuffer_Colour.Sample(spriteSampler, spec.uv);
    float3 albedo = rawColourWithGloss.xyz;

    float4 depthAndNg = tx_GBuffer_Depth.Sample(spriteSampler, spec.uv);
    float depth = depthAndNg.x;

    if (depth == 1.0f)
    {
        // We sampled a skybox pixel, so we only use the skybox pixel in raw form
        return float4(albedo, 1.0f);
    }

    float gloss = rawColourWithGloss.w;
    float3 worldPosition = tx_GBuffer_Position.Sample(spriteSampler, spec.uv).xyz;
    float4 normalAndMetalness = tx_GBuffer_Normal.Sample(spriteSampler, spec.uv);
    float3 normal = normalize(normalAndMetalness.xyz);   // bumped
    float metalness = saturate(normalAndMetalness.w);
	
    float3 Ng = ReconstructGeometricNormal(int2(spec.position.xy), worldPosition, normal);

    // Normal offset along Ng (reconstructed from the position buffer), then 9-tap hardware PCF
    float4 shadowPos = GetShadowPosNormalOffset(worldPosition, Ng);
    float shadowDensity = GetShadowDensity_PCF9(shadowPos);

    float3 incident = ComputeEyeToWorldDirectionG(spec, worldPosition);

    // Gloss sets how sharp the highlight and the reflection are. How strong they are comes from F0 through the Fresnel term:
    // 4% head on for dielectrics, rising at grazing angles, and the albedo for metals, which have no diffuse
    float3 F0 = lerp(DIELECTRIC_F0.xxx, albedo, metalness);
    float3 Fenv = GetEnvironmentFresnel(dot(normal, -incident), F0, gloss);

    // What is reflected is not diffused
    float3 diffuseColour = albedo * (1.0f - Fenv) * (1.0f - metalness);

    // The following computation requires global value 'light' to have been assigned to the shader
    float3 specular;
    float diffuse = GetDiffuseAndSpecularG(spec, normal, Ng, worldPosition, incident, gloss, F0, specular);

    float3 lit = (diffuseColour * diffuse + specular) * light.colour.xyz;
    lit = lerp(lit, float3(0.0f, 0.0f, 0.0f), shadowDensity);

    // The environment is added, not blended: it is the light reflected from the surroundings, which the shadow of the light does not block
    float3 reflected = SampleEnvironment(incident, normal, gloss) * Fenv;

    float3 ambient = light.ambient.xyz * diffuseColour * GetAmbientScale(normal, Ng);

    return float4(lit + reflected + ambient, 1.0f);
}