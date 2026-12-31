// Shared Phong tessellation helpers for GPU-tessellated garment meshes (such as the Animatrix shirt).
// Stream 1 carries PhongSampleInput (3 control point indices + barycentric u, v + faceSign).
// Control points live in tx_phongControlPoints (register t30), updated per frame as a dynamic structured buffer.

struct PhongControlPoint
{
    float3 position;
    float pad0;
    float3 smoothNormal;
    float pad1;
    float3 shadingNormal;
    float pad2;
};

struct PhongSampleInput
{
    uint3 controlIndices : blendindices0;
    float3 baryAndFace : texcoord2; // x = u, y = v (w = 1 - u - v), z = faceSign (+1 front, -1 back, 0 degenerate/culled)
};

StructuredBuffer<PhongControlPoint> tx_phongControlPoints : register(t30);

static const float PHONG_TESS_ALPHA = 0.65f;
static const float PHONG_FACE_OFFSET = 0.0008f;
static const float PHONG_NORMALIZE_MIN_LEN_SQ = 3.16227766e-4f * 3.16227766e-4f;

float3 PhongNormalizeOr(float3 v, float3 fallback)
{
    float lengthSq = dot(v, v);
    if (lengthSq > PHONG_NORMALIZE_MIN_LEN_SQ)
    {
        return v * rsqrt(lengthSq);
    }
    return fallback;
}

void EvalPhongSample(PhongSampleInput sampleIn, out float3 outModelPos, out float3 outModelNormal)
{
    PhongControlPoint cp0 = tx_phongControlPoints[sampleIn.controlIndices.x];
    PhongControlPoint cp1 = tx_phongControlPoints[sampleIn.controlIndices.y];
    PhongControlPoint cp2 = tx_phongControlPoints[sampleIn.controlIndices.z];

    float u = sampleIn.baryAndFace.x;
    float v = sampleIn.baryAndFace.y;
    float faceSign = sampleIn.baryAndFace.z;
    float w = 1.0f - u - v;

    float3 p0 = cp0.position;
    float3 p1 = cp1.position;
    float3 p2 = cp2.position;

    float3 sn0 = cp0.smoothNormal;
    float3 sn1 = cp1.smoothNormal;
    float3 sn2 = cp2.smoothNormal;

    float3 n0 = cp0.shadingNormal;
    float3 n1 = cp1.shadingNormal;
    float3 n2 = cp2.shadingNormal;

    // Matches Rococo::Apparel::ShirtWeave::EvalPhongPosition
    float3 pLin = p0 * u + p1 * v + p2 * w;
    float3 pi0 = pLin - sn0 * dot(pLin - p0, sn0);
    float3 pi1 = pLin - sn1 * dot(pLin - p1, sn1);
    float3 pi2 = pLin - sn2 * dot(pLin - p2, sn2);
    float3 pCurved = pi0 * u + pi1 * v + pi2 * w;
    float3 p = pLin * (1.0f - PHONG_TESS_ALPHA) + pCurved * PHONG_TESS_ALPHA;

    float3 faceFallback = PhongNormalizeOr(n0 + n1 + n2, float3(0.0f, 0.0f, 1.0f));
    float3 offNrm = PhongNormalizeOr(sn0 * u + sn1 * v + sn2 * w, faceFallback);
    float3 shdNrm = PhongNormalizeOr(n0 * u + n1 * v + n2 * w, faceFallback);

    outModelPos = p + offNrm * (faceSign * PHONG_FACE_OFFSET);
    outModelNormal = shdNrm * faceSign;
}
