#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particles : register(t0);
RWStructuredBuffer<float4> groupSums : register(u0);

groupshared float4 gsSum[CLOTH_THREAD_GROUP_SIZE];

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 dispatchId : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    float4 val = float4(0.0f, 0.0f, 0.0f, 0.0f);
    uint i = dispatchId.x;
    if (i < particleCount && dt > 0.0f)
    {
        GPUClothParticle p = particles[i];
        if (p.inverseMass > 0.0f)
        {
            float m = 1.0f / p.inverseMass;
            float3 v = (p.position - p.previous) * (1.0f / dt);
            val = float4(v * m, m);
        }
    }

    gsSum[groupIndex] = val;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = CLOTH_THREAD_GROUP_SIZE / 2; stride > 0; stride >>= 1)
    {
        if (groupIndex < stride)
        {
            gsSum[groupIndex] += gsSum[groupIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (groupIndex == 0)
    {
        groupSums[groupId.x] = gsSum[0];
    }
}
