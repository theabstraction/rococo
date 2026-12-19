// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "..\mplat.api.hlsl"

// The G-buffer shader of herringbone weave (reversing 2/2 chevron twill, wool/tweed suiting), drawn in place of g.object.ps by giving the mesh
// "!shaders/compiled/g.weave.herringbone.ps" with IMeshBuilder.SetSpecialAmbientShader. Computed from the flat-pattern UVs with no fabric texture.

static const float WEAVE_UV_METRES = 0.5f;            // Metres of the flat pattern in one UV unit
static const float WEAVE_THREADS_PER_METRE = 480.0f;  // Threads per metre, matching g.weave.ps.hlsl
static const float HERRINGBONE_STRIPE = 8.0f;         // Warp threads per chevron half-stripe before the diagonal reverses

float WeaveHash(int i, int salt)
{
    uint h = (uint)i * 747796405u + (uint)salt * 2891336453u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h = (h >> 22u) ^ h;
    return (float)(h & 0x00FFFFFFu) / 16777215.0f;
}

float WeaveArch(float x)
{
    return sqrt(saturate(1.0f - x * x));
}

GBufferOutput main(ObjectPixelVertex p)
{
    ClipScreenDoor(p.position);

    float2 uv = p.uv_and_gloss.xy;
    float2 weaveUV = uv * (WEAVE_UV_METRES * WEAVE_THREADS_PER_METRE);

    // Analytic mipmapping from the isotropic UV Jacobian footprint
    float2 footprintU = float2(ddx(weaveUV.x), ddy(weaveUV.x));
    float2 footprintV = float2(ddx(weaveUV.y), ddy(weaveUV.y));
    float threadsPerPixel = max(length(footprintU), length(footprintV));
    float detail = 1.0f - smoothstep(0.18f, 0.55f, threadsPerPixel);

    float2 cellF = floor(weaveUV);
    int2 cell = int2(cellF);
    float2 f = weaveUV - cellF;

    // Reverse the 2/2 twill direction every HERRINGBONE_STRIPE columns to form crisp vertical chevron columns
    int stripe = (int)floor(cellF.x / HERRINGBONE_STRIPE);
    bool reverse = (stripe & 1) != 0;
    int diag = reverse ? (cell.y - cell.x) : (cell.y + cell.x);
    int phase = diag & 3;
    bool isWarpOnTop = phase < 2;

    float across = isWarpOnTop ? f.x : f.y;
    float alongFloat = isWarpOnTop
        ? (phase == 0 ? 0.5f * f.y : 0.5f + 0.5f * f.y)
        : (phase == 2 ? (reverse ? 0.5f * (1.0f - f.x) : 0.5f * f.x) : (reverse ? 0.5f + 0.5f * (1.0f - f.x) : 0.5f + 0.5f * f.x));
    float x = across * 2.0f - 1.0f;
    float y = alongFloat * 2.0f - 1.0f;

    float dip = 0.72f + 0.28f * WeaveArch(y);
    float arch = WeaveArch(x) * dip;
    float gap = smoothstep(0.0f, 0.20f, arch);

    float dAcross = -x * dip / max(WeaveArch(x), 0.2f);
    float dAlong = -0.28f * y * WeaveArch(x) / max(WeaveArch(y), 0.25f);
    if (!isWarpOnTop && reverse) dAlong = -dAlong;
    float2 slope = (isWarpOnTop ? float2(dAcross, dAlong) : float2(dAlong, dAcross)) * 0.60f * detail;

    float3 N = normalize(p.worldNormal.xyz);
    float3x3 TBN = CotangentFrame(N, p.worldPosition.xyz, uv);
    float3 tn = normalize(float3(-slope.x, -slope.y, 1.0f));
    float3 bumped = normalize(mul(tn, TBN));

    // Slight light/dark alternation between ascending and descending chevron columns, as real herringbone catches light from opposite ridges
    float3 dye = p.colour.rgb;
    float stripeShade = reverse ? 0.96f : 1.04f;
    float threadTone = (isWarpOnTop ? 1.06f : 0.90f) * stripeShade;
    float variation = WeaveHash(isWarpOnTop ? cell.x : cell.y, isWarpOnTop ? 23 : 29);
    threadTone *= 0.95f + 0.10f * variation;

    static const float AVERAGE_TONE = 0.86f;
    float tone = lerp(AVERAGE_TONE, threadTone * lerp(0.42f, 1.0f, gap), detail);
    float3 albedo = dye * tone;

    float3 toEye = normalize(global.eye.xyz - p.worldPosition.xyz);
    float grazing = pow(1.0f - saturate(dot(N, toEye)), 3.0f);
    albedo += dye * 0.35f * grazing + 0.02f * grazing;

    float gloss = p.uv_and_gloss.z * lerp(1.0f, 0.82f + 0.42f * arch, detail);

    GBufferOutput output;
    output.colour = float4(albedo, saturate(gloss));
    output.normal = float4(bumped, 0.0f);
    output.depth = float4(p.position.w, 0.38f * (1.0f - gap) * detail, 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
