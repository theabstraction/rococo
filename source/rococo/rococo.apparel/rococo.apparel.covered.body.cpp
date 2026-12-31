// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The covered body skin of rococo.apparel, apart from the renderer: the triangles of a body's LOD 0 skinned mesh, section by section, with each covered body triangle
// collapsed to a point, and the union of the body coverage flags of the shirt, the trousers and the shoes.
// The caller looks up the body's sub model, builds its renderer mesh from the triangles, names the mesh, and gives it the body's sections
#include <rococo.apparel.covered.h>
#include <rococo.apparel.materials.h>
#include "rococo.apparel.internal.h"
#include <rococo.dolls.skinning.h>
#include <rococo.strings.h>
#include <vector>
#include <unordered_set>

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

	namespace
	{
		// Parses a leg chain (space or comma separated bone names) and returns the knee bone (second-to-last, or parent of foot) and foot bone
		void FindLegKneeAndFoot(ArrayInternal<Dolls::Geometry::Bone> bones, cstr chain, OUT int32& outKnee, OUT int32& outFoot)
		{
			outKnee = -1;
			outFoot = -1;
			if (!chain || !*chain) return;

			int32 prev = -1;
			int32 last = -1;
			cstr p = chain;
			while (*p)
			{
				while (*p == ' ' || *p == '	' || *p == ',') p++;
				cstr start = p;
				while (*p && *p != ' ' && *p != '	' && *p != ',') p++;
				if (p > start)
				{
					char buf[128];
					size_t len = min((size_t)(p - start), sizeof(buf) - 1);
					memcpy(buf, start, len);
					buf[len] = 0;
					int32 idx = FindBoneByName(bones, buf);
					if (idx >= 0)
					{
						prev = last;
						last = idx;
					}
				}
			}

			outFoot = last;
			if (prev >= 0)
			{
				outKnee = prev;
			}
			else if (last >= 0 && (size_t)last < bones.nElements)
			{
				outKnee = bones.data[last].parentBoneId;
			}
		}

		void MarkBoneSubtree(ArrayInternal<Dolls::Geometry::Bone> bones, int32 rootBone, std::vector<uint8>& marks)
		{
			if (rootBone < 0 || (size_t)rootBone >= bones.nElements) return;
			marks[(size_t)rootBone] = 1;
			bool changed = true;
			while (changed)
			{
				changed = false;
				for (size_t i = 0; i < bones.nElements; i++)
				{
					if (marks[i]) continue;
					int32 parent = bones.data[i].parentBoneId;
					if (parent >= 0 && (size_t)parent < bones.nElements && marks[(size_t)parent])
					{
						marks[i] = 1;
						changed = true;
					}
				}
			}
		}

		void EmitWireRibbon(const Vec3& a, const Vec3& b, float halfWidth, RGBAb colour, IApparelDrawSink& sink)
		{
			Vec3 d = b - a;
			float len = Length(d);
			if (len < 1.0e-6f) return;
			Vec3 dir = d * (1.0f / len);
			Vec3 ref = fabsf(dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 u = NormalizeOr(Cross(dir, ref), Vec3{ 0, 1, 0 }) * halfWidth;
			Vec3 n = NormalizeOr(Cross(dir, u), Vec3{ 0, 0, 1 });

			GarmentMaterial mat;
			mat.colour = RGBAb(colour.red, colour.green, colour.blue, 0);
			mat.gloss = 0.0f;
			mat.keepsTextures = false;

			auto mk = [&](const Vec3& p, const Vec3& norm)
			{
				GarmentDrawCorner c;
				c.position = p;
				c.normal = norm;
				c.uv = Vec2{ 0, 0 };
				c.material = mat;
				return c;
			};

			Vec3 q[4] = { a - u, b - u, b + u, a + u };
			sink.AddTriangle(mk(q[0], n), mk(q[1], n), mk(q[2], n));
			sink.AddTriangle(mk(q[0], n), mk(q[2], n), mk(q[3], n));
			sink.AddTriangle(mk(q[0], -n), mk(q[2], -n), mk(q[1], -n));
			sink.AddTriangle(mk(q[0], -n), mk(q[3], -n), mk(q[2], -n));
		}
	}

	int32 ComputeBodyTrianglesAboveKnee(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose& pose, cstr leftLeg, cstr rightLeg, int32 sideFilter, OUT uint8* outHidden, int32 capacity)
	{
		if (subModel.GetLODCount() <= 0) return 0;
		auto& lod = subModel.Lod(0);
		int32 totalTris = 0;
		for (int32 s = 0; s < lod.GetSectionCount(); s++) totalTris += (int32)lod.GetSection(s).GetTriangleArray().nElements;
		if (totalTris <= 0) return 0;
		if (!outHidden || capacity < totalTris)
		{
			Throw(0, "ComputeBodyTrianglesAboveKnee: needs %d flags, but the caller gave %s of capacity %d", totalTris, outHidden ? "an array" : "no array", capacity);
		}

		auto bones = subModel.GetBoneArray();
		std::vector<uint8> lowerLegBones(bones.nElements, 0);
		float maxKneeZ = -1.0e9f;
		int32 foundLegs = 0;

		const cstr chains[2] = { leftLeg, rightLeg };
		for (int32 side = 0; side < 2; side++)
		{
			if (sideFilter >= 0 && sideFilter != side) continue;
			int32 knee = -1, foot = -1;
			FindLegKneeAndFoot(bones, chains[side], OUT knee, OUT foot);
			if (knee >= 0 && knee < pose.BoneCount())
			{
				MarkBoneSubtree(bones, knee, lowerLegBones);
				float kz = pose.GetBindWorld(knee).GetPosition().z;
				if (kz > maxKneeZ) maxKneeZ = kz;
				foundLegs++;
			}
		}

		if (foundLegs == 0)
		{
			for (int32 i = 0; i < totalTris; i++) outHidden[i] = 0;
			return totalTris;
		}

		float kneeCutoffZ = maxKneeZ + 0.015f;
		auto vertices = lod.GetVertexArray();
		int32 triIdx = 0;
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			auto tris = lod.GetSection(s).GetTriangleArray();
			for (size_t t = 0; t < tris.nElements; t++, triIdx++)
			{
				const auto& tri = tris.data[t];
				const int32 idx[3] = { tri.A, tri.B, tri.C };
				int32 lowerLegCount = 0;
				float maxZ = -1.0e9f;
				for (int32 k = 0; k < 3; k++)
				{
					const auto& v = vertices.data[idx[k]];
					if (v.position.z > maxZ) maxZ = v.position.z;
					int32 bestBone = -1;
					int32 bestW = 0;
					for (int32 j = 0; j < Dolls::Geometry::Vertex::MAX_INFLUENCES; j++)
					{
						if (v.influences[j].weight > bestW)
						{
							bestW = v.influences[j].weight;
							bestBone = v.influences[j].boneId;
						}
					}
					if (bestBone >= 0 && (size_t)bestBone < lowerLegBones.size() && lowerLegBones[(size_t)bestBone])
					{
						lowerLegCount++;
					}
				}

				bool keep = (lowerLegCount >= 2) && (maxZ <= kneeCutoffZ);
				outHidden[triIdx] = keep ? 0 : 1;
			}
		}

		return totalTris;
	}

	void WriteSubModelWireframe(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose& pose, const uint8* hiddenTriangles, int32 hiddenCount, float ribbonHalfWidth, RGBAb colour, IApparelDrawSink& sink)
	{
		if (subModel.GetLODCount() <= 0) return;
		auto& lod = subModel.Lod(0);
		auto vertices = lod.GetVertexArray();
		int32 boneCount = pose.BoneCount();

		std::vector<Matrix4x4> skinMats((size_t)max(boneCount, 1), Matrix4x4::Identity());
		for (int32 b = 0; b < boneCount; b++)
		{
			skinMats[(size_t)b] = pose.GetSkinMatrix(b);
		}

		std::vector<Vec3> posed(vertices.nElements);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			const auto& v = vertices.data[i];
			Vec3 sum{ 0, 0, 0 };
			float wSum = 0.0f;
			for (int32 j = 0; j < Dolls::Geometry::Vertex::MAX_INFLUENCES; j++)
			{
				if (v.influences[j].weight <= 0) continue;
				int32 b = v.influences[j].boneId;
				if (b < 0 || b >= boneCount) continue;
				float w = (float)v.influences[j].weight;
				sum = sum + TransformPosition(skinMats[(size_t)b], v.position) * w;
				wSum += w;
			}
			posed[i] = wSum > 0.0f ? sum * (1.0f / wSum) : v.position;
		}

		float hw = max(ribbonHalfWidth, 0.00015f);
		std::unordered_set<uint64> seenEdges;
		int32 triIdx = 0;
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			auto tris = lod.GetSection(s).GetTriangleArray();
			for (size_t t = 0; t < tris.nElements; t++, triIdx++)
			{
				if (hiddenTriangles && triIdx < hiddenCount && hiddenTriangles[triIdx]) continue;
				const auto& tri = tris.data[t];
				const int32 idx[3] = { tri.A, tri.B, tri.C };
				for (int32 e = 0; e < 3; e++)
				{
					int32 a = idx[e];
					int32 b = idx[(e + 1) % 3];
					if (a > b) std::swap(a, b);
					uint64 key = ((uint64)a << 32) | (uint64)b;
					if (seenEdges.insert(key).second)
					{
						EmitWireRibbon(posed[a], posed[b], hw, colour, sink);
					}
				}
			}
		}
	}

	int32 GatherLowerLegBonePairs(const Dolls::Geometry::ISubModel& subModel, cstr leftLeg, cstr rightLeg, int32 sideFilter, OUT int32* outChildBones, OUT int32* outParentBones, int32 capacity)
	{
		auto bones = subModel.GetBoneArray();
		if (bones.nElements == 0) return 0;

		std::vector<uint8> lowerLegBones(bones.nElements, 0);
		const cstr chains[2] = { leftLeg, rightLeg };
		for (int32 side = 0; side < 2; side++)
		{
			if (sideFilter >= 0 && sideFilter != side) continue;
			int32 knee = -1, foot = -1;
			FindLegKneeAndFoot(bones, chains[side], OUT knee, OUT foot);
			if (knee >= 0)
			{
				MarkBoneSubtree(bones, knee, lowerLegBones);
			}
		}

		int32 written = 0;
		for (size_t i = 0; i < bones.nElements; i++)
		{
			if (!lowerLegBones[i]) continue;
			int32 parent = bones.data[i].parentBoneId;
			if (parent < 0 || (size_t)parent >= bones.nElements || !lowerLegBones[(size_t)parent]) continue;

			// Skip MetaHuman twist/corrective helper bones so the inner skeleton stays clean
			cstr bname = bones.data[i].boneName;
			if (bname && (Strings::FindSubstring(bname, "twist") || Strings::FindSubstring(bname, "corrective") || Strings::FindSubstring(bname, "bulge")))
			{
				continue;
			}

			if (outChildBones && outParentBones && written < capacity)
			{
				outChildBones[written] = (int32)i;
				outParentBones[written] = parent;
			}
			written++;
		}
		return written;
	}
}