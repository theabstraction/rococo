// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The garments of a doll dresser: the skinned shirt, the skinned trousers, the soles and the live-physics shirt, moved from the animatrix
// (animatrix.skinned.shirt.cpp, animatrix.skinned.trousers.cpp, animatrix.soles.cpp, animatrix.apparel.input.cpp and animatrix.cloth.stage.cpp).
// The drafting, settling, skinning, physics and layering are the work of rococo.apparel. This file finds the doll in the ECS, builds and poses the renderer meshes
// from the draw corners rococo.apparel gives, and owns the garments' entities. The debug draws stay in the animatrix

#include "rococo.apparel.rendering.internal.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.io.h>
#include <RAL/RAL.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Apparel;

namespace
{
	constexpr cstr MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml";
	constexpr cstr MATERIAL_NAME = "fabric.wool";

	// Copies the finished draw corners rococo.apparel gives into the mesh builder, filling in the texture ids of textureSource for a material that keeps its textures.
	// The one sink shared by every garment, where the animatrix had four copies of MeshBuilderDrawSink
	struct MeshBuilderDrawSink final : IApparelDrawSink
	{
		Graphics::IMeshBuilder& mb;
		const Graphics::MaterialVertexData& textureSource;

		MeshBuilderDrawSink(Graphics::IMeshBuilder& _mb, const Graphics::MaterialVertexData& _textureSource) : mb(_mb), textureSource(_textureSource) {}

		static Graphics::ObjectVertex ToVertex(const GarmentDrawCorner& c, const Graphics::MaterialVertexData& textureSource)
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

		void AddTriangle(const GarmentDrawCorner& a, const GarmentDrawCorner& b, const GarmentDrawCorner& c) override
		{
			mb.AddTriangle(ToVertex(a, textureSource), ToVertex(b, textureSource), ToVertex(c, textureSource));
		}
	};

	// The weave shaders, as the animatrix's ShirtWeave gives them. ShirtWeave stays in the animatrix, which the Cloth mode uses, so the library has its own copy
	namespace Weave
	{
		cstr PixelShaderPath(EShirtWeave weave)
		{
			switch (weave)
			{
			case EShirtWeave::Twill:       return "!shaders/compiled/g.weave.twill.ps";
			case EShirtWeave::Herringbone: return "!shaders/compiled/g.weave.herringbone.ps";
			case EShirtWeave::Basket:      return "!shaders/compiled/g.weave.basket.ps";
			default:                       return "!shaders/compiled/g.weave.ps";
			}
		}

		bool IsShaderAvailable(Platform& platform, EShirtWeave weave)
		{
			try
			{
				platform.graphics.renderer.Shaders().CreatePixelShader(PixelShaderPath(weave));
				return true;
			}
			catch (IException&)
			{
				return false;
			}
		}
	}

	GarmentMaterial ToGarmentMaterial(const Graphics::MaterialVertexData& m)
	{
		GarmentMaterial g;
		g.colour = m.colour;
		g.gloss = m.gloss;
		g.keepsTextures = m.txColourId != Graphics::TextureSliceId(-1);
		return g;
	}

	// The renderer material of a garment material. One that keeps its textures takes the texture ids of the fabric in texturedBase
	Graphics::MaterialVertexData ToRendererMaterial(const GarmentMaterial& g, const Graphics::MaterialVertexData& texturedBase)
	{
		Graphics::MaterialVertexData m = texturedBase;
		m.colour = g.colour;
		m.gloss = g.gloss;
		if (!g.keepsTextures)
		{
			m.txColourId = Graphics::TextureSliceId(-1);
			m.txNormalId = Graphics::TextureSliceId(-1);
		}
		return m;
	}

	// rococo.apparel chooses the weave; this checks which weave shaders the renderer has
	EShirtWeave ResolveAvailableWeave(Platform& platform, EShirtWeave requested, OUT bool& outHasWeave)
	{
		bool isRequestedAvailable = Weave::IsShaderAvailable(platform, requested);
		bool isPlainAvailable = requested != EShirtWeave::Plain && !isRequestedAvailable ? Weave::IsShaderAvailable(platform, EShirtWeave::Plain) : false;
		return ChooseAvailableWeave(requested, isRequestedAvailable, isPlainAvailable, outHasWeave);
	}

	// The fabric of a shirt: the weave shader's flat colour when a weave shader is there, else the wool texture, else a flat colour
	Graphics::MaterialVertexData LoadShirtMaterial(Platform& platform, EShirtWeave weave)
	{
		// The weave shader dyes the cloth with the vertex colour, so the bodice is the wool's average colour and no fabric texture is loaded
		bool hasWeave = false;
		ResolveAvailableWeave(platform, weave, hasWeave);
		if (hasWeave)
		{
			return ToRendererMaterial(ShirtBaseMaterial(true, false), Graphics::MaterialVertexData());
		}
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
				textured.txColourId = materials.GetMaterialColourTextureIndex(id);
				textured.txNormalId = materials.GetMaterialNormalTextureIndex(id);
				return ToRendererMaterial(ShirtBaseMaterial(false, true), textured);
			}
		}
		catch (IException&)
		{
			// Without the cooked assets the shirt is a flat colour
		}
		return ToRendererMaterial(ShirtBaseMaterial(false, false), Graphics::MaterialVertexData());
	}

	void ApplyWeaveShader(Platform& platform, cstr meshName, EShirtWeave weave)
	{
		bool hasWeave = false;
		EShirtWeave active = ResolveAvailableWeave(platform, weave, hasWeave);
		if (hasWeave)
		{
			platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(meshName), "!shaders/compiled/object.vs"_fstring, to_fstring(Weave::PixelShaderPath(active)), false);
		}
	}

	void DeprecateEntity(Platform& platform, Components::ROID& id)
	{
		if (id && platform.world.ECS.IsActive(id))
		{
			platform.world.ECS.Deprecate(id);
		}
		id = Components::ROID();
	}

	// Makes the garment's entity with a body component, placed as the doll's body is, and drawn with the mesh meshName
	Components::ROID CreateGarmentEntity(Platform& platform, cstr what, cstr meshName, const DollDresserBinding& binding)
	{
		Components::ROID id = platform.world.ECS.NewROID();
		auto garmentBody = Components::API::ForIBodyComponent::Add(id);
		if (auto dollBody = Components::API::ForIBodyComponent::Get(binding.bodyId))
		{
			garmentBody->SetModelMatrix(dollBody->Model());
			garmentBody->SetScale(dollBody->Scale());
		}
		else
		{
			platform.world.ECS.Deprecate(id);
			Throw(0, "The %s %s cannot be placed: the body %s, entity #%llX, has no body component. Give the body entity a body component before dressing it", what, meshName, binding.doll->body.c_str(), (unsigned long long) binding.bodyId.Value());
		}
		garmentBody->SetMeshByName(to_fstring(meshName));
		return id;
	}

	Dolls::Skinning::ISkeletonPose* RequirePose(cstr what, cstr meshName, Components::ROID bodyId)
	{
		if (!bodyId)
		{
			Throw(0, "The %s %s is made, but no body entity was given to pose it from. Give the doll dresser its body with ForIDollDresserComponent::Add(bodyId)", what, meshName, (unsigned long long) bodyId.Value());
		}
		auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
		auto* pose = skeleton ? skeleton->DollPose() : nullptr;
		if (!pose)
		{
			Throw(0, "The %s %s is made, but the body entity #%llX has no doll pose to pose it from. Bind the body to its doll with BindSkinnedBody", what, meshName, (unsigned long long) bodyId.Value());
		}
		return pose;
	}

	void UpdateMeshPositions(Platform& platform, ID_SYS_MESH meshId, const Vec3* pos, const Vec3* nrm, int32 count)
	{
		if (count > 0 && pos && nrm)
		{
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, pos, nrm, (uint32)count);
		}
	}

	// ---- The skinned shirt ----

	class DressedSkinnedShirt final : public IDressedSkinnedShirt
	{
		Platform& platform;
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		AutoFree<ISkinnedShirtGeometry> geometry = CreateSkinnedShirtGeometry();

		Graphics::MaterialVertexData bodiceMaterial;
		ShirtSettings settings;

		void RebuildMesh()
		{
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The shirt mesh %s cannot be rebuilt: the shirt has not been built", meshName.c_str());
			}
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count <= 0 || !pos || !nrm)
			{
				Throw(0, "The shirt mesh %s cannot be rebuilt: the built shirt has no draw corners", meshName.c_str());
			}

			// The colours of the parts, and which part each corner belongs to, are rococo.apparel's: it gives the finished draw corners with their materials
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			MeshBuilderDrawSink sink(mb, bodiceMaterial);
			geometry->WriteDrawCorners(ToGarmentMaterial(bodiceMaterial), settings, sink);
			mb.End(true, false);
			// The shirt casts shadows, as the body did under it: the body triangles it covers are collapsed, so without this their shadow is lost
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			if (bodiceMaterial.txColourId == Graphics::TextureSliceId(-1))
			{
				ApplyWeaveShader(platform, meshName.c_str(), settings.weave);
			}

			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The shirt mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}
		}

	public:
		DressedSkinnedShirt(Platform& _platform) : platform(_platform) {}

		bool IsCreated() const override { return hasMesh && (bool)entityId && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		ISkinnedShirtGeometry* Geometry() override { return geometry; }

		void InspectGeometry(Rococo::Function<void(const ISkinnedShirtGeometry&)> lambda) const override
		{
			if (geometry) lambda(*geometry);
		}

		void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (IsCreated()) geometry->UpdateSkinLinks(pose);
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->CoveredBodyTriangles(count);
		}

		void Destroy() override
		{
			DeprecateEntity(platform, entityId);
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			if (geometry) geometry->Clear();
		}

		void Create(const DollDresserBinding& binding, const ShirtSettings& shirtSettings) override
		{
			Destroy();
			cstr owner = binding.owner;
			if (!binding.bodyId)
			{
				Throw(0, "The shirt of %s cannot be made for the body %s: no body entity was given. Give the doll dresser its body with ForIDollDresserComponent::Add(bodyId)", owner, binding.doll->body.c_str());
			}
			HString name;
			Strings::Format(name, "%s.shirt", owner);
			meshName = name;
			settings = shirtSettings;

			DollApparelSource input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			GatherDollApparelInput(binding, appendageModels, input);

			try
			{
				geometry->Build(input, shirtSettings);

				// Build leaves the draw mesh in the bind pose, so the renderer mesh starts in the bind pose. Update poses it below
				bodiceMaterial = LoadShirtMaterial(platform, settings.weave);
				bodiceMaterial.gloss = clamp(shirtSettings.gloss, 0.0f, 1.0f);
				RebuildMesh();

				entityId = CreateGarmentEntity(platform, "shirt", meshName.c_str(), binding);
				Update(binding.bodyId);
			}
			catch (IException&)
			{
				// Leave no half made shirt, and let the caller see why it could not be made
				Destroy();
				throw;
			}
		}

		void RebuildAndAssignMesh()
		{
			RebuildMesh();
			if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
			{
				shirtBody->SetMeshByName(to_fstring(meshName.c_str()));
			}
		}

		void SetAppearance(const ShirtSettings& appearance) override
		{
			bool densityChanged = clamp(settings.meshDensityExp, 0, 6) != clamp(appearance.meshDensityExp, 0, 6);
			bool boningChanged = settings.boning != appearance.boning;
			bool weaveChanged = settings.weave != appearance.weave;
			settings = appearance;
			if (!IsCreated()) return;

			if (boningChanged)
			{
				geometry->SetBoningPattern(settings.boning);
			}

			if (densityChanged)
			{
				// rococo.apparel rewrites the draw arrays at the current subdivision from the posed particles, so the mesh stays posed
				geometry->SetMeshDensityExp(clamp(settings.meshDensityExp, 0, 6));
			}

			bodiceMaterial.gloss = clamp(settings.gloss, 0.0f, 1.0f);
			RebuildAndAssignMesh();

			if (weaveChanged)
			{
				if (bodiceMaterial.txColourId == Graphics::TextureSliceId(-1))
				{
					ApplyWeaveShader(platform, meshName.c_str(), settings.weave);
				}
				else
				{
					bodiceMaterial = LoadShirtMaterial(platform, settings.weave);
					bodiceMaterial.gloss = clamp(settings.gloss, 0.0f, 1.0f);
					RebuildAndAssignMesh();
				}
			}
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			if (geometry) geometry->SetPaintedTriangles(overrides, count);
			if (IsCreated()) RebuildAndAssignMesh();
		}

		void Update(Components::ROID bodyId) override
		{
			if (!IsCreated()) return;
			auto* pose = RequirePose("shirt", meshName.c_str(), bodyId);

			// Tucking or untucking changes whether the draw arrays carry the spare triangles. Pose then leaves the draw mesh in the bind pose for the new layout
			// and reports NeedsMeshRebuild, so the renderer mesh is made again from the bind-pose draw mesh and the shirt is posed again
			geometry->Pose(*pose);
			if (geometry->NeedsMeshRebuild())
			{
				// If the rebuild throws, MeshRebuilt is not called, so the rebuild is not taken as done
				RebuildMesh();
				if (auto rebuiltBody = Components::API::ForIBodyComponent::Get(entityId)) rebuiltBody->SetMeshByName(to_fstring(meshName.c_str()));
				geometry->MeshRebuilt();
				geometry->Pose(*pose);
			}

			FollowDollModel(bodyId, entityId);

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			UpdateMeshPositions(platform, meshId, pos, nrm, count);
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};

	// ---- The skinned trousers ----

	class DressedTrousers final : public IDressedTrousers
	{
		Platform& platform;
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		AutoFree<ISkinnedTrousersGeometry> geometry = CreateSkinnedTrousersGeometry();
		TrousersSettings settings;
		Vec3 wind{ 0, 0, 0 };
		bool isWindOn = false;
		float windGustiness = 0.0f;

		void RebuildMesh()
		{
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the trousers have not been built", meshName.c_str());
			}
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count <= 0 || !pos || !nrm)
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the built trousers have no draw corners", meshName.c_str());
			}

			// The colour and gloss are rococo.apparel's rules: it gives the finished draw corners with their material
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			MeshBuilderDrawSink sink(mb, Graphics::MaterialVertexData());
			geometry->WriteDrawCorners(settings, sink);
			mb.End(true, false);
			// The trousers cast shadows, as the body did under them
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			ApplyWeaveShader(platform, meshName.c_str(), settings.weave);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}
		}

	public:
		DressedTrousers(Platform& _platform) : platform(_platform) {}

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		ISkinnedTrousersGeometry* Geometry() override { return geometry; }

		void InspectGeometry(Rococo::Function<void(const ISkinnedTrousersGeometry&)> lambda) const override
		{
			if (geometry) lambda(*geometry);
		}

		void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) override
		{
			if (IsCreated()) geometry->UpdateSkinLinks(pose);
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->CoveredBodyTriangles(count);
		}

		void Destroy() override
		{
			DeprecateEntity(platform, entityId);
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			if (geometry) geometry->Clear();
		}

		void Create(const DollDresserBinding& binding, const TrousersSettings& trousersSettings) override
		{
			Destroy();
			if (!binding.bodyId)
			{
				Throw(0, "The trousers of %s cannot be made for the body %s: no body entity was given. Give the doll dresser its body with ForIDollDresserComponent::Add(bodyId)", binding.owner, binding.doll->body.c_str());
			}
			HString name;
			Strings::Format(name, "%s.trousers", binding.owner);
			meshName = name;
			settings = trousersSettings;

			DollApparelSource input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			GatherDollApparelInput(binding, appendageModels, input);

			try
			{
				geometry->Build(input, trousersSettings);

				// Build leaves the draw mesh in the bind pose, so the renderer mesh starts in the bind pose. Update poses it below
				RebuildMesh();

				entityId = CreateGarmentEntity(platform, "trousers", meshName.c_str(), binding);
				Update(binding.bodyId);
			}
			catch (IException&)
			{
				// Leave no half made trousers, and let the caller see why they could not be made
				Destroy();
				throw;
			}
		}

		void SetAppearance(const TrousersSettings& appearance) override
		{
			bool boningChanged = settings.boningSeams != appearance.boningSeams || settings.boningPockets != appearance.boningPockets;
			settings.colour = appearance.colour;
			settings.useCustomColour = appearance.useCustomColour;
			settings.customColour = appearance.customColour;
			settings.weave = appearance.weave;
			settings.gloss = appearance.gloss;
			settings.boningSeams = appearance.boningSeams;
			settings.boningPockets = appearance.boningPockets;
			if (!IsCreated()) return;
			if (boningChanged)
			{
				geometry->SetBoningOptions(settings.boningSeams, settings.boningPockets);
			}
			// The renderer mesh is made again from the bind-pose draw mesh, and the next Update poses it
			geometry->ResetDrawMeshToBindPose();
			RebuildMesh();
			if (auto trousersBody = Components::API::ForIBodyComponent::Get(entityId)) trousersBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			if (geometry) geometry->SetPaintedTriangles(overrides, count);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto trousersBody = Components::API::ForIBodyComponent::Get(entityId)) trousersBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void SetWind(cr_vec3 _wind, bool _isWindOn, float _gustiness) override
		{
			wind = _wind;
			isWindOn = _isWindOn;
			windGustiness = clamp(_gustiness, 0.0f, 1.0f);
			if (!isWindOn && geometry)
			{
				Maths::Physics::GustingWind calm;
				calm.speed = 0.0f;
				geometry->SetWind(calm, false);
			}
		}

		void ResetSimulation() override
		{
			if (geometry) geometry->ResetSimulation();
		}

		void SetBootOpenings(const BootOpening& leftBoot, const BootOpening& rightBoot) override
		{
			if (!IsCreated() || !geometry) return;
			if (!geometry->SetBootOpenings(leftBoot, rightBoot)) return;
			geometry->ResetDrawMeshToBindPose();
			RebuildMesh();
			if (auto trousersBody = Components::API::ForIBodyComponent::Get(entityId)) trousersBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void Update(Components::ROID bodyId, float dt = 0.0f) override
		{
			if (!IsCreated()) return;
			FollowDollModel(bodyId, entityId);
			auto* pose = RequirePose("trousers", meshName.c_str(), bodyId);

			Matrix4x4 dollModel = Matrix4x4::Identity();
			const Matrix4x4* pDollModel = nullptr;
			if (auto dollBody = Components::API::ForIBodyComponent::Get(bodyId))
			{
				dollModel = dollBody->Model();
				pDollModel = &dollModel;
			}

			if (isWindOn)
			{
				Vec3 localWind = pDollModel ? TransformDirection(InvertMatrix(dollModel), wind) : wind;
				Maths::Physics::GustingWind g;
				float horizontal = sqrtf(localWind.x * localWind.x + localWind.y * localWind.y);
				g.speed = horizontal;
				g.yaw = Radians{ horizontal > 0.0f ? atan2f(localWind.y, localWind.x) : 0.0f };
				g.gustiness = windGustiness;
				geometry->SetWind(g, true);
			}

			geometry->Advance(*pose, dt, pDollModel);

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			UpdateMeshPositions(platform, meshId, pos, nrm, count);
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};

	// ---- The soles ----

	class DressedSoles final : public IDressedSoles
	{
		Platform& platform;
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		ShoeSettings settings;
		AutoFree<IShoeGeometry> geometry = CreateShoeGeometry();

		void RebuildMesh()
		{
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The soles mesh %s cannot be rebuilt: the soles have not been built", meshName.c_str());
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

	public:
		DressedSoles(Platform& _platform) : platform(_platform) {}

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		float SoleLift() const override { return IsCreated() ? geometry->SoleLift() : 0.0f; }
		float PoseBindFeetForHeel(Dolls::Skinning::ISkeletonPose& pose) const override { return IsCreated() ? geometry->PoseBindFeetForHeel(pose) : 0.0f; }
		void SeatHeeledToes(Dolls::Skinning::ISkeletonPose& pose) const override { if (IsCreated()) geometry->SeatHeeledToes(pose); }

		const uint8* CoveredFootTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->CoveredFootTriangles(count);
		}

		void GetBootOpenings(OUT BootOpening& leftBoot, OUT BootOpening& rightBoot) const override
		{
			if (!IsCreated() || !geometry)
			{
				leftBoot = BootOpening{};
				rightBoot = BootOpening{};
				return;
			}
			geometry->GetBootOpenings(OUT leftBoot, OUT rightBoot);
		}

		void Destroy() override
		{
			DeprecateEntity(platform, entityId);
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			if (geometry) geometry->Clear();
		}

		void Create(const DollDresserBinding& binding, const ShoeSettings& solesSettings) override
		{
			Destroy();
			if (!binding.bodyId)
			{
				Throw(0, "The soles of %s cannot be made for the body %s: no body entity was given. Give the doll dresser its body with ForIDollDresserComponent::Add(bodyId)", binding.owner, binding.doll->body.c_str());
			}
			HString name;
			Strings::Format(name, "%s.soles", binding.owner);
			meshName = name;
			settings = solesSettings;

			DollApparelSource input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			GatherDollApparelInput(binding, appendageModels, input);

			try
			{
				geometry->Build(input, solesSettings);
				RebuildMesh();

				entityId = CreateGarmentEntity(platform, "soles", meshName.c_str(), binding);
				Update(binding.bodyId);
			}
			catch (IException&)
			{
				// Leave no half made soles, and let the caller see why they could not be made
				Destroy();
				throw;
			}
		}

		void SetAppearance(const ShoeSettings& appearance) override
		{
			settings.colour = appearance.colour;
			settings.upperColour = appearance.upperColour;
			settings.soleGloss = appearance.soleGloss;
			settings.upperGloss = appearance.upperGloss;
			if (geometry) geometry->SetAppearance(settings);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto soleBody = Components::API::ForIBodyComponent::Get(entityId)) soleBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			if (geometry) geometry->SetPaintedTriangles(overrides, count);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto soleBody = Components::API::ForIBodyComponent::Get(entityId)) soleBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void Update(Components::ROID bodyId) override
		{
			if (!IsCreated()) return;
			FollowDollModel(bodyId, entityId);
			auto* pose = RequirePose("soles", meshName.c_str(), bodyId);

			geometry->Pose(*pose);
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			UpdateMeshPositions(platform, meshId, pos, nrm, count);
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};

	// ---- The form-fitting sheer tights ----

	constexpr cstr TIGHTS_PIXEL_SHADER = "!shaders/compiled/g.tights.ps";

	bool TightsAssetExists(Platform& platform, cstr pingPath)
	{
		if (!pingPath || *pingPath == 0) return false;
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

	const DollSectionDescription* FindBodyPrimarySection(const DollDescription& doll)
	{
		for (int32 i = 0; i < doll.sectionCount; i++)
		{
			if (Strings::Eq(doll.sections[i].subModel, doll.body) && doll.sections[i].index == 0)
			{
				return &doll.sections[i];
			}
		}
		return nullptr;
	}

	class DressedTights final : public IDressedTights
	{
		Platform& platform;
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		DollDescription cachedDoll;
		AutoFree<ITightsGeometry> geometry = CreateTightsGeometry();
		TightsSettings settings;

		void RebuildMesh()
		{
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The tights mesh %s cannot be rebuilt: the tights have not been built", meshName.c_str());
			}
			int32 cornerCount = geometry->CornerCount();
			if (cornerCount <= 0)
			{
				Throw(0, "The tights mesh %s cannot be rebuilt: the built tights have no corners", meshName.c_str());
			}

			bool hasColourTex = false;
			bool hasNormalTex = false;
			bool sheerShader = QueryTightsShaderSupport(platform, cachedDoll, OUT hasColourTex, OUT hasNormalTex);

			std::vector<CoveredBodyCorner> corners((size_t)cornerCount);
			geometry->WriteSkinnedCorners(settings, sheerShader, corners.data(), cornerCount);

			Graphics::TextureSliceId txColourId = Graphics::TextureSliceId(hasColourTex ? 0 : -1);
			Graphics::TextureSliceId txNormalId = Graphics::TextureSliceId(hasNormalTex ? 0 : -1);

			auto toVertex = [txColourId, txNormalId](const CoveredBodyCorner& c)
			{
				Graphics::ObjectVertex v;
				v.position = c.position;
				v.normal = c.normal;
				v.uv = c.uv;
				v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
				v.material.txColourId = txColourId;
				v.material.txNormalId = txNormalId;
				return v;
			};

			auto toBoneWeights = [](const CoveredBodyBoneWeights& w)
			{
				Graphics::BoneWeights result;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					result.index[k] = w.index[k];
					result.weight[k] = w.weight[k];
				}
				return result;
			};

			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			for (int32 i = 0; i + 2 < cornerCount; i += 3)
			{
				mb.AddTriangle(toVertex(corners[(size_t)i]), toVertex(corners[(size_t)i + 1]), toVertex(corners[(size_t)i + 2]));
				mb.AddBoneWeights(toBoneWeights(corners[(size_t)i].boneWeights), toBoneWeights(corners[(size_t)i + 1].boneWeights), toBoneWeights(corners[(size_t)i + 2].boneWeights));
			}
			mb.End(false, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);

			// Skin on the GPU with the doll body's bone palette, as the covered body mesh does
			mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
			mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

			if (sheerShader)
			{
				ApplyTightsShaderSection(platform, cachedDoll, meshName.c_str(), cornerCount);
			}

			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The tights mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}
		}

	public:
		explicit DressedTights(Platform& _platform) : platform(_platform) {}

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		ITightsGeometry* Geometry() override { return geometry; }

		void InspectGeometry(Rococo::Function<void(const ITightsGeometry&)> lambda) const override
		{
			if (geometry) lambda(*geometry);
		}

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->CoveredBodyTriangles(count);
		}

		void Destroy() override
		{
			DeprecateEntity(platform, entityId);
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			if (geometry) geometry->Clear();
		}

		void Create(const DollDresserBinding& binding, const TightsSettings& tightsSettings) override
		{
			Destroy();
			if (!binding.bodyId || !binding.doll)
			{
				Throw(0, "The tights of %s cannot be made: no body entity or doll description was given", binding.owner);
			}
			HString name;
			Strings::Format(name, "%s.tights", binding.owner);
			meshName = name;
			cachedDoll = *binding.doll;
			settings = tightsSettings;

			DollApparelSource input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			GatherDollApparelInput(binding, appendageModels, input);

			cstr helpers = "";
			for (int32 i = 0; i < cachedDoll.skinFoldCount; i++)
			{
				if (Strings::EqI(cachedDoll.skinFolds[i].subModel.c_str(), cachedDoll.body.c_str()))
				{
					helpers = cachedDoll.skinFolds[i].helperBones.c_str();
					break;
				}
			}

			try
			{
				geometry->Build(input, helpers, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, tightsSettings);
				RebuildMesh();
				entityId = CreateGarmentEntity(platform, "tights", meshName.c_str(), binding);
				if (auto tightsSkeleton = Components::API::ForISkeletonComponent::Add(entityId))
				{
					tightsSkeleton->SharePaletteFrom(binding.bodyId);
				}
				Update(binding.bodyId);
			}
			catch (IException&)
			{
				Destroy();
				throw;
			}
		}

		void SetAppearance(const TightsSettings& tightsSettings) override
		{
			settings = tightsSettings;
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto tightsBody = Components::API::ForIBodyComponent::Get(entityId)) tightsBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			if (geometry) geometry->SetPaintedTriangles(overrides, count);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto tightsBody = Components::API::ForIBodyComponent::Get(entityId)) tightsBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void Update(Components::ROID bodyId) override
		{
			if (!IsCreated()) return;
			// Skinning runs on the GPU using the body's shared bone palette, so only the entity's model matrix tracks the doll each frame
			FollowDollModel(bodyId, entityId);
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};
}

namespace Rococo::Apparel
{
	void GatherDollApparelInput(const DollDresserBinding& binding, std::vector<const Dolls::Geometry::ISubModel*>& appendageModels, OUT DollApparelSource& input)
	{
		const DollDescription& doll = *binding.doll;
		Components::ROID bodyId = binding.bodyId;
		auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
		auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
		auto* pose = skeleton ? skeleton->DollPose() : nullptr;
		if (!skeleton)
		{
			Throw(0, "The doll dresser %s: the body %s, entity #%llX, has no skeleton component. Give the doll dresser the entity of a skinned body with ForIDollDresserComponent::Add(bodyId)", binding.owner, doll.body.c_str(), (unsigned long long) bodyId.Value());
		}
		if (!subModel || !pose)
		{
			Throw(0, "The doll dresser %s: the body %s, entity #%llX, has not been bound to a doll. Bind it to its doll with BindSkinnedBody", binding.owner, doll.body.c_str(), (unsigned long long) bodyId.Value());
		}
		appendageModels.assign((size_t)max(binding.appendageCount, 0), nullptr);
		for (int32 i = 0; binding.appendageIds && i < binding.appendageCount; i++)
		{
			if (i < doll.appendageCount && Strings::EqI(doll.appendages[i].c_str(), "Hair")) continue;
			auto appendageSkel = Components::API::ForISkeletonComponent::Get(binding.appendageIds[i]);
			auto* appendageModel = appendageSkel ? appendageSkel->DollSubModel() : nullptr;
			if (!appendageModel)
			{
				cstr appendageName = i < doll.appendageCount ? doll.appendages[i].c_str() : "";
				Throw(0, "The doll dresser %s: the appendage %s, entity #%llX, of the body %s has no skeleton sub model. Bind it to the doll with BindSkinnedBody", binding.owner, appendageName, (unsigned long long) binding.appendageIds[i].Value(), doll.body.c_str());
			}
			appendageModels[(size_t)i] = appendageModel;
		}
		input.body = subModel;
		input.pose = pose;
		input.appendages = appendageModels.empty() ? nullptr : appendageModels.data();
		input.appendageCount = binding.appendageCount;
		input.leftLeg = doll.leftLeg.c_str();
		input.rightLeg = doll.rightLeg.c_str();
		input.modelForward = doll.modelForward;
		input.capsules = doll.capsules;
		input.capsuleCount = doll.capsuleCount;
	}

	IDressedSkinnedShirt* CreateDressedSkinnedShirt(Platform& platform) { return new DressedSkinnedShirt(platform); }
	IDressedTrousers* CreateDressedTrousers(Platform& platform) { return new DressedTrousers(platform); }
	IDressedSoles* CreateDressedSoles(Platform& platform) { return new DressedSoles(platform); }

	IDressedTights* CreateDressedTights(Platform& platform)
	{
		return new DressedTights(platform);
	}

	bool QueryTightsShaderSupport(Platform& platform, const DollDescription& doll, OUT bool& outHasColourTex, OUT bool& outHasNormalTex)
	{
		outHasColourTex = false;
		outHasNormalTex = false;
		try
		{
			platform.graphics.renderer.Shaders().CreatePixelShader(TIGHTS_PIXEL_SHADER);
		}
		catch (IException&)
		{
			return false;
		}

		if (const DollSectionDescription* sec = FindBodyPrimarySection(doll))
		{
			outHasColourTex = sec->colour.length() > 0 && TightsAssetExists(platform, sec->colour.c_str());
			outHasNormalTex = sec->normal.length() > 0 && TightsAssetExists(platform, sec->normal.c_str());
		}
		return true;
	}

	Graphics::MaterialVertexData LoadShirtFabricMaterial(Platform& platform, EShirtWeave weave)
	{
		return LoadShirtMaterial(platform, weave);
	}

	void ApplyShirtWeaveShader(Platform& platform, cstr meshName, EShirtWeave weave)
	{
		ApplyWeaveShader(platform, meshName, weave);
	}

	void ApplyTightsShaderSection(Platform& platform, const DollDescription& doll, cstr meshName, int32 cornerCount)
	{
		if (cornerCount <= 0) return;
		ID_SYS_MESH id;
		AABB bounds;
		if (!platform.graphics.meshes.TryGetByName(meshName, OUT id, OUT bounds)) return;

		auto& renderer = platform.graphics.renderer;
		RAL::RALMeshSection section;
		section.firstVertex = 0;
		section.vertexCount = (uint32)cornerCount;
		try
		{
			section.psAmbientShader = renderer.Shaders().CreatePixelShader(TIGHTS_PIXEL_SHADER);
			if (const DollSectionDescription* sec = FindBodyPrimarySection(doll))
			{
				if (sec->colour.length() > 0 && TightsAssetExists(platform, sec->colour.c_str()))
				{
					section.colour = renderer.Textures().LoadDDSTexture(sec->colour.c_str());
				}
				if (sec->normal.length() > 0 && TightsAssetExists(platform, sec->normal.c_str()))
				{
					section.normal = renderer.Textures().LoadDDSTexture(sec->normal.c_str());
				}
			}
			renderer.Meshes().SetMeshSections(id, &section, 1);
		}
		catch (IException&)
		{
			// If shader or textures fail to bind, mesh falls back to default g.object.ps
		}
	}
}
