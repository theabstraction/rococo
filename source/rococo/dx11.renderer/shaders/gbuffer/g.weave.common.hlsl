// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Shared cloth helpers of the weave shaders (g.weave.ps, g.weave.twill.ps, g.weave.herringbone.ps, g.weave.basket.ps):
// mid-scale slub, heathering and yarn grain that stay visible after the fine thread weave has faded out with distance,
// and the matte cloth finish with a soft microfiber sheen at grazing angles. An include only: its name does not end in .ps.hlsl,
// so the shader monitor skips it.

// Smooth value noise in [0, 1], from a hash of the lattice corners
float ClothHash(float2 c)
{
    float3 p = frac(float3(c.x, c.y, c.x) * float3(0.1031f, 0.1030f, 0.0973f));
    p += dot(p, p.yzx + 33.33f);
    return frac((p.x + p.y) * p.z);
}

float ClothValueNoise(float2 x)
{
    float2 i = floor(x);
    float2 f = frac(x);
    float2 u = f * f * (3.0f - 2.0f * f);
    float a = ClothHash(i);
    float b = ClothHash(i + float2(1.0f, 0.0f));
    float c = ClothHash(i + float2(0.0f, 1.0f));
    float d = ClothHash(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// How much of a noise of the given lattice coordinates a pixel can resolve: 1 when a lattice cell spans several pixels, 0 near and beyond the Nyquist limit
float ClothNoiseVisibility(float2 lattice)
{
    float cellsPerPixel = max(length(float2(ddx(lattice.x), ddy(lattice.x))), length(float2(ddx(lattice.y), ddy(lattice.y))));
    return 1.0f - smoothstep(0.20f, 0.50f, cellsPerPixel);
}

struct ClothVariation
{
    float albedo;       // Multiplier of the albedo, about 1
    float gloss;        // Added to the gloss, small
    float2 slope;       // Macro normal slope in the UV tangent frame
};

// Mid-scale fabric variation in garment UV space. uvMetres is the flat pattern position in metres
ClothVariation ClothMidScale(float2 uvMetres)
{
    // Yarn slub: about 5 cm along the yarn and 1.5 cm across it, stretched along the warp (v)
    float2 slubLattice = float2(uvMetres.x / 0.015f, uvMetres.y / 0.050f);
    float slubFade = ClothNoiseVisibility(slubLattice);
    float slub = (ClothValueNoise(slubLattice) - 0.5f) * slubFade;

    // Yarn grain across the weft: about 2.5 cm along the weft and 0.8 cm across it
    float2 grainLattice = float2(uvMetres.x / 0.025f, uvMetres.y / 0.008f);
    float grainFade = ClothNoiseVisibility(grainLattice);
    float grain = (ClothValueNoise(grainLattice + 17.3f) - 0.5f) * grainFade;

    // Heathering: gentle dye variation of about 15 cm
    float2 heatherLattice = uvMetres / 0.150f;
    float heatherFade = ClothNoiseVisibility(heatherLattice);
    float heather = (ClothValueNoise(heatherLattice + 41.7f) - 0.5f) * heatherFade;

    ClothVariation v;
    v.albedo = 1.0f + 0.07f * slub + 0.04f * grain + 0.08f * heather;
    v.gloss = 0.03f * slub - 0.02f * heather;

    // Gentle macro normal: the slopes of the slub and heather fields, by finite differences in lattice space
    float e = 0.5f;
    float slubDx = ClothValueNoise(slubLattice + float2(e, 0.0f)) - ClothValueNoise(slubLattice - float2(e, 0.0f));
    float slubDy = ClothValueNoise(slubLattice + float2(0.0f, e)) - ClothValueNoise(slubLattice - float2(0.0f, e));
    float heatherDx = ClothValueNoise(heatherLattice + float2(e, 0.0f) + 41.7f) - ClothValueNoise(heatherLattice - float2(e, 0.0f) + 41.7f);
    float heatherDy = ClothValueNoise(heatherLattice + float2(0.0f, e) + 41.7f) - ClothValueNoise(heatherLattice - float2(0.0f, e) + 41.7f);
    v.slope = float2(slubDx, slubDy) * 0.10f * slubFade + float2(heatherDx, heatherDy) * 0.06f * heatherFade;
    return v;
}

// Applies the mid-scale variation to the weave's albedo and bumped normal. TBN is the cotangent frame of the surface
void ApplyClothMidScale(inout float3 albedo, inout float3 bumped, float3x3 TBN, ClothVariation v)
{
    albedo *= v.albedo;
    float3 tn = normalize(float3(-v.slope.x, -v.slope.y, 1.0f));
    bumped = normalize(bumped + mul(tn, TBN) - mul(float3(0.0f, 0.0f, 1.0f), TBN));
}

// Soft microfiber sheen: the fuzz of the fibres scatters light at grazing angles, tinted by the dye, so it lifts the cloth near its silhouette
// without glowing where the cloth is dark. N is the geometric normal, toEye the unit vector from the surface to the eye
float3 ClothSheen(float3 dye, float3 N, float3 toEye, float variation)
{
    float grazing = pow(1.0f - saturate(dot(N, toEye)), 4.0f);
    return dye * 0.22f * grazing * variation;
}

// Matte cloth gloss: kept low whatever the vertex gloss, and broken up a little by the weave and the mid-scale variation
float ClothGloss(float vertexGloss, float weaveGloss, float variationGloss)
{
    return saturate(min(vertexGloss, 0.08f) * weaveGloss + variationGloss);
}

// ---- Yarn contact and twisted fibres ----

struct FibreTwist
{
    float shade;    // Multiplier of the yarn tone from the twisted plies and fibrils, about 1
    float2 slope;   // Tangent-space tilt along the diagonal twist: x along the yarn, y across it
};

// Opposed helical twist of a yarn's plies. along is in thread widths along the yarn, x is -1 to 1 across the yarn.
// Neighbouring strands alternate twist direction (S and Z twist). fw is the threads a pixel spans, used to fade the twist before it aliases
FibreTwist EvalTwistedFibre(float along, float x, int strandIndex, float fw)
{
    float twistSign = ((strandIndex & 1) == 0) ? 1.0f : -1.0f;
    float strandPhase = 6.2831853f * ClothHash(float2((float)strandIndex, 3.7f));

    // Cylindrical foreshortening: the plies wrap around the round yarn, so they crowd toward its edges
    float xc = clamp(x, -0.95f, 0.95f);
    float across = asin(xc) / 3.14159265f;
    float dAcrossDx = 1.0f / (3.14159265f * sqrt(1.0f - xc * xc));

    // Slight organic wander of the strand across its width, a few percent of a thread
    float wobble = 0.03f * sin(along * 1.9f + strandPhase);

    // Two to three plies spiralling along the yarn: about 2.5 turns per thread length, slanted across the yarn
    static const float PLY_FREQ = 2.5f;
    static const float PLY_PITCH = 2.6f;
    float phi = 6.2831853f * (along * PLY_FREQ + twistSign * (across + wobble) * PLY_PITCH) + strandPhase;
    // Finer fibrils within the plies
    float psi = 6.2831853f * (along * PLY_FREQ * 2.6f + twistSign * (across + wobble) * PLY_PITCH * 2.0f) + 1.7f * strandPhase;

    // Spun fibre noise stretched along the helical plies: neighbouring plies vary slightly in thickness and brightness
    float2 helix = float2(phi * 0.45f, (along * PLY_PITCH - twistSign * across * PLY_FREQ) * 1.6f + 0.37f * (float)strandIndex);
    float spun = ClothValueNoise(helix) - 0.5f;
    float spunVis = ClothNoiseVisibility(helix);

    // Fade each harmonic by its own screen footprint
    float plyVis = 1.0f - smoothstep(0.12f, 0.40f, fw * PLY_FREQ);
    float fibVis = 1.0f - smoothstep(0.12f, 0.40f, fw * PLY_FREQ * 2.6f);

    float ridge = cos(phi) * (1.0f + 0.6f * spun * spunVis);
    float fibril = cos(psi);

    FibreTwist t;
    t.shade = 1.0f + 0.11f * ridge * plyVis + 0.05f * spun * spunVis * plyVis + 0.035f * fibril * fibVis;
    // Slopes of the ridge height along and across the yarn, scaled to a gentle tilt; across is converted back to x
    float dAlong = -sin(phi) * 6.2831853f * PLY_FREQ;
    float dAcross = -sin(phi) * 6.2831853f * twistSign * PLY_PITCH * dAcrossDx;
    t.slope = float2(dAlong, dAcross) * 0.035f * plyVis + float2(-sin(psi), -sin(psi) * twistSign * dAcrossDx) * 0.012f * fibVis;
    return t;
}

// ---- Continuous warp and weft yarns ----

// Rounded cylindrical cross-section of a yarn. x is -1 to 1 across it, clamped gently at the edges so the sides stay rounded and the normal does not blow up
float YarnCylinder(float x)
{
    float xc = clamp(x, -0.95f, 0.95f);
    return sqrt(1.0f - xc * xc);
}

struct WeaveYarn
{
    float height;   // Surface height of the yarn: its over/under centre line plus its rounded cross-section
    float2 slope;   // d(height)/d(weaveUV), in weave coordinates (u, v)
    float round;    // Rounded cross-section, 1 at the crown, about 0.3 at the edges
    FibreTwist fibre;
};

// One yarn at a pixel. x is -1 to 1 across the yarn, along its position along it in thread widths, over in -1 to 1 (+1 where it passes over the crossing yarn),
// dOver its derivative along the yarn, strand its index, isWarp true for a warp yarn (running along v)
WeaveYarn EvalWeaveYarn(float x, float along, float over, float dOver, int strand, bool isWarp, float fw)
{
    static const float CYLINDER = 0.55f;   // Height of the rounded cross-section
    static const float UNDULATION = 0.50f; // Half the rise and fall of the centre line between over and under

    float xc = clamp(x, -0.95f, 0.95f);
    float cyl = YarnCylinder(x);

    WeaveYarn y;
    y.round = cyl;
    y.height = UNDULATION * over + CYLINDER * cyl;
    y.fibre = EvalTwistedFibre(along, x, strand, fw);

    // Across the yarn the coordinate x changes by 2 per thread
    float acrossSlope = CYLINDER * (-xc / cyl) * 2.0f + y.fibre.slope.y;
    float alongSlope = UNDULATION * dOver + y.fibre.slope.x;
    y.slope = isWarp ? float2(acrossSlope, alongSlope) : float2(alongSlope, acrossSlope);
    return y;
}

struct WeaveSurface
{
    float2 slope;
    float shade;    // Contact shade, about 0.78 where one yarn tucks under the other, 1 at the crowns
    float tone;     // Yarn tone of the visible yarn
    float fibre;    // Twist and spun fibre shade of the visible yarn
    float round;    // Rounded cross-section of the visible yarn
};

// Blends the warp and weft by height, so the visible boundary follows the rounded yarn that arches over, not the square cell
WeaveSurface BlendWeaveYarns(WeaveYarn warp, WeaveYarn weft, float warpTone, float weftTone, float detail)
{
    float diff = warp.height - weft.height;
    float wWarp = smoothstep(-0.06f, 0.06f, diff);
    WeaveSurface s;
    s.slope = lerp(weft.slope, warp.slope, wWarp) * 0.62f * detail;
    // Contact: where the losing yarn lies close beneath the winner, one tucks under the other
    float closeness = 1.0f - smoothstep(0.0f, 0.45f, abs(diff));
    s.round = lerp(weft.round, warp.round, wWarp);
    float crease = 1.0f - 0.16f * (1.0f - s.round);
    s.shade = min(1.0f - 0.20f * closeness, crease);
    s.tone = lerp(weftTone, warpTone, wWarp);
    s.fibre = lerp(weft.fibre.shade, warp.fibre.shade, wWarp);
    return s;
}

// ---- Boning seam crease shadow and subtle flanking topstitch ----
// seamDistNorm is carried in vertex colour.a: 0 on a boning seam edge, rising to 1 at the outer edge of the seam band (and 1 everywhere when boning is None).
// uvMetres is the flat garment pattern position in metres, used for an analytically antialiased stitch dash along the seam.
void ApplyBoningSeamShade(inout float3 albedo, inout float occlusion, float seamDistNorm, float2 uvMetres)
{
    if (seamDistNorm >= 0.99f)
    {
        return;
    }

    // Soft crease darkening right in the seam valley
    float crease = 1.0f - smoothstep(0.0f, 0.30f, seamDistNorm);
    albedo *= 1.0f - 0.30f * crease;
    occlusion = saturate(occlusion + 0.38f * crease);

    // Subtle flanking topstitch dashes ~3 mm either side of the seam, faded before Nyquist to avoid moire at a distance
    float stitchBand = exp(-pow((seamDistNorm - 0.24f) / 0.055f, 2.0f));
    float stitchCoord = (uvMetres.x + uvMetres.y) / 0.0048f;
    float stitchPerPixel = length(float2(ddx(stitchCoord), ddy(stitchCoord)));
    float stitchFade = 1.0f - smoothstep(0.18f, 0.45f, stitchPerPixel);
    float dash = smoothstep(-0.15f, 0.35f, cos(6.2831853f * stitchCoord));
    albedo *= 1.0f - 0.14f * stitchBand * dash * stitchFade;
}
