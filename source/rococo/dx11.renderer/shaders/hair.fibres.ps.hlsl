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
    uint drawStart; // Added to SV_VertexID by the vertex shader. Kept here so both shaders agree on the record layout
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
    float across : TEXCOORD8;                          // -1 to 1 across the ribbon, for the soft edge
    nointerpolation float pixelHalf : TEXCOORD9;       // Geometric half width of the fibre, pixels
    nointerpolation float drawnHalf : TEXCOORD10;      // Half width actually drawn, pixels, including the soft margin
    nointerpolation float strayFade : TEXCOORD11;      // 1 for ordinary fibres, falling toward 0 along a stray
    nointerpolation float passMode : TEXCOORD12;       // 1 opaque dithered path, 2 opaque cores, 3 blended edges
};

static const float FIBRE_CORE_ALPHA = 0.5f; // Coverage at or above this writes depth in the core pass, so less of each edge is left to the blended pass

GBufferOutput main(FibrePixel p)
{
    HairFibreDrawParams fp = fibreParams[0];
    float alpha = 1.0f;
    if (p.passMode < 1.5f)
    {
        // Opaque path, kept for a later bake: widened sub-pixel fibres keep their density by dropping pixels in a stable screen dither
        float dither = frac(52.9829189f * frac(dot(p.position.xy, float2(0.06711056f, 0.00583715f))));
        if (p.coverage < 0.999f && dither > p.coverage) discard;
    }
    else
    {
        // Coverage alpha. Across the ribbon the edge falls off over about one pixel, and a fibre narrower than a pixel
        // is scaled so its centre alpha is about its width in pixels
        float dist = abs(p.across) * p.drawnHalf;
        alpha = saturate(p.pixelHalf - dist + 0.5f);
        if (p.pixelHalf < 0.5f)
        {
            alpha *= (2.0f * p.pixelHalf) / max(p.pixelHalf + 0.5f, 1.0e-4f);
        }
        alpha *= p.strayFade;
        if (alpha < 0.02f) discard;
        bool core = alpha >= FIBRE_CORE_ALPHA;
        if (p.passMode < 2.5f && !core) discard; // Core pass: only fibres with coverage 0.5 and above, which write depth
        if (p.passMode >= 2.5f && core) discard; // Edge pass: only soft edges, thin fibres and strays, blended
    }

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

    // Tilt each fibre's lighting tangent slightly, constant along the fibre, so the highlight band breaks into streaks while still following the bundle
    float3 baseT = normalize(p.tangent);
    float3 shiftNormal = N - baseT * dot(baseT, N);
    shiftNormal = dot(shiftNormal, shiftNormal) > 1.0e-8f ? normalize(shiftNormal) : float3(0.0f, 0.0f, 0.0f);
    float shiftHash = frac(p.variation * 13.713f + 0.17f);
    float glintHash = frac(sin(p.variation * 91.713f + 4.31f) * 43758.5453f);
    const float FIBRE_HIGHLIGHT_SHIFT = 0.055f; // Tangent slope, about 3 degrees either way
    float3 T = normalize(baseT + shiftNormal * ((shiftHash * 2.0f - 1.0f) * FIBRE_HIGHLIGHT_SHIFT));

    GBufferOutput output;
    // Fibre pixels store their highlight glint strength, 0.55 to 1.15, as 0 to 1 in position.w, which is otherwise 1 + emission.
    // colour.w carries the coverage alpha, so the edge pass can blend with it. The final pass restores the fibre gloss of 0.35
    output.colour = float4(colour, alpha);
    output.normal = float4(N, 0.0f);
    output.depth = float4(p.position.w, EncodeFibreHairTangent(T), 0.0f, 0.0f);
    output.position = float4(p.worldPosition, glintHash);
    return output;
}
