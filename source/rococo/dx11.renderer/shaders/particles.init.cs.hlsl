// Empties the particle pool: every particle dies and its index goes onto the dead list. Run when the pool is created, resized or cleared, with the counters of the dead list and the
// first alive list set to 0 as the views are bound. See particles.api.hlsl
#define PARTICLE_COMPUTE
#include "particles.api.hlsl"

RWStructuredBuffer<GPUParticle> particles : register(u0);
AppendStructuredBuffer<uint> deadList : register(u1);

[numthreads(PARTICLE_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint index = id.x;
    if (index >= frameCapacity)
    {
        return;
    }

    GPUParticle p = (GPUParticle)0;
    particles[index] = p;
    deadList.Append(index);
}
