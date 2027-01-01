// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The garments of a doll dresser: the skinned shirt, the skinned trousers, the soles and the live-physics shirt, moved from the animatrix
// (animatrix.skinned.shirt.cpp, animatrix.skinned.trousers.cpp, animatrix.soles.cpp, animatrix.apparel.input.cpp and animatrix.cloth.stage.cpp).
// The drafting, settling, skinning, physics and layering are the work of rococo.apparel. This file finds the doll in the ECS, builds and poses the renderer meshes
// from the draw corners rococo.apparel gives, and owns the garments' entities. The debug draws stay in the animatrix

#include "rococo.apparel.rendering.internal.h"
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include <rococo.apparel.covered.h>
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.trousers.h>
#include <rococo.apparel.footwear.h>
#include <rococo.apparel.bodywear.h>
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
#include <unordered_map>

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

	void ApplyWeaveShader(Platform& platform, cstr meshName, EShirtWeave weave, bool useGpuPhong = false)
	{
		bool hasWeave = false;
		EShirtWeave active = ResolveAvailableWeave(platform, weave, hasWeave);
		if (hasWeave)
		{
			const fstring vsPath = useGpuPhong ? "!shaders/compiled/phong.vs"_fstring : "!shaders/compiled/object.vs"_fstring;
			platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(meshName), vsPath, to_fstring(Weave::PixelShaderPath(active)), false);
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
		// Set to false to fall back to CPU Phong tessellation (UpdateDynamicPositionsAndNormals) for comparison
		static constexpr bool USE_GPU_PHONG_TESSELLATION = true;
		// Set to false to fall back to CPU cloth physics for the 45-frame drape settle during Build
		static constexpr bool USE_GPU_DRAPE_SETTLE = true;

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
			ApparelProfileScope profileScope1(EApparelProfileSlot::ShirtBuildMesh);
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
				ApplyWeaveShader(platform, meshName.c_str(), settings.weave, USE_GPU_PHONG_TESSELLATION);
			}

			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The shirt mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}

			geometry->SetGpuPhongEnabled(USE_GPU_PHONG_TESSELLATION);
			if (USE_GPU_PHONG_TESSELLATION)
			{
				static_assert(sizeof(ShirtPhongSample) == sizeof(Graphics::PhongSampleVertex), "ShirtPhongSample must match Graphics::PhongSampleVertex");
				static_assert(sizeof(ShirtPhongControlPoint) == sizeof(Graphics::PhongControlPoint), "ShirtPhongControlPoint must match Graphics::PhongControlPoint");
				const ShirtPhongSample* samples = nullptr;
				int32 sampleCount = 0;
				geometry->GetPhongSamples(samples, sampleCount);
				if (samples && sampleCount > 0)
				{
					platform.graphics.renderer.Meshes().SetPhongSamples(meshId, reinterpret_cast<const Graphics::PhongSampleVertex*>(samples), (uint32)sampleCount);
				}
				const ShirtPhongControlPoint* cp = nullptr;
				int32 cpCount = 0;
				geometry->GetPhongControlPoints(cp, cpCount);
				if (cp && cpCount > 0)
				{
					platform.graphics.renderer.Meshes().UpdatePhongControlPoints(meshId, reinterpret_cast<const Graphics::PhongControlPoint*>(cp), (uint32)cpCount);
				}
			}
		}

	public:
		DressedSkinnedShirt(Platform& _platform) : platform(_platform)
		{
			if (geometry) geometry->SetGPUSolver(USE_GPU_DRAPE_SETTLE ? platform.graphics.renderer.GPUClothSolver() : nullptr);
		}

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
			ApparelProfileScope profileScope2(EApparelProfileSlot::ShirtGenerate);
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
				{
				ApparelProfileScope profileScope3(EApparelProfileSlot::ShirtBuildShape);
					geometry->Build(input, shirtSettings);
				}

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
			ApparelProfileScope profileScope4(EApparelProfileSlot::ShirtGenerate);
			bool densityChanged = clamp(settings.meshDensityExp, 0, 6) != clamp(appearance.meshDensityExp, 0, 6);
			bool boningChanged = settings.boning != appearance.boning;
			bool seamDepthChanged = fabsf(settings.seamDepth - appearance.seamDepth) > 1.0e-5f;
			bool weaveChanged = settings.weave != appearance.weave;
			settings = appearance;
			if (!IsCreated()) return;

			if (boningChanged)
			{
				geometry->SetBoningPattern(settings.boning);
			}
			if (seamDepthChanged)
			{
				geometry->SetBoningSeamDepth(settings.seamDepth);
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
					ApplyWeaveShader(platform, meshName.c_str(), settings.weave, USE_GPU_PHONG_TESSELLATION);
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
			ApparelProfileScope profileScope5(EApparelProfileSlot::Shirt);
			auto* pose = RequirePose("shirt", meshName.c_str(), bodyId);

			// Tucking or untucking changes whether the draw arrays carry the spare triangles. Pose then leaves the draw mesh in the bind pose for the new layout
			// and reports NeedsMeshRebuild, so the renderer mesh is made again from the bind-pose draw mesh and the shirt is posed again
			{
				ApparelProfileScope profileScope6(EApparelProfileSlot::ShirtPose);
				geometry->Pose(*pose);
			}
			if (geometry->NeedsMeshRebuild())
			{
				// If the rebuild throws, MeshRebuilt is not called, so the rebuild is not taken as done
				RebuildMesh();
				if (auto rebuiltBody = Components::API::ForIBodyComponent::Get(entityId)) rebuiltBody->SetMeshByName(to_fstring(meshName.c_str()));
				geometry->MeshRebuilt();
				{
					ApparelProfileScope profileScope7(EApparelProfileSlot::ShirtPose);
					geometry->Pose(*pose);
				}
			}

			{
				ApparelProfileScope profileScope8(EApparelProfileSlot::ShirtPlacement);
				FollowDollModel(bodyId, entityId);
			}

			if (geometry->DrawMeshNeedsUpload())
			{
				ApparelProfileScope profileScope9(EApparelProfileSlot::ShirtUpload);
				if (geometry->IsGpuPhongEnabled())
				{
					const ShirtPhongControlPoint* cp = nullptr;
					int32 cpCount = 0;
					geometry->GetPhongControlPoints(cp, cpCount);
					if (cp && cpCount > 0)
					{
						platform.graphics.renderer.Meshes().UpdatePhongControlPoints(meshId, reinterpret_cast<const Graphics::PhongControlPoint*>(cp), (uint32)cpCount);
					}
				}
				else
				{
					const Vec3* pos = nullptr;
					const Vec3* nrm = nullptr;
					int32 count = 0;
					geometry->GetDrawMesh(pos, nrm, count);
					UpdateMeshPositions(platform, meshId, pos, nrm, count);
				}
				geometry->DrawMeshUploaded();
			}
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
		// Set to false to fall back to CPU cloth physics for the 45-frame drape settle during Build
		static constexpr bool USE_GPU_DRAPE_SETTLE = true;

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
			ApparelProfileScope profileScope10(EApparelProfileSlot::TrousersBuildMesh);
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
		DressedTrousers(Platform& _platform) : platform(_platform)
		{
			if (geometry) geometry->SetGPUSolver(USE_GPU_DRAPE_SETTLE ? platform.graphics.renderer.GPUClothSolver() : nullptr);
		}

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
			ApparelProfileScope profileScope11(EApparelProfileSlot::TrousersGenerate);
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
				{
				ApparelProfileScope profileScope12(EApparelProfileSlot::TrousersBuildShape);
					geometry->Build(input, trousersSettings);
				}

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
			ApparelProfileScope profileScope13(EApparelProfileSlot::TrousersGenerate);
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
			ApparelProfileScope profileScope14(EApparelProfileSlot::Trousers);
			{
				ApparelProfileScope profileScope15(EApparelProfileSlot::TrousersPlacement);
				FollowDollModel(bodyId, entityId);
			}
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

			{
				ApparelProfileScope profileScope16(EApparelProfileSlot::TrousersAdvance);
				geometry->Advance(*pose, dt, pDollModel);
			}

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			{
				ApparelProfileScope profileScope17(EApparelProfileSlot::TrousersUpload);
				geometry->GetDrawMesh(pos, nrm, count);
				UpdateMeshPositions(platform, meshId, pos, nrm, count);
			}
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

		// Every footwear style is skinned on the GPU from the bind-pose corners and the body bone palette, as the sabatons already were.
		// The per-frame CPU pose and the dynamic mesh upload are then skipped. The weights follow the same rule as Pose: an upper corner
		// with skin weights summing above 0.5 follows those bones, and every other corner follows its foot bone rigidly.
		bool UseGpuSkinning() const { return true; }

		void RebuildMesh()
		{
			ApparelProfileScope profileScope18(EApparelProfileSlot::FootwearBuildMesh);
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The soles mesh %s cannot be rebuilt: the soles have not been built", meshName.c_str());
			}
			auto& mb = platform.graphics.meshes;
			if (UseGpuSkinning())
			{
				int32 cornerCount = geometry->DrawCornerCount();
				if (cornerCount <= 0)
				{
					Throw(0, "The soles mesh %s cannot be rebuilt: the built soles have no draw corners", meshName.c_str());
				}
				std::vector<CoveredBodyCorner> corners((size_t)cornerCount);
				int32 written = geometry->WriteSkinnedDrawCorners(settings, corners.data(), cornerCount);
				auto toVertex = [](const CoveredBodyCorner& c)
				{
					Graphics::ObjectVertex v;
					v.position = c.position;
					v.normal = c.normal;
					v.uv = c.uv;
					v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
					// Bare metal: colour slice -2 tells g.object.ps to write metalness 1, as for the Animatrix plate armour. -1 is untextured and not metal
					if (c.bareMetal) v.material.txColourId = Graphics::TextureSliceId(-2);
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
				mb.Begin(to_fstring(meshName.c_str()));
				for (int32 i = 0; i + 2 < written; i += 3)
				{
					mb.AddTriangle(toVertex(corners[(size_t)i]), toVertex(corners[(size_t)i + 1]), toVertex(corners[(size_t)i + 2]));
					mb.AddBoneWeights(toBoneWeights(corners[(size_t)i].boneWeights), toBoneWeights(corners[(size_t)i + 1].boneWeights), toBoneWeights(corners[(size_t)i + 2].boneWeights));
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
				mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);
			}
			else
			{
				const Vec3* pos = nullptr;
				const Vec3* nrm = nullptr;
				int32 count = 0;
				geometry->GetDrawMesh(pos, nrm, count);
				if (count <= 0 || !pos || !nrm)
				{
					Throw(0, "The soles mesh %s cannot be rebuilt: the built soles have no draw corners", meshName.c_str());
				}

				// The sole and upper colours, the AO rim and each corner's gloss are rococo.apparel's rules: it gives the finished draw corners with their materials
				mb.Begin(to_fstring(meshName.c_str()));
				// Both sides, as the trousers are drawn, so the sole is seen whichever way the rim winds its triangles. The draw mesh already holds both sides, front then back
				MeshBuilderDrawSink sink(mb, Graphics::MaterialVertexData());
				geometry->WriteDrawCorners(settings, sink);
				mb.End(true, false);
				mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
				// The mesh keeps its name, and so its id, when the soles are made again, and a mesh id keeps the special shaders it was given.
				// After sabatons, which are skinned on the GPU, the CPU-posed shoes would still be drawn with the skinned vertex shaders, which skin them a second time
				// by the bone palette and leave them off the feet. So the shoes are given back the object shaders, which draw the posed corners as they are
				mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
			}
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
		bool IsGpuSkinned() const override { return IsCreated() && UseGpuSkinning(); }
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
			ApparelProfileScope profileScope19(EApparelProfileSlot::FootwearGenerate);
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
				{
				ApparelProfileScope profileScope20(EApparelProfileSlot::FootwearBuildShape);
					geometry->Build(input, solesSettings);
				}
				if (UseGpuSkinning())
				{
					cstr helpers = "";
					if (binding.doll)
					{
						for (int32 i = 0; i < binding.doll->skinFoldCount; i++)
						{
							if (Strings::EqI(binding.doll->skinFolds[i].subModel.c_str(), binding.doll->body.c_str()))
							{
								helpers = binding.doll->skinFolds[i].helperBones.c_str();
								break;
							}
						}
					}
					geometry->BuildGpuSkinWeights(*input.body, helpers, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY);
				}
				RebuildMesh();

				entityId = CreateGarmentEntity(platform, "soles", meshName.c_str(), binding);
				if (UseGpuSkinning())
				{
					if (auto solesSkeleton = Components::API::ForISkeletonComponent::Add(entityId))
					{
						solesSkeleton->SharePaletteFrom(binding.bodyId);
					}
				}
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
			ApparelProfileScope profileScope21(EApparelProfileSlot::FootwearGenerate);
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
			ApparelProfileScope profileScope22(EApparelProfileSlot::Footwear);
			{
				ApparelProfileScope profileScope23(EApparelProfileSlot::FootwearPlacement);
				FollowDollModel(bodyId, entityId);
			}
			if (UseGpuSkinning()) return;
			auto* pose = RequirePose("soles", meshName.c_str(), bodyId);

			{
				ApparelProfileScope profileScope24(EApparelProfileSlot::FootwearPose);
				geometry->Pose(*pose);
			}
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			{
				ApparelProfileScope profileScope25(EApparelProfileSlot::FootwearUpload);
				geometry->GetDrawMesh(pos, nrm, count);
				UpdateMeshPositions(platform, meshId, pos, nrm, count);
			}
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};

	// ---- The form-fitting sheer tights ----

	constexpr cstr TIGHTS_PIXEL_SHADER = "!shaders/compiled/g.tights.ps";
	constexpr cstr LEOTARD_PIXEL_SHADER = "!shaders/compiled/g.leotard.ps";

	// Signed curvature of the bodywear surface at each corner, in inverse metres, averaged over the edges that meet at the corner's position.
	// Along an edge, dot(dn, dp) / dot(dp, dp) is positive where the surface is convex, as on a sphere, and negative in a groove.
	// Corners are welded by position, to 0.01 mm, so the value is the same on every triangle that meets at a vertex and interpolates smoothly across the fabric.
	// The screen-space derivatives of the interpolated normal are constant across each triangle, which printed the triangles as patches.
	struct CurvatureKey
	{
		int32 x = 0;
		int32 y = 0;
		int32 z = 0;
		bool operator == (const CurvatureKey& other) const { return x == other.x && y == other.y && z == other.z; }
	};

	struct CurvatureKeyHash
	{
		size_t operator () (const CurvatureKey& k) const
		{
			return (size_t)(uint32)k.x * 73856093u ^ (size_t)(uint32)k.y * 19349663u ^ (size_t)(uint32)k.z * 83492791u;
		}
	};

	struct CurvatureSum
	{
		float sum = 0.0f;
		int32 count = 0;
	};

	constexpr float CURVATURE_WELD_SCALE = 100000.0f; // 1 / metres: welds positions that agree to 0.01 mm

	CurvatureKey CurvatureKeyOf(cr_vec3 p)
	{
		CurvatureKey k;
		k.x = (int32)floorf(p.x * CURVATURE_WELD_SCALE + 0.5f);
		k.y = (int32)floorf(p.y * CURVATURE_WELD_SCALE + 0.5f);
		k.z = (int32)floorf(p.z * CURVATURE_WELD_SCALE + 0.5f);
		return k;
	}

	void ComputeCornerCurvatures(const CoveredBodyCorner* corners, int32 count, std::vector<float>& curvature)
	{
		curvature.assign((size_t)max(count, 0), 0.0f);
		if (!corners || count < 3) return;

		std::unordered_map<CurvatureKey, CurvatureSum, CurvatureKeyHash> welded;
		welded.reserve((size_t)count);

		const CoveredBodyCorner* c = corners;
		for (int32 i = 0; i + 2 < count; i += 3)
		{
			for (int32 e = 0; e < 3; ++e)
			{
				const CoveredBodyCorner& a = c[i + e];
				const CoveredBodyCorner& b = c[i + (e + 1) % 3];
				Vec3 dp = b.position - a.position;
				Vec3 dn = b.normal - a.normal;
				float len2 = Dot(dp, dp);
				if (len2 < 1.0e-12f) continue;
				float k = Dot(dn, dp) / len2;
				CurvatureSum& sa = welded[CurvatureKeyOf(a.position)];
				sa.sum += k;
				sa.count++;
				CurvatureSum& sb = welded[CurvatureKeyOf(b.position)];
				sb.sum += k;
				sb.count++;
			}
		}

		float* out = curvature.data();
		for (int32 i = 0; i < count; ++i)
		{
			auto it = welded.find(CurvatureKeyOf(c[i].position));
			if (it != welded.end() && it->second.count > 0)
			{
				out[i] = it->second.sum / (float)it->second.count;
			}
		}
	}

	// g.leotard.ps reads the curvature back from the fraction of the colour texture slice, which is otherwise a whole number, -1 for none or 0 for the body colour.
	// The fraction stays within 0.45, so the slice test (> -0.5 for a bound texture) and any rounding to a slice are unchanged.
	constexpr float LEOTARD_CURVATURE_FRACTION = 0.45f;

	Graphics::TextureSliceId EncodeCurvatureInSlice(Graphics::TextureSliceId slice, float signedCurvature)
	{
		float base = slice.ToFloat();
		float compressed = signedCurvature / (1.0f + fabsf(signedCurvature));
		float encoded = base + LEOTARD_CURVATURE_FRACTION * compressed;
		if (base < -0.5f) encoded = min(encoded, -0.55f);
		return Graphics::TextureSliceId(encoded);
	}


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
		bool overNudeBodysuit = false;
		float bodysuitThickness = 0.0f;

		void RebuildMesh()
		{
			ApparelProfileScope profileScope26(EApparelProfileSlot::TightsBuildMesh);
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

			Graphics::TextureSliceId txColourId = Graphics::TextureSliceId(hasColourTex && !overNudeBodysuit ? 0 : -1);
			Graphics::TextureSliceId txNormalId = Graphics::TextureSliceId(hasNormalTex && !overNudeBodysuit ? 0 : -1);

			auto toVertex = [txColourId, txNormalId, sheerShader](const CoveredBodyCorner& c)
			{
				Graphics::ObjectVertex v;
				v.position = c.position;
				v.normal = c.normal;
				v.uv = c.uv;
				v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
				if (sheerShader) v.material.colour.alpha = c.colour.alpha;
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
				ApplyTightsShaderSection(platform, cachedDoll, meshName.c_str(), cornerCount, overNudeBodysuit);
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

		void Create(const DollDresserBinding& binding, const TightsSettings& tightsSettings, const uint8* excludedBodyTriangles, int32 excludedCount, bool nudeBodysuit, const uint8* hiddenFootTriangles, int32 hiddenFootCount) override
		{
			ApparelProfileScope profileScope27(EApparelProfileSlot::TightsGenerate);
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
			overNudeBodysuit = nudeBodysuit;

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
				{
				ApparelProfileScope profileScope28(EApparelProfileSlot::TightsBuildShape);
					geometry->Build(input, helpers, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, tightsSettings, excludedBodyTriangles, excludedCount, hiddenFootTriangles, hiddenFootCount);
					geometry->SetBodysuitThickness(bodysuitThickness);
				}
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

		void SetBodysuitThickness(float metres) override
		{
			if (!geometry) return;
			if (bodysuitThickness == metres) return;
			bodysuitThickness = metres;
			geometry->SetBodysuitThickness(metres);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto tightsBody = Components::API::ForIBodyComponent::Get(entityId)) tightsBody->SetMeshByName(to_fstring(meshName.c_str()));
		}
		void SetAppearance(const TightsSettings& tightsSettings) override
		{
			ApparelProfileScope profileScope29(EApparelProfileSlot::TightsGenerate);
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
			ApparelProfileScope profileScope30(EApparelProfileSlot::Tights);
			// Skinning runs on the GPU using the body's shared bone palette, so only the entity's model matrix tracks the doll each frame
			FollowDollModel(bodyId, entityId);
		}

		void Free() override
		{
			Destroy();
			delete this;
		}
	};

	void GetBodywearAppendageOptions(const DollDescription& doll, OUT cstr* foldHelpers, OUT uint64* skippedSections)
	{
		for (int32 ai = 0; ai < MAX_DOLL_APPENDAGES; ai++)
		{
			foldHelpers[ai] = "";
			skippedSections[ai] = 0;
			if (ai >= doll.appendageCount) continue;
			for (int32 i = 0; i < doll.skinFoldCount; i++)
			{
				if (Strings::EqI(doll.skinFolds[i].subModel.c_str(), doll.appendages[ai].c_str()))
				{
					foldHelpers[ai] = doll.skinFolds[i].helperBones.c_str();
					break;
				}
			}
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				const auto& sec = doll.sections[i];
				if (Strings::Eq(sec.subModel, doll.appendages[ai]) && sec.index >= 0 && sec.index < 64 && (sec.hidden || sec.alphaClip))
				{
					skippedSections[ai] |= uint64(1) << sec.index;
				}
			}
		}
	}

	class DressedBodywear final : public IDressedBodywear
	{
		Platform& platform;
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		DollDescription cachedDoll;
		AutoFree<IBodywearGeometry> geometry = CreateBodywearGeometry();
		BodywearSettings settings;
		bool layeredOverTights = false;
		std::vector<uint8> cachedExcludedNude;

		struct AppendageOverlay
		{
			Components::ROID entityId;
			Components::ROID appendageId;
			HString meshName;
			AutoFree<IDressedCoveredBody> covered;
		};
		AppendageOverlay appendageOverlays[MAX_DOLL_APPENDAGES];

		void RebuildMesh()
		{
			ApparelProfileScope profileScope31(EApparelProfileSlot::BodywearBuildMesh);
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The bodywear mesh %s cannot be rebuilt: the bodywear has not been built", meshName.c_str());
			}
			int32 fabricCornerCount = geometry->SkinnedCornerCount(settings);
			// Keep skin trim at 0.0 mm even over tights: below the waist tights (0.4 mm) cleanly occlude it,
			// and above the waist (when briefHeight > 100%) it seamlessly fills bare skin outside the top cut.
			int32 skinTrimCornerCount = geometry->SkinTrimCornerCount();
			if (fabricCornerCount <= 0 && skinTrimCornerCount <= 0)
			{
				Throw(0, "The bodywear mesh %s cannot be rebuilt: the built bodywear has no corners", meshName.c_str());
			}

			bool hasColourTex = false;
			bool hasNormalTex = false;
			bool sheerShader = QueryTightsShaderSupport(platform, cachedDoll, OUT hasColourTex, OUT hasNormalTex);

			std::vector<CoveredBodyCorner> fabricCorners((size_t)fabricCornerCount);
			if (fabricCornerCount > 0)
			{
				geometry->WriteSkinnedCorners(settings, sheerShader, layeredOverTights, fabricCorners.data(), fabricCornerCount);
			}

			std::vector<CoveredBodyCorner> skinCorners((size_t)skinTrimCornerCount);
			if (skinTrimCornerCount > 0)
			{
				geometry->WriteSkinTrimSkinnedCorners(skinCorners.data(), skinTrimCornerCount);
			}

			Graphics::TextureSliceId txColourId = Graphics::TextureSliceId(hasColourTex ? 0 : -1);
			Graphics::TextureSliceId txNormalId = Graphics::TextureSliceId(hasNormalTex ? 0 : -1);

			const bool nude = geometry->HasNudeBodysuit();
			if (nude)
			{
				// The swimsuit lies over the nude bodysuit: do not sample the body's painted colour or normal maps
				txColourId = Graphics::TextureSliceId(-1);
				txNormalId = Graphics::TextureSliceId(-1);
			}
			int32 neckTrimCornerCount = nude ? geometry->NeckTrimCornerCount() : 0;
			std::vector<CoveredBodyCorner> neckCorners((size_t)neckTrimCornerCount);
			if (neckTrimCornerCount > 0)
			{
				geometry->WriteNeckTrimSkinnedCorners(neckCorners.data(), neckTrimCornerCount);
			}

			std::vector<float> fabricCurvature;
			if (sheerShader && fabricCornerCount >= 3) ComputeCornerCurvatures(fabricCorners.data(), fabricCornerCount, fabricCurvature);

			auto toFabricVertex = [txColourId, txNormalId, sheerShader, &fabricCurvature](const CoveredBodyCorner& c, int32 cornerIndex)
			{
				Graphics::ObjectVertex v;
				v.position = c.position;
				v.normal = c.normal;
				v.uv = c.uv;
				v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
				if (sheerShader) v.material.colour.alpha = c.colour.alpha;
				v.material.txColourId = sheerShader && !fabricCurvature.empty() ? EncodeCurvatureInSlice(txColourId, fabricCurvature[(size_t)cornerIndex]) : txColourId;
				v.material.txNormalId = txNormalId;
				return v;
			};

			auto toSkinVertex = [](const CoveredBodyCorner& c)
			{
				Graphics::ObjectVertex v;
				v.position = c.position;
				v.normal = c.normal;
				v.uv = c.uv;
				v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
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
			for (int32 i = 0; i + 2 < fabricCornerCount; i += 3)
			{
				mb.AddTriangle(toFabricVertex(fabricCorners[(size_t)i], i), toFabricVertex(fabricCorners[(size_t)i + 1], i + 1), toFabricVertex(fabricCorners[(size_t)i + 2], i + 2));
				mb.AddBoneWeights(toBoneWeights(fabricCorners[(size_t)i].boneWeights), toBoneWeights(fabricCorners[(size_t)i + 1].boneWeights), toBoneWeights(fabricCorners[(size_t)i + 2].boneWeights));
			}
			for (int32 i = 0; i + 2 < skinTrimCornerCount; i += 3)
			{
				mb.AddTriangle(toSkinVertex(skinCorners[(size_t)i]), toSkinVertex(skinCorners[(size_t)i + 1]), toSkinVertex(skinCorners[(size_t)i + 2]));
				mb.AddBoneWeights(toBoneWeights(skinCorners[(size_t)i].boneWeights), toBoneWeights(skinCorners[(size_t)i + 1].boneWeights), toBoneWeights(skinCorners[(size_t)i + 2].boneWeights));
			}
			for (int32 i = 0; i + 2 < neckTrimCornerCount; i += 3)
			{
				mb.AddTriangle(toSkinVertex(neckCorners[(size_t)i]), toSkinVertex(neckCorners[(size_t)i + 1]), toSkinVertex(neckCorners[(size_t)i + 2]));
				mb.AddBoneWeights(toBoneWeights(neckCorners[(size_t)i].boneWeights), toBoneWeights(neckCorners[(size_t)i + 1].boneWeights), toBoneWeights(neckCorners[(size_t)i + 2].boneWeights));
			}
			mb.End(false, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);

			mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
			mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

			ApplyBodywearShaderSections(platform, cachedDoll, meshName.c_str(), sheerShader, fabricCornerCount, skinTrimCornerCount, nude, neckTrimCornerCount);

			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The bodywear mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}
		}

		void BuildAppendageOverlayMesh(int32 ai, cstr overlayMeshName)
		{
			int32 fabricCount = geometry->AppendageSkinnedFabricCornerCount(ai, settings);
			int32 nudeCount = geometry->AppendageBodysuitCornerCount(ai);
			int32 neckCount = geometry->AppendageNeckTrimCornerCount(ai);
			if (fabricCount <= 0 && nudeCount <= 0 && neckCount <= 0) return;

			bool hasColourTex = false;
			bool hasNormalTex = false;
			bool sheerShader = fabricCount > 0 && QueryTightsShaderSupport(platform, cachedDoll, OUT hasColourTex, OUT hasNormalTex);

			std::vector<CoveredBodyCorner> corners((size_t)(fabricCount + nudeCount + neckCount));
			if (fabricCount > 0) geometry->WriteAppendageFabricSkinnedCorners(ai, settings, sheerShader, layeredOverTights, corners.data(), fabricCount);
			if (nudeCount > 0) geometry->WriteAppendageBodysuitSkinnedCorners(ai, corners.data() + fabricCount, nudeCount);
			if (neckCount > 0) geometry->WriteAppendageNeckTrimSkinnedCorners(ai, corners.data() + fabricCount + nudeCount, neckCount);

			std::vector<float> fabricCurvature;
			if (sheerShader && fabricCount >= 3) ComputeCornerCurvatures(corners.data(), fabricCount, fabricCurvature);

			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(overlayMeshName));
			for (size_t i = 0; i + 2 < corners.size(); i += 3)
			{
				bool isFabricTri = (int32)i < fabricCount;
				Graphics::ObjectVertex v[3];
				Graphics::BoneWeights w[3];
				for (int k = 0; k < 3; k++)
				{
					const auto& c = corners[i + (size_t)k];
					v[k].position = c.position;
					v[k].normal = c.normal;
					v[k].uv = c.uv;
					v[k].material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
					if (isFabricTri)
					{
						if (sheerShader) v[k].material.colour.alpha = c.colour.alpha;
						Graphics::TextureSliceId fabricSlice(-1);
						v[k].material.txColourId = sheerShader && !fabricCurvature.empty() ? EncodeCurvatureInSlice(fabricSlice, fabricCurvature[i + (size_t)k]) : fabricSlice;
						v[k].material.txNormalId = Graphics::TextureSliceId(-1);
					}
					for (int b = 0; b < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; b++)
					{
						w[k].index[b] = c.boneWeights.index[b];
						w[k].weight[b] = c.boneWeights.weight[b];
					}
				}
				mb.AddTriangle(v[0], v[1], v[2]);
				mb.AddBoneWeights(w[0], w[1], w[2]);
			}
			mb.End(false, false);
			mb.SetShadowCasting(to_fstring(overlayMeshName), true);
			mb.SetSpecialAmbientShader(to_fstring(overlayMeshName), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
			mb.SetSpecialSpotlightShader(to_fstring(overlayMeshName), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

			cstr appendageName = cachedDoll.appendages[ai].c_str();
			ApplyBodywearShaderSections(platform, cachedDoll, overlayMeshName, sheerShader, fabricCount, nudeCount, true, neckCount, appendageName);
		}

		void CreateAppendageOverlays(const DollDresserBinding& binding, const DollApparelSource& input)
		{
			if (!geometry->HasNudeBodysuit()) return;
			for (int32 ai = 0; binding.appendageIds && ai < binding.appendageCount && ai < MAX_DOLL_APPENDAGES; ai++)
			{
				if (!input.appendages || ai >= input.appendageCount || !input.appendages[ai]) continue;
				int32 fabricCount = geometry->AppendageFabricCornerCount(ai);
				int32 nudeCount = geometry->AppendageBodysuitCornerCount(ai);
				int32 neckCount = geometry->AppendageNeckTrimCornerCount(ai);
				if (fabricCount <= 0 && nudeCount <= 0 && neckCount <= 0) continue;

				auto& overlay = appendageOverlays[ai];
				overlay.appendageId = binding.appendageIds[ai];
				Strings::Format(overlay.meshName, "%s.appendage.%d", meshName.c_str(), ai);

				BuildAppendageOverlayMesh(ai, overlay.meshName.c_str());

				overlay.entityId = CreateGarmentEntity(platform, "bodywear", overlay.meshName.c_str(), binding);
				if (auto skeleton = Components::API::ForISkeletonComponent::Add(overlay.entityId))
				{
					skeleton->SharePaletteFrom(overlay.appendageId);
				}
				FollowDollModel(overlay.appendageId, overlay.entityId);

				HString coveredName;
				Strings::Format(coveredName, "%s.covered", overlay.meshName.c_str());
				overlay.covered = CreateDressedCoveredBody(platform, coveredName.c_str());
				DollDresserBinding appendageBinding = binding;
				appendageBinding.bodyId = overlay.appendageId;
				appendageBinding.coveredSubModel = cachedDoll.appendages[ai].c_str();
				int32 coveredCount = 0;
				const uint8* covered = geometry->CoveredAppendageTriangles(ai, OUT coveredCount);
				overlay.covered->Sync(appendageBinding, covered, coveredCount);
			}
		}

	public:
		explicit DressedBodywear(Platform& _platform) : platform(_platform) {}

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		IBodywearGeometry* Geometry() override { return geometry; }

		void InspectGeometry(Rococo::Function<void(const IBodywearGeometry&)> lambda) const override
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

		const uint8* FullyCoveredBodyTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->FullyCoveredBodyTriangles(count);
		}

		Components::ROID AppendageBodysuitEntityId(int32 appendageIndex) const override
		{
			if (!IsCreated() || appendageIndex < 0 || appendageIndex >= MAX_DOLL_APPENDAGES) return Components::ROID();
			return appendageOverlays[appendageIndex].entityId;
		}

		void Destroy() override
		{
			for (int32 ai = 0; ai < MAX_DOLL_APPENDAGES; ai++)
			{
				auto& overlay = appendageOverlays[ai];
				DeprecateEntity(platform, overlay.entityId);
				if (overlay.covered)
				{
					overlay.covered->Restore(overlay.appendageId);
					overlay.covered = nullptr;
				}
				overlay.appendageId = Components::ROID();
				overlay.meshName = HString();
			}
			DeprecateEntity(platform, entityId);
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			cachedExcludedNude.clear();
			if (geometry) geometry->Clear();
		}

		void Create(const DollDresserBinding& binding, const BodywearSettings& bodywearSettings, bool overTights) override
		{
			ApparelProfileScope profileScope32(EApparelProfileSlot::BodywearGenerate);
			Destroy();
			if (!binding.bodyId || !binding.doll)
			{
				Throw(0, "The bodywear of %s cannot be made: no body entity or doll description was given", binding.owner);
			}
			HString name;
			Strings::Format(name, "%s.bodywear", binding.owner);
			meshName = name;
			cachedDoll = *binding.doll;
			settings = bodywearSettings;
			layeredOverTights = overTights;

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

			cstr appendageHelpers[MAX_DOLL_APPENDAGES] = {};
			uint64 skippedSections[MAX_DOLL_APPENDAGES] = {};
			GetBodywearAppendageOptions(cachedDoll, appendageHelpers, skippedSections);
			input.appendageFoldHelpers = appendageHelpers;
			input.appendageSkippedSections = skippedSections;

			try
			{
				{
				ApparelProfileScope profileScope33(EApparelProfileSlot::BodywearBuildShape);
					geometry->Build(input, helpers, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, bodywearSettings);
				}
				RebuildMesh();
				CreateAppendageOverlays(binding, input);
				entityId = CreateGarmentEntity(platform, "bodywear", meshName.c_str(), binding);
				if (auto bwSkeleton = Components::API::ForISkeletonComponent::Add(entityId))
				{
					bwSkeleton->SharePaletteFrom(binding.bodyId);
				}
				Update(binding.bodyId);
			}
			catch (IException&)
			{
				Destroy();
				throw;
			}
		}

		void SetAppearance(const BodywearSettings& bodywearSettings, bool overTights) override
		{
			ApparelProfileScope profileScope34(EApparelProfileSlot::BodywearGenerate);
			settings = bodywearSettings;
			layeredOverTights = overTights;
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto bwBody = Components::API::ForIBodyComponent::Get(entityId)) bwBody->SetMeshByName(to_fstring(meshName.c_str()));
			for (int32 ai = 0; ai < MAX_DOLL_APPENDAGES; ai++)
			{
				auto& overlay = appendageOverlays[ai];
				if (overlay.entityId && geometry && (geometry->AppendageFabricCornerCount(ai) > 0 || geometry->AppendageBodysuitCornerCount(ai) > 0 || geometry->AppendageNeckTrimCornerCount(ai) > 0))
				{
					BuildAppendageOverlayMesh(ai, overlay.meshName.c_str());
					if (auto ovBody = Components::API::ForIBodyComponent::Get(overlay.entityId)) ovBody->SetMeshByName(to_fstring(overlay.meshName.c_str()));
				}
			}
		}

		void SetExcludedNudeTriangles(const uint8* excluded, int32 count) override
		{
			size_t newCount = (excluded && count > 0) ? (size_t)count : 0;
			if (newCount == cachedExcludedNude.size() && (newCount == 0 || memcmp(cachedExcludedNude.data(), excluded, newCount) == 0))
			{
				return;
			}
			if (newCount > 0) cachedExcludedNude.assign(excluded, excluded + newCount);
			else cachedExcludedNude.clear();
			if (geometry) geometry->SetExcludedNudeTriangles(excluded, count);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto bwBody = Components::API::ForIBodyComponent::Get(entityId)) bwBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			if (geometry) geometry->SetPaintedTriangles(overrides, count);
			if (!IsCreated()) return;
			RebuildMesh();
			if (auto bwBody = Components::API::ForIBodyComponent::Get(entityId)) bwBody->SetMeshByName(to_fstring(meshName.c_str()));
		}

		void Update(Components::ROID bodyId) override
		{
			if (!IsCreated()) return;
			ApparelProfileScope profileScope35(EApparelProfileSlot::Bodywear);
			FollowDollModel(bodyId, entityId);
			for (int32 ai = 0; ai < MAX_DOLL_APPENDAGES; ai++)
			{
				auto& overlay = appendageOverlays[ai];
				if (overlay.entityId && platform.world.ECS.IsActive(overlay.appendageId))
				{
					FollowDollModel(overlay.appendageId, overlay.entityId);
				}
			}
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

	IDressedBodywear* CreateDressedBodywear(Platform& platform)
	{
		return new DressedBodywear(platform);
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

	void ApplyTightsShaderSection(Platform& platform, const DollDescription& doll, cstr meshName, int32 cornerCount, bool nudeBodysuit)
	{
		if (cornerCount <= 0) return;
		ID_SYS_MESH id;
		AABB bounds;
		if (!platform.graphics.meshes.TryGetByName(meshName, OUT id, OUT bounds)) return;

		auto& renderer = platform.graphics.renderer;
		RAL::RALMeshSection section{};
		section.firstVertex = 0;
		section.vertexCount = (uint32)cornerCount;
		section.isHidden = false;
		section.isTwoSided = false;
		section.isAlphaClipped = false;
		try
		{
			section.psAmbientShader = renderer.Shaders().CreatePixelShader(TIGHTS_PIXEL_SHADER);
			if (const DollSectionDescription* sec = nudeBodysuit ? nullptr : FindBodyPrimarySection(doll))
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

	static void FillBodySkinSection(Platform& platform, const DollDescription& doll, OUT RAL::RALMeshSection& section, cstr skinSubModel = nullptr)
	{
		auto& renderer = platform.graphics.renderer;
		const DollSectionDescription* primary = FindBodyPrimarySection(doll);
		if (skinSubModel)
		{
			primary = nullptr;
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				if (Strings::EqI(doll.sections[i].subModel.c_str(), skinSubModel) && doll.sections[i].index == 0)
				{
					primary = &doll.sections[i];
					break;
				}
			}
		}
		if (const DollSectionDescription* sec = primary)
		{
			Dolls::Texturing::SectionMaps maps;
			if (sec->colour.length() > 0 && TightsAssetExists(platform, sec->colour.c_str()))
			{
				maps.hasColour = true;
				maps.alphaClip = sec->alphaClip;
				section.colour = renderer.Textures().LoadDDSTexture(sec->colour.c_str());
				if (sec->normal.length() > 0 && TightsAssetExists(platform, sec->normal.c_str()))
				{
					maps.hasNormal = true;
					section.normal = renderer.Textures().LoadDDSTexture(sec->normal.c_str());
				}
				if (sec->srmf.length() > 0 && TightsAssetExists(platform, sec->srmf.c_str()))
				{
					maps.hasSRMF = true;
					section.srmf = renderer.Textures().LoadDDSTexture(sec->srmf.c_str());
				}
				if (sec->hairTangent.length() > 0 && TightsAssetExists(platform, sec->hairTangent.c_str()))
				{
					maps.hasHairTangent = true;
					section.hairTangent = renderer.Textures().LoadDDSTexture(sec->hairTangent.c_str());
				}
				cstr pixelShader = Dolls::Texturing::GetSectionPixelShader(maps);
				if (pixelShader) section.psAmbientShader = renderer.Shaders().CreatePixelShader(pixelShader);
				section.isAlphaClipped = maps.alphaClip;
			}
			section.isTwoSided = sec->twoSided;
			section.isHidden = sec->hidden;
		}
	}

	void ApplyBodySkinShaderSection(Platform& platform, const DollDescription& doll, cstr meshName, int32 cornerCount)
	{
		if (cornerCount <= 0) return;
		ID_SYS_MESH id;
		AABB bounds;
		if (!platform.graphics.meshes.TryGetByName(meshName, OUT id, OUT bounds)) return;
		RAL::RALMeshSection section{};
		section.firstVertex = 0;
		section.vertexCount = (uint32)cornerCount;
		try
		{
			FillBodySkinSection(platform, doll, OUT section);
			platform.graphics.renderer.Meshes().SetMeshSections(id, &section, 1);
		}
		catch (IException&)
		{
		}
	}

	void ApplyBodywearShaderSections(Platform& platform, const DollDescription& doll, cstr meshName, bool sheerShader, int32 fabricCornerCount, int32 skinTrimCornerCount, bool nudeBodysuit, int32 neckTrimCornerCount, cstr skinSubModel)
	{
		if (fabricCornerCount <= 0 && skinTrimCornerCount <= 0 && neckTrimCornerCount <= 0) return;
		ID_SYS_MESH id;
		AABB bounds;
		if (!platform.graphics.meshes.TryGetByName(meshName, OUT id, OUT bounds)) return;

		auto& renderer = platform.graphics.renderer;
		RAL::RALMeshSection sections[3]{};
		uint32 sectionCount = 0;
		try
		{
			if (fabricCornerCount > 0)
			{
				RAL::RALMeshSection& s = sections[sectionCount++];
				s.firstVertex = 0;
				s.vertexCount = (uint32)fabricCornerCount;
				s.isHidden = false;
				s.isTwoSided = false;
				s.isAlphaClipped = false;
				if (sheerShader)
				{
					s.psAmbientShader = renderer.Shaders().CreatePixelShader(LEOTARD_PIXEL_SHADER);
					if (const DollSectionDescription* sec = nudeBodysuit ? nullptr : FindBodyPrimarySection(doll))
					{
						if (sec->colour.length() > 0 && TightsAssetExists(platform, sec->colour.c_str()))
						{
							s.colour = renderer.Textures().LoadDDSTexture(sec->colour.c_str());
						}
						if (sec->normal.length() > 0 && TightsAssetExists(platform, sec->normal.c_str()))
						{
							s.normal = renderer.Textures().LoadDDSTexture(sec->normal.c_str());
						}
					}
				}
			}
			if (skinTrimCornerCount > 0)
			{
				RAL::RALMeshSection& s = sections[sectionCount++];
				s.firstVertex = (uint32)fabricCornerCount;
				s.vertexCount = (uint32)skinTrimCornerCount;
				// The nude bodysuit replaces the hidden body skin, including the legs, feet and hands, so it is drawn with the body's skin maps.
				// Without them it is the flat fallback skin colour, Assigning a morph rebuilds this overlay, so the flat colour shows if the maps are missing.
				FillBodySkinSection(platform, doll, OUT s, skinSubModel);
			}
			if (neckTrimCornerCount > 0)
			{
				RAL::RALMeshSection& s = sections[sectionCount++];
				s.firstVertex = (uint32)(fabricCornerCount + skinTrimCornerCount);
				s.vertexCount = (uint32)neckTrimCornerCount;
				FillBodySkinSection(platform, doll, OUT s, skinSubModel);
			}
			if (sectionCount > 0)
			{
				renderer.Meshes().SetMeshSections(id, sections, sectionCount);
			}
		}
		catch (IException&)
		{
		}
	}
}
