#include "cloth.api.hlsl"

StructuredBuffer<int> particleTriOffsets : register(t0);
StructuredBuffer<int> particleTris : register(t1);
StructuredBuffer<float4> triForceShare : register(t2);
RWStructuredBuffer<GPUClothParticle> particles : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;
    if (i >= particleCount)
    {
        return;
    }

    GPUClothParticle p = particles[i];
    if (p.inverseMass <= 0.0f)
    {
        return;
    }

    int start = particleTriOffsets[i];
    int end = particleTriOffsets[i + 1];
    float3 sum = float3(0.0f, 0.0f, 0.0f);
    for (int k = start; k < end; k++)
    {
        sum += triForceShare[particleTris[k]].xyz;
    }

    p.position += sum * p.inverseMass;
    particles[i] = p;
}
