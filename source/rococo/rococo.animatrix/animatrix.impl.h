// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: interfaces shared between the implementation files of the animatrix, kept apart from the public animatrix.h

#include "animatrix.h"
#include <components/rococo.ecs.roid.h>
#include <rococo.tailor.h>

namespace Rococo::Animatrix
{
	// ---- animatrix.skinned.shirt.cpp ----

	// What the skin link debug draw of a skinned shirt shows
	enum class ESkinLinkDebug : int32
	{
		Off = 0,
		All,               // A rod from every cloth particle to the body point it took its skin weights from
		SeamsAndSuspects   // Only the seam particles (such as the armholes) and the suspect links: mismatched, fallback, unmatched or longer than 3 cm
	};

	// A tailored shirt drafted and settled in the doll's bind model space, skinned from the body and its skin followers, and deformed each frame from the doll's live pose
	ROCOCO_INTERFACE ISkinnedShirt
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		// The ECS entity of the shirt, valid while it is created
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		// Drafts and settles the shirt for the doll bodyId, named meshName, and skins it from the body and followerIds. Destroys any earlier shirt. False if it could not be made
		virtual bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const ShirtGuiSettings& shirtSettings = ShirtGuiSettings()) = 0;
		// Updates only the sleeve colour on the existing shirt mesh immediately, without re-draping
		virtual void SetSleeveColour(Platform& platform, EShirtSleeveColour colour) = 0;
		// Moves the shirt with the doll bodyId and skins it from the doll's pose
		virtual void Update(Platform& platform, Components::ROID bodyId) = 0;
		// Removes the shirt's entity
		virtual void Destroy(Platform& platform) = 0;
		// The skin link debug draw: which mode it is in, and the entity of its rods, which is added to the scene while it is not Off
		virtual void SetLinkDebugMode(ESkinLinkDebug mode) = 0;
		[[nodiscard]] virtual ESkinLinkDebug LinkDebugMode() const = 0;
		[[nodiscard]] virtual Components::ROID LinkDebugEntityId() const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ISkinnedShirt* CreateSkinnedShirt();

	// The skin link debug draw of animatrix.skinned.shirt.cpp, shared with the shirt of the Cloth mode
	namespace SkinLinks
	{
		constexpr float SHIRT_LINK_TRANSPARENCY = 0.6f; // The shirt is dithered away this much while the links show

		// Builds (or rebuilds) the mesh of rods and balls of the links, named meshName, into debugEntityId, which is made if it is not active.
		// clothPositions (clothCount) are the cloth particles as drawn now, bodyPositions (bodyCount) the body vertices as posed now, both in the same space
		void BuildMesh(
			Platform& platform,
			cstr meshName,
			ESkinLinkDebug linkDebugMode,
			const Tailor::SkinTransferDebugLink* debugLinks,
			int32 linkCount,
			const Vec3* clothPositions,
			int32 clothCount,
			const Vec3* bodyPositions,
			int32 bodyCount,
			const Maths::Triangulation::IndexTriangle* bodyTriangles,
			int32 bodyTriangleCount,
			Components::ROID& debugEntityId);

		// Deprecates the entity of the links, if it is active
		void DestroyMesh(Platform& platform, Components::ROID& debugEntityId);
	}
}
