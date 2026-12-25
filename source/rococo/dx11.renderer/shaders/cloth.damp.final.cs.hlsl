#include "cloth.api.hlsl"

StructuredBuffer<float4> groupSums : register(t0);
RWStructuredBuffer<float4> meanVelocity : register(u0);

groupshared float4 gsSum[CLOTH_THREAD_GROUP_SIZE];

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint groupIndex : SV_GroupIndex)
{
    float4 acc = float4(0.0f, 0.0f, 0.0f, 0.0f);
    for (uint idx = groupIndex; idx < groupCount; idx += CLOTH_THREAD_GROUP_SIZE)
    {
        acc += groupSums[idx];
    }

    gsSum[groupIndex] = acc;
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
        float total = gsSum[0].w;
        float3 mean = total > 0.0f ? gsSum[0].xyz * (1.0f / total) : float3(0.0f, 0.0f, 0.0f);
        meanVelocity[0] = float4(mean, total);
    }
}
