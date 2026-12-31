// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#ifndef ROCOCO_MATHS_H
#define ROCOCO_MATHS_H

#include <rococo.types.h>

#ifdef _WIN32
# include <intrin.h>
#endif

#include <math.h>

#ifdef PI
# undef PI
#endif

namespace DirectX
{
   struct XMFLOAT4;
   struct XMFLOAT4X4;
}

namespace Rococo::Graphics
{
	struct ReflectionCubeSettings;
	struct ReflectionFaceCamera;
	struct FluidSettings;
	struct FluidConstants;
	enum class ERenderScale : int32;
}

namespace Rococo
{
	inline void swap(float& a, float& b)
	{
		float temp = a;
		a = b;
		b = temp;
	}

	void ComputeBoneQuatFromAngles(Quat& quat, const BoneAngles& angles);

	struct Ray
	{
		Vec3 eye;
		Vec3 dir;
	};

	namespace FPS
	{
		// Compute the FPS world-to-camera transform given the camera is located and oriented in map-space (x = East, y = North and z = Up)
		void SetWorldToCameraTransformToFPSRHMapSystem(OUT Matrix4x4& worldToCameraTransform, const FPSAngles& cameraOrientation, cr_vec3 cameraPosition);
	}

	namespace Rays
	{
		// Compute the pixel co-oordinate of an intersect  of the camera with a ray in the world-space frame of reference
		[[nodiscard]] bool TryGet3DRayIntersectWithScreen(const Ray& worldRay, cr_m4x4 worldToCameraTransform, cr_m4x4 projectionTransform, Vec2i screenSpan, OUT Vec2i& screenDeltaFromTopLeft);

		[[nodiscard]] bool TryGetIntersectWithZPlaneAtRay(float planeZ, float minZcomponentOfDir, const Ray& ray, OUT Vec2& target);		
	}

	template<class T>
	ROCOCO_INTERFACE IRingManipulator
	{
		[[nodiscard]] virtual size_t ElementCount() const = 0;
		[[nodiscard]] virtual T operator[](size_t index) const = 0;
		[[nodiscard]] virtual bool IsEmpty() const = 0;
		virtual void Erase(size_t index) = 0;
		[[nodiscard]] virtual T* Array() = 0;
	};

	template<class T>
	ROCOCO_INTERFACE IRing
	{
		[[nodiscard]] virtual size_t ElementCount() const = 0;
		[[nodiscard]] virtual T operator[](size_t index) const = 0;
		[[nodiscard]] virtual bool IsEmpty() const = 0;
		[[nodiscard]] virtual const T* Array() const = 0;
	};

	enum LineClassify
	{
		LineClassify_Left = 1,
		LineClassify_Right = 2,
		LineClassify_OnLine = 3,
	};

	[[nodiscard]] inline Vec2 operator - (Vec2 src)
	{
		return { -src.x, -src.y };
	}

	[[nodiscard]] LineClassify ClassifyPtAgainstPlane(Vec2 a, Vec2 b, Vec2 p);

	[[nodiscard]] bool IsClockwiseSequential(IRing<Vec2>& ring);

	[[nodiscard]] Quat InterpolateRotations(cr_quat a, cr_quat b, float t);

	[[nodiscard]] bool GetLineIntersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d, float& t, float& u);

	// Determine whether two parallel line segments are on the same line and touch
	[[nodiscard]] bool DoParallelLinesIntersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d);

	struct ConeCheck
	{
		float t;
	};

	[[nodiscard]] ConeCheck GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(cr_vec3 eye, cr_vec3 dir, Radians coneAngle, cr_vec3 pos);
	[[nodiscard]] bool IsOutsideCone(cr_vec3 eye, cr_vec3 dir, Radians coneAngle, const Sphere& sphere);

	struct IntersectCounts
	{
		int32 forwardCount;
		int32 backwardCount;
		int32 edgeCases;
		int32 coincidence;
	};

	// Count the number of times a vector crosses a permeter, used to determine whether a surface faces inside or outside a sector
	[[nodiscard]] IntersectCounts CountLineIntersects(Vec2 origin, Vec2 direction, Vec2 p, Vec2 q);

	struct alignas(4) Matrix2x2
	{
		Vec2 row0;
		Vec2 row1;

		[[nodiscard]] static const Matrix2x2 Identity();
		[[nodiscard]] static const Matrix2x2 Null();

		[[nodiscard]] static const Matrix2x2 RotateAnticlockwise(Radians phi);
	};

	[[nodiscard]] inline Vec2 operator * (const Matrix2x2& m, const Vec2& v)
	{
		return Vec2{ (m.row0.x * v.x) + (m.row0.y * v.y), (m.row1.x * v.x) + (m.row1.y * v.y) };
	}

	// Generally in the Rococo libs code/assume that matrices are used to pre-multiply column vectors
	// If this is not the case, then make sure you comment/document that matrices go against the convention
	struct alignas(4) Matrix4x4
	{
		Vec4 row0;
		Vec4 row1;
		Vec4 row2;
		Vec4 row3;

		[[nodiscard]] inline operator DirectX::XMFLOAT4X4* () { return reinterpret_cast<DirectX::XMFLOAT4X4*> (this); }
		[[nodiscard]] inline operator const DirectX::XMFLOAT4X4* () const { return reinterpret_cast<const DirectX::XMFLOAT4X4*> (this); }

		[[nodiscard]] static const Matrix4x4& Identity();
		[[nodiscard]] static const Matrix4x4& Null();
		[[nodiscard]] static Matrix4x4 Translate(cr_vec3 v);
		[[nodiscard]] static Matrix4x4 Scale(float Sx, float Sy, float Sz);

		// Given a right handed co-ordinate system, with X towards the observer, phi gives the rotation in radians anticlockwise about the axis
		// The matrx rotates vectors by pre multiplying the vector: MP -> P'
		[[nodiscard]] static Matrix4x4 RotateRHAnticlockwiseX(Radians phi);

		// Given a right handed co-ordinate system, with Z towards the observer, phi gives the rotation in radians anticlockwise about the axis
		// The matrx rotates vectors by pre multiplying the vector: MP -> P'
		[[nodiscard]] static Matrix4x4 RotateRHAnticlockwiseZ(Radians theta);

		// Given a right handed co-ordinate system, with Y away from the observer, phi gives the rotation in radians anticlockwise about the axis
		// The matrx rotates vectors by pre multiplying the vector: MP -> P'
		[[nodiscard]] static Matrix4x4 RotateRHAnticlockwiseY(Radians theta);

		static void GetRollYawPitchMatrix(Radians roll, Radians yaw, Radians pitch,OUT Matrix4x4& rotationMatrix);

		// Gives the matrix that rotates about the X axis by x, then the Y axis by y, then the Z axis by z, so the result is Rz.Ry.Rx
		// The matrix rotates vectors by pre multiplying the vector: MP -> P'
		// Unlike RotateRHAnticlockwiseY, each angle follows the right hand rule for its positive axis: a positive rotation is anticlockwise when looking from the tip of the axis towards the origin.
		// That means a positive y rotates +Z towards +X.
		[[nodiscard]] static Matrix4x4 RotateRHAnticlockwiseXThenYThenZ(Radians x, Radians y, Radians z);

		[[nodiscard]] Vec3 GetPosition() const
		{
			return Vec3{ row0.w, row1.w, row2.w };
		}

		void SetPosition(cr_vec3 pos)
		{
			row0.w = pos.x;
			row1.w = pos.y;
			row2.w = pos.z;
		}

		static void FromQuat(const Quat& quat, Matrix4x4& m);
		static void FromQuatAndThenTranspose(const Quat& quat, Matrix4x4& m);
		static void GetRotationQuat(const Matrix4x4& m, Quat& quat);

		// if the matrix represents a transformation to a camera looking down the negative z axies 
		// then this function gives the forward direction
		[[nodiscard]] Vec3 GetWorldToCameraForwardDirection() const;
		[[nodiscard]] Vec3 GetForwardDirection() const;
		[[nodiscard]] Vec3 GetRightDirection() const;
		[[nodiscard]] Vec3 GetUpDirection() const;

		// Returns a matrix in a RH system for a camera located at the origin, with stuff below z = -near visible
		// Used to pre-multiply column vectors to transform into screen space
		// Note that applying the matrix requires a w divide after the transform.
		[[nodiscard]] static Matrix4x4 GetRHProjectionMatrix(Degrees fov, float32 aspectRatio, float near, float far);
	};

	[[nodiscard]] float Determinant(const Matrix4x4& m);

	[[nodiscard]] inline Vec4 HomogenizeNormal(cr_vec3 normal)
	{
		return Vec4{ normal.x, normal.y, normal.z, 0.0f };
	}

	[[nodiscard]] inline Vec4 HomogenizePosition(cr_vec3 normal)
	{
		return Vec4{ normal.x, normal.y, normal.z, 1.0f };
	}

	[[nodiscard]] Vec2  GetIntersect(Vec2 A, Vec2 D, Vec2 B, Vec2 E);
	[[nodiscard]] Radians GetHeadingOfVector(float DX, float DY);

#ifdef _WIN32
	// Multiply matrix Ra x Rb to make RaRb. This has the property that Ra X Rb x v = (Ra x Rb) x v = Ra x (Rb x v)
	void Multiply(Matrix4x4& product, const Matrix4x4& Ra, const Matrix4x4& Rb);
#endif
	[[nodiscard]] Matrix4x4 operator * (const Matrix4x4& a, const Matrix4x4& b);
	[[nodiscard]] Vec4 operator * (const Vec4& v, const Matrix4x4& R);
	[[nodiscard]] Vec4 operator * (const Matrix4x4& R, const Vec4& v);
	[[nodiscard]] Vec4 operator * (float scale, const Vec4& v); // Scale a 4 vector. N.B w component is invariant

	[[nodiscard]] inline constexpr float PI() { return 3.14159265358979323846f; }

	[[nodiscard]] inline constexpr float DEGREES_TO_RADIANS_QUOTIENT()
	{
		return PI() / 180.0f;
	}

	[[nodiscard]] inline constexpr float RADIANS_TO_DEGREES_QUOTIENT()
	{
		return 180.0f / PI();
	}

	struct Radians
	{
		float radians;
		operator float() const { return radians; }
		operator Degrees () const;
	};

	[[nodiscard]] inline Radians operator - (Radians r)
	{
		return Radians{ -(float)r };
	}

	struct Degrees
	{
		float degrees;
		operator float() const { return degrees; }

		operator Radians () const { return Radians{ DEGREES_TO_RADIANS_QUOTIENT() * degrees }; }
		[[nodiscard]] Radians ToRadians() const { return Radians{ DEGREES_TO_RADIANS_QUOTIENT() * degrees }; }
	};

	/*
		A bone treats its parent frame as Y = forward, X = right and Z = up
		A bones considers its parent to extend vertically upwards from the origin
	*/
	struct BoneAngles
	{
		/*
			Anticlockwise, rotation about parent's x-axis (parent's right),
			0 < Tilt < 90 degrees elevate the forwards direction and pull the up direction backwards
		*/
		Degrees tilt;

		/*
			Anticlockwise, rotation about parent's y-axis (parent's forward),
			0 < Roll < 90 degrees, bone tips to the right
		*/
		Degrees roll;

		/*
			Anticlockwise, rotation about parent's z-axis (parent's vertica axis aligned with its bone),
			0 < Roll < 90 degrees, bone tips to the right
		*/
		Degrees facing;
	};


	struct FPSAngles
	{
		Degrees heading;   // 0 is North, 90 is East, 180 is South, 270 is West
		Degrees elevation; // 0 is horizontal, 90 is up, -90 is down
		Degrees tilt;      // -ve is lean left angle, +ve is lean right angle
	};

	[[nodiscard]] inline Radians::operator Degrees () const { return Degrees{ radians * RADIANS_TO_DEGREES_QUOTIENT() }; }

	[[nodiscard]] inline Degrees operator "" _degrees(long double literalValue)
	{
		return Degrees{ (float)literalValue };
	}

	[[nodiscard]] inline Degrees operator "" _degrees(unsigned long long literalValue)
	{
		return Degrees{ (float)literalValue };
	}

	[[nodiscard]] inline float Sin(Radians theta) { return sinf(theta.radians); }
	[[nodiscard]] inline float Cos(Radians theta) { return cosf(theta.radians); }
	[[nodiscard]] inline float Tan(Radians theta) { return tanf(theta.radians); }

	struct Gravity
	{
		float g; // generally negative, and in metres per second per second
		operator float() const { return g; }
	};

	struct Triangle2d
	{
		Vec2 A;
		Vec2 B;
		Vec2 C;

		[[nodiscard]] size_t CountInternalPoints(const Vec2* points, size_t nPoints);
		[[nodiscard]] bool IsInternal(Vec2 p) const;
		[[nodiscard]] bool IsInternalOrOnEdge(Vec2 p) const;
	};

	struct Triangle
	{
		Vec3 A;
		Vec3 B;
		Vec3 C;

		/* 
		 Compute the cross product: (B-A)(C-A). With the anticlockwise oriented triangle below:

		 C
		:
		:
		:
		:
		:
		 A-----------B

		 B-A is i, and C-A is j, so the result is i x j = k
		*/
		Vec3 EdgeCrossProduct() const;
	};

	[[nodiscard]] bool GetTriangleHeight(const Triangle& t, cr_vec2 P, float& result);

	// In General, quads are tesselated clockwise a -> b -> c -> d -> a
	struct Quad
	{
		Vec3 a;
		Vec3 b;
		Vec3 c;
		Vec3 d;
	};

	ROCOCO_INTERFACE I2dMeshBuilder
	{
	   virtual void Append(const Triangle2d& t) = 0;
	};

	void TesselateByEarClip(I2dMeshBuilder& tb, IRingManipulator<Vec2>& ring);

	[[nodiscard]] inline Vec4 operator-(const Vec4& v) { return Vec4{ -v.x, -v.y, -v.z, v.w }; }
	[[nodiscard]] inline Vec2 operator - (const Vec2& a, const Vec2& b) { return Vec2{ a.x - b.x, a.y - b.y }; }
	[[nodiscard]] inline Vec2 operator + (const Vec2& a, const Vec2& b) { return Vec2{ a.x + b.x, a.y + b.y }; }
	[[nodiscard]] inline float Dot(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
	[[nodiscard]] inline Vec2 operator / (const Vec2& numerator, float denominator) { float q = 1.0f / denominator; return Vec2{ numerator.x * q, numerator.y * q }; }
	[[nodiscard]] inline Vec2 operator * (const Vec2& q, float f) { return Vec2{ q.x * f, q.y * f }; }
	[[nodiscard]] inline Vec2 operator * (float f, const Vec2& q) { return Vec2{ q.x * f, q.y * f }; }
	inline void operator += (Vec2& a, const Vec2& b) { a.x += b.x; a.y += b.y; }
	inline void operator -= (Vec2& a, const Vec2& b) { a.x -= b.x; a.y -= b.y; }
	[[nodiscard]] inline bool operator == (Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
	[[nodiscard]] inline bool operator != (Vec2 a, Vec2 b) { return !(a == b); }

	[[nodiscard]] inline Vec2i operator * (Vec2i a, int scalar) { return { a.x * scalar, a.y * scalar }; }
	[[nodiscard]] inline Vec2i operator * (int scalar, Vec2i a) { return { a * scalar }; }

	/*

	|i  j  k |
	|ax ay az|
	|bx by bz|

	*/

	// N.B if a is i and b is j, then the cross product is k
	// i x j is counter-clockwise and cross product is positive
	[[nodiscard]] inline float Cross(Vec2 a, Vec2 b)
	{
		return a.x * b.y - a.y * b.x;
	}

	[[nodiscard]] inline Vec3 operator + (cr_vec3 a, cr_vec3 b) { return Vec3{ a.x + b.x, a.y + b.y, a.z + b.z }; }
	[[nodiscard]] inline Vec3 operator * (cr_vec3 q, float f) { return Vec3{ q.x * f, q.y * f, q.z * f }; }
	[[nodiscard]] inline Vec3 operator * (float f, cr_vec3 q) { return Vec3{ q.x * f, q.y * f, q.z * f }; }
	[[nodiscard]] inline Vec3 operator / (cr_vec3 q, float oof) { float f = 1.0f / oof; return f * q; }
	[[nodiscard]] inline Vec3 operator - (cr_vec3 a, cr_vec3 b) { return Vec3{ a.x - b.x, a.y - b.y, a.z - b.z }; }
	[[nodiscard]] inline bool operator == (const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
	[[nodiscard]] inline bool operator != (const Vec3& a, const Vec3& b) { return !(a == b); }

	inline void operator += (Vec3& a, const Vec3& b) { a.x += b.x; a.y += b.y; a.z += b.z; }
	inline void operator -= (Vec3& a, const Vec3& b) { a.x -= b.x; a.y -= b.y; a.z -= b.z; }

	[[nodiscard]] inline Vec3 operator - (cr_vec3 a) { return Vec3{ -a.x, -a.y, -a.z }; }

	[[nodiscard]] inline float Dot(cr_vec3 a, cr_vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }

	[[nodiscard]] inline float operator * (cr_vec3 a, cr_vec3 b) { return Dot(a, b); }

	void TransformDirection(cr_m4x4 t, cr_vec3 n, Vec3& tn);
	void TransformPosition(cr_m4x4 t, cr_vec3 p, Vec3& tp);

	// t applied to the direction n (no translation) or to the position p, returned by value. The out parameter forms above call these
	[[nodiscard]] Vec3 TransformDirection(cr_m4x4 t, cr_vec3 n);
	[[nodiscard]] Vec3 TransformPosition(cr_m4x4 t, cr_vec3 p);

	[[nodiscard]] inline Vec3 Cross(cr_vec3 a, cr_vec3 b)
	{
		// |i   j  k|
		// |Ax Ay Az|
		// |Bx By Bz|
		return Vec3
		{
			a.y*b.z - a.z*b.y,
			b.x*a.z - a.x*b.z,
			a.x*b.y - a.y*b.x
		};
	}

	[[nodiscard]] inline Vec2 Dequantize(const Vec2i& v)
	{
		return Vec2{ (float)v.x, (float)v.y };
	}

	[[nodiscard]] inline GuiRectf Dequantize(const GuiRect& v)
	{
		return GuiRectf((float)v.left, (float)v.top, (float)v.right, (float)v.bottom);
	}

	[[nodiscard]] inline GuiRectf operator + (const GuiRectf& quad, Vec2 offset)
	{
		return{ quad.left + offset.x, quad.top + offset.y, quad.right + offset.x, quad.bottom + offset.y };
	}

	inline Vec2 operator *= (Vec2& p, float scale)
	{
		p.x *= scale;
		p.y *= scale;
		return p;
	}

	[[nodiscard]] bool TryGetRealRoots(float& x0, float& x1, float a /* x^2 */, float b /* x */, float c);
	[[nodiscard]] bool TryGetIntersectionLineAndSphere(float& t0, float& t1, cr_vec3 start, cr_vec3 end, const Sphere& sphere);

	[[nodiscard]] inline Vec2 Centre(const GuiRectf& q) { return Vec2{ (q.left + q.right) * 0.5f, (q.top + q.bottom) * 0.5f }; }
	[[nodiscard]] inline float Width(const GuiRectf& q) { return q.right - q.left; }
	[[nodiscard]] inline float Height(const GuiRectf& q) { return q.bottom - q.top; }
	[[nodiscard]] inline Vec2 Span(const GuiRectf& q) { return Vec2{ Width(q), Height(q) }; }

	[[nodiscard]] inline bool IsRectClipped(const GuiRect& clipRect, const GuiRect& subjectOfQueryRect)
	{
		return subjectOfQueryRect.left < clipRect.left || subjectOfQueryRect.right > clipRect.right || subjectOfQueryRect.top < clipRect.top || subjectOfQueryRect.bottom > clipRect.bottom;
	}

	[[nodiscard]] inline bool AreRectsOverlapped(const GuiRect& a, const GuiRect& b)
	{
		bool disjoint = a.left > b.right || a.right < b.left || a.top > b.bottom || a.bottom < b.top;
		return !disjoint;
	}

	[[nodiscard]] inline Vec2 TopLeft(const GuiRectf& q) { return Vec2{ q.left, q.top }; }
	[[nodiscard]] inline Vec2 BottomRight(const GuiRectf& q) { return Vec2{ q.right, q.bottom }; }
	[[nodiscard]] inline Vec2 TopRight(const GuiRectf& q) { return Vec2{ q.right, q.top }; }
	[[nodiscard]] inline Vec2 BottomLeft(const GuiRectf& q) { return Vec2{ q.left, q.bottom }; }

	[[nodiscard]] inline float LengthSq(cr_vec3 v) { return v * v; }
	[[nodiscard]] inline float Square(float x) { return x * x; }
	[[nodiscard]] inline float Cube(float x) { return x * x * x; }
	[[nodiscard]] inline bool IsInRange(cr_vec3 v, float range) { return LengthSq(v) < Square(range); }
	[[nodiscard]] float Length(cr_vec3 v);
	void swap(float& a, float &b);
	// The unit vector along v. Throws if v is (nearly) zero. Use NormalizeOr when a short vector is expected
	[[nodiscard]] Vec3 Normalize(cr_vec3 v);

	// The shortest vector that NormalizeOr and TryNormalize give a direction to unless told otherwise: sqrt(1e-7), the limit TryNormalize has always had
	constexpr float NORMALIZE_MIN_LENGTH = 3.16227766e-4f;

	// The unit vector along v, or fallback if v is no longer than minLength or is not finite (a NaN or infinite component, or a square length past FLT_MAX). A minLength of 0 refuses only the zero vector.
	// This is the one normalization routine: the others call it or share its test. It returns by value, so the result is built in the caller's variable (guaranteed copy elision, no out parameter),
	// and it takes one square root, one reciprocal and a single test that catches zero, short and non finite vectors together, as a NaN fails every comparison
	[[nodiscard]] Vec3 NormalizeOr(cr_vec3 v, cr_vec3 fallback, float minLength = NORMALIZE_MIN_LENGTH);
	[[nodiscard]] Vec2 NormalizeOr(Vec2 v, Vec2 fallback, float minLength = NORMALIZE_MIN_LENGTH);

	// The unit vector along v in nv, as NormalizeOr. False, leaving nv unchanged, if v is no longer than minLength (NORMALIZE_MIN_LENGTH in the two argument form) or is not finite
	[[nodiscard]] bool TryNormalize(cr_vec3 v, Vec3& nv);
	[[nodiscard]] bool TryNormalize(cr_vec3 v, Vec3& nv, float minLength);

	// Gives the unit quaternion in the direction of q. Returns false, and leaves nq unchanged, if q is too close to zero length
	[[nodiscard]] bool TryNormalize(cr_quat q, Quat& nq);

	// True if no component is NaN or infinite
	[[nodiscard]] inline bool IsFinite(cr_vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

	// General scalar, angle, interpolation and frame routines, written once here for the dolls, the face, animatrix and the renderers
	namespace Maths
	{
		// x clamped to [0, 1]. NaN gives 0
		[[nodiscard]] float Clamp01(float x);

		// x clamped to [lo, hi]. NaN gives lo
		[[nodiscard]] float ClampRange(float x, float lo, float hi);

		// The cubic smoothstep 3t^2 - 2t^3 of t clamped to [0, 1]. NaN gives 0
		[[nodiscard]] float SmoothStep01(float t);

		// 0 at or below edge0, 1 at or above edge1, and the cubic smoothstep between. edge0 must differ from edge1
		[[nodiscard]] float SmoothStep(float edge0, float edge1, float x);

		// The angle brought into [-180, 180) degrees, or [-pi, pi) radians. A non finite angle gives 0
		[[nodiscard]] Degrees WrapToHalfTurn(Degrees angle);
		[[nodiscard]] Radians WrapToHalfTurn(Radians angle);

		// The angle brought into [0, 360) degrees. A non finite angle gives 0
		[[nodiscard]] Degrees WrapToFullTurn(Degrees angle);

		// A uniform Catmull-Rom spline through b and c, with a and d either side, at u from 0 (b) to 1 (c)
		[[nodiscard]] Vec3 CatmullRom(cr_vec3 a, cr_vec3 b, cr_vec3 c, cr_vec3 d, float u);

		// The part of v perpendicular to the unit axis
		[[nodiscard]] Vec3 GetPerpendicularPart(cr_vec3 v, cr_vec3 unitAxis);

		// Two unit vectors perpendicular to the unit vector n and to each other (Duff et al. 2017). HLSL twin: OrthonormalBasis in shaders/particles.api.hlsl
		void GetOrthonormalBasis(cr_vec3 n, Vec3& tangent, Vec3& bitangent);

		// A unit vector perpendicular to the unit vector: the tangent of GetOrthonormalBasis
		[[nodiscard]] Vec3 GetAnyPerpendicular(cr_vec3 unit);

		// Column i of the rotation part of the matrix: its x (0), y (1) or z (2) axis. Any other i gives the z axis
		[[nodiscard]] Vec3 GetColumn(cr_m4x4 m, int32 i);

		// The frame with the axes x, y and z as its columns and its origin at origin. The axes are taken as they are, not normalized
		[[nodiscard]] Matrix4x4 FrameFromAxes(cr_vec3 x, cr_vec3 y, cr_vec3 z, cr_vec3 origin);

		// The matrix without its translation
		[[nodiscard]] Matrix4x4 GetRotationPart(cr_m4x4 m);

		// The frame whose z axis runs from a towards b, with its origin at a, so that what is built along +z from its origin runs from a to b, and the distance from a to b.
		// Its x and y axes are those of GetOrthonormalBasis. False if a and b are no further apart than minLength
		[[nodiscard]] bool TryGetFrameAlong(cr_vec3 a, cr_vec3 b, float minLength, OUT Matrix4x4& frame, OUT float& length);

		// The rotation about +z that turns modelForward to the heading, anticlockwise from +x, then the translation to position
		[[nodiscard]] Matrix4x4 GetHeadingMatrix(cr_vec3 modelForward, Degrees heading, cr_vec3 position);

		// The barycentric weights of the corners A, B and C (x, y and z) for the point p, taken as in the plane of the triangle. A triangle without area gives a third each
		[[nodiscard]] Vec3 GetBarycentricWeights(const Triangle& t, cr_vec3 p);
	}

	// Converts a value in the range 0 to 1 to a normalized unsigned 16-bit integer in the range 0 to 65535. Values outside the range are clamped
	[[nodiscard]] uint16 FloatToUnorm16(float value);

	[[nodiscard]] inline float LengthSq(Vec2 v) { return Square(v.x) + Square(v.y); }
	[[nodiscard]] inline float Length(Vec2 v) { return sqrtf(LengthSq(v)); }

	[[nodiscard]] Radians ComputeWeaponElevation(cr_vec3 origin, cr_vec3 target, float projectileSpeed, Degrees maxElevation, Gravity g, Metres largestError);

	// Create matrices for isometric rendering. The origin is relocated to the world centre, the world rotated by elevation and heading, and then scaled up
	// The camera is vertically above the scene, with y up, x right and looking directly downwards
	// heading is the angle that the world is rotated anticlockwise
	void GetIsometricTransforms(Matrix4x4& worldMatrix, Matrix4x4& inverseWorldMatrixProj, Matrix4x4& worldMatrixAndProj, float scale, float aspectRatio, cr_vec3 centre, Degrees phi, Degrees viewTheta, Metres cameraHeight);

	[[nodiscard]] Matrix4x4 InvertMatrix(const Matrix4x4& matrix);
	[[nodiscard]] Matrix4x4 TransposeMatrix(const Matrix4x4& matrix);

	[[nodiscard]] inline Degrees operator - (Degrees theta) { return Degrees{ -theta.degrees }; }

	[[nodiscard]] bool IsPointInRect(Vec2 p, const GuiRectf& rect);

	struct QuadStats
	{
		size_t quadsAllocated;
		size_t quadsFree;
		size_t nodesAllocated;
		size_t nodesFree;
		size_t quadAllocSize;
		size_t nodeAllocSize;
	};

	void TransformPositions(const Vec3* vertices, size_t nElements, cr_m4x4 transform, Vec3* transformedVertices);
	void TransformDirections(const Vec3* vertices, size_t nElements, cr_m4x4 transform, Vec3* transformedVertices);

	[[nodiscard]] inline const Vec2& AsVec2(cr_vec3 & v)
	{
		return (const Vec2&)v;
	}

	[[nodiscard]] inline const Vec3& AsVec3(cr_vec4& v)
	{
		return (const Vec3&)v;
	}

	ROCOCO_INTERFACE IObjectEnumerator
	{
		virtual void OnId(uint64 id) = 0;
	};

	ROCOCO_INTERFACE IQuadTree
	{
		virtual void AddEntity(const Sphere& boundingSphere, uint64 id) = 0;
		virtual void Clear() = 0;
		virtual void DeleteEntity(const Sphere& boundingSphere, uint64 id) = 0;
		virtual void EnumerateItems(const Sphere& boundingSphere, IObjectEnumerator& cb) = 0;
		virtual void GetStats(QuadStats& stats) = 0;

	};

	ROCOCO_INTERFACE IQuadTreeSupervisor : public IQuadTree
	{
		virtual void Free() = 0;
	};

	[[nodiscard]] IQuadTreeSupervisor* CreateLooseQuadTree(float width, float minBoundingRadius);

	[[nodiscard]] Matrix4x4 RotateDirectionToNegZ(cr_vec3 direction);

	struct Edge
	{
		Vec3 a;
		Vec3 b;
	};

	inline Vec2 Normalize(Vec2 v)
	{
		return v / Length(v);
	}

	struct Plane
	{
		Vec4 normal;
		Vec4 pointInPlane;
	};

	struct ParallelPlanes
	{
		Plane P0;
		Plane P1;
	};

	struct Quadrilateral
	{
		enum
		{
			VERTEX_INDEX_SW,
			VERTEX_INDEX_SE,
			VERTEX_INDEX_NW,
			VERTEX_INDEX_NE
		};

		union
		{
			Vec3 vertices[4];

			struct
			{
				Vec3 sw;
				Vec3 se;
				Vec3 nw;
				Vec3 ne;
			} v;
		};
	};

	struct BoundingCube
	{
		union BoundingPlanes
		{
			// The bounding planes of the bounding cube all have normals that point outward.
			// The points in the plane are the centres of the cube surfaces to which the plane refers
			Plane planes[6];

			struct NamedPlanes
			{
				ParallelPlanes westEast;
				ParallelPlanes southNorth;
				ParallelPlanes bottomTop;
			} namedPlanes;

			ParallelPlanes parallelPlanes[3];
		} P;

		Quadrilateral topVertices;
		Quadrilateral bottomVertices;
	};

	void ForEachEdge(const Quadrilateral& q, IEnumerator<Edge>& processEdges);
	void ForEachEdge(const BoundingCube& cube, IEnumerator<Edge>& processEdges);

	enum ContactType
	{
		ContactType_None,
		ContactType_Penetration,
		ContactType_Face,
		ContactType_Edge,
		ContactType_Vertex
	};

	struct Collision
	{
		Vec3 touchPoint;
		float t;
		ContactType contactType;
		bool isDegenerate;
	};

	[[nodiscard]] Collision NoCollision();

	[[nodiscard]] Collision CollideBoundingBoxAndSphere(const BoundingCube& cube, const Sphere& sphere, cr_vec3 target);
	[[nodiscard]] Collision CollideEdgeAndSphere(const Edge& edge, const Sphere& sphere, cr_vec3 target);
	[[nodiscard]] Collision CollideVertexAndSphere(cr_vec3 v, const Sphere& sphere, cr_vec3 target);

	[[nodiscard]] bool IsPointInTriangle(cr_vec3 P, const Triangle& T);
	[[nodiscard]] Collision CollideLineAndTriangle(const Triangle& T, cr_vec3 start, cr_vec3 direction);

	template<class T> [[nodiscard]] T Lerp(const T& a, const T& b, float t) { return a + (b - a) * t; }
	
	namespace Maths::IEEE475
	{
		[[nodiscard]] ROCOCO_API float BinaryToFloat(uint32 binaryRepresentation);
		[[nodiscard]] ROCOCO_API double BinaryToDouble(uint64 binaryRepresentation);
		[[nodiscard]] ROCOCO_API uint32 FloatToBinary(float f);
		[[nodiscard]] ROCOCO_API uint64 DoubleToBinary(double d);
	}

	// Helpers for the screen space ambient occlusion pass of the G-buffer renderer, see g.ssao.ps.hlsl and RAL.g-buffer.renderer.cpp
	namespace Maths::AmbientOcclusion
	{
		// The most kernel samples the SSAO pass takes per pixel. It must match AO_MAX_KERNEL_SAMPLES in mplat.types.hlsl
		enum { MAX_KERNEL_SAMPLES = 16 };

		// Fills samples[0] to samples[nSamples - 1] with a hemisphere kernel in tangent space, where +z is the surface normal and lengths are fractions of the AO radius.
		// The directions are cosine weighted about the normal, at least 17 degrees above the tangent plane, and spread with the golden angle.
		// The lengths rise from 0.1 to 1 with the square of the index, so more samples test the near field. w is 0. The kernel is deterministic.
		// Throws if samples is null, or nSamples is 0 or more than MAX_KERNEL_SAMPLES
		void GenerateHemisphereKernel(Vec4* samples, uint32 nSamples);

		// Returns the span of an AO target that is 1/downscale of the screen span, rounding up so every screen pixel is covered. A non-positive screen span gives {0,0}. Throws if downscale < 1
		[[nodiscard]] Vec2i GetTargetSpan(Vec2i screenSpan, int32 downscale);

		// Returns the uv size of one texel of a target of the given span, or {0,0} if the span is not positive
		[[nodiscard]] Vec2 GetTexelSize(Vec2i targetSpan);

		// The per pixel rotation of the SSAO kernel repeats in tiles of ROTATION_TILE_WIDTH x ROTATION_TILE_WIDTH pixels. It must match AO_ROTATION_TILE_WIDTH in mplat.types.hlsl
		enum { ROTATION_TILE_WIDTH = 4, ROTATION_TILE_SIZE = ROTATION_TILE_WIDTH * ROTATION_TILE_WIDTH };

		// Fills rotations[0] to rotations[ROTATION_TILE_SIZE - 1], row by row, with the unit rotations (cos, sin) of a 4x4 pixel tile. Each is at the centre of one of 16 equal sectors of a turn,
		// every sector is used once, edge neighbours differ by at least 3/16 of a turn and diagonal neighbours by at least 2/16, wrapping across tiles.
		// So every 4x4 block of pixels sees each rotation once, and a 4x4 blur averages the rotation noise away. Throws if rotations is null or nRotations is not ROTATION_TILE_SIZE
		void GenerateRotationTile(Vec2* rotations, uint32 nRotations);

		// The bilateral weight of the AO blur and upsample for a sample at world position samplePos, given the centre pixel position, its unit face normal and its linear view depth:
		// exp(-(d / (relativeTolerance * centreDepth))^2), where d is the distance of the sample from the plane of the centre. 1 anywhere on that plane, so floors seen at grazing angles still blur.
		// A depth or tolerance of zero or less is treated as a tiny positive value. g.api.hlsl has the HLSL twin, AOPlaneWeight
		[[nodiscard]] float GetPlaneWeight(const Vec3& centrePos, const Vec3& centreFaceNormal, float centreDepth, const Vec3& samplePos, float relativeTolerance);

		// The bilateral weight of the AO blur and upsample from the unit normals of the centre and a sample: saturate(dot)^power, 0 when they face apart, 1 when power <= 0.
		// g.api.hlsl has the HLSL twin, AONormalWeight
		[[nodiscard]] float GetNormalWeight(const Vec3& centreNormal, const Vec3& sampleNormal, float power);

		// Encodes a unit vector as a point of the square [-1,1]^2 by projecting it onto an octahedron and folding the lower half over the upper half (Cigolle et al. 2014).
		// The compact AO target stores the code in two 16 bit floats. A zero vector encodes as {0,0}. g.api.hlsl has the HLSL twin, EncodeOctahedralNormal
		[[nodiscard]] Vec2 EncodeOctahedral(const Vec3& unitVector);

		// Decodes a point of [-1,1]^2 written by EncodeOctahedral to a unit vector. Any point of the square, even one between codes, gives a unit vector. HLSL twin: DecodeOctahedralNormal
		[[nodiscard]] Vec3 DecodeOctahedral(Vec2 code);

		// The world space point of linear view depth d seen at NDC (x, y) is origin + d * (centre + x * dx + y * dy), for a perspective projection whose clip w is the linear depth
		struct DepthRayBasis
		{
			Vec3 origin;	// The eye
			Vec3 centre;	// The ray through NDC (0,0), scaled to a linear depth of 1
			Vec3 dx;		// Change of the ray per unit of NDC x
			Vec3 dy;		// Change of the ray per unit of NDC y
		};

		// Finds the basis from the rows x, y and w of a world to screen matrix (clip = M * world). Returns false, with the basis zeroed, if clip w does not vary with depth,
		// as for an orthographic projection, or the matrix is otherwise singular. The AO passes use it to rebuild world positions from the linear depth target
		[[nodiscard]] bool TryGetDepthRayBasis(const Matrix4x4& worldToScreen, DepthRayBasis& basis);

		// The SSAO taps of a half resolution AO target read a copy of the linear depth in 16 bit floats, see g.ssao.depth.ps.hlsl. A 16 bit float has 11 significant bits, and a render
		// target write may round to nearest or towards zero, so the stored depth is within 1/1024 of the true depth, relative, for depths from 6.2e-5 to 65504
		constexpr float HALF_FLOAT_RELATIVE_ERROR = 1.0f / 1024.0f;

		// The G-buffer pixel whose depth and normal stand for the AO texel of an AO target 1/downscale of the G-buffer: aoTexel * downscale + downscale / 2, in integers, clamped to
		// the G-buffer. At half resolution it is the lower right pixel of each 2x2 block, for odd spans as well as even. Throws if downscale < 1, gives {0,0} if gSpan is not positive.
		// HLSL twin: AOTexelToGPixel in g.api.hlsl
		[[nodiscard]] Vec2i GetRepresentativePixel(Vec2i aoTexel, Vec2i gSpan, int32 downscale);

		// A tap depth target 1/downscale of the G-buffer holds, at each texel, the depth of its representative pixel (see GetRepresentativePixel). Given a point in G-buffer pixel units,
		// pixel centres at +0.5, returns the texel whose representative centre is nearest: floor(gPosition / downscale - offset), offset = (downscale / 2 + 0.5) / downscale - 0.5,
		// clamped to the target of span GetTargetSpan(gSpan, downscale). At downscale 1 that is the pixel containing the point, at 2 it is within 1 pixel on each axis away from the
		// screen edges. Throws if downscale < 1, gives {0,0} if gSpan is not positive. HLSL twin: GetTapTexel in g.ssao.ps.hlsl
		[[nodiscard]] Vec2i GetNearestTapTexel(Vec2 gPosition, Vec2i gSpan, int32 downscale);

		// How far a tap's sample must lie behind the stored surface to count as occluded: bias + slopeBiasScale * depthChange * tapScale + relativeError * sampleDepth.
		// depthChange is the largest change of depth per G-buffer pixel at the centre and tapScale the G-buffer pixels per tap texel, so the slope term covers the depth difference
		// between a point and the nearest representative pixel on a plane. relativeError covers the rounding of the stored depth, HALF_FLOAT_RELATIVE_ERROR for a 16 bit tap target and
		// 0 for the 32 bit G-buffer depth. HLSL twin: the bias of the taps in g.ssao.ps.hlsl
		[[nodiscard]] float GetTapBias(float bias, float slopeBiasScale, float depthChange, float tapScale, float relativeError, float sampleDepth);
	}

	// Helpers for the HDR post processing of the G-buffer renderer: the bloom chain and the tonemap. See g.bloom.*.ps.hlsl, g.tonemap.ps.hlsl and RAL.g-buffer.renderer.cpp.
	// Each has an HLSL twin in gbuffer/g.post.api.hlsl, which must be kept in step with it
	namespace Maths::PostProcess
	{
		// The most levels the bloom chain may have. RAL.g-buffer.renderer.cpp sizes its bloom targets by it, and PostProcessSettings::bloomMipCount is clamped to it
		enum { MAX_BLOOM_MIPS = 8 };

		// Narkowicz's fit of the ACES filmic tonemap curve: x(2.51x + 0.03) / (x(2.43x + 0.59) + 0.14), saturated. 0 maps to 0, 1 to about 0.80, and large values roll off to 1.
		// Negative and NaN inputs give 0. HLSL twin: ToneMapACESFitted
		[[nodiscard]] float ToneMapACESFitted(float x);

		// The fraction of a colour whose brightest channel is brightness that the bloom bright pass keeps. Below threshold - knee it is 0, above threshold + knee it is (brightness - threshold) / brightness,
		// and between the two it follows the quadratic (brightness - threshold + knee)^2 / (4 knee), which meets both without a step. knee = threshold * softKnee, softKnee in [0, 1].
		// The result is in [0, 1]. Non-positive and NaN brightness give 0. HLSL twin: BloomThresholdFactor
		[[nodiscard]] float GetBloomThresholdFactor(float brightness, float threshold, float softKnee);

		// The Rec. 709 luma of a linear colour: 0.2126 r + 0.7152 g + 0.0722 b. HLSL twin: Luma
		[[nodiscard]] float GetLuma(const Vec3& colour);

		// The Karis weight of a sample, 1 / (1 + luma), with which the first bloom downsample averages, so that a single very bright pixel cannot dominate a block. HLSL twin: KarisWeight
		[[nodiscard]] float GetKarisWeight(const Vec3& colour);

		// The Karis weighted average of samples[0] to samples[nSamples - 1]: the sum of w_i * s_i over the sum of w_i, w_i = GetKarisWeight(s_i). One sample of any brightness among n - 1 black samples
		// averages to less than 1 / (n - 1) per channel. Throws if samples is null or nSamples is 0. HLSL twin: KarisAverage4
		[[nodiscard]] Vec3 GetKarisAverage(const Vec3* samples, uint32 nSamples);

		// Fills spans[0] to spans[n - 1] with the spans of the bloom mip chain and returns n. spans[0] is half the screen span and each level is half the one before, rounding up.
		// A level is added only while the shorter side of the level before it (the screen for spans[0]) is at least 2, and n is at most requestedMips, capacity and MAX_BLOOM_MIPS.
		// A non-positive screen span gives 0. Throws if spans is null and capacity is not 0
		[[nodiscard]] uint32 GetBloomMipSpans(Vec2i screenSpan, uint32 requestedMips, Vec2i* spans, uint32 capacity);
	}

	// Helpers for the scene lights of the G-buffer renderer: the spotlight model, culling the lights to the view and choosing which light casts the shadow. See RAL.g-buffer.renderer.cpp
	// and gbuffer/g.final_pass.ps.hlsl. The shading functions have HLSL twins in lights.api.hlsl, which must be kept in step with them
	namespace Maths::Lighting
	{
		// The cosines of the inner and outer half angles of a spotlight cone
		struct SpotCosines
		{
			float cosInner;
			float cosOuter;
		};

		// The fraction of a light that reaches distance from it: saturate(1 - (distance / range)^4)^2 / (1 + attenuation * distance^2). It is 1 at the light and falls smoothly to 0 at the range,
		// where the light can be culled. Negative distances are treated as 0, negative attenuation as 0, and a non-positive range gives 0. HLSL twin: GetLightDistanceFalloff
		[[nodiscard]] float GetLightDistanceFalloff(float distance, float range, float attenuation);

		// The fraction of a spotlight in a direction whose cosine with the spotlight axis is cosAngle: smoothstep(cosOuter, cosInner, cosAngle), so 1 within the inner angle and 0 beyond the
		// outer. When cosInner <= cosOuter the edge is hard, 1 if cosAngle >= cosOuter else 0. HLSL twin: GetSpotConeFactor
		[[nodiscard]] float GetSpotConeFactor(float cosAngle, float cosInner, float cosOuter);

		// The cosines of the half angles of a cone. The outer angle is clamped to [0.01, 180] degrees and the inner to [0, outer]. An outer angle of 180 degrees is a point light
		[[nodiscard]] SpotCosines GetSpotCosines(Degrees innerAngle, Degrees outerAngle);

		// The smallest sphere about the axis that bounds the sector of the sphere of radius range about position within outerAngle of direction. Below 60 degrees it is centred
		// range / (2 cos outerAngle) along the axis with that radius, which passes through the light and the rim of the sector. From 60 degrees, or if direction is zero, it is the sphere
		// of the range about the light
		[[nodiscard]] Sphere GetSpotlightBoundingSphere(cr_vec3 position, cr_vec3 direction, float range, Degrees outerAngle);

		// The six planes of the view frustum of a world to screen matrix (clip = M * world, with D3D clip depth 0 <= z <= w): left, right, bottom, top, near and far, each (n, d) with
		// n a unit normal into the frustum, so that a point p is inside when n.p + d >= 0
		void GetFrustumPlanes(const Matrix4x4& worldToScreen, Vec4 planes[6]);

		// True if the sphere is entirely on the outer side of one of the planes from GetFrustumPlanes. Some spheres near the corners outside the frustum give false, which is safe for culling
		[[nodiscard]] bool IsSphereOutsideFrustum(const Vec4 planes[6], const Sphere& sphere);

		// A light offered to SelectLights
		struct LightCandidate
		{
			Vec3 position;
			int32 priority;			// Higher first
			boolean32 castsShadows; // The light may cast the shadow
			boolean32 isVisible;	// The light is enabled and lights something in view. Other lights are skipped
		};

		// Puts the indices of the visible candidates in the order the renderer shades them into order[] and returns how many, at most maxLights and capacity. Lights are ranked by priority,
		// highest first, then by their distance from the eye, nearest first, then by index. order[0] is the best ranked light that casts shadows, and hasShadowCaster is true, or if no visible
		// light casts shadows it is the best ranked light and hasShadowCaster is false. The rest follow by rank. Throws if order is null and capacity is not 0
		[[nodiscard]] uint32 SelectLights(const LightCandidate* candidates, uint32 nCandidates, cr_vec3 eye, uint32 maxLights, uint32* order, uint32 capacity, OUT bool& hasShadowCaster);
	}

	// Helpers of the shadow map of the G-buffer renderer: the filter of the final pass, the normal offset of its receivers and the limits of the shadow settings.
	// See GetShadowDensity_Box in shadow.api.hlsl, which twins GetShadowFilterWeight, and GetShadowPosNormalOffset, which twins GetShadowTexelWorldSize. Keep each pair in step
	namespace Maths::Shadows
	{
		// The smallest and largest shadow map, in texels on a side, and the widest filter radius. See ShadowSettings in rococo.renderer.types.h
		enum { MIN_SHADOW_MAP_SIZE = 256, MAX_SHADOW_MAP_SIZE = 8192, MAX_SHADOW_FILTER_RADIUS = 3 };

		// The weight, 0 to 1, of the texel at offset texels from the texel at or below the receiver, in one axis, in a box filter of 2 * radius + 1 texels centred on the receiver
		// with bilinear ends. fraction is how far, 0 to 1, the receiver lies past the centre of that texel. The weights of offsets -radius to radius + 1 sum to 2 * radius + 1, and
		// slide smoothly with the fraction, so a shadow edge gives one even ramp, unlike taps spaced wider than a texel, which give a step and a ghost of the edge per tap.
		// The 2D weight of a texel is the product of its x and y weights over (2 * radius + 1) squared. Radius 0 is one hardware bilinear comparison. Offsets outside the box weigh 0
		[[nodiscard]] float GetShadowFilterWeight(int32 offset, float fraction, int32 radius);

		// The width in world units of one shadow map texel at distance along the axis of a perspective shadow frustum of fovRadians, full angle, and mapSize texels on a side
		[[nodiscard]] float GetShadowTexelWorldSize(float distance, float fovRadians, int32 mapSize);

		// The shadow map size the renderer uses for a requested size: clamped to MIN_SHADOW_MAP_SIZE to MAX_SHADOW_MAP_SIZE and rounded down to a multiple of 256
		[[nodiscard]] int32 GetShadowMapSize(int32 requestedSize);
	}

	// The dynamic reflection cube of the G-buffer renderer: the limits of its settings, the faces drawn in a frame and the camera of each face. See ReflectionCubeSettings in rococo.renderer.types.h.
	// The faces are sampled by SampleEnvironment in mplat.api.hlsl, which looks up the world direction (x, y, z) at the cube direction (x, z, y). GetFaceDirection twins that swizzle. Keep them in step
	namespace Maths::ReflectionCube
	{
		enum { FACE_COUNT = 6, MIN_FACE_SPAN = 16, MAX_FACE_SPAN = 256, MAX_FRAMES_PER_UPDATE = 60 };

		// Clamps the settings to the limits given in ReflectionCubeSettings. A face span that is not a power of two is rounded down to one. A near or far plane that is not finite takes its default
		void ClampSettings(IN OUT Graphics::ReflectionCubeSettings& settings);

		// Writes the indices of the faces drawn in the frame with the given index, counted from the frame the cube was created in, and returns how many there are. A frame that is a multiple of framesPerUpdate
		// draws facesPerFrame faces, following on from the faces of the update before, so the faces are drawn in turn, 0 to 5 and round again, and no face waits more than 6 / facesPerFrame updates.
		// Other frames draw none. facesPerFrame and framesPerUpdate are clamped as ClampSettings clamps them, and a negative frame index is taken as 0
		[[nodiscard]] int32 GetFacesToDraw(int64 frameIndex, int32 facesPerFrame, int32 framesPerUpdate, OUT int32 (&faces)[FACE_COUNT]);

		// The unit world direction of the point (u, v) of a face, with u from -1 at the left of the face to 1 at the right and v from -1 at the top to 1 at the bottom, as D3D11 lays out the faces of a cube.
		// Throws if the face index is not 0 to 5
		[[nodiscard]] Vec3 GetFaceDirection(int32 faceIndex, float u, float v);

		// The camera that draws a face from the eye: a 90 degree square frustum centred on the direction of the middle of the face, that puts the world direction of (u, v) of the face at (u, -v) on the screen.
		// Its view is right handed, as the view of the scene's camera is, so the winding of the triangles, and so the back face culling, is the same as in the main view.
		// Throws if the face index is not 0 to 5, or the planes are not 0 < near < far
		void GetFaceCamera(int32 faceIndex, cr_vec3 eye, float nearPlane, float farPlane, OUT Graphics::ReflectionFaceCamera& camera);
	}

	// The fluid surfaces of the G-buffer renderer, see FluidSettings in rococo.renderer.types.h. The functions that say so have HLSL twins in gbuffer/g.fluid.ps.hlsl and gbuffer/g.final_pass.ps.hlsl
	// that must be kept in step with them
	namespace Maths::Fluid
	{
		// The period of the shader time, GlobalState::time.x, in seconds
		enum { SHADER_TIME_PERIOD = 3600 };

		// The refractive index of the fluid. Water's
		constexpr float REFRACTIVE_INDEX = 1.33f;

		// The least cosine of the angle of a refracted ray to the normal, which bounds the length of its path to the bed
		constexpr float MIN_PATH_COSINE = 0.1f;

		// Clamps the settings to the limits given in FluidSettings. A value that is not finite takes its default
		void ClampSettings(IN OUT Graphics::FluidSettings& settings);

		// The constants of the fluid shader for the settings, which are clamped as ClampSettings clamps them
		void GetConstants(const Graphics::FluidSettings& settings, OUT Graphics::FluidConstants& constants);

		// The shader time of a time in seconds, wrapped to [0, SHADER_TIME_PERIOD). Negative and non-finite times give 0
		[[nodiscard]] float WrapShaderTime(double seconds);

		// HLSL twin. The Fresnel reflectance F0 + (1 - F0)(1 - cosView)^power of a surface seen at cosView, the cosine of the angle between its normal and the direction to the eye.
		// cosView is saturated
		[[nodiscard]] float GetFresnel(float cosView, float F0, float power);

		// HLSL twin. The fraction of the light that crosses the fluid to the bed depth metres below and back, exp(-absorption x turbidity x path), along the view ray refracted by Snell's law
		// at the surface. The path is depth / max(cos refracted, MIN_PATH_COSINE). airToFluid is the ratio of the refractive indices of air and the fluid. Negative depths count as 0
		[[nodiscard]] float GetTransmittance(float cosView, float airToFluid, float depth, float absorption, float turbidity);

		// HLSL twin. The w of the G-buffer normal that the fluid shader writes, -(0.5 + 0.5 F), so the final pass can tell fluid from metalness, which is 0 to 1, and read F. F is saturated
		[[nodiscard]] float EncodeFresnel(float F);

		// HLSL twin. True if the w of a G-buffer normal is that of a fluid, w <= -0.25
		[[nodiscard]] bool IsFluid(float normalW);

		// HLSL twin. The F of a w that EncodeFresnel wrote, saturate(-2w - 1)
		[[nodiscard]] float DecodeFresnel(float normalW);

		// The forward pass of fluid surfaces, gbuffer/g.fluid.forward.ps.hlsl, whose twins follow. Linear depths are those of the G-buffer depth target, the view depth of a pixel

		// A G-buffer depth at or beyond this is taken to be the sky, behind any fluid
		constexpr float SKY_DEPTH = 1.0e6f;

		// HLSL twin. The depth of the scene behind a fluid surface from the G-buffer depth: the sky, whose depth is exactly 1, see IsGBufferSky, and depths that are not positive or not finite
		// give SKY_DEPTH
		[[nodiscard]] float GetDepthBehindFluid(float gBufferDepth);

		// HLSL twin. The shift, in fractions of the screen, of where the scene behind the surface is sampled. viewTilt is the camera space x and y of the rippled normal minus the flat normal.
		// The screen's v runs down where the camera's y runs up. The shift is viewTilt x offsetScale, scaled by the thickness up to a metre, so the shallows bend little, and each axis is
		// clamped to +-maxOffset. thickness is in metres, negatives count as 0
		[[nodiscard]] Vec2 GetRefractionOffset(Vec2 viewTilt, float offsetScale, float maxOffset, float thickness);

		// HLSL twin. True if the scene at the shifted sample, of linear depth depthAtOffset, is behind the surface, of linear depth surfaceDepth, so it may be shown through the surface.
		// If it is not, the sample is of something in front of the fluid, and the unshifted sample is used instead
		[[nodiscard]] bool IsRefractionSampleBehind(float surfaceDepth, float depthAtOffset);

		// HLSL twin. The length in metres of the view ray through the fluid, from the surface to the scene behind: (depthBehind - surfaceDepth) x eyeDistance / surfaceDepth, the depth difference
		// stretched along the ray from the eye. eyeDistance is the distance from the eye to the surface. Negative thicknesses give 0
		[[nodiscard]] float GetViewPathLength(float surfaceDepth, float depthBehind, float eyeDistance);

		// HLSL twin. Beer-Lambert: the fraction of the light from behind the surface that crosses pathLength metres of fluid, exp(-absorption x turbidity x pathLength).
		// turbidity is saturated, negative paths count as 0
		[[nodiscard]] float GetAbsorption(float pathLength, float absorption, float turbidity);
	}

	// The physics of the GPU particle system: the per particle laws of motion of particles.simulate.cs, the emission of particles.emit.cs and the curves over life of particles.vs.
	// Each function here has an HLSL twin in shaders/particles.api.hlsl that must be kept in step with it. The structs match the HLSL structs of the same names byte for byte.
	// Units are metres, seconds and radians, +z is up. See IGPUParticles in rococo.renderer.h and IParticleSystem in Rococo.sxh
	namespace Maths::Particles
	{
		enum
		{
			MAX_SPECTRUM_KEYS = 8,				// Keys of the colour, size and emissive curve of an emitter
			MAX_FORCE_FIELDS = 8,				// Attractors, repulsors and vortices shared by every emitter, each emitter picking them by its fieldMask
			MAX_EMITTERS = 64,					// Emitter slots of the GPU particle system
			THREAD_GROUP_SIZE = 256,			// Threads of a group of particles.emit.cs and particles.simulate.cs
			MIN_PARTICLE_CAPACITY = 1024,
			MAX_PARTICLE_CAPACITY = 1048576,
			DEFAULT_PARTICLE_CAPACITY = 131072
		};

		// The bits of ParticlePhysics::flags
		enum EParticlePhysicsFlags : uint32
		{
			PARTICLE_COLLIDE_GROUND = 1,		// Bounce off the plane z = groundHeight
			PARTICLE_COLLIDE_DEPTH = 2,			// Bounce off the surfaces of the G-buffer, the visible scene, where the particle is on screen
			PARTICLE_HORIZONTAL_ATTRACTOR = 4,	// The emitter attractor pulls only in x and y, as the convection of a candle flame
			PARTICLE_KILL_OUTSIDE_HEIGHTS = 8,	// Particles die below minHeight or above maxHeight
			PARTICLE_ALPHA_BLEND = 16			// Drawn over the scene with premultiplied alpha blending, as smoke and dust, otherwise added to it, as fire, sparks and spells
		};

		// The state of one particle, 64 bytes. HLSL twin: struct GPUParticle
		struct ParticleState
		{
			Vec3 position;
			float age;			// Seconds since it was emitted
			Vec3 velocity;
			float lifeSpan;		// Seconds it lives
			float heat;			// Arbitrary units. Gives a lift of ParticlePhysics::buoyancy per unit and cools exponentially at heatDecay per second
			float rotation;		// Radians, of the billboard about the view axis
			float spin;			// Radians per second
			uint32 emitterIndex;
			float startSize;	// Half width of the billboard, metres, at birth
			float endSize;		// Half width at death
			uint32 seed;		// Random seed of the particle
			uint32 isAlive;
		};

		static_assert(sizeof(ParticleState) == 64, "ParticleState must match GPUParticle of particles.api.hlsl");

		// The laws of motion of the particles of one emitter, 96 bytes. HLSL twin: struct ParticlePhysics
		struct ParticlePhysics
		{
			Vec3 gravity;			// m/s^2, typically 0 0 -9.81
			float linearDrag;		// 1/s. Acceleration -linearDrag * (velocity - wind)
			Vec3 wind;				// m/s. The air velocity that drag pulls the particles towards
			float quadraticDrag;	// 1/m. Acceleration -quadraticDrag * |velocity - wind| * (velocity - wind)
			Vec3 attractor;			// World position of the emitter attractor
			float attractorForce;	// m/s^2 towards the attractor, any distance. Negative repels
			float buoyancy;			// m/s^2 of lift per unit of heat
			float heatDecay;		// 1/s. heat(t) = heat(0) * exp(-heatDecay * t)
			float turbulence;		// m/s^2 amplitude of the curl noise acceleration
			float turbulenceScale;	// 1/m, the spatial frequency of the curl noise
			float turbulenceSpeed;	// How fast the curl noise evolves, radians of phase per second
			float groundHeight;		// z of the ground plane, if PARTICLE_COLLIDE_GROUND
			float restitution;		// 0 to 1. The fraction of the normal speed kept by a bounce
			float friction;			// 0 to 1. The fraction of the tangential speed lost in a bounce
			uint32 flags;			// EParticlePhysicsFlags
			float minHeight;		// Kill heights, world z, if PARTICLE_KILL_OUTSIDE_HEIGHTS
			float maxHeight;
			uint32 fieldMask;		// Bit i set: force field i acts on the particles
		};

		static_assert(sizeof(ParticlePhysics) == 96, "ParticlePhysics must match ParticlePhysics of particles.api.hlsl");

		// A force field, 48 bytes. HLSL twin: struct ForceField. Within radius of the centre it pulls with strength and swirls about the axis with swirl, both fading as (1 - r/radius)^2
		struct ForceField
		{
			Vec3 centre;
			float radius;		// Metres. Zero or less turns the field off
			Vec3 axis;			// Unit axis of the vortex
			float swirl;		// m/s^2 tangential acceleration about the axis, right handed (anticlockwise looking down the axis). Negative swirls the other way
			float strength;		// m/s^2 radial acceleration towards the centre. Negative repels
			float softening;	// Metres. Within this distance of the centre the radial pull eases to zero rather than flipping direction
			float axialPull;	// m/s^2 along the axis, a vortex that lifts or sucks down
			float pad;
		};

		static_assert(sizeof(ForceField) == 48, "ForceField must match ForceField of particles.api.hlsl");

		// One key of the curve over life of an emitter, 32 bytes. HLSL twin: struct SpectrumKey. Keys are in ascending order of relativeLifeLeft: 1 at birth, 0 at death
		struct SpectrumKey
		{
			RGBA colour;			// rgb colour, a opacity
			float relativeLifeLeft;
			float sizeScale;		// Multiplies the size lerped from start size to end size
			float emissive;			// Multiplies the colour, the HDR radiance of the particle
			float pad;
		};

		static_assert(sizeof(SpectrumKey) == 32, "SpectrumKey must match SpectrumKey of particles.api.hlsl");

		// The value of the curve at a time of life. Before the first key and after the last the end keys hold. No keys gives white, opaque, size scale 1, emissive 1
		struct SpectrumSample
		{
			RGBA colour;
			float sizeScale;
			float emissive;
		};

		// An integer hash, PCG (O'Neill) output permutation. HLSL twin: ParticleHash
		[[nodiscard]] uint32 ParticleHash(uint32 x);

		// A float in [0, 1) from the top 24 bits of a hash. HLSL twin: ToUnitFloat
		[[nodiscard]] float ToUnitFloat(uint32 hash);

		// The vector potential whose curl is GetCurlNoise. Exposed for tests
		[[nodiscard]] Vec3 GetCurlNoisePotential(cr_vec3 p, float phase);

		// Divergence free noise: the analytic curl of a sum of two octaves of trigonometric potentials, so the flow neither gathers nor thins particles, as turbulent air.
		// Components are of the order of 1. phase animates it. HLSL twin: CurlNoise
		[[nodiscard]] Vec3 GetCurlNoise(cr_vec3 p, float phase);

		// The acceleration a force field gives a particle at p. HLSL twin: ForceFieldAcceleration
		[[nodiscard]] Vec3 GetForceFieldAcceleration(const ForceField& field, cr_vec3 p);

		// The acceleration on the particle from everything but drag. time is seconds of the simulation. HLSL twin: ParticleAcceleration
		[[nodiscard]] Vec3 GetParticleAcceleration(const ParticleState& p, const ParticlePhysics& physics, const ForceField* fields, uint32 nFields, float time);

		// Advances a particle by dt: semi-implicit Euler with drag applied implicitly, v' = wind + (v - wind + a dt) / (1 + (linearDrag + quadraticDrag |v - wind|) dt), which is stable for any
		// drag and step and converges to the terminal velocity. Then x' = x + v' dt, heat cools, age and rotation advance, and the particle bounces off the ground if the physics says so.
		// HLSL twin: IntegrateParticle
		void IntegrateParticle(ParticleState& p, const ParticlePhysics& physics, const ForceField* fields, uint32 nFields, float time, float dt);

		// If the point is behind the plane n.x + d = 0, n a unit normal, moves it onto the plane and reflects the normal velocity, keeping restitution of it, and keeps
		// (1 - friction) of the tangential velocity. Returns true if it collided. Velocity moving away from the plane is not reflected. HLSL twin: CollideWithPlane
		bool CollideWithPlane(Vec3& position, Vec3& velocity, cr_vec3 normal, float d, float restitution, float friction);

		// A unit direction uniformly distributed over the spherical cap of the unit axis whose half angle has cosine cosHalfAngle: 1 the axis only, 0 a hemisphere, -1 the whole sphere.
		// u1 and u2 are uniform in [0, 1). HLSL twin: ConeDirection
		[[nodiscard]] Vec3 GetConeDirection(cr_vec3 axis, float cosHalfAngle, float u1, float u2);

		// A point uniformly distributed in the unit ball from three uniforms in [0, 1). HLSL twin: PointInBall
		[[nodiscard]] Vec3 GetPointInBall(float u1, float u2, float u3);

		// Two unit vectors perpendicular to the unit vector n and to each other. It is Maths::GetOrthonormalBasis, shared with frame building. HLSL twin: OrthonormalBasis
		using Maths::GetOrthonormalBasis;

		// The relative life left of a particle, 1 at birth to 0 at death. HLSL twin: RelativeLifeLeft
		[[nodiscard]] float GetRelativeLifeLeft(float age, float lifeSpan);

		// The curve of the keys, in ascending order of relativeLifeLeft, at relativeLifeLeft, lerping between neighbouring keys. HLSL twin: EvaluateSpectrum
		[[nodiscard]] SpectrumSample EvaluateSpectrum(const SpectrumKey* keys, uint32 nKeys, float relativeLifeLeft);

		// The opacity factor of a soft particle at view depth particleDepth in front of the scene at sceneDepth: 0 where it meets the scene, rising to 1 at softDistance in front.
		// softDistance of 0 or less gives 1 in front of the scene and 0 behind it. HLSL twin: SoftParticleFade
		[[nodiscard]] float GetSoftParticleFade(float sceneDepth, float particleDepth, float softDistance);

		// Adds ratePerSecond * dt to the accumulator and takes out the whole particles, which it returns. The fraction carries to the next frame, so any rate is met on average
		[[nodiscard]] uint32 TakeEmissionCount(float& accumulator, float ratePerSecond, float dt);

		// The number of particles that can be emitted: the request, limited by the free particles of the dead list. HLSL twin: the guard of particles.emit.cs
		[[nodiscard]] uint32 GetEmitBudget(uint32 requested, uint32 deadCount);

		// Thread groups to dispatch to cover count items at groupSize items per group
		[[nodiscard]] uint32 GetThreadGroupCount(uint32 count, uint32 groupSize);

		// The capacity the renderer uses for a requested capacity: clamped to MIN_PARTICLE_CAPACITY to MAX_PARTICLE_CAPACITY and rounded up to a multiple of THREAD_GROUP_SIZE
		[[nodiscard]] uint32 GetParticleCapacity(int32 requested);

		// An estimate of the GPU memory, in bytes, of a particle pool of the capacity: the particle buffer (64 bytes a particle), the dead list (4), two alive lists (8) and two draw lists (64), 140 bytes a particle
		[[nodiscard]] size_t EstimateParticleMemory(uint32 capacity);
	}

	// Helpers for the 3D render scale of the G-buffer renderer, which sizes the 3D render targets as a fraction of the output. See Graphics::ERenderScale and RAL.g-buffer.renderer.cpp
	namespace Maths::RenderScale
	{
		// The number by which the scale divides each side of the output span: 1 for Full, 2 for Half. Any other value, which a script can forge from an integer, is taken as Full
		[[nodiscard]] int32 GetDivisor(Graphics::ERenderScale scale);

		// The scale as the renderer applies it: the scale itself, or Full if it is not one of the enumerated values
		[[nodiscard]] Graphics::ERenderScale GetValidScale(Graphics::ERenderScale scale);

		// The span of the 3D render targets for an output of the given span: each side divided by the divisor of the scale, rounded up, so every output pixel is covered, and at least 1.
		// A non-positive output span gives {0,0}
		[[nodiscard]] Vec2i GetSceneSpan(Vec2i outputSpan, Graphics::ERenderScale scale);

		// The 3D pixel that covers the centre of an output pixel, for mapping a screen position, which is in output pixels, to a pixel of the 3D targets, such as the G-buffer or the depth buffer.
		// floor((output + 1/2) * sceneSpan / outputSpan), clamped to the scene span. Throws if either span is not positive
		[[nodiscard]] Vec2i GetScenePixel(Vec2i outputPixel, Vec2i outputSpan, Vec2i sceneSpan);

		// The output position of the centre of a pixel of the 3D targets: (scene + 1/2) * outputSpan / sceneSpan, in output pixels. Throws if either span is not positive
		[[nodiscard]] Vec2 GetOutputPosition(Vec2i scenePixel, Vec2i outputSpan, Vec2i sceneSpan);
	}

	// Helpers of the post process anti-aliasing of the G-buffer renderer, which runs on the tonemapped 8 bit colour: an FXAA 3.11 style pass, and an SMAA 1x style morphological pass of
	// edge detection, blend weights and neighbourhood blending. See gbuffer/g.aa.api.hlsl and RAL.g-buffer.renderer.cpp. Each has an HLSL twin there, which must be kept in step with it.
	// Edges are found on luma, Maths::PostProcess::GetLuma, of the tonemapped colour
	namespace Maths::AntiAliasing
	{
		// SMAA edge detection: true if the luma step between a pixel and its neighbour is over the threshold and is not much smaller than the steps around it. A step counts only if
		// delta * localContrastFactor >= maxNearbyDelta, the local contrast adaptation of SMAA, which drops the faint edges beside strong ones. A factor of 0 or less turns that test off.
		// HLSL twin: IsLumaEdge
		[[nodiscard]] bool IsLumaEdge(float delta, float threshold, float maxNearbyDelta, float localContrastFactor);

		// The height, in pixels, of the end of a morphological edge, where the reconstructed line meets the crossing edge there: +1/2 when the crossing edge is on the side of the pixel
		// being blended (its row for a horizontal edge, its column for a vertical edge), -1/2 when it is on the side of the neighbour across the edge, and 0 when there is no crossing edge,
		// or one on both sides, where the end is not a step of a staircase. HLSL twin: EdgeEndHeight
		[[nodiscard]] float GetEdgeEndHeight(bool isCrossingOnPixelSide, bool isCrossingOnNeighbourSide);

		// The fractions of a pixel that the line reconstructed along a morphological edge gives to the colours either side of it
		struct MorphologicalArea
		{
			float pixelTakesNeighbour = 0;	// Where the line runs into the pixel: how much of the neighbour's colour the pixel takes
			float neighbourTakesPixel = 0;	// Where the line runs into the neighbour: how much of the pixel's colour the neighbour takes
		};

		// The MLAA/SMAA area of a pixel on an edge that runs distanceBack pixels before it and distanceForward pixels after it, with end heights heightBack and heightForward
		// (GetEdgeEndHeight). The pixel covers [0, 1] along the edge, which runs from -distanceBack to 1 + distanceForward. The line goes straight from end to end, or for a U shape, ends of the
		// same sign, down to 0 at the middle and back up. The areas are the integral of its positive and negative heights over the pixel, each at most 1/2. Two flat ends give nothing.
		// HLSL twin: MorphologicalArea in g.aa.api.hlsl, which g.aa.smaa.weights.ps evaluates directly rather than reading an area texture
		[[nodiscard]] MorphologicalArea GetMorphologicalArea(int32 distanceBack, int32 distanceForward, float heightBack, float heightForward);

		// FXAA: true if the luma range of a pixel and its four neighbours is big enough to anti-alias: range >= max(edgeThresholdMin, maxLuma * edgeThreshold). HLSL twin: g.aa.fxaa.ps
		[[nodiscard]] bool IsFxaaEdge(float lumaRange, float maxLuma, float edgeThreshold, float edgeThresholdMin);

		// FXAA 3.11's sub-pixel blend: with a = saturate(|lumaAverage - lumaCentre| / lumaRange), (a^2 (3 - 2a))^2 * subpixelQuality, which smooths single pixel detail.
		// lumaAverage is the weighted average of the 3x3 neighbourhood. HLSL twin: g.aa.fxaa.ps
		[[nodiscard]] float GetFxaaSubpixelBlend(float lumaAverage, float lumaCentre, float lumaRange, float subpixelQuality);

		// FXAA 3.11's edge blend: how far, as a fraction of a pixel, to shift the read across the edge, 1/2 - the distance to the nearer end / the length of the edge, or 0 when the luma at the
		// nearer end shows that the pixel is on the far side of the step. Distances are in pixels from the pixel to either end. HLSL twin: g.aa.fxaa.ps
		[[nodiscard]] float GetFxaaEdgeBlend(float distanceNegative, float distancePositive, bool isNearerEndAStep);
	}

	// Helpers for the volumetric fog and light shafts of the G-buffer renderer. See gbuffer/g.volumetric.ps.hlsl and RAL.g-buffer.renderer.cpp.
	// Each has an HLSL twin in gbuffer/g.volumetric.api.hlsl, which must be kept in step with it. World up is +z
	namespace Maths::VolumetricFog
	{
		// The Henyey-Greenstein phase function: the fraction of light scattered per steradian at angle theta from the direction of travel, (1 - g^2) / (4 pi (1 + g^2 - 2 g cosTheta)^1.5).
		// g > 0 scatters forwards, so light shafts glow when looked at towards the light, g = 0 scatters equally every way, and g < 0 scatters back. g is clamped to [-0.99, 0.99] and cosTheta
		// to [-1, 1]. It integrates to 1 over the sphere. HLSL twin: HenyeyGreensteinPhase
		[[nodiscard]] float GetHenyeyGreensteinPhase(float cosTheta, float g);

		// The optical depth along the segment from start to end through height fog of extinction density * exp(-heightFalloff * (z - baseHeight)) per unit length: the exact integral,
		// density * exp(-heightFalloff * (start.z - baseHeight)) * length * (1 - exp(-a)) / a with a = heightFalloff * (end.z - start.z), using a series when a is near 0.
		// A non-positive density gives 0 and a negative falloff is treated as 0, uniform fog. The exponent is capped at 40, so fog far below the base stays finite. HLSL twin: HeightFogOpticalDepth
		[[nodiscard]] float GetHeightFogOpticalDepth(cr_vec3 start, cr_vec3 end, float density, float heightFalloff, float baseHeight);

		// The fraction of the way along a ray at which sample i of nSamples is taken: (i + jitter) / nSamples, so each sample is somewhere in its own equal segment. jitter is clamped to
		// [0, 1), and a per pixel jitter turns the banding of a few samples into noise that the upsample smooths. Gives 0 if nSamples is 0. HLSL twin: the sample position in g.volumetric.ps
		[[nodiscard]] float GetRayMarchSampleFraction(uint32 i, uint32 nSamples, float jitter);

		// Jimenez's interleaved gradient noise, frac(52.9829189 * frac(0.06711056 x + 0.00583715 y)), in [0, 1): a dither that differs strongly between neighbouring pixels.
		// HLSL twin: InterleavedGradientNoise in shadow.api.hlsl
		[[nodiscard]] float GetInterleavedGradientNoise(float x, float y);

		// Where the fog texel of the given index sits, in pixels of the G-buffer where pixel p covers [p, p + 1): at the centre of its block of downscale x downscale pixels, downscale * texel + downscale / 2.
		// g.volumetric.ps marches the ray through this point. HLSL twin: the ray of g.volumetric.ps and FogTexelToGPixel in g.volumetric.api.hlsl
		[[nodiscard]] float GetFogTexelCentre(int32 texel, int32 downscale);

		// The coordinate in the fog target, in texels where texel t is centred on t, at which the upsample reads the fog for the G-buffer pixel: (pixel + 1/2 - downscale/2) / downscale. At full resolution it is the pixel.
		// At downscale 2 the pixels of each block read a quarter and three quarters of two texels, the same for each pixel, so the fog texels' noise is smoothed the same everywhere. HLSL twin: SampleVolumetricFog
		[[nodiscard]] float GetFogUpsampleCoordinate(int32 pixel, int32 downscale);

		// The weight of the tap at the given offset, in texels, of the separable blur of the fog target: a Gaussian exp(-offset^2 / (2 sigma^2)) with sigma = radius / 2 + 1/2, so the outermost tap
		// is still worth about a quarter. 0 beyond the radius. A radius of 0 or less takes the centre tap only. HLSL twin: g.volumetric.blur.ps
		[[nodiscard]] float GetFogBlurTapWeight(int32 offset, int32 radius);

		// The weight of a fog texel of the given depth for a pixel of the given depth, in the blur and the upsample: exp(-|texelDepth - pixelDepth| / (tolerance * pixelDepth)), 1 at the same depth,
		// falling with the depth difference relative to the depth, so that fog does not bleed across silhouettes. HLSL twin: FogDepthWeight
		[[nodiscard]] float GetFogDepthWeight(float texelDepth, float pixelDepth, float tolerance);

		// The dither of the march at a fog texel: interleaved gradient noise at the texel. When animated it is taken at the texel shifted by 5.588238 * (frame mod 64) along both axes, Jimenez's
		// sequence for temporal use, so that each frame's noise differs and the frames average out. HLSL twin: the jitter of g.volumetric.ps
		[[nodiscard]] float GetFogFrameJitter(float x, float y, uint32 frame, bool isAnimated);

		// What a ray march has gathered so far: the light scattered towards the eye and the fraction of the light from behind that still gets through
		struct ScatteringState
		{
			Vec3 inscatter{ 0, 0, 0 };
			float transmittance = 1.0f;
		};

		// Adds a step of the march of the given optical depth, in which scatteredLight is the light scattered towards the eye per unit of optical depth (the light arriving times the phase
		// function times the albedo): inscatter += transmittance * (1 - exp(-opticalDepth)) * scatteredLight, then transmittance *= exp(-opticalDepth). With the same light at every step
		// the sum is scatteredLight * (1 - the total transmittance), however the steps are cut. Negative optical depths are treated as 0. HLSL twin: the loop of g.volumetric.ps
		void AddScatteringStep(ScatteringState& state, float opticalDepth, cr_vec3 scatteredLight);
	}

	// General 3D queries and joint solves for rigs and collision: closest points of segments and lines, turning points about axes, and closing a hinge until a capsule touches a cylinder
	namespace Maths::Kinematics
	{
		// The closest points of the segments p0-p1 and q0-q1 (Ericson, Real-Time Collision Detection 5.1.9). A segment of zero length is a point
		void GetClosestPointsOfSegments(cr_vec3 p0, cr_vec3 p1, cr_vec3 q0, cr_vec3 q1, OUT Vec3& onP, OUT Vec3& onQ);

		// The distance from the point p to the segment a-b
		[[nodiscard]] float GetDistanceFromPointToSegment(cr_vec3 p, cr_vec3 a, cr_vec3 b);

		// The distance between the segments p0-p1 and q0-q1: between their closest points (GetClosestPointsOfSegments). Two capsules on them touch when it is no more than the sum of their radii
		[[nodiscard]] float GetDistanceBetweenSegments(cr_vec3 p0, cr_vec3 p1, cr_vec3 q0, cr_vec3 q1);

		// The closest points of the segment a-b and the infinite line through linePoint along lineDirection, which need not be unit. A zero direction is taken as the point linePoint
		void GetClosestPointsOfSegmentAndLine(cr_vec3 a, cr_vec3 b, cr_vec3 linePoint, cr_vec3 lineDirection, OUT Vec3& onSegment, OUT Vec3& onLine);

		// The distance from the segment a-b to the infinite line through linePoint along lineDirection
		[[nodiscard]] float GetDistanceFromSegmentToLine(cr_vec3 a, cr_vec3 b, cr_vec3 linePoint, cr_vec3 lineDirection);

		// The vector v turned by radians about unitAxis, anticlockwise looking down the axis towards the origin (the right hand rule, Rodrigues). unitAxis must be unit length
		[[nodiscard]] Vec3 RotateVectorAboutAxis(cr_vec3 v, cr_vec3 unitAxis, float radians);

		// The point turned by radians about the line through pivot along unitAxis, anticlockwise looking down the axis towards the pivot (the right hand rule). unitAxis must be unit length
		[[nodiscard]] Vec3 RotatePointAboutAxis(cr_vec3 point, cr_vec3 pivot, cr_vec3 unitAxis, float radians);

		// Rotation matrices here rotate column vectors (v' = R v), as Matrix4x4::FromQuatAndThenTranspose makes them

		// A rotation of radians about the axis, anticlockwise looking down the axis towards the origin. The axis is normalized. A zero or non finite axis, or a non finite angle, gives the identity
		[[nodiscard]] Matrix4x4 RotationAboutAxis(cr_vec3 axis, float radians);

		// The rotation that takes unit vector a to unit vector b by the shortest arc. Opposite vectors rotate by 180 degrees about any perpendicular axis
		[[nodiscard]] Matrix4x4 RotationBetween(cr_vec3 a, cr_vec3 b);

		// The rotation that takes a to b by the shortest arc, as RotationBetween, but opposite (or nearly opposite) vectors turn by 180 degrees about axisIfOpposite made perpendicular to a,
		// so a caller that passes the axis of its last turn gets no sudden flip of the frame. An axisIfOpposite parallel to a, or zero, falls back to any perpendicular. Zero vectors give the identity
		[[nodiscard]] Matrix4x4 RotationBetween(cr_vec3 a, cr_vec3 b, cr_vec3 axisIfOpposite);

		// The unit quaternion of a rotation matrix, with s >= 0
		[[nodiscard]] Quat GetUnitQuat(cr_m4x4 rotation);

		// The angle of a rotation matrix, radians from 0 to pi, and its unit axis, so that RotationAboutAxis(axis, angle) gives the rotation back. The axis is (0, 0, 1) when the angle is 0
		[[nodiscard]] float RotationAngle(cr_m4x4 rotation, OUT Vec3& axis);

		// The rotation with its angle cut down to maxRadians about the same axis. A rotation within the limit is returned as it is
		[[nodiscard]] Matrix4x4 ClampRotation(cr_m4x4 rotation, float maxRadians);

		// The yaw and pitch of a direction in a frame that faces forward with up above it: yaw anticlockwise about up from forward (towards Cross(up, forward), the frame's left), pitch up from the plane
		// of forward and left. Forward and up must be unit and perpendicular. The direction need not be unit; a zero direction gives 0 and 0
		void GetYawPitchInFrame(cr_vec3 direction, cr_vec3 forward, cr_vec3 up, OUT Radians& yaw, OUT Radians& pitch);

		// The unit direction of the yaw and pitch in the frame of forward and up, the inverse of GetYawPitchInFrame
		[[nodiscard]] Vec3 GetDirectionInFrame(Radians yaw, Radians pitch, cr_vec3 forward, cr_vec3 up);

		// The swing-twist split of a rotation about the unit axis, rotation = swing * twist, where twist turns about the axis and swing about an axis perpendicular to it. Returns the twist, radians from -pi to pi, anticlockwise looking down the axis
		[[nodiscard]] float TwistAbout(cr_m4x4 rotation, cr_vec3 axis);

		// The rotation whose columns are the unit vector along x, the unit part of side perpendicular to it, and their cross product, x cross y. False, leaving frame unchanged, if either is zero, not finite, or they are parallel to within half a degree
		[[nodiscard]] bool TryMakeFrame(cr_vec3 x, cr_vec3 side, OUT Matrix4x4& frame);

		struct TwoBoneSolution
		{
			Vec3 mid;        // The new position of the middle joint, such as the knee or elbow
			Vec3 end;        // The new position of the end joint, such as the ankle or wrist. It is the target if it was in reach
			bool isInReach;  // False if the end is more than a millimetre from the target, as the target was further than the limb can reach, or nearer than it can fold. The end is then on the line to it
		};

		// Closed form two bone IK. root, mid and end are the joint positions of the limb as it is posed. The bone lengths |mid - root| and |end - mid| are kept.
		// The middle joint bends towards the pole, a point such as one in front of the knee. If the pole is on the line from the root to the target, the limb keeps the side it bends to now, and if it is straight, an arbitrary perpendicular is used.
		// A target out of reach gives a nearly straight limb pointing at it, kept short of full extension by a millimetre, so the knee does not snap. A target at the root keeps the current direction of the limb. Never returns non finite values for finite input
		[[nodiscard]] TwoBoneSolution SolveTwoBone(cr_vec3 root, cr_vec3 mid, cr_vec3 end, cr_vec3 target, cr_vec3 pole);

		// A segment carried by a one degree of freedom hinge, such as a phalanx of a finger, and an infinite cylinder, such as the grip of a weapon
		struct HingeCylinderProblem
		{
			Vec3 pivot{ 0, 0, 0 };            // A point on the hinge axis, such as the origin of the joint
			Vec3 unitAxis{ 1, 0, 0 };         // The hinge axis, unit length. Positive angles close the segment, by the right hand rule
			Vec3 segmentStart{ 0, 0, 0 };     // The ends of the segment at angle 0. Both turn with the hinge
			Vec3 segmentEnd{ 0, 0, 0 };
			float segmentRadius = 0;          // The segment is a capsule of this radius
			Vec3 cylinderPoint{ 0, 0, 0 };    // A point on the axis of the cylinder
			Vec3 cylinderDirection{ 0, 0, 1 };// The direction of its axis, need not be unit
			float cylinderRadius = 0;
			float minRadians = 0;             // The range of the hinge searched, from min to max
			float maxRadians = 1.5708f;
			int32 scanSteps = 12;             // The even steps from min to max searched for the first touch, which is then refined by bisection. Clamped to 1...64
			int32 bisections = 6;             // Clamped to 0...24
		};

		struct HingeCylinderSolution
		{
			float radians = 0;     // The angle of the hinge
			float clearance = 0;   // The gap between the capsule and the cylinder at that angle, negative for overlap
			bool touches = false;  // True if the capsule meets the cylinder within the range: the angle is then the last one found clear before it touches, or minRadians if it touches already
		};

		// Closes the hinge from minRadians towards maxRadians until the capsule of the segment first touches the cylinder, and returns that angle, or maxRadians if it never touches.
		// The first touch is found by an even scan and refined by bisection, so a cylinder the segment could only reach by passing through it at a coarse step is still found at its near side
		[[nodiscard]] HingeCylinderSolution SolveHingeTouchingCylinder(const HingeCylinderProblem& problem);

		// The point p moved onto the ball of the given radius about centre if it is outside it, along the line to the centre, and p itself if it is inside. A negative radius is taken as 0
		[[nodiscard]] Vec3 ClampPointToBall(cr_vec3 p, cr_vec3 centre, float radius);

		// How far the point p is outside the ball of the given radius about centre, or 0 if it is inside
		[[nodiscard]] float GetDistanceOutsideBall(cr_vec3 p, cr_vec3 centre, float radius);

		// A rigid motion: a turn about the line through pivot along unitAxis, then a shift
		struct RigidMotion
		{
			Vec3 pivot{ 0, 0, 0 };
			Vec3 unitAxis{ 0, 0, 1 };
			float radians = 0;
			Vec3 translation{ 0, 0, 0 };
		};

		// The point moved by the motion
		[[nodiscard]] Vec3 ApplyRigidMotion(const RigidMotion& motion, cr_vec3 p);

		// The columns and origin of a frame, which turns column vectors, moved by the motion
		void ApplyRigidMotion(const RigidMotion& motion, Matrix4x4& frame);

		// Two points carried by a rigid body, such as the grips of a weapon held in two hands, each to stay within reach of its own centre, such as a shoulder
		struct TwoPointReachProblem
		{
			Vec3 pointA{ 0, 0, 0 };
			Vec3 pointB{ 0, 0, 0 };
			Vec3 centreA{ 0, 0, 0 };
			Vec3 centreB{ 0, 0, 0 };
			float radiusA = 0;
			float radiusB = 0;
			int32 passes = 4;          // Projection passes, clamped to 1...32
		};

		// Moves the two points into their balls by a shift alone, keeping the distance between them and the direction from one to the other, so a weapon keeps its orientation:
		// while a point is out of reach the body is moved so that point goes to the edge of its ball. The body is not turned, so if no shift can bring both points into reach,
		// the result is a compromise in which one of them may still be out. Returns the motion from the given points to the result, a translation,
		// which is nothing if both points are already in reach. Deterministic: the same problem gives the same motion
		[[nodiscard]] RigidMotion SolveTwoPointReach(const TwoPointReachProblem& problem);
	}

	// Rigid body dynamics and balance for rigs: mass properties, a rigid body driven by stable PD muscles, angular momentum, a damped spring, the centre of mass of point masses and the support polygon of feet
	namespace Maths::Physics
	{
		// A symmetric 3 x 3 matrix, such as an inertia tensor
		struct SymmetricMatrix3
		{
			float xx = 0;
			float yy = 0;
			float zz = 0;
			float xy = 0;
			float xz = 0;
			float yz = 0;
		};

		// m v
		[[nodiscard]] Vec3 Multiply(const SymmetricMatrix3& m, cr_vec3 v);

		// The inverse of m. False, and inverse zero, if m is singular
		[[nodiscard]] bool TryInvert(const SymmetricMatrix3& m, OUT SymmetricMatrix3& inverse);

		// R m R^T, where R is the 3 x 3 rotation of the frame: a tensor of a body's own space turned into the space of the frame
		[[nodiscard]] SymmetricMatrix3 RotateTensor(const SymmetricMatrix3& m, cr_m4x4 frame);

		// The mass, centre of mass and inertia of a body in its own space. The inertia is about the centre of mass
		struct MassProperties
		{
			float mass = 0;
			Vec3 centre{ 0, 0, 0 };
			SymmetricMatrix3 inertia;
		};

		// Adds a part of the given mass, centre and inertia about that centre to the body, by the parallel axis theorem. A part of no mass or less changes nothing
		void AddPart(MassProperties& body, float mass, cr_vec3 centre, const SymmetricMatrix3& inertiaAboutCentre);

		// Adds a point mass at p, in the body's space
		void AddPointMass(MassProperties& body, float mass, cr_vec3 p);

		// Adds a solid cylinder of the given mass and radius from a to b, in the body's space. A cylinder of zero length is a point mass
		void AddSolidCylinder(MassProperties& body, float mass, cr_vec3 a, cr_vec3 b, float radius);

		// A rigid body in motion, world space: its centre of mass, its orientation (body space to world), its velocity and its angular velocity
		struct RigidBodyState
		{
			Vec3 position{ 0, 0, 0 };
			Quat orientation;
			Vec3 linearVelocity{ 0, 0, 0 };
			Vec3 angularVelocity{ 0, 0, 0 };
		};

		// A stable PD muscle (Tan, Liu and Turk 2011, Stable Proportional-Derivative Controllers): its gains given as the natural frequency and damping ratio of the response, so that they scale with
		// the mass and inertia it drives, and limits on the force and torque it can make. A damping ratio below 1 overshoots a little and corrects back
		struct StablePDMuscle
		{
			float frequencyHz = 4.0f;
			float dampingRatio = 0.7f;
			float maxForce = 1.0e9f;    // Newtons, the limit of the length of the muscle force, the gravity feed-forward included
			float maxTorque = 1.0e9f;   // Newton metres, the limit of the length of the muscle torque
		};

		// Where the muscles drive a rigid body to, and the other forces on it
		struct RigidBodyDrive
		{
			Vec3 targetPosition{ 0, 0, 0 };        // Of the centre of mass
			Vec3 targetLinearVelocity{ 0, 0, 0 };
			Quat targetOrientation;
			Vec3 targetAngularVelocity{ 0, 0, 0 };
			StablePDMuscle muscle;
			Vec3 gravity{ 0, 0, -9.81f };
			float gravityFeedForward = 1.0f;       // The fraction of the body's weight the muscles carry before the PD, by inverse dynamics. 1 holds a body still at its target
			Vec3 externalForce{ 0, 0, 0 };        // Through the centre of mass
			Vec3 externalTorque{ 0, 0, 0 };
		};

		// What the muscles did in a step
		struct RigidBodyDriveResult
		{
			Vec3 muscleForce{ 0, 0, 0 };
			Vec3 muscleTorque{ 0, 0, 0 };
			bool isForceLimited = false;
			bool isTorqueLimited = false;
		};

		// The rotation vector, world space, of the shortest turn from one orientation to another: its axis times its angle in radians
		[[nodiscard]] Vec3 GetRotationVector(cr_quat from, cr_quat to);

		// Turns the orientation by the world angular velocity over dt, and normalizes it
		void IntegrateOrientation(Quat& orientation, cr_vec3 angularVelocity, float dt);

		// Steps the body by dt, semi-implicitly: the stable PD force and torque towards the drive's target are found with the damping implicit over the step, so a stiff muscle
		// at a coarse step does not blow up, then limited, then the velocities and the pose are advanced. The gyroscopic torque is explicit. A body of no mass is not moved
		RigidBodyDriveResult StepDrivenRigidBody(RigidBodyState& state, const MassProperties& body, const RigidBodyDrive& drive, float dt);

		// The angular momentum of the body about the point, world space: its spin about its centre of mass plus the moment of its momentum
		[[nodiscard]] Vec3 GetAngularMomentum(const RigidBodyState& state, const MassProperties& body, cr_vec3 about);

		// Moves the body to a corrected pose, such as a constraint or collision projection gave, and takes out the parts of its velocities that drove it into the correction,
		// as a projection of position based dynamics does, so the body does not keep pressing into the constraint
		void ApplyPositionCorrection(RigidBodyState& state, cr_vec3 correctedPosition, cr_quat correctedOrientation);

		// Steps the damped spring x'' = w^2 (target - x) - 2 z w x' + acceleration by dt, with the spring and damping implicit, so it is stable at any step. w is 2 pi frequencyHz, z the damping ratio
		void StepDampedSpring(float& x, float& velocity, float target, float frequencyHz, float dampingRatio, float acceleration, float dt);

		// The centre of mass of point masses. The origin if their total mass is zero or less
		[[nodiscard]] Vec3 GetCentreOfMass(const Vec3* points, const float* masses, int32 count);

		// The convex hull of the points, anticlockwise seen from +z, by Andrew's monotone chain. The points are sorted in place. hull must have room for count + 1 points. Returns the number of points of the hull
		[[nodiscard]] int32 GetConvexHull(Vec2* points, int32 count, Vec2* hull);

		// True if p is inside or on the edge of the convex polygon, whose points go anticlockwise
		[[nodiscard]] bool IsPointInConvexPolygon(cr_vec2 p, const Vec2* polygon, int32 count);

		// The point of the convex polygon, anticlockwise, nearest to p: p itself if it is inside. A polygon of no points gives p
		[[nodiscard]] Vec2 GetClosestPointOfConvexPolygon(cr_vec2 p, const Vec2* polygon, int32 count);

		// ---- Braking and balance of a body that runs and stops, such as a fighter closing on a target ----

		// The distance a body moving at speed covers as it brakes to a stop at a constant deceleration: v^2 / (2 a). A body at rest, or moving backwards, needs none.
		// A deceleration of 0 or less never stops a moving body: FLT_MAX
		[[nodiscard]] float GetStoppingDistance(float speed, float deceleration);

		// The fastest a body may move and still brake to a stop within the distance at the deceleration: sqrt(2 a d), the inverse of GetStoppingDistance. 0 for no distance or no deceleration
		[[nodiscard]] float GetSpeedToStopWithin(float distance, float deceleration);

		// speed moved towards goal by dt, rising by at most acceleration dt and falling by at most deceleration dt, landing on the goal when it is within that. Rates of 0 or less hold the speed
		[[nodiscard]] float StepSpeedTowards(float speed, float goal, float acceleration, float deceleration, float dt);

		// The largest horizontal acceleration or deceleration a body can take on its feet without tipping, by the linear inverted pendulum: its zero moment point, g a / h ahead of or behind
		// its centre of mass over the floor, must stay within its support, supportReach from that point to the edge of its feet the way it is pushed. A centre of mass of no height, or no reach, gives 0
		[[nodiscard]] float GetMaxBalancedAcceleration(float centreOfMassHeight, float supportReach, float gravity = 9.81f);

		// ---- Particle physics, position based (Verlet integration with projected constraints): ragdolls, ropes, dropped rods. A particle is a ball of its radius; its velocity is
		// (position - previous) / dt. A step is: IntegrateParticles, then some passes of the Solve functions in any order the caller likes, then ApplyParticleFloorFriction and DampParticleMotion.
		// Many short substeps with one or two passes each converge better than a long step with many passes. Constraints move particles by their inverse masses; a particle of inverse mass 0 is pinned

		struct PhysicsParticle
		{
			Vec3 position{ 0, 0, 0 };
			Vec3 previous{ 0, 0, 0 };   // Where it was a substep ago
			float inverseMass = 1.0f;   // 0 pins it
			float radius = 0;           // Of its ball, which the floor keeps above it
			float floorPush = 0;        // How far SolveParticleFloor lifted it over the passes of this substep, the measure of its normal impulse for the friction. Zeroed by IntegrateParticles
		};

		// Two particles kept exactly length apart
		struct ParticleLink
		{
			int32 a = -1;
			int32 b = -1;
			float length = 0;
		};

		// Two particles kept at least minDistance apart, as two limbs that may not pass through each other
		struct ParticleSeparation
		{
			int32 a = -1;
			int32 b = -1;
			float minDistance = 0;
		};

		// The floor under the particles: its height, and its Coulomb friction and resting speed
		struct ParticleFloor
		{
			float height = 0;
			float friction = 0.8f;      // Coulomb: a contact loses up to friction times the normal speed the floor took from it of its sliding speed
			float restingSpeed = 0.03f; // A contact sliding slower than this, metres a second, stops
		};

		// Verlet: each free particle moves on by its velocity and the acceleration over dt, and previous takes its old position; floorPush starts again from 0. A dt of 0 or less does nothing
		void IntegrateParticles(PhysicsParticle* particles, int32 count, cr_vec3 acceleration, float dt);

		// The velocity of a particle over the last substep of dt, (position - previous) / dt. Zero for a dt of 0 or less
		[[nodiscard]] Vec3 GetParticleVelocity(const PhysicsParticle& particle, float dt);

		// Sets the velocity of a particle for the next substep of dt, by moving its previous position
		void SetParticleVelocity(PhysicsParticle& particle, cr_vec3 velocity, float dt);

		// Each link's particles moved along the line between them, by their inverse masses, until they are its length apart. Links with an index out of range, or between pinned particles, are skipped
		// reverse visits the links from the last to the first: a caller that alternates the direction from pass to pass keeps the order from favouring one end of the list,
		// such as one side of a garment whose links follow its panels
		void SolveParticleLinks(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, bool reverse = false);

		// Each pair moved apart along the line between them, by their inverse masses, if they are nearer than its minDistance. Coincident particles are left alone
		void SolveParticleSeparations(PhysicsParticle* particles, int32 count, const ParticleSeparation* separations, int32 separationCount);

		// A cone limit, as of a hip or shoulder: the direction from the joint particle to the child turned back into the cone of maxRadians about unitAxis if it is outside it, keeping their distance.
		// The joint and child share the correction by their inverse masses. Indices out of range or a zero length are skipped
		void SolveParticleConeLimit(PhysicsParticle* particles, int32 count, int32 joint, int32 child, cr_vec3 unitAxis, float maxRadians);

		// A hinge limit, as of a knee or elbow: the child segment, joint to child, is put in the plane through the joint perpendicular to unitHingeAxis, and its signed angle from the parent
		// segment, parent to joint, about the axis (the right hand rule) clamped to minRadians...maxRadians, keeping its length. 0 is straight on from the parent segment, so a minimum
		// of about 0 stops the joint bending backwards. The child moves, and the joint by their shares of inverse mass. Indices out of range or zero lengths are skipped
		void SolveParticleHingeLimit(PhysicsParticle* particles, int32 count, int32 parent, int32 joint, int32 child, cr_vec3 unitHingeAxis, float minRadians, float maxRadians);

		// Each free particle lifted so its ball is on or above the floor height, its lift added to floorPush for ApplyParticleFloorFriction
		void SolveParticleFloor(PhysicsParticle* particles, int32 count, float floorHeight);

		// After the constraints of a substep of dt: a particle the floor lifted loses its downward speed and the upward speed the lift itself gave it (no bounce, and a particle that started
		// inside the floor, or that other constraints pressed into it, is not launched out of it), and, by Coulomb friction, up to floor.friction times the normal speed the floor took from it
		// of its sliding speed, stopping if it slides slower than floor.restingSpeed
		void ApplyParticleFloorFriction(PhysicsParticle* particles, int32 count, const ParticleFloor& floor, float dt);

		// Damps the motion of the particles over dt: their mean velocity by linearRate a second, and their velocities relative to it, the turning and flailing of the body, by relativeRate
		// a second (exponential decay). Rates of 0 or less damp nothing
		void DampParticleMotion(PhysicsParticle* particles, int32 count, float linearRate, float relativeRate, float dt);

		// Damps the motion of a group of the particles relative to one another over dt, by relativeRate a second (exponential decay), keeping the momentum of the group: a part of a body
		// that should move as one, such as a head on its neck, calmed without slowing the whole. group holds indices of particles; those out of range, and pinned particles, are skipped.
		// A rate of 0 or less, a dt of 0 or less, or fewer than two particles damp nothing
		void DampParticleGroupMotion(PhysicsParticle* particles, int32 count, const int32* group, int32 groupCount, float relativeRate, float dt);

		// The speed of the fastest free particle over the last substep of dt, metres a second, to tell when a body has come to rest. 0 for no particles or a dt of 0 or less
		[[nodiscard]] float GetMaxParticleSpeed(const PhysicsParticle* particles, int32 count, float dt);

		// Each free particle moving faster than maxSpeed over the substep dt slowed to maxSpeed, keeping its direction: a guard against constraints that fight putting energy into a body.
		// A maxSpeed or dt of 0 or less does nothing
		void ClampParticleSpeeds(PhysicsParticle* particles, int32 count, float maxSpeed, float dt);

		// ---- The velocity solve, after position-only projection. Run the position constraints as usual, then CarryParticleCorrections so their corrections move the particles without
		// changing their velocities, then some passes of the Solve...Velocities functions below. Each takes from a constraint in force only the velocity that would break it, by an
		// inelastic impulse shared by inverse masses, so no constraint can add kinetic energy: a body falls freely under gravity, and its joints and contacts can only stop motion

		// Each particle's previous position moved by as much as it moved since positionsBefore, its positions at the start of the constraint passes: the corrections of the passes give
		// it no velocity. positionsBefore holds count positions
		void CarryParticleCorrections(PhysicsParticle* particles, int32 count, const Vec3* positionsBefore);

		// Each link's particles lose their relative velocity along the line between them, so it neither stretches nor shrinks. Indices out of range, or pinned pairs, are skipped
		void SolveParticleLinkVelocities(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, float dt);

		// Each pair no further apart than its minDistance plus tolerance loses its relative velocity towards each other along the line between them
		void SolveParticleSeparationVelocities(PhysicsParticle* particles, int32 count, const ParticleSeparation* separations, int32 separationCount, float tolerance, float dt);

		// The free particles of the group made to move as one rigid body, keeping their linear and angular momentum: the motion that would bend the group is taken away.
		// group holds indices of particles; those out of range, and pinned particles, are skipped. Fewer than two free particles are left alone
		void SolveParticleRigidVelocities(PhysicsParticle* particles, int32 count, const int32* group, int32 groupCount, float dt);

		// The velocity part of SolveParticleConeLimit: if the child is at or past the edge of the cone, within toleranceRadians, the joint and child lose their relative velocity outward
		void SolveParticleConeLimitVelocity(PhysicsParticle* particles, int32 count, int32 joint, int32 child, cr_vec3 unitAxis, float maxRadians, float toleranceRadians, float dt);

		// The velocity part of SolveParticleHingeLimit: the joint and child lose their relative velocity along the hinge axis, and, if the angle is at or past either limit, within
		// toleranceRadians, their relative velocity that would bend it further
		void SolveParticleHingeLimitVelocity(PhysicsParticle* particles, int32 count, int32 parent, int32 joint, int32 child, cr_vec3 unitHingeAxis, float minRadians, float maxRadians, float toleranceRadians, float dt);

		// Each free particle touching the floor, its ball within tolerance of it, loses its downward velocity and, by Coulomb friction, up to floor.friction times that of its sliding
		void SolveParticleFloorVelocities(PhysicsParticle* particles, int32 count, const ParticleFloor& floor, float tolerance, float dt);

		// After the velocity passes: each free particle touching the floor, within tolerance, that is not rising and slides slower than floor.restingSpeed, stops
		void StopRestingParticles(PhysicsParticle* particles, int32 count, const ParticleFloor& floor, float tolerance, float dt);

		// The rotation that best turns the rest offsets onto the offsets, each pair weighted (null weights are all 1): the rotational part of their covariance, by the iteration of
		// Mueller, Bender, Chentanez and Macklin, "A Robust Method to Extract the Rotational Part of Deformations" (2016), started from guess, a rotation such as the last answer, which
		// makes it converge in a pass or two from frame to frame. Offsets are from the centroids, which the caller takes off. Column vectors, as RotationAboutAxis. Few or degenerate points keep guess
		[[nodiscard]] Matrix4x4 GetBestFitRotation(const Vec3* restOffsets, const Vec3* offsets, const float* weights, int32 count, cr_m4x4 guess, int32 iterations = 8);

		// A rigid shape, matched with a stiffness of 1 (Mueller, Heidelberger, Teschner and Gross, "Meshless Deformations Based on Shape Matching", 2005): the particles of indices are put
		// where the rest offsets, turned by the best fit rotation (GetBestFitRotation), put them about the weighted centre of the particles. With weights the masses of the particles it keeps
		// their linear and angular momentum, so it starts no spin of its own. Unlike links between every pair, it holds a shape whose points are nearly in a plane, as a pelvis and its hips,
		// rigid out of that plane too, and it never turns the shape inside out. The rest offsets are from the weighted centre of the rest shape. rotation is the guess on entry and the fit
		// on exit; scratch has room for shapeCount offsets. A pinned particle stays where it is. Fewer than two particles, an index out of range or a weight of 0 or less does nothing
		void SolveParticleRigidShape(PhysicsParticle* particles, int32 count, const int32* indices, const Vec3* restOffsets, const float* weights, int32 shapeCount, Matrix4x4& rotation, Vec3* scratch, int32 iterations = 3);

		// ---- Cloth: a sheet of particles on a grid, held by links of three kinds (MakeParticleGridLinks), pushed by the air on its triangles (ApplyParticleTriangleWind) and kept off solid
		// capsules, such as poles and beams, with friction (SolveParticleCapsules). A substep is: IntegrateParticles with gravity, ApplyParticleTriangleWind, some passes of SolveParticleLinks
		// for the structural and shear links, a pass of SolveParticleLinksSoft for the bend links, SolveParticleCapsules, SolveParticleFloor, then DampParticleMotion and ClampParticleSpeeds.
		// The particles of a grid of columns x rows are indexed row * columns + column

		// The kinds of link of a cloth grid
		enum class EParticleGridLinks : int32
		{
			Structural = 0, // Each particle to its neighbours along the row and the column: what the cloth will not stretch
			Shear = 1,      // Each particle to its diagonal neighbours both ways: what keeps a square cell square
			Bend = 2        // Each particle to the particle two along the row and the column: how stiffly it folds
		};

		// The number of links of the kind a grid of columns x rows has. 0 for a grid with fewer than two columns or rows, or an unknown kind
		[[nodiscard]] int32 GetParticleGridLinkCount(int32 columns, int32 rows, EParticleGridLinks kind);

		// Writes the links of the kind of the grid to links, their lengths the distances between the particles as they are now, which is the rest shape. Returns the number written,
		// GetParticleGridLinkCount, or fewer if capacity is smaller. Particles must have columns * rows elements
		int32 MakeParticleGridLinks(const PhysicsParticle* particles, int32 columns, int32 rows, EParticleGridLinks kind, ParticleLink* links, int32 capacity);

		// As SolveParticleLinks, but each link closes only stiffness, 0 to 1, of the gap to its length in a pass: a soft link, such as the bend links of a cloth that folds easily. A stiffness of 0 or less does nothing
		void SolveParticleLinksSoft(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, float stiffness);

		// A triangle of three particles, by index
		struct ParticleTriangle
		{
			int32 a = -1;
			int32 b = -1;
			int32 c = -1;
		};

		// Writes the two triangles of each cell of the grid, (column, row) (column + 1, row) (column, row + 1) and (column + 1, row) (column + 1, row + 1) (column, row + 1), so each has the normal
		// Cross(b - a, c - a), the cross product of the way along a row by the way down a column. Returns the number written, 2 (columns - 1) (rows - 1), or fewer if capacity is smaller
		int32 MakeParticleGridTriangles(int32 columns, int32 rows, ParticleTriangle* triangles, int32 capacity);

		// The normal of each particle, the unit of the sum of the area weighted normals, Cross(b - a, c - a), of the triangles it is in. A particle in no triangle, or in triangles of no area, gets fallback
		void GetParticleTriangleNormals(const PhysicsParticle* particles, int32 count, const ParticleTriangle* triangles, int32 triangleCount, Vec3* normals, cr_vec3 fallback);

		// The air on a sheet: kg/m^3, and the coefficients of the pressure across a triangle and of the drag along it
		struct AerodynamicSettings
		{
			float airDensity = 1.225f;   // Sea level
			float normalCoefficient = 1.0f;   // Of the force across the triangle, about 1 for a flat plate face on to the air
			float tangentCoefficient = 0.05f; // Of the skin drag of the air sliding along it
		};

		// Pushes the particles of a sheet by the air on its triangles, as an acceleration over the substep dt, after IntegrateParticles. The air of a triangle, w, is the mean of particleWinds at its
		// corners less its own velocity, the mean of its particles' over the last substep. The force is 0.5 rho A (Cn |w.n| (w.n) n + Ct |w_t| w_t), where n is its unit normal, A its area and w_t
		// the part of w along it, a third to each corner, divided by their masses. Face on to the air a sheet billows; edge on it is pushed only by the skin drag, so it flutters. Pinned particles,
		// triangles with an index out of range and those of no area are skipped. A dt of 0 or less does nothing
		void ApplyParticleTriangleWind(PhysicsParticle* particles, int32 count, const ParticleTriangle* triangles, int32 triangleCount, const Vec3* particleWinds, const AerodynamicSettings& air, float dt);

		// A solid capsule, the points within radius of the segment from a to b, such as a pole or a beam. a == b is a sphere
		struct ParticleCapsule
		{
			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float radius = 0;
		};

		// Each free particle whose ball is in a capsule is pushed out to its surface, away from its axis. The contact is inelastic: the particle keeps none of its speed into or out of the surface,
		// so a deep push launches nothing; and by Coulomb friction its sliding along the surface over the substep loses up to friction times the depth it was pushed and the speed into the surface
		// it lost, stopping if that is more. So a cloth wraps round a beam and rests on it rather than sliding off. A particle on the axis itself is left alone
		void SolveParticleCapsules(PhysicsParticle* particles, int32 count, const ParticleCapsule* capsules, int32 capsuleCount, float friction);

		// A wind that gusts: a steady wind of speed metres a second towards the yaw, anticlockwise from +x seen from above, made to rise and fall and veer by gustiness, 0 steady to 1 squally,
		// with turbulence, the curl noise of Maths::Particles::GetCurlNoise, which varies it from place to place and moment to moment so a cloth ripples rather than moving as a board
		struct GustingWind
		{
			float speed = 3.0f;
			Radians yaw{ 0 };
			float gustiness = 0.5f;          // 0 to 1: the gusts rise to (1 + gustiness) times the speed and fall to (1 - gustiness) times, over seconds, and veer by up to 12 degrees times it
			float turbulence = 0.25f;        // The size of the turbulence as a fraction of the speed, times (0.25 + gustiness)
			float turbulenceScale = 2.5f;    // 1/m, the spatial frequency of the turbulence
		};

		// The velocity of the wind at the point p at the time, seconds. Smooth in both. Never blows backwards: the gust factor is at least 0
		[[nodiscard]] Vec3 GetGustingWindVelocity(const GustingWind& wind, cr_vec3 p, float time);
	}

	// ---- Triangulation of a pattern piece: a simple polygon whose boundary is kept exactly, vertex for vertex, plus points inside it, as for the panels of a garment whose sewn edges must
	// be edges of triangles on both sides of the seam. Unlike TesselateByEarClip, straight runs of boundary vertices are kept, never dropped, so an edge subdivided into n segments stays n edges
	namespace Maths::Triangulation
	{
		// A triangle of three points, by index
		struct IndexTriangle
		{
			int32 a = -1;
			int32 b = -1;
			int32 c = -1;
		};

		// Twice the signed area of the ring, positive if it runs anticlockwise (x right, y up). 0 for fewer than three points
		[[nodiscard]] float GetPolygonSignedArea(const Vec2* ring, int32 count);

		// True if p is inside the ring, by the even-odd rule. A point on the boundary may be either
		[[nodiscard]] bool IsPointInPolygon(const Vec2* ring, int32 count, Vec2 p);

		// The distance from p to the nearest point of the boundary of the closed ring. FLT_MAX for fewer than two points
		[[nodiscard]] float GetDistanceToPolygonBoundary(const Vec2* ring, int32 count, Vec2 p);

		// Writes the points of a triangular lattice of the spacing that are inside the ring and at least margin from its boundary, row by row from the bottom. Returns the number written,
		// at most capacity. A triangular lattice gives near equilateral triangles; a margin of about half the spacing keeps the triangles at the boundary well shaped. A spacing of 0 or less writes nothing
		int32 MakePolygonInteriorLattice(const Vec2* ring, int32 count, float spacing, float margin, Vec2* points, int32 capacity);

		// The most triangles TriangulatePolygon writes for boundaryCount boundary points and interiorCount interior points: boundaryCount - 2 + 2 interiorCount
		[[nodiscard]] int32 GetPolygonTriangleCapacity(int32 boundaryCount, int32 interiorCount);

		// Triangulates the simple polygon whose boundary is points[0] ... points[boundaryCount - 1], in order, either way round, and the points after it, points[boundaryCount] ... points[pointCount - 1],
		// which should be inside it, by ear clipping the boundary, inserting the inner points and flipping the edges to a constrained Delaunay triangulation. Each boundary edge, (i, i + 1) and
		// (boundaryCount - 1, 0), is an edge of exactly one triangle, so a run of collinear boundary points is kept and two pieces whose edges have as many points can be sewn without T junctions.
		// The triangles run anticlockwise (positive GetPolygonSignedArea of their corners), and every boundary point is used. An inner point that is outside the polygon, on its boundary or on top of
		// another point is left out: usedPoints, if not null, has pointCount elements and gets true for each point that is a corner of a triangle. Returns the number of triangles written.
		// Throws if there are fewer than three boundary points, the boundary is not simple (no ear can be found) or capacity is less than GetPolygonTriangleCapacity
		int32 TriangulatePolygon(const Vec2* points, int32 boundaryCount, int32 pointCount, IndexTriangle* triangles, int32 capacity, bool* usedPoints = nullptr);

		// Two triangles share an edge from p to q, one with its apex c, the other with its apex d, on the other side. Given the length of the edge and the distances of the apexes from p and q,
		// the distance between the apexes when the pair is unfolded flat: the rest length of a bend link across the edge of a cloth, whose rest shape is flat. 0 for an edge of no length
		[[nodiscard]] float GetUnfoldedApexDistance(float edge, float pc, float qc, float pd, float qd);
	}

	// ---- Triangle mesh collision for particles: a still mesh, such as the posed body of a doll under a garment, that cloth particles are kept outside of. Its triangles are found
	// through a hashed grid built once, and each particle keeps the few triangles nearest it (FindContacts, once a step), which every substep solves against (Solve), so a step costs a
	// grid search per particle and a substep a handful of closest point tests. Outside is found from the normals at the closest point: the face normal inside a triangle, else the
	// normals of its corners, welded and smoothed over the triangles round them, so a particle a little under the surface is pushed out along the outward normal, never further in.
	// Which way the triangles run does not matter: the mesh is turned so its normals face out, by the sign of the volume it encloses
	namespace Maths::Physics
	{
		struct ParticleMeshSettings
		{
			float clearance = 0;          // How far off the surface the particle centres are kept: their radius if 0 or less
			float insideDepth = 0.015f;   // How far under the surface a particle is still found and pushed out. Deeper ones are left to coarser colliders inside the mesh, such as capsules
			float cellSize = 0;           // Of the grid, metres. 0 or less picks twice the mean edge length of the triangles kept, within 2 cm to 25 cm
			float weldDistance = 0.0001f; // Corners closer than this are one corner for the normals, as across the UV seams of a skinned mesh
			bool isCulled = false;        // If true triangles whose bounds miss the box cullMin to cullMax grown by cullMargin are dropped
			Vec3 cullMin{ 0, 0, 0 };
			Vec3 cullMax{ 0, 0, 0 };
			float cullMargin = 0.1f;
			bool buildSdf = true;         // If false, only the SDF grid metadata and collider triangles are prepared (e.g. for a GPU SDF build)
			float sdfBandDepth = 0.0f;    // Optional minimum inside depth covered by the SDF narrow band (e.g. MESH_PROJECT_DEPTH for GPU project-out); 0 uses max(clearance, insideDepth)
		};

		struct ParticleMeshStats
		{
			int32 vertices = 0;       // Welded corners of the triangles kept
			int32 triangles = 0;      // Kept, after culling and dropping degenerate ones and those with indices out of range
			int32 cells = 0;          // Of the grid with a triangle in them
			int32 cellEntries = 0;    // Triangles over all cells
			float cellSize = 0;
			int32 contacts = 0;       // Particles the last Solve or ProjectOut pushed
		};

		// Read-only view of the narrow-band 3D SDF built by IParticleMeshCollider (x fastest, then y, then z)
		struct ParticleMeshSdfView
		{
			const float* voxels = nullptr;
			Vec3 origin{ 0, 0, 0 };
			float step = 0.0f;
			float invStep = 0.0f;
			float band = 0.0f;
			float validLimit = 0.0f;
			float maxQuery = 0.0f;
			float clearance = 0.0f;
			float insideDepth = 0.0f;
			int32 nx = 0;
			int32 ny = 0;
			int32 nz = 0;
		};

		// One kept collider triangle with pre-resolved welded corner normals, 16-byte aligned (128 bytes) for GPU SDF rasterization
		struct ParticleMeshSdfTriangle
		{
			Vec3 a; float radius;
			Vec3 b; float pad0;
			Vec3 c; float pad1;
			Vec3 faceNormal; float pad2;
			Vec3 centre; float pad3;
			Vec3 n0; float pad4;
			Vec3 n1; float pad5;
			Vec3 n2; float pad6;
		};
		static_assert(sizeof(ParticleMeshSdfTriangle) == 128, "ParticleMeshSdfTriangle must match SdfColliderTri in HLSL");

		enum { PARTICLE_MESH_CANDIDATES = 4 };

		ROCOCO_INTERFACE IParticleMeshCollider
		{
			// Copies the triangles, indices into vertices, and builds the normals and the grid. Replaces any mesh it had. No triangles clears it
			virtual void SetMesh(const Vec3* vertices, int32 vertexCount, const Triangulation::IndexTriangle* triangles, int32 triangleCount, const ParticleMeshSettings& settings) = 0;
			virtual void Clear() = 0;
			[[nodiscard]] virtual bool IsEmpty() const = 0;
			virtual void GetStats(OUT ParticleMeshStats& stats) const = 0;

			// Each particle remembers the PARTICLE_MESH_CANDIDATES triangles nearest it, of those within its reach (the clearance, or its radius) or the insideDepth, the larger, plus margin, the
			// furthest it may move before the next call. Call once a step, before its substeps
			virtual void FindContacts(const PhysicsParticle* particles, int32 count) = 0;
			virtual void SetContactMargin(float margin) = 0;

			// Each free particle within reach outside its remembered triangles, or under them by no more than insideDepth, is pushed out to reach off the surface. The contact is inelastic,
			// with Coulomb friction, as SolveParticleCapsules. Particles beyond the count of the last FindContacts are left alone
			virtual void Solve(PhysicsParticle* particles, int32 count, float friction) = 0;

			// One shot, before a simulation starts: each free particle within reach outside the mesh, or under it by no more than searchDepth, is moved out to reach off the surface, at rest.
			// For a garment placed round a body, so nothing starts inside the skin. Searches more of the grid than FindContacts, so slower. Returns the particles moved
			virtual int32 ProjectOut(PhysicsParticle* particles, int32 count, float searchDepth) = 0;

			// The chords of a cloth: its triangles are flat, so where the mesh under them is convex (a shoulder, a collarbone, the base of the neck) an edge or a triangle of the cloth can
			// cut into the skin while its particles are all outside. The middles of the edges, edgeCount pairs of particle indices in edges, and the centroids of the clothTriangles are
			// kept off the mesh as particles are. A middle within reach outside the mesh, or under it by no more than the insideDepth, moves the free particles it is the middle of out
			// along the outward normal, by inverse masses, until it is reach off the surface, and takes from them their share of the speed of the middle into the surface, with Coulomb
			// friction, as Solve. Deeper middles are left alone. Run it after Solve, on the last substeps of a step is enough. Either list may be null
			virtual void SolveChords(PhysicsParticle* particles, int32 count, const int32* edges, int32 edgeCount, const ParticleTriangle* clothTriangles, int32 clothTriangleCount, float friction) = 0;

			// As ProjectOut, for the middles of the edges and the centroids of the clothTriangles: each within reach outside the mesh, or under it by no more than searchDepth, moves the free
			// particles it is the middle of out until it is reach off the surface. The previous positions move with them, so no speed is added. Returns the middles moved
			virtual int32 ProjectOutChords(PhysicsParticle* particles, int32 count, const int32* edges, int32 edgeCount, const ParticleTriangle* clothTriangles, int32 clothTriangleCount, float searchDepth) = 0;

			// Returns true and fills view if the collider has a populated narrow-band 3D SDF
			[[nodiscard]] virtual bool GetSdfView(OUT ParticleMeshSdfView& view) const = 0;

			// Returns true and fills meta (voxels = nullptr) if the collider has valid SDF grid parameters, even when buildSdf was false
			[[nodiscard]] virtual bool GetSdfMeta(OUT ParticleMeshSdfView& meta) const = 0;

			// Builds the CPU narrow-band 3D SDF on demand if SetMesh was called with buildSdf = false
			virtual void BuildSdf() = 0;

			// Copies the kept collider triangles with welded corner normals for GPU SDF building. Pass dst = nullptr to query the count
			[[nodiscard]] virtual int32 CopySdfTriangles(OUT ParticleMeshSdfTriangle* dst, int32 maxCount) const = 0;
		};

		ROCOCO_INTERFACE IParticleMeshColliderSupervisor : IParticleMeshCollider
		{
			virtual void Free() = 0;
		};

		[[nodiscard]] IParticleMeshColliderSupervisor* CreateParticleMeshCollider();

		// The point of the triangle abc nearest p (Ericson, Real-Time Collision Detection 5.1.5), and its barycentric weights of a, b and c
		[[nodiscard]] Vec3 GetClosestPointOnTriangle(cr_vec3 p, cr_vec3 a, cr_vec3 b, cr_vec3 c, OUT Vec3& weights);
	}

	namespace Maths::Smoothing
	{
		// The exponential moving average of a stream of samples: previous moved towards sample by 1 - exp(-dt / timeConstant). A time constant of 0 or less, or a first sample (isFirst), gives the sample.
		// After timeConstant seconds the average has moved 63% of the way to a steady sample, after twice it 86%
		[[nodiscard]] float GetExponentialAverage(float previous, float sample, float dt, float timeConstant, bool isFirst);

		// The fraction of the gap to a goal that closes in dt seconds when it closes exponentially at rate per second: 1 - exp(-rate dt). A rate of 0 or less, or not finite, is instant (1).
		// A dt of 0 or less, or not finite, closes nothing (0). GetExponentialAverage is this with a rate of 1 / timeConstant
		[[nodiscard]] float GetEaseFraction(float rate, float dt);

		// value moved towards goal by GetEaseFraction(rate, dt), landing on the goal once within 1e-4 of it
		[[nodiscard]] float EaseTowards(float value, float goal, float rate, float dt);
	}

	namespace Maths
	{
		// Axis-aligned bounds and enclosed volume of a triangle mesh, measured in the mesh's own units (metres for dolls).
		// Volume is computed by the divergence theorem (signed tetrahedron volumes relative to the mesh's bounding-box centre),
		// taking the absolute value so either triangle winding gives a positive volume.
		// If the welded mesh has open boundary loops, each closed boundary loop is capped by a fan from its centroid so openings
		// do not heavily bias the volume; capVolume records the signed contribution of those caps before abs.
		struct TriangleMeshMetrics
		{
			Vec3 minBounds{ 0, 0, 0 };
			Vec3 maxBounds{ 0, 0, 0 };
			double volume = 0.0;          // Enclosed volume in cubic units (m^3 for metre meshes), non-negative
			double capVolume = 0.0;       // Signed contribution of boundary-loop caps before abs
			int32 triangleCount = 0;      // Valid in-range triangles measured
			int32 openBoundaryEdges = 0;  // Unmatched directed edges after welding vertices within weldDistance
			int32 cappedLoops = 0;        // Closed boundary loops capped by a centroid fan
		};

		// Measures the bounds and enclosed volume of a triangle mesh.
		// vertices[0..vertexCount-1] are positions; triangles[0..triangleCount-1] index into vertices.
		// weldDistance > 0 welds coincident vertices across UV or submodel seams before detecting open boundary edges.
		// Returns false if there are no valid triangles.
		[[nodiscard]] bool MeasureTriangleMesh(const Vec3* vertices, int32 vertexCount, const Triangulation::IndexTriangle* triangles, int32 triangleCount, OUT TriangleMeshMetrics& metrics, float weldDistance = 0.0002f);
	}

	void ExpandZoneToContain(GuiRect& rect, const Vec2i& p);
	void ExpandZoneToContain(GuiRectf& rect, const Vec2& p);
}

#include <rococo.maths.i32.h>

#endif // ROCOCO_MATHS_H