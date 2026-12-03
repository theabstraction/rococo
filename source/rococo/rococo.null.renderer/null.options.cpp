// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The command line options of the null renderer: -frames:N, -renderer-report and -renderer-log
#include "null.renderer.internal.h"
#include <rococo.strings.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics::NullRenderer;

namespace
{
	bool IsBlank(char c)
	{
		return c == ' ' || c == '\t' || c == '\r' || c == '\n';
	}

	// Finds the token that starts with the prefix. A token starts the command line or follows a blank. Returns a pointer to the text after the prefix, or null
	cstr FindToken(cstr commandLine, cstr prefix, bool isWholeToken)
	{
		size_t prefixLength = strlen(prefix);

		for (cstr p = commandLine; p && *p != 0; )
		{
			cstr match = strstr(p, prefix);
			if (match == nullptr)
			{
				return nullptr;
			}

			bool startsToken = match == commandLine || IsBlank(match[-1]) || match[-1] == '"';
			cstr after = match + prefixLength;
			bool endsToken = !isWholeToken || *after == 0 || IsBlank(*after) || *after == '"';

			if (startsToken && endsToken)
			{
				return after;
			}

			p = match + 1;
		}

		return nullptr;
	}

	enum { MAX_NULL_RENDERER_FRAMES = 100000000 };
}

namespace Rococo::Graphics::NullRenderer
{
	ROCOCO_NULL_RENDERER_API void ResolveNullRendererSpec(cstr commandLine, int32 apiFrames, bool apiPrintReport, int32 defaultFrames, NullRendererSpec& spec)
	{
		cstr text = commandLine ? commandLine : "";

		int32 frameCount = apiFrames > 0 ? apiFrames : defaultFrames;

		cstr framesArg = FindToken(text, "-frames:", false);
		if (framesArg)
		{
			int64 value = 0;
			int digits = 0;
			cstr p = framesArg;
			for (; *p >= '0' && *p <= '9'; p++, digits++)
			{
				value = value * 10 + (*p - '0');
				if (value > MAX_NULL_RENDERER_FRAMES)
				{
					Throw(0, "-frames: the frame count must not exceed %d", (int32)MAX_NULL_RENDERER_FRAMES);
				}
			}

			if (digits == 0 || value <= 0 || !(*p == 0 || IsBlank(*p) || *p == '"'))
			{
				Throw(0, "-frames: expected a positive decimal integer, such as -frames:10");
			}

			frameCount = (int32)value;
		}

		if (frameCount <= 0)
		{
			Throw(0, "%s: the frame count %d was not positive", __ROCOCO_FUNCTION__, frameCount);
		}

		spec.maxFrames = frameCount;
		spec.printReportOnExit = apiPrintReport || FindToken(text, "-renderer-report", true) != nullptr;
		spec.logResources = FindToken(text, "-renderer-log", true) != nullptr;
	}
}

extern "C" ROCOCO_NULL_RENDERER_API void Rococo_ResolveNullRendererSpec(const char* commandLine, Rococo::int32 apiFrames, bool apiPrintReport, Rococo::int32 defaultFrames, Rococo::Graphics::NullRenderer::NullRendererSpec& spec)
{
	ResolveNullRendererSpec(commandLine, apiFrames, apiPrintReport, defaultFrames, spec);
}
