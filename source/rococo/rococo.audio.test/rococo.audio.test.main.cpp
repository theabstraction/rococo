#include <rococo.types.h>
#include <rococo.os.win32.global-ns.h>
#include <rococo.window.h>
#include "resource.h"

#include <Rococo.api.h>
#include <rococo.os.h>


#include <rococo.strings.h>

#include <rococo.io.h>
#include <rococo.audio.h>
#include <objbase.h>

#include <rococo.time.h>

#include <string.h>

using namespace Rococo;
using namespace Rococo::IO;

struct PositionButton
{
	cstr name;
	Vec3 soundPosition;
	GuiRect buttonRect;
};

PositionButton compassButtons[] =
{
	{ "NW", {-1,  1, 0}, {  50,  60, 100, 80 } },
	{ "N",  { 0,  1, 0}, { 120,  60, 170, 80 } },
	{ "NE", { 1,  1, 0}, { 190,  60, 240, 80 } },
	{ "W",  {-1,  0, 0}, {  50,  90, 100,110 } },
	{ "O",  { 0,  0, 0}, { 120,  90, 170,110 } },
	{ "E",  { 1,  0, 0}, { 190,  90, 240,110 } },
	{ "SW", {-1, -1, 0}, {  50, 120, 100,140 } },
	{ "S",  { 0, -1, 0}, { 120, 120, 170,140 } },
	{ "SE", { 1, -1, 0}, { 190, 120, 240,140 } },
};


struct ElevationButton
{
	cstr name;
	float height;
	GuiRect buttonRect;
};

ElevationButton elevationButtons[] =
{
	{ "High",  2, {  50,  260, 100, 300 } },
	{ "Eye",   0, { 120,  260, 170, 300 } },
	{ "Low",  -2, { 190,  260, 240, 300 } },
};

struct SampleButton
{
	cstr name;
	GuiRect buttonRect;
	cstr pingPath;
};

SampleButton sampleButtons[] =
{
	{ "Cat",	{  50,  310, 100, 350 }, "!sounds/cat.mp3" },
	{ "Dog",	{ 120,  310, 170, 350 }, "!sounds/dog.mp3" },
	{ "Glock",  { 190,  310, 240, 350 }, "!sounds/glock.ogg" },
};

namespace
{
	using namespace Rococo;
	using namespace Rococo::Strings;
	using namespace Rococo::Windows;

	enum { IDSHOWMODAL = 1001 };

	class MainWindowHandler : public StandardWindowHandler
	{
	private:
		Rococo::Audio::IAudio& audio;
		IDialogSupervisor* window;

		enum class Ids: ControlId {COMPASS_ID_START = 8000, STATUS_BAR = 8500, ELEVATION_ID_START = 9000, SAMPLE_ID_START = 9500};

		char statusBuffer[256];
		Vec3 soundPosition{ 0,0,0 };
		char bearing[3] = "O";
		float height = 0;
		char elevation[10] = "eye";
		char err[128] = "";
		Audio::IdSample sampleId;

		double dspCalcsPerSecond = 0;

		MainWindowHandler(Audio::IAudio& _audio, double dspSpeed) : audio(_audio), window(nullptr), dspCalcsPerSecond(dspSpeed)
		{
			
		}

		~MainWindowHandler()
		{
			Rococo::Free(window); // top level windows created with CreateDialogWindow have to be manually freed
		}

		void PostConstruct()
		{
			WindowConfig config;
			SetOverlappedWindowConfig(config, Vec2i{ 800, 600 }, SW_SHOWNORMAL, nullptr, "Rococo Audio Test App", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0);

			window = Windows::CreateDialogWindow(config, this); // Specify 'this' as our window handler

			// SetOverlappedWindowConfig sets left = CW_USEDEFAULT and top = 0. Windows then reads 'top' as the nCmdShow of the implicit ShowWindow
			// for a WS_VISIBLE window, and 0 is SW_HIDE, so the window was created hidden and the message loop below waited on it for ever.
			// Show it explicitly rather than rely on the creation flags, then check that it is visible, so that we exit rather than hang if it is not
			ShowWindow(*window, SW_SHOWNORMAL); // The return value is the previous visibility, not an error code
			if (!UpdateWindow(*window))
			{
				Throw(GetLastError(), "%s: UpdateWindow failed for the main window", __ROCOCO_FUNCTION__);
			}

			if (!IsWindowVisible(*window))
			{
				Throw(0, "%s: the main window is not visible after ShowWindow(SW_SHOWNORMAL)", __ROCOCO_FUNCTION__);
			}

			RECT clientRect;
			GetClientRect(*window, &clientRect);

			ControlId nCompassDirections = sizeof(compassButtons) / sizeof(PositionButton);
			for (ControlId i = 0; i < nCompassDirections; i++)
			{
				AddPushButton(*window, compassButtons[i].buttonRect, compassButtons[i].name, ((ControlId) Ids::COMPASS_ID_START) + i, 0);
			}

			size_t nElevations = sizeof(elevationButtons) / sizeof(ElevationButton);
			for (ControlId i = 0; i < nElevations; i++)
			{
				AddPushButton(*window, elevationButtons[i].buttonRect, elevationButtons[i].name, ((ControlId)Ids::ELEVATION_ID_START) + i, 0);
			}

			ControlId nSamples = sizeof(sampleButtons) / sizeof(SampleButton);
			for (ControlId i = 0; i < nSamples; i++)
			{
				AddPushButton(*window, sampleButtons[i].buttonRect, sampleButtons[i].name, ((ControlId) Ids::SAMPLE_ID_START) + i, 0);
			}

			GuiRect labelRect;
			labelRect.left = clientRect.left + 10;
			labelRect.top = clientRect.bottom - 40;
			labelRect.right = clientRect.right - 10;
			labelRect.bottom = clientRect.bottom - 10;
			Rococo::Windows::AddLabel(*window, labelRect, "", (ControlId) Ids::STATUS_BAR, WS_BORDER);
			FormatStatus();
		}
	public:
		// This is our post construct pattern. Allow the constructor to return to initialize the v-tables, then call PostConstruct to create the window 
		static MainWindowHandler* Create(Rococo::Audio::IAudio& audio, double dspCalcsPerSec)
		{
			auto m = new MainWindowHandler(audio, dspCalcsPerSec);
			m->PostConstruct();
			return m;
		}

		void Free()
		{
			delete this;
		}

		void OnGetMinMaxInfo(HWND, MINMAXINFO& info) override
		{
			info.ptMinTrackSize = { 800,600 };
			info.ptMaxTrackSize = { 800,600 };
		}

		void FormatStatus()
		{
			if (*err)
			{
				SafeFormat(statusBuffer, "%s + %s (%.2f, %.2f, %.2f). Error: %s", bearing, elevation, soundPosition.x, soundPosition.y, soundPosition.z, err);
			}
			else
			{
				SafeFormat(statusBuffer, "%s + %s (%.2f, %.2f, %.2f). DSP Calculations Per Second: %f", bearing, elevation, soundPosition.x, soundPosition.y, soundPosition.z, dspCalcsPerSecond);
			}
			SetDlgItemTextA(*window, (ControlId)Ids::STATUS_BAR, statusBuffer);
		}

		void OnMenuCommand(HWND, DWORD id) override
		{
			ControlId nCompassDirections = sizeof(compassButtons) / sizeof (PositionButton);
			ControlId nElevations = sizeof(elevationButtons) / sizeof(ElevationButton);
			ControlId nSamples = sizeof(sampleButtons) / sizeof(SampleButton);

			if (id == IDCANCEL)
			{
				PostQuitMessage(0);
			}
			else if (id >= (ControlId) Ids::COMPASS_ID_START && id < (ControlId)Ids::COMPASS_ID_START + nCompassDirections)
			{
				ControlId index = id - (ControlId)Ids::COMPASS_ID_START;
				auto& button = compassButtons[index];
				soundPosition = button.soundPosition;
				soundPosition.z = height;
				Rococo::Strings::CopyString(bearing, sizeof(bearing), button.name);
			}
			else if (id >= (ControlId)Ids::ELEVATION_ID_START && id < (ControlId)Ids::ELEVATION_ID_START + nElevations)
			{
				ControlId index = id - (ControlId)Ids::ELEVATION_ID_START;
				auto& button = elevationButtons[index];
				height = soundPosition.z = button.height;
				Rococo::Strings::CopyString(elevation, sizeof(elevation), button.name);
			}
			else if (id >= (ControlId)Ids::SAMPLE_ID_START && id < (ControlId)Ids::SAMPLE_ID_START + nSamples)
			{
				ControlId index = id - (ControlId)Ids::SAMPLE_ID_START;
				auto& button = sampleButtons[index];
				sampleId = audio.Bind3DSample(to_fstring(button.pingPath));
				if (!sampleId)
				{
					SafeFormat(err, sizeof(err), "Failed to bind %s", button.pingPath);
				}
				else
				{
					Audio::AudioSource3D source;
					source.dopplerVelocity = { 0,0,0 };
					source.position = soundPosition;
					source.priority = 1;
					source.volume = 1.0f;
					source.msDelay = 0;					
					audio.Play3DSound(sampleId, source, 0);
					*err = 0;
				}
			}

			FormatStatus();
		}

		void OnClose(HWND) override
		{
			PostQuitMessage(0);
		}

		void OnTick(Time::ticks /* start */, Time::ticks /* frameStart */, Time::ticks /* dt */, Time::ticks /* tickHz */)
		{

		}
	};
}

#include <rococo.allocators.h>

namespace
{
	// A process on a non-interactive window station (a service, or a CI agent that did not start a desktop session) has nobody to click the buttons
	bool IsInteractiveWindowStation()
	{
		HWINSTA station = GetProcessWindowStation();
		if (!station)
		{
			return false;
		}

		USEROBJECTFLAGS flags = { 0 };
		DWORD nBytesNeeded = 0;
		if (!GetUserObjectInformationA(station, UOI_FLAGS, &flags, sizeof(flags), &nBytesNeeded))
		{
			return false;
		}

		return (flags.dwFlags & WSF_VISIBLE) != 0;
	}
}

int CALLBACK WinMain(HINSTANCE _hInstance, HINSTANCE /* hPrevInstance */, LPSTR lpCmdLine, int /* nCmdShow */)
{
	using namespace Rococo;
	using namespace Rococo::Memory;
	using namespace Rococo::Windows;

	AllocatorLogFlags flags;
	flags.LogDetailedMetrics = true;
	flags.LogLeaks = true;
	flags.LogOnModuleExit = true;
	SetAllocatorLogFlags(flags);

	try
	{
		HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
		if FAILED(hr)
		{
			Throw(hr, "CoInitializeEx failed");
		}

		AutoFree<IOSSupervisor> ios = GetIOS();
		AutoFree<IInstallationSupervisor> installation = CreateInstallation(L"content.indicator.txt", *ios);

		AutoFree<Audio::IAudioInstallationSupervisor> audioInstallation = Audio::CreateAudioInstallation(*installation);

		cstr unitTests = lpCmdLine ? strstr(lpCmdLine, "-unit-tests") : nullptr;
		if (unitTests)
		{
			// Non-interactive: rococo.audio.test.exe -unit-tests[=<name filter>] > results.txt. The exit code is the number of failed tests
			cstr filter = unitTests[11] == '=' ? unitTests + 12 : nullptr;
			return Audio::RunAudioUnitTests(*audioInstallation, filter);
		}

		if (!IsInteractiveWindowStation())
		{
			// Without this the app would sit in its message loop for ever, waiting for input that cannot come
			Throw(0, "The audio test is interactive and this process has no visible desktop. Run it from a desktop session, or run rococo.audio.test.exe -unit-tests");
		}

		Audio::AudioConfig audio_config{};
		AutoFree<Audio::IOSAudioAPISupervisor> osAudio = Audio::CreateOSAudio();
		AutoFree<Audio::IAudioSupervisor> audio = Audio::CreateAudioSupervisor(*audioInstallation, *osAudio, audio_config);

		AutoFree<Audio::IAudio3DSupervisor> fx3D = osAudio->Create3DAPI(330.0);
		AutoFree<Audio::IAudio3DEmitterSupervisor> emitter = fx3D->CreateEmitter();

		Time::ticks start3Dtime = Time::TickCount();

		Audio::Audio3DObjectFrame frame;
		frame.dopplerVelocity = { -165.0f, 0.0f, 0.0f }; // Moving West at half the speed of sound
		frame.facingDirection = { -1.0f, 0.0f, 0.0f }; // Facing West
		frame.position = { 300.0f, 50.0f, 0.0f }; // 50 metres to the North of the listener and 300 metres East
		frame.upDirection = { 0.0, 0.0f, 1.0f }; // Z = up
		emitter->SetFrame(frame);

		for (int i = 0; i < 1000000; i++)
		{
			fx3D->ComputeDSP(*emitter);
			auto& dsp = emitter->Dsp();
			UNUSED(dsp);
		}

		Time::ticks end3Dtime = Time::TickCount();

		double secondsExpired = (end3Dtime - start3Dtime) / (double) Time::TickHz();

		double dspCalcsPerSecond = 1000000.0 / secondsExpired;

		InitRococoWindows(_hInstance, LoadIcon(_hInstance, MAKEINTRESOURCE(IDI_ICON1)), LoadIcon(_hInstance, MAKEINTRESOURCE(IDI_ICON1)), nullptr, nullptr); // This must be called once, in WinMain or DllMain
		AutoFree<MainWindowHandler> mainWindowHandler(MainWindowHandler::Create(*audio, dspCalcsPerSecond));

		bool isRunning = true;

		Time::ticks frameStart = Time::TickCount();
		Time::ticks start = frameStart;

		while (isRunning)
		{
			MsgWaitForMultipleObjectsEx(0, NULL, 50, QS_ALLINPUT, 0);

			MSG msg;
			while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
			{
				if (msg.message == WM_QUIT)
				{
					isRunning = false;
					break;
				}

				mainWindowHandler->OnTick(start, frameStart, Time::TickCount() - frameStart, Time::TickHz());
				frameStart = Time::TickCount();

				TranslateMessage(&msg);
				DispatchMessage(&msg);
			}

			audio->ThrowOnThreadError();
		}

		return 0;
	}
	catch (IException& ex)
	{
		if (IsInteractiveWindowStation())
		{
			Rococo::Windows::ShowErrorBox(NoParent(), ex, "Test threw an exception");
		}
		else
		{
			// A message box on a non-interactive window station waits for ever on a desktop nobody can see
			OutputDebugStringA(ex.Message());
			OutputDebugStringA("\n");
		}

		return ex.ErrorCode() != 0 ? ex.ErrorCode() : 1; // A failed run must not look like a pass
	}
}