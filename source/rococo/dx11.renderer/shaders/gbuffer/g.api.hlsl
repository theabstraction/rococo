// Helpers shared by the G-buffer fullscreen passes, g.ssao.ps, g.ssao.blur.ps and g.final_pass.ps. It is not compiled by itself, as the name does not end in .ps.hlsl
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

// A G-buffer pixel whose depth differs from that of a neighbour by more than this fraction of its own depth is taken to be on a different surface
static const float AO_SILHOUETTE_FRACTION = 0.1f;

// Returns v normalized, or the fallback if v has no length or is not a number. Normals written as NaN are stored as 0 in the SNORM normal target
float3 SafeNormalize(float3 v, float3 fallback)
{
    float len2 = dot(v, v);
    if (!(len2 > 1e-12f))
    {
        return fallback;
    }

    return v * rsqrt(len2);
}

// The G-buffer pixel whose depth, position and normal stand for the AO texel. At half resolution the AO texel covers 2x2 G-buffer pixels and this picks the lower right
int2 AOTexelToGPixel(int2 aoTexel)
{
    int2 gSpan = int2(ao.gBufferSpan);
    int2 pixel = int2((float2(aoTexel) + 0.5f) * ao.gBufferSpan / ao.targetSpan);
    return clamp(pixel, int2(0, 0), gSpan - int2(1, 1));
}

// True if the G-buffer pixel q is on screen, is not sky, and is on the same surface as a pixel of the given depth, which it neighbours. Gives the depth of q
bool IsSameSurfaceNeighbour(int2 q, float depth, out float qDepth)
{
    qDepth = 1.0f;

    int2 gSpan = int2(ao.gBufferSpan);
    if (any(q < int2(0, 0)) || any(q >= gSpan))
    {
        return false;
    }

    qDepth = tx_GBuffer_Depth.Load(int3(q, 0)).x;
    return !IsGBufferSky(qDepth) && qDepth > 0.0f && abs(qDepth - depth) <= AO_SILHOUETTE_FRACTION * depth;
}

// The world space step to the neighbour along the axis, either side, that is on the same surface and nearest in world space. Gives the change in depth of that step
bool TryGetSurfaceStep(int2 pixel, int2 axis, float3 P, float depth, out float3 step, out float depthChange)
{
    float depthPlus, depthMinus;
    bool isPlusUsable = IsSameSurfaceNeighbour(pixel + axis, depth, depthPlus);
    bool isMinusUsable = IsSameSurfaceNeighbour(pixel - axis, depth, depthMinus);

    float3 stepPlus = float3(0.0f, 0.0f, 0.0f);
    float3 stepMinus = float3(0.0f, 0.0f, 0.0f);

    if (isPlusUsable)
    {
        stepPlus = tx_GBuffer_Position.Load(int3(pixel + axis, 0)).xyz - P;
    }

    if (isMinusUsable)
    {
        stepMinus = P - tx_GBuffer_Position.Load(int3(pixel - axis, 0)).xyz;
    }

    if (isPlusUsable && (!isMinusUsable || dot(stepPlus, stepPlus) <= dot(stepMinus, stepMinus)))
    {
        step = stepPlus;
        depthChange = abs(depthPlus - depth);
        return true;
    }

    if (isMinusUsable)
    {
        step = stepMinus;
        depthChange = abs(depth - depthMinus);
        return true;
    }

    step = float3(0.0f, 0.0f, 0.0f);
    depthChange = 0.0f;
    return false;
}

// The face normal of the visible surface at the G-buffer pixel, for the AO passes. Unlike ReconstructFaceNormal it only uses neighbours on the same surface, which matters at silhouettes,
// for features one pixel wide and at the edges of the screen, and it always faces the eye, as a visible surface does. A shaded normal can face away from the eye at the silhouettes of
// smooth meshes and on two sided geometry, and a hemisphere about such a normal lies behind the surface, which then occludes every sample and shows as a black dot.
// Returns false and gives the fallback if the pixel has no same surface neighbour on an axis. depthChange is the largest change of depth to a used neighbour
bool TryReconstructAOFaceNormal(int2 pixel, float3 P, float depth, float3 toEye, float3 fallback, out float3 faceNormal, out float depthChange)
{
    float3 stepX, stepY;
    float changeX, changeY;
    bool hasX = TryGetSurfaceStep(pixel, int2(1, 0), P, depth, stepX, changeX);
    bool hasY = TryGetSurfaceStep(pixel, int2(0, 1), P, depth, stepY, changeY);

    depthChange = max(changeX, changeY);
    faceNormal = fallback;

    if (!hasX || !hasY)
    {
        return false;
    }

    float3 n = cross(stepY, stepX);
    float len2 = dot(n, n);
    if (!(len2 > 1e-12f))
    {
        return false;
    }

    n *= rsqrt(len2);
    faceNormal = dot(n, toEye) < 0.0f ? -n : n;
    return true;
}

// The normal of the AO hemisphere and of the bilateral weights at the G-buffer pixel: the face normal if it can be found, else the shaded normal turned to face the eye.
// Never NaN. depthChange is as for TryReconstructAOFaceNormal, 0 if there is no face normal
float3 GetAOSurfaceNormal(int2 pixel, float3 P, float depth, float3 shadedNormal, out float depthChange)
{
    float3 toEye = SafeNormalize(global.eye.xyz - P, float3(0.0f, 0.0f, 1.0f));
    float3 n = SafeNormalize(shadedNormal, toEye);

    // A shaded normal facing away from the eye is reflected in the plane of the screen, which keeps its tilt but brings it in front of the surface
    float facing = dot(n, toEye);
    if (facing < 0.0f)
    {
        n = SafeNormalize(n - 2.0f * facing * toEye, toEye);
    }

    float3 faceNormal;
    TryReconstructAOFaceNormal(pixel, P, depth, toEye, n, faceNormal, depthChange);
    return faceNormal;
}

// The G-buffer depth target and position target disagree where alpha blended geometry was drawn into the G-buffer: the blend keeps the depth of the surface behind, since the depth
// output has an alpha of 0, but replaces the position. AO is not computed at such pixels
bool IsGBufferPixelConsistent(float3 P, float depth)
{
    float positionDepth = mul(global.worldToScreenMatrix, float4(P, 1.0f)).w;
    return abs(positionDepth - depth) <= 0.01f * depth + 0.001f;
}

// The bilateral weight of the AO blur and upsample for a sample at samplePos: exp(-(d / (tolerance * centreDepth))^2), where d is the distance of the sample from the plane of the centre.
// The twin of Maths::AmbientOcclusion::GetPlaneWeight in rococo.maths.cpp, whose tests in rococo.maths.test define the behaviour
float AOPlaneWeight(float3 centrePos, float3 centreFaceNormal, float centreDepth, float3 samplePos, float relativeTolerance)
{
    float tolerance = max(relativeTolerance, 1.0e-6f) * max(centreDepth, 1.0e-4f);
    float d = dot(samplePos - centrePos, centreFaceNormal) / tolerance;
    float d2 = d * d;
    return d2 < 80.0f ? exp(-d2) : 0.0f;
}

// The bilateral weight of the AO blur and upsample from the unit normals: saturate(dot)^power, 1 if power <= 0. The twin of Maths::AmbientOcclusion::GetNormalWeight
float AONormalWeight(float3 centreNormal, float3 sampleNormal, float power)
{
    if (power <= 0.0f)
    {
        return 1.0f;
    }

    float c = dot(centreNormal, sampleNormal);
    return pow(saturate(c), power); // saturate keeps the base non-negative for fxc X3571. pow(0, p > 0) == 0
}

// The bilateral weight of the AO texel for a centre G-buffer pixel, comparing the centre with the G-buffer pixel that stands for the texel. 0 for sky
float AOTexelWeight(int2 aoTexel, float3 centrePos, float3 centreFaceNormal, float3 centreNormal, float centreDepth)
{
    int2 q = AOTexelToGPixel(aoTexel);

    float qDepth = tx_GBuffer_Depth.Load(int3(q, 0)).x;
    if (IsGBufferSky(qDepth) || !(qDepth > 0.0f))
    {
        return 0.0f;
    }

    float3 qPos = tx_GBuffer_Position.Load(int3(q, 0)).xyz;
    float3 qNormal = SafeNormalize(tx_GBuffer_Normal.Load(int3(q, 0)).xyz, centreNormal);

    return AOPlaneWeight(centrePos, centreFaceNormal, centreDepth, qPos, ao.blurPlaneTolerance) * AONormalWeight(centreNormal, qNormal, ao.blurNormalPower);
}

// Returns the ambient visibility of the G-buffer pixel from the AO target, 1 if AO is off. P, depth and the shaded normal are those of the pixel.
// At full resolution it reads the AO texel of the pixel. At half resolution it blends the 4 nearest AO texels with bilinear weights, each multiplied by its bilateral weight,
// so that AO does not bleed across silhouettes or creases. If none of the 4 is on the surface of the pixel it takes the one that is nearest to it
float SampleAmbientVisibility(int2 pixel, float3 P, float depth, float3 shadedNormal)
{
    if (ao.isEnabled == 0)
    {
        return 1.0f;
    }

    int2 aoSpan = int2(ao.targetSpan);
    int2 maxTexel = aoSpan - int2(1, 1);

    if (ao.downscale <= 1)
    {
        return tx_AO.Load(int3(clamp(pixel, int2(0, 0), maxTexel), 0)).x;
    }

    float depthChange;
    float3 faceNormal = GetAOSurfaceNormal(pixel, P, depth, shadedNormal, depthChange);
    float3 centreNormal = SafeNormalize(shadedNormal, faceNormal);

    // The position of the pixel centre in AO texels, measured from the centre of texel 0
    float2 f = (float2(pixel) + 0.5f) * ao.targetSpan / ao.gBufferSpan - 0.5f;
    int2 base = int2(floor(f));
    float2 t = f - float2(base);

    float sum = 0.0f;
    float weightSum = 0.0f;
    float bestWeight = -1.0f;
    float bestValue = 1.0f;

    [unroll]
    for (int i = 0; i < 4; i++)
    {
        int2 offset = int2(i & 1, i >> 1);
        int2 texel = clamp(base + offset, int2(0, 0), maxTexel);

        float bilinear = (offset.x == 0 ? 1.0f - t.x : t.x) * (offset.y == 0 ? 1.0f - t.y : t.y);
        float bilateral = AOTexelWeight(texel, P, faceNormal, centreNormal, depth);
        float value = tx_AO.Load(int3(texel, 0)).x;

        float w = bilinear * bilateral;
        sum += w * value;
        weightSum += w;

        if (bilateral > bestWeight)
        {
            bestWeight = bilateral;
            bestValue = value;
        }
    }

    return weightSum > 1.0e-4f ? saturate(sum / weightSum) : bestValue;
}

#endif