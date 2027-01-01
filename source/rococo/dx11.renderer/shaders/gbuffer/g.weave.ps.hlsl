// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "..\mplat.api.hlsl"
#include "g.button.shadow.hlsl"
#include "g.weave.common.hlsl"

// The G-buffer shader of woven cloth, such as the tailored shirt of the animatrix, drawn in place of g.object.ps by giving the mesh
// "!shaders/compiled/g.weave.ps" with IMeshBuilder.SetSpecialAmbientShader. It needs no fabric texture: the weave is computed from the UVs.
// It writes the G-buffer as g.object.ps does, so the lighting, shadows, environment reflection and the screen door transparency of the instance
// (IBody.SetTransparency, the skin link debug view) are those of any other object.
//
// The UVs of the tailored shirts are the flat pattern's coordinates in metres, divided by SHIRT_UV_METRES (0.5) in animatrix, so one UV unit is half a metre of cloth.
// The dye is the vertex colour. The sleeve colour presets give the sleeves their own vertex colour, so the weave follows the preset.

static const float WEAVE_UV_METRES = 0.5f;          // Metres of the flat pattern in one UV unit
static const float WEAVE_THREADS_PER_METRE = 480.0f;  // Threads of the plain weave per metre, about 12 to the inch: a coarse cotton, resolved without aliasing at arm's length

// A cheap hash of a thread index, 0 to 1, for the slight differences between the threads of real yarn
float WeaveHash(int i, int salt)
{
    uint h = (uint)i * 747796405u + (uint)salt * 2891336453u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h = (h >> 22u) ^ h;
    return (float)(h & 0x00FFFFFFu) / 16777215.0f;
}

// The rounded top of a thread across its width: 1 at the middle, 0 at its edges. x is -1 to 1 across the thread
float WeaveArch(float x)
{
    return sqrt(saturate(1.0f - x * x));
}

GBufferOutput main(ObjectPixelVertex p)
{
    // A translucent instance, such as the shirt seen through to its skin links (IBody.SetTransparency), drops a dithered fraction of its pixels
    ClipScreenDoor(p.position);

    float2 uv = p.uv_and_gloss.xy;
    float2 weaveUV = uv * (WEAVE_UV_METRES * WEAVE_THREADS_PER_METRE); // In threads

    // Analytic mipmapping: the threads a pixel spans, from the screen-space Jacobian of the weave coordinates, the same whichever way the threads run on screen.
    // A thread spans two pixels at 0.5 threads per pixel, the Nyquist limit, so the thread detail starts fading well before that and is gone by about 0.55,
    // which leaves no moire and no jumps where the footprint changes from one triangle to the next
    float2 footprintU = float2(ddx(weaveUV.x), ddy(weaveUV.x));
    float2 footprintV = float2(ddx(weaveUV.y), ddy(weaveUV.y));
    float threadsPerPixel = max(length(footprintU), length(footprintV));
    float detail = 1.0f - smoothstep(0.18f, 0.55f, threadsPerPixel);

    float2 cellF = floor(weaveUV);
    int2 cell = int2(cellF);
    float2 f = weaveUV - cellF;

    // Plain 1x1 weave: continuous warp (running along v) and weft (running along u) yarns, each rising over and dipping under the crossing yarns
    float warpX = f.x * 2.0f - 1.0f;
    float weftX = f.y * 2.0f - 1.0f;
    float warpSign = ((cell.x & 1) == 0) ? 1.0f : -1.0f;
    float weftSign = ((cell.y & 1) == 0) ? -1.0f : 1.0f;
    float warpOver = warpSign * sin(3.14159265f * weaveUV.y);
    float weftOver = weftSign * sin(3.14159265f * weaveUV.x);
    WeaveYarn warp = EvalWeaveYarn(warpX, weaveUV.y, warpOver, warpSign * 3.14159265f * cos(3.14159265f * weaveUV.y), cell.x, true, threadsPerPixel);
    WeaveYarn weft = EvalWeaveYarn(weftX, weaveUV.x, weftOver, weftSign * 3.14159265f * cos(3.14159265f * weaveUV.x), cell.y, false, threadsPerPixel);

    float warpVar = 0.95f + 0.10f * WeaveHash(cell.x, 1);
    float weftVar = 0.95f + 0.10f * WeaveHash(cell.y, 2);
    WeaveSurface surf = BlendWeaveYarns(warp, weft, 1.03f * warpVar, 0.95f * weftVar, detail);
    float2 slope = surf.slope;
    float arch = surf.round;
    float gap = surf.shade;

    float3 N = normalize(p.worldNormal.xyz);
    float3x3 TBN = CotangentFrame(N, p.worldPosition.xyz, uv);
    float3 tn = normalize(float3(-slope.x, -slope.y, 1.0f));
    float3 bumped = normalize(mul(tn, TBN));

    // Yarn colour: the dye, a little different for the warp and the weft, with a slight variation from thread to thread
    float3 dye = p.colour.rgb;

    // The average of the weave, seen at a distance: the mean of the thread tones and the darkening of the gaps
    static const float AVERAGE_TONE = 0.86f;
    float tone = lerp(AVERAGE_TONE, surf.tone * gap, detail);
    float3 albedo = dye * tone * lerp(1.0f, surf.fibre, detail);

    // Cotton sheen: the micro fuzz of the fibres scatters light at grazing angles
    // Mid-scale slub, yarn grain and heathering, visible at 2 to 10 m after the thread weave has faded out
    ClothVariation cloth = ClothMidScale(uv * WEAVE_UV_METRES);
    ApplyClothMidScale(albedo, bumped, TBN, cloth);

    // Matte cloth with a soft microfiber sheen at grazing angles, in place of the plastic look
    float3 toEye = normalize(global.eye.xyz - p.worldPosition.xyz);
    albedo += ClothSheen(dye, N, toEye, cloth.albedo);

    // Cloth is rough: a low gloss, a little higher on the tops of the threads
    float gloss = ClothGloss(p.uv_and_gloss.z, lerp(1.0f, 0.8f + 0.4f * arch, detail), cloth.gloss);

    GBufferOutput output;
    output.colour = float4(albedo, saturate(gloss));
    output.normal = float4(bumped, 0.0f); // metalness 0
    // The gaps between the threads occlude some of the ambient light
    output.depth = float4(p.position.w, StoreButtonShadow(0.6f * (1.0f - gap) * detail, ButtonContactShadow(p.worldPosition.xyz, N, 0.0f)), 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
