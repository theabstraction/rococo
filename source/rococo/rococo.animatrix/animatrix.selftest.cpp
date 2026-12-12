// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The self-tests of the animatrix, run by -selftest on the third frame. They drive the app as a person does, with keys, mouse clicks on the panel, files and the passing of frames, through IAnimatrixTestHost,
// and judge it only by what it shows: the telemetry, the status line, the camera and the files. None of them knows how the app, its stage or its panel are made, so those can be refactored without these being rewritten
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.ui.h>
#include <rococo.sexml.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <math.h>
#include <stdarg.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Animatrix;
using namespace Rococo::Dolls::IK;
using namespace Rococo::Sex::SEXML;

namespace
{
	constexpr cstr HOT_RELOAD_PRESET = "!animatrix/selftest.hotreload.sexml";

	// The Windows virtual key codes of the keys the app answers to, as a person presses them
	enum : uint16
	{
		KEY_TAB = 0x09,
		KEY_SPACE = 0x20,
		KEY_LEFT = 0x25,
		KEY_RIGHT = 0x27,
		KEY_1 = 0x31,
		KEY_4 = 0x34,
		KEY_E = 0x45,
		KEY_Q = 0x51,
		KEY_R = 0x52,
		KEY_OEM_PLUS = 0xBB,
		KEY_OEM_MINUS = 0xBD,
		KEY_OEM_PERIOD = 0xBE,
		KEY_OEM_4 = 0xDB,     // [
		KEY_OEM_6 = 0xDD      // ]
	};

	// A point of the screen that is not on the panel
	constexpr Vec2i OFF_PANEL{ 760, 520 };

	class SelfTest
	{
		Platform& platform;
		IAnimatrixTestHost& host;
		const AnimatrixOptions& options;
		AnimatrixConfig baseline;

		int32 checks = 0;
		int32 failures = 0;

	public:
		SelfTest(Platform& _platform, IAnimatrixTestHost& _host, const AnimatrixOptions& _options) : platform(_platform), host(_host), options(_options)
		{
		}

		int32 Run()
		{
			baseline = host.Config();

			SelfTestPrintf("Animatrix self-test, preset %s, doll %s%s\n", host.PresetPingPath(), *host.DollError() ? "not loaded: " : "loaded", host.DollError());
			{
				StageTelemetry t;
				host.GetTelemetry(t);
				SelfTestPrintf("  %d doll sections textured, %d without their texture%s\n", t.texturedSections, t.untexturedSections, options.assets.length() > 0 ? "" : " (no -assets:)");
			}

			try
			{
				TestLiveWalk();
				TestConfigFiles();
				TestPresets();
				TestPanelAndKeys();
				TestSaving();
				TestCameras();
				TestTurning();
				TestPlayback();
				TestHotReload();
				TestStatusLine();
			}
			catch (IException& ex)
			{
				Check(false, "the self-test threw: %s", ex.Message());
			}

			SelfTestPrintf("Animatrix self-test: %d checks, %d failed: %s\n", checks, failures, failures == 0 ? "ok" : "FAILED");
			return failures;
		}

	private:
		void Check(bool isOk, cstr format, ...)
		{
			char text[1024];
			va_list args;
			va_start(args, format);
			SafeVFormat(text, sizeof text, format, args);
			va_end(args);

			checks++;
			if (!isOk) failures++;
			SelfTestPrintf("  %s: %s\n", isOk ? "ok" : "FAILED", text);
		}

		static bool Near(float a, float b, float tolerance)
		{
			return fabsf(a - b) <= tolerance;
		}

		// The difference of two angles in degrees, -180 to 180
		static float AngleDifference(float a, float b)
		{
			float d = fmodf(a - b, 360.0f);
			if (d > 180.0f) d -= 360.0f;
			if (d < -180.0f) d += 360.0f;
			return d;
		}

		StageTelemetry Telemetry() const
		{
			StageTelemetry t;
			host.GetTelemetry(t);
			return t;
		}

		void SetPaused(bool isPaused)
		{
			if (Telemetry().isPaused != isPaused)
			{
				host.Execute(EAnimatrixAction::PauseResume);
			}
		}

		// The baseline preset on show, running, with the view as the file has it
		void Fresh()
		{
			host.ShowConfig(baseline);
			host.Execute(EAnimatrixAction::ViewReset);
			if (Telemetry().isSpinning) host.Execute(EAnimatrixAction::ViewSpin);
			SetPaused(false);
		}

		void Press(uint16 vkey)
		{
			host.PressKey(vkey, false);
			host.PressKey(vkey, true);
		}

		void Hold(uint16 vkey, int32 frames)
		{
			host.PressKey(vkey, false);
			host.AdvanceFrames(frames);
			host.PressKey(vkey, true);
		}

		// A click with the left button where the panel's button for the action is
		bool ClickButton(EAnimatrixAction action)
		{
			Vec2i centre;
			if (!host.TryGetButtonCentre(action, centre))
			{
				return false;
			}

			MouseEvent me = {};
			me.cursorPos = centre;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LUp;
			host.SendMouse(me);
			return true;
		}

		// A drag with the left button held, starting off the panel
		void Drag(int32 dx, int32 dy)
		{
			MouseEvent me = {};
			me.cursorPos = OFF_PANEL;
			me.uButtons.data.buttonFlags = MouseEvent::LDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = 0;
			me.dx = dx;
			me.dy = dy;
			host.SendMouse(me);
			me.dx = 0;
			me.dy = 0;
			me.uButtons.data.buttonFlags = MouseEvent::LUp;
			host.SendMouse(me);
		}

		// ---- The walk the preset asked for ----

		void TestLiveWalk()
		{
			WalkSettings live;
			if (host.TryGetLiveWalkSettings(live))
			{
				cstr diff = FindWalkDifference(live, host.Config().walk);
				Check(diff == nullptr, "the doll walks with the preset's walk settings%s%s", diff ? ", first difference: " : "", diff ? diff : "");
			}
		}

		// ---- SEXML files ----

		static void FormatToString(const AnimatrixConfig& c, HString& text)
		{
			AutoFree<IDynamicStringBuilder> sb = CreateDynamicStringBuilder(64_kilobytes);
			FormatConfig(c, sb->Builder());
			text = *sb->Builder();
		}

		void TestConfigFiles()
		{
			SelfTestPrintf("Animatrix SEXML config:\n");

			// Everything is changed from its default, so a field that is not written or not read shows
			AnimatrixConfig original = baseline;
			for (int32 i = 0; i < WalkParameterCount(); i++)
			{
				float v = GetWalkParameter(original.walk, i);
				SetWalkParameter(original.walk, i, IsWalkParameterFlag(i) ? 1.0f - v : v * 1.37f + 0.0123f * (i + 1));
			}
			original.name = "Round \"trip\" test";
			original.stage.viewYaw = Degrees{ 33.5f };
			original.lighting.keyIntensity = 5.25f;
			original.lighting.keyAzimuth = Degrees{ 12.5f };
			original.lighting.shadowNormalOffset = 2.5f;

			HString text;
			FormatToString(original, text);

			AnimatrixConfig parsed;
			try
			{
				ParseConfig("round-trip", text, parsed);
				cstr diff = FindWalkDifference(original.walk, parsed.walk);
				Check(diff == nullptr, "all %d walk parameters survive save and parse%s%s", WalkParameterCount(), diff ? ", first difference: " : "", diff ? diff : "");
				Check(Near(parsed.stage.viewYaw.degrees, 33.5f, 1.0e-4f), "the stage's Yaw survives save and parse (%.3f degrees)", parsed.stage.viewYaw.degrees);
				Check(Near(parsed.lighting.keyIntensity, 5.25f, 1.0e-4f) && Near(parsed.lighting.keyAzimuth.degrees, 12.5f, 1.0e-4f) && Near(parsed.lighting.shadowNormalOffset, 2.5f, 1.0e-4f), "the lighting survives save and parse");

				HString again;
				FormatToString(parsed, again);
				Check(Eq(again, text), "what is parsed saves as the same text (%d bytes)", (int32)text.length());
			}
			catch (IException& ex)
			{
				Check(false, "the saved config parses: %s", ex.Message());
			}

			ExpectError("an unknown walk parameter", "(Animatrix (Version 1))\n(Doll (Path \"!x.doll.s\") (Body Body) (LeftLeg \"a b c\") (RightLeg \"d e f\"))\n(Walk (Speedd 3))", "Speedd", 3);
			ExpectError("a yaw out of range", "(Animatrix (Version 1))\n(Doll (Path \"!x.doll.s\") (Body Body) (LeftLeg \"a b c\") (RightLeg \"d e f\"))\n(Stage (Yaw 400))", "Yaw", 3);
			ExpectError("an unknown directive", "(Animatrix (Version 1))\n(Doll (Path \"!x.doll.s\") (Body Body) (LeftLeg \"a b c\") (RightLeg \"d e f\"))\n(Lightning (KeyIntensity 3))", "Lightning", 3);
		}

		// The config text is an error, and the message says what and gives the line
		void ExpectError(cstr what, cstr text, cstr mustMention, int32 line)
		{
			try
			{
				AnimatrixConfig bad;
				ParseConfig("bad", text, bad);
				Check(false, "%s is an error", what);
			}
			catch (Sex::ParseException& ex)
			{
				Check(ex.Start().y == line && strstr(ex.Message(), mustMention) != nullptr, "%s is an error at line %d: %s", what, ex.Start().y, ex.Message());
			}
			catch (IException& ex)
			{
				Check(strstr(ex.Message(), mustMention) != nullptr, "%s is an error: %s", what, ex.Message());
			}
		}

		// ---- Presets ----

		void TestPresets()
		{
			SelfTestPrintf("Animatrix presets:\n");

			struct { cstr ping; float speed; } expected[] = { { "!animatrix/default.sexml", 3.2f }, { "!animatrix/sprint.sexml", 4.5f }, { "!animatrix/heavy_walk.sexml", 1.4f } };
			for (auto& e : expected)
			{
				AnimatrixConfig c;
				try
				{
					LoadConfig(platform.os.installation, e.ping, c);
					// Asked for more than RunThresholdSpeed she runs, up to RunSpeed, else she walks, up to Speed
					bool isRun = c.playback.speed > c.walk.runThresholdSpeed;
					float reach = isRun ? c.walk.runSpeed : c.walk.speed;
					Check(Near(c.playback.speed, e.speed, 0.001f) && reach >= e.speed - 0.001f, "%s parses, speed %.2f m/s (expected %.2f), a %s that can reach %.2f m/s", e.ping, c.playback.speed, e.speed, isRun ? "run" : "walk", reach);
				}
				catch (IException& ex)
				{
					Check(false, "%s parses: %s", e.ping, ex.Message());
				}
			}

			Check(host.PresetCount() >= 3, "%d presets are offered", host.PresetCount());

			// The next preset replaces this one, and the previous brings it back
			HString first = host.PresetPingPath();
			host.Execute(EAnimatrixAction::PresetNext);
			HString second = host.PresetPingPath();
			host.Execute(EAnimatrixAction::PresetPrevious);
			Check(!Eq(first, second) && Eq(first.c_str(), host.PresetPingPath()), "Preset > goes to %s and < comes back to %s", second.c_str(), host.PresetPingPath());

			// A preset that cannot be loaded leaves the one on show where it is, and says why
			bool isLoaded = host.LoadPreset("!animatrix/there.is.no.such.preset.sexml");
			Check(!isLoaded && Eq(first.c_str(), host.PresetPingPath()) && strstr(host.Status(), "there.is.no.such.preset") != nullptr, "a missing preset is refused, and the status says so: %s", host.Status());
		}

		// ---- The panel and the keys ----

		void TestPanelAndKeys()
		{
			SelfTestPrintf("Animatrix panel and keys:\n");
			Fresh();
			host.AdvanceFrames(2);

			// Clicks on the buttons, where the panel shows them
			bool isJog = ClickButton(EAnimatrixAction::SpeedJog);
			bool isSlow = ClickButton(EAnimatrixAction::TimeScale_0_25);
			bool isFront = ClickButton(EAnimatrixAction::CameraFront);
			StageTelemetry t = Telemetry();
			Check(isJog && Near(t.targetSpeed, 2.6f, 0.001f), "a click on Jog asks for 2.6 m/s (%.2f)", t.targetSpeed);
			Check(isSlow && Near(t.timeScale, 0.25f, 0.001f), "a click on 0.25x sets the time scale to 0.25 (%.2f)", t.timeScale);
			Check(isFront && t.camera == ECameraMode::Front, "a click on Front selects the front camera (%s)", CameraModeName(t.camera));

			// The other buttons do what they say
			host.Execute(EAnimatrixAction::SpeedSprint);
			Check(Near(Telemetry().targetSpeed, 4.5f, 0.001f), "Sprint asks for 4.5 m/s");
			host.Execute(EAnimatrixAction::SpeedDown);
			Check(Near(Telemetry().targetSpeed, 4.4f, 0.001f), "Speed - takes 0.1 m/s off");
			host.Execute(EAnimatrixAction::TimeScale_1);
			host.Execute(EAnimatrixAction::TimeScaleDown);
			Check(Near(Telemetry().timeScale, 0.75f, 0.001f), "Time - steps 1x down to 0.75x (%.2f)", Telemetry().timeScale);

			host.Execute(EAnimatrixAction::PauseResume);
			bool wasPaused = Telemetry().isPaused;
			host.Execute(EAnimatrixAction::PauseResume);
			Check(wasPaused && !Telemetry().isPaused, "Pause pauses and resumes");

			bool stepsBefore = Telemetry().stepsEnabled;
			host.Execute(EAnimatrixAction::ToggleSteps);
			bool stepsToggled = Telemetry().stepsEnabled != stepsBefore;
			host.Execute(EAnimatrixAction::ToggleSteps);
			Check(stepsToggled && Telemetry().stepsEnabled == stepsBefore, "Steps puts the steps on the track and takes them off");

			host.Execute(EAnimatrixAction::TogglePanel);
			bool wasHidden = host.IsPanelCollapsed();
			host.Execute(EAnimatrixAction::TogglePanel);
			Check(wasHidden && !host.IsPanelCollapsed(), "Panel hides and shows the panel");

			// The keys
			Press(KEY_SPACE);
			bool isPausedByKey = Telemetry().isPaused;
			Press(KEY_SPACE);
			Check(isPausedByKey && !Telemetry().isPaused, "Space pauses and resumes");

			host.Execute(EAnimatrixAction::TimeScale_0_5);
			Press(KEY_OEM_6);
			float up = Telemetry().timeScale;
			Press(KEY_OEM_4);
			Check(Near(up, 0.75f, 0.001f) && Near(Telemetry().timeScale, 0.5f, 0.001f), "] and [ step the time scale up to %.2f and back to %.2f", up, Telemetry().timeScale);

			host.Execute(EAnimatrixAction::SpeedRun);
			float run = Telemetry().targetSpeed;
			Press(KEY_OEM_PLUS);
			float faster = Telemetry().targetSpeed;
			Press(KEY_OEM_MINUS);
			Check(Near(faster, run + 0.1f, 0.001f) && Near(Telemetry().targetSpeed, run, 0.001f), "+ and - change the speed by 0.1 m/s (%.2f, %.2f, %.2f)", run, faster, Telemetry().targetSpeed);

			Press(KEY_4);
			bool isOrbit = Telemetry().camera == ECameraMode::Orbit;
			Press(KEY_1);
			Check(isOrbit && Telemetry().camera == ECameraMode::Side, "4 selects the orbit camera and 1 the side camera");

			StageTelemetry before = Telemetry();
			Press(KEY_OEM_PERIOD);
			t = Telemetry();
			Check(t.isPaused && (!t.hasDoll || Near(t.simSeconds - before.simSeconds, host.Config().playback.fixedStepSeconds, 1.0e-5f)), ". pauses and steps once");
			SetPaused(false);

			Press(KEY_TAB);
			bool isHiddenByKey = host.IsPanelCollapsed();
			Press(KEY_TAB);
			Check(isHiddenByKey && !host.IsPanelCollapsed(), "Tab hides and shows the panel");
		}

		// ---- Saving what is on show ----

		void TestSaving()
		{
			SelfTestPrintf("Animatrix saving:\n");
			Fresh();

			host.Execute(EAnimatrixAction::SpeedJog);
			host.Execute(EAnimatrixAction::TimeScale_0_5);
			host.Execute(EAnimatrixAction::ViewTurnLeft);
			host.Execute(EAnimatrixAction::ViewTurnLeft);

			HString savedPing;
			bool isSaved = host.TrySaveShown(savedPing);
			AnimatrixConfig saved;
			bool isLoaded = false;
			if (isSaved)
			{
				try
				{
					LoadConfig(platform.os.installation, savedPing, saved);
					isLoaded = true;
				}
				catch (IException& ex)
				{
					SelfTestPrintf("  %s did not load: %s\n", savedPing.c_str(), ex.Message());
				}
			}

			Check(isLoaded && Near(saved.playback.speed, 2.6f, 0.001f) && Near(saved.playback.timeScale, 0.5f, 0.001f) && Near(saved.stage.viewYaw.degrees, 30.0f, 0.01f),
				"Save writes %s with the speed, time scale and turn on show, and it loads (%.2f m/s, %.2fx, %.1f degrees)", savedPing.c_str(), saved.playback.speed, saved.playback.timeScale, saved.stage.viewYaw.degrees);

			if (isSaved)
			{
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(savedPing, sysPath);
				IO::TryDeleteFile(sysPath);
			}

			Fresh();
		}

		// ---- Cameras ----

		// The point the camera looks at, in camera space, is ahead and in the middle of the view
		bool IsTargetCentred(float& x, float& y, float& z)
		{
			Vec3 eye, target;
			host.GetCameraPose(eye, target);
			Matrix4x4 worldToCamera;
			host.GetWorldToCamera(worldToCamera);
			Vec4 t = worldToCamera * Vec4{ target.x, target.y, target.z, 1.0f };
			x = t.x;
			y = t.y;
			z = t.z;
			float dist = Length(Vec3{ t.x, t.y, t.z });
			return dist > 0.1f && t.z < 0 && fabsf(t.x) < 0.01f * dist && fabsf(t.y) < 0.01f * dist;
		}

		void TestCameras()
		{
			SelfTestPrintf("Animatrix cameras:\n");
			Fresh();

			EAnimatrixAction buttons[] = { EAnimatrixAction::CameraSide, EAnimatrixAction::CameraThreeQuarter, EAnimatrixAction::CameraFront, EAnimatrixAction::CameraOrbit };
			ECameraMode modes[] = { ECameraMode::Side, ECameraMode::ThreeQuarterRear, ECameraMode::Front, ECameraMode::Orbit };
			for (int32 i = 0; i < 4; i++)
			{
				host.Execute(buttons[i]);
				host.AdvanceFrames(180);
				float x, y, z;
				bool isCentred = IsTargetCentred(x, y, z);
				Check(isCentred, "the %s camera looks at the doll (target in camera space %.3f %.3f %.3f)", CameraModeName(modes[i]), x, y, z);
			}

			Fresh();
		}

		// ---- Turning her about the up axis ----

		// The azimuth of the camera about what it looks at, degrees anticlockwise from +x seen from above
		float CameraAzimuth()
		{
			Vec3 eye, target;
			host.GetCameraPose(eye, target);
			return atan2f(eye.y - target.y, eye.x - target.x) * RADIANS_TO_DEGREES_QUOTIENT();
		}

		float CameraHorizontalDistance()
		{
			Vec3 eye, target;
			host.GetCameraPose(eye, target);
			return Length(Vec2{ eye.x - target.x, eye.y - target.y });
		}

		void TestTurning()
		{
			SelfTestPrintf("Animatrix turning her about the up axis:\n");

			// The same view with a Yaw of 0 and of 90 in the file, paused, so that only the yaw moves the camera
			AnimatrixConfig turned = baseline;
			turned.stage.camera = ECameraMode::Side;
			turned.stage.viewYaw = Degrees{ 0.0f };
			host.ShowConfig(turned);
			host.Execute(EAnimatrixAction::ViewReset);
			SetPaused(true);
			host.AdvanceFrames(180);
			float azimuth0 = CameraAzimuth();
			float distance0 = CameraHorizontalDistance();

			turned.stage.viewYaw = Degrees{ 90.0f };
			host.ShowConfig(turned);
			SetPaused(true);
			host.AdvanceFrames(180);
			float quarter = AngleDifference(CameraAzimuth(), azimuth0);
			Check(Near(quarter, -90.0f, 0.5f) && Near(CameraHorizontalDistance(), distance0, 0.01f) && Near(Telemetry().viewYaw.degrees, 90.0f, 0.001f),
				"a file with (Stage (Yaw 90)) shows her turned a quarter, the camera a quarter turn clockwise about her at the same distance (azimuth changed %.1f, distance %.3f against %.3f)", quarter, CameraHorizontalDistance(), distance0);

			// Turned and tilted, every camera still looks at her
			int32 uncentred = 0;
			EAnimatrixAction buttons[] = { EAnimatrixAction::CameraSide, EAnimatrixAction::CameraThreeQuarter, EAnimatrixAction::CameraFront, EAnimatrixAction::CameraOrbit };
			turned.stage.viewYaw = Degrees{ 137.0f };
			host.ShowConfig(turned);
			for (auto button : buttons)
			{
				host.Execute(button);
				Drag(0, 100);
				host.AdvanceFrames(180);
				float x, y, z;
				if (!IsTargetCentred(x, y, z)) uncentred++;
			}
			Check(uncentred == 0, "turned 137 degrees and tilted, every camera still looks at her (%d do not)", uncentred);

			Fresh();

			// The buttons turn her 15 degrees a click, and all the way round
			for (int32 i = 0; i < 24; i++) ClickButton(EAnimatrixAction::ViewTurnLeft);
			float afterCircle = Telemetry().viewYaw.degrees;
			ClickButton(EAnimatrixAction::ViewTurnRight);
			float afterBack = Telemetry().viewYaw.degrees;
			Check(Near(afterCircle, 0.0f, 0.001f) && Near(afterBack, 345.0f, 0.001f), "24 clicks of +15 bring her all the way round to 0, and a click of -15 goes to 345 (%.3f, %.3f)", afterCircle, afterBack);
			host.Execute(EAnimatrixAction::ViewReset);

			// The turntable turns her in real time, paused or not
			SetPaused(true);
			host.Execute(EAnimatrixAction::ViewSpin);
			bool isSpinning = Telemetry().isSpinning;
			host.AdvanceFrames(60);
			float spun = Telemetry().viewYaw.degrees;
			host.Execute(EAnimatrixAction::ViewSpin);
			host.AdvanceFrames(30);
			Check(isSpinning && Near(spun, 30.0f, 0.5f) && !Telemetry().isSpinning && Near(Telemetry().viewYaw.degrees, spun, 0.001f), "the turntable turns her 30 degrees in a second though paused, and stops when switched off (%.2f)", spun);
			host.Execute(EAnimatrixAction::ViewReset);
			SetPaused(false);

			// The keys, for as long as they are held
			Hold(KEY_Q, 30);
			float afterQ = Telemetry().viewYaw.degrees;
			host.AdvanceFrames(10);
			bool isStopped = Near(Telemetry().viewYaw.degrees, afterQ, 0.001f);
			Hold(KEY_RIGHT, 30);
			float afterRight = Telemetry().viewYaw.degrees;
			Check(Near(afterQ, 45.0f, 0.5f) && isStopped && Near(AngleDifference(afterRight, 0.0f), 0.0f, 0.5f), "Q turns her 45 degrees in half a second and stops when released, and Right turns her back (%.2f then %.2f)", afterQ, afterRight);

			Hold(KEY_LEFT, 30);
			Hold(KEY_E, 15);
			float afterLeftE = Telemetry().viewYaw.degrees;
			Press(KEY_R);
			Check(Near(afterLeftE, 22.5f, 0.5f) && Near(Telemetry().viewYaw.degrees, 0.0f, 0.001f), "Left and E turn her either way, and R turns her back (%.2f, then %.2f)", afterLeftE, Telemetry().viewYaw.degrees);

			// The mouse, off the panel: across turns her, up and down tilts, and with no button held it does nothing
			Check(!host.IsOverPanel(OFF_PANEL), "the point %d, %d is off the panel", OFF_PANEL.x, OFF_PANEL.y);
			Drag(100, 50);
			MouseEvent me = {};
			me.cursorPos = OFF_PANEL;
			me.dx = 400;
			host.SendMouse(me);
			StageTelemetry t = Telemetry();
			Check(Near(t.viewYaw.degrees, 30.0f, 0.01f) && Near(t.viewPitch.degrees, 15.0f, 0.01f), "dragging 100 pixels across and 50 down turns her 30 degrees and tilts the view 15 (%.2f, %.2f)", t.viewYaw.degrees, t.viewPitch.degrees);
			host.Execute(EAnimatrixAction::ViewReset);

			// Her walk does not know: the same frames cover the same ground, still or turning
			if (Telemetry().hasDoll)
			{
				auto walk = [this](bool isTurning)
				{
					Fresh();
					if (isTurning) host.Execute(EAnimatrixAction::ViewSpin);
					host.Execute(EAnimatrixAction::RestartWalk);
					host.AdvanceFrames(150);
					StageTelemetry r = Telemetry();
					if (isTurning) host.Execute(EAnimatrixAction::ViewSpin);
					return r;
				};

				walk(false); // from standing she accelerates, so the first walk is not the one to compare
				StageTelemetry still = walk(false);
				StageTelemetry turning = walk(true);
				Check(Near(still.distance, turning.distance, 1.0e-4f) && still.steps == turning.steps && turning.viewYaw.degrees > 60.0f, "turning her does not touch her walk: %.4f m and %d steps still, %.4f m and %d steps while she turned %.0f degrees", still.distance, still.steps, turning.distance, turning.steps, turning.viewYaw.degrees);
			}

			Fresh();
		}

		// ---- Playback ----

		void TestPlayback()
		{
			SelfTestPrintf("Animatrix playback, headless, frames of 1/60 s:\n");
			Fresh();

			StageTelemetry t = Telemetry();
			bool hasDoll = t.hasDoll;
			if (!hasDoll)
			{
				SelfTestPrintf("  The doll is not loaded (%s): the timing is checked without it\n", host.DollError());
			}

			// Up to speed first, then a second of frames at 1x and a second of frames at 0.25x
			host.Execute(EAnimatrixAction::TimeScale_1);
			host.Execute(EAnimatrixAction::RestartWalk);
			host.AdvanceFrames(150);
			StageTelemetry start = Telemetry();

			host.AdvanceFrames(60);
			StageTelemetry normal = Telemetry();

			host.Execute(EAnimatrixAction::TimeScale_0_25);
			host.AdvanceFrames(60);
			StageTelemetry slow = Telemetry();

			float normalSeconds = normal.simSeconds - start.simSeconds;
			float slowSeconds = slow.simSeconds - normal.simSeconds;
			float normalMetres = normal.distance - start.distance;
			float slowMetres = slow.distance - normal.distance;
			Check(Near(normalSeconds, 1.0f, 0.001f) && Near(slowSeconds, 0.25f, 0.001f), "60 frames simulate %.4f s at 1x and %.4f s at 0.25x", normalSeconds, slowSeconds);

			if (hasDoll)
			{
				Check(normalMetres > 0.5f && slowMetres < 0.5f * normalMetres, "slow motion travels less: %.3f m at 0.25x, %.3f m at 1x, at %.2f m/s", slowMetres, normalMetres, normal.actualSpeed);
			}
			else
			{
				SelfTestPrintf("  skipped: the distances need the doll\n");
			}

			// Pause and single step
			host.Execute(EAnimatrixAction::TimeScale_1);
			SetPaused(true);
			float before = Telemetry().simSeconds;
			host.AdvanceFrames(10);
			float paused = Telemetry().simSeconds;
			host.Execute(EAnimatrixAction::SingleStep);
			t = Telemetry();
			if (hasDoll)
			{
				Check(paused == before && Near(t.simSeconds - paused, host.Config().playback.fixedStepSeconds, 1.0e-5f), "paused, 10 frames simulate nothing, and a single step simulates %.4f s", t.simSeconds - paused);
			}
			SetPaused(false);

			if (hasDoll)
			{
				// A change of speed takes effect
				host.Execute(EAnimatrixAction::SpeedWalk);
				host.Execute(EAnimatrixAction::RestartWalk);
				host.AdvanceFrames(150);
				StageTelemetry walking = Telemetry();

				host.Execute(EAnimatrixAction::SpeedSprint);
				host.AdvanceFrames(150);
				StageTelemetry running = Telemetry();
				Check(running.actualSpeed > walking.actualSpeed + 1.0f, "a speed change takes effect: %.2f m/s asked 1.4, then %.2f m/s asked 4.5", walking.actualSpeed, running.actualSpeed);
				Check(running.steps > walking.steps, "she keeps stepping: %d steps, then %d", walking.steps, running.steps);

				// The track wraps: a short track, run off its end
				AnimatrixConfig shortTrack = baseline;
				shortTrack.stage.trackLength = 8.0f;
				shortTrack.stage.stepCount = 0;
				shortTrack.playback.speed = 3.2f;
				host.ShowConfig(shortTrack);
				host.AdvanceFrames(240);
				t = Telemetry();
				Check(t.wraps >= 1, "on an 8 m track she is taken back to the start (%d times in 4 s, %.2f m)", t.wraps, t.distance);
			}

			Fresh();
		}

		// ---- Hot reload ----

		void WaitForHotReload(int32 reloadsBefore, int32 timeoutMS)
		{
			// The OS monitor's thread reports the change. This asks for it as each frame does, until the reload or the time out
			for (int32 elapsed = 0; elapsed < timeoutMS && host.HotReloadCount() == reloadsBefore; elapsed += 50)
			{
				OS::SleepUntilAsync(50);
				host.PumpFileChanges();
			}
		}

		void TestHotReload()
		{
			SelfTestPrintf("Animatrix hot reload:\n");

			HString previousPreset = host.PresetPingPath();

			WideFilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(HOT_RELOAD_PRESET, sysPath);

			AnimatrixConfig c = baseline;
			c.name = "Hot reload self-test";
			try
			{
				SaveConfig(sysPath, c);
			}
			catch (IException& ex)
			{
				Check(false, "could write %s: %s", HOT_RELOAD_PRESET, ex.Message());
				return;
			}

			// The OS monitor drops a second change to a file within a second of the first that it reported (rococo.os.win32.inl, EnumerateModifiedFiles), so the new file's events are let go by first
			int32 before = host.HotReloadCount();
			WaitForHotReload(before, 1500);
			bool isShown = host.LoadPreset(HOT_RELOAD_PRESET);

			float newStepSeconds = baseline.walk.stepSeconds + 0.0625f;
			float newSpeed = baseline.walk.speed + 0.25f;
			c.walk.stepSeconds = newStepSeconds;
			c.walk.speed = newSpeed;

			before = host.HotReloadCount();
			SaveConfig(sysPath, c);
			WaitForHotReload(before, 5000);

			Check(isShown && host.HotReloadCount() > before, "saving %s while it is on show reloads it (%d reloads)", HOT_RELOAD_PRESET, host.HotReloadCount() - before);
			Check(host.Config().walk.stepSeconds == newStepSeconds && host.Config().walk.speed == newSpeed, "the reloaded config has StepSeconds %.4f and Speed %.4f", host.Config().walk.stepSeconds, host.Config().walk.speed);

			WalkSettings live;
			if (host.TryGetLiveWalkSettings(live))
			{
				Check(Near(live.stepSeconds, newStepSeconds, 1.0e-6f) && Near(live.speed, newSpeed, 1.0e-6f), "the doll walks with them: StepSeconds %.4f, Speed %.4f", live.stepSeconds, live.speed);
			}
			else
			{
				SelfTestPrintf("  The doll is not loaded, so the live walk is not checked\n");
			}

			// A file with an error is reported and does not replace what is on show
			OS::SleepUntilAsync(1200); // the monitor lets a second change to a file go by within a second of the last
			SaveBadFile(sysPath);
			before = host.HotReloadCount();
			WaitForHotReload(before, 5000);
			Check(host.HotReloadCount() > before && host.Config().walk.speed == newSpeed && *host.Status() != 0, "a saved file with an error is reported and the last good config stays: %s", host.Status());

			IO::TryDeleteFile(sysPath);
			bool isBack = host.LoadPreset(previousPreset);
			Check(isBack, "back to %s", previousPreset.c_str());
		}

		static void SaveBadFile(crwstr sysPath)
		{
			OS::SaveSXMLBySysPath(sysPath, false, [](ISEXMLBuilder& b)
				{
					b.AddDirective("Animatrix");
					b.AddAtomicAttribute("Version", 1);
					b.CloseDirective();
					b.AddDirective("Stage");
					b.AddAtomicAttribute("NoSuchSetting", 1);
					b.CloseDirective();
				});
		}

		// ---- What the platform logs ----

		void TestStatusLine()
		{
			SelfTestPrintf("Animatrix status line:\n");

			platform.graphics.gui.LogMessage("%s", "Animatrix self-test message");
			host.AdvanceFrames(1);
			Check(strstr(host.Status(), "Animatrix self-test message") != nullptr, "a message logged by the platform shows in the status line: %s", host.Status());

			if (host.Config().lighting.skyBox.length() > 0 && *host.DollError() == 0)
			{
				Check(platform.graphics.scene.GetSkyboxCubeId().value != 0 && platform.graphics.scene.GetEnvironmentMap().value != 0, "the sky box %s is both the sky and the environment map", host.Config().lighting.skyBox.c_str());
			}
		}
	};
}

namespace Rococo::Animatrix
{
	int32 RunAnimatrixSelfTests(Platform& platform, IAnimatrixTestHost& host, const AnimatrixOptions& options)
	{
		SelfTest test(platform, host, options);
		return test.Run();
	}
}
