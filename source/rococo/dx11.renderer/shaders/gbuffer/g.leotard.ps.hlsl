// G-buffer pixel shader for leotard and mesh-bodysuit fabric. It shades as g.tights.ps does, then marks the pixel as knit fabric
// so g.final_pass.ps replaces the round Blinn highlight with a soft sheen. Tights keep g.tights.ps.
// The mark is 0.25 in the w of the position target, below 1, so the emissive the final pass reads stays 0.
// Stretched areas, estimated from the curvature of the surface, lighten and desaturate the fabric slightly.

#include "..\mplat.api.hlsl"
#include "g.button.shadow.hlsl"

static const float3 TIGHTS_FALLBACK_SKIN = float3(0.871f, 0.722f, 0.627f);
static const float TIGHTS_GRAZING_EXPONENT = 2.2f;
static const float LEOTARD_POSITION_W = 0.25f;
static const float LEOTARD_STRETCH_SCALE = 0.035f;     // metres: converts surface curvature, in inverse metres, to a stretch estimate
static const float LEOTARD_STRETCH_LIGHTEN = 0.10f;    // fraction the fabric colour moves towards white where it is stretched most
static const float LEOTARD_CURVATURE_FRACTION = 0.45f; // largest fraction added to the colour texture slice, which carries the vertex curvature. See EncodeCurvatureInSlice

float3 GetTightsBumpedNormal(ObjectPixelVertex p, float3 N, float2 uv)
{
    float3 tn;
    tn.xy = tx_dollNormal.Sample(normalSampler, uv).xy * 2.0f - 1.0f;
    tn.z = sqrt(saturate(1.0f - dot(tn.xy, tn.xy)));
    float3x3 TBN = CotangentFrame(N, p.worldPosition, uv);
    return normalize(mul(tn, TBN));
}

GBufferOutput main(ObjectPixelVertex p)
{
    ClipScreenDoor(p.position);

    float2 uv = p.uv_and_gloss.xy;
    float3 N = normalize(p.worldNormal.xyz);
    float3 toEye = normalize(GetEyePosition() - p.worldPosition.xyz);
    float NdotV = saturate(abs(dot(N, toEye)));

    float3 sampledSkin = tx_dollColour.Sample(matSampler, uv).xyz;
    float3 skin = p.textureIndices.x > -0.5f ? sampledSkin : TIGHTS_FALLBACK_SKIN;

    float3 bumped = GetTightsBumpedNormal(p, N, uv);
    float3 skinNormal = p.textureIndices.y > -0.5f ? bumped : N;

    float sheer = saturate(p.colour.w);
    float baseOpacity = 1.0f - sheer;
    float grazing = pow(saturate(1.0f - NdotV), TIGHTS_GRAZING_EXPONENT);
    float opacity = lerp(baseOpacity, 1.0f, grazing);

    float3 tightsColour = p.colour.xyz;

    // Curvature of the surface at the vertices, computed when the mesh is built and carried in the fraction of the colour texture slice,
    // so it interpolates smoothly across the fabric. Screen-space derivatives of the interpolated normal are constant across each triangle,
    // and printed the triangles as patches in locomotion, where this shader draws the leotard.
    // Only convex curvature stretches the fabric. Concave grooves, such as the spine, the cleavage and the base of the neck, stay unlightened.
    float slice = p.textureIndices.x;
    float fraction = slice < -0.5f ? slice + 1.0f : slice - round(slice);
    float compressed = clamp(fraction / LEOTARD_CURVATURE_FRACTION, -1.0f, 1.0f);
    float signedCurvature = compressed / max(1.0f - abs(compressed), 1.0e-3f);
    float curvature = max(signedCurvature, 0.0f);
    float stretch = saturate(curvature * LEOTARD_STRETCH_SCALE);
    stretch = stretch / (1.0f + stretch);
    float luma = dot(tightsColour, float3(0.2126f, 0.7152f, 0.0722f));
    float3 stretched = lerp(tightsColour, luma.xxx, 0.35f * stretch);
    stretched = lerp(stretched, float3(1.0f, 1.0f, 1.0f), LEOTARD_STRETCH_LIGHTEN * stretch);

    float3 albedo = lerp(skin, stretched, opacity);
    float3 finalNormal = normalize(lerp(skinNormal, N, opacity * 0.45f));
    float gloss = saturate(p.uv_and_gloss.z);

    GBufferOutput output;
    output.colour = float4(albedo, gloss);
    output.normal = float4(finalNormal, 0.0f);
    output.depth = float4(p.position.w, StoreButtonShadow(0.0f, ButtonContactShadow(p.worldPosition.xyz, N, 1.0f)), 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, instance.emissive > 0.0f ? 1.0f + instance.emissive : LEOTARD_POSITION_W);
    return output;
}
