#include "..\mplat.api.hlsl"

// The G-buffer shader of fluid surfaces, see FLUID_PIXEL_SHADER and FluidSettings in rococo.renderer.types.h. The surface is opaque: what is beneath it is the bed of the fluid, the material
// of the vertices, seen through the surface along the refracted view ray and dimmed by the fluid towards the fluid's colour. The final pass reflects the environment in it, the dynamic
// reflection cube when it is on, otherwise the sky box, by the Fresnel term written here.
//
// The vertices carry the fluid of each surface: colour.rgb the colour of the fluid seen at depth, colour.a its turbidity, 0 clear to 1, uv_and_gloss.z the depth of the fluid in metres
// beneath the surface, and the uvs and textureIndices.x the bed's material.
//
// Cost: four lattices of value noise, two octaves for each of the two ripple layers, at 4 hashes each, one material fetch, a pow, an exp and a refract: roughly 150 ALU instructions and
// 1 texture fetch a pixel, where g.object.ps fetches the material and its normal map. There are no gradient operations and no branches, so no divergent flow.

// A hash of a 2d lattice point to [0, 1), with no sine, so it is the same on all GPUs. Dave Hoskins's hash12
float Hash12(float2 p)
{
	float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031f);
	p3 += dot(p3, p3.yzx + 33.33f);
	return frac((p3.x + p3.y) * p3.z);
}

// The gradient of smoothstep interpolated value noise at p, by its analytic derivative
float2 NoiseGradient(float2 p)
{
	float2 cell = floor(p);
	float2 f = p - cell;
	float2 u = f * f * (3.0f - 2.0f * f);
	float2 du = 6.0f * f * (1.0f - f);

	float a = Hash12(cell);
	float b = Hash12(cell + float2(1.0f, 0.0f));
	float c = Hash12(cell + float2(0.0f, 1.0f));
	float d = Hash12(cell + float2(1.0f, 1.0f));

	float k1 = b - a;
	float k2 = c - a;
	float k4 = a - b - c + d;
	return du * float2(k1 + k4 * u.y, k2 + k4 * u.x);
}

// The slope of one ripple layer at a world position: two octaves of noise, the second rotated by 37 degrees at 2.03 times the frequency, at half the slope, so the lattices do not line up.
// layer.xy is the scroll in cells per second, z the cells per metre and w the slope, see FluidConstants
float2 GetRippleSlope(float2 worldXY, float4 layer, float t)
{
	float2 p = worldXY * layer.z + layer.xy * t;
	float2 g = NoiseGradient(p);

	// q = 2.03 R p + offset, so the gradient by p is 2.03 transpose(R) times the gradient by q
	float2 q = 2.03f * float2(0.8f * p.x - 0.6f * p.y, 0.6f * p.x + 0.8f * p.y) + float2(17.0f, 5.0f);
	float2 gq = NoiseGradient(q);
	float2 g2 = 2.03f * float2(0.8f * gq.x + 0.6f * gq.y, -0.6f * gq.x + 0.8f * gq.y);

	// The gradient is in noise cells. Scaling it by cells per metre would make fine ripples steeper, so slope alone sets the steepness
	return (g + 0.25f * g2) * layer.w;
}

GBufferOutput main(ObjectPixelVertex p)
{
	float t = global.time.x;
	float2 worldXY = p.worldPosition.xy;
	float2 slope = GetRippleSlope(worldXY, global.fluid.coarseRipples, t) + GetRippleSlope(worldXY, global.fluid.fineRipples, t);

	// The height field h(x, y) has the normal (-dh/dx, -dh/dy, 1), tilted here from the surface's own normal
	float3 flatNormal = normalize(p.worldNormal.xyz);
	float3 N = normalize(flatNormal - float3(slope.x, slope.y, 0.0f));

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
