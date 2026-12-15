// Derived dolls: a copy of a doll that keeps only the triangles of some of its bones, such as the arms and legs for a first person view. See CreateFilteredDoll in rococo.dolls.h
#include <rococo.dolls.h>
#include <rococo.strings.h>
#include <rococo.hashtable.h>
#include <rococo.maths.h>
#include <vector>
#include <memory>
#include <unordered_map>
#include <algorithm>
#include <initializer_list>
#include <math.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>

using namespace Rococo::Strings;
using namespace Rococo::Dolls::Geometry;

namespace Rococo::Dolls::Filtering
{
	// rococo.maths.h has a Rococo::Triangle of three positions. Here a triangle is three vertex indices
	using Triangle = Rococo::Dolls::Geometry::Triangle;
	using Vertex = Rococo::Dolls::Geometry::Vertex;

	struct FilteredSection final : ISection
	{
		int32 materialIndex = 0;
		std::vector<Triangle> triangles;

		int32 MaterialIndex() const override
		{
			return materialIndex;
		}

		ArrayInternal<Triangle> GetTriangleArray() const override
		{
			return { triangles.data(), triangles.size() };
		}
	};

	struct FilteredLod final : ILod
	{
		std::vector<Vertex> vertices;
		std::vector<FilteredSection> sections;

		ArrayInternal<Vertex> GetVertexArray() const override
		{
			return { vertices.data(), vertices.size() };
		}

		int32 GetSectionCount() const override
		{
			return (int32)sections.size();
		}

		const ISection& GetSection(int32 index) const override
		{
			size_t i = (size_t)index;
			if (i >= sections.size())
			{
				Throw(0, "FilteredLod: bad section index %d", index);
			}
			return sections[i];
		}
	};

	struct FilteredSubModel final : ISubModel
	{
		HString name;

		// The keys persist the bone names, and the bones point to the keys, so the doll owns its bone names and does not depend on the source doll
		stringmap<int32> boneNameToIndex;
		std::vector<Bone> bones;
		std::vector<FilteredLod> lods;

		cstr Name() const override
		{
			return name;
		}

		int32 GetBoneIndex(cstr boneName) const override
		{
			auto i = boneNameToIndex.find(boneName);
			return i != boneNameToIndex.end() ? i->second : -1;
		}

		int32 GetLODCount() const override
		{
			return (int32)lods.size();
		}

		const ILod& Lod(int32 index) const override
		{
			size_t i = (size_t)index;
			if (i >= lods.size())
			{
				Throw(0, "FilteredSubModel %s: bad LOD index %d", name.c_str(), index);
			}
			return lods[i];
		}

		ArrayInternal<Bone> GetBoneArray() const override
		{
			return { bones.data(), bones.size() };
		}
	};

	struct FilteredDoll final : IDollModelSupervisor
	{
		IdDollModel id;
		HString name;
		// Heap sub models, so that neither filtering nor resizing the array moves one, and the bone names that its bones point to stay put
		std::vector<std::unique_ptr<FilteredSubModel>> subModels;

		FilteredDoll(IdDollModel _id, cstr _name) : id(_id), name(_name)
		{
		}

		IdDollModel Id() const override
		{
			return id;
		}

		cstr Name() const override
		{
			return name;
		}

		int32 SubModelCount() const override
		{
			return (int32)subModels.size();
		}

		const ISubModel& GetSubModel(int32 index) const override
		{
			size_t i = (size_t)index;
			if (i >= subModels.size())
			{
				Throw(0, "FilteredDoll %s: bad sub model index %d", name.c_str(), index);
			}
			return *subModels[i];
		}

		void Free() override
		{
			delete this;
		}
	};

	[[nodiscard]] static bool IsDropped(cstr subModelName, const FilteredDollSpec& spec)
	{
		for (size_t i = 0; i < spec.dropSubModels.nElements; i++)
		{
			if (Eq(spec.dropSubModels.data[i], subModelName))
			{
				return true;
			}
		}

		return false;
	}

	[[nodiscard]] static int32 FindSubModelIndex(const IDollModel& doll, cstr subModelName)
	{
		for (int32 i = 0; i < doll.SubModelCount(); i++)
		{
			if (Eq(doll.GetSubModel(i).Name(), subModelName))
			{
				return i;
			}
		}

		return -1;
	}

	static void ValidateSpec(const IDollModel& source, cstr name, const FilteredDollSpec& spec)
	{
		if (name == nullptr || *name == 0)
		{
			Throw(0, "CreateFilteredDoll(%s): blank name", source.Name());
		}

		if (spec.keepRootBones.nElements == 0 || spec.keepRootBones.data == nullptr)
		{
			Throw(0, "CreateFilteredDoll(%s): no root bones to keep", name);
		}

		for (size_t i = 0; i < spec.keepRootBones.nElements; i++)
		{
			cstr bone = spec.keepRootBones.data[i];
			if (bone == nullptr || *bone == 0)
			{
				Throw(0, "CreateFilteredDoll(%s): root bone %llu is blank", name, (unsigned long long)i);
			}
		}

		if (spec.cullRootBones.nElements > 0 && spec.cullRootBones.data == nullptr)
		{
			Throw(0, "CreateFilteredDoll(%s): null cull bone array", name);
		}

		for (size_t i = 0; i < spec.cullRootBones.nElements; i++)
		{
			cstr bone = spec.cullRootBones.data[i];
			if (bone == nullptr || *bone == 0)
			{
				Throw(0, "CreateFilteredDoll(%s): cull bone %llu is blank", name, (unsigned long long)i);
			}

			for (size_t j = 0; j < spec.keepRootBones.nElements; j++)
			{
				if (Eq(bone, spec.keepRootBones.data[j]))
				{
					Throw(0, "CreateFilteredDoll(%s): the bone '%s' is both kept and culled", name, bone);
				}
			}
		}

		if (!isfinite(spec.weightThreshold) || spec.weightThreshold < 0.0f || spec.weightThreshold > 1.0f)
		{
			Throw(0, "CreateFilteredDoll(%s): the weight threshold %g is not in the range [0, 1]", name, spec.weightThreshold);
		}

		if (spec.dropSubModels.nElements > 0 && spec.dropSubModels.data == nullptr)
		{
			Throw(0, "CreateFilteredDoll(%s): null sub model array", name);
		}

		for (size_t i = 0; i < spec.dropSubModels.nElements; i++)
		{
			cstr subModelName = spec.dropSubModels.data[i];
			if (subModelName == nullptr || FindSubModelIndex(source, subModelName) < 0)
			{
				Throw(0, "CreateFilteredDoll(%s): doll %s has no sub model '%s' to drop", name, source.Name(), subModelName ? subModelName : "<null>");
			}
		}

		int32 nKept = 0;
		for (int32 i = 0; i < source.SubModelCount(); i++)
		{
			if (!IsDropped(source.GetSubModel(i).Name(), spec))
			{
				nKept++;
			}
		}

		if (nKept == 0)
		{
			Throw(0, "CreateFilteredDoll(%s): every sub model of %s would be dropped", name, source.Name());
		}
	}

	// True if any sub model of the doll has a bone of this name, so the doll's skeleton as a whole has it
	[[nodiscard]] static bool DollHasBone(const IDollModel& doll, cstr boneName)
	{
		for (int32 i = 0; i < doll.SubModelCount(); i++)
		{
			if (doll.GetSubModel(i).GetBoneIndex(boneName) >= 0)
			{
				return true;
			}
		}

		return false;
	}

	// Every kept and culled root has to be a bone of some sub model of the doll, so a misspelt name is rejected.
	// A sub model that lacks the bone is fine: it has nothing to keep or cull for it
	static void ValidateRootBones(const IDollModel& source, cstr name, const FilteredDollSpec& spec)
	{
		struct NamedList
		{
			const ArrayInternal<cstr>& names;
			cstr kind;
		};

		const NamedList lists[2] = { { spec.keepRootBones, "root bone" }, { spec.cullRootBones, "cull bone" } };

		for (const NamedList& list : lists)
		{
			for (size_t i = 0; i < list.names.nElements; i++)
			{
				cstr boneName = list.names.data[i];
				if (!DollHasBone(source, boneName))
				{
					Throw(0, "CreateFilteredDoll(%s): no sub model of doll %s has the %s '%s'", name, source.Name(), list.kind, boneName);
				}
			}
		}
	}

	// isKept[bone] is 1 if the nearest bone, among the bone and its ancestors, that is a keep or cull root of the spec is a keep root. A parent always precedes its children in a doll, so one pass in bone order decides every bone.
	// A keep or cull root that this sub model does not have is skipped. ValidateRootBones has already checked that some sub model of the doll has it
	[[nodiscard]] static std::vector<uint8> MarkKeptBones(const ISubModel& subModel, const FilteredDollSpec& spec)
	{
		auto bones = subModel.GetBoneArray();

		enum : uint8 { INHERIT = 0, KEEP = 1, CULL = 2 };
		std::vector<uint8> roots(bones.nElements, INHERIT);

		auto markRoots = [&](const ArrayInternal<cstr>& names, uint8 mark)
		{
			for (size_t i = 0; i < names.nElements; i++)
			{
				int32 root = subModel.GetBoneIndex(names.data[i]);
				if (root >= 0 && (size_t)root < bones.nElements)
				{
					roots[root] = mark;
				}
			}
		};

		markRoots(spec.keepRootBones, KEEP);
		markRoots(spec.cullRootBones, CULL);

		std::vector<uint8> isKept(bones.nElements, 0);

		for (size_t i = 0; i < bones.nElements; i++)
		{
			if (roots[i] != INHERIT)
			{
				isKept[i] = roots[i] == KEEP ? 1 : 0;
				continue;
			}

			int32 parent = bones.data[i].parentBoneId;
			if (parent >= 0 && (size_t)parent < i)
			{
				isKept[i] = isKept[parent];
			}
		}

		return isKept;
	}

	// The fraction of the influence weight of the vertex that is on kept bones, from 0 to 1.
	// The renderer skins with the four heaviest influences (Skinning::SelectTopInfluences), but all of them are scored here, so a vertex is classified by its whole weight.
	// As in SelectTopInfluences a vertex with no weight is treated as fully on bone 0
	[[nodiscard]] static float ScoreVertex(const Vertex& v, const std::vector<uint8>& isKept)
	{
		int64 total = 0;
		int64 kept = 0;

		for (int32 k = 0; k < Vertex::MAX_INFLUENCES; k++)
		{
			const Influence& influence = v.influences[k];
			if (influence.weight <= 0)
			{
				continue;
			}

			total += influence.weight;

			if (influence.boneId >= 0 && (size_t)influence.boneId < isKept.size() && isKept[influence.boneId])
			{
				kept += influence.weight;
			}
		}

		if (total == 0)
		{
			return (!isKept.empty() && isKept[0]) ? 1.0f : 0.0f;
		}

		return (float)((double)kept / (double)total);
	}

	// ---- Capping the cut

	// A vertex position as a key, so that vertices split for UV or normal seams, which share a position, are one point of the surface. -0 and +0 are the same point
	struct PositionKey
	{
		uint32 x, y, z;

		bool operator == (const PositionKey& other) const
		{
			return x == other.x && y == other.y && z == other.z;
		}
	};

	struct PositionKeyHash
	{
		size_t operator()(const PositionKey& k) const
		{
			uint64 h = 1469598103934665603ULL;
			for (uint32 v : { k.x, k.y, k.z })
			{
				h ^= v;
				h *= 1099511628211ULL;
			}
			return (size_t)h;
		}
	};

	[[nodiscard]] static uint32 FloatBits(float f)
	{
		if (f == 0.0f)
		{
			f = 0.0f;
		}

		uint32 bits;
		memcpy(&bits, &f, sizeof bits);
		return bits;
	}

	[[nodiscard]] static PositionKey ToKey(cr_vec3 p)
	{
		return { FloatBits(p.x), FloatBits(p.y), FloatBits(p.z) };
	}

	// Gives each distinct position of the vertices a point index, from 0
	[[nodiscard]] static std::vector<int32> WeldByPosition(const ArrayInternal<Vertex>& vertices, OUT int32& nPoints)
	{
		std::unordered_map<PositionKey, int32, PositionKeyHash> points;
		points.reserve(vertices.nElements);

		std::vector<int32> pointOf(vertices.nElements);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			auto entry = points.emplace(ToKey(vertices.data[i].position), (int32)points.size());
			pointOf[i] = entry.first->second;
		}

		nPoints = (int32)points.size();
		return pointOf;
	}

	[[nodiscard]] static uint64 EdgeKey(int32 a, int32 b)
	{
		uint32 lo = (uint32)(a < b ? a : b);
		uint32 hi = (uint32)(a < b ? b : a);
		return ((uint64)hi << 32) | lo;
	}

	// An edge of a kept triangle that no other kept triangle has, as the triangle runs along it, from vertex 'from' to vertex 'to' of the filtered LOD
	struct BoundaryEdge
	{
		int32 fromPoint;
		int32 toPoint;
		int32 from;
		int32 to;
		int32 section;
		bool isCut;		// Another source triangle had the edge, so the cut made it a boundary
		bool isUsed;
	};

	// +1 if the triangles of the LOD wind anticlockwise about the vertex normals, seen from outside, and -1 if they wind clockwise. Decided by the sum over all triangles, so a few odd triangles do not change it
	[[nodiscard]] static float WindingSign(const ILod& lod)
	{
		auto vertices = lod.GetVertexArray();
		double sum = 0;

		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			auto triangles = lod.GetSection(s).GetTriangleArray();
			for (size_t t = 0; t < triangles.nElements; t++)
			{
				const Vertex& a = vertices.data[triangles.data[t].A];
				const Vertex& b = vertices.data[triangles.data[t].B];
				const Vertex& c = vertices.data[triangles.data[t].C];
				Vec3 n = Cross(b.position - a.position, c.position - a.position);
				Vec3 vertexNormals = a.normal + b.normal + c.normal;
				sum += (double)Dot(n, vertexNormals);
			}
		}

		return sum >= 0 ? 1.0f : -1.0f;
	}

	// The influences of the centroid of a hole: the mean of the weights of the loop's vertices for each bone, the heaviest Vertex::MAX_INFLUENCES of them, with the same total as the first loop vertex
	static void AverageInfluences(const std::vector<const Vertex*>& loop, Influence (&out)[Vertex::MAX_INFLUENCES])
	{
		struct BoneSum
		{
			int32 boneId;
			int64 weight;
		};

		std::vector<BoneSum> sums;
		int64 total = 0;

		for (const Vertex* v : loop)
		{
			int64 vertexTotal = 0;
			for (const Influence& i : v->influences)
			{
				if (i.weight > 0) vertexTotal += i.weight;
			}

			if (vertexTotal == 0)
			{
				continue;
			}

			for (const Influence& i : v->influences)
			{
				if (i.weight <= 0) continue;

				auto s = std::find_if(sums.begin(), sums.end(), [&i](const BoneSum& x) { return x.boneId == i.boneId; });
				if (s == sums.end())
				{
					sums.push_back({ i.boneId, 0 });
					s = sums.end() - 1;
				}

				// Each vertex counts equally, as if its weights summed to 65535
				s->weight += (int64)i.weight * 65535 / vertexTotal;
			}

			total += 65535;
		}

		for (Influence& i : out)
		{
			i = Influence{};
		}

		if (sums.empty() || total == 0)
		{
			// Every loop vertex was weightless, so the centroid is too, as SelectTopInfluences treats a weightless vertex as on bone 0
			return;
		}

		std::sort(sums.begin(), sums.end(), [](const BoneSum& a, const BoneSum& b) { return a.weight != b.weight ? a.weight > b.weight : a.boneId < b.boneId; });

		size_t nKept = std::min(sums.size(), (size_t)Vertex::MAX_INFLUENCES);
		int64 keptSum = 0;
		for (size_t k = 0; k < nKept; k++) keptSum += sums[k].weight;

		int32 assigned = 0;
		for (size_t k = 0; k < nKept; k++)
		{
			out[k].boneId = sums[k].boneId;
			out[k].weight = (int32)(sums[k].weight * 65535 / keptSum);
			assigned += out[k].weight;
		}

		// The rounding remainder goes to the heaviest bone, so the weights sum to 65535 exactly
		out[0].weight += 65535 - assigned;
	}

	// Adds the vertices and fan triangles that close one hole. The loop is the boundary edges in the order they join, each wound as its kept triangle runs along it
	static void CapLoop(const std::vector<BoundaryEdge*>& loop, float windingSign, FilteredLod& dest)
	{
		if (loop.size() < 3)
		{
			// Two edges that run between the same two points close themselves, there is no area to cap
			return;
		}

		// The loop's vertices are those the edges start from
		std::vector<const Vertex*> loopVertices;
		loopVertices.reserve(loop.size());

		Vec3 centre{ 0,0,0 };
		for (const BoundaryEdge* e : loop)
		{
			const Vertex& v = dest.vertices[e->from];
			loopVertices.push_back(&v);
			centre = centre + v.position;
		}
		centre = centre * (1.0f / (float)loop.size());

		// The cap triangle of the edge from -> to runs centre, to, from: the edge is crossed the other way to its kept triangle, so the cap winds as the kept triangles do. The sum of the cross products is twice the cap's area vector
		Vec3 area{ 0,0,0 };
		for (const BoundaryEdge* e : loop)
		{
			cr_vec3 from = dest.vertices[e->from].position;
			cr_vec3 to = dest.vertices[e->to].position;
			area = area + Cross(to - centre, from - centre);
		}

		float length = Length(area);
		if (length < 1.0e-12f)
		{
			return;
		}

		Vec3 normal = area * (windingSign / length);

		Vec3 axis = fabsf(normal.z) < 0.9f ? Vec3{ 0, 0, 1.0f } : Vec3{ 1.0f, 0, 0 };
		Vec3 tangent = Normalize(Cross(axis, normal));
		Vec3 bitangent = Cross(normal, tangent);

		// The cap is not in the source's UV layout, so every cap vertex takes the UV, and colour, of the first loop vertex, which gives the cap the colour of the skin next to it
		const Vertex& first = *loopVertices[0];

		auto makeCapVertex = [&](const Vertex& source) -> int32
		{
			Vertex v = source;
			v.uv = first.uv;
			v.colour = first.colour;
			v.normal = normal;
			v.tangent = tangent;
			v.bitangent = bitangent;
			dest.vertices.push_back(v);
			return (int32)dest.vertices.size() - 1;
		};

		Vertex centreVertex = first;
		centreVertex.position = centre;
		AverageInfluences(loopVertices, centreVertex.influences);
		int32 centreIndex = makeCapVertex(centreVertex);

		// One cap vertex per loop point, as the loop vertices have the normals of the sides. The loop visits each point once, so the cap vertex of edge k's start is edge (k-1)'s end
		std::vector<int32> capOf(loop.size());
		for (size_t k = 0; k < loop.size(); k++)
		{
			capOf[k] = makeCapVertex(dest.vertices[loop[k]->from]);
		}

		std::vector<Triangle>& triangles = dest.sections[(size_t)loop[0]->section].triangles;
		for (size_t k = 0; k < loop.size(); k++)
		{
			int32 from = capOf[k];
			int32 to = capOf[(k + 1) % loop.size()];
			triangles.push_back(Triangle{ centreIndex, to, from });
		}
	}

	// A loop that passes through a point twice, as where two holes touch at a corner, is split there into loops that pass through each point once, and each is capped with its own fan.
	// A fan over a loop that visits a point twice would have that point's spoke twice
	static void CapSimpleLoops(const std::vector<BoundaryEdge*>& loop, float windingSign, FilteredLod& dest)
	{
		std::vector<BoundaryEdge*> stack;
		std::unordered_map<int32, size_t> positionOnStack;
		std::vector<BoundaryEdge*> simple;

		for (BoundaryEdge* e : loop)
		{
			auto previous = positionOnStack.find(e->fromPoint);
			if (previous != positionOnStack.end())
			{
				// The edges since the point was last left form a closed loop of their own
				size_t start = previous->second;
				simple.assign(stack.begin() + (ptrdiff_t)start, stack.end());
				for (size_t k = start; k < stack.size(); k++)
				{
					positionOnStack.erase(stack[k]->fromPoint);
				}
				stack.resize(start);
				CapLoop(simple, windingSign, dest);
			}

			positionOnStack[e->fromPoint] = stack.size();
			stack.push_back(e);
		}

		CapLoop(stack, windingSign, dest);
	}

	// Closes the holes that the filter cut in dest, the filtered copy of src. sourceOf maps each vertex of dest to the vertex of src it copies
	static void CapCuts(const ILod& src, const std::vector<int32>& sourceOf, FilteredLod& dest)
	{
		auto sourceVertices = src.GetVertexArray();

		int32 nPoints = 0;
		std::vector<int32> pointOfSource = WeldByPosition(sourceVertices, OUT nPoints);

		// How many source triangles have each edge, by point
		std::unordered_map<uint64, int32> sourceEdgeUse;
		sourceEdgeUse.reserve(sourceVertices.nElements * 3);
		for (int32 s = 0; s < src.GetSectionCount(); s++)
		{
			auto triangles = src.GetSection(s).GetTriangleArray();
			for (size_t t = 0; t < triangles.nElements; t++)
			{
				const Triangle& tri = triangles.data[t];
				int32 p[3] = { pointOfSource[tri.A], pointOfSource[tri.B], pointOfSource[tri.C] };
				for (int k = 0; k < 3; k++)
				{
					sourceEdgeUse[EdgeKey(p[k], p[(k + 1) % 3])]++;
				}
			}
		}

		// The same for the kept triangles
		std::unordered_map<uint64, int32> keptEdgeUse;
		keptEdgeUse.reserve(dest.vertices.size() * 3);
		for (const FilteredSection& section : dest.sections)
		{
			for (const Triangle& tri : section.triangles)
			{
				int32 p[3] = { pointOfSource[sourceOf[tri.A]], pointOfSource[sourceOf[tri.B]], pointOfSource[sourceOf[tri.C]] };
				for (int k = 0; k < 3; k++)
				{
					keptEdgeUse[EdgeKey(p[k], p[(k + 1) % 3])]++;
				}
			}
		}

		// The boundary of the kept mesh: the edges that only one kept triangle has
		std::vector<BoundaryEdge> boundary;
		for (int32 s = 0; s < (int32)dest.sections.size(); s++)
		{
			for (const Triangle& tri : dest.sections[s].triangles)
			{
				int32 v[3] = { tri.A, tri.B, tri.C };
				for (int k = 0; k < 3; k++)
				{
					int32 from = v[k];
					int32 to = v[(k + 1) % 3];
					int32 fromPoint = pointOfSource[sourceOf[from]];
					int32 toPoint = pointOfSource[sourceOf[to]];
					uint64 key = EdgeKey(fromPoint, toPoint);
					if (keptEdgeUse[key] == 1)
					{
						boundary.push_back(BoundaryEdge{ fromPoint, toPoint, from, to, s, sourceEdgeUse[key] >= 2, false });
					}
				}
			}
		}

		if (boundary.empty())
		{
			return;
		}

		std::unordered_multimap<int32, size_t> edgesFrom;
		edgesFrom.reserve(boundary.size());
		for (size_t i = 0; i < boundary.size(); i++)
		{
			edgesFrom.emplace(boundary[i].fromPoint, i);
		}

		float windingSign = WindingSign(src);

		// Follows each boundary edge to the next until the loop returns to where it began. Where a point starts more than one boundary edge, as where two holes touch, any unused one is taken: the loop still closes
		std::vector<BoundaryEdge*> loop;
		for (BoundaryEdge& start : boundary)
		{
			if (start.isUsed)
			{
				continue;
			}

			loop.clear();
			start.isUsed = true;
			loop.push_back(&start);

			bool isCut = start.isCut;
			int32 at = start.toPoint;
			while (at != start.fromPoint)
			{
				BoundaryEdge* next = nullptr;
				auto range = edgesFrom.equal_range(at);
				for (auto i = range.first; i != range.second; ++i)
				{
					BoundaryEdge& candidate = boundary[i->second];
					if (!candidate.isUsed)
					{
						next = &candidate;
						break;
					}
				}

				if (!next)
				{
					// The boundary is not a closed loop, which a manifold mesh does not have. The open run is left as it is
					loop.clear();
					break;
				}

				next->isUsed = true;
				isCut = isCut || next->isCut;
				loop.push_back(next);
				at = next->toPoint;
			}

			if (isCut && !loop.empty())
			{
				CapSimpleLoops(loop, windingSign, dest);
			}
		}
	}

	static void FilterLod(const ILod& src, const std::vector<uint8>& isKept, const FilteredDollSpec& spec, FilteredLod& dest)
	{
		float threshold = spec.weightThreshold;

		auto vertices = src.GetVertexArray();

		std::vector<float> scores(vertices.nElements);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			scores[i] = ScoreVertex(vertices.data[i], isKept);
		}

		// First pass: the triangles that are kept, and the vertices they use
		constexpr int32 UNUSED_VERTEX = -1;
		std::vector<int32> newIndex(vertices.nElements, UNUSED_VERTEX);

		dest.sections.resize(src.GetSectionCount());

		for (int32 s = 0; s < src.GetSectionCount(); s++)
		{
			const ISection& section = src.GetSection(s);
			FilteredSection& out = dest.sections[s];
			out.materialIndex = section.MaterialIndex();

			auto triangles = section.GetTriangleArray();
			for (size_t t = 0; t < triangles.nElements; t++)
			{
				const Triangle& tri = triangles.data[t];

				if ((size_t)tri.A >= vertices.nElements || (size_t)tri.B >= vertices.nElements || (size_t)tri.C >= vertices.nElements)
				{
					Throw(0, "CreateFilteredDoll: section %d triangle %llu refers to a vertex outside the %llu vertices of the LOD", s, (unsigned long long)t, (unsigned long long)vertices.nElements);
				}

				// The average of the three scores is compared with the threshold. Multiplying the threshold by three, rather than dividing the sum, keeps exact scores such as 1/3 + 1/3 + 1/3 from failing a threshold of 1/3 by rounding
				double sum = (double)scores[tri.A] + (double)scores[tri.B] + (double)scores[tri.C];
				if (sum >= 3.0 * (double)threshold)
				{
					out.triangles.push_back(tri);
					newIndex[tri.A] = newIndex[tri.B] = newIndex[tri.C] = 0;
				}
			}
		}

		// Second pass: the kept vertices, in their original order, and the triangles re-indexed to them
		std::vector<int32> sourceOf;
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			if (newIndex[i] != UNUSED_VERTEX)
			{
				newIndex[i] = (int32)dest.vertices.size();
				dest.vertices.push_back(vertices.data[i]);
				sourceOf.push_back((int32)i);
			}
		}

		for (FilteredSection& section : dest.sections)
		{
			for (Triangle& tri : section.triangles)
			{
				tri.A = newIndex[tri.A];
				tri.B = newIndex[tri.B];
				tri.C = newIndex[tri.C];
			}
		}

		if (spec.capCuts)
		{
			CapCuts(src, sourceOf, dest);
		}
	}

	[[nodiscard]] static size_t CountTriangles(const ILod& lod)
	{
		size_t count = 0;
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			count += lod.GetSection(s).GetTriangleArray().nElements;
		}
		return count;
	}

	// Builds the filtered sub model. Returns false if LOD0 has no triangles left, as when the sub model is the Hair and the spec keeps the limbs:
	// the caller leaves such a sub model out of the derived doll, rather than keeping an empty mesh or rejecting the spec
	[[nodiscard]] static bool FilterSubModel(cstr name, const ISubModel& src, const FilteredDollSpec& spec, FilteredSubModel& dest)
	{
		std::vector<uint8> isKept = MarkKeptBones(src, spec);

		dest.name = src.Name();

		// The skeleton is copied unchanged, so bone indices, parents and bind transforms are those of the source
		auto bones = src.GetBoneArray();
		dest.bones.resize(bones.nElements);
		for (size_t i = 0; i < bones.nElements; i++)
		{
			const Bone& b = bones.data[i];

			auto entry = dest.boneNameToIndex.insert(b.boneName, (int32)i);
			if (!entry.second)
			{
				Throw(0, "CreateFilteredDoll(%s): sub model %s has the bone name '%s' twice", name, src.Name(), b.boneName);
			}

			dest.bones[i] = b;
			dest.bones[i].boneName = entry.first->first;
		}

		dest.lods.resize(src.GetLODCount());
		for (int32 lod = 0; lod < src.GetLODCount(); lod++)
		{
			FilterLod(src.Lod(lod), isKept, spec, dest.lods[lod]);
		}

		return !(dest.lods.empty() || CountTriangles(dest.lods[0]) == 0);
	}
}

namespace Rococo::Dolls
{
	ROCOCO_DOLLS_API IDollModelSupervisor* CreateFilteredDoll(const IDollModel& source, IdDollModel id, cstr name, const FilteredDollSpec& spec)
	{
		using namespace Rococo::Dolls::Filtering;

		ValidateSpec(source, name, spec);
		ValidateRootBones(source, name, spec);

		AutoFree<FilteredDoll> doll = new FilteredDoll(id, name);

		// The sub models are built before the doll's array is sized, as it is only known afterwards how many keep triangles.
		// Each is on the heap, so moving the pointers into the doll's array does not move a sub model, and the bone names that its bones point to stay put
		std::vector<std::unique_ptr<FilteredSubModel>> built;

		for (int32 i = 0; i < source.SubModelCount(); i++)
		{
			const ISubModel& subModel = source.GetSubModel(i);
			if (IsDropped(subModel.Name(), spec))
			{
				continue;
			}

			std::unique_ptr<FilteredSubModel> filtered = std::make_unique<FilteredSubModel>();
			if (FilterSubModel(name, subModel, spec, *filtered))
			{
				built.push_back(std::move(filtered));
			}
		}

		if (built.empty())
		{
			Throw(0, "CreateFilteredDoll(%s): no sub model of %s has any triangles of the kept bones left with a weight threshold of %g", name, source.Name(), spec.weightThreshold);
		}

		doll->subModels = std::move(built);

		return doll.Detach();
	}
}
