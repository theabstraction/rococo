// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The GR overlay of the animatrix: a panel of buttons at the top left of the screen that drive the stage, and the telemetry of the walk under them
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.gui.retained.h>
#include <rococo.strings.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;
using namespace Rococo::Animatrix;

namespace
{
	constexpr int32 PANEL_WIDTH = 520;
	constexpr int32 ROW_HEIGHT = 26;
	constexpr int32 TEXT_HEIGHT = 20;
	constexpr int32 LABEL_WIDTH = 64;
	constexpr int32 TELEMETRY_LINES = 11;
	constexpr int32 MAX_BUTTONS = 40;

	struct ButtonSpec
	{
		cstr title;
		EAnimatrixAction action;
		int32 width;
	};

	struct RowSpec
	{
		cstr label;
		ButtonSpec buttons[8];
		int32 count;
	};

	const RowSpec ROWS[] =
	{
		{ "Preset", { { "< Preset", EAnimatrixAction::PresetPrevious, 84 }, { "Preset >", EAnimatrixAction::PresetNext, 84 }, { "Reload", EAnimatrixAction::ReloadConfig, 70 }, { "Save", EAnimatrixAction::SaveConfig, 60 }, { "Panel", EAnimatrixAction::TogglePanel, 60 } }, 5 },
		{ "Time", { { "Pause", EAnimatrixAction::PauseResume, 64 }, { "Step", EAnimatrixAction::SingleStep, 52 }, { "0.1x", EAnimatrixAction::TimeScale_0_1, 50 }, { "0.25x", EAnimatrixAction::TimeScale_0_25, 54 }, { "0.5x", EAnimatrixAction::TimeScale_0_5, 50 }, { "1x", EAnimatrixAction::TimeScale_1, 40 }, { "-", EAnimatrixAction::TimeScaleDown, 30 }, { "+", EAnimatrixAction::TimeScaleUp, 30 } }, 8 },
		{ "Speed", { { "Idle", EAnimatrixAction::SpeedIdle, 50 }, { "Walk", EAnimatrixAction::SpeedWalk, 54 }, { "Jog", EAnimatrixAction::SpeedJog, 50 }, { "Run", EAnimatrixAction::SpeedRun, 50 }, { "Sprint", EAnimatrixAction::SpeedSprint, 64 }, { "-", EAnimatrixAction::SpeedDown, 30 }, { "+", EAnimatrixAction::SpeedUp, 30 } }, 7 },
		{ "Walk", { { "Restart", EAnimatrixAction::RestartWalk, 76 }, { "Turn", EAnimatrixAction::TurnAround, 60 }, { "Steps", EAnimatrixAction::ToggleSteps, 96 } }, 3 },
		{ "Camera", { { "Side", EAnimatrixAction::CameraSide, 60 }, { "3/4 Rear", EAnimatrixAction::CameraThreeQuarter, 84 }, { "Front", EAnimatrixAction::CameraFront, 64 }, { "Orbit", EAnimatrixAction::CameraOrbit, 64 } }, 4 },
		{ "Turn", { { "-15 deg", EAnimatrixAction::ViewTurnRight, 76 }, { "+15 deg", EAnimatrixAction::ViewTurnLeft, 76 }, { "0 deg", EAnimatrixAction::ViewReset, 64 }, { "Spin: off", EAnimatrixAction::ViewSpin, 96 } }, 4 }
	};

	cstr WalkStateName(int32 state)
	{
		switch (state)
		{
		case 0: return "Off";
		case 1: return "Standing";
		case 2: return "Walking";
		case 3: return "Settling";
		case 4: return "Easing in";
		default: return "?";
		}
	}

	class AnimatrixGui final : public IAnimatrixGui, public IEventCallback<ButtonEvent>
	{
		Platform& platform;
		IAnimatrixActions& actions;

		IGRWidgetMainFrame* frame = nullptr;
		IGRWidgetDivision* panel = nullptr;
		IGRWidgetText* titleText = nullptr;
		IGRWidgetText* statusText = nullptr;
		IGRWidgetText* telemetryTexts[TELEMETRY_LINES] = { nullptr };
		HString telemetryLines[TELEMETRY_LINES];
		HString lastTitle;
		HString lastStatus;

		IGRWidgetButton* buttons[MAX_BUTTONS] = { nullptr };
		int64 buttonMeta[MAX_BUTTONS] = { 0 };
		int32 buttonCount = 0;
		IGRWidgetButton* pauseButton = nullptr;
		IGRWidgetButton* stepsButton = nullptr;
		IGRWidgetButton* spinButton = nullptr;
		bool wasPaused = false;
		bool wasSpinning = false;
		bool wereStepsEnabled = false;
		bool isFirstUpdate = true;

		GRFontId fontId;
		GRFontId boldFontId;
	public:
		AnimatrixGui(Platform& _platform, IAnimatrixActions& _actions) : platform(_platform), actions(_actions)
		{
		}

		void Free() override
		{
			delete this;
		}

		GRFontId BindConsolas(int charHeight, bool isBold)
		{
			FontSpec spec;
			spec.FontName = "Consolas";
			spec.CharHeight = charHeight;
			spec.Bold = isBold;
			spec.CharSet = ECharSet::ANSI;
			return platform.graphics.GR.Fonts().BindFontId(spec);
		}

		static GRAlignmentFlags LeftAndVCentred()
		{
			GRAlignmentFlags flags;
			flags.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
			return flags;
		}

		static GRAlignmentFlags Centred()
		{
			GRAlignmentFlags flags;
			flags.Add(EGRAlignment::HCentre).Add(EGRAlignment::VCentre);
			return flags;
		}

		IGRWidgetDivision& AddRow(IGRWidget& parent, int32 height)
		{
			auto& row = CreateDivision(parent);
			row.Panel().SetExpandToParentHorizontally().SetConstantHeight(height).SetLayoutDirection(ELayoutDirection::LeftToRight);
			return row;
		}

		IGRWidgetText& AddText(IGRWidget& parent, cstr text, int32 width, bool isBold)
		{
			auto& t = CreateText(parent);
			t.SetText(text).SetFont(isBold ? boldFontId : fontId).SetAlignment(LeftAndVCentred(), { 4, 0 });
			if (width > 0)
			{
				t.Panel().SetConstantWidth(width).SetExpandToParentVertically();
			}
			else
			{
				t.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			}
			return t;
		}

		void Build() override
		{
			fontId = BindConsolas(14, false);
			boldFontId = BindConsolas(14, true);

			frame = &platform.graphics.GR.BindFrame(GRIdWidget{ "Animatrix-Frame" });
			frame->Panel().SetDesc("Animatrix-Frame");

			auto& scheme = frame->Widget().Panel().Root().Scheme();
			SetSchemeColours_ThemeGrey(scheme);

			// The frame covers the screen and only the panel is drawn, so the stage shows round it
			RGBAb clear(0, 0, 0, 0);
			frame->MenuBar().Panel().Parent()->SetCollapsed(true);
			frame->Panel().Set(EGRSchemeColourSurface::BACKGROUND, clear, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().Set(EGRSchemeColourSurface::CONTAINER_BACKGROUND, clear, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().Set(EGRSchemeColourSurface::CONTAINER_TOP_LEFT, clear, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().Set(EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, clear, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().SetLayoutDirection(ELayoutDirection::None);

			panel = &CreateDivision(frame->ClientArea().Widget());
			panel->Panel().SetDesc("Animatrix-Panel");
			panel->Panel().SetParentOffset({ 8, 8 });
			int32 rowCount = (int32)(sizeof ROWS / sizeof ROWS[0]);
			int32 height = 2 * TEXT_HEIGHT + rowCount * ROW_HEIGHT + TELEMETRY_LINES * TEXT_HEIGHT + 12;
			panel->Panel().SetConstantWidth(PANEL_WIDTH).SetConstantHeight(height).SetLayoutDirection(ELayoutDirection::TopToBottom);
			panel->Panel().Set(EGRSchemeColourSurface::CONTAINER_BACKGROUND, RGBAb(24, 26, 30, 200), EGRColourSpec::ForAllRenderStates);
			panel->Panel().Set(GRAnchorPadding{ 4, 4, 4, 4 });

			titleText = &AddText(AddRow(panel->Widget(), TEXT_HEIGHT).Widget(), "Animatrix", 0, true);

			for (auto& rowSpec : ROWS)
			{
				auto& row = AddRow(panel->Widget(), ROW_HEIGHT);
				AddText(row.Widget(), rowSpec.label, LABEL_WIDTH, true);

				for (int32 i = 0; i < rowSpec.count; i++)
				{
					auto& spec = rowSpec.buttons[i];
					auto& button = CreateButton(row.Widget());
					button.SetTitle(spec.title);
					button.SetFontId(fontId, false);
					button.SetAlignment(Centred(), { 0, 0 });
					button.SetMetaData(GRControlMetaData{ (int64)spec.action, nullptr }, true);
					button.Subscribe(*this);
					button.Panel().SetConstantWidth(spec.width).SetConstantHeight(ROW_HEIGHT - 2);

					if (buttonCount < MAX_BUTTONS)
					{
						buttons[buttonCount] = &button;
						buttonMeta[buttonCount] = (int64)spec.action;
						buttonCount++;
					}

					if (spec.action == EAnimatrixAction::PauseResume) pauseButton = &button;
					if (spec.action == EAnimatrixAction::ToggleSteps) stepsButton = &button;
					if (spec.action == EAnimatrixAction::ViewSpin) spinButton = &button;
				}
			}

			for (int32 i = 0; i < TELEMETRY_LINES; i++)
			{
				telemetryTexts[i] = &AddText(AddRow(panel->Widget(), TEXT_HEIGHT).Widget(), "", 0, false);
			}

			statusText = &AddText(AddRow(panel->Widget(), TEXT_HEIGHT).Widget(), "", 0, false);

			platform.graphics.GR.SetVisible(true);
		}

		void OnEvent(ButtonEvent& ev) override
		{
			if (ev.type != EGRButtonEventType::ButtonClicked)
			{
				return;
			}

			ev.routing = EGREventRouting::Terminate;
			auto meta = ev.button.MetaData();
			actions.Execute((EAnimatrixAction)meta.intData);
		}

		static void SetIfChanged(IGRWidgetText* text, HString& last, cstr value)
		{
			if (text && !Eq(last, value))
			{
				last = value;
				text->SetText(value);
			}
		}

		void Update(const StageTelemetry& t, cstr presetName, cstr status) override
		{
			char line[TELEMETRY_LINES][160];
			SafeFormat(line[0], "Speed %.2f m/s (target %.2f)  Time x%.2f%s", t.actualSpeed, t.targetSpeed, t.timeScale, t.isPaused ? "  PAUSED" : "");
			SafeFormat(line[1], "Sim %.2f s  Distance %.2f m  Laps %d", t.simSeconds, t.distance, t.wraps);
			SafeFormat(line[2], "Steps %d  Cadence %.0f /min  Run blend %.2f%s", t.steps, t.cadence, t.runBlend, t.isAirborne ? "  AIRBORNE" : "");
			SafeFormat(line[3], "Left  %s  sole %+.3f m", t.leftPlanted ? "planted " : "swinging", t.leftFootHeight);
			SafeFormat(line[4], "Right %s  sole %+.3f m", t.rightPlanted ? "planted " : "swinging", t.rightFootHeight);
			SafeFormat(line[5], "Pelvis %.3f m  Drop %.3f m", t.hipHeight, t.pelvisDrop);
			SafeFormat(line[6], "Walk %s  Camera %s  Steps %s", WalkStateName(t.walkState), CameraModeName(t.camera), t.stepsEnabled ? "on" : "off");
			SafeFormat(line[7], "Turned %.1f deg about her up axis  Tilt %+.0f  Zoom x%.2f%s", t.viewYaw.degrees, t.viewPitch.degrees, t.viewZoom, t.isSpinning ? "  SPINNING" : "");
			SafeFormat(line[8], "Space pause  . step  [ ] time  - + speed  1-4 camera");
			SafeFormat(line[9], "Q E or Left Right turn her  R turn back  F5 reload  Tab panel");
			SafeFormat(line[10], "Drag in the view: turn and tilt  Wheel: zoom");

			for (int32 i = 0; i < TELEMETRY_LINES; i++)
			{
				SetIfChanged(telemetryTexts[i], telemetryLines[i], line[i]);
			}

			char title[256];
			SafeFormat(title, "Animatrix - %s", presetName && *presetName ? presetName : "(no preset)");
			SetIfChanged(titleText, lastTitle, title);
			SetIfChanged(statusText, lastStatus, status ? status : "");

			if (pauseButton && (isFirstUpdate || wasPaused != t.isPaused))
			{
				pauseButton->SetTitle(t.isPaused ? "Resume" : "Pause");
			}

			if (stepsButton && (isFirstUpdate || wereStepsEnabled != t.stepsEnabled))
			{
				stepsButton->SetTitle(t.stepsEnabled ? "Steps: on" : "Steps: off");
			}

			if (spinButton && (isFirstUpdate || wasSpinning != t.isSpinning))
			{
				spinButton->SetTitle(t.isSpinning ? "Spin: on" : "Spin: off");
			}

			wasSpinning = t.isSpinning;
			wasPaused = t.isPaused;
			wereStepsEnabled = t.stepsEnabled;
			isFirstUpdate = false;
		}

		void SetPanelCollapsed(bool isCollapsed) override
		{
			if (panel) panel->Panel().SetCollapsed(isCollapsed);
		}

		bool IsPanelCollapsed() const override
		{
			return panel ? panel->Panel().IsCollapsed() : true;
		}

		bool TryGetButtonCentre(EAnimatrixAction action, Vec2i& centre) const override
		{
			for (int32 i = 0; i < buttonCount; i++)
			{
				if (buttonMeta[i] == (int64)action)
				{
					GuiRect rect = buttons[i]->Panel().AbsRect();
					if (rect.right <= rect.left || rect.bottom <= rect.top)
					{
						return false;
					}

					centre = Vec2i{ (rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2 };
					return true;
				}
			}

			return false;
		}

		bool IsOverPanel(Vec2i p) const override
		{
			if (!panel || panel->Panel().IsCollapsed())
			{
				return false;
			}

			GuiRect rect = panel->Panel().AbsRect();
			return p.x >= rect.left && p.x < rect.right && p.y >= rect.top && p.y < rect.bottom;
		}
	};
}

namespace Rococo::Animatrix
{
	IAnimatrixGui* CreateAnimatrixGui(Platform& platform, IAnimatrixActions& actions)
	{
		return new AnimatrixGui(platform, actions);
	}
}
