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

		void SetBloomEnabled(boolean32 isEnabled) override
		{
			PostProcessSettings settings = renderer.GetPostProcessing();
			settings.isBloomEnabled = isEnabled != 0;
			renderer.SetPostProcessing(settings);
		}

		boolean32 IsBloomEnabled() override
		{
			return renderer.GetPostProcessing().isBloomEnabled ? 1 : 0;
		}

		void SetBloom(float strength, float threshold, float softKnee) override
		{
			PostProcessSettings settings = renderer.GetPostProcessing();
			settings.bloomStrength = strength;
			settings.bloomThreshold = threshold;
			settings.bloomSoftKnee = softKnee;
			renderer.SetPostProcessing(settings);
		}

		void SetBloomShape(float radius, int32 levels) override
		{
			PostProcessSettings settings = renderer.GetPostProcessing();
			settings.bloomRadius = radius;
			settings.bloomMipCount = levels;
			renderer.SetPostProcessing(settings);
		}

		void SetExposure(float exposure) override
		{
			PostProcessSettings settings = renderer.GetPostProcessing();
			settings.exposure = exposure;
			renderer.SetPostProcessing(settings);
		}

		// The Sexy enum (Rococo.sxh) and the renderer enum (rococo.renderer.types.h) are separate types, so map by name, never by value, as for the AO mode
		static ETonemapOperator ToRendererTonemap(Rococo::MPlat::ETonemapOperatorInterop tonemap)
		{
			using namespace Rococo::MPlat;

			switch (tonemap)
			{
			case ETonemapOperatorInterop::ACES:
				return ETonemapOperator::ACESFitted;
			case ETonemapOperatorInterop::Clamp:
				return ETonemapOperator::Clamp;
			default:
				// A value the script forged from an integer. Fall back to the renderer default rather than throw
				return PostProcessSettings().tonemap;
			}
		}

		void SetTonemap(Rococo::MPlat::ETonemapOperatorInterop tonemap) override
		{
			PostProcessSettings settings = renderer.GetPostProcessing();
			settings.tonemap = ToRendererTonemap(tonemap);
			renderer.SetPostProcessing(settings);
		}

		void SetSkyLighting(float sky, float ambient, float reflection) override
		{
			LightingSettings settings = renderer.GetLighting();
			settings.skyScale = sky;
			settings.ambientScale = ambient;
			settings.reflectionScale = reflection;
			renderer.SetLighting(settings);
		}

		void SetLightLimit(int32 maxLights) override
		{
			LightingSettings settings = renderer.GetLighting();
			settings.maxLights = maxLights;
			renderer.SetLighting(settings);
		}

		void SetFogEnabled(boolean32 isEnabled) override
		{
			FogSettings settings = renderer.GetFog();
			settings.isEnabled = isEnabled != 0;
			renderer.SetFog(settings);
		}

		boolean32 IsFogEnabled() override
		{
			return renderer.GetFog().isEnabled ? 1 : 0;
		}

		void SetFogDensity(float density, float heightFalloff, float baseHeight) override
		{
			FogSettings settings = renderer.GetFog();
			settings.density = density;
			settings.heightFalloff = heightFalloff;
			settings.baseHeight = baseHeight;
			renderer.SetFog(settings);
		}

		void SetFogScattering(float red, float green, float blue, float anisotropy) override
		{
			FogSettings settings = renderer.GetFog();
			settings.scattering = RGBA(red, green, blue, 1.0f);
			settings.anisotropy = anisotropy;
			renderer.SetFog(settings);
		}

		void SetFogQuality(int32 steps, float maxDistance, int32 downscale) override
		{
			FogSettings settings = renderer.GetFog();
			settings.stepCount = steps;
			settings.maxDistance = maxDistance;
			settings.downscale = downscale;
			renderer.SetFog(settings);
		}

		void SetFogFilter(boolean32 isBlurEnabled, int32 blurRadius, boolean32 isNoiseAnimated) override
		{
			FogSettings settings = renderer.GetFog();
			settings.isBlurEnabled = isBlurEnabled != 0;
			settings.blurRadius = blurRadius;
			settings.isNoiseAnimated = isNoiseAnimated != 0;
			renderer.SetFog(settings);
		}

		void SetFogLightIntensity(float mainLight, float otherLights, float ambient) override
		{
			FogSettings settings = renderer.GetFog();
			settings.mainLightIntensity = mainLight;
			settings.otherLightIntensity = otherLights;
			settings.ambientIntensity = ambient;
			renderer.SetFog(settings);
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