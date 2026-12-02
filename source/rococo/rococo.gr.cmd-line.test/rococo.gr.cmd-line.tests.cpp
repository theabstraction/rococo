#include <rococo.gui.retained.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <cstdio>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.great.sex.h>
#include <rococo.functional.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Sex;
using namespace Rococo::Strings;

void RunGreatSexTest(cstr sexmlFilePath, int frameCount);
void RunGreatSexFocusTest(cstr sexmlFilePath, cstr focusPanelDesc, int frameCount);
void RunGreatSexSettleTest(cstr sexmlFilePath);
void RunTest(Rococo::Function<void(IGRSystem& system)> f);
void RunLayoutTest(cstr testName, Rococo::Function<void(IGRSystem& system, IGRRenderContext& rc)> f);

void TestConstructSystem(IGRSystem& system)
{
	UNUSED(system);
}

static void ExpectRect(IGRPanel& panel, const GuiRect& expected, cstr what)
{
	GuiRect r = panel.AbsRect();
	if (r.left != expected.left || r.top != expected.top || r.right != expected.right || r.bottom != expected.bottom)
	{
		Throw(0, "%s: expected rect %d %d %d %d, but got %d %d %d %d", what, expected.left, expected.top, expected.right, expected.bottom, r.left, r.top, r.right, r.bottom);
	}
}

// Binds a frame with its title bar collapsed, so that its client area starts at the top left of the screen
static IGRWidgetDivision& PrepTestFrame(IGRSystem& gr, cstr frameName)
{
	SetSchemeColours_ThemeGrey(gr.Root().Scheme());

	auto& frame = gr.BindFrame(GRIdWidget{ frameName });
	frame.MenuBar().Panel().Parent()->SetCollapsed(true);
	return frame.ClientArea();
}

static IGRWidgetDivision& AddConstantDivision(IGRWidget& parent, Vec2i span)
{
	auto& div = CreateDivision(parent);
	div.Panel().SetConstantSpan(span);
	return div;
}

// RightToLeft right aligns the children inside the padding, keeping their order, with one gap between neighbours and no gap before the last child
void TestRightToLeftLayout(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "RightToLeft");
	auto& row = AddConstantDivision(client.Widget(), { 300, 100 });

	GRAnchorPadding padding;
	padding.left = 10;
	padding.right = 20;
	row.Panel().Set(padding).SetChildPadding(5).SetLayoutDirection(ELayoutDirection::RightToLeft);

	auto& a = AddConstantDivision(row.Widget(), { 50, 100 });
	auto& b = AddConstantDivision(row.Widget(), { 60, 100 });

	gr.RenderAllFrames(rc);

	ExpectRect(b.Panel(), { 220, 0, 280, 100 }, "RightToLeft last child");
	ExpectRect(a.Panel(), { 165, 0, 215, 100 }, "RightToLeft first child");
}

// BottomToTop mirrors RightToLeft vertically
void TestBottomToTopLayout(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "BottomToTop");
	auto& column = AddConstantDivision(client.Widget(), { 100, 300 });

	GRAnchorPadding padding;
	padding.top = 10;
	padding.bottom = 20;
	column.Panel().Set(padding).SetChildPadding(5).SetLayoutDirection(ELayoutDirection::BottomToTop);

	auto& a = AddConstantDivision(column.Widget(), { 100, 50 });
	auto& b = AddConstantDivision(column.Widget(), { 100, 60 });

	gr.RenderAllFrames(rc);

	ExpectRect(b.Panel(), { 0, 220, 100, 280 }, "BottomToTop last child");
	ExpectRect(a.Panel(), { 0, 165, 100, 215 }, "BottomToTop first child");
}

// A FitChildren panel includes the gaps between its children, so the last child does not overflow it
void TestFitIncludesChildPadding(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "FitChildPadding");
	auto& row = CreateDivision(client.Widget());

	GRAnchorPadding padding;
	padding.left = 1;
	padding.right = 2;
	row.Panel().Set(padding).SetChildPadding(4).SetLayoutDirection(ELayoutDirection::LeftToRight);
	row.Panel().SetFitChildrenHorizontally().SetConstantHeight(40);

	auto& a = AddConstantDivision(row.Widget(), { 50, 40 });
	auto& b = AddConstantDivision(row.Widget(), { 60, 40 });

	gr.RenderAllFrames(rc);

	ExpectRect(row.Panel(), { 0, 0, 117, 40 }, "Fit row");
	ExpectRect(a.Panel(), { 1, 0, 51, 40 }, "Fit row first child");
	ExpectRect(b.Panel(), { 55, 0, 115, 40 }, "Fit row last child");
}

// A FitChildren panel ignores the stale span of children that expand to it, so the result does not depend on the previous frame
void TestFitIgnoresExpandingChildren(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "FitExpanding");
	auto& column = CreateDivision(client.Widget());
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom).SetFitChildrenVertically().SetConstantWidth(100);

	AddConstantDivision(column.Widget(), { 100, 30 });

	auto& expanding = CreateDivision(column.Widget());
	expanding.Panel().SetExpandToParentVertically().SetConstantWidth(100);
	expanding.Panel().Resize({ 100, 500 }); // A stale span, as if left over from an earlier frame

	gr.RenderAllFrames(rc);

	ExpectRect(column.Panel(), { 0, 0, 100, 30 }, "Fit column with an expanding child");
}

// Pixels left over from dividing the free space go to the first expanding children, so the row is filled exactly
void TestExpandDistributesRemainder(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "ExpandRemainder");
	auto& row = AddConstantDivision(client.Widget(), { 101, 10 });
	row.Panel().SetLayoutDirection(ELayoutDirection::LeftToRight);

	auto& a = CreateDivision(row.Widget());
	a.Panel().SetExpandToParentHorizontally().SetConstantHeight(10);

	auto& b = CreateDivision(row.Widget());
	b.Panel().SetExpandToParentHorizontally().SetConstantHeight(10);

	gr.RenderAllFrames(rc);

	ExpectRect(a.Panel(), { 0, 0, 51, 10 }, "Expand remainder first child");
	ExpectRect(b.Panel(), { 51, 0, 101, 10 }, "Expand remainder last child");
}

// The splitter places its second pane after the dragger, where SetParentOffset puts it, rather than where a LeftToRight flow would
void TestSplitterSecondPaneFollowsDragger(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "Splitter");
	auto& holder = AddConstantDivision(client.Widget(), { 500, 200 });

	auto& splitter = CreateLeftToRightSplitter(holder.Widget(), 100, false);

	gr.RenderAllFrames(rc);

	ExpectRect(splitter.First().Panel(), { 0, 0, 100, 200 }, "Splitter first pane");
	ExpectRect(splitter.Second().Panel(), { 107, 0, 500, 200 }, "Splitter second pane");
}

void RunTests()
{
	RunLayoutTest("TestRightToLeftLayout", TestRightToLeftLayout);
	RunLayoutTest("TestBottomToTopLayout", TestBottomToTopLayout);
	RunLayoutTest("TestFitIncludesChildPadding", TestFitIncludesChildPadding);
	RunLayoutTest("TestFitIgnoresExpandingChildren", TestFitIgnoresExpandingChildren);
	RunLayoutTest("TestExpandDistributesRemainder", TestExpandDistributesRemainder);
	RunLayoutTest("TestSplitterSecondPaneFollowsDragger", TestSplitterSecondPaneFollowsDragger);

	// Every panel rect after the first layout must equal the rect after the second
	RunGreatSexSettleTest("!tests/greatsex.test.sexml");

	// Focus the Graphics tab, so that the CmdLineFocusRenderer emits FocusOverlay lines
	RunGreatSexFocusTest("!tests/greatsex.test.sexml", "Graphics", 1);

	RunTest(TestConstructSystem);
	RunGreatSexTest("!tests/greatsex.test.sexml", 3);
}