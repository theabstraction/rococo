// The other levels of the bloom chain, top down: the 13 tap downsample of the level above, read from tx_PostSource, into a level half its span. See Downsample13 in g.post.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.post.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    return float4(Downsample13(spec.uv, post.sourceTexelSize), 1.0f);
}
