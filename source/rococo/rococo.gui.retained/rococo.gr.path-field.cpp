// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	// An edit box for a path, followed by a browse button. Browsing goes to a wirable handler, so the field has no link to any file dialog or path editor
	struct GRPathField : IGRWidgetPathField, IGRWidgetSupervisor, IGRWidgetLayout, IGRWidgetDebugger
	{
		// The height, the text indent and the gap between the parts at a UI zoom level of 1. The field is built with them scaled by the zoom level, which scales its font
		enum { ROW_HEIGHT = 24, TEXT_INDENT = 4, CHILD_PADDING = 2 };

		IGRPanel& panel;
		IGRWidgetEditBox* editor = nullptr;
		IGRWidgetButton* browseButton = nullptr;
		IGRPathFieldEvents* eventHandler = nullptr;
		IGREditValidator* validator = nullptr;
		int32 browseCount = 0;

		GRPathField(IGRPanel& _panel) : panel(_panel)
		{
			panel.SetLayoutDirection(ELayoutDirection::LeftToRight);
			panel.SetExpandToParentHorizontally();
			panel.SetConstantHeight(ScaleByUIZoom(panel, ROW_HEIGHT));
			panel.SetChildPadding(ScaleByUIZoom(panel, CHILD_PADDING));
		}

		virtual ~GRPathField()
		{
		}

		void PostConstruct(int32 capacity, GRFontId fontId)
		{
			editor = &CreateEditBox(*this, nullptr, capacity, fontId);
			editor->Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc("Path");

			GRAlignmentFlags alignment;
			alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
			editor->SetAlignment(alignment, { ScaleByUIZoom(panel, TEXT_INDENT), 0 });

			browseButton = &CreateButton(*this);
			browseButton->SetEventPolicy(EGREventPolicy::NotifyAncestors);
			browseButton->SetTitle("...");
			if (fontId != GRFontId::NONE)
			{
				browseButton->SetFontId(fontId);
			}
			browseButton->Panel().SetConstantWidth(ScaleByUIZoom(panel, ROW_HEIGHT + 8)).SetExpandToParentVertically().SetDesc("Browse");
		}

		// The text of the editor, which the caller may keep only until the editor changes
		void GetText(std::vector<char>& buffer) const
		{
			buffer.resize(editor->Capacity() + 1);
			editor->GetTextAndLength(buffer.data(), (int32)buffer.size());
		}

		void Notify(EGRValueChange change)
		{
			if (eventHandler)
			{
				std::vector<char> path;
				GetText(path);
				eventHandler->OnPathChanged(*this, path.data(), change);
			}
		}

		void SetPath(cstr path, bool notify) override
		{
			editor->SetText(path);

			if (notify)
			{
				Notify(EGRValueChange::Committed);
			}
		}

		int32 GetPath(char* buffer, int32 capacity) const override
		{
			return editor->GetTextAndLength(buffer, capacity);
		}

		IGRWidgetPathField& SetEventHandler(IGRPathFieldEvents* eventHandler) override
		{
			this->eventHandler = eventHandler;
			return *this;
		}

		IGRWidgetPathField& SetValidator(IGREditValidator* validator) override
		{
			this->validator = validator;
			editor->SetValidator(validator);
			return *this;
		}

		bool IsValid() const override
		{
			return editor->IsValid();
		}

		void Revalidate() override
		{
			editor->Revalidate();
		}

		void Browse() override
		{
			browseCount++;
			if (eventHandler)
			{
				eventHandler->OnBrowse(*this);
			}
		}

		IGRWidgetEditBox& Editor() override
		{
			return *editor;
		}

		IGRWidgetButton& BrowseButton() override
		{
			return *browseButton;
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
			if (widgetEvent.eventType == EGRWidgetEventType::BUTTON_CLICK && browseButton && &sourceWidget == &browseButton->Widget())
			{
				Browse();
				return EGREventRouting::Terminate;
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
						Notify(EGRValueChange::Committed);
						break;
					default:
						break;
					}
					return EGREventRouting::Terminate;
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

			return QueryForParticularInterface<IGRWidgetPathField>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", valid " << (editor->IsValid() ? "1" : "0");
			sb << ", vld " << (validator ? "1" : "0");
			sb << ", evh " << (eventHandler ? "1" : "0");
			sb << ", browses " << browseCount;
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRPathField";
		}
	};

	struct GRPathFieldFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new GRPathField(panel);
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetPathField::InterfaceId()
	{
		return "IGRWidgetPathField";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetPathField& CreatePathField(IGRWidget& parent, int32 capacity, GRFontId fontId)
	{
		auto& gr = parent.Panel().Root().GR();

		GRANON::GRPathFieldFactory factory;
		auto& field = static_cast<GRANON::GRPathField&>(gr.AddWidget(parent.Panel(), factory));
		field.PostConstruct(capacity, fontId);
		return field;
	}
}
