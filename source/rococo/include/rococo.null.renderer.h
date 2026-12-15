// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// The null renderer implements the renderer interfaces of rococo.renderer.h without a GPU. It creates no DX11 device, loads no shaders and draws nothing.
// Resources get valid ids and keep their names and spans, queries such as GetGuiMetrics return the null screen span, and RenderToBackBufferAndPresent
// calls the scene as the DX11 pipeline does: the GPU particle emitter source, the camera, the lights, the shadow and object passes and the GUI.
// Every call is counted, so tests and headless runs can check what the engine asked the renderer to do.
// The main window it makes is a null window: a Win32 window that is never shown. After NullRendererSpec::maxFrames presents it posts WM_QUIT,
// so the host's frame loop ends through its normal shutdown path.
// mplat selects it with -null-renderer on the command line, or with MPlatStartupOptions (see rococo.mplat.startup.h)

#include <rococo.types.h>

#ifndef ROCOCO_NULL_RENDERER_API
# define ROCOCO_NULL_RENDERER_API ROCOCO_API_IMPORT
#endif

namespace Rococo
{
	struct IGraphicsWindowFactory;
	struct IGraphicsLogger;
	struct FactorySpec;
}

namespace Rococo::IO
{
	struct IInstallation;
}

namespace Rococo::Strings
{
	struct StringBuilder;
}

namespace Rococo::Graphics::NullRenderer
{
	struct NullRendererSpec
	{
		// The span the renderer reports for the screen. If either component is not positive the span of the WindowSpec given to CreateGraphicsWindow is used
		Vec2i screenSpan{ 0, 0 };

		// After this many calls to RenderToBackBufferAndPresent the renderer posts WM_QUIT to the thread that presented. 0 or less never posts it
		int32 maxFrames = 1;

		// When true the factory prints the report of BuildReport to stdout when it is freed
		bool printReportOnExit = false;

		// When true every resource creation is also logged in the report, one line each. At most MAX_LOGGED_EVENTS are kept
		bool logResources = false;
	};

	enum { MAX_LOGGED_EVENTS = 4096 };

	// Counts of the calls made to the null renderer. All of them start at zero
	struct NullRendererCounters
	{
		uint64 framesPresented;
		uint64 guiRenders;				// IScene2D::RenderGui calls made by RenderToBackBufferAndPresent
		uint64 guiResizes;				// IScene2D::OnGuiResize calls
		uint64 guiTriangles;			// Triangles given to the GUI render context, glyphs and HQ text included
		uint64 guiCustomMeshes;			// IGuiRenderContext::DrawCustomTexturedMesh calls
		uint64 textRenders;				// IGuiRenderContext::RenderText calls
		uint64 textSpanEvaluations;		// IGuiRenderContext::EvalSpan calls
		uint64 hqTextRenders;			// IGuiRenderContext::RenderHQText calls in RENDER mode
		uint64 hqTextSpanEvaluations;	// IGuiRenderContext::RenderHQText calls in EVALUATE_SPAN_ONLY mode and IHQFontResource::EvalSpan calls
		uint64 objectPasses;			// IScene::RenderObjects calls
		uint64 shadowPasses;			// IScene::RenderShadowPass calls
		uint64 drawCalls;				// IRenderContext::Draw calls
		uint64 drawInstances;			// Sum of the instance counts given to IRenderContext::Draw
		uint64 bonePalettes;			// IRenderContext::SetBonePalette calls
		uint64 gui3DTriangles;			// Triangles given to IGui3D
		uint64 lightsLastFrame;			// The light count of the last IScene::GetLights
		uint64 meshesCreated;
		uint64 meshesUpdated;
		uint64 meshesDeleted;
		uint64 meshesLive;
		uint64 texturesCreated;			// Every texture: loaded, render and depth targets, volatile bitmaps, texture arrays and cube textures
		uint64 shadersCreated;			// Vertex, pixel and geometry shaders, by distinct ping path
		uint64 shaderBinds;				// IShaders::UseShaders and UseGeometryShader calls
		uint64 materialFilesLoaded;
		uint64 materialsDefined;
		uint64 spritesAdded;			// IBitmapArrayBuilder::AddBitmap calls
		uint64 spriteBuilds;			// IBitmapArrayBuilder::BuildBitmaps calls
		uint64 osFontsCreated;
		uint64 fogParticles;
		uint64 plasmaParticles;
		uint64 particleDraws;			// IParticlesSupervisor::DrawParticles calls
		uint64 gpuEmitterUpdates;		// IGPUParticleEmitterSource::UpdateEmitters calls
		uint64 gpuEmittersSet;			// IGPUParticles::SetEmitter calls
		uint64 gpuForceFieldsSet;
		uint64 gpuKillAlls;
		uint64 settingsChanges;			// Set calls of the post processing, lighting, fog, anti-aliasing, shadows, ambient occlusion and GPU particle settings
	};

	ROCOCO_INTERFACE INullRendererStats
	{
		[[nodiscard]] virtual const NullRendererCounters& Counters() const = 0;

		// Appends the counters, the last settings and, if NullRendererSpec::logResources, the resource log
		virtual void BuildReport(Strings::StringBuilder& sb) const = 0;
	};

	ROCOCO_INTERFACE INullGraphicsWindowFactory
	{
		// The factory as mplat sees it. Free it through this, or through Free below
		[[nodiscard]] virtual IGraphicsWindowFactory& Factory() = 0;
		[[nodiscard]] virtual INullRendererStats& Stats() = 0;
		virtual void Free() = 0;
	};

	ROCOCO_NULL_RENDERER_API INullGraphicsWindowFactory* CreateNullGraphicsWindowFactory(IO::IInstallation& installation, IGraphicsLogger& logger, const FactorySpec& spec, const NullRendererSpec& nullSpec);
}

// The C entry point that mplat finds with GetProcAddress, so that mplat only loads rococo.null.renderer.dll when the null renderer is selected.
// The returned factory frees the INullGraphicsWindowFactory when it is freed
extern "C" ROCOCO_NULL_RENDERER_API Rococo::IGraphicsWindowFactory* Rococo_CreateNullGraphicsWindowFactory(Rococo::IO::IInstallation& installation, Rococo::IGraphicsLogger& logger, const Rococo::FactorySpec& spec, const Rococo::Graphics::NullRenderer::NullRendererSpec& nullSpec);

namespace Rococo::Graphics::NullRenderer
{
	typedef Rococo::IGraphicsWindowFactory* (*FN_Rococo_CreateNullGraphicsWindowFactory)(Rococo::IO::IInstallation& installation, Rococo::IGraphicsLogger& logger, const Rococo::FactorySpec& spec, const NullRendererSpec& nullSpec);
	constexpr const char* const NULL_RENDERER_DLL = "rococo.null.renderer.dll";
	constexpr const char* const NULL_RENDERER_FACTORY_FUNCTION = "Rococo_CreateNullGraphicsWindowFactory";
}

namespace Rococo::Graphics::NullRenderer
{
	// Fills the frame count and the report flags of the spec from the command line and the startup API, the command line taking precedence:
	// -frames:N sets maxFrames, a positive decimal integer, otherwise apiFrames does if positive, otherwise defaultFrames does. -renderer-report sets printReportOnExit, as does apiPrintReport, and -renderer-log sets logResources.
	// Options are matched as whole command line tokens. Throws if -frames: is not followed by a positive integer
	ROCOCO_NULL_RENDERER_API void ResolveNullRendererSpec(cstr commandLine, int32 apiFrames, bool apiPrintReport, int32 defaultFrames, NullRendererSpec& spec);
}

extern "C" ROCOCO_NULL_RENDERER_API void Rococo_ResolveNullRendererSpec(const char* commandLine, Rococo::int32 apiFrames, bool apiPrintReport, Rococo::int32 defaultFrames, Rococo::Graphics::NullRenderer::NullRendererSpec& spec);

namespace Rococo::Graphics::NullRenderer
{
	typedef void (*FN_Rococo_ResolveNullRendererSpec)(const char* commandLine, Rococo::int32 apiFrames, bool apiPrintReport, Rococo::int32 defaultFrames, NullRendererSpec& spec);
	constexpr const char* const NULL_RENDERER_RESOLVE_FUNCTION = "Rococo_ResolveNullRendererSpec";
}
