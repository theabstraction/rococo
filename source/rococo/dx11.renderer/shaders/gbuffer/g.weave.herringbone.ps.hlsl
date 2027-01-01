// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "..\mplat.api.hlsl"
#include "g.button.shadow.hlsl"
#include "g.weave.common.hlsl"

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

    // 2/2 herringbone: continuous warp and weft yarns, each passing over 2 crossing yarns, then under 2, stepping the opposite way in reversed columns
    float warpX = f.x * 2.0f - 1.0f;
    float weftX = f.y * 2.0f - 1.0f;
    float halfPi = 1.57079633f;
    float dir = reverse ? -1.0f : 1.0f;
    float warpArg = halfPi * (weaveUV.y + dir * (float)cell.x);
    float weftArg = halfPi * (weaveUV.x + dir * (float)cell.y + (reverse ? 2.0f : -3.0f));
    WeaveYarn warp = EvalWeaveYarn(warpX, weaveUV.y, sin(warpArg), halfPi * cos(warpArg), cell.x, true, threadsPerPixel);
    WeaveYarn weft = EvalWeaveYarn(weftX, weaveUV.x, cos(weftArg), -halfPi * sin(weftArg), cell.y, false, threadsPerPixel);

    float stripeShade = reverse ? 0.96f : 1.04f;
    float warpVar = 0.95f + 0.10f * WeaveHash(cell.x, 23);
    float weftVar = 0.95f + 0.10f * WeaveHash(cell.y, 29);
    WeaveSurface surf = BlendWeaveYarns(warp, weft, 1.06f * warpVar * stripeShade, 0.90f * weftVar * stripeShade, detail);
    float2 slope = surf.slope;
    float arch = surf.round;
    float gap = surf.shade;

    float3 N = normalize(p.worldNormal.xyz);
    float3x3 TBN = CotangentFrame(N, p.worldPosition.xyz, uv);
    float3 tn = normalize(float3(-slope.x, -slope.y, 1.0f));
    float3 bumped = normalize(mul(tn, TBN));

    // Slight light/dark alternation between ascending and descending chevron columns, as real herringbone catches light from opposite ridges
    float3 dye = p.colour.rgb;

    static const float AVERAGE_TONE = 0.86f;
    float tone = lerp(AVERAGE_TONE, surf.tone * gap, detail);
    float3 albedo = dye * tone * lerp(1.0f, surf.fibre, detail);

    // Mid-scale slub, yarn grain and heathering, visible at 2 to 10 m after the thread weave has faded out
    ClothVariation cloth = ClothMidScale(uv * WEAVE_UV_METRES);
    ApplyClothMidScale(albedo, bumped, TBN, cloth);

    // Matte cloth with a soft microfiber sheen at grazing angles, in place of the plastic look
    float3 toEye = normalize(global.eye.xyz - p.worldPosition.xyz);
    albedo += ClothSheen(dye, N, toEye, cloth.albedo);

    float gloss = ClothGloss(p.uv_and_gloss.z, lerp(1.0f, 0.82f + 0.42f * arch, detail), cloth.gloss);

    GBufferOutput output;
    output.colour = float4(albedo, saturate(gloss));
    output.normal = float4(bumped, 0.0f);
    output.depth = float4(p.position.w, StoreButtonShadow(0.6f * (1.0f - gap) * detail, ButtonContactShadow(p.worldPosition.xyz, N, 0.0f)), 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
