#include "cloth.api.hlsl"

StructuredBuffer<int> incidentOffsets : register(t0);
StructuredBuffer<int> incidentIndices : register(t1);
StructuredBuffer<GPUClothChordDelta> chordDeltas : register(t2);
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

    int start = incidentOffsets[i];
    int end = incidentOffsets[i + 1];
    float3 sumPos = float3(0.0f, 0.0f, 0.0f);
    float3 sumPrev = float3(0.0f, 0.0f, 0.0f);
    uint hits = 0;

    for (int k = start; k < end; k++)
    {
        GPUClothChordDelta d = chordDeltas[incidentIndices[k]];
        if (d.hit != 0)
        {
            sumPos += d.posDelta;
            sumPrev += d.prevDelta;
            hits++;
        }
    }

    if (hits > 0)
    {
        float scale = p.inverseMass / (float)hits;
        p.position += sumPos * scale;
        p.previous += sumPrev * scale;
        particles[i] = p;
    }
}
