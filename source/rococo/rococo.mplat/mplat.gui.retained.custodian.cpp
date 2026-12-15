#include <rococo.gui.retained.ex.h>
#include <rococo.strings.ex.h>
#include <rococo.strings.h>
#include <rococo.vector.ex.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.maths.h>
#include <rococo.maths.i32.h>
#include <rococo.ui.h>
#include <rococo.fonts.hq.h>
#include <rococo.textures.h>
#include <rococo.os.h>
#include <rococo.vkeys.h>
#include <rococo.os.h>
#include <rococo.hashtable.h>
#include <rococo.time.h>
#include <stdarg.h>
#include <../rococo.gui.retained/rococo.gr.image-loading.inl>

#include <sexy.types.h>
#include <Sexy.S-Parser.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::Textures;
using namespace Rococo::Strings;

namespace Rococo::Gui
{
	ROCOCO_API_IMPORT EGREventRouting TranslateToEditor(Windows::IWindow& ownerWindow, const GRKeyEvent& keyEvent, IGREditorMicromanager& manager, ICharBuilder& builder);

	inline ID_FONT To_ID_FONT(GRFontId id)
	{
		return ID_FONT{ static_cast<int>(id) };
	}

	// mplat.gr.uielement.host.cpp
	IMPlatUIElementHost* CreateMPlatUIElementHost(IGRWidget& parent, IMPlatGuiCustodianSupervisor& custodian);
}

namespace ANON
{
	int32 GRAlignment_To_RococoAlignment(GRAlignmentFlags flags)
	{
		int32 iAlignment = 0;
		if (flags.HasSomeFlags(EGRAlignment::Left))
		{
			iAlignment |= Alignment_Left;
		}

		if (flags.HasSomeFlags(EGRAlignment::Right))
		{
			iAlignment |= Alignment_Right;
		}

		if (flags.HasSomeFlags(EGRAlignment::Top))
		{
			iAlignment |= Alignment_Top;
		}

		if (flags.HasSomeFlags(EGRAlignment::Bottom))
		{
			iAlignment |= Alignment_Bottom;
		}

		return iAlignment;
	}

	enum class ERenderTaskType
	{
		Edge
	};

	struct RenderTask
	{
		ERenderTaskType type;
		GuiRect target;
		RGBAb colour1;
		RGBAb colour2;
	};

	struct MPlatCustodian;

	ROCOCO_INTERFACE IMPlatImageSupervisor : IGRImageSupervisor
	{
		virtual const ISprite & Sprite() const = 0;
	};

	struct AutoScissors
	{
		bool isClipped = true;
		IGuiRenderContext& rc;

		static bool IsTargetClipped(const GuiRect& clipRect, const GuiRect& targetRect)
		{
			return !(targetRect.left >= clipRect.left && targetRect.right <= clipRect.right && targetRect.top >= clipRect.top && targetRect.bottom <= clipRect.bottom);
		}

		AutoScissors(const GuiRect& clipRect, const GuiRect& targetRect, IGuiRenderContext& _rc): rc(_rc), isClipped(AutoScissors::IsTargetClipped(clipRect, targetRect))
		{
			if (isClipped)
			{
				rc.FlushLayer();
				rc.SetScissorRect(clipRect);
			}
		}

		~AutoScissors()
		{
			if (isClipped)
			{
				rc.FlushLayer();
				rc.ClearScissorRect();
			}
		}
	};

	struct MPlatGR_Renderer : IGRRenderContext
	{
		IUtilities& utils;
		IGuiRenderContext* rc = nullptr;
		GuiRect lastScreenDimensions;
		Vec2i cursorPos{ -1000,-1000 };

		std::vector<RenderTask> lastTasks;

		MPlatCustodian& custodian;

		MPlatGR_Renderer(MPlatCustodian& _custodian, IUtilities& _utils) : custodian(_custodian), utils(_utils)
		{

		}

		IGRFonts& Fonts() override;
		IGRImages& Images() override;

		IGRRenderContextDebugger& Debugger() override
		{
			return GetNullDebugger();
		}

		void DrawLastItems()
		{
			for (auto& task : lastTasks)
			{
				switch (task.type)
				{
				case ERenderTaskType::Edge:
					DrawRectEdge(task.target, task.colour1, task.colour2, EGRRectStyle::SHARP, 4);
					break;
				}
			}

			lastTasks.clear();
		}

		void DrawDirectionArrow(const GuiRect& absRect, RGBAb colour, Degrees heading) override
		{
			bool needsClipping = lastScissorRect.IsNormalized() && Span(absRect) != Span(IntersectNormalizedRects(absRect, lastScissorRect));
				
			if (needsClipping)
			{
				rc->FlushLayer();
			}

			AutoScissors scissors(lastScissorRect, absRect, *rc);

			if (heading.degrees == 0)
			{
				DrawTriangleFacingUp(*rc, absRect, colour);
			}
			else
			{
				DrawTriangleFacingDown(*rc, absRect, colour);
			}

			if (needsClipping)
			{
				rc->FlushLayer();
			}			
		}

		void DrawImageStretched(IGRImage& image, const GuiRect& absRect) override
		{
			auto& sprite = static_cast<IMPlatImageSupervisor&>(image).Sprite();
			Graphics::StretchBitmap(*rc, sprite, absRect);
		}

		void DrawImageUnstretched(IGRImage& image, const GuiRect& absRect, GRAlignmentFlags alignment)  override
		{
			Vec2i span = image.Span();

			Vec2i topLeftPos;

			if (alignment.IsLeft())
			{
				topLeftPos.x = absRect.left;
			}
			else if (alignment.IsRight())
			{
				topLeftPos.x = absRect.right - span.x;
			}
			else
			{
				topLeftPos.x = Centre(absRect).x - (span.x / 2);
			}

			if (alignment.IsTop())
			{
				topLeftPos.y = absRect.top;
			}
			else if (alignment.IsBottom())
			{
				topLeftPos.y = absRect.bottom - span.y;
			}
			else
			{
				topLeftPos.y = Centre(absRect).y - (span.y / 2);
			}

			auto& sprite = static_cast<IMPlatImageSupervisor&>(image).Sprite();

			Rococo::Graphics::DrawSprite(topLeftPos, sprite, *rc);
		}

		void DrawRect(const GuiRect& absRect, RGBAb colour, EGRRectStyle rectStyle, int cornerRadius) override
		{
			if (!lastScissorRect.IsNormalized())
			{
				return;
			}

			GuiRect visibleRect = IntersectNormalizedRects(absRect, lastScissorRect);
			switch (rectStyle)
			{
			case EGRRectStyle::SHARP:
				Rococo::Graphics::DrawRectangle(*rc, visibleRect, colour, colour);
				break;
			case EGRRectStyle::ROUNDED_WITH_BLUR:
			case EGRRectStyle::ROUNDED:
				Rococo::Graphics::DrawRoundedRectangle(*rc, visibleRect, colour, cornerRadius);
			}
		}

		void DrawLine(Vec2i start, Vec2i end, RGBAb colour)
		{
			Rococo::Graphics::DrawLine(*rc, 1, start, end, colour);
		}

		void DrawRectEdge(const GuiRect& absRect, RGBAb bottomLeftColour, RGBAb topRightColour, EGRRectStyle rectStyle, int cornerRadius) override
		{
			if (!lastScissorRect.IsNormalized())
			{
				return;
			}

			GuiRect visibleRect = IntersectNormalizedRects(absRect, lastScissorRect);

			AutoScissors scissors(lastScissorRect, absRect, *rc);

			switch (rectStyle)
			{
			case EGRRectStyle::SHARP:
			{
				Rococo::Graphics::DrawBorderAround(*rc, absRect, Vec2i{ 1,1 }, bottomLeftColour, topRightColour);
				break;
			}
			case EGRRectStyle::ROUNDED:
			case EGRRectStyle::ROUNDED_WITH_BLUR:
				Rococo::Graphics::DrawRoundedEdge(*rc, absRect, bottomLeftColour, cornerRadius);
				break;
			}
		}

		void DrawRectEdgeLast(const GuiRect& absRect, RGBAb colour1, RGBAb colour2) override
		{
			if (!lastScissorRect.IsNormalized())
			{
				return;
			}

			GuiRect visibleRect = IntersectNormalizedRects(absRect, lastScissorRect);
			RenderTask task{ ERenderTaskType::Edge, visibleRect, colour1, colour2 };
			lastTasks.push_back(task);
		}

		// BlinksPerSecond <= 0 shows CaretColour1, > 10 shows CaretColour2, and 1 to 10 alternates between them, each colour showing for half a blink
		static RGBAb GetCaretColour(const CaretSpec& caret)
		{
			if (caret.BlinksPerSecond <= 0)
			{
				return caret.CaretColour1;
			}

			if (caret.BlinksPerSecond > 10)
			{
				return caret.CaretColour2;
			}

			auto halfBlinkTicks = Rococo::Time::TickHz() / (2 * (Rococo::Time::ticks) caret.BlinksPerSecond);
			if (halfBlinkTicks == 0)
			{
				return caret.CaretColour1;
			}

			auto halfBlinks = Rococo::Time::TickCount() / halfBlinkTicks;
			return (halfBlinks & 1) == 0 ? caret.CaretColour1 : caret.CaretColour2;
		}

		void DrawEditableText(GRFontId fontId, const GuiRect& clipRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour, const CaretSpec& caret) override
		{
			if (!lastScissorRect.IsNormalized())
			{
				return;
			}

			rc->FlushLayer();
			AutoScissors scissors(lastScissorRect, clipRect, *rc);

			// If there is nothing to display, then render a space character, which will give the caret a rectangle to work with
			fstring editText = text.length > 0 ? text : " "_fstring;

			alignment.Remove(EGRAlignment::Right).Add(EGRAlignment::Left);
			int32 iAlignment = GRAlignment_To_RococoAlignment(alignment);

			// Add any glyphs the text needs before taking a reference to the metrics, because adding glyphs replaces the font
			rc->Resources().HQFontsResources().EnsureGlyphs(To_ID_FONT(fontId), editText);
				
			auto& metrics = rc->Resources().HQFontsResources().GetFontMetrics(To_ID_FONT(fontId));
			
			// The caret is a byte offset into the UTF-8 text at a code point boundary, as the edit box holds it, so it is matched to the glyph whose code point starts at that byte
			struct : IEventCallback<GlyphContext>
			{
				int32 caretPos = 0;
				int32 caretWidth = 0;
				Vec2i caretStart = {0,0};
				Vec2i caretEnd = { 0,0 };
				Vec2i lastBottomRight = { 0,0 };

				void OnEvent(GlyphContext& glyph) override
				{
					if (glyph.byteOffset == caretPos)
					{
						caretStart = BottomLeft(glyph.outputRect);
						caretEnd = BottomRight(glyph.outputRect);
					}

					lastBottomRight = BottomRight(glyph.outputRect);
				}
			} glyphCallback;

			if (text.length <= 0)
			{
				// The caret goes under the space that stands in for the empty text
				glyphCallback.caretPos = 0;
			}
			else if (caret.CaretPos < 0 || caret.CaretPos >= text.length)
			{
				// At or beyond the end, or negative: no glyph matches, so the caret is drawn after the last glyph
				glyphCallback.caretPos = -1;
			}
			else
			{
				// A caret inside a code point, which the edit box never produces, is moved to the start of the code point
				glyphCallback.caretPos = Strings::AlignUTF8Offset(text.buffer, text.length, caret.CaretPos);
			}
			glyphCallback.caretWidth = metrics.imgWidth;

			RGBAb transparent(0, 0, 0, 0);

			Rococo::Graphics::RenderHQText(clipRect, iAlignment, *rc, To_ID_FONT(fontId), editText, transparent, spacing, &glyphCallback);

			int32 dxShift = 0;

			if (glyphCallback.caretEnd.x <= glyphCallback.caretStart.x)
			{
				glyphCallback.caretStart = glyphCallback.lastBottomRight;
				glyphCallback.caretEnd = glyphCallback.caretStart + Vec2i{ metrics.imgWidth, 0 };
			}

			if (glyphCallback.caretEnd.x >= clipRect.right)
			{
				dxShift = (clipRect.right - glyphCallback.caretEnd.x);
			}

			glyphCallback.caretStart = glyphCallback.caretEnd = { 0,0 };

			Rococo::Graphics::RenderHQText(clipRect, iAlignment, *rc, To_ID_FONT(fontId), editText, colour, spacing, &glyphCallback, dxShift);

			if (glyphCallback.caretEnd.x <= glyphCallback.caretStart.x)
			{
				glyphCallback.caretStart = glyphCallback.lastBottomRight;
				glyphCallback.caretEnd = glyphCallback.caretStart + Vec2i{ metrics.imgWidth, 0 };
			}

			RGBAb caretColour = GetCaretColour(caret);
			int lineThickness = max(1, caret.LineThickness);

			if (caret.IsInserting)
			{
				// Inserting: a line under the glyph at the caret, as the GDI host draws it
				Rococo::Graphics::DrawLine(*rc, lineThickness, glyphCallback.caretStart, glyphCallback.caretEnd, caretColour);
			}
			else
			{
				// Overwriting: a box around the glyph at the caret, as the GDI host draws it
				Vec2i bottomLeft = glyphCallback.caretStart;
				Vec2i bottomRight = glyphCallback.caretEnd;
				Vec2i topLeft = bottomLeft - Vec2i{ 0, metrics.height };
				Vec2i topRight = bottomRight - Vec2i{ 0, metrics.height };
				Rococo::Graphics::DrawLine(*rc, lineThickness, topLeft, topRight, caretColour);
				Rococo::Graphics::DrawLine(*rc, lineThickness, topRight, bottomRight, caretColour);
				Rococo::Graphics::DrawLine(*rc, lineThickness, bottomRight, bottomLeft, caretColour);
				Rococo::Graphics::DrawLine(*rc, lineThickness, bottomLeft, topLeft, caretColour);
			}

			rc->FlushLayer();
		}

		void DrawTriangles(const GRTriangle* triangles, size_t nTriangles) override
		{
			SpriteVertexData useColour{ 1, 0,0,0 };
			BaseVertexData noTextures{ {0,0}, 0 };

			for (size_t i = 0; i < nTriangles; i++)
			{
				auto& t = triangles[i];

				GuiVertex v[3];
				v[0].pos = Vec2{ (float)t.a.position.x, (float)t.a.position.y };
				v[1].pos = Vec2{ (float)t.b.position.x, (float)t.b.position.y };
				v[2].pos = Vec2{ (float)t.c.position.x, (float)t.c.position.y };

				v[0].colour = t.a.colour;
				v[1].colour = t.b.colour;
				v[2].colour = t.c.colour;

				v[0].sd = useColour;
				v[1].sd = useColour;
				v[2].sd = useColour;

				v[0].vd = noTextures;
				v[1].vd = noTextures;
				v[2].vd = noTextures;

				rc->AddTriangle(v);
			}
		}

		void DrawParagraph(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour) override
		{
			DrawText(fontId, targetRect, alignment, spacing, text, colour);
		}

		void DrawText(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour) override
		{
			if (!lastScissorRect.IsNormalized())
			{
				return;
			}

			if (!AreRectsOverlapped(lastScissorRect, targetRect))
			{
				return;
			}

			rc->FlushLayer();

			AutoScissors scissors(lastScissorRect, targetRect, *rc);

			int32 iAlignment = GRAlignment_To_RococoAlignment(alignment);

			if (alignment.HasSomeFlags(EGRAlignment::AutoFonts))
			{
				ID_FONT autoFontId = To_ID_FONT(fontId);

				for (;;)
				{
					// Evaluate and render with the font the search has reached, not the original font, so each smaller font is tried in turn
					rc->Resources().HQFontsResources().EnsureGlyphs(autoFontId, text);
					Vec2i pixelSpan = rc->Resources().HQFontsResources().EvalSpan(autoFontId, text);
					
					if (pixelSpan.x == 0 || pixelSpan.y == 0)
					{
						break;
					}

					if (Width(targetRect) > pixelSpan.x)
					{
						Rococo::Graphics::RenderHQText(targetRect, iAlignment, *rc, autoFontId, text, colour, spacing);
						break;
					}
					else
					{
						ID_FONT smallerFont = rc->Resources().HQFontsResources().FindBestSmallerFont(autoFontId);
						if (!smallerFont)
						{
							ID_FONT smallestFont = rc->Resources().HQFontsResources().FindSmallestFont();
							rc->Resources().HQFontsResources().EnsureGlyphs(smallestFont, text);
							Rococo::Graphics::RenderHQText(targetRect, iAlignment, *rc, smallestFont, text, colour, spacing);
							break;
						}

						autoFontId = smallerFont;
					}
				}
			}
			else
			{
				rc->Resources().HQFontsResources().EnsureGlyphs(To_ID_FONT(fontId), text);
				Rococo::Graphics::RenderHQText(targetRect, iAlignment, *rc, To_ID_FONT(fontId), text, colour, spacing);
			}

			rc->FlushLayer();			
		}

		bool TryFindFontJustSmallerThanHeight(Rococo::Gui::FontSpec&, int) const
		{
			return false;
		}

		void Flush() override
		{
			rc->FlushLayer();
		}

		Vec2i CursorHoverPoint() const override
		{
			return cursorPos;
		}

		bool IsHovered(IGRPanel& panel) const override
		{
			return IsPointInRect(cursorPos, panel.AbsRect());
		}

		GuiRect ScreenDimensions() const override
		{
			return lastScreenDimensions;
		}

		void SetContext(IGuiRenderContext* rc)
		{
			this->rc = rc;
			if (rc)
			{
				GuiMetrics metrics;
				rc->Renderer().GetGuiMetrics(metrics);
				cursorPos = metrics.cursorPosition;
				lastScreenDimensions = { 0, 0, metrics.screenSpan.x, metrics.screenSpan.y };
			}
		}

		GuiRect lastScissorRect;

		void EnableScissors(const GuiRect& scissorRect) override
		{
			lastScissorRect = scissorRect;
		}

		void DisableScissors() override
		{
			lastScissorRect = GuiRect{ 0,0,0,0 };
		}

		bool TryGetScissorRect(GuiRect& scissorRect) const override
		{
			scissorRect = lastScissorRect;
			return lastScissorRect.IsNormalized();
		}

		bool Render(IGRPanel& panel, GRAlignmentFlags alignment, Vec2i spacing, bool isStretched, const ISprite& sprite)
		{
			UNUSED(isStretched);

			auto span = sprite.Span();

			if (!rc || span.x <= 0 || span.y <= 0 || sprite.TextureIndex() < 0)
			{
				return false;
			}

			bool isLeftAligned = alignment.HasSomeFlags(EGRAlignment::Left) && !alignment.HasSomeFlags(EGRAlignment::Right);
			bool isRightAligned = !alignment.HasSomeFlags(EGRAlignment::Left) && alignment.HasSomeFlags(EGRAlignment::Right);

			int32 x = 0;

			GuiRect rect = panel.AbsRect();

			Vec2i ds = span;

			if (isLeftAligned)
			{
				x = rect.left + spacing.x;
			}
			else if (isRightAligned)
			{
				x = rect.right - spacing.x - ds.x;
			}
			else
			{
				x = (rect.left + rect.right - ds.x) >> 1;
			}

			int y = 0;
			bool isTopAligned = alignment.HasSomeFlags(EGRAlignment::Top) && !alignment.HasSomeFlags(EGRAlignment::Bottom);
			bool isBottomAligned = !alignment.HasSomeFlags(EGRAlignment::Top) && alignment.HasSomeFlags(EGRAlignment::Bottom);

			if (isTopAligned)
			{
				y = rect.top + spacing.y;
			}
			else if (isBottomAligned)
			{
				y = rect.bottom - spacing.x - ds.y;
			}
			else
			{
				y = (rect.top + rect.bottom - ds.y) >> 1;
			}

			Graphics::DrawSprite({ x, y }, sprite, *rc);

			return true;
		}
	};

	struct MPlatImage : IMPlatImageSupervisor
	{
		Vec2i span{ 8, 8 };
		ISprite* sprite = nullptr;

		IBitmapArrayBuilder& sprites;

		MPlatImage(cstr hint, cstr imagePath, IBitmapArrayBuilder& _sprites): sprites(_sprites)
		{
			sprite = sprites.FindBitmap(imagePath);
			if (!sprite)
			{
				Throw(0, "%s (%s): Could not find bitmap: %s\nNote that the MPLAT gui custodian requires sprites to be pre-loaded, typically using the game script", __ROCOCO_FUNCTION__, hint, imagePath);
			}
		}

		bool Render(IGRPanel& panel, GRAlignmentFlags alignment, Vec2i spacing, bool isStretched, IGRRenderContext& g) override
		{
			return static_cast<MPlatGR_Renderer&>(g).Render(panel, alignment, spacing, isStretched, *sprite);
		}

		void Free() override
		{
			delete this;
		}

		Vec2i Span() const override
		{
			return sprite->Span();
		}

		const ISprite& Sprite() const override
		{
			return *sprite;
		}
	};

	const stringmap<cstr> macroToPingPath =
	{
		{ "$(COLLAPSER_EXPAND)", "!textures/toolbars/MAT/expanded.tif" },
		{ "$(COLLAPSER_COLLAPSE)", "!textures/toolbars/MAT/collapsed.tif" },
		{ "$(COLLAPSER_ELEMENT_EXPAND)", "!textures/toolbars/MAT/expanded.tif" },
		{ "$(COLLAPSER_ELEMENT_INLINE)",  "!textures/toolbars/MAT/collapsed.tif" },
	};

	struct MPlatCustodian : IMPlatGuiCustodianSupervisor, IGRCustodian, IGREventHistory, IGRFonts, IGRImages
	{
		MPlatGR_Renderer renderer;
		IRenderer& sysRenderer;

		// Debugging materials:
		std::vector<IGRWidget*> history;
		EGREventRouting lastRoutingStatus = EGREventRouting::Terminate;
		int64 eventCount = 0;

		MPlatCustodian(IUtilities& utils, IRenderer& _sysRenderer): renderer(*this, utils), sysRenderer(_sysRenderer)
		{
			
		}

		virtual ~MPlatCustodian()
		{

		}

		void Log(const char* format, ...) override
		{
			UNUSED(format);
		}

		void OnFocusChanged(IGRPanel* panel) override
		{
			UNUSED(panel);
		}

		Windows::IWindow& Owner()
		{
			return sysRenderer.CurrentWindow();
		}

		float zoomLevel = 1.0f;

		void SetUIZoom(float zoomLevel) override
		{
			float newZoomLevel = clamp(1.0f, zoomLevel, 100.0f);
			if (newZoomLevel != this->zoomLevel)
			{
				this->zoomLevel = newZoomLevel;
				renderer.utils.GetHQFonts().SetZoomLevel(newZoomLevel);
			}
		}

		float ZoomLevel() const override
		{
			return this->zoomLevel;
		}

		void AlertNoActionForKey() override
		{

		}

		IGRFonts& Fonts() override
		{
			return *this;
		}

		cstr GetLastKnownControlType() const override
		{
			return "XBOX";
		}

		GRFontId BindFontId(const FontSpec& spec) override
		{
			HQFontDef def;
			def.fontSize = spec.CharHeight;
			def.isBold = spec.Bold;
			def.isItalic = spec.Italic;
			// A null font name selects the default face
			fstring fontFamily = spec.FontName ? to_fstring(spec.FontName) : ""_fstring;
			return (GRFontId) renderer.utils.GetHQFonts().BindFont(def, fontFamily).value;
		}

		int GetFontHeight(GRFontId id) const override
		{
			return renderer.utils.GetHQFonts().GetHeight((ID_FONT)((int)id));
		}

		IGRImageSupervisor* CreateImageFromPath(cstr debugHint, cstr codedImagePath) override
		{
			auto i = macroToPingPath.find(codedImagePath);
			cstr imagePath = i != macroToPingPath.end() ? imagePath = i->second : codedImagePath;
			return new MPlatImage(debugHint, imagePath, sysRenderer.GuiResources().SpriteBuilder());
		}

		Vec2i EvaluateMinimalSpan(GRFontId fontId, const fstring& text, Vec2i extraSpan) const override
		{
			// The span is that of the glyphs the text will be drawn with, so they are added to the font first
			auto& hqFonts = sysRenderer.GuiResources().HQFontsResources();
			hqFonts.EnsureGlyphs(To_ID_FONT(fontId), text);
			return hqFonts.EvalSpan(To_ID_FONT(fontId), text) + extraSpan;
		}

		void RecordWidget(IGRWidget& widget) override
		{
			history.push_back(&widget);
		}

		EGREventRouting RouteKeyboardEvent(const KeyboardEventEx& key, IGRSystem& gr) override
		{
			GRKeyContextFlags context{};
			context.isCtrlHeld = key.isCtrlHeld;
			context.isShiftHeld = key.isShiftHeld;
			context.isAltHeld = key.isAltHeld;

			GRKeyEvent keyEvent{ *this, eventCount, key, context };
			lastRoutingStatus = gr.RouteKeyEvent(keyEvent);
			if (lastRoutingStatus == EGREventRouting::NextHandler)
			{
				if (EGREventRouting::NextHandler == gr.ApplyKeyGlobally(keyEvent))
				{
					return EGREventRouting::NextHandler;
				}
			}

			return EGREventRouting::Terminate;
		}

		EGRCursorIcon currentIcon = EGRCursorIcon::Arrow;

		void RouteMouseEvent(const MouseEvent& me, const GRKeyContextFlags& context, IGRSystem& gr) override
		{
			static_assert(sizeof GRCursorClick == sizeof uint16);

			history.clear();

			// Exposed to foreign content through CurrentMouseEvent for the duration of the routing
			struct CurrentMouseEventScope
			{
				const MouseEvent*& current;
				CurrentMouseEventScope(const MouseEvent*& _current, const MouseEvent& me) : current(_current) { current = &me; }
				~CurrentMouseEventScope() { current = nullptr; }
			} scope(currentMouseEvent, me);

			if (me.uButtons.data.buttonFlags != 0)
			{
				GRCursorEvent cursorEvent{ *this, me.cursorPos, eventCount, *(GRCursorClick*)&me.uButtons.data.buttonFlags, EGRCursorIcon::Unspecified, (int)(int16) me.uButtons.data.buttonData, context };
				lastRoutingStatus = gr.RouteCursorClickEvent(cursorEvent);
			}
			else
			{
				GRCursorEvent cursorEvent{ *this, me.cursorPos, eventCount, *(GRCursorClick*)&me.uButtons.data.buttonFlags, EGRCursorIcon::Arrow, 0 };
				lastRoutingStatus = gr.RouteCursorMoveEvent(cursorEvent);

				if (currentIcon != cursorEvent.nextIcon)
				{
					currentIcon = cursorEvent.nextIcon;

					switch (currentIcon)
					{
					case EGRCursorIcon::Arrow:
						sysRenderer.GuiResources().SetSysCursor(EWindowCursor_Default);
						break;
					case EGRCursorIcon::LeftAndRightDragger:
						sysRenderer.GuiResources().SetSysCursor(EWindowCursor_HDrag);
						break;
					}
				}
			}
			eventCount++;
		}

		IGRCustodian& Custodian() override
		{
			return *this;
		}

		IGuiRenderContext* CurrentRenderContext() override
		{
			return renderer.rc;
		}

		const MouseEvent* currentMouseEvent = nullptr;

		const MouseEvent* CurrentMouseEvent() override
		{
			return currentMouseEvent;
		}

		IMPlatUIElementHost* CreateUIElementHost(IGRWidget& parent) override
		{
			return CreateMPlatUIElementHost(parent, *this);
		}

		void Free() override
		{
			delete this;
		}

		void RaiseError(const Sex::ISExpression* associatedSExpression, EGRErrorCode, cstr function, cstr format, ...) override
		{
			char message[1024];
			va_list args;
			va_start(args, format);
			Strings::SafeVFormat(message, sizeof message, format, args);
			va_end(args);

			if (associatedSExpression)
			{
				Throw(*associatedSExpression, "%s: %s", function, message);
			}
			else
			{
				Throw(0, "%s: %s", function, message);
			}
		}

		void Render(IGuiRenderContext& rc, IGRSystem& gr) override
		{
			renderer.SetContext(&rc);
			
			if (renderer.lastScreenDimensions.right > 0 && renderer.lastScreenDimensions.bottom > 0)
			{
				gr.RenderAllFrames(renderer);
			}

			renderer.DrawLastItems();

			renderer.SetContext(nullptr);
		}

		// Converts padding values according to the known render scales mapping pixel sizes to absolute co-ordinates.
		GRAnchorPadding Scale(GRAnchorPadding pixelPadding) override
		{
			// MPLAT always maps pixels to absolute co-ordinate units, so no transformation necessary
			return pixelPadding;
		}

		std::vector<char> copyAndPasteBuffer;

		EGREventRouting TranslateToEditor(const GRKeyEvent& keyEvent, IGREditorMicromanager& manager) override
		{
			CharBuilder builder(copyAndPasteBuffer);
			return Gui::TranslateToEditor(sysRenderer.CurrentWindow(), keyEvent, manager, builder);
		}
	};

	IGRFonts& MPlatGR_Renderer::Fonts()
	{
		return custodian;
	}

	IGRImages& MPlatGR_Renderer::Images()
	{
		return custodian;
	}
}

namespace Rococo::Gui
{
	IMPlatGuiCustodianSupervisor* CreateMPlatCustodian(IUtilities& utils, IRenderer& sysRenderer)
	{
		return new ANON::MPlatCustodian(utils, sysRenderer);
	}
}