#include "cloth.api.hlsl"

StructuredBuffer<GPUClothParticle> particles : register(t0);
StructuredBuffer<GPUClothTriangle> triangles : register(t1);
RWStructuredBuffer<float4> triNormals : register(u0);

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
        (uint)tri.a >= particleCount || (uint)tri.b >= particleCount || (uint)tri.c >= particleCount)
    {
        triNormals[t] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float3 pa = particles[tri.a].position;
    float3 pb = particles[tri.b].position;
    float3 pc = particles[tri.c].position;
    triNormals[t] = float4(cross(pb - pa, pc - pa), 0.0f);
}
