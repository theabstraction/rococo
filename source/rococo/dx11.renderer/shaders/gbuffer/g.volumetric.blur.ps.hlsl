// One pass of the separable depth aware blur of the fog target, along x when fog.blurIsVertical is 0 and along y when it is 1. It reads tx_Fog and writes the blurred fog to the render target,
// which RAL_G_Buffer_3D_Object_Renderer::RenderVolumetricFog does twice: x from the raw fog target into the blur target, then y back. The march dithers its samples, one step in each texel,
// and this smooths that noise over (2 * fog.blurRadius + 1) texels each way. Each tap has the Gaussian weight of its offset (Maths::VolumetricFog::GetFogBlurTapWeight) times how near its
// depth is to the centre's (FogDepthWeight), so fog does not bleed across silhouettes, and the sky never mixes with surfaces. It reads the G-buffer depth, as the upsample does
#include "..\mplat.api.hlsl"
#include "g.api.hlsl"
#include "g.volumetric.api.hlsl"

static const int FOG_MAX_BLUR_RADIUS = 3;

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 texel = int2(spec.position.xy);
    int2 fogMax = max(int2(fog.fogSpan) - int2(1, 1), int2(0, 0));
    int2 axis = fog.blurIsVertical != 0 ? int2(0, 1) : int2(1, 0);
    int radius = clamp(int(fog.blurRadius), 0, FOG_MAX_BLUR_RADIUS);

    float centreDepth = GetFogDepth(FogTexelToGPixel(texel));
    float4 centre = tx_Fog.Load(int3(texel, 0));

    float4 sum = centre;
    float weightSum = 1.0f;

    float sigma = 0.5f * float(radius) + 0.5f;

    [loop]
    for (int o = 1; o <= radius; o++)
    {
        float x = float(o) / sigma;
        float tapWeight = exp(-0.5f * x * x);

        [unroll]
        for (int side = 0; side < 2; side++)
        {
            int2 t = texel + axis * (side == 0 ? -o : o);

            // A tap beyond the edge of the target is skipped, rather than clamped, which would count the edge texel twice
            bool isInside = all(t >= int2(0, 0)) && all(t <= fogMax);
            int2 tc = clamp(t, int2(0, 0), fogMax);

            float w = tapWeight * FogDepthWeight(GetFogDepth(FogTexelToGPixel(tc)), centreDepth);
            w = isInside ? w : 0.0f;

            sum += tx_Fog.Load(int3(tc, 0)) * w;
            weightSum += w;
        }
    }

    return sum / weightSum;
}
