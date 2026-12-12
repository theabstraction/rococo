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
	// A title and a wrapped paragraph in a box that floats beside a target rectangle. See IGRWidgetFloatingHint
	struct GRFloatingHint : IGRWidgetFloatingHint, IGRWidgetSupervisor, IGRWidgetDebugger
	{
		IGRPanel& panel;

		GRFontId titleFont = GRFontId::NONE;
		GRFontId bodyFont = GRFontId::NONE;
		int32 maxWidth = 320;
		int32 padding = 8;
		int32 gap = 8;
		EGRSchemeColourSurface titleSurface = EGRSchemeColourSurface::NAME_TEXT;
		EGRSchemeColourSurface bodySurface = EGRSchemeColourSurface::TEXT;

		bool isShown = false;
		HString title;
		HString text;
		std::vector<HString> lines;
		GuiRect target{ 0, 0, 0, 0 };
		GuiRect bounds{ 0, 0, 0, 0 };
		EGRHintSide preferredSide = EGRHintSide::Left;
		GRHintPlacement placement{ GuiRect{ 0, 0, 0, 0 }, EGRHintSide::Left, 0, false };
		int32 titleHeight = 0;
		int32 lineHeight = 0;
		bool isPlacementValid = false;

		enum { MAX_LINE_CHARS = 512, MAX_TEXT_CHARS = 2048, MIN_TEXT_CHARS = 10 };

		GRFloatingHint(IGRPanel& owningPanel) : panel(owningPanel)
		{
		}

		virtual ~GRFloatingHint()
		{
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

		// The box takes no mouse events, so the cursor goes through it to what is beneath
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

		EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&) override
		{
			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent&) override
		{
			return EGREventRouting::NextHandler;
		}

		void SetFonts(GRFontId titleFontId, GRFontId bodyFontId) override
		{
			titleFont = titleFontId;
			bodyFont = bodyFontId;
			isPlacementValid = false;
		}

		void SetMetrics(int32 maxWidthPixels, int32 paddingPixels, int32 gapPixels) override
		{
			maxWidth = max(1, maxWidthPixels);
			padding = max(0, paddingPixels);
			gap = max(0, gapPixels);
			isPlacementValid = false;
		}

		void SetTextColourSurfaces(EGRSchemeColourSurface titleColourSurface, EGRSchemeColourSurface bodyColourSurface) override
		{
			titleSurface = titleColourSurface;
			bodySurface = bodyColourSurface;
		}

		void Hide() override
		{
			isShown = false;
			isPlacementValid = false;
			panel.SetCollapsed(true);
		}

		bool IsShown() const override
		{
			return isShown;
		}

		bool TryGetPlacement(GRHintPlacement& result) const override
		{
			if (!isShown)
			{
				return false;
			}

			result = placement;
			return true;
		}

		int32 MeasureWidth(GRFontId fontId, cstr s, int32 length) const
		{
			return panel.Root().GR().Fonts().EvaluateMinimalSpan(fontId, fstring{ s, length }, { 0, 0 }).x;
		}

		// Breaks the text at spaces into lines no wider than textWidth pixels. A word wider than that has a line to itself. Lines are added to the list, up to maxLines, and false is returned if there were more
		bool Wrap(int32 textWidth, int32 maxLines)
		{
			lines.clear();

			char line[MAX_LINE_CHARS];
			int32 lineLength = 0;
			line[0] = 0;

			cstr s = text.c_str();
			bool isFull = false;

			auto flush = [&]()
			{
				if (lineLength > 0)
				{
					if ((int32)lines.size() >= maxLines)
					{
						isFull = true;
					}
					else
					{
						lines.push_back(HString(line));
					}
					line[0] = 0;
					lineLength = 0;
				}
			};

			while (*s != 0 && !isFull)
			{
				while (*s == ' ') s++;
				if (*s == 0)
				{
					break;
				}

				cstr end = s;
				while (*end != 0 && *end != ' ') end++;
				int32 wordLength = (int32)(end - s);
				wordLength = min(wordLength, (int32)MAX_LINE_CHARS - 1);

				char candidate[MAX_LINE_CHARS];
				int32 candidateLength = lineLength;
				for (int32 i = 0; i < lineLength; i++) candidate[i] = line[i];
				if (lineLength > 0 && candidateLength < MAX_LINE_CHARS - 1)
				{
					candidate[candidateLength++] = ' ';
				}

				for (int32 i = 0; i < wordLength && candidateLength < MAX_LINE_CHARS - 1; i++)
				{
					candidate[candidateLength++] = s[i];
				}
				candidate[candidateLength] = 0;

				if (lineLength > 0 && MeasureWidth(bodyFont, candidate, candidateLength) > textWidth)
				{
					flush();
					if (isFull)
					{
						break;
					}
					for (int32 i = 0; i < wordLength; i++) line[i] = s[i];
					line[wordLength] = 0;
					lineLength = wordLength;
				}
				else
				{
					for (int32 i = 0; i < candidateLength; i++) line[i] = candidate[i];
					line[candidateLength] = 0;
					lineLength = candidateLength;
				}

				s = end;
			}

			flush();
			return !isFull;
		}

		// Places the box on the side of the target, wrapping the text to the room there. False if it will not fit
		bool TryPlace(EGRHintSide side, GRHintPlacement& result)
		{
			int32 boundsWidth = Width(bounds);
			int32 boundsHeight = Height(bounds);

			int32 room = 0;
			switch (side)
			{
			case EGRHintSide::Left: room = target.left - gap - (bounds.left + gap); break;
			case EGRHintSide::Right: room = (bounds.right - gap) - (target.right + gap); break;
			default: room = boundsWidth - 2 * gap; break;
			}

			int32 width = min(maxWidth, room);
			int32 textWidth = width - 2 * padding;
			int32 minTextWidth = MIN_TEXT_CHARS * max(1, MeasureWidth(bodyFont, "M", 1));
			if (textWidth < minTextWidth)
			{
				return false;
			}

			int32 verticalRoom = boundsHeight - 2 * gap;
			if (side == EGRHintSide::Above) verticalRoom = target.top - gap - (bounds.top + gap);
			if (side == EGRHintSide::Below) verticalRoom = (bounds.bottom - gap) - (target.bottom + gap);

			int32 maxLines = (verticalRoom - 2 * padding - titleHeight) / lineHeight;
			if (maxLines < 1)
			{
				return false;
			}

			bool isComplete = Wrap(textWidth, maxLines);
			int32 height = 2 * padding + titleHeight + (int32)lines.size() * lineHeight;
			if (lines.empty())
			{
				return false;
			}

			int32 x = 0;
			int32 y = 0;
			switch (side)
			{
			case EGRHintSide::Left: x = target.left - gap - width; y = target.top; break;
			case EGRHintSide::Right: x = target.right + gap; y = target.top; break;
			case EGRHintSide::Above: x = target.left; y = target.top - gap - height; break;
			default: x = target.left; y = target.bottom + gap; break;
			}

			// Slid along the target's side to stay inside the bounds
			x = clamp(x, bounds.left + gap, max(bounds.left + gap, bounds.right - gap - width));
			y = clamp(y, bounds.top + gap, max(bounds.top + gap, bounds.bottom - gap - height));

			result.rect = GuiRect{ x, y, x + width, y + height };
			result.side = side;
			result.lineCount = (int32)lines.size();
			result.isTruncated = !isComplete;
			return true;
		}

		static EGRHintSide Opposite(EGRHintSide side)
		{
			switch (side)
			{
			case EGRHintSide::Left: return EGRHintSide::Right;
			case EGRHintSide::Right: return EGRHintSide::Left;
			case EGRHintSide::Above: return EGRHintSide::Below;
			default: return EGRHintSide::Above;
			}
		}

		static bool IsSame(const GuiRect& a, const GuiRect& b)
		{
			return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
		}

		bool Show(cstr newTitle, cstr newText, const GuiRect& newTarget, EGRHintSide newPreferredSide) override
		{
			auto* parent = panel.Parent();
			GuiRect newBounds = parent ? parent->AbsRect() : GuiRect{ 0, 0, 0, 0 };
			if (!newBounds.IsNormalized() || !newTarget.IsNormalized() || !newText || *newText == 0)
			{
				Hide();
				return false;
			}

			if (isShown && isPlacementValid && Eq(title, newTitle ? newTitle : "") && Eq(text, newText) && IsSame(target, newTarget) && IsSame(bounds, newBounds) && preferredSide == newPreferredSide)
			{
				return true;
			}

			title = newTitle ? newTitle : "";

			char clipped[MAX_TEXT_CHARS + 1];
			SafeFormat(clipped, "%.*s", (int32)MAX_TEXT_CHARS, newText);
			text = clipped;
			target = newTarget;
			bounds = newBounds;
			preferredSide = newPreferredSide;

			auto& fonts = panel.Root().GR().Fonts();
			int32 titleFontHeight = title.length() > 0 ? fonts.GetFontHeight(titleFont) : 0;
			int32 bodyFontHeight = fonts.GetFontHeight(bodyFont);
			titleHeight = title.length() > 0 ? max(titleFontHeight, 8) + 6 : 0;
			lineHeight = max(bodyFontHeight, 8) + 3;

			GRHintPlacement result{ GuiRect{ 0, 0, 0, 0 }, preferredSide, 0, false };
			if (!TryPlace(preferredSide, result) && !TryPlace(Opposite(preferredSide), result))
			{
				Hide();
				return false;
			}

			// The wrapped lines are those of the side that was placed, which is the last that was tried and succeeded
			placement = result;
			isPlacementValid = true;

			panel.SetConstantWidth(Width(result.rect)).SetConstantHeight(Height(result.rect));
			panel.SetParentOffset(Vec2i{ result.rect.left - bounds.left, result.rect.top - bounds.top });
			panel.SetCollapsed(false);
			isShown = true;
			return true;
		}

		void Render(IGRRenderContext& g) override
		{
			if (!isShown)
			{
				return;
			}

			GuiRect rect = panel.AbsRect();
			GRWidgetRenderState rs(false, false, false);

			g.DrawRect(rect, panel.GetColour(EGRSchemeColourSurface::CONTAINER_BACKGROUND, rs));
			g.DrawRectEdge(rect, panel.GetColour(EGRSchemeColourSurface::CONTAINER_TOP_LEFT, rs), panel.GetColour(EGRSchemeColourSurface::CONTAINER_BOTTOM_RIGHT, rs));

			GRAlignmentFlags alignment;
			alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);

			int32 y = rect.top + padding;
			if (title.length() > 0)
			{
				GuiRect titleRect{ rect.left + padding, y, rect.right - padding, y + titleHeight };
				g.DrawText(titleFont, titleRect, alignment, { 0, 0 }, fstring{ title.c_str(), (int32)title.length() }, panel.GetColour(titleSurface, rs));
				y += titleHeight;
			}

			RGBAb bodyColour = panel.GetColour(bodySurface, rs);
			for (auto& line : lines)
			{
				GuiRect lineRect{ rect.left + padding, y, rect.right - padding, y + lineHeight };
				g.DrawText(bodyFont, lineRect, alignment, { 0, 0 }, fstring{ line.c_str(), (int32)line.length() }, bodyColour);
				y += lineHeight;
			}
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			return QueryForParticularInterface<IGRWidgetFloatingHint>(this, ppOutputArg, interfaceId);
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", shown " << (isShown ? "1" : "0");
			sb << ", lines " << (int32)lines.size();
			sb << ", side " << (int32)placement.side;
			sb << ", fn " << (int32)titleFont << " " << (int32)bodyFont;
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRFloatingHint";
		}
	};

	struct GRFloatingHintFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new GRFloatingHint(panel);
		}
	} s_FloatingHintFactory;
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetFloatingHint::InterfaceId()
	{
		return "IGRWidgetFloatingHint";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetFloatingHint& CreateFloatingHint(IGRWidget& parent)
	{
		auto& gr = parent.Panel().Root().GR();
		auto* hint = Cast<IGRWidgetFloatingHint>(gr.AddWidget(parent.Panel(), GRANON::s_FloatingHintFactory));
		hint->Panel().SetRenderLast(true);
		hint->Panel().SetCollapsed(true);
		return *hint;
	}
}
