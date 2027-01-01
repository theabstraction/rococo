#include "mplat.types.hlsl"
#include "hair.api.hlsl"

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

// The scene lights of the deferred path. Each has a C++ twin in Maths::Lighting, rococo.maths.h, which must be kept in step with it

// saturate(1 - (d / range)^4)^2 / (1 + attenuation * d^2), 1 at the light and 0 from the range on. C++ twin: Maths::Lighting::GetLightDistanceFalloff
float GetLightDistanceFalloff(float distance, float range, float attenuation)
{
    float d = max(distance, 0.0f);
    float q = d / max(range, 1.0e-6f);
    float q2 = q * q;
    float window = saturate(1.0f - q2 * q2);
    float falloff = (window * window) / (1.0f + max(attenuation, 0.0f) * d * d);
    return range > 0.0f ? falloff : 0.0f;
}

// smoothstep(cosOuter, cosInner, cosAngle), a hard edge if cosInner <= cosOuter. C++ twin: Maths::Lighting::GetSpotConeFactor
float GetSpotConeFactor(float cosAngle, float cosInner, float cosOuter)
{
    float t = saturate((cosAngle - cosOuter) / max(cosInner - cosOuter, 1.0e-6f));
    float smooth = t * t * (3.0f - 2.0f * t);
    float hard = cosAngle >= cosOuter ? 1.0f : 0.0f;
    return cosInner > cosOuter ? smooth : hard;
}

// The legacy model of a scene light, the terms GetDiffuseAndSpecularG gives for the light of b1, but with the parameters of the scene light: the cutoff of GetSpotlightIntensity and
// R^(2 attenuationRate) of GetDiffuseG. pow is written as exp2 and log2, so that fxc sees no pow of a value it cannot prove is positive. Returns x = the cone, y = the diffuse falloff
float2 GetLegacySceneLightTerms(SceneLight sl, float3 L, float3 Ldir)
{
    float R2 = max(dot(L, L), 1.0e-12f);
    float incidence = saturate(dot(Ldir, sl.direction.xyz));
    float radialAttenuation = saturate(sl.cone.x - incidence);
    float spot = incidence * pow(saturate(1.0f - radialAttenuation), sl.cone.y);
    float falloff = exp2(sl.cone.z * log2(R2));
    return float2(spot, falloff);
}

// The cone model of a scene light, see GetSpotConeFactor and GetLightDistanceFalloff. Returns x = the cone, y = the distance falloff
float2 GetConeSceneLightTerms(SceneLight sl, float3 L, float3 Ldir)
{
    float spot = GetSpotConeFactor(dot(Ldir, sl.direction.xyz), sl.cone.x, sl.cone.y);
    float falloff = GetLightDistanceFalloff(length(L), sl.position.w, sl.cone.z);
    return float2(spot, falloff);
}

// Deferred path. The sheen of a scene light on a hair pixel, which replaces its specular, with the same cone, fog and terminator fade. See GetHairSheen in hair.api.hlsl, included above
float3 GetSceneLightHairSheenG(SceneLight sl, float3 strand, float3 normal, float3 Ng, float3 worldPosition, float3 incident, float3 albedo, float3 sheen, float3 primaryTint, float clarity)
{
    float3 L = worldPosition - sl.position.xyz;
    float3 Ldir = normalize(L);
    float2 terms = sl.direction.w < 0.5f ? GetLegacySceneLightTerms(sl, L, Ldir) : GetConeSceneLightTerms(sl, L, Ldir);
    float k = terms.x * clarity * GetTerminatorFade(Ng, Ldir);
    return GetHairSheen(strand, normal, incident, Ldir, albedo, sheen, primaryTint) * k;
}

// Deferred path. The diffuse term of a scene light, and its specular, coloured for metals, before the light colour and any shadow. clarity is the fog, as GetDiffuseAndSpecularG computes it.
// For a legacy light it gives the same as GetDiffuseAndSpecularG does for the same light in b1
float3 GetSceneLightFibreSheenG(SceneLight sl, float3 strand, float3 normal, float3 worldPosition, float3 incident, float3 albedo, float3 sheen, float clarity, float glint)
{
    float3 L = worldPosition - sl.position.xyz;
    float3 Ldir = normalize(L);
    float2 terms = sl.direction.w < 0.5f ? GetLegacySceneLightTerms(sl, L, Ldir) : GetConeSceneLightTerms(sl, L, Ldir);
    // The fibre's own normal, rather than one reconstructed across thin, dithered ribbons, keeps the band continuous
    float k = terms.x * clarity * GetTerminatorFade(normal, Ldir);
    return GetFibreHairSheen(strand, normal, incident, Ldir, albedo, sheen, glint) * k;
}

float GetSceneLightDiffuseAndSpecularG(SceneLight sl, float3 normal, float3 Ng, float3 worldPosition, float3 incident, float gloss, float3 F0, float clarity, out float3 specular)
{
    float3 L = worldPosition - sl.position.xyz;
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

    float k = terms.x * clarity * GetTerminatorFade(Ng, Ldir);

    specular = GetNormalisedSpecular(normal, incident, Ldir, gloss, F0) * k;
    return saturate(-dot(Ldir, normal)) * terms.y * k;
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