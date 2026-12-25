#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particles : register(t0);
StructuredBuffer<GPUClothEdge> edges : register(t1);
Texture3D<float> sdfTex : register(t2);
RWStructuredBuffer<GPUClothChordDelta> edgeDeltas : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint e = id.x;
    if (e >= edgeCount)
    {
        return;
    }

    GPUClothChordDelta outDelta;
    outDelta.posDelta = float3(0.0f, 0.0f, 0.0f);
    outDelta.hit = 0;
    outDelta.prevDelta = float3(0.0f, 0.0f, 0.0f);
    outDelta.pad = 0.0f;

    GPUClothEdge edge = edges[e];
    if (edge.a < 0 || edge.b < 0 || (uint)edge.a >= particleCount || (uint)edge.b >= particleCount || edge.a == edge.b)
    {
        edgeDeltas[e] = outDelta;
        return;
    }

    GPUClothParticle pa = particles[edge.a];
    GPUClothParticle pb = particles[edge.b];
    float sumW = max(0.0f, pa.inverseMass) + max(0.0f, pb.inverseMass);
    if (sumW <= 0.0f)
    {
        edgeDeltas[e] = outDelta;
        return;
    }

    float3 middle = (pa.position + pb.position) * 0.5f;
    float3 middleStep = ((pa.position - pa.previous) + (pb.position - pb.previous)) * 0.5f;
    float reach = sdfClearance > 0.0f ? sdfClearance : pa.radius;
    if (max(reach, sdfInsideDepth) > sdfMaxQuery)
    {
        edgeDeltas[e] = outDelta;
        return;
    }

    float dist = 0.0f;
    float3 n = float3(0.0f, 0.0f, 1.0f);
    if (!SampleClothSdf(sdfTex, middle, reach, sdfInsideDepth, dist, n))
    {
        edgeDeltas[e] = outDelta;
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

    float invSumW = 2.0f / sumW;
    outDelta.posDelta = n * (push * invSumW);
    outDelta.prevDelta = (n * push + (middleStep - keptStep)) * invSumW;
    outDelta.hit = 1;
    edgeDeltas[e] = outDelta;
}
