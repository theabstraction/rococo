// Advances every live particle of the current alive list by a step: the laws of motion of its emitter (IntegrateParticle), collision with the scene in the G-buffer, then death by age
// or height. The dead go back onto the dead list, the living onto the next alive list and onto the draw list of their blend mode with their colour, size and rotation from the curves of
// their emitter. The dispatch covers the capacity, as the CPU does not know the alive count, and threads past aliveCount return at once. See particles.api.hlsl
#define PARTICLE_COMPUTE
#include "particles.api.hlsl"

StructuredBuffer<uint> aliveIn : register(t0);
Texture2D<float4> gDepth : register(t1);		// Linear view depth, 1 for the sky. See g.object.ps
Texture2D<float4> gNormal : register(t2);		// World normal
Texture2D<float4> gPosition : register(t3);		// World position

RWStructuredBuffer<GPUParticle> particles : register(u0);
AppendStructuredBuffer<uint> deadList : register(u1);
AppendStructuredBuffer<uint> aliveOut : register(u2);
AppendStructuredBuffer<GPUParticleDraw> drawAlpha : register(u3);
AppendStructuredBuffer<GPUParticleDraw> drawAdditive : register(u4);

// Bounces the particle off the surface of the G-buffer at its pixel, if the particle is on screen just behind that surface: at most frameDepthThickness behind it, as the G-buffer holds
// only the nearest surface and a particle further behind is in the space behind it. The surface is the plane of its world position and normal. Returns true if it collided
bool CollideWithDepth(inout float3 position, inout float3 velocity, float restitution, float friction)
{
    float4 clip = mul(frameWorldToScreen, float4(position, 1.0f));
    if (clip.w <= 0.01f)
    {
        return false;
    }

    float2 ndc = clip.xy / clip.w;
    if (any(abs(ndc) >= 1.0f))
    {
        return false;
    }

    int2 pixel = int2((ndc.x * 0.5f + 0.5f) * frameSpan.x, (0.5f - 0.5f * ndc.y) * frameSpan.y);
    float sceneDepth = gDepth.Load(int3(pixel, 0)).x;

    // The sky, which keeps the clear depth of exactly 1, see IsGBufferSky
    if (sceneDepth == 1.0f || sceneDepth <= 0)
    {
        return false;
    }

    float behind = clip.w - sceneDepth;
    if (behind < 0 || behind > frameDepthThickness)
    {
        return false;
    }

    float3 n = gNormal.Load(int3(pixel, 0)).xyz;
    float lenSq = dot(n, n);
    if (lenSq < 0.0001f)
    {
        return false;
    }

    n *= rsqrt(lenSq);
    float3 surface = gPosition.Load(int3(pixel, 0)).xyz;
    return CollideWithPlane(position, velocity, n, -dot(n, surface), restitution, friction);
}

uint PackHalf2(float a, float b)
{
    return f32tof16(a) | (f32tof16(b) << 16);
}

[numthreads(PARTICLE_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= aliveCount)
    {
        return;
    }

    uint index = aliveIn[id.x];
    GPUParticle p = particles[index];
    uint e = min(p.emitterIndex, (uint)(MAX_EMITTERS - 1));
    ParticlePhysics physics = emitters[e].physics;

    IntegrateParticle(p, physics, frameTime, frameDT);

    if ((physics.flags & PARTICLE_COLLIDE_DEPTH) && frameHasDepth != 0)
    {
        CollideWithDepth(p.position, p.velocity, physics.restitution, physics.friction);
    }

    bool isDead = p.age >= p.lifeSpan;
    if (physics.flags & PARTICLE_KILL_OUTSIDE_HEIGHTS)
    {
        isDead = isDead || p.position.z < physics.minHeight || p.position.z > physics.maxHeight;
    }

    if (isDead)
    {
        p.isAlive = 0;
        particles[index] = p;
        deadList.Append(index);
        return;
    }

    // Keep the rotation small, it is drawn from a half
    p.rotation = fmod(p.rotation, 6.28318530718f);
    particles[index] = p;
    aliveOut.Append(index);

    float t = RelativeLifeLeft(p.age, p.lifeSpan);
    float sizeScale, emissive;
    float4 colour = EvaluateSpectrum(e, t, sizeScale, emissive);
    colour.rgb *= emissive * emitters[e].emissive;

    GPUParticleDraw d;
    d.position = p.position;
    d.size = lerp(p.endSize, p.startSize, t) * sizeScale;
    d.colour = uint2(PackHalf2(colour.r, colour.g), PackHalf2(colour.b, saturate(colour.a)));
    d.rotationAndSoft = PackHalf2(p.rotation, emitters[e].softDistance);
    d.flags = (frameHasDepth != 0 ? PARTICLE_DRAW_HAS_DEPTH : 0);

    if (d.size <= 0 || colour.a <= 0)
    {
        return;
    }

    if (physics.flags & PARTICLE_ALPHA_BLEND)
    {
        d.flags |= PARTICLE_DRAW_ALPHA_BLEND;
        drawAlpha.Append(d);
    }
    else
    {
        drawAdditive.Append(d);
    }
}
