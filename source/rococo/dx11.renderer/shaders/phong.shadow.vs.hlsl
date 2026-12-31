#include <mplat.api.hlsl>
#include "phong.api.hlsl"

struct ShadowOutVertex
{
    float4 position : SV_POSITION;
};

ShadowOutVertex main(ObjectVertex v, PhongSampleInput sampleIn)
{
    float3 modelPos;
    float3 modelNormal;
    EvalPhongSample(sampleIn, modelPos, modelNormal);

    float4 instancePos = Transform_Instance_To_World_Scaled(modelPos);

    ShadowOutVertex sv;
    sv.position = Project_World_To_DepthBuffer(instancePos);
    return sv;
}
