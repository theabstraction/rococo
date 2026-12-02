// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "rococo.gr.cmd-line.input.h"
#include <rococo.io.h>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.ui.h>
#include <rococo.vkeys.h>
#include <rococo.hashtable.h>
#include <rococo.allocators.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Gui::CmdLine;
using namespace Rococo::Sex;
using namespace Rococo::Strings;

namespace
{
	struct VKeyName
	{
		cstr name;
		uint16 code;
	};

	using namespace Rococo::IO::VirtualKeys;

	// The first name given for a code is the one used in logs. The win32 names are used where they differ from the Rococo VKCode names
	const VKeyName s_VKeyNames[] =
	{
		{ "VK_LBUTTON", VKCode_LBUTTON }, { "VK_RBUTTON", VKCode_RBUTTON }, { "VK_MBUTTON", VKCode_MBUTTON },
		{ "VK_BACK", VKCode_BACKSPACE }, { "VK_BACKSPACE", VKCode_BACKSPACE },
		{ "VK_TAB", VKCode_TAB }, { "VK_CLEAR", VKCode_CLEAR },
		{ "VK_RETURN", VKCode_ENTER }, { "VK_ENTER", VKCode_ENTER },
		{ "VK_SHIFT", VKCode_SHIFT }, { "VK_CONTROL", VKCode_CTRL }, { "VK_CTRL", VKCode_CTRL }, { "VK_MENU", VKCode_ALT }, { "VK_ALT", VKCode_ALT },
		{ "VK_PAUSE", VKCode_PAUSE }, { "VK_CAPITAL", VKCode_CAPSLOCK }, { "VK_CAPSLOCK", VKCode_CAPSLOCK },
		{ "VK_ESCAPE", VKCode_ESCAPE }, { "VK_ESC", VKCode_ESCAPE },
		{ "VK_SPACE", VKCode_SPACEBAR }, { "VK_SPACEBAR", VKCode_SPACEBAR },
		{ "VK_PRIOR", VKCode_PGUP }, { "VK_PGUP", VKCode_PGUP }, { "VK_NEXT", VKCode_PGDOWN }, { "VK_PGDOWN", VKCode_PGDOWN },
		{ "VK_END", VKCode_END }, { "VK_HOME", VKCode_HOME },
		{ "VK_LEFT", VKCode_LEFT }, { "VK_UP", VKCode_UP }, { "VK_RIGHT", VKCode_RIGHT }, { "VK_DOWN", VKCode_DOWN },
		{ "VK_SELECT", VKCode_SELECT }, { "VK_PRINT", VKCode_PRINT }, { "VK_EXECUTE", VKCode_EXECUTE }, { "VK_SNAPSHOT", VKCode_PRTSC },
		{ "VK_INSERT", VKCode_INSERT }, { "VK_DELETE", VKCode_DELETE }, { "VK_HELP", VKCode_HELP },
		{ "VK_0", VKCode_0 }, { "VK_1", VKCode_1 }, { "VK_2", VKCode_2 }, { "VK_3", VKCode_3 }, { "VK_4", VKCode_4 },
		{ "VK_5", VKCode_5 }, { "VK_6", VKCode_6 }, { "VK_7", VKCode_7 }, { "VK_8", VKCode_8 }, { "VK_9", VKCode_9 },
		{ "VK_A", VKCode_A }, { "VK_B", VKCode_B }, { "VK_C", VKCode_C }, { "VK_D", VKCode_D }, { "VK_E", VKCode_E }, { "VK_F", VKCode_F },
		{ "VK_G", VKCode_G }, { "VK_H", VKCode_H }, { "VK_I", VKCode_I }, { "VK_J", VKCode_J }, { "VK_K", VKCode_K }, { "VK_L", VKCode_L },
		{ "VK_M", VKCode_M }, { "VK_N", VKCode_N }, { "VK_O", VKCode_O }, { "VK_P", VKCode_P }, { "VK_Q", VKCode_Q }, { "VK_R", VKCode_R },
		{ "VK_S", VKCode_S }, { "VK_T", VKCode_T }, { "VK_U", VKCode_U }, { "VK_V", VKCode_V }, { "VK_W", VKCode_W }, { "VK_X", VKCode_X },
		{ "VK_Y", VKCode_Y }, { "VK_Z", VKCode_Z },
		{ "VK_LWIN", VKCode_LWIN }, { "VK_RWIN", VKCode_RWIN }, { "VK_APPS", VKCode_APPS },
		{ "VK_NUMPAD0", VKCode_NUM0 }, { "VK_NUMPAD1", VKCode_NUM1 }, { "VK_NUMPAD2", VKCode_NUM2 }, { "VK_NUMPAD3", VKCode_NUM3 }, { "VK_NUMPAD4", VKCode_NUM4 },
		{ "VK_NUMPAD5", VKCode_NUM5 }, { "VK_NUMPAD6", VKCode_NUM6 }, { "VK_NUMPAD7", VKCode_NUM7 }, { "VK_NUMPAD8", VKCode_NUM8 }, { "VK_NUMPAD9", VKCode_NUM9 },
		{ "VK_F1", VKCode_F1 }, { "VK_F2", VKCode_F2 }, { "VK_F3", VKCode_F3 }, { "VK_F4", VKCode_F4 }, { "VK_F5", VKCode_F5 }, { "VK_F6", VKCode_F6 },
		{ "VK_F7", VKCode_F7 }, { "VK_F8", VKCode_F8 }, { "VK_F9", VKCode_F9 }, { "VK_F10", VKCode_F10 }, { "VK_F11", VKCode_F11 }, { "VK_F12", VKCode_F12 },
		{ "VK_NUMLOCK", VKCode_NUMLOCK }, { "VK_SCROLL", VKCode_SCROLLLOCK },
		{ "VK_LSHIFT", VKCode_LSHIFT }, { "VK_RSHIFT", VKCode_RSHIFT }, { "VK_LCONTROL", VKCode_LCTRL }, { "VK_RCONTROL", VKCode_RCTRL },
		{ "VK_LMENU", VKCode_LMENU }, { "VK_RMENU", VKCode_RMENU }
	};

	cstr ButtonName(EGRMouseButton button)
	{
		switch (button)
		{
		case EGRMouseButton::Left:
			return "Left";
		case EGRMouseButton::Right:
			return "Right";
		default:
			return "Middle";
		}
	}

	cstr WidgetEventName(EGRWidgetEventType type)
	{
		switch (type)
		{
		case EGRWidgetEventType::BUTTON_CLICK: return "BUTTON_CLICK";
		case EGRWidgetEventType::RADIO_SELECT: return "RADIO_SELECT";
		case EGRWidgetEventType::BUTTON_KEYPRESS_DOWN: return "BUTTON_KEYPRESS_DOWN";
		case EGRWidgetEventType::BUTTON_KEYPRESS_UP: return "BUTTON_KEYPRESS_UP";
		case EGRWidgetEventType::BOOL_CHANGED: return "BOOL_CHANGED";
		case EGRWidgetEventType::CHOICE_MADE: return "CHOICE_MADE";
		case EGRWidgetEventType::EDITOR_UPDATED: return "EDITOR_UPDATED";
		case EGRWidgetEventType::DROP_DOWN_COLLAPSED: return "DROP_DOWN_COLLAPSED";
		case EGRWidgetEventType::DROP_DOWN_EXPANDED: return "DROP_DOWN_EXPANDED";
		case EGRWidgetEventType::BUTTON_CLICK_OUTSIDE: return "BUTTON_CLICK_OUTSIDE";
		case EGRWidgetEventType::SCROLLER_RELEASED: return "SCROLLER_RELEASED";
		case EGRWidgetEventType::ON_HINT_HOVER: return "ON_HINT_HOVER";
		case EGRWidgetEventType::GET_HINT_HOVER: return "GET_HINT_HOVER";
		case EGRWidgetEventType::SLIDER_HELD: return "SLIDER_HELD";
		case EGRWidgetEventType::SLIDER_NEW_POS: return "SLIDER_NEW_POS";
		case EGRWidgetEventType::UPDATED_CLIENTAREA_HEIGHT: return "UPDATED_CLIENTAREA_HEIGHT";
		case EGRWidgetEventType::ARE_DESCENDANTS_OBSCURED: return "ARE_DESCENDANTS_OBSCURED";
		default: return type >= EGRWidgetEventType::USER_DEFINED ? "USER_DEFINED" : "UNKNOWN";
		}
	}

	// The virtual key a US keyboard sends for a printable character, or 0 if there is no single key for it
	uint16 VirtualKeyForChar(char c)
	{
		if (c >= 'a' && c <= 'z') return (uint16)(VKCode_A + (c - 'a'));
		if (c >= 'A' && c <= 'Z') return (uint16)(VKCode_A + (c - 'A'));
		if (c >= '0' && c <= '9') return (uint16)(VKCode_0 + (c - '0'));
		if (c == ' ') return (uint16) VKCode_SPACEBAR;
		return 0;
	}

	// Implements the input driver. It is the IGREventHistory for the events it routes, as the GDI custodian is for the events it routes
	struct GRInputDriver : IGRInputDriver, IGREventHistory, IGREventHandler
	{
		IGRInputHost& host;
		IGREventHandler* previousHandler = nullptr;
		Vec2i cursorPos;
		GRModifiers modifiers;
		int64 eventCount = 0;

		GRInputDriver(IGRInputHost& _host) : host(_host), cursorPos(_host.CursorHoverPoint())
		{
			previousHandler = host.GR().SetEventHandler(this);
		}

		virtual ~GRInputDriver()
		{
			auto* replaced = host.GR().SetEventHandler(previousHandler);
			UNUSED(replaced);
		}

		void Free() override
		{
			delete this;
		}

		IGRInputHost& Host() override
		{
			return host;
		}

		Vec2i CursorPos() const override
		{
			return cursorPos;
		}

		void RecordWidget(IGRWidget& widget) override
		{
			UNUSED(widget);
		}

		EGREventRouting OnGREvent(GRWidgetEvent& ev) override
		{
			auto& log = host.Log();
			if (log.IsEnabled(ELogSection::Events))
			{
				IGRWidget* widget = host.GR().FindWidget(ev.panelId);
				cstr desc = widget ? widget->Panel().Desc() : "<gone>";
				log.Line(ELogSection::Events, "Event %s panel %lld [%s] i %lld s \"%s\"", WidgetEventName(ev.eventType), ev.panelId, desc ? desc : "<null>", ev.iMetaData, ev.sMetaData ? ev.sMetaData : "");
			}
			return EGREventRouting::Terminate;
		}

		GRKeyContextFlags Context() const
		{
			GRKeyContextFlags context{};
			context.isCtrlHeld = modifiers.ctrl;
			context.isShiftHeld = modifiers.shift;
			context.isAltHeld = modifiers.alt;
			return context;
		}

		// After each injected event the host would dispatch the GUI's events and repaint
		void AfterEvent()
		{
			host.GR().DispatchMessages();
			host.RenderFrame();
		}

		EGREventRouting RouteClick(uint16 buttonFlags, int32 wheelDelta)
		{
			static_assert(sizeof(GRCursorClick) == sizeof(uint16));

			GRCursorClick click;
			memcpy(&click, &buttonFlags, sizeof(click));

			eventCount++;
			GRCursorEvent ev{ *this, cursorPos, eventCount, click, EGRCursorIcon::Unspecified, wheelDelta, Context() };
			return host.GR().RouteCursorClickEvent(ev);
		}

		EGREventRouting MoveTo(Vec2i pos) override
		{
			cursorPos = pos;
			host.SetCursorHoverPoint(pos);

			host.Log().Line(ELogSection::Input, "Input MouseMove %d %d", pos.x, pos.y);

			eventCount++;
			GRCursorClick noButtons;
			uint16 zero = 0;
			memcpy(&noButtons, &zero, sizeof(noButtons));
			GRCursorEvent ev{ *this, cursorPos, eventCount, noButtons, EGRCursorIcon::Arrow, 0, Context() };
			EGREventRouting routing = host.GR().RouteCursorMoveEvent(ev);
			AfterEvent();
			return routing;
		}

		// The raw input button flags, which GRCursorClick mirrors bit for bit
		enum : uint16
		{
			LEFT_DOWN = 0x0001, LEFT_UP = 0x0002, RIGHT_DOWN = 0x0004, RIGHT_UP = 0x0008, MIDDLE_DOWN = 0x0010, MIDDLE_UP = 0x0020, VWHEEL = 0x0400
		};

		EGREventRouting Button(EGRMouseButton button, bool isDown)
		{
			uint16 flags;
			switch (button)
			{
			case EGRMouseButton::Left:
				flags = isDown ? LEFT_DOWN : LEFT_UP;
				break;
			case EGRMouseButton::Right:
				flags = isDown ? RIGHT_DOWN : RIGHT_UP;
				break;
			default:
				flags = isDown ? MIDDLE_DOWN : MIDDLE_UP;
				break;
			}

			host.Log().Line(ELogSection::Input, "Input %sButton%s %d %d", ButtonName(button), isDown ? "Down" : "Up", cursorPos.x, cursorPos.y);
			EGREventRouting routing = RouteClick(flags, 0);
			AfterEvent();
			return routing;
		}

		EGREventRouting ButtonDown(EGRMouseButton button) override
		{
			return Button(button, true);
		}

		EGREventRouting ButtonUp(EGRMouseButton button) override
		{
			return Button(button, false);
		}

		void Click(Vec2i pos) override
		{
			MoveTo(pos);
			ButtonDown(EGRMouseButton::Left);
			ButtonUp(EGRMouseButton::Left);
		}

		void Drag(Vec2i from, Vec2i to, int steps) override
		{
			steps = max(1, steps);

			MoveTo(from);
			ButtonDown(EGRMouseButton::Left);

			for (int i = 1; i <= steps; i++)
			{
				Vec2i p;
				p.x = from.x + ((to.x - from.x) * i) / steps;
				p.y = from.y + ((to.y - from.y) * i) / steps;
				MoveTo(p);
			}

			ButtonUp(EGRMouseButton::Left);
		}

		EGREventRouting Wheel(int32 delta) override
		{
			host.Log().Line(ELogSection::Input, "Input MouseWheel %d at %d %d", delta, cursorPos.x, cursorPos.y);
			EGREventRouting routing = RouteClick(VWHEEL, delta);
			AfterEvent();
			return routing;
		}

		// Matches the GDI custodian's RouteKeyboardEvent: the key goes to the focus and its ancestors, and if nothing consumes it, it is applied globally
		EGREventRouting RouteKey(uint16 vkey, bool isUp, int32 unicode)
		{
			KeyboardEvent key{};
			key.VKey = vkey;
			key.Flags = (uint16)(isUp ? 0x0001 : 0x0000); // RI_KEY_BREAK marks a key up
			key.Message = isUp ? 0x0101u /* WM_KEYUP */ : 0x0100u /* WM_KEYDOWN */;
			key.unicode = unicode;

			eventCount++;
			GRKeyEvent keyEvent{ *this, eventCount, key, Context() };
			EGREventRouting routing = host.GR().RouteKeyEvent(keyEvent);
			if (routing == EGREventRouting::NextHandler)
			{
				EGREventRouting globalRouting = host.GR().ApplyKeyGlobally(keyEvent);
				if (globalRouting == EGREventRouting::Terminate)
				{
					return EGREventRouting::Terminate;
				}
			}

			return routing;
		}

		void LogKey(cstr action, uint16 vkey, int32 unicode)
		{
			auto& log = host.Log();
			if (!log.IsEnabled(ELogSection::Input))
			{
				return;
			}

			char keyName[16];
			cstr name = VirtualKeyName(vkey);
			if (!name)
			{
				SafeFormat(keyName, "VK_0x%2.2X", vkey);
				name = keyName;
			}

			char mods[24];
			SafeFormat(mods, "%s%s%s", modifiers.ctrl ? " Ctrl" : "", modifiers.shift ? " Shift" : "", modifiers.alt ? " Alt" : "");

			if (unicode == ' ')
			{
				log.Line(ELogSection::Input, "Input %s %s char space%s", action, name, mods);
			}
			else if (unicode > 32 && unicode < 127)
			{
				log.Line(ELogSection::Input, "Input %s %s char %c%s", action, name, (char)unicode, mods);
			}
			else if (unicode != 0)
			{
				log.Line(ELogSection::Input, "Input %s %s char %d%s", action, name, unicode, mods);
			}
			else
			{
				log.Line(ELogSection::Input, "Input %s %s%s", action, name, mods);
			}
		}

		EGREventRouting KeyDown(uint16 vkey, int32 unicode) override
		{
			LogKey("KeyDown", vkey, unicode);
			EGREventRouting routing = RouteKey(vkey, false, unicode);
			AfterEvent();
			return routing;
		}

		EGREventRouting KeyUp(uint16 vkey) override
		{
			LogKey("KeyUp", vkey, 0);
			EGREventRouting routing = RouteKey(vkey, true, 0);
			AfterEvent();
			return routing;
		}

		void KeyPress(uint16 vkey, int32 unicode) override
		{
			KeyDown(vkey, unicode);
			KeyUp(vkey);
		}

		void SetModifiers(const GRModifiers& modifiers) override
		{
			this->modifiers = modifiers;
		}

		void TypeText(cstr text) override
		{
			if (text == nullptr)
			{
				return;
			}

			GRModifiers oldModifiers = modifiers;

			for (cstr p = text; *p != 0; p++)
			{
				char c = *p;
				if (c < 32 || c > 126)
				{
					Throw(0, "%s: only printable ASCII characters can be typed. Use a key press for character code %d", __ROCOCO_FUNCTION__, (int)(unsigned char)c);
				}

				modifiers.shift = oldModifiers.shift || (c >= 'A' && c <= 'Z');
				KeyPress(VirtualKeyForChar(c), (int32)c);
			}

			modifiers = oldModifiers;
		}

		void WaitFrames(int nFrames) override
		{
			for (int i = 0; i < nFrames; i++)
			{
				host.GR().DispatchMessages();
				host.RenderFrame();
			}
		}

		void Mark(cstr text) override
		{
			host.Log().Line(ELogSection::Asserts, "Mark %s", text ? text : "");
		}
	};

	bool IsAllDigits(cstr s)
	{
		if (*s == 0) return false;
		for (cstr p = s; *p != 0; p++)
		{
			if (*p < '0' || *p > '9') return false;
		}
		return true;
	}

	// Depth first search of the descendants of the panel (and the panel itself if includeSelf) for the nth panel whose description matches desc
	IGRPanel* FindNthByDesc(IGRPanel& panel, cstr desc, bool includeSelf, int& n)
	{
		if (includeSelf && Eq(panel.Desc(), desc))
		{
			if (n == 0)
			{
				return &panel;
			}
			n--;
		}

		for (int32 i = 0; ; i++)
		{
			auto* child = panel.GetChild(i);
			if (!child)
			{
				return nullptr;
			}

			auto* match = FindNthByDesc(*child, desc, true, n);
			if (match)
			{
				return match;
			}
		}
	}

	// Splits ', key value, key value' records into key and value and calls back with each pair. Stops if the callback returns true.
	bool FindDebugRecord(cstr text, cstr key, StringBuilder& value)
	{
		cstr p = text;
		size_t keyLen = strlen(key);

		while (*p != 0)
		{
			while (*p == ',' || *p == ' ' || *p == ':') p++;

			cstr recordStart = p;
			cstr recordEnd = strstr(p, ", ");
			if (!recordEnd) recordEnd = p + strlen(p);

			cstr keyEnd = recordStart;
			while (keyEnd < recordEnd && *keyEnd != ' ' && *keyEnd != ':') keyEnd++;

			if ((size_t)(keyEnd - recordStart) == keyLen && strncmp(recordStart, key, keyLen) == 0)
			{
				cstr valueStart = keyEnd;
				while (valueStart < recordEnd && (*valueStart == ' ' || *valueStart == ':')) valueStart++;

				char buffer[256];
				size_t len = min((size_t)(recordEnd - valueStart), sizeof(buffer) - 1);
				memcpy(buffer, valueStart, len);
				buffer[len] = 0;
				value << buffer;
				return true;
			}

			p = recordEnd;
		}

		return false;
	}

	void ThrowAt(cr_sex s, cstr format, ...)
	{
		char msg[1024];
		va_list args;
		va_start(args, format);
		SafeVFormat(msg, sizeof msg, format, args);
		va_end(args);

		Throw(0, "%s line %d pos %d: %s", s.Tree().Source().Name(), s.Start().y, s.Start().x, msg);
	}

	// Executes the commands of an input script. See RunInputScript for the grammar
	struct InputScriptRunner
	{
		IGRInputDriver& driver;
		IGRInputHost& host;
		stringmap<HString> remembered;

		InputScriptRunner(IGRInputDriver& _driver) : driver(_driver), host(_driver.Host())
		{
		}

		void ExpectArgs(cr_sex s, int minArgs, int maxArgs)
		{
			int nArgs = s.NumberOfElements() - 1;
			if (nArgs < minArgs || nArgs > maxArgs)
			{
				ThrowAt(s, "%s takes %d to %d arguments, but has %d", s[0].c_str(), minArgs, maxArgs, nArgs);
			}
		}

		cstr Text(cr_sex s)
		{
			if (IsCompound(s))
			{
				ThrowAt(s, "Expected an atomic value or a string literal");
			}
			return s.c_str();
		}

		int32 Int(cr_sex s)
		{
			cstr text = Text(s);
			cstr digits = (*text == '-' || *text == '+') ? text + 1 : text;
			if (!IsAllDigits(digits))
			{
				ThrowAt(s, "Expected an integer, but found '%s'", text);
			}
			return atoi(text);
		}

		IGRPanel& Panel(cr_sex s)
		{
			cstr selector = Text(s);
			auto* panel = FindPanelBySelector(host.GR(), host.SearchRoot(), selector);
			if (!panel)
			{
				ThrowAt(s, "No panel matches the selector '%s'", selector);
			}
			return *panel;
		}

		static Vec2i Centre(const GuiRect& r)
		{
			return { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
		}

		// A point is either two integers x y, or (At "selector") for the centre of a panel, or (At "selector" dx dy) for an offset from its top left corner.
		// Returns the number of elements consumed
		int ParsePoint(cr_sex s, int index, Vec2i& point)
		{
			if (index >= s.NumberOfElements())
			{
				ThrowAt(s, "Expected a point at argument %d", index);
			}

			cr_sex sPoint = s[index];
			if (IsCompound(sPoint))
			{
				if (sPoint.NumberOfElements() < 2 || !Eq(sPoint[0].c_str(), "At"))
				{
					ThrowAt(sPoint, "Expected (At \"selector\") or (At \"selector\" dx dy)");
				}

				auto& panel = Panel(sPoint[1]);
				for (IGRPanel* p = &panel; p != nullptr; p = p->Parent())
				{
					if (p->IsCollapsed())
					{
						ThrowAt(sPoint, "Panel %lld [%s] is hidden, because panel %lld [%s] is collapsed, so it cannot be pointed at", panel.Id(), panel.Desc(), p->Id(), p->Desc());
					}
				}

				GuiRect rect = panel.AbsRect();

				if (sPoint.NumberOfElements() == 2)
				{
					point = Centre(rect);
				}
				else if (sPoint.NumberOfElements() == 4)
				{
					point = { rect.left + Int(sPoint[2]), rect.top + Int(sPoint[3]) };
				}
				else
				{
					ThrowAt(sPoint, "Expected (At \"selector\") or (At \"selector\" dx dy)");
				}

				return 1;
			}

			if (index + 1 >= s.NumberOfElements())
			{
				ThrowAt(sPoint, "Expected a y coordinate after the x coordinate");
			}

			point = { Int(sPoint), Int(s[index + 1]) };
			return 2;
		}

		GRModifiers ParseModifiers(cr_sex s, int startIndex)
		{
			GRModifiers m;
			for (int i = startIndex; i < s.NumberOfElements(); i++)
			{
				cstr mod = Text(s[i]);
				if (Eq(mod, "Ctrl")) m.ctrl = true;
				else if (Eq(mod, "Shift")) m.shift = true;
				else if (Eq(mod, "Alt")) m.alt = true;
				else ThrowAt(s[i], "Unknown modifier '%s'. Expected Ctrl, Shift or Alt", mod);
			}
			return m;
		}

		uint16 Key(cr_sex s)
		{
			cstr name = Text(s);
			uint16 vkey = VirtualKeyFromName(name);
			if (vkey == 0)
			{
				ThrowAt(s, "Unknown virtual key '%s'", name);
			}
			return vkey;
		}

		void GetField(cr_sex sPanel, cr_sex sKey, StringBuilder& value)
		{
			auto& panel = Panel(sPanel);
			cstr key = Text(sKey);
			if (!TryGetDebugField(panel, key, value))
			{
				ThrowAt(sKey, "Panel %lld [%s] has no debug field '%s'", panel.Id(), panel.Desc(), key);
			}
		}

		void Pass(cr_sex s, cstr format, ...)
		{
			char msg[512];
			va_list args;
			va_start(args, format);
			SafeVFormat(msg, sizeof msg, format, args);
			va_end(args);

			host.Log().Line(ELogSection::Asserts, "Assert line %d %s: ok", s.Start().y, msg);
		}

		void Execute(cr_sex s)
		{
			if (!IsCompound(s) || s.NumberOfElements() == 0 || IsCompound(s[0]))
			{
				ThrowAt(s, "Expected a command of the form (Command args...)");
			}

			cstr cmd = s[0].c_str();

			if (Eq(cmd, "MoveTo"))
			{
				Vec2i p;
				int n = ParsePoint(s, 1, p);
				ExpectArgs(s, n, n);
				driver.MoveTo(p);
			}
			else if (Eq(cmd, "LeftDown") || Eq(cmd, "LeftUp") || Eq(cmd, "RightDown") || Eq(cmd, "RightUp") || Eq(cmd, "MiddleDown") || Eq(cmd, "MiddleUp"))
			{
				ExpectArgs(s, 0, 0);
				EGRMouseButton button = cmd[0] == 'L' ? EGRMouseButton::Left : (cmd[0] == 'R' ? EGRMouseButton::Right : EGRMouseButton::Middle);
				bool isDown = EndsWith(cmd, "Down");
				if (isDown) driver.ButtonDown(button); else driver.ButtonUp(button);
			}
			else if (Eq(cmd, "Click"))
			{
				Vec2i p = driver.CursorPos();
				int n = s.NumberOfElements() > 1 ? ParsePoint(s, 1, p) : 0;
				ExpectArgs(s, n, n);
				driver.Click(p);
			}
			else if (Eq(cmd, "Drag"))
			{
				Vec2i from, to;
				int n1 = ParsePoint(s, 1, from);
				int n2 = ParsePoint(s, 1 + n1, to);
				ExpectArgs(s, n1 + n2, n1 + n2 + 1);
				int steps = s.NumberOfElements() > 1 + n1 + n2 ? Int(s[1 + n1 + n2]) : 4;
				driver.Drag(from, to, steps);
			}
			else if (Eq(cmd, "Wheel"))
			{
				if (s.NumberOfElements() < 2)
				{
					ThrowAt(s, "(Wheel delta [point]) expects a delta");
				}
				int32 delta = Int(s[1]);
				if (s.NumberOfElements() > 2)
				{
					Vec2i p;
					int n = ParsePoint(s, 2, p);
					ExpectArgs(s, 1 + n, 1 + n);
					driver.MoveTo(p);
				}
				driver.Wheel(delta);
			}
			else if (Eq(cmd, "KeyDown") || Eq(cmd, "KeyUp") || Eq(cmd, "Key"))
			{
				if (s.NumberOfElements() < 2)
				{
					ThrowAt(s, "(%s VK_name [Ctrl] [Shift] [Alt]) expects a virtual key name", cmd);
				}

				uint16 vkey = Key(s[1]);
				driver.SetModifiers(ParseModifiers(s, 2));

				if (Eq(cmd, "KeyDown")) driver.KeyDown(vkey);
				else if (Eq(cmd, "KeyUp")) driver.KeyUp(vkey);
				else driver.KeyPress(vkey);

				driver.SetModifiers(GRModifiers());
			}
			else if (Eq(cmd, "Type"))
			{
				ExpectArgs(s, 1, 1);
				driver.TypeText(Text(s[1]));
			}
			else if (Eq(cmd, "Wait") || Eq(cmd, "Frames"))
			{
				ExpectArgs(s, 1, 1);
				driver.WaitFrames(Int(s[1]));
			}
			else if (Eq(cmd, "Mark"))
			{
				ExpectArgs(s, 1, 1);
				driver.Mark(Text(s[1]));
			}
			else if (Eq(cmd, "Snapshot"))
			{
				ExpectArgs(s, 0, 1);
				host.Snapshot(s.NumberOfElements() > 1 ? Text(s[1]) : "script");
			}
			else if (Eq(cmd, "Focus"))
			{
				ExpectArgs(s, 1, 1);
				auto& panel = Panel(s[1]);
				host.GR().SetFocus(panel.Id());
				host.RenderFrame();
			}
			else if (Eq(cmd, "ExpectFocus"))
			{
				ExpectArgs(s, 1, 1);
				int64 focusId = host.GR().GetFocusId();
				if (Eq(Text(s[1]), "none"))
				{
					if (focusId != -1)
					{
						auto* w = host.GR().FindWidget(focusId);
						ThrowAt(s, "Expected no focus, but panel %lld [%s] has focus", focusId, w ? w->Panel().Desc() : "<unknown>");
					}
					Pass(s, "ExpectFocus none");
				}
				else
				{
					auto& panel = Panel(s[1]);
					if (panel.Id() != focusId)
					{
						auto* w = host.GR().FindWidget(focusId);
						ThrowAt(s, "Expected focus on panel %lld [%s], but the focus is %lld [%s]", panel.Id(), panel.Desc(), focusId, w ? w->Panel().Desc() : "<none>");
					}
					Pass(s, "ExpectFocus %lld [%s]", panel.Id(), panel.Desc());
				}
			}
			else if (Eq(cmd, "ExpectRect"))
			{
				ExpectArgs(s, 5, 5);
				auto& panel = Panel(s[1]);
				GuiRect expected{ Int(s[2]), Int(s[3]), Int(s[4]), Int(s[5]) };
				GuiRect r = panel.AbsRect();
				if (r.left != expected.left || r.top != expected.top || r.right != expected.right || r.bottom != expected.bottom)
				{
					ThrowAt(s, "Expected panel %lld [%s] to have rect %d %d %d %d, but it has %d %d %d %d", panel.Id(), panel.Desc(), expected.left, expected.top, expected.right, expected.bottom, r.left, r.top, r.right, r.bottom);
				}
				Pass(s, "ExpectRect %lld [%s] %d %d %d %d", panel.Id(), panel.Desc(), r.left, r.top, r.right, r.bottom);
			}
			else if (Eq(cmd, "ExpectField") || Eq(cmd, "ExpectFieldNot"))
			{
				ExpectArgs(s, 3, 3);
				AutoFree<IDynamicStringBuilder> value = CreateDynamicStringBuilder(64);
				GetField(s[1], s[2], value->Builder());
				cstr actual = *value->Builder();
				cstr expected = Text(s[3]);
				bool isNot = Eq(cmd, "ExpectFieldNot");
				if (Eq(actual, expected) == isNot)
				{
					ThrowAt(s, "Expected field '%s' of [%s] %sto be '%s', but it is '%s'", Text(s[2]), Text(s[1]), isNot ? "not " : "", expected, actual);
				}
				Pass(s, "%s [%s] %s %s", cmd, Text(s[1]), Text(s[2]), actual);
			}
			else if (Eq(cmd, "Remember"))
			{
				ExpectArgs(s, 3, 3);
				AutoFree<IDynamicStringBuilder> value = CreateDynamicStringBuilder(64);
				GetField(s[2], s[3], value->Builder());
				remembered[Text(s[1])] = HString(*value->Builder());
				host.Log().Line(ELogSection::Asserts, "Remember %s = [%s] %s %s", Text(s[1]), Text(s[2]), Text(s[3]), (cstr) * value->Builder());
			}
			else if (Eq(cmd, "ExpectChanged") || Eq(cmd, "ExpectUnchanged"))
			{
				// (ExpectChanged label "selector" key) compares the current value of the field with the one remembered under the label
				ExpectArgs(s, 3, 3);
				auto i = remembered.find(Text(s[1]));
				if (i == remembered.end())
				{
					ThrowAt(s, "Nothing was remembered as '%s'", Text(s[1]));
				}

				AutoFree<IDynamicStringBuilder> value = CreateDynamicStringBuilder(64);
				GetField(s[2], s[3], value->Builder());
				cstr now = *value->Builder();
				bool changed = !Eq(now, i->second.c_str());
				bool expectChange = Eq(cmd, "ExpectChanged");
				if (changed != expectChange)
				{
					ThrowAt(s, "Expected field '%s' of [%s] to %s, but it was '%s' and is now '%s'", Text(s[3]), Text(s[2]), expectChange ? "change" : "stay the same", i->second.c_str(), now);
				}
				Pass(s, "%s %s: '%s' -> '%s'", cmd, Text(s[1]), i->second.c_str(), now);
			}
			else
			{
				ThrowAt(s, "Unknown command '%s'", cmd);
			}
		}
	};
}

namespace Rococo::Gui::CmdLine
{
	IGRInputDriver* CreateInputDriver(IGRInputHost& host)
	{
		return new GRInputDriver(host);
	}

	IGRPanel* FindPanelBySelector(IGRSystem& gr, IGRPanel& root, cstr selector)
	{
		if (selector == nullptr || *selector == 0)
		{
			return nullptr;
		}

		IGRPanel* scope = &root;
		bool isFirst = true;

		cstr p = selector;
		while (*p != 0)
		{
			cstr segmentEnd = strchr(p, '/');
			if (!segmentEnd) segmentEnd = p + strlen(p);

			char segment[256];
			size_t len = (size_t)(segmentEnd - p);
			if (len == 0 || len >= sizeof(segment))
			{
				return nullptr;
			}

			memcpy(segment, p, len);
			segment[len] = 0;

			if (segment[0] == '#' && IsAllDigits(segment + 1))
			{
				auto* widget = gr.FindWidget(_atoi64(segment + 1));
				if (!widget)
				{
					return nullptr;
				}
				scope = &widget->Panel();
			}
			else
			{
				int n = 0;
				char* bracket = strrchr(segment, '[');
				if (bracket && segment[len - 1] == ']')
				{
					segment[len - 1] = 0;
					if (!IsAllDigits(bracket + 1))
					{
						return nullptr;
					}
					n = atoi(bracket + 1);
					*bracket = 0;
				}

				scope = FindNthByDesc(*scope, segment, isFirst, n);
				if (!scope)
				{
					return nullptr;
				}
			}

			isFirst = false;
			p = *segmentEnd == '/' ? segmentEnd + 1 : segmentEnd;
		}

		return scope;
	}

	bool TryGetDebugField(IGRPanel& panel, cstr key, StringBuilder& value)
	{
		if (Eq(key, "id"))
		{
			value << panel.Id();
			return true;
		}

		if (Eq(key, "desc"))
		{
			value << panel.Desc();
			return true;
		}

		if (Eq(key, "type"))
		{
			value << panel.Widget().GetImplementationTypeName();
			return true;
		}

		if (Eq(key, "rect"))
		{
			GuiRect r = panel.AbsRect();
			value.AppendFormat("%d %d %d %d", r.left, r.top, r.right, r.bottom);
			return true;
		}

		if (Eq(key, "collapsed"))
		{
			value << (panel.IsCollapsed() ? "1" : "0");
			return true;
		}

		if (Eq(key, "focused"))
		{
			value << (panel.HasFocus() ? "1" : "0");
			return true;
		}

		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(256);
		auto& sb = dsb->Builder();

		auto* debugger = Cast<IGRWidgetDebugger>(panel.Widget());
		if (debugger)
		{
			debugger->AppendToDebugger(sb);
			if (FindDebugRecord(*sb, key, value))
			{
				return true;
			}
		}

		sb.Clear();
		static_cast<IGRPanelSupervisor&>(panel).AppendDebugInfo(sb);
		return FindDebugRecord(*sb, key, value);
	}

	uint16 VirtualKeyFromName(cstr name)
	{
		if (name == nullptr || *name == 0)
		{
			return 0;
		}

		char fullName[32];
		if (!StartsWith(name, "VK_"))
		{
			SafeFormat(fullName, "VK_%s", name);
			name = fullName;
		}

		for (auto& k : s_VKeyNames)
		{
			if (EqI(k.name, name))
			{
				return k.code;
			}
		}

		return 0;
	}

	cstr VirtualKeyName(uint16 vkey)
	{
		for (auto& k : s_VKeyNames)
		{
			if (k.code == vkey)
			{
				return k.name;
			}
		}

		return nullptr;
	}

	void RunInputScript(IGRInputDriver& driver, IO::IInstallation& installation, cstr scriptPath)
	{
		auto& allocator = Memory::CheckedAllocator();

		Auto<ISParser> sParser = CreateSexParser_2_0(allocator);
		AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(4_kilobytes);
		installation.LoadResource(scriptPath, *buffer, 16_megabytes);

		Auto<ISourceCode> src = sParser->ProxySourceBuffer((cstr)buffer->GetData(), (int)buffer->Length(), { 1,1 }, scriptPath, nullptr);

		try
		{
			Auto<ISParserTree> tree = sParser->CreateTree(*src);

			cr_sex sRoot = tree->Root();

			driver.Host().Log().Line(ELogSection::Asserts, "Script %s: %d commands", scriptPath, sRoot.NumberOfElements());

			InputScriptRunner runner(driver);

			for (int i = 0; i < sRoot.NumberOfElements(); i++)
			{
				runner.Execute(sRoot[i]);
			}

			driver.Host().Log().Line(ELogSection::Asserts, "Script %s: complete", scriptPath);
		}
		catch (ParseException& ex)
		{
			Throw(0, "%s line %d pos %d: parse error. %s", scriptPath, ex.Start().y, ex.Start().x, ex.Message());
		}
	}
}