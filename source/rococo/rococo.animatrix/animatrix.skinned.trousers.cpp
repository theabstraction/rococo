// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned trousers of the rococo.animatrix stage, behind ISkinnedTrousers (animatrix.impl.h).
// The drafting, settling, skin weight transfer, waistband flare and posing are the work of rococo.apparel (ISkinnedTrousersGeometry, rococo.apparel.h).
// This file finds the doll in the ECS, gives its bind-pose sub models to rococo.apparel, and builds and poses the renderer mesh from the draw data it gives back,
// with the animatrix's own material, colour and weave shader. It owns the trousers' entity and keeps the skin link debug draw shared with the shirt.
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

namespace Rococo::Animatrix
{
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

	class SkinnedTrousers final : public ISkinnedTrousers
	{
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		AutoFree<Apparel::ISkinnedTrousersGeometry> geometry = Apparel::CreateSkinnedTrousersGeometry();

		// The skin link debug draw
		ESkinLinkDebug linkDebugMode = ESkinLinkDebug::Off;
		Components::ROID debugEntityId;
		TrousersSettings settings;

		bool IsCreated() const override { return entityId && hasMesh && geometry && geometry->IsBuilt(); }
		Components::ROID EntityId() const override { return entityId; }

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->CoveredBodyTriangles(count);
		}

		// Builds the trousers mesh from the draw corners rococo.apparel gives, in draw order: both sides of every triangle, front then back
		void RebuildMesh(Platform& platform)
		{
			if (!geometry || !geometry->IsBuilt())
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the trousers have not been built", meshName.c_str());
			}
			if (meshName.length() == 0)
			{
				Throw(0, "The trousers mesh cannot be rebuilt: the trousers have no mesh name");
			}
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			int32 uvCount = 0;
			const Vec2* uvs = geometry->DrawUVs(uvCount);
			if (count <= 0 || !pos || !nrm)
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the built trousers have no draw corners", meshName.c_str());
			}
			if (!uvs || uvCount != count)
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the trousers have %d draw corners, but %d UVs", meshName.c_str(), count, uvs ? uvCount : 0);
			}

			// The colour and gloss are rococo.apparel's rules: it gives the finished draw corners with their material
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			MeshBuilderDrawSink sink(mb, Graphics::MaterialVertexData());
			geometry->WriteDrawCorners(settings, sink);
			mb.End(true, false);
			// The trousers cast shadows, as the body did under them
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			bool isRequestedAvailable = ShirtWeave::IsShaderAvailable(platform, settings.weave);
			bool isPlainAvailable = settings.weave != EShirtWeave::Plain && !isRequestedAvailable ? ShirtWeave::IsShaderAvailable(platform, EShirtWeave::Plain) : isRequestedAvailable;
			bool hasWeave = false;
			EShirtWeave weave = Apparel::ChooseAvailableWeave(settings.weave, isRequestedAvailable, isPlainAvailable, hasWeave);
			if (hasWeave)
			{
				platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, to_fstring(ShirtWeave::PixelShaderPath(weave)), false);
			}
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				Throw(0, "The trousers mesh %s cannot be rebuilt: the mesh builder did not keep a mesh of that name", meshName.c_str());
			}
		}

		void Create(Platform& platform, cstr name, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, const TrousersSettings& trousersSettings) override
		{
			Destroy(platform);
			if (!bodyId)
			{
				Throw(0, "ISkinnedTrousers::Create: the trousers %s cannot be made for the body %s: no body entity was given", name, doll.body.c_str());
			}
			if (!geometry)
			{
				Throw(0, "ISkinnedTrousers::Create: the trousers %s have no rococo.apparel trousers geometry", name);
			}
			meshName = HString(name);
			settings = trousersSettings;

			Apparel::DollApparelInput input;
			std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
			ApparelInput::GatherDollApparelInput(doll, bodyId, appendageIds, appendageCount, appendageModels, input);

			try
			{
				geometry->Build(input, trousersSettings);

				// Build leaves the draw mesh in the bind pose, so the renderer mesh starts in the bind pose. Update poses it below
				RebuildMesh(platform);

				entityId = platform.world.ECS.NewROID();
				auto trousersBody = Components::API::ForIBodyComponent::Add(entityId);
				if (auto dollBody = Components::API::ForIBodyComponent::Get(bodyId))
				{
					trousersBody->SetModelMatrix(dollBody->Model());
					trousersBody->SetScale(dollBody->Scale());
				}
				else
				{
					Throw(0, "ISkinnedTrousers::Create: the trousers %s cannot be placed: the body %s, entity #%llX, has no body component", name, doll.body.c_str(), (unsigned long long) bodyId.Value());
				}
				trousersBody->SetMeshByName(to_fstring(name));

				Update(platform, bodyId);
			}
			catch (IException&)
			{
				// Leave no half made trousers, and let the caller see why they could not be made
				Destroy(platform);
				throw;
			}
		}

		void SetColourAndWeave(Platform& platform)
		{
			if (!IsCreated()) return;
			// The renderer mesh is made again from the bind-pose draw mesh, and the next Update poses it
			geometry->ResetDrawMeshToBindPose();
			RebuildMesh(platform);
		}

		void SetAppearance(Platform& platform, const TrousersSettings& appearance) override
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
			if (!IsCreated()) return;
			if (!bodyId)
			{
				Throw(0, "ISkinnedTrousers::Update: the trousers %s are created, but no body entity was given to pose them from", meshName.c_str());
			}
			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto trousersBody = Components::API::ForIBodyComponent::Get(entityId);
			if (dollBody && trousersBody)
			{
				trousersBody->SetModelMatrix(dollBody->Model());
				trousersBody->SetScale(dollBody->Scale());
			}
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose)
			{
				Throw(0, "ISkinnedTrousers::Update: the trousers %s are created, but the body entity #%llX has no doll pose to pose them from. Bind the body to its doll with BindSkinnedBody", meshName.c_str(), (unsigned long long) bodyId.Value());
			}

			geometry->Pose(*pose);

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count > 0 && pos && nrm)
			{
				platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, pos, nrm, (uint32)count);
			}

			if (trousersBody) trousersBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);
			auto links = geometry->GetSkinLinkData();
			if (linkDebugMode != ESkinLinkDebug::Off && links.linkCount > 0)
			{
				geometry->UpdateSkinLinks(*pose);
				links = geometry->GetSkinLinkData();
				HString name;
				Strings::Format(name, "%s.skinlinks", meshName.c_str());
				SkinLinks::BuildMesh(platform, name.c_str(), linkDebugMode, links.links, links.linkCount, links.clothPositions, links.clothCount, links.bodyPositions, links.bodyCount, links.bodyTriangles, links.bodyTriangleCount, debugEntityId);
				auto debugBody = Components::API::ForIBodyComponent::Get(debugEntityId);
				if (debugBody)
				{
					debugBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
					debugBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
				}
			}
		}

		void Destroy(Platform& platform) override
		{
			if (entityId && platform.world.ECS.IsActive(entityId)) platform.world.ECS.Deprecate(entityId);
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			SkinLinks::DestroyMesh(platform, debugEntityId);
			if (geometry) geometry->Clear();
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

		void SetWaistbandFlare(float flareMetres) override
		{
			// As before, the trousers are put back in the bind pose, and the next Update poses them again
			if (geometry) geometry->SetWaistbandFlare(flareMetres);
		}

		Apparel::ISkinnedTrousersGeometry* Geometry() override
		{
			return geometry;
		}

		float WaistHeight() const override { return IsCreated() ? geometry->WaistHeight() : 0.0f; }

		const Vec3* BindPositions(OUT int32& count) const override
		{
			if (!IsCreated())
			{
				count = 0;
				return nullptr;
			}
			return geometry->BindPositions(count);
		}

		void Free() override { delete this; }
	};

	ISkinnedTrousers* CreateSkinnedTrousers()
	{
		return new SkinnedTrousers();
	}
}
