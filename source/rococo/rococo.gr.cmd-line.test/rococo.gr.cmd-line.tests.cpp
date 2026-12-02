#include <rococo.gui.retained.h>
#include <rococo.gui.retained.ex.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <cstdio>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.great.sex.h>
#include <rococo.functional.h>
#include <rococo.vkeys.h>
#include <stdlib.h>
#include "rococo.gr.cmd-line.input.h"
#include <string.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Gui::CmdLine;
using namespace Rococo::IO::VirtualKeys;

void RunGreatSexTest(cstr sexmlFilePath, int frameCount);
void RunGreatSexFocusTest(cstr sexmlFilePath, cstr focusPanelDesc, int frameCount);
void RunGreatSexSettleTest(cstr sexmlFilePath);
void RunTest(Rococo::Function<void(IGRSystem& system)> f);
void RunLayoutTest(cstr testName, Rococo::Function<void(IGRSystem& system, IGRRenderContext& rc)> f);
void RunInputTest(cstr testName, Rococo::Function<void(IGRSystem& gr, IGRInputDriver& driver)> f);
void RunGreatSexWithInput(cstr sexmlFilePath, int frameCount, cstr scriptPath, cstr focusPanelDesc);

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

static void ExpectInt(int32 actual, int32 expected, cstr what)
{
	if (actual != expected)
	{
		Throw(0, "%s: expected %d, but got %d", what, expected, actual);
	}
}

static void ExpectFocus(IGRSystem& gr, IGRPanel& panel, cstr what)
{
	int64 focusId = gr.GetFocusId();
	if (focusId != panel.Id())
	{
		auto* w = gr.FindWidget(focusId);
		Throw(0, "%s: expected the focus to be %lld [%s], but it is %lld [%s]", what, panel.Id(), panel.Desc(), focusId, w ? w->Panel().Desc() : "<none>");
	}
}

// Reads an integer, or the first integer of a list, from a widget debug field
static int32 DebugInt(IGRPanel& panel, cstr key, int index = 0)
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64);
	if (!TryGetDebugField(panel, key, dsb->Builder()))
	{
		Throw(0, "Panel %lld [%s] has no debug field %s", panel.Id(), panel.Desc(), key);
	}

	cstr p = *dsb->Builder();
	for (int i = 0; i < index; i++)
	{
		p = strchr(p, ' ');
		if (!p)
		{
			Throw(0, "Debug field %s of panel %lld [%s] has fewer than %d values", key, panel.Id(), panel.Desc(), index + 1);
		}
		p++;
	}

	return atoi(p);
}

static Vec2i Centre(IGRPanel& panel)
{
	GuiRect r = panel.AbsRect();
	return { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
}

// A 300 x 200 viewport holding a list of ten rows 50 pixels high, so the list is 500 pixels high and can scroll 300 pixels
static IGRWidgetViewport& AddScrollingList(IGRSystem& gr, cstr frameName)
{
	auto& client = PrepTestFrame(gr, frameName);
	auto& holder = AddConstantDivision(client.Widget(), { 300, 200 });

	auto& viewport = CreateViewportWidget(holder.Widget());
	viewport.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically().SetDesc("List");

	auto& list = viewport.ClientArea();
	list.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);

	for (int i = 0; i < 10; i++)
	{
		auto& row = CreateDivision(list.Widget());
		row.Panel().SetExpandToParentHorizontally().SetConstantHeight(50);
	}

	viewport.SetDomainHeight(500);
	return viewport;
}

// Drags the thumb of the vertical scroller of a viewport down by 60 pixels. The thumb and the list both move
void TestDragScrollerThumb(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& viewport = AddScrollingList(gr, "DragThumb");
	driver.WaitFrames(2);

	auto& scroller = viewport.VScroller().Scroller().Widget().Panel();
	ExpectInt(scroller.IsCollapsed() ? 1 : 0, 0, "The list is taller than the viewport, so the scroller is visible");
	ExpectInt(DebugInt(scroller, "spos"), 0, "Thumb position before the drag");
	ExpectInt(viewport.GetOffset(), 0, "List offset before the drag");

	int32 zoneLeft = DebugInt(scroller, "sz", 0);
	int32 zoneTop = DebugInt(scroller, "sz", 1);
	int32 zoneRight = DebugInt(scroller, "sz", 2);
	int32 thumbHeight = DebugInt(scroller, "shgt");

	Vec2i thumb{ (zoneLeft + zoneRight) / 2, zoneTop + 1 + thumbHeight / 2 };
	driver.Drag(thumb, { thumb.x, thumb.y + 60 }, 6);

	ExpectInt(DebugInt(scroller, "spos"), 60, "Thumb position after dragging it 60 pixels");
	ExpectInt(DebugInt(scroller, "drag"), 0, "Dragging state after the button is released");

	if (viewport.GetOffset() <= 0)
	{
		Throw(0, "Dragging the thumb down should scroll the list, but the offset is %d", viewport.GetOffset());
	}

	// The list must not scroll beyond its end, however far the thumb is dragged
	Vec2i thumbNow{ thumb.x, thumb.y + 60 };
	driver.Drag(thumbNow, { thumbNow.x, thumbNow.y + 1000 }, 4);
	ExpectInt(viewport.GetOffset(), 300, "List offset after dragging the thumb past the end of the bar");
}

// Rolls the mouse wheel over a list in a viewport. One notch toward the user scrolls down, one notch away scrolls back up
void TestWheelScrollsList(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& viewport = AddScrollingList(gr, "WheelList");
	driver.WaitFrames(2);

	auto& scroller = viewport.VScroller().Scroller().Widget().Panel();

	driver.MoveTo(Centre(viewport.ClientArea().Panel().GetChild(1) ? *viewport.ClientArea().Panel().GetChild(1) : viewport.Panel()));
	driver.Wheel(-120);

	int32 offset = viewport.GetOffset();
	if (offset <= 0)
	{
		Throw(0, "One notch of the wheel toward the user should scroll the list down, but the offset is %d", offset);
	}

	if (DebugInt(scroller, "spos") <= 0)
	{
		Throw(0, "The thumb should follow the wheel, but its position is %d", DebugInt(scroller, "spos"));
	}

	driver.Wheel(120);
	ExpectInt(viewport.GetOffset(), 0, "List offset after one notch back up");
	ExpectInt(DebugInt(scroller, "spos"), 0, "Thumb position after one notch back up");

	// Many notches down stop at the end of the list
	for (int i = 0; i < 20; i++)
	{
		driver.Wheel(-120);
	}

	ExpectInt(viewport.GetOffset(), 300, "List offset after scrolling far past the end");
}

// Drags the splitter's dragger 100 pixels to the right. The first pane grows and the second pane follows the dragger
void TestDragSplitter(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "SplitterDrag");
	auto& holder = AddConstantDivision(client.Widget(), { 500, 200 });
	auto& splitter = CreateLeftToRightSplitter(holder.Widget(), 100, false);

	driver.WaitFrames(1);

	ExpectRect(splitter.First().Panel(), { 0, 0, 100, 200 }, "First pane before the drag");

	// The dragger is drawn from x = 101 to x = 107, between the panes
	driver.Drag({ 104, 100 }, { 204, 100 }, 5);

	ExpectRect(splitter.First().Panel(), { 0, 0, 200, 200 }, "First pane after the drag");
	ExpectRect(splitter.Second().Panel(), { 207, 0, 500, 200 }, "Second pane after the drag");

	// And back again, dragging a little past the left edge, which clamps the dragger at 0
	driver.Drag({ 204, 100 }, { -20, 100 }, 4);
	ExpectRect(splitter.First().Panel(), { 0, 0, 0, 200 }, "First pane after dragging past the left edge");
	ExpectRect(splitter.Second().Panel(), { 7, 0, 500, 200 }, "Second pane after dragging past the left edge");
}

static IGRWidgetEditBox& AddEditBox(IGRWidget& parent, cstr desc)
{
	auto& editBox = CreateEditBox(parent, nullptr, 32);
	editBox.Panel().SetExpandToParentHorizontally().SetConstantHeight(30).SetDesc(desc);
	return editBox;
}

// Tab moves the focus to the next edit box and wraps around, the down and up arrows move it forward and back
void TestKeyboardNavigation(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "KeyboardNavigation");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom).SetChildPadding(4);

	auto& a = AddEditBox(column.Widget(), "EditA");
	auto& b = AddEditBox(column.Widget(), "EditB");
	auto& c = AddEditBox(column.Widget(), "EditC");

	driver.WaitFrames(1);

	driver.Click(Centre(a.Panel()));
	ExpectFocus(gr, a.Panel(), "Clicking an edit box focuses it");

	driver.KeyPress(VKCode_TAB);
	ExpectFocus(gr, b.Panel(), "Tab from the first edit box");

	driver.KeyPress(VKCode_TAB);
	ExpectFocus(gr, c.Panel(), "Tab from the second edit box");

	driver.KeyPress(VKCode_TAB);
	ExpectFocus(gr, a.Panel(), "Tab from the last edit box wraps to the first");

	driver.KeyPress(VKCode_DOWN);
	ExpectFocus(gr, b.Panel(), "Down arrow from the first edit box");

	driver.KeyPress(VKCode_UP);
	ExpectFocus(gr, a.Panel(), "Up arrow from the second edit box");
}

// Typing into a focused edit box appends at the caret, and the arrow, home, end, backspace and delete keys edit around the caret
void TestTypeIntoEditBox(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "Typing");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");

	driver.WaitFrames(1);
	driver.Click(Centre(editBox.Panel()));
	ExpectFocus(gr, editBox.Panel(), "Clicking the edit box focuses it");

	auto& panel = editBox.Panel();

	driver.TypeText("hello");
	ExpectInt(DebugInt(panel, "len"), 5, "Length after typing hello");
	ExpectInt(DebugInt(panel, "car"), 5, "Caret after typing hello");

	driver.KeyPress(VKCode_LEFT);
	driver.KeyPress(VKCode_LEFT);
	ExpectInt(DebugInt(panel, "car"), 3, "Caret after two left arrows");

	driver.TypeText("X");
	ExpectInt(DebugInt(panel, "len"), 6, "Length after inserting X");
	ExpectInt(DebugInt(panel, "car"), 4, "Caret after inserting X");

	char text[32];
	int32 length = editBox.GetTextAndLength(text, sizeof text);
	if (!Eq(text, "helXlo"))
	{
		Throw(0, "Expected the text helXlo, but it is %s (length %d)", text, length);
	}

	driver.KeyPress(VKCode_BACKSPACE);
	ExpectInt(DebugInt(panel, "len"), 5, "Length after backspace");
	ExpectInt(DebugInt(panel, "car"), 3, "Caret after backspace");

	driver.KeyPress(VKCode_HOME);
	ExpectInt(DebugInt(panel, "car"), 0, "Caret after home");

	driver.KeyPress(VKCode_DELETE);
	ExpectInt(DebugInt(panel, "len"), 4, "Length after delete");
	ExpectInt(DebugInt(panel, "car"), 0, "Caret after delete");

	driver.KeyPress(VKCode_END);
	ExpectInt(DebugInt(panel, "car"), 4, "Caret after end");

	length = editBox.GetTextAndLength(text, sizeof text);
	if (!Eq(text, "ello"))
	{
		Throw(0, "Expected the text ello, but it is %s (length %d)", text, length);
	}
}

// A widget that counts the key events routed to it and passes them on
struct KeyCountingWidget : IGRWidgetSupervisor
{
	IGRPanel& panel;
	int keyEvents = 0;

	KeyCountingWidget(IGRPanel& _panel) : panel(_panel)
	{
	}

	virtual ~KeyCountingWidget()
	{
	}

	void Free() override { delete this; }
	void OnTick(float dt) override { UNUSED(dt); }
	EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&) override { return EGREventRouting::NextHandler; }
	EGREventRouting OnCursorClick(GRCursorEvent&) override { return EGREventRouting::NextHandler; }
	void OnCursorEnter() override {}
	void OnCursorLeave() override {}
	EGREventRouting OnCursorMove(GRCursorEvent&) override { return EGREventRouting::NextHandler; }
	void Render(IGRRenderContext&) override {}
	IGRPanel& Panel() override { return panel; }
	cstr GetImplementationTypeName() const override { return "KeyCountingWidget"; }

	EGREventRouting OnKeyEvent(GRKeyEvent&) override
	{
		keyEvents++;
		return EGREventRouting::NextHandler;
	}

	EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
	{
		UNUSED(interfaceId);
		if (ppOutputArg) *ppOutputArg = nullptr;
		return EGRQueryInterfaceResult::NOT_IMPLEMENTED;
	}
};

static KeyCountingWidget& AddKeyCounter(IGRSystem& gr, IGRWidget& parent)
{
	struct : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new KeyCountingWidget(panel);
		}
	} factory;

	auto& widget = gr.AddWidget(parent.Panel(), factory);
	widget.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
	return static_cast<KeyCountingWidget&>(widget);
}

// A key nobody handles visits the focused widget and then each of its ancestors once
void TestUnhandledKeyVisitsEachAncestorOnce(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "KeyRouting");
	auto& outer = AddKeyCounter(gr, client.Widget());
	auto& middle = AddKeyCounter(gr, outer);
	auto& inner = AddKeyCounter(gr, middle);
	auto& innermost = AddKeyCounter(gr, inner);

	driver.WaitFrames(1);
	gr.SetFocus(innermost.Panel().Id());

	driver.KeyDown(VKCode_Q, 'q');

	ExpectInt(innermost.keyEvents, 1, "Key events routed to the focused widget");
	ExpectInt(inner.keyEvents, 1, "Key events routed to its parent");
	ExpectInt(middle.keyEvents, 1, "Key events routed to its grandparent");
	ExpectInt(outer.keyEvents, 1, "Key events routed to its great grandparent");
}

// Assigning an event handler gives back the one it replaced, so that a temporary handler can restore it
void TestSetEventHandlerReturnsPrevious(IGRSystem& gr, IGRInputDriver& driver)
{
	UNUSED(gr);

	struct : IGREventHandler
	{
		EGREventRouting OnGREvent(GRWidgetEvent&) override
		{
			return EGREventRouting::Terminate;
		}
	} temporaryHandler;

	auto& supervisor = driver.Host().GR();

	IGREventHandler* driverHandler = supervisor.SetEventHandler(&temporaryHandler);
	IGREventHandler* replaced = supervisor.SetEventHandler(driverHandler);

	if (replaced != &temporaryHandler)
	{
		Throw(0, "SetEventHandler should return the handler it replaced");
	}

	if (driverHandler == &temporaryHandler)
	{
		Throw(0, "SetEventHandler returned the new handler rather than the one it replaced");
	}
}

// A splitter dragged from x = 0 records a drag start of 0. If the button up is lost, the next button down must cancel that drag, as it does for any other start position
void TestSplitterDragFromZeroIsCancelledByNextDown(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "SplitterAtZero");
	auto& outer = AddConstantDivision(client.Widget(), { 500, 200 });
	outer.Panel().SetLayoutDirection(ELayoutDirection::None);

	// Hit testing excludes the left edge of a rect, so nothing at x = 0 can be clicked in a frame that starts at x = 0. Move the frame left, then the splitter so that its dragger begins at x = -1 and contains x = 0
	auto* frame = gr.FindFrame(GRIdWidget{ "SplitterAtZero" });
	if (!frame)
	{
		Throw(0, "Could not find the SplitterAtZero frame");
	}
	frame->Panel().SetParentOffset({ -20, 0 });

	auto& holder = AddConstantDivision(outer.Widget(), { 500, 200 });
	auto& splitter = CreateLeftToRightSplitter(holder.Widget(), 0, false);

	driver.WaitFrames(1);
	holder.Panel().SetParentOffset({ -1 - DebugInt(splitter.Panel(), "dr", 0), 0 });
	driver.WaitFrames(1);

	ExpectInt(DebugInt(splitter.Panel(), "dr", 0), -1, "Left edge of the dragger");

	driver.MoveTo({ 0, 100 });
	driver.ButtonDown(EGRMouseButton::Left);
	ExpectInt(DebugInt(splitter.Panel(), "vds"), 0, "Drag start position after pressing the dragger at x = 0");

	// The button up was lost, e.g. the window lost focus. The next button down cancels the drag
	driver.ButtonDown(EGRMouseButton::Left);
	ExpectInt(DebugInt(splitter.Panel(), "vds"), -1, "Drag start position after a second button down");

	driver.ButtonUp(EGRMouseButton::Left);
}

// SetSliderPosition with a negative position moves the slider to the end of its range
void TestScrollerNegativePositionMovesToEnd(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& viewport = AddScrollingList(gr, "ScrollerToEnd");
	driver.WaitFrames(2);

	auto& scroller = viewport.VScroller().Scroller();
	GRScrollerMetrics before = scroller.GetMetrics();
	if (before.PixelRange <= 0)
	{
		Throw(0, "The scroller should have a positive pixel range, but it is %d", before.PixelRange);
	}

	scroller.SetSliderPosition(-1);

	GRScrollerMetrics after = scroller.GetMetrics();
	ExpectInt(after.SliderTopPosition, after.PixelRange, "Slider position after SetSliderPosition(-1)");
}

// Clicking an edit box that already has the focus keeps the focus there
void TestClickFocusedEditBoxKeepsFocus(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "Refocus");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");

	driver.WaitFrames(1);

	driver.Click(Centre(editBox.Panel()));
	ExpectFocus(gr, editBox.Panel(), "First click on the edit box");

	driver.Click(Centre(editBox.Panel()));
	ExpectFocus(gr, editBox.Panel(), "Second click on the already focused edit box");

	driver.TypeText("ab");
	ExpectInt(DebugInt(editBox.Panel(), "len"), 2, "Length after typing into the edit box after the second click");
}

// SetPresentation stores the presentation. EGRIconPresentation has a single value at present, so a value cast from an int is used to show the setter is not ignored
void TestIconSetPresentation(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "Icon");
	auto& icon = CreateIcon(client.Widget());

	icon.SetPresentation((EGRIconPresentation)1);
	gr.RenderAllFrames(rc);

	ExpectInt(DebugInt(icon.Panel(), "pres"), 1, "Icon presentation after SetPresentation");
}

// Rendering a button must not change its alignment, so the alignment is the same however many frames are rendered
void TestButtonAlignmentStableAcrossFrames(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "ButtonAlignment");
	auto& holder = AddConstantDivision(client.Widget(), { 200, 40 });
	auto& button = CreateButton(holder.Widget());
	button.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();
	button.SetTitle("Accept");

	// Ask the button to substitute a better font when the title does not fit, which it does by adding AutoFonts to the alignment it draws with
	FontSpec spec;
	spec.FontName = "Tahoma";
	spec.CharHeight = 20;
	button.SetFontId(gr.Fonts().BindFontId(spec), true);

	GRAlignmentFlags left;
	left.Add(EGRAlignment::Left);
	button.SetAlignment(left, { 4, 0 });

	gr.RenderAllFrames(rc);
	gr.RenderAllFrames(rc);

	ExpectInt(DebugInt(button.Panel(), "alig"), left.alignmentFlags, "Button alignment after two frames");
}

// The custodian and the font interface must agree on the span of a string, and glyphs are narrower than they are high, as with real fonts
void TestCmdLineSpansAgree(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "Spans");
	gr.RenderAllFrames(rc);

	FontSpec spec;
	spec.FontName = "Tahoma";
	spec.CharHeight = 20;
	GRFontId fontId = gr.Fonts().BindFontId(spec);

	Vec2i fontSpan = gr.Fonts().EvaluateMinimalSpan(fontId, "abcd"_fstring, { 2, 3 });
	Vec2i custodianSpan = GetCustodian(client.Panel()).EvaluateMinimalSpan(fontId, "abcd"_fstring, { 2, 3 });

	ExpectInt(custodianSpan.x, fontSpan.x, "Custodian span width compared with the font span width");
	ExpectInt(custodianSpan.y, fontSpan.y, "Custodian span height compared with the font span height");

	// 0.55 x 20 = 11 pixels per glyph
	ExpectInt(fontSpan.x, 4 * 11 + 2, "Span width of four glyphs of a 20 pixel font");
	ExpectInt(fontSpan.y, 20 + 3, "Span height of a 20 pixel font");
}

// ReadUTF8CodePoint decodes code points for the HQ font paths, and turns malformed UTF-8 into U+FFFD one byte at a time
void TestReadUTF8CodePoint(IGRSystem& gr, IGRRenderContext& rc)
{
	UNUSED(gr);
	UNUSED(rc);

	struct Case
	{
		const char* bytes;
		int32 nBytes;
		uint32 expected[4];
		int32 nExpected;
		cstr what;
	};

	const Case cases[] =
	{
		{ "A", 1, { 0x41 }, 1, "ASCII" },
		{ "\xC3\xA9", 2, { 0xE9 }, 1, "Two byte e-acute" },
		{ "\xE2\x82\xAC", 3, { 0x20AC }, 1, "Three byte euro sign" },
		{ "\xF0\x9F\x98\x80", 4, { 0x1F600 }, 1, "Four byte emoji" },
		{ "\xE9", 1, { 0xFFFD }, 1, "Latin-1 byte that is not UTF-8" },
		{ "\xE2\x82", 2, { 0xFFFD, 0xFFFD }, 2, "Truncated sequence" },
		{ "\xC0\xAF", 2, { 0xFFFD, 0xFFFD }, 2, "Overlong encoding of a slash" },
		{ "\xED\xA0\x80", 3, { 0xFFFD, 0xFFFD, 0xFFFD }, 3, "Encoded surrogate" },
		{ "a\xC3\xA9" "b", 2, { 0x61, 0xFFFD }, 2, "Length cuts a sequence short" },
	};

	for (auto& c : cases)
	{
		const char* p = c.bytes;
		const char* end = c.bytes + c.nBytes;
		int32 n = 0;
		while (p < end)
		{
			char32_t codePoint = ReadUTF8CodePoint(p, end);
			if (n >= c.nExpected)
			{
				Throw(0, "%s: more code points than the %d expected", c.what, c.nExpected);
			}

			ExpectInt((int32)codePoint, (int32)c.expected[n], c.what);
			n++;
		}

		ExpectInt(n, c.nExpected, c.what);
	}
}

void RunTests()
{
	// Regression tests for the GUI fixes, registered first
	RunInputTest("TestSplitterDragFromZeroIsCancelledByNextDown", TestSplitterDragFromZeroIsCancelledByNextDown);
	RunInputTest("TestScrollerNegativePositionMovesToEnd", TestScrollerNegativePositionMovesToEnd);
	RunInputTest("TestClickFocusedEditBoxKeepsFocus", TestClickFocusedEditBoxKeepsFocus);
	RunLayoutTest("TestIconSetPresentation", TestIconSetPresentation);
	RunLayoutTest("TestButtonAlignmentStableAcrossFrames", TestButtonAlignmentStableAcrossFrames);
	RunLayoutTest("TestCmdLineSpansAgree", TestCmdLineSpansAgree);
	RunLayoutTest("TestReadUTF8CodePoint", TestReadUTF8CodePoint);

	// Scriptable input tests
	RunInputTest("TestSetEventHandlerReturnsPrevious", TestSetEventHandlerReturnsPrevious);
	RunInputTest("TestDragScrollerThumb", TestDragScrollerThumb);
	RunInputTest("TestWheelScrollsList", TestWheelScrollsList);
	RunInputTest("TestDragSplitter", TestDragSplitter);
	RunInputTest("TestKeyboardNavigation", TestKeyboardNavigation);
	RunInputTest("TestTypeIntoEditBox", TestTypeIntoEditBox);
	RunInputTest("TestUnhandledKeyVisitsEachAncestorOnce", TestUnhandledKeyVisitsEachAncestorOnce);
	RunGreatSexWithInput("!tests/greatsex.test.sexml", 1, "!tests/greatsex.test.gr-input", nullptr);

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