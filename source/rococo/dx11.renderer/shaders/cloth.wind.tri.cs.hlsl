#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particles : register(t0);
StructuredBuffer<GPUClothTriangle> triangles : register(t1);
StructuredBuffer<float4> winds : register(t2);
RWStructuredBuffer<float4> triForceShare : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint t = id.x;
    if (t >= triangleCount)
    {
        return;
    }

    GPUClothTriangle tri = triangles[t];
    if (tri.a < 0 || tri.b < 0 || tri.c < 0 ||
        (uint)tri.a >= particleCount || (uint)tri.b >= particleCount || (uint)tri.c >= particleCount ||
        !(dt > 0.0f))
    {
        triForceShare[t] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    GPUClothParticle a = particles[tri.a];
    GPUClothParticle b = particles[tri.b];
    GPUClothParticle c = particles[tri.c];

    float3 cr = cross(b.position - a.position, c.position - a.position);
    float twiceArea = length(cr);
    if (!(twiceArea > 1.0e-12f))
    {
        triForceShare[t] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float3 n = cr * (1.0f / twiceArea);
    float area = 0.5f * twiceArea;
    float oneThirdOverDt = 1.0f / (3.0f * dt);

    float3 vel = ((a.position - a.previous) + (b.position - b.previous) + (c.position - c.previous)) * oneThirdOverDt;
    float3 w = (winds[tri.a].xyz + winds[tri.b].xyz + winds[tri.c].xyz) * (1.0f / 3.0f) - vel;
    float wn = dot(w, n);
    float3 wt = w - n * wn;
    float3 force = (n * (airNormalCoeff * abs(wn) * wn) + wt * (airTangentCoeff * length(wt))) * (0.5f * airDensity * area);
    if (!all(isfinite(force)))
    {
        triForceShare[t] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float3 share = force * ((1.0f / 3.0f) * dt * dt);
    triForceShare[t] = float4(share, 0.0f);
}
