#ifndef HAIR_SCALES_API_HLSL
#define HAIR_SCALES_API_HLSL

// The Animatrix generated hair strip colour map, R8G8_UNORM:
//   R = 0 where the texel is transparent, otherwise 1..255, the main colour scale (position along the root-to-tip gradient) mapped onto 1..255
//   G = the blend amount of the third (variation) colour
// Hardware bilinear and trilinear filtering would blend the transparent R = 0 into the strands, pulling edges towards the root colour and, where the filtered R
// drops under the clip, eating the strands. So the four texels of each bilinear footprint are loaded by hand, and transparent texels are left out of the scale averages.
// The coverage is the bilinear (and trilinear) weighted fraction of texels that are not transparent, which is what a filtered binary alpha would give.
// The mip chain keeps R = 0 exactly on the texels that fail the coverage preserving clip, and averages the scales over covered texels only.

Texture2D tx_dollHairPalette : register(t29);

struct HairScaleSample
{
    float coverage;
    float scale;
    float blend;
};

HairScaleSample FilterHairScaleMip(float2 uv, int mip)
{
    uint width = 1;
    uint height = 1;
    uint levels = 1;
    tx_dollColour.GetDimensions(mip, width, height, levels);

    float2 coord = uv * float2(width, height) - 0.5f;
    float2 baseF = floor(coord);
    float2 f = coord - baseF;
    int2 base = int2(baseF);
    int2 limit = int2(width, height) - 1;

    float weightSum = 0.0f;
    float coveredWeight = 0.0f;
    float scaleSum = 0.0f;
    float blendSum = 0.0f;

    [unroll]
    for (int k = 0; k < 4; k++)
    {
        int2 offset = int2(k & 1, k >> 1);
        int2 p = clamp(base + offset, int2(0, 0), limit);
        float2 w2 = lerp(1.0f - f, f, float2(offset));
        float w = w2.x * w2.y;
        float2 rg = tx_dollColour.Load(int3(p, mip)).rg;
        float r = rg.x * 255.0f;
        weightSum += w;
        if (r >= 0.5f)
        {
            coveredWeight += w;
            scaleSum += w * saturate((r - 1.0f) / 254.0f);
            blendSum += w * rg.y;
        }
    }

    HairScaleSample s;
    s.coverage = weightSum > 0.0f ? coveredWeight / weightSum : 0.0f;
    s.scale = coveredWeight > 1.0e-5f ? scaleSum / coveredWeight : 0.0f;
    s.blend = coveredWeight > 1.0e-5f ? blendSum / coveredWeight : 0.0f;
    return s;
}

HairScaleSample SampleHairScales(float2 uv)
{
    uint width = 1;
    uint height = 1;
    uint levels = 1;
    tx_dollColour.GetDimensions(0, width, height, levels);

    float lod = clamp(tx_dollColour.CalculateLevelOfDetail(matSampler, uv), 0.0f, float(levels - 1));
    int mip0 = (int)floor(lod);
    int mip1 = min(mip0 + 1, (int)levels - 1);
    float frac = lod - float(mip0);

    HairScaleSample a = FilterHairScaleMip(uv, mip0);
    HairScaleSample b = FilterHairScaleMip(uv, mip1);

    HairScaleSample s;
    s.coverage = lerp(a.coverage, b.coverage, frac);

    // Blend the scales by how much of each mip is covered, so a transparent mip does not pull the colour towards the root
    float wa = a.coverage * (1.0f - frac);
    float wb = b.coverage * frac;
    float w = wa + wb;
    s.scale = w > 1.0e-5f ? (a.scale * wa + b.scale * wb) / w : 0.0f;
    s.blend = w > 1.0e-5f ? (a.blend * wa + b.blend * wb) / w : 0.0f;
    return s;
}

float3 HairSrgbToLinear(float3 c)
{
    float3 low = c / 12.92f;
    float3 high = pow(max(c + 0.055f, 0.0f) / 1.055f, 2.4f);
    return lerp(low, high, step(0.04045f, c));
}

// The palette holds the root, tip and variation colours as sRGB bytes in an UNORM texture, so the gradient is mixed in the same encoded space as the generator mixed it
float3 ComposeHairScaleColour(HairScaleSample s, float shade, float ao)
{
    float3 root = tx_dollHairPalette.Load(int3(0, 0, 0)).rgb;
    float3 tip = tx_dollHairPalette.Load(int3(1, 0, 0)).rgb;
    float3 variation = tx_dollHairPalette.Load(int3(2, 0, 0)).rgb;
    float3 encoded = lerp(lerp(root, tip, s.scale), variation, s.blend) * shade * ao;
    return HairSrgbToLinear(saturate(encoded));
}

#endif
