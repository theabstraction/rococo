// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Shared GPU cloth physics structures and math for cloth.*.cs.hlsl.
// C++ twin: source/rococo/dx11.renderer/dx11.gpu.cloth.cpp and source/rococo/rococo.tailor/rococo.tailor.physics.cpp

#define CLOTH_THREAD_GROUP_SIZE 256

struct GPUClothParticle
{
    float3 position;
    float inverseMass;
    float3 previous;
    float radius;
    float floorPush;
    float3 pad;
};

struct GPUClothLink
{
    int other;
    float restLength;
    float stiffnessScale;
};

struct GPUClothTriangle
{
    int a;
    int b;
    int c;
    int pad;
};

struct GPUClothEdge
{
    int a;
    int b;
};

struct GPUClothCapsule
{
    float3 a;
    float radius;
    float3 b;
    float pad;
};

struct GPUClothTether
{
    float3 target;
    float stiffness;
    float maxDistance;
    float3 pad;
};

struct GPUClothChordDelta
{
    float3 posDelta;
    uint hit;
    float3 prevDelta;
    float pad;
};

cbuffer ClothParams : register(b0)
{
    uint particleCount;
    uint triangleCount;
    uint edgeCount;
    uint capsuleCount;

    float dt;
    float simTime;
    float sinceReset;
    float windRamp;

    float stiffness;
    float damping;
    float friction;
    float maxSpeed;

    float floorHeight;
    uint hasFloor;
    uint hasPinTargets;
    float pinFrac;

    uint hasTethers;
    uint hasSdf;
    uint hasPartitionPlane;
    float partitionGap;

    float3 partitionOrigin;
    float sdfInvStep;

    float3 partitionNormal;
    float sdfValidLimit;

    float3 sdfOrigin;
    float sdfMaxQuery;

    int3 sdfDims;
    float sdfClearance;

    float sdfInsideDepth;
    float windSpeed;
    float windYaw;
    float windGustiness;

    float windTurbulence;
    float windTurbulenceScale;
    float airDensity;
    float airNormalCoeff;

    float airTangentCoeff;
    uint groupCount;
    float pad0;
    float pad1;
};

// C++ twin: Maths::Particles::GetCurlNoise (via CurlOctave)
float3 ClothCurlOctave(float3 q, float phase)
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

float3 ClothCurlNoise(float3 p, float phase)
{
    float3 q2 = p * 2.07f + float3(5.2f, 1.3f, 7.7f);
    return 0.5f * (ClothCurlOctave(p, phase) + (0.5f * 2.07f) * ClothCurlOctave(q2, 1.31f * phase + 3.0f));
}

// C++ twin: Maths::Physics::GetGustingWindVelocity
float3 GetGustingWindVelocity(float3 p, float time)
{
    float gust = saturate(windGustiness);
    const float TWO_PI = 6.28318531f;

    float swell = 0.45f * sin(TWO_PI * 0.23f * time) + 0.30f * sin(TWO_PI * 0.61f * time + 1.3f) + 0.15f * sin(TWO_PI * 1.7f * time + 0.4f);
    float factor = max(0.0f, 1.0f + gust * swell);
    float veerRadians = 0.20943951f; // 12 degrees in radians
    float yaw = windYaw + gust * veerRadians * sin(TWO_PI * 0.11f * time + 0.7f);
    float3 steady = float3(cos(yaw), sin(yaw), 0.0f) * (windSpeed * factor);

    float turb = max(0.0f, windTurbulence) * (0.25f + gust) * abs(windSpeed);
    if (turb <= 0.0f)
    {
        return steady;
    }

    float3 swirl = ClothCurlNoise(p * windTurbulenceScale, 1.3f * time);
    return steady + swirl * turb;
}

// C++ twin: ParticleMeshCollider::SampleSdf (exact 8-corner Load with validLimit check and analytical gradient)
bool SampleClothSdf(Texture3D<float> sdfTex, float3 q, float reach, float depth, out float outDist, out float3 outNormal)
{
    outDist = 0.0f;
    outNormal = float3(0.0f, 0.0f, 1.0f);

    float3 g = (q - sdfOrigin) * sdfInvStep;
    if (!(g.x >= 0.0f && g.y >= 0.0f && g.z >= 0.0f &&
          g.x < (float)(sdfDims.x - 1) && g.y < (float)(sdfDims.y - 1) && g.z < (float)(sdfDims.z - 1)))
    {
        return false;
    }

    int3 i = (int3)g;
    float3 f = g - (float3)i;

    float c000 = sdfTex.Load(int4(i.x,     i.y,     i.z,     0));
    float c100 = sdfTex.Load(int4(i.x + 1, i.y,     i.z,     0));
    float c010 = sdfTex.Load(int4(i.x,     i.y + 1, i.z,     0));
    float c110 = sdfTex.Load(int4(i.x + 1, i.y + 1, i.z,     0));
    float c001 = sdfTex.Load(int4(i.x,     i.y,     i.z + 1, 0));
    float c101 = sdfTex.Load(int4(i.x + 1, i.y,     i.z + 1, 0));
    float c011 = sdfTex.Load(int4(i.x,     i.y + 1, i.z + 1, 0));
    float c111 = sdfTex.Load(int4(i.x + 1, i.y + 1, i.z + 1, 0));

    float limit = sdfValidLimit;
    if (c000 > limit || c100 > limit || c010 > limit || c110 > limit ||
        c001 > limit || c101 > limit || c011 > limit || c111 > limit)
    {
        return false;
    }

    float d00 = c000 + (c100 - c000) * f.x;
    float d10 = c010 + (c110 - c010) * f.x;
    float d01 = c001 + (c101 - c001) * f.x;
    float d11 = c011 + (c111 - c011) * f.x;
    float d0 = d00 + (d10 - d00) * f.y;
    float d1 = d01 + (d11 - d01) * f.y;
    float dist = d0 + (d1 - d0) * f.z;
    if (dist >= reach || dist < -depth)
    {
        return false;
    }

    float oneMinusFy = 1.0f - f.y;
    float oneMinusFz = 1.0f - f.z;
    float gradX = ((c100 - c000) * oneMinusFy + (c110 - c010) * f.y) * oneMinusFz +
                  ((c101 - c001) * oneMinusFy + (c111 - c011) * f.y) * f.z;
    float gradY = (d10 - d00) * oneMinusFz + (d11 - d01) * f.z;
    float gradZ = d1 - d0;
    float3 grad = float3(gradX, gradY, gradZ);
    float lenSq = dot(grad, grad);
    if (lenSq < 1.0e-12f)
    {
        return false;
    }

    outDist = dist;
    outNormal = grad * rsqrt(lenSq);
    return true;
}

// C++ twin: PushParticle (inelastic contact with Coulomb friction)
void PushClothParticle(inout GPUClothParticle p, float3 n, float depth, float mu)
{
    float speedIn = max(0.0f, -dot(p.position - p.previous, n));
    p.position += n * depth;
    float3 step = p.position - p.previous;
    float normalStep = dot(step, n);
    float3 slide = step - n * normalStep;
    float sliding = length(slide);
    float grip = mu * (depth + speedIn);
    float kept = sliding > grip ? (sliding - grip) / sliding : 0.0f;
    p.previous = p.position - slide * kept;
}
