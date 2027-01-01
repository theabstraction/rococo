// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The entry point of rococo.animatrix, as Hyperverse's: the command line, then mplat runs the app.
// -null-renderer and -frames:N are mplat's, see rococo.mplat.startup.h. The animatrix's own:
//   -assets:<dir>       the cooked assets, such as D:\work\assets-cooked\, which stand in for the AssetFolder of the doll file (!textures/dolls/ for MarySue), from which her textures are read
//   -doll:<file>        the doll SEXML to use in place of the preset's: a ping path such as !animatrix/dolls/marysue.doll.sexml, or a name in content\animatrix\dolls\ such as marysue
//   -config:<file>      the preset to start with: a ping path such as !animatrix/sprint.sexml, or a name in content\animatrix\ such as sprint. Defaults to default.sexml
//   -speed:<m/s>        overrides the preset's Playback Speed, 0 to 6
//   -timescale:<x>      overrides the preset's Playback TimeScale, 0.05 to 2
//   -selftest           runs the self-tests on the third frame and reports to $(SolutionDir)log.<date>.txt and the debugger's output
//   -no-hlsl-compile    does not run dx11.hlsl.compiler.exe, from the folder of this exe, before the platform is created. Without it, the compiler
//                       compiles the shaders whose compiled output is missing or out of date, and its output goes to the debugger's output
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
	void LogStartup(cstr text)
	{
		OutputDebugStringA(text);
	}

	// Runs dx11.hlsl.compiler.exe, which sits beside this exe, and waits for it, so that shaders edited or added since the last run
	// are compiled before MPLAT loads them. The compiler reads its folders from the user SEXML monitor.shader, as when run by hand,
	// and without -force it compiles only what is out of date. A failure is logged and startup goes on, so that a shader error can be fixed while the app runs
	void CompileShadersBeforePlatform(crwstr wExePath)
	{
		WideFilePath wCompilerPath;
		Format(wCompilerPath, L"%ls", wExePath);

		wchar_t* lastSlash = wCompilerPath.buf;
		for (wchar_t* c = wCompilerPath.buf; *c; ++c)
		{
			if (*c == L'\\' || *c == L'/')
			{
				lastSlash = c + 1;
			}
		}

		if (SafeFormat(lastSlash, WideFilePath::CAPACITY - (lastSlash - wCompilerPath.buf), L"dx11.hlsl.compiler.exe") < 0)
		{
			LogStartup("rococo.animatrix: the path of dx11.hlsl.compiler.exe is too long. Shaders were not compiled\n");
			return;
		}

		if (!IO::IsFileExistant(wCompilerPath))
		{
			char message[512];
			SafeFormat(message, "rococo.animatrix: %ls was not found, so shaders were not compiled. Build dx11.hlsl.compiler, or start with -no-hlsl-compile to skip this step\n", wCompilerPath.buf);
			LogStartup(message);
			return;
		}

		// The compiler's output is caught in a pipe and passed to the debugger's output
		SECURITY_ATTRIBUTES inheritable = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		HANDLE hRead = nullptr;
		HANDLE hWrite = nullptr;
		if (!CreatePipe(&hRead, &hWrite, &inheritable, 0))
		{
			LogStartup("rococo.animatrix: could not create a pipe for dx11.hlsl.compiler. Shaders were not compiled\n");
			return;
		}
		SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

		// -A stops the compiler waiting for console input
		wchar_t commandLine[WideFilePath::CAPACITY + 16];
		SafeFormat(commandLine, L"\"%ls\" -A", wCompilerPath.buf);

		STARTUPINFOW startup = { 0 };
		startup.cb = sizeof startup;
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdOutput = hWrite;
		startup.hStdError = hWrite;
		startup.hStdInput = nullptr;
		startup.dwFlags |= STARTF_USESHOWWINDOW;
		startup.wShowWindow = SW_HIDE; // The compiler is a console program: keep its window hidden

		PROCESS_INFORMATION process = { 0 };
		BOOL started = CreateProcessW(wCompilerPath, commandLine, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process);
		CloseHandle(hWrite);

		if (!started)
		{
			char message[512];
			SafeFormat(message, "rococo.animatrix: could not start %ls. Code 0x%8.8X. Shaders were not compiled\n", wCompilerPath.buf, GetLastError());
			LogStartup(message);
			CloseHandle(hRead);
			return;
		}

		LogStartup("rococo.animatrix: running dx11.hlsl.compiler -A\n");

		char buffer[1024];
		DWORD bytesRead = 0;
		while (ReadFile(hRead, buffer, sizeof buffer - 1, &bytesRead, nullptr) && bytesRead > 0)
		{
			buffer[bytesRead] = 0;
			LogStartup(buffer);
		}
		CloseHandle(hRead);

		WaitForSingleObject(process.hProcess, INFINITE);

		DWORD exitCode = 0;
		GetExitCodeProcess(process.hProcess, &exitCode);
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);

		char message[256];
		if (exitCode == 0)
		{
			SafeFormat(message, "rococo.animatrix: dx11.hlsl.compiler finished\n");
		}
		else
		{
			SafeFormat(message, "rococo.animatrix: dx11.hlsl.compiler reported errors, exit code %lu. Starting anyway\n", exitCode);
		}
		LogStartup(message);
	}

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

	if (CLI::FindCommandLinePrefix(lpCmdLine, "-no-hlsl-compile"_fstring) == nullptr)
	{
		CompileShadersBeforePlatform(wExePath);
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
