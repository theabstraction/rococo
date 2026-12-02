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

// Compares the edit box text, as bytes, with the expected UTF-8
static void ExpectEditText(IGRWidgetEditBox& editBox, const char* expected, cstr what)
{
	char text[64];
	int32 size = editBox.GetTextAndLength(text, (int32) sizeof text);
	int32 expectedLength = (int32)strlen(expected);
	if (size != expectedLength + 1 || memcmp(text, expected, (size_t)expectedLength + 1) != 0)
	{
		char hex[256];
		StackStringBuilder sb(hex, sizeof hex);
		for (int32 i = 0; i + 1 < size && i < (int32) sizeof text; i++)
		{
			sb.AppendFormat("%2.2X ", (uint32)(uint8)text[i]);
		}
		Throw(0, "%s: expected %d bytes of UTF-8, but the edit box holds %d bytes: %s", what, expectedLength, size - 1, hex);
	}
}

// Typed characters beyond ASCII are stored as UTF-8, and the caret is a byte offset that lands after each whole code point, including one beyond the Basic Multilingual Plane
void TestEditBoxTypesUnicodeAsUTF8(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "UnicodeTyping");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");

	driver.WaitFrames(1);
	driver.Click(Centre(editBox.Panel()));
	ExpectFocus(gr, editBox.Panel(), "Clicking the edit box focuses it");

	driver.TypeText("a");
	driver.KeyPress(0, 0xE9);    // e acute, two bytes
	ExpectInt(DebugInt(editBox.Panel(), "car"), 3, "Caret after typing a and e-acute");
	driver.KeyPress(0, 0x20AC);  // euro sign, three bytes
	driver.KeyPress(0, 0x1F600); // grinning face, four bytes, a surrogate pair in UTF-16

	ExpectEditText(editBox, "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80", "Text after typing a, e-acute, euro and an emoji");
	ExpectInt(DebugInt(editBox.Panel(), "car"), 10, "Caret after typing a, e-acute, euro and an emoji");

	// Control characters, lone surrogates and values beyond Unicode are not text
	driver.KeyPress(0, 0x7F);
	driver.KeyPress(0, 0x85);
	driver.KeyPress(0, 0xD800);
	driver.KeyPress(0, 0x110000);
	ExpectInt(DebugInt(editBox.Panel(), "len"), 10, "Length after keys that carry no text");
}

// The arrow keys, backspace and delete move over and remove whole code points, never part of one
void TestEditBoxCaretMovesByCodePoint(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "CodePointCaret");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");
	auto& panel = editBox.Panel();

	driver.WaitFrames(1);
	driver.Click(Centre(panel));
	ExpectFocus(gr, panel, "Clicking the edit box focuses it");

	// a (1 byte), e-acute (2 bytes), grinning face (4 bytes), b (1 byte)
	editBox.SetText("a\xC3\xA9\xF0\x9F\x98\x80" "b");
	ExpectInt(DebugInt(panel, "car"), 8, "Caret after SetText");

	driver.KeyPress(VKCode_LEFT);
	ExpectInt(DebugInt(panel, "car"), 7, "Caret after one left arrow");
	driver.KeyPress(VKCode_LEFT);
	ExpectInt(DebugInt(panel, "car"), 3, "Caret after two left arrows, before the emoji");
	driver.KeyPress(VKCode_LEFT);
	ExpectInt(DebugInt(panel, "car"), 1, "Caret after three left arrows, before the e-acute");
	driver.KeyPress(VKCode_RIGHT);
	ExpectInt(DebugInt(panel, "car"), 3, "Caret after a right arrow, after the e-acute");

	driver.KeyPress(VKCode_BACKSPACE);
	ExpectEditText(editBox, "a\xF0\x9F\x98\x80" "b", "Text after backspacing the e-acute");
	ExpectInt(DebugInt(panel, "car"), 1, "Caret after backspacing the e-acute");

	driver.KeyPress(VKCode_DELETE);
	ExpectEditText(editBox, "ab", "Text after deleting the emoji");
	ExpectInt(DebugInt(panel, "car"), 1, "Caret after deleting the emoji");

	driver.KeyPress(VKCode_END);
	ExpectInt(DebugInt(panel, "car"), 2, "Caret after end");
	driver.KeyPress(VKCode_HOME);
	ExpectInt(DebugInt(panel, "car"), 0, "Caret after home");
}

// SetText truncates at a code point boundary, and a typed code point that does not fit is not stored in part
void TestEditBoxCapacityKeepsWholeCodePoints(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "CodePointCapacity");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);

	// Capacity 5 holds four bytes and the terminating nul
	auto& editBox = CreateEditBox(column.Widget(), nullptr, 5);
	editBox.Panel().SetExpandToParentHorizontally().SetConstantHeight(30).SetDesc("Editor");
	auto& panel = editBox.Panel();

	driver.WaitFrames(1);
	driver.Click(Centre(panel));
	ExpectFocus(gr, panel, "Clicking the edit box focuses it");

	editBox.SetText("a\xC3\xA9\xF0\x9F\x98\x80");
	ExpectEditText(editBox, "a\xC3\xA9", "SetText that would split the emoji");
	ExpectInt(DebugInt(panel, "car"), 3, "Caret after the truncated SetText");

	driver.KeyPress(0, 0xE9);
	ExpectEditText(editBox, "a\xC3\xA9", "Typing an e-acute with one byte free");

	driver.KeyPress(0, 'z');
	ExpectEditText(editBox, "a\xC3\xA9z", "Typing z with one byte free");
}

// The UTF-8 caret helpers, and the UTF-16 conversion the GDI host uses for the wide API calls
void TestUTF8CaretHelpers(IGRSystem& gr, IGRRenderContext& rc)
{
	UNUSED(gr);
	UNUSED(rc);

	// a (1), e-acute (2), grinning face (4), stray continuation byte (1), b (1)
	const char text[] = "a\xC3\xA9\xF0\x9F\x98\x80\x80" "b";
	const int32 length = (int32) sizeof(text) - 1;
	ExpectInt(length, 9, "Test text length");

	ExpectInt(MoveUTF8Offset(text, length, 0, 1), 1, "Move right from 0");
	ExpectInt(MoveUTF8Offset(text, length, 1, 1), 3, "Move right over the e-acute");
	ExpectInt(MoveUTF8Offset(text, length, 3, 1), 7, "Move right over the emoji");
	ExpectInt(MoveUTF8Offset(text, length, 7, 1), 8, "Move right over the stray byte");
	ExpectInt(MoveUTF8Offset(text, length, 8, 5), 9, "Move right past the end clamps");
	ExpectInt(MoveUTF8Offset(text, length, 9, -2), 7, "Move left twice from the end");
	ExpectInt(MoveUTF8Offset(text, length, 7, -1), 3, "Move left over the emoji");
	ExpectInt(MoveUTF8Offset(text, length, 3, -100), 0, "Move left past the start clamps");
	ExpectInt(MoveUTF8Offset(text, length, 5, 0), 3, "A zero move from inside the emoji goes to its start");
	ExpectInt(MoveUTF8Offset(text, length, 5, 1), 7, "Move right from inside the emoji");
	ExpectInt(MoveUTF8Offset(text, length, -4, 1), 1, "Move right from a negative offset");

	ExpectInt(AlignUTF8Offset(text, length, 2), 1, "Align inside the e-acute");
	ExpectInt(AlignUTF8Offset(text, length, 6), 3, "Align inside the emoji");
	ExpectInt(AlignUTF8Offset(text, length, 7), 7, "Align on a boundary");
	ExpectInt(AlignUTF8Offset(text, length, 100), 9, "Align beyond the end");

	char out[4];
	ExpectInt(EncodeUTF8(0x41, out), 1, "Encode A");
	ExpectInt((uint8)out[0], 0x41, "Encode A byte");
	ExpectInt(EncodeUTF8(0xE9, out), 2, "Encode e-acute");
	ExpectInt(memcmp(out, "\xC3\xA9", 2), 0, "Encode e-acute bytes");
	ExpectInt(EncodeUTF8(0x20AC, out), 3, "Encode euro");
	ExpectInt(memcmp(out, "\xE2\x82\xAC", 3), 0, "Encode euro bytes");
	ExpectInt(EncodeUTF8(0x1F600, out), 4, "Encode emoji");
	ExpectInt(memcmp(out, "\xF0\x9F\x98\x80", 4), 0, "Encode emoji bytes");
	ExpectInt(EncodeUTF8(0xD800, out), 3, "Encode a surrogate as U+FFFD");
	ExpectInt(memcmp(out, "\xEF\xBF\xBD", 3), 0, "Encode a surrogate as U+FFFD bytes");
	ExpectInt(EncodeUTF8(0x110000, out), 3, "Encode beyond Unicode as U+FFFD");

	wchar_t wide[16];
	int32 nWide = UTF8ToUTF16(text, length, wide, 16);
	ExpectInt(nWide, 6, "UTF-16 units for a, e-acute, emoji pair, U+FFFD and b");
	ExpectInt(wide[0], 'a', "UTF-16 unit 0");
	ExpectInt(wide[1], 0xE9, "UTF-16 unit 1");
	ExpectInt(wide[2], 0xD83D, "UTF-16 high surrogate");
	ExpectInt(wide[3], 0xDE00, "UTF-16 low surrogate");
	ExpectInt(wide[4], 0xFFFD, "UTF-16 replacement for the stray byte");
	ExpectInt(wide[5], 'b', "UTF-16 unit 5");

	ExpectInt(UTF8ToUTF16(text, 3, nullptr, 0), 2, "UTF-16 index of the caret after the e-acute");
	ExpectInt(UTF8ToUTF16(text, 7, nullptr, 0), 4, "UTF-16 index of the caret after the emoji");
	ExpectInt(UTF8ToUTF16(text, length, wide, 3), 6, "A short output buffer still reports the full length");

	const wchar_t* p = wide;
	const wchar_t* end = wide + nWide;
	ExpectInt((int32)ReadUTF16CodePoint(p, end), 'a', "Read UTF-16 a");
	ExpectInt((int32)ReadUTF16CodePoint(p, end), 0xE9, "Read UTF-16 e-acute");
	ExpectInt((int32)ReadUTF16CodePoint(p, end), 0x1F600, "Read UTF-16 surrogate pair");
	ExpectInt((int32)(p - wide), 4, "Reading a pair advances two units");

	const wchar_t lone[2] = { (wchar_t)0xD83D, L'x' };
	const wchar_t* q = lone;
	ExpectInt((int32)ReadUTF16CodePoint(q, lone + 2), 0xFFFD, "Lone high surrogate");
	ExpectInt((int32)(q - lone), 1, "A lone surrogate advances one unit");
	ExpectInt((int32)ReadUTF16CodePoint(q, lone + 2), 'x', "Unit after a lone surrogate");

	// The characters a key produces, as ToUnicodeEx returns them
	const wchar_t pair[2] = { (wchar_t)0xD83D, (wchar_t)0xDE00 };
	const wchar_t two[2] = { L'a', L'b' };
	ExpectInt((int32)SingleUTF16CodePoint(L"a", 1), 'a', "One UTF-16 unit is one code point");
	ExpectInt((int32)SingleUTF16CodePoint(pair, 2), 0x1F600, "A surrogate pair is one code point");
	ExpectInt((int32)SingleUTF16CodePoint(pair, 1), 0, "A lone high surrogate is no code point");
	ExpectInt((int32)SingleUTF16CodePoint(two, 2), 0, "Two characters are not one code point");
	ExpectInt((int32)SingleUTF16CodePoint(two, 0), 0, "No characters");
	ExpectInt((int32)SingleUTF16CodePoint(two, -1), 0, "ToUnicodeEx returns -1 for a dead key");
}

// The command line fonts give every code point one glyph, as a real font does, so the span of UTF-8 text does not depend on how many bytes encode it
void TestCmdLineSpanCountsCodePoints(IGRSystem& gr, IGRRenderContext& rc)
{
	UNUSED(rc);

	FontSpec spec;
	spec.FontName = "Tahoma";
	spec.CharHeight = 20;
	GRFontId fontId = gr.Fonts().BindFontId(spec);

	Vec2i ascii = gr.Fonts().EvaluateMinimalSpan(fontId, "ae"_fstring, { 0, 0 });
	Vec2i accented = gr.Fonts().EvaluateMinimalSpan(fontId, fstring{ "a\xC3\xA9", 3 }, { 0, 0 });
	Vec2i emoji = gr.Fonts().EvaluateMinimalSpan(fontId, fstring{ "a\xF0\x9F\x98\x80", 5 }, { 0, 0 });

	ExpectInt(accented.x, ascii.x, "Span of a and e-acute compared with a and e");
	ExpectInt(emoji.x, ascii.x, "Span of a and an emoji compared with a and e");
}

void RunTests()
{
	// Regression tests for the UTF-8 edit box and font fixes, registered first
	RunInputTest("TestEditBoxTypesUnicodeAsUTF8", TestEditBoxTypesUnicodeAsUTF8);
	RunInputTest("TestEditBoxCaretMovesByCodePoint", TestEditBoxCaretMovesByCodePoint);
	RunInputTest("TestEditBoxCapacityKeepsWholeCodePoints", TestEditBoxCapacityKeepsWholeCodePoints);
	RunLayoutTest("TestUTF8CaretHelpers", TestUTF8CaretHelpers);
	RunLayoutTest("TestCmdLineSpanCountsCodePoints", TestCmdLineSpanCountsCodePoints);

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