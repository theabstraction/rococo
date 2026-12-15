// SMAA 1x style, pass 3 of 3: the neighbourhood blend, into the output. Each pixel takes its own weights for the edges above it and to its left from tx_AAWeights, and the weights its
// neighbours below and to the right hold for the edges they share with it. It blends along one axis only, the one with the bigger weight, as SMAA does, so a corner is not blended twice.
// Weights that sum over 1 are scaled down. See g.aa.smaa.weights.ps
#include "..\mplat.api.hlsl"
#include "g.aa.api.hlsl"

float4 LoadAAWeights(int2 pixel)
{
    bool isInside = all(pixel >= int2(0, 0)) && all(pixel < int2(aa.span));
    float4 w = tx_AAWeights.Load(int3(clamp(pixel, int2(0, 0), int2(aa.span) - int2(1, 1)), 0));
    return isInside ? w : float4(0.0f, 0.0f, 0.0f, 0.0f);
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 p = int2(spec.position.xy);
    float3 c = LoadAASource(p);

    float4 own = LoadAAWeights(p);
    float wTop = own.x;
    float wLeft = own.z;
    float wBottom = LoadAAWeights(p + int2(0, 1)).y;
    float wRight = LoadAAWeights(p + int2(1, 0)).w;

    float vertical = max(wTop, wBottom);
    float horizontal = max(wLeft, wRight);

    if (max(vertical, horizontal) <= 0.0f)
    {
        return float4(c, 1.0f);
    }

    float3 blended;

    if (vertical >= horizontal)
    {
        float scale = 1.0f / max(wTop + wBottom, 1.0f);
        float a = wTop * scale;
        float b = wBottom * scale;
        blended = c * (1.0f - a - b) + LoadAASource(p + int2(0, -1)) * a + LoadAASource(p + int2(0, 1)) * b;
    }
    else
    {
        float scale = 1.0f / max(wLeft + wRight, 1.0f);
        float a = wLeft * scale;
        float b = wRight * scale;
        blended = c * (1.0f - a - b) + LoadAASource(p + int2(-1, 0)) * a + LoadAASource(p + int2(1, 0)) * b;
    }

    return float4(blended, 1.0f);
}
