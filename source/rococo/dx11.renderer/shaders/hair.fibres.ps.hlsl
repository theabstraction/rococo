// Writes braid fibres into the G-buffer as hair pixels, so the final pass lights them with the existing anisotropic hair sheen.
// Colour comes from the hair generator root, tip and variation colours. No texture is sampled.

#include "mplat.api.hlsl"
#include "hair.api.hlsl"

struct HairFibreDrawParams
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
    float strays;
    float pad0;
    float pad1;
    float pad2;
};

// t33 is TXUNIT_HAIR_FIBRE_PARAMS. One record, read by both fibre shaders
StructuredBuffer<HairFibreDrawParams> fibreParams : register(t33);

struct FibrePixel
{
    float4 position : SV_POSITION0;
    float3 worldPosition : TEXCOORD0;
    float3 tangent : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float along : TEXCOORD3;
    nointerpolation float variation : TEXCOORD4;
    nointerpolation float shade : TEXCOORD5;
    nointerpolation float coverage : TEXCOORD6;
    nointerpolation float detail : TEXCOORD7;
};

GBufferOutput main(FibrePixel p)
{
    HairFibreDrawParams fp = fibreParams[0];
    // Widened sub-pixel fibres keep their density by dropping pixels in a stable screen dither
    float dither = frac(52.9829189f * frac(dot(p.position.xy, float2(0.06711056f, 0.00583715f))));
    if (p.coverage < 0.999f && dither > p.coverage) discard;

    // Gentle root-to-tip gradient, plus a small per-fibre hue and value jitter. variation and shade are hashes in 0..1
    float3 colour = lerp(fp.rootColour.rgb, fp.tipColour.rgb, saturate(p.along));
    float hue = (p.variation - 0.5f) * 0.10f;
    colour.r *= 1.0f + hue;
    colour.b *= 1.0f - hue;
    colour *= lerp(0.94f, 1.06f, saturate(p.shade));
    // Clump creases, per-fibre grain and self-shadowing, applied at their full strength
    colour *= p.detail;

    float3 N = p.normal;
    float3 toEye = global.eye.xyz - p.worldPosition;
    if (dot(N, toEye) < 0.0f) N = -N;
    N = normalize(N);

    // The direction of the fibre itself, the same across the bundle, so the highlight runs straight across it perpendicular to the fibres
    float3 T = normalize(p.tangent);

    GBufferOutput output;
    output.colour = float4(colour, 0.35f);
    output.normal = float4(N, 0.0f);
    output.depth = float4(p.position.w, EncodeFibreHairTangent(T), 0.0f, 0.0f);
    output.position = float4(p.worldPosition, 1.0f);
    return output;
}
