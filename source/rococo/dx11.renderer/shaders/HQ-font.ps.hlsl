#include "mplat.api.hlsl"

float4 main(GuiPixelVertexOpaque p_opaque) : SV_TARGET
{
    GuiPixelVertex p = ToGuiPixelVertex(p_opaque);
	float4 fontTexel = tx_GlyphArray.Sample(glyphSampler, float3(p.base.uv, p.sd.spriteIndex));
	// Straight alpha for the SrcAlpha, InvSrcAlpha blend: the glyph coverage, a gamma space grey level from GDI, scales the vertex alpha. The swap chain is UNORM, so blending is in gamma space, as GDI blends
	return float4(p.colour.xyz, saturate(p.colour.w * fontTexel.x));
}
