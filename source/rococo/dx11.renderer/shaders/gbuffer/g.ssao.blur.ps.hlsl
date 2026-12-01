// The bilateral blur of the AO target. Reads the raw AO of g.ssao.ps from tx_AO and writes the blurred AO to a second target of the same span, which g.final_pass.ps reads.
// It averages a 4x4 block of AO texels, offsets -2 to +1 about the centre. The kernel rotations of g.ssao.ps repeat in 4x4 tiles and any 4x4 block holds each rotation once,
// so on a flat surface the block average removes the rotation noise completely, in one pass and with one extra target. A separable blur would need two passes and a third
// target, and its 1D passes would each see only 4 of the 16 rotations.
// Each texel is weighted by how near the G-buffer pixel that stands for it lies to the plane of the centre, and by how closely the normals agree, so that AO does not bleed
// across silhouettes or creases. The centre always has a weight of 1. See AOTexelWeight in g.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.api.hlsl"

float main(GPixelSpec spec) : SV_TARGET
{
    int2 aoTexel = int2(spec.position.xy);
    int2 maxTexel = int2(ao.targetSpan) - int2(1, 1);

    float centreValue = tx_AO.Load(int3(aoTexel, 0)).x;

    int2 pixel = AOTexelToGPixel(aoTexel);
    float depth = tx_GBuffer_Depth.Load(int3(pixel, 0)).x;

    // g.ssao.ps wrote 1 for these, and there is no surface to compare neighbours with
    if (IsGBufferSky(depth) || depth >= ao.maxDistance || !(depth > 0.0f))
    {
        return centreValue;
    }

    float3 P = tx_GBuffer_Position.Load(int3(pixel, 0)).xyz;
    float3 shadedNormal = tx_GBuffer_Normal.Load(int3(pixel, 0)).xyz;

    float depthChange;
    float3 faceNormal = GetAOSurfaceNormal(pixel, P, depth, shadedNormal, depthChange);
    float3 centreNormal = SafeNormalize(shadedNormal, faceNormal);

    float sum = centreValue;
    float weightSum = 1.0f;

    [unroll]
    for (int dy = -2; dy <= 1; dy++)
    {
        [unroll]
        for (int dx = -2; dx <= 1; dx++)
        {
            if (dx == 0 && dy == 0)
            {
                continue;
            }

            // Clamping repeats edge texels at the borders of the target, which is harmless as they are weighted like any other
            int2 texel = clamp(aoTexel + int2(dx, dy), int2(0, 0), maxTexel);

            float w = AOTexelWeight(texel, P, faceNormal, centreNormal, depth);
            sum += w * tx_AO.Load(int3(texel, 0)).x;
            weightSum += w;
        }
    }

    return saturate(sum / weightSum);
}