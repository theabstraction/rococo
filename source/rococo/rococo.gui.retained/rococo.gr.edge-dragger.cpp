// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>

// A strip that is dragged sideways to resize a panel next to it. See IGRWidgetEdgeDragger
namespace GRANON
{
	using namespace Rococo;
	using namespace Rococo::Gui;
	using namespace Rococo::Strings;

	struct GREdgeDragger : IGRWidgetEdgeDragger, IGRWidgetSupervisor, IGRWidgetDebugger
	{
		IGRPanel& panel;
		IGREdgeDraggerEvents* eventHandler = nullptr;

		// The x of the cursor when the button went down, and the last delta that was reported
		int32 dragStartX = 0;
		int32 lastDeltaX = 0;
		bool isDragging = false;

		GREdgeDragger(IGRPanel& _panel) : panel(_panel)
		{
		}

		virtual ~GREdgeDragger()
		{
		}

		void Notify(EGREdgeDragPhase phase, int32 deltaX)
		{
			lastDeltaX = deltaX;

			if (eventHandler)
			{
				eventHandler->OnEdgeDragged(*this, phase, deltaX);
			}
		}

		void EndDrag(int32 deltaX)
		{
			if (!isDragging)
			{
				return;
			}

			isDragging = false;

			if (panel.Root().CapturedPanelId() == panel.Id())
			{
				panel.Root().ReleaseCursor();
			}

			Notify(EGREdgeDragPhase::End, deltaX);
		}

		EGREventRouting OnCursorClick(GRCursorEvent& ce) override
		{
			if (ce.click.LeftButtonUp)
			{
				if (isDragging)
				{
					EndDrag(ce.position.x - dragStartX);
					return EGREventRouting::Terminate;
				}
			}
			else if (ce.click.LeftButtonDown)
			{
				if (isDragging)
				{
					// The button up was missed, so the drag that was in progress ends where it was
					EndDrag(lastDeltaX);
				}

				if (IsPointInRect(ce.position, panel.AbsRect()))
				{
					isDragging = true;
					dragStartX = ce.position.x;

					// The button up reaches the strip even when the cursor has left it, as it does with a fast drag
					panel.CaptureCursor();
					Notify(EGREdgeDragPhase::Begin, 0);
					return EGREventRouting::Terminate;
				}
			}

			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnCursorMove(GRCursorEvent& ce) override
		{
			if (isDragging && panel.Root().CapturedPanelId() != panel.Id())
			{
				// Something took the cursor from us, so the drag is over
				EndDrag(lastDeltaX);
			}

			if (isDragging)
			{
				int32 deltaX = ce.position.x - dragStartX;
				if (deltaX != lastDeltaX)
				{
					Notify(EGREdgeDragPhase::Move, deltaX);
				}
			}

			if (isDragging || IsPointInRect(ce.position, panel.AbsRect()))
			{
				// The splitter's icon, so that every dragger gives the same feedback
				ce.nextIcon = EGRCursorIcon::LeftAndRightDragger;
			}

			return EGREventRouting::NextHandler;
		}

		void Render(IGRRenderContext& g) override
		{
			GuiRect rect = panel.AbsRect();
			bool isHovered = isDragging || IsPointInRect(g.CursorHoverPoint(), rect);

			GRWidgetRenderState rs(isDragging, isHovered, false);

			RGBAb colour = panel.GetColour(EGRSchemeColourSurface::SPLITTER_BACKGROUND, rs, RGBAb(64, 64, 64, 255));
			g.DrawRect(rect, colour);

			RGBAb edgeColour = panel.GetColour(EGRSchemeColourSurface::SPLITTER_EDGE, rs, RGBAb(64, 64, 64, 255));
			g.DrawRectEdge(rect, edgeColour, edgeColour);
		}

		void OnTick(float dt) override
		{
			UNUSED(dt);
		}

		void Free() override
		{
			delete this;
		}

		EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&) override
		{
			return EGREventRouting::NextHandler;
		}

		void OnCursorEnter() override
		{
		}

		void OnCursorLeave() override
		{
		}

		EGREventRouting OnKeyEvent(GRKeyEvent&) override
		{
			return EGREventRouting::NextHandler;
		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		IGRWidgetEdgeDragger& SetEventHandler(IGREdgeDraggerEvents* newEventHandler) override
		{
			eventHandler = newEventHandler;
			return *this;
		}

		bool IsDragging() const override
		{
			return isDragging;
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (Gui::QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			return Gui::QueryForParticularInterface<IGRWidgetEdgeDragger>(this, ppOutputArg, interfaceId);
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", drag " << (isDragging ? "1" : "0");
			sb << ", sx " << dragStartX;
			sb << ", dx " << lastDeltaX;
		}

		cstr GetImplementationTypeName() const override
		{
			return "GREdgeDragger";
		}
	};

	struct GREdgeDraggerFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new GREdgeDragger(panel);
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetEdgeDragger::InterfaceId()
	{
		return "IGRWidgetEdgeDragger";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetEdgeDragger& CreateEdgeDragger(IGRWidget& parent)
	{
		auto& gr = parent.Panel().Root().GR();

		GRANON::GREdgeDraggerFactory factory;
		return *Cast<IGRWidgetEdgeDragger>(gr.AddWidget(parent.Panel(), factory));
	}
}
