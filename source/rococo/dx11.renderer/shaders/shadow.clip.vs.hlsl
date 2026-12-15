#include <mplat.api.hlsl>

// The unskinned vertex shader of the shadow pass for alpha clipped sections, as shadow.vs with the uv passed on to shadow.clip.ps. See skinned.shadow.clip.vs

struct ShadowClipOutVertex
{
	float4 position : SV_POSITION;
	float2 uv : TEXCOORD0;
};

ShadowClipOutVertex main(ObjectVertex v)
{
	float4 instancePos = Transform_Instance_To_World_Scaled(v.modelPosition);

	ShadowClipOutVertex sv;
	sv.position = Project_World_To_DepthBuffer(instancePos);
	sv.uv = v.uv.xy;
	return sv;
}
