// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The GR overlay of the animatrix: a property panel docked to the right hand side of the screen, in the style of the property panel of the HV editor (hv.editor.gr.panel.cpp and hv.editor.gr.properties.cpp):
// a dark translucent body with grey edges, section headers in the editor's dark blue tab strip colour, and rows of a name cell, tinted by the kind of the row, and a value cell. Buttons are the editor's dark blue,
// and a toggle, or the selected choice of a row of choices, is pressed, pale blue with dark text, as the editor's tabs and bool rows are. Sliders fill their slot in the button blue and show their value.
// The rest of the screen is left clear, for the stage.
// Above a tab strip, always on show, are the play and step buttons, the gait, the speed, the time scale and the transparency of her body. The Stage tab has the presets, the camera and the telemetry, and the Walk, Run/Sprint and
// Torso/Arms tabs the sliders of the walk parameters best judged by eye (EWalkTuning). The slider the cursor is over, or that the left button is dragging, is the active tuning, edged in amber, whose bones the stage lights
#include "animatrix.h"
#include <rococo.apparel.profile.h>
#include <rococo.mplat.h>
#include <rococo.gui.retained.h>
#include <rococo.gui.retained.ex.h>
#include <rococo.strings.h>
#include <rococo.ui.h>
#include <rococo.os.h> // OS::TryGetColourFromDialog, the Windows colour dialog of the colour pickers
#include <vector>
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
	// The bevel of a button. The edge named top left is drawn along the bottom and the left, and the one named bottom right along the top and the right,
	// so a raised button has its light edges along the top and the right, and a pressed one, a toggle that is on, has them along the bottom and the left
	const RGBAb BUTTON_EDGE_TOP_LEFT(4, 4, 24, 255);
	const RGBAb BUTTON_EDGE_BOTTOM_RIGHT(120, 128, 196, 255);
	const RGBAb BUTTON_EDGE_TOP_LEFT_HOVERED(16, 16, 48, 255);
	const RGBAb BUTTON_EDGE_BOTTOM_RIGHT_HOVERED(236, 240, 255, 255);
	const RGBAb BUTTON_EDGE_TOP_LEFT_PRESSED(236, 236, 255, 255);
	const RGBAb BUTTON_EDGE_BOTTOM_RIGHT_PRESSED(64, 64, 128, 255);
	const RGBAb BUTTON_EDGE_TOP_LEFT_PRESSED_HOVERED(255, 255, 255, 255);
	const RGBAb BUTTON_EDGE_BOTTOM_RIGHT_PRESSED_HOVERED(80, 80, 150, 255);
	constexpr int32 BUTTON_GAP = 3;          // Pixels between neighbouring buttons, so each reads as a button of its own
	const RGBAb TRANSPARENT_COLOUR(0, 0, 0, 0);
	// Scrollbar colours matching the dark navy and grey panel skin
	const RGBAb SCROLLER_TRACK_COLOUR(16, 18, 32, 240);
	const RGBAb SCROLLER_TRACK_COLOUR_HOVERED(22, 26, 44, 245);
	const RGBAb SCROLLER_TRACK_EDGE_TL(64, 68, 84, 255);
	const RGBAb SCROLLER_TRACK_EDGE_BR(28, 30, 44, 255);
	const RGBAb SCROLLER_TRACK_EDGE_TL_HOVERED(96, 102, 128, 255);
	const RGBAb SCROLLER_TRACK_EDGE_BR_HOVERED(40, 44, 62, 255);
	const RGBAb SCROLLER_THUMB_COLOUR(112, 118, 134, 255);
	const RGBAb SCROLLER_THUMB_COLOUR_HOVERED(156, 164, 186, 255);
	const RGBAb SCROLLER_THUMB_COLOUR_PRESSED(192, 198, 224, 255);
	const RGBAb SCROLLER_THUMB_COLOUR_PRESSED_HOVERED(210, 216, 240, 255);
	const RGBAb SCROLLER_THUMB_EDGE_TL(168, 174, 194, 255);
	const RGBAb SCROLLER_THUMB_EDGE_BR(52, 56, 70, 255);
	const RGBAb SCROLLER_THUMB_EDGE_TL_HOVERED(224, 228, 244, 255);
	const RGBAb SCROLLER_THUMB_EDGE_BR_HOVERED(72, 78, 96, 255);
	const RGBAb SCROLLER_BTN_COLOUR(24, 28, 56, 255);
	const RGBAb SCROLLER_BTN_COLOUR_HOVERED(40, 48, 88, 255);
	const RGBAb SCROLLER_BTN_COLOUR_PRESSED(80, 90, 140, 255);
	const RGBAb SCROLLER_BTN_EDGE_TL(96, 104, 136, 255);
	const RGBAb SCROLLER_BTN_EDGE_BR(16, 18, 32, 255);
	const RGBAb SCROLLER_ARROW_COLOUR(200, 206, 224, 255);
	const RGBAb SCROLLER_ARROW_COLOUR_HOVERED(255, 255, 255, 255);

	constexpr int32 PANEL_WIDTH = 392;
	constexpr int32 CLOTHING_PANEL_WIDTH = PANEL_WIDTH; // The clothing panel on the left is as wide as the property panel on the right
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
	constexpr int32 TELEMETRY_LINES = 10;
	constexpr int32 MAX_BUTTONS = 960;
	constexpr int32 MAX_SLIDERS = 1024;   // Sliders of every panel and page together, the left panel and the hair panels included
	constexpr int32 TAB_COUNT = 18;         // EPanelTab: Stage..Analysis + BraidEditor
	constexpr int32 TOOLBAR_HEIGHT = 40;    // The toolbar at the top left: File, then the tools of the modes, with 32 x 32 icons
	constexpr int32 TOOL_WIDTH = 40;
	constexpr int32 FILE_BUTTON_WIDTH = 56;
	constexpr int32 FILE_MENU_WIDTH = 120;
	constexpr int32 FILE_MENU_ROW_HEIGHT = 24;
	constexpr int32 KEYFRAMES_BUTTON_WIDTH = 84;
	constexpr int32 KEYFRAMES_MENU_WIDTH = 130;
	constexpr cstr LOCOMOTION_ICON = "!textures/toolbars/train.tif";
	constexpr cstr FACE_ICON = "!textures/toolbars/face.tif";
	constexpr cstr SWORD_ICON = "!textures/toolbars/sword.tif";
	constexpr cstr FLAG_ICON = "!textures/toolbars/flag.tif";
	constexpr cstr SHOE_ICON = "!textures/toolbars/shoe.tif";
	constexpr cstr SHIRT_ICON = "!textures/toolbars/shirt.tif";
	constexpr cstr TROUSERS_ICON = "!textures/toolbars/trousers.tif";
	constexpr cstr OUTFIT_ICON = "!textures/toolbars/outfit.tif";
	constexpr cstr KEYFRAME_ICON = "!textures/toolbars/keyframe.tif";
	constexpr cstr BARBER_ICON = "!textures/toolbars/barber.tif"; // The Hair Editor: a barber pole
	constexpr cstr BRAID_ICON = "!textures/toolbars/braid.tif"; // The Braid Editor: a double helix
	constexpr cstr CAMERA_ICON = "!textures/toolbars/camera.tif"; // Combat recorder snapshot
	constexpr cstr ANALYSIS_ICON = "!textures/toolbars/analysis.tif"; // Combat Analysis mode
	constexpr int32 MODE_TOOL_COUNT = 14;   // Locomotion .. Analysis + BraidEditor
	constexpr int32 TAB_STRIP_HEIGHT = 22;
	constexpr int32 ALWAYS_ON_PAGE = -1;    // A row above the tabs, on show whatever the tab
	constexpr cstr CLOTHING_SECTION_META = "ClothingSection";
	const RGBAb ACTIVE_SLIDER_EDGE(255, 168, 24, 255); // The amber of the bones the active slider lights

	// The floating hint box: the panel's dark body, a little more opaque so the stage does not show through the words, its title in the amber of the active slider
	const RGBAb HINT_BACK_COLOUR(0, 0, 24, 240);
	const RGBAb HINT_EDGE_COLOUR(160, 160, 176, 255);
	constexpr int32 HINT_MAX_WIDTH = 320;       // Pixels. The text wraps at spaces to fit
	constexpr int32 HINT_PADDING = 8;
	constexpr int32 HINT_GAP = 8;               // Between the box and the row it describes, and between the box and the edges of the screen

	constexpr double MPH_PER_METRE_PER_SECOND = 3600.0 / 1609.344; // A mile is 1609.344 m, an hour 3600 s

	constexpr double METRES_PER_INCH = 0.0254;
	constexpr double POUNDS_PER_KG = 2.20462262185;

	template<size_t CAPACITY> void FormatHeightBothUnits(char(&buffer)[CAPACITY], float metres)
	{
		double totalInches = (double)metres / METRES_PER_INCH;
		double roundedTenths = floor(totalInches * 10.0 + 0.5) * 0.1;
		int32 feet = (int32)floor(roundedTenths / 12.0);
		double inches = roundedTenths - (double)feet * 12.0;
		if (inches >= 12.0)
		{
			feet++;
			inches = 0.0;
		}
		SafeFormat(buffer, "%.2f m (%d' %.1f\")", (double)metres, feet, inches);
	}

	template<size_t CAPACITY> void FormatWeightBothUnits(char(&buffer)[CAPACITY], float kilograms)
	{
		SafeFormat(buffer, "%.1f kg (%.1f lb)", (double)kilograms, (double)kilograms * POUNDS_PER_KG);
	}

	// A speed in both units, as the Speed slider shows it: "1.4 m/s (3.1 mph)"
	template<size_t CAPACITY> void FormatSpeedBothUnits(char(&buffer)[CAPACITY], double metresPerSecond)
	{
		SafeFormat(buffer, "%.1f m/s (%.1f mph)", metresPerSecond, metresPerSecond * MPH_PER_METRE_PER_SECOND);
	}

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
		case EAnimatrixAction::ToggleStageShirt: return t.showShirt;
		case EAnimatrixAction::CycleStageSkinLinks: return t.skinLinkDebug != 0;
		case EAnimatrixAction::ToggleShirtDiag: return t.isShirtDiag;
		case EAnimatrixAction::ShirtSleeveMatch: return t.shirt.sleeveColour == EGarmentColour::MatchBodice;
		case EAnimatrixAction::ShirtSleeveWhite: return t.shirt.sleeveColour == EGarmentColour::White;
		case EAnimatrixAction::ShirtSleeveBlack: return t.shirt.sleeveColour == EGarmentColour::Black;
		case EAnimatrixAction::ShirtSleeveRed:   return t.shirt.sleeveColour == EGarmentColour::Red;
		case EAnimatrixAction::ShirtSleeveBlue:  return t.shirt.sleeveColour == EGarmentColour::Blue;
		case EAnimatrixAction::ShirtSleeveGreen: return t.shirt.sleeveColour == EGarmentColour::Green;
		case EAnimatrixAction::ShirtSleeveNavy:  return t.shirt.sleeveColour == EGarmentColour::Navy;
		case EAnimatrixAction::ShirtSleeveGold:  return t.shirt.sleeveColour == EGarmentColour::Gold;
		case EAnimatrixAction::ShirtCuffMatch: return t.shirt.cuffColour == EGarmentColour::MatchBodice;
		case EAnimatrixAction::ShirtCuffWhite: return t.shirt.cuffColour == EGarmentColour::White;
		case EAnimatrixAction::ShirtCuffBlack: return t.shirt.cuffColour == EGarmentColour::Black;
		case EAnimatrixAction::ShirtCuffRed: return t.shirt.cuffColour == EGarmentColour::Red;
		case EAnimatrixAction::ShirtCuffBlue: return t.shirt.cuffColour == EGarmentColour::Blue;
		case EAnimatrixAction::ShirtCuffGreen: return t.shirt.cuffColour == EGarmentColour::Green;
		case EAnimatrixAction::ShirtCuffNavy: return t.shirt.cuffColour == EGarmentColour::Navy;
		case EAnimatrixAction::ShirtCuffGold: return t.shirt.cuffColour == EGarmentColour::Gold;
		case EAnimatrixAction::ShirtBodyDefault: return t.shirt.bodyColour == EGarmentColour::MatchBodice;
		case EAnimatrixAction::ShirtBodyWhite: return t.shirt.bodyColour == EGarmentColour::White;
		case EAnimatrixAction::ShirtBodyBlack: return t.shirt.bodyColour == EGarmentColour::Black;
		case EAnimatrixAction::ShirtBodyRed:   return t.shirt.bodyColour == EGarmentColour::Red;
		case EAnimatrixAction::ShirtBodyBlue:  return t.shirt.bodyColour == EGarmentColour::Blue;
		case EAnimatrixAction::ShirtBodyGreen: return t.shirt.bodyColour == EGarmentColour::Green;
		case EAnimatrixAction::ShirtBodyNavy:  return t.shirt.bodyColour == EGarmentColour::Navy;
		case EAnimatrixAction::ShirtBodyGold:  return t.shirt.bodyColour == EGarmentColour::Gold;
		case EAnimatrixAction::ShirtWeavePlain:       return t.shirt.weave == EShirtWeave::Plain;
		case EAnimatrixAction::ShirtWeaveTwill:       return t.shirt.weave == EShirtWeave::Twill;
		case EAnimatrixAction::ShirtWeaveHerringbone: return t.shirt.weave == EShirtWeave::Herringbone;
		case EAnimatrixAction::ShirtWeaveBasket:      return t.shirt.weave == EShirtWeave::Basket;
		case EAnimatrixAction::ShirtCollarNone:   return t.shirt.collar == EShirtCollar::None;
		case EAnimatrixAction::ShirtCollarCollar: return t.shirt.collar == EShirtCollar::Collar;
		case EAnimatrixAction::ShirtCollarLapel:  return t.shirt.collar == EShirtCollar::Lapel;
		case EAnimatrixAction::ShirtFrontClosed:  return t.shirt.front == EShirtFront::Closed;
		case EAnimatrixAction::ShirtFrontOpen:    return t.shirt.front == EShirtFront::Open;
		case EAnimatrixAction::ShirtBoningNone:       return t.shirt.boning == EShirtBoning::None;
		case EAnimatrixAction::ShirtBoningSeams:      return t.shirt.boning == EShirtBoning::Seams;
		case EAnimatrixAction::ShirtBoningPrincess:   return t.shirt.boning == EShirtBoning::Princess;
		case EAnimatrixAction::ShirtBoningHorizontal: return t.shirt.boning == EShirtBoning::Horizontal;
		case EAnimatrixAction::ShirtBoningChevron:    return t.shirt.boning == EShirtBoning::Chevron;
		case EAnimatrixAction::ShirtBoningDiamond:    return t.shirt.boning == EShirtBoning::Diamond;
		case EAnimatrixAction::ShirtTuckUntucked: return !t.shirt.tucked;
		case EAnimatrixAction::ShirtTuckTucked:   return t.shirt.tucked;
		case EAnimatrixAction::ShirtMesh10k:  return t.shirt.meshDensityExp == 0;
		case EAnimatrixAction::ShirtMesh20k:  return t.shirt.meshDensityExp == 1;
		case EAnimatrixAction::ShirtMesh40k:  return t.shirt.meshDensityExp == 2;
		case EAnimatrixAction::ShirtMesh80k:  return t.shirt.meshDensityExp == 3;
		case EAnimatrixAction::ShirtMesh160k: return t.shirt.meshDensityExp == 4;
		case EAnimatrixAction::ShirtMesh320k: return t.shirt.meshDensityExp == 5;
		case EAnimatrixAction::ShirtMesh640k: return t.shirt.meshDensityExp == 6;
		case EAnimatrixAction::ToggleStageTrousers: return t.showTrousers;
		case EAnimatrixAction::ToggleStageTights: return t.showTights;
		case EAnimatrixAction::TightsColourBlack: return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::Black;
		case EAnimatrixAction::TightsColourNavy:  return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::Navy;
		case EAnimatrixAction::TightsColourRed:   return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::Red;
		case EAnimatrixAction::TightsColourWhite: return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::White;
		case EAnimatrixAction::TightsColourGreen: return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::Green;
		case EAnimatrixAction::TightsColourBlue:  return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::Blue;
		case EAnimatrixAction::TightsColourGold:  return !t.tights.useCustomColour && t.tights.colour == EGarmentColour::Gold;
		case EAnimatrixAction::ToggleStageBodywear: return t.showBodywear;
		case EAnimatrixAction::BodywearStyleVCutBriefs: return t.bodywear.style == EBodywearStyle::VCutBriefs;
		case EAnimatrixAction::BodywearStyleVCutSwimsuit: return t.bodywear.style == EBodywearStyle::VCutSwimsuit;
		case EAnimatrixAction::BodywearStyleLeotard: return t.bodywear.style == EBodywearStyle::Leotard;
		case EAnimatrixAction::BodywearMeshTopNone: return t.bodywear.swimsuitMeshTop == ESwimsuitMeshTop::None;
		case EAnimatrixAction::BodywearMeshTopSleeveless: return t.bodywear.swimsuitMeshTop == ESwimsuitMeshTop::Sleeveless;
		case EAnimatrixAction::BodywearMeshTopSleeved: return t.bodywear.swimsuitMeshTop == ESwimsuitMeshTop::Sleeved;
		case EAnimatrixAction::BodywearMeshTopUnderbust: return t.bodywear.swimsuitMeshTop == ESwimsuitMeshTop::UnderbustTurtleneck;
		case EAnimatrixAction::ModelMorphWaistNip0: return t.modelMorph.waistNipPercent < 2;
		case EAnimatrixAction::ModelMorphWaistNip4: return t.modelMorph.waistNipPercent >= 2 && t.modelMorph.waistNipPercent < 6;
		case EAnimatrixAction::ModelMorphWaistNip7: return t.modelMorph.waistNipPercent >= 6 && t.modelMorph.waistNipPercent < 9;
		case EAnimatrixAction::ModelMorphWaistNip10: return t.modelMorph.waistNipPercent >= 9;
		case EAnimatrixAction::HeadwearNone: return t.armour.headwear.type == EHeadwearType::None;
		case EAnimatrixAction::HeadwearBowler: return t.armour.headwear.type == EHeadwearType::Bowler;
		case EAnimatrixAction::HeadwearTopHat: return t.armour.headwear.type == EHeadwearType::TopHat;
		case EAnimatrixAction::HeadwearArmet: return t.armour.headwear.type == EHeadwearType::Armet;
		case EAnimatrixAction::HeadwearBascinet: return t.armour.headwear.type == EHeadwearType::Bascinet;
		case EAnimatrixAction::HeadwearPokeBonnet: return t.armour.headwear.type == EHeadwearType::PokeBonnet;
		case EAnimatrixAction::HeadwearSpoonBonnet: return t.armour.headwear.type == EHeadwearType::SpoonBonnet;
		case EAnimatrixAction::HeadwearCapoteBonnet: return t.armour.headwear.type == EHeadwearType::CapoteBonnet;
		case EAnimatrixAction::ToggleArmourCuirass: return t.armour.showCuirass;
		case EAnimatrixAction::ToggleArmourShoulderStraps: return t.armour.showShoulderStraps;
		case EAnimatrixAction::ToggleArmourCuisse: return t.armour.showCuisse;
		case EAnimatrixAction::ToggleArmourPoleyn: return t.armour.showPoleyn;
		case EAnimatrixAction::ToggleArmourGreave: return t.armour.showGreave;
		case EAnimatrixAction::ToggleArmourRerebrace: return t.armour.showRerebrace;
		case EAnimatrixAction::ToggleArmourCouter: return t.armour.showCouter;
		case EAnimatrixAction::ToggleArmourVambrace: return t.armour.showVambrace;
		case EAnimatrixAction::ToggleArmourGauntlets: return t.armour.showGauntlets;
		case EAnimatrixAction::ToggleArmourSabatons: return t.armour.showSabatons;
		case EAnimatrixAction::ShieldNone: return t.armour.shieldType == ArmourSettings::EShieldType::None;
		case EAnimatrixAction::ShieldBuckler: return t.armour.shieldType == ArmourSettings::EShieldType::Buckler;
		case EAnimatrixAction::ShieldHeater: return t.armour.shieldType == ArmourSettings::EShieldType::Heater;
		case EAnimatrixAction::ShieldKite: return t.armour.shieldType == ArmourSettings::EShieldType::Kite;
		case EAnimatrixAction::ShieldRound: return t.armour.shieldType == ArmourSettings::EShieldType::Round;
		case EAnimatrixAction::MailNone: return t.armour.mailType == ArmourSettings::EMailType::None;
		case EAnimatrixAction::MailChainmail: return t.armour.mailType == ArmourSettings::EMailType::Chainmail;
		case EAnimatrixAction::MailScale: return t.armour.mailType == ArmourSettings::EMailType::Scale;
			case EAnimatrixAction::ButtonsSleeveOff: return !t.armour.buttons.sleeveEnds;
			case EAnimatrixAction::ButtonsSleeveOn: return t.armour.buttons.sleeveEnds;
			case EAnimatrixAction::ButtonsShirtOff: return !t.armour.buttons.shirtFront;
			case EAnimatrixAction::ButtonsShirtOn: return t.armour.buttons.shirtFront;
			case EAnimatrixAction::ButtonsCollarOff: return !t.armour.buttons.collar;
			case EAnimatrixAction::ButtonsCollarOn: return t.armour.buttons.collar;
			case EAnimatrixAction::ButtonsHalterOff: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::None;
			case EAnimatrixAction::ButtonsHalterOn: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::Buttons;
			case EAnimatrixAction::ButtonsHalterAuto: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::Auto;
			case EAnimatrixAction::BodywearClosureAuto: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::Auto;
			case EAnimatrixAction::BodywearClosureButtons: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::Buttons;
			case EAnimatrixAction::BodywearClosureZip: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::Zip;
			case EAnimatrixAction::BodywearClosureNone: return t.armour.buttons.bodywearClosure == ArmourSettings::EBodywearClosure::None;
			case EAnimatrixAction::ZipperMetalBrass: return t.armour.buttons.zipperMetal == ArmourSettings::EZipperMetal::Brass;
			case EAnimatrixAction::ZipperMetalNickel: return t.armour.buttons.zipperMetal == ArmourSettings::EZipperMetal::Nickel;
			case EAnimatrixAction::ZipperMetalGunmetal: return t.armour.buttons.zipperMetal == ArmourSettings::EZipperMetal::Gunmetal;
		case EAnimatrixAction::BodywearLeotardSleeveSleeveless: return t.bodywear.leotardSleeve == ELeotardSleeve::Sleeveless;
		case EAnimatrixAction::BodywearLeotardSleeveCap: return t.bodywear.leotardSleeve == ELeotardSleeve::Cap;
		case EAnimatrixAction::BodywearLeotardSleeveShort: return t.bodywear.leotardSleeve == ELeotardSleeve::Short;
		case EAnimatrixAction::BodywearLeotardSleeveLong: return t.bodywear.leotardSleeve == ELeotardSleeve::Long;
		case EAnimatrixAction::BodywearMeshBodysuitOff: return !t.bodywear.leotardMeshBodysuit;
		case EAnimatrixAction::BodywearMeshBodysuitOn: return t.bodywear.leotardMeshBodysuit && t.bodywear.meshBodysuitSleeves == Apparel::EMeshBodysuitSleeves::Sleeved;
		case EAnimatrixAction::BodywearMeshBodysuitSleeveless: return t.bodywear.leotardMeshBodysuit && t.bodywear.meshBodysuitSleeves == Apparel::EMeshBodysuitSleeves::Sleeveless;
		case EAnimatrixAction::BodywearLeotardNecklineScoop: return t.bodywear.leotardNeckline == ELeotardNeckline::Scoop;
		case EAnimatrixAction::BodywearLeotardNecklineCrew: return t.bodywear.leotardNeckline == ELeotardNeckline::Crew;
		case EAnimatrixAction::BodywearLeotardNecklineVNeck: return t.bodywear.leotardNeckline == ELeotardNeckline::VNeck;
		case EAnimatrixAction::BodywearLeotardNecklineSquare: return t.bodywear.leotardNeckline == ELeotardNeckline::Square;
		case EAnimatrixAction::BodywearLeotardNecklineSweetheart: return t.bodywear.leotardNeckline == ELeotardNeckline::Sweetheart;
		case EAnimatrixAction::BodywearLeotardNecklineHalter: return t.bodywear.leotardNeckline == ELeotardNeckline::Halter;
		case EAnimatrixAction::BodywearLeotardNecklineTurtleneck: return t.bodywear.leotardNeckline == ELeotardNeckline::Turtleneck;
		case EAnimatrixAction::BodywearColourBlack: return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::Black;
		case EAnimatrixAction::BodywearColourNavy:  return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::Navy;
		case EAnimatrixAction::BodywearColourRed:   return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::Red;
		case EAnimatrixAction::BodywearColourWhite: return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::White;
		case EAnimatrixAction::BodywearColourGreen: return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::Green;
		case EAnimatrixAction::BodywearColourBlue:  return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::Blue;
		case EAnimatrixAction::BodywearColourGold:  return !t.bodywear.useCustomColour && t.bodywear.colour == EGarmentColour::Gold;
		case EAnimatrixAction::ToggleStageSoles: return t.showSoles;
		case EAnimatrixAction::ShoeUpperNone: return t.soles.upperStyle == EShoeUpperStyle::None;
		case EAnimatrixAction::ShoeUpperShoe: return t.soles.upperStyle == EShoeUpperStyle::Shoe;
		case EAnimatrixAction::ShoeUpperOpenToe: return t.soles.upperStyle == EShoeUpperStyle::OpenToe;
		case EAnimatrixAction::ShoeUpperSandal: return t.soles.upperStyle == EShoeUpperStyle::Sandal;
		case EAnimatrixAction::ShoeUpperBoot: return t.soles.upperStyle == EShoeUpperStyle::Boot;
		case EAnimatrixAction::ShoeUpperHeeledShoe: return t.soles.upperStyle == EShoeUpperStyle::HeeledShoe;
		case EAnimatrixAction::ShoeUpperWellington: return t.soles.upperStyle == EShoeUpperStyle::Wellington;
		case EAnimatrixAction::FootwearNone: return !t.showSoles;
		case EAnimatrixAction::FootwearSolesOnly: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::None;
		case EAnimatrixAction::FootwearShoe: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::Shoe;
		case EAnimatrixAction::FootwearOpenToe: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::OpenToe;
		case EAnimatrixAction::FootwearSandal: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::Sandal;
		case EAnimatrixAction::FootwearBoot: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::Boot;
		case EAnimatrixAction::FootwearHeeledShoe: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::HeeledShoe;
		case EAnimatrixAction::FootwearWellington: return t.showSoles && t.soles.upperStyle == EShoeUpperStyle::Wellington;
		case EAnimatrixAction::ShoeToeCapQuartic: return t.soles.toeCapMode == EShoeToeCapMode::Quartic;
		case EAnimatrixAction::ShoeToeCapConcentric: return t.soles.toeCapMode == EShoeToeCapMode::Concentric;
		case EAnimatrixAction::ShoeMatchFootTop: return t.soles.matchFootTop;
		case EAnimatrixAction::ShoeWellingtonToeCap: return t.soles.wellingtonToeCap;
		case EAnimatrixAction::CycleTrouserSkinLinks: return t.trouserSkinLinkDebug != 0;
		case EAnimatrixAction::TrouserLengthShorts: return t.trousers.length == ETrousersLength::Shorts;
		case EAnimatrixAction::TrouserLengthKnee: return t.trousers.length == ETrousersLength::Knee;
		case EAnimatrixAction::TrouserLengthCapri: return t.trousers.length == ETrousersLength::Capri;
		case EAnimatrixAction::TrouserLengthFull: return t.trousers.length == ETrousersLength::Full;
		case EAnimatrixAction::TrouserFitLoose: return t.trousers.fit < -0.5f;
		case EAnimatrixAction::TrouserFitRegular: return t.trousers.fit >= -0.5f && t.trousers.fit <= 0.5f;
		case EAnimatrixAction::TrouserFitFitted: return t.trousers.fit > 0.5f;
		case EAnimatrixAction::TrouserColourNavy: return t.trousers.colour == EGarmentColour::Navy;
		case EAnimatrixAction::TrouserColourBlack: return t.trousers.colour == EGarmentColour::Black;
		case EAnimatrixAction::TrouserColourGrey: return t.trousers.colour == EGarmentColour::MatchBodice;
		case EAnimatrixAction::TrouserColourKhaki: return t.trousers.colour == EGarmentColour::Gold;
		case EAnimatrixAction::TrouserWeavePlain: return t.trousers.weave == EShirtWeave::Plain;
		case EAnimatrixAction::TrouserWeaveTwill: return t.trousers.weave == EShirtWeave::Twill;
		case EAnimatrixAction::TrouserWeaveHerringbone: return t.trousers.weave == EShirtWeave::Herringbone;
		case EAnimatrixAction::TrouserWeaveBasket: return t.trousers.weave == EShirtWeave::Basket;
		case EAnimatrixAction::TrouserBoningSeams: return t.trousers.boningSeams;
		case EAnimatrixAction::TrouserBoningPockets: return t.trousers.boningPockets;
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
		case EAnimatrixAction::ToggleStageShirt:
		case EAnimatrixAction::ToggleStageTrousers:
		case EAnimatrixAction::ToggleStageTights:
		case EAnimatrixAction::TightsColourBlack:
		case EAnimatrixAction::TightsColourNavy:
		case EAnimatrixAction::TightsColourRed:
		case EAnimatrixAction::TightsColourWhite:
		case EAnimatrixAction::TightsColourGreen:
		case EAnimatrixAction::TightsColourBlue:
		case EAnimatrixAction::TightsColourGold:
		case EAnimatrixAction::ToggleStageBodywear:
		case EAnimatrixAction::BodywearStyleVCutBriefs:
		case EAnimatrixAction::BodywearStyleVCutSwimsuit:
		case EAnimatrixAction::BodywearStyleLeotard:
		case EAnimatrixAction::BodywearMeshTopNone:
		case EAnimatrixAction::BodywearMeshTopSleeveless:
		case EAnimatrixAction::BodywearMeshTopSleeved:
		case EAnimatrixAction::BodywearMeshTopUnderbust:
		case EAnimatrixAction::ModelMorphWaistNip0:
		case EAnimatrixAction::ModelMorphWaistNip4:
		case EAnimatrixAction::ModelMorphWaistNip7:
		case EAnimatrixAction::ModelMorphWaistNip10:
		case EAnimatrixAction::HeadwearNone:
		case EAnimatrixAction::HeadwearBowler:
		case EAnimatrixAction::HeadwearTopHat:
		case EAnimatrixAction::HeadwearArmet:
		case EAnimatrixAction::HeadwearBascinet:
		case EAnimatrixAction::HeadwearPokeBonnet:
		case EAnimatrixAction::HeadwearSpoonBonnet:
		case EAnimatrixAction::HeadwearCapoteBonnet:
		case EAnimatrixAction::ToggleArmourCuirass:
		case EAnimatrixAction::ToggleArmourShoulderStraps:
		case EAnimatrixAction::ToggleArmourCuisse:
		case EAnimatrixAction::ToggleArmourPoleyn:
		case EAnimatrixAction::ToggleArmourGreave:
		case EAnimatrixAction::ToggleArmourRerebrace:
		case EAnimatrixAction::ToggleArmourCouter:
		case EAnimatrixAction::ToggleArmourVambrace:
		case EAnimatrixAction::ToggleArmourGauntlets:
		case EAnimatrixAction::ToggleArmourSabatons:
		case EAnimatrixAction::ShieldNone:
		case EAnimatrixAction::ShieldBuckler:
		case EAnimatrixAction::ShieldHeater:
		case EAnimatrixAction::ShieldKite:
		case EAnimatrixAction::ShieldRound:
		case EAnimatrixAction::MailNone:
		case EAnimatrixAction::MailChainmail:
		case EAnimatrixAction::MailScale:
		case EAnimatrixAction::BodywearLeotardSleeveSleeveless:
		case EAnimatrixAction::BodywearLeotardSleeveCap:
		case EAnimatrixAction::BodywearLeotardSleeveShort:
		case EAnimatrixAction::BodywearLeotardSleeveLong:
		case EAnimatrixAction::BodywearMeshBodysuitOff:
		case EAnimatrixAction::BodywearMeshBodysuitOn:
		case EAnimatrixAction::BodywearMeshBodysuitSleeveless:
		case EAnimatrixAction::BodywearLeotardNecklineScoop:
		case EAnimatrixAction::BodywearLeotardNecklineCrew:
		case EAnimatrixAction::BodywearLeotardNecklineVNeck:
		case EAnimatrixAction::BodywearLeotardNecklineSquare:
		case EAnimatrixAction::BodywearLeotardNecklineSweetheart:
		case EAnimatrixAction::BodywearLeotardNecklineHalter:
		case EAnimatrixAction::BodywearLeotardNecklineTurtleneck:
		case EAnimatrixAction::BodywearColourBlack:
		case EAnimatrixAction::BodywearColourNavy:
		case EAnimatrixAction::BodywearColourRed:
		case EAnimatrixAction::BodywearColourWhite:
		case EAnimatrixAction::BodywearColourGreen:
		case EAnimatrixAction::BodywearColourBlue:
		case EAnimatrixAction::BodywearColourGold:
		case EAnimatrixAction::ToggleStageSoles:
		case EAnimatrixAction::ShoeUpperNone:
		case EAnimatrixAction::ShoeUpperShoe:
		case EAnimatrixAction::ShoeUpperOpenToe:
		case EAnimatrixAction::ShoeUpperSandal:
		case EAnimatrixAction::ShoeUpperBoot:
		case EAnimatrixAction::ShoeUpperHeeledShoe:
		case EAnimatrixAction::ShoeUpperWellington:
		case EAnimatrixAction::FootwearNone:
		case EAnimatrixAction::FootwearSolesOnly:
		case EAnimatrixAction::FootwearShoe:
		case EAnimatrixAction::FootwearOpenToe:
		case EAnimatrixAction::FootwearSandal:
		case EAnimatrixAction::FootwearBoot:
		case EAnimatrixAction::FootwearHeeledShoe:
		case EAnimatrixAction::FootwearWellington:
		case EAnimatrixAction::ShoeToeCapQuartic:
		case EAnimatrixAction::ShoeToeCapConcentric:
		case EAnimatrixAction::ShoeMatchFootTop:
		case EAnimatrixAction::ShoeWellingtonToeCap:
		case EAnimatrixAction::CycleTrouserSkinLinks:
		case EAnimatrixAction::CycleStageSkinLinks:
		case EAnimatrixAction::ToggleShirtDiag:
		case EAnimatrixAction::TabStage:
		case EAnimatrixAction::TabWalk:
		case EAnimatrixAction::TabRun:
		case EAnimatrixAction::TabBody:
		case EAnimatrixAction::TabShirt:
		case EAnimatrixAction::ShirtSleeveMatch:
		case EAnimatrixAction::ShirtSleeveWhite:
		case EAnimatrixAction::ShirtSleeveBlack:
		case EAnimatrixAction::ShirtSleeveRed:
		case EAnimatrixAction::ShirtSleeveBlue:
		case EAnimatrixAction::ShirtSleeveGreen:
		case EAnimatrixAction::ShirtSleeveNavy:
		case EAnimatrixAction::ShirtSleeveGold:
		case EAnimatrixAction::ShirtCuffMatch:
		case EAnimatrixAction::ShirtCuffWhite:
		case EAnimatrixAction::ShirtCuffBlack:
		case EAnimatrixAction::ShirtCuffRed:
		case EAnimatrixAction::ShirtCuffBlue:
		case EAnimatrixAction::ShirtCuffGreen:
		case EAnimatrixAction::ShirtCuffNavy:
		case EAnimatrixAction::ShirtCuffGold:
		case EAnimatrixAction::ShirtBodyDefault:
		case EAnimatrixAction::ShirtBodyWhite:
		case EAnimatrixAction::ShirtBodyBlack:
		case EAnimatrixAction::ShirtBodyRed:
		case EAnimatrixAction::ShirtBodyBlue:
		case EAnimatrixAction::ShirtBodyGreen:
		case EAnimatrixAction::ShirtBodyNavy:
		case EAnimatrixAction::ShirtBodyGold:
		case EAnimatrixAction::ShirtWeavePlain:
		case EAnimatrixAction::ShirtWeaveTwill:
		case EAnimatrixAction::ShirtWeaveHerringbone:
		case EAnimatrixAction::ShirtWeaveBasket:
		case EAnimatrixAction::ShirtCollarNone:
		case EAnimatrixAction::ShirtCollarCollar:
		case EAnimatrixAction::ShirtCollarLapel:
		case EAnimatrixAction::ShirtFrontClosed:
		case EAnimatrixAction::ShirtFrontOpen:
		case EAnimatrixAction::ShirtBoningNone:
		case EAnimatrixAction::ShirtBoningSeams:
		case EAnimatrixAction::ShirtBoningPrincess:
		case EAnimatrixAction::ShirtBoningHorizontal:
		case EAnimatrixAction::ShirtBoningChevron:
		case EAnimatrixAction::ShirtBoningDiamond:
		case EAnimatrixAction::ShirtTuckUntucked:
		case EAnimatrixAction::ShirtTuckTucked:
		case EAnimatrixAction::ShirtMesh10k:
		case EAnimatrixAction::ShirtMesh20k:
		case EAnimatrixAction::ShirtMesh40k:
		case EAnimatrixAction::ShirtMesh80k:
		case EAnimatrixAction::ShirtMesh160k:
		case EAnimatrixAction::ShirtMesh320k:
		case EAnimatrixAction::ShirtMesh640k:
		case EAnimatrixAction::TrouserLengthShorts:
		case EAnimatrixAction::TrouserLengthKnee:
		case EAnimatrixAction::TrouserLengthCapri:
		case EAnimatrixAction::TrouserLengthFull:
		case EAnimatrixAction::TrouserFitLoose:
		case EAnimatrixAction::TrouserFitRegular:
		case EAnimatrixAction::TrouserFitFitted:
		case EAnimatrixAction::TrouserColourNavy:
		case EAnimatrixAction::TrouserColourBlack:
		case EAnimatrixAction::TrouserColourGrey:
		case EAnimatrixAction::TrouserColourKhaki:
		case EAnimatrixAction::TrouserWeavePlain:
		case EAnimatrixAction::TrouserWeaveTwill:
		case EAnimatrixAction::TrouserWeaveHerringbone:
		case EAnimatrixAction::TrouserWeaveBasket:
		case EAnimatrixAction::TrouserBoningSeams:
		case EAnimatrixAction::TrouserBoningPockets:
		case EAnimatrixAction::ShirtPresetTee:
		case EAnimatrixAction::ShirtPresetCrop:
		case EAnimatrixAction::ShirtPresetLongSleeve:
		case EAnimatrixAction::ShirtPresetFitted:
		case EAnimatrixAction::ShirtPresetLoose:
		case EAnimatrixAction::FileMenu:
		case EAnimatrixAction::KeyFramesMenu:
		case EAnimatrixAction::ModeLocomotion:
		case EAnimatrixAction::ModeFace:
		case EAnimatrixAction::ModeWeapons:
		case EAnimatrixAction::ToggleWeaponVolumes:
		case EAnimatrixAction::ToggleWeaponShirt:
		case EAnimatrixAction::ToggleWeaponAI:
		case EAnimatrixAction::ToggleDummyMotion:
		case EAnimatrixAction::DummyModeNone:
		case EAnimatrixAction::DummyModeDummy:
		case EAnimatrixAction::DummyModeOpponent:
		case EAnimatrixAction::CombatModeSport:
		case EAnimatrixAction::CombatModeCombat:
		case EAnimatrixAction::ToggleKill:
		case EAnimatrixAction::ToggleWeaponKeyframes:
		case EAnimatrixAction::WeaponCameraFollow:
		case EAnimatrixAction::WeaponCameraFree:
		case EAnimatrixAction::ModeCloth:
		case EAnimatrixAction::ToggleClothWind:
		case EAnimatrixAction::ToggleClothDoll:
		case EAnimatrixAction::ToggleClothShirt:
		case EAnimatrixAction::ToggleClothWireframe:
		case EAnimatrixAction::ToggleClothShirtWind:
		case EAnimatrixAction::ModeShoeDesign:
		case EAnimatrixAction::ShoeLegOpaque:
		case EAnimatrixAction::ShoeLegTranslucent:
		case EAnimatrixAction::ShoeLegTranslucentWire:
		case EAnimatrixAction::ShoeLegWireframe:
		case EAnimatrixAction::ShoeLegHidden:
		case EAnimatrixAction::ToggleShoeBones:
		case EAnimatrixAction::ToggleShoeNormals:
		case EAnimatrixAction::ToggleShoeWinding:
		case EAnimatrixAction::ToggleShoeWireOverlay:
		case EAnimatrixAction::ModeShirtDesign:
		case EAnimatrixAction::ModeTrousersDesign:
		case EAnimatrixAction::ModeOutfitDesign:
		case EAnimatrixAction::ModeTightsDesign:
		case EAnimatrixAction::ModeBodywearDesign:
		case EAnimatrixAction::GarmentBodyOpaque:
		case EAnimatrixAction::GarmentBodyTranslucent:
		case EAnimatrixAction::GarmentBodyTranslucentWire:
		case EAnimatrixAction::GarmentBodyWireframe:
		case EAnimatrixAction::GarmentBodyHidden:
		case EAnimatrixAction::ToggleGarmentBones:
		case EAnimatrixAction::ToggleGarmentNormals:
		case EAnimatrixAction::ToggleGarmentWinding:
		case EAnimatrixAction::ToggleGarmentWireOverlay:
		case EAnimatrixAction::ToggleGarmentSeams:
		case EAnimatrixAction::ModeKeyFramePose:
		case EAnimatrixAction::ModeHairEditor:
		case EAnimatrixAction::ModeBraidEditor:
		case EAnimatrixAction::ModeAnalysis:
		case EAnimatrixAction::BraidPatternPlain:
		case EAnimatrixAction::BraidPatternRound4:
		case EAnimatrixAction::BraidPatternFishtail:
		case EAnimatrixAction::BraidPatternRope:
		case EAnimatrixAction::BraidApplyTexture:
		case EAnimatrixAction::BraidClearTexture:
		case EAnimatrixAction::CombatRecordToggle:
		case EAnimatrixAction::CombatRecordExpandToggle:
		case EAnimatrixAction::AnalysisPlayPause:
		case EAnimatrixAction::AnalysisToggleLoop:
		case EAnimatrixAction::PoseToggleRestrictToGroup:
		case EAnimatrixAction::PoseToggleBones:
		case EAnimatrixAction::PoseToggleSeeThrough:
		case EAnimatrixAction::HairToggleShow:
		case EAnimatrixAction::HairPreviewColour:
		case EAnimatrixAction::HairPreviewNormal:
		case EAnimatrixAction::HairPreviewGloss:
		case EAnimatrixAction::HairPreviewAO:
		case EAnimatrixAction::HairPreviewTangent:
		case EAnimatrixAction::HairCardAdd:
		case EAnimatrixAction::HairPartingNew:
			return true;
		default:
			return false;
		}
	}

	// The tab of a tab button, or -1 if the action is not one
	int32 TabOf(EAnimatrixAction action)
	{
		switch (action)
		{
		case EAnimatrixAction::TabStage: return (int32)EPanelTab::Stage;
		case EAnimatrixAction::TabWalk: return (int32)EPanelTab::Walk;
		case EAnimatrixAction::TabRun: return (int32)EPanelTab::Run;
		case EAnimatrixAction::TabBody: return (int32)EPanelTab::Body;
		case EAnimatrixAction::TabShirt: return (int32)EPanelTab::Shirt;
		default: return -1;
		}
	}

	bool IsOnShow(IGRPanel& panel)
	{
		return !panel.IsCollapsedOrAncestorCollasped();
	}

	bool IsInside(const GuiRect& rect, Vec2i p)
	{
		return p.x >= rect.left && p.x < rect.right && p.y >= rect.top && p.y < rect.bottom;
	}

	// A slider row: the slider, the setting or the tuning it drives, and how its value is shown
	struct SliderRow
	{
		IGRWidgetSlider* slider = nullptr;
		IGRWidgetDivision* row = nullptr;  // The whole row, name and value, over which the cursor makes a tuning active
		EWalkTuning tuning = EWalkTuning::None; // A tuning of the walk, else the setting
		bool isActive = false;     // The tuning is active, so its value cell is edged in amber
		bool showsBothUnits = false; // The value is a speed, shown in metres a second and miles an hour, rather than by the format
		EAnimatrixSetting setting = EAnimatrixSetting::TimeScale;
		int32 fighter = 0;         // 1 for a slider of the opposition's apparel
		double toSetting = 1.0;     // The setting is the slider's position times this
		cstr format = "%.2f";       // The value shown in the slider, of its position
		cstr name = "";             // Its name, the title of the hint box
		cstr hint = "";             // What it does, the text of the hint box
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

		if (row && row->isActive)
		{
			g.DrawRectEdge(rect, ACTIVE_SLIDER_EDGE, ACTIVE_SLIDER_EDGE);
		}

		if (row && row->fontId != GRFontId::NONE)
		{
			char text[48];
			if (row->showsBothUnits)
			{
				FormatSpeedBothUnits(text, s.position);
			}
			else
			{
				SafeFormat(text, row->format, s.position);
			}
			g.DrawText(row->fontId, rect, Centred(), { 0, 0 }, to_fstring(text), isHovered ? TEXT_COLOUR_HOVERED : TEXT_COLOUR);
		}
	}

		// The Windows colour dialog, which the host supplies to a colour picker so GR itself does not depend on any dialog
	struct Win32ColourDialog : IGRColourDialog
	{
		bool TryPickColour(IGRWidgetColourPicker& picker, RGBAb initialColour, RGBAb& chosenColour) override
		{
			RGBAb colour = initialColour;
			if (!OS::TryGetColourFromDialog(colour, GetCustodian(picker.Panel()).Owner()))
			{
				return false;
			}
			chosenColour = colour;
			return true;
		}
	};

class AnimatrixGui final : public IAnimatrixGui, public IEventCallback<ButtonEvent>, public IEventCallback<GRComboBoxEvent>, public IGRColourPickerEvents
	{
		Platform& platform;
		bool areToolIconsLoaded = false;
		IAnimatrixActions& actions;

		IGRWidgetMainFrame* frame = nullptr;
		IGRWidgetDivision* panel = nullptr;
		IGRWidgetText* titleText = nullptr;
		IGRWidgetText* statusTexts[STATUS_LINES] = { nullptr };
		HString statusLines[STATUS_LINES];
		IGRWidgetText* telemetryTexts[TELEMETRY_LINES] = { nullptr };
		HString telemetryLines[TELEMETRY_LINES];
		HString lastTitle;

		// The read only row at the foot of each tab of tunings: the speeds the settings allow, or the limits of the lean
		IGRWidgetText* summaryTexts[TAB_COUNT] = { nullptr };
		HString summaryLines[TAB_COUNT];

		IGRWidgetButton* buttons[MAX_BUTTONS] = { nullptr };
		EAnimatrixAction buttonActions[MAX_BUTTONS] = { EAnimatrixAction::None };
		int32 buttonFighters[MAX_BUTTONS] = { 0 }; // 1 for a button of the opposition's apparel
		int32 buttonCount = 0;

		// The drop-down combo boxes that replaced the rows of radio buttons, other than the tab buttons, and the action of each item
		enum { MAX_COMBOS = 192, MAX_COMBO_ITEMS = 12 };
		struct ComboRow
		{
			IGRWidgetComboBox* combo = nullptr;
			EAnimatrixAction actions[MAX_COMBO_ITEMS] = { EAnimatrixAction::None };
			int32 count = 0;
			int32 fighter = 0; // 1 for a combo box of the opposition's apparel
			bool halterDisabled = false; // The leotard's Sleeves combo while that fighter wears a halter neckline
		};
		ComboRow combos[MAX_COMBOS];
		int32 comboCount = 0;

		SliderRow sliders[MAX_SLIDERS];
		int32 sliderCount = 0;

		// The pages of the tabs, one on show at a time, between the rows that are always on show and the status
		IGRWidgetDivision* pages[TAB_COUNT] = { nullptr };
		int32 pageHeights[TAB_COUNT] = { 0 };
		int32 buildingPage = ALWAYS_ON_PAGE;
		IGRWidget* rowParent = nullptr;
		IGRWidgetDivision* lastRow = nullptr;        // The row AddRowDivision made last
		IGRWidgetDivision* locomotionRows[8] = { nullptr }; // The rows of the Locomotion mode above the pages: play, gait, the sliders and the tab strip. Hidden in the Face mode
		int32 locomotionRowCount = 0;
		EPanelTab selectedTab = EPanelTab::Stage;

		// The toolbar, its File menu, and the mode it shows
		IGRWidgetDivision* toolbar = nullptr;
		IGRWidgetDivision* fileMenu = nullptr;
		IGRWidgetDivision* keyFramesMenu = nullptr;
		EAnimatrixMode mode = EAnimatrixMode::Locomotion;
		IGRWidgetText* makeoverText = nullptr;      // The Face page
		IGRWidgetText* faceTexts[3] = { nullptr };
		HString faceLines[3];
		HString lastMakeover;

		// The Weapons page, and what the weapon stage last showed
		enum { WEAPON_LINES = 30 };
		IGRWidgetText* weaponTexts[WEAPON_LINES] = { nullptr };
		IGRWidgetDivision* opponentWeaponRow = nullptr; // Shown in the Opponent mode only
		IGRWidgetDivision* handPoseRow = nullptr;       // Key Frames: shown while the Left Hand or Right Hand group is selected
		IGRWidgetDivision* combatHairRows[2] = { nullptr, nullptr };
		IGRWidgetComboBox* combatHairCombo[2] = { nullptr, nullptr };
		IGRWidgetEditBox* morphNameEdit[2] = { nullptr, nullptr }; // The name a morph is saved under or loaded by, per fighter in the LHS Model morph section
		IGRWidgetComboBox* fighterMorphCombo[2] = { nullptr, nullptr }; // The saved morphs per fighter in the LHS Model morph section
		std::vector<HString> savedMorphNames;
		HString chosenMorphNames[2];
		IGRWidgetButton* killButton = nullptr;          // Kill, or Revive while she is dead
		bool isKillTitleRevive = false;
		HString weaponLines[WEAPON_LINES];
		WeaponTelemetry weaponShown = {};
		StageTelemetry combatApparel[2] = {}; // Clothing and armour of the main combatant and of the opposition
		IGRWidgetButton* recordButton = nullptr;
		IGRWidgetButton* snapshotButton = nullptr;
		IGRWidgetButton* recordExpandButton = nullptr;
		IGRWidgetDivision* recordBufferRow = nullptr;
		SliderRow* recordBufferSlider = nullptr;
		bool isRecordBufferExpanded = false;

		enum { ANALYSIS_LINES = 8 };
		IGRWidgetText* analysisTexts[ANALYSIS_LINES] = { nullptr };
		HString analysisLines[ANALYSIS_LINES];
		IGRWidgetComboBox* analysisLogCombo = nullptr;
		IGRWidgetButton* analysisPlayButton = nullptr;
		SliderRow* analysisScrubSlider = nullptr;
		SliderRow* analysisLoopStartSlider = nullptr;
		SliderRow* analysisLoopEndSlider = nullptr;
		int32 analysisSliderMaxFrame = 1;
		AnalysisTelemetry analysisShown = {};
		BraidEditorTelemetry braidShown = {};
		IGRWidgetText* braidGeomText = nullptr;
		HString braidGeomLine;
		IGRWidgetText* braidPerfText = nullptr;
		HString braidPerfLine;
		IGRWidgetText* braidFibreText = nullptr;
		HString braidFibreLine;
		IGRWidgetText* braidStatusText = nullptr;
		HString braidStatusLine;

		// The Cloth page, and what the cloth stage last showed
		enum { CLOTH_LINES = 9 };
		IGRWidgetText* clothTexts[CLOTH_LINES] = { nullptr };
		HString clothLines[CLOTH_LINES];
		ClothTelemetry clothShown = {};
		ShoeDesignTelemetry shoeDesignShown = {};
		enum { SHOE_DESIGN_LINES = 5 };
		enum { SHOE_PICK_LINES = 3 };   // The picked triangle: its index and foot, its layer and layer index, its winding and normal
		IGRWidgetText* shoeDesignTexts[SHOE_DESIGN_LINES] = { nullptr };
		HString shoeDesignLines[SHOE_DESIGN_LINES];
		IGRWidgetText* shoePickTexts[SHOE_PICK_LINES] = { nullptr };
		HString shoePickLines[SHOE_PICK_LINES];
		IGRWidgetText* shoeLayerTexts[(int32)Apparel::EShoeLayer::Count] = { nullptr };
		HString shoeLayerLines[(int32)Apparel::EShoeLayer::Count];
		IGRWidgetText* shoePaintText = nullptr;
		HString shoePaintLine;

		// The three Garment Design pages (Shirt, Trousers, Outfit)
		enum { GARMENT_STUDIO_COUNT = (int32)Apparel::EGarmentStudioKind::Count };
		enum { GARMENT_DESIGN_LINES = 5 };
		enum { GARMENT_PICK_LINES = 3 };
		GarmentDesignTelemetry garmentDesignShown[GARMENT_STUDIO_COUNT];
		IGRWidgetText* garmentDesignTexts[GARMENT_STUDIO_COUNT][GARMENT_DESIGN_LINES] = { { nullptr } };
		HString garmentDesignLines[GARMENT_STUDIO_COUNT][GARMENT_DESIGN_LINES];
		IGRWidgetText* garmentPickTexts[GARMENT_STUDIO_COUNT][GARMENT_PICK_LINES] = { { nullptr } };
		HString garmentPickLines[GARMENT_STUDIO_COUNT][GARMENT_PICK_LINES];
		IGRWidgetText* garmentLayerTexts[GARMENT_STUDIO_COUNT][(int32)Apparel::EGarmentLayer::Count] = { { nullptr } };
		HString garmentLayerLines[GARMENT_STUDIO_COUNT][(int32)Apparel::EGarmentLayer::Count];

		// The Key Frames pose editor page
		PoseStageTelemetry poseShown = {};
		IGRWidgetText* poseBoneText = nullptr;
		IGRWidgetText* poseLimitsText = nullptr;
		IGRWidgetText* poseSavedText = nullptr;
		IGRWidgetText* poseModifiedText = nullptr;
		IGRWidgetText* poseForwardText = nullptr;
		IGRWidgetEditBox* poseNameEdit = nullptr;
		SliderRow* posePitchRow = nullptr;
		SliderRow* poseYawRow = nullptr;
		SliderRow* poseRollRow = nullptr;
		double poseSliderMin[3] = { -45.0, -45.0, -45.0 };
		double poseSliderMax[3] = { 45.0, 45.0, 45.0 };
		HString poseBoneLine;
		HString poseLimitsLine;
		HString poseSavedLine;
		HString poseModifiedLine;
		HString poseForwardLine;
		HString lastPoseName;

		// The mouse: where it is, and the tuning whose slider the left button went down on, which stays active until it comes up
		Vec2i cursor{ -1, -1 };
		bool hasCursor = false;
		int32 draggedSlider = -1;

		// The floating hint box, the GR widget IGRWidgetFloatingHint, a child of the screen sized client area. It is drawn last, so over the panel and whatever else GR draws, and is only shown beside the panel,
		// off the slider it describes, so the mouse is never over it
		IGRWidgetFloatingHint* hint = nullptr;
		HintBoxInfo hintInfo = {};

		Vec2i screenSpan{ 0, 0 };

		// The clothing panel, docked to the left under the toolbar, shared by every mode except Hair Editor
		IGRWidgetDivision* clothingPanel = nullptr;
		IGRWidget* clothingContent = nullptr;   // The client area of the clothing panel's viewport, which scrolls the panel vertically
		IGRWidgetViewport* clothingViewport = nullptr;
		// The Hair Card panel, docked in the same left-hand slot in Hair Editor mode (Partings and Styles tabs)
		IGRWidgetDivision* hairCardPanel = nullptr;
		IGRWidgetDivision* hairStripPreviewBox = nullptr;
		// The Braid Textures panel, docked in the left-hand slot when editing a bun or ponytail (Buns tab)
		IGRWidgetDivision* hairBraidPanel = nullptr;
		IGRWidgetDivision* hairBraidPreviewBox = nullptr;
		struct HairPreviewPanelRenderer : IGRPanelRenderer
		{
			AnimatrixGui& owner;
			IHairPreviewRenderer* callback = nullptr;

			explicit HairPreviewPanelRenderer(AnimatrixGui& _owner) : owner(_owner) {}

			void PreRender(IGRPanel& targetPanel, const GuiRect& clipRect, IGRRenderContext& g) override
			{
				UNUSED(targetPanel);
				UNUSED(clipRect);
				UNUSED(g);
			}

			void PostRender(IGRPanel& targetPanel, const GuiRect& clipRect, IGRRenderContext& g) override
			{
				auto* rc = owner.platform.graphics.GR_Custodian.CurrentRenderContext();
				if (!callback || !rc) return;

				GuiRect clip = clipRect;
				GuiRect area = targetPanel.AbsRect();
				GuiRect screen = g.ScreenDimensions();
				clip.left = max(clip.left, max(area.left, screen.left));
				clip.top = max(clip.top, max(area.top, screen.top));
				clip.right = min(clip.right, min(area.right, screen.right));
				clip.bottom = min(clip.bottom, min(area.bottom, screen.bottom));
				if (!clip.IsNormalized()) return;

				// Draw what the panels queued before this point, then the preview clipped to its own targetPanel
				rc->FlushLayer();
				rc->SetNormalBitmapRendering();
				rc->SetScissorRect(clip);

				struct Restore
				{
					Graphics::IGuiRenderContext& rc;
					~Restore()
					{
						rc.FlushLayer();
						rc.ClearScissorRect();
						rc.SetNormalBitmapRendering();
					}
				} restore{ *rc };
				if (owner.hairBraidPreviewBox && &targetPanel == &owner.hairBraidPreviewBox->Panel())
				{
					callback->RenderHairBraidPreview(*rc);
				}
				else
				{
					callback->RenderHairPreview(*rc);
				}
			}

			bool IsReplacementForWidgetRendering(IGRPanel& targetPanel) const override
			{
				UNUSED(targetPanel);
				return false;
			}
		};
		HairPreviewPanelRenderer hairPreviewPanelRenderer{ *this };

		void SetHairPreviewRenderer(IHairPreviewRenderer* renderer) override
		{
			hairPreviewPanelRenderer.callback = renderer;
			if (hairStripPreviewBox)
			{
				hairStripPreviewBox->Panel().SetPanelRenderer(renderer ? &hairPreviewPanelRenderer : nullptr);
			}
			if (hairBraidPreviewBox)
			{
				hairBraidPreviewBox->Panel().SetPanelRenderer(renderer ? &hairPreviewPanelRenderer : nullptr);
			}
		}
		IGRWidgetText* hairPartingDebugText[HairPartingDebug::LINE_COUNT] = {};
		IGRWidgetText* hairPartingSideStateText[2] = { nullptr, nullptr };
		IGRWidgetButton* partingGenerateButton[2] = { nullptr, nullptr };
		HString hairPartingDebugShown[HairPartingDebug::LINE_COUNT];
		HairCardTelemetry hairShown;
		IGRWidgetText* hairCardSummaryText = nullptr;
		IGRWidgetComboBox* hairPartingCombo = nullptr;
		int32 shownPartingCount = -1;
		uint32 shownPartingIds[HairCardTelemetry::MAX_PARTING_NAMES] = {};
		bool shownPartingMirrored[HairCardTelemetry::MAX_PARTING_NAMES] = {};
		bool shownPartingHidden[HairCardTelemetry::MAX_PARTING_NAMES] = {};
		int32 activeHairSubTab = 0; // 0 = Partings, 1 = Buns, 2 = Styles
		static constexpr int32 MAX_HAIR_TAB_ROWS = 48;
		IGRWidgetDivision* hairSubTabRows[3][MAX_HAIR_TAB_ROWS] = {};
		int32 hairSubTabRowCount[3] = { 0, 0, 0 };
		IGRWidgetComboBox* hairBunCombo = nullptr;
		int32 shownBunCount = -1;
		uint32 shownBunIds[HairCardTelemetry::MAX_BUN_NAMES] = {};
		IGRWidgetText* hairBunStateText = nullptr;
		IGRWidgetText* hairBraidSourceText = nullptr;
		IGRWidgetText* hairBraidLegendText = nullptr;
		IGRWidgetComboBox* hairBunSpecCombo = nullptr;
		IGRWidgetEditBox* hairBunSpecNameEdit = nullptr;
		IGRWidgetComboBox* hairStyleCombo = nullptr;
		IGRWidgetEditBox* hairStyleNameEdit = nullptr;
		IGRWidgetText* hairStyleStateText = nullptr;
		enum { MAX_TROUSER_ROWS = 20, MAX_CLOTH_ONLY_ROWS = 4, MAX_HEEL_SLOPE_ROWS = 8, MAX_WELLINGTON_ROWS = 16, MAX_SWIMSUIT_ROWS = 24, MAX_MESH_TOP_ROWS = 20, MAX_UNDERBUST_MESH_ROWS = 8, MAX_LEOTARD_ROWS = 20, MAX_MESH_BODYSUIT_PARAM_ROWS = 12 };
		IGRWidgetDivision* trouserRows[MAX_TROUSER_ROWS] = { nullptr }; // The trousers, on show in every mode
		int32 trouserRowCount = 0;
		int32 trouserRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* clothOnlyRows[MAX_CLOTH_ONLY_ROWS] = { nullptr }; // Shown in the Cloth mode only: the shirt wind
		int32 clothOnlyRowCount = 0;
		int32 clothOnlyRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* heelSlopeRows[MAX_HEEL_SLOPE_ROWS] = { nullptr }; // Shown for Heeled-Shoe only
		int32 heelSlopeRowCount = 0;
		int32 heelSlopeRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* wellingtonRows[MAX_WELLINGTON_ROWS] = { nullptr }; // Shown for Wellington only
		int32 wellingtonRowCount = 0;
		int32 wellingtonRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* swimsuitRows[MAX_SWIMSUIT_ROWS] = { nullptr }; // Shown for VCutSwimsuit only
		int32 swimsuitRowCount = 0;
		int32 swimsuitRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* meshTopRows[MAX_MESH_TOP_ROWS] = { nullptr }; // Shown when VCutSwimsuit mesh top is active
		int32 meshTopRowCount = 0;
		int32 meshTopRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* underbustMeshRows[MAX_UNDERBUST_MESH_ROWS] = { nullptr }; // Shown when VCutSwimsuit underbust turtleneck mesh top is active
		int32 underbustMeshRowCount = 0;
		int32 underbustMeshRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* leotardRows[MAX_LEOTARD_ROWS] = { nullptr }; // Shown for Leotard only
		IGRWidgetDivision* meshBodysuitParamRows[MAX_MESH_BODYSUIT_PARAM_ROWS] = { nullptr }; // Colour, sheerness and gloss of the mesh bodysuit: shown for Leotard with the mesh bodysuit on
		int32 meshBodysuitParamRowCount = 0;
		int32 meshBodysuitParamRowsFighter[96] = { 0 };
		int32 leotardRowCount = 0;
		IGRWidgetDivision* halterButtonRows[4] = { nullptr }; // Kept for layout compatibility
		int32 halterButtonRowsFighter[4] = { 0 };
		int32 halterButtonRowCount = 0;
		IGRWidgetDivision* zipperRows[16] = { nullptr }; // Shown when the leotard centre-back closure resolves to Zip
		int32 zipperRowsFighter[16] = { 0 };
		int32 zipperRowCount = 0;
		int32 leotardRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		enum { MAX_HEADWEAR_ROWS = 24 };
		IGRWidgetDivision* hwCommonRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwCommonRowCount = 0;
		int32 hwCommonRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwHatRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwHatRowCount = 0;
		int32 hwHatRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwTopHatRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwTopHatRowCount = 0;
		int32 hwTopHatRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwHelmRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwHelmRowCount = 0;
		int32 hwHelmRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwArmetRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwArmetRowCount = 0;
		int32 hwArmetRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwBascinetRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwBascinetRowCount = 0;
		int32 hwBascinetRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwBonnetRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwBonnetRowCount = 0;
		int32 hwBonnetRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidgetDivision* hwFabricAppearanceRows[MAX_HEADWEAR_ROWS] = { nullptr };
		int32 hwFabricAppearanceRowCount = 0;
		int32 hwFabricAppearanceRowsFighter[96] = { 0 }; // Which fighter each of those rows belongs to
		IGRWidget* sectionContainer = nullptr; // Parent body for nested collapsible panels (Clothing / Armour)
		IGRWidget* fighterContainer = nullptr; // Body of the fighter group (Main combatant / Opposition) being built, which holds its Clothing and Armour groups
		int32 buildingApparelFighter = 0;      // 0 the shared doll and the main combatant, 1 the opposition, while its apparel groups are built
		int32 mainFighterSection = -1;         // The Main combatant group
		int32 oppositionSection = -1;          // The Opposition group, shown in the Opponent mode only
		IGRPanel* mainFighterHeaderRow = nullptr;
		IGRPanel* oppositionHeaderRow = nullptr;
		static constexpr cstr OPPONENT_APPAREL_META = "OpponentApparel"; // stringData of the buttons and combo boxes of the opposition's apparel
		static constexpr int32 OPPONENT_COLOUR_OFFSET = 32; // Colour picker slots of the opposition's apparel: slot OPPONENT_COLOUR_OFFSET + part
		static constexpr int32 MESH_BODYSUIT_COLOUR_PART = 28; // Colour picker slot of the leotard mesh bodysuit (60 for the opposition)
		static constexpr int32 BUTTON_COLOUR_PART = 29; // Colour picker slot of the garment buttons (61 for the opposition)
		bool isBuildingClothing = false;

		// Which garment each row of the clothing panel belongs to, so a design screen can lock the rows of the other garments
		enum class EClothingGroup { None, Shirt, Trousers, Tights, Bodywear, Shoes };
		struct ClothingRow
		{
			IGRWidgetDivision* row = nullptr;
			EClothingGroup group = EClothingGroup::None;
			int32 leotardSleevesCombo = -1; // Index in combos of this row's leotard Sleeves combo, or -1
		};
		enum { MAX_CLOTHING_ROWS = 600 };
		ClothingRow clothingRows[MAX_CLOTHING_ROWS];
		int32 clothingRowCount = 0;
		EClothingGroup buildingClothingGroup = EClothingGroup::None; // The garment of the rows being built now
		bool clothingPressBlocked = false; // The left button went down on a locked row, so the rest of that press is swallowed too
		bool clothingPressFree = false;    // The left button went down elsewhere, so its drag, such as a slider drag, is not swallowed when it passes over a locked row

		struct ClothingSection
		{
			cstr caption = nullptr;
			IGRWidgetButton* headerButton = nullptr;
			IGRWidgetDivision* body = nullptr;
			EClothingGroup group = EClothingGroup::None;
			bool isExpanded = false;
		};
		enum { MAX_CLOTHING_SECTIONS = 64 }; // The Clothing and Armour groups are built twice, for the main combatant and for the opposition
		ClothingSection clothingSections[MAX_CLOTHING_SECTIONS];
		int32 clothingSectionCount = 0;
		int32 fxSectionIndex = -1;          // The FX section of the left panel, shown only in the combat mode
		IGRPanel* fxHeaderRow = nullptr;    // The header row of that section

		enum { CLOTHING_COLOUR_COUNT = 64 }; // 0..27 the shared doll and the main combatant, 32..56 the opposition's copies of 0..24 // 0..18 clothing, 19 headwear, 20 headwear trim, 21 armour metal, 22 armour straps, 23 shield face, 24 mail, 25 hair root, 26 hair tip, 27 hair variation
		// The Profiling section of the left apparel panel: total solve, then each clothing item, then its sub-steps
		enum { MAX_APPAREL_PROFILE_ROWS = 256 };
		struct ApparelProfileRow
		{
			Apparel::EApparelProfileSlot slot = Apparel::EApparelProfileSlot::Count; // Count for the total solve row
			bool isLastBuild = false;   // Generation rows show the last build, the others the smoothed time a frame
		};
		ApparelProfileRow apparelProfileRows[MAX_APPAREL_PROFILE_ROWS];
		IGRWidgetText* apparelProfileTexts[MAX_APPAREL_PROFILE_ROWS] = { nullptr };
		HString apparelProfileLines[MAX_APPAREL_PROFILE_ROWS];
		int32 apparelProfileRowCount = 0;

		void AddApparelProfileRow(cstr name, Apparel::EApparelProfileSlot slot, bool isLastBuild)
		{
			auto& text = AddReadOnly(name);
			if (apparelProfileRowCount < MAX_APPAREL_PROFILE_ROWS)
			{
				apparelProfileRows[apparelProfileRowCount] = ApparelProfileRow{ slot, isLastBuild };
				apparelProfileTexts[apparelProfileRowCount] = &text;
				apparelProfileRowCount++;
			}
		}

		IGRWidgetText* tightsPaintText = nullptr;
		HString tightsPaintLine;
		IGRWidgetText* bodywearPaintText = nullptr;
		HString bodywearPaintLine;
		IGRWidgetColourPicker* colourPickers[CLOTHING_COLOUR_COUNT] = { nullptr };
		RGBAb shownColours[CLOTHING_COLOUR_COUNT];
		bool hasShownColour[CLOTHING_COLOUR_COUNT] = { false };
		Win32ColourDialog colourDialog;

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
			SetButtonColour(p, EGRSchemeColourSurface::BUTTON_EDGE_TOP_LEFT, BUTTON_EDGE_TOP_LEFT, BUTTON_EDGE_TOP_LEFT_HOVERED, BUTTON_EDGE_TOP_LEFT_PRESSED, BUTTON_EDGE_TOP_LEFT_PRESSED_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::BUTTON_EDGE_BOTTOM_RIGHT, BUTTON_EDGE_BOTTOM_RIGHT, BUTTON_EDGE_BOTTOM_RIGHT_HOVERED, BUTTON_EDGE_BOTTOM_RIGHT_PRESSED, BUTTON_EDGE_BOTTOM_RIGHT_PRESSED_HOVERED);
			SetColour(p, EGRSchemeColourSurface::BUTTON_SHADOW, TRANSPARENT_COLOUR);
			SetColour(p, EGRSchemeColourSurface::SCROLLER_BAR_BACKGROUND, SCROLLER_TRACK_COLOUR, SCROLLER_TRACK_COLOUR_HOVERED);
			SetColour(p, EGRSchemeColourSurface::SCROLLER_BAR_TOP_LEFT, SCROLLER_TRACK_EDGE_TL, SCROLLER_TRACK_EDGE_TL_HOVERED);
			SetColour(p, EGRSchemeColourSurface::SCROLLER_BAR_BOTTOM_RIGHT, SCROLLER_TRACK_EDGE_BR, SCROLLER_TRACK_EDGE_BR_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::SCROLLER_SLIDER_BACKGROUND, SCROLLER_THUMB_COLOUR, SCROLLER_THUMB_COLOUR_HOVERED, SCROLLER_THUMB_COLOUR_PRESSED, SCROLLER_THUMB_COLOUR_PRESSED_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::SCROLLER_SLIDER_TOP_LEFT, SCROLLER_THUMB_EDGE_TL, SCROLLER_THUMB_EDGE_TL_HOVERED, SCROLLER_THUMB_EDGE_TL_HOVERED, SCROLLER_THUMB_EDGE_TL_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::SCROLLER_SLIDER_BOTTOM_RIGHT, SCROLLER_THUMB_EDGE_BR, SCROLLER_THUMB_EDGE_BR_HOVERED, SCROLLER_THUMB_EDGE_BR_HOVERED, SCROLLER_THUMB_EDGE_BR_HOVERED);
			SetButtonColour(p, EGRSchemeColourSurface::SCROLLER_BUTTON_BACKGROUND, SCROLLER_BTN_COLOUR, SCROLLER_BTN_COLOUR_HOVERED, SCROLLER_BTN_COLOUR_PRESSED, SCROLLER_BTN_COLOUR_PRESSED);
			SetColour(p, EGRSchemeColourSurface::SCROLLER_BUTTON_TOP_LEFT, SCROLLER_BTN_EDGE_TL, SCROLLER_THUMB_EDGE_TL_HOVERED);
			SetColour(p, EGRSchemeColourSurface::SCROLLER_BUTTON_BOTTOM_RIGHT, SCROLLER_BTN_EDGE_BR, SCROLLER_BTN_EDGE_BR);
			SetColour(p, EGRSchemeColourSurface::SCROLLER_TRIANGLE_NORMAL, SCROLLER_ARROW_COLOUR, SCROLLER_ARROW_COLOUR_HOVERED);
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

		// A row of the panel, or of the page of the tab being built, whose height it adds to
		IGRWidgetDivision& AddRowDivision(int32 height)
		{
			auto& row = CreateDivision(rowParent ? *rowParent : isBuildingClothing ? (clothingContent ? *clothingContent : clothingPanel->Widget()) : panel->Widget());
			lastRow = &row;
			if (isBuildingClothing && clothingRowCount < MAX_CLOTHING_ROWS)
			{
				clothingRows[clothingRowCount].row = &row;
				clothingRows[clothingRowCount].group = buildingClothingGroup;
				clothingRows[clothingRowCount].leotardSleevesCombo = -1;
				clothingRowCount++;
			}
			row.Panel().SetExpandToParentHorizontally().SetConstantHeight(height).SetLayoutDirection(ELayoutDirection::LeftToRight);
			MakeBackgroundTransparent(row.Panel());
			if (buildingPage != ALWAYS_ON_PAGE)
			{
				pageHeights[buildingPage] += height;
			}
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

		void DropCollapsedColourFocus()
		{
			int64 focus = platform.graphics.GR.GetFocusId();
			if (focus < 0) return;
			for (int32 i = 0; i < CLOTHING_COLOUR_COUNT; i++)
			{
				if (!colourPickers[i] || !colourPickers[i]->Panel().IsCollapsedOrAncestorCollasped()) continue;
				for (int32 c = 0; c < 4; c++)
				{
					auto* editor = colourPickers[i]->ChannelEditor(c);
					if (editor && editor->Panel().Id() == focus)
					{
						platform.graphics.GR.SetFocus(-1);
						return;
					}
				}
			}
		}

		// The Opposition group of the left panel shows in the combat mode with an opponent only
		void ApplyFighterGroupVisibility()
		{
			if (oppositionSection < 0 || oppositionSection >= clothingSectionCount) return;
			auto& sec = clothingSections[oppositionSection];
			bool show = mode == EAnimatrixMode::Weapons && weaponShown.dummyMode == ESparringMode::Opponent;
			if (oppositionHeaderRow) oppositionHeaderRow->SetCollapsed(!show);
			if (sec.body) sec.body->Panel().SetCollapsed(!show || !sec.isExpanded);
		}

		void ApplyFxSectionVisibility()
		{
			if (fxSectionIndex < 0 || fxSectionIndex >= clothingSectionCount) return;
			auto& sec = clothingSections[fxSectionIndex];
			bool show = mode == EAnimatrixMode::Weapons;
			if (fxHeaderRow) fxHeaderRow->SetCollapsed(!show);
			if (sec.body) sec.body->Panel().SetCollapsed(!show || !sec.isExpanded);
		}

		void SetClothingSectionExpanded(int32 index, bool isExpanded)
		{
			if (index < 0 || index >= clothingSectionCount) return;
			auto& sec = clothingSections[index];
			sec.isExpanded = isExpanded;
			if (sec.body)
			{
				sec.body->Panel().SetCollapsed(!isExpanded);
			}
			if (sec.headerButton && sec.caption)
			{
				char title[128] = { 0 };
				SafeFormat(title, "%s %s", isExpanded ? "[-]" : "[+]", sec.caption);
				sec.headerButton->SetTitle(title);
			}
			if (index == fxSectionIndex) ApplyFxSectionVisibility();
			if (index == oppositionSection) ApplyFighterGroupVisibility();
			if (!isExpanded)
			{
				if (draggedSlider >= 0 && sliders[draggedSlider].row && !IsOnShow(sliders[draggedSlider].row->Panel()))
				{
					draggedSlider = -1;
				}
				DropCollapsedColourFocus();
				UpdateHint();
			}
		}

		void ToggleClothingSection(int32 index)
		{
			if (index < 0 || index >= clothingSectionCount) return;
			SetClothingSectionExpanded(index, !clothingSections[index].isExpanded);
		}

		void EndClothingSection()
		{
			rowParent = sectionContainer;
		}

		void EndClothingGroup()
		{
			sectionContainer = nullptr;
			rowParent = fighterContainer;
		}

		// A collapsible fighter group of the left panel, Main combatant or Opposition, whose body holds that fighter's Clothing and Armour groups
		void BeginFighterGroup(cstr caption, bool startExpanded, int32 fighter)
		{
			EndClothingGroup();
			fighterContainer = nullptr;
			rowParent = nullptr;
			auto& headerRow = AddRowDivision(HEADER_HEIGHT + 4);
			SetColour(headerRow.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
			auto& headerBtn = CreateButton(headerRow.Widget());
			headerBtn.SetFontId(boldFontId, false);
			headerBtn.SetAlignment(LeftAndVCentred(), { TEXT_INDENT, 0 });
			headerBtn.Subscribe(*this);
			headerBtn.Panel().Remove(EGRPanelFlags::AcceptsFocus);
			headerBtn.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();

			auto& body = CreateDivision(clothingContent ? *clothingContent : clothingPanel->Widget());
			body.Panel().SetExpandToParentHorizontally().SetFitChildrenVertically().SetLayoutDirection(ELayoutDirection::TopToBottom);
			MakeBackgroundTransparent(body.Panel());

			fighterContainer = &body.Widget();
			rowParent = fighterContainer;

			if (clothingSectionCount < MAX_CLOTHING_SECTIONS)
			{
				int32 idx = clothingSectionCount++;
				clothingSections[idx] = ClothingSection{ caption, &headerBtn, &body, EClothingGroup::None, false };
				headerBtn.SetMetaData(GRControlMetaData{ idx, CLOTHING_SECTION_META }, true);
				SetClothingSectionExpanded(idx, startExpanded);
				if (fighter == 0)
				{
					mainFighterSection = idx;
					mainFighterHeaderRow = headerRow.Panel().Id() ? &headerRow.Panel() : &headerRow.Panel();
				}
				else
				{
					oppositionSection = idx;
					oppositionHeaderRow = &headerRow.Panel();
				}
			}
		}

		void EndFighterGroup()
		{
			EndClothingGroup();
			fighterContainer = nullptr;
			rowParent = nullptr;
		}

		// A top-level collapsible panel (Clothing or Armour) that holds nested collapsible category panels underneath it
		void BeginClothingGroup(cstr caption, bool startExpanded)
		{
			EndClothingGroup();
			EClothingGroup savedGroup = buildingClothingGroup;
			buildingClothingGroup = EClothingGroup::None;
			auto& headerRow = AddRowDivision(HEADER_HEIGHT + 2);
			SetColour(headerRow.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
			auto& headerBtn = CreateButton(headerRow.Widget());
			headerBtn.SetFontId(boldFontId, false);
			headerBtn.SetAlignment(LeftAndVCentred(), { fighterContainer ? TEXT_INDENT + 12 : TEXT_INDENT, 0 });
			headerBtn.Subscribe(*this);
			headerBtn.Panel().Remove(EGRPanelFlags::AcceptsFocus);
			headerBtn.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();

			auto& body = CreateDivision(fighterContainer ? *fighterContainer : clothingContent ? *clothingContent : clothingPanel->Widget());
			body.Panel().SetExpandToParentHorizontally().SetFitChildrenVertically().SetLayoutDirection(ELayoutDirection::TopToBottom);
			MakeBackgroundTransparent(body.Panel());

			buildingClothingGroup = savedGroup;
			sectionContainer = &body.Widget();
			rowParent = sectionContainer;

			if (clothingSectionCount < MAX_CLOTHING_SECTIONS)
			{
				int32 idx = clothingSectionCount++;
				clothingSections[idx] = ClothingSection{ caption, &headerBtn, &body, EClothingGroup::None, false };
				headerBtn.SetMetaData(GRControlMetaData{ idx, CLOTHING_SECTION_META }, true);
				SetClothingSectionExpanded(idx, startExpanded);
			}
		}

		// A collapsible section of the left clothing panel: a clickable [+]/[-] header row followed by a body division that collapses to zero height
		void BeginClothingSection(cstr caption, bool startExpanded)
		{
			EndClothingSection();
			EClothingGroup savedGroup = buildingClothingGroup;
			buildingClothingGroup = EClothingGroup::None;
			// The header and the body are siblings: inside Clothing or Armour, directly inside the fighter (Model morph), or at the top level (FX)
			IGRWidget* sectionParent = sectionContainer ? sectionContainer : fighterContainer ? fighterContainer : clothingContent ? clothingContent : &clothingPanel->Widget();
			rowParent = sectionParent;
			auto& headerRow = AddRowDivision(HEADER_HEIGHT);
			SetColour(headerRow.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
			auto& headerBtn = CreateButton(headerRow.Widget());
			headerBtn.SetFontId(boldFontId, false);
			int32 sectionIndent = sectionContainer ? TEXT_INDENT + 24 : fighterContainer ? TEXT_INDENT + 12 : TEXT_INDENT;
			headerBtn.SetAlignment(LeftAndVCentred(), { sectionIndent, 0 });
			headerBtn.Subscribe(*this);
			headerBtn.Panel().Remove(EGRPanelFlags::AcceptsFocus);
			headerBtn.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();

			auto& body = CreateDivision(*sectionParent);
			body.Panel().SetExpandToParentHorizontally().SetFitChildrenVertically().SetLayoutDirection(ELayoutDirection::TopToBottom);
			MakeBackgroundTransparent(body.Panel());

			buildingClothingGroup = savedGroup;
			rowParent = &body.Widget();

			if (clothingSectionCount < MAX_CLOTHING_SECTIONS)
			{
				int32 idx = clothingSectionCount++;
				clothingSections[idx] = ClothingSection{ caption, &headerBtn, &body, savedGroup, false };
				headerBtn.SetMetaData(GRControlMetaData{ idx, CLOTHING_SECTION_META }, true);
				SetClothingSectionExpanded(idx, startExpanded);
			}
		}

		// A row of a name cell, tinted by its kind, and the value cell, which it returns. The row itself is given too, if asked for
		IGRWidgetDivision& AddRow(cstr name, ERowKind kind, IGRWidgetDivision** rowOut = nullptr)
		{
			auto& row = AddRowDivision(ROW_HEIGHT);
			if (rowOut) *rowOut = &row;

			auto& nameCell = CreateDivision(row.Widget());
			nameCell.Panel().SetConstantWidth(LABEL_WIDTH).SetExpandToParentVertically();
			nameCell.Panel().SetClipChildren(true);
			MakeBackgroundTransparent(nameCell.Panel());
			SetColour(nameCell.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, NameTint(kind));
			AddText(nameCell.Widget(), name, fontId, TEXT_INDENT);

			auto& valueCell = CreateDivision(row.Widget());
			valueCell.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetLayoutDirection(ELayoutDirection::LeftToRight);
			valueCell.Panel().SetChildPadding(BUTTON_GAP);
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
			button.SetMetaData(GRControlMetaData{ (int64)spec.action, buildingApparelFighter == 1 ? OPPONENT_APPAREL_META : nullptr }, true);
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
				buttonFighters[buttonCount] = buildingApparelFighter;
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

		// A row whose choices are a drop-down combo box, in place of a row of radio buttons. Each item carries the action its radio button had
		template<int32 N> void AddComboRow(cstr name, const ButtonSpec (&specs)[N])
		{
			static_assert(N <= MAX_COMBO_ITEMS, "Too many items for a combo box row");
			auto& valueCell = AddRow(name, ERowKind::Choice);
			auto& combo = CreateComboBox(valueCell.Widget());
			combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			combo.SetFont(fontId);
			combo.Subscribe(*this);
			if (comboCount < MAX_COMBOS)
			{
				auto& row = combos[comboCount++];
				row.combo = &combo;
				row.count = N;
				for (int32 i = 0; i < N; i++)
				{
					row.actions[i] = specs[i].action;
				row.fighter = buildingApparelFighter;
					combo.AddItem(specs[i].title, (int64)specs[i].action);
				}
			}
		}

		// A row of the clothing panel: a name, the colour picker of a part, and optionally a button such as Match
		void AddColourRow(cstr name, int32 part, cstr buttonTitle, EAnimatrixAction buttonAction)
		{
			if (buildingApparelFighter == 1 && ((part >= 0 && part <= 24) || part == MESH_BODYSUIT_COLOUR_PART || part == BUTTON_COLOUR_PART)) part += OPPONENT_COLOUR_OFFSET;
			auto& valueCell = AddRow(name, ERowKind::Choice);
			auto& picker = CreateColourPicker(valueCell.Widget(), fontId);
			picker.Panel().SetExpandToParentVertically();
			picker.SetColourDialog(&colourDialog).SetEventHandler(this);
			colourPickers[part] = &picker;
			if (buttonTitle)
			{
				AddButton(valueCell.Widget(), ButtonSpec{ buttonTitle, buttonAction }, 64);
			}
		}

		int32 ColourPartOf(IGRWidgetColourPicker& picker) const
		{
			for (int32 i = 0; i < CLOTHING_COLOUR_COUNT; i++)
			{
				if (colourPickers[i] == &picker) return i;
			}
			return -1;
		}

		void OnColourChanged(IGRWidgetColourPicker& picker, RGBAb colour, EGRValueChange change) override
		{
			UNUSED(change);
			int32 part = ColourPartOf(picker);
			if (part < 0) return;
			int32 slot = part;
			int32 fighter = 0;
			if (part >= OPPONENT_COLOUR_OFFSET && (part <= OPPONENT_COLOUR_OFFSET + 24 || part == OPPONENT_COLOUR_OFFSET + MESH_BODYSUIT_COLOUR_PART || part == OPPONENT_COLOUR_OFFSET + BUTTON_COLOUR_PART))
			{
				fighter = 1;
				part -= OPPONENT_COLOUR_OFFSET;
			}
			if (!IsGroupAllowed(mode, GroupOfColourPart(part)))
			{
				// A locked picker of another garment on a design screen: put its colour back
				if (hasShownColour[slot]) picker.SetColour(shownColours[slot], false);
				return;
			}
			shownColours[slot] = colour;
			hasShownColour[slot] = true;
			int32 mappedPart = (part == 8 || part == 11 || part == 14) ? 6 : (part == 17 || part == 18) ? 10 : (part == 15 || part == 16) ? 9 : (part == 12 || part == 13) ? 8 : (part == 9 || part == 10) ? 7 : part == 6 ? 4 : part == 7 ? 5 : part;
			actions.SetApparelEditFighter(fighter);
			actions.SetClothingColour(mappedPart, colour);
			actions.SetApparelEditFighter(0);
		}

		// True while a channel box of a colour picker has the keyboard focus, so the shortcuts do not take its digits
		bool IsEditingColour() const override
		{
			int64 focus = platform.graphics.GR.GetFocusId();
			if (focus < 0) return false;
			for (int32 i = 0; i < CLOTHING_COLOUR_COUNT; i++)
			{
				if (!colourPickers[i]) continue;
				for (int32 c = 0; c < 4; c++)
				{
					auto* editor = colourPickers[i]->ChannelEditor(c);
					if (editor && editor->Panel().Id() == focus) return true;
				}
			}
			return false;
		}

		bool IsEditingText() const override
		{
			int64 focus = platform.graphics.GR.GetFocusId();
			if (focus < 0) return false;
			if (poseNameEdit && poseNameEdit->Panel().Id() == focus) return true;
			if (hairStyleNameEdit && hairStyleNameEdit->Panel().Id() == focus) return true;
			if (hairBunSpecNameEdit && hairBunSpecNameEdit->Panel().Id() == focus) return true;
			if (morphNameEdit[0] && morphNameEdit[0]->Panel().Id() == focus) return true;
			if (morphNameEdit[1] && morphNameEdit[1]->Panel().Id() == focus) return true;
			return false;
		}

		void GetMorphNameText(int32 fighterIndex, OUT char* buffer, int32 capacity) const override
		{
			if (!buffer || capacity <= 0) return;
			buffer[0] = 0;
			int32 f = fighterIndex == 1 ? 1 : 0;
			if (morphNameEdit[f]) morphNameEdit[f]->GetTextAndLength(buffer, capacity);
		}

		void SetSavedMorphNames(const cstr* names, int32 count, cstr chosenMain, cstr chosenOpponent) override
		{
			savedMorphNames.clear();
			for (int32 i = 0; names && i < count; i++) savedMorphNames.push_back(names[i] ? names[i] : "");
			chosenMorphNames[0] = chosenMain ? chosenMain : "";
			chosenMorphNames[1] = chosenOpponent ? chosenOpponent : "";
			FillMorphCombos();
		}

		// (Current) changes nothing, (None) is the unmorphed body, then each saved morph
		void FillMorphCombos()
		{
			for (int32 c = 0; c < 2; c++)
			{
				if (!fighterMorphCombo[c]) continue;
				cstr chosen = chosenMorphNames[c].c_str();
				fighterMorphCombo[c]->ClearItems();
				fighterMorphCombo[c]->AddItem("(Current)", -1);
				fighterMorphCombo[c]->AddItem("(None)", -2);
				int32 selection = 0;
				for (int32 i = 0; i < (int32)savedMorphNames.size(); i++)
				{
					fighterMorphCombo[c]->AddItem(savedMorphNames[(size_t)i].c_str(), i);
					if (chosen[0] && EqI(savedMorphNames[(size_t)i].c_str(), chosen)) selection = i + 2;
				}
				fighterMorphCombo[c]->SetSelection(selection);
			}
		}

		void GetHairStyleNameText(OUT char* buffer, int32 capacity) const override
		{
			if (!buffer || capacity <= 0) return;
			buffer[0] = 0;
			if (hairStyleNameEdit) hairStyleNameEdit->GetTextAndLength(buffer, capacity);
		}

		void GetHairBunSpecNameText(OUT char* buffer, int32 capacity) const override
		{
			if (!buffer || capacity <= 0) return;
			buffer[0] = 0;
			if (hairBunSpecNameEdit) hairBunSpecNameEdit->GetTextAndLength(buffer, capacity);
		}

		void SetSavedHairStyleNames(const cstr* names, int32 count, cstr mainSelected, cstr oppSelected) override
		{
			auto fillCombo = [&](IGRWidgetComboBox* combo, cstr firstLabel, cstr selectedName)
			{
				if (!combo) return;
				combo->ClearItems();
				combo->AddItem(firstLabel, -1);
				int32 selIdx = 0;
				for (int32 i = 0; i < count; i++)
				{
					combo->AddItem(names[i], i);
					if (selectedName && *selectedName && EqI(names[i], selectedName)) selIdx = i + 1;
				}
				combo->SetSelection(selIdx);
			};
			fillCombo(hairStyleCombo, "(none)", hairShown.loadedStyleName.c_str());
			fillCombo(combatHairCombo[0], "(original)", mainSelected);
			fillCombo(combatHairCombo[1], "(original)", oppSelected);
		}

		void SetSavedBunSpecNames(const cstr* names, int32 count) override
		{
			if (!hairBunSpecCombo) return;
			hairBunSpecCombo->ClearItems();
			hairBunSpecCombo->AddItem("(none)", -1);
			for (int32 i = 0; i < count; i++)
			{
				hairBunSpecCombo->AddItem(names[i], i);
			}
			hairBunSpecCombo->SetSelection(count > 0 ? 1 : 0);
		}

		void ApplyHairSubTabVisibility()
		{
			for (int32 t = 0; t < 3; t++)
			{
				bool hide = (t != activeHairSubTab);
				for (int32 i = 0; i < hairSubTabRowCount[t]; i++)
				{
					if (hairSubTabRows[t][i]) hairSubTabRows[t][i]->Panel().SetCollapsed(hide);
				}
			}
			const bool inHair = (mode == EAnimatrixMode::HairEditor);
			const bool inBraid = (mode == EAnimatrixMode::BraidEditor);
			const bool showBraidPanel = inHair && activeHairSubTab == 1;
			if (hairCardPanel) hairCardPanel->Panel().SetCollapsed(!(inHair || inBraid) || showBraidPanel);
			if (hairBraidPanel) hairBraidPanel->Panel().SetCollapsed(!showBraidPanel);
		}

		void GetPoseNameText(OUT char* buffer, int32 capacity) const override
		{
			if (!buffer || capacity <= 0) return;
			buffer[0] = 0;
			if (poseNameEdit)
			{
				poseNameEdit->GetTextAndLength(buffer, capacity);
			}
		}

		static RGBAb PresetColour(EGarmentColour colour, RGBAb fallback)
		{
			switch (colour)
			{
				case EGarmentColour::White: return RGBAb(244, 244, 246, 255);
				case EGarmentColour::Black: return RGBAb(34, 34, 40, 255);
				case EGarmentColour::Red:   return RGBAb(196, 44, 44, 255);
				case EGarmentColour::Blue:  return RGBAb(52, 112, 212, 255);
				case EGarmentColour::Green: return RGBAb(46, 148, 76, 255);
				case EGarmentColour::Navy:  return RGBAb(34, 52, 108, 255);
				case EGarmentColour::Gold:  return RGBAb(218, 174, 48, 255);
				default: return fallback;
			}
		}

		static bool SameRGB(RGBAb a, RGBAb b)
		{
			return a.red == b.red && a.green == b.green && a.blue == b.blue;
		}

		void ShowColour(int32 part, RGBAb colour)
		{
			if (!colourPickers[part]) return;
			if (hasShownColour[part] && SameRGB(shownColours[part], colour)) return;
			shownColours[part] = colour;
			hasShownColour[part] = true;
			colourPickers[part]->SetColour(RGBAb(colour.red, colour.green, colour.blue, 255), false);
		}

		// Shows the colours the clothing has now, unless the user is typing into a picker
		void UpdateColourPickers(const StageTelemetry& t)
		{
			if (IsEditingColour()) return;
			ShowApparelColours(ApparelTelemetry(0, t), 0);
			ShowApparelColours(ApparelTelemetry(1, t), OPPONENT_COLOUR_OFFSET);
		}

		void ShowApparelColours(const StageTelemetry& t, int32 offset)
		{
			const ShirtSettings& sh = t.shirt;
			RGBAb wool(128, 125, 121, 255);
			RGBAb body = sh.useCustomBodyColour ? sh.customBodyColour : PresetColour(sh.bodyColour, wool);
			RGBAb sleeve = sh.useCustomSleeveColour ? sh.customSleeveColour : sh.sleeveColour == EGarmentColour::MatchBodice ? body : PresetColour(sh.sleeveColour, body);
			RGBAb cuff = sh.useCustomCuffColour ? sh.customCuffColour : sh.cuffColour == EGarmentColour::MatchBodice ? sleeve : PresetColour(sh.cuffColour, body);
			const TrousersSettings& tr = t.trousers;
			RGBAb trousers = tr.useCustomColour ? tr.customColour : PresetColour(tr.colour, RGBAb(58, 64, 84, 255));
			ShowColour(0 + offset, body);
			ShowColour(1 + offset, sleeve);
			ShowColour(2 + offset, cuff);
			ShowColour(3 + offset, trousers);
			ShowColour(4 + offset, t.soles.colour);
			ShowColour(5 + offset, t.soles.upperColour);
			ShowColour(6 + offset, t.soles.colour);
			ShowColour(7 + offset, t.soles.upperColour);
			const TightsSettings& tg = t.tights;
			RGBAb tightsCol = tg.useCustomColour ? tg.customColour : PresetColour(tg.colour, RGBAb(26, 26, 30, 255));
			ShowColour(8 + offset, shoeDesignShown.paintColour);
			ShowColour(9 + offset, tightsCol);
			ShowColour(10 + offset, tightsCol);
			ShowColour(11 + offset, garmentDesignShown[(int32)Apparel::EGarmentStudioKind::Tights].paintColour);
			const BodywearSettings& bw = t.bodywear;
			RGBAb bwCol = bw.useCustomColour ? bw.customColour : PresetColour(bw.colour, RGBAb(26, 26, 30, 255));
			ShowColour(12 + offset, bwCol);
			ShowColour(13 + offset, bwCol);
			ShowColour(14 + offset, garmentDesignShown[(int32)Apparel::EGarmentStudioKind::Bodywear].paintColour);
			ShowColour(15 + offset, bw.meshTopColour);
			ShowColour(16 + offset, bw.meshTopColour);
			ShowColour(17 + offset, bw.meshCollarColour);
			ShowColour(18 + offset, bw.meshCollarColour);
			ShowColour(MESH_BODYSUIT_COLOUR_PART + offset, bw.meshBodysuitColour);
			ShowColour(19 + offset, t.armour.headwear.colour);
			ShowColour(20 + offset, t.armour.headwear.trimColour);
			ShowColour(21 + offset, t.armour.metalColour);
			ShowColour(22 + offset, t.armour.strapColour);
			ShowColour(23 + offset, t.armour.shieldFaceColour);
			ShowColour(24 + offset, t.armour.mailColour);
		}

		SliderRow* AddSliderRow(cstr name, double minValue, double maxValue, double quantum, double toSetting, cstr format)
		{
			IGRWidgetDivision* rowDivision = nullptr;
			auto& valueCell = AddRow(name, ERowKind::Scalar, &rowDivision);
			if (sliderCount >= MAX_SLIDERS)
			{
				Throw(0, "Animatrix: no room for the slider %s. Raise MAX_SLIDERS", name);
			}

			auto& row = sliders[sliderCount++];
			row.row = rowDivision;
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
			return &row;
		}

		void AddSlider(cstr name, EAnimatrixSetting setting, double minValue, double maxValue, double quantum, double toSetting, cstr format)
		{
			auto* row = AddSliderRow(name, minValue, maxValue, quantum, toSetting, format);
			if (row)
			{
				row->setting = setting;
				row->fighter = buildingApparelFighter;
				row->name = name;
				row->hint = GetSettingHint(setting);
			}
		}

		void AddTuningSlider(EWalkTuning tuning)
		{
			auto& spec = GetWalkTuning(tuning);
			auto* row = AddSliderRow(spec.label, spec.minValue, spec.maxValue, spec.quantum, 1.0, spec.format);
			if (row)
			{
				row->tuning = tuning;
				row->name = spec.label;
				row->hint = spec.hint;
			}
		}

		IGRWidgetText& AddReadOnly(cstr name)
		{
			auto& valueCell = AddRow(name, ERowKind::ReadOnly);
			return AddText(valueCell.Widget(), "", fontId, TEXT_INDENT);
		}

		// Starts the page of the tab: its rows go into it, and add to its height
		void BeginPage(EPanelTab tab)
		{
			auto& page = CreateDivision(panel->Widget());
			page.Panel().SetExpandToParentHorizontally().SetLayoutDirection(ELayoutDirection::TopToBottom);
			MakeBackgroundTransparent(page.Panel());
			pages[(int32)tab] = &page;
			pageHeights[(int32)tab] = 0;
			buildingPage = (int32)tab;
			rowParent = &page.Widget();
		}

		void EndPage()
		{
			buildingPage = ALWAYS_ON_PAGE;
			rowParent = nullptr;
		}

		// The sliders of the tunings of the tab, in the order of EWalkTuning, a summary row, and the buttons to reset the walk to the preset's and to save it
		void AddTuningPage(EPanelTab tab, cstr caption, cstr summaryName)
		{
			BeginPage(tab);
			AddHeader(caption);
			for (int32 i = 0; i < (int32)EWalkTuning::Count; i++)
			{
				if (GetWalkTuning((EWalkTuning)i).tab == tab)
				{
					AddTuningSlider((EWalkTuning)i);
				}
			}
			summaryTexts[(int32)tab] = &AddReadOnly(summaryName);
			AddButtonRow("Walk settings", ERowKind::Choice, { ButtonSpec{ "Reset to preset", EAnimatrixAction::ResetWalk }, ButtonSpec{ "Save", EAnimatrixAction::SaveConfig } });
			EndPage();
		}

		// The custodian of the GR only draws sprites that were loaded beforehand, which the mhost scripts do, but Animatrix has none, so it loads its tool icons itself
		void LoadToolIcons()
		{
			if (areToolIconsLoaded) return;
			auto& sprites = platform.graphics.spriteBuilder;
			sprites.AddSprite(to_fstring(LOCOMOTION_ICON));
			sprites.AddSprite(to_fstring(FACE_ICON));
			sprites.AddSprite(to_fstring(SWORD_ICON));
			sprites.AddSprite(to_fstring(FLAG_ICON));
			sprites.AddSprite(to_fstring(SHOE_ICON));
			sprites.AddSprite(to_fstring(SHIRT_ICON));
			sprites.AddSprite(to_fstring(TROUSERS_ICON));
			sprites.AddSprite(to_fstring(OUTFIT_ICON));
			sprites.AddSprite(to_fstring(KEYFRAME_ICON));
			sprites.AddSprite(to_fstring(BARBER_ICON));
			sprites.AddSprite(to_fstring(BRAID_ICON));
			sprites.AddSprite(to_fstring(CAMERA_ICON));
			sprites.AddSprite(to_fstring(ANALYSIS_ICON));
			sprites.LoadAllSprites();
			areToolIconsLoaded = true;
		}

		void Build() override
		{
			LoadToolIcons();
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

			// The Locomotion mode, whatever its tab, so the gait, the slow motion and the see through body are at hand while the sliders of the walk are tried. Hidden in the Face mode
			AddButtonRow("Play", ERowKind::Toggle, { ButtonSpec{ "Pause", EAnimatrixAction::PauseResume }, ButtonSpec{ "Step .", EAnimatrixAction::SingleStep }, ButtonSpec{ "Bones B", EAnimatrixAction::ToggleBones }, ButtonSpec{ "Capture", EAnimatrixAction::CapturePoseToKeyFrames } });
			locomotionRows[locomotionRowCount++] = lastRow;
			AddComboRow("Gait", { ButtonSpec{ "Idle", EAnimatrixAction::SpeedIdle }, ButtonSpec{ "Walk", EAnimatrixAction::SpeedWalk }, ButtonSpec{ "Jog", EAnimatrixAction::SpeedJog }, ButtonSpec{ "Run", EAnimatrixAction::SpeedRun }, ButtonSpec{ "Sprint", EAnimatrixAction::SpeedSprint } });
			locomotionRows[locomotionRowCount++] = lastRow;
			AddSlider("Speed", EAnimatrixSetting::Speed, 0.0, 6.0, 0.1, 1.0, "%.1f m/s");
			locomotionRows[locomotionRowCount++] = lastRow;
			if (sliderCount > 0) sliders[sliderCount - 1].showsBothUnits = true; // Metres a second and miles an hour
			AddSlider("Time scale", EAnimatrixSetting::TimeScale, 0.05, 2.0, 0.05, 1.0, "x%.2f");
			locomotionRows[locomotionRowCount++] = lastRow;
			AddSlider("Transparency", EAnimatrixSetting::BodyTransparency, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			locomotionRows[locomotionRowCount++] = lastRow;

			// The tab strip, as the HV editor's: the tab on show is pressed
			{
				auto& strip = AddRowDivision(TAB_STRIP_HEIGHT);
				SetColour(strip.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
				constexpr int32 W_STAGE = 60;
				constexpr int32 W_WALK = 56;
				constexpr int32 W_RUN = 56;
				constexpr int32 W_BODY = 60;
				AddButton(strip.Widget(), ButtonSpec{ "Stage", EAnimatrixAction::TabStage }, W_STAGE);
				AddButton(strip.Widget(), ButtonSpec{ "Walk", EAnimatrixAction::TabWalk }, W_WALK);
				AddButton(strip.Widget(), ButtonSpec{ "Run", EAnimatrixAction::TabRun }, W_RUN);
				AddButton(strip.Widget(), ButtonSpec{ "Body", EAnimatrixAction::TabBody }, W_BODY);
				strip.Panel().SetChildPadding(BUTTON_GAP);
				AddButton(strip.Widget(), ButtonSpec{ "Hide", EAnimatrixAction::TogglePanel }, PANEL_WIDTH - 2 * PANEL_PADDING - (W_STAGE + W_WALK + W_RUN + W_BODY) - 3 * BUTTON_GAP - 2);
				locomotionRows[locomotionRowCount++] = lastRow;
			}

			BeginPage(EPanelTab::Stage);
			AddHeader("Preset");
			AddButtonRow("Preset", ERowKind::Choice, { ButtonSpec{ "< Prev", EAnimatrixAction::PresetPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::PresetNext }, ButtonSpec{ "Reload", EAnimatrixAction::ReloadConfig }, ButtonSpec{ "Save", EAnimatrixAction::SaveConfig } });

			AddHeader("Playback");
			AddComboRow("Time presets", { ButtonSpec{ "0.1x", EAnimatrixAction::TimeScale_0_1 }, ButtonSpec{ "0.25x", EAnimatrixAction::TimeScale_0_25 }, ButtonSpec{ "0.5x", EAnimatrixAction::TimeScale_0_5 }, ButtonSpec{ "1x", EAnimatrixAction::TimeScale_1 } });
			AddButtonRow("Walk", ERowKind::Choice, { ButtonSpec{ "Restart", EAnimatrixAction::RestartWalk }, ButtonSpec{ "Turn", EAnimatrixAction::TurnAround }, ButtonSpec{ "Steps", EAnimatrixAction::ToggleSteps } });

			AddHeader("Telemetry");
			cstr telemetryNames[TELEMETRY_LINES] = { "Speed", "Time", "Steps", "Left foot", "Right foot", "Pelvis", "View", "Skeleton", "Height", "Weight" };
			for (int32 i = 0; i < TELEMETRY_LINES; i++)
			{
				telemetryTexts[i] = &AddReadOnly(telemetryNames[i]);
			}
			EndPage();

			AddTuningPage(EPanelTab::Walk, "Walk: hover a slider, see its bones", "Fastest walk");
			AddTuningPage(EPanelTab::Run, "Run and sprint: over the Run above speed", "Fastest run");
			AddTuningPage(EPanelTab::Body, "Torso and arms", "Most lean");
			BuildFacePage();
			BuildWeaponsPage();
			BuildClothPage();
			BuildShoeDesignPage();
			BuildGarmentDesignPage(EPanelTab::ShirtDesign, Apparel::EGarmentStudioKind::Shirt);
			BuildGarmentDesignPage(EPanelTab::TrousersDesign, Apparel::EGarmentStudioKind::Trousers);
			BuildGarmentDesignPage(EPanelTab::OutfitDesign, Apparel::EGarmentStudioKind::Outfit);
			BuildGarmentDesignPage(EPanelTab::TightsDesign, Apparel::EGarmentStudioKind::Tights);
			BuildGarmentDesignPage(EPanelTab::BodywearDesign, Apparel::EGarmentStudioKind::Bodywear);
			BuildKeyFramePosePage();
			BuildHairEditorPage();
			BuildBraidEditorPage();
			BuildAnalysisPage();

			// Every page is as tall as the tallest, so the status below them stays put as the tabs change
			int32 pageHeight = 0;
			for (int32 i = 0; i < TAB_COUNT; i++) pageHeight = max(pageHeight, pageHeights[i]);
			for (int32 i = 0; i < TAB_COUNT; i++)
			{
				if (pages[i]) pages[i]->Panel().SetConstantHeight(pageHeight);
			}
			SelectTab(EPanelTab::Stage);

			AddHeader("Status");
			for (int32 i = 0; i < STATUS_LINES; i++)
			{
				auto& row = AddRowDivision(ROW_HEIGHT - 4);
				statusTexts[i] = &AddText(row.Widget(), "", fontId, TEXT_INDENT);
			}

			BuildHintBox();
			BuildClothingPanel();
			BuildHairCardPanel();
			BuildHairBraidPanel();
			BuildToolbar();

			platform.graphics.GR.SetVisible(true);
		}

		// The clothing panel on the left: the shirt and the trousers of every mode, which were on the Shirt page, the Weapons page and the Cloth page of the right hand panel
		// The Clothing and Armour groups of the left panel, for one fighter: 0 the shared doll and the main combatant, 1 the opposition
		void BuildApparelGroups(int32 fighter)
		{
			buildingApparelFighter = fighter;
				BeginClothingGroup("Clothing", false);
				buildingClothingGroup = EClothingGroup::Shirt;
				BeginClothingSection("Shirt: live tailored fit", false);
				AddButtonRow("Shirt", ERowKind::Toggle, { ButtonSpec{ "Shirt", EAnimatrixAction::ToggleStageShirt }, ButtonSpec{ "Skin links L", EAnimatrixAction::CycleStageSkinLinks }, ButtonSpec{ "Reset", EAnimatrixAction::ResetStageShirt } });
				AddButtonRow("Diag", ERowKind::Toggle, { ButtonSpec{ "Diag G", EAnimatrixAction::ToggleShirtDiag }, ButtonSpec{ "Dump shirt F9", EAnimatrixAction::DumpShirtSnapshot } });
				AddButtonRow("Wind", ERowKind::Toggle, { ButtonSpec{ "Shirt wind", EAnimatrixAction::ToggleClothShirtWind } });
				if (clothOnlyRowCount < MAX_CLOTH_ONLY_ROWS) clothOnlyRows[clothOnlyRowCount++] = lastRow;
				if (clothOnlyRowCount > 0 && clothOnlyRowCount <= 96) clothOnlyRowsFighter[clothOnlyRowCount - 1] = buildingApparelFighter;
				AddButtonRow("Presets", ERowKind::Choice, { ButtonSpec{ "Tee", EAnimatrixAction::ShirtPresetTee }, ButtonSpec{ "Crop", EAnimatrixAction::ShirtPresetCrop }, ButtonSpec{ "Long slv", EAnimatrixAction::ShirtPresetLongSleeve }, ButtonSpec{ "Fitted", EAnimatrixAction::ShirtPresetFitted }, ButtonSpec{ "Loose", EAnimatrixAction::ShirtPresetLoose } });

				AddComboRow("Weave", { ButtonSpec{ "Plain", EAnimatrixAction::ShirtWeavePlain }, ButtonSpec{ "Twill", EAnimatrixAction::ShirtWeaveTwill }, ButtonSpec{ "Herring", EAnimatrixAction::ShirtWeaveHerringbone }, ButtonSpec{ "Basket", EAnimatrixAction::ShirtWeaveBasket } });
				AddComboRow("Collar", { ButtonSpec{ "None", EAnimatrixAction::ShirtCollarNone }, ButtonSpec{ "Collar", EAnimatrixAction::ShirtCollarCollar }, ButtonSpec{ "Lapel", EAnimatrixAction::ShirtCollarLapel } });
				AddComboRow("Front", { ButtonSpec{ "Closed", EAnimatrixAction::ShirtFrontClosed }, ButtonSpec{ "Open", EAnimatrixAction::ShirtFrontOpen } });
				AddComboRow("Boning", { ButtonSpec{ "None", EAnimatrixAction::ShirtBoningNone }, ButtonSpec{ "Seams", EAnimatrixAction::ShirtBoningSeams }, ButtonSpec{ "Princess", EAnimatrixAction::ShirtBoningPrincess }, ButtonSpec{ "Horiz", EAnimatrixAction::ShirtBoningHorizontal }, ButtonSpec{ "Chev", EAnimatrixAction::ShirtBoningChevron }, ButtonSpec{ "Diam", EAnimatrixAction::ShirtBoningDiamond } });
				AddSlider("Boning stiff", EAnimatrixSetting::ShirtBoningStiffness, 0.0, 1.0, 0.05, 1.0, "%.2f");
				AddSlider("Seam depth", EAnimatrixSetting::ShirtSeamDepth, 0.0, 6.0, 0.25, 0.001, "%.1f mm");
				AddComboRow("Tuck", { ButtonSpec{ "Untucked", EAnimatrixAction::ShirtTuckUntucked }, ButtonSpec{ "Tucked", EAnimatrixAction::ShirtTuckTucked } });
				AddComboRow("Mesh pts", { ButtonSpec{ "10k", EAnimatrixAction::ShirtMesh10k }, ButtonSpec{ "20k", EAnimatrixAction::ShirtMesh20k }, ButtonSpec{ "40k", EAnimatrixAction::ShirtMesh40k }, ButtonSpec{ "80k", EAnimatrixAction::ShirtMesh80k } });
				AddComboRow("Dense", { ButtonSpec{ "160k", EAnimatrixAction::ShirtMesh160k }, ButtonSpec{ "320k", EAnimatrixAction::ShirtMesh320k }, ButtonSpec{ "640k", EAnimatrixAction::ShirtMesh640k } });

				BeginClothingSection("Colours", false);
				AddColourRow("Body", 0, nullptr, EAnimatrixAction::None);
				AddColourRow("Sleeves", 1, "Match", EAnimatrixAction::ShirtSleeveMatch);
				AddColourRow("Cuffs", 2, "Match", EAnimatrixAction::ShirtCuffMatch);

				BeginClothingSection("Cut and taper", false);
				AddSlider("Narrowness", EAnimatrixSetting::ShirtNarrowness, -100.0, 100.0, 5.0, 0.01, "%+.0f%%");
				AddSlider("Shirt length", EAnimatrixSetting::ShirtLength, -0.12, 1.00, 0.01, 1.0, "%+.2f m");
				AddSlider("Sleeve length", EAnimatrixSetting::ShirtSleeveLength, 0.20, 1.95, 0.05, 1.0, "%.2f");
				AddSlider("Upper arm", EAnimatrixSetting::ShirtUpperArmTaper, -100.0, 100.0, 5.0, 0.01, "%+.0f%%");
				AddSlider("Wrist taper", EAnimatrixSetting::ShirtWristTaper, -100.0, 100.0, 5.0, 0.01, "%+.0f%%");
				AddSlider("Cuff height", EAnimatrixSetting::ShirtCuffHeight, 0.0, 0.12, 0.005, 1.0, "%.3f m");
				AddSlider("Shirt gloss", EAnimatrixSetting::ShirtGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");

				buildingClothingGroup = EClothingGroup::None;
				BeginClothingSection("Buttons", false);
				AddComboRow("Sleeve-end buttons", {
					ButtonSpec{ "Off", EAnimatrixAction::ButtonsSleeveOff },
					ButtonSpec{ "On", EAnimatrixAction::ButtonsSleeveOn }
				});
				AddComboRow("Front buttons", {
					ButtonSpec{ "Off", EAnimatrixAction::ButtonsShirtOff },
					ButtonSpec{ "On", EAnimatrixAction::ButtonsShirtOn }
				});
				AddComboRow("Collar buttons", {
					ButtonSpec{ "Off", EAnimatrixAction::ButtonsCollarOff },
					ButtonSpec{ "On", EAnimatrixAction::ButtonsCollarOn }
				});
				AddColourRow("Button colour", 29, nullptr, EAnimatrixAction::None);
				AddSlider("Button size", EAnimatrixSetting::ButtonSize, 4.0, 30.0, 1.0, 1.0, "%.0f mm");
				AddSlider("Button spacing", EAnimatrixSetting::ButtonSpacing, 6.0, 80.0, 1.0, 1.0, "%.0f mm");
				AddSlider("Button shadow", EAnimatrixSetting::ButtonShadow, 0.0, 100.0, 1.0, 0.01, "%.0f%%");

				buildingClothingGroup = EClothingGroup::Trousers;
				BeginClothingSection("Trousers", false);
				AddButtonRow("Trousers", ERowKind::Toggle, { ButtonSpec{ "Trousers", EAnimatrixAction::ToggleStageTrousers }, ButtonSpec{ "Tr. links", EAnimatrixAction::CycleTrouserSkinLinks } });
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;
				AddComboRow("Length", { ButtonSpec{ "Shorts", EAnimatrixAction::TrouserLengthShorts }, ButtonSpec{ "Knee", EAnimatrixAction::TrouserLengthKnee }, ButtonSpec{ "Capri", EAnimatrixAction::TrouserLengthCapri }, ButtonSpec{ "Full", EAnimatrixAction::TrouserLengthFull } });
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;
				AddComboRow("Fit", { ButtonSpec{ "Loose", EAnimatrixAction::TrouserFitLoose }, ButtonSpec{ "Regular", EAnimatrixAction::TrouserFitRegular }, ButtonSpec{ "Fitted", EAnimatrixAction::TrouserFitFitted } });
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;
				AddColourRow("Colour", 3, nullptr, EAnimatrixAction::None);
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;
				AddComboRow("Tr. weave", { ButtonSpec{ "Plain", EAnimatrixAction::TrouserWeavePlain }, ButtonSpec{ "Twill", EAnimatrixAction::TrouserWeaveTwill }, ButtonSpec{ "Herring", EAnimatrixAction::TrouserWeaveHerringbone }, ButtonSpec{ "Basket", EAnimatrixAction::TrouserWeaveBasket } });
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;
				AddButtonRow("Boning", ERowKind::Toggle, { ButtonSpec{ "Seams", EAnimatrixAction::TrouserBoningSeams }, ButtonSpec{ "Pockets", EAnimatrixAction::TrouserBoningPockets } });
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;
				AddSlider("Trouser gloss", EAnimatrixSetting::TrouserGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
				trouserRows[trouserRowCount++] = lastRow;
				if (trouserRowCount > 0 && trouserRowCount <= 96) trouserRowsFighter[trouserRowCount - 1] = buildingApparelFighter;

				buildingClothingGroup = EClothingGroup::Tights;
				BeginClothingSection("Tights", false);
				AddButtonRow("Tights", ERowKind::Toggle, { ButtonSpec{ "Tights", EAnimatrixAction::ToggleStageTights } });
				AddTightsGenerationControls(9);

				buildingClothingGroup = EClothingGroup::Bodywear;
				BeginClothingSection("Bodywear", false);
				AddButtonRow("Bodywear", ERowKind::Toggle, { ButtonSpec{ "Bodywear", EAnimatrixAction::ToggleStageBodywear } });
				AddBodywearGenerationControls(12, 15, 17);
				AddComboRow("Closure", {
					ButtonSpec{ "Auto", EAnimatrixAction::BodywearClosureAuto },
					ButtonSpec{ "Buttons", EAnimatrixAction::BodywearClosureButtons },
					ButtonSpec{ "Zip", EAnimatrixAction::BodywearClosureZip },
					ButtonSpec{ "None", EAnimatrixAction::BodywearClosureNone }
				});
				if (leotardRowCount < MAX_LEOTARD_ROWS) leotardRows[leotardRowCount++] = lastRow;
				if (leotardRowCount > 0 && leotardRowCount <= 96) leotardRowsFighter[leotardRowCount - 1] = buildingApparelFighter;
				AddComboRow("Zip metal", {
					ButtonSpec{ "Brass", EAnimatrixAction::ZipperMetalBrass },
					ButtonSpec{ "Nickel", EAnimatrixAction::ZipperMetalNickel },
					ButtonSpec{ "Gunmetal", EAnimatrixAction::ZipperMetalGunmetal }
				});
				if (zipperRowCount < 16) { zipperRows[zipperRowCount] = lastRow; zipperRowsFighter[zipperRowCount] = buildingApparelFighter; zipperRowCount++; }
				AddSlider("Zip length", EAnimatrixSetting::ZipperLength, 60.0, 450.0, 5.0, 1.0, "%.0f mm");
				if (zipperRowCount < 16) { zipperRows[zipperRowCount] = lastRow; zipperRowsFighter[zipperRowCount] = buildingApparelFighter; zipperRowCount++; }
				AddSlider("Pull position", EAnimatrixSetting::ZipperPullPosition, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
				if (zipperRowCount < 16) { zipperRows[zipperRowCount] = lastRow; zipperRowsFighter[zipperRowCount] = buildingApparelFighter; zipperRowCount++; }
				AddSlider("Zip tooth size", EAnimatrixSetting::ZipperToothSize, 2.0, 8.0, 0.5, 1.0, "%.1f mm");
				if (zipperRowCount < 16) { zipperRows[zipperRowCount] = lastRow; zipperRowsFighter[zipperRowCount] = buildingApparelFighter; zipperRowCount++; }

				buildingClothingGroup = EClothingGroup::Shoes;
				BeginClothingSection("Footwear", false);
				AddComboRow("Footwear", {
					ButtonSpec{ "None", EAnimatrixAction::FootwearNone },
					ButtonSpec{ "Soles only", EAnimatrixAction::FootwearSolesOnly },
					ButtonSpec{ "Shoe", EAnimatrixAction::FootwearShoe },
					ButtonSpec{ "Open-toe", EAnimatrixAction::FootwearOpenToe },
					ButtonSpec{ "Sandal", EAnimatrixAction::FootwearSandal },
					ButtonSpec{ "Boot", EAnimatrixAction::FootwearBoot },
					ButtonSpec{ "Wellington", EAnimatrixAction::FootwearWellington },
					ButtonSpec{ "Heeled-Shoe", EAnimatrixAction::FootwearHeeledShoe }
				});
				AddShoeGenerationControls(4, 5, false);

				// Profiling and Generation are of the apparel system as a whole, so they sit under the main combatant only
				if (fighter == 0)
				{
				buildingClothingGroup = EClothingGroup::None;
				BeginClothingSection("Profiling", false);
				{
					using S = Apparel::EApparelProfileSlot;
					AddApparelProfileRow("Total solve", S::Count, false);
					AddApparelProfileRow("Dresser", S::Dresser, false);
					AddApparelProfileRow("  Make garments", S::DresserMakeGarments, false);
					AddApparelProfileRow("  Shirt/trouser layer", S::DresserLayer, false);
					AddApparelProfileRow("  Soles and lift", S::DresserSoles, false);
					AddApparelProfileRow("  Body cover", S::DresserBodyCover, false);
					AddApparelProfileRow("Shirt", S::Shirt, false);
					AddApparelProfileRow("  Pose and skin", S::ShirtPose, false);
					AddApparelProfileRow("  Tessellation upload", S::ShirtUpload, false);
					AddApparelProfileRow("  Placement", S::ShirtPlacement, false);
					AddApparelProfileRow("  Generate (last)", S::ShirtGenerate, true);
					AddApparelProfileRow("    Shape build", S::ShirtBuildShape, true);
					AddApparelProfileRow("    Mesh build", S::ShirtBuildMesh, true);
					AddApparelProfileRow("Live shirt", S::LiveShirt, false);
					AddApparelProfileRow("  Physics", S::LiveShirtSimulate, false);
					AddApparelProfileRow("  Normals and upload", S::LiveShirtMesh, false);
					AddApparelProfileRow("  Generate (last)", S::LiveShirtGenerate, true);
					AddApparelProfileRow("    Shape build", S::LiveShirtBuildShape, true);
					AddApparelProfileRow("    Mesh build", S::LiveShirtBuildMesh, true);
					AddApparelProfileRow("Trousers", S::Trousers, false);
					AddApparelProfileRow("  Advance and pose", S::TrousersAdvance, false);
					AddApparelProfileRow("  Mesh upload", S::TrousersUpload, false);
					AddApparelProfileRow("  Placement", S::TrousersPlacement, false);
					AddApparelProfileRow("  Generate (last)", S::TrousersGenerate, true);
					AddApparelProfileRow("    Shape build", S::TrousersBuildShape, true);
					AddApparelProfileRow("    Mesh build", S::TrousersBuildMesh, true);
					AddApparelProfileRow("Footwear", S::Footwear, false);
					AddApparelProfileRow("  Pose and skin", S::FootwearPose, false);
					AddApparelProfileRow("  Mesh upload", S::FootwearUpload, false);
					AddApparelProfileRow("  Placement", S::FootwearPlacement, false);
					AddApparelProfileRow("  Generate (last)", S::FootwearGenerate, true);
					AddApparelProfileRow("    Shape build", S::FootwearBuildShape, true);
					AddApparelProfileRow("    Mesh build", S::FootwearBuildMesh, true);
					AddApparelProfileRow("Tights", S::Tights, false);
					AddApparelProfileRow("  Generate (last)", S::TightsGenerate, true);
					AddApparelProfileRow("    Shape build", S::TightsBuildShape, true);
					AddApparelProfileRow("    Mesh build", S::TightsBuildMesh, true);
					AddApparelProfileRow("Bodywear", S::Bodywear, false);
					AddApparelProfileRow("  Generate (last)", S::BodywearGenerate, true);
					AddApparelProfileRow("    Shape build", S::BodywearBuildShape, true);
					AddApparelProfileRow("    Mesh build", S::BodywearBuildMesh, true);
					AddApparelProfileRow("Chainmail", S::Mail, false);
					AddApparelProfileRow("  Textures and placement", S::MailPlacement, false);
					AddApparelProfileRow("  Bone matrices or palette share", S::MailBones, false);
					AddApparelProfileRow("  CPU pose and skin", S::MailSkin, false);
					AddApparelProfileRow("  CPU triangle corners", S::MailCorners, false);
					AddApparelProfileRow("  CPU mesh upload", S::MailUpload, false);
				}
				EndClothingSection();

				// Generation: the last run of custom creation and of each garment build, kept until the next run
				BeginClothingSection("Generation", false);
				{
					using S = Apparel::EApparelProfileSlot;
					AddApparelProfileRow("Dresser shirt make", S::ShirtGenerate, true);
					AddApparelProfileRow("  Shape build", S::ShirtBuildShape, true);
					AddApparelProfileRow("  Mesh build", S::ShirtBuildMesh, true);
					AddApparelProfileRow("Dresser live shirt make", S::LiveShirtGenerate, true);
					AddApparelProfileRow("  Shape build", S::LiveShirtBuildShape, true);
					AddApparelProfileRow("  Mesh build", S::LiveShirtBuildMesh, true);
					AddApparelProfileRow("Dresser trousers make", S::TrousersGenerate, true);
					AddApparelProfileRow("  Shape build", S::TrousersBuildShape, true);
					AddApparelProfileRow("  Mesh build", S::TrousersBuildMesh, true);
					AddApparelProfileRow("Dresser footwear make", S::FootwearGenerate, true);
					AddApparelProfileRow("  Shape build", S::FootwearBuildShape, true);
					AddApparelProfileRow("  Mesh build", S::FootwearBuildMesh, true);
					AddApparelProfileRow("Dresser tights make", S::TightsGenerate, true);
					AddApparelProfileRow("  Shape build", S::TightsBuildShape, true);
					AddApparelProfileRow("  Mesh build", S::TightsBuildMesh, true);
					AddApparelProfileRow("Dresser bodywear make", S::BodywearGenerate, true);
					AddApparelProfileRow("  Shape build", S::BodywearBuildShape, true);
					AddApparelProfileRow("  Mesh build", S::BodywearBuildMesh, true);
					AddApparelProfileRow("Garment studio", S::GenStudio, true);
					AddApparelProfileRow("  Build doll", S::GenStudioDoll, true);
					AddApparelProfileRow("  Garment geometry", S::GenStudioGeometry, true);
					AddApparelProfileRow("    Layer and pose", S::GenStudioLayerPose, true);
					AddApparelProfileRow("  Layer meshes", S::GenStudioMeshes, true);
					AddApparelProfileRow("  Body display", S::GenStudioBody, true);
					AddApparelProfileRow("  Bones", S::GenStudioBones, true);
					AddApparelProfileRow("  Highlight", S::GenStudioHighlight, true);
					AddApparelProfileRow("Shoe studio", S::GenShoeStudio, true);
					AddApparelProfileRow("  Build doll", S::GenShoeStudioDoll, true);
					AddApparelProfileRow("  Shoe geometry", S::GenShoeStudioGeometry, true);
					AddApparelProfileRow("  Foot pose", S::GenShoeStudioFootPose, true);
					AddApparelProfileRow("  Shoe meshes", S::GenShoeStudioMeshes, true);
					AddApparelProfileRow("  Leg display", S::GenShoeStudioLeg, true);
					AddApparelProfileRow("  Bones, highlight", S::GenShoeStudioBones, true);
					AddApparelProfileRow("Trousers build", S::GenTrousers, true);
					AddApparelProfileRow("  Collider", S::GenTrousersCollider, true);
					AddApparelProfileRow("  Leg rings", S::GenTrousersLegRings, true);
					AddApparelProfileRow("  Pelvis rings", S::GenTrousersPelvisRings, true);
					AddApparelProfileRow("  Particles, pockets", S::GenTrousersParticles, true);
					AddApparelProfileRow("  Panel quads", S::GenTrousersTriangulate, true);
					AddApparelProfileRow("  Orient panels", S::GenTrousersOrient, true);
					AddApparelProfileRow("  Drape setup", S::GenTrousersDrapeSetup, true);
					AddApparelProfileRow("    Weld and grid", S::GenTrousersDrapeWeldGrid, true);
					AddApparelProfileRow("    SDF build (GPU)", S::GenTrousersDrapeSdfGpu, true);
					AddApparelProfileRow("    SDF build (CPU)", S::GenTrousersDrapeSdfCpu, true);
					AddApparelProfileRow("    SDF upload", S::GenTrousersDrapeSdfUpload, true);
					AddApparelProfileRow("    Links and load", S::GenTrousersDrapeLinksLoad, true);
					AddApparelProfileRow("    Project-out (GPU)", S::GenTrousersDrapeProjectGpu, true);
					AddApparelProfileRow("    Project-out (CPU)", S::GenTrousersDrapeProjectCpu, true);
					AddApparelProfileRow("  Settle (GPU)", S::GenTrousersSettleGpu, true);
					AddApparelProfileRow("  Settle (CPU)", S::GenTrousersSettleCpu, true);
					AddApparelProfileRow("  Settle readback", S::GenTrousersSettleReadback, true);
					AddApparelProfileRow("  Fairing, symmetry", S::GenTrousersFairing, true);
					AddApparelProfileRow("  Pattern UVs", S::GenTrousersUVs, true);
					AddApparelProfileRow("  Corners, normals", S::GenTrousersDrawCorners, true);
					AddApparelProfileRow("  Skin weights", S::GenTrousersSkinWeights, true);
					AddApparelProfileRow("  Coverage, arrays", S::GenTrousersCoverage, true);
					AddApparelProfileRow("  Draw arrays", S::GenTrousersDrawArrays, true);
					AddApparelProfileRow("Shirt build", S::GenShirt, true);
					AddApparelProfileRow("  Collider, weights", S::GenShirtCollider, true);
					AddApparelProfileRow("  Draft pattern", S::GenShirtDraft, true);
					AddApparelProfileRow("  Drape setup", S::GenShirtDrapeSetup, true);
					AddApparelProfileRow("    Weld and grid", S::GenShirtDrapeWeldGrid, true);
					AddApparelProfileRow("    SDF build (GPU)", S::GenShirtDrapeSdfGpu, true);
					AddApparelProfileRow("    SDF build (CPU)", S::GenShirtDrapeSdfCpu, true);
					AddApparelProfileRow("    SDF upload", S::GenShirtDrapeSdfUpload, true);
					AddApparelProfileRow("    Load and capsules", S::GenShirtDrapeLoad, true);
					AddApparelProfileRow("    Boning band", S::GenShirtBoningBand, true);
					AddApparelProfileRow("    Pin snap", S::GenShirtDrapePinSnap, true);
					AddApparelProfileRow("    Armhole conform", S::GenShirtDrapeArmholes, true);
					AddApparelProfileRow("    Project-out (GPU)", S::GenShirtDrapeProjectGpu, true);
					AddApparelProfileRow("    Project-out (CPU)", S::GenShirtDrapeProjectCpu, true);
					AddApparelProfileRow("  Settle (GPU)", S::GenShirtSettleGpu, true);
					AddApparelProfileRow("  Settle (CPU)", S::GenShirtSettleCpu, true);
					AddApparelProfileRow("  Settle readback", S::GenShirtSettleReadback, true);
					AddApparelProfileRow("  Skin weights", S::GenShirtSkinWeights, true);
					AddApparelProfileRow("  Collar to edges", S::GenShirtFinish, true);
					AddApparelProfileRow("  Draw arrays", S::GenShirtDrawArrays, true);
					AddApparelProfileRow("Live shirt build", S::GenLiveShirt, true);
					AddApparelProfileRow("  Draft", S::GenLiveShirtDraft, true);
					AddApparelProfileRow("  Load and finish", S::GenLiveShirtFinish, true);
					AddApparelProfileRow("Footwear build", S::GenFootwear, true);
					AddApparelProfileRow("  Fit feet", S::GenFootwearFitFeet, true);
					AddApparelProfileRow("  Soles", S::GenFootwearSoles, true);
					AddApparelProfileRow("  Uppers and shafts", S::GenFootwearUppers, true);
					AddApparelProfileRow("  Normals, winding", S::GenFootwearFinish, true);
					AddApparelProfileRow("  Corner skinning", S::GenFootwearSkinning, true);
					AddApparelProfileRow("  Hidden feet", S::GenFootwearHiddenFeet, true);
					AddApparelProfileRow("Tights build", S::GenTights, true);
					AddApparelProfileRow("  Measure, skin", S::GenTightsMeasureSkin, true);
					AddApparelProfileRow("  Covered triangles", S::GenTightsExtract, true);
					AddApparelProfileRow("  Bands and risers", S::GenTightsBands, true);
					AddApparelProfileRow("Bodywear build", S::GenBodywear, true);
					AddApparelProfileRow("  Measure, skin", S::GenBodywearMeasureSkin, true);
					AddApparelProfileRow("  Pelvis and V-cut", S::GenBodywearShape, true);
					AddApparelProfileRow("  Clip triangles", S::GenBodywearClip, true);
					AddApparelProfileRow("  Overlay and trims", S::GenBodywearOverlay, true);
					AddApparelProfileRow("Chainmail build", S::GenMail, true);
					AddApparelProfileRow("  Body weights, regions", S::GenMailPrepare, true);
					AddApparelProfileRow("  Armour occluders", S::GenMailOccluders, true);
					AddApparelProfileRow("  Place rings and scales", S::GenMailPlace, true);
					AddApparelProfileRow("  Sprite textures", S::GenMailTextures, true);
					AddApparelProfileRow("  Mesh build", S::GenMailMesh, true);
					AddApparelProfileRow("  Bones and palette map", S::GenMailBuffers, true);
					AddApparelProfileRow("  First pose", S::GenMailFirstPose, true);
				}
				EndClothingSection();
				}
				EndClothingGroup();

				buildingClothingGroup = EClothingGroup::None;
				BeginClothingGroup("Armour", false);

				BeginClothingSection("Headwear", false);
				AddComboRow("Type", {
					ButtonSpec{ "None", EAnimatrixAction::HeadwearNone },
					ButtonSpec{ "Bowler", EAnimatrixAction::HeadwearBowler },
					ButtonSpec{ "Top hat", EAnimatrixAction::HeadwearTopHat },
					ButtonSpec{ "Armet", EAnimatrixAction::HeadwearArmet },
					ButtonSpec{ "Bascinet", EAnimatrixAction::HeadwearBascinet },
					ButtonSpec{ "Poke bonnet", EAnimatrixAction::HeadwearPokeBonnet },
					ButtonSpec{ "Spoon bonnet", EAnimatrixAction::HeadwearSpoonBonnet },
					ButtonSpec{ "Capote bonnet", EAnimatrixAction::HeadwearCapoteBonnet }
				});
				AddSlider("Scale", EAnimatrixSetting::HeadwearScale, 0.70, 1.40, 0.01, 1.0, "x%.2f");
				if (hwCommonRowCount < MAX_HEADWEAR_ROWS) hwCommonRows[hwCommonRowCount++] = lastRow;
				if (hwCommonRowCount > 0 && hwCommonRowCount <= 96) hwCommonRowsFighter[hwCommonRowCount - 1] = buildingApparelFighter;
				AddSlider("Clearance", EAnimatrixSetting::HeadwearClearance, 0.0, 30.0, 0.5, 0.001, "%.1f mm");
				if (hwCommonRowCount < MAX_HEADWEAR_ROWS) hwCommonRows[hwCommonRowCount++] = lastRow;
				if (hwCommonRowCount > 0 && hwCommonRowCount <= 96) hwCommonRowsFighter[hwCommonRowCount - 1] = buildingApparelFighter;
				AddSlider("Height", EAnimatrixSetting::HeadwearVerticalOffset, -60.0, 60.0, 1.0, 0.001, "%+.0f mm");
				if (hwCommonRowCount < MAX_HEADWEAR_ROWS) hwCommonRows[hwCommonRowCount++] = lastRow;
				if (hwCommonRowCount > 0 && hwCommonRowCount <= 96) hwCommonRowsFighter[hwCommonRowCount - 1] = buildingApparelFighter;
				AddSlider("Tilt", EAnimatrixSetting::HeadwearTilt, -25.0, 25.0, 1.0, 1.0, "%+.0f deg");
				if (hwCommonRowCount < MAX_HEADWEAR_ROWS) hwCommonRows[hwCommonRowCount++] = lastRow;
				if (hwCommonRowCount > 0 && hwCommonRowCount <= 96) hwCommonRowsFighter[hwCommonRowCount - 1] = buildingApparelFighter;
				// Bowler & Top hat
				AddSlider("Crown height", EAnimatrixSetting::HeadwearCrownHeight, 60.0, 300.0, 5.0, 0.001, "%.0f mm");
				if (hwHatRowCount < MAX_HEADWEAR_ROWS) hwHatRows[hwHatRowCount++] = lastRow;
				if (hwHatRowCount > 0 && hwHatRowCount <= 96) hwHatRowsFighter[hwHatRowCount - 1] = buildingApparelFighter;
				AddSlider("Brim width", EAnimatrixSetting::HeadwearBrimWidth, 10.0, 120.0, 2.0, 0.001, "%.0f mm");
				if (hwHatRowCount < MAX_HEADWEAR_ROWS) hwHatRows[hwHatRowCount++] = lastRow;
				if (hwHatRowCount > 0 && hwHatRowCount <= 96) hwHatRowsFighter[hwHatRowCount - 1] = buildingApparelFighter;
				AddSlider("Brim curl", EAnimatrixSetting::HeadwearBrimCurl, 0.0, 100.0, 2.0, 0.01, "%.0f%%");
				if (hwHatRowCount < MAX_HEADWEAR_ROWS) hwHatRows[hwHatRowCount++] = lastRow;
				if (hwHatRowCount > 0 && hwHatRowCount <= 96) hwHatRowsFighter[hwHatRowCount - 1] = buildingApparelFighter;
				AddSlider("Crown flare", EAnimatrixSetting::HeadwearCrownFlare, -15.0, 25.0, 1.0, 0.01, "%+.0f%%");
				if (hwTopHatRowCount < MAX_HEADWEAR_ROWS) hwTopHatRows[hwTopHatRowCount++] = lastRow;
				if (hwTopHatRowCount > 0 && hwTopHatRowCount <= 96) hwTopHatRowsFighter[hwTopHatRowCount - 1] = buildingApparelFighter;
				// Armet & Bascinet
				AddSlider("Rings", EAnimatrixSetting::HeadwearRingCount, 6.0, 20.0, 1.0, 1.0, "%.0f");
				if (hwHelmRowCount < MAX_HEADWEAR_ROWS) hwHelmRows[hwHelmRowCount++] = lastRow;
				if (hwHelmRowCount > 0 && hwHelmRowCount <= 96) hwHelmRowsFighter[hwHelmRowCount - 1] = buildingApparelFighter;
				AddSlider("Plate depth", EAnimatrixSetting::HeadwearThickness, 1.0, 15.0, 0.5, 0.001, "%.1f mm");
				if (hwHelmRowCount < MAX_HEADWEAR_ROWS) hwHelmRows[hwHelmRowCount++] = lastRow;
				if (hwHelmRowCount > 0 && hwHelmRowCount <= 96) hwHelmRowsFighter[hwHelmRowCount - 1] = buildingApparelFighter;
				AddSlider("Eye slot", EAnimatrixSetting::HeadwearEyeSlotHeight, 6.0, 35.0, 1.0, 0.001, "%.0f mm");
				if (hwArmetRowCount < MAX_HEADWEAR_ROWS) hwArmetRows[hwArmetRowCount++] = lastRow;
				if (hwArmetRowCount > 0 && hwArmetRowCount <= 96) hwArmetRowsFighter[hwArmetRowCount - 1] = buildingApparelFighter;
				AddSlider("Slot arc", EAnimatrixSetting::HeadwearEyeSlotAngle, 25.0, 90.0, 1.0, 1.0, "%.0f deg");
				if (hwArmetRowCount < MAX_HEADWEAR_ROWS) hwArmetRows[hwArmetRowCount++] = lastRow;
				if (hwArmetRowCount > 0 && hwArmetRowCount <= 96) hwArmetRowsFighter[hwArmetRowCount - 1] = buildingApparelFighter;
				AddSlider("Visor beak", EAnimatrixSetting::HeadwearVisorProjection, 0.0, 80.0, 2.0, 0.001, "%.0f mm");
				if (hwArmetRowCount < MAX_HEADWEAR_ROWS) hwArmetRows[hwArmetRowCount++] = lastRow;
				if (hwArmetRowCount > 0 && hwArmetRowCount <= 96) hwArmetRowsFighter[hwArmetRowCount - 1] = buildingApparelFighter;
				AddSlider("Crown point", EAnimatrixSetting::HeadwearCrownPoint, 0.0, 120.0, 2.0, 0.001, "%.0f mm");
				if (hwBascinetRowCount < MAX_HEADWEAR_ROWS) hwBascinetRows[hwBascinetRowCount++] = lastRow;
				if (hwBascinetRowCount > 0 && hwBascinetRowCount <= 96) hwBascinetRowsFighter[hwBascinetRowCount - 1] = buildingApparelFighter;
				AddSlider("Nasal length", EAnimatrixSetting::HeadwearNasalLength, 30.0, 140.0, 2.0, 0.001, "%.0f mm");
				if (hwBascinetRowCount < MAX_HEADWEAR_ROWS) hwBascinetRows[hwBascinetRowCount++] = lastRow;
				if (hwBascinetRowCount > 0 && hwBascinetRowCount <= 96) hwBascinetRowsFighter[hwBascinetRowCount - 1] = buildingApparelFighter;
				AddSlider("Nasal width", EAnimatrixSetting::HeadwearNasalWidth, 6.0, 35.0, 1.0, 0.001, "%.0f mm");
				if (hwBascinetRowCount < MAX_HEADWEAR_ROWS) hwBascinetRows[hwBascinetRowCount++] = lastRow;
				if (hwBascinetRowCount > 0 && hwBascinetRowCount <= 96) hwBascinetRowsFighter[hwBascinetRowCount - 1] = buildingApparelFighter;
				AddSlider("Nasal depth", EAnimatrixSetting::HeadwearNasalProjection, 4.0, 45.0, 1.0, 0.001, "%.0f mm");
				if (hwBascinetRowCount < MAX_HEADWEAR_ROWS) hwBascinetRows[hwBascinetRowCount++] = lastRow;
				if (hwBascinetRowCount > 0 && hwBascinetRowCount <= 96) hwBascinetRowsFighter[hwBascinetRowCount - 1] = buildingApparelFighter;
				// Victorian bonnets
				AddSlider("Brim depth", EAnimatrixSetting::HeadwearBonnetBrimDepth, 30.0, 200.0, 5.0, 0.001, "%.0f mm");
				if (hwBonnetRowCount < MAX_HEADWEAR_ROWS) hwBonnetRows[hwBonnetRowCount++] = lastRow;
				if (hwBonnetRowCount > 0 && hwBonnetRowCount <= 96) hwBonnetRowsFighter[hwBonnetRowCount - 1] = buildingApparelFighter;
				AddSlider("Brim flare", EAnimatrixSetting::HeadwearBonnetBrimFlare, -20.0, 80.0, 2.0, 0.01, "%+.0f%%");
				if (hwBonnetRowCount < MAX_HEADWEAR_ROWS) hwBonnetRows[hwBonnetRowCount++] = lastRow;
				if (hwBonnetRowCount > 0 && hwBonnetRowCount <= 96) hwBonnetRowsFighter[hwBonnetRowCount - 1] = buildingApparelFighter;
				AddSlider("Crown height", EAnimatrixSetting::HeadwearBonnetCrownHeight, 0.0, 120.0, 2.0, 0.001, "%.0f mm");
				if (hwBonnetRowCount < MAX_HEADWEAR_ROWS) hwBonnetRows[hwBonnetRowCount++] = lastRow;
				if (hwBonnetRowCount > 0 && hwBonnetRowCount <= 96) hwBonnetRowsFighter[hwBonnetRowCount - 1] = buildingApparelFighter;
				AddSlider("Ribbon tie", EAnimatrixSetting::HeadwearBonnetRibbonLength, 0.0, 350.0, 5.0, 0.001, "%.0f mm");
				if (hwBonnetRowCount < MAX_HEADWEAR_ROWS) hwBonnetRows[hwBonnetRowCount++] = lastRow;
				if (hwBonnetRowCount > 0 && hwBonnetRowCount <= 96) hwBonnetRowsFighter[hwBonnetRowCount - 1] = buildingApparelFighter;
				// Hat & bonnet colour/trim/gloss
				AddColourRow("Colour", 19, nullptr, EAnimatrixAction::None);
				if (hwFabricAppearanceRowCount < MAX_HEADWEAR_ROWS) hwFabricAppearanceRows[hwFabricAppearanceRowCount++] = lastRow;
				if (hwFabricAppearanceRowCount > 0 && hwFabricAppearanceRowCount <= 96) hwFabricAppearanceRowsFighter[hwFabricAppearanceRowCount - 1] = buildingApparelFighter;
				AddColourRow("Trim colour", 20, nullptr, EAnimatrixAction::None);
				if (hwFabricAppearanceRowCount < MAX_HEADWEAR_ROWS) hwFabricAppearanceRows[hwFabricAppearanceRowCount++] = lastRow;
				if (hwFabricAppearanceRowCount > 0 && hwFabricAppearanceRowCount <= 96) hwFabricAppearanceRowsFighter[hwFabricAppearanceRowCount - 1] = buildingApparelFighter;
				AddSlider("Gloss", EAnimatrixSetting::HeadwearGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
				if (hwFabricAppearanceRowCount < MAX_HEADWEAR_ROWS) hwFabricAppearanceRows[hwFabricAppearanceRowCount++] = lastRow;
				if (hwFabricAppearanceRowCount > 0 && hwFabricAppearanceRowCount <= 96) hwFabricAppearanceRowsFighter[hwFabricAppearanceRowCount - 1] = buildingApparelFighter;

				BeginClothingSection("Cuirass", false);
				AddButtonRow("Cuirass", ERowKind::Toggle, { ButtonSpec{ "Cuirass", EAnimatrixAction::ToggleArmourCuirass }, ButtonSpec{ "Straps", EAnimatrixAction::ToggleArmourShoulderStraps } });
				AddSlider("Clearance", EAnimatrixSetting::ArmourCuirassClearance, 2.0, 30.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Plate depth", EAnimatrixSetting::ArmourCuirassThickness, 1.0, 15.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Waist hem", EAnimatrixSetting::ArmourCuirassLowerTrim, 0.0, 55.0, 1.0, 0.01, "%.0f%%");
				AddSlider("Neckline", EAnimatrixSetting::ArmourCuirassUpperTrim, 55.0, 100.0, 1.0, 0.01, "%.0f%%");
				AddSlider("Strap width", EAnimatrixSetting::ArmourStrapWidth, 10.0, 70.0, 2.0, 0.001, "%.0f mm");
				AddSlider("Strap depth", EAnimatrixSetting::ArmourStrapThickness, 1.0, 12.0, 0.5, 0.001, "%.1f mm");
				AddColourRow("Metal colour", 21, nullptr, EAnimatrixAction::None);
				AddColourRow("Strap colour", 22, nullptr, EAnimatrixAction::None);
				AddSlider("Metal gloss", EAnimatrixSetting::ArmourMetalGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");

				BeginClothingSection("Leg Armour", false);
				AddButtonRow("Leg plate", ERowKind::Toggle, { ButtonSpec{ "Cuisse", EAnimatrixAction::ToggleArmourCuisse }, ButtonSpec{ "Poleyn", EAnimatrixAction::ToggleArmourPoleyn }, ButtonSpec{ "Greave", EAnimatrixAction::ToggleArmourGreave } });
				AddSlider("Rings", EAnimatrixSetting::ArmourLegRingCount, 3.0, 14.0, 1.0, 1.0, "%.0f");
				AddSlider("Clearance", EAnimatrixSetting::ArmourLegClearance, 2.0, 25.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Plate depth", EAnimatrixSetting::ArmourLegThickness, 1.0, 12.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Poleyn dome", EAnimatrixSetting::ArmourPoleynRadius, 4.0, 45.0, 1.0, 0.001, "%.0f mm");

				BeginClothingSection("Sabatons", false);
				AddButtonRow("Sabatons", ERowKind::Toggle, { ButtonSpec{ "Sabatons", EAnimatrixAction::ToggleArmourSabatons } });
				AddSlider("Lame count", EAnimatrixSetting::ArmourSabatonLameCount, 3.0, 10.0, 1.0, 1.0, "%.0f");
				AddSlider("Lame depth", EAnimatrixSetting::ArmourSabatonLameThickness, 2.0, 8.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Cuff height", EAnimatrixSetting::ArmourSabatonCuffHeight, 80.0, 220.0, 5.0, 0.001, "%.0f mm");
				AddSlider("Toe point", EAnimatrixSetting::ArmourSabatonToePoint, 0.0, 45.0, 1.0, 0.001, "%.0f mm");

				BeginClothingSection("Arm Armour", false);
				AddButtonRow("Arm plate", ERowKind::Toggle, { ButtonSpec{ "Rerebrace", EAnimatrixAction::ToggleArmourRerebrace }, ButtonSpec{ "Couter", EAnimatrixAction::ToggleArmourCouter }, ButtonSpec{ "Vambrace", EAnimatrixAction::ToggleArmourVambrace } });
				AddSlider("Rings", EAnimatrixSetting::ArmourArmRingCount, 3.0, 12.0, 1.0, 1.0, "%.0f");
				AddSlider("Clearance", EAnimatrixSetting::ArmourArmClearance, 2.0, 25.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Plate depth", EAnimatrixSetting::ArmourArmThickness, 1.0, 12.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Couter dome", EAnimatrixSetting::ArmourCouterRadius, 4.0, 35.0, 1.0, 0.001, "%.0f mm");

				BeginClothingSection("Gauntlets", false);
				AddButtonRow("Gauntlets", ERowKind::Toggle, { ButtonSpec{ "Gauntlets", EAnimatrixAction::ToggleArmourGauntlets } });
				AddSlider("Clearance", EAnimatrixSetting::ArmourGauntletClearance, 1.0, 12.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Plate depth", EAnimatrixSetting::ArmourGauntletThickness, 1.0, 8.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Strap width", EAnimatrixSetting::ArmourFingerStrapWidth, 3.0, 16.0, 0.5, 0.001, "%.1f mm");
				AddSlider("Strap depth", EAnimatrixSetting::ArmourFingerStrapThickness, 1.0, 6.0, 0.5, 0.001, "%.1f mm");

				BeginClothingSection("Chainmail", false);
				AddComboRow("Type", {
					ButtonSpec{ "None", EAnimatrixAction::MailNone },
					ButtonSpec{ "Chainmail", EAnimatrixAction::MailChainmail },
					ButtonSpec{ "Scale mail", EAnimatrixAction::MailScale }
				});
				AddSlider("Size", EAnimatrixSetting::ArmourMailSize, 6.0, 40.0, 1.0, 0.001, "%.0f mm");
				AddSlider("Density", EAnimatrixSetting::ArmourMailDensity, 0.40, 2.50, 0.05, 1.0, "%.2f");
				AddColourRow("Mail colour", 24, nullptr, EAnimatrixAction::None);

				BeginClothingSection("Shields", false);
				AddComboRow("Type", {
					ButtonSpec{ "None", EAnimatrixAction::ShieldNone },
					ButtonSpec{ "Buckler", EAnimatrixAction::ShieldBuckler },
					ButtonSpec{ "Heater", EAnimatrixAction::ShieldHeater },
					ButtonSpec{ "Kite", EAnimatrixAction::ShieldKite },
					ButtonSpec{ "Round", EAnimatrixAction::ShieldRound }
				});
				AddSlider("Scale", EAnimatrixSetting::ArmourShieldScale, 0.60, 1.60, 0.05, 1.0, "%.2f");
				AddSlider("Thickness", EAnimatrixSetting::ArmourShieldThickness, 5.0, 30.0, 1.0, 0.001, "%.0f mm");
				AddSlider("Curvature", EAnimatrixSetting::ArmourShieldCurvature, 0.0, 1.0, 0.05, 1.0, "%.2f");
				AddSlider("Boss size", EAnimatrixSetting::ArmourShieldBossRadius, 25.0, 140.0, 5.0, 0.001, "%.0f mm");
				AddSlider("Face gloss", EAnimatrixSetting::ArmourShieldFaceGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
				AddColourRow("Shield face", 23, nullptr, EAnimatrixAction::None);
				EndClothingGroup();

			buildingClothingGroup = EClothingGroup::None;
			BeginClothingSection("Model morph", false);
			{
				auto& valueCell = AddRow("Morph", ERowKind::Choice);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(Current)", -1);
				combo.SetSelection(0);
				fighterMorphCombo[fighter == 1 ? 1 : 0] = &combo;
			}
			AddComboRow("Waist nip", {
				ButtonSpec{ "0%", EAnimatrixAction::ModelMorphWaistNip0 },
				ButtonSpec{ "4%", EAnimatrixAction::ModelMorphWaistNip4 },
				ButtonSpec{ "7%", EAnimatrixAction::ModelMorphWaistNip7 },
				ButtonSpec{ "10%", EAnimatrixAction::ModelMorphWaistNip10 }
			});
			AddSlider("Nip above", EAnimatrixSetting::ModelMorphWaistAbove, 0.02, 0.30, 0.01, 1.0, "%.2f m");
			AddSlider("Nip below", EAnimatrixSetting::ModelMorphWaistBelow, 0.02, 0.30, 0.01, 1.0, "%.2f m");
			AddSlider("Upper leg", EAnimatrixSetting::ModelMorphUpperLeg, 0.0, 50.0, 1.0, 0.01, "+%.0f%%");
			AddSlider("Lower leg", EAnimatrixSetting::ModelMorphLowerLeg, 0.0, 50.0, 1.0, 0.01, "+%.0f%%");
			AddSlider("Bulk", EAnimatrixSetting::ModelMorphBulk, 0.75, 2.0, 0.01, 1.0, "x%.2f");
			AddSlider("Torso length", EAnimatrixSetting::ModelMorphTorsoLength, 0.75, 1.25, 0.01, 1.0, "x%.2f");
			AddSlider("Arm size", EAnimatrixSetting::ModelMorphArmSize, 0.75, 3.0, 0.01, 1.0, "x%.2f");
			AddSlider("Head size", EAnimatrixSetting::ModelMorphHeadSize, 0.0, 20.0, 1.0, 1.0, "+%.0f%%");
			AddSlider("Leg size", EAnimatrixSetting::ModelMorphLegSize, -20.0, 50.0, 1.0, 1.0, "%+.0f%%");
			AddSlider("T shape", EAnimatrixSetting::ModelMorphTShape, 0.0, 25.0, 1.0, 1.0, "+%.0f%%");
			{
				// Save and load named morphs: content/animatrix/morphs/<name>.morph.sexml
				auto& valueCell = AddRow("Morph name", ERowKind::Scalar);
				auto& edit = CreateEditBox(valueCell.Widget(), nullptr, 48, fontId);
				edit.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc(fighter == 1 ? "OppMorphName" : "MorphName");
				GRAlignmentFlags align;
				align.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
				edit.SetAlignment(align, { TEXT_INDENT, 0 });
				edit.SetText("morph_001");
				morphNameEdit[fighter == 1 ? 1 : 0] = &edit;
			}
			AddButtonRow("Morph file", ERowKind::Choice, {
				ButtonSpec{ "Save morph", EAnimatrixAction::MorphSave },
				ButtonSpec{ "Load morph", EAnimatrixAction::MorphLoad }
			});
			EndClothingSection();

			buildingApparelFighter = 0;
		}

		void BuildClothingPanel()
		{
			clothingPanel = &CreateDivision(frame->ClientArea().Widget());
			clothingPanel->Panel().SetDesc("Animatrix-Clothing");
			clothingPanel->Panel().SetConstantWidth(CLOTHING_PANEL_WIDTH).SetConstantHeight(600).SetLayoutDirection(ELayoutDirection::TopToBottom);
			clothingPanel->Panel().Set(GRAnchorPadding{ PANEL_PADDING, PANEL_PADDING, PANEL_PADDING, PANEL_PADDING });
			ApplySkin(clothingPanel->Panel());
			isBuildingClothing = true;

			{
				auto& titleRow = AddRowDivision(TITLE_HEIGHT);
				SetColour(titleRow.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
				auto& t = AddText(titleRow.Widget(), "Apparel & Armour", boldFontId, TEXT_INDENT);
				SetColour(t.Panel(), EGRSchemeColourSurface::NAME_TEXT, HEADER_TEXT_COLOUR);
			}

			// The rest of the panel scrolls vertically, so the long Profiling and Generation sections can be reached
			clothingViewport = &CreateViewportWidget(clothingPanel->Widget());
			clothingViewport->Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			clothingViewport->SyncDomainToChildren();
			clothingViewport->SetLineDeltaPixels(24);
			clothingContent = &clothingViewport->ClientArea().Widget();
			clothingViewport->ClientArea().Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);

			BeginFighterGroup("Main combatant", false, 0);
			BuildApparelGroups(0);
			EndFighterGroup();

			BeginFighterGroup("Opposition", false, 1);
			BuildApparelGroups(1);
			EndFighterGroup();

			FillMorphCombos();
			buildingClothingGroup = EClothingGroup::None;

			// FX: sparks, blood and cut lines of the combat mode. Shown only in that mode, collapsed until its header is clicked
			BeginClothingSection("FX", false);
			fxSectionIndex = clothingSectionCount - 1;
			if (fxSectionIndex >= 0 && clothingSections[fxSectionIndex].headerButton)
			{
				fxHeaderRow = clothingSections[fxSectionIndex].headerButton->Panel().Parent();
			}
			AddComboRow("Effects", { ButtonSpec{ "Off", EAnimatrixAction::FxEnabledOff }, ButtonSpec{ "On", EAnimatrixAction::FxEnabledOn } });
			AddSlider("Max particles", EAnimatrixSetting::FxMaxParticles, 1024.0, 65536.0, 1024.0, 1.0, "%.0f");
			AddSlider("Spark life", EAnimatrixSetting::FxSparkLifetime, 0.20, 0.60, 0.01, 1.0, "%.2f s");
			AddSlider("Spark count", EAnimatrixSetting::FxSparkCount, 1.0, 64.0, 1.0, 1.0, "%.0f");
			AddSlider("Spark size", EAnimatrixSetting::FxSparkSize, 0.002, 0.040, 0.001, 1.0, "%.3f m");
			AddSlider("Spark bright", EAnimatrixSetting::FxSparkBrightness, 0.0, 2.0, 0.05, 1.0, "x%.2f");
			AddSlider("Spark speed", EAnimatrixSetting::FxSparkSpeed, 0.0, 4.0, 0.1, 1.0, "%.1f m/s");
			AddSlider("Blood life", EAnimatrixSetting::FxBloodLifetime, 0.05, 5.0, 0.05, 1.0, "%.2f s");
			AddSlider("Blood count", EAnimatrixSetting::FxBloodCount, 1.0, 64.0, 1.0, 1.0, "%.0f");
			AddSlider("Blood size", EAnimatrixSetting::FxBloodSize, 0.002, 0.040, 0.001, 1.0, "%.3f m");
			AddSlider("Blood bright", EAnimatrixSetting::FxBloodBrightness, 0.0, 2.0, 0.05, 1.0, "x%.2f");
			AddSlider("Cut life", EAnimatrixSetting::FxCutLifetime, 1.0, 60.0, 1.0, 1.0, "%.0f s");
			AddSlider("Cut size", EAnimatrixSetting::FxCutSize, 0.002, 0.030, 0.001, 1.0, "%.3f m");
			AddSlider("Cut spacing", EAnimatrixSetting::FxCutSpacing, 0.003, 0.050, 0.001, 1.0, "%.3f m");
			AddSlider("Drip interval", EAnimatrixSetting::FxDripInterval, 0.0, 10.0, 0.1, 1.0, "%.1f s");
			EndClothingSection();

			AddSlider("Cloth gloss", EAnimatrixSetting::ClothGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
			if (clothOnlyRowCount < MAX_CLOTH_ONLY_ROWS) clothOnlyRows[clothOnlyRowCount++] = lastRow;
			if (clothOnlyRowCount > 0 && clothOnlyRowCount <= 96) clothOnlyRowsFighter[clothOnlyRowCount - 1] = buildingApparelFighter;
			buildingClothingGroup = EClothingGroup::None;
			isBuildingClothing = false;
			ApplyFxSectionVisibility();
		}


		void AddTightsGenerationControls(int32 colourPart)
		{
			AddComboRow("Preset", {
				ButtonSpec{ "Black", EAnimatrixAction::TightsColourBlack }, ButtonSpec{ "Navy", EAnimatrixAction::TightsColourNavy }, ButtonSpec{ "Red", EAnimatrixAction::TightsColourRed }, ButtonSpec{ "White", EAnimatrixAction::TightsColourWhite },
				ButtonSpec{ "Blue", EAnimatrixAction::TightsColourBlue }, ButtonSpec{ "Green", EAnimatrixAction::TightsColourGreen }, ButtonSpec{ "Gold", EAnimatrixAction::TightsColourGold }
			});
			AddColourRow("Tights colour", colourPart, nullptr, EAnimatrixAction::None);
			AddSlider("Sheerness", EAnimatrixSetting::TightsSheerness, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			AddSlider("Tights gloss", EAnimatrixSetting::TightsGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("Band height", EAnimatrixSetting::TightsBandHeightMm, 10.0, 60.0, 1.0, 1.0, "%.0f mm");
			AddSlider("Band depth", EAnimatrixSetting::TightsBandThicknessMm, 0.5, 5.0, 0.1, 1.0, "%.1f mm");
		}

		void AddBodywearGenerationControls(int32 colourPart, int32 meshColourPart, int32 collarColourPart)
		{
			AddComboRow("Style", {
				ButtonSpec{ "V cut briefs", EAnimatrixAction::BodywearStyleVCutBriefs },
				ButtonSpec{ "V cut swimsuit", EAnimatrixAction::BodywearStyleVCutSwimsuit },
				ButtonSpec{ "Leotard", EAnimatrixAction::BodywearStyleLeotard }
			});
			AddComboRow("Preset", {
				ButtonSpec{ "Black", EAnimatrixAction::BodywearColourBlack }, ButtonSpec{ "Navy", EAnimatrixAction::BodywearColourNavy }, ButtonSpec{ "Red", EAnimatrixAction::BodywearColourRed }, ButtonSpec{ "White", EAnimatrixAction::BodywearColourWhite },
				ButtonSpec{ "Blue", EAnimatrixAction::BodywearColourBlue }, ButtonSpec{ "Green", EAnimatrixAction::BodywearColourGreen }, ButtonSpec{ "Gold", EAnimatrixAction::BodywearColourGold }
			});
			AddColourRow("Colour", colourPart, nullptr, EAnimatrixAction::None);
			AddSlider("Sheerness", EAnimatrixSetting::BodywearSheerness, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			AddSlider("Bodywear gloss", EAnimatrixSetting::BodywearGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("V cut angle", EAnimatrixSetting::BodywearVCutAngle, 30.0, 60.0, 1.0, 1.0, "%.0f deg");
			AddSlider("Brief height", EAnimatrixSetting::BodywearBriefHeight, 45.0, 115.0, 1.0, 0.01, "%.0f%%");
			AddSlider("Extrusion", EAnimatrixSetting::BodywearExtrusionMm, 0.0, 3.0, 0.1, 1.0, "%.1f mm");
			AddSlider("Back curve", EAnimatrixSetting::BodywearBackCurve, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			if (swimsuitRowCount < MAX_SWIMSUIT_ROWS) swimsuitRows[swimsuitRowCount++] = lastRow;
			if (swimsuitRowCount > 0 && swimsuitRowCount <= 96) swimsuitRowsFighter[swimsuitRowCount - 1] = buildingApparelFighter;
			AddSlider("Cup radius", EAnimatrixSetting::BodywearCupRadius, 0.1, 0.35, 0.01, 1.0, "%.2f m");
			if (swimsuitRowCount < MAX_SWIMSUIT_ROWS) swimsuitRows[swimsuitRowCount++] = lastRow;
			if (swimsuitRowCount > 0 && swimsuitRowCount <= 96) swimsuitRowsFighter[swimsuitRowCount - 1] = buildingApparelFighter;
			AddComboRow("Mesh top", {
				ButtonSpec{ "Off", EAnimatrixAction::BodywearMeshTopNone },
				ButtonSpec{ "Sleeveless", EAnimatrixAction::BodywearMeshTopSleeveless },
				ButtonSpec{ "Sleeved", EAnimatrixAction::BodywearMeshTopSleeved },
				ButtonSpec{ "Underbust", EAnimatrixAction::BodywearMeshTopUnderbust }
			});
			if (swimsuitRowCount < MAX_SWIMSUIT_ROWS) swimsuitRows[swimsuitRowCount++] = lastRow;
			if (swimsuitRowCount > 0 && swimsuitRowCount <= 96) swimsuitRowsFighter[swimsuitRowCount - 1] = buildingApparelFighter;
			AddSlider("Mesh sheer", EAnimatrixSetting::BodywearMeshTopSheerness, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			if (meshTopRowCount < MAX_MESH_TOP_ROWS) meshTopRows[meshTopRowCount++] = lastRow;
			if (meshTopRowCount > 0 && meshTopRowCount <= 96) meshTopRowsFighter[meshTopRowCount - 1] = buildingApparelFighter;
			AddColourRow("Mesh colour", meshColourPart, nullptr, EAnimatrixAction::None);
			if (underbustMeshRowCount < MAX_UNDERBUST_MESH_ROWS) underbustMeshRows[underbustMeshRowCount++] = lastRow;
			if (underbustMeshRowCount > 0 && underbustMeshRowCount <= 96) underbustMeshRowsFighter[underbustMeshRowCount - 1] = buildingApparelFighter;
			AddColourRow("Collar colour", collarColourPart, nullptr, EAnimatrixAction::None);
			if (meshTopRowCount < MAX_MESH_TOP_ROWS) meshTopRows[meshTopRowCount++] = lastRow;
			if (meshTopRowCount > 0 && meshTopRowCount <= 96) meshTopRowsFighter[meshTopRowCount - 1] = buildingApparelFighter;
			AddSlider("Collar sheer", EAnimatrixSetting::BodywearMeshCollarSheerness, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			if (meshTopRowCount < MAX_MESH_TOP_ROWS) meshTopRows[meshTopRowCount++] = lastRow;
			if (meshTopRowCount > 0 && meshTopRowCount <= 96) meshTopRowsFighter[meshTopRowCount - 1] = buildingApparelFighter;
			AddSlider("Collar height", EAnimatrixSetting::BodywearMeshCollarHeightMm, 10.0, 30.0, 1.0, 1.0, "%.0f mm");
			if (meshTopRowCount < MAX_MESH_TOP_ROWS) meshTopRows[meshTopRowCount++] = lastRow;
			if (meshTopRowCount > 0 && meshTopRowCount <= 96) meshTopRowsFighter[meshTopRowCount - 1] = buildingApparelFighter;
			AddComboRow("Sleeves", {
				ButtonSpec{ "Sleeveless", EAnimatrixAction::BodywearLeotardSleeveSleeveless },
				ButtonSpec{ "Cap", EAnimatrixAction::BodywearLeotardSleeveCap },
				ButtonSpec{ "Short", EAnimatrixAction::BodywearLeotardSleeveShort },
				ButtonSpec{ "Long", EAnimatrixAction::BodywearLeotardSleeveLong }
			});
			if (lastRow && comboCount > 0 && clothingRowCount > 0 && clothingRows[clothingRowCount - 1].row == lastRow
				&& combos[comboCount - 1].actions[0] == EAnimatrixAction::BodywearLeotardSleeveSleeveless)
			{
				clothingRows[clothingRowCount - 1].leotardSleevesCombo = comboCount - 1;
			}
			if (leotardRowCount < MAX_LEOTARD_ROWS) leotardRows[leotardRowCount++] = lastRow;
			if (leotardRowCount > 0 && leotardRowCount <= 96) leotardRowsFighter[leotardRowCount - 1] = buildingApparelFighter;
			AddComboRow("Mesh bodysuit", {
				ButtonSpec{ "Off", EAnimatrixAction::BodywearMeshBodysuitOff },
				ButtonSpec{ "Sleeveless mesh", EAnimatrixAction::BodywearMeshBodysuitSleeveless },
				ButtonSpec{ "Sleeved mesh", EAnimatrixAction::BodywearMeshBodysuitOn }
			});
			if (leotardRowCount < MAX_LEOTARD_ROWS) leotardRows[leotardRowCount++] = lastRow;
			if (leotardRowCount > 0 && leotardRowCount <= 96) leotardRowsFighter[leotardRowCount - 1] = buildingApparelFighter;
			AddColourRow("Bodysuit colour", MESH_BODYSUIT_COLOUR_PART, "Match skin", EAnimatrixAction::BodywearMeshBodysuitMatchSkin);
			if (meshBodysuitParamRowCount < MAX_MESH_BODYSUIT_PARAM_ROWS) meshBodysuitParamRows[meshBodysuitParamRowCount++] = lastRow;
			if (meshBodysuitParamRowCount > 0 && meshBodysuitParamRowCount <= 96) meshBodysuitParamRowsFighter[meshBodysuitParamRowCount - 1] = buildingApparelFighter;
			AddSlider("Bodysuit sheer", EAnimatrixSetting::BodywearMeshBodysuitSheerness, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			if (meshBodysuitParamRowCount < MAX_MESH_BODYSUIT_PARAM_ROWS) meshBodysuitParamRows[meshBodysuitParamRowCount++] = lastRow;
			if (meshBodysuitParamRowCount > 0 && meshBodysuitParamRowCount <= 96) meshBodysuitParamRowsFighter[meshBodysuitParamRowCount - 1] = buildingApparelFighter;
			AddSlider("Bodysuit gloss", EAnimatrixSetting::BodywearMeshBodysuitGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
			if (meshBodysuitParamRowCount < MAX_MESH_BODYSUIT_PARAM_ROWS) meshBodysuitParamRows[meshBodysuitParamRowCount++] = lastRow;
			if (meshBodysuitParamRowCount > 0 && meshBodysuitParamRowCount <= 96) meshBodysuitParamRowsFighter[meshBodysuitParamRowCount - 1] = buildingApparelFighter;
			AddSlider("Bodysuit thickness", EAnimatrixSetting::BodywearMeshBodysuitThickness, 0.0, 5.0, 0.1, 1.0, "%.1f mm");
			if (meshBodysuitParamRowCount < MAX_MESH_BODYSUIT_PARAM_ROWS) meshBodysuitParamRows[meshBodysuitParamRowCount++] = lastRow;
			if (meshBodysuitParamRowCount > 0 && meshBodysuitParamRowCount <= 96) meshBodysuitParamRowsFighter[meshBodysuitParamRowCount - 1] = buildingApparelFighter;
			if (leotardRowCount > 0 && leotardRowCount <= 96) leotardRowsFighter[leotardRowCount - 1] = buildingApparelFighter;
			AddComboRow("Neckline", {
				ButtonSpec{ "Scoop", EAnimatrixAction::BodywearLeotardNecklineScoop }, ButtonSpec{ "Crew", EAnimatrixAction::BodywearLeotardNecklineCrew }, ButtonSpec{ "V-neck", EAnimatrixAction::BodywearLeotardNecklineVNeck }, ButtonSpec{ "Square", EAnimatrixAction::BodywearLeotardNecklineSquare },
				ButtonSpec{ "Sweetheart", EAnimatrixAction::BodywearLeotardNecklineSweetheart }, ButtonSpec{ "Halter", EAnimatrixAction::BodywearLeotardNecklineHalter }, ButtonSpec{ "Turtleneck", EAnimatrixAction::BodywearLeotardNecklineTurtleneck }
			});
			if (leotardRowCount < MAX_LEOTARD_ROWS) leotardRows[leotardRowCount++] = lastRow;
			if (leotardRowCount > 0 && leotardRowCount <= 96) leotardRowsFighter[leotardRowCount - 1] = buildingApparelFighter;
		}

		void AddShoeGenerationControls(int32 soleColourPart, int32 upperColourPart, bool includeUpperCombo = true)
		{
			AddSlider("Sole height", EAnimatrixSetting::SoleHeight, 0.005, 0.05, 0.001, 1.0, "%.3f m");
			AddSlider("Toe rise", EAnimatrixSetting::SoleToeRise, 0.0, 0.03, 0.001, 1.0, "%.3f m");
			AddSlider("Heel elevation", EAnimatrixSetting::SoleHeelElevation, 0.0, 0.03, 0.001, 1.0, "%.3f m");
			AddColourRow("Sole colour", soleColourPart, nullptr, EAnimatrixAction::None);
			AddSlider("Sole gloss", EAnimatrixSetting::SoleGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
			if (includeUpperCombo)
			{
				AddComboRow("Upper", {
					ButtonSpec{ "None", EAnimatrixAction::ShoeUpperNone }, ButtonSpec{ "Shoe", EAnimatrixAction::ShoeUpperShoe }, ButtonSpec{ "Open", EAnimatrixAction::ShoeUpperOpenToe }, ButtonSpec{ "Sandal", EAnimatrixAction::ShoeUpperSandal },
					ButtonSpec{ "Boot", EAnimatrixAction::ShoeUpperBoot }, ButtonSpec{ "Wellington", EAnimatrixAction::ShoeUpperWellington }, ButtonSpec{ "Heeled-Shoe", EAnimatrixAction::ShoeUpperHeeledShoe }
				});
			}
			AddSlider("Heel slope", EAnimatrixSetting::ShoeHeelSlope, 5.0, 45.0, 1.0, 1.0, "%.0f deg");
			if (heelSlopeRowCount < MAX_HEEL_SLOPE_ROWS) heelSlopeRows[heelSlopeRowCount++] = lastRow;
			if (heelSlopeRowCount > 0 && heelSlopeRowCount <= 96) heelSlopeRowsFighter[heelSlopeRowCount - 1] = buildingApparelFighter;
			AddButtonRow("Well. cap", ERowKind::Toggle, { ButtonSpec{ "Toe cap", EAnimatrixAction::ShoeWellingtonToeCap } });
			if (wellingtonRowCount < MAX_WELLINGTON_ROWS) wellingtonRows[wellingtonRowCount++] = lastRow;
			if (wellingtonRowCount > 0 && wellingtonRowCount <= 96) wellingtonRowsFighter[wellingtonRowCount - 1] = buildingApparelFighter;
			AddSlider("Toe cap depth", EAnimatrixSetting::ShoeWellingtonToeCapThickness, 1.0, 3.0, 0.1, 0.001, "%.1f mm");
			if (wellingtonRowCount < MAX_WELLINGTON_ROWS) wellingtonRows[wellingtonRowCount++] = lastRow;
			if (wellingtonRowCount > 0 && wellingtonRowCount <= 96) wellingtonRowsFighter[wellingtonRowCount - 1] = buildingApparelFighter;
			AddComboRow("Toe cap", { ButtonSpec{ "Quartic", EAnimatrixAction::ShoeToeCapQuartic }, ButtonSpec{ "Concentric", EAnimatrixAction::ShoeToeCapConcentric } });
			AddSlider("Toe cap arch", EAnimatrixSetting::ShoeToeCapArch, -0.02, 0.06, 0.001, 1.0, "%.3f m");
			AddButtonRow("Foot top", ERowKind::Toggle, { ButtonSpec{ "Match foot top", EAnimatrixAction::ShoeMatchFootTop } });
			AddSlider("Collar height", EAnimatrixSetting::ShoeCollarHeight, 0.02, 0.12, 0.001, 1.0, "%.3f m");
			AddSlider("Boot height", EAnimatrixSetting::BootHeight, 0.08, 0.42, 0.001, 1.0, "%.3f m");
			AddColourRow("Upper colour", upperColourPart, nullptr, EAnimatrixAction::None);
			AddSlider("Upper gloss", EAnimatrixSetting::UpperGloss, 0.0, 1.0, 0.01, 1.0, "%.2f");
		}

		// Character Customization: the makeovers, undo and reset, and what the face has
		void BuildFacePage()
		{
			BeginPage(EPanelTab::Face);
			AddHeader("Character Customization: drag her face");
			AddButtonRow("Makeover", ERowKind::Choice, { ButtonSpec{ "< Prev", EAnimatrixAction::MakeoverPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::MakeoverNext }, ButtonSpec{ "Save", EAnimatrixAction::FileSave }, ButtonSpec{ "Save new", EAnimatrixAction::MakeoverSaveNew } });
			makeoverText = &AddReadOnly("Selected");

			AddHeader("Nodes");
			AddButtonRow("Nodes", ERowKind::Toggle, { ButtonSpec{ "Undo", EAnimatrixAction::FaceUndo }, ButtonSpec{ "Reset", EAnimatrixAction::FaceReset } });

			AddHeader("Face");
			cstr names[2] = { "Edited", "Undo" };
			for (int32 i = 0; i < 2; i++)
			{
				faceTexts[i] = &AddReadOnly(names[i]);
			}
			auto& help = AddReadOnly("Mouse");
			help.SetText("drag a circle to move its node, right drag turns");
			EndPage();
		}

		// The Weapons mode: the weapon, guard and swing, the speed of the swing, the volumes the solver keeps the weapon out of, and what the solver did
		void BuildWeaponsPage()
		{
			BeginPage(EPanelTab::Weapons);
			AddHeader("Weapons: HEMA and kenjutsu");
			AddButtonRow("Weapon", ERowKind::Choice, { ButtonSpec{ "< Prev", EAnimatrixAction::WeaponPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::WeaponNext } });
			weaponTexts[0] = &AddReadOnly("Held");
			AddButtonRow("Guard", ERowKind::Choice, { ButtonSpec{ "< Prev", EAnimatrixAction::GuardPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::GuardNext } });
			weaponTexts[1] = &AddReadOnly("Stance");
			AddButtonRow("Swing", ERowKind::Choice, { ButtonSpec{ "< Prev", EAnimatrixAction::SwingPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::SwingNext }, ButtonSpec{ "Play", EAnimatrixAction::SwingPlay } });
			weaponTexts[2] = &AddReadOnly("Cut");
			AddButtonRow("Keyframes", ERowKind::Toggle, { ButtonSpec{ "Keyframes", EAnimatrixAction::ToggleWeaponKeyframes }, ButtonSpec{ "< Prev", EAnimatrixAction::WeaponKeyframePrev }, ButtonSpec{ "Next >", EAnimatrixAction::WeaponKeyframeNext } });
			AddButtonRow("Pose", ERowKind::Choice, { ButtonSpec{ "Capture to Key Frames", EAnimatrixAction::CapturePoseToKeyFrames } });
			AddSlider("Swing speed", EAnimatrixSetting::SwingSpeed, 0.1, 2.0, 0.05, 1.0, "x%.2f");
			AddButtonRow("View", ERowKind::Toggle, { ButtonSpec{ "Volumes", EAnimatrixAction::ToggleWeaponVolumes }, ButtonSpec{ "Reset view", EAnimatrixAction::WeaponViewReset } });
			AddComboRow("Camera", { ButtonSpec{ "Follow", EAnimatrixAction::WeaponCameraFollow }, ButtonSpec{ "Free", EAnimatrixAction::WeaponCameraFree } });
			AddComboRow("View", { ButtonSpec{ "Free look", EAnimatrixAction::CombatViewFreeLook }, ButtonSpec{ "FP from main", EAnimatrixAction::CombatViewFPMain }, ButtonSpec{ "FP from opponent", EAnimatrixAction::CombatViewFPOpponent } });
			AddComboRow("Pose variation", { ButtonSpec{ "Off", EAnimatrixAction::PoseVariationOff }, ButtonSpec{ "On", EAnimatrixAction::PoseVariationOn } });
			AddSlider("Variation range", EAnimatrixSetting::PoseVariationRange, 1.0, 4.0, 0.1, 1.0, "%.1f deg");
			AddSlider("Variation period", EAnimatrixSetting::PoseVariationPeriod, 100.0, 400.0, 10.0, 1.0, "%.0f ms");
			AddButtonRow("Fighter", ERowKind::Toggle, { ButtonSpec{ "AI", EAnimatrixAction::ToggleWeaponAI }, ButtonSpec{ "Kill", EAnimatrixAction::ToggleKill } });
			killButton = buttonCount > 0 && buttonActions[buttonCount - 1] == EAnimatrixAction::ToggleKill ? buttons[buttonCount - 1] : nullptr;
			isKillTitleRevive = false;

			AddHeader("Solver");
			cstr names[5] = { "Phase", "Contacts", "Grip gap", "Lowest point", "Keys" };
			for (int32 i = 0; i < 5; i++)
			{
				weaponTexts[3 + i] = &AddReadOnly(names[i]);
			}
			weaponTexts[7]->SetText("Space swings, or ends and saves the log while recording. R resets the view, right drag turns. Free camera: W A S D, Up Down");

			AddHeader("AI");
			cstr aiNames[3] = { "Footwork", "Physics", "Balance" };
			for (int32 i = 0; i < 3; i++)
			{
				weaponTexts[8 + i] = &AddReadOnly(aiNames[i]);
			}

			// What she fights, three ways: nothing, the attack dummy, or an opponent, a second doll that fights her. How far it stands, whether the dummy bobs and turns, and what the AI attacks and her eyes are on
			AddHeader("Attack dummy");
			AddComboRow("Dummy", { ButtonSpec{ "None", EAnimatrixAction::DummyModeNone }, ButtonSpec{ "Dummy", EAnimatrixAction::DummyModeDummy }, ButtonSpec{ "Opponent", EAnimatrixAction::DummyModeOpponent } });
			AddButtonRow("Opp weapon", ERowKind::Choice, { ButtonSpec{ "< Prev", EAnimatrixAction::OpponentWeaponPrevious }, ButtonSpec{ "Next >", EAnimatrixAction::OpponentWeaponNext } });
			opponentWeaponRow = lastRow;
			opponentWeaponRow->Panel().SetCollapsed(true);
			{
				auto& valueCell = AddRow("Main hair", ERowKind::Choice);
				combatHairRows[0] = lastRow;
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(original)", -1);
				combo.SetSelection(0);
				combatHairCombo[0] = &combo;
			}
			{
				auto& valueCell = AddRow("Opp hair", ERowKind::Choice);
				combatHairRows[1] = lastRow;
				combatHairRows[1]->Panel().SetCollapsed(true);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(original)", -1);
				combo.SetSelection(0);
				combatHairCombo[1] = &combo;
			}
			AddSlider("Dummy distance", EAnimatrixSetting::DummyDistance, 0.8, 4.5, 0.05, 2.6, "%.2f m");
			AddSlider("Aggression", EAnimatrixSetting::Aggression, 0.0, 1.0, 0.05, 0.5, "%.2f");
			AddButtonRow("Rules", ERowKind::Choice, { ButtonSpec{ "Sport", EAnimatrixAction::CombatModeSport }, ButtonSpec{ "Combat", EAnimatrixAction::CombatModeCombat } });
			AddSlider("Hit ragdoll", EAnimatrixSetting::CombatHitRagdoll, 0.0, 2000.0, 5.0, 0.001, "%.0f ms");
			AddSlider("Guard reflex", EAnimatrixSetting::CombatGuardReflex, 0.0, 250.0, 1.0, 0.001, "%.0f ms");
			AddButtonRow("Dummy motion", ERowKind::Toggle, { ButtonSpec{ "Moving", EAnimatrixAction::ToggleDummyMotion } });
			cstr dummyNames[3] = { "Target", "Entry", "Eyes" };
			for (int32 i = 0; i < 3; i++)
			{
				weaponTexts[11 + i] = &AddReadOnly(dummyNames[i]);
			}
			// Parries and hits: the tally of each fighter, and her defence
			weaponTexts[14] = &AddReadOnly("Score");
			weaponTexts[15] = &AddReadOnly("Defence");
			weaponTexts[16] = &AddReadOnly("Last");

			AddHeader("Combat debugger");
			{
				auto& valueCell = AddRow("Record", ERowKind::Toggle);
				auto& recBtn = AddButton(valueCell.Widget(), ButtonSpec{ "Rec", EAnimatrixAction::CombatRecordToggle }, 54);
				SetButtonColour(recBtn.Panel(), EGRSchemeColourSurface::BUTTON, RGBAb(156, 32, 32, 255), RGBAb(192, 42, 42, 255), RGBAb(228, 36, 36, 255), RGBAb(248, 56, 56, 255));
				SetButtonColour(recBtn.Panel(), EGRSchemeColourSurface::BUTTON_TEXT, RGBAb(255, 245, 245, 255), RGBAb(255, 255, 255, 255), RGBAb(255, 255, 255, 255), RGBAb(255, 255, 255, 255));
				recordButton = &recBtn;

				auto& snapBtn = AddButton(valueCell.Widget(), ButtonSpec{ "", EAnimatrixAction::CombatSnapshot }, 32);
				snapBtn.SetImagePath(CAMERA_ICON);
				snapshotButton = &snapBtn;

				auto& expBtn = AddButton(valueCell.Widget(), ButtonSpec{ "Buf v", EAnimatrixAction::CombatRecordExpandToggle }, 54);
				recordExpandButton = &expBtn;
			}
			{
				AddSlider("Log buffer", EAnimatrixSetting::CombatRecordBufferMB, 16.0, 1024.0, 16.0, 1.0, "%.0f MB");
				recordBufferRow = lastRow;
				recordBufferSlider = sliderCount > 0 ? &sliders[sliderCount - 1] : nullptr;
				if (recordBufferRow) recordBufferRow->Panel().SetCollapsed(true);
			}
			weaponTexts[29] = &AddReadOnly("Log");
			AddSlider("Time scale", EAnimatrixSetting::CombatTimeScale, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("Fighter 1 AI dt", EAnimatrixSetting::CombatIntentionInterval, 30.0, 300.0, 1.0, 0.001, "%.0f ms");
			AddSlider("Fighter 2 AI dt", EAnimatrixSetting::OpponentIntentionInterval, 30.0, 300.0, 1.0, 0.001, "%.0f ms");
			weaponTexts[17] = &AddReadOnly("F1 sense");
			weaponTexts[18] = &AddReadOnly("F1 choices");
			weaponTexts[19] = &AddReadOnly("F1 attack");
			weaponTexts[20] = &AddReadOnly("F1 state");
			weaponTexts[21] = &AddReadOnly("F1 feet");
			weaponTexts[22] = &AddReadOnly("F1 exch");
			weaponTexts[23] = &AddReadOnly("F2 sense");
			weaponTexts[24] = &AddReadOnly("F2 choices");
			weaponTexts[25] = &AddReadOnly("F2 attack");
			weaponTexts[26] = &AddReadOnly("F2 state");
			weaponTexts[27] = &AddReadOnly("F2 feet");
			weaponTexts[28] = &AddReadOnly("F2 exch");
			EndPage();
		}

		// Puts each combat fighter's clothing and armour over the whole telemetry of the track's stage, once a frame.
		// The combat stage fills only the clothing fields, so every other control, such as the model morph, keeps showing the track's values
		void MergeCombatApparel(const StageTelemetry& t)
		{
			if (mode != EAnimatrixMode::Weapons) return;
			for (int32 i = 0; i < 2; i++)
			{
				StageTelemetry& a = combatApparel[i];
				StageTelemetry merged = t;
				merged.showShirt = a.showShirt;
				merged.shirt = a.shirt;
				merged.showTrousers = a.showTrousers;
				merged.trousers = a.trousers;
				merged.showTights = a.showTights;
				merged.tights = a.tights;
				merged.showBodywear = a.showBodywear;
				merged.bodywear = a.bodywear;
				merged.showSoles = a.showSoles;
				merged.soles = a.soles;
				merged.armour = a.armour;
				merged.modelMorph = a.modelMorph;
				a = merged;
			}
		}

		// The telemetry whose clothing and armour a control shows: in the combat mode, that of the fighter whose group holds the control
		const StageTelemetry& ApparelTelemetry(int32 fighter, const StageTelemetry& t) const
		{
			if (mode != EAnimatrixMode::Weapons) return t;
			return combatApparel[fighter == 1 ? 1 : 0];
		}

		void SetCombatApparel(int32 fighter, const StageTelemetry& apparel) override
		{
			combatApparel[fighter == 1 ? 1 : 0] = apparel;
		}

		void UpdateWeaponsPage(const WeaponTelemetry& info) override
		{
			weaponShown = info;
			ApplyFighterGroupVisibility();
			char lines[WEAPON_LINES][160];
			bool hasError = info.error && *info.error;
			if (info.hasOpponent)
			{
				SafeFormat(lines[0], "%s %d/%d, opp %s %d/%d", info.weapon && *info.weapon ? info.weapon : "(none)", info.weaponIndex + 1, info.weaponCount, info.opponentWeapon && *info.opponentWeapon ? info.opponentWeapon : "(none)", info.opponentWeaponIndex + 1, info.weaponCount);
			}
			else
			{
				SafeFormat(lines[0], "%s  %d of %d", info.weapon && *info.weapon ? info.weapon : "(none)", info.weaponIndex + 1, info.weaponCount);
			}
			SafeFormat(lines[1], "%s  %d of %d", info.guard && *info.guard ? info.guard : "(none)", info.guardChoice + 1, info.guardChoices);
			SafeFormat(lines[2], "%s  %d of %d", info.swing && *info.swing ? info.swing : "(none)", info.swingChoice + 1, info.swingChoices);
			if (hasError)
			{
				SafeFormat(lines[3], "%s", info.error);
			}
			else
			{
				if (info.isDead) SafeFormat(lines[3], "dead, %s", info.isRagdollAsleep ? "at rest" : "falling");
				else if (info.isHitRagdoll) SafeFormat(lines[3], "hit ragdoll");
				else if (info.isKeyframeMode)
				{
					if (info.keyframeCount > 0 && info.keyframeIndex >= 0)
						SafeFormat(lines[3], "key %d/%d: %s  %.2f s", info.keyframeIndex + 1, info.keyframeCount, info.keyframeLabel && *info.keyframeLabel ? info.keyframeLabel : "key", info.swingSeconds);
					else
						SafeFormat(lines[3], "keyframes (no attack)");
				}
				else SafeFormat(lines[3], "%s  %.2f s", info.isSwinging ? SwingPhaseName(info.phase) : "guard", info.swingSeconds);
			}
			SafeFormat(lines[4], "%d  in %.3f m, left %.3f m", info.contacts, info.firstDepth, info.residualDepth);
			SafeFormat(lines[5], "%.3f m, %d hands on", info.gripGap, info.grips);
			SafeFormat(lines[6], "%.3f m above the floor", info.lowestPoint);
			if (info.isAI)
			{
				SafeFormat(lines[8], "%s, %s, %+.2f m", FootworkSetName(info.footwork), FighterMoveName(info.move), info.travel);
				SafeFormat(lines[10], "hips %+.1f deg, pelvis %.3f m", info.counterTurn.degrees, info.balanceShift);
			}
			else
			{
				SafeFormat(lines[8], "off");
				SafeFormat(lines[10], "-");
			}
			if (info.isPhysics)
			{
				SafeFormat(lines[9], "lag %.3f m, %d substeps%s", info.weaponLag, info.substeps, info.isMuscleLimited ? ", at limit" : "");
			}
			else
			{
				SafeFormat(lines[9], "off");
			}
			if (!info.hasDummy)
			{
				SafeFormat(lines[11], info.dummyMode == ESparringMode::Opponent ? "no opponent" : "no dummy");
				SafeFormat(lines[12], "-");
				SafeFormat(lines[13], "-");
			}
			else
			{
				if (info.isAttacking && info.attackSpot && *info.attackSpot)
				{
					SafeFormat(lines[11], "%s, %.2f m away", info.attackSpot, info.targetDistance);
				}
				else
				{
					SafeFormat(lines[11], "%s chest %.2f m away%s", info.dummyMode == ESparringMode::Opponent ? "opponent's" : "dummy's", info.targetDistance, info.dummyMode == ESparringMode::Dummy && info.isDummyMoving ? ", moving" : "");
				}
				if (info.isAttacking)
				{
					bool isClosing = info.approach == Dolls::Combat::EApproachPhase::Charging || info.approach == Dolls::Combat::EApproachPhase::StoppingCharge || info.approach == Dolls::Combat::EApproachPhase::Planting;
					if (isClosing) SafeFormat(lines[12], "charge, %s, %.2f m/s", Dolls::Combat::ApproachPhaseName(info.approach), info.chargeSpeed);
					else SafeFormat(lines[12], "%s attack, %d of %d", Dolls::Combat::AttackEntryName(info.entry), info.attacksInSequence, info.sequenceLength);
				}
				else if (!info.isAI)
				{
					SafeFormat(lines[12], "AI off");
				}
				else if (info.exchange == Dolls::Combat::EExchangePhase::Withdrawing)
				{
					SafeFormat(lines[12], "withdrawing after %d of %d", info.attacksInSequence, info.sequenceLength);
				}
				else if (info.waitRemaining > 0)
				{
					SafeFormat(lines[12], "waiting %.1f s, aggression %.2f", info.waitRemaining, info.aggression);
				}
				else
				{
					SafeFormat(lines[12], "ready, aggression %.2f", info.aggression);
				}
				SafeFormat(lines[13], "%s, %d picks", info.gazeSpot && *info.gazeSpot ? info.gazeSpot : "-", info.gazePicks);
			}
			// Hits, parries, failed parries and ripostes of each fighter
			auto& firstScore = info.score;
			if (info.hasOpponent)
			{
				auto& secondScore = info.opponentScore;
				SafeFormat(lines[14], "H/P/F/R  1: %d/%d/%d/%d  2: %d/%d/%d/%d", firstScore.hits, firstScore.parries, firstScore.failedParries, firstScore.ripostes, secondScore.hits, secondScore.parries, secondScore.failedParries, secondScore.ripostes);
			}
			else
			{
				SafeFormat(lines[14], "%d hits, %d parries, %d failed", firstScore.hits, firstScore.parries, firstScore.failedParries);
			}
			SafeFormat(lines[15], "%s, %s", Dolls::Combat::DefencePhaseName(info.defence), info.isGuardActive ? "guard active" : "no active guard");
			SafeFormat(lines[16], "%s", info.lastEvent && *info.lastEvent ? info.lastEvent : "-");
			auto formatFighterSense = [](char(&senseBuf)[160], char(&choiceBuf)[160], char(&attackBuf)[160], bool isPresent, const FighterSenseLog& log)
			{
				if (!isPresent)
				{
					SafeFormat(senseBuf, "no opponent");
					SafeFormat(choiceBuf, "-");
					SafeFormat(attackBuf, "-");
				}
				else if (log.updates == 0)
				{
					SafeFormat(senseBuf, "(not reached)");
					SafeFormat(choiceBuf, "-");
					SafeFormat(attackBuf, "-");
				}
				else
				{
					SafeFormat(senseBuf, "t %+.2f/%.2f busy:%d swg:%d #%llu", log.sense.travel, log.sense.maxTravel, log.sense.isFootworkBusy ? 1 : 0, log.sense.isSwinging ? 1 : 0, (unsigned long long)log.updates);
					if (log.decision.choice >= 0)
					{
						SafeFormat(choiceBuf, "swg:%d grd:%d -> %s[%d]", log.sense.swingChoices, log.sense.guardChoices, FighterMoveName(log.decision.move), log.decision.choice);
					}
					else
					{
						SafeFormat(choiceBuf, "swg:%d grd:%d -> %s", log.sense.swingChoices, log.sense.guardChoices, FighterMoveName(log.decision.move));
					}
					SafeFormat(attackBuf, "%s", log.attackResult[0] ? log.attackResult : "-");
				}
			};
			auto formatFighterState = [](char(&stateBuf)[160], char(&feetBuf)[160], char(&exchBuf)[160], bool isPresent, const FighterAttackStateLog& s)
			{
				if (!isPresent)
				{
					SafeFormat(stateBuf, "-");
					SafeFormat(feetBuf, "-");
					SafeFormat(exchBuf, "-");
					return;
				}
				SafeFormat(stateBuf, "atk:%d lnch:%d swg:%d wdr:%d", s.isAttacking ? 1 : 0, s.isAttackLaunched ? 1 : 0, s.isSwinging ? 1 : 0, s.isWithdrawing ? 1 : 0);
				SafeFormat(feetBuf, "busy:%d chg:%d brk:%d", s.isFootworkBusy ? 1 : 0, s.isCharging ? 1 : 0, s.isBraking ? 1 : 0);
				if (s.hasExchange)
				{
					SafeFormat(exchBuf, "%s may:%d uw:%d", Dolls::Combat::ExchangePhaseName(s.exchangePhase), s.mayStartAttack ? 1 : 0, s.isExchangeAttackUnderWay ? 1 : 0);
				}
				else
				{
					SafeFormat(exchBuf, "none");
				}
			};
			formatFighterSense(lines[17], lines[18], lines[19], true, info.fighterSense);
			formatFighterState(lines[20], lines[21], lines[22], true, info.fighterState);
			formatFighterSense(lines[23], lines[24], lines[25], info.hasOpponent, info.opponentSense);
			formatFighterState(lines[26], lines[27], lines[28], info.hasOpponent, info.opponentState);
			if (info.isRecording)
			{
				double usedMB = (double)info.recordBytesUsed / (1024.0 * 1024.0);
				double capMB = (double)info.recordBytesCapacity / (1024.0 * 1024.0);
				bool wrapped = info.totalRecordedFrames > (uint64)info.recordedFrames;
				SafeFormat(lines[29], "REC %df%s | %.1fs | %.1f/%.0f MB", info.recordedFrames, wrapped ? " (ring)" : "", info.recordedSeconds, usedMB, capMB);
			}
			else
			{
				SafeFormat(lines[29], "Idle (buffer %d MB)", info.recordBufferMB);
			}
			if (recordButton)
			{
				recordButton->SetTitle(info.isRecording ? "Stop" : "Rec");
				recordButton->SetPressedNoCallback(info.isRecording);
			}
			if (snapshotButton)
			{
				if (info.isRecording)
				{
					SetButtonColour(snapshotButton->Panel(), EGRSchemeColourSurface::BUTTON, RGBAb(54, 88, 128, 255), RGBAb(72, 114, 162, 255), RGBAb(44, 72, 108, 255), RGBAb(60, 96, 140, 255));
				}
				else
				{
					SetButtonColour(snapshotButton->Panel(), EGRSchemeColourSurface::BUTTON, RGBAb(34, 36, 42, 255), RGBAb(38, 40, 46, 255), RGBAb(34, 36, 42, 255), RGBAb(38, 40, 46, 255));
				}
			}
			if (recordBufferSlider && recordBufferSlider->slider && info.isRecording)
			{
				recordBufferSlider->slider->SetPosition((double)info.recordBufferMB);
			}
			for (int32 i = 0; i < WEAPON_LINES; i++)
			{
				if (i == 7) continue; // The keys, set once
				SetIfChanged(weaponTexts[i], weaponLines[i], lines[i]);
			}

			// The opponent's weapon row shows in the Opponent mode only, and Kill reads Revive while she is dead
			bool isOpponentMode = info.dummyMode == ESparringMode::Opponent;
			if (opponentWeaponRow && opponentWeaponRow->Panel().IsCollapsed() == isOpponentMode) opponentWeaponRow->Panel().SetCollapsed(!isOpponentMode);
			if (combatHairRows[1] && combatHairRows[1]->Panel().IsCollapsed() == isOpponentMode) combatHairRows[1]->Panel().SetCollapsed(!isOpponentMode);
			if (killButton && isKillTitleRevive != info.isDead)
			{
				killButton->SetTitle(info.isDead ? "Revive" : "Kill");
				isKillTitleRevive = info.isDead;
			}
		}

		// The Cloth mode: the wind, the cloth, the camera, and what the physics did
		void BuildClothPage()
		{
			BeginPage(EPanelTab::Cloth);
			AddHeader("Cloth: wool in the wind, and a tailored shirt");
			AddSlider("Wind speed", EAnimatrixSetting::WindSpeed, 0.0, 15.0, 0.1, 1.0, "%.1f m/s");
			AddSlider("Wind direction", EAnimatrixSetting::WindYaw, -180.0, 180.0, 1.0, 1.0, "%.0f deg");
			AddSlider("Gustiness", EAnimatrixSetting::Gustiness, 0.0, 1.0, 0.05, 1.0, "%.2f");
			AddButtonRow("Wind", ERowKind::Toggle, { ButtonSpec{ "Wind on", EAnimatrixAction::ToggleClothWind } });

			AddHeader("Fabric");
			AddSlider("Stiffness", EAnimatrixSetting::ClothStiffness, 0.0, 1.0, 0.05, 1.0, "%.2f");
			AddSlider("Damping", EAnimatrixSetting::ClothDamping, 0.0, 2.0, 0.05, 1.0, "%.2f /s");
			AddButtonRow("Cloth", ERowKind::Choice, { ButtonSpec{ "Reset cloth", EAnimatrixAction::ClothReset }, ButtonSpec{ "Reset view", EAnimatrixAction::ClothViewReset } });

			AddHeader("Tailoring");
			AddButtonRow("Show", ERowKind::Toggle, { ButtonSpec{ "Doll", EAnimatrixAction::ToggleClothDoll }, ButtonSpec{ "Wireframe", EAnimatrixAction::ToggleClothWireframe } });

			AddHeader("Physics");
			cstr names[CLOTH_LINES] = { "Material", "Grid", "Wind now", "Motion", "Stretch", "CPU", "Doll", "Shirt", "Keys" };
			for (int32 i = 0; i < CLOTH_LINES; i++)
			{
				clothTexts[i] = &AddReadOnly(names[i]);
			}
			clothTexts[8]->SetText("Right drag looks about, WASD flies, Up/Down rise and fall, wheel moves along the view. Space resets the cloths, R resets the view");
			EndPage();
		}

		void UpdateApparelProfile() override
		{
			Apparel::ApparelProfileSnapshot snapshot;
			Apparel::GetApparelProfile(OUT snapshot);
			for (int32 i = 0; i < apparelProfileRowCount; i++)
			{
				const ApparelProfileRow& row = apparelProfileRows[i];
				int32 slot = (int32)row.slot;
				float ms = 0.0f;
				if (row.slot == Apparel::EApparelProfileSlot::Count) ms = snapshot.solveMs;
				else if (slot >= 0 && slot < (int32)Apparel::EApparelProfileSlot::Count) ms = row.isLastBuild ? snapshot.lastMs[slot] : snapshot.slotMs[slot];
				char line[64];
				char withCounts[96];
				int32 calls = (slot >= 0 && slot < (int32)Apparel::EApparelProfileSlot::Count) ? snapshot.lastCalls[slot] : 0;
				int32 count = (slot >= 0 && slot < (int32)Apparel::EApparelProfileSlot::Count) ? snapshot.lastCount[slot] : 0;
				if (ms >= 1000.0f) SafeFormat(line, "%.2f s", 0.001f * ms);
				else SafeFormat(line, "%.2f ms", ms);
				cstr shown = line;
				if ((row.isLastBuild || row.slot == Apparel::EApparelProfileSlot::Mail) && (calls > 1 || count > 0))
				{
					// x is how many times the step ran in the last run, n the work it counted, such as settle frames
					if (calls > 1 && count > 0) SafeFormat(withCounts, "%s  x%d  n%d", line, calls, count);
					else if (calls > 1) SafeFormat(withCounts, "%s  x%d", line, calls);
					else SafeFormat(withCounts, "%s  n%d", line, count);
					shown = withCounts;
				}
				SetIfChanged(apparelProfileTexts[i], apparelProfileLines[i], shown);
			}
		}

		void UpdateClothPage(const ClothTelemetry& info) override
		{
			clothShown = info;
			char lines[CLOTH_LINES][160];
			SafeFormat(lines[0], "%s%s", info.isTextured ? "" : "(flat) ", info.material && *info.material ? info.material : "-");
			SafeFormat(lines[1], "%d particles, %d links, %d tris", info.particles, info.links, info.triangles);
			SafeFormat(lines[2], "%.1f m/s%s", info.gustNow, info.isWindOn ? "" : " (wind off)");
			SafeFormat(lines[3], "fastest %.2f m/s, %.3f J", info.maxSpeed, info.kineticEnergy);
			SafeFormat(lines[4], "%.1f%% at most", 100.0f * info.maxStretch);
			SafeFormat(lines[5], "sim %.2f ms (%d substeps), mesh %.2f ms", info.simulationMs, info.substeps, info.meshMs);
			SafeFormat(lines[6], "%s", info.isDollShown ? (info.doll && *info.doll ? info.doll : "-") : "hidden");
			if (info.hasShirt)
			{
				SafeFormat(lines[7], "%s, %d links, stretch %.1f%%, sim %.2f ms, mesh %.2f ms", info.shirt, info.shirtLinks, 100.0f * info.shirtMaxStretch, info.shirtSimulationMs, info.shirtMeshMs);
			}
			else
			{
				SafeFormat(lines[7], "%s", info.isShirtOn && info.shirt && *info.shirt ? info.shirt : "off");
			}
			lines[8][0] = 0;
			for (int32 i = 0; i < CLOTH_LINES; i++)
			{
				if (i == 8) continue; // The keys, set once
				SetIfChanged(clothTexts[i], clothLines[i], lines[i]);
			}
		}

		void BuildShoeDesignPage()
		{
			BeginPage(EPanelTab::ShoeDesign);
			AddHeader("Shoe Design");
			AddButtonRow("Camera", ERowKind::Choice, { ButtonSpec{ "Reset view", EAnimatrixAction::ShoeViewReset } });

			AddHeader("Lower Leg");
			AddComboRow("Leg view", {
				ButtonSpec{ "Opaque", EAnimatrixAction::ShoeLegOpaque },
				ButtonSpec{ "Trans", EAnimatrixAction::ShoeLegTranslucent },
				ButtonSpec{ "Tr+Wire", EAnimatrixAction::ShoeLegTranslucentWire },
				ButtonSpec{ "Wire", EAnimatrixAction::ShoeLegWireframe },
				ButtonSpec{ "Hide", EAnimatrixAction::ShoeLegHidden }
			});
			AddButtonRow("Skeleton", ERowKind::Toggle, { ButtonSpec{ "Inner bones", EAnimatrixAction::ToggleShoeBones } });
			AddSlider("Foot bend", EAnimatrixSetting::ShoeFootBend, -50.0, 30.0, 1.0, 1.0, "%+.0f deg");

			AddHeader("Inspect");
			AddButtonRow("Overlays", ERowKind::Toggle, {
				ButtonSpec{ "Wireframe", EAnimatrixAction::ToggleShoeWireOverlay },
				ButtonSpec{ "Normals", EAnimatrixAction::ToggleShoeNormals },
				ButtonSpec{ "Winding", EAnimatrixAction::ToggleShoeWinding }
			});
			AddButtonRow("All layers", ERowKind::Choice, {
				ButtonSpec{ "Opaque", EAnimatrixAction::ShoeLayersAllOpaque },
				ButtonSpec{ "Trans", EAnimatrixAction::ShoeLayersAllTranslucent },
				ButtonSpec{ "Wire", EAnimatrixAction::ShoeLayersAllWireframe }
			});

			AddHeader("Shoe Layers (click to cycle)");
			const EAnimatrixAction layerActions[(int32)Apparel::EShoeLayer::Count] = {
				EAnimatrixAction::ShoeLayerCycleSole,
				EAnimatrixAction::ShoeLayerCycleUpperOuter,
				EAnimatrixAction::ShoeLayerCycleUpperInner,
				EAnimatrixAction::ShoeLayerCycleRimCaps,
				EAnimatrixAction::ShoeLayerCycleCollarRim,
				EAnimatrixAction::ShoeLayerCycleQuarterWalls
			};
			for (int32 i = 0; i < (int32)Apparel::EShoeLayer::Count; i++)
			{
				cstr name = Apparel::ShoeLayerName((Apparel::EShoeLayer)i);
				auto& valueCell = AddRow(name, ERowKind::Choice);
				AddButton(valueCell.Widget(), ButtonSpec{ "Cycle", layerActions[i] }, 64);
				shoeLayerTexts[i] = &AddText(valueCell.Widget(), "-", fontId, TEXT_INDENT);
			}

			AddHeader("Mesh Painter");
			AddButtonRow("Tool", ERowKind::Choice, {
				ButtonSpec{ "Select", EAnimatrixAction::PainterModeSelect },
				ButtonSpec{ "Paint", EAnimatrixAction::PainterModePaint },
				ButtonSpec{ "Clear", EAnimatrixAction::PainterClearAll }
			});
			AddComboRow("Fill", {
				ButtonSpec{ "Tri", EAnimatrixAction::PainterFillTriangle },
				ButtonSpec{ "Quad", EAnimatrixAction::PainterFillQuad },
				ButtonSpec{ "Ring", EAnimatrixAction::PainterFillRing },
				ButtonSpec{ "Col", EAnimatrixAction::PainterFillColumn }
			});
			AddColourRow("Paint colour", 8, nullptr, EAnimatrixAction::None);
			shoePaintText = &AddReadOnly("Painted");

			AddHeader("Shoe Generation");
			AddShoeGenerationControls(6, 7);

			AddHeader("Mesh Diagnostics");
			cstr diagNames[SHOE_DESIGN_LINES] = { "Totals", "Winding", "Sole lift", "Leg / Bones", "Keys" };
			for (int32 i = 0; i < SHOE_DESIGN_LINES; i++)
			{
				shoeDesignTexts[i] = &AddReadOnly(diagNames[i]);
			}
			shoeDesignTexts[4]->SetText("Right drag look, WASD fly, Y/Shift, R reset");
			AddHeader("Picked Triangle");
			cstr pickNames[SHOE_PICK_LINES] = { "Triangle", "Layer", "Normal" };
			for (int32 i = 0; i < SHOE_PICK_LINES; i++)
			{
				shoePickTexts[i] = &AddReadOnly(pickNames[i]);
			}
			EndPage();
		}

		void UpdateShoeDesignPage(const ShoeDesignTelemetry& info) override
		{
			shoeDesignShown = info;
			char lines[SHOE_DESIGN_LINES][160];
			SafeFormat(lines[0], "%d tris, %d verts", info.diagnostics.totalTriangles, info.diagnostics.totalVertices);
			SafeFormat(lines[1], "out %d, in %d, degen %d", info.diagnostics.outwardWoundCount, info.diagnostics.inwardWoundCount, info.diagnostics.degenerateCount);
			SafeFormat(lines[2], "%.3f m", info.soleLift);
			SafeFormat(lines[3], "%s, bones %s", Apparel::LegDisplayModeName(info.legMode), info.showBones ? "on" : "off");
			lines[4][0] = 0;
			for (int32 i = 0; i < SHOE_DESIGN_LINES; i++)
			{
				if (i == 4) continue;
				SetIfChanged(shoeDesignTexts[i], shoeDesignLines[i], lines[i]);
			}
			// The triangle picked by a clean left click in the viewport, which is outlined there
			char pick[SHOE_PICK_LINES][160];
			const auto& pk = info.pick;
			if (pk.hit)
			{
				SafeFormat(pick[0], "#%d, %s foot", pk.triangleIndex, pk.footSide == 1 ? "Right" : "Left");
				SafeFormat(pick[1], "%s #%d", Apparel::ShoeLayerName(pk.layer), pk.layerTriangleIndex);
				SafeFormat(pick[2], "%s (%.2f, %.2f, %.2f)", pk.isDegenerate ? "Degenerate" : pk.isOutwardWound ? "Outward" : "Inward", pk.faceNormal.x, pk.faceNormal.y, pk.faceNormal.z);
			}
			else
			{
				SafeFormat(pick[0], "Click shoe to pick");
				SafeFormat(pick[1], "-");
				SafeFormat(pick[2], "-");
			}
			for (int32 i = 0; i < SHOE_PICK_LINES; i++)
			{
				SetIfChanged(shoePickTexts[i], shoePickLines[i], pick[i]);
			}
			
			for (int32 i = 0; i < (int32)Apparel::EShoeLayer::Count; i++)
			{
				char buf[128];
				const auto& ls = info.diagnostics.layers[i];
				SafeFormat(buf, "%s (%d tris, in:%d)", Apparel::ShoeLayerRenderModeName(info.layerModes[i]), ls.triangleCount, ls.inwardWoundCount);
				SetIfChanged(shoeLayerTexts[i], shoeLayerLines[i], buf);
			}
			if (shoePaintText)
			{
				char pbuf[160];
				SafeFormat(pbuf, "%d tris (%s)", info.paintedTriangleCount, info.paintMode ? "L-hold paint, M-click default" : "Select mode");
				SetIfChanged(shoePaintText, shoePaintLine, pbuf);
			}
		}

		void BuildGarmentDesignPage(EPanelTab tab, Apparel::EGarmentStudioKind kind)
		{
			int32 k = (int32)kind;
			bool hasShirt = (kind == Apparel::EGarmentStudioKind::Shirt || kind == Apparel::EGarmentStudioKind::Outfit);
			bool hasTrousers = (kind == Apparel::EGarmentStudioKind::Trousers || kind == Apparel::EGarmentStudioKind::Outfit);
			bool hasTights = (kind == Apparel::EGarmentStudioKind::Tights);
			bool hasBodywear = (kind == Apparel::EGarmentStudioKind::Bodywear);

			BeginPage(tab);
			AddHeader(Apparel::GarmentStudioKindName(kind));
			AddButtonRow("Camera", ERowKind::Choice, { ButtonSpec{ "Reset view", EAnimatrixAction::GarmentViewReset } });

			AddHeader("Doll Body");
			AddComboRow("Body view", {
				ButtonSpec{ "Opaque", EAnimatrixAction::GarmentBodyOpaque },
				ButtonSpec{ "Trans", EAnimatrixAction::GarmentBodyTranslucent },
				ButtonSpec{ "Tr+Wire", EAnimatrixAction::GarmentBodyTranslucentWire },
				ButtonSpec{ "Wire", EAnimatrixAction::GarmentBodyWireframe },
				ButtonSpec{ "Hide", EAnimatrixAction::GarmentBodyHidden }
			});
			AddButtonRow("Skeleton", ERowKind::Toggle, { ButtonSpec{ "Inner bones", EAnimatrixAction::ToggleGarmentBones } });

			AddHeader("Inspect");
			if (hasShirt)
			{
				AddButtonRow("Overlays", ERowKind::Toggle, {
					ButtonSpec{ "Wire", EAnimatrixAction::ToggleGarmentWireOverlay },
					ButtonSpec{ "Normals", EAnimatrixAction::ToggleGarmentNormals },
					ButtonSpec{ "Winding", EAnimatrixAction::ToggleGarmentWinding },
					ButtonSpec{ "Seams", EAnimatrixAction::ToggleGarmentSeams }
				});
			}
			else
			{
				AddButtonRow("Overlays", ERowKind::Toggle, {
					ButtonSpec{ "Wireframe", EAnimatrixAction::ToggleGarmentWireOverlay },
					ButtonSpec{ "Normals", EAnimatrixAction::ToggleGarmentNormals },
					ButtonSpec{ "Winding", EAnimatrixAction::ToggleGarmentWinding }
				});
			}
			AddButtonRow("All layers", ERowKind::Choice, {
				ButtonSpec{ "Opaque", EAnimatrixAction::GarmentLayersAllOpaque },
				ButtonSpec{ "Trans", EAnimatrixAction::GarmentLayersAllTranslucent },
				ButtonSpec{ "Wire", EAnimatrixAction::GarmentLayersAllWireframe }
			});

			AddHeader("Garment Layers (click to cycle)");
			const EAnimatrixAction layerActions[(int32)Apparel::EGarmentLayer::Count] = {
				EAnimatrixAction::GarmentLayerCycleBodice,
				EAnimatrixAction::GarmentLayerCycleSleeves,
				EAnimatrixAction::GarmentLayerCycleCuffs,
				EAnimatrixAction::GarmentLayerCycleCollar,
				EAnimatrixAction::GarmentLayerCycleTrousers,
				EAnimatrixAction::GarmentLayerCycleTightsWaistband,
				EAnimatrixAction::GarmentLayerCycleTightsBrief,
				EAnimatrixAction::GarmentLayerCycleTightsLegs,
				EAnimatrixAction::GarmentLayerCycleBodywearFabric
			};
			for (int32 i = 0; i < (int32)Apparel::EGarmentLayer::Count; i++)
			{
				Apparel::EGarmentLayer layer = (Apparel::EGarmentLayer)i;
				bool isTightsL = (layer == Apparel::EGarmentLayer::TightsWaistband || layer == Apparel::EGarmentLayer::TightsBrief || layer == Apparel::EGarmentLayer::TightsLegs);
				bool isBodywearL = (layer == Apparel::EGarmentLayer::BodywearFabric);
				bool relevant = isBodywearL ? hasBodywear : isTightsL ? hasTights : (layer == Apparel::EGarmentLayer::Trousers) ? hasTrousers : hasShirt;
				if (!relevant) continue;
				auto& valueCell = AddRow(Apparel::GarmentLayerName(layer), ERowKind::Choice);
				AddButton(valueCell.Widget(), ButtonSpec{ "Cycle", layerActions[i] }, 64);
				garmentLayerTexts[k][i] = &AddText(valueCell.Widget(), "-", fontId, TEXT_INDENT);
			}

			if (hasTights)
			{
				AddHeader("Mesh Painter");
				AddButtonRow("Tool", ERowKind::Choice, {
					ButtonSpec{ "Select", EAnimatrixAction::PainterModeSelect },
					ButtonSpec{ "Paint", EAnimatrixAction::PainterModePaint },
					ButtonSpec{ "Clear", EAnimatrixAction::PainterClearAll }
				});
				AddComboRow("Fill", {
					ButtonSpec{ "Tri", EAnimatrixAction::PainterFillTriangle },
					ButtonSpec{ "Quad", EAnimatrixAction::PainterFillQuad },
					ButtonSpec{ "Ring", EAnimatrixAction::PainterFillRing },
					ButtonSpec{ "Col", EAnimatrixAction::PainterFillColumn }
				});
				AddColourRow("Paint colour", 11, nullptr, EAnimatrixAction::None);
				tightsPaintText = &AddReadOnly("Painted");

				AddHeader("Tights Generation");
				AddTightsGenerationControls(10);
			}

			if (hasBodywear)
			{
				AddHeader("Mesh Painter");
				AddButtonRow("Tool", ERowKind::Choice, {
					ButtonSpec{ "Select", EAnimatrixAction::PainterModeSelect },
					ButtonSpec{ "Paint", EAnimatrixAction::PainterModePaint },
					ButtonSpec{ "Clear", EAnimatrixAction::PainterClearAll }
				});
				AddComboRow("Fill", {
					ButtonSpec{ "Tri", EAnimatrixAction::PainterFillTriangle },
					ButtonSpec{ "Quad", EAnimatrixAction::PainterFillQuad },
					ButtonSpec{ "Ring", EAnimatrixAction::PainterFillRing },
					ButtonSpec{ "Col", EAnimatrixAction::PainterFillColumn }
				});
				AddColourRow("Paint colour", 14, nullptr, EAnimatrixAction::None);
				bodywearPaintText = &AddReadOnly("Painted");

				AddHeader("Bodywear Generation");
				AddBodywearGenerationControls(13, 16, 18);
			}

			AddHeader("Mesh Diagnostics");
			cstr diagNames[GARMENT_DESIGN_LINES] = { "Totals", "Winding", "Layering", "Body / Bones", "Keys" };
			for (int32 i = 0; i < GARMENT_DESIGN_LINES; i++)
			{
				garmentDesignTexts[k][i] = &AddReadOnly(diagNames[i]);
			}
			garmentDesignTexts[k][4]->SetText("Right drag look, WASD fly, Y/Shift, R reset");

			if (hasShirt)
			{
				AddHeader("Shirt Cut & Boning");
				AddComboRow("Front", {
					ButtonSpec{ "Closed", EAnimatrixAction::ShirtFrontClosed },
					ButtonSpec{ "Open", EAnimatrixAction::ShirtFrontOpen }
				});
				AddComboRow("Pattern", {
					ButtonSpec{ "None", EAnimatrixAction::ShirtBoningNone },
					ButtonSpec{ "Seams", EAnimatrixAction::ShirtBoningSeams },
					ButtonSpec{ "Princess", EAnimatrixAction::ShirtBoningPrincess },
					ButtonSpec{ "Horiz", EAnimatrixAction::ShirtBoningHorizontal },
					ButtonSpec{ "Chev", EAnimatrixAction::ShirtBoningChevron },
					ButtonSpec{ "Diam", EAnimatrixAction::ShirtBoningDiamond }
				});
				AddSlider("Boning stiff", EAnimatrixSetting::ShirtBoningStiffness, 0.0, 1.0, 0.05, 1.0, "%.2f");
				AddSlider("Seam depth", EAnimatrixSetting::ShirtSeamDepth, 0.0, 6.0, 0.25, 0.001, "%.1f mm");
			}

			AddHeader("Picked Triangle");
			cstr pickNames[GARMENT_PICK_LINES] = { "Triangle", "Layer", "Normal" };
			for (int32 i = 0; i < GARMENT_PICK_LINES; i++)
			{
				garmentPickTexts[k][i] = &AddReadOnly(pickNames[i]);
			}
			EndPage();
		}

		void UpdateGarmentDesignPage(Apparel::EGarmentStudioKind kind, const GarmentDesignTelemetry& info) override
		{
			int32 k = (int32)kind;
			if (k < 0 || k >= GARMENT_STUDIO_COUNT) return;
			garmentDesignShown[k] = info;

			char lines[GARMENT_DESIGN_LINES][160];
			if (kind == Apparel::EGarmentStudioKind::Outfit)
			{
				SafeFormat(lines[0], "%d tris (S:%d T:%d)", info.diagnostics.totalTriangles, info.diagnostics.shirtTriangles, info.diagnostics.trousersTriangles);
			}
			else
			{
				SafeFormat(lines[0], "%d tris, %d verts", info.diagnostics.totalTriangles, info.diagnostics.totalVertices);
			}
			SafeFormat(lines[1], "out %d, in %d, degen %d", info.diagnostics.outwardWoundCount, info.diagnostics.inwardWoundCount, info.diagnostics.degenerateCount);
			if (kind == Apparel::EGarmentStudioKind::Shirt)
			{
				SafeFormat(lines[2], "seams %d, pins %d", info.diagnostics.seamEdgeCount, info.diagnostics.pinnedParticleCount);
			}
			else if (kind == Apparel::EGarmentStudioKind::Trousers || kind == Apparel::EGarmentStudioKind::Tights)
			{
				SafeFormat(lines[2], "waist %.3f m", info.diagnostics.waistHeight);
			}
			else if (kind == Apparel::EGarmentStudioKind::Bodywear)
			{
				SafeFormat(lines[2], "%s, top %.3f m", Apparel::BodywearStyleName(info.bodywear.style), info.diagnostics.waistHeight);
			}
			else
			{
				SafeFormat(lines[2], "%s, waist %.3f m", info.diagnostics.isTucked ? "Tucked" : "Untucked", info.diagnostics.waistHeight);
			}
			SafeFormat(lines[3], "%s, bones %s", Apparel::LegDisplayModeName(info.bodyMode), info.showBones ? "on" : "off");
			lines[4][0] = 0;
			for (int32 i = 0; i < GARMENT_DESIGN_LINES; i++)
			{
				if (i == 4 || !garmentDesignTexts[k][i]) continue;
				SetIfChanged(garmentDesignTexts[k][i], garmentDesignLines[k][i], lines[i]);
			}

			char pick[GARMENT_PICK_LINES][160];
			const auto& pk = info.pick;
			if (pk.hit)
			{
				SafeFormat(pick[0], "#%d (%s)", pk.triangleIndex, kind == Apparel::EGarmentStudioKind::Tights ? "Tights" : pk.layer == Apparel::EGarmentLayer::Trousers ? "Trousers" : "Shirt");
				SafeFormat(pick[1], "%s #%d", Apparel::GarmentLayerName(pk.layer), pk.layerTriangleIndex);
				SafeFormat(pick[2], "%s (%.2f, %.2f, %.2f)", pk.isDegenerate ? "Degenerate" : pk.isOutwardWound ? "Outward" : "Inward", pk.faceNormal.x, pk.faceNormal.y, pk.faceNormal.z);
			}
			else
			{
				SafeFormat(pick[0], "Click garment to pick");
				SafeFormat(pick[1], "-");
				SafeFormat(pick[2], "-");
			}
			for (int32 i = 0; i < GARMENT_PICK_LINES; i++)
			{
				if (garmentPickTexts[k][i]) SetIfChanged(garmentPickTexts[k][i], garmentPickLines[k][i], pick[i]);
			}

			for (int32 i = 0; i < (int32)Apparel::EGarmentLayer::Count; i++)
			{
				if (!garmentLayerTexts[k][i]) continue;
				char buf[128];
				const auto& ls = info.diagnostics.layers[i];
				SafeFormat(buf, "%s (%d tris, in:%d)", Apparel::ShoeLayerRenderModeName(info.layerModes[i]), ls.triangleCount, ls.inwardWoundCount);
				SetIfChanged(garmentLayerTexts[k][i], garmentLayerLines[k][i], buf);
			}
			if (kind == Apparel::EGarmentStudioKind::Tights && tightsPaintText)
			{
				char pbuf[160];
				SafeFormat(pbuf, "%d tris (%s)", info.paintedTriangleCount, info.paintMode ? "L-hold paint, M-click default" : "Select mode");
				SetIfChanged(tightsPaintText, tightsPaintLine, pbuf);
			}
			if (kind == Apparel::EGarmentStudioKind::Bodywear && bodywearPaintText)
			{
				char pbuf[160];
				SafeFormat(pbuf, "%d tris (%s)", info.paintedTriangleCount, info.paintMode ? "L-hold paint, M-click default" : "Select mode");
				SetIfChanged(bodywearPaintText, bodywearPaintLine, pbuf);
			}
		}

		void BuildHairCardPanel()
		{
			hairCardPanel = &CreateDivision(frame->ClientArea().Widget());
			hairCardPanel->Panel().SetDesc("Animatrix-HairCard");
			hairCardPanel->Panel().SetConstantWidth(CLOTHING_PANEL_WIDTH).SetConstantHeight(600).SetLayoutDirection(ELayoutDirection::TopToBottom);
			hairCardPanel->Panel().Set(GRAnchorPadding{ PANEL_PADDING, PANEL_PADDING, PANEL_PADDING, PANEL_PADDING });
			ApplySkin(hairCardPanel->Panel());
			rowParent = &hairCardPanel->Widget();

			{
				auto& titleRow = AddRowDivision(TITLE_HEIGHT);
				AddText(titleRow.Widget(), "Hair Card (256x2048)", fontId, TEXT_INDENT);
			}

			AddHeader("Colours");
			AddColourRow("Root", 25, nullptr, EAnimatrixAction::None);
			AddColourRow("Tip", 26, nullptr, EAnimatrixAction::None);
			AddColourRow("Variation", 27, nullptr, EAnimatrixAction::None);

			AddHeader("Strands");
			AddSlider("Strands", EAnimatrixSetting::HairStrandCount, 20.0, 256.0, 1.0, 1.0, "%.0f");
			AddSlider("Length", EAnimatrixSetting::HairLength, 0.10, 1.00, 0.01, 1.0, "%.2f");
			AddSlider("Tangle chance", EAnimatrixSetting::HairTangleChance, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("Tangle amount", EAnimatrixSetting::HairTangleAmount, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("Seed", EAnimatrixSetting::HairSeed, 1.0, 999.0, 1.0, 1.0, "%.0f");

			AddHeader("Preview");
			AddComboRow("Map", {
				ButtonSpec{ "Colour", EAnimatrixAction::HairPreviewColour },
				ButtonSpec{ "Normal", EAnimatrixAction::HairPreviewNormal },
				ButtonSpec{ "Gloss", EAnimatrixAction::HairPreviewGloss },
				ButtonSpec{ "AO", EAnimatrixAction::HairPreviewAO },
				ButtonSpec{ "Tangent", EAnimatrixAction::HairPreviewTangent }
			});


			hairStripPreviewBox = &CreateDivision(hairCardPanel->Widget());
			hairStripPreviewBox->Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			MakeBackgroundTransparent(hairStripPreviewBox->Panel());

			rowParent = nullptr;
			hairCardPanel->Panel().SetCollapsed(true);
		}

		void BuildHairBraidPanel()
		{
			hairBraidPanel = &CreateDivision(frame->ClientArea().Widget());
			hairBraidPanel->Panel().SetDesc("Animatrix-HairBraid");
			hairBraidPanel->Panel().SetConstantWidth(CLOTHING_PANEL_WIDTH).SetConstantHeight(600).SetLayoutDirection(ELayoutDirection::TopToBottom);
			hairBraidPanel->Panel().Set(GRAnchorPadding{ PANEL_PADDING, PANEL_PADDING, PANEL_PADDING, PANEL_PADDING });
			ApplySkin(hairBraidPanel->Panel());
			rowParent = &hairBraidPanel->Widget();

			{
				auto& titleRow = AddRowDivision(TITLE_HEIGHT);
				AddText(titleRow.Widget(), "Braid Textures (512x512 GPU)", fontId, TEXT_INDENT);
			}

			hairBraidSourceText = &AddReadOnly("Live maps");
			AddComboRow("Channel", {
				ButtonSpec{ "RGB", EAnimatrixAction::HairBraidChannelRGB },
				ButtonSpec{ "R", EAnimatrixAction::HairBraidChannelR },
				ButtonSpec{ "G", EAnimatrixAction::HairBraidChannelG },
				ButtonSpec{ "B", EAnimatrixAction::HairBraidChannelB },
				ButtonSpec{ "A", EAnimatrixAction::HairBraidChannelA }
			});
			AddComboRow("View", {
				ButtonSpec{ "All (2x2)", EAnimatrixAction::HairBraidZoomAll },
				ButtonSpec{ "Colour (scales)", EAnimatrixAction::HairBraidZoomColour },
				ButtonSpec{ "Normal", EAnimatrixAction::HairBraidZoomNormal },
				ButtonSpec{ "SRMF", EAnimatrixAction::HairBraidZoomSRMF },
				ButtonSpec{ "Tangent", EAnimatrixAction::HairBraidZoomTangent }
			});
			hairBraidLegendText = &AddReadOnly("Channels");

			hairBraidPreviewBox = &CreateDivision(hairBraidPanel->Widget());
			hairBraidPreviewBox->Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
			MakeBackgroundTransparent(hairBraidPreviewBox->Panel());

			rowParent = nullptr;
			hairBraidPanel->Panel().SetCollapsed(true);
		}


		void BuildBraidEditorPage()
		{
			BeginPage(EPanelTab::BraidEditor);

			AddHeader("Interweave");
			AddComboRow("Pattern", {
				ButtonSpec{ "Plain 3-strand", EAnimatrixAction::BraidPatternPlain },
				ButtonSpec{ "4-strand round", EAnimatrixAction::BraidPatternRound4 },
				ButtonSpec{ "Fishtail", EAnimatrixAction::BraidPatternFishtail },
				ButtonSpec{ "Rope twist", EAnimatrixAction::BraidPatternRope }
			});
			AddSlider("Strands", EAnimatrixSetting::BraidStrandCount, 2.0, 8.0, 1.0, 1.0, "%.0f");
			AddSlider("Crossing pitch", EAnimatrixSetting::BraidCrossingPitch, 2.0, 25.0, 0.5, 0.01, "%.1f cm");
			AddSlider("Lateral spread", EAnimatrixSetting::BraidLateralSpread, 0.5, 8.0, 0.1, 0.01, "%.1f cm");
			AddSlider("Tube radius", EAnimatrixSetting::BraidTubeRadius, 0.3, 3.5, 0.05, 0.01, "%.2f cm");
			AddSlider("Taper", EAnimatrixSetting::BraidTaper, 0.0, 0.95, 0.01, 1.0, "%.2f");
			AddSlider("Tightness", EAnimatrixSetting::BraidTightness, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("Flatness", EAnimatrixSetting::BraidFlatness, 0.0, 1.0, 0.01, 1.0, "%.2f");
			AddSlider("Total length", EAnimatrixSetting::BraidTotalLength, 10.0, 120.0, 1.0, 0.01, "%.0f cm");

			AddHeader("Resolution");
			AddSlider("Length segs", EAnimatrixSetting::BraidLengthSegments, 16.0, 240.0, 4.0, 1.0, "%.0f");
			AddSlider("Radial segs", EAnimatrixSetting::BraidRadialSegments, 6.0, 24.0, 1.0, 1.0, "%.0f");

			AddHeader("Fibres");
			AddComboRow("View", {
				ButtonSpec{ "Tubes", EAnimatrixAction::BraidClearTexture },
				ButtonSpec{ "Fibres", EAnimatrixAction::BraidApplyTexture }
			});
			AddSlider("Fibres", EAnimatrixSetting::BraidFibreCount, 50.0, 5000.0, 50.0, 1.0, "%.0f");
			AddSlider("Strays", EAnimatrixSetting::BraidStrays, 0.0, 1.0, 0.05, 1.0, "%.2f");
			AddSlider("Clumps", EAnimatrixSetting::BraidClumps, 10.0, 20.0, 1.0, 1.0, "%.0f");
			AddSlider("Clump tightness", EAnimatrixSetting::BraidClumpTightness, 0.0, 1.0, 0.05, 1.0, "%.2f");

			AddHeader("Camera");
			AddButtonRow("View", ERowKind::Choice, {
				ButtonSpec{ "Reset view", EAnimatrixAction::BraidViewReset }
			});

			AddHeader("Profile");
			braidGeomText = &AddReadOnly("Mesh");
			braidPerfText = &AddReadOnly("Rebuild");
			braidFibreText = &AddReadOnly("Fibres");
			braidStatusText = &AddReadOnly("Status");

			EndPage();
		}

		void UpdateBraidPage(const BraidEditorTelemetry& info) override
		{
			braidShown = info;
			if (mode == EAnimatrixMode::BraidEditor)
			{
				hairShown.settings = info.cardSettings;
			}
			char geomBuf[96] = {};
			SafeFormat(geomBuf, "%d tris, %d verts", info.triangleCount, info.vertexCount);
			if (braidGeomText) SetIfChanged(braidGeomText, braidGeomLine, geomBuf);

			char perfBuf[96] = {};
			SafeFormat(perfBuf, "%.2f ms (%s)", info.lastRebuildMs, info.showFibres ? "fibres" : "tubes");
			if (braidPerfText) SetIfChanged(braidPerfText, braidPerfLine, perfBuf);

			char fibreBuf[96] = {};
			SafeFormat(fibreBuf, "%d fibres, %.2f ms", info.fibreCount, info.fibreBuildMs);
			if (braidFibreText) SetIfChanged(braidFibreText, braidFibreLine, fibreBuf);

			if (braidStatusText) SetIfChanged(braidStatusText, braidStatusLine, info.status.c_str());
		}

		void BuildAnalysisPage()
		{
			BeginPage(EPanelTab::Analysis);
			AddHeader("Combat analysis");
			{
				auto& valueCell = AddRow("Log", ERowKind::Choice);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(none)", -1);
				combo.SetSelection(0);
				analysisLogCombo = &combo;
			}
			AddButtonRow("Logs", ERowKind::Choice, { ButtonSpec{ "Refresh", EAnimatrixAction::AnalysisRefreshLogs }, ButtonSpec{ "Reset view", EAnimatrixAction::AnalysisResetView } });
			analysisTexts[0] = &AddReadOnly("Status");
			analysisTexts[1] = &AddReadOnly("Range");

			AddHeader("Playback");
			{
				auto& valueCell = AddRow("Control", ERowKind::Toggle);
				auto& playBtn = AddButton(valueCell.Widget(), ButtonSpec{ "Play", EAnimatrixAction::AnalysisPlayPause }, 62);
				analysisPlayButton = &playBtn;
				AddButton(valueCell.Widget(), ButtonSpec{ "< Step", EAnimatrixAction::AnalysisStepBack }, 56);
				AddButton(valueCell.Widget(), ButtonSpec{ "Step >", EAnimatrixAction::AnalysisStepForward }, 56);
			}
			AddSlider("Frame", EAnimatrixSetting::AnalysisScrubFrame, 0.0, 1.0, 1.0, 1.0, "%.0f");
			analysisScrubSlider = sliderCount > 0 ? &sliders[sliderCount - 1] : nullptr;
			AddSlider("Speed", EAnimatrixSetting::AnalysisSpeed, 0.05, 2.0, 0.05, 1.0, "x%.2f");

			AddHeader("Loop");
			AddButtonRow("Loop", ERowKind::Toggle, { ButtonSpec{ "Loop", EAnimatrixAction::AnalysisToggleLoop }, ButtonSpec{ "Save loop", EAnimatrixAction::AnalysisSaveLoop } });
			AddSlider("Loop start", EAnimatrixSetting::AnalysisLoopStart, 0.0, 1.0, 1.0, 1.0, "%.0f");
			analysisLoopStartSlider = sliderCount > 0 ? &sliders[sliderCount - 1] : nullptr;
			AddSlider("Loop end", EAnimatrixSetting::AnalysisLoopEnd, 0.0, 1.0, 1.0, 1.0, "%.0f");
			analysisLoopEndSlider = sliderCount > 0 ? &sliders[sliderCount - 1] : nullptr;

			AddHeader("Fighter 1");
			analysisTexts[2] = &AddReadOnly("F1 pose");
			analysisTexts[3] = &AddReadOnly("F1 AI");
			analysisTexts[4] = &AddReadOnly("F1 equip");

			AddHeader("Fighter 2");
			analysisTexts[5] = &AddReadOnly("F2 pose");
			analysisTexts[6] = &AddReadOnly("F2 AI");
			analysisTexts[7] = &AddReadOnly("F2 equip");
			EndPage();
		}

		void SetSavedCombatLogNames(const cstr* names, int32 count, int32 selectedIndex) override
		{
			if (!analysisLogCombo) return;
			analysisLogCombo->ClearItems();
			if (!names || count <= 0)
			{
				analysisLogCombo->AddItem("(none)", -1);
				analysisLogCombo->SetSelection(0);
				return;
			}
			for (int32 i = 0; i < count; ++i)
			{
				analysisLogCombo->AddItem(names[i] ? names[i] : "", i);
			}
			int32 sel = clamp(selectedIndex, 0, count - 1);
			analysisLogCombo->SetSelection(sel);
		}

		void UpdateAnalysisPage(const AnalysisTelemetry& info) override
		{
			analysisShown = info;
			int32 maxIdx = max(1, info.frameCount - 1);
			if (maxIdx != analysisSliderMaxFrame)
			{
				analysisSliderMaxFrame = maxIdx;
				if (analysisScrubSlider && analysisScrubSlider->slider) analysisScrubSlider->slider->SetRange(0.0, (double)maxIdx);
				if (analysisLoopStartSlider && analysisLoopStartSlider->slider) analysisLoopStartSlider->slider->SetRange(0.0, (double)maxIdx);
				if (analysisLoopEndSlider && analysisLoopEndSlider->slider) analysisLoopEndSlider->slider->SetRange(0.0, (double)maxIdx);
			}
			if (analysisPlayButton)
			{
				analysisPlayButton->SetTitle(info.isPlaying ? "Pause" : "Play");
				analysisPlayButton->SetPressedNoCallback(info.isPlaying);
			}

			char lines[ANALYSIS_LINES][160];
			for (int32 i = 0; i < ANALYSIS_LINES; ++i) lines[i][0] = 0;
			SafeFormat(lines[0], "%s", info.status[0] ? info.status : (info.isLoaded ? "Ready" : "Select a saved combat log"));
			if (info.isLoaded)
			{
				SafeFormat(lines[1], "Frame %llu (%d/%d) | %.2f/%.2fs | Loop %llu..%llu",
					(unsigned long long)info.currentFrameIndex, info.currentPos + 1, info.frameCount,
					info.currentTime, info.totalDuration,
					(unsigned long long)info.loopStartFrameIndex, (unsigned long long)info.loopEndFrameIndex);
				if (info.fighters[0].isPresent)
				{
					SafeFormat(lines[2], "%s", info.fighters[0].stateSummary);
					SafeFormat(lines[3], "%s", info.fighters[0].aiSummary);
					SafeFormat(lines[4], "%s", info.fighters[0].equipSummary);
				}
				else
				{
					SafeFormat(lines[2], "(not present)");
				}
				if (info.fighters[1].isPresent)
				{
					SafeFormat(lines[5], "%s", info.fighters[1].stateSummary);
					SafeFormat(lines[6], "%s", info.fighters[1].aiSummary);
					SafeFormat(lines[7], "%s", info.fighters[1].equipSummary);
				}
				else
				{
					SafeFormat(lines[5], "(no opponent)");
				}
			}
			else
			{
				SafeFormat(lines[1], "(no log loaded)");
			}

			for (int32 i = 0; i < ANALYSIS_LINES; ++i)
			{
				SetIfChanged(analysisTexts[i], analysisLines[i], lines[i]);
			}
		}

		void BuildHairEditorPage()
		{
			BeginPage(EPanelTab::HairEditor);
			AddHeader("Hair");
			AddButtonRow("Display", ERowKind::Toggle, {
				ButtonSpec{ "Show hair", EAnimatrixAction::HairToggleShow }
			});
			AddButtonRow("Cards", ERowKind::Choice, {
				ButtonSpec{ "Apply to hair cards", EAnimatrixAction::HairApplyCards }
			});

			AddHeader("Card editor");
			AddButtonRow("Card", ERowKind::Choice, {
				ButtonSpec{ "Add card", EAnimatrixAction::HairCardAdd },
				ButtonSpec{ "Remove", EAnimatrixAction::HairCardRemove }
			});
			AddSlider("Card length", EAnimatrixSetting::HairCardLength, 1.27, 45.0, 0.25, 0.01, "%.1f cm");
			AddSlider("Tip width", EAnimatrixSetting::HairCardTipWidth, 1.0, 18.0, 0.25, 0.01, "%.1f cm");
			hairCardSummaryText = &AddReadOnly("State");
			AddReadOnly("Keys").SetText("Arrows size, 1-9/Num curve, wheel rot");

			AddButtonRow("Hair tab", ERowKind::Choice, {
				ButtonSpec{ "Partings", EAnimatrixAction::HairTabPartings },
				ButtonSpec{ "Buns", EAnimatrixAction::HairTabBuns },
				ButtonSpec{ "Styles", EAnimatrixAction::HairTabStyles }
			});
			auto recordTabRow = [&](int32 tab)
			{
				if (lastRow && hairSubTabRowCount[tab] < MAX_HAIR_TAB_ROWS)
				{
					hairSubTabRows[tab][hairSubTabRowCount[tab]++] = lastRow;
				}
			};

			AddHeader("Partings"); recordTabRow(0);
			{
				auto& valueCell = AddRow("Parting", ERowKind::Choice);
			recordTabRow(0);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(none)", -1);
				combo.SetSelection(0);
				hairPartingCombo = &combo;
			}
			AddButtonRow("Manage", ERowKind::Choice, {
				ButtonSpec{ "New", EAnimatrixAction::HairPartingNew },
				ButtonSpec{ "Delete", EAnimatrixAction::HairPartingDelete },
				ButtonSpec{ "Up", EAnimatrixAction::HairPartingMoveUp },
				ButtonSpec{ "Down", EAnimatrixAction::HairPartingMoveDown }
			});
			recordTabRow(0);
			AddButtonRow("Mirror", ERowKind::Choice, {
				ButtonSpec{ "Mirror", EAnimatrixAction::HairPartingMirror },
				ButtonSpec{ "Show", EAnimatrixAction::HairPartingShow }
			});
			recordTabRow(0);
			auto addSideHeader = [&](cstr caption, RGBAb colour)
			{
				auto& row = AddRowDivision(HEADER_HEIGHT); if (hairSubTabRowCount[0] < MAX_HAIR_TAB_ROWS) hairSubTabRows[0][hairSubTabRowCount[0]++] = &row;
				SetColour(row.Panel(), EGRSchemeColourSurface::CONTAINER_BACKGROUND, STRIP_COLOUR);
				auto& text = AddText(row.Widget(), caption, boldFontId, TEXT_INDENT);
				SetColour(text.Panel(), EGRSchemeColourSurface::NAME_TEXT, colour);
			};
			auto rememberGenerate = [&](int32 side, EAnimatrixAction action)
			{
				for (int32 i = 0; i < buttonCount; i++)
				{
					if (buttonActions[i] == action) partingGenerateButton[side] = buttons[i];
				}
			};

			addSideHeader("Left", RGBAb(255, 64, 220, 255));
			AddButtonRow("Left cards", ERowKind::Choice, {
				ButtonSpec{ "Generate", EAnimatrixAction::HairPartingGenerateLeft },
				ButtonSpec{ "Clear", EAnimatrixAction::HairPartingClearLeft },
				ButtonSpec{ "Flow", EAnimatrixAction::HairPartingFlowLeft },
				ButtonSpec{ "No flow", EAnimatrixAction::HairPartingClearFlowLeft }
			});
			recordTabRow(0);
			rememberGenerate(0, EAnimatrixAction::HairPartingGenerateLeft);
			hairPartingSideStateText[0] = &AddReadOnly("Left state");
			recordTabRow(0);
			AddSlider("Cards / layer", EAnimatrixSetting::HairPartingCardsPerLayer, 1.0, 24.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);
			AddSlider("Layers", EAnimatrixSetting::HairPartingLayers, 1.0, 6.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);
			AddSlider("Layer space", EAnimatrixSetting::HairPartingLayerSpacing, 0.2, 3.0, 0.1, 0.01, "%.1f cm");
			recordTabRow(0);
			AddSlider("Fan angle", EAnimatrixSetting::HairPartingFanAngle, 0.0, 90.0, 1.0, 1.0, "%.0f deg");
			recordTabRow(0);
			AddSlider("Gather", EAnimatrixSetting::HairPartingGather, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			recordTabRow(0);
			AddSlider("Part length", EAnimatrixSetting::HairPartingLength, 1.27, 45.0, 0.25, 0.01, "%.1f cm");
			recordTabRow(0);
			AddSlider("Part width", EAnimatrixSetting::HairPartingTipWidth, 1.0, 18.0, 0.25, 0.01, "%.1f cm");
			recordTabRow(0);
			AddSlider("Part wave", EAnimatrixSetting::HairPartingLateral, 1.0, 9.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);
			AddSlider("Part curl", EAnimatrixSetting::HairPartingCurl, 1.0, 9.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);

			addSideHeader("Right", RGBAb(255, 168, 32, 255));
			AddButtonRow("Right cards", ERowKind::Choice, {
				ButtonSpec{ "Generate", EAnimatrixAction::HairPartingGenerateRight },
				ButtonSpec{ "Clear", EAnimatrixAction::HairPartingClearRight },
				ButtonSpec{ "Flow", EAnimatrixAction::HairPartingFlowRight },
				ButtonSpec{ "No flow", EAnimatrixAction::HairPartingClearFlowRight }
			});
			recordTabRow(0);
			rememberGenerate(1, EAnimatrixAction::HairPartingGenerateRight);
			hairPartingSideStateText[1] = &AddReadOnly("Right state");
			recordTabRow(0);
			AddSlider("Cards / layer", EAnimatrixSetting::HairPartingRightCardsPerLayer, 1.0, 24.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);
			AddSlider("Layers", EAnimatrixSetting::HairPartingRightLayers, 1.0, 6.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);
			AddSlider("Layer space", EAnimatrixSetting::HairPartingRightLayerSpacing, 0.2, 3.0, 0.1, 0.01, "%.1f cm");
			recordTabRow(0);
			AddSlider("Fan angle", EAnimatrixSetting::HairPartingRightFanAngle, 0.0, 90.0, 1.0, 1.0, "%.0f deg");
			recordTabRow(0);
			AddSlider("Gather", EAnimatrixSetting::HairPartingRightGather, 0.0, 100.0, 1.0, 0.01, "%.0f%%");
			recordTabRow(0);
			AddSlider("Part length", EAnimatrixSetting::HairPartingRightLength, 1.27, 45.0, 0.25, 0.01, "%.1f cm");
			recordTabRow(0);
			AddSlider("Part width", EAnimatrixSetting::HairPartingRightTipWidth, 1.0, 18.0, 0.25, 0.01, "%.1f cm");
			recordTabRow(0);
			AddSlider("Part wave", EAnimatrixSetting::HairPartingRightLateral, 1.0, 9.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);
			AddSlider("Part curl", EAnimatrixSetting::HairPartingRightCurl, 1.0, 9.0, 1.0, 1.0, "%.0f");
			recordTabRow(0);

			AddHeader("Parting debug");
			recordTabRow(0);
			for (int32 i = 0; i < HairPartingDebug::LINE_COUNT; ++i)
			{
				auto& debugRow = AddRowDivision(ROW_HEIGHT - 3);
				if (hairSubTabRowCount[0] < MAX_HAIR_TAB_ROWS) hairSubTabRows[0][hairSubTabRowCount[0]++] = &debugRow;
				debugRow.Panel().SetClipChildren(true);
				hairPartingDebugText[i] = &AddText(debugRow.Widget(), "", fontId, TEXT_INDENT);
			}

			// Tab 1: Buns
			AddHeader("Hair Buns"); recordTabRow(1);
			{
				auto& valueCell = AddRow("Bun", ERowKind::Choice); recordTabRow(1);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(none)", -1);
				combo.SetSelection(0);
				hairBunCombo = &combo;
			}
			AddButtonRow("Manage", ERowKind::Choice, {
				ButtonSpec{ "New", EAnimatrixAction::HairBunNew },
				ButtonSpec{ "Move", EAnimatrixAction::HairBunMove },
				ButtonSpec{ "Delete", EAnimatrixAction::HairBunDelete },
				ButtonSpec{ "Generate", EAnimatrixAction::HairBunGenerate }
			}); recordTabRow(1);
			AddComboRow("Shape", {
				ButtonSpec{ "Ring bun", EAnimatrixAction::HairBunShapeRing },
				ButtonSpec{ "Braided ponytail", EAnimatrixAction::HairBunShapePonytail }
			}); recordTabRow(1);
			hairBunStateText = &AddReadOnly("Bun state"); recordTabRow(1);
			AddSlider("Rings", EAnimatrixSetting::HairBunRings, 1.0, 8.0, 1.0, 1.0, "%.0f"); recordTabRow(1);
			AddSlider("Tube radius", EAnimatrixSetting::HairBunTubeRadius, 0.4, 5.0, 0.1, 0.01, "%.1f cm"); recordTabRow(1);
			AddSlider("Ring radius", EAnimatrixSetting::HairBunRadius, 1.0, 12.0, 0.25, 0.01, "%.1f cm"); recordTabRow(1);
			AddSlider("Height", EAnimatrixSetting::HairBunHeight, 1.0, 15.0, 0.25, 0.01, "%.1f cm"); recordTabRow(1);
			AddSlider("Twist", EAnimatrixSetting::HairBunTwist, -180.0, 180.0, 5.0, 1.0, "%.0f deg"); recordTabRow(1);
			AddSlider("Tilt", EAnimatrixSetting::HairBunTilt, -60.0, 60.0, 1.0, 1.0, "%.0f deg"); recordTabRow(1);
			AddSlider("Braid pitch", EAnimatrixSetting::HairBunBraidPitch, 0.8, 8.0, 0.1, 0.01, "%.1f cm"); recordTabRow(1);
			AddSlider("Depth", EAnimatrixSetting::HairBunDepth, 0.0, 2.0, 0.05, 1.0, "%.2f"); recordTabRow(1);
			AddSlider("Length", EAnimatrixSetting::HairTailLength, 5.0, 80.0, 1.0, 0.01, "%.0f cm"); recordTabRow(1);
			AddSlider("Root radius", EAnimatrixSetting::HairTailRootRadius, 0.5, 5.0, 0.1, 0.01, "%.1f cm"); recordTabRow(1);
			AddSlider("Tip radius", EAnimatrixSetting::HairTailTipRadius, 0.2, 4.0, 0.1, 0.01, "%.1f cm"); recordTabRow(1);
			AddSlider("Curve", EAnimatrixSetting::HairTailCurve, 0.0, 1.0, 0.05, 1.0, "%.2f"); recordTabRow(1);

			AddHeader("Bun Spec (SEXML)"); recordTabRow(1);
			{
				auto& valueCell = AddRow("Spec name", ERowKind::Scalar); recordTabRow(1);
				auto& edit = CreateEditBox(valueCell.Widget(), nullptr, 64, fontId);
				edit.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc("BunSpecName");
				GRAlignmentFlags align;
				align.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
				edit.SetAlignment(align, { TEXT_INDENT, 0 });
				edit.SetText("bun_001");
				hairBunSpecNameEdit = &edit;
			}
			{
				auto& valueCell = AddRow("Saved spec", ERowKind::Choice); recordTabRow(1);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(none)", -1);
				combo.SetSelection(0);
				hairBunSpecCombo = &combo;
			}
			AddButtonRow("Spec I/O", ERowKind::Choice, {
				ButtonSpec{ "Save spec", EAnimatrixAction::HairBunSpecSave },
				ButtonSpec{ "Load spec", EAnimatrixAction::HairBunSpecLoad }
			}); recordTabRow(1);

			// Tab 2: Save / Load Hairstyles
			AddHeader("Hairstyles (SEXML / Model)"); recordTabRow(2);
			{
				auto& valueCell = AddRow("Style name", ERowKind::Scalar); recordTabRow(2);
				auto& edit = CreateEditBox(valueCell.Widget(), nullptr, 64, fontId);
				edit.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc("HairStyleName");
				GRAlignmentFlags align;
				align.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
				edit.SetAlignment(align, { TEXT_INDENT, 0 });
				edit.SetText("style_001");
				hairStyleNameEdit = &edit;
			}
			AddButtonRow("Save", ERowKind::Choice, {
				ButtonSpec{ "Save SEXML", EAnimatrixAction::HairStyleSaveSEXML },
				ButtonSpec{ "Save model", EAnimatrixAction::HairStyleSaveModel }
			}); recordTabRow(2);
			{
				auto& valueCell = AddRow("Saved", ERowKind::Choice); recordTabRow(2);
				auto& combo = CreateComboBox(valueCell.Widget());
				combo.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
				combo.SetFont(fontId);
				combo.Subscribe(*this);
				combo.AddItem("(none)", -1);
				combo.SetSelection(0);
				hairStyleCombo = &combo;
			}
			AddButtonRow("Load", ERowKind::Choice, {
				ButtonSpec{ "Load", EAnimatrixAction::HairStyleLoad },
				ButtonSpec{ "Refresh", EAnimatrixAction::HairStyleRefresh },
				ButtonSpec{ "Clear view", EAnimatrixAction::HairStyleClearBaked }
			}); recordTabRow(2);
			hairStyleStateText = &AddReadOnly("Style"); recordTabRow(2);
			ApplyHairSubTabVisibility();

			AddHeader("View Angles");
			AddButtonRow("Cardinal", ERowKind::Choice, {
				ButtonSpec{ "Front", EAnimatrixAction::HairViewFront },
				ButtonSpec{ "Back", EAnimatrixAction::HairViewBack },
				ButtonSpec{ "Left", EAnimatrixAction::HairViewLeft },
				ButtonSpec{ "Right", EAnimatrixAction::HairViewRight }
			});
			AddButtonRow("Oblique", ERowKind::Choice, {
				ButtonSpec{ "3/4 F-L", EAnimatrixAction::HairViewFrontLeft },
				ButtonSpec{ "3/4 F-R", EAnimatrixAction::HairViewFrontRight },
				ButtonSpec{ "3/4 Rear", EAnimatrixAction::HairViewBackThreeQuarter },
				ButtonSpec{ "Top", EAnimatrixAction::HairViewTop }
			});
			AddReadOnly("Camera").SetText("WASD, E/Q up/dn, R-drag, wheel");
			EndPage();
		}

			void UpdateHairPage(const HairCardTelemetry& info) override
		{
			hairShown = info;
			if (hairBunCombo)
			{
				bool changed = (shownBunCount != info.bunCount);
				if (!changed)
				{
					int32 listed = min(info.bunCount, HairCardTelemetry::MAX_BUN_NAMES);
					for (int32 i = 0; i < listed; i++) if (shownBunIds[i] != info.bunIds[i]) { changed = true; break; }
				}
				if (changed)
				{
					shownBunCount = info.bunCount;
					hairBunCombo->ClearItems();
					hairBunCombo->AddItem("(none)", -1);
					int32 listed = min(info.bunCount, HairCardTelemetry::MAX_BUN_NAMES);
					for (int32 i = 0; i < listed; i++)
					{
						shownBunIds[i] = info.bunIds[i];
						char lbl[32] = {};
						SafeFormat(lbl, "Bun %u", info.bunIds[i]);
						hairBunCombo->AddItem(lbl, i);
					}
				}
				hairBunCombo->SetSelection(info.selectedBunIndex >= 0 ? info.selectedBunIndex + 1 : 0);
			}
			if (hairBraidSourceText)
			{
				char srcBuf[96] = {};
				SafeFormat(srcBuf, "%s | depth %.2f", info.bunSettings.shape == 1 ? "Ponytail" : "Ring bun", info.bunSettings.depthStrength);
				hairBraidSourceText->SetText(srcBuf);
			}
			if (hairBraidLegendText)
			{
				cstr legend = "Click map to enlarge | Colour=RG scales";
				switch (hairShown.braidZoom)
				{
				case 1: legend = "R8G8 scales: R grad, G variation"; break;
				case 2: legend = "Normal: RG XY, B Z, A strand shade"; break;
				case 3: legend = "SRMF: R spec, G rough, B metal, A AO"; break;
				case 4: legend = "Tangent: RG UV dir, B relief slope"; break;
				default: break;
				}
				hairBraidLegendText->SetText(legend);
			}
			if (hairBunStateText)
			{
				char bBuf[96] = {};
				if (info.bunPickMode == 1) SafeFormat(bBuf, "click head to place bun");
				else if (info.bunPickMode == 2) SafeFormat(bBuf, "click head to move bun");
				else if (info.selectedBunIndex < 0) SafeFormat(bBuf, "no bun selected (%d total)", (int)info.bunCount);
				else if (info.bunState == 2) SafeFormat(bBuf, "stale - press Generate");
				else SafeFormat(bBuf, "generated (%d tris)", (int)info.activeBunTriangles);
				hairBunStateText->SetText(bBuf);
			}
			if (hairStyleStateText)
			{
				char sBuf[128] = {};
				if (info.isViewingBakedModel) SafeFormat(sBuf, "baked view: %s", info.loadedStyleName.c_str());
				else if (info.loadedStyleName.length() > 0) SafeFormat(sBuf, "loaded: %s", info.loadedStyleName.c_str());
				else SafeFormat(sBuf, "editable (%d partings, %d buns)", (int)info.partingCount, (int)info.bunCount);
				hairStyleStateText->SetText(sBuf);
			}
			for (int32 s = 0; s < 2; s++)
			{
				if (!hairPartingSideStateText[s]) continue;
				char buf[96] = {};
				if (info.selectedPartingIndex < 0)
				{
					SafeFormat(buf, "no parting selected");
				}
				else if (info.isDrawingFlow && info.drawingFlowSide == s)
				{
					SafeFormat(buf, "drawing flow (%d pts)", (int)info.drawingFlowPointCount);
				}
				else
				{
					cstr cardWord = "no cards";
					if (info.sideCardsState[s] == 2) cardWord = "stale";
					else if (info.sideCardsState[s] == 3) cardWord = "generated";
					if (info.sideFlowPointCount[s] >= 2)
					{
						SafeFormat(buf, "%s | flow %d pts", cardWord, (int)info.sideFlowPointCount[s]);
					}
					else
					{
						SafeFormat(buf, "%s", cardWord);
					}
				}
				hairPartingSideStateText[s]->SetText(buf);
			}
			{
				const HairPartingDebug& d = info.partingDebug;
				char lines[HairPartingDebug::LINE_COUNT][200] = {};
				cstr step = "idle";
				if (info.isDrawingFlow) step = info.drawingFlowSide == 1 ? "drawing right flow" : "drawing left flow";
				else if (info.isCreatingParting) step = info.partingPickStep <= 1 ? "1 - pick start" : "2 - pick end";
				else if (info.isPlanting) step = "planting a card";
				else if (info.selectedPartingIndex >= 0) step = "editing parting";
				SafeFormat(lines[0], "Step: %s | stored %d", step, (int)info.partingCount);
				SafeFormat(lines[1], "Spot: %s", d.spot);
				if (d.hasDistance) SafeFormat(lines[2], "Dist: %.2f cm / min 1.50 cm", (double)(d.distance * 100.0f));
				else SafeFormat(lines[2], "Dist: - / min 1.50 cm");
				if (d.hasSpot) SafeFormat(lines[3], "Height: %.1f cm / limit %.1f cm", (double)(d.height * 100.0f), (double)(d.limit * 100.0f));
				else SafeFormat(lines[3], "Height: - / limit -");
				SafeFormat(lines[4], "Click: %s", d.click);
				char hover[32] = "-", preview[32] = "-";
				if (d.hoverMs >= 0.0f) SafeFormat(hover, "%.2f ms", (double)d.hoverMs);
				if (d.previewMs >= 0.0f) SafeFormat(preview, "%.2f ms", (double)d.previewMs);
				SafeFormat(lines[5], "Time: hover %s | preview %s", hover, preview);
				SafeFormat(lines[6], "Mesh: %s", d.mesh);
				for (int32 i = 0; i < HairPartingDebug::LINE_COUNT; ++i)
				{
					if (hairPartingDebugText[i] && !Eq(hairPartingDebugShown[i], lines[i]))
					{
						hairPartingDebugShown[i] = lines[i];
						hairPartingDebugText[i]->SetText(lines[i]);
					}
				}
			}
			ShowColour(25, info.settings.rootColour);
			ShowColour(26, info.settings.tipColour);
			ShowColour(27, info.settings.variationColour);
			if (hairPartingCombo && !hairPartingCombo->IsDropDownOpen())
			{
				int32 listed = min(info.partingCount, HairCardTelemetry::MAX_PARTING_NAMES);
				bool listChanged = (listed != shownPartingCount);
				for (int32 i = 0; !listChanged && i < listed; i++)
				{
					if (shownPartingIds[i] != info.partingIds[i] || shownPartingMirrored[i] != info.partingMirrored[i] || shownPartingHidden[i] != info.partingHidden[i]) listChanged = true;
				}
				if (listChanged)
				{
					hairPartingCombo->ClearItems();
					if (listed == 0)
					{
						hairPartingCombo->AddItem("(none)", -1);
						hairPartingCombo->SetSelection(0);
					}
					else
					{
						for (int32 i = 0; i < listed; i++)
						{
							char label[64];
							cstr mirroredText = info.partingMirrored[i] ? "mirrored" : "";
							cstr hiddenText = info.partingHidden[i] ? "hidden" : "";
							if (info.partingMirrored[i] && info.partingHidden[i]) SafeFormat(label, "%d: Parting %u (%s, %s)", i + 1, info.partingIds[i], mirroredText, hiddenText);
							else if (info.partingMirrored[i] || info.partingHidden[i]) SafeFormat(label, "%d: Parting %u (%s%s)", i + 1, info.partingIds[i], mirroredText, hiddenText);
							else SafeFormat(label, "%d: Parting %u", i + 1, info.partingIds[i]);
							shownPartingMirrored[i] = info.partingMirrored[i];
							shownPartingHidden[i] = info.partingHidden[i];
							hairPartingCombo->AddItem(label, (int64)i);
							shownPartingIds[i] = info.partingIds[i];
						}
						hairPartingCombo->SetSelection(clamp(info.selectedPartingIndex, 0, listed - 1));
					}
					shownPartingCount = listed;
				}
				else if (listed > 0)
				{
					int32 want = clamp(info.selectedPartingIndex, 0, listed - 1);
					if (hairPartingCombo->Selection() != want) hairPartingCombo->SetSelection(want);
				}
			}
			if (hairCardSummaryText)
			{
				char buf[160];
				if (info.isCreatingParting)
				{
					SafeFormat(buf, info.partingPickStep <= 1 ? "New parting: click start above eyes/ears" : "New parting: click end above eyes/ears");
				}
				else if (info.isPlanting)
				{
					SafeFormat(buf, "Planting: click scalp / Enter (%d tris)", info.activeCardTriangles);
				}
				else if (info.hasSelectedCard)
				{
					SafeFormat(buf, "Card sel, %d total | %d tris | Lat %d Curl %d", info.placedCardCount, info.activeCardTriangles, info.activeCardLateralLevel, info.activeCardCurlLevel);
				}
				else if (info.partingCount > 0 && info.selectedPartingIndex >= 0)
				{
					SafeFormat(buf, "Parting %d/%d | %d cards (%d tris)", info.selectedPartingIndex + 1, info.partingCount, info.activePartingCards, info.activePartingTriangles);
				}
				else if (info.placedCardCount > 0)
				{
					SafeFormat(buf, "%d planted | click to select", info.placedCardCount);
				}
				else
				{
					SafeFormat(buf, "Bald mode: Add card or New parting");
				}
				hairCardSummaryText->SetText(buf);
			}
		}

		GuiRect HairViewRect(Vec2i span) const override
		{
			GuiRect r{ 0, toolbar ? min(TOOLBAR_HEIGHT, span.y) : 0, span.x, span.y };
			if ((hairCardPanel && !hairCardPanel->Panel().IsCollapsed()) || (hairBraidPanel && !hairBraidPanel->Panel().IsCollapsed()))
			{
				r.left = min(CLOTHING_PANEL_WIDTH, span.x);
			}
			if (panel && !panel->Panel().IsCollapsed())
			{
				r.right = max(0, span.x - PANEL_WIDTH);
			}
			return r;
		}

		GuiRect HairStripPreviewRect() const override
		{
			if (!hairStripPreviewBox || !hairCardPanel || hairCardPanel->Panel().IsCollapsed())
			{
				return GuiRect{ 0, 0, 0, 0 };
			}
			return hairStripPreviewBox->Panel().AbsRect();
		}

		GuiRect HairBraidPreviewRect() const override
		{
			if (!hairBraidPreviewBox || !hairBraidPanel || hairBraidPanel->Panel().IsCollapsed())
			{
				return GuiRect{ 0, 0, 0, 0 };
			}
			return hairBraidPreviewBox->Panel().AbsRect();
		}

		void BuildKeyFramePosePage()
		{
			BeginPage(EPanelTab::KeyFramePose);
			AddHeader("Key Frames: Bone Group");
			AddComboRow("Group", {
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::FullBody),  EAnimatrixAction::PoseGroupFullBody },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::HeadNeck),  EAnimatrixAction::PoseGroupHeadNeck },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::LeftArm),   EAnimatrixAction::PoseGroupLeftArm },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::RightArm),  EAnimatrixAction::PoseGroupRightArm },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::LeftHand),  EAnimatrixAction::PoseGroupLeftHand },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::RightHand), EAnimatrixAction::PoseGroupRightHand },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::LeftLeg),   EAnimatrixAction::PoseGroupLeftLeg },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::RightLeg),  EAnimatrixAction::PoseGroupRightLeg },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::LeftToes),  EAnimatrixAction::PoseGroupLeftToes },
				ButtonSpec{ PoseBoneGroupTitle(EPoseBoneGroup::RightToes), EAnimatrixAction::PoseGroupRightToes }
			});
			poseBoneText = &AddReadOnly("Bone");
			AddButtonRow("Select", ERowKind::Choice, {
				ButtonSpec{ "< Prev", EAnimatrixAction::PoseBonePrev },
				ButtonSpec{ "Next >", EAnimatrixAction::PoseBoneNext },
				ButtonSpec{ "Reset bone", EAnimatrixAction::PoseResetBone }
			});
			// Shown only while the Left Hand or Right Hand group is selected: sets that hand's fingers and thumb
			AddButtonRow("Hand pose", ERowKind::Choice, {
				ButtonSpec{ "Grip 1 cm cylinder", EAnimatrixAction::PoseHandGripCylinder },
				ButtonSpec{ "Flat palm", EAnimatrixAction::PoseHandFlatPalm }
			});
			handPoseRow = lastRow;
			handPoseRow->Panel().SetCollapsed(true);
			poseLimitsText = &AddReadOnly("Limits");

			AddHeader("Joint Rotation (Constrained)");
			posePitchRow = AddSliderRow("Pitch", -45.0, 45.0, 0.5, 1.0, "%.1f deg");
			if (posePitchRow) { posePitchRow->setting = EAnimatrixSetting::PoseBonePitch; posePitchRow->name = "Pitch"; posePitchRow->hint = GetSettingHint(EAnimatrixSetting::PoseBonePitch); }
			poseYawRow = AddSliderRow("Yaw", -45.0, 45.0, 0.5, 1.0, "%.1f deg");
			if (poseYawRow) { poseYawRow->setting = EAnimatrixSetting::PoseBoneYaw; poseYawRow->name = "Yaw"; poseYawRow->hint = GetSettingHint(EAnimatrixSetting::PoseBoneYaw); }
			poseRollRow = AddSliderRow("Roll", -45.0, 45.0, 0.5, 1.0, "%.1f deg");
			if (poseRollRow) { poseRollRow->setting = EAnimatrixSetting::PoseBoneRoll; poseRollRow->name = "Roll"; poseRollRow->hint = GetSettingHint(EAnimatrixSetting::PoseBoneRoll); }

			AddHeader("Named Pose (user-pose.sexml)");
			{
				auto& valueCell = AddRow("Name", ERowKind::Scalar);
				auto& edit = CreateEditBox(valueCell.Widget(), nullptr, 64, fontId);
				edit.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc("PoseName");
				GRAlignmentFlags align;
				align.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
				edit.SetAlignment(align, { TEXT_INDENT, 0 });
				edit.SetText("Pose_001");
				poseNameEdit = &edit;
			}
			AddButtonRow("Scope", ERowKind::Toggle, {
				ButtonSpec{ "Restrict to group", EAnimatrixAction::PoseToggleRestrictToGroup }
			});
			poseSavedText = &AddReadOnly("Saved");
			poseModifiedText = &AddReadOnly("Posed");
			AddButtonRow("Library", ERowKind::Choice, {
				ButtonSpec{ "< Prev", EAnimatrixAction::PoseSavedPrev },
				ButtonSpec{ "Next >", EAnimatrixAction::PoseSavedNext },
				ButtonSpec{ "New", EAnimatrixAction::PoseNew }
			});
			AddButtonRow("File", ERowKind::Choice, {
				ButtonSpec{ "Save", EAnimatrixAction::PoseSave },
				ButtonSpec{ "Delete", EAnimatrixAction::PoseDelete }
			});

			AddHeader("View");
			AddButtonRow("Display", ERowKind::Toggle, {
				ButtonSpec{ "Bones", EAnimatrixAction::PoseToggleBones },
				ButtonSpec{ "See-through", EAnimatrixAction::PoseToggleSeeThrough }
			});
			AddButtonRow("Camera", ERowKind::Choice, {
				ButtonSpec{ "Focus group", EAnimatrixAction::PoseFocusGroup },
				ButtonSpec{ "Reset view", EAnimatrixAction::PoseViewReset }
			});
			poseForwardText = &AddReadOnly("Forward");
			auto& hintText = AddReadOnly("Controls");
			hintText.SetText("Left click bone, right drag look, WASD, R reset");
			EndPage();
		}

		void SyncPoseSliderRange(int32 slot, SliderRow* row, double minVal, double maxVal, double curVal)
		{
			if (!row || !row->slider) return;
			if (fabs(poseSliderMin[slot] - minVal) > 1.0e-3 || fabs(poseSliderMax[slot] - maxVal) > 1.0e-3)
			{
				poseSliderMin[slot] = minVal;
				poseSliderMax[slot] = maxVal;
				row->slider->SetRange(minVal, maxVal);
				row->slider->SetPosition(curVal);
				row->lastPosition = row->slider->Position();
			}
		}

		void UpdatePosePage(const PoseStageTelemetry& info) override
		{
			poseShown = info;
			if (handPoseRow)
			{
				bool handSelected = info.group == EPoseBoneGroup::LeftHand || info.group == EPoseBoneGroup::RightHand;
				if (handPoseRow->Panel().IsCollapsed() == handSelected) handPoseRow->Panel().SetCollapsed(!handSelected);
			}

			char buf[160];
			if (info.groupBoneCount > 0 && info.selectedBoneIndexInGroup >= 0)
			{
				SafeFormat(buf, "%d/%d: %s", info.selectedBoneIndexInGroup + 1, info.groupBoneCount, info.selectedBoneName.c_str());
			}
			else
			{
				SafeFormat(buf, "(none)");
			}
			SetIfChanged(poseBoneText, poseBoneLine, buf);

			SafeFormat(buf, "P[%.0f..%.0f] Y[%.0f..%.0f] R[%.0f..%.0f]",
				info.minPitchDeg, info.maxPitchDeg,
				info.minYawDeg, info.maxYawDeg,
				info.minRollDeg, info.maxRollDeg);
			SetIfChanged(poseLimitsText, poseLimitsLine, buf);

			if (info.savedPoseCount > 0 && info.selectedSavedPoseIndex >= 0)
			{
				SafeFormat(buf, "%d/%d: %s", info.selectedSavedPoseIndex + 1, info.savedPoseCount, info.selectedSavedPoseName.c_str());
			}
			else if (info.savedPoseCount > 0)
			{
				SafeFormat(buf, "(unsaved, %d in file)", info.savedPoseCount);
			}
			else
			{
				SafeFormat(buf, "(no saved poses)");
			}
			SetIfChanged(poseSavedText, poseSavedLine, buf);

			SafeFormat(buf, "%d bones%s", info.modifiedBoneCount, info.restrictToGroup ? " (group-only save)" : " (full save)");
			SetIfChanged(poseModifiedText, poseModifiedLine, buf);

			SafeFormat(buf, "(%.2f, %.2f, %.2f) green arrow", info.modelForward.x, info.modelForward.y, info.modelForward.z);
			SetIfChanged(poseForwardText, poseForwardLine, buf);

			SyncPoseSliderRange(0, posePitchRow, info.minPitchDeg, info.maxPitchDeg, info.pitchDeg);
			SyncPoseSliderRange(1, poseYawRow, info.minYawDeg, info.maxYawDeg, info.yawDeg);
			SyncPoseSliderRange(2, poseRollRow, info.minRollDeg, info.maxRollDeg, info.rollDeg);

			if (poseNameEdit && !IsEditingText() && !Eq(lastPoseName.c_str(), info.poseName.c_str()))
			{
				poseNameEdit->SetText(info.poseName.c_str());
				lastPoseName = info.poseName;
			}
		}

		void BuildToolbar()
		{
			toolbar = &CreateDivision(frame->ClientArea().Widget());
			toolbar->Panel().SetDesc("Animatrix-Toolbar");
			toolbar->Panel().SetConstantWidth(FILE_BUTTON_WIDTH + KEYFRAMES_BUTTON_WIDTH + BUTTON_GAP + MODE_TOOL_COUNT * TOOL_WIDTH + 4 + MODE_TOOL_COUNT * BUTTON_GAP).SetConstantHeight(TOOLBAR_HEIGHT).SetLayoutDirection(ELayoutDirection::LeftToRight);
			toolbar->Panel().SetChildPadding(BUTTON_GAP);
			toolbar->Panel().SetParentOffset({ 0, 0 });
			ApplySkin(toolbar->Panel());

			AddButton(toolbar->Widget(), ButtonSpec{ "File", EAnimatrixAction::FileMenu }, FILE_BUTTON_WIDTH);
			AddButton(toolbar->Widget(), ButtonSpec{ "KeyFrames", EAnimatrixAction::KeyFramesMenu }, KEYFRAMES_BUTTON_WIDTH);
			auto& locomotion = AddButton(toolbar->Widget(), ButtonSpec{ "Locomotion", EAnimatrixAction::ModeLocomotion }, TOOL_WIDTH);
			locomotion.SetImagePath(LOCOMOTION_ICON);
			auto& face = AddButton(toolbar->Widget(), ButtonSpec{ "Face", EAnimatrixAction::ModeFace }, TOOL_WIDTH);
			face.SetImagePath(FACE_ICON);
			auto& weapons = AddButton(toolbar->Widget(), ButtonSpec{ "Weapons", EAnimatrixAction::ModeWeapons }, TOOL_WIDTH);
			weapons.SetImagePath(SWORD_ICON);
			auto& cloth = AddButton(toolbar->Widget(), ButtonSpec{ "Cloth", EAnimatrixAction::ModeCloth }, TOOL_WIDTH);
			cloth.SetImagePath(FLAG_ICON);
			auto& shoe = AddButton(toolbar->Widget(), ButtonSpec{ "Shoe Design", EAnimatrixAction::ModeShoeDesign }, TOOL_WIDTH);
			shoe.SetImagePath(SHOE_ICON);
			auto& shirt = AddButton(toolbar->Widget(), ButtonSpec{ "Shirt Design", EAnimatrixAction::ModeShirtDesign }, TOOL_WIDTH);
			shirt.SetImagePath(SHIRT_ICON);
			auto& trousers = AddButton(toolbar->Widget(), ButtonSpec{ "Trousers Design", EAnimatrixAction::ModeTrousersDesign }, TOOL_WIDTH);
			trousers.SetImagePath(TROUSERS_ICON);
			auto& outfit = AddButton(toolbar->Widget(), ButtonSpec{ "Shirt & Trousers Design", EAnimatrixAction::ModeOutfitDesign }, TOOL_WIDTH);
			outfit.SetImagePath(OUTFIT_ICON);
			auto& tights = AddButton(toolbar->Widget(), ButtonSpec{ "Tights Design", EAnimatrixAction::ModeTightsDesign }, TOOL_WIDTH);
			tights.SetImagePath(TROUSERS_ICON);
			auto& bodywear = AddButton(toolbar->Widget(), ButtonSpec{ "Bodywear Design", EAnimatrixAction::ModeBodywearDesign }, TOOL_WIDTH);
			bodywear.SetImagePath(OUTFIT_ICON);
			auto& keyFrames = AddButton(toolbar->Widget(), ButtonSpec{ "Key Frames", EAnimatrixAction::ModeKeyFramePose }, TOOL_WIDTH);
			keyFrames.SetImagePath(KEYFRAME_ICON);
			auto& hairEditor = AddButton(toolbar->Widget(), ButtonSpec{ "Hair Editor", EAnimatrixAction::ModeHairEditor }, TOOL_WIDTH);
			hairEditor.SetImagePath(BARBER_ICON);
			auto& braidEditor = AddButton(toolbar->Widget(), ButtonSpec{ "Braid Editor", EAnimatrixAction::ModeBraidEditor }, TOOL_WIDTH);
			braidEditor.SetImagePath(BRAID_ICON);
			auto& analysisBtn = AddButton(toolbar->Widget(), ButtonSpec{ "Analysis", EAnimatrixAction::ModeAnalysis }, TOOL_WIDTH);
			analysisBtn.SetImagePath(ANALYSIS_ICON);

			fileMenu = &CreateDivision(frame->ClientArea().Widget());
			fileMenu->Panel().SetDesc("Animatrix-FileMenu");
			fileMenu->Panel().SetConstantWidth(FILE_MENU_WIDTH).SetConstantHeight(3 * FILE_MENU_ROW_HEIGHT + 4).SetLayoutDirection(ELayoutDirection::TopToBottom);
			fileMenu->Panel().SetParentOffset({ 0, TOOLBAR_HEIGHT });
			fileMenu->Panel().Set(GRAnchorPadding{ 2, 2, 2, 2 });
			ApplySkin(fileMenu->Panel());

			const ButtonSpec items[3] = { ButtonSpec{ "Load", EAnimatrixAction::FileLoad }, ButtonSpec{ "Save", EAnimatrixAction::FileSave }, ButtonSpec{ "Exit", EAnimatrixAction::FileExit } };
			for (auto& item : items)
			{
				auto& row = CreateDivision(fileMenu->Widget());
				row.Panel().SetExpandToParentHorizontally().SetConstantHeight(FILE_MENU_ROW_HEIGHT).SetLayoutDirection(ELayoutDirection::LeftToRight);
				MakeBackgroundTransparent(row.Panel());
				AddButton(row.Widget(), item, FILE_MENU_WIDTH - 4);
			}
			fileMenu->Panel().SetCollapsed(true);

			// The KeyFrames menu of the toolbar, dropping below the KeyFrames button: Reset Group and Reset All, each confirmed before it resets
			keyFramesMenu = &CreateDivision(frame->ClientArea().Widget());
			keyFramesMenu->Panel().SetDesc("Animatrix-KeyFramesMenu");
			keyFramesMenu->Panel().SetConstantWidth(KEYFRAMES_MENU_WIDTH).SetConstantHeight(2 * FILE_MENU_ROW_HEIGHT + 4).SetLayoutDirection(ELayoutDirection::TopToBottom);
			keyFramesMenu->Panel().SetParentOffset({ FILE_BUTTON_WIDTH + BUTTON_GAP, TOOLBAR_HEIGHT });
			keyFramesMenu->Panel().Set(GRAnchorPadding{ 2, 2, 2, 2 });
			ApplySkin(keyFramesMenu->Panel());

			const ButtonSpec keyFrameItems[2] = { ButtonSpec{ "Reset Group", EAnimatrixAction::PoseResetGroup }, ButtonSpec{ "Reset All", EAnimatrixAction::PoseResetAll } };
			for (auto& item : keyFrameItems)
			{
				auto& row = CreateDivision(keyFramesMenu->Widget());
				row.Panel().SetExpandToParentHorizontally().SetConstantHeight(FILE_MENU_ROW_HEIGHT).SetLayoutDirection(ELayoutDirection::LeftToRight);
				MakeBackgroundTransparent(row.Panel());
				AddButton(row.Widget(), item, KEYFRAMES_MENU_WIDTH - 4);
			}
			keyFramesMenu->Panel().SetCollapsed(true);
		}

		// True if the garment's controls of the clothing panel may be touched in the mode: on a design screen only the garment, or garments, that screen designs
		static bool IsGroupAllowed(EAnimatrixMode m, EClothingGroup g)
		{
			if (g == EClothingGroup::None) return true;
			switch (m)
			{
			case EAnimatrixMode::ShirtDesign: return g == EClothingGroup::Shirt;
			case EAnimatrixMode::TrousersDesign: return g == EClothingGroup::Trousers;
			case EAnimatrixMode::OutfitDesign: return g == EClothingGroup::Shirt || g == EClothingGroup::Trousers;
			case EAnimatrixMode::TightsDesign: return g == EClothingGroup::Tights;
			case EAnimatrixMode::BodywearDesign: return g == EClothingGroup::Bodywear;
			case EAnimatrixMode::ShoeDesign: return g == EClothingGroup::Shoes;
			case EAnimatrixMode::KeyFramePose: return false;
			case EAnimatrixMode::HairEditor: return false;
			case EAnimatrixMode::BraidEditor: return false;
			case EAnimatrixMode::Analysis: return false;
			default: return true;
			}
		}

		bool IsRowLocked(const ClothingRow& cr) const
		{
			if (!cr.row) return false;
			bool halterLocked = cr.leotardSleevesCombo >= 0 && cr.leotardSleevesCombo < comboCount && combos[cr.leotardSleevesCombo].halterDisabled;
			if (!halterLocked && IsGroupAllowed(mode, cr.group)) return false;
			if (!clothingPanel || clothingPanel->Panel().IsCollapsed()) return false;
			return !cr.row->Panel().IsCollapsedOrAncestorCollasped();
		}

		// The visible part of the scrolling clothing panel. Rows scrolled out of it keep their rectangles above or below it,
		// but the viewport clips them, so neither their dimming nor their input blocking may reach the toolbar or the title
		GuiRect ClothingClipRect() const
		{
			if (clothingViewport)
			{
				GuiRect clip = clothingViewport->Panel().AbsRect();
				IGRPanel* clipPanel = clothingViewport->ClientArea().Panel().Parent();
				if (clipPanel)
				{
					const GuiRect inner = clipPanel->AbsRect();
					clip.left = max(clip.left, inner.left);
					clip.top = max(clip.top, inner.top);
					clip.right = min(clip.right, inner.right);
					clip.bottom = min(clip.bottom, inner.bottom);
				}
				return clip;
			}
			return clothingPanel ? clothingPanel->Panel().AbsRect() : GuiRect{ 0, 0, 0, 0 };
		}

		bool IsOverLockedClothing(Vec2i p) const
		{
			if (!IsInside(ClothingClipRect(), p)) return false;
			for (int32 i = 0; i < clothingRowCount; i++)
			{
				if (IsRowLocked(clothingRows[i]) && IsInside(clothingRows[i].row->Panel().AbsRect(), p))
				{
					return true;
				}
			}
			return false;
		}

		// The garment a colour picker of the clothing and design panels edits
		static EClothingGroup GroupOfColourPart(int32 part)
		{
			switch (part)
			{
			case 0: case 1: case 2: return EClothingGroup::Shirt;
			case 3: return EClothingGroup::Trousers;
			case 4: case 5: case 6: case 7: case 8: return EClothingGroup::Shoes;
			case 9: case 10: case 11: return EClothingGroup::Tights;
			case 12: case 13: case 14: case 15: case 16: case 17: case 18: case MESH_BODYSUIT_COLOUR_PART: return EClothingGroup::Bodywear;
			default: return EClothingGroup::None;
			}
		}

		void SetMode(EAnimatrixMode newMode) override
		{
			mode = newMode;
			DropLockedColourFocus();
			// The panel shows the controls of the active mode only
			for (int32 i = 0; i < locomotionRowCount; i++)
			{
				if (locomotionRows[i]) locomotionRows[i]->Panel().SetCollapsed(mode != EAnimatrixMode::Locomotion);
			}
			SelectTab(
				mode == EAnimatrixMode::Face ? EPanelTab::Face :
				mode == EAnimatrixMode::Weapons ? EPanelTab::Weapons :
				mode == EAnimatrixMode::Cloth ? EPanelTab::Cloth :
				mode == EAnimatrixMode::ShoeDesign ? EPanelTab::ShoeDesign :
				mode == EAnimatrixMode::ShirtDesign ? EPanelTab::ShirtDesign :
				mode == EAnimatrixMode::TrousersDesign ? EPanelTab::TrousersDesign :
				mode == EAnimatrixMode::OutfitDesign ? EPanelTab::OutfitDesign :
				mode == EAnimatrixMode::TightsDesign ? EPanelTab::TightsDesign :
				mode == EAnimatrixMode::BodywearDesign ? EPanelTab::BodywearDesign :
				mode == EAnimatrixMode::KeyFramePose ? EPanelTab::KeyFramePose :
				mode == EAnimatrixMode::HairEditor ? EPanelTab::HairEditor :
				mode == EAnimatrixMode::BraidEditor ? EPanelTab::BraidEditor :
				mode == EAnimatrixMode::Analysis ? EPanelTab::Analysis :
				EPanelTab::Stage);
			if (panel && mode != EAnimatrixMode::Locomotion) panel->Panel().SetCollapsed(false);
			if (clothingPanel) clothingPanel->Panel().SetCollapsed(mode == EAnimatrixMode::HairEditor || mode == EAnimatrixMode::BraidEditor || mode == EAnimatrixMode::Analysis);
			ApplyFxSectionVisibility();
			ApplyFighterGroupVisibility();
			ApplyHairSubTabVisibility();
			SyncClothingRows();
		}

		// The trousers are the Locomotion stage's, which the Face mode shows too, and the shirt wind is the Cloth mode's
		void SyncClothingRows()
		{
			for (int32 i = 0; i < trouserRowCount; i++)
			{
				if (trouserRows[i]) trouserRows[i]->Panel().SetCollapsed(false);
			}
			for (int32 i = 0; i < clothOnlyRowCount; i++)
			{
				if (clothOnlyRows[i]) clothOnlyRows[i]->Panel().SetCollapsed(mode != EAnimatrixMode::Cloth);
			}
		}

		EAnimatrixMode Mode() const override
		{
			return mode;
		}

		void SetFileMenuOpen(bool isOpen) override
		{
			if (fileMenu) fileMenu->Panel().SetCollapsed(!isOpen);
		}

		bool IsFileMenuOpen() const override
		{
			return fileMenu && !fileMenu->Panel().IsCollapsed();
		}

		void SetKeyFramesMenuOpen(bool isOpen) override
		{
			if (keyFramesMenu) keyFramesMenu->Panel().SetCollapsed(!isOpen);
		}

		bool IsKeyFramesMenuOpen() const override
		{
			return keyFramesMenu && !keyFramesMenu->Panel().IsCollapsed();
		}

		cstr ToolIconPath(EAnimatrixAction action) const override
		{
			switch (action)
			{
			case EAnimatrixAction::ModeLocomotion: return LOCOMOTION_ICON;
			case EAnimatrixAction::ModeFace: return FACE_ICON;
			case EAnimatrixAction::ModeWeapons: return SWORD_ICON;
			case EAnimatrixAction::ModeCloth: return FLAG_ICON;
			case EAnimatrixAction::ModeShoeDesign: return SHOE_ICON;
			case EAnimatrixAction::ModeShirtDesign: return SHIRT_ICON;
			case EAnimatrixAction::ModeTrousersDesign: return TROUSERS_ICON;
			case EAnimatrixAction::ModeOutfitDesign: return OUTFIT_ICON;
			case EAnimatrixAction::ModeTightsDesign: return TROUSERS_ICON;
			case EAnimatrixAction::ModeBodywearDesign: return OUTFIT_ICON;
			case EAnimatrixAction::ModeKeyFramePose: return KEYFRAME_ICON;
			case EAnimatrixAction::ModeHairEditor: return BARBER_ICON;
			case EAnimatrixAction::ModeBraidEditor: return BRAID_ICON;
			case EAnimatrixAction::ModeAnalysis: return ANALYSIS_ICON;
			default: return nullptr;
			}
		}

		void UpdateFacePage(const FacePageInfo& info) override
		{
			char text[160];
			cstr name = info.makeover && *info.makeover ? info.makeover : "(Default)";
			SafeFormat(text, "%s  %d of %d", name, info.makeoverIndex, info.makeoverCount);
			SetIfChanged(makeoverText, lastMakeover, info.isBound ? text : "no face to sculpt");

			char lines[2][80];
			SafeFormat(lines[0], "%d vertices", info.editedVertices);
			SafeFormat(lines[1], "%d steps", info.undoDepth);
			for (int32 i = 0; i < 2; i++)
			{
				SetIfChanged(faceTexts[i], faceLines[i], lines[i]);
			}
		}

		void SelectTab(EPanelTab tab) override
		{
			int32 index = (int32)tab;
			if (index < 0 || index >= TAB_COUNT)
			{
				return;
			}

			selectedTab = tab;
			for (int32 i = 0; i < TAB_COUNT; i++)
			{
				if (pages[i]) pages[i]->Panel().SetCollapsed(i != index);
			}
			UpdateHint();

			for (int32 i = 0; i < buttonCount; i++)
			{
				int32 buttonTab = TabOf(buttonActions[i]);
				if (buttonTab >= 0)
				{
					buttons[i]->SetPressedNoCallback(buttonTab == index);
				}
			}
		}

		EPanelTab SelectedTab() const override
		{
			return selectedTab;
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

			// The clothing panel is docked to the left, under the toolbar
			if (clothingPanel)
			{
				clothingPanel->Panel().SetParentOffset({ 0, TOOLBAR_HEIGHT });
				clothingPanel->Panel().SetConstantWidth(min(CLOTHING_PANEL_WIDTH, span.x));
				clothingPanel->Panel().SetConstantHeight(max(0, span.y - TOOLBAR_HEIGHT));
			}
			if (hairCardPanel)
			{
				hairCardPanel->Panel().SetParentOffset({ 0, TOOLBAR_HEIGHT });
				hairCardPanel->Panel().SetConstantWidth(min(CLOTHING_PANEL_WIDTH, span.x));
				hairCardPanel->Panel().SetConstantHeight(max(0, span.y - TOOLBAR_HEIGHT));
			}
			if (hairBraidPanel)
			{
				hairBraidPanel->Panel().SetParentOffset({ 0, TOOLBAR_HEIGHT });
				hairBraidPanel->Panel().SetConstantWidth(min(CLOTHING_PANEL_WIDTH, span.x));
				hairBraidPanel->Panel().SetConstantHeight(max(0, span.y - TOOLBAR_HEIGHT));
			}
			UpdateHint();
		}

		void OnEvent(ButtonEvent& ev) override
		{
			if (ev.type != EGRButtonEventType::ButtonClicked)
			{
				return;
			}

			ev.routing = EGREventRouting::Terminate;
			auto meta = ev.button.MetaData();
			if (meta.stringData && Eq(meta.stringData, CLOTHING_SECTION_META))
			{
				ToggleClothingSection((int32)meta.intData);
				return;
			}
			EAnimatrixAction act = (EAnimatrixAction)meta.intData;
			if (act == EAnimatrixAction::HairTabPartings) { activeHairSubTab = 0; ApplyHairSubTabVisibility(); return; }
			if (act == EAnimatrixAction::HairTabBuns) { activeHairSubTab = 1; ApplyHairSubTabVisibility(); return; }
			if (act == EAnimatrixAction::HairTabStyles) { activeHairSubTab = 2; ApplyHairSubTabVisibility(); return; }
			if (act == EAnimatrixAction::CombatRecordExpandToggle)
			{
				isRecordBufferExpanded = !isRecordBufferExpanded;
				if (recordBufferRow) recordBufferRow->Panel().SetCollapsed(!isRecordBufferExpanded);
				if (recordExpandButton)
				{
					recordExpandButton->SetTitle(isRecordBufferExpanded ? "Buf ^" : "Buf v");
					recordExpandButton->SetPressedNoCallback(isRecordBufferExpanded);
				}
				return;
			}
			actions.SetApparelEditFighter(meta.stringData && Eq(meta.stringData, OPPONENT_APPAREL_META) ? 1 : 0);
			actions.Execute(act);
			actions.SetApparelEditFighter(0);
		}

		// An item chosen in a combo box does what its radio button did
		void OnEvent(GRComboBoxEvent& ev) override
		{
			if (ev.combo == hairPartingCombo)
			{
				if (ev.id >= 0) actions.SelectHairParting((int32)ev.id);
				return;
			}
			if (ev.combo == hairBunCombo)
			{
				actions.SelectHairBun((int32)ev.id);
				return;
			}
			if (ev.combo == hairBunSpecCombo)
			{
				actions.SelectHairBunSpec((int32)ev.id);
				return;
			}
			if (ev.combo == hairStyleCombo)
			{
				actions.SelectHairStyleItem((int32)ev.id);
				return;
			}
			if (ev.combo == combatHairCombo[0])
			{
				actions.SelectCombatHairstyle(0, (int32)ev.id);
				return;
			}
			if (ev.combo == combatHairCombo[1])
			{
				actions.SelectCombatHairstyle(1, (int32)ev.id);
				return;
			}
			if (ev.combo == fighterMorphCombo[0])
			{
				actions.SelectMorphPreset(0, (int32)ev.id);
				return;
			}
			if (ev.combo == fighterMorphCombo[1])
			{
				actions.SelectMorphPreset(1, (int32)ev.id);
				return;
			}
			if (ev.combo == analysisLogCombo)
			{
				actions.SelectAnalysisLog((int32)ev.id);
				return;
			}
			int32 comboFighter = 0;
			for (int32 i = 0; i < comboCount; i++)
			{
				if (combos[i].combo == ev.combo)
				{
					if (combos[i].halterDisabled) return;
					comboFighter = combos[i].fighter;
				}
			}
			actions.SetApparelEditFighter(comboFighter);
			actions.Execute((EAnimatrixAction)ev.id);
			actions.SetApparelEditFighter(0);
		}

		// The slider, of a tuning or of the top bar, whose row is under the point, on the tab on show, or -1
		int32 SliderAt(Vec2i p) const
		{
			for (int32 i = 0; i < sliderCount; i++)
			{
				auto& row = sliders[i];
				if (!row.row || !IsOnShow(row.row->Panel()))
				{
					continue;
				}

				if (IsInside(row.row->Panel().AbsRect(), p))
				{
					return i;
				}
			}

			return -1;
		}

		// The slider being dragged, else the one the cursor is over, or -1. The tuning that lights her bones and the hint box are both of this slider, so they always agree
		int32 ActiveSlider() const
		{
			if (draggedSlider >= 0)
			{
				return draggedSlider;
			}

			return hasCursor ? SliderAt(cursor) : -1;
		}

		void OnMouse(const MouseEvent& me) override
		{
			cursor = me.cursorPos;
			hasCursor = true;

			// A press anywhere but in the pose name box ends typing there, so the camera keys work again. GR itself leaves the focus on an edit box until Enter moves it
			if (me.HasFlag(MouseEvent::LDown) || me.HasFlag(MouseEvent::RDown) || me.HasFlag(MouseEvent::MDown))
			{
				if (IsEditingText() && !IsInside(poseNameEdit->Panel().AbsRect(), cursor))
				{
					platform.graphics.GR.SetFocus(-1);
				}
			}

			if (me.HasFlag(MouseEvent::LDown))
			{
				draggedSlider = SliderAt(cursor);
				if (hairBraidPanel && !hairBraidPanel->Panel().IsCollapsed() && hairBraidPreviewBox)
				{
					GuiRect area = hairBraidPreviewBox->Panel().AbsRect();
					if (IsInside(area, cursor))
					{
						if (hairShown.braidZoom > 0)
						{
							actions.Execute(EAnimatrixAction::HairBraidZoomAll);
						}
						else
						{
							const int32 midX = (area.left + area.right) / 2;
							const int32 midY = (area.top + area.bottom) / 2;
							const int32 idx = (cursor.x >= midX ? 1 : 0) + (cursor.y >= midY ? 2 : 0);
							static constexpr EAnimatrixAction ZOOM_ACTS[4] =
							{
								EAnimatrixAction::HairBraidZoomColour,
								EAnimatrixAction::HairBraidZoomNormal,
								EAnimatrixAction::HairBraidZoomSRMF,
								EAnimatrixAction::HairBraidZoomTangent
							};
							actions.Execute(ZOOM_ACTS[idx]);
						}
					}
				}
			}

			if (me.HasFlag(MouseEvent::LUp))
			{
				draggedSlider = -1;
			}

			UpdateHint();
		}

		EWalkTuning ActiveTuning() const override
		{
			int32 index = ActiveSlider();
			return index >= 0 ? sliders[index].tuning : EWalkTuning::None;
		}

		// ---- The floating hint box ----

		void BuildHintBox()
		{
			hint = &CreateFloatingHint(frame->ClientArea().Widget());
			auto& p = hint->Panel();
			p.SetDesc("Animatrix-Hint");
			SetColour(p, EGRSchemeColourSurface::CONTAINER_BACKGROUND, HINT_BACK_COLOUR);
			SetColour(p, EGRSchemeColourSurface::CONTAINER_TOP_LEFT, HINT_EDGE_COLOUR);
			SetColour(p, EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, HINT_EDGE_COLOUR);
			SetColour(p, EGRSchemeColourSurface::NAME_TEXT, ACTIVE_SLIDER_EDGE);
			SetColour(p, EGRSchemeColourSurface::TEXT, TEXT_COLOUR);
			hint->SetFonts(boldFontId, fontId);
			hint->SetMetrics(HINT_MAX_WIDTH, HINT_PADDING, HINT_GAP);
			hint->SetTextColourSurfaces(EGRSchemeColourSurface::NAME_TEXT, EGRSchemeColourSurface::TEXT);
		}

		// Shows the box beside the panel, level with the row of the active slider, or hides it. What is active is what lights her bones, so the two never disagree. Cheap, so it is done wherever the cursor, the tab, the panel or the screen may have changed it
		void UpdateHint()
		{
			int32 index = ActiveSlider();
			if (!hint || index < 0 || screenSpan.x <= 0 || screenSpan.y <= 0)
			{
				if (hint) hint->Hide();
				return;
			}

			auto& row = sliders[index];
			GuiRect rowRect = row.row->Panel().AbsRect();
			if (!hint->Show(row.name, row.hint, rowRect, EGRHintSide::Left))
			{
				return;
			}

			GRHintPlacement placement;
			if (hint->TryGetPlacement(placement))
			{
				hintInfo.title = row.name;
				hintInfo.text = row.hint;
				hintInfo.lineCount = placement.lineCount;
				hintInfo.isTruncated = placement.isTruncated;
				hintInfo.rect = placement.rect;
				hintInfo.sliderRect = rowRect;
			}
		}

		// The text the Speed slider of the top bar draws for its position, as RenderPropertySlider makes it
		bool TryGetSpeedSliderText(char* text, size_t capacity) const override
		{
			for (int32 i = 0; i < sliderCount; i++)
			{
				auto& row = sliders[i];
				if (row.tuning == EWalkTuning::None && row.setting == EAnimatrixSetting::Speed && row.slider && text && capacity > 0)
				{
					char shown[48];
					if (row.showsBothUnits)
					{
						FormatSpeedBothUnits(shown, row.slider->Position());
					}
					else
					{
						SafeFormat(shown, row.format, row.slider->Position());
					}
					SafeFormat(text, capacity, "%s", shown);
					return true;
				}
			}
			return false;
		}

		bool TryGetHintBox(HintBoxInfo& info) const override
		{
			if (!hint || !hint->IsShown())
			{
				return false;
			}

			info = hintInfo;
			info.laidOutRect = hint->Panel().AbsRect();
			return true;
		}


		static void SetIfChanged(IGRWidgetText* text, HString& last, cstr value)
		{
			if (text && !Eq(last, value))
			{
				last = value;
				text->SetText(value);
			}
		}

		double SettingOf(EAnimatrixSetting setting, const StageTelemetry& t) const
		{
			switch (setting)
			{
			case EAnimatrixSetting::TimeScale: return t.timeScale;
			case EAnimatrixSetting::Speed: return t.targetSpeed;
			case EAnimatrixSetting::BodyTransparency: return t.bodyTransparency;
			case EAnimatrixSetting::SwingSpeed: return weaponShown.swingSpeed > 0 ? weaponShown.swingSpeed : 1.0;
			case EAnimatrixSetting::PoseVariationRange: return weaponShown.poseVariationRangeDeg;
			case EAnimatrixSetting::PoseVariationPeriod: return weaponShown.poseVariationPeriod * 1000.0f;
			case EAnimatrixSetting::DummyDistance: return weaponShown.dummyDistance > 0 ? weaponShown.dummyDistance : 2.6;
			case EAnimatrixSetting::Aggression: return weaponShown.aggression;
			case EAnimatrixSetting::CombatTimeScale: return weaponShown.timeScale;
			case EAnimatrixSetting::CombatIntentionInterval: return weaponShown.intentionInterval;
			case EAnimatrixSetting::OpponentIntentionInterval: return weaponShown.opponentIntentionInterval;
			case EAnimatrixSetting::CombatHitRagdoll: return weaponShown.hitRagdollDuration;
			case EAnimatrixSetting::CombatGuardReflex: return weaponShown.defenceReactionSeconds;
			case EAnimatrixSetting::HairStrandCount: return (float)hairShown.settings.strandCount;
			case EAnimatrixSetting::HairLength: return hairShown.settings.hairLength;
			case EAnimatrixSetting::HairTangleChance: return hairShown.settings.tangleChance;
			case EAnimatrixSetting::HairTangleAmount: return hairShown.settings.tangleAmount;
			case EAnimatrixSetting::HairSeed: return (float)hairShown.settings.seed;
			case EAnimatrixSetting::HairCardLength: return hairShown.activeCardLength;
			case EAnimatrixSetting::HairCardTipWidth: return hairShown.activeCardTipWidth;
			case EAnimatrixSetting::HairPartingCardsPerLayer: return (float)hairShown.sides[0].cardsPerLayer;
			case EAnimatrixSetting::HairPartingLayers: return (float)hairShown.sides[0].layerCount;
			case EAnimatrixSetting::HairPartingLayerSpacing: return hairShown.sides[0].layerSpacing;
			case EAnimatrixSetting::HairPartingFanAngle: return hairShown.sides[0].fanAngleDeg;
			case EAnimatrixSetting::HairPartingLength: return hairShown.sides[0].length;
			case EAnimatrixSetting::HairPartingTipWidth: return hairShown.sides[0].tipWidth;
			case EAnimatrixSetting::HairPartingLateral: return (float)hairShown.sides[0].lateralLevel;
			case EAnimatrixSetting::HairPartingCurl: return (float)hairShown.sides[0].curlLevel;
			case EAnimatrixSetting::HairPartingRightCardsPerLayer: return (float)hairShown.sides[1].cardsPerLayer;
			case EAnimatrixSetting::HairPartingRightLayers: return (float)hairShown.sides[1].layerCount;
			case EAnimatrixSetting::HairPartingRightLayerSpacing: return hairShown.sides[1].layerSpacing;
			case EAnimatrixSetting::HairPartingRightFanAngle: return hairShown.sides[1].fanAngleDeg;
			case EAnimatrixSetting::HairPartingRightLength: return hairShown.sides[1].length;
			case EAnimatrixSetting::HairPartingRightTipWidth: return hairShown.sides[1].tipWidth;
			case EAnimatrixSetting::HairPartingRightLateral: return (float)hairShown.sides[1].lateralLevel;
			case EAnimatrixSetting::HairPartingRightCurl: return (float)hairShown.sides[1].curlLevel;
			case EAnimatrixSetting::HairPartingGather: return hairShown.sides[0].gather;
			case EAnimatrixSetting::HairPartingRightGather: return hairShown.sides[1].gather;
			case EAnimatrixSetting::HairBunRings: return (float)hairShown.bunSettings.ringCount;
			case EAnimatrixSetting::HairBunTubeRadius: return hairShown.bunSettings.tubeRadius;
			case EAnimatrixSetting::HairBunBraidPitch: return hairShown.bunSettings.braidPitch;
			case EAnimatrixSetting::HairBunRadius: return hairShown.bunSettings.ringRadius;
			case EAnimatrixSetting::HairBunHeight: return hairShown.bunSettings.height;
			case EAnimatrixSetting::HairBunTwist: return hairShown.bunSettings.twistDeg;
			case EAnimatrixSetting::HairBunTilt: return hairShown.bunSettings.tiltDeg;
			case EAnimatrixSetting::HairBunDepth: return hairShown.bunSettings.depthStrength;
			case EAnimatrixSetting::HairTailLength: return hairShown.bunSettings.tailLength;
			case EAnimatrixSetting::HairTailRootRadius: return hairShown.bunSettings.rootRadius;
			case EAnimatrixSetting::HairTailTipRadius: return hairShown.bunSettings.tipRadius;
			case EAnimatrixSetting::HairTailCurve: return hairShown.bunSettings.curve;
			case EAnimatrixSetting::CombatRecordBufferMB: return (float)weaponShown.recordBufferMB;
			case EAnimatrixSetting::AnalysisScrubFrame: return (float)analysisShown.currentPos;
			case EAnimatrixSetting::AnalysisSpeed: return analysisShown.playbackSpeed;
			case EAnimatrixSetting::AnalysisLoopStart: return (float)analysisShown.loopStartPos;
			case EAnimatrixSetting::AnalysisLoopEnd: return (float)analysisShown.loopEndPos;
			case EAnimatrixSetting::BraidStrandCount: return (float)braidShown.settings.strandCount;
			case EAnimatrixSetting::BraidCrossingPitch: return braidShown.settings.crossingPitch;
			case EAnimatrixSetting::BraidLateralSpread: return braidShown.settings.lateralSpread;
			case EAnimatrixSetting::BraidTubeRadius: return braidShown.settings.tubeRadius;
			case EAnimatrixSetting::BraidTaper: return braidShown.settings.taper;
			case EAnimatrixSetting::BraidTightness: return braidShown.settings.tightness;
			case EAnimatrixSetting::BraidTotalLength: return braidShown.settings.totalLength;
			case EAnimatrixSetting::BraidLengthSegments: return (float)braidShown.settings.lengthSegments;
			case EAnimatrixSetting::BraidRadialSegments: return (float)braidShown.settings.radialSegments;
			case EAnimatrixSetting::BraidFibreCount: return (float)braidShown.settings.fibresPerBundle;
			case EAnimatrixSetting::BraidStrays: return braidShown.settings.strays;
			case EAnimatrixSetting::BraidClumps: return (float)braidShown.settings.clumps;
			case EAnimatrixSetting::BraidClumpTightness: return braidShown.settings.clumpTightness;
			case EAnimatrixSetting::BraidFlatness: return braidShown.settings.flatness;
			case EAnimatrixSetting::WindSpeed: return clothShown.windSpeed;
			case EAnimatrixSetting::WindYaw: return clothShown.windYaw.degrees;
			case EAnimatrixSetting::Gustiness: return clothShown.gustiness;
			case EAnimatrixSetting::ClothStiffness: return clothShown.bendStiffness;
			case EAnimatrixSetting::ClothDamping: return clothShown.damping;
			case EAnimatrixSetting::ShirtNarrowness: return t.shirt.fit;
			case EAnimatrixSetting::ShirtLength: return t.shirt.lengthBelowWaist;
			case EAnimatrixSetting::ShirtSleeveLength: return t.shirt.sleeveLength;
			case EAnimatrixSetting::ShirtUpperArmTaper: return t.shirt.upperArmTaper;
			case EAnimatrixSetting::ShirtWristTaper: return t.shirt.wristTaper;
			case EAnimatrixSetting::ShirtCuffHeight: return t.shirt.cuffHeight;
			case EAnimatrixSetting::ShirtBoningStiffness: return t.shirt.boningStiffness;
			case EAnimatrixSetting::ShirtSeamDepth: return t.shirt.seamDepth;
			case EAnimatrixSetting::SoleHeight: return t.soles.soleHeight;
			case EAnimatrixSetting::SoleToeRise: return t.soles.toeRise;
			case EAnimatrixSetting::SoleHeelElevation: return t.soles.heelElevation;
			case EAnimatrixSetting::ShoeCollarHeight: return t.soles.collarHeight;
			case EAnimatrixSetting::BootHeight: return t.soles.bootHeight;
			case EAnimatrixSetting::ShoeToeCapArch: return t.soles.toeCapArch;
			case EAnimatrixSetting::ShoeHeelSlope: return t.soles.heelSlope;
			case EAnimatrixSetting::ShoeWellingtonToeCapThickness: return t.soles.wellingtonToeCapThickness;
			case EAnimatrixSetting::TightsSheerness: return t.tights.sheerness;
			case EAnimatrixSetting::TightsGloss: return t.tights.gloss;
			case EAnimatrixSetting::TightsBandHeightMm: return t.tights.waistBandHeightMm;
			case EAnimatrixSetting::TightsBandThicknessMm: return t.tights.waistBandThicknessMm;
			case EAnimatrixSetting::BodywearSheerness: return t.bodywear.sheerness;
			case EAnimatrixSetting::BodywearGloss: return t.bodywear.gloss;
			case EAnimatrixSetting::BodywearVCutAngle: return t.bodywear.vCutAngleDegrees;
			case EAnimatrixSetting::BodywearBriefHeight: return t.bodywear.briefHeight;
			case EAnimatrixSetting::BodywearBackCurve: return t.bodywear.backCurve;
			case EAnimatrixSetting::BodywearCupRadius: return clamp(t.bodywear.cupRadius, 0.1f, 0.35f);
			case EAnimatrixSetting::BodywearMeshTopSheerness: return clamp(t.bodywear.meshTopSheerness, 0.0f, 1.0f);
			case EAnimatrixSetting::BodywearExtrusionMm: return clamp(t.bodywear.extrusionMm, 0.0f, 3.0f);
			case EAnimatrixSetting::BodywearMeshCollarSheerness: return clamp(t.bodywear.meshCollarSheerness, 0.0f, 1.0f);
			case EAnimatrixSetting::BodywearMeshCollarHeightMm: return clamp(t.bodywear.meshCollarHeightMm, 10.0f, 30.0f);
			case EAnimatrixSetting::BodywearMeshBodysuitSheerness: return clamp(t.bodywear.meshBodysuitSheerness, 0.0f, 1.0f);
			case EAnimatrixSetting::BodywearMeshBodysuitGloss: return clamp(t.bodywear.meshBodysuitGloss, 0.0f, 1.0f);
			case EAnimatrixSetting::BodywearMeshBodysuitThickness: return clamp(t.bodywear.meshBodysuitThicknessMm, 0.0f, 5.0f);
			case EAnimatrixSetting::ModelMorphWaistAbove: return clamp(t.modelMorph.waistNipAbove, 0.02f, 0.30f);
			case EAnimatrixSetting::ModelMorphWaistBelow: return clamp(t.modelMorph.waistNipBelow, 0.02f, 0.30f);
			case EAnimatrixSetting::ModelMorphUpperLeg: return clamp(t.modelMorph.upperLegLengthen, 0.0f, 0.5f);
			case EAnimatrixSetting::ModelMorphLowerLeg: return clamp(t.modelMorph.lowerLegLengthen, 0.0f, 0.5f);
			case EAnimatrixSetting::ModelMorphBulk: return clamp(t.modelMorph.bulk, 0.75f, 2.0f);
			case EAnimatrixSetting::ModelMorphTorsoLength: return clamp(t.modelMorph.torsoLength, 0.75f, 1.25f);
			case EAnimatrixSetting::ModelMorphArmSize: return clamp(t.modelMorph.armSize, 0.75f, 3.0f);
			case EAnimatrixSetting::ModelMorphHeadSize: return (clamp(t.modelMorph.headSize, 1.0f, 1.2f) - 1.0f) * 100.0f;
			case EAnimatrixSetting::ModelMorphLegSize: return (clamp(t.modelMorph.legSize, 0.8f, 1.5f) - 1.0f) * 100.0f;
			case EAnimatrixSetting::ModelMorphTShape: return clamp(t.modelMorph.tShape, 0.0f, 0.25f) * 100.0f;
			case EAnimatrixSetting::FxMaxParticles: return (float)weaponShown.effects.maxParticles;
			case EAnimatrixSetting::FxSparkLifetime: return weaponShown.effects.sparkLifetime;
			case EAnimatrixSetting::FxSparkCount: return (float)weaponShown.effects.sparkCount;
			case EAnimatrixSetting::FxSparkSize: return weaponShown.effects.sparkSize;
			case EAnimatrixSetting::FxSparkBrightness: return weaponShown.effects.sparkBrightness;
			case EAnimatrixSetting::FxSparkSpeed: return weaponShown.effects.sparkSpeed;
			case EAnimatrixSetting::FxBloodLifetime: return weaponShown.effects.bloodLifetime;
			case EAnimatrixSetting::FxBloodCount: return (float)weaponShown.effects.bloodCount;
			case EAnimatrixSetting::FxBloodSize: return weaponShown.effects.bloodSize;
			case EAnimatrixSetting::FxBloodBrightness: return weaponShown.effects.bloodBrightness;
			case EAnimatrixSetting::FxCutLifetime: return weaponShown.effects.cutLifetime;
			case EAnimatrixSetting::FxCutSize: return weaponShown.effects.cutSize;
			case EAnimatrixSetting::FxCutSpacing: return weaponShown.effects.cutSpacing;
			case EAnimatrixSetting::FxDripInterval: return weaponShown.effects.dripInterval;
			case EAnimatrixSetting::HeadwearScale: return t.armour.headwear.scale;
			case EAnimatrixSetting::HeadwearClearance: return t.armour.headwear.clearance;
			case EAnimatrixSetting::HeadwearVerticalOffset: return t.armour.headwear.verticalOffset;
			case EAnimatrixSetting::HeadwearTilt: return t.armour.headwear.tiltDegrees;
			case EAnimatrixSetting::HeadwearThickness: return t.armour.headwear.thickness;
			case EAnimatrixSetting::HeadwearCrownHeight: return t.armour.headwear.crownHeight;
			case EAnimatrixSetting::HeadwearBrimWidth: return t.armour.headwear.brimWidth;
			case EAnimatrixSetting::HeadwearBrimCurl: return t.armour.headwear.brimCurl;
			case EAnimatrixSetting::HeadwearCrownFlare: return t.armour.headwear.crownFlare;
			case EAnimatrixSetting::HeadwearRingCount: return (float)t.armour.headwear.ringCount;
			case EAnimatrixSetting::HeadwearEyeSlotHeight: return t.armour.headwear.eyeSlotHeight;
			case EAnimatrixSetting::HeadwearEyeSlotAngle: return t.armour.headwear.eyeSlotAngleDeg;
			case EAnimatrixSetting::HeadwearVisorProjection: return t.armour.headwear.visorProjection;
			case EAnimatrixSetting::HeadwearCrownPoint: return t.armour.headwear.crownPoint;
			case EAnimatrixSetting::HeadwearNasalLength: return t.armour.headwear.nasalLength;
			case EAnimatrixSetting::HeadwearNasalWidth: return t.armour.headwear.nasalWidth;
			case EAnimatrixSetting::HeadwearNasalProjection: return t.armour.headwear.nasalProjection;
			case EAnimatrixSetting::HeadwearBonnetBrimDepth: return t.armour.headwear.bonnetBrimDepth;
			case EAnimatrixSetting::HeadwearBonnetBrimFlare: return t.armour.headwear.bonnetBrimFlare;
			case EAnimatrixSetting::HeadwearBonnetCrownHeight: return t.armour.headwear.bonnetCrownHeight;
			case EAnimatrixSetting::HeadwearBonnetRibbonLength: return t.armour.headwear.bonnetRibbonLength;
			case EAnimatrixSetting::HeadwearGloss: return t.armour.headwear.gloss;
			case EAnimatrixSetting::ArmourCuirassClearance: return t.armour.cuirassClearance;
			case EAnimatrixSetting::ArmourCuirassThickness: return t.armour.cuirassThickness;
			case EAnimatrixSetting::ArmourCuirassLowerTrim: return t.armour.cuirassLowerTrim;
			case EAnimatrixSetting::ArmourCuirassUpperTrim: return t.armour.cuirassUpperTrim;
			case EAnimatrixSetting::ArmourStrapWidth: return t.armour.strapWidth;
			case EAnimatrixSetting::ArmourStrapThickness: return t.armour.strapThickness;
			case EAnimatrixSetting::ArmourLegRingCount: return (float)t.armour.legRingCount;
			case EAnimatrixSetting::ArmourLegClearance: return t.armour.legClearance;
			case EAnimatrixSetting::ArmourLegThickness: return t.armour.legThickness;
			case EAnimatrixSetting::ArmourPoleynRadius: return t.armour.poleynRadius;
			case EAnimatrixSetting::ArmourArmRingCount: return (float)t.armour.armRingCount;
			case EAnimatrixSetting::ArmourArmClearance: return t.armour.armClearance;
			case EAnimatrixSetting::ArmourArmThickness: return t.armour.armThickness;
			case EAnimatrixSetting::ArmourCouterRadius: return t.armour.couterRadius;
			case EAnimatrixSetting::ArmourGauntletClearance: return t.armour.gauntletClearance;
			case EAnimatrixSetting::ArmourGauntletThickness: return t.armour.gauntletThickness;
			case EAnimatrixSetting::ArmourFingerStrapWidth: return t.armour.fingerStrapWidth;
			case EAnimatrixSetting::ArmourFingerStrapThickness: return t.armour.fingerStrapThickness;
			case EAnimatrixSetting::ArmourMetalGloss: return t.armour.metalGloss;
			case EAnimatrixSetting::ArmourSabatonLameCount: return (float)t.armour.sabatonLameCount;
			case EAnimatrixSetting::ArmourSabatonLameThickness: return t.armour.sabatonLameThickness;
			case EAnimatrixSetting::ArmourSabatonCuffHeight: return t.armour.sabatonCuffHeight;
			case EAnimatrixSetting::ArmourSabatonToePoint: return t.armour.sabatonToePoint;
			case EAnimatrixSetting::ArmourShieldScale: return t.armour.shieldScale;
			case EAnimatrixSetting::ArmourShieldThickness: return t.armour.shieldThickness;
			case EAnimatrixSetting::ArmourShieldCurvature: return t.armour.shieldCurvature;
			case EAnimatrixSetting::ArmourShieldBossRadius: return t.armour.shieldBossRadius;
			case EAnimatrixSetting::ArmourShieldFaceGloss: return t.armour.shieldFaceGloss;
			case EAnimatrixSetting::ArmourMailSize: return t.armour.mailSize;
			case EAnimatrixSetting::ArmourMailDensity: return t.armour.mailDensity;
			case EAnimatrixSetting::ButtonSize: return t.armour.buttons.sizeMm;
			case EAnimatrixSetting::ButtonSpacing: return t.armour.buttons.spacingMm;
			case EAnimatrixSetting::ButtonShadow: return t.armour.buttons.shadowStrength;
			case EAnimatrixSetting::ZipperLength: return t.armour.buttons.zipperLengthMm;
			case EAnimatrixSetting::ZipperPullPosition: return t.armour.buttons.zipperPullPosition;
			case EAnimatrixSetting::ZipperToothSize: return t.armour.buttons.zipperToothSizeMm;
			case EAnimatrixSetting::ShoeFootBend: return shoeDesignShown.footBendDegrees;
			case EAnimatrixSetting::ShirtGloss: return t.shirt.gloss;
			case EAnimatrixSetting::TrouserGloss: return t.trousers.gloss;
			case EAnimatrixSetting::SoleGloss: return t.soles.soleGloss;
			case EAnimatrixSetting::UpperGloss: return t.soles.upperGloss;
			case EAnimatrixSetting::ClothGloss: return clothShown.clothGloss;
			case EAnimatrixSetting::PoseBonePitch: return poseShown.pitchDeg;
			case EAnimatrixSetting::PoseBoneYaw: return poseShown.yawDeg;
			case EAnimatrixSetting::PoseBoneRoll: return poseShown.rollDeg;
			default: return 0;
			}
		}

		// A slider the user moved since the last update sets its setting, or its tuning of the walk. Otherwise it shows the stage's value, which keys, buttons, presets and the reset change too
		void UpdateSliders(const StageTelemetry& t, const Dolls::IK::WalkSettings& walk)
		{
			for (int32 i = 0; i < heelSlopeRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(heelSlopeRowsFighter[i], t);
				if (heelSlopeRows[i]) heelSlopeRows[i]->Panel().SetCollapsed(a.soles.upperStyle != EShoeUpperStyle::HeeledShoe);
			}
			for (int32 i = 0; i < wellingtonRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(wellingtonRowsFighter[i], t);
				if (wellingtonRows[i]) wellingtonRows[i]->Panel().SetCollapsed(a.soles.upperStyle != EShoeUpperStyle::Wellington);
			}
			for (int32 i = 0; i < swimsuitRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(swimsuitRowsFighter[i], t);
				if (swimsuitRows[i]) swimsuitRows[i]->Panel().SetCollapsed(a.bodywear.style != EBodywearStyle::VCutSwimsuit);
			}
			for (int32 i = 0; i < meshTopRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(meshTopRowsFighter[i], t);
				bool isMeshTop = a.bodywear.style == EBodywearStyle::VCutSwimsuit && a.bodywear.swimsuitMeshTop != ESwimsuitMeshTop::None;
				if (meshTopRows[i]) meshTopRows[i]->Panel().SetCollapsed(!isMeshTop);
			}
			for (int32 i = 0; i < underbustMeshRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(underbustMeshRowsFighter[i], t);
				bool isUnderbustMesh = a.bodywear.style == EBodywearStyle::VCutSwimsuit && a.bodywear.swimsuitMeshTop == ESwimsuitMeshTop::UnderbustTurtleneck;
				if (underbustMeshRows[i]) underbustMeshRows[i]->Panel().SetCollapsed(!isUnderbustMesh);
			}
			for (int32 i = 0; i < leotardRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(leotardRowsFighter[i], t);
				if (leotardRows[i]) leotardRows[i]->Panel().SetCollapsed(a.bodywear.style != EBodywearStyle::Leotard);
			}
			for (int32 i = 0; i < halterButtonRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(halterButtonRowsFighter[i], t);
				bool showHalter = a.bodywear.style == EBodywearStyle::Leotard && a.bodywear.leotardNeckline == Apparel::ELeotardNeckline::Halter;
				if (halterButtonRows[i]) halterButtonRows[i]->Panel().SetCollapsed(!showHalter);
			}
			for (int32 i = 0; i < zipperRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(zipperRowsFighter[i], t);
				bool showZip = ResolveBodywearClosure(a.armour.buttons, a.bodywear) == ArmourSettings::EBodywearClosure::Zip;
				if (zipperRows[i]) zipperRows[i]->Panel().SetCollapsed(!showZip);
			}
			for (int32 i = 0; i < meshBodysuitParamRowCount; i++)
			{
				const StageTelemetry& a = ApparelTelemetry(meshBodysuitParamRowsFighter[i], t);
				bool showBodysuitParams = a.bodywear.style == EBodywearStyle::Leotard && a.bodywear.leotardMeshBodysuit;
				if (meshBodysuitParamRows[i]) meshBodysuitParamRows[i]->Panel().SetCollapsed(!showBodysuitParams);
			}
			for (int32 pass = 0; pass < 8; pass++)
			{
				IGRWidgetDivision** rows = nullptr;
				int32* fighters = nullptr;
				int32 count = 0;
				switch (pass)
				{
				case 0: rows = hwCommonRows; fighters = hwCommonRowsFighter; count = hwCommonRowCount; break;
				case 1: rows = hwHatRows; fighters = hwHatRowsFighter; count = hwHatRowCount; break;
				case 2: rows = hwTopHatRows; fighters = hwTopHatRowsFighter; count = hwTopHatRowCount; break;
				case 3: rows = hwHelmRows; fighters = hwHelmRowsFighter; count = hwHelmRowCount; break;
				case 4: rows = hwArmetRows; fighters = hwArmetRowsFighter; count = hwArmetRowCount; break;
				case 5: rows = hwBascinetRows; fighters = hwBascinetRowsFighter; count = hwBascinetRowCount; break;
				case 6: rows = hwBonnetRows; fighters = hwBonnetRowsFighter; count = hwBonnetRowCount; break;
				default: rows = hwFabricAppearanceRows; fighters = hwFabricAppearanceRowsFighter; count = hwFabricAppearanceRowCount; break;
				}
				for (int32 i = 0; i < count; i++)
				{
					if (!rows[i]) continue;
					EHeadwearType hwType = ApparelTelemetry(fighters[i], t).armour.headwear.type;
					bool hwIsHat = hwType == EHeadwearType::Bowler || hwType == EHeadwearType::TopHat;
					bool hwIsArmet = hwType == EHeadwearType::Armet;
					bool hwIsBascinet = hwType == EHeadwearType::Bascinet;
					bool hwIsBonnet = hwType == EHeadwearType::PokeBonnet || hwType == EHeadwearType::SpoonBonnet || hwType == EHeadwearType::CapoteBonnet;
					bool show = true;
					switch (pass)
					{
					case 0: show = hwType != EHeadwearType::None; break;
					case 1: show = hwIsHat; break;
					case 2: show = hwType == EHeadwearType::TopHat; break;
					case 3: show = hwIsArmet || hwIsBascinet; break;
					case 4: show = hwIsArmet; break;
					case 5: show = hwIsBascinet; break;
					case 6: show = hwIsBonnet; break;
					default: show = hwIsHat || hwIsBonnet; break;
					}
					rows[i]->Panel().SetCollapsed(!show);
				}
			}
			EWalkTuning active = ActiveTuning();
			for (int32 i = 0; i < sliderCount; i++)
			{
				auto& row = sliders[i];
				bool isTuning = row.tuning != EWalkTuning::None;
				row.isActive = isTuning && row.tuning == active;

				double position = row.slider->Position();
				bool isFirst = row.lastPosition < -1.0e29;
				bool isShirtGeometry = !isTuning && (
					row.setting == EAnimatrixSetting::ShirtNarrowness ||
					row.setting == EAnimatrixSetting::ShirtLength ||
					row.setting == EAnimatrixSetting::ShirtSleeveLength ||
					row.setting == EAnimatrixSetting::ShirtUpperArmTaper ||
					row.setting == EAnimatrixSetting::ShirtWristTaper);
				if (isShirtGeometry && draggedSlider == i)
				{
					// Defer cloth re-drape until mouse release so dragging stays smooth while showing the live readout
					continue;
				}
				if (!isFirst && position != row.lastPosition && !isTuning && IsSliderRowLocked(row))
				{
					// A locked slider of another garment on a design screen: back to where it was, and the setting unchanged
					row.slider->SetPosition(row.lastPosition);
					continue;
				}
				if (!isFirst && position != row.lastPosition)
				{
					row.lastPosition = position;
					if (isTuning)
					{
						actions.SetWalkTuning(row.tuning, (float)position);
					}
					else
					{
						actions.SetApparelEditFighter(row.fighter);
						actions.SetSetting(row.setting, (float)(position * row.toSetting));
						actions.SetApparelEditFighter(0);
					}
				}
				else
				{
					double value = isTuning ? (double)GetWalkTuningValue(walk, row.tuning) : SettingOf(row.setting, ApparelTelemetry(row.fighter, t));
					double wanted = value / row.toSetting;
					if (isFirst || fabs(wanted - position) > 1.0e-4)
					{
						row.slider->SetPosition(wanted);
					}
					row.lastPosition = row.slider->Position();
				}
			}
		}

		// What the settings of each tab of tunings come to: the speeds the walk and the run can reach, which their strides and step times cap, and the limits of the lean
		void UpdateSummaries(const Dolls::IK::WalkSettings& w)
		{
			char text[160];
			float walkCap = w.maxStepMetres / max(0.01f, w.stepSeconds + w.doubleSupportSeconds);
			SafeFormat(text, "%.2f m/s, stride caps at %.2f", min(w.speed, walkCap), walkCap);
			SetIfChanged(summaryTexts[(int32)EPanelTab::Walk], summaryLines[(int32)EPanelTab::Walk], text);

			float runCap = w.runMaxStepMetres / max(0.01f, w.runStepSeconds - w.runFlightSeconds);
			SafeFormat(text, "%.2f m/s, stride caps at %.2f", min(w.runSpeed, runCap), runCap);
			SetIfChanged(summaryTexts[(int32)EPanelTab::Run], summaryLines[(int32)EPanelTab::Run], text);

			SafeFormat(text, "pitch %.1f deg, roll %.1f deg", w.maxLeanPitch.degrees, w.maxLeanRoll.degrees);
			SetIfChanged(summaryTexts[(int32)EPanelTab::Body], summaryLines[(int32)EPanelTab::Body], text);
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

		void Update(const StageTelemetry& t, const Dolls::IK::WalkSettings& walk, cstr presetName, cstr status) override
		{
			MergeCombatApparel(t);

			char line[TELEMETRY_LINES][160];
			SafeFormat(line[0], "%.2f of %.2f m/s%s", t.actualSpeed, t.targetSpeed, t.isPaused ? "  PAUSED" : "");
			SafeFormat(line[1], "%.2f s  %.2f m  laps %d", t.simSeconds, t.distance, t.wraps);
			SafeFormat(line[2], "%d  %.0f /min  run %.2f%s", t.steps, t.cadence, t.runBlend, t.isAirborne ? "  AIR" : "");
			SafeFormat(line[3], "%s  sole %+.3f m", t.leftPlanted ? "planted " : "swinging", t.leftFootHeight);
			SafeFormat(line[4], "%s  sole %+.3f m", t.rightPlanted ? "planted " : "swinging", t.rightFootHeight);
			SafeFormat(line[5], "%.3f m  drop %.3f  %s", t.hipHeight, t.pelvisDrop, WalkStateName(t.walkState));
			SafeFormat(line[6], "%.0f deg  tilt %+.0f  zoom x%.2f", t.viewYaw.degrees, t.viewPitch.degrees, t.viewZoom);
			SafeFormat(line[7], "%d bones, %d drawn, %d lit%s", t.skeletonBones, t.boneSegments, t.highlightedSegments, t.areBonesDrawn || !t.showBones || t.bodyTransparency > 0 ? "" : " (opaque)");
			if (t.hasModelMetrics)
			{
				FormatHeightBothUnits(line[8], t.modelHeightMetres);
				FormatWeightBothUnits(line[9], t.modelWeightKg);
			}
			else
			{
				SafeFormat(line[8], "-");
				SafeFormat(line[9], "-");
			}

			for (int32 i = 0; i < TELEMETRY_LINES; i++)
			{
				SetIfChanged(telemetryTexts[i], telemetryLines[i], line[i]);
			}

			char title[256];
			SafeFormat(title, "Animatrix - %s", presetName && *presetName ? presetName : "(no preset)");
			SetIfChanged(titleText, lastTitle, title);
			UpdateStatus(status);
			UpdateSummaries(walk);

			// Toggles flip themselves when clicked, so each is put as the stage has it, which the click changed through the actions. The tabs are put as the panel has them
			for (int32 i = 0; i < buttonCount; i++)
			{
				int32 buttonTab = TabOf(buttonActions[i]);
				if (buttonTab >= 0)
				{
					buttons[i]->SetPressedNoCallback(buttonTab == (int32)selectedTab);
				}
				else if (buttonActions[i] == EAnimatrixAction::ModeLocomotion || buttonActions[i] == EAnimatrixAction::ModeFace || buttonActions[i] == EAnimatrixAction::ModeWeapons || buttonActions[i] == EAnimatrixAction::ModeCloth || buttonActions[i] == EAnimatrixAction::ModeShoeDesign || buttonActions[i] == EAnimatrixAction::ModeShirtDesign || buttonActions[i] == EAnimatrixAction::ModeTrousersDesign || buttonActions[i] == EAnimatrixAction::ModeOutfitDesign || buttonActions[i] == EAnimatrixAction::ModeTightsDesign || buttonActions[i] == EAnimatrixAction::ModeBodywearDesign || buttonActions[i] == EAnimatrixAction::ModeKeyFramePose || buttonActions[i] == EAnimatrixAction::ModeHairEditor || buttonActions[i] == EAnimatrixAction::ModeBraidEditor || buttonActions[i] == EAnimatrixAction::ModeAnalysis)
				{
					EAnimatrixMode buttonMode =
						buttonActions[i] == EAnimatrixAction::ModeFace ? EAnimatrixMode::Face :
						buttonActions[i] == EAnimatrixAction::ModeWeapons ? EAnimatrixMode::Weapons :
						buttonActions[i] == EAnimatrixAction::ModeCloth ? EAnimatrixMode::Cloth :
						buttonActions[i] == EAnimatrixAction::ModeShoeDesign ? EAnimatrixMode::ShoeDesign :
						buttonActions[i] == EAnimatrixAction::ModeShirtDesign ? EAnimatrixMode::ShirtDesign :
						buttonActions[i] == EAnimatrixAction::ModeTrousersDesign ? EAnimatrixMode::TrousersDesign :
						buttonActions[i] == EAnimatrixAction::ModeOutfitDesign ? EAnimatrixMode::OutfitDesign :
						buttonActions[i] == EAnimatrixAction::ModeTightsDesign ? EAnimatrixMode::TightsDesign :
						buttonActions[i] == EAnimatrixAction::ModeBodywearDesign ? EAnimatrixMode::BodywearDesign :
						buttonActions[i] == EAnimatrixAction::ModeKeyFramePose ? EAnimatrixMode::KeyFramePose :
						buttonActions[i] == EAnimatrixAction::ModeHairEditor ? EAnimatrixMode::HairEditor :
						buttonActions[i] == EAnimatrixAction::ModeBraidEditor ? EAnimatrixMode::BraidEditor :
						buttonActions[i] == EAnimatrixAction::ModeAnalysis ? EAnimatrixMode::Analysis :
						EAnimatrixMode::Locomotion;
					buttons[i]->SetPressedNoCallback(buttonMode == mode);
				}
				else if (buttonActions[i] == EAnimatrixAction::ShoeLegOpaque)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.legMode == Apparel::ELegDisplayMode::Opaque);
				}
				else if (buttonActions[i] == EAnimatrixAction::ShoeLegTranslucent)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.legMode == Apparel::ELegDisplayMode::Translucent);
				}
				else if (buttonActions[i] == EAnimatrixAction::ShoeLegTranslucentWire)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.legMode == Apparel::ELegDisplayMode::TranslucentWire);
				}
				else if (buttonActions[i] == EAnimatrixAction::ShoeLegWireframe)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.legMode == Apparel::ELegDisplayMode::Wireframe);
				}
				else if (buttonActions[i] == EAnimatrixAction::ShoeLegHidden)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.legMode == Apparel::ELegDisplayMode::Hidden);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleShoeBones)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.showBones);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleShoeNormals)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.showNormals);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleShoeWinding)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.showWinding);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleShoeWireOverlay)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.showWireframeOverlay);
				}
				else if (buttonActions[i] == EAnimatrixAction::PainterModeSelect || buttonActions[i] == EAnimatrixAction::PainterModePaint)
				{
					buttons[i]->SetPressedNoCallback(buttonActions[i] == EAnimatrixAction::PainterModePaint ? shoeDesignShown.paintMode : !shoeDesignShown.paintMode);
				}
				else if (buttonActions[i] == EAnimatrixAction::PainterFillTriangle)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.paintFillMode == Apparel::EShoePaintFillMode::Triangle);
				}
				else if (buttonActions[i] == EAnimatrixAction::PainterFillQuad)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.paintFillMode == Apparel::EShoePaintFillMode::Quad);
				}
				else if (buttonActions[i] == EAnimatrixAction::PainterFillRing)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.paintFillMode == Apparel::EShoePaintFillMode::Ring);
				}
				else if (buttonActions[i] == EAnimatrixAction::PainterFillColumn)
				{
					buttons[i]->SetPressedNoCallback(shoeDesignShown.paintFillMode == Apparel::EShoePaintFillMode::Column);
				}
				else if (buttonActions[i] == EAnimatrixAction::GarmentBodyOpaque || buttonActions[i] == EAnimatrixAction::GarmentBodyTranslucent || buttonActions[i] == EAnimatrixAction::GarmentBodyTranslucentWire || buttonActions[i] == EAnimatrixAction::GarmentBodyWireframe || buttonActions[i] == EAnimatrixAction::GarmentBodyHidden || buttonActions[i] == EAnimatrixAction::ToggleGarmentBones || buttonActions[i] == EAnimatrixAction::ToggleGarmentNormals || buttonActions[i] == EAnimatrixAction::ToggleGarmentWinding || buttonActions[i] == EAnimatrixAction::ToggleGarmentWireOverlay || buttonActions[i] == EAnimatrixAction::ToggleGarmentSeams)
				{
					int32 gk = mode == EAnimatrixMode::TrousersDesign ? 1 : mode == EAnimatrixMode::OutfitDesign ? 2 : mode == EAnimatrixMode::TightsDesign ? 3 : mode == EAnimatrixMode::BodywearDesign ? 4 : 0;
					const auto& g = garmentDesignShown[gk];
					bool pressed = false;
					switch (buttonActions[i])
					{
					case EAnimatrixAction::GarmentBodyOpaque:          pressed = g.bodyMode == Apparel::ELegDisplayMode::Opaque; break;
					case EAnimatrixAction::GarmentBodyTranslucent:     pressed = g.bodyMode == Apparel::ELegDisplayMode::Translucent; break;
					case EAnimatrixAction::GarmentBodyTranslucentWire: pressed = g.bodyMode == Apparel::ELegDisplayMode::TranslucentWire; break;
					case EAnimatrixAction::GarmentBodyWireframe:       pressed = g.bodyMode == Apparel::ELegDisplayMode::Wireframe; break;
					case EAnimatrixAction::GarmentBodyHidden:          pressed = g.bodyMode == Apparel::ELegDisplayMode::Hidden; break;
					case EAnimatrixAction::ToggleGarmentBones:         pressed = g.showBones; break;
					case EAnimatrixAction::ToggleGarmentNormals:       pressed = g.showNormals; break;
					case EAnimatrixAction::ToggleGarmentWinding:       pressed = g.showWinding; break;
					case EAnimatrixAction::ToggleGarmentWireOverlay:   pressed = g.showWireframeOverlay; break;
					case EAnimatrixAction::ToggleGarmentSeams:         pressed = g.showSeamsOverlay; break;
					default: break;
					}
					buttons[i]->SetPressedNoCallback(pressed);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleClothWind)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isWindOn);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleClothDoll)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isDollShown);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleClothShirt)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isShirtOn);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleClothShirtWind)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isShirtWindOn);
				}
				else if (buttonActions[i] == EAnimatrixAction::CycleStageSkinLinks && mode == EAnimatrixMode::Cloth)
				{
					buttons[i]->SetPressedNoCallback(clothShown.skinLinkDebug != 0);
				}
				else if (buttonActions[i] == EAnimatrixAction::CycleStageSkinLinks && (mode == EAnimatrixMode::ShirtDesign || mode == EAnimatrixMode::OutfitDesign))
				{
					int32 gk = mode == EAnimatrixMode::OutfitDesign ? (int32)Apparel::EGarmentStudioKind::Outfit : (int32)Apparel::EGarmentStudioKind::Shirt;
					buttons[i]->SetPressedNoCallback(garmentDesignShown[gk].skinLinkDebug != 0);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleClothWireframe)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isWireframe);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleShirtDiag && mode == EAnimatrixMode::Cloth)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isDiagOverlay);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleWeaponVolumes)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.showVolumes);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleWeaponShirt)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.showShirt);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleWeaponAI)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.isAI);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleKill)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.isDead);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleWeaponKeyframes)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.isKeyframeMode);
				}
				else if (buttonActions[i] == EAnimatrixAction::WeaponCameraFollow || buttonActions[i] == EAnimatrixAction::WeaponCameraFree)
				{
					buttons[i]->SetPressedNoCallback((buttonActions[i] == EAnimatrixAction::WeaponCameraFree) == weaponShown.isFreeCamera);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleDummyMotion)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.isDummyMoving);
				}
				else if (buttonActions[i] == EAnimatrixAction::CombatModeSport || buttonActions[i] == EAnimatrixAction::CombatModeCombat)
				{
					bool isCombat = buttonActions[i] == EAnimatrixAction::CombatModeCombat;
					buttons[i]->SetPressedNoCallback(isCombat ? weaponShown.combatRules == ECombatRulesMode::Combat : weaponShown.combatRules == ECombatRulesMode::Sport);
				}
				else if (buttonActions[i] == EAnimatrixAction::DummyModeNone || buttonActions[i] == EAnimatrixAction::DummyModeDummy || buttonActions[i] == EAnimatrixAction::DummyModeOpponent)
				{
					ESparringMode buttonMode = buttonActions[i] == EAnimatrixAction::DummyModeNone ? ESparringMode::None : buttonActions[i] == EAnimatrixAction::DummyModeDummy ? ESparringMode::Dummy : ESparringMode::Opponent;
					buttons[i]->SetPressedNoCallback(buttonMode == weaponShown.dummyMode);
				}
				else if (buttonActions[i] == EAnimatrixAction::FileMenu)
				{
					buttons[i]->SetPressedNoCallback(IsFileMenuOpen());
				}
				else if (buttonActions[i] == EAnimatrixAction::KeyFramesMenu)
				{
					buttons[i]->SetPressedNoCallback(IsKeyFramesMenuOpen());
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleStageShirt && mode == EAnimatrixMode::Weapons)
				{
					buttons[i]->SetPressedNoCallback(weaponShown.showShirt);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleStageShirt && mode == EAnimatrixMode::Cloth)
				{
					buttons[i]->SetPressedNoCallback(clothShown.isShirtOn);
				}
				else if (buttonActions[i] == EAnimatrixAction::ToggleStageShirt && (mode == EAnimatrixMode::ShirtDesign || mode == EAnimatrixMode::OutfitDesign))
				{
					int32 gk = mode == EAnimatrixMode::OutfitDesign ? (int32)Apparel::EGarmentStudioKind::Outfit : (int32)Apparel::EGarmentStudioKind::Shirt;
					buttons[i]->SetPressedNoCallback(garmentDesignShown[gk].isShirtShown);
				}
				else if (buttonActions[i] == EAnimatrixAction::PoseToggleRestrictToGroup)
				{
					buttons[i]->SetPressedNoCallback(poseShown.restrictToGroup);
				}
				else if (buttonActions[i] == EAnimatrixAction::PoseToggleBones)
				{
					buttons[i]->SetPressedNoCallback(poseShown.showBones);
				}
				else if (buttonActions[i] == EAnimatrixAction::PoseToggleSeeThrough)
				{
					buttons[i]->SetPressedNoCallback(poseShown.bodyTranslucent);
				}
				else if (buttonActions[i] == EAnimatrixAction::HairToggleShow)
				{
					buttons[i]->SetPressedNoCallback(hairShown.showHair);
				}
				else if (buttonActions[i] == EAnimatrixAction::HairPartingMirror)
				{
					buttons[i]->SetPressedNoCallback(hairShown.selectedPartingMirrored);
				}
				else if (buttonActions[i] == EAnimatrixAction::HairPartingShow)
				{
					buttons[i]->SetPressedNoCallback(!hairShown.selectedPartingHidden);
				}
				else if (IsToggleOrChoice(buttonActions[i]))
				{
					buttons[i]->SetPressedNoCallback(IsPressed(buttonActions[i], ApparelTelemetry(buttonFighters[i], t)));
				}
			}

			// Each combo box shows the item whose radio button would be pressed. None, such as a custom colour, leaves the field blank
			for (int32 i = 0; i < comboCount; i++)
			{
				auto& row = combos[i];
				if (!row.combo) continue;
				int32 selected = -1;
				if (row.count > 0 && row.actions[0] == EAnimatrixAction::BodywearLeotardSleeveSleeveless)
				{
					const auto& sleeveWear = ApparelTelemetry(row.fighter, t).bodywear;
					row.halterDisabled = sleeveWear.style == Apparel::EBodywearStyle::Leotard && sleeveWear.leotardNeckline == ELeotardNeckline::Halter;
					if (row.halterDisabled)
					{
						if (row.combo->IsDropDownOpen()) row.combo->CloseDropDown();
						if (row.combo->Selection() != 0) row.combo->SetSelection(0); // Show the sleeveless cut without changing the stored choice
						continue;
					}
				}
				for (int32 k = 0; k < row.count; k++)
				{
					if (IsComboItemSelected(row.actions[k], ApparelTelemetry(row.fighter, t)))
					{
						selected = k;
						break;
					}
				}
				if (!row.combo->IsDropDownOpen() && row.combo->Selection() != selected)
				{
					row.combo->SetSelection(selected);
				}
			}

			UpdateSliders(t, walk);
			UpdateColourPickers(t);
			UpdateHint();
		}

		// Whether the item of a combo box is the choice the stage, or the design screen, has now: as its radio button was shown pressed
		bool IsComboItemSelected(EAnimatrixAction action, const StageTelemetry& t) const
		{
			switch (action)
			{
			case EAnimatrixAction::ShoeLegOpaque: return shoeDesignShown.legMode == Apparel::ELegDisplayMode::Opaque;
			case EAnimatrixAction::ShoeLegTranslucent: return shoeDesignShown.legMode == Apparel::ELegDisplayMode::Translucent;
			case EAnimatrixAction::ShoeLegTranslucentWire: return shoeDesignShown.legMode == Apparel::ELegDisplayMode::TranslucentWire;
			case EAnimatrixAction::ShoeLegWireframe: return shoeDesignShown.legMode == Apparel::ELegDisplayMode::Wireframe;
			case EAnimatrixAction::ShoeLegHidden: return shoeDesignShown.legMode == Apparel::ELegDisplayMode::Hidden;
			case EAnimatrixAction::PoseGroupFullBody: return poseShown.group == EPoseBoneGroup::FullBody;
			case EAnimatrixAction::PoseGroupHeadNeck: return poseShown.group == EPoseBoneGroup::HeadNeck;
			case EAnimatrixAction::PoseGroupLeftArm: return poseShown.group == EPoseBoneGroup::LeftArm;
			case EAnimatrixAction::PoseGroupRightArm: return poseShown.group == EPoseBoneGroup::RightArm;
			case EAnimatrixAction::PoseGroupLeftHand: return poseShown.group == EPoseBoneGroup::LeftHand;
			case EAnimatrixAction::PoseGroupRightHand: return poseShown.group == EPoseBoneGroup::RightHand;
			case EAnimatrixAction::PoseGroupLeftLeg: return poseShown.group == EPoseBoneGroup::LeftLeg;
			case EAnimatrixAction::PoseGroupRightLeg: return poseShown.group == EPoseBoneGroup::RightLeg;
			case EAnimatrixAction::PoseGroupLeftToes: return poseShown.group == EPoseBoneGroup::LeftToes;
			case EAnimatrixAction::PoseGroupRightToes: return poseShown.group == EPoseBoneGroup::RightToes;
			case EAnimatrixAction::PainterFillTriangle:
			case EAnimatrixAction::PainterFillQuad:
			case EAnimatrixAction::PainterFillRing:
			case EAnimatrixAction::PainterFillColumn:
				{
					Apparel::EShoePaintFillMode fill = shoeDesignShown.paintFillMode;
					if (mode != EAnimatrixMode::ShoeDesign)
					{
						int32 gk = mode == EAnimatrixMode::BodywearDesign ? (int32)Apparel::EGarmentStudioKind::Bodywear : (int32)Apparel::EGarmentStudioKind::Tights;
						fill = garmentDesignShown[gk].paintFillMode;
					}
					if (action == EAnimatrixAction::PainterFillQuad) return fill == Apparel::EShoePaintFillMode::Quad;
					if (action == EAnimatrixAction::PainterFillRing) return fill == Apparel::EShoePaintFillMode::Ring;
					if (action == EAnimatrixAction::PainterFillColumn) return fill == Apparel::EShoePaintFillMode::Column;
					return fill == Apparel::EShoePaintFillMode::Triangle;
				}
			case EAnimatrixAction::GarmentBodyOpaque:
			case EAnimatrixAction::GarmentBodyTranslucent:
			case EAnimatrixAction::GarmentBodyTranslucentWire:
			case EAnimatrixAction::GarmentBodyWireframe:
			case EAnimatrixAction::GarmentBodyHidden:
				{
					int32 gk = mode == EAnimatrixMode::TrousersDesign ? 1 : mode == EAnimatrixMode::OutfitDesign ? 2 : mode == EAnimatrixMode::TightsDesign ? 3 : mode == EAnimatrixMode::BodywearDesign ? 4 : 0;
					Apparel::ELegDisplayMode bodyMode = garmentDesignShown[gk].bodyMode;
					if (action == EAnimatrixAction::GarmentBodyTranslucent) return bodyMode == Apparel::ELegDisplayMode::Translucent;
					if (action == EAnimatrixAction::GarmentBodyTranslucentWire) return bodyMode == Apparel::ELegDisplayMode::TranslucentWire;
					if (action == EAnimatrixAction::GarmentBodyWireframe) return bodyMode == Apparel::ELegDisplayMode::Wireframe;
					if (action == EAnimatrixAction::GarmentBodyHidden) return bodyMode == Apparel::ELegDisplayMode::Hidden;
					return bodyMode == Apparel::ELegDisplayMode::Opaque;
				}
			case EAnimatrixAction::WeaponCameraFollow: return !weaponShown.isFreeCamera;
			case EAnimatrixAction::WeaponCameraFree: return weaponShown.isFreeCamera;
			case EAnimatrixAction::CombatViewFreeLook: return weaponShown.fpView == 0;
			case EAnimatrixAction::CombatViewFPMain: return weaponShown.fpView == 1;
			case EAnimatrixAction::CombatViewFPOpponent: return weaponShown.fpView == 2;
			case EAnimatrixAction::DummyModeNone: return weaponShown.dummyMode == ESparringMode::None;
			case EAnimatrixAction::PoseVariationOff: return !weaponShown.isPoseVariationOn;
			case EAnimatrixAction::PoseVariationOn: return weaponShown.isPoseVariationOn;
			case EAnimatrixAction::DummyModeDummy: return weaponShown.dummyMode == ESparringMode::Dummy;
			case EAnimatrixAction::DummyModeOpponent: return weaponShown.dummyMode == ESparringMode::Opponent;
			case EAnimatrixAction::CombatModeSport: return weaponShown.combatRules == ECombatRulesMode::Sport;
			case EAnimatrixAction::CombatModeCombat: return weaponShown.combatRules == ECombatRulesMode::Combat;
			case EAnimatrixAction::FxEnabledOff: return !weaponShown.effects.enabled;
			case EAnimatrixAction::FxEnabledOn: return weaponShown.effects.enabled;
			case EAnimatrixAction::CombatRecordToggle: return weaponShown.isRecording;
			case EAnimatrixAction::CombatRecordExpandToggle: return isRecordBufferExpanded;
			case EAnimatrixAction::AnalysisPlayPause: return analysisShown.isPlaying;
			case EAnimatrixAction::AnalysisToggleLoop: return analysisShown.isLooping;
			case EAnimatrixAction::BraidPatternPlain: return braidShown.settings.pattern == EBraidPattern::Plain;
			case EAnimatrixAction::BraidPatternRound4: return braidShown.settings.pattern == EBraidPattern::Round4;
			case EAnimatrixAction::BraidPatternFishtail: return braidShown.settings.pattern == EBraidPattern::Fishtail;
			case EAnimatrixAction::BraidPatternRope: return braidShown.settings.pattern == EBraidPattern::Rope;
			case EAnimatrixAction::BraidApplyTexture: return braidShown.showFibres;
			case EAnimatrixAction::BraidClearTexture: return !braidShown.showFibres;
			case EAnimatrixAction::HairPreviewColour: return hairShown.settings.previewMap == EHairMapPreview::Colour;
			case EAnimatrixAction::HairPreviewNormal: return hairShown.settings.previewMap == EHairMapPreview::Normal;
			case EAnimatrixAction::HairPreviewGloss: return hairShown.settings.previewMap == EHairMapPreview::Gloss;
			case EAnimatrixAction::HairPreviewAO: return hairShown.settings.previewMap == EHairMapPreview::AO;
			case EAnimatrixAction::HairPreviewTangent: return hairShown.settings.previewMap == EHairMapPreview::Tangent;
			case EAnimatrixAction::HairBunShapeRing: return hairShown.bunSettings.shape == 0;
			case EAnimatrixAction::HairBunShapePonytail: return hairShown.bunSettings.shape == 1;
			case EAnimatrixAction::HairBraidChannelRGB: return hairShown.braidChannel == 0;
			case EAnimatrixAction::HairBraidChannelR: return hairShown.braidChannel == 1;
			case EAnimatrixAction::HairBraidChannelG: return hairShown.braidChannel == 2;
			case EAnimatrixAction::HairBraidChannelB: return hairShown.braidChannel == 3;
			case EAnimatrixAction::HairBraidChannelA: return hairShown.braidChannel == 4;
			case EAnimatrixAction::HairBraidZoomAll: return hairShown.braidZoom == 0;
			case EAnimatrixAction::HairBraidZoomColour: return hairShown.braidZoom == 1;
			case EAnimatrixAction::HairBraidZoomNormal: return hairShown.braidZoom == 2;
			case EAnimatrixAction::HairBraidZoomSRMF: return hairShown.braidZoom == 3;
			case EAnimatrixAction::HairBraidZoomTangent: return hairShown.braidZoom == 4;
			case EAnimatrixAction::HairCardAdd: return hairShown.isPlanting;
			case EAnimatrixAction::HairPartingNew: return hairShown.isCreatingParting;
			default: return IsPressed(action, t);
			}
		}

		void SetPanelCollapsed(bool isCollapsed) override
		{
			if (panel) panel->Panel().SetCollapsed(isCollapsed);
			UpdateHint();
		}

		bool IsPanelCollapsed() const override
		{
			return panel ? panel->Panel().IsCollapsed() : true;
		}

		bool TryGetButtonCentre(EAnimatrixAction action, Vec2i& centre) const override
		{
			// Save is on more than one tab, so the button is the one on show
			for (int32 i = 0; i < buttonCount; i++)
			{
				if (buttonActions[i] == action && IsOnShow(buttons[i]->Panel()))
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

		static bool TryGetPointOnSlider(const SliderRow& row, float fraction, Vec2i& point)
		{
			if (!IsOnShow(row.slider->Panel()))
			{
				return false;
			}

			GuiRect rect = row.slider->Panel().AbsRect();
			int32 slot = Width(rect) - 2 * SLIDER_SLOT_PADDING;
			if (slot <= 0 || rect.bottom <= rect.top)
			{
				return false;
			}

			point = Vec2i{ rect.left + SLIDER_SLOT_PADDING + (int32)(clamp(fraction, 0.0f, 1.0f) * slot + 0.5f), (rect.top + rect.bottom) / 2 };
			return true;
		}

		bool TryGetSliderPoint(EAnimatrixSetting setting, float fraction, Vec2i& point) const override
		{
			for (int32 i = 0; i < sliderCount; i++)
			{
				if (sliders[i].tuning == EWalkTuning::None && sliders[i].setting == setting)
				{
					if (TryGetPointOnSlider(sliders[i], fraction, point)) return true;
				}
			}

			return false;
		}

		bool TryGetTuningSliderPoint(EWalkTuning tuning, float fraction, Vec2i& point) const override
		{
			for (int32 i = 0; i < sliderCount; i++)
			{
				if (tuning != EWalkTuning::None && sliders[i].tuning == tuning)
				{
					return TryGetPointOnSlider(sliders[i], fraction, point);
				}
			}

			return false;
		}

		bool IsSliderRowLocked(const SliderRow& sr) const
		{
			for (int32 i = 0; i < clothingRowCount; i++)
			{
				if (clothingRows[i].row == sr.row) return IsRowLocked(clothingRows[i]);
			}
			return false;
		}

		// True if the mouse event is for a locked clothing row, so GR must not have it. A left press on a locked row is swallowed until it is released,
		// and so are moves over a locked row, so it does not light up under the cursor, unless the left button went down elsewhere, as on a slider being dragged
		bool BlocksClothingMouse(const MouseEvent& me) override
		{
			bool over = IsOverLockedClothing(me.cursorPos);
			if (me.HasFlag(MouseEvent::LDown))
			{
				clothingPressBlocked = over;
				clothingPressFree = !over;
			}
			bool blocked = clothingPressBlocked || (over && !clothingPressFree);
			if (me.HasFlag(MouseEvent::LUp))
			{
				clothingPressBlocked = false;
				clothingPressFree = false;
			}
			return blocked;
		}

		// If a channel box of a colour picker that the design screen locks has the keyboard focus, takes the focus away. True if it did, so the key that found it is not typed into it
		bool DropLockedColourFocus() override
		{
			int64 focus = platform.graphics.GR.GetFocusId();
			if (focus < 0) return false;
			for (int32 i = 0; i < CLOTHING_COLOUR_COUNT; i++)
			{
				if (!colourPickers[i] || IsGroupAllowed(mode, GroupOfColourPart(i))) continue;
				for (int32 c = 0; c < 4; c++)
				{
					auto* editor = colourPickers[i]->ChannelEditor(c);
					if (editor && editor->Panel().Id() == focus)
					{
						platform.graphics.GR.SetFocus(-1);
						return true;
					}
				}
			}
			return false;
		}

		// Dims the locked rows of the clothing panel, drawn over GR so they read as disabled
		void DrawLockedClothing(Graphics::IGuiRenderContext& g) override
		{
			bool any = false;
			for (int32 i = 0; i < clothingRowCount && !any; i++) any = IsRowLocked(clothingRows[i]);
			if (!any) return;

			g.SetNormalBitmapRendering();
			const GuiRect clip = ClothingClipRect();
			RGBAb dim(16, 16, 20, 150);
			Graphics::SpriteVertexData sprite{ 1.0f, 0, 0, 0 }; // The vertex colour, not a bitmap
			for (int32 i = 0; i < clothingRowCount; i++)
			{
				if (!IsRowLocked(clothingRows[i])) continue;
				GuiRect r = clothingRows[i].row->Panel().AbsRect();
				r.left = max(r.left, clip.left);
				r.top = max(r.top, clip.top);
				r.right = min(r.right, clip.right);
				r.bottom = min(r.bottom, clip.bottom);
				if (r.right <= r.left || r.bottom <= r.top) continue;
				float x0 = (float)r.left, y0 = (float)r.top, x1 = (float)r.right, y1 = (float)r.bottom;
				Graphics::GuiVertex quad[6] =
				{
					Graphics::GuiVertex{ { x0, y0 }, { { 0, 0 }, 0.0f }, sprite, dim },
					Graphics::GuiVertex{ { x1, y0 }, { { 0, 0 }, 0.0f }, sprite, dim },
					Graphics::GuiVertex{ { x1, y1 }, { { 0, 0 }, 0.0f }, sprite, dim },
					Graphics::GuiVertex{ { x1, y1 }, { { 0, 0 }, 0.0f }, sprite, dim },
					Graphics::GuiVertex{ { x0, y1 }, { { 0, 0 }, 0.0f }, sprite, dim },
					Graphics::GuiVertex{ { x0, y0 }, { { 0, 0 }, 0.0f }, sprite, dim }
				};
				g.AddTriangle(quad);
				g.AddTriangle(quad + 3);
			}
		}

		int32 HoveredPartingGenerateSide(Vec2i p) const override
		{
			if (!panel || panel->Panel().IsCollapsed()) return -1;
			for (int32 s = 0; s < 2; s++)
			{
				if (!partingGenerateButton[s]) continue;
				auto& bp = partingGenerateButton[s]->Panel();
				if (bp.IsCollapsedOrAncestorCollasped()) continue;
				if (IsInside(bp.AbsRect(), p)) return s;
			}
			return -1;
		}

		bool IsOverPanel(Vec2i p) const override
		{
			// The toolbar and the open File menu are the panel's too, so a click there neither turns the view nor sculpts
			if (toolbar && IsInside(toolbar->Panel().AbsRect(), p)) return true;
			if (clothingPanel && !clothingPanel->Panel().IsCollapsed() && IsInside(clothingPanel->Panel().AbsRect(), p)) return true;
			if (hairCardPanel && !hairCardPanel->Panel().IsCollapsed() && IsInside(hairCardPanel->Panel().AbsRect(), p)) return true;
			if (IsFileMenuOpen() && IsInside(fileMenu->Panel().AbsRect(), p)) return true;
			if (IsKeyFramesMenuOpen() && IsInside(keyFramesMenu->Panel().AbsRect(), p)) return true;

			if (!panel || panel->Panel().IsCollapsed())
			{
				return false;
			}

			return IsInside(panel->Panel().AbsRect(), p);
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
