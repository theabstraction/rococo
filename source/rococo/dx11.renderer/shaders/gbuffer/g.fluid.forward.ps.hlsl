#include "..\mplat.api.hlsl"
#include "..\lights.api.hlsl"
#include "g.api.hlsl"
#include "g.volumetric.api.hlsl"
#include "g.fluid.api.hlsl"

// The forward pass of fluid surfaces, see FLUID_FORWARD_PIXEL_SHADER and FluidSettings in rococo.renderer.types.h, and RenderFluidForward in RAL.g-buffer.renderer.cpp.
// The fluid is not in the G-buffer, so the G-buffer depth, tx_GBuffer_Depth, is that of the scene behind the surface, and tx_PostSource is a copy of the HDR target that the final pass lit it into.
// The surface is drawn into the HDR target, depth tested against the scene, with no blending: it composes what is behind it itself.
//
// 1. Refraction: the scene behind is read shifted by the camera space tilt of the rippled normal, clamped, and less in the shallows. A shifted read of something in front of the surface
//    falls back to the unshifted read, so objects above the water do not bleed into it. Twins Maths::Fluid::GetRefractionOffset and IsRefractionSampleBehind.
// 2. Absorption: Beer-Lambert over the length of the view ray through the fluid, from the scene depth behind and the surface's depth, Maths::Fluid::GetViewPathLength and GetAbsorption.
//    What is absorbed is replaced by the fluid's colour, lit by the ambient light and the scene lights.
// 3. Reflection: the environment, the reflection cube when there is one, at the mip FluidSettings::reflectionRoughness, by Schlick's Fresnel term, Maths::Fluid::GetFresnel.
// 4. Highlights: energy normalised Blinn-Phong of each scene light at FluidSettings::specularPower, times the Fresnel term of the half vector.
// The volumetric fog in front of the surface dims what the surface gives and adds what the fog scatters. The scene behind already has its fog.
//
// The vertices carry the fluid as for g.fluid.ps: colour.rgb the colour of the fluid at depth, colour.a its turbidity. The bed's material and depth are not read: the bed is the scene.
//
// Cost: the ripples of g.fluid.ps, three loads, one cube sample and a loop over the scene lights. There are no gradient operations; the only branches are uniform.

// HLSL twin of Maths::Fluid::GetDepthBehindFluid
float GetDepthBehindFluid(float gBufferDepth)
{
	float isSky = (IsGBufferSky(gBufferDepth) || !(gBufferDepth > 0.0f)) ? 1.0f : 0.0f;
	return lerp(min(gBufferDepth, FLUID_SKY_DEPTH), FLUID_SKY_DEPTH, isSky);
}

// HLSL twin of Maths::Fluid::GetRefractionOffset. The screen's v runs down where the camera's y runs up
float2 GetFluidRefractionOffset(float2 viewTilt, float offsetScale, float maxOffset, float thickness)
{
	float m = max(maxOffset, 0.0f);
	float2 offset = float2(viewTilt.x, -viewTilt.y) * (offsetScale * saturate(thickness));
	return clamp(offset, -m.xx, m.xx);
}

// HLSL twin of Maths::Fluid::GetViewPathLength
float GetFluidViewPathLength(float surfaceDepth, float depthBehind, float eyeDistance)
{
	float thickness = max(depthBehind - surfaceDepth, 0.0f);
	float stretch = max(eyeDistance / max(surfaceDepth, 1.0e-4f), 1.0f);
	return thickness * stretch;
}

// HLSL twin of Maths::Fluid::GetAbsorption
float GetFluidAbsorption(float pathLength, float absorption, float turbidity)
{
	return exp(-absorption * saturate(turbidity) * max(pathLength, 0.0f));
}

int2 ClampToSpan(int2 pixel, Texture2D t)
{
	uint width, height;
	t.GetDimensions(width, height);
	return clamp(pixel, int2(0, 0), int2(int(width) - 1, int(height) - 1));
}

float4 main(ObjectPixelVertex p) : SV_TARGET
{
	int2 pixel = int2(p.position.xy);
	float surfaceDepth = p.position.w;

	float3 flatNormal = normalize(p.worldNormal.xyz);
	float3 N = GetFluidNormal(p.worldPosition.xy, flatNormal, global.time.x);

	float3 fromEye = p.worldPosition.xyz - GetEyePosition();
	float eyeDistance = max(length(fromEye), 1.0e-4f);
	float3 incident = fromEye / eyeDistance;
	float3 toEye = -incident;

	// Twin of Maths::Fluid::GetFresnel
	float F0 = global.fluid.surface.y;
	float cosView = saturate(dot(N, toEye));
	float F = F0 + (1.0f - F0) * pow(saturate(1.0f - cosView), global.fluid.surface.x);

	// 1. Refraction. The tilt of the ripples, in camera space, shifts the read of the scene behind
	float depthHere = GetDepthBehindFluid(tx_GBuffer_Depth.Load(int3(ClampToSpan(pixel, tx_GBuffer_Depth), 0)).x);
	float3 viewTilt = mul(global.worldToCameraMatrix, float4(N - flatNormal, 0.0f)).xyz;
	float2 offset = GetFluidRefractionOffset(viewTilt.xy, global.fluid.forward.y, global.fluid.forward.z, depthHere - surfaceDepth);

	uint sceneWidth, sceneHeight;
	tx_PostSource.GetDimensions(sceneWidth, sceneHeight);
	int2 shiftedPixel = pixel + int2(round(offset * float2(sceneWidth, sceneHeight)));
	float depthShifted = GetDepthBehindFluid(tx_GBuffer_Depth.Load(int3(ClampToSpan(shiftedPixel, tx_GBuffer_Depth), 0)).x);

	// Twin of Maths::Fluid::IsRefractionSampleBehind. A step and a lerp, not a branch
	float useShift = step(surfaceDepth, depthShifted);
	int2 behindPixel = ClampToSpan(int2(lerp(float2(pixel), float2(shiftedPixel), useShift)), tx_PostSource);
	float depthBehind = lerp(depthHere, depthShifted, useShift);
	float3 behind = tx_PostSource.Load(int3(behindPixel, 0)).xyz;

	// 2. Absorption over the view ray's path through the fluid
	float pathLength = GetFluidViewPathLength(surfaceDepth, depthBehind, eyeDistance);
	float transmittance = GetFluidAbsorption(pathLength, global.fluid.surface.w, p.colour.w);

	// The fluid's own colour, lit as a diffuse surface would be, by the ambient light and the scene lights, and the highlights of the scene lights on the rippled surface
	float clarity = GetClarityAcrossSpan(fromEye);
	float3 bodyLight = light.ambient.xyz * ambientScale;
	float3 highlights = float3(0.0f, 0.0f, 0.0f);
	float specularPower = global.fluid.forward.w;
	float lobeScale = (specularPower + 8.0f) / (8.0f * PI);
	uint nLights = min(sceneLightCount, (uint)MAX_SCENE_LIGHTS);

	[loop]
	for (uint i = 0; i < nLights; i++)
	{
		SceneLight sl = sceneLights[i];
		float3 L = p.worldPosition.xyz - sl.position.xyz;
		float3 Ldir = normalize(L);

		float2 terms;
		if (sl.direction.w < 0.5f)
		{
			terms = GetLegacySceneLightTerms(sl, L, Ldir);
		}
		else
		{
			terms = GetConeSceneLightTerms(sl, L, Ldir);
		}

		float reach = terms.x * terms.y * clarity;
		bodyLight += saturate(-dot(Ldir, flatNormal)) * reach * sl.colour.xyz;

		float3 H = normalize(toEye - Ldir);
		float NdotL = saturate(-dot(N, Ldir));
		float lobe = lobeScale * pow(saturate(dot(N, H)), specularPower);
		float FH = F0 + (1.0f - F0) * pow(saturate(1.0f - dot(H, toEye)), 5.0f);
		highlights += (FH * lobe * NdotL * reach) * sl.colour.xyz;
	}

	highlights *= global.fluid.highlights.x;

	float3 body = p.colour.xyz * bodyLight;

	// 3. The reflection of the environment, at a sharp mip. The cube's axes are the world's with y and z swapped, as SampleEnvironment reads it
	float3 r = reflect(incident, N);
	float3 reflected = tx_cubeMap.SampleLevel(envSampler, float3(r.x, r.z, r.y), global.fluid.forward.x).xyz * reflectionScale;

	// The fog in front of the surface. The scene behind has had its fog from the final pass
	float4 fogAtSurface = float4(0.0f, 0.0f, 0.0f, 1.0f);
	if (fog.isEnabled != 0)
	{
		fogAtSurface = SampleVolumetricFog(pixel, surfaceDepth);
	}

	float fogTransmittance = saturate(fogAtSurface.a);
	float3 fogScatter = max(fogAtSurface.xyz, float3(0.0f, 0.0f, 0.0f));

	float3 fluidColour = body * fogTransmittance + fogScatter;
	float3 transmitted = lerp(fluidColour, behind, transmittance);
	float3 surfaceColour = reflected * fogTransmittance + fogScatter;

	float3 colour = lerp(transmitted, surfaceColour, F) + highlights * fogTransmittance;
	return float4(min(colour, float3(65504.0f, 65504.0f, 65504.0f)), 1.0f);
}
