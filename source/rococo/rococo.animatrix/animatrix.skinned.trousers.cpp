// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skin link debug draw of the trousers that rococo.apparel.rendering makes for the animatrix stages.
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
	// The skin link debug draw of the trousers that the dressed doll of rococo.apparel.rendering owns
	class SkinnedTrousersDebug final : public ISkinnedTrousersDebug
	{
		Apparel::IDressedDoll* dressed = nullptr;
		ESkinLinkDebug linkDebugMode = ESkinLinkDebug::Off;
		Components::ROID debugEntityId;

		HString linkMesh; // <prefix>.trousers.skinlinks, with the stage's own prefix

		Apparel::ISkinnedTrousersGeometry* Geometry() const
		{
			return dressed ? dressed->TrousersGeometry() : nullptr;
		}

		bool IsTrousersCreated() const
		{
			return Geometry() != nullptr && dressed->TrousersEntityId();
		}

	public:
		SkinnedTrousersDebug(cstr meshPrefix)
		{
			if (meshPrefix == nullptr || *meshPrefix == 0)
			{
				Throw(0, "CreateSkinnedTrousersDebug: no mesh prefix was given. Give the stage's own prefix, such as animatrix.stage or animatrix.weapons");
			}
			Strings::Format(linkMesh, "%s.trousers.skinlinks", meshPrefix);
		}

		void SetDressedDoll(Apparel::IDressedDoll* _dressed) override
		{
			dressed = _dressed;
		}

		void SetLinkDebugMode(ESkinLinkDebug mode) override
		{
			linkDebugMode = mode;
			if (linkDebugMode == ESkinLinkDebug::Off && IsTrousersCreated())
			{
				auto trousersBody = Components::API::ForIBodyComponent::Get(dressed->TrousersEntityId());
				if (trousersBody) trousersBody->SetTransparency(0.0f);
			}
		}

		ESkinLinkDebug LinkDebugMode() const override { return linkDebugMode; }

		Components::ROID LinkDebugEntityId() const override
		{
			return linkDebugMode != ESkinLinkDebug::Off && IsTrousersCreated() ? debugEntityId : Components::ROID();
		}

		void Update(Platform& platform, Components::ROID bodyId) override
		{
			auto* geometry = Geometry();
			if (!geometry || !dressed->TrousersEntityId())
			{
				SkinLinks::DestroyMesh(platform, debugEntityId);
				return;
			}
			if (!bodyId)
			{
				Throw(0, "ISkinnedTrousersDebug::Update: the trousers are created, but no body entity was given to draw their skin links from");
			}
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose)
			{
				Throw(0, "ISkinnedTrousersDebug::Update: the body entity #%llX has no doll pose to draw the trousers' skin links from. Bind the body to its doll with BindSkinnedBody", (unsigned long long) bodyId.Value());
			}

			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto trousersBody = Components::API::ForIBodyComponent::Get(dressed->TrousersEntityId());
			if (trousersBody) trousersBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);

			auto links = geometry->GetSkinLinkData();
			if (linkDebugMode != ESkinLinkDebug::Off && links.linkCount > 0)
			{
				geometry->UpdateSkinLinks(*pose);
				links = geometry->GetSkinLinkData();
				SkinLinks::BuildMesh(platform, linkMesh.c_str(), linkDebugMode, links.links, links.linkCount, links.clothPositions, links.clothCount, links.bodyPositions, links.bodyCount, links.bodyTriangles, links.bodyTriangleCount, debugEntityId);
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
			SkinLinks::DestroyMesh(platform, debugEntityId);
		}

		void Free() override
		{
			delete this;
		}
	};

	ISkinnedTrousersDebug* CreateSkinnedTrousersDebug(cstr meshPrefix)
	{
		return new SkinnedTrousersDebug(meshPrefix);
	}
}
