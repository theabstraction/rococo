#include "cloth.api.hlsl"

StructuredBuffer<GPUClothTether> tethers : register(t0);
StructuredBuffer<GPUClothCapsule> capsules : register(t1);
Texture3D<float> sdfTex : register(t2);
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
    if (p.inverseMass <= 0.0f)
    {
        return;
    }

    // 1. Tethers
    if (hasTethers != 0)
    {
        GPUClothTether t = tethers[i];
        float3 delta = t.target - p.position;
        if (t.stiffness > 0.0f)
        {
            p.position += delta * t.stiffness;
            delta = t.target - p.position;
        }
        if (t.maxDistance > 0.0f)
        {
            float dSq = dot(delta, delta);
            if (dSq > t.maxDistance * t.maxDistance)
            {
                float d = sqrt(dSq);
                p.position = t.target - delta * (t.maxDistance / d);
            }
        }
    }

    float mu = max(0.0f, friction);

    // 2. Capsules
    for (uint k = 0; k < capsuleCount; k++)
    {
        GPUClothCapsule cap = capsules[k];
        float3 axis = cap.b - cap.a;
        float axisLenSq = dot(axis, axis);
        float s = axisLenSq > 1.0e-12f ? saturate(dot(p.position - cap.a, axis) / axisLenSq) : 0.0f;
        float3 nearest = cap.a + axis * s;
        float3 away = p.position - nearest;
        float reach = cap.radius + p.radius;
        float distSq = dot(away, away);
        if (distSq < reach * reach && distSq >= 1.0e-14f)
        {
            float dist = sqrt(distSq);
            float3 n = away * (1.0f / dist);
            PushClothParticle(p, n, reach - dist, mu);
        }
    }

    // 3. Mesh SDF
    if (hasSdf != 0)
    {
        float reach = sdfClearance > 0.0f ? sdfClearance : p.radius;
        if (max(reach, sdfInsideDepth) <= sdfMaxQuery)
        {
            float dist = 0.0f;
            float3 n = float3(0.0f, 0.0f, 1.0f);
            if (SampleClothSdf(sdfTex, p.position, reach, sdfInsideDepth, dist, n))
            {
                PushClothParticle(p, n, reach - dist, mu);
            }
        }
    }

    // 4. Floor
    if (hasFloor != 0)
    {
        float lowest = floorHeight + p.radius;
        if (p.position.z < lowest)
        {
            p.floorPush += lowest - p.position.z;
            p.position.z = lowest;
        }
    }

    particles[i] = p;
}
