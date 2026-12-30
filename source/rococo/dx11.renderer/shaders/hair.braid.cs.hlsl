// DirectCompute generator for Animatrix braided hair maps (ring buns and ponytails).
// Evaluates a three-strand elliptical plait analytically in model space so the CPU mesh displacement (animatrix.hair.braid.cpp)
// matches the GPU maps with zero CPU texture generation. Tiled seamlessly in both U and V for both twistTurns = 0 (ponytail) and 1 (ring bun).

cbuffer BraidParams : register(b0)
{
    uint texSize;
    float depthStrength;
    float twistTurns;
    float roughnessMin;
    float roughnessMax;
    float filamentSlope;
    float aoFloor;
    float pad0;
};

RWTexture2D<unorm float2> outScales  : register(u0);
RWTexture2D<unorm float4> outNormal  : register(u1);
RWTexture2D<unorm float4> outSRMF    : register(u2);
RWTexture2D<unorm float4> outTangent : register(u3);

static const float PI_F = 3.14159265359f;
static const float TWO_PI_F = 6.28318530718f;
static const int BRAID_STRANDS = 3;
static const float BRAID_SWING_ACROSS = 0.45f;
static const float BRAID_SWING_OUT = 0.32f;
static const float BRAID_STRAND_HALF_WIDTH = 0.44f;
static const float BRAID_STRAND_HALF_DEPTH = 0.28f;
static const float BRAID_TILE_WIDTH = 1.62f;
static const float BRAID_PERIOD_LENGTH = 3.0f;
static const float BRAID_REPEAT_LENGTH = 6.0f; // 2 braid periods per texture repeat
static const float BRAID_CORE_HEIGHT = -0.05f;
static const float BRAID_H_MIN = -0.05f;
static const float BRAID_H_RANGE = 0.65f; // -0.05 to +0.60
static const float BRAID_RELIEF_OF_TUBE = 0.42f;
static const float BRAID_DEPTH_RANGE = 2.0f;
static const float BRAID_HAIRS_PER_STRAND_TOP = 36.0f;
static const float BRAID_HAIRS_CORE = 128.0f;

float WrapTile(float dx)
{
    return dx - BRAID_TILE_WIDTH * floor(dx / BRAID_TILE_WIDTH + 0.5f);
}

uint HashU32(uint v)
{
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    v ^= v >> 16;
    return v;
}

float Hash01(uint strand, uint hair, uint salt)
{
    uint h = HashU32(strand * 0x9e3779b9u ^ HashU32(hair * 0x85ebca6bu + salt * 0xc2b2ae35u));
    return (float)(h & 0x00ffffffu) / (float)0x01000000u;
}

float3 NormalizeOr(float3 v, float3 fallback)
{
    float len2 = dot(v, v);
    return len2 > 1.0e-12f ? v * rsqrt(len2) : fallback;
}

struct BraidSurface
{
    float height;
    float3 normal;   // Cylinder tangent space: x along +U, y along +V, z out of cylinder
    float3 across;   // Across-strand tangent in cylinder tangent space
    float2 dir;      // Unit strand direction in (U, V)
    float around;    // 0..1 across the visible top of the strand (or across tile on core)
    float t;         // Curve parameter along the strand
    int strand;      // 0..2 or -1 for core
};

// Analytic height only, used for crevice AO and relief slope finite differences
float EvalBraidHeight(float u, float v, float twist)
{
    float shear = twist * BRAID_TILE_WIDTH / BRAID_REPEAT_LENGTH;
    float z = v * BRAID_REPEAT_LENGTH;
    float x = WrapTile(u * BRAID_TILE_WIDTH - shear * z);
    float dcz = BRAID_PERIOD_LENGTH / TWO_PI_F;
    float bestH = BRAID_CORE_HEIGHT;

    [unroll]
    for (int i = 0; i < BRAID_STRANDS; i++)
    {
        float p = TWO_PI_F * (float)i / (float)BRAID_STRANDS;
        float t = TWO_PI_F * z / BRAID_PERIOD_LENGTH;

        // Two Newton steps find the closest point on the projected 2D centreline (cx(t), cz(t))
        [unroll]
        for (int iter = 0; iter < 2; iter++)
        {
            float ph = t + p;
            float cx = BRAID_SWING_ACROSS * sin(ph);
            float cz = BRAID_PERIOD_LENGTH * t / TWO_PI_F;
            float dcx = BRAID_SWING_ACROSS * cos(ph);
            float rx = WrapTile(x - cx);
            float rz = z - cz;
            t += (rx * dcx + rz * dcz) / (dcx * dcx + dcz * dcz);
        }

        float ph = t + p;
        float cx = BRAID_SWING_ACROSS * sin(ph);
        float cy = BRAID_SWING_OUT * sin(2.0f * ph);
        float cz = BRAID_PERIOD_LENGTH * t / TWO_PI_F;
        float3 d = NormalizeOr(float3(BRAID_SWING_ACROSS * cos(ph), 2.0f * BRAID_SWING_OUT * cos(2.0f * ph), dcz), float3(0.0f, 0.0f, 1.0f));
        float3 side = NormalizeOr(float3(d.z, 0.0f, -d.x), float3(1.0f, 0.0f, 0.0f));
        float3 up = NormalizeOr(cross(d, side), float3(0.0f, 1.0f, 0.0f));

        float rx = WrapTile(x - cx);
        float rz = z - cz;
        float uCross = rx * side.x + rz * side.z;
        float cs = uCross / BRAID_STRAND_HALF_WIDTH;
        if (abs(cs) < 1.0f)
        {
            float sn = sqrt(max(1.0f - cs * cs, 0.0f));
            float h = cy + BRAID_STRAND_HALF_DEPTH * sn * up.y;
            if (h > bestH) bestH = h;
        }
    }
    return bestH;
}

BraidSurface EvalBraidSurface(float u, float v, float twist)
{
    float shear = twist * BRAID_TILE_WIDTH / BRAID_REPEAT_LENGTH;
    float z = v * BRAID_REPEAT_LENGTH;
    float x = WrapTile(u * BRAID_TILE_WIDTH - shear * z);
    float dcz = BRAID_PERIOD_LENGTH / TWO_PI_F;

    BraidSurface best;
    best.height = BRAID_CORE_HEIGHT;
    best.normal = float3(0.0f, 0.0f, 1.0f);
    best.across = NormalizeOr(float3(1.0f, -shear, 0.0f), float3(1.0f, 0.0f, 0.0f));
    best.dir = NormalizeOr(float3(shear, 1.0f, 0.0f), float3(0.0f, 1.0f, 0.0f)).xy;
    best.around = frac((x / BRAID_TILE_WIDTH) + 0.5f);
    best.t = TWO_PI_F * z / BRAID_PERIOD_LENGTH;
    best.strand = -1;

    [unroll]
    for (int i = 0; i < BRAID_STRANDS; i++)
    {
        float p = TWO_PI_F * (float)i / (float)BRAID_STRANDS;
        float t = TWO_PI_F * z / BRAID_PERIOD_LENGTH;

        [unroll]
        for (int iter = 0; iter < 2; iter++)
        {
            float ph = t + p;
            float cx = BRAID_SWING_ACROSS * sin(ph);
            float cz = BRAID_PERIOD_LENGTH * t / TWO_PI_F;
            float dcx = BRAID_SWING_ACROSS * cos(ph);
            float rx = WrapTile(x - cx);
            float rz = z - cz;
            t += (rx * dcx + rz * dcz) / (dcx * dcx + dcz * dcz);
        }

        float ph = t + p;
        float cx = BRAID_SWING_ACROSS * sin(ph);
        float cy = BRAID_SWING_OUT * sin(2.0f * ph);
        float cz = BRAID_PERIOD_LENGTH * t / TWO_PI_F;
        float3 d = NormalizeOr(float3(BRAID_SWING_ACROSS * cos(ph), 2.0f * BRAID_SWING_OUT * cos(2.0f * ph), dcz), float3(0.0f, 0.0f, 1.0f));
        float3 side = NormalizeOr(float3(d.z, 0.0f, -d.x), float3(1.0f, 0.0f, 0.0f));
        float3 up = NormalizeOr(cross(d, side), float3(0.0f, 1.0f, 0.0f));

        float rx = WrapTile(x - cx);
        float rz = z - cz;
        float uCross = rx * side.x + rz * side.z;
        float cs = uCross / BRAID_STRAND_HALF_WIDTH;
        if (abs(cs) < 1.0f)
        {
            float sn = sqrt(max(1.0f - cs * cs, 0.0f));
            float h = cy + BRAID_STRAND_HALF_DEPTH * sn * up.y;
            if (h > best.height)
            {
                float3 n = NormalizeOr(side * (cs / BRAID_STRAND_HALF_WIDTH) + up * (sn / BRAID_STRAND_HALF_DEPTH), up);
                float3 a = NormalizeOr(side * (-BRAID_STRAND_HALF_WIDTH * sn) + up * (BRAID_STRAND_HALF_DEPTH * cs), side);
                // Shear x' = x + shear*z tilts normals by inverse transpose; map model (x, z, y) to tangent (U, V, N)
                float3 nTan = NormalizeOr(float3(n.x, n.z - shear * n.x, n.y), float3(0.0f, 0.0f, 1.0f));
                float3 aTan = NormalizeOr(float3(a.x, a.z - shear * a.x, a.y), float3(1.0f, 0.0f, 0.0f));
                float2 dirUV = NormalizeOr(float3(d.x + shear * d.z, d.z, 0.0f), float3(0.0f, 1.0f, 0.0f)).xy;

                best.height = h;
                best.normal = nTan;
                best.across = aTan;
                best.dir = dirUV;
                best.around = 0.5f - 0.5f * cs;
                best.t = t;
                best.strand = i;
            }
        }
    }
    return best;
}

static const float2 BRAID_AO_RING[8] = {
    float2( 1.0f,  0.0f), float2( 0.70710678f,  0.70710678f),
    float2( 0.0f,  1.0f), float2(-0.70710678f,  0.70710678f),
    float2(-1.0f,  0.0f), float2(-0.70710678f, -0.70710678f),
    float2( 0.0f, -1.0f), float2( 0.70710678f, -0.70710678f)
};

[numthreads(8, 8, 1)]
void main(uint3 gid : SV_DispatchThreadID)
{
    if (gid.x >= texSize || gid.y >= texSize) return;

    float invSize = 1.0f / (float)texSize;
    float u = ((float)gid.x + 0.5f) * invSize;
    float v = ((float)gid.y + 0.5f) * invSize;

    BraidSurface surf = EvalBraidSurface(u, v, twistTurns);

    // Procedural fine hair filaments along the strand, periodic in t so the texture tiles seamlessly
    float hairCount = surf.strand >= 0 ? BRAID_HAIRS_PER_STRAND_TOP : BRAID_HAIRS_CORE;
    float drift = 0.0f;
    if (surf.strand >= 0)
    {
        drift = 0.0018f * sin(2.0f * surf.t + (float)surf.strand + TWO_PI_F * 3.0f * surf.around)
              + 0.0012f * sin(5.0f * surf.t - 2.0f * (float)surf.strand + TWO_PI_F * 5.0f * surf.around);
    }
    float hcCoord = frac(surf.around + drift) * hairCount;
    uint hairIdx = (uint)floor(hcCoord);
    float hf = frac(hcCoord);
    uint strandKey = surf.strand >= 0 ? (uint)surf.strand : 3u;
    float hStrength = 0.45f + 0.55f * Hash01(strandKey, hairIdx, 1u);
    float hTint = Hash01(strandKey, hairIdx, 2u);
    float hProfile = sin(PI_F * hf);
    float hLift = hProfile * hProfile;
    float hSlope = -cos(PI_F * hf) * hStrength;
    float hShade = (hTint - 0.5f) * 0.14f + (hLift - 0.5f) * 0.10f * hStrength;

    float3 baseN = NormalizeOr(surf.normal + surf.across * (filamentSlope * hSlope), surf.normal);
    float relief = clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE);
    float3 finalN = NormalizeOr(float3(baseN.x * relief, baseN.y * relief, max(baseN.z, 0.05f)), float3(0.0f, 0.0f, 1.0f));

    float strandShade = surf.strand >= 0 ? (0.98f + 0.03f * (float)surf.strand) : 0.90f;
    float shade = clamp(strandShade + hShade, 0.5f, 1.25f);

    // Crevice ambient occlusion from two rings of analytic height taps (16 taps total)
    float occ = 0.0f;
    float wSum = 0.0f;
    [unroll]
    for (int k = 0; k < 8; k++)
    {
        float2 off1 = BRAID_AO_RING[k] * (3.5f * invSize);
        float dh1 = EvalBraidHeight(u + off1.x, v + off1.y, twistTurns) - surf.height;
        float w1 = 1.0f / (1.0f + 3.5f);
        wSum += w1;
        if (dh1 > 0.0f) occ += w1 * min(dh1 / 0.25f, 1.0f);

        float2 off2 = BRAID_AO_RING[k] * (8.0f * invSize);
        float dh2 = EvalBraidHeight(u + off2.x, v + off2.y, twistTurns) - surf.height;
        float w2 = 1.0f / (1.0f + 8.0f);
        wSum += w2;
        if (dh2 > 0.0f) occ += w2 * min(dh2 / 0.25f, 1.0f);
    }
    float baseAo = clamp(1.0f - 2.2f * occ / max(wSum, 1.0e-5f), aoFloor, 1.0f);
    float ao = 1.0f - (1.0f - baseAo) * saturate(relief);

    // Matt hair roughness: gloss = 0.5 * (1 - roughness) stays in ~0.10..0.18 so environment reflections remain soft and hair colour dominates
    float roughness = lerp(roughnessMax, roughnessMin, ao);

    // Relief slope along the strand for the blue channel of the tangent map
    float hL = EvalBraidHeight(u - invSize, v, twistTurns);
    float hR = EvalBraidHeight(u + invSize, v, twistTurns);
    float hD = EvalBraidHeight(u, v - invSize, twistTurns);
    float hU = EvalBraidHeight(u, v + invSize, twistTurns);
    float rL = saturate((hL - BRAID_H_MIN) / BRAID_H_RANGE);
    float rR = saturate((hR - BRAID_H_MIN) / BRAID_H_RANGE);
    float rD = saturate((hD - BRAID_H_MIN) / BRAID_H_RANGE);
    float rU = saturate((hU - BRAID_H_MIN) / BRAID_H_RANGE);
    float du = BRAID_TILE_WIDTH * invSize;
    float dv = BRAID_REPEAT_LENGTH * invSize;
    float slopeU = (rR - rL) * 0.5f * BRAID_RELIEF_OF_TUBE * relief / du;
    float slopeV = (rU - rD) * 0.5f * BRAID_RELIEF_OF_TUBE * relief / dv;
    float slope = slopeU * surf.dir.x + slopeV * surf.dir.y;
    float along = sqrt(1.0f + slope * slope);
    float3 tangentVec = float3(surf.dir.x / along, surf.dir.y / along, slope / along);

    // Write all four live maps:
    //   outScales:  R = 128/255 opaque mid-gradient scale, G = 0 variation
    //   outNormal:  RGB = tangent-space normal, A = strand shade / 1.25
    //   outSRMF:    R = 1.0 specular, G = roughness, B = 0 metallic, A = crevice AO
    //   outTangent: RG = strand direction in UV, B = relief slope component, A = 1
    outScales[gid.xy]  = float2(128.0f / 255.0f, 0.0f);
    outNormal[gid.xy]  = float4(finalN * 0.5f + 0.5f, shade / 1.25f);
    outSRMF[gid.xy]    = float4(1.0f, roughness, 0.0f, ao);
    outTangent[gid.xy] = float4(tangentVec * 0.5f + 0.5f, 1.0f);
}
