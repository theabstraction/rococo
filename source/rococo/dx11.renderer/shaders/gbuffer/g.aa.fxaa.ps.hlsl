// The cheaper anti-aliasing mode, one pass into the output, written for this renderer after the FXAA 3.11 quality algorithm (Lottes 2011): find the luma range around the pixel and skip
// it if under the edge threshold, choose whether the edge through it is horizontal or vertical, step half a pixel across to the neighbour it shares the edge with, search along the edge
// both ways with bilinear reads until the luma leaves the edge's mid value, then read across the edge by the fraction the nearer end gives (FxaaEdgeBlend), or by the sub-pixel blend
// of single pixel detail when that is bigger (FxaaSubpixelBlend). Reads the tonemapped colour in tx_AASource with postSampler, linear and clamped. See g.aa.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.aa.api.hlsl"

// The search steps along the edge, in pixels, as FXAA 3.11 quality preset 12
static const int FXAA_SEARCH_STEPS = 12;
static const float fxaaStepSizes[FXAA_SEARCH_STEPS] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.5f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 8.0f };

float SampleAALuma(float2 uv)
{
    return Luma(tx_AASource.SampleLevel(postSampler, uv, 0.0f).xyz);
}

// Twin of Maths::AntiAliasing::IsFxaaEdge
bool IsFxaaEdge(float lumaRange, float maxLuma, float edgeThreshold, float edgeThresholdMin)
{
    return lumaRange >= max(edgeThresholdMin, maxLuma * edgeThreshold);
}

// Twin of Maths::AntiAliasing::GetFxaaSubpixelBlend
float FxaaSubpixelBlend(float lumaAverage, float lumaCentre, float lumaRange, float subpixelQuality)
{
    float a = saturate(abs(lumaAverage - lumaCentre) / max(lumaRange, 1.0e-6f));
    float b = a * a * (3.0f - 2.0f * a);
    return lumaRange > 0.0f ? b * b * subpixelQuality : 0.0f;
}

// Twin of Maths::AntiAliasing::GetFxaaEdgeBlend
float FxaaEdgeBlend(float distanceNegative, float distancePositive, bool isNearerEndAStep)
{
    float spanLength = distanceNegative + distancePositive;
    float blend = 0.5f - min(distanceNegative, distancePositive) / max(spanLength, 1.0e-6f);
    return (isNearerEndAStep && spanLength > 0.0f) ? blend : 0.0f;
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 p = int2(spec.position.xy);
    float2 texel = aa.texelSize;
    float2 uv = spec.position.xy * texel;

    float3 colourM = LoadAASource(p);
    float lumaM = Luma(colourM);
    float lumaN = LoadAALuma(p + int2(0, -1));
    float lumaS = LoadAALuma(p + int2(0, 1));
    float lumaW = LoadAALuma(p + int2(-1, 0));
    float lumaE = LoadAALuma(p + int2(1, 0));

    float maxLuma = max(max(max(lumaN, lumaS), max(lumaW, lumaE)), lumaM);
    float minLuma = min(min(min(lumaN, lumaS), min(lumaW, lumaE)), lumaM);
    float range = maxLuma - minLuma;

    if (!IsFxaaEdge(range, maxLuma, aa.fxaaEdgeThreshold, aa.fxaaEdgeThresholdMin))
    {
        return float4(colourM, 1.0f);
    }

    float lumaNW = LoadAALuma(p + int2(-1, -1));
    float lumaNE = LoadAALuma(p + int2(1, -1));
    float lumaSW = LoadAALuma(p + int2(-1, 1));
    float lumaSE = LoadAALuma(p + int2(1, 1));

    float lumaNS = lumaN + lumaS;
    float lumaWE = lumaW + lumaE;

    // A horizontal edge changes luma down the columns, a vertical one along the rows
    float edgeHorizontal = abs(lumaNW + lumaSW - 2.0f * lumaW) + 2.0f * abs(lumaNS - 2.0f * lumaM) + abs(lumaNE + lumaSE - 2.0f * lumaE);
    float edgeVertical = abs(lumaNW + lumaNE - 2.0f * lumaN) + 2.0f * abs(lumaWE - 2.0f * lumaM) + abs(lumaSW + lumaSE - 2.0f * lumaS);
    bool isHorizontal = edgeHorizontal >= edgeVertical;

    // The pair across the edge: the neighbour with the bigger step from the pixel
    float lumaNegative = isHorizontal ? lumaN : lumaW;
    float lumaPositive = isHorizontal ? lumaS : lumaE;
    float gradientNegative = abs(lumaNegative - lumaM);
    float gradientPositive = abs(lumaPositive - lumaM);
    bool isPairNegative = gradientNegative >= gradientPositive;

    float stepAcross = isHorizontal ? texel.y : texel.x;
    stepAcross = isPairNegative ? -stepAcross : stepAcross;

    float lumaPair = isPairNegative ? lumaNegative : lumaPositive;
    float lumaEdgeMid = 0.5f * (lumaM + lumaPair);
    float gradientScaled = 0.25f * max(gradientNegative, gradientPositive);
    bool isCentreBelowMid = lumaM - lumaEdgeMid < 0.0f;

    // Half a pixel across, onto the edge, then along it both ways
    float2 posEdge = uv;
    float2 along;

    if (isHorizontal)
    {
        posEdge.y += 0.5f * stepAcross;
        along = float2(texel.x, 0.0f);
    }
    else
    {
        posEdge.x += 0.5f * stepAcross;
        along = float2(0.0f, texel.y);
    }

    float2 posN = posEdge;
    float2 posP = posEdge;
    float lumaEndN = 0.0f;
    float lumaEndP = 0.0f;
    bool isDoneN = false;
    bool isDoneP = false;

    [loop]
    for (int i = 0; i < FXAA_SEARCH_STEPS; i++)
    {
        float stepSize = fxaaStepSizes[i];

        if (!isDoneN)
        {
            posN -= along * stepSize;
            lumaEndN = SampleAALuma(posN) - lumaEdgeMid;
            isDoneN = abs(lumaEndN) >= gradientScaled;
        }

        if (!isDoneP)
        {
            posP += along * stepSize;
            lumaEndP = SampleAALuma(posP) - lumaEdgeMid;
            isDoneP = abs(lumaEndP) >= gradientScaled;
        }

        if (isDoneN && isDoneP)
        {
            break;
        }
    }

    float distanceN = isHorizontal ? uv.x - posN.x : uv.y - posN.y;
    float distanceP = isHorizontal ? posP.x - uv.x : posP.y - uv.y;

    // The edge blends where the nearer end steps the other way from the centre, so the reconstructed line crosses the pixel
    bool isNearerN = distanceN < distanceP;
    bool isStepN = (lumaEndN < 0.0f) != isCentreBelowMid;
    bool isStepP = (lumaEndP < 0.0f) != isCentreBelowMid;
    bool isNearerEndAStep = isNearerN ? isStepN : isStepP;

    float edgeBlend = FxaaEdgeBlend(distanceN, distanceP, isNearerEndAStep);

    float lumaAverage = (2.0f * (lumaNS + lumaWE) + (lumaNW + lumaNE + lumaSW + lumaSE)) / 12.0f;
    float subpixelBlend = FxaaSubpixelBlend(lumaAverage, lumaM, range, aa.fxaaSubpixel);

    float offset = max(edgeBlend, subpixelBlend) * stepAcross;

    float2 finalUV = uv;

    if (isHorizontal)
    {
        finalUV.y += offset;
    }
    else
    {
        finalUV.x += offset;
    }

    return float4(tx_AASource.SampleLevel(postSampler, finalUV, 0.0f).xyz, 1.0f);
}
