#include <rococo.gui.retained.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <cstdio>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.great.sex.h>
#include <rococo.functional.h>

using namespace Rococo;
using namespace Rococo::Gui;
using namespace Rococo::Sex;
using namespace Rococo::Strings;

void RunGreatSexTest(cstr sexmlFilePath, int frameCount);
void RunTest(Rococo::Function<void(IGRSystem& system)> f);

void TestConstructSystem(IGRSystem& system)
{
	UNUSED(system);
}

void RunTests()
{
	RunTest(TestConstructSystem);
	RunGreatSexTest("!tests/greatsex.test.sexml", 3);
}