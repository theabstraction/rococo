#pragma once
#include <rococo.dolls.h>

namespace Rococo
{
	struct IECS;
}

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE IRenderer;
	DECLARE_ROCOCO_INTERFACE IMeshBuilderSupervisor;
	DECLARE_ROCOCO_INTERFACE IBonePaletteProvider;
}

namespace Rococo::Dolls
{
	DECLARE_ROCOCO_INTERFACE IDollHouse;
	DECLARE_ROCOCO_INTERFACE IDollLoader;

	ROCOCO_INTERFACE IDollHouseSupervisor
	{
		virtual void Free() = 0;
		virtual IDollHouse& Interop() = 0;

		// The poses of skinned doll bodies, to be given to the scene with ISceneSupervisor::SetBonePaletteProvider
		virtual Graphics::IBonePaletteProvider& PaletteProvider() = 0;
	};

	// The doll house keeps the bodies of entities that are active in the ECS: the bodies of entities that are deprecated are discarded by the next IBonePaletteProvider::Update
	// The ecs has to outlive the doll house.
	[[nodiscard]] IDollHouseSupervisor* CreateDollHouse(Graphics::IRenderer& renderer, Graphics::IMeshBuilderSupervisor& meshes, IDollLoader& dollLoader, IECS& ecs);
}