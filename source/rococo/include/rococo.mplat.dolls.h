#pragma once
#include <rococo.dolls.h>

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE IRenderer;
	DECLARE_ROCOCO_INTERFACE IMeshBuilder;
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

	[[nodiscard]] IDollHouseSupervisor* CreateDollHouse(Graphics::IRenderer& renderer, Graphics::IMeshBuilder& meshes, IDollLoader& dollLoader);
}