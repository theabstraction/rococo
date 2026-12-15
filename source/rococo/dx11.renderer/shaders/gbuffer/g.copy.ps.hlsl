// Copies tx_PostSource, texel for texel, into the render target, which must have the same span. The fluid forward pass reads the copy of the HDR target while it draws into the HDR target
#include "..\mplat.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
	return tx_PostSource.Load(int3(int2(spec.position.xy), 0));
}
