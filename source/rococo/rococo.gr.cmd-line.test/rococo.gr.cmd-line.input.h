// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once
#include <rococo.gui.retained.ex.h>

namespace Rococo::IO
{
	DECLARE_ROCOCO_INTERFACE IInstallation;
}

// Scriptable input for the retained GUI command line test. Events are injected through the same IGRSystem entry points the win32 GDI host uses
namespace Rococo::Gui::CmdLine
{
	// Sections of the command line log. Each line the app emits belongs to one section, and the --log option selects which are printed
	enum class ELogSection : uint32
	{
		None = 0,
		Frames = 1,		// The per frame render log, between Start-Of-Frame and End-Of-Frame
		Snapshots = 2,	// Panel tree snapshots taken during rendering
		Input = 4,		// One line per injected input event, with the routing result
		Events = 8,		// Widget events raised by the GUI, as dispatched to the event handler
		Focus = 16,		// Focus changes reported to the custodian
		Asserts = 32,	// Script assertions and marks
		Info = 64,		// Test results and other information
		All = 127
	};

	ROCOCO_INTERFACE IGRCmdLineLog
	{
		[[nodiscard]] virtual bool IsEnabled(ELogSection section) const = 0;

		// Emits a single line in the given section. Control characters in the formatted text are replaced with '?'. Do not include the newline
		virtual void Line(ELogSection section, cstr format, ...) = 0;
	};

	// Implemented by the app that owns the GR system and the render context
	ROCOCO_INTERFACE IGRInputHost
	{
		[[nodiscard]] virtual IGRSystemSupervisor& GR() = 0;
		[[nodiscard]] virtual IGRCmdLineLog& Log() = 0;

		// The panel at the root of selector searches, usually the main frame panel
		[[nodiscard]] virtual IGRPanel& SearchRoot() = 0;

		// Lays out and renders all frames once, emitting the frame log if the Frames section is enabled
		virtual void RenderFrame() = 0;

		// Prints a snapshot of the panel tree under the search root, if the Snapshots section is enabled
		virtual void Snapshot(cstr name) = 0;

		// The point the render context reports as hovered, which widgets use when rendering their hover states
		virtual void SetCursorHoverPoint(Vec2i pos) = 0;
		[[nodiscard]] virtual Vec2i CursorHoverPoint() const = 0;
	};

	enum class EGRMouseButton
	{
		Left,
		Right,
		Middle
	};

	struct GRModifiers
	{
		bool ctrl = false;
		bool shift = false;
		bool alt = false;
	};

	// Injects input into the GR system between frames. Every method that injects an event logs one line, routes the event as the win32 GDI host does,
	// dispatches the widget events the GUI raised, and then renders one frame, as the host's paint after each input message would
	ROCOCO_INTERFACE IGRInputDriver
	{
		virtual EGREventRouting MoveTo(Vec2i pos) = 0;
		virtual EGREventRouting ButtonDown(EGRMouseButton button) = 0;
		virtual EGREventRouting ButtonUp(EGRMouseButton button) = 0;

		// Moves to the point, then left button down and up
		virtual void Click(Vec2i pos) = 0;

		// Moves to the start, left button down, moves to the end in the given number of steps, then left button up
		virtual void Drag(Vec2i from, Vec2i to, int steps) = 0;

		// Vertical wheel at the current cursor position. 120 is one notch away from the user, -120 one notch toward the user
		virtual EGREventRouting Wheel(int32 delta) = 0;

		// Key events. Unicode is the character the key produces, or 0 for none. Modifiers apply to both key and cursor events until changed
		virtual EGREventRouting KeyDown(uint16 vkey, int32 unicode = 0) = 0;
		virtual EGREventRouting KeyUp(uint16 vkey) = 0;
		virtual void KeyPress(uint16 vkey, int32 unicode = 0) = 0;
		virtual void SetModifiers(const GRModifiers& modifiers) = 0;

		// Key down and key up for each character, carrying the character as unicode. Characters must be printable ASCII
		virtual void TypeText(cstr text) = 0;

		// Renders frames without injecting anything
		virtual void WaitFrames(int nFrames) = 0;

		// Emits a line in the Asserts section, so that a log can be correlated with the script that produced it
		virtual void Mark(cstr text) = 0;

		[[nodiscard]] virtual Vec2i CursorPos() const = 0;
		[[nodiscard]] virtual IGRInputHost& Host() = 0;

		virtual void Free() = 0;
	};

	// The driver installs itself as the GR event handler for its lifetime, so that it can log widget events, and restores the old handler when freed
	[[nodiscard]] IGRInputDriver* CreateInputDriver(IGRInputHost& host);

	// Finds a panel from a selector. A selector is a list of segments separated by '/'. Each segment is a panel description, optionally followed by [n] to take the
	// nth (0 based) match in depth first order, or #id for a panel id. The first segment may match the root itself, later segments search the descendants of the previous match.
	// Returns nullptr if there is no match
	[[nodiscard]] IGRPanel* FindPanelBySelector(IGRSystem& gr, IGRPanel& root, cstr selector);

	// Retrieves a debug field of a panel. The pseudo fields id, desc, type, rect, collapsed and focused are evaluated directly, other keys are looked up first
	// in the widget's IGRWidgetDebugger output, then in the panel's AppendDebugInfo output. Returns false if the key is not found
	[[nodiscard]] bool TryGetDebugField(IGRPanel& panel, cstr key, Strings::StringBuilder& value);

	// Maps names such as VK_TAB, VK_RETURN, TAB or A to virtual key codes. Returns 0 if the name is unknown
	[[nodiscard]] uint16 VirtualKeyFromName(cstr name);

	// Gives the VK_ name for a virtual key code, or nullptr if there is none
	[[nodiscard]] cstr VirtualKeyName(uint16 vkey);

	// Parses the S-expression input script at the path (a ! prefix means the content folder) and runs it against the driver. Throws on a parse error or a failed assertion
	void RunInputScript(IGRInputDriver& driver, IO::IInstallation& installation, cstr scriptPath);
}