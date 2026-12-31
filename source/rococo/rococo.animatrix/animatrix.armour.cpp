// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Procedural headwear (bowler, top hat, armet, bascinet, Victorian bonnets) and plate armour
// (cuirass with shoulder straps, elliptical-ring leg and arm armour with spherical-hull poleyns and couters,
// and rigid articulated plate gauntlets with palmar finger straps), fitted to the live morphed doll and GPU-skinned
// via its shared skeleton bone palette. Model-agnostic: all bone chains come from DollSettings.

#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <rococo.renderer.textures.h>
#include <RAL/RAL.h>
#include <rococo.io.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <math.h>

namespace Rococo::Animatrix
{
	using namespace Rococo::Dolls;
	using namespace Rococo::Dolls::Geometry;
	using namespace Rococo::Dolls::Skinning;

		// The bits of hair that this headwear covers
	int32 HairOcclusionFlags(EHeadwearType type)
	{
		switch (type)
		{
		case EHeadwearType::Bowler:
		case EHeadwearType::TopHat:
			return HAIR_OCCLUSION_TOP | HAIR_OCCLUSION_BACK | HAIR_OCCLUSION_SIDES | HAIR_OCCLUSION_FRONT;
		case EHeadwearType::Armet:
			return HAIR_OCCLUSION_TOP | HAIR_OCCLUSION_BACK | HAIR_OCCLUSION_SIDES | HAIR_OCCLUSION_FRONT;
		case EHeadwearType::Bascinet:
			return HAIR_OCCLUSION_TOP | HAIR_OCCLUSION_BACK | HAIR_OCCLUSION_SIDES;
		case EHeadwearType::PokeBonnet:
		case EHeadwearType::SpoonBonnet:
		case EHeadwearType::CapoteBonnet:
			return HAIR_OCCLUSION_BACK;
		default:
			return HAIR_OCCLUSION_NONE;
		}
	}

namespace
	{
		constexpr float ARMOUR_PI = 3.14159265358979323846f;
		constexpr float ARMOUR_TWO_PI = 6.28318530717958647692f;

		[[nodiscard]] Vec3 SafeNormalize(Vec3 v, Vec3 fallback)
		{
			float lenSq = Dot(v, v);
			if (lenSq < 1.0e-12f) return fallback;
			return v * (1.0f / sqrtf(lenSq));
		}

		[[nodiscard]] Vec3 MatMulPoint(const Matrix4x4& m, Vec3 p)
		{
			Vec4 r = m * Vec4{ p.x, p.y, p.z, 1.0f };
			return Vec3{ r.x, r.y, r.z };
		}

		[[nodiscard]] Vec3 MatMulDir(const Matrix4x4& m, Vec3 d)
		{
			Vec4 r = m * Vec4{ d.x, d.y, d.z, 0.0f };
			return Vec3{ r.x, r.y, r.z };
		}

		[[nodiscard]] RGBAb ScaleColour(RGBAb c, float factor)
		{
			int32 r = clamp((int32)(c.red * factor + 0.5f), 0, 255);
			int32 g = clamp((int32)(c.green * factor + 0.5f), 0, 255);
			int32 b = clamp((int32)(c.blue * factor + 0.5f), 0, 255);
			return RGBAb((uint8)r, (uint8)g, (uint8)b, 255);
		}

		[[nodiscard]] SkinWeights4 MakeRigidWeight(int32 bone)
		{
			SkinWeights4 w{};
			int32 b = max(bone, 0);
			w.bone[0] = b; w.weight[0] = 65535;
			w.bone[1] = b; w.weight[1] = 0;
			w.bone[2] = b; w.weight[2] = 0;
			w.bone[3] = b; w.weight[3] = 0;
			return w;
		}

		[[nodiscard]] SkinWeights4 MakeBlendWeight2(int32 boneA, float fracA, int32 boneB)
		{
			SkinWeights4 w{};
			int32 a = max(boneA, 0);
			int32 b = max(boneB, 0);
			if (a == b) return MakeRigidWeight(a);
			uint16 wa = (uint16)clamp((int32)(fracA * 65535.0f + 0.5f), 0, 65535);
			uint16 wb = (uint16)(65535 - wa);
			w.bone[0] = a; w.weight[0] = wa;
			w.bone[1] = b; w.weight[1] = wb;
			w.bone[2] = a; w.weight[2] = 0;
			w.bone[3] = a; w.weight[3] = 0;
			return w;
		}

		void ParseBoneChain(const ISubModel& subModel, cstr list, std::vector<int32>& outBones)
		{
			outBones.clear();
			if (!list || !list[0]) return;
			const char* p = list;
			while (*p)
			{
				while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';') p++;
				if (!*p) break;
				const char* start = p;
				while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != ';') p++;
				char token[128] = { 0 };
				size_t len = min((size_t)(p - start), sizeof(token) - 1);
				memcpy(token, start, len);
				token[len] = 0;
				int32 idx = subModel.GetBoneIndex(token);
				if (idx >= 0) outBones.push_back(idx);
			}
		}

		void ParseSemicolonChains(const ISubModel& subModel, cstr text, std::vector<std::vector<int32>>& outChains)
		{
			outChains.clear();
			if (!text || !text[0]) return;
			const char* p = text;
			while (*p)
			{
				const char* segStart = p;
				while (*p && *p != ';') p++;
				char seg[256] = { 0 };
				size_t len = min((size_t)(p - segStart), sizeof(seg) - 1);
				memcpy(seg, segStart, len);
				seg[len] = 0;
				std::vector<int32> chain;
				ParseBoneChain(subModel, seg, chain);
				if (!chain.empty()) outChains.push_back(chain);
				if (*p == ';') p++;
			}
		}

		void MarkBoneSubtree(const ArrayInternal<Bone>& bones, int32 rootBone, std::vector<uint8>& mask)
		{
			if (rootBone < 0 || rootBone >= (int32)bones.nElements) return;
			mask[(size_t)rootBone] = 1;
			bool changed = true;
			while (changed)
			{
				changed = false;
				for (int32 i = 0; i < (int32)bones.nElements; i++)
				{
					if (mask[(size_t)i]) continue;
					int32 parent = bones.data[i].parentBoneId;
					if (parent >= 0 && parent < (int32)bones.nElements && mask[(size_t)parent])
					{
						mask[(size_t)i] = 1;
						changed = true;
					}
				}
			}
		}

		void BuildFoldTargets(const ISubModel& subModel, const DollSettings& doll, std::vector<int32>& foldTargets)
		{
			auto bones = subModel.GetBoneArray();
			int32 n = (int32)bones.nElements;
			foldTargets.resize((size_t)n);
			for (int32 i = 0; i < n; i++) foldTargets[(size_t)i] = i;

			for (int32 s = 0; s < doll.skinFoldCount; s++)
			{
				if (Strings::EqI(doll.skinFolds[s].subModel.c_str(), subModel.Name()) && doll.skinFolds[s].helperBones.length() > 0)
				{
					try
					{
						(void)MapSkinFolds(bones, doll.skinFolds[s].helperBones.c_str(), foldTargets.data(), n);
					}
					catch (IException&)
					{
						for (int32 i = 0; i < n; i++) foldTargets[(size_t)i] = i;
					}
					break;
				}
			}
		}

		[[nodiscard]] int32 FindHeadBone(const ISubModel& bodySubModel, const ISkeletonPose& pose, const DollSettings& doll)
		{
			if (doll.gaze.isDefined && doll.gaze.headChain.length() > 0)
			{
				std::vector<int32> chain;
				ParseBoneChain(bodySubModel, doll.gaze.headChain.c_str(), chain);
				if (!chain.empty()) return chain.back();
			}
			for (int32 i = 0; i < doll.weaponRig.capsuleCount; i++)
			{
				if (doll.weaponRig.capsules[i].part == EBodyPart::Head)
				{
					int32 b = bodySubModel.GetBoneIndex(doll.weaponRig.capsules[i].from.c_str());
					if (b >= 0) return b;
				}
			}
			std::vector<int32> spine;
			ParseBoneChain(bodySubModel, doll.spine.c_str(), spine);
			if (!spine.empty())
			{
				auto bones = bodySubModel.GetBoneArray();
				std::vector<uint8> mask((size_t)bones.nElements, 0);
				MarkBoneSubtree(bones, spine.back(), mask);
				int32 best = spine.back();
				float bestZ = pose.BindOrigin(best).z;
				for (int32 i = 0; i < (int32)bones.nElements; i++)
				{
					if (!mask[(size_t)i]) continue;
					float z = pose.BindOrigin(i).z;
					if (z > bestZ)
					{
						bestZ = z;
						best = i;
					}
				}
				return best;
			}
			return -1;
		}

		// ---- Procedural skinned mesh accumulator ----

		struct ArmourVertex
		{
			Vec3 pos{ 0, 0, 0 };
			Vec3 nrm{ 0, 0, 1 };
			RGBAb colour{ 186, 192, 202, 255 };
			float gloss = 0.78f;
			SkinWeights4 weights{};
			bool metal = false;
		};

		struct ArmourTriangle
		{
			int32 a = 0;
			int32 b = 0;
			int32 c = 0;
		};

		struct ArmourMesh
		{
			std::vector<ArmourVertex> verts;
			std::vector<ArmourTriangle> tris;
			// Set while metal plate is being added: those vertices are drawn as bare metal (see UploadBindMesh)
			bool markMetal = false;

			void Clear()
			{
				verts.clear();
				tris.clear();
			}

			int32 AddVert(Vec3 pos, Vec3 nrm, RGBAb colour, float gloss, const SkinWeights4& weights)
			{
				ArmourVertex v;
				v.pos = pos;
				v.nrm = SafeNormalize(nrm, Vec3{ 0, 0, 1 });
				v.colour = colour;
				v.gloss = clamp(gloss, 0.0f, 1.0f);
				v.weights = weights;
				v.metal = markMetal;
				verts.push_back(v);
				return (int32)verts.size() - 1;
			}

			void AddTri(int32 a, int32 b, int32 c)
			{
				if (a == b || b == c || c == a) return;
				tris.push_back(ArmourTriangle{ a, b, c });
			}

			void AddQuad(int32 a, int32 b, int32 c, int32 d)
			{
				AddTri(a, b, c);
				AddTri(a, c, d);
			}

			void AddFlatQuad(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, RGBAb colour, float gloss, const SkinWeights4& w)
			{
				Vec3 n = SafeNormalize(Cross(p1 - p0, p2 - p0), Vec3{ 0, 0, 1 });
				AddShadedQuad(p0, p1, p2, p3, n, colour, gloss, w);
			}

			// A quad whose shading normal is given, rather than the plane of the quad. Lame rims use the outward plate normal so the rim does not flash as a bright dash
			void AddShadedQuad(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n, RGBAb colour, float gloss, const SkinWeights4& w)
			{
				n = SafeNormalize(n, Vec3{ 0, 0, 1 });
				int32 i0 = AddVert(p0, n, colour, gloss, w);
				int32 i1 = AddVert(p1, n, colour, gloss, w);
				int32 i2 = AddVert(p2, n, colour, gloss, w);
				int32 i3 = AddVert(p3, n, colour, gloss, w);
				AddQuad(i0, i1, i2, i3);
			}

			void AddSolidRing(
				const std::vector<Vec3>& botIn,
				const std::vector<Vec3>& botOut,
				const std::vector<Vec3>& botNrm,
				const std::vector<Vec3>& topIn,
				const std::vector<Vec3>& topOut,
				const std::vector<Vec3>& topNrm,
				const std::vector<uint8>* cutSegMask,
				RGBAb outerColour,
				float gloss,
				const SkinWeights4& w)
			{
				int32 segs = (int32)botOut.size();
				if (segs < 3) return;
				RGBAb innerColour = ScaleColour(outerColour, 0.45f);
				RGBAb rimColour = ScaleColour(outerColour, 0.82f);

				auto isCut = [cutSegMask, segs](int32 seg) -> bool
				{
					if (!cutSegMask || (int32)cutSegMask->size() < segs) return false;
					int32 idx = ((seg % segs) + segs) % segs;
					return (*cutSegMask)[(size_t)idx] != 0;
				};

				for (int32 i = 0; i < segs; i++)
				{
					if (isCut(i)) continue;
					int32 j = (i + 1) % segs;

					int32 ob0 = AddVert(botOut[(size_t)i], botNrm[(size_t)i], outerColour, gloss, w);
					int32 ob1 = AddVert(botOut[(size_t)j], botNrm[(size_t)j], outerColour, gloss, w);
					int32 ot1 = AddVert(topOut[(size_t)j], topNrm[(size_t)j], outerColour, gloss, w);
					int32 ot0 = AddVert(topOut[(size_t)i], topNrm[(size_t)i], outerColour, gloss, w);
					AddQuad(ob0, ob1, ot1, ot0);

					int32 ib0 = AddVert(botIn[(size_t)i], -botNrm[(size_t)i], innerColour, gloss * 0.4f, w);
					int32 ib1 = AddVert(botIn[(size_t)j], -botNrm[(size_t)j], innerColour, gloss * 0.4f, w);
					int32 it1 = AddVert(topIn[(size_t)j], -topNrm[(size_t)j], innerColour, gloss * 0.4f, w);
					int32 it0 = AddVert(topIn[(size_t)i], -topNrm[(size_t)i], innerColour, gloss * 0.4f, w);
					AddQuad(ib1, ib0, it0, it1);

					AddShadedQuad(botIn[(size_t)i], botIn[(size_t)j], botOut[(size_t)j], botOut[(size_t)i], botNrm[(size_t)i] + botNrm[(size_t)j], rimColour, gloss * 0.85f, w);
					AddShadedQuad(topOut[(size_t)i], topOut[(size_t)j], topIn[(size_t)j], topIn[(size_t)i], topNrm[(size_t)i] + topNrm[(size_t)j], rimColour, gloss * 0.85f, w);

					if (isCut(i - 1))
					{
						AddShadedQuad(botIn[(size_t)i], botOut[(size_t)i], topOut[(size_t)i], topIn[(size_t)i], botNrm[(size_t)i] + topNrm[(size_t)i], rimColour, gloss * 0.85f, w);
					}
					if (isCut(i + 1))
					{
						AddShadedQuad(botOut[(size_t)j], botIn[(size_t)j], topIn[(size_t)j], topOut[(size_t)j], botNrm[(size_t)j] + topNrm[(size_t)j], rimColour, gloss * 0.85f, w);
					}
				}
			}

			// A lame built from several rows of stations along the limb, so a plate can taper and swell along its length.
			// innerPts, outerPts and normals hold rows * segs entries, row 0 at the top (proximal) rim and row rows-1 at the bottom rim.
			// Only the two end rims are closed; the rows between are smooth stations of one plate.
			void AddSolidLame(
				int32 rows,
				int32 segs,
				const std::vector<Vec3>& innerPts,
				const std::vector<Vec3>& outerPts,
				const std::vector<Vec3>& normals,
				RGBAb outerColour,
				float gloss,
				const SkinWeights4& w)
			{
				if (rows < 2 || segs < 3) return;
				RGBAb innerColour = ScaleColour(outerColour, 0.45f);
				RGBAb rimColour = ScaleColour(outerColour, 0.82f);

				std::vector<int32> outIdx((size_t)(rows * segs), -1);
				std::vector<int32> inIdx((size_t)(rows * segs), -1);
				for (int32 r = 0; r < rows; r++)
				{
					for (int32 c = 0; c < segs; c++)
					{
						size_t k = (size_t)(r * segs + c);
						outIdx[k] = AddVert(outerPts[k], normals[k], outerColour, gloss, w);
						inIdx[k] = AddVert(innerPts[k], -normals[k], innerColour, gloss * 0.4f, w);
					}
				}

				for (int32 r = 0; r < rows - 1; r++)
				{
					for (int32 c = 0; c < segs; c++)
					{
						int32 d = (c + 1) % segs;
						size_t t0 = (size_t)(r * segs + c);
						size_t t1 = (size_t)(r * segs + d);
						size_t b1 = (size_t)((r + 1) * segs + d);
						size_t b0 = (size_t)((r + 1) * segs + c);

						// Same winding as AddSolidRing: bottom i, bottom j, top j, top i on the outside
						AddQuad(outIdx[b0], outIdx[b1], outIdx[t1], outIdx[t0]);
						AddQuad(inIdx[b1], inIdx[b0], inIdx[t0], inIdx[t1]);
					}
				}

				// End rims take the outward plate normal beside them, as AddSolidRing does, so they do not flash as bright dashes
				size_t botRow = (size_t)((rows - 1) * segs);
				for (int32 c = 0; c < segs; c++)
				{
					size_t d = (size_t)((c + 1) % segs);
					AddShadedQuad(innerPts[botRow + (size_t)c], innerPts[botRow + d], outerPts[botRow + d], outerPts[botRow + (size_t)c], normals[botRow + (size_t)c] + normals[botRow + d], rimColour, gloss * 0.85f, w);
					AddShadedQuad(outerPts[(size_t)c], outerPts[d], innerPts[d], innerPts[(size_t)c], normals[(size_t)c] + normals[d], rimColour, gloss * 0.85f, w);
				}
			}

			void AddThickGrid(
				int32 rows,
				int32 cols,
				bool wrapCols,
				const std::vector<Vec3>& innerPts,
				const std::vector<Vec3>& outerPts,
				const std::vector<Vec3>& normals,
				RGBAb outerColour,
				float gloss,
				const SkinWeights4& w)
			{
				if (rows < 2 || cols < 2) return;
				RGBAb innerColour = ScaleColour(outerColour, 0.55f);
				RGBAb rimColour = ScaleColour(outerColour, 0.85f);

				std::vector<int32> outIdx((size_t)(rows * cols), -1);
				std::vector<int32> inIdx((size_t)(rows * cols), -1);
				for (int32 r = 0; r < rows; r++)
				{
					for (int32 c = 0; c < cols; c++)
					{
						size_t k = (size_t)(r * cols + c);
						outIdx[k] = AddVert(outerPts[k], normals[k], outerColour, gloss, w);
						inIdx[k] = AddVert(innerPts[k], -normals[k], innerColour, gloss * 0.45f, w);
					}
				}

				int32 colQuads = wrapCols ? cols : (cols - 1);
				for (int32 r = 0; r < rows - 1; r++)
				{
					for (int32 c = 0; c < colQuads; c++)
					{
						int32 cNext = (c + 1) % cols;
						size_t k00 = (size_t)(r * cols + c);
						size_t k01 = (size_t)(r * cols + cNext);
						size_t k11 = (size_t)((r + 1) * cols + cNext);
						size_t k10 = (size_t)((r + 1) * cols + c);

						AddQuad(outIdx[k00], outIdx[k01], outIdx[k11], outIdx[k10]);
						AddQuad(inIdx[k01], inIdx[k00], inIdx[k10], inIdx[k11]);
					}
				}

				for (int32 c = 0; c < colQuads; c++)
				{
					int32 cNext = (c + 1) % cols;
					size_t b0 = (size_t)c;
					size_t b1 = (size_t)cNext;
					AddFlatQuad(innerPts[b0], innerPts[b1], outerPts[b1], outerPts[b0], rimColour, gloss * 0.85f, w);

					size_t t0 = (size_t)((rows - 1) * cols + c);
					size_t t1 = (size_t)((rows - 1) * cols + cNext);
					AddFlatQuad(outerPts[t0], outerPts[t1], innerPts[t1], innerPts[t0], rimColour, gloss * 0.85f, w);
				}

				if (!wrapCols)
				{
					for (int32 r = 0; r < rows - 1; r++)
					{
						size_t l0 = (size_t)(r * cols);
						size_t l1 = (size_t)((r + 1) * cols);
						AddFlatQuad(innerPts[l0], outerPts[l0], outerPts[l1], innerPts[l1], rimColour, gloss * 0.85f, w);

						size_t r0 = (size_t)(r * cols + (cols - 1));
						size_t r1 = (size_t)((r + 1) * cols + (cols - 1));
						AddFlatQuad(outerPts[r0], innerPts[r0], innerPts[r1], outerPts[r1], rimColour, gloss * 0.85f, w);
					}
				}
			}

			void AddSphericalHull(
				Vec3 center,
				Vec3 fwdDir,
				Vec3 sideDir,
				Vec3 upDir,
				float rx,
				float ry,
				float rz,
				float azHalfRad,
				float elHalfRad,
				float thickness,
				float keelRidge,
				RGBAb colour,
				float gloss,
				const SkinWeights4& w)
			{
				const int32 elSegs = 10;
				const int32 azSegs = 14;
				int32 rows = elSegs + 1;
				int32 cols = azSegs + 1;
				std::vector<Vec3> innerPts((size_t)(rows * cols));
				std::vector<Vec3> outerPts((size_t)(rows * cols));
				std::vector<Vec3> norms((size_t)(rows * cols));

				for (int32 r = 0; r < rows; r++)
				{
					float vFrac = (float)r / (float)elSegs;
					float el = -elHalfRad + vFrac * (2.0f * elHalfRad);
					float ce = cosf(el);
					float se = sinf(el);
					for (int32 c = 0; c < cols; c++)
					{
						float uFrac = (float)c / (float)azSegs;
						float az = -azHalfRad + uFrac * (2.0f * azHalfRad);
						float ca = cosf(az);
						float sa = sinf(az);

						Vec3 unitDir = fwdDir * (ce * ca) + sideDir * (ce * sa) + upDir * se;
						float ridge = keelRidge * powf(max(0.0f, ca), 6.0f) * ce;
						Vec3 pIn = center + fwdDir * ((rx + ridge) * ce * ca) + sideDir * (ry * ce * sa) + upDir * (rz * se);
						Vec3 n = SafeNormalize(
							fwdDir * (ce * ca / max(rx, 0.005f)) +
							sideDir * (ce * sa / max(ry, 0.005f)) +
							upDir * (se / max(rz, 0.005f)),
							unitDir);
						size_t k = (size_t)(r * cols + c);
						innerPts[k] = pIn;
						outerPts[k] = pIn + n * thickness;
						norms[k] = n;
					}
				}
				AddThickGrid(rows, cols, false, innerPts, outerPts, norms, colour, gloss, w);
			}

			void AddRibbonStrap(
				const std::vector<Vec3>& path,
				const std::vector<Vec3>& pathOutNrm,
				float width,
				float thickness,
				RGBAb colour,
				float gloss,
				const SkinWeights4& w)
			{
				int32 n = (int32)path.size();
				if (n < 2) return;
				float halfW = 0.5f * width;
				std::vector<Vec3> innerPts((size_t)(n * 2));
				std::vector<Vec3> outerPts((size_t)(n * 2));
				std::vector<Vec3> norms((size_t)(n * 2));

				for (int32 i = 0; i < n; i++)
				{
					Vec3 tangent = i == 0 ? (path[1] - path[0]) : (i == n - 1 ? (path[(size_t)(n - 1)] - path[(size_t)(n - 2)]) : (path[(size_t)(i + 1)] - path[(size_t)(i - 1)]));
					tangent = SafeNormalize(tangent, Vec3{ 0, 0, 1 });
					Vec3 nrm = SafeNormalize(pathOutNrm[(size_t)i], Vec3{ 1, 0, 0 });
					Vec3 side = SafeNormalize(Cross(tangent, nrm), Vec3{ 0, 1, 0 });
					nrm = SafeNormalize(Cross(side, tangent), nrm);

					size_t k0 = (size_t)(i * 2 + 0);
					size_t k1 = (size_t)(i * 2 + 1);
					innerPts[k0] = path[(size_t)i] - side * halfW;
					innerPts[k1] = path[(size_t)i] + side * halfW;
					outerPts[k0] = innerPts[k0] + nrm * thickness;
					outerPts[k1] = innerPts[k1] + nrm * thickness;
					norms[k0] = nrm;
					norms[k1] = nrm;
				}
				AddThickGrid(n, 2, false, innerPts, outerPts, norms, colour, gloss, w);
			}
		};

		// ---- Head geometry measurement ----

		struct HeadMetrics
		{
			int32 headBone = -1;
			Vec3 center{ 0, 0, 1.60f };
			float rx = 0.095f;
			float ry = 0.076f;
			float rz = 0.110f;
			float chinZ = 1.49f;
			float eyeZ = 1.60f;
			float browZ = 1.63f;
			float crownZ = 1.71f;
			bool valid = false;
		};

		void MeasureHead(
			const ISubModel& bodySubModel,
			const std::vector<const ISubModel*>& appendages,
			const ISkeletonPose& pose,
			const DollSettings& doll,
			Vec3 fwd,
			Vec3 left,
			OUT HeadMetrics& out)
		{
			out = HeadMetrics{};
			out.headBone = FindHeadBone(bodySubModel, pose, doll);
			if (out.headBone < 0) return;

			Vec3 headOrigin = pose.BindOrigin(out.headBone);
			Vec3 neckOrigin = headOrigin;
			int32 parentBone = pose.Parent(out.headBone);
			if (parentBone >= 0) neckOrigin = pose.BindOrigin(parentBone);

			float minZGate = min(headOrigin.z, neckOrigin.z) - 0.02f;
			float minF = 1.0e9f, maxF = -1.0e9f;
			float minL = 1.0e9f, maxL = -1.0e9f;
			float minZ = 1.0e9f, maxZ = -1.0e9f;
			int32 count = 0;

			auto sampleSubModel = [&](const ISubModel& sm, bool requireHeadWeight)
			{
				if (sm.GetLODCount() <= 0) return;
				auto bones = sm.GetBoneArray();
				int32 smHead = sm.GetBoneIndex(bodySubModel.GetBoneArray().data[out.headBone].boneName);
				std::vector<uint8> headMask((size_t)bones.nElements, 0);
				if (smHead >= 0) MarkBoneSubtree(bones, smHead, headMask);

				auto verts = sm.Lod(0).GetVertexArray();
				for (int32 i = 0; i < (int32)verts.nElements; i++)
				{
					const Vertex& v = verts.data[i];
					if (v.position.z < minZGate) continue;
					if (requireHeadWeight && smHead >= 0)
					{
						int32 headW = 0;
						for (int32 k = 0; k < Vertex::MAX_INFLUENCES; k++)
						{
							int32 b = v.influences[k].boneId;
							if (b >= 0 && b < (int32)headMask.size() && headMask[(size_t)b])
							{
								headW += v.influences[k].weight;
							}
						}
						if (headW < 1000) continue;
					}
					float f = Dot(v.position - headOrigin, fwd);
					float l = Dot(v.position - headOrigin, left);
					float z = v.position.z;
					if (fabsf(f) > 0.25f || fabsf(l) > 0.20f || z > headOrigin.z + 0.35f) continue;
					minF = min(minF, f); maxF = max(maxF, f);
					minL = min(minL, l); maxL = max(maxL, l);
					minZ = min(minZ, z); maxZ = max(maxZ, z);
					count++;
				}
			};

			for (const ISubModel* sm : appendages)
			{
				if (!sm) continue;
				if (doll.face.length() > 0 && Strings::EqI(sm->Name(), doll.face.c_str()))
				{
					sampleSubModel(*sm, true);
				}
			}
			if (count < 50)
			{
				sampleSubModel(bodySubModel, true);
			}

			if (count >= 50)
			{
				float cf = 0.5f * (minF + maxF);
				float cl = 0.5f * (minL + maxL);
				float cz = 0.5f * (minZ + maxZ);
				out.center = Vec3{ 0, 0, cz } + fwd * (Dot(headOrigin, fwd) + cf) + left * (Dot(headOrigin, left) + cl);
				out.rx = clamp(0.5f * (maxF - minF), 0.065f, 0.16f);
				out.ry = clamp(0.5f * (maxL - minL), 0.055f, 0.14f);
				out.rz = clamp(0.5f * (maxZ - minZ), 0.075f, 0.18f);
				out.chinZ = minZ;
				out.crownZ = maxZ;
				out.eyeZ = minZ + 0.52f * (maxZ - minZ);
				out.browZ = minZ + 0.64f * (maxZ - minZ);
			}
			else
			{
				out.center = headOrigin + Vec3{ 0, 0, 0.08f } + fwd * 0.015f;
				out.rx = 0.095f;
				out.ry = 0.076f;
				out.rz = 0.110f;
				out.chinZ = out.center.z - out.rz;
				out.crownZ = out.center.z + out.rz;
				out.eyeZ = out.center.z + 0.005f;
				out.browZ = out.center.z + 0.032f;
			}
			out.valid = true;
		}

		// ---- Headwear builders ----

		struct HeadTransform
		{
			Vec3 pivot{ 0, 0, 0 };
			Vec3 fwd{ 1, 0, 0 };
			Vec3 left{ 0, 1, 0 };
			Vec3 up{ 0, 0, 1 };
			float scale = 1.0f;
			float vOffset = 0.0f;
			float cosTilt = 1.0f;
			float sinTilt = 0.0f;

			Vec3 Point(float f, float l, float u) const
			{
				float sf = f * scale;
				float sl = l * scale;
				float su = u * scale;
				float rf = sf * cosTilt + su * sinTilt;
				float ru = -sf * sinTilt + su * cosTilt;
				return pivot + fwd * rf + left * sl + up * (ru + vOffset);
			}

			Vec3 Dir(float f, float l, float u) const
			{
				float rf = f * cosTilt + u * sinTilt;
				float ru = -f * sinTilt + u * cosTilt;
				return SafeNormalize(fwd * rf + left * l + up * ru, up);
			}
		};

		HeadTransform MakeHeadTransform(const HeadMetrics& hm, Vec3 fwd, Vec3 left, const HeadwearSettings& hw)
		{
			HeadTransform ht;
			ht.pivot = hm.center;
			ht.fwd = fwd;
			ht.left = left;
			ht.up = Vec3{ 0, 0, 1 };
			ht.scale = clamp(hw.scale, 0.70f, 1.40f);
			ht.vOffset = clamp(hw.verticalOffset, -0.06f, 0.06f);
			float rad = clamp(hw.tiltDegrees, -25.0f, 25.0f) * (ARMOUR_PI / 180.0f);
			ht.cosTilt = cosf(rad);
			ht.sinTilt = sinf(rad);
			return ht;
		}

		void BuildBowlerOrTopHat(ArmourMesh& mesh, const HeadMetrics& hm, Vec3 fwd, Vec3 left, const HeadwearSettings& hw, bool isTopHat)
		{
			const HeadTransform ht = MakeHeadTransform(hm, fwd, left, hw);
			const SkinWeights4 w = MakeRigidWeight(hm.headBone);
			const int32 segs = 32;
			const float rx0 = hm.rx + hw.clearance;
			const float ry0 = hm.ry + hw.clearance;
			const float brimZ = (hm.browZ - hm.center.z) + 0.015f;
			const float crownH = clamp(hw.crownHeight, 0.06f, 0.30f);
			const float brimW = clamp(hw.brimWidth, 0.01f, 0.12f);
			const float curl = clamp(hw.brimCurl, 0.0f, 1.0f);
			const float thick = clamp(hw.thickness, 0.001f, 0.015f);
			const float flare = isTopHat ? clamp(hw.crownFlare, -0.15f, 0.25f) : 0.0f;

			const int32 crownRows = isTopHat ? 10 : 12;
			std::vector<Vec3> cIn((size_t)(crownRows * segs));
			std::vector<Vec3> cOut((size_t)(crownRows * segs));
			std::vector<Vec3> cNrm((size_t)(crownRows * segs));

			for (int32 r = 0; r < crownRows; r++)
			{
				float t = (float)r / (float)(crownRows - 1);
				float radScale = 1.0f;
				float zLocal = brimZ;
				float nr = 1.0f;
				float nz = 0.0f;

				if (isTopHat)
				{
					if (r < crownRows - 2)
					{
						float st = (float)r / (float)(crownRows - 3);
						radScale = 1.0f + flare * st - 0.025f * sinf(st * ARMOUR_PI);
						zLocal = brimZ + crownH * st;
						nr = 1.0f;
						nz = -flare * 0.2f;
					}
					else if (r == crownRows - 2)
					{
						radScale = (1.0f + flare) * 0.65f;
						zLocal = brimZ + crownH + 0.004f;
						nr = 0.15f;
						nz = 1.0f;
					}
					else
					{
						radScale = 0.02f;
						zLocal = brimZ + crownH + 0.006f;
						nr = 0.0f;
						nz = 1.0f;
					}
				}
				else
				{
					float phi = t * (0.495f * ARMOUR_PI);
					radScale = max(0.02f, cosf(phi));
					zLocal = brimZ + crownH * sinf(phi);
					nr = cosf(phi);
					nz = sinf(phi);
				}

				for (int32 c = 0; c < segs; c++)
				{
					float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
					float ca = cosf(ang);
					float sa = sinf(ang);
					float pf = rx0 * radScale * ca;
					float pl = ry0 * radScale * sa;
					Vec3 n = ht.Dir(nr * ca, nr * sa, nz);
					Vec3 pIn = ht.Point(pf, pl, zLocal);
					size_t k = (size_t)(r * segs + c);
					cIn[k] = pIn;
					cOut[k] = pIn + n * thick;
					cNrm[k] = n;
				}
			}
			mesh.AddThickGrid(crownRows, segs, true, cIn, cOut, cNrm, hw.colour, hw.gloss, w);

			const float bandH = isTopHat ? 0.028f : 0.020f;
			std::vector<Vec3> bBotIn((size_t)segs), bBotOut((size_t)segs), bBotNrm((size_t)segs);
			std::vector<Vec3> bTopIn((size_t)segs), bTopOut((size_t)segs), bTopNrm((size_t)segs);
			for (int32 c = 0; c < segs; c++)
			{
				float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
				float ca = cosf(ang);
				float sa = sinf(ang);
				Vec3 n = ht.Dir(ca, sa, 0.0f);
				Vec3 p0 = ht.Point((rx0 + thick) * ca, (ry0 + thick) * sa, brimZ + 0.002f);
				Vec3 p1 = ht.Point((rx0 + thick) * ca, (ry0 + thick) * sa, brimZ + 0.002f + bandH);
				bBotIn[(size_t)c] = p0;
				bBotOut[(size_t)c] = p0 + n * 0.0022f;
				bBotNrm[(size_t)c] = n;
				bTopIn[(size_t)c] = p1;
				bTopOut[(size_t)c] = p1 + n * 0.0022f;
				bTopNrm[(size_t)c] = n;
			}
			mesh.AddSolidRing(bBotIn, bBotOut, bBotNrm, bTopIn, bTopOut, bTopNrm, nullptr, hw.trimColour, hw.gloss * 1.15f, w);

			const int32 brimRows = 6;
			std::vector<Vec3> brIn((size_t)(brimRows * segs));
			std::vector<Vec3> brOut((size_t)(brimRows * segs));
			std::vector<Vec3> brNrm((size_t)(brimRows * segs));
			for (int32 r = 0; r < brimRows; r++)
			{
				float u = (float)r / (float)(brimRows - 1);
				for (int32 c = 0; c < segs; c++)
				{
					float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
					float ca = cosf(ang);
					float sa = sinf(ang);
					float sideFactor = 0.5f + 0.5f * sa * sa;
					float curlLift = curl * brimW * 0.55f * u * u * (0.45f + 0.85f * sideFactor);
					float frontDip = -0.006f * u * ca * ca;
					float radF = rx0 + brimW * u;
					float radL = ry0 + brimW * u;
					Vec3 pIn = ht.Point(radF * ca, radL * sa, brimZ + curlLift + frontDip);
					Vec3 n = ht.Dir(-curl * 0.35f * u * ca, -curl * 0.55f * u * sa, 1.0f);
					size_t k = (size_t)(r * segs + c);
					brIn[k] = pIn - n * thick;
					brOut[k] = pIn;
					brNrm[k] = n;
				}
			}
			mesh.AddThickGrid(brimRows, segs, true, brIn, brOut, brNrm, hw.colour, hw.gloss, w);
		}

		void BuildArmet(ArmourMesh& mesh, const HeadMetrics& hm, Vec3 fwd, Vec3 left, const ArmourSettings& settings)
		{
			const HeadwearSettings& hw = settings.headwear;
			const HeadTransform ht = MakeHeadTransform(hm, fwd, left, hw);
			const SkinWeights4 w = MakeRigidWeight(hm.headBone);
			const int32 rings = clamp(hw.ringCount, 6, 20);
			const int32 segs = 36;
			const float rx0 = hm.rx + hw.clearance + 0.008f;
			const float ry0 = hm.ry + hw.clearance + 0.008f;
			const float thick = clamp(hw.thickness, 0.0015f, 0.015f);
			const float visorProj = clamp(hw.visorProjection, 0.0f, 0.08f);
			const float slotHalfH = 0.5f * clamp(hw.eyeSlotHeight, 0.006f, 0.035f);
			const float slotHalfRad = clamp(hw.eyeSlotAngleDeg, 25.0f, 90.0f) * (ARMOUR_PI / 180.0f);

			const float zBottom = (hm.chinZ - hm.center.z) - 0.025f;
			const float zTop = (hm.crownZ - hm.center.z) + hw.clearance + 0.022f;
			const float zEye = (hm.eyeZ - hm.center.z) + 0.004f;

			auto sampleProfile = [&](float t, float ang, OUT float& pf, OUT float& pl, OUT float& pz, OUT Vec3& nLocal)
			{
				pz = zBottom + t * (zTop - zBottom);
				float ca = cosf(ang);
				float sa = sinf(ang);

				float scaleR = 1.0f;
				if (t > 0.55f)
				{
					float u = (t - 0.55f) / 0.45f;
					scaleR = max(0.06f, cosf(u * 0.485f * ARMOUR_PI));
				}
				else if (t < 0.25f)
				{
					float u = (0.25f - t) / 0.25f;
					scaleR = 1.0f - 0.14f * u;
				}

				float visorEnv = expf(-((t - 0.46f) * (t - 0.46f)) / 0.032f);
				float frontKeel = ca > 0.0f ? powf(ca, 2.5f) * visorProj * visorEnv : 0.0f;

				float combEnv = t > 0.50f ? sinf(((t - 0.50f) / 0.50f) * ARMOUR_PI) : 0.0f;
				float combRidge = powf(fabsf(ca), 10.0f) * 0.012f * combEnv;

				pf = (rx0 * scaleR + frontKeel + combRidge) * ca;
				pl = (ry0 * scaleR) * sa;
				float nz = t > 0.55f ? sinf(((t - 0.55f) / 0.45f) * 0.485f * ARMOUR_PI) : 0.0f;
				nLocal = SafeNormalize(Vec3{ ca / max(rx0, 0.02f), sa / max(ry0, 0.02f), nz * 6.0f }, Vec3{ ca, sa, nz });
			};

			std::vector<Vec3> botIn((size_t)segs), botOut((size_t)segs), botNrm((size_t)segs);
			std::vector<Vec3> topIn((size_t)segs), topOut((size_t)segs), topNrm((size_t)segs);
			std::vector<uint8> cutMask((size_t)segs, 0);

			for (int32 r = 0; r < rings; r++)
			{
				float t0 = (float)r / (float)rings;
				float t1 = min(1.0f, (float)(r + 1) / (float)rings + 0.012f);
				float zMid = zBottom + 0.5f * (t0 + t1) * (zTop - zBottom);
				bool inEyeBand = fabsf(zMid - zEye) <= (slotHalfH + 0.35f * (zTop - zBottom) / (float)rings);

				float lameStep = 0.0018f * (float)(r % 2);
				for (int32 c = 0; c < segs; c++)
				{
					float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
					float signedAng = ang > ARMOUR_PI ? (ang - ARMOUR_TWO_PI) : ang;
					cutMask[(size_t)c] = (inEyeBand && fabsf(signedAng) < slotHalfRad) ? 1 : 0;

					float f0 = 0.0f, l0 = 0.0f, z0 = 0.0f;
					float f1 = 0.0f, l1 = 0.0f, z1 = 0.0f;
					Vec3 n0{}, n1{};
					sampleProfile(t0, ang, f0, l0, z0, n0);
					sampleProfile(t1, ang, f1, l1, z1, n1);

					Vec3 wn0 = ht.Dir(n0.x, n0.y, n0.z);
					Vec3 wn1 = ht.Dir(n1.x, n1.y, n1.z);
					Vec3 p0 = ht.Point(f0, l0, z0) + wn0 * lameStep;
					Vec3 p1 = ht.Point(f1, l1, z1);

					botIn[(size_t)c] = p0;
					botOut[(size_t)c] = p0 + wn0 * thick;
					botNrm[(size_t)c] = wn0;
					topIn[(size_t)c] = p1;
					topOut[(size_t)c] = p1 + wn1 * thick;
					topNrm[(size_t)c] = wn1;
				}
				mesh.AddSolidRing(botIn, botOut, botNrm, topIn, topOut, topNrm, &cutMask, settings.metalColour, settings.metalGloss, w);
			}
		}

		void BuildBascinet(ArmourMesh& mesh, const HeadMetrics& hm, Vec3 fwd, Vec3 left, const ArmourSettings& settings)
		{
			const HeadwearSettings& hw = settings.headwear;
			const HeadTransform ht = MakeHeadTransform(hm, fwd, left, hw);
			const SkinWeights4 w = MakeRigidWeight(hm.headBone);
			const int32 rings = clamp(hw.ringCount, 6, 20);
			const int32 segs = 36;
			const float rx0 = hm.rx + hw.clearance + 0.008f;
			const float ry0 = hm.ry + hw.clearance + 0.008f;
			const float thick = clamp(hw.thickness, 0.0015f, 0.015f);
			const float crownPt = clamp(hw.crownPoint, 0.0f, 0.12f);

			const float zBottom = (hm.chinZ - hm.center.z) - 0.020f;
			const float zBrow = (hm.browZ - hm.center.z) + 0.006f;
			const float zTop = (hm.crownZ - hm.center.z) + hw.clearance + 0.018f + crownPt;

			std::vector<Vec3> botIn((size_t)segs), botOut((size_t)segs), botNrm((size_t)segs);
			std::vector<Vec3> topIn((size_t)segs), topOut((size_t)segs), topNrm((size_t)segs);
			std::vector<uint8> cutMask((size_t)segs, 0);

			auto sampleBascinet = [&](float t, float ang, OUT float& pf, OUT float& pl, OUT float& pz, OUT Vec3& nLocal)
			{
				pz = zBottom + t * (zTop - zBottom);
				float ca = cosf(ang);
				float sa = sinf(ang);

				float scaleR = 1.0f;
				float backShift = 0.0f;
				if (t > 0.48f)
				{
					float u = (t - 0.48f) / 0.52f;
					scaleR = max(0.03f, powf(1.0f - u * u, 0.65f));
					backShift = -0.020f * u;
				}
				else
				{
					float u = (0.48f - t) / 0.48f;
					scaleR = 1.0f + 0.10f * u * u;
				}
				pf = rx0 * scaleR * ca + backShift;
				pl = ry0 * scaleR * sa;
				float nz = t > 0.48f ? (t - 0.48f) * 1.4f : -0.1f;
				nLocal = SafeNormalize(Vec3{ ca / max(rx0, 0.02f), sa / max(ry0, 0.02f), nz * 5.0f }, Vec3{ ca, sa, nz });
			};

			for (int32 r = 0; r < rings; r++)
			{
				float t0 = (float)r / (float)rings;
				float t1 = min(1.0f, (float)(r + 1) / (float)rings + 0.012f);
				float zMid = zBottom + 0.5f * (t0 + t1) * (zTop - zBottom);

				float faceHalfAngle = 0.0f;
				if (zMid < zBrow)
				{
					float belowFrac = clamp((zBrow - zMid) / max(zBrow - zBottom, 0.04f), 0.0f, 1.0f);
					faceHalfAngle = (52.0f + 16.0f * belowFrac) * (ARMOUR_PI / 180.0f);
				}

				for (int32 c = 0; c < segs; c++)
				{
					float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
					float signedAng = ang > ARMOUR_PI ? (ang - ARMOUR_TWO_PI) : ang;
					cutMask[(size_t)c] = (faceHalfAngle > 0.01f && fabsf(signedAng) < faceHalfAngle) ? 1 : 0;

					float f0 = 0.0f, l0 = 0.0f, z0 = 0.0f;
					float f1 = 0.0f, l1 = 0.0f, z1 = 0.0f;
					Vec3 n0{}, n1{};
					sampleBascinet(t0, ang, f0, l0, z0, n0);
					sampleBascinet(t1, ang, f1, l1, z1, n1);

					Vec3 wn0 = ht.Dir(n0.x, n0.y, n0.z);
					Vec3 wn1 = ht.Dir(n1.x, n1.y, n1.z);
					Vec3 p0 = ht.Point(f0, l0, z0);
					Vec3 p1 = ht.Point(f1, l1, z1);

					botIn[(size_t)c] = p0;
					botOut[(size_t)c] = p0 + wn0 * thick;
					botNrm[(size_t)c] = wn0;
					topIn[(size_t)c] = p1;
					topOut[(size_t)c] = p1 + wn1 * thick;
					topNrm[(size_t)c] = wn1;
				}
				mesh.AddSolidRing(botIn, botOut, botNrm, topIn, topOut, topNrm, &cutMask, settings.metalColour, settings.metalGloss, w);
			}

			const float nasalLen = clamp(hw.nasalLength, 0.03f, 0.14f);
			const float nasalW = clamp(hw.nasalWidth, 0.006f, 0.035f);
			const float nasalProj = clamp(hw.nasalProjection, 0.004f, 0.045f);
			const int32 nasalSteps = 8;
			std::vector<Vec3> nasalPath;
			std::vector<Vec3> nasalNrm;
			nasalPath.reserve((size_t)nasalSteps);
			nasalNrm.reserve((size_t)nasalSteps);
			for (int32 i = 0; i < nasalSteps; i++)
			{
				float u = (float)i / (float)(nasalSteps - 1);
				float zN = (zBrow + 0.015f) - u * nasalLen;
				float fN = rx0 + thick + nasalProj * sinf(min(1.0f, u * 1.35f) * 0.5f * ARMOUR_PI);
				nasalPath.push_back(ht.Point(fN, 0.0f, zN));
				nasalNrm.push_back(ht.Dir(1.0f, 0.0f, 0.1f * (1.0f - u)));
			}
			mesh.AddRibbonStrap(nasalPath, nasalNrm, nasalW, max(thick * 1.25f, 0.0035f), settings.metalColour, settings.metalGloss, w);
		}

		void BuildVictorianBonnet(ArmourMesh& mesh, const HeadMetrics& hm, Vec3 fwd, Vec3 left, const HeadwearSettings& hw)
		{
			const HeadTransform ht = MakeHeadTransform(hm, fwd, left, hw);
			const SkinWeights4 w = MakeRigidWeight(hm.headBone);
			const float rx0 = hm.rx + hw.clearance + 0.006f;
			const float ry0 = hm.ry + hw.clearance + 0.006f;
			const float thick = clamp(hw.thickness, 0.0015f, 0.012f);
			const float brimDepth = clamp(hw.bonnetBrimDepth, 0.03f, 0.20f);
			const float brimFlare = clamp(hw.bonnetBrimFlare, -0.20f, 0.80f);
			const float crownH = clamp(hw.bonnetCrownHeight, 0.0f, 0.12f);
			const float ribbonLen = clamp(hw.bonnetRibbonLength, 0.0f, 0.35f);

			const bool isPoke = hw.type == EHeadwearType::PokeBonnet;
			const bool isSpoon = hw.type == EHeadwearType::SpoonBonnet;
			const bool isCapote = hw.type == EHeadwearType::CapoteBonnet;

			const int32 cRows = 10;
			const int32 cCols = 22;
			std::vector<Vec3> cIn((size_t)(cRows * cCols));
			std::vector<Vec3> cOut((size_t)(cRows * cCols));
			std::vector<Vec3> cNrm((size_t)(cRows * cCols));

			float crownBack = isPoke ? (rx0 + crownH * 0.85f) : (isSpoon ? (rx0 + crownH * 0.55f) : (rx0 + crownH * 0.45f));
			float crownTop = hm.rz + hw.clearance + (isPoke ? crownH * 0.50f : (isSpoon ? crownH * 0.35f : crownH * 0.40f));
			float archSpan = isCapote ? (0.68f * ARMOUR_PI) : (0.60f * ARMOUR_PI);

			for (int32 r = 0; r < cRows; r++)
			{
				float u = (float)r / (float)(cRows - 1);
				float phi = 0.06f + u * (0.50f * ARMOUR_PI - 0.06f);
				float sp = sinf(phi);
				float cp = cosf(phi);
				float pleat = isCapote ? (0.0045f * sinf(u * 5.0f * ARMOUR_TWO_PI)) : 0.0f;

				for (int32 c = 0; c < cCols; c++)
				{
					float vFrac = (float)c / (float)(cCols - 1);
					float theta = -archSpan + vFrac * (2.0f * archSpan);
					float st = sinf(theta);
					float ct = cosf(theta);

					float pf = -crownBack * cp + 0.01f;
					float pl = (ry0 + pleat) * sp * st;
					float pz = (crownTop + pleat) * sp * ct + 0.01f;
					Vec3 n = ht.Dir(-cp, sp * st, sp * ct);
					Vec3 pIn = ht.Point(pf, pl, pz);
					size_t k = (size_t)(r * cCols + c);
					cIn[k] = pIn;
					cOut[k] = pIn + n * thick;
					cNrm[k] = n;
				}
			}
			mesh.AddThickGrid(cRows, cCols, false, cIn, cOut, cNrm, hw.colour, hw.gloss, w);

			const int32 bRows = 8;
			const int32 bCols = 24;
			std::vector<Vec3> bIn((size_t)(bRows * bCols));
			std::vector<Vec3> bOut((size_t)(bRows * bCols));
			std::vector<Vec3> bNrm((size_t)(bRows * bCols));

			for (int32 r = 0; r < bRows; r++)
			{
				float u = (float)r / (float)(bRows - 1);
				for (int32 c = 0; c < bCols; c++)
				{
					float vFrac = (float)c / (float)(bCols - 1);
					float theta = -archSpan + vFrac * (2.0f * archSpan);
					float st = sinf(theta);
					float ct = cosf(theta);
					float topFocus = max(0.0f, ct);

					float depth = brimDepth;
					float sideExpand = 0.0f;
					float topLift = 0.0f;
					float scallop = 0.0f;

					if (isPoke)
					{
						depth = brimDepth * (0.65f + 0.55f * topFocus);
						sideExpand = brimFlare * brimDepth * 0.60f * u;
						topLift = brimFlare * brimDepth * 0.35f * u * topFocus;
					}
					else if (isSpoon)
					{
						depth = brimDepth * (0.30f + 0.80f * topFocus * topFocus);
						sideExpand = -0.008f * u * (1.0f - topFocus) + brimFlare * 0.025f * u * topFocus;
						topLift = (0.045f + brimFlare * 0.095f) * u * u * powf(topFocus, 1.5f);
					}
					else
					{
						depth = brimDepth * 0.58f * (0.60f + 0.40f * topFocus);
						sideExpand = brimFlare * brimDepth * 0.35f * u;
						topLift = brimFlare * brimDepth * 0.25f * u * topFocus;
						scallop = 0.005f * u * sinf(vFrac * 7.0f * ARMOUR_PI);
					}

					float pf = 0.01f + depth * u + scallop;
					float pl = (ry0 + sideExpand) * st;
					float pz = (crownTop * ct + 0.01f) + topLift;
					Vec3 n = ht.Dir(-0.15f, st, ct);
					Vec3 pIn = ht.Point(pf, pl, pz);
					size_t k = (size_t)(r * bCols + c);
					bIn[k] = pIn;
					bOut[k] = pIn + n * thick;
					bNrm[k] = n;
				}
			}
			mesh.AddThickGrid(bRows, bCols, false, bIn, bOut, bNrm, hw.colour, hw.gloss, w);

			std::vector<Vec3> bandPath;
			std::vector<Vec3> bandNrm;
			for (int32 c = 0; c < bCols; c++)
			{
				float vFrac = (float)c / (float)(bCols - 1);
				float theta = -archSpan + vFrac * (2.0f * archSpan);
				float st = sinf(theta);
				float ct = cosf(theta);
				Vec3 n = ht.Dir(0.0f, st, ct);
				bandPath.push_back(ht.Point(0.012f, (ry0 + thick + 0.001f) * st, (crownTop + thick + 0.001f) * ct + 0.01f));
				bandNrm.push_back(n);
			}
			mesh.AddRibbonStrap(bandPath, bandNrm, 0.022f, 0.0025f, hw.trimColour, hw.gloss * 1.25f, w);

			if (ribbonLen > 0.01f)
			{
				for (int32 side = -1; side <= 1; side += 2)
				{
					float s = (float)side;
					float theta = s * archSpan;
					float st = sinf(theta);
					float ct = cosf(theta);
					std::vector<Vec3> tiePath;
					std::vector<Vec3> tieNrm;
					const int32 tieSteps = 8;
					for (int32 i = 0; i < tieSteps; i++)
					{
						float u = (float)i / (float)(tieSteps - 1);
						float pf = 0.012f + 0.030f * u;
						float pl = (ry0 + thick) * st * (1.0f - 0.55f * u) + s * 0.006f * sinf(u * ARMOUR_PI);
						float pz = (crownTop * ct + 0.01f) - ribbonLen * u;
						tiePath.push_back(ht.Point(pf, pl, pz));
						tieNrm.push_back(ht.Dir(0.35f, s * 0.9f, 0.0f));
					}
					mesh.AddRibbonStrap(tiePath, tieNrm, 0.018f, 0.002f, hw.trimColour, hw.gloss * 1.2f, w);
				}
			}
		}

		// ---- Hair flattened under headwear ----
		// Each headwear type flags the bits of hair it covers (HairOcclusionFlags). The hair appendage is then drawn from a copy of its
		// bind-pose mesh in which the covered vertices are moved inward onto the scalp, so strands that poked through the shell stay
		// drawn but sit flattened inside the headwear. Hair that hangs below the lower rim, and hair that is not covered, keeps its
		// place. The doll's own hair mesh is left unchanged, and choosing None restores it.

		struct HairVertex
		{
			Vec3 position{ 0, 0, 0 };
			Vec3 normal{ 0, 0, 1 };
			Vec2 uv{ 0, 0 };
			Graphics::BoneWeights weights{};
		};

		struct HairHeadFrame
		{
			Vec3 pivot{ 0, 0, 0 };
			Vec3 fwd{ 1, 0, 0 };
			Vec3 left{ 0, 1, 0 };
			float scale = 1.0f;
			float vOffset = 0.0f;
			float cosTilt = 1.0f;
			float sinTilt = 0.0f;

			void From(const HeadTransform& ht)
			{
				pivot = ht.pivot;
				fwd = ht.fwd;
				left = ht.left;
				scale = ht.scale > 1.0e-4f ? ht.scale : 1.0f;
				vOffset = ht.vOffset;
				cosTilt = ht.cosTilt;
				sinTilt = ht.sinTilt;
			}

			// Headwear local coordinates of a model-space point, before the headwear scale is applied
			void Local(Vec3 p, OUT float& f, OUT float& l, OUT float& u) const
			{
				Vec3 d = p - pivot;
				float rf = Dot(d, fwd);
				float sl = Dot(d, left);
				float ru = d.z - vOffset;
				float sf = rf * cosTilt - ru * sinTilt;
				float su = rf * sinTilt + ru * cosTilt;
				f = sf / scale;
				l = sl / scale;
				u = su / scale;
			}
		};

		struct HairCover
		{
			int32 flags = HAIR_OCCLUSION_NONE;
			float archSpan = 0.0f;
			EHeadwearType type = EHeadwearType::None;
			HairHeadFrame frame;
			float rimU = 0.0f;
			float browU = 0.0f;
			float faceTan = 0.0f;
			float frontF = 0.01f;
			float crownTop = 1.0f;
			float ry0 = 1.0f;
			float archSin = 0.0f;
			float archCos = 1.0f;

			bool Active() const { return flags != HAIR_OCCLUSION_NONE && type != EHeadwearType::None; }

		};

		// Plane kinds, positive on the kept side:
		// 0 u - rim, 1 rim - u, 2 brow - u, 3 u - brow, 4 f - front, 5 front - f,
		// 6 and 7 the sides of the bascinet face opening, 8 right-lower, 9 not right-lower, 10 left-lower, 11 not left-lower
		float HairPlaneDistance(const HairCover& cover, int32 kind, Vec3 p)
		{
			float f = 0.0f, l = 0.0f, u = 0.0f;
			cover.frame.Local(p, OUT f, OUT l, OUT u);
			switch (kind)
			{
			case 0: return u - cover.rimU;
			case 1: return cover.rimU - u;
			case 2: return cover.browU - u;
			case 3: return u - cover.browU;
			case 4: return f - cover.frontF;
			case 5: return cover.frontF - f;
			case 6: return f * cover.faceTan - l;
			case 7: return f * cover.faceTan + l;
			case 8:
			case 9:
			case 10:
			case 11:
			{
				float Y = l / cover.ry0;
				float Z = (u - 0.01f) / cover.crownTop;
				float rightLower = cover.archCos * Y - cover.archSin * Z;
				float leftLower = cover.archCos * (-Y) - cover.archSin * Z;
				if (kind == 8) return rightLower;
				if (kind == 9) return -rightLower;
				if (kind == 10) return leftLower;
				return -leftLower;
			}
			default:
				return 1.0f;
			}
		}

		void BuildUncoveredPieces(const HairCover& cover, std::vector<std::vector<int32>>& pieces)
		{
			pieces.clear();
			if (!cover.Active()) return;

			switch (cover.type)
			{
			case EHeadwearType::Bowler:
			case EHeadwearType::TopHat:
			case EHeadwearType::Armet:
				pieces.push_back({ 1 });
				break;
			case EHeadwearType::Bascinet:
				pieces.push_back({ 1 });
				if ((cover.flags & HAIR_OCCLUSION_FRONT) == 0)
				{
					pieces.push_back({ 0, 2, 6, 7 });
				}
				if ((cover.flags & HAIR_OCCLUSION_TOP) == 0)
				{
					pieces.push_back({ 3 });
				}
				break;
			case EHeadwearType::PokeBonnet:
			case EHeadwearType::SpoonBonnet:
			case EHeadwearType::CapoteBonnet:
				if ((cover.flags & HAIR_OCCLUSION_BACK) == 0) return;
				pieces.push_back({ 4 });
				pieces.push_back({ 5, 8 });
				pieces.push_back({ 5, 10, 9 });
				break;
			default:
				break;
			}
		}

		bool HairCoverFromHeadwear(const HeadMetrics& hm, Vec3 fwd, Vec3 left, const HeadwearSettings& hw, OUT HairCover& cover)
		{
			cover = HairCover{};
			cover.type = hw.type;
			cover.flags = HairOcclusionFlags(hw.type);
			if (!cover.Active() || !hm.valid) return false;

			HeadTransform ht = MakeHeadTransform(hm, fwd, left, hw);
			cover.frame.From(ht);

			switch (hw.type)
			{
			case EHeadwearType::Bowler:
			case EHeadwearType::TopHat:
				cover.rimU = (hm.browZ - hm.center.z) + 0.015f;
				return true;
			case EHeadwearType::Armet:
				cover.rimU = (hm.chinZ - hm.center.z) - 0.025f;
				return true;
			case EHeadwearType::Bascinet:
				cover.rimU = (hm.chinZ - hm.center.z) - 0.020f;
				cover.browU = (hm.browZ - hm.center.z) + 0.006f;
				cover.faceTan = tanf(68.0f * (ARMOUR_PI / 180.0f));
				return true;
			case EHeadwearType::PokeBonnet:
			case EHeadwearType::SpoonBonnet:
			case EHeadwearType::CapoteBonnet:
			{
				const float ry0 = hm.ry + hw.clearance + 0.006f;
				const float crownH = clamp(hw.bonnetCrownHeight, 0.0f, 0.12f);
				const bool isPoke = hw.type == EHeadwearType::PokeBonnet;
				const bool isSpoon = hw.type == EHeadwearType::SpoonBonnet;
				const bool isCapote = hw.type == EHeadwearType::CapoteBonnet;
				cover.frontF = 0.01f;
				cover.crownTop = hm.rz + hw.clearance + (isPoke ? crownH * 0.50f : (isSpoon ? crownH * 0.35f : crownH * 0.40f));
				cover.ry0 = ry0 > 1.0e-4f ? ry0 : 1.0f;
				if (cover.crownTop < 1.0e-4f) cover.crownTop = 1.0f;
				float arch = isCapote ? (0.68f * ARMOUR_PI) : (0.60f * ARMOUR_PI);
				cover.archSpan = arch;
				cover.archSin = sinf(arch);
				cover.archCos = cosf(arch);
				return true;
			}
			default:
				return false;
			}
		}
		Graphics::BoneWeights ToHairBoneWeights(const SkinWeights4& w)
		{
			Graphics::BoneWeights result{};
			for (int k = 0; k < Graphics::BoneWeights::MAX_BONES_PER_VERTEX; k++)
			{
				result.index[k] = (uint16)w.bone[k];
				result.weight[k] = w.weight[k];
			}
			return result;
		}

		bool HairAssetExists(Platform& platform, cstr pingPath)
		{
			if (pingPath == nullptr || *pingPath == 0) return false;
			try
			{
				U8FilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
				return IO::IsFileExistant(sysPath.buf);
			}
			catch (IException&)
			{
				return false;
			}
		}

		// True when the headwear covers this bind-pose hair point: the point is in none of the uncovered pieces.
		bool HairPointCovered(const HairCover& cover, const std::vector<std::vector<int32>>& pieces, Vec3 p)
		{
			if (!cover.Active()) return false;

			// Bonnet crown: the rear, from the front edge of the crown back, and around the crown down to its lower rim.
			// The rim arch is obtuse (108 or 122 degrees from the top), so the old half-plane pieces treated the lower
			// back of the crown as uncovered and left that hair standing out. The sector test follows the rim itself.
			switch (cover.type)
			{
			case EHeadwearType::PokeBonnet:
			case EHeadwearType::SpoonBonnet:
			case EHeadwearType::CapoteBonnet:
			{
				if ((cover.flags & HAIR_OCCLUSION_BACK) == 0) return false;
				float f = 0.0f, l = 0.0f, u = 0.0f;
				cover.frame.Local(p, OUT f, OUT l, OUT u);
				if (f >= cover.frontF) return false;
				float Y = l / cover.ry0;
				float Z = (u - 0.01f) / cover.crownTop;
				float theta = atan2f(Y, Z);
				return fabsf(theta) <= cover.archSpan;
			}
			default:
				break;
			}

			if (pieces.empty()) return false;
			for (const std::vector<int32>& piece : pieces)
			{
				bool inPiece = !piece.empty();
				for (int32 kind : piece)
				{
					if (HairPlaneDistance(cover, kind, p) < 0.0f)
					{
						inPiece = false;
						break;
					}
				}
				if (inPiece) return false;
			}
			return true;
		}

		// Moves a covered hair point inward along the line from the head centre until it lies just outside the scalp
		// ellipsoid (hm.rx, hm.ry, hm.rz). A few percent of the original stand-off is kept, capped, so layers of hair
		// stay ordered instead of collapsing onto one surface. Points already inside that shell are left alone.
		Vec3 FlattenHairToScalp(Vec3 p, const HeadMetrics& hm, Vec3 fwd, Vec3 left)
		{
			Vec3 d = p - hm.center;
			float radial = sqrtf(Dot(d, d));
			if (radial < 1.0e-5f) return p;

			float rx = max(hm.rx, 0.02f);
			float ry = max(hm.ry, 0.02f);
			float rz = max(hm.rz, 0.02f);
			float f = Dot(d, fwd);
			float l = Dot(d, left);
			float u = d.z;
			float rho = sqrtf((f * f) / (rx * rx) + (l * l) / (ry * ry) + (u * u) / (rz * rz));
			if (rho <= 1.0f) return p;

			float surfaceDist = radial / rho;
			const float gap = 0.0020f;
			const float retain = 0.03f;
			const float maxExtra = 0.0015f;
			float extra = min(maxExtra, retain * max(0.0f, radial - surfaceDist));
			float targetDist = surfaceDist + gap + extra;
			if (targetDist >= radial) return p;
			return hm.center + d * (targetDist / radial);
		}

		// ---- Limb cross-section measurement & elliptical ring armour (Legs & Arms) ----

		struct LimbSlice
		{
			Vec3 center{ 0, 0, 0 };
			float rA = 0.05f;
			float rB = 0.05f;
		};

		LimbSlice MeasureLimbSlice(
			const ArrayInternal<Vertex>& bodyVerts,
			const std::vector<int32>& foldTargets,
			int32 targetBone,
			Vec3 p0,
			Vec3 p1,
			float t,
			Vec3 axisA,
			Vec3 axisB,
			float fallbackRadius)
		{
			Vec3 seg = p1 - p0;
			float segLen = Length(seg);
			Vec3 segDir = SafeNormalize(seg, Vec3{ 0, 0, -1 });
			Vec3 refPt = p0 + seg * t;
			float halfBand = max(0.025f, segLen * 0.10f);

			float minA = 1.0e9f, maxA = -1.0e9f;
			float minB = 1.0e9f, maxB = -1.0e9f;
			int32 count = 0;

			ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };
			for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
			{
				const Vertex& v = bodyVerts.data[i];
				Vec3 d = v.position - p0;
				float along = Dot(d, segDir);
				if (fabsf(along - t * segLen) > halfBand) continue;

				SkinWeights4 sw = SelectTopInfluences(v.influences, Vertex::MAX_INFLUENCES, foldArr);
				int32 wTarget = 0;
				for (int32 k = 0; k < 4; k++)
				{
					if (sw.bone[k] == targetBone) wTarget += sw.weight[k];
				}
				if (wTarget < 16384) continue;

				float a = Dot(v.position - refPt, axisA);
				float b = Dot(v.position - refPt, axisB);
				if (fabsf(a) > 0.28f || fabsf(b) > 0.28f) continue;
				minA = min(minA, a); maxA = max(maxA, a);
				minB = min(minB, b); maxB = max(maxB, b);
				count++;
			}

			LimbSlice out;
			if (count >= 12)
			{
				float ca = 0.5f * (minA + maxA);
				float cb = 0.5f * (minB + maxB);
				out.center = refPt + axisA * ca + axisB * cb;
				out.rA = clamp(0.5f * (maxA - minA), 0.018f, 0.22f);
				out.rB = clamp(0.5f * (maxB - minB), 0.018f, 0.22f);
			}
			else
			{
				out.center = refPt;
				out.rA = fallbackRadius;
				out.rB = fallbackRadius;
			}
			return out;
		}

		void BuildEllipticalLimbRings(
			ArmourMesh& mesh,
			const ArrayInternal<Vertex>& bodyVerts,
			const std::vector<int32>& foldTargets,
			int32 bone,
			Vec3 p0,
			Vec3 p1,
			float tStart,
			float tEnd,
			int32 ringCount,
			float clearance,
			float thickness,
			Vec3 refFwd,
			float fallbackRadius,
			RGBAb colour,
			float gloss)
		{
			Vec3 segDir = SafeNormalize(p1 - p0, Vec3{ 0, 0, -1 });
			Vec3 axisA = refFwd - segDir * Dot(refFwd, segDir);
			if (Dot(axisA, axisA) < 1.0e-4f)
			{
				axisA = Vec3{ 0, 1, 0 } - segDir * segDir.y;
			}
			axisA = SafeNormalize(axisA, Vec3{ 1, 0, 0 });
			Vec3 axisB = SafeNormalize(Cross(segDir, axisA), Vec3{ 0, 1, 0 });

			const int32 segs = 28;
			const SkinWeights4 w = MakeRigidWeight(bone);
			const int32 nRings = clamp(ringCount, 3, 16);

			// Stations along one lame, both rims included. Five rows let the mid-lame swell bend the surface and its normal along the limb
			constexpr int32 LIMB_LAME_PROFILE_STATIONS = 5;
			// Outward swell at the middle of each lame, in metres. It is zero at both rims, so the rim sizes and the overlap of neighbouring lames stay as they were
			constexpr float LIMB_LAME_BULGE_METRES = 0.0035f;
			constexpr int32 stations = LIMB_LAME_PROFILE_STATIONS;

			// The cross-section is an ellipse, so the angle is stepped evenly and the cosine and sine are tabulated once
			float cosTab[segs];
			float sinTab[segs];
			for (int32 c = 0; c < segs; c++)
			{
				float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
				cosTab[c] = cosf(ang);
				sinTab[c] = sinf(ang);
			}

			std::vector<Vec3> lameIn((size_t)(stations * segs)), lameOut((size_t)(stations * segs)), lameNrm((size_t)(stations * segs));
			std::vector<Vec3> radialNrm((size_t)(stations * segs));

			for (int32 r = 0; r < nRings; r++)
			{
				float frac0 = (float)r / (float)nRings;
				float frac1 = (float)(r + 1) / (float)nRings;
				float tTop = tStart + (tEnd - tStart) * max(0.0f, frac0 - 0.015f);
				float tBot = tStart + (tEnd - tStart) * min(1.0f, frac1 + 0.015f);

				// Two measurements per lame, as before: the stations between them follow the limb by interpolation, so the build stays cheap in Debug
				LimbSlice sTop = MeasureLimbSlice(bodyVerts, foldTargets, bone, p0, p1, tTop, axisA, axisB, fallbackRadius);
				LimbSlice sBot = MeasureLimbSlice(bodyVerts, foldTargets, bone, p0, p1, tBot, axisA, axisB, fallbackRadius);

				float lameFlare = 0.0022f;
				float rATop = sTop.rA + clearance;
				float rBTop = sTop.rB + clearance;
				float rABot = sBot.rA + clearance + lameFlare;
				float rBBot = sBot.rB + clearance + lameFlare;

				for (int32 s = 0; s < stations; s++)
				{
					float u = (float)s / (float)(stations - 1);
					// The taper follows the limb: each station interpolates the measured radius at the lame's two ends.
					// The bulge is a half sine, zero at both rims and fullest halfway down the lame, and only ever moves the plate outward
					float swell = LIMB_LAME_BULGE_METRES * sinf(ARMOUR_PI * u);
					float rA = rATop + (rABot - rATop) * u + swell;
					float rB = rBTop + (rBBot - rBTop) * u + swell;
					Vec3 center = sTop.center + (sBot.center - sTop.center) * u;

					for (int32 c = 0; c < segs; c++)
					{
						float ca = cosTab[c];
						float sa = sinTab[c];
						Vec3 radial = axisA * (ca / max(rA, 0.01f)) + axisB * (sa / max(rB, 0.01f));
						Vec3 n = SafeNormalize(radial, axisA * ca + axisB * sa);
						Vec3 pIn = center + axisA * (rA * ca) + axisB * (rB * sa);
						size_t k = (size_t)(s * segs + c);
						lameIn[k] = pIn;
						lameOut[k] = pIn + n * thickness;
						radialNrm[k] = n;
					}
				}

				// Shading normals from the outer surface itself: the cross product of the tangent around the limb and the tangent along it.
				// The along-limb tangent carries the taper and bulge slope, so the normal tilts up and down the plate and the reflection curves
				const Vec3* outPts = lameOut.data();
				for (int32 s = 0; s < stations; s++)
				{
					int32 sPrev = max(s - 1, 0);
					int32 sNext = min(s + 1, stations - 1);
					for (int32 c = 0; c < segs; c++)
					{
						int32 cPrev = (c + segs - 1) % segs;
						int32 cNext = (c + 1) % segs;
						Vec3 around = outPts[s * segs + cNext] - outPts[s * segs + cPrev];
						Vec3 along = outPts[sNext * segs + c] - outPts[sPrev * segs + c];
						Vec3 radial = radialNrm[(size_t)(s * segs + c)];
						Vec3 n = Cross(around, along);
						if (Dot(n, radial) < 0.0f) n = -n;
						lameNrm[(size_t)(s * segs + c)] = SafeNormalize(n, radial);
					}
				}

				mesh.AddSolidLame(stations, segs, lameIn, lameOut, lameNrm, colour, gloss, w);
			}
		}

		void BuildLegArmour(
			ArmourMesh& mesh,
			const ISubModel& bodySubModel,
			const ISkeletonPose& pose,
			const std::vector<int32>& foldTargets,
			const DollSettings& doll,
			Vec3 fwd,
			const ArmourSettings& settings)
		{
			if (!settings.showCuisse && !settings.showPoleyn && !settings.showGreave) return;
			auto bodyVerts = bodySubModel.Lod(0).GetVertexArray();

			cstr legChains[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
			for (int32 side = 0; side < 2; side++)
			{
				std::vector<int32> chain;
				ParseBoneChain(bodySubModel, legChains[side], chain);
				if (chain.size() < 3) continue;

				int32 hipBone = chain[0];
				int32 kneeBone = chain[1];
				int32 ankleBone = chain[2];
				Vec3 pHip = pose.BindOrigin(hipBone);
				Vec3 pKnee = pose.BindOrigin(kneeBone);
				Vec3 pAnkle = pose.BindOrigin(ankleBone);

				if (settings.showCuisse)
				{
					BuildEllipticalLimbRings(
						mesh, bodyVerts, foldTargets, hipBone, pHip, pKnee,
						0.15f, 0.87f, settings.legRingCount,
						settings.legClearance, settings.legThickness,
						fwd, 0.075f, settings.metalColour, settings.metalGloss);
				}

				if (settings.showGreave)
				{
					BuildEllipticalLimbRings(
						mesh, bodyVerts, foldTargets, kneeBone, pKnee, pAnkle,
						0.14f, 0.88f, settings.legRingCount,
						settings.legClearance, settings.legThickness,
						fwd, 0.052f, settings.metalColour, settings.metalGloss);
				}

				if (settings.showPoleyn)
				{
					Vec3 upDir = SafeNormalize(pHip - pAnkle, Vec3{ 0, 0, 1 });
					Vec3 kneeFwd = SafeNormalize(fwd - upDir * Dot(fwd, upDir), fwd);
					Vec3 sideDir = SafeNormalize(Cross(upDir, kneeFwd), Vec3{ 0, 1, 0 });
					LimbSlice ks = MeasureLimbSlice(bodyVerts, foldTargets, kneeBone, pKnee, pAnkle, 0.04f, kneeFwd, sideDir, 0.055f);

					float rx = ks.rA + settings.legClearance + settings.poleynRadius;
					float ry = ks.rB + settings.legClearance + settings.poleynRadius * 0.75f;
					float rz = max(ks.rA, ks.rB) + settings.legClearance + settings.poleynRadius * 0.85f;
					SkinWeights4 kw = MakeRigidWeight(kneeBone);
					mesh.AddSphericalHull(
						ks.center, kneeFwd, sideDir, upDir,
						rx, ry, rz,
						76.0f * (ARMOUR_PI / 180.0f),
						62.0f * (ARMOUR_PI / 180.0f),
						settings.legThickness,
						0.008f,
						settings.metalColour,
						settings.metalGloss,
						kw);
				}
			}
		}

		void BuildArmArmour(
			ArmourMesh& mesh,
			const ISubModel& bodySubModel,
			const ISkeletonPose& pose,
			const std::vector<int32>& foldTargets,
			const DollSettings& doll,
			Vec3 fwd,
			const ArmourSettings& settings)
		{
			if (!settings.showRerebrace && !settings.showCouter && !settings.showVambrace) return;
			auto bodyVerts = bodySubModel.Lod(0).GetVertexArray();

			cstr armChains[2] = { doll.leftArm.c_str(), doll.rightArm.c_str() };
			for (int32 side = 0; side < 2; side++)
			{
				std::vector<int32> chain;
				ParseBoneChain(bodySubModel, armChains[side], chain);
				if (chain.size() < 3) continue;

				int32 upperBone = chain[0];
				int32 lowerBone = chain[1];
				int32 handBone = chain[2];
				Vec3 pUpper = pose.BindOrigin(upperBone);
				Vec3 pLower = pose.BindOrigin(lowerBone);
				Vec3 pHand = pose.BindOrigin(handBone);

				if (settings.showRerebrace)
				{
					BuildEllipticalLimbRings(
						mesh, bodyVerts, foldTargets, upperBone, pUpper, pLower,
						0.16f, 0.86f, settings.armRingCount,
						settings.armClearance, settings.armThickness,
						fwd, 0.045f, settings.metalColour, settings.metalGloss);
				}

				if (settings.showVambrace)
				{
					BuildEllipticalLimbRings(
						mesh, bodyVerts, foldTargets, lowerBone, pLower, pHand,
						0.14f, 0.88f, settings.armRingCount,
						settings.armClearance, settings.armThickness,
						fwd, 0.036f, settings.metalColour, settings.metalGloss);
				}

				if (settings.showCouter)
				{
					Vec3 upDir = SafeNormalize(pUpper - pHand, Vec3{ 0, 0, 1 });
					Vec3 bendDir = (pLower - pUpper) + (pLower - pHand);
					Vec3 couterFwd = bendDir - upDir * Dot(bendDir, upDir);
					if (Dot(couterFwd, couterFwd) < 1.0e-5f)
					{
						couterFwd = (-fwd) - upDir * Dot(-fwd, upDir);
					}
					couterFwd = SafeNormalize(couterFwd, -fwd);
					Vec3 sideDir = SafeNormalize(Cross(upDir, couterFwd), Vec3{ 0, 1, 0 });
					LimbSlice es = MeasureLimbSlice(bodyVerts, foldTargets, lowerBone, pLower, pHand, 0.04f, couterFwd, sideDir, 0.040f);

					float rx = es.rA + settings.armClearance + settings.couterRadius;
					float ry = es.rB + settings.armClearance + settings.couterRadius * 0.75f;
					float rz = max(es.rA, es.rB) + settings.armClearance + settings.couterRadius * 0.85f;
					SkinWeights4 ew = MakeRigidWeight(lowerBone);
					mesh.AddSphericalHull(
						es.center, couterFwd, sideDir, upDir,
						rx, ry, rz,
						74.0f * (ARMOUR_PI / 180.0f),
						58.0f * (ARMOUR_PI / 180.0f),
						settings.armThickness,
						0.006f,
						settings.metalColour,
						settings.metalGloss,
						ew);
				}
			}
		}

		// ---- Extruded body surface helper (used for Cuirass and Gauntlets) ----

		uint64 MakeEdgeKey(int32 a, int32 b)
		{
			return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
		}

		void BuildExtrudedSubmesh(
			ArmourMesh& mesh,
			const ArrayInternal<Vertex>& bodyVerts,
			const std::vector<Dolls::Geometry::Triangle>& selectedTris,
			int32 rigidBone,
			float clearance,
			float thickness,
			int32 smoothPasses,
			RGBAb outerColour,
			float gloss,
			const std::vector<SkinWeights4>* bodyWeights = nullptr)
		{
			if (selectedTris.empty()) return;

			std::vector<int32> bodyToLocal((size_t)bodyVerts.nElements, -1);
			std::vector<int32> localToBody;
			localToBody.reserve(selectedTris.size());

			for (const Dolls::Geometry::Triangle& t : selectedTris)
			{
				int32 idx[3] = { t.A, t.B, t.C };
				for (int32 k = 0; k < 3; k++)
				{
					if (bodyToLocal[(size_t)idx[k]] < 0)
					{
						bodyToLocal[(size_t)idx[k]] = (int32)localToBody.size();
						localToBody.push_back(idx[k]);
					}
				}
			}

			int32 nLocal = (int32)localToBody.size();
			std::vector<Vec3> innerPos((size_t)nLocal);
			std::vector<Vec3> outerPos((size_t)nLocal);
			std::vector<Vec3> vNrm((size_t)nLocal, Vec3{ 0, 0, 0 });
			const SkinWeights4 rigidWeight = MakeRigidWeight(rigidBone);
			// With per body-vertex weights (gauntlet fingers) each extruded vertex takes the weights of the body vertex it came from
			std::vector<SkinWeights4> localWeight((size_t)nLocal, rigidWeight);
			if (bodyWeights && bodyWeights->size() == (size_t)bodyVerts.nElements)
			{
				for (int32 i = 0; i < nLocal; i++) localWeight[(size_t)i] = (*bodyWeights)[(size_t)localToBody[(size_t)i]];
			}

			for (const Dolls::Geometry::Triangle& t : selectedTris)
			{
				Vec3 pA = bodyVerts.data[t.A].position;
				Vec3 pB = bodyVerts.data[t.B].position;
				Vec3 pC = bodyVerts.data[t.C].position;
				Vec3 fn = Cross(pB - pA, pC - pA);
				Vec3 origN = bodyVerts.data[t.A].normal + bodyVerts.data[t.B].normal + bodyVerts.data[t.C].normal;
				if (Dot(fn, origN) < 0.0f) fn = -fn;
				vNrm[(size_t)bodyToLocal[(size_t)t.A]] += fn;
				vNrm[(size_t)bodyToLocal[(size_t)t.B]] += fn;
				vNrm[(size_t)bodyToLocal[(size_t)t.C]] += fn;
			}

			for (int32 i = 0; i < nLocal; i++)
			{
				const Vertex& bv = bodyVerts.data[localToBody[(size_t)i]];
				Vec3 n = SafeNormalize(vNrm[(size_t)i], SafeNormalize(bv.normal, Vec3{ 0, 0, 1 }));
				vNrm[(size_t)i] = n;
				innerPos[(size_t)i] = bv.position + n * clearance;
				outerPos[(size_t)i] = bv.position + n * (clearance + thickness);
			}

			std::unordered_map<uint64, int32> edgeCount;
			edgeCount.reserve(selectedTris.size() * 3);
			std::vector<std::vector<int32>> adj;
			if (smoothPasses > 0) adj.resize((size_t)nLocal);

			for (const Dolls::Geometry::Triangle& t : selectedTris)
			{
				int32 la = bodyToLocal[(size_t)t.A];
				int32 lb = bodyToLocal[(size_t)t.B];
				int32 lc = bodyToLocal[(size_t)t.C];
				edgeCount[MakeEdgeKey(la, lb)]++;
				edgeCount[MakeEdgeKey(lb, lc)]++;
				edgeCount[MakeEdgeKey(lc, la)]++;
				if (smoothPasses > 0)
				{
					adj[(size_t)la].push_back(lb); adj[(size_t)la].push_back(lc);
					adj[(size_t)lb].push_back(lc); adj[(size_t)lb].push_back(la);
					adj[(size_t)lc].push_back(la); adj[(size_t)lc].push_back(lb);
				}
			}

			if (smoothPasses > 0)
			{
				std::vector<uint8> isBoundary((size_t)nLocal, 0);
				for (const auto& kv : edgeCount)
				{
					int32 a = (int32)(kv.first >> 32);
					int32 b = (int32)(kv.first & 0xFFFFFFFFu);
					if (edgeCount.find(MakeEdgeKey(b, a)) == edgeCount.end())
					{
						isBoundary[(size_t)a] = 1;
						isBoundary[(size_t)b] = 1;
					}
				}
				std::vector<Vec3> tmpPos = outerPos;
				for (int32 pass = 0; pass < smoothPasses; pass++)
				{
					for (int32 i = 0; i < nLocal; i++)
					{
						if (isBoundary[(size_t)i] || adj[(size_t)i].empty())
						{
							tmpPos[(size_t)i] = outerPos[(size_t)i];
							continue;
						}
						Vec3 avg{ 0, 0, 0 };
						for (int32 nb : adj[(size_t)i]) avg += outerPos[(size_t)nb];
						avg = avg * (1.0f / (float)adj[(size_t)i].size());
						Vec3 cand = outerPos[(size_t)i] * 0.55f + avg * 0.45f;
						const Vec3& baseP = bodyVerts.data[localToBody[(size_t)i]].position;
						float dist = Dot(cand - baseP, vNrm[(size_t)i]);
						float minDist = clearance + 0.6f * thickness;
						if (dist < minDist) cand += vNrm[(size_t)i] * (minDist - dist);
						tmpPos[(size_t)i] = cand;
					}
					outerPos.swap(tmpPos);
				}
				std::fill(vNrm.begin(), vNrm.end(), Vec3{ 0, 0, 0 });
				for (const Dolls::Geometry::Triangle& t : selectedTris)
				{
					int32 la = bodyToLocal[(size_t)t.A];
					int32 lb = bodyToLocal[(size_t)t.B];
					int32 lc = bodyToLocal[(size_t)t.C];
					Vec3 fn = Cross(outerPos[(size_t)lb] - outerPos[(size_t)la], outerPos[(size_t)lc] - outerPos[(size_t)la]);
					Vec3 origN = bodyVerts.data[t.A].normal + bodyVerts.data[t.B].normal + bodyVerts.data[t.C].normal;
					if (Dot(fn, origN) < 0.0f) fn = -fn;
					vNrm[(size_t)la] += fn;
					vNrm[(size_t)lb] += fn;
					vNrm[(size_t)lc] += fn;
				}
				for (int32 i = 0; i < nLocal; i++)
				{
					vNrm[(size_t)i] = SafeNormalize(vNrm[(size_t)i], SafeNormalize(bodyVerts.data[localToBody[(size_t)i]].normal, Vec3{ 0, 0, 1 }));
				}
			}

			RGBAb innerColour = ScaleColour(outerColour, 0.45f);
			RGBAb rimColour = ScaleColour(outerColour, 0.80f);

			std::vector<int32> outVertIdx((size_t)nLocal);
			std::vector<int32> inVertIdx((size_t)nLocal);
			for (int32 i = 0; i < nLocal; i++)
			{
				outVertIdx[(size_t)i] = mesh.AddVert(outerPos[(size_t)i], vNrm[(size_t)i], outerColour, gloss, localWeight[(size_t)i]);
				inVertIdx[(size_t)i] = mesh.AddVert(innerPos[(size_t)i], -vNrm[(size_t)i], innerColour, gloss * 0.4f, localWeight[(size_t)i]);
			}

			for (const Dolls::Geometry::Triangle& t : selectedTris)
			{
				int32 la = bodyToLocal[(size_t)t.A];
				int32 lb = bodyToLocal[(size_t)t.B];
				int32 lc = bodyToLocal[(size_t)t.C];
				mesh.AddTri(outVertIdx[(size_t)la], outVertIdx[(size_t)lb], outVertIdx[(size_t)lc]);
				mesh.AddTri(inVertIdx[(size_t)la], inVertIdx[(size_t)lc], inVertIdx[(size_t)lb]);
			}

			for (const auto& kv : edgeCount)
			{
				int32 la = (int32)(kv.first >> 32);
				int32 lb = (int32)(kv.first & 0xFFFFFFFFu);
				if (edgeCount.find(MakeEdgeKey(lb, la)) != edgeCount.end()) continue;

				Vec3 pOutA = outerPos[(size_t)la];
				Vec3 pOutB = outerPos[(size_t)lb];
				Vec3 pInB = innerPos[(size_t)lb];
				Vec3 pInA = innerPos[(size_t)la];
				Vec3 rn = SafeNormalize(Cross(pOutB - pOutA, pInB - pOutA), vNrm[(size_t)la]);
				int32 r0 = mesh.AddVert(pOutA, rn, rimColour, gloss * 0.85f, localWeight[(size_t)la]);
				int32 r1 = mesh.AddVert(pOutB, rn, rimColour, gloss * 0.85f, localWeight[(size_t)lb]);
				int32 r2 = mesh.AddVert(pInB, rn, rimColour, gloss * 0.85f, localWeight[(size_t)lb]);
				int32 r3 = mesh.AddVert(pInA, rn, rimColour, gloss * 0.85f, localWeight[(size_t)la]);
				mesh.AddQuad(r0, r1, r2, r3);
			}
		}

		// ---- Clipped cuirass plates ----
		// A body triangle corner, or a point cut on one of its edges, with the body normal interpolated there
		struct PlateCorner
		{
			Vec3 p{ 0, 0, 0 };
			Vec3 n{ 0, 0, 1 };
		};

		struct PlateTri
		{
			PlateCorner c[3];
		};

		// Keeps the part of a convex polygon on the side of a plane where dist >= 0, cutting edges that cross it.
		// The order of the corners is kept, so the winding of the source triangle is kept
		void ClipPlatePolygon(const std::vector<PlateCorner>& in, std::vector<PlateCorner>& out, const std::vector<float>& dist)
		{
			out.clear();
			int32 n = (int32)in.size();
			for (int32 i = 0; i < n; i++)
			{
				int32 j = (i + 1) % n;
				float di = dist[(size_t)i];
				float dj = dist[(size_t)j];
				bool inI = di >= 0.0f;
				bool inJ = dj >= 0.0f;
				if (inI) out.push_back(in[(size_t)i]);
				if (inI != inJ)
				{
					float denom = di - dj;
					float t = fabsf(denom) > 1.0e-12f ? di / denom : 0.5f;
					t = clamp(t, 0.0f, 1.0f);
					PlateCorner m;
					m.p = in[(size_t)i].p + (in[(size_t)j].p - in[(size_t)i].p) * t;
					m.n = SafeNormalize(in[(size_t)i].n + (in[(size_t)j].n - in[(size_t)i].n) * t, in[(size_t)i].n);
					out.push_back(m);
				}
			}
		}

		struct PlateKey
		{
			int32 x = 0;
			int32 y = 0;
			int32 z = 0;
			bool operator == (const PlateKey& o) const { return x == o.x && y == o.y && z == o.z; }
		};

		struct PlateKeyHash
		{
			size_t operator()(const PlateKey& k) const
			{
				size_t h = (size_t)(uint32)k.x * 73856093u;
				h ^= (size_t)(uint32)k.y * 19349663u;
				h ^= (size_t)(uint32)k.z * 83492791u;
				return h;
			}
		};

		// Extrudes clipped body triangles into a rigid plate: an outer shell, an inner shell and rims round the cut boundary.
		// Corners at the same position are welded, so the rims follow the cut planes
		void BuildClippedPlate(
			ArmourMesh& mesh,
			const std::vector<PlateTri>& tris,
			int32 rigidBone,
			float clearance,
			float thickness,
			int32 smoothPasses,
			RGBAb outerColour,
			float gloss)
		{
			if (tris.empty()) return;

			std::unordered_map<PlateKey, int32, PlateKeyHash> weld;
			std::vector<Vec3> basePos;
			std::vector<Vec3> baseNrm;
			std::vector<int32> idx;
			idx.reserve(tris.size() * 3);

			for (const PlateTri& t : tris)
			{
				for (int32 k = 0; k < 3; k++)
				{
					const PlateCorner& c = t.c[k];
					PlateKey key;
					key.x = (int32)floorf(c.p.x * 100000.0f + 0.5f);
					key.y = (int32)floorf(c.p.y * 100000.0f + 0.5f);
					key.z = (int32)floorf(c.p.z * 100000.0f + 0.5f);
					auto it = weld.find(key);
					int32 local = -1;
					if (it == weld.end())
					{
						local = (int32)basePos.size();
						weld.emplace(key, local);
						basePos.push_back(c.p);
						baseNrm.push_back(c.n);
					}
					else
					{
						local = it->second;
						baseNrm[(size_t)local] += c.n;
					}
					idx.push_back(local);
				}
			}

			int32 nLocal = (int32)basePos.size();
			std::vector<Vec3> innerPos((size_t)nLocal);
			std::vector<Vec3> outerPos((size_t)nLocal);
			std::vector<Vec3> vNrm((size_t)nLocal);
			for (int32 i = 0; i < nLocal; i++)
			{
				Vec3 n = SafeNormalize(baseNrm[(size_t)i], Vec3{ 0, 0, 1 });
				vNrm[(size_t)i] = n;
				innerPos[(size_t)i] = basePos[(size_t)i] + n * clearance;
				outerPos[(size_t)i] = basePos[(size_t)i] + n * (clearance + thickness);
			}

			int32 nTri = (int32)idx.size() / 3;
			std::unordered_map<uint64, int32> edgeCount;
			edgeCount.reserve((size_t)nTri * 3);
			std::vector<std::vector<int32>> adj((size_t)nLocal);
			for (int32 ti = 0; ti < nTri; ti++)
			{
				int32 la = idx[(size_t)(ti * 3 + 0)];
				int32 lb = idx[(size_t)(ti * 3 + 1)];
				int32 lc = idx[(size_t)(ti * 3 + 2)];
				if (la == lb || lb == lc || lc == la) continue;
				edgeCount[MakeEdgeKey(la, lb)]++;
				edgeCount[MakeEdgeKey(lb, lc)]++;
				edgeCount[MakeEdgeKey(lc, la)]++;
				adj[(size_t)la].push_back(lb); adj[(size_t)la].push_back(lc);
				adj[(size_t)lb].push_back(lc); adj[(size_t)lb].push_back(la);
				adj[(size_t)lc].push_back(la); adj[(size_t)lc].push_back(lb);
			}

			std::vector<uint8> isBoundary((size_t)nLocal, 0);
			for (const auto& kv : edgeCount)
			{
				int32 a = (int32)(kv.first >> 32);
				int32 b = (int32)(kv.first & 0xFFFFFFFFu);
				if (edgeCount.find(MakeEdgeKey(b, a)) == edgeCount.end())
				{
					isBoundary[(size_t)a] = 1;
					isBoundary[(size_t)b] = 1;
				}
			}

			std::vector<Vec3> tmpPos = outerPos;
			for (int32 pass = 0; pass < smoothPasses; pass++)
			{
				for (int32 i = 0; i < nLocal; i++)
				{
					if (isBoundary[(size_t)i] || adj[(size_t)i].empty())
					{
						tmpPos[(size_t)i] = outerPos[(size_t)i];
						continue;
					}
					Vec3 avg{ 0, 0, 0 };
					for (int32 nb : adj[(size_t)i]) avg += outerPos[(size_t)nb];
					avg = avg * (1.0f / (float)adj[(size_t)i].size());
					Vec3 cand = outerPos[(size_t)i] * 0.55f + avg * 0.45f;
					float dist = Dot(cand - basePos[(size_t)i], vNrm[(size_t)i]);
					float minDist = clearance + 0.6f * thickness;
					if (dist < minDist) cand += vNrm[(size_t)i] * (minDist - dist);
					tmpPos[(size_t)i] = cand;
				}
				outerPos.swap(tmpPos);
			}

			// Outer normals from the smoothed shell, kept pointing the way the body normals point
			std::vector<Vec3> outNrm((size_t)nLocal, Vec3{ 0, 0, 0 });
			for (int32 ti = 0; ti < nTri; ti++)
			{
				int32 la = idx[(size_t)(ti * 3 + 0)];
				int32 lb = idx[(size_t)(ti * 3 + 1)];
				int32 lc = idx[(size_t)(ti * 3 + 2)];
				if (la == lb || lb == lc || lc == la) continue;
				Vec3 fn = Cross(outerPos[(size_t)lb] - outerPos[(size_t)la], outerPos[(size_t)lc] - outerPos[(size_t)la]);
				Vec3 origN = vNrm[(size_t)la] + vNrm[(size_t)lb] + vNrm[(size_t)lc];
				if (Dot(fn, origN) < 0.0f) fn = -fn;
				outNrm[(size_t)la] += fn;
				outNrm[(size_t)lb] += fn;
				outNrm[(size_t)lc] += fn;
			}
			for (int32 i = 0; i < nLocal; i++)
			{
				outNrm[(size_t)i] = SafeNormalize(outNrm[(size_t)i], vNrm[(size_t)i]);
			}

			const SkinWeights4 rigidWeight = MakeRigidWeight(rigidBone);
			RGBAb innerColour = ScaleColour(outerColour, 0.45f);
			RGBAb rimColour = ScaleColour(outerColour, 0.80f);

			std::vector<int32> outVertIdx((size_t)nLocal);
			std::vector<int32> inVertIdx((size_t)nLocal);
			for (int32 i = 0; i < nLocal; i++)
			{
				outVertIdx[(size_t)i] = mesh.AddVert(outerPos[(size_t)i], outNrm[(size_t)i], outerColour, gloss, rigidWeight);
				inVertIdx[(size_t)i] = mesh.AddVert(innerPos[(size_t)i], -vNrm[(size_t)i], innerColour, gloss * 0.4f, rigidWeight);
			}

			for (int32 ti = 0; ti < nTri; ti++)
			{
				int32 la = idx[(size_t)(ti * 3 + 0)];
				int32 lb = idx[(size_t)(ti * 3 + 1)];
				int32 lc = idx[(size_t)(ti * 3 + 2)];
				if (la == lb || lb == lc || lc == la) continue;
				mesh.AddTri(outVertIdx[(size_t)la], outVertIdx[(size_t)lb], outVertIdx[(size_t)lc]);
				mesh.AddTri(inVertIdx[(size_t)la], inVertIdx[(size_t)lc], inVertIdx[(size_t)lb]);
			}

			for (const auto& kv : edgeCount)
			{
				int32 la = (int32)(kv.first >> 32);
				int32 lb = (int32)(kv.first & 0xFFFFFFFFu);
				if (edgeCount.find(MakeEdgeKey(lb, la)) != edgeCount.end()) continue;

				Vec3 pOutA = outerPos[(size_t)la];
				Vec3 pOutB = outerPos[(size_t)lb];
				Vec3 pInB = innerPos[(size_t)lb];
				Vec3 pInA = innerPos[(size_t)la];
				Vec3 rn = SafeNormalize(Cross(pOutB - pOutA, pInB - pOutA), vNrm[(size_t)la]);
				int32 r0 = mesh.AddVert(pOutA, rn, rimColour, gloss * 0.85f, rigidWeight);
				int32 r1 = mesh.AddVert(pOutB, rn, rimColour, gloss * 0.85f, rigidWeight);
				int32 r2 = mesh.AddVert(pInB, rn, rimColour, gloss * 0.85f, rigidWeight);
				int32 r3 = mesh.AddVert(pInA, rn, rimColour, gloss * 0.85f, rigidWeight);
				mesh.AddQuad(r0, r1, r2, r3);
			}
		}

		// ---- Cuirass (extruded front breastplate + backplate + collar + faulds + shoulder straps) ----
		// The breastplate and backplate are body triangles cut along planes: the neckline, the hem and the two side planes.
		// Cutting the triangles, rather than keeping or dropping whole triangles, gives straight edges along the sides
		// and smooth edges at the neckline and the hem.

		void BuildCuirass(
			ArmourMesh& mesh,
			const ISubModel& bodySubModel,
			const ISkeletonPose& pose,
			const std::vector<int32>& foldTargets,
			const DollSettings& doll,
			Vec3 fwd,
			Vec3 left,
			const ArmourSettings& settings)
		{
			if (!settings.showCuirass) return;

			auto bones = bodySubModel.GetBoneArray();
			int32 pelvisBone = bodySubModel.GetBoneIndex(doll.pelvis.c_str());
			std::vector<int32> spineChain, leftArmChain, rightArmChain, leftLegChain, rightLegChain;
			ParseBoneChain(bodySubModel, doll.spine.c_str(), spineChain);
			ParseBoneChain(bodySubModel, doll.leftArm.c_str(), leftArmChain);
			ParseBoneChain(bodySubModel, doll.rightArm.c_str(), rightArmChain);
			ParseBoneChain(bodySubModel, doll.leftLeg.c_str(), leftLegChain);
			ParseBoneChain(bodySubModel, doll.rightLeg.c_str(), rightLegChain);
			if (pelvisBone < 0 || spineChain.empty() || leftArmChain.empty() || rightArmChain.empty()) return;

			int32 headBone = FindHeadBone(bodySubModel, pose, doll);

			std::vector<uint8> excludeMask((size_t)bones.nElements, 0);
			MarkBoneSubtree(bones, leftArmChain[0], excludeMask);
			MarkBoneSubtree(bones, rightArmChain[0], excludeMask);
			if (!leftLegChain.empty()) MarkBoneSubtree(bones, leftLegChain[0], excludeMask);
			if (!rightLegChain.empty()) MarkBoneSubtree(bones, rightLegChain[0], excludeMask);
			// The neck stays, so the plate can rise to the base of the neck. The head and its descendants do not
			if (headBone >= 0) MarkBoneSubtree(bones, headBone, excludeMask);

			Vec3 pPelvis = pose.BindOrigin(pelvisBone);
			Vec3 pLeftSh = pose.BindOrigin(leftArmChain[0]);
			Vec3 pRightSh = pose.BindOrigin(rightArmChain[0]);
			Vec3 pMidSh = (pLeftSh + pRightSh) * 0.5f;

			float torsoSpanZ = max(pMidSh.z - pPelvis.z, 0.20f);

			// The base of the neck: the lowest bone on the way down from the head that is still above the shoulders
			float neckBaseZ = pMidSh.z + 0.30f * torsoSpanZ;
			Vec3 neckAxis = pMidSh;
			if (headBone >= 0)
			{
				int32 baseBone = -1;
				int32 b = pose.Parent(headBone);
				for (int32 guard = 0; b >= 0 && guard < 16; guard++)
				{
					if (pose.BindOrigin(b).z <= pMidSh.z + 0.01f) break;
					baseBone = b;
					b = pose.Parent(b);
				}
				if (baseBone >= 0)
				{
					neckBaseZ = pose.BindOrigin(baseBone).z;
					neckAxis = pose.BindOrigin(baseBone);
				}
			}
			neckBaseZ = max(neckBaseZ, pMidSh.z + 0.04f);

			// Neckline 100% reaches the base of the neck, where the collar starts. Waist hem 0% reaches the pelvis
			float zMin = pPelvis.z + clamp(settings.cuirassLowerTrim, 0.0f, 0.55f) * torsoSpanZ;
			float neckSpanZ = max(neckBaseZ - pPelvis.z, torsoSpanZ);
			float zMax = pPelvis.z + clamp(settings.cuirassUpperTrim, 0.55f, 1.0f) * neckSpanZ;
			float shoulderHalfY = 0.5f * fabsf(Dot(pLeftSh - pRightSh, left));
			float lateralLimit = max(shoulderHalfY * 0.90f, 0.11f);
			float torsoCenterL = Dot(pPelvis, left);
			float torsoCenterF = Dot(pMidSh, fwd);

			const ILod& lod = bodySubModel.Lod(0);
			auto bodyVerts = lod.GetVertexArray();
			ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };

			// Torso vertices, ignoring height: the neckline and the hem are cut by planes afterwards
			std::vector<uint8> isTorsoVert((size_t)bodyVerts.nElements, 0);
			for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
			{
				const Vertex& v = bodyVerts.data[i];
				float lOff = fabsf(Dot(v.position, left) - torsoCenterL);
				if (lOff > lateralLimit) continue;

				SkinWeights4 sw = SelectTopInfluences(v.influences, Vertex::MAX_INFLUENCES, foldArr);
				int32 excludedW = 0;
				for (int32 k = 0; k < 4; k++)
				{
					int32 b = sw.bone[k];
					if (b >= 0 && b < (int32)excludeMask.size() && excludeMask[(size_t)b])
					{
						excludedW += sw.weight[k];
					}
				}
				if (excludedW > 20000) continue;
				isTorsoVert[(size_t)i] = 1;
			}

			float minTorsoF = 1.0e9f;
			float maxTorsoF = -1.0e9f;
			for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
			{
				if (!isTorsoVert[(size_t)i]) continue;
				const Vec3& p = bodyVerts.data[i].position;
				if (p.z < zMin || p.z > zMax) continue;
				float f = Dot(p, fwd);
				minTorsoF = min(minTorsoF, f);
				maxTorsoF = max(maxTorsoF, f);
			}
			float plateSplitF = (maxTorsoF > minTorsoF) ? 0.5f * (minTorsoF + maxTorsoF) : torsoCenterF;

			std::vector<PlateTri> frontTris;
			std::vector<PlateTri> backTris;
			const float sideGap = 0.005f;

			std::vector<PlateCorner> poly;
			std::vector<PlateCorner> clipped;
			std::vector<float> dist;

			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto tris = lod.GetSection(s).GetTriangleArray();
				for (int32 ti = 0; ti < (int32)tris.nElements; ti++)
				{
					const Dolls::Geometry::Triangle& t = tris.data[ti];
					if (!isTorsoVert[(size_t)t.A] || !isTorsoVert[(size_t)t.B] || !isTorsoVert[(size_t)t.C]) continue;

					int32 vi[3] = { t.A, t.B, t.C };
					poly.clear();
					for (int32 k = 0; k < 3; k++)
					{
						PlateCorner c;
						c.p = bodyVerts.data[vi[k]].position;
						c.n = SafeNormalize(bodyVerts.data[vi[k]].normal, Vec3{ 0, 0, 1 });
						poly.push_back(c);
					}

					// Hem and neckline
					for (int32 plane = 0; plane < 2 && poly.size() >= 3; plane++)
					{
						dist.resize(poly.size());
						for (size_t k = 0; k < poly.size(); k++)
						{
							dist[k] = plane == 0 ? poly[k].p.z - zMin : zMax - poly[k].p.z;
						}
						ClipPlatePolygon(poly, clipped, dist);
						poly.swap(clipped);
					}
					if (poly.size() < 3) continue;

					std::vector<PlateCorner> band = poly;
					for (int32 half = 0; half < 2; half++)
					{
						poly = band;
						dist.resize(poly.size());
						for (size_t k = 0; k < poly.size(); k++)
						{
							float fOff = Dot(poly[k].p, fwd) - plateSplitF;
							dist[k] = half == 0 ? fOff - sideGap : -sideGap - fOff;
						}
						ClipPlatePolygon(poly, clipped, dist);
						if (clipped.size() < 3) continue;

						std::vector<PlateTri>& out = half == 0 ? frontTris : backTris;
						for (size_t k = 1; k + 1 < clipped.size(); k++)
						{
							PlateTri pt;
							pt.c[0] = clipped[0];
							pt.c[1] = clipped[k];
							pt.c[2] = clipped[k + 1];
							Vec3 e1 = pt.c[1].p - pt.c[0].p;
							Vec3 e2 = pt.c[2].p - pt.c[0].p;
							if (LengthSq(Cross(e1, e2)) < 1.0e-14f) continue;
							out.push_back(pt);
						}
					}
				}
			}

			int32 cuirassBone = spineChain[spineChain.size() / 2];
			mesh.markMetal = true;
			BuildClippedPlate(mesh, frontTris, cuirassBone, settings.cuirassClearance, settings.cuirassThickness, 2, settings.metalColour, settings.metalGloss);
			BuildClippedPlate(mesh, backTris, cuirassBone, settings.cuirassClearance, settings.cuirassThickness, 2, settings.metalColour, settings.metalGloss);

			const float plateOuter = settings.cuirassClearance + settings.cuirassThickness;

			// Raised collar round the base of the neck, from the neckline up, stopping well below the chin
			{
				float collarH = clamp(0.10f * torsoSpanZ, 0.022f, 0.040f);
				if (headBone >= 0)
				{
					float headZ = pose.BindOrigin(headBone).z;
					collarH = min(collarH, max(0.012f, 0.45f * (headZ - zMax)));
				}
				float neckF = Dot(neckAxis, fwd);
				float neckL = Dot(neckAxis, left);
				float neckRF = 0.0f;
				float neckRL = 0.0f;
				int32 neckCount = 0;
				for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
				{
					if (!isTorsoVert[(size_t)i]) continue;
					const Vec3& p = bodyVerts.data[i].position;
					if (p.z < zMax - 0.005f || p.z > zMax + collarH + 0.02f) continue;
					float f = Dot(p, fwd) - neckF;
					float l = Dot(p, left) - neckL;
					if (fabsf(f) > 0.085f || fabsf(l) > 0.075f) continue;
					neckRF = max(neckRF, fabsf(f));
					neckRL = max(neckRL, fabsf(l));
					neckCount++;
				}
				if (neckCount < 8)
				{
					neckRF = 0.055f;
					neckRL = 0.050f;
				}
				neckRF = clamp(neckRF, 0.040f, 0.085f);
				neckRL = clamp(neckRL, 0.038f, 0.075f);

				const int32 segs = 40;
				std::vector<Vec3> botIn((size_t)segs), botOut((size_t)segs), botNrm((size_t)segs);
				std::vector<Vec3> topIn((size_t)segs), topOut((size_t)segs), topNrm((size_t)segs);
				float rInF = neckRF + settings.cuirassClearance + 0.004f;
				float rInL = neckRL + settings.cuirassClearance + 0.004f;
				float flare = 0.006f;
				for (int32 c = 0; c < segs; c++)
				{
					float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
					float ca = cosf(ang);
					float sa = sinf(ang);
					Vec3 radial = SafeNormalize(fwd * ca + left * sa, fwd);
					Vec3 n = SafeNormalize(fwd * (ca / rInF) + left * (sa / rInL), radial);
					Vec3 base = fwd * neckF + left * neckL;
					Vec3 pBot = base + fwd * (rInF * ca) + left * (rInL * sa);
					pBot.z = zMax - 0.004f;
					Vec3 pTop = base + fwd * ((rInF + flare) * ca) + left * ((rInL + flare) * sa);
					pTop.z = zMax + collarH;
					botIn[(size_t)c] = pBot;
					botOut[(size_t)c] = pBot + n * settings.cuirassThickness;
					botNrm[(size_t)c] = n;
					topIn[(size_t)c] = pTop;
					topOut[(size_t)c] = pTop + n * settings.cuirassThickness;
					topNrm[(size_t)c] = n;
				}
				mesh.AddSolidRing(botIn, botOut, botNrm, topIn, topOut, topNrm, nullptr, settings.metalColour, settings.metalGloss, MakeRigidWeight(cuirassBone));
			}

			// Faulds: overlapping horizontal plates hanging from the hem over the hips and upper thighs, open at the front centre
			{
				float thighLen = 0.40f;
				if (!leftLegChain.empty() && leftLegChain.size() >= 2)
				{
					thighLen = max(0.20f, fabsf(pose.BindOrigin(leftLegChain[0]).z - pose.BindOrigin(leftLegChain[1]).z));
				}
				const int32 fauldCount = 4;
				float fauldTop = zMin + 0.012f;
				float fauldDrop = clamp(0.55f * thighLen, 0.14f, 0.26f);
				float fauldBottom = zMin - fauldDrop;
				float lameH = (fauldTop - fauldBottom) / (float)fauldCount;
				float overlap = 0.35f * lameH;

				std::vector<uint8> armMask((size_t)bones.nElements, 0);
				MarkBoneSubtree(bones, leftArmChain[0], armMask);
				MarkBoneSubtree(bones, rightArmChain[0], armMask);

				const int32 segs = 48;
				const float frontOpen = 0.55f; // radians either side of the front centre left open
				std::vector<uint8> cutMask((size_t)segs, 0);
				for (int32 c = 0; c < segs; c++)
				{
					float mid = ((float)c + 0.5f) / (float)segs * ARMOUR_TWO_PI;
					if (mid > ARMOUR_PI) mid -= ARMOUR_TWO_PI;
					if (fabsf(mid) < frontOpen) cutMask[(size_t)c] = 1;
				}

				SkinWeights4 fauldW = MakeRigidWeight(pelvisBone);
				size_t firstFauldVert = mesh.verts.size();
				for (int32 lame = 0; lame < fauldCount; lame++)
				{
					float zTop = fauldTop - (float)lame * lameH;
					float zBot = zTop - lameH - overlap;
					if (lame == fauldCount - 1) zBot = fauldBottom;

					// Body extent at the top and bottom of this lame, without the arms
					float ext[2][4]; // [top/bottom][minF, maxF, minL, maxL]
					float zSample[2] = { zTop, zBot };
					for (int32 e = 0; e < 2; e++)
					{
						float mnF = 1.0e9f, mxF = -1.0e9f, mnL = 1.0e9f, mxL = -1.0e9f;
						int32 count = 0;
						for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
						{
							const Vertex& v = bodyVerts.data[i];
							if (fabsf(v.position.z - zSample[e]) > 0.018f) continue;
							SkinWeights4 sw = SelectTopInfluences(v.influences, Vertex::MAX_INFLUENCES, foldArr);
							int32 armW = 0;
							for (int32 k = 0; k < 4; k++)
							{
								int32 b = sw.bone[k];
								if (b >= 0 && b < (int32)armMask.size() && armMask[(size_t)b]) armW += sw.weight[k];
							}
							if (armW > 20000) continue;
							float f = Dot(v.position, fwd);
							float l = Dot(v.position, left);
							if (fabsf(l - torsoCenterL) > 0.32f) continue;
							mnF = min(mnF, f); mxF = max(mxF, f);
							mnL = min(mnL, l); mxL = max(mxL, l);
							count++;
						}
						if (count < 8)
						{
							mnF = torsoCenterF - 0.11f; mxF = torsoCenterF + 0.11f;
							mnL = torsoCenterL - 0.17f; mxL = torsoCenterL + 0.17f;
						}
						ext[e][0] = mnF; ext[e][1] = mxF; ext[e][2] = mnL; ext[e][3] = mxL;
					}

					// Each lower lame stands a little further out, so the lames overlap like scales
					float standOff = plateOuter + 0.003f + 0.0025f * (float)lame;
					std::vector<Vec3> botIn((size_t)segs), botOut((size_t)segs), botNrm((size_t)segs);
					std::vector<Vec3> topIn((size_t)segs), topOut((size_t)segs), topNrm((size_t)segs);
					for (int32 c = 0; c < segs; c++)
					{
						float ang = ((float)c / (float)segs) * ARMOUR_TWO_PI;
						float ca = cosf(ang);
						float sa = sinf(ang);
						for (int32 e = 0; e < 2; e++)
						{
							float cF = 0.5f * (ext[e][0] + ext[e][1]);
							float cL = 0.5f * (ext[e][2] + ext[e][3]);
							float rF = 0.5f * (ext[e][1] - ext[e][0]) + standOff;
							float rL = 0.5f * (ext[e][3] - ext[e][2]) + standOff;
							// Lower lames flare out a little
							if (e == 1) { rF += 0.006f; rL += 0.006f; }
							Vec3 n = SafeNormalize(fwd * (ca / max(rF, 0.01f)) + left * (sa / max(rL, 0.01f)), fwd * ca + left * sa);
							Vec3 p = fwd * (cF + rF * ca) + left * (cL + rL * sa);
							p.z = zSample[e];
							if (e == 0)
							{
								topIn[(size_t)c] = p;
								topOut[(size_t)c] = p + n * settings.cuirassThickness;
								topNrm[(size_t)c] = n;
							}
							else
							{
								botIn[(size_t)c] = p;
								botOut[(size_t)c] = p + n * settings.cuirassThickness;
								botNrm[(size_t)c] = n;
							}
						}
					}
					mesh.AddSolidRing(botIn, botOut, botNrm, topIn, topOut, topNrm, &cutMask, settings.metalColour, settings.metalGloss, fauldW);
				}

				// Two leather straps down the front edges of the faulds
				mesh.markMetal = false;
				for (int32 side = -1; side <= 1; side += 2)
				{
					float ang = (float)side * (frontOpen + 0.10f);
					float ca = cosf(ang);
					float sa = sinf(ang);
					std::vector<Vec3> path;
					std::vector<Vec3> nrms;
					const int32 steps = 5;
					for (int32 k = 0; k < steps; k++)
					{
						float u = (float)k / (float)(steps - 1);
						float z = fauldTop - u * (fauldTop - fauldBottom);
						float mnF = 1.0e9f, mxF = -1.0e9f, mnL = 1.0e9f, mxL = -1.0e9f;
						int32 count = 0;
						for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
						{
							const Vertex& v = bodyVerts.data[i];
							if (fabsf(v.position.z - z) > 0.018f) continue;
							SkinWeights4 sw = SelectTopInfluences(v.influences, Vertex::MAX_INFLUENCES, foldArr);
							int32 armW = 0;
							for (int32 a = 0; a < 4; a++)
							{
								int32 b = sw.bone[a];
								if (b >= 0 && b < (int32)armMask.size() && armMask[(size_t)b]) armW += sw.weight[a];
							}
							if (armW > 20000) continue;
							float f = Dot(v.position, fwd);
							float l = Dot(v.position, left);
							if (fabsf(l - torsoCenterL) > 0.32f) continue;
							mnF = min(mnF, f); mxF = max(mxF, f);
							mnL = min(mnL, l); mxL = max(mxL, l);
							count++;
						}
						if (count < 8)
						{
							mnF = torsoCenterF - 0.11f; mxF = torsoCenterF + 0.11f;
							mnL = torsoCenterL - 0.17f; mxL = torsoCenterL + 0.17f;
						}
						float cF = 0.5f * (mnF + mxF);
						float cL = 0.5f * (mnL + mxL);
						float rF = 0.5f * (mxF - mnF) + plateOuter + 0.016f;
						float rL = 0.5f * (mxL - mnL) + plateOuter + 0.016f;
						Vec3 n = SafeNormalize(fwd * (ca / max(rF, 0.01f)) + left * (sa / max(rL, 0.01f)), fwd);
						Vec3 p = fwd * (cF + rF * ca) + left * (cL + rL * sa);
						p.z = z;
						path.push_back(p);
						nrms.push_back(n);
					}
					mesh.AddRibbonStrap(path, nrms, 0.016f, 0.0025f, settings.strapColour, 0.25f, fauldW);
				}

				// Weight the faulds and their straps to the pelvis and both thighs, so that a lifted thigh carries the skirt on its side with it,
				// while the top stays on the pelvis. The bind pose is unchanged, as skinning is the identity there whatever the weights
				int32 leftThigh = leftLegChain.empty() ? -1 : leftLegChain[0];
				int32 rightThigh = rightLegChain.empty() ? -1 : rightLegChain[0];
				if (leftThigh >= 0 && rightThigh >= 0 && leftThigh != rightThigh && fauldTop > fauldBottom)
				{
					float leftThighL = Dot(pose.BindOrigin(leftThigh), left);
					float rightThighL = Dot(pose.BindOrigin(rightThigh), left);
					float spanL = leftThighL - rightThighL;
					if (fabsf(spanL) > 0.01f)
					{
						for (size_t vi = firstFauldVert; vi < mesh.verts.size(); vi++)
						{
							ArmourVertex& v = mesh.verts[vi];
							// Down the skirt: 0 at the top, 1 at the bottom hem
							float down = clamp((fauldTop - v.pos.z) / (fauldTop - fauldBottom), 0.0f, 1.0f);
							float thighShare = down * down * (3.0f - 2.0f * down);
							// Across the skirt: 0 over the right thigh, 1 over the left thigh, blended smoothly between
							float across = clamp((Dot(v.pos, left) - rightThighL) / spanL, 0.0f, 1.0f);
							across = across * across * (3.0f - 2.0f * across);

							float wPelvis = 1.0f - thighShare;
							float wLeft = thighShare * across;
							uint16 qPelvis = (uint16)clamp((int32)(wPelvis * 65535.0f + 0.5f), 0, 65535);
							uint16 qLeft = (uint16)clamp((int32)(wLeft * 65535.0f + 0.5f), 0, 65535);
							if ((int32)qPelvis + (int32)qLeft > 65535) qLeft = (uint16)(65535 - qPelvis);
							uint16 qRight = (uint16)(65535 - (int32)qPelvis - (int32)qLeft);

							SkinWeights4 w{};
							w.bone[0] = pelvisBone; w.weight[0] = qPelvis;
							w.bone[1] = leftThigh; w.weight[1] = qLeft;
							w.bone[2] = rightThigh; w.weight[2] = qRight;
							w.bone[3] = pelvisBone; w.weight[3] = 0;
							v.weights = w;
						}
					}
				}
			}

			if (settings.showShoulderStraps)
			{
				mesh.markMetal = false;
				SkinWeights4 strapW = MakeRigidWeight(cuirassBone);
				float strapLift = settings.cuirassClearance + settings.cuirassThickness + 0.003f;
				// The shoulder ridge is measured from the shoulder line, not from the neckline, which now reaches the base of the neck
				float shoulderRidgeZ = pMidSh.z;

				for (int32 side = -1; side <= 1; side += 2)
				{
					float targetL = torsoCenterL + (float)side * (shoulderHalfY * 0.54f);
					float fMin = 1.0e9f, fMax = -1.0e9f;
					float peakZ = shoulderRidgeZ;

					struct RidgeSample { float f; float z; };
					std::vector<RidgeSample> samples;
					for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
					{
						const Vec3& p = bodyVerts.data[i].position;
						// The ridge over the shoulder, from the front of the shoulder to the back, not the neck above it
						if (p.z < shoulderRidgeZ - 0.06f || p.z > pMidSh.z + 0.09f) continue;
						float l = Dot(p, left);
						if (fabsf(l - targetL) > 0.022f) continue;
						float f = Dot(p, fwd) - torsoCenterF;
						if (fabsf(f) > 0.16f) continue;
						samples.push_back(RidgeSample{ f, p.z });
						fMin = min(fMin, f);
						fMax = max(fMax, f);
						peakZ = max(peakZ, p.z);
					}

					if (samples.size() < 4)
					{
						fMin = -0.08f;
						fMax = 0.08f;
						peakZ = pMidSh.z + 0.055f;
					}

					const int32 strapSteps = 14;
					std::vector<Vec3> path;
					std::vector<Vec3> nrms;
					path.reserve((size_t)strapSteps);
					nrms.reserve((size_t)strapSteps);

					for (int32 k = 0; k < strapSteps; k++)
					{
						float u = (float)k / (float)(strapSteps - 1);
						float ang = u * ARMOUR_PI;
						float fLocal = fMax * (1.0f - u) + fMin * u;

						float localMaxZ = shoulderRidgeZ - 0.025f + (peakZ - (shoulderRidgeZ - 0.025f)) * sinf(ang);
						for (const RidgeSample& rs : samples)
						{
							if (fabsf(rs.f - fLocal) < 0.018f)
							{
								localMaxZ = max(localMaxZ, rs.z);
							}
						}

						Vec3 n = SafeNormalize(fwd * cosf(ang) * 0.65f + Vec3{ 0, 0, sinf(ang) + 0.35f }, Vec3{ 0, 0, 1 });
						Vec3 p = Vec3{ 0, 0, localMaxZ } + fwd * (torsoCenterF + fLocal) + left * targetL + n * strapLift;
						path.push_back(p);
						nrms.push_back(n);
					}
					mesh.AddRibbonStrap(path, nrms, settings.strapWidth, settings.strapThickness, settings.strapColour, 0.28f, strapW);
				}

				float sideStrapZ = zMin + 0.35f * (zMax - zMin);
				SkinWeights4 sideW = MakeRigidWeight(cuirassBone);
				for (int32 side = -1; side <= 1; side += 2)
				{
					float s = (float)side;
					float maxSideDist = 0.08f;
					for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
					{
						const Vec3& p = bodyVerts.data[i].position;
						if (fabsf(p.z - sideStrapZ) > 0.025f) continue;
						float f = Dot(p, fwd) - torsoCenterF;
						if (fabsf(f) > 0.05f) continue;
						float l = (Dot(p, left) - torsoCenterL) * s;
						if (l > maxSideDist && l < lateralLimit) maxSideDist = l;
					}
					std::vector<Vec3> spath;
					std::vector<Vec3> snrms;
					const int32 sSteps = 6;
					for (int32 k = 0; k < sSteps; k++)
					{
						float u = (float)k / (float)(sSteps - 1);
						float f = 0.035f - 0.070f * u;
						Vec3 n = left * s;
						Vec3 p = Vec3{ 0, 0, sideStrapZ } + fwd * (torsoCenterF + f) + left * (torsoCenterL + s * (maxSideDist + strapLift));
						spath.push_back(p);
						snrms.push_back(n);
					}
					mesh.AddRibbonStrap(spath, snrms, settings.strapWidth * 0.65f, settings.strapThickness * 0.9f, settings.strapColour, 0.28f, sideW);
				}
			}
			mesh.markMetal = false;
		}

		// Discover finger bone chains from the skeleton hierarchy when WeaponHandSettings has none
		void DiscoverFingerChains(
			const ArrayInternal<Bone>& bones,
			const std::vector<int32>& foldTargets,
			int32 handBone,
			std::vector<std::vector<int32>>& outChains)
		{
			outChains.clear();
			int32 nBones = (int32)bones.nElements;
			if (handBone < 0 || handBone >= nBones) return;

			for (int32 i = 0; i < nBones; i++)
			{
				if (bones.data[i].parentBoneId != handBone) continue;
				if (i < (int32)foldTargets.size() && foldTargets[(size_t)i] != i) continue;

				std::vector<int32> chain;
				int32 cur = i;
				while (cur >= 0 && cur < nBones && (int32)chain.size() < 4)
				{
					chain.push_back(cur);
					int32 nextChild = -1;
					for (int32 c = 0; c < nBones; c++)
					{
						if (bones.data[c].parentBoneId != cur) continue;
						if (c < (int32)foldTargets.size() && foldTargets[(size_t)c] != c) continue;
						nextChild = c;
						break;
					}
					cur = nextChild;
				}
				if (chain.size() >= 2)
				{
					outChains.push_back(chain);
				}
			}
		}

		// ---- Rigid articulated plate gauntlets (wrist cuff, dorsal metacarpal/knuckle plate, per-phalanx overlapping lames, palmar straps) ----
		// Every plate is bound 100% rigidly to a single bone (no multi-bone vertex blending), built once per equip/change.

		void BuildGauntlets(
			ArmourMesh& mesh,
			const ISubModel& bodySubModel,
			const ISkeletonPose& pose,
			const std::vector<int32>& foldTargets,
			const DollSettings& doll,
			Vec3 fwd,
			const ArmourSettings& settings)
		{
			if (!settings.showGauntlets) return;

			auto bones = bodySubModel.GetBoneArray();
			const ILod& lod = bodySubModel.Lod(0);
			auto bodyVerts = lod.GetVertexArray();
			ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };

			cstr armChains[2] = { doll.leftArm.c_str(), doll.rightArm.c_str() };
			EWeaponHand sides[2] = { EWeaponHand::Left, EWeaponHand::Right };

			for (int32 sIdx = 0; sIdx < 2; sIdx++)
			{
				std::vector<int32> armChain;
				ParseBoneChain(bodySubModel, armChains[sIdx], armChain);
				if (armChain.size() < 3) continue;

				int32 lowerArmBone = armChain[1];
				int32 handBone = armChain[2];
				int32 foldedLowerArm = (lowerArmBone >= 0 && lowerArmBone < (int32)foldTargets.size()) ? foldTargets[(size_t)lowerArmBone] : lowerArmBone;
				int32 foldedHand = (handBone >= 0 && handBone < (int32)foldTargets.size()) ? foldTargets[(size_t)handBone] : handBone;

				const WeaponHandSettings& whRef = doll.weaponRig.hands[(int32)sides[sIdx]];
				const WeaponHandSettings* wh = whRef.isDefined ? &whRef : nullptr;

				std::vector<uint8> handMask((size_t)bones.nElements, 0);
				MarkBoneSubtree(bones, handBone, handMask);

				Vec3 pLower = pose.BindOrigin(lowerArmBone);
				Vec3 pHand = pose.BindOrigin(handBone);
				Vec3 foreDir = SafeNormalize(pHand - pLower, Vec3{ 0, 0, -1 });

				Vec3 palmNormalWorld{ 0, 0, -1 };
				if (wh && Dot(wh->palmNormal, wh->palmNormal) > 1.0e-5f)
				{
					Matrix4x4 handBind = pose.GetBindWorld(handBone);
					palmNormalWorld = SafeNormalize(MatMulDir(handBind, wh->palmNormal), Vec3{ 0, 0, -1 });
				}
				else
				{
					palmNormalWorld = SafeNormalize(Cross(foreDir, fwd), Vec3{ 0, 1, 0 });
					if (sIdx == 0 && palmNormalWorld.y > 0.0f) palmNormalWorld = -palmNormalWorld;
					if (sIdx == 1 && palmNormalWorld.y < 0.0f) palmNormalWorld = -palmNormalWorld;
				}
				Vec3 dorsalDir = -palmNormalWorld;

				// Collect finger and thumb bone chains (model-agnostic: from WeaponHandSettings, or discovered from skeleton)
				std::vector<std::vector<int32>> fingerChains;
				std::vector<int32> thumbChain;
				if (wh)
				{
					ParseSemicolonChains(bodySubModel, wh->fingers.c_str(), fingerChains);
					ParseBoneChain(bodySubModel, wh->thumb.c_str(), thumbChain);
				}
				if (fingerChains.empty())
				{
					DiscoverFingerChains(bones, foldTargets, handBone, fingerChains);
				}

				// Build hand frame from wrist to finger knuckle bases
				Vec3 handAxis = foreDir;
				float knuckleLen = 0.078f;
				if (!fingerChains.empty())
				{
					Vec3 knuckleSum{ 0, 0, 0 };
					int32 knuckleCount = 0;
					for (const auto& fc : fingerChains)
					{
						if (!fc.empty())
						{
							knuckleSum += pose.BindOrigin(fc[0]);
							knuckleCount++;
						}
					}
					if (knuckleCount > 0)
					{
						Vec3 knuckleCenter = knuckleSum * (1.0f / (float)knuckleCount);
						Vec3 toKnuckles = knuckleCenter - pHand;
						float d = Length(toKnuckles);
						if (d > 0.025f)
						{
							handAxis = toKnuckles * (1.0f / d);
							knuckleLen = clamp(d, 0.045f, 0.120f);
						}
					}
				}
				Vec3 dorsal = SafeNormalize(dorsalDir - handAxis * Dot(dorsalDir, handAxis), dorsalDir);
				Vec3 lateral = SafeNormalize(Cross(handAxis, dorsal), Vec3{ 1, 0, 0 });

				// Identify hand/finger body vertices once for cross-section fitting
				std::vector<int32> handVertIndices;
				handVertIndices.reserve(2048);
				std::vector<SkinWeights4> handVertWeights;
				handVertWeights.reserve(2048);
				for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
				{
					const Vertex& v = bodyVerts.data[i];
					SkinWeights4 sw = SelectTopInfluences(v.influences, Vertex::MAX_INFLUENCES, foldArr);
					int32 hw = 0;
					for (int32 k = 0; k < 4; k++)
					{
						int32 b = sw.bone[k];
						if (b >= 0 && b < (int32)handMask.size() && handMask[(size_t)b]) hw += sw.weight[k];
					}
					if (hw >= 32768)
					{
						handVertIndices.push_back(i);
						handVertWeights.push_back(sw);
					}
				}

				float plateClear = clamp(settings.gauntletClearance, 0.001f, 0.012f);
				float plateThick = clamp(settings.gauntletThickness, 0.001f, 0.008f);
				float fingerThick = min(plateThick, 0.0025f);

				mesh.markMetal = true;

				// ---- 1. Flared wrist cuff (rigid 100% on lowerArmBone) ----
				{
					Vec3 cuffDors = SafeNormalize(dorsalDir - foreDir * Dot(dorsalDir, foreDir), dorsal);
					Vec3 cuffLat = SafeNormalize(Cross(foreDir, cuffDors), lateral);
					const float cuffT[3] = { 0.80f, 0.90f, 1.01f };
					float vambraceExtra = settings.showVambrace ? (settings.armClearance + settings.armThickness + 0.0015f) : 0.002f;
					const float cuffFlare[3] = { plateClear + vambraceExtra + 0.005f, plateClear + 0.0025f, plateClear + 0.0015f };

					const int32 cRows = 3;
					const int32 cCols = 14;
					std::vector<Vec3> cIn((size_t)(cRows * cCols));
					std::vector<Vec3> cOut((size_t)(cRows * cCols));
					std::vector<Vec3> cNrm((size_t)(cRows * cCols));

					for (int32 r = 0; r < cRows; r++)
					{
						LimbSlice sl = MeasureLimbSlice(bodyVerts, foldTargets, lowerArmBone, pLower, pHand, min(cuffT[r], 0.96f), cuffDors, cuffLat, 0.027f);
						Vec3 rowCenter = pLower + (pHand - pLower) * cuffT[r] + cuffDors * Dot(sl.center - (pLower + (pHand - pLower) * min(cuffT[r], 0.96f)), cuffDors)
							+ cuffLat * Dot(sl.center - (pLower + (pHand - pLower) * min(cuffT[r], 0.96f)), cuffLat);
						float rA = sl.rA + cuffFlare[r];
						float rB = sl.rB + cuffFlare[r];
						for (int32 c = 0; c < cCols; c++)
						{
							float ang = ARMOUR_TWO_PI * ((float)c / (float)cCols);
							float ca = cosf(ang);
							float sa = sinf(ang);
							Vec3 radial = cuffDors * (ca * rA) + cuffLat * (sa * rB);
							Vec3 n = SafeNormalize(cuffDors * (ca / max(rA, 0.01f)) + cuffLat * (sa / max(rB, 0.01f)), cuffDors);
							size_t k = (size_t)(r * cCols + c);
							cIn[k] = rowCenter + radial;
							cOut[k] = cIn[k] + n * plateThick;
							cNrm[k] = n;
						}
					}
					mesh.AddThickGrid(cRows, cCols, true, cIn, cOut, cNrm, settings.metalColour, settings.metalGloss, MakeRigidWeight(foldedLowerArm));
				}

				// ---- 2. Back-of-hand (metacarpal) plate + knuckle guard (rigid 100% on handBone) ----
				{
					const int32 mRows = 4;
					const int32 mCols = 7;
					float sStart = -0.005f;
					float sEnd = knuckleLen + 0.007f;

					float latMin = 1.0e9f;
					float latMax = -1.0e9f;
					float globalMaxDors = 0.0f;
					int32 handHits = 0;

					for (size_t hi = 0; hi < handVertIndices.size(); hi++)
					{
						const SkinWeights4& sw = handVertWeights[hi];
						int32 handW = 0;
						for (int32 k = 0; k < 4; k++)
						{
							if (sw.bone[k] == foldedHand) handW += sw.weight[k];
						}
						Vec3 rel = bodyVerts.data[handVertIndices[hi]].position - pHand;
						float s = Dot(rel, handAxis);
						if (s < -0.004f || s > knuckleLen + 0.005f) continue;
						if (handW < 16384 && s > knuckleLen * 0.85f) continue;
						float l = Dot(rel, lateral);
						float d = Dot(rel, dorsal);
						if (fabsf(l) > 0.065f || d < -0.020f || d > 0.050f) continue;
						latMin = min(latMin, l);
						latMax = max(latMax, l);
						globalMaxDors = max(globalMaxDors, d);
						handHits++;
					}
					if (handHits < 16 || latMax - latMin < 0.030f)
					{
						latMin = -0.038f;
						latMax = 0.038f;
						globalMaxDors = 0.018f;
					}
					else
					{
						latMin = clamp(latMin, -0.060f, -0.015f);
						latMax = clamp(latMax, 0.015f, 0.060f);
						globalMaxDors = clamp(globalMaxDors, 0.010f, 0.036f);
					}

					// Measure per-cell dorsal height so the rigid plate clears the morphed hand cleanly
					std::vector<float> cellDors((size_t)(mRows * mCols), -1.0e9f);
					std::vector<int32> cellHits((size_t)(mRows * mCols), 0);
					float sStep = (sEnd - sStart) / (float)(mRows - 1);
					float lSpan = max(latMax - latMin, 0.040f);
					float lStep = lSpan / (float)(mCols - 1);

					for (size_t hi = 0; hi < handVertIndices.size(); hi++)
					{
						Vec3 rel = bodyVerts.data[handVertIndices[hi]].position - pHand;
						float s = Dot(rel, handAxis);
						if (s < sStart - 0.005f || s > sEnd + 0.005f) continue;
						float l = Dot(rel, lateral);
						if (l < latMin - 0.005f || l > latMax + 0.005f) continue;
						float d = Dot(rel, dorsal);
						if (d < -0.012f || d > 0.048f) continue;
						int32 r = clamp((int32)((s - sStart) / sStep + 0.5f), 0, mRows - 1);
						int32 c = clamp((int32)((l - latMin) / lStep + 0.5f), 0, mCols - 1);
						size_t k = (size_t)(r * mCols + c);
						cellDors[k] = max(cellDors[k], d);
						cellHits[k]++;
					}

					std::vector<Vec3> mIn((size_t)(mRows * mCols));
					std::vector<Vec3> mOut((size_t)(mRows * mCols));
					std::vector<Vec3> mNrm((size_t)(mRows * mCols));

					for (int32 r = 0; r < mRows; r++)
					{
						float rf = (float)r / (float)(mRows - 1);
						float s = sStart + rf * (sEnd - sStart);
						// Slight taper toward the wrist so the plate slips neatly inside the flared cuff
						float widthScale = 0.80f + 0.22f * rf;
						// Knuckle ridge at row mRows-2, and flared lip at mRows-1 so proximal finger plates articulate beneath it
						float ridgeLift = (r == mRows - 2) ? 0.0025f : ((r == mRows - 1) ? (fingerThick + 0.0018f) : 0.0f);
						float lMid = 0.5f * (latMin + latMax);
						float lHalf = 0.5f * lSpan * widthScale;

						for (int32 c = 0; c < mCols; c++)
						{
							float cf = -1.0f + 2.0f * ((float)c / (float)(mCols - 1)); // -1..+1
							float l = lMid + cf * lHalf;
							size_t k = (size_t)(r * mCols + c);
							float archFallback = globalMaxDors - 0.006f * cf * cf;
							float dMeasured = (cellHits[k] >= 2) ? cellDors[k] : archFallback;
							// Side borders curl slightly around the radial/ulnar edges of the hand
							float edgeWrap = (c == 0 || c == mCols - 1) ? -0.0045f : 0.0f;
							float dPos = max(dMeasured, archFallback * 0.72f) + plateClear + ridgeLift + edgeWrap;

							Vec3 n = SafeNormalize(dorsal + lateral * (cf * 0.42f), dorsal);
							mIn[k] = pHand + handAxis * s + lateral * l + dorsal * dPos;
							mOut[k] = mIn[k] + n * plateThick;
							mNrm[k] = n;
						}
					}
					mesh.AddThickGrid(mRows, mCols, false, mIn, mOut, mNrm, settings.metalColour, settings.metalGloss, MakeRigidWeight(foldedHand));
				}

				// ---- 3. Rigid per-phalanx articulated finger & thumb plates + palmar straps ----
				std::vector<std::vector<int32>> allDigitChains = fingerChains;
				int32 thumbChainIndex = -1;
				if (!thumbChain.empty())
				{
					thumbChainIndex = (int32)allDigitChains.size();
					allDigitChains.push_back(thumbChain);
				}

				float defaultFingerR = wh ? max(wh->fingerRadius, 0.006f) : 0.009f;
				float tipFrac = wh ? clamp(wh->tipLength, 0.55f, 1.15f) : 0.80f;
				float strapW = clamp(settings.fingerStrapWidth, 0.003f, 0.016f);
				float strapT = clamp(settings.fingerStrapThickness, 0.001f, 0.006f);

				for (int32 dIdx = 0; dIdx < (int32)allDigitChains.size(); dIdx++)
				{
					const auto& fChain = allDigitChains[(size_t)dIdx];
					int32 nSegs = (int32)fChain.size();
					if (nSegs <= 0) continue;
					bool isThumb = (dIdx == thumbChainIndex);

					Vec3 prevAxis = handAxis;
					float prevLen = 0.024f;

					for (int32 j = 0; j < nSegs; j++)
					{
						int32 b0 = fChain[(size_t)j];
						bool isTip = (j + 1 == nSegs);
						int32 b1 = isTip ? b0 : fChain[(size_t)(j + 1)];
						Vec3 p0 = pose.BindOrigin(b0);
						Vec3 p1 = isTip ? (p0 + prevAxis * (prevLen * tipFrac)) : pose.BindOrigin(b1);

						float segLen = Length(p1 - p0);
						if (segLen < 0.008f)
						{
							segLen = max(prevLen * 0.75f, 0.014f);
							p1 = p0 + prevAxis * segLen;
						}
						Vec3 fAxis = SafeNormalize(p1 - p0, prevAxis);
						prevAxis = fAxis;
						prevLen = segLen;

						int32 foldedBone = (b0 >= 0 && b0 < (int32)foldTargets.size()) ? foldTargets[(size_t)b0] : foldedHand;
						int32 foldedChild = (b1 >= 0 && b1 < (int32)foldTargets.size()) ? foldTargets[(size_t)b1] : foldedBone;

						// Dorsal direction for this segment (for the thumb, refine from dorsal-facing body vertex normals)
						Vec3 fDorsal = SafeNormalize(dorsalDir - fAxis * Dot(dorsalDir, fAxis), dorsal);
						if (isThumb)
						{
							Vec3 thumbNrmSum{ 0, 0, 0 };
							int32 thumbNrmHits = 0;
							for (size_t hi = 0; hi < handVertIndices.size(); hi++)
							{
								const SkinWeights4& sw = handVertWeights[hi];
								int32 fwSum = 0;
								for (int32 k = 0; k < 4; k++)
								{
									if (sw.bone[k] == foldedBone || sw.bone[k] == foldedChild) fwSum += sw.weight[k];
								}
								if (fwSum < 32768) continue;
								const Vertex& bv = bodyVerts.data[handVertIndices[hi]];
								float along = Dot(bv.position - p0, fAxis);
								if (along < 0.0f || along > segLen) continue;
								if (Dot(bv.normal, dorsalDir) > 0.15f)
								{
									thumbNrmSum += bv.normal;
									thumbNrmHits++;
								}
							}
							if (thumbNrmHits >= 4)
							{
								Vec3 proj = thumbNrmSum - fAxis * Dot(thumbNrmSum, fAxis);
								if (Dot(proj, proj) > 1.0e-6f) fDorsal = SafeNormalize(proj, fDorsal);
							}
						}
						Vec3 fLateral = SafeNormalize(Cross(fAxis, fDorsal), lateral);
						Vec3 fPalmar = -fDorsal;

						// Measure dorsal and lateral radius of this phalanx from body vertices
						float taperFallback = defaultFingerR * (j == 0 ? 1.0f : (j == 1 ? 0.90f : 0.80f));
						float rDors = taperFallback;
						float rLat = taperFallback;
						float rPalmar = taperFallback;
						float maxD = 0.0f;
						float maxL = 0.0f;
						float maxP = 0.0f;
						int32 hits = 0;

						for (size_t hi = 0; hi < handVertIndices.size(); hi++)
						{
							const Vertex& bv = bodyVerts.data[handVertIndices[hi]];
							Vec3 d = bv.position - p0;
							float along = Dot(d, fAxis);
							if (along < segLen * 0.12f || along > segLen * 0.88f) continue;

							const SkinWeights4& sw = handVertWeights[hi];
							int32 fingerW = 0;
							for (int32 k = 0; k < 4; k++)
							{
								if (sw.bone[k] == foldedBone || sw.bone[k] == foldedChild) fingerW += sw.weight[k];
							}
							if (fingerW < 32768) continue;

							float rd = Dot(d, fDorsal);
							float rl = fabsf(Dot(d, fLateral));
							if (rd * rd + rl * rl < 0.025f * 0.025f)
							{
								if (rd > 0.0f) maxD = max(maxD, rd);
								else maxP = max(maxP, -rd);
								maxL = max(maxL, rl);
								hits++;
							}
						}
						if (hits >= 4)
						{
							rDors = clamp(maxD, 0.0045f, 0.018f);
							rLat = clamp(maxL, 0.0045f, 0.018f);
							rPalmar = clamp(max(maxP, rDors * 0.85f), 0.0045f, 0.018f);
						}

						SkinWeights4 fw = MakeRigidWeight(foldedBone);

						// Rigid overlapping curved dorsal lame (3 rows x 5 cols = 56 tris)
						// Distal lip flares radially by (fingerThick + 0.8 mm) so it rides cleanly over the next plate during a full fist grip
						float rD = rDors + plateClear;
						float rL = rLat + plateClear;
						float proxOverlap = min(0.0045f, segLen * 0.22f);
						float distOverlap = isTip ? 0.0015f : min(0.0045f, segLen * 0.22f);

						const float rowS[3] = { -proxOverlap, segLen * 0.52f, segLen + distOverlap };
						const float rowDr[3] = { 0.0f, 0.0005f, isTip ? -0.0010f : (fingerThick + 0.0008f) };
						const float rowScale[3] = { 1.0f, 1.0f, isTip ? 0.72f : 1.0f };

						const int32 pRows = 3;
						const int32 pCols = 5;
						const float plateHalfArc = 82.0f * (ARMOUR_PI / 180.0f);
						std::vector<Vec3> pIn((size_t)(pRows * pCols));
						std::vector<Vec3> pOut((size_t)(pRows * pCols));
						std::vector<Vec3> pNrm((size_t)(pRows * pCols));

						for (int32 r = 0; r < pRows; r++)
						{
							float rRowD = max(0.003f, (rD + rowDr[r]) * rowScale[r]);
							float rRowL = max(0.003f, (rL + rowDr[r]) * rowScale[r]);
							for (int32 c = 0; c < pCols; c++)
							{
								float u = (float)c / (float)(pCols - 1);
								float ang = -plateHalfArc + u * (2.0f * plateHalfArc);
								float ca = cosf(ang);
								float sa = sinf(ang);
								Vec3 n = SafeNormalize(fDorsal * (ca / rRowD) + fLateral * (sa / rRowL), fDorsal);
								size_t k = (size_t)(r * pCols + c);
								pIn[k] = p0 + fAxis * rowS[r] + fDorsal * (rRowD * ca) + fLateral * (rRowL * sa);
								pOut[k] = pIn[k] + n * fingerThick;
								pNrm[k] = n;
							}
						}

						mesh.markMetal = true;
						mesh.AddThickGrid(pRows, pCols, false, pIn, pOut, pNrm, settings.metalColour, settings.metalGloss, fw);

						// Leather palmar retaining strap on proximal and middle phalanges (rigid on foldedBone)
						if (!isTip && j < 2)
						{
							Vec3 mid = (p0 + p1) * 0.5f;
							float strapR = max(rPalmar, rLat) + 0.0008f;
							const int32 arcSteps = 5;
							const float halfArc = 95.0f * (ARMOUR_PI / 180.0f);
							std::vector<Vec3> arcPath;
							std::vector<Vec3> arcNrm;
							arcPath.reserve((size_t)arcSteps);
							arcNrm.reserve((size_t)arcSteps);
							for (int32 a = 0; a < arcSteps; a++)
							{
								float u = (float)a / (float)(arcSteps - 1);
								float ang = -halfArc + u * (2.0f * halfArc);
								Vec3 dir = fPalmar * cosf(ang) + fLateral * sinf(ang);
								arcPath.push_back(mid + dir * strapR);
								arcNrm.push_back(dir);
							}
							mesh.markMetal = false;
							mesh.AddRibbonStrap(arcPath, arcNrm, strapW, strapT, settings.strapColour, 0.25f, fw);
						}
					}
				}

				// Palm retaining strap (rigid 100% on handBone)
				if (wh)
				{
					Matrix4x4 handBind = pose.GetBindWorld(handBone);
					Vec3 palmCenterW = MatMulPoint(handBind, wh->palmCentre);
					Vec3 palmar = -dorsal;

					float palmHalfW = 0.036f;
					float palmDepth = max(wh->palmDepth, 0.014f) + plateClear + 0.001f;
					const int32 pSteps = 7;
					std::vector<Vec3> pPath;
					std::vector<Vec3> pNrm;
					pPath.reserve((size_t)pSteps);
					pNrm.reserve((size_t)pSteps);
					for (int32 a = 0; a < pSteps; a++)
					{
						float u = (float)a / (float)(pSteps - 1);
						float ang = -0.52f * ARMOUR_PI + u * (1.04f * ARMOUR_PI);
						Vec3 dir = SafeNormalize(palmar * cosf(ang) + lateral * sinf(ang), palmar);
						Vec3 pt = palmCenterW + palmar * (palmDepth * cosf(ang)) + lateral * (palmHalfW * sinf(ang));
						pPath.push_back(pt);
						pNrm.push_back(dir);
					}
					mesh.markMetal = false;
					mesh.AddRibbonStrap(pPath, pNrm, strapW * 1.8f, strapT * 1.2f, settings.strapColour, 0.25f, MakeRigidWeight(foldedHand));
				}
			}
			mesh.markMetal = false;
		}

		// ---- Shields (fist grip bar inside boss; Buckler has no strap, larger shields strap to the lower arm) ----

		void BuildShield(
			ArmourMesh& mesh,
			const ISubModel& bodySubModel,
			const ISkeletonPose& pose,
			const DollSettings& doll,
			Vec3 fwd,
			Vec3 left,
			const ArmourSettings& settings,
			OUT ShieldGrip& outGrip,
			OUT bool& hasGrip)
		{
			hasGrip = false;
			outGrip = ShieldGrip{};
			if (settings.shieldType == ArmourSettings::EShieldType::None) return;

			std::vector<int32> armChain;
			ParseBoneChain(bodySubModel, doll.leftArm.c_str(), armChain);
			int32 handSlot = 0;
			if (armChain.size() < 3)
			{
				ParseBoneChain(bodySubModel, doll.rightArm.c_str(), armChain);
				handSlot = 1;
			}
			if (armChain.size() < 3) return;

			int32 lowerArmBone = armChain[1];
			int32 handBone = armChain[2];

			Vec3 pElbow = pose.BindOrigin(lowerArmBone);
			Vec3 pHand = pose.BindOrigin(handBone);
			Vec3 foreDir = SafeNormalize(pHand - pElbow, left);

			const float handleRadius = 0.012f;
			Vec3 outDir = fwd;
			Vec3 handlePos = pHand + foreDir * 0.055f;
			Vec3 handleAxis{ 0, 0, 1 };
			Matrix4x4 handBind = pose.GetBindWorld(handBone);

			const WeaponHandSettings& wh = doll.weaponRig.hands[handSlot];
			if (wh.isDefined)
			{
				Vec3 bindPalmN = SafeNormalize(MatMulDir(handBind, wh.palmNormal), fwd);
				// Outer shield face sits on the dorsal (back-of-hand) side so the closed fist grips the bar from behind
				outDir = -bindPalmN;

				bool builtFromFingers = false;
				std::vector<std::vector<int32>> fingerChains;
				ParseSemicolonChains(bodySubModel, wh.fingers.c_str(), fingerChains);
				if (fingerChains.size() >= 2)
				{
					const auto& first = fingerChains.front();
					const auto& last = fingerChains.back();
					const auto& middle = fingerChains[fingerChains.size() >= 3 ? 1 : 0];
					if (!first.empty() && !last.empty() && !middle.empty())
					{
						Vec3 indexBase = pose.BindOrigin(first[0]);
						Vec3 littleBase = pose.BindOrigin(last[0]);
						Vec3 middleBase = pose.BindOrigin(middle[0]);
						Vec3 middleNext = middle.size() > 1 ? pose.BindOrigin(middle[1]) : (middleBase + (middleBase - pHand));
						float span = Length(littleBase - indexBase);
						if (span > 1.0e-4f)
						{
							Vec3 knuckleLine = (littleBase - indexBase) * (1.0f / span);
							Vec3 along = middleNext - middleBase;
							along = along - knuckleLine * Dot(along, knuckleLine);
							if (Length(along) > 1.0e-4f)
							{
								Vec3 fingerDir = Normalize(along);
								Vec3 palmN = Cross(knuckleLine, fingerDir);
								if (Dot(palmN, bindPalmN) < 0.0f) palmN = -palmN;
								palmN = SafeNormalize(palmN, bindPalmN);
								float diagonal = Radians(wh.gripDiagonal).radians;
								handleAxis = SafeNormalize(knuckleLine * cosf(diagonal) - fingerDir * sinf(diagonal), knuckleLine);
								Vec3 gripOrigin = indexBase - fingerDir * wh.gripInset + palmN * wh.palmDepth;
								float gripHalfWidth = 0.5f * span / max(0.2f, cosf(diagonal));
								handlePos = gripOrigin + palmN * handleRadius + handleAxis * gripHalfWidth;
								outDir = -palmN;
								builtFromFingers = true;
							}
						}
					}
				}

				if (!builtFromFingers)
				{
					Vec3 localPalm = wh.palmCentre + wh.palmNormal * (wh.palmDepth + handleRadius);
					handlePos = MatMulPoint(handBind, localPalm);
					handleAxis = SafeNormalize(Cross(foreDir, outDir), Vec3{ 0, 0, 1 });
				}
			}
			else
			{
				Vec3 upFallback{ 0, 0, 1 };
				outDir = SafeNormalize(Cross(foreDir, upFallback), fwd);
				if (Dot(outDir, fwd) < 0.0f) outDir = -outDir;
				handleAxis = SafeNormalize(Cross(foreDir, outDir), Vec3{ 0, 0, 1 });
			}

			Matrix4x4 toHand = InvertMatrix(handBind);
			outGrip.handSlot = handSlot;
			outGrip.handBone = handBone;
			outGrip.localCentre = MatMulPoint(toHand, handlePos);
			outGrip.localAxis = SafeNormalize(MatMulDir(toHand, handleAxis), Vec3{ 0, 0, 1 });
			outGrip.radius = handleRadius;
			hasGrip = true;

			Vec3 horizAxis = SafeNormalize(foreDir - outDir * Dot(foreDir, outDir), foreDir);
			Vec3 vertAxis = SafeNormalize(Cross(horizAxis, outDir), Vec3{ 0, 0, 1 });
			if (handSlot == 1) vertAxis = -vertAxis;
			horizAxis = SafeNormalize(Cross(outDir, vertAxis), foreDir);

			const float sc = clamp(settings.shieldScale, 0.6f, 1.6f);
			const float thick = clamp(settings.shieldThickness, 0.005f, 0.030f);
			const float curve = clamp(settings.shieldCurvature, 0.0f, 1.0f);
			const float bossR = clamp(settings.shieldBossRadius, 0.025f, 0.140f) * sc;
			SkinWeights4 handW = MakeRigidWeight(handBone);

			auto contourPoint = [&](float ang) -> Vec2
			{
				float ca = cosf(ang);
				float sa = sinf(ang);
				switch (settings.shieldType)
				{
				case ArmourSettings::EShieldType::Buckler:
				{
					float r = 0.165f * sc;
					return Vec2{ ca * r, sa * r };
				}
				case ArmourSettings::EShieldType::Round:
				{
					float r = 0.300f * sc;
					return Vec2{ ca * r, sa * r };
				}
				case ArmourSettings::EShieldType::Heater:
				{
					float hw = 0.245f * sc;
					float hh = 0.340f * sc;
					float v = sa;
					float widthScale = v >= 0.0f
						? (1.0f - 0.12f * v * v)
						: powf(max(0.0f, 1.0f + v), 0.72f);
					float topArch = v > 0.55f ? 0.92f + 0.08f * (1.0f - ca * ca) : 1.0f;
					return Vec2{ ca * hw * widthScale, v * hh * topArch };
				}
				case ArmourSettings::EShieldType::Kite:
				{
					float hw = 0.220f * sc;
					float hh = 0.450f * sc;
					float v = sa;
					float widthScale = v >= 0.20f
						? sqrtf(max(0.0f, 1.0f - powf((v - 0.20f) / 0.80f, 2.0f)))
						: powf(max(0.0f, (v + 1.0f) / 1.20f), 0.88f);
					return Vec2{ ca * hw * max(widthScale, 0.02f), v * hh };
				}
				default:
					return Vec2{ ca * 0.16f * sc, sa * 0.16f * sc };
				}
			};

			const float dishOffset = (wh.isDefined ? wh.palmDepth * 2.0f : 0.030f) + handleRadius + 0.010f;
			Vec3 shieldCenter = handlePos + outDir * dishOffset;
			if (settings.shieldType == ArmourSettings::EShieldType::Heater)
			{
				shieldCenter -= horizAxis * (0.07f * sc);
			}
			else if (settings.shieldType == ArmourSettings::EShieldType::Kite)
			{
				shieldCenter -= horizAxis * (0.11f * sc);
			}

			const int32 rings = 6;
			const int32 segs = 28;
			const float domeDepth = (settings.shieldType == ArmourSettings::EShieldType::Buckler ? 0.028f : 0.055f) * sc * (0.25f + 0.75f * curve);

			std::vector<Vec3> innerPts((size_t)((rings + 1) * segs));
			std::vector<Vec3> outerPts((size_t)((rings + 1) * segs));
			std::vector<Vec3> norms((size_t)((rings + 1) * segs));

			for (int32 r = 0; r <= rings; r++)
			{
				float rf = max(0.04f, (float)r / (float)rings);
				float dome = domeDepth * (1.0f - rf * rf);
				for (int32 c = 0; c < segs; c++)
				{
					float ang = ARMOUR_TWO_PI * ((float)c / (float)segs);
					Vec2 cp = contourPoint(ang) * rf;
					Vec3 pIn = shieldCenter + horizAxis * cp.x + vertAxis * cp.y + outDir * dome;
					Vec3 slopeN = SafeNormalize(outDir + (horizAxis * cp.x + vertAxis * cp.y) * (1.8f * domeDepth / max(sc * 0.25f, 0.05f)), outDir);
					size_t k = (size_t)(r * segs + c);
					innerPts[k] = pIn;
					outerPts[k] = pIn + slopeN * thick;
					norms[k] = slopeN;
				}
			}

			mesh.AddThickGrid(rings + 1, segs, true, innerPts, outerPts, norms, settings.shieldFaceColour, settings.shieldFaceGloss, handW);

			// Raised bevelled metal rim around the perimeter
			{
				const float rimThick = thick * 1.35f;
				std::vector<Vec3> rIn((size_t)(2 * segs));
				std::vector<Vec3> rOut((size_t)(2 * segs));
				std::vector<Vec3> rNrm((size_t)(2 * segs));
				for (int32 r = 0; r < 2; r++)
				{
					float rf = r == 0 ? 0.90f : 1.015f;
					float dome = domeDepth * max(0.0f, 1.0f - rf * rf);
					for (int32 c = 0; c < segs; c++)
					{
						float ang = ARMOUR_TWO_PI * ((float)c / (float)segs);
						Vec2 cp = contourPoint(ang) * rf;
						Vec3 pBase = shieldCenter + horizAxis * cp.x + vertAxis * cp.y + outDir * dome;
						size_t k = (size_t)(r * segs + c);
						rIn[k] = pBase - outDir * 0.002f;
						rOut[k] = pBase + outDir * (rimThick + 0.002f);
						rNrm[k] = outDir;
					}
				}
				mesh.markMetal = true;
				mesh.AddThickGrid(2, segs, true, rIn, rOut, rNrm, settings.metalColour, settings.metalGloss, handW);
			}

			// Central metal umbo boss on the outer face
			{
				float bossDepth = bossR * 0.52f;
				Vec3 bossCenter = shieldCenter + outDir * (domeDepth + thick * 0.85f);
				mesh.AddSphericalHull(
					bossCenter,
					outDir,
					horizAxis,
					vertAxis,
					bossDepth,
					bossR,
					bossR,
					ARMOUR_PI * 0.48f,
					ARMOUR_PI * 0.48f,
					0.004f,
					0.004f,
					settings.metalColour,
					settings.metalGloss,
					handW);
			}

			// Inner hand grip bar crossing the centre behind the boss, passing through handlePos along handleAxis
			{
				std::vector<Vec3> gPath;
				std::vector<Vec3> gNrm;
				const int32 gSteps = 10;
				const float gHalfLen = 0.082f;
				for (int32 k = 0; k < gSteps; k++)
				{
					float u = -1.0f + 2.0f * ((float)k / (float)(gSteps - 1));
					float au = fabsf(u);
					// Straight grip through the fist (|u| <= 0.45), arching to the inner dish at the ends
					float legT = au <= 0.45f ? 0.0f : (au - 0.45f) / 0.55f;
					float backFromDish = dishOffset * (1.0f - legT * legT);
					Vec3 p = handlePos + handleAxis * (u * gHalfLen) + outDir * (dishOffset - backFromDish);
					gPath.push_back(p);
					gNrm.push_back(-outDir);
				}
				mesh.markMetal = false;
				mesh.AddRibbonStrap(gPath, gNrm, handleRadius * 2.0f, handleRadius * 1.5f, settings.strapColour, 0.25f, handW);
			}

			// Lower-arm (forearm) strap + connecting leather brace strap for larger shields only; bucklers have no arm strap
			if (settings.shieldType != ArmourSettings::EShieldType::Buckler)
			{
				const ILod& lod = bodySubModel.Lod(0);
				auto bodyVerts = lod.GetVertexArray();
				Vec3 armMid = pElbow * 0.55f + pHand * 0.45f;
				Vec3 uA = SafeNormalize(Cross(foreDir, Vec3{ 0, 0, 1 }), fwd);
				Vec3 uB = SafeNormalize(Cross(foreDir, uA), Vec3{ 0, 0, 1 });
				float segLen = max(Length(pHand - pElbow), 0.16f);

				float rA = 0.038f, rB = 0.038f;
				int32 hits = 0;
				float maxA = 0.0f, maxB = 0.0f;
				for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
				{
					Vec3 rel = bodyVerts.data[i].position - armMid;
					float along = Dot(rel, foreDir);
					if (fabsf(along) > segLen * 0.16f) continue;
					float a = fabsf(Dot(rel, uA));
					float b = fabsf(Dot(rel, uB));
					if (a > 0.12f || b > 0.12f) continue;
					maxA = max(maxA, a);
					maxB = max(maxB, b);
					hits++;
				}
				if (hits >= 12)
				{
					rA = clamp(maxA + 0.004f, 0.026f, 0.095f);
					rB = clamp(maxB + 0.004f, 0.026f, 0.095f);
				}

				SkinWeights4 lowerW = MakeRigidWeight(lowerArmBone);
				{
					const int32 strapCols = 20;
					const float halfBandH = 0.014f;
					const float bandThick = 0.005f;
					std::vector<Vec3> sIn((size_t)(2 * strapCols));
					std::vector<Vec3> sOut((size_t)(2 * strapCols));
					std::vector<Vec3> sNrm((size_t)(2 * strapCols));
					for (int32 r = 0; r < 2; r++)
					{
						Vec3 cRow = armMid + foreDir * (r == 0 ? -halfBandH : halfBandH);
						for (int32 c = 0; c < strapCols; c++)
						{
							float ang = ARMOUR_TWO_PI * ((float)c / (float)strapCols);
							float ca = cosf(ang);
							float sa = sinf(ang);
							Vec3 radial = uA * (ca * rA) + uB * (sa * rB);
							Vec3 n = SafeNormalize(uA * (ca / max(rA, 0.01f)) + uB * (sa / max(rB, 0.01f)), uA);
							size_t k = (size_t)(r * strapCols + c);
							sIn[k] = cRow + radial;
							sOut[k] = sIn[k] + n * bandThick;
							sNrm[k] = n;
						}
					}
					mesh.AddThickGrid(2, strapCols, true, sIn, sOut, sNrm, settings.strapColour, 0.28f, lowerW);
				}

				Vec3 bandAnchor = armMid + outDir * max(rA, rB);
				Vec3 shieldAnchor = shieldCenter - horizAxis * (0.07f * sc) - outDir * 0.005f;
				SkinWeights4 braceW = MakeBlendWeight2(lowerArmBone, 0.50f, handBone);
				std::vector<Vec3> bPath;
				std::vector<Vec3> bNrm;
				const int32 bSteps = 8;
				for (int32 k = 0; k < bSteps; k++)
				{
					float u = (float)k / (float)(bSteps - 1);
					Vec3 p = bandAnchor * (1.0f - u) + shieldAnchor * u + outDir * (sinf(u * ARMOUR_PI) * 0.015f);
					bPath.push_back(p);
					bNrm.push_back(outDir);
				}
				mesh.AddRibbonStrap(bPath, bNrm, 0.020f, 0.004f, settings.strapColour, 0.28f, braceW);
			}
		}

		// ---- IArmourRig implementation ----

		class ArmourRig final : public IArmourRig
		{
			Platform& platform;
			HString ownerName;
			HString meshName;
			Components::ROID entityId;
			ID_SYS_MESH meshId;
			bool hasMesh = false;
			bool hasShieldGrip = false;
			ShieldGrip shieldGrip;
			AutoFree<IMailRig> mail;
			Components::ROID hairEntity;
			ID_SYS_MESH savedHairMesh;
			ID_SYS_MESH filteredHairMesh;
			HString hairMeshName;
			bool hairFiltered = false;
			bool hasSavedHairMesh = false;

			ArmourMesh bindMesh;
			int32 uploadedTriCount = 0;
			bool gpuSkinned = false;
			std::vector<Vec3> posedPos;
			std::vector<Vec3> posedNrm;
			std::vector<int32> usedBones;
			std::vector<int32> boneToCompact;
			std::vector<Matrix4x4> skinMatrices;

			void DeprecateEntity()
			{
				if (entityId && platform.world.ECS.IsActive(entityId))
				{
					platform.world.ECS.Deprecate(entityId);
				}
				entityId = Components::ROID();
			}

			void UploadBindMesh(Components::ROID bodyId, const ISubModel& bodySubModel, const std::vector<int32>& foldTargets)
			{
				int32 triCount = (int32)bindMesh.tris.size();
				if (triCount <= 0)
				{
					// Only the mail suit is on, so there is no plate mesh. Keep the mail, which Destroy would remove
					DeprecateEntity();
					meshId = ID_SYS_MESH();
					hasMesh = false;
					uploadedTriCount = 0;
					gpuSkinned = false;
					bindMesh.Clear();
					return;
				}

				// Build doll-bone -> body-palette index map so the armour mesh can be GPU-skinned with bodyId's shared palette
				bool useGpuSkin = false;
				std::vector<int32> dollBoneToPalette;
				auto bones = bodySubModel.GetBoneArray();
				auto bodySkel = Components::API::ForISkeletonComponent::Get(bodyId);
				const Matrix4x4* bodyPal = nullptr;
				uint32 bodyPalCount = 0;
				if (bodySkel && bodySkel->TryGetBonePalette(OUT bodyPal, OUT bodyPalCount) && bodyPalCount > 0 && bones.nElements > 0)
				{
					try
					{
						ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };
						AutoFree<ISubModelSkin> bodySkin = BuildSubModelSkin(
							bodySubModel.Lod(0),
							(int32)bones.nElements,
							Graphics::BoneMatrices::BONE_MATRIX_CAPACITY,
							foldArr);
						auto paletteBones = bodySkin->PaletteBones();
						if (paletteBones.nElements == (size_t)bodyPalCount)
						{
							dollBoneToPalette.assign(bones.nElements, -1);
							for (size_t pi = 0; pi < paletteBones.nElements; pi++)
							{
								int32 b = paletteBones.data[pi];
								if (b >= 0 && b < (int32)dollBoneToPalette.size())
								{
									dollBoneToPalette[(size_t)b] = (int32)pi;
								}
							}
							for (int32 b = 0; b < (int32)bones.nElements; b++)
							{
								if (dollBoneToPalette[(size_t)b] >= 0) continue;
								int32 cur = (b < (int32)foldTargets.size()) ? foldTargets[(size_t)b] : b;
								int32 guard = 0;
								while (cur >= 0 && cur < (int32)bones.nElements && dollBoneToPalette[(size_t)cur] < 0 && guard < 64)
								{
									cur = bones.data[cur].parentBoneId;
									guard++;
								}
								dollBoneToPalette[(size_t)b] = (cur >= 0 && cur < (int32)bones.nElements && dollBoneToPalette[(size_t)cur] >= 0)
									? dollBoneToPalette[(size_t)cur]
									: 0;
							}
							useGpuSkin = true;
						}
					}
					catch (IException&)
					{
						useGpuSkin = false;
					}
				}

				Strings::Format(meshName, "%s.armour", ownerName.c_str());
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(meshName.c_str()));

				for (int32 ti = 0; ti < triCount; ti++)
				{
					const ArmourTriangle& t = bindMesh.tris[(size_t)ti];
					int32 idx[3] = { t.a, t.b, t.c };
					Graphics::ObjectVertex ov[3];
					Graphics::BoneWeights bw[3];
					for (int32 k = 0; k < 3; k++)
					{
						const ArmourVertex& av = bindMesh.verts[(size_t)idx[k]];
						ov[k].position = av.pos;
						ov[k].normal = av.nrm;
						ov[k].uv = Vec2{ 0.0f, 0.0f };
						ov[k].material = Graphics::MaterialVertexData::Untextured(av.colour, av.gloss);
						// Bare metal: colour slice -2 tells g.object.ps to write metalness 1. -1 is untextured and not metal
						if (av.metal) ov[k].material.txColourId = Graphics::TextureSliceId(-2);

						if (useGpuSkin)
						{
							for (int32 j = 0; j < Graphics::BoneWeights::MAX_BONES_PER_VERTEX; j++)
							{
								int32 db = av.weights.bone[j];
								int32 pal = (db >= 0 && db < (int32)dollBoneToPalette.size()) ? dollBoneToPalette[(size_t)db] : 0;
								bw[k].index[j] = (uint16)max(pal, 0);
								bw[k].weight[j] = av.weights.weight[j];
							}
						}
					}
					mb.AddTriangle(ov[0], ov[1], ov[2]);
					if (useGpuSkin)
					{
						mb.AddBoneWeights(bw[0], bw[1], bw[2]);
					}
				}

				mb.End(!useGpuSkin, false);
				mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
				if (useGpuSkin)
				{
					mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
					mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);
				}

				AABB bounds;
				hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
				if (!hasMesh)
				{
					Destroy();
					return;
				}

				uploadedTriCount = triCount;
				gpuSkinned = useGpuSkin;

				if (!entityId || !platform.world.ECS.IsActive(entityId))
				{
					entityId = platform.world.ECS.NewROID();
					auto body = Components::API::ForIBodyComponent::Add(entityId);
					body->SetMeshByName(to_fstring(meshName.c_str()));
				}
				else if (auto body = Components::API::ForIBodyComponent::Get(entityId))
				{
					body->SetMeshByName(to_fstring(meshName.c_str()));
				}

				if (gpuSkinned)
				{
					auto armourSkel = Components::API::ForISkeletonComponent::Get(entityId);
					if (!armourSkel) armourSkel = Components::API::ForISkeletonComponent::Add(entityId);
					if (armourSkel) armourSkel->SharePaletteFrom(bodyId);
				}
				else if (auto armourSkel = Components::API::ForISkeletonComponent::Get(entityId))
				{
					armourSkel->SharePaletteFrom(Components::ROID());
				}

				FollowDollModel(bodyId, entityId);

				if (gpuSkinned)
				{
					// GPU owns the static skinned VB; drop CPU skinning buffers
					bindMesh.Clear();
					posedPos.clear();
					posedNrm.clear();
					usedBones.clear();
					boneToCompact.clear();
					skinMatrices.clear();
					return;
				}

				usedBones.clear();
				int32 maxBone = 0;
				for (const ArmourVertex& v : bindMesh.verts)
				{
					for (int32 k = 0; k < 4; k++)
					{
						if (v.weights.weight[k] > 0) maxBone = max(maxBone, v.weights.bone[k]);
					}
				}
				boneToCompact.assign((size_t)(maxBone + 1), -1);
				for (const ArmourVertex& v : bindMesh.verts)
				{
					for (int32 k = 0; k < 4; k++)
					{
						if (v.weights.weight[k] == 0) continue;
						int32 b = v.weights.bone[k];
						if (boneToCompact[(size_t)b] < 0)
						{
							boneToCompact[(size_t)b] = (int32)usedBones.size();
							usedBones.push_back(b);
						}
					}
				}
				skinMatrices.resize(usedBones.size());
				posedPos.resize((size_t)(triCount * 3));
				posedNrm.resize((size_t)(triCount * 3));
			}

			void RestoreHairMesh()
			{
				if (hairFiltered && hairEntity && platform.world.ECS.IsActive(hairEntity))
				{
					auto body = Components::API::ForIBodyComponent::Get(hairEntity);
					if (body && body->Mesh() == filteredHairMesh && hasSavedHairMesh)
					{
						body->SetMesh(savedHairMesh);
					}
				}
				hairFiltered = false;
				hairEntity = Components::ROID();
			}

			void ApplyHairOcclusion(const Components::ROID* appendageIds, int32 appendageCount, const DollSettings& doll, const ArmourSettings& settings, const HeadMetrics* hm, Vec3 fwd, Vec3 left)
			{
				HairCover cover;
				bool want = hm && HairCoverFromHeadwear(*hm, fwd, left, settings.headwear, OUT cover);
				if (!want)
				{
					RestoreHairMesh();
					return;
				}

				Components::ROID found;
				const ISubModel* hairSub = nullptr;
				for (int32 i = 0; appendageIds && i < appendageCount; i++)
				{
					if (!appendageIds[i] || !platform.world.ECS.IsActive(appendageIds[i])) continue;
					auto skel = Components::API::ForISkeletonComponent::Get(appendageIds[i]);
					auto* sub = skel ? skel->DollSubModel() : nullptr;
					if (!sub || !sub->Name()) continue;
					// The doll format names the hair sub model Hair
					if (Strings::EqI(sub->Name(), "Hair"))
					{
						found = appendageIds[i];
						hairSub = sub;
						break;
					}
				}
				if (!found || !hairSub || hairSub->GetLODCount() <= 0)
				{
					RestoreHairMesh();
					return;
				}

				auto body = Components::API::ForIBodyComponent::Get(found);
				if (!body)
				{
					RestoreHairMesh();
					return;
				}

				if (hairFiltered && hairEntity == found && body->Mesh() == filteredHairMesh && hasSavedHairMesh)
				{
					// keep the saved original
				}
				else
				{
					savedHairMesh = body->Mesh();
					hasSavedHairMesh = true;
				}

				const ILod& lod = hairSub->Lod(0);
				auto vertices = lod.GetVertexArray();

				cstr helpers = "";
				for (int32 i = 0; i < doll.skinFoldCount; i++)
				{
					if (Strings::EqI(doll.skinFolds[i].subModel.c_str(), hairSub->Name())) helpers = doll.skinFolds[i].helperBones.c_str();
				}
				auto bones = hairSub->GetBoneArray();
				std::vector<int32> foldTargets((size_t)bones.nElements);
				if (helpers && helpers[0])
				{
					(void)MapSkinFolds(bones, helpers, foldTargets.data(), (int32)foldTargets.size());
				}
				else
				{
					foldTargets.clear();
				}
				AutoFree<ISubModelSkin> skin = foldTargets.empty()
					? BuildSubModelSkin(lod, (int32)bones.nElements, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY)
					: BuildSubModelSkin(lod, (int32)bones.nElements, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, { foldTargets.data(), foldTargets.size() });
				auto weights = skin ? skin->VertexWeights() : ArrayInternal<SkinWeights4>{ nullptr, 0 };

				std::vector<std::vector<int32>> pieces;
				BuildUncoveredPieces(cover, pieces);

				Strings::Format(hairMeshName, "%s.hair.occluded", ownerName.c_str());
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(hairMeshName.c_str()));

				std::vector<uint32> sectionFirst;
				std::vector<uint32> sectionCount;
				uint32 emitted = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					sectionFirst.push_back(emitted);
					uint32 before = emitted;
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t ti = 0; ti < triangles.nElements; ti++)
					{
						Geometry::Triangle t = triangles.data[ti];
						HairVertex tri[3];
						int32 idx[3] = { (int32)t.A, (int32)t.B, (int32)t.C };
						for (int k = 0; k < 3; k++)
						{
							const Vertex& src = vertices.data[idx[k]];
							tri[k].position = src.position;
							tri[k].normal = src.normal;
							tri[k].uv = src.uv;
							if (weights.data && idx[k] >= 0 && (size_t)idx[k] < weights.nElements)
							{
								tri[k].weights = ToHairBoneWeights(weights.data[idx[k]]);
							}
						}
						for (int k = 0; k < 3; k++)
						{
							if (HairPointCovered(cover, pieces, tri[k].position))
							{
								tri[k].position = FlattenHairToScalp(tri[k].position, *hm, fwd, left);
							}
						}
						Graphics::ObjectVertex ov[3];
						for (int k = 0; k < 3; k++)
						{
							ov[k].position = tri[k].position;
							ov[k].normal = tri[k].normal;
							ov[k].uv = tri[k].uv;
							ov[k].material = Graphics::MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.1f);
						}
						mb.AddTriangle(ov[0], ov[1], ov[2]);
						mb.AddBoneWeights(tri[0].weights, tri[1].weights, tri[2].weights);
						emitted += 3;
					}
					sectionCount.push_back(emitted - before);
				}

				mb.End(false, false);
				mb.SetSpecialAmbientShader(to_fstring(hairMeshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(hairMeshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

				ID_SYS_MESH meshIdLocal;
				AABB bounds;
				if (!mb.TryGetByName(hairMeshName.c_str(), OUT meshIdLocal, OUT bounds))
				{
					RestoreHairMesh();
					return;
				}
				filteredHairMesh = meshIdLocal;

				int32 nSections = lod.GetSectionCount();
				std::vector<RAL::RALMeshSection> sections((size_t)nSections);
				for (int32 s = 0; s < nSections; s++)
				{
					sections[(size_t)s].firstVertex = sectionFirst[(size_t)s];
					sections[(size_t)s].vertexCount = sectionCount[(size_t)s];
				}
				auto& renderer = platform.graphics.renderer;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					auto& src = doll.sections[i];
					if (!Strings::EqI(src.subModel.c_str(), hairSub->Name()) || src.index < 0 || src.index >= nSections) continue;
					RAL::RALMeshSection& section = sections[(size_t)src.index];
					try
					{
						Dolls::Texturing::SectionMaps maps;
						if (src.colour.length() > 0 && HairAssetExists(platform, src.colour.c_str()))
						{
							maps.hasColour = true;
							maps.alphaClip = src.alphaClip;
							section.colour = renderer.Textures().LoadDDSTexture(src.colour.c_str());
							if (src.normal.length() > 0 && HairAssetExists(platform, src.normal.c_str()))
							{
								maps.hasNormal = true;
								section.normal = renderer.Textures().LoadDDSTexture(src.normal.c_str());
							}
							if (src.srmf.length() > 0 && HairAssetExists(platform, src.srmf.c_str()))
							{
								maps.hasSRMF = true;
								section.srmf = renderer.Textures().LoadDDSTexture(src.srmf.c_str());
							}
							if (src.hairTangent.length() > 0 && HairAssetExists(platform, src.hairTangent.c_str()))
							{
								maps.hasHairTangent = true;
								section.hairTangent = renderer.Textures().LoadDDSTexture(src.hairTangent.c_str());
							}
							cstr pixelShader = Dolls::Texturing::GetSectionPixelShader(maps);
							if (pixelShader) section.psAmbientShader = renderer.Shaders().CreatePixelShader(pixelShader);
							section.isAlphaClipped = maps.alphaClip;
						}
					}
					catch (IException&)
					{
					}
					section.isTwoSided = src.twoSided;
					section.isHidden = src.hidden;
				}
				renderer.Meshes().SetMeshSections(filteredHairMesh, sections.data(), (uint32)sections.size());

				body->SetMesh(filteredHairMesh);
				hairEntity = found;
				hairFiltered = true;
			}

		public:
			ArmourRig(Platform& _platform, cstr _ownerName) : platform(_platform), ownerName(_ownerName ? _ownerName : "armour") {}

			~ArmourRig()
			{
				Destroy();
			}

			void Free() override
			{
				delete this;
			}

			bool IsCreated() const override
			{
				return entityId && hasMesh && uploadedTriCount > 0;
			}

			Components::ROID EntityId() const override
			{
				return IsCreated() ? entityId : Components::ROID();
			}

			Components::ROID MailEntityId() const override
			{
				return mail ? mail->EntityId() : Components::ROID();
			}

			bool TryGetShieldGrip(OUT ShieldGrip& grip) const override
			{
				if (!hasShieldGrip) return false;
				grip = shieldGrip;
				return true;
			}

			void Destroy() override
			{
				RestoreHairMesh();
				if (mail) mail->Destroy();
				DeprecateEntity();
				meshId = ID_SYS_MESH();
				hasMesh = false;
				uploadedTriCount = 0;
				gpuSkinned = false;
				hasShieldGrip = false;
				shieldGrip = ShieldGrip{};
				bindMesh.Clear();
				posedPos.clear();
				posedNrm.clear();
				usedBones.clear();
				boneToCompact.clear();
				skinMatrices.clear();
			}

			void Build(Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, const DollSettings& doll, const ArmourSettings& settings, bool allowShield = true, const MailFootwearClip& footwearClip = MailFootwearClip{}) override
			{
				if (!settings.AnyEnabled() || !bodyId)
				{
					Destroy();
					return;
				}

				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* bodySubModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!bodySubModel || !pose || bodySubModel->GetLODCount() <= 0)
				{
					Destroy();
					return;
				}

				std::vector<const ISubModel*> appendages;
				for (int32 i = 0; appendageIds && i < appendageCount; i++)
				{
					if (!appendageIds[i]) continue;
					auto appSkel = Components::API::ForISkeletonComponent::Get(appendageIds[i]);
					if (appSkel && appSkel->DollSubModel())
					{
						appendages.push_back(appSkel->DollSubModel());
					}
				}

				Vec3 fwd = SafeNormalize(doll.modelForward, Vec3{ 1, 0, 0 });
				Vec3 left = SafeNormalize(Cross(Vec3{ 0, 0, 1 }, fwd), Vec3{ 0, 1, 0 });

				std::vector<int32> foldTargets;
				BuildFoldTargets(*bodySubModel, doll, foldTargets);

				bindMesh.Clear();

				HeadMetrics hairHead;
				bool haveHairHead = false;
				if (settings.headwear.type != EHeadwearType::None)
				{
					HeadMetrics hm;
					MeasureHead(*bodySubModel, appendages, *pose, doll, fwd, left, OUT hm);
					if (hm.valid)
					{
						hairHead = hm;
						haveHairHead = true;
						switch (settings.headwear.type)
						{
						case EHeadwearType::Bowler:
							BuildBowlerOrTopHat(bindMesh, hm, fwd, left, settings.headwear, false);
							break;
						case EHeadwearType::TopHat:
							BuildBowlerOrTopHat(bindMesh, hm, fwd, left, settings.headwear, true);
							break;
						case EHeadwearType::Armet:
							bindMesh.markMetal = true;
							BuildArmet(bindMesh, hm, fwd, left, settings);
							break;
						case EHeadwearType::Bascinet:
							bindMesh.markMetal = true;
							BuildBascinet(bindMesh, hm, fwd, left, settings);
							break;
						case EHeadwearType::PokeBonnet:
						case EHeadwearType::SpoonBonnet:
						case EHeadwearType::CapoteBonnet:
							BuildVictorianBonnet(bindMesh, hm, fwd, left, settings.headwear);
							break;
						default:
							break;
						}
					}
				}

				bindMesh.markMetal = false;
				BuildCuirass(bindMesh, *bodySubModel, *pose, foldTargets, doll, fwd, left, settings);
				bindMesh.markMetal = true;
				BuildLegArmour(bindMesh, *bodySubModel, *pose, foldTargets, doll, fwd, settings);
				BuildArmArmour(bindMesh, *bodySubModel, *pose, foldTargets, doll, fwd, settings);
				bindMesh.markMetal = true;
				BuildGauntlets(bindMesh, *bodySubModel, *pose, foldTargets, doll, fwd, settings);
				size_t wornArmourTriCount = bindMesh.tris.size();

				hasShieldGrip = false;
				shieldGrip = ShieldGrip{};
				if (allowShield)
				{
					BuildShield(bindMesh, *bodySubModel, *pose, doll, fwd, left, settings, OUT shieldGrip, OUT hasShieldGrip);
				}

				ApplyHairOcclusion(appendageIds, appendageCount, doll, settings, haveHairHead ? &hairHead : nullptr, fwd, left);

				// The mail is placed after the worn plate armour is built, so that sprites the plates cover by more than 85% can be left out.
				// Only the triangles before the shield are worn armour: a held shield does not hide mail
				MailArmourOccluders occluders;
				occluders.positions.reserve(wornArmourTriCount * 3);
				occluders.bones.reserve(wornArmourTriCount);
				for (size_t ti = 0; ti < wornArmourTriCount; ti++)
				{
					const ArmourTriangle& t = bindMesh.tris[ti];
					int32 idx[3] = { t.a, t.b, t.c };
					int32 bones[3] = { -1, -1, -1 };
					for (int32 k = 0; k < 3; k++)
					{
						const SkinWeights4& w = bindMesh.verts[(size_t)idx[k]].weights;
						int32 best = -1;
						int32 bestW = -1;
						for (int32 j = 0; j < 4; j++)
						{
							if (w.weight[j] > 0 && (int32)w.weight[j] > bestW) { bestW = (int32)w.weight[j]; best = w.bone[j]; }
						}
						bones[k] = best;
						occluders.positions.push_back(bindMesh.verts[(size_t)idx[k]].pos);
					}
					int32 bone = bones[0];
					if (bones[1] == bones[2]) bone = bones[1];
					occluders.bones.push_back(bone);
				}

				if (!mail) mail = CreateMailRig(platform, ownerName.c_str());
				mail->Build(bodyId, doll, settings, footwearClip, &occluders);

				UploadBindMesh(bodyId, *bodySubModel, foldTargets);
				if (IsCreated())
				{
					Update(bodyId);
				}
			}

			void Update(Components::ROID bodyId) override
			{
				if (mail) mail->Update(bodyId);
				if (!IsCreated() || !bodyId) return;
				FollowDollModel(bodyId, entityId);
				if (gpuSkinned) return;

				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return;

				int32 boneCount = pose->BoneCount();
				for (size_t i = 0; i < usedBones.size(); i++)
				{
					int32 b = usedBones[i];
					skinMatrices[i] = (b >= 0 && b < boneCount) ? pose->GetSkinMatrix(b) : Matrix4x4::Identity();
				}

				std::vector<Vec3> skinnedPos(bindMesh.verts.size());
				std::vector<Vec3> skinnedNrm(bindMesh.verts.size());
				constexpr float INV_W = 1.0f / 65535.0f;

				for (size_t vi = 0; vi < bindMesh.verts.size(); vi++)
				{
					const ArmourVertex& v = bindMesh.verts[vi];
					Vec3 p{ 0, 0, 0 };
					Vec3 n{ 0, 0, 0 };
					for (int32 k = 0; k < 4; k++)
					{
						uint16 w16 = v.weights.weight[k];
						if (w16 == 0) continue;
						float wf = (float)w16 * INV_W;
						int32 ci = boneToCompact[(size_t)v.weights.bone[k]];
						const Matrix4x4& m = skinMatrices[(size_t)ci];
						p += MatMulPoint(m, v.pos) * wf;
						n += MatMulDir(m, v.nrm) * wf;
					}
					skinnedPos[vi] = p;
					skinnedNrm[vi] = SafeNormalize(n, v.nrm);
				}

				int32 triCount = (int32)bindMesh.tris.size();
				for (int32 ti = 0; ti < triCount; ti++)
				{
					const ArmourTriangle& t = bindMesh.tris[(size_t)ti];
					size_t o = (size_t)(ti * 3);
					posedPos[o + 0] = skinnedPos[(size_t)t.a];
					posedPos[o + 1] = skinnedPos[(size_t)t.b];
					posedPos[o + 2] = skinnedPos[(size_t)t.c];
					posedNrm[o + 0] = skinnedNrm[(size_t)t.a];
					posedNrm[o + 1] = skinnedNrm[(size_t)t.b];
					posedNrm[o + 2] = skinnedNrm[(size_t)t.c];
				}

				if (!posedPos.empty())
				{
					platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, posedPos.data(), posedNrm.data(), (uint32)posedPos.size());
				}
			}
		};
	}

	IArmourRig* CreateArmourRig(Platform& platform, cstr ownerName)
	{
		return new ArmourRig(platform, ownerName);
	}
}
