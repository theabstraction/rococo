#include <rococo.mplat.h>
#include <vector>
#include <algorithm>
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

		// The settings of Extrude (ResetExtrusion restores them)
		MaterialVertexData material = {};
		float uvScale = 1.0f;
		Vec2 uvOrigin = { 0, 0 };
		bool normalsOutwards = true;
		bool crossAlongNormals = false;
		float maxSmoothTurnDegrees = 0;

		// The output of the last Extrude
		std::vector<VertexTriangle> extruded;
		int32 droppedTriangles = 0;
		float capArea = 0;
	public:
		void Free() override
		{
			delete this;
		}

		void AddPoint(const Vec2& p) override
		{
			perimeter.push_back(p);
			pointFlags.push_back(0);
			if (isOriented) isOriented = false;
		}

		void AddPointXY(float x, float y) override
		{
			perimeter.push_back({ x,y });
			pointFlags.push_back(0);
			if (isOriented) isOriented = false;
		}

		void AddPointEx(const Vec2& p, boolean32 isSmooth, boolean32 skipEdgeToNext) override
		{
			perimeter.push_back(p);
			uint8 flags = 0;
			if (isSmooth) flags |= POINT_SMOOTH;
			if (skipEdgeToNext) flags |= POINT_SKIP_EDGE_TO_NEXT;
			pointFlags.push_back(flags);
			if (isOriented) isOriented = false;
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
			float area2 = 0;
			for (size_t i = 0; i < n; ++i)
			{
				cr_vec2 p = perimeter[i];
				cr_vec2 q = perimeter[(i + 1) % n];
				area2 += p.x * q.y - q.x * p.y;
			}
			return area2;
		}

		float LoopArea() override
		{
			size_t n = ClosedLoopCount("LoopArea");
			return 0.5f * fabsf(SignedArea2(n));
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

		int32 Extrude(float zLow, float zHigh, boolean32 lowCap, boolean32 highCap, boolean32 rimQuads) override
		{
			size_t n = ClosedLoopCount("Extrude");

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

				std::vector<Triangle2d> faces;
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
				// Outward normals of the edges, then which points are smooth
				float outward = area2 > 0 ? 1.0f : -1.0f;
				std::vector<RimEdge> edges(n);
				for (size_t i = 0; i < n; ++i)
				{
					Vec2 d = perimeter[(i + 1) % n] - perimeter[i];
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

					bool isSmooth = (pointFlags[i] & POINT_SMOOTH) != 0;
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

				for (size_t i = 0; i < n; ++i)
				{
					const RimEdge& e = edges[i];
					if (e.length == 0) continue;
					if (pointFlags[i] & POINT_SKIP_EDGE_TO_NEXT) continue;

					size_t j = (i + 1) % n;

					// The corner normals: the mean at a smooth point; at a hard point that ends a smooth run, the mean at the run's other end of this edge mirrored about this edge's normal; else the edge's own
					Vec2 nStart = e.normal;
					Vec2 nEnd = e.normal;
					if (smooth[i]) nStart = meanNormal(i);
					if (smooth[j]) nEnd = meanNormal(j);
					if (!smooth[i] && smooth[j]) nStart = Unit(Reflect(nEnd, e.normal), e.normal);
					if (smooth[i] && !smooth[j]) nEnd = Unit(Reflect(nStart, e.normal), e.normal);

					cr_vec2 p = perimeter[i];
					cr_vec2 q = perimeter[j];

					auto uvRim = [this, &zyAxes, i](cr_vec2 pt, float z) -> Vec2
					{
						if (zyAxes[i]) return { z * uvScale, (pt.y - uvOrigin.y) * uvScale };
						return { (pt.x - uvOrigin.x) * uvScale, z * uvScale };
					};

					Vec3 na{ facing * nStart.x, facing * nStart.y, 0 };
					Vec3 nd{ facing * nEnd.x, facing * nEnd.y, 0 };

					// The corners as GetRimQuad gives them: a and b at p, c and d at q
					ObjectVertex a{ { p.x, p.y, zHigh }, na, uvRim(p, zHigh), material };
					ObjectVertex b{ { p.x, p.y, zLow }, na, uvRim(p, zLow), material };
					ObjectVertex c{ { q.x, q.y, zLow }, nd, uvRim(q, zLow), material };
					ObjectVertex d{ { q.x, q.y, zHigh }, nd, uvRim(q, zHigh), material };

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