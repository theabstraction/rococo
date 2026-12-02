#include <rococo.gui.retained.ex.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <cstdio>
#include <stdarg.h>
#include <sexy.types.h>
#include <rococo.strings.h>
#include <rococo.imaging.h>
#include <rococo.maths.h>
#include <rococo.great.sex.h>
#include <unordered_map>
#include <vector>
#include <rococo.functional.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Imaging;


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
		// assume fonts are square (fontHeight by fontHeight)
		return Vec2i{ text.length * fontHeight + extraSpan.x, fontHeight + extraSpan.y };
	}

	int GetFontHeight(GRFontId id) const override
	{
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

		sb << "BeginRenderRecursive " << panel.Id() << " [" << panel.Desc() << "] ";
		AppendRect(clipRect);
		sb << " " << (isRenderingFirstLayer ? "rendering-first-layer" : "not-rendering-first-layer");
		sb << " focus: ";
		sb << focusId;

		tabCount++;
	}

	void EndRenderRecursive(IGRPanelSupervisor& panel) override
	{
		Tab();
		tabCount--;
		sb << "EndRenderRecursive " << panel.Id() << " [" << panel.Desc() << "]\n";
	}

	void TakesSnapshotRecursive(IGRPanelSupervisor& panel)
	{
		tabCount++;

		Tab();
		sb << "Panel " << panel.Id() << " [" << panel.Desc() << "] ";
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
		Tab();
		sb << "Snapshot: " << snapShotName << "\n";
		TakesSnapshotRecursive(panel);
	}

	// The caller will grab the reference to the image and is responsible for calling IGRImage->Free() when the image is no longer used.
	// The debug hint may be used in error message to help narrow down the source of the error. The error message will typically display the imagePath
	IGRImageSupervisor* CreateImageFromPath(cstr debugHint, cstr imagePath) override
	{
		printf_s("%s. %s %s\n", __FUNCTION__, debugHint, imagePath);

		try
		{
			GRImage* i = new GRImage(installation, debugHint, imagePath);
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
		sb << ", Heading %f degrees\n" << heading.degrees;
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

		sb.AppendFormat("DrawImageStretched %s %s span %d %d @", grImage.debugHint.c_str(), grImage.imagePath.c_str(), grImage.span.x, grImage.span.y);
		AppendRect(absRect);
		sb << "\n";
	}

	void AppendAlignment(GRAlignmentFlags flags)
	{
		if (flags.HasSomeFlags(EGRAlignment::Left))
		{
			sb << " left";
		}

		if (flags.HasSomeFlags(EGRAlignment::Right))
		{
			sb << " right";
		}

		if (flags.HasSomeFlags(EGRAlignment::Top))
		{
			sb << " top";
		}

		if (flags.HasSomeFlags(EGRAlignment::Bottom))
		{
			sb << " bottom";
		}

		if (flags.HasSomeFlags(EGRAlignment::AutoFonts))
		{
			sb << " auto-fonts";
		}

		if (flags.HasSomeFlags(EGRAlignment::DrawAlignmentEdge))
		{
			sb << " draw-alignment-edge";
		}
	}

	void DrawImageUnstretched(IGRImage& image, const GuiRect& absRect, GRAlignmentFlags alignment) override
	{
		Tab();

		auto& grImage = static_cast<GRImage&>(image);

		sb.AppendFormat("DrawImageStretched %s %s span %d %d, @", grImage.debugHint.c_str(), grImage.imagePath.c_str(), grImage.span.x, grImage.span.y);
		AppendRect(absRect);
		sb << "Align: ";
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
		sb << "text item, length: " << text.length << ", caret: ";
		sb << "\n";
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
		sb << "text item, length: " << text.length << ", caret: ";
		sb << "\n";
	}

	void DrawTriangles(const GRTriangle* triangles, size_t nTriangles) override
	{
		Tab();

		sb << "DrawTriangles " << nTriangles;

		for (size_t i = 0; i < nTriangles; i++)
		{
			auto& t = triangles[i];
			sb << "(";
			sb << t.a.position.x << "," << t.a.position.y << " ";
			sb << t.b.position.x << "," << t.b.position.y << " ";
			sb << t.c.position.x << "," << t.c.position.y << ") ";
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

	IGRFonts& Fonts() override
	{
		return fonts;
	}

	IGRImages& Images() override
	{
		return *this;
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
			GRImage* i = new GRImage(installation, debugHint, imagePath);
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

	// Takes a platform interpreted key event and translates to an editor delta event
	EGREventRouting TranslateToEditor(const GRKeyEvent& keyEvent, IGREditorMicromanager& manager) override
	{
		UNUSED(keyEvent);
		UNUSED(manager);
		return EGREventRouting::NextHandler;
	}

	// Given a font id and text string, uses the platform font definition to determine the minimam span containing it.
	Vec2i EvaluateMinimalSpan(GRFontId fontId, const fstring& text, Vec2i extraSpan) const override
	{
		UNUSED(fontId);
		const Vec2i charSize = { 24,24 };
		return Vec2i{ text.length * charSize.x + extraSpan.x, charSize.y + extraSpan.y };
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
		printf("%s: %lld %s\n", __FUNCTION__, srcPanel ? srcPanel->Id() : -1, srcPanel ? srcPanel->Desc() : "<null>");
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

	// Logs info to the custodian. The higher the log level the lower the priority
	void Log(const char* format, ...) override
	{
		va_list args;
		va_start(args, format);
		vprintf_s(format, args);
		va_end(args);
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

void TestGreatSexCmdLine(GRMainFrameWindow& client, IGRSystem& gr, CapturingIGRRenderContext& rc, int maxFrames, const char* sexmlFilePath)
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

	for (int i = 0; i < maxFrames; i++)
	{
		rc.AdvanceFrame();
		client.grSystem->RenderAllFrames(rc);

		fstring txt = *rc.sb;

		printf_s("Start-Of-Frame %d\n", rc.frameCount);		
		printf_s("%s", txt.buffer);
		printf_s("End-Of-Frame %d\n", rc.frameCount);
	}
}

void RunTest(Rococo::Function<void(IGRSystem& system)> f)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	mainWindow.grSystem->SetFocusOverlayRenderer(&GetDefaultFocusRenderer());
	f.Invoke(*mainWindow.grSystem);
}

void RunGreatSexTest(cstr sexmlFilePath, int frameCount)
{
	GRConfig config;
	GRMainFrameWindow mainWindow(config);
	CapturingIGRRenderContext rc(*mainWindow.installation, mainWindow.grCustodian->fonts);
	mainWindow.grSystem->SetFocusOverlayRenderer(&GetDefaultFocusRenderer());
	
	TestGreatSexCmdLine(mainWindow, *mainWindow.grSystem, rc, frameCount, sexmlFilePath);
}

void RunTests();

int mainProtected(int argc, char* argv[])
{
	UNUSED(argc);
	UNUSED(argv);

	RunTests();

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

		printf_s("%s", ex.Message());
		fprintf_s(stderr, "%s", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}