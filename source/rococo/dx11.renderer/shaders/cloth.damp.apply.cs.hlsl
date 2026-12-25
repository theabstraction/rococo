#include "cloth.api.hlsl"

StructuredBuffer<float4> meanVelocity : register(t0);
RWStructuredBuffer<GPUClothParticle> particles : register(u0);

[numthreads(CLOTH_THREAD_GROUP_SIZE, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint i = id.x;
    if (i >= particleCount || !(dt > 0.0f))
    {
        return;
    }

    GPUClothParticle p = particles[i];
    if (p.inverseMass <= 0.0f)
    {
        return;
    }

    float4 mv = meanVelocity[0];
    if (mv.w > 0.0f)
    {
        float3 mean = mv.xyz;
        float keepRelative = damping > 0.0f ? exp(-damping * dt) : 1.0f;
        float3 v = (p.position - p.previous) * (1.0f / dt);
        float3 vNew = mean + (v - mean) * keepRelative;
        p.previous = p.position - vNew * dt;
    }

    if (maxSpeed > 0.0f)
    {
        float maxStep = maxSpeed * dt;
        float3 step = p.position - p.previous;
        float len = length(step);
        if (len > maxStep && isfinite(len))
        {
            p.previous = p.position - step * (maxStep / len);
        }
    }

    particles[i] = p;
}
