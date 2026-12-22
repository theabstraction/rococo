// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The entry point of rococo.animatrix, as Hyperverse's: the command line, then mplat runs the app.
// -null-renderer and -frames:N are mplat's, see rococo.mplat.startup.h. The animatrix's own:
//   -assets:<dir>       the cooked assets, such as D:\work\assets-cooked\, which stand in for the AssetFolder of the doll file (!textures/dolls/ for MarySue), from which her textures are read
//   -doll:<file>        the doll SEXML to use in place of the preset's: a ping path such as !animatrix/dolls/marysue.doll.sexml, or a name in content\animatrix\dolls\ such as marysue
//   -config:<file>      the preset to start with: a ping path such as !animatrix/sprint.sexml, or a name in content\animatrix\ such as sprint. Defaults to default.sexml
//   -speed:<m/s>        overrides the preset's Playback Speed, 0 to 6
//   -timescale:<x>      overrides the preset's Playback TimeScale, 0.05 to 2
//   -selftest           runs the self-tests on the third frame and reports to $(SolutionDir)log.<date>.txt and the debugger's output
#include <rococo.mplat.dynamic.inl>
#include <sexy.script.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "animatrix.h"
#include <rococo.apparel.rendering.h>

using namespace Rococo;
using namespace Rococo::Strings;

namespace
{
	float GetFloatArgument(cstr prefix, cstr commandLine, float defaultValue)
	{
		char text[64];
		CLI::GetCommandLineArgument(to_fstring(prefix), commandLine, text, sizeof text, "");
		if (*text == 0)
		{
			return defaultValue;
		}

		char* end = nullptr;
		double value = strtod(text, &end);
		if (end == text)
		{
			Throw(0, "%s%s is not a number", prefix, text);
		}

		return (float)value;
	}
}

int CALLBACK WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
	UNUSED(hPrevInstance);
	UNUSED(nCmdShow);

	WideFilePath wExePath;
	GetModuleFileNameW(hInstance, wExePath.buf, sizeof wExePath);

	IO::MakeContainerDirectory(wExePath.buf);
	OS::SetBreakPoints(OS::Flags::BreakFlag_All);

	Rococo::Script::SetDefaultNativeSourcePath(wExePath);

	static Animatrix::AnimatrixOptions options;

	try
	{
		char text[260];
		CLI::GetCommandLineArgument("-assets:"_fstring, lpCmdLine, text, sizeof text, "");
		options.assets = text;

		CLI::GetCommandLineArgument("-config:"_fstring, lpCmdLine, text, sizeof text, "");
		options.config = text;

		CLI::GetCommandLineArgument("-doll:"_fstring, lpCmdLine, text, sizeof text, "");
		options.doll = text;

		options.speed = GetFloatArgument("-speed:", lpCmdLine, -1.0f);
		options.timeScale = GetFloatArgument("-timescale:", lpCmdLine, -1.0f);
		options.isSelfTest = CLI::FindCommandLinePrefix(lpCmdLine, "-selftest"_fstring) != nullptr;
		options.isNullRenderer = strstr(lpCmdLine, "-null-renderer") != nullptr;
	}
	catch (IException& ex)
	{
		if (strstr(lpCmdLine, "-null-renderer") != nullptr)
		{
			fprintf(stderr, "rococo.animatrix: bad command line: %s\n", ex.Message());
		}
		else
		{
			MessageBoxA(nullptr, ex.Message(), "rococo.animatrix: bad command line", MB_ICONERROR);
		}
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}

	struct : IAppFactory
	{
		IApp* CreateApp(Platform& platform) override
		{
			return Animatrix::CreateAnimatrixApp(platform, options);
		}
	} factory;

	int result = LoadPlatformDll_AndRun(hInstance, factory, "Rococo Animatrix", Rococo::MPLAT_DLL, nullptr, nullptr);

	// The platform, and so its ECS, has gone: the doll dresser component table, which the ECS referenced, can be released
	Rococo::Apparel::ReleaseDollDresserComponents();
	return result;
}
