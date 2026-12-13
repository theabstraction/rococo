// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.face.dll: the editable face of a doll, see rococo.face.h. No user interface and no graphics API: the host supplies IFacialModellingRenderer for the GPU.
// Normals: the doll file's normals are authored, and are kept wherever the surface is as the file has it. Where the surface moved, each vertex normal turns by the change in the area weighted normal of the
// triangles about its position (vertices at one position, split by UV seams, are welded so they share one), n = normalize(n_file + c_now - c_file), so an edit leaves no crease where it meets unedited skin
#include <rococo.face.h>
#include <rococo.dolls.h>
#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.allocators.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <math.h> // cosf, floorf, isfinite and sqrtf, which rococo.maths does not wrap
#include <stdlib.h> // atof, atoi
#include <string.h> // strlen

using namespace Rococo;
using namespace Rococo::Face;
using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Dolls::Geometry;

namespace
{
	constexpr int32 MAX_UNDO = 32;
	constexpr float MIN_BRUSH_RADIUS = 0.0005f;
	constexpr float MAX_BRUSH_RADIUS = 0.25f;
	constexpr float SQUARE_MM_PER_SQUARE_M = 1.0e6f;
	constexpr float WELD_QUANTUM = 0.00005f; // Vertices within a twentieth of a millimetre share a normal
	constexpr float PI = 3.14159265358979f;
	constexpr cstr MAKEOVER_EXTENSION = ".doll.s";
	constexpr cstr MAKEOVER_ROOT = "Sexy.FaceMakeover";

	// Makes the folders of the path to the file, as many as are missing, such as the save and makeovers folders of content/save/makeovers/
	void MakeFolders(crwstr sysPath)
	{
		WideFilePath container;
		Format(container, L"%ls", sysPath);
		if (!IO::MakeContainerDirectory(container.buf))
		{
			return;
		}

		// The folders above the container, which may exist already, or be a drive or a share, which cannot be made
		for (int32 i = 3; container.buf[i] != 0; i++)
		{
			if (container.buf[i] == L'\\' || container.buf[i] == L'/')
			{
				WideFilePath prefix;
				Format(prefix, L"%.*ls", i, container.buf);
				try
				{
					IO::CreateDirectoryFolder(prefix);
				}
				catch (IException&)
				{
				}
			}
		}

		IO::CreateDirectoryFolder(container);
	}

	bool IsFinite(cr_vec3 v)
	{
		return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
	}

	uint64 CellKey(int32 x, int32 y, int32 z)
	{
		// 21 bits each, offset so negative cells fit
		auto u = [](int32 i) -> uint64 { return (uint64)((uint32)(i + (1 << 20)) & 0x1FFFFF); };
		return (u(x) << 42) | (u(y) << 21) | u(z);
	}

	struct CellIndex
	{
		int32 x, y, z;
	};

	CellIndex CellOf(cr_vec3 p, float cell)
	{
		return CellIndex{ (int32)floorf(p.x / cell), (int32)floorf(p.y / cell), (int32)floorf(p.z / cell) };
	}

	// A uniform grid of points, for the nearest point queries of seam finding and LOD transfer
	class PointGrid
	{
		float cell;
		const Vec3* points;
		std::unordered_map<uint64, std::vector<int32>> cells;
	public:
		PointGrid(const Vec3* _points, int32 count, float cellSize) : cell(cellSize), points(_points)
		{
			for (int32 i = 0; i < count; i++)
			{
				CellIndex c = CellOf(points[i], cell);
				cells[CellKey(c.x, c.y, c.z)].push_back(i);
			}
		}

		// The nearest point within range cells of the cell of p, or -1
		int32 Nearest(cr_vec3 p, int32 range, float& distanceSq) const
		{
			CellIndex c = CellOf(p, cell);
			int32 best = -1;
			float bestSq = 0;
			for (int32 dz = -range; dz <= range; dz++)
			{
				for (int32 dy = -range; dy <= range; dy++)
				{
					for (int32 dx = -range; dx <= range; dx++)
					{
						auto i = cells.find(CellKey(c.x + dx, c.y + dy, c.z + dz));
						if (i == cells.end()) continue;
						for (int32 k : i->second)
						{
							float d = LengthSq(points[k] - p);
							if (best < 0 || d < bestSq)
							{
								best = k;
								bestSq = d;
							}
						}
					}
				}
			}
			distanceSq = bestSq;
			return best;
		}
	};

	struct Lod
	{
		std::vector<Vec3> bindPositions;
		std::vector<Vec3> bindNormals;
		std::vector<Vec3> positions;
		std::vector<Vec3> normals;
		std::vector<int32> toLod0; // For LODs above 0, the LOD0 vertex each vertex follows
	};

	struct Snapshot
	{
		std::vector<Vec3> positions;
		std::vector<Vec3> normals;
		std::vector<Vec3> basePositions;
		std::vector<float> nodeOffsets;
	};

	// A vertex of LOD0 that a node moves, and its skin weight on the node's bone and the bone's descendants, 0 to 1
	struct NodeVertex
	{
		int32 vertex;
		float weight;
	};

	struct Node
	{
		HString name;
		int32 bone;
		Vec3 axis;
		float minOffset;
		float maxOffset;
		float pickRadius;
		float offset = 0;
		std::vector<NodeVertex> vertices;
	};

	bool IsNodeName(cstr name)
	{
		if (name == nullptr || *name == 0) return false;
		for (cstr p = name; *p; p++)
		{
			char c = *p;
			bool isOk = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
			if (!isOk) return false;
		}
		return true;
	}

	struct TriangleRef
	{
		int32 a, b, c;
		int32 section;
	};

	class FaceSculpt final : public IFaceSculptSupervisor
	{
		HString subModelName;
		std::vector<Lod> lods;
		std::vector<TriangleRef> triangles; // Of LOD0
		int32 sectionCount = 0;
		std::vector<bool> isSectionPickable;

		// Welding: the group of each LOD0 vertex, and the area weighted normal of each group at the bind pose and now
		std::vector<int32> weldGroup;
		std::vector<Vec3> groupBindNormal;
		std::vector<Vec3> groupNormal;

		std::vector<float> pinWeights; // 1 free, 0 pinned
		std::vector<uint8> isSeam;
		int32 seamVertexCount = 0;

		FaceMirrorPlane mirror{ { 0, 1, 0 }, 0 };
		Vec3 boundsMin{ 0, 0, 0 };
		Vec3 boundsMax{ 0, 0, 0 };

		// The bones of the face: names, parents and their origins at the bind pose, and the influences of each vertex of LOD0, for the nodes
		std::vector<HString> boneNames;
		std::vector<int32> boneParents;
		std::vector<Vec3> boneBindOrigins;
		std::vector<Dolls::Geometry::Influence> lod0Influences;
		std::vector<int32> lod0InfluenceStart; // Vertex i has the influences lod0InfluenceStart[i] to lod0InfluenceStart[i + 1] - 1

		// LOD0 is the sum of two layers: basePositions, the doll file's with the brush strokes, offsets and makeover edits, and nodeField, what the nodes give it.
		// lods[0].positions[i] is always basePositions[i] + nodeField[i], so with every node at 0 the positions are the base positions exactly
		std::vector<Vec3> basePositions;
		std::vector<Vec3> nodeField;
		std::vector<Node> nodes;

		std::vector<Snapshot> undo;
		bool isInStroke = false;

		int64 revision = 0;
		mutable bool areLodsStale = false;

		IFacialModellingRenderer* renderer = nullptr;
		FaceBufferId bufferId;
		int64 flushedRevision = -1;
		int32 dirtyMin = 0;
		int32 dirtyMax = -1;

	public:
		FaceSculpt(const ISubModel& face)
		{
			subModelName = face.Name();
			int32 nLods = face.GetLODCount();
			if (nLods <= 0)
			{
				Throw(0, "CreateFaceSculpt: sub model %s has no LODs", face.Name());
			}

			lods.resize(nLods);
			for (int32 l = 0; l < nLods; l++)
			{
				const ILod& src = face.Lod(l);
				auto vertices = src.GetVertexArray();
				Lod& dest = lods[l];
				dest.bindPositions.resize(vertices.nElements);
				dest.bindNormals.resize(vertices.nElements);
				for (size_t i = 0; i < vertices.nElements; i++)
				{
					dest.bindPositions[i] = vertices.data[i].position;
					dest.bindNormals[i] = vertices.data[i].normal;
				}
				dest.positions = dest.bindPositions;
				dest.normals = dest.bindNormals;
			}

			const ILod& lod0 = face.Lod(0);
			sectionCount = lod0.GetSectionCount();
			for (int32 s = 0; s < sectionCount; s++)
			{
				auto tris = lod0.GetSection(s).GetTriangleArray();
				for (size_t i = 0; i < tris.nElements; i++)
				{
					triangles.push_back(TriangleRef{ tris.data[i].A, tris.data[i].B, tris.data[i].C, s });
				}
			}

			if (triangles.empty())
			{
				Throw(0, "CreateFaceSculpt: LOD0 of sub model %s has no triangles", face.Name());
			}

			isSectionPickable.assign(sectionCount, true);

			auto bones = face.GetBoneArray();
			for (size_t b = 0; b < bones.nElements; b++)
			{
				boneNames.push_back(HString(bones.data[b].boneName ? bones.data[b].boneName : ""));
				boneParents.push_back(bones.data[b].parentBoneId);
			}

			if (bones.nElements > 0)
			{
				// The bind pose as the doll library composes it, the one the renderer skins with
				AutoFree<Dolls::Skinning::ISkeletonPose> pose = Dolls::Skinning::CreateSkeletonPose(bones);
				for (int32 b = 0; b < (int32)bones.nElements; b++)
				{
					boneBindOrigins.push_back(pose->BindOrigin(b));
				}
			}

			auto lod0Vertices = lod0.GetVertexArray();
			lod0InfluenceStart.reserve(lod0Vertices.nElements + 1);
			for (size_t i = 0; i < lod0Vertices.nElements; i++)
			{
				lod0InfluenceStart.push_back((int32)lod0Influences.size());
				for (const auto& influence : lod0Vertices.data[i].influences)
				{
					if (influence.weight > 0) lod0Influences.push_back(influence);
				}
			}
			lod0InfluenceStart.push_back((int32)lod0Influences.size());

			basePositions = lods[0].positions;
			nodeField.assign(lods[0].positions.size(), Vec3{ 0, 0, 0 });

			const auto& p0 = lods[0].bindPositions;
			int32 n0 = (int32)p0.size();
			pinWeights.assign(n0, 1.0f);
			isSeam.assign(n0, 0);

			boundsMin = boundsMax = p0[0];
			for (const Vec3& p : p0)
			{
				boundsMin = Vec3{ min(boundsMin.x, p.x), min(boundsMin.y, p.y), min(boundsMin.z, p.z) };
				boundsMax = Vec3{ max(boundsMax.x, p.x), max(boundsMax.y, p.y), max(boundsMax.z, p.z) };
			}

			// Until the host says otherwise, mirror in the plane across y through the middle of the face
			mirror = FaceMirrorPlane{ { 0, 1, 0 }, 0.5f * (boundsMin.y + boundsMax.y) };

			BuildWelds();
			ComputeGroupNormals(lods[0].bindPositions, groupBindNormal);
			groupNormal = groupBindNormal;
			BuildLodTransfer();
		}

		~FaceSculpt()
		{
			AttachRenderer(nullptr);
		}

		void Free() override
		{
			delete this;
		}

		void BuildWelds()
		{
			const auto& p0 = lods[0].bindPositions;
			weldGroup.resize(p0.size());
			std::unordered_map<uint64, int32> keyToGroup;
			int32 groups = 0;
			for (size_t i = 0; i < p0.size(); i++)
			{
				CellIndex c = CellOf(p0[i], WELD_QUANTUM);
				auto j = keyToGroup.insert(std::make_pair(CellKey(c.x, c.y, c.z), groups));
				if (j.second) groups++;
				weldGroup[i] = j.first->second;
			}
		}

		void ComputeGroupNormals(const std::vector<Vec3>& positions, std::vector<Vec3>& result) const
		{
			int32 groups = 0;
			for (int32 g : weldGroup) groups = max(groups, g + 1);
			result.assign(groups, Vec3{ 0, 0, 0 });
			for (const auto& t : triangles)
			{
				const Vec3& a = positions[t.a];
				const Vec3& b = positions[t.b];
				const Vec3& c = positions[t.c];
				// Length is twice the area, so the sum is area weighted. In square millimetres, as the sums of the small triangles of a face in square metres fall below the epsilon of TryNormalize
				Vec3 n = Cross(b - a, c - a) * SQUARE_MM_PER_SQUARE_M;
				// The doll's winding is not assumed: each triangle adds its normal turned to agree with the authored normals of its corners
				const auto& bn = lods[0].bindNormals;
				if (Dot(n, bn[t.a] + bn[t.b] + bn[t.c]) < 0) n = -n;
				result[weldGroup[t.a]] = result[weldGroup[t.a]] + n;
				result[weldGroup[t.b]] = result[weldGroup[t.b]] + n;
				result[weldGroup[t.c]] = result[weldGroup[t.c]] + n;
			}
		}

		// The nearest LOD0 vertex at the bind pose of each vertex of each other LOD
		void BuildLodTransfer()
		{
			if (lods.size() < 2) return;
			const auto& p0 = lods[0].bindPositions;
			Vec3 span = boundsMax - boundsMin;
			float cellSize = max(0.002f, max(span.x, max(span.y, span.z)) / 64.0f);
			PointGrid grid(p0.data(), (int32)p0.size(), cellSize);
			for (size_t l = 1; l < lods.size(); l++)
			{
				auto& lod = lods[l];
				lod.toLod0.resize(lod.bindPositions.size());
				for (size_t i = 0; i < lod.bindPositions.size(); i++)
				{
					float dSq;
					int32 nearest = -1;
					for (int32 range = 1; range <= 64 && nearest < 0; range *= 2)
					{
						nearest = grid.Nearest(lod.bindPositions[i], range, dSq);
					}
					lod.toLod0[i] = max(0, nearest);
				}
			}
		}

		void PropagateToLods() const
		{
			if (!areLodsStale) return;
			areLodsStale = false;
			auto& self = const_cast<FaceSculpt&>(*this);
			const Lod& l0 = lods[0];
			for (size_t l = 1; l < lods.size(); l++)
			{
				Lod& lod = self.lods[l];
				for (size_t i = 0; i < lod.positions.size(); i++)
				{
					int32 k = lod.toLod0[i];
					lod.positions[i] = lod.bindPositions[i] + (l0.positions[k] - l0.bindPositions[k]);
					Vec3 n = lod.bindNormals[i] + (l0.normals[k] - l0.bindNormals[k]);
					Vec3 unit;
					lod.normals[i] = TryNormalize(n, unit) ? unit : lod.bindNormals[i];
				}
			}
		}

		void RecomputeNormals(int32 first, int32 last)
		{
			auto& l0 = lods[0];
			ComputeGroupNormals(l0.positions, groupNormal);
			for (int32 i = 0; i < (int32)l0.positions.size(); i++)
			{
				int32 g = weldGroup[i];
				Vec3 now, then;
				if (!TryNormalize(groupNormal[g], now) || !TryNormalize(groupBindNormal[g], then))
				{
					continue;
				}
				// A group whose triangles did not move keeps the doll file's normals bit for bit, so EditedVertexCount and the makeovers count only the vertices the edit reached
				Vec3 unit;
				Vec3 newNormal = !Differs(now, then) ? l0.bindNormals[i] : (TryNormalize(l0.bindNormals[i] + (now - then), unit) ? unit : l0.bindNormals[i]);
				if (newNormal.x != l0.normals[i].x || newNormal.y != l0.normals[i].y || newNormal.z != l0.normals[i].z)
				{
					l0.normals[i] = newNormal;
					first = min(first, i);
					last = max(last, i);
				}
			}
			MarkChanged(first, last);
		}

		void MarkChanged(int32 first, int32 last)
		{
			if (last < first) return;
			revision++;
			areLodsStale = true;
			if (dirtyMax < dirtyMin)
			{
				dirtyMin = first;
				dirtyMax = last;
			}
			else
			{
				dirtyMin = min(dirtyMin, first);
				dirtyMax = max(dirtyMax, last);
			}
		}

		void MarkAllChanged()
		{
			MarkChanged(0, (int32)lods[0].positions.size() - 1);
		}

		cstr SubModelName() const override { return subModelName; }
		int32 LodCount() const override { return (int32)lods.size(); }
		int32 VertexCount(FaceLod lod) const override { return IsLod(lod) ? (int32)lods[lod.value].positions.size() : 0; }
		int32 TriangleCount() const override { return (int32)triangles.size(); }
		int32 SectionCount() const override { return sectionCount; }

		bool IsLod(FaceLod lod) const
		{
			return lod.value >= 0 && lod.value < (int32)lods.size();
		}

		const Vec3* Positions(FaceLod lod) const override
		{
			if (!IsLod(lod)) return nullptr;
			if (lod.value > 0) PropagateToLods();
			return lods[lod.value].positions.data();
		}

		const Vec3* Normals(FaceLod lod) const override
		{
			if (!IsLod(lod)) return nullptr;
			if (lod.value > 0) PropagateToLods();
			return lods[lod.value].normals.data();
		}

		const Vec3* BindPositions(FaceLod lod) const override { return IsLod(lod) ? lods[lod.value].bindPositions.data() : nullptr; }
		const Vec3* BindNormals(FaceLod lod) const override { return IsLod(lod) ? lods[lod.value].bindNormals.data() : nullptr; }

		void GetBindBounds(Vec3& minPoint, Vec3& maxPoint) const override
		{
			minPoint = boundsMin;
			maxPoint = boundsMax;
		}

		// ---- The seam ----

		int32 PinSeamWith(const ISubModel& neighbour, const FaceSeamSpec& spec) override
		{
			if (!(spec.weldTolerance > 0) || !(spec.falloff >= 0) || !isfinite(spec.weldTolerance) || !isfinite(spec.falloff))
			{
				Throw(0, "%s: bad seam spec, tolerance %g falloff %g", __ROCOCO_FUNCTION__, spec.weldTolerance, spec.falloff);
			}

			if (neighbour.GetLODCount() <= 0) return 0;

			auto vertices = neighbour.Lod(0).GetVertexArray();
			std::vector<Vec3> other(vertices.nElements);
			for (size_t i = 0; i < vertices.nElements; i++) other[i] = vertices.data[i].position;

			const auto& p0 = lods[0].bindPositions;
			int32 n0 = (int32)p0.size();
			std::vector<uint8> seam(n0, 0);
			std::vector<Vec3> seamPoints;

			if (!other.empty())
			{
				PointGrid grid(other.data(), (int32)other.size(), spec.weldTolerance);
				float tolSq = Square(spec.weldTolerance);
				for (int32 i = 0; i < n0; i++)
				{
					float dSq;
					if (grid.Nearest(p0[i], 1, dSq) >= 0 && dSq <= tolSq)
					{
						seam[i] = 1;
						seamPoints.push_back(p0[i]);
					}
				}
			}

			if (seamPoints.empty())
			{
				return 0;
			}

			isSeam = seam;
			seamVertexCount = (int32)seamPoints.size();

			float cellSize = max(spec.falloff, 0.001f);
			PointGrid seamGrid(seamPoints.data(), (int32)seamPoints.size(), cellSize);
			for (int32 i = 0; i < n0; i++)
			{
				if (isSeam[i])
				{
					pinWeights[i] = 0;
					continue;
				}

				float dSq;
				int32 k = seamGrid.Nearest(p0[i], 1, dSq);
				if (k < 0 || spec.falloff <= 0)
				{
					pinWeights[i] = 1.0f;
					continue;
				}

				float x = clamp(sqrtf(dSq) / spec.falloff, 0.0f, 1.0f);
				pinWeights[i] = x * x * (3.0f - 2.0f * x); // Smoothstep from the seam to the falloff distance
			}

			// The nodes respect the pins, so nodes that are already off 0 are given the new pins
			int32 first = n0, last = -1;
			ApplyNodes(first, last);
			if (last >= first) RecomputeNormals(first, last);

			return seamVertexCount;
		}

		int32 SeamVertexCount() const override { return seamVertexCount; }

		bool IsVertex(FaceVertexIndex v) const
		{
			return v.value >= 0 && v.value < (int32)pinWeights.size();
		}

		float PinWeight(FaceVertexIndex v) const override { return IsVertex(v) ? pinWeights[v.value] : 0.0f; }
		bool IsSeamVertex(FaceVertexIndex v) const override { return IsVertex(v) && isSeam[v.value] != 0; }

		// ---- Picking ----

		void SetSectionPickable(FaceSection section, bool isPickable) override
		{
			if (section.value >= 0 && section.value < sectionCount)
			{
				isSectionPickable[section.value] = isPickable;
			}
		}

		bool TryPick(cr_vec3 rayOrigin, cr_vec3 rayDirection, FacePick& pick) const override
		{
			if (!IsFinite(rayOrigin) || !IsFinite(rayDirection) || LengthSq(rayDirection) == 0)
			{
				return false;
			}

			const auto& p = lods[0].positions;
			const auto& n = lods[0].normals;
			float bestT = 0;
			int32 best = -1;
			Vec3 bestPoint{ 0,0,0 };
			for (int32 i = 0; i < (int32)triangles.size(); i++)
			{
				const auto& t = triangles[i];
				if (!isSectionPickable[t.section]) continue;

				// Front facing: the authored normals of the corners face the ray
				if (Dot(n[t.a] + n[t.b] + n[t.c], rayDirection) >= 0) continue;

				Rococo::Triangle tri{ p[t.a], p[t.b], p[t.c] };
				Collision c = CollideLineAndTriangle(tri, rayOrigin, rayDirection);
				if (c.contactType == ContactType_None || c.t <= 0) continue;

				if (best < 0 || c.t < bestT)
				{
					best = i;
					bestT = c.t;
					bestPoint = c.touchPoint;
				}
			}

			if (best < 0) return false;

			const auto& t = triangles[best];
			int32 corners[3] = { t.a, t.b, t.c };
			int32 nearest = t.a;
			for (int32 k : corners)
			{
				if (LengthSq(p[k] - bestPoint) < LengthSq(p[nearest] - bestPoint)) nearest = k;
			}

			// Barycentric weights of the hit, for the interpolated normal
			Vec3 v0 = p[t.b] - p[t.a], v1 = p[t.c] - p[t.a], v2 = bestPoint - p[t.a];
			float d00 = Dot(v0, v0), d01 = Dot(v0, v1), d11 = Dot(v1, v1), d20 = Dot(v2, v0), d21 = Dot(v2, v1);
			float denominator = d00 * d11 - d01 * d01;
			float wb = 0.3333f, wc = 0.3333f;
			if (denominator != 0)
			{
				wb = (d11 * d20 - d01 * d21) / denominator;
				wc = (d00 * d21 - d01 * d20) / denominator;
			}
			float wa = 1.0f - wb - wc;
			Vec3 normal = n[t.a] * wa + n[t.b] * wb + n[t.c] * wc;
			Vec3 unit;
			pick.normal = TryNormalize(normal, unit) ? unit : n[nearest];
			pick.point = bestPoint;
			pick.nearestVertex = FaceVertexIndex(nearest);
			pick.triangle = FaceTriangleIndex(best);
			pick.distance = bestT;
			return true;
		}

		// ---- Sculpting ----

		void SetMirrorPlane(const FaceMirrorPlane& plane) override
		{
			Vec3 unit;
			if (!IsFinite(plane.normal) || !isfinite(plane.offset) || !TryNormalize(plane.normal, unit))
			{
				Throw(0, "%s: the mirror normal must be finite and non zero", __ROCOCO_FUNCTION__);
			}

			// Scale the offset with the normal, so the plane is the same
			float scale = Length(plane.normal);
			mirror = FaceMirrorPlane{ unit, plane.offset / scale };
		}

		FaceMirrorPlane MirrorPlane() const override { return mirror; }

		Vec3 ReflectPoint(cr_vec3 p) const
		{
			float d = Dot(mirror.normal, p) - mirror.offset;
			return p - mirror.normal * (2.0f * d);
		}

		Vec3 ReflectDirection(cr_vec3 v) const
		{
			return v - mirror.normal * (2.0f * Dot(mirror.normal, v));
		}

		void PushUndo()
		{
			if ((int32)undo.size() >= MAX_UNDO)
			{
				undo.erase(undo.begin());
			}
			std::vector<float> offsets;
			offsets.reserve(nodes.size());
			for (const auto& node : nodes) offsets.push_back(node.offset);
			undo.push_back(Snapshot{ lods[0].positions, lods[0].normals, basePositions, std::move(offsets) });
		}

		void BeginStroke() override
		{
			PushUndo();
			isInStroke = true;
		}

		void EndStroke() override
		{
			isInStroke = false;
		}

		static float Falloff(float x, float hardness)
		{
			if (x >= 1.0f) return 0;
			float bell = 0.5f * (1.0f + cosf(PI * x));
			return bell + (1.0f - bell) * hardness;
		}

		int32 Displace(cr_vec3 centre, cr_vec3 displacement, const FaceBrush& brush) override
		{
			if (!IsFinite(centre) || !IsFinite(displacement))
			{
				Throw(0, "%s: centre and displacement must be finite", __ROCOCO_FUNCTION__);
			}

			float radius = clamp(isfinite(brush.radius) ? brush.radius : MIN_BRUSH_RADIUS, MIN_BRUSH_RADIUS, MAX_BRUSH_RADIUS);
			float strength = clamp(isfinite(brush.strength) ? brush.strength : 0.0f, 0.0f, 1.0f);
			float hardness = clamp(isfinite(brush.hardness) ? brush.hardness : 0.0f, 0.0f, 1.0f);
			if (strength == 0 || LengthSq(displacement) == 0) return 0;

			bool isOwnStroke = !isInStroke;
			if (isOwnStroke) PushUndo();

			Vec3 mirrorCentre = ReflectPoint(centre);
			Vec3 mirrorDisplacement = ReflectDirection(displacement);
			bool isMirrored = brush.isMirrored && LengthSq(mirrorCentre - centre) >= 0; // Always, but kept explicit

			auto& p = lods[0].positions;
			int32 moved = 0, first = (int32)p.size(), last = -1;
			for (int32 i = 0; i < (int32)p.size(); i++)
			{
				float w = pinWeights[i] * strength;
				if (w <= 0) continue;

				float w1 = Falloff(Length(p[i] - centre) / radius, hardness);
				float w2 = isMirrored ? Falloff(Length(p[i] - mirrorCentre) / radius, hardness) : 0.0f;
				if (w1 <= 0 && w2 <= 0) continue;

				// Where the stroke and its mirror image overlap, as at the middle of the face, they are blended, so a vertex on the plane moves in the plane
				Vec3 delta = (displacement * w1 + mirrorDisplacement * w2) * (max(w1, w2) / (w1 + w2));
				basePositions[i] = basePositions[i] + delta * w;
				p[i] = basePositions[i] + nodeField[i];
				moved++;
				first = min(first, i);
				last = max(last, i);
			}

			if (moved > 0)
			{
				RecomputeNormals(first, last);
			}
			else if (isOwnStroke)
			{
				undo.pop_back();
			}

			return moved;
		}

		int32 ApplyOffsets(const Vec3* offsets, int32 count, bool respectPins) override
		{
			auto& p = lods[0].positions;
			if (count < 0 || count > (int32)p.size() || (count > 0 && offsets == nullptr))
			{
				Throw(0, "%s: %d offsets given for %d vertices", __ROCOCO_FUNCTION__, count, (int32)p.size());
			}

			for (int32 i = 0; i < count; i++)
			{
				if (!IsFinite(offsets[i])) Throw(0, "%s: offset %d is not finite", __ROCOCO_FUNCTION__, i);
			}

			if (!isInStroke) PushUndo();

			int32 moved = 0, first = count, last = -1;
			for (int32 i = 0; i < count; i++)
			{
				float w = respectPins ? pinWeights[i] : 1.0f;
				if (w <= 0 || LengthSq(offsets[i]) == 0) continue;
				basePositions[i] = basePositions[i] + offsets[i] * w;
				p[i] = basePositions[i] + nodeField[i];
				moved++;
				first = min(first, i);
				last = max(last, i);
			}

			if (moved > 0) RecomputeNormals(first, last);
			else if (!isInStroke) undo.pop_back();
			return moved;
		}

		// ---- Nodes ----

		bool IsNode(FaceNodeIndex index) const
		{
			return index.value >= 0 && index.value < (int32)nodes.size();
		}

		FaceNodeIndex AddNode(const FaceNodeSpec& spec) override
		{
			cstr name = spec.name ? spec.name : "";
			if (!IsNodeName(name))
			{
				Throw(0, "%s: '%s' is not a node name. Use letters, digits, _ . and -", __ROCOCO_FUNCTION__, name);
			}

			if (FindNode(name))
			{
				Throw(0, "%s: the face already has a node %s", __ROCOCO_FUNCTION__, name);
			}

			int32 bone = -1;
			for (int32 b = 0; b < (int32)boneNames.size(); b++)
			{
				if (spec.boneName && EqI(boneNames[b].c_str(), spec.boneName))
				{
					bone = b;
					break;
				}
			}

			if (bone < 0)
			{
				Throw(0, "%s: node %s: the sub model %s has no bone %s", __ROCOCO_FUNCTION__, name, subModelName.c_str(), spec.boneName ? spec.boneName : "<null>");
			}

			Vec3 axis;
			if (!IsFinite(spec.axis) || !TryNormalize(spec.axis, axis))
			{
				Throw(0, "%s: node %s: the axis must be finite and non zero", __ROCOCO_FUNCTION__, name);
			}

			if (!isfinite(spec.minOffset) || !isfinite(spec.maxOffset) || spec.minOffset > 0 || spec.maxOffset < 0)
			{
				Throw(0, "%s: node %s: the range %g to %g must be finite and include 0", __ROCOCO_FUNCTION__, name, spec.minOffset, spec.maxOffset);
			}

			if (!isfinite(spec.pickRadius) || spec.pickRadius <= 0)
			{
				Throw(0, "%s: node %s: the pick radius must be more than 0", __ROCOCO_FUNCTION__, name);
			}

			// The bone and its descendants: a bone is in the subtree if the bone is among it and its ancestors. Parents come before their children, so a walk up ends within the bone count
			int32 boneCount = (int32)boneNames.size();
			std::vector<uint8> isInSubtree(boneCount, 0);
			for (int32 b = 0; b < boneCount; b++)
			{
				int32 a = b;
				for (int32 steps = 0; a >= 0 && a < boneCount && steps <= boneCount; steps++, a = boneParents[a])
				{
					if (a == bone)
					{
						isInSubtree[b] = 1;
						break;
					}
				}
			}

			Node node;
			node.name = name;
			node.bone = bone;
			node.axis = axis;
			node.minOffset = spec.minOffset;
			node.maxOffset = spec.maxOffset;
			node.pickRadius = spec.pickRadius;

			// Linear blend skinning of a bone that translates by d, its descendants with it, moves a vertex by d times the sum of its weights on them
			int32 n0 = (int32)lod0InfluenceStart.size() - 1;
			for (int32 i = 0; i < n0; i++)
			{
				int32 sum = 0;
				for (int32 k = lod0InfluenceStart[i]; k < lod0InfluenceStart[i + 1]; k++)
				{
					const auto& influence = lod0Influences[k];
					if (influence.boneId >= 0 && influence.boneId < boneCount && isInSubtree[influence.boneId])
					{
						sum += influence.weight;
					}
				}

				if (sum > 0)
				{
					node.vertices.push_back(NodeVertex{ i, min(1.0f, sum / 65535.0f) });
				}
			}

			if (node.vertices.empty())
			{
				Throw(0, "%s: node %s: no vertex of LOD0 of %s has weight on bone %s or its descendants, so the node would move nothing", __ROCOCO_FUNCTION__, name, subModelName.c_str(), boneNames[bone].c_str());
			}

			nodes.push_back(std::move(node));
			return FaceNodeIndex((int32)nodes.size() - 1);
		}

		int32 NodeCount() const override
		{
			return (int32)nodes.size();
		}

		Vec3 NodePosition(const Node& node) const
		{
			Vec3 origin = node.bone < (int32)boneBindOrigins.size() ? boneBindOrigins[node.bone] : Vec3{ 0, 0, 0 };
			return origin + node.axis * node.offset;
		}

		bool TryGetNode(FaceNodeIndex index, FaceNode& result) const override
		{
			if (!IsNode(index)) return false;
			const Node& node = nodes[index.value];
			result.name = node.name.c_str();
			result.boneName = boneNames[node.bone].c_str();
			result.axis = node.axis;
			result.minOffset = node.minOffset;
			result.maxOffset = node.maxOffset;
			result.pickRadius = node.pickRadius;
			result.offset = node.offset;
			result.bindOrigin = node.bone < (int32)boneBindOrigins.size() ? boneBindOrigins[node.bone] : Vec3{ 0, 0, 0 };
			result.position = NodePosition(node);
			result.vertexCount = (int32)node.vertices.size();
			return true;
		}

		FaceNodeIndex FindNode(cstr name) const override
		{
			if (name == nullptr) return FaceNodeIndex::Invalid();
			for (int32 k = 0; k < (int32)nodes.size(); k++)
			{
				if (EqI(nodes[k].name.c_str(), name)) return FaceNodeIndex(k);
			}
			return FaceNodeIndex::Invalid();
		}

		// Makes the node field afresh from the offsets of the nodes, and the positions of LOD0 the base plus the field wherever the field changed, widening first to last over them
		void ApplyNodes(int32& first, int32& last)
		{
			int32 n0 = (int32)nodeField.size();
			std::vector<Vec3> field(n0, Vec3{ 0, 0, 0 });
			for (const auto& node : nodes)
			{
				if (node.offset == 0) continue;
				for (const auto& nv : node.vertices)
				{
					field[nv.vertex] = field[nv.vertex] + node.axis * (node.offset * nv.weight * pinWeights[nv.vertex]);
				}
			}

			auto& p = lods[0].positions;
			for (int32 i = 0; i < n0; i++)
			{
				if (Differs(field[i], nodeField[i]))
				{
					nodeField[i] = field[i];
					p[i] = basePositions[i] + field[i];
					first = min(first, i);
					last = max(last, i);
				}
			}
		}

		float SetNodeOffset(FaceNodeIndex index, float offset) override
		{
			if (!IsNode(index))
			{
				Throw(0, "%s: there is no node %d", __ROCOCO_FUNCTION__, index.value);
			}

			if (!isfinite(offset))
			{
				Throw(0, "%s: the offset of node %s must be finite", __ROCOCO_FUNCTION__, nodes[index.value].name.c_str());
			}

			Node& node = nodes[index.value];
			float value = clamp(offset, node.minOffset, node.maxOffset);
			if (value == node.offset) return value;

			if (!isInStroke) PushUndo();

			node.offset = value;

			int32 first = (int32)nodeField.size(), last = -1;
			ApplyNodes(first, last);
			if (last >= first)
			{
				RecomputeNormals(first, last);
			}
			else
			{
				revision++; // Nothing moved, as every vertex of the node is pinned, but the makeover has changed
			}

			return value;
		}

		bool TryPickNode(cr_vec3 rayOrigin, cr_vec3 rayDirection, FaceNodeIndex& result) const override
		{
			float dirSq = LengthSq(rayDirection);
			if (!IsFinite(rayOrigin) || !IsFinite(rayDirection) || dirSq <= 0) return false;

			float bestT = 0;
			int32 best = -1;
			for (int32 k = 0; k < (int32)nodes.size(); k++)
			{
				Vec3 centre = NodePosition(nodes[k]);
				float t = Dot(centre - rayOrigin, rayDirection) / dirSq;
				if (t < 0) continue;
				Vec3 nearest = rayOrigin + rayDirection * t;
				if (LengthSq(centre - nearest) > Square(nodes[k].pickRadius)) continue;
				if (best < 0 || t < bestT)
				{
					best = k;
					bestT = t;
				}
			}

			if (best < 0) return false;
			result = FaceNodeIndex(best);
			return true;
		}

		bool HasNodeOffsets() const
		{
			for (const auto& node : nodes)
			{
				if (node.offset != 0) return true;
			}
			return false;
		}

		bool Undo() override
		{
			if (undo.empty()) return false;
			lods[0].positions = undo.back().positions;
			lods[0].normals = undo.back().normals;
			basePositions = undo.back().basePositions;
			for (size_t k = 0; k < nodes.size() && k < undo.back().nodeOffsets.size(); k++)
			{
				nodes[k].offset = undo.back().nodeOffsets[k];
			}
			undo.pop_back();

			// The snapshot's positions are its base plus its node field, which this makes the field again
			int32 first = (int32)nodeField.size(), last = -1;
			ApplyNodes(first, last);
			ComputeGroupNormals(lods[0].positions, groupNormal);
			MarkAllChanged();
			return true;
		}

		int32 UndoDepth() const override { return (int32)undo.size(); }

		void Reset() override
		{
			PushUndo();
			lods[0].positions = lods[0].bindPositions;
			lods[0].normals = lods[0].bindNormals;
			basePositions = lods[0].bindPositions;
			nodeField.assign(nodeField.size(), Vec3{ 0, 0, 0 });
			for (auto& node : nodes) node.offset = 0;
			groupNormal = groupBindNormal;
			MarkAllChanged();
		}

		static bool Differs(cr_vec3 a, cr_vec3 b)
		{
			return a.x != b.x || a.y != b.y || a.z != b.z;
		}

		bool IsEdited(int32 i) const
		{
			const auto& l0 = lods[0];
			return Differs(l0.positions[i], l0.bindPositions[i]) || Differs(l0.normals[i], l0.bindNormals[i]);
		}

		int32 EditedVertexCount() const override
		{
			int32 count = 0;
			for (int32 i = 0; i < (int32)lods[0].positions.size(); i++)
			{
				if (IsEdited(i)) count++;
			}
			return count;
		}

		int64 Revision() const override { return revision; }

		// ---- The GPU ----

		void AttachRenderer(IFacialModellingRenderer* newRenderer) override
		{
			if (renderer && bufferId)
			{
				renderer->DestroyFaceBuffer(bufferId);
			}

			renderer = nullptr;
			bufferId = FaceBufferId();

			if (newRenderer)
			{
				FaceBufferId id = newRenderer->CreateFaceBuffer((int32)lods[0].positions.size());
				if (!id)
				{
					Throw(0, "%s: the renderer gave buffer id 0", __ROCOCO_FUNCTION__);
				}
				renderer = newRenderer;
				bufferId = id;
				flushedRevision = -1;
				dirtyMin = 0;
				dirtyMax = (int32)lods[0].positions.size() - 1;
			}
		}

		FaceBufferId BufferId() const override { return bufferId; }

		bool IsDirty() const override
		{
			return renderer != nullptr && (flushedRevision != revision);
		}

		bool Flush() override
		{
			if (!IsDirty()) return false;

			FaceVertexStream stream;
			stream.positions = lods[0].positions.data();
			stream.normals = lods[0].normals.data();
			stream.vertexCount = (int32)lods[0].positions.size();
			if (dirtyMax < dirtyMin)
			{
				stream.firstDirtyVertex = 0;
				stream.dirtyVertexCount = 0;
			}
			else
			{
				stream.firstDirtyVertex = dirtyMin;
				stream.dirtyVertexCount = dirtyMax - dirtyMin + 1;
			}

			renderer->UpdateFaceBuffer(bufferId, stream);
			flushedRevision = revision;
			dirtyMin = 0;
			dirtyMax = -1;
			return true;
		}

		// ---- Makeovers ----

		void WriteMakeover(StringBuilder& sb, cstr sourceDoll) const override
		{
			const auto& l0 = lods[0];

			// The vertex edits are of the base layer, without the nodes, which the offsets put back. With a node off 0 the normals are recomputed as the makeover loads, so only moved vertices are written
			bool hasNodeOffsets = HasNodeOffsets();
			auto isWritten = [&](int32 i)
			{
				return Differs(basePositions[i], l0.bindPositions[i]) || (!hasNodeOffsets && Differs(l0.normals[i], l0.bindNormals[i]));
			};

			int32 edits = 0;
			for (int32 i = 0; i < (int32)l0.positions.size(); i++)
			{
				if (isWritten(i)) edits++;
			}

			sb << "(" << MAKEOVER_ROOT << " (Version 1.0.0.0) (Units metres)\n";
			sb << " (Source \"";
			AppendEscapedSexyString(sb, sourceDoll ? sourceDoll : "");
			sb << "\")\n";
			sb.AppendFormat(" (SubModel %s)\n", subModelName.c_str());
			sb.AppendFormat(" (LOD 0 (Vertices %d)\n", (int32)l0.positions.size());
			sb.AppendFormat("  (Edits %d\n", edits);
			for (int32 i = 0; i < (int32)l0.positions.size(); i++)
			{
				if (!isWritten(i)) continue;
				const Vec3& p = basePositions[i];
				const Vec3& n = l0.normals[i];
				sb.AppendFormat("   (E %d %.9g %.9g %.9g %.9g %.9g %.9g)\n", i, p.x, p.y, p.z, n.x, n.y, n.z);
			}
			sb << "  )\n )\n";

			sb.AppendFormat(" (Nodes %d", (int32)nodes.size());
			for (const auto& node : nodes)
			{
				sb.AppendFormat("\n  (N %s %.9g)", node.name.c_str(), node.offset);
			}
			sb << ")\n)\n";
		}

		void SaveMakeover(crwstr sysPath, cstr sourceDoll) const override
		{
			if (sysPath == nullptr || *sysPath == 0)
			{
				Throw(0, "%s: blank path", __ROCOCO_FUNCTION__);
			}

			AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(4096);
			WriteMakeover(dsb->Builder(), sourceDoll);

			MakeFolders(sysPath);

			auto& sb = dsb->Builder();
			IO::SaveAsciiTextFile(IO::TargetDirectory_Root, sysPath, *sb);
		}

		static int32 GetInt(cr_sex s, cstr what)
		{
			if (!IsAtomic(s)) Throw(s, "Expecting an integer for %s", what);
			cstr text = s.c_str();
			char* end = nullptr;
			long value = strtol(text, &end, 10);
			if (end == text || *end != 0) Throw(s, "Expecting an integer for %s", what);
			return (int32)value;
		}

		static float GetFloat(cr_sex s, cstr what)
		{
			if (!IsAtomic(s)) Throw(s, "Expecting a number for %s", what);
			cstr text = s.c_str();
			char* end = nullptr;
			double value = strtod(text, &end);
			if (end == text || *end != 0 || !isfinite(value)) Throw(s, "Expecting a finite number for %s", what);
			return (float)value;
		}

		static void Expect(cr_sex s, int32 index, cstr keyword)
		{
			if (index >= s.NumberOfElements() || !IsAtomic(s[index]) || !Eq(s[index].c_str(), keyword))
			{
				Throw(s, "Expecting %s", keyword);
			}
		}

		static const ISExpression& Child(cr_sex root, cstr keyword)
		{
			for (int32 i = 1; i < root.NumberOfElements(); i++)
			{
				cr_sex s = root[i];
				if (IsCompound(s) && s.NumberOfElements() > 0 && IsAtomic(s[0]) && Eq(s[0].c_str(), keyword))
				{
					return s;
				}
			}
			Throw(root, "Expecting (%s ...)", keyword);
		}

		static const ISExpression* FindChild(cr_sex root, cstr keyword)
		{
			for (int32 i = 1; i < root.NumberOfElements(); i++)
			{
				cr_sex s = root[i];
				if (IsCompound(s) && s.NumberOfElements() > 0 && IsAtomic(s[0]) && Eq(s[0].c_str(), keyword))
				{
					return &s;
				}
			}
			return nullptr;
		}

		void ApplyMakeover(cr_sex root)
		{
			if (!IsCompound(root) || root.NumberOfElements() < 1)
			{
				Throw(root, "Expecting (%s ...)", MAKEOVER_ROOT);
			}

			Expect(root, 0, MAKEOVER_ROOT);

			cr_sex sSub = Child(root, "SubModel");
			if (sSub.NumberOfElements() != 2 || !IsAtomic(sSub[1])) Throw(sSub, "Expecting (SubModel <name>)");
			if (!Eq(sSub[1].c_str(), subModelName.c_str()))
			{
				Throw(sSub, "The makeover is of sub model %s, not %s", sSub[1].c_str(), subModelName.c_str());
			}

			cr_sex sLod = Child(root, "LOD");
			if (sLod.NumberOfElements() != 4) Throw(sLod, "Expecting (LOD 0 (Vertices <n>) (Edits <n> ...))");
			if (GetInt(sLod[1], "LOD index") != 0) Throw(sLod[1], "Only LOD 0 is edited");

			cr_sex sVertices = sLod[2];
			Expect(sVertices, 0, "Vertices");
			if (sVertices.NumberOfElements() != 2) Throw(sVertices, "Expecting (Vertices <n>)");
			int32 nVertices = GetInt(sVertices[1], "Vertices");
			auto& l0 = lods[0];
			if (nVertices != (int32)l0.positions.size())
			{
				Throw(sVertices, "The makeover has %d vertices, the face %d", nVertices, (int32)l0.positions.size());
			}

			cr_sex sEdits = sLod[3];
			Expect(sEdits, 0, "Edits");
			if (sEdits.NumberOfElements() < 2) Throw(sEdits, "Expecting (Edits <n> (E ...)...)");
			int32 nEdits = GetInt(sEdits[1], "Edits");
			if (nEdits != sEdits.NumberOfElements() - 2) Throw(sEdits, "Expecting %d edits, found %d", nEdits, sEdits.NumberOfElements() - 2);

			// Read all first, so a bad file leaves the face as it was
			std::vector<Vec3> newPositions = l0.bindPositions;
			std::vector<Vec3> newNormals = l0.bindNormals;
			for (int32 i = 0; i < nEdits; i++)
			{
				cr_sex e = sEdits[i + 2];
				if (!IsCompound(e) || e.NumberOfElements() != 8) Throw(e, "Expecting (E <vertex> px py pz nx ny nz)");
				Expect(e, 0, "E");
				int32 v = GetInt(e[1], "vertex");
				if (v < 0 || v >= nVertices) Throw(e[1], "Vertex %d is out of range", v);
				newPositions[v] = Vec3{ GetFloat(e[2], "px"), GetFloat(e[3], "py"), GetFloat(e[4], "pz") };
				newNormals[v] = Vec3{ GetFloat(e[5], "nx"), GetFloat(e[6], "ny"), GetFloat(e[7], "nz") };
			}

			// The nodes, optional, as a makeover of a face with no nodes has none
			std::vector<float> newOffsets(nodes.size(), 0.0f);
			if (const ISExpression* sNodes = FindChild(root, "Nodes"))
			{
				if (sNodes->NumberOfElements() < 2) Throw(*sNodes, "Expecting (Nodes <n> (N <name> <offset>)...)");
				int32 nNodes = GetInt((*sNodes)[1], "Nodes");
				if (nNodes != sNodes->NumberOfElements() - 2) Throw(*sNodes, "Expecting %d nodes, found %d", nNodes, sNodes->NumberOfElements() - 2);
				for (int32 i = 0; i < nNodes; i++)
				{
					cr_sex sNode = (*sNodes)[i + 2];
					if (!IsCompound(sNode) || sNode.NumberOfElements() != 3 || !IsAtomic(sNode[1])) Throw(sNode, "Expecting (N <name> <offset>)");
					Expect(sNode, 0, "N");
					float offset = GetFloat(sNode[2], "offset");
					FaceNodeIndex k = FindNode(sNode[1].c_str());
					if (k)
					{
						newOffsets[k.value] = clamp(offset, nodes[k.value].minOffset, nodes[k.value].maxOffset);
					}
				}
			}

			PushUndo();
			basePositions = newPositions;
			l0.positions.swap(newPositions);
			l0.normals.swap(newNormals);
			nodeField.assign(nodeField.size(), Vec3{ 0, 0, 0 });
			for (size_t k = 0; k < nodes.size(); k++) nodes[k].offset = newOffsets[k];

			int32 first = (int32)nodeField.size(), last = -1;
			ApplyNodes(first, last);
			if (last >= first) RecomputeNormals(first, last);
			else ComputeGroupNormals(l0.positions, groupNormal);
			MarkAllChanged();
		}

		void LoadMakeoverFromString(cstr text, size_t length, cstr sourceName) override
		{
			if (text == nullptr) Throw(0, "%s: null text", __ROCOCO_FUNCTION__);
			if (length > 0x7FFFFFFF) Throw(0, "%s: %s is too long", __ROCOCO_FUNCTION__, sourceName);

			AutoFree<IAllocatorSupervisor> allocator = Memory::CreateBlockAllocator(64, 0, "FaceMakeover");
			Auto<ISParser> parser = CreateSexParser_2_0(*allocator);
			Auto<ISourceCode> src = parser->ProxySourceBuffer(text, (int32)length, { 1,1 }, sourceName ? sourceName : "<makeover>");
			try
			{
				Auto<ISParserTree> tree = parser->CreateTree(*src);
				cr_sex root = tree->Root();
				if (root.NumberOfElements() != 1)
				{
					Throw(root, "Expecting one (%s ...) in the file", MAKEOVER_ROOT);
				}
				ApplyMakeover(root[0]);
			}
			catch (ParseException& ex)
			{
				Throw(0, "Error %s. Line %d Pos %d to Line %d Pos %d\n%s", sourceName, ex.Start().y, ex.Start().x, ex.End().y, ex.End().x, ex.Message());
			}
		}

		void LoadMakeover(crwstr sysPath) override
		{
			struct : IStringPopulator
			{
				HString text;
				void Populate(cstr s) override
				{
					text = s;
				}
			} populator;

			IO::LoadAsciiTextFile(populator, sysPath);
			U8FilePath name;
			Assign(name, sysPath);
			LoadMakeoverFromString(populator.text.c_str(), populator.text.length(), name);
		}
	};
}

namespace Rococo::Face
{
	ROCOCO_FACE_API IFaceSculptSupervisor* CreateFaceSculpt(const ISubModel& face)
	{
		return new FaceSculpt(face);
	}

	ROCOCO_FACE_API cstr GetMakeoverExtension()
	{
		return MAKEOVER_EXTENSION;
	}

	ROCOCO_FACE_API int32 ForEachMakeover(crwstr sysFolder, IEventCallback<cstr>& onFileName)
	{
		if (sysFolder == nullptr || *sysFolder == 0) return 0;

		struct : IEventCallback<IO::FileItemData>
		{
			std::vector<HString> names;
			void OnEvent(IO::FileItemData& item) override
			{
				if (item.isDirectory) return;
				U8FilePath u8;
				Assign(u8, item.itemRelContainer);
				if (EndsWith(u8, MAKEOVER_EXTENSION))
				{
					names.push_back(HString(u8.buf));
				}
			}
		} onFile;

		try
		{
			IO::ForEachFileInDirectory(sysFolder, onFile, false);
		}
		catch (IException&)
		{
			// A folder that does not exist has no makeovers
			return 0;
		}

		std::sort(onFile.names.begin(), onFile.names.end(), [](const HString& a, const HString& b) { return strcmp(a.c_str(), b.c_str()) < 0; });
		for (auto& name : onFile.names)
		{
			cstr s = name.c_str();
			onFileName.OnEvent(s);
		}
		return (int32)onFile.names.size();
	}
}
