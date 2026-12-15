#include <mplat.api.hlsl>

// The pixel shader of the shadow pass for alpha clipped doll sections, such as hair cards, so that they cast the shadows of their strands and not of solid cards.
// It discards the texels of the section colour map in tx_dollColour whose alpha is under the threshold of the doll G-buffer clip variants (DOLL_ALPHA_CLIP_THRESHOLD in doll.g.api.hlsl),
// so the shadow matches what the G-buffer draws. The shadow pass writes depth only, so nothing else is output. See shadow.clip.vs and skinned.shadow.clip.vs

static const float SHADOW_ALPHA_CLIP_THRESHOLD = 0.5f;

struct ShadowClipPixelVertex
{
	float4 position : SV_POSITION;
	float2 uv : TEXCOORD0;
};

void main(ShadowClipPixelVertex p)
{
	float alpha = tx_dollColour.Sample(matSampler, p.uv).w;
	clip(alpha - SHADOW_ALPHA_CLIP_THRESHOLD);
}
