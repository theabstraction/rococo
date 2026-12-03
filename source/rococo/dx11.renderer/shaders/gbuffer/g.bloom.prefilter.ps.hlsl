// The first level of the bloom chain, half the span of the HDR scene: a 13 tap downsample of the HDR target with a Karis average in each box, scaled by the exposure,
// then the bright pass, which keeps only the part above post.threshold, with a quadratic soft knee. See Downsample13Karis and BloomThresholdFactor in g.post.api.hlsl.
// Reads the HDR scene from tx_PostSource, with post.sourceTexelSize its texel size
#include "..\mplat.api.hlsl"
#include "g.post.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    float3 c = Downsample13Karis(spec.uv, post.sourceTexelSize, post.exposure);
    float brightness = max(c.x, max(c.y, c.z));
    c *= BloomThresholdFactor(brightness, post.threshold, post.softKnee);
    return float4(min(c, float3(HDR_MAX, HDR_MAX, HDR_MAX)), 1.0f);
}
