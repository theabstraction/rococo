#include <rococo.mplat.h>
#include <vector>
#include <algorithm>
#include <float.h>
#include <rococo.maths.h>
#include <rococo.renderer.types.h>

using namespace Rococo;
using namespace Rococo::Graphics;

#include "rococo.rings.inl"

namespace
{
	class RimTesselator final : public IRimTesselatorSupervisor
	{
		std::vector<Vec2> perimeter;
		std::vector<Triangle2d> topFaces;
		std::vector<Vec2> temp;
		Matrix4x4 transform = Matrix4x4::Identity();
		bool isOriented = false;

		// The flags of AddPointEx, one for each element of the perimeter (so the closing duplicate too, which copies the first)
		enum : uint8 { POINT_SMOOTH = 1, POINT_SKIP_EDGE_TO_NEXT = 2 };
		std::vector<uint8> pointFlags;

		// The holes (BeginHole, CloseHole): their points and flags one after another, each hole without a closing duplicate, and where each closed hole ends
		std::vector<Vec2> holePoints;
		std::vector<uint8> holeFlags;
		std::vector<size_t> holeEnds;
		bool isHoleOpen = false;

		// The settings of Extrude (ResetExtrusion restores them)
		MaterialVertexData material = {};
		float uvScale = 1.0f;
		Vec2 uvOrigin = { 0, 0 };
		bool normalsOutwards = true;
		bool crossAlongNormals = false;
		float maxSmoothTurnDegrees = 0;
		bool perimeterUVs = false;
		float perimeterUVScale = 1.0f;
		bool perimeterRestartsAtEachEdge = false;
		bool perimeterAlongIsV = false;

		// The output of the last Extrude
		std::vector<VertexTriangle> extruded;
		int32 droppedTriangles = 0;
		float capArea = 0;
	public:
		void Free() override
		{
			delete this;
		}

		// Adds a point to the open hole, if there is one, else to the perimeter
		void PushPoint(const Vec2& p, uint8 flags)
		{
			if (isHoleOpen)
			{
				holePoints.push_back(p);
				holeFlags.push_back(flags);
				return;
			}

			perimeter.push_back(p);
			pointFlags.push_back(flags);
			if (isOriented) isOriented = false;
		}

		void AddPoint(const Vec2& p) override
		{
			PushPoint(p, 0);
		}

		void AddPointXY(float x, float y) override
		{
			PushPoint({ x, y }, 0);
		}

		void AddPointEx(const Vec2& p, boolean32 isSmooth, boolean32 skipEdgeToNext) override
		{
			uint8 flags = 0;
			if (isSmooth) flags |= POINT_SMOOTH;
			if (skipEdgeToNext) flags |= POINT_SKIP_EDGE_TO_NEXT;
			PushPoint(p, flags);
		}

		[[nodiscard]] size_t HoleStart(size_t hole) const
		{
			return hole == 0 ? 0 : holeEnds[hole - 1];
		}

		void BeginHole() override
		{
			if (isHoleOpen)
			{
				Throw(0, "RimTesselator::BeginHole - a hole is open already. Use CloseHole");
			}

			if (perimeter.size() < 4 || perimeter[0] != perimeter.back())
			{
				Throw(0, "RimTesselator::BeginHole - the perimeter is not a closed loop. Use CloseLoop before the holes");
			}

			isHoleOpen = true;
		}

		void CloseHole() override
		{
			if (!isHoleOpen)
			{
				Throw(0, "RimTesselator::CloseHole - no hole is open. Use BeginHole");
			}

			size_t start = HoleStart(holeEnds.size());
			size_t count = holePoints.size() - start;
			if (count < 3)
			{
				Throw(0, "RimTesselator::CloseHole - need at least 3 points in the hole");
			}

			if (holePoints[start] == holePoints.back())
			{
				Throw(0, "RimTesselator::CloseHole - the final point of the hole matches its first. The hole closes itself");
			}

			holeEnds.push_back(holePoints.size());
			isHoleOpen = false;
		}

		void CloseLoop() override
		{
			if (perimeter.size() < 3)
			{
				Throw(0, "RimTesselator::CloseLoop need at least 3 vertices in the perimeter to close the loop");
			}

			if (perimeter[0] == perimeter.back())
			{
				Throw(0, "RimTesselator::CloseLoop - the final vertex matches the first vertex already");
			}

			perimeter.push_back(perimeter[0]);
			pointFlags.push_back(pointFlags[0]);
		}

		void MakeElipse(int32 numberOfSides, float sx, float sy) override
		{
			Clear();

			if (numberOfSides < 3 || numberOfSides > 1440)
			{
				Throw(0, "RimTesselator::MakeElipse(%d, ...), numberOfSides domain [3,1440]", numberOfSides);
			}

			float round = 360_degrees;
			float segment = round / numberOfSides;

			for (int32 i = 0; i < numberOfSides; ++i)
			{
				Degrees theta{ i * segment };
				float x = sx * Sin(theta);
				float y = sy * Cos(theta);
				perimeter.push_back({ x,y });
				pointFlags.push_back(0);
			}

			perimeter.push_back(perimeter[0]);
			pointFlags.push_back(0);
		}

		void Clear() override
		{
			perimeter.clear();
			pointFlags.clear();
			topFaces.clear();
			holePoints.clear();
			holeFlags.clear();
			holeEnds.clear();
			isHoleOpen = false;
			isOriented = false;
			// The transform is deliberately kept. Scripts set it once and then Clear or MakeElipse (which calls Clear) per rim
		}

		void Scale(float sx, float sy) override
		{
			for (auto& p : perimeter)
			{
				p.x *= sx;
				p.y *= sy;
			}

			for (auto& p : holePoints)
			{
				p.x *= sx;
				p.y *= sy;
			}
		}

		int32 PerimeterVertices() override
		{
			return (int32) perimeter.size();
		}

		// Reverses the perimeter as std::reverse does, with its flags: a point's smooth flag goes with it, and the skip flag of each edge goes to the point that now starts that edge
		void ReverseLoop()
		{
			std::reverse(perimeter.begin(), perimeter.end());
			std::reverse(pointFlags.begin(), pointFlags.end());

			size_t n = perimeter.size();
			if (n < 2) return;

			bool isClosed = perimeter[0] == perimeter[n - 1];
			if (isClosed) n--;

			uint8 firstSkip = pointFlags[0] & POINT_SKIP_EDGE_TO_NEXT;
			for (size_t i = 0; i < n; ++i)
			{
				uint8 nextSkip = (i + 1 < n) ? (pointFlags[i + 1] & POINT_SKIP_EDGE_TO_NEXT) : firstSkip;
				pointFlags[i] = (uint8)((pointFlags[i] & ~POINT_SKIP_EDGE_TO_NEXT) | nextSkip);
			}

			if (isClosed) pointFlags[n] = pointFlags[0];
		}

		void Orientate()
		{
			if (!isOriented)
			{
				auto r = Ring<Vec2>(&perimeter[0], perimeter.size());
				if (!IsClockwiseSequential(r))
				{
					ReverseLoop();
				}

				isOriented = true;
			}
		}

		void GetRimQuad(float z0, float z1, int32 index, Quad& quad) override
		{
			if (index < 0) Throw(0, "RimTesselator::GetRimQuad(%d, ...) bad index", index);
			if (perimeter.empty()) Throw(0, "RimTesselator::GetRimQuad - perimeter empty");
			if (!isOriented) Orientate();

			int32 first = index % (int32)perimeter.size();
			int32 next = (index + 1) % (int32)perimeter.size();

			auto p = perimeter[first];
			auto q = perimeter[next];

			Quad raw;

			raw.a = { p.x, p.y, z1 };
			raw.b = { p.x, p.y, z0 };
			raw.c = { q.x, q.y, z0 };
			raw.d = { q.x, q.y, z1 };

			TransformPositions(&raw.a, 4, transform, &quad.a);
		}

		void GetRimVertex(int32 index, Vec2& p) override
		{
			if (index < 0) Throw(0, "RimTesselator::GetRimVertex(%d, ...) bad index", index);
			if (perimeter.empty()) Throw(0, "RimTesselator::GetRimVertex - perimeter empty");
			if (!isOriented) Orientate();
			p = perimeter[index % (int32) perimeter.size()];
		}

		void ClearFaces() override
		{
			topFaces.clear();
		}

		int32 TesselateUniform() override
		{
			if (!topFaces.empty()) Throw(0, "The Rim is currently tesselated. Use Clear or ClearFaces to delete current faces");
			if (perimeter.empty()) Throw(0, "RimTesselator::TesselateUniform - perimeter empty");
			if (!isOriented) Orientate();

			if (perimeter[0] != perimeter.back())
			{
				Throw(0, "RimTesselator::TesselateUniform - perimeter is not a closed loop");
			}

			temp.clear();
			for (auto& p : perimeter)
			{
				temp.push_back(p);
			}

			RingManipulator<Vec2> ring(&temp[0], temp.size() - 1);

			struct : I2dMeshBuilder
			{
				RimTesselator* This;
				virtual void Append(const Triangle2d& t)
				{
					This->topFaces.push_back(t);
				}
			} builder;
			builder.This = this;
			TesselateByEarClip(builder, ring);

			return (int32) topFaces.size();
		}

		void GetBottomTriangle(int32 index, Triangle& pos, OUT Triangle2d& uv, float z) override
		{
			if (index < 0 || index >= (int32) topFaces.size())
			{
				Throw(0, "RimTesselator::GetBottomTriangle -> Index %d out of bounds. Domain: 0 <= index < %d)", index, (int32)topFaces.size());
			}

			Triangle raw;

			auto& t = topFaces[index];
			raw.B = { t.A.x, t.A.y, z };
			raw.A = { t.B.x, t.B.y, z };
			raw.C = { t.C.x, t.C.y, z };

			TransformPositions(&raw.A, 3, transform, &pos.A);

			uv.B = t.A;
			uv.A = t.B;
			uv.C = t.C;
		}

		void GetTopTriangle(int32 index, Triangle& pos, OUT Triangle2d& uv, float z) override
		{
			if (index < 0 || index >= (int32)topFaces.size())
			{
				Throw(0, "RimTesselator::GetTopTriangle -> Index %d out of bounds. Domain: 0 <= index < %d)", index, (int32)topFaces.size());
			}

			Triangle raw;

			auto& t = topFaces[index];
			raw.A = { t.A.x, t.A.y, z };
			raw.B = { t.B.x, t.B.y, z };
			raw.C = { t.C.x, t.C.y, z };

			TransformPositions(&raw.A, 3, transform, &pos.A);

			uv.A = t.A;
			uv.B = t.B;
			uv.C = t.C;
		}

		void SetTransform(const Matrix4x4& newTransform) override
		{
			transform = newTransform;
		}

		void ResetExtrusion() override
		{
			transform = Matrix4x4::Identity();
			material = MaterialVertexData{};
			uvScale = 1.0f;
			uvOrigin = { 0, 0 };
			normalsOutwards = true;
			crossAlongNormals = false;
			maxSmoothTurnDegrees = 0;
			perimeterUVs = false;
			perimeterUVScale = 1.0f;
			perimeterRestartsAtEachEdge = false;
			perimeterAlongIsV = false;
		}

		void SetPerimeterUVs(float scale, boolean32 restartAtEachEdge, boolean32 alongIsV) override
		{
			perimeterUVs = true;
			perimeterUVScale = scale;
			perimeterRestartsAtEachEdge = restartAtEachEdge;
			perimeterAlongIsV = alongIsV;
		}

		void SetMaterial(const MaterialVertexData& mat) override
		{
			material = mat;
		}

		void SetUVMapping(float scale, const Vec2& origin) override
		{
			uvScale = scale;
			uvOrigin = origin;
		}

		void SetFacing(boolean32 outwards) override
		{
			normalsOutwards = outwards;
		}

		void SetWinding(boolean32 alongNormals) override
		{
			crossAlongNormals = alongNormals;
		}

		void SetCreaseAngle(Degrees maxTurn) override
		{
			if (maxTurn.degrees < 0 || maxTurn.degrees > 180.0f)
			{
				Throw(0, "RimTesselator::SetCreaseAngle(%g) - domain [0,180] degrees", maxTurn.degrees);
			}
			maxSmoothTurnDegrees = maxTurn.degrees;
		}

		// The number of points of the closed loop, without the closing duplicate. Throws if the loop is not closed
		[[nodiscard]] size_t ClosedLoopCount(cstr caller) const
		{
			if (perimeter.size() < 4 || perimeter[0] != perimeter.back())
			{
				Throw(0, "RimTesselator::%s - the perimeter is not a closed loop of at least 3 points. Use CloseLoop", caller);
			}
			return perimeter.size() - 1;
		}

		// Twice the signed area of the loop, positive when it goes anticlockwise in x-y
		[[nodiscard]] float SignedArea2(size_t n) const
		{
			return SignedArea2(perimeter.data(), n);
		}

		[[nodiscard]] static float SignedArea2(const Vec2* points, size_t n)
		{
			float area2 = 0;
			for (size_t i = 0; i < n; ++i)
			{
				cr_vec2 p = points[i];
				cr_vec2 q = points[(i + 1) % n];
				area2 += p.x * q.y - q.x * p.y;
			}
			return area2;
		}

		// The area of the closed loop less the areas of its holes
		float LoopArea() override
		{
			size_t n = ClosedLoopCount("LoopArea");
			float area = 0.5f * fabsf(SignedArea2(n));
			for (size_t h = 0; h < holeEnds.size(); ++h)
			{
				size_t start = HoleStart(h);
				area -= 0.5f * fabsf(SignedArea2(holePoints.data() + start, holeEnds[h] - start));
			}
			return area;
		}

		float CapArea() override
		{
			return capArea;
		}

		int32 DroppedTriangles() override
		{
			return droppedTriangles;
		}

		void GetExtrudedTriangle(int32 index, VertexTriangle& t) override
		{
			if (index < 0 || index >= (int32)extruded.size())
			{
				Throw(0, "RimTesselator::GetExtrudedTriangle -> Index %d out of bounds. Domain: 0 <= index < %d)", index, (int32)extruded.size());
			}
			t = extruded[index];
		}

		struct RimEdge
		{
			Vec2 normal;	// outward in x-y, or zero when the edge has no length
			float length;
		};

		[[nodiscard]] static Vec2 Reflect(cr_vec2 v, cr_vec2 axis)
		{
			// v mirrored about the line of the unit vector axis
			float d = 2.0f * (v.x * axis.x + v.y * axis.y);
			return { d * axis.x - v.x, d * axis.y - v.y };
		}

		[[nodiscard]] static Vec2 Unit(cr_vec2 v, cr_vec2 fallback)
		{
			float len = sqrtf(v.x * v.x + v.y * v.y);
			if (len < 1.0e-12f) return fallback;
			return { v.x / len, v.y / len };
		}

		// Adds the triangle with its vertices transformed, wound as SetWinding says, unless it has no area
		void EmitTriangle(const ObjectVertex& a, const ObjectVertex& b, const ObjectVertex& c, cr_m4x4 normalTransform)
		{
			ObjectVertex v[3] = { a, b, c };
			for (auto& x : v)
			{
				Vec3 p;
				TransformPositions(&x.position, 1, transform, &p);
				x.position = p;
				Vec3 n
				{
					normalTransform.row0.x * x.normal.x + normalTransform.row0.y * x.normal.y + normalTransform.row0.z * x.normal.z,
					normalTransform.row1.x * x.normal.x + normalTransform.row1.y * x.normal.y + normalTransform.row1.z * x.normal.z,
					normalTransform.row2.x * x.normal.x + normalTransform.row2.y * x.normal.y + normalTransform.row2.z * x.normal.z
				};
				Vec3 nn;
				x.normal = TryNormalize(n, nn) ? nn : n;
				x.material = material;
			}

			Vec3 g = Cross(v[1].position - v[0].position, v[2].position - v[0].position);
			Vec3 nSum = v[0].normal + v[1].normal + v[2].normal;
			float dot = Dot(g, nSum);
			bool isAlong = dot > 0;
			if (isAlong != crossAlongNormals)
			{
				std::swap(v[1], v[2]);
			}

			extruded.push_back({ v[0], v[1], v[2] });
		}

		[[nodiscard]] static float Cross2(cr_vec2 a, cr_vec2 b)
		{
			return a.x * b.y - a.y * b.x;
		}

		// True if p is inside the anticlockwise triangle a b c or on its edges
		[[nodiscard]] static bool IsInsideOrOn(cr_vec2 a, cr_vec2 b, cr_vec2 c, cr_vec2 p)
		{
			return Cross2(b - a, p - a) >= 0 && Cross2(c - b, p - b) >= 0 && Cross2(a - c, p - c) >= 0;
		}

		// True if the direction from the vertex at index i of the anticlockwise polygon to m is inside the polygon's angle at that vertex
		[[nodiscard]] static bool IsInWedge(const std::vector<Vec2>& poly, size_t i, cr_vec2 m)
		{
			size_t n = poly.size();
			cr_vec2 prev = poly[(i + n - 1) % n];
			cr_vec2 v = poly[i];
			cr_vec2 next = poly[(i + 1) % n];
			bool leftOfIn = Cross2(v - prev, m - prev) > 0;
			bool leftOfOut = Cross2(next - v, m - v) > 0;
			bool isConvex = Cross2(v - prev, next - v) > 0;
			return isConvex ? (leftOfIn && leftOfOut) : (leftOfIn || leftOfOut);
		}

		// Joins each hole to the anticlockwise outer polygon by a bridge, as Eberly's Triangulation by Ear Clipping does: the holes in decreasing order of their greatest x, each from its vertex M of greatest x along +x
		// to the nearest edge, then to a vertex P of the polygon that M sees. The polygon goes from P round the hole, from M back to M, then back to P, so M and P appear twice.
		// A vertex of the polygon on the bridge, between M and P, becomes P instead, so that no vertex is left on a triangle's edge (no T-junction)
		void BridgeHoles(std::vector<Vec2>& poly) const
		{
			struct HoleOrder
			{
				size_t index;
				float maxX;
			};

			std::vector<HoleOrder> order;
			for (size_t h = 0; h < holeEnds.size(); ++h)
			{
				float maxX = -FLT_MAX;
				for (size_t k = HoleStart(h); k < holeEnds[h]; ++k) maxX = std::max(maxX, holePoints[k].x);
				order.push_back({ h, maxX });
			}

			std::stable_sort(order.begin(), order.end(), [](const HoleOrder& a, const HoleOrder& b) { return a.maxX > b.maxX; });

			for (auto& o : order)
			{
				size_t start = HoleStart(o.index);
				size_t count = holeEnds[o.index] - start;

				// The hole goes clockwise
				std::vector<Vec2> hole;
				if (SignedArea2(holePoints.data() + start, count) < 0)
				{
					for (size_t k = 0; k < count; ++k) hole.push_back(holePoints[start + k]);
				}
				else
				{
					for (size_t k = count; k > 0; --k) hole.push_back(holePoints[start + k - 1]);
				}

				size_t m = 0;
				for (size_t k = 1; k < count; ++k)
				{
					if (hole[k].x > hole[m].x || (hole[k].x == hole[m].x && hole[k].y < hole[m].y)) m = k;
				}

				const Vec2 M = hole[m];

				// The nearest point I on the ray from M along +x, and the vertex P of its edge
				size_t n = poly.size();
				float bestX = FLT_MAX;
				size_t p = n;
				bool isVertexHit = false;
				Vec2 I = { 0, 0 };
				for (size_t e = 0; e < n; ++e)
				{
					cr_vec2 a = poly[e];
					cr_vec2 b = poly[(e + 1) % n];
					if (a.y == b.y)
					{
						if (a.y != M.y) continue;

						// An edge along the ray: its nearer end
						size_t ends[2] = { e, (e + 1) % n };
						for (size_t k : ends)
						{
							if (poly[k].x >= M.x && poly[k].x < bestX)
							{
								bestX = poly[k].x;
								p = k;
								isVertexHit = true;
							}
						}
						continue;
					}

					if ((a.y - M.y) * (b.y - M.y) > 0) continue;

					float t = (M.y - a.y) / (b.y - a.y);
					float x = (t <= 0) ? a.x : ((t >= 1) ? b.x : a.x + t * (b.x - a.x));
					if (x < M.x || x >= bestX) continue;

					bestX = x;
					if (t <= 0 || t >= 1)
					{
						p = (t <= 0) ? e : (e + 1) % n;
						isVertexHit = true;
					}
					else
					{
						p = (a.x > b.x) ? e : (e + 1) % n;
						isVertexHit = false;
						I = { x, M.y };
					}
				}

				if (p == n)
				{
					Throw(0, "RimTesselator::Extrude - a hole is not inside the loop (no edge of the loop to the +x of the hole's point (%g %g))", M.x, M.y);
				}

				if (!isVertexHit)
				{
					// P is seen from M unless a vertex is inside the triangle M I P. Then the one of those at the smallest angle from +x, the nearest if two are at that angle, is seen
					Vec2 tri[3] = { M, I, poly[p] };
					if (Cross2(tri[1] - tri[0], tri[2] - tri[0]) < 0) std::swap(tri[1], tri[2]);

					cr_vec2 P = poly[p];
					float bestCos = (P.x - M.x) / Length(P - M);
					float bestLen = Length(P - M);
					for (size_t k = 0; k < n; ++k)
					{
						cr_vec2 v = poly[k];
						if (v == P || v == M) continue;
						if (!IsInsideOrOn(tri[0], tri[1], tri[2], v)) continue;
						float len = Length(v - M);
						if (len == 0) continue;
						float c = (v.x - M.x) / len;
						if (c > bestCos || (c == bestCos && len < bestLen))
						{
							bestCos = c;
							bestLen = len;
							p = k;
						}
					}
				}

				// A vertex on the bridge, between M and P, would be on the edge of a triangle: the bridge goes to the nearest such vertex instead
				for (;;)
				{
					cr_vec2 P = poly[p];
					Vec2 d = P - M;
					float len2 = d.x * d.x + d.y * d.y;
					size_t nearest = n;
					float nearestT = 1.0f;
					for (size_t k = 0; k < n; ++k)
					{
						cr_vec2 v = poly[k];
						if (v == P || v == M) continue;
						Vec2 mv = v - M;
						float t = (mv.x * d.x + mv.y * d.y) / len2;
						if (t <= 0 || t >= nearestT) continue;
						float off = Cross2(d, mv);
						if (fabsf(off) > 1.0e-6f * len2) continue;
						nearest = k;
						nearestT = t;
					}

					if (nearest == n) break;
					p = nearest;
				}

				// P may be a vertex that the polygon has twice, from an earlier bridge. The bridge leaves the copy whose angle M is in
				for (size_t k = 0; k < n; ++k)
				{
					if (k != p && poly[k] == poly[p] && !IsInWedge(poly, p, M) && IsInWedge(poly, k, M))
					{
						p = k;
						break;
					}
				}

				std::vector<Vec2> merged;
				merged.reserve(n + count + 2);
				for (size_t k = 0; k <= p; ++k) merged.push_back(poly[k]);
				for (size_t k = 0; k <= count; ++k) merged.push_back(hole[(m + k) % count]);
				for (size_t k = p; k < n; ++k) merged.push_back(poly[k]);
				poly.swap(merged);
			}
		}

		// Ear clips the anticlockwise polygon, which may touch itself at the vertices that bridges duplicate. An ear is a strictly convex corner whose triangle has no other vertex inside it or on its edges, except those
		// at its own corners. So points in line are never dropped, and no vertex ends up on the edge of another triangle (no T-junction)
		static void ClipPolygon(std::vector<Vec2>& poly, std::vector<Triangle2d>& faces)
		{
			size_t i = 0;
			size_t sinceClip = 0;
			while (poly.size() > 3)
			{
				size_t n = poly.size();
				if (sinceClip > n)
				{
					Throw(0, "RimTesselator::Extrude - could not clip the loop with its holes. Do the loops cross, or is a hole outside the loop or inside another?");
				}

				size_t ip = (i + n - 1) % n;
				size_t in = (i + 1) % n;
				cr_vec2 a = poly[ip];
				cr_vec2 b = poly[i];
				cr_vec2 c = poly[in];

				bool isEar = Cross2(b - a, c - b) > 0;
				for (size_t k = 0; isEar && k < n; ++k)
				{
					if (k == ip || k == i || k == in) continue;
					cr_vec2 v = poly[k];
					if (v == a || v == b || v == c) continue;
					if (IsInsideOrOn(a, b, c, v)) isEar = false;
				}

				if (!isEar)
				{
					i = in;
					sinceClip++;
					continue;
				}

				faces.push_back({ a, b, c });
				poly.erase(poly.begin() + (ptrdiff_t)i);
				i = (ip < i) ? ip : ip - 1;
				if (i >= poly.size()) i = 0;
				sinceClip = 0;
			}

			faces.push_back({ poly[0], poly[1], poly[2] });
		}

		// The rim quads of one loop: its n points (no closing duplicate) and their flags. outward is 1 when the solid is on the left of the loop's edges (an anticlockwise outer loop, a clockwise hole), else -1
		void EmitRimLoop(const Vec2* pts, const uint8* flags, size_t n, float outward, float zLow, float zHigh, float facing, float minArea, cr_m4x4 cof)
		{
			// Outward normals of the edges, then which points are smooth
			std::vector<RimEdge> edges(n);
			for (size_t i = 0; i < n; ++i)
			{
				Vec2 d = pts[(i + 1) % n] - pts[i];
				float len = sqrtf(d.x * d.x + d.y * d.y);
				edges[i].length = len;
				edges[i].normal = len > 0 ? Vec2{ outward * d.y / len, -outward * d.x / len } : Vec2{ 0, 0 };
			}

			float cosCrease = cosf(maxSmoothTurnDegrees * 3.14159265358979f / 180.0f);
			std::vector<uint8> smooth(n);
			for (size_t i = 0; i < n; ++i)
			{
				const RimEdge& prev = edges[(i + n - 1) % n];
				const RimEdge& next = edges[i];
				if (prev.length == 0 || next.length == 0)
				{
					smooth[i] = 0; // a point with an edge of no length is a corner
					continue;
				}

				bool isSmooth = (flags[i] & POINT_SMOOTH) != 0;
				if (!isSmooth && maxSmoothTurnDegrees > 0)
				{
					// the turn at the point is the angle between the normals of its two edges
					float c = Dot(prev.normal, next.normal);
					isSmooth = c > cosCrease;
				}
				smooth[i] = isSmooth ? 1 : 0;
			}

			// The mean normal at a smooth point
			auto meanNormal = [&edges, n](size_t i) -> Vec2
			{
				Vec2 sum = edges[(i + n - 1) % n].normal + edges[i].normal;
				return Unit(sum, edges[i].normal);
			};

			// The texture axes of each edge: true for (z, y), false for (x, z), from the mean normal of its run of smooth edges
			std::vector<uint8> zyAxes(n);
			bool allSmooth = true;
			for (size_t i = 0; i < n; ++i) if (!smooth[i]) allSmooth = false;

			for (size_t i = 0; i < n; ++i)
			{
				if (edges[i].length == 0) continue;
				Vec2 sum = { edges[i].normal.x * edges[i].length, edges[i].normal.y * edges[i].length };
				if (allSmooth)
				{
					sum = { 0, 0 };
					for (auto& e : edges) sum = sum + Vec2{ e.normal.x * e.length, e.normal.y * e.length };
				}
				else
				{
					// back through smooth starts, then on through smooth ends
					for (size_t k = i; smooth[k]; )
					{
						k = (k + n - 1) % n;
						sum = sum + Vec2{ edges[k].normal.x * edges[k].length, edges[k].normal.y * edges[k].length };
					}
					for (size_t k = (i + 1) % n; smooth[k]; k = (k + 1) % n)
					{
						sum = sum + Vec2{ edges[k].normal.x * edges[k].length, edges[k].normal.y * edges[k].length };
					}
				}
				zyAxes[i] = fabsf(sum.x) > fabsf(sum.y) ? 1 : 0;
			}

			double arc = 0; // the length of the loop from its first point to the start of edge i, for perimeter texture coordinates
			for (size_t i = 0; i < n; ++i)
			{
				const RimEdge& e = edges[i];
				float alongP = perimeterRestartsAtEachEdge ? 0.0f : (float)arc;
				float alongQ = alongP + e.length;
				arc += e.length;
				if (e.length == 0) continue;
				if (flags[i] & POINT_SKIP_EDGE_TO_NEXT) continue;

				size_t j = (i + 1) % n;

				// The corner normals: the mean at a smooth point; at a hard point that ends a smooth run, the mean at the run's other end of this edge mirrored about this edge's normal; else the edge's own
				Vec2 nStart = e.normal;
				Vec2 nEnd = e.normal;
				if (smooth[i]) nStart = meanNormal(i);
				if (smooth[j]) nEnd = meanNormal(j);
				if (!smooth[i] && smooth[j]) nStart = Unit(Reflect(nEnd, e.normal), e.normal);
				if (smooth[i] && !smooth[j]) nEnd = Unit(Reflect(nStart, e.normal), e.normal);

				cr_vec2 p = pts[i];
				cr_vec2 q = pts[j];

				auto uvRim = [this, &zyAxes, i, zHigh](cr_vec2 pt, float z, float along) -> Vec2
				{
					if (perimeterUVs)
					{
						float s = along * perimeterUVScale;
						float t = (zHigh - z) * perimeterUVScale;
						return perimeterAlongIsV ? Vec2{ t, s } : Vec2{ s, t };
					}
					if (zyAxes[i]) return { z * uvScale, (pt.y - uvOrigin.y) * uvScale };
					return { (pt.x - uvOrigin.x) * uvScale, z * uvScale };
				};

				Vec3 na{ facing * nStart.x, facing * nStart.y, 0 };
				Vec3 nd{ facing * nEnd.x, facing * nEnd.y, 0 };

				// The corners as GetRimQuad gives them: a and b at p, c and d at q
				ObjectVertex a{ { p.x, p.y, zHigh }, na, uvRim(p, zHigh, alongP), material };
				ObjectVertex b{ { p.x, p.y, zLow }, na, uvRim(p, zLow, alongP), material };
				ObjectVertex c{ { q.x, q.y, zLow }, nd, uvRim(q, zLow, alongQ), material };
				ObjectVertex d{ { q.x, q.y, zHigh }, nd, uvRim(q, zHigh, alongQ), material };

				float quadArea = e.length * fabsf(zHigh - zLow);
				if (quadArea < 2.0f * minArea)
				{
					droppedTriangles += 2;
					continue;
				}

				EmitTriangle(a, b, c, cof);
				EmitTriangle(a, c, d, cof);
			}
		}

		int32 Extrude(float zLow, float zHigh, boolean32 lowCap, boolean32 highCap, boolean32 rimQuads) override
		{
			size_t n = ClosedLoopCount("Extrude");
			if (isHoleOpen)
			{
				Throw(0, "RimTesselator::Extrude - a hole is open. Use CloseHole");
			}

			extruded.clear();
			droppedTriangles = 0;
			capArea = 0;

			float area2 = SignedArea2(n);
			if (area2 == 0)
			{
				Throw(0, "RimTesselator::Extrude - the loop has no area");
			}

			float facing = normalsOutwards ? 1.0f : -1.0f;

			// Normals go through the inverse transpose of the transform's 3x3, which is its cofactor matrix divided by its determinant. Only the direction matters, so the sign of the determinant is kept
			const Matrix4x4& m = transform;
			Matrix4x4 cof = Matrix4x4::Identity();
			cof.row0 = { m.row1.y * m.row2.z - m.row1.z * m.row2.y, m.row1.z * m.row2.x - m.row1.x * m.row2.z, m.row1.x * m.row2.y - m.row1.y * m.row2.x, 0 };
			cof.row1 = { m.row0.z * m.row2.y - m.row0.y * m.row2.z, m.row0.x * m.row2.z - m.row0.z * m.row2.x, m.row0.y * m.row2.x - m.row0.x * m.row2.y, 0 };
			cof.row2 = { m.row0.y * m.row1.z - m.row0.z * m.row1.y, m.row0.z * m.row1.x - m.row0.x * m.row1.z, m.row0.x * m.row1.y - m.row0.y * m.row1.x, 0 };
			float det = m.row0.x * cof.row0.x + m.row0.y * cof.row0.y + m.row0.z * cof.row0.z;
			if (det == 0)
			{
				Throw(0, "RimTesselator::Extrude - the transform is singular");
			}
			if (det < 0)
			{
				for (Vec4* row : { &cof.row0, &cof.row1, &cof.row2 })
				{
					row->x = -row->x;
					row->y = -row->y;
					row->z = -row->z;
				}
			}

			// The loop's extent, for the test of a triangle with no area
			float minX = perimeter[0].x, maxX = minX, minY = perimeter[0].y, maxY = minY;
			for (size_t i = 1; i < n; ++i)
			{
				minX = std::min(minX, perimeter[i].x); maxX = std::max(maxX, perimeter[i].x);
				minY = std::min(minY, perimeter[i].y); maxY = std::max(maxY, perimeter[i].y);
			}
			float extent = std::max(maxX - minX, maxY - minY);
			float minArea = 1.0e-7f * extent * extent;

			auto uvCap = [this](cr_vec2 p) -> Vec2
			{
				return { (p.x - uvOrigin.x) * uvScale, (p.y - uvOrigin.y) * uvScale };
			};

			if (lowCap || highCap)
			{
				std::vector<Triangle2d> faces;
				if (holeEnds.empty())
				{
					// The ear clipper wants a clockwise ring, which is a negative shoelace area
					temp.clear();
					if (area2 < 0)
					{
						for (size_t i = 0; i < n; ++i) temp.push_back(perimeter[i]);
					}
					else
					{
						for (size_t i = n; i > 0; --i) temp.push_back(perimeter[i - 1]);
					}

					RingManipulator<Vec2> ring(&temp[0], temp.size());

					struct : I2dMeshBuilder
					{
						std::vector<Triangle2d>* faces;
						void Append(const Triangle2d& t) override
						{
							faces->push_back(t);
						}
					} builder;
					builder.faces = &faces;
					TesselateByEarClip(builder, ring);
				}
				else
				{
					// Holes: the outer loop anticlockwise, bridged to the holes, clipped by ClipPolygon, which keeps points in line
					std::vector<Vec2> poly;
					if (area2 > 0)
					{
						for (size_t i = 0; i < n; ++i) poly.push_back(perimeter[i]);
					}
					else
					{
						for (size_t i = n; i > 0; --i) poly.push_back(perimeter[i - 1]);
					}
					BridgeHoles(poly);
					ClipPolygon(poly, faces);
				}

				for (int pass = 0; pass < 2; ++pass)
				{
					bool isHigh = pass == 1;
					if (isHigh ? !highCap : !lowCap) continue;

					float z = isHigh ? zHigh : zLow;
					Vec3 normal{ 0, 0, (isHigh ? 1.0f : -1.0f) * facing };

					for (auto& t : faces)
					{
						float area = 0.5f * fabsf(Cross(t.B - t.A, t.C - t.B));
						if (area < minArea)
						{
							droppedTriangles++;
							continue;
						}

						if (!isHigh || !lowCap)
						{
							capArea += area;
						}

						ObjectVertex a{ { t.A.x, t.A.y, z }, normal, uvCap(t.A), material };
						ObjectVertex b{ { t.B.x, t.B.y, z }, normal, uvCap(t.B), material };
						ObjectVertex c{ { t.C.x, t.C.y, z }, normal, uvCap(t.C), material };
						EmitTriangle(a, b, c, cof);
					}
				}
			}

			if (rimQuads)
			{
				EmitRimLoop(perimeter.data(), pointFlags.data(), n, area2 > 0 ? 1.0f : -1.0f, zLow, zHigh, facing, minArea, cof);

				// A hole's solid is outside it, so its rim quads face into the hole
				for (size_t h = 0; h < holeEnds.size(); ++h)
				{
					size_t start = HoleStart(h);
					size_t count = holeEnds[h] - start;
					float holeArea2 = SignedArea2(holePoints.data() + start, count);
					EmitRimLoop(holePoints.data() + start, holeFlags.data() + start, count, holeArea2 > 0 ? -1.0f : 1.0f, zLow, zHigh, facing, minArea, cof);
				}
			}

			return (int32)extruded.size();
		}
	};
}

namespace Rococo
{
	namespace Graphics
	{
		IRimTesselatorSupervisor* CreateRimTesselator()
		{
			return new RimTesselator();
		}
	}
}