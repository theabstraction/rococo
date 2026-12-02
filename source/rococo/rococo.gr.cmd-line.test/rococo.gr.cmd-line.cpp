#include <rococo.gui.retained.ex.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <cstdio>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <sexy.types.h>
#include <rococo.strings.h>
#include <rococo.imaging.h>
#include <rococo.maths.h>
#include <rococo.great.sex.h>
#include <unordered_map>
#include <vector>
#include <rococo.functional.h>
#include <rococo.vector.ex.h>
#include "rococo.gr.cmd-line.input.h"

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Imaging;
using namespace Rococo::Gui::CmdLine;

// The command line log. Every line is printed to stdout if its section is enabled by the --log or --quiet options
struct CmdLineLog : IGRCmdLineLog
{
	uint32 enabledSections = (uint32) ELogSection::All;

	bool IsEnabled(ELogSection section) const override
	{
		return (enabledSections & (uint32)section) != 0;
	}

	void Line(ELogSection section, cstr format, ...) override
	{
		if (!IsEnabled(section))
		{
			return;
		}

		char line[2048];
		va_list args;
		va_start(args, format);
		SafeVFormat(line, sizeof line, format, args);
		va_end(args);

		for (char* p = line; *p != 0; p++)
		{
			if ((*p >= 0 && *p < 32) || *p == 127)
			{
				*p = '?';
			}
		}

		printf_s("%s\n", line);
	}
};

static CmdLineLog s_log;

IGRCmdLineLog& TheLog()
{
	return s_log;
}


void UseTestColourScheme(IGRWidgetMainFrame& frame)
{
	auto& framePanel = frame.Panel();

	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BUTTON_BACKGROUND, RGBAb(192, 192, 192, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BUTTON_BACKGROUND, RGBAb(160, 160, 160, 255), GRWRS());
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BUTTON_TOP_LEFT, RGBAb(64, 64, 64, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BUTTON_BOTTOM_RIGHT, RGBAb(32, 32, 32, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BAR_BACKGROUND, RGBAb(225, 225, 225, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BAR_TOP_LEFT, RGBAb(64, 64, 64, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_BAR_BOTTOM_RIGHT, RGBAb(32, 32, 32, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_SLIDER_BACKGROUND, RGBAb(64, 64, 64, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_SLIDER_TOP_LEFT, RGBAb(128, 128, 128, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_SLIDER_BOTTOM_RIGHT, RGBAb(96, 96, 96, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::SCROLLER_TRIANGLE_NORMAL, RGBAb(224, 224, 224, 255), EGRColourSpec::ForAllRenderStates);
	framePanel.Set(EGRSchemeColourSurface::READ_ONLY_TEXT, RGBAb(128, 128, 128, 255), EGRColourSpec::ForAllRenderStates);
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::ROW_COLOUR_EVEN, RGBAb(240, 240, 240));
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::ROW_COLOUR_ODD, RGBAb(255, 255, 255));
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::NAME_TEXT, RGBAb(0, 0, 0, 255));
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::LABEL_BACKGROUND, RGBAb(255, 255, 255, 0));
	MakeTransparent(framePanel, EGRSchemeColourSurface::LABEL_SHADOW);
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::EDITOR, RGBAb(192, 192, 192));
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::EDIT_TEXT, RGBAb(0, 0, 0));
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::COLLAPSER_TITLE_DEPTH_EVEN, RGBAb(255, 240, 240));
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::COLLAPSER_TITLE_DEPTH_ODD, RGBAb(240, 255, 240));
	framePanel.Set(EGRSchemeColourSurface::COLLAPSER_TITLE_DEPTH_EVEN, RGBAb(64, 64, 64, 255), EGRColourSpec::ForAllFocusedStates);
	framePanel.Set(EGRSchemeColourSurface::COLLAPSER_TITLE_DEPTH_ODD, RGBAb(64, 64, 64, 255), EGRColourSpec::ForAllFocusedStates);
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::COLLAPSER_TITLE_TEXT, RGBAb(0, 0, 0, 255));
	MakeTransparent(framePanel, EGRSchemeColourSurface::COLLAPSER_TITLE_SHADOW);
	SetUniformColourForAllRenderStates(framePanel, EGRSchemeColourSurface::VALUE_TEXT, RGBAb(0, 0, 0, 255));
	MakeTransparent(framePanel, EGRSchemeColourSurface::BUTTON_IMAGE_FOG);
	framePanel.Set(EGRSchemeColourSurface::BUTTON_IMAGE_FOG, RGBAb(192, 192, 192, 32), GRWidgetRenderState(0, 1, 0));
	framePanel.Set(EGRSchemeColourSurface::BUTTON_IMAGE_FOG, RGBAb(192, 192, 192, 48), GRWidgetRenderState(0, 0, 1));
	framePanel.Set(EGRSchemeColourSurface::BUTTON_IMAGE_FOG, RGBAb(192, 192, 192, 64), GRWidgetRenderState(0, 1, 1));

	frame.Panel().Set(EGRSchemeColourSurface::BACKGROUND, RGBAb(255, 0, 0, 0), EGRColourSpec::ForAllRenderStates);
}

struct LoadEvents : Rococo::Imaging::IImageLoadEvents
{
	Vec2i span = { 0,0 };

	void OnError(const char* message) override
	{
		Throw(0, "%s", message);
	}

	void OnRGBAImage(const Vec2i& span, const RGBAb* data) override
	{
		UNUSED(data);
		this->span = span;
	}

	void OnAlphaImage(const Vec2i& span, const uint8* data) override
	{
		UNUSED(span);
		UNUSED(data);
		Throw(0, "OnAlphaImage: alphas not accepted");
	}
};

// Maps the image macros used by GR widgets (such as the collapser) to content paths, as the GDI and mplat custodians do
static cstr ResolveImageMacro(cstr imagePath)
{
	static const struct { cstr macro; cstr pingPath; } macros[] =
	{
		{ "$(COLLAPSER_EXPAND)", "!textures/toolbars/MAT/expanded.tif" },
		{ "$(COLLAPSER_COLLAPSE)", "!textures/toolbars/MAT/collapsed.tif" },
		{ "$(COLLAPSER_ELEMENT_EXPAND)", "!textures/toolbars/MAT/expanded.tif" },
		{ "$(COLLAPSER_ELEMENT_INLINE)", "!textures/toolbars/MAT/collapsed.tif" },
	};

	for (auto& m : macros)
	{
		if (Strings::Eq(m.macro, imagePath))
		{
			return m.pingPath;
		}
	}

	return imagePath;
}

struct GRImage : IGRImageSupervisor
{
	HString imagePath;
	HString debugHint;

	GRImage(IO::IInstallation& installation, cstr debugHint, cstr imagePath)
	{
		this->debugHint = debugHint;
		this->imagePath = imagePath;

		AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(4_megabytes);
		installation.TryLoadResource(imagePath, *buffer, 256_megabytes);

		LoadEvents loadEvents;

		if (EndsWithI(imagePath, ".tif") || EndsWithI(imagePath, ".tiff"))
		{
			Imaging::DecompressTiff(loadEvents, buffer->GetData(), buffer->Length());
		}
		else if (EndsWithI(imagePath, ".jpg") || EndsWithI(imagePath, ".jpeg"))
		{
			Imaging::DecompressJPeg(loadEvents, buffer->GetData(), buffer->Length());
		}
		else
		{
			Throw(0, "Unknown image file extension");
		}

		span = loadEvents.span;
	}

	void Free() override
	{
		printf("%s %s %s\n", __FUNCTION__, debugHint.c_str(), imagePath.c_str());
		delete this;
	}

	bool Render(IGRPanel& panel, GRAlignmentFlags alignment, Vec2i spacing, bool isStretched, IGRRenderContext& rc) override
	{
		auto rect = panel.AbsRect();
		rect.left += spacing.x;
		rect.right -= spacing.x;
		rect.top += spacing.y;
		rect.bottom -= spacing.y;

		if (isStretched)
		{
			rc.DrawImageStretched(*this, rect);
			return true;
		}
		else
		{
			rc.DrawImageUnstretched(*this, rect, alignment);
			return true;
		}
	}

	Vec2i span{ 64, 64 };

	Vec2i Span() const override
	{
		return span;
	}
};

struct GRFonts : IGRFonts
{
	struct FullFontSpec
	{
		FontSpec spec;
		HString family;
	};

	std::vector<FullFontSpec> specs;

	GRFontId BindFontId(const FontSpec& desc) override
	{
		for (size_t i = 0; i < specs.size(); i++)
		{
			const auto& s = specs[i];
			if (desc.Bold == s.spec.Bold && desc.CharHeight == s.spec.CharHeight && s.spec.CharSet == desc.CharSet && s.spec.Italic == desc.Italic && s.spec.Underlined == desc.Underlined && Eq(desc.FontName, s.spec.FontName))
			{
				return (GRFontId)i;
			}
		}

		FullFontSpec newSpec = { desc, desc.FontName };
		newSpec.spec.FontName = newSpec.family; // Persist the spec.FontName pointer

		specs.push_back(newSpec);

		return (GRFontId)(specs.size() - 1);
	}

	Vec2i EvaluateMinimalSpan(GRFontId fontId, const fstring& text, Vec2i extraSpan) const override
	{
		int fontHeight = GetFontHeight(fontId);

		// Assume a fixed pitch font whose glyphs are 0.55 x the font height wide, rounded to the nearest pixel. That is close to the average glyph width of the proportional UI fonts
		int glyphWidth = (fontHeight * 11 + 10) / 20;

		// The text is UTF-8, and each code point is one glyph, however many bytes encode it
		int32 nGlyphs = 0;
		if (text.buffer != nullptr && text.length > 0)
		{
			const char* end = text.buffer + text.length;
			for (const char* p = text.buffer; p < end; nGlyphs++)
			{
				ReadUTF8CodePoint(p, end);
			}
		}

		return Vec2i{ nGlyphs * glyphWidth + extraSpan.x, fontHeight + extraSpan.y };
	}

	int GetFontHeight(GRFontId id) const override
	{
		if (id == GRFontId::NONE)
		{
			// Widgets such as the edit box use NONE for the default font. The win32 GDI host maps it to its first font, here we use the custodian's nominal 24 pixel font
			return 24;
		}

		size_t index = (size_t)id;
		if (index >= specs.size())
		{
			Throw(0, "%s: Bad GRFontId %d", __FUNCTION__, (int32)id);
		}

		int h = specs[index].spec.CharHeight;
		return h > 0 ? h : -h;
	}
};

// The interface to the platform dependent rendering of the retained GUI
struct CapturingIGRRenderContext: IGRRenderContext, IGRImages, IGRRenderContextDebugger
{
	IO::IInstallation& installation;
	GRFonts& fonts;
	AutoFree<IDynamicStringBuilder> dsb;
	StringBuilder& sb;

	int tabCount = 0;

	CapturingIGRRenderContext(IO::IInstallation& _installation, GRFonts& _fonts): 
		installation(_installation), 
		fonts(_fonts), 
		dsb(CreateDynamicStringBuilder(64_kilobytes)),
		sb(dsb->Builder())
	{
	}

	IGRRenderContextDebugger& Debugger() override
	{
		return *this;
	}

	void BeginRenderRecursive(IGRPanelSupervisor& panel, const GuiRect& clipRect, bool isRenderingFirstLayer, int64 focusId) override
	{
		Tab();

		sb << "BeginRenderRecursive " << panel.Id() << " [";
		AppendPrintable(panel.Desc());
		sb << "] ";
		AppendRect(clipRect);
		sb << " " << (isRenderingFirstLayer ? "rendering-first-layer" : "not-rendering-first-layer");
		sb << " focus: ";
		sb << focusId;
		sb << "\n";

		tabCount++;
	}

	void EndRenderRecursive(IGRPanelSupervisor& panel) override
	{
		tabCount--;
		Tab();
		sb << "EndRenderRecursive " << panel.Id() << " [";
		AppendPrintable(panel.Desc());
		sb << "]\n";
	}

	void TakesSnapshotRecursive(IGRPanelSupervisor& panel)
	{
		tabCount++;

		Tab();
		sb << "Panel " << panel.Id() << " [";
		AppendPrintable(panel.Desc());
		sb << "] ";
		AppendRect(panel.AbsRect());
		sb << ": ";
		panel.AppendDebugInfo(sb);

		auto* pS = panel.GetAssociatedSExpression();
		if (pS)
		{
			cr_sex s = *pS;
			sb.AppendFormat(", cr_sex %d %d to %d %d", s.Start().y, s.Start().x, s.End().y, s.End().x);
		}

		auto& widget = panel.Widget();

		sb << ", w: " << widget.GetImplementationTypeName();

		auto* wd = Cast<IGRWidgetDebugger>(widget);
		if (wd)
		{
			wd->AppendToDebugger(sb);
		}

		sb << "\n";

		int i = 0;
		for (;;i++)
		{
			auto* child = panel.GetChild(i);
			auto* superChild = static_cast<IGRPanelSupervisor*>(child);
			if (!superChild)
			{
				break;
			}

			TakesSnapshotRecursive(*superChild);
		}

		tabCount--;
	}

	void TakeSnapshot(const char* snapShotName, IGRPanelSupervisor& panel) override
	{
		if (!s_log.IsEnabled(ELogSection::Snapshots))
		{
			return;
		}

		Tab();
		sb << "Snapshot: ";
		AppendPrintable(snapShotName);
		sb << "\n";
		TakesSnapshotRecursive(panel);
	}

	// The caller will grab the reference to the image and is responsible for calling IGRImage->Free() when the image is no longer used.
	// The debug hint may be used in error message to help narrow down the source of the error. The error message will typically display the imagePath
	IGRImageSupervisor* CreateImageFromPath(cstr debugHint, cstr imagePath) override
	{
		printf_s("%s. %s %s\n", __FUNCTION__, debugHint, imagePath);

		try
		{
			GRImage* i = new GRImage(installation, debugHint, ResolveImageMacro(imagePath));
			printf("Image size: %d %d\n", i->span.x, i->span.y);
			return i;
		}
		catch (IException& e)
		{
			Throw(e.ErrorCode(), "Error %s loading image %s %s", e.Message(), debugHint, imagePath);
		}
		catch (...)
		{
			fprintf_s(stderr, "Error, unknown exception loading image %s %s", debugHint, imagePath);
			throw;
		}
	}
	

	int frameCount = 0;

	void AdvanceFrame()
	{
		frameCount++;
		sb.Clear();
	}

	void Tab()
	{
		if (tabCount > 0)
		{
			int i = tabCount;
			while (i > 0)
			{
				i--;
				sb << "  ";
			}
		}
	}

	Vec2i cursorHoverPoint{ 1075, 1243 };

	void SetCursorHoverPoint(Vec2i p)
	{
		cursorHoverPoint = p;
	}

	// Get some kind of hover point for the cursor
	Vec2i CursorHoverPoint() const override
	{
		return cursorHoverPoint;
	}

	// It is up to the renderer to decide if a panel is hovered.
	bool IsHovered(IGRPanel& panel) const override
	{
		return IsPointInRect(cursorHoverPoint, panel.AbsRect());
	}

	GuiRect screenDimensions { 0, 0, 1920, 1080 };

	void SetScreenDimensions(const GuiRect& screenDimensions)
	{
		this->screenDimensions = screenDimensions;
	}

	// Get the screen dimensions
	GuiRect ScreenDimensions() const override
	{
		return screenDimensions;
	}

	// Appends text with control characters (and DEL) replaced by '?', so that every log record stays on one readable line
	void AppendPrintable(cstr text)
	{
		if (text == nullptr)
		{
			sb << "<null>";
			return;
		}

		char chunk[128];
		size_t len = 0;

		for (cstr p = text; *p != 0; p++)
		{
			char c = *p;
			chunk[len++] = ((c >= 0 && c < 32) || c == 127) ? '?' : c;

			if (len == sizeof(chunk) - 1)
			{
				chunk[len] = 0;
				sb << chunk;
				len = 0;
			}
		}

		chunk[len] = 0;
		sb << chunk;
	}

	void AppendRect(const GuiRect& r)
	{
		sb.AppendFormat("%d %d %d %d", r.left, r.top, r.right, r.bottom);
	}

	void AppendColour(RGBAb colour)
	{
		sb.AppendFormat("0x%08.8X", *(int*)&colour);
	}

	/* heading: 0 = N, E = 90 etc */
	void DrawDirectionArrow(const GuiRect& absRect, RGBAb colour, Degrees heading) override
	{
		Tab();

		sb << "DrawArrow ";
		AppendRect(absRect);
		sb << ", #";
		AppendColour(colour);
		sb.AppendFormat(", heading %.2f degrees\n", heading.degrees);
	}

	void DrawLine(Vec2i start, Vec2i end, RGBAb colour) override
	{
		Tab();
		sb.AppendFormat("DrawLine %d %d to %d %d, #", start.x, start.y, end.x, end.y);
		AppendColour(colour);
		sb << "\n";
	}

	void DrawImageStretched(IGRImage& image, const GuiRect& absRect) override
	{
		Tab();

		auto& grImage = static_cast<GRImage&>(image);

		sb << "DrawImageStretched ";
		AppendPrintable(grImage.debugHint.c_str());
		sb << " ";
		AppendPrintable(grImage.imagePath.c_str());
		sb.AppendFormat(" span %d %d @", grImage.span.x, grImage.span.y);
		AppendRect(absRect);
		sb << "\n";
	}

	// Appends the alignment flags as space separated words, or 'none', with no leading or trailing space
	void AppendAlignment(GRAlignmentFlags flags)
	{
		struct FlagName
		{
			EGRAlignment flag;
			cstr name;
		};

		static const FlagName names[] =
		{
			{ EGRAlignment::Left, "left" },
			{ EGRAlignment::Right, "right" },
			{ EGRAlignment::Top, "top" },
			{ EGRAlignment::Bottom, "bottom" },
			{ EGRAlignment::AutoFonts, "auto-fonts" },
			{ EGRAlignment::DrawAlignmentEdge, "draw-alignment-edge" }
		};

		bool isFirst = true;

		for (auto& n : names)
		{
			if (flags.HasSomeFlags(n.flag))
			{
				if (!isFirst)
				{
					sb << " ";
				}

				sb << n.name;
				isFirst = false;
			}
		}

		if (isFirst)
		{
			sb << "none";
		}
	}

	void DrawImageUnstretched(IGRImage& image, const GuiRect& absRect, GRAlignmentFlags alignment) override
	{
		Tab();

		auto& grImage = static_cast<GRImage&>(image);

		sb << "DrawImageUnstretched ";
		AppendPrintable(grImage.debugHint.c_str());
		sb << " ";
		AppendPrintable(grImage.imagePath.c_str());
		sb.AppendFormat(" span %d %d @", grImage.span.x, grImage.span.y);
		AppendRect(absRect);
		sb << ", align ";
		AppendAlignment(alignment);
		sb << "\n";
	}

	void AppendRectStyle(EGRRectStyle style)
	{
		switch (style)
		{
		case EGRRectStyle::SHARP:
			sb << "SHARP";
			break;
		case EGRRectStyle::ROUNDED:
			sb << "ROUNDED";
			break;
		case EGRRectStyle::ROUNDED_WITH_BLUR:
			sb << "ROUNDED_WITH_BLUR";
			break;
		default:
			Throw(0, "Bad rect style %d", (int)style);
		}
	}

	void DrawRect(const GuiRect& absRect, RGBAb colour, EGRRectStyle rectStyle = EGRRectStyle::SHARP, int cornerRadius = 4) override
	{
		Tab();

		sb << "DrawRect ";
		AppendRect(absRect);
		sb << ", #";
		AppendColour(colour);
		sb << ", ";
		AppendRectStyle(rectStyle);
		sb << " ";
		sb << cornerRadius;
		sb << "\n";
	}

	void DrawRectEdge(const GuiRect& absRect, RGBAb bottomLeftColour, RGBAb topRightColour, EGRRectStyle rectStyle = EGRRectStyle::SHARP, int cornerRadius = 4) override
	{
		Tab();

		sb << "DrawRectEdge ";
		AppendRect(absRect);
		sb << ", #";
		AppendColour(bottomLeftColour);
		sb << ", #";
		AppendColour(topRightColour);
		sb << ", ";
		AppendRectStyle(rectStyle);
		sb << " ";
		sb << cornerRadius;
		sb << "\n";
	}

	// Queues an edge rect for rendering after everything else of lower priority has been rendered. Used for highlighting
	void DrawRectEdgeLast(const GuiRect& absRect, RGBAb bottomLeftColour, RGBAb topRightColour) override
	{
		Tab();

		sb << "DrawRectEdgeLast ";
		AppendRect(absRect);
		sb << ", #";
		AppendColour(bottomLeftColour);
		sb << ", #";
		AppendColour(topRightColour);
		sb << "\n";
	}

	void DrawEditableText(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour, const CaretSpec& caret) override
	{
		Tab();

		sb << "DrawEditableText " << (int32) fontId << " @";
		AppendRect(targetRect);
		sb << ", #";
		AppendColour(colour);
		sb << ", ";
		AppendAlignment(alignment);
		sb << ", ";
		sb.AppendFormat("(%d %d), ", spacing.x, spacing.y);

		// don't render the text, it may have control characters, confusing the analyst
		sb << "text item, length: " << text.length << ", caret: ";
		sb << caret.CaretPos;
		sb << "\n";
	}

	void DrawParagraph(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour) override
	{
		Tab();

		sb << "DrawParagraph " << (int32)fontId << " @";
		AppendRect(targetRect);
		sb << ", #";
		AppendColour(colour);
		sb << ", ";
		AppendAlignment(alignment);
		sb << ", ";
		sb.AppendFormat("(%d %d), ", spacing.x, spacing.y);

		// don't render the text, it may have control characters, confusing the analyst
		sb << "text item, length: " << text.length << "\n";
	}

	void DrawText(GRFontId fontId, const GuiRect& targetRect, GRAlignmentFlags alignment, Vec2i spacing, const fstring& text, RGBAb colour) override
	{
		Tab();

		sb << "DrawText " << (int32)fontId << " @";
		AppendRect(targetRect);
		sb << ", #";
		AppendColour(colour);
		sb << ", ";
		AppendAlignment(alignment);
		sb << ", ";
		sb.AppendFormat("(%d %d), ", spacing.x, spacing.y);

		// don't render the text, it may have control characters, confusing the analyst
		sb << "text item, length: " << text.length << "\n";
	}

	void DrawTriangles(const GRTriangle* triangles, size_t nTriangles) override
	{
		Tab();

		sb << "DrawTriangles " << nTriangles;

		for (size_t i = 0; i < nTriangles; i++)
		{
			auto& t = triangles[i];
			sb << " (";
			sb << t.a.position.x << "," << t.a.position.y << " ";
			sb << t.b.position.x << "," << t.b.position.y << " ";
			sb << t.c.position.x << "," << t.c.position.y << ")";
		}

		sb << "\n";
	}

	// Causes all render operations to complete
	void Flush() override
	{
		Tab();
		sb << "Flush\n";
	}

	GuiRect scissors{ 0,0,0,0 };

	void EnableScissors(const GuiRect& scissorRect) override
	{
		Tab();
		sb << "Scissors: ";
		AppendRect(scissorRect);
		sb << "\n";

		scissors = scissorRect;
	}

	void DisableScissors() override
	{
		Tab();
		sb << "~Scissors\n";
		scissors = { 0,0,0,0 };
	}

	bool TryGetScissorRect(OUT GuiRect& scissorRect) const override
	{
		scissorRect = scissors;

		if (scissors.left != 0 || scissors.right != 0 || scissors.top != 0 || scissors.bottom != 0)
		{
			return true;
		}
		
		return false;
	}

	// Called by CmdLineFocusRenderer in place of drawing the focus overlay. Emits one line with the focus parameters.
	void LogFocusOverlay(IGRPanel& panel, const GuiRect& clipRect)
	{
		Tab();
		sb << "FocusOverlay " << panel.Id() << " [";
		AppendPrintable(panel.Desc());
		sb << "] rect ";
		AppendRect(panel.AbsRect());
		sb << ", clip ";
		AppendRect(clipRect);
		sb << ", style ";
		AppendRectStyle(panel.RectStyle());
		sb << ", radius " << panel.CornerRadius();
		sb << ", w: ";
		AppendPrintable(panel.Widget().GetImplementationTypeName());
		sb << "\n";
	}

	IGRFonts& Fonts() override
	{
		return fonts;
	}

	IGRImages& Images() override
	{
		return *this;
	}
};

// Replaces GetDefaultFocusRenderer() in the command line app: rather than drawing a highlight over the focused panel it logs the focus parameters
struct CmdLineFocusRenderer : IGRSystemSubRenderer
{
	CapturingIGRRenderContext& logger;

	CmdLineFocusRenderer(CapturingIGRRenderContext& _logger) : logger(_logger)
	{
	}

	void Render(IGRPanel& panel, IGRRenderContext& g, const GuiRect& clipRect) override
	{
		UNUSED(g);
		logger.LogFocusOverlay(panel, clipRect);
	}
};

struct GRCustodian: IGRCustodianSupervisor
{
	IO::IInstallation& installation;
	GRCustodian(IO::IInstallation& _installation) : installation(_installation)
	{

	}

	// No control handled the key press
	void AlertNoActionForKey() override
	{
		fprintf_s(stderr, "%s\n", __FUNCTION__);
	}

	IGRImageSupervisor* CreateImageFromPath(cstr debugHint, cstr imagePath) override
	{
		printf_s("%s. %s %s\n", __FUNCTION__, debugHint, imagePath);

		try
		{
			GRImage* i = new GRImage(installation, debugHint, ResolveImageMacro(imagePath));
			return i;
		}
		catch(IException& e)
		{
			Throw(e.ErrorCode(), "Error %s loading image %s %s", e.Message(), debugHint, imagePath);
		}
		catch (...)
		{
			fprintf_s(stderr, "Error, unknown exception loading image %s %s", debugHint, imagePath);
			throw;
		}
	}

	HString lastKnownControlType;

	cstr GetLastKnownControlType() const override
	{
		return lastKnownControlType.length() == 0 ? "<unknown>" : lastKnownControlType;
	}

	std::vector<char> copyAndPasteBuffer;

	// Takes a platform interpreted key event and translates to an editor delta event, as the win32 GDI custodian does
	EGREventRouting TranslateToEditor(const GRKeyEvent& keyEvent, IGREditorMicromanager& manager) override
	{
		Strings::CharBuilder builder(copyAndPasteBuffer);
		return Gui::TranslateToEditor(Owner(), keyEvent, manager, builder);
	}

	// Given a font id and text string, uses the platform font definition to determine the minimam span containing it.
	Vec2i EvaluateMinimalSpan(GRFontId fontId, const fstring& text, Vec2i extraSpan) const override
	{
		// Delegate to the fonts, so that the custodian and IGRFonts agree on the span of a string
		return fonts.EvaluateMinimalSpan(fontId, text, extraSpan);
	}

	Windows::IWindow& Owner() override
	{
		static Windows::IWindow& none = Windows::NoParent();
		return none;
	}

	// Implementation specific error handling. Further in the Rococo libs we just throw an exception,
	// but not everyone likes exceptions. Generally the error handler should invoke a breakpoint, issue a report and terminate the app.
	void RaiseError(const Rococo::Sex::ISExpression* associatedSExpression, EGRErrorCode code, cstr function, cstr format, ...) override
	{
		fprintf(stderr, "%s: %s code %d", __FUNCTION__, function, code);

		if (associatedSExpression)
		{
			cr_sex s = *associatedSExpression;
			fprintf_s(stderr, "%s line %d pos %d to line %d pos %d\n", s.Tree().Source().Name(), s.Start().y, s.Start().x, s.End().y, s.End().x);
		}

		char msg[1024];
		va_list args;
		va_start(args, format);
		SafeVFormat(msg, sizeof msg, format, args);
		va_end(args);

		Throw(0, "%s", msg);
	}

	GRFonts fonts;

	IGRFonts& Fonts() override
	{
		return fonts;
	}

	void OnFocusChanged(IGRPanel* srcPanel) override
	{
		s_log.Line(ELogSection::Focus, "Focus %lld [%s]", srcPanel ? srcPanel->Id() : -1, srcPanel ? srcPanel->Desc() : "<null>");
	}

	// Set the zoom level for the user-interface. The value is clamped between 1 and 100

	float zoomLevel = 1.0f;

	void SetUIZoom(float zoomLevel) override
	{
		printf_s("%s: oldZoom: %f, targetZoom: %f,", __FUNCTION__, this->zoomLevel, zoomLevel);
		this->zoomLevel = clamp(zoomLevel, 1.0f, 100.0f);
		printf_s("%s: newZoom: %f\n", __FUNCTION__, this->zoomLevel);
	}

	float ZoomLevel() const override
	{
		return zoomLevel;
	}

	// Converts padding values according to the known render scales mapping pixel sizes to absolute co-ordinates.
	GRAnchorPadding Scale(GRAnchorPadding pixelPadding) override
	{
		// pass-through, no scaling
		return GRAnchorPadding{ pixelPadding.left, pixelPadding.top, pixelPadding.right, pixelPadding.bottom };
	}

	// Logs info to the custodian. The higher the log level the lower the priority. Each message becomes one line in the Info section
	void Log(const char* format, ...) override
	{
		char msg[1024];
		va_list args;
		va_start(args, format);
		SafeVFormat(msg, sizeof msg, format, args);
		va_end(args);

		size_t len = strlen(msg);
		while (len > 0 && (msg[len - 1] == '\n' || msg[len - 1] == '\r'))
		{
			msg[--len] = 0;
		}

		s_log.Line(ELogSection::Info, "Custodian: %s", msg);
	}

	void Free() override
	{
		delete this;
	}
};

struct GRMainFrameWindow: IEventCallback<GreatSex::LoadFrameException>
{
	AutoFree<IGRSystemSupervisor> grSystem;
	AutoFree<GRCustodian> grCustodian;
	AutoFree<IO::IOSSupervisor> os;
	AutoFree<IO::IInstallationSupervisor> installation;

	GRMainFrameWindow(GRConfig& config)
	{
		os = IO::GetIOS();
		installation = IO::CreateInstallation(L"content.indicator.txt", *os);

		grCustodian = new GRCustodian(*installation);
		grSystem = CreateGRSystem(config, *grCustodian);
	}

	bool LoadFrame(const char* sexmlFile, IGRWidgetMainFrame& frame, IEventCallback<GreatSex::IGreatSexGenerator>& onGenerate)
	{
		return GreatSex::LoadFrame(*installation, Memory::CheckedAllocator(), sexmlFile, frame, onGenerate, *this);
	}

	void OnEvent(GreatSex::LoadFrameException& ex)
	{
		char fullMsg[1024];
		SafeFormat(fullMsg, "%s: %s. In %s line %d pos %d to line %d pos %d\n", __FUNCTION__, ex.message, ex.filename, ex.startPos.y, ex.startPos.x, ex.endPos.y, ex.endPos.y);
		Throw(ex.errorCode, "%s", fullMsg);
	}
};

const char* textSexml = "!tests/greatsex.test.sexml";

// Depth first search for the first panel whose description matches desc. Returns nullptr if there is none.
IGRPanel* FindPanelByDesc(IGRPanel& panel, cstr desc)
{
	if (Eq(panel.Desc(), desc))
	{
		return &panel;
	}

	for (int32 i = 0; ; i++)
	{
		auto* child = panel.GetChild(i);
		if (!child)
		{
			return nullptr;
		}

		auto* match = FindPanelByDesc(*child, desc);
		if (match)
		{
			return match;
		}
	}
}

// Renders all frames once and prints the render log if the Frames section is enabled
void RenderAndLogFrame(IGRSystem& gr, CapturingIGRRenderContext& rc)
{
	rc.AdvanceFrame();
	gr.RenderAllFrames(rc);

	fstring txt = *rc.sb;

	if (s_log.IsEnabled(ELogSection::Frames))
	{
		printf_s("Start-Of-Frame %d\n", rc.frameCount);
		printf_s("%s", txt.buffer);
		printf_s("End-Of-Frame %d\n", rc.frameCount);
	}
	else if (s_log.IsEnabled(ELogSection::Snapshots))
	{
		// Print only the snapshots: each 'Snapshot:' line and the more deeply indented 'Panel' lines that follow it
		int snapshotIndent = -1;

		cstr line = txt.buffer;
		while (*line != 0)
		{
			cstr end = strchr(line, '\n');
			if (!end) end = line + strlen(line);

			int indent = 0;
			while (line[indent] == ' ') indent++;

			if (StartsWith(line + indent, "Snapshot:"))
			{
				snapshotIndent = indent;
			}
			else if (snapshotIndent >= 0 && !(indent > snapshotIndent && StartsWith(line + indent, "Panel ")))
			{
				snapshotIndent = -1;
			}

			if (snapshotIndent >= 0)
			{
				printf_s("%.*s\n", (int)(end - line), line);
			}

			line = *end == '\n' ? end + 1 : end;
		}
	}
}

// If focusPanelDesc is not null, the first panel with that description is given focus before the first frame is rendered
void TestGreatSexCmdLine(GRMainFrameWindow& client, IGRSystem& gr, CapturingIGRRenderContext& rc, int maxFrames, const char* sexmlFilePath, cstr focusPanelDesc)
{
	GRIdWidget mainFrame{ "Main-Frame" };
	auto& frame = gr.BindFrame(mainFrame);

	frame.MenuBar().Panel().Parent()->SetCollapsed(true);

	auto& scheme = gr.Root().Scheme();
	SetSchemeColours_ThemeGrey(scheme);
	UseTestColourScheme(frame);

	struct : IEventCallback<GreatSex::IGreatSexGenerator>
	{
		void OnEvent(GreatSex::IGreatSexGenerator& generator) override
		{
			GreatSex::AddTestOptions(generator);
		}
	} onConstruct;

	client.LoadFrame(sexmlFilePath, frame, onConstruct);

	if (focusPanelDesc)
	{
		auto* focusPanel = FindPanelByDesc(frame.Panel(), focusPanelDesc);
		if (!focusPanel)
		{
			Throw(0, "%s: no panel with description '%s' in %s", __FUNCTION__, focusPanelDesc, sexmlFilePath);
		}

		gr.SetFocus(focusPanel->Id());
	}

	for (int i = 0; i < maxFrames; i++)
	{
		RenderAndLogFrame(gr, rc);
	}
}

void RunTest(Rococo::Function<void(IGRSystem& system)> f)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);
	f.Invoke(*mainWindow.grSystem);
}

// Runs a test that builds widgets in code and renders them with the capturing render context. The render log is discarded, the test checks rects itself
void RunLayoutTest(cstr testName, Rococo::Function<void(IGRSystem& system, IGRRenderContext& rc)> f)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);
	rc.AdvanceFrame();
	f.Invoke(*mainWindow.grSystem, rc);
	s_log.Line(ELogSection::Info, "%s: passed", testName);
}

struct PanelRectRecord
{
	int64 id;
	GuiRect rect;
};

static void AppendPanelRects(IGRPanel& panel, std::vector<PanelRectRecord>& records)
{
	records.push_back({ panel.Id(), panel.AbsRect() });

	for (int32 i = 0; ; i++)
	{
		auto* child = panel.GetChild(i);
		if (!child)
		{
			return;
		}

		AppendPanelRects(*child, records);
	}
}

// The debug text of every panel and widget under the panel, without the render log
static HString SnapshotText(CapturingIGRRenderContext& rc, IGRPanel& panel)
{
	rc.sb.Clear();
	rc.TakesSnapshotRecursive(static_cast<IGRPanelSupervisor&>(panel));
	fstring snapshot = *rc.sb;
	HString text(snapshot.buffer);
	rc.sb.Clear();
	return text;
}

// Throws with the first differing line if the two snapshots differ
static void ExpectSameSnapshots(cstr first, cstr second)
{
	cstr a = first;
	cstr b = second;
	int lineNumber = 1;

	for (;;)
	{
		cstr endA = strchr(a, '\n');
		cstr endB = strchr(b, '\n');
		size_t lenA = endA ? (size_t)(endA - a) : strlen(a);
		size_t lenB = endB ? (size_t)(endB - b) : strlen(b);

		if (lenA != lenB || strncmp(a, b, lenA) != 0)
		{
			Throw(0, "Snapshot line %d differs between the first and second frame:\nframe 1: %.*s\nframe 2: %.*s", lineNumber, (int)lenA, a, (int)lenB, b);
		}

		if (!endA || !endB)
		{
			return;
		}

		a = endA + 1;
		b = endB + 1;
		lineNumber++;
	}
}

// Lays out the sexml twice and throws if any panel rect differs between the two frames, i.e. if layout needs more than one frame to settle
void RunGreatSexSettleTest(cstr sexmlFilePath)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);

	auto& gr = *mainWindow.grSystem;

	GRIdWidget mainFrame{ "Main-Frame" };
	auto& frame = gr.BindFrame(mainFrame);
	frame.MenuBar().Panel().Parent()->SetCollapsed(true);

	SetSchemeColours_ThemeGrey(gr.Root().Scheme());
	UseTestColourScheme(frame);

	struct : IEventCallback<GreatSex::IGreatSexGenerator>
	{
		void OnEvent(GreatSex::IGreatSexGenerator& generator) override
		{
			GreatSex::AddTestOptions(generator);
		}
	} onConstruct;

	if (!mainWindow.LoadFrame(sexmlFilePath, frame, onConstruct))
	{
		Throw(0, "%s: could not load %s", __FUNCTION__, sexmlFilePath);
	}

	std::vector<PanelRectRecord> firstFrame;
	std::vector<PanelRectRecord> secondFrame;

	rc.AdvanceFrame();
	gr.RenderAllFrames(rc);
	AppendPanelRects(frame.Panel(), firstFrame);
	HString firstSnapshot = SnapshotText(rc, frame.Panel());

	rc.AdvanceFrame();
	gr.RenderAllFrames(rc);
	AppendPanelRects(frame.Panel(), secondFrame);
	HString secondSnapshot = SnapshotText(rc, frame.Panel());

	if (firstFrame.size() != secondFrame.size())
	{
		Throw(0, "%s: panel count changed from %llu to %llu between the first and second frame", __FUNCTION__, (uint64) firstFrame.size(), (uint64) secondFrame.size());
	}

	for (size_t i = 0; i < firstFrame.size(); i++)
	{
		const auto& a = firstFrame[i];
		const auto& b = secondFrame[i];
		if (a.id != b.id || a.rect.left != b.rect.left || a.rect.top != b.rect.top || a.rect.right != b.rect.right || a.rect.bottom != b.rect.bottom)
		{
			Throw(0, "%s: panel %lld rect %d %d %d %d in the first frame became %d %d %d %d in the second", __FUNCTION__, a.id, a.rect.left, a.rect.top, a.rect.right, a.rect.bottom, b.rect.left, b.rect.top, b.rect.right, b.rect.bottom);
		}
	}

	// Widget state must settle in the first frame too, e.g. a viewport must know the height of its domain before it decides whether to show its scroller
	ExpectSameSnapshots(firstSnapshot, secondSnapshot);

	s_log.Line(ELogSection::Info, "RunGreatSexSettleTest: passed, %llu panels settled in one frame", (uint64) firstFrame.size());
}

void RunGreatSexTest(cstr sexmlFilePath, int frameCount)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);
	
	TestGreatSexCmdLine(mainWindow, *mainWindow.grSystem, rc, frameCount, sexmlFilePath, nullptr);
}

void RunGreatSexFocusTest(cstr sexmlFilePath, cstr focusPanelDesc, int frameCount)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);

	TestGreatSexCmdLine(mainWindow, *mainWindow.grSystem, rc, frameCount, sexmlFilePath, focusPanelDesc);
}

// Connects the input driver to the main window and the capturing render context
struct CmdLineInputHost : IGRInputHost
{
	GRMainFrameWindow& window;
	CapturingIGRRenderContext& rc;
	IGRPanel* searchRoot = nullptr;

	CmdLineInputHost(GRMainFrameWindow& _window, CapturingIGRRenderContext& _rc) : window(_window), rc(_rc)
	{
	}

	IGRSystemSupervisor& GR() override
	{
		return *window.grSystem;
	}

	IGRCmdLineLog& Log() override
	{
		return s_log;
	}

	IGRPanel& SearchRoot() override
	{
		if (!searchRoot)
		{
			Throw(0, "%s: no search root was set for panel selectors", __ROCOCO_FUNCTION__);
		}

		return *searchRoot;
	}

	void RenderFrame() override
	{
		RenderAndLogFrame(*window.grSystem, rc);
	}

	void Snapshot(cstr name) override
	{
		if (!s_log.IsEnabled(ELogSection::Snapshots))
		{
			return;
		}

		// The render log of the last frame has been printed already, so the builder can be reused
		rc.sb.Clear();
		rc.TakeSnapshot(name, static_cast<IGRPanelSupervisor&>(SearchRoot()));
		fstring txt = *rc.sb;
		printf_s("%s", txt.buffer);
		rc.sb.Clear();
	}

	void SetCursorHoverPoint(Vec2i pos) override
	{
		rc.SetCursorHoverPoint(pos);
	}

	Vec2i CursorHoverPoint() const override
	{
		return rc.CursorHoverPoint();
	}
};

// Runs a test that builds widgets in code and drives them with injected input. The frame log is printed only if the Frames section is enabled
void RunInputTest(cstr testName, Rococo::Function<void(IGRSystem& gr, IGRInputDriver& driver)> f)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);

	s_log.Line(ELogSection::Info, "%s: start", testName);

	CmdLineInputHost host(mainWindow, rc);
	AutoFree<IGRInputDriver> driver = CreateInputDriver(host);
	f.Invoke(*mainWindow.grSystem, *driver);

	s_log.Line(ELogSection::Info, "%s: passed", testName);
}

// Loads the sexml, gives focus to the first panel with the focus description (if not null), renders the frames, then runs the input script (if not null)
void RunGreatSexWithInput(cstr sexmlFilePath, int frameCount, cstr scriptPath, cstr focusPanelDesc)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	CmdLineFocusRenderer focusRenderer(rc);
	mainWindow.grSystem->SetFocusOverlayRenderer(&focusRenderer);

	auto& gr = *mainWindow.grSystem;

	TestGreatSexCmdLine(mainWindow, gr, rc, frameCount, sexmlFilePath, focusPanelDesc);

	if (scriptPath)
	{
		auto* frame = gr.FindFrame(GRIdWidget{ "Main-Frame" });
		if (!frame)
		{
			Throw(0, "%s: could not find the Main-Frame", __ROCOCO_FUNCTION__);
		}

		CmdLineInputHost host(mainWindow, rc);
		host.searchRoot = &frame->Panel();

		AutoFree<IGRInputDriver> driver = CreateInputDriver(host);
		RunInputScript(*driver, *mainWindow.installation, scriptPath);

		s_log.Line(ELogSection::Info, "%s: passed", scriptPath);
	}
}

void RunTests();

static void PrintUsage()
{
	printf_s(
		"Usage: rococo.gr.cmd-line.test [options]\n"
		"  With no options the built-in tests are run.\n"
		"  --tests              Run the built-in tests. This is the default if no sexml file is given\n"
		"  --sexml <path>       Load a greatsex sexml file and render it. A ! prefix means the content folder, e.g. !tests/greatsex.test.sexml\n"
		"  --frames <n>         Number of frames to render after loading the sexml, before any script runs (default 3, or 1 with --script)\n"
		"  --script <path>      Run an input script against the loaded sexml. Requires --sexml\n"
		"  --focus <desc>       Focus the first panel with the description before the first frame. Requires --sexml\n"
		"  --quiet              Do not print the per frame render logs or snapshots\n"
		"  --log <sections>     Comma separated list of the log sections to print, from:\n"
		"                       frames, snapshots, input, events, focus, asserts, info, all, none. The default is all\n"
		"  --help               Print this message\n"
		"Input script commands, one S-expression each. A point is x y, or (At \"selector\") for a panel centre, or (At \"selector\" dx dy) from its top left:\n"
		"  (MoveTo point) (Click [point]) (LeftDown) (LeftUp) (RightDown) (RightUp) (MiddleDown) (MiddleUp)\n"
		"  (Drag point point [steps]) (Wheel delta [point]) (Key VK_name [Ctrl] [Shift] [Alt]) (KeyDown VK_name ...) (KeyUp VK_name ...)\n"
		"  (Type \"text\") (Wait frames) (Mark \"text\") (Snapshot [\"name\"]) (Focus \"selector\")\n"
		"  (ExpectFocus \"selector\"|none) (ExpectRect \"selector\" left top right bottom)\n"
		"  (ExpectField \"selector\" key value) (ExpectFieldNot \"selector\" key value)\n"
		"  (Remember label \"selector\" key) (ExpectChanged label \"selector\" key) (ExpectUnchanged label \"selector\" key)\n"
		"A selector is a list of panel descriptions separated by /, each optionally followed by [n] for the nth match, or #id for a panel id\n"
	);
}

struct CmdLineOptions
{
	bool runTests = false;
	cstr sexmlPath = nullptr;
	int frameCount = -1;
	cstr scriptPath = nullptr;
	cstr focusDesc = nullptr;
	bool quiet = false;
	cstr logSections = nullptr;
	bool help = false;
};

// Returns false and prints the reason if the sections are not recognized
static bool TryParseLogSections(cstr sections, OUT uint32& mask)
{
	struct SectionName
	{
		cstr name;
		ELogSection section;
	};

	static const SectionName names[] =
	{
		{ "frames", ELogSection::Frames },
		{ "snapshots", ELogSection::Snapshots },
		{ "input", ELogSection::Input },
		{ "events", ELogSection::Events },
		{ "focus", ELogSection::Focus },
		{ "asserts", ELogSection::Asserts },
		{ "info", ELogSection::Info },
		{ "all", ELogSection::All },
		{ "none", ELogSection::None }
	};

	mask = 0;

	cstr p = sections;
	while (*p != 0)
	{
		cstr end = strchr(p, ',');
		if (!end) end = p + strlen(p);

		bool found = false;
		for (auto& n : names)
		{
			if (strlen(n.name) == (size_t)(end - p) && _strnicmp(n.name, p, (size_t)(end - p)) == 0)
			{
				mask |= (uint32)n.section;
				found = true;
				break;
			}
		}

		if (!found)
		{
			printf_s("Unknown log section '%.*s'\n", (int)(end - p), p);
			return false;
		}

		p = *end == ',' ? end + 1 : end;
	}

	return true;
}

// Returns false and prints the reason if the arguments are not valid
static bool TryParseArgs(int argc, char* argv[], OUT CmdLineOptions& options)
{
	for (int i = 1; i < argc; i++)
	{
		cstr arg = argv[i];

		auto nextValue = [argc, argv, &i, arg]() -> cstr
		{
			if (i + 1 >= argc)
			{
				printf_s("Option %s needs a value\n", arg);
				return nullptr;
			}
			return argv[++i];
		};

		if (Eq(arg, "--tests"))
		{
			options.runTests = true;
		}
		else if (Eq(arg, "--sexml"))
		{
			options.sexmlPath = nextValue();
			if (options.sexmlPath == nullptr) return false;
		}
		else if (Eq(arg, "--script"))
		{
			options.scriptPath = nextValue();
			if (options.scriptPath == nullptr) return false;
		}
		else if (Eq(arg, "--focus"))
		{
			options.focusDesc = nextValue();
			if (options.focusDesc == nullptr) return false;
		}
		else if (Eq(arg, "--log"))
		{
			options.logSections = nextValue();
			if (options.logSections == nullptr) return false;
		}
		else if (Eq(arg, "--frames"))
		{
			cstr value = nextValue();
			if (!value) return false;

			char* end = nullptr;
			long n = strtol(value, &end, 10);
			if (end == value || *end != 0 || n < 0 || n > 100000)
			{
				printf_s("--frames expects a number from 0 to 100000, not '%s'\n", value);
				return false;
			}
			options.frameCount = (int)n;
		}
		else if (Eq(arg, "--quiet"))
		{
			options.quiet = true;
		}
		else if (Eq(arg, "--help") || Eq(arg, "-h") || Eq(arg, "/?"))
		{
			options.help = true;
		}
		else
		{
			printf_s("Unknown argument '%s'\n", arg);
			return false;
		}
	}

	if (!options.sexmlPath && (options.scriptPath || options.focusDesc || options.frameCount >= 0))
	{
		printf_s("--script, --focus and --frames need a --sexml file\n");
		return false;
	}

	if (!options.sexmlPath)
	{
		options.runTests = true;
	}

	return true;
}

int mainProtected(int argc, char* argv[])
{
	CmdLineOptions options;
	if (!TryParseArgs(argc, argv, OUT options))
	{
		PrintUsage();
		return 2;
	}

	if (options.help)
	{
		PrintUsage();
		return 0;
	}

	if (options.logSections)
	{
		if (!TryParseLogSections(options.logSections, OUT s_log.enabledSections))
		{
			PrintUsage();
			return 2;
		}
	}

	if (options.quiet)
	{
		s_log.enabledSections &= ~((uint32)ELogSection::Frames | (uint32)ELogSection::Snapshots);
	}

	if (options.runTests)
	{
		RunTests();
	}

	if (options.sexmlPath)
	{
		int frameCount = options.frameCount >= 0 ? options.frameCount : (options.scriptPath ? 1 : 3);
		RunGreatSexWithInput(options.sexmlPath, frameCount, options.scriptPath, options.focusDesc);
	}

	return 0;
}

int main(int argc, char* argv[])
{
	try
	{
		Rococo::OS::SetBreakPoints(OS::Flags::BreakFlag_All);
		int result = mainProtected(argc, argv);
		return result;
	}
	catch (IException& ex)
	{
		char msg[256];

		if (ex.ErrorCode() != 0)
		{
			OS::FormatErrorMessage(msg, sizeof msg, ex.ErrorCode());
			puts(msg);
			puts("\n");
		}

		printf_s("%s\n", ex.Message());
		fprintf_s(stderr, "%s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}