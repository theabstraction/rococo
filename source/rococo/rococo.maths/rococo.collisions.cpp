#include <rococo.api.h>
#include <rococo.maths.h>

#include <algorithm>
#include <vector>
#include <unordered_map>
#include <utility>
#include <float.h>

namespace Rococo
{
	Collision NoCollision()
	{
		return
		{
			Vec3{ 0,0,0 },
			1.0e20f,
			ContactType_None,
			false
		};
	};

	Collision CollidePlaneAndSphere(const Plane& plane, const Sphere& sphere, cr_vec3 target)
	{
		float n2 = LengthSq(plane.normal);
		if (n2 < 0.996f || n2 > 1.004)
		{
			Throw(0, "Bad normals: Normalize plane normal vectors.");
		}

		// Algorithm:
		//    When a sphere touches a plane the distance from the sphere to the plane is the radius of sphere.
		//    So determine distance function of sphere along its trajectory from plane, parameterized as t. 
		// Solve to give t where distance = radius.

		// When the outer surface of a sphere touches a plane the vector from the centre of the sphere to the plane is a product of
		// a scalar and plane normal. If the plane normal has modulus 1, then the scalar is the length of the vector.

		// If P is a point in the plane, and N is the plane normal pointing from the plane to the sphere and C is the circle centre define
		// the nearest point on the plane to C is O. The distance to the plane is d and so O = C - dN and (O-P).(O-C) = 0

		// (C - dN - P).-dN = 0 => (C - dN - P).N = 0
		// (C - P).N - d = 0, thus
		// d = (C-P).N .........................................(1)

		// Sphere touches plane, and d = R, thus R = (C-P).N

		// Example: If point in plane is (0 0 0), and plane normal is (0 0 1) and C is (0 0 2), then d = 2, as expected

		// Parameterize the centre of the sphere along its line trajectory using parameter t:


		// C = A + (B - A).t.........................................(2)
		// Insert into equation (1) and replace d with radius R

		// (A + (B - A). t - P).N = R
		// R = (A - P).N + (B - A).Nt
		// ( R + (P - A).N ) / (B-A).N = t

		cr_vec3 N = plane.normal;
		cr_vec3 A = sphere.centre;
		cr_vec3 B = target;
		cr_vec3 P = plane.pointInPlane;
		float R = sphere.radius;

		float denominator = (B - A) * N;
		if (fabsf(denominator) < 0.0001f)
		{
			// Almost parallel movement to the plane, or body moving very slowly
			// check against case where sphere already intersects plane

			float distance = (P - A) * N;
			Vec3 touchPoint = A - distance * N;
			if (distance <= R)
			{
				return Collision{ touchPoint, 0.0f, ContactType_Penetration, true };
			}
			else
			{
				return  Collision{ touchPoint, 1.0e20f, ContactType_None, true };
			}
		}

		float numerator = R + (P - A) * N;

		float t = numerator / denominator;

		Vec3 centreAtCollision = A + (B - A) * t;
		Vec3 touchPoint = centreAtCollision - R * N;

		return Collision{ touchPoint, t, ContactType_Face, false };
	}

	bool IsPointOnFrontSide(cr_vec3 p, const Plane& plane)
	{
		return (p - (cr_vec3)plane.pointInPlane) * plane.normal > 0;
	}

	bool IsPointBetweenPlanes(cr_vec3 p, const ParallelPlanes& planes)
	{
		return !IsPointOnFrontSide(p, planes.P0) && !IsPointOnFrontSide(p, planes.P1);
	}

	Collision CollideOnFaces(const BoundingCube& cube, const Sphere& sphere, cr_vec3 target)
	{
		Collision collision = NoCollision();

		for (int i = 0; i < 3; i++)
		{
			auto& planes = cube.P.parallelPlanes[i];

			auto Col0 = CollidePlaneAndSphere(planes.P0, sphere, target);
			auto Col1 = CollidePlaneAndSphere(planes.P1, sphere, target);

			if (Col0.t < 0 && Col1.t < 0)
			{
				// Sphere is moving away from both planes, so it must be moving away from cube
				return NoCollision();
			}

			if (Col0.t > Col1.t)
			{
				std::swap(Col0, Col1);
			}

			if (Col0.t < 0)
			{
				continue; // Cannot hit parallel surface if moving away from another
			}

			if (Col0.isDegenerate) continue;

			int containmentCount = 0;

			for (int j = 0; j < 3; j++)
			{
				if (i != j)
				{
					if (IsPointBetweenPlanes(Col0.touchPoint, cube.P.parallelPlanes[j]))
					{
						containmentCount++;
					}
				}
			}

			if (containmentCount == 2)
			{
				if (Col0.t < collision.t)
				{
					collision.t = Col0.t;
					collision.touchPoint = Col0.touchPoint;
					collision.contactType = ContactType_Face;
				}
			}
		}

		return collision;
	}

	struct Line
	{
		Vec3 Point;
		Vec3 Direction;
	};

	bool NearZero(float f)
	{
		return fabsf(f) < 0.001f;
	}

	// Given equation 
	//    (A.x A.y)(x)  =  (C.x)
	//    (B.x B.y)(y)     (C.y)
	// Determine (x y). z component of result is 0 for invalid, 1 otherwise
	Vec3 SolveLinearEq(Vec2 A, Vec2 B, Vec2 C)
	{
		// Multiple first row by B.x => (AxBx  AyBx)(x y) = Cx.Bx 
		// Multiple second row by A.x => (AxBx  AxBy)(x y) =  Cy.Ax
		// Subtract second row from first row: (0  AyBx - AxBy)(x y) = Cx.Bx, yielding y = Cx.Bx / AyBx - AxBy

		float detAB = A.y*B.x - A.x*B.y;
		if (NearZero(detAB))
		{
			return Vec3{ 0,0,0 };
		}

		if (NearZero(A.x))
		{
			if (NearZero(B.x)) return{ 0,0,0 };
			float y = C.x / A.y;
			float x = (C.y - B.y*y) / B.x;
			return{ x, y, 1.0f };
		}

		float y = C.x*B.x / detAB;
		float x = (C.x - B.y*y) / A.x;
		return{ x, y, 1.0f };
	}

	Line Intersect(const Plane& p, const Plane& q)
	{
		if (LengthSq(p.normal) < 0.994 || LengthSq(q.normal) > 1.004)
		{
			Throw(0, "Bad normals in Intersect(const Plane& p, const Plane& q)->Line");
		}
		// Plane equation: given two points P and Q in plane, with normal N:
		// (P - Q).N = 0..................(1)

		// Given a second plane with points R and S in plane, with normal M
		// (R - S).M = 0..................(2)

		// Planes will intersect at a line, with all points on line in both, so subsitute P for R:

		// (P - Q).N = 0
		// (P - S).M = 0

		// Direction of line will be N x M.

		// Px.Nx + Py.Ny + Pz.Nz = Q.N
		// Px.Mx + Py.My + Pz.Mz = S.M

		// If Ni = Nj = 0 where i != j, then PkNk = Q.N => Pk = Q.N / Nk
		// If Ni = 0, and Nj and Nk != 0, then choose Pk = 0
		// if  Nx, Ny and Nz not zero, then choose any Pi = 0

		cr_vec3 N = p.normal;
		cr_vec3 M = q.normal;
		cr_vec3 Q = p.pointInPlane;
		cr_vec3 S = q.pointInPlane;

		Vec3 direction = Cross(N, M);

		if (NearZero(LengthSq(direction)))
		{
			return Line{ {0,0,0}, {0,0,0} };
		}

		if (NearZero(N.x))
		{
			if (NearZero(N.y))
			{
				return Line{ { 0, 0, Q.z }, direction };
			}
			else if (NearZero(N.z))
			{
				return Line{ { 0, Q.y, 0 }, direction };
			}

			// Py.Ny + Pz.Nz = Q.N
			// Px.Mx + Py.My + Pz.Mz = S.M

			// Choose Py = 0 then Pz = Q.N / Nz and Px = (S.M - Pz.Mz) / Mx, this is never degenerate

			float Pz = Q*N / N.z;
			return Line{ { (S*M - (Pz*M.z)) / M.x, 0, Q * N / N.z}, direction };
		}
		else if (NearZero(N.y))
		{
			// N.X not near zero
			if (NearZero(N.z))
			{
				return Line{ { Q.x, 0, 0 }, direction };
			}

			// Px.Nx + Pz.Nz = Q.N
			// Px.Mx + Py.My + Pz.Mz = S.M

			// Choose Px = 0, then Pz = Q.N / Nz and Py = S.M - Pz.Mz / My, this is never degenerate

			float Pz = Q*N / N.z;
			return Line{ { 0, (S*M - (Pz*M.z)) / M.y, Q * N / N.z }, direction };
		}
		else if (NearZero(N.z))
		{
			// N.x and N.y not near zero
			// Px.Nx + Py.Ny = Q.N
			// Choose Px = 0, thus Py = Q.N / Ny and Pz = (S.M - Py.My) / Mz
			float Py = Q*N / N.y;
			return Line{ {0, Py, (S*M - Py*M.y) / M.z}, direction };
		}
		else
		{
			// Px.Nx + Py.Ny + Pz.Nz = Q.N
			// Px.Mx + Py.My + Pz.Mz = S.M
			// Choose Px = 0
			// Py.Ny + Pz.Nz = Q.N......(1)
			// Py.My + Pz.Mz = S.M......(2)

			Vec3 P = SolveLinearEq({ N.y, N.z }, { M.y, M.z }, { Q*N, S*M });
			if (P.z == 0.0f)
			{
				return Line{ {0,0,0}, {0,0,0} };
			}

			return Line{ {0, P.x, P.y}, direction };
		}
	}

	void ForEachEdge(const Quadrilateral& q, IEnumerator<Edge>& processEdges)
	{
		processEdges({ q.v.sw, q.v.se });
		processEdges({ q.v.se, q.v.ne });
		processEdges({ q.v.ne, q.v.nw });
		processEdges({ q.v.nw, q.v.sw });
	}

	void ForEachEdge(const BoundingCube& cube, IEnumerator<Edge>& processEdges)
	{
		for (int i = 0; i < 4; ++i)
		{
			processEdges({ cube.topVertices.vertices[i], cube.bottomVertices.vertices[i] });
		}

		ForEachEdge(cube.topVertices, processEdges);
		ForEachEdge(cube.bottomVertices, processEdges);
	}

	void ForEachVertex(const Quadrilateral& q, IEnumerator<Vec3>& processVertices)
	{
		for (int i = 0; i < 4; i++)
		{
			processVertices(q.vertices[i]);
		}
	}

	void ForEachVertex(const BoundingCube& cube, IEnumerator<Vec3>& processVertices)
	{
		ForEachVertex(cube.topVertices, processVertices);
		ForEachVertex(cube.bottomVertices, processVertices);
	}

	bool IsPointInTriangle(cr_vec3 P, const Triangle& T)
	{
		// Given that T is clockwise A->B->C
		// Then all internal points P give clockwise for APC BCP and ABP
		Vec3 N = Cross(T.B - T.A, T.C - T.A);

		Vec3 apc = Cross(P - T.A, T.C - P);
		Vec3 bcp = Cross(T.C - T.B, P - T.C);
		Vec3 abp = Cross(T.B - T.A, P - T.B);
		if (Dot(N, apc) < 0)
		{
			return false;
		}

		if (Dot(N, bcp) < 0)
		{
			return false;
		}

		if (Dot(N, abp) < 0)
		{
			return false;
		}

		return true;
	}

	Collision CollideLineAndTriangle(const Triangle& T, cr_vec3 start, cr_vec3 direction)
	{
		// The line will penetrate the plane of the triangle at parameter t,
		// give that the line is parameterized as P + D.t where P is the start point and D is the direction

		// if I is the point of intersection = (P + D.t) then (A-I).N = 0
		// Expand to give (A - (P + D.t)).N = 0, giving  (A-P).N - D.Nt = 0
		// => (A - P).N = D.Nt. Ergo t = (A - P).N / D.N

		Vec3 N = Cross(T.B - T.A, T.C - T.A);

		float denominator = Dot(N, direction);
		const float EPSILON = 0.0000001f;

		if (fabsf(denominator) <= EPSILON)
		{
			return NoCollision();
		}

		Collision collision;
		// t = (A - P).N / (D.N), with the line P + D.t. Using (A - P).D leaves t wrong at an angle, so the tested point is off the plane.
		collision.t = Dot(T.A - start, N) / denominator;
		collision.touchPoint = start + direction * collision.t;
		collision.contactType = ContactType_Face;
		collision.isDegenerate = false;

		if (IsPointInTriangle(collision.touchPoint, T))
		{
			return collision;
		}
		else
		{
			return NoCollision();
		}
	}

	Collision CollideEdgeAndSphere(const Edge& edge, const Sphere& sphere, cr_vec3 target)
	{
		// First of all, if the sphere penetrates the edge, then a collision is deemed to be at time zero
		// and the collision point is the nearest point of the edge to the centre of the sphere
		// Every point X on a line is parameterized by k: X(k) = P + Qk
		// Distance squared to centre A is (P + Qk - A).(P + Qk - A) = A.A + P.P - 2.P.A + Q.Q.k^2 + 2.(P-A).Q.k
		// Turning point at dS/dk = 2Q.Q.k + 2(P-A).Q = 0
		// k = (A-P).Q / Q.Q

		  // Any point G on surface of sphere centred at C is such that: (G - C)(G - C) = R*R, where R is radius of sphere

		  // target defines line with formula: C(t) = A + (B - A).t  = A + D.t, define D = B - A
		  // Point P is any point on edge, and Q is direction of edge. Any point on edge is P + Qu
		  // if O is nearest point on line to sphere, (O - P).(O - C) = 0 then (P + uQ - C).(P + uQ - P) = 0
		  // (P + uQ - C).uQ = 0 => (P + uQ - C).Q = 0
		  // P.Q + uQ.Q - C.Q = 0
		  // u = (C.Q - P.Q) / Q.Q

		  // u = (A - P + D.t).Q / Q.Q = k.t + k0
		  // u = k.t + k0
		  // (O - C)(O - C) = R*R
		  // (P + Qu - A - D.t).(P + Qu - A - D.t) - R*R = 0
		  // Replace u with t: 
		  // ((P - A + Q.k0) + (Q.k - D).t).((P - A + Q.k0) + (Q.k - D).t) - R*R = 0
		  // Define S = P - A + Q.k0 and T = Q.k - D
		  // (S + Tt).(S + Tt) - R*R = 0
		  // T*T.t*t + 2S.Tt + S.S - R*R = 0

		  // If the roots are real, gives two roots of t that give intersect of line with sphere

		cr_vec3 A = sphere.centre;
		cr_vec3 P = edge.a;
		cr_vec3 Q = edge.b - edge.a;
		Vec3 D = target - A;

		float QQ = LengthSq(Q);
		if (QQ == 0)
		{
			return Collision{ P, 0, ContactType_None, true };
		}

		float ooQQ = 1.0f / QQ;

		float k0 = ((A - P) * Q) * ooQQ;

		Vec3 nearestPoint = P + Q * k0;
		Vec3 S = nearestPoint - A;

		float k = (D * Q) * ooQQ;

		Vec3 T = Q * k - D;

		float a = T*T;
		float b = 2.0f *S*T;
		float c = S*S - Square(sphere.radius);

		if (c < 0)
		{
			// We start out with penetration of the infinite line
			if (k0 >= 0 && k0 <= 1)
			{
				// The nearest point is between the two end vertices
				return  Collision{ nearestPoint, 0, ContactType_Penetration, false };
			}

			float dsA_2 = LengthSq(edge.a - A);
			float dsB_2 = LengthSq(edge.b - A);

			if (dsA_2 < Sq(sphere.radius) || dsB_2 < Sq(sphere.radius))
			{
				if (dsA_2 > dsB_2)
				{
					return Collision{ edge.b, 0, ContactType_Vertex , false };
				}
				else
				{
					return Collision{ edge.a, 0, ContactType_Vertex , false };
				}
			}
			else
			{
				return Collision{ P, 0, ContactType_None, false };
			}
		}

		float t0, t1;
		if (!TryGetRealRoots(t0, t1, a, b, c))
		{
			return NoCollision();
		}

		float u0 = k0 + k * t0;
		float u1 = k0 + k * t1;

		if (u0 < 0 || u0 > 1)
		{
			t0 = 1.0e20f;
		}

		if (u1 < 0 || u1 > 1)
		{
			t1 = 1.0e20f;
		}

		if (t0 > t1) std::swap(t0, t1);

		if (t0 == 1.0e20f)
		{
			return NoCollision();
		}

		if (t0 < 0)
		{
			return NoCollision();
		}

		float u = k0 + k * t0;

		Vec3 collisionPoint = edge.a + Q * u;

		return Collision
		{
			collisionPoint,
			t0,
			ContactType_Edge,
			false
		};
	}

	Collision CollideVertexAndSphere(cr_vec3 v, const Sphere& sphere, cr_vec3 target)
	{
		// Sphere centre C(t) = A + Dt, where A is start, and D is target - start
		// Distance squared to vertex = (C - v).(C - v)
		// When sphere comes in contact with point distance = radius, giving

		// C.C - 2C.v + v.v - R*R = 0
		// (A + Dt) (A + Dt) - 2(A + Dt).v + v.v - R.R = 0
		// D.Dt.t + 2(A.D - D.v)t - 2A.v + A.A + v.v - R.R = 0

		cr_vec3 A = sphere.centre;
		Vec3 D = target - A;
		float R = sphere.radius;

		float a = D * D;
		float b = 2.0f * (A*D - D*v);
		float c = -2.0f * A*v + A*A + v*v - R*R;

		float t0, t1;
		if (!TryGetRealRoots(t0, t1, a, b, c))
		{
			return NoCollision();
		}

		float t = std::min(t0, t1);

		return Collision
		{
			v,
			t,
			ContactType_Vertex,
			false
		};
	}

	Collision CollideBoundingBoxAndSphere(const BoundingCube& cube, const Sphere& sphere, cr_vec3 target)
	{
		Collision faceCollision = CollideOnFaces(cube, sphere, target);
		if (faceCollision.t < 1.0f)
		{
			return faceCollision;
		}

		struct : IEnumerator<Edge>
		{
			float t0 = -1.0e20f;
			float t1 = 1.0e20f;
			Collision edgeCollision = NoCollision();
			Sphere sphere;
			Vec3 target;

			virtual void operator()(const Edge& edge)
			{
				Collision col = CollideEdgeAndSphere(edge, sphere, target);
				if (col.contactType == ContactType_Edge && col.t >= 0 && col.t < edgeCollision.t)
				{
					edgeCollision = col;
				}
			}
		} collideWithEdge;

		collideWithEdge.sphere = sphere;
		collideWithEdge.target = target;

		ForEachEdge(cube, collideWithEdge);

		if (collideWithEdge.edgeCollision.contactType != ContactType_None)
		{
			return collideWithEdge.edgeCollision;
		}

		struct : IEnumerator<Vec3>
		{
			float t0 = -1.0e20f;
			float t1 = 1.0e20f;
			Collision vCollision = NoCollision();
			Sphere sphere;
			Vec3 target;

			virtual void operator()(const Vec3& v)
			{
				Collision col = CollideVertexAndSphere(v, sphere, target);
				if (col.t >= 0 && col.t < vCollision.t)
				{
					vCollision = col;
				}
			}
		} collideWithVertex;

		collideWithVertex.sphere = sphere;
		collideWithVertex.target = target;

		ForEachVertex(cube, collideWithVertex);

		return collideWithVertex.vCollision;
	}

	bool GetLineIntersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d, float& t, float& u)
	{
		// let F = b-a, and G = d-c
		// P(t) = a + F.t
		// Q(u) = c + G.u

		// At intersect P(t)=Q(u)
		// a + F.t = c + G.u

		// ax + Fx.t = cx + Gx.u
		// ay + Fy.t = cy + Gy.u

		// Fy.ax + FxFy.t = Fy.cx + Fy.Gx.u
		// Fx.ay + FxFy.t = Fx.cy + Fx.Gy.u

		// Fx.ay - Fy.ax = Fx.cy - Fy.cx + u(Fx.Gy - Fy.Gx)
		// [ Fx(ay - cy) + Fy(cx - ax) ] / (Fx.Gy - Fy.Gx) = u

		float Fx = b.x - a.x;
		float Fy = b.y - a.y;

		float Gx = d.x - c.x;
		float Gy = d.y - c.y;

		float LHS = Fx * (a.y - c.y) + Fy * (c.x - a.x);
		float RHS = Fx*Gy - Fy*Gx;

		const float epsilon = 0.001f;

		if (RHS > -epsilon && RHS < epsilon)
		{
			u = 0;
			t = 0;
			return false;
		}

		u = LHS / RHS;

		if (Fx != 0)
		{
			t = ((c.x - a.x) + Gx * u) / Fx;
		}
		else
		{
			t = ((c.y - a.y) + Gy * u) / Fy;
		}

		return true;
	}

	bool DoParallelLinesIntersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
	{
		// Two parallel line segments only intersect if they are part of the same infinite line

		float Fx = b.x - a.x;
		float Fy = b.y - a.y;

		float Gx = d.x - c.x;
		float Gy = d.y - c.y;

		// P(t) = a + F.t
		// Q(u) = c + G.t

		const float epsilon = 0.001f;

		if ((Fx == 0 && Gx != 0) || (Fx != 0 && Gx == 0))
		{
			return false;
		}

		struct ANON
		{
			static bool Intersects_0_1(float u0, float u1)
			{
				const float epsilon = 0.001f;
				if ((u0 <= epsilon && u1 >= 1.0f + epsilon) || (u0 >= 1.0f + epsilon && u1 <= epsilon))
				{
					// ab is a subset of cd
					return true;
				}
				else if (u0 >= -epsilon && u0 <= 1.0f + epsilon)
				{
					// Point c is in the line segment ab
					return true;
				}
				else if (u1 >= -epsilon && u1 <= 1.0f + epsilon)
				{
					// Point d is in the line segment ab
					return true;
				}
				else
				{
					return false;
				}
			}
		};

		if (Fx == 0)
		{
			// Two vertical line segments
			if (a.x != c.x)
			{
				return false;
			}

			// Establish u0 at t = 0 and t = 1
			float u0 = (a.y - c.y) / Gy;
			float u1 = (b.y - c.y) / Gy;

			return ANON::Intersects_0_1(u0, u1);
		}
		else
		{
			float gradF = Fy / Fx;
			float gradG = Gy / Gx;

			if (fabsf(gradF - gradG) > epsilon)
			{
				return false;
			}

			if (Gy == 0)
			{
				if (a.y != c.y)
				{
					return false;
				}
			}
			else
			{
				// If the line segments are part of the same line then a = c + Gu
				Vec2 ca = c - a; // = Gu
				float uX = ca.x / Gx;
				float uY = ca.y / Gy;

				if (fabsf(uX - uY) > epsilon)
				{
					return false;
				}
			}

			float u0 = (a.x - c.x) / Gx;
			float u1 = (b.x - c.x) / Gx;

			return ANON::Intersects_0_1(u0, u1);
		}
	}

	IntersectCounts CountLineIntersects(Vec2 origin, Vec2 direction, Vec2 a, Vec2 b)
	{
		IntersectCounts counts = { 0 };

		float t, u;
		if (GetLineIntersect(a, b, origin, origin + direction, t, u))
		{
			if (t >= 0 && t <= 1)
			{
				// Intersection occurs within segment
				if (u > 0)
				{
					counts.forwardCount++;
				}
				else if (u < 0)
				{
					counts.backwardCount++;
				}
			}
		}
		else
		{
			// Co-incident lines
			if (b != origin) counts.coincidence++;
		}

		return counts;
	}

	// Assumes direction normalized. Check out cone.vs.sphere.png
	// There is a cone and back-cone, and one root of t for each
	ConeCheck GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(cr_vec3 eye, cr_vec3 dir, Radians coneAngle, cr_vec3 pos)
	{
		// A sphere touches the cone and its normal on the cone intersects the central line
		// If the line is parameterized by t, where
		// P(t) = E + D.t  where E is the eye of the cone and D is its normalized direction
		// then (C - P(t)) . D = |C-P(t)|sin (theta)

		// [(C - E - D.t).D]^2 = [C - E - D.t].[C - E - D.t] sin*2(theta)

		// Define A = C - E and s = sin^2(theta)
		// [A - D.t].D * [A - D.t].D = [A - D.t].[A - D.t].s

		// (A.D - t)(A.D - t) = A.As - 2A.Dst + t^2.s

		// Define B = A.D
		// (B - t)(B - t) = A.As - 2Bst + t^2s

		// B.B + t^2 - 2B.t = A.As - 2Bst + t^2s

		// t^2(1 - s) - 2B(1 - s)t + (B.B - A.As) = 0

		// Get two roots t0 and t1

		float s = Sq(Sin(coneAngle)); // N.B gives 0 <= s <= 1, positive or zero
		float a = 1.0f - s;

		Vec3 A = pos - eye;

		float B = Dot(A, dir);

		float b = -2.0f * B * a;

		float c = B * B - Dot(A, A) * s;

		float t0, t1;
		if (!TryGetRealRoots(t0, t1, a, b, c))
		{
			// Sometimes small rounding errors prevent the solution, so handle case 4ac slightly larger than b squared
			float delta = Sq(b) - 4.0f * a * c;
			if (delta < -0.1f)
			{
				// Can't think of genuine case when there are no solutions to the problem
				Throw(0, "Could not determine t for cone equation.\n eye (%f, %f %f),\n dir (%f, %f, %f),\n coneAngle (%f),\n pos (%f, %f, %f). Delta: %f", eye.x, eye.y, eye.z, dir.x, dir.y, dir.z, coneAngle, pos.x, pos.y, pos.z, delta);
			}

			// Assume delta is zero then root is -b / 2a
			t0 = t1 = -b / (2.0f * a);
		}

		if (t0 > t1) std::swap(t0, t1);
		float midpoint = 0.5f * (t0 + t1);

		return  ConeCheck{ (midpoint < 0) ? t0 : t1 };
	}

	bool IsOutsideCone(cr_vec3 eye, cr_vec3 dir, Radians coneAngle, const Sphere& sphere)
	{
		// A sphere touches the cone and its normal on the cone intersects the central line
		// If the line is parameterized by t, where
		// P(t) = E + D.t  where E is the eye of the cone and D is its normalized direction
		// then (C - P(t)) . D = |C-P(t)|sin (theta)

		// Distance from E to P(t) is Q(t) = Root(P(t) - E).(P(t) - E)

		// Distance from cone to P(t) along line is F(t) = Q(t)sin(coneAngle)

		// Distance from sphere to P(t) is G(t) = Root(C - P(t))

		// If G(t) > F(f) + radius then sphere is outside code

		ConeCheck cc = GetLineParameterAlongConeJoiningLineToPointAndCrossingNearestPointOnConeToPoint(eye, dir, coneAngle, sphere.centre);
		if (cc.t > 0)
		{
			
			float spineLength = cc.t;
			float coneAdjacentLen = spineLength * Sin(coneAngle);

			float touchLen = coneAdjacentLen + sphere.radius;

			float linePtToCentreSq = LengthSq(sphere.centre - (eye + dir * cc.t));

			return linePtToCentreSq > Sq(touchLen);
		}
		else
		{
			return LengthSq(eye - sphere.centre) < Sq(sphere.radius);
		}
	}
}
// ---- Triangle mesh collision for particles (Maths::Physics::IParticleMeshCollider): a hashed grid of the triangles, built once, the few triangles nearest each particle found once a step,
// and an inelastic push out with Coulomb friction each substep, as SolveParticleCapsules
namespace Rococo::Maths::Physics
{
	Vec3 GetClosestPointOnTriangle(cr_vec3 p, cr_vec3 a, cr_vec3 b, cr_vec3 c, OUT Vec3& weights)
	{
		Vec3 ab = b - a;
		Vec3 ac = c - a;
		Vec3 ap = p - a;
		float d1 = Dot(ab, ap);
		float d2 = Dot(ac, ap);
		if (d1 <= 0 && d2 <= 0)
		{
			weights = Vec3{ 1, 0, 0 };
			return a;
		}

		Vec3 bp = p - b;
		float d3 = Dot(ab, bp);
		float d4 = Dot(ac, bp);
		if (d3 >= 0 && d4 <= d3)
		{
			weights = Vec3{ 0, 1, 0 };
			return b;
		}

		float vc = d1 * d4 - d3 * d2;
		if (vc <= 0 && d1 >= 0 && d3 <= 0 && d1 - d3 > 0)
		{
			float v = d1 / (d1 - d3);
			weights = Vec3{ 1.0f - v, v, 0 };
			return a + ab * v;
		}

		Vec3 cp = p - c;
		float d5 = Dot(ab, cp);
		float d6 = Dot(ac, cp);
		if (d6 >= 0 && d5 <= d6)
		{
			weights = Vec3{ 0, 0, 1 };
			return c;
		}

		float vb = d5 * d2 - d1 * d6;
		if (vb <= 0 && d2 >= 0 && d6 <= 0 && d2 - d6 > 0)
		{
			float w = d2 / (d2 - d6);
			weights = Vec3{ 1.0f - w, 0, w };
			return a + ac * w;
		}

		float va = d3 * d6 - d5 * d4;
		if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0 && (d4 - d3) + (d5 - d6) > 0)
		{
			float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
			weights = Vec3{ 0, 1.0f - w, w };
			return b + (c - b) * w;
		}

		float sum = va + vb + vc;
		if (!(fabsf(sum) > 1.0e-30f))
		{
			weights = Vec3{ 1, 0, 0 };
			return a; // Degenerate
		}

		float denom = 1.0f / sum;
		float v = vb * denom;
		float w = vc * denom;
		weights = Vec3{ 1.0f - v - w, v, w };
		return a + ab * v + ac * w;
	}
}

namespace
{
	using namespace Rococo;
	using namespace Rococo::Maths::Physics;
	using Rococo::Maths::Triangulation::IndexTriangle;

	struct MeshTriangle
	{
		Vec3 a{ 0, 0, 0 };
		Vec3 b{ 0, 0, 0 };
		Vec3 c{ 0, 0, 0 };
		Vec3 normal{ 0, 0, 1 };   // Unit, outward
		Vec3 centre{ 0, 0, 0 };   // Of its bounding sphere
		float radius = 0;
		int32 corners[3] = { 0, 0, 0 }; // Welded, into cornerNormals
	};

	struct GridCell
	{
		uint64 key = 0;
		int32 start = 0;
		int32 count = 0; // 0: an empty slot of the table
	};

	// What a closest point test of a particle against a triangle gives
	struct MeshContact
	{
		Vec3 point{ 0, 0, 0 };
		Vec3 normal{ 0, 0, 1 };  // Outward at the point
		Vec3 faceNormal{ 0, 0, 1 };  // Of the triangle, the way to push a particle under it out
		float distance = 0;      // Signed: negative under the surface
	};

	constexpr int32 GRID_BIAS = 1 << 20;
	constexpr float SDF_UNPOPULATED = 1.0e6f;
	constexpr int32 MAX_SDF_VOXELS = 1000000;

	uint64 CellKey(int32 ix, int32 iy, int32 iz)
	{
		const uint64 mask = (1ull << 21) - 1;
		return (((uint64)(ix + GRID_BIAS) & mask) << 42) | (((uint64)(iy + GRID_BIAS) & mask) << 21) | ((uint64)(iz + GRID_BIAS) & mask);
	}

	uint64 HashKey(uint64 key)
	{
		key ^= key >> 31;
		key *= 0x9E3779B97F4A7C15ull;
		key ^= key >> 29;
		return key;
	}

	// The contact is inelastic: the particle keeps none of its step into or out of the surface, and by Coulomb friction its sliding loses up to friction times the depth pushed and the speed in
	void PushParticle(PhysicsParticle& p, cr_vec3 n, float depth, float mu)
	{
		float speedIn = max(0.0f, -Dot(p.position - p.previous, n));
		p.position = p.position + n * depth;
		Vec3 step = p.position - p.previous;
		float normalStep = Dot(step, n);
		Vec3 slide = step - n * normalStep;
		float sliding = Length(slide);
		float grip = mu * (depth + speedIn);
		float kept = sliding > grip ? (sliding - grip) / sliding : 0.0f;
		p.previous = p.position - slide * kept;
	}

	class ParticleMeshCollider final : public IParticleMeshColliderSupervisor
	{
		ParticleMeshSettings settings;
		std::vector<MeshTriangle> triangles;
		std::vector<Vec3> cornerNormals;
		std::vector<GridCell> table;
		std::vector<int32> entries;
		uint64 tableMask = 0;
		float cellSize = 0.05f;
		float inverseCellSize = 20.0f;
		int32 cellsUsed = 0;
		std::vector<uint32> stamps;
		uint32 stamp = 0;
		std::vector<int32> candidates;   // PARTICLE_MESH_CANDIDATES a particle, -1 for none
		int32 candidateParticles = 0;
		float margin = 0.01f;
		int32 lastContacts = 0;

		// Narrow-band 3D signed distance field over the kept triangles' bounds, built once in SetMesh.
		// Populated voxels within sdfBand of the surface hold the exact signed distance from Evaluate; unpopulated voxels hold SDF_UNPOPULATED.
		// Runtime Solve and SolveChords sample this flat float array with trilinear interpolation and its analytical gradient in O(1) (matching a GPU Texture3D<float> layout),
		// while ProjectOut and deeper queries continue to use the exact hashed triangle grid.
		std::vector<float> sdf;
		Vec3 sdfOrigin{ 0, 0, 0 };
		float sdfStep = 0;
		float sdfInvStep = 0;
		float sdfBand = 0;
		float sdfValidLimit = 0;
		float sdfMaxQuery = 0;
		int32 sdfNx = 0;
		int32 sdfNy = 0;
		int32 sdfNz = 0;
		int32 sdfStrideY = 0;
		int32 sdfStrideZ = 0;
		bool hasSdfMeta = false;
		bool hasSdf = false;

		float Reach(const PhysicsParticle& p) const
		{
			return settings.clearance > 0 ? settings.clearance : p.radius;
		}

		int32 CellOf(float x) const
		{
			return (int32)floorf(x * inverseCellSize);
		}

		const GridCell* FindCell(uint64 key) const
		{
			const GridCell* cells = table.data();
			if (cells == nullptr) return nullptr;
			uint64 slot = HashKey(key) & tableMask;
			for (;;)
			{
				const GridCell& cell = cells[slot];
				if (cell.count == 0) return nullptr;
				if (cell.key == key) return &cell;
				slot = (slot + 1) & tableMask;
			}
		}

		uint32 NextStamp()
		{
			if (++stamp == 0)
			{
				for (auto& s : stamps) s = 0;
				stamp = 1;
			}
			return stamp;
		}

		// Calls onTriangle(t) once for each triangle whose bounding sphere comes within r of p
		template<class ON_TRIANGLE> void ForEachTriangleNear(cr_vec3 p, float r, ON_TRIANGLE onTriangle)
		{
			uint32 now = NextStamp();
			const int32* cellEntries = entries.data();
			uint32* seen = stamps.data();
			const MeshTriangle* tris = triangles.data();
			int32 x0 = CellOf(p.x - r), x1 = CellOf(p.x + r);
			int32 y0 = CellOf(p.y - r), y1 = CellOf(p.y + r);
			int32 z0 = CellOf(p.z - r), z1 = CellOf(p.z + r);
			for (int32 ix = x0; ix <= x1; ix++)
			{
				for (int32 iy = y0; iy <= y1; iy++)
				{
					for (int32 iz = z0; iz <= z1; iz++)
					{
						const GridCell* cell = FindCell(CellKey(ix, iy, iz));
						if (!cell) continue;
						for (int32 e = cell->start; e < cell->start + cell->count; e++)
						{
							int32 t = cellEntries[e];
							if (seen[t] == now) continue;
							seen[t] = now;
							const MeshTriangle& tri = tris[t];
							float reach = r + tri.radius;
							if (LengthSq(p - tri.centre) > reach * reach) continue;
							onTriangle(t);
						}
					}
				}
			}
		}

		MeshContact Evaluate(int32 t, cr_vec3 p) const
		{
			const MeshTriangle& tri = triangles.data()[t];
			const Vec3* normals = cornerNormals.data();
			Vec3 w{ 0, 0, 0 };
			MeshContact contact;
			contact.point = GetClosestPointOnTriangle(p, tri.a, tri.b, tri.c, OUT w);
			contact.faceNormal = tri.normal;
			constexpr float EDGE = 1.0e-4f;
			if (w.x > EDGE && w.y > EDGE && w.z > EDGE)
			{
				contact.normal = tri.normal;
			}
			else
			{
				Vec3 blend = normals[tri.corners[0]] * w.x + normals[tri.corners[1]] * w.y + normals[tri.corners[2]] * w.z;
				contact.normal = NormalizeOr(blend, tri.normal);
			}
			Vec3 away = p - contact.point;
			float distance = Length(away);
			contact.distance = Dot(away, contact.normal) >= 0 ? distance : -distance;
			return contact;
		}

		// The direction to push a particle at p outside the surface out along, from its contact
		static Vec3 OutwardOf(const MeshContact& contact, cr_vec3 p)
		{
			if (contact.distance > 1.0e-6f) return (p - contact.point) * (1.0f / contact.distance);
			return contact.normal;
		}

		float BuildGrid(float requestedCellSize)
		{
			table.clear();
			entries.clear();
			cellsUsed = 0;
			if (triangles.empty()) return 0.0f;

			double total = 0;
			for (auto& t : triangles) total += Length(t.b - t.a) + Length(t.c - t.b) + Length(t.a - t.c);
			float meanEdge = (float)(total / (3.0 * (double)triangles.size()));

			if (requestedCellSize > 0)
			{
				cellSize = requestedCellSize;
			}
			else
			{
				cellSize = clamp(2.0f * meanEdge, 0.02f, 0.25f);
			}
			inverseCellSize = 1.0f / cellSize;

			std::vector<std::pair<uint64, int32>> keyed;
			keyed.reserve(triangles.size() * 4);
			for (int32 t = 0; t < (int32)triangles.size(); t++)
			{
				auto& tri = triangles[t];
				Vec3 lo{ min(tri.a.x, min(tri.b.x, tri.c.x)), min(tri.a.y, min(tri.b.y, tri.c.y)), min(tri.a.z, min(tri.b.z, tri.c.z)) };
				Vec3 hi{ max(tri.a.x, max(tri.b.x, tri.c.x)), max(tri.a.y, max(tri.b.y, tri.c.y)), max(tri.a.z, max(tri.b.z, tri.c.z)) };
				for (int32 ix = CellOf(lo.x); ix <= CellOf(hi.x); ix++)
				{
					for (int32 iy = CellOf(lo.y); iy <= CellOf(hi.y); iy++)
					{
						for (int32 iz = CellOf(lo.z); iz <= CellOf(hi.z); iz++)
						{
							keyed.push_back(std::make_pair(CellKey(ix, iy, iz), t));
						}
					}
				}
			}
			std::sort(keyed.begin(), keyed.end());

			for (size_t i = 0; i < keyed.size(); i++)
			{
				if (i == 0 || keyed[i].first != keyed[i - 1].first) cellsUsed++;
			}

			size_t tableSize = 16;
			while (tableSize < 2 * (size_t)cellsUsed) tableSize <<= 1;
			table.assign(tableSize, GridCell());
			tableMask = (uint64)(tableSize - 1);
			entries.resize(keyed.size());

			size_t i = 0;
			while (i < keyed.size())
			{
				size_t j = i;
				while (j < keyed.size() && keyed[j].first == keyed[i].first)
				{
					entries[j] = keyed[j].second;
					j++;
				}

				uint64 slot = HashKey(keyed[i].first) & tableMask;
				while (table[slot].count != 0) slot = (slot + 1) & tableMask;
				table[slot].key = keyed[i].first;
				table[slot].start = (int32)i;
				table[slot].count = (int32)(j - i);
				i = j;
			}
			return meanEdge;
		}

		void ClearSdf()
		{
			sdf.clear();
			sdfOrigin = Vec3{ 0, 0, 0 };
			sdfStep = 0;
			sdfInvStep = 0;
			sdfBand = 0;
			sdfValidLimit = 0;
			sdfMaxQuery = 0;
			sdfNx = 0;
			sdfNy = 0;
			sdfNz = 0;
			sdfStrideY = 0;
			sdfStrideZ = 0;
			hasSdfMeta = false;
			hasSdf = false;
		}

		void ComputeSdfMeta(float meanEdge)
		{
			ClearSdf();
			if (triangles.empty()) return;

			float maxQuery = max(max(settings.clearance > 0 ? settings.clearance : 0.02f, settings.insideDepth), settings.sdfBandDepth);
			if (maxQuery <= 0) return;

			const MeshTriangle* tris = triangles.data();
			int32 triCount = (int32)triangles.size();
			Vec3 meshMin = tris[0].a;
			Vec3 meshMax = tris[0].a;
			for (int32 t = 0; t < triCount; t++)
			{
				const MeshTriangle& tri = tris[t];
				meshMin.x = min(meshMin.x, min(tri.a.x, min(tri.b.x, tri.c.x)));
				meshMin.y = min(meshMin.y, min(tri.a.y, min(tri.b.y, tri.c.y)));
				meshMin.z = min(meshMin.z, min(tri.a.z, min(tri.b.z, tri.c.z)));
				meshMax.x = max(meshMax.x, max(tri.a.x, max(tri.b.x, tri.c.x)));
				meshMax.y = max(meshMax.y, max(tri.a.y, max(tri.b.y, tri.c.y)));
				meshMax.z = max(meshMax.z, max(tri.a.z, max(tri.b.z, tri.c.z)));
			}

			// A band of maxQuery + 1.85 * step guarantees that every voxel cell containing a point within maxQuery of the surface has all 8 corners populated (sqrt(3) < 1.85)
			float step = clamp(meanEdge, 0.008f, 0.020f);
			float band = maxQuery + 1.85f * step;
			Vec3 extent = (meshMax - meshMin) + Vec3{ 2.0f * band, 2.0f * band, 2.0f * band };
			int32 nx = (int32)ceilf(extent.x / step) + 1;
			int32 ny = (int32)ceilf(extent.y / step) + 1;
			int32 nz = (int32)ceilf(extent.z / step) + 1;
			double total = (double)nx * (double)ny * (double)nz;
			if (total > (double)MAX_SDF_VOXELS)
			{
				float scale = powf((float)(total / (double)MAX_SDF_VOXELS), 1.0f / 3.0f) * 1.02f;
				step *= scale;
				band = maxQuery + 1.85f * step;
				extent = (meshMax - meshMin) + Vec3{ 2.0f * band, 2.0f * band, 2.0f * band };
				nx = (int32)ceilf(extent.x / step) + 1;
				ny = (int32)ceilf(extent.y / step) + 1;
				nz = (int32)ceilf(extent.z / step) + 1;
				total = (double)nx * (double)ny * (double)nz;
			}
			if (step > 0.04f || nx < 2 || ny < 2 || nz < 2 || total > (double)MAX_SDF_VOXELS * 1.2)
			{
				return;
			}

			sdfOrigin = meshMin - Vec3{ band, band, band };
			sdfStep = step;
			sdfInvStep = 1.0f / step;
			sdfBand = band;
			sdfValidLimit = band + 1.0f;
			sdfMaxQuery = maxQuery;
			sdfNx = nx;
			sdfNy = ny;
			sdfNz = nz;
			sdfStrideY = nx;
			sdfStrideZ = nx * ny;
			hasSdfMeta = true;
		}

		void BuildSdf() override
		{
			if (hasSdf || !hasSdfMeta || triangles.empty()) return;

			const MeshTriangle* tris = triangles.data();
			int32 triCount = (int32)triangles.size();
			float step = sdfStep;
			float band = sdfBand;
			int32 nx = sdfNx;
			int32 ny = sdfNy;
			int32 nz = sdfNz;
			size_t voxelCount = (size_t)sdfStrideZ * (size_t)nz;
			std::vector<float> bestDistSq(voxelCount, band * band);
			std::vector<int32> bestTri(voxelCount, -1);
			float* bestSqPtr = bestDistSq.data();
			int32* bestTriPtr = bestTri.data();

			float ox = sdfOrigin.x;
			float oy = sdfOrigin.y;
			float oz = sdfOrigin.z;
			float invStep = sdfInvStep;
			int32 strideY = sdfStrideY;
			int32 strideZ = sdfStrideZ;

			for (int32 t = 0; t < triCount; t++)
			{
				const MeshTriangle& tri = tris[t];
				float loX = min(tri.a.x, min(tri.b.x, tri.c.x)) - band;
				float loY = min(tri.a.y, min(tri.b.y, tri.c.y)) - band;
				float loZ = min(tri.a.z, min(tri.b.z, tri.c.z)) - band;
				float hiX = max(tri.a.x, max(tri.b.x, tri.c.x)) + band;
				float hiY = max(tri.a.y, max(tri.b.y, tri.c.y)) + band;
				float hiZ = max(tri.a.z, max(tri.b.z, tri.c.z)) + band;

				int32 x0 = max(0, (int32)floorf((loX - ox) * invStep));
				int32 x1 = min(nx - 1, (int32)ceilf((hiX - ox) * invStep));
				int32 y0 = max(0, (int32)floorf((loY - oy) * invStep));
				int32 y1 = min(ny - 1, (int32)ceilf((hiY - oy) * invStep));
				int32 z0 = max(0, (int32)floorf((loZ - oz) * invStep));
				int32 z1 = min(nz - 1, (int32)ceilf((hiZ - oz) * invStep));

				float maxSphere = band + tri.radius;
				float maxSphereSq = maxSphere * maxSphere;
				float stepNx = tri.normal.x * step;

				for (int32 iz = z0; iz <= z1; iz++)
				{
					float vz = oz + (float)iz * step;
					float dz = vz - tri.centre.z;
					float dzSq = dz * dz;
					if (dzSq >= maxSphereSq) continue;
					float pdZ = (vz - tri.a.z) * tri.normal.z;
					int32 zBase = iz * strideZ;

					for (int32 iy = y0; iy <= y1; iy++)
					{
						float vy = oy + (float)iy * step;
						float dy = vy - tri.centre.y;
						float dyzSq = dy * dy + dzSq;
						if (dyzSq >= maxSphereSq) continue;
						float pdYZ = (vy - tri.a.y) * tri.normal.y + pdZ;
						int32 rowBase = zBase + iy * strideY;

						float vx0 = ox + (float)x0 * step;
						float pd = (vx0 - tri.a.x) * tri.normal.x + pdYZ;
						for (int32 ix = x0; ix <= x1; ix++, pd += stepNx)
						{
							int32 idx = rowBase + ix;
							float curBestSq = bestSqPtr[idx];
							if (pd * pd >= curBestSq) continue;
							float vx = ox + (float)ix * step;
							float dx = vx - tri.centre.x;
							if (dx * dx + dyzSq >= maxSphereSq) continue;

							Vec3 vPos{ vx, vy, vz };
							Vec3 w{ 0, 0, 0 };
							Vec3 cp = GetClosestPointOnTriangle(vPos, tri.a, tri.b, tri.c, OUT w);
							float dSq = LengthSq(vPos - cp);
							if (dSq < curBestSq)
							{
								bestSqPtr[idx] = dSq;
								bestTriPtr[idx] = t;
							}
						}
					}
				}
			}

			sdf.assign(voxelCount, SDF_UNPOPULATED);
			float* sdfPtr = sdf.data();
			for (int32 iz = 0; iz < nz; iz++)
			{
				float vz = oz + (float)iz * step;
				int32 zBase = iz * strideZ;
				for (int32 iy = 0; iy < ny; iy++)
				{
					float vy = oy + (float)iy * step;
					int32 rowBase = zBase + iy * strideY;
					for (int32 ix = 0; ix < nx; ix++)
					{
						int32 idx = rowBase + ix;
						int32 triIdx = bestTriPtr[idx];
						if (triIdx < 0) continue;
						Vec3 vPos{ ox + (float)ix * step, vy, vz };
						sdfPtr[idx] = Evaluate(triIdx, vPos).distance;
					}
				}
			}

			hasSdf = true;
		}

		// Samples the narrow-band SDF at q. Returns true only when q is in contact (-depth <= dist < reach), writing the signed distance and unit outward normal from the trilinear gradient
		bool SampleSdf(cr_vec3 q, float reach, float depth, OUT float& outDist, OUT Vec3& outNormal) const
		{
			float gx = (q.x - sdfOrigin.x) * sdfInvStep;
			float gy = (q.y - sdfOrigin.y) * sdfInvStep;
			float gz = (q.z - sdfOrigin.z) * sdfInvStep;
			if (!(gx >= 0.0f && gy >= 0.0f && gz >= 0.0f && gx < (float)(sdfNx - 1) && gy < (float)(sdfNy - 1) && gz < (float)(sdfNz - 1)))
			{
				return false;
			}

			int32 ix = (int32)gx;
			int32 iy = (int32)gy;
			int32 iz = (int32)gz;
			float fx = gx - (float)ix;
			float fy = gy - (float)iy;
			float fz = gz - (float)iz;

			const float* row00 = sdf.data() + iz * sdfStrideZ + iy * sdfStrideY + ix;
			const float* row10 = row00 + sdfStrideY;
			const float* row01 = row00 + sdfStrideZ;
			const float* row11 = row01 + sdfStrideY;

			float c000 = row00[0];
			float c100 = row00[1];
			float c010 = row10[0];
			float c110 = row10[1];
			float c001 = row01[0];
			float c101 = row01[1];
			float c011 = row11[0];
			float c111 = row11[1];

			float limit = sdfValidLimit;
			if (c000 > limit || c100 > limit || c010 > limit || c110 > limit || c001 > limit || c101 > limit || c011 > limit || c111 > limit)
			{
				return false;
			}

			float d00 = c000 + (c100 - c000) * fx;
			float d10 = c010 + (c110 - c010) * fx;
			float d01 = c001 + (c101 - c001) * fx;
			float d11 = c011 + (c111 - c011) * fx;
			float d0 = d00 + (d10 - d00) * fy;
			float d1 = d01 + (d11 - d01) * fy;
			float dist = d0 + (d1 - d0) * fz;
			if (dist >= reach || dist < -depth) return false;

			float oneMinusFy = 1.0f - fy;
			float oneMinusFz = 1.0f - fz;
			float gradX = ((c100 - c000) * oneMinusFy + (c110 - c010) * fy) * oneMinusFz + ((c101 - c001) * oneMinusFy + (c111 - c011) * fy) * fz;
			float gradY = (d10 - d00) * oneMinusFz + (d11 - d01) * fz;
			float gradZ = d1 - d0;
			Vec3 grad{ gradX, gradY, gradZ };
			float lenSq = LengthSq(grad);
			if (lenSq < 1.0e-12f) return false;

			outDist = dist;
			outNormal = grad * (1.0f / sqrtf(lenSq));
			return true;
		}

		void SolveParticleFromCandidates(PhysicsParticle& p, const int32* nearest, float mu, OUT bool& pushed)
		{
			constexpr int32 K = PARTICLE_MESH_CANDIDATES;
			pushed = false;
			if (nearest[0] < 0) return;
			float reach = Reach(p);

			// The nearest of the remembered triangles says whether the particle is outside or under the surface
			MeshContact best;
			best.distance = FLT_MAX;
			int32 bestK = -1;
			float distances[K];
			for (int32 k = 0; k < K; k++) distances[k] = FLT_MAX;
			for (int32 k = 0; k < K && nearest[k] >= 0; k++)
			{
				MeshContact c = Evaluate(nearest[k], p.position);
				distances[k] = fabsf(c.distance);
				if (fabsf(c.distance) < fabsf(best.distance))
				{
					best = c;
					bestK = k;
				}
			}
			if (bestK < 0) return;

			Vec3 start = p.position;
			if (best.distance < 0)
			{
				if (-best.distance > settings.insideDepth) return; // Too deep to trust: the capsules inside the mesh have it
				PushParticle(p, best.faceNormal, reach - best.distance, mu);
				pushed = true;
			}
			else if (best.distance < reach)
			{
				PushParticle(p, OutwardOf(best, p.position), reach - best.distance, mu);
				pushed = true;
			}

			// In a crease the push from one triangle can take it into the reach of another: those it is outside of push it too
			for (int32 k = 0; k < K && nearest[k] >= 0; k++)
			{
				if (k == bestK) continue;
				if (distances[k] - Length(p.position - start) >= reach) continue; // Too far before the push to be in reach after it
				MeshContact c = Evaluate(nearest[k], p.position);
				if (c.distance >= 0 && c.distance < reach)
				{
					PushParticle(p, OutwardOf(c, p.position), reach - c.distance, mu);
					pushed = true;
				}
			}
		}

	public:
		void Free() override
		{
			delete this;
		}

		void Clear() override
		{
			triangles.clear();
			cornerNormals.clear();
			table.clear();
			entries.clear();
			stamps.clear();
			candidates.clear();
			ClearSdf();
			candidateParticles = 0;
			cellsUsed = 0;
			lastContacts = 0;
		}

		bool IsEmpty() const override
		{
			return triangles.empty();
		}

		bool GetSdfView(OUT ParticleMeshSdfView& view) const override
		{
			view = ParticleMeshSdfView();
			if (!hasSdf || sdf.empty() || sdfNx < 2 || sdfNy < 2 || sdfNz < 2) return false;
			view.voxels = sdf.data();
			view.origin = sdfOrigin;
			view.step = sdfStep;
			view.invStep = sdfInvStep;
			view.band = sdfBand;
			view.validLimit = sdfValidLimit;
			view.maxQuery = sdfMaxQuery;
			view.clearance = settings.clearance;
			view.insideDepth = settings.insideDepth;
			view.nx = sdfNx;
			view.ny = sdfNy;
			view.nz = sdfNz;
			return true;
		}

		bool GetSdfMeta(OUT ParticleMeshSdfView& meta) const override
		{
			meta = ParticleMeshSdfView();
			if (!hasSdfMeta || sdfNx < 2 || sdfNy < 2 || sdfNz < 2) return false;
			meta.voxels = hasSdf && !sdf.empty() ? sdf.data() : nullptr;
			meta.origin = sdfOrigin;
			meta.step = sdfStep;
			meta.invStep = sdfInvStep;
			meta.band = sdfBand;
			meta.validLimit = sdfValidLimit;
			meta.maxQuery = sdfMaxQuery;
			meta.clearance = settings.clearance;
			meta.insideDepth = settings.insideDepth;
			meta.nx = sdfNx;
			meta.ny = sdfNy;
			meta.nz = sdfNz;
			return true;
		}

		int32 CopySdfTriangles(OUT ParticleMeshSdfTriangle* dst, int32 maxCount) const override
		{
			int32 triCount = (int32)triangles.size();
			if (!dst || maxCount <= 0) return triCount;
			int32 count = min(triCount, maxCount);
			const MeshTriangle* src = triangles.data();
			const Vec3* cNorms = cornerNormals.data();
			for (int32 i = 0; i < count; i++)
			{
				const MeshTriangle& tri = src[i];
				ParticleMeshSdfTriangle& out = dst[i];
				out.a = tri.a; out.radius = tri.radius;
				out.b = tri.b; out.pad0 = 0.0f;
				out.c = tri.c; out.pad1 = 0.0f;
				out.faceNormal = tri.normal; out.pad2 = 0.0f;
				out.centre = tri.centre; out.pad3 = 0.0f;
				out.n0 = cNorms[tri.corners[0]]; out.pad4 = 0.0f;
				out.n1 = cNorms[tri.corners[1]]; out.pad5 = 0.0f;
				out.n2 = cNorms[tri.corners[2]]; out.pad6 = 0.0f;
			}
			return count;
		}

		void SetMesh(const Vec3* vertices, int32 vertexCount, const IndexTriangle* source, int32 triangleCount, const ParticleMeshSettings& s) override
		{
			Clear();
			settings = s;
			settings.insideDepth = max(0.0f, settings.insideDepth);
			if (!vertices || !source || vertexCount < 3 || triangleCount <= 0) return;

			// The valid triangles, those with indices in range and some area
			std::vector<IndexTriangle> valid;
			valid.reserve((size_t)triangleCount);
			for (int32 i = 0; i < triangleCount; i++)
			{
				auto& t = source[i];
				if (t.a < 0 || t.b < 0 || t.c < 0 || t.a >= vertexCount || t.b >= vertexCount || t.c >= vertexCount) continue;
				if (LengthSq(Cross(vertices[t.b] - vertices[t.a], vertices[t.c] - vertices[t.a])) < 1.0e-20f) continue;
				valid.push_back(t);
			}
			if (valid.empty()) return;

			// Turned so the normals face out: the volume the triangles enclose, about their centre, is positive if they run anticlockwise seen from outside
			Vec3 centre{ 0, 0, 0 };
			for (auto& t : valid) centre = centre + (vertices[t.a] + vertices[t.b] + vertices[t.c]) * (1.0f / 3.0f);
			centre = centre * (1.0f / (float)valid.size());
			double volume = 0;
			for (auto& t : valid)
			{
				Vec3 a = vertices[t.a] - centre;
				volume += (double)Dot(a, Cross(vertices[t.b] - vertices[t.a], vertices[t.c] - vertices[t.a]));
			}
			bool flip = volume < 0;

			// Welded corners using a flat open-addressed power-of-2 hash table (avoids std::unordered_map node allocations in Debug)
			std::vector<int32> welded((size_t)vertexCount, -1);
			int32* weldedPtr = welded.data();
			struct WeldSlot { uint64 key; int32 id; };
			size_t weldCap = 16;
			while (weldCap < (size_t)vertexCount * 2) weldCap <<= 1;
			std::vector<WeldSlot> weldTable(weldCap, WeldSlot{ 0, -1 });
			WeldSlot* weldSlots = weldTable.data();
			uint64 weldMask = (uint64)(weldCap - 1);
			int32 weldedCount = 0;
			float weld = settings.weldDistance > 0 ? settings.weldDistance : 1.0e-4f;
			float inverseWeld = 1.0f / weld;
			auto weldOf = [&](int32 v) -> int32
			{
				if (weldedPtr[v] >= 0) return weldedPtr[v];
				const Vec3& p = vertices[v];
				uint64 key = CellKey((int32)floorf(p.x * inverseWeld + 0.5f), (int32)floorf(p.y * inverseWeld + 0.5f), (int32)floorf(p.z * inverseWeld + 0.5f));
				uint64 slot = HashKey(key) & weldMask;
				int32 id = 0;
				for (;;)
				{
					WeldSlot& entry = weldSlots[slot];
					if (entry.id < 0)
					{
						id = weldedCount++;
						entry.key = key;
						entry.id = id;
						break;
					}
					if (entry.key == key)
					{
						id = entry.id;
						break;
					}
					slot = (slot + 1) & weldMask;
				}
				weldedPtr[v] = id;
				return id;
			};

			const IndexTriangle* validPtr = valid.data();
			int32 validCount = (int32)valid.size();
			triangles.reserve((size_t)validCount);
			float cullMinX = settings.cullMin.x - settings.cullMargin;
			float cullMinY = settings.cullMin.y - settings.cullMargin;
			float cullMinZ = settings.cullMin.z - settings.cullMargin;
			float cullMaxX = settings.cullMax.x + settings.cullMargin;
			float cullMaxY = settings.cullMax.y + settings.cullMargin;
			float cullMaxZ = settings.cullMax.z + settings.cullMargin;
			for (int32 vi = 0; vi < validCount; vi++)
			{
				const IndexTriangle& t = validPtr[vi];
				int32 ib = flip ? t.c : t.b;
				int32 ic = flip ? t.b : t.c;
				const Vec3& a = vertices[t.a];
				const Vec3& b = vertices[ib];
				const Vec3& c = vertices[ic];
				if (settings.isCulled)
				{
					if (max(a.x, max(b.x, c.x)) < cullMinX || min(a.x, min(b.x, c.x)) > cullMaxX) continue;
					if (max(a.y, max(b.y, c.y)) < cullMinY || min(a.y, min(b.y, c.y)) > cullMaxY) continue;
					if (max(a.z, max(b.z, c.z)) < cullMinZ || min(a.z, min(b.z, c.z)) > cullMaxZ) continue;
				}

				MeshTriangle tri;
				tri.a = a;
				tri.b = b;
				tri.c = c;
				tri.normal = NormalizeOr(Cross(b - a, c - a), Vec3{ 0, 0, 1 }, 1.0e-12f);
				tri.centre = (a + b + c) * (1.0f / 3.0f);
				tri.radius = sqrtf(max(LengthSq(a - tri.centre), max(LengthSq(b - tri.centre), LengthSq(c - tri.centre))));
				tri.corners[0] = weldOf(t.a);
				tri.corners[1] = weldOf(ib);
				tri.corners[2] = weldOf(ic);
				triangles.push_back(tri);
			}

			// The normal of each corner, the area weighted mean of those of its triangles
			cornerNormals.assign((size_t)weldedCount, Vec3{ 0, 0, 0 });
			Vec3* normPtr = cornerNormals.data();
			const MeshTriangle* triPtr = triangles.data();
			int32 keptCount = (int32)triangles.size();
			for (int32 ti = 0; ti < keptCount; ti++)
			{
				const MeshTriangle& tri = triPtr[ti];
				Vec3 areaNormal = Cross(tri.b - tri.a, tri.c - tri.a);
				normPtr[tri.corners[0]] = normPtr[tri.corners[0]] + areaNormal;
				normPtr[tri.corners[1]] = normPtr[tri.corners[1]] + areaNormal;
				normPtr[tri.corners[2]] = normPtr[tri.corners[2]] + areaNormal;
			}
			for (int32 ni = 0; ni < weldedCount; ni++) normPtr[ni] = NormalizeOr(normPtr[ni], Vec3{ 0, 0, 1 }, 1.0e-12f);

			stamps.assign((size_t)keptCount, 0);
			stamp = 0;
			float meanEdge = BuildGrid(settings.cellSize);
			ComputeSdfMeta(meanEdge);
			if (settings.buildSdf) BuildSdf();
		}

		void GetStats(ParticleMeshStats& stats) const override
		{
			stats = ParticleMeshStats();
			stats.vertices = (int32)cornerNormals.size();
			stats.triangles = (int32)triangles.size();
			stats.cells = cellsUsed;
			stats.cellEntries = (int32)entries.size();
			stats.cellSize = triangles.empty() ? 0.0f : cellSize;
			stats.contacts = lastContacts;
		}

		void SetContactMargin(float newMargin) override
		{
			margin = max(0.0f, newMargin);
		}

		void FindContacts(const PhysicsParticle* particles, int32 count) override
		{
			constexpr int32 K = PARTICLE_MESH_CANDIDATES;
			candidateParticles = 0;
			if (triangles.empty() || !particles || count <= 0) return;

			// When the narrow-band SDF covers every particle's query radius, Solve samples the SDF directly in O(1) without per-step candidate lists
			if (hasSdf)
			{
				if (settings.clearance > 0 && max(settings.clearance, settings.insideDepth) <= sdfMaxQuery) return;
				bool allCovered = true;
				for (int32 i = 0; i < count; i++)
				{
					if (particles[i].inverseMass <= 0) continue;
					if (max(Reach(particles[i]), settings.insideDepth) > sdfMaxQuery)
					{
						allCovered = false;
						break;
					}
				}
				if (allCovered) return;
			}

			candidates.assign((size_t)count * K, -1);
			candidateParticles = count;

			for (int32 i = 0; i < count; i++)
			{
				auto& p = particles[i];
				if (p.inverseMass <= 0) continue;
				float r = max(Reach(p), settings.insideDepth) + margin;
				int32* nearest = &candidates[(size_t)i * K];
				float distances[K];
				for (int32 k = 0; k < K; k++) distances[k] = FLT_MAX;

				ForEachTriangleNear(p.position, r, [&](int32 t)
				{
					float d = fabsf(Evaluate(t, p.position).distance);
					if (d > r || d >= distances[K - 1]) return;
					int32 k = K - 1;
					while (k > 0 && distances[k - 1] > d)
					{
						distances[k] = distances[k - 1];
						nearest[k] = nearest[k - 1];
						k--;
					}
					distances[k] = d;
					nearest[k] = t;
				});
			}
		}

		void Solve(PhysicsParticle* particles, int32 count, float friction) override
		{
			constexpr int32 K = PARTICLE_MESH_CANDIDATES;
			lastContacts = 0;
			if (triangles.empty() || !particles || count <= 0) return;
			float mu = max(0.0f, friction);

			if (hasSdf)
			{
				for (int32 i = 0; i < count; i++)
				{
					auto& p = particles[i];
					if (p.inverseMass <= 0) continue;
					float reach = Reach(p);
					if (max(reach, settings.insideDepth) <= sdfMaxQuery)
					{
						float dist = 0;
						Vec3 n{ 0, 0, 1 };
						if (!SampleSdf(p.position, reach, settings.insideDepth, OUT dist, OUT n)) continue;
						PushParticle(p, n, reach - dist, mu);
						lastContacts++;
					}
					else if (i < candidateParticles)
					{
						bool pushed = false;
						SolveParticleFromCandidates(p, &candidates[(size_t)i * K], mu, OUT pushed);
						if (pushed) lastContacts++;
					}
				}
				return;
			}

			int32 n = min(count, candidateParticles);
			for (int32 i = 0; i < n; i++)
			{
				auto& p = particles[i];
				if (p.inverseMass <= 0) continue;
				bool pushed = false;
				SolveParticleFromCandidates(p, &candidates[(size_t)i * K], mu, OUT pushed);
				if (pushed) lastContacts++;
			}
		}


		// The triangle of the mesh whose surface is nearest the point q, of those within r of it, and its contact. False if none is within r
		bool NearestAt(cr_vec3 q, float r, OUT MeshContact& best)
		{
			best.distance = FLT_MAX;
			bool found = false;
			ForEachTriangleNear(q, r, [&](int32 t)
			{
				MeshContact c = Evaluate(t, q);
				if (fabsf(c.distance) <= r && fabsf(c.distance) < fabsf(best.distance))
				{
					best = c;
					found = true;
				}
			});
			return found;
		}

		// The middle of k particles of a cloth, ids into particles: k 2, the middle of an edge, or k 3, the centroid of a triangle. If the middle is within reach outside the mesh, or
		// under it by no more than depth, the free particles are moved out along the outward normal, shared by their inverse masses, until the middle is reach off the surface. A move of
		// the middle is shared so that each free particle moves k times its share. Projected, the previous positions move with them, so no speed changes, else the middle keeps none of its
		// speed into or out of the surface and loses sliding to friction, as PushParticle. Returns true if it moved them
		bool SolveMiddle(PhysicsParticle* particles, const int32* ids, int32 k, float depth, bool isProjected, float mu)
		{
			Vec3 middle{ 0, 0, 0 };
			Vec3 middleStep{ 0, 0, 0 };
			float sumW = 0;
			for (int32 j = 0; j < k; j++)
			{
				const PhysicsParticle& p = particles[ids[j]];
				middle = middle + p.position;
				middleStep = middleStep + (p.position - p.previous);
				sumW += max(0.0f, p.inverseMass);
			}
			if (sumW <= 0) return false;
			float inverseK = 1.0f / (float)k;
			middle = middle * inverseK;
			middleStep = middleStep * inverseK;

			float reach = settings.clearance > 0 ? settings.clearance : particles[ids[0]].radius;
			Vec3 n{ 0, 0, 1 };
			float dist = 0;
			if (!isProjected && hasSdf && max(reach, depth) <= sdfMaxQuery)
			{
				if (!SampleSdf(middle, reach, depth, OUT dist, OUT n)) return false;
			}
			else
			{
				MeshContact best;
				if (!NearestAt(middle, max(reach, depth), OUT best)) return false;
				if (best.distance >= reach || best.distance < -depth) return false;
				dist = best.distance;
				n = best.distance < 0 ? best.faceNormal : OutwardOf(best, middle);
			}
			float push = reach - dist;

			// The step of the middle after the move, less its normal part and the sliding lost to friction, is the step it keeps
			Vec3 keptStep{ 0, 0, 0 };
			if (!isProjected)
			{
				float speedIn = max(0.0f, -Dot(middleStep, n));
				Vec3 movedStep = middleStep + n * push;
				Vec3 slide = movedStep - n * Dot(movedStep, n);
				float sliding = Length(slide);
				float grip = mu * (push + speedIn);
				keptStep = slide * (sliding > grip ? (sliding - grip) / sliding : 0.0f);
			}

			for (int32 j = 0; j < k; j++)
			{
				PhysicsParticle& p = particles[ids[j]];
				if (p.inverseMass <= 0) continue;
				float share = (float)k * p.inverseMass / sumW;
				Vec3 move = n * (push * share);
				p.position = p.position + move;
				if (isProjected)
				{
					p.previous = p.previous + move;
				}
				else
				{
					// The previous position moves by the particle's share of the move of the middle's previous position, push n + middleStep - keptStep, so the middle's step becomes keptStep
					p.previous = p.previous + (move + (middleStep - keptStep) * share);
				}
			}
			return true;
		}

		int32 SolveChordList(PhysicsParticle* particles, int32 count, const int32* edges, int32 edgeCount, const ParticleTriangle* clothTriangles, int32 clothTriangleCount, float depth, bool isProjected, float mu)
		{
			int32 moved = 0;
			if (triangles.empty() || !particles || count <= 0) return 0;
			int32 ids[3] = { -1, -1, -1 };
			if (edges)
			{
				for (int32 e = 0; e < edgeCount; e++)
				{
					ids[0] = edges[2 * e];
					ids[1] = edges[2 * e + 1];
					if (ids[0] < 0 || ids[1] < 0 || ids[0] >= count || ids[1] >= count || ids[0] == ids[1]) continue;
					if (SolveMiddle(particles, ids, 2, depth, isProjected, mu)) moved++;
				}
			}
			if (clothTriangles)
			{
				for (int32 t = 0; t < clothTriangleCount; t++)
				{
					ids[0] = clothTriangles[t].a;
					ids[1] = clothTriangles[t].b;
					ids[2] = clothTriangles[t].c;
					bool bad = false;
					for (int32 j = 0; j < 3; j++)
					{
						if (ids[j] < 0 || ids[j] >= count) bad = true;
					}
					if (bad || ids[0] == ids[1] || ids[1] == ids[2] || ids[0] == ids[2]) continue;
					if (SolveMiddle(particles, ids, 3, depth, isProjected, mu)) moved++;
				}
			}
			return moved;
		}

		void SolveChords(PhysicsParticle* particles, int32 count, const int32* edges, int32 edgeCount, const ParticleTriangle* clothTriangles, int32 clothTriangleCount, float friction) override
		{
			lastContacts = SolveChordList(particles, count, edges, edgeCount, clothTriangles, clothTriangleCount, settings.insideDepth, false, max(0.0f, friction));
		}

		int32 ProjectOutChords(PhysicsParticle* particles, int32 count, const int32* edges, int32 edgeCount, const ParticleTriangle* clothTriangles, int32 clothTriangleCount, float searchDepth) override
		{
			lastContacts = SolveChordList(particles, count, edges, edgeCount, clothTriangles, clothTriangleCount, max(0.0f, searchDepth), true, 0.0f);
			return lastContacts;
		}

		int32 ProjectOut(PhysicsParticle* particles, int32 count, float searchDepth) override
		{
			lastContacts = 0;
			if (triangles.empty() || !particles) return 0;
			for (int32 i = 0; i < count; i++)
			{
				auto& p = particles[i];
				if (p.inverseMass <= 0) continue;
				float reach = Reach(p);
				float r = max(reach, searchDepth);

				MeshContact best;
				best.distance = FLT_MAX;
				bool found = false;
				ForEachTriangleNear(p.position, r, [&](int32 t)
				{
					MeshContact c = Evaluate(t, p.position);
					if (fabsf(c.distance) <= r && fabsf(c.distance) < fabsf(best.distance))
					{
						best = c;
						found = true;
					}
				});

				if (!found || best.distance >= reach) continue;
				Vec3 out = best.distance < 0 ? best.faceNormal : OutwardOf(best, p.position);
				p.position = best.point + out * reach;
				p.previous = p.position;
				lastContacts++;
			}
			return lastContacts;
		}
	};
}

namespace Rococo::Maths::Physics
{
	IParticleMeshColliderSupervisor* CreateParticleMeshCollider()
	{
		return new ParticleMeshCollider();
	}
}
