// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Form-fitting tights (and future bodies/leotards) behind ITightsGeometry (rococo.apparel.h):
// reuses the character's LOD 0 skinned leg and lower-torso mesh, adds an extruded banded waist with crisp boned riser seams,
// hides the covered lower body and underwear, and supports per-triangle/quad/ring/column painting.

#include <rococo.apparel.bodywear.h>
#include <rococo.apparel.covered.h>
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include "rococo.apparel.internal.h"
#include <rococo.dolls.skinning.h>
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>

namespace Rococo::Apparel
{
	namespace
	{
		constexpr float TIGHTS_SKIN_CLEARANCE = 0.0004f; // 0.4 mm outside the body mesh: zero z-fighting when body is shown in debugger
		constexpr float TIGHTS_RING_HALF_BAND = 0.015f;  // +/- 1.5 cm height band for Ring paint fill
		constexpr float TIGHTS_COL_COS_LIMIT = 0.978f;   // +/- 12 deg azimuthal band for Column paint fill
		constexpr float TIGHTS_TOP_BAND_OVERLAP = 0.008f; // The top of the waistband is cut on a level plane this far above the highest point of the jagged top edge

		const RGBAb TIGHTS_FALLBACK_SKIN(222, 184, 160, 0);

		uint64 MakeDirectedEdgeKey(int32 a, int32 b)
		{
			return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
		}

		uint64 MakeUndirectedEdgeKey(int32 a, int32 b)
		{
			if (a > b) std::swap(a, b);
			return ((uint64)(uint32)a << 32) | (uint64)(uint32)b;
		}

		// Blends two sets of 4 palette skin weights, keeping the four heaviest palette entries, weights summing to 65535
		CoveredBodyBoneWeights BlendSkinWeights(const CoveredBodyBoneWeights& a, const CoveredBodyBoneWeights& b, float s)
		{
			int32 bones[8];
			float ws[8];
			int32 count = 0;
			auto add = [&](const CoveredBodyBoneWeights& src, float f)
			{
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					float w = (float)src.weight[k] * f;
					if (w <= 0.0f) continue;
					int32 bone = (int32)src.index[k];
					int32 at = -1;
					for (int j = 0; j < count; j++) if (bones[j] == bone) { at = j; break; }
					if (at < 0) { at = count++; bones[at] = bone; ws[at] = 0.0f; }
					ws[at] += w;
				}
			};
			add(a, 1.0f - s);
			add(b, s);
			for (int i = 0; i < count; i++)
			{
				for (int j = i + 1; j < count; j++)
				{
					if (ws[j] > ws[i]) { std::swap(ws[i], ws[j]); std::swap(bones[i], bones[j]); }
				}
			}
			CoveredBodyBoneWeights r;
			int32 keep = min(count, (int32)CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX);
			float sum = 0.0f;
			for (int i = 0; i < keep; i++) sum += ws[i];
			int32 total = 0;
			for (int i = 0; i < keep; i++)
			{
				r.index[i] = (uint16)bones[i];
				int32 q = sum > 0.0f ? (int32)(ws[i] / sum * 65535.0f + 0.5f) : 0;
				r.weight[i] = (uint16)q;
				total += q;
			}
			if (keep > 0) r.weight[0] = (uint16)clamp((int32)r.weight[0] + 65535 - total, 0, 65535);
			return r;
		}

		RGBAb BlendRgb(RGBAb a, RGBAb b, float t)
		{
			float s = clamp(t, 0.0f, 1.0f);
			auto ch = [s](uint8 ca, uint8 cb) -> uint8
			{
				return (uint8)clamp((int32)(ca + (cb - ca) * s + 0.5f), 0, 255);
			};
			return RGBAb(ch(a.red, b.red), ch(a.green, b.green), ch(a.blue, b.blue), 0);
		}
	}

	class TightsGeometry final : public ITightsGeometry
	{
		struct StoredCorner
		{
			Vec3 position{ 0, 0, 0 };
			Vec3 normal{ 0, 0, 1 };
			Vec3 pushNormal{ 0, 0, 1 }; // Outward body normal, also for waistband risers whose shading normal is split
			Vec2 uv{ 0, 0 };
			CoveredBodyBoneWeights boneWeights;
		};

		struct TriMeta
		{
			ETightsLayer layer = ETightsLayer::Legs;
			int32 bodyVert[3] = { -1, -1, -1 }; // Original LOD 0 body vertex indices (-1 for synthetic riser vertices)
			Vec3 bindCentroid{ 0, 0, 0 };
			Vec3 bindNormal{ 0, 0, 1 };
			float bindHeight = 0.0f;
			int8 side = 0; // -1 right leg, 0 pelvis/waist, +1 left leg
			Vec2 radialDir{ 1, 0 }; // Unit horizontal direction from leg/torso axis for Column fill
		};

		bool isBuilt = false;
		float bodysuitThickness = 0.0f; // Metres added to every tights corner so the tights clear the mesh bodysuit
		// PaletteBones()[i] is the doll bone of palette entry i. The bone indices in bindCorners are palette indices, as BuildSubModelSkin writes them for the GPU
		std::vector<int32> paletteBones;
		float waistHeight = 0.0f;
		Vec3 upAxis{ 0, 0, 1 };
		Vec3 forwardAxis{ 1, 0, 0 };
		Vec3 leftAxis{ 0, 1, 0 };

		std::vector<StoredCorner> bindCorners; // 3 * triCount
		std::vector<TriMeta> triMeta;          // triCount
		std::vector<uint8> triLayers;          // triCount (uint8 of ETightsLayer)
		std::vector<uint8> coveredBodyTriangles;

		std::vector<Vec3> posedPositions;
		std::vector<Vec3> posedNormals;
		std::vector<Vec2> posedUVs;

		std::unordered_map<int32, RGBAb> paintedTriangles;

		// An edge of the level top rim of the top band, on the body surface. Its corners may be cut points between body vertices
		struct TopRimEdge
		{
			Vec3 pa{ 0, 0, 0 };
			Vec3 pb{ 0, 0, 0 };
			Vec3 na{ 0, 0, 1 };
			Vec3 nb{ 0, 0, 1 };
			Vec2 uva{ 0, 0 };
			Vec2 uvb{ 0, 0 };
			CoveredBodyBoneWeights wa;
			CoveredBodyBoneWeights wb;
		};

		void SyncPosedFromBind()
		{
			size_t n = bindCorners.size();
			posedPositions.resize(n);
			posedNormals.resize(n);
			posedUVs.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				posedPositions[i] = bodysuitThickness != 0.0f ? (bindCorners[i].position + bindCorners[i].pushNormal * bodysuitThickness) : bindCorners[i].position;
				posedNormals[i] = bindCorners[i].normal;
				posedUVs[i] = bindCorners[i].uv;
			}
		}

		RGBAb CornerColourForTriangle(int32 triIdx, const TightsSettings& settings, const GarmentMaterial& baseMat, bool sheerShader) const
		{
			RGBAb rgb = baseMat.colour;
			auto it = paintedTriangles.find(triIdx);
			if (it != paintedTriangles.end())
			{
				rgb = it->second;
			}

			ETightsLayer layer = (triIdx >= 0 && triIdx < (int32)triMeta.size()) ? triMeta[(size_t)triIdx].layer : ETightsLayer::Legs;
			// The waistband is always opaque so the top edge stays crisp
			float sheer = (layer == ETightsLayer::Legs) ? clamp(settings.sheerness, 0.0f, 1.0f) : 0.0f;

			if (sheerShader)
			{
				uint8 sheerByte = (uint8)clamp((int32)(sheer * 255.0f + 0.5f), 0, 255);
				return RGBAb(rgb.red, rgb.green, rgb.blue, sheerByte);
			}
			else
			{
				// CPU fallback when g.tights.ps is not compiled: blend with neutral skin tone and keep alpha 0 (flat colour)
				float opacity = 1.0f - sheer;
				return BlendRgb(TIGHTS_FALLBACK_SKIN, rgb, opacity);
			}
		}

	public:
		bool IsBuilt() const override { return isBuilt; }

		void Clear() override
		{
			isBuilt = false;
			waistHeight = 0.0f;
			bindCorners.clear();
			paletteBones.clear();
			triMeta.clear();
			triLayers.clear();
			coveredBodyTriangles.clear();
			posedPositions.clear();
			posedNormals.clear();
			posedUVs.clear();
		}

		void Build(const DollApparelSource& doll, cstr foldHelpers, uint32 bonePaletteCapacity, const TightsSettings& settings, const uint8* excludedBodyTriangles, int32 excludedCount, const uint8* hiddenFootTriangles, int32 hiddenFootCount) override
		{
			Clear();
			if (!doll.body)
			{
				Throw(0, "ITightsGeometry::Build: the tights cannot be made because the doll has no body sub model");
			}
			if (!doll.pose)
			{
				Throw(0, "ITightsGeometry::Build: the tights cannot be made because the body %s has no pose", doll.body->Name());
			}
			if (doll.body->GetLODCount() <= 0)
			{
				Throw(0, "ITightsGeometry::Build: the body %s has no LOD", doll.body->Name());
			}

			ApparelProfileScope tightsBuildScope(EApparelProfileSlot::GenTights);
			ApparelProfilePhase tightsPhase;
			auto* subModel = doll.body;
			auto* pose = doll.pose;
			auto& lod = subModel->Lod(0);
			auto bones = subModel->GetBoneArray();

			// 1. Measure the doll model-agnostically from its body capsules
			BindDollTailoring bindBody;
			for (int32 i = 0; doll.capsules && i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
			{
				auto& c = doll.capsules[i];
				int32 from = FindBoneByName(bones, c.from.c_str());
				int32 to = FindBoneByName(bones, c.to.c_str());
				if (from < 0 || to < 0)
				{
					Throw(0, "The tights of body %s: (BodyCapsule (Name %s) ...): skeleton has no bone %s",
						subModel->Name(), c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());
				}
				Tailor::TailorCapsule cap;
				cap.a = pose->GetBindWorld(from).GetPosition() + c.fromOffset;
				cap.b = pose->GetBindWorld(to).GetPosition() + c.toOffset;
				cap.radius = c.radius;
				cap.part = ToTailorPart(c.part);
				bindBody.capsules.push_back(cap);
			}
			bindBody.forward = NormalizeOr(doll.modelForward, Vec3{ 1, 0, 0 });
			bindBody.up = Vec3{ 0, 0, 1 };

			AutoFree<Tailor::ITailorSupervisor> tailor(Tailor::CreateTailor());
			Tailor::TailorMeasurements measurements;
			if (!tailor->TryMeasure(bindBody, measurements))
			{
				Throw(0, "The tights of body %s: doll file has no Torso capsule to measure", subModel->Name());
			}
			Tailor::TrousersMeasurements tm;
			if (!Tailor::TryMeasureTrousers(bindBody, measurements, tm))
			{
				Throw(0, "The tights of body %s: doll file has no Thigh capsules on both sides", subModel->Name());
			}

			upAxis = measurements.up;
			forwardAxis = measurements.forward;
			leftAxis = measurements.left;
			waistHeight = tm.waistHeight;

			float bandHeight = clamp(settings.waistBandHeightMm, 10.0f, 60.0f) * 0.001f;
			float bandThick = clamp(settings.waistBandThicknessMm, 0.5f, 5.0f) * 0.001f;
			float bandBottomH = waistHeight - bandHeight;

			// Future Leotard extension point: raise upperCutoffH toward measurements.chestHeight / shoulderHeight and keep Torso triangles below it
			float upperCutoffH = waistHeight;

			// 2. Build folded 4-bone skin weights identical to the body's own covered skin
			std::vector<int32> foldTargets(bones.nElements);
			AutoFree<Dolls::Skinning::ISubModelSkin> skin;
			try
			{
				(void)Dolls::Skinning::MapSkinFolds(bones, foldHelpers ? foldHelpers : "", foldTargets.data(), (int32)foldTargets.size());
				skin = Dolls::Skinning::BuildSubModelSkin(lod, (int32)bones.nElements, bonePaletteCapacity, { foldTargets.data(), foldTargets.size() });
			}
			catch (IException& ex)
			{
				Throw(ex.ErrorCode(), "ITightsGeometry::Build: skin of body %s could not be built: %s", subModel->Name(), ex.Message());
			}
			auto weights = skin->VertexWeights();
			auto pb = skin->PaletteBones();
			paletteBones.assign(pb.data, pb.data + pb.nElements);
			auto toWeights = [](const Dolls::Skinning::SkinWeights4& w)
			{
				CoveredBodyBoneWeights r;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					r.index[k] = (uint16)w.bone[k];
					r.weight[k] = w.weight[k];
				}
				return r;
			};

			// 3. Gather LOD 0 body vertices and triangles in exact BuildCoveredBodySkin order
			auto vertices = lod.GetVertexArray();
			size_t nVerts = vertices.nElements;
			std::vector<Vec3> bodyPos(nVerts);
			std::vector<Vec3> smoothNormals(nVerts, Vec3{ 0, 0, 0 });
			for (size_t i = 0; i < nVerts; i++) bodyPos[i] = vertices.data[i].position;

			std::vector<Maths::Triangulation::IndexTriangle> bodyTris;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto tris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < tris.nElements; t++)
				{
					const auto& tri = tris.data[t];
					bodyTris.push_back(Maths::Triangulation::IndexTriangle{ tri.A, tri.B, tri.C });
					Vec3 e1 = bodyPos[(size_t)tri.B] - bodyPos[(size_t)tri.A];
					Vec3 e2 = bodyPos[(size_t)tri.C] - bodyPos[(size_t)tri.A];
					Vec3 fn = -Cross(e1, e2);
					smoothNormals[(size_t)tri.A] = smoothNormals[(size_t)tri.A] + fn;
					smoothNormals[(size_t)tri.B] = smoothNormals[(size_t)tri.B] + fn;
					smoothNormals[(size_t)tri.C] = smoothNormals[(size_t)tri.C] + fn;
				}
			}
			for (size_t i = 0; i < nVerts; i++)
			{
				smoothNormals[i] = NormalizeOr(smoothNormals[i], NormalizeOr(vertices.data[i].normal, Vec3{ 0, 0, 1 }));
			}

			size_t nBodyTris = bodyTris.size();
			coveredBodyTriangles.assign(nBodyTris, 0);
			if (nBodyTris == 0)
			{
				isBuilt = true;
				return;
			}

			std::vector<uint32> regions(nBodyTris, Tailor::BodyRegionMask::Any);
			Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, bodyPos.data(), (int32)nVerts, bodyTris.data(), (int32)nBodyTris, regions.data());

			const uint32 allowedMask = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg | Tailor::BodyRegionMask::Torso;
			const uint32 excludedMask = Tailor::BodyRegionMask::LeftArm | Tailor::BodyRegionMask::RightArm | Tailor::BodyRegionMask::Head;

			// Helper to compute leg/torso radial direction for Column painter fill
			auto computeRadialAndSide = [&](cr_vec3 c, float h, ETightsLayer layer, OUT int8& outSide) -> Vec2
			{
				Vec3 axisPt = measurements.torsoAxis + upAxis * (h - Dot(measurements.torsoAxis, upAxis));
				outSide = 0;
				if (layer == ETightsLayer::Legs || h < tm.crotchHeight)
				{
					bool isLeft = Dot(c - measurements.torsoAxis, leftAxis) >= 0.0f;
					outSide = isLeft ? (int8)1 : (int8)-1;
					const auto& L = tm.legs[isLeft ? 0 : 1];
					float hipH = Dot(L.hip, upAxis);
					float kneeH = Dot(L.knee, upAxis);
					float ankleH = Dot(L.ankle, upAxis);
					if (h >= kneeH)
					{
						float u = clamp((hipH - h) / max(hipH - kneeH, 0.01f), 0.0f, 1.0f);
						axisPt = L.hip + (L.knee - L.hip) * u;
					}
					else
					{
						float u = clamp((kneeH - h) / max(kneeH - ankleH, 0.01f), 0.0f, 1.0f);
						axisPt = L.knee + (L.ankle - L.knee) * u;
					}
				}
				Vec3 d = c - axisPt;
				d = d - upAxis * Dot(d, upAxis);
				Vec2 r{ Dot(d, forwardAxis), Dot(d, leftAxis) };
				float lenSq = r.x * r.x + r.y * r.y;
				if (lenSq > 1.0e-10f)
				{
					float inv = 1.0f / sqrtf(lenSq);
					return Vec2{ r.x * inv, r.y * inv };
				}
				return Vec2{ 1.0f, 0.0f };
			};

			// When briefs/bodywear are worn over tights (excludedBodyTriangles is supplied), suppress the extruded
			// waistband, top band and risers and clip the tights cleanly to upperCutoffH at TIGHTS_SKIN_CLEARANCE
			// so the briefs overwrite the top cleanly without any protruding elastic band or sawtooth edge.
			const bool suppressWaistband = (excludedBodyTriangles != nullptr && excludedCount > 0);

			tightsPhase.Next(EApparelProfileSlot::GenTightsMeasureSkin);
			// 4. Extract covered tights triangles and record waistband directed edges for boned riser closure
			std::unordered_set<uint64> bandDirectedEdges;
			std::vector<std::pair<int32, int32>> bandEdgeList;
			std::vector<uint8> keptTri(nBodyTris, 0);
			std::vector<TopRimEdge> bottomRimEdges; // the level bottom edge of the waistband, on the body surface

			for (size_t t = 0; t < nBodyTris; t++)
			{
				uint32 reg = regions[t];
				if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;

				const auto& tri = bodyTris[t];
				const int32 idx[3] = { tri.a, tri.b, tri.c };

				if (suppressWaistband)
				{
					float h0 = Dot(bodyPos[(size_t)idx[0]], upAxis);
					float h1 = Dot(bodyPos[(size_t)idx[1]], upAxis);
					float h2 = Dot(bodyPos[(size_t)idx[2]], upAxis);
					float minH = min(h0, min(h1, h2));
					float maxH = max(h0, max(h1, h2));
					if (minH >= upperCutoffH) continue;

					// Only collapse body triangles completely below the level cut; straddling triangles keep the
					// body mesh visible above upperCutoffH while the clipped tights sit at TIGHTS_SKIN_CLEARANCE below it.
					if (maxH <= upperCutoffH)
					{
						coveredBodyTriangles[t] = 1;
						keptTri[t] = 1;
					}
					if ((int32)t < excludedCount && excludedBodyTriangles[t] != 0) continue;
					if (hiddenFootTriangles && (int32)t < hiddenFootCount && hiddenFootTriangles[t] != 0) continue;

					struct FlatCorner
					{
						Vec3 p{ 0, 0, 0 };
						Vec3 n{ 0, 0, 1 };
						Vec2 uv{ 0, 0 };
						CoveredBodyBoneWeights w;
						int32 bodyVert = -1;
						float h = 0.0f;
					};
					FlatCorner in[3];
					for (int k = 0; k < 3; k++)
					{
						size_t vi = (size_t)idx[k];
						in[k].p = bodyPos[vi];
						in[k].n = smoothNormals[vi];
						in[k].uv = vertices.data[vi].uv;
						in[k].w = toWeights(weights.data[vi]);
						in[k].bodyVert = idx[k];
						in[k].h = Dot(bodyPos[vi], upAxis);
					}

					std::vector<FlatCorner> poly;
					if (maxH <= upperCutoffH)
					{
						poly.push_back(in[0]);
						poly.push_back(in[1]);
						poly.push_back(in[2]);
					}
					else
					{
						for (int k = 0; k < 3; k++)
						{
							const FlatCorner& c0 = in[k];
							const FlatCorner& c1 = in[(k + 1) % 3];
							bool in0 = c0.h <= upperCutoffH;
							bool in1 = c1.h <= upperCutoffH;
							if (in0) poly.push_back(c0);
							if (in0 != in1)
							{
								float denom = c1.h - c0.h;
								float s = (fabsf(denom) > 1.0e-8f) ? clamp((upperCutoffH - c0.h) / denom, 0.0f, 1.0f) : 0.5f;
								FlatCorner cut;
								cut.p = c0.p + (c1.p - c0.p) * s;
								cut.p = cut.p + upAxis * (upperCutoffH - Dot(cut.p, upAxis));
								cut.n = NormalizeOr(c0.n + (c1.n - c0.n) * s, c0.n);
								cut.uv = c0.uv + (c1.uv - c0.uv) * s;
								cut.w = BlendSkinWeights(c0.w, c1.w, s);
								cut.bodyVert = -1;
								cut.h = upperCutoffH;
								poly.push_back(cut);
							}
						}
					}

					if (poly.size() >= 3)
					{
						bool whole = poly.size() == 3 && poly[0].bodyVert >= 0 && poly[1].bodyVert >= 0 && poly[2].bodyVert >= 0;
						for (size_t k = 1; k + 1 < poly.size(); k++)
						{
							const FlatCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
							if (Length(Cross(pc[1]->p - pc[0]->p, pc[2]->p - pc[0]->p)) < 1.0e-10f) continue;
							Vec3 p[3];
							for (int j = 0; j < 3; j++)
							{
								StoredCorner sc;
								sc.position = pc[j]->p + pc[j]->n * TIGHTS_SKIN_CLEARANCE;
								sc.normal = pc[j]->n;
								sc.pushNormal = pc[j]->n;
								sc.uv = pc[j]->uv;
								sc.boneWeights = pc[j]->w;
								bindCorners.push_back(sc);
								p[j] = sc.position;
							}
							TriMeta meta;
							meta.layer = ETightsLayer::Legs;
							if (whole)
							{
								for (int j = 0; j < 3; j++) meta.bodyVert[j] = poly[(size_t)j].bodyVert;
							}
							meta.bindCentroid = (p[0] + p[1] + p[2]) * (1.0f / 3.0f);
							meta.bindNormal = NormalizeOr(-Cross(p[1] - p[0], p[2] - p[0]), pc[0]->n);
							meta.bindHeight = Dot(meta.bindCentroid, upAxis);
							meta.radialDir = computeRadialAndSide(meta.bindCentroid, meta.bindHeight, ETightsLayer::Legs, OUT meta.side);
							triMeta.push_back(meta);
							triLayers.push_back((uint8)ETightsLayer::Legs);
						}
					}
					continue;
				}

				Vec3 c = (bodyPos[(size_t)tri.a] + bodyPos[(size_t)tri.b] + bodyPos[(size_t)tri.c]) * (1.0f / 3.0f);
				float h = Dot(c, upAxis);
				if (h > upperCutoffH) continue;

				coveredBodyTriangles[t] = 1;
				if (hiddenFootTriangles && (int32)t < hiddenFootCount && hiddenFootTriangles[t] != 0) continue;
				keptTri[t] = 1;

				// The bottom of the waistband is a level plane at bandBottomH. A kept triangle that crosses it is split there: the part above is
				// waistband, extruded by the band thickness, and the part below is legs, at the skin clearance. Whole triangles kept by centroid
				// height left a sawtooth boundary between the two layers, which showed as the jagged lower edge of the band
				{
					struct SplitCorner
					{
						Vec3 p{ 0, 0, 0 };  // On the body surface
						Vec3 n{ 0, 0, 1 };
						Vec2 uv{ 0, 0 };
						CoveredBodyBoneWeights w;
						int32 bodyVert = -1; // -1 for a point cut on the plane
						float h = 0.0f;
					};
					SplitCorner in[3];
					for (int k = 0; k < 3; k++)
					{
						size_t vi = (size_t)idx[k];
						in[k].p = bodyPos[vi];
						in[k].n = smoothNormals[vi];
						in[k].uv = vertices.data[vi].uv;
						in[k].w = toWeights(weights.data[vi]);
						in[k].bodyVert = idx[k];
						in[k].h = Dot(bodyPos[vi], upAxis);
					}

					// Keeps the part of the triangle where keepAbove ? h >= plane : h <= plane
					auto clipAtPlane = [&](float plane, bool keepAbove) -> std::vector<SplitCorner>
					{
						std::vector<SplitCorner> poly;
						for (int k = 0; k < 3; k++)
						{
							const SplitCorner& c0 = in[k];
							const SplitCorner& c1 = in[(k + 1) % 3];
							bool in0 = keepAbove ? c0.h >= plane : c0.h <= plane;
							bool in1 = keepAbove ? c1.h >= plane : c1.h <= plane;
							if (in0) poly.push_back(c0);
							if (in0 != in1)
							{
								float s = (plane - c0.h) / (c1.h - c0.h);
								SplitCorner cut;
								cut.p = c0.p + (c1.p - c0.p) * s;
								cut.p = cut.p + upAxis * (plane - Dot(cut.p, upAxis));
								cut.n = NormalizeOr(c0.n + (c1.n - c0.n) * s, c0.n);
								cut.uv = c0.uv + (c1.uv - c0.uv) * s;
								cut.w = BlendSkinWeights(c0.w, c1.w, s);
								cut.bodyVert = -1;
								cut.h = plane;
								poly.push_back(cut);
							}
						}
						return poly;
					};

					auto emitPoly = [&](const std::vector<SplitCorner>& poly, ETightsLayer polyLayer)
					{
						if (poly.size() < 3) return;
						float area = 0.0f;
						for (size_t k = 1; k + 1 < poly.size(); k++) area += Length(Cross(poly[k].p - poly[0].p, poly[k + 1].p - poly[0].p));
						if (area < 1.0e-10f) return;
						float offset = (polyLayer == ETightsLayer::Waistband) ? bandThick : TIGHTS_SKIN_CLEARANCE;
						bool whole = poly.size() == 3 && poly[0].bodyVert >= 0 && poly[1].bodyVert >= 0 && poly[2].bodyVert >= 0;
						for (size_t k = 1; k + 1 < poly.size(); k++)
						{
							const SplitCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
							Vec3 p[3];
							for (int j = 0; j < 3; j++)
							{
								StoredCorner sc;
								sc.position = pc[j]->p + pc[j]->n * offset;
								sc.normal = pc[j]->n;
								sc.pushNormal = pc[j]->n;
								sc.uv = pc[j]->uv;
								sc.boneWeights = pc[j]->w;
								bindCorners.push_back(sc);
								p[j] = sc.position;
							}
							TriMeta meta;
							meta.layer = polyLayer;
							if (whole)
							{
								for (int j = 0; j < 3; j++) meta.bodyVert[j] = poly[(size_t)j].bodyVert;
							}
							meta.bindCentroid = (p[0] + p[1] + p[2]) * (1.0f / 3.0f);
							meta.bindNormal = NormalizeOr(-Cross(p[1] - p[0], p[2] - p[0]), pc[0]->n);
							meta.bindHeight = Dot(meta.bindCentroid, upAxis);
							meta.radialDir = computeRadialAndSide(meta.bindCentroid, meta.bindHeight, polyLayer, OUT meta.side);
							triMeta.push_back(meta);
							triLayers.push_back((uint8)polyLayer);
						}

						if (polyLayer == ETightsLayer::Waistband)
						{
							for (size_t k = 0; k < poly.size(); k++)
							{
								const SplitCorner& c0 = poly[k];
								const SplitCorner& c1 = poly[(k + 1) % poly.size()];
								if (Length(c1.p - c0.p) < 1.0e-6f) continue;
								if (c0.bodyVert >= 0 && c1.bodyVert >= 0)
								{
									bandDirectedEdges.insert(MakeDirectedEdgeKey(c0.bodyVert, c1.bodyVert));
									bandEdgeList.push_back({ c0.bodyVert, c1.bodyVert });
								}
								else if (fabsf(c0.h - bandBottomH) < 1.0e-5f && fabsf(c1.h - bandBottomH) < 1.0e-5f)
								{
									// The level bottom edge of the waistband, closed later with a boned riser down to the legs
									TopRimEdge rim;
									rim.pa = c0.p; rim.pb = c1.p;
									rim.na = c0.n; rim.nb = c1.n;
									rim.uva = c0.uv; rim.uvb = c1.uv;
									rim.wa = c0.w; rim.wb = c1.w;
									bottomRimEdges.push_back(rim);
								}
							}
						}
					};

					bool anyAbove = in[0].h > bandBottomH || in[1].h > bandBottomH || in[2].h > bandBottomH;
					bool anyBelow = in[0].h < bandBottomH || in[1].h < bandBottomH || in[2].h < bandBottomH;
					if (anyAbove && anyBelow)
					{
						emitPoly(clipAtPlane(bandBottomH, true), ETightsLayer::Waistband);
						emitPoly(clipAtPlane(bandBottomH, false), ETightsLayer::Legs);
					}
					else
					{
						ETightsLayer polyLayer = anyAbove ? ETightsLayer::Waistband : ETightsLayer::Legs;
						emitPoly(clipAtPlane(bandBottomH, anyAbove), polyLayer);
					}
				}
			}

			tightsPhase.Next(EApparelProfileSlot::GenTightsExtract);
			// 4b. The top band. The top edge of the kept triangles is the boundary of triangles kept by their centroid height, so it is a sawtooth of
			// body triangle edges around the waist. The top band continues the waistband upward over that edge and onto the skin above it, from the body
			// triangles just above the edge, cut on a level plane a little above the highest point of the sawtooth, so the visible top edge is level.
			// The band is extruded like the waistband and uses the same palette skin weights, so it follows the corrected palette-to-bone posing
			std::vector<TopRimEdge> topRimEdges;
			std::unordered_set<uint64> bandTriEdges; // directed body-vertex edges of the top band triangles
			if (!suppressWaistband)
			{
				std::unordered_map<uint64, int32> keptEdgeOwner; // directed edge of a kept triangle -> that triangle
				for (size_t t = 0; t < nBodyTris; t++)
				{
					if (!keptTri[t]) continue;
					const auto& tri = bodyTris[t];
					keptEdgeOwner[MakeDirectedEdgeKey(tri.a, tri.b)] = (int32)t;
					keptEdgeOwner[MakeDirectedEdgeKey(tri.b, tri.c)] = (int32)t;
					keptEdgeOwner[MakeDirectedEdgeKey(tri.c, tri.a)] = (int32)t;
				}

				auto allowedTri = [&](size_t t) -> bool
				{
					uint32 reg = regions[t];
					return (reg & allowedMask) != 0 && (reg & excludedMask) == 0;
				};

				auto vertHeight = [&](int32 v) -> float { return Dot(bodyPos[(size_t)v], upAxis); };

				// Top edge triangles: non-kept allowed triangles that share an edge with a kept triangle across its top edge
				std::vector<uint8> topEdgeTri(nBodyTris, 0);
				float highestEdgeH = -1.0e30f;
				bool hasTopEdge = false;
				for (size_t t = 0; t < nBodyTris; t++)
				{
					if (keptTri[t] || !allowedTri(t)) continue;
					const auto& tri = bodyTris[t];
					const int32 idx[3] = { tri.a, tri.b, tri.c };
					for (int e = 0; e < 3; e++)
					{
						auto it = keptEdgeOwner.find(MakeDirectedEdgeKey(idx[(e + 1) % 3], idx[e]));
						if (it == keptEdgeOwner.end()) continue;
						topEdgeTri[t] = 1;
						hasTopEdge = true;
						highestEdgeH = max(highestEdgeH, max(vertHeight(idx[e]), vertHeight(idx[(e + 1) % 3])));
						// The kept triangle across the edge may rise above the edge itself
						const auto& kt = bodyTris[(size_t)it->second];
						highestEdgeH = max(highestEdgeH, max(vertHeight(kt.a), max(vertHeight(kt.b), vertHeight(kt.c))));
					}
				}

				if (hasTopEdge)
				{
					float topPlaneH = highestEdgeH + TIGHTS_TOP_BAND_OVERLAP;

					// Triangles above the top edge that reach below the plane, joined to the top edge through shared vertices
					std::unordered_map<int32, std::vector<int32>> vertTris;
					for (size_t t = 0; t < nBodyTris; t++)
					{
						if (keptTri[t] || !allowedTri(t)) continue;
						const auto& tri = bodyTris[t];
						if (min(vertHeight(tri.a), min(vertHeight(tri.b), vertHeight(tri.c))) >= topPlaneH) continue;
						vertTris[tri.a].push_back((int32)t);
						vertTris[tri.b].push_back((int32)t);
						vertTris[tri.c].push_back((int32)t);
					}

					std::vector<uint8> bandTri(nBodyTris, 0);
					std::vector<int32> stack;
					for (size_t t = 0; t < nBodyTris; t++)
					{
						if (topEdgeTri[t]) { bandTri[t] = 1; stack.push_back((int32)t); }
					}
					while (!stack.empty())
					{
						int32 t = stack.back();
						stack.pop_back();
						const auto& tri = bodyTris[(size_t)t];
						const int32 idx[3] = { tri.a, tri.b, tri.c };
						for (int k = 0; k < 3; k++)
						{
							auto it = vertTris.find(idx[k]);
							if (it == vertTris.end()) continue;
							for (int32 n : it->second)
							{
								if (bandTri[(size_t)n]) continue;
								bandTri[(size_t)n] = 1;
								stack.push_back(n);
							}
						}
					}

					struct BandCorner
					{
						Vec3 p{ 0, 0, 0 };  // On the body surface
						Vec3 n{ 0, 0, 1 };
						Vec2 uv{ 0, 0 };
						CoveredBodyBoneWeights w;
						int32 bodyVert = -1; // -1 for a point cut on the plane
					};


					std::vector<std::vector<BandCorner>> bandPolys;

					for (size_t t = 0; t < nBodyTris; t++)
					{
						if (!bandTri[t]) continue;
						const auto& tri = bodyTris[t];
						const int32 idx[3] = { tri.a, tri.b, tri.c };
						BandCorner in[3];
						for (int k = 0; k < 3; k++)
						{
							size_t vi = (size_t)idx[k];
							in[k].p = bodyPos[vi];
							in[k].n = smoothNormals[vi];
							in[k].uv = vertices.data[vi].uv;
							in[k].w = toWeights(weights.data[vi]);
							in[k].bodyVert = idx[k];
						}

						// Clip to the half space below the plane
						std::vector<BandCorner> poly;
						for (int k = 0; k < 3; k++)
						{
							const BandCorner& c0 = in[k];
							const BandCorner& c1 = in[(k + 1) % 3];
							float h0 = Dot(c0.p, upAxis);
							float h1 = Dot(c1.p, upAxis);
							bool in0 = h0 <= topPlaneH;
							bool in1 = h1 <= topPlaneH;
							if (in0) poly.push_back(c0);
							if (in0 != in1)
							{
								float s = (topPlaneH - h0) / (h1 - h0);
								BandCorner cut;
								cut.p = c0.p + (c1.p - c0.p) * s;
								cut.p = cut.p + upAxis * (topPlaneH - Dot(cut.p, upAxis));
								cut.n = NormalizeOr(c0.n + (c1.n - c0.n) * s, c0.n);
								cut.uv = c0.uv + (c1.uv - c0.uv) * s;
								cut.w = BlendSkinWeights(c0.w, c1.w, s);
								cut.bodyVert = -1;
								poly.push_back(cut);
							}
						}
						if (poly.size() < 3) continue;

						// Drop polygons of no area
						float area = 0.0f;
						for (size_t k = 1; k + 1 < poly.size(); k++) area += Length(Cross(poly[k].p - poly[0].p, poly[k + 1].p - poly[0].p));
						if (area < 1.0e-10f) continue;

						bandPolys.push_back(poly);
						for (int e = 0; e < 3; e++) bandTriEdges.insert(MakeDirectedEdgeKey(idx[e], idx[(e + 1) % 3]));

						for (size_t k = 1; k + 1 < poly.size(); k++)
						{
							const BandCorner* pc[3] = { &poly[0], &poly[k], &poly[k + 1] };
							Vec3 p[3];
							for (int j = 0; j < 3; j++)
							{
								StoredCorner sc;
								sc.position = pc[j]->p + pc[j]->n * bandThick;
								sc.normal = pc[j]->n;
								sc.pushNormal = pc[j]->n;
								sc.uv = pc[j]->uv;
								sc.boneWeights = pc[j]->w;
								bindCorners.push_back(sc);
								p[j] = sc.position;
							}
							TriMeta meta;
							meta.layer = ETightsLayer::Waistband;
							meta.bindCentroid = (p[0] + p[1] + p[2]) * (1.0f / 3.0f);
							meta.bindNormal = NormalizeOr(-Cross(p[1] - p[0], p[2] - p[0]), pc[0]->n);
							meta.bindHeight = Dot(meta.bindCentroid, upAxis);
							meta.radialDir = computeRadialAndSide(meta.bindCentroid, meta.bindHeight, ETightsLayer::Waistband, OUT meta.side);
							triMeta.push_back(meta);
							triLayers.push_back((uint8)ETightsLayer::Waistband);
						}
					}

					// The level top rim: polygon edges whose two corners are cut points on the plane, and body edges of the band on the plane
					std::unordered_map<uint64, int32> bandPolyEdges;
					for (const auto& poly : bandPolys)
					{
						for (size_t k = 0; k < poly.size(); k++)
						{
							const BandCorner& c0 = poly[k];
							const BandCorner& c1 = poly[(k + 1) % poly.size()];
							if (c0.bodyVert >= 0 && c1.bodyVert >= 0)
							{
								bandPolyEdges[MakeUndirectedEdgeKey(c0.bodyVert, c1.bodyVert)]++;
							}
						}
					}
					for (const auto& poly : bandPolys)
					{
						for (size_t k = 0; k < poly.size(); k++)
						{
							const BandCorner& c0 = poly[k];
							const BandCorner& c1 = poly[(k + 1) % poly.size()];
							if (Length(c1.p - c0.p) < 1.0e-6f) continue;
							bool onPlane = fabsf(Dot(c0.p, upAxis) - topPlaneH) < 1.0e-5f && fabsf(Dot(c1.p, upAxis) - topPlaneH) < 1.0e-5f;
							if (!onPlane) continue;
							if (c0.bodyVert >= 0 && c1.bodyVert >= 0)
							{
								// A body edge on the plane is a rim only if it is on the boundary of the band
								if (bandPolyEdges[MakeUndirectedEdgeKey(c0.bodyVert, c1.bodyVert)] != 1) continue;
							}
							TopRimEdge rim;
							rim.pa = c0.p; rim.pb = c1.p;
							rim.na = c0.n; rim.nb = c1.n;
							rim.uva = c0.uv; rim.uvb = c1.uv;
							rim.wa = c0.w; rim.wb = c1.w;
							topRimEdges.push_back(rim);
						}
					}
				}
			}

			// 5. Close the bottom edge and the leg openings of the extruded waistband, and the level top edge of the top band, with boned-seam riser quads (split normals).
			// The jagged top edge of the kept triangles now lies inside the waistband, under the top band, so it gets no riser
			for (const auto& edge : bandEdgeList)
			{
				int32 a = edge.first;
				int32 b = edge.second;
				// If the opposite directed edge (b -> a) is also in the waistband, this edge is interior
				if (bandDirectedEdges.find(MakeDirectedEdgeKey(b, a)) != bandDirectedEdges.end()) continue;
				// The top edge of the kept triangles, where the neighbouring body triangle is in the top band: the top band covers it.
				// Other open edges, such as a boundary with an arm, keep their riser
				if (bandTriEdges.find(MakeDirectedEdgeKey(b, a)) != bandTriEdges.end()) continue;

				size_t ia = (size_t)a;
				size_t ib = (size_t)b;
				Vec3 aOut = bodyPos[ia] + smoothNormals[ia] * bandThick;
				Vec3 bOut = bodyPos[ib] + smoothNormals[ib] * bandThick;
				Vec3 aIn  = bodyPos[ia] + smoothNormals[ia] * TIGHTS_SKIN_CLEARANCE;
				Vec3 bIn  = bodyPos[ib] + smoothNormals[ib] * TIGHTS_SKIN_CLEARANCE;

				// Outward normal points away from the waistband interior (up on the top rim, down on the bottom rim)
				Vec3 riserNormal = NormalizeOr(-Cross(aIn - aOut, bOut - aOut), smoothNormals[ia]);

				auto pushRiserTri = [&](cr_vec3 p0, cr_vec3 p1, cr_vec3 p2, size_t w0, size_t w1, size_t w2)
				{
					const Vec3 pts[3] = { p0, p1, p2 };
					const size_t wi[3] = { w0, w1, w2 };
					for (int k = 0; k < 3; k++)
					{
						StoredCorner sc;
						sc.position = pts[k];
						sc.normal = riserNormal; // Split normal for crisp boned seam
						sc.pushNormal = smoothNormals[wi[k]];
						sc.uv = vertices.data[wi[k]].uv;
						sc.boneWeights = toWeights(weights.data[wi[k]]);
						bindCorners.push_back(sc);
					}
					TriMeta meta;
					meta.layer = ETightsLayer::Waistband;
					meta.bindCentroid = (p0 + p1 + p2) * (1.0f / 3.0f);
					meta.bindNormal = riserNormal;
					meta.bindHeight = Dot(meta.bindCentroid, upAxis);
					meta.radialDir = computeRadialAndSide(meta.bindCentroid, meta.bindHeight, ETightsLayer::Waistband, OUT meta.side);
					triMeta.push_back(meta);
					triLayers.push_back((uint8)ETightsLayer::Waistband);
				};

				pushRiserTri(aOut, aIn, bOut, ia, ia, ib);
				pushRiserTri(aIn, bIn, bOut, ia, ib, ib);
			}

				// The level top edge of the top band, whose corners may be cut points between body vertices
				for (const auto& rim : topRimEdges)
				{
					Vec3 aOut = rim.pa + rim.na * bandThick;
					Vec3 bOut = rim.pb + rim.nb * bandThick;
					Vec3 aIn  = rim.pa + rim.na * TIGHTS_SKIN_CLEARANCE;
					Vec3 bIn  = rim.pb + rim.nb * TIGHTS_SKIN_CLEARANCE;
					Vec3 riserNormal = NormalizeOr(-Cross(aIn - aOut, bOut - aOut), rim.na);

					auto pushRimTri = [&](cr_vec3 p0, cr_vec3 p1, cr_vec3 p2, const TopRimEdge* e0, bool first0, const TopRimEdge* e1, bool first1, const TopRimEdge* e2, bool first2)
					{
						const Vec3 pts[3] = { p0, p1, p2 };
						const TopRimEdge* es[3] = { e0, e1, e2 };
						const bool fs[3] = { first0, first1, first2 };
						for (int k = 0; k < 3; k++)
						{
							StoredCorner sc;
							sc.position = pts[k];
							sc.normal = riserNormal; // Split normal for crisp boned seam
							sc.pushNormal = fs[k] ? es[k]->na : es[k]->nb;
							sc.uv = fs[k] ? es[k]->uva : es[k]->uvb;
							sc.boneWeights = fs[k] ? es[k]->wa : es[k]->wb;
							bindCorners.push_back(sc);
						}
						TriMeta meta;
						meta.layer = ETightsLayer::Waistband;
						meta.bindCentroid = (p0 + p1 + p2) * (1.0f / 3.0f);
						meta.bindNormal = riserNormal;
						meta.bindHeight = Dot(meta.bindCentroid, upAxis);
						meta.radialDir = computeRadialAndSide(meta.bindCentroid, meta.bindHeight, ETightsLayer::Waistband, OUT meta.side);
						triMeta.push_back(meta);
						triLayers.push_back((uint8)ETightsLayer::Waistband);
					};

					pushRimTri(aOut, aIn, bOut, &rim, true, &rim, true, &rim, false);
					pushRimTri(aIn, bIn, bOut, &rim, true, &rim, false, &rim, false);
				}

				// The level bottom edge of the waistband, where it steps down to the legs at the skin clearance
				for (const auto& rim : bottomRimEdges)
				{
					Vec3 aOut = rim.pa + rim.na * bandThick;
					Vec3 bOut = rim.pb + rim.nb * bandThick;
					Vec3 aIn  = rim.pa + rim.na * TIGHTS_SKIN_CLEARANCE;
					Vec3 bIn  = rim.pb + rim.nb * TIGHTS_SKIN_CLEARANCE;
					Vec3 riserNormal = NormalizeOr(-Cross(aIn - aOut, bOut - aOut), rim.na);

					auto pushBottomTri = [&](cr_vec3 p0, cr_vec3 p1, cr_vec3 p2, const TopRimEdge* e0, bool first0, const TopRimEdge* e1, bool first1, const TopRimEdge* e2, bool first2)
					{
						const Vec3 pts[3] = { p0, p1, p2 };
						const TopRimEdge* es[3] = { e0, e1, e2 };
						const bool fs[3] = { first0, first1, first2 };
						for (int k = 0; k < 3; k++)
						{
							StoredCorner sc;
							sc.position = pts[k];
							sc.normal = riserNormal; // Split normal for crisp boned seam
							sc.pushNormal = fs[k] ? es[k]->na : es[k]->nb;
							sc.uv = fs[k] ? es[k]->uva : es[k]->uvb;
							sc.boneWeights = fs[k] ? es[k]->wa : es[k]->wb;
							bindCorners.push_back(sc);
						}
						TriMeta meta;
						meta.layer = ETightsLayer::Waistband;
						meta.bindCentroid = (p0 + p1 + p2) * (1.0f / 3.0f);
						meta.bindNormal = riserNormal;
						meta.bindHeight = Dot(meta.bindCentroid, upAxis);
						meta.radialDir = computeRadialAndSide(meta.bindCentroid, meta.bindHeight, ETightsLayer::Waistband, OUT meta.side);
						triMeta.push_back(meta);
						triLayers.push_back((uint8)ETightsLayer::Waistband);
					};

					pushBottomTri(aOut, aIn, bOut, &rim, true, &rim, true, &rim, false);
					pushBottomTri(aIn, bIn, bOut, &rim, true, &rim, false, &rim, false);
				}

			SyncPosedFromBind();
			isBuilt = true;
			tightsPhase.Next(EApparelProfileSlot::GenTightsBands);
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			count = isBuilt ? (int32)coveredBodyTriangles.size() : 0;
			return count > 0 ? coveredBodyTriangles.data() : nullptr;
		}

		void Pose(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt || bindCorners.empty()) return;

			std::vector<Matrix4x4> palette(paletteBones.size());
			if (!paletteBones.empty())
			{
				pose.ComputePalette({ paletteBones.data(), paletteBones.size() }, palette.data());
			}
			int32 paletteCount = (int32)palette.size();

			size_t n = bindCorners.size();
			posedPositions.resize(n);
			posedNormals.resize(n);
			posedUVs.resize(n);

			for (size_t i = 0; i < n; i++)
			{
				StoredCorner sc = bindCorners[i];
				if (bodysuitThickness != 0.0f) sc.position = sc.position + sc.pushNormal * bodysuitThickness;
				Vec3 pos{ 0, 0, 0 };
				Vec3 nrm{ 0, 0, 0 };
				float totalW = 0.0f;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					uint16 w16 = sc.boneWeights.weight[k];
					if (w16 == 0) continue;
					int32 pi = (int32)sc.boneWeights.index[k];
					if (pi < 0 || pi >= paletteCount) continue;
					float w = (float)w16 * (1.0f / 65535.0f);
					const Matrix4x4& m = palette[(size_t)pi];
					Vec4 p4 = m * Vec4{ sc.position.x, sc.position.y, sc.position.z, 1.0f };
					Vec4 n4 = m * Vec4{ sc.normal.x, sc.normal.y, sc.normal.z, 0.0f };
					pos = pos + Vec3{ p4.x, p4.y, p4.z } * w;
					nrm = nrm + Vec3{ n4.x, n4.y, n4.z } * w;
					totalW += w;
				}
				if (totalW > 1.0e-5f)
				{
					float inv = 1.0f / totalW;
					posedPositions[i] = pos * inv;
					posedNormals[i] = NormalizeOr(nrm, sc.normal);
				}
				else
				{
					posedPositions[i] = sc.position;
					posedNormals[i] = sc.normal;
				}
				posedUVs[i] = sc.uv;
			}
		}

		int32 TriangleCount() const override { return (int32)triMeta.size(); }
		void SetBodysuitThickness(float metres) override
		{
			if (bodysuitThickness == metres) return;
			float delta = metres - bodysuitThickness;
			bodysuitThickness = metres;
			size_t n = posedPositions.size() < bindCorners.size() ? posedPositions.size() : bindCorners.size();
			Vec3* pos = posedPositions.data();
			const StoredCorner* src = bindCorners.data();
			for (size_t i = 0; i < n; i++)
			{
				pos[i] = pos[i] + src[i].pushNormal * delta;
			}
		}

		int32 CornerCount() const override { return (int32)bindCorners.size(); }

		void WriteSkinnedCorners(const TightsSettings& settings, bool sheerShader, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			int32 nCorners = (int32)bindCorners.size();
			if (nCorners == 0) return;
			if (!corners || capacity < nCorners)
			{
				Throw(0, "ITightsGeometry::WriteSkinnedCorners: need capacity %d, got %d", nCorners, capacity);
			}

			GarmentMaterial baseMat = TightsMaterial(settings);
			int32 nTris = (int32)triMeta.size();
			const StoredCorner* src = bindCorners.data();
			float lift = bodysuitThickness;
			for (int32 t = 0; t < nTris; t++)
			{
				RGBAb col = CornerColourForTriangle(t, settings, baseMat, sheerShader);
				for (int32 k = 0; k < 3; k++)
				{
					int32 ci = 3 * t + k;
					const StoredCorner& sc = src[ci];
					auto& dst = corners[ci];
					dst.position = lift != 0.0f ? (sc.position + sc.pushNormal * lift) : sc.position;
					dst.normal = sc.normal;
					dst.uv = sc.uv;
					dst.colour = col;
					dst.gloss = baseMat.gloss;
					dst.boneWeights = sc.boneWeights;
				}
			}
		}

void WritePosedDrawCorners(const TightsSettings& settings, bool sheerShader, IApparelDrawSink& sink) const override
		{
			if (!isBuilt || triMeta.empty()) return;
			GarmentMaterial baseMat = TightsMaterial(settings);
			int32 nTris = (int32)triMeta.size();
			for (int32 t = 0; t < nTris; t++)
			{
				RGBAb col = CornerColourForTriangle(t, settings, baseMat, sheerShader);
				GarmentMaterial m;
				m.colour = col;
				m.gloss = baseMat.gloss;
				m.keepsTextures = sheerShader;
				GarmentDrawCorner c[3];
				for (int32 k = 0; k < 3; k++)
				{
					size_t ci = (size_t)(3 * t + k);
					c[k].position = posedPositions[ci];
					c[k].normal = posedNormals[ci];
					c[k].uv = posedUVs[ci];
					c[k].material = m;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		void GetPosedDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT const Vec2*& uvs, OUT const uint8*& outTriLayers, OUT int32& cornerCount) const override
		{
			cornerCount = (int32)posedPositions.size();
			positions = cornerCount > 0 ? posedPositions.data() : nullptr;
			normals = cornerCount > 0 ? posedNormals.data() : nullptr;
			uvs = cornerCount > 0 ? posedUVs.data() : nullptr;
			outTriLayers = !triLayers.empty() ? triLayers.data() : nullptr;
		}

		float WaistHeight() const override { return waistHeight; }

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			paintedTriangles.clear();
			if (!overrides || count <= 0) return;
			for (int32 i = 0; i < count; i++)
			{
				if (overrides[i].triangleIndex >= 0)
				{
					paintedTriangles[overrides[i].triangleIndex] = overrides[i].colour;
				}
			}
		}

		int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
		{
			int32 nTris = (int32)triMeta.size();
			if (!isBuilt || seedTriangle < 0 || seedTriangle >= nTris || !outTriangles || maxOut <= 0) return 0;

			if (fillMode == EShoePaintFillMode::Triangle)
			{
				outTriangles[0] = seedTriangle;
				return 1;
			}

			const TriMeta& seed = triMeta[(size_t)seedTriangle];

			if (fillMode == EShoePaintFillMode::Quad)
			{
				outTriangles[0] = seedTriangle;
				if (maxOut < 2 || seed.bodyVert[0] < 0) return 1;

				// Find the longest edge of seedTriangle (the diagonal of a triangulated quad) and match its twin
				float bestLenSq = -1.0f;
				uint64 diagKey = 0;
				for (int e = 0; e < 3; e++)
				{
					int32 va = seed.bodyVert[e];
					int32 vb = seed.bodyVert[(e + 1) % 3];
					Vec3 d = bindCorners[(size_t)(3 * seedTriangle + ((e + 1) % 3))].position - bindCorners[(size_t)(3 * seedTriangle + e)].position;
					float lsq = Dot(d, d);
					if (lsq > bestLenSq)
					{
						bestLenSq = lsq;
						diagKey = MakeUndirectedEdgeKey(va, vb);
					}
				}

				for (int32 t = 0; t < nTris; t++)
				{
					if (t == seedTriangle) continue;
					const TriMeta& cand = triMeta[(size_t)t];
					if (cand.layer != seed.layer || cand.bodyVert[0] < 0) continue;
					if (Dot(cand.bindNormal, seed.bindNormal) < 0.65f) continue;
					for (int e = 0; e < 3; e++)
					{
						if (MakeUndirectedEdgeKey(cand.bodyVert[e], cand.bodyVert[(e + 1) % 3]) == diagKey)
						{
							outTriangles[1] = t;
							return 2;
						}
					}
				}
				return 1;
			}

			int32 written = 0;
			if (fillMode == EShoePaintFillMode::Ring)
			{
				for (int32 t = 0; t < nTris && written < maxOut; t++)
				{
					const TriMeta& cand = triMeta[(size_t)t];
					if (seed.side != 0 && cand.side != seed.side) continue;
					if (seed.layer == ETightsLayer::Waistband && cand.layer != ETightsLayer::Waistband) continue;
					if (fabsf(cand.bindHeight - seed.bindHeight) <= TIGHTS_RING_HALF_BAND)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			if (fillMode == EShoePaintFillMode::Column)
			{
				for (int32 t = 0; t < nTris && written < maxOut; t++)
				{
					const TriMeta& cand = triMeta[(size_t)t];
					if (seed.side != 0 && cand.side != seed.side) continue;
					if (seed.side == 0 && cand.side != 0) continue;
					float cosA = cand.radialDir.x * seed.radialDir.x + cand.radialDir.y * seed.radialDir.y;
					if (cosA >= TIGHTS_COL_COS_LIMIT)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			outTriangles[0] = seedTriangle;
			return 1;
		}

		void Free() override { delete this; }
	};

	ITightsGeometry* CreateTightsGeometry()
	{
		return new TightsGeometry();
	}
}
