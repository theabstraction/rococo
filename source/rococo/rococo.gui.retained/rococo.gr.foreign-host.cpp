// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	// The buttons of a GRCursorClick that go down and up, as a mask
	enum : uint32
	{
		HELD_LEFT = 1,
		HELD_RIGHT = 2,
		HELD_MIDDLE = 4,
		HELD_X1 = 8,
		HELD_X2 = 16
	};

	struct GRForeignHost : IGRWidgetForeignHost, IGRWidgetSupervisor, IGRWidgetDebugger
	{
		IGRPanel& panel;
		IGRForeignContent* content = nullptr;

		// The buttons that went down in the host and are not yet up
		uint32 heldButtons = 0;

		GRForeignHost(IGRPanel& owningPanel) : panel(owningPanel)
		{
			panel.Add(EGRPanelFlags::AcceptsFocus);
		}

		virtual ~GRForeignHost()
		{
			if (content)
			{
				auto* oldContent = content;
				content = nullptr;
				oldContent->OnForeignHostDestroyed(panel);
			}
		}

		void OnTick(float dt) override
		{
			UNUSED(dt);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		void Free() override
		{
			delete this;
		}

		void SetContent(IGRForeignContent* newContent) override
		{
			content = newContent;
		}

		IGRForeignContent* Content() override
		{
			return content;
		}

		static bool IsVisibleAndContains(IGRPanel& p, Vec2i absPosition)
		{
			return !p.IsCollapsed() && IsPointInRect(absPosition, p.AbsRect());
		}

		bool IsInOwnArea(Vec2i absPosition) override
		{
			if (panel.IsCollapsed() || !IsPointInRect(absPosition, panel.AbsRect()))
			{
				return false;
			}

			for (int32 i = 0; auto* child = panel.GetChild(i); i++)
			{
				if (IsVisibleAndContains(*child, absPosition))
				{
					return false;
				}
			}

			auto* parent = panel.Parent();
			if (parent)
			{
				bool isAfterHost = false;
				for (int32 i = 0; auto* sibling = parent->GetChild(i); i++)
				{
					if (sibling == &panel)
					{
						isAfterHost = true;
					}
					else if (isAfterHost && IsVisibleAndContains(*sibling, absPosition))
					{
						return false;
					}
				}
			}

			return true;
		}

		bool HasCapture() const
		{
			return panel.Root().CapturedPanelId() == panel.Id();
		}

		static uint32 ButtonsDown(const GRCursorClick& click)
		{
			uint32 mask = 0;
			if (click.LeftButtonDown) mask |= HELD_LEFT;
			if (click.RightButtonDown) mask |= HELD_RIGHT;
			if (click.MidButtonDown) mask |= HELD_MIDDLE;
			if (click.xButton1Down) mask |= HELD_X1;
			if (click.xButton2Down) mask |= HELD_X2;
			return mask;
		}

		static uint32 ButtonsUp(const GRCursorClick& click)
		{
			uint32 mask = 0;
			if (click.LeftButtonUp) mask |= HELD_LEFT;
			if (click.RightButtonUp) mask |= HELD_RIGHT;
			if (click.MidButtonUp) mask |= HELD_MIDDLE;
			if (click.xButton1Up) mask |= HELD_X1;
			if (click.xButton2Up) mask |= HELD_X2;
			return mask;
		}

		EGREventRouting OnCursorClick(GRCursorEvent& ce) override
		{
			bool isCaptured = HasCapture();
			if (!isCaptured && !IsInOwnArea(ce.position))
			{
				return EGREventRouting::NextHandler;
			}

			uint32 down = ButtonsDown(ce.click);
			if (down != 0)
			{
				if (panel.Root().GR().GetFocusId() != panel.Id())
				{
					panel.Root().GR().SetFocus(panel.Id());
				}

				if (!isCaptured)
				{
					panel.CaptureCursor();
				}

				heldButtons |= down;
			}

			heldButtons &= ~ButtonsUp(ce.click);

			if (content)
			{
				content->OnForeignCursorClick(panel, ce);
			}

			// The content may have released the capture, or a button may have gone up that went down elsewhere
			if (heldButtons == 0 && HasCapture())
			{
				panel.Root().ReleaseCursor();
			}

			return EGREventRouting::Terminate;
		}

		EGREventRouting OnCursorMove(GRCursorEvent& ce) override
		{
			if (!HasCapture() && !IsInOwnArea(ce.position))
			{
				return EGREventRouting::NextHandler;
			}

			if (content)
			{
				return content->OnForeignCursorMove(panel, ce);
			}

			return EGREventRouting::NextHandler;
		}

		void OnCursorEnter() override
		{
		}

		void OnCursorLeave() override
		{
		}

		void Render(IGRRenderContext& g) override
		{
			if (content)
			{
				content->OnForeignRender(panel, g);
			}
			else
			{
				DrawPanelBackgroundEx(panel, g, EGRSchemeColourSurface::CONTAINER_BACKGROUND, EGRSchemeColourSurface::CONTAINER_TOP_LEFT, EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT);
			}
		}

		EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&) override
		{
			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent& ke) override
		{
			if (content)
			{
				return content->OnForeignKeyEvent(panel, ke);
			}

			return EGREventRouting::NextHandler;
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			return QueryForParticularInterface<IGRWidgetForeignHost>(this, ppOutputArg, interfaceId);
		}

		void AppendToDebugger(StringBuilder& sb) override
		{
			sb.AppendFormat(", content %d, held %u, captured %d", content ? 1 : 0, heldButtons, HasCapture() ? 1 : 0);
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRForeignHost";
		}
	};

	struct GRForeignHostFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel)
		{
			return *new GRForeignHost(panel);
		}
	} s_ForeignHostFactory;
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetForeignHost::InterfaceId()
	{
		return "IGRWidgetForeignHost";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetForeignHost& CreateForeignHost(IGRWidget& parent)
	{
		auto& gr = parent.Panel().Root().GR();
		auto& host = static_cast<GRANON::GRForeignHost&>(gr.AddWidget(parent.Panel(), GRANON::s_ForeignHostFactory));
		return host;
	}
}
