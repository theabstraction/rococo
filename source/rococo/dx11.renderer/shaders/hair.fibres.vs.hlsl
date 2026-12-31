// Expands braid fibres from SV_VertexID into camera-facing ribbons.
// The CPU uploads bundle centreline samples and frames, and one record per fibre. It does not build fibre vertices.
// Six vertices make one segment ribbon. See hair.fibres.ps.hlsl

#include "mplat.api.hlsl"

struct HairFibreSample
{
    float3 centre;
    float radiusN;
    float3 normal;
    float radiusB;
    float3 binormal;
    float pad0;
    float3 tangent;
    float pad1;
};

struct HairFibreDesc
{
    uint bundle;
    float offsetN;
    float offsetB;
    float seed;
    float variation;
    float shade;
    float fly;
    float pad;
};

StructuredBuffer<HairFibreSample> fibreSamples : register(t31);
StructuredBuffer<HairFibreDesc> fibreDescs : register(t32);

cbuffer HairFibreParams : register(b14)
{
    uint sampleCount;
    uint lengthSegments;
    uint fibreCount;
    uint bundleCount;
    float ribbonHalfWidth;
    float noiseMetres;
    float twistTurns;
    float flyMetres;
    float4 rootColour;
    float4 tipColour;
    float4 variationColour;
};

struct FibrePixel
{
    float4 position : SV_POSITION0;
    float3 worldPosition : TEXCOORD0;
    float3 tangent : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float along : TEXCOORD3;
    nointerpolation float variation : TEXCOORD4;
    nointerpolation float shade : TEXCOORD5;
};

static const float TWO_PI_F = 6.28318530718f;

float Hash01(float seed, float salt)
{
    float x = sin(seed * 127.1f + salt * 311.7f) * 43758.5453f;
    return frac(x);
}

void FibrePoint(HairFibreDesc fibre, uint sampleIndex, out float3 world, out float3 tangent, out float3 outward)
{
    uint index = fibre.bundle * sampleCount + sampleIndex;
    HairFibreSample s = fibreSamples[index];
    float t = sampleCount > 1 ? (float)sampleIndex / (float)(sampleCount - 1) : 0.0f;

    float twist = twistTurns * TWO_PI_F * t + fibre.seed * TWO_PI_F;
    float c, sn;
    sincos(twist, sn, c);
    float on = fibre.offsetN * c - fibre.offsetB * sn;
    float ob = fibre.offsetN * sn + fibre.offsetB * c;

    float n1 = sin(t * 9.0f + fibre.seed * 17.0f);
    float n2 = sin(t * 13.0f + fibre.seed * 29.0f);
    float taper = 1.0f - 0.45f * smoothstep(0.78f, 1.0f, t);
    on *= taper;
    ob *= taper;

    float tip = smoothstep(0.72f, 1.0f, t);
    float flyAngle = fibre.fly * TWO_PI_F;
    on += flyMetres * tip * tip * cos(flyAngle) / max(s.radiusN, 1.0e-5f);
    ob += flyMetres * tip * tip * sin(flyAngle) / max(s.radiusB, 1.0e-5f);

    float3 offset = s.normal * (on * s.radiusN + noiseMetres * n1) + s.binormal * (ob * s.radiusB + noiseMetres * n2);
    world = s.centre + offset;
    tangent = s.tangent;
    float3 radial = offset;
    outward = dot(radial, radial) > 1.0e-12f ? normalize(radial) : s.normal;
}

FibrePixel main(uint vertexId : SV_VertexID)
{
    uint vertsPerSegment = 6;
    uint segments = max(lengthSegments, 1u);
    uint vertsPerFibre = segments * vertsPerSegment;
    uint fibreIndex = vertexId / vertsPerFibre;
    uint local = vertexId - fibreIndex * vertsPerFibre;
    uint segment = local / vertsPerSegment;
    uint corner = local - segment * vertsPerSegment;

    HairFibreDesc fibre = fibreDescs[min(fibreIndex, max(fibreCount, 1u) - 1u)];

    uint sampleA = segment;
    uint sampleB = min(segment + 1, sampleCount - 1);

    float3 p0, t0, n0;
    float3 p1, t1, n1;
    FibrePoint(fibre, sampleA, p0, t0, n0);
    FibrePoint(fibre, sampleB, p1, t1, n1);

    bool atEnd = (corner == 2 || corner == 5);
    bool positiveSide = (corner == 1 || corner == 4 || corner == 5);
    // corners: 0 start-, 1 start+, 2 end-, 3 end-, 4 start+, 5 end+
    if (corner == 3) atEnd = true;
    if (corner == 3) positiveSide = false;

    float3 p = atEnd ? p1 : p0;
    float3 tangent = normalize(atEnd ? t1 : t0);
    float3 outward = atEnd ? n1 : n0;

    float3 toEye = global.eye.xyz - p;
    float3 side = cross(tangent, toEye);
    float sideLen = length(side);
    side = sideLen > 1.0e-8f ? side / sideLen : normalize(cross(tangent, float3(0, 0, 1)) + float3(1, 0, 0));
    p += side * (positiveSide ? ribbonHalfWidth : -ribbonHalfWidth);

    FibrePixel o;
    o.position = Project_World_To_Screen(float4(p, 1.0f));
    o.worldPosition = p;
    o.tangent = tangent;
    o.normal = outward;
    o.along = sampleCount > 1 ? (float)(atEnd ? sampleB : sampleA) / (float)(sampleCount - 1) : 0.0f;
    o.variation = fibre.variation;
    o.shade = fibre.shade;
    return o;
}
