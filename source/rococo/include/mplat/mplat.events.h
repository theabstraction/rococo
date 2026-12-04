#pragma once

#include <rococo.events.h>

namespace Rococo::Events
{
	struct BusyEvent : public EventArgs
	{
		boolean32 isNowBusy;
		cstr message;
		U8FilePath pingPath;
	};

	extern EventIdRef evBusy;
	extern EventIdRef evScreenResize;

	struct AsciiEventArgs : public Events::EventArgs
	{
		fstring asciiText;
	};

	struct PingPathArgs : public Events::EventArgs
	{
		cstr pingPath;
	};

}