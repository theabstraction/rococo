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

Vec3 Subtract(const Vec3& a, const Vec3& b)
{
	return { a.x - b.x, a.y - b.y, a.z - b.z };
}

Vec3 Cross(const Vec3& a, const Vec3& b)
{
	return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

float Dot(const Vec3& a, const Vec3& b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Rococo's tessellators emit triangle (a,b,c) so that the outward normal is -Cross(b - a, c - a)
// Rococo culls clockwise as front-facing. So after converting from UE the reordered triangle has to satisfy this rule with the converted normals.
void TestUnrealToRococoConversion(const IDollModel& doll)
{
	VALIDATE(doll.SubModelCount() > 0);

	for (int32 subModelIndex = 0; subModelIndex < doll.SubModelCount(); subModelIndex++)
	{
		const auto& subModel = doll.GetSubModel(subModelIndex);
		VALIDATE(subModel.GetLODCount() > 0);

		const auto& lod = subModel.Lod(0);
		auto vertices = lod.GetVertexArray();
		VALIDATE(vertices.nElements > 0);

		float minZ = 1.0e9f;
		float maxZ = -1.0e9f;

		for (size_t i = 0; i < vertices.nElements; i++)
		{
			const auto& v = vertices.data[i];
			Vec3 p = v.position;
			minZ = p.z < minZ ? p.z : minZ;
			maxZ = p.z > maxZ ? p.z : maxZ;

			Vec3 n = v.normal;
			float lengthSq = Dot(n, n);
			VALIDATE(lengthSq > 0.999f && lengthSq < 1.001f);
		}

		// The doll is a human sized model in centimetres, so the converted model is between a hand span and a giant in metres, and stands up on the Z axis
		VALIDATE(minZ > -0.1f);
		VALIDATE(maxZ > 0.5f && maxZ < 2.5f);

		size_t totalTriangles = 0;
		size_t wellWoundTriangles = 0;

		for (int32 sectionIndex = 0; sectionIndex < lod.GetSectionCount(); sectionIndex++)
		{
			auto triangles = lod.GetSection(sectionIndex).GetTriangleArray();
			for (size_t i = 0; i < triangles.nElements; i++)
			{
				auto t = triangles.data[i];
				const auto& a = vertices.data[t.A];
				const auto& b = vertices.data[t.B];
				const auto& c = vertices.data[t.C];

				Vec3 pa = a.position;
				Vec3 pb = b.position;
				Vec3 pc = c.position;

				Vec3 na = a.normal;
				Vec3 nb = b.normal;
				Vec3 nc = c.normal;
				Vec3 averageNormal{ na.x + nb.x + nc.x, na.y + nb.y + nc.y, na.z + nb.z + nc.z };

				Vec3 cross = Cross(Subtract(pb, pa), Subtract(pc, pa));
				Vec3 outward{ -cross.x, -cross.y, -cross.z };

				totalTriangles++;
				if (Dot(outward, averageNormal) > 0)
				{
					wellWoundTriangles++;
				}
			}
		}

		VALIDATE(totalTriangles > 0);

		// Allow for the odd sliver triangle, but the model as a whole has to face outwards
		VALIDATE(wellWoundTriangles * 100 >= totalTriangles * 99);

		printf("Sub model %s LOD0: %llu triangles, %llu wound outwards. Height range %.3f to %.3f metres\n", subModel.Name(), (unsigned long long) totalTriangles, (unsigned long long) wellWoundTriangles, minZ, maxZ);
	}
}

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
		TestUnrealToRococoConversion(doll);
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}