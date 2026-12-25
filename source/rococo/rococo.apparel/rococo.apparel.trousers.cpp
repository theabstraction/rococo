// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned trousers of rococo.apparel, behind ISkinnedTrousersGeometry (rococo.apparel.h):
// drafts and settles tailored trousers in the doll's bind model space, transfers skinning weights from the body, keeping each leg's panels to the pelvis and that leg,
// and deforms the trousers mesh each frame from the doll's live pose.
#include <rococo.apparel.h>
#include "rococo.apparel.internal.h"
#include <rococo.mplat.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <rococo.dolls.weapons.h>



#include <vector>
#include <algorithm>
#include <unordered_map>

namespace Rococo::Apparel
{
	class SkinnedTrousersGeometry final : public ISkinnedTrousersGeometry
	{
		static constexpr float TROUSER_UV_METRES = 0.5f;
		static constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		static constexpr float MESH_CLEARANCE = 0.006f;
		static constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;
		static constexpr int32 SETTLE_FRAMES = 45;


		bool isBuilt = false;

		std::vector<Vec3> bindPositions;
		std::vector<Vec3> bindNormals;
		std::vector<Tailor::GarmentSkinWeights> skinWeights;
		std::vector<int32> paletteBones;
		std::vector<Matrix4x4> skinPalette;
		std::vector<Vec3> skinnedPositions;
		std::vector<Vec3> skinnedNormals;
		std::vector<int32> corners;   // 3 particle indices per triangle, front facing
		std::vector<Vec2> cornerUVs;  // 3 pattern UVs per triangle
		std::vector<uint8> coveredBodyTriangles;

		// The skin link debug draw
		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> bodyBindPositions;
		std::vector<Tailor::GarmentSkinWeights> bodyBindWeights;
		std::vector<Maths::Triangulation::IndexTriangle> bodyTriangles;
		std::vector<Vec3> skinnedBodyPositions;
		TrousersSettings settings;
		float waistHeight = 0; // Of the trouser waist, along the body up axis
		std::vector<Vec3> settledBindPositions; // The settled bind particles before any waistband flare
		float waistbandFlare = 0;              // Metres the top of the waistband is flared out, while a tucked shirt is shown

		bool IsBuilt() const override { return isBuilt; }

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			count = isBuilt ? (int32)coveredBodyTriangles.size() : 0;
			return count > 0 ? coveredBodyTriangles.data() : nullptr;
		}

		// UVs of each draw corner, in draw order: both sides of every triangle, front then back, as the mesh build adds them
		std::vector<Vec2> drawUVs;

		void WriteDrawArrays()
		{
			drawPositions.clear();
			drawNormals.clear();
			drawUVs.clear();
			if (corners.empty()) return;
			const Vec3* pos = skinnedPositions.empty() ? bindPositions.data() : skinnedPositions.data();
			const Vec3* nrm = skinnedNormals.empty() ? bindNormals.data() : skinnedNormals.data();
			size_t nTris = corners.size() / 3;
			drawPositions.reserve(6 * nTris * 3);
			drawNormals.reserve(6 * nTris * 3);
			drawUVs.reserve(6 * nTris * 3);
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t t = 0; t < nTris; t++)
				{
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						int32 k = order[j];
						int32 q = corners[3 * t + (size_t)k];
						drawPositions.push_back(pos[q]);
						drawNormals.push_back(pass == 0 ? nrm[q] : -nrm[q]);
						drawUVs.push_back(cornerUVs[3 * t + (size_t)k]);
					}
				}
			}
		}

		std::vector<Vec3> drawPositions;
		std::vector<Vec3> drawNormals;

		void ComputeBodyCoverage(const Dolls::Geometry::ISubModel& subModel, const Tailor::ITailoringBody& bindBody, const Tailor::TailorMeasurements& measurements, const Tailor::TrousersMeasurements& tm, const std::vector<Maths::Physics::ParticleTriangle>& clothTriangles)
		{
			coveredBodyTriangles.clear();
			if (subModel.GetLODCount() <= 0 || bindPositions.empty() || clothTriangles.empty()) return;
			auto& lod = subModel.Lod(0);
			auto vertices = lod.GetVertexArray();
			std::vector<Vec3> bodyVerts;
			for (size_t i = 0; i < vertices.nElements; i++) bodyVerts.push_back(vertices.data[i].position);
			std::vector<Maths::Triangulation::IndexTriangle> bodyTris;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto sectionTris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < sectionTris.nElements; t++)
				{
					const auto& tri = sectionTris.data[t];
					Maths::Triangulation::IndexTriangle it;
					it.a = tri.A;
					it.b = tri.B;
					it.c = tri.C;
					bodyTris.push_back(it);
				}
			}
			if (bodyTris.empty()) return;
			std::vector<uint32> regions(bodyTris.size(), Tailor::BodyRegionMask::Any);
			Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data());
			coveredBodyTriangles.assign(bodyTris.size(), 0);
			const uint32 trouserRegions = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
			Tailor::ComputeCoveredBodyTriangles(bindPositions.data(), (int32)bindPositions.size(), clothTriangles.data(), (int32)clothTriangles.size(),
				bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data(), 0.020f, coveredBodyTriangles.data(), trouserRegions);

			// Besides what the settled cloth covers, the trousers always hide the groin, and long trousers the thighs, so a deep stride never shows skin through them
			const auto& m = tm.body;
			auto heightOf = [&m](cr_vec3 q) { return Dot(q, m.up); };
			float kneeH = min(heightOf(tm.legs[0].knee), heightOf(tm.legs[1].knee));
			float ankleH = min(heightOf(tm.legs[0].ankle), heightOf(tm.legs[1].ankle));
			float hemH = ankleH + 0.03f;
			switch (settings.length)
			{
			case ETrousersLength::Shorts: hemH = tm.crotchHeight - 0.45f * (tm.crotchHeight - kneeH); break;
			case ETrousersLength::Knee:   hemH = kneeH - 0.05f; break;
			case ETrousersLength::Capri:  hemH = 0.5f * (kneeH + ankleH); break;
			default: break;
			}
			hemH = min(hemH, tm.crotchHeight - 0.05f);

			constexpr float WAIST_MARGIN = 0.025f; // Skin above the waistband, less this, stays visible
			constexpr float HEM_MARGIN = 0.03f;    // Skin below the hem, less this, stays visible
			float top = tm.waistHeight - WAIST_MARGIN;
			float groinBottom = tm.crotchHeight - 0.06f;
			float bottom = settings.length == ETrousersLength::Shorts ? groinBottom : max(groinBottom, hemH + HEM_MARGIN);
			const uint32 legRegions = Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
			for (size_t t = 0; t < bodyTris.size() && t < coveredBodyTriangles.size(); t++)
			{
				if (coveredBodyTriangles[t]) continue;
				const auto& tri = bodyTris[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= (int32)bodyVerts.size() || tri.b >= (int32)bodyVerts.size() || tri.c >= (int32)bodyVerts.size()) continue;
				float h = heightOf((bodyVerts[(size_t)tri.a] + bodyVerts[(size_t)tri.b] + bodyVerts[(size_t)tri.c]) * (1.0f / 3.0f));
				if (h > top || h < bottom) continue;
				bool isGroin = h >= groinBottom && (regions[t] & trouserRegions) != 0;
				bool isThigh = settings.length != ETrousersLength::Shorts && (regions[t] & legRegions) != 0;
				if (isGroin || isThigh) coveredBodyTriangles[t] = 1;
			}
		}

		void Build(const DollApparelSource& doll, const TrousersSettings& trousersSettings) override
		{
			Clear();
			if (!doll.body)
			{
				Throw(0, "ISkinnedTrousersGeometry::Build: the trousers cannot be made because the doll has no body sub model. Give DollApparelSource::body the doll's body");
			}
			if (!doll.pose)
			{
				Throw(0, "ISkinnedTrousersGeometry::Build: the trousers cannot be made because the body %s has no pose. Give DollApparelSource::pose the pose the body is bound to", doll.body->Name());
			}
			settings = trousersSettings;

			auto* subModel = doll.body;
			auto* pose = doll.pose;

			try
			{
				auto bones = subModel->GetBoneArray();
				BindDollTailoring bindBody;
				for (int32 i = 0; doll.capsules && i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
				{
					auto& c = doll.capsules[i];
					int32 from = FindBoneByName(bones, c.from.c_str());
					int32 to = FindBoneByName(bones, c.to.c_str());
					if (from < 0 || to < 0)
					{
						Throw(0, "The trousers of the body %s: (BodyCapsule (Name %s) ...): her skeleton has no bone %s. Correct the capsule's bones in the doll file", subModel->Name(), c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());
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
					Throw(0, "The trousers of the body %s: her doll file has no Torso capsule to measure. Add a (BodyCapsule ...) of part Torso to the doll file", subModel->Name());
				}
				Tailor::TrousersMeasurements trouserMeasurements;
				if (!Tailor::TryMeasureTrousers(bindBody, measurements, trouserMeasurements))
				{
					Throw(0, "The trousers of the body %s: her doll file has no Thigh capsules on both sides, so the trousers have no legs to go on. Add a (BodyCapsule ...) of part Thigh for each leg to the doll file", subModel->Name());
				}
				waistHeight = trouserMeasurements.waistHeight;

				std::vector<Vec3> colliderVerts;
				std::vector<Tailor::GarmentSkinWeights> colliderWeights;
				std::vector<Maths::Triangulation::IndexTriangle> colliderTris;
				AppendSkinnedCollider(*subModel, nullptr, 0, colliderVerts, colliderWeights, colliderTris);
				int32 bodyTriangleCount = (int32)colliderTris.size();
				// The caller leaves out appendages that are not skin, such as hair
				for (int32 i = 0; doll.appendages && i < doll.appendageCount; i++)
				{
					auto* appendageModel = doll.appendages[i];
					if (!appendageModel) continue;
					auto appendageBones = appendageModel->GetBoneArray();
					std::vector<int32> boneMap(appendageBones.nElements, -1);
					if (!boneMap.empty()) Dolls::IK::MapBonesByName(bones, appendageBones, boneMap.data(), (int32)boneMap.size());
					AppendSkinnedCollider(*appendageModel, boneMap.data(), (int32)boneMap.size(), colliderVerts, colliderWeights, colliderTris);
				}
				if (bodyTriangleCount > 0 && (int32)colliderTris.size() > bodyTriangleCount)
				{
					int32 kept = Tailor::RemoveAppendageTrianglesInsideBody(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyTriangleCount);
					colliderTris.resize((size_t)kept);
				}
				if (colliderTris.empty())
				{
					Throw(0, "The trousers of the body %s: the body has no triangles to settle the trousers against. Give the body's finest LOD a mesh with triangles", subModel->Name());
				}

				AutoFree<Graphics::IClothTesselatorSupervisor> tessSupervisor = Graphics::CreateClothTesselator();
				auto& tess = *tessSupervisor;
				Tailor::TrousersStyle spec;
				spec.length = (Tailor::ETrousersLength)clamp((int32)settings.length, 0, 3);
				spec.fit = clamp(settings.fit, -1.0f, 1.0f);
				Tailor::TrousersDraft draft;
				Tailor::DraftTrousers(trouserMeasurements, spec, tess, draft);

				int32 tessTriCount = tess.TriangleCount();
				auto* vt = tess.VertexTriangles();
				auto* tessVerts = tess.Vertices();
				std::vector<Vec2> tessCornerUVs(3 * (size_t)tessTriCount);
				for (int32 t = 0; t < tessTriCount; t++)
				{
					const int32 c[3] = { vt[t].a, vt[t].b, vt[t].c };
					for (int32 k = 0; k < 3; k++) tessCornerUVs[3 * (size_t)t + k] = tessVerts[c[k]].pattern * (1.0f / TROUSER_UV_METRES);
				}

				AutoFree<Tailor::IClothPhysicsSupervisor> physics(Tailor::CreateClothPhysics());
				physics->LoadFromTesselator(tess);
				Tailor::ClothPhysicsSettings physSettings;
				physSettings.particleRadius = 0.008f;
				physSettings.bendStiffness = 0.35f;
				physSettings.damping = 0.45f;
				physSettings.snapPinnedRingToSkin = true; // The pinned waist goes to the skin at its own height, all the way round
				physSettings.hasFloor = true;
				physSettings.floorHeight = 0.0f;
				physics->SetSettings(physSettings);
				Maths::Physics::GustingWind noWind;
				noWind.speed = 0.0f;
				physics->SetWind(noWind, false);

				Maths::Physics::ParticleCapsule colliders[MAX_GARMENT_COLLIDERS];
				int32 colliderCount = tailor->GetGarmentColliders(bindBody, measurements, colliders, MAX_GARMENT_COLLIDERS);
				for (int32 i = 0; i < colliderCount; i++) colliders[i].radius *= MESH_CAPSULE_BACKSTOP;
				physics->SetColliders(colliders, colliderCount);
				physics->SetColliderMesh(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), MESH_CLEARANCE);
				for (int32 frame = 0; frame < SETTLE_FRAMES; frame++) physics->Advance(physSettings.stepSeconds);
				physics->UpdateNormals();

				int32 nParticles = physics->ParticleCount();
				int32 nTris = physics->TriangleCount();
				auto* particles = physics->Particles();
				auto* norms = physics->Normals();
				auto* physTris = physics->Triangles();
				bindPositions.resize((size_t)nParticles);
				bindNormals.resize((size_t)nParticles);
				for (int32 i = 0; i < nParticles; i++)
				{
					bindPositions[(size_t)i] = particles[i].position;
					bindNormals[(size_t)i] = norms[i];
				}
				settledBindPositions = bindPositions;

				std::vector<int32> kept;
				auto* pt = tess.ParticleTriangles();
				kept.reserve((size_t)tessTriCount);
				for (int32 t = 0; t < tessTriCount; t++)
				{
					if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
					kept.push_back(t);
				}

				// The panels are all triangulated anticlockwise in the pattern, so every triangle in a panel shares one consistent winding,
				// but the wrap turns the front left and the back right panels inside out as whole sheets.
				// Orient each panel as a whole by summing its triangles' outward projection against the torso/leg axis, rather than flipping individual
				// triangles (a per-triangle horizontal axis test flips steep buttock creases, waist gathers and under-crotch triangles inside out)
				int32 panelCount = tess.PanelCount();
				std::vector<double> panelOutwardVote((size_t)max(panelCount, 1), 0.0);
				std::vector<int32> triPanel((size_t)nTris, -1);
				std::vector<Maths::Physics::ParticleTriangle> oriented(physTris, physTris + nTris);
				for (int32 t = 0; t < nTris; t++)
				{
					auto& tri = oriented[(size_t)t];
					Vec3 a = bindPositions[(size_t)tri.a];
					Vec3 n = Cross(bindPositions[(size_t)tri.b] - a, bindPositions[(size_t)tri.c] - a);
					Vec3 c = (a + bindPositions[(size_t)tri.b] + bindPositions[(size_t)tri.c]) * (1.0f / 3.0f);
					float h = Dot(c, measurements.up);
					Vec3 axisPoint = measurements.torsoAxis + measurements.up * (h - Dot(measurements.torsoAxis, measurements.up));
					if (h < trouserMeasurements.crotchHeight)
					{
						int32 leg = Dot(c - measurements.torsoAxis, measurements.left) >= 0.0f ? 0 : 1;
						const auto& L = trouserMeasurements.legs[leg];
						float hipH = Dot(L.hip, measurements.up);
						float kneeH = Dot(L.knee, measurements.up);
						if (h >= kneeH) axisPoint = L.hip + (L.knee - L.hip) * clamp((hipH - h) / max(hipH - kneeH, 0.01f), 0.0f, 1.0f);
						else axisPoint = L.knee + (L.ankle - L.knee) * clamp((kneeH - h) / max(kneeH - Dot(L.ankle, measurements.up), 0.01f), 0.0f, 1.0f);
					}
					Vec3 outward = c - axisPoint;
					outward = outward - measurements.up * Dot(outward, measurements.up);
					int32 panelIdx = -1;
					if (t < (int32)kept.size())
					{
						int32 srcTri = kept[(size_t)t];
						if (srcTri >= 0 && srcTri < tessTriCount) panelIdx = tessVerts[vt[srcTri].a].panel.value;
					}
					triPanel[(size_t)t] = panelIdx;
					if (panelIdx >= 0 && panelIdx < panelCount)
					{
						panelOutwardVote[(size_t)panelIdx] += (double)Dot(n, outward);
					}
					else if (Dot(n, outward) < 0.0f)
					{
						std::swap(tri.b, tri.c);
					}
				}
				for (int32 t = 0; t < nTris; t++)
				{
					int32 panelIdx = triPanel[(size_t)t];
					if (panelIdx >= 0 && panelIdx < panelCount && panelOutwardVote[(size_t)panelIdx] < 0.0)
					{
						std::swap(oriented[(size_t)t].b, oriented[(size_t)t].c);
					}
				}
				std::vector<Vec3> orientedNormals((size_t)nParticles, Vec3{ 0, 0, 0 });
				for (auto& tri : oriented)
				{
					Vec3 a = bindPositions[(size_t)tri.a];
					Vec3 n = Cross(bindPositions[(size_t)tri.b] - a, bindPositions[(size_t)tri.c] - a);
					orientedNormals[(size_t)tri.a] = orientedNormals[(size_t)tri.a] + n;
					orientedNormals[(size_t)tri.b] = orientedNormals[(size_t)tri.b] + n;
					orientedNormals[(size_t)tri.c] = orientedNormals[(size_t)tri.c] + n;
				}
				for (int32 i = 0; i < nParticles; i++) bindNormals[(size_t)i] = NormalizeOr(orientedNormals[(size_t)i], bindNormals[(size_t)i]);

				// Left leg panels take weights from the pelvis and the left leg only, right leg panels from the pelvis and the right leg only,
				// so no panel across the inner thigh takes weights from the other leg
				const uint32 leftRegions = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg;
				const uint32 rightRegions = Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::RightLeg;
				std::vector<uint32> panelRegions((size_t)max(panelCount, 1), leftRegions | rightRegions);
				for (int32 p = 0; p < panelCount; p++)
				{
					Graphics::ID_CLOTH_PANEL id(p);
					bool isLeft = id == draft.panels[(int32)Tailor::ETrousersPanel::FrontLeft] || id == draft.panels[(int32)Tailor::ETrousersPanel::BackLeft];
					panelRegions[(size_t)p] = isLeft ? leftRegions : rightRegions;
				}
				std::vector<uint32> particleRegions((size_t)tess.ParticleCount(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions.data(), panelCount, particleRegions.data());
				std::vector<uint32> bodyRegions(colliderTris.size(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyRegions.data());

				std::vector<Tailor::GarmentSkinWeights> rawWeights((size_t)nParticles);
				debugLinks.assign((size_t)nParticles, Tailor::SkinTransferDebugLink());
				Tailor::SkinWeightTransferParams transferSettings;
				transferSettings.smoothingPasses = 2;
				transferSettings.smoothingFactor = 0.5f;
				Tailor::TransferSkinWeights(bindPositions.data(), nParticles, oriented.data(), nTris, colliderVerts.data(), colliderWeights.data(), (int32)colliderVerts.size(),
					colliderTris.data(), (int32)colliderTris.size(), transferSettings, rawWeights.data(),
					(int32)particleRegions.size() == nParticles ? particleRegions.data() : nullptr, bodyRegions.data(), debugLinks.data());
				bodyBindPositions = colliderVerts;
				bodyBindWeights = colliderWeights;
				bodyTriangles = colliderTris;
				skinnedBodyPositions = colliderVerts;

				std::unordered_map<int32, int32> boneToPalette;
				paletteBones.clear();
				int32 bodyBoneCount = pose->BoneCount();
				skinWeights.resize((size_t)nParticles);
				for (int32 i = 0; i < nParticles; i++)
				{
					Tailor::GarmentSkinWeights mapped = rawWeights[(size_t)i];
					for (int32 k = 0; k < 4; k++)
					{
						int32 b = mapped.bone[k];
						if (b < 0 || b >= bodyBoneCount) b = 0;
						auto it = boneToPalette.find(b);
						if (it == boneToPalette.end())
						{
							int32 slot = (int32)paletteBones.size();
							boneToPalette.emplace(b, slot);
							paletteBones.push_back(b);
							mapped.bone[k] = slot;
						}
						else
						{
							mapped.bone[k] = it->second;
						}
					}
					skinWeights[(size_t)i] = mapped;
				}
				skinPalette.resize(paletteBones.size(), Matrix4x4::Identity());

				corners.clear();
				cornerUVs.clear();
				for (int32 t = 0; t < nTris && t < (int32)kept.size(); t++)
				{
					// Draw the triangles as they were turned outward above, so the front left and back right panels, turned inside out by the wrap,
					// are wound clockwise seen from outside like the other panels. Drawn from physTris, their front faces pointed into the body and were culled from outside,
					// so their outsides showed the back faces, lit by the negated normals
					auto& tri = oriented[(size_t)t];
					auto& src = physTris[t];
					int32 srcTri = kept[(size_t)t];
					const int32 front[3] = { tri.a, tri.c, tri.b };
					for (int32 k = 0; k < 3; k++)
					{
						int32 q = front[k];
						// The pattern UV of this particle, by its corner in the physics triangle, whichever way round the triangle was turned
						int32 srcCorner = q == src.a ? 0 : q == src.b ? 1 : 2;
						corners.push_back(q);
						cornerUVs.push_back(tessCornerUVs[3 * (size_t)srcTri + srcCorner]);
					}
				}

				ApplyWaistbandFlare();
				skinnedPositions.clear();
				skinnedNormals.clear();
				if (corners.empty())
				{
					Throw(0, "The trousers of the body %s: the drafted trousers have no triangles", subModel->Name());
				}

				ComputeBodyCoverage(*subModel, bindBody, measurements, trouserMeasurements, oriented);

				isBuilt = true;
				// The draw mesh stays in the bind pose: the caller builds its renderer mesh from it and poses the trousers afterwards
				WriteDrawArrays();
			}
			catch (IException&)
			{
				// Leave nothing half built, and let the caller see why the trousers could not be made
				Clear();
				throw;
			}
		}

		void Pose(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt || paletteBones.empty()) return;
			pose.ComputePalette(ArrayInternal<int32>{ paletteBones.data(), paletteBones.size() }, skinPalette.data());

			size_t nParticles = bindPositions.size();
			skinnedPositions.resize(nParticles);
			skinnedNormals.resize(nParticles);
			for (size_t i = 0; i < nParticles; i++)
			{
				const auto& sw = skinWeights[i];
				Vec3 bp = bindPositions[i];
				Vec3 bn = bindNormals[i];
				Vec3 p{ 0, 0, 0 };
				Vec3 n{ 0, 0, 0 };
				for (int32 k = 0; k < 4; k++)
				{
					float w = sw.weight[k];
					if (w <= 0.0f) continue;
					const Matrix4x4& mtx = skinPalette[(size_t)sw.bone[k]];
					p = p + TransformPosition(mtx, bp) * w;
					n = n + TransformDirection(mtx, bn) * w;
				}
				skinnedPositions[i] = p;
				skinnedNormals[i] = NormalizeOr(n, bn);
			}
			WriteDrawArrays();
		}

		// Puts the draw mesh back in the bind pose, for a renderer mesh made again, as when the colour or weave changes. The next Pose poses it again
		void ResetDrawMeshToBindPose() override
		{
			if (!isBuilt) return;
			skinnedPositions.clear();
			skinnedNormals.clear();
			WriteDrawArrays();
		}

		void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const override
		{
			positions = drawPositions.empty() ? nullptr : drawPositions.data();
			normals = drawNormals.empty() ? nullptr : drawNormals.data();
			count = (int32)drawPositions.size();
		}

		// The finished draw corners, triangle by triangle, each with the trousers' material
		std::unordered_map<int32, RGBAb> paintedTriangles;

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			paintedTriangles.clear();
			if (overrides && count > 0)
			{
				paintedTriangles.reserve((size_t)count);
				for (int32 i = 0; i < count; i++)
				{
					if (overrides[i].triangleIndex >= 0)
					{
						paintedTriangles[overrides[i].triangleIndex] = overrides[i].colour;
					}
				}
			}
		}

		void WriteDrawCorners(const TrousersSettings& settings, IApparelDrawSink& sink) const override
		{
			int32 count = (int32)drawPositions.size();
			if (count <= 0 || drawUVs.size() != (size_t)count) return;
			GarmentMaterial baseMat = TrousersMaterial(settings);
			int32 nFrontTris = (count / 2) / 3;
			for (int32 i = 0; i + 2 < count; i += 3)
			{
				GarmentMaterial mat = baseMat;
				if (!paintedTriangles.empty() && nFrontTris > 0)
				{
					int32 triIdx = (i / 3) % nFrontTris;
					auto it = paintedTriangles.find(triIdx);
					if (it != paintedTriangles.end())
					{
						mat.colour = it->second;
						mat.keepsTextures = false;
					}
				}
				GarmentDrawCorner c[3];
				for (int32 j = 0; j < 3; j++)
				{
					int32 k = i + j;
					c[j].position = drawPositions[(size_t)k];
					c[j].normal = k < (int32)drawNormals.size() ? drawNormals[(size_t)k] : Vec3{ 0, 0, 1 };
					c[j].uv = drawUVs[(size_t)k];
					c[j].material = mat;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		const Vec2* DrawUVs(OUT int32& count) const override
		{
			count = (int32)drawUVs.size();
			return drawUVs.empty() ? nullptr : drawUVs.data();
		}

		void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (!isBuilt) return;
			SkinBodyVertices(pose);
		}

		SkinLinks GetSkinLinkData() const override
		{
			SkinLinks d;
			d.links = debugLinks.empty() ? nullptr : debugLinks.data();
			d.linkCount = (int32)debugLinks.size();
			d.clothPositions = skinnedPositions.empty() ? nullptr : skinnedPositions.data();
			d.clothCount = (int32)skinnedPositions.size();
			const auto& bodyPos = skinnedBodyPositions.size() == bodyBindPositions.size() ? skinnedBodyPositions : bodyBindPositions;
			d.bodyPositions = bodyPos.empty() ? nullptr : bodyPos.data();
			d.bodyCount = (int32)bodyPos.size();
			d.bodyTriangles = bodyTriangles.empty() ? nullptr : bodyTriangles.data();
			d.bodyTriangleCount = (int32)bodyTriangles.size();
			return d;
		}

		void Clear() override
		{
			isBuilt = false;
			bindPositions.clear();
			bindNormals.clear();
			skinWeights.clear();
			paletteBones.clear();
			skinnedPositions.clear();
			skinnedNormals.clear();
			corners.clear();
			cornerUVs.clear();
			coveredBodyTriangles.clear();
			drawPositions.clear();
			drawNormals.clear();
			drawUVs.clear();
			debugLinks.clear();
			bodyBindPositions.clear();
			bodyBindWeights.clear();
			bodyTriangles.clear();
			skinnedBodyPositions.clear();
			settledBindPositions.clear();
		}

		void SkinBodyVertices(Dolls::Skinning::ISkeletonPose& pose)
		{
			size_t n = bodyBindPositions.size();
			skinnedBodyPositions.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				const auto& bw = bodyBindWeights[i];
				Vec3 p{ 0, 0, 0 };
				float sum = 0;
				for (int32 k = 0; k < 4; k++)
				{
					float w = bw.weight[k];
					if (w <= 0.0f || bw.bone[k] < 0 || bw.bone[k] >= pose.BoneCount()) continue;
					p = p + TransformPosition(pose.GetSkinMatrix(bw.bone[k]), bodyBindPositions[i]) * w;
					sum += w;
				}
				skinnedBodyPositions[i] = sum > 0.0f ? p * (1.0f / sum) : bodyBindPositions[i];
			}
		}

		// Flares the top 3 cm of the waistband out radially, from nothing 3 cm below the waist to flareMetres at the waist, from the settled particles
		void ApplyWaistbandFlare()
		{
			if (settledBindPositions.size() != bindPositions.size()) return;
			bindPositions = settledBindPositions;
			if (waistbandFlare <= 0.0f || bindPositions.empty()) return;
			Vec3 axis{ 0, 0, 0 };
			for (auto& q : settledBindPositions) axis = axis + q;
			axis = axis * (1.0f / (float)settledBindPositions.size());
			constexpr float BAND = 0.03f;
			for (auto& q : bindPositions)
			{
				float t = clamp((q.z - (waistHeight - BAND)) / BAND, 0.0f, 1.0f);
				if (t <= 0.0f) continue;
				t = t * t * (3.0f - 2.0f * t);
				Vec3 radial{ q.x - axis.x, q.y - axis.y, 0 };
				float r = Length(radial);
				if (r < 1.0e-4f) continue;
				q = q + radial * (waistbandFlare * t / r);
			}
		}

		void SetWaistbandFlare(float flareMetres) override
		{
			flareMetres = max(0.0f, flareMetres);
			if (flareMetres == waistbandFlare) return;
			waistbandFlare = flareMetres;
			if (!isBuilt) return;
			ApplyWaistbandFlare();
			skinnedPositions.clear();
			skinnedNormals.clear();
		}

		float WaistHeight() const override { return isBuilt ? waistHeight : 0.0f; }

		const Vec3* BindPositions(OUT int32& count) const override
		{
			count = isBuilt ? (int32)bindPositions.size() : 0;
			return count > 0 ? bindPositions.data() : nullptr;
		}

		void Free() override { delete this; }
	};

	ISkinnedTrousersGeometry* CreateSkinnedTrousersGeometry()
	{
		return new SkinnedTrousersGeometry();
	}
}
