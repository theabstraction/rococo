// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The IRenderer of the null renderer. RenderToBackBufferAndPresent calls the scene in the order of the DX11 G-buffer pipeline, and the frame limit posts WM_QUIT
#include <rococo.api.h>
#define WIN32_LEAN_AND_MEAN
#include <rococo.target.h>
#define NOMINMAX
#include <Windows.h>
#include "null.renderer.internal.h"
#include <rococo.functional.h>
#include <rococo.io.h>
#include <rococo.strings.h>
#include <rococo.time.h>
#include <rococo.os.h>
#include <rococo.visitors.h>
#include <rococo.subsystems.h>
#include <rococo.window.h>
#include <rococo.maths.h>
#include <RAL/RAL.h>
#include <vector>
#include <stdarg.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::NullRenderer;

namespace
{
	struct ResourceLog : IResourceLog
	{
		bool isEnabled = false;
		std::vector<HString> lines;
		uint64 dropped = 0;

		void Log(cstr format, ...) override
		{
			if (!isEnabled)
			{
				return;
			}

			if (lines.size() >= MAX_LOGGED_EVENTS)
			{
				dropped++;
				return;
			}

			char line[512];
			va_list args;
			va_start(args, format);
			SafeVFormat(line, sizeof(line), format, args);
			va_end(args);
			lines.push_back(HString(line));
		}
	};

	struct NullRendererImpl : INullRendererSupervisor, IRenderContext, IGui3D, IParticles, IGPUParticles, IMathsVenue, ISubsystem, INullRendererStats
	{
		IO::IInstallation& installation;
		NullRendererSpec spec;
		NullRendererCounters counters;
		ResourceLog resourceLog;
		NullRendererContext context;

		AutoFree<INullTextureManagerSupervisor> textures;
		AutoFree<INullMaterialsSupervisor> materials;
		AutoFree<INullShadersSupervisor> shaders;
		AutoFree<INullMeshesSupervisor> meshes;
		AutoFree<INullGuiSupervisor> gui;
		AutoFree<IRenderTargetSnapshotsSupervisor> snapshots;

		Windows::IWindow* window = nullptr;
		Vec2i screenSpan{ 1, 1 };
		bool isFullscreen = false;
		bool isCursorVisible = true;
		bool isMouseCaptured = false;
		bool hasPostedQuit = false;
		ScreenMode fullscreenMode{ 0,0 };
		ID_CUBE_TEXTURE environmentMap;
		Time::ticks lastTick = 0;

		AmbientOcclusionSettings ambientOcclusion;
		PostProcessSettings postProcessing;
		LightingSettings lighting;
		FogSettings fog;
		AntiAliasingSettings antiAliasing;
		RenderScaleSettings renderScale;
		ShadowSettings shadows;
		ReflectionCubeSettings reflectionCube;
		FluidSettings fluid;
		IReflectionSource* reflectionSource = nullptr;
		GPUParticleSettings gpuParticleSettings;
		IGPUParticleEmitterSource* emitterSource = nullptr;
		bool isEmitterSlotUsed[Maths::Particles::MAX_EMITTERS] = { false };

		NullRendererImpl(IO::IInstallation& _installation, const NullRendererSpec& _spec) :
			installation(_installation), spec(_spec), context{ _installation, counters, resourceLog }
		{
			memset(&counters, 0, sizeof(counters));
			resourceLog.isEnabled = spec.logResources;

			textures = CreateNullTextureManager(context);
			materials = CreateNullMaterials(context);
			shaders = CreateNullShaders(context);
			meshes = CreateNullMeshes(context);
			gui = CreateNullGui(context, *this, *textures, *materials);
			snapshots = CreateNullSnapshots(context, *textures);
		}

		void Free() override
		{
			delete this;
		}

		void AttachWindow(Windows::IWindow& newWindow, Vec2i newScreenSpan) override
		{
			window = &newWindow;
			screenSpan = { max(newScreenSpan.x, 1), max(newScreenSpan.y, 1) };
		}

		void DetachWindow() override
		{
			window = nullptr;
		}

		INullRendererStats& Stats() override
		{
			return *this;
		}

		// INullRendererStats

		const NullRendererCounters& Counters() const override
		{
			return counters;
		}

		void BuildReport(StringBuilder& sb) const override
		{
			sb << "NullRenderer report\n";
			sb.AppendFormat("  frames presented:         %llu\n", counters.framesPresented);
			sb.AppendFormat("  gui renders / resizes:    %llu / %llu\n", counters.guiRenders, counters.guiResizes);
			sb.AppendFormat("  gui triangles:            %llu (custom meshes %llu)\n", counters.guiTriangles, counters.guiCustomMeshes);
			sb.AppendFormat("  text renders / spans:     %llu / %llu\n", counters.textRenders, counters.textSpanEvaluations);
			sb.AppendFormat("  HQ text renders / spans:  %llu / %llu\n", counters.hqTextRenders, counters.hqTextSpanEvaluations);
			sb.AppendFormat("  object / shadow passes:   %llu / %llu\n", counters.objectPasses, counters.shadowPasses);
			sb.AppendFormat("  draw calls (instances):   %llu (%llu)\n", counters.drawCalls, counters.drawInstances);
			sb.AppendFormat("  bone palettes:            %llu\n", counters.bonePalettes);
			sb.AppendFormat("  3D gui triangles:         %llu\n", counters.gui3DTriangles);
			sb.AppendFormat("  lights (last frame):      %llu\n", counters.lightsLastFrame);
			sb.AppendFormat("  meshes created/updated/deleted/live: %llu/%llu/%llu/%llu\n", counters.meshesCreated, counters.meshesUpdated, counters.meshesDeleted, counters.meshesLive);
			sb.AppendFormat("  textures created:         %llu\n", counters.texturesCreated);
			sb.AppendFormat("  shaders created / binds:  %llu / %llu\n", counters.shadersCreated, counters.shaderBinds);
			sb.AppendFormat("  material files / defined: %llu / %llu\n", counters.materialFilesLoaded, counters.materialsDefined);
			sb.AppendFormat("  sprites added / builds:   %llu / %llu\n", counters.spritesAdded, counters.spriteBuilds);
			sb.AppendFormat("  OS fonts created:         %llu\n", counters.osFontsCreated);
			sb.AppendFormat("  fog / plasma particles:   %llu / %llu (draws %llu)\n", counters.fogParticles, counters.plasmaParticles, counters.particleDraws);
			sb.AppendFormat("  GPU emitter updates/sets: %llu / %llu (force fields %llu, kill alls %llu)\n", counters.gpuEmitterUpdates, counters.gpuEmittersSet, counters.gpuForceFieldsSet, counters.gpuKillAlls);
			sb.AppendFormat("  settings changes:         %llu\n", counters.settingsChanges);
			sb.AppendFormat("  screen span:              %d x %d\n", screenSpan.x, screenSpan.y);
			sb.AppendFormat("  render scale:             %s (3D targets %d x %d)\n", renderScale.scale == ERenderScale::Half ? "half" : "full", Maths::RenderScale::GetSceneSpan(screenSpan, renderScale.scale).x, Maths::RenderScale::GetSceneSpan(screenSpan, renderScale.scale).y);
			sb.AppendFormat("  settings: AO mode %d, bloom %s, exposure %g, AA mode %d, shadow map %d, fog %s, max lights %d, particle capacity %d\n",
				(int32)ambientOcclusion.mode, postProcessing.isBloomEnabled ? "on" : "off", (double)postProcessing.exposure, (int32)antiAliasing.mode,
				shadows.mapSize, fog.isEnabled ? "on" : "off", lighting.maxLights, gpuParticleSettings.capacity);

			if (spec.logResources)
			{
				sb.AppendFormat("  resource log (%llu lines, %llu dropped):\n", (uint64)resourceLog.lines.size(), resourceLog.dropped);
				for (auto& line : resourceLog.lines)
				{
					sb << "    " << line << "\n";
				}
			}
		}

		// IRendererMetrics

		void GetGuiMetrics(GuiMetrics& metrics) const override
		{
			metrics.cursorPosition = Vec2i{ -1, -1 };

			if (window)
			{
				POINT p;
				if (GetCursorPos(&p) && ScreenToClient(*window, &p))
				{
					metrics.cursorPosition = Vec2i{ p.x, p.y };
				}
			}

			metrics.screenSpan = screenSpan;
			metrics.frameIndex = (int64)counters.framesPresented;
		}

		// IRenderer

		IGuiResources& GuiResources() override { return gui->GuiResources(); }
		IMaterials& Materials() override { return *materials; }
		ITextureManager& Textures() override { return *textures; }
		IMeshes& Meshes() override { return *meshes; }
		IShaders& Shaders() override { return *shaders; }
		IParticles& Particles() override { return *this; }
		IGPUParticles& GPUParticles() override { return *this; }
		IGPUClothSolver* GPUClothSolver() override { return nullptr; }

		size_t EnumerateScreenModes(Rococo::Function<void(const ScreenMode&)> onMode) override
		{
			// The null display has one mode, the null screen span
			onMode(ScreenMode{ screenSpan.x, screenSpan.y });
			return 1;
		}

		void ExpandViewportToEntireSpan(Vec2i) override {}

		void CaptureMouse(bool enable) override
		{
			isMouseCaptured = enable;
		}

		ID_TEXTURE GetWindowDepthBufferId() const override
		{
			return ID_TEXTURE::Invalid();
		}

		IO::IInstallation& Installation() override
		{
			return installation;
		}

		float NextDt()
		{
			// As the DX11 GPU particle system: the real time since the last frame, at most 0.1 seconds
			Time::ticks now = Time::TickCount();
			float dt = lastTick == 0 ? 0.0f : (float)((now - lastTick) / (double)Time::TickHz());
			lastTick = now;
			if (dt > 0.1f) dt = 0.1f;
			if (dt < 0) dt = 0;
			return dt;
		}

		static bool HasShadowCaster(const Lights& lights)
		{
			if (lights.count == 0 || lights.lightArray == nullptr)
			{
				return false;
			}

			if (lights.descs == nullptr)
			{
				return true;
			}

			for (uint32 i = 0; i < lights.count; i++)
			{
				if (lights.descs[i].isEnabled && lights.descs[i].castsShadows)
				{
					return true;
				}
			}

			return false;
		}

		void RenderToBackBufferAndPresent(IScene& scene) override
		{
			float dt = NextDt();

			if (emitterSource && gpuParticleSettings.isEnabled)
			{
				counters.gpuEmitterUpdates++;
				emitterSource->UpdateEmitters(dt, *this);
			}

			Matrix4x4 worldToScreen, worldToCamera, cameraToScreen;
			Vec4 eye, viewDir;
			scene.GetCamera(worldToScreen, worldToCamera, cameraToScreen, eye, viewDir);

			Lights lights = scene.GetLights();
			counters.lightsLastFrame = lights.lightArray ? lights.count : 0;

			if (HasShadowCaster(lights))
			{
				DepthRenderData drd;
				memset(&drd, 0, sizeof(drd));
				drd.world = worldToCamera;
				drd.worldToScreen = lights.lightArray[0].worldToShadowBuffer;
				drd.eye = lights.lightArray[0].position;
				drd.direction = lights.lightArray[0].direction;
				drd.right = lights.lightArray[0].right;
				drd.up = lights.lightArray[0].up;
				drd.nearPlane = lights.lightArray[0].nearPlane;
				drd.farPlane = lights.lightArray[0].farPlane;
				drd.fov = lights.lightArray[0].fov;
				drd.time = lights.lightArray[0].time;

				counters.shadowPasses += 2;
				scene.RenderShadowPass(drd, *this, EShadowCasterFilter::SkinnedCastersOnly);
				scene.RenderShadowPass(drd, *this, EShadowCasterFilter::UnskinnedCastersOnly);
			}

			RGBA clearColour = scene.GetClearColour();
			UNUSED(clearColour);

			ID_CUBE_TEXTURE sceneEnvironment = scene.GetEnvironmentMap();
			ID_CUBE_TEXTURE skybox = scene.GetSkyboxCubeId();
			UNUSED(sceneEnvironment);
			UNUSED(skybox);

			counters.objectPasses += 2;
			scene.RenderObjects(*this, EShadowCasterFilter::UnskinnedCastersOnly);
			scene.RenderObjects(*this, EShadowCasterFilter::SkinnedCastersOnly);

			GuiMetrics metrics;
			GetGuiMetrics(metrics);
			gui->RenderGui(scene, metrics);

			counters.framesPresented++;

			if (spec.maxFrames > 0 && counters.framesPresented >= (uint64)spec.maxFrames && !hasPostedQuit)
			{
				// The host's message loop sees WM_QUIT and ends the frame loop through its normal shutdown path
				hasPostedQuit = true;
				PostQuitMessage(0);
			}
		}

		void SetAmbientOcclusion(const AmbientOcclusionSettings& settings) override { ambientOcclusion = settings; counters.settingsChanges++; }
		AmbientOcclusionSettings GetAmbientOcclusion() override { return ambientOcclusion; }
		void SetPostProcessing(const PostProcessSettings& settings) override { postProcessing = settings; counters.settingsChanges++; }
		PostProcessSettings GetPostProcessing() override { return postProcessing; }
		void SetLighting(const LightingSettings& settings) override { lighting = settings; counters.settingsChanges++; }
		LightingSettings GetLighting() override { return lighting; }
		void SetFog(const FogSettings& settings) override { fog = settings; counters.settingsChanges++; }
		FogSettings GetFog() override { return fog; }
		void SetAntiAliasing(const AntiAliasingSettings& settings) override { antiAliasing = settings; counters.settingsChanges++; }
		AntiAliasingSettings GetAntiAliasing() override { return antiAliasing; }

		void SetRenderScale(const RenderScaleSettings& settings) override
		{
			renderScale.scale = Maths::RenderScale::GetValidScale(settings.scale);
			counters.settingsChanges++;
			resourceLog.Log("render scale: %s, 3D targets %d x %d of the %d x %d output", renderScale.scale == ERenderScale::Half ? "half" : "full",
				Maths::RenderScale::GetSceneSpan(screenSpan, renderScale.scale).x, Maths::RenderScale::GetSceneSpan(screenSpan, renderScale.scale).y, screenSpan.x, screenSpan.y);
		}

		RenderScaleSettings GetRenderScale() override { return renderScale; }
		void SetShadows(const ShadowSettings& settings) override { shadows = settings; counters.settingsChanges++; }
		ShadowSettings GetShadows() override { return shadows; }

		void SetReflectionCube(const ReflectionCubeSettings& settings) override
		{
			reflectionCube = settings;
			Maths::ReflectionCube::ClampSettings(IN OUT reflectionCube);
			counters.settingsChanges++;
			resourceLog.Log("reflection cube %s: %d x %d faces%s, %d face(s) every %d frame(s), planes %g to %g", reflectionCube.isEnabled ? "on" : "off", reflectionCube.faceSpan, reflectionCube.faceSpan, reflectionCube.isMipChainEnabled ? " with mips" : "",
				reflectionCube.facesPerFrame, reflectionCube.framesPerUpdate, reflectionCube.nearPlane, reflectionCube.farPlane);
		}

		ReflectionCubeSettings GetReflectionCube() override { return reflectionCube; }

		void SetFluid(const FluidSettings& settings) override
		{
			fluid = settings;
			Maths::Fluid::ClampSettings(IN OUT fluid);
			counters.settingsChanges++;
			resourceLog.Log("fluid: ripples %g per metre, detail %g, %g m/s at %g degrees, strength %g, fresnel power %g F0 %g, absorption %g per metre, refraction %g, gloss %g",
				fluid.rippleScale, fluid.rippleDetail, fluid.rippleSpeed, fluid.rippleDirectionDegrees, fluid.rippleStrength, fluid.fresnelPower, fluid.fresnelF0, fluid.absorption, fluid.refraction, fluid.gloss);
			resourceLog.Log("fluid: %s, reflection mip %g, refraction offset %g at most %g, specular power %g strength %g",
				fluid.isForwardPassEnabled ? "forward pass" : "G-buffer", fluid.reflectionRoughness, fluid.refractionOffset, fluid.maxRefractionOffset, fluid.specularPower, fluid.specularStrength);
		}

		FluidSettings GetFluid() override { return fluid; }

		void SetReflectionSource(IReflectionSource* source) override
		{
			if (source != reflectionSource)
			{
				resourceLog.Log("reflection source %s", source ? "set" : "cleared");
			}

			reflectionSource = source;
		}

		void SetCursorVisibility(bool isVisible) override
		{
			isCursorVisible = isVisible;
		}

		void SetEnvironmentMap(ID_CUBE_TEXTURE envId) override
		{
			environmentMap = envId;
		}

		void SetFullscreenMode(const ScreenMode& mode) override
		{
			fullscreenMode = mode;
			isFullscreen = true;
		}

		void SetSampler(uint32 index, Samplers::Filter, Samplers::AddressMode, Samplers::AddressMode, Samplers::AddressMode, const RGBA&) override
		{
			if (index >= 16)
			{
				Throw(0, "%s: sampler index %u was not less than 16", __ROCOCO_FUNCTION__, index);
			}
		}

		void SetSpecialAmbientShader(ID_SYS_MESH id, cstr, cstr, bool) override
		{
			auto& buffer = meshes->GetBuffer(id);
			UNUSED(buffer);
		}

		void SetSpecialSpotlightShader(ID_SYS_MESH id, cstr, cstr, bool) override
		{
			auto& buffer = meshes->GetBuffer(id);
			UNUSED(buffer);
		}

		void ShowWindowVenue(IMathsVisitor& visitor) override
		{
			visitor.ShowString("Renderer", "Null");
			visitor.ShowString("IsFullScreen", isFullscreen ? "TRUE" : "FALSE");
			visitor.ShowString("Screen span", "%d x %d", screenSpan.x, screenSpan.y);
		}

		void ShowBorderlessFullscreenWindow() override { isFullscreen = true; }
		void ShowBorderedFullscreenWindow() override { isFullscreen = true; }
		void SwitchToWindowMode() override { isFullscreen = false; }

		struct TextureVenue : IMathsVenue
		{
			NullRendererImpl* This = nullptr;

			void ShowVenue(IMathsVisitor& visitor) override
			{
				This->textures->ShowTextureVenue(visitor);
			}
		} textureVenue;

		IMathsVenue* TextureVenue() override
		{
			textureVenue.This = this;
			return &textureVenue;
		}

		Windows::IWindow& CurrentWindow() override
		{
			return window ? *window : Windows::NoParent();
		}

		IMathsVenue* Venue() override
		{
			return this;
		}

		void ShowVenue(IMathsVisitor& visitor) override
		{
			visitor.ShowString("Renderer", "Null");
			visitor.ShowDecimal("Frames presented", counters.framesPresented);
			visitor.ShowDecimal("Draw calls", counters.drawCalls);
			visitor.ShowDecimal("Live meshes", counters.meshesLive);
			visitor.ShowDecimal("Textures created", counters.texturesCreated);
		}

		IRenderTargetSnapshots& Snapshots() override
		{
			return *snapshots;
		}

		bool IsFullscreen() override { return isFullscreen; }
		void SwitchToFullscreen() override { isFullscreen = true; }

		void RegisterSubsystem(ISubsystemMonitor& monitor, ID_SUBSYSTEM platformId) override
		{
			auto rendererId = monitor.Register(*this, platformId);
			UNUSED(rendererId);
		}

		// ISubsystem

		cstr SubsystemName() const override
		{
			return "NullRenderer";
		}

		Reflection::IReflectionTarget* ReflectionTarget() override
		{
			return nullptr;
		}

		// IRenderContext

		IGui3D& Gui3D() override
		{
			return *this;
		}

		void Draw(ID_SYS_MESH id, const ObjectInstance* instances, uint32 nInstances) override
		{
			// As DX11, an unknown mesh throws
			auto& buffer = meshes->GetBuffer(id);
			UNUSED(buffer);
			UNUSED(instances);
			counters.drawCalls++;
			counters.drawInstances += nInstances;
		}

		IRenderer& Renderer() override
		{
			return *this;
		}

		void SetBonePalette(const Matrix4x4* matrices, uint32 count) override
		{
			if (count > BoneMatrices::BONE_MATRIX_CAPACITY)
			{
				Throw(0, "%s: %u bones exceeds the capacity of %u", __ROCOCO_FUNCTION__, count, (uint32)BoneMatrices::BONE_MATRIX_CAPACITY);
			}

			if (count > 0 && matrices == nullptr)
			{
				Throw(0, "%s: null matrices", __ROCOCO_FUNCTION__);
			}

			counters.bonePalettes++;
		}

		// IGui3D

		void Add3DGuiTriangles(const VertexTriangle* first, const VertexTriangle* last) override
		{
			if (first && last && last > first)
			{
				counters.gui3DTriangles += (uint64)(last - first);
			}
		}

		void Clear3DGuiTriangles() override {}

		// IParticles

		void AddFog(const ParticleVertex&) override { counters.fogParticles++; }
		void AddPlasma(const ParticleVertex&) override { counters.plasmaParticles++; }
		void ClearPlasma() override {}
		void ClearFog() override {}

		// IGPUParticles

		void SetSettings(const GPUParticleSettings& settings) override
		{
			gpuParticleSettings = settings;
			counters.settingsChanges++;
		}

		GPUParticleSettings GetSettings() const override
		{
			return gpuParticleSettings;
		}

		void SetEmitter(uint32 slot, const GPUParticleEmitter& emitter) override
		{
			UNUSED(emitter);

			if (slot >= Maths::Particles::MAX_EMITTERS)
			{
				Throw(0, "%s: slot %u was not less than %u", __ROCOCO_FUNCTION__, slot, (uint32)Maths::Particles::MAX_EMITTERS);
			}

			isEmitterSlotUsed[slot] = true;
			counters.gpuEmittersSet++;
		}

		void ClearEmitter(uint32 slot) override
		{
			if (slot < Maths::Particles::MAX_EMITTERS)
			{
				isEmitterSlotUsed[slot] = false;
			}
		}

		void SetForceField(uint32 index, const Maths::Particles::ForceField& field) override
		{
			UNUSED(field);

			if (index >= Maths::Particles::MAX_FORCE_FIELDS)
			{
				Throw(0, "%s: index %u was not less than %u", __ROCOCO_FUNCTION__, index, (uint32)Maths::Particles::MAX_FORCE_FIELDS);
			}

			counters.gpuForceFieldsSet++;
		}

		void KillAll() override
		{
			counters.gpuKillAlls++;
		}

		void SetEmitterSource(IGPUParticleEmitterSource* source) override
		{
			emitterSource = source;
		}
	};
}

namespace Rococo::Graphics::NullRenderer
{
	INullRendererSupervisor* CreateNullRenderer(IO::IInstallation& installation, const NullRendererSpec& spec)
	{
		return new NullRendererImpl(installation, spec);
	}
}
