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


	// Copies the finished draw corners rococo.apparel gives into the mesh builder, filling in the texture ids of textureSource for a material that keeps its textures
	struct MeshBuilderDrawSink final : Apparel::IApparelDrawSink
	{
		Graphics::IMeshBuilder& mb;
		const Graphics::MaterialVertexData& textureSource;

		MeshBuilderDrawSink(Graphics::IMeshBuilder& _mb, const Graphics::MaterialVertexData& _textureSource) : mb(_mb), textureSource(_textureSource) {}

		static Graphics::ObjectVertex ToVertex(const Apparel::GarmentDrawCorner& c, const Graphics::MaterialVertexData& textureSource)
		{
			Graphics::ObjectVertex v;
			v.position = c.position;
			v.normal = c.normal;
			v.uv = c.uv;
			v.material = textureSource;
			v.material.colour = c.material.colour;
			v.material.gloss = c.material.gloss;
			if (!c.material.keepsTextures)
			{
				v.material.txColourId = Graphics::TextureSliceId(-1);
				v.material.txNormalId = Graphics::TextureSliceId(-1);
			}
			return v;
		}

		void AddTriangle(const Apparel::GarmentDrawCorner& a, const Apparel::GarmentDrawCorner& b, const Apparel::GarmentDrawCorner& c) override
		{
			mb.AddTriangle(ToVertex(a, textureSource), ToVertex(b, textureSource), ToVertex(c, textureSource));
		}
	};

	class ShoeSoles final : public IShoeSoles
	{
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		SolesSettings settings;
		AutoFree<Apparel::IShoeGeometry> geometry = Apparel::CreateShoeGeometry();

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		float LiftHeight() const override { return IsCreated() ? geometry->LiftHeight() : 0.0f; }

		void RebuildMesh(Platform& platform)
		{
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The soles mesh %s cannot be rebuilt: the soles have not been built", meshName.c_str());
			}
			if (meshName.length() == 0)
			{
				Throw(0, "The soles mesh cannot be rebuilt: the soles have no mesh name");
			}
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count <= 0 || !pos || !nrm)
			{
				Throw(0, "The soles mesh %s cannot be rebuilt: the built soles have no draw corners", meshName.c_str());
			}

			// The sole and upper colours, the AO rim and each corner's gloss are rococo.apparel's rules: it gives the finished draw corners with their materials
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			// Both sides, as the trousers are drawn, so the sole is seen whichever way the rim winds its triangles. The draw mesh already holds both sides, front then back
			MeshBuilderDrawSink sink(mb, Graphics::MaterialVertexData());
			geometry->WriteDrawCorners(settings, sink);
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The soles mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}
		}

		void Create(Platform& platform, cstr name, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, const SolesSettings& solesSettings) override
		{
			Destroy(platform);
			if (!bodyId)
			{
				Throw(0, "IShoeSoles::Create: the soles %s cannot be made for the body %s: no body entity was given", name, doll.body.c_str());
			}
			if (!geometry)
			{
				Throw(0, "IShoeSoles::Create: the soles %s have no rococo.apparel shoe geometry", name);
			}
			meshName = HString(name);
			settings = solesSettings;

			Apparel::DollApparelInput input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			ApparelInput::GatherDollApparelInput(doll, bodyId, appendageIds, appendageCount, appendageModels, input);

			try
			{
				geometry->Build(input, solesSettings);
				RebuildMesh(platform);

				entityId = platform.world.ECS.NewROID();
				auto soleBody = API::ForIBodyComponent::Add(entityId);
				if (auto dollBody = API::ForIBodyComponent::Get(bodyId))
				{
					soleBody->SetModelMatrix(dollBody->Model());
					soleBody->SetScale(dollBody->Scale());
				}
				else
				{
					Throw(0, "IShoeSoles::Create: the soles %s cannot be placed: the body %s, entity #%llX, has no body component", name, doll.body.c_str(), (unsigned long long) bodyId.Value());
				}
				soleBody->SetMeshByName(to_fstring(name));
				Update(platform, bodyId);
			}
			catch (IException&)
			{
				// Leave no half made soles, and let the caller see why they could not be made
				Destroy(platform);
				throw;
			}
		}

		void SetAppearance(Platform& platform, const SolesSettings& appearance) override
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
			if (!IsCreated()) return;
			if (!bodyId)
			{
				Throw(0, "IShoeSoles::Update: the soles %s are created, but no body entity was given to pose them from", meshName.c_str());
			}
			auto dollBody = API::ForIBodyComponent::Get(bodyId);
			auto soleBody = API::ForIBodyComponent::Get(entityId);
			if (dollBody && soleBody)
			{
				soleBody->SetModelMatrix(dollBody->Model());
				soleBody->SetScale(dollBody->Scale());
			}
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose)
			{
				Throw(0, "IShoeSoles::Update: the soles %s are created, but the body entity #%llX has no doll pose to pose them from. Bind the body to its doll with BindSkinnedBody", meshName.c_str(), (unsigned long long) bodyId.Value());
			}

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

	void ApplySoleLift(Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, float lift, SoleLiftState& state)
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
		for (int32 i = 0; appendageIds && i < appendageCount; i++)
		{
			auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
			if (!appendage) continue;
			Matrix4x4 fm = appendage->Model();
			fm.row2.w += newZ - z;
			appendage->SetModelMatrix(fm);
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
