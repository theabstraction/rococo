#include <rococo.api.h>
#include <rococo.mplat.h>

#include <rococo.hashtable.h>
#include <rococo.ringbuffer.h>
#include <rococo.time.h>
#include <vector>
#include <stdarg.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;

// The platform's log funnel. It keeps the messages and file errors logged while no listener is set, and draws them in RenderLog
class GuiStack : public IGuiStackSupervisor
{
	struct Message
	{
		char text[128];
	};

	struct VisibleMessage
	{
		Message message;
		int32 y;
	};

	OneReaderOneWriterCircleBuffer<Message> messageLog;
	std::vector<VisibleMessage> scrollingMessages;
public:
	Platform* platform = nullptr; // initialized in PostContruct

	GuiStack() :
		messageLog(3)
	{
	}

	void PostConstruct(Platform* platform) override
	{
		this->platform = platform;
	}

	void Free() override
	{
		delete this;
	}

	IGuiLogListener* logListener = nullptr;

	void SetLogListener(IGuiLogListener* listener) override
	{
		logListener = listener;
	}

	void LogMessage(const char* format, ...)
	{
		va_list argList;
		va_start(argList, format);

		Message message;
		SafeVFormat(message.text, sizeof(message), format, argList);

		if (logListener)
		{
			va_end(argList);
			logListener->OnLogMessage(message.text);
			return;
		}

		auto* next = messageLog.GetBackSlot();
		while (next == nullptr)
		{
			Message front;
			messageLog.TryPopFront(front);
			next = messageLog.GetBackSlot();
		}

		*next = message;
		messageLog.WriteBack();
	}

	stringmap<std::vector<HString>> mapFileNameToErrorMessages;

	void ClearFileError(cstr file) override
	{
		if (logListener)
		{
			logListener->OnFileErrorsCleared(file);
			return;
		}

		auto i = mapFileNameToErrorMessages.find(file);
		if (i != mapFileNameToErrorMessages.end())
		{
			mapFileNameToErrorMessages.erase(i);
		}
	}

	void ShowFileError(cstr file, cstr message) override
	{
		if (logListener)
		{
			logListener->OnFileError(file, message);
			return;
		}

		auto i = mapFileNameToErrorMessages.find(file);
		if (i == mapFileNameToErrorMessages.end())
		{
			i = mapFileNameToErrorMessages.insert(file, std::vector<HString>()).first;
		}

		auto& messages = i->second;
		for (auto& m : messages)
		{
			if (Eq(m, message))
			{
				// Duplicate
				return;
			}
		}

		messages.push_back(message);
	}

	enum { MessageHeightPixels = 32 };

	bool HasRoomForMessage(const GuiRect& logRect) const
	{
		if (scrollingMessages.empty())
		{
			return true;
		}

		auto& last = scrollingMessages.back();

		if (last.y + MessageHeightPixels > logRect.bottom)
		{
			return false;
		}

		return true;
	}

	Time::ticks lastScrollCheck = 0;
	int logAlpha = 0;

	double deltaScrollTime = 0;

	void ScrollMessages(const GuiRect& logRect)
	{
		Time::ticks now = Time::TickCount();

		if (scrollingMessages.empty())
		{
			lastScrollCheck = now;
			return;
		}
		
		Time::ticks dt = now - lastScrollCheck;

		double DT = clamp((double)dt / (double) Time::TickHz(), 0.0, 0.16);

		deltaScrollTime += DT;

		const double pixelsScrolledPerSecond = 60.0;
		
		double deltaScroll = pixelsScrolledPerSecond * deltaScrollTime;

		while (deltaScroll >= 1.0f)
		{
			deltaScroll -= 1.0f;
			deltaScrollTime -= 1.0 / pixelsScrolledPerSecond;

			lastScrollCheck = now;
			
			for (auto& m : scrollingMessages)
			{
				m.y -= 1;
			}
		}

		deltaScrollTime = clamp(deltaScrollTime, 0.0, 1.0);

		if (scrollingMessages.front().y < logRect.top)
		{
			scrollingMessages.erase(scrollingMessages.begin());
		}
	}

	void RenderLog(IGuiRenderContext& grc) override
	{
		if (logListener)
		{
			return;
		}

		GuiMetrics metrics;
		grc.Renderer().GetGuiMetrics(metrics);

		if (metrics.screenSpan.x == 0 || metrics.screenSpan.y == 0) return;

		RenderScrollingLog(grc);
		RenderFileErrors(grc);
	}

	void RenderFileErrors(IGuiRenderContext& grc)
	{
		if (mapFileNameToErrorMessages.empty())
		{
			return;
		}

		GuiMetrics metrics;
		grc.Renderer().GetGuiMetrics(metrics);

		GuiRect logRect;
		logRect.left = 2;
		logRect.right = metrics.screenSpan.x - 2;
		logRect.bottom = metrics.screenSpan.y - 1;
		logRect.top = logRect.top + 100;

		Graphics::DrawRectangle(grc, logRect, RGBAb(0, 0, 0, 255), RGBAb(64, 64, 64, 255));
		Graphics::DrawBorderAround(grc, Expand(logRect, 1), { 1,1 }, RGBAb(255, 192, 192, 255), RGBAb(255, 255, 255, 255));

		int y = logRect.top + MessageHeightPixels / 2;

		for (auto& i : mapFileNameToErrorMessages)
		{
			for (auto& m : i.second)
			{
				Graphics::RenderVerticalCentredText(grc, m, RGBAb(255, 255, 255), MessageHeightPixels, { 4, y }, &logRect);
				y += MessageHeightPixels;
			}
		}
	}

	void RenderScrollingLog(IGuiRenderContext& grc)
	{
		GuiMetrics metrics;
		grc.Renderer().GetGuiMetrics(metrics);

		if (scrollingMessages.empty() && messageLog.IsEmpty())
		{
			return;
		}

		GuiRect logRect;
		logRect.left = 2;
		logRect.right = metrics.screenSpan.x - 2;
		logRect.bottom = metrics.screenSpan.y - 1;
		logRect.top = logRect.bottom - 400;

		if (logAlpha)
		{
			Graphics::DrawRectangle(grc, logRect, RGBAb(0, 0, 0, (uint8)logAlpha), RGBAb(64, 64, 64, (uint8)logAlpha));
			Graphics::DrawBorderAround(grc, Expand(logRect, 1), { 1,1 }, RGBAb(192, 192, 192, (uint8)logAlpha), RGBAb(255, 255, 255, (uint8)logAlpha));
		}

		for (auto& m : scrollingMessages)
		{
			Graphics::RenderVerticalCentredText(grc, m.message.text, RGBAb(255, 255, 255), MessageHeightPixels, { 4,m.y }, &logRect);
		}

		if (!messageLog.IsEmpty() && HasRoomForMessage(logRect))
		{
			VisibleMessage top;
			if (messageLog.TryPopFront(top.message))
			{
				top.y = logRect.bottom - MessageHeightPixels;
				if (!scrollingMessages.empty())
				{
					top.y = scrollingMessages.back().y + MessageHeightPixels;
				}

				scrollingMessages.push_back(top);				
				logAlpha = 192;
			}
		}

		if (scrollingMessages.empty() && logAlpha > 0)
		{
			logAlpha--;
		}

		ScrollMessages(logRect);
	}
};

namespace Rococo
{
	namespace MPlatImpl
	{
		IGuiStackSupervisor* CreateGui()
		{
			return new GuiStack();
		}
	}
}