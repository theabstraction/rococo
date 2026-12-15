#include <mplat.api.hlsl>

// The skinned vertex shader of the shadow pass for alpha clipped doll sections, such as hair cards. As skinned.shadow.vs, with the uv passed on to shadow.clip.ps,
// which discards the texels of the colour map whose alpha is under the doll clip threshold. Chosen per section by DrawSections in RAL.g-buffer.renderer.cpp, see RAL::RALMeshSection::isAlphaClipped

struct ShadowClipOutVertex
{
	float4 position : SV_POSITION;
	float2 uv : TEXCOORD0;
};

ShadowClipOutVertex main(ObjectVertex v, BoneWeights_4Bones weights)
{
	float4 modelPos = Transform_Model_Vertices_Via_Bone_Weights(float4(v.modelPosition.xyz, 1.0f), weights);
	float4 worldPos = Transform_Instance_To_World(modelPos);

	ShadowClipOutVertex sv;
	sv.position = Project_World_To_DepthBuffer(worldPos);
	sv.uv = v.uv.xy;
	return sv;
}
