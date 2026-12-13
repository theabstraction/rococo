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
#include <mutex>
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
	constexpr cstr DOLL_FOLDER = "!animatrix/dolls/";
	constexpr cstr DEFAULT_PRESET = "!animatrix/default.sexml";
	constexpr cstr SELFTEST_PRESET = "!animatrix/selftest.hotreload.sexml";
	constexpr int32 MAX_PRESETS = 64;

	// A held turn key turns her this many degrees a real second
	constexpr float KEY_TURN_DEGREES_PER_SECOND = 90.0f;

	// A click on a turn button turns her this many degrees
	constexpr float VIEW_TURN_BUTTON_DEGREES = 15.0f;

	// Raw Windows virtual key codes, as the VKCode_ names of rococo.vkeys.h do not cover the OEM keys
	enum : uint16
	{
		KEY_TAB = 0x09,
		KEY_SPACE = 0x20,
		KEY_LEFT = 0x25,
		KEY_RIGHT = 0x27,
		KEY_E = 0x45,
		KEY_Q = 0x51,
		KEY_F5 = 0x74,
		KEY_1 = 0x31,
		KEY_2 = 0x32,
		KEY_3 = 0x33,
		KEY_4 = 0x34,
		KEY_R = 0x52,
		KEY_B = 0x42,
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

	class AnimatrixApp final : public IApp, public IScene, public IEventCallback<FileModifiedArgs>, public IAnimatrixTestHost, public IGuiLogListener
	{
		Platform& platform;
		AnimatrixOptions options;
		AutoFree<IStage> stage;
		AutoFree<IAnimatrixGui> gui;

		AnimatrixConfig config;
		Dolls::IK::WalkSettings presetWalk; // The walk of the preset as it was loaded, to which Reset to preset takes the sliders back
		HString presetPing;
		HString dollOverride;   // The ping path of -doll:, or blank
		HString assetFolderInUse; // The AssetFolder that -assets: stands in for
		HString watchedDoll;    // The doll file whose changes reload the preset: the one the preset names, or the override, even if it failed to load
		HString presets[MAX_PRESETS];
		int32 presetCount = 0;
		HString status;

		int64 frameCount = 0;
		bool isDragging = false;

		int32 hotReloads = 0;

		// The turn keys held now, one bit for each of Q and Left, which turn her anticlockwise seen from above, and E and Right, which turn her clockwise
		int32 turnLeftKeys = 0;
		int32 turnRightKeys = 0;

		// What the platform logs, kept for the status line. The platform's own log draws a translucent grey box up the bottom of the screen, 400 pixels tall, over the view, so the app takes the messages instead
		std::mutex logSync;
		HString pendingLog;
		bool hasPendingLog = false;
	public:
		AnimatrixApp(Platform& _platform, const AnimatrixOptions& _options) : platform(_platform), options(_options)
		{
			stage = CreateStage(platform);
			gui = CreateAnimatrixGui(platform, *this);
			platform.graphics.gui.SetLogListener(this);
		}

		void Free() override
		{
			platform.graphics.gui.SetLogListener(nullptr);
			delete this;
		}

		// ---- IGuiLogListener: on the thread that logged ----

		void Keep(cstr text)
		{
			std::lock_guard<std::mutex> lock(logSync);
			pendingLog = text;
			hasPendingLog = true;
		}

		void OnLogMessage(cstr text) override
		{
			Keep(text);
			if (options.isSelfTest)
			{
				SelfTestPrintf("  log: %s\n", text);
			}
		}

		void OnFileError(cstr file, cstr message) override
		{
			char line[1024];
			SafeFormat(line, "%s: %s", file, message);
			Keep(line);
			if (options.isSelfTest)
			{
				SelfTestPrintf("  file error: %s\n", line);
			}
		}

		void OnFileErrorsCleared(cstr file) override
		{
			UNUSED(file);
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
				// The panel docks to the right of the screen, as tall as it, so it follows the window as it resizes
				GuiMetrics metrics;
				g.Renderer().GetGuiMetrics(metrics);
				gui->Layout(metrics.screenSpan);

				platform.graphics.GR_Custodian.Render(g, platform.graphics.GR);
			}

			// No platform.graphics.gui.RenderLog: the app is the log listener, and the messages show in the status line of the panel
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
					if (!EndsWith(u8, ".sexml") || strstr(u8, ".hotreload.") != nullptr) return;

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

		// The doll's textures come from the cooked assets, as HV and mhost take them: -assets:<dir> stands in for the folder the doll file names, before the stage loads the textures
		void UseAssets(const AnimatrixConfig& c)
		{
			if (options.assets.length() == 0 || c.doll.assetFolder.length() == 0 || Eq(c.doll.assetFolder, assetFolderInUse))
			{
				return;
			}

			WideFilePath wPath;
			Format(wPath, L"%hs", options.assets.c_str());
			platform.os.installation.AddAssetDirectoryOverride(wPath, c.doll.assetFolder.c_str());
			assetFolderInUse = c.doll.assetFolder;
		}

		// A ping path as it is, else the name of a doll file in the doll folder: marysue is !animatrix/dolls/marysue.doll.sexml
		static void ToDollPing(cstr name, char* ping, size_t capacity)
		{
			if (name == nullptr || *name == 0)
			{
				*ping = 0;
			}
			else if (*name == '!' || *name == '#')
			{
				SafeFormat(ping, capacity, "%s", name);
			}
			else
			{
				SafeFormat(ping, capacity, "%s%s%s", DOLL_FOLDER, name, EndsWith(name, ".sexml") ? "" : ".doll.sexml");
			}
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
		}

		// Loads the preset. On an error the config is left as it was and the status says what went wrong and where
		bool TryLoad(cstr pingPath, AnimatrixConfig& target)
		{
			if (dollOverride.length() > 0)
			{
				watchedDoll = dollOverride;
			}

			try
			{
				LoadConfig(platform.os.installation, pingPath, target, dollOverride.length() > 0 ? dollOverride.c_str() : nullptr);
				watchedDoll = target.dollFile;
				return true;
			}
			catch (Sex::ParseException& ex)
			{
				SetStatus("%s line %d pos %d: %s", pingPath, ex.Start().y, ex.Start().x, ex.Message());
			}
			catch (IException& ex)
			{
				// A doll file that fails to load is still the one to watch, so that fixing and saving it reloads the preset
				if (target.dollFile.length() > 0)
				{
					watchedDoll = target.dollFile;
				}
				SetStatus("%s: %s", pingPath, ex.Message());
			}
			return false;
		}

		bool SwitchPreset(cstr pingPath)
		{
			AnimatrixConfig loaded;
			if (!TryLoad(pingPath, loaded))
			{
				return false;
			}

			presetPing = pingPath;
			config = loaded;
			presetWalk = config.walk;
			UseAssets(config);
			stage->Build(config);
			ReportDollError("Loaded");
			return true;
		}

		void ReportDollError(cstr verb)
		{
			if (*stage->DollError())
			{
				SetStatus("%s %s, but %s", verb, presetPing.c_str(), stage->DollError());
			}
			else
			{
				StageTelemetry t;
				stage->GetTelemetry(t);

				if (t.untexturedSections == 0)
				{
					SetStatus("%s %s", verb, presetPing.c_str());
				}
				else if (options.assets.length() == 0)
				{
					SetStatus("%s %s. The doll is untextured (%d sections show flat colour) because its textures are cooked assets and no -assets: folder was given. Start with -assets:<the assets-cooked folder> to see her textured", verb, presetPing.c_str(), t.untexturedSections);
				}
				else
				{
					SetStatus("%s %s. The doll is untextured (%d sections show flat colour) because -assets:%s does not hold the texture files her doll file names. Check that it is the assets-cooked folder", verb, presetPing.c_str(), t.untexturedSections, options.assets.c_str());
				}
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
			presetWalk = config.walk;
			UseAssets(config);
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
			live.display.bodyTransparency = t.bodyTransparency;
			live.display.showBones = t.showBones;
			live.stage.camera = t.camera;
			live.stage.viewYaw = t.viewYaw;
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
			char dollPing[U8FilePath::CAPACITY];
			ToDollPing(options.doll, dollPing, sizeof dollPing);
			dollOverride = dollPing;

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
			presetWalk = config.walk;

			if (options.speed >= 0) config.playback.speed = options.speed;
			if (options.timeScale > 0) config.playback.timeScale = options.timeScale;

			UseAssets(config);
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

			ApplyHeldKeys(clock.DT());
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

		// The turn keys act for as long as they are held, in real time, so that she turns smoothly whatever the key repeat of the system
		void ApplyHeldKeys(float realSeconds)
		{
			float direction = (turnLeftKeys != 0 ? 1.0f : 0.0f) - (turnRightKeys != 0 ? 1.0f : 0.0f);
			if (direction != 0)
			{
				stage->RotateViewBy(Degrees{ direction * KEY_TURN_DEGREES_PER_SECOND * realSeconds });
			}
		}

		void RefreshGui()
		{
			{
				std::lock_guard<std::mutex> lock(logSync);
				if (hasPendingLog)
				{
					status = pendingLog;
					hasPendingLog = false;
				}
			}

			StageTelemetry t;
			stage->GetTelemetry(t);

			// The sliders show the walk the doll has, which is the config's unless the walker refused it
			WalkSettings walk;
			if (!stage->TryGetLiveWalkSettings(walk))
			{
				walk = config.walk;
			}

			int32 index = PresetIndex();
			char name[U8FilePath::CAPACITY + 32];
			SafeFormat(name, "%s%s (%d/%d)", config.name.length() > 0 ? config.name.c_str() : presetPing.c_str(), "", index + 1, presetCount);
			gui->Update(t, walk, name, status);
			UpdateHighlight();
		}

		// The bones of the tuning whose slider is active are lit, and its guide drawn, or none
		void UpdateHighlight()
		{
			stage->SetTuningHighlight(gui->ActiveTuning());
		}

		void SetWalkTuning(EWalkTuning tuning, float value) override
		{
			if (tuning == EWalkTuning::None || (int32)tuning >= (int32)EWalkTuning::Count)
			{
				return;
			}

			WalkSettings walk = config.walk;
			SetWalkTuningValue(walk, tuning, value);

			HString error;
			if (!stage->TrySetWalkSettings(walk, error))
			{
				SetStatus("%s: the walk refused %g: %s", GetWalkTuning(tuning).label, value, error.c_str());
				return;
			}

			config.walk = walk;

			auto& spec = GetWalkTuning(tuning);
			char now[32], was[32];
			SafeFormat(now, spec.format, GetWalkTuningValue(walk, tuning));
			SafeFormat(was, spec.format, GetWalkTuningValue(presetWalk, tuning));
			SetStatus("%s %s (preset %s). Save keeps it, Reset to preset undoes the walk", spec.label, now, was);
		}

		// The walk back to the preset's as it was loaded, live, keeping the rest of what is on show
		// A flag of the walk flipped live, as the toggle button of the Walk tab does, kept in the config so a save writes it
		void ToggleWalkFlag(EAnimatrixAction action)
		{
			WalkSettings walk = config.walk;
			bool isBend = action == EAnimatrixAction::ToggleBendToes;
			bool& flag = isBend ? walk.bendToes : walk.pivotToeTip;
			flag = !flag;

			HString error;
			if (!stage->TrySetWalkSettings(walk, error))
			{
				SetStatus("%s: the walk refused it: %s", isBend ? "Bend toes" : "Pivot toe tip", error.c_str());
				return;
			}

			config.walk = walk;
			SetStatus("%s is %s. Save keeps it, Reset to preset undoes the walk", isBend ? "Bend toes" : "Pivot toe tip", flag ? "on" : "off");
		}

		void ResetWalk()
		{
			HString error;
			if (!stage->TrySetWalkSettings(presetWalk, error))
			{
				SetStatus("Reset to preset: the walk refused the preset's settings: %s", error.c_str());
				return;
			}

			config.walk = presetWalk;
			SetStatus("The walk is the preset's again: %s", presetPing.c_str());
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
			else if (watchedDoll.length() > 0 && platform.os.installation.DoPingsMatch(pingName, watchedDoll))
			{
				hotReloads++;
				ReloadPreset("Hot reload of the doll file");
			}
			else if (EndsWith(pingName, ".sexml"))
			{
				ScanPresets();
			}
		}

		void Execute(EAnimatrixAction action) override
		{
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
			case EAnimatrixAction::ViewTurnLeft: stage->RotateViewBy(Degrees{ VIEW_TURN_BUTTON_DEGREES }); break;
			case EAnimatrixAction::ViewTurnRight: stage->RotateViewBy(Degrees{ -VIEW_TURN_BUTTON_DEGREES }); break;
			case EAnimatrixAction::ViewReset: stage->ResetView(); stage->SetViewSpin(false); break;
			case EAnimatrixAction::ViewSpin: stage->SetViewSpin(!stage->IsViewSpinning()); break;
			case EAnimatrixAction::ToggleBones:
				{
					StageTelemetry t;
					stage->GetTelemetry(t);
					stage->SetShowBones(!t.showBones);
				}
				break;
			case EAnimatrixAction::TabStage: gui->SelectTab(EPanelTab::Stage); UpdateHighlight(); break;
			case EAnimatrixAction::TabWalk: gui->SelectTab(EPanelTab::Walk); UpdateHighlight(); break;
			case EAnimatrixAction::TabRun: gui->SelectTab(EPanelTab::Run); UpdateHighlight(); break;
			case EAnimatrixAction::TabBody: gui->SelectTab(EPanelTab::Body); UpdateHighlight(); break;
			case EAnimatrixAction::ResetWalk: ResetWalk(); break;
			case EAnimatrixAction::ToggleBendToes:
			case EAnimatrixAction::TogglePivotToeTip: ToggleWalkFlag(action); break;
			case EAnimatrixAction::TogglePanel: gui->SetPanelCollapsed(!gui->IsPanelCollapsed()); UpdateHighlight(); break;
			default: break;
			}
		}

		void SetSetting(EAnimatrixSetting setting, float value) override
		{
			switch (setting)
			{
			case EAnimatrixSetting::TimeScale: stage->SetTimeScale(value); break;
			case EAnimatrixSetting::Speed: stage->SetTargetSpeed(value); break;
			case EAnimatrixSetting::BodyTransparency: stage->SetBodyTransparency(value); break;
			default: break;
			}
		}

		void OnKeyboardEvent(const KeyboardEventEx& key) override
		{
			// Q and Left turn her one way and E and Right the other, for as long as they are held
			if (key.VKey == KEY_Q || key.VKey == KEY_LEFT || key.VKey == KEY_E || key.VKey == KEY_RIGHT)
			{
				int32& held = (key.VKey == KEY_Q || key.VKey == KEY_LEFT) ? turnLeftKeys : turnRightKeys;
				int32 bit = (key.VKey == KEY_Q || key.VKey == KEY_E) ? 1 : 2;
				held = key.IsUp() ? (held & ~bit) : (held | bit);
				return;
			}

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
			case KEY_R: action = EAnimatrixAction::ViewReset; break;
			case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
			case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
			case KEY_B: action = EAnimatrixAction::ToggleBones; break;
			default: break;
			}

			if (action != EAnimatrixAction::None)
			{
				// The shortcuts act as the key goes down, and repeat while it is held, except those that toggle
				bool isToggle = action == EAnimatrixAction::PauseResume || action == EAnimatrixAction::TogglePanel || action == EAnimatrixAction::ReloadConfig || action == EAnimatrixAction::ToggleBones;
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

			// The panel learns which tuning slider is hovered or dragged before GR moves the slider, so the bones it moves light as the drag starts
			gui->OnMouse(me);

			if (platform.graphics.GR.IsVisible())
			{
				RouteMouseEventToGR(me);
			}

			UpdateHighlight();

			// Drag with either button off the panel to turn her about the up axis and tilt the view, in any camera. The wheel zooms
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
				stage->DragView(me.dx, me.dy);
			}

			if (me.HasFlag(MouseEvent::MouseWheel) && !isOverPanel)
			{
				int32 delta = (int16)me.uButtons.data.buttonData;
				stage->ZoomBy(delta > 0 ? 1 : (delta < 0 ? -1 : 0));
			}
		}

		// ---- IAnimatrixTestHost: what the self-tests may do and see ----

		void PressKey(uint16 vkey, bool isUp) override
		{
			KeyboardEventEx key = {};
			key.VKey = vkey;
			key.Flags = isUp ? 0x0001 : 0;
			OnKeyboardEvent(key);
		}

		void SendMouse(const MouseEvent& me) override
		{
			OnMouseEvent(me);
		}

		void AdvanceFrames(int32 frames) override
		{
			for (int32 i = 0; i < frames; i++)
			{
				ApplyHeldKeys(1.0f / 60.0f);
				stage->Update(Seconds{ 1.0f / 60.0f });
				RefreshGui();

				// Drawn as a frame is, so that GR lays out the panel, such as the page of a tab just selected, before the tests look for its sliders
				platform.graphics.renderer.RenderToBackBufferAndPresent(*this);
			}
		}

		void PumpFileChanges() override
		{
			platform.os.installation.OS().EnumerateModifiedFiles(*this);
		}

		void SetDollOverride(cstr pingPathOrName) override
		{
			char ping[U8FilePath::CAPACITY];
			ToDollPing(pingPathOrName, ping, sizeof ping);
			dollOverride = ping;
		}

		bool LoadPreset(cstr pingPath) override
		{
			return SwitchPreset(pingPath);
		}

		void ShowConfig(const AnimatrixConfig& shown) override
		{
			config = shown;
			presetWalk = config.walk;
			UseAssets(config);
			stage->Build(config);
		}

		bool TrySaveShown(HString& savedPingPath) override
		{
			return SavePreset(savedPingPath);
		}

		const AnimatrixConfig& Config() const override
		{
			return config;
		}

		cstr PresetPingPath() const override
		{
			return presetPing.c_str();
		}

		int32 PresetCount() const override
		{
			return presetCount;
		}

		int32 HotReloadCount() const override
		{
			return hotReloads;
		}

		cstr Status() const override
		{
			return status.c_str();
		}

		cstr DollError() const override
		{
			return stage->DollError();
		}

		void GetTelemetry(StageTelemetry& telemetry) const override
		{
			stage->GetTelemetry(telemetry);
		}

		bool TryGetLiveWalkSettings(WalkSettings& walk) const override
		{
			return stage->TryGetLiveWalkSettings(walk);
		}

		void GetCameraPose(Vec3& eye, Vec3& target) const override
		{
			stage->GetCameraPose(eye, target);
		}

		bool TryGetKeyLight(Vec3& position) const override
		{
			Lights lights = platform.graphics.scene.GetLights();
			if (lights.lightArray == nullptr || lights.count == 0)
			{
				return false;
			}

			position = lights.lightArray[0].position;
			return true;
		}

		void GetWorldToCamera(Matrix4x4& worldToCamera) const override
		{
			Matrix4x4 worldToScreen, proj;
			Vec4 eye, viewDir;
			platform.graphics.scene.GetCamera(worldToScreen, worldToCamera, proj, eye, viewDir);
		}

		bool TryGetButtonCentre(EAnimatrixAction action, Vec2i& centre) const override
		{
			return gui->TryGetButtonCentre(action, centre);
		}

		bool IsOverPanel(Vec2i screenPoint) const override
		{
			return gui->IsOverPanel(screenPoint);
		}

		bool IsPanelCollapsed() const override
		{
			return gui->IsPanelCollapsed();
		}

		bool TryGetSliderPoint(EAnimatrixSetting setting, float fraction, Vec2i& point) const override
		{
			return gui->TryGetSliderPoint(setting, fraction, point);
		}

		bool TryGetTuningSliderPoint(EWalkTuning tuning, float fraction, Vec2i& point) const override
		{
			return gui->TryGetTuningSliderPoint(tuning, fraction, point);
		}

		void GetPanelLayout(Vec2i& screenSpan, GuiRect& panelRect) const override
		{
			gui->GetLayout(screenSpan, panelRect);
		}

		bool TryGetSpeedSliderText(char* text, size_t capacity) const override
		{
			return gui->TryGetSpeedSliderText(text, capacity);
		}

		bool TryGetHintBox(HintBoxInfo& info) const override
		{
			return gui->TryGetHintBox(info);
		}

		EPanelTab SelectedTab() const override
		{
			return gui->SelectedTab();
		}

		EBoneMeshPart BoneMeshTrianglePart(int32 index) const override
		{
			return stage->BoneMeshTrianglePart(index);
		}

		int32 BoneMeshTriangleCount() const override
		{
			return stage->BoneMeshTriangleCount();
		}

		bool TryGetBoneMeshTriangle(int32 index, Vec3& a, Vec3& b, Vec3& c) const override
		{
			return stage->TryGetBoneMeshTriangle(index, a, b, c);
		}

		void RunSelfTests()
		{
			int32 failures = RunAnimatrixSelfTests(platform, *this, options);
			if (*SelfTestLogPath())
			{
				platform.graphics.gui.LogMessage("Animatrix self-test: %d checks failed. See %s", failures, SelfTestLogPath());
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
