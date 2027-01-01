// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// G-buffer pixel shader for sheer tights (and future bodies/leotards), drawn in place of g.object.ps via
// "!shaders/compiled/g.tights.ps" on the tights mesh section (with the doll's Body colour and normal maps bound to tx_dollColour / tx_dollNormal).
//
// Vertex attributes carried by ObjectPixelVertex:
//   p.colour.xyz        - tights fabric colour (or per-triangle painter override)
//   p.colour.w          - sheerness in [0, 1]: 0 = fully opaque (waistband, control-top brief, opaque tights), 1 = sheerest facing the camera
//   p.uv_and_gloss.xy   - the doll body's UVs (for sampling the real skin texture)
//   p.uv_and_gloss.z    - fabric gloss
//   p.textureIndices.x  - > -0.5 when tx_dollColour is bound; <= -0.5 falls back to a neutral skin tone
//   p.textureIndices.y  - > -0.5 when tx_dollNormal is bound; <= -0.5 uses the geometric normal
//
// View dependence (Fresnel-like optical thickness):
//   Facing the camera (NdotV -> 1), opacity is (1 - sheerness), letting the skin colour show through.
//   Looking tangentially / orthogonal to the normal (NdotV -> 0), the viewing ray traverses denser knit fibres,
//   so opacity rises smoothly to 1 and the tights colour dominates, creating the sheer-stocking illusion.

#include "..\mplat.api.hlsl"

static const float3 TIGHTS_FALLBACK_SKIN = float3(0.871f, 0.722f, 0.627f);
static const float TIGHTS_GRAZING_EXPONENT = 2.2f;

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

    // Always sample outside flow control so screen-space mip derivatives stay valid across quad lanes
    float3 sampledSkin = tx_dollColour.Sample(matSampler, uv).xyz;
    float3 skin = p.textureIndices.x > -0.5f ? sampledSkin : TIGHTS_FALLBACK_SKIN;

    float3 bumped = GetTightsBumpedNormal(p, N, uv);
    float3 skinNormal = p.textureIndices.y > -0.5f ? bumped : N;

    float sheer = saturate(p.colour.w);
    float baseOpacity = 1.0f - sheer;
    float grazing = pow(saturate(1.0f - NdotV), TIGHTS_GRAZING_EXPONENT);
    float opacity = lerp(baseOpacity, 1.0f, grazing);

    float3 tightsColour = p.colour.xyz;
    float3 albedo = lerp(skin, tightsColour, opacity);

    // Smooth nylon/microfiber softens fine skin normal detail slightly as opacity rises
    float3 finalNormal = normalize(lerp(skinNormal, N, opacity * 0.45f));
    float gloss = saturate(p.uv_and_gloss.z);

    GBufferOutput output;
    output.colour = float4(albedo, gloss);
    output.normal = float4(finalNormal, 0.0f);
    output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
    // Opaque and nearly opaque tights are marked with 0.75 in the w of the position target, so the final pass can add a mild grazing sheen.
    // Sheer tights, sheerness above 0.35, keep the ordinary emissive encoding and their present look.
    float positionW = 1.0f + max(instance.emissive, 0.0f);
    if (sheer <= 0.35f && instance.emissive <= 0.0f)
    {
        positionW = 0.75f;
    }
    output.position = float4(p.worldPosition.xyz, positionW);
    return output;
}
