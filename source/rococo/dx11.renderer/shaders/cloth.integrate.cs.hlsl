#include "cloth.api.hlsl"

StructuredBuffer<float4> pinStart : register(t0);
StructuredBuffer<float4> pinTargets : register(t1);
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

    if (hasPinTargets != 0 && p.inverseMass <= 0.0f)
    {
        p.previous = p.position;
        p.position = lerp(pinStart[i].xyz, pinTargets[i].xyz, pinFrac);
    }

    p.floorPush = 0.0f;
    if (p.inverseMass <= 0.0f)
    {
        p.previous = p.position;
    }
    else if (dt > 0.0f)
    {
        float3 now = p.position;
        float3 accel = float3(0.0f, 0.0f, -9.81f) * (dt * dt);
        p.position = now + (now - p.previous) + accel;
        p.previous = now;
    }

    particles[i] = p;
}
