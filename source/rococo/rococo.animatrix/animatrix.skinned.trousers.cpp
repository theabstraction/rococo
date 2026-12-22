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

		bool IsTrousersCreated() const
		{
			return dressed && (bool)dressed->TrousersEntityId();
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
			if (!IsTrousersCreated())
			{
				SkinLinks::DestroyMesh(platform, debugEntityId);
				return;
			}
			if (!bodyId)
			{
				Throw(0, "ISkinnedTrousersDebug::Update: the trousers are created, but no body entity was given to draw their skin links from");
			}

			auto trousersBody = Components::API::ForIBodyComponent::Get(dressed->TrousersEntityId());
			if (trousersBody) trousersBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);

			if (linkDebugMode != ESkinLinkDebug::Off)
			{
				dressed->UpdateTrousersSkinLinks();
			}

			struct Inspector final : Apparel::ISkinnedTrousersInspector
			{
				SkinnedTrousersDebug& self;
				Platform& platform;
				Components::ROID bodyId;
				Inspector(SkinnedTrousersDebug& _self, Platform& _platform, Components::ROID _bodyId) : self(_self), platform(_platform), bodyId(_bodyId) {}

				void OnSkinnedTrousers(const Apparel::ISkinnedTrousersGeometry& geometry) override
				{
					auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
					auto links = geometry.GetSkinLinkData();
					if (self.linkDebugMode != ESkinLinkDebug::Off && links.linkCount > 0)
					{
						SkinLinks::BuildMesh(platform, self.linkMesh.c_str(), self.linkDebugMode, links.links, links.linkCount, links.clothPositions, links.clothCount, links.bodyPositions, links.bodyCount, links.bodyTriangles, links.bodyTriangleCount, self.debugEntityId);
						auto debugBody = Components::API::ForIBodyComponent::Get(self.debugEntityId);
						if (debugBody)
						{
							debugBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
							debugBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
						}
					}
				}
			} inspector{ *this, platform, bodyId };

			if (!dressed->InspectTrousers(inspector))
			{
				SkinLinks::DestroyMesh(platform, debugEntityId);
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
