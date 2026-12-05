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
#include <rococo.reflector.h>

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

// The focused edit box records the key down of backspace, delete, enter and the caret keys, and performs the edit on the matching key up, which it terminates so that a host that acts
// on key ups, as an application's hot keys do, does not see it. Printable characters are inserted on the key down, and their key up is still terminated. A typematic key down of a
// held backspace deletes a character before the key up. F5 still goes through
void TestEditBoxConsumesKeyUpOfKeysItUsed(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "KeyUpConsumed");
	auto& counter = AddKeyCounter(gr, client.Widget());
	auto& column = AddConstantDivision(counter, { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");

	driver.WaitFrames(1);
	driver.Click(Centre(editBox.Panel()));
	ExpectFocus(gr, editBox.Panel(), "Clicking the edit box focuses it");

	editBox.SetText("0.5");
	counter.keyEvents = 0;

	if (driver.KeyDown(VKCode_BACKSPACE, 0) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate the key down of backspace");
	}

	ExpectEditText(editBox, "0.5", "Text after the key down of backspace, which waits for the key up");

	if (driver.KeyUp(VKCode_BACKSPACE) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate the key up of backspace, and perform the edit");
	}

	ExpectInt(counter.keyEvents, 0, "Key events that reached an ancestor after backspace");
	ExpectEditText(editBox, "0.", "Text after the key up of backspace");

	// A held backspace repeats as further key downs before the key up. The first key down waits, each repeat deletes one character, and a key up after a repeat only consumes the key
	if (driver.KeyDown(VKCode_BACKSPACE, 0) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate the first key down of a held backspace");
	}

	ExpectEditText(editBox, "0.", "Text after the first key down of a held backspace");

	if (driver.KeyDown(VKCode_BACKSPACE, 0) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate a typematic key down of backspace");
	}

	ExpectEditText(editBox, "0", "Text after a typematic key down of backspace");

	if (driver.KeyUp(VKCode_BACKSPACE) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate the key up of a held backspace");
	}

	ExpectInt(counter.keyEvents, 0, "Key events that reached an ancestor after a held backspace");
	ExpectEditText(editBox, "0", "Text after the key up of a held backspace, which must not delete again");

	editBox.SetText("0.5");
	counter.keyEvents = 0;

	if (driver.KeyDown(VKCode_BACKSPACE, 0) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate the key down of backspace, the second time");
	}

	if (driver.KeyUp(VKCode_BACKSPACE) != EGREventRouting::Terminate)
	{
		Throw(0, "The edit box should terminate the key up of backspace, the second time");
	}

	ExpectEditText(editBox, "0.", "Text after backspace, the second time");

	// The caret is at the end of the text, so delete changes nothing, but the edit box still uses the key
	driver.KeyPress(VKCode_DELETE);
	ExpectInt(counter.keyEvents, 0, "Key events that reached an ancestor after delete at the end of the text");
	ExpectEditText(editBox, "0.", "Text after delete at the end of the text");

	driver.KeyPress(VKCode_HOME);
	driver.KeyPress(VKCode_DELETE);
	driver.KeyPress(VKCode_END);
	driver.KeyPress(VKCode_LEFT);
	driver.KeyPress(VKCode_RIGHT);
	ExpectInt(counter.keyEvents, 0, "Key events that reached an ancestor after home, delete, end, left and right");
	ExpectEditText(editBox, ".", "Text after home and delete");

	driver.TypeText("e5");
	ExpectInt(counter.keyEvents, 0, "Key events that reached an ancestor after typing e5");
	ExpectEditText(editBox, ".e5", "Text after typing e5");

	// Keys that the edit box does not use still go to its ancestors, down and up
	driver.KeyPress(VKCode_F5);
	ExpectInt(counter.keyEvents, 2, "Key events that reached an ancestor after F5");

	driver.KeyPress(VKCode_PGUP);
	ExpectInt(counter.keyEvents, 4, "Key events that reached an ancestor after page up");

	// A key that goes down and up again after being used is used again, so the first key up leaves no state behind to eat a later key up
	driver.KeyPress(VKCode_BACKSPACE);
	if (driver.KeyUp(VKCode_BACKSPACE) == EGREventRouting::Terminate)
	{
		Throw(0, "A key up without a key down should not be terminated by the edit box");
	}

	ExpectInt(counter.keyEvents, 5, "Key events that reached an ancestor after a lone key up of backspace");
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


// ---- Property widgets: overwrite mode, validators, hex views, colour picker, path field, material picker, float range and property tree change events ----

static void ExpectTrue(bool condition, cstr what)
{
	if (!condition)
	{
		Throw(0, "%s: expected true, but got false", what);
	}
}

static void ExpectDouble(double actual, double expected, cstr what)
{
	double delta = actual - expected;
	if (delta < -1.0e-9 || delta > 1.0e-9)
	{
		Throw(0, "%s: expected %g, but got %g", what, expected, actual);
	}
}

static void ExpectColour(RGBAb actual, RGBAb expected, cstr what)
{
	if (actual.red != expected.red || actual.green != expected.green || actual.blue != expected.blue || actual.alpha != expected.alpha)
	{
		Throw(0, "%s: expected colour %u %u %u %u, but got %u %u %u %u", what, expected.red, expected.green, expected.blue, expected.alpha, actual.red, actual.green, actual.blue, actual.alpha);
	}
}

// Compares a widget debug field, as text, with the expected text. A null expected value means the field must be absent
static void ExpectDebugText(IGRPanel& panel, cstr key, cstr expected, cstr what)
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64);
	bool found = TryGetDebugField(panel, key, dsb->Builder());
	if (expected == nullptr)
	{
		if (found)
		{
			Throw(0, "%s: expected no debug field %s, but found %s", what, key, (cstr) * dsb->Builder());
		}
		return;
	}

	if (!found)
	{
		Throw(0, "%s: panel %lld [%s] has no debug field %s", what, panel.Id(), panel.Desc(), key);
	}

	if (!Eq(*dsb->Builder(), expected))
	{
		Throw(0, "%s: expected debug field %s to be %s, but it is %s", what, key, expected, (cstr) * dsb->Builder());
	}
}

// A 400 x 24 holder for a widget that expands to its parent
static IGRWidgetDivision& AddWidgetHolder(IGRSystem& gr, cstr frameName)
{
	auto& client = PrepTestFrame(gr, frameName);
	auto& column = AddConstantDivision(client.Widget(), { 400, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	return AddConstantDivision(column.Widget(), { 400, 24 });
}

// The Insert key toggles overwrite mode. Overwriting replaces the whole code point at the caret, whatever the sizes of the old and new encodings, and appends at the end of the text
void TestEditBoxOverwriteMode(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "Overwrite");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");
	auto& panel = editBox.Panel();

	driver.WaitFrames(1);
	driver.Click(Centre(panel));
	driver.TypeText("abc");
	ExpectInt(DebugInt(panel, "ovr"), 0, "A new edit box inserts");

	driver.KeyPress(VKCode_HOME);
	driver.KeyPress(VKCode_INSERT);
	ExpectInt(DebugInt(panel, "ovr"), 1, "Insert switches to overwriting");
	ExpectTrue(editBox.IsOverwriting(), "IsOverwriting after the Insert key");

	driver.TypeText("X");
	ExpectEditText(editBox, "Xbc", "Overwriting the first character");
	ExpectInt(DebugInt(panel, "car"), 1, "Caret after overwriting the first character");

	driver.KeyPress(VKCode_END);
	driver.TypeText("d");
	ExpectEditText(editBox, "Xbcd", "Overwriting at the end appends");

	editBox.SetText("a\xC3\xA9" "b");
	driver.KeyPress(VKCode_HOME);
	driver.KeyPress(VKCode_RIGHT);
	driver.TypeText("z");
	ExpectEditText(editBox, "azb", "Overwriting a two byte e-acute with z");
	ExpectInt(DebugInt(panel, "car"), 2, "Caret after overwriting the e-acute");

	driver.KeyPress(0, 0x1F600);
	ExpectEditText(editBox, "az\xF0\x9F\x98\x80", "Overwriting b with a four byte emoji");

	driver.KeyPress(VKCode_INSERT);
	ExpectInt(DebugInt(panel, "ovr"), 0, "Insert switches back to inserting");
	driver.KeyPress(VKCode_HOME);
	driver.TypeText("Y");
	ExpectEditText(editBox, "Yaz\xF0\x9F\x98\x80", "Inserting again");

	editBox.SetOverwriting(true);
	ExpectInt(DebugInt(panel, "ovr"), 1, "SetOverwriting(true)");

	// Ctrl+Insert is copy on Windows, and Shift+Insert is paste, so neither toggles the mode
	GRModifiers ctrl;
	ctrl.ctrl = true;
	driver.SetModifiers(ctrl);
	driver.KeyPress(VKCode_INSERT);
	driver.SetModifiers(GRModifiers());
	ExpectInt(DebugInt(panel, "ovr"), 1, "Ctrl+Insert leaves overwriting on");
}

// Overwriting a character with a longer encoding must still fit the capacity, otherwise nothing changes
void TestEditBoxOverwriteKeepsCapacity(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "OverwriteCapacity");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);

	// Capacity 5 holds four bytes and the terminating nul
	auto& editBox = CreateEditBox(column.Widget(), nullptr, 5);
	editBox.Panel().SetExpandToParentHorizontally().SetConstantHeight(30).SetDesc("Editor");

	driver.WaitFrames(1);
	driver.Click(Centre(editBox.Panel()));
	editBox.SetText("abcd");
	editBox.SetOverwriting(true);
	driver.KeyPress(VKCode_HOME);

	driver.KeyPress(0, 0x1F600);
	ExpectEditText(editBox, "abcd", "An emoji over a, which would need 7 bytes");

	driver.KeyPress(0, 0xE9);
	ExpectEditText(editBox, "abcd", "An e-acute over a, which would need 5 bytes");

	driver.TypeText("Z");
	ExpectEditText(editBox, "Zbcd", "Z over a");
}

// A validator runs whenever the text changes. Invalid text is kept, and the edit box reports it as invalid until it is corrected or the validator is removed
void TestEditBoxValidator(IGRSystem& gr, IGRInputDriver& driver)
{
	struct NoX : IGREditValidator
	{
		int calls = 0;
		bool rejectAll = false;

		bool IsTextValid(IGRWidgetEditBox&, cstr text) override
		{
			calls++;
			return !rejectAll && strchr(text, 'x') == nullptr;
		}
	} validator;

	auto& client = PrepTestFrame(gr, "Validator");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);
	auto& editBox = AddEditBox(column.Widget(), "Editor");
	auto& panel = editBox.Panel();

	ExpectTrue(editBox.IsValid(), "An edit box without a validator is valid");

	editBox.SetText("x");
	editBox.SetValidator(&validator);
	ExpectTrue(validator.calls > 0, "SetValidator validates the text at once");
	ExpectInt(DebugInt(panel, "valid"), 0, "x is invalid as soon as the validator is set");
	editBox.SetText("");

	driver.WaitFrames(1);
	driver.Click(Centre(panel));

	driver.TypeText("ab");
	ExpectInt(DebugInt(panel, "valid"), 1, "ab is valid");

	driver.TypeText("x");
	ExpectInt(DebugInt(panel, "valid"), 0, "abx is invalid");
	ExpectTrue(!editBox.IsValid(), "IsValid for abx");
	ExpectEditText(editBox, "abx", "Invalid text is kept");

	driver.KeyPress(VKCode_BACKSPACE);
	ExpectInt(DebugInt(panel, "valid"), 1, "Valid again after backspace");

	editBox.SetText("xx");
	ExpectInt(DebugInt(panel, "valid"), 0, "SetText validates");

	editBox.SetText("ok");
	ExpectInt(DebugInt(panel, "valid"), 1, "ok is valid");

	validator.rejectAll = true;
	ExpectInt(DebugInt(panel, "valid"), 1, "The validator is not run until the text changes or Revalidate is called");
	editBox.Revalidate();
	ExpectInt(DebugInt(panel, "valid"), 0, "Revalidate runs the validator again");

	editBox.SetValidator(nullptr);
	ExpectTrue(editBox.IsValid(), "Removing the validator makes the text valid");
}

// The hex view shows a decimal integer in hexadecimal while the box is not being edited
void TestEditBoxHexView(IGRSystem& gr, IGRRenderContext& rc)
{
	auto& client = PrepTestFrame(gr, "HexView");
	auto& column = AddConstantDivision(client.Widget(), { 300, 200 });
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom);

	auto& editBox = AddEditBox(column.Widget(), "Editor");
	auto& panel = editBox.Panel();

	editBox.SetText("255");
	gr.RenderAllFrames(rc);
	ExpectInt(DebugInt(panel, "hex"), 0, "The hex view is off by default");
	ExpectDebugText(panel, "hexv", nullptr, "No hex value is shown by default");

	editBox.SetHexView(8);
	gr.RenderAllFrames(rc);
	ExpectInt(DebugInt(panel, "hex"), 8, "SetHexView(8)");
	ExpectDebugText(panel, "hexv", "0x000000FF", "255 in hex");

	editBox.SetText("-1");
	ExpectDebugText(panel, "hexv", "0xFFFFFFFF", "-1 in 32 bit two's complement");

	editBox.SetText("1,000");
	ExpectDebugText(panel, "hexv", "0x000003E8", "1,000 with a thousand mark");

	editBox.SetText("4294967296");
	ExpectDebugText(panel, "hexv", "0x0000000100000000", "A value too big for 8 digits");

	editBox.SetText("-2147483649");
	ExpectDebugText(panel, "hexv", "0xFFFFFFFF7FFFFFFF", "A negative value too big for 8 digits");

	editBox.SetText("12abc");
	ExpectDebugText(panel, "hexv", "-", "Text that is not an integer");

	editBox.SetText("99999999999999999999");
	ExpectDebugText(panel, "hexv", "-", "A value beyond 64 bits");

	editBox.SetText("42");
	gr.SetFocus(panel.Id());
	ExpectDebugText(panel, "hexv", "-", "No hex value while editing");
	gr.RenderAllFrames(rc);
	gr.SetFocus(-1);

	editBox.SetHexView(40);
	ExpectInt(DebugInt(panel, "hex"), 16, "The hex digits are clamped to 16");
	ExpectDebugText(panel, "hexv", "0x000000000000002A", "42 with 16 digits");

	editBox.SetHexView(0);
	ExpectDebugText(panel, "hexv", nullptr, "SetHexView(0) turns the hex view off");
}

// The colour picker is a swatch that opens a colour dialog the host supplies, and four channel boxes tinted by their channel
void TestColourPicker(IGRSystem& gr, IGRInputDriver& driver)
{
	struct Events : IGRColourPickerEvents
	{
		int editing = 0;
		int committed = 0;
		RGBAb last{ 0,0,0,0 };

		void OnColourChanged(IGRWidgetColourPicker&, RGBAb colour, EGRValueChange change) override
		{
			if (change == EGRValueChange::Editing) editing++; else committed++;
			last = colour;
		}
	} events;

	struct Dialog : IGRColourDialog
	{
		int calls = 0;
		bool accept = true;
		RGBAb initial{ 0,0,0,0 };
		RGBAb result{ 1, 2, 3, 99 };

		bool TryPickColour(IGRWidgetColourPicker&, RGBAb initialColour, RGBAb& chosenColour) override
		{
			calls++;
			initial = initialColour;
			if (accept)
			{
				chosenColour = result;
				return true;
			}
			return false;
		}
	} dialog;

	auto& holder = AddWidgetHolder(gr, "ColourPicker");
	auto& picker = CreateColourPicker(holder.Widget());
	picker.SetEventHandler(&events);

	picker.SetColour(RGBAb(10, 20, 30, 40), false);
	ExpectInt(events.committed, 0, "SetColour without notify");
	ExpectColour(picker.Colour(), RGBAb(10, 20, 30, 40), "Colour after SetColour");
	ExpectEditText(*picker.ChannelEditor(0), "10", "Red box");
	ExpectEditText(*picker.ChannelEditor(1), "20", "Green box");
	ExpectEditText(*picker.ChannelEditor(2), "30", "Blue box");
	ExpectEditText(*picker.ChannelEditor(3), "40", "Alpha box");
	ExpectTrue(picker.ChannelEditor(4) == nullptr, "There is no fifth channel");
	ExpectTrue(picker.ChannelEditor(-1) == nullptr, "There is no channel -1");
	ExpectInt(DebugInt(picker.Panel(), "rgba", 3), 40, "Alpha in the debug output");

	ExpectColour(picker.ChannelEditor(0)->Panel().GetColour(EGRSchemeColourSurface::EDIT_TEXT, GRWRS()), RGBAb(255, 0, 0, 255), "Red box text");
	ExpectColour(picker.ChannelEditor(1)->Panel().GetColour(EGRSchemeColourSurface::TEXT, GRWRS()), RGBAb(0, 255, 0, 255), "Green box text");
	ExpectColour(picker.ChannelEditor(2)->Panel().GetColour(EGRSchemeColourSurface::TEXT, GRWRS()), RGBAb(0, 0, 255, 255), "Blue box text");
	ExpectColour(picker.ChannelEditor(3)->Panel().GetColour(EGRSchemeColourSurface::TEXT, GRWRS()), RGBAb(128, 128, 128, 255), "Alpha box text");

	driver.WaitFrames(1);

	// The swatch is square, on the left, and the boxes share the rest of the row
	ExpectInt(picker.Swatch().Panel().Span().x, 24, "Swatch width");
	ExpectTrue(picker.ChannelEditor(0)->Panel().AbsRect().left >= picker.Swatch().Panel().AbsRect().right, "The red box is right of the swatch");

	auto& red = *picker.ChannelEditor(0);
	driver.Click(Centre(red.Panel()));
	ExpectFocus(gr, red.Panel(), "Clicking the red box");
	driver.KeyPress(VKCode_END);
	driver.KeyPress(VKCode_BACKSPACE);
	driver.KeyPress(VKCode_BACKSPACE);
	driver.TypeText("200");
	ExpectInt(events.editing, 5, "One editing event per keystroke");
	ExpectInt(events.last.red, 200, "Red reported while editing");
	ExpectInt(picker.Colour().red, 10, "Typing does not commit");

	driver.KeyPress(VKCode_ENTER);
	ExpectInt(events.committed, 1, "Enter commits");
	ExpectColour(picker.Colour(), RGBAb(200, 20, 30, 40), "Colour after committing red");
	ExpectFocus(gr, picker.ChannelEditor(1)->Panel(), "Enter moves on to the green box");

	auto& green = *picker.ChannelEditor(1);
	driver.KeyPress(VKCode_END);
	driver.KeyPress(VKCode_BACKSPACE);
	driver.KeyPress(VKCode_BACKSPACE);
	driver.TypeText("300");
	ExpectInt(DebugInt(green.Panel(), "valid"), 0, "300 is out of range");
	ExpectInt(events.last.green, 255, "Green is reported clamped while editing");

	driver.KeyPress(VKCode_ENTER);
	ExpectInt(picker.Colour().green, 255, "Green is clamped on commit");
	ExpectEditText(green, "255", "The green box shows the clamped value");
	ExpectInt(DebugInt(green.Panel(), "valid"), 1, "The clamped value is valid");

	// No dialog: the swatch does nothing
	int committedBefore = events.committed;
	driver.Click(Centre(picker.Swatch().Panel()));
	ExpectInt(events.committed, committedBefore, "Swatch without a dialog");

	picker.SetColourDialog(&dialog);
	driver.Click(Centre(picker.Swatch().Panel()));
	ExpectInt(dialog.calls, 1, "Clicking the swatch opens the dialog");
	ExpectColour(dialog.initial, RGBAb(200, 255, 30, 255), "The dialog is shown the colour as opaque");
	ExpectColour(picker.Colour(), RGBAb(1, 2, 3, 40), "The dialog sets red, green and blue, and the alpha is kept");
	ExpectInt(events.committed, committedBefore + 1, "A colour from the dialog is committed");
	ExpectEditText(*picker.ChannelEditor(0), "1", "Red box after the dialog");
	ExpectEditText(*picker.ChannelEditor(3), "40", "Alpha box after the dialog");

	dialog.accept = false;
	ExpectTrue(!picker.OpenColourDialog(), "OpenColourDialog when the user cancels");
	ExpectInt(dialog.calls, 2, "OpenColourDialog calls the dialog");
	ExpectColour(picker.Colour(), RGBAb(1, 2, 3, 40), "Cancelling the dialog changes nothing");
	ExpectInt(events.committed, committedBefore + 1, "Cancelling the dialog commits nothing");

	picker.SetColourDialog(nullptr);
	ExpectTrue(!picker.OpenColourDialog(), "OpenColourDialog without a dialog");
	ExpectInt(dialog.calls, 2, "The removed dialog is not called");

	picker.SetColour(RGBAb(5, 6, 7, 8), true);
	ExpectInt(events.committed, committedBefore + 2, "SetColour with notify");
	ExpectColour(events.last, RGBAb(5, 6, 7, 8), "The colour SetColour reports");
}

// The path field raises a browse event rather than opening any path editor, and shows paths its validator rejects as invalid
void TestPathField(IGRSystem& gr, IGRInputDriver& driver)
{
	struct Events : IGRPathFieldEvents
	{
		int browses = 0;
		int editing = 0;
		int committed = 0;
		HString lastPath;
		bool setOnBrowse = true;

		void OnBrowse(IGRWidgetPathField& field) override
		{
			browses++;
			if (setOnBrowse)
			{
				field.SetPath("scripts/b.sxy", true);
			}
		}

		void OnPathChanged(IGRWidgetPathField&, cstr path, EGRValueChange change) override
		{
			if (change == EGRValueChange::Editing) editing++; else committed++;
			lastPath = path;
		}
	} events;

	struct SxyOnly : IGREditValidator
	{
		bool IsTextValid(IGRWidgetEditBox&, cstr text) override
		{
			return EndsWith(text, ".sxy");
		}
	} validator;

	auto& holder = AddWidgetHolder(gr, "PathField");
	auto& field = CreatePathField(holder.Widget());
	field.SetEventHandler(&events);
	field.SetValidator(&validator);

	field.SetPath("a.txt", false);
	ExpectTrue(!field.IsValid(), "a.txt is rejected by the validator");
	ExpectInt(DebugInt(field.Editor().Panel(), "valid"), 0, "The editor shows a.txt as invalid");
	ExpectInt(events.committed, 0, "SetPath without notify");

	driver.WaitFrames(1);
	ExpectTrue(field.BrowseButton().Panel().AbsRect().left >= field.Editor().Panel().AbsRect().right, "The browse button is right of the editor");

	driver.Click(Centre(field.BrowseButton().Panel()));
	ExpectInt(events.browses, 1, "Clicking the browse button");
	ExpectInt(events.committed, 1, "The browse handler set the path with notify");
	ExpectTrue(Eq(events.lastPath.c_str(), "scripts/b.sxy"), "The path the browse handler set");
	ExpectTrue(field.IsValid(), "scripts/b.sxy is valid");

	char path[64];
	ExpectInt(field.GetPath(path, (int32) sizeof path), 14, "GetPath length includes the nul");
	ExpectTrue(Eq(path, "scripts/b.sxy"), "GetPath text");

	driver.Click(Centre(field.Editor().Panel()));
	driver.KeyPress(VKCode_END);
	driver.TypeText("x");
	ExpectInt(events.editing, 1, "Typing x");
	ExpectTrue(Eq(events.lastPath.c_str(), "scripts/b.sxyx"), "The path while typing");
	ExpectTrue(!field.IsValid(), "scripts/b.sxyx is invalid");

	driver.KeyPress(VKCode_BACKSPACE);
	ExpectInt(events.editing, 2, "Backspace");
	ExpectTrue(field.IsValid(), "Valid again after backspace");

	driver.KeyPress(VKCode_ENTER);
	ExpectInt(events.committed, 2, "Enter commits the path");

	events.setOnBrowse = false;
	field.Browse();
	ExpectInt(events.browses, 2, "Browse()");
	ExpectInt(events.committed, 2, "A browse handler that sets nothing commits nothing");
}

// The material picker steps through names from an enumerator, with no link to a renderer
void TestMaterialPicker(IGRSystem& gr, IGRInputDriver& driver)
{
	struct Names : IGRMaterialEnumerator
	{
		cstr names[3] = { "brick", "glass", "stone" };

		int32 MaterialCount() override
		{
			return 3;
		}

		cstr MaterialName(int32 index) override
		{
			return (index >= 0 && index < 3) ? names[index] : nullptr;
		}
	} enumerator;

	struct Events : IGRMaterialPickerEvents
	{
		int editing = 0;
		int committed = 0;
		HString last;
		int32 lastIndex = -2;
		bool lastValid = false;

		void OnMaterialChanged(IGRWidgetMaterialPicker& picker, cstr name, EGRValueChange change) override
		{
			if (change == EGRValueChange::Editing) editing++; else committed++;
			last = name;
			lastIndex = picker.SelectedIndex();
			lastValid = picker.IsValid();
		}
	} events;

	auto& holder = AddWidgetHolder(gr, "MaterialPicker");
	auto& picker = CreateMaterialPicker(holder.Widget(), enumerator);
	picker.SetEventHandler(&events);
	picker.SetPlaceholder("random");

	picker.SetMaterial("glass", false);
	ExpectInt(picker.SelectedIndex(), 1, "glass is name 1");
	ExpectTrue(picker.IsValid(), "glass is valid");
	ExpectInt(events.committed, 0, "SetMaterial without notify");

	driver.WaitFrames(1);
	ExpectTrue(picker.PreviousButton().Panel().AbsRect().right <= picker.Editor().Panel().AbsRect().left, "The previous arrow is left of the editor");
	ExpectTrue(picker.NextButton().Panel().AbsRect().left >= picker.Editor().Panel().AbsRect().right, "The next arrow is right of the editor");

	driver.Click(Centre(picker.NextButton().Panel()));
	ExpectInt(picker.SelectedIndex(), 2, "Next from glass");
	ExpectEditText(picker.Editor(), "stone", "Name after next");
	ExpectInt(events.committed, 1, "Next commits");
	ExpectTrue(Eq(events.last.c_str(), "stone"), "Name reported after next");

	driver.Click(Centre(picker.NextButton().Panel()));
	ExpectInt(picker.SelectedIndex(), 2, "Next stops at the last name");
	ExpectInt(events.committed, 1, "Next at the last name commits nothing");

	driver.Click(Centre(picker.PreviousButton().Panel()));
	driver.Click(Centre(picker.PreviousButton().Panel()));
	ExpectEditText(picker.Editor(), "brick", "Two steps back");
	driver.Click(Centre(picker.PreviousButton().Panel()));
	ExpectEditText(picker.Editor(), "random", "The placeholder comes before the first name");
	ExpectInt(picker.SelectedIndex(), -1, "The placeholder has no index");
	ExpectTrue(picker.IsValid(), "The placeholder is valid");
	ExpectInt(events.committed, 4, "Three steps back commit three times");

	driver.Click(Centre(picker.PreviousButton().Panel()));
	ExpectEditText(picker.Editor(), "random", "Previous stops at the placeholder");
	ExpectInt(events.committed, 4, "Previous at the placeholder commits nothing");

	// Type an unknown name
	driver.Click(Centre(picker.Editor().Panel()));
	driver.KeyPress(VKCode_END);
	for (int i = 0; i < 6; i++)
	{
		driver.KeyPress(VKCode_BACKSPACE);
	}
	ExpectTrue(picker.IsValid(), "An empty name stands for the placeholder");
	driver.TypeText("xyz");
	ExpectInt(events.editing, 9, "One editing event per keystroke");
	ExpectTrue(!events.lastValid, "xyz is reported invalid");
	ExpectInt(DebugInt(picker.Editor().Panel(), "valid"), 0, "The editor shows xyz as invalid");
	ExpectInt(picker.SelectedIndex(), -1, "An unknown name has no index");

	driver.KeyPress(VKCode_ENTER);
	ExpectInt(events.committed, 5, "Enter commits the unknown name");
	ExpectTrue(Eq(events.last.c_str(), "xyz"), "The committed unknown name");

	// PgDn steps forward from an unknown name to the first name, and PgUp back to the placeholder
	driver.Click(Centre(picker.Editor().Panel()));
	driver.KeyPress(VKCode_PGDOWN);
	ExpectEditText(picker.Editor(), "brick", "PgDn from an unknown name");
	ExpectInt(events.committed, 6, "PgDn commits");
	driver.KeyPress(VKCode_PGUP);
	ExpectEditText(picker.Editor(), "random", "PgUp from the first name");

	// An empty name is committed as the placeholder
	driver.KeyPress(VKCode_END);
	for (int i = 0; i < 6; i++)
	{
		driver.KeyPress(VKCode_BACKSPACE);
	}
	driver.KeyPress(VKCode_ENTER);
	ExpectEditText(picker.Editor(), "random", "An empty name is committed as the placeholder");

	// Without a placeholder the first name is the start, and the old placeholder is unknown
	picker.SetPlaceholder(nullptr);
	ExpectTrue(!picker.IsValid(), "random without the placeholder");
	picker.Advance(-1);
	ExpectEditText(picker.Editor(), "brick", "Previous from an unknown name without a placeholder");
	picker.Advance(-1);
	ExpectInt(picker.SelectedIndex(), 0, "Previous stops at the first name without a placeholder");
	picker.Advance(5);
	ExpectInt(picker.SelectedIndex(), 2, "A big step stops at the last name");

	// The names change, and Refresh looks the name up again
	picker.SetMaterial("marble", false);
	ExpectTrue(!picker.IsValid(), "marble is unknown");
	enumerator.names[2] = "marble";
	picker.Refresh();
	ExpectTrue(picker.IsValid(), "marble after the names changed");
	ExpectInt(picker.SelectedIndex(), 2, "Index of marble");
}

// The float range clamps both ends to the limits and keeps the lower end at or below the upper end
void TestFloatRange(IGRSystem& gr, IGRInputDriver& driver)
{
	struct Events : IGRFloatRangeEvents
	{
		int editing = 0;
		int committed = 0;
		double lower = -1;
		double upper = -1;

		void OnRangeChanged(IGRWidgetFloatRange&, double lowerValue, double upperValue, EGRValueChange change) override
		{
			if (change == EGRValueChange::Editing) editing++; else committed++;
			lower = lowerValue;
			upper = upperValue;
		}
	} events;

	auto& holder = AddWidgetHolder(gr, "FloatRange");
	auto& range = CreateFloatRange(holder.Widget(), 0.0, 10.0);
	range.SetEventHandler(&events);

	ExpectDouble(range.Lower(), 0.0, "The range starts at the minimum");
	ExpectDouble(range.Upper(), 10.0, "The range starts at the maximum");

	range.SetRange(2.0, 8.0, false);
	ExpectEditText(range.LowerEditor(), "2", "Lower box");
	ExpectEditText(range.UpperEditor(), "8", "Upper box");
	ExpectInt(events.committed, 0, "SetRange without notify");

	driver.WaitFrames(1);
	ExpectTrue(range.UpperEditor().Panel().AbsRect().left >= range.LowerEditor().Panel().AbsRect().right, "The upper box is right of the lower box");

	driver.Click(Centre(range.LowerEditor().Panel()));
	driver.KeyPress(VKCode_END);
	driver.KeyPress(VKCode_BACKSPACE);
	driver.TypeText("9");
	ExpectInt(DebugInt(range.LowerEditor().Panel(), "valid"), 0, "A lower end above the upper end is invalid");
	ExpectInt(events.editing, 2, "One editing event per keystroke");
	ExpectDouble(events.lower, 8.0, "The lower end is reported clamped to the upper end while editing");
	ExpectDouble(range.Lower(), 2.0, "Typing does not commit");

	driver.KeyPress(VKCode_ENTER);
	ExpectDouble(range.Lower(), 8.0, "The lower end is clamped to the upper end");
	ExpectEditText(range.LowerEditor(), "8", "The lower box after the clamp");
	ExpectInt(DebugInt(range.LowerEditor().Panel(), "valid"), 1, "The clamped value is valid");
	ExpectInt(events.committed, 1, "Enter commits");
	ExpectFocus(gr, range.UpperEditor().Panel(), "Enter moves on to the upper box");

	driver.KeyPress(VKCode_END);
	driver.KeyPress(VKCode_BACKSPACE);
	driver.TypeText("12");
	ExpectInt(DebugInt(range.UpperEditor().Panel(), "valid"), 0, "12 is beyond the limit");
	driver.KeyPress(VKCode_ENTER);
	ExpectDouble(range.Upper(), 10.0, "The upper end is clamped to the limit");
	ExpectEditText(range.UpperEditor(), "10", "The upper box after the clamp");
	ExpectInt(events.committed, 2, "Second commit");

	range.SetRange(9.0, 1.0, true);
	ExpectDouble(range.Lower(), 1.0, "SetRange swaps reversed ends, lower");
	ExpectDouble(range.Upper(), 9.0, "SetRange swaps reversed ends, upper");
	ExpectInt(events.committed, 3, "SetRange with notify");

	range.SetLimits(5.0, -5.0);
	ExpectDouble(range.MinValue(), -5.0, "SetLimits swaps reversed limits, min");
	ExpectDouble(range.MaxValue(), 5.0, "SetLimits swaps reversed limits, max");
	ExpectDouble(range.Upper(), 5.0, "The upper end is clamped to the new limits");

	range.SetDecimalPlaces(2);
	range.SetRange(1.234, 2.5, false);
	ExpectEditText(range.LowerEditor(), "1.23", "Two decimal places");
	ExpectEditText(range.UpperEditor(), "2.5", "Trailing zeros are removed");

	// Text that is not a number is invalid, and committing it restores the value
	driver.Click(Centre(range.LowerEditor().Panel()));
	driver.KeyPress(VKCode_END);
	for (int i = 0; i < 4; i++)
	{
		driver.KeyPress(VKCode_BACKSPACE);
	}
	driver.TypeText("-");
	ExpectInt(DebugInt(range.LowerEditor().Panel(), "valid"), 0, "A lone minus sign is invalid");
	driver.KeyPress(VKCode_ENTER);
	ExpectDouble(range.Lower(), 1.234, "Committing text that is not a number keeps the value");
	ExpectEditText(range.LowerEditor(), "1.23", "Committing text that is not a number restores the box");
}

// The property tree reports edits as they are typed and after the write back, shows out of range values as invalid, and shows integers with the hex view metadata in hex
void TestPropertyTreeEditsAndHexView(IGRSystem& gr, IGRInputDriver& driver)
{
	struct Target : Reflection::VisitationTarget
	{
		int32 Count = 42;
		float Scale = 1.5f;

		void Visit(Reflection::IReflectionVisitor& v) override
		{
			Reflection::Section section(v, "Target");
			ROCOCO_REFLECT_EX(v, Count, Reflection::Mutable().Range(Count, 0, 100).AddHexView());
			ROCOCO_REFLECT_EX(v, Scale, Reflection::Mutable().Range(Scale, 0.0f, 2.0f));
		}
	} target;

	struct Population : IGRPropertyEditorPopulationEvents
	{
		IGRWidgetEditBox* editors[4] = { nullptr, nullptr, nullptr, nullptr };
		int count = 0;

		void OnAddNameValue(IGRWidgetText&, IGRWidgetEditBox& editor) override
		{
			if (count < 4) editors[count] = &editor;
			count++;
		}
	} population;

	struct Changes : IGRPropertyEditorChangeEvents
	{
		int editing = 0;
		int committed = 0;
		HString field;
		HString text;

		void OnPropertyChanged(cstr fieldName, cstr newText, EGRValueChange change, IGRWidgetEditBox&) override
		{
			if (change == EGRValueChange::Editing) editing++; else committed++;
			field = fieldName;
			text = newText;
		}
	} changes;

	auto& client = PrepTestFrame(gr, "PropertyTree");
	auto& holder = AddConstantDivision(client.Widget(), { 400, 300 });

	PropertyEditorSpec spec;
	auto& tree = CreatePropertyEditorTree(holder.Widget(), population, spec);
	tree.SetRowHeight(24);
	tree.SetChangeHandler(&changes);
	tree.View(target.Visitation());

	driver.WaitFrames(2);
	ExpectInt(population.count, 2, "Two fields");

	auto& countEditor = *population.editors[0];
	auto& scaleEditor = *population.editors[1];

	ExpectDebugText(countEditor.Panel(), "hexv", "0x0000002A", "Count shown in hex");
	ExpectDebugText(scaleEditor.Panel(), "hexv", nullptr, "Scale has no hex view");

	driver.Click(Centre(countEditor.Panel()));
	ExpectFocus(gr, countEditor.Panel(), "Clicking the Count editor");
	driver.KeyPress(VKCode_END);
	driver.TypeText("7");
	ExpectInt(changes.editing, 1, "A keystroke is reported");
	ExpectTrue(Eq(changes.field.c_str(), "Count"), "The field name of the edit");
	ExpectTrue(Eq(changes.text.c_str(), "427"), "The text of the edit");
	ExpectInt(target.Count, 42, "Typing does not write back");
	ExpectInt(DebugInt(countEditor.Panel(), "valid"), 0, "427 is out of range");

	driver.KeyPress(VKCode_ENTER);
	ExpectInt(target.Count, 100, "The write back clamps to the range, as before");
	ExpectInt(changes.committed, 1, "The write back is reported");
	ExpectTrue(Eq(changes.text.c_str(), "100"), "The committed text is the clamped value");
	ExpectInt(DebugInt(countEditor.Panel(), "valid"), 1, "The clamped value is valid");
	ExpectDebugText(countEditor.Panel(), "hexv", "0x00000064", "Count in hex after the write back");

	ExpectFocus(gr, scaleEditor.Panel(), "Enter moves on to the Scale editor");
	driver.KeyPress(VKCode_HOME);
	driver.TypeText("5");
	ExpectInt(DebugInt(scaleEditor.Panel(), "valid"), 0, "A Scale above 2 is out of range");
	ExpectTrue(Eq(changes.field.c_str(), "Scale"), "The field name of the second edit");
}

// Records what a foreign host hands to its content
struct RecordingForeignContent : IGRForeignContent
{
	int32 renders = 0;
	int32 clicks = 0;
	int32 downs = 0;
	int32 ups = 0;
	int32 wheels = 0;
	int32 moves = 0;
	int32 movesOutsideHost = 0;
	int32 keys = 0;
	int32 destroyed = 0;
	GuiRect lastRenderRect{ 0,0,0,0 };

	void OnForeignRender(IGRPanel& hostPanel, IGRRenderContext&) override
	{
		renders++;
		lastRenderRect = hostPanel.AbsRect();
	}

	EGREventRouting OnForeignCursorClick(IGRPanel&, GRCursorEvent& ce) override
	{
		clicks++;
		if (ce.click.LeftButtonDown) downs++;
		if (ce.click.LeftButtonUp) ups++;
		if (ce.click.MouseVWheel) wheels++;
		return EGREventRouting::Terminate;
	}

	EGREventRouting OnForeignCursorMove(IGRPanel& hostPanel, GRCursorEvent& ce) override
	{
		moves++;
		if (!IsPointInRect(ce.position, hostPanel.AbsRect()))
		{
			movesOutsideHost++;
		}
		return EGREventRouting::Terminate;
	}

	EGREventRouting OnForeignKeyEvent(IGRPanel&, GRKeyEvent&) override
	{
		keys++;
		return EGREventRouting::Terminate;
	}

	void OnForeignHostDestroyed(IGRPanel&) override
	{
		destroyed++;
	}
};

// A widget that counts the cursor moves routed to it and passes them on
struct MoveCountingWidget : KeyCountingWidget
{
	int moves = 0;

	MoveCountingWidget(IGRPanel& _panel) : KeyCountingWidget(_panel)
	{
	}

	EGREventRouting OnCursorMove(GRCursorEvent&) override
	{
		moves++;
		return EGREventRouting::NextHandler;
	}

	cstr GetImplementationTypeName() const override { return "MoveCountingWidget"; }
};

// A frame bound later is offered the cursor first. Once collapsed it must pass the moves to the frame beneath, even before the next layout
void TestCollapsedFrameIgnoresCursorMoves(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& lower = PrepTestFrame(gr, "LowerFrame");

	struct : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel) override
		{
			return *new MoveCountingWidget(panel);
		}
	} factory;

	auto& counter = static_cast<MoveCountingWidget&>(gr.AddWidget(lower.Panel(), factory));
	counter.Panel().SetExpandToParentHorizontally().SetExpandToParentVertically();

	auto& upper = gr.BindFrame(GRIdWidget{ "UpperFrame" });
	upper.MenuBar().Panel().Parent()->SetCollapsed(true);

	driver.WaitFrames(1);
	Vec2i centre = Centre(counter.Panel());

	driver.MoveTo(centre);
	driver.MoveTo(centre + Vec2i{ 5, 5 });
	ExpectInt(counter.moves, 0, "The visible upper frame takes the cursor moves");

	// Collapse the upper frame without a layout, so its rect is stale
	upper.Panel().SetCollapsed(true);
	driver.MoveTo(centre);
	ExpectTrue(counter.moves > 0, "A move over a collapsed frame reaches the frame beneath, before a layout");

	int movesBefore = counter.moves;
	driver.WaitFrames(1);
	driver.MoveTo(centre + Vec2i{ 5, 5 });
	ExpectTrue(counter.moves > movesBefore, "A move over a collapsed frame reaches the frame beneath, after a layout");

	upper.Panel().SetCollapsed(false);
	driver.WaitFrames(1);
	movesBefore = counter.moves;
	driver.MoveTo(centre);
	ExpectInt(counter.moves, movesBefore, "The upper frame, shown again, takes the cursor moves again");
}

// A foreign host gets the clicks, moves, wheel and keys over its own area. A button down focuses it and captures the cursor, so a drag that ends outside the host
// still ends in it. A child of the host and a sibling drawn after it take the clicks that land on them. Deleting the host tells the content
void TestForeignHostRoutesInput(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "ForeignHost");
	client.Panel().SetLayoutDirection(ELayoutDirection::None);

	auto& host = CreateForeignHost(client.Widget());
	host.Panel().SetConstantSpan({ 400, 300 }).SetParentOffset({ 50, 50 }).SetDesc("Host");
	host.Panel().SetLayoutDirection(ELayoutDirection::None);

	auto& child = CreateDivision(host.Widget());
	child.Panel().SetConstantSpan({ 50, 50 }).SetParentOffset({ 300, 200 }).SetDesc("HostChild");

	// The sibling comes after the host, so it is drawn over the host's top left corner
	auto& overlay = CreateDivision(client.Widget());
	overlay.Panel().SetConstantSpan({ 100, 100 }).SetParentOffset({ 60, 60 }).SetDesc("Overlay");

	RecordingForeignContent content;
	host.SetContent(&content);
	ExpectTrue(host.Content() == &content, "The host gives back its content");

	driver.WaitFrames(1);
	ExpectRect(host.Panel(), { 50, 50, 450, 350 }, "Host rect");
	ExpectTrue(content.renders > 0, "The host renders its content");
	ExpectRect(host.Panel(), content.lastRenderRect, "The content renders in the host rect");

	ExpectTrue(host.IsInOwnArea({ 300, 300 }), "A point on the host only is in its own area");
	ExpectTrue(!host.IsInOwnArea(Centre(overlay.Panel())), "A point on the overlay is not in the host's own area");
	ExpectTrue(!host.IsInOwnArea(Centre(child.Panel())), "A point on the host's child is not in its own area");
	ExpectTrue(!host.IsInOwnArea({ 500, 300 }), "A point outside the host is not in its own area");

	driver.Click({ 300, 300 });
	ExpectInt(content.downs, 1, "Left button down on the host");
	ExpectInt(content.ups, 1, "Left button up on the host");
	ExpectFocus(gr, host.Panel(), "Clicking the host focuses it");
	ExpectInt(DebugInt(host.Panel(), "captured"), 0, "The capture ends when the button is up");
	ExpectInt(DebugInt(host.Panel(), "held"), 0, "No buttons held after the click");

	int32 clicksBefore = content.clicks;
	driver.Click(Centre(overlay.Panel()));
	driver.Click(Centre(child.Panel()));
	ExpectInt(content.clicks, clicksBefore, "Clicks on the overlay and on the host's child do not reach the content");

	driver.KeyPress(VKCode_Q, 'q');
	ExpectInt(content.keys, 2, "Key down and key up reach the focused host");

	// Drag out of the host and release outside it
	driver.MoveTo({ 300, 300 });
	driver.ButtonDown(EGRMouseButton::Left);
	ExpectInt(DebugInt(host.Panel(), "captured"), 1, "A button down captures the cursor");
	driver.MoveTo({ 600, 300 });
	driver.MoveTo({ 700, 500 });
	ExpectTrue(content.movesOutsideHost >= 2, "The captured host gets the moves outside its rect");
	driver.ButtonUp(EGRMouseButton::Left);
	ExpectInt(content.ups, 2, "The button up outside the host reaches the content");
	ExpectInt(DebugInt(host.Panel(), "captured"), 0, "The capture ends with the button up outside the host");

	int32 movesBefore = content.moves;
	driver.MoveTo({ 700, 400 });
	ExpectInt(content.moves, movesBefore, "Moves outside the host without a capture do not reach the content");

	driver.MoveTo({ 300, 300 });
	driver.Wheel(120);
	ExpectInt(content.wheels, 1, "The wheel over the host reaches the content");

	host.Panel().MarkForDelete();
	driver.WaitFrames(2);
	ExpectInt(content.destroyed, 1, "Deleting the host tells the content");
}

// A compact colour picker is only as wide as its swatch and four boxes that each fit three digits, with the gaps, and is left aligned in a parent that is wider.
// A picker that is not compact expands to the width of its parent
void TestColourPickerCompact(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& holder = AddWidgetHolder(gr, "CompactColourPicker");
	auto& picker = CreateColourPicker(holder.Widget());
	ExpectTrue(!picker.IsCompact(), "A colour picker is not compact by default");
	driver.WaitFrames(2);
	ExpectInt(Width(picker.Panel().AbsRect()), 400, "The picker expands to its parent");

	picker.SetCompact(true);
	ExpectTrue(picker.IsCompact(), "The picker is compact after SetCompact");
	driver.WaitFrames(2);

	int32 digits = gr.Fonts().EvaluateMinimalSpan(GRFontId::NONE, to_fstring("255"), Vec2i{ 0, 0 }).x;
	int32 channelWidth = digits + 2 * 4 + 2;
	int32 height = Height(picker.Panel().AbsRect());
	ExpectInt(height, 24, "The picker's height");

	for (int32 i = 0; i < 4; i++)
	{
		ExpectInt(Width(picker.ChannelEditor(i)->Panel().AbsRect()), channelWidth, "A channel box fits three digits and its indent");
	}

	ExpectInt(Width(picker.Swatch().Panel().AbsRect()), height, "The swatch is square");
	ExpectInt(Width(picker.Panel().AbsRect()), height + 4 * channelWidth + 4 * 2, "The compact picker is its parts and the gaps between them");
	ExpectInt(picker.CompactWidth(height), Width(picker.Panel().AbsRect()), "The picker reports the width it is when compact");
	ExpectInt(picker.Panel().AbsRect().left, holder.Panel().AbsRect().left, "The compact picker is left aligned");
	ExpectTrue(Width(picker.Panel().AbsRect()) < 400, "The compact picker leaves room in a wide parent");

	picker.SetCompact(false);
	driver.WaitFrames(2);
	ExpectInt(Width(picker.Panel().AbsRect()), 400, "The picker expands again when it is no longer compact");
}

struct RecordingEdgeEvents : IGREdgeDraggerEvents
{
	int32 begins = 0;
	int32 moves = 0;
	int32 ends = 0;
	int32 lastDelta = 0;

	void OnEdgeDragged(IGRWidgetEdgeDragger&, EGREdgeDragPhase phase, int32 deltaX) override
	{
		switch (phase)
		{
		case EGREdgeDragPhase::Begin: begins++; break;
		case EGREdgeDragPhase::Move: moves++; break;
		case EGREdgeDragPhase::End: ends++; break;
		}

		lastDelta = deltaX;
	}
};

// The edge dragger tells its handler of a drag live, with the distance moved since the button went down, captures the cursor so the button up still reaches it outside its strip,
// and ignores clicks that are not on it
void TestEdgeDragger(IGRSystem& gr, IGRInputDriver& driver)
{
	auto& client = PrepTestFrame(gr, "EdgeDragger");
	client.Panel().SetLayoutDirection(ELayoutDirection::None);

	auto& panel = CreateDivision(client.Widget());
	panel.Panel().SetConstantSpan({ 300, 200 }).SetParentOffset({ 200, 0 }).SetDesc("Panel");

	auto& edge = CreateEdgeDragger(client.Widget());
	edge.Panel().SetConstantSpan({ 6, 200 }).SetParentOffset({ 194, 0 }).SetDesc("Edge");

	RecordingEdgeEvents events;
	edge.SetEventHandler(&events);

	driver.WaitFrames(2);
	ExpectRect(edge.Panel(), { 194, 0, 200, 200 }, "The edge strip");
	ExpectTrue(!edge.IsDragging(), "The edge is not being dragged to begin with");

	// A click on the panel is not on the strip
	driver.Click({ 300, 100 });
	ExpectInt(events.begins, 0, "A click on the panel does not begin a drag");

	driver.MoveTo({ 197, 100 });
	driver.ButtonDown(EGRMouseButton::Left);
	ExpectInt(events.begins, 1, "The button down on the strip begins a drag");
	ExpectTrue(edge.IsDragging(), "The edge is being dragged");
	ExpectInt(events.lastDelta, 0, "The drag begins with a delta of 0");

	driver.MoveTo({ 150, 100 });
	ExpectInt(events.moves, 1, "A move gives one event");
	ExpectInt(events.lastDelta, -47, "The delta is the distance moved since the button went down");

	// The cursor is far from the strip now, and the moves still reach it
	driver.MoveTo({ 20, 100 });
	ExpectInt(events.lastDelta, -177, "The moves reach the captured strip when the cursor is far from it");
	ExpectInt(events.ends, 0, "The drag has not ended");

	driver.ButtonUp(EGRMouseButton::Left);
	ExpectInt(events.ends, 1, "The button up ends the drag, though the cursor is not over the strip");
	ExpectInt(events.lastDelta, -177, "The final delta");
	ExpectTrue(!edge.IsDragging(), "The edge is not being dragged after the button up");

	int32 movesBefore = events.moves;
	driver.MoveTo({ 100, 100 });
	ExpectInt(events.moves, movesBefore, "Moves after the drag are not reported");

	// A handler that is removed hears nothing
	edge.SetEventHandler(nullptr);
	driver.MoveTo({ 197, 100 });
	driver.ButtonDown(EGRMouseButton::Left);
	driver.ButtonUp(EGRMouseButton::Left);
	ExpectInt(events.begins, 1, "A removed handler is not told");
}

void RunTests()
{
	// Tests for the property widgets and the edit box features they need, registered first
	RunInputTest("TestEditBoxOverwriteMode", TestEditBoxOverwriteMode);
	RunInputTest("TestEditBoxOverwriteKeepsCapacity", TestEditBoxOverwriteKeepsCapacity);
	RunInputTest("TestEditBoxValidator", TestEditBoxValidator);
	RunLayoutTest("TestEditBoxHexView", TestEditBoxHexView);
	RunInputTest("TestColourPicker", TestColourPicker);
	RunInputTest("TestColourPickerCompact", TestColourPickerCompact);
	RunInputTest("TestEdgeDragger", TestEdgeDragger);
	RunInputTest("TestPathField", TestPathField);
	RunInputTest("TestMaterialPicker", TestMaterialPicker);
	RunInputTest("TestFloatRange", TestFloatRange);
	RunInputTest("TestPropertyTreeEditsAndHexView", TestPropertyTreeEditsAndHexView);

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
	RunInputTest("TestEditBoxConsumesKeyUpOfKeysItUsed", TestEditBoxConsumesKeyUpOfKeysItUsed);
	RunInputTest("TestForeignHostRoutesInput", TestForeignHostRoutesInput);
	RunInputTest("TestCollapsedFrameIgnoresCursorMoves", TestCollapsedFrameIgnoresCursorMoves);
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