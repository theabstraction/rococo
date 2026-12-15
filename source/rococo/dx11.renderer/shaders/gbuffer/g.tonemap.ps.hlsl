// The last HDR pass, which writes the output. Reads the HDR scene from tx_PostSource, texel for texel, scales it by the exposure, adds the bloom from tx_PostBloom when bloom is enabled,
// then tonemaps: Narkowicz's ACES fit, or a plain clamp. post.sourceTexelSize is the texel size of tx_PostBloom here, the top level of the bloom chain, for a last tent upsample
#include "..\mplat.api.hlsl"
#include "g.post.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    float3 c = SanitiseHDR(tx_PostSource.Load(int3(int2(spec.position.xy), 0)).xyz) * post.exposure;

    if (post.isBloomEnabled != 0u)
    {
        c += UpsampleTent9(tx_PostBloom, spec.uv, post.sourceTexelSize, post.upsampleRadius) * post.bloomScale;
    }

    float3 mapped;

    if (post.tonemapOperator == 1u)
    {
        mapped = saturate(c);
    }
    else
    {
        mapped = ToneMapACESFitted(c);
    }

    return float4(mapped, 1.0f);
}
