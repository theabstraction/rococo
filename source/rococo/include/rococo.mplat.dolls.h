#pragma once
#include <rococo.dolls.h>

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE IRenderer;
	DECLARE_ROCOCO_INTERFACE IMeshBuilderSupervisor;
	DECLARE_ROCOCO_INTERFACE IEntityAnimator;
}

namespace Rococo::Dolls
{
	DECLARE_ROCOCO_INTERFACE IDollHouse;
	DECLARE_ROCOCO_INTERFACE IDollLoader;

	namespace IK
	{
		DECLARE_ROCOCO_INTERFACE IDollFloorQuery;
	}

	ROCOCO_INTERFACE IDollHouseSupervisor
	{
		virtual void Free() = 0;
		virtual IDollHouse& Interop() = 0;

		// Advances the animation playback of skinned doll bodies, to be given to the scene with ISceneSupervisor::SetEntityAnimator
		virtual Graphics::IEntityAnimator& Animator() = 0;

		// The floor that foot IK plants feet on, such as HV's sector floors, or null for the test floor of IDollHouse.SetIKFloorPlane and AddIKFloorStep. The query has to outlive the doll house or be replaced first
		virtual void SetFloorQuery(const IK::IDollFloorQuery* query) = 0;
	};

	// The doll house keeps what is shared by every doll body: the doll models' renderer meshes, the animation loader and the portfolio library.
	// The pose of each skinned body is kept by the entity's skeleton component and its animation playback by its animation component, which BindSkinnedBody adds, so they die with the entity.
	// The ecs and the skeleton and animation component tables have to outlive the doll house, which unbinds the doll state of every entity when it is freed.
	[[nodiscard]] IDollHouseSupervisor* CreateDollHouse(Graphics::IRenderer& renderer, Graphics::IMeshBuilderSupervisor& meshes, IDollLoader& dollLoader);
}