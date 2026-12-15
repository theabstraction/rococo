// The ripples of fluid surfaces, shared by the G-buffer shader, g.fluid.ps, and the forward pass, g.fluid.forward.ps. It is not compiled by itself, as the name does not end in .ps.hlsl
#ifndef G_FLUID_API_HLSL
#define G_FLUID_API_HLSL

#include "..\mplat.types.hlsl"

// The depth of the scene behind a fluid surface where the G-buffer holds the sky. Matches Maths::Fluid::SKY_DEPTH
static const float FLUID_SKY_DEPTH = 1.0e6f;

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

// The rippled normal of a fluid surface at a world position: the coarse and fine ripple layers of FluidConstants, at time t, tilt the surface's flat normal.
// The height field h(x, y) has the normal (-dh/dx, -dh/dy, 1)
float3 GetFluidNormal(float2 worldXY, float3 flatNormal, float t)
{
	float2 slope = GetRippleSlope(worldXY, global.fluid.coarseRipples, t) + GetRippleSlope(worldXY, global.fluid.fineRipples, t);
	return normalize(flatNormal - float3(slope.x, slope.y, 0.0f));
}

#endif
