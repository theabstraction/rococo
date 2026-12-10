#pragma once
#include <components/rococo.ecs.ex.h>
#include <rococo.dolls.skinning.h>
#include "../../component.modules/animation/code-gen/animation.sxh.h"

namespace Rococo::Components
{
	// The animation playback of an entity: the mixer that holds the playing animation, its clock, speed and loop flag and any crossfade under way, and the portfolio of animations it can play by short name.
	// The doll house binds the mixer (IDollHouse.BindSkinnedBody) and advances it once a frame, sampling it into the pose of the entity's skeleton component.
	// The animation loader and the portfolio library are shared, and are not part of the component.
	ROCOCO_INTERFACE IAnimationComponent : Rococo::Components::Generated::IAnimationBase
	{
		// Gives the entity a mixer, replacing any it had, and clears the portfolio. The component takes ownership of the mixer, and frees it when it is replaced, unbound or the component dies, even if this throws. Throws if the mixer is null
		virtual void BindDollMixer(Dolls::Skinning::IAnimationMixer* mixer) = 0;

		// Frees the mixer, if there is one, and clears the portfolio
		virtual void UnbindDollMixer() = 0;

		// The mixer, or nullptr if none is bound
		[[nodiscard]] virtual Dolls::Skinning::IAnimationMixer* DollMixer() = 0;

		// The animations the entity can play by short name, or nullptr. Portfolios live as long as the doll house's portfolio library. Throws if no mixer is bound
		virtual void SetPortfolio(Dolls::IAnimationPortfolio* portfolio) = 0;
		[[nodiscard]] virtual Dolls::IAnimationPortfolio* Portfolio() = 0;
	};
}

#ifndef ROCOCO_COMPONENTS_ANIMATION_API
# define ROCOCO_COMPONENTS_ANIMATION_API ROCOCO_API_IMPORT
#endif

DECLARE_SINGLETON_METHODS(ROCOCO_COMPONENTS_ANIMATION_API, IAnimationComponent)