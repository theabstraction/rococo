// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.types.h>

namespace Rococo
{
	// Startup options a host gives mplat through M_Platorm_Dll_Win64_MainEx and M_Platorm_Dll_Win64_MainDirectEx, see rococo.mplat.dynamic.inl.
	// The command line overrides them: -null-renderer selects the null renderer and -frames:N sets the frame count whatever the fields say
	struct MPlatStartupOptions
	{
		// When true mplat renders with the null renderer of rococo.null.renderer.dll and its null main window, which is never shown, rather than with DX11.
		// It needs no GPU, display or compiled shaders. Errors that would show a message box are written to stderr. See rococo.null.renderer.h
		bool useNullRenderer = false;

		// With the null renderer, the frames presented before the null window posts WM_QUIT, so the frame loop ends through the normal shutdown path.
		// 0 or less leaves it unset, and then -frames:N on the command line or, failing that, NULL_RENDERER_DEFAULT_FRAMES is used
		int32 nullRendererFrames = 0;

		// With the null renderer, prints the counts of the draw calls and resource creations to stdout at exit, as -renderer-report does
		bool printNullRendererReport = false;
	};

	enum { NULL_RENDERER_DEFAULT_FRAMES = 1 };
}
