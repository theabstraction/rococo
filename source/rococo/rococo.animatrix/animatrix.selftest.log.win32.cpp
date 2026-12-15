// The animatrix self-tests' log, after Hyperverse's: a file that is appended to and the debugger's output window. Windows only, so it has a file of its own that includes windows.h
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "animatrix.h"
#include <rococo.api.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <vector>

using namespace Rococo;
using namespace Rococo::Strings;

namespace
{
	// Where the self-tests report. A GUI build has no console, so the reports go to a log file and to the debugger's output window (OutputDebugString), never to stdout
	struct ISelfTestLog
	{
		virtual void Write(cstr text) = 0;
		virtual cstr Path() const = 0;
		virtual void Free() = 0;
		virtual ~ISelfTestLog() {}
	};

	ISelfTestLog* CreateSelfTestLog(cstr logPath, cstr commandLine, bool isFallbackAllowed);
	bool BuildLogPath(WideFilePath& logPath, crwstr exePath, int32 year, int32 month, int32 day);

	// The solution file that marks $(SolutionDir), which is the repository's build folder. The exe is built to <repo>\gen\bin\win64\<configuration>\, so the search goes up from the exe and looks in each folder and its build subfolder
	constexpr crwstr SOLUTION_FILE = L"rococo.all.sln";
	constexpr crwstr SOLUTION_SUBFOLDER = L"build\\";
	constexpr int32 MAX_FOLDERS_UP = 5;

	bool IsFile(crwstr path)
	{
		DWORD attributes = GetFileAttributesW(path);
		return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
	}

	// Takes the last folder off a folder path that ends with a backslash, leaving the backslash of the folder above. False if there is no folder above
	bool GoUpOneFolder(wchar_t* folder)
	{
		int32 len = (int32)wcslen(folder);
		for (int32 i = len - 2; i > 0; --i)
		{
			if (folder[i] == L'\\' || folder[i] == L'/')
			{
				folder[i + 1] = 0;
				return true;
			}
		}
		return false;
	}

	void ToUTF8(crwstr wide, char* utf8, size_t capacity)
	{
		utf8[0] = 0;
		WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, (int)capacity, nullptr, nullptr);
		utf8[capacity - 1] = 0;
	}

	struct SelfTestLog final : ISelfTestLog
	{
		WideFilePath widePath;
		HString utf8Path;
		HANDLE hFile = INVALID_HANDLE_VALUE;
		std::mutex sync;

		SelfTestLog(crwstr wPath, cstr path, cstr commandLine, bool isFallbackAllowed)
		{
			SafeFormat(widePath.buf, WideFilePath::CAPACITY, L"%s", wPath);

			// Append only, and shared, so a second app, such as one test run beside another, adds its lines to the same file, and the file can be read while a test runs
			hFile = CreateFileW(widePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (hFile == INVALID_HANDLE_VALUE)
			{
				DWORD error = GetLastError();
				if (!isFallbackAllowed)
				{
					Throw((int32)error, "Could not open the self-test log %s", path);
				}

				char message[1024];
				SafeFormat(message, "Self-test log: could not open %s (error %u). The reports go to the debugger's output only\n", path, (unsigned)error);
				OutputDebugStringA(message);
			}
			else
			{
				utf8Path = path;
			}

			SYSTEMTIME now;
			GetLocalTime(&now);

			char header[2048];
			SafeFormat(header, "==== %04d-%02d-%02d %02d:%02d:%02d, process %u: %s ====\n", (int)now.wYear, (int)now.wMonth, (int)now.wDay, (int)now.wHour, (int)now.wMinute, (int)now.wSecond,
				(unsigned)GetCurrentProcessId(), commandLine ? commandLine : "");
			Write(header);
		}

		~SelfTestLog()
		{
			if (hFile != INVALID_HANDLE_VALUE)
			{
				CloseHandle(hFile);
			}
		}

		void Write(cstr text) override
		{
			if (text == nullptr || *text == 0)
			{
				return;
			}

			std::lock_guard<std::mutex> lock(sync);

			if (hFile != INVALID_HANDLE_VALUE)
			{
				size_t remaining = strlen(text);
				const char* src = text;

				while (remaining > 0)
				{
					DWORD chunk = remaining > 0x10000000 ? 0x10000000 : (DWORD)remaining;
					DWORD written = 0;
					if (!WriteFile(hFile, src, chunk, &written, nullptr) || written == 0)
					{
						break;
					}

					src += written;
					remaining -= written;
				}

				// WriteFile on a file that is not buffered by this process hands the bytes to the OS, which keeps them if the app then crashes. Nothing more is needed per line
			}

			OutputDebugStringA(text);
		}

		cstr Path() const override
		{
			return utf8Path;
		}

		void Free() override
		{
			delete this;
		}
	};

	AutoFree<ISelfTestLog> g_selfTestLog;
	std::mutex g_selfTestLogSync;

	ISelfTestLog& GetSelfTestLog()
	{
		std::lock_guard<std::mutex> lock(g_selfTestLogSync);

		ISelfTestLog* log = g_selfTestLog;
		if (log == nullptr)
		{
			WideFilePath exePath;
			DWORD len = GetModuleFileNameW(nullptr, exePath.buf, WideFilePath::CAPACITY);
			if (len == 0 || len >= WideFilePath::CAPACITY)
			{
				exePath.buf[0] = 0;
			}

			SYSTEMTIME now;
			GetLocalTime(&now);

			WideFilePath logPath;
			if (!BuildLogPath(logPath, exePath, (int32)now.wYear, (int32)now.wMonth, (int32)now.wDay))
			{
				Throw(0, "Could not build the path of the self-test log for the exe %ls: too long", (crwstr)exePath);
			}

			char path[4 * WideFilePath::CAPACITY];
			ToUTF8(logPath, path, sizeof path);

			// A headless run, such as one with the null renderer, has no one to see an error, and a test that is run unattended should go on and report to the debugger's output
			g_selfTestLog = CreateSelfTestLog(path, OS::GetCommandLineText(), OS::IsHeadless());
			log = g_selfTestLog;
		}

		return *log;
	}
}

namespace
{
	ISelfTestLog* CreateSelfTestLog(cstr logPath, cstr commandLine, bool isFallbackAllowed)
	{
		int wideLength = MultiByteToWideChar(CP_UTF8, 0, logPath, -1, nullptr, 0);
		if (wideLength <= 0 || wideLength > WideFilePath::CAPACITY)
		{
			Throw(0, "Could not convert the self-test log path to a wide path: %s", logPath);
		}

		WideFilePath widePath;
		if (MultiByteToWideChar(CP_UTF8, 0, logPath, -1, widePath.buf, WideFilePath::CAPACITY) <= 0)
		{
			Throw((int32)GetLastError(), "Could not convert the self-test log path to a wide path: %s", logPath);
		}

		return new SelfTestLog(widePath, logPath, commandLine, isFallbackAllowed);
	}

	bool BuildLogPath(WideFilePath& logPath, crwstr exePath, int32 year, int32 month, int32 day)
	{
		logPath.buf[0] = 0;

		// The exe's own folder, ending in a backslash, which is blank if the path has no folder
		WideFilePath exeFolder;
		if (wcslen(exePath) >= (size_t)WideFilePath::CAPACITY)
		{
			return false;
		}

		SafeFormat(exeFolder.buf, WideFilePath::CAPACITY, L"%s", exePath);
		if (!IO::MakeContainerDirectory(exeFolder.buf))
		{
			exeFolder.buf[0] = 0;
		}

		// The solution folder is the nearest folder, from the exe's up, that has the solution file. Without one the exe's folder will do
		WideFilePath candidate = exeFolder;
		WideFilePath solutionFolder = exeFolder;

		for (int32 depth = 0; depth <= MAX_FOLDERS_UP && candidate.buf[0] != 0; depth++)
		{
			WideFilePath solutionFile;
			if (wcslen(candidate.buf) + wcslen(SOLUTION_FILE) < (size_t)WideFilePath::CAPACITY)
			{
				SafeFormat(solutionFile.buf, WideFilePath::CAPACITY, L"%s%s", (crwstr)candidate.buf, SOLUTION_FILE);
				if (IsFile(solutionFile))
				{
					solutionFolder = candidate;
					break;
				}

				WideFilePath buildFolder;
				SafeFormat(buildFolder.buf, WideFilePath::CAPACITY, L"%s%s", (crwstr)candidate.buf, SOLUTION_SUBFOLDER);
				SafeFormat(solutionFile.buf, WideFilePath::CAPACITY, L"%s%s", (crwstr)buildFolder.buf, SOLUTION_FILE);
				if (IsFile(solutionFile))
				{
					solutionFolder = buildFolder;
					break;
				}
			}

			if (!GoUpOneFolder(candidate.buf))
			{
				break;
			}
		}

		wchar_t name[32];
		SafeFormat(name, L"log.%04d-%02d-%02d.txt", (int)year, (int)month, (int)day);

		if (wcslen(solutionFolder.buf) + wcslen(name) >= (size_t)WideFilePath::CAPACITY)
		{
			return false;
		}

		SafeFormat(logPath.buf, WideFilePath::CAPACITY, L"%s%s", (crwstr)solutionFolder.buf, (crwstr)name);
		return true;
	}
}

namespace Rococo::Animatrix
{
	void SelfTestWrite(cstr text)
	{
		GetSelfTestLog().Write(text);
	}

	void SelfTestPrintf(cstr format, ...)
	{
		va_list args;
		va_start(args, format);

		va_list lengthArgs;
		va_copy(lengthArgs, args);
		int length = vsnprintf(nullptr, 0, format, lengthArgs);
		va_end(lengthArgs);

		if (length < 0)
		{
			va_end(args);
			Throw(0, "SelfTestPrintf: the format '%s' could not be expanded", format);
		}

		// Some of the reports are long lines, so the buffer is as big as the line
		std::vector<char> line((size_t)length + 1);
		vsnprintf(line.data(), line.size(), format, args);
		va_end(args);

		SelfTestWrite(line.data());
	}

	cstr SelfTestLogPath()
	{
		return GetSelfTestLog().Path();
	}
}
