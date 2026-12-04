// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <vector>
#include <string.h>
#include <rococo.strings.h>

#include <rococo.os.h> // For clipboard functions
#include <rococo.ui.h>
#include <rococo.vkeys.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	struct GREditBox : IGRWidgetEditBox, IGREditorMicromanager, IGRWidgetSupervisor, IGRWidgetDebugger
	{
		IGRPanel& panel;
		std::vector<char> text;
		GRFontId fontId;
		GRAlignmentFlags alignment;
		Vec2i spacing{ 0,0 };
		int32 caretPos = 0;
		int32 updateLock = 0;
		IGREditFilter* filter;
		bool skipTab = false;
		IGREditValidator* validator = nullptr;
		bool isValid = true;
		bool isValidating = false;
		bool isOverwriting = false;
		int32 hexDigits = 0;

		struct UpdateLock
		{
			GREditBox* This;

			UpdateLock(GREditBox* _This) : This(_This)
			{
				This->updateLock++;
			}

			~UpdateLock()
			{
				This->updateLock--;
			}
		};

		GREditBox(IGRPanel& owningPanel, IGREditFilter* _filter, int32 capacity, GRFontId _fontId) : panel(owningPanel), fontId(_fontId), filter(_filter)
		{
			text.reserve(capacity);
			text.push_back(0);
			owningPanel.Add(EGRPanelFlags::AcceptsFocus);
		}

		virtual ~GREditBox()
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

		int32 CaretPos() const override
		{
			return caretPos;
		}

		// Runs the validator, if any, over the current text. A validator that edits the text does not recurse into itself
		void Validate()
		{
			if (isValidating)
			{
				return;
			}

			isValidating = true;
			isValid = validator ? validator->IsTextValid(*this, text.data()) : true;
			isValidating = false;
		}

		void OnUpdate(EGREditorEventType editorEventType)
		{
			if (updateLock > 0)
			{
				// Prevent recursion, but the text may have been changed by a handler (e.g. a write-back reformatting the value), so it is validated again
				Validate();
				return;
			}

			if (filter) filter->OnUpdate(*this, *this);

			Validate();

			UpdateLock lock(this);

			GRWidgetEvent_EditorUpdated we;
			we.eventType = EGRWidgetEventType::EDITOR_UPDATED;
			we.iMetaData = iMetaData;
			we.sMetaData = sMetaData.c_str();
			we.panelId = panel.Id();	
			we.editor = this;
			we.manager = this;
			we.caretPos = caretPos;
			we.editorEventType = editorEventType;
			we.clickPosition = { 0,0 };

			panel.RouteToParent(we);
		}

		bool preppingSelect = false;

		EGREventRouting OnCursorClick(GRCursorEvent& ce) override
		{
			if (ce.click.LeftButtonDown)
			{
				preppingSelect = true;
				return EGREventRouting::Terminate;
			}
			else if (ce.click.LeftButtonUp && preppingSelect)
			{
				preppingSelect = false;

				// Clicking an edit box that already has the focus keeps the focus, so the user can carry on typing
				if (panel.Root().GR().GetFocusId() != panel.Id())
				{
					panel.FocusAndNotifyAncestors();

					if (!isReadOnly)
					{
						OnUpdate(EGREditorEventType::ClickFocused);
					}
				}
				return EGREventRouting::Terminate;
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
			preppingSelect = false;
		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		// The text is UTF-8 and its length excludes the terminating nul
		int32 TextLength() const
		{
			return (int32)text.size() - 1;
		}

		// The caret is a byte offset into the UTF-8 text, always at a code point boundary, and the delta is a number of code points
		void AddToCaretPos(int32 delta) override
		{
			caretPos = MoveUTF8Offset(text.data(), TextLength(), caretPos, delta);
		}

		// A char is taken as the code point of the same value, so a byte of UTF-8 cannot be inserted on its own
		void AppendCharAtCaret(char c) override
		{
			AppendCodePointAtCaret((char32_t)(unsigned char)c);
		}

		void AppendCodePointAtCaret(char32_t codePoint) override
		{
			char utf8[4];
			int32 nBytes = EncodeUTF8(codePoint, utf8);

			caretPos = AlignUTF8Offset(text.data(), TextLength(), caretPos);

			// In overwrite mode the code point at the caret is replaced, whatever its encoded length. At the end of the text there is nothing to replace, so the code point is appended
			int32 replacedBytes = 0;
			if (isOverwriting && caretPos < TextLength())
			{
				replacedBytes = MoveUTF8Offset(text.data(), TextLength(), caretPos, 1) - caretPos;
			}

			// The whole code point goes in, or nothing does
			if (text.size() - (size_t)replacedBytes + (size_t)nBytes > text.capacity())
			{
				return;
			}

			auto i = text.begin();
			std::advance(i, caretPos);
			if (replacedBytes > 0)
			{
				i = text.erase(i, i + replacedBytes);
			}
			text.insert(i, utf8, utf8 + nBytes);

			caretPos += nBytes;

			OnUpdate(EGREditorEventType::CharAppended);
		}

		void BackspaceAtCaret() override
		{
			int32 end = AlignUTF8Offset(text.data(), TextLength(), caretPos);
			int32 start = MoveUTF8Offset(text.data(), TextLength(), end, -1);
			if (start < end)
			{
				auto i = text.begin();
				text.erase(i + start, i + end);

				caretPos = start;

				OnUpdate(EGREditorEventType::CharBackspaced);
			}
		}

		void DeleteAtCaret() override
		{
			int32 start = AlignUTF8Offset(text.data(), TextLength(), caretPos);
			int32 end = MoveUTF8Offset(text.data(), TextLength(), start, 1);
			if (start < end)
			{
				auto i = text.begin();
				text.erase(i + start, i + end);

				caretPos = start;

				OnUpdate(EGREditorEventType::CharDeleted);
			}
		}

		bool prepReturn = false;

		void Return() override
		{
			prepReturn = true;
		}

		// A key the focused edit box has seen go down and is waiting to confirm on the key up, so that a host that acts on key ups does not see it
		struct PendingEditorKey
		{
			uint16 vkey;
			bool hasActed;
		};

		std::vector<PendingEditorKey> pendingEditorKeys;

		void ClearPendingEditorKeys()
		{
			pendingEditorKeys.clear();
		}

		PendingEditorKey* FindPendingEditorKey(uint16 vkey)
		{
			for (auto& pending : pendingEditorKeys)
			{
				if (pending.vkey == vkey)
				{
					return &pending;
				}
			}

			return nullptr;
		}

		bool TakePendingEditorKey(uint16 vkey, bool& hasActed)
		{
			for (auto i = pendingEditorKeys.begin(); i != pendingEditorKeys.end(); ++i)
			{
				if (i->vkey == vkey)
				{
					hasActed = i->hasActed;
					pendingEditorKeys.erase(i);
					return true;
				}
			}

			return false;
		}

		// Backspace, delete, enter, the caret keys, insert, and copy or paste: the first key down is recorded and the edit waits for the key up that confirms it
		static bool IsDeferredEditorKey(const GRKeyEvent& keyEvent)
		{
			switch (keyEvent.osKeyEvent.VKey)
			{
			case IO::VirtualKeys::VKCode_BACKSPACE:
			case IO::VirtualKeys::VKCode_DELETE:
			case IO::VirtualKeys::VKCode_ENTER:
			case IO::VirtualKeys::VKCode_LEFT:
			case IO::VirtualKeys::VKCode_RIGHT:
			case IO::VirtualKeys::VKCode_HOME:
			case IO::VirtualKeys::VKCode_END:
				return true;
			case IO::VirtualKeys::VKCode_INSERT:
				return !keyEvent.context.isCtrlHeld && !keyEvent.context.isShiftHeld && !keyEvent.context.isAltHeld;
			case IO::VirtualKeys::VKCode_C:
			case IO::VirtualKeys::VKCode_V:
				return keyEvent.context.isCtrlHeld;
			default:
				return false;
			}
		}

		// Printable unicode is inserted when it goes down, as WM_CHAR-style text input does, so that typing is not delayed until the key comes up
		static bool IsPrintableCharacter(const GRKeyEvent& keyEvent)
		{
			int32 codePoint = keyEvent.osKeyEvent.unicode;
			bool isControl = codePoint < 32 || (codePoint >= 0x7F && codePoint <= 0x9F);
			bool isSurrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;
			return !isControl && !isSurrogate && codePoint <= 0x10FFFF;
		}

		EGREventRouting TranslateAndAct(GRKeyEvent& keyEvent)
		{
			return panel.Root().Custodian().TranslateToEditor(keyEvent, *this);
		}

		// Apply the edit of a deferred key, as if the key had gone down now. The event is a key up, so a down event is made from it
		void ConfirmDeferredEditorKey(GRKeyEvent& keyEvent)
		{
			KeyboardEvent downKey = keyEvent.osKeyEvent;
			downKey.Flags = (uint16)(downKey.Flags & ~0x0001);
			downKey.Message = 0x0100; // WM_KEYDOWN
			GRKeyEvent downEvent{ keyEvent.history, keyEvent.eventId, downKey, keyEvent.context };
			TranslateAndAct(downEvent);
		}

		void ConfirmReturnIfPrepared()
		{
			if (!prepReturn)
			{
				return;
			}

			prepReturn = false;
			MoveFocusToNextTargetOrNextSiblingOrAncestorThatAcceptsFocus(*this);

			if (!panel.HasFocus())
			{
				ClearPendingEditorKeys();
				OnUpdate(EGREditorEventType::LostFocus);
			}
		}

		void Render(IGRRenderContext& g) override
		{
			auto rect = panel.AbsRect();

			GRWidgetRenderState rs(false, g.IsHovered(panel), panel.Id() == panel.Root().GR().GetFocusId());

			RGBAb editorColour = panel.GetColour(isReadOnly ? EGRSchemeColourSurface::LABEL_BACKGROUND : EGRSchemeColourSurface::EDITOR, rs, RGBAb(0, 0, 0, 225));

			g.DrawRect(rect, editorColour);
			g.DrawRectEdge(rect, panel.GetColour(EGRSchemeColourSurface::CONTAINER_TOP_LEFT, rs, RGBAb(0, 0, 0, 225)), panel.GetColour(EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, rs, RGBAb(0, 0, 0, 225)));

			if (!rs.value.bitValues.focused || isReadOnly)
			{
				EGRSchemeColourSurface surface = isReadOnly ? EGRSchemeColourSurface::READ_ONLY_TEXT : EGRSchemeColourSurface::TEXT;
				RGBAb textColour = isValid ? panel.GetColour(surface, rs) : InvalidTextColour(rs);

				if (text.size() > 0)
				{
					g.DrawText(fontId, rect, alignment, spacing, { text.data(), (int32)text.size() - 1 }, textColour);
				}

				char hexView[24];
				if (TryFormatHexView(hexView, sizeof hexView))
				{
					// The hex view is drawn faintly at the right of the box, so it does not obscure left aligned text
					GRAlignmentFlags hexAlignment;
					hexAlignment.Add(EGRAlignment::Right).Add(EGRAlignment::VCentre);
					RGBAb hexColour = textColour;
					hexColour.alpha = (uint8)(hexColour.alpha / 2);
					g.DrawText(fontId, rect, hexAlignment, spacing, to_fstring(hexView), hexColour);
				}
			}
			else
			{
				RGBAb textColour = isValid ? panel.GetColour(EGRSchemeColourSurface::EDIT_TEXT, rs) : InvalidTextColour(rs);

				CaretSpec caret;
				caret.IsInserting = !isOverwriting;
				caret.CaretPos = caretPos;
				caret.BlinksPerSecond = 2;
				caret.CaretColour1 = textColour;
				caret.CaretColour2 = editorColour;

				int height = panel.Root().GR().Fonts().GetFontHeight(fontId);
				if (height > 20)
				{
					caret.LineThickness = 3;
				}

				if (text.size() > 0)
				{
					g.DrawEditableText(fontId, rect, alignment, spacing, { text.data(), (int32)text.size() - 1 }, textColour, caret);
				}
				else
				{
					g.DrawEditableText(fontId, rect, alignment, spacing, ""_fstring, textColour, caret);
				}
			}
		}

		EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&)
		{
			return EGREventRouting::NextHandler;
		}

		bool MoveFocusToNextTargetOrNextSiblingOrAncestorThatAcceptsFocus(IGRWidget& focusWidget)
		{
			auto* targetPanel = panel.Navigate(EGRNavigationDirection::Down);
			if (targetPanel && TrySetDeepFocus(*targetPanel))
			{
				return true;
			}

			auto* parent = focusWidget.Panel().Parent();
			if (!parent)
			{
				// No siblings
				return false;
			}

			int i = 0;
			for (;;)
			{
				auto* sibling = parent->GetChild(i);
				if (!sibling)
				{
					// Unexpected - we expect the parent to have at least 1 child - this widget
					break;
				}

				if (sibling == &focusWidget.Panel())
				{
					auto* nextSibling = parent->GetChild(i + 1);
					if (nextSibling)
					{
						if (TrySetDeepFocus(*nextSibling))
						{
							return true;
						}
					}
					else
					{
						break;
					}
				}
				i++;
			}

			for (auto* candidate = parent; candidate != nullptr; candidate = candidate->Parent())
			{
				if (candidate->HasFlag(EGRPanelFlags::AcceptsFocus))
				{
					candidate->FocusAndNotifyAncestors();
					return true;
				}
			}

			auto* frame = FindOwner(parent->Widget());

			// Last ditch attempt to preserve a focus
			auto* newFocus = TrySetDeepFocus(frame->Panel());

			return newFocus != nullptr;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent& keyEvent) override		
		{
			if (!panel.HasFocus())
			{
				ClearPendingEditorKeys();
			}

			uint16 vkey = (uint16) keyEvent.osKeyEvent.VKey;

			if (panel.HasFocus() && !isReadOnly)
			{
				if (keyEvent.osKeyEvent.IsUp())
				{
					bool hasActed = false;
					if (TakePendingEditorKey(vkey, hasActed))
					{
						if (!hasActed)
						{
							ConfirmDeferredEditorKey(keyEvent);
						}

						if (vkey == IO::VirtualKeys::VKCode_ENTER)
						{
							ConfirmReturnIfPrepared();
						}

						return EGREventRouting::Terminate;
					}
				}
				else
				{
					if (vkey == IO::VirtualKeys::VKCode_TAB && skipTab)
					{
						return EGREventRouting::NextHandler;
					}

					if (PendingEditorKey* pending = FindPendingEditorKey(vkey))
					{
						// The key is held and is repeating: each further key down performs the edit, as typematic key downs did before
						if (vkey == IO::VirtualKeys::VKCode_ENTER)
						{
							// Enter waits for the key up that confirms it. It is not repeated
							return EGREventRouting::Terminate;
						}

						EGREventRouting routing = TranslateAndAct(keyEvent);
						if (routing == EGREventRouting::Terminate)
						{
							pending->hasActed = true;
						}

						return routing;
					}

					if (IsPrintableCharacter(keyEvent))
					{
						EGREventRouting routing = TranslateAndAct(keyEvent);
						if (routing == EGREventRouting::Terminate)
						{
							pendingEditorKeys.push_back(PendingEditorKey{ vkey, true });
						}

						return routing;
					}

					if (IsDeferredEditorKey(keyEvent))
					{
						pendingEditorKeys.push_back(PendingEditorKey{ vkey, false });
						return EGREventRouting::Terminate;
					}
				}
			}

			if (panel.HasFocus())
			{
				if (keyEvent.osKeyEvent.IsUp())
				{
					switch (keyEvent.osKeyEvent.VKey)
					{
					case IO::VirtualKeys::VKCode_ENTER:
						if (prepReturn)
						{
							ConfirmReturnIfPrepared();
							return EGREventRouting::Terminate;
						}
					}
				}
				else
				{
					switch (keyEvent.osKeyEvent.VKey)
					{
					case IO::VirtualKeys::VKCode_TAB:
						if (skipTab)
						{
							return EGREventRouting::NextHandler;
						}
					}
				}
			}

			if (!isReadOnly)
			{
				return TranslateAndAct(keyEvent);
			}
			else
			{
				if (keyEvent.osKeyEvent.VKey == IO::VirtualKeys::VKCode_ENTER && !keyEvent.osKeyEvent.IsUp())
				{
					Return();
					return EGREventRouting::NextHandler;
				}
			}
			return EGREventRouting::NextHandler;
		}

		IGRWidgetEditBox& SetAlignment(GRAlignmentFlags alignment, Vec2i spacing) override
		{
			this->alignment = alignment;
			this->spacing = spacing;
			return *this;
		}

		IGRWidgetEditBox& SetFont(GRFontId fontId) override
		{
			this->fontId = fontId;
			return *this;
		}

		int64 iMetaData = 0;
		HString sMetaData;

		IGRWidgetEditBox& SetMetaData(const GRControlMetaData& metaData)
		{
			if (updateLock > 0)
			{
				RaiseError(panel, EGRErrorCode::RecursionLocked, __ROCOCO_FUNCTION__, "It is forbidden to set meta data of an edit box in the context of an update to the edit box");
				return *this;
			}

			iMetaData = metaData.intData;
			sMetaData = metaData.stringData ? metaData.stringData : "";
			return *this;
		}

		void SetText(cstr argText) override
		{
			if (argText == nullptr)
			{
				argText = "";
			}

			size_t len = strlen(argText);

			// Truncate to the capacity, less the nul, at a code point boundary, so a multibyte character is never split
			size_t maxLength = text.capacity() - 1;
			int32 newLength = (int32) min(len, maxLength);
			if ((size_t)newLength < len)
			{
				newLength = AlignUTF8Offset(argText, (int32) min(len, (size_t)0x7FFFFFFF), newLength);
			}

			text.resize((size_t)newLength + 1);
			memcpy(text.data(), argText, (size_t)newLength);
			text[(size_t)newLength] = 0;

			caretPos = newLength;

			OnUpdate(EGREditorEventType::SetText);
		}

		size_t Capacity() const override
		{
			return (int32) text.capacity();
		}

		bool isReadOnly = false;

		int32 GetTextAndLength(char* buffer, int32 capacity) const override
		{
			if (buffer != nullptr && capacity > 0)
			{
				SafeFormat(buffer, capacity, "%s", text.data());
			}

			return (int32) text.size();
		}

		bool IsEditing() const
		{
			return panel.HasFocus() && !isReadOnly;
		}

		IGRWidgetEditBox& SetReadOnly(bool isReadOnly) override
		{
			this->isReadOnly = isReadOnly;
			return *this;
		}

		RGBAb InvalidTextColour(const GRWidgetRenderState& rs) const
		{
			return panel.GetColour(EGRSchemeColourSurface::INVALID_TEXT, rs, RGBAb(255, 64, 64, 255));
		}

		IGRWidgetEditBox& SetValidator(IGREditValidator* validator) override
		{
			this->validator = validator;
			Validate();
			return *this;
		}

		void Revalidate() override
		{
			Validate();
		}

		bool IsValid() const override
		{
			return isValid;
		}

		IGRWidgetEditBox& SetOverwriting(bool isOverwriting) override
		{
			this->isOverwriting = isOverwriting;
			return *this;
		}

		bool IsOverwriting() const override
		{
			return isOverwriting;
		}

		void ToggleOverwrite() override
		{
			isOverwriting = !isOverwriting;
		}

		IGRWidgetEditBox& SetHexView(int32 hexDigits) override
		{
			this->hexDigits = clamp(hexDigits, 0, 16);
			return *this;
		}

		// Parses the text as a decimal integer, with an optional sign and thousand marks, and formats it in two's complement hex.
		// The hex is padded to hexDigits; values that need more digits show all 16. Returns false if the hex view is off, the box is being edited, or the text is not an integer that fits 64 bits
		bool TryFormatHexView(char* buffer, size_t capacity) const
		{
			if (hexDigits <= 0 || IsEditing())
			{
				return false;
			}

			const char* p = text.data();
			bool isNegative = false;
			if (*p == '-' || *p == '+')
			{
				isNegative = *p == '-';
				p++;
			}

			uint64 magnitude = 0;
			int nDigits = 0;
			for (; *p != 0; p++)
			{
				if (*p == ',')
				{
					continue;
				}

				if (*p < '0' || *p > '9')
				{
					return false;
				}

				uint64 digit = (uint64)(*p - '0');
				if (magnitude > (0xFFFF'FFFF'FFFF'FFFFULL - digit) / 10)
				{
					return false;
				}

				magnitude = magnitude * 10 + digit;
				nDigits++;
			}

			if (nDigits == 0)
			{
				return false;
			}

			// Signed 64-bit range: -2^63 .. 2^63 - 1
			if (isNegative ? magnitude > 0x8000'0000'0000'0000ULL : magnitude > 0x7FFF'FFFF'FFFF'FFFFULL)
			{
				return false;
			}

			uint64 bits = isNegative ? (~magnitude + 1) : magnitude;

			int digits = hexDigits;
			if (digits < 16)
			{
				uint64 mask = (1ULL << (4 * digits)) - 1;
				int64 asSigned = (int64)bits;
				int64 lowest = -(int64)(1ULL << (4 * digits - 1));
				bool fits = isNegative ? asSigned >= lowest : (bits & ~mask) == 0;
				if (fits)
				{
					bits &= mask;
				}
				else
				{
					digits = 16;
				}
			}

			SafeFormat(buffer, capacity, "0x%0*llX", digits, (unsigned long long) bits);
			return true;
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (Gui::QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			return Gui::QueryForParticularInterface<IGRWidgetEditBox>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget() override
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			int32 textLength = (int32)text.size();
			if (textLength > 0 && text.back() == 0)
			{
				textLength--;
			}
			sb << ", len " << textLength;
			sb << ", cap " << (int32)text.capacity();
			sb << ", car " << caretPos;
			sb << ", ro " << (isReadOnly ? "1" : "0");
			sb << ", tab " << (skipTab ? "1" : "0");
			sb << ", alig " << alignment.alignmentFlags;
			sb << ", sp " << spacing.x << " " << spacing.y;
			sb << ", fn " << (int32)fontId;
			sb << ", ovr " << (isOverwriting ? "1" : "0");
			sb << ", valid " << (isValid ? "1" : "0");
			sb << ", hex " << hexDigits;
			if (hexDigits > 0)
			{
				char hexView[24];
				sb << ", hexv " << (TryFormatHexView(hexView, sizeof hexView) ? hexView : "-");
			}
		}

		cstr GetImplementationTypeName() const override
		{
			return "GREditBox";
		}
	};

	struct GREditBoxFactory : IGRWidgetFactory
	{
		IGREditFilter* filter;
		int32 capacity;
		GRFontId fontId;

		GREditBoxFactory(IGREditFilter* _filter, int32 _capacity, GRFontId _fontId): filter(_filter), capacity(_capacity), fontId(_fontId)
		{

		}

		IGRWidget& CreateWidget(IGRPanel& panel)
		{
			return *new GREditBox(panel, filter, capacity, fontId);
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetEditBox::InterfaceId()
	{
		return "IGRWidgetEditBox";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetEditBox& CreateEditBox(IGRWidget& parent, IGREditFilter* filter, int32 capacity, GRFontId fontId)
	{
		if (capacity <= 2)
		{
			RaiseError(parent.Panel(), EGRErrorCode::InvalidArg, __ROCOCO_FUNCTION__, "Capacity should be > 2");
			capacity = (int32) EGRPaths::MAX_FULL_PATH_LENGTH;
		}

		if (capacity > 1024_megabytes)
		{
			RaiseError(parent.Panel(), EGRErrorCode::InvalidArg, __ROCOCO_FUNCTION__, "Capacity should be <= 1 gigabyte");
			capacity = (int32) 1024_megabytes;
		}

		GRANON::GREditBoxFactory factory(filter, capacity, fontId);

		auto& gr = parent.Panel().Root().GR();
		auto* editor = Cast<IGRWidgetEditBox>(gr.AddWidget(parent.Panel(), factory));
		return *editor;
	}

	ROCOCO_GUI_RETAINED_API IGREditFilter& GetF32Filter()
	{
		struct F32Filter : IGREditFilter
		{
			std::vector<char> scratchBuffer;

			F32Filter()
			{
				scratchBuffer.reserve(12);
			}

			void Free() override
			{

			}

			void OnUpdate(IGRWidgetEditBox& editor, IGREditorMicromanager& manager)
			{
				scratchBuffer.clear();

				char buffer[12];
				int32 len = editor.GetTextAndLength(buffer, sizeof(buffer));

				int32 originalLength = len;

				if (len >= 12)
				{
					len = 11;
					buffer[11] = 0;
				}

				int32 caretPos = manager.CaretPos();

				bool hasPoint = false;

				if (len > 0)
				{
					switch (buffer[0])
					{
					case '-':
					case '+':
					case '0':
					case '1':
					case '2':
					case '3':
					case '4':
					case '5':
					case '6':
					case '7':
					case '8':
					case '9':
						scratchBuffer.push_back(buffer[0]);
						break;
					case '.':
						hasPoint = true;
						scratchBuffer.push_back('.');
						break;
					}
				}

				for (int32 i = 1; i < len; ++i)
				{
					char c = buffer[i];
					if (c >= '0' && c <= '9')
					{
						scratchBuffer.push_back(buffer[i]);
					}
					else if (!hasPoint && c == '.')
					{
						scratchBuffer.push_back('.');
						hasPoint = true;
					}
				}

				scratchBuffer.push_back(0);

				int32 newLength = (int32)scratchBuffer.size();

				int32 lengthDelta = originalLength - newLength;

				if (lengthDelta != 0)
				{
					// This sets the caret pos to the null char
					editor.SetText(scratchBuffer.data());

					// Now the caret position is set to zero
					manager.AddToCaretPos(-10000);

					manager.AddToCaretPos(caretPos - lengthDelta);
				}
			}
		};

		static F32Filter s_F32Editor;
		return s_F32Editor;
	}

	ROCOCO_GUI_RETAINED_API IGREditFilter& GetF64Filter()
	{
		struct F64Filter : IGREditFilter
		{
			std::vector<char> scratchBuffer;

			F64Filter()
			{
				scratchBuffer.reserve(24);
			}

			void Free() override
			{

			}

			void OnUpdate(IGRWidgetEditBox& editor, IGREditorMicromanager& manager)
			{
				scratchBuffer.clear();

				char buffer[24];
				int32 len = editor.GetTextAndLength(buffer, sizeof(buffer));

				int32 originalLength = len;

				if (len >= 24)
				{
					len = 23;
					buffer[23] = 0;
				}

				int32 caretPos = manager.CaretPos();

				bool hasPoint = false;

				if (len > 0)
				{
					switch (buffer[0])
					{
					case '-':
					case '+':
					case '0':
					case '1':
					case '2':
					case '3':
					case '4':
					case '5':
					case '6':
					case '7':
					case '8':
					case '9':
						scratchBuffer.push_back(buffer[0]);
						break;
					case '.':
						hasPoint = true;
						scratchBuffer.push_back('.');
						break;
					}
				}

				for (int32 i = 1; i < len; ++i)
				{
					char c = buffer[i];
					if (c >= '0' && c <= '9')
					{
						scratchBuffer.push_back(buffer[i]);
					}
					else if (!hasPoint && c == '.')
					{
						scratchBuffer.push_back('.');
						hasPoint = true;
					}
				}

				scratchBuffer.push_back(0);

				int32 newLength = (int32)scratchBuffer.size();

				int32 lengthDelta = originalLength - newLength;

				if (lengthDelta != 0)
				{
					// This sets the caret pos to the null char
					editor.SetText(scratchBuffer.data());

					// Now the caret position is set to zero
					manager.AddToCaretPos(-10000);

					manager.AddToCaretPos(caretPos - lengthDelta);
				}
			}
		};

		static F64Filter s_F64Editor;
		return s_F64Editor;
	}

	ROCOCO_GUI_RETAINED_API IGREditFilter& GetI32Filter()
	{
		struct I32Filter : IGREditFilter
		{
			std::vector<char> scratchBuffer;

			I32Filter()
			{
				scratchBuffer.reserve(12);
			}

			void Free() override
			{

			}

			void OnUpdate(IGRWidgetEditBox& editor, IGREditorMicromanager& manager)
			{
				scratchBuffer.clear();

				char buffer[16];
				int32 len = editor.GetTextAndLength(buffer, sizeof(buffer));

				int32 originalLength = len;

				if (len >= 15)
				{
					len = 14;
					buffer[14] = 0;
				}

				if (len > 0)
				{
					switch (buffer[0])
					{
					case '-':
					case '+':
					case '0':
					case '1':
					case '2':
					case '3':
					case '4':
					case '5':
					case '6':
					case '7':
					case '8':
					case '9':
						scratchBuffer.push_back(buffer[0]);
						break;
					}
				}

				for (int32 i = 1; i < len; ++i)
				{
					char c = buffer[i];
					if (c == ',' && !editor.IsEditing())
					{ 
						scratchBuffer.push_back(',');
					}
					else if (c >= '0' && c <= '9')
					{
						scratchBuffer.push_back(buffer[i]);
					}
				}

				scratchBuffer.push_back(0);

				int32 caretPos = manager.CaretPos();

				int32 newLength = (int32)scratchBuffer.size();

				int32 lengthDelta = originalLength - newLength;

				if (lengthDelta != 0)
				{
					// This sets the caret pos to the null char
					editor.SetText(scratchBuffer.data());

					// Now the caret position is set to zero
					manager.AddToCaretPos(-10000);

					manager.AddToCaretPos(caretPos - lengthDelta);
				}
			}
		};
		
		static I32Filter s_I32Editor;
		return s_I32Editor;
	}

	ROCOCO_GUI_RETAINED_API IGREditFilter& GetI64Filter()
	{
		struct I64Filter : IGREditFilter
		{
			std::vector<char> scratchBuffer;

			I64Filter()
			{
				scratchBuffer.reserve(24);
			}

			void Free() override
			{

			}

			void OnUpdate(IGRWidgetEditBox& editor, IGREditorMicromanager& manager)
			{
				scratchBuffer.clear();

				char buffer[24];
				int32 len = editor.GetTextAndLength(buffer, sizeof(buffer));

				int32 originalLength = len;

				if (len >= 24)
				{
					len = 23;
					buffer[23] = 0;
				}

				if (len > 0)
				{
					switch (buffer[0])
					{
					case '-':
					case '+':
					case '0':
					case '1':
					case '2':
					case '3':
					case '4':
					case '5':
					case '6':
					case '7':
					case '8':
					case '9':
						scratchBuffer.push_back(buffer[0]);
						break;
					}
				}

				for (int32 i = 1; i < len; ++i)
				{
					char c = buffer[i];
					if (c >= '0' && c <= '9')
					{
						scratchBuffer.push_back(buffer[i]);
					}
				}

				scratchBuffer.push_back(0);

				int32 caretPos = manager.CaretPos();

				int32 newLength = (int32)scratchBuffer.size();

				int32 lengthDelta = originalLength - newLength;

				if (lengthDelta != 0)
				{
					// This sets the caret pos to the null char
					editor.SetText(scratchBuffer.data());

					// Now the caret position is set to zero
					manager.AddToCaretPos(-10000);

					manager.AddToCaretPos(caretPos - lengthDelta);
				}
			}
		};

		static I64Filter s_I64Editor;
		return s_I64Editor;
	}

	ROCOCO_GUI_RETAINED_API IGREditFilter& GetUnsignedFilter()
	{
		struct UnsignedFilter : IGREditFilter
		{
			std::vector<char> scratchBuffer;

			UnsignedFilter()
			{
				scratchBuffer.reserve(24);
			}

			void Free() override
			{

			}

			void OnUpdate(IGRWidgetEditBox& editor, IGREditorMicromanager& manager)
			{
				scratchBuffer.clear();

				char buffer[24];
				int32 len = editor.GetTextAndLength(buffer, sizeof(buffer));

				int32 originalLength = len;

				if (len >= 24)
				{
					len = 23;
					buffer[23] = 0;
				}

				for (int32 i = 0; i < len; ++i)
				{
					char c = buffer[i];
					if (c >= '0' && c <= '9')
					{
						scratchBuffer.push_back(buffer[i]);
					}
				}

				scratchBuffer.push_back(0);

				int32 caretPos = manager.CaretPos();

				int32 newLength = (int32)scratchBuffer.size();

				int32 lengthDelta = originalLength - newLength;

				if (lengthDelta != 0)
				{
					// This sets the caret pos to the null char
					editor.SetText(scratchBuffer.data());

					// Now the caret position is set to zero
					manager.AddToCaretPos(-10000);

					manager.AddToCaretPos(caretPos - lengthDelta);
				}
			}
		};

		static UnsignedFilter s_UnsignedFilter;
		return s_UnsignedFilter;
	}

	ROCOCO_GUI_RETAINED_API EGREventRouting TranslateToEditor(Windows::IWindow& ownerWindow, const GRKeyEvent& keyEvent, IGREditorMicromanager& manager, ICharBuilder& builder)
	{
		if (!keyEvent.osKeyEvent.IsUp())
		{
			switch (keyEvent.osKeyEvent.VKey)
			{
			case IO::VirtualKeys::VKCode_BACKSPACE:
				manager.BackspaceAtCaret();
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_DELETE:
				manager.DeleteAtCaret();
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_ENTER:
				manager.Return();
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_LEFT:
				manager.AddToCaretPos(-1);
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_RIGHT:
				manager.AddToCaretPos(1);
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_HOME:
				manager.AddToCaretPos(-100'000'000);
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_END:
				manager.AddToCaretPos(100'000'000);
				return EGREventRouting::Terminate;
			case IO::VirtualKeys::VKCode_INSERT:
				// Ctrl+Insert (copy) and Shift+Insert (paste) are left to other handlers
				if (!keyEvent.context.isCtrlHeld && !keyEvent.context.isShiftHeld && !keyEvent.context.isAltHeld)
				{
					manager.ToggleOverwrite();
					return EGREventRouting::Terminate;
				}
				break;
			case IO::VirtualKeys::VKCode_C:
				if (keyEvent.context.isCtrlHeld)
				{
					// Note that GetTextAndLength is guaranteed to be at least one character, and if so, the one character is the nul terminating the string
					builder.Resize(manager.GetTextAndLength(nullptr, 0));
					manager.GetTextAndLength(builder.WriteBuffer(), (int32)builder.Size());
					Rococo::OS::SaveClipBoardText(builder.c_str(), ownerWindow);
					builder.Clear();
					return EGREventRouting::Terminate;
				}
				else
				{
					break;
				}
			case IO::VirtualKeys::VKCode_V:
				if (keyEvent.context.isCtrlHeld)
				{
					manager.GetTextAndLength(builder.WriteBuffer(), (int32)builder.Size());

					struct : Strings::IStringPopulator
					{
						IGREditorMicromanager* manager = nullptr;
						void Populate(cstr text) override
						{
							// Clipboard text is UTF-8, so insert whole code points rather than bytes
							const char* end = text + strlen(text);
							for (const char* p = text; p < end; )
							{
								manager->AppendCodePointAtCaret(ReadUTF8CodePoint(p, end));
							}
						}
					} cb;
					cb.manager = &manager;
					Rococo::OS::PasteStringFromClipboard(cb);
					return EGREventRouting::Terminate;
				}
				else
				{
					break;
				}
			}

			int32 codePoint = keyEvent.osKeyEvent.unicode;

			// Printable code points only: not the C0 and C1 controls or DEL, not lone surrogates, and nothing beyond Unicode
			bool isControl = codePoint < 32 || (codePoint >= 0x7F && codePoint <= 0x9F);
			bool isSurrogate = codePoint >= 0xD800 && codePoint <= 0xDFFF;
			if (!isControl && !isSurrogate && codePoint <= 0x10FFFF)
			{
				manager.AppendCodePointAtCaret((char32_t)codePoint);
				return EGREventRouting::Terminate;
			}
		}

		return EGREventRouting::NextHandler;
	}
}