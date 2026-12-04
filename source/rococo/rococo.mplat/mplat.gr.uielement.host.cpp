// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.mplat.h>
#include <rococo.gui.retained.h>
#include <rococo.ui.h>
#include <rococo.ui.element.h>
#include <rococo.maths.i32.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Gui;

namespace
{
	// Hands the rendering and the input of a GR foreign host to an IUIElement, converting GR events to the mplat events the element expects
	struct MPlatUIElementHost : IMPlatUIElementHost, IGRForeignContent
	{
		IMPlatGuiCustodianSupervisor& custodian;
		IGRWidgetForeignHost* host;
		IUIElement* element = nullptr;

		// The cursor position of the last event, for the movement deltas
		Vec2i lastCursorPos{ 0,0 };
		bool hasLastCursorPos = false;

		MPlatUIElementHost(IGRWidget& parent, IMPlatGuiCustodianSupervisor& _custodian) :
			custodian(_custodian),
			host(&CreateForeignHost(parent))
		{
			host->Panel().SetDesc("MPlat-UIElement-Host");
			host->SetContent(this);
		}

		virtual ~MPlatUIElementHost()
		{
			if (host)
			{
				host->SetContent(nullptr);
			}
		}

		IGRWidgetForeignHost* Host() override
		{
			return host;
		}

		void SetElement(IUIElement* newElement) override
		{
			element = newElement;
			hasLastCursorPos = false;
		}

		IUIElement* Element() override
		{
			return element;
		}

		void Free() override
		{
			delete this;
		}

		void OnForeignRender(IGRPanel& hostPanel, IGRRenderContext&) override
		{
			auto* rc = custodian.CurrentRenderContext();
			if (rc && element)
			{
				element->Render(*rc, hostPanel.AbsRect());
			}
		}

		MouseEvent ToMouseEvent(const GRCursorEvent& ce)
		{
			static_assert(sizeof(GRCursorClick) == sizeof(uint16));

			MouseEvent me;
			memset(&me, 0, sizeof me);

			uint16 buttonFlags;
			memcpy(&buttonFlags, &ce.click, sizeof buttonFlags);
			me.uButtons.data.buttonFlags = buttonFlags;
			me.uButtons.data.buttonData = (uint16)(int16)ce.wheelDelta;
			me.cursorPos = ce.position;

			// Prefer the raw deltas of the mouse event being routed, since the cursor may be pinned while hidden, as in mouse look
			const MouseEvent* source = custodian.CurrentMouseEvent();
			if (source)
			{
				me.dx = source->dx;
				me.dy = source->dy;
			}
			else
			{
				Vec2i delta = hasLastCursorPos ? ce.position - lastCursorPos : Vec2i{ 0, 0 };
				me.dx = delta.x;
				me.dy = delta.y;
			}

			me.contextFlags.isCtrlHeld = ce.context.isCtrlHeld ? 1 : 0;
			me.contextFlags.isShiftHeld = ce.context.isShiftHeld ? 1 : 0;
			me.contextFlags.isAltHeld = ce.context.isAltHeld ? 1 : 0;

			lastCursorPos = ce.position;
			hasLastCursorPos = true;
			return me;
		}

		// The same calls, in the same order, that a pane makes for its populated element
		EGREventRouting OnForeignCursorClick(IGRPanel&, GRCursorEvent& ce) override
		{
			if (!element)
			{
				return EGREventRouting::NextHandler;
			}

			MouseEvent me = ToMouseEvent(ce);
			element->OnRawMouseEvent(me);

			if (me.HasFlag(MouseEvent::LUp) || me.HasFlag(MouseEvent::LDown))
			{
				element->OnMouseLClick(me.cursorPos, me.HasFlag(MouseEvent::LDown));
			}
			else if (me.HasFlag(MouseEvent::RUp) || me.HasFlag(MouseEvent::RDown))
			{
				element->OnMouseRClick(me.cursorPos, me.HasFlag(MouseEvent::RDown));
			}
			else
			{
				int dz = ((int32)(int16)me.uButtons.data.buttonData) / 120;
				element->OnMouseMove(me.cursorPos, { me.dx, me.dy }, dz);
			}

			return EGREventRouting::Terminate;
		}

		EGREventRouting OnForeignCursorMove(IGRPanel&, GRCursorEvent& ce) override
		{
			if (!element)
			{
				return EGREventRouting::NextHandler;
			}

			MouseEvent me = ToMouseEvent(ce);
			element->OnRawMouseEvent(me);
			element->OnMouseMove(me.cursorPos, { me.dx, me.dy }, 0);
			return EGREventRouting::Terminate;
		}

		EGREventRouting OnForeignKeyEvent(IGRPanel&, GRKeyEvent& ke) override
		{
			if (!element)
			{
				return EGREventRouting::NextHandler;
			}

			KeyboardEventEx key;
			memset(&key, 0, sizeof key);
			static_cast<KeyboardEvent&>(key) = ke.osKeyEvent;
			key.isCtrlHeld = ke.context.isCtrlHeld ? 1 : 0;
			key.isShiftHeld = ke.context.isShiftHeld ? 1 : 0;
			key.isAltHeld = ke.context.isAltHeld ? 1 : 0;

			return element->OnKeyboardEvent(key) ? EGREventRouting::Terminate : EGREventRouting::NextHandler;
		}

		void OnForeignHostDestroyed(IGRPanel&) override
		{
			host = nullptr;
		}
	};
}

namespace Rococo::Gui
{
	IMPlatUIElementHost* CreateMPlatUIElementHost(IGRWidget& parent, IMPlatGuiCustodianSupervisor& custodian)
	{
		return new MPlatUIElementHost(parent, custodian);
	}
}
