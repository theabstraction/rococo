// SMAA 1x style, pass 1 of 3: luma edge detection on the tonemapped colour in tx_AASource. Writes x = 1 where the pixel and its left neighbour differ in luma by more than
// aa.smaaEdgeThreshold, and y = 1 likewise for the neighbour above, unless a step beside the edge is more than aa.smaaLocalContrastFactor times bigger (SMAA's local contrast adaptation,
// which drops the faint edges that run alongside strong ones). Every pixel is written, so the target needs no clear. See g.aa.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.aa.api.hlsl"

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 p = int2(spec.position.xy);

    float L = LoadAALuma(p);
    float Lleft = LoadAALuma(p + int2(-1, 0));
    float Ltop = LoadAALuma(p + int2(0, -1));

    // Beyond the left and top of the target the neighbour is the pixel itself, so there is no edge there
    float deltaLeft = abs(L - Lleft);
    float deltaTop = abs(L - Ltop);

    if (max(deltaLeft, deltaTop) <= aa.smaaEdgeThreshold)
    {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float Lright = LoadAALuma(p + int2(1, 0));
    float Lbottom = LoadAALuma(p + int2(0, 1));
    float LleftLeft = LoadAALuma(p + int2(-2, 0));
    float LtopTop = LoadAALuma(p + int2(0, -2));

    // The biggest step around the two edges, as SMAA takes it
    float maxNearby = max(max(deltaLeft, deltaTop), max(abs(L - Lright), abs(L - Lbottom)));
    maxNearby = max(maxNearby, max(abs(Lleft - LleftLeft), abs(Ltop - LtopTop)));

    float edgeLeft = IsLumaEdge(deltaLeft, aa.smaaEdgeThreshold, maxNearby, aa.smaaLocalContrastFactor);
    float edgeTop = IsLumaEdge(deltaTop, aa.smaaEdgeThreshold, maxNearby, aa.smaaLocalContrastFactor);

    return float4(edgeLeft, edgeTop, 0.0f, 0.0f);
}
