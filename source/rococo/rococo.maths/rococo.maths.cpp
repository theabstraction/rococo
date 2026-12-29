#include <rococo.SI.h>
#include <rococo.api.h>
#include <rococo.maths.h>
#include <rococo.renderer.types.h>
#include <rococo.strings.h>

#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include <DirectXMath.h>
#else
#define _XM_NO_INTRINSICS_
# pragma clang diagnostic push
# pragma clang diagnostic ignored "-Wdefaulted-function-deleted"
# include <third-party/rococo.DirectXMath.h>
# pragma clang diagnostic pop
# undef _XM_NO_INTRINSICS_
#endif

using namespace Rococo::Strings;

namespace Rococo
{
   float Determinant(const Matrix4x4& m)
   {
      using namespace DirectX;

      XMMATRIX xm = XMLoadFloat4x4(m);
      XMVECTOR xdet = XMMatrixDeterminant(xm);
      return XMVectorGetX(xdet);
   }

   Vec4 operator * (float scale, const Vec4& v)
   {
	   return Vec4{ v.x * scale, v.y * scale, v.z * scale, v.w };
   }

   Matrix4x4 RotateDirectionToNegZ(cr_vec3 direction)
   {
	   float Dy = direction.y;
	   float Dx = direction.x;

	   float DS = sqrtf(Sq(Dx) + Sq(Dy));

	   Matrix4x4 rotZ;

	   if (DS < 0.0003f)
	   {
		   rotZ = Matrix4x4::Identity();
	   }
	   else
	   {
		   float sT = Dy / DS;
		   float cT = Dx / DS;
		   // Rotate direction onto y axis
		   rotZ =
		   {
			   { sT, -cT,     0,       0 },
			   { cT,  sT,     0,       0 },
			   { 0,    0,     1,       0 },
			   { 0,    0,     0,       1 }
		   };
	   }

	   float cP = direction.z;
	   float sP = sqrtf(1 - Sq(cP));

	   Matrix4x4 rotX
	   {
		   {  1,   0,   0,  0 },
		   {  0,  -cP,  sP,  0 },
		   {  0,  -sP,  -cP,  0 },
		   {  0,   0,   0,  1 }
	   };

	   return rotX * rotZ;
   }

   void XMVectorToVec4(DirectX::XMVECTOR xv, Vec4& v)
   {
	   using namespace DirectX;

      v.x = XMVectorGetX(xv);
      v.y = XMVectorGetY(xv);
      v.z = XMVectorGetZ(xv);
      v.w = XMVectorGetW(xv);
   }

   void XMMatrixToM4x4(DirectX::XMMATRIX xm, Matrix4x4& m)
   {
      XMVectorToVec4(xm.r[0], m.row0);
      XMVectorToVec4(xm.r[1], m.row1);
      XMVectorToVec4(xm.r[2], m.row2);
      XMVectorToVec4(xm.r[3], m.row3);
   }

   void Matrix4x4::FromQuat(const Quat& quat, Matrix4x4& m)
   {
      using namespace DirectX;
      XMVECTOR q = XMLoadFloat4(quat);
      XMMATRIX xm = XMMatrixRotationQuaternion(q);
      XMMatrixToM4x4(xm, m);
   }

   bool GetTriangleHeight(const Triangle& t, cr_vec2 P, float& result)
   {
	   // Triangle is in a plane (P - A).N = 0 where A is a point in plane, N is normal and P is any other point in plane
	   // Expands to P.N = A.N: 
	   // Px.Nx + Py.Ny + Pz.Nz = A.N
	   // Pz = [A.N - (Px.Nx + Py.Ny)] / Nz

	   Vec3 N = Cross(t.B - t.A, t.C - t.B);

	   if (fabs(N.z) <= 0.001f) return false;

	   result = (Dot(t.A, N) - (P.x * N.x + P.y * N.y)) / N.z;
	   return true;
   }

   void Matrix4x4::GetRollYawPitchMatrix(Radians roll, Radians yaw, Radians pitch, OUT Matrix4x4& rotationMatrix)
   {
	   using namespace DirectX;
	   XMMATRIX m = DirectX::XMMatrixRotationRollPitchYaw(pitch, yaw, roll);
	   XMMatrixToM4x4(m, rotationMatrix);
   }

   void Matrix4x4::GetRotationQuat(const Matrix4x4& m, Quat& quat)
   {
      using namespace DirectX;
      XMMATRIX xm = XMLoadFloat4x4(m);
      XMVECTOR q = XMQuaternionRotationMatrix(xm);
      XMStoreFloat4(quat, q);
   }

   Matrix4x4 Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Radians x, Radians y, Radians z)
   {
      // RotateRHAnticlockwiseY rotates anticlockwise looking along +Y, which is the reverse of the right hand rule about +Y, so the Y angle is negated
      return RotateRHAnticlockwiseZ(z) * RotateRHAnticlockwiseY(-y) * RotateRHAnticlockwiseX(x);
   }

   void Matrix4x4::FromQuatAndThenTranspose(const Quat& quat, Matrix4x4& m)
   {
      using namespace DirectX;

      XMVECTOR q;
      q = XMLoadFloat4(quat);
      XMMATRIX xm = XMMatrixRotationQuaternion(q);
      XMMATRIX xmt = XMMatrixTranspose(xm);
      XMMatrixToM4x4(xmt, m);
   }

   void GetIsometricTransforms(Matrix4x4& worldMatrix, Matrix4x4& inverseWorldMatrixProj, Matrix4x4& worldMatrixAndProj, float scale, float aspectRatio, cr_vec3 centre, Degrees phi, Degrees viewTheta, Metres cameraHeight)
   {
      using namespace DirectX;

      Matrix4x4 Rx = Matrix4x4::RotateRHAnticlockwiseX(phi);
      Matrix4x4 Rz = Matrix4x4::RotateRHAnticlockwiseZ(viewTheta);
      Matrix4x4 centreToOrigin = Matrix4x4::Translate(-1.0f * centre);
      Matrix4x4 Sxyz = Matrix4x4::Scale(scale * aspectRatio, scale, -scale);

      Matrix4x4 verticalShift = Matrix4x4::Translate(Vec3{ 0, 0, cameraHeight });

      worldMatrix = verticalShift * Sxyz * Rx * Rz * centreToOrigin;

      XMMATRIX xortho = XMMatrixOrthographicLH(2.0f, 2.0f, 0.0f, 1000.0f);
      XMMatrixTranspose(xortho);

      Matrix4x4 ortho;
      XMStoreFloat4x4(ortho, xortho);

      worldMatrixAndProj = ortho * worldMatrix;

      inverseWorldMatrixProj = InvertMatrix(worldMatrixAndProj);
   }

   LineClassify ClassifyPtAgainstPlane(Vec2 a, Vec2 b, Vec2 p)
   {
	   Vec2 ab = b - a;
	   Vec2 ap = p - a;

	   float f = Cross(ab, ap);
	   if (f > 0)
	   {
		   return LineClassify_Left;
	   }
	   else if (f < 0)
	   {
		   return LineClassify_Right;
	   }
	   else
	   {
		   return LineClassify_OnLine;
	   }
   }

   Vec3 Triangle::EdgeCrossProduct() const
   {
	   return Cross(B - A, C - A);
   }

   void TransposeMatrix(const Matrix4x4& matrix, Matrix4x4& transposeOfMatrix)
   {
      using namespace DirectX;
      XMMATRIX t = XMLoadFloat4x4((DirectX::XMFLOAT4X4*) &matrix);
      XMStoreFloat4x4((DirectX::XMFLOAT4X4*) &transposeOfMatrix, XMMatrixTranspose(t));
   }

   AABB2d::AABB2d():
	   left(1.0e37f), bottom(1.0e37f), right(-1.0e37f), top(-1.0e37f)
   {
   }

   void AABB2d::Empty()
   {
	   *this = AABB2d();
   }

   bool AABB2d::HoldsPoint(cr_vec2 p) const
   {
	   return p.x >= left && p.x <= right && p.y >= bottom && p.y <= top;
   }

   Vec2 AABB2d::Centre() const
   {
	   return 0.5f * Vec2{ right + left, top + bottom };
   }

   Vec2 AABB2d::Span() const
   {
	   return { right - left, top - bottom };
   }

   AABB2d& AABB2d::operator << (cr_vec2 p)
   {
	   left = min(left, p.x);
	   right = max(right, p.x);
	   bottom = min(bottom, p.y);
	   top = max(top, p.y);
	   return *this;
   }

   AABB::AABB():
	   minXYZ{ 1.0e37f, 1.0e37f, 1.0e37f },
	   maxXYZ{ -1.0e37f, -1.0e37f,-1.0e37f }
   {

   }
  
   void AABB::Empty()
   {
	   *this = AABB();
   }

   AABB& AABB::operator << (cr_vec3 p)
   {
	   minXYZ.x = min(p.x, minXYZ.x);
	   minXYZ.y = min(p.y, minXYZ.y);
	   minXYZ.z = min(p.z, minXYZ.z);

	   maxXYZ.x = max(p.x, maxXYZ.x);
	   maxXYZ.y = max(p.y, maxXYZ.y);
	   maxXYZ.z = max(p.z, maxXYZ.z);

	   return *this;
   }

   bool AABB::HoldsPoint(cr_vec3 p) const
   {
	   if (p.x >= minXYZ.x && p.x <= maxXYZ.x && p.y >= minXYZ.y && p.y <= maxXYZ.y && p.z > minXYZ.z && p.z < maxXYZ.z)
	   {
		   return true;
	   }

	   return false;
   }

   bool AABB::Intersects(const AABB& other) const
   {
	   if (other.maxXYZ.z > maxXYZ.z && other.minXYZ.z > maxXYZ.z)
	   {
		   return false;
	   }

	   if (other.maxXYZ.z < minXYZ.z && other.minXYZ.z < minXYZ.z)
	   {
		   return false;
	   }

	   if (other.maxXYZ.x > maxXYZ.x && other.minXYZ.x > maxXYZ.x)
	   {
		   return false;
	   }

	   if (other.maxXYZ.x < minXYZ.x && other.minXYZ.x < minXYZ.x)
	   {
		   return false;
	   }

	   if (other.maxXYZ.y > maxXYZ.y && other.minXYZ.y > maxXYZ.y)
	   {
		   return false;
	   }

	   if (other.maxXYZ.y < minXYZ.y && other.minXYZ.y < minXYZ.y)
	   {
		   return false;
	   }

	   return true;
   }

   Vec3 AABB::Centre() const
   {
	   return 0.5f * (minXYZ + maxXYZ);
   }

   void AABB::GetBox(BoundingBox& box) const
   {
	   box.bottom.nw = { minXYZ.x, maxXYZ.y, minXYZ.z };
	   box.bottom.ne = { maxXYZ.x, maxXYZ.y, minXYZ.z };
	   box.bottom.se = { maxXYZ.x, minXYZ.y, minXYZ.z };
	   box.bottom.sw = { minXYZ.x, minXYZ.y, minXYZ.z };
	   box.top.nw = { minXYZ.x, maxXYZ.y, maxXYZ.z };
	   box.top.ne = { maxXYZ.x, maxXYZ.y, maxXYZ.z };
	   box.top.se = { maxXYZ.x, minXYZ.y, maxXYZ.z };
	   box.top.sw = { minXYZ.x, minXYZ.y, maxXYZ.z };
   }

   Vec3 AABB::Span() const
   {
	   return maxXYZ - minXYZ;
   }

   AABB AABB::RotateBounds(const Matrix4x4& m) const
   {
		BoundingBox box;
		GetBox(box);

		Vec3 corners[8];
		TransformPositions(box.First(), 8, m, corners);

		AABB newBounds;
		for (auto& v : corners)
		{
			newBounds << v;
		}

		return newBounds;
   }

   void InvertMatrix(const Matrix4x4& matrix, Matrix4x4& inverseMatrix)
   {
      using namespace DirectX;
      XMMATRIX m = XMLoadFloat4x4((DirectX::XMFLOAT4X4*) &matrix);
      XMVECTOR det;
      XMMATRIX im = XMMatrixInverse(&det, m);
      XMStoreFloat4x4((DirectX::XMFLOAT4X4*) &inverseMatrix, im);
   }

   void Multiply(Matrix4x4& product, const Matrix4x4& Ra, const Matrix4x4& Rb)
   {
      using namespace DirectX;
      auto XRa = XMLoadFloat4x4(Ra);
      auto XRb = XMLoadFloat4x4(Rb);
      auto XRaRb = XMMatrixMultiply(XRa, XRb);

      XMStoreFloat4x4(product, XRaRb);
   }

   Quat InterpolateRotations(cr_quat a, cr_quat b, float t)
   {
      using namespace DirectX;

      XMVECTOR A = XMLoadFloat4(a);
      XMVECTOR B = XMLoadFloat4(b);

      auto p = DirectX::XMQuaternionSlerp(A, B, t);

      return Quat(Vec3{ XMVectorGetX(p), XMVectorGetY(p), XMVectorGetZ(p) },XMVectorGetW(p));
   }

   Vec4 operator * (const Vec4& v, const Matrix4x4& R)
   {
      using namespace DirectX;
      auto XR = XMLoadFloat4x4(R);
      auto XV = XMLoadFloat4(v);

      auto vprimed = XMVector4Transform(XV, XR);

      Vec4 u;
      XMStoreFloat4(u, vprimed);
      return u;
   }
}



namespace // globals
{
	using namespace Rococo;

	const Matrix4x4 const_identity4x4
	{
		{ 1, 0, 0, 0 },
		{ 0, 1, 0, 0 },
		{ 0, 0, 1, 0 },
		{ 0, 0, 0, 1 }
	};

	const Matrix4x4 const_null4x4
	{
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 }
	};
}

namespace Rococo
{
	Matrix4x4 Matrix4x4::GetRHProjectionMatrix(Degrees fov, float32 aspectRatio, float near, float far)
	{
		if (fov < 0.001f || fov > 179.0f)                Throw(0, "Field-of-view out of sane range. Range: 0.001 <= fov <= 179.");
		if (aspectRatio < 0.01f || aspectRatio > 100.0f) Throw(0, "Aspect ratio outside of sane range. Range 0.01 <= AR <= 100.");
		if (near <= 0 || near > 100000.0f)               Throw(0, "Near plane outside of sane range. Range: 0 < near < 100000");
		if (far <= near || far > 100000.0f)              Throw(0, "Far plane outside of sane range. Range: near < far <= 100000");

		float32 tanhalffov = tanf(fov.ToRadians() / 2.0f);

		/*
		The camera sits at the origin looking down, therefore only  -far < z < -near is visible
		Thus z is negative to be visible.
		To stop x and y flipping directions in screen space, their quotient has to be positive
		So the w divide has to be positive. To make divide positive with -ve z, we need to multiply z by -1
		So we have matrix
		(A  0  0  0)
		(0  B  0  0)
		(0  0  C  D)
		(0  0 -1  0)
		When z - -far, proj(z) = proj(-far) = 1, thus (C.-far + D) / (-1)(-far) = 1, or D - C.far = far
		When z = -near, proj(z) = proj(-near) = 0, thus D = C.near
		// Thus C.near - C.far = far, and thus C = far / (near-far)
		With D = (far.near) / (near -far)
		// Note that near < far, thus C and D are negative

		      < -ve x
			<    |
		  <theta |
		<------- | ---------------> -ve Z
		  <      |
		    <    |
			  < +ve x

			     *---- near
				 

				 In the diagram above theta is half the field-of-view, and tan theta is opposite over adjacent. The adjacent is fixed by the caller as 'near', and theta is also fixed,
				 hence the span of the x-axis, the opposite, is determined by theta and near. Thus our camera x-span is generally not -1 to +1. 
				 Our projection matrix needs to scale the xspan during the w divide so that the final x-coordinate is in normalized screen space [-1,-1]. This is achieved by dividing the x co-ordinate by tan theta. 
		*/

		float32 A = 1.0f / tanhalffov;
		float32 B = A * aspectRatio;
		float32 D = (far * near) / (near - far);
		float32 C = far / (near - far);
		
		return Matrix4x4
		{
		   { A,	  0,  0,   0 },
		   { 0,   B,  0,   0 },
		   { 0,   0,  C,   D },
		   { 0,   0, -1,   0 }
		};
	}

	void ExpandZoneToContain(GuiRect& rect, const Vec2i& p)
	{
		if (p.x < rect.left) rect.left = p.x;
		if (p.x > rect.right) rect.right = p.x;
		if (p.y < rect.top) rect.top = p.y;
		if (p.y > rect.bottom) rect.bottom = p.y;
	}

	void ExpandZoneToContain(GuiRectf& rect, const Vec2& p)
	{
		if (p.x < rect.left) rect.left = p.x;
		if (p.x > rect.right) rect.right = p.x;
		if (p.y < rect.top) rect.top = p.y;
		if (p.y > rect.bottom) rect.bottom = p.y;
	}

	Vec2  GetIntersect(Vec2 A, Vec2 D, Vec2 B, Vec2 E)
	{
		// Given line P(t) = A + Dt and line Q(u) = B + Eu
		// Find point common to both lines

		// Px = Ax + Dx.t
		// Py = Ay + Dy.y

		// Px = Bx + Ex.u
		// Py = By + Ey.u

		// Ax + Dxt = Bx + Exu
		// Ay + Dyt = By + Eyu

		// AxDy + DxDyt = BxDy + ExuDy
		// AyDx + DxDyt = DxBy + EyuDx

		// AxDy - AyDx = BxDy - DxBy + (ExDy - EyDx)u

		// (AxDy - AyDx -  BxDy + DxBy) / (ExDy - EyDx) = u
		// (Ax - Bx).Dy + (By - Ay).Dx /  (ExDy - EyDx) = u

		float denominator = E.x * D.y - E.y * D.x;

		if (denominator == 0.0f)
		{
			Throw(0, "Degenerate args in GetIntersect(...)");
		}

		float numerator = (A.x - B.x) * D.y + (B.y - A.y) * D.x;

		float u = numerator / denominator;

		return B + E * u;
	}

	const Matrix2x2 Matrix2x2::Identity()
	{
		return Matrix2x2{ {1,0}, {0,1} };
	}

	const Matrix2x2 Matrix2x2::Null()
	{
		return Matrix2x2{ {0,0}, {0,0} };
	}

	const Matrix2x2 Matrix2x2::RotateAnticlockwise(Radians phi)
	{
		float sina = sinf(phi);
		float cosa = cosf(phi);
		return Matrix2x2{ { cosa, -sina }, { sina, cosa } };
	}

	const Matrix4x4& Matrix4x4::Identity()
	{
		return const_identity4x4;
	}

	const Matrix4x4& Matrix4x4::Null()
	{
		return const_null4x4;
	}

	Matrix4x4 Matrix4x4::Translate(cr_vec3 v)
	{
		return Matrix4x4{
			{1.0f, 0,      0,   v.x},
			{0,    1.0f,   0,   v.y },
			{0,    0,   1.0f,   v.z },
			{0,    0,      0,  1.0f }
		};
	}

	Matrix4x4 Matrix4x4::Scale(float Sx, float Sy, float Sz)
	{
		return Matrix4x4{
			{ Sx,    0,    0,     0},
			{ 0,    Sy,    0,     0},
			{ 0,     0,   Sz,     0},
			{ 0,     0,    0,  1.0f}
		};
	}

	Matrix4x4 Matrix4x4::RotateRHAnticlockwiseX(Radians phi)
	{
		float s = Sin(phi);
		float c = Cos(phi);

		return Matrix4x4{
			{ 1.0f, 0,     0,    0 },
			{ 0,    c,    -s,    0 },
			{ 0,    s,     c,    0 },
			{ 0,    0,     0,  1.0f }
		};
	}

	Matrix4x4 Matrix4x4::RotateRHAnticlockwiseY(Radians theta)
	{
		float s = Sin(theta);
		float c = Cos(theta);

		return Matrix4x4{
			{ c,   0,     -s,        0 },
			{ 0, 1.0f,     0,        0 },
			{ s,    0,     c,        0 },
			{ 0,    0,     0,     1.0f }
		};
	}

	Matrix4x4 Matrix4x4::RotateRHAnticlockwiseZ(Radians theta)
	{
		float s = Sin(theta);
		float c = Cos(theta);

		return Matrix4x4{
			{ c,   -s,     0,        0 },
			{ s,    c,     0,        0 },
			{ 0,    0,     1.0f,     0 },
			{ 0,    0,     0,     1.0f }
		};
	}

	Vec3 Matrix4x4::GetForwardDirection() const
	{
		// M.north gives direction of target

		/*
		( row0 ) ( 0 )     ( row0.y )
		( row1 ) ( 1 ) =   ( row1.y )
		( row2 ) ( 0 )     ( row2.y )
		( row3 ) ( 0 )	   (   0    )
		*/

		return{ row0.y, row1.y, row2.y };
	}

	Vec3 Matrix4x4::GetWorldToCameraForwardDirection() const
	{
		// If F is the forward vector, and W maps forward to z = -1 (for RH camera targetting -ve z)
	// Then W.F = (0 0 -1). Since W is a rotation matrix, the transpose - T - is the inverse.
	// We thus have T.W.F = T(0 0 -1) giving F = T.(0 0 -1)
	// This gives the final column of T = {-Fx -Fy Fz }. Transposing and we grab from the first row of M

		return { -row2.x, -row2.y, -row2.z }; // Flipped sign dont know why - eek
	}

	Vec3 Matrix4x4::GetRightDirection() const
	{
		// M.north gives direction of target

		/*
		( row0 ) ( 1 )     ( row0.x )
		( row1 ) ( 0 ) =   ( row1.x )
		( row2 ) ( 0 )     ( row2.x )
		( row3 ) ( 0 )	   (   0    )
		*/

		return{ row0.x, row1.x, row2.x };
	}

	Vec3 Matrix4x4::GetUpDirection() const
	{
		// M.north gives direction of target

		/*
		( row0 ) ( 0 )     ( row0.z )
		( row1 ) ( 0 ) =   ( row1.z )
		( row2 ) ( 1 )     ( row2.z )
		( row3 ) ( 0 )	   (   0    )
		*/

		return{ row0.z, row1.z, row2.z };
	}

	Radians GetHeadingOfVector(float DX, float DY)
	{
		if (DX == 0 && DY == 0) return 0.0_degrees;
		float f = DY / (Square(DX) + Square(DY));
		f = min(1.0f, max(-1.0f, f));

		float theta = acosf(f);

		if (DX < 0)
		{
			return Radians{ theta };
		}
		else
		{
			return Radians{ (360.0_degrees).ToRadians() - theta };
		}
	}

	void TransformPositions(const Vec3* vertices, size_t nElements, cr_m4x4 transform, Vec3* transformedVertices)
	{
		for (size_t i = 0; i < nElements; ++i)
		{
			cr_vec3 v = vertices[i];
			Vec3& tv = transformedVertices[i];
			tv.x = transform.row0.x * v.x + transform.row0.y * v.y + transform.row0.z * v.z + transform.row0.w;
			tv.y = transform.row1.x * v.x + transform.row1.y * v.y + transform.row1.z * v.z + transform.row1.w;
			tv.z = transform.row2.x * v.x + transform.row2.y * v.y + transform.row2.z * v.z + transform.row2.w;
		}
	}

	void TransformDirections(const Vec3* vertices, size_t nElements, cr_m4x4 transform, Vec3* transformedVertices)
	{
		for (size_t i = 0; i < nElements; ++i)
		{
			cr_vec3 v = vertices[i];
			Vec3& tv = transformedVertices[i];
			tv.x = transform.row0.x * v.x + transform.row0.y * v.y + transform.row0.z * v.z;
			tv.y = transform.row1.x * v.x + transform.row1.y * v.y + transform.row1.z * v.z;
			tv.z = transform.row2.x * v.x + transform.row2.y * v.y + transform.row2.z * v.z;
		}
	}

	Vec3 TransformDirection(cr_m4x4 m, cr_vec3 v)
	{
		return Vec3
		{
			m.row0.x * v.x + m.row0.y * v.y + m.row0.z * v.z,
			m.row1.x * v.x + m.row1.y * v.y + m.row1.z * v.z,
			m.row2.x * v.x + m.row2.y * v.y + m.row2.z * v.z
		};
	}

	Vec3 TransformPosition(cr_m4x4 m, cr_vec3 v)
	{
		return Vec3
		{
			m.row0.x * v.x + m.row0.y * v.y + m.row0.z * v.z + m.row0.w,
			m.row1.x * v.x + m.row1.y * v.y + m.row1.z * v.z + m.row1.w,
			m.row2.x * v.x + m.row2.y * v.y + m.row2.z * v.z + m.row2.w
		};
	}

	void TransformDirection(cr_m4x4 m, cr_vec3 v, Vec3& np)
	{
		np = TransformDirection(m, v);
	}

	void TransformPosition(cr_m4x4 m, cr_vec3 v, Vec3& tp)
	{
		tp = TransformPosition(m, v);
	}

#ifdef _WIN32

	Matrix4x4 InvertMatrix(const Matrix4x4& matrix)
	{
#ifdef _DEBUG
		if (isnan(matrix.row3.w))
		{
			Throw(0, "Bad input matrix");
		}
#endif
		Matrix4x4 invMatrix;
		InvertMatrix(matrix, invMatrix);
#ifdef _DEBUG
		if (isnan(invMatrix.row3.w))
		{
			Throw(0, "Could not invert matrix");
		}
#endif
		return invMatrix;
	}

	Matrix4x4 TransposeMatrix(const Matrix4x4& matrix)
	{
		Matrix4x4 tMatrix;
		TransposeMatrix(matrix, tMatrix);
		return tMatrix;
	}

#else
	Matrix4x4 InvertMatrix(const Matrix4x4& matrix)
	{
		Throw(0, "InvertMatrix is not implemented on this platform");
	}
#endif

	float Dot(const Vec4& a, const Vec4& b)
	{
		return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	}

	Matrix4x4 operator * (const Matrix4x4& a, const Matrix4x4& b)
	{
		Matrix4x4 result;
		Multiply(result, a, b);
		return result;
	}

	Vec4 operator * (const Matrix4x4& R, const Vec4& v)
	{
		return Vec4{
			Dot(R.row0, v),
			Dot(R.row1, v),
			Dot(R.row2, v),
			Dot(R.row3, v),
		};
	}

	bool TryGetRealRoots(float& x0, float& x1, float a /* x^2 */, float b /* x */, float c)
	{
		// Solve quadratic equation ax^2 + bx + c = 0 using formula
		// x =  -b/2a (+-) sqrt( b^2 - 4ac)/2a

		if (a == 0.0f)
		{
			if (b == 0.0f)
			{
				x0 = x1 = 0.0f;
				return false;
			}
			// Degenerate case -> One root
			x0 = x1 = -c / b;
			return true;
		}
		else
		{
			float d = b * b - 4.0f * a * c;
			if (d < 0)
			{
				// Complex roots
				x0 = x1 = 0.0f;
				return false;
			}

			float e = -0.5f * b;
			float f = sqrtf(d);

			x0 = e + 0.5f * f;
			x1 = e - 0.5f * f;

			float ooa = 1.0f / a;
			x0 *= ooa;
			x1 *= ooa;

			return true;
		}
	}

	bool TryGetIntersectionLineAndSphere(float& t0, float& t1, cr_vec3 start, cr_vec3 end, const Sphere& sphere)
	{
		// P(t) = start + (end - start).t for every point on the line containing start and end = a + (b-a).t
		// if P is on sphere, then (P - centre).(P - centre) = R^2
		// Thus at intersect
		// ((a-centre) + (b-a).t).(a-centre + (b-a).t) = R^2
		// (b-a).(b-a).t^2 + 2(a-centre)*(b-a)t + (a-centre)*(a-centre) - R^2 = 0
		// Yielding two intersect points, the roots of the quadratic

		Vec3 atoc = start - sphere.centre;

		if (TryGetRealRoots(t0, t1, LengthSq(end - start), 2.0f * atoc * (end - start), LengthSq(atoc) - sphere.radius * sphere.radius))
		{
			if (t0 > t1)
			{
				// Swap to 
				swap(t0, t1);
			}

			return true;
		}
		else
		{
			return false;
		}
	}

	void ThrowNumericException(cstr format)
	{
		struct : IException
		{
			char msg[256];

			cstr Message() const override { return msg; }
			int32 ErrorCode() const override { return 0; }
			Debugging::IStackFrameEnumerator* StackFrames() override { return nullptr; }
		} ex;

		SafeFormat(ex.msg, sizeof(ex.msg), "%s", format);

		OS::TripDebugger();

		throw ex;
	}

	// Return normalized vector. In the event of a null vector, an exception is thrown
	Vec3 Normalize(cr_vec3 v)
	{
		const float epsilon = 10e-18f;
		float l = LengthSq(v);
		if (l <= epsilon)
		{
			ThrowNumericException("Vec3 Normalize(cr_vec3 v) failed: the argument was a null vecctor");
		}

		float f = 1.0f / sqrtf(l);
		return v * f;
	}

	namespace
	{
		// The test NormalizeOr and TryNormalize share: true if a vector of square length lengthSq is longer than minLength and finite. A NaN fails both comparisons, an infinite square length the second
		FORCE_INLINE bool HasDirection(float lengthSq, float minLength)
		{
			return lengthSq > minLength * minLength && lengthSq <= FLT_MAX;
		}
	}

	Vec3 NormalizeOr(cr_vec3 v, cr_vec3 fallback, float minLength)
	{
		float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
		if (HasDirection(lengthSq, minLength))
		{
			float k = 1.0f / sqrtf(lengthSq);
			return Vec3{ v.x * k, v.y * k, v.z * k };
		}
		return fallback;
	}

	Vec2 NormalizeOr(Vec2 v, Vec2 fallback, float minLength)
	{
		float lengthSq = v.x * v.x + v.y * v.y;
		if (HasDirection(lengthSq, minLength))
		{
			float k = 1.0f / sqrtf(lengthSq);
			return Vec2{ v.x * k, v.y * k };
		}
		return fallback;
	}

	bool TryNormalize(cr_vec3 v, Vec3& nv, float minLength)
	{
		float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
		if (!HasDirection(lengthSq, minLength))
		{
			return false;
		}

		float k = 1.0f / sqrtf(lengthSq);
		nv = Vec3{ v.x * k, v.y * k, v.z * k };
		return true;
	}

	bool TryNormalize(cr_vec3 v, Vec3& nv)
	{
		return TryNormalize(v, nv, NORMALIZE_MIN_LENGTH);
	}

	bool TryNormalize(cr_quat q, Quat& nq)
	{
		const float epsilon = 1.0e-12f;
		float lengthSq = q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
		if (!(lengthSq > epsilon))
		{
			return false;
		}

		float f = 1.0f / sqrtf(lengthSq);
		nq = Quat(Vec3{ q.v.x * f, q.v.y * f, q.v.z * f }, q.s * f);
		return true;
	}

	uint16 FloatToUnorm16(float value)
	{
		float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
		return (uint16)(clamped * 65535.0f + 0.5f);
	}

	float Length(cr_vec3 v)
	{
		float l2 = LengthSq(v);
		return sqrtf(l2);
	}

	// Returns elevation at which to fire projectile to hit a target. Returns negative if no sensible value
	// If the target cannot be made accurate to factor less than than the largestError value, then the query is not sensible
	Radians ComputeWeaponElevation(cr_vec3 origin, cr_vec3 target, float projectileSpeed, Degrees maxElevation, Gravity g, Metres largestError)
	{
		if (projectileSpeed <= 0 || maxElevation <= 5.0f)
		{
			return Radians{ -1.0f };
		}

		// Cap to something sensible
		if (maxElevation > 85.0f)
		{
			maxElevation = 85.0_degrees;
		}

		float S = Length(target - origin);

		const float pointBlank = 0.5f;

		if (S < pointBlank)
		{
			// At point blank, assume we hit target whatever elevation
			return Radians{ 0.0f };
		}

		float Z = target.z - origin.z;

		// Vz vertical component of projectile velocity is speed.sin(theta), where theta is angle of elevation
		// Vs horizontal component of projectile velocity is speed.cos(theta)

		// flight time t = S / Vs
		// In t change of height of projectile is Dh = Vz.t + 0.5gt^2
		// Target Dh is Z

		// 0.5g t ^ 2 + Vz.t - Z = 0..................(1)
		// t = S/Vs...................................(2)

		// 0.5gS^2/(speed^2.cos^2(theta)) + speed.sin(theta).S / (speed.cos(theta)) - DZ = 0....(3)

		// Let a = 0.5gS^2/speed^2

		// a / cos^2(theta) + S.tan(theta) = Z

		float maxTheta{ maxElevation * 3.14159f / 180.0f };
		float minTheta{ 0.0f };
		float deltaTheta = (maxTheta - minTheta) * 0.05f; // This gives 20 estimates

		float a = 0.5f * g * Square(S) / Square(projectileSpeed);

		float bestTheta = minTheta;
		float bestError = 1.0e30f;

		for (float theta = minTheta; theta < maxTheta; theta += deltaTheta)
		{
			float z = a / Square(cosf(theta)) + S * tanf(theta);

			float error = fabsf(z - Z);

			if (error < bestError)
			{
				bestTheta = theta;
				bestError = error;
			}
		}

		if (largestError > bestError)
		{
			return Radians{ bestTheta };
		}
		else
		{
			return Radians{ -1.0f };
		}
	}

	Vec2i TopCentre(const GuiRect& rect)
	{
		return Vec2i{ (rect.left + rect.right) >> 1, rect.top };
	}

	bool IsPointInRect(Vec2i p, const GuiRect& rect)
	{
		return (p.x > rect.left && p.x < rect.right && p.y > rect.top && p.y < rect.bottom);
	}

	bool IsPointInRect(Vec2 p, const GuiRectf& clipRect)
	{
		if (p.x > clipRect.left && p.x < clipRect.right && p.y > clipRect.top && p.y < clipRect.bottom)
		{
			return true;
		}
		else
		{
			return false;
		}
	}

	bool Triangle2d::IsInternal(Vec2 p) const
	{
		float Fa = Cross(B - A, p - B);
		float Fb = Cross(C - B, p - C);
		float Fc = Cross(A - C, p - A);

		if (Fa < 0 && Fb < 0 && Fc < 0)
		{
			return true;
		}

		return false;
	}

	bool Triangle2d::IsInternalOrOnEdge(Vec2 p) const
	{
		float Fa = Cross(B - A, p - B);
		float Fb = Cross(C - B, p - C);
		float Fc = Cross(A - C, p - A);

		if (Fa <= 0 && Fb <= 0 && Fc <= 0)
		{
			return true;
		}

		return false;
	}

	size_t Triangle2d::CountInternalPoints(const Vec2* points, size_t nPoints)
	{
		size_t count = 0;
		for (size_t i = 0; i < nPoints; ++i)
		{
			auto p = points[i];
			if (IsInternal(p))
			{
				count++;
			}
		}

		return count;
	}

	bool IsOdd(int32 i)
	{
		return (i % 2) == 1;
	}

	bool DoesLineIntersectRing(Vec2 origin, Vec2 normal, IRingManipulator<Vec2>& ring)
	{
		IntersectCounts counts = { 0 };
		for (size_t i = 0; i < ring.ElementCount(); ++i)
		{
			Vec2 q0 = ring[i];
			Vec2 q1 = ring[i + 1];

			if (q0 != origin)
			{
				auto count = CountLineIntersects(origin, normal, q0, q1);
				counts.forwardCount += count.forwardCount;
				counts.backwardCount += count.backwardCount;
				counts.edgeCases += count.edgeCases;
				counts.coincidence += count.coincidence;
			}
		}

		return counts.forwardCount + counts.coincidence > 0;
	}

	bool IsClockwiseSequential(IRing<Vec2>& ring)
	{
		Vec2 p0 = ring[0];
		Vec2 p1 = ring[1];

		Vec2 centre = (p0 + p1) * 0.5f;
		Vec2 dp = p1 - p0;

		Vec2 normal = { dp.y, -dp.x };

		// Count the number of times that normal crosses the perimeter
		int32 forwardCount = 0;
		for (size_t i = 1; i < ring.ElementCount(); ++i)
		{
			Vec2 q0 = ring[i];
			Vec2 q1 = ring[i + 1];

			Vec2 other_normal = { q1.y - q0.y, q0.x - q1.x };

			float dot = Dot(normal, other_normal);

			float t, u;
			if (GetLineIntersect(q0, q1, centre, centre + normal, t, u))
			{
				if (u > 0)
				{
					if (dot > 0)
					{
						// entering edge
						if (t >= 0 && t < 1)
						{
							forwardCount--;
						}
					}
					else if (dot == 0)
					{
						// Normal runs along edge
					}
					else
					{
						// leaving edge
						if (t > 0 && t <= 1)
						{
							forwardCount++;
						}
					}
				}
			}
		}

		return forwardCount > 0;
	}

	void TesselateByEarClip(I2dMeshBuilder& builder, IRingManipulator<Vec2>& ring)
	{
		if (ring.ElementCount() < 3)
		{
			Throw(0, "Cannot tesselate ring with fewer than 3 elements");
		}

		// Algorithm assumes ring is enumerated clockwise
		// If it is not clockwise the algorithm will throw the exception at the end of the function

		// Enumerate vertices looking for an angle < 180 degrees (i.e convex angles). Cross product positive

		size_t i = 0;
		while (i < ring.ElementCount() && ring.ElementCount() >= 3)
		{
			Triangle2d t{ ring[i], ring[i + 1], ring[i + 2] };

			Vec2 ab = t.B - t.A;
			Vec2 bc = t.C - t.B;

			float k = Cross(ab, bc);
			if (k == 0)
			{
				// abc is a straight line, hence b is redundant
				ring.Erase(i + 1);
				i = 0;
				continue;
			}
			else if (k < 0) // clockwise, we have an ear
			{
				// If we have an ear, we can eliminate B providing the triangle does not intersect any internal points

				size_t firstTestVertex = i + 3;
				size_t lastTestVertex = firstTestVertex + ring.ElementCount() - 3;

				bool hasInternalPoint = false;
				for (size_t j = firstTestVertex; j < lastTestVertex; ++j)
				{
					Vec2 p = ring[j];

					if (t.IsInternalOrOnEdge(p))
					{
						// Skip ear, there was an internal point
						hasInternalPoint = true;
						break;
					}
				}

				if (!hasInternalPoint)
				{
					builder.Append(t);
					ring.Erase(i + 1);
					i = 0;
					continue;
				}
			}


			i++;
		}
	}

	void ComputeBoneQuatFromAngles(Quat& quat, const BoneAngles& angles)
	{
		DirectX::XMVECTOR q = DirectX::XMQuaternionRotationRollPitchYaw(
			-angles.tilt.ToRadians(),
			-angles.roll.ToRadians(),
			-angles.facing.ToRadians()
		);
		DirectX::XMStoreFloat4(quat, q);
	}
}

namespace Rococo::FPS
{
	void SetWorldToCameraTransformToFPSRHMapSystem(Matrix4x4& worldToCameraTransform, const FPSAngles& cameraOrientation, cr_vec3 cameraPosition)
	{
		/*

		(Ax  Bx  Cx)(1)       (Ax)
		(Ay  By  Cy)(0)   ->  (Ay)
		(Az  Bz  Cz)(0)       (Az)

		(Ax  Bx  Cx)(0)       (Bx)
		(Ay  By  Cy)(1)   ->  (By)
		(Az  Bz  Cz)(0)       (Bz)

		(Ax  Bx  Cx)(0)       (Cx)
		(Ay  By  Cy)(0)   ->  (Cy)
		(Az  Bz  Cz)(1)       (Cz)

		Now, if ABC is the model matrix,
		Then ABC transforms i to A, j to B and k to C

		In an untransformed state (1 0 0) is right
		(0 1 0) is forward
		(0 0 1) is up

		So A gives the right vector, B gives the forward vector, and C is the up vector

		// In the camera
		*/

		// With the identity world matrix, the camera is facing up, and x is to the right, and up is to the south
		// If a rotation to 0 elevation faces the camera forward with up vertical and x still to the right
		// We rotate the camera 90 degrees clockwise around the x-axis to point it so.
		// If the camera is viewing a particle at point P in the world, we can transform the point P into camera space
		// by rotating it 90 degress anticlockwise around the x-axis

		float cameraToWorldElevation = 90.0f - cameraOrientation.elevation;
		float worldToCameraElevation = -cameraToWorldElevation;

		// The heading gives us compass direction with 0 = North and 90 = East
		// Heading is thus clockwise when positive, but our rotation matrix has anticlockwise for positive angles
		// So switch signs

		Matrix4x4 Rz = Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ cameraOrientation.heading });
		Matrix4x4 Rx = Matrix4x4::RotateRHAnticlockwiseX(Degrees{ worldToCameraElevation });

		Matrix4x4 T = Matrix4x4::Translate(-cameraPosition);

		// Lean is not yet implemented
		worldToCameraTransform = Rx * Rz * T;

		float detW = Determinant(worldToCameraTransform);
		if (detW < 0.9f || detW > 1.1f)
		{
			Throw(0, "Bad world-to-camera determinant: %f", detW);
		}
	}
}

namespace Rococo::Rays
{
	bool TryGetIntersectWithZPlaneAtRay(float planeZ, float minZcomponentOfDir, const Ray& ray, OUT Vec2& target)
	{
		if (ray.dir.z >= minZcomponentOfDir)
		{
			target = { 0,0 };
			return false;
		}

		// The eye cast a ray down and along the view direction where P(t) = A + B.t, A = eye and B = dir
		// This gives z(t) = A.z + B.z.t. We want t such that z(t) = z0 (where z0 is the floor elevation);
		// z0 = Az + Bz.t. t = (z0 - Az) / Bz

		float t = (planeZ - ray.eye.z) / ray.dir.z;

		Vec3 targetCandidate = ray.eye + ray.dir * t;

		OUT target = AsVec2(targetCandidate);

		return true;
	}

	bool TryGet3DRayIntersectWithScreen(const Ray& worldRay, cr_m4x4 worldToCameraTransform, cr_m4x4 projectionTransform, Vec2i screenSpan, OUT Vec2i& screenDeltaFromTopLeft)
	{
		Matrix4x4 worldToScreenTransform;
		Multiply(OUT worldToScreenTransform, projectionTransform, worldToCameraTransform);

		Ray cameraSpaceRay;
		TransformPosition(worldToScreenTransform, worldRay.eye, OUT cameraSpaceRay.eye);
		TransformDirection(worldToScreenTransform, worldRay.dir, OUT cameraSpaceRay.dir);

		// We have transformed the line into projection space. This gives z(t) = eye + dir.t
		// We want t such that z(t) = 0
		// 0 = eye.z + dir.z.t
		// t = -eye.z / dir.z

		constexpr float MIN_CAMERASPACE_Z_ELEVATION = 0.001f;

		if (fabsf(cameraSpaceRay.dir.z) < MIN_CAMERASPACE_Z_ELEVATION)
		{
			return false;
		}

		if (cameraSpaceRay.dir.z > 0)
		{
			// The ray is directed away from the camera, so no intersection
			return false;
		}

		// We are only interested in rays ahead of the camera directed through the camera
		if (cameraSpaceRay.eye.z <= 0)
		{
			return false;
		}

		float t = -cameraSpaceRay.eye.z / cameraSpaceRay.dir.z;
		Vec3 intersectPoint = cameraSpaceRay.eye + cameraSpaceRay.dir * t;

		if (fabsf(intersectPoint.x) > 1.0f)
		{
			// Offscreen
			return false;
		}

		if (fabsf(intersectPoint.y) > 1.0f)
		{
			// Offscreen
			return false;
		}

		Vec2 bottomLeftCoordinates = (AsVec2(intersectPoint) + Vec2{ 1.0f, 1.0f }) * 0.5f; // This transforms the domain from [-1,+1] to [0,1] ine ach component
		screenDeltaFromTopLeft = { (int) (screenSpan.x * bottomLeftCoordinates.x), (int) (screenSpan.y * (1.0f - bottomLeftCoordinates.y)) };
		return true;
	}
}

namespace Rococo::Maths::AmbientOcclusion
{
	// The van der Corput radical inverse in base 2: the bits of i mirrored about the binary point. It spreads 0, 1, 2... evenly over [0,1), each new value falling in the largest gap
	static float RadicalInverseBase2(uint32 i)
	{
		i = (i << 16u) | (i >> 16u);
		i = ((i & 0x55555555u) << 1u) | ((i & 0xAAAAAAAAu) >> 1u);
		i = ((i & 0x33333333u) << 2u) | ((i & 0xCCCCCCCCu) >> 2u);
		i = ((i & 0x0F0F0F0Fu) << 4u) | ((i & 0xF0F0F0F0u) >> 4u);
		i = ((i & 0x00FF00FFu) << 8u) | ((i & 0xFF00FF00u) >> 8u);
		return (float)i * 2.3283064365386963e-10f; // 1 / 2^32
	}

	void GenerateHemisphereKernel(Vec4* samples, uint32 nSamples)
	{
		if (samples == nullptr)
		{
			Throw(0, "%s: samples was null", __ROCOCO_FUNCTION__);
		}

		if (nSamples == 0 || nSamples > MAX_KERNEL_SAMPLES)
		{
			Throw(0, "%s: nSamples was %u. It must be from 1 to %u", __ROCOCO_FUNCTION__, nSamples, (uint32) MAX_KERNEL_SAMPLES);
		}

		// The angle between successive samples about the normal. Successive multiples of the golden angle never line up, so the directions spread evenly for any count
		constexpr float GOLDEN_ANGLE = 2.39996323f;

		// The fraction of the hemisphere's projected disc the samples use. 0.9 keeps cos(elevation from the normal) >= sqrt(0.1), about 17 degrees above the tangent plane,
		// so samples on a flat surface do not dip under it from depth precision and occlude the surface itself
		constexpr float DISC_FRACTION = 0.9f;

		constexpr float NEAREST_FRACTION = 0.1f;

		float halfStep = 0.5f / (float)nSamples;

		for (uint32 i = 0; i < nSamples; i++)
		{
			// Cosine weighted elevation, taken from the radical inverse so that it does not correlate with the length, which rises with i
			float u = DISC_FRACTION * (RadicalInverseBase2(i) + halfStep);
			if (u > DISC_FRACTION) u = DISC_FRACTION;

			float sinTheta = sqrtf(u);
			float cosTheta = sqrtf(1.0f - u);

			float phi = GOLDEN_ANGLE * (float)i;

			float t = (float)(i + 1) / (float)nSamples;
			float scale = NEAREST_FRACTION + (1.0f - NEAREST_FRACTION) * t * t;

			samples[i] = Vec4{ sinTheta * cosf(phi) * scale, sinTheta * sinf(phi) * scale, cosTheta * scale, 0.0f };
		}
	}

	Vec2i GetTargetSpan(Vec2i screenSpan, int32 downscale)
	{
		if (downscale < 1)
		{
			Throw(0, "%s: downscale was %d. It must be 1 or more", __ROCOCO_FUNCTION__, downscale);
		}

		if (screenSpan.x <= 0 || screenSpan.y <= 0)
		{
			return Vec2i{ 0, 0 };
		}

		return Vec2i{ (screenSpan.x + downscale - 1) / downscale, (screenSpan.y + downscale - 1) / downscale };
	}

	Vec2 GetTexelSize(Vec2i targetSpan)
	{
		if (targetSpan.x <= 0 || targetSpan.y <= 0)
		{
			return Vec2{ 0, 0 };
		}

		return Vec2{ 1.0f / (float)targetSpan.x, 1.0f / (float)targetSpan.y };
	}

	Vec2i GetRepresentativePixel(Vec2i aoTexel, Vec2i gSpan, int32 downscale)
	{
		if (downscale < 1)
		{
			Throw(0, "%s: downscale was %d. It must be 1 or more", __ROCOCO_FUNCTION__, downscale);
		}

		if (gSpan.x <= 0 || gSpan.y <= 0)
		{
			return Vec2i{ 0, 0 };
		}

		int32 x = aoTexel.x * downscale + downscale / 2;
		int32 y = aoTexel.y * downscale + downscale / 2;
		return Vec2i{ clamp(x, 0, gSpan.x - 1), clamp(y, 0, gSpan.y - 1) };
	}

	Vec2i GetNearestTapTexel(Vec2 gPosition, Vec2i gSpan, int32 downscale)
	{
		Vec2i tapSpan = GetTargetSpan(gSpan, downscale); // Throws if downscale < 1
		if (tapSpan.x <= 0 || tapSpan.y <= 0)
		{
			return Vec2i{ 0, 0 };
		}

		// The representative of texel t is centred at t * downscale + downscale / 2 + 0.5, so the nearest texel to x is floor((x - downscale / 2 - 0.5) / downscale + 0.5)
		float scale = (float)downscale;
		float offset = ((float)(downscale / 2) + 0.5f) / scale - 0.5f;

		float tx = clamp(floorf(gPosition.x / scale - offset), 0.0f, (float)(tapSpan.x - 1));
		float ty = clamp(floorf(gPosition.y / scale - offset), 0.0f, (float)(tapSpan.y - 1));
		return Vec2i{ (int32)tx, (int32)ty };
	}

	float GetTapBias(float bias, float slopeBiasScale, float depthChange, float tapScale, float relativeError, float sampleDepth)
	{
		return bias + slopeBiasScale * depthChange * tapScale + relativeError * sampleDepth;
	}

	void GenerateRotationTile(Vec2* rotations, uint32 nRotations)
	{
		if (rotations == nullptr)
		{
			Throw(0, "%s: rotations was null", __ROCOCO_FUNCTION__);
		}

		if (nRotations != ROTATION_TILE_SIZE)
		{
			Throw(0, "%s: nRotations was %u. It must be %u", __ROCOCO_FUNCTION__, nRotations, (uint32) ROTATION_TILE_SIZE);
		}

		// The sector of each cell, row by row. Found by a search for the permutation of 0-15 that maximises the smallest difference between wrapped neighbours,
		// diagonals included: at least 3 sectors along edges and 2 along diagonals. A quarter turn along edges is possible only with 1 sector along diagonals
		static const uint8 sectorOfCell[ROTATION_TILE_SIZE] =
		{
			 2,  5, 13, 10,
			 8, 15,  7,  0,
			11,  4, 12,  3,
			14,  9,  1,  6
		};

		constexpr float TWO_PI = 6.28318530718f;

		for (uint32 i = 0; i < ROTATION_TILE_SIZE; i++)
		{
			float angle = TWO_PI * ((float)sectorOfCell[i] + 0.5f) / (float)ROTATION_TILE_SIZE;
			rotations[i] = Vec2{ cosf(angle), sinf(angle) };
		}
	}

	float GetPlaneWeight(const Vec3& centrePos, const Vec3& centreFaceNormal, float centreDepth, const Vec3& samplePos, float relativeTolerance)
	{
		constexpr float MIN_TOLERANCE = 1.0e-6f;
		constexpr float MIN_DEPTH = 1.0e-4f;

		float tolerance = max(relativeTolerance, MIN_TOLERANCE) * max(centreDepth, MIN_DEPTH);
		float d = Dot(samplePos - centrePos, centreFaceNormal) / tolerance;
		float d2 = d * d;

		// exp(-80) is below anything a weight sum can use, and the test also turns NaN into 0
		if (!(d2 < 80.0f))
		{
			return 0.0f;
		}

		return expf(-d2);
	}

	float GetNormalWeight(const Vec3& centreNormal, const Vec3& sampleNormal, float power)
	{
		if (power <= 0.0f)
		{
			return 1.0f;
		}

		float c = Dot(centreNormal, sampleNormal);
		if (!(c > 0.0f))
		{
			return 0.0f;
		}

		return powf(min(c, 1.0f), power);
	}

	static float SignNotZero(float v)
	{
		return v >= 0.0f ? 1.0f : -1.0f;
	}

	Vec2 EncodeOctahedral(const Vec3& unitVector)
	{
		float l1 = fabsf(unitVector.x) + fabsf(unitVector.y) + fabsf(unitVector.z);
		if (!(l1 > 0.0f))
		{
			return Vec2{ 0.0f, 0.0f };
		}

		float x = unitVector.x / l1;
		float y = unitVector.y / l1;

		if (unitVector.z < 0.0f)
		{
			// Fold the lower half of the octahedron over the upper half, into the corners of the square
			float foldedX = (1.0f - fabsf(y)) * SignNotZero(x);
			float foldedY = (1.0f - fabsf(x)) * SignNotZero(y);
			x = foldedX;
			y = foldedY;
		}

		return Vec2{ x, y };
	}

	Vec3 DecodeOctahedral(Vec2 code)
	{
		float x = code.x;
		float y = code.y;
		float z = 1.0f - fabsf(x) - fabsf(y);

		if (z < 0.0f)
		{
			float unfoldedX = (1.0f - fabsf(y)) * SignNotZero(x);
			float unfoldedY = (1.0f - fabsf(x)) * SignNotZero(y);
			x = unfoldedX;
			y = unfoldedY;
		}

		// |x| + |y| + |z| == 1 here, so the length is at least 1/sqrt(3) and the division is safe
		float invLength = 1.0f / sqrtf(x * x + y * y + z * z);
		return Vec3{ x * invLength, y * invLength, z * invLength };
	}

	bool TryGetDepthRayBasis(const Matrix4x4& worldToScreen, DepthRayBasis& basis)
	{
		basis = DepthRayBasis{ {0,0,0}, {0,0,0}, {0,0,0}, {0,0,0} };

		// Rows x, y and w of the matrix map a world point W to (clip.x, clip.y, clip.w) = A * W + t. A point at NDC (u, v) and linear depth d has clip (u.d, v.d, d), so
		// W = A^-1 * (-t) + d * (u * A^-1 e0 + v * A^-1 e1 + A^-1 e2), which is the basis
		const Vec4& r0 = worldToScreen.row0;
		const Vec4& r1 = worldToScreen.row1;
		const Vec4& r3 = worldToScreen.row3;

		float a00 = r0.x, a01 = r0.y, a02 = r0.z;
		float a10 = r1.x, a11 = r1.y, a12 = r1.z;
		float a20 = r3.x, a21 = r3.y, a22 = r3.z;

		// Cofactors of A
		float c00 = a11 * a22 - a12 * a21;
		float c01 = a12 * a20 - a10 * a22;
		float c02 = a10 * a21 - a11 * a20;
		float c10 = a02 * a21 - a01 * a22;
		float c11 = a00 * a22 - a02 * a20;
		float c12 = a01 * a20 - a00 * a21;
		float c20 = a01 * a12 - a02 * a11;
		float c21 = a02 * a10 - a00 * a12;
		float c22 = a00 * a11 - a01 * a10;

		float det = a00 * c00 + a01 * c01 + a02 * c02;

		// Relative to the scale of the rows, so the test does not depend on the units of the world
		float scale = (fabsf(a00) + fabsf(a01) + fabsf(a02)) * (fabsf(a10) + fabsf(a11) + fabsf(a12)) * (fabsf(a20) + fabsf(a21) + fabsf(a22));
		if (!(fabsf(det) > 1.0e-6f * scale))
		{
			return false;
		}

		float invDet = 1.0f / det;

		// A^-1 is the transposed cofactor matrix over the determinant. Column j of A^-1 is (c0j, c1j, c2j) / det
		Vec3 col0{ c00 * invDet, c01 * invDet, c02 * invDet };
		Vec3 col1{ c10 * invDet, c11 * invDet, c12 * invDet };
		Vec3 col2{ c20 * invDet, c21 * invDet, c22 * invDet };

		basis.dx = col0;
		basis.dy = col1;
		basis.centre = col2;

		float tx = -r0.w, ty = -r1.w, tw = -r3.w;
		basis.origin = Vec3
		{
			col0.x * tx + col1.x * ty + col2.x * tw,
			col0.y * tx + col1.y * ty + col2.y * tw,
			col0.z * tx + col1.z * ty + col2.z * tw
		};

		return true;
	}
}

namespace Rococo::Maths::PostProcess
{
	float ToneMapACESFitted(float x)
	{
		// !(x > 0) is also true for NaN
		if (!(x > 0.0f))
		{
			return 0.0f;
		}

		// Above this the fit is within a hair of its limit, 2.51 / 2.43 > 1, so it saturates. It also keeps x * x finite
		if (x > 1.0e6f)
		{
			return 1.0f;
		}

		constexpr float a = 2.51f;
		constexpr float b = 0.03f;
		constexpr float c = 2.43f;
		constexpr float d = 0.59f;
		constexpr float e = 0.14f;

		float y = (x * (a * x + b)) / (x * (c * x + d) + e);
		return y < 1.0f ? y : 1.0f;
	}

	float GetBloomThresholdFactor(float brightness, float threshold, float softKnee)
	{
		if (!(brightness > 0.0f))
		{
			return 0.0f;
		}

		if (!(threshold > 0.0f))
		{
			threshold = 0.0f;
		}

		softKnee = softKnee < 0.0f ? 0.0f : (softKnee > 1.0f ? 1.0f : softKnee);

		float knee = threshold * softKnee;

		float soft = brightness - threshold + knee;
		soft = soft < 0.0f ? 0.0f : (soft > 2.0f * knee ? 2.0f * knee : soft);
		soft = soft * soft / (4.0f * knee + 1.0e-5f);

		float hard = brightness - threshold;
		float kept = soft > hard ? soft : hard;

		float factor = kept / (brightness > 1.0e-5f ? brightness : 1.0e-5f);
		return factor < 0.0f ? 0.0f : (factor > 1.0f ? 1.0f : factor);
	}

	float GetLuma(const Vec3& colour)
	{
		return 0.2126f * colour.x + 0.7152f * colour.y + 0.0722f * colour.z;
	}

	float GetKarisWeight(const Vec3& colour)
	{
		float luma = GetLuma(colour);
		return 1.0f / (1.0f + (luma > 0.0f ? luma : 0.0f));
	}

	Vec3 GetKarisAverage(const Vec3* samples, uint32 nSamples)
	{
		if (samples == nullptr)
		{
			Throw(0, "%s: samples was null", __ROCOCO_FUNCTION__);
		}

		if (nSamples == 0)
		{
			Throw(0, "%s: nSamples was 0", __ROCOCO_FUNCTION__);
		}

		Vec3 sum{ 0, 0, 0 };
		float weightSum = 0.0f;

		for (uint32 i = 0; i < nSamples; i++)
		{
			float w = GetKarisWeight(samples[i]);
			sum.x += w * samples[i].x;
			sum.y += w * samples[i].y;
			sum.z += w * samples[i].z;
			weightSum += w;
		}

		// Each weight is in (0, 1], so weightSum > 0
		return Vec3{ sum.x / weightSum, sum.y / weightSum, sum.z / weightSum };
	}

	uint32 GetBloomMipSpans(Vec2i screenSpan, uint32 requestedMips, Vec2i* spans, uint32 capacity)
	{
		if (spans == nullptr && capacity != 0)
		{
			Throw(0, "%s: spans was null", __ROCOCO_FUNCTION__);
		}

		if (screenSpan.x <= 0 || screenSpan.y <= 0)
		{
			return 0;
		}

		uint32 maxMips = requestedMips;
		if (maxMips > capacity) maxMips = capacity;
		if (maxMips > (uint32)MAX_BLOOM_MIPS) maxMips = (uint32)MAX_BLOOM_MIPS;

		Vec2i previous = screenSpan;
		uint32 n = 0;

		while (n < maxMips)
		{
			int32 shorter = previous.x < previous.y ? previous.x : previous.y;
			if (shorter < 2)
			{
				break;
			}

			Vec2i level{ (previous.x + 1) / 2, (previous.y + 1) / 2 };
			spans[n++] = level;
			previous = level;
		}

		return n;
	}
}

namespace Rococo::Maths::Lighting
{
	float GetLightDistanceFalloff(float distance, float range, float attenuation)
	{
		if (!(range > 0.0f))
		{
			return 0.0f;
		}

		float d = distance > 0.0f ? distance : 0.0f;
		float k = attenuation > 0.0f ? attenuation : 0.0f;

		float q = d / range;
		float q2 = q * q;
		float window = Clamp01(1.0f - q2 * q2);
		return (window * window) / (1.0f + k * d * d);
	}

	float GetSpotConeFactor(float cosAngle, float cosInner, float cosOuter)
	{
		if (cosInner <= cosOuter)
		{
			return cosAngle >= cosOuter ? 1.0f : 0.0f;
		}

		return SmoothStep01((cosAngle - cosOuter) / (cosInner - cosOuter));
	}

	SpotCosines GetSpotCosines(Degrees innerAngle, Degrees outerAngle)
	{
		float outer = outerAngle.degrees;
		if (!(outer >= 0.01f)) outer = 0.01f;
		if (outer > 180.0f) outer = 180.0f;

		float inner = innerAngle.degrees;
		if (!(inner >= 0.0f)) inner = 0.0f;
		if (inner > outer) inner = outer;

		constexpr float degreesToRadians = PI() / 180.0f;
		return SpotCosines{ cosf(inner * degreesToRadians), cosf(outer * degreesToRadians) };
	}

	Sphere GetSpotlightBoundingSphere(cr_vec3 position, cr_vec3 direction, float range, Degrees outerAngle)
	{
		float r = range > 0.0f ? range : 0.0f;

		float len = Length(direction);
		float cosOuter = cosf(outerAngle.degrees * (PI() / 180.0f));

		if (len <= 0.0f || !(outerAngle.degrees < 60.0f) || cosOuter <= 0.5f)
		{
			return Sphere{ position, r };
		}

		Vec3 axis = direction * (1.0f / len);
		float c = r / (2.0f * cosOuter);
		return Sphere{ position + axis * c, c };
	}

	static Vec4 AddRows(const Vec4& a, const Vec4& b, float sign)
	{
		return Vec4{ a.x + sign * b.x, a.y + sign * b.y, a.z + sign * b.z, a.w + sign * b.w };
	}

	static Vec4 NormalizePlane(const Vec4& p)
	{
		float len = sqrtf(p.x * p.x + p.y * p.y + p.z * p.z);
		if (len <= 0.0f)
		{
			// A degenerate plane culls nothing
			return Vec4{ 0.0f, 0.0f, 0.0f, 1.0f };
		}

		float s = 1.0f / len;
		return Vec4{ p.x * s, p.y * s, p.z * s, p.w * s };
	}

	void GetFrustumPlanes(const Matrix4x4& m, Vec4 planes[6])
	{
		// Gribb and Hartmann: with clip = M * p, the conditions -w <= x <= w, -w <= y <= w and 0 <= z <= w are each a plane in p
		planes[0] = NormalizePlane(AddRows(m.row3, m.row0, 1.0f));		// left:   w + x >= 0
		planes[1] = NormalizePlane(AddRows(m.row3, m.row0, -1.0f));	// right:  w - x >= 0
		planes[2] = NormalizePlane(AddRows(m.row3, m.row1, 1.0f));		// bottom: w + y >= 0
		planes[3] = NormalizePlane(AddRows(m.row3, m.row1, -1.0f));	// top:    w - y >= 0
		planes[4] = NormalizePlane(m.row2);								// near:   z >= 0
		planes[5] = NormalizePlane(AddRows(m.row3, m.row2, -1.0f));	// far:    w - z >= 0
	}

	bool IsSphereOutsideFrustum(const Vec4 planes[6], const Sphere& sphere)
	{
		for (int i = 0; i < 6; i++)
		{
			const Vec4& p = planes[i];
			float s = p.x * sphere.centre.x + p.y * sphere.centre.y + p.z * sphere.centre.z + p.w;
			if (s < -sphere.radius)
			{
				return true;
			}
		}

		return false;
	}

	static float DistanceSq(cr_vec3 a, cr_vec3 b)
	{
		Vec3 d = a - b;
		return d.x * d.x + d.y * d.y + d.z * d.z;
	}

	// True if candidate i ranks before candidate j
	static bool RanksBefore(const LightCandidate* c, uint32 i, uint32 j, cr_vec3 eye)
	{
		if (c[i].priority != c[j].priority)
		{
			return c[i].priority > c[j].priority;
		}

		float di = DistanceSq(c[i].position, eye);
		float dj = DistanceSq(c[j].position, eye);
		if (di != dj)
		{
			return di < dj;
		}

		return i < j;
	}

	uint32 SelectLights(const LightCandidate* candidates, uint32 nCandidates, cr_vec3 eye, uint32 maxLights, uint32* order, uint32 capacity, OUT bool& hasShadowCaster)
	{
		hasShadowCaster = false;

		if (order == nullptr && capacity != 0)
		{
			Throw(0, "%s: order was null with capacity %u", __ROCOCO_FUNCTION__, capacity);
		}

		uint32 limit = maxLights < capacity ? maxLights : capacity;
		if (limit == 0 || nCandidates == 0 || candidates == nullptr)
		{
			return 0;
		}

		// The shadow caster
		uint32 caster = (uint32)-1;
		for (uint32 i = 0; i < nCandidates; i++)
		{
			if (candidates[i].isVisible && candidates[i].castsShadows)
			{
				if (caster == (uint32)-1 || RanksBefore(candidates, i, caster, eye))
				{
					caster = i;
				}
			}
		}

		uint32 n = 0;
		if (caster != (uint32)-1)
		{
			order[n++] = caster;
			hasShadowCaster = true;
		}

		// The rest by rank, an insertion into order[first..n) that keeps at most limit entries
		uint32 first = n;
		for (uint32 i = 0; i < nCandidates; i++)
		{
			if (!candidates[i].isVisible || i == caster)
			{
				continue;
			}

			uint32 slot = n;
			while (slot > first && RanksBefore(candidates, i, order[slot - 1], eye))
			{
				slot--;
			}

			if (slot >= limit)
			{
				continue;
			}

			uint32 end = n < limit ? n : limit - 1;
			for (uint32 k = end; k > slot; k--)
			{
				order[k] = order[k - 1];
			}

			order[slot] = i;
			if (n < limit)
			{
				n++;
			}
		}

		return n;
	}
}

namespace Rococo::Maths::VolumetricFog
{
	float GetHenyeyGreensteinPhase(float cosTheta, float g)
	{
		float c = cosTheta < -1.0f ? -1.0f : (cosTheta > 1.0f ? 1.0f : cosTheta);
		float k = g < -0.99f ? -0.99f : (g > 0.99f ? 0.99f : g);

		float k2 = k * k;
		float denominator = 1.0f + k2 - 2.0f * k * c;
		return (1.0f - k2) / (4.0f * PI() * denominator * sqrtf(denominator));
	}

	float GetHeightFogOpticalDepth(cr_vec3 start, cr_vec3 end, float density, float heightFalloff, float baseHeight)
	{
		if (!(density > 0.0f))
		{
			return 0.0f;
		}

		float len = Length(end - start);
		if (!(len > 0.0f))
		{
			return 0.0f;
		}

		float k = heightFalloff > 0.0f ? heightFalloff : 0.0f;

		float exponent = -k * (start.z - baseHeight);
		if (exponent > 40.0f) exponent = 40.0f;

		float a = k * (end.z - start.z);

		// (1 - e^-a) / a, which tends to 1 - a/2 + a^2/6 as a tends to 0
		float shape = fabsf(a) < 1.0e-3f ? 1.0f - 0.5f * a + a * a / 6.0f : (1.0f - expf(-a)) / a;

		return density * expf(exponent) * len * shape;
	}

	float GetRayMarchSampleFraction(uint32 i, uint32 nSamples, float jitter)
	{
		if (nSamples == 0)
		{
			return 0.0f;
		}

		constexpr float justBelowOne = 0.99999994f;
		float j = jitter > 0.0f ? (jitter < justBelowOne ? jitter : justBelowOne) : 0.0f;
		float f = ((float)i + j) / (float)nSamples;
		return f < justBelowOne ? f : justBelowOne;
	}

	float GetInterleavedGradientNoise(float x, float y)
	{
		float inner = 0.06711056f * x + 0.00583715f * y;
		inner -= floorf(inner);
		float outer = 52.9829189f * inner;
		outer -= floorf(outer);
		return outer < 1.0f ? outer : 0.0f;
	}

	void AddScatteringStep(ScatteringState& state, float opticalDepth, cr_vec3 scatteredLight)
	{
		if (!(opticalDepth > 0.0f))
		{
			return;
		}

		float stepTransmittance = expf(-opticalDepth);
		state.inscatter = state.inscatter + scatteredLight * (state.transmittance * (1.0f - stepTransmittance));
		state.transmittance *= stepTransmittance;
	}
	float GetFogTexelCentre(int32 texel, int32 downscale)
	{
		int32 scale = downscale > 1 ? downscale : 1;
		return (float)(scale * texel) + 0.5f * (float)scale;
	}

	float GetFogUpsampleCoordinate(int32 pixel, int32 downscale)
	{
		float scale = (float)(downscale > 1 ? downscale : 1);
		return ((float)pixel + 0.5f - 0.5f * scale) / scale;
	}

	float GetFogBlurTapWeight(int32 offset, int32 radius)
	{
		int32 r = radius > 0 ? radius : 0;
		int32 o = offset < 0 ? -offset : offset;

		if (o > r)
		{
			return 0.0f;
		}

		float sigma = 0.5f * (float)r + 0.5f;
		float x = (float)o / sigma;
		return expf(-0.5f * x * x);
	}

	float GetFogDepthWeight(float texelDepth, float pixelDepth, float tolerance)
	{
		float t = tolerance > 1.0e-3f ? tolerance : 1.0e-3f;
		float d = pixelDepth > 1.0e-3f ? pixelDepth : 1.0e-3f;
		return expf(-fabsf(texelDepth - pixelDepth) / (t * d));
	}

	float GetFogFrameJitter(float x, float y, uint32 frame, bool isAnimated)
	{
		float shift = isAnimated ? 5.588238f * (float)(frame & 63u) : 0.0f;
		return GetInterleavedGradientNoise(x + shift, y + shift);
	}

}

namespace Rococo::Maths::AntiAliasing
{
	bool IsLumaEdge(float delta, float threshold, float maxNearbyDelta, float localContrastFactor)
	{
		if (!(delta > threshold))
		{
			return false;
		}

		return localContrastFactor <= 0.0f || delta * localContrastFactor >= maxNearbyDelta;
	}

	float GetEdgeEndHeight(bool isCrossingOnPixelSide, bool isCrossingOnNeighbourSide)
	{
		if (isCrossingOnPixelSide == isCrossingOnNeighbourSide)
		{
			return 0.0f;
		}

		return isCrossingOnPixelSide ? 0.5f : -0.5f;
	}

	// Adds the positive and negative parts of the integral over [x0, x1] of the line from (x0, y0) to (x1, y1), clipped to the pixel [0, 1]
	static void AddClippedSegmentArea(float x0, float y0, float x1, float y1, MorphologicalArea& area)
	{
		float a = x0 > 0.0f ? x0 : 0.0f;
		float b = x1 < 1.0f ? x1 : 1.0f;

		if (!(b > a) || !(x1 > x0))
		{
			return;
		}

		float slope = (y1 - y0) / (x1 - x0);
		float ya = y0 + slope * (a - x0);
		float yb = y0 + slope * (b - x0);
		float w = b - a;

		if (ya >= 0.0f && yb >= 0.0f)
		{
			area.pixelTakesNeighbour += 0.5f * (ya + yb) * w;
		}
		else if (ya <= 0.0f && yb <= 0.0f)
		{
			area.neighbourTakesPixel -= 0.5f * (ya + yb) * w;
		}
		else
		{
			// The line crosses 0 at fraction t of the way from a to b, giving two triangles
			float t = ya / (ya - yb);
			float first = 0.5f * fabsf(ya) * t * w;
			float second = 0.5f * fabsf(yb) * (1.0f - t) * w;

			if (ya > 0.0f)
			{
				area.pixelTakesNeighbour += first;
				area.neighbourTakesPixel += second;
			}
			else
			{
				area.neighbourTakesPixel += first;
				area.pixelTakesNeighbour += second;
			}
		}
	}

	MorphologicalArea GetMorphologicalArea(int32 distanceBack, int32 distanceForward, float heightBack, float heightForward)
	{
		MorphologicalArea area;

		if (heightBack == 0.0f && heightForward == 0.0f)
		{
			return area;
		}

		float xBack = -(float)(distanceBack > 0 ? distanceBack : 0);
		float xForward = 1.0f + (float)(distanceForward > 0 ? distanceForward : 0);

		if (heightBack * heightForward > 0.0f)
		{
			// A U shape: down to 0 at the middle of the edge and back up
			float middle = 0.5f * (xBack + xForward);
			AddClippedSegmentArea(xBack, heightBack, middle, 0.0f, area);
			AddClippedSegmentArea(middle, 0.0f, xForward, heightForward, area);
		}
		else
		{
			// An L or Z shape: straight from end to end
			AddClippedSegmentArea(xBack, heightBack, xForward, heightForward, area);
		}

		return area;
	}

	bool IsFxaaEdge(float lumaRange, float maxLuma, float edgeThreshold, float edgeThresholdMin)
	{
		float relative = maxLuma * edgeThreshold;
		float threshold = relative > edgeThresholdMin ? relative : edgeThresholdMin;
		return lumaRange >= threshold;
	}

	float GetFxaaSubpixelBlend(float lumaAverage, float lumaCentre, float lumaRange, float subpixelQuality)
	{
		if (!(lumaRange > 0.0f))
		{
			return 0.0f;
		}

		float b = SmoothStep01(fabsf(lumaAverage - lumaCentre) / lumaRange);
		return b * b * subpixelQuality;
	}

	float GetFxaaEdgeBlend(float distanceNegative, float distancePositive, bool isNearerEndAStep)
	{
		float length = distanceNegative + distancePositive;

		if (!isNearerEndAStep || !(length > 0.0f))
		{
			return 0.0f;
		}

		float nearer = distanceNegative < distancePositive ? distanceNegative : distancePositive;
		return 0.5f - nearer / length;
	}
}

namespace Rococo::Maths::RenderScale
{
	using Rococo::Graphics::ERenderScale;

	int32 GetDivisor(ERenderScale scale)
	{
		switch (scale)
		{
		case ERenderScale::Half:
			return 2;
		case ERenderScale::Full:
		default:
			return 1;
		}
	}

	ERenderScale GetValidScale(ERenderScale scale)
	{
		return scale == ERenderScale::Half ? ERenderScale::Half : ERenderScale::Full;
	}

	Vec2i GetSceneSpan(Vec2i outputSpan, ERenderScale scale)
	{
		// The divisor is at least 1, so GetTargetSpan does not throw. It rounds up, so a span of 1 stays 1
		return AmbientOcclusion::GetTargetSpan(outputSpan, GetDivisor(scale));
	}

	Vec2i GetScenePixel(Vec2i outputPixel, Vec2i outputSpan, Vec2i sceneSpan)
	{
		if (outputSpan.x <= 0 || outputSpan.y <= 0 || sceneSpan.x <= 0 || sceneSpan.y <= 0)
		{
			Throw(0, "%s: the output span %d x %d and the scene span %d x %d must be positive", __ROCOCO_FUNCTION__, outputSpan.x, outputSpan.y, sceneSpan.x, sceneSpan.y);
		}

		// 64 bit integers, so that the product of a large span and a large pixel cannot overflow
		int64 x = ((2LL * outputPixel.x + 1) * sceneSpan.x) / (2LL * outputSpan.x);
		int64 y = ((2LL * outputPixel.y + 1) * sceneSpan.y) / (2LL * outputSpan.y);

		// Floor division for negative positions, which are off the screen and clamp to 0
		if (outputPixel.x < 0) x = 0;
		if (outputPixel.y < 0) y = 0;

		if (x > sceneSpan.x - 1) x = sceneSpan.x - 1;
		if (y > sceneSpan.y - 1) y = sceneSpan.y - 1;

		return Vec2i{ (int32)x, (int32)y };
	}

	Vec2 GetOutputPosition(Vec2i scenePixel, Vec2i outputSpan, Vec2i sceneSpan)
	{
		if (outputSpan.x <= 0 || outputSpan.y <= 0 || sceneSpan.x <= 0 || sceneSpan.y <= 0)
		{
			Throw(0, "%s: the output span %d x %d and the scene span %d x %d must be positive", __ROCOCO_FUNCTION__, outputSpan.x, outputSpan.y, sceneSpan.x, sceneSpan.y);
		}

		return Vec2{ ((float)scenePixel.x + 0.5f) * (float)outputSpan.x / (float)sceneSpan.x, ((float)scenePixel.y + 0.5f) * (float)outputSpan.y / (float)sceneSpan.y };
	}
}

namespace Rococo::Maths::Shadows
{
	float GetShadowFilterWeight(int32 offset, float fraction, int32 radius)
	{
		if (radius < 0)
		{
			radius = 0;
		}

		float f = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);

		if (offset == -radius)
		{
			return 1.0f - f;
		}

		if (offset == radius + 1)
		{
			return f;
		}

		return (offset > -radius && offset <= radius) ? 1.0f : 0.0f;
	}

	float GetShadowTexelWorldSize(float distance, float fovRadians, int32 mapSize)
	{
		if (mapSize <= 0)
		{
			return 0.0f;
		}

		return 2.0f * distance * tanf(0.5f * fovRadians) / (float)mapSize;
	}

	int32 GetShadowMapSize(int32 requestedSize)
	{
		int32 size = requestedSize < (int32)MIN_SHADOW_MAP_SIZE ? (int32)MIN_SHADOW_MAP_SIZE : (requestedSize > (int32)MAX_SHADOW_MAP_SIZE ? (int32)MAX_SHADOW_MAP_SIZE : requestedSize);
		return size - size % 256;
	}
}

namespace Rococo::Maths::ReflectionCube
{
	static int32 ClampInt(int32 x, int32 low, int32 high)
	{
		return x < low ? low : (x > high ? high : x);
	}

	static float ClampFloat(float x, float low, float high)
	{
		return x < low ? low : (x > high ? high : x);
	}

	void ClampSettings(IN OUT Graphics::ReflectionCubeSettings& s)
	{
		Graphics::ReflectionCubeSettings defaults;

		int32 span = ClampInt(s.faceSpan, MIN_FACE_SPAN, MAX_FACE_SPAN);
		int32 powerOfTwo = MIN_FACE_SPAN;
		while (powerOfTwo * 2 <= span)
		{
			powerOfTwo *= 2;
		}
		s.faceSpan = powerOfTwo;

		s.facesPerFrame = ClampInt(s.facesPerFrame, 1, FACE_COUNT);
		s.framesPerUpdate = ClampInt(s.framesPerUpdate, 1, MAX_FRAMES_PER_UPDATE);

		if (!isfinite(s.nearPlane)) s.nearPlane = defaults.nearPlane;
		if (!isfinite(s.farPlane)) s.farPlane = defaults.farPlane;

		s.nearPlane = ClampFloat(s.nearPlane, 0.01f, 10.0f);
		s.farPlane = ClampFloat(s.farPlane, s.nearPlane + 1.0f, 10000.0f);
	}

	int32 GetFacesToDraw(int64 frameIndex, int32 facesPerFrame, int32 framesPerUpdate, OUT int32 (&faces)[FACE_COUNT])
	{
		int32 count = ClampInt(facesPerFrame, 1, FACE_COUNT);
		int64 interval = ClampInt(framesPerUpdate, 1, MAX_FRAMES_PER_UPDATE);
		int64 frame = frameIndex < 0 ? 0 : frameIndex;

		if (frame % interval != 0)
		{
			return 0;
		}

		int64 update = frame / interval;
		int32 first = (int32)((update * count) % FACE_COUNT);

		for (int32 i = 0; i < count; i++)
		{
			faces[i] = (first + i) % FACE_COUNT;
		}

		return count;
	}

	// The direction of (u, v) of a face in cube space, by the D3D11 (and OpenGL) layout of the faces of a cube, which is left handed
	static Vec3 GetCubeSpaceDirection(int32 faceIndex, float u, float v)
	{
		switch (faceIndex)
		{
		case 0: return Vec3{ 1.0f, -v, -u };
		case 1: return Vec3{ -1.0f, -v, u };
		case 2: return Vec3{ u, 1.0f, v };
		case 3: return Vec3{ u, -1.0f, -v };
		case 4: return Vec3{ u, -v, 1.0f };
		case 5: return Vec3{ -u, -v, -1.0f };
		default:
			Throw(0, "%s: face index %d is not 0 to 5", __ROCOCO_FUNCTION__, faceIndex);
		}
	}

	// SampleEnvironment looks up world direction (x, y, z) at cube direction (x, z, y), so the world direction of cube direction c is (c.x, c.z, c.y). Unnormalized
	static Vec3 GetWorldDirectionUnnormalized(int32 faceIndex, float u, float v)
	{
		Vec3 c = GetCubeSpaceDirection(faceIndex, u, v);
		return Vec3{ c.x, c.z, c.y };
	}

	Vec3 GetFaceDirection(int32 faceIndex, float u, float v)
	{
		Vec3 w = GetWorldDirectionUnnormalized(faceIndex, u, v);
		return w * (1.0f / Length(w));
	}

	void GetFaceCamera(int32 faceIndex, cr_vec3 eye, float nearPlane, float farPlane, OUT Graphics::ReflectionFaceCamera& camera)
	{
		if (!(nearPlane > 0) || !(farPlane > nearPlane))
		{
			Throw(0, "%s: the near plane %g and far plane %g must satisfy 0 < near < far", __ROCOCO_FUNCTION__, nearPlane, farPlane);
		}

		// The world directions of the centre of the face and of a step of 1 in u and in v. Each is a unit axis of the world
		Vec3 forward = GetWorldDirectionUnnormalized(faceIndex, 0, 0);
		Vec3 right = GetWorldDirectionUnnormalized(faceIndex, 1.0f, 0) - forward;
		Vec3 up = forward - GetWorldDirectionUnnormalized(faceIndex, 0, 1.0f);

		// The camera looks down its -Z axis, with +X to the right and +Y up. The swizzle of the cube space, a reflection, undoes the left handedness of the face layout, so (right, up, -forward) is right handed
		Matrix4x4& w = camera.worldToCamera;
		w.row0 = Vec4{ right.x, right.y, right.z, -Dot(right, eye) };
		w.row1 = Vec4{ up.x, up.y, up.z, -Dot(up, eye) };
		w.row2 = Vec4{ -forward.x, -forward.y, -forward.z, Dot(forward, eye) };
		w.row3 = Vec4{ 0, 0, 0, 1.0f };

		camera.cameraToScreen = Matrix4x4::GetRHProjectionMatrix(Degrees{ 90.0f }, 1.0f, nearPlane, farPlane);
		camera.worldToScreen = camera.cameraToScreen * camera.worldToCamera;
		camera.eye = eye;
		camera.forward = forward;
		camera.faceIndex = faceIndex;
		camera.nearPlane = nearPlane;
		camera.farPlane = farPlane;
	}
}

namespace Rococo::Maths::Particles
{
	uint32 ParticleHash(uint32 x)
	{
		uint32 state = x * 747796405u + 2891336453u;
		uint32 word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
		return (word >> 22u) ^ word;
	}

	float ToUnitFloat(uint32 hash)
	{
		return (float)(hash >> 8) * (1.0f / 16777216.0f);
	}

	// The phases of the six trigonometric terms of an octave of the curl noise potential
	static void GetCurlPhases(float phase, float phases[6])
	{
		phases[0] = phase;
		phases[1] = 0.71f * phase + 1.7f;
		phases[2] = 0.83f * phase + 2.9f;
		phases[3] = 1.13f * phase + 0.4f;
		phases[4] = 0.67f * phase + 4.1f;
		phases[5] = 0.97f * phase + 5.3f;
	}

	// One octave: the potential (A(y,z), B(z,x), C(x,y)) with A = sin(y + a) cos(1.3z + b), B = sin(1.1z + c) cos(0.9x + d), C = sin(1.2x + e) cos(1.05y + f)
	static Vec3 CurlOctavePotential(cr_vec3 q, float phase)
	{
		float ph[6];
		GetCurlPhases(phase, ph);
		return Vec3
		{
			sinf(q.y + ph[0]) * cosf(1.3f * q.z + ph[1]),
			sinf(1.1f * q.z + ph[2]) * cosf(0.9f * q.x + ph[3]),
			sinf(1.2f * q.x + ph[4]) * cosf(1.05f * q.y + ph[5])
		};
	}

	// The curl of CurlOctavePotential, (dC/dy - dB/dz, dA/dz - dC/dx, dB/dx - dA/dy)
	static Vec3 CurlOctave(cr_vec3 q, float phase)
	{
		float ph[6];
		GetCurlPhases(phase, ph);

		float ya = q.y + ph[0], zb = 1.3f * q.z + ph[1], zc = 1.1f * q.z + ph[2], xd = 0.9f * q.x + ph[3], xe = 1.2f * q.x + ph[4], yf = 1.05f * q.y + ph[5];

		return Vec3
		{
			-1.05f * sinf(xe) * sinf(yf) - 1.1f * cosf(zc) * cosf(xd),
			-1.3f * sinf(ya) * sinf(zb) - 1.2f * cosf(xe) * cosf(yf),
			-0.9f * sinf(zc) * sinf(xd) - cosf(ya) * cosf(zb)
		};
	}

	// The second octave is at 2.07 times the frequency, offset and with its own phase, and half the amplitude of potential. The sum is halved
	static const float CURL_OCTAVE2_FREQUENCY = 2.07f;
	static const Vec3 CURL_OCTAVE2_OFFSET{ 5.2f, 1.3f, 7.7f };

	Vec3 GetCurlNoisePotential(cr_vec3 p, float phase)
	{
		Vec3 q2 = p * CURL_OCTAVE2_FREQUENCY + CURL_OCTAVE2_OFFSET;
		return 0.5f * (CurlOctavePotential(p, phase) + 0.5f * CurlOctavePotential(q2, 1.31f * phase + 3.0f));
	}

	Vec3 GetCurlNoise(cr_vec3 p, float phase)
	{
		Vec3 q2 = p * CURL_OCTAVE2_FREQUENCY + CURL_OCTAVE2_OFFSET;
		return 0.5f * (CurlOctave(p, phase) + (0.5f * CURL_OCTAVE2_FREQUENCY) * CurlOctave(q2, 1.31f * phase + 3.0f));
	}

	Vec3 GetForceFieldAcceleration(const ForceField& field, cr_vec3 p)
	{
		if (field.radius <= 0)
		{
			return Vec3{ 0,0,0 };
		}

		Vec3 toCentre = field.centre - p;
		float r = sqrtf(LengthSq(toCentre));
		if (r >= field.radius)
		{
			return Vec3{ 0,0,0 };
		}

		float fade = 1.0f - r / field.radius;
		fade *= fade;

		float softR = r > field.softening ? r : field.softening;
		Vec3 a = softR > 0 ? toCentre * (field.strength * fade / softR) : Vec3{ 0,0,0 };

		Vec3 fromCentre = -toCentre;
		Vec3 perpendicular = fromCentre - field.axis * Dot(fromCentre, field.axis);
		float rp = sqrtf(LengthSq(perpendicular));
		if (rp > 1.0e-6f)
		{
			a += Cross(field.axis, perpendicular) * (field.swirl * fade / rp);
		}

		a += field.axis * (field.axialPull * fade);
		return a;
	}

	Vec3 GetParticleAcceleration(const ParticleState& p, const ParticlePhysics& physics, const ForceField* fields, uint32 nFields, float time)
	{
		Vec3 a = physics.gravity;
		a.z += physics.buoyancy * p.heat;

		if (physics.turbulence != 0)
		{
			a += GetCurlNoise(p.position * physics.turbulenceScale, time * physics.turbulenceSpeed) * physics.turbulence;
		}

		if (physics.attractorForce != 0)
		{
			Vec3 toAttractor = physics.attractor - p.position;
			float lenSq = LengthSq(toAttractor);
			if (lenSq > 1.0e-12f)
			{
				Vec3 dir = toAttractor * (1.0f / sqrtf(lenSq));
				if (physics.flags & PARTICLE_HORIZONTAL_ATTRACTOR)
				{
					dir.z = 0;
				}

				a += dir * physics.attractorForce;
			}
		}

		if (fields)
		{
			for (uint32 i = 0; i < nFields && i < MAX_FORCE_FIELDS; i++)
			{
				if (physics.fieldMask & (1u << i))
				{
					a += GetForceFieldAcceleration(fields[i], p.position);
				}
			}
		}

		return a;
	}

	bool CollideWithPlane(Vec3& position, Vec3& velocity, cr_vec3 normal, float d, float restitution, float friction)
	{
		float height = Dot(normal, position) + d;
		if (height >= 0)
		{
			return false;
		}

		position -= normal * height;

		float vn = Dot(normal, velocity);
		if (vn < 0)
		{
			Vec3 tangential = velocity - normal * vn;
			velocity = tangential * (1.0f - friction) - normal * (vn * restitution);
		}

		return true;
	}

	void IntegrateParticle(ParticleState& p, const ParticlePhysics& physics, const ForceField* fields, uint32 nFields, float time, float dt)
	{
		Vec3 a = GetParticleAcceleration(p, physics, fields, nFields, time);

		Vec3 relative = p.velocity - physics.wind;
		float drag = physics.linearDrag + physics.quadraticDrag * sqrtf(LengthSq(relative));
		p.velocity = physics.wind + (relative + a * dt) * (1.0f / (1.0f + drag * dt));

		p.position += p.velocity * dt;
		p.heat *= expf(-physics.heatDecay * dt);
		p.age += dt;
		p.rotation += p.spin * dt;

		if (physics.flags & PARTICLE_COLLIDE_GROUND)
		{
			CollideWithPlane(p.position, p.velocity, Vec3{ 0, 0, 1 }, -physics.groundHeight, physics.restitution, physics.friction);
		}
	}

	Vec3 GetConeDirection(cr_vec3 axis, float cosHalfAngle, float u1, float u2)
	{
		float z = 1.0f - u1 * (1.0f - cosHalfAngle);
		float r = sqrtf(max(0.0f, 1.0f - z * z));
		float phi = 6.28318530718f * u2;

		Vec3 t, b;
		GetOrthonormalBasis(axis, t, b);
		return t * (r * cosf(phi)) + b * (r * sinf(phi)) + axis * z;
	}

	Vec3 GetPointInBall(float u1, float u2, float u3)
	{
		return GetConeDirection(Vec3{ 0,0,1 }, -1.0f, u1, u2) * cbrtf(u3);
	}

	float GetRelativeLifeLeft(float age, float lifeSpan)
	{
		if (lifeSpan <= 0)
		{
			return 0;
		}

		float t = 1.0f - age / lifeSpan;
		return t < 0 ? 0 : (t > 1.0f ? 1.0f : t);
	}

	static SpectrumSample ToSample(const SpectrumKey& key)
	{
		return SpectrumSample{ key.colour, key.sizeScale, key.emissive };
	}

	SpectrumSample EvaluateSpectrum(const SpectrumKey* keys, uint32 nKeys, float relativeLifeLeft)
	{
		if (keys == nullptr || nKeys == 0)
		{
			return SpectrumSample{ RGBA(1.0f, 1.0f, 1.0f, 1.0f), 1.0f, 1.0f };
		}

		if (relativeLifeLeft <= keys[0].relativeLifeLeft)
		{
			return ToSample(keys[0]);
		}

		for (uint32 i = 0; i + 1 < nKeys; i++)
		{
			const SpectrumKey& left = keys[i];
			const SpectrumKey& right = keys[i + 1];
			if (relativeLifeLeft < right.relativeLifeLeft)
			{
				float span = right.relativeLifeLeft - left.relativeLifeLeft;
				float f = span > 0 ? (relativeLifeLeft - left.relativeLifeLeft) / span : 0.0f;
				return SpectrumSample
				{
					RGBA(Lerp(left.colour.red, right.colour.red, f), Lerp(left.colour.green, right.colour.green, f), Lerp(left.colour.blue, right.colour.blue, f), Lerp(left.colour.alpha, right.colour.alpha, f)),
					Lerp(left.sizeScale, right.sizeScale, f),
					Lerp(left.emissive, right.emissive, f)
				};
			}
		}

		return ToSample(keys[nKeys - 1]);
	}

	float GetSoftParticleFade(float sceneDepth, float particleDepth, float softDistance)
	{
		float gap = sceneDepth - particleDepth;
		if (softDistance <= 0)
		{
			return gap > 0 ? 1.0f : 0.0f;
		}

		float f = gap / softDistance;
		return f < 0 ? 0 : (f > 1.0f ? 1.0f : f);
	}

	uint32 TakeEmissionCount(float& accumulator, float ratePerSecond, float dt)
	{
		if (ratePerSecond <= 0 || dt <= 0)
		{
			return 0;
		}

		accumulator += ratePerSecond * dt;
		float whole = floorf(accumulator);
		accumulator -= whole;
		return (uint32)whole;
	}

	uint32 GetEmitBudget(uint32 requested, uint32 deadCount)
	{
		return requested < deadCount ? requested : deadCount;
	}

	uint32 GetThreadGroupCount(uint32 count, uint32 groupSize)
	{
		return groupSize == 0 ? 0 : (count + groupSize - 1) / groupSize;
	}

	uint32 GetParticleCapacity(int32 requested)
	{
		int64 n = requested;
		if (n < MIN_PARTICLE_CAPACITY) n = MIN_PARTICLE_CAPACITY;
		if (n > MAX_PARTICLE_CAPACITY) n = MAX_PARTICLE_CAPACITY;
		n = ((n + THREAD_GROUP_SIZE - 1) / THREAD_GROUP_SIZE) * THREAD_GROUP_SIZE;
		return (uint32)n;
	}

	size_t EstimateParticleMemory(uint32 capacity)
	{
		// The particle (64 bytes), its dead list entry (4), its entries in the two alive lists (8) and in the two draw lists, of 32 byte GPUParticleDraw (64)
		return (size_t)capacity * (sizeof(ParticleState) + 4 + 8 + 64);
	}
}

namespace Rococo::Maths::Fluid
{
	static float ClampFinite(float x, float low, float high, float fallback)
	{
		if (!isfinite(x)) return fallback;
		return x < low ? low : (x > high ? high : x);
	}

	void ClampSettings(IN OUT Graphics::FluidSettings& s)
	{
		Graphics::FluidSettings defaults;
		s.rippleScale = ClampFinite(s.rippleScale, 0.05f, 50.0f, defaults.rippleScale);
		s.rippleDetail = ClampFinite(s.rippleDetail, 1.0f, 16.0f, defaults.rippleDetail);
		s.rippleSpeed = ClampFinite(s.rippleSpeed, 0.0f, 10.0f, defaults.rippleSpeed);
		s.rippleDirectionDegrees = isfinite(s.rippleDirectionDegrees) ? fmodf(s.rippleDirectionDegrees, 360.0f) : defaults.rippleDirectionDegrees;
		s.rippleStrength = ClampFinite(s.rippleStrength, 0.0f, 4.0f, defaults.rippleStrength);
		s.fresnelPower = ClampFinite(s.fresnelPower, 1.0f, 16.0f, defaults.fresnelPower);
		s.fresnelF0 = ClampFinite(s.fresnelF0, 0.0f, 1.0f, defaults.fresnelF0);
		s.absorption = ClampFinite(s.absorption, 0.0f, 100.0f, defaults.absorption);
		s.refraction = ClampFinite(s.refraction, 0.0f, 1.0f, defaults.refraction);
		s.gloss = ClampFinite(s.gloss, 0.0f, 1.0f, defaults.gloss);
		s.reflectionRoughness = ClampFinite(s.reflectionRoughness, 0.0f, 1.0f, defaults.reflectionRoughness);
		s.refractionOffset = ClampFinite(s.refractionOffset, 0.0f, 0.5f, defaults.refractionOffset);
		s.maxRefractionOffset = ClampFinite(s.maxRefractionOffset, 0.0f, 0.25f, defaults.maxRefractionOffset);
		s.specularPower = ClampFinite(s.specularPower, 16.0f, 4096.0f, defaults.specularPower);
		s.specularStrength = ClampFinite(s.specularStrength, 0.0f, 10.0f, defaults.specularStrength);
	}

	static Vec4 GetRippleLayer(float cellsPerMetre, float metresPerSecond, float degrees, float slope)
	{
		float radians = degrees * 3.14159265358979f / 180.0f;
		float cellsPerSecond = cellsPerMetre * metresPerSecond;
		return Vec4{ cosf(radians) * cellsPerSecond, sinf(radians) * cellsPerSecond, cellsPerMetre, slope };
	}

	void GetConstants(const Graphics::FluidSettings& settings, OUT Graphics::FluidConstants& c)
	{
		Graphics::FluidSettings s = settings;
		ClampSettings(s);

		c.coarseRipples = GetRippleLayer(s.rippleScale, s.rippleSpeed, s.rippleDirectionDegrees, s.rippleStrength);
		c.fineRipples = GetRippleLayer(s.rippleScale * s.rippleDetail, 0.7f * s.rippleSpeed, s.rippleDirectionDegrees + 100.0f, 0.5f * s.rippleStrength);
		c.surface = Vec4{ s.fresnelPower, s.fresnelF0, s.gloss, s.absorption };
		c.path = Vec4{ s.refraction, 1.0f / REFRACTIVE_INDEX, MIN_PATH_COSINE, 0.0f };
		c.forward = Vec4{ s.reflectionRoughness, s.refractionOffset, s.maxRefractionOffset, s.specularPower };
		c.highlights = Vec4{ s.specularStrength, 0.0f, 0.0f, 0.0f };
	}

	float WrapShaderTime(double seconds)
	{
		if (!isfinite(seconds) || seconds <= 0) return 0.0f;
		float t = (float)fmod(seconds, (double)SHADER_TIME_PERIOD);
		return t < (float)SHADER_TIME_PERIOD ? t : 0.0f;
	}

	float GetFresnel(float cosView, float F0, float power)
	{
		return F0 + (1.0f - F0) * powf(Clamp01(1.0f - Clamp01(cosView)), power);
	}

	float GetTransmittance(float cosView, float airToFluid, float depth, float absorption, float turbidity)
	{
		float c = Clamp01(cosView);
		float sinRefracted2 = airToFluid * airToFluid * (1.0f - c * c);
		float cosRefracted = sqrtf(Clamp01(1.0f - sinRefracted2));
		float pathLength = (depth > 0.0f ? depth : 0.0f) / (cosRefracted > MIN_PATH_COSINE ? cosRefracted : MIN_PATH_COSINE);
		return expf(-absorption * turbidity * pathLength);
	}

	float EncodeFresnel(float F)
	{
		return -0.5f - 0.5f * Clamp01(F);
	}

	bool IsFluid(float normalW)
	{
		return normalW <= -0.25f;
	}

	float DecodeFresnel(float normalW)
	{
		return Clamp01(-2.0f * normalW - 1.0f);
	}

	float GetDepthBehindFluid(float gBufferDepth)
	{
		// The sky's depth is exactly 1, see IsGBufferSky in g.api.hlsl
		if (!isfinite(gBufferDepth) || gBufferDepth <= 0.0f || gBufferDepth == 1.0f)
		{
			return SKY_DEPTH;
		}

		return gBufferDepth < SKY_DEPTH ? gBufferDepth : SKY_DEPTH;
	}

	Vec2 GetRefractionOffset(Vec2 viewTilt, float offsetScale, float maxOffset, float thickness)
	{
		float k = offsetScale * Clamp01(thickness);
		float m = maxOffset > 0.0f ? maxOffset : 0.0f;
		float u = viewTilt.x * k;
		float v = -viewTilt.y * k;
		u = u < -m ? -m : (u > m ? m : u);
		v = v < -m ? -m : (v > m ? m : v);
		return Vec2{ u, v };
	}

	bool IsRefractionSampleBehind(float surfaceDepth, float depthAtOffset)
	{
		return depthAtOffset >= surfaceDepth;
	}

	float GetViewPathLength(float surfaceDepth, float depthBehind, float eyeDistance)
	{
		float thickness = depthBehind - surfaceDepth;
		if (!(thickness > 0.0f))
		{
			return 0.0f;
		}

		float stretch = eyeDistance / (surfaceDepth > 1.0e-4f ? surfaceDepth : 1.0e-4f);
		return thickness * (stretch > 1.0f ? stretch : 1.0f);
	}

	float GetAbsorption(float pathLength, float absorption, float turbidity)
	{
		float path = pathLength > 0.0f ? pathLength : 0.0f;
		return expf(-absorption * Clamp01(turbidity) * path);
	}
}
namespace Rococo::Maths::Kinematics
{
	void GetClosestPointsOfSegments(cr_vec3 p0, cr_vec3 p1, cr_vec3 q0, cr_vec3 q1, OUT Vec3& onP, OUT Vec3& onQ)
	{
		Vec3 d1 = p1 - p0;
		Vec3 d2 = q1 - q0;
		Vec3 r = p0 - q0;
		float a = Dot(d1, d1);
		float e = Dot(d2, d2);
		float f = Dot(d2, r);
		float s = 0;
		float t = 0;
		constexpr float EPSILON = 1.0e-8f;

		if (a <= EPSILON && e <= EPSILON)
		{
			onP = p0;
			onQ = q0;
			return;
		}

		if (a <= EPSILON)
		{
			t = clamp(f / e, 0.0f, 1.0f);
		}
		else
		{
			float c = Dot(d1, r);
			if (e <= EPSILON)
			{
				s = clamp(-c / a, 0.0f, 1.0f);
			}
			else
			{
				float b = Dot(d1, d2);
				float denom = a * e - b * b;
				s = denom > EPSILON ? clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
				t = (b * s + f) / e;
				if (t < 0)
				{
					t = 0;
					s = clamp(-c / a, 0.0f, 1.0f);
				}
				else if (t > 1.0f)
				{
					t = 1.0f;
					s = clamp((b - c) / a, 0.0f, 1.0f);
				}
			}
		}

		onP = p0 + d1 * s;
		onQ = q0 + d2 * t;
	}

	float GetDistanceFromPointToSegment(cr_vec3 p, cr_vec3 a, cr_vec3 b)
	{
		Vec3 onP{ 0, 0, 0 };
		Vec3 onS{ 0, 0, 0 };
		GetClosestPointsOfSegments(p, p, a, b, OUT onP, OUT onS);
		return Length(p - onS);
	}

	float GetDistanceBetweenSegments(cr_vec3 p0, cr_vec3 p1, cr_vec3 q0, cr_vec3 q1)
	{
		Vec3 onP{ 0, 0, 0 };
		Vec3 onQ{ 0, 0, 0 };
		GetClosestPointsOfSegments(p0, p1, q0, q1, OUT onP, OUT onQ);
		return Length(onP - onQ);
	}

	void GetClosestPointsOfSegmentAndLine(cr_vec3 a, cr_vec3 b, cr_vec3 linePoint, cr_vec3 lineDirection, OUT Vec3& onSegment, OUT Vec3& onLine)
	{
		Vec3 u{ 0, 0, 0 };
		if (!TryNormalize(lineDirection, OUT u))
		{
			onLine = linePoint;
			Vec3 unused{ 0, 0, 0 };
			GetClosestPointsOfSegments(linePoint, linePoint, a, b, OUT unused, OUT onSegment);
			return;
		}

		// The distance to the line is the length of the part of (x - linePoint) perpendicular to u, which is a convex quadratic of the parameter along the segment
		Vec3 pa = a - linePoint;
		Vec3 d = b - a;
		Vec3 paPerp = pa - u * Dot(pa, u);
		Vec3 dPerp = d - u * Dot(d, u);
		float dd = Dot(dPerp, dPerp);
		float s = dd > 1.0e-12f ? clamp(-Dot(paPerp, dPerp) / dd, 0.0f, 1.0f) : 0.0f;
		onSegment = a + d * s;
		onLine = linePoint + u * Dot(onSegment - linePoint, u);
	}

	float GetDistanceFromSegmentToLine(cr_vec3 a, cr_vec3 b, cr_vec3 linePoint, cr_vec3 lineDirection)
	{
		Vec3 onSegment{ 0, 0, 0 };
		Vec3 onLine{ 0, 0, 0 };
		GetClosestPointsOfSegmentAndLine(a, b, linePoint, lineDirection, OUT onSegment, OUT onLine);
		return Length(onSegment - onLine);
	}

	Vec3 RotateVectorAboutAxis(cr_vec3 v, cr_vec3 unitAxis, float radians)
	{
		// Rodrigues: v cos + (k x v) sin + k (k.v)(1 - cos)
		float c = cosf(radians);
		float s = sinf(radians);
		return v * c + Cross(unitAxis, v) * s + unitAxis * (Dot(unitAxis, v) * (1.0f - c));
	}

	Vec3 RotatePointAboutAxis(cr_vec3 point, cr_vec3 pivot, cr_vec3 unitAxis, float radians)
	{
		return pivot + RotateVectorAboutAxis(point - pivot, unitAxis, radians);
	}

	namespace
	{
		float HingeClearance(const HingeCylinderProblem& p, float radians)
		{
			Vec3 a = RotatePointAboutAxis(p.segmentStart, p.pivot, p.unitAxis, radians);
			Vec3 b = RotatePointAboutAxis(p.segmentEnd, p.pivot, p.unitAxis, radians);
			return GetDistanceFromSegmentToLine(a, b, p.cylinderPoint, p.cylinderDirection) - p.segmentRadius - p.cylinderRadius;
		}
	}

	HingeCylinderSolution SolveHingeTouchingCylinder(const HingeCylinderProblem& problem)
	{
		HingeCylinderSolution result;
		int32 steps = clamp(problem.scanSteps, 1, 64);
		int32 bisections = clamp(problem.bisections, 0, 24);
		float lo = problem.minRadians;
		float hi = problem.maxRadians > problem.minRadians ? problem.maxRadians : problem.minRadians;

		float clearance = HingeClearance(problem, lo);
		if (clearance <= 0)
		{
			result.radians = lo;
			result.clearance = clearance;
			result.touches = true;
			return result;
		}

		float step = (hi - lo) / (float)steps;
		float clear = lo;
		float clearGap = clearance;
		for (int32 i = 1; i <= steps; i++)
		{
			float angle = (i == steps) ? hi : lo + step * (float)i;
			float gap = HingeClearance(problem, angle);
			if (gap <= 0)
			{
				// The first touch lies between clear and angle
				float touching = angle;
				for (int32 j = 0; j < bisections; j++)
				{
					float mid = 0.5f * (clear + touching);
					float midGap = HingeClearance(problem, mid);
					if (midGap <= 0)
					{
						touching = mid;
					}
					else
					{
						clear = mid;
						clearGap = midGap;
					}
				}

				result.radians = clear;
				result.clearance = clearGap;
				result.touches = true;
				return result;
			}

			clear = angle;
			clearGap = gap;
		}

		result.radians = hi;
		result.clearance = clearGap;
		result.touches = false;
		return result;
	}
	Vec3 ClampPointToBall(cr_vec3 p, cr_vec3 centre, float radius)
	{
		float r = radius > 0 ? radius : 0;
		Vec3 d = p - centre;
		float len = Length(d);
		if (len <= r || len < 1.0e-8f)
		{
			return p;
		}
		return centre + d * (r / len);
	}

	float GetDistanceOutsideBall(cr_vec3 p, cr_vec3 centre, float radius)
	{
		float r = radius > 0 ? radius : 0;
		float len = Length(p - centre);
		return len > r ? len - r : 0.0f;
	}

	Vec3 ApplyRigidMotion(const RigidMotion& motion, cr_vec3 p)
	{
		return RotatePointAboutAxis(p, motion.pivot, motion.unitAxis, motion.radians) + motion.translation;
	}

	void ApplyRigidMotion(const RigidMotion& motion, Matrix4x4& frame)
	{
		Vec3 x = RotatePointAboutAxis(Vec3{ frame.row0.x, frame.row1.x, frame.row2.x }, Vec3{ 0, 0, 0 }, motion.unitAxis, motion.radians);
		Vec3 y = RotatePointAboutAxis(Vec3{ frame.row0.y, frame.row1.y, frame.row2.y }, Vec3{ 0, 0, 0 }, motion.unitAxis, motion.radians);
		Vec3 z = RotatePointAboutAxis(Vec3{ frame.row0.z, frame.row1.z, frame.row2.z }, Vec3{ 0, 0, 0 }, motion.unitAxis, motion.radians);
		Vec3 origin = ApplyRigidMotion(motion, frame.GetPosition());
		frame.row0 = { x.x, y.x, z.x, origin.x };
		frame.row1 = { x.y, y.y, z.y, origin.y };
		frame.row2 = { x.z, y.z, z.z, origin.z };
	}

	RigidMotion SolveTwoPointReach(const TwoPointReachProblem& problem)
	{
		RigidMotion motion;
		Vec3 shift{ 0, 0, 0 };
		int32 passes = clamp(problem.passes, 1, 32);

		for (int32 pass = 0; pass < passes; pass++)
		{
			Vec3 a = problem.pointA + shift;
			Vec3 b = problem.pointB + shift;
			float outA = GetDistanceOutsideBall(a, problem.centreA, problem.radiusA);
			float outB = GetDistanceOutsideBall(b, problem.centreB, problem.radiusB);
			if (outA <= 1.0e-6f && outB <= 1.0e-6f)
			{
				break;
			}

			// Move the body, so the orientation of the line from A to B is kept: the point furthest out of reach goes to the edge of its ball, and the other moves with it.
			// If the other is then out of reach the next pass moves it back, so the shift settles where both are in reach, if a shift can do that
			bool isA = outA >= outB;
			Vec3 p = isA ? a : b;
			Vec3 centreP = isA ? problem.centreA : problem.centreB;
			float radiusP = isA ? problem.radiusA : problem.radiusB;
			shift = shift + ClampPointToBall(p, centreP, radiusP) - p;
		}

		motion.translation = shift;
		return motion;
	}
}

namespace
{
	using namespace Rococo;

	Quat MultiplyQuats(cr_quat a, cr_quat b)
	{
		// (a.s + a.v)(b.s + b.v)
		Vec3 v = b.v * a.s + a.v * b.s + Cross(a.v, b.v);
		float s = a.s * b.s - Dot(a.v, b.v);
		return Quat(v, s);
	}

	Quat ConjugateOf(cr_quat q)
	{
		return Quat(-q.v, q.s);
	}

	Quat NormalizedOrIdentity(cr_quat q)
	{
		Quat n;
		if (!TryNormalize(q, n)) return Quat();
		return n;
	}

	// The inertia of a point mass at offset d from the centre: m ((d.d) I - d d^T)
	Rococo::Maths::Physics::SymmetricMatrix3 PointInertia(float mass, cr_vec3 d)
	{
		Rococo::Maths::Physics::SymmetricMatrix3 r;
		r.xx = mass * (d.y * d.y + d.z * d.z);
		r.yy = mass * (d.x * d.x + d.z * d.z);
		r.zz = mass * (d.x * d.x + d.y * d.y);
		r.xy = -mass * d.x * d.y;
		r.xz = -mass * d.x * d.z;
		r.yz = -mass * d.y * d.z;
		return r;
	}

	Rococo::Maths::Physics::SymmetricMatrix3 SumOf(const Rococo::Maths::Physics::SymmetricMatrix3& a, const Rococo::Maths::Physics::SymmetricMatrix3& b)
	{
		Rococo::Maths::Physics::SymmetricMatrix3 r;
		r.xx = a.xx + b.xx; r.yy = a.yy + b.yy; r.zz = a.zz + b.zz;
		r.xy = a.xy + b.xy; r.xz = a.xz + b.xz; r.yz = a.yz + b.yz;
		return r;
	}

	Vec3 ClampLength(cr_vec3 v, float maxLength, bool& isLimited)
	{
		float l = Length(v);
		isLimited = false;
		if (maxLength >= 0 && l > maxLength && l > 0)
		{
			isLimited = true;
			return v * (maxLength / l);
		}
		return v;
	}

	float Cross2(cr_vec2 o, cr_vec2 a, cr_vec2 b)
	{
		return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
	}
}

namespace Rococo::Maths::Physics
{
	Vec3 Multiply(const SymmetricMatrix3& m, cr_vec3 v)
	{
		return Vec3{ m.xx * v.x + m.xy * v.y + m.xz * v.z, m.xy * v.x + m.yy * v.y + m.yz * v.z, m.xz * v.x + m.yz * v.y + m.zz * v.z };
	}

	bool TryInvert(const SymmetricMatrix3& m, OUT SymmetricMatrix3& inverse)
	{
		// The cofactors of a symmetric matrix are symmetric
		float cxx = m.yy * m.zz - m.yz * m.yz;
		float cxy = m.xz * m.yz - m.xy * m.zz;
		float cxz = m.xy * m.yz - m.xz * m.yy;
		float cyy = m.xx * m.zz - m.xz * m.xz;
		float cyz = m.xy * m.xz - m.xx * m.yz;
		float czz = m.xx * m.yy - m.xy * m.xy;
		float det = m.xx * cxx + m.xy * cxy + m.xz * cxz;
		inverse = SymmetricMatrix3();
		if (!(fabsf(det) > 1.0e-20f) || !isfinite(det)) return false;
		float k = 1.0f / det;
		inverse.xx = cxx * k; inverse.xy = cxy * k; inverse.xz = cxz * k;
		inverse.yy = cyy * k; inverse.yz = cyz * k; inverse.zz = czz * k;
		return true;
	}

	SymmetricMatrix3 RotateTensor(const SymmetricMatrix3& m, cr_m4x4 frame)
	{
		// The columns of R are the frame's axes. R m R^T = sum over i, j of m_ij c_i c_j^T
		Vec3 c[3] = { Vec3{ frame.row0.x, frame.row1.x, frame.row2.x }, Vec3{ frame.row0.y, frame.row1.y, frame.row2.y }, Vec3{ frame.row0.z, frame.row1.z, frame.row2.z } };
		float mm[3][3] = { { m.xx, m.xy, m.xz }, { m.xy, m.yy, m.yz }, { m.xz, m.yz, m.zz } };
		float r[3][3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
		for (int i = 0; i < 3; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				float k = mm[i][j];
				if (k == 0) continue;
				float ci[3] = { c[i].x, c[i].y, c[i].z };
				float cj[3] = { c[j].x, c[j].y, c[j].z };
				for (int a = 0; a < 3; a++)
				{
					for (int b = 0; b < 3; b++)
					{
						r[a][b] += k * ci[a] * cj[b];
					}
				}
			}
		}
		SymmetricMatrix3 out;
		out.xx = r[0][0]; out.yy = r[1][1]; out.zz = r[2][2];
		out.xy = 0.5f * (r[0][1] + r[1][0]);
		out.xz = 0.5f * (r[0][2] + r[2][0]);
		out.yz = 0.5f * (r[1][2] + r[2][1]);
		return out;
	}

	void AddPart(MassProperties& body, float mass, cr_vec3 centre, const SymmetricMatrix3& inertiaAboutCentre)
	{
		if (!(mass > 0)) return;
		float total = body.mass + mass;
		Vec3 newCentre = (body.centre * body.mass + centre * mass) * (1.0f / total);
		SymmetricMatrix3 a = SumOf(body.inertia, PointInertia(body.mass, body.centre - newCentre));
		SymmetricMatrix3 b = SumOf(inertiaAboutCentre, PointInertia(mass, centre - newCentre));
		body.inertia = SumOf(a, b);
		body.centre = newCentre;
		body.mass = total;
	}

	void AddPointMass(MassProperties& body, float mass, cr_vec3 p)
	{
		AddPart(body, mass, p, SymmetricMatrix3());
	}

	void AddSolidCylinder(MassProperties& body, float mass, cr_vec3 a, cr_vec3 b, float radius)
	{
		Vec3 ab = b - a;
		float length = Length(ab);
		Vec3 centre = (a + b) * 0.5f;
		if (!(length > 1.0e-6f))
		{
			AddPointMass(body, mass, centre);
			return;
		}

		Vec3 u = ab * (1.0f / length);
		float r2 = radius * radius;
		float across = mass * (3.0f * r2 + length * length) / 12.0f;
		float along = 0.5f * mass * r2;
		// across I + (along - across) u u^T
		float k = along - across;
		SymmetricMatrix3 inertia;
		inertia.xx = across + k * u.x * u.x;
		inertia.yy = across + k * u.y * u.y;
		inertia.zz = across + k * u.z * u.z;
		inertia.xy = k * u.x * u.y;
		inertia.xz = k * u.x * u.z;
		inertia.yz = k * u.y * u.z;
		AddPart(body, mass, centre, inertia);
	}

	Vec3 GetRotationVector(cr_quat from, cr_quat to)
	{
		// The turn d with to = d from, taken the short way round
		Quat d = MultiplyQuats(to, ConjugateOf(from));
		if (d.s < 0) d = Quat(-d.v, -d.s);
		float sinHalf = Length(d.v);
		if (sinHalf < 1.0e-7f) return d.v * 2.0f;
		float angle = 2.0f * atan2f(sinHalf, d.s);
		return d.v * (angle / sinHalf);
	}

	void IntegrateOrientation(Quat& orientation, cr_vec3 angularVelocity, float dt)
	{
		// The exact turn of the angular velocity over the step, which keeps a fast spin true where the first order update would drift
		Vec3 r = angularVelocity * dt;
		float angle = Length(r);
		Quat turn;
		if (angle > 1.0e-8f)
		{
			float h = 0.5f * angle;
			turn = Quat(r * (sinf(h) / angle), cosf(h));
		}
		orientation = NormalizedOrIdentity(MultiplyQuats(turn, orientation));
	}

	RigidBodyDriveResult StepDrivenRigidBody(RigidBodyState& state, const MassProperties& body, const RigidBodyDrive& drive, float dt)
	{
		RigidBodyDriveResult result;
		if (!(body.mass > 0) || !(dt > 0)) return result;

		float w = 2.0f * 3.14159265f * max(0.0f, drive.muscle.frequencyHz);
		float z = max(0.0f, drive.muscle.dampingRatio);
		float kp = w * w;          // Per unit mass or inertia
		float kd = 2.0f * z * w;
		float implicit = 1.0f / (1.0f + dt * kd + dt * dt * kp);

		// Linear: the stable PD acceleration, with the position predicted at the end of the step and the damping implicit
		Vec3 positionError = drive.targetPosition - (state.position + state.linearVelocity * dt);
		Vec3 velocityError = drive.targetLinearVelocity - state.linearVelocity;
		Vec3 pdAcceleration = (positionError * kp + velocityError * kd) * implicit;
		Vec3 feedForward = drive.gravity * (-drive.gravityFeedForward * body.mass);
		bool isForceLimited = false;
		Vec3 muscleForce = ClampLength(pdAcceleration * body.mass + feedForward, drive.muscle.maxForce, isForceLimited);

		// Angular: the same in the world space of the body's inertia
		Matrix4x4 rotation;
		Matrix4x4::FromQuat(state.orientation, rotation);
		SymmetricMatrix3 inertia = RotateTensor(body.inertia, rotation);
		Quat predicted = state.orientation;
		IntegrateOrientation(predicted, state.angularVelocity, dt);
		Vec3 angleError = GetRotationVector(predicted, drive.targetOrientation);
		Vec3 spinError = drive.targetAngularVelocity - state.angularVelocity;
		Vec3 pdAngular = (angleError * kp + spinError * kd) * implicit;
		bool isTorqueLimited = false;
		Vec3 muscleTorque = ClampLength(Multiply(inertia, pdAngular), drive.muscle.maxTorque, isTorqueLimited);

		// Newton and Euler, semi-implicit: the velocities, then the pose with the new velocities
		Vec3 force = muscleForce + drive.gravity * body.mass + drive.externalForce;
		state.linearVelocity = state.linearVelocity + force * (dt / body.mass);
		state.position = state.position + state.linearVelocity * dt;

		Vec3 spin = Multiply(inertia, state.angularVelocity);
		Vec3 torque = muscleTorque + drive.externalTorque - Cross(state.angularVelocity, spin);
		SymmetricMatrix3 inverse;
		if (TryInvert(inertia, inverse))
		{
			state.angularVelocity = state.angularVelocity + Multiply(inverse, torque) * dt;
		}
		IntegrateOrientation(state.orientation, state.angularVelocity, dt);

		result.muscleForce = muscleForce;
		result.muscleTorque = muscleTorque;
		result.isForceLimited = isForceLimited;
		result.isTorqueLimited = isTorqueLimited;
		return result;
	}

	Vec3 GetAngularMomentum(const RigidBodyState& state, const MassProperties& body, cr_vec3 about)
	{
		Matrix4x4 rotation;
		Matrix4x4::FromQuat(state.orientation, rotation);
		SymmetricMatrix3 inertia = RotateTensor(body.inertia, rotation);
		return Multiply(inertia, state.angularVelocity) + Cross(state.position - about, state.linearVelocity * body.mass);
	}

	void ApplyPositionCorrection(RigidBodyState& state, cr_vec3 correctedPosition, cr_quat correctedOrientation)
	{
		Vec3 shift = correctedPosition - state.position;
		float d = Length(shift);
		if (d > 1.0e-7f)
		{
			Vec3 n = shift * (1.0f / d);
			float into = Dot(state.linearVelocity, n);
			if (into < 0) state.linearVelocity = state.linearVelocity - n * into;
		}

		Vec3 turn = GetRotationVector(state.orientation, correctedOrientation);
		float a = Length(turn);
		if (a > 1.0e-7f)
		{
			Vec3 n = turn * (1.0f / a);
			float into = Dot(state.angularVelocity, n);
			if (into < 0) state.angularVelocity = state.angularVelocity - n * into;
		}

		state.position = correctedPosition;
		state.orientation = NormalizedOrIdentity(correctedOrientation);
	}

	void StepDampedSpring(float& x, float& velocity, float target, float frequencyHz, float dampingRatio, float acceleration, float dt)
	{
		if (!(dt > 0)) return;
		float w = 2.0f * 3.14159265f * max(0.0f, frequencyHz);
		float kp = w * w;
		float kd = 2.0f * max(0.0f, dampingRatio) * w;
		// v' = v + dt (kp (target - x - dt v') - kd v' + a)
		velocity = (velocity + dt * (kp * (target - x) + acceleration)) / (1.0f + dt * kd + dt * dt * kp);
		x += velocity * dt;
	}

	float GetStoppingDistance(float speed, float deceleration)
	{
		if (!(speed > 0)) return 0;
		if (!(deceleration > 0)) return FLT_MAX;
		return speed * speed / (2.0f * deceleration);
	}

	float GetSpeedToStopWithin(float distance, float deceleration)
	{
		if (!(distance > 0) || !(deceleration > 0)) return 0;
		return sqrtf(2.0f * deceleration * distance);
	}

	float StepSpeedTowards(float speed, float goal, float acceleration, float deceleration, float dt)
	{
		if (!(dt > 0)) return speed;
		if (goal > speed)
		{
			return acceleration > 0 ? min(goal, speed + acceleration * dt) : speed;
		}
		return deceleration > 0 ? max(goal, speed - deceleration * dt) : speed;
	}

	float GetMaxBalancedAcceleration(float centreOfMassHeight, float supportReach, float gravity)
	{
		if (!(centreOfMassHeight > 0) || !(supportReach > 0) || !(gravity > 0)) return 0;
		return gravity * supportReach / centreOfMassHeight;
	}

	Vec3 GetCentreOfMass(const Vec3* points, const float* masses, int32 count)
	{
		Vec3 sum{ 0, 0, 0 };
		float total = 0;
		for (int32 i = 0; i < count; i++)
		{
			sum = sum + points[i] * masses[i];
			total += masses[i];
		}
		return total > 0 ? sum * (1.0f / total) : Vec3{ 0, 0, 0 };
	}

	int32 GetConvexHull(Vec2* points, int32 count, Vec2* hull)
	{
		if (count <= 0) return 0;

		// Insertion sort by x then y: the polygons of feet have a handful of points
		for (int32 i = 1; i < count; i++)
		{
			Vec2 p = points[i];
			int32 j = i - 1;
			while (j >= 0 && (points[j].x > p.x || (points[j].x == p.x && points[j].y > p.y)))
			{
				points[j + 1] = points[j];
				j--;
			}
			points[j + 1] = p;
		}

		if (count < 3)
		{
			for (int32 i = 0; i < count; i++) hull[i] = points[i];
			return count;
		}

		int32 k = 0;
		for (int32 i = 0; i < count; i++)
		{
			while (k >= 2 && Cross2(hull[k - 2], hull[k - 1], points[i]) <= 0) k--;
			hull[k++] = points[i];
		}
		for (int32 i = count - 2, lower = k + 1; i >= 0; i--)
		{
			while (k >= lower && Cross2(hull[k - 2], hull[k - 1], points[i]) <= 0) k--;
			hull[k++] = points[i];
		}
		return k - 1; // The last point is the first again
	}

	bool IsPointInConvexPolygon(cr_vec2 p, const Vec2* polygon, int32 count)
	{
		if (count < 3) return false;
		for (int32 i = 0; i < count; i++)
		{
			cr_vec2 a = polygon[i];
			cr_vec2 b = polygon[(i + 1) % count];
			if (Cross2(a, b, p) < 0) return false;
		}
		return true;
	}

	Vec2 GetClosestPointOfConvexPolygon(cr_vec2 p, const Vec2* polygon, int32 count)
	{
		if (count <= 0 || IsPointInConvexPolygon(p, polygon, count)) return p;

		Vec2 best = polygon[0];
		float bestD2 = 1.0e30f;
		for (int32 i = 0; i < count; i++)
		{
			cr_vec2 a = polygon[i];
			cr_vec2 b = polygon[(i + 1) % count];
			Vec2 ab{ b.x - a.x, b.y - a.y };
			float len2 = ab.x * ab.x + ab.y * ab.y;
			float t = len2 > 1.0e-12f ? clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
			Vec2 q{ a.x + ab.x * t, a.y + ab.y * t };
			float d2 = (p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y);
			if (d2 < bestD2)
			{
				bestD2 = d2;
				best = q;
			}
		}
		return best;
	}
}

namespace Rococo::Maths::Physics
{
	namespace
	{
		[[nodiscard]] bool IsParticleIndex(int32 i, int32 count)
		{
			return i >= 0 && i < count;
		}

		// The column j of the rotation part of m
		[[nodiscard]] Vec3 ColumnOf(cr_m4x4 m, int32 j)
		{
			switch (j)
			{
			case 0: return Vec3{ m.row0.x, m.row1.x, m.row2.x };
			case 1: return Vec3{ m.row0.y, m.row1.y, m.row2.y };
			default: return Vec3{ m.row0.z, m.row1.z, m.row2.z };
			}
		}

		// Moves the child of a segment from the joint to the new unit direction, keeping its length, the joint and child sharing the correction by their inverse masses
		void MoveChildToDirection(PhysicsParticle& joint, PhysicsParticle& child, cr_vec3 unitDirection, float length)
		{
			float wj = joint.inverseMass;
			float wc = child.inverseMass;
			float w = wj + wc;
			if (w <= 0) return;
			Vec3 goal = joint.position + unitDirection * length;
			Vec3 delta = goal - child.position;
			child.position = child.position + delta * (wc / w);
			joint.position = joint.position - delta * (wj / w);
		}
	}

	void IntegrateParticles(PhysicsParticle* particles, int32 count, cr_vec3 acceleration, float dt)
	{
		if (!(dt > 0)) return;
		Vec3 a = acceleration * (dt * dt);
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			p.floorPush = 0;
			if (p.inverseMass <= 0)
			{
				p.previous = p.position;
				continue;
			}
			Vec3 now = p.position;
			p.position = now + (now - p.previous) + a;
			p.previous = now;
		}
	}

	Vec3 GetParticleVelocity(const PhysicsParticle& particle, float dt)
	{
		if (!(dt > 0)) return Vec3{ 0, 0, 0 };
		return (particle.position - particle.previous) * (1.0f / dt);
	}

	void SetParticleVelocity(PhysicsParticle& particle, cr_vec3 velocity, float dt)
	{
		particle.previous = particle.position - velocity * max(dt, 0.0f);
	}

	void SolveParticleLinks(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, bool reverse)
	{
		for (int32 k = 0; k < linkCount; k++)
		{
			int32 i = reverse ? linkCount - 1 - k : k;
			auto& link = links[i];
			if (!IsParticleIndex(link.a, count) || !IsParticleIndex(link.b, count) || link.a == link.b) continue;
			auto& a = particles[link.a];
			auto& b = particles[link.b];
			float w = a.inverseMass + b.inverseMass;
			if (w <= 0) continue;
			Vec3 ab = b.position - a.position;
			float d = Length(ab);
			if (d < 1.0e-7f) continue;
			Vec3 correction = ab * ((d - link.length) / (d * w));
			a.position = a.position + correction * a.inverseMass;
			b.position = b.position - correction * b.inverseMass;
		}
	}

	void SolveParticleSeparations(PhysicsParticle* particles, int32 count, const ParticleSeparation* separations, int32 separationCount)
	{
		for (int32 i = 0; i < separationCount; i++)
		{
			auto& s = separations[i];
			if (!IsParticleIndex(s.a, count) || !IsParticleIndex(s.b, count) || s.a == s.b) continue;
			auto& a = particles[s.a];
			auto& b = particles[s.b];
			float w = a.inverseMass + b.inverseMass;
			if (w <= 0) continue;
			Vec3 ab = b.position - a.position;
			float d2 = LengthSq(ab);
			if (d2 >= s.minDistance * s.minDistance || d2 < 1.0e-12f) continue;
			float d = sqrtf(d2);
			Vec3 correction = ab * ((d - s.minDistance) / (d * w));
			a.position = a.position + correction * a.inverseMass;
			b.position = b.position - correction * b.inverseMass;
		}
	}

	void SolveParticleConeLimit(PhysicsParticle* particles, int32 count, int32 joint, int32 child, cr_vec3 unitAxis, float maxRadians)
	{
		if (!IsParticleIndex(joint, count) || !IsParticleIndex(child, count) || joint == child) return;
		auto& j = particles[joint];
		auto& c = particles[child];
		Vec3 d = c.position - j.position;
		float length = Length(d);
		if (length < 1.0e-6f) return;
		Vec3 u = d * (1.0f / length);
		float cosLimit = cosf(clamp(maxRadians, 0.0f, PI()));
		float cosAngle = Dot(u, unitAxis);
		if (cosAngle >= cosLimit) return;

		// Turn u back towards the axis in their plane, to the edge of the cone
		Vec3 side = u - unitAxis * cosAngle;
		Vec3 sideUnit{ 0, 0, 0 };
		if (!TryNormalize(side, OUT sideUnit, 1.0e-6f))
		{
			// Directly opposite the axis: any perpendicular will do
			sideUnit = NormalizeOr(Cross(unitAxis, fabsf(unitAxis.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
		}
		float sinLimit = sqrtf(max(0.0f, 1.0f - cosLimit * cosLimit));
		MoveChildToDirection(j, c, unitAxis * cosLimit + sideUnit * sinLimit, length);
	}

	void SolveParticleHingeLimit(PhysicsParticle* particles, int32 count, int32 parent, int32 joint, int32 child, cr_vec3 unitHingeAxis, float minRadians, float maxRadians)
	{
		if (!IsParticleIndex(parent, count) || !IsParticleIndex(joint, count) || !IsParticleIndex(child, count)) return;
		auto& p = particles[parent];
		auto& j = particles[joint];
		auto& c = particles[child];

		// The parent segment's direction in the plane of the hinge, and the perpendicular in that plane towards which positive angles bend
		Vec3 parentDir = j.position - p.position;
		parentDir = parentDir - unitHingeAxis * Dot(parentDir, unitHingeAxis);
		Vec3 forward{ 0, 0, 0 };
		if (!TryNormalize(parentDir, OUT forward, 1.0e-6f)) return;
		Vec3 bendDir = Cross(unitHingeAxis, forward);

		Vec3 d = c.position - j.position;
		float length = Length(d);
		if (length < 1.0e-6f) return;

		float x = Dot(d, forward);
		float y = Dot(d, bendDir);
		float angle = atan2f(y, x);
		float clamped = clamp(angle, minRadians, maxRadians);
		Vec3 u = forward * cosf(clamped) + bendDir * sinf(clamped);

		// Off the plane, or out of range: put it back on the plane at the clamped angle
		float offPlane = fabsf(Dot(d, unitHingeAxis));
		if (clamped == angle && offPlane < 1.0e-5f * length) return;
		MoveChildToDirection(j, c, u, length);
	}

	void SolveParticleFloor(PhysicsParticle* particles, int32 count, float floorHeight)
	{
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (p.inverseMass <= 0) continue;
			float lowest = floorHeight + p.radius;
			if (p.position.z < lowest)
			{
				p.floorPush += lowest - p.position.z;
				p.position.z = lowest;
			}
		}
	}

	void ApplyParticleFloorFriction(PhysicsParticle* particles, int32 count, const ParticleFloor& floor, float dt)
	{
		if (!(dt > 0)) return;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (p.inverseMass <= 0 || p.floorPush <= 0) continue;
			Vec3 v = GetParticleVelocity(p, dt);
			float normalSpeed = p.floorPush / dt;
			v.z = max(0.0f, v.z - normalSpeed); // No bounce, and the lift of the floor gives no upward speed, which would launch a particle that started in the floor
			float sliding = sqrtf(v.x * v.x + v.y * v.y);
			float kept = sliding > floor.restingSpeed ? max(0.0f, 1.0f - floor.friction * normalSpeed / sliding) : 0.0f;
			v.x *= kept;
			v.y *= kept;
			SetParticleVelocity(p, v, dt);
		}
	}

	void DampParticleMotion(PhysicsParticle* particles, int32 count, float linearRate, float relativeRate, float dt)
	{
		if (!(dt > 0) || count <= 0) return;
		Vec3 sum{ 0, 0, 0 };
		float total = 0;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (p.inverseMass <= 0) continue;
			float m = 1.0f / p.inverseMass;
			sum = sum + GetParticleVelocity(p, dt) * m;
			total += m;
		}
		if (total <= 0) return;
		Vec3 mean = sum * (1.0f / total);
		float keepMean = linearRate > 0 ? expf(-linearRate * dt) : 1.0f;
		float keepRelative = relativeRate > 0 ? expf(-relativeRate * dt) : 1.0f;
		Vec3 newMean = mean * keepMean;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (p.inverseMass <= 0) continue;
			Vec3 v = GetParticleVelocity(p, dt);
			SetParticleVelocity(p, newMean + (v - mean) * keepRelative, dt);
		}
	}

	void DampParticleGroupMotion(PhysicsParticle* particles, int32 count, const int32* group, int32 groupCount, float relativeRate, float dt)
	{
		if (!(dt > 0) || !(relativeRate > 0) || group == nullptr || groupCount < 2) return;
		Vec3 sum{ 0, 0, 0 };
		float total = 0;
		for (int32 k = 0; k < groupCount; k++)
		{
			int32 i = group[k];
			if (i < 0 || i >= count || particles[i].inverseMass <= 0) continue;
			float m = 1.0f / particles[i].inverseMass;
			sum = sum + GetParticleVelocity(particles[i], dt) * m;
			total += m;
		}
		if (total <= 0) return;
		Vec3 mean = sum * (1.0f / total);
		float keep = expf(-relativeRate * dt);
		for (int32 k = 0; k < groupCount; k++)
		{
			int32 i = group[k];
			if (i < 0 || i >= count || particles[i].inverseMass <= 0) continue;
			Vec3 v = GetParticleVelocity(particles[i], dt);
			SetParticleVelocity(particles[i], mean + (v - mean) * keep, dt);
		}
	}

	float GetMaxParticleSpeed(const PhysicsParticle* particles, int32 count, float dt)
	{
		if (!(dt > 0)) return 0;
		float fastest = 0;
		for (int32 i = 0; i < count; i++)
		{
			if (particles[i].inverseMass <= 0) continue;
			fastest = max(fastest, Length(particles[i].position - particles[i].previous) / dt);
		}
		return fastest;
	}

	void ClampParticleSpeeds(PhysicsParticle* particles, int32 count, float maxSpeed, float dt)
	{
		if (!(dt > 0) || !(maxSpeed > 0)) return;
		float maxStep = maxSpeed * dt;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (p.inverseMass <= 0) continue;
			Vec3 step = p.position - p.previous;
			float length = Length(step);
			if (length > maxStep && isfinite(length)) p.previous = p.position - step * (maxStep / length);
		}
	}

	namespace
	{
		// a and b lose their relative velocity along the unit n: all of it if bilateral, else only that which closes along n (b moving towards -n from a)
		void StopRelativeVelocity(PhysicsParticle& a, PhysicsParticle& b, cr_vec3 n, bool isBilateral, float dt)
		{
			float w = a.inverseMass + b.inverseMass;
			if (w <= 0) return;
			Vec3 va = GetParticleVelocity(a, dt);
			Vec3 vb = GetParticleVelocity(b, dt);
			float along = Dot(vb - va, n);
			if (!isBilateral && along >= 0) return;
			float lambda = -along / w;
			if (a.inverseMass > 0) SetParticleVelocity(a, va - n * (lambda * a.inverseMass), dt);
			if (b.inverseMass > 0) SetParticleVelocity(b, vb + n * (lambda * b.inverseMass), dt);
		}

		[[nodiscard]] bool IsOnFloor(const PhysicsParticle& p, const ParticleFloor& floor, float tolerance)
		{
			return p.inverseMass > 0 && p.position.z <= floor.height + p.radius + tolerance;
		}
	}

	void CarryParticleCorrections(PhysicsParticle* particles, int32 count, const Vec3* positionsBefore)
	{
		if (positionsBefore == nullptr) return;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			p.previous = p.previous + (p.position - positionsBefore[i]);
		}
	}

	void SolveParticleLinkVelocities(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, float dt)
	{
		if (!(dt > 0)) return;
		for (int32 i = 0; i < linkCount; i++)
		{
			auto& link = links[i];
			if (!IsParticleIndex(link.a, count) || !IsParticleIndex(link.b, count) || link.a == link.b) continue;
			auto& a = particles[link.a];
			auto& b = particles[link.b];
			Vec3 n{ 0, 0, 0 };
			if (!TryNormalize(b.position - a.position, OUT n, 1.0e-7f)) continue;
			StopRelativeVelocity(a, b, n, true, dt);
		}
	}

	void SolveParticleSeparationVelocities(PhysicsParticle* particles, int32 count, const ParticleSeparation* separations, int32 separationCount, float tolerance, float dt)
	{
		if (!(dt > 0)) return;
		for (int32 i = 0; i < separationCount; i++)
		{
			auto& s = separations[i];
			if (!IsParticleIndex(s.a, count) || !IsParticleIndex(s.b, count) || s.a == s.b) continue;
			auto& a = particles[s.a];
			auto& b = particles[s.b];
			Vec3 ab = b.position - a.position;
			float reach = s.minDistance + tolerance;
			if (LengthSq(ab) > reach * reach) continue;
			Vec3 n{ 0, 0, 0 };
			if (!TryNormalize(ab, OUT n, 1.0e-6f)) continue;
			StopRelativeVelocity(a, b, n, false, dt);
		}
	}

	void SolveParticleRigidVelocities(PhysicsParticle* particles, int32 count, const int32* group, int32 groupCount, float dt)
	{
		if (!(dt > 0) || group == nullptr || groupCount < 2) return;

		float total = 0;
		int32 freeCount = 0;
		Vec3 centre{ 0, 0, 0 };
		Vec3 momentum{ 0, 0, 0 };
		for (int32 k = 0; k < groupCount; k++)
		{
			int32 i = group[k];
			if (!IsParticleIndex(i, count) || particles[i].inverseMass <= 0) continue;
			float m = 1.0f / particles[i].inverseMass;
			centre = centre + particles[i].position * m;
			momentum = momentum + GetParticleVelocity(particles[i], dt) * m;
			total += m;
			freeCount++;
		}
		if (freeCount < 2 || total <= 0) return;
		centre = centre * (1.0f / total);
		Vec3 mean = momentum * (1.0f / total);

		// Angular momentum and inertia about the centre of mass
		Vec3 angularMomentum{ 0, 0, 0 };
		SymmetricMatrix3 inertia;
		for (int32 k = 0; k < groupCount; k++)
		{
			int32 i = group[k];
			if (!IsParticleIndex(i, count) || particles[i].inverseMass <= 0) continue;
			float m = 1.0f / particles[i].inverseMass;
			Vec3 r = particles[i].position - centre;
			angularMomentum = angularMomentum + Cross(r, GetParticleVelocity(particles[i], dt) - mean) * m;
			inertia.xx += m * (r.y * r.y + r.z * r.z);
			inertia.yy += m * (r.x * r.x + r.z * r.z);
			inertia.zz += m * (r.x * r.x + r.y * r.y);
			inertia.xy -= m * r.x * r.y;
			inertia.xz -= m * r.x * r.z;
			inertia.yz -= m * r.y * r.z;
		}

		// Points on a line have no inertia about it: a whisker on the diagonal keeps the tensor invertible, and gives no spin about that line
		float trace = inertia.xx + inertia.yy + inertia.zz;
		Vec3 omega{ 0, 0, 0 };
		if (trace > 1.0e-9f)
		{
			float whisker = 1.0e-6f * trace;
			inertia.xx += whisker;
			inertia.yy += whisker;
			inertia.zz += whisker;
			SymmetricMatrix3 inverse;
			if (TryInvert(inertia, OUT inverse)) omega = Multiply(inverse, angularMomentum);
		}

		for (int32 k = 0; k < groupCount; k++)
		{
			int32 i = group[k];
			if (!IsParticleIndex(i, count) || particles[i].inverseMass <= 0) continue;
			SetParticleVelocity(particles[i], mean + Cross(omega, particles[i].position - centre), dt);
		}
	}

	void SolveParticleConeLimitVelocity(PhysicsParticle* particles, int32 count, int32 joint, int32 child, cr_vec3 unitAxis, float maxRadians, float toleranceRadians, float dt)
	{
		if (!(dt > 0) || !IsParticleIndex(joint, count) || !IsParticleIndex(child, count) || joint == child) return;
		auto& j = particles[joint];
		auto& c = particles[child];
		Vec3 u{ 0, 0, 0 };
		if (!TryNormalize(c.position - j.position, OUT u, 1.0e-6f)) return;
		float cosAngle = clamp(Dot(u, unitAxis), -1.0f, 1.0f);
		float angle = acosf(cosAngle);
		if (angle < clamp(maxRadians, 0.0f, PI()) - toleranceRadians) return;

		Vec3 sideUnit{ 0, 0, 0 };
		if (!TryNormalize(u - unitAxis * cosAngle, OUT sideUnit, 1.0e-6f)) return;

		// Inward: the way u turns as its angle from the axis shrinks
		Vec3 inward = unitAxis * sinf(angle) - sideUnit * cosAngle;
		StopRelativeVelocity(j, c, inward, false, dt);
	}

	void SolveParticleHingeLimitVelocity(PhysicsParticle* particles, int32 count, int32 parent, int32 joint, int32 child, cr_vec3 unitHingeAxis, float minRadians, float maxRadians, float toleranceRadians, float dt)
	{
		if (!(dt > 0) || !IsParticleIndex(parent, count) || !IsParticleIndex(joint, count) || !IsParticleIndex(child, count)) return;
		auto& p = particles[parent];
		auto& j = particles[joint];
		auto& c = particles[child];

		Vec3 parentDir = j.position - p.position;
		parentDir = parentDir - unitHingeAxis * Dot(parentDir, unitHingeAxis);
		Vec3 forward{ 0, 0, 0 };
		if (!TryNormalize(parentDir, OUT forward, 1.0e-6f)) return;
		Vec3 bendDir = Cross(unitHingeAxis, forward);

		Vec3 d = c.position - j.position;
		if (LengthSq(d) < 1.0e-12f) return;

		// The child turns only about the hinge
		StopRelativeVelocity(j, c, unitHingeAxis, true, dt);

		float angle = atan2f(Dot(d, bendDir), Dot(d, forward));
		Vec3 bending = bendDir * cosf(angle) - forward * sinf(angle); // The way the child moves as the angle grows
		if (angle >= maxRadians - toleranceRadians)
		{
			StopRelativeVelocity(j, c, -bending, false, dt);
		}
		else if (angle <= minRadians + toleranceRadians)
		{
			StopRelativeVelocity(j, c, bending, false, dt);
		}
	}

	void SolveParticleFloorVelocities(PhysicsParticle* particles, int32 count, const ParticleFloor& floor, float tolerance, float dt)
	{
		if (!(dt > 0)) return;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (!IsOnFloor(p, floor, tolerance)) continue;
			Vec3 v = GetParticleVelocity(p, dt);
			if (v.z >= 0) continue;
			float normalSpeed = -v.z;
			v.z = 0;
			float slide = sqrtf(v.x * v.x + v.y * v.y);
			if (slide > 0)
			{
				float keep = max(0.0f, 1.0f - floor.friction * normalSpeed / slide);
				v.x *= keep;
				v.y *= keep;
			}
			SetParticleVelocity(p, v, dt);
		}
	}

	void StopRestingParticles(PhysicsParticle* particles, int32 count, const ParticleFloor& floor, float tolerance, float dt)
	{
		if (!(dt > 0)) return;
		for (int32 i = 0; i < count; i++)
		{
			auto& p = particles[i];
			if (!IsOnFloor(p, floor, tolerance)) continue;
			Vec3 v = GetParticleVelocity(p, dt);
			if (v.z > 0 || v.x * v.x + v.y * v.y >= floor.restingSpeed * floor.restingSpeed) continue;
			SetParticleVelocity(p, Vec3{ 0, 0, 0 }, dt);
		}
	}

	Matrix4x4 GetBestFitRotation(const Vec3* restOffsets, const Vec3* offsets, const float* weights, int32 count, cr_m4x4 guess, int32 iterations)
	{
		if (count < 2) return guess;

		// The covariance A = sum w (offset)(rest offset)^T, by columns
		Vec3 a[3] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
		for (int32 k = 0; k < count; k++)
		{
			float w = weights ? weights[k] : 1.0f;
			Vec3 x = offsets[k] * w;
			auto& r = restOffsets[k];
			a[0] = a[0] + x * r.x;
			a[1] = a[1] + x * r.y;
			a[2] = a[2] + x * r.z;
		}

		Matrix4x4 rotation = guess;
		rotation.row0.w = rotation.row1.w = rotation.row2.w = 0;
		rotation.row3 = Vec4{ 0, 0, 0, 1 };
		for (int32 i = 0; i < clamp(iterations, 1, 64); i++)
		{
			Vec3 r0 = ColumnOf(rotation, 0);
			Vec3 r1 = ColumnOf(rotation, 1);
			Vec3 r2 = ColumnOf(rotation, 2);
			Vec3 torque = Cross(r0, a[0]) + Cross(r1, a[1]) + Cross(r2, a[2]);
			float scale = fabsf(Dot(r0, a[0]) + Dot(r1, a[1]) + Dot(r2, a[2])) + 1.0e-9f;
			Vec3 omega = torque * (1.0f / scale);
			float w = Length(omega);
			if (!(w > 1.0e-7f) || !isfinite(w)) break;
			rotation = Kinematics::RotationAboutAxis(omega * (1.0f / w), w) * rotation;
		}
		return rotation;
	}

	void SolveParticleRigidShape(PhysicsParticle* particles, int32 count, const int32* indices, const Vec3* restOffsets, const float* weights, int32 shapeCount, Matrix4x4& rotation, Vec3* scratch, int32 iterations)
	{
		if (shapeCount < 2 || !particles || !indices || !restOffsets || !weights || !scratch) return;

		Vec3 centre{ 0, 0, 0 };
		float total = 0;
		for (int32 k = 0; k < shapeCount; k++)
		{
			if (!IsParticleIndex(indices[k], count) || !(weights[k] > 0)) return;
			centre = centre + particles[indices[k]].position * weights[k];
			total += weights[k];
		}
		centre = centre * (1.0f / total);

		for (int32 k = 0; k < shapeCount; k++)
		{
			scratch[k] = particles[indices[k]].position - centre;
		}

		rotation = GetBestFitRotation(restOffsets, scratch, weights, shapeCount, rotation, iterations);

		for (int32 k = 0; k < shapeCount; k++)
		{
			auto& p = particles[indices[k]];
			if (p.inverseMass <= 0) continue;
			p.position = centre + TransformDirection(rotation, restOffsets[k]);
		}
	}

	int32 GetParticleGridLinkCount(int32 columns, int32 rows, EParticleGridLinks kind)
	{
		if (columns < 2 || rows < 2) return 0;
		switch (kind)
		{
		case EParticleGridLinks::Structural: return (columns - 1) * rows + columns * (rows - 1);
		case EParticleGridLinks::Shear: return 2 * (columns - 1) * (rows - 1);
		case EParticleGridLinks::Bend: return max(0, columns - 2) * rows + columns * max(0, rows - 2);
		default: return 0;
		}
	}

	int32 MakeParticleGridLinks(const PhysicsParticle* particles, int32 columns, int32 rows, EParticleGridLinks kind, ParticleLink* links, int32 capacity)
	{
		if (!particles || !links || capacity <= 0 || columns < 2 || rows < 2) return 0;

		int32 written = 0;
		auto add = [&](int32 c0, int32 r0, int32 c1, int32 r1)
		{
			if (written >= capacity || c1 < 0 || c1 >= columns || r1 < 0 || r1 >= rows) return;
			int32 a = r0 * columns + c0;
			int32 b = r1 * columns + c1;
			auto& link = links[written++];
			link.a = a;
			link.b = b;
			link.length = Length(particles[b].position - particles[a].position);
		};

		for (int32 r = 0; r < rows; r++)
		{
			for (int32 c = 0; c < columns; c++)
			{
				switch (kind)
				{
				case EParticleGridLinks::Structural:
					add(c, r, c + 1, r);
					add(c, r, c, r + 1);
					break;
				case EParticleGridLinks::Shear:
					add(c, r, c + 1, r + 1);
					add(c, r, c - 1, r + 1);
					break;
				case EParticleGridLinks::Bend:
					add(c, r, c + 2, r);
					add(c, r, c, r + 2);
					break;
				default:
					break;
				}
			}
		}
		return written;
	}

	void SolveParticleLinksSoft(PhysicsParticle* particles, int32 count, const ParticleLink* links, int32 linkCount, float stiffness)
	{
		if (!(stiffness > 0)) return;
		float k = min(stiffness, 1.0f);
		for (int32 i = 0; i < linkCount; i++)
		{
			auto& link = links[i];
			if (!IsParticleIndex(link.a, count) || !IsParticleIndex(link.b, count) || link.a == link.b) continue;
			auto& a = particles[link.a];
			auto& b = particles[link.b];
			float w = a.inverseMass + b.inverseMass;
			if (w <= 0) continue;
			Vec3 ab = b.position - a.position;
			float d = Length(ab);
			if (d < 1.0e-7f) continue;
			Vec3 correction = ab * (k * (d - link.length) / (d * w));
			a.position = a.position + correction * a.inverseMass;
			b.position = b.position - correction * b.inverseMass;
		}
	}

	int32 MakeParticleGridTriangles(int32 columns, int32 rows, ParticleTriangle* triangles, int32 capacity)
	{
		if (!triangles || capacity <= 0 || columns < 2 || rows < 2) return 0;
		int32 written = 0;
		for (int32 r = 0; r + 1 < rows; r++)
		{
			for (int32 c = 0; c + 1 < columns; c++)
			{
				int32 p00 = r * columns + c;
				int32 p10 = p00 + 1;
				int32 p01 = p00 + columns;
				int32 p11 = p01 + 1;
				if (written < capacity) triangles[written++] = ParticleTriangle{ p00, p10, p01 };
				if (written < capacity) triangles[written++] = ParticleTriangle{ p10, p11, p01 };
			}
		}
		return written;
	}

	void GetParticleTriangleNormals(const PhysicsParticle* particles, int32 count, const ParticleTriangle* triangles, int32 triangleCount, Vec3* normals, cr_vec3 fallback)
	{
		if (!particles || !normals || count <= 0) return;
		for (int32 i = 0; i < count; i++) normals[i] = Vec3{ 0, 0, 0 };
		for (int32 t = 0; t < triangleCount; t++)
		{
			auto& tri = triangles[t];
			if (!IsParticleIndex(tri.a, count) || !IsParticleIndex(tri.b, count) || !IsParticleIndex(tri.c, count)) continue;
			Vec3 pa = particles[tri.a].position;
			Vec3 n = Cross(particles[tri.b].position - pa, particles[tri.c].position - pa); // Twice the area, so the sum is area weighted
			normals[tri.a] = normals[tri.a] + n;
			normals[tri.b] = normals[tri.b] + n;
			normals[tri.c] = normals[tri.c] + n;
		}
		for (int32 i = 0; i < count; i++)
		{
			float length = Length(normals[i]);
			normals[i] = (length > 1.0e-12f && isfinite(length)) ? normals[i] * (1.0f / length) : fallback;
		}
	}

	void ApplyParticleTriangleWind(PhysicsParticle* particles, int32 count, const ParticleTriangle* triangles, int32 triangleCount, const Vec3* particleWinds, const AerodynamicSettings& air, float dt)
	{
		if (!(dt > 0) || !particles || !triangles || !particleWinds) return;
		float dt2 = dt * dt;
		float oneThirdOverDt = 1.0f / (3.0f * dt);
		for (int32 t = 0; t < triangleCount; t++)
		{
			auto& tri = triangles[t];
			if (!IsParticleIndex(tri.a, count) || !IsParticleIndex(tri.b, count) || !IsParticleIndex(tri.c, count)) continue;
			auto& a = particles[tri.a];
			auto& b = particles[tri.b];
			auto& c = particles[tri.c];
			Vec3 cross = Cross(b.position - a.position, c.position - a.position);
			float twiceArea = Length(cross);
			if (!(twiceArea > 1.0e-12f)) continue;
			Vec3 n = cross * (1.0f / twiceArea);
			float area = 0.5f * twiceArea;

			Vec3 velocity = ((a.position - a.previous) + (b.position - b.previous) + (c.position - c.previous)) * oneThirdOverDt;
			Vec3 w = (particleWinds[tri.a] + particleWinds[tri.b] + particleWinds[tri.c]) * (1.0f / 3.0f) - velocity;
			float wn = Dot(w, n);
			Vec3 wt = w - n * wn;
			Vec3 force = (n * (air.normalCoefficient * fabsf(wn) * wn) + wt * (air.tangentCoefficient * Length(wt))) * (0.5f * air.airDensity * area);
			if (!isfinite(force.x) || !isfinite(force.y) || !isfinite(force.z)) continue;
			Vec3 share = force * ((1.0f / 3.0f) * dt2);
			a.position = a.position + share * a.inverseMass;
			b.position = b.position + share * b.inverseMass;
			c.position = c.position + share * c.inverseMass;
		}
	}

	void SolveParticleCapsules(PhysicsParticle* particles, int32 count, const ParticleCapsule* capsules, int32 capsuleCount, float friction)
	{
		if (!particles || !capsules) return;
		float mu = max(0.0f, friction);
		for (int32 k = 0; k < capsuleCount; k++)
		{
			auto& capsule = capsules[k];
			Vec3 axis = capsule.b - capsule.a;
			float axisLengthSq = LengthSq(axis);
			for (int32 i = 0; i < count; i++)
			{
				auto& p = particles[i];
				if (p.inverseMass <= 0) continue;
				float s = axisLengthSq > 1.0e-12f ? clamp(Dot(p.position - capsule.a, axis) / axisLengthSq, 0.0f, 1.0f) : 0.0f;
				Vec3 nearest = capsule.a + axis * s;
				Vec3 away = p.position - nearest;
				float reach = capsule.radius + p.radius;
				float distanceSq = LengthSq(away);
				if (distanceSq >= reach * reach || distanceSq < 1.0e-14f) continue;

				float distance = sqrtf(distanceSq);
				Vec3 n = away * (1.0f / distance);
				float depth = reach - distance;
				float speedIn = max(0.0f, -Dot(p.position - p.previous, n)); // Into the surface over the substep, as a distance

				p.position = p.position + n * depth;

				// Inelastic: none of the step is kept into or out of the surface
				Vec3 step = p.position - p.previous;
				float normalStep = Dot(step, n);
				Vec3 slide = step - n * normalStep;
				float sliding = Length(slide);
				float grip = mu * (depth + speedIn);
				float kept = sliding > grip ? (sliding - grip) / sliding : 0.0f;
				p.previous = p.position - slide * kept;
			}
		}
	}

	Vec3 GetGustingWindVelocity(const GustingWind& wind, cr_vec3 p, float time)
	{
		float gust = clamp(wind.gustiness, 0.0f, 1.0f);
		constexpr float TWO_PI = 6.28318531f;

		// Three incommensurate swells, so the gusts never repeat in a way the eye can see
		float swell = 0.45f * sinf(TWO_PI * 0.23f * time) + 0.30f * sinf(TWO_PI * 0.61f * time + 1.3f) + 0.15f * sinf(TWO_PI * 1.7f * time + 0.4f);
		float factor = max(0.0f, 1.0f + gust * swell);
		Radians veer = (12_degrees).ToRadians();
		float yaw = wind.yaw.radians + gust * veer.radians * sinf(TWO_PI * 0.11f * time + 0.7f);
		Vec3 steady = Vec3{ cosf(yaw), sinf(yaw), 0 } * (wind.speed * factor);

		float turbulence = max(0.0f, wind.turbulence) * (0.25f + gust) * fabsf(wind.speed);
		if (turbulence <= 0) return steady;
		Vec3 swirl = Rococo::Maths::Particles::GetCurlNoise(p * wind.turbulenceScale, 1.3f * time);
		return steady + swirl * turbulence;
	}
}

namespace Rococo::Maths::Triangulation
{
	namespace
	{
		double Orient(Vec2 a, Vec2 b, Vec2 c)
		{
			return ((double)b.x - a.x) * ((double)c.y - a.y) - ((double)b.y - a.y) * ((double)c.x - a.x);
		}

		// True if d is strictly inside the circle through a, b and c, which run anticlockwise
		bool IsInCircumcircle(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
		{
			double ax = (double)a.x - d.x, ay = (double)a.y - d.y;
			double bx = (double)b.x - d.x, by = (double)b.y - d.y;
			double cx = (double)c.x - d.x, cy = (double)c.y - d.y;
			double det = (ax * ax + ay * ay) * (bx * cy - cx * by) - (bx * bx + by * by) * (ax * cy - cx * ay) + (cx * cx + cy * cy) * (ax * by - bx * ay);
			return det > 1.0e-18;
		}

		uint64 DirectedKey(int32 u, int32 v)
		{
			return ((uint64)(uint32)u << 32) | (uint64)(uint32)v;
		}

		uint64 UndirectedKey(int32 u, int32 v)
		{
			return u < v ? DirectedKey(u, v) : DirectedKey(v, u);
		}

		struct Mesher
		{
			const Vec2* points;
			std::vector<IndexTriangle> triangles;
			std::unordered_map<uint64, int32> edgeOwners; // Directed edge u->v, as it runs in its anticlockwise triangle, to the triangle
			std::unordered_set<uint64> constrained;       // Undirected boundary edges, never flipped
			std::vector<std::pair<int32, int32>> pending; // Edges to make Delaunay

			explicit Mesher(const Vec2* _points) : points(_points) {}

			void Register(int32 t)
			{
				auto& tri = triangles[t];
				edgeOwners[DirectedKey(tri.a, tri.b)] = t;
				edgeOwners[DirectedKey(tri.b, tri.c)] = t;
				edgeOwners[DirectedKey(tri.c, tri.a)] = t;
			}

			void Unregister(int32 t)
			{
				auto& tri = triangles[t];
				const uint64 keys[3] = { DirectedKey(tri.a, tri.b), DirectedKey(tri.b, tri.c), DirectedKey(tri.c, tri.a) };
				for (uint64 key : keys)
				{
					auto i = edgeOwners.find(key);
					if (i != edgeOwners.end() && i->second == t) edgeOwners.erase(i);
				}
			}

			int32 Add(int32 a, int32 b, int32 c)
			{
				int32 t = (int32)triangles.size();
				triangles.push_back(IndexTriangle{ a, b, c });
				Register(t);
				return t;
			}

			void Set(int32 t, int32 a, int32 b, int32 c)
			{
				Unregister(t);
				triangles[t] = IndexTriangle{ a, b, c };
				Register(t);
			}

			int32 Owner(int32 u, int32 v) const
			{
				auto i = edgeOwners.find(DirectedKey(u, v));
				return i == edgeOwners.end() ? -1 : i->second;
			}

			// The corner of the triangle that is neither u nor v
			int32 Apex(int32 t, int32 u, int32 v) const
			{
				auto& tri = triangles[t];
				if (tri.a != u && tri.a != v) return tri.a;
				if (tri.b != u && tri.b != v) return tri.b;
				return tri.c;
			}

			void Push(int32 u, int32 v)
			{
				pending.push_back(std::make_pair(u, v));
			}

			// Lawson's flips: each pending edge that is not a boundary edge and fails the empty circle test is swapped for the other diagonal of its quad, if the quad is convex
			void Legalize()
			{
				int32 guard = 64 * (int32)triangles.size() + 1024;
				while (!pending.empty() && guard-- > 0)
				{
					auto e = pending.back();
					pending.pop_back();
					int32 u = e.first;
					int32 v = e.second;
					if (constrained.find(UndirectedKey(u, v)) != constrained.end()) continue;

					int32 t1 = Owner(u, v);
					int32 t2 = Owner(v, u);
					if (t1 < 0 || t2 < 0) continue;

					int32 c = Apex(t1, u, v);
					int32 d = Apex(t2, u, v);
					Vec2 pu = points[u], pv = points[v], pc = points[c], pd = points[d];
					if (!IsInCircumcircle(pu, pv, pc, pd)) continue;

					// The new diagonal c-d must cross u-v: u and v strictly either side of it
					double su = Orient(pc, pd, pu);
					double sv = Orient(pc, pd, pv);
					if (!((su > 0 && sv < 0) || (su < 0 && sv > 0))) continue;

					// t1 is (u, v, c), t2 is (v, u, d), the quad u, d, v, c anticlockwise. The flip makes (u, d, c) and (d, v, c)
					Set(t1, u, d, c);
					Set(t2, d, v, c);
					Push(u, d);
					Push(d, v);
					Push(v, c);
					Push(c, u);
				}
				pending.clear();
			}

			// The triangle containing p, and the edge it lies on, if any. Returns -1 if none contains it
			int32 Locate(Vec2 p, double tolerance, int32& edgeU, int32& edgeV) const
			{
				edgeU = edgeV = -1;
				for (int32 t = 0; t < (int32)triangles.size(); t++)
				{
					auto& tri = triangles[t];
					Vec2 a = points[tri.a], b = points[tri.b], c = points[tri.c];
					double area = Orient(a, b, c);
					if (area <= 0) continue;
					double wa = Orient(b, c, p) / area;
					double wb = Orient(c, a, p) / area;
					double wc = Orient(a, b, p) / area;
					if (wa < -tolerance || wb < -tolerance || wc < -tolerance) continue;
					if (fabs(wc) <= tolerance) { edgeU = tri.a; edgeV = tri.b; }
					else if (fabs(wa) <= tolerance) { edgeU = tri.b; edgeV = tri.c; }
					else if (fabs(wb) <= tolerance) { edgeU = tri.c; edgeV = tri.a; }
					return t;
				}
				return -1;
			}

			bool Insert(int32 index, double tolerance)
			{
				Vec2 p = points[index];
				int32 u = -1, v = -1;
				int32 t = Locate(p, tolerance, u, v);
				if (t < 0) return false;

				auto tri = triangles[t];
				const int32 corners[3] = { tri.a, tri.b, tri.c };
				for (int32 corner : corners)
				{
					Vec2 q = points[corner];
					if (fabs((double)q.x - p.x) <= 1.0e-7 && fabs((double)q.y - p.y) <= 1.0e-7) return false;
				}

				if (u < 0)
				{
					Set(t, tri.a, tri.b, index);
					Add(tri.b, tri.c, index);
					Add(tri.c, tri.a, index);
					Push(tri.a, tri.b);
					Push(tri.b, tri.c);
					Push(tri.c, tri.a);
				}
				else
				{
					if (constrained.find(UndirectedKey(u, v)) != constrained.end()) return false; // On the boundary: it would split a seam edge
					int32 c = Apex(t, u, v);
					int32 t2 = Owner(v, u);
					Set(t, u, index, c);
					Add(index, v, c);
					Push(v, c);
					Push(c, u);
					if (t2 >= 0)
					{
						int32 d = Apex(t2, u, v);
						Set(t2, v, index, d);
						Add(index, u, d);
						Push(u, d);
						Push(d, v);
					}
				}

				Legalize();
				return true;
			}
		};
	}

	float GetPolygonSignedArea(const Vec2* ring, int32 count)
	{
		if (ring == nullptr || count < 3) return 0;
		double sum = 0;
		for (int32 i = 0; i < count; i++)
		{
			Vec2 a = ring[i];
			Vec2 b = ring[(i + 1) % count];
			sum += (double)a.x * b.y - (double)b.x * a.y;
		}
		return (float)sum;
	}

	bool IsPointInPolygon(const Vec2* ring, int32 count, Vec2 p)
	{
		if (ring == nullptr || count < 3) return false;
		bool isInside = false;
		for (int32 i = 0, j = count - 1; i < count; j = i++)
		{
			Vec2 a = ring[i];
			Vec2 b = ring[j];
			if ((a.y > p.y) != (b.y > p.y))
			{
				float x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
				if (p.x < x) isInside = !isInside;
			}
		}
		return isInside;
	}

	float GetDistanceToPolygonBoundary(const Vec2* ring, int32 count, Vec2 p)
	{
		if (ring == nullptr || count < 2) return FLT_MAX;
		float best = FLT_MAX;
		for (int32 i = 0; i < count; i++)
		{
			Vec2 a = ring[i];
			Vec2 b = ring[(i + 1) % count];
			Vec2 ab = b - a;
			float lengthSq = Dot(ab, ab);
			float t = lengthSq > 0 ? clamp(Dot(p - a, ab) / lengthSq, 0.0f, 1.0f) : 0.0f;
			Vec2 nearest = a + ab * t;
			Vec2 gap = p - nearest;
			best = min(best, sqrtf(Dot(gap, gap)));
		}
		return best;
	}

	int32 MakePolygonInteriorLattice(const Vec2* ring, int32 count, float spacing, float margin, Vec2* points, int32 capacity)
	{
		if (ring == nullptr || count < 3 || spacing <= 0 || points == nullptr || capacity <= 0) return 0;

		Vec2 lo = ring[0];
		Vec2 hi = ring[0];
		for (int32 i = 1; i < count; i++)
		{
			lo.x = min(lo.x, ring[i].x);
			lo.y = min(lo.y, ring[i].y);
			hi.x = max(hi.x, ring[i].x);
			hi.y = max(hi.y, ring[i].y);
		}

		float rowStep = spacing * 0.8660254f;
		int32 rows = (int32)((hi.y - lo.y) / rowStep) + 1;
		int32 columns = (int32)((hi.x - lo.x) / spacing) + 2;

		// Centre the lattice in the box so a symmetrical piece gets a symmetrical lattice
		float y0 = lo.y + 0.5f * ((hi.y - lo.y) - (rows - 1) * rowStep);
		// Columns are laid out from the x centre of the box outwards, so a piece symmetrical about that centre gets interior
		// points symmetrical about it on every row: an even row has a column on the centre and columns a spacing apart either
		// side, an odd row has columns half a spacing either side of it and a spacing apart from there. Laid out from one end
		// of the box, the columns of a row fall symmetrically only for some widths, and a lattice shifted by a quarter spacing
		// to centre its stagger is never symmetrical, which showed as an asymmetric grid on the back of a fitted shirt
		float centreX = (lo.x + hi.x) * 0.5f;
		int32 halfColumns = columns / 2 + 1;

		int32 written = 0;
		for (int32 row = 0; row < rows; row++)
		{
			float y = y0 + row * rowStep;
			float shift = (row & 1) ? 0.5f * spacing : 0.0f;
			for (int32 column = -halfColumns; column <= halfColumns; column++)
			{
				Vec2 p{ centreX + shift + column * spacing, y };
				if (!IsPointInPolygon(ring, count, p)) continue;
				if (GetDistanceToPolygonBoundary(ring, count, p) < margin) continue;
				if (written >= capacity) return written;
				points[written++] = p;
			}
		}

		return written;
	}

	int32 GetPolygonTriangleCapacity(int32 boundaryCount, int32 interiorCount)
	{
		if (boundaryCount < 3) return 0;
		return boundaryCount - 2 + 2 * max(0, interiorCount);
	}

	int32 TriangulatePolygon(const Vec2* points, int32 boundaryCount, int32 pointCount, IndexTriangle* triangles, int32 capacity, bool* usedPoints)
	{
		if (points == nullptr || boundaryCount < 3)
		{
			Throw(0, "%s: a polygon needs at least three boundary points", __FUNCTION__);
		}

		if (pointCount < boundaryCount) pointCount = boundaryCount;

		if (triangles == nullptr || capacity < GetPolygonTriangleCapacity(boundaryCount, pointCount - boundaryCount))
		{
			Throw(0, "%s: capacity %d is less than the %d triangles it may need", __FUNCTION__, capacity, GetPolygonTriangleCapacity(boundaryCount, pointCount - boundaryCount));
		}

		// The boundary anticlockwise
		std::vector<int32> ring((size_t)boundaryCount);
		bool isClockwise = GetPolygonSignedArea(points, boundaryCount) < 0;
		for (int32 i = 0; i < boundaryCount; i++)
		{
			ring[i] = isClockwise ? boundaryCount - 1 - i : i;
		}

		Mesher mesher(points);
		for (int32 i = 0; i < boundaryCount; i++)
		{
			mesher.constrained.insert(UndirectedKey(i, (i + 1) % boundaryCount));
		}

		// Ear clipping. An ear is a strictly convex corner whose triangle holds no other boundary point, not even on its edges, so a straight run is clipped from its ends, keeping every point
		while (ring.size() > 3)
		{
			int32 n = (int32)ring.size();
			int32 bestEar = -1;
			double bestQuality = -1;
			for (int32 i = 0; i < n; i++)
			{
				int32 ia = ring[(i + n - 1) % n];
				int32 ib = ring[i];
				int32 ic = ring[(i + 1) % n];
				Vec2 a = points[ia], b = points[ib], c = points[ic];
				double area = Orient(a, b, c);
				if (area <= 1.0e-14) continue;

				bool isBlocked = false;
				for (int32 j = 0; j < n && !isBlocked; j++)
				{
					int32 k = ring[j];
					if (k == ia || k == ib || k == ic) continue;
					Vec2 q = points[k];
					if (Orient(a, b, q) >= 0 && Orient(b, c, q) >= 0 && Orient(c, a, q) >= 0) isBlocked = true;
				}
				if (isBlocked) continue;

				// Prefer the ear of the fattest triangle: area over the sum of the squares of its sides
				Vec2 ab = b - a, bc = c - b, ca = a - c;
				double sides = (double)Dot(ab, ab) + Dot(bc, bc) + Dot(ca, ca);
				double quality = sides > 0 ? area / sides : 0;
				if (quality > bestQuality)
				{
					bestQuality = quality;
					bestEar = i;
				}
			}

			if (bestEar < 0)
			{
				Throw(0, "%s: no ear found with %d boundary points left. The boundary must be a simple polygon", __FUNCTION__, n);
			}

			mesher.Add(ring[(bestEar + n - 1) % n], ring[bestEar], ring[(bestEar + 1) % n]);
			ring.erase(ring.begin() + bestEar);
		}

		if (Orient(points[ring[0]], points[ring[1]], points[ring[2]]) <= 0)
		{
			Throw(0, "%s: the last ear of the boundary has no area. The boundary must be a simple polygon", __FUNCTION__);
		}

		mesher.Add(ring[0], ring[1], ring[2]);

		// The ears to a constrained Delaunay triangulation, then the inner points one by one
		for (auto& t : mesher.triangles)
		{
			mesher.Push(t.a, t.b);
			mesher.Push(t.b, t.c);
			mesher.Push(t.c, t.a);
		}
		mesher.Legalize();

		for (int32 i = boundaryCount; i < pointCount; i++)
		{
			mesher.Insert(i, 1.0e-6);
		}

		if (usedPoints)
		{
			for (int32 i = 0; i < pointCount; i++) usedPoints[i] = false;
		}

		int32 written = 0;
		for (auto& t : mesher.triangles)
		{
			if (written >= capacity) break;
			triangles[written++] = t;
			if (usedPoints)
			{
				usedPoints[t.a] = usedPoints[t.b] = usedPoints[t.c] = true;
			}
		}

		return written;
	}

	float GetUnfoldedApexDistance(float edge, float pc, float qc, float pd, float qd)
	{
		if (edge <= 0) return 0;
		// p at the origin, q at (edge, 0), c above the line, d below it
		float cx = (pc * pc - qc * qc + edge * edge) / (2.0f * edge);
		float cy = sqrtf(max(0.0f, pc * pc - cx * cx));
		float dx = (pd * pd - qd * qd + edge * edge) / (2.0f * edge);
		float dy = -sqrtf(max(0.0f, pd * pd - dx * dx));
		float gx = cx - dx;
		float gy = cy - dy;
		return sqrtf(gx * gx + gy * gy);
	}
}

namespace Rococo::Maths::Smoothing
{
	float GetExponentialAverage(float previous, float sample, float dt, float timeConstant, bool isFirst)
	{
		if (isFirst || !(timeConstant > 0) || !isfinite(previous))
		{
			return sample;
		}

		float k = GetEaseFraction(1.0f / timeConstant, dt);
		return previous + (sample - previous) * k;
	}

	float GetEaseFraction(float rate, float dt)
	{
		if (!(rate > 0.0f) || !isfinite(rate))
		{
			return 1.0f;
		}

		if (!(dt > 0.0f) || !isfinite(dt))
		{
			return 0.0f;
		}

		return 1.0f - expf(-rate * dt);
	}

	float EaseTowards(float value, float goal, float rate, float dt)
	{
		float next = Lerp(value, goal, GetEaseFraction(rate, dt));
		return fabsf(next - goal) < 1.0e-4f ? goal : next;
	}
}

namespace Rococo::Maths
{
	float Clamp01(float x)
	{
		if (!(x > 0.0f)) return 0.0f; // and NaN
		return x < 1.0f ? x : 1.0f;
	}

	float ClampRange(float x, float lo, float hi)
	{
		if (!(x > lo)) return lo; // and NaN
		return x < hi ? x : hi;
	}

	float SmoothStep01(float t)
	{
		float x = Clamp01(t);
		return x * x * (3.0f - 2.0f * x);
	}

	float SmoothStep(float edge0, float edge1, float x)
	{
		return SmoothStep01((x - edge0) / (edge1 - edge0));
	}

	Degrees WrapToHalfTurn(Degrees angle)
	{
		if (!isfinite(angle.degrees))
		{
			return Degrees{ 0 };
		}

		float a = fmodf(angle.degrees + 180.0f, 360.0f);
		if (a < 0) a += 360.0f;
		a -= 180.0f;
		return Degrees{ a < 180.0f ? a : -180.0f };
	}

	Radians WrapToHalfTurn(Radians angle)
	{
		if (!isfinite(angle.radians))
		{
			return Radians{ 0 };
		}

		constexpr float TURN = 2.0f * PI();
		float a = fmodf(angle.radians + PI(), TURN);
		if (a < 0) a += TURN;
		a -= PI();
		return Radians{ a < PI() ? a : -PI() };
	}

	Degrees WrapToFullTurn(Degrees angle)
	{
		if (!isfinite(angle.degrees))
		{
			return Degrees{ 0 };
		}

		float a = fmodf(angle.degrees, 360.0f);
		if (a < 0) a += 360.0f;
		return Degrees{ a < 360.0f ? a : 0.0f };
	}

	Vec3 CatmullRom(cr_vec3 a, cr_vec3 b, cr_vec3 c, cr_vec3 d, float u)
	{
		float u2 = u * u;
		float u3 = u2 * u;
		return ((b * 2.0f) + (c - a) * u + (a * 2.0f - b * 5.0f + c * 4.0f - d) * u2 + (b * 3.0f - a - c * 3.0f + d) * u3) * 0.5f;
	}

	Vec3 GetPerpendicularPart(cr_vec3 v, cr_vec3 unitAxis)
	{
		return v - unitAxis * Dot(v, unitAxis);
	}

	void GetOrthonormalBasis(cr_vec3 n, Vec3& tangent, Vec3& bitangent)
	{
		float sign = n.z >= 0 ? 1.0f : -1.0f;
		float a = -1.0f / (sign + n.z);
		float b = n.x * n.y * a;
		tangent = Vec3{ 1.0f + sign * n.x * n.x * a, sign * b, -sign * n.x };
		bitangent = Vec3{ b, sign + n.y * n.y * a, -n.y };
	}

	Vec3 GetAnyPerpendicular(cr_vec3 unit)
	{
		Vec3 tangent{ 1, 0, 0 };
		Vec3 bitangent{ 0, 1, 0 };
		GetOrthonormalBasis(unit, tangent, bitangent);
		return tangent;
	}

	Vec3 GetColumn(cr_m4x4 m, int32 i)
	{
		switch (i)
		{
		case 0: return Vec3{ m.row0.x, m.row1.x, m.row2.x };
		case 1: return Vec3{ m.row0.y, m.row1.y, m.row2.y };
		default: return Vec3{ m.row0.z, m.row1.z, m.row2.z };
		}
	}

	Matrix4x4 FrameFromAxes(cr_vec3 x, cr_vec3 y, cr_vec3 z, cr_vec3 origin)
	{
		return Matrix4x4
		{
			{ x.x, y.x, z.x, origin.x },
			{ x.y, y.y, z.y, origin.y },
			{ x.z, y.z, z.z, origin.z },
			{ 0,   0,   0,   1.0f }
		};
	}

	Matrix4x4 GetRotationPart(cr_m4x4 m)
	{
		Matrix4x4 r = m;
		r.SetPosition(Vec3{ 0, 0, 0 });
		r.row3 = Vec4{ 0, 0, 0, 1 };
		return r;
	}

	bool TryGetFrameAlong(cr_vec3 a, cr_vec3 b, float minLength, OUT Matrix4x4& frame, OUT float& length)
	{
		Vec3 axis = b - a;
		length = Length(axis);
		if (!(length > minLength) || !isfinite(length))
		{
			return false;
		}

		Vec3 zAxis = axis * (1.0f / length);
		Vec3 xAxis{ 1, 0, 0 };
		Vec3 yAxis{ 0, 1, 0 };
		GetOrthonormalBasis(zAxis, xAxis, yAxis);
		frame = FrameFromAxes(xAxis, yAxis, zAxis, a);
		return true;
	}

	Matrix4x4 GetHeadingMatrix(cr_vec3 modelForward, Degrees heading, cr_vec3 position)
	{
		Radians modelYaw{ atan2f(modelForward.y, modelForward.x) };
		Radians theta{ Radians(heading).radians - modelYaw.radians };
		Matrix4x4 m = Matrix4x4::RotateRHAnticlockwiseZ(theta);
		m.SetPosition(position);
		return m;
	}

	Vec3 GetBarycentricWeights(const Triangle& t, cr_vec3 p)
	{
		Vec3 v0 = t.B - t.A;
		Vec3 v1 = t.C - t.A;
		Vec3 v2 = p - t.A;
		float d00 = Dot(v0, v0), d01 = Dot(v0, v1), d11 = Dot(v1, v1), d20 = Dot(v2, v0), d21 = Dot(v2, v1);
		float denominator = d00 * d11 - d01 * d01;
		if (denominator == 0 || !isfinite(denominator))
		{
			constexpr float THIRD = 1.0f / 3.0f;
			return Vec3{ THIRD, THIRD, THIRD };
		}

		float wb = (d11 * d20 - d01 * d21) / denominator;
		float wc = (d00 * d21 - d01 * d20) / denominator;
		return Vec3{ 1.0f - wb - wc, wb, wc };
	}
}

namespace Rococo::Maths::Kinematics
{
	namespace
	{
		constexpr float TINY = 1.0e-6f; // A micron: shorter vectors have no direction for the rotations and the two bone solve
	}

	Matrix4x4 RotationAboutAxis(cr_vec3 axis, float radians)
	{
		Vec3 n{ 0, 0, 1 };
		if (!TryNormalize(axis, OUT n, TINY) || !isfinite(radians))
		{
			return Matrix4x4::Identity();
		}

		// The quaternion (n sin(t/2), cos(t/2)) of the rotation, turned into a matrix for column vectors
		float half = 0.5f * radians;
		Quat q(n * sinf(half), cosf(half));

		Matrix4x4 m;
		Matrix4x4::FromQuatAndThenTranspose(q, OUT m);
		return m;
	}

	Matrix4x4 RotationBetween(cr_vec3 a, cr_vec3 b)
	{
		Vec3 ua{ 1, 0, 0 };
		Vec3 ub{ 1, 0, 0 };
		if (!TryNormalize(a, OUT ua, TINY) || !TryNormalize(b, OUT ub, TINY))
		{
			return Matrix4x4::Identity();
		}

		Vec3 axis = Cross(ua, ub);
		float s = Length(axis);
		float c = Dot(ua, ub);

		if (s < 1.0e-7f)
		{
			return c > 0 ? Matrix4x4::Identity() : RotationAboutAxis(GetAnyPerpendicular(ua), PI());
		}

		return RotationAboutAxis(axis, atan2f(s, c));
	}

	Matrix4x4 RotationBetween(cr_vec3 a, cr_vec3 b, cr_vec3 axisIfOpposite)
	{
		Vec3 ua{ 1, 0, 0 };
		Vec3 ub{ 1, 0, 0 };
		if (!TryNormalize(a, OUT ua, TINY) || !TryNormalize(b, OUT ub, TINY))
		{
			return Matrix4x4::Identity();
		}

		float c = Dot(ua, ub);
		Vec3 axis = Cross(ua, ub);
		float s = Length(axis);

		// Within about a degree of opposite the axis of the cross product is unreliable: half turn about the given axis instead, made perpendicular to a
		if (c < 0 && s < 0.02f)
		{
			Vec3 side = axisIfOpposite - ua * Dot(axisIfOpposite, ua);
			Vec3 unitSide{ 0, 0, 1 };
			if (!TryNormalize(side, OUT unitSide, 1.0e-4f)) unitSide = GetAnyPerpendicular(ua);
			Matrix4x4 halfTurn = RotationAboutAxis(unitSide, PI());
			return RotationBetween(TransformDirection(halfTurn, ua), ub) * halfTurn; // The half turn, then the small turn left from -a to b
		}

		if (s < 1.0e-7f)
		{
			return Matrix4x4::Identity();
		}

		return RotationAboutAxis(axis, atan2f(s, c));
	}

	Quat GetUnitQuat(cr_m4x4 rotation)
	{
		// The matrices here rotate column vectors, as FromQuatAndThenTranspose makes them, so GetRotationQuat is given the transpose
		Quat q;
		Matrix4x4::GetRotationQuat(TransposeMatrix(rotation), OUT q);
		Quat unit;
		if (!TryNormalize(q, OUT unit))
		{
			return Quat();
		}
		return unit.s < 0 ? Quat(unit.v * -1.0f, -unit.s) : unit;
	}

	float RotationAngle(cr_m4x4 rotation, OUT Vec3& axis)
	{
		Quat q = GetUnitQuat(rotation);
		float sinHalf = Length(q.v);
		if (!(sinHalf > 1.0e-7f) || !TryNormalize(q.v, OUT axis, TINY))
		{
			axis = Vec3{ 0, 0, 1 };
			return 0;
		}
		return 2.0f * atan2f(sinHalf, q.s);
	}

	Matrix4x4 ClampRotation(cr_m4x4 rotation, float maxRadians)
	{
		Vec3 axis{ 0, 0, 1 };
		float angle = RotationAngle(rotation, OUT axis);
		float limit = fabsf(maxRadians);
		if (!(angle > limit) || !isfinite(limit))
		{
			return rotation;
		}
		return RotationAboutAxis(axis, limit);
	}

	void GetYawPitchInFrame(cr_vec3 direction, cr_vec3 forward, cr_vec3 up, OUT Radians& yaw, OUT Radians& pitch)
	{
		Vec3 left = Cross(up, forward);
		float f = Dot(direction, forward);
		float l = Dot(direction, left);
		float u = Dot(direction, up);
		float across = sqrtf(f * f + l * l);
		yaw = Radians{ across > 0 ? atan2f(l, f) : 0.0f };
		pitch = Radians{ (across > 0 || u != 0) ? atan2f(u, across) : 0.0f };
	}

	Vec3 GetDirectionInFrame(Radians yaw, Radians pitch, cr_vec3 forward, cr_vec3 up)
	{
		Vec3 left = Cross(up, forward);
		float cp = cosf(pitch.radians);
		return forward * (cp * cosf(yaw.radians)) + left * (cp * sinf(yaw.radians)) + up * sinf(pitch.radians);
	}

	float TwistAbout(cr_m4x4 rotation, cr_vec3 axis)
	{
		Vec3 n{ 0, 0, 1 };
		if (!TryNormalize(axis, OUT n, TINY))
		{
			return 0;
		}

		// The twist is the quaternion (n (q.v . n), q.s), normalized. s >= 0, so the angle is in [-pi, pi]
		Quat q = GetUnitQuat(rotation);
		float along = Dot(q.v, n);
		if (fabsf(along) < 1.0e-7f && fabsf(q.s) < 1.0e-7f)
		{
			return 0; // a half turn about a perpendicular axis has no twist
		}
		return 2.0f * atan2f(along, q.s);
	}

	bool TryMakeFrame(cr_vec3 x, cr_vec3 side, OUT Matrix4x4& frame)
	{
		Vec3 ux{ 1, 0, 0 };
		Vec3 uside{ 0, 1, 0 };
		if (!TryNormalize(x, OUT ux, TINY) || !TryNormalize(side, OUT uside, TINY))
		{
			return false;
		}

		Vec3 perpendicular = GetPerpendicularPart(uside, ux);
		Vec3 uy{ 0, 1, 0 };
		if (!TryNormalize(perpendicular, OUT uy, 0.0087f)) // sin(0.5 degrees)
		{
			return false;
		}

		frame = FrameFromAxes(ux, uy, Cross(ux, uy), Vec3{ 0, 0, 0 });
		return true;
	}

	TwoBoneSolution SolveTwoBone(cr_vec3 root, cr_vec3 mid, cr_vec3 end, cr_vec3 target, cr_vec3 pole)
	{
		float upperLength = Length(mid - root);
		float lowerLength = Length(end - mid);

		if (!(upperLength > TINY) || !(lowerLength > TINY))
		{
			return TwoBoneSolution{ mid, end, false };
		}

		// The direction from the root to the target, or if the target is at the root, the direction the limb points now
		Vec3 direction{ 0, 0, -1 };
		float distance = Length(target - root);
		if (!(distance > TINY) || !TryNormalize(target - root, OUT direction, TINY))
		{
			distance = 0;
			if (!TryNormalize(end - root, OUT direction, TINY) && !TryNormalize(mid - root, OUT direction, TINY))
			{
				direction = Vec3{ 0, 0, -1 };
			}
		}

		constexpr float margin = 1.0e-3f; // A millimetre short of straight or folded, so the bend direction is never lost
		float maxReach = upperLength + lowerLength - margin;
		float minReach = fabsf(upperLength - lowerLength) + margin;
		if (minReach > maxReach)
		{
			minReach = maxReach;
		}

		float reach = ClampRange(distance, minReach, maxReach);

		// The side the middle joint bends to: towards the pole, else the side it bends to now, else anything. Each must be over 1e-5 across the line to count
		Vec3 bend{ 0, 0, 0 };
		if (!TryNormalize(GetPerpendicularPart(pole - root, direction), OUT bend, 1.0e-5f))
		{
			if (!TryNormalize(GetPerpendicularPart(mid - root, direction), OUT bend, 1.0e-5f))
			{
				bend = GetAnyPerpendicular(direction);
			}
		}

		float cosRoot = (upperLength * upperLength + reach * reach - lowerLength * lowerLength) / (2.0f * upperLength * reach);
		cosRoot = ClampRange(cosRoot, -1.0f, 1.0f);
		float sinRoot = sqrtf(1.0f - cosRoot * cosRoot);

		TwoBoneSolution solution;
		solution.mid = root + (direction * cosRoot + bend * sinRoot) * upperLength;
		solution.end = root + direction * reach;
		solution.isInReach = Length(solution.end - target) <= margin + 1.0e-4f; // A limb that is straight, or folded, by a millimetre still reaches
		return solution;
	}
}

namespace Rococo::Maths
{
	namespace
	{
		struct MeshWeldKey
		{
			int64 x = 0;
			int64 y = 0;
			int64 z = 0;

			bool operator==(const MeshWeldKey& other) const
			{
				return x == other.x && y == other.y && z == other.z;
			}
		};

		struct MeshWeldKeyHash
		{
			size_t operator()(const MeshWeldKey& k) const
			{
				uint64 h = (uint64)k.x * 73856093ULL ^ (uint64)k.y * 19349663ULL ^ (uint64)k.z * 83492791ULL;
				h ^= h >> 33;
				h *= 0xff51afd7ed558ccdULL;
				h ^= h >> 33;
				return (size_t)h;
			}
		};

		double SignedTetrahedronVolume6(double ax, double ay, double az, double bx, double by, double bz, double cx, double cy, double cz)
		{
			return ax * (by * cz - bz * cy)
			     + ay * (bz * cx - bx * cz)
			     + az * (bx * cy - by * cx);
		}
	}

	bool MeasureTriangleMesh(const Vec3* vertices, int32 vertexCount, const Triangulation::IndexTriangle* triangles, int32 triangleCount, OUT TriangleMeshMetrics& metrics, float weldDistance)
	{
		metrics = TriangleMeshMetrics{};

		if (!vertices || vertexCount <= 0 || !triangles || triangleCount <= 0)
		{
			return false;
		}

		bool hasAny = false;
		Vec3 minB{ 0, 0, 0 };
		Vec3 maxB{ 0, 0, 0 };
		int32 validCount = 0;

		for (int32 ti = 0; ti < triangleCount; ti++)
		{
			const auto& tri = triangles[ti];
			if (tri.a < 0 || tri.a >= vertexCount || tri.b < 0 || tri.b >= vertexCount || tri.c < 0 || tri.c >= vertexCount)
			{
				continue;
			}

			const Vec3 pts[3] = { vertices[tri.a], vertices[tri.b], vertices[tri.c] };
			for (int32 k = 0; k < 3; k++)
			{
				if (!hasAny)
				{
					minB = pts[k];
					maxB = pts[k];
					hasAny = true;
				}
				else
				{
					if (pts[k].x < minB.x) minB.x = pts[k].x;
					if (pts[k].y < minB.y) minB.y = pts[k].y;
					if (pts[k].z < minB.z) minB.z = pts[k].z;
					if (pts[k].x > maxB.x) maxB.x = pts[k].x;
					if (pts[k].y > maxB.y) maxB.y = pts[k].y;
					if (pts[k].z > maxB.z) maxB.z = pts[k].z;
				}
			}
			validCount++;
		}

		if (!hasAny || validCount == 0)
		{
			return false;
		}

		const double ox = 0.5 * ((double)minB.x + (double)maxB.x);
		const double oy = 0.5 * ((double)minB.y + (double)maxB.y);
		const double oz = 0.5 * ((double)minB.z + (double)maxB.z);

		double signedVol6 = 0.0;
		const bool doWeld = weldDistance > 0.0f;
		const double invWeld = doWeld ? (1.0 / (double)weldDistance) : 0.0;

		std::vector<int32> weldedIds;
		std::vector<Vec3> weldedPos;
		std::unordered_map<uint64, int32> directedEdges;

		if (doWeld)
		{
			weldedIds.assign((size_t)vertexCount, -1);
			std::unordered_map<MeshWeldKey, int32, MeshWeldKeyHash> keyToId;
			keyToId.reserve((size_t)vertexCount);
			weldedPos.reserve((size_t)vertexCount);
			directedEdges.reserve((size_t)validCount * 3);

			auto getWeldedId = [&](int32 vi) -> int32
			{
				int32 id = weldedIds[(size_t)vi];
				if (id >= 0) return id;
				const Vec3& p = vertices[vi];
				MeshWeldKey key{ (int64)llround((double)p.x * invWeld), (int64)llround((double)p.y * invWeld), (int64)llround((double)p.z * invWeld) };
				auto it = keyToId.find(key);
				if (it != keyToId.end())
				{
					id = it->second;
				}
				else
				{
					id = (int32)weldedPos.size();
					weldedPos.push_back(p);
					keyToId.emplace(key, id);
				}
				weldedIds[(size_t)vi] = id;
				return id;
			};

			for (int32 ti = 0; ti < triangleCount; ti++)
			{
				const auto& tri = triangles[ti];
				if (tri.a < 0 || tri.a >= vertexCount || tri.b < 0 || tri.b >= vertexCount || tri.c < 0 || tri.c >= vertexCount)
				{
					continue;
				}

				const Vec3& pa = vertices[tri.a];
				const Vec3& pb = vertices[tri.b];
				const Vec3& pc = vertices[tri.c];
				signedVol6 += SignedTetrahedronVolume6(
					(double)pa.x - ox, (double)pa.y - oy, (double)pa.z - oz,
					(double)pb.x - ox, (double)pb.y - oy, (double)pb.z - oz,
					(double)pc.x - ox, (double)pc.y - oy, (double)pc.z - oz);

				int32 wa = getWeldedId(tri.a);
				int32 wb = getWeldedId(tri.b);
				int32 wc = getWeldedId(tri.c);
				if (wa != wb && wb != wc && wc != wa)
				{
					directedEdges[((uint64)(uint32)wa << 32) | (uint32)wb]++;
					directedEdges[((uint64)(uint32)wb << 32) | (uint32)wc]++;
					directedEdges[((uint64)(uint32)wc << 32) | (uint32)wa]++;
				}
			}
		}
		else
		{
			for (int32 ti = 0; ti < triangleCount; ti++)
			{
				const auto& tri = triangles[ti];
				if (tri.a < 0 || tri.a >= vertexCount || tri.b < 0 || tri.b >= vertexCount || tri.c < 0 || tri.c >= vertexCount)
				{
					continue;
				}

				const Vec3& pa = vertices[tri.a];
				const Vec3& pb = vertices[tri.b];
				const Vec3& pc = vertices[tri.c];
				signedVol6 += SignedTetrahedronVolume6(
					(double)pa.x - ox, (double)pa.y - oy, (double)pa.z - oz,
					(double)pb.x - ox, (double)pb.y - oy, (double)pb.z - oz,
					(double)pc.x - ox, (double)pc.y - oy, (double)pc.z - oz);
			}
		}

		double capVol6 = 0.0;
		int32 openEdges = 0;
		int32 cappedLoops = 0;

		if (doWeld && !directedEdges.empty())
		{
			struct BoundaryEdge { int32 to = -1; bool used = false; };
			std::unordered_map<int32, std::vector<BoundaryEdge>> adj;

			for (const auto& kv : directedEdges)
			{
				int32 u = (int32)(kv.first >> 32);
				int32 v = (int32)(kv.first & 0xFFFFFFFFULL);
				uint64 revKey = ((uint64)(uint32)v << 32) | (uint32)u;
				auto revIt = directedEdges.find(revKey);
				int32 revCount = (revIt != directedEdges.end()) ? revIt->second : 0;
				if (kv.second > revCount)
				{
					int32 excess = kv.second - revCount;
					openEdges += excess;
					auto& list = adj[u];
					for (int32 k = 0; k < excess; k++)
					{
						list.push_back(BoundaryEdge{ v, false });
					}
				}
			}

			if (openEdges > 0)
			{
				std::vector<int32> loop;
				for (auto& kv : adj)
				{
					int32 startV = kv.first;
					for (auto& edge : kv.second)
					{
						if (edge.used) continue;
						edge.used = true;
						loop.clear();
						loop.push_back(startV);
						int32 cur = edge.to;

						while (cur != startV && (int32)loop.size() < openEdges + 1)
						{
							loop.push_back(cur);
							auto nextIt = adj.find(cur);
							if (nextIt == adj.end()) break;
							int32 nextV = -1;
							for (auto& cand : nextIt->second)
							{
								if (!cand.used)
								{
									cand.used = true;
									nextV = cand.to;
									break;
								}
							}
							if (nextV < 0) break;
							cur = nextV;
						}

						if (cur == startV && loop.size() >= 3)
						{
							double lcx = 0.0;
							double lcy = 0.0;
							double lcz = 0.0;
							for (int32 vid : loop)
							{
								const Vec3& p = weldedPos[(size_t)vid];
								lcx += (double)p.x;
								lcy += (double)p.y;
								lcz += (double)p.z;
							}
							const double invN = 1.0 / (double)loop.size();
							lcx = lcx * invN - ox;
							lcy = lcy * invN - oy;
							lcz = lcz * invN - oz;

							const size_t loopLen = loop.size();
							for (size_t li = 0; li < loopLen; li++)
							{
								const Vec3& p0 = weldedPos[(size_t)loop[li]];
								const Vec3& p1 = weldedPos[(size_t)loop[(li + 1) % loopLen]];
								// Boundary edge is p0 -> p1 on the existing surface; cap triangle (p1, p0, centroid) closes it with matching winding
								capVol6 += SignedTetrahedronVolume6(
									(double)p1.x - ox, (double)p1.y - oy, (double)p1.z - oz,
									(double)p0.x - ox, (double)p0.y - oy, (double)p0.z - oz,
									lcx, lcy, lcz);
							}
							cappedLoops++;
						}
					}
				}
			}
		}

		metrics.minBounds = minB;
		metrics.maxBounds = maxB;
		metrics.capVolume = capVol6 / 6.0;
		metrics.volume = fabs((signedVol6 + capVol6) / 6.0);
		metrics.triangleCount = validCount;
		metrics.openBoundaryEdges = openEdges;
		metrics.cappedLoops = cappedLoops;
		return true;
	}
}

