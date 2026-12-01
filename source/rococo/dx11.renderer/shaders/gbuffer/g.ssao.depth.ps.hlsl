// The tap depth target of the half resolution SSAO pass. Writes one 16 bit float per AO texel: the linear view depth of the texel's representative G-buffer pixel
// (AOTexelToGPixel, the same pixel g.ssao.ps takes its centre from), or 0 where there is no surface. g.ssao.ps reads it from tx_AOTapDepth for its kernel taps, which
// then touch a quarter of the texels of the full resolution depth target at half the bytes each, so the scattered tap reads stay in the texture caches.
// Nearest rather than min, max or a min/max checkerboard: a tap is compared with the depth of the nearest representative pixel, at most 1 G-buffer pixel away on each axis,
// so on a plane the error is symmetric and bounded by twice the depth change per pixel, which the tap bias covers (Maths::AmbientOcclusion::GetTapBias). Min or max of the 2x2
// block add up to the whole block's depth spread with one sign, which on floors seen at grazing angles either speckles the plane with self-occlusion
// or removes contact shadows, and a checkerboard of the two alternates that bias between texels, which the 4x4 blur would mix with the rotation noise rather than cancel.
// Depths beyond the range of a 16 bit float are clamped to AO_TAP_DEPTH_MAX, which is still beyond ao.maxDistance, so such surfaces stay unoccluding behind any sample.
// Run by RAL_G_Buffer_3D_Object_Renderer::RenderSSAOTapDepth in RAL.g-buffer.renderer.cpp only when ao.downscale is 2. At full resolution g.ssao.ps reads the G-buffer depth
#include "..\mplat.api.hlsl"
#include "g.api.hlsl"

static const float AO_TAP_DEPTH_MAX = 65000.0f;

float main(GPixelSpec spec) : SV_TARGET
{
    int2 pixel = AOTexelToGPixel(int2(spec.position.xy));
    float depth = tx_GBuffer_Depth.Load(int3(pixel, 0)).x;

    if (IsGBufferSky(depth) || !(depth > 0.0f))
    {
        return 0.0f;
    }

    return min(depth, AO_TAP_DEPTH_MAX);
}
