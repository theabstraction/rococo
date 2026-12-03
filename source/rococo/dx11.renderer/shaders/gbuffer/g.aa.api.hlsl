// Helpers of the post process anti-aliasing passes, g.aa.fxaa.ps, g.aa.smaa.edges.ps, g.aa.smaa.weights.ps and g.aa.smaa.blend.ps, which RAL_G_Buffer_3D_Object_Renderer::RenderAntiAliasing
// runs on the tonemapped colour, after the tonemap and before the GUI. It is not compiled by itself, as the name does not end in .ps.hlsl.
// Each function marked as a twin has a C++ twin in Maths::AntiAliasing (rococo.maths.h), which rococo.maths.test checks. Keep the two in step.
// The SMAA passes are written for this renderer in the style of SMAA 1x (Jimenez et al. 2012): luma edges with local contrast adaptation, blend weights from the MLAA/SMAA orthogonal
// patterns, and a neighbourhood blend. The areas are computed in the shader (MorphologicalArea) rather than read from SMAA's precomputed area texture, and the searches read the edge
// texture one pixel a step with Load rather than through SMAA's bilinear and search texture tricks, so no lookup textures are needed. There are no diagonal patterns or corner rounding
#ifndef G_AA_API_HLSL
#define G_AA_API_HLSL

#include "..\mplat.types.hlsl"
#include "g.post.api.hlsl"

// The colour of the tonemapped source at a pixel, clamped to the target, as Load of a texel outside the target gives 0
float3 LoadAASource(int2 pixel)
{
    int2 p = clamp(pixel, int2(0, 0), int2(aa.span) - int2(1, 1));
    return tx_AASource.Load(int3(p, 0)).xyz;
}

float LoadAALuma(int2 pixel)
{
    return Luma(LoadAASource(pixel));
}

// The edges at a pixel, x = an edge between it and its left neighbour, y = between it and the neighbour above. Pixels outside the target have none
float2 LoadAAEdges(int2 pixel)
{
    bool isInside = all(pixel >= int2(0, 0)) && all(pixel < int2(aa.span));
    float2 e = tx_AAEdges.Load(int3(clamp(pixel, int2(0, 0), int2(aa.span) - int2(1, 1)), 0)).xy;
    return isInside ? e : float2(0.0f, 0.0f);
}

// Twin of Maths::AntiAliasing::IsLumaEdge. Returns 1 for an edge, 0 for none
float IsLumaEdge(float delta, float threshold, float maxNearbyDelta, float localContrastFactor)
{
    bool isOver = delta > threshold;
    bool isLocallyStrong = localContrastFactor <= 0.0f || delta * localContrastFactor >= maxNearbyDelta;
    return (isOver && isLocallyStrong) ? 1.0f : 0.0f;
}

// Twin of Maths::AntiAliasing::GetEdgeEndHeight
float EdgeEndHeight(bool isCrossingOnPixelSide, bool isCrossingOnNeighbourSide)
{
    float h = isCrossingOnPixelSide ? 0.5f : -0.5f;
    return isCrossingOnPixelSide == isCrossingOnNeighbourSide ? 0.0f : h;
}

// Adds the positive (x) and negative (y) parts of the integral of the line from (x0, y0) to (x1, y1) over the pixel [0, 1]. Twin of AddClippedSegmentArea in rococo.maths.cpp
float2 ClippedSegmentArea(float x0, float y0, float x1, float y1)
{
    float a = max(x0, 0.0f);
    float b = min(x1, 1.0f);
    float w = b - a;

    float2 area = float2(0.0f, 0.0f);

    if (w > 0.0f && x1 > x0)
    {
        float slope = (y1 - y0) / (x1 - x0);
        float ya = y0 + slope * (a - x0);
        float yb = y0 + slope * (b - x0);

        if (ya >= 0.0f && yb >= 0.0f)
        {
            area.x = 0.5f * (ya + yb) * w;
        }
        else if (ya <= 0.0f && yb <= 0.0f)
        {
            area.y = -0.5f * (ya + yb) * w;
        }
        else
        {
            // ya and yb have opposite signs here, so ya - yb is not 0
            float t = ya / (ya - yb);
            float first = 0.5f * abs(ya) * t * w;
            float second = 0.5f * abs(yb) * (1.0f - t) * w;
            area = ya > 0.0f ? float2(first, second) : float2(second, first);
        }
    }

    return area;
}

// Twin of Maths::AntiAliasing::GetMorphologicalArea. x = how much of the neighbour across the edge the pixel takes, y = how much of the pixel the neighbour takes
float2 MorphologicalArea(int distanceBack, int distanceForward, float heightBack, float heightForward)
{
    float xBack = -float(max(distanceBack, 0));
    float xForward = 1.0f + float(max(distanceForward, 0));

    float2 area = float2(0.0f, 0.0f);

    if (heightBack * heightForward > 0.0f)
    {
        // A U shape: down to 0 at the middle of the edge and back up
        float middle = 0.5f * (xBack + xForward);
        area = ClippedSegmentArea(xBack, heightBack, middle, 0.0f) + ClippedSegmentArea(middle, 0.0f, xForward, heightForward);
    }
    else if (heightBack != 0.0f || heightForward != 0.0f)
    {
        // An L or Z shape: straight from end to end
        area = ClippedSegmentArea(xBack, heightBack, xForward, heightForward);
    }

    return area;
}

#endif
