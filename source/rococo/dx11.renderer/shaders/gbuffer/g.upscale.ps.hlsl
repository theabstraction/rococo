// Stretches the 3D image of a scaled frame, the tonemapped and anti-aliased colour in tx_PostSource, over the whole of the render target, which is larger than it. See ERenderScale in rococo.renderer.types.h
// It reads with postSampler, linear and clamped, so the stretch is bilinear: the uv of the fullscreen quad runs 0 to 1 over the output, so it samples the texel centres of the scene as bilinear filtering of a stretched image does.
// It is run by RenderUpscale in RAL.g-buffer.renderer.cpp after the tonemap and the anti-aliasing and before the GUI, overlays and text, which are drawn over the output at its own resolution and are never scaled
#include "..\mplat.api.hlsl"
#include "g.post.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    return float4(SamplePostSource(spec.uv), 1.0f);
}
