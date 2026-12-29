// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once
#include <rococo.types.h>

#ifndef ROCOCO_GUI_RETAINED_API
#define ROCOCO_GUI_RETAINED_API __declspec(dllimport) 
#endif

namespace Rococo
{
	struct KeyboardEvent;
	struct MouseEvent;
}

namespace Rococo::Game::Options
{
	DECLARE_ROCOCO_INTERFACE IBoolInquiry;
	DECLARE_ROCOCO_INTERFACE IChoiceInquiry;
	DECLARE_ROCOCO_INTERFACE IScalarInquiry;
	DECLARE_ROCOCO_INTERFACE IStringInquiry;
	DECLARE_ROCOCO_INTERFACE IGameOptions;
}

namespace Rococo::Sex
{
	DECLARE_ROCOCO_INTERFACE ISExpression;
	typedef const ISExpression& cr_sex;
}

namespace Rococo::Gui
{
	struct GameOptionConfig;

	DECLARE_ROCOCO_INTERFACE IGRImage;
	DECLARE_ROCOCO_INTERFACE IGRImageSupervisor;
	DECLARE_ROCOCO_INTERFACE IGRPanel;
	DECLARE_ROCOCO_INTERFACE IGRWidget;
	DECLARE_ROCOCO_INTERFACE IGRWidgetSupervisor;
	DECLARE_ROCOCO_INTERFACE IGRSystem;
	DECLARE_ROCOCO_INTERFACE IGRWidgetEditBox;
	DECLARE_ROCOCO_INTERFACE IGRCustodian;
	DECLARE_ROCOCO_INTERFACE IGRWidgetViewport;
	DECLARE_ROCOCO_INTERFACE IGRPanelWatcher;
	DECLARE_ROCOCO_INTERFACE IGRWidgetScrollableMenu;
	DECLARE_ROCOCO_INTERFACE IGRWidgetComboBox;
	DECLARE_ROCOCO_INTERFACE IGRWidgetButton;
	DECLARE_ROCOCO_INTERFACE IGRWidgetManager;
	DECLARE_ROCOCO_INTERFACE IGRWidgetSupervisor;

#pragma pack(push, 1)
	struct GRCursorClick
	{
		uint16 LeftButtonDown : 1;
		uint16 LeftButtonUp : 1;
		uint16 RightButtonDown : 1;
		uint16 RightButtonUp : 1;
		uint16 MidButtonDown : 1;
		uint16 MidButtonUp : 1;
		uint16 xButton1Down : 1;
		uint16 xButton1Up : 1;
		uint16 xButton2Down : 1;
		uint16 xButton2Up : 1;
		uint16 MouseVWheel : 1; // Vertical wheel
		uint16 MouseHWheel : 1; // Horizontal wheel
		uint16 Unknown : 4;
	};

	struct GRPanelEvent
	{
		int64 panelId;
		IGRPanel* panel;
		GuiRect absRect;
	};

	ROCOCO_INTERFACE IGRPanelEventBuilder
	{
		virtual IGRPanelEventBuilder& operator += (const GRPanelEvent& ev) = 0;
	};

	struct IGREventHistory
	{
		virtual void RecordWidget(IGRWidget& widget) = 0;
	};

	enum class EGRCursorIcon
	{
		Unspecified,
		Invisible,
		Arrow,
		LeftAndRightDragger
	};

	struct GRKeyContextFlags
	{
		int32 isCtrlHeld : 1;
		int32 isShiftHeld : 1;
		int32 isAltHeld : 1;
	};

	struct GRCursorEvent
	{
		IGREventHistory& history;
		const Vec2i position;
		const int64 eventId;
		const GRCursorClick click;
		EGRCursorIcon nextIcon;
		int32 wheelDelta;
		GRKeyContextFlags context;
	};

	struct GRKeyEvent
	{
		IGREventHistory& history;
		const int64 eventId;
		const KeyboardEvent& osKeyEvent;
		GRKeyContextFlags context;
	};
#pragma pack(pop)

	struct GRIdWidget
	{
		cstr Name;
	};

	enum class EGREventRouting
	{
		NextHandler,
		Terminate
	};

	ROCOCO_INTERFACE IGRLayout
	{
		virtual void Layout(IGRPanel& panel, const GuiRect& absRect) = 0;
	};

	ROCOCO_INTERFACE IGRLayoutSupervisor: IGRLayout
	{
		virtual void Free() = 0;
	};

	enum class EGRAlignment : uint64
	{
		None = 0,
		Left = 1,
		Right = 2,
		Top = 4,
		Bottom = 8,
		HCentre = 3,
		VCentre = 12,
		AutoFonts = 16, // Flag that indicates something in the render chain will try to select the best font for rendering (situation dependent)
		DrawAlignmentEdge = 32 // Generally used for debugging - this highlights the text rect
	};

	enum class GRFontId: size_t
	{
		NONE = -1,
	};

	struct GRAlignmentFlags
	{
		int32 alignmentFlags = 0;

		GRAlignmentFlags() {}

		ROCOCO_GUI_RETAINED_API GRAlignmentFlags(cstr textRepresentation);

		GRAlignmentFlags& Add(EGRAlignment alignment)
		{
			alignmentFlags |= (int32)alignment;
			return *this;
		}

		GRAlignmentFlags& Remove(EGRAlignment alignment)
		{
			alignmentFlags &= ~(int32)alignment;
			return *this;
		}

		bool HasAllFlags(EGRAlignment alignment) const
		{
			return (alignmentFlags & (int32)alignment) == (int32)alignment;
		}

		bool HasSomeFlags(EGRAlignment alignment) const
		{
			return (alignmentFlags & (int32)alignment) != 0;
		}

		bool IsHCentred() const
		{
			return HasAllFlags(EGRAlignment::HCentre) || !HasSomeFlags(EGRAlignment::HCentre);
		}

		bool IsVCentred() const
		{
			return HasAllFlags(EGRAlignment::VCentre) || !HasSomeFlags(EGRAlignment::VCentre);
		}

		bool IsLeft() const
		{
			return HasAllFlags(EGRAlignment::Left) && !HasSomeFlags(EGRAlignment::Right);
		}

		bool IsRight() const
		{
			return HasAllFlags(EGRAlignment::Right) && !HasSomeFlags(EGRAlignment::Left);
		}

		bool IsTop() const
		{
			return HasAllFlags(EGRAlignment::Top) && !HasSomeFlags(EGRAlignment::Bottom);
		}

		bool IsBottom() const
		{
			return HasAllFlags(EGRAlignment::Bottom) && !HasSomeFlags(EGRAlignment::Top);
		}
	};

	enum class ECharSet
	{
		ANSI = 0
	};

	struct FontSpec
	{
		ECharSet CharSet = ECharSet::ANSI;
		cstr FontName = nullptr;
		bool Italic = false;
		bool Bold = false;
		bool Underlined = false;
		int CharHeight = 12;
	};

	ROCOCO_INTERFACE IGRFonts
	{
		virtual GRFontId BindFontId(const FontSpec & desc) = 0;
		virtual Vec2i EvaluateMinimalSpan(GRFontId fontId, const fstring& text, Vec2i extraSpan) const = 0;
		virtual int GetFontHeight(GRFontId id) const = 0;
	};

	ROCOCO_INTERFACE IGRImages
	{
		// The caller will grab the reference to the image and is responsible for calling IGRImage->Free() when the image is no longer used.
		// The debug hint may be used in error message to help narrow down the source of the error. The error message will typically display the imagePath
		 virtual IGRImageSupervisor* CreateImageFromPath(cstr debugHint, cstr imagePath) = 0;
	};

	struct CaretSpec
	{
		// Either inserting (true) or overwriting (false)
		bool IsInserting = false;
		int32 CaretPos = 0; // Byte offset into the UTF-8 text, at a code point boundary, of the character at which the caret is rendered. At or beyond the text length, or negative, the caret is at the end
		RGBAb CaretColour1;
		RGBAb CaretColour2;

		// Blinks per second: <= 0 use caret colour1, > 10 use caret colour 2, and between 1 and 10, alternative between them at the specified blink rate
		int BlinksPerSecond = 0;

		// Height in pixels of the caret - should generally be determined by the size of the font. 1 is good for small fonts, large fonts should be 2+.
		int LineThickness = 1;
	};

	struct GRVertex
	{
		Vec2i position{ 0,0 };
		RGBAb colour;
	};

	struct GRTriangle
	{
		GRVertex a;
		GRVertex b;
		GRVertex c;
	};

	enum class EGRRectStyle
	{
		SHARP = 0,
		ROUNDED,
		ROUNDED_WITH_BLUR
	};

	DECLARE_ROCOCO_INTERFACE IGRRenderContextDebugger;

	ROCOCO_GUI_RETAINED_API IGRRenderContextDebugger& GetNullDebugger();

	// The interface to the platform dependent rendering of the retained GUI
	ROCOCO_INTERFACE IGRRenderContext
	{
		// Get some kind of hover point for the cursor
		virtual Vec2i CursorHoverPoint() const = 0;

		// It is up to the renderer to decide if a panel is hovered.
		virtual bool IsHovered(IGRPanel& panel) const = 0;	

		// Get the screen dimensions
		virtual GuiRect ScreenDimensions() const = 0;

		/* heading: 0 = N, E = 90 etc */
		virtual void DrawDirectionArrow(const GuiRect& absRect, RGBAb colour, Degrees heading) = 0;

		virtual void DrawLine(Vec2i start, Vec2i end, RGBAb colour) = 0;

		virtual void DrawImageStretched(IGRImage& image, const GuiRect& absRect) = 0;
		virtual void DrawImageUnstretched(IGRImage& image, const GuiRect& absRect, GRAlignmentFlags alignment) = 0;

		virtual void DrawRect(const GuiRect& absRect, RGBAb colour, EGRRectStyle rectStyle = EGRRectStyle::SHARP, int cornerRadius = 4) = 0;
		virtual void DrawRectEdge(const GuiRect& absRect, RGBAb bottomLeftColour, RGBAb topRightColour, EGRRectStyle rectStyle = EGRRectStyle::SHARP, int cornerRadius = 4) = 0;

		// Queues an edge rect for rendering after everything else of lower priority has been rendered. Used for highlighting
		virtual void DrawRectEdgeLast(const GuiRect& absRect, RGBAb bottomLeftColour, RGBAb topRightColour) = 0;

		virtual void DrawEditableText(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour, const CaretSpec& caret) = 0;

		virtual void DrawParagraph(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour) = 0;
		virtual void DrawText(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour) = 0;

		virtual void DrawTriangles(const GRTriangle* triangles, size_t nTriangles) = 0;

		// Causes all render operations to complete
		virtual void Flush() = 0;

		virtual void EnableScissors(const GuiRect& scissorRect) = 0;
		virtual void DisableScissors() = 0;
		virtual bool TryGetScissorRect(GuiRect& scissorRect) const = 0;

		virtual IGRFonts& Fonts() = 0;
		virtual IGRImages& Images() = 0;

		virtual IGRRenderContextDebugger& Debugger() = 0;
	};

	enum class EGRSchemeColourSurface
	{
		NONE = 0,
		BACKGROUND,
		OCCLUSION_SURFACE,
		BUTTON,
		BUTTON_EDGE_TOP_LEFT,
		BUTTON_EDGE_BOTTOM_RIGHT,
		BUTTON_IMAGE_FOG, // Colour, typically with mid alpha values that fogs out an image when it is not activated
		BUTTON_SHADOW,
		BUTTON_TEXT,
		MENU_BUTTON,
		MENU_BUTTON_EDGE_TOP_LEFT,
		MENU_BUTTON_EDGE_BOTTOM_RIGHT,
		MENU_BUTTON_TEXT,
		CONTAINER_BACKGROUND,
		CONTAINER_TOP_LEFT,
		LABEL_BACKGROUND,
		LABEL_SHADOW,
		CONTAINER_BOTTOM_RIGHT,
		SCROLLER_BUTTON_BACKGROUND,
		SCROLLER_BUTTON_TOP_LEFT,
		SCROLLER_BUTTON_BOTTOM_RIGHT,
		SCROLLER_BAR_BACKGROUND,
		SCROLLER_BAR_TOP_LEFT,
		SCROLLER_BAR_BOTTOM_RIGHT,
		SCROLLER_SLIDER_BACKGROUND,
		SCROLLER_SLIDER_TOP_LEFT,
		SCROLLER_SLIDER_BOTTOM_RIGHT,
		SCROLLER_TRIANGLE_NORMAL,
		SLIDER_BACKGROUND,
		SLIDER_SLOT_EDGE_1,
		SLIDER_SLOT_EDGE_2,
		SLIDER_SLOT_BACKGROUND,
		SLIDER_GUAGE,
		EDITOR,
		READ_ONLY_TEXT,
		TEXT,
		GAME_OPTION_BACKGROUND, // Gives the background colour in a game option title
		CAROUSEL_BACKGROUND, // Gives the background colour of a carousel inner rect
		CAROUSEL_DROP_DOWN_BACKGROUND, // Gives the background colour of a carousel's drop down items.
		CAROUSEL_DROP_DOWN_TEXT, // Gives the text colour of a carousel's drop down items.
		CAROUSEL_TEXT, // Gives the text colour of a carousel
		CAROUSEL_TOP_LEFT,
		CAROUSEL_BOTTOM_RIGHT,
		GAME_OPTION_TEXT, // Gives the text colour in a game option title
		GAME_OPTION_DISABLED_BACKGROUND, // // Gives the background colour in a disabled game option
		GAME_OPTION_DISABLED_TEXT, // Gives the text colour in a game option title when the option is not currently selectable
		NAME_TEXT, // Gives the label colour in a name-value pair
		VALUE_TEXT, // For name-value pairs, specifies the font colour for values
		FOCUS_RECTANGLE, // The rectangle surrounding a control to indicate focus, separate from the controls own focus settings
		EDIT_TEXT, // Text colour when editor box is focused
		SPLITTER_BACKGROUND,
		SPLITTER_EDGE,
		ROW_COLOUR_ODD, // Some tables use odd and even colour rows, this sets the colour for the odd rows.
		ROW_COLOUR_EVEN, // See ROW_COLOUR_ODD,
		COLLAPSER_TITLE_DEPTH_EVEN, // If supported by the collapser tree, colours collapser title backgrounds with even depth
		COLLAPSER_TITLE_DEPTH_ODD, // If supported by the collapser tree, colours collapser title backgrounds with odd depth
		COLLAPSER_TITLE_TEXT, // If supported by the collapser tree, colours collapser text
		COLLAPSER_TITLE_SHADOW, // The shadow coloour of the title text
		GAME_OPTION_TOP_LEFT,
		GAME_OPTION_BOTTOM_RIGHT,
		GAME_OPTION_CHILD_SPACER, // Gives the colour of a spacer between game options
		PORTRAIT_BAND_COLOUR, // Gives the colour of the bands that appear to the sides of the portrait when the aspect ratio of the panel does not match the image
		INVALID_TEXT, // Text colour of an edit box whose validator rejects its text. If no colour is set for it, a light red is used
		USER_DEFINED_START_INDEX = 7000 // Make this the last index, then users can cast a surface to this enum + delta of their choice
	};

	enum class EGRColourSpec
	{
		None,
		ForAllRenderStates,
		ForAllPressedStates,
		ForAllFocusedStates,
		ForAllHoveredStates
	};

	// GRWidgetRenderState -> int32 combination of state bits. Pass by value rather than constant reference
	struct GRWidgetRenderState
	{
		struct Bits
		{
			uint32 pressed : 1;
			uint32 hovered : 1;
			uint32 focused : 1;
		};

		union Value
		{
			Bits bitValues;
			uint32 intValue;
		} value;

		GRWidgetRenderState(bool pressed, bool hovered, bool focused)
		{
			value.intValue = 0;
			value.bitValues.focused = focused;
			value.bitValues.hovered = hovered;
			value.bitValues.pressed = pressed;
		}

		GRWidgetRenderState& Pressed()
		{
			value.bitValues.pressed = 1;
			return *this;
		}

		GRWidgetRenderState& Focused()
		{
			value.bitValues.focused = 1;
			return *this;
		}

		GRWidgetRenderState& Hovered()
		{
			value.bitValues.hovered = 1;
			return *this;
		}

		template<class T> static void ForEachPermutation(T t);

		bool operator == (GRWidgetRenderState other) const
		{
			return other.value.intValue == value.intValue;
		}

		bool operator != (GRWidgetRenderState other) const
		{
			return !(other == *this);
		}
	};

	inline GRWidgetRenderState GRWRS()
	{
		return GRWidgetRenderState(false, false, false);
	}

	template<class T> void GRWidgetRenderState::ForEachPermutation(T t)
	{
		t(GRWRS());
		t(GRWidgetRenderState(true, false, false));
		t(GRWidgetRenderState(false, true, false));
		t(GRWidgetRenderState(true, true, false));
		t(GRWidgetRenderState(false, false, true));
		t(GRWidgetRenderState(true, false, true));
		t(GRWidgetRenderState(false, true, true));
		t(GRWidgetRenderState(true, true, true));
	}

	ROCOCO_GUI_RETAINED_API void CopyColour(IGRPanel& src, IGRPanel& target, EGRSchemeColourSurface srcSurface, EGRSchemeColourSurface trgSurface, GRWidgetRenderState rs);
	ROCOCO_GUI_RETAINED_API void CopyAllColours(IGRPanel& src, IGRPanel& target, EGRSchemeColourSurface srcSurface, EGRSchemeColourSurface trgSurface);


	inline GRWidgetRenderState GRWidgetRenderState_HoveredOnly() { return GRWidgetRenderState(false, true, false); }

	ROCOCO_INTERFACE IGRScheme
	{
		virtual RGBAb GetColour(EGRSchemeColourSurface surface, GRWidgetRenderState state) const = 0;
		virtual void SetColour(EGRSchemeColourSurface surface, RGBAb colour, GRWidgetRenderState state) = 0;
		virtual void SetColour(EGRSchemeColourSurface surface, RGBAb colour, EGRColourSpec spec) = 0;
		virtual bool TryGetColour(EGRSchemeColourSurface surface, RGBAb& colour, GRWidgetRenderState state) const = 0;
	};

	ROCOCO_GUI_RETAINED_API void SetUniformColourForAllRenderStates(IGRScheme& scheme, EGRSchemeColourSurface surface, RGBAb colour);
	ROCOCO_GUI_RETAINED_API void SetUniformColourForALlFocusedStates(IGRScheme& scheme, EGRSchemeColourSurface surface, RGBAb colour);
	ROCOCO_GUI_RETAINED_API void SetUniformColourForALlHoveredStates(IGRScheme& scheme, EGRSchemeColourSurface surface, RGBAb colour);
	ROCOCO_GUI_RETAINED_API void SetUniformColourForAllRenderStates(IGRPanel& panel, EGRSchemeColourSurface surface, RGBAb colour);

	ROCOCO_INTERFACE IGRSchemeSupervisor : IGRScheme
	{
		virtual void Free() = 0;
	};

	IGRSchemeSupervisor* CreateGRScheme();

	enum class EGRWidgetEventType
	{
		BUTTON_CLICK,
		RADIO_SELECT, // A radio button has been selected
		BUTTON_KEYPRESS_DOWN, // // A key was pressed while the button had focus, and the meta data contains the vkey code
		BUTTON_KEYPRESS_UP, // A key was released while the button had focus, and the meta data contains the vkey code
		BOOL_CHANGED, // A boolean valued control was changed. The meta data int is 0 for false and not zero for true
		CHOICE_MADE, // A choice was selected, the meta data contains the key
		EDITOR_UPDATED, // Cast WidgetEvent to WidgetEvent_EditorUpdated
		DROP_DOWN_COLLAPSED, // The drop down control collapsed
		DROP_DOWN_EXPANDED, // The drop down control expanded
		BUTTON_CLICK_OUTSIDE, // A control captured a mouse click outside of its panel's AbsRect
		SCROLLER_RELEASED, // A scroll button was released by letting go of the mouse button 
		ON_HINT_HOVER, // A hint was hovered with a mouse move event
		GET_HINT_HOVER, // Retrieve the last hint that was hovered over
		SLIDER_HELD, // A slider was clicked down with the cursor
		SLIDER_NEW_POS, // Slider position changed
		UPDATED_CLIENTAREA_HEIGHT, // A viewport client-area control calculated its new height (passed to iMetaData). The viewport caches this and applies it in its LayoutAfterExpand, or else during the next layout
		ARE_DESCENDANTS_OBSCURED,
		USER_DEFINED = 1025
	};

	enum class EGREditorEventType: int
	{
		ClickFocused,
		CharAppended,
		CharBackspaced,
		CharDeleted,
		SetText,

		// The user clicks return or selects another control, usually treated as committing the edit
		LostFocus
	};

	// How far an edit to a value in a property widget has got
	enum class EGRValueChange
	{
		// The user changed the value without committing it, such as with a keystroke. Sent for each change
		Editing,

		// The value was committed, by Enter in an editor, a spinner arrow, a dialog, or a setter called with notify true
		Committed
	};

	struct GRWidgetEvent
	{
		EGRWidgetEventType eventType; // What kind of event this is
		int64 panelId;			// Valid as long as the underlying widget that sent the event is not destroyed
		int64 iMetaData;		// Valid as long as the underlying widget that sent the event is not destroyed, or its meta data changed
		cstr sMetaData;			// Valid as long as the underlying widget that sent the event is not destroyed, or its meta data changed
		Vec2i clickPosition;	// Cursor location when the event was triggered. If irrelevant is undefined
		bool isCppOnly;			// True if C++ is expected to handle the event, false if script languages hosted by C++ are expected to handle it
	};

	struct IGRCustodian;

	struct GRRealtimeConfig
	{
		// Typically -1 is correct under Windows, 1 indicates to scroll in the opposite direction. The OS may independently allow the user to flip the scroll direction
		int32 VerticalScrollerWheelScaling = -1;
	};

	// Gives the number of pixels between an anchored side and the parent control. Implicit construction order is Left, Right, Top, Bottom
	struct GRAnchorPadding
	{
		int32 left = 0;
		int32 right = 0;
		int32 top = 0;
		int32 bottom = 0;
	};

	enum class EGRSelectionChangeOrigin
	{
		VMenuKeyNav,
		CarouselLRArrows,
		ScalarChangeKey,
		ButtonClick
	};

	ROCOCO_INTERFACE IGRSelectionChangeHandler
	{
		virtual void OnSelectionChanged(IGRPanel& panel, EGRSelectionChangeOrigin origin) = 0;
	};

	ROCOCO_INTERFACE IGRPanelRoot
	{
		// Redirects all mouse events to the target panel, until it is either destroyed, another panel is captured, or ReleaseCursor is called on this interface
		virtual void CaptureCursor(IGRPanel & panel) = 0;

		// Returns the Id of the captured panel, or -1, if no capture exists
		virtual int64 CapturedPanelId() const = 0;

		// Queue a garbage collect for the next render cycle
		virtual void QueueGarbageCollect() = 0;

		// Sets the id of the capture panel to -1. No panel with id -1 can exist.
		virtual void ReleaseCursor() = 0;

		// The platform dependent custodian that handles platform dependent issues for the GUI
		virtual IGRCustodian& Custodian() = 0;

		// The visual scheme of the panel system
		virtual IGRScheme& Scheme() = 0;

		// the Gui Retained object that houses the root
		virtual IGRSystem& GR() = 0;

		virtual Vec2i ScreenDimensions() const = 0;

		virtual void NotifySelectionChanged(IGRPanel& panel, EGRSelectionChangeOrigin origin) = 0;

		// The handler must remain valid for the lifetime of the Gui system, or until a the method is called again. Null => no handler
		virtual void SetSelectionChangeHandler(IGRSelectionChangeHandler* handler) = 0;
	};

	ROCOCO_INTERFACE IGRPanelRenderer
	{
		virtual void PreRender(IGRPanel& panel, const GuiRect & absRect, IGRRenderContext & g) = 0;
		virtual void PostRender(IGRPanel& panel, const GuiRect& absRect, IGRRenderContext& g) = 0;
		virtual bool IsReplacementForWidgetRendering(IGRPanel& panel) const = 0;
	};

	// Contains useful bit states for each panel in the retained gui
	enum class EGRPanelFlags: int64
	{
		None = 0,
		AcceptsFocus = 1,
		// using tab to navigate a panel's children cycles through to the first if the final one is already focused
		CycleTabsEndlessly = 2,

		// A rectangle can be drawn over the panel to indicate some other overlaying control has modality (such as a floating menu)
		OcclusionSurface = 4
	};

	// The base class from which queriable interfaces are derived. Used by QueryInterface methods herein
	ROCOCO_INTERFACE IGRBase
	{
		virtual void NullFunction() {};
	};

	ROCOCO_INTERFACE IGRFocusNotifier: IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual EFlowLogic OnDeepChildFocusSet(int64 panelId) = 0;
	};

	enum class ELayoutDirection
	{
		// With none, the children are expected to have their parent offset assigned manually
		None,

		// The parent modifies the children's parent offsets so that widgets are laid out from left to right
		LeftToRight,

		// The parent modifies the children's parent offsets so that widgets are laid out from right to left
		RightToLeft,

		// The parent modifies the children's parent offsets so that widgets are laid out from top to bottom
		TopToBottom,

		// The parent modifies the children's parent offsets so that widgets are laid out from bottom to top
		BottomToTop
	};

	enum class EGRFillStyle
	{
		SOLID = 0,
		SMOOTH,
		BANNER
	};

	struct DescAndIndex
	{
		cstr desc;
		int index;
	};

	enum class EGRNavigationDirection
	{
		None = 0, // This must come first
		Left,
		Right,
		Up,
		Down,
		Count // This must come last
	};

	// Represents the underlying widget slot. This is a better mechanism than having a base widget, which imposes class derivation issues
	ROCOCO_INTERFACE IGRPanel
	{
		// Add a descendant panel.desc to the list of navigation targets. The first matching description is taken to be the target
		virtual void AddNavigationTarget(cstr target) = 0;

		// Set which panel description to search for when a direction change is made to the nagiagtion system
		virtual IGRPanel& Set(EGRNavigationDirection direction, cstr desc) = 0;

		virtual IGRPanel* Navigate(EGRNavigationDirection direction) = 0;

		virtual IGRPanel* FindDescendantByDesc(cstr desc) = 0;

		// Append a useful debugging string to the builder
		virtual void AppendDesc(Strings::StringBuilder& sb) = 0;

		// Assign a useful debugging string to the panel.
		virtual void SetDesc(cstr text) = 0;

		// Assign a hint string to the panel, used for pop-up hints and hint boxes
		virtual void SetHint(cstr text) = 0;

		// Retrieve the current hint. If empty, returns an empty string
		virtual cstr Hint() const = 0;

		// Enumerate the panel and its ancestors for a colour, if none found returns the second argument (which defaults to bright red).
		virtual RGBAb GetColour(EGRSchemeColourSurface surface, GRWidgetRenderState state, RGBAb defaultColour = RGBAb(255,0,0,255)) const = 0;

		// Enumerate the panel and its ancestors for a colour
		virtual bool TryGetColour(EGRSchemeColourSurface surface, RGBAb& colour, GRWidgetRenderState state) const = 0;

		// Creates a local visual scheme if one does not exist, then maps a colour to the local scheme.
		virtual IGRPanel& Set(EGRSchemeColourSurface surface, RGBAb colour, GRWidgetRenderState state) = 0;

		// Creates a local visual scheme if one does not exist, then maps a colour to the local scheme.
		virtual IGRPanel& Set(EGRSchemeColourSurface surface, RGBAb colour, EGRColourSpec spec) = 0;

		virtual IGRPanel& SetPaddingAsPercentage(bool left, bool right, bool top, bool bottom) = 0;

		virtual int32 ChildPadding() const = 0;
		virtual IGRPanel& SetChildPadding(int32 delta) = 0;

		virtual void MarkForDelete() = 0;
		virtual bool IsMarkedForDeletion() const = 0;
		virtual IGRPanel* Parent() = 0;
		virtual EGREventRouting NotifyAncestors(GRWidgetEvent& widgetEvent, IGRWidget& widget) = 0;
		virtual IGRWidget& Widget() = 0;
		// Sets the span without changing the sizing rules. If a rule is ExpandToParent, FitChildren or a percentage, the next layout overwrites that axis, so use SetConstantWidth/Height for a lasting size
		virtual IGRPanel& Resize(Vec2i span) = 0;

		virtual IGRPanel& SetFillStyle(EGRFillStyle style) = 0;
		virtual EGRFillStyle FillStyle() const = 0;

		virtual IGRPanel& SetRectStyle(EGRRectStyle style) = 0;
		virtual EGRRectStyle RectStyle() const = 0;

		virtual IGRPanel& SetCornerRadius(int radius) = 0;
		virtual int CornerRadius() const = 0;

		// The (dx, dy) offset delta from the top left of the parent (inside its left and top padding) to the top left of the child.
		// Only lasts if the parent's layout direction is None: the flowing directions (the default is LeftToRight) recompute every child offset in each layout
		virtual IGRPanel& SetParentOffset(Vec2i offset) = 0;
		// Returns the child with the given index. If the index does not map to a child it returns nullptr
		virtual IGRPanel* GetChild(int32 index) = 0;
		virtual Vec2i Span() const = 0;
		virtual Vec2i ParentOffset() const = 0;
		virtual IGRPanelRoot& Root() const = 0;
		virtual IGRPanel& AddChild() = 0;
		// If callback is not null then is invoked for each child. The number of children is returned
		virtual int32 EnumerateChildren(IEventCallback<IGRPanel>* callback) = 0;
		virtual int64 Id() const = 0;
		virtual GuiRect AbsRect() const = 0;
		virtual IGRPanel& CaptureCursor() = 0;
		virtual GRAnchorPadding Padding() = 0;

		// Overwrites the padding for an anchor
		virtual IGRPanel& Set(GRAnchorPadding padding) = 0;

		virtual IGRPanel& Add(EGRPanelFlags flag) = 0;

		virtual bool HasFlag(EGRPanelFlags flag) const = 0;

		virtual IGRPanel& Remove(EGRPanelFlags flag) = 0;

		// Returns the boolean collapsed state
		virtual bool IsCollapsed() const = 0;

		// Returns true if any only it is either collapsed or it has a collapsed ancestor
		virtual bool IsCollapsedOrAncestorCollasped() const = 0;

		virtual IGRPanel& FocusAndNotifyAncestors() = 0;
		virtual bool HasFocus() const = 0;

		virtual void SetClipChildren(bool enabled) = 0;
		virtual bool DoesClipChildren() const = 0;

		// Get extra rendering before and after widget rendering for the panel
		virtual IGRPanelRenderer* GetPanelRenderer() = 0;

		// Sets the boolean collapsed state. If collapsed a panel and its descendants will not be rendered or laid out
		virtual void SetCollapsed(bool isCollapsed) = 0;

		virtual void SetRenderLast(bool isRenderingLast) = 0;

		// Called when associated expressions are no longer valid references
		virtual void ClearAssociatedExpressions() = 0;

		// Return the expression associated with the panel, or nullptr if none exist
		virtual const Sex::ISExpression* GetAssociatedSExpression() const = 0;

		// Set an expression to associate with this panel
		virtual void SetAssociatedSExpression(Sex::cr_sex s) = 0;

		// For some control clipping is done by a panel other than itself. This method allows the clipping panel to be selected
		// Clipping panels must have SetClipChildren(true) to be effective. If null, no clipping takes place
		virtual void SetClippingPanel(IGRPanel* panel) = 0;

		// Add extra rendering before and after widget rendering for the panel
		virtual IGRPanel& SetPanelRenderer(IGRPanelRenderer* renderer) = 0;

		virtual IGRPanel& SetLayoutDirection(ELayoutDirection direction) = 0;

		virtual IGRPanel& SetFitChildrenHorizontally() = 0;

		virtual IGRPanel& SetFitChildrenVertically() = 0;

		virtual IGRPanel& SetConstantWidth(int width, bool isPercentage = false) = 0;

		virtual IGRPanel& SetConstantHeight(int height, bool isPercentage = false) = 0;

		virtual IGRPanel& SetConstantSpan(Vec2i span) = 0;

		virtual IGRPanel& SetExpandToParentHorizontally() = 0;

		virtual IGRPanel& SetExpandToParentVertically() = 0;

		// Assigns a new panel watcher, and returns the address of the last one. Can return null if none was assigned (the default)
		// Mainly used to debug sizing operations
		virtual IGRPanelWatcher* SetPanelWatcher(IGRPanelWatcher* newWatcher) = 0;

		virtual EGREventRouting RouteToParent(GRWidgetEvent& ev) = 0;

		virtual DescAndIndex GetNextNavigationTarget(cstr panelDesc) = 0;
		virtual DescAndIndex GetPreviousNavigationTarget(cstr panelDesc) = 0;

		// Returns the text description for the panel. Used for debugging and navigation. The pointer may be invalidated by use of other methods in the API
		virtual cstr Desc() const = 0;

		// Prepare panel and its widget for use in the widget tree. An exception is thrown if a panel's internal state is inconsistent with the tree
		virtual void PrepPanelAndDescendants() = 0;
	};

	// Interface used internally by the GUI retained implementation. Clients of the API only see IGRPanel(s)
	ROCOCO_INTERFACE IGRPanelSupervisor : IGRPanel
	{
		// Serialize the panel interiors for debugging. Do not include id, desc or absRect
		virtual void AppendDebugInfo(Strings::StringBuilder & sb) = 0;
		// A dangerous function, particularly if called within a recursive query. Ensure it is not called on children that are referenced in the callstack
		virtual void ClearChildren() = 0;
		virtual void GarbageCollectRecursive() = 0;
		virtual void Layout() = 0;
		virtual void RenderRecursive(IGRRenderContext& g, const GuiRect& clipRect, bool isRenderingFirstLayer, int64 focusId) = 0;
		virtual EGREventRouting RouteCursorClickEvent(GRCursorEvent& ce, bool filterChildrenByParentRect) = 0;
		virtual void BuildWidgetCallstackRecursiveUnderPoint(Vec2i point, IGRPanelEventBuilder& wb) = 0;
		virtual void BuildCursorMovementHistoryRecursive(GRCursorEvent& ce, IGRPanelEventBuilder& wb) = 0;
		virtual void SetWidget(IGRWidgetSupervisor& widget) = 0;
		virtual void ReleasePanel() = 0;
		virtual void OnTick(float dt) = 0;
	};

	ROCOCO_INTERFACE IGRRenderContextDebugger
	{
		virtual void BeginRenderRecursive(IGRPanelSupervisor & panel, const GuiRect& clipRect, bool isRenderingFirstLayer, int64 focusId) = 0;
		virtual void EndRenderRecursive(IGRPanelSupervisor & panel) = 0;
		virtual void TakeSnapshot(const char* snapShotName, IGRPanelSupervisor& panel) = 0;
	};

	enum class EGRQueryInterfaceResult
	{
		SUCCESS,
		NOT_IMPLEMENTED,
		INVALID_ID
	};

	ROCOCO_INTERFACE IGRWidget : IGRBase
	{
		[[nodiscard]] ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) = 0;

		virtual cstr GetImplementationTypeName() const = 0;
		[[nodiscard]] ROCOCO_GUI_RETAINED_API IGRWidgetManager& Manager();
		[[nodiscard]] ROCOCO_GUI_RETAINED_API IGRWidgetSupervisor& Supervisor();
	};

	inline bool operator == (IGRWidget& src, IGRWidget& target)
	{
		return &src == &target;
	}

	inline bool operator != (IGRWidget& src, IGRWidget& target)
	{
		return &src != &target;
	}

	ROCOCO_INTERFACE IGRWidgetDebugger : IGRBase
	{
		// Append internal info to a debug string. Do not include panel info, the implementation name, control characters or arbitrary strings. Keep the logs simple
		virtual void AppendToDebugger(Rococo::Strings::StringBuilder& sb) = 0;
		[[nodiscard]] ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
	};

	ROCOCO_INTERFACE IGRPanelWatcher : IGRBase
	{
		virtual void OnSetConstantHeight(IGRPanel& panel, int height) = 0;
		virtual void OnSetConstantWidth(IGRPanel& panel, int width) = 0;
		virtual void OnSetAbsRect(IGRPanel& panel, const GuiRect& absRect) = 0;
		[[nodiscard]] ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
	};

	ROCOCO_INTERFACE IGRWidgetManager : IGRWidget
	{
		[[nodiscard]] ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		virtual EGREventRouting OnChildEvent(GRWidgetEvent& widgetEvent, IGRWidget& sourceWidget) = 0;
		virtual EGREventRouting OnCursorClick(GRCursorEvent& ce) = 0;
		virtual void OnCursorEnter() = 0;
		virtual void OnCursorLeave() = 0;
		virtual EGREventRouting OnCursorMove(GRCursorEvent& ce) = 0;
		virtual EGREventRouting OnKeyEvent(GRKeyEvent& keyEvent) = 0;

		// Invoked by the IGRRetained render call
		virtual void Render(IGRRenderContext& g) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetLayout : IGRBase
	{
		// Called top-down for the whole tree before the fit pass. Spans of expanding panels and all absolute rects are still those of the previous frame
		virtual void LayoutBeforeFit() = 0;

		// Called top-down for the whole tree after the fit pass and before the expand pass
		virtual void LayoutBeforeExpand() = 0;

		// Called during the expand pass once this panel's own span is final for the frame, before its children are expanded.
		// Spans, offsets and sizing rules set on children here are used by their descendants in the same frame. Absolute rects are still from the previous frame
		virtual void LayoutAfterExpand() = 0;

		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
	};

	ROCOCO_INTERFACE IGRWidgetSupervisor: IGRWidgetManager
	{
		// Invoked by the IGRRetained instance management logic
		virtual void Free() = 0;
		virtual void OnTick(float dt) = 0;
	};

	template<class CAST_TO_THIS_INTERFACE> inline CAST_TO_THIS_INTERFACE* Cast(IGRWidget& widget, cstr interfaceId)
	{
		IGRBase* castBase = nullptr;
		auto result = widget.QueryInterface(&castBase, interfaceId);
		return result == EGRQueryInterfaceResult::SUCCESS ? static_cast<CAST_TO_THIS_INTERFACE*>(castBase) : nullptr;
	};

	template<class CAST_TO_THIS_CLASS> inline CAST_TO_THIS_CLASS* Cast(IGRWidget& widget)
	{
		return Cast<CAST_TO_THIS_CLASS>(widget, CAST_TO_THIS_CLASS::InterfaceId());
	};

	enum class EGRClickCriterion
	{
		OnDown, // Click event fires when the left button down event is routed to the button widget (THIS IS THE DEFAULT)
		OnUp, // Click event when the left button up event is routed to the button widget
		OnDownThenUp // Click event when the left button is down, the cursor remains in the button rectangle, and then the left button is released.
	};

	enum class EGREventPolicy
	{
		PublicEvent, // The widget notifies the GR custodian that an event has fired (THIS IS THE DEFAULT)
		NotifyAncestors, // The widget notifies the chain of parents that an event has fired. If nothing terminates it, the root panel makes it a public event		
	};

	struct GRControlMetaData
	{
		int64 intData = 0;
		cstr stringData = nullptr; // If nullptr is provided, the meta data is stored as an empty string and retrieved as an empty string

		static GRControlMetaData None()
		{
			return { 0,nullptr };
		}
	};

	struct GRButtonFlags
	{
		uint32 isMenu : 1;
		uint32 forSubMenu : 1;
		uint32 isEnabled : 1;
		uint32 isRaised : 1;
	};

	// The platform independent view of the platform dependent image associated with some widget
	ROCOCO_INTERFACE IGRImage
	{
		virtual bool Render(IGRPanel& panel, GRAlignmentFlags alignment, Vec2i spacing, bool isStretched, IGRRenderContext& rc) = 0;
		virtual Vec2i Span() const = 0;
	};

	ROCOCO_INTERFACE IGRImageSupervisor : IGRImage
	{
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetText : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual void FitTextH() = 0;
		virtual void FitTextV() = 0;
		[[nodiscard]] virtual int TextWidth() const = 0;
		virtual IGRWidgetText& SetAlignment(GRAlignmentFlags alignment, Vec2i spacing) = 0;
		virtual IGRWidgetText& SetBackColourSurface(EGRSchemeColourSurface surface) = 0;
		virtual IGRWidgetText& SetFont(GRFontId fontId) = 0;
		virtual IGRWidgetText& SetText(cstr text) = 0;
		virtual IGRWidgetText& SetTextColourSurface(EGRSchemeColourSurface surface) = 0;
		virtual IGRWidgetText& SetTextColourShadowSurface(EGRSchemeColourSurface surface) = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		virtual bool IsObscure() const = 0;
	};

	// Which side of its target rectangle a floating hint prefers to sit on
	enum class EGRHintSide
	{
		Left,
		Right,
		Above,
		Below
	};

	// Where a floating hint was placed, in screen pixels
	struct GRHintPlacement
	{
		GuiRect rect;       // The whole box, which never overlaps the target and lies inside the bounds
		EGRHintSide side;   // The side of the target it landed on, which is the opposite of the preferred side if that had no room
		int32 lineCount;    // Lines of the text after wrapping
		bool isTruncated;   // True if the bounds were too short for all the lines of the text
	};

	// A box with a title and a paragraph of text that floats beside a target rectangle, such as the row of a control the cursor is over, to describe it. It is a child of a panel that covers the area it may float in,
	// usually the client area of a frame, whose layout direction is None so that the hint's parent offset is its own to set; that panel's rectangle is the bounds the box is kept inside.
	// The box is drawn last, over every other widget (IGRPanel::SetRenderLast), and takes no mouse events, so the cursor passes through to what is beneath. It is styled by the scheme of its panel:
	// CONTAINER_BACKGROUND, CONTAINER_TOP_LEFT and CONTAINER_BOTTOM_RIGHT for its body and edge, and by default NAME_TEXT for the title and TEXT for the paragraph. It starts hidden
	ROCOCO_INTERFACE IGRWidgetFloatingHint : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		// The fonts of the title and of the paragraph
		virtual void SetFonts(GRFontId titleFont, GRFontId bodyFont) = 0;

		// The widest the box may be in pixels, the padding between its edge and its text, and the gap kept between it and its target and between it and the edges of the bounds
		virtual void SetMetrics(int32 maxWidth, int32 padding, int32 gap) = 0;

		// The scheme colours of the title and of the paragraph
		virtual void SetTextColourSurfaces(EGRSchemeColourSurface titleSurface, EGRSchemeColourSurface bodySurface) = 0;

		// Shows the hint, its text wrapped at spaces to the width of the box, level with the target on the preferred side, or on the opposite side if the preferred has no room, kept inside the bounds.
		// The text and the title are copied. Returns false, and hides the hint, if it fits on neither side without covering the target, or the bounds are empty
		virtual bool Show(cstr title, cstr text, const GuiRect& target, EGRHintSide preferredSide) = 0;

		virtual void Hide() = 0;
		[[nodiscard]] virtual bool IsShown() const = 0;

		// Where the hint was last placed. False if it is hidden
		[[nodiscard]] virtual bool TryGetPlacement(GRHintPlacement& placement) const = 0;

		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
	};

	enum class EGRButtonEventType
	{
		None,
		ButtonClicked
	};

	struct ButtonEvent
	{
		EGRButtonEventType type;
		IGRWidgetButton& button;

		// Initially set to NextHandler. if at least one button event handler sets routing to Terminate, then routing terminates AFTER all handlers have been notified
		// If not event handler sets Terminate, events are passed on to the normal button handler mechanism
		EGREventRouting routing;
	};

	ROCOCO_INTERFACE IGRWidgetButton : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		virtual IGRWidgetButton& FocusOnMouseMove(bool focusOnMouseMove) = 0;

		virtual IGRWidgetButton& SetBackSurface(EGRSchemeColourSurface backSurface) = 0;

		virtual IGRWidgetButton& SetTextSurface(EGRSchemeColourSurface textSurface) = 0;

		// Sets the rule by which events are fired
		virtual IGRWidgetButton& SetClickCriterion(EGRClickCriterion criterion) = 0;

		// Set what happens when the button is fired
		virtual IGRWidgetButton& SetEventPolicy(EGREventPolicy policy) = 0;

		// Sets the image icon path for the button in the raised and pressed state. It is up to the custodian to decide how to interpret the path as an image and how to render it
		// The custodian decides if/when to prioritize the image over the title
		virtual IGRWidgetButton& SetImagePath(cstr imagePath) = 0;

		// Sets the image icon path for the button in a raised state. It is up to the custodian to decide how to interpret the path as an image and how to render it
		// The custodian decides if/when to prioritize the image over the title.
		virtual IGRWidgetButton& SetRaisedImagePath(cstr imagePath) = 0;

		// Sets the image icon path for the button in a pressed state. It is up to the custodian to decide how to interpret the path as an image and how to render it
		// The custodian decides if/when to prioritize the image over the title.
		virtual IGRWidgetButton& SetPressedImagePath(cstr imagePath) = 0;

		// Sets user meta data for the button
		virtual IGRWidgetButton& SetMetaData(const GRControlMetaData& metaData, bool isEventHandlerCPPOnly) = 0;

		virtual IGRWidgetButton& SetPressedNoCallback(bool pressed) = 0;

		// Sets the display text for the button
		virtual IGRWidgetButton& SetTitle(cstr text) = 0;

		virtual IGRWidgetButton& SetFontId(GRFontId id, bool substituteBetterFontAccordingly = true) = 0;

		virtual void FitTextHorizontally() = 0;
		virtual void FitTextVertically() = 0;

		// Gets the display text and returns its length. If the buffer is insufficient, the result is truncated
		virtual size_t GetTitle(char* titleBuffer, size_t nBytes) const = 0;

		virtual IGRWidgetButton& SetAlignment(GRAlignmentFlags alignment, Vec2i spacing) = 0;

		// Returns meta data set with SetMetaData. The pointers are valid until meta data is changed or the control is destroyed
		[[nodiscard]] virtual GRControlMetaData MetaData() = 0;

		[[nodiscard]] virtual GRButtonFlags ButtonFlags() const = 0;

		virtual void MakeToggleButton() = 0;

		virtual void SetStretchImage(bool isStretched) = 0;

		// By default buttons are triggered when the ENTER key is raised. Calling this method ensures that a trigger is is made only when the key is pressed
		virtual void TriggerOnKeyDown() = 0;

		[[nodiscard]] virtual IGRPanel& Panel() = 0;

		[[nodiscard]] virtual Vec2i ImageSpan() const = 0;

		// Compute the least required span to contain the image and/or the title
		[[nodiscard]] virtual Vec2i MinimalSpan() const = 0;

		virtual void Toggle() = 0;

		virtual void Subscribe(IEventCallback<ButtonEvent>& eventHandler) = 0;
		virtual void Unsubscribe(IEventCallback<ButtonEvent>& eventHandler) = 0;
	};

	// A drop-down combo box that looks like a Win32 combo box: a field showing the selected item, an arrow button on its right, and a dropped list of the items.
	// It is drawn by the GR, not a Win32 control. Choosing an item tells the subscribers, with the index and the id given to AddItem
	struct GRComboBoxEvent
	{
		IGRWidgetComboBox* combo = nullptr;
		int32 index = -1;
		int64 id = 0;
	};

	ROCOCO_INTERFACE IGRWidgetComboBox : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		virtual void AddItem(cstr caption, int64 id) = 0;
		virtual void ClearItems() = 0;
		[[nodiscard]] virtual int32 ItemCount() const = 0;
		[[nodiscard]] virtual int64 ItemId(int32 index) const = 0;
		[[nodiscard]] virtual int32 Selection() const = 0;
		virtual void SetSelection(int32 index) = 0; // Without telling the subscribers. -1 for none
		virtual void SetFont(GRFontId fontId) = 0;
		virtual void Subscribe(IEventCallback<GRComboBoxEvent>& eventHandler) = 0;
		virtual void Unsubscribe(IEventCallback<GRComboBoxEvent>& eventHandler) = 0;
		[[nodiscard]] virtual bool IsDropDownOpen() const = 0;
		virtual void CloseDropDown() = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetCarousel : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		virtual void AddOption(cstr name, cstr caption, cstr hint) = 0;
		virtual void Advance(int delta) = 0;
		virtual void FlipDropDown() = 0;
		virtual void SetActiveChoice(cstr name) = 0;
		[[nodiscard]] virtual IGRWidgetScrollableMenu& DropDown() = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual void SetDisableCarouselWhenDropDownVisible(bool isDisabledAccordingly) = 0;
		virtual void SetFont(GRFontId fontId) = 0;
		virtual void SetOptionPadding(GRAnchorPadding padding) = 0;
	};

	enum class EGRRadioNavigation
	{
		None,
		Horizontal,
		Vertical
	};

	ROCOCO_INTERFACE IGRWidgetRadioButtons : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		virtual void AddButtonToGroup(cstr description) = 0;
		virtual void AddTab(cstr meta, cstr toggleTarget) = 0;
		virtual void SetDefaultButton(cstr description) = 0;
		virtual void SetNavigation(EGRRadioNavigation navigation) = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetScrollableMenu : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		virtual void AddOption(cstr name, cstr caption, cstr hint) = 0;
		virtual int ComputeDomainHeight() const = 0;
		[[nodiscard]] virtual IGRWidgetButton* GetButtonUnderPoint(Vec2i position) = 0;

		// Sent by the container to indicate it is about to be rendered for the first time after a period of invisibility
		virtual void OnVisible() = 0;
		virtual void SetOptionFont(GRFontId fontId) = 0;
		virtual void SetOptionPadding(const GRAnchorPadding& padding) = 0;
		virtual Vec2i LastComputedButtonSpan() const = 0;
		virtual void SignalButtonClick(int optionIndex) = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;		
		[[nodiscard]] virtual IGRWidgetViewport& Viewport() = 0;
	};

	struct SliderDesc; // Defined in rococo.gui.retained.ex.h
	typedef void (*FN_RENDER_SLIDER)(IGRRenderContext& g, SliderDesc& slider);

	ROCOCO_INTERFACE IGRWidgetSlider : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		[[nodiscard]] virtual double Max() const = 0;
		[[nodiscard]] virtual double Min() const = 0;

		virtual double Position() const = 0;

		// If minValue > maxValue then the order is reversed. If they match are are not finite, the bar is disabled
		virtual void SetRange(double minValue, double maxValue) = 0;

		// Represents the number of units to increment the position when an extremum button is clicked, or the left/right keys are used 
		virtual void SetQuantum(double quantum) = 0;

		// Sets the text output. Note that with GRFontId::NONE no guage is rendered
		virtual void SetGuage(GRFontId fontId, int decimalPlaces, EGRSchemeColourSurface surface) = 0;

		virtual void HideBackgroundWhenPartFilled(bool value) = 0;

		// Note that the true value is clamp of the supplied value using the range values
		virtual void SetPosition(double value) = 0;

		virtual void Advance(int quanta) = 0;

		virtual IGRWidgetSlider& SetImagePath(cstr imagePath) = 0;
		virtual IGRWidgetSlider& SetPressedImagePath(cstr imagePath) = 0;
		virtual IGRWidgetSlider& SetRaisedImagePath(cstr imagePath) = 0;
		virtual void SetGuageAlignment(GRAlignmentFlags alignment, Vec2i scalarGuageSpacing) = 0;
		virtual void SetSlotPadding(GRAnchorPadding padding) = 0;
		virtual void SetRenderingMetrics(int bulbCount, int vgap, int hgap) = 0;

		// Used the designated render function for slider rendering, passing the context to the SliderDesc argument of FN_RENDER_SLIDER
		// The context must remain valid for the lifetime of the slider widget
		virtual void SetRenderFunction(FN_RENDER_SLIDER fnRender, void* context) = 0;
	};

	struct GRMenuButtonItem
	{
		cstr text;
		GRControlMetaData metaData;
		uint32 isEnabled: 1;
		uint32 isImplementedInCPP : 1; // True if C++ is expected to handle the button event
	};
	struct GRMenuSubMenu
	{
		GRMenuSubMenu(cstr _text, bool enable = true) : text(_text), isEnabled(enable) {};
		cstr text;
		int isEnabled : 1;
	};

	struct GRMenuItemId
	{
		int64 id;
		static GRMenuItemId Root() { return GRMenuItemId{ 0 }; }
		static GRMenuItemId Error() { return GRMenuItemId{ -1 }; }
	};

	ROCOCO_INTERFACE IGRWidgetMenuBar : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual bool AddButton(GRMenuItemId parentMenu, const GRMenuButtonItem& item) = 0;
		virtual void ClearMenus() = 0;
		virtual GRMenuItemId AddSubMenu(GRMenuItemId parentMenu, const GRMenuSubMenu& subMenu) = 0;

		// The font of the items of the bar and of its sub menus. GRFontId::NONE, the default, is the custodian's default font
		virtual void SetItemFont(GRFontId fontId) = 0;

		// The space either side of an item's caption, in pixels at a UI zoom level of 1. The default is 10. The items are rebuilt with it scaled by the zoom level, as the zoom scales their font
		virtual void SetItemPadding(int32 pixelsAtZoom1) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetFactory
	{
		virtual IGRWidget& CreateWidget(IGRPanel& panel) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetToolbar : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// If not left, then alignment is right
		virtual void SetChildAlignment(EGRAlignment alignment, int32 interChildPadding = 4, int32 borderPadding = 1) = 0;

		// Shrinks the children to their minimal size and resizes the control to fit in all children with specified padding, and returns the span
		// This may cause the control and its children to invoke InvalidateLayout on the containing panels
		virtual Vec2i ResizeToFitChildren() = 0;
	};

	// A widget with a rectangular background for holding child widgets
	ROCOCO_INTERFACE IGRWidgetDivision : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual void SetTransparency(float f = 1.0f) = 0;
	};

	// The content of a foreign host widget: drawing and input handled by code outside of GR, such as a map view or a 3D viewport
	ROCOCO_INTERFACE IGRForeignContent
	{
		// Draw the content in the host panel's rect. Children and panels drawn after the host are rendered on top of it
		virtual void OnForeignRender(IGRPanel& hostPanel, IGRRenderContext& g) = 0;

		// Cursor events that land in the host's own area (see IGRWidgetForeignHost::IsInOwnArea), or any cursor event while the host has the cursor captured
		virtual EGREventRouting OnForeignCursorClick(IGRPanel& hostPanel, GRCursorEvent& ce) = 0;
		virtual EGREventRouting OnForeignCursorMove(IGRPanel& hostPanel, GRCursorEvent& ce) = 0;

		// Keys routed to the host when it has the focus
		virtual EGREventRouting OnForeignKeyEvent(IGRPanel& hostPanel, GRKeyEvent& ke) = 0;

		// The host widget is being deleted. The content must not refer to it again
		virtual void OnForeignHostDestroyed(IGRPanel& hostPanel) = 0;
	};

	// A widget that occupies its panel's rect and hands rendering and input to an IGRForeignContent.
	// A button down in the host's own area focuses the host and captures the cursor until every button is up, so that a drag that leaves the host still ends in it.
	// Panels that overlap the host, its children and the siblings after it, are drawn over it and take the cursor events that land on them
	ROCOCO_INTERFACE IGRWidgetForeignHost : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// Binds the content, or unbinds it with nullptr. The host does not own the content
		virtual void SetContent(IGRForeignContent* content) = 0;
		[[nodiscard]] virtual IGRForeignContent* Content() = 0;

		// True if the point is inside the host's rect and outside every visible child of the host and every visible sibling after the host
		[[nodiscard]] virtual bool IsInOwnArea(Vec2i absPosition) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetDivisionWithText : IGRWidgetDivision
	{
		virtual void SetAlignment(GRAlignmentFlags flags) = 0;
		virtual void SetFont(GRFontId fontId) = 0;
		virtual void SetSpacing(Vec2i spacing) = 0;
	};

	// A widget with a rectangular background for holding child widgets
	ROCOCO_INTERFACE IGRWidgetControlPrompt : IGRWidgetDivision
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual void AddIcon(cstr iconId, cstr controlType, int vpadding, cstr imagePath) = 0;
		virtual void AddPrompt(cstr iconId, cstr text) = 0;
		virtual void SetAlignment(GRAlignmentFlags alignment) = 0;
		virtual void SetFont(GRFontId fontId) = 0;
	};

	struct GRColumnSpec
	{
		cstr name = nullptr;
		int32 minWidth = 24;
		int32 defaultWidth = 120;
		int32 maxWidth = 1024;
	};

	struct GRRowSpec
	{
		int32 rowHeight = 24;
	};

	ROCOCO_INTERFACE IGRWidgetTable : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// Adds a new column and returns the column index of the new column
		virtual int32 AddColumn(const GRColumnSpec & spec) = 0;

		// Adds a new row and returns the row index of the new row
		virtual int32 AddRow(const GRRowSpec& spec) = 0;

		// Returns a reference to the cell at the given location. If the location indices are out of bounds, the method returns nullptr
		virtual IGRWidgetDivision* GetCell(int32 column, int32 row) = 0;

		// Compute table height in pixels
		virtual int EstimateHeight() const = 0;

		// Sets the pixel width of the specified column
		virtual void SetColumnWidth(int column, int width) = 0;
	};

	ROCOCO_INTERFACE IGRPropertyEditorPopulationEvents
	{
		virtual void OnAddNameValue(IGRWidgetText& nameWidget, IGRWidgetEditBox& editorWidget) = 0;
	};

	// Optional notifications from a property editor tree as its values are edited
	ROCOCO_INTERFACE IGRPropertyEditorChangeEvents
	{
		// Editing: the text in the editor of a field changed, such as with a keystroke. Nothing has been written back to the field yet.
		// Committed: the editor lost focus and its text was parsed and written back to the field. The text is the value as shown after the write back
		virtual void OnPropertyChanged(cstr fieldName, cstr text, EGRValueChange change, IGRWidgetEditBox& editor) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetPropertyEditorTree : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual IGRWidgetViewport& Viewport() = 0;
		virtual void SetRowHeight(int height) = 0;
		virtual void View(Reflection::IReflectionVisitation* visitation) = 0;

		// The handler must remain valid while it is set, or until the tree is destroyed. Null removes it
		virtual void SetChangeHandler(IGRPropertyEditorChangeEvents* handler) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetGameOptions : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		[[nodiscard]] virtual Game::Options::IGameOptions& Options() = 0;
		[[nodiscard]] virtual const Gui::GameOptionConfig& Config() const = 0;

		// Search the widget tree for accept & revert buttons, subscribe to them. This occurs at Prep() time.
		virtual void SubscribeToCommitButtons() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetGameOptionsBool : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual Game::Options::IBoolInquiry& Inquiry() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetGameOptionsChoice : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRWidgetCarousel& Carousel() = 0;
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual Game::Options::IChoiceInquiry& Inquiry() = 0;

		// Prevent Inquiry from adding choices
		virtual void IgnoreAdditions(bool shouldIgnore) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetGameOptionsScalar : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		[[nodiscard]] virtual IGRWidgetSlider& Slider() = 0;
		virtual Game::Options::IScalarInquiry& Inquiry() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetGameOptionsString : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual Game::Options::IStringInquiry& Inquiry() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetSplitter : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		virtual IGRWidgetDivision& First() = 0;
		virtual IGRWidgetDivision& Second() = 0;
		virtual IGRWidgetSplitter& SetDraggerMinMax(int32 minValue, int32 maxValue) = 0;
		virtual IEventImpressario<int>& EvOnSplitSizeChanged() = 0;
	};

	enum class EGREdgeDragPhase
	{
		// The left button went down on the edge dragger, which now has the cursor captured. The delta is 0
		Begin,

		// The cursor moved while the button is held. The delta is the distance the cursor has moved right of where it was at Begin, negative when it is to the left
		Move,

		// The button went up, or the drag was lost. The delta is the final one
		End
	};

	DECLARE_ROCOCO_INTERFACE IGRWidgetEdgeDragger;

	ROCOCO_INTERFACE IGREdgeDraggerEvents
	{
		// Called live, on every cursor move of a drag. The owner resizes whatever has the edge, so its layout follows the cursor
		virtual void OnEdgeDragged(IGRWidgetEdgeDragger& dragger, EGREdgeDragPhase phase, int32 deltaX) = 0;
	};

	// A vertical strip that is dragged left and right to move the edge of a neighbouring panel that is docked to the right or the left of a larger area, such as a property panel over a map.
	// It does what IGRWidgetSplitter's dragger does, with the same cursor icon, colour surfaces (SPLITTER_BACKGROUND and SPLITTER_EDGE) and cursor capture, but it does not lay out two panes
	// that fill their parent. The splitter divides its parent in two and moves the divider within it, so it cannot widen a panel that has a fixed right edge, and
	// a splitter big enough to cover the room the panel might grow into would take the clicks of whatever lies beneath. The strip is as large as its panel says, and the owner moves it
	ROCOCO_INTERFACE IGRWidgetEdgeDragger : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// The handler must remain valid while it is set. Null removes it
		virtual IGRWidgetEdgeDragger& SetEventHandler(IGREdgeDraggerEvents* eventHandler) = 0;

		[[nodiscard]] virtual bool IsDragging() const = 0;
	};

	// Creates an edge dragger. The owner gives its panel the span and offset, and draws it after, so over, what it divides
	ROCOCO_GUI_RETAINED_API IGRWidgetEdgeDragger& CreateEdgeDragger(IGRWidget& parent);

	struct IGRWidgetCollapser;

	ROCOCO_INTERFACE IGRWidgetCollapserEvents
	{
		virtual void OnCollapserExpanded(IGRWidgetCollapser &collapser) = 0;
		virtual void OnCollapserInlined(IGRWidgetCollapser& collapser) = 0;
	};

	// A collapsable region with a client area and title area. The title area contains the collapse button. The client area will vanish when the collapse button is engaged
	ROCOCO_INTERFACE IGRWidgetCollapser: IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// The area under the collapser's title bar. Will be of zero area if the collapse button is engaged
		[[nodiscard]] virtual IGRWidgetDivision& ClientArea() = 0;

		[[nodiscard]] virtual bool IsCollapsed() const = 0;

		// If the argument is blank defaults to a default expansion icon macro
		virtual void SetExpandClientAreaImagePath(cstr path) = 0;


		// If the argument is blank defaults to a default inline icon macro
		virtual void SetCollapsedToInlineImagePath(cstr path) = 0;

		// The collapser button is on the left side, so it is recommended to right align any additions and give enough room for the collapser to work
		[[nodiscard]] virtual IGRWidgetDivision& TitleBar() = 0;

		// The spacer between the left edge of the title bar and the collapser button
		[[nodiscard]] virtual IGRWidgetDivision& LeftSpacer() = 0;

		[[nodiscard]] virtual IGRWidgetButton& CollapseButton() = 0;
	};

	DECLARE_ROCOCO_INTERFACE IGRWidgetMainFrame;

	ROCOCO_INTERFACE IGRMainFrameEventHandler
	{
		virtual void OnChoiceMade(IGRWidgetMainFrame& frame, cstr meta, IGRWidget& widget) = 0;
		virtual void OnRadioSelect(IGRWidgetMainFrame& frame, cstr meta, IGRWidgetRadioButtons& sender) = 0;
	};

	// The main frame with menu, toolbar and client area beneath the title bar
	ROCOCO_INTERFACE IGRWidgetMainFrame : IGRBase
	{
		// The unique id associated with this interface
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		// The widget for the main frame
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		virtual void SetFrameEventHandler(IGRMainFrameEventHandler* eventHandler) = 0;

		// Retrieves a reference to the frame's top menu bar. If one does not exist, it is created. The menu bar is a child of the titlebar.
		// If you want to hide the title bar, use the parent panel of this menu bar
		[[nodiscard]] virtual IGRWidgetMenuBar& MenuBar() = 0;

		// Retrieves a reference to the frame's top right tool bar. Typically used for minimize, maximize/restore and close window buttons.
		[[nodiscard]] virtual IGRWidgetToolbar& TopRightHandSideTools() = 0;

		// The part of the main frame that is below the title bar. If there is no title bar the client area covers the entire area
		[[nodiscard]] virtual IGRWidgetDivision& ClientArea() = 0;

		// Adds a zoom scenario, which is a sequence of distinct zoom levels for a given screen width and height.
		// Multiple scenarios are permitted providing that given x and y are spans(min_width, min_height)
		// min_width(x) >= min_width(y) <==> min_height(x) >= min_height(y) and x != y
		// For example, we could specify a scenario with span x = (1024,1024) and another span y = (1280,1024) but not y = (1280, 768)
		// This allows picking of the zoom levels appropriate to the screen resolution. Generally higher resolutions support greater focus values
		virtual void AddZoomScenario(int minScreenWidth, int minScreenHeight, const IValueTypeVectorReader<float>& levels) = 0;

		inline void Add_4K_ZoomScenario(const IValueTypeVectorReader<float>& levels)
		{
			AddZoomScenario(3840, 2160, levels);
		}

		inline void Add_FullHD_ZoomScenario(const IValueTypeVectorReader<float>& levels)
		{
			AddZoomScenario(1920, 1080, levels);
		}

		virtual void ClearZoomsScenarios() = 0;

		// The height of the title bar, which holds the menu bar and the top right tools, in pixels at a UI zoom level of 1. The default is 30.
		// The title bar is laid out with the height scaled by the zoom level, as the zoom scales the fonts of the menus
		virtual void SetTitleBarHeight(int32 pixelsAtZoom1) = 0;
		[[nodiscard]] virtual int32 TitleBarHeight() const = 0;
	};

	ROCOCO_INTERFACE IGRWidgetMainFrameSupervisor: IGRWidgetMainFrame
	{
		// The widget for the main frame
		[[nodiscard]] virtual IGRWidgetSupervisor& WidgetSupervisor() = 0;
	};

	enum class EGRDebugFlags
	{
		None = 0,
		ThrowWhenPanelIsZeroArea = 1,

		// Render the cursor coordinates in the top right of the screen after the frames. Off by default
		ShowCursorCoordinates = 2
	};

	enum class EGRNavigationDirective
	{
		None = 0,
		Tab
	};

	ROCOCO_INTERFACE IGRNavigator : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual EGREventRouting OnNavigate(EGRNavigationDirective directive) = 0;
	};

	ROCOCO_INTERFACE IGRSystemSubRenderer
	{
		virtual void Render(IGRPanel & panel, IGRRenderContext & g, const GuiRect& clipRect) = 0;
	};

	ROCOCO_GUI_RETAINED_API IGRSystemSubRenderer& GetDefaultFocusRenderer();

	// Highest level of the retained GUI manages frames, frame render order, event routing, visibility, building and rendering
	ROCOCO_INTERFACE IGRSystem
	{
		// Apply a key to the system as a whole, this will occur if nothing consumed the key
		virtual EGREventRouting ApplyKeyGlobally(GRKeyEvent& keyEvent) = 0;

		// Associates a frame with an id and returns it. If it already exists, gets the existant one.
		[[nodiscard]] virtual IGRWidgetMainFrame& BindFrame(GRIdWidget id) = 0;

		// Deletes the frame with the given id, invalidating all references to the frame and its panel and its layout
		virtual void DeleteFrame(GRIdWidget id) = 0;

		// Returns true if at least one GRDebugFlag is present
		[[nodiscard]] virtual bool HasDebugFlag(EGRDebugFlags flag) const = 0;

		// Combination of GRDebugFlags to overwrite the current flag state
		virtual void SetDebugFlags(int grDebugFlags) = 0;

		// Get a frame associated with an id. If none exist, null is returned
		[[nodiscard]] virtual IGRWidgetMainFrame* FindFrame(GRIdWidget id) = 0;

		// Lower the frame so that it is the first to render.
		virtual void MakeFirstToRender(GRIdWidget id) = 0;

		// Raise the frame so that it is the final to render
		virtual void MakeLastToRender(GRIdWidget id) = 0;	

		// Free all panels marked for delete
		virtual void GarbageCollect() = 0;

		// Route posted messages to the event handler. This should be called periodically outside of any GR locked sections, such as GR event handlers or rendering routines
		virtual void DispatchMessages() = 0;

		// Renders the list of frames
		virtual void RenderAllFrames(IGRRenderContext& g) = 0;

		virtual void RenderFocus(IGRPanel& panel, IGRRenderContext& g, const GuiRect& clipRect) = 0;

		virtual void SetFocusOverlayRenderer(IGRSystemSubRenderer* subRenderer) = 0;

		[[nodiscard]] virtual IGRPanelRoot& Root() = 0;

		// Invoked by widget factories to add widgets to the retained gui
		[[nodiscard]] virtual IGRWidget& AddWidget(IGRPanel& parent, IGRWidgetFactory& factory) = 0;

		// Constant time lookup of a widget with a given panel Id.
		[[nodiscard]] virtual IGRWidget* FindWidget(int64 panelId) = 0;

		// Shorthand for FindWidget(GetFocusId());
		[[nodiscard]] IGRWidget* FindFocusWidget()
		{
			return FindWidget(GetFocusId());
		}

		// Set the visibility status. If invisible, it will ignore all input and not be rendered
		virtual void SetVisible(bool isVisible) = 0;

		// Returns true if the retained GUI is visible and there are frames to show, otherwise false
		virtual bool IsVisible() const = 0;

		[[nodiscard]] virtual int64 GetFocusId() const = 0;

		// Sets the keyboard focus to the id of a panel.
		virtual void SetFocus(int64 id = -1) = 0;

		virtual EGREventRouting RouteCursorClickEvent(GRCursorEvent& mouseEvent) = 0;
		virtual EGREventRouting RouteCursorMoveEvent(GRCursorEvent& mouseEvent) = 0;
		virtual EGREventRouting RouteKeyEvent(GRKeyEvent& keyEvent) = 0;

		// Get config
		[[nodiscard]] virtual const GRRealtimeConfig& Config() const = 0;

		// Get a mutable version of the config, used to configure the config
		[[nodiscard]] virtual GRRealtimeConfig& MutableConfig() = 0;

		[[nodiscard]] virtual IGRFonts& Fonts() = 0;
	};

	enum EGRErrorCode
	{
		None,
		BadAnchors,
		BadSpanHeight,
		BadSpanWidth,
		Generic,
		InvalidArg,
		RecursionLocked
	};

	struct GRScrollerMetrics
	{
		// PixelPosition = 0 -> scroller is in the start position, with >= 0 -> scroller has moved that many pixels towards the end position
		int32 SliderTopPosition; 

		// the maximum pixel position, i.e the slider zone span - the slider span. Example: if the slider zone is 1024 pixels and the slider span is 24 pixels, the pixel range would be 1000.
		int32 PixelRange; 

		// The number of pixels between the extremes of the slider zone
		int32 SliderZoneSpan;
	};

	struct IGRWidgetScroller;

	struct GRSliderSpec
	{
		int32 sliderSpanInPixels;
	};

	ROCOCO_INTERFACE IGRScrollerEvents
	{
		virtual GRSliderSpec OnCalculateSliderRect(int32 scrollerSpan, IGRWidgetScroller& scroller) = 0;
		virtual void OnScrollLines(int delta, IGRWidgetScroller& scroller) = 0;
		virtual void OnScrollPages(int delta, IGRWidgetScroller& scroller) = 0;
		virtual void OnScrollerNewPositionCalculated(int32 newPosition, IGRWidgetScroller& scroller) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetScroller : IGRBase
	{
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		virtual GRScrollerMetrics GetMetrics() const = 0;

		// Updates the slider position, but does not invoke any callbacks. < 0 => move slider to maximum position
		virtual void SetSliderPosition(int32 topPixelDelta) = 0;
		virtual void MovePage(int delta) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetVerticalScroller : IGRWidgetScroller
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
	};

	ROCOCO_INTERFACE IGRWidgetVerticalScrollerWithButtons : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		virtual IGRWidgetButton& BottomButton() = 0;
		virtual IGRWidgetVerticalScroller& Scroller() = 0;
		virtual IGRWidgetButton& TopButton() = 0;
	};

	// A viewport is a rectangle adjacent to scrollbars that let the user navigate a larger visual domain.
	ROCOCO_INTERFACE IGRWidgetViewport : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual void SetDomainHeight(int32 heightInPixels) = 0;

		// scaleFactor good range is 0.5 to 1.0. 
		// With 0, page by page scrolling is disabled. 
		// With 1.0, page scrolling moves the scroll zone by the client height in pixels each invocation.
		// With 0.5, page scrolling moves the scroll zone half the client height in pixels, and so forth.
		// The scaling is clamped from 0 to 2.0. The default is 0.75
		virtual void SetMovePageScale(double scaleFactor) = 0;

		// Sets the number of pixels to scroll up or down when the vertical scroller buttons are clicked
		// Defaults to 10. 
		// At 0 line by line scrolling is disabled.
		// 1,000,000 is the maximum delta.
		// Values are clamped from 0 to the maximum
		virtual void SetLineDeltaPixels(int lineDeltaPixels) = 0;

		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
		[[nodiscard]] virtual IGRWidgetDivision& ClientArea() = 0;
		[[nodiscard]] virtual IGRWidgetVerticalScrollerWithButtons& VScroller() = 0;

		[[nodiscard]] virtual int GetOffset() const = 0;

		// Sets the vertical offset without triggering callbacks. The scroller must be independently updated if required
		// < 0 => moves offset to maximum
		virtual void SetOffset(int offset, bool fromStart) = 0;

		virtual void SetClientAreaRectStyleWhenNotScrollable(EGRRectStyle style) = 0;
		virtual void SetClientAreaRectStyleWhenScrollable(EGRRectStyle style) = 0;

		// Each layout before fit calls SetDomainHeight with the sum of the fixed heights of the children of the client area
		virtual void SyncDomainToChildren() = 0;

		// Set value to false to prevent focus change handling propagating to ancestors
		virtual void PropagateFocusChangesToParent(bool value) = 0;
	};

	// A vertical list that aligns its children vertically
	ROCOCO_INTERFACE IGRWidgetVerticalList : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;
	};

	// Decides whether the text of an edit box is acceptable. Invalid text is kept, so that the user can correct it, but it is drawn in the INVALID_TEXT colour
	ROCOCO_INTERFACE IGREditValidator
	{
		// The text is the UTF-8 content of the editor. Return true if it is acceptable. Do not change the editor here
		[[nodiscard]] virtual bool IsTextValid(IGRWidgetEditBox& editor, cstr text) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetEditBox : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// Returns length of the internal storage, which includes space for the trailing nul character. Never returns < 2, i.e there is always space for one character and a trailing nul
		[[nodiscard]] virtual size_t Capacity() const = 0;
		virtual IGRWidgetEditBox& SetAlignment(GRAlignmentFlags alignment, Vec2i spacing) = 0;
		virtual IGRWidgetEditBox& SetFont(GRFontId fontId) = 0;
		virtual IGRWidgetEditBox& SetReadOnly(bool isReadOnly) = 0;
		virtual IGRWidgetEditBox& SetMetaData(const GRControlMetaData& metaData) = 0;

		// Assigns a string to internal storage, truncating if needs be. If null is passed it is treated as an empty string
		virtual void SetText(cstr argText) = 0;

		// Copies the text to the buffer, truncating if needs be. Returns the length of the internal representation, which includes the trailing nul character. Never returns < 1.
		virtual int32 GetTextAndLength(char* buffer, int32 receiveCapacity) const = 0;

		// Returns true if and only if the box is in manual edit mode
		[[nodiscard]] virtual bool IsEditing() const = 0;

		// Assigns a validator, which is run whenever the text changes, and now. The validator must remain valid for the lifespan of the editor box, or until replaced. Null removes it
		virtual IGRWidgetEditBox& SetValidator(IGREditValidator* validator) = 0;

		// Runs the validator again, for when something it checks has changed outside the editor, such as the files on disk
		virtual void Revalidate() = 0;

		// Returns false if and only if a validator rejected the current text
		[[nodiscard]] virtual bool IsValid() const = 0;

		// In overwrite mode a typed character replaces the character at the caret, rather than being inserted before it, and the caret is drawn as a block. The Insert key toggles the mode
		virtual IGRWidgetEditBox& SetOverwriting(bool isOverwriting) = 0;
		[[nodiscard]] virtual bool IsOverwriting() const = 0;

		// With hexDigits > 0, when the box is not being edited and holds a decimal integer, the value is also shown in hexadecimal, right aligned and dimmed, with at least hexDigits digits.
		// Negative values are shown in two's complement. Values too big for the digits are shown with 16 digits. 0 turns the hex view off. The value is clamped from 0 to 16
		virtual IGRWidgetEditBox& SetHexView(int32 hexDigits) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetPortrait : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual IGRPanel& Panel() = 0;
		virtual IGRWidget& Widget() = 0;

		virtual IGRWidgetPortrait& SetImagePath(cstr imagePath) = 0;
		virtual Vec2i ImageSpan() const = 0;
		virtual IGRWidgetDivision& ClientArea() = 0;
	};

	enum class EGRIconPresentation
	{
		// Expand the width to match the height multiplied by the aspect ratio of the embedded image
		ScaleAgainstFixedHeight
	};

	ROCOCO_INTERFACE IGRWidgetIcon : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual IGRPanel& Panel() = 0;
		virtual IGRWidget& Widget() = 0;

		virtual IGRWidgetIcon& SetImagePath(cstr imagePath) = 0;
		virtual Vec2i ImageSpan() const = 0;
		virtual void SetImagePadding(const GRAnchorPadding& padding) = 0;
		virtual void SetPresentation(EGRIconPresentation presentation) = 0;
	};

	enum class EGRFitRule
	{
		None,
		FirstChild
	};

	ROCOCO_INTERFACE IGRWidgetGradientFill : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual IGRPanel& Panel() = 0;
		virtual IGRWidget& Widget() = 0;

		virtual void SetBottomLeft(RGBAb c) = 0;
		virtual void SetBottomRight(RGBAb c) = 0;
		virtual void SetTopLeft(RGBAb c) = 0;
		virtual void SetTopRight(RGBAb c) = 0;

		virtual void SetFitVertical(EGRFitRule fitRule) = 0;
	};

	ROCOCO_INTERFACE IGRWidgetInitializer : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();

		// A widget tree has been built and the widgets should prep themselves. Here is a good time to throw exceptions.
		// If the widget needs the invocation to function correctly then the widget implementor needs the tree builder to invoke PrepPanelAndDescendants
		virtual void Prep() = 0;
	};

	ROCOCO_INTERFACE IGRWidgetFocusHandler : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		virtual void OnFocusGained() = 0;
		virtual void OnFocusLost() = 0;
	};

	struct IGREditorMicromanager;

	struct GRWidgetEvent_EditorUpdated : GRWidgetEvent
	{
		IGRWidgetEditBox* editor;
		IGREditorMicromanager* manager;
		EGREditorEventType editorEventType;
		int32 caretPos; // Byte offset into the UTF-8 text, at a code point boundary
	};

	struct IGRCustodian;

	struct GRConfig
	{
		int32 unused = 0;
	};

	enum class EGRPaths: int32
	{
		// This matches Windows and Unix MAX_PATH.
		MAX_FULL_PATH_LENGTH = 260
	};

	// Factory functions for creating widgets. All call IGuiRetained::AddWidget(...) to add themselves to the GUI
	ROCOCO_GUI_RETAINED_API IGRWidgetButton& CreateButton(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetControlPrompt& CreateControlPrompt(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetDivision& CreateDivision(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetDivisionWithText& CreateHintBox(IGRWidget& parent);

	// Creates a hidden floating hint, drawn last, over its siblings
	ROCOCO_GUI_RETAINED_API IGRWidgetFloatingHint& CreateFloatingHint(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetForeignHost& CreateForeignHost(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API void SetFocusWithNoCallback(IGRPanel& panel);

	struct PropertyEditorSpec
	{
		// The font to use for the name in a name-value pair
		GRFontId NameplateFontId = GRFontId::NONE;

		// The font to use for a table heading atop a sequence of name-value pairs
		GRFontId HeadingFontId = GRFontId::NONE;

		// The font to use for a value in a name-value pair
		GRFontId ValueFontId = GRFontId::NONE;
		
		// True displays nameplates with left alignment, otherwise right aligns them
		bool LeftAlignNameplates = false;

		// Number of pixels to shift nameplates right beneath their immediate heading
		int LeftHandMargin = 46;

		// Additional number of pixels to shift namesplaces right per point of collapser depth
		int LeftHandShiftPerDepth = 24; 

		// Number of pixels to expand the nameplate. 0 may be so tight that some cut off occurs and names get truncated
		int NamePlateSafeZone = 4;

		// Spacing between name cell rect and inner text
		Vec2i NameTextSpacing = { 4,2 };

		GRAnchorPadding NameCellPadding = { 4, 0, 0, 0 };

		Vec2i EditorCellPadding = { 8, 2 };

		GRAnchorPadding ValueCellPadding = { 0, 0, 0, 0 };

		int NameColumnDefaultWidth = 160;

		int ValueColumnDefaultWidth = 120;

		GRAnchorPadding CollapserPadding = { 0, 0, 0 , 0 };

		Vec2i CollapserButtonSpacing = { 6, 6 };

		GRAnchorPadding TitleDescPadding = { 0, 0, 0, 0 };

		// Number of pixels to scroll vertically. 0 disables, 1,000,000 is maximum.
		int LineDeltaPixels = 10;
	};

	ROCOCO_GUI_RETAINED_API void RenderSlider_AsLeftToRightBulbs(IGRRenderContext& g, SliderDesc& slider);

	struct GameOptionConfig
	{
		bool TitlesOnLeft = false; // If false, titles appear above controls, otherwise they appear to the left.
		double FontHeightToOptionHeightMultiplier = 1.0; // Multiplies the font height of a title to create the height of the option control. 1.0 < multiplier < 2.0 is good
		double TitleXSpacingMultiplier = 0.5;
		GRAlignmentFlags TitleAlignment;
		GRAlignmentFlags ScalarGuageAlignment;
		Vec2i ScalarGuageSpacing{ 0,0 };
		GRFontId TitleFontId = GRFontId::NONE;
		GRAnchorPadding CarouselPadding { 0,0,0,0 };
		GRAnchorPadding ScalarSlotPadding { 0,0,0,0 };
		GRAnchorPadding CarouselButtonPadding{ 0,0,0,0 };
		GRAnchorPadding StringSlotPadding{ 0,0,0,0 };
		cstr LeftImageRaised = "!textures/toolbars/MAT/previous.tif";
		cstr RightImageRaised = "!textures/toolbars/MAT/next.tif";
		cstr LeftImagePressed = "!textures/toolbars/MAT/previousHi.tif";
		cstr RightImagePressed = "!textures/toolbars/MAT/nextHi.tif";
		cstr ScalarKnobRaised = "!textures/toolbars/MAT/slider-knob.tif";
		cstr ScalarKnobPressed = "!textures/toolbars/MAT/slider-knobHi.tif";
		GRFontId CarouselFontId = GRFontId::NONE;
		GRFontId CarouselButtonFontId = GRFontId::NONE;
		GRFontId SliderFontId = GRFontId::NONE;
		FN_RENDER_SLIDER SliderRenderFunction = Gui::RenderSlider_AsLeftToRightBulbs;
		Vec2i EditorPadding{ 0,0 };

		// This is presented to the SliderRenderFunction. In the bulbs implementation, gives the maximum bulbs that span the slider
		int sliderBulbCount = 20;

		// This is presented to the SliderRenderFunction. In the bulbs implementation, gives the gap between the top and bottom of the slider slot and the bulbs within
		int sliderVGap = 6;

		// This is presented to the SliderRenderFunction. In the bulbs implementation, gives the gap between the left of the slider slot and the first bulb, also the gap between successive bulbs
		int sliderHGap = 6;
	};

	// Create a property tree editor. The instance of IGRWidgetPropertyEditorTreeEvents& has to be valid for the lifespan of the widget, or mark the widget panel for deletion when events can no longer be handled
	ROCOCO_GUI_RETAINED_API IGRWidgetPropertyEditorTree& CreatePropertyEditorTree(IGRWidget& parent, IGRPropertyEditorPopulationEvents& events, const PropertyEditorSpec& spec);
	ROCOCO_GUI_RETAINED_API IGRWidgetGameOptions& CreateGameOptionsList(IGRWidget& parent, Game::Options::IGameOptions& options, const GameOptionConfig& config);
	ROCOCO_GUI_RETAINED_API IGRWidgetGameOptionsBool& CreateGameOptionsBool(IGRWidget& parent, const GameOptionConfig& config);
	ROCOCO_GUI_RETAINED_API IGRWidgetGameOptionsChoice& CreateGameOptionsChoice(IGRWidget& parent, const GameOptionConfig& config);
	ROCOCO_GUI_RETAINED_API IGRWidgetGameOptionsScalar& CreateGameOptionsScalar(IGRWidget& parent, const GameOptionConfig& config);
	ROCOCO_GUI_RETAINED_API IGRWidgetGameOptionsString& CreateGameOptionsString(IGRWidget& parent, const GameOptionConfig& config, int maxCharacters);
	ROCOCO_GUI_RETAINED_API IGRWidgetVerticalScroller& CreateVerticalScroller(IGRWidget& parent, IGRScrollerEvents& events);
	ROCOCO_GUI_RETAINED_API IGRWidgetVerticalScrollerWithButtons& CreateVerticalScrollerWithButtons(IGRWidget& parent, IGRScrollerEvents& events);
	ROCOCO_GUI_RETAINED_API IGRWidgetGradientFill& CreateGradientFill(IGRWidget& parent);

	// Creates a viewport into a larger UI domain, providing horizontal and vertical scrollbars to navigate the domain
	ROCOCO_GUI_RETAINED_API IGRWidgetViewport& CreateViewportWidget(IGRWidget& parent);

	// Creates a vertical list that aligns its children vertically
	ROCOCO_GUI_RETAINED_API IGRWidgetVerticalList& CreateVerticalList(IGRWidget& parent, bool enforcePositiveChildHeights = true);
	ROCOCO_GUI_RETAINED_API IGRWidgetMenuBar& CreateMenuBar(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetButton& CreateMenuButton(IGRWidget& parent, bool forSubmenu = false);
	ROCOCO_GUI_RETAINED_API IGRWidgetComboBox& CreateComboBox(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetCarousel& CreateCarousel(IGRWidget& parent, cstr leftImageRaised, cstr rightImageRaised, cstr leftImagePressed, cstr rightImagePressed);
	ROCOCO_GUI_RETAINED_API IGRWidgetRadioButtons& CreateRadioButtonsManager(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetScrollableMenu& CreateScrollableMenu(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetSlider& CreateSlider(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetToolbar& CreateToolbar(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetText& CreateText(IGRWidget& parent);

	// Create a collapsable region with a client area and title area. The title area contains the collapse button. The client area will vanish when the collapse button is engaged
	// The events structure must be valid for the lifetime of the collapser
	ROCOCO_GUI_RETAINED_API IGRWidgetCollapser& CreateCollapser(IGRWidget& parent, IGRWidgetCollapserEvents& eventHandler);
	ROCOCO_GUI_RETAINED_API IGRWidgetSplitter& CreateLeftToRightSplitter(IGRWidget& parent, int32 splitStartPosition, bool updateWithMouseMove);
	ROCOCO_GUI_RETAINED_API IGRWidgetTable& CreateTable(IGRWidget& parent);

	ROCOCO_GUI_RETAINED_API IGRWidgetPortrait& CreatePortrait(IGRWidget& parent);
	ROCOCO_GUI_RETAINED_API IGRWidgetIcon& CreateIcon(IGRWidget& parent);

	ROCOCO_GUI_RETAINED_API bool DoesAncestorObscure(IGRPanel& descendant);

	// Implemented by various editor filters
	ROCOCO_INTERFACE IGREditFilter
	{
		virtual void Free() = 0;

		// When an edit even occurs OnUpdate(...) is called here to correct the editor according to the filter rules and update the edit state
		virtual void OnUpdate(IGRWidgetEditBox& editor, IGREditorMicromanager& manager) = 0;
	};

	// Creates an editor widget along with a filter. The filter has to be valid for the lifespan of the editor box
	ROCOCO_GUI_RETAINED_API IGRWidgetEditBox& CreateEditBox(IGRWidget& parent, IGREditFilter* filter, int32 capacity = (int32) EGRPaths::MAX_FULL_PATH_LENGTH, GRFontId fontId = GRFontId::NONE);

	DECLARE_ROCOCO_INTERFACE IGRWidgetColourPicker;

	// Supplied by the host, such as the owner of a GDI or MPLAT custodian, to show a platform colour dialog for a colour picker. GR has no dependency on any dialog
	ROCOCO_INTERFACE IGRColourDialog
	{
		// Show a colour dialog that starts with the initial colour. Return true and set chosenColour if the user chose a colour, or false if the user cancelled or there is no dialog
		[[nodiscard]] virtual bool TryPickColour(IGRWidgetColourPicker& picker, RGBAb initialColour, RGBAb& chosenColour) = 0;
	};

	ROCOCO_INTERFACE IGRColourPickerEvents
	{
		// Editing: a channel box was typed into, and the colour is what the boxes would commit. Committed: a channel box lost focus, the dialog returned a colour, or SetColour was called with notify true
		virtual void OnColourChanged(IGRWidgetColourPicker& picker, RGBAb colour, EGRValueChange change) = 0;
	};

	// A colour swatch followed by red, green, blue and alpha boxes, each with text in the colour of its channel. Clicking the swatch opens the colour dialog, if one is set
	ROCOCO_INTERFACE IGRWidgetColourPicker : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		[[nodiscard]] virtual RGBAb Colour() const = 0;

		// Sets the colour and the text of the channel boxes. With notify true the event handler is told of a committed change
		virtual void SetColour(RGBAb colour, bool notify) = 0;

		// The dialog must remain valid while it is set. Null, the default, means the swatch does nothing
		virtual IGRWidgetColourPicker& SetColourDialog(IGRColourDialog* dialog) = 0;

		// The handler must remain valid while it is set. Null removes it
		virtual IGRWidgetColourPicker& SetEventHandler(IGRColourPickerEvents* eventHandler) = 0;

		virtual IGRWidgetColourPicker& SetFont(GRFontId fontId) = 0;

		// Opens the dialog, as clicking the swatch does. The dialog is shown the colour as opaque, and sets red, green and blue, keeping the alpha. Returns true if a colour was chosen
		virtual bool OpenColourDialog() = 0;

		// The swatch button
		[[nodiscard]] virtual IGRWidgetButton& Swatch() = 0;

		// The editor for a channel: 0 red, 1 green, 2 blue, 3 alpha. Returns nullptr for any other index
		[[nodiscard]] virtual IGRWidgetEditBox* ChannelEditor(int32 channel) = 0;

		// A compact picker is as wide as its swatch and four boxes that each fit a three digit value in the font at the UI zoom level, with their paddings, instead of expanding to the width of its parent.
		// The parts are left aligned, and the rest of the parent is left empty. Not compact by default. Declared last, so the vtable slots of the earlier methods do not move
		virtual IGRWidgetColourPicker& SetCompact(bool isCompact) = 0;
		[[nodiscard]] virtual bool IsCompact() const = 0;

		// The width a compact picker is when it is the given number of pixels high, which is also the width of its swatch: the swatch, four boxes, and the gaps between the parts, at the current UI zoom level
		[[nodiscard]] virtual int32 CompactWidth(int32 height) = 0;
	};

	// Creates a colour picker, which expands to the width of its parent unless it is made compact, 24 pixels high at a UI zoom level of 1. Set a colour dialog and an event handler to make use of it
	ROCOCO_GUI_RETAINED_API IGRWidgetColourPicker& CreateColourPicker(IGRWidget& parent, GRFontId fontId = GRFontId::NONE);

	DECLARE_ROCOCO_INTERFACE IGRWidgetPathField;

	ROCOCO_INTERFACE IGRPathFieldEvents
	{
		// The browse button was clicked. The handler might show a file dialog, a path editor or anything else, and call field.SetPath with the result, now or later
		virtual void OnBrowse(IGRWidgetPathField& field) = 0;

		// Editing: the path was typed into. Committed: the editor lost focus, or SetPath was called with notify true
		virtual void OnPathChanged(IGRWidgetPathField& field, cstr path, EGRValueChange change) = 0;
	};

	// An edit box for a path, followed by a browse button. The field knows nothing of files: browsing and validation go through the handlers the host wires in
	ROCOCO_INTERFACE IGRWidgetPathField : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// Sets the text of the editor, and validates it. With notify true the event handler is told of a committed change
		virtual void SetPath(cstr path, bool notify) = 0;

		// Copies the path to the buffer, truncating if needs be. Returns the length of the path, including the trailing nul
		virtual int32 GetPath(char* buffer, int32 capacity) const = 0;

		// The handler must remain valid while it is set. Null removes it
		virtual IGRWidgetPathField& SetEventHandler(IGRPathFieldEvents* eventHandler) = 0;

		// A path the validator rejects is drawn in the INVALID_TEXT colour. The validator must remain valid while it is set. Null removes it
		virtual IGRWidgetPathField& SetValidator(IGREditValidator* validator) = 0;

		// Returns false if and only if the validator rejected the path
		[[nodiscard]] virtual bool IsValid() const = 0;

		// Runs the validator again, for when what it checks, such as the files on disk, may have changed
		virtual void Revalidate() = 0;

		// Tells the event handler to browse, as clicking the browse button does
		virtual void Browse() = 0;

		[[nodiscard]] virtual IGRWidgetEditBox& Editor() = 0;
		[[nodiscard]] virtual IGRWidgetButton& BrowseButton() = 0;
	};

	// Creates a path field, which expands to the width of its parent, 24 pixels high. The browse button has the title '...', and may be given an image with BrowseButton().SetImagePath(...)
	ROCOCO_GUI_RETAINED_API IGRWidgetPathField& CreatePathField(IGRWidget& parent, int32 capacity = (int32)EGRPaths::MAX_FULL_PATH_LENGTH, GRFontId fontId = GRFontId::NONE);

	// Supplies the names a material picker steps through. The picker has no link to a renderer
	ROCOCO_INTERFACE IGRMaterialEnumerator
	{
		[[nodiscard]] virtual int32 MaterialCount() = 0;

		// Returns the name at the index, or nullptr if the index is out of range. The pointer need only remain valid until the next call to the enumerator
		[[nodiscard]] virtual cstr MaterialName(int32 index) = 0;
	};

	DECLARE_ROCOCO_INTERFACE IGRWidgetMaterialPicker;

	ROCOCO_INTERFACE IGRMaterialPickerEvents
	{
		// Editing: the name was typed into. Committed: the editor lost focus, a spinner arrow or key changed the selection, or SetMaterial was called with notify true.
		// picker.SelectedIndex() gives the index of the name in the enumerator, or -1 for the placeholder or an unknown name, and picker.IsValid() is false for an unknown name
		virtual void OnMaterialChanged(IGRWidgetMaterialPicker& picker, cstr name, EGRValueChange change) = 0;
	};

	// An edit box for a material name between two spinner arrows. The arrows, and PgUp and PgDn in the editor, step through the names of the enumerator.
	// A name the enumerator does not know is drawn in the INVALID_TEXT colour
	ROCOCO_INTERFACE IGRWidgetMaterialPicker : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// Sets the enumerator, which must remain valid while it is set, then looks up the name again
		virtual IGRWidgetMaterialPicker& SetEnumerator(IGRMaterialEnumerator& enumerator) = 0;

		// A placeholder, such as "random", is a valid name that comes before the first name of the enumerator. An empty editor is committed as the placeholder. Null or an empty string removes it
		virtual IGRWidgetMaterialPicker& SetPlaceholder(cstr placeholder) = 0;

		// The handler must remain valid while it is set. Null removes it
		virtual IGRWidgetMaterialPicker& SetEventHandler(IGRMaterialPickerEvents* eventHandler) = 0;

		// Sets the name in the editor and looks it up. With notify true the event handler is told of a committed change
		virtual void SetMaterial(cstr name, bool notify) = 0;

		// Copies the name to the buffer, truncating if needs be. Returns the length of the name, including the trailing nul
		virtual int32 GetMaterial(char* buffer, int32 capacity) const = 0;

		// Steps through the names, stopping at the placeholder, or the first name if there is no placeholder, and at the last name. From an unknown name a step right goes to the first name
		// and a step left to the placeholder, or the first name. The event handler is told of a committed change if the selection changed
		virtual void Advance(int32 delta) = 0;

		// The index of the name in the enumerator, or -1 for the placeholder or an unknown name
		[[nodiscard]] virtual int32 SelectedIndex() const = 0;

		// Returns false if and only if the name is neither the placeholder nor a name of the enumerator
		[[nodiscard]] virtual bool IsValid() const = 0;

		// Looks up the name again, for when the names of the enumerator have changed
		virtual void Refresh() = 0;

		[[nodiscard]] virtual IGRWidgetEditBox& Editor() = 0;
		[[nodiscard]] virtual IGRWidgetButton& PreviousButton() = 0;
		[[nodiscard]] virtual IGRWidgetButton& NextButton() = 0;
	};

	// Creates a material picker, which expands to the width of its parent, 24 pixels high. The enumerator must remain valid while it is set
	ROCOCO_GUI_RETAINED_API IGRWidgetMaterialPicker& CreateMaterialPicker(IGRWidget& parent, IGRMaterialEnumerator& enumerator, int32 capacity = (int32)EGRPaths::MAX_FULL_PATH_LENGTH, GRFontId fontId = GRFontId::NONE);

	DECLARE_ROCOCO_INTERFACE IGRWidgetFloatRange;

	ROCOCO_INTERFACE IGRFloatRangeEvents
	{
		// Editing: a box was typed into, and the values are what the boxes would commit. Committed: a box lost focus, or SetRange was called with notify true
		virtual void OnRangeChanged(IGRWidgetFloatRange& range, double lower, double upper, EGRValueChange change) = 0;
	};

	// Two number boxes in a row, for the lower and upper ends of a range. Both ends are clamped to the limits, and the lower end is never more than the upper end.
	// Text that would be clamped, or is not a number, is drawn in the INVALID_TEXT colour until it is committed
	ROCOCO_INTERFACE IGRWidgetFloatRange : IGRBase
	{
		ROCOCO_GUI_RETAINED_API static cstr InterfaceId();
		[[nodiscard]] virtual IGRPanel& Panel() = 0;
		[[nodiscard]] virtual IGRWidget& Widget() = 0;

		// Sets the limits, swapping them if minValue > maxValue, and clamps the range to them. Limits that are not finite are ignored
		virtual void SetLimits(double minValue, double maxValue) = 0;

		// Sets the range, swapping the ends if lower > upper, and clamping them to the limits. With notify true the event handler is told of a committed change
		virtual void SetRange(double lower, double upper, bool notify) = 0;

		[[nodiscard]] virtual double Lower() const = 0;
		[[nodiscard]] virtual double Upper() const = 0;
		[[nodiscard]] virtual double MinValue() const = 0;
		[[nodiscard]] virtual double MaxValue() const = 0;

		// The number of decimal places shown, from 0 to 9, after which trailing zeros are removed. The default is 3
		virtual IGRWidgetFloatRange& SetDecimalPlaces(int32 decimalPlaces) = 0;

		// The handler must remain valid while it is set. Null removes it
		virtual IGRWidgetFloatRange& SetEventHandler(IGRFloatRangeEvents* eventHandler) = 0;

		virtual IGRWidgetFloatRange& SetFont(GRFontId fontId) = 0;

		[[nodiscard]] virtual IGRWidgetEditBox& LowerEditor() = 0;
		[[nodiscard]] virtual IGRWidgetEditBox& UpperEditor() = 0;
	};

	// Creates a float range, which expands to the width of its parent, 24 pixels high. The range starts as the limits
	ROCOCO_GUI_RETAINED_API IGRWidgetFloatRange& CreateFloatRange(IGRWidget& parent, double minValue, double maxValue, GRFontId fontId = GRFontId::NONE);

	ROCOCO_GUI_RETAINED_API void SetSchemeColours_ThemeGrey(IGRScheme& scheme);
	ROCOCO_GUI_RETAINED_API void SetPropertyEditorColours_PastelScheme(IGRPanel& framePanel);

	ROCOCO_GUI_RETAINED_API void MakeTransparent(IGRPanel& panel, EGRSchemeColourSurface surface);

	// Get an editor filter for 32-bit floating point numbers. Valid for the lifespan of the executable
	ROCOCO_GUI_RETAINED_API IGREditFilter& GetF32Filter();

	// Get an editor filter for 64-bit floating point numbers. Valid for the lifespan of the executable
	ROCOCO_GUI_RETAINED_API IGREditFilter& GetF64Filter();

	// Get an editor filter for signed32-bit integers. Valid for the lifespan of the executable
	ROCOCO_GUI_RETAINED_API IGREditFilter& GetI32Filter();

	// Get an editor filter for signed 64-bit integers. Valid for the lifespan of the executable
	ROCOCO_GUI_RETAINED_API IGREditFilter& GetI64Filter();

	// Get an editor filter for unsigned 64-bit integers. Valid for the lifespan of the executable
	ROCOCO_GUI_RETAINED_API IGREditFilter& GetUnsignedFilter();

	ROCOCO_GUI_RETAINED_API EGREventRouting RouteEventToHandler(IGRPanel& panel, GRWidgetEvent& ev);

	ROCOCO_GUI_RETAINED_API bool IsCandidateDescendantOfParent(IGRPanel& parent, IGRPanel& candidate);

	// Recursively iterates through the panel and its children, will focus the first panel that has acceptsFocus flag set. Returns the new focus if successful, else nullptr
	ROCOCO_GUI_RETAINED_API IGRPanel* TrySetDeepFocus(IGRPanel& panel);

	ROCOCO_GUI_RETAINED_API IGRCustodian& GetCustodian(IGRPanel& panel);
	ROCOCO_GUI_RETAINED_API IGRCustodian& GetCustodian(IGRWidget& widget);

	ROCOCO_GUI_RETAINED_API void RaiseError(IGRPanel& panel, EGRErrorCode errCode, cstr function, const char* format, ...);

	ROCOCO_GUI_RETAINED_API void DrawEdge(EGRSchemeColourSurface topLeft, EGRSchemeColourSurface bottomRight, IGRPanel& panel, IGRRenderContext& rc);

	ROCOCO_GUI_RETAINED_API IGRWidgetText& AddGameOptionTitleWidget(IGRWidget& parentWidget, const GameOptionConfig& config);

	ROCOCO_GUI_RETAINED_API IGRWidgetMainFrame* FindOwner(IGRWidget& widget);

	ROCOCO_GUI_RETAINED_API void RotateFocusToNextSibling(IGRWidget& focusWidget, bool nextRatherThanPrevious = true);
	ROCOCO_GUI_RETAINED_API void SetFocusElseRotateFocusToNextSibling(IGRPanel& panel, bool nextRatherThanPrevious = true);

	ROCOCO_GUI_RETAINED_API void MoveFocusIntoChildren(IGRPanel& panel);

	/*
	*  Take focus from the current focus target to one of its ancestors with the AcceptsFocus flag
	*  If there is a focus the function returns with a Terminate routing value.
	*  Otherwise returns NextHandler
	*/
	ROCOCO_GUI_RETAINED_API EGREventRouting MoveFocusToAncestor(IGRPanel& panel);

	// Generates an event which is generally used to play audio or visual notifications that a selection has changed
	ROCOCO_GUI_RETAINED_API void NotifySelectionChanged(IGRPanel& panel, EGRSelectionChangeOrigin origin);
}