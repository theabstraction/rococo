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

	RGBAb ColourTint(EShirtSleeveColour colour, RGBAb fallback)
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
	}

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
		TrousersGuiSettings settings;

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
		bool RebuildMesh(Platform& platform)
		{
			if (!geometry || !geometry->IsBuilt() || meshName.length() == 0) return false;
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			int32 uvCount = 0;
			const Vec2* uvs = geometry->DrawUVs(uvCount);
			if (count <= 0 || !pos || !nrm || !uvs || uvCount != count) return false;

			RGBAb tint = settings.useCustomColour ? RGBAb(settings.customColour.red, settings.customColour.green, settings.customColour.blue, 255) : ColourTint(settings.colour, RGBAb(58, 64, 84, 255));
			auto mat = Graphics::MaterialVertexData::Untextured(tint, clamp(settings.gloss, 0.0f, 1.0f));
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			for (int32 i = 0; i + 2 < count; i += 3)
			{
				Graphics::ObjectVertex v[3];
				for (int32 j = 0; j < 3; j++)
				{
					int32 c = i + j;
					v[j].position = pos[c];
					v[j].normal = nrm[c];
					v[j].uv = uvs[c];
					v[j].material = mat;
				}
				mb.AddTriangle(v[0], v[1], v[2]);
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

		bool Create(Platform& platform, cstr name, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const TrousersGuiSettings& trousersSettings) override
		{
			Destroy(platform);
			if (!bodyId || !geometry) return false;
			meshName = HString(name);
			settings = trousersSettings;

			Apparel::DollApparelInput input;
			std::vector<const Dolls::Geometry::ISubModel*> followerModels;
			if (!GatherDollApparelInput(doll, bodyId, followerIds, followerCount, followerModels, input)) return false;

			if (!geometry->Build(input, trousersSettings)) return false;

			try
			{
				// The mesh is built in the bind pose, as before: rococo.apparel posed the trousers at the end of Build
				geometry->PrepareMeshBuild();
				if (!RebuildMesh(platform))
				{
					Destroy(platform);
					return false;
				}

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
			// As before, the mesh is made again in the bind pose, and the next Update poses it
			geometry->PrepareMeshBuild();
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
			if (!pose) return;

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
