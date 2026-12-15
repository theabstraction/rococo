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

// The world position of the G-buffer pixel from its linear depth: rayOrigin + depth * (rayCentre + ndc.x * rayDX + ndc.y * rayDY), the basis that
// Maths::AmbientOcclusion::TryGetDepthRayBasis finds from the world to screen matrix. It costs no texture read, where the position target costs 16 bytes per read
float3 ReconstructWorldPosition(int2 pixel, float depth)
{
    float2 uv = (float2(pixel) + 0.5f) / ao.gBufferSpan;
    float2 ndc = float2(2.0f * uv.x - 1.0f, 1.0f - 2.0f * uv.y);
    float3 ray = ao.rayCentre.xyz + ndc.x * ao.rayDX.xyz + ndc.y * ao.rayDY.xyz;
    return ao.rayOrigin.xyz + depth * ray;
}

// The G-buffer pixel whose depth and normal stand for the AO texel. At half resolution the AO texel covers 2x2 G-buffer pixels and this picks the lower right, for odd spans too.
// Integer maths, so g.ssao.depth.ps, g.ssao.ps and the taps' GetTapTexel agree exactly. CPU twin: Maths::AmbientOcclusion::GetRepresentativePixel
int2 AOTexelToGPixel(int2 aoTexel)
{
    int2 gSpan = int2(ao.gBufferSpan);
    int scale = int(max(ao.downscale, 1u));
    int2 pixel = aoTexel * scale + int2(scale >> 1, scale >> 1);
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

// The world space step to the neighbour along the axis, either side, that is on the same surface and nearest in world space. Gives the change in depth of that step.
// Neighbour positions are rebuilt from the depth target, so only 4 bytes are read per neighbour
bool TryGetSurfaceStep(int2 pixel, int2 axis, float3 P, float depth, out float3 surfaceStep, out float depthChange)
{
    float depthPlus, depthMinus;
    bool isPlusUsable = IsSameSurfaceNeighbour(pixel + axis, depth, depthPlus);
    bool isMinusUsable = IsSameSurfaceNeighbour(pixel - axis, depth, depthMinus);

    float3 stepPlus = ReconstructWorldPosition(pixel + axis, depthPlus) - P;
    float3 stepMinus = P - ReconstructWorldPosition(pixel - axis, depthMinus);

    if (isPlusUsable && (!isMinusUsable || dot(stepPlus, stepPlus) <= dot(stepMinus, stepMinus)))
    {
        surfaceStep = stepPlus;
        depthChange = abs(depthPlus - depth);
        return true;
    }

    if (isMinusUsable)
    {
        surfaceStep = stepMinus;
        depthChange = abs(depth - depthMinus);
        return true;
    }

    surfaceStep = float3(0.0f, 0.0f, 0.0f);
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

// The unit vector from P to the eye
float3 GetAOToEye(float3 P)
{
    return SafeNormalize(ao.rayOrigin.xyz - P, float3(0.0f, 0.0f, 1.0f));
}

// The normal of the AO hemisphere and of the bilateral weights at the G-buffer pixel: the face normal if it can be found, else the shaded normal turned to face the eye.
// Never NaN. depthChange is as for TryReconstructAOFaceNormal, 0 if there is no face normal
float3 GetAOSurfaceNormal(int2 pixel, float3 P, float depth, float3 shadedNormal, out float depthChange)
{
    float3 toEye = GetAOToEye(P);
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

// +1 or -1 per component, +1 for zero
float2 SignNotZero(float2 v)
{
    return float2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
}

// Encodes a unit vector as a point of [-1,1]^2 on a folded octahedron. A zero vector encodes as (0,0).
// The twin of Maths::AmbientOcclusion::EncodeOctahedral in rococo.maths.cpp, whose tests in rococo.maths.test define the behaviour
float2 EncodeOctahedralNormal(float3 n)
{
    float l1 = abs(n.x) + abs(n.y) + abs(n.z);
    if (!(l1 > 0.0f))
    {
        return float2(0.0f, 0.0f);
    }

    float2 e = n.xy / l1;
    if (n.z < 0.0f)
    {
        e = (float2(1.0f, 1.0f) - abs(e.yx)) * SignNotZero(e);
    }

    return e;
}

// Decodes a point of [-1,1]^2 to a unit vector. Any point of the square gives a unit vector. The twin of Maths::AmbientOcclusion::DecodeOctahedral
float3 DecodeOctahedralNormal(float2 e)
{
    float3 n = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (n.z < 0.0f)
    {
        n.xy = (float2(1.0f, 1.0f) - abs(n.yx)) * SignNotZero(n.xy);
    }

    // |x| + |y| + |z| == 1, so the length is at least 1/sqrt(3)
    return n * rsqrt(dot(n, n));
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

// One texel of the compact AO target, which g.ssao.ps writes and g.ssao.blur.ps rewrites: (linear depth or 0 for no surface, octahedral normal, ambient visibility).
// The position is rebuilt from the depth at the centre of the G-buffer pixel that stands for the texel, so a texel costs one 8 byte read
struct AOTexel
{
    float4 raw;
    bool hasSurface;
    float depth;
    float3 position;
    float3 normal;
    float visibility;
};

AOTexel LoadAOTexel(int2 aoTexel)
{
    AOTexel t;
    t.raw = tx_AO.Load(int3(aoTexel, 0));
    t.depth = t.raw.x;
    t.hasSurface = t.depth > 0.0f;
    t.visibility = saturate(t.raw.w);
    t.normal = DecodeOctahedralNormal(t.raw.yz);
    t.position = ReconstructWorldPosition(AOTexelToGPixel(aoTexel), t.depth);
    return t;
}

// The bilateral weight of a compact AO texel for a centre, 0 if the texel has no surface
float AOTexelWeight(AOTexel s, float3 centrePos, float3 centreNormal, float centreDepth)
{
    if (!s.hasSurface)
    {
        return 0.0f;
    }

    return AOPlaneWeight(centrePos, centreNormal, centreDepth, s.position, ao.blurPlaneTolerance) * AONormalWeight(centreNormal, s.normal, ao.blurNormalPower);
}

// Returns the ambient visibility of the G-buffer pixel from the compact AO target, 1 if AO is off. depth is that of the pixel, and centreNormal its unit face normal facing the eye.
// At full resolution it reads the AO texel of the pixel. At half resolution it blends the 4 nearest AO texels with bilinear weights, each multiplied by its bilateral weight,
// so that AO does not bleed across silhouettes or creases. If none of the 4 is on the surface of the pixel it takes the one that is most alike, or 1 if none has a surface.
// It reads only the 4 compact texels: the centre position is rebuilt from the depth
float SampleAmbientVisibility(int2 pixel, float depth, float3 centreNormal)
{
    if (ao.isEnabled == 0)
    {
        return 1.0f;
    }

    int2 aoSpan = int2(ao.targetSpan);
    int2 maxTexel = aoSpan - int2(1, 1);

    if (ao.downscale <= 1)
    {
        return saturate(tx_AO.Load(int3(clamp(pixel, int2(0, 0), maxTexel), 0)).w);
    }

    float3 P = ReconstructWorldPosition(pixel, depth);

    // The position of the pixel centre in AO texels, measured from the centre of texel 0
    float2 f = (float2(pixel) + 0.5f) * ao.targetSpan / ao.gBufferSpan - 0.5f;
    int2 base = int2(floor(f));
    float2 t = f - float2(base);

    float sum = 0.0f;
    float weightSum = 0.0f;
    float bestWeight = 0.0f;
    float bestValue = 1.0f;

    [unroll]
    for (uint i = 0; i < 4; i++)
    {
        int2 offset = int2(int(i & 1u), int(i >> 1u));
        int2 texel = clamp(base + offset, int2(0, 0), maxTexel);

        AOTexel s = LoadAOTexel(texel);

        float bilinear = (offset.x == 0 ? 1.0f - t.x : t.x) * (offset.y == 0 ? 1.0f - t.y : t.y);
        float bilateral = AOTexelWeight(s, P, centreNormal, depth);

        float w = bilinear * bilateral;
        sum += w * s.visibility;
        weightSum += w;

        if (bilateral > bestWeight)
        {
            bestWeight = bilateral;
            bestValue = s.visibility;
        }
    }

    return weightSum > 1.0e-4f ? saturate(sum / weightSum) : bestValue;
}

#endif