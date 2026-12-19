// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "..\mplat.api.hlsl"

// The G-buffer shader of 2x2 basket weave (oxford, mat, hopsack), drawn in place of g.object.ps by giving the mesh
// "!shaders/compiled/g.weave.basket.ps" with IMeshBuilder.SetSpecialAmbientShader. Computed from the flat-pattern UVs with no fabric texture.

static const float WEAVE_UV_METRES = 0.5f;            // Metres of the flat pattern in one UV unit
static const float WEAVE_THREADS_PER_METRE = 480.0f;  // Individual yarn threads per metre, paired 2x2 into basket blocks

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
    float2 blockF = floor(weaveUV * 0.5f);
    int2 block = int2(blockF);
    float2 bf = weaveUV * 0.5f - blockF; // [0, 1) within the 2x2 paired yarn block

    // 2x2 basket weave: paired warp yarns cross over and under paired weft yarns in a bold checkerboard
    bool isWarpOnTop = ((block.x + block.y) & 1) == 0;

    float acrossPair = isWarpOnTop ? bf.x : bf.y;
    float alongPair = isWarpOnTop ? bf.y : bf.x;

    // Two parallel yarns side by side within the pair, separated by a fine central crease
    float acrossYarn = frac(acrossPair * 2.0f);
    float xYarn = acrossYarn * 2.0f - 1.0f;
    float xPair = acrossPair * 2.0f - 1.0f;
    float yPair = alongPair * 2.0f - 1.0f;

    float dip = 0.70f + 0.30f * WeaveArch(yPair);
    float pairEnvelope = 0.80f + 0.20f * WeaveArch(xPair);
    float yarnArch = WeaveArch(xYarn);
    float arch = yarnArch * pairEnvelope * dip;

    // Deeper shadow at the edges of the 2x2 block, lighter crease between the two paired yarns
    float blockEdge = smoothstep(0.0f, 0.16f, min(acrossPair, 1.0f - acrossPair)) * smoothstep(0.0f, 0.14f, min(alongPair, 1.0f - alongPair));
    float pairCrease = 0.72f + 0.28f * smoothstep(0.0f, 0.12f, abs(acrossPair - 0.5f));
    float gap = saturate(blockEdge * pairCrease * smoothstep(0.0f, 0.18f, arch));

    float dAcross = -xYarn * dip * pairEnvelope / max(yarnArch, 0.22f);
    float dAlong = -0.30f * yPair * yarnArch / max(WeaveArch(yPair), 0.25f);
    float2 slope = (isWarpOnTop ? float2(dAcross, dAlong) : float2(dAlong, dAcross)) * 0.58f * detail;

    float3 N = normalize(p.worldNormal.xyz);
    float3x3 TBN = CotangentFrame(N, p.worldPosition.xyz, uv);
    float3 tn = normalize(float3(-slope.x, -slope.y, 1.0f));
    float3 bumped = normalize(mul(tn, TBN));

    float3 dye = p.colour.rgb;
    float threadTone = isWarpOnTop ? 1.05f : 0.92f;
    float variation = WeaveHash(isWarpOnTop ? cell.x : cell.y, isWarpOnTop ? 31 : 37);
    threadTone *= 0.95f + 0.10f * variation;

    static const float AVERAGE_TONE = 0.86f;
    float tone = lerp(AVERAGE_TONE, threadTone * lerp(0.40f, 1.0f, gap), detail);
    float3 albedo = dye * tone;

    float3 toEye = normalize(global.eye.xyz - p.worldPosition.xyz);
    float grazing = pow(1.0f - saturate(dot(N, toEye)), 3.0f);
    albedo += dye * 0.35f * grazing + 0.02f * grazing;

    float gloss = p.uv_and_gloss.z * lerp(1.0f, 0.78f + 0.44f * arch, detail);

    GBufferOutput output;
    output.colour = float4(albedo, saturate(gloss));
    output.normal = float4(bumped, 0.0f);
    output.depth = float4(p.position.w, 0.40f * (1.0f - gap) * detail, 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
