// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Narrow-band 3D SDF finalize pass: unpacks atomic (dSq, signBit) buffer into Texture3D<float>.

cbuffer SdfBuildCB : register(b0)
{
	float3 sdfOrigin;
	float sdfStep;
	float sdfInvStep;
	float sdfBand;
	uint sdfNx;
	uint sdfNy;
	uint sdfNz;
	uint triangleCount;
	float sdfUnpopulated;
	float pad0;
};

StructuredBuffer<uint> gSdfPacked : register(t0);
RWTexture3D<float> gSdfOut : register(u0);

[numthreads(8, 4, 4)]
void main(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= sdfNx || id.y >= sdfNy || id.z >= sdfNz) return;

	uint idx = id.z * (sdfNx * sdfNy) + id.y * sdfNx + id.x;
	uint packed = gSdfPacked[idx];
	if (packed == 0xFFFFFFFFu)
	{
		gSdfOut[id] = sdfUnpopulated;
		return;
	}

	float d = sqrt(asfloat(packed & 0xFFFFFFFEu));
	gSdfOut[id] = ((packed & 1u) != 0u) ? -d : d;
}
