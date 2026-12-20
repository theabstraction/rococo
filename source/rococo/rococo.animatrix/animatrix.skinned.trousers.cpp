// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned trousers of the rococo.animatrix stage, behind ISkinnedTrousers (animatrix.impl.h):
// drafts and settles tailored trousers in the doll's bind model space, transfers skinning weights from the body, keeping each leg's panels to the pelvis and that leg,
// and deforms the trousers mesh each frame from the doll's live pose.
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>
#include <unordered_map>

namespace Rococo::Animatrix
{
	class SkinnedTrousers final : public ISkinnedTrousers
	{
		static constexpr float TROUSER_UV_METRES = 0.5f;
		static constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		static constexpr int32 MAX_COLLIDER_TRIANGLES = 20000;
		static constexpr float MESH_CLEARANCE = 0.006f;
		static constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;
		static constexpr int32 SETTLE_FRAMES = 45;

		class BindDollTailoring final : public Tailor::IDollTailoring
		{
		public:
			std::vector<Tailor::TailorCapsule> capsules;
			Vec3 forward{ 1, 0, 0 };
			Vec3 up{ 0, 0, 1 };

			int32 BodyCapsuleCount() const override { return (int32)capsules.size(); }

			Tailor::TailorCapsule GetBodyCapsule(int32 index) const override
			{
				return index >= 0 && index < (int32)capsules.size() ? capsules[(size_t)index] : Tailor::TailorCapsule();
			}

			void GetBodyFrame(Vec3& outForward, Vec3& outUp) const override
			{
				outForward = forward;
				outUp = up;
			}
		};

		static Tailor::ETailorBodyPart ToTailorPart(EBodyPart part)
		{
			switch (part)
			{
			case EBodyPart::Pelvis: return Tailor::ETailorBodyPart::Pelvis;
			case EBodyPart::Torso: return Tailor::ETailorBodyPart::Torso;
			case EBodyPart::Head: return Tailor::ETailorBodyPart::Head;
			case EBodyPart::UpperArm: return Tailor::ETailorBodyPart::UpperArm;
			case EBodyPart::Forearm: return Tailor::ETailorBodyPart::Forearm;
			case EBodyPart::Thigh: return Tailor::ETailorBodyPart::Thigh;
			case EBodyPart::Shin: return Tailor::ETailorBodyPart::Shin;
			default: return Tailor::ETailorBodyPart::Other;
			}
		}

		static int32 FindBoneByName(ArrayInternal<Dolls::Geometry::Bone> bones, cstr name)
		{
			if (!name || !*name) return -1;
			for (size_t i = 0; i < bones.nElements; i++)
			{
				cstr boneName = bones.data[i].boneName;
				if (boneName && Strings::EqI(boneName, name)) return (int32)i;
			}
			return -1;
		}

		static Tailor::GarmentSkinWeights ExtractVertexWeights(const Dolls::Geometry::Vertex& v, const int32* followerToBodyMap, int32 followerBoneCount, ArrayInternal<Dolls::Geometry::Bone> followerBones)
		{
			Dolls::Geometry::Influence mapped[Dolls::Geometry::Vertex::MAX_INFLUENCES];
			int32 mappedCount = 0;
			for (int32 k = 0; k < Dolls::Geometry::Vertex::MAX_INFLUENCES; k++)
			{
				auto inf = v.influences[k];
				if (inf.weight <= 0) continue;
				int32 boneId = inf.boneId;
				if (followerToBodyMap != nullptr)
				{
					int32 resolved = -1;
					int32 cursor = boneId;
					int32 guard = 0;
					while (cursor >= 0 && cursor < followerBoneCount && guard < 64)
					{
						if (followerToBodyMap[cursor] >= 0)
						{
							resolved = followerToBodyMap[cursor];
							break;
						}
						if ((size_t)cursor >= followerBones.nElements) break;
						int32 parent = followerBones.data[cursor].parentBoneId;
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

		static void AppendSkinnedCollider(const Dolls::Geometry::ISubModel& subModel, const int32* followerToBodyMap, int32 followerBoneCount,
			std::vector<Vec3>& outVertices, std::vector<Tailor::GarmentSkinWeights>& outWeights, std::vector<Maths::Triangulation::IndexTriangle>& outTriangles)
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
			auto followerBones = subModel.GetBoneArray();
			int32 firstVertex = (int32)outVertices.size();
			for (size_t i = 0; i < vertices.nElements; i++)
			{
				outVertices.push_back(vertices.data[i].position);
				outWeights.push_back(ExtractVertexWeights(vertices.data[i], followerToBodyMap, followerBoneCount, followerBones));
			}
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

		static RGBAb ColourTint(EShirtSleeveColour colour, RGBAb fallback)
		{
			switch (colour)
			{
			case EShirtSleeveColour::White: return RGBAb(244, 244, 246, 255);
			case EShirtSleeveColour::Black: return RGBAb(34, 34, 40, 255);
			case EShirtSleeveColour::Red:   return RGBAb(196, 44, 44, 255);
			case EShirtSleeveColour::Blue:  return RGBAb(52, 112, 212, 255);
			case EShirtSleeveColour::Green: return RGBAb(46, 148, 76, 255);
			case EShirtSleeveColour::Navy:  return RGBAb(34, 52, 108, 255);
			case EShirtSleeveColour::Gold:  return RGBAb(218, 174, 48, 255);
			default: return fallback;
			}
		}

		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;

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
		ESkinLinkDebug linkDebugMode = ESkinLinkDebug::Off;
		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> bodyBindPositions;
		std::vector<Tailor::GarmentSkinWeights> bodyBindWeights;
		std::vector<Maths::Triangulation::IndexTriangle> bodyTriangles;
		std::vector<Vec3> skinnedBodyPositions;
		Components::ROID debugEntityId;
		TrousersGuiSettings settings;
		float waistHeight = 0; // Of the trouser waist, along the body up axis
		std::vector<Vec3> settledBindPositions; // The settled bind particles before any waistband flare
		float waistbandFlare = 0;              // Metres the top of the waistband is flared out, while a tucked shirt is shown

		bool IsCreated() const override { return entityId && hasMesh; }
		Components::ROID EntityId() const override { return entityId; }

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			count = IsCreated() ? (int32)coveredBodyTriangles.size() : 0;
			return count > 0 ? coveredBodyTriangles.data() : nullptr;
		}

		bool RebuildMesh(Platform& platform)
		{
			if (corners.empty() || meshName.length() == 0) return false;
			RGBAb tint = settings.useCustomColour ? RGBAb(settings.customColour.red, settings.customColour.green, settings.customColour.blue, 255) : ColourTint(settings.colour, RGBAb(58, 64, 84, 255));
			auto mat = Graphics::MaterialVertexData::Untextured(tint, clamp(settings.gloss, 0.0f, 1.0f));
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			size_t nTris = corners.size() / 3;
			const Vec3* pos = skinnedPositions.empty() ? bindPositions.data() : skinnedPositions.data();
			const Vec3* nrm = skinnedNormals.empty() ? bindNormals.data() : skinnedNormals.data();
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t t = 0; t < nTris; t++)
				{
					Graphics::ObjectVertex v[3];
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						int32 k = order[j];
						int32 p = corners[3 * t + (size_t)k];
						v[j].position = pos[p];
						v[j].normal = pass == 0 ? nrm[p] : -nrm[p];
						v[j].uv = cornerUVs[3 * t + (size_t)k];
						v[j].material = mat;
					}
					mb.AddTriangle(v[0], v[1], v[2]);
				}
			}
			mb.End(true, false);
			// The trousers cast shadows, as the body did under them
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			bool hasWeave = ShirtWeave::IsShaderAvailable(platform, settings.weave);
			EShirtWeave weave = hasWeave ? settings.weave : EShirtWeave::Plain;
			if (hasWeave || ShirtWeave::IsShaderAvailable(platform, EShirtWeave::Plain))
			{
				platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, to_fstring(ShirtWeave::PixelShaderPath(weave)), false);
			}
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			return hasMesh;
		}

		void ComputeBodyCoverage(const Dolls::Geometry::ISubModel& subModel, const Tailor::IDollTailoring& bindBody, const Tailor::TailorMeasurements& measurements, const Tailor::TrouserMeasurements& tm, const std::vector<Maths::Physics::ParticleTriangle>& clothTriangles)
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
			case ETrouserLength::Shorts: hemH = tm.crotchHeight - 0.45f * (tm.crotchHeight - kneeH); break;
			case ETrouserLength::Knee:   hemH = kneeH - 0.05f; break;
			case ETrouserLength::Capri:  hemH = 0.5f * (kneeH + ankleH); break;
			default: break;
			}
			hemH = min(hemH, tm.crotchHeight - 0.05f);

			constexpr float WAIST_MARGIN = 0.025f; // Skin above the waistband, less this, stays visible
			constexpr float HEM_MARGIN = 0.03f;    // Skin below the hem, less this, stays visible
			float top = tm.waistHeight - WAIST_MARGIN;
			float groinBottom = tm.crotchHeight - 0.06f;
			float bottom = settings.length == ETrouserLength::Shorts ? groinBottom : max(groinBottom, hemH + HEM_MARGIN);
			const uint32 legRegions = Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
			for (size_t t = 0; t < bodyTris.size() && t < coveredBodyTriangles.size(); t++)
			{
				if (coveredBodyTriangles[t]) continue;
				const auto& tri = bodyTris[t];
				if (tri.a < 0 || tri.b < 0 || tri.c < 0 || tri.a >= (int32)bodyVerts.size() || tri.b >= (int32)bodyVerts.size() || tri.c >= (int32)bodyVerts.size()) continue;
				float h = heightOf((bodyVerts[(size_t)tri.a] + bodyVerts[(size_t)tri.b] + bodyVerts[(size_t)tri.c]) * (1.0f / 3.0f));
				if (h > top || h < bottom) continue;
				bool isGroin = h >= groinBottom && (regions[t] & trouserRegions) != 0;
				bool isThigh = settings.length != ETrouserLength::Shorts && (regions[t] & legRegions) != 0;
				if (isGroin || isThigh) coveredBodyTriangles[t] = 1;
			}
		}

		bool Create(Platform& platform, cstr name, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const TrousersGuiSettings& trousersSettings) override
		{
			Destroy(platform);
			if (!bodyId) return false;
			meshName = HString(name);
			settings = trousersSettings;

			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!subModel || !pose) return false;

			try
			{
				auto bones = subModel->GetBoneArray();
				BindDollTailoring bindBody;
				auto& rig = doll.weaponRig;
				for (int32 i = 0; i < rig.capsuleCount && i < MAX_BODY_CAPSULES; i++)
				{
					auto& c = rig.capsules[i];
					int32 from = FindBoneByName(bones, c.from.c_str());
					int32 to = FindBoneByName(bones, c.to.c_str());
					if (from < 0 || to < 0) continue;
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
				if (!tailor->TryMeasure(bindBody, measurements)) return false;
				Tailor::TrouserMeasurements trouserMeasurements;
				if (!Tailor::TryMeasureTrousers(bindBody, measurements, trouserMeasurements)) return false;
				waistHeight = trouserMeasurements.waistHeight;

				std::vector<Vec3> colliderVerts;
				std::vector<Tailor::GarmentSkinWeights> colliderWeights;
				std::vector<Maths::Triangulation::IndexTriangle> colliderTris;
				AppendSkinnedCollider(*subModel, nullptr, 0, colliderVerts, colliderWeights, colliderTris);
				int32 bodyTriangleCount = (int32)colliderTris.size();
				for (int32 i = 0; i < followerCount; i++)
				{
					if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
					auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
					auto* followerModel = followerSkel ? followerSkel->DollSubModel() : nullptr;
					if (!followerModel) continue;
					auto followerBones = followerModel->GetBoneArray();
					std::vector<int32> boneMap(followerBones.nElements, -1);
					if (!boneMap.empty()) Dolls::IK::MapBonesByName(bones, followerBones, boneMap.data(), (int32)boneMap.size());
					AppendSkinnedCollider(*followerModel, boneMap.data(), (int32)boneMap.size(), colliderVerts, colliderWeights, colliderTris);
				}
				if (bodyTriangleCount > 0 && (int32)colliderTris.size() > bodyTriangleCount)
				{
					int32 kept = Tailor::RemoveFollowerTrianglesInsideBody(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyTriangleCount);
					colliderTris.resize((size_t)kept);
				}
				if (colliderTris.empty()) return false;

				auto& tess = platform.tesselators.cloth;
				Tailor::TrouserSpec spec;
				spec.length = (Tailor::ETrouserLength)clamp((int32)settings.length, 0, 3);
				spec.fit = clamp(settings.fit, -1.0f, 1.0f);
				Tailor::TrouserDraft draft;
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

				// The panels are all triangulated anticlockwise in the pattern, but the wrap turns the front left and the back right panels
				// inside out, so their normals point into the body and cancel those of the other panel along the seams, leaving a dark jagged seam.
				// Turn each triangle's normal out of the body before averaging them
				std::vector<Maths::Physics::ParticleTriangle> oriented(physTris, physTris + nTris);
				for (auto& tri : oriented)
				{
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
					if (Dot(n, outward) < 0.0f) std::swap(tri.b, tri.c);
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
				int32 panelCount = tess.PanelCount();
				std::vector<uint32> panelRegions((size_t)max(panelCount, 1), leftRegions | rightRegions);
				for (int32 p = 0; p < panelCount; p++)
				{
					Graphics::ID_CLOTH_PANEL id(p);
					bool isLeft = id == draft.panels[(int32)Tailor::ETrouserPanel::FrontLeft] || id == draft.panels[(int32)Tailor::ETrouserPanel::BackLeft];
					panelRegions[(size_t)p] = isLeft ? leftRegions : rightRegions;
				}
				std::vector<uint32> particleRegions((size_t)tess.ParticleCount(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions.data(), panelCount, particleRegions.data());
				std::vector<uint32> bodyRegions(colliderTris.size(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyRegions.data());

				std::vector<Tailor::GarmentSkinWeights> rawWeights((size_t)nParticles);
				debugLinks.assign((size_t)nParticles, Tailor::SkinTransferDebugLink());
				Tailor::SkinWeightTransferSettings transferSettings;
				transferSettings.smoothingPasses = 2;
				transferSettings.smoothingFactor = 0.5f;
				Tailor::TransferSkinWeights(bindPositions.data(), nParticles, physTris, nTris, colliderVerts.data(), colliderWeights.data(), (int32)colliderVerts.size(),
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

				std::vector<int32> kept;
				auto* pt = tess.ParticleTriangles();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
					kept.push_back(t);
				}
				corners.clear();
				cornerUVs.clear();
				for (int32 t = 0; t < nTris && t < (int32)kept.size(); t++)
				{
					auto& tri = physTris[t];
					int32 srcTri = kept[(size_t)t];
					const int32 front[3] = { tri.a, tri.c, tri.b };
					const int32 frontCorner[3] = { 0, 2, 1 };
					for (int32 k = 0; k < 3; k++)
					{
						corners.push_back(front[k]);
						cornerUVs.push_back(tessCornerUVs[3 * (size_t)srcTri + frontCorner[k]]);
					}
				}

				ApplyWaistbandFlare();
				skinnedPositions.clear();
				skinnedNormals.clear();
				if (!RebuildMesh(platform)) return false;

				entityId = platform.world.ECS.NewROID();
				auto trousersBody = Components::API::ForIBodyComponent::Add(entityId);
				if (auto dollBody = Components::API::ForIBodyComponent::Get(bodyId))
				{
					trousersBody->SetModelMatrix(dollBody->Model());
					trousersBody->SetScale(dollBody->Scale());
				}
				else
				{
					trousersBody->SetModelMatrix(Matrix4x4::Identity());
					trousersBody->SetScale(Vec3{ 1, 1, 1 });
				}
				trousersBody->SetMeshByName(to_fstring(name));

				std::vector<Maths::Physics::ParticleTriangle> clothTriangles(physTris, physTris + nTris);
				ComputeBodyCoverage(*subModel, bindBody, measurements, trouserMeasurements, clothTriangles);

				Update(platform, bodyId);
				return true;
			}
			catch (IException&)
			{
				Destroy(platform);
				return false;
			}
		}

		void SetColourAndWeave(Platform& platform)
		{
			if (!IsCreated()) return;
			skinnedPositions.clear();
			skinnedNormals.clear();
			RebuildMesh(platform);
		}

		void SetAppearance(Platform& platform, const TrousersGuiSettings& appearance) override
		{
			settings.colour = appearance.colour;
			settings.useCustomColour = appearance.useCustomColour;
			settings.customColour = appearance.customColour;
			settings.weave = appearance.weave;
			settings.gloss = appearance.gloss;
			SetColourAndWeave(platform);
		}

		void SetColour(Platform& platform, EShirtSleeveColour colour) override
		{
			settings.colour = colour;
			SetColourAndWeave(platform);
		}

		void SetWeave(Platform& platform, EShirtWeave weave) override
		{
			settings.weave = weave;
			SetColourAndWeave(platform);
		}

		void Update(Platform& platform, Components::ROID bodyId) override
		{
			if (!IsCreated() || !bodyId) return;
			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto trousersBody = Components::API::ForIBodyComponent::Get(entityId);
			if (dollBody && trousersBody)
			{
				trousersBody->SetModelMatrix(dollBody->Model());
				trousersBody->SetScale(dollBody->Scale());
			}
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose || paletteBones.empty()) return;
			pose->ComputePalette(ArrayInternal<int32>{ paletteBones.data(), paletteBones.size() }, skinPalette.data());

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
			if (drawDirtyMesh(platform))
			{
			}

			if (trousersBody) trousersBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);
			if (linkDebugMode != ESkinLinkDebug::Off && !debugLinks.empty())
			{
				SkinBodyVertices(*pose);
				HString name;
				Strings::Format(name, "%s.skinlinks", meshName.c_str());
				SkinLinks::BuildMesh(platform, name.c_str(), linkDebugMode, debugLinks.data(), (int32)debugLinks.size(), skinnedPositions.data(), (int32)skinnedPositions.size(), skinnedBodyPositions.data(), (int32)skinnedBodyPositions.size(), bodyTriangles.data(), (int32)bodyTriangles.size(), debugEntityId);
				auto debugBody = Components::API::ForIBodyComponent::Get(debugEntityId);
				if (debugBody)
				{
					debugBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
					debugBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
				}
			}
		}

		bool drawDirtyMesh(Platform& platform)
		{
			// Update the dynamic mesh from the skinned particles, both sides
			if (corners.empty()) return false;
			std::vector<Vec3> drawPositions;
			std::vector<Vec3> drawNormals;
			size_t nTris = corners.size() / 3;
			drawPositions.reserve(6 * nTris * 3);
			drawNormals.reserve(6 * nTris * 3);
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t t = 0; t < nTris; t++)
				{
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						int32 p = corners[3 * t + (size_t)order[j]];
						drawPositions.push_back(skinnedPositions[(size_t)p]);
						drawNormals.push_back(pass == 0 ? skinnedNormals[(size_t)p] : -skinnedNormals[(size_t)p]);
					}
				}
			}
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, drawPositions.data(), drawNormals.data(), (uint32)drawPositions.size());
			return true;
		}

		void Destroy(Platform& platform) override
		{
			if (entityId && platform.world.ECS.IsActive(entityId)) platform.world.ECS.Deprecate(entityId);
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			bindPositions.clear();
			bindNormals.clear();
			skinWeights.clear();
			paletteBones.clear();
			skinnedPositions.clear();
			skinnedNormals.clear();
			corners.clear();
			cornerUVs.clear();
			coveredBodyTriangles.clear();
			meshName = HString();
			SkinLinks::DestroyMesh(platform, debugEntityId);
			debugLinks.clear();
			bodyBindPositions.clear();
			bodyBindWeights.clear();
			bodyTriangles.clear();
			skinnedBodyPositions.clear();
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

		void SetLinkDebugMode(ESkinLinkDebug mode) override
		{
			linkDebugMode = mode;
			if (linkDebugMode == ESkinLinkDebug::Off && IsCreated())
			{
				auto trousersBody = Components::API::ForIBodyComponent::Get(entityId);
				if (trousersBody) trousersBody->SetTransparency(0.0f);
			}
		}

		ESkinLinkDebug LinkDebugMode() const override { return linkDebugMode; }

		Components::ROID LinkDebugEntityId() const override
		{
			return linkDebugMode != ESkinLinkDebug::Off && IsCreated() ? debugEntityId : Components::ROID();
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
			if (!IsCreated()) return;
			ApplyWaistbandFlare();
			skinnedPositions.clear();
			skinnedNormals.clear();
		}

		float WaistHeight() const override { return IsCreated() ? waistHeight : 0.0f; }

		const Vec3* BindPositions(OUT int32& count) const override
		{
			count = IsCreated() ? (int32)bindPositions.size() : 0;
			return count > 0 ? bindPositions.data() : nullptr;
		}

		void Free() override { delete this; }
	};

	ISkinnedTrousers* CreateSkinnedTrousers()
	{
		return new SkinnedTrousers();
	}
}
