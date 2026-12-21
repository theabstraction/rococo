// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "rococo.apparel.internal.h"

namespace Rococo::Apparel
{
	namespace
	{
		constexpr int32 MAX_COLLIDER_TRIANGLES = 20000; // The finest LOD of a sub model with at most this many triangles is the one taken as a collider
	}

	Tailor::ETailorBodyPart ToTailorPart(Dolls::Weapons::EBodyPart part)
	{
		switch (part)
		{
		case Dolls::Weapons::EBodyPart::Pelvis: return Tailor::ETailorBodyPart::Pelvis;
		case Dolls::Weapons::EBodyPart::Torso: return Tailor::ETailorBodyPart::Torso;
		case Dolls::Weapons::EBodyPart::Head: return Tailor::ETailorBodyPart::Head;
		case Dolls::Weapons::EBodyPart::UpperArm: return Tailor::ETailorBodyPart::UpperArm;
		case Dolls::Weapons::EBodyPart::Forearm: return Tailor::ETailorBodyPart::Forearm;
		case Dolls::Weapons::EBodyPart::Thigh: return Tailor::ETailorBodyPart::Thigh;
		case Dolls::Weapons::EBodyPart::Shin: return Tailor::ETailorBodyPart::Shin;
		default: return Tailor::ETailorBodyPart::Other;
		}
	}

	int32 FindBoneByName(ArrayInternal<Dolls::Geometry::Bone> bones, cstr name)
	{
		if (!name || !*name) return -1;
		for (size_t i = 0; i < bones.nElements; i++)
		{
			cstr boneName = bones.data[i].boneName;
			if (boneName && Strings::EqI(boneName, name)) return (int32)i;
		}
		return -1;
	}

	Tailor::GarmentSkinWeights ExtractVertexWeights(
		const Dolls::Geometry::Vertex& v,
		const int32* appendageToBodyMap,
		int32 appendageBoneCount,
		ArrayInternal<Dolls::Geometry::Bone> appendageBones)
	{
		Dolls::Geometry::Influence mapped[Dolls::Geometry::Vertex::MAX_INFLUENCES];
		int32 mappedCount = 0;
		for (int32 k = 0; k < Dolls::Geometry::Vertex::MAX_INFLUENCES; k++)
		{
			auto inf = v.influences[k];
			if (inf.weight <= 0) continue;
			int32 boneId = inf.boneId;
			if (appendageToBodyMap != nullptr)
			{
				int32 resolved = -1;
				int32 cursor = boneId;
				int32 guard = 0;
				while (cursor >= 0 && cursor < appendageBoneCount && guard < 64)
				{
					if (appendageToBodyMap[cursor] >= 0)
					{
						resolved = appendageToBodyMap[cursor];
						break;
					}
					if ((size_t)cursor >= appendageBones.nElements) break;
					int32 parent = appendageBones.data[cursor].parentBoneId;
					if (parent == cursor) break;
					cursor = parent;
					guard++;
				}
				boneId = resolved >= 0 ? resolved : 0;
			}
			mapped[mappedCount].boneId = boneId;
			mapped[mappedCount].weight = inf.weight;
			mappedCount++;
		}

		auto sw4 = Dolls::Skinning::SelectTopInfluences(mapped, mappedCount);
		Tailor::GarmentSkinWeights out;
		float sum = 0.0f;
		for (int32 k = 0; k < 4; k++)
		{
			out.bone[k] = sw4.bone[k];
			out.weight[k] = (float)sw4.weight[k] / 65535.0f;
			sum += out.weight[k];
		}
		if (sum > 0.0f)
		{
			float inv = 1.0f / sum;
			for (int32 k = 0; k < 4; k++) out.weight[k] *= inv;
		}
		else
		{
			out = Tailor::GarmentSkinWeights();
		}
		return out;
	}

	void AppendSkinnedCollider(
		const Dolls::Geometry::ISubModel& subModel,
		const int32* appendageToBodyMap,
		int32 appendageBoneCount,
		std::vector<Vec3>& outVertices,
		std::vector<Tailor::GarmentSkinWeights>& outWeights,
		std::vector<Maths::Triangulation::IndexTriangle>& outTriangles)
	{
		int32 lodCount = subModel.GetLODCount();
		if (lodCount <= 0) return;

		auto countLodTris = [](const Dolls::Geometry::ILod& lod)
		{
			size_t total = 0;
			for (int32 i = 0; i < lod.GetSectionCount(); i++) total += lod.GetSection(i).GetTriangleArray().nElements;
			return total;
		};

		int32 chosen = lodCount - 1;
		for (int32 l = 0; l < lodCount; l++)
		{
			if (countLodTris(subModel.Lod(l)) <= (size_t)MAX_COLLIDER_TRIANGLES)
			{
				chosen = l;
				break;
			}
		}

		auto& lod = subModel.Lod(chosen);
		auto vertices = lod.GetVertexArray();
		auto appendageBones = subModel.GetBoneArray();
		int32 firstVertex = (int32)outVertices.size();
		outVertices.reserve(outVertices.size() + vertices.nElements);
		outWeights.reserve(outWeights.size() + vertices.nElements);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			outVertices.push_back(vertices.data[i].position);
			outWeights.push_back(ExtractVertexWeights(vertices.data[i], appendageToBodyMap, appendageBoneCount, appendageBones));
		}

		outTriangles.reserve(outTriangles.size() + countLodTris(lod));
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			auto sectionTris = lod.GetSection(s).GetTriangleArray();
			for (size_t t = 0; t < sectionTris.nElements; t++)
			{
				auto& tri = sectionTris.data[t];
				Maths::Triangulation::IndexTriangle it;
				it.a = firstVertex + tri.A;
				it.b = firstVertex + tri.B;
				it.c = firstVertex + tri.C;
				outTriangles.push_back(it);
			}
		}
	}
}
