#include "mplat.api.hlsl"
#include "phong.api.hlsl"

ObjectPixelVertex main(ObjectVertex v, PhongSampleInput sampleIn)
{
    float3 modelPos;
    float3 modelNormal;
    EvalPhongSample(sampleIn, modelPos, modelNormal);

    ObjectVertex evalV = v;
    evalV.modelPosition = modelPos;
    evalV.modelNormal = modelNormal;

    ObjectPixelVertex sv;
    float4 worldPosition = ComputeWorldPosition(evalV);

    sv.position = Project_World_To_Screen(worldPosition);
    sv.worldNormal = ComputeWorldNormal(evalV);
    sv.worldPosition = worldPosition.xyz;
    sv.shadowPos = Transform_World_To_ShadowBuffer(worldPosition);
    sv.cameraSpacePosition = Transform_World_To_Camera(worldPosition);
    sv.uv_and_gloss.xy = v.uv.xy;
    sv.uv_and_gloss.z = v.colourNormalAndGloss.z;
    sv.textureIndices.x = v.colourNormalAndGloss.x;
    sv.textureIndices.y = v.colourNormalAndGloss.y;
    sv.colour = v.colour;
    return sv;
}
