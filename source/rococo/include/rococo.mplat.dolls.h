#pragma once
#include <rococo.dolls.h>

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE IRenderer;
	DECLARE_ROCOCO_INTERFACE IMeshBuilder;
}

namespace Rococo::Dolls
{
	DECLARE_ROCOCO_INTERFACE IDollHouse;
	DECLARE_ROCOCO_INTERFACE IDollLoader;

	ROCOCO_INTERFACE IDollHouseSupervisor
	{
		virtual void Free() = 0;
		virtual IDollHouse& Interop() = 0;
	};

	[[nodiscard]] IDollHouseSupervisor* CreateDollHouse(Graphics::IRenderer& renderer, Graphics::IMeshBuilder& meshes, IDollLoader& dollLoader);
}