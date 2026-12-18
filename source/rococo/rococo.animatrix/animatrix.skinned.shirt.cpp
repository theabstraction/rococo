// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned shirt of rococo.animatrix stages (Locomotion, Weapons, etc.), behind ISkinnedShirt (animatrix.impl.h):
// drafts and settles a tailored shirt in the doll's bind model space, transfers skinning weights from the body (and non-Hair skin followers)
// via Rococo::Tailor::TransferSkinWeights (barycentric closest-triangle interpolation + Laplacian edge smoothing),
// and deforms the shirt mesh each frame from the doll's live ISkeletonPose.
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
#include <unordered_map>

namespace Rococo::Animatrix
{
	class SkinnedShirt final : public ISkinnedShirt
	{
		static constexpr float FACE_OFFSET = 0.0008f;
		static constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;
		static constexpr float SHIRT_UV_METRES = 0.5f;
		static constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		static constexpr int32 MAX_COLLIDER_TRIANGLES = 20000;
		static constexpr float SHIRT_MESH_CLEARANCE = 0.007f;
		static constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;
		static constexpr int32 SETTLE_FRAMES = 45;
		static constexpr cstr MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml";
		static constexpr cstr MATERIAL_NAME = "fabric.wool";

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

		static Tailor::GarmentSkinWeights ExtractVertexWeights(
			const Dolls::Geometry::Vertex& v,
			const int32* followerToBodyMap,
			int32 followerBoneCount,
			ArrayInternal<Dolls::Geometry::Bone> followerBones)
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

		static void AppendSkinnedCollider(
			const Dolls::Geometry::ISubModel& subModel,
			const int32* followerToBodyMap,
			int32 followerBoneCount,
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
			auto followerBones = subModel.GetBoneArray();
			int32 firstVertex = (int32)outVertices.size();
			outVertices.reserve(outVertices.size() + vertices.nElements);
			outWeights.reserve(outWeights.size() + vertices.nElements);
			for (size_t i = 0; i < vertices.nElements; i++)
			{
				outVertices.push_back(vertices.data[i].position);
				outWeights.push_back(ExtractVertexWeights(vertices.data[i], followerToBodyMap, followerBoneCount, followerBones));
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

		static Graphics::MaterialVertexData LoadShirtMaterial(Platform& platform)
		{
			auto flat = Graphics::MaterialVertexData::Untextured(RGBAb(70, 96, 150, 255), 0.05f);
			try
			{
				auto& materials = platform.graphics.renderer.Materials();
				Graphics::MaterialId id = materials.GetMaterialId(MATERIAL_NAME);
				if (!materials.IsDefined(id))
				{
					materials.LoadMaterialTextureFile(MATERIAL_FILE);
					materials.CommitMaterials();
					id = materials.GetMaterialId(MATERIAL_NAME);
				}
				if (materials.IsDefined(id))
				{
					Graphics::MaterialVertexData textured;
					textured.colour = RGBAb(255, 255, 255, 255);
					textured.txColourId = materials.GetMaterialColourTextureIndex(id);
					textured.txNormalId = materials.GetMaterialNormalTextureIndex(id);
					textured.gloss = 0.05f;
					return textured;
				}
			}
			catch (IException&)
			{
			}
			return flat;
		}

		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;

		std::vector<Vec3> bindPositions;
		std::vector<Vec3> bindNormals;
		std::vector<Tailor::GarmentSkinWeights> skinWeights; // Bone indices are indices into paletteBones
		std::vector<int32> paletteBones;
		std::vector<Matrix4x4> skinPalette;

		std::vector<Vec3> skinnedPositions;
		std::vector<Vec3> skinnedNormals;

		std::vector<int32> corners;
		std::vector<Vec2> uvs;
		std::vector<Vec3> drawPositions;
		std::vector<Vec3> drawNormals;

		void WriteDrawArrays(const Vec3* particlePos, const Vec3* particleNorm)
		{
			size_t half = corners.size() / 2;
			for (size_t i = 0; i < corners.size(); i++)
			{
				int32 idx = corners[i];
				bool isFront = i < half;
				Vec3 n = isFront ? particleNorm[idx] : -particleNorm[idx];
				drawPositions[i] = particlePos[idx] + n * FACE_OFFSET;
				drawNormals[i] = n;
			}
		}

	public:
		void Free() override
		{
			delete this;
		}

		bool IsCreated() const override { return hasMesh && (bool)entityId; }
		Components::ROID EntityId() const override { return entityId; }

		void Destroy(Platform& platform) override
		{
			if (entityId && platform.world.ECS.IsActive(entityId))
			{
				platform.world.ECS.Deprecate(entityId);
			}
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			bindPositions.clear();
			bindNormals.clear();
			skinWeights.clear();
			paletteBones.clear();
			skinPalette.clear();
			skinnedPositions.clear();
			skinnedNormals.clear();
			corners.clear();
			uvs.clear();
			drawPositions.clear();
			drawNormals.clear();
		}

		bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount) override
		{
			Destroy(platform);
			if (!bodyId) return false;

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
				if (!tailor->TryMeasure(bindBody, measurements) || !measurements.hasArms)
				{
					return false;
				}

				// Build collider mesh + per-vertex body skin weights in bind model space
				std::vector<Vec3> colliderVerts;
				std::vector<Tailor::GarmentSkinWeights> colliderWeights;
				std::vector<Maths::Triangulation::IndexTriangle> colliderTris;
				AppendSkinnedCollider(*subModel, nullptr, 0, colliderVerts, colliderWeights, colliderTris);

				for (int32 i = 0; i < followerCount; i++)
				{
					if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
					auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
					auto* followerModel = followerSkel ? followerSkel->DollSubModel() : nullptr;
					if (!followerModel) continue;

					auto followerBones = followerModel->GetBoneArray();
					std::vector<int32> boneMap(followerBones.nElements, -1);
					if (!boneMap.empty())
					{
						Dolls::IK::MapBonesByName(bones, followerBones, boneMap.data(), (int32)boneMap.size());
					}
					AppendSkinnedCollider(*followerModel, boneMap.data(), (int32)boneMap.size(), colliderVerts, colliderWeights, colliderTris);
				}

				if (colliderTris.empty()) return false;

				// Draft and settle the shirt in bind model space
				auto& tess = platform.tesselators.cloth;
				Tailor::ShirtStyle style;
				tailor->DraftShirt(measurements, style, tess);

				int32 tessTriCount = tess.TriangleCount();
				std::vector<Vec2> cornerUVs(3 * (size_t)tessTriCount);
				auto* vt = tess.VertexTriangles();
				auto* tessVerts = tess.Vertices();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					const int32 c[3] = { vt[t].a, vt[t].b, vt[t].c };
					for (int32 k = 0; k < 3; k++)
					{
						cornerUVs[3 * (size_t)t + k] = tessVerts[c[k]].pattern * (1.0f / SHIRT_UV_METRES);
					}
				}

				AutoFree<Tailor::IClothPhysicsSupervisor> physics(Tailor::CreateClothPhysics());
				physics->LoadFromTesselator(tess);

				Tailor::ClothPhysicsSettings physSettings;
				physSettings.particleRadius = SHIRT_PARTICLE_RADIUS;
				physSettings.bendStiffness = 0.35f;
				physSettings.damping = 0.45f;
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
				physics->SetColliderMesh(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), SHIRT_MESH_CLEARANCE);

				for (int32 frame = 0; frame < SETTLE_FRAMES; frame++)
				{
					physics->Advance(physSettings.stepSeconds);
				}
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

				// Transfer skinning weights from body + skin followers onto settled shirt particles
				std::vector<Tailor::GarmentSkinWeights> rawWeights((size_t)nParticles);
				Tailor::SkinWeightTransferSettings transferSettings;
				transferSettings.smoothingPasses = 2;
				transferSettings.smoothingFactor = 0.5f;
				// Region masks: bodice particles take weights from the torso and pelvis only, sleeve particles from their own arm only, and particles of the armhole seams,
				// welded from a bodice and a sleeve, from either. The smoothing passes then blend the weights across the seams
				std::vector<uint32> bodyRegions(colliderTris.size(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyRegions.data());

				const uint32 bodiceRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis;
				uint32 panelRegions[4] = { bodiceRegions, bodiceRegions, Tailor::BodyRegionMask::LeftArm, Tailor::BodyRegionMask::RightArm }; // EShirtPanel order: Front, Back, LeftSleeve, RightSleeve
				std::vector<uint32> particleRegions((size_t)tess.ParticleCount(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions, 4, particleRegions.data());
				bool haveParticleRegions = (int32)particleRegions.size() == nParticles;

				Tailor::TransferSkinWeights(
					bindPositions.data(),
					nParticles,
					physTris,
					nTris,
					colliderVerts.data(),
					colliderWeights.data(),
					(int32)colliderVerts.size(),
					colliderTris.data(),
					(int32)colliderTris.size(),
					transferSettings,
					rawWeights.data(),
					haveParticleRegions ? particleRegions.data() : nullptr,
					bodyRegions.data());

				// Compact used bone indices into a small palette for fast per-frame LBS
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
				skinnedPositions.resize((size_t)nParticles);
				skinnedNormals.resize((size_t)nParticles);

				// Build front + back face corner tables matching kept triangles
				std::vector<int32> kept;
				auto* pt = tess.ParticleTriangles();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
					kept.push_back(t);
				}

				corners.resize(6 * (size_t)nTris);
				uvs.resize(6 * (size_t)nTris);
				for (int32 t = 0; t < nTris; t++)
				{
					auto& tri = physTris[t];
					const int32 front[3] = { tri.a, tri.c, tri.b };
					const int32 frontCorner[3] = { 0, 2, 1 };
					const int32 back[3] = { tri.a, tri.b, tri.c };
					for (int32 k = 0; k < 3; k++)
					{
						corners[3 * (size_t)t + k] = front[k];
						uvs[3 * (size_t)t + k] = cornerUVs[3 * (size_t)kept[(size_t)t] + frontCorner[k]];
						corners[3 * (size_t)(nTris + t) + k] = back[k];
						uvs[3 * (size_t)(nTris + t) + k] = cornerUVs[3 * (size_t)kept[(size_t)t] + k];
					}
				}
				drawPositions.resize(corners.size());
				drawNormals.resize(corners.size());
				WriteDrawArrays(bindPositions.data(), bindNormals.data());

				auto material = LoadShirtMaterial(platform);
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(meshName));
				for (size_t i = 0; i + 2 < corners.size(); i += 3)
				{
					Graphics::ObjectVertex v[3];
					for (int32 k = 0; k < 3; k++)
					{
						v[k].position = drawPositions[i + k];
						v[k].normal = drawNormals[i + k];
						v[k].uv = uvs[i + k];
						v[k].material = material;
					}
					mb.AddTriangle(v[0], v[1], v[2]);
				}
				mb.End(true, false);
				// The double-sided zero-thickness shell would self-shadow, and the body underneath already casts the ground shadow
				mb.SetShadowCasting(to_fstring(meshName), false);

				AABB bounds;
				hasMesh = mb.TryGetByName(meshName, meshId, bounds);
				if (!hasMesh) return false;

				entityId = platform.world.ECS.NewROID();
				auto shirtBody = Components::API::ForIBodyComponent::Add(entityId);
				if (auto dollBody = Components::API::ForIBodyComponent::Get(bodyId))
				{
					shirtBody->SetModelMatrix(dollBody->Model());
					shirtBody->SetScale(dollBody->Scale());
				}
				else
				{
					shirtBody->SetModelMatrix(Matrix4x4::Identity());
					shirtBody->SetScale(Vec3{ 1, 1, 1 });
				}
				shirtBody->SetMeshByName(to_fstring(meshName));

				Update(platform, bodyId);
				return true;
			}
			catch (IException&)
			{
				Destroy(platform);
				return false;
			}
		}

		void Update(Platform& platform, Components::ROID bodyId) override
		{
			if (!IsCreated() || !bodyId) return;

			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto shirtBody = Components::API::ForIBodyComponent::Get(entityId);
			if (dollBody && shirtBody)
			{
				shirtBody->SetModelMatrix(dollBody->Model());
				shirtBody->SetScale(dollBody->Scale());
			}

			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose || paletteBones.empty()) return;

			pose->ComputePalette(ArrayInternal<int32>{ paletteBones.data(), paletteBones.size() }, skinPalette.data());

			size_t nParticles = bindPositions.size();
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
					const Matrix4x4& m = skinPalette[(size_t)sw.bone[k]];
					p = p + TransformPosition(m, bp) * w;
					n = n + TransformDirection(m, bn) * w;
				}
				skinnedPositions[i] = p;
				skinnedNormals[i] = NormalizeOr(n, bn);
			}

			WriteDrawArrays(skinnedPositions.data(), skinnedNormals.data());
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, drawPositions.data(), drawNormals.data(), (uint32)drawPositions.size());
		}
	};

	ISkinnedShirt* CreateSkinnedShirt()
	{
		return new SkinnedShirt();
	}
}
