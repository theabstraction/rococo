// Chainmail and scale mail point sprite suits for Animatrix.
// Set on the mail mesh with IMeshBuilder.SetSpecialAmbientShader("!shaders/compiled/object.vs", "!shaders/compiled/g.chainmail.ps").
// The generic texture array slot (t6) holds the procedurally generated sprite views, bound by the armour rig with SetGenericTextureArray:
//   slices 0..7   chainmail ring colour, alpha 255 on the metal and 0 elsewhere
//   slices 8..15  chainmail ring tangent space normal, rgb = n * 0.5 + 0.5
//   slices 16..23 scale colour
//   slices 24..31 scale tangent space normal
// View k of 8 is the sprite seen with the eye direction tilted (k + 0.5) / 8 of the way from the surface normal to the tangent plane.
// The quads lie in the body tangent plane. The vertex colour rgb tints the metal, and its alpha selects the variant: 255 chainmail, 0 scale mail.
#include "..\mplat.api.hlsl"
#include "..\shadow.api.hlsl"
#include "..\lights.api.hlsl"

Texture2DArray tx_mailSprites : register(t6);

GBufferOutput main(ObjectPixelVertex p)
{
    ClipScreenDoor(p.position);

    float2 uv = p.uv_and_gloss.xy;
    bool isScale = p.colour.w < 0.5f;
    float baseSlice = isScale ? 16.0f : 0.0f;

    float3 N = normalize(p.worldNormal.xyz);
    float3 toEye = normalize(global.eye.xyz - p.worldPosition.xyz);
    // 0 facing the eye, 1 seen edge on
    float grazing = 1.0f - saturate(abs(dot(N, toEye)));
    float f = clamp(grazing * 8.0f - 0.5f, 0.0f, 7.0f);
    float k0 = floor(f);
    float k1 = min(k0 + 1.0f, 7.0f);
    float blend = f - k0;

    float4 c0 = tx_mailSprites.SampleLevel(matSampler, float3(uv, baseSlice + k0), 0);
    float4 c1 = tx_mailSprites.SampleLevel(matSampler, float3(uv, baseSlice + k1), 0);
    float4 c = lerp(c0, c1, blend);

    // Transparency is an on/off test: transparent texels are discarded, with no blending, and the depth of the kept pixels is written
    clip(c.a - 0.5f);

    float3 n0 = tx_mailSprites.SampleLevel(matSampler, float3(uv, baseSlice + 8.0f + k0), 0).xyz * 2.0f - 1.0f;
    float3 n1 = tx_mailSprites.SampleLevel(matSampler, float3(uv, baseSlice + 8.0f + k1), 0).xyz * 2.0f - 1.0f;
    float3 tn = normalize(lerp(n0, n1, blend) + float3(0.0f, 0.0f, 1e-4f));

    // Rotate the sprite normal from the tangent plane of the quad into world space before lighting
    float3x3 TBN = CotangentFrame(N, p.worldPosition, uv);
    float3 worldNormal = normalize(mul(tn, TBN));
    if (dot(worldNormal, N) < 0.0f)
    {
        worldNormal = -worldNormal;
    }

    GBufferOutput output;
    output.colour = float4(c.xyz * p.colour.xyz, p.uv_and_gloss.z);
    output.normal = float4(worldNormal, isScale ? 0.6f : 0.85f);
    output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
