// The bilateral blur of the compact AO target. Reads the target g.ssao.ps wrote from tx_AO and writes a second compact target of the same span, which g.final_pass.ps reads:
// the depth and normal of the centre unchanged, and the blurred visibility in w.
// It averages a 4x4 block of AO texels, offsets -2 to +1 about the centre. The kernel rotations of g.ssao.ps repeat in 4x4 tiles and any 4x4 block holds each rotation once,
// so on a flat surface the block average removes the rotation noise completely. Each texel is one 8 byte read of the compact target, mostly from the texture cache as
// neighbouring texels share their blocks, and no full resolution G-buffer read is made.
// A separable blur, a 4 wide row pass then a 4 tall column pass, would average the same 16 rotations on flat surfaces (ValidateAOSeparableTileAverage in rococo.maths.test),
// but with the compact target the 16 reads are cache hits, so it would save only the ALU of 8 weights per texel, at the cost of a third target, a second draw, an extra
// write and read of the target, and the cross shaped artefacts of a separated bilateral filter at edges. So the blur stays a single 4x4 pass.
// Each texel is weighted by how near its surface lies to the plane of the centre, and by how closely the normals agree, so that AO does not bleed across silhouettes
// or creases. Texels with no surface get no weight. The centre always has a weight of 1. See AOTexelWeight in g.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 aoTexel = int2(spec.position.xy);
    int2 maxTexel = int2(ao.targetSpan) - int2(1, 1);

    AOTexel c = LoadAOTexel(aoTexel);

    // g.ssao.ps wrote visibility 1 for these, and there is no surface to compare neighbours with
    if (!c.hasSurface)
    {
        return c.raw;
    }

    float sum = c.visibility;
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

            AOTexel s = LoadAOTexel(texel);
            float w = AOTexelWeight(s, c.position, c.normal, c.depth);
            sum += w * s.visibility;
            weightSum += w;
        }
    }

    return float4(c.raw.xyz, saturate(sum / weightSum));
}