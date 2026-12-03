// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

# define WIN32_LEAN_AND_MEAN // Exclude rarely-used stuff from Windows headers
# define NOMINMAX // Macros min(a, b) and max(a, b)
# define NOCOMM // COMM driver routines
# define NOKANJI // Kanji support stuff.
# define NOHELP // Help engine interface.
# define NOPROFILER // Profiler interface.
# define NODEFERWINDOWPOS // DeferWindowPos routines
# define NOMCX // Modem Configuration Extensions

# include <Windows.h>

#include <rococo.mplat.h>
#include <mplat.to.app.events.inl>
#include <rococo.window.h>
#include <rococo.strings.h>
#include <rococo.mplat.startup.h>
#include <stdio.h>

namespace Rococo
{
	using namespace Rococo::Strings;
	using namespace Rococo::Windows;

	const char* const MPLAT_DLL = "rococo.mplat.dynamic.dll";

	typedef int(*FN_M_Platorm_Dll_Win64_Main)(HINSTANCE hInstance, IAppFactory& factory, const char* appName, HICON hLarge, HICON hSmall);
	typedef int(*FN_M_Platorm_Dll_Win64_MainDirect)(HINSTANCE hInstance, IDirectAppFactory& factory, const char* appName, HICON hLarge, HICON hSmall);
	typedef int(*FN_M_Platorm_Dll_Win64_MainEx)(HINSTANCE hInstance, IAppFactory& factory, const char* appName, HICON hLarge, HICON hSmall, const MPlatStartupOptions& options);
	typedef int(*FN_M_Platorm_Dll_Win64_MainDirectEx)(HINSTANCE hInstance, IDirectAppFactory& factory, const char* appName, HICON hLarge, HICON hSmall, const MPlatStartupOptions& options);

	// Loads the module and finds the entry point. On failure it reports the error, to stderr if the null renderer is selected, as a headless run cannot close a message box, and returns the error code
	inline int LoadPlatformDll_EntryPoint(const char* moduleName, const char* entryPoint, const MPlatStartupOptions& options, HMODULE& outModule, FARPROC& outEntryPoint)
	{
		outModule = nullptr;
		outEntryPoint = nullptr;

		bool isHeadless = options.useNullRenderer || strstr(GetCommandLineA(), "-null-renderer") != nullptr;

		HMODULE module = LoadLibraryA(moduleName);
		if (module == nullptr)
		{
			int err = GetLastError();

			char msg[256];
			OS::FormatErrorMessage(msg, sizeof(msg), err);
			char fullMsg[512];
			SafeFormat(fullMsg, "Could not load Dll: Error %s", msg);
			if (isHeadless) fprintf(stderr, "%s: %s\n", moduleName, fullMsg); else MessageBoxA(nullptr, fullMsg, moduleName, MB_ICONERROR);
			return err;
		}

		FARPROC addr = GetProcAddress(module, entryPoint);
		if (addr == nullptr)
		{
			int err = GetLastError();
			char fullMsg[256];
			SafeFormat(fullMsg, "Could not find entrypoint %s", entryPoint);
			if (isHeadless) fprintf(stderr, "%s: %s\n", moduleName, fullMsg); else MessageBoxA(nullptr, fullMsg, moduleName, MB_ICONERROR);
			FreeLibrary(module);
			return err;
		}

		outModule = module;
		outEntryPoint = addr;
		return 0;
	}

	// As the overloads below, with startup options, such as the selection of the null renderer. See rococo.mplat.startup.h
	inline int LoadPlatformDll_AndRun(HINSTANCE hInstance, IAppFactory& factory, const char* appName, const char* moduleName, HICON hLarge, HICON hSmall, const MPlatStartupOptions& options)
	{
		HMODULE module;
		FARPROC addr;
		int err = LoadPlatformDll_EntryPoint(moduleName, "M_Platorm_Dll_Win64_MainEx", options, OUT module, OUT addr);
		if (err != 0 || addr == nullptr)
		{
			return err != 0 ? err : -1;
		}

		auto run = (FN_M_Platorm_Dll_Win64_MainEx)addr;
		int retValue = run(hInstance, factory, appName, hLarge, hSmall, options);
		FreeLibrary(module);
		return retValue;
	}

	inline int LoadPlatformDll_AndRun(HINSTANCE hInstance, IDirectAppFactory& factory, const char* appName, const char* moduleName, HICON hLarge, HICON hSmall, const MPlatStartupOptions& options)
	{
		HMODULE module;
		FARPROC addr;
		int err = LoadPlatformDll_EntryPoint(moduleName, "M_Platorm_Dll_Win64_MainDirectEx", options, OUT module, OUT addr);
		if (err != 0 || addr == nullptr)
		{
			return err != 0 ? err : -1;
		}

		auto run = (FN_M_Platorm_Dll_Win64_MainDirectEx)addr;
		int retValue = run(hInstance, factory, appName, hLarge, hSmall, options);
		FreeLibrary(module);
		return retValue;
	}

	int LoadPlatformDll_AndRun(HINSTANCE hInstance, IAppFactory& factory, const char* appName, const char* moduleName, HICON hLarge, HICON hSmall)
	{
		auto module = LoadLibraryA(moduleName);
		if (module == nullptr)
		{
			int err = GetLastError();
			MessageBoxA(nullptr, "Could not load Dll", moduleName, MB_ICONERROR);
			return err;
		}

		auto addr = GetProcAddress(module, "M_Platorm_Dll_Win64_Main");
		if (addr == nullptr)
		{
			int err = GetLastError();
			MessageBoxA(nullptr, "Could not find entrypoint M_Platorm_Dll_Win64_Main", moduleName, MB_ICONERROR);
			return err;
		}

		auto run = (FN_M_Platorm_Dll_Win64_Main)addr;

		int retValue = run(hInstance, factory, appName, hLarge, hSmall);

		FreeLibrary(module);

		return retValue;
	}

	int LoadPlatformDll_AndRun(HINSTANCE hInstance, IDirectAppFactory& factory, const char* appName, const char* moduleName, HICON hLarge, HICON hSmall)
	{
		auto module = LoadLibraryA(moduleName);
		if (module == nullptr)
		{
			int err = GetLastError();

			char msg[256];
			OS::FormatErrorMessage(msg, sizeof(msg), err);
			char fullMsg[256];
			SafeFormat(fullMsg, "Could not load Dll: Error %s", msg);
			MessageBoxA(nullptr, fullMsg, moduleName, MB_ICONERROR);
			return err;
		}

		auto addr = GetProcAddress(module, "M_Platorm_Dll_Win64_MainDirect");
		if (addr == nullptr)
		{
			int err = GetLastError();
			MessageBoxA(nullptr, "Could not find entrypoint M_Platorm_Dll_Win64_MainDirect", moduleName, MB_ICONERROR);
			return err;
		}

		auto run = (FN_M_Platorm_Dll_Win64_MainDirect)addr;

		int retValue = run(hInstance, factory, appName, hLarge, hSmall);

		FreeLibrary(module);

		return retValue;
	}
}

