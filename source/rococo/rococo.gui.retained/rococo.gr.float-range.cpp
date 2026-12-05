// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	// Two number boxes for the lower and upper ends of a range. Both ends are clamped to the limits, and the lower end is never above the upper end
	struct GRFloatRange : IGRWidgetFloatRange, IGRWidgetSupervisor, IGRWidgetLayout, IGRWidgetDebugger, IGREditValidator
	{
		// The height and the gap between the boxes at a UI zoom level of 1. The range is built with them scaled by the zoom level, which scales its font
		enum { ROW_HEIGHT = 24, EDITOR_CAPACITY = 32, TEXT_INDENT = 4, CHILD_PADDING = 2 };

		IGRPanel& panel;
		IGRWidgetEditBox* lowerEditor = nullptr;
		IGRWidgetEditBox* upperEditor = nullptr;
		IGRFloatRangeEvents* eventHandler = nullptr;
		double minValue = 0;
		double maxValue = 1.0;
		double lower = 0;
		double upper = 1.0;
		int32 decimalPlaces = 3;

		GRFloatRange(IGRPanel& _panel) : panel(_panel)
		{
			panel.SetLayoutDirection(ELayoutDirection::LeftToRight);
			panel.SetExpandToParentHorizontally();
			panel.SetConstantHeight(ScaleByUIZoom(panel, ROW_HEIGHT));
			panel.SetChildPadding(ScaleByUIZoom(panel, CHILD_PADDING));
		}

		virtual ~GRFloatRange()
		{
		}

		IGRWidgetEditBox& AddEditor(cstr desc, GRFontId fontId)
		{
			auto& editor = CreateEditBox(*this, &GetF64Filter(), EDITOR_CAPACITY, fontId);
			editor.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc(desc);

			GRAlignmentFlags alignment;
			alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
			editor.SetAlignment(alignment, { ScaleByUIZoom(panel, TEXT_INDENT), 0 });
			return editor;
		}

		void PostConstruct(double minValue, double maxValue, GRFontId fontId)
		{
			lowerEditor = &AddEditor("Lower", fontId);
			upperEditor = &AddEditor("Upper", fontId);

			if (isfinite(minValue) && isfinite(maxValue))
			{
				if (minValue > maxValue)
				{
					double t = minValue;
					minValue = maxValue;
					maxValue = t;
				}

				this->minValue = minValue;
				this->maxValue = maxValue;
			}

			lower = this->minValue;
			upper = this->maxValue;
			UpdateEditors();

			lowerEditor->SetValidator(this);
			upperEditor->SetValidator(this);
		}

		// The whole text must be a finite number
		static bool TryParse(cstr text, double& value)
		{
			if (text == nullptr || *text == 0)
			{
				return false;
			}

			char* end = nullptr;
			value = strtod(text, &end);
			return end != nullptr && *end == 0 && end != text && isfinite(value);
		}

		void Format(char* buffer, size_t capacity, double value) const
		{
			// Fixed notation, as exponents would not survive the F64 filter
			SafeFormat(buffer, capacity, "%.*f", decimalPlaces, value);

			if (strchr(buffer, '.'))
			{
				char* p = buffer + strlen(buffer) - 1;
				while (*p == '0')
				{
					*p-- = 0;
				}

				if (*p == '.')
				{
					*p = 0;
				}
			}

			if (Eq(buffer, "-0"))
			{
				buffer[0] = '0';
				buffer[1] = 0;
			}
		}

		void SetEditorValue(IGRWidgetEditBox& editor, double value)
		{
			char text[64];
			Format(text, sizeof text, value);
			editor.SetText(text);
		}

		void UpdateEditors()
		{
			if (lowerEditor) SetEditorValue(*lowerEditor, lower);
			if (upperEditor) SetEditorValue(*upperEditor, upper);
		}

		bool TryGetEditorValue(IGRWidgetEditBox& editor, double& value) const
		{
			char text[EDITOR_CAPACITY + 1];
			editor.GetTextAndLength(text, sizeof text);
			return TryParse(text, value);
		}

		bool IsTextValid(IGRWidgetEditBox& editor, cstr text) override
		{
			double value;
			if (!TryParse(text, value))
			{
				return false;
			}

			if (&editor == lowerEditor)
			{
				return value >= minValue && value <= upper;
			}
			else
			{
				return value >= lower && value <= maxValue;
			}
		}

		// The value an editor would commit: its text clamped between the limit and the committed other end, or the committed value if the text is not a number
		double PendingLower() const
		{
			double value;
			return TryGetEditorValue(*lowerEditor, value) ? clamp(value, minValue, upper) : lower;
		}

		double PendingUpper() const
		{
			double value;
			return TryGetEditorValue(*upperEditor, value) ? clamp(value, lower, maxValue) : upper;
		}

		void Notify(double lowerValue, double upperValue, EGRValueChange change)
		{
			if (eventHandler)
			{
				eventHandler->OnRangeChanged(*this, lowerValue, upperValue, change);
			}
		}

		void Commit(IGRWidgetEditBox& editor)
		{
			if (&editor == lowerEditor)
			{
				lower = PendingLower();
				SetEditorValue(editor, lower);
			}
			else
			{
				upper = PendingUpper();
				SetEditorValue(editor, upper);
			}

			// The other end's validity depends on this end
			(&editor == lowerEditor ? upperEditor : lowerEditor)->Revalidate();

			Notify(lower, upper, EGRValueChange::Committed);
		}

		void SetLimits(double minValue, double maxValue) override
		{
			if (!isfinite(minValue) || !isfinite(maxValue))
			{
				return;
			}

			if (minValue > maxValue)
			{
				double t = minValue;
				minValue = maxValue;
				maxValue = t;
			}

			this->minValue = minValue;
			this->maxValue = maxValue;
			lower = clamp(lower, minValue, maxValue);
			upper = clamp(upper, minValue, maxValue);
			UpdateEditors();
			lowerEditor->Revalidate();
			upperEditor->Revalidate();
		}

		void SetRange(double lowerValue, double upperValue, bool notify) override
		{
			if (!isfinite(lowerValue) || !isfinite(upperValue))
			{
				return;
			}

			if (lowerValue > upperValue)
			{
				double t = lowerValue;
				lowerValue = upperValue;
				upperValue = t;
			}

			lower = clamp(lowerValue, minValue, maxValue);
			upper = clamp(upperValue, minValue, maxValue);
			UpdateEditors();
			lowerEditor->Revalidate();
			upperEditor->Revalidate();

			if (notify)
			{
				Notify(lower, upper, EGRValueChange::Committed);
			}
		}

		double Lower() const override
		{
			return lower;
		}

		double Upper() const override
		{
			return upper;
		}

		double MinValue() const override
		{
			return minValue;
		}

		double MaxValue() const override
		{
			return maxValue;
		}

		IGRWidgetFloatRange& SetDecimalPlaces(int32 decimalPlaces) override
		{
			this->decimalPlaces = clamp(decimalPlaces, 0, 9);
			UpdateEditors();
			return *this;
		}

		IGRWidgetFloatRange& SetEventHandler(IGRFloatRangeEvents* eventHandler) override
		{
			this->eventHandler = eventHandler;
			return *this;
		}

		IGRWidgetFloatRange& SetFont(GRFontId fontId) override
		{
			lowerEditor->SetFont(fontId);
			upperEditor->SetFont(fontId);
			return *this;
		}

		IGRWidgetEditBox& LowerEditor() override
		{
			return *lowerEditor;
		}

		IGRWidgetEditBox& UpperEditor() override
		{
			return *upperEditor;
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
			UNUSED(sourceWidget);

			if (widgetEvent.eventType == EGRWidgetEventType::EDITOR_UPDATED)
			{
				auto& update = static_cast<GRWidgetEvent_EditorUpdated&>(widgetEvent);
				if (update.editor == lowerEditor || update.editor == upperEditor)
				{
					switch (update.editorEventType)
					{
					case EGREditorEventType::CharAppended:
					case EGREditorEventType::CharBackspaced:
					case EGREditorEventType::CharDeleted:
						if (update.editor == lowerEditor)
						{
							Notify(PendingLower(), upper, EGRValueChange::Editing);
						}
						else
						{
							Notify(lower, PendingUpper(), EGRValueChange::Editing);
						}
						break;
					case EGREditorEventType::LostFocus:
						Commit(*update.editor);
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

			return QueryForParticularInterface<IGRWidgetFloatRange>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			char text[64];
			Format(text, sizeof text, lower);
			sb << ", lo " << text;
			Format(text, sizeof text, upper);
			sb << ", hi " << text;
			Format(text, sizeof text, minValue);
			sb << ", min " << text;
			Format(text, sizeof text, maxValue);
			sb << ", max " << text;
			sb << ", dp " << decimalPlaces;
			sb << ", evh " << (eventHandler ? "1" : "0");
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRFloatRange";
		}
	};

	struct GRFloatRangeFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new GRFloatRange(panel);
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetFloatRange::InterfaceId()
	{
		return "IGRWidgetFloatRange";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetFloatRange& CreateFloatRange(IGRWidget& parent, double minValue, double maxValue, GRFontId fontId)
	{
		auto& gr = parent.Panel().Root().GR();

		GRANON::GRFloatRangeFactory factory;
		auto& range = static_cast<GRANON::GRFloatRange&>(gr.AddWidget(parent.Panel(), factory));
		range.PostConstruct(minValue, maxValue, fontId);
		return range;
	}
}
