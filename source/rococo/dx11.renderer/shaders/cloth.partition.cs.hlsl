#include "cloth.api.hlsl"

StructuredBuffer<int> partitionSides : register(t0);
RWStructuredBuffer<GPUClothParticle> particles : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;
    if (i >= particleCount)
    {
        return;
    }

    int side = partitionSides[i];
    GPUClothParticle p = particles[i];
    if (side == 0 || p.inverseMass <= 0.0f)
    {
        return;
    }

    float s = (float)side;
    float d = dot(p.position - partitionOrigin, partitionNormal) * s;
    if (d < partitionGap)
    {
        float3 push = partitionNormal * ((partitionGap - d) * s);
        p.position += push;
        float vIn = dot(p.position - p.previous, partitionNormal) * s;
        if (vIn < 0.0f)
        {
            p.previous += partitionNormal * (vIn * s);
        }
        particles[i] = p;
    }
}
