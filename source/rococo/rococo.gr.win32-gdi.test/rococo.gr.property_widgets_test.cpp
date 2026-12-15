// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// A demonstration of the GR property widgets: run the GDI test with the command line (PropertyWidgets)
#include <rococo.types.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.gr.client.h>
#include <rococo.gui.retained.ex.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

void RunMessageLoop(IGRClientWindow& client);
void UseTestColourScheme(IGRWidgetMainFrame& frame);

namespace
{
	// The GDI host supplies the colour dialog, so GR itself does not depend on any dialog
	struct Win32ColourDialog : IGRColourDialog
	{
		bool TryPickColour(IGRWidgetColourPicker& picker, RGBAb initialColour, RGBAb& chosenColour) override
		{
			RGBAb colour = initialColour;
			if (!OS::TryGetColourFromDialog(colour, GetCustodian(picker.Panel()).Owner()))
			{
				return false;
			}

			chosenColour = colour;
			return true;
		}
	};

	struct DemoMaterials : IGRMaterialEnumerator
	{
		cstr names[5] = { "brick", "concrete", "glass", "marble", "stone" };

		int32 MaterialCount() override
		{
			return 5;
		}

		cstr MaterialName(int32 index) override
		{
			return (index >= 0 && index < 5) ? names[index] : nullptr;
		}
	};

	struct SxyOnly : IGREditValidator
	{
		bool IsTextValid(IGRWidgetEditBox&, cstr text) override
		{
			return EndsWith(text, ".sxy");
		}
	};

	// Shows the last event of each widget in a status line
	struct DemoEvents : IGRColourPickerEvents, IGRPathFieldEvents, IGRMaterialPickerEvents, IGRFloatRangeEvents
	{
		IGRWidgetText* status = nullptr;
		int browseCount = 0;

		static cstr ChangeName(EGRValueChange change)
		{
			return change == EGRValueChange::Editing ? "editing" : "committed";
		}

		void Show(cstr text)
		{
			if (status)
			{
				status->SetText(text);
			}
		}

		void OnColourChanged(IGRWidgetColourPicker&, RGBAb colour, EGRValueChange change) override
		{
			char text[128];
			SafeFormat(text, "Colour %s: %u %u %u %u", ChangeName(change), (uint32)colour.red, (uint32)colour.green, (uint32)colour.blue, (uint32)colour.alpha);
			Show(text);
		}

		// The demo has no path editor: browsing steps through some example paths, which the validator accepts or rejects
		void OnBrowse(IGRWidgetPathField& field) override
		{
			static const cstr examples[3] = { "!scripts/demo.sxy", "!scripts/demo.txt", "!tests/greatsex.test.sxy" };
			field.SetPath(examples[browseCount++ % 3], true);
		}

		void OnPathChanged(IGRWidgetPathField& field, cstr path, EGRValueChange change) override
		{
			char text[400];
			SafeFormat(text, "Path %s: %s%s", ChangeName(change), path, field.IsValid() ? "" : " (invalid)");
			Show(text);
		}

		void OnMaterialChanged(IGRWidgetMaterialPicker& picker, cstr name, EGRValueChange change) override
		{
			char text[400];
			SafeFormat(text, "Material %s: %s, index %d%s", ChangeName(change), name, picker.SelectedIndex(), picker.IsValid() ? "" : " (unknown)");
			Show(text);
		}

		void OnRangeChanged(IGRWidgetFloatRange&, double lower, double upper, EGRValueChange change) override
		{
			char text[128];
			SafeFormat(text, "Range %s: %g to %g", ChangeName(change), lower, upper);
			Show(text);
		}
	};

	IGRWidgetText& AddLabel(IGRWidget& parent, cstr text)
	{
		GRAlignmentFlags alignment;
		alignment.Add(EGRAlignment::Left).Add(EGRAlignment::VCentre);
		auto& label = CreateText(parent).SetText(text).SetAlignment(alignment, { 4, 0 });
		label.Panel().SetExpandToParentHorizontally().SetConstantHeight(24);
		return label;
	}
}

void TestPropertyWidgets(IGRClientWindow& client)
{
	auto& gr = client.GRSystem();

	GRIdWidget mainFrame{ "Main-Frame" };
	auto& frame = gr.BindFrame(mainFrame);
	frame.MenuBar().Panel().Parent()->SetCollapsed(true);

	SetSchemeColours_ThemeGrey(gr.Root().Scheme());
	UseTestColourScheme(frame);

	auto& column = CreateDivision(frame.ClientArea().Widget());
	column.Panel().SetLayoutDirection(ELayoutDirection::TopToBottom).SetConstantWidth(480).SetExpandToParentVertically().SetChildPadding(4);
	column.Panel().Set(GRAnchorPadding{ 8, 8, 8, 8 });

	static Win32ColourDialog colourDialog;
	static DemoMaterials materials;
	static SxyOnly sxyOnly;
	static DemoEvents events;

	AddLabel(column.Widget(), "Colour: click the swatch for the colour dialog, or type 0-255 in the channel boxes");
	auto& colourPicker = CreateColourPicker(column.Widget());
	colourPicker.SetColourDialog(&colourDialog).SetEventHandler(&events);
	colourPicker.SetColour(RGBAb(255, 128, 0, 192), false);

	AddLabel(column.Widget(), "Path: '...' raises OnBrowse; paths that do not end in .sxy are red");
	auto& pathField = CreatePathField(column.Widget());
	pathField.SetEventHandler(&events).SetValidator(&sxyOnly);
	pathField.SetPath("!scripts/demo.sxy", false);

	AddLabel(column.Widget(), "Material: arrows or PgUp/PgDn step through the names; unknown names are red");
	auto& materialPicker = CreateMaterialPicker(column.Widget(), materials);
	materialPicker.SetPlaceholder("random").SetEventHandler(&events);
	materialPicker.SetMaterial("glass", false);

	AddLabel(column.Widget(), "Range: 0 to 100, the lower end never above the upper end");
	auto& range = CreateFloatRange(column.Widget(), 0.0, 100.0);
	range.SetDecimalPlaces(2).SetEventHandler(&events);
	range.SetRange(25.0, 75.0, false);

	AddLabel(column.Widget(), "Integer with a hex view when not editing; Insert toggles overwrite mode");
	auto& hexBox = CreateEditBox(column.Widget(), &GetI32Filter(), 12);
	hexBox.Panel().SetExpandToParentHorizontally().SetConstantHeight(24);
	hexBox.SetHexView(8);
	hexBox.SetText("48879");

	events.status = &AddLabel(column.Widget(), "Events appear here");

	RunMessageLoop(client);
}
