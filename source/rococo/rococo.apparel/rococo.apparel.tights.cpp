// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Form-fitting tights (and future bodies/leotards) behind ITightsGeometry (rococo.apparel.h):
// reuses the character's LOD 0 skinned leg and lower-torso mesh, adds an extruded banded waist with crisp boned riser seams,
// hides the covered lower body and underwear, and supports per-triangle/quad/ring/column painting.

#include <rococo.apparel.h>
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

		void SyncPosedFromBind()
		{
			size_t n = bindCorners.size();
			posedPositions.resize(n);
			posedNormals.resize(n);
			posedUVs.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				posedPositions[i] = bindCorners[i].position;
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
			// Waistband and Brief (control-top pelvis) are always opaque so painted-on underwear and lower torso stay hidden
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
			triMeta.clear();
			triLayers.clear();
			coveredBodyTriangles.clear();
			posedPositions.clear();
			posedNormals.clear();
			posedUVs.clear();
		}

		void Build(const DollApparelSource& doll, cstr foldHelpers, uint32 bonePaletteCapacity, const TightsSettings& settings) override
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
			float briefBottomH = tm.crotchHeight - 0.025f;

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

			// 4. Extract covered tights triangles and record waistband directed edges for boned riser closure
			std::unordered_set<uint64> bandDirectedEdges;
			std::vector<std::pair<int32, int32>> bandEdgeList;

			for (size_t t = 0; t < nBodyTris; t++)
			{
				uint32 reg = regions[t];
				if ((reg & allowedMask) == 0 || (reg & excludedMask) != 0) continue;

				const auto& tri = bodyTris[t];
				Vec3 c = (bodyPos[(size_t)tri.a] + bodyPos[(size_t)tri.b] + bodyPos[(size_t)tri.c]) * (1.0f / 3.0f);
				float h = Dot(c, upAxis);
				if (h > upperCutoffH) continue;

				coveredBodyTriangles[t] = 1;

				ETightsLayer layer = ETightsLayer::Legs;
				if (h >= bandBottomH) layer = ETightsLayer::Waistband;
				else if (h >= briefBottomH) layer = ETightsLayer::Brief;

				float offset = (layer == ETightsLayer::Waistband) ? bandThick : TIGHTS_SKIN_CLEARANCE;
				const int32 idx[3] = { tri.a, tri.b, tri.c };

				if (layer == ETightsLayer::Waistband)
				{
					for (int e = 0; e < 3; e++)
					{
						int32 ea = idx[e];
						int32 eb = idx[(e + 1) % 3];
						bandDirectedEdges.insert(MakeDirectedEdgeKey(ea, eb));
						bandEdgeList.push_back({ ea, eb });
					}
				}

				Vec3 p[3];
				for (int k = 0; k < 3; k++)
				{
					size_t vi = (size_t)idx[k];
					StoredCorner sc;
					sc.position = bodyPos[vi] + smoothNormals[vi] * offset;
					sc.normal = smoothNormals[vi];
					sc.uv = vertices.data[vi].uv;
					sc.boneWeights = toWeights(weights.data[vi]);
					bindCorners.push_back(sc);
					p[k] = sc.position;
				}

				TriMeta meta;
				meta.layer = layer;
				meta.bodyVert[0] = idx[0];
				meta.bodyVert[1] = idx[1];
				meta.bodyVert[2] = idx[2];
				meta.bindCentroid = (p[0] + p[1] + p[2]) * (1.0f / 3.0f);
				meta.bindNormal = NormalizeOr(-Cross(p[1] - p[0], p[2] - p[0]), smoothNormals[(size_t)idx[0]]);
				meta.bindHeight = h;
				meta.radialDir = computeRadialAndSide(meta.bindCentroid, h, layer, OUT meta.side);
				triMeta.push_back(meta);
				triLayers.push_back((uint8)layer);
			}

			// 5. Close the top and bottom edges of the extruded waistband with boned-seam riser quads (split normals)
			for (const auto& edge : bandEdgeList)
			{
				int32 a = edge.first;
				int32 b = edge.second;
				// If the opposite directed edge (b -> a) is also in the waistband, this edge is interior
				if (bandDirectedEdges.find(MakeDirectedEdgeKey(b, a)) != bandDirectedEdges.end()) continue;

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

			SyncPosedFromBind();
			isBuilt = true;
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			count = isBuilt ? (int32)coveredBodyTriangles.size() : 0;
			return count > 0 ? coveredBodyTriangles.data() : nullptr;
		}

		void Pose(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt || bindCorners.empty()) return;

			int32 boneCount = pose.BoneCount();
			size_t n = bindCorners.size();
			posedPositions.resize(n);
			posedNormals.resize(n);
			posedUVs.resize(n);

			for (size_t i = 0; i < n; i++)
			{
				const auto& sc = bindCorners[i];
				Vec3 pos{ 0, 0, 0 };
				Vec3 nrm{ 0, 0, 0 };
				float totalW = 0.0f;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					uint16 w16 = sc.boneWeights.weight[k];
					if (w16 == 0) continue;
					int32 bi = (int32)sc.boneWeights.index[k];
					if (bi < 0 || bi >= boneCount) continue;
					float w = (float)w16 * (1.0f / 65535.0f);
					const Matrix4x4& m = pose.GetSkinMatrix(bi);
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
		int32 CornerCount() const override { return (int32)bindCorners.size(); }

		void WriteSkinnedCorners(const TightsSettings& settings, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			int32 nCorners = (int32)bindCorners.size();
			if (nCorners == 0) return;
			if (!corners || capacity < nCorners)
			{
				Throw(0, "ITightsGeometry::WriteSkinnedCorners: need capacity %d, got %d", nCorners, capacity);
			}

			GarmentMaterial baseMat = TightsMaterial(settings);
			int32 nTris = (int32)triMeta.size();
			for (int32 t = 0; t < nTris; t++)
			{
				RGBAb col = CornerColourForTriangle(t, settings, baseMat, true);
				for (int32 k = 0; k < 3; k++)
				{
					int32 ci = 3 * t + k;
					const auto& sc = bindCorners[(size_t)ci];
					auto& dst = corners[ci];
					dst.position = sc.position;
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
