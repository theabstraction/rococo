#include <rococo.SI.h>
#include <rococo.api.h>
#include <rococo.maths.h>
#include <utility>
#include <rococo.strings.h>
#include <DirectXMath.h>
#include <rococo.renderer.types.h>

#include <rococo.strings.h>
#include <rococo.map.h>
#include <rococo.os.h>
#include <rococo.package.h>
#include <rococo.hashtable.h>
#include <rococo.random.h>
#include <rococo.time.h>

#ifdef _WIN32
# pragma comment(lib, "rococo.maths.lib")
# pragma comment(lib, "rococo.util.lib")
# pragma comment(lib, "rococo.mplat.lib")
#endif

#include <stdio.h>
#include <math.h>
#include <string>
#include <limits>

using namespace Rococo;
using namespace Rococo::Strings;

void validate(bool condition, const char* expr, const char* filename, int lineNumber)
{
	if (!condition)
	{
		Throw(0, "Error validating %s at %s @line %d", expr, filename, lineNumber);
	}
}

bool Approx(float f, float g)
{
	return ::fabsf(f - g) < 0.00011f;
}

bool Approx(cr_vec3 f, cr_vec3 g)
{
	return Approx(f.x, g.x) && Approx(f.y, g.y) && Approx(f.z, g.z);
}

#define VALIDATE(p) validate(p, #p, __FILE__, __LINE__)

void ValidatePolynomialLib()
{
	// (x + 7)(2x + 4) = 2x^2 + 18x + 28

	float x0, x1;
	VALIDATE(TryGetRealRoots(x0, x1, 2.0f, 18.0f, 28.0f));
	VALIDATE(x1 == -7.0f && x0 == -2.0f);

	// 3x - 6
	VALIDATE(TryGetRealRoots(x0, x1, 0.0f, 3.0f, -6.0f));
	VALIDATE(x0 == x1 && x0 == 2.0f);

	// x2 + 1 = 0, has imaginary roots (x + i) (x - i)
	VALIDATE(!TryGetRealRoots(x0, x1, 1.0f, 0.0f, 1.0f));
}

void ValidateQuadTreeLib() 
{
	AutoFree<IQuadTreeSupervisor> qTree(CreateLooseQuadTree(Metres{ 16384.0f }, Metres{ 3.95f }));
	//	qTree->AddEntity(Sphere{ Vec3 {0,0,0}, 2.0f }, 1);
	//	qTree->DeleteEntity(Sphere{ Vec3{ 0,0,0 }, 2.0f }, 1);
	qTree->AddEntity(Sphere{ Vec3{ 1,2,3 }, 2.0f }, 4);


	struct : IObjectEnumerator
	{
		virtual void OnId(uint64 id)
		{
			this->id = id;
		}

		uint64 id;
	} qSearch;

	qTree->EnumerateItems(Sphere{ Vec3{ 1, 2, 1 }, 1.0f }, qSearch);

	qTree->DeleteEntity(Sphere{ Vec3{ 1,2,3 }, 2.0f }, 4);

	VALIDATE(qSearch.id == 4);

	QuadStats stats;
	qTree->GetStats(stats);

	printf("Quads allocated: %I64u. Quads on free list: %I64u\n", stats.quadsAllocated, stats.quadsFree);
	printf("Nodes allocated: %I64u. Nodes on free list: %I64u\n", stats.nodesAllocated, stats.nodesFree);
	printf("Nodes size: %I64u bytes. GuiRectf size: %I64u bytes\n", stats.nodeAllocSize, stats.quadAllocSize);
}

void ValidateMatrixLib()
{
	using namespace DirectX;

	Vec4 centre{ 3.0f, 4.0f, 5.0f, 1.0f };
	Matrix4x4  T = Matrix4x4::Translate(-1.0f * centre);

	Vec4 v = T * centre;
	VALIDATE(v.x == 0 && v.y == 0 && v.z == 0);

	auto phi = 90.0_degrees;

	Matrix4x4 Rx = Matrix4x4::RotateRHAnticlockwiseX(phi);

	Vec4 rotatedCentre = Rx * centre;
 
	VALIDATE(Approx(rotatedCentre.x, centre.x));
	VALIDATE(Approx(rotatedCentre.y, -centre.z));
	VALIDATE(Approx(rotatedCentre.z, centre.y)); 

	auto theta = 90.0_degrees;
	Matrix4x4 Rz = Matrix4x4::RotateRHAnticlockwiseZ(theta);
	rotatedCentre = Rz *  centre;

	VALIDATE(Approx(rotatedCentre.x, -centre.y));
	VALIDATE(Approx(rotatedCentre.y, centre.x));
	VALIDATE(Approx(rotatedCentre.z, centre.z));

	Matrix4x4 RxRz = Rx * Rz;

	rotatedCentre = RxRz * centre;

	VALIDATE(Approx(rotatedCentre.x, -centre.y));
	VALIDATE(Approx(rotatedCentre.y, -centre.z));
	VALIDATE(Approx(rotatedCentre.z, centre.x));

	RxRz = Matrix4x4::RotateRHAnticlockwiseZ( 90.0_degrees );

	Matrix4x4 moveCentreToOrigin = Matrix4x4::Translate(-1.0f * centre);
	Matrix4x4 shiftVertical = Matrix4x4::Translate(Vec3{ 0, 0, Metres{ 100.0f } });

	auto R0 = shiftVertical * RxRz * moveCentreToOrigin;

	Vec4 p{ 5.0f, 8.0f, 10.0f, 1.0 }; // after origin is moved, p -> (2 4 5), Rotate anticlockwise by 90 degrees -> (-4 2 5). Shift down by 100 to get (-4 2 105)
	Vec4 pPrimed = R0 * p;

	VALIDATE(Approx(pPrimed.x,  -4.0f));
	VALIDATE(Approx(pPrimed.y,   2.0f));
	VALIDATE(Approx(pPrimed.z, 105.0f));

	float scale = 2.0f;
	float aspectRatio = 1.5f;
	Matrix4x4 aspectCorrect = Matrix4x4::Scale(scale * aspectRatio, scale, scale);

	auto R1 = aspectCorrect * R0;

	pPrimed = R1 * p;

	VALIDATE(Approx(pPrimed.x, -12.0f));
	VALIDATE(Approx(pPrimed.y, 4.0f));
	VALIDATE(Approx(pPrimed.z, 210.0f));

	Matrix4x4 invR1 = InvertMatrix(R1);

	Vec4 pPrimedInv = invR1 * pPrimed;
	VALIDATE(Approx(pPrimedInv.x,  5.0f));
	VALIDATE(Approx(pPrimedInv.y,  8.0f));
	VALIDATE(Approx(pPrimedInv.z, 10.0f));

	XMMATRIX xortho = XMMatrixTranspose(XMMatrixOrthographicLH(2.0f, 2.0f, 0.0f, 1000.0f));

	Matrix4x4 ortho;
	XMStoreFloat4x4(ortho, xortho);

	Matrix4x4 R2 = ortho * R1;
	
	Vec4 pFullTransform = R2 * p;

	VALIDATE(Approx(pFullTransform.x, -12.0f));
	VALIDATE(Approx(pFullTransform.y, 4.0f));
	VALIDATE(Approx(pFullTransform.z, 0.21f));

	auto invR2 = InvertMatrix(R2);
	pPrimedInv = invR2 * pFullTransform;
	VALIDATE(Approx(pPrimedInv.x, 5.0f));
	VALIDATE(Approx(pPrimedInv.y, 8.0f));
	VALIDATE(Approx(pPrimedInv.z, 10.0f));

	{
		Matrix4x4 rotDirToZ = RotateDirectionToNegZ({ 0,0,-1 });

		Vec3 Nz;
		TransformDirection(rotDirToZ, { 0,0,1 }, Nz);

		VALIDATE(Nz.x == 0);
		VALIDATE(Nz.y == 0);
		VALIDATE(Nz.z == 1.0f);

		Vec3 Ny;
		TransformDirection(rotDirToZ, { 0,1,0 }, Ny);

		VALIDATE(Ny.x == 0);
		VALIDATE(Ny.y == 1.0f);
		VALIDATE(Ny.z == 0);

		Vec3 Nx;
		TransformDirection(rotDirToZ, { 1,0,0 }, Nx);

		VALIDATE(Nx.x == 1.0f);
		VALIDATE(Nx.y == 0.0f);
		VALIDATE(Nx.z == 0);
	}

	{
		Matrix4x4 rotDirToZ = RotateDirectionToNegZ({ 0,0,1 });

		Vec3 Nz;
		TransformDirection(rotDirToZ, { 0,0,-1 }, Nz);

		VALIDATE(Nz.x == 0);
		VALIDATE(Nz.y == 0);
		VALIDATE(Nz.z == 1.0f);

		Vec3 Ny;
		TransformDirection(rotDirToZ, { 0,1,0 }, Ny);

		VALIDATE(Ny.x ==    0);
		VALIDATE(Ny.y == -1.0f);
		VALIDATE(Ny.z ==    0);

		Vec3 Nx;
		TransformDirection(rotDirToZ, { 1,0,0 }, Nx);

		VALIDATE(Nx.x == 1.0f);
		VALIDATE(Nx.y == 0.0f);
		VALIDATE(Nx.z == 0);
	}

	{
		Matrix4x4 rotDirToZ = RotateDirectionToNegZ({ 1,0,0 });

		Vec3 Nz;
		TransformDirection(rotDirToZ, { 1, 0, 0 }, Nz);

		VALIDATE(Nz.x ==  0);
		VALIDATE(Nz.y ==  0);
		VALIDATE(Nz.z == -1);

		Vec3 Ny;
		TransformDirection(rotDirToZ, { 0,1,0 }, Ny);

		VALIDATE(Ny.x == -1.0);
		VALIDATE(Ny.y == 0);
		VALIDATE(Ny.z == 0);

		Vec3 Nx;
		TransformDirection(rotDirToZ, { 0,0,1 }, Nx);

		VALIDATE(Nx.x == 0.0f);
		VALIDATE(Nx.y == 1.0f);
		VALIDATE(Nx.z == 0);
	}

	{
		Matrix4x4 rotDirToZ = RotateDirectionToNegZ({ 0,0,-1 });

		Vec3 Ny;
		TransformDirection(rotDirToZ, { 0, 1, 0 }, Ny);

		VALIDATE(Ny.x ==  0);
		VALIDATE(Ny.y ==  1);
		VALIDATE(Ny.z ==  0);

		Vec3 Nx;
		TransformDirection(rotDirToZ, {  1,0,0 }, Nx);

		VALIDATE(Nx.x == 1.0f);
		VALIDATE(Nx.y == 0);
		VALIDATE(Nx.z == 0);

		Vec3 Nz;
		TransformDirection(rotDirToZ, { 0,0,1 }, Nz);

		VALIDATE(Nx.x == 1.0f);
		VALIDATE(Nx.y == 0.0f);
		VALIDATE(Nx.z == 0.0f);
	}
}

bool IsNearlyEqual(const Matrix4x4& a, const Matrix4x4& b, float tolerance)
{
	const float* pa = &a.row0.x;
	const float* pb = &b.row0.x;
	for (int i = 0; i < 16; i++)
	{
		if (::fabsf(pa[i] - pb[i]) > tolerance)
		{
			return false;
		}
	}
	return true;
}

// The rotation and quaternion conventions that the skinning code relies upon.
void ValidateRotationConventions()
{
	const float s = ::sqrtf(0.5f);

	// Matrix4x4::FromQuatAndThenTranspose gives a matrix that pre-multiplies column vectors, rotating by the right hand rule about the axis of the quaternion.
	// 90 degrees about +Z takes +X to +Y
	{
		Matrix4x4 m;
		Matrix4x4::FromQuatAndThenTranspose(Quat(Vec3{ 0, 0, s }, s), m);
		Vec3 p;
		TransformPosition(m, Vec3{ 1, 0, 0 }, p);
		VALIDATE(Approx(p, Vec3{ 0, 1, 0 }));
	}

	// 90 degrees about +Y takes +Z to +X
	{
		Matrix4x4 m;
		Matrix4x4::FromQuatAndThenTranspose(Quat(Vec3{ 0, s, 0 }, s), m);
		Vec3 p;
		TransformPosition(m, Vec3{ 0, 0, 1 }, p);
		VALIDATE(Approx(p, Vec3{ 1, 0, 0 }));
	}

	// 90 degrees about +X takes +Y to +Z
	{
		Matrix4x4 m;
		Matrix4x4::FromQuatAndThenTranspose(Quat(Vec3{ s, 0, 0 }, s), m);
		Vec3 p;
		TransformPosition(m, Vec3{ 0, 1, 0 }, p);
		VALIDATE(Approx(p, Vec3{ 0, 0, 1 }));
	}

	// FromQuat gives the transpose, for post-multiplying row vectors
	{
		Quat q(Vec3{ 0.1f, 0.5f, 0.2f }, 0.8f);
		Quat nq;
		VALIDATE(TryNormalize(q, nq));

		Matrix4x4 a, b;
		Matrix4x4::FromQuat(nq, a);
		Matrix4x4::FromQuatAndThenTranspose(nq, b);
		VALIDATE(IsNearlyEqual(TransposeMatrix(a), b, 1.0e-6f));
	}

	// RotateRHAnticlockwiseX and Z follow the right hand rule about their positive axes. 
	{
		Vec3 p;
		TransformPosition(Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 90 }), Vec3{ 1, 0, 0 }, p);
		VALIDATE(Approx(p, Vec3{ 0, 1, 0 }));

		TransformPosition(Matrix4x4::RotateRHAnticlockwiseX(Degrees{ 90 }), Vec3{ 0, 1, 0 }, p);
		VALIDATE(Approx(p, Vec3{ 0, 0, 1 }));
	}

	// RotateRHAnticlockwiseY is anticlockwise looking along +Y, which is clockwise looking from the tip of +Y towards the origin: +Z goes to -X
	{
		Vec3 p;
		TransformPosition(Matrix4x4::RotateRHAnticlockwiseY(Degrees{ 90 }), Vec3{ 0, 0, 1 }, p);
		VALIDATE(Approx(p, Vec3{ -1, 0, 0 }));
	}

	// operator * makes M = A.B so that M.v = A.(B.v)
	{
		Matrix4x4 rz = Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 90 });
		Matrix4x4 t = Matrix4x4::Translate(Vec3{ 1, 0, 0 });

		Vec3 p;
		TransformPosition(rz * t, Vec3{ 0, 0, 0 }, p); // Translate to (1,0,0) then rotate to (0,1,0)
		VALIDATE(Approx(p, Vec3{ 0, 1, 0 }));

		TransformPosition(t * rz, Vec3{ 0, 0, 0 }, p); // Rotate the origin, which stays at the origin, then translate
		VALIDATE(Approx(p, Vec3{ 1, 0, 0 }));
	}

	// InvertMatrix gives the inverse for a rotation, scale and translation
	{
		Quat q;
		VALIDATE(TryNormalize(Quat(Vec3{ 0.1f, 0.5f, 0.2f }, 0.8f), q));

		Matrix4x4 r;
		Matrix4x4::FromQuatAndThenTranspose(q, r);
		Matrix4x4 m = Matrix4x4::Translate(Vec3{ 3, -2, 0.5f }) * r * Matrix4x4::Scale(1.0f, 2.0f, 0.5f);
		VALIDATE(IsNearlyEqual(InvertMatrix(m) * m, Matrix4x4::Identity(), 1.0e-5f));
		VALIDATE(IsNearlyEqual(m * InvertMatrix(m), Matrix4x4::Identity(), 1.0e-5f));
		VALIDATE(::fabsf(Determinant(m) - 1.0f) < 1.0e-5f); // 1 * 2 * 0.5

		// A matrix that flattens space has a zero determinant
		VALIDATE(::fabsf(Determinant(Matrix4x4::Scale(1.0f, 0.0f, 1.0f))) < 1.0e-12f);
	}
}

void ValidateEulerAndQuatNormalization()
{
	// Single axis rotations
	VALIDATE(IsNearlyEqual(Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 30 }, Degrees{ 0 }, Degrees{ 0 }), Matrix4x4::RotateRHAnticlockwiseX(Degrees{ 30 }), 1.0e-6f));
	VALIDATE(IsNearlyEqual(Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 0 }, Degrees{ 0 }, Degrees{ 30 }), Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 30 }), 1.0e-6f));

	// Y follows the right hand rule: 90 degrees takes +Z to +X
	{
		Vec3 p;
		TransformPosition(Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 0 }, Degrees{ 90 }, Degrees{ 0 }), Vec3{ 0, 0, 1 }, p);
		VALIDATE(Approx(p, Vec3{ 1, 0, 0 }));
	}

	// X is applied first, then Y, then Z. +Y is turned to +Z by 90 degrees about X, then to +X by 90 degrees about Y, and Z does nothing to +X.. 
	{
		Vec3 p;
		TransformPosition(Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 90 }, Degrees{ 90 }, Degrees{ 0 }), Vec3{ 0, 1, 0 }, p);
		VALIDATE(Approx(p, Vec3{ 1, 0, 0 }));

		// +X goes through X unchanged, then to -Z by Y, which Z leaves where it is
		TransformPosition(Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 90 }, Degrees{ 90 }, Degrees{ 90 }), Vec3{ 1, 0, 0 }, p);
		VALIDATE(Approx(p, Vec3{ 0, 0, -1 }));
	}

	// The same rotation as quaternions, composed
	{
		Matrix4x4 e = Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 20 }, Degrees{ -35 }, Degrees{ 70 });
		VALIDATE(IsNearlyEqual(e, Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 70 }) * Matrix4x4::RotateRHAnticlockwiseY(Degrees{ 35 }) * Matrix4x4::RotateRHAnticlockwiseX(Degrees{ 20 }), 1.0e-6f));
	}

	// Quaternion normalization
	{
		Quat n;
		VALIDATE(TryNormalize(Quat(Vec3{ 0, -1, 0 }, 1), n));
		VALIDATE(Approx(n.v.x, 0) && Approx(n.v.y, -::sqrtf(0.5f)) && Approx(n.v.z, 0) && Approx(n.s, ::sqrtf(0.5f)));

		VALIDATE(TryNormalize(Quat(Vec3{ 0, 0, 3 }, 4), n));
		VALIDATE(Approx(n.v.z, 0.6f) && Approx(n.s, 0.8f));

		Quat unchanged(Vec3{ 1, 2, 3 }, 4);
		Quat result = unchanged;
		VALIDATE(!TryNormalize(Quat(Vec3{ 0, 0, 0 }, 0), result));
		VALIDATE(result.v.x == 1 && result.v.y == 2 && result.v.z == 3 && result.s == 4);
	}

	// Unorm16 conversion
	VALIDATE(FloatToUnorm16(0.0f) == 0);
	VALIDATE(FloatToUnorm16(1.0f) == 65535);
	VALIDATE(FloatToUnorm16(-0.5f) == 0);
	VALIDATE(FloatToUnorm16(7.0f) == 65535);
	VALIDATE(FloatToUnorm16(0.5f) == 32768);
	VALIDATE(FloatToUnorm16(65534.0f / 65535.0f) == 65534);
}

void ValidateVectorLib()
{
	Vec2 p = GetIntersect({ 1,2 }, { 0,1 }, { 0,3 }, { 1,0 });
	VALIDATE(p.x == 1 && p.y == 3);

	p = GetIntersect({ 2,1 }, { 1,0 }, { 3, 0 }, { 0,1 });
	VALIDATE(p.x == 3 && p.y == 1);
}

void ValidateCollisionLib()
{
	float t0, t1;
	VALIDATE(TryGetIntersectionLineAndSphere(t0, t1, Vec3{ 1, 0, 0 }, Vec3{ 21, 0, 0 }, Sphere{ Vec3{ 7,0,0 }, 2.0f }));
	VALIDATE(Approx(t0, 0.2f) && Approx(t1, 0.4f));

	VALIDATE(!TryGetIntersectionLineAndSphere(t0, t1, Vec3{ 1, 0, 0 }, Vec3{ 21, 0, 0 }, Sphere{ Vec3{ 7,4,0 }, 2.0f }));

	BoundingCube cube;
	cube.P.parallelPlanes[0] = { { Vec4{ -1, 0, 0, 0 }, Vec4{ -1, 0, 0, 1 } },{ Vec4{ 1, 0, 0, 0 }, Vec4{ 1, 0, 0, 1 } } };
	cube.P.parallelPlanes[1] = { { Vec4{ 0, -1, 0, 0 }, Vec4{ 0, -1, 0, 1 } },{ Vec4{ 0, 1, 0, 0 }, Vec4{ 0, 1, 0, 1 } } };
	cube.P.parallelPlanes[2] = { { Vec4{ 0, 0, -1, 0 }, Vec4{ 0, 0, -1, 1 } },{ Vec4{ 0, 0, 1, 0 }, Vec4{ 0, 0, 1, 1 } } };
	cube.topVertices.v =
	{
		{-1, -1, 1}, { 1, -1, 1 },{ -1, 1, 1 }, {1, 1, 1}
	};

	cube.bottomVertices.v =
	{
		{ -1, -1, -1 },{ 1, -1, -1 },{ -1, 1, -1 },{ 1, 1, -1 }
	};

	Sphere fallingSphere{ Vec3{ 0, 0, 10.0f }, 1.0f };

	auto collision1 = CollideBoundingBoxAndSphere(cube, fallingSphere, Vec3{ 0, 0, 0 });

	VALIDATE(Approx(collision1.t, 0.8f));
	VALIDATE(Approx(collision1.touchPoint.x, 0));
	VALIDATE(Approx(collision1.touchPoint.y, 0));
	VALIDATE(Approx(collision1.touchPoint.z, 1.0f));
	VALIDATE(collision1.contactType == ContactType_Face);

	Sphere edgeTapAttackSphere{ Vec3{ -10, 1.0, 0.0f }, 2.0f };

	auto collision2 = CollideBoundingBoxAndSphere(cube, edgeTapAttackSphere, Vec3{ 0, 1.0, 0 });
	VALIDATE(Approx(collision2.t, 0.7f));
	VALIDATE(Approx(collision2.touchPoint.x, -1));
	VALIDATE(Approx(collision2.touchPoint.y, 1));
	VALIDATE(Approx(collision2.touchPoint.z, 0.0f));
	VALIDATE(collision2.contactType == ContactType_Face);

	Sphere zed{ Vec3{ -10.0f, 0, 0.5f }, 2.0f };
	Collision edge = CollideEdgeAndSphere(Edge{ { 0, 0, -1 }, { 0, 0, 1 } }, zed, Vec3{ 0, 0.0, 0.5f });
	VALIDATE(edge.contactType == ContactType_Edge);
	VALIDATE(edge.isDegenerate == false);
	VALIDATE(Approx(edge.t, 0.8f));
	VALIDATE(Approx(edge.touchPoint, Vec3{0.0f, 0.0f, 0.5f }));

	Sphere edgeAttackSphere{ Vec3{ -10, 2.0, 0.0f }, 2.0f };
	auto collision3 = CollideBoundingBoxAndSphere(cube, edgeAttackSphere, Vec3{ 0, 2.0, 0 });

	float collisionTime = (9.0f - sqrtf(3.0f)) / 10.0f;

	VALIDATE(Approx(collision3.t, collisionTime));
	VALIDATE(Approx(collision3.touchPoint.x, -1));
	VALIDATE(Approx(collision3.touchPoint.y, 1));
	VALIDATE(Approx(collision3.touchPoint.z, 0.0f));
	VALIDATE(collision3.contactType == ContactType_Edge);

	auto edgeTest2 = CollideEdgeAndSphere(Edge{ { 0, 0, 0.01f},{ 0, 0, -0.01f } }, edgeAttackSphere, Vec3{ 0, 2.0, 0 } );
	VALIDATE(edgeTest2.contactType == ContactType_Edge);

	auto edgeTest3 = CollideEdgeAndSphere(Edge{ { 0, 0, -0.01f },{ 0, 0, -0.02f } }, edgeAttackSphere, Vec3{ 0, 2.0, 0 });
	VALIDATE(edgeTest3.contactType == ContactType_None);

	Collision ptTest = CollideVertexAndSphere({ 0, 2.0f, 0.0f }, edgeAttackSphere, { 0, 2.0f, 0.0f });
	VALIDATE(ptTest.contactType == ContactType_Vertex);
	VALIDATE(Approx(ptTest.t, 0.8f));

	Collision ptTest2 = CollideVertexAndSphere({ 0, 0.001f, 0.0f }, edgeAttackSphere, { 0, 2.0f, 0.0f });
	VALIDATE(ptTest2.contactType == ContactType_Vertex);
	
	Collision ptTest3 = CollideVertexAndSphere({ 0, -0.001f, 0.0f }, edgeAttackSphere, { 0, 2.0f, 0.0f });
	VALIDATE(ptTest3.contactType == ContactType_None);

   {
      Vec2 a = { 1, 2 }, b = { 9, 2 };
      Vec2 c = { 0, 1 }, d = { 0, 3 };
      float t, u;
      if (!GetLineIntersect(a, b, c, d, t, u))
      {
         Throw(0, "Bad intersect!");
      }
      VALIDATE(u == 0.5f);
      VALIDATE(t == -0.125f);
   }

   {
      Vec2 a = { 1, 2 }, b = { 9, 2 };
      Vec2 c = { 4, 2 }, d = { 5, 2 };
      float t, u;
      if (GetLineIntersect(a, b, c, d, t, u))
      {
         Throw(0, "Bad intersect!");
      }
   }

   {
      Vec2 a{ 0, 1 }, b{ 0, 2 };
      Vec2 c{ 0, 2 }, d{ 0, 3 };
      VALIDATE(DoParallelLinesIntersect(a, b, c, d));
   }

   {
      Vec2 a{ 1, 0 }, b{ 2, 0 };
      Vec2 c{ 2, 0 }, d{ 3, 0 };
      VALIDATE(DoParallelLinesIntersect(a, b, c, d));
   }

   {
      Vec2 a{ 1, 1 }, b{ 3, 3 };
      Vec2 c{ 2, 2 }, d{ 5, 5 };
      VALIDATE(DoParallelLinesIntersect(a, b, c, d));
   }

   {
      Vec2 a{ 1, 1 }, b{ 3, 3 };
      Vec2 c{ 3.01f, 3.01f }, d{ 5, 5 };
      VALIDATE(!DoParallelLinesIntersect(a, b, c, d));
   }
}

void  ValidateProjectionLib()
{
   Matrix4x4 projection = Matrix4x4::GetRHProjectionMatrix(90_degrees, 2.0f, 0.3_metres, 3000.3_metres);

   Vec4 xNear{ 1.0f, 1.0f, -0.3_metres, 1.0f };
   Vec4 xFar1{ 1.0f, 1.0f, -2990_metres, 1.0f };
   Vec4 xFar2{ 1.0f, 1.0f, -3010_metres, 1.0f };

   Vec4 xn = projection * xNear;
   Vec4 xf1 = projection * xFar1;
   Vec4 xf2 = projection * xFar2;

   VALIDATE(xn.x == 0.5f);
   VALIDATE(xn.y == 1.0f);
   VALIDATE(xn.z == 0.0f);
   VALIDATE(xn.w > 0.0f);

   VALIDATE(xf1.x == 0.5f);
   VALIDATE(xf1.y == 1.0f);
   VALIDATE((xf1.z / xf1.w) < 1.0f);
   VALIDATE((xf2.z / xf2.w) > 1.0f);

   Matrix4x4 translation = Matrix4x4::Translate(Vec3{ 0,0,-0.3_metres });

   Matrix4x4 PT = projection * translation;

   Vec4 xAt0{ 1.0f, 1.0f, 0, 1.0f };
   Vec4 x0 = PT * xAt0;

   VALIDATE(xn.x == x0.x);
   VALIDATE(xn.y == x0.y);
   VALIDATE(xn.z == x0.z);
   VALIDATE(xn.w == x0.w);
}

void validatePenetration()
{
   // We need to test case when edge is within sphere
   Sphere penetrator{ Vec3{ 0, -0.9f, 0.0f }, 1.0f };
   auto c = CollideEdgeAndSphere(Edge{ { -10, 0, 0 },{ 10, 0, 0 } }, penetrator, Vec3{ 0, 1.2f, 0 });
   VALIDATE(c.contactType == ContactType_Penetration);
   VALIDATE(c.t == 0);

   bool match = c.touchPoint == Vec3{ 0, 0, 0 };
   VALIDATE(match);
}

#include "rococo.rings.inl"

void validateTeselator()
{
	{
		const Vec2 triangle[3] =
		{
			{ 1.0f ,1.0f },
			{ 0.0f, 0.0f },
			{ 0.0f, 1.0f }
		};

		Ring<Vec2> clockwiseTri(triangle, 3);
		VALIDATE(IsClockwiseSequential(clockwiseTri));
	}

	{
		const Vec2 triangle[3] =
		{
			{ 0.0f, 0.0f },
			{ 1.0f ,1.0f },
			{ 0.0f, 1.0f }
		};

		Ring<Vec2> anticlockwiseTri(triangle, 3);
		VALIDATE(!IsClockwiseSequential(anticlockwiseTri));
	}

	Vec2 perimeter[5] =
	{
		{ 0.0f, 2.0f },
		{ 2.0f, 2.0f },
		{ 2.0f, 0.0f },
		{ 0.0f, 0.0f },
		{ 1.0f, 1.0f }
	};

	RingManipulator<Vec2> ring(perimeter, 5);

	Ring<Vec2> clockwisePerimeter(perimeter, 5);
	VALIDATE(IsClockwiseSequential(clockwisePerimeter));

	struct :I2dMeshBuilder
	{
		void Append(const Triangle2d& /* t */) override
		{
		}
	} builder;

	TesselateByEarClip(builder, ring);
}

void validateConeCode()
{
	{
		Vec3 eye = { 4.550099f, 1.103791f, 1.991499f };
		Vec3 dir = { -0.867786f, 0.496937f, 0.000863f };
		auto coneAngle = 0_degrees;
		Vec3 pos1 = { -18.f , 14.f, 2.f };
		auto cc = GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(eye, dir, coneAngle, pos1);
	//	VALIDATE(cc.t == 5.0f);
	}

	{
		Vec3 eye = { 0, 0, 0 };
		Vec3 dir = { 0, 1, 0 };
		auto coneAngle = 45_degrees;
		Vec3 pos1 = { -4 , 1, 0 };
		auto cc = GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(eye, dir, coneAngle, pos1);
		VALIDATE(cc.t == 5.0f);
	}

	{
		Vec3 eye = { -1, 0, 0 };
		Vec3 dir = { 1,  0, 0 };
		auto coneAngle = 45_degrees;
		Vec3 pos1 = { 1 , 4, 0 };
		auto cc = GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(eye, dir, coneAngle, pos1);
		VALIDATE(cc.t == 6.0f);
	}

	{
		Vec3 eye = { 0, 0, 0 };
		Vec3 dir = { 1,  0, 0 };
		auto coneAngle = 45_degrees;
		Vec3 pos1 = { -4 , 8, 0 };
		auto cc = GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(eye, dir, coneAngle, pos1);
		VALIDATE(cc.t == -12.0f);
	}

	{
		Vec3 eye = { 0, 0, 0 };
		Vec3 dir = { 1,  0, 0 };
		auto coneAngle = 45_degrees;
		Vec3 pos1 = { 4, 5, 0 };

		float radius = sqrtf(0.5f);
		VALIDATE(IsOutsideCone(eye, dir, coneAngle, { pos1, radius - 0.01f }));
		VALIDATE(!IsOutsideCone(eye, dir, coneAngle, { pos1, radius + 0.01f }));
	}
}

void validateAABB()
{
	AABB aabb;
	aabb << Vec3 {-2, -1, 0};
	aabb << Vec3 { 2,  1, 1};

	Matrix4x4 Rz = Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 45.0f });
	AABB newBounds = aabb.RotateBounds(Rz);

	VALIDATE(newBounds.minXYZ.x < -2.11 && newBounds.minXYZ.x > -2.13);
	VALIDATE(newBounds.maxXYZ.x > 2.11 && newBounds.maxXYZ.x < 2.13);
	VALIDATE(aabb.maxXYZ.z == newBounds.maxXYZ.z);
	VALIDATE(aabb.minXYZ.z == newBounds.minXYZ.z);
}

cstr s[8] =
{
	"apple",
	"belt",
	"bodkin",
	"mangle",
	"esperanto",
	"kickoff",
	"yada",
	"handheld-orange"
};

#ifdef _DEBUG
enum { NumberOfIterations = 1'000'000 };
#else
enum { NumberOfIterations = 33'000'000 };
#endif
void TimeSTDUNMAP()
{
	std::unordered_map<std::string, int> m =
	{ 
		{"apple", 1},
		{"bodkin", 1},
		{"candle", 1},
		{"dabble", 1},
		{"eggs", 1},
		{"flower", 1},
		{"grumpy", 1},
		{"handheld", 1}
	};

	Random::RandomMT rng;
	rng.Seed((uint32)Time::TickCount());

	int count = 0;

	auto start = Time::TickCount();

	for (int i = 0; i < NumberOfIterations; ++i)
	{
		uint32 index = rng() & 0x7;
		auto c = s[index];
		auto j = m.find(c);
		if (j != m.end())
		{
			count++;
		}
	}

	auto end = Time::TickCount();

	auto dt = end - start;

	double DT = dt / (double)Time::TickHz();

	if (count == 0) return;

	printf("std::unordered_map<std::string,int> %0.lf searches per second \n", NumberOfIterations / DT);

	// string map, 33 million searches per second;
}

void TimeStringMap()
{
	stringmap<int> m =
	{
		{"apple", 1},
		{"bodkin", 1},
		{"candle", 1},
		{"dabble", 1},
		{"eggs", 1},
		{"flower", 1},
		{"grumpy", 1},
		{"handheld", 1}
	};

	Random::RandomMT rng;
	rng.Seed((uint32)Time::TickCount());

	int count = 0;

	auto start = Time::TickCount();

	for (int i = 0; i < 3'000'000; ++i)
	{
		uint32 index = rng() & 0x7;
		auto c = s[index];
		auto j = m.find(c);
		if (j != m.end())
		{
			count++;
		}
	}

	auto end = Time::TickCount();

	auto dt = end - start;

	double DT = dt / (double)Time::TickHz();

	if (count == 0) return;

	printf("stringmap<int>:  %0.lf searches per second \n", NumberOfIterations / DT);
}

void ValidateDictionary()
{
	HString a = "Geoff";
	printf("%s\n", a.c_str());

	VALIDATE(a.length() == 5);

	a = "Mike";
	printf("%s\n", a.c_str());

	VALIDATE(a.length() == 4);

	HString b(a);

	printf("%s\n", b.c_str());

	VALIDATE(b.length() == 4);

	Dictionary d;
	AddUnique(d, "Geoff", &d);
	AddUnique(d, "Mike", nullptr);
	AddUnique(d, "Barbara", nullptr);

	void* ptr = &ptr;
	VALIDATE(d.TryFind("Geoff", ptr));
	VALIDATE(ptr == &d);

	struct : IDictionaryEnumerator
	{
		EnumControl OnIteration(cstr key, size_t keyLength, void* buffer) override
		{
			printf("%s: %llu chars. 0x%llX value\n", key, keyLength, (size_t)buffer);
			return ENUM_CONTINUE;
		}
	} e;
	d.Enumerate(e);

	struct : IDictionaryEnumerator
	{
		EnumControl OnIteration(cstr key, size_t keyLength, void* buffer) override
		{
			UNUSED(buffer);
			UNUSED(keyLength);

			if (key[0] == 'G' || key[0] == 'M')
			{
				return ENUM_ERASE_AND_CONTINUE;
			}
			else
			{
				return ENUM_CONTINUE;
			}
		}
	} f;
	d.Enumerate(f);

	printf("Deleted Geoff and Mike\n");
	d.Enumerate(e);
}

#include <rococo.quadtree.h>

void TestQuadtree()
{
	QuadtreeCreateContext qcc;
	qcc.centre = { 0,0 };
	qcc.minSpan = 1.0f;
	qcc.span = 32.0f;
	AutoFree<IQuadtreeSupervisor> quad = CreateLooseQuadtree(qcc);

	QuadtreeObject obj;
	obj.centre = { -4.0f,12.0f };
	obj.span = 8.0f;
	auto& pocket = quad->Insert(obj);
	UNUSED(pocket);
	
	struct CLOSURE : IEventCallback<QuadtreePocket>
	{
		bool found = false;
		void OnEvent(QuadtreePocket& pocket)
		{
			UNUSED(pocket);
		//	printf("(%f %f)", pocket.object.centre.x, pocket.object.centre.y);
			found = true;
		}
	};

	CLOSURE cb1;
	quad->EnumerateDescendants({ -0.001f, 7.999f }, cb1);
	VALIDATE(!cb1.found);

	CLOSURE cb2;
	quad->EnumerateDescendants({ -0.001f, 8.001f }, cb2);
	VALIDATE(cb2.found);

	CLOSURE cb3;
	quad->EnumerateDescendants({ 0.001f, 8.001f }, cb3);
	VALIDATE(!cb3.found);

	CLOSURE cb4;
	quad->EnumerateDescendants({ -8.001f, 8.001f }, cb4);
	VALIDATE(!cb4.found);

	CLOSURE cb5;
	quad->EnumerateDescendants({ -8.00f, 8.001f }, cb5);
	VALIDATE(cb5.found);

	CLOSURE cb6;
	quad->EnumerateDescendants({ -7.99f, 8.001f }, cb6);
	VALIDATE(cb6.found);

	CLOSURE cb7;
	quad->EnumerateDescendants({ -7.0f, 16.001f }, cb7);
	VALIDATE(!cb7.found);

	CLOSURE cb8;
	quad->EnumerateDescendants({ -7.0f, 16.00f }, cb8);
	VALIDATE(cb8.found);

	CLOSURE cb9;
	quad->EnumerateDescendants({ -7.0f, 16.01f }, cb8);
	VALIDATE(!cb9.found);
}

#include <rococo.octree.h>

void TestOctree()
{
	OctreeCreateContext occ;
	occ.centre = { 0,0,0 };
	occ.span = 2000_metres;
	occ.minSpan = 0.01_metres;
	AutoFree<IOctreeSupervisor> octree = CreateLooseOctree(occ);

	OctreeObject obj1;
	obj1.centre = { 0,0,0 };
	obj1.span = 2001_metres;
	auto& pocket = octree->Insert(obj1);
	pocket.context = 1;

	OctreeObject obj2;
	obj2.centre = { 0,0,0 };
	obj2.span = 1999_metres;
	auto& pocket2 = octree->Insert(obj2);
	pocket2.context = 2;

	OctreeObject obj3;
	obj3.centre = { 0,0,0 };
	obj3.span = 2000_metres;
	auto& pocket3 = octree->Insert(obj3);
	pocket3.context = 3;


	OctreeObject obj4;
	obj4.centre = { 0,0,0 };
	obj4.span = 999_metres;
	auto& pocket4 = octree->Insert(obj4);
	pocket4.context = 4;

	OctreeObject obj5;
	obj5.centre = { -0.5,0,0 };
	obj5.span = 999_metres;
	auto& pocket5 = octree->Insert(obj5);
	pocket5.context = 5;

	OctreeObject obj6;
	obj6.centre = { 0,0.5,0 };
	obj6.span = 999_metres;
	auto& pocket6 = octree->Insert(obj6);
	pocket6.context = 6;

	OctreeObject obj7;
	obj7.centre = { 0,0,0.5 };
	obj7.span = 999_metres;
	auto& pocket7 = octree->Insert(obj7);
	pocket7.context = 7;

	OctreeObject obj8;
	obj8.centre = { 0.5,0.5,0.5 };
	obj8.span = 999_metres;
	auto& pocket8 = octree->Insert(obj8);
	pocket8.context = 8;

	struct : IEventCallback<OctreePocket>
	{
		std::vector<uint64> ids;
		void OnEvent(OctreePocket& pocket) override
		{
			ids.push_back(pocket.context);
		}
	} knockOff;
	octree->EnumerateDescendants({ 1.0f, 1.0f, 1.0f }, knockOff);

	VALIDATE(knockOff.ids.size() == 8);

	knockOff.ids.clear();

	octree->EnumerateDescendants({ -500.0f, -10.0f, -10.0f }, knockOff);

	VALIDATE(knockOff.ids.size() == 7);

	Rococo::Random::RandomMT rng;

	OctreeCreateContext occ2;
	occ2.centre = { 0,0,0 };
	occ2.span = 2000_metres;
	occ2.minSpan = 0.01_metres;
	IOctreeSupervisor* octree2 = CreateLooseOctree(occ2);

	auto start = Time::TickCount();
	for (int i = 0; i < 100'000; ++i)
	{
		OctreeObject object;
		object.centre.x = Rococo::Random::NextFloat(rng, -1000.0f, 1000.0f);
		object.centre.y = Rococo::Random::NextFloat(rng, -1000.0f, 1000.0f);
		object.centre.z = Rococo::Random::NextFloat(rng, -1000.0f, 1000.0f);
		object.span = Rococo::Random::NextFloat(rng, 0.01f, 10.0f);
		octree2->Insert(object);
	}
	auto dt = Time::TickCount() - start;

	size_t pocketBytes, nodeBytes;
	octree2->GetApproxMemoryUse(pocketBytes, nodeBytes);

	printf("100,000 item memory cost: %llu\n", pocketBytes + nodeBytes);

	printf("100,000 item insertion time into Octree: %f seconds\n", dt / (double)Time::TickHz());

	start = Time::TickCount();
	octree2->Clear();
	dt = Time::TickCount() - start;

	printf("100,000 item clear time from Octree: %f seconds\n", dt / (double)Time::TickHz());

	start = Time::TickCount();
	for (int i = 0; i < 100'000; ++i)
	{
		OctreeObject object;
		object.centre.x = Rococo::Random::NextFloat(rng, -1000.0f, 1000.0f);
		object.centre.y = Rococo::Random::NextFloat(rng, -1000.0f, 1000.0f);
		object.centre.z = Rococo::Random::NextFloat(rng, -1000.0f, 1000.0f);
		object.span = Rococo::Random::NextFloat(rng, 0.01f, 10.0f);
		octree2->Insert(object);
	}
	dt = Time::TickCount() - start;

	printf("100,000 item second insertion time into Octree: %f seconds\n", dt / (double)Time::TickHz());

	octree2->GetApproxMemoryUse(pocketBytes, nodeBytes);

	printf("100,000 item memory cost: %llu\n", pocketBytes + nodeBytes);

	start = Time::TickCount();
	octree2->Clear();
	dt = Time::TickCount() - start;

	printf("100,000 item second clear time from Octree: %f seconds\n", dt / (double)Time::TickHz());

	start = Time::TickCount();
	octree2->Free();

	dt = Time::TickCount() - start;

	printf("100,000 item deletion time from Octree: %f seconds\n", dt / (double)Time::TickHz());
}

#include <rococo.sxytype-inference.h>

using namespace Rococo::Sex::Inference;

void TestCodeInference()
{
	cstr bad_code = 
R"(
	(function IncCat (Float32 catastrophe)(mangy cat)(Int32 cat) -> : (cat += 1))
)";

	FaultTolerantSexyTypeInferenceEngine engine(bad_code);
	cstr cat1 = strstr(bad_code, "cat");
	cstr cat2 = strstr(cat1 + 1, "cat");
	cstr cat3 = strstr(cat2 + 1, "cat");

	// cat4 points to the third instance of cat. Our engine is to be used for autocompletion, in this case, we want to infer the type of cat, which should yield 'Int32'
	// (mangy cat) is a syntax error, but our type inference engine does not require code to be 100% correct.
	cstr cat4 = strstr(cat3 + 1, "cat");

	VALIDATE(cat4 != nullptr);

	auto inference = engine.InferLocalVariableVariableType({ cat4, cat4 + 3 });
	VALIDATE(Length(inference.declarationType) > 0);
	VALIDATE(Length(inference.declarationVariable) > 0);
	VALIDATE(Eq(inference.declarationType, "Int32"_fstring));
}

void TestCodeInferenceInterfaces()
{
	cstr bad_code =
		R"(
	(function IncCat (Sys.Type.IStringBuilder sb) -> : (sb.Append))
)";

	FaultTolerantSexyTypeInferenceEngine engine(bad_code);
	cstr sbPos = strstr(bad_code, "sb.");

	VALIDATE(sbPos != nullptr);

	auto inference = engine.InferLocalVariableVariableType({ sbPos, sbPos + 3 });
	VALIDATE(Length(inference.declarationType) > 0);
	VALIDATE(Length(inference.declarationVariable) > 0);
	VALIDATE(Eq(inference.declarationType, "Sys.Type.IStringBuilder"_fstring));

	auto inference2 = engine.InferLocalVariableVariableType({ sbPos, sbPos + 6 });
	VALIDATE(inference2.declarationType);
}

#include <rococo.csv.h>

#include <rococo.functional.h>

using namespace Rococo;

/*
void EnumerateDogs(Function<void(cstr dogName)> callback)
{
	Function<void(cstr dogName)> f = callback;
	Function<void(cstr dogName)> g = f;
	Function<void(cstr dogName)> h;
	h = g;

	Function<void(cstr dogName)> nullCallback;
	f = nullCallback;

	nullCallback.InvokeElseDefault("Baby");

	f.Invoke("Rover");
	g.Invoke("Lady");
	h.Invoke("Bruno");
}

void EnumerateCats(SmallStackFunction<void(cstr catName)> callback)
{
	SmallStackFunction<void(cstr catName)> f = callback;
	SmallStackFunction<void(cstr catName)> g = f;
	SmallStackFunction<void(cstr catName)> h;
	h = g;

	SmallStackFunction<void(cstr catName)> nullCallback;
	nullCallback.InvokeElseDefault("Baby");

	f.Invoke("Fluffy");
	g.Invoke("Doll");
	h.Invoke("Mitten");
}

void TestDelegates()
{
	Matrix4x4 i {1,2};
	EnumerateDogs(
		[i](cstr dogName) 
		{ 
			printf("dogName: %s\n", dogName); 
		}
	);

	EnumerateCats(
		[i](cstr catName) 
		{ 
			printf("catName: %s\n", catName);
		}
	);
}
*/

void TestRayInteresectWithScreen1()
{
	constexpr float eyeHeight = 1.0f;

	// We will put the eye of the world ray 4 metres North of the world map origin and 1 metres above the ground. We have the world ray pointing South
	Ray worldRayPointingSouth = { { 0, 4.0f, eyeHeight }, { 0, -1.0f, 0.0f} };

	FPSAngles cameraOrientation;
	cameraOrientation.elevation = 0_degrees;
	cameraOrientation.heading = 0_degrees; // due north
	cameraOrientation.tilt = 0_degrees;

	Matrix4x4 worldToCameraTransform;
	Vec3 cameraPosition = { 0, 0, eyeHeight }; // Position they camera at the same altitude as the world ray
	Rococo::FPS::SetWorldToCameraTransformToFPSRHMapSystem(OUT worldToCameraTransform, cameraOrientation, cameraPosition);

	auto fov = 90_degrees;
	Matrix4x4 cameraToScreenProjection = Matrix4x4::GetRHProjectionMatrix(fov, 1.0f, 1.0f, 100.0f);

	Vec2i intersectCoordinate;
	VALIDATE(Rococo::Rays::TryGet3DRayIntersectWithScreen(worldRayPointingSouth, worldToCameraTransform, cameraToScreenProjection, { 640,480 }, OUT intersectCoordinate));

	// We expect the ray to pass through the centre of the screen
	VALIDATE(intersectCoordinate.x == 320);
	VALIDATE(intersectCoordinate.y == 240);
}

void ValidateAOHemisphereKernel()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	enum { N = MAX_KERNEL_SAMPLES };

	Vec4 kernel[N];
	GenerateHemisphereKernel(kernel, N);

	Vec2 meanXY{ 0, 0 };

	for (uint32 i = 0; i < N; i++)
	{
		cr_vec4 k = kernel[i];

		// The kernel is in tangent space with +z along the surface normal, so every sample is in the upper hemisphere and clear of the tangent plane
		VALIDATE(k.w == 0.0f);
		VALIDATE(k.z > 0.0f);

		float len = Length(AsVec3(k));
		VALIDATE(len >= 0.0999f && len <= 1.0001f);

		// At least about 17 degrees above the tangent plane, so flat surfaces do not occlude themselves
		VALIDATE(k.z / len >= 0.3f);

		// Samples get further from the centre as the index rises, so more of them test the near field
		if (i > 0)
		{
			VALIDATE(len + 0.0001f >= Length(AsVec3(kernel[i - 1])));
		}

		meanXY.x += k.x / len;
		meanXY.y += k.y / len;
	}

	// The directions spread around the normal rather than leaning to one side
	meanXY.x /= N;
	meanXY.y /= N;
	VALIDATE(Length(meanXY) < 0.2f);

	// The first and last samples span the radius: the nearest at a tenth of it, the furthest at all of it
	VALIDATE(Approx(Length(AsVec3(kernel[N - 1])), 1.0f));
	VALIDATE(Length(AsVec3(kernel[0])) < 0.15f);

	// No two samples are the same
	for (uint32 i = 0; i < N; i++)
	{
		for (uint32 j = i + 1; j < N; j++)
		{
			VALIDATE(LengthSq(AsVec3(kernel[i]) - AsVec3(kernel[j])) > 1.0e-6f);
		}
	}

	// The kernel is deterministic, so every frame and every run samples the same pattern
	Vec4 kernel2[N];
	GenerateHemisphereKernel(kernel2, N);
	for (uint32 i = 0; i < N; i++)
	{
		VALIDATE(kernel[i].x == kernel2[i].x && kernel[i].y == kernel2[i].y && kernel[i].z == kernel2[i].z && kernel[i].w == kernel2[i].w);
	}

	// Smaller kernels have the same properties
	Vec4 kernel8[8];
	GenerateHemisphereKernel(kernel8, 8);
	for (uint32 i = 0; i < 8; i++)
	{
		VALIDATE(kernel8[i].z > 0.0f);
		float len = Length(AsVec3(kernel8[i]));
		VALIDATE(len >= 0.0999f && len <= 1.0001f);
	}

	VALIDATE(Approx(Length(AsVec3(kernel8[7])), 1.0f));

	bool threwOnZero = false;
	try
	{
		GenerateHemisphereKernel(kernel, 0);
	}
	catch (IException&)
	{
		threwOnZero = true;
	}
	VALIDATE(threwOnZero);

	bool threwOnTooMany = false;
	try
	{
		GenerateHemisphereKernel(kernel, N + 1);
	}
	catch (IException&)
	{
		threwOnTooMany = true;
	}
	VALIDATE(threwOnTooMany);

	bool threwOnNull = false;
	try
	{
		GenerateHemisphereKernel(nullptr, 4);
	}
	catch (IException&)
	{
		threwOnNull = true;
	}
	VALIDATE(threwOnNull);
}

void ValidateAOTargetSpan()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	Vec2i full = GetTargetSpan({ 1920, 1080 }, 1);
	VALIDATE(full.x == 1920 && full.y == 1080);

	Vec2i half = GetTargetSpan({ 1920, 1080 }, 2);
	VALIDATE(half.x == 960 && half.y == 540);

	// Odd spans round up, so the AO target covers every screen pixel
	Vec2i halfOdd = GetTargetSpan({ 1921, 1081 }, 2);
	VALIDATE(halfOdd.x == 961 && halfOdd.y == 541);

	Vec2i tiny = GetTargetSpan({ 1, 1 }, 4);
	VALIDATE(tiny.x == 1 && tiny.y == 1);

	// A minimised window has no AO target
	Vec2i empty = GetTargetSpan({ 0, 100 }, 2);
	VALIDATE(empty.x == 0 && empty.y == 0);

	Vec2i negative = GetTargetSpan({ -5, 100 }, 1);
	VALIDATE(negative.x == 0 && negative.y == 0);

	bool threwOnZeroDownscale = false;
	try
	{
		Vec2i bad = GetTargetSpan({ 1920, 1080 }, 0);
		VALIDATE(bad.x == 0); // Not reached
	}
	catch (IException&)
	{
		threwOnZeroDownscale = true;
	}
	VALIDATE(threwOnZeroDownscale);
}

void ValidateAOTexelSize()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	Vec2 texel = GetTexelSize({ 960, 540 });
	VALIDATE(Approx(texel.x, 1.0f / 960.0f) && Approx(texel.y, 1.0f / 540.0f));

	Vec2 one = GetTexelSize({ 1, 1 });
	VALIDATE(one.x == 1.0f && one.y == 1.0f);

	Vec2 none = GetTexelSize({ 0, 0 });
	VALIDATE(none.x == 0.0f && none.y == 0.0f);
}

void ValidateAORotationTile()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	static_assert(ROTATION_TILE_WIDTH * ROTATION_TILE_WIDTH == ROTATION_TILE_SIZE);

	Vec2 tile[ROTATION_TILE_SIZE];
	GenerateRotationTile(tile, ROTATION_TILE_SIZE);

	constexpr float TWO_PI = 6.28318531f;
	constexpr float STEP = TWO_PI / (float)ROTATION_TILE_SIZE;

	// Each cell is a unit rotation (cos, sin) at the centre of one of 16 equal sectors, and every sector is used once.
	// So any 4x4 block of pixels, wherever it starts, sees each rotation exactly once, and a 4x4 box blur averages out the rotation noise
	int32 sectorOfCell[ROTATION_TILE_SIZE];
	bool sectorUsed[ROTATION_TILE_SIZE] = { 0 };

	for (uint32 i = 0; i < ROTATION_TILE_SIZE; i++)
	{
		Vec2 r = tile[i];
		VALIDATE(Approx(r.x * r.x + r.y * r.y, 1.0f));

		float angle = atan2f(r.y, r.x);
		if (angle < 0) angle += TWO_PI;

		float sector = angle / STEP - 0.5f;
		int32 k = (int32)floorf(sector + 0.5f);
		VALIDATE(k >= 0 && k < (int32)ROTATION_TILE_SIZE);
		VALIDATE(fabsf(sector - (float)k) < 0.001f);
		VALIDATE(!sectorUsed[k]);
		sectorUsed[k] = true;
		sectorOfCell[i] = k;
	}

	auto circularSteps = [](int32 a, int32 b) -> int32
	{
		int32 d = abs(a - b) % (int32)ROTATION_TILE_SIZE;
		return d < (int32)ROTATION_TILE_SIZE - d ? d : (int32)ROTATION_TILE_SIZE - d;
	};

	// The tile repeats across the screen, so neighbours wrap. Edge neighbours differ by at least 3/16 of a turn, diagonal neighbours by at least 2/16
	for (int32 y = 0; y < ROTATION_TILE_WIDTH; y++)
	{
		for (int32 x = 0; x < ROTATION_TILE_WIDTH; x++)
		{
			int32 k = sectorOfCell[y * ROTATION_TILE_WIDTH + x];
			int32 right = sectorOfCell[y * ROTATION_TILE_WIDTH + (x + 1) % ROTATION_TILE_WIDTH];
			int32 below = sectorOfCell[((y + 1) % ROTATION_TILE_WIDTH) * ROTATION_TILE_WIDTH + x];
			int32 belowRight = sectorOfCell[((y + 1) % ROTATION_TILE_WIDTH) * ROTATION_TILE_WIDTH + (x + 1) % ROTATION_TILE_WIDTH];
			int32 belowLeft = sectorOfCell[((y + 1) % ROTATION_TILE_WIDTH) * ROTATION_TILE_WIDTH + (x + ROTATION_TILE_WIDTH - 1) % ROTATION_TILE_WIDTH];

			VALIDATE(circularSteps(k, right) >= 3);
			VALIDATE(circularSteps(k, below) >= 3);
			VALIDATE(circularSteps(k, belowRight) >= 2);
			VALIDATE(circularSteps(k, belowLeft) >= 2);
		}
	}

	// Deterministic
	Vec2 again[ROTATION_TILE_SIZE];
	GenerateRotationTile(again, ROTATION_TILE_SIZE);
	for (uint32 i = 0; i < ROTATION_TILE_SIZE; i++)
	{
		VALIDATE(again[i].x == tile[i].x && again[i].y == tile[i].y);
	}

	bool threwOnNull = false;
	try
	{
		GenerateRotationTile(nullptr, ROTATION_TILE_SIZE);
	}
	catch (IException&)
	{
		threwOnNull = true;
	}
	VALIDATE(threwOnNull);

	bool threwOnWrongCount = false;
	try
	{
		GenerateRotationTile(tile, ROTATION_TILE_SIZE - 1);
	}
	catch (IException&)
	{
		threwOnWrongCount = true;
	}
	VALIDATE(threwOnWrongCount);
}

void ValidateAOPlaneWeight()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	// A floor 10 units from the eye. With a relative tolerance of 0.05 a sample 0.5 units off the plane of the centre gets exp(-1)
	Vec3 P{ 3.0f, 0.0f, -7.0f };
	Vec3 N{ 0.0f, 0.0f, 1.0f };
	float depth = 10.0f;
	float tolerance = 0.05f;

	// Anywhere on the plane is the same surface, however far along it, which keeps the blur working on floors seen at grazing angles
	VALIDATE(Approx(GetPlaneWeight(P, N, depth, P, tolerance), 1.0f));
	VALIDATE(Approx(GetPlaneWeight(P, N, depth, Vec3{ 103.0f, -40.0f, -7.0f }, tolerance), 1.0f));

	float above = GetPlaneWeight(P, N, depth, Vec3{ 3.0f, 0.0f, -6.5f }, tolerance);
	float below = GetPlaneWeight(P, N, depth, Vec3{ 3.0f, 0.0f, -7.5f }, tolerance);
	VALIDATE(Approx(above, expf(-1.0f)));
	VALIDATE(Approx(below, above));

	float nearer = GetPlaneWeight(P, N, depth, Vec3{ 3.0f, 0.0f, -6.75f }, tolerance);
	float further = GetPlaneWeight(P, N, depth, Vec3{ 3.0f, 0.0f, -5.0f }, tolerance);
	VALIDATE(nearer > above && above > further);
	VALIDATE(further < 0.001f);

	// The tolerance grows with the depth of the centre, as does the size of a pixel
	VALIDATE(Approx(GetPlaneWeight(P, N, 20.0f, Vec3{ 3.0f, 0.0f, -6.0f }, tolerance), expf(-1.0f)));

	// A depth or tolerance of zero or less does not divide by zero. Only the plane itself is then the same surface
	VALIDATE(Approx(GetPlaneWeight(P, N, 0.0f, P, tolerance), 1.0f));
	VALIDATE(GetPlaneWeight(P, N, 0.0f, Vec3{ 3.0f, 0.0f, -6.0f }, tolerance) < 0.001f);
	VALIDATE(Approx(GetPlaneWeight(P, N, depth, Vec3{ 9.0f, 1.0f, -7.0f }, 0.0f), 1.0f));
	VALIDATE(GetPlaneWeight(P, N, depth, Vec3{ 3.0f, 0.0f, -6.0f }, -1.0f) < 0.001f);
}

void ValidateAONormalWeight()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	Vec3 up{ 0.0f, 0.0f, 1.0f };
	Vec3 east{ 1.0f, 0.0f, 0.0f };
	Vec3 down{ 0.0f, 0.0f, -1.0f };
	Vec3 sixtyDegrees{ 0.8660254f, 0.0f, 0.5f };

	VALIDATE(Approx(GetNormalWeight(up, up, 4.0f), 1.0f));
	VALIDATE(Approx(GetNormalWeight(up, east, 4.0f), 0.0f));
	VALIDATE(GetNormalWeight(up, down, 4.0f) == 0.0f);
	VALIDATE(Approx(GetNormalWeight(up, sixtyDegrees, 2.0f), 0.25f));
	VALIDATE(Approx(GetNormalWeight(up, sixtyDegrees, 1.0f), 0.5f));

	// A higher power is stricter
	VALIDATE(GetNormalWeight(up, sixtyDegrees, 8.0f) < GetNormalWeight(up, sixtyDegrees, 2.0f));

	// A power of zero or less turns the normal test off
	VALIDATE(GetNormalWeight(up, down, 0.0f) == 1.0f);
	VALIDATE(GetNormalWeight(up, east, -1.0f) == 1.0f);
}

void ValidateOctahedralNormals()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	auto angleBetween = [](const Vec3& a, const Vec3& b) -> float
	{
		float c = a.x * b.x + a.y * b.y + a.z * b.z;
		c = c > 1.0f ? 1.0f : (c < -1.0f ? -1.0f : c);
		return acosf(c);
	};

	auto unit = [](float x, float y, float z) -> Vec3
	{
		float len = sqrtf(x * x + y * y + z * z);
		return Vec3{ x / len, y / len, z / len };
	};

	Vec3 specials[] =
	{
		{ 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 },
		unit(1, 1, 1), unit(-1, 1, -1), unit(1, -1, -1), unit(-1, -1, -1), unit(0.001f, 0, -1), unit(0, -0.001f, -1)
	};

	for (const Vec3& n : specials)
	{
		Vec2 e = EncodeOctahedral(n);
		VALIDATE(e.x >= -1.0f && e.x <= 1.0f && e.y >= -1.0f && e.y <= 1.0f);
		Vec3 d = DecodeOctahedral(e);
		VALIDATE(Approx(d.x * d.x + d.y * d.y + d.z * d.z, 1.0f));
		VALIDATE(angleBetween(n, d) < 0.0005f);
	}

	// Directions spread over the whole sphere, including the lower hemisphere that the octahedron folds over
	constexpr int32 N = 400;
	constexpr float GOLDEN_ANGLE = 2.39996323f;

	// The compact AO target stores the encoding as 16 bit floats, whose step near 1 is 2^-11. Quantised to that step the error stays under 0.1 degrees
	constexpr float STEP = 1.0f / 2048.0f;
	constexpr float MAX_QUANTISED_ERROR = 0.1f * 3.14159265f / 180.0f;

	for (int32 i = 0; i < N; i++)
	{
		float z = 1.0f - 2.0f * ((float)i + 0.5f) / (float)N;
		float r = sqrtf(1.0f - z * z);
		float phi = GOLDEN_ANGLE * (float)i;
		Vec3 n{ r * cosf(phi), r * sinf(phi), z };

		Vec2 e = EncodeOctahedral(n);
		VALIDATE(e.x >= -1.0f && e.x <= 1.0f && e.y >= -1.0f && e.y <= 1.0f);
		VALIDATE(angleBetween(n, DecodeOctahedral(e)) < 0.0005f);

		Vec2 q{ floorf(e.x / STEP + 0.5f) * STEP, floorf(e.y / STEP + 0.5f) * STEP };
		VALIDATE(angleBetween(n, DecodeOctahedral(q)) < MAX_QUANTISED_ERROR);
	}

	// Any point of the square decodes to a unit vector, so filtered or quantised codes never give NaN or zero normals
	for (int32 j = 0; j <= 8; j++)
	{
		for (int32 i = 0; i <= 8; i++)
		{
			Vec3 d = DecodeOctahedral(Vec2{ -1.0f + 0.25f * (float)i, -1.0f + 0.25f * (float)j });
			VALIDATE(Approx(d.x * d.x + d.y * d.y + d.z * d.z, 1.0f));
		}
	}

	// A zero vector does not divide by zero. It encodes as the centre of the square, which is +z
	Vec2 zero = EncodeOctahedral(Vec3{ 0, 0, 0 });
	VALIDATE(zero.x == 0.0f && zero.y == 0.0f);
	Vec3 up = DecodeOctahedral(zero);
	VALIDATE(Approx(up.z, 1.0f));
}

void ValidateAODepthRayBasis()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	Matrix4x4 proj = Matrix4x4::GetRHProjectionMatrix(60.0_degrees, 16.0f / 9.0f, 0.1f, 1000.0f);

	// A camera at (3, -2, 1.5), turned and tilted so that every axis of the basis is exercised
	Vec3 eye{ 3.0f, -2.0f, 1.5f };
	Matrix4x4 cameraToWorld = Matrix4x4::Translate(eye) * Matrix4x4::RotateRHAnticlockwiseZ(Radians{ 0.7f }) * Matrix4x4::RotateRHAnticlockwiseX(Radians{ 1.2f });
	Matrix4x4 worldToCamera = Matrix4x4::RotateRHAnticlockwiseX(Radians{ -1.2f }) * Matrix4x4::RotateRHAnticlockwiseZ(Radians{ -0.7f }) * Matrix4x4::Translate(-eye);
	Matrix4x4 worldToScreen = proj * worldToCamera;

	DepthRayBasis basis;
	VALIDATE(TryGetDepthRayBasis(worldToScreen, basis));

	// All rays start at the eye
	VALIDATE(fabsf(basis.origin.x - eye.x) < 0.001f && fabsf(basis.origin.y - eye.y) < 0.001f && fabsf(basis.origin.z - eye.z) < 0.001f);

	// Points in front of the camera project to an NDC and a linear depth (clip w), from which the basis gives the point back: origin + w * (centre + ndc.x * dx + ndc.y * dy)
	Vec3 cameraPoints[] = { { 0, 0, -5 }, { 1.5f, -0.75f, -3 }, { -20, 9, -60 }, { 0.01f, 0.02f, -0.2f }, { 100, -50, -900 } };

	for (const Vec3& c : cameraPoints)
	{
		Vec4 world4 = cameraToWorld * Vec4{ c.x, c.y, c.z, 1.0f };
		Vec4 clip = worldToScreen * Vec4{ world4.x, world4.y, world4.z, 1.0f };

		float depth = clip.w;
		VALIDATE(Approx(depth, -c.z) || fabsf(depth + c.z) < 0.001f * -c.z);

		float ndcX = clip.x / clip.w;
		float ndcY = clip.y / clip.w;

		Vec3 ray
		{
			basis.centre.x + ndcX * basis.dx.x + ndcY * basis.dy.x,
			basis.centre.y + ndcX * basis.dx.y + ndcY * basis.dy.y,
			basis.centre.z + ndcX * basis.dx.z + ndcY * basis.dy.z
		};

		Vec3 p{ basis.origin.x + depth * ray.x, basis.origin.y + depth * ray.y, basis.origin.z + depth * ray.z };

		float tolerance = 0.0001f * depth + 0.0001f;
		VALIDATE(fabsf(p.x - world4.x) < tolerance && fabsf(p.y - world4.y) < tolerance && fabsf(p.z - world4.z) < tolerance);
	}

	// An orthographic projection has no eye point, as clip w does not vary, so there is no basis
	Matrix4x4 ortho = Matrix4x4::Identity();
	DepthRayBasis none;
	VALIDATE(!TryGetDepthRayBasis(ortho, none));
}

void ValidateAOSeparableTileAverage()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	// g.ssao.blur.ps averages 4x4 blocks of AO texels, offsets -2 to +1. The block average equals a 4 wide row average followed by a 4 tall column average,
	// and because each row and column of 4 holds each residue mod 4 once, the block sees all 16 rotations of the tile once wherever it starts. On a flat surface,
	// where every bilateral weight is 1, the rotations then cancel: the mean of the 16 unit rotation vectors is zero
	Vec2 tile[ROTATION_TILE_SIZE];
	GenerateRotationTile(tile, ROTATION_TILE_SIZE);

	auto rotationAt = [&tile](int32 x, int32 y) -> Vec2
	{
		int32 cx = ((x % ROTATION_TILE_WIDTH) + ROTATION_TILE_WIDTH) % ROTATION_TILE_WIDTH;
		int32 cy = ((y % ROTATION_TILE_WIDTH) + ROTATION_TILE_WIDTH) % ROTATION_TILE_WIDTH;
		return tile[cy * ROTATION_TILE_WIDTH + cx];
	};

	for (int32 y0 = 0; y0 < 2 * ROTATION_TILE_WIDTH; y0++)
	{
		for (int32 x0 = 0; x0 < 2 * ROTATION_TILE_WIDTH; x0++)
		{
			// Row pass then column pass, as a separable blur would do it
			Vec2 separable{ 0, 0 };
			for (int32 dy = -2; dy <= 1; dy++)
			{
				Vec2 row{ 0, 0 };
				for (int32 dx = -2; dx <= 1; dx++)
				{
					Vec2 r = rotationAt(x0 + dx, y0 + dy);
					row.x += 0.25f * r.x;
					row.y += 0.25f * r.y;
				}

				separable.x += 0.25f * row.x;
				separable.y += 0.25f * row.y;
			}

			VALIDATE(fabsf(separable.x) < 0.0001f && fabsf(separable.y) < 0.0001f);
		}
	}
}

void ValidateAORepresentativePixel()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	// Half resolution: the lower right pixel of each 2x2 block, for even and odd spans alike
	Vec2i gSpan{ 3840, 2160 };
	VALIDATE((GetRepresentativePixel(Vec2i{ 0, 0 }, gSpan, 2) == Vec2i{ 1, 1 }));
	VALIDATE((GetRepresentativePixel(Vec2i{ 5, 7 }, gSpan, 2) == Vec2i{ 11, 15 }));
	VALIDATE((GetRepresentativePixel(Vec2i{ 1919, 1079 }, gSpan, 2) == Vec2i{ 3839, 2159 }));

	Vec2i oddSpan{ 3841, 2161 };
	Vec2i oddAOSpan = GetTargetSpan(oddSpan, 2);
	VALIDATE((GetRepresentativePixel(Vec2i{ 1000, 1000 }, oddSpan, 2) == Vec2i{ 2001, 2001 }));

	// The last texel of an odd span covers only the last column, so its representative clamps onto it
	VALIDATE((GetRepresentativePixel(Vec2i{ oddAOSpan.x - 1, oddAOSpan.y - 1 }, oddSpan, 2) == Vec2i{ 3840, 2160 }));

	// Full resolution: each texel is its own pixel
	VALIDATE((GetRepresentativePixel(Vec2i{ 17, 9 }, gSpan, 1) == Vec2i{ 17, 9 }));

	// Out of range texels clamp to the G-buffer, an empty span gives the origin, and a downscale below 1 throws
	VALIDATE((GetRepresentativePixel(Vec2i{ 5000, -3 }, gSpan, 2) == Vec2i{ 3839, 0 }));
	VALIDATE((GetRepresentativePixel(Vec2i{ 5, 5 }, Vec2i{ 0, 10 }, 2) == Vec2i{ 0, 0 }));

	bool threw = false;
	try
	{
		Vec2i unused = GetRepresentativePixel(Vec2i{ 0, 0 }, gSpan, 0);
		(void) unused;
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
}

// The centre, in G-buffer pixel units, of the representative pixel of a tap texel along one axis
static float AORepresentativeCentre(int32 texel, int32 gSpan, int32 downscale)
{
	using namespace Rococo::Maths::AmbientOcclusion;
	return (float)GetRepresentativePixel(Vec2i{ texel, 0 }, Vec2i{ gSpan, 1 }, downscale).x + 0.5f;
}

void ValidateAONearestTapTexel()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	// At full resolution the tap texel is the pixel that contains the point, which is what m3 read from the G-buffer depth
	Vec2i gSpan{ 1280, 720 };
	for (float x = 0.0f; x < 1280.0f; x += 0.125f)
	{
		float y = 0.5f * x;
		Vec2i t = GetNearestTapTexel(Vec2{ x, y }, gSpan, 1);
		VALIDATE(t.x == (int32)floorf(x) && t.y == clamp((int32)floorf(y), 0, 719));
	}

	// At half resolution, of even and odd spans, the texel's representative is the nearest of all representatives, but in the last column of an odd span, and away from
	// the screen edges it is at most 1 pixel away on each axis, so a tap is compared with a depth no more than 1 pixel from it on each axis
	struct SpanCase { int32 g; int32 downscale; };
	SpanCase cases[] = { { 3840, 2 }, { 3841, 2 }, { 2160, 2 }, { 2161, 2 }, { 7, 2 }, { 1280, 1 }, { 9, 1 } };
	for (const SpanCase& c : cases)
	{
		int32 tapSpan = GetTargetSpan(Vec2i{ c.g, 1 }, c.downscale).x;
		float k = (float)c.downscale;

		for (float x = 0.0f; x < (float)c.g; x += 0.125f)
		{
			int32 t = GetNearestTapTexel(Vec2{ x, 0.5f }, Vec2i{ c.g, 4 }, c.downscale).x;
			VALIDATE(t >= 0 && t < tapSpan);

			float d = fabsf(x - AORepresentativeCentre(t, c.g, c.downscale));

			float best = 1.0e9f;
			for (int32 u = t - 3; u <= t + 3; u++)
			{
				if (u >= 0 && u < tapSpan)
				{
					best = fminf(best, fabsf(x - AORepresentativeCentre(u, c.g, c.downscale)));
				}
			}

			if (x < (float)(c.g - 1))
			{
				VALIDATE(d <= best + 0.001f);
			}

			if (x >= k && x <= (float)c.g - k)
			{
				VALIDATE(d <= 0.5f * k + 0.001f);
			}
		}
	}

	// Points beyond the screen clamp to the edge texels, and an empty span gives the origin
	VALIDATE((GetNearestTapTexel(Vec2{ -10.0f, 5000.0f }, Vec2i{ 3840, 2160 }, 2) == Vec2i{ 0, 1079 }));
	VALIDATE((GetNearestTapTexel(Vec2{ 3.0f, 3.0f }, Vec2i{ 0, 0 }, 2) == Vec2i{ 0, 0 }));
}

// The value a 16 bit float render target stores for a positive normal float, rounding to nearest even, or towards zero if truncate is true
static float AORoundToHalf(float f, bool truncate)
{
	int e;
	frexpf(f, &e); // f = m * 2^e, 0.5 <= m < 1, so the 11 significant bits of a half step by 2^(e - 11)
	float quantum = ldexpf(1.0f, e - 11);
	float n = f / quantum;
	return (truncate ? floorf(n) : nearbyintf(n)) * quantum;
}

void ValidateAOTapBias()
{
	using namespace Rococo::Maths::AmbientOcclusion;

	// At full resolution reading the 32 bit depth, the bias is m3's: bias + slopeBiasScale * depthChange
	VALIDATE(Approx(GetTapBias(0.025f, 1.0f, 0.01f, 1.0f, 0.0f, 30.0f), 0.035f));
	VALIDATE(Approx(GetTapBias(0.025f, 2.0f, 0.01f, 1.0f, 0.0f, 30.0f), 0.045f));

	// At half resolution the slope term doubles, and a 16 bit tap target adds its rounding, relative to the depth of the sample
	VALIDATE(Approx(GetTapBias(0.025f, 1.0f, 0.01f, 2.0f, 0.0f, 30.0f), 0.045f));
	VALIDATE(Approx(GetTapBias(0.025f, 1.0f, 0.01f, 2.0f, HALF_FLOAT_RELATIVE_ERROR, 30.0f), 0.045f + 30.0f / 1024.0f));

	// HALF_FLOAT_RELATIVE_ERROR covers both roundings a 16 bit float render target may use, across the depths AO uses
	for (float d = 0.0001f; d < 65000.0f; d *= 1.003f)
	{
		float probes[] = { d, nextafterf(ldexpf(1.0f, (int)ceilf(log2f(d))), 0.0f) };
		for (float p : probes)
		{
			VALIDATE(fabsf(AORoundToHalf(p, false) - p) <= HALF_FLOAT_RELATIVE_ERROR * p);
			VALIDATE(fabsf(AORoundToHalf(p, true) - p) <= HALF_FLOAT_RELATIVE_ERROR * p);
		}
	}

	// On a plane, the depth at the nearest representative pixel differs from the depth under the tap by no more than the slope term at half resolution,
	// so the plane does not occlude itself. Depth in G-buffer pixel units: z = c + a x + b y, whose largest change per pixel is max(|a|, |b|)
	Vec2i gSpan{ 64, 36 };
	float slopes[][2] = { { 0.01f, 0.0f }, { -0.03f, 0.02f }, { 0.5f, -0.5f }, { 0.0f, 2.0f } };
	for (auto& ab : slopes)
	{
		float a = ab[0], b = ab[1];
		float depthChange = fmaxf(fabsf(a), fabsf(b));
		float slack = GetTapBias(0.0f, 1.0f, depthChange, 2.0f, 0.0f, 0.0f);

		for (float y = 2.0f; y <= 34.0f; y += 0.25f)
		{
			for (float x = 2.0f; x <= 62.0f; x += 0.25f)
			{
				Vec2i t = GetNearestTapTexel(Vec2{ x, y }, gSpan, 2);
				Vec2i r = GetRepresentativePixel(t, gSpan, 2);
				float dz = a * (x - (r.x + 0.5f)) + b * (y - (r.y + 0.5f));
				VALIDATE(fabsf(dz) <= slack + 0.0001f);
			}
		}
	}
}

void ValidateAmbientOcclusionLib()
{
	ValidateAORepresentativePixel();
	ValidateAONearestTapTexel();
	ValidateAOTapBias();
	ValidateOctahedralNormals();
	ValidateAODepthRayBasis();
	ValidateAOSeparableTileAverage();
	ValidateAORotationTile();
	ValidateAOPlaneWeight();
	ValidateAONormalWeight();
	ValidateAOHemisphereKernel();
	ValidateAOTargetSpan();
	ValidateAOTexelSize();
}

// The tonemap curve of g.tonemap.ps: Narkowicz's fit of the ACES filmic curve, x(2.51x + 0.03) / (x(2.43x + 0.59) + 0.14), saturated
void ValidatePPToneMapACES()
{
	using namespace Rococo::Maths::PostProcess;

	VALIDATE(ToneMapACESFitted(0.0f) == 0.0f);

	// Negative and NaN inputs give black rather than a negative or NaN output
	VALIDATE(ToneMapACESFitted(-1.0f) == 0.0f);
	float nan = Rococo::Maths::IEEE475::BinaryToFloat(0x7FC00000);
	VALIDATE(ToneMapACESFitted(nan) == 0.0f);

	// Reference values worked out by hand from the fit
	VALIDATE(Approx(ToneMapACESFitted(1.0f), 2.54f / 3.16f));
	VALIDATE(Approx(ToneMapACESFitted(0.18f), 0.0867240f / 0.3249320f));
	VALIDATE(Approx(ToneMapACESFitted(0.5f), 0.6425f / 1.0425f));

	// Bright values roll off to white and never go above it
	VALIDATE(ToneMapACESFitted(1000.0f) == 1.0f);
	VALIDATE(ToneMapACESFitted(1.0e30f) == 1.0f);

	// Monotonic: brighter input is never darker output
	float last = 0.0f;
	for (int i = 1; i <= 4000; i++)
	{
		float x = 0.005f * (float)i;
		float y = ToneMapACESFitted(x);
		VALIDATE(y >= last);
		VALIDATE(y <= 1.0f);
		last = y;
	}

	// The shoulder compresses: well above 1 the slope is much less than at the toe
	VALIDATE(ToneMapACESFitted(4.0f) - ToneMapACESFitted(2.0f) < 0.1f);
	VALIDATE(ToneMapACESFitted(0.2f) - ToneMapACESFitted(0.1f) > 0.1f);
}

// The bright pass of g.bloom.prefilter.ps: the fraction of a colour that blooms, from its brightest channel, with a quadratic soft knee about the threshold
void ValidatePPBloomThreshold()
{
	using namespace Rococo::Maths::PostProcess;

	// Threshold 1, soft knee 0.5, so the knee runs from 0.5 to 1.5
	VALIDATE(GetBloomThresholdFactor(0.0f, 1.0f, 0.5f) == 0.0f);
	VALIDATE(GetBloomThresholdFactor(0.4f, 1.0f, 0.5f) == 0.0f);
	VALIDATE(GetBloomThresholdFactor(0.5f, 1.0f, 0.5f) == 0.0f);

	// In the knee: (b - t + k)^2 / 4k, as a fraction of b
	VALIDATE(Approx(GetBloomThresholdFactor(1.0f, 1.0f, 0.5f), 0.125f));
	VALIDATE(Approx(GetBloomThresholdFactor(0.75f, 1.0f, 0.5f), (0.0625f / 2.0f) / 0.75f));

	// At the top of the knee the curve meets the hard threshold b - t, so there is no step
	VALIDATE(Approx(GetBloomThresholdFactor(1.5f, 1.0f, 0.5f), 0.5f / 1.5f));
	VALIDATE(fabsf(GetBloomThresholdFactor(1.49f, 1.0f, 0.5f) - GetBloomThresholdFactor(1.51f, 1.0f, 0.5f)) < 0.01f);

	// Above the knee: (b - t) / b
	VALIDATE(Approx(GetBloomThresholdFactor(3.0f, 1.0f, 0.5f), 2.0f / 3.0f));
	VALIDATE(Approx(GetBloomThresholdFactor(12.0f, 1.0f, 0.5f), 11.0f / 12.0f));

	// No knee is a hard threshold
	VALIDATE(GetBloomThresholdFactor(0.99f, 1.0f, 0.0f) == 0.0f);
	VALIDATE(Approx(GetBloomThresholdFactor(2.0f, 1.0f, 0.0f), 0.5f));

	// A threshold of zero blooms everything
	VALIDATE(Approx(GetBloomThresholdFactor(0.25f, 0.0f, 0.0f), 1.0f));
	VALIDATE(Approx(GetBloomThresholdFactor(0.25f, 0.0f, 1.0f), 1.0f));

	// Always in [0, 1], rising with brightness, and safe with bad input
	float last = 0.0f;
	for (int i = 0; i <= 2000; i++)
	{
		float b = 0.01f * (float)i;
		float f = GetBloomThresholdFactor(b, 1.0f, 0.5f);
		VALIDATE(f >= 0.0f && f <= 1.0f);
		VALIDATE(f * b >= last - 0.00001f); // The blooming part, f * b, never falls as b rises
		last = f * b;
	}

	VALIDATE(GetBloomThresholdFactor(-1.0f, 1.0f, 0.5f) == 0.0f);
	float nan = Rococo::Maths::IEEE475::BinaryToFloat(0x7FC00000);
	VALIDATE(GetBloomThresholdFactor(nan, 1.0f, 0.5f) == 0.0f);
}

// The Karis average of the first bloom downsample, which weights each sample by 1 / (1 + luma) so that one very bright pixel cannot flicker as a big square of bloom
void ValidatePPKarisAverage()
{
	using namespace Rococo::Maths::PostProcess;

	VALIDATE(GetKarisWeight(Vec3{ 0, 0, 0 }) == 1.0f);
	VALIDATE(Approx(GetKarisWeight(Vec3{ 1, 1, 1 }), 0.5f));

	// Luma uses the Rec. 709 weights, so green counts most
	VALIDATE(Approx(GetLuma(Vec3{ 1, 0, 0 }), 0.2126f));
	VALIDATE(Approx(GetLuma(Vec3{ 0, 1, 0 }), 0.7152f));
	VALIDATE(Approx(GetLuma(Vec3{ 0, 0, 1 }), 0.0722f));
	VALIDATE(GetKarisWeight(Vec3{ 0, 1, 0 }) < GetKarisWeight(Vec3{ 0, 0, 1 }));

	// Equal samples average to themselves
	Vec3 same[4] = { { 2, 2, 2 }, { 2, 2, 2 }, { 2, 2, 2 }, { 2, 2, 2 } };
	Vec3 a = GetKarisAverage(same, 4);
	VALIDATE(Approx(a, Vec3{ 2, 2, 2 }));

	// A firefly among dark samples: the plain average grows without limit, the Karis average stays under 1/3 however bright it is
	for (float bright : { 10.0f, 1000.0f, 60000.0f })
	{
		Vec3 firefly[4] = { { bright, bright, bright }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
		Vec3 k = GetKarisAverage(firefly, 4);
		VALIDATE(k.x < 1.0f / 3.0f && k.x > 0.0f);
		VALIDATE(Approx(k.x, k.y) && Approx(k.y, k.z));
	}

	bool threwOnNull = false;
	try
	{
		Vec3 bad = GetKarisAverage(nullptr, 4);
		VALIDATE(bad.x == 0); // Not reached
	}
	catch (IException&)
	{
		threwOnNull = true;
	}
	VALIDATE(threwOnNull);

	bool threwOnNone = false;
	try
	{
		Vec3 bad = GetKarisAverage(same, 0);
		VALIDATE(bad.x == 0); // Not reached
	}
	catch (IException&)
	{
		threwOnNone = true;
	}
	VALIDATE(threwOnNone);
}

// The spans of the bloom mip chain: each level half the one above, rounding up, the first half the screen, stopping when a level can no longer be halved
void ValidatePPBloomMipSpans()
{
	using namespace Rococo::Maths::PostProcess;

	Vec2i spans[MAX_BLOOM_MIPS];

	// 4K, six levels
	uint32 n = GetBloomMipSpans({ 3840, 2160 }, 6, spans, MAX_BLOOM_MIPS);
	VALIDATE(n == 6);
	VALIDATE(spans[0].x == 1920 && spans[0].y == 1080);
	VALIDATE(spans[1].x == 960 && spans[1].y == 540);
	VALIDATE(spans[2].x == 480 && spans[2].y == 270);
	VALIDATE(spans[3].x == 240 && spans[3].y == 135);
	VALIDATE(spans[4].x == 120 && spans[4].y == 68);
	VALIDATE(spans[5].x == 60 && spans[5].y == 34);

	// Odd spans round up, so every texel of a level is covered by the one below
	n = GetBloomMipSpans({ 1921, 1081 }, 2, spans, MAX_BLOOM_MIPS);
	VALIDATE(n == 2);
	VALIDATE(spans[0].x == 961 && spans[0].y == 541);
	VALIDATE(spans[1].x == 481 && spans[1].y == 271);

	// A small window runs out of levels: 8x4 gives 4x2 and 2x1, then the short side cannot be halved
	n = GetBloomMipSpans({ 8, 4 }, 6, spans, MAX_BLOOM_MIPS);
	VALIDATE(n == 2);
	VALIDATE(spans[0].x == 4 && spans[0].y == 2);
	VALIDATE(spans[1].x == 2 && spans[1].y == 1);

	VALIDATE(GetBloomMipSpans({ 1, 1 }, 6, spans, MAX_BLOOM_MIPS) == 0);
	VALIDATE(GetBloomMipSpans({ 0, 1080 }, 6, spans, MAX_BLOOM_MIPS) == 0);
	VALIDATE(GetBloomMipSpans({ -5, 1080 }, 6, spans, MAX_BLOOM_MIPS) == 0);
	VALIDATE(GetBloomMipSpans({ 1920, 1080 }, 0, spans, MAX_BLOOM_MIPS) == 0);

	// Never more than asked for, than the capacity, or than MAX_BLOOM_MIPS
	VALIDATE(GetBloomMipSpans({ 3840, 2160 }, 6, spans, 3) == 3);
	VALIDATE(GetBloomMipSpans({ 65536, 65536 }, 100, spans, MAX_BLOOM_MIPS) == MAX_BLOOM_MIPS);
	VALIDATE(spans[MAX_BLOOM_MIPS - 1].x == 256 && spans[MAX_BLOOM_MIPS - 1].y == 256);

	bool threwOnNull = false;
	try
	{
		uint32 bad = GetBloomMipSpans({ 1920, 1080 }, 6, nullptr, MAX_BLOOM_MIPS);
		VALIDATE(bad == 0); // Not reached
	}
	catch (IException&)
	{
		threwOnNull = true;
	}
	VALIDATE(threwOnNull);
}

void ValidatePostProcessLib()
{
	ValidatePPToneMapACES();
	ValidatePPBloomThreshold();
	ValidatePPKarisAverage();
	ValidatePPBloomMipSpans();
}

void TestRays()
{
	TestRayInteresectWithScreen1();
}

// Distance falloff of the cone lights: a smooth window that reaches 0 at the range, over 1 + attenuation * d^2
void ValidateLightingFalloff()
{
	using namespace Maths::Lighting;

	VALIDATE(Approx(GetLightDistanceFalloff(0.0f, 10.0f, 1.0f), 1.0f));
	VALIDATE(Approx(GetLightDistanceFalloff(10.0f, 10.0f, 1.0f), 0.0f));
	VALIDATE(Approx(GetLightDistanceFalloff(15.0f, 10.0f, 1.0f), 0.0f));

	// window (1 - 0.2^4)^2 = 0.99680256, over 1 + 4
	VALIDATE(Approx(GetLightDistanceFalloff(2.0f, 10.0f, 1.0f), 0.99680256f / 5.0f));

	// No attenuation leaves only the window
	VALIDATE(Approx(GetLightDistanceFalloff(2.0f, 10.0f, 0.0f), 0.99680256f));

	// A light with no range lights nothing, and a negative distance is treated as 0
	VALIDATE(GetLightDistanceFalloff(0.0f, 0.0f, 1.0f) == 0.0f);
	VALIDATE(GetLightDistanceFalloff(1.0f, -5.0f, 1.0f) == 0.0f);
	VALIDATE(Approx(GetLightDistanceFalloff(-3.0f, 10.0f, 1.0f), 1.0f));

	// Negative attenuation would brighten with distance, so it is treated as 0
	VALIDATE(Approx(GetLightDistanceFalloff(2.0f, 10.0f, -1.0f), 0.99680256f));

	float previous = 2.0f;
	for (int i = 0; i <= 20; i++)
	{
		float f = GetLightDistanceFalloff(0.5f * i, 10.0f, 0.5f);
		VALIDATE(f <= previous && f >= 0.0f && f <= 1.0f);
		previous = f;
	}
}

// The cone of a spotlight: full inside the inner angle, none outside the outer angle, a smoothstep between
void ValidateLightingCone()
{
	using namespace Maths::Lighting;

	float cosInner = cosf(20.0f * PI() / 180.0f);
	float cosOuter = cosf(40.0f * PI() / 180.0f);

	VALIDATE(Approx(GetSpotConeFactor(1.0f, cosInner, cosOuter), 1.0f));
	VALIDATE(Approx(GetSpotConeFactor(cosInner, cosInner, cosOuter), 1.0f));
	VALIDATE(Approx(GetSpotConeFactor(cosOuter, cosInner, cosOuter), 0.0f));
	VALIDATE(Approx(GetSpotConeFactor(-1.0f, cosInner, cosOuter), 0.0f));
	VALIDATE(Approx(GetSpotConeFactor(0.5f * (cosInner + cosOuter), cosInner, cosOuter), 0.5f));

	// A hard edged cone
	VALIDATE(GetSpotConeFactor(0.9f, 0.8f, 0.8f) == 1.0f);
	VALIDATE(GetSpotConeFactor(0.7f, 0.8f, 0.8f) == 0.0f);

	// An outer angle of 180 degrees is a point light, lit in every direction
	SpotCosines point = GetSpotCosines(Degrees{ 180.0f }, Degrees{ 180.0f });
	VALIDATE(Approx(point.cosInner, -1.0f) && Approx(point.cosOuter, -1.0f));
	VALIDATE(GetSpotConeFactor(-1.0f, point.cosInner, point.cosOuter) == 1.0f);

	// The angles are half angles, from the axis. The inner angle is clamped to the outer angle, and the outer to (0, 180]
	SpotCosines spot = GetSpotCosines(Degrees{ 20.0f }, Degrees{ 40.0f });
	VALIDATE(Approx(spot.cosInner, cosInner) && Approx(spot.cosOuter, cosOuter));

	SpotCosines inverted = GetSpotCosines(Degrees{ 50.0f }, Degrees{ 40.0f });
	VALIDATE(Approx(inverted.cosInner, cosOuter) && Approx(inverted.cosOuter, cosOuter));

	SpotCosines wide = GetSpotCosines(Degrees{ -10.0f }, Degrees{ 400.0f });
	VALIDATE(Approx(wide.cosInner, 1.0f) && Approx(wide.cosOuter, -1.0f));

	SpotCosines narrow = GetSpotCosines(Degrees{ 0.0f }, Degrees{ 0.0f });
	VALIDATE(narrow.cosOuter <= 1.0f && narrow.cosOuter > 0.99f && narrow.cosInner >= narrow.cosOuter);
}

static bool IsInside(const Sphere& sphere, cr_vec3 p)
{
	return Length(p - sphere.centre) <= sphere.radius + 0.0001f;
}

// The bounding sphere of what a spotlight lights: the sector of the sphere of its range inside the outer angle
void ValidateLightingBounds()
{
	using namespace Maths::Lighting;

	Vec3 apex{ 1.0f, 2.0f, 3.0f };
	Vec3 dir{ 0.0f, 0.0f, -1.0f };

	// 30 degrees: centred R / (2 cos 30) along the axis, with that radius
	Sphere s30 = GetSpotlightBoundingSphere(apex, dir, 10.0f, Degrees{ 30.0f });
	float c = 10.0f / (2.0f * cosf(30.0f * PI() / 180.0f));
	VALIDATE(Approx(s30.radius, c));
	VALIDATE(Approx(s30.centre, apex + dir * c));

	VALIDATE(IsInside(s30, apex));
	VALIDATE(IsInside(s30, apex + dir * 10.0f));

	float rimAxial = 10.0f * cosf(30.0f * PI() / 180.0f);
	float rimRadial = 10.0f * sinf(30.0f * PI() / 180.0f);
	VALIDATE(IsInside(s30, apex + dir * rimAxial + Vec3{ rimRadial, 0.0f, 0.0f }));
	VALIDATE(IsInside(s30, apex + dir * rimAxial + Vec3{ 0.0f, -rimRadial, 0.0f }));

	// Wide cones and point lights are bounded by the sphere of the range about the light
	Sphere s70 = GetSpotlightBoundingSphere(apex, dir, 10.0f, Degrees{ 70.0f });
	VALIDATE(Approx(s70.centre, apex) && Approx(s70.radius, 10.0f));

	Sphere sPoint = GetSpotlightBoundingSphere(apex, dir, 4.0f, Degrees{ 180.0f });
	VALIDATE(Approx(sPoint.centre, apex) && Approx(sPoint.radius, 4.0f));

	// A zero direction cannot give an axis, so the sphere of the range is used
	Sphere sNoDir = GetSpotlightBoundingSphere(apex, Vec3{ 0.0f, 0.0f, 0.0f }, 4.0f, Degrees{ 30.0f });
	VALIDATE(Approx(sNoDir.centre, apex) && Approx(sNoDir.radius, 4.0f));

	// The axis is normalised
	Sphere sLong = GetSpotlightBoundingSphere(apex, Vec3{ 0.0f, 0.0f, -5.0f }, 10.0f, Degrees{ 30.0f });
	VALIDATE(Approx(sLong.centre, s30.centre) && Approx(sLong.radius, s30.radius));
}

// Culling spheres against the view frustum of a camera at the origin looking along -z
void ValidateLightingFrustum()
{
	using namespace Maths::Lighting;

	Matrix4x4 worldToScreen = Matrix4x4::GetRHProjectionMatrix(Degrees{ 60.0f }, 1.0f, 0.1f, 100.0f);

	Vec4 planes[6];
	GetFrustumPlanes(worldToScreen, planes);

	VALIDATE(!IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 0.0f, 0.0f, -10.0f }, 1.0f }));
	VALIDATE(IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 0.0f, 0.0f, 10.0f }, 1.0f }));
	VALIDATE(IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 0.0f, 0.0f, -200.0f }, 1.0f }));
	VALIDATE(!IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 0.0f, 0.0f, -200.0f }, 150.0f }));
	VALIDATE(IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 50.0f, 0.0f, -10.0f }, 1.0f }));
	VALIDATE(IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 0.0f, -50.0f, -10.0f }, 1.0f }));

	// Straddling the near plane and the side planes
	VALIDATE(!IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 0.0f, 0.0f, 0.5f }, 1.0f }));
	VALIDATE(!IsSphereOutsideFrustum(planes, Sphere{ Vec3{ 7.0f, 0.0f, -10.0f }, 2.0f }));
}

// The shadow caster is the visible light with shadows on of the highest priority, ties broken by the nearest to the eye, then the lowest index.
// The other visible lights follow in the same order. If no visible light casts shadows the first light is simply the best of them, without a shadow
void ValidateLightingSelection()
{
	using namespace Maths::Lighting;

	LightCandidate c[4];
	c[0] = { Vec3{ 10.0f, 0.0f, 0.0f }, 0, 1, 1 };
	c[1] = { Vec3{ 1.0f, 0.0f, 0.0f }, 0, 1, 1 };
	c[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, 5, 0, 1 };
	c[3] = { Vec3{ 0.0f, 0.0f, 0.0f }, 9, 1, 0 }; // culled or disabled

	Vec3 eye{ 0.0f, 0.0f, 0.0f };
	uint32 order[8] = { 99, 99, 99, 99, 99, 99, 99, 99 };
	bool hasShadowCaster = false;

	uint32 n = SelectLights(c, 4, eye, 8, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 3);
	VALIDATE(hasShadowCaster);
	VALIDATE(order[0] == 1 && order[1] == 2 && order[2] == 0);

	// Capped by the light limit and the capacity
	n = SelectLights(c, 4, eye, 2, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 2 && order[0] == 1 && order[1] == 2);

	n = SelectLights(c, 4, eye, 8, order, 1, OUT hasShadowCaster);
	VALIDATE(n == 1 && order[0] == 1 && hasShadowCaster);

	// A nearer eye changes the tie break
	n = SelectLights(c, 4, Vec3{ 9.0f, 0.0f, 0.0f }, 8, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 3 && order[0] == 0 && order[1] == 2 && order[2] == 1);

	// Without casters the best light comes first, without a shadow
	c[0].castsShadows = 0;
	c[1].castsShadows = 0;
	n = SelectLights(c, 4, eye, 8, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 3 && !hasShadowCaster);
	VALIDATE(order[0] == 2 && order[1] == 1 && order[2] == 0);

	// Full ties go to the lower index
	LightCandidate same[3];
	same[0] = { Vec3{ 1.0f, 0.0f, 0.0f }, 2, 1, 1 };
	same[1] = { Vec3{ 1.0f, 0.0f, 0.0f }, 2, 1, 1 };
	same[2] = { Vec3{ 1.0f, 0.0f, 0.0f }, 2, 1, 1 };
	n = SelectLights(same, 3, eye, 8, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 3 && order[0] == 0 && order[1] == 1 && order[2] == 2 && hasShadowCaster);

	// Nothing to select
	n = SelectLights(c, 0, eye, 8, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 0 && !hasShadowCaster);

	n = SelectLights(c, 4, eye, 0, order, 8, OUT hasShadowCaster);
	VALIDATE(n == 0 && !hasShadowCaster);

	bool threw = false;
	try
	{
		n = SelectLights(c, 4, eye, 8, nullptr, 8, OUT hasShadowCaster);
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
}

void ValidateLightingLib()
{
	ValidateLightingFalloff();
	ValidateLightingCone();
	ValidateLightingBounds();
	ValidateLightingFrustum();
	ValidateLightingSelection();
}

// The Henyey-Greenstein phase function of the volumetric fog: (1 - g^2) / (4 pi (1 + g^2 - 2 g cos)^1.5)
void ValidateFogPhase()
{
	using namespace Maths::VolumetricFog;

	// g = 0 scatters equally in every direction: 1 / (4 pi)
	float isotropic = 1.0f / (4.0f * PI());
	VALIDATE(Approx(GetHenyeyGreensteinPhase(1.0f, 0.0f), isotropic));
	VALIDATE(Approx(GetHenyeyGreensteinPhase(-1.0f, 0.0f), isotropic));
	VALIDATE(Approx(GetHenyeyGreensteinPhase(0.3f, 0.0f), isotropic));

	// g = 0.5 forward: (1 - 0.25) / (4 pi (1.25 - 1)^1.5) = 0.75 / (4 pi 0.125) = 6 / (4 pi), and backward 0.75 / (4 pi 2.25^1.5) = 0.75 / (4 pi 3.375)
	VALIDATE(Approx(GetHenyeyGreensteinPhase(1.0f, 0.5f), 6.0f / (4.0f * PI())));
	VALIDATE(Approx(GetHenyeyGreensteinPhase(-1.0f, 0.5f), (0.75f / 3.375f) / (4.0f * PI())));

	// Negative g mirrors positive g
	VALIDATE(Approx(GetHenyeyGreensteinPhase(-1.0f, -0.5f), GetHenyeyGreensteinPhase(1.0f, 0.5f)));

	// The phase integrates to 1 over the sphere: the integral of p(cos) 2 pi dcos from -1 to 1
	float gs[] = { -0.7f, 0.0f, 0.3f, 0.8f };
	for (float g : gs)
	{
		enum { N = 4000 };
		double sum = 0;
		for (int i = 0; i < N; i++)
		{
			float c = -1.0f + (2.0f * (float)i + 1.0f) / (float)N;
			sum += GetHenyeyGreensteinPhase(c, g) * 2.0 * PI() * (2.0 / N);
		}
		VALIDATE(fabs(sum - 1.0) < 0.01);
	}

	// g is clamped to [-0.99, 0.99] and the cosine to [-1, 1], so nothing is infinite
	VALIDATE(Approx(GetHenyeyGreensteinPhase(1.0f, 1.0f), GetHenyeyGreensteinPhase(1.0f, 0.99f)));
	VALIDATE(Approx(GetHenyeyGreensteinPhase(3.0f, 0.5f), GetHenyeyGreensteinPhase(1.0f, 0.5f)));
}

// The optical depth of height fog, density * exp(-falloff * (z - baseHeight)), along a straight segment
void ValidateFogOpticalDepth()
{
	using namespace Maths::VolumetricFog;

	// Uniform fog: density times length
	VALIDATE(Approx(GetHeightFogOpticalDepth(Vec3{ 0, 0, 0 }, Vec3{ 3, 4, 0 }, 0.2f, 0.0f, 0.0f), 1.0f));

	// A level segment at height z sees density * exp(-falloff (z - base)) all along it
	VALIDATE(Approx(GetHeightFogOpticalDepth(Vec3{ 0, 0, 2 }, Vec3{ 10, 0, 2 }, 0.1f, 0.5f, 1.0f), 0.1f * expf(-0.5f) * 10.0f));

	// A vertical segment from 0 to 4 with falloff 0.5 about base 0: density * (1 - e^-2) / 0.5
	float vertical = 0.3f * (1.0f - expf(-2.0f)) / 0.5f;
	VALIDATE(Approx(GetHeightFogOpticalDepth(Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 4 }, 0.3f, 0.5f, 0.0f), vertical));

	// The same either way along the segment
	VALIDATE(Approx(GetHeightFogOpticalDepth(Vec3{ 0, 0, 4 }, Vec3{ 0, 0, 0 }, 0.3f, 0.5f, 0.0f), vertical));

	// It adds up over the parts of a segment, and matches a fine numerical integration of a slanted segment
	Vec3 a{ -2, 1, 0.5f }, b{ 6, -3, 3.5f };
	Vec3 mid = (a + b) * 0.5f;
	float whole = GetHeightFogOpticalDepth(a, b, 0.25f, 0.8f, 1.0f);
	float parts = GetHeightFogOpticalDepth(a, mid, 0.25f, 0.8f, 1.0f) + GetHeightFogOpticalDepth(mid, b, 0.25f, 0.8f, 1.0f);
	VALIDATE(Approx(whole, parts));

	enum { M = 10000 };
	double numeric = 0;
	float len = Length(b - a);
	for (int i = 0; i < M; i++)
	{
		float t = ((float)i + 0.5f) / (float)M;
		float z = a.z + t * (b.z - a.z);
		numeric += 0.25 * exp(-0.8 * (z - 1.0)) * len / M;
	}
	VALIDATE(fabs(numeric - whole) < 0.0005);

	// Nearly level segments use the series, without a jump at the switch
	float nearLevel = GetHeightFogOpticalDepth(Vec3{ 0, 0, 1.0f }, Vec3{ 10, 0, 1.00001f }, 0.1f, 0.5f, 0.0f);
	VALIDATE(Approx(nearLevel, 0.1f * expf(-0.5f * 1.000005f) * 10.0f));

	// No density, no length, or a negative density or falloff give 0 or uniform fog
	VALIDATE(GetHeightFogOpticalDepth(Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, 0.3f, 0.5f, 0.0f) == 0.0f);
	VALIDATE(GetHeightFogOpticalDepth(Vec3{ 0, 0, 0 }, Vec3{ 1, 0, 0 }, -0.3f, 0.5f, 0.0f) == 0.0f);
	VALIDATE(Approx(GetHeightFogOpticalDepth(Vec3{ 0, 0, 5 }, Vec3{ 1, 0, 5 }, 0.3f, -1.0f, 0.0f), 0.3f));

	// Far below the base the exponent is capped, so the result stays finite
	float deep = GetHeightFogOpticalDepth(Vec3{ 0, 0, -1000 }, Vec3{ 1, 0, -1000 }, 1.0f, 1.0f, 0.0f);
	VALIDATE(deep > 0.0f && deep < 1.0e20f);
}

// The ray march: where the samples go, the dither, and the single scattering sum
void ValidateFogMarch()
{
	using namespace Maths::VolumetricFog;

	// Sample i of n sits at (i + jitter) / n of the way along the ray
	VALIDATE(Approx(GetRayMarchSampleFraction(0, 4, 0.5f), 0.125f));
	VALIDATE(Approx(GetRayMarchSampleFraction(3, 4, 0.5f), 0.875f));
	VALIDATE(Approx(GetRayMarchSampleFraction(1, 4, 0.0f), 0.25f));
	VALIDATE(GetRayMarchSampleFraction(3, 4, 1.0f) < 1.0f);
	VALIDATE(GetRayMarchSampleFraction(0, 4, -1.0f) == 0.0f);
	VALIDATE(GetRayMarchSampleFraction(0, 0, 0.5f) == 0.0f);

	// Interleaved gradient noise is in [0, 1) and spreads evenly over a block of pixels
	double sum = 0;
	int buckets[4] = { 0, 0, 0, 0 };
	for (int y = 0; y < 64; y++)
	{
		for (int x = 0; x < 64; x++)
		{
			float n = GetInterleavedGradientNoise((float)x, (float)y);
			VALIDATE(n >= 0.0f && n < 1.0f);
			sum += n;
			buckets[(int)(n * 4.0f) & 3]++;
		}
	}
	VALIDATE(fabs(sum / 4096.0 - 0.5) < 0.02);
	for (int b : buckets)
	{
		VALIDATE(b > 900 && b < 1150);
	}

	// Jimenez's constants: frac(52.9829189 * frac(0.06711056 x + 0.00583715 y))
	float expected = 52.9829189f * (0.06711056f * 3.0f + 0.00583715f * 5.0f);
	expected -= floorf(expected);
	VALIDATE(Approx(GetInterleavedGradientNoise(3.0f, 5.0f), expected));

	// The scattering sum telescopes: with the same light at every step, the in-scattered light is the light times one minus the total transmittance, however the steps are cut
	ScatteringState state;
	VALIDATE(state.transmittance == 1.0f && state.inscatter.x == 0.0f);

	float steps[] = { 0.1f, 0.4f, 0.05f, 0.7f, 0.25f };
	float total = 0;
	for (float tau : steps)
	{
		AddScatteringStep(state, tau, Vec3{ 2.0f, 1.0f, 0.5f });
		total += tau;
	}

	float T = expf(-total);
	VALIDATE(Approx(state.transmittance, T));
	VALIDATE(Approx(state.inscatter, Vec3{ 2.0f, 1.0f, 0.5f } * (1.0f - T)));

	// No fog lets everything through and adds nothing, and negative optical depth is treated as 0
	ScatteringState clear;
	AddScatteringStep(clear, 0.0f, Vec3{ 5, 5, 5 });
	AddScatteringStep(clear, -1.0f, Vec3{ 5, 5, 5 });
	VALIDATE(clear.transmittance == 1.0f && clear.inscatter.x == 0.0f);

	// Light that enters behind thick fog is mostly hidden
	ScatteringState thick;
	AddScatteringStep(thick, 10.0f, Vec3{ 0, 0, 0 });
	AddScatteringStep(thick, 1.0f, Vec3{ 1, 1, 1 });
	VALIDATE(thick.inscatter.x < 0.0001f);
}

// The fog target sits at the centre of each block of downscale x downscale pixels, and the upsample reads it from there, so that every pixel of a block sees the fog texels at
// the same fractions. If the texel were marched through one pixel of its block, the pixels would alternate between reading it whole and reading a blend of two, which shows as a
// fixed pattern of grain, strong on every other pixel, over the noise of the dither
void ValidateFogUpsampleGrid()
{
	using namespace Maths::VolumetricFog;

	// Centres, in pixel units where pixel p covers [p, p + 1)
	VALIDATE(Approx(GetFogTexelCentre(0, 1), 0.5f));
	VALIDATE(Approx(GetFogTexelCentre(0, 2), 1.0f));
	VALIDATE(Approx(GetFogTexelCentre(3, 2), 7.0f));
	VALIDATE(Approx(GetFogTexelCentre(1, 4), 6.0f));

	// At full resolution texel and pixel coincide
	for (int32 p = 0; p < 8; p++)
	{
		VALIDATE(Approx(GetFogUpsampleCoordinate(p, 1), (float)p));
	}

	// Each block of pixels averages to its own texel, so the upsample is centred on the grid, for every downscale
	for (int32 downscale = 2; downscale <= 4; downscale++)
	{
		for (int32 t = 0; t < 5; t++)
		{
			float sum = 0;
			for (int32 k = 0; k < downscale; k++)
			{
				sum += GetFogUpsampleCoordinate(t * downscale + k, downscale);
			}

			VALIDATE(Approx(sum / (float)downscale, (float)t));
		}
	}

	// At half resolution every pixel sees a quarter of one neighbouring texel and three quarters of the other, never the whole of one: every pixel has the same weights
	for (int32 p = 0; p < 16; p++)
	{
		float u = GetFogUpsampleCoordinate(p, 2);
		float f = u - floorf(u);
		VALIDATE(Approx(f, 0.25f) || Approx(f, 0.75f));
	}

	// The centre of a texel is where the upsample coordinate of the pixels at the middle of its block lands: coordinates round-trip through the centre
	for (int32 t = 0; t < 6; t++)
	{
		float centre = GetFogTexelCentre(t, 2);
		float u = (centre - 0.5f * 2.0f) / 2.0f;
		VALIDATE(Approx(u, (float)t));
	}
}

// The separable depth aware blur of the fog target, and the dither of the march
void ValidateFogFilter()
{
	using namespace Maths::VolumetricFog;

	// Gaussian tap weights: 1 in the middle, symmetric, falling with the offset, 0 beyond the radius
	for (int32 radius = 1; radius <= 3; radius++)
	{
		VALIDATE(Approx(GetFogBlurTapWeight(0, radius), 1.0f));

		for (int32 o = 1; o <= radius; o++)
		{
			VALIDATE(Approx(GetFogBlurTapWeight(o, radius), GetFogBlurTapWeight(-o, radius)));
			VALIDATE(GetFogBlurTapWeight(o, radius) > 0.0f);
			VALIDATE(GetFogBlurTapWeight(o, radius) < GetFogBlurTapWeight(o - 1, radius));
		}

		VALIDATE(GetFogBlurTapWeight(radius + 1, radius) == 0.0f);
		VALIDATE(GetFogBlurTapWeight(-radius - 1, radius) == 0.0f);
	}

	// The outermost tap is still worth having, or the larger radius would do nothing
	VALIDATE(GetFogBlurTapWeight(3, 3) > 0.1f);

	// A radius of 0 or less takes the centre tap only
	VALIDATE(Approx(GetFogBlurTapWeight(0, 0), 1.0f));
	VALIDATE(GetFogBlurTapWeight(1, 0) == 0.0f);

	// A wider radius spreads the weight wider
	VALIDATE(GetFogBlurTapWeight(1, 3) > GetFogBlurTapWeight(1, 1));

	// The depth weight is 1 at the same depth and falls with the difference relative to the depth: a step across a silhouette is nearly ignored, a slope is not
	VALIDATE(Approx(GetFogDepthWeight(10.0f, 10.0f, 0.1f), 1.0f));
	VALIDATE(Approx(GetFogDepthWeight(10.1f, 10.0f, 0.1f), expf(-0.1f)));
	VALIDATE(GetFogDepthWeight(10.0f, 5.0f, 0.1f) < 1.0e-4f);
	VALIDATE(GetFogDepthWeight(1.0e6f, 5.0f, 0.1f) == 0.0f);
	VALIDATE(Approx(GetFogDepthWeight(9.0f, 10.0f, 0.1f), GetFogDepthWeight(11.0f, 10.0f, 0.1f)));

	// Blurring along one axis then the other is a blur over the square: the 2D weights are the products of the 1D weights, and each pass sums its weights to normalise
	float sum1 = 0;
	for (int32 o = -2; o <= 2; o++)
	{
		sum1 += GetFogBlurTapWeight(o, 2);
	}
	VALIDATE(sum1 > 3.0f && sum1 < 4.0f);

	// The frame jitter is in [0, 1) and does not change when it is not animated
	for (uint32 frame = 0; frame < 70; frame++)
	{
		float j = GetFogFrameJitter(7.0f, 11.0f, frame, true);
		VALIDATE(j >= 0.0f && j < 1.0f);
		VALIDATE(Approx(GetFogFrameJitter(7.0f, 11.0f, frame, false), GetInterleavedGradientNoise(7.0f, 11.0f)));
	}

	// Animated, it differs from frame to frame, and repeats every 64 frames
	VALIDATE(!Approx(GetFogFrameJitter(7.0f, 11.0f, 0, true), GetFogFrameJitter(7.0f, 11.0f, 1, true)));
	VALIDATE(Approx(GetFogFrameJitter(7.0f, 11.0f, 5, true), GetFogFrameJitter(7.0f, 11.0f, 69, true)));

	// Over the frames each texel visits the whole range, so averaging frames gives the middle of it
	double sum = 0;
	for (uint32 frame = 0; frame < 64; frame++)
	{
		sum += GetFogFrameJitter(3.0f, 9.0f, frame, true);
	}
	VALIDATE(fabs(sum / 64.0 - 0.5) < 0.1);
}

void ValidateFogLib()
{
	ValidateFogPhase();
	ValidateFogOpticalDepth();
	ValidateFogMarch();
	ValidateFogUpsampleGrid();
	ValidateFogFilter();
}

// SMAA edge detection: the luma threshold and the local contrast adaptation
void ValidateAAEdges()
{
	using namespace Maths::AntiAliasing;

	VALIDATE(IsLumaEdge(0.2f, 0.1f, 0.2f, 2.0f));
	VALIDATE(!IsLumaEdge(0.05f, 0.1f, 0.05f, 2.0f));
	VALIDATE(!IsLumaEdge(0.1f, 0.1f, 0.1f, 2.0f)); // Over the threshold, not at it

	// A faint edge beside a strong one is dropped, one at least half as strong is kept
	VALIDATE(!IsLumaEdge(0.2f, 0.1f, 0.9f, 2.0f));
	VALIDATE(IsLumaEdge(0.45f, 0.1f, 0.9f, 2.0f));

	// A factor of 0 turns the adaptation off
	VALIDATE(IsLumaEdge(0.2f, 0.1f, 0.9f, 0.0f));

	// Luma of the tonemapped colour, as the shaders take it: white is 1, and green weighs most
	VALIDATE(Approx(Maths::PostProcess::GetLuma(Vec3{ 1, 1, 1 }), 1.0f));
	VALIDATE(Maths::PostProcess::GetLuma(Vec3{ 0, 1, 0 }) > Maths::PostProcess::GetLuma(Vec3{ 1, 0, 0 }));
}

// The morphological areas: the end heights, the shapes and their sums
void ValidateAAAreas()
{
	using namespace Maths::AntiAliasing;

	VALIDATE(GetEdgeEndHeight(true, false) == 0.5f);
	VALIDATE(GetEdgeEndHeight(false, true) == -0.5f);
	VALIDATE(GetEdgeEndHeight(true, true) == 0.0f);
	VALIDATE(GetEdgeEndHeight(false, false) == 0.0f);

	// Flat at both ends: nothing to blend
	MorphologicalArea none = GetMorphologicalArea(2, 3, 0.0f, 0.0f);
	VALIDATE(none.pixelTakesNeighbour == 0.0f && none.neighbourTakesPixel == 0.0f);

	// A Z shape, an edge of 4 pixels from -1/2 to +1/2, one step of a staircase. The line crosses 0 at the middle
	MorphologicalArea z3 = GetMorphologicalArea(3, 0, -0.5f, 0.5f);
	VALIDATE(Approx(z3.pixelTakesNeighbour, 0.375f) && Approx(z3.neighbourTakesPixel, 0.0f));
	MorphologicalArea z1 = GetMorphologicalArea(1, 2, -0.5f, 0.5f);
	VALIDATE(Approx(z1.neighbourTakesPixel, 0.125f) && Approx(z1.pixelTakesNeighbour, 0.0f));

	float zPositive = 0, zNegative = 0;
	for (int32 k = 0; k < 4; k++)
	{
		MorphologicalArea a = GetMorphologicalArea(k, 3 - k, -0.5f, 0.5f);
		zPositive += a.pixelTakesNeighbour;
		zNegative += a.neighbourTakesPixel;
		VALIDATE(a.pixelTakesNeighbour <= 0.5f && a.neighbourTakesPixel <= 0.5f);
	}

	// Two triangles of base 2 and height 1/2
	VALIDATE(Approx(zPositive, 0.5f) && Approx(zNegative, 0.5f));

	// A Z shape of odd length crosses 0 inside the middle pixel, which gets a little of both
	MorphologicalArea zMiddle = GetMorphologicalArea(1, 1, -0.5f, 0.5f);
	VALIDATE(Approx(zMiddle.pixelTakesNeighbour, 1.0f / 24.0f) && Approx(zMiddle.neighbourTakesPixel, 1.0f / 24.0f));

	// An L shape: one step, the other end flat. The whole edge is one triangle of base 4 and height 1/2
	MorphologicalArea l0 = GetMorphologicalArea(0, 3, 0.5f, 0.0f);
	VALIDATE(Approx(l0.pixelTakesNeighbour, 0.4375f));
	float lSum = 0;
	for (int32 k = 0; k < 4; k++)
	{
		lSum += GetMorphologicalArea(k, 3 - k, 0.5f, 0.0f).pixelTakesNeighbour;
	}
	VALIDATE(Approx(lSum, 1.0f));

	// A U shape: steps the same way at both ends. The line comes down to 0 at the middle and back up, two triangles of base 2 and height 1/2
	VALIDATE(Approx(GetMorphologicalArea(0, 3, 0.5f, 0.5f).pixelTakesNeighbour, 0.375f));
	VALIDATE(Approx(GetMorphologicalArea(1, 2, 0.5f, 0.5f).pixelTakesNeighbour, 0.125f));
	float uSum = 0;
	for (int32 k = 0; k < 4; k++)
	{
		uSum += GetMorphologicalArea(k, 3 - k, 0.5f, 0.5f).pixelTakesNeighbour;
	}
	VALIDATE(Approx(uSum, 1.0f));

	// Mirroring the edge mirrors the areas, and flipping the heights swaps the two sides
	for (int32 back = 0; back < 6; back++)
	{
		for (int32 forward = 0; forward < 6; forward++)
		{
			MorphologicalArea a = GetMorphologicalArea(back, forward, -0.5f, 0.5f);
			MorphologicalArea mirrored = GetMorphologicalArea(forward, back, 0.5f, -0.5f);
			VALIDATE(Approx(a.pixelTakesNeighbour, mirrored.pixelTakesNeighbour) && Approx(a.neighbourTakesPixel, mirrored.neighbourTakesPixel));

			MorphologicalArea flipped = GetMorphologicalArea(back, forward, 0.5f, -0.5f);
			VALIDATE(Approx(a.pixelTakesNeighbour, flipped.neighbourTakesPixel) && Approx(a.neighbourTakesPixel, flipped.pixelTakesNeighbour));
		}
	}

	// Longer edges give smaller steps per pixel: the slope is 1 / the length
	VALIDATE(GetMorphologicalArea(15, 0, -0.5f, 0.5f).pixelTakesNeighbour > GetMorphologicalArea(15, 16, -0.5f, 0.5f).pixelTakesNeighbour);

	// A single pixel edge with steps at both ends that run opposite ways: the line runs from -1/2 to +1/2 across the pixel
	MorphologicalArea single = GetMorphologicalArea(0, 0, -0.5f, 0.5f);
	VALIDATE(Approx(single.pixelTakesNeighbour, 0.125f) && Approx(single.neighbourTakesPixel, 0.125f));

	// Negative distances are treated as 0
	MorphologicalArea negative = GetMorphologicalArea(-3, 0, 0.5f, 0.0f);
	MorphologicalArea zero = GetMorphologicalArea(0, 0, 0.5f, 0.0f);
	VALIDATE(Approx(negative.pixelTakesNeighbour, zero.pixelTakesNeighbour));
}

// FXAA 3.11: the edge test, the sub-pixel blend and the edge blend
void ValidateAAFxaa()
{
	using namespace Maths::AntiAliasing;

	VALIDATE(IsFxaaEdge(0.2f, 0.8f, 0.166f, 0.0833f));
	VALIDATE(!IsFxaaEdge(0.1f, 0.8f, 0.166f, 0.0833f));	// Under 0.8 * 0.166
	VALIDATE(!IsFxaaEdge(0.05f, 0.1f, 0.166f, 0.0833f));	// Under the minimum in the dark

	VALIDATE(GetFxaaSubpixelBlend(0.5f, 0.5f, 0.4f, 0.75f) == 0.0f);
	VALIDATE(Approx(GetFxaaSubpixelBlend(0.9f, 0.5f, 0.4f, 0.75f), 0.75f));
	VALIDATE(Approx(GetFxaaSubpixelBlend(2.0f, 0.5f, 0.4f, 0.75f), 0.75f)); // Clamped
	float a = 0.5f;
	float b = a * a * (3.0f - 2.0f * a);
	VALIDATE(Approx(GetFxaaSubpixelBlend(0.7f, 0.5f, 0.4f, 1.0f), b * b));
	VALIDATE(GetFxaaSubpixelBlend(0.5f, 0.5f, 0.0f, 0.75f) == 0.0f); // No range, no blend

	VALIDATE(Approx(GetFxaaEdgeBlend(0.0f, 8.0f, true), 0.5f));
	VALIDATE(Approx(GetFxaaEdgeBlend(4.0f, 4.0f, true), 0.0f));
	VALIDATE(Approx(GetFxaaEdgeBlend(2.0f, 6.0f, true), 0.25f));
	VALIDATE(Approx(GetFxaaEdgeBlend(6.0f, 2.0f, true), 0.25f));
	VALIDATE(GetFxaaEdgeBlend(2.0f, 6.0f, false) == 0.0f);
	VALIDATE(GetFxaaEdgeBlend(0.0f, 0.0f, true) == 0.0f);
}

void ValidateAntiAliasingLib()
{
	ValidateAAEdges();
	ValidateAAAreas();
	ValidateAAFxaa();
}


// The lit fraction, in one axis, of a receiver at t, in texel units with texel k centred on k, beside an occluder that covers texels firstShadowed and above, through the box filter of
// Maths::Shadows::GetShadowFilterWeight. The texels below firstShadowed are lit
static float GetBoxFilterLitFraction1D(float t, int32 firstShadowed, int32 radius)
{
	using namespace Maths::Shadows;

	int32 base = (int32)floorf(t);
	float fraction = t - (float)base;

	float lit = 0.0f;
	for (int32 offset = -radius; offset <= radius + 1; offset++)
	{
		if (base + offset < firstShadowed)
		{
			lit += GetShadowFilterWeight(offset, fraction, radius);
		}
	}

	return lit / (float)(2 * radius + 1);
}

// The lit fraction, in one axis, of the 3x3 tap PCF the final pass used before ShadowSettings: three hardware bilinear comparisons spacing texels apart, the spacing being the
// shadowFudge of the light, 3 for the main light of t3d. Kept here to show why it banded
static float GetSpacedPCFLitFraction1D(float t, int32 firstShadowed, float spacing)
{
	float lit = 0.0f;
	for (int32 tap = -1; tap <= 1; tap++)
	{
		float p = t + spacing * (float)tap;
		int32 base = (int32)floorf(p);
		float fraction = p - (float)base;
		float litBase = base < firstShadowed ? 1.0f : 0.0f;
		float litNext = base + 1 < firstShadowed ? 1.0f : 0.0f;
		lit += (1.0f - fraction) * litBase + fraction * litNext;
	}

	return lit / 3.0f;
}

// The box filter weights: their sum, their range, and that they slide continuously from one texel to the next
void ValidateShadowFilterWeights()
{
	using namespace Maths::Shadows;

	for (int32 radius = 0; radius <= MAX_SHADOW_FILTER_RADIUS; radius++)
	{
		for (int32 i = 0; i <= 16; i++)
		{
			float fraction = (float)i / 16.0f;

			float sum = 0.0f;
			for (int32 offset = -radius; offset <= radius + 1; offset++)
			{
				float w = GetShadowFilterWeight(offset, fraction, radius);
				VALIDATE(w >= 0.0f && w <= 1.0f);
				sum += w;
			}

			VALIDATE(Approx(sum, (float)(2 * radius + 1)));

			// Nothing outside the box
			VALIDATE(GetShadowFilterWeight(-radius - 1, fraction, radius) == 0.0f);
			VALIDATE(GetShadowFilterWeight(radius + 2, fraction, radius) == 0.0f);
		}

		// The ends are bilinear: the near end loses what the far end gains
		VALIDATE(Approx(GetShadowFilterWeight(-radius, 0.25f, radius), 0.75f));
		VALIDATE(Approx(GetShadowFilterWeight(radius + 1, 0.25f, radius), 0.25f));

		// Continuity: just short of the next texel the weights are those of the next texel at fraction 0, one offset along, so nothing jumps as the receiver crosses a texel
		for (int32 offset = -radius; offset <= radius + 1; offset++)
		{
			float justShort = GetShadowFilterWeight(offset, 0.9999f, radius);
			float next = GetShadowFilterWeight(offset - 1, 0.0f, radius);
			VALIDATE(fabsf(justShort - next) < 0.001f);
		}
	}

	// Radius 0 is the plain hardware bilinear comparison
	VALIDATE(Approx(GetShadowFilterWeight(0, 0.3f, 0), 0.7f));
	VALIDATE(Approx(GetShadowFilterWeight(1, 0.3f, 0), 0.3f));
}

// A shadow edge through the box filter is one even ramp, 2 * radius + 1 texels wide. Through the old spaced taps it is a staircase, a ghost of the edge per tap, which is the banding
void ValidateShadowEdgeResponse()
{
	const int32 edge = 0;
	const float step = 1.0f / 16.0f;

	for (int32 radius = 1; radius <= Maths::Shadows::MAX_SHADOW_FILTER_RADIUS; radius++)
	{
		float expectedDrop = step / (float)(2 * radius + 1);

		for (float t = -8.0f; t < 8.0f; t += step)
		{
			float a = GetBoxFilterLitFraction1D(t, edge, radius);
			float b = GetBoxFilterLitFraction1D(t + step, edge, radius);

			// Darker towards the occluder, never lighter
			VALIDATE(b <= a + 0.0001f);

			// Inside the penumbra it darkens at the same rate all the way, with no plateau
			if (a < 0.9999f && b > 0.0001f)
			{
				VALIDATE(fabsf((a - b) - expectedDrop) < 0.0005f);
			}
		}

		// Fully lit and fully shadowed beyond the box
		VALIDATE(Approx(GetBoxFilterLitFraction1D(-(float)radius - 1.5f, edge, radius), 1.0f));
		VALIDATE(Approx(GetBoxFilterLitFraction1D((float)radius + 0.5f, edge, radius), 0.0f));
	}

	// The old filter of t3d: taps 3 texels apart. Its penumbra has flat steps between narrow ramps, each ramp a copy of the edge
	int32 plateaus = 0;
	for (float t = -8.0f; t < 8.0f; t += step)
	{
		float a = GetSpacedPCFLitFraction1D(t, edge, 3.0f);
		float b = GetSpacedPCFLitFraction1D(t + step, edge, 3.0f);
		if (a > 0.01f && a < 0.99f && fabsf(a - b) < 0.0001f)
		{
			plateaus++;
		}
	}

	VALIDATE(plateaus > 0);
}

void ValidateShadowMapSizes()
{
	using namespace Maths::Shadows;

	VALIDATE(GetShadowMapSize(100) == 256);
	VALIDATE(GetShadowMapSize(2048) == 2048);
	VALIDATE(GetShadowMapSize(3000) == 2816);
	VALIDATE(GetShadowMapSize(100000) == 8192);
	VALIDATE(GetShadowMapSize(-5) == 256);

	// The main light of t3d: a 90 degree frustum, 4.4 m above the floor, on 2048 texels gives texels 4.3 mm wide on the floor below it
	VALIDATE(Approx(GetShadowTexelWorldSize(4.4f, 1.5707963f, 2048), 2.0f * 4.4f / 2048.0f));
	VALIDATE(Approx(GetShadowTexelWorldSize(4.4f, 1.5707963f, 4096), 4.4f / 2048.0f));
	VALIDATE(GetShadowTexelWorldSize(4.4f, 1.5707963f, 0) == 0.0f);
}

void ValidateShadowLib()
{
	ValidateShadowFilterWeights();
	ValidateShadowEdgeResponse();
	ValidateShadowMapSizes();
}

// The dynamic reflection cube of Maths::ReflectionCube. See ReflectionCubeSettings in rococo.renderer.types.h
void ValidateReflectionCubeSettings()
{
	using namespace Maths::ReflectionCube;

	Graphics::ReflectionCubeSettings defaultSettings;
	Graphics::ReflectionCubeSettings settings = defaultSettings;
	ClampSettings(settings);
	VALIDATE(settings.faceSpan == 64 && settings.facesPerFrame == 1 && settings.framesPerUpdate == 1 && settings.nearPlane == defaultSettings.nearPlane && settings.farPlane == defaultSettings.farPlane);

	// Face spans are powers of two from 16 to 256, rounded down
	int32 spans[][2] = { { 100, 64 }, { 128, 128 }, { 129, 128 }, { 8, 16 }, { -3, 16 }, { 1000, 256 }, { 255, 128 }, { 256, 256 } };
	for (auto& span : spans)
	{
		settings = defaultSettings;
		settings.faceSpan = span[0];
		ClampSettings(settings);
		VALIDATE(settings.faceSpan == span[1]);
	}

	settings = defaultSettings;
	settings.facesPerFrame = 0;
	settings.framesPerUpdate = 0;
	ClampSettings(settings);
	VALIDATE(settings.facesPerFrame == 1 && settings.framesPerUpdate == 1);

	settings.facesPerFrame = 9;
	settings.framesPerUpdate = 1000;
	ClampSettings(settings);
	VALIDATE(settings.facesPerFrame == 6 && settings.framesPerUpdate == MAX_FRAMES_PER_UPDATE);

	settings = defaultSettings;
	settings.nearPlane = 0;
	settings.farPlane = 0.5f;
	ClampSettings(settings);
	VALIDATE(Approx(settings.nearPlane, 0.01f) && Approx(settings.farPlane, 1.01f));

	settings.nearPlane = 50.0f;
	settings.farPlane = 1.0e9f;
	ClampSettings(settings);
	VALIDATE(Approx(settings.nearPlane, 10.0f) && settings.farPlane == 10000.0f);

	settings.nearPlane = nanf("");
	settings.farPlane = std::numeric_limits<float>::infinity();
	ClampSettings(settings);
	VALIDATE(settings.nearPlane == defaultSettings.nearPlane && settings.farPlane == defaultSettings.farPlane);
}

void ValidateReflectionCubeSchedule()
{
	using namespace Maths::ReflectionCube;

	int32 faces[FACE_COUNT];

	// One face a frame draws the faces in turn
	for (int32 frame = 0; frame < 12; frame++)
	{
		VALIDATE(GetFacesToDraw(frame, 1, 1, faces) == 1 && faces[0] == frame % 6);
	}

	// Every face every frame
	VALIDATE(GetFacesToDraw(7, 6, 1, faces) == 6);
	for (int32 i = 0; i < 6; i++)
	{
		VALIDATE(faces[i] == i);
	}

	// Four faces a frame follow on from the faces of the frame before
	VALIDATE(GetFacesToDraw(0, 4, 1, faces) == 4 && faces[0] == 0 && faces[3] == 3);
	VALIDATE(GetFacesToDraw(1, 4, 1, faces) == 4 && faces[0] == 4 && faces[1] == 5 && faces[2] == 0 && faces[3] == 1);

	// Updates every 3 frames
	VALIDATE(GetFacesToDraw(0, 1, 3, faces) == 1 && faces[0] == 0);
	VALIDATE(GetFacesToDraw(1, 1, 3, faces) == 0);
	VALIDATE(GetFacesToDraw(2, 1, 3, faces) == 0);
	VALIDATE(GetFacesToDraw(3, 1, 3, faces) == 1 && faces[0] == 1);

	// Out of range arguments are clamped
	VALIDATE(GetFacesToDraw(-5, 0, 0, faces) == 1 && faces[0] == 0);
	VALIDATE(GetFacesToDraw(2, 10, -1, faces) == 6);

	// From the start, every face is drawn within the first ceil(6 / facesPerFrame) updates, and no face waits longer than that between draws
	for (int32 perFrame = 1; perFrame <= 6; perFrame++)
	{
		for (int32 perUpdate = 1; perUpdate <= 4; perUpdate++)
		{
			int32 updatesForAll = (6 + perFrame - 1) / perFrame;
			int64 lastDrawn[6] = { -1, -1, -1, -1, -1, -1 };
			for (int64 frame = 0; frame < 120; frame++)
			{
				int32 n = GetFacesToDraw(frame, perFrame, perUpdate, faces);
				for (int32 i = 0; i < n; i++)
				{
					int32 f = faces[i];
					VALIDATE(f >= 0 && f < 6);
					int64 previous = lastDrawn[f];
					VALIDATE(previous < 0 ? frame < updatesForAll * perUpdate : frame - previous <= updatesForAll * perUpdate);
					lastDrawn[f] = frame;
				}
			}

			for (int32 f = 0; f < 6; f++)
			{
				VALIDATE(lastDrawn[f] >= 0);
			}
		}
	}
}

// The face and (u, v) at which a D3D11 cube texture is sampled in cube space direction c, by the major axis of c. This is what tx_cubeMap.SampleLevel does in SampleEnvironment
static void LookUpCubeTexel(cr_vec3 c, int32& face, float& u, float& v)
{
	float ax = fabsf(c.x), ay = fabsf(c.y), az = fabsf(c.z);
	if (ax >= ay && ax >= az)
	{
		face = c.x > 0 ? 0 : 1;
		u = (c.x > 0 ? -c.z : c.z) / ax;
		v = -c.y / ax;
	}
	else if (ay >= az)
	{
		face = c.y > 0 ? 2 : 3;
		u = c.x / ay;
		v = (c.y > 0 ? c.z : -c.z) / ay;
	}
	else
	{
		face = c.z > 0 ? 4 : 5;
		u = (c.z > 0 ? c.x : -c.x) / az;
		v = -c.y / az;
	}
}

void ValidateReflectionCubeFaces()
{
	using namespace Maths::ReflectionCube;

	// The centres of the faces. SampleEnvironment swaps Y and Z, so face 2 (+Y) looks up the world's Z axis, and face 4 (+Z) along the world's Y axis
	VALIDATE(Approx(GetFaceDirection(0, 0, 0), Vec3{ 1, 0, 0 }));
	VALIDATE(Approx(GetFaceDirection(1, 0, 0), Vec3{ -1, 0, 0 }));
	VALIDATE(Approx(GetFaceDirection(2, 0, 0), Vec3{ 0, 0, 1 }));
	VALIDATE(Approx(GetFaceDirection(3, 0, 0), Vec3{ 0, 0, -1 }));
	VALIDATE(Approx(GetFaceDirection(4, 0, 0), Vec3{ 0, 1, 0 }));
	VALIDATE(Approx(GetFaceDirection(5, 0, 0), Vec3{ 0, -1, 0 }));

	// The world direction of a point of a face is the direction at which the shader's swizzled look up finds that point, at 49 points of every face
	for (int32 face = 0; face < 6; face++)
	{
		for (int32 i = 0; i < 7; i++)
		{
			for (int32 j = 0; j < 7; j++)
			{
				float u = -0.9f + 0.3f * (float)i;
				float v = -0.9f + 0.3f * (float)j;
				Vec3 d = GetFaceDirection(face, u, v);
				VALIDATE(Approx(Length(d), 1.0f));

				Vec3 cubeDirection{ d.x, d.z, d.y };
				int32 foundFace;
				float foundU, foundV;
				LookUpCubeTexel(cubeDirection, foundFace, foundU, foundV);
				VALIDATE(foundFace == face && Approx(foundU, u) && Approx(foundV, v));
			}
		}
	}

	bool threw = false;
	try
	{
		Vec3 never = GetFaceDirection(6, 0, 0);
		UNUSED(never);
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
}

void ValidateReflectionCubeCameras()
{
	using namespace Maths::ReflectionCube;

	Vec3 eye{ 3.0f, -2.0f, 1.6f };

	for (int32 face = 0; face < 6; face++)
	{
		Graphics::ReflectionFaceCamera camera;
		GetFaceCamera(face, eye, 0.05f, 100.0f, camera);

		VALIDATE(camera.faceIndex == face && Approx(camera.eye, eye) && Approx(camera.forward, GetFaceDirection(face, 0, 0)));

		// Right handed, as the main view is, so triangles keep their winding: right x up is the camera's +Z, which is backwards
		const Matrix4x4& w = camera.worldToCamera;
		Vec3 right{ w.row0.x, w.row0.y, w.row0.z };
		Vec3 up{ w.row1.x, w.row1.y, w.row1.z };
		Vec3 back{ w.row2.x, w.row2.y, w.row2.z };
		VALIDATE(Approx(Cross(right, up), back));
		VALIDATE(Approx(back, -camera.forward));

		// The eye is the origin of the camera
		Vec4 eyeInCamera = w * Vec4{ eye.x, eye.y, eye.z, 1.0f };
		VALIDATE(Approx(Vec3{ eyeInCamera.x, eyeInCamera.y, eyeInCamera.z }, Vec3{ 0, 0, 0 }));

		// What the face shows at (u, v) is on the screen at (u, -v), in front of the near plane and behind the far plane
		for (int32 i = 0; i < 5; i++)
		{
			for (int32 j = 0; j < 5; j++)
			{
				float u = -0.8f + 0.4f * (float)i;
				float v = -0.8f + 0.4f * (float)j;
				Vec3 p = eye + GetFaceDirection(face, u, v) * 7.0f;
				Vec4 clip = camera.worldToScreen * Vec4{ p.x, p.y, p.z, 1.0f };
				VALIDATE(clip.w > 0);
				VALIDATE(Approx(clip.x / clip.w, u) && Approx(clip.y / clip.w, -v));
				float depth = clip.z / clip.w;
				VALIDATE(depth > 0 && depth < 1.0f);
			}
		}
	}

	bool threw = false;
	try
	{
		Graphics::ReflectionFaceCamera camera;
		GetFaceCamera(0, eye, 0, 100.0f, camera);
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
}

void ValidateReflectionCubeLib()
{
	ValidateReflectionCubeSettings();
	ValidateReflectionCubeSchedule();
	ValidateReflectionCubeFaces();
	ValidateReflectionCubeCameras();
}

// The GPU particle physics of Maths::Particles. Each function has an HLSL twin in shaders/particles.api.hlsl
static Maths::Particles::ParticlePhysics NoPhysics()
{
	Maths::Particles::ParticlePhysics physics;
	memset(&physics, 0, sizeof physics);
	return physics;
}

static Maths::Particles::ParticleState ParticleAt(Vec3 position, Vec3 velocity)
{
	Maths::Particles::ParticleState p;
	memset(&p, 0, sizeof p);
	p.position = position;
	p.velocity = velocity;
	p.lifeSpan = 1000.0f;
	return p;
}

void ValidateParticleRandom()
{
	using namespace Maths::Particles;

	// Uniform enough in [0, 1): the mean and the fraction in each tenth
	enum { N = 100000 };
	int32 bins[10] = { 0 };
	double sum = 0;
	for (uint32 i = 0; i < N; i++)
	{
		float u = ToUnitFloat(ParticleHash(i));
		VALIDATE(u >= 0.0f && u < 1.0f);
		sum += u;
		bins[(int32)(u * 10.0f)]++;
	}

	VALIDATE(fabs(sum / N - 0.5) < 0.01);
	for (int32 b = 0; b < 10; b++)
	{
		VALIDATE(abs(bins[b] - N / 10) < N / 100);
	}

	// Neighbouring seeds give unrelated values
	VALIDATE(ParticleHash(1) != ParticleHash(2));
	VALIDATE(ParticleHash(0) != 0);
}

// Gravity alone is a parabola, and drag converges on the terminal velocity, which the implicit drag reaches without overshoot at any step
void ValidateParticleIntegration()
{
	using namespace Maths::Particles;

	{
		auto physics = NoPhysics();
		physics.gravity = { 0, 0, -9.81f };
		auto p = ParticleAt({ 0,0,0 }, { 1, 0, 5 });

		const float dt = 0.001f;
		for (int32 i = 0; i < 1000; i++)
		{
			IntegrateParticle(p, physics, nullptr, 0, 0.0f, dt);
		}

		// x = vt, z = v0 t - g t^2 / 2, to the first order error of semi-implicit Euler
		VALIDATE(fabsf(p.position.x - 1.0f) < 0.001f);
		VALIDATE(fabsf(p.position.z - (5.0f - 0.5f * 9.81f)) < 0.01f);
		VALIDATE(fabsf(p.velocity.z - (5.0f - 9.81f)) < 0.001f);
		VALIDATE(fabsf(p.age - 1.0f) < 0.0001f);
	}

	// Linear drag: terminal velocity g / k, relative to the wind
	for (float dt : { 0.001f, 0.1f, 1.0f, 10.0f })
	{
		auto physics = NoPhysics();
		physics.gravity = { 0, 0, -9.81f };
		physics.linearDrag = 2.0f;
		physics.wind = { 3.0f, 0, 0 };
		auto p = ParticleAt({ 0,0,0 }, { 0, 0, 0 });

		float lastSpeed = 0;
		for (int32 i = 0; i < (int32)(20.0f / dt) + 20; i++)
		{
			IntegrateParticle(p, physics, nullptr, 0, 0.0f, dt);
			float speed = -p.velocity.z;
			VALIDATE(speed <= 9.81f / 2.0f + 0.0001f); // Never overshoots
			VALIDATE(speed >= lastSpeed - 0.0001f);
			lastSpeed = speed;
		}

		VALIDATE(fabsf(p.velocity.z + 9.81f / 2.0f) < 0.001f);
		VALIDATE(fabsf(p.velocity.x - 3.0f) < 0.001f);
	}

	// Quadratic drag: terminal speed sqrt(g / k)
	{
		auto physics = NoPhysics();
		physics.gravity = { 0, 0, -9.81f };
		physics.quadraticDrag = 0.5f;
		auto p = ParticleAt({ 0,0,0 }, { 0, 0, 0 });
		for (int32 i = 0; i < 10000; i++)
		{
			IntegrateParticle(p, physics, nullptr, 0, 0.0f, 0.01f);
		}

		VALIDATE(fabsf(-p.velocity.z - sqrtf(9.81f / 0.5f)) < 0.01f);
	}

	// Spin
	{
		auto physics = NoPhysics();
		auto p = ParticleAt({ 0,0,0 }, { 0, 0, 0 });
		p.spin = 2.0f;
		IntegrateParticle(p, physics, nullptr, 0, 0.0f, 0.25f);
		VALIDATE(fabsf(p.rotation - 0.5f) < 0.0001f);
	}
}

// Heat cools exponentially and lifts the particle by buoyancy per unit of heat, so hot smoke shoots up and slows as it cools
void ValidateParticleBuoyancy()
{
	using namespace Maths::Particles;

	auto physics = NoPhysics();
	physics.buoyancy = 4.0f;
	physics.heatDecay = 0.5f;

	auto p = ParticleAt({ 0,0,0 }, { 0,0,0 });
	p.heat = 2.0f;

	const float dt = 0.001f;
	for (int32 i = 0; i < 2000; i++)
	{
		IntegrateParticle(p, physics, nullptr, 0, 0.0f, dt);
	}

	// heat(t) = h0 exp(-kt) and vz(t) = b h0 (1 - exp(-kt)) / k
	float t = 2.0f;
	VALIDATE(fabsf(p.heat - 2.0f * expf(-0.5f * t)) < 0.001f);
	float vz = 4.0f * 2.0f * (1.0f - expf(-0.5f * t)) / 0.5f;
	VALIDATE(fabsf(p.velocity.z - vz) < 0.02f);
	VALIDATE(p.velocity.x == 0 && p.velocity.y == 0);

	// A cold particle with gravity falls, a hot one with buoyancy beating gravity rises
	physics.gravity = { 0, 0, -9.81f };
	auto cold = ParticleAt({ 0,0,0 }, { 0,0,0 });
	auto hot = ParticleAt({ 0,0,0 }, { 0,0,0 });
	hot.heat = 5.0f;
	physics.heatDecay = 0.0f;
	IntegrateParticle(cold, physics, nullptr, 0, 0.0f, 0.1f);
	IntegrateParticle(hot, physics, nullptr, 0, 0.0f, 0.1f);
	VALIDATE(cold.velocity.z < 0);
	VALIDATE(hot.velocity.z > 0);
}

// The curl noise is divergence free: the central difference divergence is zero to rounding, and its curl matches the numerical curl of its potential
void ValidateParticleCurlNoise()
{
	using namespace Maths::Particles;

	const float h = 0.002f;
	float maxDivergence = 0;
	float maxGradient = 0;
	float sumSq = 0;

	for (uint32 i = 0; i < 500; i++)
	{
		Vec3 p{ 20.0f * ToUnitFloat(ParticleHash(3 * i)) - 10.0f, 20.0f * ToUnitFloat(ParticleHash(3 * i + 1)) - 10.0f, 20.0f * ToUnitFloat(ParticleHash(3 * i + 2)) - 10.0f };
		float phase = 0.37f * i;

		Vec3 dx = (GetCurlNoise(p + Vec3{ h,0,0 }, phase) - GetCurlNoise(p - Vec3{ h,0,0 }, phase)) * (0.5f / h);
		Vec3 dy = (GetCurlNoise(p + Vec3{ 0,h,0 }, phase) - GetCurlNoise(p - Vec3{ 0,h,0 }, phase)) * (0.5f / h);
		Vec3 dz = (GetCurlNoise(p + Vec3{ 0,0,h }, phase) - GetCurlNoise(p - Vec3{ 0,0,h }, phase)) * (0.5f / h);

		float divergence = dx.x + dy.y + dz.z;
		maxDivergence = max(maxDivergence, fabsf(divergence));
		maxGradient = max(maxGradient, max(fabsf(dx.x), max(fabsf(dy.y), fabsf(dz.z))));

		// The analytic curl matches the numerical curl of the potential
		Vec3 px = (GetCurlNoisePotential(p + Vec3{ h,0,0 }, phase) - GetCurlNoisePotential(p - Vec3{ h,0,0 }, phase)) * (0.5f / h);
		Vec3 py = (GetCurlNoisePotential(p + Vec3{ 0,h,0 }, phase) - GetCurlNoisePotential(p - Vec3{ 0,h,0 }, phase)) * (0.5f / h);
		Vec3 pz = (GetCurlNoisePotential(p + Vec3{ 0,0,h }, phase) - GetCurlNoisePotential(p - Vec3{ 0,0,h }, phase)) * (0.5f / h);
		Vec3 numericalCurl{ py.z - pz.y, pz.x - px.z, px.y - py.x };
		Vec3 curl = GetCurlNoise(p, phase);
		VALIDATE(Length(curl - numericalCurl) < 0.01f);

		sumSq += LengthSq(curl);
	}

	// The terms of the divergence are of the order of 1, yet they cancel
	VALIDATE(maxGradient > 0.5f);
	VALIDATE(maxDivergence < 0.01f);

	// Components of the order of 1
	float rms = sqrtf(sumSq / 500.0f);
	VALIDATE(rms > 0.3f && rms < 3.0f);
}

// Bounces: restitution of the normal speed, friction on the tangential speed, the point put back on the plane, and nothing for a particle leaving the plane
void ValidateParticleCollision()
{
	using namespace Maths::Particles;

	{
		Vec3 pos{ 1, 2, -0.1f };
		Vec3 vel{ 4, 0, -10 };
		VALIDATE(CollideWithPlane(pos, vel, Vec3{ 0,0,1 }, 0.0f, 0.5f, 0.25f));
		VALIDATE(Approx(pos.z, 0.0f) && Approx(pos.x, 1.0f));
		VALIDATE(Approx(vel.z, 5.0f));
		VALIDATE(Approx(vel.x, 3.0f));
	}

	{
		// In front of the plane: untouched
		Vec3 pos{ 0, 0, 0.1f };
		Vec3 vel{ 0, 0, -10 };
		VALIDATE(!CollideWithPlane(pos, vel, Vec3{ 0,0,1 }, 0.0f, 0.5f, 0.25f));
		VALIDATE(vel.z == -10.0f);
	}

	{
		// Behind but already leaving: pushed out, velocity kept
		Vec3 pos{ 0, 0, -0.1f };
		Vec3 vel{ 0, 0, 2 };
		VALIDATE(CollideWithPlane(pos, vel, Vec3{ 0,0,1 }, 0.0f, 0.5f, 0.25f));
		VALIDATE(Approx(pos.z, 0.0f) && vel.z == 2.0f);
	}

	{
		// A tilted plane through 0 0 1
		Vec3 n = Normalize(Vec3{ 1, 0, 1 });
		float d = -Dot(n, Vec3{ 0,0,1 });
		Vec3 pos{ 0, 0, 0.5f };
		Vec3 vel = -n * 2.0f;
		VALIDATE(CollideWithPlane(pos, vel, n, d, 1.0f, 0.0f));
		VALIDATE(fabsf(Dot(n, pos) + d) < 0.0001f);
		VALIDATE(Length(vel - n * 2.0f) < 0.0001f);
	}

	// A ball dropped with restitution e on the ground rebounds to e^2 of its height
	{
		auto physics = NoPhysics();
		physics.gravity = { 0, 0, -9.81f };
		physics.flags = PARTICLE_COLLIDE_GROUND;
		physics.restitution = 0.5f;
		auto p = ParticleAt({ 0,0,1 }, { 0,0,0 });

		float peakAfterBounce = 0;
		bool bounced = false;
		for (int32 i = 0; i < 1500; i++)
		{
			IntegrateParticle(p, physics, nullptr, 0, 0.0f, 0.0005f);
			VALIDATE(p.position.z >= 0.0f);
			if (p.velocity.z > 0) bounced = true;
			if (bounced) peakAfterBounce = max(peakAfterBounce, p.position.z);
		}

		VALIDATE(bounced);
		VALIDATE(fabsf(peakAfterBounce - 0.25f) < 0.01f);
	}
}

// Radial bursts: unit directions inside the cone, uniform over the cap, so a sphere burst has no bias, and uniform points in the ball
void ValidateParticleBursts()
{
	using namespace Maths::Particles;

	Vec3 axes[] = { {0,0,1}, {0,0,-1}, Normalize(Vec3{1,2,3}), {1,0,0} };

	for (Vec3 axis : axes)
	{
		for (float cosHalf : { 1.0f, 0.8f, 0.0f, -1.0f })
		{
			enum { N = 20000 };
			double sumDot = 0;
			Vec3 sum{ 0,0,0 };
			for (uint32 i = 0; i < N; i++)
			{
				Vec3 d = GetConeDirection(axis, cosHalf, ToUnitFloat(ParticleHash(2 * i)), ToUnitFloat(ParticleHash(2 * i + 1)));
				VALIDATE(fabsf(Length(d) - 1.0f) < 0.0001f);
				float c = Dot(d, axis);
				VALIDATE(c >= cosHalf - 0.0001f);
				sumDot += c;
				sum += d;
			}

			// Uniform over a cap: the mean cosine is (1 + cosHalf) / 2 and the mean direction lies along the axis
			VALIDATE(fabs(sumDot / N - 0.5 * (1.0 + cosHalf)) < 0.01);
			Vec3 mean = sum * (1.0f / N);
			Vec3 across = mean - axis * Dot(mean, axis);
			VALIDATE(Length(across) < 0.02f);
		}
	}

	// Uniform in the ball: an eighth of the points within half the radius
	{
		enum { N = 40000 };
		int32 inner = 0;
		for (uint32 i = 0; i < N; i++)
		{
			Vec3 p = GetPointInBall(ToUnitFloat(ParticleHash(3 * i)), ToUnitFloat(ParticleHash(3 * i + 1)), ToUnitFloat(ParticleHash(3 * i + 2)));
			float r = Length(p);
			VALIDATE(r <= 1.0001f);
			if (r < 0.5f) inner++;
		}

		VALIDATE(fabs(inner / (double)N - 0.125) < 0.01);
	}

	// The basis is orthonormal for any axis, including the poles
	for (Vec3 n : { Vec3{ 0,0,1 }, Vec3{ 0,0,-1 }, Normalize(Vec3{ 1,-2,0.5f }), Vec3{ 0,1,0 } })
	{
		Vec3 t, b;
		GetOrthonormalBasis(n, t, b);
		VALIDATE(fabsf(Length(t) - 1) < 0.0001f && fabsf(Length(b) - 1) < 0.0001f);
		VALIDATE(fabsf(Dot(t, n)) < 0.0001f && fabsf(Dot(b, n)) < 0.0001f && fabsf(Dot(t, b)) < 0.0001f);
	}
}

// Attractors pull towards their centre and fade to nothing at their radius, vortices swirl right handed about the axis, and the field mask picks the fields
void ValidateParticleForceFields()
{
	using namespace Maths::Particles;

	ForceField f;
	memset(&f, 0, sizeof f);
	f.centre = { 1, 1, 1 };
	f.radius = 2.0f;
	f.axis = { 0, 0, 1 };
	f.strength = 3.0f;
	f.softening = 0.1f;

	// Towards the centre, (1 - r/R)^2 of the strength
	Vec3 a = GetForceFieldAcceleration(f, Vec3{ 2, 1, 1 });
	VALIDATE(Approx(a.x, -3.0f * 0.25f) && Approx(a.y, 0.0f) && Approx(a.z, 0.0f));

	// Nothing beyond the radius, and at the centre
	VALIDATE(LengthSq(GetForceFieldAcceleration(f, Vec3{ 3.5f, 1, 1 })) == 0.0f);
	VALIDATE(LengthSq(GetForceFieldAcceleration(f, Vec3{ 1, 1, 1 })) < 0.0001f);

	// Off when the radius is zero
	f.radius = 0;
	VALIDATE(LengthSq(GetForceFieldAcceleration(f, Vec3{ 2, 1, 1 })) == 0.0f);

	// A vortex: at +x of the axis it pushes +y, anticlockwise looking down from +z
	f.radius = 2.0f;
	f.strength = 0;
	f.swirl = 2.0f;
	a = GetForceFieldAcceleration(f, Vec3{ 2, 1, 1 });
	VALIDATE(Approx(a.x, 0.0f) && Approx(a.y, 2.0f * 0.25f) && Approx(a.z, 0.0f));

	// Axial pull lifts
	f.swirl = 0;
	f.axialPull = 1.0f;
	a = GetForceFieldAcceleration(f, Vec3{ 2, 1, 1 });
	VALIDATE(Approx(a.z, 0.25f));

	// The mask: field 0 acts only if bit 0 is set
	auto physics = NoPhysics();
	auto p = ParticleAt({ 2, 1, 1 }, { 0,0,0 });
	physics.fieldMask = 0;
	VALIDATE(LengthSq(GetParticleAcceleration(p, physics, &f, 1, 0.0f)) == 0.0f);
	physics.fieldMask = 1;
	VALIDATE(Approx(GetParticleAcceleration(p, physics, &f, 1, 0.0f).z, 0.25f));

	// The horizontal attractor of a candle flame pulls in x and y only, with the full force at any range
	physics.fieldMask = 0;
	physics.attractor = { 0, 0, 10 };
	physics.attractorForce = 30.0f;
	physics.flags = PARTICLE_HORIZONTAL_ATTRACTOR;
	p.position = { 1, 0, 0 };
	a = GetParticleAcceleration(p, physics, nullptr, 0, 0.0f);
	VALIDATE(a.z == 0.0f && a.x < 0 && Approx(a.y, 0.0f));
	VALIDATE(Approx(a.x, -30.0f * 1.0f / sqrtf(101.0f)));
}

// The curves over life lerp between keys and hold at the ends, as the CPU candle flame did
void ValidateParticleSpectrum()
{
	using namespace Maths::Particles;

	auto s0 = EvaluateSpectrum(nullptr, 0, 0.5f);
	VALIDATE(s0.colour.red == 1.0f && s0.colour.alpha == 1.0f && s0.sizeScale == 1.0f && s0.emissive == 1.0f);

	SpectrumKey keys[3];
	keys[0] = { RGBA(1, 0, 0, 0), 0.0f, 2.0f, 4.0f, 0 };
	keys[1] = { RGBA(0.85f, 0.85f, 0, 0.5f), 0.25f, 1.0f, 2.0f, 0 };
	keys[2] = { RGBA(0.1f, 0.25f, 0.5f, 0.5f), 1.0f, 0.5f, 1.0f, 0 };

	auto sample = EvaluateSpectrum(keys, 3, 0.125f);
	VALIDATE(Approx(sample.colour.red, 0.925f) && Approx(sample.colour.green, 0.425f) && Approx(sample.colour.alpha, 0.25f));
	VALIDATE(Approx(sample.sizeScale, 1.5f) && Approx(sample.emissive, 3.0f));

	sample = EvaluateSpectrum(keys, 3, 1.0f);
	VALIDATE(Approx(sample.colour.blue, 0.5f) && Approx(sample.sizeScale, 0.5f));

	sample = EvaluateSpectrum(keys + 1, 2, 0.1f); // Before the first key: the first key holds
	VALIDATE(Approx(sample.colour.red, 0.85f));

	VALIDATE(Approx(GetRelativeLifeLeft(0.0f, 2.0f), 1.0f));
	VALIDATE(Approx(GetRelativeLifeLeft(1.5f, 2.0f), 0.25f));
	VALIDATE(GetRelativeLifeLeft(3.0f, 2.0f) == 0.0f);
	VALIDATE(GetRelativeLifeLeft(1.0f, 0.0f) == 0.0f);

	// Soft particles
	VALIDATE(GetSoftParticleFade(10.0f, 9.0f, 0.5f) == 1.0f);
	VALIDATE(Approx(GetSoftParticleFade(10.0f, 9.75f, 0.5f), 0.5f));
	VALIDATE(GetSoftParticleFade(10.0f, 10.5f, 0.5f) == 0.0f);
	VALIDATE(GetSoftParticleFade(10.0f, 9.99f, 0.0f) == 1.0f);
	VALIDATE(GetSoftParticleFade(10.0f, 10.01f, 0.0f) == 0.0f);
}

// Emission accumulates fractions, the dead list bounds emission, and a model of the dead and alive lists of the GPU keeps every particle in exactly one list
void ValidateParticlePool()
{
	using namespace Maths::Particles;

	float accumulator = 0;
	uint32 total = 0;
	for (int32 i = 0; i < 1000; i++)
	{
		total += TakeEmissionCount(accumulator, 37.0f, 1.0f / 60.0f);
		VALIDATE(accumulator >= 0.0f && accumulator < 1.0f);
	}

	VALIDATE(abs((int32)total - 617) <= 1); // 37 * 1000 / 60
	VALIDATE(TakeEmissionCount(accumulator, 0.0f, 1.0f) == 0);
	VALIDATE(TakeEmissionCount(accumulator, -5.0f, 1.0f) == 0);

	VALIDATE(GetEmitBudget(100, 30) == 30);
	VALIDATE(GetEmitBudget(10, 30) == 10);
	VALIDATE(GetThreadGroupCount(0, 256) == 0);
	VALIDATE(GetThreadGroupCount(1, 256) == 1);
	VALIDATE(GetThreadGroupCount(256, 256) == 1);
	VALIDATE(GetThreadGroupCount(257, 256) == 2);

	VALIDATE(GetParticleCapacity(0) == MIN_PARTICLE_CAPACITY);
	VALIDATE(GetParticleCapacity(5000) == 5120);
	VALIDATE(GetParticleCapacity(1 << 30) == MAX_PARTICLE_CAPACITY);
	VALIDATE(GetParticleCapacity(DEFAULT_PARTICLE_CAPACITY) == DEFAULT_PARTICLE_CAPACITY);
	VALIDATE(EstimateParticleMemory(131072) == 131072 * 140); // 17.5 MiB, see the cost estimates in particles.api.hlsl

	// A model of the frame of the GPU: emit pops the dead list onto the current alive list, simulate moves survivors to the next alive list and the dead to the dead list, then the lists swap
	enum { CAPACITY = 1024 };
	std::vector<uint32> dead, alive, next;
	std::vector<float> lifeLeft(CAPACITY, 0.0f);
	for (uint32 i = 0; i < CAPACITY; i++) dead.push_back(CAPACITY - 1 - i);

	for (uint32 frame = 0; frame < 500; frame++)
	{
		uint32 requested = (frame % 50 == 0) ? 700 : 13; // Bursts beyond the free particles
		uint32 budget = GetEmitBudget(requested, (uint32)dead.size());
		for (uint32 j = 0; j < budget; j++)
		{
			uint32 index = dead.back();
			dead.pop_back();
			lifeLeft[index] = 0.05f + ToUnitFloat(ParticleHash(frame * 4096 + j));
			alive.push_back(index);
		}

		next.clear();
		for (uint32 index : alive)
		{
			lifeLeft[index] -= 1.0f / 60.0f;
			if (lifeLeft[index] > 0) next.push_back(index); else dead.push_back(index);
		}

		std::swap(alive, next);

		VALIDATE(alive.size() + dead.size() == CAPACITY);
	}

	std::vector<int32> seen(CAPACITY, 0);
	for (uint32 index : alive) seen[index]++;
	for (uint32 index : dead) seen[index]++;
	for (int32 n : seen) VALIDATE(n == 1);
}

void ValidateParticleLib()
{
	ValidateParticleRandom();
	ValidateParticleIntegration();
	ValidateParticleBuoyancy();
	ValidateParticleCurlNoise();
	ValidateParticleCollision();
	ValidateParticleBursts();
	ValidateParticleForceFields();
	ValidateParticleSpectrum();
	ValidateParticlePool();
}

// The forward pass of fluid surfaces, the CPU twins of gbuffer/g.fluid.forward.ps.hlsl and its settings
void ValidateFluidForwardPass()
{
	using namespace Rococo::Maths::Fluid;

	// The defaults survive the clamp, and the forward pass is on by default
	Graphics::FluidSettings defaultSettings;
	Graphics::FluidSettings settings = defaultSettings;
	ClampSettings(settings);
	VALIDATE(settings.isForwardPassEnabled && settings.reflectionRoughness == defaultSettings.reflectionRoughness && settings.refractionOffset == defaultSettings.refractionOffset);
	VALIDATE(settings.maxRefractionOffset == defaultSettings.maxRefractionOffset && settings.specularPower == defaultSettings.specularPower && settings.specularStrength == defaultSettings.specularStrength);

	// Out of range values are clamped, values that are not finite take their defaults, and the switch is left alone
	settings.isForwardPassEnabled = false;
	settings.reflectionRoughness = 3.0f;
	settings.refractionOffset = -1.0f;
	settings.maxRefractionOffset = 1.0f;
	settings.specularPower = 1.0f;
	settings.specularStrength = std::numeric_limits<float>::quiet_NaN();
	ClampSettings(settings);
	VALIDATE(!settings.isForwardPassEnabled && settings.reflectionRoughness == 1.0f && settings.refractionOffset == 0.0f && settings.maxRefractionOffset == 0.25f);
	VALIDATE(settings.specularPower == 16.0f && settings.specularStrength == defaultSettings.specularStrength);

	settings.specularPower = 1.0e9f;
	settings.reflectionRoughness = -std::numeric_limits<float>::infinity();
	ClampSettings(settings);
	VALIDATE(settings.specularPower == 4096.0f && settings.reflectionRoughness == defaultSettings.reflectionRoughness);

	// The constants of the forward pass
	Graphics::FluidSettings forward;
	forward.reflectionRoughness = 0.5f;
	forward.refractionOffset = 0.1f;
	forward.maxRefractionOffset = 0.02f;
	forward.specularPower = 300.0f;
	forward.specularStrength = 2.0f;
	Graphics::FluidConstants c;
	GetConstants(forward, c);
	VALIDATE(c.forward.x == 0.5f && c.forward.y == 0.1f && c.forward.z == 0.02f && c.forward.w == 300.0f && c.highlights.x == 2.0f);

	forward.specularPower = 0.0f;
	GetConstants(forward, c);
	VALIDATE(c.forward.w == 16.0f);

	// The sky, depth exactly 1, and depths that are not positive or not finite are infinitely far behind the fluid
	VALIDATE(GetDepthBehindFluid(1.0f) == SKY_DEPTH);
	VALIDATE(GetDepthBehindFluid(0.0f) == SKY_DEPTH && GetDepthBehindFluid(-2.0f) == SKY_DEPTH);
	VALIDATE(GetDepthBehindFluid(std::numeric_limits<float>::quiet_NaN()) == SKY_DEPTH && GetDepthBehindFluid(std::numeric_limits<float>::infinity()) == SKY_DEPTH);
	VALIDATE(GetDepthBehindFluid(3.5f) == 3.5f && GetDepthBehindFluid(0.25f) == 0.25f);
	VALIDATE(GetDepthBehindFluid(1.0e9f) == SKY_DEPTH);

	// The refraction offset: the tilt times the scale at a metre or more of fluid, v against the camera's y, scaled down in the shallows, clamped on each axis
	Vec2 o = GetRefractionOffset(Vec2{ 0.1f, 0.2f }, 0.1f, 0.05f, 2.0f);
	VALIDATE(Approx(o.x, 0.01f) && Approx(o.y, -0.02f));
	o = GetRefractionOffset(Vec2{ 0.1f, 0.2f }, 0.1f, 0.05f, 0.5f);
	VALIDATE(Approx(o.x, 0.005f) && Approx(o.y, -0.01f));
	o = GetRefractionOffset(Vec2{ 0.1f, 0.2f }, 0.1f, 0.05f, 0.0f);
	VALIDATE(o.x == 0.0f && o.y == 0.0f);
	o = GetRefractionOffset(Vec2{ 0.1f, 0.2f }, 0.1f, 0.05f, -1.0f);
	VALIDATE(o.x == 0.0f && o.y == 0.0f);
	o = GetRefractionOffset(Vec2{ 3.0f, -4.0f }, 0.1f, 0.05f, 1.0f);
	VALIDATE(o.x == 0.05f && o.y == 0.05f);
	o = GetRefractionOffset(Vec2{ -3.0f, 4.0f }, 0.1f, 0.05f, 1.0f);
	VALIDATE(o.x == -0.05f && o.y == -0.05f);
	o = GetRefractionOffset(Vec2{ 3.0f, 4.0f }, 0.1f, -1.0f, 1.0f);
	VALIDATE(o.x == 0.0f && o.y == 0.0f);

	// A shifted sample in front of the surface is not shown through it. The same depth is behind
	VALIDATE(IsRefractionSampleBehind(2.0f, 2.5f) && IsRefractionSampleBehind(2.0f, 2.0f) && !IsRefractionSampleBehind(2.0f, 1.5f));
	VALIDATE(IsRefractionSampleBehind(2.0f, GetDepthBehindFluid(1.0f)));

	// The path: the depth difference stretched along the ray. Head on, the eye distance equals the depth, so the path is the thickness
	VALIDATE(Approx(GetViewPathLength(2.0f, 2.6f, 2.0f), 0.6f));
	VALIDATE(Approx(GetViewPathLength(2.0f, 2.6f, 4.0f), 1.2f));
	VALIDATE(GetViewPathLength(2.0f, 1.5f, 2.0f) == 0.0f && GetViewPathLength(2.0f, 2.0f, 2.0f) == 0.0f);
	VALIDATE(Approx(GetViewPathLength(2.0f, 2.6f, 1.0f), 0.6f));
	VALIDATE(GetViewPathLength(0.0f, 1.0f, 1.0f) > 0.0f);

	// Beer-Lambert
	VALIDATE(Approx(GetAbsorption(1.0f, 2.0f, 0.5f), expf(-1.0f)));
	VALIDATE(Approx(GetAbsorption(0.5f, 2.0f, 1.0f) * GetAbsorption(0.5f, 2.0f, 1.0f), GetAbsorption(1.0f, 2.0f, 1.0f)));
	VALIDATE(GetAbsorption(0.0f, 8.0f, 1.0f) == 1.0f && GetAbsorption(-3.0f, 8.0f, 1.0f) == 1.0f);
	VALIDATE(GetAbsorption(3.0f, 0.0f, 1.0f) == 1.0f && GetAbsorption(3.0f, 8.0f, 0.0f) == 1.0f && GetAbsorption(3.0f, 8.0f, -1.0f) == 1.0f);
	VALIDATE(Approx(GetAbsorption(1.0f, 2.0f, 5.0f), expf(-2.0f)));
	VALIDATE(GetAbsorption(SKY_DEPTH, 1.0f, 1.0f) == 0.0f);

	// A pool of the defaults: a metre of the pool.sxy water, turbidity 0x90 / 255, seen head on, lets through some but not all of the bed
	float poolTransmittance = GetAbsorption(GetViewPathLength(3.0f, 3.6f, 3.0f), 1.5f, 144.0f / 255.0f);
	VALIDATE(poolTransmittance > 0.4f && poolTransmittance < 0.8f);
}

// The fluid surfaces of Maths::Fluid. See FluidSettings in rococo.renderer.types.h
void ValidateFluidLib()
{
	using namespace Rococo::Maths::Fluid;

	Graphics::FluidSettings defaultSettings;
	Graphics::FluidSettings settings = defaultSettings;
	ClampSettings(settings);
	VALIDATE(settings.rippleScale == defaultSettings.rippleScale && settings.rippleDetail == defaultSettings.rippleDetail && settings.rippleSpeed == defaultSettings.rippleSpeed);
	VALIDATE(settings.rippleDirectionDegrees == defaultSettings.rippleDirectionDegrees && settings.rippleStrength == defaultSettings.rippleStrength);
	VALIDATE(settings.fresnelPower == defaultSettings.fresnelPower && settings.fresnelF0 == defaultSettings.fresnelF0 && settings.absorption == defaultSettings.absorption);
	VALIDATE(settings.refraction == defaultSettings.refraction && settings.gloss == defaultSettings.gloss);

	settings.rippleScale = 0.0f;
	settings.rippleDetail = 100.0f;
	settings.rippleSpeed = -1.0f;
	settings.rippleDirectionDegrees = 390.0f;
	settings.rippleStrength = 9.0f;
	settings.fresnelPower = 0.0f;
	settings.fresnelF0 = 2.0f;
	settings.absorption = -3.0f;
	settings.refraction = 5.0f;
	settings.gloss = std::numeric_limits<float>::quiet_NaN();
	ClampSettings(settings);
	VALIDATE(settings.rippleScale == 0.05f && settings.rippleDetail == 16.0f && settings.rippleSpeed == 0.0f);
	VALIDATE(Approx(settings.rippleDirectionDegrees, 30.0f) && settings.rippleStrength == 4.0f);
	VALIDATE(settings.fresnelPower == 1.0f && settings.fresnelF0 == 1.0f && settings.absorption == 0.0f && settings.refraction == 1.0f);
	VALIDATE(settings.gloss == defaultSettings.gloss);

	settings = defaultSettings;
	settings.rippleSpeed = std::numeric_limits<float>::infinity();
	settings.rippleDirectionDegrees = std::numeric_limits<float>::infinity();
	ClampSettings(settings);
	VALIDATE(settings.rippleSpeed == defaultSettings.rippleSpeed && settings.rippleDirectionDegrees == defaultSettings.rippleDirectionDegrees);

	// The coarse layer scrolls along its direction at rippleSpeed metres per second, rippleScale noise cells per metre. The fine layer is rippleDetail finer, at 0.7 of the speed, 100 degrees round, half the slope
	Graphics::FluidSettings layers;
	layers.rippleScale = 2.0f;
	layers.rippleDetail = 3.0f;
	layers.rippleSpeed = 0.5f;
	layers.rippleDirectionDegrees = 0.0f;
	layers.rippleStrength = 0.4f;
	Graphics::FluidConstants c;
	GetConstants(layers, c);
	VALIDATE(Approx(c.coarseRipples.x, 1.0f) && Approx(c.coarseRipples.y, 0.0f) && Approx(c.coarseRipples.z, 2.0f) && Approx(c.coarseRipples.w, 0.4f));
	VALIDATE(Approx(c.fineRipples.z, 6.0f) && Approx(c.fineRipples.w, 0.2f));
	float fineCellsPerSecond = 6.0f * 0.35f;
	VALIDATE(Approx(c.fineRipples.x, fineCellsPerSecond * cosf(100.0f * 3.14159265f / 180.0f)));
	VALIDATE(Approx(c.fineRipples.y, fineCellsPerSecond * sinf(100.0f * 3.14159265f / 180.0f)));
	VALIDATE(Approx(c.surface.x, layers.fresnelPower) && Approx(c.surface.y, layers.fresnelF0) && Approx(c.surface.z, layers.gloss) && Approx(c.surface.w, layers.absorption));
	VALIDATE(Approx(c.path.x, layers.refraction) && Approx(c.path.y, 1.0f / REFRACTIVE_INDEX) && Approx(c.path.z, MIN_PATH_COSINE));

	// The constants come from clamped settings
	layers.rippleScale = 1000.0f;
	GetConstants(layers, c);
	VALIDATE(c.coarseRipples.z == 50.0f);

	VALIDATE(WrapShaderTime(0.0) == 0.0f);
	VALIDATE(WrapShaderTime(-5.0) == 0.0f);
	VALIDATE(WrapShaderTime(std::numeric_limits<double>::quiet_NaN()) == 0.0f);
	VALIDATE(Approx(WrapShaderTime(12.5), 12.5f));
	VALIDATE(Approx(WrapShaderTime(3600.0 * 1000.0 + 7.25), 7.25f));
	VALIDATE(WrapShaderTime(3600.0) == 0.0f);
	VALIDATE(WrapShaderTime(3599.99999999) < (float)SHADER_TIME_PERIOD);

	// Fresnel: F0 head on, 1 at grazing, rising in between
	VALIDATE(Approx(GetFresnel(1.0f, 0.02f, 5.0f), 0.02f));
	VALIDATE(Approx(GetFresnel(0.0f, 0.02f, 5.0f), 1.0f));
	VALIDATE(Approx(GetFresnel(-1.0f, 0.02f, 5.0f), 1.0f));
	VALIDATE(Approx(GetFresnel(2.0f, 0.02f, 5.0f), 0.02f));
	VALIDATE(Approx(GetFresnel(0.5f, 0.02f, 5.0f), 0.02f + 0.98f / 32.0f));
	VALIDATE(GetFresnel(0.3f, 0.02f, 5.0f) > GetFresnel(0.6f, 0.02f, 5.0f));

	// Transmittance: head on the path is the depth, so exp(-a t d)
	float eta = 1.0f / REFRACTIVE_INDEX;
	VALIDATE(Approx(GetTransmittance(1.0f, eta, 0.5f, 8.0f, 0.5f), expf(-2.0f)));
	VALIDATE(GetTransmittance(1.0f, eta, 0.0f, 8.0f, 1.0f) == 1.0f);
	VALIDATE(GetTransmittance(1.0f, eta, -1.0f, 8.0f, 1.0f) == 1.0f);
	VALIDATE(GetTransmittance(1.0f, eta, 3.0f, 0.0f, 1.0f) == 1.0f);
	VALIDATE(GetTransmittance(1.0f, eta, 3.0f, 8.0f, 0.0f) == 1.0f);

	// At grazing the refracted ray leaves at the critical angle, sin = 1 / 1.33, so the path is longer than the depth but bounded
	float cosCritical = sqrtf(1.0f - eta * eta);
	VALIDATE(Approx(GetTransmittance(0.0f, eta, 0.5f, 1.0f, 1.0f), expf(-0.5f / cosCritical)));
	VALIDATE(GetTransmittance(0.2f, eta, 0.5f, 8.0f, 1.0f) < GetTransmittance(0.9f, eta, 0.5f, 8.0f, 1.0f));

	// With no refraction a grazing ray'settings path is bounded by MIN_PATH_COSINE
	VALIDATE(Approx(GetTransmittance(0.0f, 1.0f, 0.1f, 1.0f, 1.0f), expf(-0.1f / MIN_PATH_COSINE)));

	// The G-buffer normal w: metalness 0 to 1 is not fluid, a fluid'settings F round trips
	VALIDATE(!IsFluid(0.0f) && !IsFluid(1.0f) && !IsFluid(-0.2f));
	VALIDATE(IsFluid(EncodeFresnel(0.0f)) && IsFluid(EncodeFresnel(1.0f)) && IsFluid(EncodeFresnel(-5.0f)));
	VALIDATE(EncodeFresnel(0.0f) == -0.5f && EncodeFresnel(1.0f) == -1.0f && EncodeFresnel(7.0f) == -1.0f);
	for (float F = 0.0f; F <= 1.0f; F += 0.125f)
	{
		VALIDATE(Approx(DecodeFresnel(EncodeFresnel(F)), F));
	}

	ValidateFluidForwardPass();

	// The 16 bit SNORM normal target holds w to 1/32767, so F survives to within 1/16000
	float w = EncodeFresnel(0.37f);
	float stored = roundf(w * 32767.0f) / 32767.0f;
	VALIDATE(fabsf(DecodeFresnel(stored) - 0.37f) < 1.0f / 16000.0f);
}

// The 3D render scale of the G-buffer renderer, Maths::RenderScale. See ERenderScale in rococo.renderer.types.h
void ValidateRenderScaleLib()
{
	using namespace Rococo::Maths::RenderScale;
	using Rococo::Graphics::ERenderScale;

	VALIDATE(GetDivisor(ERenderScale::Full) == 1);
	VALIDATE(GetDivisor(ERenderScale::Half) == 2);

	// A scale that a script forged from an integer is Full
	ERenderScale forged = (ERenderScale)77;
	VALIDATE(GetDivisor(forged) == 1);
	VALIDATE(GetValidScale(forged) == ERenderScale::Full);
	VALIDATE(GetValidScale((ERenderScale)-1) == ERenderScale::Full);
	VALIDATE(GetValidScale(ERenderScale::Half) == ERenderScale::Half);
	VALIDATE(GetValidScale(ERenderScale::Full) == ERenderScale::Full);

	// The default of the settings is Full, so a renderer nobody configures renders as it always did
	Rococo::Graphics::RenderScaleSettings defaults;
	VALIDATE(defaults.scale == ERenderScale::Full);

	// Full is the output span, Half rounds up so that every output pixel is covered
	VALIDATE((GetSceneSpan(Vec2i{ 1920, 1080 }, ERenderScale::Full) == Vec2i{ 1920, 1080 }));
	VALIDATE((GetSceneSpan(Vec2i{ 1920, 1080 }, ERenderScale::Half) == Vec2i{ 960, 540 }));
	VALIDATE((GetSceneSpan(Vec2i{ 1921, 1081 }, ERenderScale::Half) == Vec2i{ 961, 541 }));
	VALIDATE((GetSceneSpan(Vec2i{ 3840, 2160 }, ERenderScale::Half) == Vec2i{ 1920, 1080 }));
	VALIDATE((GetSceneSpan(Vec2i{ 1, 1 }, ERenderScale::Half) == Vec2i{ 1, 1 }));
	VALIDATE((GetSceneSpan(Vec2i{ 2, 1 }, ERenderScale::Half) == Vec2i{ 1, 1 }));
	VALIDATE((GetSceneSpan(Vec2i{ 1920, 1080 }, forged) == Vec2i{ 1920, 1080 }));
	VALIDATE((GetSceneSpan(Vec2i{ 0, 0 }, ERenderScale::Half) == Vec2i{ 0, 0 }));

	// For every output span the scene covers the output: twice the scene is at least the output, and less than the output plus 2
	for (int32 w = 1; w <= 70; w++)
	{
		for (int32 h = 1; h <= 70; h += 3)
		{
			Vec2i halfSpan = GetSceneSpan(Vec2i{ w, h }, ERenderScale::Half);
			VALIDATE(halfSpan.x * 2 >= w && halfSpan.x * 2 < w + 2);
			VALIDATE(halfSpan.y * 2 >= h && halfSpan.y * 2 < h + 2);
		}
	}

	// Output pixels 2n and 2n+1 share the 3D pixel n of an even span
	Vec2i outSpan{ 1920, 1080 };
	Vec2i sceneSpan = GetSceneSpan(outSpan, ERenderScale::Half);
	VALIDATE((GetScenePixel(Vec2i{ 0, 0 }, outSpan, sceneSpan) == Vec2i{ 0, 0 }));
	VALIDATE((GetScenePixel(Vec2i{ 1, 1 }, outSpan, sceneSpan) == Vec2i{ 0, 0 }));
	VALIDATE((GetScenePixel(Vec2i{ 2, 3 }, outSpan, sceneSpan) == Vec2i{ 1, 1 }));
	VALIDATE((GetScenePixel(Vec2i{ 1919, 1079 }, outSpan, sceneSpan) == Vec2i{ 959, 539 }));
	VALIDATE((GetScenePixel(Vec2i{ 960, 540 }, outSpan, sceneSpan) == Vec2i{ 480, 270 }));

	// Off the screen clamps to the nearest 3D pixel
	VALIDATE((GetScenePixel(Vec2i{ -5, -1 }, outSpan, sceneSpan) == Vec2i{ 0, 0 }));
	VALIDATE((GetScenePixel(Vec2i{ 5000, 4000 }, outSpan, sceneSpan) == Vec2i{ 959, 539 }));

	// Full scale is the identity
	VALIDATE((GetScenePixel(Vec2i{ 123, 456 }, outSpan, outSpan) == Vec2i{ 123, 456 }));

	// An odd output span: the last output pixel, which only half covers the last 3D pixel, maps to it
	Vec2i oddOut{ 7, 5 };
	Vec2i oddScene = GetSceneSpan(oddOut, ERenderScale::Half);
	VALIDATE((oddScene == Vec2i{ 4, 3 }));
	for (int32 x = 0; x < oddOut.x; x++)
	{
		Vec2i p = GetScenePixel(Vec2i{ x, 0 }, oddOut, oddScene);
		VALIDATE(p.x >= 0 && p.x < oddScene.x);
	}
	VALIDATE((GetScenePixel(Vec2i{ 6, 4 }, oddOut, oddScene) == Vec2i{ 3, 2 }));

	// The 3D pixel that covers an output pixel contains the output pixel centre: GetOutputPosition is its centre, within half a 3D pixel of the output centre
	for (int32 x = 0; x < outSpan.x; x += 7)
	{
		for (int32 y = 0; y < outSpan.y; y += 5)
		{
			Vec2i p = GetScenePixel(Vec2i{ x, y }, outSpan, sceneSpan);
			Vec2 c = GetOutputPosition(p, outSpan, sceneSpan);
			VALIDATE(fabsf(c.x - (x + 0.5f)) <= 1.0f + 0.0001f);
			VALIDATE(fabsf(c.y - (y + 0.5f)) <= 1.0f + 0.0001f);
		}
	}

	Vec2 corner = GetOutputPosition(Vec2i{ 0, 0 }, outSpan, sceneSpan);
	VALIDATE(Approx(corner.x, 1.0f) && Approx(corner.y, 1.0f));
	Vec2 identity = GetOutputPosition(Vec2i{ 3, 4 }, outSpan, outSpan);
	VALIDATE(Approx(identity.x, 3.5f) && Approx(identity.y, 4.5f));

	// A span that is not positive throws, rather than dividing by zero
	bool threw = false;
	try
	{
		(void) GetScenePixel(Vec2i{ 0, 0 }, Vec2i{ 0, 10 }, Vec2i{ 5, 5 });
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);

	threw = false;
	try
	{
		(void) GetOutputPosition(Vec2i{ 0, 0 }, Vec2i{ 10, 10 }, Vec2i{ 5, 0 });
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
}

// The fundamentals of the cloth library: the counts of the grid's links and triangles, a capsule keeps a particle out, the wind pushes a sheet face on to it downwind and does not lift one edge on
void ValidateParticleVelocitySolve()
{
	using namespace Maths::Physics;
	const float dt = 0.01f;

	auto kinetic = [dt](const PhysicsParticle* ps, int32 n)
		{
			float e = 0;
			for (int32 i = 0; i < n; i++) e += 0.5f * LengthSq(GetParticleVelocity(ps[i], dt)) / ps[i].inverseMass;
			return e;
		};

	// A position correction carried into previous gives no velocity
	PhysicsParticle pair[2];
	pair[0].position = pair[0].previous = Vec3{ 0, 0, 1 };
	pair[1].position = Vec3{ 1, 0, 1 };
	pair[1].previous = Vec3{ 1.0f, -0.01f, 1.0f }; // Moving +y at 1 m/s
	Vec3 before[2] = { pair[0].position, pair[1].position };
	pair[1].position = pair[1].position + Vec3{ 0.2f, 0, 0 };
	CarryParticleCorrections(pair, 2, before);
	VALIDATE(LengthSq(GetParticleVelocity(pair[1], dt) - Vec3{ 0, 1, 0 }) < 1.0e-6f);

	// A link loses its stretching speed but keeps its turning, and gains no energy
	SetParticleVelocity(pair[1], Vec3{ 3, 1, 0 }, dt);
	ParticleLink link;
	link.a = 0;
	link.b = 1;
	link.length = 1.2f;
	float e0 = kinetic(pair, 2);
	SolveParticleLinkVelocities(pair, 2, &link, 1, dt);
	Vec3 rel = GetParticleVelocity(pair[1], dt) - GetParticleVelocity(pair[0], dt);
	VALIDATE(fabsf(rel.x) < 1.0e-3f);
	VALIDATE(fabsf(rel.y - 1.0f) < 1.0e-3f);
	VALIDATE(kinetic(pair, 2) <= e0 + 1.0e-4f);

	// A rigid group keeps its momentum and gains no energy
	PhysicsParticle body[3];
	body[0].position = Vec3{ 0, 0, 0 };
	body[1].position = Vec3{ 1, 0, 0 };
	body[2].position = Vec3{ 0, 1, 0 };
	Vec3 velocities[3] = { Vec3{ 1, 0, 0 }, Vec3{ 0, 2, 0 }, Vec3{ 0, 0, -1 } };
	for (int32 i = 0; i < 3; i++) SetParticleVelocity(body[i], velocities[i], dt);
	int32 group[3] = { 0, 1, 2 };
	e0 = kinetic(body, 3);
	SolveParticleRigidVelocities(body, 3, group, 3, dt);
	Vec3 momentum{ 0, 0, 0 };
	for (int32 i = 0; i < 3; i++) momentum = momentum + GetParticleVelocity(body[i], dt);
	VALIDATE(LengthSq(momentum - Vec3{ 1, 2, -1 }) < 1.0e-4f);
	VALIDATE(kinetic(body, 3) <= e0 + 1.0e-4f);

	// A ball landing on the floor loses its fall and some of its slide, and a slow one rests
	PhysicsParticle ball;
	ball.radius = 0.1f;
	ball.position = Vec3{ 0, 0, 0.1f };
	SetParticleVelocity(ball, Vec3{ 2, 0, -1 }, dt);
	ParticleFloor floor;
	SolveParticleFloorVelocities(&ball, 1, floor, 0.001f, dt);
	Vec3 v = GetParticleVelocity(ball, dt);
	VALIDATE(fabsf(v.z) < 1.0e-4f && v.x > 0 && v.x < 2.0f);
	SetParticleVelocity(ball, Vec3{ 0.01f, 0, 0 }, dt);
	StopRestingParticles(&ball, 1, floor, 0.001f, dt);
	VALIDATE(LengthSq(GetParticleVelocity(ball, dt)) < 1.0e-8f);
}

void ValidateClothLib()
{
	using namespace Maths::Physics;

	VALIDATE(GetParticleGridLinkCount(3, 3, EParticleGridLinks::Structural) == 12);
	VALIDATE(GetParticleGridLinkCount(3, 3, EParticleGridLinks::Shear) == 8);
	VALIDATE(GetParticleGridLinkCount(3, 3, EParticleGridLinks::Bend) == 6);
	VALIDATE(GetParticleGridLinkCount(1, 3, EParticleGridLinks::Structural) == 0);

	// A 3 x 3 sheet in the plane x = 0, rows going down
	PhysicsParticle sheet[9];
	for (int32 r = 0; r < 3; r++)
	{
		for (int32 c = 0; c < 3; c++)
		{
			auto& p = sheet[r * 3 + c];
			p.position = p.previous = Vec3{ 0, 0.5f * c, -0.5f * r };
			p.inverseMass = 10.0f;
		}
	}

	ParticleLink links[16];
	VALIDATE(MakeParticleGridLinks(sheet, 3, 3, EParticleGridLinks::Structural, links, 16) == 12);
	VALIDATE(fabsf(links[0].length - 0.5f) < 1.0e-6f);

	ParticleTriangle triangles[8];
	VALIDATE(MakeParticleGridTriangles(3, 3, triangles, 8) == 8);

	Vec3 normals[9];
	GetParticleTriangleNormals(sheet, 9, triangles, 8, normals, Vec3{ 0, 0, 1 });
	VALIDATE(fabsf(fabsf(normals[4].x) - 1.0f) < 1.0e-5f); // Across the sheet

	Vec3 winds[9];
	for (auto& w : winds) w = Vec3{ 5, 0, 0 };
	AerodynamicSettings air;
	ApplyParticleTriangleWind(sheet, 9, triangles, 8, winds, air, 0.01f);
	VALIDATE(sheet[4].position.x > 0); // Face on, downwind

	// Edge on, the wind along the sheet: no push across it
	for (auto& p : sheet) p.position = p.previous = Vec3{ 0, p.previous.y, p.previous.z };
	for (auto& w : winds) w = Vec3{ 0, 5, 0 };
	ApplyParticleTriangleWind(sheet, 9, triangles, 8, winds, air, 0.01f);
	VALIDATE(fabsf(sheet[4].position.x) < 1.0e-6f);

	// A soft link closes only its share of the gap
	PhysicsParticle pair[2];
	pair[0].position = pair[0].previous = Vec3{ 0, 0, 0 };
	pair[1].position = pair[1].previous = Vec3{ 2, 0, 0 };
	ParticleLink one{ 0, 1, 1.0f };
	SolveParticleLinksSoft(pair, 2, &one, 1, 0.5f);
	VALIDATE(fabsf(Length(pair[1].position - pair[0].position) - 1.5f) < 1.0e-5f);

	// A particle inside a beam is put on its surface, and keeps no speed into it
	PhysicsParticle ball;
	ball.radius = 0.01f;
	ball.previous = Vec3{ 0.5f, 0, 0.2f };
	ball.position = Vec3{ 0.5f, 0, 0.05f };
	ParticleCapsule beam{ Vec3{ 0, 0, 0 }, Vec3{ 1, 0, 0 }, 0.1f };
	SolveParticleCapsules(&ball, 1, &beam, 1, 0.5f);
	VALIDATE(fabsf(Length(ball.position - Vec3{ 0.5f, 0, 0 }) - 0.11f) < 1.0e-5f);
	VALIDATE(Dot(ball.position - ball.previous, Vec3{ 0, 0, 1 }) > -1.0e-6f);

	// The gusting wind blows the way it is set, and never backwards
	GustingWind wind;
	wind.speed = 4.0f;
	wind.yaw = (90_degrees).ToRadians();
	for (int32 i = 0; i < 3; i++)
	{
		Vec3 v = GetGustingWindVelocity(wind, Vec3{ 0.3f * i, 0, 1 }, 1.7f * i);
		VALIDATE(isfinite(v.y) && v.y > 0);
	}
}

void ValidateParticleMeshCollider()
{
	using namespace Maths::Physics;
	using Maths::Triangulation::IndexTriangle;

	// A unit cube about the origin, its triangles turned to face out, or all in, which the collider must not care about
	Vec3 corners[8];
	for (int32 i = 0; i < 8; i++) corners[i] = Vec3{ (i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f };
	const int32 quads[6][4] = { { 0, 2, 6, 4 }, { 1, 3, 7, 5 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 1, 3, 2 }, { 4, 5, 7, 6 } };

	for (int32 inward = 0; inward < 2; inward++)
	{
		IndexTriangle triangles[12];
		for (int32 q = 0; q < 6; q++)
		{
			for (int32 h = 0; h < 2; h++)
			{
				IndexTriangle t;
				t.a = quads[q][0];
				t.b = quads[q][1 + h];
				t.c = quads[q][2 + h];
				Vec3 centroid = (corners[t.a] + corners[t.b] + corners[t.c]) * (1.0f / 3.0f);
				bool facesOut = Dot(Cross(corners[t.b] - corners[t.a], corners[t.c] - corners[t.a]), centroid) > 0;
				if (facesOut == (inward == 1)) std::swap(t.b, t.c);
				triangles[2 * q + h] = t;
			}
		}

		AutoFree<IParticleMeshColliderSupervisor> mesh = CreateParticleMeshCollider();
		ParticleMeshSettings settings;
		mesh->SetMesh(corners, 8, triangles, 12, settings);
		VALIDATE(!mesh->IsEmpty());

		// A particle just under the +x face, moving in, is pushed out to its radius off it and keeps no speed into or out of it; one well outside is left alone
		PhysicsParticle p[2];
		p[0].position = Vec3{ 0.49f, 0.1f, 0 };
		p[0].previous = Vec3{ 0.48f, 0.1f, 0 };
		p[0].radius = 0.02f;
		p[1].position = p[1].previous = Vec3{ 0.7f, 0, 0 };
		p[1].radius = 0.02f;
		mesh->FindContacts(p, 2);
		mesh->Solve(p, 2, 0.5f);
		VALIDATE(fabsf(p[0].position.x - 0.52f) < 1.0e-4f);
		VALIDATE(fabsf(p[0].position.x - p[0].previous.x) < 1.0e-5f);
		VALIDATE(p[1].position.x == 0.7f);

		// Deep inside, beyond the inside depth of a substep, but found by the one shot projection, which leaves it outside at rest
		PhysicsParticle deep;
		deep.position = deep.previous = Vec3{ 0.4f, 0, 0.1f };
		deep.radius = 0.02f;
		mesh->FindContacts(&deep, 1);
		mesh->Solve(&deep, 1, 0.5f);
		VALIDATE(deep.position.x == 0.4f);
		VALIDATE(mesh->ProjectOut(&deep, 1, 0.2f) == 1);
		VALIDATE(fabsf(deep.position.x - 0.52f) < 1.0e-4f);
		VALIDATE(deep.position.x == deep.previous.x);
	}

	// The chords of a cloth: a coarse triangle whose corners are all outside the cube, but whose edges and inside cut into it
	{
		IndexTriangle triangles[12];
		for (int32 q = 0; q < 6; q++)
		{
			for (int32 h = 0; h < 2; h++)
			{
				IndexTriangle t;
				t.a = quads[q][0];
				t.b = quads[q][1 + h];
				t.c = quads[q][2 + h];
				Vec3 centroid = (corners[t.a] + corners[t.b] + corners[t.c]) * (1.0f / 3.0f);
				if (Dot(Cross(corners[t.b] - corners[t.a], corners[t.c] - corners[t.a]), centroid) < 0) std::swap(t.b, t.c);
				triangles[2 * q + h] = t;
			}
		}
		AutoFree<IParticleMeshColliderSupervisor> mesh = CreateParticleMeshCollider();
		ParticleMeshSettings settings;
		settings.clearance = 0.01f;
		mesh->SetMesh(corners, 8, triangles, 12, settings);

		// How far outside the cube a point is, negative inside
		auto outside = [](cr_vec3 p) -> float
		{
			Vec3 d{ fabsf(p.x) - 0.5f, fabsf(p.y) - 0.5f, fabsf(p.z) - 0.5f };
			if (d.x <= 0 && d.y <= 0 && d.z <= 0) return max(d.x, max(d.y, d.z));
			return Length(Vec3{ max(d.x, 0.0f), max(d.y, 0.0f), max(d.z, 0.0f) });
		};

		// Two corners over the +z face and one past the +x face, so the triangle lies across the top edge of the cube between them
		auto make = [](PhysicsParticle* cloth)
		{
			cloth[0].position = cloth[0].previous = Vec3{ 0.30f, -0.15f, 0.53f };
			cloth[1].position = cloth[1].previous = Vec3{ 0.30f, 0.15f, 0.53f };
			cloth[2].position = cloth[2].previous = Vec3{ 0.62f, 0, 0.30f };
		};
		const int32 clothEdges[6] = { 0, 1, 1, 2, 2, 0 };
		ParticleTriangle clothTriangle;
		clothTriangle.a = 0;
		clothTriangle.b = 1;
		clothTriangle.c = 2;

		PhysicsParticle cloth[3];
		make(cloth);
		for (int32 i = 0; i < 3; i++) VALIDATE(outside(cloth[i].position) > settings.clearance);
		Vec3 centre = (cloth[0].position + cloth[1].position + cloth[2].position) * (1.0f / 3.0f);
		VALIDATE(outside(centre) < 0); // The centroid is inside the cube
		Vec3 sideMiddle = (cloth[1].position + cloth[2].position) * 0.5f;
		VALIDATE(outside(sideMiddle) < 0); // And so are the middles of two edges

		// The particles alone leave it cutting in
		mesh->ProjectOut(cloth, 3, 0.2f);
		centre = (cloth[0].position + cloth[1].position + cloth[2].position) * (1.0f / 3.0f);
		VALIDATE(outside(centre) < 0);

		// The chords move it out, at rest, and leave every corner outside
		VALIDATE(mesh->ProjectOutChords(cloth, 3, clothEdges, 3, &clothTriangle, 1, 0.2f) > 0);
		for (int32 pass = 0; pass < 4; pass++) mesh->ProjectOutChords(cloth, 3, clothEdges, 3, &clothTriangle, 1, 0.2f);
		mesh->ProjectOut(cloth, 3, 0.2f);
		centre = (cloth[0].position + cloth[1].position + cloth[2].position) * (1.0f / 3.0f);
		VALIDATE(outside(centre) >= settings.clearance - 1.0e-4f);
		for (int32 e = 0; e < 3; e++)
		{
			Vec3 m = (cloth[clothEdges[2 * e]].position + cloth[clothEdges[2 * e + 1]].position) * 0.5f;
			VALIDATE(outside(m) >= settings.clearance - 1.0e-4f);
		}
		for (int32 i = 0; i < 3; i++)
		{
			VALIDATE(outside(cloth[i].position) >= settings.clearance - 1.0e-4f);
			VALIDATE(LengthSq(cloth[i].position - cloth[i].previous) < 1.0e-12f);
		}

		// The solve during a step does the same, and leaves the cloth no speed into the cube
		make(cloth);
		mesh->SolveChords(cloth, 3, clothEdges, 3, &clothTriangle, 1, 0.5f);
		for (int32 pass = 0; pass < 4; pass++) mesh->SolveChords(cloth, 3, clothEdges, 3, &clothTriangle, 1, 0.5f);
		centre = (cloth[0].position + cloth[1].position + cloth[2].position) * (1.0f / 3.0f);
		VALIDATE(outside(centre) >= settings.clearance - 1.0e-4f);

		// A pinned corner stays where it is
		make(cloth);
		cloth[2].inverseMass = 0;
		Vec3 pinned = cloth[2].position;
		mesh->ProjectOutChords(cloth, 3, clothEdges, 3, &clothTriangle, 1, 0.2f);
		VALIDATE(LengthSq(cloth[2].position - pinned) == 0);
	}
}

void test()
{
	ValidateClothLib();
	ValidateParticleVelocitySolve();
	ValidateParticleMeshCollider();
	ValidateRenderScaleLib();
	ValidateParticleLib();
	ValidateFluidLib();
	ValidateShadowLib();
	ValidateReflectionCubeLib();
	ValidateAntiAliasingLib();
	ValidateFogLib();
	ValidateLightingLib();
	ValidatePostProcessLib();

	ValidateAmbientOcclusionLib();

	ValidateRotationConventions();
	ValidateEulerAndQuatNormalization();

	TestRays();

	/*
	TestDelegates();

	TestCodeInference();
	TestCodeInferenceInterfaces();
	TestQuadtree();
	TestOctree();
	TimeSTDUNMAP();
	TimeStringMap();
	//ValidateDictionary();
	validateAABB();
	validateConeCode();
	validateTeselator();
	validatePenetration();
	ValidateVectorLib();
	ValidatePolynomialLib();
	ValidateMatrixLib();
	//	ValidateQuadTreeLib();
	ValidateCollisionLib();
	ValidateProjectionLib();

	*/

	printf("rococo.maths.test finished\n");
}

template<class ARGTYPE> struct IMyCallback
{
	virtual void Callback(ARGTYPE arg) = 0;
};

struct Enumerator
{
	void Enumerate(IMyCallback<int>& cb)
	{
		cb.Callback(1);
		cb.Callback(2);
		cb.Callback(3);
	}
};

int main(int argc, char* argv[])
{
	UNUSED(argc);
	UNUSED(argv);

	try
	{
		test();
	}
	catch (IException& ex)
	{
		int code = ex.ErrorCode();
		if (code != 0)
		{
			char msg[128];
			Rococo::OS::FormatErrorMessage(msg, 128, code);
			printf("Code: %d: %s\n", code, msg);
		}
		printf("%s\n", ex.Message());
	}
}

