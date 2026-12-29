// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <vector>
#include <rococo.ui.h>
#include <rococo.vkeys.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	// A drop-down combo box drawn to look like a Win32 combo box: a sunken field with the selected item, a raised arrow button on its right,
	// and a dropped list of the items under the field (or over it, when there is no room below). It is not a Win32 control.
	struct GRComboBox : IGRWidgetComboBox, IGRWidgetSupervisor, IGRWidgetLayout, IGRWidgetDebugger
	{
		struct Item
		{
			HString caption;
			int64 id = 0;
		};

		IGRPanel& panel;
		std::vector<Item> items;
		std::vector<IEventCallback<GRComboBoxEvent>*> subscribers;
		int32 selection = -1;
		GRFontId fontId = GRFontId::NONE;
		bool isOpen = false;
		int32 hoverIndex = -1;
		bool arrowPressed = false;
		GuiRect listRect{ 0, 0, 0, 0 }; // Absolute rect of the dropped list, from the last layout
		int32 itemHeight = 18;

		// Win32 colours of the classic combo box
		const RGBAb fieldColour = RGBAb(255, 255, 255, 255);
		const RGBAb textColour = RGBAb(0, 0, 0, 255);
		const RGBAb shadowColour = RGBAb(128, 128, 128, 255);
		const RGBAb darkShadowColour = RGBAb(64, 64, 64, 255);
		const RGBAb highlightColour = RGBAb(255, 255, 255, 255);
		const RGBAb faceColour = RGBAb(212, 208, 200, 255);
		const RGBAb arrowColour = RGBAb(0, 0, 0, 255);
		const RGBAb selectionColour = RGBAb(10, 36, 106, 255);
		const RGBAb selectionTextColour = RGBAb(255, 255, 255, 255);

		GRComboBox(IGRPanel& owningPanel) : panel(owningPanel)
		{
			panel.SetLayoutDirection(ELayoutDirection::None);
		}

		virtual ~GRComboBox()
		{
		}

		void OnTick(float dt) override
		{
			UNUSED(dt);
			if (isOpen && panel.IsCollapsedOrAncestorCollasped())
			{
				CloseList();
			}
		}

		void Free() override
		{
			delete this;
		}

		void AddItem(cstr caption, int64 id) override
		{
			Item item;
			item.caption = caption ? caption : "";
			item.id = id;
			items.push_back(item);
			if (selection < 0) selection = 0;
		}

		void ClearItems() override
		{
			CloseList();
			items.clear();
			selection = -1;
		}

		int32 ItemCount() const override
		{
			return (int32)items.size();
		}

		int64 ItemId(int32 index) const override
		{
			return index >= 0 && index < (int32)items.size() ? items[(size_t)index].id : 0;
		}

		int32 Selection() const override
		{
			return selection;
		}

		void SetSelection(int32 index) override
		{
			selection = (index >= 0 && index < (int32)items.size()) ? index : -1;
		}

		void SetFont(GRFontId id) override
		{
			fontId = id;
		}

		void Subscribe(IEventCallback<GRComboBoxEvent>& eventHandler) override
		{
			for (auto* s : subscribers)
			{
				if (s == &eventHandler) return;
			}
			subscribers.push_back(&eventHandler);
		}

		void Unsubscribe(IEventCallback<GRComboBoxEvent>& eventHandler) override
		{
			for (auto it = subscribers.begin(); it != subscribers.end(); ++it)
			{
				if (*it == &eventHandler)
				{
					subscribers.erase(it);
					return;
				}
			}
		}

		bool IsDropDownOpen() const override
		{
			return isOpen;
		}

		void CloseDropDown() override
		{
			CloseList();
		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void CloseList()
		{
			if (!isOpen) return;
			isOpen = false;
			hoverIndex = -1;
			arrowPressed = false;
			panel.SetRenderLast(false);
			if (panel.Root().CapturedPanelId() == panel.Id())
			{
				panel.Root().ReleaseCursor();
			}
		}

		void OpenList()
		{
			if (isOpen || items.empty()) return;
			isOpen = true;
			hoverIndex = selection;
			panel.SetRenderLast(true);
			panel.CaptureCursor();
		}

		void ChooseItem(int32 index)
		{
			CloseList();
			if (index < 0 || index >= (int32)items.size()) return;
			selection = index;

			GRComboBoxEvent ev;
			ev.combo = this;
			ev.index = index;
			ev.id = items[(size_t)index].id;
			for (auto* s : subscribers)
			{
				s->OnEvent(ev);
			}
		}

		int32 ArrowWidth(const GuiRect& rect) const
		{
			int32 h = Height(rect);
			return clamp(h - 2, 12, 18);
		}

		int32 ItemAt(Vec2i position) const
		{
			if (!isOpen || !IsPointInRect(position, listRect)) return -1;
			int32 index = (position.y - listRect.top - 1) / max(1, itemHeight);
			return index >= 0 && index < (int32)items.size() ? index : -1;
		}

		void LayoutBeforeFit() override
		{
		}

		void LayoutBeforeExpand() override
		{
		}

		void LayoutAfterExpand() override
		{
			if (!isOpen) return;

			Vec2i origin = TopLeft(panel.AbsRect());
			Vec2i span = panel.Span();
			itemHeight = max(16, span.y);
			int32 listHeight = itemHeight * (int32)items.size() + 2;
			Vec2i screenSpan = panel.Root().ScreenDimensions();

			bool opensUp = origin.y + span.y + listHeight > screenSpan.y && origin.y - listHeight >= 0;
			int32 top = opensUp ? origin.y - listHeight : origin.y + span.y;
			listRect = GuiRect{ origin.x, top, origin.x + span.x, top + listHeight };
		}

		EGREventRouting OnCursorClick(GRCursorEvent& ce) override
		{
			if (!isOpen)
			{
				if (ce.click.LeftButtonDown && IsPointInRect(ce.position, panel.AbsRect()))
				{
					OpenList();
					arrowPressed = true;
					return EGREventRouting::Terminate;
				}
				return EGREventRouting::NextHandler;
			}

			// Open: the cursor is captured, so every click comes here
			if (ce.click.LeftButtonDown)
			{
				int32 index = ItemAt(ce.position);
				if (index >= 0)
				{
					ChooseItem(index);
				}
				else
				{
					// A click on the field, the arrow or anywhere else closes the list without changing the selection
					CloseList();
				}
				return EGREventRouting::Terminate;
			}

			if (ce.click.LeftButtonUp)
			{
				arrowPressed = false;
			}
			return EGREventRouting::Terminate;
		}

		EGREventRouting OnCursorMove(GRCursorEvent& ce) override
		{
			if (isOpen)
			{
				hoverIndex = ItemAt(ce.position);
			}
			return EGREventRouting::NextHandler;
		}

		void OnCursorEnter() override
		{
		}

		void OnCursorLeave() override
		{
		}

		EGREventRouting OnChildEvent(GRWidgetEvent& we, IGRWidget& source) override
		{
			UNUSED(we);
			UNUSED(source);
			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent& ke) override
		{
			if (!isOpen) return EGREventRouting::NextHandler;

			if (ke.osKeyEvent.IsUp())
			{
				return EGREventRouting::Terminate;
			}

			switch (ke.osKeyEvent.VKey)
			{
			case IO::VirtualKeys::VKCode_ESCAPE:
				CloseList();
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_UP:
				if (hoverIndex > 0) hoverIndex--;
				else if (hoverIndex < 0) hoverIndex = selection;
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_DOWN:
				if (hoverIndex < 0) hoverIndex = selection;
				else if (hoverIndex + 1 < (int32)items.size()) hoverIndex++;
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_ENTER:
				if (hoverIndex >= 0) ChooseItem(hoverIndex);
				else CloseList();
				return EGREventRouting::Terminate;
			}
			return EGREventRouting::Terminate;
		}

		void DrawSunkenEdge(IGRRenderContext& g, const GuiRect& rect)
		{
			GuiRect outer = rect;
			g.DrawRectEdge(outer, darkShadowColour, highlightColour);
			GuiRect inner{ rect.left + 1, rect.top + 1, rect.right - 1, rect.bottom - 1 };
			if (inner.right > inner.left && inner.bottom > inner.top)
			{
				g.DrawRectEdge(inner, shadowColour, faceColour);
			}
		}

		void DrawRaisedEdge(IGRRenderContext& g, const GuiRect& rect, bool pressed)
		{
			if (pressed)
			{
				g.DrawRectEdge(rect, highlightColour, shadowColour);
			}
			else
			{
				g.DrawRectEdge(rect, shadowColour, highlightColour);
				GuiRect inner{ rect.left + 1, rect.top + 1, rect.right - 1, rect.bottom - 1 };
				if (inner.right > inner.left && inner.bottom > inner.top)
				{
					g.DrawRectEdge(inner, darkShadowColour, faceColour);
				}
			}
		}

		void DrawDownArrow(IGRRenderContext& g, const GuiRect& rect, bool pressed)
		{
			int32 cx = (rect.left + rect.right) / 2 + (pressed ? 1 : 0);
			int32 cy = (rect.top + rect.bottom) / 2 + (pressed ? 1 : 0);
			GRTriangle t;
			t.a = GRVertex{ Vec2i{ cx - 3, cy - 2 }, arrowColour };
			t.b = GRVertex{ Vec2i{ cx + 4, cy - 2 }, arrowColour };
			t.c = GRVertex{ Vec2i{ cx, cy + 2 }, arrowColour };
			g.DrawTriangles(&t, 1);
		}

		void DrawItemText(IGRRenderContext& g, const GuiRect& rect, cstr caption, RGBAb colour)
		{
			if (!caption || !*caption) return;
			GRAlignmentFlags alignment;
			alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
			g.DrawText(fontId, rect, alignment, Vec2i{ 4, 0 }, to_fstring(caption), colour);
		}

		void Render(IGRRenderContext& g) override
		{
			GuiRect rect = panel.AbsRect();
			if (rect.right <= rect.left || rect.bottom <= rect.top) return;

			// The field
			g.DrawRect(rect, fieldColour);
			DrawSunkenEdge(g, rect);

			int32 arrowWidth = ArrowWidth(rect);
			GuiRect arrowRect{ rect.right - arrowWidth - 2, rect.top + 2, rect.right - 2, rect.bottom - 2 };
			if (arrowRect.right > arrowRect.left && arrowRect.bottom > arrowRect.top)
			{
				g.DrawRect(arrowRect, faceColour);
				DrawRaisedEdge(g, arrowRect, isOpen || arrowPressed);
				DrawDownArrow(g, arrowRect, isOpen || arrowPressed);
			}

			if (selection >= 0 && selection < (int32)items.size())
			{
				GuiRect textRect{ rect.left + 2, rect.top + 1, arrowRect.left - 1, rect.bottom - 1 };
				DrawItemText(g, textRect, items[(size_t)selection].caption.c_str(), textColour);
			}

			// The dropped list, rendered last over the rows below
			if (isOpen && listRect.right > listRect.left && listRect.bottom > listRect.top)
			{
				g.DrawRect(listRect, fieldColour);
				g.DrawRectEdge(listRect, shadowColour, shadowColour);
				for (int32 i = 0; i < (int32)items.size(); i++)
				{
					GuiRect itemRect{ listRect.left + 1, listRect.top + 1 + i * itemHeight, listRect.right - 1, listRect.top + 1 + (i + 1) * itemHeight };
					bool isHover = i == hoverIndex;
					if (isHover)
					{
						g.DrawRect(itemRect, selectionColour);
					}
					DrawItemText(g, itemRect, items[(size_t)i].caption.c_str(), isHover ? selectionTextColour : textColour);
				}
			}
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (Gui::QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}
			if (Gui::QueryForParticularInterface<IGRWidgetLayout>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}
			return Gui::QueryForParticularInterface<IGRWidgetComboBox, GRComboBox>(this, ppOutputArg, interfaceId);
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", nitems " << (int32)items.size();
			sb << ", sel " << selection;
			sb << ", open " << (isOpen ? "1" : "0");
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRComboBox";
		}
	};

	struct GRComboBoxFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel)
		{
			AutoFree<GRComboBox> newCombo = new GRComboBox(panel);
			return *newCombo.Detach();
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetComboBox::InterfaceId()
	{
		return "IGRWidgetComboBox";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetComboBox& CreateComboBox(IGRWidget& parent)
	{
		auto& gr = parent.Panel().Root().GR();
		GRANON::GRComboBoxFactory factory;
		auto& widget = gr.AddWidget(parent.Panel(), factory);
		auto* combo = Cast<IGRWidgetComboBox>(widget);
		return *combo;
	}
}
