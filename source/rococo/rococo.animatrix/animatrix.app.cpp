// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The animatrix app: an MPLAT IApp, as Hyperverse's is. It owns the stage and the GR overlay, routes the keys and the mouse, cycles the presets in content/animatrix/, hot reloads the active preset when it is saved
// (the mechanism of HV: IOS::EnumerateModifiedFiles each frame, on the content directory that mplat monitors) and runs the self-tests of -selftest
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.ui.h>
#include <rococo.clock.h>
#include <rococo.gui.retained.h>
#include <rococo.sexml.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <components/rococo.ecs.h>
#include <math.h>
#include <stdarg.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Gui;
using namespace Rococo::Animatrix;
using namespace Rococo::Dolls::IK;

namespace
{
	constexpr cstr PRESET_FOLDER = "!animatrix/";
	constexpr cstr DEFAULT_PRESET = "!animatrix/default.sexml";
	constexpr cstr SELFTEST_PRESET = "!animatrix/selftest.hotreload.sexml";
	constexpr int32 MAX_PRESETS = 64;

	// Raw Windows virtual key codes, as the VKCode_ names of rococo.vkeys.h do not cover the OEM keys
	enum : uint16
	{
		KEY_TAB = 0x09,
		KEY_SPACE = 0x20,
		KEY_1 = 0x31,
		KEY_2 = 0x32,
		KEY_3 = 0x33,
		KEY_4 = 0x34,
		KEY_R = 0x52,
		KEY_ADD = 0x6B,       // Numpad +
		KEY_SUBTRACT = 0x6D,  // Numpad -
		KEY_OEM_PLUS = 0xBB,  // = and +
		KEY_OEM_MINUS = 0xBD, // - and _
		KEY_OEM_PERIOD = 0xBE,
		KEY_OEM_4 = 0xDB,     // [
		KEY_OEM_6 = 0xDD      // ]
	};

	const float TIME_SCALE_STEPS[] = { 0.05f, 0.1f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };

	bool EndsWith(cstr s, cstr suffix)
	{
		size_t n = strlen(s);
		size_t m = strlen(suffix);
		return n >= m && EqI(s + n - m, suffix);
	}

	float NextTimeScale(float current, int32 direction)
	{
		int32 n = (int32)(sizeof TIME_SCALE_STEPS / sizeof TIME_SCALE_STEPS[0]);
		if (direction > 0)
		{
			for (int32 i = 0; i < n; i++) if (TIME_SCALE_STEPS[i] > current + 0.001f) return TIME_SCALE_STEPS[i];
			return TIME_SCALE_STEPS[n - 1];
		}
		else
		{
			for (int32 i = n - 1; i >= 0; i--) if (TIME_SCALE_STEPS[i] < current - 0.001f) return TIME_SCALE_STEPS[i];
			return TIME_SCALE_STEPS[0];
		}
	}

	class AnimatrixApp final : public IApp, public IScene, public IEventCallback<FileModifiedArgs>, public IAnimatrixActions
	{
		Platform& platform;
		AnimatrixOptions options;
		AutoFree<IStage> stage;
		AutoFree<IAnimatrixGui> gui;

		AnimatrixConfig config;
		HString presetPing;
		HString presets[MAX_PRESETS];
		int32 presetCount = 0;
		HString status;

		int64 frameCount = 0;
		bool isDragging = false;

		// While recording, Execute logs the action rather than doing it, for the self-test of the buttons
		bool isRecordingActions = false;
		EAnimatrixAction recordedActions[64];
		int32 recordedCount = 0;

		int32 hotReloads = 0;
	public:
		AnimatrixApp(Platform& _platform, const AnimatrixOptions& _options) : platform(_platform), options(_options)
		{
			stage = CreateStage(platform);
			gui = CreateAnimatrixGui(platform, *this);
		}

		void Free() override
		{
			delete this;
		}

		// ---- IScene, to the platform's scene, with the GR overlay and the log drawn over it ----

		RGBA GetClearColour() const override
		{
			return platform.graphics.scene.GetClearColour();
		}

		void OnGuiResize(Vec2i screenSpan) override
		{
			UNUSED(screenSpan);
		}

		void RenderGui(IGuiRenderContext& g) override
		{
			if (platform.graphics.GR.IsVisible())
			{
				platform.graphics.GR_Custodian.Render(g, platform.graphics.GR);
			}

			platform.graphics.gui.RenderLog(g);
		}

		void GetCamera(Matrix4x4& worldToScreen, Matrix4x4& world, Matrix4x4& proj, Vec4& eye, Vec4& viewDir) override
		{
			platform.graphics.scene.GetCamera(worldToScreen, world, proj, eye, viewDir);
		}

		ID_CUBE_TEXTURE GetEnvironmentMap() const override
		{
			return platform.graphics.scene.GetEnvironmentMap();
		}

		ID_CUBE_TEXTURE GetSkyboxCubeId() const override
		{
			return platform.graphics.scene.GetSkyboxCubeId();
		}

		void RenderObjects(IRenderContext& rc, EShadowCasterFilter filter) override
		{
			platform.graphics.scene.RenderObjects(rc, filter);
		}

		Lights GetLights() const override
		{
			return platform.graphics.scene.GetLights();
		}

		void RenderShadowPass(const DepthRenderData& drd, IRenderContext& rc, EShadowCasterFilter filter) override
		{
			platform.graphics.scene.RenderShadowPass(drd, rc, filter);
		}

		// ---- Presets ----

		void ScanPresets()
		{
			presetCount = 0;

			WideFilePath folder;
			platform.os.installation.ConvertPingPathToSysPath(PRESET_FOLDER, folder);

			struct : IEventCallback<IO::FileItemData>
			{
				AnimatrixApp* app;
				void OnEvent(IO::FileItemData& item) override
				{
					if (item.isDirectory) return;

					U8FilePath u8;
					Assign(u8, item.itemRelContainer);
					if (!EndsWith(u8, ".sexml") || EndsWith(u8, ".hotreload.sexml")) return;

					if (app->presetCount < MAX_PRESETS)
					{
						char ping[U8FilePath::CAPACITY + 16];
						SafeFormat(ping, "%s%s", PRESET_FOLDER, u8.buf);
						app->presets[app->presetCount++] = ping;
					}
				}
			} onFile;
			onFile.app = this;

			try
			{
				IO::ForEachFileInDirectory(folder, onFile, false);
			}
			catch (IException& ex)
			{
				platform.graphics.gui.LogMessage("Animatrix: could not list %s: %s", PRESET_FOLDER, ex.Message());
			}

			// Sorted by name, so next and previous go in a known order
			for (int32 i = 1; i < presetCount; i++)
			{
				for (int32 j = i; j > 0 && strcmp(presets[j - 1].c_str(), presets[j].c_str()) > 0; j--)
				{
					HString t = presets[j];
					presets[j] = presets[j - 1];
					presets[j - 1] = t;
				}
			}
		}

		int32 PresetIndex() const
		{
			for (int32 i = 0; i < presetCount; i++)
			{
				if (platform.os.installation.DoPingsMatch(presets[i], presetPing)) return i;
			}
			return -1;
		}

		static void ToPresetPing(cstr name, char* ping, size_t capacity)
		{
			if (name == nullptr || *name == 0)
			{
				SafeFormat(ping, capacity, "%s", DEFAULT_PRESET);
			}
			else if (*name == '!' || *name == '#')
			{
				SafeFormat(ping, capacity, "%s", name);
			}
			else
			{
				SafeFormat(ping, capacity, "%s%s%s", PRESET_FOLDER, name, EndsWith(name, ".sexml") ? "" : ".sexml");
			}
		}

		void SetStatus(cstr format, ...)
		{
			char text[1024];
			va_list args;
			va_start(args, format);
			SafeVFormat(text, sizeof text, format, args);
			va_end(args);
			status = text;
			platform.graphics.gui.LogMessage("Animatrix: %s", text);
		}

		// Loads the preset. On an error the config is left as it was and the status says what went wrong and where
		bool TryLoad(cstr pingPath, AnimatrixConfig& target)
		{
			try
			{
				LoadConfig(platform.os.installation, pingPath, target);
				return true;
			}
			catch (Sex::ParseException& ex)
			{
				SetStatus("%s line %d pos %d: %s", pingPath, ex.Start().y, ex.Start().x, ex.Message());
			}
			catch (IException& ex)
			{
				SetStatus("%s: %s", pingPath, ex.Message());
			}
			return false;
		}

		void SwitchPreset(cstr pingPath)
		{
			AnimatrixConfig loaded;
			if (!TryLoad(pingPath, loaded))
			{
				return;
			}

			presetPing = pingPath;
			config = loaded;
			stage->Build(config);
			ReportDollError("Loaded");
		}

		void ReportDollError(cstr verb)
		{
			if (*stage->DollError())
			{
				SetStatus("%s %s, but %s", verb, presetPing.c_str(), stage->DollError());
			}
			else
			{
				SetStatus("%s %s", verb, presetPing.c_str());
			}
		}

		void ReloadPreset(cstr why)
		{
			AnimatrixConfig loaded;
			if (!TryLoad(presetPing, loaded))
			{
				return;
			}

			config = loaded;
			bool isRebuilt = stage->Apply(config);
			char verb[128];
			SafeFormat(verb, "%s: %s", why, isRebuilt ? "stage rebuilt from" : "walk applied live from");
			ReportDollError(verb);
		}

		void CyclePreset(int32 delta)
		{
			ScanPresets();
			if (presetCount == 0)
			{
				SetStatus("No presets in %s", PRESET_FOLDER);
				return;
			}

			int32 index = PresetIndex();
			index = index < 0 ? 0 : (index + delta + presetCount) % presetCount;
			SwitchPreset(presets[index]);
		}

		// The live state of the stage, as a config, so a save keeps what the buttons changed
		void CaptureLiveState(AnimatrixConfig& live) const
		{
			live = config;
			live.playback.speed = stage->TargetSpeed();
			live.playback.timeScale = stage->TimeScale();

			StageTelemetry t;
			stage->GetTelemetry(t);
			live.stage.camera = t.camera;
			live.stage.stepsEnabled = t.stepsEnabled;

			WalkSettings walk;
			if (stage->TryGetLiveWalkSettings(walk))
			{
				live.walk = walk;
			}
		}

		// Saves beside the preset as <name>.saved.sexml, so the commented presets are never overwritten
		bool SavePreset(HString& savedPing)
		{
			char ping[U8FilePath::CAPACITY];
			cstr src = presetPing.c_str();
			size_t len = strlen(src);
			if (EndsWith(src, ".saved.sexml"))
			{
				SafeFormat(ping, "%s", src);
			}
			else if (EndsWith(src, ".sexml"))
			{
				SafeFormat(ping, "%.*s.saved.sexml", (int)(len - 6), src);
			}
			else
			{
				SafeFormat(ping, "%s.saved.sexml", src);
			}

			try
			{
				AnimatrixConfig live;
				CaptureLiveState(live);

				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(ping, sysPath);
				SaveConfig(sysPath, live);
				savedPing = ping;
				SetStatus("Saved %s", ping);
				return true;
			}
			catch (IException& ex)
			{
				SetStatus("Could not save %s: %s", ping, ex.Message());
				return false;
			}
		}

		// ---- IApp ----

		void OnCreate() override
		{
			if (options.assets.length() > 0)
			{
				// The doll's textures come from the cooked assets, as HV and mhost take them
				WideFilePath wPath;
				Format(wPath, L"%hs", options.assets.c_str());
				platform.os.installation.AddAssetDirectoryOverride(wPath, "!textures/dolls/");
			}

			gui->Build();
			ScanPresets();

			char ping[U8FilePath::CAPACITY];
			ToPresetPing(options.config, ping, sizeof ping);

			// On an error the stage still shows, with the built in defaults and no doll, so the error can be read, and the file fixed and saved, which hot reloads it
			AnimatrixConfig loaded;
			bool isLoaded = TryLoad(ping, loaded);
			HString keptError = isLoaded ? "" : status.c_str();
			if (!isLoaded)
			{
				// ParseConfig fills the config as it goes, so a failed parse leaves it half done
				loaded = AnimatrixConfig();
			}

			presetPing = ping;
			config = loaded;

			if (options.speed >= 0) config.playback.speed = options.speed;
			if (options.timeScale > 0) config.playback.timeScale = options.timeScale;

			stage->Build(config);

			if (keptError.length() > 0)
			{
				status = keptError;
			}
			else
			{
				ReportDollError("Loaded");
			}
		}

		uint32 OnFrameUpdated(const IUltraClock& clock) override
		{
			platform.os.installation.OS().EnumerateModifiedFiles(*this);
			platform.plumbing.publisher.Deliver();

			stage->Update(Seconds{ clock.DT() });

			RefreshGui();

			platform.graphics.renderer.RenderToBackBufferAndPresent(*this);
			frameCount++;

			// The self-tests wait for two frames, so GR has laid out the panel that the button test clicks
			if (options.isSelfTest && frameCount == 2)
			{
				RunSelfTests();
			}

			platform.world.ECS.CollectGarbage();
			OS::ThrowOnThreadError();
			return 5;
		}

		void RefreshGui()
		{
			StageTelemetry t;
			stage->GetTelemetry(t);

			int32 index = PresetIndex();
			char name[U8FilePath::CAPACITY + 32];
			SafeFormat(name, "%s%s (%d/%d)", config.name.length() > 0 ? config.name.c_str() : presetPing.c_str(), "", index + 1, presetCount);
			gui->Update(t, name, status);
		}

		void OnEvent(FileModifiedArgs& args) override
		{
			U8FilePath pingName;
			platform.os.installation.ConvertSysPathToPingPath(args.sysPath, pingName);

			if (platform.os.installation.DoPingsMatch(pingName, presetPing))
			{
				hotReloads++;
				ReloadPreset("Hot reload");
			}
			else if (EndsWith(pingName, ".sexml"))
			{
				ScanPresets();
			}
		}

		void Execute(EAnimatrixAction action) override
		{
			if (isRecordingActions)
			{
				if (recordedCount < 64) recordedActions[recordedCount++] = action;
				return;
			}

			switch (action)
			{
			case EAnimatrixAction::PresetNext: CyclePreset(1); break;
			case EAnimatrixAction::PresetPrevious: CyclePreset(-1); break;
			case EAnimatrixAction::ReloadConfig: ReloadPreset("Reload"); break;
			case EAnimatrixAction::SaveConfig: { HString saved; if (!SavePreset(saved)) return; } break;
			case EAnimatrixAction::PauseResume: stage->SetPaused(!stage->IsPaused()); break;
			case EAnimatrixAction::SingleStep: stage->SetPaused(true); stage->SingleStep(); break;
			case EAnimatrixAction::TimeScale_0_1: stage->SetTimeScale(0.1f); break;
			case EAnimatrixAction::TimeScale_0_25: stage->SetTimeScale(0.25f); break;
			case EAnimatrixAction::TimeScale_0_5: stage->SetTimeScale(0.5f); break;
			case EAnimatrixAction::TimeScale_1: stage->SetTimeScale(1.0f); break;
			case EAnimatrixAction::TimeScaleDown: stage->SetTimeScale(NextTimeScale(stage->TimeScale(), -1)); break;
			case EAnimatrixAction::TimeScaleUp: stage->SetTimeScale(NextTimeScale(stage->TimeScale(), 1)); break;
			case EAnimatrixAction::SpeedIdle: stage->SetTargetSpeed(0); break;
			case EAnimatrixAction::SpeedWalk: stage->SetTargetSpeed(1.4f); break;
			case EAnimatrixAction::SpeedJog: stage->SetTargetSpeed(2.6f); break;
			case EAnimatrixAction::SpeedRun: stage->SetTargetSpeed(3.5f); break;
			case EAnimatrixAction::SpeedSprint: stage->SetTargetSpeed(4.5f); break;
			case EAnimatrixAction::SpeedDown: stage->SetTargetSpeed(stage->TargetSpeed() - 0.1f); break;
			case EAnimatrixAction::SpeedUp: stage->SetTargetSpeed(stage->TargetSpeed() + 0.1f); break;
			case EAnimatrixAction::RestartWalk: stage->RestartWalk(); break;
			case EAnimatrixAction::TurnAround: stage->TurnAround(); break;
			case EAnimatrixAction::ToggleSteps:
				{
					StageTelemetry t;
					stage->GetTelemetry(t);
					stage->SetStepsEnabled(!t.stepsEnabled);
				}
				break;
			case EAnimatrixAction::CameraSide: stage->SetCameraMode(ECameraMode::Side); break;
			case EAnimatrixAction::CameraThreeQuarter: stage->SetCameraMode(ECameraMode::ThreeQuarterRear); break;
			case EAnimatrixAction::CameraFront: stage->SetCameraMode(ECameraMode::Front); break;
			case EAnimatrixAction::CameraOrbit: stage->SetCameraMode(ECameraMode::Orbit); break;
			case EAnimatrixAction::TogglePanel: gui->SetPanelCollapsed(!gui->IsPanelCollapsed()); break;
			default: break;
			}
		}

		void OnKeyboardEvent(const KeyboardEventEx& key) override
		{
			EAnimatrixAction action = EAnimatrixAction::None;
			switch (key.VKey)
			{
			case KEY_SPACE: action = EAnimatrixAction::PauseResume; break;
			case KEY_OEM_PERIOD: action = EAnimatrixAction::SingleStep; break;
			case KEY_OEM_4: action = EAnimatrixAction::TimeScaleDown; break;
			case KEY_OEM_6: action = EAnimatrixAction::TimeScaleUp; break;
			case KEY_OEM_MINUS:
			case KEY_SUBTRACT: action = EAnimatrixAction::SpeedDown; break;
			case KEY_OEM_PLUS:
			case KEY_ADD: action = EAnimatrixAction::SpeedUp; break;
			case KEY_1: action = EAnimatrixAction::CameraSide; break;
			case KEY_2: action = EAnimatrixAction::CameraThreeQuarter; break;
			case KEY_3: action = EAnimatrixAction::CameraFront; break;
			case KEY_4: action = EAnimatrixAction::CameraOrbit; break;
			case KEY_R: action = EAnimatrixAction::ReloadConfig; break;
			case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
			default: break;
			}

			if (action != EAnimatrixAction::None)
			{
				// The shortcuts act as the key goes down, and repeat while it is held, except those that toggle
				bool isToggle = action == EAnimatrixAction::PauseResume || action == EAnimatrixAction::TogglePanel || action == EAnimatrixAction::ReloadConfig;
				if (!key.IsUp() && !(isToggle && (key.Flags & 0x4000) != 0))
				{
					Execute(action);
				}
				return;
			}

			if (platform.graphics.GR.IsVisible())
			{
				auto routing = platform.graphics.GR_Custodian.RouteKeyboardEvent(key, platform.graphics.GR);
				UNUSED(routing);
			}
		}

		void RouteMouseEventToGR(const MouseEvent& me)
		{
			GRKeyContextFlags context;
			context.isAltHeld = me.contextFlags.isAltHeld;
			context.isCtrlHeld = me.contextFlags.isCtrlHeld;
			context.isShiftHeld = me.contextFlags.isShiftHeld;
			platform.graphics.GR_Custodian.RouteMouseEvent(me, context, platform.graphics.GR);
		}

		void OnMouseEvent(const MouseEvent& me) override
		{
			bool isOverPanel = gui->IsOverPanel(me.cursorPos);

			if (platform.graphics.GR.IsVisible())
			{
				RouteMouseEventToGR(me);
			}

			StageTelemetry t;
			stage->GetTelemetry(t);
			if (t.camera != ECameraMode::Orbit)
			{
				isDragging = false;
				return;
			}

			// Orbit: drag with either button off the panel, the wheel zooms
			if ((me.HasFlag(MouseEvent::LDown) || me.HasFlag(MouseEvent::RDown)) && !isOverPanel)
			{
				isDragging = true;
			}

			if (me.HasFlag(MouseEvent::LUp) || me.HasFlag(MouseEvent::RUp))
			{
				isDragging = false;
			}

			if (isDragging && (me.dx != 0 || me.dy != 0))
			{
				stage->OrbitBy(me.dx, me.dy);
			}

			if (me.HasFlag(MouseEvent::MouseWheel) && !isOverPanel)
			{
				int32 delta = (int16)me.uButtons.data.buttonData;
				stage->ZoomBy(delta > 0 ? 1 : (delta < 0 ? -1 : 0));
			}
		}

		// ---- Self-tests ----

		int32 checks = 0;
		int32 failures = 0;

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

		void FormatToString(const AnimatrixConfig& c, HString& text)
		{
			AutoFree<IDynamicStringBuilder> sb = CreateDynamicStringBuilder(64_kilobytes);
			FormatConfig(c, sb->Builder());
			text = *sb->Builder();
		}

		void TestRoundTrip()
		{
			SelfTestPrintf("Animatrix SEXML round trip:\n");

			// Every walk parameter is changed from its default, so a field that is not written or not read shows
			AnimatrixConfig original = config;
			for (int32 i = 0; i < WalkParameterCount(); i++)
			{
				float v = GetWalkParameter(original.walk, i);
				SetWalkParameter(original.walk, i, IsWalkParameterFlag(i) ? 1.0f - v : v * 1.37f + 0.0123f * (i + 1));
			}
			original.name = "Round \"trip\" test";

			HString text;
			FormatToString(original, text);

			AnimatrixConfig parsed;
			try
			{
				ParseConfig("round-trip", text, parsed);
				cstr diff = FindWalkDifference(original.walk, parsed.walk);
				Check(diff == nullptr, "%d walk parameters survive save and parse%s%s", WalkParameterCount(), diff ? ", first difference: " : "", diff ? diff : "");

				HString again;
				FormatToString(parsed, again);
				Check(Eq(again, text), "the doll, stage and playback sections survive save and parse (%d bytes)", (int32)text.length());
			}
			catch (IException& ex)
			{
				Check(false, "the saved config parses: %s", ex.Message());
			}

			// And an error in a file is reported, with its position
			try
			{
				AnimatrixConfig bad;
				ParseConfig("bad", "(Animatrix (Version 1))\n(Doll (Path \"!x.doll.s\") (Body Body) (LeftLeg \"a b c\") (RightLeg \"d e f\"))\n(Walk (Speedd 3))", bad);
				Check(false, "an unknown walk parameter is an error");
			}
			catch (Sex::ParseException& ex)
			{
				Check(ex.Start().y == 3 && strstr(ex.Message(), "Speedd") != nullptr, "an unknown walk parameter is an error at line %d: %s", ex.Start().y, ex.Message());
			}
			catch (IException& ex)
			{
				Check(strstr(ex.Message(), "Speedd") != nullptr, "an unknown walk parameter is an error: %s", ex.Message());
			}
		}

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

			ScanPresets();
			Check(presetCount >= 3, "%d presets found in %s", presetCount, PRESET_FOLDER);
		}

		void TestButtons()
		{
			SelfTestPrintf("Animatrix GR panel:\n");

			// Each button gives its own action
			int32 n = gui->ButtonCount();
			isRecordingActions = true;
			recordedCount = 0;
			int32 mismatches = 0;
			for (int32 i = 0; i < n; i++)
			{
				int64 meta = gui->ButtonMeta(i);
				int32 before = recordedCount;
				bool isRouted = gui->OnButtonClick(meta);
				if (!isRouted || recordedCount != before + 1 || (int64)recordedActions[before] != meta) mismatches++;
			}
			isRecordingActions = false;
			Check(n == 27 && mismatches == 0, "%d buttons, each routed to its own action (%d mismatches)", n, mismatches);

			// Real clicks, through GR's routing of the mouse, on buttons as GR laid them out
			struct { EAnimatrixAction action; cstr name; } clicks[] = { { EAnimatrixAction::SpeedJog, "Jog" }, { EAnimatrixAction::TimeScale_0_25, "0.25x" }, { EAnimatrixAction::CameraFront, "Front" } };
			for (auto& c : clicks)
			{
				Vec2i centre;
				if (!gui->TryGetButtonCentre((int64)c.action, centre))
				{
					Check(false, "the %s button has an area on the screen", c.name);
					continue;
				}

				MouseEvent me = {};
				me.cursorPos = centre;
				RouteMouseEventToGR(me);
				me.uButtons.data.buttonFlags = MouseEvent::LDown;
				RouteMouseEventToGR(me);
				me.uButtons.data.buttonFlags = MouseEvent::LUp;
				RouteMouseEventToGR(me);
			}

			StageTelemetry t;
			stage->GetTelemetry(t);
			Check(Near(stage->TargetSpeed(), 2.6f, 0.001f), "a click on Jog sets the speed to 2.6 m/s (%.2f)", stage->TargetSpeed());
			Check(Near(stage->TimeScale(), 0.25f, 0.001f), "a click on 0.25x sets the time scale to 0.25 (%.2f)", stage->TimeScale());
			Check(t.camera == ECameraMode::Front, "a click on Front selects the front camera (%s)", CameraModeName(t.camera));

			// The rest act as the buttons do
			Execute(EAnimatrixAction::SpeedSprint);
			Check(Near(stage->TargetSpeed(), 4.5f, 0.001f), "Sprint sets 4.5 m/s");
			Execute(EAnimatrixAction::SpeedDown);
			Check(Near(stage->TargetSpeed(), 4.4f, 0.001f), "Speed - takes 0.1 m/s off");
			Execute(EAnimatrixAction::TimeScale_1);
			Execute(EAnimatrixAction::TimeScaleDown);
			Check(Near(stage->TimeScale(), 0.75f, 0.001f), "Time - steps 1x down to 0.75x (%.2f)", stage->TimeScale());
			Execute(EAnimatrixAction::PauseResume);
			bool wasPaused = stage->IsPaused();
			Execute(EAnimatrixAction::PauseResume);
			Check(wasPaused && !stage->IsPaused(), "Pause pauses and resumes");

			stage->GetTelemetry(t);
			bool stepsBefore = t.stepsEnabled;
			Execute(EAnimatrixAction::ToggleSteps);
			stage->GetTelemetry(t);
			Check(t.stepsEnabled != stepsBefore, "Steps toggles the steps");
			Execute(EAnimatrixAction::ToggleSteps);

			Execute(EAnimatrixAction::TogglePanel);
			bool wasCollapsed = gui->IsPanelCollapsed();
			Execute(EAnimatrixAction::TogglePanel);
			Check(wasCollapsed && !gui->IsPanelCollapsed(), "Panel hides and shows the panel");

			HString first = presetPing;
			Execute(EAnimatrixAction::PresetNext);
			HString second = presetPing;
			Execute(EAnimatrixAction::PresetPrevious);
			Check(!Eq(first, second) && Eq(first, presetPing), "Preset > goes to %s and < comes back to %s", second.c_str(), presetPing.c_str());

			HString savedPing;
			bool isSaved = SavePreset(savedPing);
			AnimatrixConfig saved;
			bool isLoaded = isSaved && TryLoad(savedPing, saved);
			Check(isLoaded && Near(saved.playback.speed, stage->TargetSpeed(), 0.0001f), "Save writes %s with the live speed, and it loads", savedPing.c_str());
			if (isSaved)
			{
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(savedPing, sysPath);
				IO::TryDeleteFile(sysPath);
				ScanPresets();
			}

			Check(strstr(gui->TelemetryText(), "Speed") != nullptr, "the telemetry shows");

			// The keys, as they go down
			auto press = [this](uint16 vkey)
			{
				KeyboardEventEx key = {};
				key.VKey = vkey;
				OnKeyboardEvent(key);
				key.Flags = 0x0001; // Up
				OnKeyboardEvent(key);
			};

			stage->SetPaused(false);
			press(KEY_SPACE);
			bool isPausedByKey = stage->IsPaused();
			press(KEY_SPACE);
			Check(isPausedByKey && !stage->IsPaused(), "Space pauses and resumes");

			stage->SetTimeScale(0.5f);
			press(KEY_OEM_6);
			float upScale = stage->TimeScale();
			press(KEY_OEM_4);
			Check(Near(upScale, 0.75f, 0.001f) && Near(stage->TimeScale(), 0.5f, 0.001f), "] and [ step the time scale up to %.2f and back to %.2f", upScale, stage->TimeScale());

			stage->SetTargetSpeed(2.0f);
			press(KEY_OEM_PLUS);
			float upSpeed = stage->TargetSpeed();
			press(KEY_OEM_MINUS);
			Check(Near(upSpeed, 2.1f, 0.001f) && Near(stage->TargetSpeed(), 2.0f, 0.001f), "+ and - change the speed by 0.1 m/s");

			press(KEY_4);
			stage->GetTelemetry(t);
			bool isOrbit = t.camera == ECameraMode::Orbit;
			press(KEY_1);
			stage->GetTelemetry(t);
			Check(isOrbit && t.camera == ECameraMode::Side, "4 selects the orbit camera and 1 the side camera");

			StageTelemetry beforeStep;
			stage->GetTelemetry(beforeStep);
			press(KEY_OEM_PERIOD);
			stage->GetTelemetry(t);
			Check(t.isPaused && (!t.hasDoll || Near(t.simSeconds - beforeStep.simSeconds, config.playback.fixedStepSeconds, 1.0e-5f)), ". pauses and steps once");
			stage->SetPaused(false);

			press(KEY_TAB);
			bool isHiddenByKey = gui->IsPanelCollapsed();
			press(KEY_TAB);
			Check(isHiddenByKey && !gui->IsPanelCollapsed(), "Tab hides and shows the panel");
		}

		// Runs the stage as frames of 1/60 s
		void RunFrames(int32 frames)
		{
			for (int32 i = 0; i < frames; i++)
			{
				stage->Update(Seconds{ 1.0f / 60.0f });
			}
		}

		void TestCamera()
		{
			SelfTestPrintf("Animatrix cameras:\n");
			ECameraMode modes[] = { ECameraMode::Side, ECameraMode::ThreeQuarterRear, ECameraMode::Front, ECameraMode::Orbit };
			for (auto mode : modes)
			{
				stage->SetCameraMode(mode);
				RunFrames(1);

				Vec3 eye, target;
				stage->GetCameraPose(eye, target);

				Matrix4x4 worldToScreen, world, proj;
				Vec4 eye4, viewDir;
				GetCamera(worldToScreen, world, proj, eye4, viewDir);

				// The target, in camera space, is ahead (-z) and centred
				Vec4 t = world * Vec4{ target.x, target.y, target.z, 1.0f };
				float dist = sqrtf(t.x * t.x + t.y * t.y + t.z * t.z);
				bool isCentred = dist > 0.1f && t.z < 0 && fabsf(t.x) < 0.01f * dist && fabsf(t.y) < 0.01f * dist;
				Check(isCentred, "the %s camera looks at the doll (target in camera space %.3f %.3f %.3f)", CameraModeName(mode), t.x, t.y, t.z);
			}
			stage->SetCameraMode(config.stage.camera);
		}

		void TestPlayback()
		{
			SelfTestPrintf("Animatrix playback, headless, frames of 1/60 s:\n");

			StageTelemetry t;
			stage->GetTelemetry(t);
			if (!t.hasDoll)
			{
				SelfTestPrintf("  The doll is not loaded (%s): the timing is checked without it\n", stage->DollError());
			}

			stage->SetPaused(false);
			stage->SetTargetSpeed(config.playback.speed);

			// Up to speed first, then a second of frames at 1x and a second of frames at 0.25x
			stage->SetTimeScale(1.0f);
			stage->RestartWalk();
			RunFrames(150);
			StageTelemetry start;
			stage->GetTelemetry(start);

			RunFrames(60);
			StageTelemetry normal;
			stage->GetTelemetry(normal);

			stage->SetTimeScale(0.25f);
			RunFrames(60);
			StageTelemetry slow;
			stage->GetTelemetry(slow);

			float normalSeconds = normal.simSeconds - start.simSeconds;
			float slowSeconds = slow.simSeconds - normal.simSeconds;
			float normalMetres = normal.distance - start.distance;
			float slowMetres = slow.distance - normal.distance;
			Check(Near(normalSeconds, 1.0f, 0.001f) && Near(slowSeconds, 0.25f, 0.001f), "60 frames simulate %.4f s at 1x and %.4f s at 0.25x", normalSeconds, slowSeconds);

			if (t.hasDoll)
			{
				Check(normalMetres > 0.5f && slowMetres < 0.5f * normalMetres, "slow motion travels less: %.3f m at 0.25x, %.3f m at 1x, at %.2f m/s", slowMetres, normalMetres, normal.actualSpeed);
			}
			else
			{
				SelfTestPrintf("  skipped: the distances need the doll\n");
			}

			// Pause and single step
			stage->SetPaused(true);
			stage->GetTelemetry(t);
			float before = t.simSeconds;
			RunFrames(10);
			stage->GetTelemetry(t);
			float paused = t.simSeconds;
			stage->SingleStep();
			stage->GetTelemetry(t);
			if (t.hasDoll)
			{
				Check(paused == before && Near(t.simSeconds - paused, config.playback.fixedStepSeconds, 1.0e-5f), "paused, 10 frames simulate nothing, and a single step simulates %.4f s", t.simSeconds - paused);
			}
			stage->SetPaused(false);

			if (t.hasDoll)
			{
				// A change of speed takes effect
				stage->SetTimeScale(1.0f);
				stage->SetTargetSpeed(1.4f);
				stage->RestartWalk();
				RunFrames(150);
				StageTelemetry walking;
				stage->GetTelemetry(walking);

				stage->SetTargetSpeed(4.5f);
				RunFrames(150);
				StageTelemetry running;
				stage->GetTelemetry(running);
				Check(running.actualSpeed > walking.actualSpeed + 1.0f, "a speed change takes effect: %.2f m/s asked 1.4, then %.2f m/s asked 4.5", walking.actualSpeed, running.actualSpeed);
				Check(running.steps > walking.steps, "she keeps stepping: %d steps, then %d", walking.steps, running.steps);

				// The track wraps: a short track, run off its end
				AnimatrixConfig shortTrack = config;
				shortTrack.stage.trackLength = 8.0f;
				shortTrack.stage.stepCount = 0;
				stage->Build(shortTrack);
				stage->SetTargetSpeed(3.2f);
				RunFrames(240);
				stage->GetTelemetry(t);
				Check(t.wraps >= 1, "on an 8 m track she is taken back to the start (%d times in 4 s, %.2f m)", t.wraps, t.distance);
				stage->Build(config);
			}
		}

		void WaitForHotReload(int32 reloadsBefore, int32 timeoutMS)
		{
			// The OS monitor's thread reports the change. This asks for it as each frame does, EnumerateModifiedFiles, until the reload or the time out
			for (int32 elapsed = 0; elapsed < timeoutMS && hotReloads == reloadsBefore; elapsed += 50)
			{
				OS::SleepUntilAsync(50);
				platform.os.installation.OS().EnumerateModifiedFiles(*this);
			}
		}

		void TestHotReload()
		{
			SelfTestPrintf("Animatrix hot reload:\n");

			HString previousPreset = presetPing;

			WideFilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(SELFTEST_PRESET, sysPath);

			AnimatrixConfig c = config;
			c.name = "Hot reload self-test";
			try
			{
				SaveConfig(sysPath, c);
			}
			catch (IException& ex)
			{
				Check(false, "could write %s: %s", SELFTEST_PRESET, ex.Message());
				return;
			}

			// The OS monitor drops a second change to a file within a second of the first that it reported (rococo.os.win32.inl, EnumerateModifiedFiles), so the new file's events are let go by first
			int32 before = hotReloads;
			WaitForHotReload(before, 1500);
			SwitchPreset(SELFTEST_PRESET);

			float newStepSeconds = config.walk.stepSeconds + 0.0625f;
			float newSpeed = config.walk.speed + 0.25f;
			c.walk.stepSeconds = newStepSeconds;
			c.walk.speed = newSpeed;

			before = hotReloads;
			SaveConfig(sysPath, c);
			WaitForHotReload(before, 5000);

			Check(hotReloads > before, "saving %s hot reloads it (%d reloads)", SELFTEST_PRESET, hotReloads - before);
			Check(config.walk.stepSeconds == newStepSeconds && config.walk.speed == newSpeed, "the reloaded config has StepSeconds %.4f and Speed %.4f", config.walk.stepSeconds, config.walk.speed);

			WalkSettings live;
			if (stage->TryGetLiveWalkSettings(live))
			{
				Check(Near(live.stepSeconds, newStepSeconds, 1.0e-6f) && Near(live.speed, newSpeed, 1.0e-6f), "the doll walks with them: StepSeconds %.4f, Speed %.4f", live.stepSeconds, live.speed);
			}
			else
			{
				SelfTestPrintf("  The doll is not loaded, so the live walk is not checked\n");
			}

			IO::TryDeleteFile(sysPath);
			SwitchPreset(previousPreset);
		}

		void TestLiveWalk()
		{
			WalkSettings live;
			if (stage->TryGetLiveWalkSettings(live))
			{
				cstr diff = FindWalkDifference(live, config.walk);
				Check(diff == nullptr, "the doll house holds the preset's walk settings%s%s", diff ? ", first difference: " : "", diff ? diff : "");
			}
		}

		void RunSelfTests()
		{
			checks = 0;
			failures = 0;

			SelfTestPrintf("Animatrix self-test, preset %s, doll %s%s\n", presetPing.c_str(), *stage->DollError() ? "not loaded: " : "loaded", stage->DollError());
			{
				StageTelemetry t;
				stage->GetTelemetry(t);
				SelfTestPrintf("  %d doll sections textured, %d without their texture%s\n", t.texturedSections, t.untexturedSections, options.assets.length() > 0 ? "" : " (no -assets:)");
			}

			try
			{
				TestLiveWalk();
				TestRoundTrip();
				TestPresets();
				TestButtons();
				TestCamera();
				TestPlayback();
				TestHotReload();
			}
			catch (IException& ex)
			{
				Check(false, "the self-test threw: %s", ex.Message());
			}

			SelfTestPrintf("Animatrix self-test: %d checks, %d failed: %s\n", checks, failures, failures == 0 ? "ok" : "FAILED");
			if (*SelfTestLogPath())
			{
				platform.graphics.gui.LogMessage("Animatrix self-test: %d checks, %d failed. See %s", checks, failures, SelfTestLogPath());
			}

			// Back as the preset left it
			stage->Build(config);
		}
	};
}

namespace Rococo::Animatrix
{
	IApp* CreateAnimatrixApp(Platform& platform, const AnimatrixOptions& options)
	{
		return new AnimatrixApp(platform, options);
	}
}
