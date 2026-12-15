// Emits the particles of the frame: thread i, below the sum of the emitCount of the emitters and below the count of the dead list, takes an index off the dead list, starts the particle
// there with the spawn rules of its emitter and appends the index to the current alive list. The emitters own consecutive runs of threads from their emitFirst. See particles.api.hlsl
#define PARTICLE_COMPUTE
#include "particles.api.hlsl"

RWStructuredBuffer<GPUParticle> particles : register(u0);
ConsumeStructuredBuffer<uint> deadList : register(u1);
AppendStructuredBuffer<uint> aliveList : register(u2);

[numthreads(PARTICLE_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;

    // C++ twin of the guard: Maths::Particles::GetEmitBudget. Consuming from an empty consume buffer is undefined, so no more threads consume than the dead list holds
    if (i >= min(frameTotalEmit, deadCount))
    {
        return;
    }

    uint e = MAX_EMITTERS;

    [loop]
    for (uint k = 0; k < frameNumberOfEmitters; k++)
    {
        uint first = emitters[k].emitFirst;
        if (i >= first && i < first + emitters[k].emitCount)
        {
            e = k;
            break;
        }
    }

    if (e == MAX_EMITTERS)
    {
        return;
    }

    GPUEmitter em = emitters[e];

    uint rng = ParticleHash(i ^ ParticleHash(frameSeed ^ (em.seed * 0x9E3779B9u)));

    float3 jitterBox = float3(NextRandom(rng), NextRandom(rng), NextRandom(rng)) * 2.0f - 1.0f;
    float3 ball = PointInBall(NextRandom(rng), NextRandom(rng), NextRandom(rng));

    GPUParticle p;
    p.position = em.spawnCentre + em.spawnExtent * jitterBox + ball * em.spawnRadius;

    float u1 = NextRandom(rng);
    float u2 = NextRandom(rng);
    float3 dir = ConeDirection(em.direction, em.cosHalfAngle, u1, u2);
    float speed = lerp(em.minSpeed, em.maxSpeed, NextRandom(rng));
    float3 jitterVelocity = float3(NextRandom(rng), NextRandom(rng), NextRandom(rng)) * 2.0f - 1.0f;
    p.velocity = dir * speed + em.velocityJitter * jitterVelocity;

    // The CPU candle flame started each fireball 30% of the way from its jet velocity to the vector to the attractor
    p.velocity = lerp(p.velocity, em.physics.attractor - p.position, em.attractorSpawnBlend);

    p.age = 0;
    p.lifeSpan = max(lerp(em.minLifeSpan, em.maxLifeSpan, NextRandom(rng)), 0.001f);
    p.heat = em.initialHeat;
    p.rotation = 6.28318530718f * NextRandom(rng);
    p.spin = lerp(em.minSpin, em.maxSpin, NextRandom(rng));
    p.emitterIndex = e;
    p.startSize = lerp(em.minStartSize, em.maxStartSize, NextRandom(rng));
    p.endSize = lerp(em.minEndSize, em.maxEndSize, NextRandom(rng));
    p.seed = rng;
    p.isAlive = 1;

    uint index = deadList.Consume();
    particles[index] = p;
    aliveList.Append(index);
}
