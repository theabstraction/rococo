// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: interfaces shared between the implementation files of the animatrix, kept apart from the public animatrix.h

#include "animatrix.h"
#include <components/rococo.ecs.roid.h>

namespace Rococo::Animatrix
{
	// ---- animatrix.skinned.shirt.cpp ----

	// A tailored shirt drafted and settled in the doll's bind model space, skinned from the body and its skin followers, and deformed each frame from the doll's live pose
	ROCOCO_INTERFACE ISkinnedShirt
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		// The ECS entity of the shirt, valid while it is created
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		// Drafts and settles the shirt for the doll bodyId, named meshName, and skins it from the body and followerIds. Destroys any earlier shirt. False if it could not be made
		virtual bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount) = 0;
		// Moves the shirt with the doll bodyId and skins it from the doll's pose
		virtual void Update(Platform& platform, Components::ROID bodyId) = 0;
		// Removes the shirt's entity
		virtual void Destroy(Platform& platform) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ISkinnedShirt* CreateSkinnedShirt();
}
