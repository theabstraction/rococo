#include "mplat.api.hlsl"

// Despite the file name this shader skins with up to four bones. The name is kept so that the compiled shader path used by scripts stays the same.
ObjectPixelVertex main(ObjectVertex v, BoneWeights_4Bones weights)
{
	ObjectPixelVertex sv;

	float4 modelPos = Transform_Model_Vertices_Via_Bone_Weights(float4(v.modelPosition.xyz, 1.0f), weights);
	float4 modelNormal = Transform_Model_Vertices_Via_Bone_Weights(float4(v.modelNormal.xyz, 0.0f), weights);

	float4 worldPos = Transform_Instance_To_World(modelPos);
	sv.position = Project_World_To_Screen(worldPos);
	sv.worldNormal = normalize(Transform_Instance_To_World(modelNormal).xyz);
	sv.worldPosition = worldPos.xyz;
	sv.shadowPos = Transform_World_To_ShadowBuffer(worldPos);
	sv.cameraSpacePosition = Transform_World_To_Camera(worldPos);
	sv.uv_and_gloss.xy = v.uv.xy;
	sv.uv_and_gloss.z = v.colourNormalAndGloss.z;
	sv.textureIndices.x = v.colourNormalAndGloss.x;
	sv.textureIndices.y = v.colourNormalAndGloss.y;
	sv.colour = v.colour;
	return sv;
}
