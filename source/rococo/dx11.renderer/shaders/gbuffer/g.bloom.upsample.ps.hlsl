// The way back up the bloom chain, bottom up: a 3x3 tent of the smaller level, read from tx_PostSource, added to the level above it with additive blending.
// After the last upsample the top level holds its own blur plus the blurs of every level below it, which g.tonemap.ps adds to the scene. See UpsampleTent9 in g.post.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.post.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    return float4(UpsampleTent9(tx_PostSource, spec.uv, post.sourceTexelSize, post.upsampleRadius), 1.0f);
}
