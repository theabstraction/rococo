#include "mplat.types.hlsl"

float4 ConvertGuiScreenPixelCoordinatesToDX11Coordinates(GuiVertexOpaque v)
{
    float4 position;
	
	// (left and top) 0,0 maps to -1,1, and (right and bottom) screenWidth, screenHeight maps to 1, -1
    position.x = 2.0f * v.pos.x * global.guiScale.OOScreenWidth - 1.0f;
    position.y = -2.0f * v.pos.y * global.guiScale.OOScreenHeight + 1.0f;
    position.z = 0;
    position.w = 1.0f;
    return position;
}

BaseVertexData GetBaseVertexDataFromFloat3(float3 v)
{
    BaseVertexData base;
    base.uv = v.xy;
    base.fontBlend = v.z;
    return base;
}

BaseVertexData GetBaseVertexData(GuiVertexOpaque v)
{
    return GetBaseVertexDataFromFloat3(v.base);
}

float4 GetGuiVertexColour(GuiVertexOpaque v)
{
    return v.colour;
}

SpriteVertexData GetSpriteVertexDataFromFloat4(float4 v)
{
    SpriteVertexData sd;
    sd.saturation = v.x;
    sd.spriteIndex = v.y;
    sd.matIndex = v.z;
    sd.spriteToMatLerpFactor = v.w;
    return sd;
}

SpriteVertexData GetSpriteVertexData(GuiVertexOpaque v)
{
    return GetSpriteVertexDataFromFloat4(v.sd);
}

GuiPixelVertex ToGuiPixelVertex(GuiPixelVertexOpaque p_opaque)
{
	GuiPixelVertex p;
    p.colour = p_opaque.colour;
    p.base = GetBaseVertexDataFromFloat3(p_opaque.base);
    p.sd = GetSpriteVertexDataFromFloat4(p_opaque.sd);
    p.position = p_opaque.position; // This copied the colour, so a pixel shader reading p.position got the colour
    return p;
}

float2 GetGuiTextureUV(GuiVertexOpaque v)
{
    float2 uv = lerp(v.base.xy, v.base.xy * global.guiScale.OOFontWidth, v.base.z);
    uv = lerp(uv * global.guiScale.OOSpriteWidth, uv, v.sd.w);
    return uv;
}

float3 GetEyePosition()
{
	return global.eye.xyz;
}

float4 Transform_Instance_To_World(float4 v)
{
	return mul(instance.modelToWorldMatrix, v);
}

// The model position is scaled along each model axis by instance.scale, see IBody.SetScale, and then transformed by the model matrix
float4 Transform_Instance_To_World_Scaled(float3 v)
{
    float4 hSv = float4(instance.scale * v, 1.0f);
	return mul(instance.modelToWorldMatrix, hSv);
}

float4x4 GetBoneMatrix(uint index)
{
	return boneMatrices[index];
}

// Linear blend skinning with up to four bones. Influences that are not used have a zero weight, and so contribute nothing.
// For directions (w = 0) this blends the rotated vectors, and the caller normalizes the result.
float4 Transform_Model_Vertices_Via_Bone_Weights(float4 v, BoneWeights_4Bones w)
{
	float4 result = mul(GetBoneMatrix(w.indices.x), v) * w.weights.x;
	result += mul(GetBoneMatrix(w.indices.y), v) * w.weights.y;
	result += mul(GetBoneMatrix(w.indices.z), v) * w.weights.z;
	result += mul(GetBoneMatrix(w.indices.w), v) * w.weights.w;
	return result;
}

float4 Project_World_To_Screen(float4 v)
{
	return mul(global.worldToScreenMatrix, v);
}

float4 Transform_World_To_Camera(float4 v)
{
	return mul(global.worldToCameraMatrix, v);
}

float4 Transform_World_To_ShadowBuffer(float4 v)
{
	return mul(light.worldToShadowBufferMatrix, v);
}

float4 Project_World_To_DepthBuffer(float4 v)
{
	return mul(drd.worldToScreen, v);
}

float4 ComputeWorldPosition(ObjectVertex v)
{
    return Transform_Instance_To_World_Scaled(v.modelPosition);
}

// A surface scaled by instance.scale has the normal of the model normal divided by the scale. A uniform scale gives back the model normal. The scale is positive
float3 ComputeWorldNormal(ObjectVertex v)
{
    float3 inverseScale = 1.0f / max(abs(instance.scale), float3(0.000001f, 0.000001f, 0.000001f));
    float3 scaledNormal = v.modelNormal.xyz * inverseScale;
    float lengthSq = dot(scaledNormal, scaledNormal);
    float3 modelNormal = (lengthSq > 0.0f) ? (scaledNormal * rsqrt(lengthSq)) : v.modelNormal.xyz;
    return Transform_Instance_To_World(float4(modelNormal, 0.0f)).xyz;
}

float4 SampleMaterialByVectors(float2 uv, float index, float4 colour)
{
    float3 uvw = float3(uv.xy, index);
	float4 texel = tx_materials.Sample(matSampler, uvw);
	float colourToTexelBlendFactor = colour.w;
	return float4(lerp(colour.xyz, texel.xyz, colourToTexelBlendFactor), 1.0f);
}

float SignedToUnsigned (float x)
{
	return (x + 1.0f) * 0.5f;
}

float3 SignedToUnsignedV3 (float3 p)
{
	return float3(SignedToUnsigned(p.x), SignedToUnsigned(p.y), SignedToUnsigned(p.z));
}

// Schlick's approximation of the Fresnel reflectance. cosTheta is the cosine of the angle between the view and the normal (or the half vector, for highlights)
float3 FresnelSchlick(float cosTheta, float3 F0)
{
	float k = pow(1.0f - saturate(cosTheta), 5.0f);
	return F0 + (1.0f - F0) * k;
}

// The Fresnel reflectance of the environment. Rough surfaces scatter the grazing reflection, so it rises only to the gloss, not to 1, at grazing angles (Lagarde's roughness term)
float3 GetEnvironmentFresnel(float NdotV, float3 F0, float gloss)
{
	float k = pow(1.0f - saturate(NdotV), 5.0f);
	return F0 + (max(saturate(gloss).xxx, F0) - F0) * k;
}

// Samples the environment in the mirror direction. The lower the gloss the blurrier the reflection: gloss 1 samples the top mip, a mirror image,
// and gloss 0 the smallest mip, which is about the average colour of the environment.
// The mip is (1 - gloss)^2 of the chain, as roughness is commonly squared to make it perceptually even: with 10 mips, gloss 0.15 is at mip 6.5 (soft, as for skin),
// gloss 0.4 at 3.2 (shapes readable, edges soft) and gloss 0.6 at 1.4 (nearly sharp). A linear curve put gloss 0.4 at 5.4, where mid gloss reflections are only colour.
// A cube texture without mips, such as one made from a material array, gives a mirror image at every gloss
float3 SampleEnvironment(float3 incident, float3 worldNormal, float gloss)
{
	float3 reflectionVector = normalize(reflect(incident, worldNormal.xyz));
	float3 r = float3(reflectionVector.x, reflectionVector.z, reflectionVector.y);

	uint width, height, numberOfMips;
	tx_cubeMap.GetDimensions(0, width, height, numberOfMips);
	float roughness = 1.0f - saturate(gloss);
	float lod = roughness * roughness * (float)(numberOfMips - 1);

	return tx_cubeMap.SampleLevel(envSampler, r, lod).xyz;
}

// Adds the reflection of the environment to the texel of a dielectric. The reflection's strength is the Fresnel reflectance, which is DIELECTRIC_F0 head on, rising at grazing angles,
// and the texel is scaled down by what is reflected. The gloss only sets how blurred the reflection is, see SampleEnvironment.
float4 ModulateWithEnvMap(float4 texel, float3 incident, float3 worldNormal, float gloss)
{
	float NdotV = dot(worldNormal, -incident);
	float3 F = GetEnvironmentFresnel(NdotV, DIELECTRIC_F0.xxx, gloss);
	float3 reflectionColor = SampleEnvironment(incident, worldNormal, gloss);
	return float4(texel.xyz * (1.0f - F) + reflectionColor * F, 1.0f);
}

float4 GetPointSpriteTexel(float2 uv, float4 colour)
{
	float r = dot(uv, uv);
	float intensity = 0.2f * clamp(1 - r, 0, 1);
	float4 texel = float4(colour.xyz, intensity * colour.w);
	return texel;
}

float GetClarityAcrossSpan(float3 cameraSpacePosition)
{
	float range = length(cameraSpacePosition.xyz);
	return exp(range * light.fogConstant);
}

float GetClarity(ObjectPixelVertex v)
{
    return GetClarityAcrossSpan(v.cameraSpacePosition.xyz);
}

float4 GetFontPixel(float3 uv_blend, float4 vertexColour)
{
	float fontIntensity = lerp(1.0f, tx_FontSprite.Sample(fontSampler, uv_blend.xy).x, uv_blend.z);
	return float4(vertexColour.xyz, fontIntensity);
}

float3 fade(float3 t)
{
    // f = 6t^5 - 15t^4 + 10t^3
    // if (t == 0 then f == 0)
    // if (t == 1 then f == 1)
    
    // df/dt = 30t^4 - 60t^3 + 30t^2. When t == 0 df/dt == 0 and when t = 1 df/dt = 0
    
    // f''(t) = df2/dt^2 = 120t^3 - 180t^2 + 60t. f''(0) =  0 and f''(1) = 0
    
    // Thus f has the property that it interpolates between 0 and 1 with t going from 0 to 1 and its first and second order derivatives are zero at the bounds    
    
    return t * t * t * (t * (t * 6 - 15) + 10);
}


float4 SampleMaterial(ObjectPixelVertex v)
{
    return SampleMaterialByVectors(v.uv_and_gloss.xy, v.textureIndices.x, v.colour);
}

// What the ORM map of a material gives the G-buffer. See SampleMaterialOrm
struct MaterialOrm
{
    float gloss;      // to colour.w of the G-buffer
    float metalness;  // to normal.w
    float occlusion;  // to depth.y: 1 - the ambient occlusion of the map, 0 unoccluded
};

// The ORM map of the material of the vertex (R = ambient occlusion, G = roughness, B = metallic, linear), found through the colour slice, see tx_materialOrmSlots.
// How the per vertex gloss and the map combine:
//   No ORM map:   gloss = the vertex gloss, metalness = 0, occlusion = 0. Exactly what the G-buffer shaders wrote before ORM maps, so materials without one look the same.
//   With an ORM map: gloss = saturate(vertex gloss * (1 - roughness)). The vertex gloss scales the smoothness of the map: a gloss of 1 shows the map as it is,
//                 0.5 halves its smoothness and 0 makes the surface fully rough. So scripts keep control of how glossy a material with an ORM map is.
//                 metalness = the B of the map. occlusion = 1 - the R of the map.
// The map is always sampled and the result chosen with a select, not a branch, as the slot can differ between the pixels of a quad, and a branch would put the
// gradient sample in varying flow control. With no ORM map the sample reads slice 0, or the unbound slot, and is discarded by the select
MaterialOrm SampleMaterialOrm(ObjectPixelVertex v)
{
    float vertexGloss = v.uv_and_gloss.z;

    // A negative colour slice is a vertex with no material, see MaterialVertexData::Untextured, which has no ORM map. Without this test the slice clamped to 0, and a flat coloured vertex took the metalness of material 0
    bool hasColourSlice = v.textureIndices.x > -0.5f;
    uint colourSlice = (uint) max(v.textureIndices.x + 0.5f, 0.0f);
    float ormSlot = tx_materialOrmSlots.Load((int)colourSlice);
    bool hasOrm = hasColourSlice && ormSlot >= 0.5f;

    float3 orm = tx_materialOrm.Sample(matSampler, float3(v.uv_and_gloss.xy, max(ormSlot - 1.0f, 0.0f))).xyz;

    MaterialOrm m;
    m.gloss = hasOrm ? saturate(vertexGloss * (1.0f - orm.y)) : vertexGloss;
    m.metalness = hasOrm ? saturate(orm.z) : 0.0f;
    m.occlusion = hasOrm ? saturate(1.0f - orm.x) : 0.0f;
    return m;
}

float3x3 CotangentFrame(float3 N, float3 worldPos, float2 uv)
{
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    float invmax = rsqrt(max(max(dot(T, T), dot(B, B)), 1e-20f));
    return float3x3(T * invmax, B * invmax, N);
}

float3 GetBumpedWorldNormal(ObjectPixelVertex p)
{
    float3 N = normalize(p.worldNormal.xyz);
    float2 uv = p.uv_and_gloss.xy;

    // Rebuild z from xy so two-channel BC5 maps (B = 0) work as well as RGB maps
    float3 tn;
    tn.xy = tx_normals.Sample(normalSampler, float3(uv, p.textureIndices.y)).xy * 2.0f - 1.0f;
    tn.z = sqrt(saturate(1.0f - dot(tn.xy, tn.xy)));
	// tn.y = -tn.y; // uncomment if the bumps look lit from the wrong side (OpenGL-convention map)

    float3x3 TBN = CotangentFrame(N, p.worldPosition, uv);
    float3 bumped = normalize(mul(tn, TBN)); // tn.x * T + tn.y * B + tn.z * N

    // A negative normal slice is a vertex with no normal map, see MaterialVertexData::Untextured. The slice clamps to 0 in the sample above, which is some other material's map, so the result is chosen with a select
    // rather than a branch around the sample, which takes screen space derivatives
    return p.textureIndices.y > -0.5f ? bumped : N;
}

// The thresholds of a 4x4 ordered (Bayer) dither, in sixteenths
static const float SCREEN_DOOR_BAYER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

// Screen door transparency of a translucent instance, such as a doll body seen through to its bones (IBody.SetTransparency). The G-buffer holds one surface a pixel, so a see through surface is drawn by
// discarding instance.transparency of its pixels in a 4x4 ordered dither, which shows what is behind it in those pixels. svPosition is the SV_POSITION of the pixel. An opaque instance, transparency 0, takes the branch
// round the dither, so it is drawn as it was. Call it before anything takes screen space derivatives, so the discarded pixels only become helper lanes
void ClipScreenDoor(float4 svPosition)
{
    [branch] if (instance.transparency > 0.0f)
    {
        uint2 cell = uint2(svPosition.xy) & uint2(3u, 3u);
        float threshold = (SCREEN_DOOR_BAYER4[cell.y * 4u + cell.x] + 0.5f) / 16.0f;
        clip(threshold - instance.transparency);
    }
}
