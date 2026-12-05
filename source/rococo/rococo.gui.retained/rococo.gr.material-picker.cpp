// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <rococo.ui.h>
#include <rococo.vkeys.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	// An edit box for a material name between two spinner arrows.
	// The names come from an enumerator, so the picker has no link to a renderer
	struct GRMaterialPicker : IGRWidgetMaterialPicker, IGRWidgetSupervisor, IGRWidgetLayout, IGRWidgetDebugger, IGREditValidator
	{
		// The height and the gap between the parts at a UI zoom level of 1. The picker is built with them scaled by the zoom level, which scales its font
		enum { ROW_HEIGHT = 24, TEXT_INDENT = 4, CHILD_PADDING = 2 };

		// Positions in the list: the placeholder comes before name 0, and an unknown name has no position
		enum { POSITION_UNKNOWN = -2, POSITION_PLACEHOLDER = -1 };

		IGRPanel& panel;
		IGRMaterialEnumerator* enumerator;
		IGRWidgetButton* previousButton = nullptr;
		IGRWidgetEditBox* editor = nullptr;
		IGRWidgetButton* nextButton = nullptr;
		IGRMaterialPickerEvents* eventHandler = nullptr;
		HString placeholder;
		int32 position = POSITION_UNKNOWN;

		GRMaterialPicker(IGRPanel& _panel, IGRMaterialEnumerator& _enumerator) : panel(_panel), enumerator(&_enumerator)
		{
			panel.SetLayoutDirection(ELayoutDirection::LeftToRight);
			panel.SetExpandToParentHorizontally();
			panel.SetConstantHeight(ScaleByUIZoom(panel, ROW_HEIGHT));
			panel.SetChildPadding(ScaleByUIZoom(panel, CHILD_PADDING));
		}

		virtual ~GRMaterialPicker()
		{
		}

		IGRWidgetButton& AddArrow(cstr title, cstr desc, GRFontId fontId)
		{
			auto& button = CreateButton(*this);
			button.SetEventPolicy(EGREventPolicy::NotifyAncestors);
			button.SetTitle(title);
			if (fontId != GRFontId::NONE)
			{
				button.SetFontId(fontId);
			}
			button.Panel().SetConstantWidth(ScaleByUIZoom(panel, ROW_HEIGHT)).SetExpandToParentVertically().SetDesc(desc);
			return button;
		}

		void PostConstruct(int32 capacity, GRFontId fontId)
		{
			previousButton = &AddArrow("<", "Previous", fontId);

			editor = &CreateEditBox(*this, nullptr, capacity, fontId);
			editor->Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc("Material");

			GRAlignmentFlags alignment;
			alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
			editor->SetAlignment(alignment, { ScaleByUIZoom(panel, TEXT_INDENT), 0 });

			nextButton = &AddArrow(">", "Next", fontId);

			editor->SetValidator(this);
		}

		bool HasPlaceholder() const
		{
			return placeholder.length() > 0;
		}

		int32 Lookup(cstr name) const
		{
			if (HasPlaceholder() && (*name == 0 || Eq(name, placeholder)))
			{
				return POSITION_PLACEHOLDER;
			}

			int32 count = enumerator->MaterialCount();
			for (int32 i = 0; i < count; i++)
			{
				cstr candidate = enumerator->MaterialName(i);
				if (candidate && Eq(candidate, name))
				{
					return i;
				}
			}

			return POSITION_UNKNOWN;
		}

		// The editor runs this whenever its text changes, so the position always matches the text
		bool IsTextValid(IGRWidgetEditBox& source, cstr text) override
		{
			UNUSED(source);
			position = Lookup(text);
			return position != POSITION_UNKNOWN;
		}

		void GetText(std::vector<char>& buffer) const
		{
			buffer.resize(editor->Capacity() + 1);
			editor->GetTextAndLength(buffer.data(), (int32)buffer.size());
		}

		void Notify(EGRValueChange change)
		{
			if (eventHandler)
			{
				std::vector<char> name;
				GetText(name);
				eventHandler->OnMaterialChanged(*this, name.data(), change);
			}
		}

		IGRWidgetMaterialPicker& SetEnumerator(IGRMaterialEnumerator& enumerator) override
		{
			this->enumerator = &enumerator;
			Refresh();
			return *this;
		}

		IGRWidgetMaterialPicker& SetPlaceholder(cstr placeholder) override
		{
			this->placeholder = placeholder ? placeholder : "";
			Refresh();
			return *this;
		}

		IGRWidgetMaterialPicker& SetEventHandler(IGRMaterialPickerEvents* eventHandler) override
		{
			this->eventHandler = eventHandler;
			return *this;
		}

		void SetMaterial(cstr name, bool notify) override
		{
			editor->SetText(name);

			if (notify)
			{
				Notify(EGRValueChange::Committed);
			}
		}

		int32 GetMaterial(char* buffer, int32 capacity) const override
		{
			return editor->GetTextAndLength(buffer, capacity);
		}

		void Advance(int32 delta) override
		{
			if (delta == 0)
			{
				return;
			}

			int32 count = enumerator->MaterialCount();
			int32 lowest = HasPlaceholder() ? (int32) POSITION_PLACEHOLDER : 0;
			int32 highest = count - 1;
			if (highest < lowest)
			{
				// Nothing to step through
				return;
			}

			int32 target;
			if (position == POSITION_UNKNOWN)
			{
				target = (delta > 0 && count > 0) ? 0 : lowest;
			}
			else
			{
				target = clamp(position + delta, lowest, highest);
				if (target == position)
				{
					return;
				}
			}

			cstr name = target == POSITION_PLACEHOLDER ? placeholder.c_str() : enumerator->MaterialName(target);
			editor->SetText(name ? name : "");
			Notify(EGRValueChange::Committed);
		}

		int32 SelectedIndex() const override
		{
			return position >= 0 ? position : -1;
		}

		bool IsValid() const override
		{
			return position != POSITION_UNKNOWN;
		}

		void Refresh() override
		{
			if (editor)
			{
				editor->Revalidate();
			}
		}

		IGRWidgetEditBox& Editor() override
		{
			return *editor;
		}

		IGRWidgetButton& PreviousButton() override
		{
			return *previousButton;
		}

		IGRWidgetButton& NextButton() override
		{
			return *nextButton;
		}

		void Commit()
		{
			std::vector<char> name;
			GetText(name);
			if (name[0] == 0 && HasPlaceholder())
			{
				// An empty name stands for the placeholder
				editor->SetText(placeholder);
			}

			Notify(EGRValueChange::Committed);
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

		void Render(IGRRenderContext& rc) override
		{
			UNUSED(rc);
		}

		EGREventRouting OnChildEvent(GRWidgetEvent& widgetEvent, IGRWidget& sourceWidget) override
		{
			if (widgetEvent.eventType == EGRWidgetEventType::BUTTON_CLICK)
			{
				if (previousButton && &sourceWidget == &previousButton->Widget())
				{
					Advance(-1);
					return EGREventRouting::Terminate;
				}

				if (nextButton && &sourceWidget == &nextButton->Widget())
				{
					Advance(1);
					return EGREventRouting::Terminate;
				}
			}

			if (widgetEvent.eventType == EGRWidgetEventType::EDITOR_UPDATED)
			{
				auto& update = static_cast<GRWidgetEvent_EditorUpdated&>(widgetEvent);
				if (update.editor == editor)
				{
					switch (update.editorEventType)
					{
					case EGREditorEventType::CharAppended:
					case EGREditorEventType::CharBackspaced:
					case EGREditorEventType::CharDeleted:
						Notify(EGRValueChange::Editing);
						break;
					case EGREditorEventType::LostFocus:
						Commit();
						break;
					default:
						break;
					}
					return EGREventRouting::Terminate;
				}
			}

			return EGREventRouting::NextHandler;
		}

		// PgUp and PgDn reach the picker when the editor, which does not use them, has the focus
		EGREventRouting OnKeyEvent(GRKeyEvent& keyEvent) override
		{
			if (keyEvent.osKeyEvent.IsUp())
			{
				return EGREventRouting::NextHandler;
			}

			switch (keyEvent.osKeyEvent.VKey)
			{
			case IO::VirtualKeys::VKCode_PGUP:
				Advance(-1);
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_PGDOWN:
				Advance(1);
				return EGREventRouting::Terminate;
			default:
				return EGREventRouting::NextHandler;
			}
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

			return QueryForParticularInterface<IGRWidgetMaterialPicker>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", idx " << SelectedIndex();
			sb << ", valid " << (IsValid() ? "1" : "0");
			sb << ", count " << enumerator->MaterialCount();
			sb << ", ph " << (HasPlaceholder() ? placeholder.c_str() : "-");
			sb << ", evh " << (eventHandler ? "1" : "0");
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRMaterialPicker";
		}
	};

	struct GRMaterialPickerFactory : IGRWidgetFactory
	{
		IGRMaterialEnumerator& enumerator;

		GRMaterialPickerFactory(IGRMaterialEnumerator& _enumerator) : enumerator(_enumerator)
		{
		}

		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new GRMaterialPicker(panel, enumerator);
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetMaterialPicker::InterfaceId()
	{
		return "IGRWidgetMaterialPicker";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetMaterialPicker& CreateMaterialPicker(IGRWidget& parent, IGRMaterialEnumerator& enumerator, int32 capacity, GRFontId fontId)
	{
		auto& gr = parent.Panel().Root().GR();

		GRANON::GRMaterialPickerFactory factory(enumerator);
		auto& picker = static_cast<GRANON::GRMaterialPicker&>(gr.AddWidget(parent.Panel(), factory));
		picker.PostConstruct(capacity, fontId);
		return picker;
	}
}
