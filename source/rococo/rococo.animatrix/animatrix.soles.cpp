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

// Helpers that move the debug draws of the garments with the doll, after rococo.apparel.rendering has lifted it onto its soles.

namespace Rococo::Animatrix
{
	using namespace Rococo::Components;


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
