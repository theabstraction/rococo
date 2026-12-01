// Screen space ambient occlusion from the G-buffer. Writes the ambient visibility of each AO texel to the AO target, 1 unoccluded and 0 fully occluded. g.ssao.blur.ps then
// removes the noise, and g.final_pass.ps upsamples the result and multiplies it into the ambient term.
// For each texel it places ao.sampleCount points in a hemisphere of ao.radius world units about the surface normal, projects each to the screen, and counts the points that lie behind
// the surface stored at that pixel of the linear depth target. Per tap it reads only the 4 byte depth target. The world position and the normal of the centre are read once.
// The AO target may be 1/ao.downscale of the G-buffer. Each AO texel takes its centre from one G-buffer pixel, see AOTexelToGPixel in g.api.hlsl, but taps read the full resolution depth.
// The constants are set by RAL_G_Buffer_3D_Object_Renderer::UpdateAOStateBuffer in RAL.g-buffer.renderer.cpp, the kernel by Maths::AmbientOcclusion::GenerateHemisphereKernel
// and the rotations by Maths::AmbientOcclusion::GenerateRotationTile
#include "..\mplat.api.hlsl"
#include "g.api.hlsl"

float LoadLinearDepth(int2 pixel)
{
    return tx_GBuffer_Depth.Load(int3(pixel, 0)).x;
}

// The kernel rotation (cos, sin) of the AO texel. The rotations repeat in 4x4 tiles, and every 4x4 block holds each of the 16 once, which g.ssao.blur.ps averages away
float2 GetKernelRotation(int2 aoTexel)
{
    uint2 cell = uint2(aoTexel) % AO_ROTATION_TILE_WIDTH;
    uint index = cell.y * AO_ROTATION_TILE_WIDTH + cell.x;
    float4 pair = ao.rotationTile[index >> 1];
    return (index & 1) != 0 ? pair.zw : pair.xy;
}

float main(GPixelSpec spec) : SV_TARGET
{
    int2 aoTexel = int2(spec.position.xy);
    int2 pixel = AOTexelToGPixel(aoTexel);
    int2 gSpan = int2(ao.gBufferSpan);

    float depth = LoadLinearDepth(pixel);

    if (IsGBufferSky(depth) || depth >= ao.maxDistance || !(depth > 0.0f))
    {
        return 1.0f;
    }

    float3 P = tx_GBuffer_Position.Load(int3(pixel, 0)).xyz;

    if (!IsGBufferPixelConsistent(P, depth))
    {
        return 1.0f;
    }

    // The hemisphere follows the face normal of the visible surface rather than the shaded normal. A bumped normal tilts the hemisphere into the flat surface, which then occludes
    // itself, and a shaded normal can face away from the eye. See GetAOSurfaceNormal
    float depthChange;
    float3 N = GetAOSurfaceNormal(pixel, P, depth, tx_GBuffer_Normal.Load(int3(pixel, 0)).xyz, depthChange);

    // A tap is compared with the depth at the centre of the pixel it falls in, which differs from the depth of the surface under the tap by up to the depth change across a pixel.
    // On floors seen at grazing angles that exceeds ao.bias, so the depth change at the centre is added to the bias
    float bias = ao.bias + ao.slopeBiasScale * depthChange;

    // A tangent frame about N, rotated per texel
    float3 helper = abs(N.z) < 0.999f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T0 = normalize(cross(helper, N));
    float3 B0 = cross(N, T0);

    float2 rotation = GetKernelRotation(aoTexel);
    float3 T = rotation.x * T0 + rotation.y * B0;
    float3 B = cross(N, T);

    uint nSamples = min(ao.sampleCount, (uint) AO_MAX_KERNEL_SAMPLES);

    float occlusion = 0.0f;

    [loop]
    for (uint i = 0; i < nSamples; i++)
    {
        float3 k = ao.kernel[i].xyz;
        float3 samplePos = P + (T * k.x + B * k.y + N * k.z) * ao.radius;

        float4 clip = mul(global.worldToScreenMatrix, float4(samplePos, 1.0f));

        // Behind the eye, so it cannot be compared with anything on screen
        if (!(clip.w > 0.0001f))
        {
            continue;
        }

        // NDC to the uv of the fullscreen quad: x from -1 to 1 maps 0 to 1, and y from 1 to -1 maps 0 to 1
        float2 ndc = clip.xy / clip.w;
        float2 uv = float2(0.5f * ndc.x + 0.5f, 0.5f - 0.5f * ndc.y);
        int2 samplePixel = int2(floor(uv * ao.gBufferSpan));

        // Off screen, so nothing is known about it. Count it as unoccluded, which fades AO slightly at the edges of the screen rather than darkening them
        if (any(samplePixel < int2(0, 0)) || any(samplePixel >= gSpan))
        {
            continue;
        }

        float sceneDepth = LoadLinearDepth(samplePixel);

        if (IsGBufferSky(sceneDepth) || !(sceneDepth > 0.0f))
        {
            continue;
        }

        // The sample is occluded if the stored surface is in front of it. clip.w is the linear view depth of the sample, the same measure as the depth target
        float isOccluded = (sceneDepth <= clip.w - bias) ? 1.0f : 0.0f;

        // Fade out occluders much nearer the eye than the centre, such as a pillar in front of a distant wall, so they do not draw dark halos around themselves
        float rangeCheck = smoothstep(0.0f, 1.0f, ao.radius / max(abs(depth - sceneDepth), 0.0001f));

        occlusion += isOccluded * rangeCheck;
    }

    occlusion /= (float) max(nSamples, 1u);

    // Fade AO out over the last fifth of the distance to ao.maxDistance, so there is no visible edge where it stops
    float fade = saturate((ao.maxDistance - depth) / (0.2f * ao.maxDistance));

    return saturate(1.0f - occlusion * ao.intensity * fade);
}