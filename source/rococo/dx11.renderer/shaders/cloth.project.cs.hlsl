// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// One-shot particle project-out against the narrow-band 3D collider SDF, keeping projected particles at rest.
#include "cloth.api.hlsl"

Texture3D<float> sdfTex : register(t0);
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
    if (p.inverseMass <= 0.0f || hasSdf == 0)
    {
        return;
    }

    float reach = sdfClearance > 0.0f ? sdfClearance : p.radius;
    if (max(reach, sdfInsideDepth) > sdfMaxQuery)
    {
        return;
    }

    float dist = 0.0f;
    float3 n = float3(0.0f, 0.0f, 1.0f);
    if (SampleClothSdf(sdfTex, p.position, reach, sdfInsideDepth, dist, n))
    {
        p.position += n * (reach - dist);
        p.previous = p.position;
        particles[i] = p;
    }
}
