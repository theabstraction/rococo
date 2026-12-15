#include <rococo.types.h>
#include <components/rococo.components.animation.h>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Dolls;

namespace Rococo::Animation
{
	// The playback state of an entity. The mixer holds the playing animation, its clock, speed and loop flag, and the animation a crossfade is replacing
	class AnimationImpl : public IAnimationComponent
	{
		AutoFree<Skinning::IAnimationMixer> mixer;
		IAnimationPortfolio* portfolio = nullptr; // Portfolios live as long as the doll house's portfolio library
	public:
		AnimationImpl(InstanceInfo&)
		{

		}

		ComponentTypeInfo TypeInfo() const override
		{
			return ComponentTypeInfo{ "AnimationImpl" };
		};

		void Reflect(ComponentReflectionInfo& info) override
		{
			UNUSED(info);
		}

		void BindDollMixer(Skinning::IAnimationMixer* newMixer) override
		{
			if (!newMixer)
			{
				Throw(0, "%s: the mixer was null", __ROCOCO_FUNCTION__);
			}

			mixer = newMixer;
			portfolio = nullptr;
		}

		void UnbindDollMixer() override
		{
			mixer = nullptr;
			portfolio = nullptr;
		}

		Skinning::IAnimationMixer* DollMixer() override
		{
			return mixer;
		}

		void SetPortfolio(IAnimationPortfolio* newPortfolio) override
		{
			if (!mixer)
			{
				Throw(0, "%s: the entity has no animation mixer", __ROCOCO_FUNCTION__);
			}

			portfolio = newPortfolio;
		}

		IAnimationPortfolio* Portfolio() override
		{
			return portfolio;
		}
	};
}

#include <components/rococo.ecs.builder.inl>

DEFINE_DEFAULT_FACTORY(IAnimationComponent, Rococo::Animation::AnimationImpl);
