#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particles : register(t0);
StructuredBuffer<GPUClothTriangle> triangles : register(t1);
Texture3D<float> sdfTex : register(t2);
RWStructuredBuffer<GPUClothChordDelta> triDeltas : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint t = id.x;
    if (t >= triangleCount)
    {
        return;
    }

    GPUClothChordDelta outDelta;
    outDelta.posDelta = float3(0.0f, 0.0f, 0.0f);
    outDelta.hit = 0;
    outDelta.prevDelta = float3(0.0f, 0.0f, 0.0f);
    outDelta.pad = 0.0f;

    GPUClothTriangle tri = triangles[t];
    if (tri.a < 0 || tri.b < 0 || tri.c < 0 ||
        (uint)tri.a >= particleCount || (uint)tri.b >= particleCount || (uint)tri.c >= particleCount ||
        tri.a == tri.b || tri.b == tri.c || tri.a == tri.c)
    {
        triDeltas[t] = outDelta;
        return;
    }

    GPUClothParticle pa = particles[tri.a];
    GPUClothParticle pb = particles[tri.b];
    GPUClothParticle pc = particles[tri.c];
    float sumW = max(0.0f, pa.inverseMass) + max(0.0f, pb.inverseMass) + max(0.0f, pc.inverseMass);
    if (sumW <= 0.0f)
    {
        triDeltas[t] = outDelta;
        return;
    }

    float3 middle = (pa.position + pb.position + pc.position) * (1.0f / 3.0f);
    float3 middleStep = ((pa.position - pa.previous) + (pb.position - pb.previous) + (pc.position - pc.previous)) * (1.0f / 3.0f);
    float reach = sdfClearance > 0.0f ? sdfClearance : pa.radius;
    if (max(reach, sdfInsideDepth) > sdfMaxQuery)
    {
        triDeltas[t] = outDelta;
        return;
    }

    float dist = 0.0f;
    float3 n = float3(0.0f, 0.0f, 1.0f);
    if (!SampleClothSdf(sdfTex, middle, reach, sdfInsideDepth, dist, n))
    {
        triDeltas[t] = outDelta;
        return;
    }

    float push = reach - dist;
    float mu = max(0.0f, friction);
    float speedIn = max(0.0f, -dot(middleStep, n));
    float3 movedStep = middleStep + n * push;
    float3 slide = movedStep - n * dot(movedStep, n);
    float sliding = length(slide);
    float grip = mu * (push + speedIn);
    float3 keptStep = slide * (sliding > grip ? (sliding - grip) / sliding : 0.0f);

    float invSumW = 3.0f / sumW;
    outDelta.posDelta = n * (push * invSumW);
    outDelta.prevDelta = (n * push + (middleStep - keptStep)) * invSumW;
    outDelta.hit = 1;
    triDeltas[t] = outDelta;
}
