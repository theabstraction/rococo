// Derived dolls: a copy of a doll that keeps only the triangles of some of its bones, such as the arms and legs for a first person view. See CreateFilteredDoll in rococo.dolls.h
#include <rococo.dolls.h>
#include <rococo.strings.h>
#include <rococo.hashtable.h>
#include <vector>
#include <math.h>
#include <stddef.h>
#include <stdint.h>

using namespace Rococo::Strings;
using namespace Rococo::Dolls::Geometry;

namespace Rococo::Dolls::Filtering
{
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
		std::vector<FilteredSubModel> subModels;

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
			return subModels[i];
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

	// isKept[bone] is 1 for the root bones of the spec and their descendants. A parent always precedes its children in a doll, so one pass in bone order finds every descendant
	[[nodiscard]] static std::vector<uint8> MarkKeptBones(cstr name, const ISubModel& subModel, const FilteredDollSpec& spec)
	{
		auto bones = subModel.GetBoneArray();
		std::vector<uint8> isKept(bones.nElements, 0);

		for (size_t i = 0; i < spec.keepRootBones.nElements; i++)
		{
			cstr rootName = spec.keepRootBones.data[i];
			int32 root = subModel.GetBoneIndex(rootName);
			if (root < 0 || (size_t)root >= bones.nElements)
			{
				Throw(0, "CreateFilteredDoll(%s): sub model %s has no bone '%s'", name, subModel.Name(), rootName);
			}
			isKept[root] = 1;
		}

		for (size_t i = 0; i < bones.nElements; i++)
		{
			int32 parent = bones.data[i].parentBoneId;
			if (parent >= 0 && (size_t)parent < i && isKept[parent])
			{
				isKept[i] = 1;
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

	static void FilterLod(const ILod& src, const std::vector<uint8>& isKept, float threshold, FilteredLod& dest)
	{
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
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			if (newIndex[i] != UNUSED_VERTEX)
			{
				newIndex[i] = (int32)dest.vertices.size();
				dest.vertices.push_back(vertices.data[i]);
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

	static void FilterSubModel(cstr name, const ISubModel& src, const FilteredDollSpec& spec, FilteredSubModel& dest)
	{
		dest.name = src.Name();

		std::vector<uint8> isKept = MarkKeptBones(name, src, spec);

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
			FilterLod(src.Lod(lod), isKept, spec.weightThreshold, dest.lods[lod]);
		}

		if (dest.lods.empty() || CountTriangles(dest.lods[0]) == 0)
		{
			Throw(0, "CreateFilteredDoll(%s): LOD0 of sub model %s has no triangles left with a weight threshold of %g", name, src.Name(), spec.weightThreshold);
		}
	}
}

namespace Rococo::Dolls
{
	ROCOCO_DOLLS_API IDollModelSupervisor* CreateFilteredDoll(const IDollModel& source, IdDollModel id, cstr name, const FilteredDollSpec& spec)
	{
		using namespace Rococo::Dolls::Filtering;

		ValidateSpec(source, name, spec);

		AutoFree<FilteredDoll> doll = new FilteredDoll(id, name);

		int32 nKept = 0;
		for (int32 i = 0; i < source.SubModelCount(); i++)
		{
			if (!IsDropped(source.GetSubModel(i).Name(), spec))
			{
				nKept++;
			}
		}

		// The size is known up front, so the sub models never move once they are built
		doll->subModels.resize(nKept);

		int32 index = 0;
		for (int32 i = 0; i < source.SubModelCount(); i++)
		{
			const ISubModel& subModel = source.GetSubModel(i);
			if (!IsDropped(subModel.Name(), spec))
			{
				FilterSubModel(name, subModel, spec, doll->subModels[index++]);
			}
		}

		return doll.Detach();
	}
}
