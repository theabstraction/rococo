#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particles : register(t0);
RWStructuredBuffer<float4> winds : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;
    if (i >= particleCount)
    {
        return;
    }

    float3 w = GetGustingWindVelocity(particles[i].position, simTime) * windRamp;
    winds[i] = float4(w, 0.0f);
}
