#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particlesIn : register(t0);
StructuredBuffer<int> linkOffsets : register(t1);
StructuredBuffer<GPUClothLink> linkEntries : register(t2);
RWStructuredBuffer<GPUClothParticle> particlesOut : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;
    if (i >= particleCount)
    {
        return;
    }

    GPUClothParticle a = particlesIn[i];
    if (a.inverseMass <= 0.0f || !(stiffness > 0.0f))
    {
        particlesOut[i] = a;
        return;
    }

    float baseK = stiffness;
    int start = linkOffsets[i];
    int end = linkOffsets[i + 1];
    float3 sumCorr = float3(0.0f, 0.0f, 0.0f);
    int validCount = 0;

    for (int idx = start; idx < end; idx++)
    {
        GPUClothLink lk = linkEntries[idx];
        GPUClothParticle b = particlesIn[lk.other];
        float w = a.inverseMass + b.inverseMass;
        if (w <= 0.0f)
        {
            continue;
        }

        float3 ab = b.position - a.position;
        float d = length(ab);
        if (d < 1.0e-7f)
        {
            continue;
        }

        float lkK = min(baseK * lk.stiffnessScale, 1.0f);
        float3 correction = ab * (lkK * (d - lk.restLength) / (d * w));
        sumCorr += correction * a.inverseMass;
        validCount++;
    }

    if (validCount > 0)
    {
        a.position += sumCorr * (1.0f / (float)validCount);
    }

    particlesOut[i] = a;
}
