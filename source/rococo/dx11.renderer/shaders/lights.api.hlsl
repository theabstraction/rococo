#include "mplat.types.hlsl"

// Defined in mplat.api.hlsl. Declared here so this file doesn't depend on include order
float GetClarity(ObjectPixelVertex v);
float GetClarityAcrossSpan(float3 cameraSpacePosition);
float3 FresnelSchlick(float cosTheta, float3 F0);

float3 GetLightToWorldPosition(ObjectPixelVertex p)
{
    return p.worldPosition.xyz - light.position.xyz;
}

float3 GetLightToWorldPositionG(GPixelSpec p, float3 worldPosition)
{
    return worldPosition - light.position.xyz;
}

// Gloss, in [0,1], sets only the tightness of the specular highlight: low gloss gives a broad highlight and high gloss a tight one.
// The strength comes from the Fresnel term, see DIELECTRIC_F0 in mplat.types.hlsl
static const float MIN_SPECULAR_EXPONENT = 8.0f;
static const float MAX_SPECULAR_EXPONENT = 256.0f;

float GetSpecularExponent(float gloss)
{
    return lerp(MIN_SPECULAR_EXPONENT, MAX_SPECULAR_EXPONENT, saturate(gloss));
}

// Energy normalised Blinn-Phong, times the Fresnel reflectance and N.L. H is halfway between the directions from the surface to the light (-lightDirection) and to the eye (-incident)
// The (n + 8) / 8pi factor keeps the reflected energy about the same whatever the exponent, so a tight highlight is brighter and a broad one dimmer, rather than the gloss scaling both.
// For a dielectric (F0 = 0.04) lit head on the peak is 0.025 at gloss 0, 0.08 at gloss 0.15, 0.26 at gloss 0.6 and 0.42 at gloss 1, times the light colour
float3 GetNormalisedSpecular(float3 N, float3 incident, float3 lightDirection, float gloss, float3 F0)
{
    float3 H = normalize(-lightDirection - incident);
    float n = GetSpecularExponent(gloss);
    float NdotL = saturate(-dot(N, lightDirection));
    float lobe = (n + 8.0f) / (8.0f * PI) * pow(saturate(dot(N, H)), n);
    float3 F = FresnelSchlick(dot(H, -incident), F0);
    return saturate(F * lobe * NdotL);   // remove the saturate once you render to HDR and tonemap
}

// Forward path specular, for dielectrics
float GetSpecular(ObjectPixelVertex p, float3 incident, float3 lightDirection)
{
    return GetNormalisedSpecular(p.worldNormal.xyz, incident, lightDirection, p.uv_and_gloss.z, DIELECTRIC_F0.xxx).x;
}

float GetDiffuse(ObjectPixelVertex p, float3 lightToPixelVec, float3 lightToPixelDir)
{
    float R2 = dot(lightToPixelVec, lightToPixelVec);
    float incidence = -dot(lightToPixelDir, p.worldNormal.xyz);
    float i2 = saturate(incidence);
    return i2 * pow(R2, light.attenuationRate);
}

float3 GetSpecularG(GPixelSpec p, float gloss, float3 F0, float3 normal, float3 incident, float3 lightDirection)
{
    return GetNormalisedSpecular(normal, incident, lightDirection, gloss, F0);
}

float GetDiffuseG(GPixelSpec p, float3 normal, float3 lightToPixelVec, float3 lightToPixelDir)
{
    float R2 = dot(lightToPixelVec, lightToPixelVec);
    float incidence = -dot(lightToPixelDir, normal);
    float i2 = saturate(incidence);
    return i2 * pow(R2, light.attenuationRate);
}

float GetSpotlightIntensity(float3 lightToPixelDir)
{
    float incidence = saturate(dot(lightToPixelDir, light.direction.xyz));
    float radialAttenuation = saturate(light.cutoffCosAngle - incidence);
    float intensity = incidence * pow(1.0f - radialAttenuation, light.cutoffPower);
    return intensity;
}

// Fades light out as the geometric (unbumped) surface turns away from the light, so bumped normals cannot light the dark side
float GetTerminatorFade(float3 geometricNormal, float3 lightToPixelDir)
{
    return saturate(-dot(geometricNormal, lightToPixelDir) * 2.0f + 0.25f);
}

// Normal-aware ambient scale: sky/ground hemisphere plus cavity darkening where the bump bends away from the surface
float GetAmbientScale(float3 bumpedNormal, float3 geometricNormal)
{
    float hemi = 0.5f + 0.5f * dot(bumpedNormal, WORLD_UP);
    float cavity = saturate(dot(bumpedNormal, geometricNormal));
    cavity *= cavity;
    return lerp(0.6f, 1.0f, hemi) * cavity;
}

// Forward path. x = diffuse, y = specular. Both include spotlight cone, fog clarity and terminator fade
// p.worldNormal must already hold the bumped normal; Ng is the geometric normal captured before bumping
float2 GetDiffuseAndSpecular(ObjectPixelVertex p, float3 Ng)
{
    float3 incident = ComputeEyeToWorldDirection(p);
    float3 L = GetLightToWorldPosition(p);
    float3 Ldir = normalize(L);

    float k = GetSpotlightIntensity(Ldir) * GetClarity(p) * GetTerminatorFade(Ng, Ldir);

    return float2(GetDiffuse(p, L, Ldir), GetSpecular(p, incident, Ldir)) * k;
}

// Deferred path. Returns the diffuse term and sets the specular, which is coloured for metals. Same terms as the forward path
// Fog uses eye distance, which equals length(cameraSpacePosition) in the forward path
float GetDiffuseAndSpecularG(GPixelSpec v, float3 normal, float3 Ng, float3 worldPosition, float3 incident, float gloss, float3 F0, out float3 specular)
{
    float3 L = GetLightToWorldPositionG(v, worldPosition);
    float3 Ldir = normalize(L);

    float clarity = GetClarityAcrossSpan(worldPosition - global.eye.xyz);
    float k = GetSpotlightIntensity(Ldir) * clarity * GetTerminatorFade(Ng, Ldir);

    specular = GetSpecularG(v, gloss, F0, normal, incident, Ldir) * k;
    return GetDiffuseG(v, normal, L, Ldir) * k;
}

// Legacy combined term, still used by fog, scroll and no-texture shaders
float GetDiffuseSpecularAndFoggedLighting(ObjectPixelVertex v)
{
    float3 incident = ComputeEyeToWorldDirection(v);

    // We dont apply the environment here, because by definition the environment is lit by ambient light only

    float3 lightToPixelVec = GetLightToWorldPosition(v);
    float3 lightToPixelDir = normalize(lightToPixelVec);

    float intensity = GetSpotlightIntensity(lightToPixelDir);
    float diffuse = GetDiffuse(v, lightToPixelVec, lightToPixelDir);
    float clarity = GetClarity(v);
    float specular = GetSpecular(v, incident, lightToPixelDir);
    float I = (diffuse + specular) * intensity * clarity;

    return I;
}