// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <stdio.h>

using namespace Rococo;
using namespace Rococo::Gui;

namespace ANON
{
	enum { scrollbarWidth = 16 };

	struct GRViewportWidget : IGRWidgetViewport, IGRWidgetSupervisor, IGRScrollerEvents, IGRFocusNotifier, IGRWidgetLayout, IGRWidgetDebugger
	{
		IGRPanel& panel;
		IGRWidgetDivision* clipArea = nullptr; // Represents the rectangle to the left of the scroller
		IGRWidgetDivision* clientOffsetArea = nullptr; // Represents the scrolled data inside the clipArea
		IGRWidgetVerticalScrollerWithButtons* vscroller = nullptr;
		int clientOffsetAreaParentOffset = 0;

		GRViewportWidget(IGRPanel& owningPanel) : panel(owningPanel)
		{
			owningPanel.SetLayoutDirection(ELayoutDirection::None);
		}

		virtual ~GRViewportWidget()
		{

		}

		void OnTick(float dt) override
		{
			UNUSED(dt);
		}

		void PostConstruct()
		{
			clipArea = &CreateDivision(*this);
			clipArea->Panel().SetExpandToParentVertically();
			clipArea->Panel().SetExpandToParentHorizontally();
			clipArea->Panel().SetLayoutDirection(ELayoutDirection::None);
			clientOffsetArea = &CreateDivision(clipArea->Widget());
			clientOffsetArea->Panel().SetExpandToParentVertically();
			clientOffsetArea->Panel().SetExpandToParentHorizontally();
			clientOffsetArea->Panel().SetClippingPanel(&clipArea->Panel());
			vscroller = &CreateVerticalScrollerWithButtons(*this, *this);
			vscroller->Widget().Panel().SetExpandToParentVertically();
			vscroller->Widget().Panel().SetConstantWidth(scrollbarWidth);
		}

		void Free() override
		{
			delete this;
		}

		void LayoutBeforeFit() override
		{
		}

		void LayoutBeforeExpand() override
		{
			// The children have been fitted, so their heights already reflect sections expanded or collapsed this frame
			if (syncDomainToChildren)
			{
				auto& clientPanel = ClientArea().Panel();

				nextDomain = clientPanel.Padding().top;

				int nChildren = clientPanel.EnumerateChildren(nullptr);
				int visibleChildren = 0;

				for (int i = 0; i < nChildren; i++)
				{
					auto* child = clientPanel.GetChild(i);
					if (child->IsCollapsed()) continue;
					nextDomain += child->Span().y;
					visibleChildren++;
				}

				if (visibleChildren > 1)
				{
					nextDomain += (visibleChildren - 1) * clientPanel.ChildPadding();
				}

				nextDomain += clientPanel.Padding().bottom;
			}

			SetDomainHeight(nextDomain);
		}

		void LayoutAfterExpand() override
		{
			// Apply any domain height that a client-area control sent during this layout, such as the options list in its LayoutBeforeExpand, so the domain is current in the frame it was computed
			SetDomainHeight(nextDomain);

			auto span = panel.Span();

			int trueScrollBarWidth = scrollbarWidth;

			if (nextDomain <= panel.Span().y)
			{
				vscroller->Panel().SetCollapsed(true);
				trueScrollBarWidth = 0;
				ClientArea().Panel().SetRectStyle(notScrollableRectStyle);
				panel.SetRectStyle(notScrollableRectStyle);
			}
			else
			{
				vscroller->Panel().SetCollapsed(false);
				ClientArea().Panel().SetRectStyle(scrollableRectStyle);
				panel.SetRectStyle(scrollableRectStyle);
			}

			Vec2i roundedOffset = { 0,0 };

			Vec2i clipSpan{ span.x - trueScrollBarWidth, span.y };

			if (panel.RectStyle() != EGRRectStyle::SHARP)
			{
				roundedOffset = { panel.CornerRadius(), 0 };
				trueScrollBarWidth = 2 * roundedOffset.x;

				clipSpan.x -= trueScrollBarWidth;
			}

			auto& clipPanel = clipArea->Panel();
			clipPanel.SetConstantWidth(clipSpan.x);
			clipPanel.SetConstantHeight(clipSpan.y);
			clipPanel.SetParentOffset({roundedOffset.x,0});
			
			Vec2i clientOffsetSpan{ clipSpan.x, max(lastKnownDomainHeight, clipSpan.y) };

			// Collapsing content or enlarging the viewport reduces the scroll range. The scrollbar is hidden
			// when all the remaining content fits, so the offset must be corrected here
			const int maxOffset = max(0, lastKnownDomainHeight - clipSpan.y);
			if (clientOffsetAreaParentOffset < 0 || clientOffsetAreaParentOffset > maxOffset)
			{
				clientOffsetAreaParentOffset = clamp(clientOffsetAreaParentOffset, 0, maxOffset);
				vscroller->Scroller().SetSliderPosition(clientOffsetAreaParentOffset == 0 ? 0 : -1);
			}

			auto& coaPanel = clientOffsetArea->Panel();
			coaPanel.SetConstantWidth(clientOffsetSpan.x);
			coaPanel.SetConstantHeight(clientOffsetSpan.y);
			coaPanel.SetParentOffset({0, -clientOffsetAreaParentOffset });
			
			auto& vswp = vscroller->Widget().Panel();
			vswp.SetConstantWidth(trueScrollBarWidth);
			vswp.SetConstantHeight(clipSpan.y);

			vswp.SetCornerRadius(panel.CornerRadius());
			vswp.SetRectStyle(panel.RectStyle());

			int scrollerX = panel.Span().x - trueScrollBarWidth;
			vswp.SetParentOffset({ scrollerX, 1});
		}

		GRSliderSpec OnCalculateSliderRect(int32 scrollerSpan, IGRWidgetScroller&) override
		{
			GRSliderSpec spec;
			if (lastKnownDomainHeight <= 0 || scrollerSpan <= 4)
			{
				spec.sliderSpanInPixels = 0;
				return spec;
			}

			int32 visibleHeight = clipArea->Panel().Span().y > 0 ? clipArea->Panel().Span().y : panel.Span().y;
			double sliderSpanToScrollerSpan = scrollerSpan / (double)lastKnownDomainHeight;
			int32 maxSlider = max(1, scrollerSpan - 4);
			int32 minSlider = min(20, maxSlider);
			int32 rawSpan = (int32)(visibleHeight * sliderSpanToScrollerSpan);
			spec.sliderSpanInPixels = clamp(rawSpan, minSlider, maxSlider);
			return spec;
		}

		// Check the interface method IGRWidgetViewport::SetMovePageScale(...) for documentation on this variable
		double pageDeltaScale = 0.75;

		// Check the interface method IGRWidgetViewport::SetLineDeltaPixels(...) for documentation on this variable
		int lineDeltaPixels = 10;

		void SetLineDeltaPixels(int lineDeltaPixels) override
		{
			this->lineDeltaPixels = clamp(lineDeltaPixels, 1, 1000'000);
		}

		int GetOffset() const override
		{
			return clientOffsetAreaParentOffset;
		}

		void SetOffset(int offset, bool fromStart) override
		{
			int span = lastKnownDomainHeight - Height(clipArea->Panel().AbsRect());

			if (span < 0)
			{
				clientOffsetAreaParentOffset = 0;
				return;
			}

			if (offset < 0)
			{
				clientOffsetAreaParentOffset = max(0, span);
				return;
			}

			if (fromStart)
			{
				clientOffsetAreaParentOffset = offset;
			}
			else
			{
				clientOffsetAreaParentOffset = span - offset;
			}

			clientOffsetAreaParentOffset = clamp(clientOffsetAreaParentOffset, 0, span);
		}

		EGRRectStyle notScrollableRectStyle = EGRRectStyle::SHARP;

		void SetClientAreaRectStyleWhenNotScrollable(EGRRectStyle style) override
		{
			notScrollableRectStyle = style;
		}

		EGRRectStyle scrollableRectStyle = EGRRectStyle::SHARP;

		void SetClientAreaRectStyleWhenScrollable(EGRRectStyle style) override
		{
			scrollableRectStyle = style;
		}

		bool syncDomainToChildren = false;

		void SyncDomainToChildren()
		{
			syncDomainToChildren = true;
		}

		void SetMovePageScale(double scaleFactor) override
		{
			pageDeltaScale = clamp(scaleFactor, 0.0, 2.0);
		}

		void ScrollDeltaPixels(int deltaPixels, IGRWidgetScroller& scroller)
		{
			// panel.Root().GR().SetFocus(-1);

			int clipAreaHeight = clipArea->Panel().Span().y;

			GRScrollerMetrics m = scroller.GetMetrics();
			if (m.PixelRange > 0 && lastKnownDomainHeight > clipAreaHeight)
			{
				double scale = m.PixelRange / (double)(lastKnownDomainHeight - clipAreaHeight);
				int32 newOffset = deltaPixels + clientOffsetAreaParentOffset;

				if (lineDeltaPixels > 0 && lineDeltaPixels < deltaPixels)
				{
					newOffset = (newOffset / lineDeltaPixels) * lineDeltaPixels;
				}

				clientOffsetAreaParentOffset = clamp(newOffset, 0, lastKnownDomainHeight - clipAreaHeight);

				int newPosition = (int)(clientOffsetAreaParentOffset * scale);
				newPosition = clamp(newPosition, 0, m.PixelRange);

				scroller.SetSliderPosition(newPosition);
			}
		}

		void OnScrollLines(int delta, IGRWidgetScroller& scroller)
		{
			if (lineDeltaPixels <= 0) return;
			int32 deltaPixels = delta * lineDeltaPixels;
			ScrollDeltaPixels(deltaPixels, scroller);
		}

		void OnScrollPages(int delta, IGRWidgetScroller& scroller) override
		{
			int clipAreaHeight = clipArea->Panel().Span().y;
			int deltaPixels = (int)(pageDeltaScale * delta * clipAreaHeight);
			ScrollDeltaPixels(deltaPixels, scroller);
		}

		void AdjustClientOffsetAreaAccordingToNewPosition(int newPosition, const GRScrollerMetrics m)
		{
			int clipAreaHeight = clipArea->Panel().Span().y;

			if (m.PixelRange == 0)
			{
				clientOffsetAreaParentOffset = 0;
			}
			else if (m.PixelRange > 0 && lastKnownDomainHeight > clipAreaHeight)
			{
				double cursor = clamp(newPosition / (double)(m.PixelRange), 0.0, 1.0);
				clientOffsetAreaParentOffset = (int)(cursor * (lastKnownDomainHeight - clipAreaHeight));
			}
		}

		void OnScrollerNewPositionCalculated(int32 newPosition, IGRWidgetScroller& scroller) override
		{
			GRScrollerMetrics m = scroller.GetMetrics();
			AdjustClientOffsetAreaAccordingToNewPosition(newPosition, m);
		}

		EGREventRouting OnCursorClick(GRCursorEvent& ce) override
		{
			if (ce.wheelDelta != 0)
			{
				return vscroller->Scroller().Widget().Supervisor().OnCursorClick(ce);
			}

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

		void ScrollIntoView(const GuiRect& rect)
		{
			auto clipRect = clipArea->Panel().AbsRect();

			int32 dOffset = 0;
			if (rect.top < clipArea->Panel().AbsRect().top)
			{
				dOffset = rect.top - clipArea->Panel().AbsRect().top;
			}
			else if (rect.top >= clipArea->Panel().AbsRect().bottom)
			{
				if (Height(rect) < Height(clipRect))
				{
					dOffset = rect.bottom - clipArea->Panel().AbsRect().bottom;
				}
				else
				{
					dOffset = rect.top - clipArea->Panel().AbsRect().bottom;
				}
			}
			else if (rect.bottom > clipArea->Panel().AbsRect().bottom)
			{
				if (Height(rect) < Height(clipRect))
				{
					dOffset = rect.bottom - clipArea->Panel().AbsRect().bottom;
				}
			}
			else
			{
				return;
			}

			clientOffsetAreaParentOffset = - clientOffsetArea->Panel().ParentOffset().y + dOffset;

			GRScrollerMetrics m = vscroller->Scroller().GetMetrics();
			if (m.PixelRange > 0 && lastKnownDomainHeight > m.SliderZoneSpan)
			{
				double sliderPixelOffset = (double) (m.PixelRange * clientOffsetAreaParentOffset) / (double) (lastKnownDomainHeight - Span(clipArea->Panel().AbsRect()).y);
				vscroller->Scroller().SetSliderPosition(clamp((int32)sliderPixelOffset, 0, m.PixelRange));
			}
		}

		void PropagateFocusChangesToParent(bool value) override
		{
			propagateFocusChangesToParent = value;
		}

		bool propagateFocusChangesToParent = true;

		EFlowLogic OnDeepChildFocusSet(int64 panelId) override
		{
			auto* w = panel.Root().GR().FindWidget(panelId);
			if (!w)
			{
				return EFlowLogic::BREAK;
			}

			if (IsCandidateDescendantOfParent(clientOffsetArea->Panel(), w->Panel()))
			{
				auto rect = w->Panel().AbsRect();
				ScrollIntoView(rect);
			}

			return propagateFocusChangesToParent ? EFlowLogic::CONTINUE : EFlowLogic::BREAK;
		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		IGRWidgetDivision& ClientArea() override
		{
			return *clientOffsetArea;
		}

		IGRWidgetVerticalScrollerWithButtons& VScroller() override
		{
			return *vscroller;
		}

		Vec2i lastSpan{ 0,0 };

		void Render(IGRRenderContext& g) override
		{
			Vec2i newSpan = Span(panel.AbsRect());
			if (newSpan != lastSpan)
			{
				lastSpan = newSpan;
				clientOffsetAreaParentOffset = 0;
			}

			DrawPanelBackgroundEx(panel, g, EGRSchemeColourSurface::BACKGROUND, EGRSchemeColourSurface::CONTAINER_TOP_LEFT, EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT);
		}

		int nextDomain = 0;

		EGREventRouting OnChildEvent(GRWidgetEvent& ev, IGRWidget&) override
		{
			switch (ev.eventType)
			{
			case EGRWidgetEventType::UPDATED_CLIENTAREA_HEIGHT:
				nextDomain = (int) ev.iMetaData;
				return EGREventRouting::Terminate;
			}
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

			if (ppOutputArg) *ppOutputArg = nullptr;
			if (!interfaceId || *interfaceId == 0) return EGRQueryInterfaceResult::INVALID_ID;

			auto result = Gui::QueryForParticularInterface<IGRWidgetLayout>(this, ppOutputArg, interfaceId);
			if (result == EGRQueryInterfaceResult::SUCCESS)
			{
				return result;
			}

			if (DoInterfaceNamesMatch(interfaceId, IGRWidgetViewport::InterfaceId()))
			{
				if (ppOutputArg)
				{
					*ppOutputArg = static_cast<IGRWidgetViewport*>(this);
				}

				return EGRQueryInterfaceResult::SUCCESS;
			}
			else if (DoInterfaceNamesMatch(interfaceId, IGRFocusNotifier::InterfaceId()))
			{
				if (ppOutputArg)
				{
					*ppOutputArg = static_cast<IGRFocusNotifier*>(this);
				}

				return EGRQueryInterfaceResult::SUCCESS;
			}

			return EGRQueryInterfaceResult::NOT_IMPLEMENTED;
		}

		int lastKnownDomainHeight = 0;

		void SetDomainHeight(int32 heightInPixels) override
		{
			if (lastKnownDomainHeight != heightInPixels)
			{
				nextDomain = heightInPixels;
				lastKnownDomainHeight = heightInPixels;
				clientOffsetArea->Panel().SetConstantHeight(max(1, heightInPixels));
			}
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", cop " << clientOffsetAreaParentOffset;
			sb.AppendFormat(", pds %.2f", pageDeltaScale);
			sb << ", ldp " << lineDeltaPixels;
			sb << ", nrs " << (int32)notScrollableRectStyle;
			sb << ", srs " << (int32)scrollableRectStyle;
			sb << ", sdc " << (syncDomainToChildren ? "1" : "0");
			sb << ", pfp " << (propagateFocusChangesToParent ? "1" : "0");
			sb << ", nd " << nextDomain;
			sb << ", lkd " << lastKnownDomainHeight;
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRViewportWidget";
		}
	};

	struct : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel)
		{
			auto* instance = new GRViewportWidget(panel);
			instance->PostConstruct();
			return *instance;
		}
	} s_ViewportWidgetFactory;
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetViewport::InterfaceId()
	{
		return "IGRViewportWidget";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetViewport& CreateViewportWidget(IGRWidget& parent)
	{
		auto& gr = parent.Panel().Root().GR();
		auto* scroller = Cast<IGRWidgetViewport>(gr.AddWidget(parent.Panel(), ANON::s_ViewportWidgetFactory));
		return *scroller;
	}
}