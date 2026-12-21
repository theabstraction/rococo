// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>

// Procedural shoe soles, shoes, sandals and boots (rococo.animatrix).
//
// The fitting, the sole, upper, sandal and boot geometry, the normals, gloss, AO and skin weights are the work of rococo.apparel (IShoeGeometry, rococo.apparel.h).
// This file finds the doll in the ECS, gives its bind-pose sub models to rococo.apparel, and builds and poses the renderer mesh from the draw data it gives back,
// with the animatrix's own materials. It owns the entity of the shoes.

namespace Rococo::Animatrix
{
	using namespace Rococo::Components;

	namespace
	{
	// Gathers the doll for rococo.apparel from the animatrix's ECS entities: the body's sub model and pose, and the followers' sub models.
	// A follower named "Hair" is not skin, so it is passed as nullptr, as the animatrix used to skip it
	inline bool GatherDollApparelInput(const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount,
		std::vector<const Dolls::Geometry::ISubModel*>& followerModels, OUT Apparel::DollApparelInput& input)
	{
		auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
		auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
		auto* pose = skeleton ? skeleton->DollPose() : nullptr;
		if (!subModel || !pose) return false;
		followerModels.assign((size_t)max(followerCount, 0), nullptr);
		for (int32 i = 0; followerIds && i < followerCount; i++)
		{
			if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
			auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
			followerModels[(size_t)i] = followerSkel ? followerSkel->DollSubModel() : nullptr;
		}
		input.body = subModel;
		input.pose = pose;
		input.followers = followerModels.empty() ? nullptr : followerModels.data();
		input.followerCount = followerCount;
		input.leftLeg = doll.leftLeg.c_str();
		input.rightLeg = doll.rightLeg.c_str();
		input.modelForward = doll.modelForward;
		input.capsules = doll.weaponRig.capsules;
		input.capsuleCount = doll.weaponRig.capsuleCount;
		return true;
	}
	}

	class ShoeSoles final : public IShoeSoles
	{
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		SolesGuiSettings settings;
		AutoFree<Apparel::IShoeGeometry> geometry = Apparel::CreateShoeGeometry();

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		float LiftHeight() const override { return IsCreated() ? geometry->LiftHeight() : 0.0f; }

		bool RebuildMesh(Platform& platform)
		{
			if (!geometry || !geometry->IsBuilt() || meshName.length() == 0) return false;
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count <= 0 || !pos || !nrm) return false;
			const Vec2* uvs = geometry->CornerUVs();
			const uint8* isUpper = geometry->CornerIsUpper();
			const float* gloss = geometry->CornerGloss();
			const float* ao = geometry->CornerAO();

			RGBAb tint(settings.colour.red, settings.colour.green, settings.colour.blue, 255);
			auto mat = Graphics::MaterialVertexData::Untextured(tint, 0.25f);
			RGBAb upperTint(settings.upperColour.red, settings.upperColour.green, settings.upperColour.blue, 255);
			auto upperMat = Graphics::MaterialVertexData::Untextured(upperTint, 0.35f);
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			// Both sides, as the trousers are drawn, so the sole is seen whichever way the rim winds its triangles. The draw mesh already holds both sides, front then back
			for (int32 i = 0; i + 2 < count; i += 3)
			{
				Graphics::ObjectVertex v[3];
				for (int32 j = 0; j < 3; j++)
				{
					int32 c = i + j;
					v[j].position = pos[c];
					v[j].normal = nrm[c];
					v[j].uv = uvs[c];
					v[j].material = isUpper[c] ? upperMat : mat;
					float a = ao[c];
					if (a < 0.999f)
					{
						// The folded collar rim, darkened in proportion to the upper colour, so a new upper colour keeps the AO rim
						RGBAb& col = v[j].material.colour;
						col.red = (uint8)clamp((int32)(col.red * a + 0.5f), 0, 255);
						col.green = (uint8)clamp((int32)(col.green * a + 0.5f), 0, 255);
						col.blue = (uint8)clamp((int32)(col.blue * a + 0.5f), 0, 255);
					}
					v[j].material.gloss = gloss[c];
				}
				mb.AddTriangle(v[0], v[1], v[2]);
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			return hasMesh;
		}

		bool Create(Platform& platform, cstr name, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const SolesGuiSettings& solesSettings) override
		{
			Destroy(platform);
			if (!bodyId || !geometry) return false;
			meshName = HString(name);
			settings = solesSettings;

			Apparel::DollApparelInput input;
			std::vector<const Dolls::Geometry::ISubModel*> followerModels;
			if (!GatherDollApparelInput(doll, bodyId, followerIds, followerCount, followerModels, input)) return false;

			if (!geometry->Build(input, solesSettings)) return false;
			if (!RebuildMesh(platform))
			{
				geometry->Clear();
				return false;
			}

			entityId = platform.world.ECS.NewROID();
			auto soleBody = API::ForIBodyComponent::Add(entityId);
			if (auto dollBody = API::ForIBodyComponent::Get(bodyId))
			{
				soleBody->SetModelMatrix(dollBody->Model());
				soleBody->SetScale(dollBody->Scale());
			}
			else
			{
				soleBody->SetModelMatrix(Matrix4x4::Identity());
				soleBody->SetScale(Vec3{ 1, 1, 1 });
			}
			soleBody->SetMeshByName(to_fstring(name));
			Update(platform, bodyId);
			return true;
		}

		void SetAppearance(Platform& platform, const SolesGuiSettings& appearance) override
		{
			settings.colour = appearance.colour;
			settings.upperColour = appearance.upperColour;
			settings.soleGloss = appearance.soleGloss;
			settings.upperGloss = appearance.upperGloss;
			if (geometry) geometry->SetAppearance(settings);
			if (!IsCreated()) return;
			RebuildMesh(platform);
		}

		void Update(Platform& platform, Components::ROID bodyId) override
		{
			if (!IsCreated() || !bodyId) return;
			auto dollBody = API::ForIBodyComponent::Get(bodyId);
			auto soleBody = API::ForIBodyComponent::Get(entityId);
			if (dollBody && soleBody)
			{
				soleBody->SetModelMatrix(dollBody->Model());
				soleBody->SetScale(dollBody->Scale());
			}
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose) return;

			geometry->Pose(*pose);
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count <= 0 || !pos || !nrm) return;
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, pos, nrm, (uint32)count);
		}

		const uint8* HiddenFootTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->HiddenFootTriangles(count);
		}

		void Destroy(Platform& platform) override
		{
			if (entityId && platform.world.ECS.IsActive(entityId)) platform.world.ECS.Deprecate(entityId);
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			if (geometry) geometry->Clear();
		}

		void Free() override { delete this; }
	};

	IShoeSoles* CreateShoeSoles()
	{
		return new ShoeSoles();
	}

	void ApplySoleLift(Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, float lift, SoleLiftState& state)
	{
		auto body = API::ForIBodyComponent::Get(bodyId);
		if (!body)
		{
			state = SoleLiftState();
			return;
		}
		Matrix4x4 m = body->Model();
		float z = m.row2.w;
		float base = z;
		if (state.applied && fabsf(z - state.lastZ) < 1.0e-6f) base = z - state.lift;
		float newZ = base + lift;
		state.applied = true;
		state.lift = lift;
		state.lastZ = newZ;
		if (newZ == z) return;
		m.row2.w = newZ;
		body->SetModelMatrix(m);
		for (int32 i = 0; followerIds && i < followerCount; i++)
		{
			auto follower = API::ForIBodyComponent::Get(followerIds[i]);
			if (!follower) continue;
			Matrix4x4 fm = follower->Model();
			fm.row2.w += newZ - z;
			follower->SetModelMatrix(fm);
		}
	}

	void FollowDollModel(Components::ROID dollBodyId, Components::ROID garmentId)
	{
		if (!dollBodyId || !garmentId) return;
		auto dollBody = API::ForIBodyComponent::Get(dollBodyId);
		auto garment = API::ForIBodyComponent::Get(garmentId);
		if (!dollBody || !garment) return;
		garment->SetModelMatrix(dollBody->Model());
		garment->SetScale(dollBody->Scale());
	}

	void LiftWorldEntity(Components::ROID garmentId, float lift)
	{
		if (!garmentId) return;
		auto garment = API::ForIBodyComponent::Get(garmentId);
		if (!garment) return;
		garment->SetModelMatrix(Matrix4x4::Translate(Vec3{ 0, 0, lift }));
	}
}
