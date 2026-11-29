#include <rococo.dolls.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.time.h>
#include <stdio.h>
#include <rococo.functional.h>

namespace Rococo
{

}

using namespace Rococo;
using namespace Rococo::Dolls;

IDollModel& LoadDoll(cstr pingPath, IDollLoader& loader)
{
	AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
	AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);

	AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(32_megabytes);

	Rococo::Time::ticks start = Rococo::Time::TickCount();
	installation->LoadResource("!models/MarySue.doll.s", *buffer, 256_megabytes);
	Rococo::Time::ticks loadTime = Rococo::Time::TickCount();

	fstring sFile = fstring{ (cstr)buffer->GetData(), (int32)buffer->Length() };
	auto& model = loader.LoadFromSExprString(sFile, pingPath, [](const IDollModel&) {});
	Rococo::Time::ticks endTime = Rococo::Time::TickCount();

	printf("Model loaded in %lf ms\n", 1000.0 * (loadTime - start) / (double) Rococo::Time::TickHz());
	printf("Model parsed in %lf ms\n", 1000.0 * (endTime - loadTime) / (double)Rococo::Time::TickHz());

	return model;;
}

void Validate(cstr functionName, int line, bool condition, cstr lineText)
{
	if (!condition)
	{
		Throw(0, "Error: %s line %d. %s: Condition false", functionName, line, lineText);
	}
}

#define VALIDATE(x) Validate(__FUNCTION__, __LINE__, x, #x)

int main(int argc, char* argv[])
{
	UNUSED(argc);
	UNUSED(argv);

	OS::SetBreakPoints(OS::Flags::BreakFlag_All);

	try
	{
		AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
		AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
		AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);

		auto& doll = LoadDoll("!models/MarySue.doll.s", *loader);
		VALIDATE(doll.Id().value > 0);
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}