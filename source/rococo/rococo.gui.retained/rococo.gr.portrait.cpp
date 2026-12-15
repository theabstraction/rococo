// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.gui.retained.ex.h>
#include <rococo.maths.i32.h>
#include <rococo.strings.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Strings;

namespace GRANON
{
	struct GRPortrait : IGRWidgetPortrait, IGRWidgetLayout, IGRWidgetSupervisor, IGRWidgetDebugger
	{
		IGRPanel& panel;

		IGRImage* image = nullptr;
		HString imagePath;

		IGRWidgetDivision* clientArea;

		GRPortrait(IGRPanel& owningPanel) : panel(owningPanel)
		{
		}

		virtual ~GRPortrait()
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

		void PostConstruct()
		{
			clientArea = &CreateDivision(*this);
			panel.SetExpandToParentHorizontally();
			panel.SetExpandToParentVertically();
		}

		void LayoutBeforeFit() override
		{

		}

		// Rects are relative to the top left of the portrait panel, so that layout does not depend on absolute positions, which are only computed after layout
		GuiRect imageRect{ 0, 0, 0, 0 };
		GuiRect band1Rect{ 0, 0, 0, 0 };
		GuiRect band2Rect{ 0, 0, 0, 0 };

		void ComputeRects()
		{
			imageRect = GuiRect{ 0, 0, 0, 0 };
			band1Rect = GuiRect{ 0, 0, 0, 0 };
			band2Rect = GuiRect{ 0, 0, 0, 0 };

			Vec2i targetSpan = panel.Span();
			GuiRect targetRect{ 0, 0, targetSpan.x, targetSpan.y };

			if (!image)
			{
				imageRect = targetRect;
				return;
			}

			Vec2i span = image->Span();
			if (span.x == 0 || span.y == 0)
			{
				imageRect = targetRect;
				return;
			}

			if (targetSpan.x <= 0 || targetSpan.y <= 0)
			{
				return;
			}

			double aspectRatio = span.x / (double)span.y;
			double targetAspectRatio = targetSpan.x / (double)targetSpan.y;

			if (aspectRatio == targetAspectRatio)
			{
				imageRect = targetRect;
				return;
			}

			Vec2i centre = Centre(targetRect);

			if (aspectRatio > targetAspectRatio)
			{
				int32 correctedHeight = (int)(targetSpan.x / aspectRatio);
				targetRect.top = centre.y - correctedHeight / 2;
				targetRect.bottom = centre.y + correctedHeight / 2;
				imageRect = targetRect;
				band1Rect = GuiRect{ targetRect.left, 0, targetRect.right, targetRect.top };
				band2Rect = GuiRect{ targetRect.left, targetRect.bottom, targetRect.right, targetSpan.y };
			}
			else
			{
				int32 correctedWidth = (int)(aspectRatio * targetSpan.y);
				targetRect.left = centre.x - correctedWidth / 2;
				targetRect.right = centre.x + correctedWidth / 2;
				imageRect = targetRect;
				band1Rect = GuiRect{ 0, targetRect.top, targetRect.left, targetRect.bottom };
				band2Rect = GuiRect{ targetRect.right, targetRect.top, targetSpan.x, targetRect.bottom };
			}
		}

		void LayoutBeforeExpand() override
		{
		}

		// Our span is final by the time this is called, and our client area has not yet been expanded, so its descendants lay out against this frame's image rect
		void LayoutAfterExpand() override
		{
			ComputeRects();
			clientArea->Panel().SetConstantSpan(Span(imageRect));

			GRAnchorPadding padding;
			padding.left = imageRect.left;
			padding.top = imageRect.top;
			padding.right = 0;
			padding.bottom = 0;
			panel.Set(padding);
		}

		EGREventRouting OnCursorClick(GRCursorEvent&) override
		{
			return EGREventRouting::NextHandler;
		}

		void OnCursorEnter() override
		{

		}

		void OnCursorLeave() override
		{
		}

		EGREventRouting OnCursorMove(GRCursorEvent&) override
		{
			return EGREventRouting::NextHandler;
		}

		EGREventRouting OnKeyEvent(GRKeyEvent&) override
		{
			return EGREventRouting::NextHandler;
		}

		IGRPanel& Panel() override
		{
			return panel;
		}

		IGRWidgetDivision& ClientArea() override
		{
			return *clientArea;
		}

		static GuiRect ToAbsolute(const GuiRect& relativeRect, Vec2i origin)
		{
			return GuiRect{ relativeRect.left + origin.x, relativeRect.top + origin.y, relativeRect.right + origin.x, relativeRect.bottom + origin.y };
		}

		void Render(IGRRenderContext& g) override
		{
			Vec2i origin = TopLeft(panel.AbsRect());

			if (image)
			{
				g.DrawImageStretched(*image, ToAbsolute(imageRect, origin));
				g.Flush();
			}

			RGBAb bandColour = clientArea->Panel().GetColour(EGRSchemeColourSurface::PORTRAIT_BAND_COLOUR, GRWRS());
			g.DrawRect(ToAbsolute(band1Rect, origin), bandColour);
			g.Flush();
			g.DrawRect(ToAbsolute(band2Rect, origin), bandColour);
			g.Flush();
		}

		IGRWidgetPortrait& SetImagePath(cstr imagePath) override
		{
			this->imagePath = imagePath ? imagePath : "";
			image = this->imagePath.length() == 0 ? nullptr : panel.Root().Custodian().CreateImageFromPath("portrait", imagePath);
			return *this;
		}

		Vec2i ImageSpan() const override
		{
			return image ? image->Span() : Vec2i{ 0,0 };
		}

		EGREventRouting OnChildEvent(GRWidgetEvent&, IGRWidget&) override
		{
			return EGREventRouting::NextHandler;
		}

		Vec2i EvaluateMinimalSpan() const
		{
			Vec2i extraSpan;
			extraSpan.x = panel.Padding().left + panel.Padding().right;
			extraSpan.y = panel.Padding().top + panel.Padding().bottom;
			return image ? image->Span() + extraSpan : extraSpan;
		}

		EGRQueryInterfaceResult QueryInterface(IGRBase** ppOutputArg, cstr interfaceId) override
		{
			if (QueryForParticularInterface<IGRWidgetDebugger>(this, ppOutputArg, interfaceId) == EGRQueryInterfaceResult::SUCCESS)
			{
				return EGRQueryInterfaceResult::SUCCESS;
			}

			auto result = QueryForParticularInterface<IGRWidgetLayout, GRPortrait>(this, ppOutputArg, interfaceId);
			if (result == EGRQueryInterfaceResult::SUCCESS)
			{
				return result;
			}
			return QueryForParticularInterface<IGRWidgetPortrait, GRPortrait>(this, ppOutputArg, interfaceId);
		}

		IGRWidget& Widget()
		{
			return *this;
		}

		void AppendToDebugger(Rococo::Strings::StringBuilder& sb) override
		{
			sb << ", im " << (image != nullptr ? "1" : "0");
		}

		cstr GetImplementationTypeName() const override
		{
			return "GRPortrait";
		}
	};

	struct GRPortraitFactory : IGRWidgetFactory
	{
		IGRWidget& CreateWidget(IGRPanel& panel)
		{
			auto* portrait = new GRPortrait(panel);
			portrait->PostConstruct();
			return *portrait;
		}
	};
}

namespace Rococo::Gui
{
	ROCOCO_GUI_RETAINED_API cstr IGRWidgetPortrait::InterfaceId()
	{
		return "IGRWidgetPortrait";
	}

	ROCOCO_GUI_RETAINED_API IGRWidgetPortrait& CreatePortrait(IGRWidget& parent)
	{
		GRANON::GRPortraitFactory factory;
		auto& gr = parent.Panel().Root().GR();
		auto& widget = gr.AddWidget(parent.Panel(), factory);
		IGRWidgetPortrait* portrait = Cast<IGRWidgetPortrait>(widget);
		return *portrait;
	}
}