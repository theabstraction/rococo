// G-buffer pixel shader for leotard and mesh-bodysuit fabric. It shades as g.tights.ps does, then marks the pixel as knit fabric
// so g.final_pass.ps replaces the round Blinn highlight with a soft sheen. Tights keep g.tights.ps.
// The mark is 0.25 in the w of the position target, below 1, so the emissive the final pass reads stays 0.
// Stretched areas, estimated from the curvature of the surface, lighten and desaturate the fabric slightly.

#include "..\mplat.api.hlsl"

static const float3 TIGHTS_FALLBACK_SKIN = float3(0.871f, 0.722f, 0.627f);
static const float TIGHTS_GRAZING_EXPONENT = 2.2f;
static const float LEOTARD_POSITION_W = 0.25f;
static const float LEOTARD_STRETCH_SCALE = 0.035f;     // metres: converts surface curvature, in inverse metres, to a stretch estimate
static const float LEOTARD_STRETCH_LIGHTEN = 0.10f;    // fraction the fabric colour moves towards white where it is stretched most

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

    // Curvature of the geometric normal, not the skin normal map, so pores do not print as stretch.
    // Only convex curvature stretches the fabric. Concave grooves, such as the spine, the cleavage and the base of the neck, stay unlightened.
    float3 positionDx = ddx(p.worldPosition.xyz);
    float3 positionDy = ddy(p.worldPosition.xyz);
    float3 normalDx = ddx(N);
    float3 normalDy = ddy(N);
    float curvature = (length(normalDx) + length(normalDy)) / max(length(positionDx) + length(positionDy), 1.0e-4f);
    float convexX = dot(normalDx, positionDx) / max(dot(positionDx, positionDx), 1.0e-12f);
    float convexY = dot(normalDy, positionDy) / max(dot(positionDy, positionDy), 1.0e-12f);
    float convexCurvature = max(0.0f, 0.5f * (convexX + convexY));
    curvature = min(curvature, convexCurvature * 2.0f);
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
    output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, instance.emissive > 0.0f ? 1.0f + instance.emissive : LEOTARD_POSITION_W);
    return output;
}
