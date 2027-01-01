// Garment buttons for Animatrix, drawn as sprite quads like chainmail.
// The mesh section binds the GPU generated button image: colour in tx_dollColour (t14) and the normal map in tx_dollNormal (t15).
// The colour image is greyscale. The vertex colour rgb tints it, so the button colour comes from the settings and is not hardcoded here.
// Alpha is a stencil: transparent texels are discarded, with no blending, and the kept pixels write depth.

#include "..\mplat.api.hlsl"

GBufferOutput main(ObjectPixelVertex p)
{
    ClipScreenDoor(p.position);

    float2 uv = p.uv_and_gloss.xy;
    // u from 2 to 3 marks the narrow overlap edge of the halter's centre-back fastening, in a shade of the leotard colour
    bool isSeam = uv.x > 1.5f;
    uv.x = isSeam ? uv.x - 2.0f : uv.x;
    float4 c = tx_dollColour.Sample(matSampler, uv);
    if (isSeam)
    {
        c = float4(1.0f, 1.0f, 1.0f, 1.0f);
    }

    // Stencil of the outline and the four thread holes
    clip(c.a - 0.5f);

    float4 nTex = tx_dollNormal.Sample(matSampler, uv);
    if (isSeam) nTex = float4(0.5f, 0.5f, 1.0f, 0.8f);
    float3 tn = normalize(nTex.xyz * 2.0f - 1.0f + float3(0.0f, 0.0f, 1e-4f));

    float3 N = normalize(p.worldNormal.xyz);
    float3x3 TBN = CotangentFrame(N, p.worldPosition, uv);
    float3 worldNormal = normalize(mul(tn, TBN));
    if (dot(worldNormal, N) < 0.0f)
    {
        worldNormal = -worldNormal;
    }

    GBufferOutput output;
    output.colour = float4(c.xyz * p.colour.xyz, p.uv_and_gloss.z);
    output.normal = float4(worldNormal, nTex.w);
    output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
