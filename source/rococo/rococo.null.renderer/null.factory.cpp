// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The window factory and the null main window of the null renderer.
// The null window is a real Win32 window that is never shown, so the host's message loop, WM_QUIT and window handles work as with DX11, under Wine's null display driver too
#include <rococo.api.h>
#define WIN32_LEAN_AND_MEAN
#include <rococo.target.h>
#define NOMINMAX
#include <Windows.h>
#include "null.renderer.internal.h"
#include <rococo.win32.rendering.h>
#include <rococo.window.h>
#include <rococo.strings.h>
#include <stdio.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::NullRenderer;

namespace
{
	constexpr cstr NULL_WINDOW_CLASS = "Rococo-Null-Renderer-Window";

	Vec2i DEFAULT_NULL_SCREEN_SPAN = { 1280, 720 };

	struct NullGraphicsWindow : IGraphicsWindow, Windows::IWindow
	{
		HWND hWnd = nullptr;
		WindowSpec ws;
		IWindowEventHandler& eventHandler;
		INullRendererSupervisor& renderer;
		IGraphicsLogger& logger;
		IAppEventHandler* appEventHandler = nullptr;
		KeyboardEvent lastKeyEvent;
		Vec2i fixedSpan;

		NullGraphicsWindow(IWindowEventHandler& _eventHandler, INullRendererSupervisor& _renderer, IGraphicsLogger& _logger, const WindowSpec& _ws, Vec2i _fixedSpan) :
			ws(_ws), eventHandler(_eventHandler), renderer(_renderer), logger(_logger), fixedSpan(_fixedSpan)
		{
			memset(&lastKeyEvent, 0, sizeof(lastKeyEvent));
		}

		void Create(HINSTANCE hInstance)
		{
			// Never visible: the style loses WS_VISIBLE and the window is never shown
			DWORD style = ws.style & ~(DWORD)WS_VISIBLE;

			hWnd = CreateWindowExA(ws.exStyle, NULL_WINDOW_CLASS, "Rococo Null Graphics Window", style, ws.X, ws.Y, ws.Width, ws.Height, ws.hParentWnd, nullptr, hInstance, this);
			if (hWnd == nullptr)
			{
				Throw(GetLastError(), "NullGraphicsWindow: CreateWindowExA failed");
			}

			renderer.AttachWindow(*this, ScreenSpan());
		}

		Vec2i ScreenSpan() const
		{
			if (fixedSpan.x > 0 && fixedSpan.y > 0)
			{
				return fixedSpan;
			}

			RECT rect;
			if (hWnd && GetClientRect(hWnd, &rect) && rect.right > 0 && rect.bottom > 0)
			{
				return { rect.right, rect.bottom };
			}

			if (ws.Width > 0 && ws.Height > 0 && ws.Width != CW_USEDEFAULT && ws.Height != CW_USEDEFAULT)
			{
				return { ws.Width, ws.Height };
			}

			return DEFAULT_NULL_SCREEN_SPAN;
		}

		virtual ~NullGraphicsWindow()
		{
			renderer.DetachWindow();

			if (hWnd)
			{
				SetWindowLongPtrA(hWnd, GWLP_USERDATA, 0);
				DestroyWindow(hWnd);
				hWnd = nullptr;
			}
		}

		LRESULT OnMessageProtected(UINT uMsg, WPARAM wParam, LPARAM lParam)
		{
			if (ws.messageSink)
			{
				LRESULT result = 0;
				if (ws.messageSink->InterceptMessage(result, hWnd, uMsg, wParam, lParam))
				{
					return result;
				}
			}

			switch (uMsg)
			{
			case WM_SIZE:
				{
					renderer.AttachWindow(*this, ScreenSpan());
					Vec2i span = ScreenSpan();
					eventHandler.OnPostResize(false, span);
				}
				return 0L;
			case WM_KEYDOWN:
			case WM_KEYUP:
				// Tests and tools may post key messages to the null window. They are routed as raw keyboard events, as the DX11 window routes WM_INPUT
				{
					RAWKEYBOARD k;
					memset(&k, 0, sizeof(k));
					k.VKey = (USHORT)wParam;
					k.MakeCode = (USHORT)((lParam >> 16) & 0xFF);
					k.Flags = (USHORT)(uMsg == WM_KEYUP ? RI_KEY_BREAK : RI_KEY_MAKE);
					k.Message = uMsg;
					lastKeyEvent.scanCode = k.MakeCode;
					lastKeyEvent.Flags = k.Flags;
					lastKeyEvent.Reserved = 0;
					lastKeyEvent.VKey = k.VKey;
					lastKeyEvent.Message = k.Message;
					lastKeyEvent.extraInfo = 0;
					lastKeyEvent.unicode = 0;
					if (appEventHandler) appEventHandler->OnKeyboardEvent(k, GetKeyboardLayout(0));
				}
				return 0L;
			case WM_CLOSE:
				if (appEventHandler)
				{
					appEventHandler->OnWindowClose();
					return 0L;
				}
				break;
			}

			return DefWindowProcA(hWnd, uMsg, wParam, lParam);
		}

		static LRESULT CALLBACK OnMessage(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
		{
			if (uMsg == WM_NCCREATE)
			{
				auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
				SetWindowLongPtrA(hWnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
			}

			auto* This = (NullGraphicsWindow*)GetWindowLongPtrA(hWnd, GWLP_USERDATA);
			if (This == nullptr || This->hWnd == nullptr)
			{
				// Messages sent during CreateWindowExA, before the window is attached, take the default path
				return DefWindowProcA(hWnd, uMsg, wParam, lParam);
			}

			try
			{
				return This->OnMessageProtected(uMsg, wParam, lParam);
			}
			catch (IException& ex)
			{
				This->logger.OnMessageException(ex, uMsg);
				return DefWindowProcA(hWnd, uMsg, wParam, lParam);
			}
		}

		const KeyboardEvent& GetLastKeyEvent() const override
		{
			return lastKeyEvent;
		}

		IRenderer& Renderer() override
		{
			return renderer;
		}

		Windows::IWindow& Window() override
		{
			return *this;
		}

		operator HWND() const override
		{
			return hWnd;
		}

		void CaptureEvents(IAppEventHandler* handler) override
		{
			appEventHandler = handler;
		}

		void MakeRenderTarget() override
		{
			renderer.AttachWindow(*this, ScreenSpan());
		}

		void Free() override
		{
			delete this;
		}
	};

	struct NullGraphicsWindowFactory : INullGraphicsWindowFactory, IGraphicsWindowFactory
	{
		IGraphicsLogger& logger;
		FactorySpec factorySpec;
		NullRendererSpec nullSpec;
		AutoFree<INullRendererSupervisor> renderer;
		HINSTANCE hInstance;

		NullGraphicsWindowFactory(IO::IInstallation& installation, IGraphicsLogger& _logger, const FactorySpec& _factorySpec, const NullRendererSpec& _nullSpec) :
			logger(_logger), factorySpec(_factorySpec), nullSpec(_nullSpec)
		{
			hInstance = factorySpec.hResourceInstance ? factorySpec.hResourceInstance : GetModuleHandleA(nullptr);

			WNDCLASSEXA classDef = { 0 };
			classDef.cbSize = sizeof(classDef);
			classDef.style = 0;
			classDef.lpfnWndProc = NullGraphicsWindow::OnMessage;
			classDef.hInstance = hInstance;
			classDef.hIcon = factorySpec.largeIcon;
			classDef.hIconSm = factorySpec.smallIcon;
			classDef.hCursor = nullptr;
			classDef.lpszClassName = NULL_WINDOW_CLASS;

			if (RegisterClassExA(&classDef) == 0)
			{
				DWORD err = GetLastError();
				if (err != ERROR_CLASS_ALREADY_EXISTS)
				{
					Throw(err, "NullGraphicsWindowFactory: RegisterClassExA failed");
				}
			}

			renderer = CreateNullRenderer(installation, nullSpec);
		}

		~NullGraphicsWindowFactory()
		{
			if (nullSpec.printReportOnExit)
			{
				AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(4096);
				renderer->Stats().BuildReport(dsb->Builder());
				fstring report = *dsb->Builder();
				fwrite(report.buffer, 1, (size_t)report.length, stdout);
				fflush(stdout);
			}
		}

		IGraphicsWindow* CreateGraphicsWindow(IWindowEventHandler& eventHandler, const WindowSpec& ws, bool linkedToControls) override
		{
			UNUSED(linkedToControls);
			AutoFree<NullGraphicsWindow> window = new NullGraphicsWindow(eventHandler, *renderer, logger, ws, nullSpec.screenSpan);
			window->Create(ws.hInstance ? ws.hInstance : hInstance);
			return window.Detach();
		}

		IGraphicsWindowFactory& Factory() override
		{
			return *this;
		}

		INullRendererStats& Stats() override
		{
			return renderer->Stats();
		}

		void Free() override
		{
			delete this;
		}
	};
}

namespace Rococo::Graphics::NullRenderer
{
	ROCOCO_NULL_RENDERER_API INullGraphicsWindowFactory* CreateNullGraphicsWindowFactory(IO::IInstallation& installation, IGraphicsLogger& logger, const FactorySpec& spec, const NullRendererSpec& nullSpec)
	{
		return new NullGraphicsWindowFactory(installation, logger, spec, nullSpec);
	}
}

extern "C" ROCOCO_NULL_RENDERER_API Rococo::IGraphicsWindowFactory* Rococo_CreateNullGraphicsWindowFactory(Rococo::IO::IInstallation& installation, Rococo::IGraphicsLogger& logger, const Rococo::FactorySpec& spec, const Rococo::Graphics::NullRenderer::NullRendererSpec& nullSpec)
{
	return &CreateNullGraphicsWindowFactory(installation, logger, spec, nullSpec)->Factory();
}
