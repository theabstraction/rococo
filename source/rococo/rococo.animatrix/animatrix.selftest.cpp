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
#include <rococo.imaging.h>
#include <rococo.renderer.textures.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <math.h>
#include <stdarg.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Animatrix;
using namespace Rococo::Dolls::IK;
using namespace Rococo::Sex::SEXML;

namespace
{
	constexpr cstr HOT_RELOAD_PRESET = "!animatrix/selftest.hotreload.sexml";
	// Beside the presets and not in the dolls folder: the file monitor of Wine reports nothing from a subfolder, though the monitor asks for the whole tree. Presets with .hotreload. in the name are not offered
	constexpr cstr HOT_RELOAD_DOLL = "!animatrix/selftest.hotreload.doll.sexml";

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
		KEY_B = 0x42,
		KEY_OEM_PLUS = 0xBB,
		KEY_OEM_MINUS = 0xBD,
		KEY_OEM_PERIOD = 0xBE,
		KEY_OEM_4 = 0xDB,     // [
		KEY_OEM_6 = 0xDD      // ]
	};

	// A point of the screen that is not on the panel, which is docked to the right
	constexpr Vec2i OFF_PANEL{ 120, 400 };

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
				if (*host.DollError() == 0 && baseline.doll.skinFoldCount > 0)
				{
					Check(t.foldedSkinBones > 0, "the (SkinFold ...) directives of the doll file fold %d helper bones into their ancestors", t.foldedSkinBones);
				}
				if (options.assets.length() > 0 && *host.DollError() == 0)
				{
					Check(t.texturedSections > 0, "with -assets:%s the folder named by the doll file supplies %d textured sections", options.assets.c_str(), t.texturedSections);
				}
			}

			try
			{
				TestLiveWalk();
				TestConfigFiles();
				TestPresets();
				TestPanelAndKeys();
				TestPropertyPanel();
				TestBones();
				TestTabs();
				TestWalkTuning();
				TestTightropeSlider();
				TestTuningHighlight();
				TestSpeedUnits();
				TestSliderHints();
				TestBalanceTuning();
				TestSaving();
				TestCameras();
				TestTurning();
				TestPlayback();
				TestSlowMotion();
				TestRunToWalk();
				TestPresetBalance();
				//TestHotReload(); // disabled in automated test sessions, it is too slow
				//TestDollFile(); // disabled in automated test sessions, it is too slow
				TestLighting();
				TestStageMaterials();
				TestStatusLine();
				TestFaceCustomization();
				TestWeaponsMode();
				TestClothMode();
				TestShoeDesign();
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
			host.Execute(EAnimatrixAction::TabStage);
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

		// A click with the left button at the fraction 0 to 1 along the slot of the slider of the setting, then a frame, in which the panel reads the slider
		bool ClickSlider(EAnimatrixSetting setting, float fraction)
		{
			Vec2i point;
			if (!host.TryGetSliderPoint(setting, fraction, point))
			{
				return false;
			}

			MouseEvent me = {};
			me.cursorPos = point;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LUp;
			host.SendMouse(me);
			host.AdvanceFrames(1);
			return true;
		}

		// A move of the mouse, no button, to the point
		void MoveMouse(Vec2i p)
		{
			MouseEvent me = {};
			me.cursorPos = p;
			host.SendMouse(me);
		}

		// The cursor over the middle of the slider of the tuning. False if its tab is not on show
		bool HoverTuning(EWalkTuning tuning)
		{
			Vec2i point;
			if (!host.TryGetTuningSliderPoint(tuning, 0.5f, point))
			{
				return false;
			}
			MoveMouse(point);
			return true;
		}

		// A click with the left button at the fraction 0 to 1 along the slider of the tuning, then a frame, in which the panel reads the slider
		bool ClickTuningSlider(EWalkTuning tuning, float fraction)
		{
			Vec2i point;
			if (!host.TryGetTuningSliderPoint(tuning, fraction, point))
			{
				return false;
			}

			MouseEvent me = {};
			me.cursorPos = point;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LUp;
			host.SendMouse(me);
			host.AdvanceFrames(1);
			return true;
		}

		static EAnimatrixAction TabAction(EPanelTab tab)
		{
			switch (tab)
			{
			case EPanelTab::Walk: return EAnimatrixAction::TabWalk;
			case EPanelTab::Run: return EAnimatrixAction::TabRun;
			case EPanelTab::Body: return EAnimatrixAction::TabBody;
			default: return EAnimatrixAction::TabStage;
			}
		}

		// A click on the tab, and a frame, in which GR lays out its page
		bool ClickTab(EPanelTab tab)
		{
			bool isClicked = ClickButton(TabAction(tab));
			host.AdvanceFrames(1);
			return isClicked && host.SelectedTab() == tab;
		}

		// The triangles of the bone mesh by part: how many, the centre of those of the lit bones, and the highest point of the guide
		struct MeshParts
		{
			int32 bones = 0;
			int32 lit = 0;
			int32 guide = 0;
			Vec3 litCentre{ 0, 0, 0 };
			float guideTop = -1.0e9f;
		};

		MeshParts ReadMeshParts() const
		{
			MeshParts parts;
			Vec3 litSum{ 0, 0, 0 };
			int32 n = host.BoneMeshTriangleCount();
			for (int32 i = 0; i < n; i++)
			{
				Vec3 a, b, c;
				if (!host.TryGetBoneMeshTriangle(i, a, b, c)) continue;
				switch (host.BoneMeshTrianglePart(i))
				{
				case EBoneMeshPart::HighlightedBone:
					parts.lit++;
					litSum = litSum + a + b + c;
					break;
				case EBoneMeshPart::Guide:
					parts.guide++;
					parts.guideTop = max(parts.guideTop, max(a.z, max(b.z, c.z)));
					break;
				default:
					parts.bones++;
					break;
				}
			}
			if (parts.lit > 0) parts.litCentre = litSum * (1.0f / (3.0f * parts.lit));
			return parts;
		}

		// How far the guide reaches along the direction, from its nearest point to its furthest. 0 with no guide
		float GuideReach(cr_vec3 direction) const
		{
			float lo = 1.0e9f, hi = -1.0e9f;
			int32 n = host.BoneMeshTriangleCount();
			for (int32 i = 0; i < n; i++)
			{
				Vec3 v[3];
				if (host.BoneMeshTrianglePart(i) != EBoneMeshPart::Guide || !host.TryGetBoneMeshTriangle(i, v[0], v[1], v[2])) continue;
				for (auto& p : v)
				{
					float d = Dot(p, direction);
					lo = min(lo, d);
					hi = max(hi, d);
				}
			}
			return hi > lo ? hi - lo : 0.0f;
		}

		// Her heading as a unit vector on the floor
		Vec3 HeadingDirection()
		{
			Radians h = Telemetry().heading;
			return Vec3{ Cos(h), Sin(h), 0 };
		}

		// The average of how far her pelvis is ahead of her ankles over the frames
		float AveragePelvisAhead(int32 frames)
		{
			float sum = 0;
			for (int32 i = 0; i < frames; i++)
			{
				host.AdvanceFrames(1);
				sum += Telemetry().pelvisAhead;
			}
			return sum / (float)frames;
		}

		// The highest the soles of her feet go above the floor over the frames
		float HighestSole(int32 frames)
		{
			float highest = -1.0e9f;
			for (int32 i = 0; i < frames; i++)
			{
				host.AdvanceFrames(1);
				StageTelemetry t = Telemetry();
				highest = max(highest, max(t.leftFootHeight, t.rightFootHeight));
			}
			return highest;
		}

		// The mean of the corners of the triangles of the bone mesh, or false if it has none
		bool TryGetBoneMeshCentre(Vec3& v) const
		{
			int32 n = host.BoneMeshTriangleCount();
			Vec3 sum{ 0, 0, 0 };
			for (int32 i = 0; i < n; i++)
			{
				Vec3 a, b, c;
				if (!host.TryGetBoneMeshTriangle(i, a, b, c)) return false;
				sum = sum + a + b + c;
			}
			if (n == 0) return false;
			v = sum * (1.0f / (3.0f * n));
			return true;
		}

		// A drag with the right button held, starting off the panel, which turns and tilts the view
		void Drag(int32 dx, int32 dy)
		{
			MouseEvent me = {};
			me.cursorPos = OFF_PANEL;
			me.uButtons.data.buttonFlags = MouseEvent::RDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = 0;
			me.dx = dx;
			me.dy = dy;
			host.SendMouse(me);
			me.dx = 0;
			me.dy = 0;
			me.uButtons.data.buttonFlags = MouseEvent::RUp;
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
			ExpectError("an unknown directive on the first line, which is line 1 and not 0", "(Lightning (KeyIntensity 3))", "Lightning", 1);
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
			catch (IException& ex)
			{
				// The message gives the position as "(line L pos P)", both counted from 1, as an editor counts them. A line of 0 or less is not checked
				char want[32];
				SafeFormat(want, "line %d ", line);
				bool isAtLine = line <= 0 || strstr(ex.Message(), want) != nullptr;
				Check(isAtLine && strstr(ex.Message(), mustMention) != nullptr, "%s is an error%s: %s", what, line > 0 ? " at its line" : "", ex.Message());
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

			// A preset that cannot be loaded throws, and leaves the one on show where it is
			bool threw = false;
			HString loadError;
			try
			{
				host.LoadPreset("!animatrix/there.is.no.such.preset.sexml");
			}
			catch (IException& ex)
			{
				threw = true;
				loadError = ex.Message();
			}
			Check(threw && Eq(first.c_str(), host.PresetPingPath()) && strstr(loadError.c_str(), "there.is.no.such.preset") != nullptr, "a missing preset is refused with an exception: %s", loadError.c_str());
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

		// ---- The property panel on the right ----

		void TestPropertyPanel()
		{
			SelfTestPrintf("Animatrix property panel:\n");
			Fresh();
			host.AdvanceFrames(2);

			Vec2i span;
			GuiRect rect;
			host.GetPanelLayout(span, rect);
			Check(span.x > 0 && span.y > 0 && rect.right == span.x && rect.top == 0 && rect.bottom == span.y && rect.left > span.x / 3,
				"the panel is docked to the right of the screen and is as tall as it: %d, %d to %d, %d of %d x %d", rect.left, rect.top, rect.right, rect.bottom, span.x, span.y);
			Check(!host.IsOverPanel(OFF_PANEL) && host.IsOverPanel(Vec2i{ span.x - 10, span.y / 2 }), "the left of the screen is the view and the right is the panel");

			// The sliders, clicked where the panel shows them
			bool isTransparencyClicked = ClickSlider(EAnimatrixSetting::BodyTransparency, 0.5f);
			float half = Telemetry().bodyTransparency;
			bool isClear = ClickSlider(EAnimatrixSetting::BodyTransparency, 1.0f);
			float clear = Telemetry().bodyTransparency;
			bool isOpaque = ClickSlider(EAnimatrixSetting::BodyTransparency, 0.0f);
			float opaque = Telemetry().bodyTransparency;
			Check(isTransparencyClicked && isClear && isOpaque && Near(half, 0.5f, 0.03f) && Near(clear, 1.0f, 0.001f) && opaque == 0.0f,
				"clicks on the Body Transparency slider set it to %.0f%%, %.0f%% and %.0f%%", 100.0f * half, 100.0f * clear, 100.0f * opaque);

			bool isSlowest = ClickSlider(EAnimatrixSetting::TimeScale, 0.0f);
			float slowest = Telemetry().timeScale;
			bool isFastest = ClickSlider(EAnimatrixSetting::TimeScale, 1.0f);
			float fastest = Telemetry().timeScale;
			Check(isSlowest && isFastest && Near(slowest, 0.05f, 0.001f) && Near(fastest, 2.0f, 0.001f), "the ends of the Time scale slider give x%.2f and x%.2f", slowest, fastest);

			bool isSpeed = ClickSlider(EAnimatrixSetting::Speed, 0.5f);
			float speed = Telemetry().targetSpeed;
			Check(isSpeed && Near(speed, 3.0f, 0.15f), "the middle of the Speed slider asks for %.2f m/s", speed);

			// A slider follows what the buttons and keys set, rather than putting its own value back
			host.Execute(EAnimatrixAction::TimeScale_0_25);
			host.Execute(EAnimatrixAction::SpeedWalk);
			host.AdvanceFrames(2);
			Check(Near(Telemetry().timeScale, 0.25f, 0.001f) && Near(Telemetry().targetSpeed, 1.4f, 0.001f), "the sliders follow 0.25x and Walk set by the buttons (x%.2f, %.2f m/s)", Telemetry().timeScale, Telemetry().targetSpeed);

			// The settings clamp
			host.SetSetting(EAnimatrixSetting::BodyTransparency, 1.7f);
			float high = Telemetry().bodyTransparency;
			host.SetSetting(EAnimatrixSetting::BodyTransparency, -0.3f);
			Check(high == 1.0f && Telemetry().bodyTransparency == 0.0f, "body transparency is clamped to 0 to 1 (%.2f, %.2f)", high, Telemetry().bodyTransparency);

			// Show Bones, by its button and by B
			bool shown = Telemetry().showBones;
			bool isBonesClicked = ClickButton(EAnimatrixAction::ToggleBones);
			bool clicked = Telemetry().showBones;
			Press(KEY_B);
			Check(isBonesClicked && clicked != shown && Telemetry().showBones == shown, "Show Bones, clicked and then B, turns the bones off and on again");

			// Saved and loaded with the preset
			AnimatrixConfig shownConfig = baseline;
			shownConfig.display.bodyTransparency = 0.4f;
			shownConfig.display.showBones = false;
			host.ShowConfig(shownConfig);
			StageTelemetry t = Telemetry();
			Check(Near(t.bodyTransparency, 0.4f, 0.0001f) && !t.showBones && !t.areBonesDrawn, "a preset with (Display (BodyTransparency 0.4) (ShowBones false)) shows %.2f with the bones %s", t.bodyTransparency, t.showBones ? "on" : "off");

			HString text;
			FormatToString(shownConfig, text);
			try
			{
				AnimatrixConfig parsed;
				ParseConfig("display", text, parsed);
				Check(Near(parsed.display.bodyTransparency, 0.4f, 0.0001f) && !parsed.display.showBones, "the Display directive is written and read back");
			}
			catch (IException& ex)
			{
				Check(false, "the Display directive is written and read back: %s", ex.Message());
			}

			Fresh();
		}

		// ---- The bones in her body ----

		void TestBones()
		{
			SelfTestPrintf("Animatrix bones:\n");
			Fresh();
			host.Execute(EAnimatrixAction::SpeedWalk);
			host.AdvanceFrames(2);

			StageTelemetry t = Telemetry();
			Check(t.bodyTransparency == 0.0f && !t.areBonesDrawn && host.BoneMeshTriangleCount() == 0, "an opaque body draws no bones, as before the bones were added");
			if (!t.hasDoll)
			{
				Check(t.boneSegments == 0, "with no doll there are no bones");
				return;
			}

			host.SetSetting(EAnimatrixSetting::BodyTransparency, 0.5f);
			host.AdvanceFrames(1);
			t = Telemetry();
			int32 triangles = host.BoneMeshTriangleCount();
			SelfTestPrintf("  %d of the %d bones of her skeleton drawn, in %d triangles\n", t.boneSegments, t.skeletonBones, triangles);
			Check(t.areBonesDrawn && t.boneSegments > 8 && t.boneSegments < t.skeletonBones && triangles >= 16 * t.boneSegments,
				"half transparent, she shows %d bones, fewer than the %d of her skeleton, as the helpers are left out, in %d triangles", t.boneSegments, t.skeletonBones, triangles);

			// The bones stand on the floor and are as tall as she is
			Vec3 lo{ 1.0e9f, 1.0e9f, 1.0e9f }, hi{ -1.0e9f, -1.0e9f, -1.0e9f };
			for (int32 i = 0; i < triangles; i++)
			{
				Vec3 c[3];
				if (!host.TryGetBoneMeshTriangle(i, c[0], c[1], c[2])) continue;
				for (auto& v : c)
				{
					lo = Vec3{ min(lo.x, v.x), min(lo.y, v.y), min(lo.z, v.z) };
					hi = Vec3{ max(hi.x, v.x), max(hi.y, v.y), max(hi.z, v.z) };
				}
			}
			float floor = host.Config().stage.floorHeight;
			Check(lo.z > floor - 0.1f && lo.z < floor + 0.3f && hi.z - lo.z > 0.8f && hi.z - lo.z < 2.5f && hi.x - lo.x < 2.0f && hi.y - lo.y < 2.5f,
				"the bones span %.2f to %.2f m up from a floor at %.2f, %.2f x %.2f m across", lo.z, hi.z, floor, hi.x - lo.x, hi.y - lo.y);

			// They follow her as she walks, stay still while she is paused and follow a single step
			Vec3 start, walked, paused, stepped;
			bool hasStart = TryGetBoneMeshCentre(start);
			host.AdvanceFrames(5);
			bool hasWalked = TryGetBoneMeshCentre(walked);
			Check(hasStart && hasWalked && LengthSq(walked - start) > 1.0e-8f, "the bones move with her as she walks (%.4f m)", Length(walked - start));

			SetPaused(true);
			host.AdvanceFrames(1);
			int64 builds = Telemetry().boneMeshBuilds;
			bool hasPaused = TryGetBoneMeshCentre(paused);
			host.AdvanceFrames(3);
			Vec3 still;
			bool hasStill = TryGetBoneMeshCentre(still);
			Check(hasPaused && hasStill && LengthSq(still - paused) == 0 && Telemetry().boneMeshBuilds == builds, "paused, the bones are not rebuilt and do not move");

			Press(KEY_OEM_PERIOD);
			bool hasStepped = TryGetBoneMeshCentre(stepped);
			Check(hasStepped && LengthSq(stepped - paused) > 1.0e-10f && Telemetry().boneMeshBuilds > builds, "a single step moves the bones with her (%.5f m)", Length(stepped - paused));
			SetPaused(false);

			// Invisible, only the bones show
			host.SetSetting(EAnimatrixSetting::BodyTransparency, 1.0f);
			host.AdvanceFrames(1);
			Check(Telemetry().areBonesDrawn && host.BoneMeshTriangleCount() == triangles, "at 100%% the body is gone and the bones are still drawn");

			host.Execute(EAnimatrixAction::ToggleBones);
			bool isHidden = !Telemetry().areBonesDrawn && host.BoneMeshTriangleCount() == 0;
			host.Execute(EAnimatrixAction::ToggleBones);
			host.AdvanceFrames(1);
			Check(isHidden && Telemetry().areBonesDrawn && host.BoneMeshTriangleCount() == triangles, "Show Bones takes the bones out and puts them back");

			host.SetSetting(EAnimatrixSetting::BodyTransparency, 0.0f);
			Check(!Telemetry().areBonesDrawn && host.BoneMeshTriangleCount() == 0, "back to opaque, the bones go");
			Fresh();
		}

		// ---- The tabs of the panel ----

		void TestTabs()
		{
			SelfTestPrintf("Animatrix tabs:\n");
			Fresh();
			host.AdvanceFrames(1);

			Vec2i point;
			Vec2i centre;
			Check(host.SelectedTab() == EPanelTab::Stage && host.TryGetButtonCentre(EAnimatrixAction::CameraFront, centre) && !host.TryGetTuningSliderPoint(EWalkTuning::StepSeconds, 0.5f, point),
				"the panel opens on the Stage tab, with the camera and without the sliders of the walk");

			Vec2i span;
			GuiRect panelRect;
			host.GetPanelLayout(span, panelRect);

			const EPanelTab tabs[] = { EPanelTab::Walk, EPanelTab::Run, EPanelTab::Body };
			for (EPanelTab tab : tabs)
			{
				bool isSelected = ClickTab(tab);
				int32 onTab = 0, shown = 0, misplaced = 0, wrong = 0;
				for (int32 i = 0; i < (int32)EWalkTuning::Count; i++)
				{
					EWalkTuning tuning = (EWalkTuning)i;
					bool isOnTab = GetWalkTuning(tuning).tab == tab;
					Vec2i lo {0,0}, hi{0,0};
					bool isShown = host.TryGetTuningSliderPoint(tuning, 0.0f, lo) && host.TryGetTuningSliderPoint(tuning, 1.0f, hi);
					if (isOnTab) onTab++;
					if (isShown) shown++;
					if (isShown != isOnTab) wrong++;

					// Not clipped: the whole slot is on the panel and on the screen
					if (isShown && !(lo.x >= panelRect.left && hi.x < panelRect.right && lo.y > panelRect.top && lo.y < panelRect.bottom && hi.x < span.x && lo.y < span.y))
					{
						misplaced++;
					}
				}

				bool isBarOnShow = host.TryGetSliderPoint(EAnimatrixSetting::BodyTransparency, 0.5f, point) && host.TryGetSliderPoint(EAnimatrixSetting::Speed, 0.5f, point) && host.TryGetSliderPoint(EAnimatrixSetting::TimeScale, 0.5f, point) &&
					host.TryGetButtonCentre(EAnimatrixAction::PauseResume, centre) && host.TryGetButtonCentre(EAnimatrixAction::SpeedSprint, centre) && host.TryGetButtonCentre(EAnimatrixAction::ToggleBones, centre);
				bool isStageHidden = !host.TryGetButtonCentre(EAnimatrixAction::CameraFront, centre);
				bool hasReset = host.TryGetButtonCentre(EAnimatrixAction::ResetWalk, centre) && host.TryGetButtonCentre(EAnimatrixAction::SaveConfig, centre);

				Check(isSelected && onTab >= 8 && shown == onTab && wrong == 0 && misplaced == 0 && isBarOnShow && isStageHidden && hasReset,
					"tab %d shows its %d sliders and no others, each whole within the panel on a %d x %d screen, with the play, gait, speed, time scale and transparency still on show, and Reset and Save", (int32)tab, shown, span.x, span.y);
			}

			bool isBack = ClickTab(EPanelTab::Stage);
			Check(isBack && host.TryGetButtonCentre(EAnimatrixAction::CameraFront, centre) && !host.TryGetTuningSliderPoint(EWalkTuning::RunSpeed, 0.5f, point), "the Stage tab comes back, with the camera");
			Fresh();
		}

		// ---- The sliders of the walk, the run and the sprint ----

		// ---- Tightrope on the Walk tab: a slider from each leg on its own line, 0, to one foot directly in front of the other, 1 ----
		void TestTightropeSlider()
		{
			SelfTestPrintf("Animatrix tightrope slider:\n");
			Fresh();
			host.AdvanceFrames(1);

			const WalkTuningSpec& spec = GetWalkTuning(EWalkTuning::Tightrope);
			Check(spec.tab == EPanelTab::Walk && Eq(spec.label, "Tightrope") && spec.minValue == 0 && spec.maxValue == 1.0f && baseline.walk.tightrope == 0,
				"the Walk tab has a %s slider from %g to %g, and the preset has it at %g, each leg on its own line", spec.label, spec.minValue, spec.maxValue, baseline.walk.tightrope);

			// A click at the top of the slider puts her feet on one line, live, and keeps it in the config
			WalkSettings live;
			bool isClicked = ClickTab(EPanelTab::Walk) && ClickTuningSlider(EWalkTuning::Tightrope, 1.0f);
			bool hasLive = host.TryGetLiveWalkSettings(live);
			Check(isClicked && host.Config().walk.tightrope == 1.0f && (!hasLive || live.tightrope == 1.0f), "a click at the top of Tightrope sets it to %.2f, live and in the config", host.Config().walk.tightrope);

			// The walk goes on with it, and a stop leaves her standing
			if (Telemetry().hasDoll)
			{
				host.Execute(EAnimatrixAction::SpeedWalk);
				host.AdvanceFrames(30);
				int32 stepsBefore = Telemetry().steps;
				host.AdvanceFrames(240);
				StageTelemetry walking = Telemetry();
				Check(walking.steps > stepsBefore + 2 && walking.pelvisDrop < 0.12f, "she walks on the tightrope, %d steps in 4 s, her pelvis dropped %.0f mm", walking.steps - stepsBefore, 1000.0f * walking.pelvisDrop);

				host.Execute(EAnimatrixAction::SpeedIdle);
				host.AdvanceFrames(480);
				Check(Telemetry().walkState == (int32)Rococo::Dolls::EWalkState::Standing, "and she stands again when she stops (state %d)", Telemetry().walkState);
			}

			// Save writes it, and Reset to preset takes it back
			{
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

					WideFilePath sysPath;
					platform.os.installation.ConvertPingPathToSysPath(savedPing, sysPath);
					IO::TryDeleteFile(sysPath);
				}
				Check(isLoaded && saved.walk.tightrope == 1.0f, "Save writes Tightrope to %s, and it loads back as %g", savedPing.c_str(), saved.walk.tightrope);
			}

			bool isReset = ClickButton(EAnimatrixAction::ResetWalk);
			hasLive = host.TryGetLiveWalkSettings(live);
			Check(isReset && host.Config().walk.tightrope == 0 && (!hasLive || live.tightrope == 0), "Reset to preset puts Tightrope back to 0");
			Fresh();
		}

		void TestWalkTuning()
		{
			SelfTestPrintf("Animatrix walk sliders:\n");
			Fresh();
			host.AdvanceFrames(1);

			// Every slider is a walk parameter, and the preset's values are within the ranges of the sliders
			{
				int32 resolved = 0, outside = 0;
				for (int32 i = 0; i < (int32)EWalkTuning::Count; i++)
				{
					try
					{
						EWalkTuning tuning = (EWalkTuning)i;
						auto& spec = GetWalkTuning(tuning);
						[[maybe_unused]] int32 index = WalkTuningParameterIndex(tuning);
						resolved++;
						float value = GetWalkTuningValue(baseline.walk, tuning);
						if (value < spec.minValue || value > spec.maxValue)
						{
							outside++;
							SelfTestPrintf("  %s of the preset, %g, is outside the slider's %g to %g\n", spec.label, value, spec.minValue, spec.maxValue);
						}
					}
					catch (IException& ex)
					{
						SelfTestPrintf("  tuning %d: %s\n", i, ex.Message());
					}
				}
				Check(resolved == (int32)EWalkTuning::Count && outside == 0, "all %d sliders are walk parameters, and the preset's values are within their ranges (%d outside)", resolved, outside);
			}

			// Clicks on the sliders of each tab set the walk of the doll live
			WalkSettings live;
			bool isLift = ClickTab(EPanelTab::Walk) && ClickTuningSlider(EWalkTuning::LiftMetres, 0.5f);
			float lift = host.TryGetLiveWalkSettings(live) ? live.liftMetres : host.Config().walk.liftMetres;
			bool isRunSpeed = ClickTab(EPanelTab::Run) && ClickTuningSlider(EWalkTuning::RunSpeed, 1.0f);
			float runSpeed = host.TryGetLiveWalkSettings(live) ? live.runSpeed : host.Config().walk.runSpeed;
			bool isArms = ClickTab(EPanelTab::Body) && ClickTuningSlider(EWalkTuning::ArmSwingMetres, 0.0f);
			float armSwing = host.TryGetLiveWalkSettings(live) ? live.armSwingMetres : host.Config().walk.armSwingMetres;
			Check(isLift && isRunSpeed && isArms && Near(lift, 0.15f, 0.006f) && Near(runSpeed, 9.0f, 0.001f) && armSwing == 0,
				"clicks on Step lift, Top run speed and Arm swing set the walk live: lift %.3f m, run %.1f m/s, arm swing %.3f m", lift, runSpeed, armSwing);

			if (host.TryGetLiveWalkSettings(live))
			{
				cstr diff = FindWalkDifference(live, host.Config().walk);
				Check(diff == nullptr, "the doll walks with the walk the panel shows%s%s", diff ? ", but differs in " : "", diff ? diff : "");
			}

			// The flight of the run gives way to a short run step, as the walker needs a foot down between flights
			host.SetWalkTuning(EWalkTuning::RunStepSeconds, 0.2f);
			host.SetWalkTuning(EWalkTuning::RunFlightSeconds, 0.3f);
			WalkSettings shown = host.Config().walk;
			Check(Near(shown.runStepSeconds, 0.2f, 0.0001f) && 2.0f * shown.runFlightSeconds < shown.runStepSeconds - 0.05f && strstr(host.Status(), "refused") == nullptr,
				"a run step of %.2f s holds the flight to %.3f s, which the walker takes (%s)", shown.runStepSeconds, shown.runFlightSeconds, host.Status());

			// A value out of range is clamped to the slider
			host.SetWalkTuning(EWalkTuning::ToeOffPitch, 500.0f);
			Check(Near(host.Config().walk.toeOffPitch.degrees, GetWalkTuning(EWalkTuning::ToeOffPitch).maxValue, 0.001f), "Toe off of 500 degrees is clamped to %.0f", host.Config().walk.toeOffPitch.degrees);

			// Save keeps the slider edits
			{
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

					WideFilePath sysPath;
					platform.os.installation.ConvertPingPathToSysPath(savedPing, sysPath);
					IO::TryDeleteFile(sysPath);
				}

				cstr diff = isLoaded ? FindWalkDifference(saved.walk, host.Config().walk) : "not loaded";
				Check(isLoaded && diff == nullptr && Near(saved.walk.liftMetres, lift, 0.0001f) && Near(saved.walk.runSpeed, 9.0f, 0.0001f),
					"Save writes the slider edits to %s, and they load back (lift %.3f m, run %.1f m/s)%s%s", savedPing.c_str(), saved.walk.liftMetres, saved.walk.runSpeed, diff ? ": differs in " : "", diff ? diff : "");
			}

			// Reset to preset, clicked on the tab, takes the walk back to the preset's, live
			{
				Vec2i centre;
				bool isClicked = host.TryGetButtonCentre(EAnimatrixAction::ResetWalk, centre) && ClickButton(EAnimatrixAction::ResetWalk);
				cstr diff = FindWalkDifference(host.Config().walk, baseline.walk);
				cstr liveDiff = host.TryGetLiveWalkSettings(live) ? FindWalkDifference(live, baseline.walk) : nullptr;
				Check(isClicked && diff == nullptr && liveDiff == nullptr, "Reset to preset puts back the preset's walk%s%s", diff ? ", but not " : "", diff ? diff : "");
			}

			if (!Telemetry().hasDoll)
			{
				Fresh();
				return;
			}

			// The walk changes as the sliders do, mid stride, without a restart: a higher step lift raises her feet higher
			host.Execute(EAnimatrixAction::SpeedWalk);
			host.AdvanceFrames(30);
			host.SetWalkTuning(EWalkTuning::LiftMetres, 0.02f);
			host.AdvanceFrames(20);
			float lowLift = HighestSole(60);
			StageTelemetry before = Telemetry();
			host.SetWalkTuning(EWalkTuning::LiftMetres, 0.25f);
			StageTelemetry after = Telemetry();
			host.AdvanceFrames(20);
			float highLift = HighestSole(60);
			Check(after.simSeconds == before.simSeconds && after.steps == before.steps && after.walkState == before.walkState, "a slider changes the walk without restarting it (%.2f s, %d steps)", after.simSeconds, after.steps);
			Check(highLift > lowLift + 0.08f, "Step lift 0.25 m raises her soles to %.3f m, from %.3f m at 0.02 m", highLift, lowLift);

			// Sprinting: the top run speed, with a stride long enough, sets how fast she goes
			host.Execute(EAnimatrixAction::ResetWalk);
			host.Execute(EAnimatrixAction::SpeedSprint);
			host.SetWalkTuning(EWalkTuning::RunMaxStepMetres, 2.2f);
			host.SetWalkTuning(EWalkTuning::RunSpeed, 2.5f);
			host.AdvanceFrames(90);
			float slow = Telemetry().actualSpeed;
			host.SetWalkTuning(EWalkTuning::RunSpeed, 4.5f);
			host.AdvanceFrames(90);
			float fast = Telemetry().actualSpeed;
			Check(slow < 2.8f && fast > slow + 1.0f && Telemetry().runBlend > 0.9f, "asked to sprint, a top run speed of 2.5 m/s holds her to %.2f m/s, and 4.5 m/s lets her reach %.2f m/s, running (%.2f)", slow, fast, Telemetry().runBlend);

			Fresh();
		}

		// ---- The bones a slider moves, and its guide ----

		void TestTuningHighlight()
		{
			SelfTestPrintf("Animatrix slider highlights:\n");
			Fresh();
			MoveMouse(OFF_PANEL);
			if (!Telemetry().hasDoll)
			{
				ClickTab(EPanelTab::Walk);
				bool isHovered = HoverTuning(EWalkTuning::LiftMetres);
				Check(isHovered && Telemetry().guideTriangles == 0 && host.BoneMeshTriangleCount() == 0, "with no doll a slider lights nothing");
				Fresh();
				return;
			}

			host.Execute(EAnimatrixAction::SpeedWalk);
			host.SetSetting(EAnimatrixSetting::BodyTransparency, 0.5f);
			host.AdvanceFrames(10);
			SetPaused(true);
			host.AdvanceFrames(1);

			StageTelemetry t = Telemetry();
			MeshParts parts = ReadMeshParts();
			Check(t.tuning == EWalkTuning::None && parts.lit == 0 && parts.guide == 0 && parts.bones > 0, "with no slider active the bones are plain, with no guide");

			// Hovered, Step lift lights the shins and feet, fewer than all of her bones, and draws the arcs of the swinging feet, paused as she is
			ClickTab(EPanelTab::Walk);
			bool isHovered = HoverTuning(EWalkTuning::LiftMetres);
			t = Telemetry();
			MeshParts legs = ReadMeshParts();
			Check(isHovered && t.tuning == EWalkTuning::LiftMetres && t.highlightedSegments > 0 && t.highlightedSegments < t.boneSegments && legs.lit > 0 && legs.guide > 0 && legs.guide == t.guideTriangles,
				"hovering Step lift lights %d of the %d bones drawn and draws a guide of %d triangles", t.highlightedSegments, t.boneSegments, t.guideTriangles);

			// The guide follows the slider at once, paused
			float simSeconds = t.simSeconds;
			int64 builds = t.boneMeshBuilds;
			host.SetWalkTuning(EWalkTuning::LiftMetres, 0.05f);
			float lowTop = ReadMeshParts().guideTop;
			host.SetWalkTuning(EWalkTuning::LiftMetres, 0.25f);
			float highTop = ReadMeshParts().guideTop;
			t = Telemetry();
			Check(t.isPaused && t.simSeconds == simSeconds && t.boneMeshBuilds > builds && highTop > lowTop + 0.15f, "paused, raising Step lift from 0.05 to 0.25 m raises the top of its arcs from %.3f to %.3f m", lowTop, highTop);

			// The arms light higher up her, and other bones
			ClickTab(EPanelTab::Body);
			HoverTuning(EWalkTuning::ArmSwingMetres);
			t = Telemetry();
			MeshParts arms = ReadMeshParts();
			Check(t.tuning == EWalkTuning::ArmSwingMetres && arms.lit > 0 && arms.guide > 0 && arms.litCentre.z > legs.litCentre.z + 0.4f && t.highlightedSegments < t.boneSegments,
				"hovering Arm swing lights %d bones centred %.2f m up, above the legs' %.2f m, with its arcs", t.highlightedSegments, arms.litCentre.z, legs.litCentre.z);

			// The run's lean lights the spine and pelvis, and a slider with no guide lights bones alone
			ClickTab(EPanelTab::Run);
			HoverTuning(EWalkTuning::RunLean);
			t = Telemetry();
			MeshParts spine = ReadMeshParts();
			Check(t.tuning == EWalkTuning::RunLean && spine.lit > 0 && spine.guide > 0 && spine.litCentre.z > legs.litCentre.z + 0.2f && Length(spine.litCentre - arms.litCentre) > 0.05f,
				"hovering Run lean lights the torso, centred %.2f m up, and draws the lean", spine.litCentre.z);

			HoverTuning(EWalkTuning::RunThresholdSpeed);
			t = Telemetry();
			Check(t.tuning == EWalkTuning::RunThresholdSpeed && t.highlightedSegments > 0 && t.guideTriangles == 0 && ReadMeshParts().guide == 0, "hovering Run above lights the legs, and has no guide");

			// A drag keeps the slider active while the cursor is off the panel, until the button comes up
			ClickTab(EPanelTab::Walk);
			{
				Vec2i point;
				bool hasPoint = host.TryGetTuningSliderPoint(EWalkTuning::LiftMetres, 0.5f, point);
				MouseEvent me = {};
				me.cursorPos = point;
				host.SendMouse(me);
				me.uButtons.data.buttonFlags = MouseEvent::LDown;
				host.SendMouse(me);
				me.uButtons.data.buttonFlags = 0;
				me.cursorPos = OFF_PANEL;
				host.SendMouse(me);
				host.AdvanceFrames(1);
				t = Telemetry();
				bool isHeld = t.tuning == EWalkTuning::LiftMetres && t.guideTriangles > 0 && t.highlightedSegments > 0;
				me.uButtons.data.buttonFlags = MouseEvent::LUp;
				host.SendMouse(me);
				t = Telemetry();
				parts = ReadMeshParts();
				Check(hasPoint && isHeld && t.tuning == EWalkTuning::None && t.guideTriangles == 0 && t.highlightedSegments == 0 && parts.lit == 0 && parts.guide == 0,
					"dragged off the panel Step lift stays lit, and letting go off the panel clears the highlight and the guide");
			}

			// The cursor moving off the slider clears it
			HoverTuning(EWalkTuning::KneePoleMetres);
			bool isPole = Telemetry().tuning == EWalkTuning::KneePoleMetres && Telemetry().guideTriangles > 0;
			MoveMouse(OFF_PANEL);
			Check(isPole && Telemetry().tuning == EWalkTuning::None && ReadMeshParts().guide == 0, "the highlight goes when the cursor leaves the slider");

			// Opaque, only the guide shows, out of her body
			host.SetSetting(EAnimatrixSetting::BodyTransparency, 0.0f);
			HoverTuning(EWalkTuning::ShiftMetres);
			t = Telemetry();
			parts = ReadMeshParts();
			Check(!t.areBonesDrawn && t.guideTriangles > 0 && parts.guide == host.BoneMeshTriangleCount() && parts.bones == 0 && parts.lit == 0, "with her body opaque, hovering Hip sway draws only its guide, %d triangles", t.guideTriangles);
			MoveMouse(OFF_PANEL);
			Check(host.BoneMeshTriangleCount() == 0, "and nothing once the cursor leaves it");

			// Hiding the panel clears the highlight
			HoverTuning(EWalkTuning::BobMetres);
			bool isBob = Telemetry().tuning == EWalkTuning::BobMetres;
			host.Execute(EAnimatrixAction::TogglePanel);
			bool isCleared = Telemetry().tuning == EWalkTuning::None;
			host.Execute(EAnimatrixAction::TogglePanel);
			MoveMouse(OFF_PANEL);
			Check(isBob && isCleared, "hiding the panel clears the highlight");

			SetPaused(false);
			Fresh();
		}

		// ---- The floating hint box that describes the slider the cursor is over ----

		static bool IsInsideScreen(const GuiRect& r, Vec2i span)
		{
			return r.left > 0 && r.top > 0 && r.right < span.x && r.bottom < span.y && r.right > r.left && r.bottom > r.top;
		}

		static bool AreOverlapped(const GuiRect& a, const GuiRect& b)
		{
			return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
		}

		static bool IsSame(const GuiRect& a, const GuiRect& b)
		{
			return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
		}

		// What the hint box shows for one hovered slider, judged against what it should: its name and its words, wholly on the screen, off the panel and so off the slider, laid out where it was placed, and the tuning
		// that lights her bones is the slider's own
		struct HintJudgement
		{
			int32 hovered = 0;
			int32 shown = 0;
			int32 wrongText = 0;
			int32 offScreen = 0;
			int32 overlapping = 0;
			int32 misplaced = 0;
			int32 truncated = 0;
			int32 outOfStep = 0;
		};

		void JudgeHint(HintJudgement& j, cstr title, cstr text, EWalkTuning tuning)
		{
			Vec2i span;
			GuiRect panelRect;
			host.GetPanelLayout(span, panelRect);

			j.hovered++;
			host.AdvanceFrames(1);

			HintBoxInfo hint;
			if (!host.TryGetHintBox(hint))
			{
				return;
			}

			j.shown++;
			if (!Eq(hint.title, title) || !Eq(hint.text, text) || *hint.title == 0 || *hint.text == 0 || hint.lineCount <= 0) j.wrongText++;
			if (!IsInsideScreen(hint.rect, span)) j.offScreen++;
			if (AreOverlapped(hint.rect, hint.sliderRect) || AreOverlapped(hint.rect, panelRect)) j.overlapping++;
			if (!IsSame(hint.rect, hint.laidOutRect)) j.misplaced++;
			if (hint.isTruncated) j.truncated++;
			if (Telemetry().tuning != tuning) j.outOfStep++;
		}

		// ---- The Speed slider of the top bar, which shows the speed in metres a second and miles an hour ----

		void TestSpeedUnits()
		{
			SelfTestPrintf("Animatrix speed in metres a second and miles an hour:\n");
			Fresh();
			MoveMouse(OFF_PANEL);
			host.AdvanceFrames(2);

			struct SpeedCase { EAnimatrixAction action; cstr name; cstr expected; };
			const SpeedCase cases[] =
			{
				{ EAnimatrixAction::SpeedWalk,   "Walk",   "1.4 m/s (3.1 mph)" },
				{ EAnimatrixAction::SpeedIdle,   "Idle",   "0.0 m/s (0.0 mph)" },
				{ EAnimatrixAction::SpeedJog,    "Jog",    "2.6 m/s (5.8 mph)" },
				{ EAnimatrixAction::SpeedRun,    "Run",    "3.5 m/s (7.8 mph)" },
				{ EAnimatrixAction::SpeedSprint, "Sprint", "4.5 m/s (10.1 mph)" },
			};

			for (auto& c : cases)
			{
				host.Execute(c.action);
				host.AdvanceFrames(2);
				char text[64] = {};
				bool hasText = host.TryGetSpeedSliderText(text, sizeof text);
				Check(hasText && Eq(text, c.expected), "%s asks for %.1f m/s, and the Speed slider shows \"%s\" (expected \"%s\")", c.name, Telemetry().targetSpeed, text, c.expected);
			}

			// The slider itself, dragged to its far end
			bool isEnd = ClickSlider(EAnimatrixSetting::Speed, 1.0f);
			host.AdvanceFrames(2);
			char text[64] = {};
			bool hasText = host.TryGetSpeedSliderText(text, sizeof text);
			Check(isEnd && hasText && Eq(text, "6.0 m/s (13.4 mph)"), "the far end of the Speed slider asks for %.1f m/s, and it shows \"%s\"", Telemetry().targetSpeed, text);

			Fresh();
		}

		void TestSliderHints()
		{
			SelfTestPrintf("Animatrix slider hints:\n");
			Fresh();
			MoveMouse(OFF_PANEL);
			host.AdvanceFrames(2);

			Vec2i span;
			GuiRect panelRect;
			host.GetPanelLayout(span, panelRect);
			HintBoxInfo hint;
			Check(!host.TryGetHintBox(hint), "with the cursor off the sliders there is no hint box");

			// Every slider has a name and words of its own
			int32 blank = 0;
			int32 tooLong = 0;
			for (int32 i = 0; i < (int32)EWalkTuning::Count; i++)
			{
				auto& spec = GetWalkTuning((EWalkTuning)i);
				if (!spec.label || !*spec.label || !spec.hint || !*spec.hint) blank++;
				if (spec.hint && StringLength(spec.hint) > 240) tooLong++;
			}
			for (int32 i = 0; i < (int32)EAnimatrixSetting::Count; i++)
			{
				cstr label = GetSettingLabel((EAnimatrixSetting)i);
				cstr text = GetSettingHint((EAnimatrixSetting)i);
				if (!label || !*label || !text || !*text) blank++;
				if (text && StringLength(text) > 240) tooLong++;
			}
			Check(blank == 0 && tooLong == 0, "all %d sliders of the tabs and %d of the top bar have a name and a description of a sentence or two (%d blank, %d too long)", (int32)EWalkTuning::Count, (int32)EAnimatrixSetting::Count, blank, tooLong);

			// The sliders of the top bar, always on show
			{
				HintJudgement j;
				for (int32 i = 0; i < (int32)EAnimatrixSetting::Count; i++)
				{
					Vec2i point;
					if (host.TryGetSliderPoint((EAnimatrixSetting)i, 0.5f, point))
					{
						MoveMouse(point);
						JudgeHint(j, GetSettingLabel((EAnimatrixSetting)i), GetSettingHint((EAnimatrixSetting)i), EWalkTuning::None);
					}
				}
				Check(j.hovered == (int32)EAnimatrixSetting::Count && j.shown == j.hovered && j.wrongText == 0 && j.offScreen == 0 && j.overlapping == 0 && j.misplaced == 0 && j.truncated == 0 && j.outOfStep == 0,
					"hovering Speed, Time scale and Transparency shows each one's own hint, beside the panel: %d shown of %d, %d wrong, %d off the %d x %d screen, %d over the panel, %d misplaced, %d cut short, %d lighting bones",
					j.shown, j.hovered, j.wrongText, j.offScreen, span.x, span.y, j.overlapping, j.misplaced, j.truncated, j.outOfStep);
			}

			// The sliders of the Walk, Run/Sprint and Torso/Arms tabs, each hovered at its middle: the hint is the slider's, and what lights her bones is the same slider
			{
				const EPanelTab tabs[3] = { EPanelTab::Walk, EPanelTab::Run, EPanelTab::Body };
				int32 perTab[3] = { 0, 0, 0 };
				HintJudgement j;
				for (int32 t = 0; t < 3; t++)
				{
					ClickTab(tabs[t]);
					for (int32 i = 0; i < (int32)EWalkTuning::Count; i++)
					{
						auto& spec = GetWalkTuning((EWalkTuning)i);
						if (spec.tab != tabs[t])
						{
							continue;
						}

						if (HoverTuning((EWalkTuning)i))
						{
							int32 before = j.shown;
							JudgeHint(j, spec.label, spec.hint, (EWalkTuning)i);
							perTab[t] += j.shown - before;
						}
					}
				}
				Check(j.hovered == (int32)EWalkTuning::Count && j.shown == j.hovered && perTab[0] >= 10 && perTab[1] >= 10 && perTab[2] >= 10 && j.wrongText == 0 && j.offScreen == 0 && j.overlapping == 0 && j.misplaced == 0 && j.truncated == 0 && j.outOfStep == 0,
					"hovering each of the %d sliders of the Walk (%d), Run/Sprint (%d) and Torso/Arms (%d) tabs shows its own hint: %d wrong, %d off the screen, %d over the panel or the slider, %d misplaced, %d cut short, %d out of step with the lit bones",
					j.hovered, perTab[0], perTab[1], perTab[2], j.wrongText, j.offScreen, j.overlapping, j.misplaced, j.truncated, j.outOfStep);
			}

			// Anywhere on the row shows it, the name as well as the track, and it stands level with the row
			ClickTab(EPanelTab::Walk);
			if (HoverTuning(EWalkTuning::PelvisForward))
			{
				host.AdvanceFrames(1);
				HintBoxInfo onTrack;
				bool isOnTrack = host.TryGetHintBox(onTrack);
				MoveMouse(Vec2i{ onTrack.sliderRect.left + 8, (onTrack.sliderRect.top + onTrack.sliderRect.bottom) / 2 });
				host.AdvanceFrames(1);
				HintBoxInfo onName;
				bool isOnName = host.TryGetHintBox(onName);
				Check(isOnTrack && isOnName && Eq(onName.title, "Pelvis forward") && IsSame(onTrack.rect, onName.rect) && Telemetry().tuning == EWalkTuning::PelvisForward && onName.rect.top <= onName.sliderRect.top && onName.rect.bottom > onName.sliderRect.top,
					"the hint of Pelvis forward shows over its name as well as its track, %d lines, at y %d to %d beside the row at %d", onName.lineCount, onName.rect.top, onName.rect.bottom, onName.sliderRect.top);
			}
			else
			{
				Check(false, "Pelvis forward has a slider to hover");
			}

			// It is not in the way of a click or a drag: the slider under the cursor works as it always did, with the hint on show
			{
				WalkSettings live;
				bool isClicked = ClickTuningSlider(EWalkTuning::LiftMetres, 0.5f);
				bool isStillShown = host.TryGetHintBox(hint) && Eq(hint.title, "Step lift");
				float lift = host.TryGetLiveWalkSettings(live) ? live.liftMetres : host.Config().walk.liftMetres;
				Check(isClicked && isStillShown && Near(lift, 0.15f, 0.006f), "a click on Step lift with its hint on show sets it to %.3f m, and the hint stays", lift);

				Vec2i from{ 0,0 }, to{ 0,0 };
				bool hasPoints = host.TryGetTuningSliderPoint(EWalkTuning::LiftMetres, 0.1f, from) && host.TryGetTuningSliderPoint(EWalkTuning::LiftMetres, 0.9f, to);
				MouseEvent me = {};
				me.cursorPos = from;
				host.SendMouse(me);
				me.uButtons.data.buttonFlags = MouseEvent::LDown;
				host.SendMouse(me);
				me.uButtons.data.buttonFlags = 0;
				me.cursorPos = to;
				host.SendMouse(me);
				host.AdvanceFrames(2);
				bool isDragShown = host.TryGetHintBox(hint) && Eq(hint.title, "Step lift");
				float dragged = host.TryGetLiveWalkSettings(live) ? live.liftMetres : host.Config().walk.liftMetres;

				// Dragged off the panel the hint stays with the slider, and goes when the button comes up
				me.cursorPos = OFF_PANEL;
				host.SendMouse(me);
				host.AdvanceFrames(1);
				bool isHeld = host.TryGetHintBox(hint) && Eq(hint.title, "Step lift");
				me.uButtons.data.buttonFlags = MouseEvent::LUp;
				host.SendMouse(me);
				bool isGone = !host.TryGetHintBox(hint);
				Check(hasPoints && isDragShown && dragged > lift + 0.03f && isHeld && isGone, "dragging Step lift from 10%% to 90%% moves it from %.3f to %.3f m with its hint on show, which stays when the cursor is dragged off the panel and goes on letting go", lift, dragged);
			}

			// It goes as the cursor leaves the slider, and as the panel is hidden
			HoverTuning(EWalkTuning::CrouchMetres);
			host.AdvanceFrames(1);
			bool isShown = host.TryGetHintBox(hint);
			MoveMouse(OFF_PANEL);
			bool isLeft = !host.TryGetHintBox(hint);
			HoverTuning(EWalkTuning::CrouchMetres);
			host.Execute(EAnimatrixAction::TogglePanel);
			bool isHidden = !host.TryGetHintBox(hint) && host.IsPanelCollapsed();
			host.AdvanceFrames(1);
			bool isStillHidden = !host.TryGetHintBox(hint);
			host.Execute(EAnimatrixAction::TogglePanel);
			MoveMouse(OFF_PANEL);
			host.AdvanceFrames(2); // GR lays the panel out again, which it did not while it was hidden
			Check(isShown && isLeft && isHidden && isStillHidden && !host.TryGetHintBox(hint), "the hint goes when the cursor leaves the slider, and when the panel is hidden");

			Fresh();
		}

		// ---- The balance of her walk: Pelvis forward and Walk lean, on the Walk tab ----

		void TestBalanceTuning()
		{
			SelfTestPrintf("Animatrix balance sliders:\n");
			Fresh();
			MoveMouse(OFF_PANEL);

			// Both on the Walk tab, set live by clicks, and clamped to their sliders
			WalkSettings live;
			bool isPelvis = ClickTab(EPanelTab::Walk) && ClickTuningSlider(EWalkTuning::PelvisForward, 1.0f);
			float forward = host.TryGetLiveWalkSettings(live) ? live.pelvisForwardMetres : host.Config().walk.pelvisForwardMetres;
			bool isLean = ClickTuningSlider(EWalkTuning::WalkLean, 0.0f);
			float lean = host.TryGetLiveWalkSettings(live) ? live.walkLean.degrees : host.Config().walk.walkLean.degrees;
			Check(isPelvis && isLean && Near(forward, 0.2f, 0.001f) && Near(lean, -10.0f, 0.01f) && strstr(host.Status(), "refused") == nullptr,
				"clicks at the ends of Pelvis forward and Walk lean on the Walk tab set the walk live: %+.3f m, %.1f deg", forward, lean);

			host.SetWalkTuning(EWalkTuning::PelvisForward, 5.0f);
			host.SetWalkTuning(EWalkTuning::WalkLean, -90.0f);
			Check(Near(host.Config().walk.pelvisForwardMetres, 0.2f, 0.0001f) && Near(host.Config().walk.walkLean.degrees, -10.0f, 0.0001f),
				"Pelvis forward of 5 m and Walk lean of -90 deg are clamped to %+.3f m and %.1f deg", host.Config().walk.pelvisForwardMetres, host.Config().walk.walkLean.degrees);

			// Save writes them as PelvisForwardMetres and WalkLean, and they load back
			{
				host.SetWalkTuning(EWalkTuning::PelvisForward, 0.065f);
				host.SetWalkTuning(EWalkTuning::WalkLean, 7.5f);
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

					WideFilePath sysPath;
					platform.os.installation.ConvertPingPathToSysPath(savedPing, sysPath);
					IO::TryDeleteFile(sysPath);
				}
				Check(isLoaded && Near(saved.walk.pelvisForwardMetres, 0.065f, 0.0001f) && Near(saved.walk.walkLean.degrees, 7.5f, 0.0001f),
					"Save writes Pelvis forward and Walk lean, and they load back (%+.3f m, %.1f deg)", saved.walk.pelvisForwardMetres, saved.walk.walkLean.degrees);

				host.Execute(EAnimatrixAction::ResetWalk);
				Check(host.Config().walk.pelvisForwardMetres == baseline.walk.pelvisForwardMetres && host.Config().walk.walkLean.degrees == baseline.walk.walkLean.degrees, "Reset to preset puts back the preset's Pelvis forward and Walk lean");
			}

			if (!Telemetry().hasDoll)
			{
				ClickTab(EPanelTab::Walk);
				bool isHovered = HoverTuning(EWalkTuning::PelvisForward);
				Check(isHovered && Telemetry().guideTriangles == 0 && Telemetry().pelvisAhead == 0, "with no doll Pelvis forward lights nothing");
				MoveMouse(OFF_PANEL);
				Fresh();
				return;
			}

			// Walking slowly, Pelvis forward moves her pelvis ahead of her feet by as much
			host.Execute(EAnimatrixAction::SpeedWalk);
			host.SetSetting(EAnimatrixSetting::Speed, 0.3f);
			host.SetWalkTuning(EWalkTuning::PelvisForward, 0.0f);
			host.AdvanceFrames(120);
			float aheadAt0 = AveragePelvisAhead(120);
			host.SetWalkTuning(EWalkTuning::PelvisForward, 0.08f);
			host.AdvanceFrames(30);
			float aheadAt8 = AveragePelvisAhead(120);
			Check(Near(aheadAt8 - aheadAt0, 0.08f, 0.02f) && strstr(host.Status(), "refused") == nullptr && Telemetry().actualSpeed > 0.2f,
				"at 0.3 m/s Pelvis forward +0.08 m puts her pelvis %+.3f m ahead of her ankles on average, from %+.3f m at 0, still walking at %.2f m/s", aheadAt8, aheadAt0, Telemetry().actualSpeed);

			// Paused and see through, hovered, it lights the pelvis, thighs and spine, and its guide and her pelvis follow the slider at once
			host.SetSetting(EAnimatrixSetting::BodyTransparency, 0.5f);
			SetPaused(true);
			host.AdvanceFrames(1);
			ClickTab(EPanelTab::Walk);
			bool isHovered = HoverTuning(EWalkTuning::PelvisForward);
			StageTelemetry t = Telemetry();
			MeshParts parts = ReadMeshParts();
			Check(isHovered && t.tuning == EWalkTuning::PelvisForward && parts.lit > 0 && parts.guide > 0 && t.highlightedSegments < t.boneSegments,
				"hovering Pelvis forward lights %d of %d bones and draws a guide of %d triangles", t.highlightedSegments, t.boneSegments, t.guideTriangles);

			Vec3 heading = HeadingDirection();
			float simSeconds = t.simSeconds;
			host.SetWalkTuning(EWalkTuning::PelvisForward, 0.0f);
			float reach0 = GuideReach(heading);
			float ahead0 = Telemetry().pelvisAhead;
			host.SetWalkTuning(EWalkTuning::PelvisForward, 0.2f);
			float reach20 = GuideReach(heading);
			float ahead20 = Telemetry().pelvisAhead;
			t = Telemetry();
			Check(t.isPaused && t.simSeconds - simSeconds < 0.001f && reach20 > reach0 + 0.15f && Near(ahead20 - ahead0, 0.2f, 0.02f),
				"paused, Pelvis forward from 0 to +0.2 m moves her pelvis %+.3f m over her feet and stretches its guide from %.3f to %.3f m along her heading", ahead20 - ahead0, reach0, reach20);

			// Walk lean lights the spine, above the legs, and its fan opens with the slider. The fan's tick at the most lean (MaxLeanPitch) is always there, so a lean back shows best: it stretches the guide behind the upright
			HoverTuning(EWalkTuning::WalkLean);
			t = Telemetry();
			parts = ReadMeshParts();
			host.SetWalkTuning(EWalkTuning::WalkLean, 0.0f);
			float lean0 = GuideReach(heading);
			host.SetWalkTuning(EWalkTuning::WalkLean, -10.0f);
			float leanBack = GuideReach(heading);
			Check(t.tuning == EWalkTuning::WalkLean && parts.lit > 0 && parts.guide > 0 && parts.litCentre.z > host.Config().stage.floorHeight + 0.7f && leanBack > lean0 + 0.05f,
				"hovering Walk lean lights the spine, centred %.2f m up, and leaning back 10 deg stretches its fan along her heading from %.3f to %.3f m", parts.litCentre.z, lean0, leanBack);

			MoveMouse(OFF_PANEL);
			SetPaused(false);
			Fresh();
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

		// ---- Slow motion ----

		struct FrameRun
		{
			int32 frames = 0;
			int32 wrongStep = 0;     // Frames whose simulated time was not the frame time scaled: frozen frames, and frames of more than one step
			int32 notMoved = 0;      // Frames in which she did not move along the track
			float seconds = 0;       // Simulated
			float metres = 0;
			int32 steps = 0;
			float smallestMove = 1.0e9f;
			float largestMove = 0;
		};

		// Runs the frames one at a time, checking that each advanced by the frame time scaled, the frames being 1/60 s
		FrameRun RunFramesOneByOne(int32 frames, float timeScale)
		{
			FrameRun run;
			StageTelemetry first = Telemetry();
			StageTelemetry last = first;
			for (int32 i = 0; i < frames; i++)
			{
				host.AdvanceFrames(1);
				StageTelemetry t = Telemetry();
				float seconds = t.simSeconds - last.simSeconds;
				float metres = t.distance - last.distance;
				if (!Near(seconds, timeScale / 60.0f, 2.0e-5f)) run.wrongStep++;
				if (first.hasDoll)
				{
					if (!(metres > 0)) run.notMoved++;
					run.smallestMove = metres < run.smallestMove ? metres : run.smallestMove;
					run.largestMove = metres > run.largestMove ? metres : run.largestMove;
				}
				last = t;
			}

			run.frames = frames;
			run.seconds = last.simSeconds - first.simSeconds;
			run.metres = last.distance - first.distance;
			run.steps = last.steps - first.steps;
			return run;
		}

		// Slow motion shortens the step of every frame. It does not hold frames back until a whole step of scaled time has built up, which gave the same motion at a lower frame rate
		void TestSlowMotion()
		{
			SelfTestPrintf("Animatrix slow motion, a short step at every frame:\n");
			Fresh();

			bool hasDoll = Telemetry().hasDoll;
			host.Execute(EAnimatrixAction::TimeScale_1);
			host.Execute(EAnimatrixAction::RestartWalk);
			host.AdvanceFrames(150);

			FrameRun full = RunFramesOneByOne(120, 1.0f);
			Check(full.wrongStep == 0, "at 1x every frame advances 1/60 s: %d of %d frames did not", full.wrongStep, full.frames);
			if (hasDoll)
			{
				Check(full.notMoved == 0 && full.metres > 1.0f, "at 1x she moves in every frame: %.3f m in %.2f s, %d frames without movement", full.metres, full.seconds, full.notMoved);
			}

			struct Scale { float scale; EAnimatrixAction action; };
			const Scale scales[] = { { 0.5f, EAnimatrixAction::TimeScale_0_5 }, { 0.25f, EAnimatrixAction::TimeScale_0_25 }, { 0.1f, EAnimatrixAction::TimeScale_0_1 }, { 0.05f, EAnimatrixAction::TimeScaleDown } };

			for (const Scale& s : scales)
			{
				// Each from the one before, as a person turns the time scale down, so that she is already walking: the slowest, 0.05x, is the step down from 0.1x
				host.Execute(s.action);

				Check(Near(Telemetry().timeScale, s.scale, 1.0e-5f), "the time scale is %.2f", s.scale);

				// A second of simulated time at this scale, which is 1/scale seconds of frames
				int32 frames = (int32)(60.0f / s.scale);
				FrameRun slow = RunFramesOneByOne(frames, s.scale);
				Check(slow.wrongStep == 0, "at %.2fx every one of %d frames advances %.5f s, the frame time scaled, with none held back: %d did not", s.scale, frames, s.scale / 60.0f, slow.wrongStep);
				Check(Near(slow.seconds, 1.0f, 0.002f), "at %.2fx the %d frames simulate %.4f s in all", s.scale, frames, slow.seconds);

				if (hasDoll)
				{
					Check(slow.notMoved == 0, "at %.2fx she moves in every frame, none frozen: %d frames without movement, %.2f to %.2f mm a frame", s.scale, slow.notMoved, slow.smallestMove * 1000.0f, slow.largestMove * 1000.0f);
					float mean = slow.metres / (float)frames;
					Check(slow.smallestMove > 0.5f * mean && slow.largestMove < 1.5f * mean, "at %.2fx her movement is even from frame to frame: %.2f to %.2f mm against a mean of %.2f mm", s.scale, slow.smallestMove * 1000.0f, slow.largestMove * 1000.0f, mean * 1000.0f);

					// The same motion slowed: the second of simulated time covers the distance of a second at 1x, and has the same number of steps, give or take the one in progress
					float fullPerSecond = full.metres / full.seconds;
					Check(Near(slow.metres, fullPerSecond * slow.seconds, 0.1f * fullPerSecond), "at %.2fx the simulated second covers %.3f m, the %.3f m of a second at 1x", s.scale, slow.metres, fullPerSecond);
					float fullStepsPerSecond = (float)full.steps / full.seconds;
					Check(Near((float)slow.steps, fullStepsPerSecond * slow.seconds, 1.01f), "at %.2fx the simulated second has %d footsteps, against %.1f a second at 1x", s.scale, slow.steps, fullStepsPerSecond);
				}
			}

			// Faster than 1x a frame is divided into steps, and still advances by the frame time scaled
			host.Execute(EAnimatrixAction::TimeScale_1);
			for (int32 i = 0; i < 8 && Telemetry().timeScale < 1.99f; i++)
			{
				host.Execute(EAnimatrixAction::TimeScaleUp);
			}

			Check(Near(Telemetry().timeScale, 2.0f, 1.0e-5f), "the time scale goes up to 2");
			{
				FrameRun fast = RunFramesOneByOne(60, 2.0f);
				Check(fast.wrongStep == 0 && Near(fast.seconds, 2.0f, 0.002f), "at 2x each frame advances 1/30 s: %d of 60 frames did not, %.4f s in all", fast.wrongStep, fast.seconds);
				if (hasDoll)
				{
					float fullPerSecond = full.metres / full.seconds;
					Check(fast.notMoved == 0 && Near(fast.metres, fullPerSecond * fast.seconds, 0.1f * fullPerSecond * fast.seconds), "at 2x she moves in every frame, %.3f m in %.2f s, as at 1x", fast.metres, fast.seconds);
				}
			}

			// The single step is the old fixed step: one 1/60 s, at any time scale, and the walk moves as far as in a frame at 1x
			host.Execute(EAnimatrixAction::TimeScale_1);
			host.Execute(EAnimatrixAction::RestartWalk);
			host.AdvanceFrames(150);
			SetPaused(true);
			float fixedStep = host.Config().playback.fixedStepSeconds;
			float fullFrameMetres = hasDoll ? full.metres / (float)full.frames : 0;
			const EAnimatrixAction stepScales[] = { EAnimatrixAction::TimeScale_1, EAnimatrixAction::TimeScale_0_25, EAnimatrixAction::TimeScale_0_1 };
			for (EAnimatrixAction action : stepScales)
			{
				host.Execute(action);
				StageTelemetry before = Telemetry();
				host.Execute(EAnimatrixAction::SingleStep);
				StageTelemetry after = Telemetry();
				if (hasDoll)
				{
					Check(Near(after.simSeconds - before.simSeconds, fixedStep, 1.0e-5f), "at %.2fx the single step still advances the fixed %.5f s, not the scaled time: %.5f s", before.timeScale, fixedStep, after.simSeconds - before.simSeconds);
					Check(Near(after.distance - before.distance, fullFrameMetres, 0.35f * fullFrameMetres), "at %.2fx the single step moves her as far as a frame at 1x: %.2f mm, against %.2f mm", before.timeScale, (after.distance - before.distance) * 1000.0f, fullFrameMetres * 1000.0f);
				}
			}
			SetPaused(false);

			Fresh();
		}

		// ---- Run to walk ----

		// MarySue slowed from the run to the walk of the file settles to the pace asked and holds it: the gait blends to a walk, and her speed neither cycles about the pace nor stalls, as it did while a planted foot trailing half a stride held the body back at every step
		void TestRunToWalk()
		{
			SelfTestPrintf("Animatrix run to walk:\n");
			Fresh();
			if (!Telemetry().hasDoll)
			{
				SelfTestPrintf("  skipped: she needs the doll\n");
				return;
			}

			AnimatrixConfig track = baseline;
			track.stage.trackLength = 4000.0f;
			track.stage.stepCount = 0;
			host.ShowConfig(track);
			host.Execute(EAnimatrixAction::TimeScale_1);
			host.Execute(EAnimatrixAction::RestartWalk);
			host.Execute(EAnimatrixAction::SpeedRun);
			host.AdvanceFrames(600);
			StageTelemetry running = Telemetry();
			Check(running.runBlend == 1.0f && running.actualSpeed > 0.95f * running.targetSpeed, "she runs: blend %.3f, %.2f m/s asked %.2f", running.runBlend, running.actualSpeed, running.targetSpeed);

			host.Execute(EAnimatrixAction::SpeedWalk);
			StageTelemetry start = Telemetry();
			float pace = start.targetSpeed < track.walk.speed ? start.targetSpeed : track.walk.speed;
			const float limitSeconds = 8.0f, holdSeconds = 20.0f;
			float settledAt = -1, slowest = 1.0e9f, highest = 0;
			int32 blendRises = 0;
			float lastBlend = start.runBlend;
			for (int32 i = 0; i < (int32)((limitSeconds + holdSeconds) * 60.0f); i++)
			{
				host.AdvanceFrames(1);
				StageTelemetry t = Telemetry();
				float elapsed = t.simSeconds - start.simSeconds;
				if (t.runBlend > lastBlend) blendRises++;
				lastBlend = t.runBlend;
				if (settledAt < 0 && t.runBlend == 0 && fabsf(t.actualSpeed - pace) < 0.02f * pace) settledAt = elapsed;
				if (elapsed > limitSeconds)
				{
					slowest = t.actualSpeed < slowest ? t.actualSpeed : slowest;
					highest = t.actualSpeed > highest ? t.actualSpeed : highest;
				}
			}

			StageTelemetry end = Telemetry();
			Check(settledAt >= 0 && settledAt < limitSeconds, "she settles to the walk of %.2f m/s %.2f s after the change (within %.0f s)", pace, settledAt, limitSeconds);
			Check(slowest > 0.985f * pace && highest < 1.015f * pace, "and holds it for %.0f s: %.4f to %.4f m/s", holdSeconds, slowest, highest);
			Check(blendRises == 0 && end.runBlend == 0.0f, "the gait stays a walk: %d rises of the run blend, blend %.3f", blendRises, end.runBlend);
			Fresh();
		}

		// ---- The balance of the shipped presets: her weight over her feet standing, ahead of them walking and further ahead running, at steady speeds ----

		void TestPresetBalance()
		{
			SelfTestPrintf("Animatrix preset balance:\n");
			Fresh();
			if (!Telemetry().hasDoll)
			{
				SelfTestPrintf("  skipped: she needs the doll\n");
				return;
			}

			HString previous = host.PresetPingPath();
			cstr presets[] = { "!animatrix/default.sexml", "!animatrix/heavy_walk.sexml", "!animatrix/sprint.sexml" };
			for (cstr ping : presets)
			{
				if (!host.LoadPreset(ping))
				{
					Check(false, "%s loads: %s", ping, host.Status());
					continue;
				}

				AnimatrixConfig track = host.Config();
				track.stage.trackLength = 4000.0f;
				track.stage.stepCount = 0;
				host.ShowConfig(track);
				float forward = track.walk.pelvisForwardMetres;
				host.Execute(EAnimatrixAction::TimeScale_1);
				host.Execute(EAnimatrixAction::RestartWalk);
				host.Execute(EAnimatrixAction::SpeedIdle);
				host.AdvanceFrames(120);

				// Standing, Pelvis forward does not move her: she stands balanced over her feet
				float standing = AveragePelvisAhead(30);
				host.SetWalkTuning(EWalkTuning::PelvisForward, 0.0f);
				host.AdvanceFrames(30);
				float standingAt0 = AveragePelvisAhead(30);
				host.SetWalkTuning(EWalkTuning::PelvisForward, forward);

				auto steady = [this](float& ahead, float& slowest, float& highest)
					{
						ahead = 0;
						slowest = 1.0e9f;
						highest = 0;
						for (int32 i = 0; i < 180; i++)
						{
							host.AdvanceFrames(1);
							StageTelemetry t = Telemetry();
							ahead += t.pelvisAhead / 180.0f;
							slowest = t.actualSpeed < slowest ? t.actualSpeed : slowest;
							highest = t.actualSpeed > highest ? t.actualSpeed : highest;
						}
					};

				float walkAhead, walkSlow, walkHigh;
				host.Execute(EAnimatrixAction::SpeedWalk);
				host.AdvanceFrames(300);
				steady(walkAhead, walkSlow, walkHigh);

				float runAhead, runSlow, runHigh;
				host.Execute(EAnimatrixAction::SpeedRun);
				host.AdvanceFrames(480);
				steady(runAhead, runSlow, runHigh);
				float runBlend = Telemetry().runBlend;

				Check(forward > 0 && fabsf(standing - standingAt0) < 0.003f, "%s: Pelvis forward %+.3f m leaves her standing balanced, pelvis %+.3f m over her ankles (%+.3f m at 0)", ping, forward, standing, standingAt0);
				Check(walkAhead > standing + 0.5f * forward && walkHigh - walkSlow < 0.03f * walkHigh, "%s: walking at %.2f to %.2f m/s her pelvis leads her ankles by %+.3f m on average", ping, walkSlow, walkHigh, walkAhead);
				Check(runBlend > 0.99f && runAhead > walkAhead && runHigh - runSlow < 0.03f * runHigh, "%s: running (%.2f) at %.2f to %.2f m/s it leads by %+.3f m", ping, runBlend, runSlow, runHigh, runAhead);
			}

			bool isBack = host.LoadPreset(previous.c_str());
			Check(isBack, "%s is back on show", previous.c_str());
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

		// ---- The doll file ----

		static bool SameBones(const DollSettings& a, const DollSettings& b)
		{
			if (a.skinFoldCount != b.skinFoldCount) return false;
			for (int32 i = 0; i < a.skinFoldCount; i++)
			{
				if (!Eq(a.skinFolds[i].subModel, b.skinFolds[i].subModel) || !Eq(a.skinFolds[i].helperBones, b.skinFolds[i].helperBones)) return false;
			}
			return Eq(a.path, b.path) && Eq(a.assetFolder, b.assetFolder) && Eq(a.body, b.body) && Eq(a.leftLeg, b.leftLeg) && Eq(a.rightLeg, b.rightLeg) && Eq(a.spine, b.spine) && a.sectionCount == b.sectionCount;
		}

		void TestDollFile()
		{
			SelfTestPrintf("Animatrix doll file:\n");

			// The presets that ship take their doll from one doll file, so a doll is picked, and its textures changed, in one place
			AnimatrixConfig first;
			cstr presets[] = { "!animatrix/default.sexml", "!animatrix/sprint.sexml", "!animatrix/heavy_walk.sexml" };
			bool isShared = true;
			for (int32 i = 0; i < 3; i++)
			{
				cstr ping = presets[i];
				AnimatrixConfig c;
				try
				{
					LoadConfig(platform.os.installation, ping, c);
					if (i == 0) first = c;
					isShared = isShared && c.dollFile.length() > 0 && Eq(c.dollFile, first.dollFile) && SameBones(c.doll, first.doll) && c.doll.sectionCount > 0;
				}
				catch (IException& ex)
				{
					isShared = false;
					SelfTestPrintf("    %s: %s\n", ping, ex.Message());
				}
			}
			Check(isShared, "the shipped presets take the same doll, %d sections of it, from the doll file %s", first.doll.sectionCount, first.dollFile.c_str());

			// A doll given inline still works, and a preset that gives it twice, or not at all, is an error
			AnimatrixConfig inlined = first;
			inlined.dollFile = "";
			HString text;
			FormatToString(inlined, text);
			AnimatrixConfig parsed;
			try
			{
				ParseConfig("inline", text, parsed);
				Check(parsed.dollFile.length() == 0 && SameBones(parsed.doll, first.doll), "an inline (Doll ...) with its (Section ...) directives still parses to the same doll");
			}
			catch (IException& ex)
			{
				Check(false, "an inline doll parses: %s", ex.Message());
			}

			ExpectError("a preset with no doll", "(Animatrix (Version 1))", "DollFile", 0);
			ExpectError("a preset with the doll both inline and in a file", "(Animatrix (Version 1) (DollFile \"!x.doll.sexml\"))\n(Doll (Path \"!x.doll.s\") (Body Body) (LeftLeg \"a b c\") (RightLeg \"d e f\"))", "both", 0);

			try
			{
				DollSettings d;
				ParseDollFile("bad.doll", "(Doll (Path \"!x.doll.s\") (Body Body) (LeftLeg \"a b c\") (RightLeg \"d e f\"))\n(Stage (Yaw 3))", d);
				Check(false, "a doll file with a (Stage ...) is an error");
			}
			catch (IException& ex)
			{
				Check(strstr(ex.Message(), "Stage") != nullptr && strstr(ex.Message(), "line 2 ") != nullptr, "a doll file with a (Stage ...) on its line 2 is refused: %s", ex.Message());
			}

			// -doll: picks the doll file without touching the preset, by ping path or by name. A doll file of the self-test stands in for another doll
			WideFilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(HOT_RELOAD_DOLL, sysPath);
			HString previousPreset = host.PresetPingPath();

			DollSettings other = first.doll;
			other.armSwing = !first.doll.armSwing;
			try
			{
				SaveDollFile(sysPath, other);
			}
			catch (IException& ex)
			{
				Check(false, "could write %s: %s", HOT_RELOAD_DOLL, ex.Message());
				return;
			}

			// The new file's events are let go by first, as TestHotReload does
			int32 before = host.HotReloadCount();
			WaitForHotReload(before, 1500);

			// A name is a file of the doll folder
			host.SetDollOverride("marysue");
			bool isShown = host.LoadPreset("!animatrix/sprint.sexml");
			Check(isShown && Eq(host.Config().dollFile, "!animatrix/dolls/marysue.doll.sexml") && SameBones(host.Config().doll, first.doll), "-doll: with a name finds the file in the doll folder: %s", host.Config().dollFile.c_str());

			host.SetDollOverride(HOT_RELOAD_DOLL);
			isShown = host.LoadPreset("!animatrix/default.sexml");
			Check(isShown && Eq(host.Config().dollFile, HOT_RELOAD_DOLL) && host.Config().doll.armSwing == other.armSwing, "-doll: with a ping path shows that doll file in the default preset (ArmSwing %d)", host.Config().doll.armSwing ? 1 : 0);

			// Saving a doll file that is on show reloads it, with the new model and textures
			DollSettings changed = other;
			changed.armSwing = first.doll.armSwing;
			changed.sections[0].hidden = !other.sections[0].hidden;
			before = host.HotReloadCount();
			SaveDollFile(sysPath, changed);
			WaitForHotReload(before, 5000);
			Check(host.HotReloadCount() > before && host.Config().doll.armSwing == changed.armSwing && host.Config().doll.sections[0].hidden == changed.sections[0].hidden, "saving the doll file on show reloads it (%d reloads, ArmSwing %d, section 0 hidden %d)", host.HotReloadCount() - before, host.Config().doll.armSwing ? 1 : 0, host.Config().doll.sections[0].hidden ? 1 : 0);

			// A doll file with an error is reported with its line, and the last good doll stays
			OS::SleepUntilAsync(1200);
			OS::SaveSXMLBySysPath(sysPath, false, [](ISEXMLBuilder& b)
				{
					b.AddDirective("Doll");
					b.AddAtomicAttribute("NoSuchSetting", 1);
					b.CloseDirective();
				});
			before = host.HotReloadCount();
			WaitForHotReload(before, 5000);
			Check(host.HotReloadCount() > before && host.Config().doll.sections[0].hidden == changed.sections[0].hidden && strstr(host.Status(), "NoSuchSetting") != nullptr, "a saved doll file with an error is reported and the last good doll stays: %s", host.Status());

			// Without the override the preset's own doll file is back
			host.SetDollOverride("");
			isShown = host.LoadPreset(previousPreset);
			Check(isShown && Eq(host.Config().dollFile, first.dollFile) && SameBones(host.Config().doll, first.doll), "without -doll: the preset's own doll file %s is back", host.Config().dollFile.c_str());

			IO::TryDeleteFile(sysPath);
		}

		// ---- Lighting ----

		// The key light is the one that makes the shadow. It must be on the side of her that the camera sees, and, with the camera beside her, on the side she faces, so that it lights her front and not her back
		void TestLighting()
		{
			SelfTestPrintf("Animatrix lighting:\n");

			ECameraMode modes[] = { ECameraMode::Side, ECameraMode::ThreeQuarterRear, ECameraMode::Front, ECameraMode::Orbit };
			for (ECameraMode mode : modes)
			{
				AnimatrixConfig c = baseline;
				c.stage.camera = mode;
				host.ShowConfig(c);
				host.Execute(EAnimatrixAction::ViewReset);
				SetPaused(false);
				host.AdvanceFrames(30);

				Vec3 eye, target, key;
				host.GetCameraPose(eye, target);
				bool hasKey = host.TryGetKeyLight(key);
				Check(hasKey, "the %s camera sees a scene with a key light", CameraModeName(mode));
				if (!hasKey) continue;

				Vec2 toEye{ eye.x - target.x, eye.y - target.y };
				Vec2 toKey{ key.x - target.x, key.y - target.y };
				toEye = toEye * (1.0f / Length(toEye));
				toKey = toKey * (1.0f / Length(toKey));
				float onCameraSide = toEye.x * toKey.x + toEye.y * toKey.y;
				Check(onCameraSide > 0.5f && key.z > target.z, "the key light is on the camera's side of her, and above her, in the %s camera (cos %.2f, height %.2f)", CameraModeName(mode), onCameraSide, key.z - target.z);

				if (mode == ECameraMode::Side || mode == ECameraMode::ThreeQuarterRear)
				{
					Radians heading = Telemetry().heading;
					Vec2 front{ cosf(heading.radians), sinf(heading.radians) };
					float cameraFront = toEye.x * front.x + toEye.y * front.y;
					float keyFront = toKey.x * front.x + toKey.y * front.y;
					Check(keyFront > cameraFront + 0.2f, "the key light is nearer the way she faces than the camera is in the %s camera, so it lights her front (%.2f against %.2f)", CameraModeName(mode), keyFront, cameraFront);
				}
			}

			Fresh();
		}

		// ---- The floor ----

		// The track, its lines and the steps are flat colour. A vertex that names no material slice is given slice 0, the first material of the array, whose normal map then bumps the floor (stretched over the whole quad, which shows as stripes
		// in the lit and shadowed floor) and whose ORM map makes it metal, so every vertex must name none, and the flat floor must not cast the shadow it is lit by
		void TestStageMaterials()
		{
			SelfTestPrintf("Animatrix stage materials:\n");

			Fresh();
			host.AdvanceFrames(2);

			const cstr names[] = { TRACK_MESH, MARKER_MESH, STEPS_MESH };
			for (cstr name : names)
			{
				ID_SYS_MESH id;
				AABB bounds;
				bool found = platform.graphics.meshes.TryGetByName(name, id, bounds);
				Check(found, "the stage has its %s mesh", name);
				if (!found) continue;

				size_t nTriangles = 0;
				const VertexTriangle* triangles = platform.graphics.meshes.GetTriangles(id, nTriangles);
				Check(triangles != nullptr && nTriangles > 0, "the %s mesh can be read back, %llu triangles", name, (unsigned long long)nTriangles);

				size_t nBumped = 0, nBlended = 0, nVertices = 0;
				for (size_t i = 0; triangles && i < nTriangles; i++)
				{
					const ObjectVertex* corners[3] = { &triangles[i].a, &triangles[i].b, &triangles[i].c };
					for (const ObjectVertex* v : corners)
					{
						nVertices++;
						if (v->material.txNormalId.ToFloat() >= 0.0f || v->material.txColourId.ToFloat() >= 0.0f) nBumped++;
						if (v->material.colour.alpha != 0) nBlended++;
					}
				}

				Check(nBumped == 0, "no vertex of the %s mesh names a colour or normal slice, so none takes the maps of material 0: %llu of %llu do", name, (unsigned long long)nBumped, (unsigned long long)nVertices);
				Check(nBlended == 0, "no vertex of the %s mesh blends a material texture over its colour: %llu of %llu do", name, (unsigned long long)nBlended, (unsigned long long)nVertices);
			}
		}

		// ---- What the platform logs ----

		// ---- Character Customization: the toolbar, the File menu, her face sculpted with the mouse, and the makeovers ----

		// A press of the left button at the point, a drag by dx, dy in steps, and the release
		void LeftDrag(Vec2i p, int32 dx, int32 dy, int32 steps)
		{
			MouseEvent me = {};
			me.cursorPos = p;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::LDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = 0;
			for (int32 i = 0; i < steps; i++)
			{
				me.dx = dx / steps;
				me.dy = dy / steps;
				me.cursorPos.x += me.dx;
				me.cursorPos.y += me.dy;
				host.SendMouse(me);
			}
			me.dx = 0;
			me.dy = 0;
			me.uButtons.data.buttonFlags = MouseEvent::LUp;
			host.SendMouse(me);
		}

		// The vertex of LOD0 nearest the point, of those facing the camera (+x), or -1
		static int32 NearestFrontVertex(const Face::IFaceSculpt& face, cr_vec3 p)
		{
			const Vec3* v = face.Positions(Face::FaceLod(0));
			const Vec3* n = face.Normals(Face::FaceLod(0));
			int32 best = -1;
			float bestD = 1.0e9f;
			for (int32 i = 0; i < face.VertexCount(Face::FaceLod(0)); i++)
			{
				if (n[i].x < 0.5f) continue;
				float d = LengthSq(v[i] - p);
				if (d < bestD) { bestD = d; best = i; }
			}
			return best;
		}

		bool ClickFileItem(EAnimatrixAction item)
		{
			if (!host.IsFileMenuOpen()) ClickButton(EAnimatrixAction::FileMenu);
			host.AdvanceFrames(1);
			bool isClicked = ClickButton(item);
			host.AdvanceFrames(1);
			return isClicked;
		}

		// Where the renderer draws a point of the model space of her face, from the world to screen matrix it is given and her model matrix in the face view
		bool ProjectAsRendered(cr_vec3 modelPoint, Vec2& screen) const
		{
			Matrix4x4 worldToScreen, model;
			// The transforms captured when the renderer drew the skinned objects of this frame, not the ones the face code reads now
			if (!host.TryGetDrawnFaceFrame(worldToScreen, model)) return false;
			Vec4 w = model * Vec4{ modelPoint.x, modelPoint.y, modelPoint.z, 1.0f };
			Vec4 clip = worldToScreen * w;
			if (clip.w <= 0.001f) return false;
			Vec2i span;
			GuiRect panelRect;
			host.GetPanelLayout(span, panelRect);
			screen = Vec2{ (clip.x / clip.w + 1.0f) * 0.5f * span.x, (1.0f - clip.y / clip.w) * 0.5f * span.y };
			return true;
		}

		// A press of the right button at the point, a drag by dx, dy in steps, and the release. In the face view this turns and tilts the view
		void RightDrag(Vec2i p, int32 dx, int32 dy, int32 steps)
		{
			MouseEvent me = {};
			me.cursorPos = p;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = MouseEvent::RDown;
			host.SendMouse(me);
			me.uButtons.data.buttonFlags = 0;
			for (int32 i = 0; i < steps; i++)
			{
				me.dx = dx / steps;
				me.dy = dy / steps;
				me.cursorPos.x += me.dx;
				me.cursorPos.y += me.dy;
				host.SendMouse(me);
			}
			me.dx = 0;
			me.dy = 0;
			me.uButtons.data.buttonFlags = MouseEvent::RUp;
			host.SendMouse(me);
		}

		// The handle of the first node is drawn where the renderer draws its bone, and in the face view her face is in the middle of the screen across
		void TestNodeHandlePlacement(Face::IFaceSculpt& face)
		{
			Face::FaceNode node;
			Vec2i at{ 0, 0 };
			Vec2 rendered{ 0, 0 };
			if (face.NodeCount() == 0 || !face.TryGetNode(Face::FaceNodeIndex(0), node) || !host.TryProjectModelPoint(node.position, at) || !ProjectAsRendered(node.position, rendered))
			{
				Check(false, "the first node of her face is on the screen in the face view");
				return;
			}

			float dx = at.x + 0.5f - rendered.x;
			float dy = at.y + 0.5f - rendered.y;
			Check(fabsf(dx) <= 2.0f && fabsf(dy) <= 2.0f, "the handle of %s is where the renderer draws its bone: handle (%d, %d), rendered (%.1f, %.1f), off by (%.1f, %.1f) px", node.name, at.x, at.y, rendered.x, rendered.y, dx, dy);

			// The vertex of her face nearest the bone, the tip of the nose for the nose tip node, is drawn within a centimetre of the bone
			const Vec3* p = face.Positions(Face::FaceLod(0));
			int32 nearest = -1;
			float bestSq = 0;
			for (int32 i = 0; i < face.VertexCount(Face::FaceLod(0)); i++)
			{
				float dSq = LengthSq(p[i] - node.bindOrigin);
				if (nearest < 0 || dSq < bestSq) { nearest = i; bestSq = dSq; }
			}
			Vec2 tip{ 0, 0 };
			bool hasTip = nearest >= 0 && ProjectAsRendered(p[nearest], tip);
			float pixelsPerMetre = hasTip ? Length(Vec2{ tip.x - rendered.x, tip.y - rendered.y }) / max(1.0e-6f, sqrtf(bestSq)) : 0;
			float tipDistance = hasTip ? Length(Vec2{ at.x + 0.5f - tip.x, at.y + 0.5f - tip.y }) : 1.0e9f;
			Check(hasTip && sqrtf(bestSq) < 0.015f && tipDistance <= max(3.0f, pixelsPerMetre * 0.015f), "the handle of %s is on the nearest vertex of her face, %.1f mm from its bone: %.1f px apart", node.name, 1000.0f * sqrtf(bestSq), tipDistance);

			Vec2i span;
			GuiRect panelRect;
			host.GetPanelLayout(span, panelRect);
			Check(fabsf(rendered.x - 0.5f * span.x) <= 0.03f * span.x, "in the face view her face is in the middle of the screen across: %s is drawn at x %.1f of %d", node.name, rendered.x, span.x);
		}

		// The first node of her face that the doll file declares, such as the tip of MarySue's nose: picked by its circle, dragged up the screen along its axis, clamped to its range, one undo a drag, and kept by a makeover
		void TestFaceNodeDrag(Face::IFaceSculpt& face)
		{
			auto& studio = host.FaceStudio();
			if (face.NodeCount() == 0)
			{
				Check(baseline.doll.faceNodeCount == 0, "the doll file declares %d face nodes, and her face has them all", baseline.doll.faceNodeCount);
				return;
			}

			Check(face.NodeCount() == baseline.doll.faceNodeCount, "her face has the %d nodes of the doll file", baseline.doll.faceNodeCount);

			TestNodeHandlePlacement(face);

			Face::FaceNodeIndex index(0);
			Face::FaceNode node;
			Vec2i at{ 0, 0 };
			bool isOnScreen = face.TryGetNode(index, node) && host.TryProjectModelPoint(node.position, at) && !host.IsOverPanel(at);
			Check(isOnScreen && node.offset == 0, "the node %s is on the screen at (%d, %d), off the panel, at 0", node.name, at.x, at.y);
			if (!isOnScreen) return;

			// Dragging an upward axis up the screen raises it. The drag is in screen pixels, so the offset it gives depends on the zoom, but a few pixels is a fraction of the range
			int32 undoBefore = face.UndoDepth();
			int32 editedBefore = face.EditedVertexCount();
			LeftDrag(at, 0, -6, 3);
			host.AdvanceFrames(1);
			Face::FaceNode raised;
			(void) face.TryGetNode(index, raised);
			bool isUp = node.axis.z > 0.5f;
			Check(!isUp || (raised.offset > 0.0003f && raised.offset < raised.maxOffset), "a left drag of 6 pixels up from the circle of %s raises it %.2f mm", node.name, 1000.0f * raised.offset);
			Check(face.UndoDepth() == undoBefore + 1 && face.EditedVertexCount() > editedBefore, "the node drag is one undo step and moves %d vertices, not the brush", face.EditedVertexCount());

			// Small drags of 1 or 2 pixels move the node in small steps, through many values between the ends of its range
			{
				Face::FaceNode before;
				(void) face.TryGetNode(index, before);
				Vec2i p{ 0, 0 };
				(void) host.TryProjectModelPoint(before.position, p);
				MouseEvent me = {};
				me.cursorPos = p;
				host.SendMouse(me);
				me.uButtons.data.buttonFlags = MouseEvent::LDown;
				host.SendMouse(me);
				me.uButtons.data.buttonFlags = 0;
				float last = before.offset;
				int32 stepsUp = 0, smallSteps = 0, distinct = 0;
				float biggest = 0;
				float range = before.maxOffset - before.minOffset;
				for (int32 i = 0; i < 36; i++)
				{
					int32 dy = (i % 2 == 0) ? -1 : -2;
					me.dy = dy;
					me.cursorPos.y += dy;
					host.SendMouse(me);
					Face::FaceNode now;
					(void) face.TryGetNode(index, now);
					float step = now.offset - last;
					if (isUp && step > 0) stepsUp++;
					if (step > 0 && step < 0.1f * range) smallSteps++;
					biggest = max(biggest, step);
					if (step > 0) distinct++;
					last = now.offset;
				}
				me.dy = 0;
				me.uButtons.data.buttonFlags = MouseEvent::LUp;
				host.SendMouse(me);
				host.AdvanceFrames(1);
				Face::FaceNode ended;
				(void) face.TryGetNode(index, ended);
				Check(!isUp || (stepsUp >= 34 && smallSteps >= 34 && distinct >= 34 && ended.offset < ended.maxOffset),
					"small drags of 1 or 2 pixels move %s in small steps: %d of 36 steps up, %d small, largest %.3f mm, ending at %.2f mm of %.1f mm", node.name, stepsUp, smallSteps, 1000.0f * biggest, 1000.0f * ended.offset, 1000.0f * ended.maxOffset);

				ClickButton(EAnimatrixAction::FaceUndo);
				host.AdvanceFrames(1);
				(void) face.TryGetNode(index, ended);
				Check(ended.offset == before.offset, "Undo takes the small drags back as one step");
			}

			// A long drag clamps to the range
			Vec2i at2{ 0, 0 };
			(void) host.TryProjectModelPoint(raised.position, at2);
			LeftDrag(at2, 0, -600, 6);
			host.AdvanceFrames(1);
			Face::FaceNode clamped;
			(void) face.TryGetNode(index, clamped);
			Check(!isUp || clamped.offset == clamped.maxOffset, "a long drag up takes %s to the top of its range, %.1f mm, and no further: %.2f mm", node.name, 1000.0f * clamped.maxOffset, 1000.0f * clamped.offset);

			// Undo takes the drags back one by one
			ClickButton(EAnimatrixAction::FaceUndo);
			host.AdvanceFrames(1);
			Face::FaceNode undone;
			(void) face.TryGetNode(index, undone);
			bool isFirstUndone = undone.offset == raised.offset;
			ClickButton(EAnimatrixAction::FaceUndo);
			host.AdvanceFrames(1);
			(void) face.TryGetNode(index, undone);
			Check(isFirstUndone && undone.offset == 0 && face.EditedVertexCount() == editedBefore && face.UndoDepth() == undoBefore, "Undo takes the long drag back, then the first");

			// The handle follows her as the view turns: it stays where the renderer draws its bone, a screen aligned circle, and is hidden and unpickable from behind
			if (face.NodeCount() > 0)
			{
				Face::FaceNode n0;
				(void) face.TryGetNode(index, n0);
				Vec2i span{ 0, 0 };
				GuiRect panelRect{ 0, 0, 0, 0 };
				host.GetPanelLayout(span, panelRect);
				Vec2i middle{ span.x / 4, span.y / 2 };

				Vec2 front{ 0, 0 };
				float frontRadius = 0;
				bool isFront = host.TryGetFaceNodeHandle(0, front, frontRadius);
				Check(isFront, "from the front the handle of %s is drawn", n0.name);

				// About 60 degrees, a three quarter view
				RightDrag(middle, -200, 0, 10);
				host.AdvanceFrames(2);
				float yaw = Telemetry().viewYaw.degrees;
				Vec2 turned{ 0, 0 };
				float turnedRadius = 0;
				Vec2 rendered{ 0, 0 };
				Face::FaceNode now;
				(void) face.TryGetNode(index, now);
				bool isTurned = host.TryGetFaceNodeHandle(0, turned, turnedRadius);
				bool isRendered = ProjectAsRendered(now.position, rendered);
				float off = isTurned && isRendered ? Length(Vec2{ turned.x - rendered.x, turned.y - rendered.y }) : 1.0e9f;
				float moved = isTurned && isFront ? Length(Vec2{ turned.x - front.x, turned.y - front.y }) : 0;
				Check(fabsf(yaw) > 30.0f && isTurned && off <= 2.0f && moved > 10.0f, "turned to a yaw of %.1f degrees, the handle of %s is where the renderer draws its bone: off by %.1f px, moved %.1f px from the front", yaw, n0.name, off, moved);

				// Dragging it here still moves it along its axis, the way the axis appears on the screen
				if (isTurned)
				{
					Vec2 a{ 0, 0 }, b{ 0, 0 };
					bool hasAxis = ProjectAsRendered(now.bindOrigin, a) && ProjectAsRendered(now.bindOrigin + now.axis * 0.01f, b);
					Vec2 dir{ b.x - a.x, b.y - a.y };
					float len = Length(dir);
					if (hasAxis && len > 2.0f)
					{
						dir = dir / len;
						int32 undoBeforeTurn = face.UndoDepth();
						LeftDrag(Vec2i{ (int32)turned.x, (int32)turned.y }, (int32)(dir.x * 30.0f), (int32)(dir.y * 30.0f), 6);
						host.AdvanceFrames(1);
						Face::FaceNode dragged;
						(void) face.TryGetNode(index, dragged);
						Check(dragged.offset > now.offset + 0.0005f, "turned to %.1f degrees, a drag of 30 px along the axis of %s on the screen raises it from %.2f to %.2f mm; handle (%.1f, %.1f) r %.1f, dir (%.2f, %.2f), panel left %d", yaw, n0.name, 1000.0f * now.offset, 1000.0f * dragged.offset, turned.x, turned.y, turnedRadius, dir.x, dir.y, panelRect.left);
						while (face.UndoDepth() > undoBeforeTurn && face.Undo()) {}
						host.AdvanceFrames(1);
					}
					else
					{
						Check(false, "turned to %.1f degrees, the axis of %s is seen on the screen", yaw, n0.name);
					}
				}

				// From behind, about 180 degrees
				RightDrag(middle, -400, 0, 10);
				host.AdvanceFrames(2);
				float backYaw = Telemetry().viewYaw.degrees;
				Vec2 back{ 0, 0 };
				float backRadius = 0;
				bool isBackDrawn = host.TryGetFaceNodeHandle(0, back, backRadius);
				(void) face.TryGetNode(index, now);
				Vec2 behind{ 0, 0 };
				bool hasBehind = ProjectAsRendered(now.position, behind);
				int32 undoBeforeBack = face.UndoDepth();
				if (hasBehind) LeftDrag(Vec2i{ (int32)behind.x, (int32)behind.y }, 0, -20, 4);
				host.AdvanceFrames(1);
				Face::FaceNode afterBack;
				(void) face.TryGetNode(index, afterBack);
				Check(fabsf(backYaw) > 150.0f && fabsf(backYaw) < 210.0f && !isBackDrawn && afterBack.offset == now.offset && face.UndoDepth() == undoBeforeBack,
					"from behind, yaw %.1f degrees, the handle of %s is hidden and a left drag where it would be does not move it: drawn %s, %.2f mm", backYaw, n0.name, isBackDrawn ? "yes" : "no", 1000.0f * afterBack.offset);

				host.Execute(EAnimatrixAction::ViewReset); // Back to the front, yaw and pitch as the face view starts
				host.AdvanceFrames(2);
				Vec2 again{ 0, 0 };
				float againRadius = 0;
				bool isAgain = host.TryGetFaceNodeHandle(0, again, againRadius);
				Vec2 renderedAgain{ 0, 0 };
				(void) face.TryGetNode(index, now);
				bool isRenderedAgain = ProjectAsRendered(now.position, renderedAgain);
				Check(isAgain && isFront && isRenderedAgain && Length(Vec2{ again.x - renderedAgain.x, again.y - renderedAgain.y }) <= 2.0f && fabsf(Telemetry().viewYaw.degrees) < 0.5f, "turned back to the front, yaw %.1f degrees, the handle of %s is drawn where it was: (%.1f, %.1f) was (%.1f, %.1f), drawn %s, pitch %.1f, offset %.2f mm", Telemetry().viewYaw.degrees, n0.name, again.x, again.y, front.x, front.y, isAgain ? "yes" : "no", Telemetry().viewPitch.degrees, face.TryGetNode(index, n0) ? 1000.0f * n0.offset : -1.0f);
				// Every other turn input of the face view goes through the same entry points the GUI uses, and the handle is checked against the camera and model captured when the skinned objects were drawn
				auto CheckFollows = [&](cstr input)
				{
					host.AdvanceFrames(2);
					Vec2 handle{ 0, 0 };
					float handleRadius = 0;
					Vec2 drawn{ 0, 0 };
					Face::FaceNode current;
					(void) face.TryGetNode(index, current);
					bool hasHandle = host.TryGetFaceNodeHandle(0, handle, handleRadius);
					bool hasDrawn = ProjectAsRendered(current.position, drawn);
					float off = hasHandle && hasDrawn ? Length(Vec2{ handle.x - drawn.x, handle.y - drawn.y }) : 1.0e9f;
					float moved = hasHandle && isFront ? Length(Vec2{ handle.x - front.x, handle.y - front.y }) : 0;
					Check(hasHandle && hasDrawn && off <= 2.0f && moved > 10.0f, "%s: yaw %.1f degrees, the handle of %s is where the skinned pass drew its bone: off by %.1f px, moved %.1f px from the front", input, Telemetry().viewYaw.degrees, n0.name, off, moved);
				};

				Vec2i empty{ span.x / 4, span.y - 40 };
				RightDrag(empty, -200, 0, 10);
				CheckFollows("right drag on her face, off the handle");
				host.Execute(EAnimatrixAction::ViewReset);
				host.AdvanceFrames(2);

				Hold(0x51, 20); // Q, held, turns the view
				CheckFollows("Q held");
				host.Execute(EAnimatrixAction::ViewReset);
				host.AdvanceFrames(2);

				Hold(0x45, 20); // E
				CheckFollows("E held");
				host.Execute(EAnimatrixAction::ViewReset);
				host.AdvanceFrames(2);

				for (int32 i = 0; i < 4; i++) host.Execute(EAnimatrixAction::ViewTurnLeft);
				CheckFollows("the turn left button");
				host.Execute(EAnimatrixAction::ViewReset);
				host.AdvanceFrames(2);

				for (int32 i = 0; i < 4; i++) host.Execute(EAnimatrixAction::ViewTurnRight);
				CheckFollows("the turn right button");
				host.Execute(EAnimatrixAction::ViewReset);
				host.AdvanceFrames(2);
			}

			// A makeover keeps the offset of the node, and Reset puts it back to 0
			(void) face.TryGetNode(index, node);
			(void) host.TryProjectModelPoint(node.position, at);
			LeftDrag(at, 0, -6, 3);
			host.AdvanceFrames(1);
			Face::FaceNode kept;
			(void) face.TryGetNode(index, kept);
			int32 makeoversBefore = studio.ScanMakeovers();
			ClickButton(EAnimatrixAction::MakeoverSaveNew);
			host.AdvanceFrames(1);
			HString saved = studio.SelectedMakeover();
			ClickButton(EAnimatrixAction::FaceReset);
			host.AdvanceFrames(1);
			Face::FaceNode reset;
			(void) face.TryGetNode(index, reset);
			ClickFileItem(EAnimatrixAction::FileLoad);
			Face::FaceNode loaded;
			(void) face.TryGetNode(index, loaded);
			Check(saved.length() > 0 && kept.offset != 0 && reset.offset == 0 && loaded.offset == kept.offset, "the makeover %s keeps %s at %.2f mm through Reset and File > Load", saved.c_str(), node.name, 1000.0f * loaded.offset);

			Check(studio.DeleteMakeover(saved.c_str()) && studio.ScanMakeovers() == makeoversBefore, "the node test makeover is deleted");
			ClickButton(EAnimatrixAction::FaceReset);
			host.AdvanceFrames(1);
			while (face.UndoDepth() > undoBefore && face.Undo()) {}
			(void) face.TryGetNode(index, reset);
			Check(reset.offset == 0 && face.EditedVertexCount() == editedBefore, "her face is as it was before the node test");
		}

		// Back in Locomotion after Character Customization, with the walk playing before, time advances and she moves along the track again
		void TestLocomotionResumes()
		{
			StageTelemetry t0, t1;
			host.GetTelemetry(t0);
			host.AdvanceFrames(120);
			host.GetTelemetry(t1);
			Check(!t1.isPaused && t1.simSeconds > t0.simSeconds + 1.0f && t1.distance > t0.distance + 0.5f,
				"back in Locomotion after Character Customization she walks again: %s, time %.2f -> %.2f s, distance %.2f -> %.2f m, speed %.2f m/s",
				t1.isPaused ? "paused" : "playing", t0.simSeconds, t1.simSeconds, t0.distance, t1.distance, t1.actualSpeed);
		}

		// The Weapons mode: the pure tests of the weapons, then the mode itself, which must hold the weapon in her hands above the floor and give the track back as it was
		void TestWeaponsMode()
		{
			failures += RunWeaponSelfTests(checks);

			StageTelemetry before = Telemetry();
			host.Execute(EAnimatrixAction::ModeWeapons);
			host.AdvanceFrames(3);
			WeaponTelemetry w{};
			host.GetWeaponTelemetry(w);
			if (w.hasDoll && w.grips > 0)
			{
				Check(w.gripGap < 0.06f, "in the Weapons mode her hands hold the %s: the furthest grip is %.3f m off", w.weapon, w.gripGap);
				Check(w.lowestPoint > -0.01f, "in the Weapons mode the %s stays above the floor: lowest point %.3f m", w.weapon, w.lowestPoint);
			}
			else
			{
				SelfTestPrintf("  The Weapons mode has no doll or weapon: %s\n", w.error ? w.error : "");
			}

			host.Execute(EAnimatrixAction::ModeLocomotion);
			StageTelemetry after = Telemetry();
			Check(Near(after.simSeconds, before.simSeconds, 1.0e-4f) && after.steps == before.steps, "the walk is frozen while the Weapons mode shows: %.3f s before, %.3f s after", before.simSeconds, after.simSeconds);
		}

		// The Cloth mode: live-physics shirt creation, simulation stability, wind, trousers/soles/covered body, wireframe, reset, and returning cleanly to Locomotion
		void TestClothMode()
		{
			StageTelemetry before = Telemetry();
			bool hadTrousers = before.showTrousers;
			bool hadSoles = before.showSoles;

			host.Execute(EAnimatrixAction::ModeCloth);
			host.AdvanceFrames(2);
			ClothTelemetry initial{};
			host.GetClothTelemetry(initial);
			Check(initial.isActive && initial.particles > 0 && initial.links > 0 && initial.triangles > 0,
				"the Cloth mode activates with a live cloth mesh: %d particles, %d links, %d triangles",
				initial.particles, initial.links, initial.triangles);

			bool toggledDoll = false;
			if (!initial.isDollShown)
			{
				host.Execute(EAnimatrixAction::ToggleClothDoll);
				toggledDoll = true;
			}
			bool toggledShirt = false;
			if (!initial.isShirtOn)
			{
				host.Execute(EAnimatrixAction::ToggleClothShirt);
				toggledShirt = true;
			}
			host.AdvanceFrames(5);

			ClothTelemetry shirtOn{};
			host.GetClothTelemetry(shirtOn);
			bool stretchOk = shirtOn.shirtMaxStretch == shirtOn.shirtMaxStretch && shirtOn.shirtMaxStretch >= 0.0f && shirtOn.shirtMaxStretch < 2.0f;
			Check(shirtOn.isDollShown && shirtOn.isShirtOn && shirtOn.hasShirt && shirtOn.shirtParticles > 0 && shirtOn.shirtLinks > 0 && shirtOn.shirtTriangles > 0 && stretchOk,
				"in the Cloth mode the live-physics shirt is active and stable: %d particles, %d links, %d tris, max stretch %.3f (%s)",
				shirtOn.shirtParticles, shirtOn.shirtLinks, shirtOn.shirtTriangles, shirtOn.shirtMaxStretch, shirtOn.shirt ? shirtOn.shirt : "");

			// Exercise wind on the live-physics shirt
			bool toggledWind = false;
			if (!shirtOn.isWindOn)
			{
				host.Execute(EAnimatrixAction::ToggleClothWind);
				toggledWind = true;
			}
			bool toggledShirtWind = false;
			if (!shirtOn.isShirtWindOn)
			{
				host.Execute(EAnimatrixAction::ToggleClothShirtWind);
				toggledShirtWind = true;
			}
			host.AdvanceFrames(5);

			ClothTelemetry windy{};
			host.GetClothTelemetry(windy);
			bool windyOk = windy.shirtMaxStretch == windy.shirtMaxStretch && windy.shirtMaxStretch >= 0.0f && windy.shirtMaxStretch < 2.0f
				&& windy.maxSpeed == windy.maxSpeed && windy.kineticEnergy == windy.kineticEnergy;
			Check(windy.isWindOn && windy.isShirtWindOn && windy.hasShirt && windyOk,
				"in the Cloth mode wind blows the live-physics shirt without NaNs or explosion: max stretch %.3f, flag speed %.2f m/s",
				windy.shirtMaxStretch, windy.maxSpeed);

			// Exercise trousers and soles alongside the live-physics shirt (and covered body)
			if (!hadTrousers) host.Execute(EAnimatrixAction::ToggleStageTrousers);
			if (!hadSoles) host.Execute(EAnimatrixAction::ToggleStageSoles);
			host.AdvanceFrames(3);

			ClothTelemetry dressed{};
			host.GetClothTelemetry(dressed);
			bool dressedOk = dressed.shirtMaxStretch == dressed.shirtMaxStretch && dressed.shirtMaxStretch >= 0.0f && dressed.shirtMaxStretch < 2.0f;
			Check(dressed.hasShirt && dressed.shirtParticles == shirtOn.shirtParticles && dressedOk,
				"in the Cloth mode the live-physics shirt stays stable with trousers and soles on: %d particles, max stretch %.3f",
				dressed.shirtParticles, dressed.shirtMaxStretch);

			// Exercise wireframe inspection and dynamic wire redraw
			host.Execute(EAnimatrixAction::ToggleClothWireframe);
			host.AdvanceFrames(2);
			ClothTelemetry wire{};
			host.GetClothTelemetry(wire);
			Check(wire.isWireframe && wire.hasShirt && wire.shirtTriangles > 0,
				"in the Cloth mode wireframe draws the live-physics shirt: %d wire triangles", wire.shirtTriangles);
			host.Execute(EAnimatrixAction::ToggleClothWireframe);
			host.AdvanceFrames(1);

			// Exercise ClothReset
			host.Execute(EAnimatrixAction::ClothReset);
			host.AdvanceFrames(1);
			ClothTelemetry afterReset{};
			host.GetClothTelemetry(afterReset);
			bool resetOk = afterReset.shirtMaxStretch == afterReset.shirtMaxStretch && afterReset.shirtMaxStretch >= 0.0f && afterReset.shirtMaxStretch < 2.0f;
			Check(afterReset.hasShirt && afterReset.shirtParticles == shirtOn.shirtParticles && resetOk,
				"ClothReset restores the live-physics shirt cleanly: %d particles, max stretch %.3f",
				afterReset.shirtParticles, afterReset.shirtMaxStretch);

			// Restore toggled Cloth and outfit states, then switch back to Locomotion
			if (!hadTrousers) host.Execute(EAnimatrixAction::ToggleStageTrousers);
			if (!hadSoles) host.Execute(EAnimatrixAction::ToggleStageSoles);
			if (toggledShirtWind) host.Execute(EAnimatrixAction::ToggleClothShirtWind);
			if (toggledWind) host.Execute(EAnimatrixAction::ToggleClothWind);
			if (toggledShirt) host.Execute(EAnimatrixAction::ToggleClothShirt);
			if (toggledDoll) host.Execute(EAnimatrixAction::ToggleClothDoll);

			host.Execute(EAnimatrixAction::ModeLocomotion);
			ClothTelemetry off{};
			host.GetClothTelemetry(off);
			StageTelemetry after = Telemetry();
			Check(!off.isActive && Near(after.simSeconds, before.simSeconds, 1.0e-4f) && after.steps == before.steps,
				"switching back from Cloth mode deactivates it and leaves the walk frozen: %.3f s before, %.3f s after",
				before.simSeconds, after.simSeconds);
		}

		void TestFaceCustomization()
		{
			SelfTestPrintf("Animatrix Character Customization:\n");
			Fresh();
			host.AdvanceFrames(2);
			auto& studio = host.FaceStudio();

			// The icons of the tools are 32 x 32 TIFFs that Rococo's TIFF loader reads
			{
				const EAnimatrixAction tools[2] = { EAnimatrixAction::ModeLocomotion, EAnimatrixAction::ModeFace };
				for (auto tool : tools)
				{
					cstr path = host.ToolIconPath(tool);
					struct : Imaging::IImageLoadEvents
					{
						Vec2i span{ 0, 0 };
						int32 opaque = 0, clear = 0;
						HString error;
						void OnError(const char* message) override { error = message; }
						void OnRGBAImage(const Vec2i& s, const RGBAb* data) override
						{
							span = s;
							for (int32 i = 0; i < s.x * s.y; i++) { if (data[i].alpha == 255) opaque++; else if (data[i].alpha == 0) clear++; }
						}
						void OnAlphaImage(const Vec2i& s, const uint8*) override { span = s; }
					} image;

					bool isLoaded = false;
					try
					{
						AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(4096);
						platform.os.installation.LoadResource(path, *buffer, 1024 * 1024);
						isLoaded = platform.graphics.renderer.Textures().DecompressTiff(image, buffer->GetData(), buffer->Length());
					}
					catch (IException& ex)
					{
						image.error = ex.Message();
					}
					Check(path && isLoaded && image.span.x == 32 && image.span.y == 32 && image.opaque > 100 && image.clear > 50, "the icon %s of the toolbar loads as a 32 x 32 RGBA TIFF with a transparent background: %d x %d, %d opaque and %d clear pixels %s",
						path ? path : "(none)", image.span.x, image.span.y, image.opaque, image.clear, image.error.c_str());
				}
			}

			// The toolbar and its File menu
			{
				Vec2i file{ 0,0 }, locomotion{ 0,0 }, face{ 0,0 }, centre{ 0,0 };
				bool hasTools = host.TryGetButtonCentre(EAnimatrixAction::FileMenu, file) && host.TryGetButtonCentre(EAnimatrixAction::ModeLocomotion, locomotion) && host.TryGetButtonCentre(EAnimatrixAction::ModeFace, face);
				Check(hasTools && file.x < locomotion.x && locomotion.x < face.x && file.y < 40 && host.IsOverPanel(face) && !host.TryGetButtonCentre(EAnimatrixAction::FileExit, centre) && !host.IsFileMenuOpen(),
					"the toolbar at the top left has File, then the Locomotion and Character Customization tools, and the File menu is closed");

				ClickButton(EAnimatrixAction::FileMenu);
				host.AdvanceFrames(1);
				Vec2i load{ 0,0 }, save{ 0,0 }, exit{ 0,0 };
				bool hasItems = host.TryGetButtonCentre(EAnimatrixAction::FileLoad, load) && host.TryGetButtonCentre(EAnimatrixAction::FileSave, save) && host.TryGetButtonCentre(EAnimatrixAction::FileExit, exit);
				Check(host.IsFileMenuOpen() && hasItems && load.y < save.y && save.y < exit.y && load.y > file.y && host.IsOverPanel(exit), "File opens a menu below it of Load, Save and Exit");

				ClickButton(EAnimatrixAction::FileMenu);
				host.AdvanceFrames(1);
				Check(!host.IsFileMenuOpen(), "File again closes the menu");

				ClickFileItem(EAnimatrixAction::FileExit);
				Check(host.WasExitRequested() && !host.IsFileMenuOpen(), "File > Exit asks the app to close (recorded under -selftest) and closes the menu");
			}

			// Character Customization
			Check(ClickButton(EAnimatrixAction::ModeFace), "the Character Customization tool is clicked");
			host.AdvanceFrames(2);
			Check(host.Mode() == EAnimatrixMode::Face && host.SelectedTab() == EPanelTab::Face, "the Character Customization tool shows the Face page");

			auto* face = studio.Sculpt();
			if (!face)
			{
				Check(*host.DollError() != 0 || baseline.doll.face.length() == 0, "with no doll or no (Face ...) in the doll file there is no face to sculpt: %s", host.DollError());
				Fresh();
				return;
			}

			Vec3 lo, hi;
			face->GetBindBounds(lo, hi);
			Vec3 centre = (lo + hi) * 0.5f;
			{
				Vec3 eye, target;
				host.GetCameraPose(eye, target);
				Check(Length(eye - target) < 1.5f && Length(eye - target) > 0.2f, "the camera comes in to her face: %.2f m from the point it looks at", Length(eye - target));
			}

			if (options.isNullRenderer)
			{
				cstr log = studio.RendererLog();
				Check(strstr(log, "(face.null-renderer (create-buffer (id ") != nullptr, "the null face renderer logged the buffer of her face in S-expressions: %.120s", log);
				studio.ClearRendererLog();
			}

			// The panel shows the controls of the Face mode only
			{
				Vec2i point{ 0, 0 };
				bool hasFaceControls = host.TryGetButtonCentre(EAnimatrixAction::FaceUndo, point) && host.TryGetButtonCentre(EAnimatrixAction::FaceReset, point) && host.TryGetButtonCentre(EAnimatrixAction::MakeoverSaveNew, point);
				bool hasLocomotion = host.TryGetButtonCentre(EAnimatrixAction::PauseResume, point) || host.TryGetButtonCentre(EAnimatrixAction::SpeedWalk, point) || host.TryGetButtonCentre(EAnimatrixAction::TabStage, point)
					|| host.TryGetButtonCentre(EAnimatrixAction::RestartWalk, point) || host.TryGetSliderPoint(EAnimatrixSetting::Speed, 0.5f, point) || host.TryGetSliderPoint(EAnimatrixSetting::TimeScale, 0.5f, point);
				Check(hasFaceControls && !hasLocomotion, "in the Face mode the panel shows the face controls and none of the Locomotion controls: face %s, locomotion %s", hasFaceControls ? "shown" : "missing", hasLocomotion ? "shown" : "hidden");
			}

			// A left drag on her cheek, away from any node, moves nothing now that the nodes are the only sculpt tool
			Vec3 cheek{ hi.x, centre.y - 0.03f, centre.z + 0.03f };
			int32 v = NearestFrontVertex(*face, cheek);
			Vec2i screen{ 0, 0 };
			bool isOnScreen = v >= 0 && host.TryProjectModelPoint(face->Positions(Face::FaceLod(0))[v], screen);
			Vec3 before = v >= 0 ? face->Positions(Face::FaceLod(0))[v] : Vec3{ 0, 0, 0 };
			int32 editedBeforeCheek = face->EditedVertexCount();
			if (isOnScreen && !host.IsOverPanel(screen)) LeftDrag(screen, 0, -24, 4);
			host.AdvanceFrames(1);
			Vec3 after = v >= 0 ? face->Positions(Face::FaceLod(0))[v] : Vec3{ 0, 0, 0 };
			Check(isOnScreen && Length(after - before) == 0 && face->EditedVertexCount() == editedBeforeCheek, "a left drag up her cheek, away from a node, moves nothing");

			TestFaceNodeDrag(*face);

			// Saved as a makeover in content/save/makeovers/, and loaded back, after moving the first node
			int32 makeoversBefore = studio.ScanMakeovers();
			Face::FaceNodeIndex firstNode(0);
			Face::FaceNode firstBefore;
			Vec2i nodeAt{ 0, 0 };
			Vec3 nodeModel{ 0, 0, 0 };
			if (face->NodeCount() > 0 && face->TryGetNode(firstNode, firstBefore))
			{
				nodeModel = firstBefore.position;
				(void) host.TryProjectModelPoint(nodeModel, nodeAt);
				LeftDrag(nodeAt, 0, -24, 4);
			}
			else
			{
				nodeModel = cheek;
				(void) host.TryProjectModelPoint(cheek, nodeAt);
			}
			host.AdvanceFrames(1);
			int32 edited = face->EditedVertexCount();
			Face::FaceNode firstKept;
			float keptOffset = face->NodeCount() > 0 && face->TryGetNode(firstNode, firstKept) ? firstKept.offset : 0.0f;
			Check(face->NodeCount() == 0 || keptOffset != 0, "the node drag before Save new moves the node %.2f mm", 1000.0f * keptOffset);
			ClickButton(EAnimatrixAction::MakeoverSaveNew);
			host.AdvanceFrames(1);
			HString saved = studio.SelectedMakeover();
			WideFilePath savedPath;
			Format(savedPath, L"%ls%hs", studio.MakeoverFolder(), saved.c_str());
			Check(edited > 0 && saved.length() > 0 && strstr(saved.c_str(), ".doll.s") != nullptr && IO::IsFileExistant(savedPath) && studio.MakeoverCount() == makeoversBefore + 1,
				"Save new saves her face as %s in content/save/makeovers/ (%d makeovers now)", saved.c_str(), studio.MakeoverCount());

			ClickButton(EAnimatrixAction::FaceReset);
			host.AdvanceFrames(1);
			bool wasReset = face->EditedVertexCount() == 0;
			ClickFileItem(EAnimatrixAction::FileLoad);
			Face::FaceNode loadedNode;
			bool isLoaded = face->NodeCount() == 0 || (face->TryGetNode(firstNode, loadedNode) && loadedNode.offset == keptOffset);
			Check(wasReset && face->EditedVertexCount() == edited && isLoaded, "Reset gives her the face of the doll file, and File > Load puts the makeover back exactly: %d vertices", face->EditedVertexCount());

			ClickFileItem(EAnimatrixAction::FileSave);
			Check(Eq(studio.SelectedMakeover(), saved.c_str()) && IO::IsFileExistant(savedPath) && studio.MakeoverCount() == makeoversBefore + 1, "File > Save saves over the selected makeover");

			// Locomotion, wearing any makeover, or (Default)
			ClickButton(EAnimatrixAction::ModeLocomotion);
			host.AdvanceFrames(2);
			TestLocomotionResumes();
			{
				Vec3 eye, target;
				host.GetCameraPose(eye, target);
				Check(host.Mode() == EAnimatrixMode::Locomotion && host.SelectedTab() == EPanelTab::Stage && Length(eye - target) > 1.5f && face->EditedVertexCount() == edited,
					"the Locomotion tool goes back to the walk, the camera back out, and she keeps the face she was given");
			}

			// The panel shows the controls of the Locomotion mode only
			{
				Vec2i point{ 0, 0 };
				bool hasLocomotion = host.TryGetButtonCentre(EAnimatrixAction::PauseResume, point) && host.TryGetButtonCentre(EAnimatrixAction::SpeedWalk, point) && host.TryGetButtonCentre(EAnimatrixAction::TabStage, point)
					&& host.TryGetSliderPoint(EAnimatrixSetting::Speed, 0.5f, point);
				bool hasFaceControls = host.TryGetButtonCentre(EAnimatrixAction::FaceUndo, point) || host.TryGetButtonCentre(EAnimatrixAction::FaceReset, point) || host.TryGetButtonCentre(EAnimatrixAction::MakeoverSaveNew, point)
					|| host.TryGetButtonCentre(EAnimatrixAction::MakeoverNext, point) || host.TryGetButtonCentre(EAnimatrixAction::MakeoverPrevious, point);
				Check(hasLocomotion && !hasFaceControls && face->EditedVertexCount() == edited, "back in Locomotion the panel shows the locomotion controls and none of the face controls: locomotion %s, face %s", hasLocomotion ? "shown" : "missing", hasFaceControls ? "shown" : "hidden");
			}

			// Clean up
			Check(studio.DeleteMakeover(saved.c_str()) && !IO::IsFileExistant(savedPath) && studio.ScanMakeovers() == makeoversBefore && *studio.SelectedMakeover() == 0, "the test makeover is deleted");
			host.Execute(EAnimatrixAction::FaceReset);
			Fresh();
		}

		void TestStatusLine()
		{
			SelfTestPrintf("Animatrix status line:\n");

			// A doll that has its file but not its textures says why in the status line, and says what to do if there was no -assets:
			if (*host.DollError() == 0)
			{
				Check(host.LoadPreset(host.PresetPingPath()), "the preset loads again to read the status line it leaves");
				StageTelemetry t;
				host.GetTelemetry(t);
				bool saysUntextured = strstr(host.Status(), "untextured") != nullptr;
				Check(saysUntextured == (t.untexturedSections > 0), "the status line says the doll is untextured exactly when sections lack their texture (%d do): %s", t.untexturedSections, host.Status());
				if (t.untexturedSections > 0 && options.assets.length() == 0)
				{
					Check(strstr(host.Status(), "-assets:") != nullptr, "without -assets: the status line tells her how to get the textures");
				}
			}

			platform.graphics.gui.LogMessage("%s", "Animatrix self-test message");
			host.AdvanceFrames(1);
			Check(strstr(host.Status(), "Animatrix self-test message") != nullptr, "a message logged by the platform shows in the status line: %s", host.Status());

			if (host.Config().lighting.skyBox.length() > 0 && *host.DollError() == 0)
			{
				Check(platform.graphics.scene.GetSkyboxCubeId().value != 0 && platform.graphics.scene.GetEnvironmentMap().value != 0, "the sky box %s is both the sky and the environment map", host.Config().lighting.skyBox.c_str());
			}
		}
	
		void TestShoeDesign()
		{
			SelfTestPrintf("Animatrix Shoe Design:\n");

			// 1. Verify the Shoe Design toolbar icon is a valid 32x32 RGBA TIFF
			{
				cstr path = host.ToolIconPath(EAnimatrixAction::ModeShoeDesign);
				struct : Imaging::IImageLoadEvents
				{
					Vec2i span{ 0, 0 };
					int32 opaque = 0, clear = 0;
					void OnError(const char*) override {}
					void OnRGBAImage(const Vec2i& s, const RGBAb* data) override
					{
						span = s;
						for (int32 i = 0; i < s.x * s.y; i++) { if (data[i].alpha == 255) opaque++; else if (data[i].alpha == 0) clear++; }
					}
					void OnAlphaImage(const Vec2i&, const uint8*) override {}
				} image;

				bool isLoaded = false;
				if (path && *path)
				{
					try
					{
						AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(4096);
						platform.os.installation.LoadResource(path, *buffer, 1024 * 1024);
						isLoaded = platform.graphics.renderer.Textures().DecompressTiff(image, buffer->GetData(), buffer->Length());
					}
					catch (IException&) {}
				}
				Check(isLoaded && image.span.x == 32 && image.span.y == 32 && image.opaque > 0 && image.clear > 0, "the Shoe Design tool icon (%s) loads as a 32x32 RGBA TIFF", path ? path : "(null)");
			}

			// 2. Activate Shoe Design mode and verify diagnostics, layer modes, leg modes, bones and overlays
			host.Execute(EAnimatrixAction::ModeShoeDesign);
			host.AdvanceFrames(2);
			Check(host.Mode() == EAnimatrixMode::ShoeDesign && host.SelectedTab() == EPanelTab::ShoeDesign, "the Shoe Design tool activates ShoeDesign mode and tab");

			ShoeDesignTelemetry st{};
			host.GetShoeDesignTelemetry(st);
			Check(st.isActive && st.hasDoll, "Shoe Design stage is active with the doll loaded");
			Check(st.diagnostics.totalTriangles > 0 && st.diagnostics.outwardWoundCount > 0 && (st.diagnostics.outwardWoundCount + st.diagnostics.inwardWoundCount + st.diagnostics.degenerateCount == st.diagnostics.totalTriangles),
				"Shoe Design reports valid mesh and winding diagnostics (%d tris, out:%d, in:%d)",
				st.diagnostics.totalTriangles, st.diagnostics.outwardWoundCount, st.diagnostics.inwardWoundCount);

			host.Execute(EAnimatrixAction::ShoeLayerCycleSole);
			host.Execute(EAnimatrixAction::ShoeLegTranslucentWire);
			host.Execute(EAnimatrixAction::ToggleShoeBones);
			host.Execute(EAnimatrixAction::ToggleShoeNormals);
			host.Execute(EAnimatrixAction::ToggleShoeWinding);
			host.Execute(EAnimatrixAction::ToggleShoeWireOverlay);
			host.AdvanceFrames(2);

			host.GetShoeDesignTelemetry(st);
			Check(st.layerModes[(int32)Apparel::EShoeLayer::Sole] == Apparel::EShoeLayerRenderMode::Translucent
				&& st.legMode == Apparel::ELegDisplayMode::TranslucentWire
				&& st.showBones && st.showNormals && st.showWinding && st.showWireframeOverlay,
				"Shoe Design toggles layer mode, lower-leg mode, inner bones, normals, winding and wireframe overlay");

			// 2b. Every upper style must wind every shoe triangle outward, with no degenerate triangles
			{
				const EAnimatrixAction styleActions[5] = { EAnimatrixAction::ShoeUpperNone, EAnimatrixAction::ShoeUpperShoe, EAnimatrixAction::ShoeUpperOpenToe, EAnimatrixAction::ShoeUpperSandal, EAnimatrixAction::ShoeUpperBoot };
				cstr styleNames[5] = { "None", "Shoe", "Open", "Sandal", "Boot" };
				for (int32 i = 0; i < 5; i++)
				{
					host.Execute(styleActions[i]);
					host.AdvanceFrames(2);
					host.GetShoeDesignTelemetry(st);
					Check(st.diagnostics.totalTriangles > 0 && st.diagnostics.inwardWoundCount == 0 && st.diagnostics.degenerateCount == 0,
						"the %s upper style winds every shoe triangle outward (%d tris, out:%d, in:%d, degenerate:%d)",
						styleNames[i], st.diagnostics.totalTriangles, st.diagnostics.outwardWoundCount, st.diagnostics.inwardWoundCount, st.diagnostics.degenerateCount);
				}
				host.Execute(EAnimatrixAction::ShoeUpperShoe);
				host.AdvanceFrames(2);
			}

			// 2b2. Every toe-cap algorithm (Quartic, Concentric) winds every triangle outward with 0 degenerates on Shoe and Boot
			{
				const EAnimatrixAction toeActions[2] = { EAnimatrixAction::ShoeToeCapQuartic, EAnimatrixAction::ShoeToeCapConcentric };
				cstr toeNames[2] = { "Quartic", "Concentric" };
				const EAnimatrixAction closedStyles[2] = { EAnimatrixAction::ShoeUpperShoe, EAnimatrixAction::ShoeUpperBoot };
				cstr closedNames[2] = { "Shoe", "Boot" };
				for (int32 s = 0; s < 2; s++)
				{
					host.Execute(closedStyles[s]);
					for (int32 m = 0; m < 2; m++)
					{
						host.Execute(toeActions[m]);
						host.AdvanceFrames(2);
						host.GetShoeDesignTelemetry(st);
						Check(st.diagnostics.totalTriangles > 0 && st.diagnostics.inwardWoundCount == 0 && st.diagnostics.degenerateCount == 0,
							"the %s style with %s toe cap winds every triangle outward (%d tris, out:%d, in:%d, degenerate:%d)",
							closedNames[s], toeNames[m], st.diagnostics.totalTriangles, st.diagnostics.outwardWoundCount, st.diagnostics.inwardWoundCount, st.diagnostics.degenerateCount);
					}
				}
				host.Execute(EAnimatrixAction::ShoeToeCapQuartic);
				host.Execute(EAnimatrixAction::ShoeUpperShoe);
				host.AdvanceFrames(2);
			}

			// 2b3. The Dutch clog toe cap controls: Toe cap arch and Match foot top, in every toe cap mode, and the join seam of Quartic and Concentric
			{
				const EAnimatrixAction toeActions[2] = { EAnimatrixAction::ShoeToeCapQuartic, EAnimatrixAction::ShoeToeCapConcentric };
				cstr toeNames[2] = { "Quartic", "Concentric" };
				auto setMatch = [&](bool match)
				{
					host.GetShoeDesignTelemetry(st);
					// Read the state back through the soles settings of the stage telemetry
					StageTelemetry stageT{};
					host.GetTelemetry(stageT);
					if (stageT.soles.matchFootTop != match) host.Execute(EAnimatrixAction::ShoeMatchFootTop);
					host.AdvanceFrames(2);
				};
				host.Execute(EAnimatrixAction::ShoeUpperShoe);
				for (int32 m = 0; m < 2; m++)
				{
					host.Execute(toeActions[m]);
					host.SetSetting(EAnimatrixSetting::ShoeToeCapArch, 0.0f);
					setMatch(false);
					host.AdvanceFrames(2);
					host.GetShoeDesignTelemetry(st);
					float baseTop[2] = { st.diagnostics.toeCapTopZ[0], st.diagnostics.toeCapTopZ[1] };
					float baseLip = max(st.diagnostics.toeCapJoinLip[0], st.diagnostics.toeCapJoinLip[1]);
					int32 baseTris = st.diagnostics.totalTriangles;
					Check(st.diagnostics.forefootConcaveCount[0] == 0 && st.diagnostics.forefootConcaveCount[1] == 0,
						"the sole outline of the %s toe cap spreads evenly round the toes without concave turns (left %d, right %d)",
						toeNames[m], st.diagnostics.forefootConcaveCount[0], st.diagnostics.forefootConcaveCount[1]);
					Check(st.diagnostics.maxLiningPokeThrough[0] <= 0.0f && st.diagnostics.maxLiningPokeThrough[1] <= 0.0f,
						"the lining of the %s toe cap stays inside the outer upper (worst poke-through left %.5f m, right %.5f m)",
						toeNames[m], st.diagnostics.maxLiningPokeThrough[0], st.diagnostics.maxLiningPokeThrough[1]);
					Check(st.diagnostics.toeTipMaxTurnDeg[0] < 22.0f && st.diagnostics.toeTipMaxTurnDeg[1] < 22.0f,
						"the sole outline of the %s toe cap has a rounded shoe-last toe nose (largest turn left %.2f deg, right %.2f deg, limit 22 deg)",
						toeNames[m], st.diagnostics.toeTipMaxTurnDeg[0], st.diagnostics.toeTipMaxTurnDeg[1]);
					Check(baseLip <= 0.002f, "the %s toe cap joins the instep without an upward lip (join lip %.4f m, limit 0.002 m)", toeNames[m], baseLip);

					struct Variant { float arch; bool match; cstr name; };
					const Variant variants[4] = { { 0.04f, false, "toe cap arch +0.040 m" }, { -0.015f, false, "toe cap arch -0.015 m" }, { 0.0f, true, "match foot top" }, { 0.04f, true, "match foot top with toe cap arch +0.040 m" } };
					float tops[4] = { 0, 0, 0, 0 };
					for (int32 v = 0; v < 4; v++)
					{
						host.SetSetting(EAnimatrixSetting::ShoeToeCapArch, variants[v].arch);
						setMatch(variants[v].match);
						host.AdvanceFrames(2);
						host.GetShoeDesignTelemetry(st);
						const auto& dg = st.diagnostics;
						tops[v] = 0.5f * (dg.toeCapTopZ[0] + dg.toeCapTopZ[1]);
						bool finite = isfinite(dg.toeCapTopZ[0]) && isfinite(dg.toeCapTopZ[1]) && isfinite(dg.toeCapJoinLip[0]) && isfinite(dg.toeCapJoinLip[1]);
						Check(dg.forefootConcaveCount[0] == 0 && dg.forefootConcaveCount[1] == 0,
							"the sole outline of the %s toe cap with %s has no concave turns round the toes (left %d, right %d)",
							toeNames[m], variants[v].name, dg.forefootConcaveCount[0], dg.forefootConcaveCount[1]);
						Check(dg.maxLiningPokeThrough[0] <= 0.0f && dg.maxLiningPokeThrough[1] <= 0.0f,
							"the lining of the %s toe cap with %s stays inside the outer upper (worst poke-through left %.5f m, right %.5f m)",
							toeNames[m], variants[v].name, dg.maxLiningPokeThrough[0], dg.maxLiningPokeThrough[1]);
						Check(dg.toeTipMaxTurnDeg[0] < 22.0f && dg.toeTipMaxTurnDeg[1] < 22.0f,
							"the sole outline of the %s toe cap with %s has a rounded shoe-last toe nose (largest turn left %.2f deg, right %.2f deg, limit 22 deg)",
							toeNames[m], variants[v].name, dg.toeTipMaxTurnDeg[0], dg.toeTipMaxTurnDeg[1]);
						Check(dg.totalTriangles > 0 && dg.inwardWoundCount == 0 && dg.degenerateCount == 0 && finite,
							"the %s toe cap with %s winds every triangle outward with finite positions (%d tris, in:%d, degenerate:%d)",
							toeNames[m], variants[v].name, dg.totalTriangles, dg.inwardWoundCount, dg.degenerateCount);
					}
					float base = 0.5f * (baseTop[0] + baseTop[1]);
					Check(tops[0] > base + 0.010f, "the %s toe cap rises with toe cap arch +0.040 m (top %.4f m, was %.4f m)", toeNames[m], tops[0], base);
					Check(tops[1] < base - 0.002f, "the %s toe cap lowers with toe cap arch -0.015 m (top %.4f m, was %.4f m)", toeNames[m], tops[1], base);
					Check(fabsf(tops[2] - base) > 0.001f, "the %s toe cap changes shape with match foot top (top %.4f m, was %.4f m)", toeNames[m], tops[2], base);
					Check(tops[3] > tops[2] + 0.010f, "the %s toe cap stacks toe cap arch +0.040 m on the matched foot top (top %.4f m, matched %.4f m)", toeNames[m], tops[3], tops[2]);
					host.SetSetting(EAnimatrixSetting::ShoeToeCapArch, 0.0f);
					setMatch(false);
					host.AdvanceFrames(2);
					host.GetShoeDesignTelemetry(st);
					Check(st.diagnostics.totalTriangles == baseTris && fabsf(st.diagnostics.toeCapTopZ[0] - baseTop[0]) < 1.0e-6f,
						"the %s toe cap returns to its default shape when the clog controls are reset (%d tris, top %.4f m)", toeNames[m], st.diagnostics.totalTriangles, st.diagnostics.toeCapTopZ[0]);
				}
				host.Execute(EAnimatrixAction::ShoeToeCapQuartic);
				host.Execute(EAnimatrixAction::ShoeUpperShoe);
				host.AdvanceFrames(2);
			}

			// 2b-2. The lining clears the foot, and the lower sides fall smoothly from the quarter to the vamp without needle triangles
			{
				const EAnimatrixAction toeActions[2] = { EAnimatrixAction::ShoeToeCapQuartic, EAnimatrixAction::ShoeToeCapConcentric };
				cstr toeNames[2] = { "Quartic", "Concentric" };
				host.Execute(EAnimatrixAction::ShoeUpperShoe);
				for (int32 m = 0; m < 2; m++)
				{
					host.Execute(toeActions[m]);
					host.AdvanceFrames(2);
					host.GetShoeDesignTelemetry(st);
					const auto& dg = st.diagnostics;
					Check(dg.footAboveLiningCount[0] == 0 && dg.footAboveLiningCount[1] == 0,
						"no foot vertex pokes through the lining of the Shoe with the %s toe cap (left %d, right %d)", toeNames[m], dg.footAboveLiningCount[0], dg.footAboveLiningCount[1]);
					Check(dg.maxSideNeedleSpan[0] < 0.012f && dg.maxSideNeedleSpan[1] < 0.012f,
						"the lower sides of the Shoe with the %s toe cap fall smoothly from the quarter to the vamp, without needle triangles (largest steep narrow span left %.4f m, right %.4f m, limit 0.012 m)",
						toeNames[m], dg.maxSideNeedleSpan[0], dg.maxSideNeedleSpan[1]);
				}
				host.Execute(EAnimatrixAction::ShoeUpperOpenToe);
				host.AdvanceFrames(2);
				host.GetShoeDesignTelemetry(st);
				Check(st.diagnostics.footAboveLiningCount[0] == 0 && st.diagnostics.footAboveLiningCount[1] == 0,
					"no foot vertex pokes through the lining of the Open-toe upper, the big toe at the cut arch included (left %d, right %d)",
					st.diagnostics.footAboveLiningCount[0], st.diagnostics.footAboveLiningCount[1]);
				Check(st.diagnostics.maxLiningPokeThrough[0] <= 0.0f && st.diagnostics.maxLiningPokeThrough[1] <= 0.0f && st.diagnostics.inwardWoundCount == 0 && st.diagnostics.degenerateCount == 0,
					"the Open-toe lining stays inside the outer upper and every triangle winds outward (poke-through left %.5f m, right %.5f m, in:%d, degenerate:%d)",
					st.diagnostics.maxLiningPokeThrough[0], st.diagnostics.maxLiningPokeThrough[1], st.diagnostics.inwardWoundCount, st.diagnostics.degenerateCount);
				host.Execute(EAnimatrixAction::ShoeToeCapQuartic);
				host.Execute(EAnimatrixAction::ShoeUpperShoe);
				host.AdvanceFrames(2);
			}

			// 2c. A clean left click in the viewport picks the shoe triangle under the cursor, and the pick follows the camera projection, top to bottom
			{
				host.Execute(EAnimatrixAction::ShoeViewReset);
				host.AdvanceFrames(2);

				Vec2i span;
				GuiRect panelRect;
				host.GetPanelLayout(span, panelRect);

				auto sendMouse = [&](Vec2i at, uint16 flags)
				{
					MouseEvent me = {};
					me.cursorPos = at;
					me.uButtons.data.buttonFlags = flags;
					host.SendMouse(me);
				};
				auto click = [&](Vec2i at)
				{
					sendMouse(at, 0);
					sendMouse(at, MouseEvent::LDown);
					sendMouse(at, MouseEvent::LUp);
					host.AdvanceFrames(1);
					ShoeDesignTelemetry t{};
					host.GetShoeDesignTelemetry(t);
					return t.pick;
				};

				// Where a world point is drawn on the screen, by the camera the renderer is given
				auto project = [&](cr_vec3 world, Vec2& screen)
				{
					Matrix4x4 worldToScreen;
					host.GetWorldToScreen(worldToScreen);
					Vec4 clip = worldToScreen * Vec4{ world.x, world.y, world.z, 1.0f };
					if (!isfinite(clip.w) || clip.w <= 0.001f) return false;
					screen = Vec2{ (clip.x / clip.w + 1.0f) * 0.5f * span.x, (1.0f - clip.y / clip.w) * 0.5f * span.y };
					return true;
				};

				// Scan the viewport on a grid of clicks
				host.GetShoeDesignTelemetry(st);
				int32 total = st.diagnostics.totalTriangles;
				int32 hits = 0, misses = 0, projected = 0, onCursor = 0;
				bool sawLeft = false, sawRight = false, valid = true;
				float worstPixels = 0;
				Vec2i firstHit{ -1, -1 };
				Vec2i topCursor{ 0, 0x7FFFFFFF }, bottomCursor{ 0, -1 };
				Vec3 topPoint{ 0, 0, 0 }, bottomPoint{ 0, 0, 0 };
				Vec2i missAt{ -1, -1 };
				for (int32 y = 40; y < span.y - 20; y += 24)
				{
					for (int32 x = 20; x < panelRect.left - 10; x += 24)
					{
						Vec2i at{ x, y };
						if (host.IsOverPanel(at)) continue;
						auto pk = click(at);
						if (!pk.hit)
						{
							misses++;
							if (missAt.x < 0) missAt = at;
							continue;
						}
						hits++;
						if (firstHit.x < 0) firstHit = at;
						if (pk.triangleIndex < 0 || pk.triangleIndex >= total) valid = false;
						if ((int32)pk.layer < 0 || (int32)pk.layer >= (int32)Apparel::EShoeLayer::Count) valid = false;
						else if (pk.layerTriangleIndex < 0 || pk.layerTriangleIndex >= st.diagnostics.layers[(int32)pk.layer].triangleCount) valid = false;
						if (pk.footSide != 0 && pk.footSide != 1) valid = false;
						if (fabsf(Length(pk.faceNormal) - 1.0f) > 0.01f) valid = false;
						if (pk.footSide == 1) sawRight = true; else sawLeft = true;
						if (y < topCursor.y) { topCursor = at; topPoint = pk.hitPoint; }
						if (y > bottomCursor.y) { bottomCursor = at; bottomPoint = pk.hitPoint; }

						Vec2 s;
						if (!project(pk.hitPoint, s)) continue;
						projected++;
						float dx = s.x - (x + 0.5f), dy = s.y - (y + 0.5f);
						float d = sqrtf(dx * dx + dy * dy);
						worstPixels = max(worstPixels, d);
						if (d <= 3.0f) onCursor++;
					}
				}

				Check(hits > 0 && misses > 0, "left clicks in the Shoe Design viewport pick shoe triangles (%d hits) and miss on empty space (%d misses)", hits, misses);
				Check(hits > 0 && valid, "every picked triangle has a valid global index, layer, layer index, foot side and unit normal");
				Check(sawLeft && sawRight, "the picked triangles name their foot (left seen: %s, right seen: %s)", sawLeft ? "yes" : "no", sawRight ? "yes" : "no");
				Check(projected > 0 && onCursor == projected, "each picked hit point projects back onto the clicked pixel, so the click ray follows the camera projection (%d of %d within 3 px, worst %.2f px)", onCursor, projected, worstPixels);

				Vec2 screenTop, screenBottom;
				bool ordered = topCursor.y < bottomCursor.y && project(topPoint, screenTop) && project(bottomPoint, screenBottom) && screenTop.y < screenBottom.y;
				Check(ordered, "a click higher on the screen picks a point higher on the screen, so the pick is not vertically inverted (rows %d and %d)", topCursor.y, bottomCursor.y);

				// A press in the viewport released over the panel is no click, and leaves no press behind for the next release
				if (firstHit.x >= 0)
				{
					auto before = click(firstHit);
					Vec2i onPanel{ panelRect.left + 20, span.y / 2 };
					sendMouse(firstHit, 0);
					sendMouse(firstHit, MouseEvent::LDown);
					sendMouse(onPanel, MouseEvent::LUp);
					sendMouse(onPanel, 0);
					host.AdvanceFrames(1);
					ShoeDesignTelemetry t{};
					host.GetShoeDesignTelemetry(t);
					Check(before.hit && t.pick.hit && t.pick.triangleIndex == before.triangleIndex, "a press in the viewport released over the panel does not pick, and keeps the earlier pick (#%d)", t.pick.triangleIndex);

					// A drag is no click either
					sendMouse(firstHit, 0);
					sendMouse(firstHit, MouseEvent::LDown);
					Vec2i dragged{ firstHit.x + 12, firstHit.y };
					sendMouse(dragged, 0);
					sendMouse(firstHit, 0);
					sendMouse(firstHit, MouseEvent::LUp);
					host.AdvanceFrames(1);
					host.GetShoeDesignTelemetry(t);
					Check(t.pick.hit && t.pick.triangleIndex == before.triangleIndex, "a left drag of more than 4 px in the viewport turns the view and does not pick");
				}

				// A click on empty space clears the pick
				if (missAt.x >= 0 && firstHit.x >= 0)
				{
					host.Execute(EAnimatrixAction::ShoeViewReset);
					host.AdvanceFrames(2);
					auto before = click(firstHit);
					auto after = click(missAt);
					Check(before.hit && !after.hit && after.triangleIndex == -1, "a click on empty space misses and clears the pick");
				}

				// ClearPick through a shoe rebuild: changing the upper style rebuilds the shoes and clears the pick
				if (firstHit.x >= 0)
				{
					auto before = click(firstHit);
					host.Execute(EAnimatrixAction::ShoeUpperBoot);
					host.AdvanceFrames(2);
					ShoeDesignTelemetry t{};
					host.GetShoeDesignTelemetry(t);
					Check(before.hit && !t.pick.hit, "rebuilding the shoes clears the picked triangle");
					host.Execute(EAnimatrixAction::ShoeUpperShoe);
					host.AdvanceFrames(2);
				}
			}

			// 3. Return cleanly to Locomotion mode
			host.Execute(EAnimatrixAction::ModeLocomotion);
			host.AdvanceFrames(2);
			Check(host.Mode() == EAnimatrixMode::Locomotion, "leaving Shoe Design returns cleanly to Locomotion mode");
		}
	};
}

namespace Rococo::Animatrix
{
	int32 RunAnimatrixSelfTests(Platform& platform, IAnimatrixTestHost& host, const AnimatrixOptions& options)
	{
		Rococo::OS::SetBreakPoints(Rococo::OS::Flags::BreakFlag_None);
		SelfTest test(platform, host, options);
		return test.Run();
	}
}
