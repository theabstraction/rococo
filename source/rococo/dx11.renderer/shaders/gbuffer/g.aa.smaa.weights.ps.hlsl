// SMAA 1x style, pass 2 of 3: the blend weights. For the edge above the pixel and the edge to its left, from tx_AAEdges, it follows the edge each way for up to aa.smaaMaxSearchSteps
// pixels to find its ends, reads the crossing edges there to tell which way the staircase steps (EdgeEndHeight), and integrates the line MLAA reconstructs between the ends over the pixel
// (MorphologicalArea). Writes x = how much of the colour above the pixel takes, y = how much of the pixel's colour the pixel above takes, z and w likewise for the pixel to the left.
// The areas are computed here, so no area or search texture is needed. See g.aa.api.hlsl
#include "..\mplat.api.hlsl"
#include "g.aa.api.hlsl"

static const int AA_MAX_SEARCH_STEPS = 64;

// How many pixels on from p, in steps of the given direction, the edge of the given component of tx_AAEdges continues, up to the search limit. isEdgeY selects the y component
int SearchEdge(int2 p, int2 direction, bool isEdgeY, int maxSteps)
{
    int distance = 0;

    [loop]
    for (int i = 1; i <= maxSteps; i++)
    {
        float2 e = LoadAAEdges(p + direction * i);
        float edge = isEdgeY ? e.y : e.x;

        if (edge < 0.5f)
        {
            break;
        }

        distance = i;
    }

    return distance;
}

float4 main(GPixelSpec spec) : SV_TARGET
{
    int2 p = int2(spec.position.xy);
    float2 e = LoadAAEdges(p);

    float4 weights = float4(0.0f, 0.0f, 0.0f, 0.0f);

    if (e.x + e.y < 0.5f)
    {
        return weights;
    }

    int maxSteps = clamp(int(aa.smaaMaxSearchSteps), 1, AA_MAX_SEARCH_STEPS);

    if (e.y > 0.5f)
    {
        // The horizontal edge above the pixel: follow it left and right
        int back = SearchEdge(p, int2(-1, 0), true, maxSteps);
        int forward = SearchEdge(p, int2(1, 0), true, maxSteps);

        // The crossing edges are the left edges of the pixels just past each end, in the pixel's row and in the row above. An edge longer than the search has a flat end
        int xBack = p.x - back;
        int xForward = p.x + forward + 1;
        bool isBackOpen = back < maxSteps;
        bool isForwardOpen = forward < maxSteps;

        float hBack = EdgeEndHeight(LoadAAEdges(int2(xBack, p.y)).x > 0.5f, LoadAAEdges(int2(xBack, p.y - 1)).x > 0.5f);
        float hForward = EdgeEndHeight(LoadAAEdges(int2(xForward, p.y)).x > 0.5f, LoadAAEdges(int2(xForward, p.y - 1)).x > 0.5f);

        hBack = isBackOpen ? hBack : 0.0f;
        hForward = isForwardOpen ? hForward : 0.0f;

        weights.xy = MorphologicalArea(back, forward, hBack, hForward);
    }

    if (e.x > 0.5f)
    {
        // The vertical edge to the left of the pixel: follow it up and down
        int back = SearchEdge(p, int2(0, -1), false, maxSteps);
        int forward = SearchEdge(p, int2(0, 1), false, maxSteps);

        // The crossing edges are the top edges of the pixels just past each end, in the pixel's column and in the column to the left
        int yBack = p.y - back;
        int yForward = p.y + forward + 1;
        bool isBackOpen = back < maxSteps;
        bool isForwardOpen = forward < maxSteps;

        float hBack = EdgeEndHeight(LoadAAEdges(int2(p.x, yBack)).y > 0.5f, LoadAAEdges(int2(p.x - 1, yBack)).y > 0.5f);
        float hForward = EdgeEndHeight(LoadAAEdges(int2(p.x, yForward)).y > 0.5f, LoadAAEdges(int2(p.x - 1, yForward)).y > 0.5f);

        hBack = isBackOpen ? hBack : 0.0f;
        hForward = isForwardOpen ? hForward : 0.0f;

        weights.zw = MorphologicalArea(back, forward, hBack, hForward);
    }

    return weights;
}
