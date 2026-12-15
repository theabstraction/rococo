// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.types.h>
#include <rococo.maths.h>
#include <rococo.renderer.types.h>
#include <3D/rococo.mesh.deformers.h>
#include <math.h>
#include <utility>

namespace Rococo::Graphics::Deformers
{
	namespace
	{
		bool IsFinite(float x)
		{
			return isfinite(x) != 0;
		}

		void ValidateRange(cstr function, float z0, float z1, float a, float b)
		{
			if (!IsFinite(z0) || !IsFinite(z1) || !IsFinite(a) || !IsFinite(b))
			{
				Throw(0, "%s: an argument was not a finite number", function);
			}

			if (z1 <= z0)
			{
				Throw(0, "%s: z1 (%g) must be greater than z0 (%g)", function, z1, z0);
			}
		}

		// The fraction t of the way from z0 to z1, clamped to [0,1], and dt/dz, which is 0 outside the range
		void Ramp(float z, float z0, float z1, float& t, float& dtdz)
		{
			float span = z1 - z0;
			if (z <= z0)
			{
				t = 0;
				dtdz = 0;
			}
			else if (z >= z1)
			{
				t = 1;
				dtdz = 0;
			}
			else
			{
				t = (z - z0) / span;
				dtdz = 1.0f / span;
			}
		}

		Vec3 NormalizeOr(cr_vec3 v, cr_vec3 fallback)
		{
			Vec3 n;
			return TryNormalize(v, n) ? n : fallback;
		}

		const float MIN_CURVATURE = 1.0e-6f;
	}

	void BendPoint(const BendSpec& spec, float x, float z, float& xOut, float& zOut, float& cosTheta, float& sinTheta)
	{
		xOut = x;
		zOut = z;
		cosTheta = 1.0f;
		sinTheta = 0.0f;

		float k = spec.curvature;
		if (fabsf(k) < MIN_CURVATURE)
		{
			return;
		}

		float s = z - spec.z0;
		if (s <= spec.bendStart)
		{
			return;
		}

		float sArc = s - spec.bendStart;
		float arcLength = spec.bendEnd - spec.bendStart;
		float beyond = 0;
		if (sArc > arcLength)
		{
			beyond = sArc - arcLength;
			sArc = arcLength;
		}

		float theta = k * sArc;
		cosTheta = cosf(theta);
		sinTheta = sinf(theta);

		float cx = (1.0f - cosTheta) / k + beyond * sinTheta;
		float cz = spec.bendStart + sinTheta / k + beyond * cosTheta;

		xOut = cx + x * cosTheta;
		zOut = spec.z0 + cz - x * sinTheta;
	}

	void Bend(ObjectVertex* vertices, size_t nVertices, const BendSpec& spec)
	{
		if (!IsFinite(spec.z0) || !IsFinite(spec.bendStart) || !IsFinite(spec.bendEnd) || !IsFinite(spec.curvature))
		{
			Throw(0, "%s: an argument was not a finite number", __ROCOCO_FUNCTION__);
		}

		if (spec.bendEnd < spec.bendStart)
		{
			Throw(0, "%s: bendEnd (%g) must not be less than bendStart (%g)", __ROCOCO_FUNCTION__, spec.bendEnd, spec.bendStart);
		}

		float k = spec.curvature;
		if (fabsf(k) < MIN_CURVATURE || vertices == nullptr)
		{
			return;
		}

		for (size_t i = 0; i < nVertices; ++i)
		{
			ObjectVertex& v = vertices[i];
			float x = v.position.x;
			float z = v.position.z;

			float xOut, zOut, c, s;
			BendPoint(spec, x, z, xOut, zOut, c, s);

			// In the arc the axis frame turns as the point moves along z, and lengths along the axis at offset x are scaled by (1 - kx).
			// With N = (c, -s) and T = (s, c) in x-z, the Jacobian takes the unit x, y and z directions to N, Y and (1 - kx) T,
			// so its inverse transpose takes the normal (nx, ny, nz) to nx N + ny Y + nz T / (1 - kx). Multiplying through by (1 - kx), when it is positive, keeps the direction.
			// Before the arc nothing changes, and beyond it the frame is fixed, so there the map is a rigid turn and the stretch is 1.
			float sAlong = z - spec.z0;
			bool inArc = sAlong > spec.bendStart && sAlong < spec.bendEnd;
			float stretch = inArc ? 1.0f - k * x : 1.0f;

			float nx = v.normal.x;
			float ny = v.normal.y;
			float nz = v.normal.z;

			if (stretch > 1.0e-4f)
			{
				nx *= stretch;
				ny *= stretch;
			}

			Vec3 n;
			n.x = nx * c + nz * s;
			n.y = ny;
			n.z = nz * c - nx * s;

			v.position.x = xOut;
			v.position.z = zOut;
			v.normal = NormalizeOr(n, v.normal);
		}
	}

	void Taper(ObjectVertex* vertices, size_t nVertices, float z0, float z1, float scaleAtZ0, float scaleAtZ1)
	{
		ValidateRange(__ROCOCO_FUNCTION__, z0, z1, scaleAtZ0, scaleAtZ1);

		if (vertices == nullptr) return;

		for (size_t i = 0; i < nVertices; ++i)
		{
			ObjectVertex& v = vertices[i];
			float x = v.position.x;
			float y = v.position.y;

			float t, dtdz;
			Ramp(v.position.z, z0, z1, t, dtdz);
			float k = scaleAtZ0 + (scaleAtZ1 - scaleAtZ0) * t;
			float dkdz = (scaleAtZ1 - scaleAtZ0) * dtdz;

			// The Jacobian is [[k, 0, k'x], [0, k, k'y], [0, 0, 1]]. Its inverse transpose times k takes (nx, ny, nz) to (nx, ny, k nz - k'(x nx + y ny)).
			// For a negative k that is the reverse of the normal's direction, so it is negated
			Vec3 n;
			n.x = v.normal.x;
			n.y = v.normal.y;
			n.z = k * v.normal.z - dkdz * (x * v.normal.x + y * v.normal.y);
			if (k < 0)
			{
				n = -n;
			}

			v.position.x = k * x;
			v.position.y = k * y;
			v.normal = NormalizeOr(n, v.normal);
		}
	}

	void Twist(ObjectVertex* vertices, size_t nVertices, float z0, float z1, float radiansAtZ0, float radiansAtZ1)
	{
		ValidateRange(__ROCOCO_FUNCTION__, z0, z1, radiansAtZ0, radiansAtZ1);

		if (vertices == nullptr) return;

		for (size_t i = 0; i < nVertices; ++i)
		{
			ObjectVertex& v = vertices[i];
			float x = v.position.x;
			float y = v.position.y;

			float t, dtdz;
			Ramp(v.position.z, z0, z1, t, dtdz);
			float theta = radiansAtZ0 + (radiansAtZ1 - radiansAtZ0) * t;
			float dThetaDz = (radiansAtZ1 - radiansAtZ0) * dtdz;
			float c = cosf(theta);
			float s = sinf(theta);

			// With R the turn through theta, the Jacobian is [[R, theta' R(-y, x)], [0, 1]]. Its inverse transpose takes (nx, ny, nz) to (R(nx, ny), nz + theta'(y nx - x ny))
			float nx = v.normal.x;
			float ny = v.normal.y;
			Vec3 n;
			n.x = c * nx - s * ny;
			n.y = s * nx + c * ny;
			n.z = v.normal.z + dThetaDz * (y * nx - x * ny);

			v.position.x = c * x - s * y;
			v.position.y = s * x + c * y;
			v.normal = NormalizeOr(n, v.normal);
		}
	}

	void TransformTriangles(ObjectVertex* vertices, size_t nVertices, cr_m4x4 m)
	{
		if (nVertices % 3 != 0)
		{
			Throw(0, "%s: the vertex count (%llu) was not a multiple of 3", __ROCOCO_FUNCTION__, (unsigned long long) nVertices);
		}

		// The cofactor matrix of the 3x3 part is det * its inverse transpose, so the normals go by the cofactors, times the sign of det
		float a = m.row0.x, b = m.row0.y, c = m.row0.z;
		float d = m.row1.x, e = m.row1.y, f = m.row1.z;
		float g = m.row2.x, h = m.row2.y, k = m.row2.z;

		float c00 = e * k - f * h, c01 = f * g - d * k, c02 = d * h - e * g;
		float c10 = c * h - b * k, c11 = a * k - c * g, c12 = b * g - a * h;
		float c20 = b * f - c * e, c21 = c * d - a * f, c22 = a * e - b * d;

		float det = a * c00 + b * c01 + c * c02;
		if (!IsFinite(det) || fabsf(det) < 1.0e-12f)
		{
			Throw(0, "%s: the transform's 3x3 part was singular (determinant %g)", __ROCOCO_FUNCTION__, det);
		}

		float sign = det < 0 ? -1.0f : 1.0f;

		if (vertices == nullptr) return;

		for (size_t i = 0; i < nVertices; ++i)
		{
			ObjectVertex& v = vertices[i];
			Vec3 p;
			TransformPosition(m, v.position, p);

			cr_vec3 n0 = v.normal;
			Vec3 n;
			n.x = sign * (c00 * n0.x + c01 * n0.y + c02 * n0.z);
			n.y = sign * (c10 * n0.x + c11 * n0.y + c12 * n0.z);
			n.z = sign * (c20 * n0.x + c21 * n0.y + c22 * n0.z);

			v.position = p;
			v.normal = NormalizeOr(n, v.normal);
		}

		if (det < 0)
		{
			for (size_t i = 0; i < nVertices; i += 3)
			{
				ObjectVertex temp = vertices[i + 1];
				vertices[i + 1] = vertices[i + 2];
				vertices[i + 2] = temp;
			}
		}
	}
}

namespace Rococo::Graphics::Rods
{
	Vec3 FrustumSideNormal(float sinTheta, float cosTheta, float length, float bottomRadius, float topRadius)
	{
		// The side is P(theta, z) = (R(z) cos theta, R(z) sin theta, z) with R(z) = bottomRadius + (topRadius - bottomRadius) z / length.
		// dP/dtheta x dP/dz is parallel to (cos, sin, -dR/dz) = (cos, sin, (bottomRadius - topRadius) / length). Scaled by |length| so a zero length is well defined
		float absLength = fabsf(length);
		float sign = length < 0 ? -1.0f : 1.0f;
		Vec3 n{ cosTheta * absLength, sinTheta * absLength, (bottomRadius - topRadius) * sign };
		float len2 = n.x * n.x + n.y * n.y + n.z * n.z;
		if (len2 < 1.0e-24f)
		{
			return Vec3{ cosTheta, sinTheta, 0 };
		}

		float invLen = 1.0f / sqrtf(len2);
		return Vec3{ n.x * invLen, n.y * invLen, n.z * invLen };
	}

	size_t TubeTriangleCount(const TubeSpec& spec)
	{
		if (spec.nDivs < 3)
		{
			Throw(0, "%s: nDivs must be >= 3", __ROCOCO_FUNCTION__);
		}

		size_t nDivs = (size_t)spec.nDivs;
		size_t count = 2 * nDivs;
		if (spec.bottomCap) count += nDivs;
		if (spec.topCap) count += nDivs;
		return count;
	}

	namespace
	{
		size_t AddDisc(float radius, int32 nDivs, cr_vec3 normal, float uvScale, const MaterialVertexData& mat, cr_vec3 origin, VertexTriangle* out)
		{
			float dTheta = 360.0f / nDivs;
			float theta0 = 0;

			float s0 = 0;
			float c0 = 1;

			for (int32 div = 0; div < nDivs; ++div)
			{
				float theta = theta0 + dTheta;

				float s1 = Sin(Degrees{ theta });
				float c1 = Cos(Degrees{ theta });

				Vec3 A{ 0, 0, 0 };
				Vec3 B{ c1 * radius, s1 * radius, 0 };
				Vec3 C{ c0 * radius, s0 * radius, 0 };

				Vec2 uvB = { B.x * uvScale * 0.25f, B.y * uvScale * 0.25f };
				Vec2 uvC = { C.x * uvScale * 0.25f, C.y * uvScale * 0.25f };

				VertexTriangle vt
				{
					{ A + origin, normal, {0,0}, mat },
					{ B + origin, normal, uvB,  mat },
					{ C + origin, normal, uvC,  mat }
				};

				if (normal.z < 0)
				{
					std::swap(vt.b, vt.c);
				}

				out[div] = vt;

				s0 = s1;
				c0 = c1;

				theta0 = theta;
			}

			return (size_t)nDivs;
		}
	}

	size_t AddTubeTriangles(const TubeSpec& spec, const MaterialVertexData& mat, cr_vec3 bottomOrigin, cr_vec3 topOrigin, VertexTriangle* out, size_t capacity)
	{
		size_t needed = TubeTriangleCount(spec);
		if (out == nullptr || capacity < needed)
		{
			Throw(0, "%s: the output holds %llu triangles but the tube needs %llu", __ROCOCO_FUNCTION__, (unsigned long long) capacity, (unsigned long long) needed);
		}

		size_t written = 0;

		if (spec.bottomCap)
		{
			written += AddDisc(spec.bottomRadius, spec.nDivs, { 0,0,-1 }, spec.uvScale, mat, bottomOrigin, out + written);
		}

		float dTheta = 360.0f / spec.nDivs;
		float theta0 = 0;

		float s0 = 0;
		float c0 = 1;

		float DV = spec.length * spec.uvScale / (2.0f * PI());
		float rad = 0.5f * spec.uvScale * (spec.topRadius + spec.bottomRadius);

		for (int32 div = 0; div < spec.nDivs; ++div)
		{
			float theta = theta0 + dTheta;

			float s1 = Sin(Degrees{ theta });
			float c1 = Cos(Degrees{ theta });

			Vec3 qa{ c0 * spec.topRadius, s0 * spec.topRadius, spec.length };
			Vec3 qb{ c1 * spec.topRadius, s1 * spec.topRadius, spec.length };
			Vec3 qc{ c1 * spec.bottomRadius, s1 * spec.bottomRadius, 0 };
			Vec3 qd{ c0 * spec.bottomRadius, s0 * spec.bottomRadius, 0 };

			Vec3 n0 = FrustumSideNormal(s0, c0, spec.length, spec.bottomRadius, spec.topRadius);
			Vec3 n1 = FrustumSideNormal(s1, c1, spec.length, spec.bottomRadius, spec.topRadius);

			float ua = rad * theta0 / 360.0f;
			float ub = rad * theta / 360.0f;

			ObjectVertex a{ qa + bottomOrigin, n0, { ua, DV }, mat };
			ObjectVertex b{ qb + bottomOrigin, n1, { ub, DV }, mat };
			ObjectVertex c{ qc + bottomOrigin, n1, { ub, 0 }, mat };
			ObjectVertex d{ qd + bottomOrigin, n0, { ua, 0 }, mat };

			// The split of each side quad matches RodTesselator::AddQuad
			out[written++] = VertexTriangle{ a, b, c };
			out[written++] = VertexTriangle{ c, d, a };

			s0 = s1;
			c0 = c1;

			theta0 = theta;
		}

		if (spec.topCap)
		{
			written += AddDisc(spec.topRadius, spec.nDivs, { 0,0,1 }, spec.uvScale, mat, topOrigin, out + written);
		}

		return written;
	}
}
