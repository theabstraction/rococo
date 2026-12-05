// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#ifndef ROCOCO_NULL_RENDERER_API
# define ROCOCO_NULL_RENDERER_API ROCOCO_API_EXPORT
#endif

#include <rococo.types.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.renderer.snapshots.h>
#include <rococo.null.renderer.h>

namespace Rococo::Graphics::NullRenderer
{
	// Keeps the lines of the resource log, when NullRendererSpec::logResources is set
	ROCOCO_INTERFACE IResourceLog
	{
		virtual void Log(_Printf_format_string_ cstr format, ...) = 0;
	};

	// What the parts of the null renderer share
	struct NullRendererContext
	{
		IO::IInstallation& installation;
		NullRendererCounters& counters;
		IResourceLog& log;
	};

	ROCOCO_INTERFACE INullTextureManagerSupervisor : ITextureManager
	{
		[[nodiscard]] virtual size_t TextureCount() const = 0;

		// Records a volatile bitmap made from pixels, as the DX11 renderer makes the images of snapshots, and returns it. The same name gives the same bitmap
		[[nodiscard]] virtual ID_VOLATILE_BITMAP SetVolatileBitmapPixels(cstr name, Vec2i span) = 0;
	};

	INullTextureManagerSupervisor* CreateNullTextureManager(NullRendererContext& context);

	ROCOCO_INTERFACE IRenderTargetSnapshotsSupervisor : IRenderTargetSnapshots
	{
		virtual void Free() = 0;
	};

	// The span of the test pattern targets of the null renderer's snapshots
	constexpr Vec2i TEST_PATTERN_SPAN{ 96, 54 };

	// The snapshots of the null renderer, of test pattern targets. See null.snapshots.cpp
	IRenderTargetSnapshotsSupervisor* CreateNullSnapshots(NullRendererContext& context, INullTextureManagerSupervisor& textures);

	ROCOCO_INTERFACE INullMaterialsSupervisor : IMaterials
	{
		virtual void Free() = 0;
	};

	INullMaterialsSupervisor* CreateNullMaterials(NullRendererContext& context);

	ROCOCO_INTERFACE INullShadersSupervisor : IShaders
	{
		[[nodiscard]] virtual bool IsShader(ID_VERTEX_SHADER id) const = 0;
		virtual void Free() = 0;
	};

	INullShadersSupervisor* CreateNullShaders(NullRendererContext& context);

	ROCOCO_INTERFACE INullMeshesSupervisor : IMeshes
	{
		[[nodiscard]] virtual bool IsMesh(ID_SYS_MESH id) const = 0;
		virtual void Free() = 0;
	};

	INullMeshesSupervisor* CreateNullMeshes(NullRendererContext& context);

	// The GUI render context, the GUI resources (fonts, sprites, cursor) and the HQ fonts of the null renderer
	ROCOCO_INTERFACE INullGuiSupervisor : IGuiRenderContext
	{
		[[nodiscard]] virtual IGuiResources& GuiResources() = 0;

		// Calls scene.OnGuiResize when the span changes, then scene.RenderGui, as the DX11 GUI does
		virtual void RenderGui(IScene2D& scene, const GuiMetrics& metrics) = 0;
		virtual void Free() = 0;
	};

	INullGuiSupervisor* CreateNullGui(NullRendererContext& context, IRendererMetrics& metrics, ITextureManager& textures, IMaterials& materials);

	ROCOCO_INTERFACE INullRendererSupervisor : IRenderer
	{
		// The window the renderer reports as its current window, and the span it reports as the screen span
		virtual void AttachWindow(Windows::IWindow& window, Vec2i screenSpan) = 0;
		virtual void DetachWindow() = 0;
		[[nodiscard]] virtual INullRendererStats& Stats() = 0;
		virtual void Free() = 0;
	};

	INullRendererSupervisor* CreateNullRenderer(IO::IInstallation& installation, const NullRendererSpec& spec);
}
