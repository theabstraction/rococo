// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.types.h>
#include <rococo.events.h>
#include <rococo.graphics.types.h>

namespace Rococo
{
	struct KeyboardEventEx;
	struct MouseEvent;

	namespace Graphics
	{
		struct IGuiRenderContext;
	}

	ROCOCO_INTERFACE IUIElement
	{
		// Route a keyboard event to the element. Returns false to redirect event to the parent element
		virtual bool OnKeyboardEvent(const KeyboardEventEx & key) = 0;
		virtual void OnRawMouseEvent(const MouseEvent& ev) = 0;
		virtual void OnMouseMove(Vec2i cursorPos, Vec2i delta, int dWheel) = 0;
		virtual void OnMouseLClick(Vec2i cursorPos, bool clickedDown) = 0;
		virtual void OnMouseRClick(Vec2i cursorPos, bool clickedDown) = 0;
		virtual void Render(Graphics::IGuiRenderContext& rc, const GuiRect& absRect) = 0;
	};

	struct UIPopulate : public Rococo::Events::EventArgs
	{
		IUIElement* renderElement;
		cstr name;
	};
}
