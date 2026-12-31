// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Narrow-band 3D SDF triangle splat pass: one thread per collider triangle, atomic min of (dSq, signBit) per voxel.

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

struct SdfColliderTri
{
	float3 a;
	float radius;
	float3 b;
	float pad0;
	float3 c;
	float pad1;
	float3 faceNormal;
	float pad2;
	float3 centre;
	float pad3;
	float3 n0;
	float pad4;
	float3 n1;
	float pad5;
	float3 n2;
	float pad6;
};

StructuredBuffer<SdfColliderTri> gTriangles : register(t0);
RWStructuredBuffer<uint> gSdfPacked : register(u0);

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5) and barycentric weights
float3 ClosestPointOnTriangle(float3 p, float3 a, float3 b, float3 c, out float3 weights)
{
	float3 ab = b - a;
	float3 ac = c - a;
	float3 ap = p - a;
	float d1 = dot(ab, ap);
	float d2 = dot(ac, ap);
	if (d1 <= 0.0f && d2 <= 0.0f)
	{
		weights = float3(1.0f, 0.0f, 0.0f);
		return a;
	}

	float3 bp = p - b;
	float d3 = dot(ab, bp);
	float d4 = dot(ac, bp);
	if (d3 >= 0.0f && d4 <= d3)
	{
		weights = float3(0.0f, 1.0f, 0.0f);
		return b;
	}

	float vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f && (d1 - d3) > 0.0f)
	{
		float v = d1 / (d1 - d3);
		weights = float3(1.0f - v, v, 0.0f);
		return a + ab * v;
	}

	float3 cp = p - c;
	float d5 = dot(ab, cp);
	float d6 = dot(ac, cp);
	if (d6 >= 0.0f && d5 <= d6)
	{
		weights = float3(0.0f, 0.0f, 1.0f);
		return c;
	}

	float vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f && (d2 - d6) > 0.0f)
	{
		float w = d2 / (d2 - d6);
		weights = float3(1.0f - w, 0.0f, w);
		return a + ac * w;
	}

	float va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f && ((d4 - d3) + (d5 - d6)) > 0.0f)
	{
		float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
		weights = float3(0.0f, 1.0f - w, w);
		return b + (c - b) * w;
	}

	float sum = va + vb + vc;
	if (!(abs(sum) > 1.0e-30f))
	{
		weights = float3(1.0f, 0.0f, 0.0f);
		return a;
	}

	float denom = 1.0f / sum;
	float v = vb * denom;
	float w = vc * denom;
	weights = float3(1.0f - v - w, v, w);
	return a + ab * v + ac * w;
}

[numthreads(64, 1, 1)]
void main(uint3 dispatchId : SV_DispatchThreadID)
{
	uint t = dispatchId.x;
	if (t >= triangleCount) return;

	SdfColliderTri tri = gTriangles[t];
	float3 lo = min(tri.a, min(tri.b, tri.c)) - sdfBand;
	float3 hi = max(tri.a, max(tri.b, tri.c)) + sdfBand;

	int x0 = max(0, (int)floor((lo.x - sdfOrigin.x) * sdfInvStep));
	int x1 = min((int)sdfNx - 1, (int)ceil((hi.x - sdfOrigin.x) * sdfInvStep));
	int y0 = max(0, (int)floor((lo.y - sdfOrigin.y) * sdfInvStep));
	int y1 = min((int)sdfNy - 1, (int)ceil((hi.y - sdfOrigin.y) * sdfInvStep));
	int z0 = max(0, (int)floor((lo.z - sdfOrigin.z) * sdfInvStep));
	int z1 = min((int)sdfNz - 1, (int)ceil((hi.z - sdfOrigin.z) * sdfInvStep));

	float bandSq = sdfBand * sdfBand;
	float maxSphere = sdfBand + tri.radius;
	float maxSphereSq = maxSphere * maxSphere;
	float stepNx = tri.faceNormal.x * sdfStep;
	uint strideY = sdfNx;
	uint strideZ = sdfNx * sdfNy;

	for (int iz = z0; iz <= z1; iz++)
	{
		float vz = sdfOrigin.z + (float)iz * sdfStep;
		float dz = vz - tri.centre.z;
		float dzSq = dz * dz;
		if (dzSq > maxSphereSq) continue;
		uint zOff = (uint)iz * strideZ;

		for (int iy = y0; iy <= y1; iy++)
		{
			float vy = sdfOrigin.y + (float)iy * sdfStep;
			float dy = vy - tri.centre.y;
			float dyzSq = dy * dy + dzSq;
			if (dyzSq > maxSphereSq) continue;
			uint yzOff = zOff + (uint)iy * strideY;

			float vx = sdfOrigin.x + (float)x0 * sdfStep;
			float pd = (vx - tri.a.x) * tri.faceNormal.x + (vy - tri.a.y) * tri.faceNormal.y + (vz - tri.a.z) * tri.faceNormal.z;

			for (int ix = x0; ix <= x1; ix++, vx += sdfStep, pd += stepNx)
			{
				float dx = vx - tri.centre.x;
				if (dx * dx + dyzSq > maxSphereSq) continue;
				if (pd * pd >= bandSq) continue;

				float3 vPos = float3(vx, vy, vz);
				float3 w;
				float3 cp = ClosestPointOnTriangle(vPos, tri.a, tri.b, tri.c, w);
				float3 diff = vPos - cp;
				float dSq = dot(diff, diff);
				if (dSq >= bandSq) continue;

				float3 n;
				if (w.x > 1.0e-4f && w.y > 1.0e-4f && w.z > 1.0e-4f)
				{
					n = tri.faceNormal;
				}
				else
				{
					float3 blended = tri.n0 * w.x + tri.n1 * w.y + tri.n2 * w.z;
					float nLenSq = dot(blended, blended);
					n = (nLenSq > 1.0e-24f) ? (blended * rsqrt(nLenSq)) : tri.faceNormal;
				}

				uint signBit = (dot(diff, n) < 0.0f) ? 1u : 0u;
				uint key = (asuint(dSq) & 0xFFFFFFFEu) | signBit;
				InterlockedMin(gSdfPacked[yzOff + (uint)ix], key);
			}
		}
	}
}
