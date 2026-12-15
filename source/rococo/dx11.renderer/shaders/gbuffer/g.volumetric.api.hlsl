// Helpers of the volumetric fog, shared by g.volumetric.ps.hlsl, which ray marches the fog, and g.final_pass.ps.hlsl, which upsamples it and applies it. It is not compiled by itself,
// as the name does not end in .ps.hlsl. Each function with a C++ twin in Maths::VolumetricFog, rococo.maths.h, must be kept in step with it
#ifndef G_VOLUMETRIC_API_HLSL
#define G_VOLUMETRIC_API_HLSL

#include "..\mplat.types.hlsl"
#include "g.api.hlsl"

// The linear depth that the fog passes give the sky and pixels with no surface, so that the upsample never mixes them with surfaces
static const float FOG_SKY_DEPTH = 1.0e6f;

// (1 - g^2) / (4 pi (1 + g^2 - 2 g cosTheta)^1.5), where theta is the angle between the direction the light travels and the direction it is scattered in. g is clamped to [-0.99, 0.99].
// C++ twin: Maths::VolumetricFog::GetHenyeyGreensteinPhase
float HenyeyGreensteinPhase(float cosTheta, float g)
{
    float c = clamp(cosTheta, -1.0f, 1.0f);
    float k = clamp(g, -0.99f, 0.99f);
    float k2 = k * k;
    float denominator = max(1.0f + k2 - 2.0f * k * c, 1.0e-6f);
    return (1.0f - k2) / (4.0f * PI * denominator * sqrt(denominator));
}

// The optical depth from start to end through fog of extinction density * exp(-heightFalloff * (z - baseHeight)), the exact integral. C++ twin: Maths::VolumetricFog::GetHeightFogOpticalDepth.
// Both shapes are evaluated, as fxc evaluates both sides of ?:, and the exact one is finite for any a, so the series only replaces it where it loses precision
float HeightFogOpticalDepth(float3 start, float3 end, float density, float heightFalloff, float baseHeight)
{
    float len = length(end - start);
    float k = max(heightFalloff, 0.0f);
    float exponent = min(-k * (start.z - baseHeight), 40.0f);
    float a = k * (end.z - start.z);
    float safeA = abs(a) < 1.0e-3f ? 1.0e-3f : a;
    float exact = (1.0f - exp(-safeA)) / safeA;
    float series = 1.0f - 0.5f * a + a * a * (1.0f / 6.0f);
    float shape = abs(a) < 1.0e-3f ? series : exact;
    return density > 0.0f ? density * exp(exponent) * len * shape : 0.0f;
}

// The G-buffer pixel whose depth the fog texel ray marches to: at fog.downscale 2 the lower right of its 2x2 block, as AOTexelToGPixel picks for AO. Only its depth is used: the ray goes
// through the centre of the block, see FogTexelCentreUV
int2 FogTexelToGPixel(int2 fogTexel)
{
    int2 gSpan = int2(fog.gBufferSpan);
    int scale = int(max(fog.downscale, 1u));
    int2 pixel = fogTexel * scale + int2(scale >> 1, scale >> 1);
    return clamp(pixel, int2(0, 0), gSpan - int2(1, 1));
}

// The UV, in the G-buffer, of the centre of the block of pixels that the fog texel stands for, scale * t + scale / 2 in pixel units. C++ twin: Maths::VolumetricFog::GetFogTexelCentre
float2 FogTexelCentreUV(int2 fogTexel)
{
    float scale = float(max(fog.downscale, 1u));
    return saturate((float2(fogTexel) * scale + 0.5f * scale) / fog.gBufferSpan);
}

// The linear depth of a G-buffer pixel, with the sky and pixels with no surface at FOG_SKY_DEPTH
float GetFogDepth(int2 pixel)
{
    float depth = tx_GBuffer_Depth.Load(int3(pixel, 0)).x;
    return (IsGBufferSky(depth) || !(depth > 0.0f)) ? FOG_SKY_DEPTH : depth;
}

// The weight of a fog texel of the given depth for a pixel of the given depth: 1 at the same depth, falling with the difference relative to the depth
float FogDepthWeight(float texelDepth, float pixelDepth)
{
    float tolerance = max(fog.depthTolerance, 1.0e-3f) * max(pixelDepth, 1.0e-3f);
    return exp(-abs(texelDepth - pixelDepth) / tolerance);
}

// The fog of the G-buffer pixel: the 2x2 fog texels around it, weighted bilinearly and by how near the depths of their representative pixels are to the pixel's depth, so that fog
// does not bleed across silhouettes. rgb is the light the fog scatters towards the eye and a the transmittance. With fog.downscale 1 it is the fog texel of the pixel
float4 SampleVolumetricFog(int2 pixel, float pixelDepth)
{
    int scale = int(max(fog.downscale, 1u));
    int2 fogMax = max(int2(fog.fogSpan) - int2(1, 1), int2(0, 0));

    // Fog texel t is marched through the centre of its block of scale x scale pixels, at scale * t + scale / 2 in pixel units where pixel p covers [p, p + 1), see g.volumetric.ps.
    // The centre of pixel p is at p + 1/2, so the pixel reads the fog at texel coordinate (p + 1/2 - scale / 2) / scale. At scale 2 every pixel reads a quarter and three quarters of two texels,
    // never one texel whole, so the texels' noise is smoothed alike everywhere. C++ twin: Maths::VolumetricFog::GetFogUpsampleCoordinate
    float2 u = (float2(pixel) + 0.5f - 0.5f * float(scale)) / float(scale);
    float2 base = floor(u);
    float2 f = u - base;
    int2 t0 = int2(base);

    float4 sum = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float weightSum = 0.0f;

    [unroll] for (int j = 0; j < 2; j++)
    {
        [unroll] for (int i = 0; i < 2; i++)
        {
            int2 t = clamp(t0 + int2(i, j), int2(0, 0), fogMax);
            float bilinear = (i == 0 ? 1.0f - f.x : f.x) * (j == 0 ? 1.0f - f.y : f.y);
            float w = bilinear * (FogDepthWeight(GetFogDepth(FogTexelToGPixel(t)), pixelDepth) + 1.0e-4f);
            sum += tx_Fog.Load(int3(t, 0)) * w;
            weightSum += w;
        }
    }

    return weightSum > 0.0f ? sum / weightSum : float4(0.0f, 0.0f, 0.0f, 1.0f);
}

// Dims the colour by the transmittance of the fog in front of the pixel and adds the light the fog scatters towards the eye. Does nothing when fog.isEnabled is 0
float3 ApplyVolumetricFog(float3 colour, int2 pixel, float pixelDepth)
{
    if (fog.isEnabled == 0)
    {
        return colour;
    }

    float4 f = SampleVolumetricFog(pixel, pixelDepth);
    return colour * saturate(f.a) + max(f.rgb, float3(0.0f, 0.0f, 0.0f));
}

#endif
