// The GPU particle system: the structs of the particle pool and the physics of the particles. Each function here has a C++ twin in Maths::Particles (rococo.maths.h), tested by
// rococo.maths.test, and each struct matches the C++ struct of the same purpose byte for byte, so keep them in step. Units are metres, seconds and radians, +z is up.
// The compute shaders, particles.init.cs, particles.emit.cs and particles.simulate.cs, define PARTICLE_COMPUTE before including this, which declares their constant buffers.
// The pool is a structured buffer of GPUParticle with a dead list of free indices and two alive lists, ping-ponged each frame, all append/consume buffers with hidden counters.
// The counts reach the shaders through CopyStructureCount into ParticleCounts, and the draw lists reach DrawInstancedIndirect the same way, so the CPU never waits on the GPU

#define MAX_SPECTRUM_KEYS 8
#define MAX_FORCE_FIELDS 8
#define MAX_EMITTERS 64
#define PARTICLE_THREAD_GROUP_SIZE 256

// The bits of ParticlePhysics.flags, see EParticlePhysicsFlags
#define PARTICLE_COLLIDE_GROUND 1
#define PARTICLE_COLLIDE_DEPTH 2
#define PARTICLE_HORIZONTAL_ATTRACTOR 4
#define PARTICLE_KILL_OUTSIDE_HEIGHTS 8
#define PARTICLE_ALPHA_BLEND 16

// The bits of GPUParticleDraw.flags
#define PARTICLE_DRAW_ALPHA_BLEND 1
#define PARTICLE_DRAW_HAS_DEPTH 2

// C++ twin: Maths::Particles::ParticleState, 64 bytes
struct GPUParticle
{
    float3 position;
    float age;
    float3 velocity;
    float lifeSpan;
    float heat;
    float rotation;
    float spin;
    uint emitterIndex;
    float startSize;
    float endSize;
    uint seed;
    uint isAlive;
};

// What the vertex shader needs of a live particle, written by particles.simulate.cs, 32 bytes. colour is rgba as four halves, rotationAndSoft the rotation and soft distance as two halves
struct GPUParticleDraw
{
    float3 position;
    float size;
    uint2 colour;
    uint rotationAndSoft;
    uint flags;
};

// C++ twin: Maths::Particles::ParticlePhysics, 96 bytes
struct ParticlePhysics
{
    float3 gravity;
    float linearDrag;
    float3 wind;
    float quadraticDrag;
    float3 attractor;
    float attractorForce;
    float buoyancy;
    float heatDecay;
    float turbulence;
    float turbulenceScale;
    float turbulenceSpeed;
    float groundHeight;
    float restitution;
    float friction;
    uint flags;
    float minHeight;
    float maxHeight;
    uint fieldMask;
};

// C++ twin: Maths::Particles::ForceField, 48 bytes
struct ForceField
{
    float3 centre;
    float radius;
    float3 axis;
    float swirl;
    float strength;
    float softening;
    float axialPull;
    float fieldPad;
};

// C++ twin: Maths::Particles::SpectrumKey, 32 bytes
struct SpectrumKey
{
    float4 colour;
    float relativeLifeLeft;
    float sizeScale;
    float emissive;
    float keyPad;
};

// C++ twin: Rococo::Graphics::GPUParticleEmitter, 480 bytes
struct GPUEmitter
{
    ParticlePhysics physics;

    float3 spawnCentre;
    float spawnRadius;
    float3 spawnExtent;
    uint emitFirst;

    float3 direction;
    float cosHalfAngle;
    float3 velocityJitter;
    uint emitCount;

    float minSpeed;
    float maxSpeed;
    float minLifeSpan;
    float maxLifeSpan;

    float minStartSize;
    float maxStartSize;
    float minEndSize;
    float maxEndSize;

    float minSpin;
    float maxSpin;
    float initialHeat;
    float attractorSpawnBlend;

    float softDistance;
    float emissive;
    uint numberOfKeys;
    uint seed;

    SpectrumKey keys[MAX_SPECTRUM_KEYS];
};

// C++ twin: Maths::Particles::ParticleHash, the PCG output permutation
uint ParticleHash(uint x)
{
    uint state = x * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// C++ twin: Maths::Particles::ToUnitFloat
float ToUnitFloat(uint hash)
{
    return (float)(hash >> 8) * (1.0f / 16777216.0f);
}

// The next uniform in [0, 1) of a random stream
float NextRandom(inout uint state)
{
    state = ParticleHash(state);
    return ToUnitFloat(state);
}

// One octave of the curl noise, the curl of the potential (sin(y + a) cos(1.3z + b), sin(1.1z + c) cos(0.9x + d), sin(1.2x + e) cos(1.05y + f)). C++ twin: CurlOctave
float3 CurlOctave(float3 q, float phase)
{
    float ya = q.y + phase;
    float zb = 1.3f * q.z + 0.71f * phase + 1.7f;
    float zc = 1.1f * q.z + 0.83f * phase + 2.9f;
    float xd = 0.9f * q.x + 1.13f * phase + 0.4f;
    float xe = 1.2f * q.x + 0.67f * phase + 4.1f;
    float yf = 1.05f * q.y + 0.97f * phase + 5.3f;

    return float3(
        -1.05f * sin(xe) * sin(yf) - 1.1f * cos(zc) * cos(xd),
        -1.3f * sin(ya) * sin(zb) - 1.2f * cos(xe) * cos(yf),
        -0.9f * sin(zc) * sin(xd) - cos(ya) * cos(zb));
}

// Divergence free noise of two octaves, components of the order of 1. C++ twin: Maths::Particles::GetCurlNoise
float3 CurlNoise(float3 p, float phase)
{
    float3 q2 = p * 2.07f + float3(5.2f, 1.3f, 7.7f);
    return 0.5f * (CurlOctave(p, phase) + (0.5f * 2.07f) * CurlOctave(q2, 1.31f * phase + 3.0f));
}

// C++ twin: Maths::Particles::GetForceFieldAcceleration
float3 ForceFieldAcceleration(ForceField field, float3 p)
{
    if (field.radius <= 0)
    {
        return float3(0, 0, 0);
    }

    float3 toCentre = field.centre - p;
    float r = length(toCentre);
    if (r >= field.radius)
    {
        return float3(0, 0, 0);
    }

    float fade = 1.0f - r / field.radius;
    fade *= fade;

    float softR = max(r, field.softening);
    float3 a = softR > 0 ? toCentre * (field.strength * fade / softR) : float3(0, 0, 0);

    float3 fromCentre = -toCentre;
    float3 perpendicular = fromCentre - field.axis * dot(fromCentre, field.axis);
    float rp = length(perpendicular);
    if (rp > 1.0e-6f)
    {
        a += cross(field.axis, perpendicular) * (field.swirl * fade / rp);
    }

    a += field.axis * (field.axialPull * fade);
    return a;
}

// C++ twin: Maths::Particles::CollideWithPlane
bool CollideWithPlane(inout float3 position, inout float3 velocity, float3 normal, float d, float restitution, float friction)
{
    float height = dot(normal, position) + d;
    if (height >= 0)
    {
        return false;
    }

    position -= normal * height;

    float vn = dot(normal, velocity);
    if (vn < 0)
    {
        float3 tangential = velocity - normal * vn;
        velocity = tangential * (1.0f - friction) - normal * (vn * restitution);
    }

    return true;
}

// C++ twin: Maths::Particles::GetOrthonormalBasis (Duff et al. 2017)
void OrthonormalBasis(float3 n, out float3 tangent, out float3 bitangent)
{
    float s = n.z >= 0 ? 1.0f : -1.0f;
    float a = -1.0f / (s + n.z);
    float b = n.x * n.y * a;
    tangent = float3(1.0f + s * n.x * n.x * a, s * b, -s * n.x);
    bitangent = float3(b, s + n.y * n.y * a, -n.y);
}

// C++ twin: Maths::Particles::GetConeDirection
float3 ConeDirection(float3 axis, float cosHalfAngle, float u1, float u2)
{
    float z = 1.0f - u1 * (1.0f - cosHalfAngle);
    float r = sqrt(max(0.0f, 1.0f - z * z));
    float phi = 6.28318530718f * u2;

    float3 t, b;
    OrthonormalBasis(axis, t, b);
    return t * (r * cos(phi)) + b * (r * sin(phi)) + axis * z;
}

// C++ twin: Maths::Particles::GetPointInBall
float3 PointInBall(float u1, float u2, float u3)
{
    return ConeDirection(float3(0, 0, 1), -1.0f, u1, u2) * pow(max(u3, 0.0f), 1.0f / 3.0f);
}

// C++ twin: Maths::Particles::GetRelativeLifeLeft
float RelativeLifeLeft(float age, float lifeSpan)
{
    return lifeSpan <= 0 ? 0.0f : saturate(1.0f - age / lifeSpan);
}

// C++ twin: Maths::Particles::GetSoftParticleFade
float SoftParticleFade(float sceneDepth, float particleDepth, float softDistance)
{
    float gap = sceneDepth - particleDepth;
    if (softDistance <= 0)
    {
        return gap > 0 ? 1.0f : 0.0f;
    }

    return saturate(gap / softDistance);
}

#ifdef PARTICLE_COMPUTE

// C++ twin: Rococo::Graphics::GPUParticleFrame
cbuffer ParticleFrame : register(b0)
{
    float4x4 frameWorldToScreen;
    float frameTime;
    float frameDT;
    uint frameCapacity;
    uint frameTotalEmit;
    uint frameNumberOfEmitters;
    uint frameNumberOfFields;
    uint frameSeed;
    uint frameHasDepth;
    float2 frameSpan;
    float frameDepthThickness;
    float framePadding;
    ForceField frameFields[MAX_FORCE_FIELDS];
}

cbuffer ParticleEmitters : register(b1)
{
    GPUEmitter emitters[MAX_EMITTERS];
}

// Filled by CopyStructureCount from the hidden counters of the dead list (offset 0) and the current alive list (offset 4)
cbuffer ParticleCounts : register(b2)
{
    uint deadCount;
    uint aliveCount;
    uint2 countsPad;
}

// C++ twin: Maths::Particles::GetParticleAcceleration, with the force fields of the frame
float3 ParticleAcceleration(GPUParticle p, ParticlePhysics physics, float time)
{
    float3 a = physics.gravity;
    a.z += physics.buoyancy * p.heat;

    if (physics.turbulence != 0)
    {
        a += CurlNoise(p.position * physics.turbulenceScale, time * physics.turbulenceSpeed) * physics.turbulence;
    }

    if (physics.attractorForce != 0)
    {
        float3 toAttractor = physics.attractor - p.position;
        float lenSq = dot(toAttractor, toAttractor);
        if (lenSq > 1.0e-12f)
        {
            float3 dir = toAttractor * rsqrt(lenSq);
            if (physics.flags & PARTICLE_HORIZONTAL_ATTRACTOR)
            {
                dir.z = 0;
            }

            a += dir * physics.attractorForce;
        }
    }

    [loop]
    for (uint i = 0; i < frameNumberOfFields; i++)
    {
        if (physics.fieldMask & (1u << i))
        {
            a += ForceFieldAcceleration(frameFields[i], p.position);
        }
    }

    return a;
}

// C++ twin: Maths::Particles::IntegrateParticle
void IntegrateParticle(inout GPUParticle p, ParticlePhysics physics, float time, float dt)
{
    float3 a = ParticleAcceleration(p, physics, time);

    float3 relative = p.velocity - physics.wind;
    float drag = physics.linearDrag + physics.quadraticDrag * length(relative);
    p.velocity = physics.wind + (relative + a * dt) * (1.0f / (1.0f + drag * dt));

    p.position += p.velocity * dt;
    p.heat *= exp(-physics.heatDecay * dt);
    p.age += dt;
    p.rotation += p.spin * dt;

    if (physics.flags & PARTICLE_COLLIDE_GROUND)
    {
        CollideWithPlane(p.position, p.velocity, float3(0, 0, 1), -physics.groundHeight, physics.restitution, physics.friction);
    }
}

// The curve of the emitter at the relative life left. C++ twin: Maths::Particles::EvaluateSpectrum. Gives the colour and opacity, and in sizeScale and emissive the other curves
float4 EvaluateSpectrum(uint e, float t, out float sizeScale, out float emissive)
{
    uint n = min(emitters[e].numberOfKeys, (uint)MAX_SPECTRUM_KEYS);
    if (n == 0)
    {
        sizeScale = 1.0f;
        emissive = 1.0f;
        return float4(1, 1, 1, 1);
    }

    SpectrumKey left = emitters[e].keys[0];
    SpectrumKey right = left;

    if (t > left.relativeLifeLeft)
    {
        [loop]
        for (uint i = 1; i < n; i++)
        {
            right = emitters[e].keys[i];
            if (t < right.relativeLifeLeft)
            {
                break;
            }

            left = right;
        }
    }

    float span = right.relativeLifeLeft - left.relativeLifeLeft;
    float f = span > 0 ? saturate((t - left.relativeLifeLeft) / span) : 0.0f;
    sizeScale = lerp(left.sizeScale, right.sizeScale, f);
    emissive = lerp(left.emissive, right.emissive, f);
    return lerp(left.colour, right.colour, f);
}

#endif
