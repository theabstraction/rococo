#include <mplat.api.hlsl>

// Shadow pass of the Animatrix generated hair strip, whose colour map is R8G8_UNORM: R 0 is transparent, 1..255 the main colour scale.
// The coverage is filtered by hand, ignoring transparent texels, as in the scales variant of the doll pixel shader, so the shadow matches what the G-buffer draws.
// Used only by sections with a hair palette, see RAL::RALMeshSection::hairPalette. Other clipped sections keep shadow.clip.ps

#include "hair.scales.api.hlsl"

struct ShadowClipPixelVertex
{
	float4 position : SV_POSITION;
	float2 uv : TEXCOORD0;
};

void main(ShadowClipPixelVertex p)
{
	HairScaleSample s = SampleHairScales(p.uv);
	clip(s.coverage - 0.5f);
}
