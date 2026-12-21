// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The covered body skin of rococo.apparel, apart from the renderer: the triangles of a body's LOD 0 skinned mesh, section by section, with each covered body triangle
// collapsed to a point, and the union of the body coverage flags of the shirt, the trousers and the shoes.
// The caller looks up the body's sub model, builds its renderer mesh from the triangles, names the mesh, and gives it the body's sections
#include <rococo.apparel.h>
#include <rococo.dolls.skinning.h>
#include <vector>

namespace Rococo::Apparel
{
	namespace
	{
		// The doll format does not (yet) carry textures, only a material index per section, so each material index is given a flat placeholder colour,
		// as the animatrix gave its covered body mesh. Colour alpha 0 gives flat colour
		const RGBAb COVERED_BODY_PLACEHOLDERS[] = { RGBAb(222, 184, 160, 0), RGBAb(70, 45, 35, 0), RGBAb(235, 235, 235, 0), RGBAb(60, 100, 160, 0), RGBAb(150, 60, 60, 0) };
		constexpr float COVERED_BODY_GLOSS = 0.1f;
	}

	int32 BuildCoveredBodySkin(const Dolls::Geometry::ISubModel& subModel, cstr foldHelpers, cstr bodyName, uint32 bonePaletteCapacity, const uint8* covered, int32 coveredCount, OUT CoveredBodyCorner* corners, int32 capacity)
	{
		if (subModel.GetLODCount() <= 0)
		{
			Throw(0, "RebuildBodyMesh: the body %s has no LOD, so its covered skin cannot be built", bodyName);
		}
		auto& lod = subModel.Lod(0);

		auto bones = subModel.GetBoneArray();
		std::vector<int32> foldTargets(bones.nElements);
		AutoFree<Dolls::Skinning::ISubModelSkin> skin;
		try
		{
			(void)Dolls::Skinning::MapSkinFolds(bones, foldHelpers ? foldHelpers : "", foldTargets.data(), (int32)foldTargets.size());
			skin = Dolls::Skinning::BuildSubModelSkin(lod, (int32)bones.nElements, bonePaletteCapacity, { foldTargets.data(), foldTargets.size() });
		}
		catch (IException& ex)
		{
			Throw(ex.ErrorCode(), "RebuildBodyMesh: the covered skin of the body %s could not be built: %s", bodyName, ex.Message());
		}
		auto weights = skin->VertexWeights();
		auto toWeights = [](const Dolls::Skinning::SkinWeights4& w)
		{
			CoveredBodyBoneWeights result;
			for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
			{
				result.index[k] = (uint16)w.bone[k];
				result.weight[k] = w.weight[k];
			}
			return result;
		};

		auto vertices = lod.GetVertexArray();
		int32 triangleIndex = 0;
		int32 cornerCount = 0;
		for (int32 s = 0; s < lod.GetSectionCount(); s++) cornerCount += 3 * (int32)lod.GetSection(s).GetTriangleArray().nElements;
		if (capacity < cornerCount || (!corners && cornerCount > 0))
		{
			Throw(0, "RebuildBodyMesh: the covered skin of the body %s has %d corners, but the caller gave %s of capacity %d", bodyName, cornerCount, corners ? "an array" : "no array", capacity);
		}
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			const auto& section = lod.GetSection(s);
			RGBAb colour = COVERED_BODY_PLACEHOLDERS[(size_t)section.MaterialIndex() % 5];
			auto triangles = section.GetTriangleArray();
			for (size_t i = 0; i < triangles.nElements; i++, triangleIndex++)
			{
				auto t = triangles.data[i];
				int32 idx[3] = { t.A, t.B, t.C };
				CoveredBodyCorner c[3];
				for (int k = 0; k < 3; k++)
				{
					const auto& src = vertices.data[idx[k]];
					c[k].position = src.position;
					c[k].normal = src.normal;
					c[k].uv = src.uv;
					c[k].colour = colour;
					c[k].gloss = COVERED_BODY_GLOSS;
					c[k].boneWeights = (size_t)idx[k] < weights.nElements ? toWeights(weights.data[idx[k]]) : CoveredBodyBoneWeights();
				}
				if (covered && triangleIndex < coveredCount && covered[triangleIndex])
				{
					for (int k = 1; k < 3; k++)
					{
						c[k].position = c[0].position;
						c[k].normal = c[0].normal;
						c[k].boneWeights = c[0].boneWeights;
					}
				}
				for (int k = 0; k < 3; k++) corners[3 * triangleIndex + k] = c[k];
			}
		}
		return cornerCount;
	}

	int32 MergeCoveredBodyTriangles(const uint8* first, int32 firstCount, const uint8* second, int32 secondCount, OUT uint8* merged, int32 capacity)
	{
		bool hasFirst = first && firstCount > 0;
		bool hasSecond = second && secondCount > 0;
		if (!hasFirst && !hasSecond) return 0;

		int32 n = hasFirst && hasSecond ? max(firstCount, secondCount) : hasFirst ? firstCount : secondCount;
		if (!merged || capacity < n)
		{
			Throw(0, "MergeCoveredBodyTriangles: the merged coverage needs %d flags, but the caller gave %s of capacity %d", n, merged ? "an array" : "no array", capacity);
		}
		for (int32 i = 0; i < n; i++) merged[i] = 0;
		if (hasFirst) for (int32 i = 0; i < firstCount; i++) merged[i] |= first[i];
		if (hasSecond) for (int32 i = 0; i < secondCount; i++) merged[i] |= second[i];
		return n;
	}
}
