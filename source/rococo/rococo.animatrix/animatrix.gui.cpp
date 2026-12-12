// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The GR overlay of the animatrix: a property panel docked to the right hand side of the screen, in the style of the property panel of the HV editor (hv.editor.gr.panel.cpp and hv.editor.gr.properties.cpp):
// a dark translucent body with grey edges, section headers in the editor's dark blue tab strip colour, and rows of a name cell, tinted by the kind of the row, and a value cell. Buttons are the editor's dark blue,
// and a toggle, or the selected choice of a row of choices, is pressed, pale blue with dark text, as the editor's tabs and bool rows are. Sliders fill their slot in the button blue and show their value.
// The rest of the screen is left clear, for the stage
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.gui.retained.h>
#include <rococo.gui.retained.ex.h>
#include <rococo.strings.h>
#include <math.h> // fabs

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;
using namespace Rococo::Animatrix;

namespace
{
	// The colours of the HV editor's property panel
	const RGBAb BACK_COLOUR(0, 0, 0, 224);
	const RGBAb BACK_COLOUR_HOVERED(0, 0, 24, 224);
	const RGBAb EDGE_COLOUR(128, 128, 128, 255);
	const RGBAb EDGE_COLOUR_HOVERED(255, 255, 255, 255);
	const RGBAb STRIP_COLOUR(0, 0, 96, 255);
	const RGBAb TEXT_COLOUR(224, 224, 224, 255);
	const RGBAb TEXT_COLOUR_HOVERED(255, 255, 255, 255);
	const RGBAb HEADER_TEXT_COLOUR(255, 255, 255, 255);
	const RGBAb EDITOR_COLOUR(0, 0, 0, 255);
	const RGBAb EDITOR_COLOUR_HOVERED(0, 0, 24, 255);
	const RGBAb NAME_TINT_FLOAT(64, 0, 0, 128);
	const RGBAb NAME_TINT_BOOL(0, 0, 64, 128);
	const RGBAb NAME_TINT_CATEGORY(16, 64, 16, 128);
	const RGBAb NAME_TINT_READ_ONLY(64, 64, 64, 128);
	const RGBAb CELL_EDGE_TOP_LEFT(64, 64, 64, 64);
	const RGBAb CELL_EDGE_BOTTOM_RIGHT(32, 32, 32, 64);
	const RGBAb CELL_EDGE_TOP_LEFT_HOVERED(255, 255, 255, 255);
	const RGBAb CELL_EDGE_BOTTOM_RIGHT_HOVERED(224, 224, 224, 255);
	const RGBAb BUTTON_COLOUR(0, 0, 96, 255);
	const RGBAb BUTTON_COLOUR_HOVERED(0, 0, 128, 255);
	const RGBAb BUTTON_COLOUR_PRESSED(192, 192, 255, 255);
	const RGBAb BUTTON_COLOUR_PRESSED_HOVERED(224, 224, 255, 255);
	const RGBAb BUTTON_TEXT_COLOUR(255, 255, 255, 255);
	const RGBAb BUTTON_TEXT_COLOUR_PRESSED(0, 0, 64, 255);
	const RGBAb BUTTON_EDGE_TOP_LEFT(128, 128, 128, 255);
	const RGBAb BUTTON_EDGE_BOTTOM_RIGHT(96, 96, 96, 255);
	const RGBAb TRANSPARENT_COLOUR(0, 0, 0, 0);

	constexpr int32 PANEL_WIDTH = 392;
	constexpr int32 PANEL_PADDING = 4;
	constexpr int32 TITLE_HEIGHT = 24;
	constexpr int32 HEADER_HEIGHT = 20;
	constexpr int32 ROW_HEIGHT = 22;
	constexpr int32 LABEL_WIDTH = 120;
	constexpr int32 VALUE_WIDTH = PANEL_WIDTH - 2 * PANEL_PADDING - LABEL_WIDTH;
	constexpr int32 TEXT_INDENT = 4;
	constexpr int32 SLIDER_SLOT_PADDING = 4;
	constexpr int32 STATUS_LINES = 3;
	constexpr int32 STATUS_LINE_CHARS = 52;
	constexpr int32 TELEMETRY_LINES = 8;
	constexpr int32 MAX_BUTTONS = 48;
	constexpr int32 MAX_SLIDERS = 4;

	void SetColour(IGRPanel& panel, EGRSchemeColourSurface surface, RGBAb normal, RGBAb hovered)
	{
		panel.Set(surface, normal, EGRColourSpec::ForAllRenderStates);
		panel.Set(surface, hovered, EGRColourSpec::ForAllHoveredStates);
	}

	void SetColour(IGRPanel& panel, EGRSchemeColourSurface surface, RGBAb colour)
	{
		panel.Set(surface, colour, EGRColourSpec::ForAllRenderStates);
	}

	// A toggle, or a choice, has the pressed render state when it is on
	void SetButtonColour(IGRPanel& panel, EGRSchemeColourSurface surface, RGBAb normal, RGBAb hovered, RGBAb pressed, RGBAb pressedHovered)
	{
		GRWidgetRenderState::ForEachPermutation([&panel, surface, normal, hovered, pressed, pressedHovered](GRWidgetRenderState rs)
			{
				bool isPressed = rs.value.bitValues.pressed != 0;
				bool isHovered = rs.value.bitValues.hovered != 0;
				panel.Set(surface, isPressed ? (isHovered ? pressedHovered : pressed) : (isHovered ? hovered : normal), rs);
			}
		);
	}

	void MakeBackgroundTransparent(IGRPanel& panel)
	{
		SetColour(panel, EGRSchemeColourSurface::CONTAINER_BACKGROUND, TRANSPARENT_COLOUR);
		SetColour(panel, EGRSchemeColourSurface::CONTAINER_TOP_LEFT, TRANSPARENT_COLOUR);
		SetColour(panel, EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, TRANSPARENT_COLOUR);
	}

	GRAlignmentFlags LeftAndVCentred()
	{
		GRAlignmentFlags flags;
		flags.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
		return flags;
	}

	GRAlignmentFlags Centred()
	{
		GRAlignmentFlags flags;
		flags.Add(EGRAlignment::HCentre).Add(EGRAlignment::VCentre);
		return flags;
	}

	// The kind of a row, which tints its name cell as the HV editor tints its property names
	enum class ERowKind
	{
		Choice,   // Buttons, or a row of choices of which one is pressed
		Scalar,   // A slider
		Toggle,   // A button that is pressed when the setting is on
		ReadOnly  // Telemetry
	};

	RGBAb NameTint(ERowKind kind)
	{
		switch (kind)
		{
		case ERowKind::Scalar: return NAME_TINT_FLOAT;
		case ERowKind::Toggle: return NAME_TINT_BOOL;
		case ERowKind::Choice: return NAME_TINT_CATEGORY;
		default: return NAME_TINT_READ_ONLY;
		}
	}

	struct ButtonSpec
	{
		cstr title;
		EAnimatrixAction action;
	};

	cstr WalkStateName(int32 state)
	{
		switch (state)
		{
		case 0: return "off";
		case 1: return "standing";
		case 2: return "walking";
		case 3: return "settling";
		case 4: return "easing in";
		default: return "?";
		}
	}

	bool Near(float a, float b)
	{
		return fabsf(a - b) < 0.001f;
	}

	// Whether a toggle or choice is pressed, given what the stage shows. False for plain buttons, such as Step
	bool IsPressed(EAnimatrixAction action, const StageTelemetry& t)
	{
		switch (action)
		{
		case EAnimatrixAction::PauseResume: return t.isPaused;
		case EAnimatrixAction::TimeScale_0_1: return Near(t.timeScale, 0.1f);
		case EAnimatrixAction::TimeScale_0_25: return Near(t.timeScale, 0.25f);
		case EAnimatrixAction::TimeScale_0_5: return Near(t.timeScale, 0.5f);
		case EAnimatrixAction::TimeScale_1: return Near(t.timeScale, 1.0f);
		case EAnimatrixAction::SpeedIdle: return Near(t.targetSpeed, 0.0f);
		case EAnimatrixAction::SpeedWalk: return Near(t.targetSpeed, 1.4f);
		case EAnimatrixAction::SpeedJog: return Near(t.targetSpeed, 2.6f);
		case EAnimatrixAction::SpeedRun: return Near(t.targetSpeed, 3.5f);
		case EAnimatrixAction::SpeedSprint: return Near(t.targetSpeed, 4.5f);
		case EAnimatrixAction::ToggleSteps: return t.stepsEnabled;
		case EAnimatrixAction::CameraSide: return t.camera == ECameraMode::Side;
		case EAnimatrixAction::CameraThreeQuarter: return t.camera == ECameraMode::ThreeQuarterRear;
		case EAnimatrixAction::CameraFront: return t.camera == ECameraMode::Front;
		case EAnimatrixAction::CameraOrbit: return t.camera == ECameraMode::Orbit;
		case EAnimatrixAction::ViewSpin: return t.isSpinning;
		case EAnimatrixAction::ToggleBones: return t.showBones;
		default: return false;
		}
	}

	bool IsToggleOrChoice(EAnimatrixAction action)
	{
		switch (action)
		{
		case EAnimatrixAction::PauseResume:
		case EAnimatrixAction::TimeScale_0_1:
		case EAnimatrixAction::TimeScale_0_25:
		case EAnimatrixAction::TimeScale_0_5:
		case EAnimatrixAction::TimeScale_1:
		case EAnimatrixAction::SpeedIdle:
		case EAnimatrixAction::SpeedWalk:
		case EAnimatrixAction::SpeedJog:
		case EAnimatrixAction::SpeedRun:
		case EAnimatrixAction::SpeedSprint:
		case EAnimatrixAction::ToggleSteps:
		case EAnimatrixAction::CameraSide:
		case EAnimatrixAction::CameraThreeQuarter:
		case EAnimatrixAction::CameraFront:
		case EAnimatrixAction::CameraOrbit:
		case EAnimatrixAction::ViewSpin:
		case EAnimatrixAction::ToggleBones:
			return true;
		default:
			return false;
		}
	}

	// A slider row: the slider, the setting it drives, and how its value is shown
	struct SliderRow
	{
		IGRWidgetSlider* slider = nullptr;
		EAnimatrixSetting setting = EAnimatrixSetting::TimeScale;
		double toSetting = 1.0;     // The setting is the slider's position times this
		cstr format = "%.2f";       // The value shown in the slider, of its position
		GRFontId fontId = GRFontId::NONE;
		double lastPosition = -1.0e30; // The position the panel last gave it, or the user last left it at. Unset at first, so the first update shows the stage's value
	};

	// Renders a slider as the HV editor's value cells look: a black cell, the slot filled in the button blue up to the value, a pale thumb and the value centred
	void RenderPropertySlider(IGRRenderContext& g, SliderDesc& s)
	{
		auto* row = (SliderRow*)s.context;
		bool isHovered = g.IsHovered(s.panel);
		GuiRect rect = s.panel.AbsRect();
		g.DrawRect(rect, isHovered ? EDITOR_COLOUR_HOVERED : EDITOR_COLOUR);

		GuiRect slot{ rect.left + s.slotPadding.left, rect.top + s.slotPadding.top, rect.right - s.slotPadding.right, rect.bottom - s.slotPadding.bottom };
		if (slot.right <= slot.left || slot.bottom <= slot.top)
		{
			return;
		}

		int32 x = slot.left + clamp(s.sliderPos, 0, slot.right - slot.left);
		g.DrawRect(GuiRect{ slot.left, slot.top, x, slot.bottom }, isHovered ? BUTTON_COLOUR_HOVERED : BUTTON_COLOUR);
		g.DrawRectEdge(slot, isHovered ? CELL_EDGE_TOP_LEFT_HOVERED : BUTTON_EDGE_TOP_LEFT, isHovered ? CELL_EDGE_BOTTOM_RIGHT_HOVERED : BUTTON_EDGE_BOTTOM_RIGHT);
		g.DrawRect(GuiRect{ x - 2, rect.top + 1, x + 2, rect.bottom - 1 }, s.isRaised ? BUTTON_COLOUR_PRESSED : BUTTON_COLOUR_PRESSED_HOVERED);

		if (row && row->fontId != GRFontId::NONE)
		{
			char text[32];
			SafeFormat(text, row->format, s.position);
			g.DrawText(row->fontId, rect, Centred(), { 0, 0 }, to_fstring(text), isHovered ? TEXT_COLOUR_HOVERED : TEXT_COLOUR);
		}
	}

	class AnimatrixGui final : public IAnimatrixGui, public IEventCallback<ButtonEvent>
	{
		Platform& platform;
		IAnimatrixActions& actions;

		IGRWidgetMainFrame* frame = nullptr;
		IGRWidgetDivision* panel = nullptr;
		IGRWidgetText* titleText = nullptr;
		IGRWidgetText* statusTexts[STATUS_LINES] = { nullptr };
		HString statusLines[STATUS_LINES];
		IGRWidgetText* telemetryTexts[TELEMETRY_LINES] = { nullptr };
		HString telemetryLines[TELEMETRY_LINES];
		HString lastTitle;
		IGRWidgetButton* bonesButton = nullptr;
		HString bonesTitle;

		IGRWidgetButton* buttons[MAX_BUTTONS] = { nullptr };
		EAnimatrixAction buttonActions[MAX_BUTTONS] = { EAnimatrixAction::None };
		int32 buttonCount = 0;

		SliderRow sliders[MAX_SLIDERS];
		int32 sliderCount = 0;

		Vec2i screenSpan{ 0, 0 };

		GRFontId fontId = GRFontId::NONE;
		GRFontId boldFontId = GRFontId::NONE;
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

		// The skin of the panel, which its rows inherit: the HV editor's body and its row buttons
		void ApplySkin(IGRPanel& p)
		{
			SetColour(p, EGRSchemeColourSurface::CONTAINER_BACKGROUND, BACK_COLOUR, BACK_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::CONTAINER_TOP_LEFT, EDGE_COLOUR, EDGE_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, EDGE_COLOUR, EDGE_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::LABEL_BACKGROUND, TRANSPARENT_COLOUR);
			SetColour(p, EGRSchemeColourSurface::LABEL_SHADOW, TRANSPARENT_COLOUR);
			SetColour(p, EGRSchemeColourSurface::TEXT, TEXT_COLOUR, TEXT_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::NAME_TEXT, TEXT_COLOUR, TEXT_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::VALUE_TEXT, TEXT_COLOUR, TEXT_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::READ_ONLY_TEXT, TEXT_COLOUR, TEXT_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::EDITOR, EDITOR_COLOUR, EDITOR_COLOUR_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::BUTTON, BUTTON_COLOUR, BUTTON_COLOUR_HOVERED, BUTTON_COLOUR_PRESSED, BUTTON_COLOUR_PRESSED_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::BUTTON_TEXT, BUTTON_TEXT_COLOUR, BUTTON_TEXT_COLOUR, BUTTON_TEXT_COLOUR_PRESSED, BUTTON_TEXT_COLOUR_PRESSED);
			SetColour(p, EGRSchemeColourSurface::BUTTON_EDGE_TOP_LEFT, BUTTON_EDGE_TOP_LEFT);
			SetColour(p, EGRSchemeColourSurface::BUTTON_EDGE_BOTTOM_RIGHT, BUTTON_EDGE_BOTTOM_RIGHT);
			SetColour(p, EGRSchemeColourSurface::BUTTON_SHADOW, TRANSPARENT_COLOUR);
		}

		IGRWidgetText& AddText(IGRWidget& parent, cstr text, GRFontId font, int32 indent)
		{
			auto& t = CreateText(parent);
			t.SetText(text).SetFont(font).SetAlignment(LeftAndVCentred(), { indent, 0 });
			t.SetTextColourSurface(EGRSchemeColourSurface::NAME_TEXT).SetBackColourSurface(EGRSchemeColourSurface::CONTAINER_BACKGROUND);
			t.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			SetColour(t.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, TRANSPARENT_COLOUR);
			return t;
		}

		IGRWidgetDivision& AddRowDivision(int32 height)
		{
			auto& row = CreateDivision(panel->Widget());
			row.Panel().SetExpandToParentHorizontally().SetConstantHeight(height).SetLayoutDirection(ELayoutDirection::LeftToRight);
			MakeBackgroundTransparent(row.Panel());
			return row;
		}

		// A section header, in the blue of the HV editor's tab strip
		void AddHeader(cstr caption)
		{
			auto& row = AddRowDivision(HEADER_HEIGHT);
			SetColour(row.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
			auto& t = AddText(row.Widget(), caption, boldFontId, TEXT_INDENT);
			SetColour(t.Panel(), EGRSchemeColourSurface::NAME_TEXT, HEADER_TEXT_COLOUR);
		}

		// A row of a name cell, tinted by its kind, and the value cell, which it returns
		IGRWidgetDivision& AddRow(cstr name, ERowKind kind)
		{
			auto& row = AddRowDivision(ROW_HEIGHT);

			auto& nameCell = CreateDivision(row.Widget());
			nameCell.Panel().SetConstantWidth(LABEL_WIDTH).SetExpandToParentVertically();
			nameCell.Panel().SetClipChildren(true);
			MakeBackgroundTransparent(nameCell.Panel());
			SetColour(nameCell.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, NameTint(kind));
			AddText(nameCell.Widget(), name, fontId, TEXT_INDENT);

			auto& valueCell = CreateDivision(row.Widget());
			valueCell.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetLayoutDirection(ELayoutDirection::LeftToRight);
			valueCell.Panel().SetClipChildren(true);
			SetColour(valueCell.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, TRANSPARENT_COLOUR);
			SetColour(valueCell.Panel(), EGRSchemeColourSurface::CONTAINER_TOP_LEFT, CELL_EDGE_TOP_LEFT, CELL_EDGE_TOP_LEFT_HOVERED);
			SetColour(valueCell.Panel(), EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, CELL_EDGE_BOTTOM_RIGHT, CELL_EDGE_BOTTOM_RIGHT_HOVERED);
			return valueCell;
		}

		IGRWidgetButton& AddButton(IGRWidget& valueCell, const ButtonSpec& spec, int32 width)
		{
			auto& button = CreateButton(valueCell);
			button.SetTitle(spec.title);
			button.SetFontId(fontId, false);
			button.SetAlignment(Centred(), { 0, 0 });
			button.SetMetaData(GRControlMetaData{ (int64)spec.action, nullptr }, true);
			if (IsToggleOrChoice(spec.action))
			{
				button.MakeToggleButton();
			}
			button.Subscribe(*this);
			button.Panel().Remove(EGRPanelFlags::AcceptsFocus);
			button.Panel().SetConstantWidth(width).SetExpandToParentVertically();

			if (buttonCount < MAX_BUTTONS)
			{
				buttons[buttonCount] = &button;
				buttonActions[buttonCount] = spec.action;
				buttonCount++;
			}
			return button;
		}

		// A row of buttons that share the width of the value cell
		template<int32 N> void AddButtonRow(cstr name, ERowKind kind, const ButtonSpec (&specs)[N])
		{
			auto& valueCell = AddRow(name, kind);
			int32 width = (VALUE_WIDTH - 2) / N;
			for (int32 i = 0; i < N; i++)
			{
				AddButton(valueCell.Widget(), specs[i], width);
			}
		}

		void AddSlider(cstr name, EAnimatrixSetting setting, double minValue, double maxValue, double quantum, double toSetting, cstr format)
		{
			auto& valueCell = AddRow(name, ERowKind::Scalar);
			if (sliderCount >= MAX_SLIDERS)
			{
				return;
			}

			auto& row = sliders[sliderCount++];
			row.setting = setting;
			row.toSetting = toSetting;
			row.format = format;
			row.fontId = fontId;

			auto& slider = CreateSlider(valueCell.Widget());
			slider.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			slider.SetRange(minValue, maxValue);
			slider.SetQuantum(quantum);
			slider.SetSlotPadding(GRAnchorPadding{ SLIDER_SLOT_PADDING, SLIDER_SLOT_PADDING, 3, 3 });
			slider.SetGuage(GRFontId::NONE, 0, EGRSchemeColourSurface::TEXT);
			slider.SetRenderFunction(RenderPropertySlider, &row);
			row.slider = &slider;
		}

		IGRWidgetText& AddReadOnly(cstr name)
		{
			auto& valueCell = AddRow(name, ERowKind::ReadOnly);
			return AddText(valueCell.Widget(), "", fontId, TEXT_INDENT);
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
			frame->MenuBar().Panel().Parent()->SetCollapsed(true);
			frame->Panel().Set(EGRSchemeColourSurface::BACKGROUND, TRANSPARENT_COLOUR, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().Set(EGRSchemeColourSurface::CONTAINER_BACKGROUND, TRANSPARENT_COLOUR, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().Set(EGRSchemeColourSurface::CONTAINER_TOP_LEFT, TRANSPARENT_COLOUR, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().Set(EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, TRANSPARENT_COLOUR, EGRColourSpec::ForAllRenderStates);
			frame->ClientArea().Panel().SetLayoutDirection(ELayoutDirection::None);

			panel = &CreateDivision(frame->ClientArea().Widget());
			panel->Panel().SetDesc("Animatrix-Properties");
			panel->Panel().SetConstantWidth(PANEL_WIDTH).SetConstantHeight(600).SetLayoutDirection(ELayoutDirection::TopToBottom);
			panel->Panel().Set(GRAnchorPadding{ PANEL_PADDING, PANEL_PADDING, PANEL_PADDING, PANEL_PADDING });
			ApplySkin(panel->Panel());

			{
				auto& titleRow = AddRowDivision(TITLE_HEIGHT);
				SetColour(titleRow.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
				titleText = &AddText(titleRow.Widget(), "Animatrix", boldFontId, TEXT_INDENT);
				SetColour(titleText->Panel(), EGRSchemeColourSurface::NAME_TEXT, HEADER_TEXT_COLOUR);
			}

			AddHeader("Preset");
			AddButtonRow("Preset", ERowKind::Choice, { ButtonSpec{ "< Previous", EAnimatrixAction::PresetPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::PresetNext } });
			AddButtonRow("File", ERowKind::Choice, { ButtonSpec{ "Reload F5", EAnimatrixAction::ReloadConfig }, ButtonSpec{ "Save", EAnimatrixAction::SaveConfig }, ButtonSpec{ "Hide Tab", EAnimatrixAction::TogglePanel } });

			AddHeader("Playback");
			AddButtonRow("Play", ERowKind::Toggle, { ButtonSpec{ "Pause Space", EAnimatrixAction::PauseResume }, ButtonSpec{ "Step .", EAnimatrixAction::SingleStep } });
			AddSlider("Time scale", EAnimatrixSetting::TimeScale, 0.05, 2.0, 0.05, 1.0, "x%.2f");
			AddButtonRow("Time presets", ERowKind::Choice, { ButtonSpec{ "0.1x", EAnimatrixAction::TimeScale_0_1 }, ButtonSpec{ "0.25x", EAnimatrixAction::TimeScale_0_25 }, ButtonSpec{ "0.5x", EAnimatrixAction::TimeScale_0_5 }, ButtonSpec{ "1x", EAnimatrixAction::TimeScale_1 } });
			AddSlider("Speed", EAnimatrixSetting::Speed, 0.0, 6.0, 0.1, 1.0, "%.1f m/s");
			AddButtonRow("Gait", ERowKind::Choice, { ButtonSpec{ "Idle", EAnimatrixAction::SpeedIdle }, ButtonSpec{ "Walk", EAnimatrixAction::SpeedWalk }, ButtonSpec{ "Jog", EAnimatrixAction::SpeedJog }, ButtonSpec{ "Run", EAnimatrixAction::SpeedRun }, ButtonSpec{ "Sprint", EAnimatrixAction::SpeedSprint } });
			AddButtonRow("Walk", ERowKind::Choice, { ButtonSpec{ "Restart", EAnimatrixAction::RestartWalk }, ButtonSpec{ "Turn", EAnimatrixAction::TurnAround }, ButtonSpec{ "Steps", EAnimatrixAction::ToggleSteps } });

			AddHeader("Display");
			AddSlider("Body transparency", EAnimatrixSetting::BodyTransparency, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			{
				auto& valueCell = AddRow("Show bones", ERowKind::Toggle);
				bonesButton = &AddButton(valueCell.Widget(), ButtonSpec{ "on", EAnimatrixAction::ToggleBones }, VALUE_WIDTH / 4);
			}

			AddHeader("Camera");
			AddButtonRow("Camera", ERowKind::Choice, { ButtonSpec{ "Side 1", EAnimatrixAction::CameraSide }, ButtonSpec{ "3/4 2", EAnimatrixAction::CameraThreeQuarter }, ButtonSpec{ "Front 3", EAnimatrixAction::CameraFront }, ButtonSpec{ "Orbit 4", EAnimatrixAction::CameraOrbit } });
			AddButtonRow("Turn her", ERowKind::Choice, { ButtonSpec{ "-15 deg", EAnimatrixAction::ViewTurnRight }, ButtonSpec{ "+15 deg", EAnimatrixAction::ViewTurnLeft }, ButtonSpec{ "0 deg", EAnimatrixAction::ViewReset }, ButtonSpec{ "Spin", EAnimatrixAction::ViewSpin } });

			AddHeader("Telemetry");
			cstr telemetryNames[TELEMETRY_LINES] = { "Speed", "Time", "Steps", "Left foot", "Right foot", "Pelvis", "View", "Skeleton" };
			for (int32 i = 0; i < TELEMETRY_LINES; i++)
			{
				telemetryTexts[i] = &AddReadOnly(telemetryNames[i]);
			}

			AddHeader("Status");
			for (int32 i = 0; i < STATUS_LINES; i++)
			{
				auto& row = AddRowDivision(ROW_HEIGHT - 4);
				statusTexts[i] = &AddText(row.Widget(), "", fontId, TEXT_INDENT);
			}

			platform.graphics.GR.SetVisible(true);
		}

		void Layout(Vec2i span) override
		{
			screenSpan = span;
			if (!panel || span.x <= 0 || span.y <= 0)
			{
				return;
			}

			// Docked to the right, the full height of the screen, as the property panel of the HV editor is
			panel->Panel().SetParentOffset({ max(0, span.x - PANEL_WIDTH), 0 });
			panel->Panel().SetConstantWidth(min(PANEL_WIDTH, span.x));
			panel->Panel().SetConstantHeight(span.y);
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

		static double SettingOf(EAnimatrixSetting setting, const StageTelemetry& t)
		{
			switch (setting)
			{
			case EAnimatrixSetting::TimeScale: return t.timeScale;
			case EAnimatrixSetting::Speed: return t.targetSpeed;
			case EAnimatrixSetting::BodyTransparency: return t.bodyTransparency;
			default: return 0;
			}
		}

		// A slider the user moved since the last update sets its setting. Otherwise it shows the stage's value, which keys and buttons change too
		void UpdateSliders(const StageTelemetry& t)
		{
			for (int32 i = 0; i < sliderCount; i++)
			{
				auto& row = sliders[i];
				double position = row.slider->Position();
				bool isFirst = row.lastPosition < -1.0e29;
				if (!isFirst && position != row.lastPosition)
				{
					row.lastPosition = position;
					actions.SetSetting(row.setting, (float)(position * row.toSetting));
				}
				else
				{
					double wanted = SettingOf(row.setting, t) / row.toSetting;
					if (isFirst || fabs(wanted - position) > 1.0e-4)
					{
						row.slider->SetPosition(wanted);
					}
					row.lastPosition = row.slider->Position();
				}
			}
		}

		// Breaks the status into lines at spaces, as many as fit
		void UpdateStatus(cstr status)
		{
			cstr s = status ? status : "";
			for (int32 line = 0; line < STATUS_LINES; line++)
			{
				while (*s == ' ') s++;
				int32 n = StringLength(s);
				int32 take = n;
				if (n > STATUS_LINE_CHARS)
				{
					take = STATUS_LINE_CHARS;
					for (int32 j = STATUS_LINE_CHARS; j > STATUS_LINE_CHARS / 2; j--)
					{
						if (s[j] == ' ') { take = j; break; }
					}
				}

				char text[STATUS_LINE_CHARS + 8];
				SafeFormat(text, "%.*s", take, s);
				SetIfChanged(statusTexts[line], statusLines[line], text);
				s += take;
			}
		}

		void Update(const StageTelemetry& t, cstr presetName, cstr status) override
		{
			char line[TELEMETRY_LINES][160];
			SafeFormat(line[0], "%.2f of %.2f m/s%s", t.actualSpeed, t.targetSpeed, t.isPaused ? "  PAUSED" : "");
			SafeFormat(line[1], "%.2f s  %.2f m  laps %d", t.simSeconds, t.distance, t.wraps);
			SafeFormat(line[2], "%d  %.0f /min  run %.2f%s", t.steps, t.cadence, t.runBlend, t.isAirborne ? "  AIR" : "");
			SafeFormat(line[3], "%s  sole %+.3f m", t.leftPlanted ? "planted " : "swinging", t.leftFootHeight);
			SafeFormat(line[4], "%s  sole %+.3f m", t.rightPlanted ? "planted " : "swinging", t.rightFootHeight);
			SafeFormat(line[5], "%.3f m  drop %.3f  %s", t.hipHeight, t.pelvisDrop, WalkStateName(t.walkState));
			SafeFormat(line[6], "%.0f deg  tilt %+.0f  zoom x%.2f", t.viewYaw.degrees, t.viewPitch.degrees, t.viewZoom);
			SafeFormat(line[7], "%d bones, %d drawn%s", t.skeletonBones, t.boneSegments, t.areBonesDrawn || !t.showBones || t.bodyTransparency > 0 ? "" : " (opaque)");

			for (int32 i = 0; i < TELEMETRY_LINES; i++)
			{
				SetIfChanged(telemetryTexts[i], telemetryLines[i], line[i]);
			}

			char title[256];
			SafeFormat(title, "Animatrix - %s", presetName && *presetName ? presetName : "(no preset)");
			SetIfChanged(titleText, lastTitle, title);
			UpdateStatus(status);

			// Toggles flip themselves when clicked, so each is put as the stage has it, which the click changed through the actions
			for (int32 i = 0; i < buttonCount; i++)
			{
				if (IsToggleOrChoice(buttonActions[i]))
				{
					buttons[i]->SetPressedNoCallback(IsPressed(buttonActions[i], t));
				}
			}

			if (bonesButton)
			{
				cstr wanted = t.showBones ? "on" : "off";
				if (!Eq(bonesTitle, wanted))
				{
					bonesTitle = wanted;
					bonesButton->SetTitle(wanted);
				}
			}

			UpdateSliders(t);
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
				if (buttonActions[i] == action)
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

		bool TryGetSliderPoint(EAnimatrixSetting setting, float fraction, Vec2i& point) const override
		{
			for (int32 i = 0; i < sliderCount; i++)
			{
				if (sliders[i].setting == setting)
				{
					GuiRect rect = sliders[i].slider->Panel().AbsRect();
					int32 slot = Width(rect) - 2 * SLIDER_SLOT_PADDING;
					if (slot <= 0 || rect.bottom <= rect.top)
					{
						return false;
					}

					point = Vec2i{ rect.left + SLIDER_SLOT_PADDING + (int32)(clamp(fraction, 0.0f, 1.0f) * slot + 0.5f), (rect.top + rect.bottom) / 2 };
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

		void GetLayout(Vec2i& span, GuiRect& panelRect) const override
		{
			span = screenSpan;
			panelRect = panel ? panel->Panel().AbsRect() : GuiRect{ 0, 0, 0, 0 };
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
