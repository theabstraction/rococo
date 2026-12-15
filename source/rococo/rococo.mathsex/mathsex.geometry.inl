// Geometry helpers behind Sys.Geometry.F32 that are not already in rococo.maths.h
// The maths is written as templates over the scalar and vector types, and the Float32 entry points
// that BennyHill binds to (see code-gen/mathsex.sxh) are thin wrappers in Rococo::Maths::F32

#include <math.h>

namespace Rococo::Maths::Detail
{
	template<class S>
	S Lerp(S a, S b, S t)
	{
		return a * (S(1) - t) + b * t;
	}

	template<class V, class S>
	S Dot2(const V& a, const V& b)
	{
		return a.x * b.x + a.y * b.y;
	}

	template<class V, class S>
	S Dot3(const V& a, const V& b)
	{
		return a.x * b.x + a.y * b.y + a.z * b.z;
	}

	template<class V, class S>
	S Cross2(const V& a, const V& b)
	{
		return a.x * b.y - a.y * b.x;
	}

	template<class V>
	void Cross3(const V& a, const V& b, V& c)
	{
		// a and b may alias c
		V result = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
		c = result;
	}

	template<class V, class S>
	S DistanceSq2(const V& a, const V& b)
	{
		S dx = b.x - a.x;
		S dy = b.y - a.y;
		return dx * dx + dy * dy;
	}

	template<class V, class S>
	S DistanceSq3(const V& a, const V& b)
	{
		S dx = b.x - a.x;
		S dy = b.y - a.y;
		S dz = b.z - a.z;
		return dx * dx + dy * dy + dz * dz;
	}

	template<class V>
	void Lerp2(const V& a, const V& b, decltype(V::x) t, V& mixed)
	{
		V result = { Lerp(a.x, b.x, t), Lerp(a.y, b.y, t) };
		mixed = result;
	}

	template<class V>
	void Lerp3(const V& a, const V& b, decltype(V::x) t, V& mixed)
	{
		V result = { Lerp(a.x, b.x, t), Lerp(a.y, b.y, t), Lerp(a.z, b.z, t) };
		mixed = result;
	}

	// Intersects segment a0-a1 with segment b0-b1.
	// The points are a0 + t (a1 - a0) and b0 + u (b1 - b0). The segments intersect iff 0 <= t <= 1 and 0 <= u <= 1 (end points count)
	// If the segments are not parallel then t and u are set even when the segments miss, and are the parameters of the crossing of the infinite lines
	// If the segments are parallel, including collinear and degenerate ones, the result is false and t and u are 0
	// The scripts receive t and u as the x and y of one output vector
	template<class V, class S>
	boolean32 IntersectSegments2(const V& a0, const V& a1, const V& b0, const V& b1, S& t, S& u)
	{
		S rx = a1.x - a0.x;
		S ry = a1.y - a0.y;
		S sx = b1.x - b0.x;
		S sy = b1.y - b0.y;
		S denominator = rx * sy - ry * sx;

		t = 0;
		u = 0;

		if (denominator == S(0))
		{
			return false;
		}

		S qx = b0.x - a0.x;
		S qy = b0.y - a0.y;

		t = (qx * sy - qy * sx) / denominator;
		u = (qx * ry - qy * rx) / denominator;

		return t >= S(0) && t <= S(1) && u >= S(0) && u <= S(1);
	}

	// True if p is inside triangle abc or on its boundary, for either winding. A degenerate triangle contains nothing
	template<class V, class S>
	boolean32 PointInTriangle2(const V& p, const V& a, const V& b, const V& c)
	{
		S area = Cross2<V, S>({ b.x - a.x, b.y - a.y }, { c.x - a.x, c.y - a.y });
		if (area == S(0))
		{
			return false;
		}

		S d1 = Cross2<V, S>({ b.x - a.x, b.y - a.y }, { p.x - a.x, p.y - a.y });
		S d2 = Cross2<V, S>({ c.x - b.x, c.y - b.y }, { p.x - b.x, p.y - b.y });
		S d3 = Cross2<V, S>({ a.x - c.x, a.y - c.y }, { p.x - c.x, p.y - c.y });

		bool hasNegative = d1 < S(0) || d2 < S(0) || d3 < S(0);
		bool hasPositive = d1 > S(0) || d2 > S(0) || d3 > S(0);
		return !(hasNegative && hasPositive);
	}

	// The parameter t in [0,1] of the point on segment a-b that is closest to p. If a == b the result is 0
	template<class V, class S>
	S ClosestParam2(const V& p, const V& a, const V& b)
	{
		S dx = b.x - a.x;
		S dy = b.y - a.y;
		S lengthSq = dx * dx + dy * dy;
		if (lengthSq == S(0))
		{
			return 0;
		}
		S t = ((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSq;
		return t < S(0) ? S(0) : (t > S(1) ? S(1) : t);
	}

	template<class V, class S>
	S ClosestParam3(const V& p, const V& a, const V& b)
	{
		S dx = b.x - a.x;
		S dy = b.y - a.y;
		S dz = b.z - a.z;
		S lengthSq = dx * dx + dy * dy + dz * dz;
		if (lengthSq == S(0))
		{
			return 0;
		}
		S t = ((p.x - a.x) * dx + (p.y - a.y) * dy + (p.z - a.z) * dz) / lengthSq;
		return t < S(0) ? S(0) : (t > S(1) ? S(1) : t);
	}

	template<class V, class S>
	void ClosestPoint2(const V& p, const V& a, const V& b, V& closest)
	{
		S t = ClosestParam2<V, S>(p, a, b);
		Lerp2(a, b, t, closest);
	}

	template<class V, class S>
	void ClosestPoint3(const V& p, const V& a, const V& b, V& closest)
	{
		S t = ClosestParam3<V, S>(p, a, b);
		Lerp3(a, b, t, closest);
	}
}

// Float32 additions. Dot, Length, Normalize, the Vec3 lerp and the Vec3 operators already exist in Rococo::Maths and rococo.maths.h
namespace Rococo::Maths::F32
{

	void LerpVec2(const Vec2& a, const Vec2& b, float t, OUT Vec2& mixed) { Detail::Lerp2(a, b, t, mixed); }

	float DistanceVec2(const Vec2& a, const Vec2& b) { return sqrtf(Detail::DistanceSq2<Vec2, float>(a, b)); }
	float DistanceVec3(const Vec3& a, const Vec3& b) { return sqrtf(Detail::DistanceSq3<Vec3, float>(a, b)); }
	float DistanceSqVec2(const Vec2& a, const Vec2& b) { return Detail::DistanceSq2<Vec2, float>(a, b); }
	float DistanceSqVec3(const Vec3& a, const Vec3& b) { return Detail::DistanceSq3<Vec3, float>(a, b); }

	boolean32 IntersectSegmentsVec2(const Vec2& a0, const Vec2& a1, const Vec2& b0, const Vec2& b1, OUT Vec2& tu)
	{
		return Detail::IntersectSegments2<Vec2, float>(a0, a1, b0, b1, tu.x, tu.y);
	}

	boolean32 PointInTriangleVec2(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c) { return Detail::PointInTriangle2<Vec2, float>(p, a, b, c); }

	float ClosestParamOnSegmentVec2(const Vec2& p, const Vec2& a, const Vec2& b) { return Detail::ClosestParam2<Vec2, float>(p, a, b); }
	float ClosestParamOnSegmentVec3(const Vec3& p, const Vec3& a, const Vec3& b) { return Detail::ClosestParam3<Vec3, float>(p, a, b); }
	void ClosestPointOnSegmentVec2(const Vec2& p, const Vec2& a, const Vec2& b, OUT Vec2& closest) { Detail::ClosestPoint2<Vec2, float>(p, a, b, closest); }
	void ClosestPointOnSegmentVec3(const Vec3& p, const Vec3& a, const Vec3& b, OUT Vec3& closest) { Detail::ClosestPoint3<Vec3, float>(p, a, b, closest); }
}
