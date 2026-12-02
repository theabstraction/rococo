// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <string>

using namespace Rococo;
using namespace Rococo::Gui;

namespace GRANON
{
	struct GRToolbar : IGRWidgetToolbar, IGRWidgetSupervisor, IGRWidgetDebugger
	{
		IGRPanel& panel;
		EGRAlignment childAlignment = EGRAlignment::Left;
		int32 interChildPadding = 4;
		int32 borderPadding = 1;

		GRToolbar(IGRPanel& owningPanel) : panel(owningPanel)
		{
		}

		virtual ~GRToolbar()
		{

		}

		void OnTick(float dt) override
		{
			UNUSED(dt);
		}

		void Free() override
		{
			delete this;
		}

		void LayoutWithLeftAlignment(const GuiRect& panelDimensions)
		{
			int x = 1;

			int32 index = 0;
			while (auto* child = panel.GetChild(index++))
			{
				child->Resize({ child->Span().x, Height(panelDimensions) - 2 });
				x += child->Span().x;
				child->SetParentOffset({ x, 1 });
				x += interChildPadding;
			}
		}

		void LayoutWithRightAlignment(const GuiRect& panelDimensions)
		{
			int32 nChildren = panel.EnumerateChildren(nullptr);
			if (nChildren == 0)
			{
				return;
			}

			int x = Width(panelDimensions) - 1;

			for (int32 i = nChildren - 1; i >= 0; i--)
			{
				auto* child = panel.GetChild(i);
				child->Resize({ child->Span().x, Height(panelDimensions) - 2 });
				x -= child->Span().x;
				child->SetParentOffset({ x, 1 });
				x -= interChildPadding;
			}
		}

		void Layout(const GuiRect& panelDimensions)
		{
			if (childAlignment == EGRAlignment::Left)
			{
				LayoutWithLeftAlignment(panelDimensions);
			}
			else
			{
				LayoutWithRightAlignment(panelDimensions);
			}
		}

		EGREventRouting OnCursorClick(GRCursorEvent& ce) override
		{
			UNUSED(ce);
			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnCursorMove(GRCursorEvent& ce) override
		{
			UNUSED(ce);
			return EGREventRouting::NextHandler;
		}

		void OnCursorEnter() override
		{

		}

		void OnCursorLeave() override
		{

		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		void Render(IGRRenderContext& g) override
		{
			auto rect = panel.AbsRect();

			bool isHovered = g.IsHovered(panel);
			GRWidgetRenderState rs(false, isHovered, false);

			RGBAb backColour = panel.GetColour(EGRSchemeColourSurface::CONTAINER_BACKGROUND, rs);
			g.DrawRect(rect, backColour);

			RGBAb edge1Colour = panel.GetColour(EGRSchemeColourSurface::CONTAINER_TOP_LEFT, rs);
			RGBAb edge2Colour = panel.GetColour(EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, rs);
			g.DrawRectEdge(rect, edge1Colour, edge2Colour);
		}

		Vec2i ResizeToFitChildren() override
		{
			return { 0,0 };
		}

		void SetChildAlignment(EGRAlignment alignment, int32 interChildPadding, int32 borderPadding) override
		{
			this->childAlignment = alignment;
			this->interChildPadding = interChildPadding;
			this->borderPadding = borderPadding;
		}

		EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&)
		{
			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent&) override
		{
			return EGREventRouting::NextHandler;
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (Gui::QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			return Gui::QueryForParticularInterface<IGRWidgetToolbar>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", ca " << (int32)childAlignment;
			sb << ", icp " << interChildPadding;
			sb << ", bp " << borderPadding;
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRToolbar";
		}
	};

	struct GRToolbarFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel)
		{
			return *new GRToolbar(panel);
		}
	} s_ToolbarFactory;
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetToolbar::InterfaceId()
	{
		return "IGRWidgetToolbar";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetToolbar& CreateToolbar(IGRWidget& parent)
	{
		auto& gr = parent.Panel().Root().GR();
		auto* tools = Cast<IGRWidgetToolbar>(gr.AddWidget(parent.Panel(), GRANON::s_ToolbarFactory));
		return* tools;
	}
}