// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <stdlib.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	// A colour swatch followed by red, green, blue and alpha boxes
	struct GRColourPicker : IGRWidgetColourPicker, IGRWidgetSupervisor, IGRWidgetLayout, IGRWidgetDebugger, IGREditValidator
	{
		// The height and the gap between the parts at a UI zoom level of 1. The picker is built with them scaled by the zoom level, which scales its font
		enum { ROW_HEIGHT = 24, CHANNEL_CAPACITY = 4, TEXT_INDENT = 4, CHILD_PADDING = 2 };

		IGRPanel& panel;
		IGRWidgetButton* swatch = nullptr;
		IGRWidgetEditBox* channels[4] = { nullptr, nullptr, nullptr, nullptr };
		IGRColourDialog* dialog = nullptr;
		IGRColourPickerEvents* eventHandler = nullptr;
		RGBAb colour{ 0, 0, 0, 255 };

		// A compact picker is only as wide as its parts need. The width of a channel box is cached with the font and zoom level it was measured at, as measuring is not free
		bool isCompact = false;
		GRFontId channelFontId = GRFontId::NONE;
		float measuredZoom = 0;
		GRFontId measuredFontId = GRFontId::NONE;
		int32 compactChannelWidth = 0;

		GRColourPicker(IGRPanel& _panel) : panel(_panel)
		{
			panel.SetLayoutDirection(ELayoutDirection::LeftToRight);
			panel.SetExpandToParentHorizontally();
			panel.SetConstantHeight(ScaleByUIZoom(panel, ROW_HEIGHT));
			panel.SetChildPadding(ScaleByUIZoom(panel, CHILD_PADDING));
		}

		virtual ~GRColourPicker()
		{
		}

		void PostConstruct(GRFontId fontId)
		{
			channelFontId = fontId;
			swatch = &CreateButton(*this);
			swatch->SetEventPolicy(EGREventPolicy::NotifyAncestors);
			swatch->Panel().SetConstantWidth(ScaleByUIZoom(panel, ROW_HEIGHT)).SetExpandToParentVertically().SetDesc("Swatch");

			// The swatch is drawn by the picker, beneath the button, so the button face is transparent and only its edges show
			MakeTransparent(swatch->Panel(), EGRSchemeColourSurface::BUTTON);
			MakeTransparent(swatch->Panel(), EGRSchemeColourSurface::BUTTON_IMAGE_FOG);

			// The tints of the channel boxes
			static const RGBAb tints[4] = { RGBAb(255, 0, 0, 255), RGBAb(0, 255, 0, 255), RGBAb(0, 0, 255, 255), RGBAb(128, 128, 128, 255) };
			static const cstr descs[4] = { "Red", "Green", "Blue", "Alpha" };

			GRAlignmentFlags alignment;
			alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);

			for (int i = 0; i < 4; i++)
			{
				auto& editor = CreateEditBox(*this, &GetUnsignedFilter(), CHANNEL_CAPACITY, fontId);
				editor.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc(descs[i]);
				editor.SetAlignment(alignment, { ScaleByUIZoom(panel, TEXT_INDENT), 0 });
				SetUniformColourForAllRenderStates(editor.Panel(), EGRSchemeColourSurface::TEXT, tints[i]);
				SetUniformColourForAllRenderStates(editor.Panel(), EGRSchemeColourSurface::EDIT_TEXT, tints[i]);
				channels[i] = &editor;
			}

			UpdateEditors();

			for (auto* editor : channels)
			{
				editor->SetValidator(this);
			}
		}

		static uint8& Channel(RGBAb& c, int index)
		{
			switch (index)
			{
			case 0: return c.red;
			case 1: return c.green;
			case 2: return c.blue;
			default: return c.alpha;
			}
		}

		// Unsigned text, as the filter leaves it, from 0 to 255. Empty text is not a value
		static bool TryParseChannel(cstr text, int32& value)
		{
			if (text == nullptr || *text == 0)
			{
				return false;
			}

			value = atoi(text);
			return true;
		}

		bool IsTextValid(IGRWidgetEditBox& editor, cstr text) override
		{
			UNUSED(editor);
			int32 value;
			return TryParseChannel(text, value) && value >= 0 && value <= 255;
		}

		// The colour the channel boxes would commit: each value clamped to 0..255, and an empty box keeps its channel
		RGBAb ColourFromEditors() const
		{
			RGBAb result = colour;
			for (int i = 0; i < 4; i++)
			{
				char text[CHANNEL_CAPACITY + 1];
				channels[i]->GetTextAndLength(text, sizeof text);
				int32 value;
				if (TryParseChannel(text, value))
				{
					Channel(result, i) = (uint8)clamp(value, 0, 255);
				}
			}
			return result;
		}

		void UpdateEditors()
		{
			for (int i = 0; i < 4; i++)
			{
				if (channels[i])
				{
					char text[8];
					SafeFormat(text, "%u", (uint32)Channel(colour, i));
					channels[i]->SetText(text);
				}
			}
		}

		void Notify(RGBAb value, EGRValueChange change)
		{
			if (eventHandler)
			{
				eventHandler->OnColourChanged(*this, value, change);
			}
		}

		void Commit(int channelIndex)
		{
			char text[CHANNEL_CAPACITY + 1];
			channels[channelIndex]->GetTextAndLength(text, sizeof text);
			int32 value;
			if (TryParseChannel(text, value))
			{
				Channel(colour, channelIndex) = (uint8)clamp(value, 0, 255);
			}

			// Shows the clamped value, or restores the old one if the box was emptied
			SafeFormat(text, "%u", (uint32)Channel(colour, channelIndex));
			channels[channelIndex]->SetText(text);

			Notify(colour, EGRValueChange::Committed);
		}

		RGBAb Colour() const override
		{
			return colour;
		}

		void SetColour(RGBAb newColour, bool notify) override
		{
			colour = newColour;
			UpdateEditors();

			if (notify)
			{
				Notify(colour, EGRValueChange::Committed);
			}
		}

		IGRWidgetColourPicker& SetColourDialog(IGRColourDialog* dialog) override
		{
			this->dialog = dialog;
			return *this;
		}

		IGRWidgetColourPicker& SetEventHandler(IGRColourPickerEvents* eventHandler) override
		{
			this->eventHandler = eventHandler;
			return *this;
		}

		IGRWidgetColourPicker& SetFont(GRFontId fontId) override
		{
			channelFontId = fontId;
			for (auto* editor : channels)
			{
				editor->SetFont(fontId);
			}
			return *this;
		}

		IGRWidgetColourPicker& SetCompact(bool _isCompact) override
		{
			isCompact = _isCompact;

			if (!isCompact)
			{
				panel.SetExpandToParentHorizontally();
				for (auto* editor : channels)
				{
					editor->Panel().SetExpandToParentHorizontally();
				}
			}

			return *this;
		}

		bool IsCompact() const override
		{
			return isCompact;
		}

		int32 CompactWidth(int32 height) override
		{
			return height + 4 * CompactChannelWidth() + 4 * ScaleByUIZoom(panel, CHILD_PADDING);
		}

		// The width of a box that holds the largest channel value, 255, and its indent either side and room for the caret
		int32 CompactChannelWidth()
		{
			float zoom = panel.Root().Custodian().ZoomLevel();
			if (compactChannelWidth == 0 || zoom != measuredZoom || channelFontId != measuredFontId)
			{
				int32 digitsWidth = panel.Root().GR().Fonts().EvaluateMinimalSpan(channelFontId, to_fstring("255"), Vec2i{ 0, 0 }).x;
				compactChannelWidth = digitsWidth + 2 * ScaleByUIZoom(panel, TEXT_INDENT) + ScaleByUIZoom(panel, CHILD_PADDING);
				measuredZoom = zoom;
				measuredFontId = channelFontId;
			}

			return compactChannelWidth;
		}

		bool OpenColourDialog() override
		{
			if (!dialog)
			{
				return false;
			}

			RGBAb opaque = colour;
			opaque.alpha = 255;

			RGBAb chosen = opaque;
			if (!dialog->TryPickColour(*this, opaque, chosen))
			{
				return false;
			}

			// The dialog sets red, green and blue, and the alpha is kept
			colour = RGBAb(chosen.red, chosen.green, chosen.blue, colour.alpha);
			UpdateEditors();
			Notify(colour, EGRValueChange::Committed);
			return true;
		}

		IGRWidgetButton& Swatch() override
		{
			return *swatch;
		}

		IGRWidgetEditBox* ChannelEditor(int32 channel) override
		{
			return (channel >= 0 && channel < 4) ? channels[channel] : nullptr;
		}

		void OnTick(float dt) override
		{
			UNUSED(dt);
		}

		void Free() override
		{
			delete this;
		}

		void LayoutBeforeFit() override
		{
			// The swatch is square
			int height = panel.Span().y > 0 ? panel.Span().y : ScaleByUIZoom(panel, ROW_HEIGHT);
			swatch->Panel().SetConstantWidth(height);

			if (isCompact)
			{
				int32 channelWidth = CompactChannelWidth();
				for (auto* editor : channels)
				{
					editor->Panel().SetConstantWidth(channelWidth);
				}

				// The swatch, the four boxes and the four gaps between the five parts
				panel.SetConstantWidth(CompactWidth(height));
			}
		}

		void LayoutBeforeExpand() override
		{
		}

		void LayoutAfterExpand() override
		{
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

		// The swatch shows the colour as opaque in the top half, and with its alpha over a black and white ground in the bottom half
		void Render(IGRRenderContext& rc) override
		{
			GuiRect rect = swatch->Panel().AbsRect();
			rect.left += 3;
			rect.top += 3;
			rect.right -= 3;
			rect.bottom -= 3;
			if (rect.right <= rect.left || rect.bottom <= rect.top)
			{
				return;
			}

			int32 midY = (rect.top + rect.bottom) / 2;
			int32 midX = (rect.left + rect.right) / 2;

			RGBAb opaque = colour;
			opaque.alpha = 255;
			rc.DrawRect({ rect.left, rect.top, rect.right, midY }, opaque);
			rc.DrawRect({ rect.left, midY, midX, rect.bottom }, RGBAb(255, 255, 255, 255));
			rc.DrawRect({ midX, midY, rect.right, rect.bottom }, RGBAb(0, 0, 0, 255));
			rc.DrawRect({ rect.left, midY, rect.right, rect.bottom }, colour);
		}

		EGREventRouting OnChildEvent(GRWidgetEvent& widgetEvent, IGRWidget& sourceWidget) override
		{
			if (widgetEvent.eventType == EGRWidgetEventType::BUTTON_CLICK && swatch && &sourceWidget == &swatch->Widget())
			{
				OpenColourDialog();
				return EGREventRouting::Terminate;
			}

			if (widgetEvent.eventType == EGRWidgetEventType::EDITOR_UPDATED)
			{
				auto& update = static_cast<GRWidgetEvent_EditorUpdated&>(widgetEvent);
				for (int i = 0; i < 4; i++)
				{
					if (update.editor == channels[i])
					{
						switch (update.editorEventType)
						{
						case EGREditorEventType::CharAppended:
						case EGREditorEventType::CharBackspaced:
						case EGREditorEventType::CharDeleted:
							Notify(ColourFromEditors(), EGRValueChange::Editing);
							break;
						case EGREditorEventType::LostFocus:
							Commit(i);
							break;
						default:
							break;
						}
						return EGREventRouting::Terminate;
					}
				}
			}

			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent& keyEvent) override
		{
			UNUSED(keyEvent);
			return EGREventRouting::NextHandler;
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			if (QueryForParticularInterface<IGRWidgetLayout>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			return QueryForParticularInterface<IGRWidgetColourPicker>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", rgba " << (int32)colour.red << " " << (int32)colour.green << " " << (int32)colour.blue << " " << (int32)colour.alpha;
			sb << ", dlg " << (dialog ? "1" : "0");
			sb << ", evh " << (eventHandler ? "1" : "0");
			sb << ", compact " << (isCompact ? "1" : "0");
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRColourPicker";
		}
	};

	struct GRColourPickerFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new GRColourPicker(panel);
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetColourPicker::InterfaceId()
	{
		return "IGRWidgetColourPicker";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetColourPicker& CreateColourPicker(IGRWidget& parent, GRFontId fontId)
	{
		auto& gr = parent.Panel().Root().GR();

		GRANON::GRColourPickerFactory factory;
		auto& picker = static_cast<GRANON::GRColourPicker&>(gr.AddWidget(parent.Panel(), factory));
		picker.PostConstruct(fontId);
		return picker;
	}
}
