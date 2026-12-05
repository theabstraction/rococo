#include "..\mplat.api.hlsl"
#include "g.fluid.api.hlsl"

// The G-buffer shader of fluid surfaces, see FLUID_PIXEL_SHADER and FluidSettings in rococo.renderer.types.h. It draws the fluid of the faces of the reflection cube, and of the main view
// when FluidSettings::isForwardPassEnabled is false. Otherwise the main view draws the fluid with g.fluid.forward.ps. The surface is opaque: what is beneath it is the bed of the fluid, the material
// of the vertices, seen through the surface along the refracted view ray and dimmed by the fluid towards the fluid's colour. The final pass reflects the environment in it, the dynamic
// reflection cube when it is on, otherwise the sky box, by the Fresnel term written here.
//
// The vertices carry the fluid of each surface: colour.rgb the colour of the fluid seen at depth, colour.a its turbidity, 0 clear to 1, uv_and_gloss.z the depth of the fluid in metres
// beneath the surface, and the uvs and textureIndices.x the bed's material.
//
// Cost: four lattices of value noise, two octaves for each of the two ripple layers, at 4 hashes each, one material fetch, a pow, an exp and a refract: roughly 150 ALU instructions and
// 1 texture fetch a pixel, where g.object.ps fetches the material and its normal map. There are no gradient operations and no branches, so no divergent flow.

GBufferOutput main(ObjectPixelVertex p)
{
	float3 flatNormal = normalize(p.worldNormal.xyz);
	float3 N = GetFluidNormal(p.worldPosition.xy, flatNormal, global.time.x);

	float3 toEye = normalize(GetEyePosition() - p.worldPosition.xyz);
	float cosView = saturate(dot(N, toEye));

	// Twin of Maths::Fluid::GetFresnel
	float F0 = global.fluid.surface.y;
	float F = F0 + (1.0f - F0) * pow(saturate(1.0f - cosView), global.fluid.surface.x);

	// Twin of Maths::Fluid::GetTransmittance: the view ray refracted at the surface crosses depth / cos refracted metres of fluid to the bed
	float airToFluid = global.fluid.path.y;
	float minCos = global.fluid.path.z;
	float depth = max(p.uv_and_gloss.z, 0.0f);
	float turbidity = saturate(p.colour.w);
	float sinRefracted2 = airToFluid * airToFluid * (1.0f - cosView * cosView);
	float cosRefracted = sqrt(saturate(1.0f - sinRefracted2));
	float pathLength = depth / max(cosRefracted, minCos);
	float transmittance = exp(-global.fluid.surface.w * turbidity * pathLength);

	// The bed is seen where the refracted ray meets it, shifted by the ripples. The shift is in uvs, refraction uvs per metre of horizontal travel
	float3 refracted = refract(-toEye, N, airToFluid);
	float2 travel = refracted.xy * (depth / max(-refracted.z, minCos));
	float2 bedUV = p.uv_and_gloss.xy + travel * global.fluid.path.x;
	float3 bed = tx_materials.Sample(matSampler, float3(bedUV, p.textureIndices.x)).xyz;

	float3 albedo = lerp(p.colour.xyz, bed, transmittance);

	GBufferOutput output;
	output.colour = float4(albedo, global.fluid.surface.z);

	// The w of the normal is -(0.5 + 0.5 F), twin of Maths::Fluid::EncodeFresnel, which the final pass tells from metalness, 0 to 1, and decodes to F
	output.normal = float4(N, -0.5f - 0.5f * F);
	output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
	output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
	return output;
}
