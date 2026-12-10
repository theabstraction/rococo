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

		void SetHairSheen(float strength, float shift, float exponent) override
		{
			LightingSettings settings = renderer.GetLighting();
			settings.hairSheenStrength = strength;
			settings.hairSheenShift = shift;
			settings.hairSheenExponent = exponent;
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

		static EAntiAliasingMode ToRendererAntiAliasing(Rococo::MPlat::EAntiAliasingModeInterop mode)
		{
			using namespace Rococo::MPlat;

			switch (mode)
			{
			case EAntiAliasingModeInterop::None:
				return EAntiAliasingMode::None;
			case EAntiAliasingModeInterop::FXAA:
				return EAntiAliasingMode::FXAA;
			case EAntiAliasingModeInterop::SMAA:
				return EAntiAliasingMode::SMAA;
			default:
				// A value the script forged from an integer. Fall back to the renderer default rather than throw
				return AntiAliasingSettings().mode;
			}
		}

		void SetAntiAliasing(Rococo::MPlat::EAntiAliasingModeInterop mode) override
		{
			AntiAliasingSettings settings = renderer.GetAntiAliasing();
			settings.mode = ToRendererAntiAliasing(mode);
			renderer.SetAntiAliasing(settings);
		}

		static ERenderScale ToRendererRenderScale(Rococo::MPlat::ERenderScaleInterop scale)
		{
			using namespace Rococo::MPlat;

			switch (scale)
			{
			case ERenderScaleInterop::Full:
				return ERenderScale::Full;
			case ERenderScaleInterop::Half:
				return ERenderScale::Half;
			default:
				// A value the script forged from an integer. Fall back to the renderer default rather than throw
				return RenderScaleSettings().scale;
			}
		}

		void SetRenderScale(Rococo::MPlat::ERenderScaleInterop scale) override
		{
			RenderScaleSettings settings = renderer.GetRenderScale();
			settings.scale = ToRendererRenderScale(scale);
			renderer.SetRenderScale(settings);
		}

		void SetSMAAQuality(float edgeThreshold, float localContrastFactor, int32 maxSearchSteps) override
		{
			AntiAliasingSettings settings = renderer.GetAntiAliasing();
			settings.smaaEdgeThreshold = edgeThreshold;
			settings.smaaLocalContrastFactor = localContrastFactor;
			settings.smaaMaxSearchSteps = maxSearchSteps;
			renderer.SetAntiAliasing(settings);
		}

		void SetFXAAQuality(float subpixel, float edgeThreshold, float edgeThresholdMin) override
		{
			AntiAliasingSettings settings = renderer.GetAntiAliasing();
			settings.fxaaSubpixel = subpixel;
			settings.fxaaEdgeThreshold = edgeThreshold;
			settings.fxaaEdgeThresholdMin = edgeThresholdMin;
			renderer.SetAntiAliasing(settings);
		}

		void SetShadowQuality(int32 mapSize, int32 filterRadius, float normalOffset) override
		{
			ShadowSettings settings = renderer.GetShadows();
			settings.mapSize = mapSize;
			settings.filterRadius = filterRadius;
			settings.normalOffset = normalOffset;
			renderer.SetShadows(settings);
		}

		void SetShadowBias(int32 depthBias, float slopeScaledBias, float depthBiasClamp) override
		{
			ShadowSettings settings = renderer.GetShadows();
			settings.depthBias = depthBias;
			settings.slopeScaledBias = slopeScaledBias;
			settings.depthBiasClamp = depthBiasClamp;
			renderer.SetShadows(settings);
		}

		void SetAmbientOcclusionQuality(float radius, float intensity, int32 sampleCount) override
		{
			AmbientOcclusionSettings settings = renderer.GetAmbientOcclusion();
			settings.radius = radius;
			settings.intensity = intensity;
			settings.sampleCount = sampleCount;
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