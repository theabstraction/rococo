// Screen space ambient occlusion from the G-buffer. Writes the ambient visibility of each pixel to the AO target, 1 unoccluded and 0 fully occluded, which g.final_pass.ps multiplies into the ambient term.
// For each pixel it places ao.sampleCount points in a hemisphere of ao.radius world units about the surface normal, projects each to the screen, and counts the points that lie behind
// the surface stored at that pixel of the linear depth target. Per tap it reads only the 4 byte depth target. The world position and the normal of the centre pixel are read once.
// The constants are set by RAL_G_Buffer_3D_Object_Renderer::UpdateAOStateBuffer in RAL.g-buffer.renderer.cpp, and the kernel by Maths::AmbientOcclusion::GenerateHemisphereKernel
#include "..\mplat.api.hlsl"
#include "g.api.hlsl"

// A different rotation of the kernel for each pixel in a 4x4 block hides the banding of a small kernel, at the cost of a fine noise that a later blur pass can remove.
// Interleaved gradient noise, Jimenez 2014. No noise texture or sampler is needed
float InterleavedGradientNoise(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

float LoadLinearDepth(int2 pixel)
{
    return tx_GBuffer_Depth.Load(int3(pixel, 0)).x;
}

float main(GPixelSpec spec) : SV_TARGET
{
    uint width, height;
    tx_GBuffer_Depth.GetDimensions(width, height);
    int2 gSpan = int2(width, height);

    // The AO target may be smaller than the G-buffer, so the G-buffer pixel comes from the uv rather than from SV_POSITION
    int2 pixel = clamp(int2(spec.uv * float2(gSpan)), int2(0, 0), gSpan - int2(1, 1));

    float depth = LoadLinearDepth(pixel);

    if (IsGBufferSky(depth) || depth >= ao.maxDistance || depth <= 0.0f)
    {
        return 1.0f;
    }

    float3 P = tx_GBuffer_Position.Load(int3(pixel, 0)).xyz;
    float3 bumped = normalize(tx_GBuffer_Normal.Load(int3(pixel, 0)).xyz);

    // The hemisphere follows the face normal rather than the bumped normal, as a bumped normal tilts the hemisphere into the flat surface, which then occludes itself
    float3 N = ReconstructFaceNormal(pixel, P, bumped);

    // A tangent frame about N, rotated per pixel
    float3 helper = abs(N.z) < 0.999f ? float3(0.0f, 0.0f, 1.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T0 = normalize(cross(helper, N));
    float3 B0 = cross(N, T0);

    float s, c;
    sincos(2.0f * PI * InterleavedGradientNoise(spec.position.xy), s, c);
    float3 T = c * T0 + s * B0;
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
        if (clip.w <= 0.0001f)
        {
            continue;
        }

        // NDC to the uv of the fullscreen quad: x from -1 to 1 maps 0 to 1, and y from 1 to -1 maps 0 to 1
        float2 ndc = clip.xy / clip.w;
        float2 uv = float2(0.5f * ndc.x + 0.5f, 0.5f - 0.5f * ndc.y);
        int2 samplePixel = int2(floor(uv * float2(gSpan)));

        // Off screen, so nothing is known about it. Count it as unoccluded, which fades AO slightly at the edges of the screen rather than darkening them
        if (any(samplePixel < int2(0, 0)) || any(samplePixel >= gSpan))
        {
            continue;
        }

        float sceneDepth = LoadLinearDepth(samplePixel);

        if (IsGBufferSky(sceneDepth))
        {
            continue;
        }

        // The sample is occluded if the stored surface is in front of it. clip.w is the linear view depth of the sample, the same measure as the depth target
        float isOccluded = (sceneDepth <= clip.w - ao.bias) ? 1.0f : 0.0f;

        // Fade out occluders much nearer the eye than the pixel, such as a pillar in front of a distant wall, so they do not draw dark halos around themselves
        float rangeCheck = smoothstep(0.0f, 1.0f, ao.radius / max(abs(depth - sceneDepth), 0.0001f));

        occlusion += isOccluded * rangeCheck;
    }

    occlusion /= (float) max(nSamples, 1u);

    // Fade AO out over the last fifth of the distance to ao.maxDistance, so there is no visible edge where it stops
    float fade = saturate((ao.maxDistance - depth) / (0.2f * ao.maxDistance));

    return saturate(1.0f - occlusion * ao.intensity * fade);
}