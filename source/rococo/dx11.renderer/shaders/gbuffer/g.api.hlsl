// Helpers shared by the G-buffer fullscreen passes, g.ssao.ps and g.final_pass.ps. It is not compiled by itself, as the name does not end in .ps.hlsl
#ifndef G_API_HLSL
#define G_API_HLSL

#include "..\mplat.types.hlsl"

// ClearGBuffers clears every G-buffer target to (1,0,0,1) and the skybox writes only the colour target, so sky pixels keep a depth of exactly 1.
// The depth target holds the linear view depth, so a surface exactly 1 world unit from the eye would also read as sky. That is rare enough to ignore for now
bool IsGBufferSky(float linearDepth)
{
    return linearDepth == 1.0f;
}

// Returns the normal of the surface at the pixel without bumps, from the world positions of its neighbours in the position target, or the fallback if they give no normal.
// It faces the same side as the fallback
float3 ReconstructFaceNormal(int2 pixel, float3 P, float3 fallback)
{
    float3 pR = tx_GBuffer_Position.Load(int3(pixel + int2( 1,  0), 0)).xyz;
    float3 pL = tx_GBuffer_Position.Load(int3(pixel + int2(-1,  0), 0)).xyz;
    float3 pD = tx_GBuffer_Position.Load(int3(pixel + int2( 0,  1), 0)).xyz;
    float3 pU = tx_GBuffer_Position.Load(int3(pixel + int2( 0, -1), 0)).xyz;

    // choose the shorter difference on each axis so we never span a silhouette
    float3 dx = (dot(pR - P, pR - P) < dot(P - pL, P - pL)) ? (pR - P) : (P - pL);
    float3 dy = (dot(pD - P, pD - P) < dot(P - pU, P - pU)) ? (pD - P) : (P - pU);

    float3 n = cross(dy, dx);
    float len2 = dot(n, n);
    if (len2 < 1e-12f) return fallback;        // degenerate, so fall back
    n *= rsqrt(len2);
    if (dot(n, fallback) < 0) n = -n;          // flip, so the normal faces the same side as the fallback
    return n;
}

// The geometric normal of the final pass: the face normal blended halfway to the bumped normal
float3 ReconstructGeometricNormal(int2 pixel, float3 P, float3 bumped)
{
    float3 n = ReconstructFaceNormal(pixel, P, bumped);
    return normalize(lerp(n, bumped, 0.5f));
}

// Returns the ambient visibility from the AO target for the screen pixel at the uv, 1 if AO is off. The AO target may be smaller than the screen, see AO_TARGET_DOWNSCALE in RAL.g-buffer.renderer.cpp
float SampleAmbientVisibility(float2 uv)
{
    if (ao.isEnabled == 0)
    {
        return 1.0f;
    }

    int2 span = int2(ao.targetSpan);
    int2 aoPixel = clamp(int2(uv * ao.targetSpan), int2(0, 0), span - int2(1, 1));
    return tx_AO.Load(int3(aoPixel, 0)).x;
}

#endif