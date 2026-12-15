// Helpers shared by the HDR post processing passes: g.bloom.prefilter.ps, g.bloom.downsample.ps, g.bloom.upsample.ps and g.tonemap.ps. It is not compiled by itself, as the name does not end in .ps.hlsl
// Each function marked as a twin has a C++ twin in Maths::PostProcess (rococo.maths.h), which rococo.maths.test checks. Keep the two in step
// The passes are run by RAL_G_Buffer_3D_Object_Renderer::RenderPostProcessing in RAL.g-buffer.renderer.cpp. They read tx_PostSource and tx_PostBloom with postSampler, linear and clamped
#ifndef G_POST_API_HLSL
#define G_POST_API_HLSL

#include "..\mplat.types.hlsl"

// The largest finite value of a 16 bit float, the format of the HDR and bloom targets
static const float HDR_MAX = 65504.0f;

// Makes a colour safe to filter: negatives and NaN become 0 (D3D min and max return the other operand when one is NaN) and infinities HDR_MAX.
// One NaN or infinite pixel would otherwise spread over a whole block of every bloom level
float3 SanitiseHDR(float3 c)
{
    return min(max(c, float3(0.0f, 0.0f, 0.0f)), float3(HDR_MAX, HDR_MAX, HDR_MAX));
}

// Twin of Maths::PostProcess::GetLuma: Rec. 709 luma of a linear colour
float Luma(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

// Twin of Maths::PostProcess::GetKarisWeight: 1 / (1 + luma)
float KarisWeight(float3 c)
{
    return 1.0f / (1.0f + max(Luma(c), 0.0f));
}

// Twin of Maths::PostProcess::GetKarisAverage for four samples. Each weight is in (0, 1], so the sum of weights is at least 4 / (1 + the largest luma) and never 0
float3 KarisAverage4(float3 a, float3 b, float3 c, float3 d)
{
    float wa = KarisWeight(a);
    float wb = KarisWeight(b);
    float wc = KarisWeight(c);
    float wd = KarisWeight(d);
    return (a * wa + b * wb + c * wc + d * wd) / (wa + wb + wc + wd);
}

// Twin of Maths::PostProcess::GetBloomThresholdFactor: the fraction of a colour of the given brightest channel that blooms, with a quadratic soft knee
float BloomThresholdFactor(float brightness, float threshold, float softKnee)
{
    float t = max(threshold, 0.0f);
    float knee = t * saturate(softKnee);
    float soft = clamp(brightness - t + knee, 0.0f, 2.0f * knee);
    soft = soft * soft / (4.0f * knee + 1.0e-5f);
    float kept = max(soft, brightness - t);
    return saturate(kept / max(brightness, 1.0e-5f));
}

// Twin of Maths::PostProcess::ToneMapACESFitted, per channel: Narkowicz's fit of the ACES filmic curve. Inputs are clamped to [0, 1e6] first, as the C++ twin does
float3 ToneMapACESFitted(float3 x)
{
    x = min(max(x, float3(0.0f, 0.0f, 0.0f)), float3(1.0e6f, 1.0e6f, 1.0e6f));
    float3 numerator = x * (2.51f * x + 0.03f);
    float3 denominator = x * (2.43f * x + 0.59f) + 0.14f;
    return saturate(numerator / denominator);
}

float3 SamplePostSource(float2 uv)
{
    return tx_PostSource.SampleLevel(postSampler, uv, 0.0f).xyz;
}

// Jimenez's 13 tap downsample (Next Generation Post Processing in Call of Duty: Advanced Warfare, 2014), read at the centre of a texel of a target half the span of tx_PostSource.
// Each tap is a bilinear read that averages a 2x2 block of the source. The taps form five overlapping 4x4 boxes: an inner box of weight 1/2 and four corner boxes of weight 1/8 each.
// Taps a to m, offsets in source texels:
//   a(-2,-2) b(0,-2) c(2,-2)
//       j(-1,-1) k(1,-1)
//   d(-2, 0) e(0, 0) f(2, 0)
//       l(-1, 1) m(1, 1)
//   g(-2, 2) h(0, 2) i(2, 2)
struct Taps13
{
    float3 a, b, c, d, e, f, g, h, i, j, k, l, m;
};

Taps13 ReadTaps13(float2 uv, float2 texel)
{
    Taps13 t;
    t.a = SamplePostSource(uv + texel * float2(-2.0f, -2.0f));
    t.b = SamplePostSource(uv + texel * float2( 0.0f, -2.0f));
    t.c = SamplePostSource(uv + texel * float2( 2.0f, -2.0f));
    t.d = SamplePostSource(uv + texel * float2(-2.0f,  0.0f));
    t.e = SamplePostSource(uv);
    t.f = SamplePostSource(uv + texel * float2( 2.0f,  0.0f));
    t.g = SamplePostSource(uv + texel * float2(-2.0f,  2.0f));
    t.h = SamplePostSource(uv + texel * float2( 0.0f,  2.0f));
    t.i = SamplePostSource(uv + texel * float2( 2.0f,  2.0f));
    t.j = SamplePostSource(uv + texel * float2(-1.0f, -1.0f));
    t.k = SamplePostSource(uv + texel * float2( 1.0f, -1.0f));
    t.l = SamplePostSource(uv + texel * float2(-1.0f,  1.0f));
    t.m = SamplePostSource(uv + texel * float2( 1.0f,  1.0f));
    return t;
}

// The plain 13 tap average. The weights add to 1: e 1/8, a c g i 1/32 each, b d f h 1/16 each, j k l m 1/8 each
float3 Downsample13(float2 uv, float2 texel)
{
    Taps13 t = ReadTaps13(uv, texel);
    float3 sum = t.e * 0.125f;
    sum += (t.a + t.c + t.g + t.i) * 0.03125f;
    sum += (t.b + t.d + t.f + t.h) * 0.0625f;
    sum += (t.j + t.k + t.l + t.m) * 0.125f;
    return sum;
}

// The 13 tap downsample with a Karis average inside each of the five boxes, for the first level only, so a firefly of any brightness adds at most about a quarter of a box's weight.
// The taps are sanitised and scaled by the exposure first
float3 Downsample13Karis(float2 uv, float2 texel, float exposure)
{
    Taps13 t = ReadTaps13(uv, texel);
    t.a = SanitiseHDR(t.a) * exposure; t.b = SanitiseHDR(t.b) * exposure; t.c = SanitiseHDR(t.c) * exposure;
    t.d = SanitiseHDR(t.d) * exposure; t.e = SanitiseHDR(t.e) * exposure; t.f = SanitiseHDR(t.f) * exposure;
    t.g = SanitiseHDR(t.g) * exposure; t.h = SanitiseHDR(t.h) * exposure; t.i = SanitiseHDR(t.i) * exposure;
    t.j = SanitiseHDR(t.j) * exposure; t.k = SanitiseHDR(t.k) * exposure; t.l = SanitiseHDR(t.l) * exposure;
    t.m = SanitiseHDR(t.m) * exposure;

    float3 inner = KarisAverage4(t.j, t.k, t.l, t.m);
    float3 topLeft = KarisAverage4(t.a, t.b, t.d, t.e);
    float3 topRight = KarisAverage4(t.b, t.c, t.e, t.f);
    float3 bottomLeft = KarisAverage4(t.d, t.e, t.g, t.h);
    float3 bottomRight = KarisAverage4(t.e, t.f, t.h, t.i);

    return inner * 0.5f + (topLeft + topRight + bottomLeft + bottomRight) * 0.125f;
}

// A 3x3 tent filter about uv, taps radius texels apart, weights 1 2 1 / 2 4 2 / 1 2 1 over 16. With bilinear reads it blurs a smaller level smoothly up to a larger one
float3 UpsampleTent9(Texture2D source, float2 uv, float2 texel, float radius)
{
    float2 r = texel * radius;

    float3 sum = source.SampleLevel(postSampler, uv, 0.0f).xyz * 4.0f;

    sum += source.SampleLevel(postSampler, uv + float2(-r.x, 0.0f), 0.0f).xyz * 2.0f;
    sum += source.SampleLevel(postSampler, uv + float2( r.x, 0.0f), 0.0f).xyz * 2.0f;
    sum += source.SampleLevel(postSampler, uv + float2(0.0f, -r.y), 0.0f).xyz * 2.0f;
    sum += source.SampleLevel(postSampler, uv + float2(0.0f,  r.y), 0.0f).xyz * 2.0f;

    sum += source.SampleLevel(postSampler, uv + float2(-r.x, -r.y), 0.0f).xyz;
    sum += source.SampleLevel(postSampler, uv + float2( r.x, -r.y), 0.0f).xyz;
    sum += source.SampleLevel(postSampler, uv + float2(-r.x,  r.y), 0.0f).xyz;
    sum += source.SampleLevel(postSampler, uv + float2( r.x,  r.y), 0.0f).xyz;

    return sum * (1.0f / 16.0f);
}

#endif
