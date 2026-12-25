// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The cloth tesselator, see rococo.cloth.tesselator.h: pattern panels triangulated with every boundary vertex kept (Maths::Triangulation), seams welded vertex to vertex, links from the flat pattern
#include <rococo.mplat.h>
#include <rococo.cloth.tesselator.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <unordered_map>
#include <math.h>
#include <float.h>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;
using namespace Rococo::Maths::Triangulation;

namespace
{
	struct PanelEdge
	{
		std::vector<Vec2> polyline;
		int32 segments = 1;
		int32 firstBoundary = 0; // The boundary vertex of its start corner
		bool isPinned = false;
	};

	struct Panel
	{
		HString name;
		std::vector<PanelEdge> edges;
		std::vector<Vec2> boundary;
		ClothPanelPlacement placement;
		int32 firstVertex = 0;   // Of the results
		int32 vertexCount = 0;
	};

	struct Seam
	{
		int32 panelA = -1;
		int32 edgeA = -1;
		int32 panelB = -1;
		int32 edgeB = -1;
		bool isReversed = true;
	};

	uint64 PairKey(int32 u, int32 v)
	{
		if (u > v) { int32 t = u; u = v; v = t; }
		return ((uint64)(uint32)u << 32) | (uint64)(uint32)v;
	}

	// The point at the fraction of the way along the polyline from its first point to end, by length
	Vec2 PointAlong(const std::vector<Vec2>& line, Vec2 end, float fraction)
	{
		float total = 0;
		size_t n = line.size();
		for (size_t i = 0; i < n; i++)
		{
			Vec2 a = line[i];
			Vec2 b = i + 1 < n ? line[i + 1] : end;
			Vec2 d = b - a;
			total += sqrtf(Dot(d, d));
		}

		float target = fraction * total;
		for (size_t i = 0; i < n; i++)
		{
			Vec2 a = line[i];
			Vec2 b = i + 1 < n ? line[i + 1] : end;
			Vec2 d = b - a;
			float length = sqrtf(Dot(d, d));
			if (target <= length && length > 0)
			{
				return a + d * (target / length);
			}
			target -= length;
		}
		return end;
	}

	class ClothTesselator final : public IClothTesselatorSupervisor
	{
		std::vector<Panel> panels;
		std::vector<Seam> seams;
		bool isPanelOpen = false;
		float spacing = 0.03f;
		IClothPanelWrap* customWrap = nullptr;

		std::vector<ClothParticle> particles;
		std::vector<ClothVertex> vertices;
		std::vector<ClothTriangle> vertexTriangles;
		std::vector<ClothTriangle> particleTriangles;
		std::vector<ClothLink> links[(int32)EClothLink::Count];

		void ClearResults()
		{
			particles.clear();
			vertices.clear();
			vertexTriangles.clear();
			particleTriangles.clear();
			for (auto& l : links) l.clear();
		}

		Panel& GetPanel(ID_CLOTH_PANEL id, cstr function)
		{
			if (id.value < 0 || id.value >= (int32)panels.size()) Throw(0, "%s: no panel %d", function, id.value);
			return panels[id.value];
		}

		const PanelEdge& GetEdge(const Panel& panel, int32 edge, cstr function) const
		{
			if (edge < 0 || edge >= (int32)panel.edges.size()) Throw(0, "%s: panel %s has no edge %d", function, panel.name.c_str(), edge);
			return panel.edges[edge];
		}

		Vec3 Place(int32 panelIndex, Vec2 p) const
		{
			auto& pl = panels[panelIndex].placement;
			switch (pl.wrap)
			{
			case EClothWrap::Cylinder:
			{
				float meanRadius = 0.5f * (pl.radiusX + pl.radiusZ);
				float t = meanRadius > 0 ? p.x / meanRadius : 0.0f;
				Vec3 zAxis = Cross(pl.xAxis, pl.yAxis);
				return pl.origin + pl.yAxis * p.y + pl.xAxis * (pl.radiusX * sinf(t)) + zAxis * (pl.radiusZ * cosf(t));
			}
			case EClothWrap::Custom:
				if (customWrap) return customWrap->PlacePatternPoint(ID_CLOTH_PANEL(panelIndex), p);
				[[fallthrough]];
			default:
				return pl.origin + pl.xAxis * p.x + pl.yAxis * p.y;
			}
		}

		// The boundary vertex k of the edge, from its start corner; segments is the start corner of the next edge
		int32 BoundaryIndex(const Panel& panel, int32 edge, int32 k) const
		{
			int32 n = (int32)panel.boundary.size();
			return (panel.edges[edge].firstBoundary + k) % n;
		}

		struct UnionFind
		{
			std::vector<int32> parent;
			int32 Find(int32 i)
			{
				while (parent[i] != i)
				{
					parent[i] = parent[parent[i]];
					i = parent[i];
				}
				return i;
			}
			void Join(int32 a, int32 b)
			{
				a = Find(a);
				b = Find(b);
				if (a != b) parent[max(a, b)] = min(a, b);
			}
		};

	public:
		void Free() override
		{
			delete this;
		}

		void Clear() override
		{
			panels.clear();
			seams.clear();
			isPanelOpen = false;
			ClearResults();
		}

		void SetInteriorSpacing(float metres) override
		{
			spacing = metres > 0.001f ? metres : 0.001f;
		}

		void SetCustomWrap(IClothPanelWrap* wrap) override
		{
			customWrap = wrap;
		}

		ID_CLOTH_PANEL BeginPanel(cstr name) override
		{
			if (isPanelOpen) Throw(0, "%s: panel %s is still open", __FUNCTION__, panels.back().name.c_str());
			ClearResults();
			panels.push_back(Panel());
			panels.back().name = name ? name : "";
			isPanelOpen = true;
			return ID_CLOTH_PANEL((int32)panels.size() - 1);
		}

		int32 AddEdge(const Vec2* points, int32 count, int32 segments) override
		{
			if (!isPanelOpen) Throw(0, "%s: no panel is open", __FUNCTION__);
			if (points == nullptr || count < 1) Throw(0, "%s: an edge needs at least its start corner", __FUNCTION__);
			if (segments < 1) Throw(0, "%s: an edge needs at least one segment", __FUNCTION__);
			auto& panel = panels.back();
			PanelEdge edge;
			edge.polyline.assign(points, points + count);
			edge.segments = segments;
			panel.edges.push_back(edge);
			return (int32)panel.edges.size() - 1;
		}

		void EndPanel() override
		{
			if (!isPanelOpen) Throw(0, "%s: no panel is open", __FUNCTION__);
			auto& panel = panels.back();
			isPanelOpen = false;

			panel.boundary.clear();
			int32 nEdges = (int32)panel.edges.size();
			for (int32 e = 0; e < nEdges; e++)
			{
				auto& edge = panel.edges[e];
				Vec2 end = panel.edges[(e + 1) % nEdges].polyline[0];
				edge.firstBoundary = (int32)panel.boundary.size();
				for (int32 k = 0; k < edge.segments; k++)
				{
					panel.boundary.push_back(PointAlong(edge.polyline, end, k / (float)edge.segments));
				}
			}

			if (panel.boundary.size() < 3) Throw(0, "%s: panel %s has fewer than three boundary vertices", __FUNCTION__, panel.name.c_str());
		}

		void SetPlacement(ID_CLOTH_PANEL id, const ClothPanelPlacement& placement) override
		{
			GetPanel(id, __FUNCTION__).placement = placement;
		}

		void AddSeam(ID_CLOTH_PANEL panelA, int32 edgeA, ID_CLOTH_PANEL panelB, int32 edgeB, bool isReversed) override
		{
			auto& a = GetPanel(panelA, __FUNCTION__);
			auto& b = GetPanel(panelB, __FUNCTION__);
			auto& ea = GetEdge(a, edgeA, __FUNCTION__);
			auto& eb = GetEdge(b, edgeB, __FUNCTION__);
			if (ea.segments != eb.segments)
			{
				Throw(0, "%s: edge %d of %s has %d segments, but edge %d of %s has %d. Sewn edges must have as many", __FUNCTION__, edgeA, a.name.c_str(), ea.segments, edgeB, b.name.c_str(), eb.segments);
			}
			seams.push_back(Seam{ panelA.value, edgeA, panelB.value, edgeB, isReversed });
		}

		void PinEdge(ID_CLOTH_PANEL panel, int32 edge) override
		{
			auto& p = GetPanel(panel, __FUNCTION__);
			GetEdge(p, edge, __FUNCTION__);
			p.edges[edge].isPinned = true;
		}

		void Build() override
		{
			if (isPanelOpen) Throw(0, "%s: panel %s is still open", __FUNCTION__, panels.back().name.c_str());
			ClearResults();

			// Each panel: its boundary, then the lattice points the triangulation used
			std::vector<Vec2> points;
			std::vector<IndexTriangle> triangles;
			std::vector<bool> isPinnedVertex;
			std::vector<bool> isSeamVertex;
			std::vector<char> used;

			for (int32 pi = 0; pi < (int32)panels.size(); pi++)
			{
				auto& panel = panels[pi];
				int32 nBoundary = (int32)panel.boundary.size();

				points = panel.boundary;
				int32 capacity = 4 + (int32)(fabsf(GetPolygonSignedArea(panel.boundary.data(), nBoundary)) / (spacing * spacing)) * 2;
				points.resize((size_t)nBoundary + (size_t)capacity);
				int32 nInner = MakePolygonInteriorLattice(panel.boundary.data(), nBoundary, spacing, 0.5f * spacing, points.data() + nBoundary, capacity);
				points.resize((size_t)nBoundary + (size_t)nInner);

				int32 nPoints = (int32)points.size();
				triangles.resize((size_t)GetPolygonTriangleCapacity(nBoundary, nInner));
				used.assign((size_t)nPoints, 0);
				bool* usedFlags = reinterpret_cast<bool*>(used.data());
				int32 nTriangles = 0;
				try
				{
					nTriangles = TriangulatePolygon(points.data(), nBoundary, nPoints, triangles.data(), (int32)triangles.size(), usedFlags);
				}
				catch (IException& ex)
				{
					Throw(ex.ErrorCode(), "Panel %s: %s", panel.name.c_str(), ex.Message());
				}

				// Local index to result vertex: the boundary keeps its order, the used inner points follow
				std::vector<int32> remap((size_t)nPoints, -1);
				panel.firstVertex = (int32)vertices.size();
				for (int32 i = 0; i < nPoints; i++)
				{
					if (i >= nBoundary && !usedFlags[i]) continue;
					remap[i] = (int32)vertices.size();
					ClothVertex v;
					v.pattern = points[i];
					v.panel = ID_CLOTH_PANEL(pi);
					vertices.push_back(v);
					isPinnedVertex.push_back(false);
					isSeamVertex.push_back(false);
				}
				panel.vertexCount = (int32)vertices.size() - panel.firstVertex;

				for (int32 t = 0; t < nTriangles; t++)
				{
					auto& tri = triangles[t];
					vertexTriangles.push_back(ClothTriangle{ remap[tri.a], remap[tri.b], remap[tri.c] });
				}

				for (int32 e = 0; e < (int32)panel.edges.size(); e++)
				{
					if (!panel.edges[e].isPinned) continue;
					for (int32 k = 0; k <= panel.edges[e].segments; k++)
					{
						isPinnedVertex[panel.firstVertex + BoundaryIndex(panel, e, k)] = true;
					}
				}
			}

			// The seams weld their vertices one to one
			UnionFind uf;
			int32 nVertices = (int32)vertices.size();
			uf.parent.resize((size_t)nVertices);
			for (int32 i = 0; i < nVertices; i++) uf.parent[i] = i;

			for (auto& s : seams)
			{
				auto& a = panels[s.panelA];
				auto& b = panels[s.panelB];
				int32 n = a.edges[s.edgeA].segments;
				for (int32 k = 0; k <= n; k++)
				{
					int32 va = a.firstVertex + BoundaryIndex(a, s.edgeA, k);
					int32 vb = b.firstVertex + BoundaryIndex(b, s.edgeB, s.isReversed ? n - k : k);
					uf.Join(va, vb);
					isSeamVertex[va] = isSeamVertex[vb] = true;
				}
			}

			// The particles, at the mean of the placements of their vertices
			std::vector<int32> particleOf((size_t)nVertices, -1);
			std::vector<int32> weldCount;
			for (int32 i = 0; i < nVertices; i++)
			{
				int32 root = uf.Find(i);
				if (particleOf[root] < 0)
				{
					particleOf[root] = (int32)particles.size();
					particles.push_back(ClothParticle());
					weldCount.push_back(0);
				}
				int32 p = particleOf[root];
				particleOf[i] = p;
				vertices[i].particle = p;

				Vec3 at = Place(vertices[i].panel.value, vertices[i].pattern);
				auto& particle = particles[p];
				particle.position = particle.position + at;
				weldCount[p]++;
				if (isPinnedVertex[i])
				{
					particle.isPinned = true;
					cstr panelName = panels[vertices[i].panel.value].name.c_str();
					if (EndsWith(panelName, " Cuff")) particle.isCuffPin = true;
				}
				if (isSeamVertex[i]) particle.isOnSeam = true;
			}

			for (int32 p = 0; p < (int32)particles.size(); p++)
			{
				particles[p].position = particles[p].position * (1.0f / (float)weldCount[p]);
			}

			// Triangles of particles, their areas, and their edges with the rest lengths of the pattern. An edge two panels share along a seam takes the mean of their lengths
			struct EdgeInfo
			{
				int32 u = -1;
				int32 v = -1;
				float lengthSum = 0;
				int32 lengthCount = 0;
				int32 triangles[2] = { -1, -1 };
				int32 triangleCount = 0;
				int32 panelIds[2] = { -1, -1 };
			};

			std::unordered_map<uint64, int32> edgeIndex;
			std::vector<EdgeInfo> edges;

			auto patternLength = [this](int32 va, int32 vb)
			{
				Vec2 d = vertices[vb].pattern - vertices[va].pattern;
				return sqrtf(Dot(d, d));
			};

			int32 nTriangles = (int32)vertexTriangles.size();
			particleTriangles.resize((size_t)nTriangles);
			for (int32 t = 0; t < nTriangles; t++)
			{
				auto& vt = vertexTriangles[t];
				ClothTriangle pt{ vertices[vt.a].particle, vertices[vt.b].particle, vertices[vt.c].particle };
				particleTriangles[t] = pt;

				Vec2 ab = vertices[vt.b].pattern - vertices[vt.a].pattern;
				Vec2 ac = vertices[vt.c].pattern - vertices[vt.a].pattern;
				float third = fabsf(Cross(ab, ac)) / 6.0f;

				const int32 corners[3] = { vt.a, vt.b, vt.c };
				for (int32 k = 0; k < 3; k++)
				{
					particles[vertices[corners[k]].particle].area += third;

					int32 va = corners[k];
					int32 vb = corners[(k + 1) % 3];
					int32 u = vertices[va].particle;
					int32 v = vertices[vb].particle;
					if (u == v) continue;

					uint64 key = PairKey(u, v);
					auto i = edgeIndex.find(key);
					int32 e = 0;
					if (i == edgeIndex.end())
					{
						e = (int32)edges.size();
						edgeIndex[key] = e;
						EdgeInfo info;
						info.u = min(u, v);
						info.v = max(u, v);
						edges.push_back(info);
					}
					else
					{
						e = i->second;
					}

					auto& info = edges[e];
					if (info.triangleCount < 2) info.triangles[info.triangleCount] = t;
					info.triangleCount++;

					// Each panel along the edge gives its own length once: a seam edge takes the mean of its two panels'
					int32 panel = vertices[va].panel.value;
					if (info.lengthCount < 2 && info.panelIds[0] != panel && info.panelIds[1] != panel)
					{
						info.panelIds[info.lengthCount] = panel;
						info.lengthSum += patternLength(va, vb);
						info.lengthCount++;
					}
				}
			}

			auto restLength = [&edges, &edgeIndex](int32 u, int32 v) -> float
			{
				auto i = edgeIndex.find(PairKey(u, v));
				if (i == edgeIndex.end()) return -1.0f;
				auto& info = edges[i->second];
				return info.lengthCount > 0 ? info.lengthSum / (float)info.lengthCount : -1.0f;
			};

			auto& structural = links[(int32)EClothLink::Structural];
			auto& bend = links[(int32)EClothLink::Bend];
			for (auto& info : edges)
			{
				float length = info.lengthCount > 0 ? info.lengthSum / (float)info.lengthCount : 0.0f;
				structural.push_back(ClothLink{ info.u, info.v, length });

				// Bend links across edges with exactly two triangles, as the pair lies flat
				if (info.triangleCount != 2) continue;
				auto& t1 = particleTriangles[info.triangles[0]];
				auto& t2 = particleTriangles[info.triangles[1]];
				auto apex = [&info](const ClothTriangle& t)
				{
					if (t.a != info.u && t.a != info.v) return t.a;
					if (t.b != info.u && t.b != info.v) return t.b;
					return t.c;
				};
				int32 c = apex(t1);
				int32 d = apex(t2);
				if (c == d || c == info.u || c == info.v || d == info.u || d == info.v) continue;

				float uc = restLength(info.u, c);
				float vc = restLength(info.v, c);
				float ud = restLength(info.u, d);
				float vd = restLength(info.v, d);
				if (uc < 0 || vc < 0 || ud < 0 || vd < 0) continue;

				float diagonal = GetUnfoldedApexDistance(length, uc, vc, ud, vd);
				// A turned-down collar is intentionally pre-folded along its neckline join and roll crease in 3D placement; cap its bend rest length at the placed distance so the crease holds instead of unfolding straight up
				bool isCollarEdge = false;
				for (int32 pi = 0; pi < info.lengthCount; pi++)
				{
					int32 pid = info.panelIds[pi];
					if (pid >= 0 && pid < (int32)panels.size() && EndsWith(panels[(size_t)pid].name.c_str(), "Collar"))
					{
						isCollarEdge = true;
						break;
					}
				}
				if (isCollarEdge && diagonal > 0.0f)
				{
					float placedDist = Length(particles[(size_t)c].position - particles[(size_t)d].position);
					if (placedDist > 1.0e-4f) diagonal = min(diagonal, placedDist);
				}
				if (diagonal > 0) bend.push_back(ClothLink{ c, d, diagonal });
			}
		}

		int32 PanelCount() const override
		{
			return (int32)panels.size();
		}

		cstr PanelName(ID_CLOTH_PANEL panel) const override
		{
			if (panel.value < 0 || panel.value >= (int32)panels.size()) return "";
			return panels[panel.value].name.c_str();
		}

		int32 ParticleCount() const override { return (int32)particles.size(); }
		const ClothParticle* Particles() const override { return particles.data(); }
		int32 VertexCount() const override { return (int32)vertices.size(); }
		const ClothVertex* Vertices() const override { return vertices.data(); }
		int32 TriangleCount() const override { return (int32)vertexTriangles.size(); }
		const ClothTriangle* VertexTriangles() const override { return vertexTriangles.data(); }
		const ClothTriangle* ParticleTriangles() const override { return particleTriangles.data(); }

		int32 LinkCount(EClothLink kind) const override
		{
			int32 k = (int32)kind;
			return k >= 0 && k < (int32)EClothLink::Count ? (int32)links[k].size() : 0;
		}

		const ClothLink* Links(EClothLink kind) const override
		{
			int32 k = (int32)kind;
			return k >= 0 && k < (int32)EClothLink::Count ? links[k].data() : nullptr;
		}

		int32 GetEdgeParticle(ID_CLOTH_PANEL panel, int32 edge, int32 k) const override
		{
			if (panel.value < 0 || panel.value >= (int32)panels.size()) return -1;
			auto& p = panels[panel.value];
			if (edge < 0 || edge >= (int32)p.edges.size() || k < 0 || k > p.edges[edge].segments) return -1;
			int32 v = p.firstVertex + BoundaryIndex(p, edge, k);
			return v < (int32)vertices.size() ? vertices[v].particle : -1;
		}
	};
}

namespace Rococo::Graphics
{
	IClothTesselatorSupervisor* CreateClothTesselator()
	{
		return new ClothTesselator();
	}
}
