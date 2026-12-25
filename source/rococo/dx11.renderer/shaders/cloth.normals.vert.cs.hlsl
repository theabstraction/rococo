#include "cloth.api.hlsl"

StructuredBuffer<int> particleTriOffsets : register(t0);
StructuredBuffer<int> particleTris : register(t1);
StructuredBuffer<float4> triNormals : register(t2);
RWStructuredBuffer<float4> normalsOut : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;
    if (i >= particleCount)
    {
        return;
    }

    int start = particleTriOffsets[i];
    int end = particleTriOffsets[i + 1];
    float3 sum = float3(0.0f, 0.0f, 0.0f);
    for (int k = start; k < end; k++)
    {
        sum += triNormals[particleTris[k]].xyz;
    }

    float len = length(sum);
    float3 n = (len > 1.0e-12f && isfinite(len)) ? sum * (1.0f / len) : float3(1.0f, 0.0f, 0.0f);
    normalsOut[i] = float4(n, 0.0f);
}
