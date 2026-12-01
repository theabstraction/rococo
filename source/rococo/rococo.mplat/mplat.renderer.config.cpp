#include <rococo.mplat.h>

using namespace Rococo;
using namespace Rococo::Graphics;

namespace ANON
{
	struct RendererConfig : public IRendererConfigSupervisor
	{
		IRenderer& renderer;

		RendererConfig(IRenderer& _renderer) : renderer(_renderer) 
		{
			static_assert(sizeof(SampleStateDef) == 32, "Expecting someone taller");
		}

		void Free() override
		{
			delete this;
		}

		void SetSampler(const SampleStateDef& ssd, SampleIndex index) override
		{
			renderer.SetSampler(
				(uint32) index,
				(Samplers::Filter) ssd.method,
				(Samplers::AddressMode) ssd.u,
				(Samplers::AddressMode) ssd.v,
				(Samplers::AddressMode) ssd.w,
				ssd.borderColour);
		}

		// The Sexy enum (Rococo.sxh: Off 0, On 1, Debug 2) and the renderer enum (rococo.renderer.types.h: On 0, Off 1, Debug 2) differ in order, so map by name, never by value
		static EAmbientOcclusionMode ToRendererMode(Rococo::MPlat::EAmbientOcclusionModeInterop mode)
		{
			using namespace Rococo::MPlat;

			switch (mode)
			{
			case EAmbientOcclusionModeInterop::Off:
				return EAmbientOcclusionMode::Off;
			case EAmbientOcclusionModeInterop::On:
				return EAmbientOcclusionMode::On;
			case EAmbientOcclusionModeInterop::Debug:
				return EAmbientOcclusionMode::Debug;
			default:
				// A value the script forged from an integer. Fall back to the renderer default rather than throw
				return AmbientOcclusionSettings().mode;
			}
		}

		void SetAmbientOcclusionMode(Rococo::MPlat::EAmbientOcclusionModeInterop ambientOcclusionMode) override
		{
			AmbientOcclusionSettings settings = renderer.GetAmbientOcclusion();
			settings.mode = ToRendererMode(ambientOcclusionMode);
			renderer.SetAmbientOcclusion(settings);
		}
	};
}

namespace Rococo
{
	namespace Graphics
	{
		IRendererConfigSupervisor* CreateRendererConfig(IRenderer& renderer)
		{
			return new ANON::RendererConfig(renderer);
		}
	}
}