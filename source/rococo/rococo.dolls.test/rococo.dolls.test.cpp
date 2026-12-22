#include <rococo.dolls.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <rococo.dolls.walk.h>
#include <rococo.dolls.reach.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.time.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <map>
#include <set>
#include <array>
#include <tuple>
#include <unordered_map>
#include <stdint.h>
#include <limits>
#include <wchar.h>
#include <vector>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.binaries.h>
#include <rococo.functional.h>

namespace Rococo
{

}

using namespace Rococo;
using namespace Rococo::Dolls;
using namespace Rococo::Strings;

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

Vec3 Subtract3(const Vec3& a, const Vec3& b)
{
	return { a.x - b.x, a.y - b.y, a.z - b.z };
}

Vec3 Cross3(const Vec3& a, const Vec3& b)
{
	return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

float Dot3(const Vec3& a, const Vec3& b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Rococo's tessellators emit triangle (a,b,c) so that the outward normal is -Cross3(b - a, c - a)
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
			float lengthSq = Dot3(n, n);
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

				Vec3 cross = Cross3(Subtract3(pb, pa), Subtract3(pc, pa));
				Vec3 outward{ -cross.x, -cross.y, -cross.z };

				totalTriangles++;
				if (Dot3(outward, averageNormal) > 0)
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

bool NearlyEqual(float a, float b, float tolerance)
{
	return fabsf(a - b) <= tolerance;
}

bool IsNearlyIdentity(const Matrix4x4& m, float tolerance)
{
	const float expected[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
	const float* actual = &m.row0.x;
	for (int i = 0; i < 16; i++)
	{
		if (!NearlyEqual(actual[i], expected[i], tolerance))
		{
			return false;
		}
	}
	return true;
}

Geometry::Influence MakeInfluence(int32 bone, int32 weight)
{
	Geometry::Influence i;
	i.boneId = bone;
	i.weight = weight;
	return i;
}

void TestSelectTopInfluences()
{
	using namespace Skinning;

	// Six influences: the four heaviest are kept, in weight order, and renormalized to 65535
	Geometry::Influence six[6] = { MakeInfluence(5, 100), MakeInfluence(9, 40000), MakeInfluence(2, 20000), MakeInfluence(7, 4000), MakeInfluence(3, 300), MakeInfluence(4, 3) };
	SkinWeights4 w = SelectTopInfluences(six, 6);
	VALIDATE(w.bone[0] == 9);
	VALIDATE(w.bone[1] == 2);
	VALIDATE(w.bone[2] == 7);
	VALIDATE(w.bone[3] == 3);
	VALIDATE((int)w.weight[0] + w.weight[1] + w.weight[2] + w.weight[3] == 65535);
	VALIDATE(w.weight[0] > w.weight[1] && w.weight[1] > w.weight[2] && w.weight[2] > w.weight[3]);

	// Weights of 40000, 20000, 4000, 300 add to 64300, so bone 9 should be about 40000/64300 of 65535, which is 40768.3. The truncation remainder goes to the heaviest.
	VALIDATE(w.weight[0] >= 40768 && w.weight[0] <= 40771);

	// Two influences, and the same bone listed twice. The bone indices of unused slots are valid, and their weights are zero
	Geometry::Influence two[4] = { MakeInfluence(11, 1000), MakeInfluence(4, 3000), MakeInfluence(11, 1000), MakeInfluence(0, 0) };
	w = SelectTopInfluences(two, 4);
	// The two entries for bone 11 are merged to 2000, which is less than the 3000 of bone 4
	VALIDATE(w.bone[0] == 4 && w.bone[1] == 11);
	VALIDATE(w.weight[0] == 39321 && w.weight[1] == 26214);
	VALIDATE(w.weight[2] == 0 && w.weight[3] == 0);
	VALIDATE(w.bone[2] == 4 && w.bone[3] == 4);

	// Equal weights are ordered by the lower bone index
	Geometry::Influence tie[2] = { MakeInfluence(8, 500), MakeInfluence(3, 500) };
	w = SelectTopInfluences(tie, 2);
	VALIDATE(w.bone[0] == 3 && w.bone[1] == 8);
	VALIDATE(w.weight[0] + w.weight[1] == 65535);

	// No weight at all gives full weight to the root bone
	Geometry::Influence none[3] = { MakeInfluence(6, 0), MakeInfluence(7, 0), MakeInfluence(8, 0) };
	w = SelectTopInfluences(none, 3);
	VALIDATE(w.bone[0] == 0 && w.weight[0] == 65535 && w.weight[1] == 0);

	// A single bone
	Geometry::Influence one[1] = { MakeInfluence(42, 7) };
	w = SelectTopInfluences(one, 1);
	VALIDATE(w.bone[0] == 42 && w.weight[0] == 65535 && w.weight[1] == 0 && w.weight[2] == 0 && w.weight[3] == 0);
}

// Matrix helpers over the rococo.maths functions
Vec3 Apply(const Matrix4x4& m, const Vec3& p)
{
	Vec3 result;
	TransformPosition(m, p, OUT result);
	return result;
}

Matrix4x4 Euler(float xDegrees, float yDegrees, float zDegrees)
{
	return Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ xDegrees }, Degrees{ yDegrees }, Degrees{ zDegrees });
}

void ComputePalette(Skinning::ISkeletonPose& pose, const std::vector<int32>& paletteBones, std::vector<Matrix4x4>& palette)
{
	palette.resize(paletteBones.size());
	pose.ComputePalette({ paletteBones.data(), paletteBones.size() }, palette.data());
}

Geometry::Bone MakeBone(int32 id, int32 parent, cstr name, Vec3 translation, Quat rotation = Quat())
{
	Geometry::Bone b;
	b.boneId = id;
	b.parentBoneId = parent;
	b.boneName = name;
	b.transform.rotation = rotation;
	b.transform.scale = Vec3{ 1, 1, 1 };
	b.transform.translation = translation;
	return b;
}

// Three bones along the X axis, 1 metre apart, and a fourth bone hanging off the root
void TestChainPose()
{
	using namespace Skinning;

	Geometry::Bone bones[4] =
	{
		MakeBone(0, -1, "root", Vec3{ 0,0,0 }),
		MakeBone(1, 0, "mid", Vec3{ 1,0,0 }),
		MakeBone(2, 1, "tip", Vec3{ 1,0,0 }),
		MakeBone(3, 0, "other", Vec3{ 0,0,1 })
	};

	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ bones, 4 });
	VALIDATE(pose->BoneCount() == 4);

	std::vector<int32> all = { 0, 1, 2, 3 };
	std::vector<Matrix4x4> palette;

	// Bind pose is the identity palette
	ComputePalette(*pose, all, palette);
	VALIDATE(palette.size() == 4);
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-6f));
	}

	// Turn the middle bone by 90 degrees about Z. The tip, at x = 2 in bind pose, swings about the middle bone at x = 1 to (1,1,0)
	pose->SetRotation(1, Euler(0, 0, 90));
	ComputePalette(*pose, all, palette);

	Vec3 tip = Apply(palette[2], Vec3{ 2, 0, 0 });
	VALIDATE(NearlyEqual(tip.x, 1, 1.0e-5f) && NearlyEqual(tip.y, 1, 1.0e-5f) && NearlyEqual(tip.z, 0, 1.0e-5f));

	// The middle bone's own origin stays where it is
	Vec3 mid = Apply(palette[1], Vec3{ 1, 0, 0 });
	VALIDATE(NearlyEqual(mid.x, 1, 1.0e-5f) && NearlyEqual(mid.y, 0, 1.0e-5f));

	// A point on the root and on the bone that is not a descendant do not move
	VALIDATE(IsNearlyIdentity(palette[0], 1.0e-6f));
	VALIDATE(IsNearlyIdentity(palette[3], 1.0e-6f));

	// Palettes can be compact: only the tip
	std::vector<int32> tipOnly = { 2 };
	std::vector<Matrix4x4> tipPalette;
	ComputePalette(*pose, tipOnly, tipPalette);
	VALIDATE(tipPalette.size() == 1);
	Vec3 tip2 = Apply(tipPalette[0], Vec3{ 2, 0, 0 });
	VALIDATE(NearlyEqual(tip2.x, 1, 1.0e-5f) && NearlyEqual(tip2.y, 1, 1.0e-5f));

	// The bind pose can be restored
	pose->ResetPose();
	ComputePalette(*pose, all, palette);
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-6f));
	}

	// A bind pose with a rotated bone still gives the identity palette
	Geometry::Bone rotated[3] =
	{
		MakeBone(0, -1, "root", Vec3{ 0,0,0 }),
		MakeBone(1, 0, "mid", Vec3{ 1,0,0 }, Quat(Vec3{ 0, 0, sqrtf(0.5f) }, sqrtf(0.5f))),
		MakeBone(2, 1, "tip", Vec3{ 1,0,0 })
	};
	AutoFree<ISkeletonPose> rotatedPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ rotated, 3 });
	std::vector<int32> three = { 0, 1, 2 };
	ComputePalette(*rotatedPose, three, palette);
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-5f));
	}

	// A parent after its child is rejected
	Geometry::Bone bad[2] = { MakeBone(0, 1, "a", Vec3{ 0,0,0 }), MakeBone(1, -1, "b", Vec3{ 0,0,0 }) };
	bool threw = false;
	try
	{
		AutoFree<ISkeletonPose> badPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ bad, 2 });
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);

	// A bone that flattens space has no inverse bind matrix, and is rejected
	Geometry::Bone flat[2] = { MakeBone(0, -1, "a", Vec3{ 0,0,0 }), MakeBone(1, 0, "b", Vec3{ 1,0,0 }) };
	flat[1].transform.scale = Vec3{ 1, 0, 1 };
	threw = false;
	try
	{
		AutoFree<ISkeletonPose> flatPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ flat, 2 });
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);

	// Bone quaternions that are not unit length are normalized: (0,0,2s,2s) is 90 degrees about Z, which is also the pose given by Euler(0,0,90)
	{
		const float s = sqrtf(0.5f);
		Geometry::Bone scaledQuat[2] = { MakeBone(0, -1, "root", Vec3{ 0,0,0 }), MakeBone(1, 0, "tip", Vec3{ 1,0,0 }, Quat(Vec3{ 0, 0, 2 * s }, 2 * s)) };
		AutoFree<ISkeletonPose> scaledPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ scaledQuat, 2 });
		std::vector<int32> both = { 0, 1 };
		ComputePalette(*scaledPose, both, palette);
		for (auto& m : palette)
		{
			VALIDATE(IsNearlyIdentity(m, 1.0e-5f));
		}

		// The tip is a child of a bone turned 90 degrees about Z, so its origin is at (1,0,0) in the parent and its bind pose origin is (1,0,0)
		Vec3 o = scaledPose->BindOrigin(1);
		VALIDATE(NearlyEqual(o.x, 1, 1.0e-5f) && NearlyEqual(o.y, 0, 1.0e-5f));
	}

	// A zero quaternion is treated as the identity
	{
		Geometry::Bone zeroQuat[2] = { MakeBone(0, -1, "root", Vec3{ 0,0,0 }), MakeBone(1, 0, "tip", Vec3{ 1,0,0 }, Quat(Vec3{ 0, 0, 0 }, 0)) };
		AutoFree<ISkeletonPose> zeroPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ zeroQuat, 2 });
		Vec3 o = zeroPose->BindOrigin(1);
		VALIDATE(NearlyEqual(o.x, 1, 1.0e-5f) && NearlyEqual(o.y, 0, 1.0e-5f));
	}

	// The pose rotation is relative to the bind pose, about the bone's origin, and in the bone's own frame.
	// Bone 1 is at x = 1 and its bind pose is turned 90 degrees about Z, so the tip, which is 1 metre along the bone's local X, is at (1,1,0).
	// Turning the bone a further 90 degrees about its local Z takes the tip's local X to the bone's local Y, which is world -X. The tip arrives at (0,0,0)
	{
		const float s = sqrtf(0.5f);
		Geometry::Bone turned[3] =
		{
			MakeBone(0, -1, "root", Vec3{ 0,0,0 }),
			MakeBone(1, 0, "mid", Vec3{ 1,0,0 }, Quat(Vec3{ 0, 0, s }, s)),
			MakeBone(2, 1, "tip", Vec3{ 1,0,0 })
		};

		AutoFree<ISkeletonPose> turnedPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ turned, 3 });
		Vec3 tipOrigin = turnedPose->BindOrigin(2);
		VALIDATE(NearlyEqual(tipOrigin.x, 1, 1.0e-5f) && NearlyEqual(tipOrigin.y, 1, 1.0e-5f));

		turnedPose->SetRotation(1, Euler(0, 0, 90));
		std::vector<int32> tipOnly2 = { 2 };
		ComputePalette(*turnedPose, tipOnly2, palette);
		Vec3 posed = Apply(palette[0], tipOrigin);
		VALIDATE(NearlyEqual(posed.x, 0, 1.0e-5f) && NearlyEqual(posed.y, 0, 1.0e-5f));
	}
}

void TestSubModelSkin(const Geometry::ISubModel& subModel)
{
	using namespace Skinning;

	auto bones = subModel.GetBoneArray();
	const auto& lod = subModel.Lod(0);
	auto vertices = lod.GetVertexArray();

	AutoFree<ISubModelSkin> skin = BuildSubModelSkin(lod, (int32)bones.nElements, 1024);
	auto vertexWeights = skin->VertexWeights();
	auto paletteBones = skin->PaletteBones();
	std::vector<int32> paletteBoneList(paletteBones.data, paletteBones.data + paletteBones.nElements);

	VALIDATE(vertexWeights.nElements == vertices.nElements);
	VALIDATE(paletteBones.nElements > 0 && paletteBones.nElements <= bones.nElements);

	// Ascending and unique
	for (size_t i = 1; i < paletteBones.nElements; i++)
	{
		VALIDATE(paletteBones.data[i] > paletteBones.data[i - 1]);
	}

	// Palette indices are in range, weights add to 65535, and the heaviest bone of each vertex is in the vertex's influences
	for (size_t i = 0; i < vertices.nElements; i++)
	{
		const SkinWeights4& w = vertexWeights.data[i];
		VALIDATE((int)w.weight[0] + w.weight[1] + w.weight[2] + w.weight[3] == 65535);

		for (int k = 0; k < 4; k++)
		{
			VALIDATE(w.bone[k] >= 0 && w.bone[k] < (int32)paletteBones.nElements);
		}

		int32 dollBone = paletteBones.data[w.bone[0]];
		bool found = false;
		for (const auto& influence : vertices.data[i].influences)
		{
			if (influence.boneId == dollBone && influence.weight > 0)
			{
				found = true;
			}
		}
		VALIDATE(found);
	}

	// A capacity that is too small is an error
	bool threw = false;
	try
	{
		AutoFree<ISubModelSkin> tooSmall = BuildSubModelSkin(lod, (int32)bones.nElements, (uint32)paletteBones.nElements - 1);
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);

	// At the bind pose the palette is the identity
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);
	std::vector<Matrix4x4> palette;
	ComputePalette(*pose, paletteBoneList, palette);

	VALIDATE(palette.size() == paletteBones.nElements);
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-3f));
	}

	// Rotating one bone changes the palette of that bone and its descendants only. The Hair is skinned to the head and has no arms, so it turns the head
	cstr turnedBoneName = subModel.GetBoneIndex("upperarm_l") >= 0 ? "upperarm_l" : "head";
	int32 armBone = subModel.GetBoneIndex(turnedBoneName);
	VALIDATE(armBone >= 0);

	pose->SetRotation(armBone, Euler(0, 0, 45));
	ComputePalette(*pose, paletteBoneList, palette);

	size_t nMoved = 0;
	for (size_t i = 0; i < paletteBones.nElements; i++)
	{
		int32 bone = paletteBones.data[i];

		bool isDescendant = false;
		for (int32 b = bone; b >= 0; b = pose->Parent(b))
		{
			if (b == armBone)
			{
				isDescendant = true;
				break;
			}
		}

		if (isDescendant)
		{
			VALIDATE(!IsNearlyIdentity(palette[i], 1.0e-3f));
			nMoved++;
		}
		else
		{
			VALIDATE(IsNearlyIdentity(palette[i], 1.0e-3f));
		}
	}

	VALIDATE(nMoved > 0);

	printf("Sub model %s: palette of %llu bones of %llu. Rotating %s moved %llu\n", subModel.Name(), (unsigned long long) paletteBones.nElements, (unsigned long long) bones.nElements, turnedBoneName, (unsigned long long) nMoved);
}

// The skin data is only as good as the exporter. These checks print warnings rather than failing, as they are not caused by the code under test.
// Change them to VALIDATE once the exporter is fixed
void ReportSkinDataQuality(const Geometry::ISubModel& subModel)
{
	auto bones = subModel.GetBoneArray();
	size_t nonUnit = 0;
	for (size_t i = 0; i < bones.nElements; i++)
	{
		const Quat& q = bones.data[i].transform.rotation;
		float lengthSq = q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
		if (lengthSq < 0.999f || lengthSq > 1.001f)
		{
			nonUnit++;
		}
	}

	if (nonUnit > 0)
	{
		printf("DATA WARNING: Sub model %s: %llu of %llu bone rotations are not unit quaternions\n", subModel.Name(), (unsigned long long) nonUnit, (unsigned long long) bones.nElements);
	}

	// Vertices at the same position (the seams between sections) should have the same heaviest influence
	auto vertices = subModel.Lod(0).GetVertexArray();

	struct PositionKey
	{
		int32 x, y, z;
		bool operator < (const PositionKey& o) const
		{
			if (x != o.x) return x < o.x;
			if (y != o.y) return y < o.y;
			return z < o.z;
		}
	};

	std::map<PositionKey, int32> heaviestBoneAtPosition;
	size_t nMismatched = 0;
	size_t nCoincident = 0;

	for (size_t i = 0; i < vertices.nElements; i++)
	{
		const auto& v = vertices.data[i];
		Skinning::SkinWeights4 w = Skinning::SelectTopInfluences(v.influences, Geometry::Vertex::MAX_INFLUENCES);
		PositionKey key{ (int32)(v.position.x * 10000.0f), (int32)(v.position.y * 10000.0f), (int32)(v.position.z * 10000.0f) };
		auto result = heaviestBoneAtPosition.insert(std::make_pair(key, w.bone[0]));
		if (!result.second)
		{
			nCoincident++;
			if (result.first->second != w.bone[0])
			{
				nMismatched++;
			}
		}
	}

	// A bone should pivot near the vertices it moves. Take the vertices that are almost entirely weighted to one bone, and see how far the bone origin is from their bounding box.
	AutoFree<Skinning::ISkeletonPose> pose = Skinning::CreateSkeletonPose(bones);
	struct Extents
	{
		Vec3 minXYZ{ 1.0e30f, 1.0e30f, 1.0e30f };
		Vec3 maxXYZ{ -1.0e30f, -1.0e30f, -1.0e30f };

		void Add(const Vec3& p)
		{
			minXYZ = { fminf(minXYZ.x, p.x), fminf(minXYZ.y, p.y), fminf(minXYZ.z, p.z) };
			maxXYZ = { fmaxf(maxXYZ.x, p.x), fmaxf(maxXYZ.y, p.y), fmaxf(maxXYZ.z, p.z) };
		}
	};

	std::vector<Extents> extents(bones.nElements);
	std::vector<size_t> counts(bones.nElements, 0);
	for (size_t i = 0; i < vertices.nElements; i++)
	{
		const auto& v = vertices.data[i];
		Skinning::SkinWeights4 w = Skinning::SelectTopInfluences(v.influences, Geometry::Vertex::MAX_INFLUENCES);
		if (w.weight[0] > 62000)
		{
			extents[w.bone[0]].Add(v.position);
			counts[w.bone[0]]++;
		}
	}

	size_t nBonesChecked = 0;
	size_t nPivotsFar = 0;
	for (size_t i = 0; i < bones.nElements; i++)
	{
		if (counts[i] < 20) continue;
		nBonesChecked++;

		Vec3 o = pose->BindOrigin((int32)i);
		const Extents& e = extents[i];
		float dx = o.x < e.minXYZ.x ? e.minXYZ.x - o.x : (o.x > e.maxXYZ.x ? o.x - e.maxXYZ.x : 0);
		float dy = o.y < e.minXYZ.y ? e.minXYZ.y - o.y : (o.y > e.maxXYZ.y ? o.y - e.maxXYZ.y : 0);
		float dz = o.z < e.minXYZ.z ? e.minXYZ.z - o.z : (o.z > e.maxXYZ.z ? o.z - e.maxXYZ.z : 0);
		if (sqrtf(dx * dx + dy * dy + dz * dz) > 0.15f)
		{
			nPivotsFar++;
		}
	}

	if (nPivotsFar > 0)
	{
		printf("DATA WARNING: Sub model %s: %llu of %llu bones that own vertices have an origin more than 15cm from those vertices. Bone rotations or translations may be wrong\n", subModel.Name(), (unsigned long long) nPivotsFar, (unsigned long long) nBonesChecked);
	}
	else
	{
		printf("Sub model %s: all %llu bones that own vertices have origins within 15cm of them\n", subModel.Name(), (unsigned long long) nBonesChecked);
	}

	if (nMismatched > 0)
	{
		printf("DATA WARNING: Sub model %s: %llu of %llu vertices that share a position with another vertex have a different heaviest bone. Bone indices may not be mapped through the section bone map\n", subModel.Name(), (unsigned long long) nMismatched, (unsigned long long) nCoincident);
	}
}

// ---- Skin folding (MapSkinFolds, BuildSubModelSkin with fold targets) ----

template<class FUNC> bool Throws(FUNC f);

int32 WeightDistance(uint16 weight, double expected)
{
	int32 d = (int32)weight - (int32)expected;
	return d < 0 ? -d : d;
}

// A LOD of loose vertices with no triangles, to skin
struct LooseVertexLod : Geometry::ILod, Geometry::ISection
{
	std::vector<Geometry::Vertex> vertices;

	ArrayInternal<Geometry::Vertex> GetVertexArray() const override { return { vertices.data(), vertices.size() }; }
	int32 GetSectionCount() const override { return 1; }
	const Geometry::ISection& GetSection(int32) const override { return *this; }
	int32 MaterialIndex() const override { return 0; }
	ArrayInternal<Geometry::Triangle> GetTriangleArray() const override { return { nullptr, 0 }; }

	void Add(std::initializer_list<Geometry::Influence> influences, Vec3 position)
	{
		Geometry::Vertex v{};
		v.position = position;
		int32 k = 0;
		for (auto& influence : influences)
		{
			v.influences[k++] = influence;
		}
		vertices.push_back(v);
	}
};

// Where the vertex is posed with all of its influences, as the doll file gives them, by the skinning matrices of every bone of the skeleton
Vec3 PoseWithAllInfluences(const Geometry::Vertex& v, const std::vector<Matrix4x4>& skinOfBone)
{
	Vec3 sum{ 0, 0, 0 };
	double total = 0;
	for (auto& influence : v.influences)
	{
		if (influence.weight > 0)
		{
			sum = sum + Apply(skinOfBone[influence.boneId], v.position) * (float) influence.weight;
			total += influence.weight;
		}
	}
	return total > 0 ? sum * (float)(1.0 / total) : Apply(skinOfBone[0], v.position);
}

// Where the renderer puts the vertex, with its four skin weights and the palette of the skin
Vec3 PoseWithSkin(const Geometry::Vertex& v, const Skinning::SkinWeights4& w, ArrayInternal<int32> paletteBones, const std::vector<Matrix4x4>& skinOfBone)
{
	Vec3 sum{ 0, 0, 0 };
	for (int k = 0; k < 4; k++)
	{
		if (w.weight[k] > 0)
		{
			sum = sum + Apply(skinOfBone[paletteBones.data[w.bone[k]]], v.position) * (w.weight[k] / 65535.0f);
		}
	}
	return sum;
}

std::vector<Matrix4x4> SkinOfEveryBone(const Skinning::ISkeletonPose& pose)
{
	std::vector<Matrix4x4> skin((size_t)pose.BoneCount());
	for (int32 i = 0; i < pose.BoneCount(); i++)
	{
		skin[i] = pose.GetSkinMatrix(i);
	}
	return skin;
}

// Turns a bone about a world axis through its origin, by setting its rotation, assuming its ancestors are at the bind pose
void TurnBoneInModelSpace(Skinning::ISkeletonPose& pose, int32 bone, const Matrix4x4& rotation)
{
	Matrix4x4 bind = pose.GetBindWorld(bone);
	Vec3 pivot = bind.GetPosition();
	Matrix4x4 aboutPivot = Matrix4x4::Translate(pivot) * rotation * Matrix4x4::Translate(-pivot);
	pose.SetRotation(bone, InvertMatrix(bind) * aboutPivot * bind);
}

void TestSkinFolding()
{
	using namespace Skinning;

	// Helper bones under a thigh, with names in mixed case, as matching ignores case. thigh_twistcor_01_l hangs off a helper, so it folds through it to the thigh
	Geometry::Bone bones[8] =
	{
		MakeBone(0, -1, "root", Vec3{ 0, 0, 0 }),
		MakeBone(1, 0, "pelvis", Vec3{ 0, 0, 1.0f }),
		MakeBone(2, 1, "spine_01", Vec3{ 0, 0, 0.1f }),
		MakeBone(3, 1, "thigh_l", Vec3{ 0.1f, 0, -0.05f }),
		MakeBone(4, 3, "Thigh_Twist_01_L", Vec3{ 0, 0, -0.15f }),
		MakeBone(5, 4, "thigh_twistcor_01_l", Vec3{ 0, 0, -0.1f }),
		MakeBone(6, 3, "thigh_fwd_l", Vec3{ 0, 0.05f, -0.05f }),
		MakeBone(7, 3, "calf_l", Vec3{ 0, 0, -0.45f })
	};
	ArrayInternal<Geometry::Bone> boneArray{ bones, 8 };

	int32 targets[8];
	VALIDATE(MapSkinFolds(boneArray, "*_twist_0*, *_TWISTCOR_*  thigh_fwd_*", targets, 8) == 3);
	int32 expected[8] = { 0, 1, 2, 3, 3, 3, 3, 7 };
	for (int i = 0; i < 8; i++) VALIDATE(targets[i] == expected[i]);

	// Nothing to fold
	VALIDATE(MapSkinFolds(boneArray, " , ", targets, 8) == 0);
	for (int i = 0; i < 8; i++) VALIDATE(targets[i] == i);

	// A pattern that matches nothing is a typo, a root has no ancestor to take its weight, and the map has to fit the skeleton
	VALIDATE(Throws([&]() { (void) MapSkinFolds(boneArray, "*_twist_0* *_nonesuch_*", targets, 8); }));
	VALIDATE(Throws([&]() { (void) MapSkinFolds(boneArray, "root", targets, 8); }));
	VALIDATE(Throws([&]() { (void) MapSkinFolds(boneArray, "*_twist_0*", targets, 7); }));

	VALIDATE(MapSkinFolds(boneArray, "*_twist_0* *_twistcor_* *_fwd_*", targets, 8) == 3);

	// A vertex at the crease with six influences, three of them helpers of the thigh: 20000 pelvis, 9000 spine, 15000 thigh, 12000 + 6000 + 3000 helpers.
	// Without folding the four heaviest are pelvis, thigh, twist and spine, and the 9000 of the twistcor and fwd helpers is shared out among them, half of it to the pelvis and spine.
	// Folded, the thigh has 36000 of 65000, and all of the weight is kept. A second vertex is on a helper alone, and so wholly on the thigh
	LooseVertexLod lod;
	lod.Add({ MakeInfluence(1, 20000), MakeInfluence(2, 9000), MakeInfluence(3, 15000), MakeInfluence(4, 12000), MakeInfluence(5, 6000), MakeInfluence(6, 3000) }, Vec3{ 0.12f, 0.06f, 0.80f });
	lod.Add({ MakeInfluence(5, 100) }, Vec3{ 0.1f, 0.0f, 0.6f });

	AutoFree<ISubModelSkin> plain = BuildSubModelSkin(lod, 8, 1024);
	AutoFree<ISubModelSkin> folded = BuildSubModelSkin(lod, 8, 1024, ArrayInternal<int32>{ targets, 8 });

	// Helpers drop out of the palette of the folded skin
	auto palette = folded->PaletteBones();
	VALIDATE(palette.nElements == 3 && palette.data[0] == 1 && palette.data[1] == 2 && palette.data[2] == 3);

	SkinWeights4 w = folded->VertexWeights().data[0];
	VALIDATE((int)w.weight[0] + w.weight[1] + w.weight[2] + w.weight[3] == 65535);
	VALIDATE(palette.data[w.bone[0]] == 3 && palette.data[w.bone[1]] == 1 && palette.data[w.bone[2]] == 2 && w.weight[3] == 0);
	VALIDATE(WeightDistance(w.weight[0], 36000.0 * 65535.0 / 65000.0) <= 3); // The heaviest takes the units lost to truncation
	VALIDATE(WeightDistance(w.weight[1], 20000.0 * 65535.0 / 65000.0) <= 1);
	VALIDATE(WeightDistance(w.weight[2], 9000.0 * 65535.0 / 65000.0) <= 1);

	SkinWeights4 w2 = folded->VertexWeights().data[1];
	VALIDATE(palette.data[w2.bone[0]] == 3 && w2.weight[0] == 65535);

	// What matters: with the thigh raised 80 degrees, and the helpers moving rigidly with it, the folded skin puts the crease vertex where all six influences put it. The plain skin tears it away by centimetres
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(boneArray);
	TurnBoneInModelSpace(*pose, 3, Matrix4x4::RotateRHAnticlockwiseX(Degrees{ 80 }));
	std::vector<Matrix4x4> skinOfBone = SkinOfEveryBone(*pose);

	for (size_t i = 0; i < lod.vertices.size(); i++)
	{
		const auto& v = lod.vertices[i];
		Vec3 exact = PoseWithAllInfluences(v, skinOfBone);
		Vec3 byFolded = PoseWithSkin(v, folded->VertexWeights().data[i], folded->PaletteBones(), skinOfBone);
		VALIDATE(Length(byFolded - exact) < 1.0e-5f);
	}

	Vec3 exact0 = PoseWithAllInfluences(lod.vertices[0], skinOfBone);
	float plainGap = Length(PoseWithSkin(lod.vertices[0], plain->VertexWeights().data[0], plain->PaletteBones(), skinOfBone) - exact0);
	VALIDATE(plainGap > 0.005f);

	// The fold targets have to fit the skeleton and be bones of it
	VALIDATE(Throws([&]() { AutoFree<ISubModelSkin> s = BuildSubModelSkin(lod, 8, 1024, ArrayInternal<int32>{ targets, 7 }); }));
	int32 bad[8] = { 0, 1, 2, 3, 3, 3, 8, 7 };
	VALIDATE(Throws([&]() { AutoFree<ISubModelSkin> s = BuildSubModelSkin(lod, 8, 1024, ArrayInternal<int32>{ bad, 8 }); }));

	printf("Skin folding: passed (patterns, folded weights, palette, raised thigh crease exact, plain skin %.1f mm off)\n", plainGap * 1000.0f);
}

// The helper bones of MarySue's Body, as content/animatrix/dolls/marysue.doll.sexml gives them in (SkinFold (SubModel "Body") (Bones ...)). The C++ knows none of these names, the doll file does
static const char* const MARYSUE_BODY_HELPERS = "*_twist_0* *_twistcor_0* *_correctiveroot_* *_fwd_* *_bck_* *_in_* *_out_* *_knee* *_bicep_* *_tricep_* *_scap_* *_pec_* *_latissimus_* wrist_inner_* wrist_outer_* *_bulge_* *_half_* *_side_* *_dip_* *_pip_* *_mcp_* *_palm_* *_palmmid_* *_slide_*";

struct SkinGapStats
{
	int32 over3mm = 0;
	int32 over10mm = 0;
	float maxMetres = 0;
};

SkinGapStats MeasureSkinGaps(const Geometry::ILod& lod, const Skinning::ISubModelSkin& skin, const std::vector<Matrix4x4>& skinOfBone)
{
	SkinGapStats stats;
	auto vertices = lod.GetVertexArray();
	auto weights = skin.VertexWeights();
	for (size_t i = 0; i < vertices.nElements; i++)
	{
		float gap = Length(PoseWithSkin(vertices.data[i], weights.data[i], skin.PaletteBones(), skinOfBone) - PoseWithAllInfluences(vertices.data[i], skinOfBone));
		if (gap > 0.003f) stats.over3mm++;
		if (gap > 0.010f) stats.over10mm++;
		if (gap > stats.maxMetres) stats.maxMetres = gap;
	}
	return stats;
}

// The helpers do not move in MarySue's animations: each channel of a helper is its bind pose, so folding loses nothing they do. Returns the number of helper channels that move
int32 CountMovingHelperChannels(const Geometry::ISubModel& body, const int32* targets, const IDollAnimation& animation)
{
	auto bones = body.GetBoneArray();
	int32 moving = 0;
	for (int32 c = 0; c < animation.ChannelCount(); c++)
	{
		auto& channel = animation.GetChannel(c);
		int32 bone = body.GetBoneIndex(channel.BoneName());
		if (bone < 0 || targets[bone] == bone) continue;

		const Geometry::Transform& bind = bones.data[bone].transform;
		auto frames = channel.GetFrameArray();
		for (size_t f = 0; f < frames.nElements; f++)
		{
			const auto& key = frames.data[f];
			Quat a = key.rotation, b = bind.rotation;
			float la = sqrtf(a.v.x * a.v.x + a.v.y * a.v.y + a.v.z * a.v.z + a.s * a.s);
			float lb = sqrtf(b.v.x * b.v.x + b.v.y * b.v.y + b.v.z * b.v.z + b.s * b.s);
			float dot = (la > 0 && lb > 0) ? fabsf(a.v.x * b.v.x + a.v.y * b.v.y + a.v.z * b.v.z + a.s * b.s) / (la * lb) : 1.0f;
			if (Length(key.position - bind.translation) > 1.0e-4f || dot < 0.99999f)
			{
				if (moving < 4) printf("  helper %s moves in %s at key %llu\n", channel.BoneName(), animation.Name(), (unsigned long long) f);
				moving++;
				break;
			}
		}
	}
	return moving;
}

void TestSkinFoldingOnDoll(const IDollModel& doll)
{
	using namespace Skinning;

	const Geometry::ISubModel& body = doll.GetSubModel(0);
	auto bones = body.GetBoneArray();
	const Geometry::ILod& lod = body.Lod(0);

	std::vector<int32> targets(bones.nElements);
	int32 folded = MapSkinFolds(bones, MARYSUE_BODY_HELPERS, targets.data(), (int32)targets.size());

	// The legs, arms, hands and IK chains are not helpers
	for (cstr name : { "pelvis", "spine_04", "thigh_l", "calf_l", "foot_l", "ball_l", "upperarm_r", "lowerarm_r", "hand_r", "index_01_r", "clavicle_l", "neck_01", "head" })
	{
		int32 bone = body.GetBoneIndex(name);
		VALIDATE(bone >= 0 && targets[bone] == bone);
	}
	VALIDATE(targets[body.GetBoneIndex("thigh_twist_01_l")] == body.GetBoneIndex("thigh_l"));
	VALIDATE(targets[body.GetBoneIndex("thigh_correctiveroot_l")] == body.GetBoneIndex("thigh_l"));

	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	int32 moving = 0;
	for (cstr ping : { "!models/animation/DiscoDance.anim.s", "!models/animation/PracticeFencing.anim.s" })
	{
		AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
		AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);
		AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(8_megabytes);
		installation->LoadResource(ping, *buffer, 256_megabytes);
		auto& animation = loader->LoadFromSExprString(fstring{ (cstr)buffer->GetData(), (int32)buffer->Length() }, ping, [](const IDollAnimation&) {});
		moving += CountMovingHelperChannels(body, targets.data(), animation);
	}
	VALIDATE(moving == 0);

	AutoFree<ISubModelSkin> plain = BuildSubModelSkin(lod, (int32)bones.nElements, 1024);
	AutoFree<ISubModelSkin> foldedSkin = BuildSubModelSkin(lod, (int32)bones.nElements, 1024, { targets.data(), targets.size() });

	// The left thigh raised 80 degrees forward, as in a high step. Her forward is +X and up is +Z, so the knee goes towards +X
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);
	int32 thigh = body.GetBoneIndex("thigh_l");
	int32 calf = body.GetBoneIndex("calf_l");
	TurnBoneInModelSpace(*pose, thigh, Matrix4x4::RotateRHAnticlockwiseY(Degrees{ -80 }));
	if (pose->GetBoneWorld(calf).GetPosition().x < pose->BindOrigin(calf).x)
	{
		TurnBoneInModelSpace(*pose, thigh, Matrix4x4::RotateRHAnticlockwiseY(Degrees{ 80 }));
	}
	VALIDATE(pose->GetBoneWorld(calf).GetPosition().x > pose->BindOrigin(calf).x + 0.3f);

	std::vector<Matrix4x4> skinOfBone = SkinOfEveryBone(*pose);
	SkinGapStats before = MeasureSkinGaps(lod, *plain, skinOfBone);
	SkinGapStats after = MeasureSkinGaps(lod, *foldedSkin, skinOfBone);

	printf("Skin folding on %s: %d helper bones folded, palette %llu -> %llu bones. Left thigh raised 80 degrees, vertices off their all-influence position: %d -> %d over 3 mm, %d -> %d over 10 mm, worst %.1f -> %.1f mm\n",
		body.Name(), folded, (unsigned long long) plain->PaletteBones().nElements, (unsigned long long) foldedSkin->PaletteBones().nElements,
		before.over3mm, after.over3mm, before.over10mm, after.over10mm, before.maxMetres * 1000.0f, after.maxMetres * 1000.0f);

	VALIDATE(after.over10mm * 5 <= before.over10mm);
	VALIDATE(after.over3mm * 5 <= before.over3mm);
	VALIDATE(after.maxMetres < before.maxMetres);
	VALIDATE(foldedSkin->PaletteBones().nElements < plain->PaletteBones().nElements);
}

void TestSkinning(const IDollModel& doll)
{
	TestSelectTopInfluences();
	TestSkinFolding();
	TestChainPose();
	TestSkinFoldingOnDoll(doll);

	for (int32 i = 0; i < doll.SubModelCount(); i++)
	{
		TestSubModelSkin(doll.GetSubModel(i));
		ReportSkinDataQuality(doll.GetSubModel(i));
	}
}

// ---- Animation importer tests ----

// Test helpers build s-expression text with HString, using a string builder for concatenation as HString has no operator +
HString AnimFrame(int index, float x = 0, float y = 0, float z = 0, cstr rot = "0 0 0 1")
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(256);
	auto& sb = dsb->Builder();
	sb.AppendFormat("(Frame %d (Pos %f %f %f)(Rot %s)(Scale 1 1 1))", index, x, y, z, rot);
	return HString((*sb).buffer);
}

HString AnimBone(cstr name, int nFrames, cstr rot = "0 0 0 1")
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
	auto& sb = dsb->Builder();
	sb << "(Bone " << name;
	for (int i = 0; i < nFrames; i++)
	{
		sb << AnimFrame(i, 0.01f * i, 0, 0, rot);
	}
	sb << ")";
	return HString((*sb).buffer);
}

// Concatenates up to five strings
HString Cat(cstr a, cstr b, cstr c = "", cstr d = "", cstr e = "")
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
	auto& sb = dsb->Builder();
	sb << a << b << c << d << e;
	return HString((*sb).buffer);
}

HString AnimFile(cstr version, cstr units, cstr name, cstr duration, cstr options, const HString& bones)
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
	auto& sb = dsb->Builder();
	sb << "(Sexy.DollAnimation (Version " << version << ")(Units " << units << ")(Name " << name << ")(Duration " << duration << ")" << options << bones << ")";
	return HString((*sb).buffer);
}

// Three frames over one second is 2 frames per second
HString GoodBones()
{
	return Cat("(Bones 3 ", AnimBone("root", 0), AnimBone("pelvis", 3), AnimBone("spine_01", 1), ")");
}

IDollAnimation& LoadAnimationText(IDollAnimationLoader& loader, const HString& text, cstr sourceName)
{
	return loader.LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, sourceName, [](const IDollAnimation&) {});
}

void ExpectAnimationRejected(IDollAnimationLoader& loader, const HString& text, cstr sourceName)
{
	bool threw = false;
	try
	{
		LoadAnimationText(loader, text, sourceName);
	}
	catch (IException&)
	{
		threw = true;
	}

	if (!threw)
	{
		Throw(0, "Error: %s was loaded, but it should have been rejected", sourceName);
	}

	// A rejected file is not cached
	VALIDATE(loader.Find(sourceName) == nullptr);
}

void TestAnimationRejectsBadFiles(IDollAnimationLoader& loader)
{
	auto F = [](cstr units, cstr duration, cstr options, const HString& bones, cstr version = "1.0.0.0")
	{
		return AnimFile(version, units, "Test", duration, options, bones);
	};

	ExpectAnimationRejected(loader, F("feet", "1.0", "", GoodBones()), "bad-units");
	ExpectAnimationRejected(loader, F("centimetres", "1.0", "", GoodBones()), "bad-units-cm");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", GoodBones(), "2.0.0.0"), "bad-version");
	ExpectAnimationRejected(loader, F("metres", "0", "", GoodBones()), "zero-duration");
	ExpectAnimationRejected(loader, F("metres", "-1", "", GoodBones()), "negative-duration");
	ExpectAnimationRejected(loader, F("metres", "abc", "", GoodBones()), "junk-duration");
	ExpectAnimationRejected(loader, F("metres", "nan", "", GoodBones()), "nan-duration");

	// FPS and Frames, when present, have to agree with the data
	ExpectAnimationRejected(loader, F("metres", "1.0", "(FPS 30)", GoodBones()), "fps-mismatch");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(FPS 0)", GoodBones()), "fps-zero");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(FPS -2)", GoodBones()), "fps-negative");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(FPS 2)(FPS 2)", GoodBones()), "fps-duplicate");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(Frames 4)", GoodBones()), "frames-mismatch");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(Frames 0)", GoodBones()), "frames-zero");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(Frames three)", GoodBones()), "frames-junk");
	ExpectAnimationRejected(loader, F("metres", "1.0", "(Fps 2)", GoodBones()), "unknown-option");

	// A channel is either empty, constant, or has a frame for every frame in the animation
	ExpectAnimationRejected(loader, F("metres", "1.0", "", Cat("(Bones 2 ", AnimBone("a", 3), AnimBone("b", 2), ")")), "channel-length-mismatch");

	// Bones
	ExpectAnimationRejected(loader, F("metres", "1.0", "", Cat("(Bones 3 ", AnimBone("a", 3), AnimBone("b", 3), ")")), "bone-count-high");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", Cat("(Bones 1 ", AnimBone("a", 3), AnimBone("b", 3), ")")), "bone-count-low");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 0)"), "bone-count-zero");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", Cat("(Bones 2 ", AnimBone("a", 3), AnimBone("a", 3), ")")), "duplicate-bone");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone))"), "unnamed-bone");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 1 (Pos 0 0 0)(Rot 0 0 0 1)(Scale 1 1 1))))"), "bad-frame-index");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Pos 0 0 0)(Rot 0 0 0 1))))"), "frame-missing-scale");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Pos 0 0)(Rot 0 0 0 1)(Scale 1 1 1))))"), "pos-short");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Pos 0 x 0)(Rot 0 0 0 1)(Scale 1 1 1))))"), "pos-junk");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Pos 0 0 1e99)(Rot 0 0 0 1)(Scale 1 1 1))))"), "pos-overflow");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Pos 0 0 0)(Rot 0 0 0 2)(Scale 1 1 1))))"), "rot-not-unit");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Pos 0 0 0)(Rot 0 0 0 0)(Scale 1 1 1))))"), "rot-zero");
	ExpectAnimationRejected(loader, F("metres", "1.0", "", "(Bones 1 (Bone a (Frame 0 (Rot 0 0 0 1)(Pos 0 0 0)(Scale 1 1 1))))"), "frame-order");

	// Structure
	ExpectAnimationRejected(loader, "(Sexy.Doll (Version 1.0.0.0)(Units metres)(Name T)(Duration 1)(Bones 1 (Bone a)))", "wrong-root-atom");
	ExpectAnimationRejected(loader, "(Sexy.DollAnimation (Version 1.0.0.0)(Units metres)(Name T)(Duration 1))", "no-bones");
	ExpectAnimationRejected(loader, "(Sexy.DollAnimation (Version 1.0.0.0)(Units metres)(Name)(Duration 1)(Bones 1 (Bone a)))", "no-name");
	ExpectAnimationRejected(loader, "(Sexy.DollAnimation (Version 1.0.0.0)(Units metres)(Name T)(Duration 1)(Bones 1 (Bone a))", "unbalanced-parens");
	ExpectAnimationRejected(loader, "Sexy.DollAnimation", "not-compound");
	ExpectAnimationRejected(loader, "", "empty");
}

void TestAnimationAcceptsGoodFiles()
{
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();

	int nLoads = 0;
	auto onLoad = [&nLoads](const IDollAnimation&) { nLoads++; };

	// No (FPS) and no (Frames): derived. 3 frames over 1 second is 2 FPS
	HString text = AnimFile("1.0.0.0", "metres", "Derived", "1.0", "", GoodBones());
	auto& derived = loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "derived", onLoad);
	VALIDATE(nLoads == 1);
	VALIDATE(derived.Id().value == 1);
	VALIDATE(Eq(derived.Name(), "derived"));
	VALIDATE(Eq(derived.SequenceName(), "Derived"));
	VALIDATE(derived.FrameCount() == 3);
	VALIDATE(derived.ChannelCount() == 3);
	VALIDATE(fabsf(derived.FramesPerSecond() - 2.0f) < 1.0e-5f);
	VALIDATE(fabsf(derived.Duration() - 1.0f) < 1.0e-6f);

	// Channels are in file order. Lookups are exact
	VALIDATE(Eq(derived.GetChannel(0).BoneName(), "root"));
	VALIDATE(Eq(derived.GetChannel(1).BoneName(), "pelvis"));
	VALIDATE(Eq(derived.GetChannel(2).BoneName(), "spine_01"));
	VALIDATE(derived.GetChannel(0).GetFrameArray().nElements == 0);
	VALIDATE(derived.GetChannel(1).GetFrameArray().nElements == 3);
	VALIDATE(derived.GetChannel(2).GetFrameArray().nElements == 1);
	VALIDATE(derived.FindChannel("pelvis") == &derived.GetChannel(1));
	VALIDATE(derived.FindChannel("Pelvis") == nullptr);
	VALIDATE(derived.FindChannel("nonesuch") == nullptr);

	auto pelvis = derived.GetChannel(1).GetFrameArray();
	VALIDATE(fabsf(pelvis.data[2].position.x - 0.02f) < 1.0e-6f);
	VALIDATE(pelvis.data[2].rotation.s == 1.0f);
	VALIDATE(pelvis.data[2].scale.z == 1.0f);

	bool threw = false;
	try { derived.GetChannel(3); } catch (IException&) { threw = true; }
	VALIDATE(threw);
	threw = false;
	try { derived.GetChannel(-1); } catch (IException&) { threw = true; }
	VALIDATE(threw);

	// Same source name is cached. The callback is not called a second time
	auto& again = loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "derived", onLoad);
	VALIDATE(&again == &derived);
	VALIDATE(nLoads == 1);

	// Consistent (FPS) and (Frames) in either order are accepted
	text = AnimFile("1.0.0.0", "metres", "Declared", "1.0", "(Frames 3)(FPS 2)", GoodBones());
	auto& declared = loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "declared", onLoad);
	VALIDATE(nLoads == 2);
	VALIDATE(declared.Id().value == 2);
	VALIDATE(declared.FrameCount() == 3 && declared.FramesPerSecond() == 2.0f);

	// A rate within half a frame of the duration is accepted: 30 FPS and 411 frames are 13.666667 seconds, which does not divide exactly
	text = AnimFile("1.0.0.0", "metres", "Rounded", "13.666667", "(FPS 30)(Frames 411)", Cat("(Bones 1 ", AnimBone("a", 411), ")"));
	auto& rounded = loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "rounded", onLoad);
	VALIDATE(rounded.FrameCount() == 411);

	// Failed loads do not consume ids
	ExpectAnimationRejected(*loader, AnimFile("1.0.0.0", "feet", "Bad", "1.0", "", GoodBones()), "bad");
	text = AnimFile("1.0.0.0", "metres", "Static", "0.5", "", Cat("(Bones 2 ", AnimBone("a", 1), AnimBone("b", 0), ")"));
	auto& constantPose = loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "static", onLoad);
	VALIDATE(constantPose.Id().value == 4);
	VALIDATE(constantPose.FrameCount() == 1);
	VALIDATE(constantPose.FramesPerSecond() == 0.0f);

	// Throwing from the callback un-caches the animation
	threw = false;
	try
	{
		text = AnimFile("1.0.0.0", "metres", "Callback", "1.0", "", GoodBones());
		loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "callback", [](const IDollAnimation&) { Throw(0, "callback throws"); });
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
	VALIDATE(loader->Find("callback") == nullptr);

	// Lookups
	VALIDATE(loader->Find(IdDollAnimation()) == nullptr);
	VALIDATE(loader->Find(derived.Id()) == &derived);
	VALIDATE(loader->Find(IdDollAnimation(4)) == &constantPose);
	VALIDATE(loader->Find("declared") == &declared);
	VALIDATE(loader->Find("nonesuch") == nullptr);

	threw = false;
	try { loader->Find(IdDollAnimation(5)); } catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { loader->Find(""); } catch (IException&) { threw = true; }
	VALIDATE(threw);

	TestAnimationRejectsBadFiles(*loader);
}

float QuatLengthSq(const Quat& q)
{
	return q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
}

// Imports the disco dance from the same UE5 skeleton as the doll
void TestAnimationImport(const IDollModel& doll, IDollAnimationLoader& loader, cstr pingPath)
{
	AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
	AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);
	AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(2_megabytes);

	Rococo::Time::ticks start = Rococo::Time::TickCount();
	installation->LoadResource(pingPath, *buffer, 256_megabytes);
	Rococo::Time::ticks loadTime = Rococo::Time::TickCount();

	fstring sFile = fstring{ (cstr)buffer->GetData(), (int32)buffer->Length() };
	auto& anim = loader.LoadFromSExprString(sFile, pingPath, [](const IDollAnimation&) {});
	Rococo::Time::ticks endTime = Rococo::Time::TickCount();

	printf("Animation loaded in %lf ms\n", 1000.0 * (loadTime - start) / (double)Rococo::Time::TickHz());
	printf("Animation parsed in %lf ms\n", 1000.0 * (endTime - loadTime) / (double)Rococo::Time::TickHz());

	VALIDATE(anim.Id().value > 0);
	VALIDATE(Eq(anim.Name(), pingPath));
	VALIDATE(Eq(anim.SequenceName(), "BPA_AS_DiscoDance"));
	VALIDATE(fabsf(anim.Duration() - 13.666667f) < 1.0e-4f);
	VALIDATE(anim.FrameCount() == 411);
	VALIDATE(fabsf(anim.FramesPerSecond() - 30.0f) < 1.0e-3f);
	VALIDATE(anim.ChannelCount() == 342);

	// Loading again hits the cache
	VALIDATE(&loader.LoadFromSExprString(sFile, pingPath, [](const IDollAnimation&) { Throw(0, "Should not be called again"); }) == &anim);
	VALIDATE(loader.Find(pingPath) == &anim);
	VALIDATE(loader.Find(anim.Id()) == &anim);

	// Every bone of the doll body has a channel with exactly the same name, and every channel names a bone of the body
	const auto& body = doll.GetSubModel(0);
	VALIDATE(Eq(body.Name(), "Body"));
	auto bones = body.GetBoneArray();

	VALIDATE(bones.nElements == (size_t)anim.ChannelCount());

	size_t nUnanimated = 0;
	size_t nConstant = 0;
	size_t nAnimated = 0;
	size_t nBindPositionMismatch = 0;

	for (size_t i = 0; i < bones.nElements; i++)
	{
		const auto& bone = bones.data[i];
		const IDollBoneChannel* channel = anim.FindChannel(bone.boneName);
		if (channel == nullptr)
		{
			Throw(0, "Error: %s line %d. The animation has no channel for doll bone %s", __FUNCTION__, __LINE__, bone.boneName);
		}

		VALIDATE(Eq(channel->BoneName(), bone.boneName));

		auto frames = channel->GetFrameArray();
		VALIDATE(frames.nElements == 0 || frames.nElements == 1 || frames.nElements == (size_t)anim.FrameCount());

		if (frames.nElements == 0)
		{
			nUnanimated++;
		}
		else if (frames.nElements == 1)
		{
			nConstant++;
		}
		else
		{
			nAnimated++;
		}

		for (size_t j = 0; j < frames.nElements; j++)
		{
			const Animation::Frame& f = frames.data[j];
			VALIDATE(fabsf(QuatLengthSq(f.rotation) - 1.0f) < 1.0e-4f);
			VALIDATE(f.scale.x > 0 && f.scale.y > 0 && f.scale.z > 0);

			// The skeleton is in local space and metres: a bone should never be translated more than 3 metres from its parent
			VALIDATE(fabsf(f.position.x) < 3.0f && fabsf(f.position.y) < 3.0f && fabsf(f.position.z) < 3.0f);
		}

		// A bone that is held constant keeps the bone length of the doll
		if (frames.nElements == 1)
		{
			Vec3 d = Subtract3(frames.data[0].position, bone.transform.translation);
			if (Dot3(d, d) > 1.0e-8f)
			{
				nBindPositionMismatch++;
			}
		}
	}

	VALIDATE(nUnanimated + nConstant + nAnimated == bones.nElements);
	VALIDATE(nAnimated > 0);

	// The root has no frames, and the pelvis moves
	const IDollBoneChannel* root = anim.FindChannel("root");
	VALIDATE(root != nullptr && root->GetFrameArray().nElements == 0);

	const IDollBoneChannel* pelvis = anim.FindChannel("pelvis");
	VALIDATE(pelvis != nullptr);

	auto pelvisFrames = pelvis->GetFrameArray();
	VALIDATE(pelvisFrames.nElements == 411);
	VALIDATE(Dot3(Subtract3(pelvisFrames.data[0].position, pelvisFrames.data[200].position), Subtract3(pelvisFrames.data[0].position, pelvisFrames.data[200].position)) > 1.0e-6f);

	// Names are the doll's names, exactly. Wrong case finds nothing
	VALIDATE(anim.FindChannel("Pelvis") == nullptr);

	printf("Animation %s: %d frames at %.3f FPS over %.4f seconds. Of %d channels, %llu are not animated, %llu constant and %llu animated. %llu constant positions differ from the bind pose\n",
		anim.SequenceName(), anim.FrameCount(), anim.FramesPerSecond(), anim.Duration(), anim.ChannelCount(),
		(unsigned long long) nUnanimated, (unsigned long long) nConstant, (unsigned long long) nAnimated, (unsigned long long) nBindPositionMismatch);

	// Constant bones are expected to sit at the doll's bind positions
	VALIDATE(nBindPositionMismatch == 0);
}

void TestAnimation(const IDollModel& doll)
{
	TestAnimationAcceptsGoodFiles();

	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	TestAnimationImport(doll, *loader, "!models/animation/DiscoDance.anim.s");
}

// ---- Animation sampling tests ----

HString Bone3(cstr name, const HString& f0, const HString& f1, const HString& f2)
{
	return Cat(Cat("(Bone ", name, f0, f1, f2), ")");
}

// A skeleton of five bones along the X axis: root, arm, hand, with a tail and a spare hanging off the root
//   root (0,0,0), arm (1,0,0) child of root, hand (1,0,0) child of arm, tail (0,-1,0) child of root, spare (0,0,5) child of root.
// The bind pose origins are (0,0,0), (1,0,0), (2,0,0), (0,-1,0) and (0,0,5)
struct SampleSkeleton
{
	Geometry::Bone bones[5];
	AutoFree<Skinning::ISkeletonPose> pose;

	SampleSkeleton(cstr armName = "arm")
	{
		bones[0] = MakeBone(0, -1, "root", Vec3{ 0,0,0 });
		bones[1] = MakeBone(1, 0, armName, Vec3{ 1,0,0 });
		bones[2] = MakeBone(2, 1, "hand", Vec3{ 1,0,0 });
		bones[3] = MakeBone(3, 0, "tail", Vec3{ 0,-1,0 });
		bones[4] = MakeBone(4, 0, "spare", Vec3{ 0,0,5 });
		pose = Skinning::CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ bones, 5 });
	}

	ArrayInternal<Geometry::Bone> Bones() const
	{
		return { bones, 5 };
	}

	std::vector<Matrix4x4> Palette()
	{
		std::vector<int32> all = { 0, 1, 2, 3, 4 };
		std::vector<Matrix4x4> palette;
		ComputePalette(*pose, all, palette);
		return palette;
	}
};

bool NearlyEqual3(const Vec3& a, const Vec3& b, float tolerance)
{
	return NearlyEqual(a.x, b.x, tolerance) && NearlyEqual(a.y, b.y, tolerance) && NearlyEqual(a.z, b.z, tolerance);
}

// 3 frames over one second: 2 frames per second. Frames are at 0, 0.5 and 1 second
//   arm:   rises 1 metre per key along Y, from (1,0,0), without rotation
//   hand:  constant local translation (1,0,0), turns anticlockwise about Z 0, 90 and 180 degrees
//   tail:  a single key, constant at (0,-2,0), which is not its bind position
//   root:  no frames
//   ghost: not in the skeleton
HString SampleAnimationText()
{
	HString arm = Bone3("arm", AnimFrame(0, 1, 0, 0), AnimFrame(1, 1, 1, 0), AnimFrame(2, 1, 2, 0));
	HString hand = Bone3("hand", AnimFrame(0, 1, 0, 0, "0 0 0 1"), AnimFrame(1, 1, 0, 0, "0 0 0.707107 0.707107"), AnimFrame(2, 1, 0, 0, "0 0 1 0"));
	HString ghost = Bone3("ghost", AnimFrame(0), AnimFrame(1), AnimFrame(2));
	HString tail = Cat("(Bone tail", AnimFrame(0, 0, -2, 0), ")");
	HString root = AnimBone("root", 0);

	return AnimFile("1.0.0.0", "metres", "Sampled", "1.0", "", Cat(Cat("(Bones 5 ", root, arm, hand, tail), ghost, ")"));
}

void TestFrameSelection()
{
	using namespace Skinning;

	auto Check = [](AnimationFrames f, int32 a, int32 b, float blend)
	{
		if (f.frameA != a || f.frameB != b || !NearlyEqual(f.blend, blend, 1.0e-5f))
		{
			printf("Frame selection: got (%d, %d, %f), expected (%d, %d, %f)\n", f.frameA, f.frameB, f.blend, a, b, blend);
		}
		VALIDATE(f.frameA == a);
		VALIDATE(f.frameB == b);
		VALIDATE(NearlyEqual(f.blend, blend, 1.0e-5f));
	};

	// Clamped: 3 frames at 2 fps
	Check(ComputeAnimationFrames(3, 2.0f, 0.0f, false), 0, 0, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, 0.25f, false), 0, 1, 0.5f);
	Check(ComputeAnimationFrames(3, 2.0f, 0.5f, false), 1, 2, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, 0.75f, false), 1, 2, 0.5f);
	Check(ComputeAnimationFrames(3, 2.0f, 1.0f, false), 2, 2, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, 100.0f, false), 2, 2, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, -1.0f, false), 0, 0, 0.0f);

	// Looped: the period is 3 frames, 1.5 seconds, and the last frame blends into the first
	Check(ComputeAnimationFrames(3, 2.0f, 0.0f, true), 0, 1, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, 0.25f, true), 0, 1, 0.5f);
	Check(ComputeAnimationFrames(3, 2.0f, 1.0f, true), 2, 0, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, 1.25f, true), 2, 0, 0.5f);
	Check(ComputeAnimationFrames(3, 2.0f, 1.5f, true), 0, 1, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, 1.75f, true), 0, 1, 0.5f);
	Check(ComputeAnimationFrames(3, 2.0f, 1.5f * 100 + 0.5f, true), 1, 2, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, -0.25f, true), 2, 0, 0.5f);
	Check(ComputeAnimationFrames(3, 2.0f, -1.5f, true), 0, 1, 0.0f);

	// A single frame is a constant pose, and the frame rate does not matter
	Check(ComputeAnimationFrames(1, 0.0f, 5.0f, true), 0, 0, 0.0f);
	Check(ComputeAnimationFrames(1, 30.0f, 5.0f, false), 0, 0, 0.0f);

	// A time that is not a number is treated as zero
	Check(ComputeAnimationFrames(3, 2.0f, NAN, true), 0, 1, 0.0f);
	Check(ComputeAnimationFrames(3, 2.0f, std::numeric_limits<float>::infinity(), false), 0, 0, 0.0f);

	bool threw = false;
	try { (void) ComputeAnimationFrames(0, 2.0f, 0.0f, false); } catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { (void) ComputeAnimationFrames(3, 0.0f, 0.0f, false); } catch (IException&) { threw = true; }
	VALIDATE(threw);
}

void TestPoseLocalTransform()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	auto& pose = *skeleton.pose;

	// Bind pose
	for (auto& m : skeleton.Palette())
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-5f));
	}

	// Moving the arm along Y moves the arm and the hand, but not the others
	Geometry::Transform t;
	t.rotation = Quat();
	t.scale = Vec3{ 1,1,1 };
	t.translation = Vec3{ 1, 3, 0 };
	pose.SetLocalTransform(1, t);

	auto palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[1], Vec3{ 1,0,0 }), Vec3{ 1,3,0 }, 1.0e-5f));
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 2,0,0 }), Vec3{ 2,3,0 }, 1.0e-5f));
	VALIDATE(IsNearlyIdentity(palette[0], 1.0e-5f));
	VALIDATE(IsNearlyIdentity(palette[3], 1.0e-5f));
	VALIDATE(IsNearlyIdentity(palette[4], 1.0e-5f));

	// SetRotation still works, and is applied on top of the override: turn the arm 90 degrees about Z, so the hand goes from (2,3,0) to (1,4,0)
	pose.SetRotation(1, Euler(0, 0, 90));
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 2,0,0 }), Vec3{ 1,4,0 }, 1.0e-4f));

	// Clearing the override leaves the rotation, ResetPose removes everything
	pose.ClearLocalTransform(1);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 2,0,0 }), Vec3{ 1,1,0 }, 1.0e-4f));

	pose.SetLocalTransform(1, t);
	pose.ResetPose();
	for (auto& m : skeleton.Palette())
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-5f));
	}

	// A rotation that is not unit length is normalized, as for the bind pose
	t.translation = Vec3{ 1, 0, 0 };
	t.rotation = Quat(Vec3{ 0, 0, 2.0f * 0.707107f }, 2.0f * 0.707107f);
	pose.SetLocalTransform(1, t);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 2,0,0 }), Vec3{ 1,1,0 }, 1.0e-4f));

	bool threw = false;
	try { pose.SetLocalTransform(5, t); } catch (IException&) { threw = true; }
	VALIDATE(threw);
	threw = false;
	try { pose.ClearLocalTransform(-1); } catch (IException&) { threw = true; }
	VALIDATE(threw);
}

void TestAnimationSampling()
{
	using namespace Skinning;

	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString text = SampleAnimationText();
	auto& anim = loader->LoadFromSExprString(text.to_fstring(), "sampled", [](const IDollAnimation&) {});
	VALIDATE(anim.FrameCount() == 3);
	VALIDATE(anim.FramesPerSecond() == 2.0f);

	SampleSkeleton skeleton;
	auto& pose = *skeleton.pose;

	// Name matching: root, arm, hand and tail have channels. Spare has none, and the ghost channel has no bone
	AutoFree<IAnimationBinding> binding = CreateAnimationBinding(anim, skeleton.Bones());
	VALIDATE(binding->MatchedBoneCount() == 4);
	VALIDATE(binding->BoneCount() == 5);
	VALIDATE(&binding->Animation() == &anim);
	VALIDATE(binding->Channel(0) != nullptr && binding->Channel(0)->GetFrameArray().nElements == 0);
	VALIDATE(binding->Channel(1) != nullptr && binding->Channel(1)->GetFrameArray().nElements == 3);
	VALIDATE(binding->Channel(3) != nullptr && binding->Channel(3)->GetFrameArray().nElements == 1);
	VALIDATE(binding->Channel(4) == nullptr);

	bool threw = false;
	try { (void) binding->Channel(5); } catch (IException&) { threw = true; }
	VALIDATE(threw);

	// Names are matched exactly, so a bone called Arm does not match arm
	{
		SampleSkeleton shouting("Arm");
		AutoFree<IAnimationBinding> shoutingBinding = CreateAnimationBinding(anim, shouting.Bones());
		VALIDATE(shoutingBinding->MatchedBoneCount() == 3);
		VALIDATE(shoutingBinding->Channel(1) == nullptr);
	}

	// Time 0. The arm is at (1,0,0), which is its bind position. The hand is turned by nothing.
	SampleAnimation(*binding, 0.0f, false, pose);
	auto palette = skeleton.Palette();
	VALIDATE(IsNearlyIdentity(palette[0], 1.0e-5f)); // A channel without frames is the bind pose
	VALIDATE(IsNearlyIdentity(palette[1], 1.0e-5f));
	VALIDATE(IsNearlyIdentity(palette[2], 1.0e-5f));
	VALIDATE(IsNearlyIdentity(palette[4], 1.0e-5f)); // A bone without a channel is the bind pose

	// A channel with one key holds that key for the whole animation. The tail's bind position is (0,-1,0) and the key is (0,-2,0)
	VALIDATE(NearlyEqual3(Apply(palette[3], Vec3{ 0,-1,0 }), Vec3{ 0,-2,0 }, 1.0e-5f));

	// A static channel that equals the bind pose gives the bind pose: put the key on the bind position and the palette is the identity
	{
		HString bindTail = AnimFile("1.0.0.0", "metres", "Bind", "1.0", "", Cat("(Bones 1 (Bone tail", AnimFrame(0, 0, -1, 0), "))"));
		auto& bindAnim = loader->LoadFromSExprString(bindTail.to_fstring(), "bind", [](const IDollAnimation&) {});
		AutoFree<IAnimationBinding> bindBinding = CreateAnimationBinding(bindAnim, skeleton.Bones());
		SampleAnimation(*bindBinding, 0.7f, true, pose);
		VALIDATE(IsNearlyIdentity(skeleton.Palette()[3], 1.0e-5f));
		SampleAnimation(*binding, 0.0f, false, pose);
	}

	// Frame interpolation. Halfway between the first two keys, the arm is at (1,0.5,0), and the hand origin is (2,0.5,0) turned 45 degrees about Z
	SampleAnimation(*binding, 0.25f, false, pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[1], Vec3{ 1,0,0 }), Vec3{ 1,0.5f,0 }, 1.0e-5f));
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 2,0,0 }), Vec3{ 2,0.5f,0 }, 1.0e-5f));
	const float cos45 = 0.70710678f;
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 3,0,0 }), Vec3{ 2 + cos45, 0.5f + cos45, 0 }, 1.0e-4f));

	// On a key. The arm is at (1,1,0) and the hand is turned 90 degrees, so a point one metre along the bind hand is one metre along Y from the hand origin
	SampleAnimation(*binding, 0.5f, false, pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 3,0,0 }), Vec3{ 2,2,0 }, 1.0e-4f));

	// Clamped: well past the end is the last key, 180 degrees, so the bind point (3,0,0) goes to the other side of the hand origin
	SampleAnimation(*binding, 50.0f, false, pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[1], Vec3{ 1,0,0 }), Vec3{ 1,2,0 }, 1.0e-5f));
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 3,0,0 }), Vec3{ 1,2,0 }, 1.0e-4f));

	// Before the start is the first key
	SampleAnimation(*binding, -3.0f, false, pose);
	VALIDATE(IsNearlyIdentity(skeleton.Palette()[2], 1.0e-5f));

	// Looping. The period is 1.5 seconds: time t + period is the same pose as time t.
	for (float t : { 0.0f, 0.1f, 0.25f, 0.6f, 1.1f, 1.4f })
	{
		SampleAnimation(*binding, t, true, pose);
		auto p0 = skeleton.Palette();
		SampleAnimation(*binding, t + 1.5f, true, pose);
		auto p1 = skeleton.Palette();
		SampleAnimation(*binding, t + 1.5f * 40, true, pose);
		auto p2 = skeleton.Palette();

		for (size_t i = 0; i < p0.size(); i++)
		{
			VALIDATE(NearlyEqual3(Apply(p0[i], Vec3{ 3,1,0 }), Apply(p1[i], Vec3{ 3,1,0 }), 1.0e-4f));
			VALIDATE(NearlyEqual3(Apply(p0[i], Vec3{ 3,1,0 }), Apply(p2[i], Vec3{ 3,1,0 }), 2.0e-3f));
		}
	}

	// The wrap from the last key to the first takes a quarter of a second: at 1.25 s the arm is half way between (1,2,0) and (1,0,0), so at (1,1,0)
	SampleAnimation(*binding, 1.25f, true, pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[1], Vec3{ 1,0,0 }), Vec3{ 1,1,0 }, 1.0e-5f));

	// Looping does not blend past the last key when clamped
	SampleAnimation(*binding, 1.25f, false, pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[1], Vec3{ 1,0,0 }), Vec3{ 1,2,0 }, 1.0e-5f));

	// Rotations given with SetRotation are kept when sampling
	pose.SetRotation(4, Euler(0, 0, 90));
	SampleAnimation(*binding, 0.25f, false, pose);
	palette = skeleton.Palette();
	VALIDATE(!IsNearlyIdentity(palette[4], 1.0e-3f));

	// Sampling into a pose with a different number of bones is an error
	Geometry::Bone twoBones[2] = { MakeBone(0, -1, "root", Vec3{ 0,0,0 }), MakeBone(1, 0, "arm", Vec3{ 1,0,0 }) };
	AutoFree<ISkeletonPose> shortPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ twoBones, 2 });
	threw = false;
	try { SampleAnimation(*binding, 0.0f, false, *shortPose); } catch (IException&) { threw = true; }
	VALIDATE(threw);

	// Normalized times
	VALIDATE(NearlyEqual(NormalizeAnimationTime(anim, 0.25f, false), 0.25f, 1.0e-6f));
	VALIDATE(NearlyEqual(NormalizeAnimationTime(anim, 7.0f, false), 1.0f, 1.0e-6f));
	VALIDATE(NearlyEqual(NormalizeAnimationTime(anim, -7.0f, false), 0.0f, 1.0e-6f));
	VALIDATE(NearlyEqual(NormalizeAnimationTime(anim, 1.75f, true), 0.25f, 1.0e-5f));
	VALIDATE(NearlyEqual(NormalizeAnimationTime(anim, -0.25f, true), 1.25f, 1.0e-5f));
	VALIDATE(NearlyEqual(NormalizeAnimationTime(anim, NAN, true), 0.0f, 1.0e-6f));
}

// The sign of a quaternion does not matter to a rotation, and exporters flip it freely, so sampling has to take the short way round
void TestAnimationShortestPath()
{
	using namespace Skinning;

	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();

	// The hand turns 0, 10 and 20 degrees about Z, but the second key has its sign flipped, as the exporter does when it normalizes
	// The sine and cosine of half of 10 and 20 degrees
	HString hand = Bone3("hand",
		AnimFrame(0, 1, 0, 0, "0 0 0 1"),
		AnimFrame(1, 1, 0, 0, "0 0 -0.087156 -0.996195"),
		AnimFrame(2, 1, 0, 0, "0 0 0.173648 0.984808"));

	HString text = AnimFile("1.0.0.0", "metres", "Flipped", "1.0", "", Cat("(Bones 1 ", hand, ")"));
	auto& anim = loader->LoadFromSExprString(text.to_fstring(), "flipped", [](const IDollAnimation&) {});

	SampleSkeleton skeleton;
	AutoFree<IAnimationBinding> binding = CreateAnimationBinding(anim, skeleton.Bones());
	VALIDATE(binding->MatchedBoneCount() == 1);

	const float degrees = 3.14159265f / 180.0f;

	// A quarter of a second is half way between the first two keys. Going the short way is 5 degrees. The long way would be 175 degrees.
	SampleAnimation(*binding, 0.25f, false, *skeleton.pose);
	auto palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 3,0,0 }), Vec3{ 2 + cosf(5 * degrees), sinf(5 * degrees), 0 }, 2.0e-4f));

	// Half way between 10 and 20 degrees, one of the keys being flipped
	SampleAnimation(*binding, 0.75f, false, *skeleton.pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 3,0,0 }), Vec3{ 2 + cosf(15 * degrees), sinf(15 * degrees), 0 }, 2.0e-4f));

	// Exactly on the flipped key it is 10 degrees, not the same as its negative
	SampleAnimation(*binding, 0.5f, false, *skeleton.pose);
	palette = skeleton.Palette();
	VALIDATE(NearlyEqual3(Apply(palette[2], Vec3{ 3,0,0 }), Vec3{ 2 + cosf(10 * degrees), sinf(10 * degrees), 0 }, 2.0e-4f));
}

void TestPlaybackOnDoll(const IDollModel& doll, const IDollAnimation& anim)
{
	using namespace Skinning;

	for (int32 subModelIndex = 0; subModelIndex < doll.SubModelCount(); subModelIndex++)
	{
		const auto& subModel = doll.GetSubModel(subModelIndex);
		auto bones = subModel.GetBoneArray();
		const auto& lod = subModel.Lod(0);
		auto vertices = lod.GetVertexArray();

		AutoFree<IAnimationBinding> binding = CreateAnimationBinding(anim, bones);
		AutoFree<ISubModelSkin> skin = BuildSubModelSkin(lod, (int32)bones.nElements, 1024);
		auto paletteBones = skin->PaletteBones();
		auto weights = skin->VertexWeights();
		AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);

		// Every body bone has a channel. The face shares a few bones with the body (the spine, neck and head), and the rest of the face rig is untouched by the animation.
		// The Hair has only the chain from the root to the head, all of which are body bones, so all of its bones have channels
		if (Eq(subModel.Name(), "Body") || Eq(subModel.Name(), "Hair"))
		{
			VALIDATE(binding->MatchedBoneCount() == (int32)bones.nElements);
		}
		else
		{
			VALIDATE(binding->MatchedBoneCount() > 0 && binding->MatchedBoneCount() < (int32)bones.nElements);
		}

		printf("Playback of %s on %s: %d of %llu bones have channels\n", anim.SequenceName(), subModel.Name(), binding->MatchedBoneCount(), (unsigned long long) bones.nElements);

		// Bounds of the bind pose
		auto Bounds = [&](float& minZ, float& maxZ, float& minX, float& maxX)
		{
			std::vector<int32> boneList(paletteBones.data, paletteBones.data + paletteBones.nElements);
			std::vector<Matrix4x4> palette;
			ComputePalette(*pose, boneList, palette);

			minZ = minX = 1.0e30f;
			maxZ = maxX = -1.0e30f;

			for (size_t i = 0; i < vertices.nElements; i++)
			{
				const SkinWeights4& w = weights.data[i];
				Vec3 p{ 0,0,0 };
				for (int k = 0; k < 4; k++)
				{
					Vec3 q = Apply(palette[w.bone[k]], vertices.data[i].position);
					float f = w.weight[k] / 65535.0f;
					p.x += f * q.x;
					p.y += f * q.y;
					p.z += f * q.z;
				}

				VALIDATE(isfinite(p.x) && isfinite(p.y) && isfinite(p.z));
				minZ = fminf(minZ, p.z);
				maxZ = fmaxf(maxZ, p.z);
				minX = fminf(minX, p.x);
				maxX = fmaxf(maxX, p.x);
			}
		};

		float bindMinZ, bindMaxZ, bindMinX, bindMaxX;
		Bounds(bindMinZ, bindMaxZ, bindMinX, bindMaxX);

		// Posed through the dance, the doll stays a person sized thing near the origin, and it does move
		float totalMovement = 0;
		for (float t : { 0.0f, 1.0f, 3.4f, 6.8f, 10.2f, 13.6f })
		{
			SampleAnimation(*binding, t, true, *pose);

			float minZ, maxZ, minX, maxX;
			Bounds(minZ, maxZ, minX, maxX);

			printf("  %s at %.1f s: height %.3f to %.3f metres, X %.3f to %.3f (bind pose: height %.3f to %.3f, X %.3f to %.3f)\n", subModel.Name(), t, minZ, maxZ, minX, maxX, bindMinZ, bindMaxZ, bindMinX, bindMaxX);
			VALIDATE(minZ > -0.5f && maxZ < 2.6f);
			VALIDATE(minX > -2.0f && maxX < 2.0f);
			VALIDATE((maxZ - minZ) > 0.15f);

			totalMovement += fabsf(minZ - bindMinZ) + fabsf(maxZ - bindMaxZ) + fabsf(minX - bindMinX) + fabsf(maxX - bindMaxX);

			// The root has no frames, so its palette is the identity
			std::vector<int32> rootOnly = { 0 };
			std::vector<Matrix4x4> rootPalette;
			ComputePalette(*pose, rootOnly, rootPalette);
			VALIDATE(IsNearlyIdentity(rootPalette[0], 1.0e-4f));
		}

		VALIDATE(totalMovement > 0.05f);
	}
}

// The face is a separate skeleton that shares the spine, neck and head with the body, so as the dancer moves the shared bones have to be in the same place in both
void TestFaceFollowsBody(const IDollModel& doll, const IDollAnimation& anim)
{
	using namespace Skinning;

	VALIDATE(doll.SubModelCount() >= 2); // Body and Face, and the Hair since it was added to content/models
	const auto& body = doll.GetSubModel(0);
	const auto& face = doll.GetSubModel(1);
	auto bodyBones = body.GetBoneArray();
	auto faceBones = face.GetBoneArray();

	AutoFree<IAnimationBinding> bodyBinding = CreateAnimationBinding(anim, bodyBones);
	AutoFree<IAnimationBinding> faceBinding = CreateAnimationBinding(anim, faceBones);
	AutoFree<ISkeletonPose> bodyPose = CreateSkeletonPose(bodyBones);
	AutoFree<ISkeletonPose> facePose = CreateSkeletonPose(faceBones);

	auto PosedOrigins = [](ISkeletonPose& pose)
	{
		std::vector<int32> all(pose.BoneCount());
		for (int32 i = 0; i < pose.BoneCount(); i++)
		{
			all[i] = i;
		}

		std::vector<Matrix4x4> palette;
		ComputePalette(pose, all, palette);

		std::vector<Vec3> origins(all.size());
		for (size_t i = 0; i < all.size(); i++)
		{
			origins[i] = Apply(palette[i], pose.BindOrigin((int32)i));
		}
		return origins;
	};

	size_t nShared = 0;
	for (float t : { 0.0f, 2.5f, 5.0f, 9.1f, 13.0f })
	{
		SampleAnimation(*bodyBinding, t, true, *bodyPose);
		SampleAnimation(*faceBinding, t, true, *facePose);

		auto bodyOrigins = PosedOrigins(*bodyPose);
		auto faceOrigins = PosedOrigins(*facePose);

		nShared = 0;
		for (size_t i = 0; i < faceBones.nElements; i++)
		{
			int32 bodyIndex = body.GetBoneIndex(faceBones.data[i].boneName);
			if (bodyIndex >= 0)
			{
				nShared++;
				if (!NearlyEqual3(bodyOrigins[bodyIndex], faceOrigins[i], 1.0e-3f))
				{
					printf("Bone %s at %.1f s: body (%f %f %f) face (%f %f %f)\n", faceBones.data[i].boneName, t, bodyOrigins[bodyIndex].x, bodyOrigins[bodyIndex].y, bodyOrigins[bodyIndex].z, faceOrigins[i].x, faceOrigins[i].y, faceOrigins[i].z);
				}
				VALIDATE(NearlyEqual3(bodyOrigins[bodyIndex], faceOrigins[i], 1.0e-3f));
			}
		}
	}

	VALIDATE(nShared == (size_t)faceBinding->MatchedBoneCount());
	printf("Face and body agree on the posed position of their %llu shared bones\n", (unsigned long long) nShared);
}

// The Hair of a doll, as the UE5 exporter writes it for the cards of a groom, has its own skeleton: the chain of Face bones from the root to the head, with the names and bind transforms of the Face,
// and every vertex bound rigidly to the head. This builds such a Hair from the Face of MarySue, with a quad of cards above her head, and checks that the dance carries the cards with the head of the Body,
// as when the doll house plays the same animation on the Body and on the Hair
void TestHairFollowsBody(const IDollModel& doll, const IDollAnimation& anim)
{
	using namespace Skinning;

	const auto& body = doll.GetSubModel(0);
	const auto& face = doll.GetSubModel(1);
	VALIDATE(Eq(body.Name(), "Body") && Eq(face.Name(), "Face"));

	auto faceBones = face.GetBoneArray();
	int32 faceHead = face.GetBoneIndex("head");
	int32 bodyHead = body.GetBoneIndex("head");
	VALIDATE(faceHead > 0 && bodyHead > 0);

	// The chain from the root of the Face to its head, root first, as the exporter writes it
	std::vector<int32> chain;
	for (int32 bone = faceHead; bone >= 0; bone = faceBones.data[bone].parentBoneId)
	{
		chain.insert(chain.begin(), bone);
	}

	AutoFree<ISkeletonPose> faceBind = CreateSkeletonPose(faceBones);
	Vec3 h = faceBind->BindOrigin(faceHead);
	const Vec3 cards[4] = { { h.x - 0.1f, h.y, h.z + 0.12f }, { h.x + 0.1f, h.y, h.z + 0.12f }, { h.x + 0.1f, h.y, h.z + 0.2f }, { h.x - 0.1f, h.y, h.z + 0.2f } };

	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
	auto& sb = dsb->Builder();
	sb << "(Sexy.Doll (Version 1.0.0.0) (Units metres) (Space local)\n";

	// A Body and a Face of one triangle, which the test does not use
	for (cstr name : { "Body", "Face" })
	{
		sb << "(" << name << " (Bones 1 (Bone 0 root child-of -1 (Transform (Scale 1 1 1)(Rotn 0 0 0 1)(Tran 0 0 0))))\n"
			"(LODs 1 (LOD 0 (Vertices 3\n"
			"(Vertex 0 (Pos 0 0 0)(Tan 1 0 0)(BiT 0 1 0)(Nor 0 0 1)(RGBA 255 255 255 255)(UV 0 0)(Influences (0 1)))\n"
			"(Vertex 1 (Pos 1 0 0)(Tan 1 0 0)(BiT 0 1 0)(Nor 0 0 1)(RGBA 255 255 255 255)(UV 1 0)(Influences (0 1)))\n"
			"(Vertex 2 (Pos 0 1 0)(Tan 1 0 0)(BiT 0 1 0)(Nor 0 0 1)(RGBA 255 255 255 255)(UV 0 1)(Influences (0 1))))\n"
			"(Sections 1 (Section 0 material 0 (Triangles 1 (0 1 2)))))))\n";
	}

	int32 hairHead = (int32)chain.size() - 1;

	sb.AppendFormat("(Hair (Bones %d\n", (int32)chain.size());
	for (size_t i = 0; i < chain.size(); i++)
	{
		const Geometry::Bone& bone = faceBones.data[chain[i]];
		const Geometry::Transform& t = bone.transform;
		sb.AppendFormat("(Bone %d %s child-of %d (Transform (Scale %.9g %.9g %.9g)(Rotn %.9g %.9g %.9g %.9g)(Tran %.9g %.9g %.9g)))\n", (int32)i, bone.boneName, (int32)i - 1,
			t.scale.x, t.scale.y, t.scale.z, t.rotation.v.x, t.rotation.v.y, t.rotation.v.z, t.rotation.s, t.translation.x, t.translation.y, t.translation.z);
	}
	sb << ")\n(LODs 1 (LOD 0 (Vertices 4\n";
	for (int32 v = 0; v < 4; v++)
	{
		sb.AppendFormat("(Vertex %d (Pos %.9g %.9g %.9g)(Tan 1 0 0)(BiT 0 0 1)(Nor 0 -1 0)(RGBA 255 255 255 255)(UV %d %d)(Influences (%d 65535)))\n", v, cards[v].x, cards[v].y, cards[v].z, (v == 1 || v == 2) ? 1 : 0, v < 2 ? 1 : 0, hairHead);
	}
	sb << ")\n(Sections 1 (Section 0 material 0 (Triangles 2 (0 1 2)(0 2 3)))))))\n)";

	AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
	cstr text = (*sb).buffer;
	const IDollModel& hairDoll = loader->LoadFromSExprString(fstring{ text, (int32)strlen(text) }, "!models/HairFollowsBody.doll.s", [](const IDollModel&) {});
	VALIDATE(hairDoll.SubModelCount() == 3);
	const auto& hair = hairDoll.GetSubModel(2);
	VALIDATE(Eq(hair.Name(), "Hair"));

	auto hairBones = hair.GetBoneArray();
	AutoFree<IAnimationBinding> bodyBinding = CreateAnimationBinding(anim, body.GetBoneArray());
	AutoFree<IAnimationBinding> hairBinding = CreateAnimationBinding(anim, hairBones);

	// Every bone of the chain is a bone of the Body, so the dance drives all of them
	VALIDATE(hairBinding->MatchedBoneCount() == (int32)hairBones.nElements);

	AutoFree<ISkeletonPose> bodyPose = CreateSkeletonPose(body.GetBoneArray());
	AutoFree<ISkeletonPose> hairPose = CreateSkeletonPose(hairBones);
	VALIDATE(NearlyEqual3(hairPose->BindOrigin(hairHead), bodyPose->BindOrigin(bodyHead), 1.0e-3f));

	AutoFree<ISubModelSkin> skin = BuildSubModelSkin(hair.Lod(0), (int32)hairBones.nElements, 1024);
	VALIDATE(skin->PaletteBones().nElements == 1 && skin->PaletteBones().data[0] == hairHead);

	const std::vector<int32> hairPaletteBones = { hairHead };
	const std::vector<int32> bodyPaletteBones = { bodyHead };
	auto vertices = hair.Lod(0).GetVertexArray();

	float maxMovement = 0;
	for (float t : { 0.0f, 2.5f, 5.0f, 9.1f, 13.0f })
	{
		SampleAnimation(*bodyBinding, t, true, *bodyPose);
		SampleAnimation(*hairBinding, t, true, *hairPose);

		std::vector<Matrix4x4> hairPalette, bodyPalette;
		ComputePalette(*hairPose, hairPaletteBones, hairPalette);
		ComputePalette(*bodyPose, bodyPaletteBones, bodyPalette);

		for (size_t i = 0; i < vertices.nElements; i++)
		{
			Vec3 onHair = Apply(hairPalette[0], vertices.data[i].position);
			Vec3 onBody = Apply(bodyPalette[0], vertices.data[i].position);
			if (!NearlyEqual3(onHair, onBody, 1.0e-3f))
			{
				printf("Hair vertex %llu at %.1f s: hair (%f %f %f) body head (%f %f %f)\n", (unsigned long long) i, t, onHair.x, onHair.y, onHair.z, onBody.x, onBody.y, onBody.z);
			}
			VALIDATE(NearlyEqual3(onHair, onBody, 1.0e-3f));

			Vec3 bind = vertices.data[i].position;
			float movement = fmaxf(fabsf(onHair.x - bind.x), fmaxf(fabsf(onHair.y - bind.y), fabsf(onHair.z - bind.z)));
			maxMovement = fmaxf(maxMovement, movement);
		}
	}

	VALIDATE(maxMovement > 0.01f);
	printf("Hair of %llu chain bones follows the head of the Body through the dance. The cards moved up to %.3f metres from the bind pose\n", (unsigned long long) hairBones.nElements, maxMovement);
}

// ---- Animation portfolio tests ----

template<class FUNC>
bool Throws(FUNC f)
{
	try
	{
		f();
	}
	catch (IException&)
	{
		return true;
	}

	return false;
}

// Three frames over one second. The bones are root (no keys), arm, hand and tail (a constant key), which are all in SampleSkeleton
HString WaveAnimationText(cstr name)
{
	HString arm = Bone3("arm", AnimFrame(0, 1, 0, 0), AnimFrame(1, 1, 1, 0), AnimFrame(2, 1, 2, 0));
	HString hand = Bone3("hand", AnimFrame(0, 1, 0, 0), AnimFrame(1, 1, 0, 0), AnimFrame(2, 1, 0, 0));
	HString tail = Cat("(Bone tail", AnimFrame(0, 0, -2, 0), ")");
	HString root = AnimBone("root", 0);

	return AnimFile("1.0.0.0", "metres", name, "1.0", "", Cat(Cat("(Bones 4 ", root, arm, hand, tail), ")"));
}

// All the channels are empty, so the animation does not move anything
HString IdleAnimationText()
{
	return AnimFile("1.0.0.0", "metres", "Idle", "1.0", "", Cat("(Bones 2 ", AnimBone("root", 0), AnimBone("arm", 0), ")"));
}

Geometry::Bone MakeNamedBone(int32 id, cstr name)
{
	return MakeBone(id, id == 0 ? -1 : 0, name, Vec3{ 0,0,0 });
}

void TestRigSignature()
{
	Geometry::Bone abc[3] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "b"), MakeNamedBone(2, "c") };
	Geometry::Bone cab[3] = { MakeNamedBone(0, "c"), MakeNamedBone(1, "a"), MakeNamedBone(2, "b") };
	Geometry::Bone abd[3] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "b"), MakeNamedBone(2, "d") };
	Geometry::Bone ab[2] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "b") };
	Geometry::Bone upper[3] = { MakeNamedBone(0, "A"), MakeNamedBone(1, "b"), MakeNamedBone(2, "c") };
	Geometry::Bone joined[2] = { MakeNamedBone(0, "ab"), MakeNamedBone(1, "c") };
	Geometry::Bone split[2] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "bc") };
	Geometry::Bone twins[2] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "a") };
	Geometry::Bone nameless[2] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "") };

	auto Sig = [](Geometry::Bone* bones, size_t n) { return ComputeRigSignature(ArrayInternal<Geometry::Bone>{ bones, n }); };

	RigSignature a = Sig(abc, 3);
	VALIDATE(a.boneCount == 3);

	// Order of the bones does not matter, the set of names does
	VALIDATE(a == Sig(abc, 3));
	VALIDATE(a == Sig(cab, 3));
	VALIDATE(!(a == Sig(abd, 3)));
	VALIDATE(!(a == Sig(ab, 2)));
	VALIDATE(Sig(ab, 2).boneCount == 2);

	// Names are exact: A is not a
	VALIDATE(!(a == Sig(upper, 3)));

	// Names are separated, so concatenations are not confused
	VALIDATE(!(Sig(joined, 2) == Sig(split, 2)));

	// A skeleton with no bones has a signature, and a rig has to have unique names
	VALIDATE(Sig(abc, 0).boneCount == 0);
	VALIDATE(Throws([&]() { (void) Sig(twins, 2); }));
	VALIDATE(Throws([&]() { (void) Sig(nameless, 2); }));
}

void TestPortfolioOnSampleRig()
{
	AutoFree<IAnimationPortfolioLibrarySupervisor> library = CreateAnimationPortfolioLibrary();
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();

	SampleSkeleton skeleton;
	auto& portfolio = library->Create("sample", skeleton.Bones());

	VALIDATE(Eq(portfolio.Name(), "sample"));
	VALIDATE(portfolio.Count() == 0);
	VALIDATE(portfolio.Rig() == ComputeRigSignature(skeleton.Bones()));
	VALIDATE(portfolio.Rig().boneCount == 5);

	HString waveText = WaveAnimationText("Wave");
	auto& wave = LoadAnimationText(*loader, waveText, "wave.anim");

	HString clapText = WaveAnimationText("Clap");
	auto& clap = LoadAnimationText(*loader, clapText, "clap.anim");

	// Lookup by short name
	portfolio.Add("wave", wave);
	VALIDATE(portfolio.Count() == 1);
	VALIDATE(Eq(portfolio.ShortName(0), "wave"));
	VALIDATE(&portfolio.Animation(0) == &wave);
	VALIDATE(portfolio.Find("wave") == &wave);
	VALIDATE(&portfolio.Get("wave") == &wave);

	portfolio.Add("clap", clap);
	VALIDATE(portfolio.Count() == 2);
	VALIDATE(portfolio.Find("clap") == &clap);
	VALIDATE(portfolio.Find("wave") == &wave);
	VALIDATE(Eq(portfolio.ShortName(1), "clap"));

	// Two names can refer to one animation
	portfolio.Add("hello", wave);
	VALIDATE(portfolio.Find("hello") == &wave);
	VALIDATE(portfolio.Count() == 3);

	// Missing names: Find gives null, Get throws, blank names throw, and the match is case sensitive
	VALIDATE(portfolio.Find("jump") == nullptr);
	VALIDATE(portfolio.Find("Wave") == nullptr);
	VALIDATE(Throws([&]() { (void) portfolio.Get("jump"); }));
	VALIDATE(Throws([&]() { (void) portfolio.Find(""); }));
	VALIDATE(Throws([&]() { (void) portfolio.Find(nullptr); }));
	VALIDATE(Throws([&]() { (void) portfolio.ShortName(3); }));
	VALIDATE(Throws([&]() { (void) portfolio.ShortName(-1); }));
	VALIDATE(Throws([&]() { (void) portfolio.Animation(3); }));

	// The error for a missing name lists what is available
	{
		bool listed = false;
		try
		{
			(void) portfolio.Get("jump");
		}
		catch (IException& ex)
		{
			listed = strstr(ex.Message(), "wave") != nullptr && strstr(ex.Message(), "clap") != nullptr && strstr(ex.Message(), "jump") != nullptr;
		}
		VALIDATE(listed);
	}

	// Duplicate names are refused, whatever animation is offered, and leave the portfolio as it was
	VALIDATE(Throws([&]() { portfolio.Add("wave", wave); }));
	VALIDATE(Throws([&]() { portfolio.Add("wave", clap); }));
	VALIDATE(portfolio.Find("wave") == &wave);
	VALIDATE(portfolio.Count() == 3);

	// Blank names
	VALIDATE(Throws([&]() { portfolio.Add("", wave); }));
	VALIDATE(Throws([&]() { portfolio.Add(nullptr, wave); }));
	VALIDATE(portfolio.Count() == 3);

	// An animation of another skeleton is rejected when added: SampleAnimationText animates a ghost bone
	{
		HString ghostText = SampleAnimationText();
		auto& ghostly = LoadAnimationText(*loader, ghostText, "ghostly.anim");
		VALIDATE(Throws([&]() { portfolio.Add("ghostly", ghostly); }));
		VALIDATE(portfolio.Find("ghostly") == nullptr);
		VALIDATE(portfolio.Count() == 3);

		// The name is not used up by the failure
		portfolio.Add("clap2", clap);
		VALIDATE(portfolio.Count() == 4);
	}

	// An animation that animates nothing is rejected too
	{
		HString idleText = IdleAnimationText();
		auto& idle = LoadAnimationText(*loader, idleText, "idle.anim");
		VALIDATE(Throws([&]() { portfolio.Add("idle", idle); }));
		VALIDATE(portfolio.Find("idle") == nullptr);
	}

	// Compatibility with skeletons. The same bones in another order, in another sub model, are an exact match
	{
		SampleSkeleton same;
		RigCompatibility c = portfolio.Compare(same.Bones());
		VALIDATE(c.isExact && c.sharedBones == 5 && c.portfolioBones == 5 && c.targetBones == 5);
		portfolio.ThrowIfIncompatible(same.Bones(), RigMatch::Exact);
		portfolio.ThrowIfIncompatible(same.Bones(), RigMatch::Partial);

		Geometry::Bone shuffled[5] = { MakeNamedBone(0, "spare"), MakeNamedBone(1, "tail"), MakeNamedBone(2, "hand"), MakeNamedBone(3, "arm"), MakeNamedBone(4, "root") };
		portfolio.ThrowIfIncompatible(ArrayInternal<Geometry::Bone>{ shuffled, 5 }, RigMatch::Exact);
		VALIDATE(ComputeRigSignature(ArrayInternal<Geometry::Bone>{ shuffled, 5 }) == portfolio.Rig());
	}

	// A skeleton with some of the bones is a partial match, not an exact one
	{
		Geometry::Bone armOnly[2] = { MakeNamedBone(0, "root"), MakeNamedBone(1, "arm") };
		ArrayInternal<Geometry::Bone> bones{ armOnly, 2 };
		RigCompatibility c = portfolio.Compare(bones);
		VALIDATE(!c.isExact && c.sharedBones == 2 && c.targetBones == 2 && c.portfolioBones == 5);
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(bones, RigMatch::Exact); }));
		portfolio.ThrowIfIncompatible(bones, RigMatch::Partial);
	}

	// A skeleton with all the bones and more is not exact either, but it is partial
	{
		Geometry::Bone extra[6] = { MakeNamedBone(0, "root"), MakeNamedBone(1, "arm"), MakeNamedBone(2, "hand"), MakeNamedBone(3, "tail"), MakeNamedBone(4, "spare"), MakeNamedBone(5, "wing") };
		ArrayInternal<Geometry::Bone> bones{ extra, 6 };
		RigCompatibility c = portfolio.Compare(bones);
		VALIDATE(!c.isExact && c.sharedBones == 5 && c.targetBones == 6);
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(bones, RigMatch::Exact); }));
		portfolio.ThrowIfIncompatible(bones, RigMatch::Partial);
	}

	// A skeleton with a bone that differs only by case shares one name less
	{
		SampleSkeleton shouting("Arm");
		RigCompatibility c = portfolio.Compare(shouting.Bones());
		VALIDATE(!c.isExact && c.sharedBones == 4);
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(shouting.Bones(), RigMatch::Exact); }));
		portfolio.ThrowIfIncompatible(shouting.Bones(), RigMatch::Partial);
	}

	// A skeleton with nothing in common fits neither way, and nor does an empty one
	{
		Geometry::Bone strangers[2] = { MakeNamedBone(0, "wheel"), MakeNamedBone(1, "axle") };
		ArrayInternal<Geometry::Bone> bones{ strangers, 2 };
		RigCompatibility c = portfolio.Compare(bones);
		VALIDATE(!c.isExact && c.sharedBones == 0);
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(bones, RigMatch::Exact); }));
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(bones, RigMatch::Partial); }));
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(ArrayInternal<Geometry::Bone>{ strangers, 0 }, RigMatch::Partial); }));
	}

	// A bad match rule is an error rather than a pass
	{
		SampleSkeleton same;
		VALIDATE(Throws([&]() { portfolio.ThrowIfIncompatible(same.Bones(), (RigMatch) 77); }));
	}
}

void TestPortfolioLibrary()
{
	AutoFree<IAnimationPortfolioLibrarySupervisor> library = CreateAnimationPortfolioLibrary();
	SampleSkeleton skeleton;

	VALIDATE(library->Count() == 0);
	VALIDATE(library->Find("dancer") == nullptr);

	auto& dancer = library->Create("dancer", skeleton.Bones());
	auto& walker = library->Create("walker", skeleton.Bones());
	VALIDATE(library->Count() == 2);
	VALIDATE(&dancer != &walker);
	VALIDATE(library->Find("dancer") == &dancer);
	VALIDATE(library->Find("walker") == &walker);
	VALIDATE(library->Find("Dancer") == nullptr);
	VALIDATE(&library->Get(0) == &dancer);
	VALIDATE(&library->Get(1) == &walker);

	// Duplicate and blank names
	VALIDATE(Throws([&]() { (void) library->Create("dancer", skeleton.Bones()); }));
	VALIDATE(Throws([&]() { (void) library->Create("", skeleton.Bones()); }));
	VALIDATE(Throws([&]() { (void) library->Create(nullptr, skeleton.Bones()); }));
	VALIDATE(Throws([&]() { (void) library->Find(""); }));
	VALIDATE(Throws([&]() { (void) library->Get(2); }));
	VALIDATE(Throws([&]() { (void) library->Get(-1); }));
	VALIDATE(library->Count() == 2);

	// A bad rig does not leave a portfolio behind
	Geometry::Bone twins[2] = { MakeNamedBone(0, "a"), MakeNamedBone(1, "a") };
	VALIDATE(Throws([&]() { (void) library->Create("twins", ArrayInternal<Geometry::Bone>{ twins, 2 }); }));
	VALIDATE(Throws([&]() { (void) library->Create("empty", ArrayInternal<Geometry::Bone>{ twins, 0 }); }));
	VALIDATE(library->Find("twins") == nullptr);
	VALIDATE(library->Find("empty") == nullptr);
	VALIDATE(library->Count() == 2);

	// The portfolio does not depend on the bones that created it, which are copied
	{
		Geometry::Bone temp[2] = { MakeNamedBone(0, "x"), MakeNamedBone(1, "y") };
		auto& p = library->Create("temp", ArrayInternal<Geometry::Bone>{ temp, 2 });
		temp[0].boneName = "z";
		VALIDATE(p.Compare(ArrayInternal<Geometry::Bone>{ temp, 2 }).sharedBones == 1);
	}
}

// The portfolio of MarySue: made for her body, the dance is added by short name, and her face can use it as a partial rig
void TestPortfolioOnDoll(const IDollModel& doll, const IDollAnimation& dance)
{
	const Geometry::ISubModel* body = nullptr;
	const Geometry::ISubModel* face = nullptr;

	for (int32 i = 0; i < doll.SubModelCount(); i++)
	{
		const Geometry::ISubModel& subModel = doll.GetSubModel(i);
		if (Eq(subModel.Name(), "Body")) body = &subModel;
		if (Eq(subModel.Name(), "Face")) face = &subModel;
	}

	VALIDATE(body != nullptr && face != nullptr);

	AutoFree<IAnimationPortfolioLibrarySupervisor> library = CreateAnimationPortfolioLibrary();
	auto& dancer = library->Create("dancer", body->GetBoneArray());
	VALIDATE(dancer.Rig().boneCount == (int32) body->GetBoneArray().nElements);
	VALIDATE(!(dancer.Rig() == ComputeRigSignature(face->GetBoneArray())));

	dancer.Add("disco", dance);
	VALIDATE(dancer.Find("disco") == &dance);
	VALIDATE(&dancer.Get("disco") == &dance);
	VALIDATE(dancer.Find("waltz") == nullptr);

	// Body: exact
	RigCompatibility onBody = dancer.Compare(body->GetBoneArray());
	VALIDATE(onBody.isExact && onBody.sharedBones == 342);
	dancer.ThrowIfIncompatible(body->GetBoneArray(), RigMatch::Exact);

	// Face: shares 32 of its 875 bones with the 342 of the body, so it needs the partial rule
	RigCompatibility onFace = dancer.Compare(face->GetBoneArray());
	VALIDATE(!onFace.isExact);
	VALIDATE(onFace.sharedBones == 32);
	VALIDATE(onFace.portfolioBones == 342 && onFace.targetBones == 875);
	VALIDATE(Throws([&]() { dancer.ThrowIfIncompatible(face->GetBoneArray(), RigMatch::Exact); }));
	dancer.ThrowIfIncompatible(face->GetBoneArray(), RigMatch::Partial);

	// The other way round: a portfolio for the face rig will not take the dance, which animates body bones that the face does not have
	auto& talker = library->Create("talker", face->GetBoneArray());
	VALIDATE(Throws([&]() { talker.Add("disco", dance); }));
	VALIDATE(talker.Count() == 0);

	// The animation found by short name drives each sub model as the animation itself does
	AutoFree<Skinning::IAnimationBinding> viaPortfolio = Skinning::CreateAnimationBinding(dancer.Get("disco"), face->GetBoneArray());
	VALIDATE(viaPortfolio->MatchedBoneCount() == 32);

	printf("Portfolio 'dancer' of %d bones: body is an exact match, face shares %d bones\n", dancer.Rig().boneCount, onFace.sharedBones);
}

void TestPortfolios(const IDollModel& doll, const IDollAnimation& dance)
{
	TestRigSignature();
	TestPortfolioOnSampleRig();
	TestPortfolioLibrary();
	TestPortfolioOnDoll(doll, dance);
}

void TestCrossfadeOnDoll(const IDollModel& doll, const IDollAnimation& anim);
void TestSlotsOnDoll(const IDollModel& doll, const IDollAnimation& dance);

void TestPlayback(const IDollModel& doll)
{
	TestFrameSelection();
	TestPoseLocalTransform();
	TestAnimationSampling();
	TestAnimationShortestPath();

	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	cstr pingPath = "!models/animation/DiscoDance.anim.s";
	TestAnimationImport(doll, *loader, pingPath);

	IDollAnimation* dance = loader->Find(pingPath);
	VALIDATE(dance != nullptr);
	TestPlaybackOnDoll(doll, *dance);
	TestFaceFollowsBody(doll, *dance);
	TestHairFollowsBody(doll, *dance);
	TestPortfolios(doll, *dance);
	TestCrossfadeOnDoll(doll, *dance);
	TestSlotsOnDoll(doll, *dance);
}

// ---- Crossfading between animations ----

// The skeleton of SampleSkeleton: root, arm, hand, tail, spare.
// Animation A is SampleAnimationText: 3 keys at 2 fps (0.5 s apart), the arm rises along Y to 2 metres above its bind position, and the tail is held 1 metre below its bind position.
// Animation B holds the arm 4 metres above its bind position, a single key, and has no tail channel, so in B the tail is at its bind position.
HString SlideAnimationText()
{
	HString arm = Cat("(Bone arm", AnimFrame(0, 1, 0, 4), ")");
	HString root = AnimBone("root", 0);
	return AnimFile("1.0.0.0", "metres", "Slide", "1.0", "", Cat("(Bones 2 ", root, arm, ")"));
}

// The hand held at an angle about Z, in degrees as the half angle sine and cosine
HString HandAnimationText(cstr name, cstr rotation)
{
	HString hand = Cat("(Bone hand", AnimFrame(0, 1, 0, 0, rotation), ")");
	return AnimFile("1.0.0.0", "metres", name, "1.0", "", Cat("(Bones 1 ", hand, ")"));
}

bool PalettesMatch(const std::vector<Matrix4x4>& a, const std::vector<Matrix4x4>& b, float tolerance)
{
	if (a.size() != b.size()) return false;

	for (size_t i = 0; i < a.size(); i++)
	{
		for (Vec3 p : { Vec3{ 1,2,3 }, Vec3{ 3,1,0 }, Vec3{ -2,0.5f,4 } })
		{
			if (!NearlyEqual3(Apply(a[i], p), Apply(b[i], p), tolerance)) return false;
		}
	}

	return true;
}

// Where the point that is at (x,0,0) in the bind pose is, after the pose of the bone
Vec3 BoneAt(SampleSkeleton& skeleton, int32 bone, Vec3 bindPoint)
{
	return Apply(skeleton.Palette()[bone], bindPoint);
}

void TestCrossfadeWeights()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString textA = SampleAnimationText();
	HString textB = SlideAnimationText();
	auto& a = loader->LoadFromSExprString(textA.to_fstring(), "A", [](const IDollAnimation&) {});
	auto& b = loader->LoadFromSExprString(textB.to_fstring(), "B", [](const IDollAnimation&) {});

	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(skeleton.Bones());
	VALIDATE(!mixer->IsPlaying());
	VALIDATE(!mixer->IsBlending());
	VALIDATE(mixer->BlendWeight() == 1.0f);
	VALIDATE(mixer->CurrentAnimation() == nullptr);
	VALIDATE(mixer->Time() == 0.0f);
	VALIDATE(!mixer->Advance(0.1f)); // there is nothing to move

	// Four channels of A match the skeleton, as for a binding
	VALIDATE(mixer->Play(a, true, 1.0f, 0.0f) == 4);
	VALIDATE(mixer->IsPlaying());
	VALIDATE(!mixer->IsBlending()); // a zero blend is an immediate change
	VALIDATE(mixer->CurrentAnimation() == &a);

	// The weight ramps from 0 to 1 over a second and is eased
	VALIDATE(mixer->Play(b, true, 1.0f, 1.0f) == 2);
	VALIDATE(mixer->IsBlending());
	VALIDATE(mixer->CurrentAnimation() == &b);
	VALIDATE(mixer->BlendWeight() == 0.0f);

	float expected[] = { 0.15625f, 0.5f, 0.84375f };
	for (float e : expected)
	{
		VALIDATE(mixer->Advance(0.25f));
		VALIDATE(mixer->IsBlending());
		VALIDATE(NearlyEqual(mixer->BlendWeight(), e, 1.0e-5f));
	}

	VALIDATE(mixer->Advance(0.25f));
	VALIDATE(!mixer->IsBlending());
	VALIDATE(mixer->BlendWeight() == 1.0f);

	// Time past the end of the blend, however large, is the end of the blend
	VALIDATE(mixer->Play(a, true, 1.0f, 0.5f) == 4);
	VALIDATE(mixer->Advance(1000.0f));
	VALIDATE(!mixer->IsBlending());
	VALIDATE(mixer->BlendWeight() == 1.0f);

	// Non positive and non finite times are ignored
	VALIDATE(mixer->Play(b, true, 1.0f, 0.5f) == 2);
	VALIDATE(!mixer->Advance(0.0f));
	VALIDATE(!mixer->Advance(-1.0f));
	VALIDATE(!mixer->Advance(std::numeric_limits<float>::quiet_NaN()));
	VALIDATE(!mixer->Advance(std::numeric_limits<float>::infinity()));
	VALIDATE(mixer->BlendWeight() == 0.0f);
}

void TestCrossfadePose()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString textA = SampleAnimationText();
	HString textB = SlideAnimationText();
	auto& a = loader->LoadFromSExprString(textA.to_fstring(), "A", [](const IDollAnimation&) {});
	auto& b = loader->LoadFromSExprString(textB.to_fstring(), "B", [](const IDollAnimation&) {});
	AutoFree<IAnimationBinding> bindingA = CreateAnimationBinding(a, skeleton.Bones());
	AutoFree<IAnimationBinding> bindingB = CreateAnimationBinding(b, skeleton.Bones());
	auto& pose = *skeleton.pose;

	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(skeleton.Bones());

	// Without a blend the mixer poses exactly as SampleAnimation does
	VALIDATE(mixer->Play(a, false, 1.0f, 0.0f) == 4);
	for (float t : { 0.0f, 0.25f, 0.5f, 0.9f, 1.0f, 3.0f })
	{
		mixer->SetTime(t);
		mixer->Sample(pose);
		auto fromMixer = skeleton.Palette();
		SampleAnimation(*bindingA, t, false, pose);
		VALIDATE(PalettesMatch(fromMixer, skeleton.Palette(), 1.0e-5f));
	}

	// Speed. Half speed takes two seconds to get a second in
	VALIDATE(mixer->Play(a, false, 0.5f, 0.0f) == 4);
	VALIDATE(mixer->Advance(1.0f));
	VALIDATE(NearlyEqual(mixer->Time(), 0.5f, 1.0e-6f));

	// Cross fade from A to B over a second, with A at 0.5 s: the arm is 1 metre above bind and the tail is 1 metre below it
	VALIDATE(mixer->Play(a, false, 1.0f, 0.0f) == 4);
	mixer->SetTime(0.5f);
	VALIDATE(mixer->Play(b, false, 1.0f, 1.0f) == 2);

	// Weight 0: it is A at 0.5 s
	mixer->Sample(pose);
	SampleAnimation(*bindingA, 0.5f, false, pose);
	auto atStart = skeleton.Palette();
	mixer->Sample(pose);
	VALIDATE(PalettesMatch(skeleton.Palette(), atStart, 1.0e-5f));

	// Half a second on, the weight is 0.5, and A is still running, at its own clock, which is now 1.0 s: the arm is 2 metres up, and in B it is 4 metres up, at a constant 4
	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(pose);
	VALIDATE(NearlyEqual3(BoneAt(skeleton, 1, Vec3{ 1,0,0 }), Vec3{ 1, 1.0f, 2.0f }, 1.0e-4f)); // Y: 2 to 0, Z: 0 to 4
	VALIDATE(NearlyEqual3(BoneAt(skeleton, 3, Vec3{ 0,-1,0 }), Vec3{ 0, -1.5f, 0 }, 1.0e-4f)); // the tail goes from 1 metre below the bind pose toward the bind pose, which B has
	VALIDATE(IsNearlyIdentity(skeleton.Palette()[4], 1.0e-5f)); // the spare bone has no channel in either animation
	VALIDATE(IsNearlyIdentity(skeleton.Palette()[0], 1.0e-5f));

	// The end of the blend is B
	VALIDATE(mixer->Advance(0.5f));
	VALIDATE(!mixer->IsBlending());
	mixer->Sample(pose);
	auto end = skeleton.Palette();
	SampleAnimation(*bindingB, 0.0f, false, pose);
	VALIDATE(PalettesMatch(end, skeleton.Palette(), 1.0e-5f));
	VALIDATE(IsNearlyIdentity(end[3], 1.0e-5f));

	// Once the blend is over the outgoing animation is gone, so more time moves only B, which is constant
	(void) mixer->Advance(0.5f); // the clock of B may move, but B is a single key
	mixer->Sample(pose);
	VALIDATE(PalettesMatch(end, skeleton.Palette(), 1.0e-5f));

	// A blend into an animation that does not animate a bone whose old animation did, goes to the bind pose in steps
	VALIDATE(mixer->Play(a, false, 1.0f, 0.0f) == 4);
	mixer->SetTime(0.5f);
	VALIDATE(mixer->Play(b, false, 1.0f, 0.4f) == 2);
	float lastDistance = 100.0f;
	for (int i = 0; i < 4; i++)
	{
		VALIDATE(mixer->Advance(0.1f));
		mixer->Sample(pose);
		float distance = fabsf(BoneAt(skeleton, 3, Vec3{ 0,-1,0 }).y - (-1.0f)); // distance of the tail from its bind position
		VALIDATE(distance <= lastDistance + 1.0e-6f);
		lastDistance = distance;
	}
	VALIDATE(NearlyEqual(lastDistance, 0.0f, 1.0e-5f));
}

void TestCrossfadeRotation()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();

	// 170 degrees and -170 degrees about Z. The shortest way from one to the other is through 180 degrees, 20 degrees. Blending the components straight would go through 0 degrees
	HString textP = HandAnimationText("Plus170", "0 0 0.9961947 0.0871557");
	HString textM = HandAnimationText("Minus170", "0 0 -0.9961947 0.0871557");
	auto& plus = loader->LoadFromSExprString(textP.to_fstring(), "plus", [](const IDollAnimation&) {});
	auto& minus = loader->LoadFromSExprString(textM.to_fstring(), "minus", [](const IDollAnimation&) {});

	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(skeleton.Bones());
	VALIDATE(mixer->Play(plus, true, 1.0f, 0.0f) == 1);
	VALIDATE(mixer->Play(minus, true, 1.0f, 1.0f) == 1);
	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(*skeleton.pose);

	// 180 degrees about the hand origin (2,0,0) puts the point (3,0,0) at (1,0,0)
	VALIDATE(NearlyEqual3(BoneAt(skeleton, 2, Vec3{ 3,0,0 }), Vec3{ 1,0,0 }, 1.0e-3f));

	// The hand, as seen from the quaternion, is still a rotation: a unit length vector stays unit length
	Vec3 p = BoneAt(skeleton, 2, Vec3{ 3,0,0 });
	VALIDATE(NearlyEqual(sqrtf((p.x - 2) * (p.x - 2) + p.y * p.y + p.z * p.z), 1.0f, 1.0e-3f));
}

void TestCrossfadeStop()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString textA = SampleAnimationText();
	auto& a = loader->LoadFromSExprString(textA.to_fstring(), "A", [](const IDollAnimation&) {});
	auto& pose = *skeleton.pose;
	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(skeleton.Bones());

	// Stopping with no blend is the bind pose at once
	VALIDATE(mixer->Play(a, true, 1.0f, 0.0f) == 4);
	mixer->SetTime(0.5f);
	mixer->Sample(pose);
	VALIDATE(!IsNearlyIdentity(skeleton.Palette()[1], 1.0e-3f));
	mixer->Stop(0.0f);
	VALIDATE(!mixer->IsPlaying());
	VALIDATE(!mixer->IsBlending());
	VALIDATE(mixer->CurrentAnimation() == nullptr);
	mixer->Sample(pose);
	for (auto& m : skeleton.Palette()) VALIDATE(IsNearlyIdentity(m, 1.0e-5f));

	// Stopping with a blend fades from the pose on show to the bind pose, with the old animation still running while it fades.
	VALIDATE(mixer->Play(a, false, 1.0f, 0.0f) == 4);
	mixer->SetTime(0.5f);
	mixer->Stop(1.0f);
	VALIDATE(!mixer->IsPlaying());
	VALIDATE(mixer->IsBlending());
	VALIDATE(mixer->BlendWeight() == 0.0f);

	mixer->Sample(pose);
	VALIDATE(NearlyEqual3(BoneAt(skeleton, 1, Vec3{ 1,0,0 }), Vec3{ 1, 1.0f, 0 }, 1.0e-4f)); // as it was, at 0.5 s

	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(pose);
	VALIDATE(NearlyEqual3(BoneAt(skeleton, 1, Vec3{ 1,0,0 }), Vec3{ 1, 1.0f, 0 }, 1.0e-4f)); // A moved to 1.0 s, where the arm is 2 up, and half way to bind is 1 up

	VALIDATE(mixer->Advance(0.5f));
	VALIDATE(!mixer->IsBlending());
	mixer->Sample(pose);
	for (auto& m : skeleton.Palette()) VALIDATE(IsNearlyIdentity(m, 1.0e-5f));
	VALIDATE(!mixer->Advance(0.5f)); // idle

	// Stopping when nothing is playing is not an error and does not start a blend
	mixer->Stop(1.0f);
	VALIDATE(!mixer->IsBlending());
	mixer->Stop(0.0f);

	// Playing from the bind pose with a blend fades in
	VALIDATE(mixer->Play(a, false, 1.0f, 1.0f) == 4);
	VALIDATE(mixer->IsBlending());
	mixer->SetTime(1.0f);
	VALIDATE(mixer->Advance(0.5f)); // normalized time stays in range, the clock is 1.0 s, which is the last key at 2 fps, held
	mixer->Sample(pose);
	VALIDATE(NearlyEqual3(BoneAt(skeleton, 1, Vec3{ 1,0,0 }), Vec3{ 1, 1.0f, 0 }, 1.0e-4f)); // half of 2 metres
}

void TestCrossfadeInterruption()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString textA = SampleAnimationText();
	HString textB = SlideAnimationText();
	HString textW = WaveAnimationText("Wave");
	auto& a = loader->LoadFromSExprString(textA.to_fstring(), "A", [](const IDollAnimation&) {});
	auto& b = loader->LoadFromSExprString(textB.to_fstring(), "B", [](const IDollAnimation&) {});
	auto& w = loader->LoadFromSExprString(textW.to_fstring(), "W", [](const IDollAnimation&) {});
	auto& pose = *skeleton.pose;
	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(skeleton.Bones());

	VALIDATE(mixer->Play(a, true, 1.0f, 0.0f) == 4);
	VALIDATE(mixer->Advance(0.3f));
	VALIDATE(mixer->Play(b, true, 1.0f, 1.0f) == 2);
	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(pose);
	auto onShow = skeleton.Palette();

	// A third animation is started during the blend. The pose on show does not jump, and it then moves to the new animation
	VALIDATE(mixer->Play(w, true, 1.0f, 0.5f) == 4);
	VALIDATE(mixer->IsBlending());
	VALIDATE(mixer->BlendWeight() == 0.0f);
	mixer->Sample(pose);
	VALIDATE(PalettesMatch(skeleton.Palette(), onShow, 1.0e-4f));

	// Continuity across steps: no bone point moves more than a modest distance in a 50 ms step
	std::vector<Matrix4x4> previous = onShow;
	for (int i = 0; i < 10; i++)
	{
		VALIDATE(mixer->Advance(0.05f));
		mixer->Sample(pose);
		auto now = skeleton.Palette();
		for (size_t k = 0; k < now.size(); k++)
		{
			Vec3 d = Subtract3(Apply(now[k], Vec3{ 3,1,0 }), Apply(previous[k], Vec3{ 3,1,0 }));
			VALIDATE(Dot3(d, d) < 1.0f);
		}
		previous = now;
	}

	VALIDATE(!mixer->IsBlending());
	mixer->Sample(pose);
	auto settled = skeleton.Palette();
	AutoFree<IAnimationBinding> bindingW = CreateAnimationBinding(w, skeleton.Bones());
	SampleAnimation(*bindingW, mixer->Time(), true, pose);
	VALIDATE(PalettesMatch(settled, skeleton.Palette(), 1.0e-5f));

	// An immediate play during a blend drops the blend
	VALIDATE(mixer->Play(a, true, 1.0f, 0.5f) == 4);
	VALIDATE(mixer->Play(b, true, 1.0f, 0.0f) == 2);
	VALIDATE(!mixer->IsBlending());
	VALIDATE(mixer->CurrentAnimation() == &b);
}

void TestCrossfadeErrors()
{
	using namespace Skinning;

	SampleSkeleton skeleton;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString textA = SampleAnimationText();
	HString textG = AnimFile("1.0.0.0", "metres", "Ghost", "1.0", "", Cat("(Bones 1 ", AnimBone("ghost", 3), ")"));
	auto& a = loader->LoadFromSExprString(textA.to_fstring(), "A", [](const IDollAnimation&) {});
	auto& ghost = loader->LoadFromSExprString(textG.to_fstring(), "G", [](const IDollAnimation&) {});
	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(skeleton.Bones());

	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();

	VALIDATE(mixer->Play(a, true, 2.0f, 0.0f) == 4);
	mixer->SetTime(0.2f);

	// Failures leave the playback as it was
	VALIDATE(Throws([&]() { (void) mixer->Play(ghost, true, 1.0f, 0.0f); })); // no channel matches
	VALIDATE(Throws([&]() { (void) mixer->Play(a, true, nan, 0.0f); }));
	VALIDATE(Throws([&]() { (void) mixer->Play(a, true, inf, 0.0f); }));
	VALIDATE(Throws([&]() { (void) mixer->Play(a, true, 1.0f, nan); }));
	VALIDATE(Throws([&]() { (void) mixer->Play(a, true, 1.0f, inf); }));
	VALIDATE(Throws([&]() { (void) mixer->Play(a, true, 1.0f, -0.1f); }));
	VALIDATE(Throws([&]() { mixer->Stop(nan); }));
	VALIDATE(Throws([&]() { mixer->Stop(-1.0f); }));
	VALIDATE(mixer->IsPlaying());
	VALIDATE(!mixer->IsBlending());
	VALIDATE(mixer->CurrentAnimation() == &a);
	VALIDATE(NearlyEqual(mixer->Time(), 0.2f, 1.0e-6f));
	VALIDATE(mixer->Advance(0.1f));
	VALIDATE(NearlyEqual(mixer->Time(), 0.4f, 1.0e-5f)); // the speed is still 2

	// A wrong sized pose is refused
	Geometry::Bone twoBones[2] = { MakeBone(0, -1, "root", Vec3{ 0,0,0 }), MakeBone(1, 0, "arm", Vec3{ 1,0,0 }) };
	AutoFree<ISkeletonPose> shortPose = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ twoBones, 2 });
	VALIDATE(Throws([&]() { mixer->Sample(*shortPose); }));

	// A clock can only be set while playing
	mixer->Stop(0.0f);
	VALIDATE(Throws([&]() { mixer->SetTime(1.0f); }));

	// Speed zero holds the pose and the clock, and the mixer says nothing needs to be sampled
	VALIDATE(mixer->Play(a, true, 0.0f, 0.0f) == 4);
	VALIDATE(!mixer->Advance(1.0f));
	VALIDATE(mixer->Time() == 0.0f);

	// An empty skeleton cannot be mixed
	VALIDATE(Throws([&]() { AutoFree<IAnimationMixer> empty = CreateAnimationMixer(ArrayInternal<Geometry::Bone>{ nullptr, 0 }); }));
}

// The disco dance on the body of the doll, crossfaded into itself a quarter of the way into the dance: the pose is continuous and finite throughout, and ends as the dance at its own clock
void TestCrossfadeOnDoll(const IDollModel& doll, const IDollAnimation& anim)
{
	using namespace Skinning;

	auto bones = doll.GetSubModel(0).GetBoneArray();
	AutoFree<IAnimationBinding> binding = CreateAnimationBinding(anim, bones);
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);
	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(bones);

	VALIDATE(mixer->Play(anim, true, 1.0f, 0.0f) == binding->MatchedBoneCount());
	VALIDATE(mixer->Advance(3.0f));
	VALIDATE(mixer->Play(anim, true, 1.0f, 0.25f) == binding->MatchedBoneCount());

	std::vector<int32> all;
	for (int32 i = 0; i < pose->BoneCount(); i++) all.push_back(i);
	std::vector<Matrix4x4> palette(all.size());
	std::vector<Vec3> previous(all.size());

	mixer->Sample(*pose);
	pose->ComputePalette(ArrayInternal<int32>{ all.data(), all.size() }, palette.data());
	std::vector<Matrix4x4> startPalette = palette;

	// At weight 0 it is the dance at 3 seconds
	SampleAnimation(*binding, 3.0f, true, *pose);
	std::vector<Matrix4x4> direct(all.size());
	pose->ComputePalette(ArrayInternal<int32>{ all.data(), all.size() }, direct.data());
	VALIDATE(PalettesMatch(startPalette, direct, 1.0e-3f));

	for (size_t i = 0; i < all.size(); i++) previous[i] = Apply(palette[i], pose->BindOrigin((int32) i));

	for (int step = 0; step < 15; step++)
	{
		VALIDATE(mixer->Advance(1.0f / 60.0f));
		mixer->Sample(*pose);
		pose->ComputePalette(ArrayInternal<int32>{ all.data(), all.size() }, palette.data());

		for (size_t i = 0; i < all.size(); i++)
		{
			Vec3 o = Apply(palette[i], pose->BindOrigin((int32)i));
			VALIDATE(isfinite(o.x) && isfinite(o.y) && isfinite(o.z));
			Vec3 d = Subtract3(o, previous[i]);
			VALIDATE(Dot3(d, d) < 0.25f); // no bone origin moves more than half a metre in a sixtieth of a second
			previous[i] = o;
		}
	}

	VALIDATE(!mixer->IsBlending());
	mixer->Sample(*pose);
	pose->ComputePalette(ArrayInternal<int32>{ all.data(), all.size() }, palette.data());
	SampleAnimation(*binding, mixer->Time(), true, *pose);
	pose->ComputePalette(ArrayInternal<int32>{ all.data(), all.size() }, direct.data());
	VALIDATE(PalettesMatch(palette, direct, 1.0e-3f));
}

void TestCrossfade()
{
	TestCrossfadeWeights();
	TestCrossfadePose();
	TestCrossfadeRotation();
	TestCrossfadeStop();
	TestCrossfadeInterruption();
	TestCrossfadeErrors();
}

// ---- Binary cache of .doll.s and .anim.s ----
// These tests write into a folder in the working directory, using an installation whose content folder is that folder, so they never touch the real content.

namespace CacheTests
{
	const char* const CONTENT_FOLDER = "dolls.cache.test.content";

	const uint32 DOLL_MAGIC = 0x424C4452;
	const uint32 ANIM_MAGIC = 0x4D4E4152;
	const uint32 BYTE_ORDER_MARK = 0x01020304;
	const uint32 FORMAT_VERSION = 1;
	const size_t HEADER_SIZE = 40;

	// A second source of truth for the layout guard in the header: the sizes of the public structs the binary is derived from
	uint32 LayoutGuard()
	{
		return ((uint32)sizeof(Geometry::Vertex) << 16) | ((uint32)sizeof(Geometry::Bone) << 8) | (uint32)sizeof(Animation::Frame);
	}

	// Builds files byte by byte, independently of the code under test
	struct Bytes
	{
		std::vector<uint8> v;

		void Raw(const void* p, size_t n) { const uint8* b = (const uint8*)p; v.insert(v.end(), b, b + n); }
		void U8(uint8 x) { v.push_back(x); }
		void U16(uint16 x) { Raw(&x, 2); }
		void U32(uint32 x) { Raw(&x, 4); }
		void I32(int32 x) { Raw(&x, 4); }
		void U64(uint64 x) { Raw(&x, 8); }
		void F32(float x) { Raw(&x, 4); }
		void F32s(std::initializer_list<float> xs) { for (float x : xs) F32(x); }
		void Name(cstr s) { U16((uint16)strlen(s)); Raw(s, strlen(s)); }
	};

	Bytes MakeFile(uint32 magic, const IO::FileStamp& source, const Bytes& payload)
	{
		Bytes f;
		f.U32(magic);
		f.U32(BYTE_ORDER_MARK);
		f.U32(FORMAT_VERSION);
		f.U32(LayoutGuard());
		f.U64(source.length);
		f.U64(source.writeTime);
		f.U64(payload.v.size());
		f.Raw(payload.v.data(), payload.v.size());
		return f;
	}

	struct Sandbox
	{
		AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
		AutoFree<IO::IInstallationSupervisor> installation;
		AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(1_megabytes);

		Sandbox()
		{
			char sep[2] = { IO::GetFileSeparator(), 0 };
			char path[260];

			WideFilePath dir;
			Assign(dir, CONTENT_FOLDER);
			IO::CreateDirectoryFolder(dir);

			SafeFormat(path, sizeof path, "%s%smodels", CONTENT_FOLDER, sep);
			Assign(dir, path);
			IO::CreateDirectoryFolder(dir);

			SafeFormat(path, sizeof path, "%s%smodels%sanimation", CONTENT_FOLDER, sep, sep);
			Assign(dir, path);
			IO::CreateDirectoryFolder(dir);

			SafeFormat(path, sizeof path, "%s%s", CONTENT_FOLDER, sep);
			WideFilePath content;
			Assign(content, path);
			installation = IO::CreateInstallationDirect(content, *ios);
		}

		WideFilePath SysPath(cstr pingPath)
		{
			WideFilePath p;
			installation->ConvertPingPathToSysPath(pingPath, p);
			return p;
		}

		// The sys path of the binary beside a source, ping path or sys path
		WideFilePath BinaryPathOf(cstr pingPath)
		{
			WideFilePath p = SysPath(pingPath);
			size_t len = wcslen(p.buf);
			p.buf[len - 1] = L'b';
			p.buf[len] = L'i';
			p.buf[len + 1] = L'n';
			p.buf[len + 2] = 0;
			return p;
		}

		void Write(crwstr path, const void* data, size_t n)
		{
			IO::SaveBinaryFile(path, (const uint8*)data, n);
		}

		void WriteText(cstr pingPath, const HString& text)
		{
			Write(SysPath(pingPath), text.c_str(), text.length());
		}

		void WriteBytes(crwstr path, const Bytes& b)
		{
			Write(path, b.v.data(), b.v.size());
		}

		// Copies a file of the real content into the sandbox
		void CopyFromRealContent(cstr realPingPath, cstr pingPath)
		{
			AutoFree<IO::IOSSupervisor> realOS = IO::GetIOS();
			AutoFree<IO::IInstallationSupervisor> real = IO::CreateInstallation(L"content.indicator.txt", *realOS);
			AutoFree<IExpandingBuffer> data = CreateExpandingBuffer(32_megabytes);
			real->LoadResource(realPingPath, *data, 256_megabytes);
			Write(SysPath(pingPath), data->GetData(), data->Length());
		}

		std::vector<uint8> Read(crwstr path)
		{
			ios->LoadAbsolute(path, *buffer, 1024_megabytes);
			const uint8* data = (const uint8*)buffer->GetData();
			return std::vector<uint8>(data, data + buffer->Length());
		}

		IO::FileStamp Stamp(crwstr path)
		{
			IO::FileStamp stamp;
			if (!IO::TryGetFileStamp(path, stamp)) Throw(0, "Could not stamp %ls", path);
			return stamp;
		}

		void SetTime(crwstr path, uint64 t)
		{
			if (!IO::TrySetFileWriteTime(path, t)) Throw(0, "Could not set the time of %ls", path);
		}

		bool Exists(crwstr path)
		{
			IO::FileStamp stamp;
			return IO::TryGetFileStamp(path, stamp);
		}

		void Delete(crwstr path)
		{
			if (Exists(path)) VALIDATE(IO::TryDeleteFile(path));
		}
	};

	const uint64 ONE_SECOND = 10'000'000ull;

	void AppendTmp(WideFilePath& path)
	{
		size_t len = wcslen(path.buf);
		const wchar_t* ext = L".tmp";
		for (size_t i = 0; i < 5; i++) path.buf[len + i] = ext[i];
	}

	bool SameFloat(float a, float b) { return memcmp(&a, &b, sizeof(float)) == 0; }

	bool SameBytes(const void* a, const void* b, size_t n) { return memcmp(a, b, n) == 0; }

	// Exact comparison of everything the interfaces expose
	bool SameDoll(const IDollModel& a, const IDollModel& b)
	{
		if (!Eq(a.Name(), b.Name()) || a.SubModelCount() != b.SubModelCount()) return false;

		for (int32 m = 0; m < a.SubModelCount(); m++)
		{
			auto& x = a.GetSubModel(m);
			auto& y = b.GetSubModel(m);
			if (!Eq(x.Name(), y.Name())) return false;

			auto xb = x.GetBoneArray();
			auto yb = y.GetBoneArray();
			if (xb.nElements != yb.nElements) return false;

			for (size_t i = 0; i < xb.nElements; i++)
			{
				auto& p = xb.data[i];
				auto& q = yb.data[i];
				if (p.boneId != q.boneId || p.parentBoneId != q.parentBoneId || !Eq(p.boneName, q.boneName)) return false;
				if (!SameBytes(&p.transform.rotation.v, &q.transform.rotation.v, 16)) return false;
				if (!SameBytes(&p.transform.scale, &q.transform.scale, 12)) return false;
				if (!SameBytes(&p.transform.translation, &q.transform.translation, 12)) return false;
				if (x.GetBoneIndex(p.boneName) != (int32)i || y.GetBoneIndex(p.boneName) != (int32)i) return false;
			}

			if (x.GetLODCount() != y.GetLODCount()) return false;

			for (int32 l = 0; l < x.GetLODCount(); l++)
			{
				auto& lx = x.Lod(l);
				auto& ly = y.Lod(l);
				auto vx = lx.GetVertexArray();
				auto vy = ly.GetVertexArray();
				if (vx.nElements != vy.nElements) return false;

				for (size_t i = 0; i < vx.nElements; i++)
				{
					auto& p = vx.data[i];
					auto& q = vy.data[i];
					if (!SameBytes(&p.position, &q.position, 12) || !SameBytes(&p.uv, &q.uv, 8) || !SameBytes(&p.tangent, &q.tangent, 12)) return false;
					if (!SameBytes(&p.bitangent, &q.bitangent, 12) || !SameBytes(&p.normal, &q.normal, 12)) return false;
					if (p.colour.red != q.colour.red || p.colour.green != q.colour.green || p.colour.blue != q.colour.blue || p.colour.alpha != q.colour.alpha) return false;
					for (int k = 0; k < Geometry::Vertex::MAX_INFLUENCES; k++)
					{
						if (p.influences[k].boneId != q.influences[k].boneId || p.influences[k].weight != q.influences[k].weight) return false;
					}
				}

				if (lx.GetSectionCount() != ly.GetSectionCount()) return false;

				for (int32 sIndex = 0; sIndex < lx.GetSectionCount(); sIndex++)
				{
					auto& sx = lx.GetSection(sIndex);
					auto& sy = ly.GetSection(sIndex);
					if (sx.MaterialIndex() != sy.MaterialIndex()) return false;
					auto tx = sx.GetTriangleArray();
					auto ty = sy.GetTriangleArray();
					if (tx.nElements != ty.nElements) return false;
					if (tx.nElements > 0 && !SameBytes(tx.data, ty.data, tx.nElements * sizeof(Geometry::Triangle))) return false;
				}
			}
		}

		return true;
	}

	bool SameAnimation(const IDollAnimation& a, const IDollAnimation& b)
	{
		if (!Eq(a.Name(), b.Name()) || !Eq(a.SequenceName(), b.SequenceName())) return false;
		if (!SameFloat(a.Duration(), b.Duration()) || !SameFloat(a.FramesPerSecond(), b.FramesPerSecond())) return false;
		if (a.FrameCount() != b.FrameCount() || a.ChannelCount() != b.ChannelCount()) return false;

		for (int32 c = 0; c < a.ChannelCount(); c++)
		{
			auto& x = a.GetChannel(c);
			auto& y = b.GetChannel(c);
			if (!Eq(x.BoneName(), y.BoneName())) return false;
			if (b.FindChannel(x.BoneName()) != &y || a.FindChannel(x.BoneName()) != &x) return false;

			auto fx = x.GetFrameArray();
			auto fy = y.GetFrameArray();
			if (fx.nElements != fy.nElements) return false;

			for (size_t i = 0; i < fx.nElements; i++)
			{
				if (!SameBytes(&fx.data[i].position, &fy.data[i].position, 12)) return false;
				if (!SameBytes(&fx.data[i].rotation.v, &fy.data[i].rotation.v, 16)) return false;
				if (!SameBytes(&fx.data[i].scale, &fy.data[i].scale, 12)) return false;
			}
		}

		return true;
	}

	// What a binary that the loader accepted must satisfy, whatever the bytes were. These are the conditions that keep the consumers of the data inside their arrays
	bool DollIsSafe(const IDollModel& doll)
	{
		// Body and Face, and optionally Hair
		if (doll.SubModelCount() != 2 && doll.SubModelCount() != 3) return false;

		for (int32 m = 0; m < doll.SubModelCount(); m++)
		{
			auto& model = doll.GetSubModel(m);
			auto bones = model.GetBoneArray();
			if (bones.nElements < 1 || bones.nElements > 1024) return false;

			for (size_t i = 0; i < bones.nElements; i++)
			{
				if (bones.data[i].boneId != (int32)i) return false;
				if (bones.data[i].parentBoneId < -1 || bones.data[i].parentBoneId >= (int32)i) return false;
				if (bones.data[i].boneName == nullptr || *bones.data[i].boneName == 0) return false;
				if (model.GetBoneIndex(bones.data[i].boneName) != (int32)i) return false;
			}

			if (model.GetLODCount() < 1) return false;

			for (int32 l = 0; l < model.GetLODCount(); l++)
			{
				auto vertices = model.Lod(l).GetVertexArray();
				if (vertices.nElements < 1) return false;

				for (size_t i = 0; i < vertices.nElements; i++)
				{
					int64 sum = 0;
					for (int k = 0; k < Geometry::Vertex::MAX_INFLUENCES; k++)
					{
						auto& inf = vertices.data[i].influences[k];
						if (inf.weight < 0 || inf.weight > 100'000) return false;
						if (inf.boneId < 0 || inf.boneId >= (int32)bones.nElements) return false;
						sum += inf.weight;
					}
					if (sum == 0) return false;
				}

				if (model.Lod(l).GetSectionCount() < 1) return false;

				for (int32 sIndex = 0; sIndex < model.Lod(l).GetSectionCount(); sIndex++)
				{
					auto& section = model.Lod(l).GetSection(sIndex);
					if (section.MaterialIndex() < 0) return false;
					auto tris = section.GetTriangleArray();
					for (size_t t = 0; t < tris.nElements; t++)
					{
						auto& tri = tris.data[t];
						if (tri.A < 0 || tri.B < 0 || tri.C < 0 || (size_t)tri.A >= vertices.nElements || (size_t)tri.B >= vertices.nElements || (size_t)tri.C >= vertices.nElements) return false;
					}
				}
			}
		}

		return true;
	}

	bool AnimationIsSafe(const IDollAnimation& anim)
	{
		if (!(anim.Duration() > 0) || !isfinite(anim.Duration()) || !isfinite(anim.FramesPerSecond()) || anim.FramesPerSecond() < 0) return false;
		if (anim.FrameCount() < 1 || anim.FrameCount() > 65'536) return false;
		if (anim.FrameCount() > 1 && !(anim.FramesPerSecond() > 0)) return false;
		if (anim.ChannelCount() < 1 || anim.ChannelCount() > 1024) return false;

		for (int32 c = 0; c < anim.ChannelCount(); c++)
		{
			auto& channel = anim.GetChannel(c);
			if (channel.BoneName() == nullptr || *channel.BoneName() == 0) return false;
			if (anim.FindChannel(channel.BoneName()) != &channel) return false;
			size_t n = channel.GetFrameArray().nElements;
			if (n != 0 && n != 1 && n != (size_t)anim.FrameCount()) return false;
			for (size_t i = 0; i < n; i++)
			{
				const float* f = &channel.GetFrameArray().data[i].position.x;
				if (!isfinite(f[0]) || !isfinite(f[1]) || !isfinite(f[2])) return false;
			}
		}

		return true;
	}

	// ---- A tiny doll, as text and as the bytes that the binary of it must have ----

	// With withHair, the doll has a third sub model, the Hair, which is the same as the Body and the Face, so that its binary is TinyDollPayload with DollTweaks::hair
	HString TinyDollText(bool withHair = false)
	{
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		auto& sb = dsb->Builder();
		sb << "(Sexy.Doll (Version 1.0.0.0) (Units metres) (Space local)\n";
		const cstr names[3] = { "Body", "Face", "Hair" };
		for (int32 n = 0; n < (withHair ? 3 : 2); n++)
		{
			cstr name = names[n];
			sb << "(" << name << " (Bones 2\n"
				"(Bone 0 root child-of -1 (Transform (Scale 1 1 1)(Rotn 0 0 0 1)(Tran 0 0 0)))\n"
				"(Bone 1 tip child-of 0 (Transform (Scale 2 1 0.5)(Rotn 0.5 0.5 0.5 0.5)(Tran 0 0.5 -0.25))))\n"
				"(LODs 1 (LOD 0 (Vertices 3\n"
				"(Vertex 0 (Pos 0 0 0)(Tan 1 0 0)(BiT 0 1 0)(Nor 0 0 1)(RGBA 255 255 255 255)(UV 0 0)(Influences (1 100)))\n"
				"(Vertex 1 (Pos 1 0 0.25)(Tan 1 0 0)(BiT 0 1 0)(Nor 0 0 1)(RGBA 1 2 3 4)(UV 1 0)(Influences (0 50)(1 50)))\n"
				"(Vertex 2 (Pos 0 1 -0.5)(Tan 1 0 0)(BiT 0 1 0)(Nor 0 0 1)(RGBA 255 0 0 255)(UV 0.5 1)(Influences (1 100)(0 0)(0 0)(1 7)))\n"
				")\n"
				"(Sections 1 (Section 0 material 3 (Triangles 1 (0 1 2)))))))\n";
		}
		sb << ")";
		return HString((*sb).buffer);
	}

	// Things that can be wrong with a tiny doll binary. The defaults are a valid binary
	struct DollTweaks
	{
		uint32 subModels = 2;
		uint32 boneCount = 2;
		int32 parent1 = 0;
		cstr name0 = "root";
		cstr name1 = "tip";
		uint16 name1LengthField = 0; // 0 means as long as the name
		uint32 lodCount = 1;
		uint32 vertexCount = 3;
		uint32 influences2 = 4;  // the influence count of vertex 2
		int32 bone2 = 1;         // the first bone of vertex 2
		int32 weight2 = 100;
		uint32 sectionCount = 1;
		int32 material = 3;
		uint32 triangleCount = 1;
		int32 a = 0;
		int32 b = 1;
		int32 c = 2;
		float posX = 0;
		uint32 trailing = 0;
		bool cutPayload = false; // removes the last 4 bytes of the payload
		uint32 extraBones = 0;   // bones after the tip, each a child of the root. boneCount has to be set to agree
		bool emptyLod = false;   // a first LOD with no vertices and a section with no triangles. Set lodCount to 2
		bool noSections = false; // a LOD with vertices and no sections
		bool zeroWeights = false;
		bool hair = false;       // a third sub model, the Hair, the same as the Body and the Face. Set subModels to 3 to agree
	};

	void AddTinyDollSubModel(Bytes& p, const DollTweaks& t)
	{
		p.U32(t.boneCount);
		p.I32(-1);
		p.Name(t.name0);
		p.F32s({ 0, 0, 0, 1, 1, 1, 1, 0, 0, 0 });
		p.I32(t.parent1);
		p.U16(t.name1LengthField != 0 ? t.name1LengthField : (uint16)strlen(t.name1));
		p.Raw(t.name1, strlen(t.name1));
		p.F32s({ 0.5f, 0.5f, 0.5f, 0.5f, 2, 1, 0.5f, 0, 0.5f, -0.25f });

		for (uint32 i = 0; i < t.extraBones; i++)
		{
			char name[32];
			SafeFormat(name, sizeof name, "x%u", i);
			p.I32(0);
			p.Name(name);
			p.F32s({ 0, 0, 0, 1, 1, 1, 1, 0, 0, 0 });
		}

		p.U32(t.lodCount);
		if (t.lodCount == 0)
		{
			return;
		}

		if (t.emptyLod)
		{
			// The first LOD has no vertices and a section without triangles. A good LOD follows, so that the file is long enough for the count of LODs
			p.U32(0);
			p.U32(1);
			p.I32(t.material);
			p.U32(0);
		}

		p.U32(t.vertexCount);

		// Vertex 0
		p.F32s({ 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		p.U8(255); p.U8(255); p.U8(255); p.U8(255);
		p.U8(1); p.I32(1); p.I32(100);

		// Vertex 1
		p.F32s({ 1, 0, 0.25f, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		p.U8(1); p.U8(2); p.U8(3); p.U8(4);
		p.U8(2); p.I32(0); p.I32(50); p.I32(1); p.I32(50);

		// Vertex 2
		p.F32s({ t.posX, 1, -0.5f, 0.5f, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		p.U8(255); p.U8(0); p.U8(0); p.U8(255);
		p.U8((uint8)t.influences2);
		const int32 pairs[4][2] = { { t.bone2, t.weight2 }, { 0, 0 }, { 0, 0 }, { 1, t.zeroWeights ? 0 : 7 } };
		for (uint32 k = 0; k < t.influences2; k++)
		{
			if (k < 4) { p.I32(pairs[k][0]); p.I32(pairs[k][1]); }
			else { p.I32(1); p.I32(1); } // valid influences beyond the twelve that a vertex can hold
		}

		if (t.noSections)
		{
			p.U32(0);
			return;
		}

		p.U32(t.sectionCount);
		p.I32(t.material);
		p.U32(t.triangleCount);
		p.I32(t.a); p.I32(t.b); p.I32(t.c);
	}

	Bytes TinyDollPayload(const DollTweaks& t)
	{
		Bytes p;
		p.U32(t.subModels);
		AddTinyDollSubModel(p, t);
		AddTinyDollSubModel(p, t);
		if (t.hair) AddTinyDollSubModel(p, t);
		for (uint32 i = 0; i < t.trailing; i++) p.U8(0xAB);
		if (t.cutPayload) p.v.resize(p.v.size() - 4);
		return p;
	}

	// ---- A tiny animation ----

	HString TinyAnimText(cstr duration = "1.0")
	{
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		auto& sb = dsb->Builder();
		sb << "(Sexy.DollAnimation (Version 1.0.0.0)(Units metres)(Name Small)(Duration " << duration << ")\n"
			"(Bones 3 (Bone root)\n"
			"(Bone pelvis (Frame 0 (Pos 0 0 0)(Rot 0 0 0 1)(Scale 1 1 1))(Frame 1 (Pos 0.25 0 0)(Rot 0 0 0 1)(Scale 1 1 1))(Frame 2 (Pos 0.5 0 0)(Rot 0 0 0 1)(Scale 1 1 1)))\n"
			"(Bone spine_01 (Frame 0 (Pos 0 0.125 0)(Rot 0 0 1 0)(Scale 2 3 4))))\n"
			")";
		return HString((*sb).buffer);
	}

	struct AnimTweaks
	{
		cstr sequence = "Small";
		uint16 sequenceLengthField = 0;
		float duration = 1.0f;
		float fps = 2.0f;
		uint32 frames = 3;
		uint32 channels = 3;
		cstr name1 = "pelvis";
		uint32 keys1 = 3;        // the declared key count of the channel. At most three keys are written
		float posX = 0.5f;
		uint32 trailing = 0;
		uint32 extraChannels = 0; // channels without keys after the last. channels has to be set to agree
	};

	Bytes TinyAnimPayload(const AnimTweaks& t)
	{
		Bytes p;
		p.U16(t.sequenceLengthField != 0 ? t.sequenceLengthField : (uint16)strlen(t.sequence));
		p.Raw(t.sequence, strlen(t.sequence));
		p.F32(t.duration);
		p.F32(t.fps);
		p.U32(t.frames);
		p.U32(t.channels);

		p.Name("root");
		p.U32(0);

		p.Name(t.name1);
		p.U32(t.keys1);
		if (t.keys1 >= 1) p.F32s({ 0, 0, 0, 0, 0, 0, 1, 1, 1, 1 });
		if (t.keys1 >= 2) p.F32s({ 0.25f, 0, 0, 0, 0, 0, 1, 1, 1, 1 });
		if (t.keys1 >= 3) p.F32s({ t.posX, 0, 0, 0, 0, 0, 1, 1, 1, 1 });

		p.Name("spine_01");
		p.U32(1);
		p.F32s({ 0, 0.125f, 0, 0, 0, 1, 0, 2, 3, 4 });

		for (uint32 i = 0; i < t.extraChannels; i++)
		{
			char name[32];
			SafeFormat(name, sizeof name, "c%u", i);
			p.Name(name);
			p.U32(0);
		}

		for (uint32 i = 0; i < t.trailing; i++) p.U8(0xAB);
		return p;
	}

	// ---- Loading helpers ----

	IDollModel& LoadDollCached(IDollLoader& loader, Sandbox& sb, cstr pingPath, CacheOutcome& outcome, int* nOnLoad = nullptr)
	{
		return loader.LoadFromPingPath(pingPath, *sb.installation, 256_megabytes, [nOnLoad](const IDollModel&) { if (nOnLoad) (*nOnLoad)++; }, &outcome);
	}

	IDollAnimation& LoadAnimationCached(IDollAnimationLoader& loader, Sandbox& sb, cstr pingPath, CacheOutcome& outcome, int* nOnLoad = nullptr)
	{
		return loader.LoadFromPingPath(pingPath, *sb.installation, 256_megabytes, [nOnLoad](const IDollAnimation&) { if (nOnLoad) (*nOnLoad)++; }, &outcome);
	}

	// The reference: what the s-expression loader makes of the text
	struct DollReference
	{
		AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
		IDollModel* doll;
		DollReference(const HString& text, cstr name)
		{
			doll = &loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, name, [](const IDollModel&) {});
		}
	};

	struct AnimationReference
	{
		AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
		IDollAnimation* animation;
		AnimationReference(const HString& text, cstr name)
		{
			animation = &loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, name, [](const IDollAnimation&) {});
		}
	};

	// A fresh loader loads the doll at the ping path. Returns the outcome
	CacheOutcome FreshDollLoad(Sandbox& sb, cstr pingPath, const IDollModel* expected, bool* safe = nullptr)
	{
		AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
		CacheOutcome outcome;
		auto& doll = LoadDollCached(*loader, sb, pingPath, outcome);
		if (safe) *safe = DollIsSafe(doll);
		if (expected) VALIDATE(SameDoll(doll, *expected));
		return outcome;
	}

	CacheOutcome FreshAnimationLoad(Sandbox& sb, cstr pingPath, const IDollAnimation* expected, bool* safe = nullptr)
	{
		AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
		CacheOutcome outcome;
		auto& animation = LoadAnimationCached(*loader, sb, pingPath, outcome);
		if (safe) *safe = AnimationIsSafe(animation);
		if (expected) VALIDATE(SameAnimation(animation, *expected));
		return outcome;
	}

	// ---- The binary for the tiny assets is the documented format, byte for byte, and loads back the same ----

	void TestTinyDollCache(Sandbox& sb)
	{
		cstr ping = "!models/Tiny.doll.s";
		HString text = TinyDollText();
		sb.WriteText(ping, text);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		DollReference reference(text, ping);

		AutoFree<IDollLoaderSupervisor> loaderA = CreateDollLoader();
		CacheOutcome outcome;
		int nOnLoad = 0;
		auto& a = LoadDollCached(*loaderA, sb, ping, outcome, &nOnLoad);
		VALIDATE(outcome == CacheOutcome::BuiltBinary);
		VALIDATE(nOnLoad == 1);
		VALIDATE(a.Id().value == 1);
		VALIDATE(Eq(a.Name(), ping));
		VALIDATE(loaderA->Find(ping) == &a);
		VALIDATE(loaderA->Find(a.Id()) == &a);
		VALIDATE(SameDoll(a, *reference.doll));
		VALIDATE(sb.Exists(bin));

		// The same loader does not touch the files again
		auto& again = LoadDollCached(*loaderA, sb, ping, outcome, &nOnLoad);
		VALIDATE(outcome == CacheOutcome::AlreadyLoaded);
		VALIDATE(&again == &a);
		VALIDATE(nOnLoad == 1);

		// The binary is the documented layout
		IO::FileStamp sourceStamp = sb.Stamp(sb.SysPath(ping));
		Bytes expectedFile = MakeFile(DOLL_MAGIC, sourceStamp, TinyDollPayload(DollTweaks()));
		std::vector<uint8> actualFile = sb.Read(bin);
		VALIDATE(actualFile == expectedFile.v);

		// No temporary file is left behind
		WideFilePath tmp = bin;
		AppendTmp(tmp);
		VALIDATE(!sb.Exists(tmp));

		// A new loader gets the same doll without parsing
		AutoFree<IDollLoaderSupervisor> loaderB = CreateDollLoader();
		nOnLoad = 0;
		auto& b = LoadDollCached(*loaderB, sb, ping, outcome, &nOnLoad);
		VALIDATE(outcome == CacheOutcome::LoadedBinary);
		VALIDATE(nOnLoad == 1);
		VALIDATE(b.Id().value == 1);
		VALIDATE(Eq(b.Name(), ping));
		VALIDATE(loaderB->Find(ping) == &b);
		VALIDATE(SameDoll(b, *reference.doll));
		VALIDATE(DollIsSafe(b));

		// The cache is keyed by ping path, so a doll loaded from text under that name is found
		AutoFree<IDollLoaderSupervisor> loaderC = CreateDollLoader();
		auto& c = loaderC->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, ping, [](const IDollModel&) {});
		auto& d = LoadDollCached(*loaderC, sb, ping, outcome);
		VALIDATE(outcome == CacheOutcome::AlreadyLoaded && &c == &d);
	}

	void TestTinyAnimationCache(Sandbox& sb)
	{
		cstr ping = "!models/Small.anim.s";
		HString text = TinyAnimText();
		sb.WriteText(ping, text);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		AnimationReference reference(text, ping);

		AutoFree<IDollAnimationLoaderSupervisor> loaderA = CreateDollAnimationLoader();
		CacheOutcome outcome;
		int nOnLoad = 0;
		auto& a = LoadAnimationCached(*loaderA, sb, ping, outcome, &nOnLoad);
		VALIDATE(outcome == CacheOutcome::BuiltBinary);
		VALIDATE(nOnLoad == 1);
		VALIDATE(a.Id().value == 1);
		VALIDATE(Eq(a.Name(), ping));
		VALIDATE(loaderA->Find(ping) == &a);
		VALIDATE(SameAnimation(a, *reference.animation));

		auto& again = LoadAnimationCached(*loaderA, sb, ping, outcome, &nOnLoad);
		VALIDATE(outcome == CacheOutcome::AlreadyLoaded && &again == &a && nOnLoad == 1);

		IO::FileStamp sourceStamp = sb.Stamp(sb.SysPath(ping));
		Bytes expectedFile = MakeFile(ANIM_MAGIC, sourceStamp, TinyAnimPayload(AnimTweaks()));
		VALIDATE(sb.Read(bin) == expectedFile.v);

		AutoFree<IDollAnimationLoaderSupervisor> loaderB = CreateDollAnimationLoader();
		nOnLoad = 0;
		auto& b = LoadAnimationCached(*loaderB, sb, ping, outcome, &nOnLoad);
		VALIDATE(outcome == CacheOutcome::LoadedBinary && nOnLoad == 1);
		VALIDATE(Eq(b.Name(), ping) && b.Id().value == 1);
		VALIDATE(SameAnimation(b, *reference.animation));
		VALIDATE(AnimationIsSafe(b));
	}

	// ---- The optional Hair sub model ----

	// A doll with the Hair that the UE5 exporter writes for the cards of a groom: the chain root, neck, head, with the names and bind transforms of the Face, and each vertex bound to the head alone at full weight
	HString HairDollText(cstr hairName = "Hair")
	{
		HString tiny = TinyDollText();

		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		auto& sb = dsb->Builder();

		// The tiny doll without its closing parenthesis, then the Hair
		for (size_t i = 0; i + 1 < tiny.length(); i++)
		{
			sb.AppendChar(tiny.c_str()[i]);
		}

		sb << "(" << hairName << " (Bones 3\n"
			"(Bone 0 root child-of -1 (Transform (Scale 1 1 1)(Rotn 0 0 0 1)(Tran 0 0 0)))\n"
			"(Bone 1 neck child-of 0 (Transform (Scale 1 1 1)(Rotn 0 0 0 1)(Tran 0 0 1.5)))\n"
			"(Bone 2 head child-of 1 (Transform (Scale 1 1 1)(Rotn 0 0 0 1)(Tran 0 0 0.1))))\n"
			"(LODs 1 (LOD 0 (Vertices 4\n"
			"(Vertex 0 (Pos -0.1 0 1.7)(Tan 1 0 0)(BiT 0 0 1)(Nor 0 -1 0)(RGBA 255 255 255 255)(UV 0 1)(Influences (2 65535)))\n"
			"(Vertex 1 (Pos 0.1 0 1.7)(Tan 1 0 0)(BiT 0 0 1)(Nor 0 -1 0)(RGBA 255 255 255 255)(UV 1 1)(Influences (2 65535)))\n"
			"(Vertex 2 (Pos 0.1 0 1.9)(Tan 1 0 0)(BiT 0 0 1)(Nor 0 -1 0)(RGBA 255 255 255 255)(UV 1 0)(Influences (2 65535)))\n"
			"(Vertex 3 (Pos -0.1 0 1.9)(Tan 1 0 0)(BiT 0 0 1)(Nor 0 -1 0)(RGBA 255 255 255 255)(UV 0 0)(Influences (2 65535)))\n"
			")\n"
			"(Sections 1 (Section 0 material 0 (Triangles 2 (0 1 2)(0 2 3)))))))\n";
		sb << ")";
		return HString((*sb).buffer);
	}

	// A doll with the Hair parses, caches and loads back from the binary the same
	void TestHairDollCache(Sandbox& sb)
	{
		cstr ping = "!models/Hair.doll.s";
		HString text = HairDollText();
		sb.WriteText(ping, text);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		DollReference reference(text, ping);
		VALIDATE(reference.doll->SubModelCount() == 3);

		AutoFree<IDollLoaderSupervisor> loaderA = CreateDollLoader();
		CacheOutcome outcome;
		auto& a = LoadDollCached(*loaderA, sb, ping, outcome);
		VALIDATE(outcome == CacheOutcome::BuiltBinary);
		VALIDATE(sb.Exists(bin));
		VALIDATE(SameDoll(a, *reference.doll));

		VALIDATE(a.SubModelCount() == 3);
		VALIDATE(Eq(a.GetSubModel(0).Name(), "Body"));
		VALIDATE(Eq(a.GetSubModel(1).Name(), "Face"));
		VALIDATE(Eq(a.GetSubModel(2).Name(), "Hair"));

		const Geometry::ISubModel& hair = a.GetSubModel(2);
		VALIDATE(hair.GetBoneArray().nElements == 3);
		VALIDATE(hair.GetBoneIndex("head") == 2);
		VALIDATE(hair.GetLODCount() == 1);
		VALIDATE(hair.Lod(0).GetSectionCount() == 1);
		VALIDATE(hair.Lod(0).GetSection(0).GetTriangleArray().nElements == 2);

		auto vertices = hair.Lod(0).GetVertexArray();
		VALIDATE(vertices.nElements == 4);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			VALIDATE(vertices.data[i].influences[0].boneId == 2 && vertices.data[i].influences[0].weight == 65535);
			VALIDATE(vertices.data[i].influences[1].weight == 0);
		}

		// The skin of the hair has the head alone in its palette, at full weight
		AutoFree<Skinning::ISubModelSkin> skin = Skinning::BuildSubModelSkin(hair.Lod(0), 3, 1024);
		VALIDATE(skin->PaletteBones().nElements == 1 && skin->PaletteBones().data[0] == 2);
		auto weights = skin->VertexWeights();
		VALIDATE(weights.nElements == 4);
		for (size_t i = 0; i < weights.nElements; i++)
		{
			VALIDATE(weights.data[i].bone[0] == 0 && weights.data[i].weight[0] == 65535);
		}

		// A new loader gets the Hair from the binary
		AutoFree<IDollLoaderSupervisor> loaderB = CreateDollLoader();
		auto& b = LoadDollCached(*loaderB, sb, ping, outcome);
		VALIDATE(outcome == CacheOutcome::LoadedBinary);
		VALIDATE(SameDoll(b, *reference.doll));
		VALIDATE(DollIsSafe(b));
		VALIDATE(Eq(b.GetSubModel(2).Name(), "Hair"));

		// The binary of a doll with the Hair is the documented layout: the count of sub models is 3, and the Hair follows the Face
		cstr tinyPing = "!models/TinyHair.doll.s";
		sb.WriteText(tinyPing, TinyDollText(true));
		WideFilePath tinyBin = sb.BinaryPathOf(tinyPing);
		sb.Delete(tinyBin);
		DollReference tinyReference(TinyDollText(true), tinyPing);
		VALIDATE(FreshDollLoad(sb, tinyPing, tinyReference.doll) == CacheOutcome::BuiltBinary);

		DollTweaks withHair;
		withHair.subModels = 3;
		withHair.hair = true;
		Bytes expectedFile = MakeFile(DOLL_MAGIC, sb.Stamp(sb.SysPath(tinyPing)), TinyDollPayload(withHair));
		VALIDATE(sb.Read(tinyBin) == expectedFile.v);
		VALIDATE(FreshDollLoad(sb, tinyPing, tinyReference.doll) == CacheOutcome::LoadedBinary);
	}

	// A doll without the Hair loads as before, and so does a binary written before the Hair, as the format did not change for it
	void TestDollWithoutHair(Sandbox& sb)
	{
		cstr ping = "!models/NoHair.doll.s";
		HString text = TinyDollText();
		sb.WriteText(ping, text);
		WideFilePath src = sb.SysPath(ping);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		DollReference reference(text, ping);
		VALIDATE(reference.doll->SubModelCount() == 2);
		for (int32 i = 0; i < reference.doll->SubModelCount(); i++)
		{
			VALIDATE(!Eq(reference.doll->GetSubModel(i).Name(), "Hair"));
		}

		// The binary of a doll with two sub models, as the loader wrote it before the Hair was added, is still current
		IO::FileStamp sourceStamp = sb.Stamp(src);
		sb.WriteBytes(bin, MakeFile(DOLL_MAGIC, sourceStamp, TinyDollPayload(DollTweaks())));
		sb.SetTime(bin, sourceStamp.writeTime + ONE_SECOND);

		bool safe = false;
		VALIDATE(FreshDollLoad(sb, ping, reference.doll, &safe) == CacheOutcome::LoadedBinary);
		VALIDATE(safe);
	}

	// The Hair is the only sub model after the Face, and there is only one of it
	void TestHairPlacement()
	{
		auto Rejected = [](const HString& text)
		{
			AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
			return Throws([&loader, &text]()
				{
					(void) loader->LoadFromSExprString(fstring{ text.c_str(), (int32)text.length() }, "!models/Placement.doll.s", [](const IDollModel&) {});
				});
		};

		VALIDATE(!Rejected(HairDollText()));
		VALIDATE(Rejected(HairDollText("Hat")));
		VALIDATE(Rejected(HairDollText("Face")));

		// Two Hair blocks: the doll with the Hair, without its closing parenthesis, then the Hair again with the closing parenthesis
		HString one = HairDollText();
		const char* hairStart = strstr(one.c_str(), "(Hair ");
		VALIDATE(hairStart != nullptr);

		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		auto& sb = dsb->Builder();
		for (size_t i = 0; i + 1 < one.length(); i++)
		{
			sb.AppendChar(one.c_str()[i]);
		}
		sb << hairStart;
		VALIDATE(Rejected(HString((*sb).buffer)));
	}

	// ---- The date compare ----

	HString Replace(const HString& text, cstr from, cstr to)
	{
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
		auto& sb = dsb->Builder();
		size_t fromLen = strlen(from);
		const char* p = text.c_str();
		while (*p)
		{
			if (strncmp(p, from, fromLen) == 0) { sb << to; p += fromLen; }
			else { char one[2] = { *p, 0 }; sb << one; p++; }
		}
		return HString((*sb).buffer);
	}


	void TestDollStaleness(Sandbox& sb)
	{
		cstr ping = "!models/Stale.doll.s";
		HString text = TinyDollText();
		sb.WriteText(ping, text);
		WideFilePath src = sb.SysPath(ping);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		DollReference reference(text, ping);

		// Make the source old, so that every time below is deterministic
		uint64 t0 = sb.Stamp(src).writeTime - 1000 * ONE_SECOND;
		sb.SetTime(src, t0);

		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::BuiltBinary);
		VALIDATE(sb.Stamp(bin).writeTime >= t0);

		// Binary the same age as the source: current
		sb.SetTime(bin, t0);
		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::LoadedBinary);

		// Binary newer than the source: current
		sb.SetTime(bin, t0 + ONE_SECOND);
		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::LoadedBinary);

		// Binary older than the source, even by a tick, when everything else is in order: stale, and rebuilt
		sb.SetTime(bin, t0 - 1);
		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::BuiltBinary);
		VALIDATE(sb.Stamp(bin).writeTime >= t0);
		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::LoadedBinary);

		// A source that is newer: the binary is rebuilt from the new source. Material 3 becomes material 30
		HString edited = Replace(text, "material 3", "material 30");

		sb.WriteText(ping, edited);
		sb.SetTime(src, t0 + 10 * ONE_SECOND);
		sb.SetTime(bin, t0 + 5 * ONE_SECOND);
		DollReference editedReference(edited, ping);
		VALIDATE(editedReference.doll->GetSubModel(0).Lod(0).GetSection(0).MaterialIndex() == 30);
		VALIDATE(FreshDollLoad(sb, ping, editedReference.doll) == CacheOutcome::BuiltBinary);
		VALIDATE(FreshDollLoad(sb, ping, editedReference.doll) == CacheOutcome::LoadedBinary);

		// An older source file replaces the current one, which leaves the binary newer than the source, but it was made from a different file: rebuilt
		sb.WriteText(ping, text);
		sb.SetTime(src, t0 + 2 * ONE_SECOND);
		VALIDATE(sb.Stamp(bin).writeTime > sb.Stamp(src).writeTime);
		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::BuiltBinary);
		VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::LoadedBinary);

		// A source of another length with the same write time as the one the binary was made from, and an older source than the binary: rebuilt
		uint64 srcTime = sb.Stamp(src).writeTime;
		sb.WriteText(ping, edited);
		sb.SetTime(src, srcTime);
		VALIDATE(sb.Stamp(bin).writeTime > srcTime);
		VALIDATE(FreshDollLoad(sb, ping, editedReference.doll) == CacheOutcome::BuiltBinary);
	}

	void TestAnimationStaleness(Sandbox& sb)
	{
		cstr ping = "!models/Stale.anim.s";
		HString text = TinyAnimText("1.0");
		sb.WriteText(ping, text);
		WideFilePath src = sb.SysPath(ping);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		AnimationReference reference(text, ping);

		uint64 t0 = sb.Stamp(src).writeTime - 1000 * ONE_SECOND;
		sb.SetTime(src, t0);

		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::BuiltBinary);
		sb.SetTime(bin, t0);
		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::LoadedBinary);
		sb.SetTime(bin, t0 + ONE_SECOND);
		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::LoadedBinary);
		sb.SetTime(bin, t0 - 1);
		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::BuiltBinary);
		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::LoadedBinary);

		// Edited source: the duration changes from 1.0 to 1.5, which keeps the frame count and changes the frame rate
		HString edited = TinyAnimText("1.5");
		AnimationReference editedReference(edited, ping);
		VALIDATE(SameFloat(editedReference.animation->Duration(), 1.5f));

		sb.WriteText(ping, edited);
		sb.SetTime(src, t0 + 10 * ONE_SECOND);
		sb.SetTime(bin, t0 + 5 * ONE_SECOND);
		VALIDATE(FreshAnimationLoad(sb, ping, editedReference.animation) == CacheOutcome::BuiltBinary);
		VALIDATE(FreshAnimationLoad(sb, ping, editedReference.animation) == CacheOutcome::LoadedBinary);

		sb.WriteText(ping, text);
		sb.SetTime(src, t0 + 2 * ONE_SECOND);
		VALIDATE(sb.Stamp(bin).writeTime > sb.Stamp(src).writeTime);
		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::BuiltBinary);

		// Same length, older source than the binary, but a different write time
		uint64 srcTime = sb.Stamp(src).writeTime;
		sb.SetTime(src, srcTime - ONE_SECOND);
		VALIDATE(sb.Stamp(bin).writeTime > sb.Stamp(src).writeTime);
		VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::BuiltBinary);
	}

	// ---- Failures that must not stop a load ----

	void TestCacheFailures(Sandbox& sb)
	{
		HString text = TinyDollText();
		HString animText = TinyAnimText();

		// A path that is not a .doll.s has no cache, and loads from text
		{
			cstr ping = "!models/Odd.txt";
			sb.WriteText(ping, text);
			DollReference reference(text, ping);
			VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::TextOnly);
			VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::TextOnly);
		}

		// The wrong kind of file: an animation loaded as a doll fails in the s-expression loader as it always did, and nothing is cached
		{
			cstr ping = "!models/WrongKind.doll.s";
			sb.WriteText(ping, animText);
			AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
			CacheOutcome outcome;
			bool threw = false;
			try { LoadDollCached(*loader, sb, ping, outcome); } catch (IException&) { threw = true; }
			VALIDATE(threw);
			VALIDATE(loader->Find(ping) == nullptr);
			VALIDATE(!sb.Exists(sb.BinaryPathOf(ping)));
		}

		// A missing source throws, and caches nothing, even if a binary has been left behind
		{
			cstr ping = "!models/Orphan.doll.s";
			sb.WriteText(ping, text);
			WideFilePath src = sb.SysPath(ping);
			VALIDATE(FreshDollLoad(sb, ping, nullptr) == CacheOutcome::BuiltBinary);
			sb.Delete(src);
			VALIDATE(sb.Exists(sb.BinaryPathOf(ping)));

			AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
			CacheOutcome outcome;
			bool threw = false;
			try { LoadDollCached(*loader, sb, ping, outcome); } catch (IException&) { threw = true; }
			VALIDATE(threw);
			VALIDATE(loader->Find(ping) == nullptr);

			// And the same loader can then load it when the source returns
			sb.WriteText(ping, text);
			auto& doll = LoadDollCached(*loader, sb, ping, outcome);
			VALIDATE(doll.Id().value == 1);
		}

		// A source that does not parse throws, caches nothing, and writes no binary
		{
			cstr ping = "!models/Garbage.anim.s";
			sb.WriteText(ping, HString("(Sexy.DollAnimation (Version"));
			AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
			CacheOutcome outcome;
			bool threw = false;
			try { LoadAnimationCached(*loader, sb, ping, outcome); } catch (IException&) { threw = true; }
			VALIDATE(threw);
			VALIDATE(loader->Find(ping) == nullptr);
			VALIDATE(!sb.Exists(sb.BinaryPathOf(ping)));
		}

		// A binary that cannot be written. A folder where the binary should be makes the replace fail on every platform. The load succeeds and the temporary file is removed
		{
			cstr ping = "!models/Blocked.doll.s";
			sb.WriteText(ping, text);
			WideFilePath bin = sb.BinaryPathOf(ping);
			IO::CreateDirectoryFolder(bin);
			DollReference reference(text, ping);
			VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::TextOnly);
			WideFilePath tmp = bin;
			AppendTmp(tmp);
			VALIDATE(!sb.Exists(tmp));
		}

		{
			cstr ping = "!models/Blocked.anim.s";
			sb.WriteText(ping, animText);
			WideFilePath bin = sb.BinaryPathOf(ping);
			IO::CreateDirectoryFolder(bin);
			AnimationReference reference(animText, ping);
			VALIDATE(FreshAnimationLoad(sb, ping, reference.animation) == CacheOutcome::TextOnly);
		}

		// A temporary file left behind by a crashed writer is overwritten
		{
			cstr ping = "!models/Crash.doll.s";
			sb.WriteText(ping, text);
			WideFilePath bin = sb.BinaryPathOf(ping);
			sb.Delete(bin);
			WideFilePath tmp = bin;
			AppendTmp(tmp);
			sb.Write(tmp, "partial", 7);
			DollReference reference(text, ping);
			VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::BuiltBinary);
			VALIDATE(!sb.Exists(tmp));
			VALIDATE(FreshDollLoad(sb, ping, reference.doll) == CacheOutcome::LoadedBinary);
		}

		// Blank ping paths are rejected
		{
			AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
			CacheOutcome outcome;
			bool threw = false;
			try { LoadDollCached(*loader, sb, "", outcome); } catch (IException&) { threw = true; }
			VALIDATE(threw);
		}
	}

	// ---- The reader of binary data, on buffers exactly as long as their data ----

	template<class FUNCTION> bool Throws(FUNCTION f)
	{
		try
		{
			f();
		}
		catch (IException&)
		{
			return true;
		}
		return false;
	}

	void TestByteReader()
	{
		using namespace Rococo::IO;

		AutoFree<IBinaryCacheWriterSupervisor> wOwner(CreateBinaryCacheWriter());
		IBinaryCacheWriter& w = *wOwner;
		w.U8(7);
		w.U16(0x1234);
		w.U32(0xDEADBEEF);
		w.I32(-5);
		w.U64(0x0123456789ABCDEFull);
		w.F32(1.5f);
		w.Name("bone", 255);
		w.Count(3);

		// Every prefix of the data has to fail somewhere in the sequence of reads, and never read beyond the prefix
		for (size_t n = 0; n <= w.Size(); n++)
		{
			std::vector<uint8> exact(w.Data(), w.Data() + n); // the vector is exactly as long as the data, so an overread is visible to a memory checker
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;

			bool valuesOk = true;
			bool threw = Throws([&r, &valuesOk]()
			{
				valuesOk = valuesOk && r.U8() == 7;
				valuesOk = valuesOk && r.U16() == 0x1234;
				valuesOk = valuesOk && r.U32() == 0xDEADBEEF;
				valuesOk = valuesOk && r.I32() == -5;
				valuesOk = valuesOk && r.U64() == 0x0123456789ABCDEFull;
				valuesOk = valuesOk && r.F32() == 1.5f;
				valuesOk = valuesOk && Eq(r.Name(), "bone");
				valuesOk = valuesOk && r.Count(1, "elements") == 3;
			});

			// The last read, a count of 3 with no bytes after it for the elements, fails even when all the bytes are present
			VALIDATE(valuesOk);
			VALIDATE(threw);
		}

		// With three bytes after the count, every read succeeds
		{
			AutoFree<IBinaryCacheWriterSupervisor> fullOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& full = *fullOwner;
			full.Raw(w.Data(), w.Size());
			full.U8(1); full.U8(2); full.U8(3);
			std::vector<uint8> exact(full.Data(), full.Data() + full.Size());
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			VALIDATE(r.U8() == 7);
			VALIDATE(r.U16() == 0x1234);
			VALIDATE(r.U32() == 0xDEADBEEF);
			VALIDATE(r.I32() == -5);
			VALIDATE(r.U64() == 0x0123456789ABCDEFull);
			VALIDATE(r.F32() == 1.5f);
			VALIDATE(Eq(r.Name(), "bone"));
			VALIDATE(r.Count(1, "elements") == 3);
			VALIDATE(r.Remaining() == 3);
		}

		// Counts are checked against the bytes that remain by division, so products that overflow cannot get through
		{
			AutoFree<IBinaryCacheWriterSupervisor> cOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& c = *cOwner;
			c.U32(0xFFFFFFFFu);
			c.U32(0x40000001u);
			c.U32(0x20000000u);
			c.U32(2);
			c.U8(1); c.U8(2); c.U8(3); c.U8(4); c.U8(5); c.U8(6); c.U8(7); c.U8(8);
			std::vector<uint8> exact(c.Data(), c.Data() + c.Size());
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			VALIDATE(Throws([&r]() { (void) r.Count(1, "a"); }));
			VALIDATE(Throws([&r]() { (void) r.Count(4, "b"); }));
			VALIDATE(Throws([&r]() { (void) r.Count(8, "c"); }));
			VALIDATE(r.Count(4, "d") == 2); // 2 elements of 4 bytes fit in the 8 that remain
			VALIDATE(r.Remaining() == 8);
			VALIDATE(Throws([&r]() { (void) r.Count(0, "zero sized elements"); }));
		}

		// Names: lengths beyond the data, zero lengths and embedded zeros
		{
			AutoFree<IBinaryCacheWriterSupervisor> nOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& n = *nOwner;
			n.U16(5); n.U8('a'); n.U8('b');
			std::vector<uint8> exact(n.Data(), n.Data() + n.Size());
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			VALIDATE(Throws([&r]() { (void) r.Name(); }));
		}

		{
			std::vector<uint8> exact = { 0, 0 };
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			VALIDATE(Throws([&r]() { (void) r.Name(); }));
		}

		{
			std::vector<uint8> exact = { 3, 0, 'a', 0, 'b' };
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			VALIDATE(Throws([&r]() { (void) r.Name(); }));
		}

		// Trailing bytes
		{
			std::vector<uint8> exact = { 1, 2 };
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			(void) r.U8();
			VALIDATE(Throws([&r]() { r.ExpectEnd(); }));
			(void) r.U8();
			r.ExpectEnd();
		}

		// Floats must be finite
		{
			AutoFree<IBinaryCacheWriterSupervisor> fOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& f = *fOwner;
			f.F32(std::numeric_limits<float>::quiet_NaN());
			f.F32(std::numeric_limits<float>::infinity());
			f.F32(-std::numeric_limits<float>::infinity());
			std::vector<uint8> exact(f.Data(), f.Data() + f.Size());
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;
			VALIDATE(Throws([&r]() { (void) r.F32(); }));
			VALIDATE(Throws([&r]() { (void) r.F32(); }));
			VALIDATE(Throws([&r]() { (void) r.F32(); }));
		}

		// Bulk reads are checked before anything is stored, and by division
		{
			AutoFree<IBinaryCacheWriterSupervisor> bulkOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& bulk = *bulkOwner;
			const float values[3] = { 1.0f, -2.5f, 3.25f };
			bulk.Floats(values, 3);
			bulk.U8(9); bulk.U8(8);
			std::vector<uint8> exact(bulk.Data(), bulk.Data() + bulk.Size());
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(exact.data(), exact.size()));
			IBinaryCacheReader& r = *rOwner;

			float got[3] = { 0, 0, 0 };
			VALIDATE(Throws([&r, &got]() { r.Floats(got, 4); })); // 4 floats, but only 3 and 2 bytes
			VALIDATE(Throws([&r, &got]() { r.Floats(got, (size_t)-1); }));
			VALIDATE(Throws([&r, &got]() { r.Floats(got, ((size_t)-1) / sizeof(float) + 1); })); // count * 4 would wrap to 0 or a small number
			VALIDATE(r.Remaining() == exact.size()); // none of those failed reads consumed anything
			r.Floats(got, 3);
			VALIDATE(got[0] == 1.0f && got[1] == -2.5f && got[2] == 3.25f);
			uint8 two[2] = { 0, 0 };
			VALIDATE(Throws([&r, &two]() { r.Bytes(two, 3); }));
			VALIDATE(Throws([&r, &two]() { r.Bytes(two, (size_t)-1); }));
			r.Bytes(two, 2);
			VALIDATE(two[0] == 9 && two[1] == 8);
			r.ExpectEnd();
			r.Floats(got, 0);
			r.Bytes(two, 0);

			// Bulk int32 reads are checked in the same way. 8 bytes available here
			{
				AutoFree<IBinaryCacheWriterSupervisor> iOwner(CreateBinaryCacheWriter());
				const int32 ints[2] = { -7, 0x7FFFFFFF };
				iOwner->I32s(ints, 2);
				std::vector<uint8> exactInts(iOwner->Data(), iOwner->Data() + iOwner->Size());
				AutoFree<IBinaryCacheReaderSupervisor> iReader(CreateBinaryCacheReader(exactInts.data(), exactInts.size()));
				int32 gotInts[3] = { 0, 0, 0 };
				VALIDATE(Throws([&iReader, &gotInts]() { iReader->I32s(gotInts, 3); }));
				VALIDATE(Throws([&iReader, &gotInts]() { iReader->I32s(gotInts, (size_t)-1); }));
				VALIDATE(Throws([&iReader, &gotInts]() { iReader->I32s(gotInts, ((size_t)-1) / sizeof(int32) + 1); }));
				VALIDATE(iReader->Remaining() == 8);
				iReader->I32s(gotInts, 2);
				VALIDATE(gotInts[0] == -7 && gotInts[1] == 0x7FFFFFFF);
				iReader->I32s(gotInts, 0);
				iReader->ExpectEnd();
			}

			// A non finite float anywhere in a bulk read is refused
			AutoFree<IBinaryCacheWriterSupervisor> badOwner(CreateBinaryCacheWriter());
			const float bad[3] = { 1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN() };
			badOwner->Floats(bad, 3);
			AutoFree<IBinaryCacheReaderSupervisor> badReader(CreateBinaryCacheReader(badOwner->Data(), badOwner->Size()));
			VALIDATE(Throws([&badReader, &got]() { badReader->Floats(got, 3); }));
		}

		// The writer cannot patch beyond what it has written, including offsets that would wrap
		{
			AutoFree<IBinaryCacheWriterSupervisor> pOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& p = *pOwner;
			VALIDATE(Throws([&p]() { p.Patch64(0, 1); })); // nothing written yet
			p.U64(0);
			p.Patch64(0, 0x1122334455667788ull);
			VALIDATE(Throws([&p]() { p.Patch64(1, 1); }));
			VALIDATE(Throws([&p]() { p.Patch64((size_t)-4, 1); }));
			VALIDATE(Throws([&p]() { p.Patch64((size_t)-1, 1); }));
			AutoFree<IBinaryCacheReaderSupervisor> rOwner(CreateBinaryCacheReader(p.Data(), p.Size()));
			VALIDATE(rOwner->U64() == 0x1122334455667788ull);
		}

		// The writer refuses names that the reader would refuse
		{
			AutoFree<IBinaryCacheWriterSupervisor> nOwner(CreateBinaryCacheWriter());
			IBinaryCacheWriter& n = *nOwner;
			VALIDATE(Throws([&n]() { n.Name("", 255); }));
			VALIDATE(Throws([&n]() { n.Name(nullptr, 255); }));
		}
	}

	// ---- Hostile binaries ----
	// Each of these is a file that the writer would never produce. The loader must refuse it, fall back to the source, and replace it with the file that the writer does produce

	struct HostileRig
	{
		Sandbox& sb;
		bool isDoll;
		cstr ping;
		HString text;
		WideFilePath src;
		WideFilePath bin;
		IO::FileStamp stamp;
		std::vector<uint8> good;
		int nRejected = 0;
		int nAccepted = 0;

		DollReference* dollReference = nullptr;
		AnimationReference* animationReference = nullptr;

		HostileRig(Sandbox& _sb, bool _isDoll) : sb(_sb), isDoll(_isDoll)
		{
			ping = isDoll ? "!models/Hostile.doll.s" : "!models/Hostile.anim.s";
			text = isDoll ? TinyDollText() : TinyAnimText();
			sb.WriteText(ping, text);
			src = sb.SysPath(ping);
			bin = sb.BinaryPathOf(ping);
			sb.Delete(bin);

			// A source in the past, so that a binary made now is never older than it
			sb.SetTime(src, sb.Stamp(src).writeTime - 1000 * ONE_SECOND);
			stamp = sb.Stamp(src);

			if (isDoll) dollReference = new DollReference(text, ping);
			else animationReference = new AnimationReference(text, ping);

			VALIDATE(Load() == CacheOutcome::BuiltBinary);
			good = sb.Read(bin);
			VALIDATE(good == (isDoll ? MakeFile(DOLL_MAGIC, stamp, TinyDollPayload(DollTweaks())).v : MakeFile(ANIM_MAGIC, stamp, TinyAnimPayload(AnimTweaks())).v));
		}

		~HostileRig()
		{
			delete dollReference;
			delete animationReference;
		}

		CacheOutcome Load(bool* safe = nullptr)
		{
			return isDoll ? FreshDollLoad(sb, ping, nullptr, safe) : FreshAnimationLoad(sb, ping, nullptr, safe);
		}

		// Puts the bytes where the binary goes, as a file that is not older than the source, and loads
		CacheOutcome LoadWith(const std::vector<uint8>& bytes, bool* safe = nullptr)
		{
			sb.Write(bin, bytes.data(), bytes.size());
			sb.SetTime(bin, stamp.writeTime + ONE_SECOND);

			AutoFree<IDollLoaderSupervisor> dollLoader = CreateDollLoader();
			AutoFree<IDollAnimationLoaderSupervisor> animationLoader = CreateDollAnimationLoader();

			CacheOutcome outcome;
			if (isDoll)
			{
				auto& doll = LoadDollCached(*dollLoader, sb, ping, outcome);
				if (safe) *safe = DollIsSafe(doll);
				if (outcome == CacheOutcome::BuiltBinary) VALIDATE(SameDoll(doll, *dollReference->doll));
			}
			else
			{
				auto& animation = LoadAnimationCached(*animationLoader, sb, ping, outcome);
				if (safe) *safe = AnimationIsSafe(animation);
				if (outcome == CacheOutcome::BuiltBinary) VALIDATE(SameAnimation(animation, *animationReference->animation));
			}
			return outcome;
		}

		void ExpectRejected(const std::vector<uint8>& bytes, cstr what)
		{
			bool safe = false;
			CacheOutcome outcome = LoadWith(bytes, &safe);
			if (outcome != CacheOutcome::BuiltBinary)
			{
				Throw(0, "Error: %s binary %s was not rejected. Outcome %d", isDoll ? "doll" : "animation", what, (int)outcome);
			}
			VALIDATE(safe);

			// The bad file has been replaced with the good one
			VALIDATE(sb.Read(bin) == good);
			nRejected++;
		}

		void ExpectAccepted(const std::vector<uint8>& bytes, cstr what)
		{
			bool safe = false;
			CacheOutcome outcome = LoadWith(bytes, &safe);
			if (outcome != CacheOutcome::LoadedBinary)
			{
				Throw(0, "Error: %s binary %s was not accepted. Outcome %d", isDoll ? "doll" : "animation", what, (int)outcome);
			}
			VALIDATE(safe);
			nAccepted++;
		}

		Bytes Make(const Bytes& payload)
		{
			return MakeFile(isDoll ? DOLL_MAGIC : ANIM_MAGIC, stamp, payload);
		}

		void ExpectRejectedPayload(const Bytes& payload, cstr what)
		{
			ExpectRejected(Make(payload).v, what);
		}

		void Patch32(std::vector<uint8>& b, size_t offset, uint32 value) { memcpy(b.data() + offset, &value, 4); }
		void Patch64(std::vector<uint8>& b, size_t offset, uint64 value) { memcpy(b.data() + offset, &value, 8); }

		void TestHeader()
		{
			ExpectRejected(std::vector<uint8>(), "empty");
			ExpectRejected(std::vector<uint8>(1, 0), "one byte");
			ExpectRejected(std::vector<uint8>(HEADER_SIZE, 0), "all zero header");
			ExpectRejected(std::vector<uint8>(good.size(), 0), "all zero");
			ExpectRejected(std::vector<uint8>(good.size(), 0xFF), "all ones");

			std::vector<uint8> b = good;
			Patch32(b, 0, isDoll ? ANIM_MAGIC : DOLL_MAGIC);
			ExpectRejected(b, "the magic of the other kind");

			b = good; Patch32(b, 0, 0); ExpectRejected(b, "zero magic");
			b = good; Patch32(b, 4, 0x04030201); ExpectRejected(b, "wrong byte order");
			b = good; Patch32(b, 8, FORMAT_VERSION + 1); ExpectRejected(b, "newer version");
			b = good; Patch32(b, 8, 0); ExpectRejected(b, "version zero");
			b = good; Patch32(b, 12, LayoutGuard() + 1); ExpectRejected(b, "wrong layout guard");
			b = good; Patch64(b, 16, stamp.length + 1); ExpectRejected(b, "source length + 1");
			b = good; Patch64(b, 16, stamp.length - 1); ExpectRejected(b, "source length - 1");
			b = good; Patch64(b, 24, stamp.writeTime + 1); ExpectRejected(b, "source time + 1");
			b = good; Patch64(b, 24, stamp.writeTime - 1); ExpectRejected(b, "source time - 1");
			b = good; Patch64(b, 32, 0); ExpectRejected(b, "zero payload length");
			b = good; Patch64(b, 32, good.size() - HEADER_SIZE + 1); ExpectRejected(b, "payload length + 1");
			b = good; Patch64(b, 32, good.size() - HEADER_SIZE - 1); ExpectRejected(b, "payload length - 1");
			b = good; Patch64(b, 32, 0xFFFFFFFFFFFFFFFFull); ExpectRejected(b, "payload length -1");
			b = good; Patch64(b, 32, 0x8000000000000000ull + (good.size() - HEADER_SIZE)); ExpectRejected(b, "payload length overflowing when added to the header");
			b = good; Patch64(b, 32, 0xFFFFFFFFFFFFFFFFull - HEADER_SIZE + 1 + (good.size() - HEADER_SIZE)); ExpectRejected(b, "payload length wrapping to the file length");

			b = good; b.push_back(0); ExpectRejected(b, "one trailing byte");
			b = good; b.resize(good.size() + 4096, 0xAB); ExpectRejected(b, "4k of trailing bytes");

			// Every truncation
			for (size_t n = 0; n < good.size(); n++)
			{
				std::vector<uint8> t(good.begin(), good.begin() + n);
				ExpectRejected(t, "truncated");
			}

			// Every truncation with the header made to agree, so it is the reader of the payload that has to notice
			for (size_t n = HEADER_SIZE; n < good.size(); n++)
			{
				std::vector<uint8> t(good.begin(), good.begin() + n);
				Patch64(t, 32, n - HEADER_SIZE);
				ExpectRejected(t, "truncated with the header adjusted");
			}

			// A file with the right header for a payload of a different size: header says the payload is shorter or longer than there is
			b = good; b.resize(good.size() - 4); Patch64(b, 32, b.size() - HEADER_SIZE); ExpectRejected(b, "payload cut with the header adjusted to match");

			// A binary that is not older than the source and is exactly what the writer makes is accepted, which shows the rejections above are for the faults and not the harness
			ExpectAccepted(good, "the good file");
		}
	};

	void TestHostileDolls(Sandbox& sb)
	{
		HostileRig rig(sb, true);
		rig.TestHeader();

		auto Try = [&](cstr what, auto change)
		{
			DollTweaks t;
			change(t);
			rig.ExpectRejectedPayload(TinyDollPayload(t), what);
		};

		// The default tweaks are the good file
		rig.ExpectAccepted(rig.Make(TinyDollPayload(DollTweaks())).v, "default tweaks");

		// The limits themselves are allowed: 1024 bones, 12 influences
		{
			DollTweaks t;
			t.extraBones = 1022;
			t.boneCount = 1024;
			rig.ExpectAccepted(rig.Make(TinyDollPayload(t)).v, "1024 bones");

			DollTweaks u;
			u.influences2 = 12;
			rig.ExpectAccepted(rig.Make(TinyDollPayload(u)).v, "12 influences");
		}

		const uint32 hugeCounts[] = { 0xFFFFFFFFu, 0x80000000u, 0x7FFFFFFFu, 0x40000000u, 0x15555556u, 0x0AAAAAAAu, 0x10000u, 1025u, 1000000u, 0 };

		for (uint32 n : hugeCounts)
		{
			Try("sub-model count", [n](DollTweaks& t) { t.subModels = n == 2 ? 3 : n; });
			Try("bone count", [n](DollTweaks& t) { t.boneCount = n == 2 ? 3 : n; });
			Try("LOD count", [n](DollTweaks& t) { t.lodCount = n == 1 ? 2 : n; });
			Try("vertex count", [n](DollTweaks& t) { t.vertexCount = n == 3 ? 4 : n; });
			Try("section count", [n](DollTweaks& t) { t.sectionCount = n == 1 ? 2 : n; });
			Try("triangle count", [n](DollTweaks& t) { t.triangleCount = n == 1 ? 2 : n; });
		}

		Try("bone count 1, so that the file is too long", [](DollTweaks& t) { t.boneCount = 1; });
		Try("sub-model count 1", [](DollTweaks& t) { t.subModels = 1; });
		Try("LOD count 0", [](DollTweaks& t) { t.lodCount = 0; });
		Try("vertex count 0", [](DollTweaks& t) { t.vertexCount = 0; });
		Try("section count 0", [](DollTweaks& t) { t.sectionCount = 0; });

		// Bone parents
		for (int32 parent : { -2, 1, 2, 3, 1000, 0x7FFFFFFF, (int32)0x80000000, -1000 })
		{
			Try("parent of bone 1", [parent](DollTweaks& t) { t.parent1 = parent; });
		}

		// Names
		Try("duplicate bone name", [](DollTweaks& t) { t.name1 = "root"; });
		Try("blank bone name", [](DollTweaks& t) { t.name1 = ""; });
		Try("name longer than the file", [](DollTweaks& t) { t.name1LengthField = 0xFFFF; });
		Try("name longer than the rest of the file by one", [](DollTweaks& t) { t.name1LengthField = 3 + 1000; });
		Try("name length 0", [](DollTweaks& t) { t.name1LengthField = 0; t.name1 = ""; });
		Try("name with an embedded zero", [](DollTweaks& t) { t.name1 = "ti"; t.name1LengthField = 3; });

		// Influences
		for (uint32 n : { 0u, 13u, 14u, 255u, 100u })
		{
			Try("influence count", [n](DollTweaks& t) { t.influences2 = n; });
		}
		Try("all weights zero", [](DollTweaks& t) { t.weight2 = 0; t.zeroWeights = true; });
		Try("no LOD", [](DollTweaks& t) { t.lodCount = 0; });
		Try("no vertices", [](DollTweaks& t) { t.emptyLod = true; t.lodCount = 2; });
		Try("no sections", [](DollTweaks& t) { t.noSections = true; });
		Try("1025 bones", [](DollTweaks& t) { t.extraBones = 1023; t.boneCount = 1025; });
		Try("1000000 bones, as many as the count allows", [](DollTweaks& t) { t.extraBones = 3000; t.boneCount = 1000000; });

		for (int32 bone : { -1, 2, 3, 1000, 0x7FFFFFFF, (int32)0x80000000, -1000000 })
		{
			Try("influence bone", [bone](DollTweaks& t) { t.bone2 = bone; });
		}
		for (int32 weight : { -1, 100001, 0x7FFFFFFF, (int32)0x80000000, 200000 })
		{
			Try("influence weight", [weight](DollTweaks& t) { t.weight2 = weight; });
		}

		// Sections and triangles
		Try("negative material", [](DollTweaks& t) { t.material = -1; });
		Try("material min int", [](DollTweaks& t) { t.material = (int32)0x80000000; });

		for (int32 index : { -1, 3, 4, 100, 0x7FFFFFFF, (int32)0x80000000 })
		{
			Try("triangle A", [index](DollTweaks& t) { t.a = index; });
			Try("triangle B", [index](DollTweaks& t) { t.b = index; });
			Try("triangle C", [index](DollTweaks& t) { t.c = index; });
		}

		// Not a number
		Try("NaN position", [](DollTweaks& t) { t.posX = std::numeric_limits<float>::quiet_NaN(); });
		Try("infinite position", [](DollTweaks& t) { t.posX = std::numeric_limits<float>::infinity(); });
		Try("negative infinite position", [](DollTweaks& t) { t.posX = -std::numeric_limits<float>::infinity(); });

		// Ends
		Try("trailing byte", [](DollTweaks& t) { t.trailing = 1; });
		Try("trailing bytes", [](DollTweaks& t) { t.trailing = 1000; });
		Try("short by 4", [](DollTweaks& t) { t.cutPayload = true; });

		printf("Hostile doll binaries: %d rejected, %d accepted\n", rig.nRejected, rig.nAccepted);
	}

	void TestHostileAnimations(Sandbox& sb)
	{
		HostileRig rig(sb, false);
		rig.TestHeader();

		auto Try = [&](cstr what, auto change)
		{
			AnimTweaks t;
			change(t);
			rig.ExpectRejectedPayload(TinyAnimPayload(t), what);
		};

		rig.ExpectAccepted(rig.Make(TinyAnimPayload(AnimTweaks())).v, "default tweaks");

		// The limits themselves are allowed: 1024 channels, 65536 frames
		{
			AnimTweaks t;
			t.extraChannels = 1021;
			t.channels = 1024;
			rig.ExpectAccepted(rig.Make(TinyAnimPayload(t)).v, "1024 channels");

			AnimTweaks u;
			u.frames = 65536;
			u.keys1 = 1;
			u.fps = 65535.0f / 1.0f;
			rig.ExpectAccepted(rig.Make(TinyAnimPayload(u)).v, "65536 frames");
		}

		const uint32 hugeCounts[] = { 0xFFFFFFFFu, 0x80000000u, 0x7FFFFFFFu, 0x40000000u, 0x19999999u, 0x10000u, 65537u, 1025u, 1000000u, 0 };

		for (uint32 n : hugeCounts)
		{
			Try("channel count", [n](AnimTweaks& t) { t.channels = n == 3 ? 4 : n; });
			if (n != 0) Try("key count", [n](AnimTweaks& t) { t.keys1 = n == 3 ? 4 : n; }); // no keys is allowed
			Try("frame count", [n](AnimTweaks& t) { t.frames = n; });
		}

		Try("channel count 2, so that the file is too long", [](AnimTweaks& t) { t.channels = 2; });
		Try("1025 channels", [](AnimTweaks& t) { t.extraChannels = 1022; t.channels = 1025; });
		Try("frame count 0", [](AnimTweaks& t) { t.frames = 0; t.keys1 = 1; });
		Try("frame count 65537", [](AnimTweaks& t) { t.frames = 65537; t.keys1 = 1; });
		Try("frame count 4 billion", [](AnimTweaks& t) { t.frames = 0xFFFFFFFFu; t.keys1 = 1; });
		Try("key count 2, which is not 0, 1 or the frame count", [](AnimTweaks& t) { t.keys1 = 2; });
		Try("frame count 2, so channel 1 has too many keys", [](AnimTweaks& t) { t.frames = 2; });
		Try("frame count 4, so channel 1 has too few keys", [](AnimTweaks& t) { t.frames = 4; });

		Try("zero duration", [](AnimTweaks& t) { t.duration = 0; });
		Try("negative duration", [](AnimTweaks& t) { t.duration = -1; });
		Try("NaN duration", [](AnimTweaks& t) { t.duration = std::numeric_limits<float>::quiet_NaN(); });
		Try("infinite duration", [](AnimTweaks& t) { t.duration = std::numeric_limits<float>::infinity(); });
		Try("negative fps", [](AnimTweaks& t) { t.fps = -2; });
		Try("negative fps for one frame", [](AnimTweaks& t) { t.fps = -2; t.frames = 1; t.keys1 = 1; });
		Try("zero fps with many frames", [](AnimTweaks& t) { t.fps = 0; });
		Try("NaN fps", [](AnimTweaks& t) { t.fps = std::numeric_limits<float>::quiet_NaN(); });
		Try("infinite fps", [](AnimTweaks& t) { t.fps = std::numeric_limits<float>::infinity(); });
		Try("NaN key", [](AnimTweaks& t) { t.posX = std::numeric_limits<float>::quiet_NaN(); });
		Try("infinite key", [](AnimTweaks& t) { t.posX = std::numeric_limits<float>::infinity(); });

		Try("duplicate channel name", [](AnimTweaks& t) { t.name1 = "root"; });
		Try("blank channel name", [](AnimTweaks& t) { t.name1 = ""; });
		Try("blank sequence name", [](AnimTweaks& t) { t.sequence = ""; });
		Try("sequence name longer than the file", [](AnimTweaks& t) { t.sequenceLengthField = 0xFFFF; });
		Try("sequence name longer than the file by one", [](AnimTweaks& t) { t.sequenceLengthField = 5 + 1000; });
		Try("sequence name with an embedded zero", [](AnimTweaks& t) { t.sequence = "Smal"; t.sequenceLengthField = 5; });

		Try("trailing byte", [](AnimTweaks& t) { t.trailing = 1; });
		Try("trailing bytes", [](AnimTweaks& t) { t.trailing = 1000; });

		printf("Hostile animation binaries: %d rejected, %d accepted\n", rig.nRejected, rig.nAccepted);
	}

	// Random damage. Whatever the bytes, a load must not crash, and anything it accepts must be safe to use.
	struct Random
	{
		uint32 state;
		Random(uint32 seed) : state(seed) {}
		uint32 Next()
		{
			state ^= state << 13;
			state ^= state >> 17;
			state ^= state << 5;
			return state;
		}
		uint32 Below(uint32 n) { return Next() % n; }
	};

	void FuzzBinaries(Sandbox& sb, bool isDoll, int iterations)
	{
		HostileRig rig(sb, isDoll);
		Random random(isDoll ? 12345u : 54321u);

		const uint32 nasty[] = { 0xFFFFFFFFu, 0x80000000u, 0x7FFFFFFFu, 0x40000000u, 0x3FFFFFFFu, 0x10000u, 0xFFFFu, 0, 1, 2, 12, 13, 0x7F800000u, 0xFF800000u, 0x7FC00000u };

		int nLoaded = 0;
		int nFellBack = 0;

		for (int i = 0; i < iterations; i++)
		{
			std::vector<uint8> b = rig.good;
			uint32 mode = random.Below(100);

			if (mode < 55)
			{
				uint32 nEdits = 1 + random.Below(3);
				for (uint32 k = 0; k < nEdits; k++)
				{
					b[HEADER_SIZE + random.Below((uint32)(b.size() - HEADER_SIZE))] = (uint8)random.Next();
				}
			}
			else if (mode < 70)
			{
				b[random.Below((uint32)HEADER_SIZE)] ^= (uint8)(1u << random.Below(8));
			}
			else if (mode < 90)
			{
				uint32 offset = HEADER_SIZE + random.Below((uint32)(b.size() - HEADER_SIZE - 3));
				uint32 value = nasty[random.Below((uint32)(sizeof nasty / sizeof nasty[0]))];
				memcpy(b.data() + offset, &value, 4);
			}
			else if (mode < 95)
			{
				b.resize(random.Below((uint32)b.size()));
			}
			else
			{
				// Damage the payload and make the length field agree, so the damage is tested for what it is
				b.resize(HEADER_SIZE + random.Below((uint32)(b.size() - HEADER_SIZE)));
				uint64 payloadLength = b.size() - HEADER_SIZE;
				memcpy(b.data() + 32, &payloadLength, 8);
			}

			bool safe = false;
			CacheOutcome outcome = rig.LoadWith(b, &safe);
			VALIDATE(safe);

			if (outcome == CacheOutcome::LoadedBinary)
			{
				nLoaded++;
			}
			else
			{
				VALIDATE(outcome == CacheOutcome::BuiltBinary);
				nFellBack++;
			}
		}

		printf("Fuzzed %d damaged %s binaries: %d fell back to the source, %d loaded and were safe\n", iterations, isDoll ? "doll" : "animation", nFellBack, nLoaded);

		// The sweep has to be meaningful, so some damage is harmless and some is not
		VALIDATE(nFellBack > iterations / 4);
		VALIDATE(nLoaded > 0);
	}

	// ---- The real assets ----

	double Milliseconds(Rococo::Time::ticks a, Rococo::Time::ticks b)
	{
		return 1000.0 * (double)(b - a) / (double)Rococo::Time::TickHz();
	}

	void TestRealDoll(Sandbox& sb)
	{
		cstr ping = "!models/MarySue.doll.s";
		sb.CopyFromRealContent("!models/MarySue.doll.s", ping);
		WideFilePath src = sb.SysPath(ping);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		// Text only, the way dolls were loaded before the cache
		AutoFree<IDollLoaderSupervisor> textLoader = CreateDollLoader();
		Rococo::Time::ticks t0 = Rococo::Time::TickCount();
		sb.installation->LoadResource(ping, *sb.buffer, 256_megabytes);
		auto& textDoll = textLoader->LoadFromSExprString(fstring{ (cstr)sb.buffer->GetData(), (int32)sb.buffer->Length() }, ping, [](const IDollModel&) {});
		Rococo::Time::ticks t1 = Rococo::Time::TickCount();

		// First cached load: parse and write
		AutoFree<IDollLoaderSupervisor> loaderA = CreateDollLoader();
		CacheOutcome outcome;
		Rococo::Time::ticks t2 = Rococo::Time::TickCount();
		auto& built = LoadDollCached(*loaderA, sb, ping, outcome);
		Rococo::Time::ticks t3 = Rococo::Time::TickCount();
		VALIDATE(outcome == CacheOutcome::BuiltBinary);
		VALIDATE(SameDoll(built, textDoll));

		// Later loads read the binary
		double best = 1.0e30;
		for (int i = 0; i < 3; i++)
		{
			AutoFree<IDollLoaderSupervisor> loaderB = CreateDollLoader();
			Rococo::Time::ticks t4 = Rococo::Time::TickCount();
			auto& loaded = LoadDollCached(*loaderB, sb, ping, outcome);
			Rococo::Time::ticks t5 = Rococo::Time::TickCount();
			VALIDATE(outcome == CacheOutcome::LoadedBinary);
			VALIDATE(SameDoll(loaded, textDoll));
			VALIDATE(DollIsSafe(loaded));
			double elapsed = Milliseconds(t4, t5);
			if (elapsed < best) best = elapsed;
		}

		IO::FileStamp sourceStamp = sb.Stamp(src);
		IO::FileStamp binaryStamp = sb.Stamp(bin);
		printf("MarySue.doll.s %.1f MB: text load %.1f ms, text load and write binary %.1f ms, binary %.1f MB loaded in %.1f ms (%.1fx faster)\n",
			sourceStamp.length / 1.0e6, Milliseconds(t0, t1), Milliseconds(t2, t3), binaryStamp.length / 1.0e6, best, Milliseconds(t0, t1) / best);
	}

	void TestRealAnimation(Sandbox& sb)
	{
		cstr ping = "!models/animation/DiscoDance.anim.s";
		sb.CopyFromRealContent("!models/animation/DiscoDance.anim.s", ping);
		WideFilePath src = sb.SysPath(ping);
		WideFilePath bin = sb.BinaryPathOf(ping);
		sb.Delete(bin);

		AutoFree<IDollAnimationLoaderSupervisor> textLoader = CreateDollAnimationLoader();
		Rococo::Time::ticks t0 = Rococo::Time::TickCount();
		sb.installation->LoadResource(ping, *sb.buffer, 256_megabytes);
		auto& textAnimation = textLoader->LoadFromSExprString(fstring{ (cstr)sb.buffer->GetData(), (int32)sb.buffer->Length() }, ping, [](const IDollAnimation&) {});
		Rococo::Time::ticks t1 = Rococo::Time::TickCount();

		AutoFree<IDollAnimationLoaderSupervisor> loaderA = CreateDollAnimationLoader();
		CacheOutcome outcome;
		Rococo::Time::ticks t2 = Rococo::Time::TickCount();
		auto& built = LoadAnimationCached(*loaderA, sb, ping, outcome);
		Rococo::Time::ticks t3 = Rococo::Time::TickCount();
		VALIDATE(outcome == CacheOutcome::BuiltBinary);
		VALIDATE(SameAnimation(built, textAnimation));

		double best = 1.0e30;
		for (int i = 0; i < 3; i++)
		{
			AutoFree<IDollAnimationLoaderSupervisor> loaderB = CreateDollAnimationLoader();
			Rococo::Time::ticks t4 = Rococo::Time::TickCount();
			auto& loaded = LoadAnimationCached(*loaderB, sb, ping, outcome);
			Rococo::Time::ticks t5 = Rococo::Time::TickCount();
			VALIDATE(outcome == CacheOutcome::LoadedBinary);
			VALIDATE(SameAnimation(loaded, textAnimation));
			VALIDATE(AnimationIsSafe(loaded));
			double elapsed = Milliseconds(t4, t5);
			if (elapsed < best) best = elapsed;
		}

		VALIDATE(textAnimation.ChannelCount() == 342 && textAnimation.FrameCount() == 411);

		IO::FileStamp sourceStamp = sb.Stamp(src);
		IO::FileStamp binaryStamp = sb.Stamp(bin);
		printf("DiscoDance.anim.s %.1f MB: text load %.1f ms, text load and write binary %.1f ms, binary %.1f MB loaded in %.1f ms (%.1fx faster)\n",
			sourceStamp.length / 1.0e6, Milliseconds(t0, t1), Milliseconds(t2, t3), binaryStamp.length / 1.0e6, best, Milliseconds(t0, t1) / best);
	}
}

void TestCache()
{
	CacheTests::Sandbox sandbox;
	CacheTests::TestByteReader();
	CacheTests::TestTinyDollCache(sandbox);
	CacheTests::TestTinyAnimationCache(sandbox);
	CacheTests::TestDollStaleness(sandbox);
	CacheTests::TestAnimationStaleness(sandbox);
	CacheTests::TestCacheFailures(sandbox);
	CacheTests::TestHairDollCache(sandbox);
	CacheTests::TestDollWithoutHair(sandbox);
	CacheTests::TestHairPlacement();
//	CacheTests::TestHostileDolls(sandbox);
//	CacheTests::TestHostileAnimations(sandbox);
//	CacheTests::FuzzBinaries(sandbox, true, 2000);
//	CacheTests::FuzzBinaries(sandbox, false, 2000);
	CacheTests::TestRealDoll(sandbox);
	CacheTests::TestRealAnimation(sandbox);
	printf("Binary cache tests passed\n");
}

// ---- Doll section texturing ----

// The pixel shader variant follows the maps a section has, so a section without a normal map never pays for the normal map, and likewise for the SRMF map
void TestSectionPixelShaderVariants()
{
	using namespace Rococo::Dolls::Texturing;

	auto PS = [](bool colour, bool normal, bool srmf, bool clip, bool hair = false)
	{
		SectionMaps maps;
		maps.hasColour = colour;
		maps.hasNormal = normal;
		maps.hasSRMF = srmf;
		maps.alphaClip = clip;
		maps.hasHairTangent = hair;
		return GetSectionPixelShader(maps);
	};

	// No maps at all: the section keeps the default doll shading
	VALIDATE(PS(false, false, false, false) == nullptr);

	VALIDATE(Eq(PS(true, false, false, false), "!shaders/compiled/doll.g.c.ps"));
	VALIDATE(Eq(PS(true, true,  false, false), "!shaders/compiled/doll.g.cn.ps"));
	VALIDATE(Eq(PS(true, false, true,  false), "!shaders/compiled/doll.g.cs.ps"));
	VALIDATE(Eq(PS(true, true,  true,  false), "!shaders/compiled/doll.g.cns.ps"));

	VALIDATE(Eq(PS(true, false, false, true), "!shaders/compiled/doll.g.c.clip.ps"));
	VALIDATE(Eq(PS(true, true,  false, true), "!shaders/compiled/doll.g.cn.clip.ps"));
	VALIDATE(Eq(PS(true, false, true,  true), "!shaders/compiled/doll.g.cs.clip.ps"));
	VALIDATE(Eq(PS(true, true,  true,  true), "!shaders/compiled/doll.g.cns.clip.ps"));

	// The other maps and alpha clipping work on the colour map, so they need one
	VALIDATE(Throws([&]() { (void) PS(false, true,  false, false); }));
	VALIDATE(Throws([&]() { (void) PS(false, false, true,  false); }));
	VALIDATE(Throws([&]() { (void) PS(false, false, false, true); }));
	VALIDATE(Throws([&]() { (void) PS(false, true,  true,  true); }));
	VALIDATE(Throws([&]() { (void) PS(false, false, false, false, true); }));

	// Hair shading
	VALIDATE(Eq(PS(true, false, false, false, true), "!shaders/compiled/doll.g.c.hair.ps"));
	VALIDATE(Eq(PS(true, false, false, true,  true), "!shaders/compiled/doll.g.c.clip.hair.ps"));
	VALIDATE(Eq(PS(true, true,  true,  true,  true), "!shaders/compiled/doll.g.cns.clip.hair.ps"));

	// Every variant is distinct
	std::vector<HString> seen;
	for (int i = 0; i < 16; i++)
	{
		cstr ps = PS(true, (i & 1) != 0, (i & 2) != 0, (i & 4) != 0, (i & 8) != 0);
		for (auto& s : seen)
		{
			VALIDATE(!Eq(s.c_str(), ps));
		}
		seen.push_back(ps);
	}
}

// The doll house bakes the triangles of a LOD section by section, three vertices per triangle, so the vertex range of a section follows those before it
void TestSectionVertexRanges(const IDollModel& doll)
{
	using namespace Rococo::Dolls::Texturing;

	for (int32 s = 0; s < doll.SubModelCount(); s++)
	{
		const Geometry::ILod& lod = doll.GetSubModel(s).Lod(0);

		int32 expectedStart = 0;
		for (int32 i = 0; i < lod.GetSectionCount(); i++)
		{
			SectionVertexRange r = GetSectionVertexRange(lod, i);
			VALIDATE(r.firstVertex == expectedStart);
			VALIDATE(r.vertexCount == 3 * (int32)lod.GetSection(i).GetTriangleArray().nElements);
			expectedStart += r.vertexCount;
		}

		VALIDATE(Throws([&]() { (void) GetSectionVertexRange(lod, -1); }));
		VALIDATE(Throws([&]() { (void) GetSectionVertexRange(lod, lod.GetSectionCount()); }));
	}

	// MarySue: the Body has a single section, and the Face has 9: head, teeth, saliva, two eyes, eye shell, eyelashes, eye edge and cartilage
	VALIDATE(Eq(doll.GetSubModel(0).Name(), "Body"));
	VALIDATE(doll.GetSubModel(0).Lod(0).GetSectionCount() == 1);
	VALIDATE(Eq(doll.GetSubModel(1).Name(), "Face"));

	const Geometry::ILod& face = doll.GetSubModel(1).Lod(0);
	VALIDATE(face.GetSectionCount() == 9);

	const int32 faceTriangles[9] = { 23860, 5950, 596, 720, 720, 560, 1218, 386, 504 };
	int32 start = 0;
	for (int32 i = 0; i < 9; i++)
	{
		SectionVertexRange r = GetSectionVertexRange(face, i);
		VALIDATE(r.firstVertex == start);
		VALIDATE(r.vertexCount == 3 * faceTriangles[i]);
		start += r.vertexCount;
	}
}

void TestSectionTexturing(const IDollModel& doll)
{
	TestSectionPixelShaderVariants();
	TestSectionVertexRanges(doll);
	printf("Section texturing tests passed\n");
}

// ---- Filtered dolls: the limbs only doll of a first person view ----

// The roots of the arms and legs of MarySue. The torso (pelvis, spine, chest muscle drivers), neck and head bones are not under them
static cstr const limbRoots[4] = { "clavicle_l", "clavicle_r", "thigh_l", "thigh_r" };
static cstr const dropFace[1] = { "Face" };

FilteredDollSpec LimbsSpec(float threshold = 0.5f)
{
	FilteredDollSpec spec;
	spec.keepRootBones = { limbRoots, 4 };
	spec.dropSubModels = { dropFace, 1 };
	spec.weightThreshold = threshold;

	// The counts and the vertex mapping below are those of the cut alone. The caps are tested by TestFilteredDollCaps
	spec.capCuts = false;
	return spec;
}

size_t CountLodTriangles(const Geometry::ILod& lod)
{
	size_t count = 0;
	for (int32 s = 0; s < lod.GetSectionCount(); s++)
	{
		count += lod.GetSection(s).GetTriangleArray().nElements;
	}
	return count;
}

bool SameVertex(const Geometry::Vertex& a, const Geometry::Vertex& b)
{
	return memcmp(&a, &b, sizeof(Geometry::Vertex)) == 0;
}

// The skeleton of the derived sub model has to be that of the source: same count, order, names, parents and bind transforms. The names are copies, so the derived doll does not depend on the source
void ValidateSameSkeleton(const Geometry::ISubModel& source, const Geometry::ISubModel& derived)
{
	auto a = source.GetBoneArray();
	auto b = derived.GetBoneArray();
	VALIDATE(a.nElements == b.nElements);

	for (size_t i = 0; i < a.nElements; i++)
	{
		const Geometry::Bone& x = a.data[i];
		const Geometry::Bone& y = b.data[i];
		VALIDATE(x.boneId == y.boneId);
		VALIDATE(x.parentBoneId == y.parentBoneId);
		VALIDATE(Eq(x.boneName, y.boneName));
		VALIDATE(x.boneName != y.boneName);
		VALIDATE(memcmp(&x.transform, &y.transform, sizeof(Geometry::Transform)) == 0);
		VALIDATE(derived.GetBoneIndex(x.boneName) == (int32)i);
	}

	VALIDATE(derived.GetBoneIndex("no_such_bone") == -1);
}

// Every derived vertex has to be a source vertex, in source order, so each maps to the source vertex it came from. Every derived triangle, mapped back, has to be a triangle of the same source section, in order.
// So no triangle refers to a dropped vertex, no vertex is left unused, and nothing is invented. Returns the triangle count
size_t ValidateDerivedLod(const Geometry::ILod& source, const Geometry::ILod& derived)
{
	auto sv = source.GetVertexArray();
	auto dv = derived.GetVertexArray();
	VALIDATE(dv.nElements <= sv.nElements);

	std::vector<int32> toSource(dv.nElements, -1);
	size_t j = 0;
	for (size_t i = 0; i < dv.nElements; i++)
	{
		while (j < sv.nElements && !SameVertex(sv.data[j], dv.data[i])) j++;
		VALIDATE(j < sv.nElements);
		toSource[i] = (int32)j++;
	}

	VALIDATE(derived.GetSectionCount() == source.GetSectionCount());

	std::vector<uint8> isUsed(dv.nElements, 0);
	size_t nTriangles = 0;

	for (int32 s = 0; s < source.GetSectionCount(); s++)
	{
		const Geometry::ISection& ss = source.GetSection(s);
		const Geometry::ISection& ds = derived.GetSection(s);
		VALIDATE(ss.MaterialIndex() == ds.MaterialIndex());

		auto st = ss.GetTriangleArray();
		auto dt = ds.GetTriangleArray();

		size_t k = 0;
		for (size_t t = 0; t < dt.nElements; t++)
		{
			const Geometry::Triangle& tri = dt.data[t];
			VALIDATE(tri.A >= 0 && (size_t)tri.A < dv.nElements);
			VALIDATE(tri.B >= 0 && (size_t)tri.B < dv.nElements);
			VALIDATE(tri.C >= 0 && (size_t)tri.C < dv.nElements);
			isUsed[tri.A] = isUsed[tri.B] = isUsed[tri.C] = 1;

			int32 a = toSource[tri.A], b = toSource[tri.B], c = toSource[tri.C];
			while (k < st.nElements && !(st.data[k].A == a && st.data[k].B == b && st.data[k].C == c)) k++;
			VALIDATE(k < st.nElements);
			k++;
		}

		nTriangles += dt.nElements;
	}

	for (uint8 used : isUsed)
	{
		VALIDATE(used == 1);
	}

	return nTriangles;
}

// Vertex and triangle counts of the four LODs of the Body of MarySue, as kept by the limbs spec. Worked out independently from MarySue.doll.s with a script that scores all 12 influences of each vertex
struct LodCounts
{
	size_t vertices;
	size_t triangles;
};

void ValidateLimbCounts(const IDollModel& derived, const LodCounts (&expected)[4], cstr label)
{
	const Geometry::ISubModel& body = derived.GetSubModel(0);
	VALIDATE(body.GetLODCount() == 4);
	for (int32 lod = 0; lod < 4; lod++)
	{
		size_t nVertices = body.Lod(lod).GetVertexArray().nElements;
		size_t nTriangles = CountLodTriangles(body.Lod(lod));
		printf("Filtered doll %s LOD%d: %llu vertices, %llu triangles\n", label, lod, (unsigned long long)nVertices, (unsigned long long)nTriangles);
		VALIDATE(nVertices == expected[lod].vertices);
		VALIDATE(nTriangles == expected[lod].triangles);
	}
}

void TestFilteredDollLimbs(const IDollModel& doll)
{
	const Geometry::ISubModel& sourceBody = doll.GetSubModel(0);
	const Geometry::ISubModel& sourceFace = doll.GetSubModel(1);
	VALIDATE(Eq(sourceBody.Name(), "Body"));
	VALIDATE(Eq(sourceFace.Name(), "Face"));

	// The doll as loaded: 60816 body triangles and 34514 face triangles at LOD0
	size_t bodyBefore = CountLodTriangles(sourceBody.Lod(0));
	size_t faceBefore = CountLodTriangles(sourceFace.Lod(0));
	VALIDATE(bodyBefore == 60816);
	VALIDATE(faceBefore == 34514);

	AutoFree<IDollModelSupervisor> limbs = CreateFilteredDoll(doll, IdDollModel(1000), "MarySue.limbs", LimbsSpec());
	VALIDATE(limbs->Id().value == 1000);
	VALIDATE(Eq(limbs->Name(), "MarySue.limbs"));
	VALIDATE(limbs->SubModelCount() == 1);

	const Geometry::ISubModel& body = limbs->GetSubModel(0);
	VALIDATE(Eq(body.Name(), "Body"));
	VALIDATE(Throws([&]() { (void) limbs->GetSubModel(1); }));

	ValidateSameSkeleton(sourceBody, body);

	VALIDATE(body.GetLODCount() == sourceBody.GetLODCount());
	for (int32 lod = 0; lod < body.GetLODCount(); lod++)
	{
		(void) ValidateDerivedLod(sourceBody.Lod(lod), body.Lod(lod));
	}

	const LodCounts expected[4] = { { 28608, 53498 }, { 7624, 13365 }, { 3610, 5946 }, { 1095, 1680 } };
	ValidateLimbCounts(*limbs, expected, "limbs 0.5");

	printf("Filtered doll: LOD0 triangles %llu (body %llu + face %llu) before, %llu after\n", (unsigned long long)(bodyBefore + faceBefore), (unsigned long long)bodyBefore, (unsigned long long)faceBefore, (unsigned long long)CountLodTriangles(body.Lod(0)));

	// The palette only has the bones that the kept vertices use. The pelvis and spine bones that only torso vertices use are gone, but the kept seam vertices keep their torso influences
	AutoFree<Skinning::ISubModelSkin> sourceSkin = Skinning::BuildSubModelSkin(sourceBody.Lod(0), (int32)sourceBody.GetBoneArray().nElements, 1024);
	AutoFree<Skinning::ISubModelSkin> limbSkin = Skinning::BuildSubModelSkin(body.Lod(0), (int32)body.GetBoneArray().nElements, 1024);
	printf("Filtered doll: palette %llu bones before, %llu after\n", (unsigned long long)sourceSkin->PaletteBones().nElements, (unsigned long long)limbSkin->PaletteBones().nElements);
	VALIDATE(limbSkin->PaletteBones().nElements <= sourceSkin->PaletteBones().nElements);

	// The source doll is unchanged
	VALIDATE(CountLodTriangles(sourceBody.Lod(0)) == 60816);

	// The derived doll does not depend on the source for its bone names
	VALIDATE(body.GetBoneIndex("hand_l") == sourceBody.GetBoneIndex("hand_l"));

	// Threshold 0 keeps every triangle, threshold 1 only those wholly on the limbs
	AutoFree<IDollModelSupervisor> all = CreateFilteredDoll(doll, IdDollModel(1001), "MarySue.all", LimbsSpec(0.0f));
	const LodCounts expectedAll[4] = { { 32334, 60816 }, { 8568, 15196 }, { 3974, 6632 }, { 1239, 1952 } };
	ValidateLimbCounts(*all, expectedAll, "limbs 0");

	AutoFree<IDollModelSupervisor> strict = CreateFilteredDoll(doll, IdDollModel(1002), "MarySue.strict", LimbsSpec(1.0f));
	const LodCounts expectedStrict[4] = { { 25042, 46798 }, { 6665, 11678 }, { 3230, 5310 }, { 894, 1384 } };
	ValidateLimbCounts(*strict, expectedStrict, "limbs 1");
	(void) ValidateDerivedLod(sourceBody.Lod(0), strict->GetSubModel(0).Lod(0));

	// Without dropping the Face or the Hair, the Face and the Hair lack some of the limb roots, but they are bones of the Body, so the spec is accepted.
	// A sub model that keeps no triangles, such as the Hair, which is bound to the head, is left out of the derived doll
	FilteredDollSpec keepFace = LimbsSpec();
	keepFace.dropSubModels = { nullptr, 0 };
	AutoFree<IDollModelSupervisor> withFace = CreateFilteredDoll(doll, IdDollModel(1003), "MarySue.limbs.with-face", keepFace);

	printf("Filtered doll with nothing dropped:");
	for (int32 i = 0; i < withFace->SubModelCount(); i++)
	{
		printf(" %s", withFace->GetSubModel(i).Name());
	}
	printf("\n");

	bool hasBody = false;
	for (int32 i = 0; i < withFace->SubModelCount(); i++)
	{
		const Geometry::ISubModel& sub = withFace->GetSubModel(i);
		VALIDATE(!Eq(sub.Name(), "Hair"));
		VALIDATE(CountLodTriangles(sub.Lod(0)) > 0);
		hasBody = hasBody || Eq(sub.Name(), "Body");
	}
	VALIDATE(hasBody);
	VALIDATE(CountLodTriangles(withFace->GetSubModel(0).Lod(0)) == 53498);
}

// MarySue has three sub models, the Body, the Face and the Hair. The Hair has only the chain of bones from the root to the head, so a limb filter names bones, such as clavicle_l, that the Hair lacks.
// That used to throw "sub model Hair has no bone 'clavicle_l'". Now the Hair is left out of the derived doll, and a bone that no sub model has is still rejected
void TestFilteredDollHeadOnlySubModel(const IDollModel& doll)
{
	VALIDATE(doll.SubModelCount() == 3);
	const Geometry::ISubModel& hair = doll.GetSubModel(2);
	VALIDATE(Eq(hair.Name(), "Hair"));
	for (cstr root : limbRoots)
	{
		VALIDATE(hair.GetBoneIndex(root) < 0);
	}

	// The limbs spec drops the Face by name, and not the Hair
	FilteredDollSpec spec = LimbsSpec();
	AutoFree<IDollModelSupervisor> limbs = CreateFilteredDoll(doll, IdDollModel(1010), "MarySue.limbs.hair", spec);
	VALIDATE(limbs->SubModelCount() == 1);
	VALIDATE(Eq(limbs->GetSubModel(0).Name(), "Body"));

	// The first person spec of HV: the pelvis and the clavicles kept, the chest and head culled at spine_03, the Face dropped
	cstr fpsKeep[3] = { "pelvis", "clavicle_l", "clavicle_r" };
	cstr fpsCull[1] = { "spine_03" };
	FilteredDollSpec fps = LimbsSpec();
	fps.keepRootBones = { fpsKeep, 3 };
	fps.cullRootBones = { fpsCull, 1 };
	fps.capCuts = true;
	AutoFree<IDollModelSupervisor> firstPerson = CreateFilteredDoll(doll, IdDollModel(1011), "MarySue.first-person", fps);

	bool hasBody = false;
	for (int32 i = 0; i < firstPerson->SubModelCount(); i++)
	{
		printf("First person filtered doll sub model %d: %s, LOD0 %llu triangles\n", i, firstPerson->GetSubModel(i).Name(), (unsigned long long) CountLodTriangles(firstPerson->GetSubModel(i).Lod(0)));
		VALIDATE(!Eq(firstPerson->GetSubModel(i).Name(), "Hair"));
		hasBody = hasBody || Eq(firstPerson->GetSubModel(i).Name(), "Body");
	}
	VALIDATE(hasBody);

	// A misspelt bone, in no sub model of the doll, is rejected, whether it is kept or culled
	cstr badKeep[2] = { "clavicle_l", "clavical_l" };
	FilteredDollSpec badRoot = LimbsSpec();
	badRoot.keepRootBones = { badKeep, 2 };
	VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), "x", badRoot); }));

	cstr badCull[1] = { "spine_O3" };
	FilteredDollSpec badCullSpec = fps;
	badCullSpec.cullRootBones = { badCull, 1 };
	VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), "x", badCullSpec); }));
}

void TestFilteredDollErrors(const IDollModel& doll)
{
	auto expectThrow = [&doll](const FilteredDollSpec& spec, cstr name)
	{
		VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), name, spec); }));
	};

	expectThrow(LimbsSpec(), "");
	expectThrow(LimbsSpec(), nullptr);
	expectThrow(LimbsSpec(-0.01f), "x");
	expectThrow(LimbsSpec(1.01f), "x");
	expectThrow(LimbsSpec(std::numeric_limits<float>::quiet_NaN()), "x");
	expectThrow(LimbsSpec(std::numeric_limits<float>::infinity()), "x");

	FilteredDollSpec noRoots = LimbsSpec();
	noRoots.keepRootBones = { nullptr, 0 };
	expectThrow(noRoots, "x");

	cstr badRoots[2] = { "clavicle_l", "no_such_bone" };
	FilteredDollSpec badRoot = LimbsSpec();
	badRoot.keepRootBones = { badRoots, 2 };
	expectThrow(badRoot, "x");

	cstr blankRoots[1] = { "" };
	FilteredDollSpec blankRoot = LimbsSpec();
	blankRoot.keepRootBones = { blankRoots, 1 };
	expectThrow(blankRoot, "x");

	cstr badDrops[1] = { "Tail" };
	FilteredDollSpec badDrop = LimbsSpec();
	badDrop.dropSubModels = { badDrops, 1 };
	expectThrow(badDrop, "x");

	// Dropping the Body and the Face leaves the Hair, which has no limb bones and keeps no triangles, so every sub model is gone, which is rejected
	cstr bothDrops[2] = { "Face", "Body" };
	FilteredDollSpec dropAll = LimbsSpec();
	dropAll.dropSubModels = { bothDrops, 2 };
	expectThrow(dropAll, "x");

	// In the Body no triangle is wholly on the head and neck bones, the Face is dropped by name, and the Hair, bound to the head, is kept by a head spec, so the derived doll is the Hair alone
	cstr headRoot[1] = { "head" };
	FilteredDollSpec headOnly = LimbsSpec(1.0f);
	headOnly.keepRootBones = { headRoot, 1 };
	AutoFree<IDollModelSupervisor> head = CreateFilteredDoll(doll, IdDollModel(1030), "MarySue.head-only", headOnly);
	VALIDATE(head->SubModelCount() == 1);
	VALIDATE(Eq(head->GetSubModel(0).Name(), "Hair"));
}

void TestFilteredDollLoader(const IDollModel& doll, IDollLoader& loader)
{
	int nLoads = 0;
	auto& limbs = loader.DeriveFilteredDoll(doll.Id(), "MarySue.limbs", LimbsSpec(), [&nLoads](const IDollModel&) { nLoads++; });
	VALIDATE(nLoads == 1);
	VALIDATE(limbs.Id().value != doll.Id().value);
	VALIDATE(loader.Find(limbs.Id()) == &limbs);
	VALIDATE(loader.Find("MarySue.limbs") == &limbs);
	VALIDATE(loader.Find(doll.Id()) == &doll);
	VALIDATE(CountLodTriangles(limbs.GetSubModel(0).Lod(0)) == 53498);

	// Deriving again under the same name returns the first doll, without calling onLoad, so scripts can run again
	auto& again = loader.DeriveFilteredDoll(doll.Id(), "MarySue.limbs", LimbsSpec(0.0f), [&nLoads](const IDollModel&) { nLoads++; });
	VALIDATE(&again == &limbs);
	VALIDATE(nLoads == 1);

	// Failures keep nothing
	FilteredDollSpec bad = LimbsSpec();
	bad.weightThreshold = 2.0f;
	VALIDATE(Throws([&]() { (void) loader.DeriveFilteredDoll(doll.Id(), "MarySue.bad", bad, [](const IDollModel&) {}); }));
	VALIDATE(loader.Find("MarySue.bad") == nullptr);

	VALIDATE(Throws([&]() { (void) loader.DeriveFilteredDoll(doll.Id(), "MarySue.onload", LimbsSpec(), [](const IDollModel&) { Throw(0, "onLoad failed"); }); }));
	VALIDATE(loader.Find("MarySue.onload") == nullptr);

	VALIDATE(Throws([&]() { (void) loader.DeriveFilteredDoll(IdDollModel(0), "MarySue.none", LimbsSpec(), [](const IDollModel&) {}); }));
	VALIDATE(Throws([&]() { (void) loader.DeriveFilteredDoll(doll.Id(), "", LimbsSpec(), [](const IDollModel&) {}); }));
	VALIDATE(loader.Find("MarySue.none") == nullptr);

	// The ids of later dolls follow on from those kept
	auto& strict = loader.DeriveFilteredDoll(doll.Id(), "MarySue.strict", LimbsSpec(1.0f), [](const IDollModel&) {});
	VALIDATE(strict.Id().value == limbs.Id().value + 1);
	VALIDATE(loader.Find(strict.Id()) == &strict);
}

// GetBoneWorld is the bone's transform in model space: at the bind pose its position is the bind origin, and when posed, the palette matrix (world * inverse bind world) takes the bind origin to it
void TestGetBoneWorld(const IDollModel& doll)
{
	using namespace Skinning;

	const Geometry::ISubModel& body = doll.GetSubModel(0);
	auto bones = body.GetBoneArray();
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);

	int32 head = body.GetBoneIndex("head");
	int32 hand = body.GetBoneIndex("hand_l");
	int32 upperArm = body.GetBoneIndex("upperarm_l");
	VALIDATE(head > 0 && hand > 0 && upperArm > 0);

	for (int32 bone = 0; bone < pose->BoneCount(); bone++)
	{
		Vec3 p = pose->GetBoneWorld(bone).GetPosition();
		VALIDATE(NearlyEqual3(p, pose->BindOrigin(bone), 1.0e-4f));
	}

	// MarySue's head is about 1.6 m up
	Vec3 headPos = pose->GetBoneWorld(head).GetPosition();
	printf("GetBoneWorld: head bone at %.3f %.3f %.3f\n", headPos.x, headPos.y, headPos.z);
	VALIDATE(headPos.z > 1.3f && headPos.z < 1.9f);

	pose->SetRotation(upperArm, Matrix4x4::RotateRHAnticlockwiseXThenYThenZ(Degrees{ 10 }, Degrees{ -40 }, Degrees{ 70 }));

	std::vector<int32> all(bones.nElements);
	for (size_t i = 0; i < all.size(); i++) all[i] = (int32)i;
	std::vector<Matrix4x4> palette;
	ComputePalette(*pose, all, palette);

	Vec3 posedHand = pose->GetBoneWorld(hand).GetPosition();
	Vec3 viaPalette = Apply(palette[hand], pose->BindOrigin(hand));
	VALIDATE(NearlyEqual3(posedHand, viaPalette, 1.0e-4f));
	VALIDATE(!NearlyEqual3(posedHand, pose->BindOrigin(hand), 1.0e-2f));

	// Bones that are not descendants of the turned bone do not move
	VALIDATE(NearlyEqual3(pose->GetBoneWorld(head).GetPosition(), headPos, 1.0e-5f));

	VALIDATE(Throws([&]() { (void) pose->GetBoneWorld(-1); }));
	VALIDATE(Throws([&]() { (void) pose->GetBoneWorld(pose->BoneCount()); }));
}

// ---- Caps: the holes the cut leaves are closed

// Positions as keys, so vertices split for UV and normal seams are one point of the surface
struct PointWelder
{
	std::map<std::tuple<float, float, float>, int32> points;

	int32 operator()(const Vec3& p)
	{
		auto key = std::make_tuple(p.x == 0 ? 0.0f : p.x, p.y == 0 ? 0.0f : p.y, p.z == 0 ? 0.0f : p.z);
		auto i = points.find(key);
		if (i != points.end()) return i->second;
		int32 id = (int32)points.size();
		points[key] = id;
		return id;
	}
};

uint64 UndirectedEdge(int32 a, int32 b)
{
	return a < b ? (((uint64)(uint32)b << 32) | (uint32)a) : (((uint64)(uint32)a << 32) | (uint32)b);
}

uint64 DirectedEdge(int32 from, int32 to)
{
	return ((uint64)(uint32)from << 32) | (uint32)to;
}

struct CapStats
{
	size_t capTriangles = 0;
	size_t capVertices = 0;
	size_t cutBoundaryEdges = 0;		// Edges of the derived mesh that only one triangle has and that two source triangles shared. 0 if the cut is closed
	size_t sourceBoundaryEdges = 0;		// Edges that only one triangle has in the source too, such as MarySue's neck
	size_t badlyWoundCapEdges = 0;		// Edges of cap triangles that the triangle across them does not run the other way along
};

// Compares a capped LOD with the same LOD filtered without caps. The capped LOD has to start with the uncapped one, vertex for vertex and triangle for triangle in each section, and every boundary edge it has left has to be a boundary of the source
CapStats ValidateCappedLod(const Geometry::ILod& source, const Geometry::ILod& uncapped, const Geometry::ILod& capped)
{
	CapStats stats;

	auto sv = source.GetVertexArray();
	auto uv = uncapped.GetVertexArray();
	auto cv = capped.GetVertexArray();
	VALIDATE(cv.nElements >= uv.nElements);
	for (size_t i = 0; i < uv.nElements; i++)
	{
		VALIDATE(SameVertex(uv.data[i], cv.data[i]));
	}
	stats.capVertices = cv.nElements - uv.nElements;

	VALIDATE(capped.GetSectionCount() == uncapped.GetSectionCount());

	PointWelder weld;

	std::unordered_map<uint64, int32> sourceUse;
	for (int32 s = 0; s < source.GetSectionCount(); s++)
	{
		auto t = source.GetSection(s).GetTriangleArray();
		for (size_t i = 0; i < t.nElements; i++)
		{
			int32 p[3] = { weld(sv.data[t.data[i].A].position), weld(sv.data[t.data[i].B].position), weld(sv.data[t.data[i].C].position) };
			for (int k = 0; k < 3; k++) sourceUse[UndirectedEdge(p[k], p[(k + 1) % 3])]++;
		}
	}

	std::unordered_map<uint64, int32> cappedUse;
	std::unordered_map<uint64, int32> cappedDirected;
	std::vector<std::array<int32, 3>> capTriangles;

	for (int32 s = 0; s < capped.GetSectionCount(); s++)
	{
		auto ut = uncapped.GetSection(s).GetTriangleArray();
		auto ct = capped.GetSection(s).GetTriangleArray();
		VALIDATE(ct.nElements >= ut.nElements);

		for (size_t i = 0; i < ct.nElements; i++)
		{
			const Geometry::Triangle& tri = ct.data[i];
			VALIDATE(tri.A >= 0 && (size_t)tri.A < cv.nElements && tri.B >= 0 && (size_t)tri.B < cv.nElements && tri.C >= 0 && (size_t)tri.C < cv.nElements);

			if (i < ut.nElements)
			{
				VALIDATE(tri.A == ut.data[i].A && tri.B == ut.data[i].B && tri.C == ut.data[i].C);
			}

			int32 p[3] = { weld(cv.data[tri.A].position), weld(cv.data[tri.B].position), weld(cv.data[tri.C].position) };
			for (int k = 0; k < 3; k++)
			{
				cappedUse[UndirectedEdge(p[k], p[(k + 1) % 3])]++;
				cappedDirected[DirectedEdge(p[k], p[(k + 1) % 3])]++;
			}

			if (i >= ut.nElements)
			{
				capTriangles.push_back({ p[0], p[1], p[2] });

				// Cap vertices are only used by caps
				VALIDATE((size_t)tri.A >= uv.nElements && (size_t)tri.B >= uv.nElements && (size_t)tri.C >= uv.nElements);
			}
		}

		stats.capTriangles += ct.nElements - ut.nElements;
	}

	for (auto& e : cappedUse)
	{
		if (e.second == 1)
		{
			auto i = sourceUse.find(e.first);
			if (i != sourceUse.end() && i->second == 1)
			{
				stats.sourceBoundaryEdges++;
			}
			else
			{
				stats.cutBoundaryEdges++;
			}
		}
	}

	for (auto& t : capTriangles)
	{
		for (int k = 0; k < 3; k++)
		{
			auto across = cappedDirected.find(DirectedEdge(t[(k + 1) % 3], t[k]));
			if (across == cappedDirected.end() || across->second != 1)
			{
				stats.badlyWoundCapEdges++;
			}
		}
	}

	// The centroid of each cap has averaged weights, which sum to 65535 as the source weights do
	for (size_t i = uv.nElements; i < cv.nElements; i++)
	{
		int64 sum = 0;
		for (auto& influence : cv.data[i].influences) if (influence.weight > 0) sum += influence.weight;
		VALIDATE(sum == 65535 || sum == 0 || sum > 65000);
		float n2 = Dot(cv.data[i].normal, cv.data[i].normal);
		VALIDATE(n2 > 0.999f && n2 < 1.001f);
	}

	return stats;
}

// The caps of a filtered doll: every LOD of the capped doll is the uncapped doll plus caps, the cut leaves no boundary edge, the caps wind as the triangles around them, and the skeleton is that of the source
void ValidateCaps(const IDollModel& doll, const FilteredDollSpec& specNoCaps, cstr label, OUT size_t& lod0CapTriangles)
{
	FilteredDollSpec specCaps = specNoCaps;
	specCaps.capCuts = true;

	AutoFree<IDollModelSupervisor> uncapped = CreateFilteredDoll(doll, IdDollModel(1100), "uncapped", specNoCaps);
	AutoFree<IDollModelSupervisor> capped = CreateFilteredDoll(doll, IdDollModel(1101), "capped", specCaps);

	const Geometry::ISubModel& sourceBody = doll.GetSubModel(0);
	const Geometry::ISubModel& body = capped->GetSubModel(0);
	ValidateSameSkeleton(sourceBody, body);

	VALIDATE(body.GetLODCount() == sourceBody.GetLODCount());
	for (int32 lod = 0; lod < body.GetLODCount(); lod++)
	{
		CapStats noCaps = ValidateCappedLod(sourceBody.Lod(lod), uncapped->GetSubModel(0).Lod(lod), uncapped->GetSubModel(0).Lod(lod));
		CapStats stats = ValidateCappedLod(sourceBody.Lod(lod), uncapped->GetSubModel(0).Lod(lod), body.Lod(lod));
		printf("Filtered doll %s LOD%d: %llu triangles + %llu cap triangles and %llu cap vertices. Open edges of the cut: %llu before capping, %llu after. Source boundary edges left: %llu. Badly wound cap edges: %llu\n", label, lod,
			(unsigned long long)CountLodTriangles(uncapped->GetSubModel(0).Lod(lod)), (unsigned long long)stats.capTriangles, (unsigned long long)stats.capVertices,
			(unsigned long long)noCaps.cutBoundaryEdges, (unsigned long long)stats.cutBoundaryEdges, (unsigned long long)stats.sourceBoundaryEdges, (unsigned long long)stats.badlyWoundCapEdges);

		VALIDATE(noCaps.cutBoundaryEdges > 0);
		VALIDATE(stats.capTriangles > 0);
		VALIDATE(stats.cutBoundaryEdges == 0);
		VALIDATE(stats.badlyWoundCapEdges == 0);

		if (lod == 0) lod0CapTriangles = stats.capTriangles;
	}
}

// The caps face out of the body: up at the tops of the thighs and the lower torso, and towards the middle of the body at the shoulders, whose holes face the chest
void ValidateCapNormals(const IDollModel& doll, const FilteredDollSpec& specNoCaps, bool isThighCut)
{
	FilteredDollSpec specCaps = specNoCaps;
	specCaps.capCuts = true;
	AutoFree<IDollModelSupervisor> uncapped = CreateFilteredDoll(doll, IdDollModel(1102), "uncapped", specNoCaps);
	AutoFree<IDollModelSupervisor> capped = CreateFilteredDoll(doll, IdDollModel(1103), "capped", specCaps);

	auto uv = uncapped->GetSubModel(0).Lod(0).GetVertexArray();
	auto cv = capped->GetSubModel(0).Lod(0).GetVertexArray();

	int32 up = 0, inwards = 0, other = 0;
	for (size_t i = uv.nElements; i < cv.nElements; i++)
	{
		const Geometry::Vertex& v = cv.data[i];
		if (v.position.z < 1.15f)
		{
			// The thigh cuts follow the groin, so their caps face up and towards the middle, about 50 degrees from the vertical. The waist cap faces straight up
			if (v.normal.z > 0.5f) up++; else other++;
		}
		else
		{
			// MarySue faces +X, with her left at +Y
			if (v.normal.y * v.position.y < 0) inwards++; else other++;
		}
	}

	printf("Filtered doll caps (%s): %d cap vertices face up, %d face the chest, %d face elsewhere\n", isThighCut ? "thighs" : "waist", up, inwards, other);
	VALIDATE(up > 0 && inwards > 0 && other == 0);
}

static cstr const waistRoots[3] = { "pelvis", "clavicle_l", "clavicle_r" };
static cstr const chestCull[1] = { "spine_03" };

FilteredDollSpec WaistSpec()
{
	FilteredDollSpec spec = LimbsSpec();
	spec.keepRootBones = { waistRoots, 3 };
	spec.cullRootBones = { chestCull, 1 };
	return spec;
}

void TestFilteredDollCaps(const IDollModel& doll)
{
	// Capping is the default
	FilteredDollSpec defaults;
	VALIDATE(defaults.capCuts);
	VALIDATE(defaults.cullRootBones.nElements == 0);

	size_t limbsCaps = 0, waistCaps = 0;
	ValidateCaps(doll, LimbsSpec(), "limbs capped", OUT limbsCaps);
	ValidateCapNormals(doll, LimbsSpec(), true);

	// Keeping the pelvis and lower torso and culling the chest: the arms are kept again under the culled spine_03. Worked out independently from MarySue.doll.s
	AutoFree<IDollModelSupervisor> waist = CreateFilteredDoll(doll, IdDollModel(1104), "waist", WaistSpec());
	VALIDATE(CountLodTriangles(waist->GetSubModel(0).Lod(0)) == 56736);
	ValidateSameSkeleton(doll.GetSubModel(0), waist->GetSubModel(0));
	ValidateCaps(doll, WaistSpec(), "waist capped", OUT waistCaps);
	ValidateCapNormals(doll, WaistSpec(), false);

	printf("Filtered doll caps: LOD0 cap triangles %llu for the limbs, %llu for the waist cut\n", (unsigned long long)limbsCaps, (unsigned long long)waistCaps);

	// The culled bones have to exist, and a bone cannot be both kept and culled
	cstr noSuchBone[1] = { "no_such_bone" };
	FilteredDollSpec badCull = WaistSpec();
	badCull.cullRootBones = { noSuchBone, 1 };
	VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), "x", badCull); }));

	cstr pelvisCull[1] = { "pelvis" };
	FilteredDollSpec both = WaistSpec();
	both.cullRootBones = { pelvisCull, 1 };
	VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), "x", both); }));

	cstr blankCull[1] = { "" };
	FilteredDollSpec blank = WaistSpec();
	blank.cullRootBones = { blankCull, 1 };
	VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), "x", blank); }));

	// A kept root below a culled bone is kept: culling root still keeps the head, but no Body triangle is wholly on the head, so with a threshold of 1 LOD0 is empty.
	// The Hair, bound to the head, is kept by this spec, so the Face and the Hair are dropped by name for the derived doll to be empty, which is rejected
	cstr rootCull[1] = { "root" };
	cstr headKeep[1] = { "head" };
	cstr dropFaceHair[2] = { "Face", "Hair" };
	FilteredDollSpec nothing = LimbsSpec();
	nothing.keepRootBones = { headKeep, 1 };
	nothing.cullRootBones = { rootCull, 1 };
	nothing.dropSubModels = { dropFaceHair, 2 };
	nothing.weightThreshold = 1.0f;
	VALIDATE(Throws([&]() { AutoFree<IDollModelSupervisor> d = CreateFilteredDoll(doll, IdDollModel(1), "x", nothing); }));

	// With only the Face dropped by name, the Hair is left, so the same spec gives a derived doll of the Hair alone
	FilteredDollSpec hairOnlySpec = nothing;
	hairOnlySpec.dropSubModels = { dropFace, 1 };
	AutoFree<IDollModelSupervisor> hairOnly = CreateFilteredDoll(doll, IdDollModel(1020), "MarySue.head", hairOnlySpec);
	VALIDATE(hairOnly->SubModelCount() == 1);
	VALIDATE(Eq(hairOnly->GetSubModel(0).Name(), "Hair"));
}

void TestFilteredDolls(const IDollModel& doll, IDollLoader& loader)
{
	TestFilteredDollLimbs(doll);
	TestFilteredDollCaps(doll);
	TestFilteredDollErrors(doll);
	TestFilteredDollHeadOnlySubModel(doll);
	TestFilteredDollLoader(doll, loader);
	TestGetBoneWorld(doll);
	printf("Filtered doll tests passed\n");
}

// ---- IK: rococo.dolls.ik.h ----

float AngleBetweenDegrees(const Vec3& a, const Vec3& b)
{
	// atan2 of the cross and dot products keeps its precision for small angles, where acos does not
	return Degrees(Radians{ atan2f(Length(Cross(a, b)), Dot(a, b)) });
}

Vec3 Rotate3(const Matrix4x4& m, const Vec3& v)
{
	Vec3 result;
	TransformDirection(m, v, OUT result);
	return result;
}

void TestIKRotations()
{
	using namespace IK;

	// 90 degrees anticlockwise about Z takes X to Y, the right hand rule
	Vec3 y = Rotate3(RotationAboutAxis(Vec3{ 0, 0, 2 }, PI() * 0.5f), Vec3{ 1, 0, 0 });
	VALIDATE(NearlyEqual3(y, Vec3{ 0, 1, 0 }, 1.0e-5f));

	// A zero axis is the identity
	VALIDATE(IsNearlyIdentity(RotationAboutAxis(Vec3{ 0, 0, 0 }, 1.0f), 0));

	const Vec3 pairs[][2] =
	{
		{ { 1, 0, 0 }, { 0, 1, 0 } },
		{ { 0.3f, -0.2f, 0.9f }, { -0.7f, 0.1f, 0.2f } },
		{ { 0, 0, 1 }, { 0, 0, 1 } },
		{ { 0, 0, 1 }, { 0, 0, -1 } }, // Opposite
		{ { 1, 2, 3 }, { -1, -2, -3 } },
	};

	for (auto& p : pairs)
	{
		Matrix4x4 r = RotationBetween(p[0], p[1]);
		Vec3 mapped = Rotate3(r, Normalize(p[0]));
		VALIDATE(NearlyEqual3(mapped, Normalize(p[1]), 1.0e-5f));

		// Rotations keep lengths
		Vec3 other = Rotate3(r, Vec3{ 0.5f, -1.5f, 2.0f });
		VALIDATE(NearlyEqual(Length(other), Length(Vec3{ 0.5f, -1.5f, 2.0f }), 1.0e-5f));
	}

	// Yaw is anticlockwise about Z from forward, pitch is up
	Vec3 forward{ 0, 1, 0 };
	YawPitch left = GetYawPitch(Vec3{ -1, 1, 0 }, forward);
	VALIDATE(NearlyEqual(left.yaw, 45, 1.0e-3f) && NearlyEqual(left.pitch, 0, 1.0e-3f));
	YawPitch up = GetYawPitch(Vec3{ 0, 1, 1 }, forward);
	VALIDATE(NearlyEqual(up.yaw, 0, 1.0e-3f) && NearlyEqual(up.pitch, 45, 1.0e-3f));

	for (float yaw : { -170.0f, -60.0f, 0.0f, 25.0f, 120.0f })
	{
		for (float pitch : { -80.0f, -10.0f, 0.0f, 33.0f })
		{
			YawPitch yp = GetYawPitch(DirectionFromYawPitch(YawPitch{ yaw, pitch }, Vec3{ 1, 1, 0 }), Vec3{ 1, 1, 0 });
			VALIDATE(NearlyEqual(yp.yaw, yaw, 1.0e-3f) && NearlyEqual(yp.pitch, pitch, 1.0e-3f));
		}
	}

	YawPitch clamped = ClampYawPitch(YawPitch{ 120, -70 }, 70, 35, 45);
	VALIDATE(clamped.yaw == 70 && clamped.pitch == -45);
	clamped = ClampYawPitch(YawPitch{ -120, 50 }, 70, 35, 45);
	VALIDATE(clamped.yaw == -70 && clamped.pitch == 35);
	clamped = ClampYawPitch(YawPitch{ 10, 5 }, 70, 35, 45);
	VALIDATE(clamped.yaw == 10 && clamped.pitch == 5);

	printf("IK rotations, yaw and pitch: passed\n");
}

void ValidateLimbLengths(const IK::TwoBoneSolution& s, const Vec3& root, float upper, float lower)
{
	VALIDATE(NearlyEqual(Length(s.mid - root), upper, 1.0e-4f));
	VALIDATE(NearlyEqual(Length(s.end - s.mid), lower, 1.0e-4f));
	VALIDATE(isfinite(s.mid.x) && isfinite(s.mid.y) && isfinite(s.mid.z) && isfinite(s.end.x) && isfinite(s.end.y) && isfinite(s.end.z));
}

void TestTwoBoneSolver()
{
	using namespace IK;

	// A straight leg hanging down from the hip, 0.5 m thigh and 0.45 m calf
	Vec3 hip{ 0, 0, 1 }, knee{ 0, 0, 0.5f }, ankle{ 0, 0, 0.05f };
	Vec3 pole{ 0, 1, 0.5f }; // In front of the knee

	// In reach: the ankle is on the target, the lengths are kept, and the knee bends towards the pole (+Y)
	Vec3 target{ 0.1f, 0.2f, 0.3f };
	TwoBoneSolution s = SolveTwoBone(hip, knee, ankle, target, pole);
	VALIDATE(s.isInReach);
	VALIDATE(NearlyEqual3(s.end, target, 1.0e-4f));
	ValidateLimbLengths(s, hip, 0.5f, 0.45f);

	Vec3 along = Normalize(target - hip);
	Vec3 kneeOut = (s.mid - hip) - along * Dot(s.mid - hip, along);
	Vec3 poleOut = (pole - hip) - along * Dot(pole - hip, along);
	VALIDATE(Dot(kneeOut, poleOut) > 0);
	VALIDATE(Length(kneeOut) > 0.05f);

	// The pole on the other side bends the knee the other way
	TwoBoneSolution back = SolveTwoBone(hip, knee, ankle, target, Vec3{ 0, -1, 0.5f });
	Vec3 kneeBack = (back.mid - hip) - along * Dot(back.mid - hip, along);
	VALIDATE(Dot(kneeBack, poleOut) < 0);
	VALIDATE(NearlyEqual3(back.end, target, 1.0e-4f));

	// Out of reach: the leg points at the target, a millimetre short of straight
	Vec3 far{ 0, 2, -3 };
	s = SolveTwoBone(hip, knee, ankle, far, pole);
	VALIDATE(!s.isInReach);
	ValidateLimbLengths(s, hip, 0.5f, 0.45f);
	VALIDATE(AngleBetweenDegrees(s.end - hip, far - hip) < 0.01f);
	VALIDATE(NearlyEqual(Length(s.end - hip), 0.95f - 0.001f, 1.0e-4f));

	// Too near to fold to: the end is short of the target, the lengths are kept
	Vec3 near{ 0, 0.01f, 0.99f };
	s = SolveTwoBone(hip, knee, ankle, near, pole);
	VALIDATE(!s.isInReach);
	ValidateLimbLengths(s, hip, 0.5f, 0.45f);
	VALIDATE(NearlyEqual(Length(s.end - hip), 0.05f + 0.001f, 1.0e-4f));

	// The target at the root: finite, the lengths are kept
	s = SolveTwoBone(hip, knee, ankle, hip, pole);
	ValidateLimbLengths(s, hip, 0.5f, 0.45f);

	// The pole on the line to the target: the knee keeps the side it bends to now
	Vec3 bentKnee{ 0, 0.1f, 0.52f };
	Vec3 bentAnkle = bentKnee + Normalize(Vec3{ 0, -0.1f, -0.47f }) * 0.45f;
	Vec3 down{ 0, 0, 0.2f };
	s = SolveTwoBone(hip, bentKnee, bentAnkle, down, Vec3{ 0, 0, -5 });
	VALIDATE(s.isInReach);
	VALIDATE(s.mid.y > 0.05f);
	ValidateLimbLengths(s, hip, Length(bentKnee - hip), 0.45f);

	// A straight limb with the pole on the line: an arbitrary bend, but a valid one
	s = SolveTwoBone(hip, knee, ankle, down, Vec3{ 0, 0, -5 });
	VALIDATE(s.isInReach);
	VALIDATE(NearlyEqual3(s.end, down, 1.0e-4f));
	ValidateLimbLengths(s, hip, 0.5f, 0.45f);

	// Degenerate bones do not blow up
	s = SolveTwoBone(hip, hip, ankle, target, pole);
	VALIDATE(!s.isInReach);

	printf("IK two bone solver: passed (reach, out of reach, folded, zero distance, pole side, lengths)\n");
}

void TestStepFloor()
{
	using namespace IK;

	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	FloorHit sample;
	VALIDATE(floor->IsEmpty());
	VALIDATE(!floor->TryGetFloor(Vec3{ 0, 0, 10 }, Metres{ 0 }, Metres{ 100 }, OUT sample));

	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	floor->AddStep(0.0f, -1.0f, 1.0f, 1.0f, 0.2f);
	floor->AddStep(0.5f, -1.0f, 0.2f, 1.0f, 0.4f); // corners in any order

	VALIDATE(floor->TryGetFloor(Vec3{ -0.5f, 0, 1 }, Metres{ 0 }, Metres{ 100 }, OUT sample) && NearlyEqual(sample.height, 0, 1.0e-6f));
	VALIDATE(!floor->TryGetFloor(Vec3{ -0.5f, 0, 1 }, Metres{ 0.1f }, Metres{ 0.5f }, OUT sample)); // the ground is 1 m down, beyond searchDown
	VALIDATE(floor->TryGetFloor(Vec3{ 0.3f, 0, 0.1f }, Metres{ 0.1f }, Metres{ 0.5f }, OUT sample) && NearlyEqual(sample.height, 0.2f, 1.0e-6f)); // up 0.1 reaches the 0.2 step, not the 0.4 one
	VALIDATE(floor->TryGetFloor(Vec3{ 0.1f, 0, 1 }, Metres{ 0 }, Metres{ 100 }, OUT sample) && NearlyEqual(sample.height, 0.2f, 1.0e-6f));
	VALIDATE(floor->TryGetFloor(Vec3{ 0.3f, 0, 1 }, Metres{ 0 }, Metres{ 100 }, OUT sample) && NearlyEqual(sample.height, 0.4f, 1.0e-6f));
	VALIDATE(floor->TryGetFloor(Vec3{ 0.3f, 0, 0.3f }, Metres{ 0 }, Metres{ 100 }, OUT sample) && NearlyEqual(sample.height, 0.2f, 1.0e-6f)); // the 0.4 step is above zTop

	// A slope rising along +X by 0.1 per metre
	floor->Clear();
	floor->SetPlane(0, Vec3{ -0.1f, 0, 1 });
	VALIDATE(floor->TryGetFloor(Vec3{ 2, 5, 10 }, Metres{ 0 }, Metres{ 100 }, OUT sample) && NearlyEqual(sample.height, 0.2f, 1.0e-5f));
	VALIDATE(sample.normal.x < 0 && sample.normal.z > 0.99f);

	bool threw = false;
	try { floor->SetPlane(0, Vec3{ 1, 0, 0 }); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { floor->AddStep(0, 0, 0, 1, 0); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	printf("IK step floor: passed\n");
}

// A small biped with identity bind rotations, facing +Y: hips 1 m up, 0.5 m thighs, 0.45 m calves, ankles 5 cm up, a neck and head 0.6 m above the hips
struct IKBiped
{
	Geometry::Bone bones[14];

	IKBiped()
	{
		bones[0] = MakeBone(0, -1, "root", Vec3{ 0, 0, 0 });
		bones[1] = MakeBone(1, 0, "pelvis", Vec3{ 0, 0, 1 });
		bones[2] = MakeBone(2, 1, "thigh_l", Vec3{ 0.1f, 0, 0 });
		bones[3] = MakeBone(3, 2, "calf_l", Vec3{ 0, 0, -0.5f });
		bones[4] = MakeBone(4, 3, "foot_l", Vec3{ 0, 0, -0.45f });
		bones[5] = MakeBone(5, 4, "ball_l", Vec3{ 0, 0.12f, -0.04f });
		bones[6] = MakeBone(6, 1, "thigh_r", Vec3{ -0.1f, 0, 0 });
		bones[7] = MakeBone(7, 6, "calf_r", Vec3{ 0, 0, -0.5f });
		bones[8] = MakeBone(8, 7, "foot_r", Vec3{ 0, 0, -0.45f });
		bones[9] = MakeBone(9, 8, "ball_r", Vec3{ 0, 0.12f, -0.04f });
		bones[10] = MakeBone(10, 1, "spine_01", Vec3{ 0, 0, 0.3f });
		bones[11] = MakeBone(11, 10, "neck_01", Vec3{ 0, 0, 0.2f });
		bones[12] = MakeBone(12, 11, "neck_02", Vec3{ 0, 0, 0.05f });
		bones[13] = MakeBone(13, 12, "head", Vec3{ 0, 0, 0.05f });
	}

	ArrayInternal<Geometry::Bone> Array() { return ArrayInternal<Geometry::Bone>{ bones, 14 }; }
};

Vec3 BonePosition(const Skinning::ISkeletonPose& pose, const Matrix4x4& model, int32 bone)
{
	return Apply(model, pose.GetBoneWorld(bone).GetPosition());
}

// The head's forward in world space. The biped's bind rotations are the identity, so a bone's forward is its +Y
Vec3 BipedHeadForward(const Skinning::ISkeletonPose& pose, const Matrix4x4& model)
{
	return Rotate3(model * pose.GetBoneWorld(13), Vec3{ 0, 1, 0 });
}

// Limb targets and grips ease at the rates of the hand settings, which 0 makes instant, so one solve settles
void InstantHands(IK::IDollRig& rig)
{
	IK::HandSettings hs = rig.Limbs().GetHandSettings();
	hs.limbBlendRate = 0;
	hs.gripBlendRate = 0;
	rig.Limbs().SetHandSettings(hs);
}

void TestFootPlanting()
{
	using namespace IK;
	using namespace Skinning;

	IKBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());

	// The rig knows no bone names: without legs foot IK is refused, and the forward is +Y
	VALIDATE(Throws([&]() { rig->Feet().EnableFootIK(true); }));
	VALIDATE(NearlyEqual3(rig->ModelForward(), Vec3{ 0, 1, 0 }, 1.0e-5f));

	// Given the legs, the forward is guessed from each ankle to its children, the balls of the feet
	rig->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
	VALIDATE(NearlyEqual3(rig->ModelForward(), Vec3{ 0, 1, 0 }, 1.0e-5f)); // from foot to ball

	FootSettings fs;
	fs.rate = 0; // instant, so one solve settles
	fs.blendRate = 0;
	rig->Feet().SetFootSettings(fs);
	rig->Feet().EnableFootIK(true);

	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	floor->AddStep(0.0f, -1.0f, 1.0f, 1.0f, 0.15f); // under the left foot only, at x = 0.1

	// Standing on the ground, the left foot steps up 15 cm, the pelvis stays
	Matrix4x4 model = Matrix4x4::Identity();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{ floor });
	VALIDATE(NearlyEqual(BonePosition(*pose, model, 4).z, 0.2f, 2.0e-3f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, 8).z, 0.05f, 2.0e-3f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, 1).z, 1.0f, 1.0e-4f));
	VALIDATE(NearlyEqual(rig->LastReport().pelvisOffset, 0, 1.0e-5f));

	// Placed on the step (z = 0.15, turned to face -X, moved), the right foot is over the lower ground: the pelvis drops 15 cm and the right leg reaches down, the left knee bends forward
	pose->ClearIKCorrections();
	model = Matrix4x4::Translate(Vec3{ 3, 4, 0.15f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 90 });
	Vec3 leftAnkleWorld = BonePosition(*pose, model, 4);
	Vec3 rightAnkleWorld = BonePosition(*pose, model, 8);
	floor->Clear();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	// The model turns +X to +Y, so the left foot (model x = 0.1) is at world y = 4.1 and the right at y = 3.9
	floor->AddStep(2.0f, 4.0f, 4.0f, 5.0f, 0.15f);

	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{ floor });
	Vec3 pelvisWorld = BonePosition(*pose, model, 1);
	VALIDATE(NearlyEqual(pelvisWorld.z, 1.0f, 2.0e-3f)); // 1.15 - 0.15
	VALIDATE(NearlyEqual(rig->LastReport().pelvisOffset, -0.15f, 1.0e-3f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, 4).z, leftAnkleWorld.z, 2.0e-3f)); // stays on the step
	VALIDATE(NearlyEqual(BonePosition(*pose, model, 8).z, rightAnkleWorld.z - 0.15f, 2.0e-3f)); // on the ground
	VALIDATE(NearlyEqual(BonePosition(*pose, model, 4).x, leftAnkleWorld.x, 2.0e-3f) && NearlyEqual(BonePosition(*pose, model, 4).y, leftAnkleWorld.y, 2.0e-3f));

	// Lengths are kept
	Vec3 hipL = BonePosition(*pose, model, 2), kneeL = BonePosition(*pose, model, 3), ankleL = BonePosition(*pose, model, 4);
	VALIDATE(NearlyEqual(Length(kneeL - hipL), 0.5f, 1.0e-4f) && NearlyEqual(Length(ankleL - kneeL), 0.45f, 1.0e-4f));

	// The left knee bent forward, which is world -X for this model
	Vec3 worldForward = Rotate3(model, Vec3{ 0, 1, 0 });
	VALIDATE(Dot(kneeL - (hipL + ankleL) * 0.5f, worldForward) > 0.05f);

	// The feet keep the animated orientation on a flat floor
	VALIDATE(AngleBetweenDegrees(Rotate3(pose->GetBoneWorld(4), Vec3{ 0, 1, 0 }), Vec3{ 0, 1, 0 }) < 0.01f);
	VALIDATE(rig->LastReport().limbsOutOfReach == 0);

	// A slope of 10 degrees tilts the feet to it
	pose->ClearIKCorrections();
	floor->Clear();
	float slope = 10.0f * DEGREES_TO_RADIANS_QUOTIENT();
	floor->SetPlane(0.15f, Vec3{ -sinf(slope), 0, cosf(slope) });
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{ floor });
	Vec3 soleUp = Rotate3(model * pose->GetBoneWorld(4), Vec3{ 0, 0, 1 });
	VALIDATE(AngleBetweenDegrees(soleUp, Vec3{ -sinf(slope), 0, cosf(slope) }) < 0.1f);

	// The weight eases in: with a blend rate, the first solve moves only part of the way
	fs.blendRate = 4;
	rig->Feet().SetFootSettings(fs);
	rig->Feet().EnableFootIK(false);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 10.0f, DollSurroundings{ floor }); // eases out to 0
	VALIDATE(rig->LastReport().footWeight == 0);
	rig->Feet().EnableFootIK(true);
	pose->ClearIKCorrections();
	floor->Clear();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	floor->AddStep(2.0f, 4.0f, 4.0f, 5.0f, 0.15f);
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{ floor });
	float w = rig->LastReport().footWeight;
	VALIDATE(NearlyEqual(w, 1.0f - expf(-4.0f / 60.0f), 1.0e-4f));
	VALIDATE(NearlyEqual(rig->LastReport().pelvisOffset, -0.15f * w, 1.0e-4f));

	printf("IK foot planting: passed (step up, pelvis drop %.3f m, slope tilt, easing)\n", 0.15f);
}

void TestLookAt()
{
	using namespace IK;
	using namespace Skinning;

	IKBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());

	// The rig knows no bone names, so looking at anything before the look-at bones are given is an error, not a silent no-op
	VALIDATE(Throws([&]() { rig->LookAt().SetLookAt(Vec3{ 0, 5, 1 }, 1.0f); }));
	rig->LookAt().SetLookAtBones("neck_01 neck_02 head", "");

	LookAtSettings ls;
	ls.turnRate = 0;
	ls.blendRate = 0;
	rig->LookAt().SetLookAtSettings(ls);
	InstantHands(*rig);

	Matrix4x4 model = Matrix4x4::Translate(Vec3{ -2, 1, 0.5f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ -30 });
	Vec3 head = BonePosition(*pose, model, 13);
	Vec3 worldForward = Rotate3(model, Vec3{ 0, 1, 0 });
	Vec3 worldLeft = Rotate3(model, Vec3{ -1, 0, 0 });
	Vec3 up{ 0, 0, 1 };

	// Within the limits the head looks at the target
	Vec3 target = head + worldForward * 2.0f + worldLeft * 1.0f + up * 0.5f;
	rig->LookAt().SetLookAt(target, 1.0f);
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	VALIDATE(AngleBetweenDegrees(BipedHeadForward(*pose, model), target - head) < 0.5f);
	VALIDATE(rig->LastReport().lookWeight == 1.0f);

	// The neck bones share the turn: each turns, and the head origin stays near the neck
	Matrix4x4 neck1;
	VALIDATE(pose->TryGetIKCorrection(11, OUT neck1) && !IsNearlyIdentity(neck1, 1.0e-3f));
	Matrix4x4 neck2;
	VALIDATE(pose->TryGetIKCorrection(12, OUT neck2) && !IsNearlyIdentity(neck2, 1.0e-3f));

	// Behind to the left: the yaw is clamped to 70 degrees
	pose->ClearIKCorrections();
	target = head - worldForward * 2.0f + worldLeft * 1.0f;
	rig->LookAt().SetLookAt(target, 1.0f);
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	YawPitch yp = GetYawPitch(BipedHeadForward(*pose, model), worldForward);
	VALIDATE(NearlyEqual(yp.yaw, 70.0f, 0.5f) && NearlyEqual(yp.pitch, 0, 0.5f));

	// Far up to the right: yaw -45, pitch clamped to 35
	pose->ClearIKCorrections();
	target = head + worldForward * 1.0f - worldLeft * 1.0f + up * 5.0f;
	rig->LookAt().SetLookAt(target, 1.0f);
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	yp = GetYawPitch(BipedHeadForward(*pose, model), worldForward);
	VALIDATE(NearlyEqual(yp.yaw, -45.0f, 0.5f) && NearlyEqual(yp.pitch, 35.0f, 0.5f));

	// Down: clamped to -45
	pose->ClearIKCorrections();
	target = head + worldForward * 0.2f - up * 5.0f;
	rig->LookAt().SetLookAt(target, 1.0f);
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	yp = GetYawPitch(BipedHeadForward(*pose, model), worldForward);
	VALIDATE(NearlyEqual(yp.yaw, 0, 0.5f) && NearlyEqual(yp.pitch, -45.0f, 0.5f));

	// Half weight turns half way
	pose->ClearIKCorrections();
	target = head + worldForward * 1.0f + worldLeft * 1.0f; // yaw 45
	rig->LookAt().SetLookAt(target, 0.5f);
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	yp = GetYawPitch(BipedHeadForward(*pose, model), worldForward);
	VALIDATE(NearlyEqual(yp.yaw, 22.5f, 0.5f));

	// Smoothing: from settled at yaw 45, a jump to yaw -45 moves the fraction 1 - exp(-8/60) of the way in one frame of 1/60 s
	ls.turnRate = 8;
	rig->LookAt().SetLookAtSettings(ls);
	rig->LookAt().SetLookAt(target, 1.0f);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	target = head + worldForward * 1.0f - worldLeft * 1.0f; // yaw -45
	rig->LookAt().SetLookAt(target, 1.0f);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	yp = GetYawPitch(BipedHeadForward(*pose, model), worldForward);
	float expected = 45.0f - 90.0f * (1.0f - expf(-8.0f / 60.0f));
	VALIDATE(NearlyEqual(yp.yaw, expected, 0.5f));

	// ClearLookAt with an instant blend returns the head to the animation
	rig->LookAt().ClearLookAt();
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	VALIDATE(!rig->IsActive());
	VALIDATE(!pose->HasIKCorrections());
	VALIDATE(AngleBetweenDegrees(BipedHeadForward(*pose, model), worldForward) < 0.01f);

	// Bad bone names and chains throw
	bool threw = false;
	try { rig->LookAt().SetLookAtBones("neck_01 nose", ""); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->LookAt().SetLookAtBones("head neck_01", ""); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->Feet().SetFootBones("thigh_l calf_r foot_l", "thigh_r calf_r foot_r", "pelvis"); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->Limbs().SetLimbTarget("thigh_l calf_l", Vec3{ 0,0,0 }, Vec3{ 0,1,0 }, 1); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	// A limb target: the right ankle reaches a world point
	rig->Limbs().SetLimbTarget("thigh_r calf_r foot_r", Apply(model, Vec3{ -0.1f, 0.4f, 0.4f }), Apply(model, Vec3{ -0.1f, 2, 0.5f }), 1.0f);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, 8), Apply(model, Vec3{ -0.1f, 0.4f, 0.4f }), 1.0e-3f));
	VALIDATE(rig->LastReport().limbsSolved == 1 && rig->LastReport().limbsOutOfReach == 0);

	// A appendage skeleton with the same bones, in another order, gets the same pose through CopyIKCorrections
	Geometry::Bone appendageBones[4] = { biped.bones[0], biped.bones[1], biped.bones[10], biped.bones[11] };
	appendageBones[2].parentBoneId = 1; appendageBones[2].boneId = 2;
	appendageBones[3].parentBoneId = 2; appendageBones[3].boneId = 3;
	AutoFree<ISkeletonPose> appendage = CreateSkeletonPose(ArrayInternal<Geometry::Bone>{ appendageBones, 4 });
	int32 map[4];
	VALIDATE(MapBonesByName(biped.Array(), ArrayInternal<Geometry::Bone>{ appendageBones, 4 }, map, 4) == 4);
	VALIDATE(map[2] == 10 && map[3] == 11);

	rig->Limbs().ClearLimbTarget("thigh_r calf_r foot_r");
	rig->LookAt().SetLookAt(head + worldForward + worldLeft, 1.0f);
	ls.turnRate = 0;
	rig->LookAt().SetLookAtSettings(ls);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	CopyIKCorrections(*pose, *appendage, ArrayInternal<int32>{ map, 4 });
	VALIDATE(NearlyEqual3(Rotate3(appendage->GetBoneWorld(3), Vec3{ 0, 1, 0 }), Rotate3(pose->GetBoneWorld(11), Vec3{ 0, 1, 0 }), 1.0e-5f));
	VALIDATE(NearlyEqual3(appendage->GetBoneWorld(3).GetPosition(), pose->GetBoneWorld(11).GetPosition(), 1.0e-5f));

	printf("IK look-at: passed (aim, yaw and pitch clamps, weight, smoothing, clear, bad bones, limb target, appendage)\n");
}

// The Face and Hair of MarySue follow her Body with FollowLeaderPose. The Face's lower spine is bound with other bone lengths than the Body's, but from spine_04 up the bind poses agree, and that is where the neck seam is
void TestFollowLeaderPoseOnDoll(const IDollModel& doll)
{
	using namespace IK;
	using namespace Skinning;

	const Geometry::ISubModel& body = doll.GetSubModel(0);
	AutoFree<ISkeletonPose> bodyPose = CreateSkeletonPose(body.GetBoneArray());

	for (int32 s = 1; s < doll.SubModelCount(); s++)
	{
		const Geometry::ISubModel& appendage = doll.GetSubModel(s);
		AutoFree<ISkeletonPose> appendagePose = CreateSkeletonPose(appendage.GetBoneArray());
		std::vector<int32> map(appendage.GetBoneArray().nElements);
		int32 shared = MapBonesByName(body.GetBoneArray(), appendage.GetBoneArray(), map.data(), (int32)map.size());
		VALIDATE(shared > 0);

		// At rest the appendage's skinning matrices are the identity
		bodyPose->ResetPose();
		bodyPose->ClearIKCorrections();
		FollowLeaderPose(*bodyPose, *appendagePose, { map.data(), map.size() });
		float restGap = 0;
		for (int32 i = 0; i < appendagePose->BoneCount(); i++)
		{
			Vec3 p = appendagePose->BindOrigin(i);
			float gap = Length(Apply(appendagePose->GetSkinMatrix(i), p) - p);
			if (gap > restGap) restGap = gap;
		}
		VALIDATE(restGap < 1.0e-5f);

		// A stride: the pelvis tilts and rolls, the spine bends and twists, and IK turns the lower spine and the neck
		cstr bentBones[] = { "pelvis", "spine_01", "spine_03" };
		Matrix4x4 bends[] = { Euler(0, 12, 8), Euler(10, 0, 0), Euler(0, 0, 6) };
		for (int k = 0; k < 3; k++)
		{
			int32 b = body.GetBoneIndex(bentBones[k]);
			VALIDATE(b >= 0);
			bodyPose->SetRotation(b, bends[k]);
		}
		bodyPose->SetIKCorrection(body.GetBoneIndex("spine_02"), Euler(8, 0, 0));
		bodyPose->SetIKCorrection(body.GetBoneIndex("neck_01"), Euler(0, 0, 20));

		appendagePose->ClearIKCorrections();
		FollowLeaderPose(*bodyPose, *appendagePose, { map.data(), map.size() });

		// Every shared bone skins as the Body's does
		float skinGap = 0;
		for (int32 i = 0; i < appendagePose->BoneCount(); i++)
		{
			if (map[i] < 0) continue;
			Vec3 p = appendagePose->BindOrigin(i);
			float gap = Length(Apply(appendagePose->GetSkinMatrix(i), p) - Apply(bodyPose->GetSkinMatrix(map[i]), p));
			if (gap > skinGap) skinGap = gap;
		}
		VALIDATE(skinGap < 1.0e-5f);

		// The bones of the seam are where the Body's are, to 0.01 mm
		float boneGap = 0;
		int32 seamBones = 0;
		for (cstr name : { "spine_04", "spine_05", "neck_01", "neck_02", "head", "clavicle_l", "clavicle_r" })
		{
			int32 f = appendage.GetBoneIndex(name);
			int32 b = body.GetBoneIndex(name);
			if (f < 0 || b < 0) continue;
			seamBones++;
			float gap = Length(appendagePose->GetBoneWorld(f).GetPosition() - bodyPose->GetBoneWorld(b).GetPosition());
			if (gap > boneGap) boneGap = gap;
		}
		VALIDATE(seamBones > 0);
		VALIDATE(boneGap < 1.0e-5f);

		printf("Follow leader pose on %s: %d bones shared with %s, rest gap %.6f mm, posed skin gap %.6f mm, %d seam bones within %.6f mm\n",
			appendage.Name(), shared, body.Name(), restGap * 1000.0f, skinGap * 1000.0f, seamBones, boneGap * 1000.0f);
	}
}

// Foot planting and look-at on MarySue: the defaults find her bones, she faces the way her feet point, and the Face and Hair follow the Body
// The rotation of a rigid matrix, without its translation
Matrix4x4 RotationOnly(const Matrix4x4& m)
{
	Matrix4x4 r = m;
	r.SetPosition(Vec3{ 0, 0, 0 });
	r.row3 = Vec4{ 0, 0, 0, 1 };
	return r;
}

// The angle between two rotations, degrees
float RotationErrorDegrees(const Matrix4x4& a, const Matrix4x4& b)
{
	Vec3 axis;
	return Degrees(Radians{ IK::RotationAngle(RotationOnly(a) * TransposeMatrix(RotationOnly(b)), OUT axis) });
}

Matrix4x4 AboutAxisDegrees(Vec3 axis, float degrees)
{
	return IK::RotationAboutAxis(axis, Radians(Degrees{ degrees }));
}

void TestHandRotations()
{
	using namespace IK;

	// RotationAngle inverts RotationAboutAxis
	Vec3 axis;
	Vec3 n = Normalize(Vec3{ 1, -2, 0.5f });
	float angle = RotationAngle(RotationAboutAxis(n, 1.2f), OUT axis);
	VALIDATE(NearlyEqual(angle, 1.2f, 1.0e-4f) && NearlyEqual3(axis, n, 1.0e-4f));
	angle = RotationAngle(RotationAboutAxis(n, -0.7f), OUT axis);
	VALIDATE(NearlyEqual(angle, 0.7f, 1.0e-4f) && NearlyEqual3(axis, n * -1.0f, 1.0e-4f));
	VALIDATE(RotationAngle(Matrix4x4::Identity(), OUT axis) == 0);

	// ClampRotation cuts the angle and keeps the axis
	VALIDATE(RotationErrorDegrees(ClampRotation(AboutAxisDegrees(n, 100), Radians(Degrees{ 70 })), AboutAxisDegrees(n, 70)) < 0.01f);
	VALIDATE(RotationErrorDegrees(ClampRotation(AboutAxisDegrees(n, 50), Radians(Degrees{ 70 })), AboutAxisDegrees(n, 50)) < 0.01f);

	// TwistAbout finds the twist of swing * twist
	Vec3 z{ 0, 0, 1 };
	Matrix4x4 swingTwist = AboutAxisDegrees(Vec3{ 1, 0, 0 }, 35) * AboutAxisDegrees(z, 50);
	VALIDATE(NearlyEqual(Degrees(Radians{ TwistAbout(swingTwist, z) }), 50.0f, 0.01f));
	VALIDATE(NearlyEqual(Degrees(Radians{ TwistAbout(swingTwist, z * -1.0f) }), -50.0f, 0.01f));
	VALIDATE(NearlyEqual(TwistAbout(AboutAxisDegrees(Vec3{ 0, 1, 0 }, 80), z), 0, 1.0e-5f));

	// TryMakeFrame builds a right handed frame and refuses parallel or bad vectors
	Matrix4x4 frame;
	VALIDATE(TryMakeFrame(Vec3{ 2, 0, 0 }, Vec3{ 1, 3, 0 }, OUT frame));
	VALIDATE(RotationErrorDegrees(frame, Matrix4x4::Identity()) < 0.01f);
	VALIDATE(!TryMakeFrame(Vec3{ 1, 0, 0 }, Vec3{ -2, 0, 0 }, OUT frame));
	VALIDATE(!TryMakeFrame(Vec3{ 0, 0, 0 }, Vec3{ 0, 1, 0 }, OUT frame));
	VALIDATE(!TryMakeFrame(Vec3{ 1, 0, NAN }, Vec3{ 0, 1, 0 }, OUT frame));

	printf("IK hand rotations: passed (angle, clamp, twist, frame)\n");
}

// An arm hanging from a shoulder 1.5 m up, with identity bind rotations, so the doll faces +Y: a hand with index and middle fingers bent towards +Y about +X, a straight pinky, and a thumb that bends another way
struct IKArm
{
	enum { BONE_COUNT = 20 };
	Geometry::Bone bones[BONE_COUNT];

	IKArm()
	{
		bones[0] = MakeBone(0, -1, "root", Vec3{ 0, 0, 0 });
		bones[1] = MakeBone(1, 0, "upperarm_r", Vec3{ 0, 0, 1.5f });
		bones[2] = MakeBone(2, 1, "lowerarm_r", Vec3{ 0, 0, -0.3f });
		bones[3] = MakeBone(3, 2, "hand_r", Vec3{ 0, 0, -0.25f });
		bones[4] = MakeBone(4, 3, "index_metacarpal_r", Vec3{ 0.02f, 0, -0.03f });
		bones[5] = MakeBone(5, 4, "index_01_r", Vec3{ 0, 0, -0.06f });
		bones[6] = MakeBone(6, 5, "index_02_r", Vec3{ 0, 0.01f, -0.04f });
		bones[7] = MakeBone(7, 6, "index_03_r", Vec3{ 0, 0.015f, -0.025f });
		bones[8] = MakeBone(8, 7, "index_tip_r", Vec3{ 0, 0.015f, -0.02f });
		bones[9] = MakeBone(9, 3, "middle_metacarpal_r", Vec3{ 0, 0, -0.03f });
		bones[10] = MakeBone(10, 9, "middle_01_r", Vec3{ 0, 0, -0.06f });
		bones[11] = MakeBone(11, 10, "middle_02_r", Vec3{ 0, 0.01f, -0.04f });
		bones[12] = MakeBone(12, 11, "middle_03_r", Vec3{ 0, 0.015f, -0.025f });
		bones[13] = MakeBone(13, 3, "thumb_01_r", Vec3{ 0.03f, 0.01f, -0.01f });
		bones[14] = MakeBone(14, 13, "thumb_02_r", Vec3{ 0.02f, 0, -0.02f });
		bones[15] = MakeBone(15, 14, "thumb_03_r", Vec3{ 0.01f, 0, -0.02f });
		bones[16] = MakeBone(16, 3, "pinky_metacarpal_r", Vec3{ -0.02f, 0, -0.03f });
		bones[17] = MakeBone(17, 16, "pinky_01_r", Vec3{ 0, 0, -0.05f });
		bones[18] = MakeBone(18, 17, "pinky_02_r", Vec3{ 0, 0, -0.03f });
		bones[19] = MakeBone(19, 18, "pinky_03_r", Vec3{ 0, 0, -0.02f });
	}

	ArrayInternal<Geometry::Bone> Array() { return ArrayInternal<Geometry::Bone>{ bones, BONE_COUNT }; }
};

// The rotation of bone k relative to its parent, as posed, in model space
Matrix4x4 RelativeRotation(const Skinning::ISkeletonPose& pose, int32 parent, int32 k)
{
	return TransposeMatrix(RotationOnly(pose.GetBoneWorld(parent))) * RotationOnly(pose.GetBoneWorld(k));
}

void TestHandOrientation()
{
	using namespace IK;
	using namespace Skinning;

	IKArm arm;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(arm.Array());
	AutoFree<IDollRig> rig = CreateDollRig(arm.Array());

	LookAtSettings ls;
	ls.blendRate = 0; // limb and hand weights ease at the look-at blend rate, so they are instant
	rig->LookAt().SetLookAtSettings(ls);
	InstantHands(*rig);

	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 2, -1, 0.5f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 30 });
	cstr chain = "upperarm_r lowerarm_r hand_r";
	const int32 HAND = 3, FOREARM = 2;

	// The hand's own frame at the bind pose: the fingers point to the mean of its descendants, and the palm faces the way the index and middle fingers bend, about +X, so it faces +Y. The thumb bends another way and the pinky is straight, so neither counts
	Vec3 handOrigin = pose->BindOrigin(HAND);
	Vec3 sum{ 0, 0, 0 };
	for (int32 i = 4; i < IKArm::BONE_COUNT; i++) sum += pose->BindOrigin(i);
	Vec3 fingersBind = Normalize(sum * (1.0f / (IKArm::BONE_COUNT - 4)) - handOrigin);
	Vec3 palmBind = Normalize(Cross(Vec3{ 1, 0, 0 }, fingersBind));
	VALIDATE(palmBind.y > 0.9f);

	Vec3 handWorldBefore = BonePosition(*pose, model, HAND);

	// Turns the bind frame of the hand by q, in model space, and asks for that in world space
	auto setTarget = [&](const Matrix4x4& q, float weight)
	{
		rig->Limbs().SetLimbEndOrientation(chain, Rotate3(model, Rotate3(q, fingersBind)), Rotate3(model, Rotate3(q, palmBind)), weight);
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	};

	// Within the cone, with no roll about the forearm: the hand reaches the orientation exactly, and stays where it was. The forearm does not move
	Matrix4x4 q = AboutAxisDegrees(Vec3{ 1, 0, 0 }, 40);
	setTarget(q, 1.0f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), q) < 0.05f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(FOREARM), Matrix4x4::Identity()) < 0.05f);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), handWorldBefore, 1.0e-5f));
	VALIDATE(rig->LastReport().endsOriented == 1 && rig->LastReport().endsClamped == 0 && rig->LastReport().limbsSolved == 0);

	// Half weight turns half way
	setTarget(q, 0.5f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), AboutAxisDegrees(Vec3{ 1, 0, 0 }, 20)) < 0.05f);

	// Beyond the cone the swing is clamped to the wrist limit about the same axis, and the hand stays put
	setTarget(AboutAxisDegrees(Vec3{ 1, 0, 0 }, 100), 1.0f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), AboutAxisDegrees(Vec3{ 1, 0, 0 }, 70)) < 0.05f);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), handWorldBefore, 1.0e-5f));
	VALIDATE(rig->LastReport().endsClamped == 1);

	// A narrower cone from the settings
	HandSettings hs = rig->Limbs().GetHandSettings();
	hs.maxWristSwing = 30;
	rig->Limbs().SetHandSettings(hs);
	setTarget(AboutAxisDegrees(Vec3{ 1, 0, 0 }, 40), 1.0f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), AboutAxisDegrees(Vec3{ 1, 0, 0 }, 30)) < 0.05f);
	hs.maxWristSwing = 70;
	rig->Limbs().SetHandSettings(hs);

	// A roll about the forearm goes to the forearm, and the wrist stays neutral
	Vec3 z{ 0, 0, 1 };
	setTarget(AboutAxisDegrees(z, 60), 1.0f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), AboutAxisDegrees(z, 60)) < 0.05f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(FOREARM), AboutAxisDegrees(z, 60)) < 0.05f);
	VALIDATE(RotationErrorDegrees(RelativeRotation(*pose, FOREARM, HAND), Matrix4x4::Identity()) < 0.05f);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), handWorldBefore, 1.0e-5f));
	VALIDATE(rig->LastReport().endsClamped == 0);

	// A roll beyond the forearm limit: the forearm twists 90 degrees and the wrist takes the other 30, within its cone, so the hand still gets there
	setTarget(AboutAxisDegrees(z, 120), 1.0f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(FOREARM), AboutAxisDegrees(z, 90)) < 0.05f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), AboutAxisDegrees(z, 120)) < 0.05f);
	VALIDATE(rig->LastReport().endsClamped == 1);

	// With a limb target: the hand reaches the point, then turns
	Vec3 point = handOrigin + Vec3{ 0, 0.1f, 0.1f };
	rig->Limbs().SetLimbTarget(chain, Apply(model, point), Apply(model, Vec3{ 0, 1, 1.2f }), 1.0f);
	setTarget(q, 1.0f);
	const RigReport& r = rig->LastReport();
	VALIDATE(r.limbsSolved == 1 && r.limbsOutOfReach == 0 && r.endsOriented == 1);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), Apply(model, point), 1.0e-3f));
	float limbError = RotationErrorDegrees(pose->GetBoneWorld(HAND), q);
	printf("IK hand orientation with a limb target: %.4f degrees from the target, %d clamped\n", limbError, r.endsClamped);
	VALIDATE(r.endsClamped == 1 || limbError < 0.05f);

	// An end offset puts that point of the hand, near the palm centre, on the target instead of the wrist. Alone, the hand rides the forearm
	Vec3 palmCentre{ 0.0f, 0.02f, -0.06f };
	rig->Limbs().SetLimbEndOrientation(chain, Vec3{ 1, 0, 0 }, Vec3{ 0, 1, 0 }, 0);
	rig->Limbs().SetLimbEndOffset(chain, palmCentre);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{}); // eases the orientation out at once
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	auto effector = [&]() { return Apply(model, pose->GetBoneWorld(HAND).GetPosition() + Rotate3(pose->GetBoneWorld(HAND), palmCentre)); };
	float offsetError = Length(effector() - Apply(model, point));
	printf("IK hand end offset, no orientation: effector %.6f m from the target, %d ends turned\n", offsetError, rig->LastReport().endsOriented);
	VALIDATE(rig->LastReport().endsOriented == 0 && rig->LastReport().limbsOutOfReach == 0);
	VALIDATE(offsetError < 1.0e-3f);
	VALIDATE(Length(BonePosition(*pose, model, HAND) - Apply(model, point)) > 0.05f); // the wrist is not on the target

	// With an orientation: the point lands on the target and the hand has the orientation
	Matrix4x4 q20 = AboutAxisDegrees(Vec3{ 1, 0, 0 }, 20);
	setTarget(q20, 1.0f);
	offsetError = Length(effector() - Apply(model, point));
	float offsetTurnError = RotationErrorDegrees(pose->GetBoneWorld(HAND), q20);
	printf("IK hand end offset with orientation: effector %.6f m from the target, %.4f degrees from the orientation, %d clamped\n", offsetError, offsetTurnError, rig->LastReport().endsClamped);
	VALIDATE(rig->LastReport().endsClamped == 0);
	VALIDATE(offsetError < 1.0e-3f && offsetTurnError < 0.05f);

	// Back to zero offset: the wrist goes on the target again
	rig->Limbs().SetLimbEndOffset(chain, Vec3{ 0, 0, 0 });
	setTarget(q, 1.0f);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), Apply(model, point), 1.0e-3f));

	// ClearLimbTarget clears the orientation too, and the arm returns to the animation
	rig->Limbs().ClearLimbTarget(chain);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	VALIDATE(!rig->IsActive());
	VALIDATE(!pose->HasIKCorrections());

	// Bad input throws
	bool threw = false;
	try { rig->Limbs().SetLimbEndOrientation(chain, Vec3{ 1, 0, 0 }, Vec3{ 2, 0, 0 }, 1); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->Limbs().SetLimbEndOrientation(chain, Vec3{ 1, 0, 0 }, Vec3{ 0, NAN, 0 }, 1); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->Limbs().SetLimbEndOrientation("upperarm_r hand_r lowerarm_r", Vec3{ 1, 0, 0 }, Vec3{ 0, 1, 0 }, 1); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->Limbs().SetLimbEndOffset(chain, Vec3{ 0, NAN, 0 }); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	threw = false;
	try { rig->Limbs().SetLimbEndOffset(chain, Vec3{ 0, 2, 0 }); }
	catch (IException&) { threw = true; }
	VALIDATE(threw);

	printf("IK hand orientation: passed (in cone, weight, cone clamp, settings, forearm roll, roll clamp, with limb target, end offset, clear, bad input)\n");
}

void TestGrip()
{
	using namespace IK;
	using namespace Skinning;

	IKArm arm;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(arm.Array());
	AutoFree<IDollRig> rig = CreateDollRig(arm.Array());

	LookAtSettings ls;
	ls.blendRate = 0;
	rig->LookAt().SetLookAtSettings(ls);
	InstantHands(*rig);

	Matrix4x4 model = Matrix4x4::Translate(Vec3{ -3, 1, 0 }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ -75 });
	auto solve = [&]()
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	};

	// The pinky is straight at the bind pose, so it bends about the mean axis of the others, +X, as the index does
	cstr fingers = "index_01_r index_02_r index_03_r; pinky_01_r, pinky_02_r, pinky_03_r";

	// No curl is the animation
	rig->Grips().SetGrip(fingers, 0, 1.0f);
	solve();
	VALIDATE(rig->IsActive());
	VALIDATE(!pose->HasIKCorrections());
	VALIDATE(rig->LastReport().fingersCurled == 0);

	// Full curl bends each joint by its limit about +X: 80, 100 and 70 degrees by default
	Vec3 x{ 1, 0, 0 };
	rig->Grips().SetGrip(fingers, 1.0f, 1.0f);
	solve();
	VALIDATE(rig->LastReport().fingersCurled == 2);
	const int32 index[4] = { 4, 5, 6, 7 }, pinky[4] = { 16, 17, 18, 19 };
	const float limits[3] = { 80, 100, 70 };
	for (int32 j = 0; j < 3; j++)
	{
		float indexError = RotationErrorDegrees(RelativeRotation(*pose, index[j], index[j + 1]), AboutAxisDegrees(x, limits[j]));
		float pinkyError = RotationErrorDegrees(RelativeRotation(*pose, pinky[j], pinky[j + 1]), AboutAxisDegrees(x, limits[j]));
		VALIDATE(indexError < 0.05f && pinkyError < 0.05f);
	}

	// The first bone of the finger swings towards the palm, +Y, and the bones keep their lengths. The middle finger and the hand are untouched
	Vec3 firstBone = pose->GetBoneWorld(6).GetPosition() - pose->GetBoneWorld(5).GetPosition();
	VALIDATE(firstBone.y > 0.035f); // 0.01 at the bind pose
	VALIDATE(NearlyEqual(Length(pose->GetBoneWorld(6).GetPosition() - pose->GetBoneWorld(5).GetPosition()), Length(pose->BindOrigin(6) - pose->BindOrigin(5)), 1.0e-5f));
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(11), Matrix4x4::Identity()) < 0.01f);
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(3), Matrix4x4::Identity()) < 0.01f);

	// Half curl at half weight is a quarter of the limits
	rig->Grips().SetGrip(fingers, 0.5f, 0.5f);
	solve();
	VALIDATE(RotationErrorDegrees(RelativeRotation(*pose, 5, 6), AboutAxisDegrees(x, 25)) < 0.05f);

	// The limits come from the settings
	HandSettings hs = rig->Limbs().GetHandSettings();
	hs.maxCurl[1] = 45;
	rig->Limbs().SetHandSettings(hs);
	rig->Grips().SetGrip(fingers, 1.0f, 1.0f);
	solve();
	VALIDATE(RotationErrorDegrees(RelativeRotation(*pose, 5, 6), AboutAxisDegrees(x, 45)) < 0.05f);

	// The same chains, spaced another way, are the same grip
	rig->Grips().ClearGrip("index_01_r,index_02_r,index_03_r;pinky_01_r pinky_02_r pinky_03_r");
	solve();
	VALIDATE(!rig->IsActive());
	VALIDATE(!pose->HasIKCorrections());

	// Bad grips throw
	auto throws = [&](cstr chains, float curl)
	{
		try { rig->Grips().SetGrip(chains, curl, 1.0f); }
		catch (IException&) { return true; }
		return false;
	};

	VALIDATE(throws("pinky_01_r pinky_02_r pinky_03_r", 1)); // straight, so the bend is not known
	VALIDATE(throws("index_metacarpal_r index_01_r index_02_r index_03_r index_tip_r", 1)); // five bones
	VALIDATE(throws("index_02_r index_01_r", 1)); // not parent to child
	VALIDATE(throws("index_01_r index_nail_r", 1)); // no such bone
	VALIDATE(throws(" ; ", 1)); // no fingers
	VALIDATE(throws("index_01_r", NAN));

	printf("IK grip: passed (zero curl, full curl axes and angles, palm side, lengths, weight, settings, clear, bad grips)\n");
}

// The hand of MarySue: the frame the rig finds for her right hand, an orientation, and a grip of her right fingers
void TestHandsOnDoll(const Geometry::ISubModel& body)
{
	using namespace IK;
	using namespace Skinning;

	auto bones = body.GetBoneArray();
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);
	AutoFree<IDollRig> rig = CreateDollRig(bones);

	LookAtSettings ls;
	ls.blendRate = 0;
	rig->LookAt().SetLookAtSettings(ls);
	InstantHands(*rig);

	int32 hand = body.GetBoneIndex("hand_r");
	int32 lowerarm = body.GetBoneIndex("lowerarm_r");
	VALIDATE(hand > 0 && lowerarm > 0);

	Matrix4x4 model = Matrix4x4::Identity();
	Vec3 handBefore = pose->GetBoneWorld(hand).GetPosition();

	// Near the frame she has at the bind pose, from the bones by hand: fingers to the mean of the bones under hand_r, palm the way index to pinky bend
	Vec3 expectedFingers = Normalize(Vec3{ 0.624f, -0.323f, -0.712f });
	Vec3 expectedPalm = Normalize(Vec3{ -0.056f, 0.89f, -0.453f });
	cstr chain = "upperarm_r lowerarm_r hand_r";
	rig->Limbs().SetLimbEndOrientation(chain, expectedFingers, expectedPalm, 1.0f);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});

	// The rig's own fingers and palm at the bind pose are the targets carried back by the turn it made
	Matrix4x4 handNow = RotationOnly(pose->GetBoneWorld(hand));
	// The bind rotation of the hand is that of a fresh pose
	AutoFree<ISkeletonPose> bindPose = CreateSkeletonPose(bones);
	Matrix4x4 bindHand = RotationOnly(bindPose->GetBoneWorld(hand));
	Matrix4x4 bindToNow = handNow * TransposeMatrix(bindHand);
	Vec3 rigFingers = Rotate3(TransposeMatrix(bindToNow), expectedFingers);
	Vec3 rigPalm = Rotate3(TransposeMatrix(bindToNow), expectedPalm);
	const RigReport& r = rig->LastReport();
	float turnDegrees = RotationErrorDegrees(handNow, bindHand);
	printf("IK hands on %s: hand_r at (%.3f %.3f %.3f), the rig's fingers (%.3f %.3f %.3f) and palm (%.3f %.3f %.3f), turned %.2f degrees, %d clamped\n", body.Name(),
		handBefore.x, handBefore.y, handBefore.z, rigFingers.x, rigFingers.y, rigFingers.z, rigPalm.x, rigPalm.y, rigPalm.z, turnDegrees, r.endsClamped);
	VALIDATE(r.endsOriented == 1 && r.endsClamped == 0);
	VALIDATE(turnDegrees < 10.0f);
	VALIDATE(NearlyEqual3(pose->GetBoneWorld(hand).GetPosition(), handBefore, 1.0e-4f));

	// Gripping a vertical pole in front of her: fingers wrap horizontally across her front, palm forward (+X). The forearm takes the roll
	rig->Limbs().SetLimbEndOrientation(chain, Vec3{ 0, 1, 0 }, Vec3{ 1, 0, 0 }, 1.0f);
	rig->Grips().SetGrip("index_01_r index_02_r index_03_r; middle_01_r middle_02_r middle_03_r; ring_01_r ring_02_r ring_03_r; pinky_01_r pinky_02_r pinky_03_r", 0.8f, 1.0f);
	rig->Grips().SetGrip("thumb_01_r thumb_02_r thumb_03_r", 0.5f, 1.0f);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	printf("IK hands on %s: pole grip, %d ends turned, %d clamped, %d fingers curled, hand moved %.6f m\n", body.Name(), r.endsOriented, r.endsClamped, r.fingersCurled,
		Length(pose->GetBoneWorld(hand).GetPosition() - handBefore));
	VALIDATE(r.endsOriented == 1 && r.fingersCurled == 5);
	VALIDATE(NearlyEqual3(pose->GetBoneWorld(hand).GetPosition(), handBefore, 1.0e-4f));

	// The curled index tip is nearer the palm side than it was
	int32 indexTip = body.GetBoneIndex("index_03_r");
	int32 index1 = body.GetBoneIndex("index_01_r");
	VALIDATE(indexTip > 0 && index1 > 0);
	Vec3 palmNow = Rotate3(RotationOnly(pose->GetBoneWorld(hand)) * TransposeMatrix(bindHand), rigPalm);
	float before = Dot(bindPose->GetBoneWorld(indexTip).GetPosition() - bindPose->GetBoneWorld(index1).GetPosition(), rigPalm);
	float after = Dot(pose->GetBoneWorld(indexTip).GetPosition() - pose->GetBoneWorld(index1).GetPosition(), Normalize(palmNow));
	printf("IK hands on %s: index tip towards the palm %.4f m at the bind pose, %.4f m curled\n", body.Name(), before, after);
	VALIDATE(after > before + 0.005f);

	// The palm centre of hand_r, half way from the wrist to the base of the middle finger, in the space of hand_r. It is the end offset to give SetLimbEndOffset
	int32 middle1 = body.GetBoneIndex("middle_01_r");
	int32 upperarm = body.GetBoneIndex("upperarm_r");
	VALIDATE(middle1 > 0 && upperarm > 0);
	Vec3 palmCentre = Rotate3(TransposeMatrix(bindHand), (bindPose->GetBoneWorld(middle1).GetPosition() - bindPose->GetBoneWorld(hand).GetPosition()) * 0.5f);
	printf("IK hands on %s: palm centre offset of hand_r (%.4f %.4f %.4f), %.4f m from the wrist\n", body.Name(), palmCentre.x, palmCentre.y, palmCentre.z, Length(palmCentre));

	// The hand raised to a pole: the palm centre goes 18 cm above the shoulder, 15 cm forward and 20 cm out, palm facing out to the pole, fingers forward
	rig->Grips().ClearGrip("thumb_01_r thumb_02_r thumb_03_r");
	Vec3 grip = bindPose->GetBoneWorld(upperarm).GetPosition() + Vec3{ 0.15f, -0.2f, 0.18f };
	rig->Limbs().SetLimbEndOffset(chain, palmCentre);
	rig->Limbs().SetLimbTarget(chain, grip, grip + Vec3{ -0.3f, -0.5f, -0.4f }, 1.0f);
	rig->Limbs().SetLimbEndOrientation(chain, Vec3{ 1, 0, 0 }, Vec3{ 0, -1, 0 }, 1.0f);
	pose->ClearIKCorrections();
	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
	Matrix4x4 handPosed = pose->GetBoneWorld(hand);
	Vec3 effector = handPosed.GetPosition() + Rotate3(handPosed, palmCentre);
	float gripError = Length(effector - grip);
	printf("IK hands on %s: raised grip, palm centre %.5f m from the target, wrist %.4f m from it, %d out of reach, %d clamped\n", body.Name(), gripError, Length(handPosed.GetPosition() - grip), r.limbsOutOfReach, r.endsClamped);
	VALIDATE(r.limbsOutOfReach == 0);
	VALIDATE(gripError < 2.0e-3f);
}

void TestIKOnDoll(const IDollModel& doll)
{
	using namespace IK;
	using namespace Skinning;

	const Geometry::ISubModel& body = doll.GetSubModel(0);
	auto bones = body.GetBoneArray();
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);
	AutoFree<IDollRig> rig = CreateDollRig(bones);

	// MarySue is rigged as any doll is, by naming her bones. The forward is then guessed from her ankles to the balls of her feet
	rig->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
	rig->LookAt().SetLookAtBones("neck_01 neck_02 head", body.GetBoneIndex("facial_l_eye") >= 0 ? "facial_l_eye facial_r_eye" : "");

	Vec3 forward = rig->ModelForward();
	VALIDATE(NearlyEqual3(forward, Vec3{ 1, 0, 0 }, 0.02f));
	printf("IK on %s: model forward (%.3f, %.3f, %.3f)\n", body.Name(), forward.x, forward.y, forward.z);

	int32 head = body.GetBoneIndex("head");
	int32 footL = body.GetBoneIndex("foot_l");
	int32 footR = body.GetBoneIndex("foot_r");
	int32 pelvis = body.GetBoneIndex("pelvis");
	int32 calfL = body.GetBoneIndex("calf_l");
	int32 thighL = body.GetBoneIndex("thigh_l");
	VALIDATE(head > 0 && footL > 0 && footR > 0 && pelvis > 0 && calfL > 0 && thighL > 0);

	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 1, 4.2f, 0.2f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ -90 });
	Vec3 leftAnkle = BonePosition(*pose, model, footL);
	Vec3 rightAnkle = BonePosition(*pose, model, footR);
	Vec3 pelvisBefore = BonePosition(*pose, model, pelvis);

	// She stands on a 20 cm step with her right foot over the ground beside it: the box runs from 30 cm beyond her left ankle to half way to her right ankle
	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	Vec3 between = (leftAnkle + rightAnkle) * 0.5f;
	float x0 = leftAnkle.x - 0.3f, x1 = leftAnkle.x + 0.3f, y0 = leftAnkle.y - 0.3f, y1 = leftAnkle.y + 0.3f;
	if (fabsf(rightAnkle.x - leftAnkle.x) > fabsf(rightAnkle.y - leftAnkle.y))
	{
		if (rightAnkle.x > leftAnkle.x) x1 = between.x; else x0 = between.x;
	}
	else
	{
		if (rightAnkle.y > leftAnkle.y) y1 = between.y; else y0 = between.y;
	}
	floor->AddStep(x0, y0, x1, y1, 0.2f);

	FootSettings fs;
	fs.rate = 0;
	fs.blendRate = 0;
	rig->Feet().SetFootSettings(fs);
	rig->Feet().EnableFootIK(true);

	LookAtSettings ls;
	ls.turnRate = 0;
	ls.blendRate = 0;
	rig->LookAt().SetLookAtSettings(ls);
	InstantHands(*rig);

	Vec3 headBefore = BonePosition(*pose, model, head);
	Vec3 worldForward = Rotate3(model, forward);
	Vec3 target = headBefore + worldForward * 2.0f + Vec3{ 0, 0, 0.3f } + Cross(Vec3{ 0, 0, 1 }, worldForward) * 0.8f;
	rig->LookAt().SetLookAt(target, 1.0f);

	rig->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{ floor });
	const RigReport& r = rig->LastReport();

	Vec3 pelvisAfter = BonePosition(*pose, model, pelvis);
	printf("IK on %s: pelvis dropped %.4f m, left ankle %.4f -> %.4f, right ankle %.4f -> %.4f, %d limbs, %d out of reach\n", body.Name(), pelvisBefore.z - pelvisAfter.z,
		leftAnkle.z, BonePosition(*pose, model, footL).z, rightAnkle.z, BonePosition(*pose, model, footR).z, r.limbsSolved, r.limbsOutOfReach);

	VALIDATE(NearlyEqual(pelvisBefore.z - pelvisAfter.z, 0.2f, 3.0e-3f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, footL).z, leftAnkle.z, 3.0e-3f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, footR).z, rightAnkle.z - 0.2f, 3.0e-3f));
	VALIDATE(r.limbsSolved == 2 && r.limbsOutOfReach == 0);

	// Bone lengths of the left leg are kept
	float thighLength = Length(pose->BindOrigin(calfL) - pose->BindOrigin(thighL));
	VALIDATE(NearlyEqual(Length(BonePosition(*pose, model, calfL) - BonePosition(*pose, model, thighL)), thighLength, 1.0e-3f));

	// The head looks at the target: its forward, the model forward carried by the head's rotation from the bind pose, points at it
	Matrix4x4 headWorld = model * pose->GetBoneWorld(head);
	Vec3 lookDir = Rotate3(model, r.lookDirection);
	Vec3 headNow = headWorld.GetPosition();
	float error = AngleBetweenDegrees(lookDir, target - headNow);
	printf("IK on %s: head look error %.3f degrees\n", body.Name(), error);
	VALIDATE(error < 1.0f);

	// The Face follows: its head bone matches the Body's
	const Geometry::ISubModel& face = doll.GetSubModel(1);
	AutoFree<ISkeletonPose> facePose = CreateSkeletonPose(face.GetBoneArray());
	std::vector<int32> map(face.GetBoneArray().nElements);
	int32 shared = MapBonesByName(bones, face.GetBoneArray(), map.data(), (int32)map.size());
	CopyIKCorrections(*pose, *facePose, ArrayInternal<int32>{ map.data(), map.size() });
	int32 faceHead = face.GetBoneIndex("head");
	VALIDATE(faceHead > 0);
	float headGap = Length(Apply(model, facePose->GetBoneWorld(faceHead).GetPosition()) - headNow);
	float axisGap = AngleBetweenDegrees(Rotate3(facePose->GetBoneWorld(faceHead), Vec3{ 1, 0, 0 }), Rotate3(pose->GetBoneWorld(head), Vec3{ 1, 0, 0 }));
	printf("IK on %s: %d bones shared with %s, appendage head gap %.5f m, %.4f degrees\n", face.Name(), shared, body.Name(), headGap, axisGap);
	VALIDATE(headGap < 1.0e-3f && axisGap < 0.1f);

	// The Face's own rig aims the eyes
	AutoFree<IDollRig> faceRig = CreateDollRig(face.GetBoneArray());
	faceRig->SetModelForward(forward);
	faceRig->LookAt().SetLookAtBones("", "facial_l_eye facial_r_eye");
	faceRig->LookAt().SetLookAtSettings(ls);
	faceRig->LookAt().SetLookAt(target, 1.0f);
	faceRig->Solve(*facePose, model, 1.0f / 60.0f, DollSurroundings{});
	float eyeError = AngleBetweenDegrees(Rotate3(model, faceRig->LastReport().lookDirection), target - Apply(model, facePose->GetBoneWorld(face.GetBoneIndex("facial_l_eye")).GetPosition()));
	printf("IK on %s: left eye look error %.3f degrees\n", face.Name(), eyeError);
	VALIDATE(eyeError < 1.0f);

	TestHandsOnDoll(body);
}

// Limb targets and end orientations ease in and out at HandSettings.limbBlendRate, apart from the look-at blend rate: the hand glides from the animation to the target and back, and the slot is freed once it has eased out
void TestLimbBlending()
{
	using namespace IK;
	using namespace Skinning;

	IKArm arm;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(arm.Array());
	AutoFree<IDollRig> rig = CreateDollRig(arm.Array());

	HandSettings hs = rig->Limbs().GetHandSettings();
	VALIDATE(hs.limbBlendRate == 4.0f && hs.gripBlendRate == 6.0f);

	// An instant look-at no longer makes the limbs instant
	LookAtSettings ls;
	ls.blendRate = 0;
	rig->LookAt().SetLookAtSettings(ls);

	const float dt = 1.0f / 60.0f;
	const int32 HAND = 3;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 1, 2, 0 }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 20 });
	auto solve = [&](float seconds)
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, seconds, DollSurroundings{});
	};

	cstr chain = "upperarm_r lowerarm_r hand_r";
	Vec3 animated = BonePosition(*pose, model, HAND);
	Vec3 target = Apply(model, Vec3{ 0, 0.25f, 1.05f });
	Vec3 pole = Apply(model, Vec3{ 0, -1, 1.2f });
	auto between = [&](float w) { return animated + (target - animated) * w; };

	VALIDATE(rig->Limbs().LimbWeight(chain) == 0);
	VALIDATE(Throws([&]() { (void) rig->Limbs().LimbWeight("upperarm_r hand_r lowerarm_r"); })); // not parent to child

	// Easing in: after one frame the hand is the eased weight of the way from the animation to the target, and it gets nearer every frame
	rig->Limbs().SetLimbTarget(chain, target, pole, 1.0f);
	solve(dt);
	float w = rig->Limbs().LimbWeight(chain);
	VALIDATE(NearlyEqual(w, 1.0f - expf(-4.0f * dt), 1.0e-5f));
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), between(w), 1.0e-4f));

	float lastDistance = Length(BonePosition(*pose, model, HAND) - target);
	for (int32 i = 2; i <= 30; i++)
	{
		solve(dt);
		float distance = Length(BonePosition(*pose, model, HAND) - target);
		VALIDATE(distance < lastDistance);
		VALIDATE(NearlyEqual(rig->Limbs().LimbWeight(chain), 1.0f - expf(-4.0f * dt * i), 1.0e-4f));
		VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), between(rig->Limbs().LimbWeight(chain)), 1.0e-4f));
		lastDistance = distance;
	}

	solve(10.0f);
	VALIDATE(rig->Limbs().LimbWeight(chain) == 1.0f);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), target, 1.0e-4f));

	// Easing out: the target is kept, so the hand glides back from it, and does not snap to the animation
	rig->Limbs().ClearLimbTarget(chain);
	solve(dt);
	w = rig->Limbs().LimbWeight(chain);
	VALIDATE(NearlyEqual(w, expf(-4.0f * dt), 1.0e-5f));
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), between(w), 1.0e-4f));
	VALIDATE(rig->IsActive());

	lastDistance = Length(BonePosition(*pose, model, HAND) - animated);
	for (int32 i = 0; i < 20; i++)
	{
		solve(dt);
		float distance = Length(BonePosition(*pose, model, HAND) - animated);
		VALIDATE(distance < lastDistance);
		lastDistance = distance;
	}

	// Set again while it eases out, the limb eases back in from the weight it has, not from 0
	float fading = rig->Limbs().LimbWeight(chain);
	VALIDATE(fading > 0.1f && fading < 0.5f);
	rig->Limbs().SetLimbTarget(chain, target, pole, 1.0f);
	solve(dt);
	VALIDATE(rig->Limbs().LimbWeight(chain) > fading);

	// Cleared and eased out, the slot is freed and the arm is the animation
	rig->Limbs().ClearLimbTarget(chain);
	solve(10.0f);
	VALIDATE(rig->Limbs().LimbWeight(chain) == 0);
	VALIDATE(!rig->IsActive());
	solve(dt);
	VALIDATE(!pose->HasIKCorrections());

	// The end orientation eases at the limb rate too: the hand turns the eased weight of the way, here about +X from the bind frame
	Vec3 handOrigin = pose->BindOrigin(HAND);
	Vec3 sum{ 0, 0, 0 };
	for (int32 i = 4; i < IKArm::BONE_COUNT; i++) sum += pose->BindOrigin(i);
	Vec3 fingersBind = Normalize(sum * (1.0f / (IKArm::BONE_COUNT - 4)) - handOrigin);
	Vec3 palmBind = Normalize(Cross(Vec3{ 1, 0, 0 }, fingersBind));
	Matrix4x4 q = AboutAxisDegrees(Vec3{ 1, 0, 0 }, 40);
	rig->Limbs().SetLimbEndOrientation(chain, Rotate3(model, Rotate3(q, fingersBind)), Rotate3(model, Rotate3(q, palmBind)), 1.0f);
	solve(dt);
	float turn = 40.0f * (1.0f - expf(-4.0f * dt));
	VALIDATE(RotationErrorDegrees(pose->GetBoneWorld(HAND), AboutAxisDegrees(Vec3{ 1, 0, 0 }, turn)) < 0.05f);
	rig->Limbs().ClearLimbTarget(chain);
	solve(10.0f);
	VALIDATE(!rig->IsActive());

	// A limb rate of 0 is instant: one solve puts the hand on the target, and one clear takes it off
	hs.limbBlendRate = 0;
	rig->Limbs().SetHandSettings(hs);
	rig->Limbs().SetLimbTarget(chain, target, pole, 1.0f);
	solve(dt);
	VALIDATE(rig->Limbs().LimbWeight(chain) == 1.0f);
	VALIDATE(NearlyEqual3(BonePosition(*pose, model, HAND), target, 1.0e-4f));
	rig->Limbs().ClearLimbTarget(chain);
	solve(dt);
	VALIDATE(rig->Limbs().LimbWeight(chain) == 0 && !rig->IsActive() && !pose->HasIKCorrections());

	printf("IK limb blending: passed (ease in %.4f a frame, glide to the target, ease out from the kept target, set again while easing out, end orientation, freed, instant)\n", 1.0f - expf(-4.0f * dt));
}

// Grips ease in and out at HandSettings.gripBlendRate, and a new curl of the same fingers eases too, so the fingers close and open smoothly
void TestGripBlending()
{
	using namespace IK;
	using namespace Skinning;

	IKArm arm;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(arm.Array());
	AutoFree<IDollRig> rig = CreateDollRig(arm.Array());

	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ -3, 1, 0 });
	auto solve = [&](float seconds)
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, seconds, DollSurroundings{});
	};

	// The first joint of the index finger bends 80 degrees about +X at full curl
	cstr fingers = "index_01_r index_02_r index_03_r; pinky_01_r, pinky_02_r, pinky_03_r";
	Vec3 x{ 1, 0, 0 };
	auto bendError = [&](float degrees) { return RotationErrorDegrees(RelativeRotation(*pose, 4, 5), AboutAxisDegrees(x, degrees)); };
	float f = 1.0f - expf(-6.0f * dt);

	VALIDATE(rig->Grips().GripWeight(fingers) == 0);

	// A new grip starts at its curl, and its weight eases in
	rig->Grips().SetGrip(fingers, 1.0f, 1.0f);
	solve(dt);
	VALIDATE(NearlyEqual(rig->Grips().GripWeight(fingers), f, 1.0e-5f));
	VALIDATE(bendError(80.0f * f) < 0.05f);
	solve(10.0f);
	VALIDATE(rig->Grips().GripWeight(fingers) == 1.0f);
	VALIDATE(bendError(80.0f) < 0.05f);

	// A new curl of the same fingers eases from the old one
	rig->Grips().SetGrip(fingers, 0.5f, 1.0f);
	solve(dt);
	VALIDATE(bendError(80.0f * (1.0f + (0.5f - 1.0f) * f)) < 0.05f);
	solve(10.0f);
	VALIDATE(bendError(40.0f) < 0.05f);

	// ClearGrip eases the weight out and keeps the curl, then frees the grip
	rig->Grips().ClearGrip(fingers);
	solve(dt);
	float w = rig->Grips().GripWeight(fingers);
	VALIDATE(NearlyEqual(w, 1.0f - f, 1.0e-5f));
	VALIDATE(bendError(40.0f * w) < 0.05f);
	VALIDATE(rig->IsActive());
	solve(10.0f);
	VALIDATE(rig->Grips().GripWeight(fingers) == 0);
	VALIDATE(!rig->IsActive());
	solve(dt);
	VALIDATE(!pose->HasIKCorrections());

	// A grip rate of 0 is instant
	HandSettings hs = rig->Limbs().GetHandSettings();
	hs.gripBlendRate = 0;
	rig->Limbs().SetHandSettings(hs);
	rig->Grips().SetGrip(fingers, 1.0f, 1.0f);
	solve(dt);
	VALIDATE(rig->Grips().GripWeight(fingers) == 1.0f && bendError(80.0f) < 0.05f);
	rig->Grips().ClearGrip(fingers);
	solve(dt);
	VALIDATE(rig->Grips().GripWeight(fingers) == 0 && !rig->IsActive());

	printf("IK grip blending: passed (ease in %.4f a frame, curl change eases, ease out keeps the curl, freed, instant)\n", f);
}

// The pelvis drop of foot IK, with the knees of the biped bent by the animation, as they are in a walk: both feet on lower ground, a step down under one foot, a floor further down than the pelvis may drop, and the easing
void TestPelvisDrop()
{
	using namespace IK;
	using namespace Skinning;

	IKBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());

	// Knees bent 40 degrees: each thigh swings 20 degrees one way and its calf 40 the other, so the ankle is under the hip
	const int32 PELVIS = 1, HIP_L = 2, KNEE_L = 3, ANKLE_L = 4, HIP_R = 6, KNEE_R = 7, ANKLE_R = 8;
	pose->SetRotation(HIP_L, Euler(20, 0, 0));
	pose->SetRotation(KNEE_L, Euler(-40, 0, 0));
	pose->SetRotation(HIP_R, Euler(20, 0, 0));
	pose->SetRotation(KNEE_R, Euler(-40, 0, 0));

	rig->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
	FootSettings fs = rig->Feet().GetFootSettings();
	VALIDATE(fs.maxLegStretch == 0.98f && fs.maxPelvisDrop == 0.35f);
	fs.rate = 0;
	fs.blendRate = 0;
	rig->Feet().SetFootSettings(fs);
	rig->Feet().EnableFootIK(true);

	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	const float dt = 1.0f / 60.0f;
	Matrix4x4 model;
	auto solve = [&](float seconds)
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, seconds, DollSurroundings{ floor });
	};
	auto legReach = [&](int32 hip, int32 ankle) { return Length(BonePosition(*pose, model, ankle) - BonePosition(*pose, model, hip)); };
	auto kneeBendDegrees = [&](int32 hip, int32 knee, int32 ankle)
	{
		return AngleBetweenDegrees(BonePosition(*pose, model, knee) - BonePosition(*pose, model, hip), BonePosition(*pose, model, ankle) - BonePosition(*pose, model, knee));
	};

	// As animated, on the floor at the height of the root
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0 });
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	solve(dt);
	const RigReport& r = rig->LastReport();
	VALIDATE(NearlyEqual(r.pelvisOffset, 0, 1.0e-5f) && r.footPlanted[0] && r.footPlanted[1]);
	float animatedReach = legReach(HIP_L, ANKLE_L);
	float animatedBend = kneeBendDegrees(HIP_L, KNEE_L, ANKLE_L);
	Vec3 pelvisAnimated = BonePosition(*pose, model, PELVIS);
	Vec3 ankleAnimated[2] = { BonePosition(*pose, model, ANKLE_L), BonePosition(*pose, model, ANKLE_R) };
	VALIDATE(NearlyEqual(animatedBend, 40.0f, 0.05f));
	VALIDATE(animatedReach < 0.95f * 0.95f);

	// Both feet on ground 30 cm lower, as on stepping off a ledge: the pelvis drops 30 cm, both feet plant on the lower ground, and the legs keep the reach and bend of the animation
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0.3f });
	solve(dt);
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.3f, 1.0e-4f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, PELVIS).z, pelvisAnimated.z, 1.0e-3f)); // 0.3 up, dropped 0.3
	VALIDATE(NearlyEqual(BonePosition(*pose, model, ANKLE_L).z, ankleAnimated[0].z, 1.0e-3f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, ANKLE_R).z, ankleAnimated[1].z, 1.0e-3f));
	VALIDATE(NearlyEqual(legReach(HIP_L, ANKLE_L), animatedReach, 1.0e-3f) && NearlyEqual(legReach(HIP_R, ANKLE_R), animatedReach, 1.0e-3f));
	VALIDATE(r.footPlanted[0] && r.footPlanted[1] && r.limbsOutOfReach == 0);

	// Straddling a step: the root on a 25 cm step that is under the left foot only. The pelvis drops 25 cm, the right leg reaches the ground with the reach it had, and the left knee bends more to stay on the step
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0.25f });
	floor->Clear();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	floor->AddStep(2.0f, -2.0f, 3.0f, 0.0f, 0.25f); // world x from 2 to 3: the left foot is at x = 2.1, the right at 1.9
	solve(dt);
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.25f, 1.0e-4f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, ANKLE_L).z, ankleAnimated[0].z + 0.25f, 1.0e-3f)); // on the step
	VALIDATE(NearlyEqual(BonePosition(*pose, model, ANKLE_R).z, ankleAnimated[1].z, 1.0e-3f));         // on the ground
	VALIDATE(NearlyEqual(legReach(HIP_R, ANKLE_R), animatedReach, 1.0e-3f));
	float highBend = kneeBendDegrees(HIP_L, KNEE_L, ANKLE_L);
	VALIDATE(highBend > animatedBend + 20.0f);
	VALIDATE(r.footPlanted[0] && r.footPlanted[1] && r.limbsOutOfReach == 0);
	printf("IK pelvis drop: straddling a 25 cm step, the high knee bends %.1f degrees, as animated %.1f\n", highBend, animatedBend);

	// Ground 50 cm lower, beyond the 35 cm the pelvis may drop: the legs reach for it no further than 98% of their length, so the knees keep a bend, and the feet are not planted
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0.5f });
	floor->Clear();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	solve(dt);
	float fullLeg = 0.95f;
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.35f, 1.0e-4f));
	VALIDATE(NearlyEqual(legReach(HIP_L, ANKLE_L), 0.98f * fullLeg, 1.0e-3f) && NearlyEqual(legReach(HIP_R, ANKLE_R), 0.98f * fullLeg, 1.0e-3f));
	float stretchedBend = kneeBendDegrees(HIP_L, KNEE_L, ANKLE_L);
	VALIDATE(stretchedBend > 10.0f);
	VALIDATE(!r.footPlanted[0] && !r.footPlanted[1] && r.limbsOutOfReach == 2);

	// A stretch of 1 lets the legs go straight, short of full extension by the millimetre of the two bone solver
	fs.maxLegStretch = 1.0f;
	rig->Feet().SetFootSettings(fs);
	solve(dt);
	VALIDATE(legReach(HIP_L, ANKLE_L) > fullLeg - 2.0e-3f && kneeBendDegrees(HIP_L, KNEE_L, ANKLE_L) < stretchedBend);
	fs.maxLegStretch = 0.98f;
	rig->Feet().SetFootSettings(fs);

	// Easing: with the floor rate, stepping off a 30 cm ledge drops the pelvis a fraction of the way each frame, never past the drop, and back on flat ground it eases back up to 0
	fs.rate = 12;
	rig->Feet().SetFootSettings(fs);
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0 });
	solve(10.0f); // settles on flat ground
	VALIDATE(NearlyEqual(r.pelvisOffset, 0, 1.0e-5f));
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0.3f });
	float f = 1.0f - expf(-12.0f * dt);
	solve(dt);
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.3f * f, 1.0e-4f));
	VALIDATE(!r.footPlanted[0] && !r.footPlanted[1]); // still easing down
	float last = r.pelvisOffset;
	for (int32 i = 0; i < 30; i++)
	{
		solve(dt);
		VALIDATE(r.pelvisOffset < last && r.pelvisOffset >= -0.3f - 1.0e-5f);
		last = r.pelvisOffset;
	}
	solve(10.0f);
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.3f, 1.0e-4f) && r.footPlanted[0] && r.footPlanted[1]);

	model = Matrix4x4::Translate(Vec3{ 2, -1, 0 });
	solve(dt);
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.3f * (1.0f - f), 1.0e-4f));
	solve(10.0f);
	VALIDATE(NearlyEqual(r.pelvisOffset, 0, 1.0e-4f));

	// Turning foot IK off eases the drop out at the blend rate, and then the pelvis is as animated
	model = Matrix4x4::Translate(Vec3{ 2, -1, 0.3f });
	solve(10.0f);
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.3f, 1.0e-4f));
	fs.blendRate = 4;
	rig->Feet().SetFootSettings(fs);
	rig->Feet().EnableFootIK(false);
	solve(dt);
	float w = r.footWeight;
	VALIDATE(NearlyEqual(w, expf(-4.0f * dt), 1.0e-5f));
	VALIDATE(NearlyEqual(r.pelvisOffset, -0.3f * w, 1.0e-4f));
	solve(10.0f);
	VALIDATE(r.footWeight == 0 && r.pelvisOffset == 0 && !r.footPlanted[0] && !r.footPlanted[1]);
	VALIDATE(!rig->IsActive() && !pose->HasIKCorrections());
	VALIDATE(NearlyEqual(BonePosition(*pose, model, PELVIS).z, pelvisAnimated.z + 0.3f, 1.0e-4f));

	printf("IK pelvis drop: passed (both feet lower, straddling a step, beyond the drop with %.3f m legs, stretch 1, easing down and up, foot IK off)\n", 0.98f * fullLeg);
}

// A torso with no MarySue bone names, facing +Y, with identity bind rotations: hips 1 m up with one leg, a waist, chest and upper chest, a clavicle (collar) and a 0.55 m arm on each side, and a head
struct IKTorso
{
	enum { BONE_COUNT = 17, HIPS = 1, WAIST = 5, CHEST = 6, UPPER_CHEST = 7, COLLAR_R = 8, SHOULDER_R = 9, WRIST_R = 11, COLLAR_L = 12, SHOULDER_L = 13, WRIST_L = 15, HEAD = 16 };
	Geometry::Bone bones[BONE_COUNT];

	IKTorso()
	{
		bones[0] = MakeBone(0, -1, "root", Vec3{ 0, 0, 0 });
		bones[1] = MakeBone(1, 0, "hips", Vec3{ 0, 0, 1 });
		bones[2] = MakeBone(2, 1, "leg_a", Vec3{ 0.1f, 0, 0 });
		bones[3] = MakeBone(3, 2, "knee_a", Vec3{ 0, 0.02f, -0.5f });
		bones[4] = MakeBone(4, 3, "ankle_a", Vec3{ 0, -0.02f, -0.45f });
		bones[5] = MakeBone(5, 1, "waist", Vec3{ 0, 0, 0.15f });
		bones[6] = MakeBone(6, 5, "chest", Vec3{ 0, 0, 0.2f });
		bones[7] = MakeBone(7, 6, "upper_chest", Vec3{ 0, 0, 0.15f });
		bones[8] = MakeBone(8, 7, "collar_r", Vec3{ -0.05f, 0, 0.05f });
		bones[9] = MakeBone(9, 8, "shoulder_r", Vec3{ -0.15f, 0, 0 });
		bones[10] = MakeBone(10, 9, "elbow_r", Vec3{ 0, -0.03f, -0.3f });
		bones[11] = MakeBone(11, 10, "wrist_r", Vec3{ 0, 0.03f, -0.25f });
		bones[12] = MakeBone(12, 7, "collar_l", Vec3{ 0.05f, 0, 0.05f });
		bones[13] = MakeBone(13, 12, "shoulder_l", Vec3{ 0.15f, 0, 0 });
		bones[14] = MakeBone(14, 13, "elbow_l", Vec3{ 0, -0.03f, -0.3f });
		bones[15] = MakeBone(15, 14, "wrist_l", Vec3{ 0, 0.03f, -0.25f });
		bones[16] = MakeBone(16, 7, "head", Vec3{ 0, 0, 0.25f });
	}

	ArrayInternal<Geometry::Bone> Array() { return ArrayInternal<Geometry::Bone>{ bones, BONE_COUNT }; }
};

// Clavicle and spine follow-through (ReachSettings): a limb reaching beyond startFraction of its length turns its clavicle and the spine towards its target, by a demand that rises smoothly to full at full length and eases,
// so a target out of reach of the arm alone is reached with a bent elbow, the turns clamp at their limits, two limbs share the spine, and clearing eases the torso back to the animation
void TestReachFollowThrough()
{
	using namespace IK;
	using namespace Skinning;

	IKTorso torso;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(torso.Array());
	AutoFree<IDollRig> rig = CreateDollRig(torso.Array());
	InstantHands(*rig);

	ReachSettings defaults = rig->Reach().GetReachSettings();
	VALIDATE(defaults.startFraction == 0.85f && defaults.maxClavicleTurn.degrees == 15.0f && defaults.maxSpineTurn.degrees == 20.0f && defaults.blendRate == 8.0f);

	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ -2, 3, 0.1f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 35 });
	auto solve = [&](float seconds) -> const RigReport&
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, seconds, DollSurroundings{});
		return rig->LastReport();
	};

	auto turnOf = [&](int32 bone) { return RotationErrorDegrees(pose->GetBoneWorld(bone), Matrix4x4::Identity()); };

	cstr right = "shoulder_r elbow_r wrist_r";
	cstr left = "shoulder_l elbow_l wrist_l";
	cstr spine = "waist chest upper_chest";
	Vec3 shoulder = pose->BindOrigin(IKTorso::SHOULDER_R);
	float armLength = Length(pose->BindOrigin(10) - shoulder) + Length(pose->BindOrigin(IKTorso::WRIST_R) - pose->BindOrigin(10));

	// A target 1.1 arm lengths from the shoulder, ahead and a little up and in, is out of reach of the arm alone
	Vec3 farModel = shoulder + Normalize(Vec3{ 0.1f, 1.0f, 0.15f }) * (1.1f * armLength);
	Vec3 far = Apply(model, farModel);
	Vec3 pole = Apply(model, shoulder + Vec3{ -0.3f, 0, -0.4f });
	rig->Limbs().SetLimbTarget(right, far, pole, 1.0f);
	RigReport alone = solve(dt);
	VALIDATE(alone.limbsSolved == 1 && alone.limbsOutOfReach == 1 && alone.limbsAssisted == 0 && alone.spineTurn.degrees == 0 && alone.clavicleTurn.degrees == 0);
	float aloneGap = Length(BonePosition(*pose, model, IKTorso::WRIST_R) - far);
	VALIDATE(aloneGap > 0.04f);

	// Errors are loud: unknown bones, a clavicle that is not above the limb, two clavicles, a spine out of order, a spine above the clavicle, a clavicle in the spine, a spine carrying the legs
	VALIDATE(Throws([&]() { rig->Reach().SetLimbReachBones(right, "collarbone_r"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetLimbReachBones(right, "collar_l"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetLimbReachBones(right, "wrist_r"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetLimbReachBones(right, "collar_r upper_chest"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetLimbReachBones("shoulder_r wrist_r elbow_r", "collar_r"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetReachSpine("waist chests"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetReachSpine("chest waist"); }));
	VALIDATE(Throws([&]() { rig->Reach().SetReachSpine("waist chest upper_chest head waist chest upper_chest head waist"); }));
	VALIDATE(Throws([&]() { rig->Reach().ClearLimbReachBones("shoulder_r wrists_r"); }));
	rig->Reach().ClearLimbReachBones(left); // none: does nothing

	rig->Reach().SetLimbReachBones(right, "collar_r");
	VALIDATE(Throws([&]() { rig->Reach().SetReachSpine("waist head"); }));          // head does not carry the clavicle
	VALIDATE(Throws([&]() { rig->Reach().SetReachSpine("waist collar_r"); }));      // the clavicle in the spine
	rig->Reach().SetReachSpine("");
	rig->Reach().SetReachSpine(spine);
	VALIDATE(Throws([&]() { rig->Reach().SetLimbReachBones(right, "upper_chest"); })); // the spine has it

	{
		AutoFree<IDollRig> legged = CreateDollRig(torso.Array());
		legged->Feet().SetFootBones("leg_a knee_a ankle_a", "leg_a knee_a ankle_a", "hips");
		VALIDATE(Throws([&]() { legged->Reach().SetReachSpine("hips waist chest"); }));
		AutoFree<IDollRig> spined = CreateDollRig(torso.Array());
		spined->Reach().SetReachSpine("hips waist");
		VALIDATE(Throws([&]() { spined->Feet().SetFootBones("leg_a knee_a ankle_a", "leg_a knee_a ankle_a", "hips"); }));
	}

	ReachSettings rs = defaults;
	rs.blendRate = 0;
	rig->Reach().SetReachSettings(rs);

	// Within startFraction the torso is as animated
	rig->Limbs().SetLimbTarget(right, Apply(model, shoulder + Normalize(Vec3{ 0, 1, -0.5f }) * (0.6f * armLength)), pole, 1.0f);
	RigReport near = solve(dt);
	VALIDATE(near.limbsAssisted == 0 && near.spineTurn.degrees == 0 && near.clavicleTurn.degrees == 0 && near.limbsOutOfReach == 0);
	VALIDATE(turnOf(IKTorso::UPPER_CHEST) < 1.0e-3f && turnOf(IKTorso::COLLAR_R) < 1.0e-3f);

	// The far target: the spine and clavicle clamp at their limits, the shoulder comes nearer, and the hand reaches it with a bent elbow
	rig->Limbs().SetLimbTarget(right, far, pole, 1.0f);
	RigReport reached = solve(dt);
	float shoulderBefore = Length(farModel - shoulder);
	float shoulderAfter = Length(far - BonePosition(*pose, model, IKTorso::SHOULDER_R));
	float gap = Length(BonePosition(*pose, model, IKTorso::WRIST_R) - far);
	printf("IK reach: arm alone %.4f m short, followed through: spine %.3f, clavicle %.3f degrees, shoulder %.4f -> %.4f m from the target, %.5f m short\n", aloneGap, reached.spineTurn.degrees, reached.clavicleTurn.degrees, shoulderBefore, shoulderAfter, gap);
	VALIDATE(reached.limbsAssisted == 1 && reached.limbsOutOfReach == 0 && reached.limbsSolved == 1);
	VALIDATE(NearlyEqual(reached.spineTurn.degrees, 20.0f, 1.0e-3f) && NearlyEqual(reached.clavicleTurn.degrees, 15.0f, 1.0e-3f));
	VALIDATE(NearlyEqual(turnOf(IKTorso::WAIST), 20.0f / 3.0f, 0.02f) && NearlyEqual(turnOf(IKTorso::UPPER_CHEST), 20.0f, 0.02f));
	VALIDATE(shoulderAfter < shoulderBefore - 0.1f && shoulderAfter < 0.98f * armLength);
	VALIDATE(gap < 1.0e-3f);
	VALIDATE(turnOf(IKTorso::HIPS) < 1.0e-3f); // the hips are below the spine
	Vec3 a = BonePosition(*pose, model, IKTorso::SHOULDER_R), b = BonePosition(*pose, model, 10), c = BonePosition(*pose, model, IKTorso::WRIST_R);
	VALIDATE(AngleBetweenDegrees(b - a, c - b) > 5.0f); // the elbow bends

	// The limits scale the turn: a 10 degree spine and 0 degree clavicle
	rs.maxSpineTurn = Degrees{ 10 };
	rs.maxClavicleTurn = Degrees{ 0 };
	rig->Reach().SetReachSettings(rs);
	RigReport limited = solve(dt);
	VALIDATE(NearlyEqual(limited.spineTurn.degrees, 10.0f, 1.0e-3f) && limited.clavicleTurn.degrees == 0 && turnOf(IKTorso::COLLAR_R) - turnOf(IKTorso::UPPER_CHEST) < 1.0e-2f);
	rs = defaults;
	rs.blendRate = 0;
	rig->Reach().SetReachSettings(rs);

	// Half way between startFraction and full length the demand is the smoothstep of 0.5, 0.5, so the turns are half of the clamped turns
	Vec3 midDirection = Normalize(farModel - shoulder);
	rig->Limbs().SetLimbTarget(right, Apply(model, shoulder + midDirection * (0.925f * armLength)), pole, 1.0f);
	RigReport half = solve(dt);
	VALIDATE(half.limbsAssisted == 1 && NearlyEqual(half.spineTurn.degrees, 10.0f, 0.05f) && NearlyEqual(half.clavicleTurn.degrees, 7.5f, 0.05f));

	// startFraction 1 turns it off, as if there were no follow-through
	rs.startFraction = 1.0f;
	rig->Reach().SetReachSettings(rs);
	rig->Limbs().SetLimbTarget(right, far, pole, 1.0f);
	RigReport off = solve(dt);
	VALIDATE(off.limbsAssisted == 0 && off.spineTurn.degrees == 0 && off.limbsOutOfReach == 1);

	// Easing: the follow-through eases in at its blend rate, and out smoothly with the limb's weight once the limb is cleared, then the torso is as animated and the rig idle
	rs = defaults;
	rig->Reach().SetReachSettings(rs);
	RigReport first = solve(dt);
	float amount = 1.0f - expf(-8.0f * dt);
	VALIDATE(NearlyEqual(first.spineTurn.degrees, 20.0f * amount, 1.0e-3f) && NearlyEqual(first.clavicleTurn.degrees, 15.0f * amount, 1.0e-3f));
	solve(10.0f);

	HandSettings hs = rig->Limbs().GetHandSettings();
	hs.limbBlendRate = 4.0f;
	rig->Limbs().SetHandSettings(hs);
	rig->Limbs().ClearLimbTarget(right);
	float lastTurn = 20.0f;
	int32 frames = 0;
	for (; frames < 600; frames++)
	{
		float turn = solve(dt).spineTurn.degrees;
		VALIDATE(turn <= lastTurn + 1.0e-4f && lastTurn - turn <= 20.0f * amount + 1.0e-3f); // down, and never faster than the blend rate allows
		lastTurn = turn;
		if (!rig->IsActive()) break;
	}
	VALIDATE(lastTurn == 0 && !rig->IsActive());
	solve(dt);
	VALIDATE(!pose->HasIKCorrections() && turnOf(IKTorso::UPPER_CHEST) < 1.0e-3f);

	// Two limbs share the spine: reaching ahead with both, the yaws cancel and the spine only pitches forward; each clavicle follows its own target
	InstantHands(*rig);
	rs.blendRate = 0;
	rig->Reach().SetReachSettings(rs);
	rig->Reach().SetLimbReachBones(left, "collar_l");
	Vec3 farLeftModel = Vec3{ -farModel.x, farModel.y, farModel.z };
	rig->Limbs().SetLimbTarget(right, far, pole, 1.0f);
	rig->Limbs().SetLimbTarget(left, Apply(model, farLeftModel), Apply(model, pose->BindOrigin(IKTorso::SHOULDER_L) + Vec3{ 0.3f, 0, -0.4f }), 1.0f);
	RigReport both = solve(dt);
	Vec3 chestForward = Rotate3(pose->GetBoneWorld(IKTorso::UPPER_CHEST), Vec3{ 0, 1, 0 });
	printf("IK reach: two limbs, spine %.3f degrees, chest forward (%.3f, %.3f, %.3f), clavicle %.3f degrees, %d out of reach\n", both.spineTurn.degrees, chestForward.x, chestForward.y, chestForward.z, both.clavicleTurn.degrees, both.limbsOutOfReach);
	VALIDATE(both.limbsAssisted == 2 && both.limbsSolved == 2 && both.spineTurn.degrees > 0 && both.spineTurn.degrees <= 20.0f + 1.0e-3f);
	VALIDATE(fabsf(chestForward.x) < 1.0e-3f && chestForward.z < -0.05f);
	VALIDATE(NearlyEqual(turnOf(IKTorso::COLLAR_R), turnOf(IKTorso::COLLAR_L), 1.0e-2f) && both.clavicleTurn.degrees > 1.0f);

	// Clearing the reach bones eases the follow-through out (here instantly), and the slot is freed
	rig->Reach().ClearLimbReachBones(right);
	rig->Reach().ClearLimbReachBones(left);
	RigReport cleared = solve(dt);
	VALIDATE(cleared.limbsAssisted == 0 && cleared.spineTurn.degrees == 0);
	rig->Limbs().ClearLimbTarget(right);
	rig->Limbs().ClearLimbTarget(left);
	solve(dt);
	VALIDATE(!rig->IsActive());

	printf("IK reach follow-through: passed (out of reach alone, reached with follow-through, clamps, limits, smoothstep ramp, off, easing in and out, two limbs, errors)\n");
}

// Limbs anchored to a bone (SetLimbTargetOnBone, SetLimbEndOrientationOnBone), as for the second hand on a two handed prop: the anchored limb solves after the others, so it lands on its anchor where the anchor
// ends up in the same frame; LimbEndFrame gives the frame of the end bone with the end offset, and an end offset belongs to the chain, so it outlives an idle slot. The rig has no MarySue bone names
void TestAnchoredLimbs()
{
	using namespace IK;
	using namespace Skinning;

	IKTorso torso;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(torso.Array());
	AutoFree<IDollRig> rig = CreateDollRig(torso.Array());
	InstantHands(*rig);

	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 1, -2, 0.05f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ -25 });
	auto solve = [&]() -> const RigReport&
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, dt, DollSurroundings{});
		return rig->LastReport();
	};

	cstr right = "shoulder_r elbow_r wrist_r";
	cstr left = "shoulder_l elbow_l wrist_l";
	auto anchorWorld = [&](const Vec3& local) { return Apply(model * pose->GetBoneWorld(IKTorso::WRIST_L), local); };

	// Errors are loud: an unknown anchor, an anchor in the chain, an anchor the chain carries, a bad weight or vector
	VALIDATE(Throws([&]() { rig->Limbs().SetLimbTargetOnBone(right, "wrists_l", Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { rig->Limbs().SetLimbTargetOnBone(right, "elbow_r", Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { rig->Limbs().SetLimbTargetOnBone(right, "wrist_r", Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { rig->Limbs().SetLimbTargetOnBone(right, "", Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { rig->Limbs().SetLimbEndOrientationOnBone(right, "wrist_l", Vec3{ 1, 0, 0 }, Vec3{ 2, 0, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { rig->Limbs().SetLimbEndOrientationOnBone(right, "shoulder_r", Vec3{ 1, 0, 0 }, Vec3{ 0, 1, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { (void) rig->Limbs().LimbEndFrame("shoulder_r wrists_r elbow_r"); }));

	// The left hand is held ahead; the right hand is put on a point 12 cm below the left wrist, in its space
	Vec3 shoulderL = pose->BindOrigin(IKTorso::SHOULDER_L);
	Vec3 leftPole = Apply(model, shoulderL + Vec3{ 0.3f, 0, -0.4f });
	Vec3 leftTarget = Apply(model, shoulderL + Vec3{ -0.15f, 0.35f, -0.15f });
	rig->Limbs().SetLimbTarget(left, leftTarget, leftPole, 1.0f);
	Vec3 anchorPoint{ 0, 0, -0.12f };
	Vec3 rightPole = Apply(model, pose->BindOrigin(IKTorso::SHOULDER_R) + Vec3{ -0.3f, 0, -0.4f });
	rig->Limbs().SetLimbTargetOnBone(right, "wrist_l", anchorPoint, rightPole, 1.0f);
	RigReport both = solve();
	float gap = Length(BonePosition(*pose, model, IKTorso::WRIST_R) - anchorWorld(anchorPoint));
	float leftGap = Length(BonePosition(*pose, model, IKTorso::WRIST_L) - leftTarget);
	VALIDATE(both.limbsSolved == 2 && both.limbsOutOfReach == 0);
	VALIDATE(leftGap < 1.0e-3f && gap < 1.0e-3f);

	// The left hand moves: the right hand follows in the same solve, not a frame behind
	Vec3 movedTarget = Apply(model, shoulderL + Vec3{ -0.05f, 0.3f, 0.05f });
	rig->Limbs().SetLimbTarget(left, movedTarget, leftPole, 1.0f);
	solve();
	float movedGap = Length(BonePosition(*pose, model, IKTorso::WRIST_R) - anchorWorld(anchorPoint));
	VALIDATE(Length(BonePosition(*pose, model, IKTorso::WRIST_L) - movedTarget) < 1.0e-3f && movedGap < 1.0e-3f);

	// With an end offset the point of the end bone at the offset lands on the anchor point, and LimbEndFrame carries the offset as its translation
	Vec3 offset{ 0, 0.01f, -0.04f };
	rig->Limbs().SetLimbEndOffset(right, offset);
	solve();
	float offsetGap = Length(Apply(model * pose->GetBoneWorld(IKTorso::WRIST_R), offset) - anchorWorld(anchorPoint));
	VALIDATE(offsetGap < 1.0e-3f);
	Matrix4x4 frame = rig->Limbs().LimbEndFrame(right);
	VALIDATE(frame.row0.w == offset.x && frame.row1.w == offset.y && frame.row2.w == offset.z);
	Matrix4x4 leftFrame = rig->Limbs().LimbEndFrame(left);
	VALIDATE(leftFrame.row0.w == 0 && leftFrame.row1.w == 0 && leftFrame.row2.w == 0);

	// The end orientation on the anchor: the fingers and palm of the right hand turn to the left wrist's directions, so it turns with the left hand
	// The wrist limits are opened up, so the check is of the anchoring, not of the clamps
	HandSettings open = rig->Limbs().GetHandSettings();
	open.maxWristSwing = 175.0f;
	open.maxForearmTwist = 175.0f;
	rig->Limbs().SetHandSettings(open);
	Vec3 anchorFingers{ 0, 1, 0 }, anchorPalm{ -1, 0, 0 };
	rig->Limbs().SetLimbEndOrientationOnBone(right, "wrist_l", anchorFingers, anchorPalm, 1.0f);
	solve();
	Matrix4x4 rightWorld = model * pose->GetBoneWorld(IKTorso::WRIST_R);
	Matrix4x4 leftWorld = model * pose->GetBoneWorld(IKTorso::WRIST_L);
	Vec3 fingersNow = Rotate3(rightWorld, Vec3{ frame.row0.x, frame.row1.x, frame.row2.x });
	Vec3 palmNow = Rotate3(rightWorld, Vec3{ frame.row0.y, frame.row1.y, frame.row2.y });
	float fingersError = AngleBetweenDegrees(fingersNow, Rotate3(leftWorld, anchorFingers));
	float palmError = AngleBetweenDegrees(palmNow, Rotate3(leftWorld, anchorPalm));
	float orientedGap = Length(Apply(rightWorld, offset) - anchorWorld(anchorPoint));
	printf("IK anchored limbs: gap %.5f m, after the anchor moved %.5f m, with an end offset %.5f m, oriented on the anchor: fingers %.3f, palm %.3f degrees, gap %.5f m\n", gap, movedGap, offsetGap, fingersError, palmError, orientedGap);
	VALIDATE(fingersError < 0.5f && palmError < 0.5f && orientedGap < 1.0e-3f);

	// A world target replaces the anchor
	Vec3 worldTarget = Apply(model, pose->BindOrigin(IKTorso::SHOULDER_R) + Vec3{ 0.05f, 0.3f, -0.25f });
	rig->Limbs().SetLimbEndOrientation(right, Vec3{ 1, 0, 0 }, Vec3{ 0, 1, 0 }, 0);
	rig->Limbs().SetLimbTarget(right, worldTarget, rightPole, 1.0f);
	solve();
	VALIDATE(Length(Apply(model * pose->GetBoneWorld(IKTorso::WRIST_R), offset) - worldTarget) < 1.0e-3f);

	// Cleared, the limbs go idle, yet the end offset stays with the chain: LimbEndFrame still has it, and the next target uses it
	rig->Limbs().ClearLimbTarget(right);
	rig->Limbs().ClearLimbTarget(left);
	solve();
	solve();
	VALIDATE(!rig->IsActive());
	Matrix4x4 idleFrame = rig->Limbs().LimbEndFrame(right);
	VALIDATE(idleFrame.row0.w == offset.x && idleFrame.row1.w == offset.y && idleFrame.row2.w == offset.z);
	rig->Limbs().SetLimbTarget(right, worldTarget, rightPole, 1.0f);
	solve();
	VALIDATE(Length(Apply(model * pose->GetBoneWorld(IKTorso::WRIST_R), offset) - worldTarget) < 1.0e-3f);

	// An end offset set before any target is kept too, and zero forgets it
	{
		AutoFree<IDollRig> fresh = CreateDollRig(torso.Array());
		InstantHands(*fresh);
		fresh->Limbs().SetLimbEndOffset(left, offset);
		pose->ClearIKCorrections();
		fresh->Solve(*pose, model, dt, DollSurroundings{});
		VALIDATE(fresh->Limbs().LimbEndFrame(left).row2.w == offset.z);
		fresh->Limbs().SetLimbEndOffset(left, Vec3{ 0, 0, 0 });
		VALIDATE(fresh->Limbs().LimbEndFrame(left).row2.w == 0);
	}

	rig->Limbs().ClearLimbTarget(right);
	solve();
	printf("IK anchored limbs: passed (lock on the anchor, same frame follow, end offset, end orientation on the anchor, world target replaces it, offsets outlive idle slots, errors)\n");
}

// Push down (FootSettings.allowPelvisLift): an animation that pushes a foot below its sole plane lifts the pelvis, rather than putting the foot through the floor
void TestFootPushLift()
{
	using namespace IK;
	using namespace Skinning;

	IKBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());

	const int32 PELVIS = 1, HIP_L = 2, KNEE_L = 3, ANKLE_L = 4, HIP_R = 6, KNEE_R = 7, ANKLE_R = 8;
	pose->SetRotation(HIP_L, Euler(20, 0, 0));
	pose->SetRotation(KNEE_L, Euler(-40, 0, 0));
	pose->SetRotation(HIP_R, Euler(20, 0, 0));
	pose->SetRotation(KNEE_R, Euler(-40, 0, 0));
	pose->SetRotation(ANKLE_L, Euler(20, 0, 0)); // the feet level
	pose->SetRotation(ANKLE_R, Euler(20, 0, 0));

	rig->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
	FootSettings fs = rig->Feet().GetFootSettings();
	VALIDATE(fs.allowPelvisLift && fs.maxPelvisLift == 0.3f);
	fs.rate = 0;
	fs.blendRate = 0;
	rig->Feet().SetFootSettings(fs);
	rig->Feet().EnableFootIK(true);

	VALIDATE(Throws([&]() { FootSettings bad = fs; bad.maxPelvisLift = -0.1f; rig->Feet().SetFootSettings(bad); }));
	VALIDATE(Throws([&]() { FootSettings bad = fs; bad.maxPelvisLift = std::numeric_limits<float>::quiet_NaN(); rig->Feet().SetFootSettings(bad); }));
	VALIDATE(rig->Feet().GetFootSettings().maxPelvisLift == 0.3f);

	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 1, 2, 0 });
	auto solve = [&]()
		{
			pose->ClearIKCorrections();
			rig->Solve(*pose, model, dt, DollSurroundings{ floor });
		};

	auto setPelvisHeight = [&](float z)
		{
			Geometry::Transform t;
			t.rotation = Quat();
			t.scale = Vec3{ 1, 1, 1 };
			t.translation = Vec3{ 0, 0, z };
			pose->SetLocalTransform(PELVIS, t);
		};

	// The lowest of the heel and ball sole points of the foot as animated, model space. The ankle is 5 cm above its sole, the ball 12 cm ahead of it
	auto animatedSole = [&](int32 ankle)
		{
			pose->ClearIKCorrections();
			Matrix4x4 w = pose->GetBoneWorld(ankle);
			float heel = Apply(w, Vec3{ 0, 0, -0.05f }).z;
			float ball = Apply(w, Vec3{ 0, 0.12f, -0.05f }).z;
			return heel < ball ? heel : ball;
		};

	// The same of the foot as posed, with its IK, in the world
	auto posedSole = [&](int32 ankle)
		{
			Matrix4x4 w = model * pose->GetBoneWorld(ankle);
			float heel = Apply(w, Vec3{ 0, 0, -0.05f }).z;
			float ball = Apply(w, Vec3{ 0, 0.12f, -0.05f }).z;
			return heel < ball ? heel : ball;
		};

	const RigReport& r = rig->LastReport();

	// Knees bent, the soles 5.7 cm up: nothing pushes
	setPelvisHeight(1.0f);
	float rest = animatedSole(ANKLE_L);
	VALIDATE(rest > 0.05f);
	solve();
	VALIDATE(r.pelvisLift == 0 && r.footPush[0] == 0 && r.footPush[1] == 0);

	// Both feet pushed 4 cm into the floor by the animation, as at the start of a jump: the pelvis lifts 4 cm, and both feet stay on the floor
	setPelvisHeight(1.0f - rest - 0.04f);
	float push = -animatedSole(ANKLE_L);
	VALIDATE(NearlyEqual(push, 0.04f, 1.0e-4f));
	float pelvisAnimated = BonePosition(*pose, model, PELVIS).z;
	solve();
	printf("Foot push: both feet pushed %.4f m, pelvis lifted %.4f m (offset %.4f), soles at %.5f %.5f m\n", push, r.pelvisLift, r.pelvisOffset, posedSole(ANKLE_L), posedSole(ANKLE_R));
	VALIDATE(NearlyEqual(r.pelvisLift, push, 1.0e-4f) && NearlyEqual(r.pelvisOffset, push, 1.0e-4f));
	VALIDATE(NearlyEqual(r.footPush[0], push, 1.0e-4f) && NearlyEqual(r.footPush[1], push, 1.0e-4f));
	VALIDATE(NearlyEqual(BonePosition(*pose, model, PELVIS).z, pelvisAnimated + push, 1.0e-3f));
	VALIDATE(fabsf(posedSole(ANKLE_L)) < 1.0e-3f && fabsf(posedSole(ANKLE_R)) < 1.0e-3f);
	VALIDATE(r.footPlanted[0] && r.footPlanted[1] && r.limbsOutOfReach == 0);

	// One foot: the soles on the floor, then the left leg straightens and pushes its foot down. The pelvis lifts by its push, the left foot stays on the floor, and the right leg reaches down to keep its foot on the floor
	setPelvisHeight(1.0f - rest);
	pose->SetRotation(HIP_L, Euler(15, 0, 0));
	pose->SetRotation(KNEE_L, Euler(-30, 0, 0));
	pose->SetRotation(ANKLE_L, Euler(15, 0, 0));
	float pushLeft = -animatedSole(ANKLE_L);
	VALIDATE(pushLeft > 0.022f && fabsf(animatedSole(ANKLE_R)) < 1.0e-4f);
	solve();
	printf("Foot push: left foot pushed %.4f m, pelvis lifted %.4f m, soles at %.5f %.5f m\n", pushLeft, r.pelvisLift, posedSole(ANKLE_L), posedSole(ANKLE_R));
	VALIDATE(NearlyEqual(r.pelvisLift, pushLeft, 1.0e-4f) && NearlyEqual(r.footPush[0], pushLeft, 1.0e-4f) && r.footPush[1] < 1.0e-4f);
	VALIDATE(fabsf(posedSole(ANKLE_L)) < 1.0e-3f && fabsf(posedSole(ANKLE_R)) < 1.0e-3f);
	VALIDATE(r.limbsOutOfReach == 0);

	// The lift is limited by maxPelvisLift
	fs.maxPelvisLift = 0.02f;
	rig->Feet().SetFootSettings(fs);
	solve();
	VALIDATE(NearlyEqual(r.pelvisLift, 0.02f, 1.0e-5f));

	// Turned off, the foot goes into the floor as it did before
	fs.maxPelvisLift = 0.3f;
	fs.allowPelvisLift = false;
	rig->Feet().SetFootSettings(fs);
	solve();
	VALIDATE(r.pelvisLift == 0 && r.footPush[0] == 0);
	VALIDATE(posedSole(ANKLE_L) < -0.015f);

	printf("IK foot push lift: passed\n");
}

// A spine of eight bones: the leader's, and a appendage's with the same bones from spine_04 up but a lower spine bound with other bone lengths, as the Face of a MetaHuman has, plus a jaw of its own
struct AppendageSpines
{
	Geometry::Bone leader[8];
	Geometry::Bone appendage[9];

	AppendageSpines()
	{
		leader[0] = MakeBone(0, -1, "root", Vec3{ 0, 0, 0 });
		leader[1] = MakeBone(1, 0, "pelvis", Vec3{ 0, 0, 0.90f });
		leader[2] = MakeBone(2, 1, "spine_01", Vec3{ 0, 0, 0.05f });
		leader[3] = MakeBone(3, 2, "spine_02", Vec3{ 0, 0, 0.08f });
		leader[4] = MakeBone(4, 3, "spine_03", Vec3{ 0, 0, 0.08f });
		leader[5] = MakeBone(5, 4, "spine_04", Vec3{ 0, 0, 0.08f });
		leader[6] = MakeBone(6, 5, "neck_01", Vec3{ 0, 0.01f, 0.15f });
		leader[7] = MakeBone(7, 6, "head", Vec3{ 0, 0, 0.10f });

		// spine_04 is at 1.19 m in both, but the appendage's spine_03 to spine_04 is 0.1336 m to the leader's 0.08 m
		appendage[0] = MakeBone(0, -1, "root", Vec3{ 0, 0, 0 });
		appendage[1] = MakeBone(1, 0, "pelvis", Vec3{ 0, 0, 0.87f });
		appendage[2] = MakeBone(2, 1, "spine_01", Vec3{ 0, 0, 0.03f });
		appendage[3] = MakeBone(3, 2, "spine_02", Vec3{ 0, 0, 0.05f });
		appendage[4] = MakeBone(4, 3, "spine_03", Vec3{ 0, 0, 0.1064f });
		appendage[5] = MakeBone(5, 4, "spine_04", Vec3{ 0, 0, 0.1336f });
		appendage[6] = MakeBone(6, 5, "neck_01", Vec3{ 0, 0.01f, 0.15f });
		appendage[7] = MakeBone(7, 6, "head", Vec3{ 0, 0, 0.10f });
		appendage[8] = MakeBone(8, 7, "jaw", Vec3{ 0, 0.05f, -0.03f });
	}

	ArrayInternal<Geometry::Bone> Leader() { return { leader, 8 }; }
	ArrayInternal<Geometry::Bone> Appendage() { return { appendage, 9 }; }
};

// The largest distance between where the skinning matrices of the two poses take the point, over pairs of mapped bones
float LargestSkinGap(const Skinning::ISkeletonPose& leader, const Skinning::ISkeletonPose& appendage, const int32* map, Vec3 point)
{
	float largest = 0;
	for (int32 i = 0; i < appendage.BoneCount(); i++)
	{
		if (map[i] >= 0)
		{
			float gap = Length(Apply(appendage.GetSkinMatrix(i), point) - Apply(leader.GetSkinMatrix(map[i]), point));
			if (gap > largest) largest = gap;
		}
	}
	return largest;
}

void TestFollowLeaderPose()
{
	using namespace IK;
	using namespace Skinning;

	AppendageSpines spines;
	AutoFree<ISkeletonPose> leader = CreateSkeletonPose(spines.Leader());
	AutoFree<ISkeletonPose> appendage = CreateSkeletonPose(spines.Appendage());

	int32 map[9];
	VALIDATE(MapBonesByName(spines.Leader(), spines.Appendage(), map, 9) == 8);
	VALIDATE(map[8] == -1);

	// At rest every skinning matrix of the appendage is the identity, though its lower spine is bound elsewhere
	FollowLeaderPose(*leader, *appendage, ArrayInternal<int32>{ map, 9 });
	Vec3 probe{ 0.2f, -0.1f, 1.1f };
	for (int32 i = 0; i < 9; i++)
	{
		VALIDATE(Length(Apply(appendage->GetSkinMatrix(i), probe) - probe) < 1.0e-5f);
	}

	// The leader tilts its pelvis, bends its spine, and its IK turns the neck. The appendage has an animation of its own on a shared bone, and a stale IK correction
	leader->SetRotation(1, Euler(0, 20, 0));
	leader->SetRotation(3, Euler(15, 0, 0));
	leader->SetIKCorrection(6, Euler(0, 0, 25));
	appendage->SetRotation(4, Euler(30, 0, 0));
	appendage->SetIKCorrection(5, Euler(0, 40, 0));

	appendage->ClearIKCorrections();
	FollowLeaderPose(*leader, *appendage, ArrayInternal<int32>{ map, 9 });

	// Where the bind poses agree, from spine_04 up, the bones are where the leader's are, to 0.01 mm, and turned as they are
	for (int32 i = 5; i <= 7; i++)
	{
		Matrix4x4 f = appendage->GetBoneWorld(i);
		Matrix4x4 l = leader->GetBoneWorld(map[i]);
		VALIDATE(Length(f.GetPosition() - l.GetPosition()) < 1.0e-5f);
		VALIDATE(NearlyEqual3(Rotate3(f, Vec3{ 1, 0, 0 }), Rotate3(l, Vec3{ 1, 0, 0 }), 1.0e-5f));
		VALIDATE(NearlyEqual3(Rotate3(f, Vec3{ 0, 1, 0 }), Rotate3(l, Vec3{ 0, 1, 0 }), 1.0e-5f));
	}

	// Every shared bone skins as the leader's does, so the vertices of a seam move together, and the jaw, which only the appendage has, is carried by the head
	VALIDATE(LargestSkinGap(*leader, *appendage, map, probe) < 1.0e-5f);
	VALIDATE(Length(Apply(appendage->GetSkinMatrix(8), probe) - Apply(leader->GetSkinMatrix(7), probe)) < 1.0e-5f);

	// The pose is in the IK layer, so the appendage's own rig can solve on top of it, and it is gone when the corrections are cleared
	VALIDATE(appendage->HasIKCorrections());
	appendage->ClearIKCorrections();
	VALIDATE(Length(appendage->GetBoneWorld(5).GetPosition() - leader->GetBoneWorld(5).GetPosition()) > 0.01f);

	VALIDATE(Throws([&]() { FollowLeaderPose(*leader, *appendage, ArrayInternal<int32>{ map, 8 }); }));

	printf("IK follow leader pose: passed (rest identity, shared bones on the leader's to 0.01 mm despite other bind lengths, appendage-only bone carried, map size)\n");
}

void TestIK()
{
	TestFollowLeaderPose();
	TestIKRotations();
	TestTwoBoneSolver();
	TestStepFloor();
	TestFootPlanting();
	TestLookAt();
	TestHandRotations();
	TestHandOrientation();
	TestGrip();
	TestLimbBlending();
	TestGripBlending();
	TestPelvisDrop();
	TestReachFollowThrough();
	TestAnchoredLimbs();
	TestFootPushLift();
}

// ---- Procedural walking (IDollWalker, rococo.dolls.walk.h) ----

// The larger of two floats
float WalkMax(float a, float b) { return a > b ? a : b; }
float WalkMin(float a, float b) { return a < b ? a : b; }

// The legs of a WalkBiped, metres: the IKBiped's by default, long enough for a run to 3.5 m/s, or a doll's shorter ones
struct WalkLegProportions
{
	float hipHeight = 1.0f;     // The pelvis above the floor
	float thigh = 0.5f;
	float calf = 0.45f;         // The ankle is this much above the floor when the legs hang straight, less the hip height
	float hipSide = 0.1f;       // Each hip to the side of the pelvis
	float ballForward = 0.12f;  // The ball ahead of the ankle
	float ballDown = 0.04f;     // and below it
};

// IKBiped with arms: shoulders under the top of the spine, arms hanging straight down. Faces +Y
struct WalkBiped
{
	Geometry::Bone bones[20];

	WalkBiped(const WalkLegProportions& p = WalkLegProportions{})
	{
		IKBiped legs;
		for (int i = 0; i < 14; i++) bones[i] = legs.bones[i];
		bones[1] = MakeBone(1, 0, "pelvis", Vec3{ 0, 0, p.hipHeight });
		bones[2] = MakeBone(2, 1, "thigh_l", Vec3{ p.hipSide, 0, 0 });
		bones[3] = MakeBone(3, 2, "calf_l", Vec3{ 0, 0, -p.thigh });
		bones[4] = MakeBone(4, 3, "foot_l", Vec3{ 0, 0, -p.calf });
		bones[5] = MakeBone(5, 4, "ball_l", Vec3{ 0, p.ballForward, -p.ballDown });
		bones[6] = MakeBone(6, 1, "thigh_r", Vec3{ -p.hipSide, 0, 0 });
		bones[7] = MakeBone(7, 6, "calf_r", Vec3{ 0, 0, -p.thigh });
		bones[8] = MakeBone(8, 7, "foot_r", Vec3{ 0, 0, -p.calf });
		bones[9] = MakeBone(9, 8, "ball_r", Vec3{ 0, p.ballForward, -p.ballDown });
		bones[14] = MakeBone(14, 10, "upperarm_l", Vec3{ 0.2f, 0, 0.15f });
		bones[15] = MakeBone(15, 14, "lowerarm_l", Vec3{ 0, 0, -0.28f });
		bones[16] = MakeBone(16, 15, "hand_l", Vec3{ 0, 0, -0.25f });
		bones[17] = MakeBone(17, 10, "upperarm_r", Vec3{ -0.2f, 0, 0.15f });
		bones[18] = MakeBone(18, 17, "lowerarm_r", Vec3{ 0, 0, -0.28f });
		bones[19] = MakeBone(19, 18, "hand_r", Vec3{ 0, 0, -0.25f });
	}

	ArrayInternal<Geometry::Bone> Array() { return ArrayInternal<Geometry::Bone>{ bones, 20 }; }
};

// A walk of the biped with instant limbs, measured from the pose each frame. Bones 4 and 8 are the ankles, 2 and 6 the hips
struct WalkRun
{
	WalkBiped biped;
	AutoFree<Skinning::ISkeletonPose> pose;
	AutoFree<IK::IDollRig> rig;
	AutoFree<IK::IDollWalker> walker;
	AutoFree<IK::IStepFloorSupervisor> floor;
	float dt = 1.0f / 60.0f;
	float clock = 0;

	// Checks gathered each frame
	int32 frames = 0;
	int32 rigOutOfReach = 0;
	int32 alternationBreaks = 0;
	int32 swingsStarted = 0;
	EWalkSide lastStarted = EWalkSide::None;
	int32 stepsSeen = 0;
	float worstSlip = 0;          // how far the sole point a planted foot turns about (its heel, or its ball when the heel is raised) moved over a stance
	float worstTargetError = 0;   // posed ankle to the walker's target
	float worstFlatDrop = 0;      // pelvisDrop while both floors are at 0
	float worstStepDrop = 0;
	float worstToeBelow = 0;      // how far the ball went below its floor
	float worstSoleError = 0;     // posed foot up to the walker's soleUp, degrees
	float maxToeOff = 0, maxHeelStrike = 0; // the roll of swinging feet, degrees
	float worstRollAfterLanding = 0;    // the toes up roll of a planted foot 0.4 s after landing, degrees
	float plantClock[2] = { 0, 0 };
	float slip[2] = { 0, 0 };
	Vec3 heelBefore[2], ballBefore[2];
	bool wasPlanted[2] = { true, true };
	int32 landingsAbove[2] = { 0, 0 }; // landings with the floor above 0.01

	explicit WalkRun(const WalkLegProportions& legs = WalkLegProportions{}) : biped(legs)
	{
		pose = Skinning::CreateSkeletonPose(biped.Array());
		rig = IK::CreateDollRig(biped.Array());
		InstantHands(*rig);
		IK::LookAtSettings ls = rig->LookAt().GetLookAtSettings();
		ls.blendRate = 0; // end orientations ease at the look-at blend rate
		rig->LookAt().SetLookAtSettings(ls);
		rig->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
		walker = IK::CreateDollWalker(*rig, biped.Array());
		walker->SetLegs("thigh_l calf_l foot_l", "thigh_r calf_r foot_r");
		walker->SetArms("upperarm_l lowerarm_l hand_l", "upperarm_r lowerarm_r hand_r");
		floor = IK::CreateStepFloor();
		floor->SetPlane(0, Vec3{ 0, 0, 1 });
	}

	// The biped facing +X at the origin
	void Start(Vec3 at = Vec3{ 0, 0, 0 }, Degrees heading = Degrees{ 0 })
	{
		Matrix4x4 model = Matrix4x4::Translate(at) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ heading.degrees - 90.0f });
		pose->ClearIKCorrections();
		walker->Start(*pose, model, floor);
		stepsSeen = 0;
		lastStarted = EWalkSide::None;
		for (int i = 0; i < 2; i++)
		{
			wasPlanted[i] = true;
			heelBefore[i] = walker->Report().feet[i].heel;
			ballBefore[i] = walker->Report().feet[i].ball;
			slip[i] = 0;
			plantClock[i] = 1.0f;
		}
		// The legs ease onto the feet in the first solve (instant limbs), and the walker sees it in the next
		for (int i = 0; i < 10 && walker->Report().state == EWalkState::EasingIn; i++) Frame();
	}

	void Frame()
	{
		walker->Advance(dt, *pose, floor);
		Matrix4x4 model = walker->Model();
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, dt, IK::DollSurroundings{ floor });
		clock += dt;
		frames++;

		const IK::WalkReport& r = walker->Report();
		rigOutOfReach += rig->LastReport().limbsOutOfReach;

		// Each landing is of the other foot from the one before. Counted by landings, as a run swings both feet at once
		if (r.steps != stepsSeen)
		{
			if (lastStarted != EWalkSide::None && r.lastSwingFoot == lastStarted) alternationBreaks++;
			lastStarted = r.lastSwingFoot;
			swingsStarted++;
			stepsSeen = r.steps;
		}

		bool bothFlat = fabsf(r.feet[0].floorHeight) < 0.001f && fabsf(r.feet[1].floorHeight) < 0.001f;
		if (bothFlat) worstFlatDrop = WalkMax(worstFlatDrop, r.pelvisDrop);
		else worstStepDrop = WalkMax(worstStepDrop, r.pelvisDrop);

		for (int i = 0; i < 2; i++)
		{
			const IK::WalkFootReport& f = r.feet[i];
			int ankleBone = i == 0 ? 4 : 8;
			int ballBone = i == 0 ? 5 : 9;
			Vec3 ankle = BonePosition(*pose, model, ankleBone);
			worstTargetError = WalkMax(worstTargetError, Length(ankle - f.ankle));
			Vec3 ball = BonePosition(*pose, model, ballBone);
			worstToeBelow = WalkMax(worstToeBelow, (f.floorHeight + 0.01f) - ball.z); // the ball is 1 cm above the sole at the bind pose
			Vec3 up = Rotate3(model * pose->GetBoneWorld(ankleBone), Vec3{ 0, 0, 1 });
			worstSoleError = WalkMax(worstSoleError, AngleBetweenDegrees(up, f.soleUp));

			if (f.isPlanted)
			{
				if (!wasPlanted[i])
				{
					slip[i] = 0;
					plantClock[i] = 0;
					if (f.floorHeight > 0.01f) landingsAbove[i]++;
				}
				else
				{
					// The pivot of the frame: the ball while the heel is raised, else the heel
					slip[i] += f.roll.degrees > 0 ? Length(f.ball - ballBefore[i]) : Length(f.heel - heelBefore[i]);
					worstSlip = WalkMax(worstSlip, slip[i]);
				}
				plantClock[i] += dt;
				if (plantClock[i] > 0.4f && f.roll.degrees < 0) worstRollAfterLanding = WalkMax(worstRollAfterLanding, -f.roll.degrees); // the heel strike has laid down
			}
			else
			{
				maxToeOff = WalkMax(maxToeOff, f.roll.degrees);
				maxHeelStrike = WalkMax(maxHeelStrike, -f.roll.degrees);
			}
			wasPlanted[i] = f.isPlanted;
			heelBefore[i] = f.heel;
			ballBefore[i] = f.ball;
		}
	}

	// As Start, for a body moving at the velocity: the walk goes at once, with no easing in
	void StartMoving(Vec3 velocity, Vec3 at = Vec3{ 0, 0, 0 }, Degrees heading = Degrees{ 0 })
	{
		Matrix4x4 model = Matrix4x4::Translate(at) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ heading.degrees - 90.0f });
		pose->ClearIKCorrections();
		walker->StartMoving(*pose, model, floor, velocity);
		stepsSeen = 0;
		lastStarted = EWalkSide::None;
		for (int i = 0; i < 2; i++)
		{
			wasPlanted[i] = walker->Report().feet[i].isPlanted;
			heelBefore[i] = walker->Report().feet[i].heel;
			ballBefore[i] = walker->Report().feet[i].ball;
			slip[i] = 0;
			plantClock[i] = 1.0f;
		}
	}

	// Walks towards the point until the root is within arrive metres of it, or the time runs out. Returns false on time out
	bool WalkTo(Vec3 goal, float arrive, float maxSeconds, float speed = 0.9f)
	{
		for (float t = 0; t < maxSeconds; t += dt)
		{
			Vec3 r = walker->Report().root;
			Vec3 d{ goal.x - r.x, goal.y - r.y, 0 };
			if (Length(d) < arrive) return true;
			walker->SetIntent(IK::WalkIntent{ d, speed });
			Frame();
		}
		return false;
	}

	// Stops and waits until standing, or the time runs out
	bool StopAndSettle(float maxSeconds)
	{
		walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
		for (float t = 0; t < maxSeconds; t += dt)
		{
			Frame();
			if (walker->Report().state == EWalkState::Standing) return true;
		}
		return false;
	}

	void Print(cstr what) const
	{
		const IK::WalkReport& r = walker->Report();
		printf("Walk %s: %d frames, %d steps (%d forced), %d alternation breaks, %d out of reach (walker %d), heel slip %.4f mm, target error %.4f mm, flat pelvis drop %.4f m, step drop %.4f m, toe below floor %.4f mm, sole error %.3f deg, toe off %.1f deg, heel strike %.1f deg, roll after landing %.3f deg\n",
			what, frames, r.steps, r.forcedSteps, alternationBreaks, rigOutOfReach, r.outOfReachFrames, 1000.0f * worstSlip, 1000.0f * worstTargetError, worstFlatDrop, worstStepDrop, 1000.0f * worstToeBelow, worstSoleError, maxToeOff, maxHeelStrike, worstRollAfterLanding);
	}
};

void TestWalkErrors()
{
	using namespace IK;
	WalkBiped biped;
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	AutoFree<IDollWalker> walker = CreateDollWalker(*rig, biped.Array());
	AutoFree<Skinning::ISkeletonPose> pose = Skinning::CreateSkeletonPose(biped.Array());

	// The walker knows no bone names
	VALIDATE(Throws([&]() { walker->Start(*pose, Matrix4x4::Identity(), nullptr); }));
	VALIDATE(Throws([&]() { walker->SetLegs("thigh_l calf_l foot_x", "thigh_r calf_r foot_r"); }));  // no such bone
	VALIDATE(Throws([&]() { walker->SetLegs("thigh_l calf_l", "thigh_r calf_r foot_r"); }));         // two bones
	VALIDATE(Throws([&]() { walker->SetLegs("foot_l calf_l thigh_l", "thigh_r calf_r foot_r"); }));  // child to parent
	VALIDATE(Throws([&]() { walker->SetLegs("thigh_l calf_l foot_l", "thigh_l calf_l foot_l"); }));  // shared
	VALIDATE(Throws([&]() { walker->SetLegs("spine_01 neck_01 head", "thigh_r calf_r foot_r"); }));  // the 'foot' is above the 'hip'
	VALIDATE(Throws([&]() { walker->SetArms("upperarm_l lowerarm_l hand_q", ""); }));
	VALIDATE(walker->ArmOfChain("upperarm_l lowerarm_l hand_l") == EWalkSide::None);

	walker->SetLegs("thigh_l calf_l foot_l", "thigh_r calf_r foot_r");
	walker->SetArms("upperarm_l lowerarm_l hand_l", "");
	VALIDATE(walker->ArmOfChain("upperarm_l,lowerarm_l,hand_l") == EWalkSide::Left);
	VALIDATE(walker->ArmOfChain("upperarm_r lowerarm_r hand_r") == EWalkSide::None);
	VALIDATE(walker->ArmOfChain("nonsense") == EWalkSide::None);

	// A bad second arm changes neither
	VALIDATE(Throws([&]() { walker->SetArms("", "upperarm_r lowerarm_r hand_q"); }));
	VALIDATE(walker->ArmOfChain("upperarm_l lowerarm_l hand_l") == EWalkSide::Left);

	auto expectBad = [&](auto change)
		{
			WalkSettings s;
			change(s);
			return Throws([&]() { walker->SetSettings(s); });
		};
	VALIDATE(expectBad([](WalkSettings& s) { s.speed = -1; }));
	VALIDATE(expectBad([](WalkSettings& s) { s.stepSeconds = 0; }));
	VALIDATE(expectBad([](WalkSettings& s) { s.leashStartReach = 0.6f; s.leashEndReach = 0.5f; }));
	VALIDATE(expectBad([](WalkSettings& s) { s.maxAnklePitch = Degrees{ 95 }; }));
	VALIDATE(expectBad([](WalkSettings& s) { s.toeOffPitch = Degrees{ -5 }; }));
	VALIDATE(expectBad([](WalkSettings& s) { s.legStretch = std::numeric_limits<float>::quiet_NaN(); }));
	VALIDATE(expectBad([](WalkSettings& s) { s.turnRate = Degrees{ 0 }; }));
	WalkSettings good;
	walker->SetSettings(good);

	VALIDATE(Throws([&]() { walker->SetIntent(WalkIntent{ Vec3{ std::numeric_limits<float>::infinity(), 0, 0 }, 1 }); }));

	// A walker is made for the skeleton of its rig
	IKBiped small;
	VALIDATE(Throws([&]() { AutoFree<IDollWalker> w = CreateDollWalker(*rig, small.Array()); }));

	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	VALIDATE(Throws([&]() { floor->AddRamp(Vec2{ 0, 0 }, Vec2{ 0, 0.001f }, 1, 0, 0); }));
	VALIDATE(Throws([&]() { floor->AddRamp(Vec2{ 0, 0 }, Vec2{ 1, 0 }, 0, 0, 0.5f); }));
	VALIDATE(Throws([&]() { floor->AddRamp(Vec2{ 0, 0 }, Vec2{ 1, 0 }, 1, 0, 10); }));
	printf("Walk errors: passed\n");
}

void TestRampFloor()
{
	using namespace IK;
	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	floor->SetPlane(0, Vec3{ 0, 0, 1 });
	float rise = tanf(20.0f * DEGREES_TO_RADIANS_QUOTIENT());
	floor->AddRamp(Vec2{ 1, 2 }, Vec2{ 3, 2 }, 1.0f, 0, 2.0f * rise);
	FloorHit hit;
	VALIDATE(floor->TryGetFloor(Vec3{ 2, 2.3f, 1 }, Metres{ 1 }, Metres{ 2 }, OUT hit) && NearlyEqual(hit.height, rise, 1.0e-5f));
	VALIDATE(AngleBetweenDegrees(hit.normal, Vec3{ -sinf(20.0f * DEGREES_TO_RADIANS_QUOTIENT()), 0, cosf(20.0f * DEGREES_TO_RADIANS_QUOTIENT()) }) < 0.01f);
	VALIDATE(floor->TryGetFloor(Vec3{ 2, 2.6f, 1 }, Metres{ 1 }, Metres{ 2 }, OUT hit) && NearlyEqual(hit.height, 0, 1.0e-6f)); // beside the ramp
	VALIDATE(floor->TryGetFloor(Vec3{ 0.9f, 2, 1 }, Metres{ 1 }, Metres{ 2 }, OUT hit) && NearlyEqual(hit.height, 0, 1.0e-6f));  // before it
	printf("IK ramp floor: passed\n");
}

// Forwards 3.2 m over a 15 cm step 0.6 m deep, a 90 degree turn to the left, 1.5 m on, and a stop: the course of the headless doll.walk.sxy
void TestWalkCourse()
{
	WalkRun run;
	run.floor->AddStep(1.2f, -1.0f, 1.8f, 1.0f, 0.15f);
	run.Start();
	VALIDATE(run.walker->Report().state == EWalkState::Standing && run.frames == 2); // the instant legs warmed in the first solve
	VALIDATE(run.WalkTo(Vec3{ 3.2f, 0, 0 }, 0.3f, 10.0f));
	VALIDATE(run.WalkTo(Vec3{ 3.2f, 1.5f, 0 }, 0.3f, 10.0f));
	VALIDATE(run.StopAndSettle(5.0f));
	run.Print("course");

	const IK::WalkReport& r = run.walker->Report();
	VALIDATE(r.steps >= 8);
	VALIDATE(run.alternationBreaks == 0);
	VALIDATE(r.forcedSteps == 0);
	VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0);
	VALIDATE(run.worstSlip < 0.001f);
	VALIDATE(run.worstTargetError < 0.002f);
	VALIDATE(run.landingsAbove[0] + run.landingsAbove[1] >= 1);
	VALIDATE(run.worstFlatDrop < 0.065f); // the straight legged test biped bobs 5.4 cm walking straight at 0.9 m/s, heel raised; the U-turn dip was 0.11 m
	VALIDATE(run.worstToeBelow < 0.002f);
	VALIDATE(NearlyEqual(r.heading.degrees, 90.0f, 5.0f));
	VALIDATE(r.stagger <= run.walker->GetSettings().settleMetres && r.worstOffset <= run.walker->GetSettings().settleMetres);
	VALIDATE(r.feet[0].isPlanted && r.feet[1].isPlanted);

	// The arms swung: the hands were given targets, and ArmOfChain finds them
	VALIDATE(run.rig->Limbs().LimbWeight("upperarm_l lowerarm_l hand_l") > 0.99f);
	VALIDATE(run.walker->ArmOfChain("upperarm_r lowerarm_r hand_r") == EWalkSide::Right);

	run.walker->Stop();
	VALIDATE(run.walker->Report().state == EWalkState::Off);
	run.Frame();
	VALIDATE(run.rig->Limbs().LimbWeight("thigh_l calf_l foot_l") == 0); // instant limbs: cleared in one solve
	printf("Walk course: passed\n");
}

// To and fro over the step with sharp U-turns: the pelvis does not dip coming out of the turns, and no leg is out of reach after a step up
void TestWalkPatrol()
{
	WalkRun run;
	run.floor->AddStep(1.0f, -1.0f, 1.6f, 1.0f, 0.2f);
	run.Start();
	Vec3 a{ 0, 0, 0 }, b{ 2.5f, 0.3f, 0 };
	for (int leg = 0; leg < 6; leg++)
	{
		VALIDATE(run.WalkTo((leg & 1) ? a : b, 0.3f, 15.0f));
	}
	VALIDATE(run.StopAndSettle(6.0f));
	run.Print("patrol");
	const IK::WalkReport& r = run.walker->Report();
	VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0);
	VALIDATE(run.worstSlip < 0.001f);
	VALIDATE(run.worstFlatDrop < 0.065f); // the straight legged test biped bobs 5.4 cm walking straight at 0.9 m/s, heel raised; the U-turn dip was 0.11 m
	VALIDATE(r.forcedSteps == 0);
	printf("Walk patrol: passed\n");
}

// Up a 18 degree ramp: planted feet lie on it, within the ankle limits, and swinging feet roll
void TestWalkSlope()
{
	float slopeDegrees = 18.0f;
	float slope = slopeDegrees * DEGREES_TO_RADIANS_QUOTIENT();
	Vec3 rampNormal{ -sinf(slope), 0, cosf(slope) };

	for (int pass = 0; pass < 2; pass++)
	{
		WalkRun run;
		IK::WalkSettings s = run.walker->GetSettings();
		if (pass == 1) s.maxAnklePitch = Degrees{ 10 };
		run.walker->SetSettings(s);
		run.floor->AddRamp(Vec2{ 0.5f, 0 }, Vec2{ 3.5f, 0 }, 2.0f, 0, 3.0f * tanf(slope));
		run.Start();
		VALIDATE(run.WalkTo(Vec3{ 2.0f, 0, 0 }, 0.05f, 10.0f, 0.6f));
		VALIDATE(run.StopAndSettle(5.0f));
		for (int i = 0; i < 30; i++) run.Frame();
		run.Print(pass == 0 ? "up a ramp" : "up a ramp, ankles limited to 10 degrees");

		const IK::WalkReport& r = run.walker->Report();
		VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0);
		VALIDATE(run.worstSlip < 0.001f);
		VALIDATE(run.worstSoleError < 1.0f);
		for (int i = 0; i < 2; i++)
		{
			const IK::WalkFootReport& f = r.feet[i];
			VALIDATE(f.isPlanted && f.floorHeight > 0.2f);
			VALIDATE(AngleBetweenDegrees(f.floorNormal, rampNormal) < 0.01f);
			float error = AngleBetweenDegrees(f.soleUp, rampNormal);
			if (pass == 0)
			{
				VALIDATE(error < 0.5f);
				VALIDATE(NearlyEqual(f.slopePitch.degrees, -slopeDegrees, 0.5f)); // toes up the ramp
			}
			else
			{
				VALIDATE(NearlyEqual(f.slopePitch.degrees, -10.0f, 0.01f));
				VALIDATE(NearlyEqual(error, slopeDegrees - 10.0f, 0.5f));
			}
			VALIDATE(fabsf(f.slopeRoll.degrees) < 3.0f); // the feet end a few degrees off the line up the ramp as she homes on the goal, which rolls them a little across it
		}
	}
	printf("Walk slope: passed\n");
}

// Heel strike and toe off: a swinging foot points its toes down as it pushes off and up as it lands, and lies flat soon after landing, the heel staying put
void TestWalkRoll()
{
	WalkRun run;
	run.Start();
	IK::WalkSettings s = run.walker->GetSettings();
	float toeOff = s.toeOffPitch.degrees, heelStrike = s.heelStrikePitch.degrees;

	// Samples of the roll of swinging feet early and late in the swing
	float earliest = 0, latest = 0;
	int early = 0, late = 0;
	for (float t = 0; t < 4.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();
		const IK::WalkReport& r = run.walker->Report();
		if (r.swingFoot == EWalkSide::None) continue;
		const IK::WalkFootReport& f = r.feet[r.swingFoot == EWalkSide::Left ? 0 : 1];
		if (r.swingProgress > 0.1f && r.swingProgress < 0.2f) { earliest += f.roll.degrees; early++; }
		if (r.swingProgress > 0.92f && r.swingProgress < 1.0f) { latest += f.roll.degrees; late++; }
	}
	VALIDATE(run.StopAndSettle(5.0f));
	for (int i = 0; i < 30; i++) run.Frame();
	run.Print("roll");
	VALIDATE(early > 0 && late > 0);
	earliest /= early;
	latest /= late;
	printf("Walk roll: toe off %.1f deg at 10-20%% of the swing, %.1f deg at 92-100%%\n", earliest, latest);
	VALIDATE(earliest > 0.8f * toeOff);
	VALIDATE(latest < -0.8f * heelStrike);
	VALIDATE(NearlyEqual(run.maxToeOff, toeOff, 0.5f));
	VALIDATE(run.maxHeelStrike > 0.95f * heelStrike && run.maxHeelStrike <= heelStrike + 0.01f);
	VALIDATE(run.worstRollAfterLanding < 0.5f);
	VALIDATE(run.worstSlip < 0.001f);
	VALIDATE(run.worstSoleError < 1.0f);
	VALIDATE(run.worstToeBelow < 0.002f);
	const IK::WalkReport& r = run.walker->Report();
	VALIDATE(fabsf(r.feet[0].roll.degrees) < 0.01f && fabsf(r.feet[1].roll.degrees) < 0.01f);
	printf("Walk roll: passed\n");
}

// An arm the host uses is left alone, and swings again once it is free
void TestWalkBusyArm()
{
	WalkRun run;
	run.Start();
	run.walker->SetArmBusy(EWalkSide::Left, true);

	// The host holds the left hand out in front of its shoulder, a frame behind the body as it walks: a frame's travel is 15 mm
	Vec3 reachOut{ 0.3f, 0, -0.15f };
	Vec3 held{ 0,0,0 };
	for (int i = 0; i < 60; i++)
	{
		held = BonePosition(*run.pose, run.walker->Model(), 14) + run.walker->ToWorldDirection(reachOut);
		run.rig->Limbs().SetLimbTarget("upperarm_l lowerarm_l hand_l", held, Vec3{ 0, 0, 1 }, 1);
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();
	}
	Vec3 hand = BonePosition(*run.pose, run.walker->Model(), 16);
	VALIDATE(Length(hand - held) < 0.02f);
	run.walker->SetArmBusy(EWalkSide::Left, false);
	run.Frame();
	hand = BonePosition(*run.pose, run.walker->Model(), 16);
	Vec3 wanted = BonePosition(*run.pose, run.walker->Model(), 14) + run.walker->ToWorldDirection(reachOut);
	VALIDATE(Length(hand - wanted) > 0.05f);
	printf("Walk busy arm: passed\n");
}

// ---- Any direction, running, landings, lean and eyes ----

// Gathers what the locomotion tests check, a frame at a time
struct LocoWatch
{
	float minGap = 1.0e9f;        // footGap while moving
	float maxHeadingOff = 0;      // how far the heading strayed from a held facing, degrees
	float maxSpeed = 0;           // the speed along the velocity
	float maxLandingRoll = -90;   // roll of a foot on its landing frame, toes down positive
	float minLandingRoll = 90;
	float maxAnkleLift = 0;       // a swinging ankle target above its floor, less the ankle height of a planted one
	int32 airborneFrames = 0;
	bool planted[2] = { true, true };

	void Watch(WalkRun& run, float facingDegrees, bool checkHeading)
	{
		const IK::WalkReport& r = run.walker->Report();
		if (r.state == EWalkState::Walking && Length(r.velocity) > 0.2f) minGap = WalkMin(minGap, r.footGap);
		if (checkHeading)
		{
			float off = fabsf(fmodf(r.heading.degrees - facingDegrees + 540.0f, 360.0f) - 180.0f);
			maxHeadingOff = WalkMax(maxHeadingOff, off);
		}
		maxSpeed = WalkMax(maxSpeed, Length(r.velocity));
		if (r.isAirborne) airborneFrames++;
		for (int i = 0; i < 2; i++)
		{
			const IK::WalkFootReport& f = r.feet[i];
			if (f.isPlanted && !planted[i])
			{
				maxLandingRoll = WalkMax(maxLandingRoll, f.roll.degrees);
				minLandingRoll = WalkMin(minLandingRoll, f.roll.degrees);
			}
			if (!f.isPlanted) maxAnkleLift = WalkMax(maxAnkleLift, f.ankle.z - f.floorHeight - 0.05f); // the biped's ankle is 5 cm above its sole
			planted[i] = f.isPlanted;
		}
	}
};

// Strafes left and right and backpedals while facing +X: the feet never cross, the facing holds, the body goes the way it is asked, slower than a walk forwards
void TestWalkAnyDirection()
{
	struct Case { cstr name; Vec3 direction; float fraction; bool backwards; };
	const Case cases[3] =
	{
		{ "strafe left", Vec3{ 0, 1, 0 }, 0.6f, false },
		{ "strafe right", Vec3{ 0, -1, 0 }, 0.6f, false },
		{ "backpedal", Vec3{ -1, 0, 0 }, 0.55f, true },
	};

	for (const Case& c : cases)
	{
		WalkRun run;
		run.Start();
		LocoWatch watch;
		for (int i = 0; i < 240; i++)
		{
			run.walker->SetIntent(IK::WalkIntent{ c.direction, 0.9f, Vec3{ 1, 0, 0 } });
			run.Frame();
			watch.Watch(run, 0, true);
		}
		const IK::WalkReport& r = run.walker->Report();
		Vec3 travelled = r.root;
		VALIDATE(r.hasFacing);
		VALIDATE(run.StopAndSettle(4.0f));
		run.Print(c.name);
		printf("Walk %s: travelled (%.3f %.3f) m, top speed %.3f m/s, heading off %.2f deg, least foot gap %.4f m, crossovers %d, landing roll %.1f to %.1f deg\n",
			c.name, travelled.x, travelled.y, watch.maxSpeed, watch.maxHeadingOff, watch.minGap, run.walker->Report().crossoverFrames, watch.minLandingRoll, watch.maxLandingRoll);

		float along = Dot(Vec3{ travelled.x, travelled.y, 0 }, c.direction);
		VALIDATE(along > 1.2f && along < 0.9f * c.fraction * 4.0f + 0.1f);                  // 4 s at up to the capped speed
		VALIDATE(fabsf(Dot(Vec3{ travelled.x, travelled.y, 0 }, Cross(c.direction, Vec3{ 0, 0, 1 }))) < 0.1f); // straight
		VALIDATE(watch.maxSpeed < 0.9f * c.fraction + 0.05f);
		VALIDATE(watch.maxHeadingOff < 1.0f);
		VALIDATE(run.walker->Report().crossoverFrames == 0);
		VALIDATE(watch.minGap > 0.06f - 0.005f);
		VALIDATE(run.alternationBreaks == 0 && run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);
		VALIDATE(run.worstSlip < 0.001f && run.worstTargetError < 0.0005f && run.worstToeBelow < 0.001f);
		VALIDATE(watch.airborneFrames == 0);
		if (c.backwards) VALIDATE(watch.maxLandingRoll > 5.0f);  // ball first
		else VALIDATE(watch.maxLandingRoll < 3.0f && watch.minLandingRoll > -3.0f); // pure strafe: the heel strike is mostly gone
		printf("Walk %s: passed\n", c.name);
	}
}

// Turns 180 degrees on the spot: the feet pivot in steps, the body stays where it is, and stands facing the other way
void TestWalkPivot()
{
	WalkRun run;
	run.Start();
	Vec3 startRoot = run.walker->Report().root;
	float worstDrift = 0;
	bool settled = false;
	for (int i = 0; i < 600 && !settled; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0, Vec3{ -1, 0.0001f, 0 } });
		run.Frame();
		const IK::WalkReport& r = run.walker->Report();
		worstDrift = WalkMax(worstDrift, Length(Vec3{ r.root.x - startRoot.x, r.root.y - startRoot.y, 0 }));
		settled = r.state == EWalkState::Standing && fabsf(fabsf(r.heading.degrees) - 180.0f) < 0.5f && i > 10;
	}
	const IK::WalkReport& r = run.walker->Report();
	run.Print("pivot");
	printf("Walk pivot: heading %.2f deg after %.2f s, drift %.4f m, %d steps\n", r.heading.degrees, run.frames * run.dt, worstDrift, r.steps);
	VALIDATE(settled);
	VALIDATE(r.steps >= 3);
	VALIDATE(worstDrift < 0.15f);
	VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0 && run.worstTargetError < 0.0005f);
	VALIDATE(run.worstSlip < 0.001f);
	VALIDATE(fabsf(Dot(r.feet[0].heel - r.feet[1].heel, r.forward)) < 0.1f); // the feet end side by side across the new facing
	printf("Walk pivot: passed\n");
}

// Looking round on the spot with a facing, as a first person body does: a facing within the dead zone is a turn of the head and the feet stay; beyond it the body turns, the torso twisting to the view so the arms are
// never far from it while the pelvis and feet catch up, even if the view flicks round faster than the feet can step
void TestWalkFreeLook()
{
	struct Look { cstr name; float degrees; float seconds; float hold; };
	const Look looks[] =
	{
		{ "30 degrees, a head turn", 30.0f, 0.5f, 1.0f },
		{ "90 degrees", 90.0f, 1.5f, 3.0f },
		{ "-135 degrees", -135.0f, 1.0f, 3.0f },
		{ "180 degrees", 180.0f, 3.0f, 3.0f },
		{ "180 degree flick", 180.0f, 0.15f, 3.0f },
	};

	const float zone = 40.0f, maxTwist = 80.0f;

	for (const Look& look : looks)
	{
		WalkRun run;
		run.rig->Spine().SetLeanSpine("spine_01");
		IK::WalkSettings ws = run.walker->GetSettings();
		ws.pivotTurnRate = Degrees{ 360.0f };
		ws.facingDeadZone = Degrees{ zone };
		ws.maxTorsoTwist = Degrees{ maxTwist };
		run.walker->SetSettings(ws);
		run.Start();

		auto torsoYaw = [&]() -> float
		{
			Matrix4x4 model = run.walker->Model();
			Vec3 left = BonePosition(*run.pose, model, 17) - BonePosition(*run.pose, model, 14); // the biped's upperarm_r is on the doll's left
			return atan2f(-left.x, left.y) / DEGREES_TO_RADIANS_QUOTIENT(); // forward is the left turned a quarter clockwise
		};

		auto wrap = [](float a) { while (a > 180.0f) a -= 360.0f; while (a < -180.0f) a += 360.0f; return a; };

		for (int i = 0; i < 30; i++)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0, Vec3{ 1, 0, 0 } });
			run.Frame();
		}

		int32 stepsBefore = run.walker->Report().steps;
		float view = 0;
		float worstTorso = 0, worstBody = 0;
		bool wasHolding = true, isHoldingAtEnd = false;
		for (float t = 0; t < look.seconds + look.hold; t += run.dt)
		{
			view = look.degrees * (t < look.seconds ? (t + run.dt) / look.seconds : 1.0f);
			float radians = view * DEGREES_TO_RADIANS_QUOTIENT();
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0, Vec3{ cosf(radians), sinf(radians), 0 } });
			run.Frame();

			const IK::WalkReport& r = run.walker->Report();
			worstTorso = WalkMax(worstTorso, fabsf(wrap(view - torsoYaw())));
			worstBody = WalkMax(worstBody, fabsf(wrap(view - r.heading.degrees)));
			wasHolding = wasHolding && r.isHoldingFacing;
			isHoldingAtEnd = r.isHoldingFacing;
		}

		const IK::WalkReport& r = run.walker->Report();
		float endTorso = fabsf(wrap(view - torsoYaw()));
		float endBody = fabsf(wrap(view - r.heading.degrees));
		printf("Walk free look %s: torso within %.1f deg of the view (pelvis %.1f), at the end torso %.2f pelvis %.2f twist %.2f, %d steps, %s\n", look.name, worstTorso, worstBody, endTorso, endBody, r.torsoTwist.degrees, r.steps - stepsBefore, r.state == EWalkState::Standing ? "standing" : "not settled");

		if (fabsf(look.degrees) < zone)
		{
			VALIDATE(wasHolding && isHoldingAtEnd);                        // a head turn: the body kept its heading
			VALIDATE(r.steps == stepsBefore);                              // the feet did not move
			VALIDATE(worstBody > fabsf(look.degrees) - 1.0f && endBody > fabsf(look.degrees) - 1.0f);
			VALIDATE(fabsf(r.torsoTwist.degrees) < 0.01f);
		}
		else
		{
			VALIDATE(endBody < 1.0f && endTorso < 1.0f);                   // the body ends facing the view
			VALIDATE(r.state == EWalkState::Standing);
			VALIDATE(fabsf(r.torsoTwist.degrees) < 0.05f);
			VALIDATE(r.steps - stepsBefore >= 2);
		}

		// The torso is never further from the view than the dead zone, or than the view is beyond what the twist covers, with a little for the twist easing
		float bound = WalkMax(zone, worstBody - maxTwist) + 12.0f;
		VALIDATE(worstTorso < bound);
		VALIDATE(worstTorso < 66.0f);
		VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0 && run.worstSlip < 0.001f);
	}

	// With no dead zone or twist, as before, the body turns to every change of facing and the torso stays with the pelvis
	{
		WalkRun run;
		run.rig->Spine().SetLeanSpine("spine_01");
		run.Start();
		for (int i = 0; i < 40; i++)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0, Vec3{ cosf(0.5f), sinf(0.5f), 0 } });
			run.Frame();
		}
		VALIDATE(run.walker->Report().torsoTwist.degrees == 0 && !run.walker->Report().isHoldingFacing);
		VALIDATE(fabsf(run.walker->Report().heading.degrees - 28.65f) < 1.0f);
	}

	// Errors
	{
		WalkRun run;
		IK::WalkSettings ws = run.walker->GetSettings();
		ws.facingDeadZone = Degrees{ 95.0f };
		VALIDATE(Throws([&]() { run.walker->SetSettings(ws); }));
		ws.facingDeadZone = Degrees{ 40.0f };
		ws.maxTorsoTwist = Degrees{ 130.0f };
		VALIDATE(Throws([&]() { run.walker->SetSettings(ws); }));
		VALIDATE(Throws([&]() { run.rig->Spine().SetBodyTwist(Degrees{ 130.0f }); }));
		VALIDATE(Throws([&]() { run.rig->Spine().SetBodyTwist(Degrees{ NAN }); }));
	}

	printf("Walk free look: passed\n");
}

// Runs: above runThresholdSpeed the gait blends to a run with a flight phase, a higher lift and longer strides, then slows back to a walk and stops
void TestWalkRun()
{
	WalkRun run;
	run.Start();
	LocoWatch walkWatch, runWatch, backWatch;
	for (int i = 0; i < 120; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();
		walkWatch.Watch(run, 0, false);
	}
	VALIDATE(run.walker->Report().runBlend == 0 && run.walker->Report().flightFrames == 0);
	int32 stepsBefore = run.walker->Report().steps;
	float maxBlend = 0;
	for (int i = 0; i < 300; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 3.0f });
		run.Frame();
		if (i > 120) runWatch.Watch(run, 0, false);
		maxBlend = WalkMax(maxBlend, run.walker->Report().runBlend);
	}
	int32 flights = run.walker->Report().flightFrames;
	int32 runSteps = run.walker->Report().steps - stepsBefore;
	int32 landingsRunning = run.walker->Report().landings;
	for (int i = 0; i < 240; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();
		if (i > 150) backWatch.Watch(run, 0, false);
	}
	float blendAfter = run.walker->Report().runBlend;
	int32 flightsAfter = run.walker->Report().flightFrames;
	VALIDATE(run.StopAndSettle(4.0f));
	run.Print("run");
	printf("Walk run: blend %.3f, %d flight frames (%d airborne in the last 3 s), %d steps in 5 s, top speed %.3f m/s, lift %.3f m (walk %.3f m), %d landings, back to a walk: blend %.3f, speed %.3f m/s, %d new flight frames\n",
		maxBlend, flights, runWatch.airborneFrames, runSteps, runWatch.maxSpeed, runWatch.maxAnkleLift, walkWatch.maxAnkleLift, landingsRunning, blendAfter, backWatch.maxSpeed, run.walker->Report().flightFrames - flightsAfter);
	VALIDATE(maxBlend > 0.99f);
	VALIDATE(flights > 20 && runWatch.airborneFrames > 10);
	VALIDATE(runWatch.maxSpeed > 2.7f && runWatch.maxSpeed < 3.1f);
	VALIDATE(runWatch.maxAnkleLift > walkWatch.maxAnkleLift + 0.04f);
	VALIDATE(landingsRunning > 3);
	VALIDATE(blendAfter < 0.05f && backWatch.maxSpeed < 0.95f && backWatch.airborneFrames == 0);
	VALIDATE(run.alternationBreaks == 0 && run.walker->Report().forcedSteps == 0);
	VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);
	VALIDATE(run.worstSlip < 0.001f && run.worstToeBelow < 0.001f);
	printf("Walk run: passed\n");
}

// The pace a first person body gives the walker (HV's PaceWalkForFirstPerson with a walk of 1.4 m/s and the run speed given: the biped's short legs run to about 3.5 m/s, a person's to more): crisp strides, acceleration and turns, and a run threshold just over the walk
void PaceLikeFirstPerson(IK::WalkSettings& s, float runSpeed)
{
	s.speed = 1.4f;
	s.stepSeconds = 0.42f;
	float stride = s.speed * (s.stepSeconds + s.doubleSupportSeconds) * 1.02f;
	if (s.maxStepMetres < stride) s.maxStepMetres = stride;
	if (s.acceleration < 6.0f) s.acceleration = 6.0f;
	s.turnRate = Degrees{ 360.0f };
	s.pivotTurnRate = Degrees{ 360.0f };
	s.runSpeed = runSpeed;
	s.runThresholdSpeed = s.speed + 0.1f;
	float runStride = s.runSpeed * (s.runStepSeconds - s.runFlightSeconds) * 1.02f;
	if (s.runMaxStepMetres < runStride) s.runMaxStepMetres = runStride;
	if (s.runAcceleration < 8.0f) s.runAcceleration = 8.0f;
}

// A walk started under a body that is already moving (StartMoving) keeps the speed and the stride from its first frame: the legs take their targets at once, the run is blended in, and the body holds the pace asked for,
// where a walk that starts from rest (Start) eases the legs in for a second, waits for them, and then has to get up to speed with a foot held back by the leash, so a player who runs from the start is far ahead of it
void TestWalkLaunch()
{
	struct Case { float speed; };
	const Case cases[] = { { 1.2f }, { 1.6f }, { 2.0f }, { 2.5f }, { 3.0f }, { 6.0f } };
	for (const Case& c : cases)
	{
		WalkRun run;
		IK::WalkSettings ws = run.walker->GetSettings();
		PaceLikeFirstPerson(ws, 3.0f);
		run.walker->SetSettings(ws);

		// Limbs ease in at the rig's default rate, as they do in a game, so that the snap of the legs is seen
		IK::HandSettings hs = run.rig->Limbs().GetHandSettings();
		hs.limbBlendRate = 4.0f;
		run.rig->Limbs().SetHandSettings(hs);

		float goal = c.speed < ws.runSpeed ? c.speed : ws.runSpeed;
		run.StartMoving(Vec3{ c.speed, 0, 0 });
		const IK::WalkReport& start = run.walker->Report();
		VALIDATE(start.state == EWalkState::Walking);
		VALIDATE(fabsf(start.speed - goal) < 0.01f);
		VALIDATE((c.speed > ws.runThresholdSpeed) == (start.runBlend > 0.99f));
		VALIDATE(start.swingFoot != EWalkSide::None);

		float lowest = 1.0e9f, highest = 0, legWeightAfterFirstSolve = 0;
		Vec3 rootBefore = start.root;
		LocoWatch watch;
		for (float t = 0; t < 4.0f; t += run.dt)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, c.speed });
			run.Frame();
			if (t < run.dt) legWeightAfterFirstSolve = run.rig->Limbs().LimbWeight("thigh_l calf_l foot_l");
			watch.Watch(run, 0, false);
			float v = run.walker->Report().speed;
			if (t > 0.3f)
			{
				lowest = WalkMin(lowest, v);
				highest = WalkMax(highest, v);
			}
		}

		const IK::WalkReport& r = run.walker->Report();
		float travelled = r.root.x - rootBefore.x;
		printf("Walk launch at %.1f m/s: speed %.3f to %.3f m/s after 0.3 s, travelled %.2f m in 4 s (%.2f at the pace), %d steps, %d flight frames, %d forced steps, %d alternation breaks, %d out of reach (walker %d), slip %.4f mm, toe below floor %.4f mm\n",
			c.speed, lowest, highest, travelled, goal * 4.0f, r.steps, r.flightFrames, r.forcedSteps, run.alternationBreaks, run.rigOutOfReach, r.outOfReachFrames, 1000.0f * run.worstSlip, 1000.0f * run.worstToeBelow);
		VALIDATE(legWeightAfterFirstSolve > 0.99f);
		VALIDATE(lowest > 0.93f * goal && highest < 1.02f * goal + 0.05f);
		VALIDATE(travelled > goal * 4.0f - 0.35f && travelled < goal * 4.0f + 0.35f);
		VALIDATE(run.alternationBreaks == 0 && r.forcedSteps == 0);
		VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0);
		VALIDATE(run.worstSlip < 0.001f && run.worstToeBelow < 0.001f);
		if (c.speed > ws.runThresholdSpeed)
		{
			VALIDATE(r.flightFrames > 20 && watch.airborneFrames > 10);
		}
	}

	// A launch under a strafing body keeps the feet apart, and one at under 5 cm a second is a plain start that eases in
	{
		WalkRun run;
		IK::WalkSettings ws = run.walker->GetSettings();
		PaceLikeFirstPerson(ws, 3.0f);
		run.walker->SetSettings(ws);
		run.StartMoving(Vec3{ 0, 0.8f, 0 });
		LocoWatch watch;
		for (float t = 0; t < 3.0f; t += run.dt)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 1, 0 }, 0.8f, Vec3{ 1, 0, 0 } });
			run.Frame();
			watch.Watch(run, 0, true);
		}
		const IK::WalkReport& r = run.walker->Report();
		printf("Walk launch strafing: speed %.3f m/s, foot gap at least %.3f m, %d crossovers, heading off by %.1f degrees\n", watch.maxSpeed, watch.minGap, r.crossoverFrames, watch.maxHeadingOff);
		VALIDATE(r.crossoverFrames == 0 && watch.maxHeadingOff < 6.0f);
		VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0 && run.worstSlip < 0.001f);

		WalkRun still;
		still.StartMoving(Vec3{ 0.01f, 0, 0 });
		VALIDATE(still.walker->Report().state == EWalkState::EasingIn);
		bool threw = false;
		try { still.walker->StartMoving(*still.pose, Matrix4x4::Identity(), still.floor, Vec3{ NAN, 0, 0 }); } catch (IException&) { threw = true; }
		VALIDATE(threw);
	}

	printf("Walk launch: passed\n");
}

// A run holds its pace: the planted leg of a run trails the hip for most of a stance, and the walk's leash on it held the body back until the other foot landed, so a run over about 3.2 m/s stalled, the speed falling to 0
// and the walk's host restarting it. At 3.5, 4 and 4.5 m/s (a stride of about 1 m at 4.5, which the run's leash has to let the planted foot trail by half of), from a start under the body that is already at the pace and from a plain start, the body keeps the pace once it has it, with every step reached
void TestWalkRunHoldsPace()
{
	const float speeds[] = { 3.5f, 4.0f, 4.5f };
	for (float v : speeds)
	{
		for (int launched = 0; launched < 2; launched++)
		{
			WalkRun run;
			IK::WalkSettings ws = run.walker->GetSettings();
			PaceLikeFirstPerson(ws, v);
			run.walker->SetSettings(ws);
			if (launched) run.StartMoving(Vec3{ v, 0, 0 });
			else run.Start();

			float slowest = 1.0e9f, highest = 0;
			int32 stalls = 0;
			int32 rigOutOfReachSettled = -1, walkerOutOfReachSettled = -1;
			float x0 = run.walker->Report().root.x;
			const float seconds = 7.0f, settleSeconds = launched ? 1.0f : 3.5f;
			LocoWatch watch;
			for (float t = 0; t < seconds; t += run.dt)
			{
				run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, v });
				run.Frame();
				watch.Watch(run, 0, false);
				if (t > settleSeconds)
				{
					if (rigOutOfReachSettled < 0)
					{
						rigOutOfReachSettled = run.rigOutOfReach;
						walkerOutOfReachSettled = run.walker->Report().outOfReachFrames;
					}
					float s = run.walker->Report().speed;
					slowest = WalkMin(slowest, s);
					highest = WalkMax(highest, s);
					if (s < 0.8f * v) stalls++;
				}
			}

			const IK::WalkReport& r = run.walker->Report();
			printf("Walk run holds %.1f m/s %s: speed %.3f to %.3f m/s after %.1f s, %d frames under 80%%, %d steps, %d flight frames, %d out of reach (walker %d), %d forced steps, slip %.4f mm\n",
				v, launched ? "from a launch" : "from a plain start", slowest, highest, settleSeconds, stalls, r.steps, r.flightFrames, run.rigOutOfReach, r.outOfReachFrames, r.forcedSteps, 1000.0f * run.worstSlip);
			VALIDATE(stalls == 0 && slowest > 0.97f * v && highest < 1.03f * v);
			VALIDATE(r.root.x - x0 > v * (seconds - (launched ? 0.3f : 2.0f)));
			VALIDATE(run.alternationBreaks == 0 && r.forcedSteps == 0);
			// Launched, no leg is ever out of reach. From rest the run speeds up at runAcceleration faster than the gait blends to a run (runBlendRate), and at 4.5 m/s a leg of the biped may miss its target for a frame then,
			// as the pelvis meets maxPelvisDropMetres; once running, never
			VALIDATE(run.rigOutOfReach == rigOutOfReachSettled && r.outOfReachFrames == walkerOutOfReachSettled);
			VALIDATE(launched ? (run.rigOutOfReach == 0 && r.outOfReachFrames == 0) : (rigOutOfReachSettled <= 1 && walkerOutOfReachSettled <= 1));
			VALIDATE(run.worstSlip < 0.001f && run.worstToeBelow < 0.001f);
			VALIDATE(r.flightFrames > 60 && watch.airborneFrames > 30);
		}
	}

	printf("Walk run holds pace: passed\n");
}

// The pelvis of a steady run, watched from outside: the height the gait asks of the pelvis each frame (the root less the drop the legs needed, plus the landing dip: stance floor less crouch plus the bounce, as WalkReport.pelvisDrop has it), whether both feet are in the air, and the frames a foot lands on
struct RunBounceTrace
{
	enum { CAPACITY = 600 };
	int32 count = 0;
	float z[CAPACITY];
	bool airborne[CAPACITY];
	bool landed[CAPACITY];
	int32 leftLandings = 0;

	void Add(float height, bool isAirborne, bool isLanding)
	{
		if (count < CAPACITY)
		{
			z[count] = height;
			airborne[count] = isAirborne;
			landed[count] = isLanding;
			count++;
		}
	}
};

struct RunBounceStats
{
	int32 steps = 0;                 // landings in the trace
	int32 maxima = 0, minima = 0;    // swings of the pelvis of at least a millimetre, top and bottom
	int32 intervals = 0;             // the whole steps between landings that were measured
	int32 peaksOutOfFlight = 0;      // steps whose highest frame was not in the flight (a frame either side allowed)
	int32 troughsOutOfStance = 0;    // steps whose lowest frame was not on the ground (a frame either side allowed)
	float landingJump = 0;           // the largest change of pelvis height between frames, on the frames a foot lands (the one before, that frame, the one after)
	float otherJump = 0;             // the largest change between any other frames
	float worstPeakOffset = 0;       // how far, as a fraction of the step, the highest frame was from the middle of the flight
	float worstTroughOffset = 0;     // and the lowest from the middle of the stance
	float bounce = 0;                // the largest height less the smallest
};

RunBounceStats AnalyseRunBounce(const RunBounceTrace& trace, float swing = 0.001f)
{
	RunBounceStats s;
	const int32 n = trace.count;
	float lo = 1.0e9f, hi = -1.0e9f;
	for (int32 i = 0; i < n; i++)
	{
		lo = WalkMin(lo, trace.z[i]);
		hi = WalkMax(hi, trace.z[i]);
		if (trace.landed[i]) s.steps++;
	}
	s.bounce = hi - lo;

	for (int32 i = 1; i < n; i++)
	{
		float jump = fabsf(trace.z[i] - trace.z[i - 1]);
		bool isLanding = trace.landed[i] || trace.landed[i - 1] || (i + 1 < n && trace.landed[i + 1]);
		if (isLanding) s.landingJump = WalkMax(s.landingJump, jump);
		else s.otherJump = WalkMax(s.otherJump, jump);
	}

	// Swings of at least swing, a millimetre unless asked for more: a turn is counted once the height has come back from its extreme by that much
	float top = trace.z[0], bottom = trace.z[0];
	int32 direction = 0;
	for (int32 i = 1; i < n; i++)
	{
		top = WalkMax(top, trace.z[i]);
		bottom = WalkMin(bottom, trace.z[i]);
		if (direction >= 0 && trace.z[i] < top - swing)
		{
			if (direction > 0) s.maxima++;
			direction = -1;
			bottom = trace.z[i];
		}
		else if (direction <= 0 && trace.z[i] > bottom + swing)
		{
			if (direction < 0) s.minima++;
			direction = 1;
			top = trace.z[i];
		}
	}

	int32 lands[64];
	int32 landCount = 0;
	for (int32 i = 0; i < n && landCount < 64; i++)
	{
		if (trace.landed[i]) lands[landCount++] = i;
	}

	for (int32 k = 0; k + 1 < landCount; k++)
	{
		int32 from = lands[k], to = lands[k + 1];
		int32 length = to - from;
		int32 firstAir = -1, lastAir = -1;
		int32 high = from, low = from;
		for (int32 i = from; i < to; i++)
		{
			if (trace.airborne[i])
			{
				if (firstAir < 0) firstAir = i;
				lastAir = i;
			}
			if (trace.z[i] > trace.z[high]) high = i;
			if (trace.z[i] < trace.z[low]) low = i;
		}

		if (firstAir < 0 || length < 4)
		{
			continue; // no flight between these landings: nothing to compare with
		}

		s.intervals++;
		float midFlight = 0.5f * (float)(firstAir + lastAir);
		float midStance = 0.5f * (float)(from + firstAir);
		bool onGround = low >= from && low <= firstAir;
		if (!(high >= firstAir - 1 && high <= lastAir + 1)) s.peaksOutOfFlight++;
		if (!onGround) s.troughsOutOfStance++;
		s.worstPeakOffset = WalkMax(s.worstPeakOffset, fabsf((float)high - midFlight) / (float)length);
		s.worstTroughOffset = WalkMax(s.worstTroughOffset, fabsf((float)low - midStance) / (float)length);
	}

	return s;
}

// A run at a steady speed bounces the pelvis once a step: highest in the flight, lowest in mid stance, and smoothly, with no jump as a foot lands.
// Watched from outside, in the walk report, at the speeds of the Animatrix presets for a jog, a run and a sprint. The height asked of the pelvis is tested, not the posed bone, which the reach of the legs holds down as they stretch
void TestWalkRunBounce()
{
	const float speeds[] = { 2.6f, 3.5f, 4.5f };
	for (float v : speeds)
	{
		WalkRun run;
		IK::WalkSettings ws = run.walker->GetSettings();
		PaceLikeFirstPerson(ws, v);
		run.walker->SetSettings(ws);
		run.StartMoving(Vec3{ v, 0, 0 });

		RunBounceTrace trace;
		const float settleSeconds = 2.0f, seconds = 6.0f;
		int32 stepsBefore = 0;
		for (float t = 0; t < settleSeconds + seconds; t += run.dt)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, v });
			run.Frame();
			const IK::WalkReport& r = run.walker->Report();
			if (t >= settleSeconds)
			{
				if (trace.count == 0) stepsBefore = r.steps;
				bool isLanding = r.steps != stepsBefore;
				stepsBefore = r.steps;
				if (isLanding && r.lastSwingFoot == EWalkSide::Left) trace.leftLandings++;
				trace.Add(r.root.z + r.landingDip + r.pelvisDrop, r.isAirborne, isLanding);
			}
		}

		RunBounceStats s = AnalyseRunBounce(trace);
		printf("Walk run bounce at %.1f m/s: bounce %.1f mm, %d landings (%d left), %d tops and %d bottoms of at least 1 mm, change per frame %.2f mm on landing and %.2f mm otherwise, %d of %d peaks out of the flight (worst %.3f of a step from mid flight), %d troughs off the ground (worst %.3f of a step from mid stance)\n",
			v, 1000.0f * s.bounce, s.steps, trace.leftLandings, s.maxima, s.minima, 1000.0f * s.landingJump, 1000.0f * s.otherJump, s.peaksOutOfFlight, s.intervals, s.worstPeakOffset, s.troughsOutOfStance, s.worstTroughOffset);

		VALIDATE(s.steps > 10 && s.intervals > 8 && s.bounce > 0.5f * ws.runBounceMetres);

		// One bounce a step, so two to a stride of a left and a right: one top and one bottom between each pair of landings, and nothing at another pace
		VALIDATE(s.maxima >= s.steps - 1 && s.maxima <= s.steps + 1);
		VALIDATE(s.minima >= s.steps - 1 && s.minima <= s.steps + 1);
		VALIDATE(s.maxima >= 2 * trace.leftLandings - 1 && s.maxima <= 2 * trace.leftLandings + 2);

		// Highest in the flight and lowest on the ground
		VALIDATE(s.peaksOutOfFlight == 0 && s.troughsOutOfStance == 0);
		VALIDATE(s.worstPeakOffset < 0.08f && s.worstTroughOffset < 0.08f);

		// No snap as a foot lands: the pelvis moves on the frames about a landing no faster than it does on the rest
		VALIDATE(s.landingJump < 1.25f * s.otherJump + 0.0005f);
	}

	printf("Walk run bounce: passed\n");
}

// The legs of MarySue: her pelvis 0.889 m up and 0.813 m from hip to ankle (the walker reaches 97% of that), her ball 4.4 cm ahead of her ankle and 6.7 cm below it, 8.9 cm either side of her pelvis
WalkLegProportions MarySueLegs()
{
	WalkLegProportions p;
	p.hipHeight = 0.8894f;
	p.thigh = 0.4066f;
	p.calf = 0.4066f;
	p.hipSide = 0.0894f;
	p.ballForward = 0.0436f;
	p.ballDown = 0.0673f;
	return p;
}

// A run on legs as short as MarySue's, the pelvis seen as it is posed (the root of the walk report, which the reach of the legs holds down), as it is in Animatrix, with its pelvis leading the root by 5 cm and the default bounce.
// A stride longer than the legs reach at the lift, the planted foot trailing its hip, made the walker drop the pelvis by 12 to 22 cm there and in the flight after it, so the pelvis fell twice a step, the lower fall in the flight:
// it rose in mid stance and sank as the foot lifted, in the flight, where a runner is highest. Run at the pace of the presets for a jog, a run and a sprint, the pelvis falls once a step, on the ground, and rises to its top in the flight
void TestWalkRunPelvisKeepsReach()
{
	// The presets of Animatrix: its default's jog and run (the sprint of the default is held to its top run speed of 3.6 m/s), and the sprint preset, 4.5 m/s on a quicker, higher, longer stride
	struct Case { float speed; float stepSeconds, flightSeconds, maxStep, lift, crouch, forward; };
	const Case cases[] = { { 2.6f, 0.42f, 0.10f, 1.2f, 0.16f, 0.06f, 0.05f }, { 3.5f, 0.42f, 0.10f, 1.2f, 0.16f, 0.06f, 0.05f }, { 3.6f, 0.42f, 0.10f, 1.2f, 0.16f, 0.06f, 0.05f }, { 4.5f, 0.36f, 0.12f, 1.7f, 0.22f, 0.07f, 0.06f } };
	for (const Case& c : cases)
	{
		WalkRun run(MarySueLegs());
		IK::WalkSettings ws = run.walker->GetSettings();
		PaceLikeFirstPerson(ws, c.speed);
		ws.runStepSeconds = c.stepSeconds;
		ws.runFlightSeconds = c.flightSeconds;
		ws.runMaxStepMetres = c.maxStep;
		ws.runLiftMetres = c.lift;
		ws.runCrouchMetres = c.crouch;
		ws.runBounceMetres = 0.05f;
		ws.pelvisForwardMetres = c.forward;
		run.walker->SetSettings(ws);
		run.StartMoving(Vec3{ c.speed, 0, 0 });

		RunBounceTrace trace;
		const float settleSeconds = 2.0f, seconds = 6.0f;
		int32 stepsBefore = 0;
		float slowest = 1.0e9f, fastest = 0, worstDrop = 0;
		for (float t = 0; t < settleSeconds + seconds; t += run.dt)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, c.speed });
			run.Frame();
			const IK::WalkReport& r = run.walker->Report();
			if (t >= settleSeconds)
			{
				if (trace.count == 0) stepsBefore = r.steps;
				bool isLanding = r.steps != stepsBefore;
				stepsBefore = r.steps;
				trace.Add(r.root.z, r.isAirborne, isLanding);
				slowest = WalkMin(slowest, r.speed);
				fastest = WalkMax(fastest, r.speed);
				worstDrop = WalkMax(worstDrop, r.pelvisDrop);
			}
		}

		// The tops and bottoms of the pelvis that are 1 cm or more apart, the ripple of a few millimetres in a step not being a bounce
		RunBounceStats s = AnalyseRunBounce(trace, 0.03f);
		float perSecond = (float)s.steps / seconds;
		printf("Walk run pelvis keeps reach at %.1f m/s: speed %.3f to %.3f, %.1f steps a second, the pelvis moves %.1f mm, dropped %.1f mm for the legs, %d tops and %d bottoms over %d landings, change per frame %.1f mm, %d of %d peaks out of the flight, %d troughs off the ground\n",
			c.speed, slowest, fastest, perSecond, 1000.0f * s.bounce, 1000.0f * worstDrop, s.maxima, s.minima, s.steps, 1000.0f * WalkMax(s.landingJump, s.otherJump), s.peaksOutOfFlight, s.intervals, s.troughsOutOfStance);

		VALIDATE(s.steps > 10 && s.intervals > 8);
		VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0 && run.walker->Report().forcedSteps == 0);

		// It holds the speed asked of it, with no leash holding the body back and letting it go again
		VALIDATE(slowest > 0.99f * c.speed && fastest < 1.01f * c.speed);

		// The pelvis rises once a step, in the flight, and falls once, so the tops are one to a landing and a second fall is no part of a step
		VALIDATE(s.maxima >= s.steps - 1 && s.maxima <= s.steps + 1);
		VALIDATE(s.minima >= s.steps - 1 && s.minima <= s.steps + 1);
		VALIDATE(s.peaksOutOfFlight == 0);

		// The legs reach their feet without the pelvis dropping more than its own bounce again, and it moves smoothly
		VALIDATE(worstDrop < 0.1f);
		VALIDATE(s.bounce < 0.11f);
		VALIDATE(WalkMax(s.landingJump, s.otherJump) < 0.04f);

		// The stride the legs can reach does not quicken a jog to the cadence of a sprint
		VALIDATE(perSecond < 6.0f);
	}

	printf("Walk run pelvis keeps reach: passed\n");
}

// The heel of a planted foot trailing its hip rises over a stride rather than whipping up. With a short stride (Mark's walk of 1.4 m/s asked of a 0.30 m stride) the leg of a foot a centimetre behind its hip was already short of reach, so the heel went from flat to its full toe off pitch the frame the foot crossed that line,
// in a tenth of a second, a snap of the foot at the pace of a slow step. The heel now rises with how far the foot has trailed, and the pelvis covers the little the leg lacks meanwhile
struct HeelRiseStats
{
	int32 stances = 0;           // Stances in which the heel rose
	float peak = 0;              // The highest roll of a planted foot, degrees
	float fastestRise = 0;       // The most the roll of a planted foot rose in a frame, degrees
	int32 quickestFrames = 1000; // The fewest frames a heel took to go from 0.5 degrees to 95% of its peak in a stance
	float deepestDrop = 0;       // The most the pelvis was dropped for the legs, metres
};

HeelRiseStats MeasureHeelRise(WalkRun& run, float intentSpeed, float seconds)
{
	HeelRiseStats s;
	float last[2] = { 0, 0 };
	bool wasPlanted[2] = { true, true };
	int32 frame = 0;
	float stancePeak[2] = { 0, 0 };
	int32 stanceFrames[2][4096];
	float stanceRoll[2][4096];
	int32 count[2] = { 0, 0 };

	auto finish = [&](int i)
	{
		if (stancePeak[i] > 5.0f)
		{
			s.stances++;
			int32 from = -1, to = -1;
			for (int32 k = 0; k < count[i]; k++)
			{
				if (from < 0 && stanceRoll[i][k] > 0.5f) from = stanceFrames[i][k];
				if (to < 0 && stanceRoll[i][k] >= 0.95f * stancePeak[i]) to = stanceFrames[i][k];
			}
			if (from >= 0 && to >= from && to - from < s.quickestFrames) s.quickestFrames = to - from;
		}
		count[i] = 0;
		stancePeak[i] = 0;
	};

	for (float t = 0; t < seconds; t += run.dt, frame++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, intentSpeed });
		run.Frame();
		const IK::WalkReport& r = run.walker->Report();
		s.deepestDrop = WalkMax(s.deepestDrop, r.pelvisDrop);
		for (int i = 0; i < 2; i++)
		{
			const IK::WalkFootReport& f = r.feet[i];
			if (f.isPlanted)
			{
				if (wasPlanted[i])
				{
					s.fastestRise = WalkMax(s.fastestRise, f.roll.degrees - last[i]);
				}
				else
				{
					count[i] = 0;
					stancePeak[i] = 0;
				}
				if (count[i] < 4096)
				{
					stanceFrames[i][count[i]] = frame;
					stanceRoll[i][count[i]] = f.roll.degrees;
					count[i]++;
				}
				stancePeak[i] = WalkMax(stancePeak[i], f.roll.degrees);
				s.peak = WalkMax(s.peak, f.roll.degrees);
			}
			else if (wasPlanted[i])
			{
				finish(i);
			}
			wasPlanted[i] = f.isPlanted;
			last[i] = f.roll.degrees;
		}
	}
	return s;
}

void TestWalkHeelRiseRamp()
{
	// Mark's walk on MarySue's legs: 1.4 m/s asked of a 0.30 m stride in 0.96 s steps, which caps the pace at 0.29 m/s, the heel rising 20 degrees off a 3 degree heel strike
	WalkRun run(MarySueLegs());
	IK::WalkSettings ws = run.walker->GetSettings();
	ws.speed = 1.5f;
	ws.stepSeconds = 0.96f;
	ws.doubleSupportSeconds = 0.06f;
	ws.maxStepMetres = 0.30f;
	ws.liftMetres = 0.08f;
	ws.crouchMetres = 0.03f;
	ws.bobMetres = 0.015f;
	ws.shiftMetres = 0.03f;
	ws.pelvisForwardMetres = 0.05f;
	ws.walkLean = Degrees{ 6.0f };
	ws.legStretch = 0.97f;
	ws.kneePoleMetres = 0.60f;
	ws.toeOffPitch = Degrees{ 20.0f };
	ws.heelStrikePitch = Degrees{ 3.0f };
	run.walker->SetSettings(ws);
	run.Start();

	HeelRiseStats s = MeasureHeelRise(run, 1.4f, 12.0f);
	printf("Walk heel rise ramp: %d stances, peak roll %.2f deg, fastest rise %.2f deg a frame, quickest rise %d frames, pelvis dropped up to %.1f mm, %d out of reach, slip %.3f mm\n",
		s.stances, s.peak, s.fastestRise, s.quickestFrames, 1000.0f * s.deepestDrop, run.rigOutOfReach, 1000.0f * run.worstSlip);

	// The heel still rises, to the pitch the leg needs, in every stance, but no faster than a gentle roll of the foot, and not in a handful of frames
	VALIDATE(s.stances >= 6);
	VALIDATE(s.peak > 10.0f && s.peak <= ws.toeOffPitch.degrees + 0.01f);
	VALIDATE(s.fastestRise < 2.2f);
	VALIDATE(s.quickestFrames >= 15);

	// The legs still reach, and the planted foot does not slide for it
	VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0 && run.walker->Report().forcedSteps == 0);
	VALIDATE(run.worstSlip < 0.001f && run.worstToeBelow < 0.002f && run.worstSoleError < 1.0f);
	VALIDATE(s.deepestDrop < 0.07f);

	printf("Walk heel rise ramp: passed\n");
}

// ---- Toes on the floor as a heel rises: the foot hinges at its ball joint, and the ball bone turns back by the roll ----

// Mark's walk: 1.4 m/s asked of a 0.30 m stride in 0.96 s steps, the heel rising 20 degrees off a 3 degree heel strike. It tipped MarySue's toes into the floor as her heel rose
void ApplyMarksWalk(IK::WalkSettings& ws)
{
	ws.speed = 1.5f;
	ws.stepSeconds = 0.96f;
	ws.doubleSupportSeconds = 0.06f;
	ws.maxStepMetres = 0.30f;
	ws.liftMetres = 0.08f;
	ws.crouchMetres = 0.03f;
	ws.bobMetres = 0.015f;
	ws.shiftMetres = 0.03f;
	ws.pelvisForwardMetres = 0.05f;
	ws.walkLean = Degrees{ 6.0f };
	ws.legStretch = 0.97f;
	ws.kneePoleMetres = 0.60f;
	ws.toeOffPitch = Degrees{ 20.0f };
	ws.heelStrikePitch = Degrees{ 3.0f };
}

// The bones of a foot that the toe tests watch
struct ToeFoot
{
	int32 ankle = -1;
	int32 ball = -1;         // the ball joint: the child of the ankle furthest from it across the floor
	std::vector<int32> toes; // the ball, then every bone beyond it
	int32 tiltBone = -1;     // the toes' tilt from their bind pose is the angle of the vector from this bone to tiltTip, or if tiltTip is -1, of this bone's up (for a bind pose that is the identity)
	int32 tiltTip = -1;
};

// What a walk showed of the toes of its feet while their heels were raised more than 5 degrees
struct ToeStats
{
	int32 raisedFrames = 0;    // a foot, swinging or planted, with its heel up
	int32 plantedFrames = 0;   // a planted foot with its heel up
	float peakRoll = 0;        // degrees
	float deepestSink = -1.0f; // the most any bone of the ball or the toes of a planted foot sat below its bind pose height, metres, which is the floor it stood on. Negative: every bone above
	float worstTiltError = 0;  // the most the toes' tilt from their bind pose differed from their floor alignment, degrees: the ball bone turns back by the roll, so none
	float hingeSum = 0;        // for planted feet, the sum over frames of how far ahead of the ankle the foot turned, found from how far the ankle lifted for the roll, metres
	float worstJointSlip = 0;  // the most the posed ball joint of a planted foot moved over its stance, metres
	Vec3 jointBefore[2];
	bool wasPlanted[2] = { false, false };
	bool hasJoint[2] = { false, false };
	float slip[2] = { 0, 0 };
};

// The point of the sole under the ball joint, which a planted foot turns about while its heel is raised: the point of the floor (model z = 0) under the ball at the bind pose, carried by the ankle
// bone, as the sole of the foot is. The ball bone turns back against the foot as the heel rises, so it does not carry the sole
Vec3 SoleUnderBall(const Skinning::ISkeletonPose& pose, const Matrix4x4& model, int32 ankle, int32 ball)
{
	Vec3 bind = pose.BindOrigin(ball);
	Vec3 local = Apply(InvertMatrix(pose.GetBindWorld(ankle)), Vec3{ bind.x, bind.y, 0 });
	return Apply(model, Apply(pose.GetBoneWorld(ankle), local));
}

void SampleToes(ToeStats& s, const IK::IDollWalker& walker, const Skinning::ISkeletonPose& pose, const ToeFoot (&feet)[2])
{
	const IK::WalkReport& r = walker.Report();
	Matrix4x4 model = walker.Model();
	for (int i = 0; i < 2; i++)
	{
		const IK::WalkFootReport& f = r.feet[i];
		const ToeFoot& foot = feet[i];
		float roll = f.roll.degrees;
		Vec3 joint = SoleUnderBall(pose, model, foot.ankle, foot.ball);

		// The slip of the ball joint, which a planted foot turns about while its heel is raised, over a stance
		if (f.isPlanted && s.wasPlanted[i] && s.hasJoint[i] && roll > 0)
		{
			s.slip[i] += Length(joint - s.jointBefore[i]);
			s.worstJointSlip = WalkMax(s.worstJointSlip, s.slip[i]);
		}
		else
		{
			s.slip[i] = 0;
		}
		s.jointBefore[i] = joint;
		s.hasJoint[i] = true;
		s.wasPlanted[i] = f.isPlanted;

		if (roll <= 5.0f)
		{
			continue;
		}

		s.raisedFrames++;
		s.peakRoll = WalkMax(s.peakRoll, roll);

		Vec3 now, bind;
		if (foot.tiltTip >= 0)
		{
			now = pose.GetBoneWorld(foot.tiltTip).GetPosition() - pose.GetBoneWorld(foot.tiltBone).GetPosition();
			bind = pose.BindOrigin(foot.tiltTip) - pose.BindOrigin(foot.tiltBone);

			// The turn is about the foot's left axis, so only the vector's forward and up count, whatever its sideways reach
			now.y = 0;
			bind.y = 0;
		}
		else
		{
			now = Rotate3(pose.GetBoneWorld(foot.tiltBone), Vec3{ 0, 0, 1 });
			bind = Vec3{ 0, 0, 1 };
		}
		s.worstTiltError = WalkMax(s.worstTiltError, AngleBetweenDegrees(now, bind));

		if (!f.isPlanted)
		{
			continue;
		}

		s.plantedFrames++;
		for (int32 b : foot.toes)
		{
			s.deepestSink = WalkMax(s.deepestSink, pose.BindOrigin(b).z - BonePosition(pose, model, b).z);
		}

		// The ankle target turns about a point on the sole a distance L ahead of the ankle: its height above the floor is the ankle's bind height h plus L sin(roll) + h (cos(roll) - 1)
		float h = pose.BindOrigin(foot.ankle).z;
		float radians = roll * DEGREES_TO_RADIANS_QUOTIENT();
		float lift = f.ankle.z - f.floorHeight - h;
		s.hingeSum += (lift + h * (1.0f - cosf(radians))) / sinf(radians);
	}
}

void PrintToeStats(cstr what, const ToeStats& s)
{
	printf("%s: %d frames of a raised heel (%d planted), peak roll %.1f deg, hinge %.1f mm ahead of the ankle, deepest toe bone sink %.1f mm, toe tilt error %.2f deg, ball joint slip %.3f mm\n",
		what, s.raisedFrames, s.plantedFrames, s.peakRoll, s.plantedFrames > 0 ? 1000.0f * s.hingeSum / s.plantedFrames : 0.0f, 1000.0f * s.deepestSink, s.worstTiltError, 1000.0f * s.worstJointSlip);
}

// The toes of both feet are as the bind pose left them: nothing of the ball turn is left
bool ToesAreNeutral(const Skinning::ISkeletonPose& pose, const ToeFoot (&feet)[2])
{
	for (int i = 0; i < 2; i++)
	{
		const ToeFoot& foot = feet[i];
		Vec3 now, bind;
		if (foot.tiltTip >= 0)
		{
			now = pose.GetBoneWorld(foot.tiltTip).GetPosition() - pose.GetBoneWorld(foot.tiltBone).GetPosition();
			bind = pose.BindOrigin(foot.tiltTip) - pose.BindOrigin(foot.tiltBone);
		}
		else
		{
			now = Rotate3(pose.GetBoneWorld(foot.tiltBone), Vec3{ 0, 0, 1 });
			bind = Vec3{ 0, 0, 1 };
		}
		if (AngleBetweenDegrees(now, bind) > 0.5f)
		{
			return false;
		}
	}
	return true;
}

// On the test biped with MarySue's legs, whose ball is its only child of the ankle: a raised heel hinges at the ball, the ball bone turns back by the roll so it keeps its bind tilt and the tip of
// the toes stays on the floor, and the toes are as the bind pose left them once she stops, or while the feet are not turned
void TestWalkToesOnBall()
{
	ToeFoot feet[2];
	feet[0].ankle = 4; feet[0].ball = 5; feet[0].toes = { 5 }; feet[0].tiltBone = 5;
	feet[1].ankle = 8; feet[1].ball = 9; feet[1].toes = { 9 }; feet[1].tiltBone = 9;

	WalkRun run(MarySueLegs());
	IK::WalkSettings ws = run.walker->GetSettings();
	ApplyMarksWalk(ws);
	run.walker->SetSettings(ws);
	run.Start();

	ToeStats s;
	for (float t = 0; t < 12.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 1.4f });
		run.Frame();
		SampleToes(s, *run.walker, *run.pose, feet);
	}

	PrintToeStats("Walk toes on the ball", s);
	VALIDATE(s.plantedFrames > 100 && s.peakRoll > 15.0f);
	VALIDATE(fabsf(s.hingeSum / s.plantedFrames - 0.0436f) < 0.004f);
	VALIDATE(s.worstTiltError < 0.5f);
	VALIDATE(s.deepestSink < 0.001f);
	VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);
	VALIDATE(run.worstSlip < 0.001f && s.worstJointSlip < 0.001f);

	// Stopped, the heels come down and the toes are as the bind pose left them
	for (float t = 0; t < 4.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
		run.Frame();
	}
	bool isNeutralStopped = ToesAreNeutral(*run.pose, feet);
	VALIDATE(isNeutralStopped);

	// Feet not turned: the walker leaves the ball alone, so a raised heel turns the ball with the foot, and it is neutral again once the feet are turned back
	ws.orientFeet = false;
	run.walker->SetSettings(ws);
	ToeStats loose;
	for (float t = 0; t < 12.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 1.4f });
		run.Frame();
		SampleToes(loose, *run.walker, *run.pose, feet);
		for (int i = 0; i < 2; i++)
		{
		}
	}

	ws.orientFeet = true;
	run.walker->SetSettings(ws);
	for (float t = 0; t < 4.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
		run.Frame();
	}
	VALIDATE(ToesAreNeutral(*run.pose, feet));

	// Stopped, with the walker's Stop clearing the ball turns
	run.walker->Stop();
	run.pose->ClearIKCorrections();
	run.rig->Solve(*run.pose, run.walker->Model(), run.dt, IK::DollSurroundings{ run.floor });
	VALIDATE(ToesAreNeutral(*run.pose, feet));

	printf("Walk toes on the ball: passed\n");
}

// The real MarySue at Mark's walk, her toe bones as the rig has them: her ankle has three children, the ball and two helper bones about the ankle, so the mean of the ankle's children is 4.4 cm ahead of it
// while her ball is 12.4 cm ahead. A heel raised about the mean tipped her ball and toes into the floor, by up to 4 cm
struct DollWalkRun
{
	AutoFree<Skinning::ISkeletonPose> pose;
	AutoFree<IK::IDollRig> rig;
	AutoFree<IK::IDollWalker> walker;
	AutoFree<IK::IStepFloorSupervisor> floor;
	float dt = 1.0f / 60.0f;
	int32 rigOutOfReach = 0;

	explicit DollWalkRun(const Geometry::ISubModel& body)
	{
		auto bones = body.GetBoneArray();
		pose = Skinning::CreateSkeletonPose(bones);
		rig = IK::CreateDollRig(bones);
		InstantHands(*rig);
		IK::LookAtSettings ls = rig->LookAt().GetLookAtSettings();
		ls.blendRate = 0;
		rig->LookAt().SetLookAtSettings(ls);
		rig->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
		walker = IK::CreateDollWalker(*rig, bones);
		walker->SetLegs("thigh_l calf_l foot_l", "thigh_r calf_r foot_r");
		walker->SetArms("upperarm_l lowerarm_l hand_l", "upperarm_r lowerarm_r hand_r");
		floor = IK::CreateStepFloor();
		floor->SetPlane(0, Vec3{ 0, 0, 1 });
	}

	void Start()
	{
		pose->ClearIKCorrections();
		walker->Start(*pose, Matrix4x4::Translate(Vec3{ 0, 0, 0 }), floor);
		for (int i = 0; i < 10 && walker->Report().state == EWalkState::EasingIn; i++) Frame();
	}

	// As Start, for a body moving at the velocity: the walk goes at once, with no easing in
	void StartMoving(Vec3 velocity)
	{
		pose->ClearIKCorrections();
		walker->StartMoving(*pose, Matrix4x4::Translate(Vec3{ 0, 0, 0 }), floor, velocity);
	}

	void Frame()
	{
		walker->Advance(dt, *pose, floor);
		pose->ClearIKCorrections();
		rig->Solve(*pose, walker->Model(), dt, IK::DollSurroundings{ floor });
		rigOutOfReach += rig->LastReport().limbsOutOfReach;
	}
};

ToeFoot DollToeFoot(const Geometry::ISubModel& body, cstr side)
{
	char name[64];
	ToeFoot foot;
	SafeFormat(name, "foot_%s", side);
	foot.ankle = body.GetBoneIndex(name);
	SafeFormat(name, "ball_%s", side);
	foot.ball = body.GetBoneIndex(name);
	SafeFormat(name, "bigtoe_02_%s", side);
	foot.tiltTip = body.GetBoneIndex(name);
	foot.tiltBone = foot.ball;
	VALIDATE(foot.ankle > 0 && foot.ball > 0 && foot.tiltTip > 0);

	// The bones of the ball and beyond it, which are listed after their parents
	auto bones = body.GetBoneArray();
	std::vector<char> isToe(bones.nElements, 0);
	isToe[foot.ball] = 1;
	for (int32 i = foot.ball + 1; i < (int32)bones.nElements; i++)
	{
		int32 parent = bones.data[i].parentBoneId;
		if (parent >= 0 && isToe[parent])
		{
			isToe[i] = 1;
		}
	}

	for (int32 i = foot.ball; i < (int32)bones.nElements; i++)
	{
		if (isToe[i])
		{
			foot.toes.push_back(i);
		}
	}
	return foot;
}

void TestWalkToesOnBallOnDoll(const IDollModel& doll)
{
	const Geometry::ISubModel& body = doll.GetSubModel(0);
	ToeFoot feet[2] = { DollToeFoot(body, "l"), DollToeFoot(body, "r") };
	printf("Walk toes on the ball, MarySue: %d bones in the left ball and its toes, ankle bone %d\n", (int)feet[0].toes.size(), feet[0].ankle);

	DollWalkRun run(body);
	IK::WalkSettings ws = run.walker->GetSettings();
	ApplyMarksWalk(ws);
	run.walker->SetSettings(ws);
	run.Start();

	ToeStats s;
	for (float t = 0; t < 12.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 1.4f });
		run.Frame();
		SampleToes(s, *run.walker, *run.pose, feet);
	}

	PrintToeStats("Walk toes on the ball, MarySue", s);
	VALIDATE(s.plantedFrames > 100 && s.peakRoll > 15.0f);
	VALIDATE(fabsf(s.hingeSum / s.plantedFrames - 0.1243f) < 0.004f); // her ball joint, not the 4.4 cm mean of her ankle's children
	VALIDATE(s.worstTiltError < 0.5f);
	VALIDATE(s.deepestSink < 0.001f);
	VALIDATE(s.worstJointSlip < 0.001f);
	VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);

	// Stopped, the heels come down and her toes are as the bind pose left them
	for (float t = 0; t < 4.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
		run.Frame();
	}
	VALIDATE(ToesAreNeutral(*run.pose, feet));

	// Her feet not turned: the walker leaves the ball alone
	ws.orientFeet = false;
	run.walker->SetSettings(ws);
	for (float t = 0; t < 12.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 1.4f });
		run.Frame();
	}

	ws.orientFeet = true;
	run.walker->SetSettings(ws);
	for (float t = 0; t < 4.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
		run.Frame();
	}
	VALIDATE(ToesAreNeutral(*run.pose, feet));

	run.walker->Stop();
	run.pose->ClearIKCorrections();
	run.rig->Solve(*run.pose, run.walker->Model(), run.dt, IK::DollSurroundings{ run.floor });
	VALIDATE(ToesAreNeutral(*run.pose, feet));

	printf("Walk toes on the ball, MarySue: passed\n");
}

// ---- Tightrope: WalkSettings.tightrope brings the feet of a forward or backward walk from their own lines in towards the centre line ----

// The shortest distance between the segments a0 a1 and b0 b1
float SegmentGap(cr_vec3 a0, cr_vec3 a1, cr_vec3 b0, cr_vec3 b1)
{
	auto unit = [](float x) { return WalkMax(0.0f, WalkMin(1.0f, x)); };
	Vec3 d1 = a1 - a0, d2 = b1 - b0, r = a0 - b0;
	float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
	float s = 0, t = 0;
	if (a > 1.0e-9f && e > 1.0e-9f)
	{
		float c = Dot(d1, r), b = Dot(d1, d2), denom = a * e - b * b;
		s = denom > 1.0e-9f ? unit((b * f - c * e) / denom) : 0.0f;
		t = (b * s + f) / e;
		if (t < 0) { t = 0; s = unit(-c / a); }
		else if (t > 1) { t = 1; s = unit((b - c) / a); }
	}
	return Length((a0 + d1 * s) - (b0 + d2 * t));
}

// The bones of the legs the walk is measured at: the calves and ankles, and the balls whose joint a raised heel turns about
struct TightropeBones
{
	int32 calf[2];
	int32 ankle[2];
	int32 ball[2];
	int32 pelvis;
	int32 chest;
	int32 head;
	int32 upperArm[2];
};

// What a walk along +x from the origin showed of its feet: how far from the line it walks along the planted ankles stood (to the left positive), whether the planted feet slid, and how near the shins came
struct LineProbe
{
	float sumAcross[2] = { 0, 0 };
	int32 plantedFrames[2] = { 0, 0 };
	float worstSlip = 0;
	float leastShinGap = 1.0e9f;  // between the lines of the two shins, calf to ankle
	float leastKneeGap = 1.0e9f;  // between the knees
	float pelvisAcross = 0;       // the most the pelvis, chest and head went to either side of the line, metres
	float chestAcross = 0;
	float headAcross = 0;
	float shoulderTilt = 0;       // the most one upper arm bone was above the other, metres, beyond what the bind pose has
	float towardStanceSum = 0;    // the sum, over frames at mid swing, of how far the pelvis was towards the side of the stance foot
	int32 towardStanceFrames = 0;
	float leastFootGap = 1.0e9f;  // the gap across the facing between the ankles, left of the right: negative is crossed feet
	float slowest = 1.0e9f, fastest = 0;
	float worstDrop = 0;
	Vec3 left{ 0, 1, 0 };         // to the left of the walk, which goes along +x unless it is told otherwise
	bool wasPlanted[2] = { false, false };
	Vec3 heelBefore[2], ballBefore[2];
	float slip[2] = { 0, 0 };

	void Sample(const IK::IDollWalker& walker, const Skinning::ISkeletonPose& pose, const TightropeBones& bones, bool isMeasured)
	{
		const IK::WalkReport& r = walker.Report();
		for (int i = 0; i < 2; i++)
		{
			const IK::WalkFootReport& f = r.feet[i];
			if (f.isPlanted)
			{
				// The point the foot turns about while planted: the ball joint while the heel is raised, else the heel
				Vec3 joint = SoleUnderBall(pose, walker.Model(), bones.ankle[i], bones.ball[i]);
				if (wasPlanted[i])
				{
					slip[i] += f.roll.degrees > 0 ? Length(joint - ballBefore[i]) : Length(f.heel - heelBefore[i]);
					worstSlip = WalkMax(worstSlip, slip[i]);
				}
				else
				{
					slip[i] = 0;
				}
				heelBefore[i] = f.heel;
				ballBefore[i] = joint;
				if (isMeasured)
				{
					sumAcross[i] += Dot(f.ankle, left);
					plantedFrames[i]++;
				}
			}
			wasPlanted[i] = f.isPlanted;
		}

		if (isMeasured)
		{
			Matrix4x4 model = walker.Model();
			leastShinGap = WalkMin(leastShinGap, SegmentGap(BonePosition(pose, model, bones.calf[0]), BonePosition(pose, model, bones.ankle[0]), BonePosition(pose, model, bones.calf[1]), BonePosition(pose, model, bones.ankle[1])));
			float pelvisNow = Dot(BonePosition(pose, model, bones.pelvis), left);
			pelvisAcross = WalkMax(pelvisAcross, fabsf(pelvisNow));
			chestAcross = WalkMax(chestAcross, fabsf(Dot(BonePosition(pose, model, bones.chest), left)));
			headAcross = WalkMax(headAcross, fabsf(Dot(BonePosition(pose, model, bones.head), left)));
			float bindTilt = pose.BindOrigin(bones.upperArm[0]).z - pose.BindOrigin(bones.upperArm[1]).z;
			shoulderTilt = WalkMax(shoulderTilt, fabsf(BonePosition(pose, model, bones.upperArm[0]).z - BonePosition(pose, model, bones.upperArm[1]).z - bindTilt));
			if (r.runBlend < 0.1f && r.swingFoot != EWalkSide::None && r.swingProgress > 0.3f && r.swingProgress < 0.7f)
			{
				// The first foot of the walker's legs is on the positive side of the line, so the stance foot is on that side when the other foot swings
				float stanceSide = r.swingFoot == EWalkSide::Left ? -1.0f : 1.0f;
				towardStanceSum += pelvisNow * stanceSide;
				towardStanceFrames++;
			}
			leastKneeGap = WalkMin(leastKneeGap, Length(BonePosition(pose, model, bones.calf[0]) - BonePosition(pose, model, bones.calf[1])));
			leastFootGap = WalkMin(leastFootGap, r.footGap);
			slowest = WalkMin(slowest, r.speed);
			fastest = WalkMax(fastest, r.speed);
			worstDrop = WalkMax(worstDrop, r.pelvisDrop);
		}
	}

	float MeanAcross(int i) const { return plantedFrames[i] > 0 ? sumAcross[i] / plantedFrames[i] : 0.0f; }

	// Half the distance between the lines of the left and right feet, metres
	float HalfGap() const { return 0.5f * (MeanAcross(0) - MeanAcross(1)); }
};

struct TightropeResult
{
	float standingHalfGap = 0;   // half the gap between the ankles as she stands at the start
	float walkHalfGap = 0;       // half the gap between the lines the planted feet stood on, walking
	float leftAcross = 0, rightAcross = 0;
	float stopHalfGap = 0;       // half the gap of the feet standing, after the stop
	float leastShinGap = 0;
	float leastKneeGap = 0;
	float pelvisAcross = 0, chestAcross = 0, headAcross = 0, shoulderTilt = 0;
	float towardStance = 0;      // the mean of how far the pelvis was to the side of the stance foot at mid swing, metres: negative is away from it
	int32 towardFrames = 0;
	float leastStopFootGap = 0;  // the least gap across the facing between the ankles while she stopped and settled
	float worstSlip = 0;
	float slowest = 0, fastest = 0, worstDrop = 0;
	int32 outOfReach = 0, forcedSteps = 0, crossovers = 0;
	bool isStanding = false;
};

// The heading of a run just started from rest, and the side the first foot of its legs is on, with half the gap between the ankles standing
struct StandingLine
{
	Vec3 forward{ 1, 0, 0 };
	Vec3 left{ 0, 1, 0 };
	float halfGap = 0;
};

template<class TRun>
StandingLine MeasureStanding(TRun& run)
{
	const IK::WalkReport& r = run.walker->Report();
	StandingLine s;
	s.forward = r.forward;
	s.left = Vec3{ -s.forward.y, s.forward.x, 0 };
	if (Dot(r.feet[0].ankle - r.feet[1].ankle, s.left) < 0) s.left = Vec3{ s.forward.y, -s.forward.x, 0 };
	s.halfGap = 0.5f * Dot(r.feet[0].ankle - r.feet[1].ankle, s.left);
	return s;
}

// Walks the run, started, along the heading for walkSeconds at speed, measuring the second half, and then stops it and lets it settle
template<class TRun>
TightropeResult MeasureTightrope(TRun& run, const StandingLine& standing, const TightropeBones& bones, float speed, float walkSeconds)
{
	TightropeResult res;
	const IK::WalkReport& r = run.walker->Report();
	Vec3 forward = standing.forward, left = standing.left;
	res.standingHalfGap = standing.halfGap;

	LineProbe walk;
	walk.left = left;
	for (float t = 0; t < walkSeconds; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ forward, speed });
		run.Frame();
		walk.Sample(*run.walker, *run.pose, bones, t > 0.5f * walkSeconds);
	}

	res.walkHalfGap = walk.HalfGap();
	res.leftAcross = walk.MeanAcross(0);
	res.rightAcross = walk.MeanAcross(1);
	res.leastShinGap = walk.leastShinGap;
	res.leastKneeGap = walk.leastKneeGap;
	res.pelvisAcross = walk.pelvisAcross;
	res.chestAcross = walk.chestAcross;
	res.headAcross = walk.headAcross;
	res.shoulderTilt = walk.shoulderTilt;
	res.towardFrames = walk.towardStanceFrames;
	res.towardStance = walk.towardStanceFrames > 0 ? walk.towardStanceSum / walk.towardStanceFrames : 0.0f;
	res.worstSlip = walk.worstSlip;
	res.slowest = walk.slowest;
	res.fastest = walk.fastest;
	res.worstDrop = walk.worstDrop;
	res.outOfReach = run.rigOutOfReach + r.outOfReachFrames;
	res.forcedSteps = r.forcedSteps;
	res.crossovers = r.crossoverFrames;

	// Stopped, the feet settle apart again, one in front of the other no longer, without one coming down on the other
	LineProbe stop;
	stop.left = left;
	for (float t = 0; t < 6.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
		run.Frame();
		stop.Sample(*run.walker, *run.pose, bones, true);
	}
	res.leastStopFootGap = stop.leastFootGap;
	res.worstSlip = WalkMax(res.worstSlip, stop.worstSlip);
	res.isStanding = r.state == EWalkState::Standing;
	res.stopHalfGap = 0.5f * Dot(r.feet[0].ankle - r.feet[1].ankle, left);
	res.outOfReach = run.rigOutOfReach + r.outOfReachFrames;
	return res;
}

struct TightropeGait
{
	cstr name;
	float speed;
	bool isMarks;     // Mark's walk, from rest: 1.4 m/s asked of a 0.30 m stride in 0.96 s steps
	float stepSeconds, flightSeconds, maxStep, lift, crouch, forward; // the presets' run
};

// Mark's walk, and the jog, run and sprint of the presets of Animatrix
const TightropeGait tightropeGaits[] =
{
	{ "walk", 1.4f, true, 0, 0, 0, 0, 0, 0 },
	{ "jog", 2.6f, false, 0.42f, 0.10f, 1.2f, 0.16f, 0.06f, 0.05f },
	{ "run", 3.5f, false, 0.42f, 0.10f, 1.2f, 0.16f, 0.06f, 0.05f },
	{ "sprint", 4.5f, false, 0.36f, 0.12f, 1.7f, 0.22f, 0.07f, 0.06f }
};

void ApplyTightropeGait(IK::WalkSettings& ws, const TightropeGait& g, float tightrope)
{
	if (g.isMarks)
	{
		ApplyMarksWalk(ws);
	}
	else
	{
		PaceLikeFirstPerson(ws, g.speed);
		ws.runStepSeconds = g.stepSeconds;
		ws.runFlightSeconds = g.flightSeconds;
		ws.runMaxStepMetres = g.maxStep;
		ws.runLiftMetres = g.lift;
		ws.runCrouchMetres = g.crouch;
		ws.runBounceMetres = 0.05f;
		ws.pelvisForwardMetres = g.forward;
	}
	ws.tightrope = tightrope;
}

// The checks of one gait at one tightrope: where the feet stood, that they reached and did not slide, how the shins passed and where the feet came to rest
#define TR_BODY(x) VALIDATE(x)

void CheckTightrope(cstr what, const TightropeGait& g, float tightrope, const TightropeResult& a, const TightropeResult& flat)
{
	float standing = a.standingHalfGap;
	printf("%s %s tightrope %.1f: feet %.1f mm (left) and %.1f mm (right) from the line walking of %.1f mm standing, half gap %.0f%%, shins %.1f mm apart at the nearest, then %.0f%% of their gap standing, nearest %.1f mm across, "
		"knees %.1f mm apart at the nearest, %d out of reach, %d forced steps, slip %.3f mm, speed %.2f to %.2f, pelvis dropped %.1f mm\n",
		what, g.name, tightrope, 1000.0f * a.leftAcross, 1000.0f * a.rightAcross, 1000.0f * standing, 100.0f * a.walkHalfGap / standing, 1000.0f * a.leastShinGap, 100.0f * a.stopHalfGap / standing,
		1000.0f * a.leastStopFootGap, 1000.0f * a.leastKneeGap, a.outOfReach, a.forcedSteps, 1000.0f * a.worstSlip, a.slowest, a.fastest, 1000.0f * a.worstDrop);

	// The hips do the work and the upper body keeps to the line: the pelvis goes to the side of the stance foot by the hip sway, and the chest, head and shoulders keep what the share of the sway the tightrope leaves them (none on the line)
	printf("%s %s tightrope %.1f: pelvis %.1f mm, chest %.1f mm and head %.1f mm to the side of the line, %.1f mm toward the stance foot at mid swing (%d frames), shoulders %.1f mm out of level\n",
		what, g.name, tightrope, 1000.0f * a.pelvisAcross, 1000.0f * a.chestAcross, 1000.0f * a.headAcross, 1000.0f * a.towardStance, a.towardFrames, 1000.0f * a.shoulderTilt);
	const float bodyShare = 1.0f - tightrope; // the share of the sway the whole body takes, that is, the upper body
	TR_BODY(a.chestAcross < 0.008f + bodyShare * 0.04f && a.headAcross < 0.008f + bodyShare * 0.04f);
	TR_BODY(a.shoulderTilt < 0.006f + flat.shoulderTilt);
	if (g.isMarks)
	{
		TR_BODY(a.towardFrames > 30 && a.towardStance > 0.012f);
		TR_BODY(a.pelvisAcross > 0.02f && a.pelvisAcross < 0.045f);
	}

	// Each foot lands on a line the share of the way in from its own side to the centre line that tightrope asks, the left one still to the left of the right
	VALIDATE(standing > 0.05f);
	VALIDATE(fabsf(a.walkHalfGap / standing - (1.0f - tightrope)) < 0.1f);
	if (tightrope >= 1.0f)
	{
		VALIDATE(fabsf(a.leftAcross) < 0.015f && fabsf(a.rightAcross) < 0.015f);
	}
	else if (tightrope <= 0)
	{
		VALIDATE(a.leftAcross > 0.8f * standing && a.rightAcross < -0.8f * standing);
	}

	// Her legs reach, her feet do not slide, and the pace and the pelvis are as they are without it
	VALIDATE(a.outOfReach == 0 && a.forcedSteps == 0);
	VALIDATE(a.worstSlip < 0.001f);
	VALIDATE(a.slowest > 0.97f * flat.slowest && a.fastest < 1.03f * flat.fastest);
	VALIDATE(a.worstDrop < flat.worstDrop + 0.015f);

	// The shins pass without one going through the other
	VALIDATE(a.leastShinGap > 0.05f);

	// Stopped, she settles with her feet apart at their hip width again, and they never cross
	VALIDATE(a.isStanding);
	VALIDATE(fabsf(a.stopHalfGap / standing - 1.0f) < 0.1f);
	VALIDATE(a.leastStopFootGap > -0.01f);
}

// The hips sway on their own: the pelvis and the legs' hips go to the doll's left by the sway while the torso, shoulders and head from the first bone of the lean spine up stay where they were, with the feet on their targets
void TestHipSway()
{
	auto bones = [](WalkRun& run, Vec3 (&at)[5])
	{
		Matrix4x4 model = run.walker->Model();
		const int32 ids[5] = { 1, 2, 10, 13, 14 }; // pelvis, left thigh, spine_01, head, left upper arm
		for (int i = 0; i < 5; i++) at[i] = BonePosition(*run.pose, model, ids[i]);
	};

	auto solve = [](WalkRun& run, float sway)
	{
		run.rig->Spine().SetHipSway(sway);
		run.pose->ClearIKCorrections();
		run.rig->Solve(*run.pose, run.walker->Model(), run.dt, IK::DollSurroundings{ run.floor });
	};

	WalkRun run(MarySueLegs());
	run.rig->Spine().SetLeanSpine("spine_01");
	run.Start();
	Vec3 straight[5], swayed[5], back[5];
	solve(run, 0);
	bones(run, straight);
	solve(run, 0.05f);
	bones(run, swayed);
	solve(run, 0);
	bones(run, back);

	Vec3 pelvisMoved = swayed[0] - straight[0];
	Vec3 hipMoved = swayed[1] - straight[1];
	printf("Hip sway 50 mm: pelvis moved %.1f mm, hip %.1f mm, spine %.2f mm, head %.2f mm, shoulder %.2f mm\n", 1000.0f * Length(pelvisMoved), 1000.0f * Length(hipMoved), 1000.0f * Length(swayed[2] - straight[2]), 1000.0f * Length(swayed[3] - straight[3]), 1000.0f * Length(swayed[4] - straight[4]));
	VALIDATE(fabsf(Length(pelvisMoved) - 0.05f) < 0.002f);
	VALIDATE(Length(hipMoved - pelvisMoved) < 0.002f);
	VALIDATE(fabsf(pelvisMoved.z) < 0.002f);
	VALIDATE(Length(swayed[2] - straight[2]) < 0.002f && Length(swayed[3] - straight[3]) < 0.002f && Length(swayed[4] - straight[4]) < 0.002f);
	for (int i = 0; i < 5; i++) VALIDATE(Length(back[i] - straight[i]) < 0.0005f);

	// To the left is the other way from the right
	solve(run, -0.05f);
	Vec3 right[5];
	bones(run, right);
	VALIDATE(Length((right[0] - straight[0]) + pelvisMoved) < 0.002f);
	VALIDATE(Dot(pelvisMoved, run.walker->Report().feet[0].ankle - run.walker->Report().feet[1].ankle) * Dot(right[0] - straight[0], run.walker->Report().feet[0].ankle - run.walker->Report().feet[1].ankle) < 0);

	// With no lean spine there is no upper body to hold back, and the whole body goes with the pelvis
	{
		WalkRun whole(MarySueLegs());
		whole.Start();
		Vec3 a[5], b[5];
		solve(whole, 0);
		bones(whole, a);
		solve(whole, 0.05f);
		bones(whole, b);
		VALIDATE(Length((b[3] - a[3]) - (b[0] - a[0])) < 0.002f && Length(b[3] - a[3]) > 0.04f);
	}

	VALIDATE(Throws([&]() { run.rig->Spine().SetHipSway(NAN); }));
	VALIDATE(Throws([&]() { run.rig->Spine().SetHipSway(0.6f); }));
	printf("Hip sway: passed\n");
}

void TestWalkTightrope()
{
	// Mark's walk and the jog, run and sprint of the presets, on MarySue's legs, with the feet on their own lines, half way in and on one line
	const float tightropes[3] = { 0.0f, 0.5f, 1.0f };
	for (const TightropeGait& g : tightropeGaits)
	{
		TightropeResult flat;
		for (float tightrope : tightropes)
		{
			WalkRun run(MarySueLegs());
			run.rig->Spine().SetLeanSpine("spine_01");
			IK::WalkSettings ws = run.walker->GetSettings();
			ApplyTightropeGait(ws, g, tightrope);
			run.walker->SetSettings(ws);
			run.Start();
			StandingLine standing = MeasureStanding(run);
			if (!g.isMarks) run.StartMoving(standing.forward * g.speed);

			const TightropeBones bones{ { 3, 7 }, { 4, 8 }, { 5, 9 }, 1, 10, 13, { 14, 17 } };
			TightropeResult res = MeasureTightrope(run, standing, bones, g.speed, 12.0f);
			if (tightrope == 0) flat = res;
			CheckTightrope("Walk tightrope", g, tightrope, res, flat);
		}
	}

	// Bad values are refused, and the walk keeps the settings it has
	{
		WalkRun run(MarySueLegs());
		IK::WalkSettings ws = run.walker->GetSettings();
		auto expectBad = [&](float value)
			{
				IK::WalkSettings bad = ws;
				bad.tightrope = value;
				return Throws([&]() { run.walker->SetSettings(bad); });
			};
		VALIDATE(expectBad(-0.01f) && expectBad(1.01f) && expectBad(std::numeric_limits<float>::quiet_NaN()) && expectBad(std::numeric_limits<float>::infinity()));
		VALIDATE(run.walker->GetSettings().tightrope == 0);
		for (float good : { 0.0f, 0.25f, 1.0f })
		{
			ws.tightrope = good;
			run.walker->SetSettings(ws);
			VALIDATE(run.walker->GetSettings().tightrope == good);
		}
	}

	// Strafing and backpedalling: facing +x, a strafe keeps the feet apart whatever the tightrope, a backpedal puts them on the line
	{
		float strafeGap[2] = { 0, 0 };
		for (int k = 0; k < 2; k++)
		{
			WalkRun run(MarySueLegs());
			IK::WalkSettings ws = run.walker->GetSettings();
			ApplyMarksWalk(ws);
			ws.tightrope = (float)k;
			run.walker->SetSettings(ws);
			run.Start();
			float leastGap = 1.0e9f;
			for (float t = 0; t < 10.0f; t += run.dt)
			{
				run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 1, 0 }, 1.0f, Vec3{ 1, 0, 0 } });
				run.Frame();
				if (t > 4.0f) leastGap = WalkMin(leastGap, run.walker->Report().footGap);
			}
			strafeGap[k] = leastGap;
			VALIDATE(run.walker->Report().crossoverFrames == 0 && run.rigOutOfReach == 0 && run.worstSlip < 0.001f);
		}
		printf("Walk tightrope strafing: the least gap across the facing is %.1f mm at 0 and %.1f mm at 1\n", 1000.0f * strafeGap[0], 1000.0f * strafeGap[1]);
		VALIDATE(fabsf(strafeGap[1] - strafeGap[0]) < 0.01f && strafeGap[1] > 0.03f);

		WalkRun back(MarySueLegs());
		IK::WalkSettings ws = back.walker->GetSettings();
		ApplyMarksWalk(ws);
		ws.tightrope = 1.0f;
		back.walker->SetSettings(ws);
		back.Start(Vec3{ 0, 0, 0 });
		LineProbe probe;
		const TightropeBones bones{ { 3, 7 }, { 4, 8 }, { 5, 9 }, 1, 10, 13, { 14, 17 } };
		for (float t = 0; t < 10.0f; t += back.dt)
		{
			back.walker->SetIntent(IK::WalkIntent{ Vec3{ -1, 0, 0 }, 1.0f, Vec3{ 1, 0, 0 } });
			back.Frame();
			probe.Sample(*back.walker, *back.pose, bones, t > 5.0f);
		}
		printf("Walk tightrope backpedalling: feet %.1f mm and %.1f mm from the line, slip %.3f mm\n", 1000.0f * probe.MeanAcross(0), 1000.0f * probe.MeanAcross(1), 1000.0f * probe.worstSlip);
		VALIDATE(fabsf(probe.MeanAcross(0)) < 0.02f && fabsf(probe.MeanAcross(1)) < 0.02f);
		VALIDATE(back.rigOutOfReach == 0 && back.walker->Report().outOfReachFrames == 0 && probe.worstSlip < 0.001f);
	}

	printf("Walk tightrope: passed\n");
}

// The real MarySue: the same gaits and tightropes on her cooked skeleton, her shins and ankles as the doll file has them
void TestWalkTightropeOnDoll(const IDollModel& doll)
{
	const Geometry::ISubModel& body = doll.GetSubModel(0);
	const TightropeBones bones{ { body.GetBoneIndex("calf_l"), body.GetBoneIndex("calf_r") }, { body.GetBoneIndex("foot_l"), body.GetBoneIndex("foot_r") }, { body.GetBoneIndex("ball_l"), body.GetBoneIndex("ball_r") }, body.GetBoneIndex("pelvis"), body.GetBoneIndex("spine_03"), body.GetBoneIndex("head"), { body.GetBoneIndex("upperarm_l"), body.GetBoneIndex("upperarm_r") } };
	VALIDATE(bones.calf[0] > 0 && bones.calf[1] > 0 && bones.ankle[0] > 0 && bones.ankle[1] > 0 && bones.ball[0] > 0 && bones.ball[1] > 0 && bones.pelvis > 0 && bones.chest > 0 && bones.head > 0 && bones.upperArm[0] > 0 && bones.upperArm[1] > 0);

	const float tightropes[3] = { 0.0f, 0.5f, 1.0f };
	for (const TightropeGait& g : tightropeGaits)
	{
		TightropeResult flat;
		for (float tightrope : tightropes)
		{
			DollWalkRun run(body);
			run.rig->Spine().SetLeanSpine("spine_01 spine_02 spine_03 spine_04");
			IK::WalkSettings ws = run.walker->GetSettings();
			ApplyTightropeGait(ws, g, tightrope);
			run.walker->SetSettings(ws);
			run.Start();
			StandingLine standing = MeasureStanding(run);
			if (!g.isMarks) run.StartMoving(standing.forward * g.speed);

			TightropeResult res = MeasureTightrope(run, standing, bones, g.speed, 12.0f);
			if (tightrope == 0) flat = res;
			CheckTightrope("Walk tightrope, MarySue,", g, tightrope, res, flat);
		}
	}

	printf("Walk tightrope, MarySue: passed\n");
}


void TestFootBallTurn()
{
	WalkBiped biped;
	AutoFree<Skinning::ISkeletonPose> pose = Skinning::CreateSkeletonPose(biped.Array());
	AutoFree<IK::IDollRig> rig = IK::CreateDollRig(biped.Array());
	cstr left = "thigh_l calf_l foot_l";
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 0.5f, 0.25f, 0 });
	IK::DollSurroundings surroundings{ nullptr };

	auto solve = [&]()
	{
		pose->ClearIKCorrections();
		rig->Solve(*pose, model, 1.0f / 60.0f, surroundings);
	};

	solve();
	Vec3 ankleBefore = BonePosition(*pose, model, 4);
	Vec3 ballBefore = BonePosition(*pose, model, 5);
	Vec3 rightBallUp = Rotate3(pose->GetBoneWorld(9), Vec3{ 0, 0, 1 });
	VALIDATE(Length(Rotate3(pose->GetBoneWorld(5), Vec3{ 0, 0, 1 }) - Vec3{ 0, 0, 1 }) < 1.0e-4f);

	// 30 degrees about the world's x axis tips the ball bone's up (+z) towards -y, by the right hand rule, and leaves the ankle and the ball's own origin where they were
	rig->Feet().SetFootBallTurn(left, Vec3{ 2, 0, 0 }, Degrees{ 30.0f });
	solve();
	Vec3 up = Rotate3(pose->GetBoneWorld(5), Vec3{ 0, 0, 1 });
	VALIDATE(fabsf(AngleBetweenDegrees(up, Vec3{ 0, 0, 1 }) - 30.0f) < 0.01f);
	VALIDATE(fabsf(up.y + 0.5f) < 1.0e-4f && fabsf(up.z - 0.8660254f) < 1.0e-4f && fabsf(up.x) < 1.0e-4f);
	VALIDATE(Length(BonePosition(*pose, model, 4) - ankleBefore) < 1.0e-5f && Length(BonePosition(*pose, model, 5) - ballBefore) < 1.0e-5f);

	// The other foot is not turned, and the turn stays from solve to solve until it is set again
	VALIDATE(Length(Rotate3(pose->GetBoneWorld(9), Vec3{ 0, 0, 1 }) - rightBallUp) < 1.0e-5f);
	solve();
	VALIDATE(fabsf(AngleBetweenDegrees(Rotate3(pose->GetBoneWorld(5), Vec3{ 0, 0, 1 }), Vec3{ 0, 0, 1 }) - 30.0f) < 0.01f);

	// Negative turns the other way
	rig->Feet().SetFootBallTurn(left, Vec3{ 1, 0, 0 }, Degrees{ -15.0f });
	solve();
	VALIDATE(Rotate3(pose->GetBoneWorld(5), Vec3{ 0, 0, 1 }).y > 0.25f);

	// Zero forgets it, and the ball is as the animation had it
	rig->Feet().SetFootBallTurn(left, Vec3{ 1, 0, 0 }, Degrees{ 0 });
	solve();
	VALIDATE(Length(Rotate3(pose->GetBoneWorld(5), Vec3{ 0, 0, 1 }) - Vec3{ 0, 0, 1 }) < 1.0e-4f);

	// A zero axis, a turn that is not finite or is over 90 degrees, a chain of two bones and a bone that is not there are refused
	VALIDATE(Throws([&]() { rig->Feet().SetFootBallTurn(left, Vec3{ 0, 0, 0 }, Degrees{ 10.0f }); }));
	VALIDATE(Throws([&]() { rig->Feet().SetFootBallTurn(left, Vec3{ NAN, 0, 0 }, Degrees{ 10.0f }); }));
	VALIDATE(Throws([&]() { rig->Feet().SetFootBallTurn(left, Vec3{ 1, 0, 0 }, Degrees{ NAN }); }));
	VALIDATE(Throws([&]() { rig->Feet().SetFootBallTurn(left, Vec3{ 1, 0, 0 }, Degrees{ 91.0f }); }));
	VALIDATE(Throws([&]() { rig->Feet().SetFootBallTurn("thigh_l calf_l", Vec3{ 1, 0, 0 }, Degrees{ 10.0f }); }));
	VALIDATE(Throws([&]() { rig->Feet().SetFootBallTurn("thigh_l calf_l nowhere", Vec3{ 1, 0, 0 }, Degrees{ 10.0f }); }));

	// Up to eight chains hold turns
	rig->Feet().SetFootBallTurn(left, Vec3{ 1, 0, 0 }, Degrees{ 10.0f });
	rig->Feet().SetFootBallTurn("thigh_r calf_r foot_r", Vec3{ 1, 0, 0 }, Degrees{ 10.0f });
	solve();
	VALIDATE(fabsf(AngleBetweenDegrees(Rotate3(pose->GetBoneWorld(5), Vec3{ 0, 0, 1 }), Vec3{ 0, 0, 1 }) - 10.0f) < 0.01f);
	VALIDATE(fabsf(AngleBetweenDegrees(Rotate3(pose->GetBoneWorld(9), Vec3{ 0, 0, 1 }), Vec3{ 0, 0, 1 }) - 10.0f) < 0.01f);

	printf("IK foot ball turn: passed\n");
}

// A walk restarted after a solve starts as a first start does. The pose still carries the IK corrections of the last solve (the pelvis dropped to the crouch of the walk, the ankles with it), which a restart has not cleared,
// and the body has been put at the feet, higher than the walk's model was. A walk with no floor to ask takes the floor from its ankles, and a start from the corrected ankles put it 3 cm above where it stood, and the pelvis there
void TestWalkRestartAfterSolve()
{
	WalkRun run;
	run.Start();
	for (int i = 0; i < 120; i++) run.Frame();
	float firstRoot = run.walker->Report().root.z;
	VALIDATE(fabsf(firstRoot + run.walker->GetSettings().crouchMetres) < 0.002f);

	// What the doll house does: the pose as the last solve left it, the model at the feet on the floor of 0, and no floor query
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 0, 0, 0 }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ -90.0f });
	run.walker->Start(*run.pose, model, nullptr);
	for (int i = 0; i < 2; i++)
	{
		VALIDATE(fabsf(run.walker->Report().feet[i].floorHeight) < 1.0e-4f);
	}

	for (int i = 0; i < 180; i++) run.Frame();
	float restartedRoot = run.walker->Report().root.z;
	printf("Walk restart after a solve: the root stood at %.4f m, and %.4f m after the restart, the feet's floors at %.4f and %.4f m\n", firstRoot, restartedRoot, run.walker->Report().feet[0].floorHeight, run.walker->Report().feet[1].floorHeight);
	VALIDATE(fabsf(restartedRoot - firstRoot) < 1.0e-4f);
	printf("Walk restart after a solve: passed\n");
}

// A landing dips the pelvis on the spring and it comes back: NotifyLanding, and a drop off a ledge seen by the walker
void TestWalkLanding()
{
	{
		WalkRun run;
		run.Start();
		VALIDATE(Throws([&]() { run.walker->NotifyLanding(-1.0f); }));
		VALIDATE(Throws([&]() { run.walker->NotifyLanding(std::numeric_limits<float>::quiet_NaN()); }));
		float rootBefore = run.walker->Report().root.z;
		run.walker->NotifyLanding(2.0f);
		float deepest = 0, lowest = rootBefore;
		int32 deepestFrame = 0;
		for (int i = 0; i < 90; i++)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 0, 0, 0 }, 0 });
			run.Frame();
			const IK::WalkReport& r = run.walker->Report();
			if (r.landingDip > deepest) { deepest = r.landingDip; deepestFrame = i; }
			lowest = WalkMin(lowest, r.root.z);
		}
		const IK::WalkReport& r = run.walker->Report();
		printf("Walk landing: 2 m/s dips %.4f m at frame %d, root down %.4f m, after 1.5 s %.6f m, %d landings\n", deepest, deepestFrame, rootBefore - lowest, r.landingDip, r.landings);
		VALIDATE(r.landings == 1);
		VALIDATE(fabsf(deepest - 2.0f * 0.05f) < 0.01f);          // landingDipMetres per 1 m/s, at the spring's deepest, which falls between frames
		VALIDATE(fabsf((rootBefore - lowest) - deepest) < 0.002f);
		VALIDATE(deepestFrame > 2 && deepestFrame < 20);
		VALIDATE(fabsf(r.landingDip) < 0.001f && fabsf(r.root.z - rootBefore) < 0.001f);
		VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);

		// A hard landing is capped at maxLandingDipMetres
		run.walker->NotifyLanding(20.0f);
		float hard = 0;
		for (int i = 0; i < 30; i++) { run.Frame(); hard = WalkMax(hard, run.walker->Report().landingDip); }
		printf("Walk landing: 20 m/s dips %.4f m\n", hard);
		VALIDATE(hard <= 0.2f + 0.001f && hard > 0.15f);
	}

	// Walking off a 20 cm ledge: the step down is an impact of its own, 8 cm beyond autoLandingDropMetres
	{
		WalkRun run;
		run.floor->AddStep(-1.0f, -1.0f, 0.6f, 1.0f, 0.2f);
		run.Start(Vec3{ 0, 0, 0.2f });
		VALIDATE(run.walker->Report().landings == 0);
		float deepest = 0;
		for (int i = 0; i < 180; i++)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
			run.Frame();
			deepest = WalkMax(deepest, run.walker->Report().landingDip);
		}
		int32 landings = run.walker->Report().landings;
		VALIDATE(run.StopAndSettle(4.0f));
		run.Print("ledge");
		float expected = 0.05f * sqrtf(2.0f * 9.81f * (0.2f - 0.12f));
		printf("Walk ledge: %d landings, dip %.4f m (%.4f m at the spring's deepest)\n", landings, deepest, expected);
		VALIDATE(landings == 2); // a step down for each foot
		VALIDATE(deepest > 0.8f * expected && deepest < expected + 0.002f);
		VALIDATE(run.alternationBreaks == 0 && run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);
	}
	printf("Walk landing: passed\n");
}

// The torso leans into acceleration and banks into turns, within its limits, and stands up again at rest
void TestWalkLean()
{
	WalkRun run;
	VALIDATE(Throws([&]() { run.rig->Spine().SetLeanSpine("pelvis"); }));       // carries the legs
	VALIDATE(Throws([&]() { run.rig->Spine().SetLeanSpine("spine_01 spine_x"); }));
	VALIDATE(Throws([&]() { run.rig->Spine().SetBodyLean(Degrees{ 50 }, Degrees{ 0 }); }));
	run.rig->Spine().SetLeanSpine("spine_01");
	run.Start();

	float accelPitch = 0, runPitch = 0, maxPitch = 0, bankLeft = 0, bankRight = 0, maxRoll = 0;
	for (int i = 0; i < 30; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();
		accelPitch = WalkMax(accelPitch, run.walker->Report().leanPitch.degrees);
	}
	for (int i = 0; i < 240; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 3.0f });
		run.Frame();
		if (i > 180) runPitch = WalkMax(runPitch, run.walker->Report().leanPitch.degrees);
		maxPitch = WalkMax(maxPitch, fabsf(run.walker->Report().leanPitch.degrees));
	}

	// The rig leans the spine as the walker asks: the spine's up tips forward by about the pitch
	const IK::RigReport& rr = run.rig->LastReport();
	Matrix4x4 model = run.walker->Model();
	Vec3 spineUp = Normalize(BonePosition(*run.pose, model, 11) - BonePosition(*run.pose, model, 10));
	Vec3 forward = run.walker->Report().forward;
	float tipped = asinf(WalkMax(-1.0f, WalkMin(1.0f, Dot(spineUp, forward)))) / DEGREES_TO_RADIANS_QUOTIENT();
	printf("Walk lean: rig pitch %.2f roll %.2f deg, spine tips %.2f deg forward\n", rr.leanPitch.degrees, rr.leanRoll.degrees, tipped);
	VALIDATE(fabsf(rr.leanPitch.degrees - run.walker->Report().leanPitch.degrees) < 1.0f);
	VALIDATE(fabsf(tipped - rr.leanPitch.degrees) < 1.0f);

	// A circle to the left, then to the right, at a walk
	for (int i = 0; i < 360; i++)
	{
		float a = (i / 60.0f) * 1.2f;
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ cosf(a), sinf(a), 0 }, 0.9f });
		run.Frame();
		if (i > 120) bankLeft = WalkMax(bankLeft, run.walker->Report().leanRoll.degrees);
		maxRoll = WalkMax(maxRoll, fabsf(run.walker->Report().leanRoll.degrees));
	}
	float a0 = 360 / 60.0f * 1.2f;
	for (int i = 0; i < 360; i++)
	{
		float a = a0 - (i / 60.0f) * 1.2f;
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ cosf(a), sinf(a), 0 }, 0.9f });
		run.Frame();
		if (i > 120) bankRight = WalkMax(bankRight, -run.walker->Report().leanRoll.degrees);
		maxRoll = WalkMax(maxRoll, fabsf(run.walker->Report().leanRoll.degrees));
	}
	VALIDATE(run.StopAndSettle(4.0f));
	for (int i = 0; i < 120; i++) run.Frame();
	const IK::WalkReport& r = run.walker->Report();
	run.Print("lean");
	printf("Walk lean: accelerating %.2f, running %.2f, most %.2f deg forward; banks %.2f left, %.2f right, most %.2f deg; at rest %.3f, %.3f deg\n",
		accelPitch, runPitch, maxPitch, bankLeft, bankRight, maxRoll, r.leanPitch.degrees, r.leanRoll.degrees);
	VALIDATE(accelPitch > 1.0f);
	VALIDATE(runPitch > 5.0f);
	VALIDATE(maxPitch <= 15.0f + 0.001f && maxRoll <= 10.0f + 0.001f);
	VALIDATE(bankLeft > 1.0f && bankRight > 1.0f);
	VALIDATE(fabsf(r.leanPitch.degrees) < 0.1f && fabsf(r.leanRoll.degrees) < 0.1f);
	VALIDATE(fabsf(run.rig->LastReport().leanPitch.degrees) < 0.1f);
	VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0 && run.worstSlip < 0.001f);

	// Clamped: a strong lean per acceleration stops at maxLeanPitch
	IK::WalkSettings ws = run.walker->GetSettings();
	ws.leanPerAcceleration = Degrees{ 20 };
	ws.runLean = Degrees{ 20 };
	ws.maxLeanPitch = Degrees{ 6 };
	run.walker->SetSettings(ws);
	float clamped = 0;
	for (int i = 0; i < 120; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 3.0f });
		run.Frame();
		clamped = WalkMax(clamped, fabsf(run.walker->Report().leanPitch.degrees));
	}
	printf("Walk lean: clamped at %.3f deg\n", clamped);
	VALIDATE(clamped <= 6.001f && clamped > 5.0f);
	printf("Walk lean: passed\n");
}

// How far the pelvis (bone 1) of the walk is ahead of the midpoint of the ankles (bones 4 and 8), along the walker's heading
float PelvisAheadOfAnkles(const WalkRun& run)
{
	Matrix4x4 model = run.walker->Model();
	Vec3 ankles = (BonePosition(*run.pose, model, 4) + BonePosition(*run.pose, model, 8)) * 0.5f;
	Vec3 forward = run.walker->Report().forward;
	return Dot(BonePosition(*run.pose, model, 1) - ankles, Vec3{ forward.x, forward.y, 0 });
}

// WalkSettings.pelvisForwardMetres sits the pelvis, and the body above it, that far ahead of the feet in a slow walk, the feet planted as before. It fades in with the speed, as walkLean does:
// standing and stopped the pelvis is over the feet, backpedalling it is as far behind, strafing it is over them, and running it is half as far again ahead.
// WalkSettings.walkLean pitches a slow walk forward by as much, and none standing
void TestWalkBalance()
{
	{
		WalkRun run;
		IK::WalkSettings ws = run.walker->GetSettings();
		VALIDATE(ws.pelvisForwardMetres == 0 && ws.walkLean.degrees == 0); // so the walk is as it was until tuned
		auto refuses = [&run](auto change)
			{
				IK::WalkSettings s = run.walker->GetSettings();
				change(s);
				return Throws([&]() { run.walker->SetSettings(s); });
			};
		VALIDATE(refuses([](IK::WalkSettings& s) { s.pelvisForwardMetres = 0.31f; }));
		VALIDATE(refuses([](IK::WalkSettings& s) { s.pelvisForwardMetres = -0.31f; }));
		VALIDATE(refuses([](IK::WalkSettings& s) { s.walkLean = Degrees{ 30.5f }; }));
		VALIDATE(refuses([](IK::WalkSettings& s) { s.walkLean = Degrees{ -20.5f }; }));
		VALIDATE(!refuses([](IK::WalkSettings& s) { s.pelvisForwardMetres = -0.3f; s.walkLean = Degrees{ 30 }; }));
	}

	struct Balance
	{
		float standing = 0;   // pelvis ahead of the ankles, standing
		float walking = 0;    // the same, averaged over 4 s of a 0.3 m/s walk
		float stopped = 0;    // the same, stopped and settled after the walk
		float speed = 0;      // the average speed over those 4 s
		float slip = 0, targetError = 0;
		int32 outOfReach = 0, forcedSteps = 0, steps = 0;
	};

	auto measure = [](float pelvisForward)
		{
			Balance b;
			WalkRun run;
			IK::WalkSettings ws = run.walker->GetSettings();
			ws.pelvisForwardMetres = pelvisForward;
			run.walker->SetSettings(ws);
			run.Start();
			for (int i = 0; i < 30; i++) run.Frame();
			b.standing = PelvisAheadOfAnkles(run);
			for (int i = 0; i < 360; i++)
			{
				run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.3f });
				run.Frame();
				if (i >= 120)
				{
					b.walking += PelvisAheadOfAnkles(run) / 240.0f;
					b.speed += Length(run.walker->Report().velocity) / 240.0f;
				}
			}
			VALIDATE(run.StopAndSettle(4.0f));
			for (int i = 0; i < 60; i++) run.Frame();
			b.stopped = PelvisAheadOfAnkles(run);
			b.slip = run.worstSlip;
			b.targetError = run.worstTargetError;
			b.outOfReach = run.rigOutOfReach + run.walker->Report().outOfReachFrames;
			b.forcedSteps = run.walker->Report().forcedSteps;
			b.steps = run.walker->Report().steps;
			VALIDATE(run.alternationBreaks == 0);
			return b;
		};

	Balance b0 = measure(0);
	Balance b8 = measure(0.08f);
	printf("Walk balance: pelvis ahead of the ankles standing %+.4f m -> %+.4f m, walking at 0.3 m/s %+.4f m -> %+.4f m (%.3f -> %.3f m/s, %d -> %d steps, %d -> %d forced); heel slip %.4f -> %.4f mm, target error %.4f -> %.4f mm, %d -> %d out of reach\n",
		b0.standing, b8.standing, b0.walking, b8.walking, b0.speed, b8.speed, b0.steps, b8.steps, b0.forcedSteps, b8.forcedSteps, 1000.0f * b0.slip, 1000.0f * b8.slip, 1000.0f * b0.targetError, 1000.0f * b8.targetError, b0.outOfReach, b8.outOfReach);
	VALIDATE(fabsf(b8.standing - b0.standing) < 0.002f); // standing she is balanced over her feet
	VALIDATE(fabsf(b8.stopped - b0.stopped) < 0.002f);   // and again once stopped
	VALIDATE(fabsf(b8.walking - b0.walking - 0.08f) < 0.01f);
	VALIDATE(fabsf(b8.speed - b0.speed) < 0.02f);
	VALIDATE(b8.outOfReach == 0 && b0.outOfReach == 0);
	VALIDATE(b8.slip < 0.001f && b8.targetError < WalkMax(0.001f, 2.0f * b0.targetError));
	VALIDATE(b8.forcedSteps == b0.forcedSteps);

	// Other gaits: the pelvis ahead of the ankles on average, facing +X, over the last 3 s of 6 s
	struct Gait { cstr name; Vec3 direction; float speed; float lead; };
	const Gait gaits[] = { { "backpedalling", Vec3{ -1, 0, 0 }, 0.3f, -1.0f }, { "strafing", Vec3{ 0, 1, 0 }, 0.3f, 0.0f }, { "running", Vec3{ 1, 0, 0 }, 3.0f, 1.5f } };
	for (const Gait& g : gaits)
	{
		float ahead[2] = { 0, 0 };
		int32 trouble = 0;
		for (int k = 0; k < 2; k++)
		{
			WalkRun run;
			IK::WalkSettings ws = run.walker->GetSettings();
			ws.pelvisForwardMetres = k == 0 ? 0 : 0.08f;
			run.walker->SetSettings(ws);
			run.Start();
			for (int i = 0; i < 360; i++)
			{
				run.walker->SetIntent(IK::WalkIntent{ g.direction, g.speed, Vec3{ 1, 0, 0 } });
				run.Frame();
				if (i >= 180) ahead[k] += PelvisAheadOfAnkles(run) / 180.0f;
			}
			trouble += run.rigOutOfReach + run.walker->Report().outOfReachFrames + run.alternationBreaks;
			VALIDATE(run.StopAndSettle(4.0f));
		}
		printf("Walk balance: %s, pelvis forward +0.08 m moves the pelvis %+.4f m along the heading (%+.4f -> %+.4f m), %d out of reach or alternation breaks\n", g.name, ahead[1] - ahead[0], ahead[0], ahead[1], trouble);
		VALIDATE(fabsf(ahead[1] - ahead[0] - 0.08f * g.lead) < 0.015f);
		VALIDATE(trouble == 0);
	}

	// Walk lean: upright standing, 8 degrees forward walking slowly, upright again stopped
	auto lean = [](Degrees walkLean, float& standingPitch, float& walkingPitch, float& stoppedPitch)
		{
			WalkRun run;
			run.rig->Spine().SetLeanSpine("spine_01");
			IK::WalkSettings ws = run.walker->GetSettings();
			ws.walkLean = walkLean;
			run.walker->SetSettings(ws);
			run.Start();
			standingPitch = 0;
			for (int i = 0; i < 60; i++)
			{
				run.Frame();
				standingPitch = WalkMax(standingPitch, fabsf(run.walker->Report().leanPitch.degrees));
			}
			walkingPitch = 0;
			for (int i = 0; i < 300; i++)
			{
				run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.3f });
				run.Frame();
				if (i >= 180) walkingPitch += run.walker->Report().leanPitch.degrees / 120.0f;
			}
			VALIDATE(run.StopAndSettle(4.0f));
			for (int i = 0; i < 120; i++) run.Frame();
			stoppedPitch = run.walker->Report().leanPitch.degrees;
			VALIDATE(fabsf(run.rig->LastReport().leanPitch.degrees - stoppedPitch) < 0.1f);
			VALIDATE(run.rigOutOfReach == 0 && run.walker->Report().outOfReachFrames == 0);
		};

	float stand0, walk0, stop0, stand8, walk8, stop8;
	lean(Degrees{ 0 }, stand0, walk0, stop0);
	lean(Degrees{ 8 }, stand8, walk8, stop8);
	printf("Walk balance: walk lean 0 deg pitches %.3f standing, %.3f walking at 0.3 m/s, %.3f stopped; 8 deg pitches %.3f, %.3f, %.3f\n", stand0, walk0, stop0, stand8, walk8, stop8);
	VALIDATE(stand8 < 0.01f && fabsf(stop8) < 0.1f);
	VALIDATE(fabsf(walk0) < 0.2f);
	VALIDATE(fabsf(walk8 - walk0 - 8.0f) < 0.3f);
	printf("Walk balance: passed\n");
}


// A walk at the pace of a doll whose stride is as long for its legs as MarySue's: her legs reach 0.79 m and she walks at 1.4 m/s in strides of up to 0.85 m, and the test biped's reach 0.93 m, so its equal is a walk at 1.65 m/s
void PaceLikeMarySue(IK::WalkSettings& ws, float speed)
{
	ws.speed = speed;
	float stride = speed * (ws.stepSeconds + ws.doubleSupportSeconds) * 1.02f;
	ws.maxStepMetres = WalkMax(ws.maxStepMetres, stride);
}

// A walk at a steady pace holds it. A planted foot trails its hip by about half a stride at the end of its stance, and a leash that started nearer than that slowed the body at every stride, which sped up again as the foot stepped
// and slowed again at the next, a cycle of the speed that never settled. Seen from outside: the speed, the distance and the steps taken
void TestWalkSteadyPace()
{
	struct Case { cstr name; float speed; bool isMarySue; };
	const Case cases[] = { { "default walk", 0.9f, false }, { "MarySue's stride 1.2 m/s", 1.2f, true }, { "MarySue's stride 1.5 m/s", 1.5f, true }, { "MarySue's stride 1.65 m/s", 1.65f, true } };
	for (const Case& c : cases)
	{
		WalkRun run;
		IK::WalkSettings ws = run.walker->GetSettings();
		if (c.isMarySue) PaceLikeMarySue(ws, c.speed);
		else ws.speed = c.speed;
		run.walker->SetSettings(ws);
		run.Start();

		const float settleSeconds = 4.0f, seconds = 30.0f;
		float slowest = 1.0e9f, highest = 0;
		float x0 = run.walker->Report().root.x;
		int32 steps0 = 0;
		for (float t = 0; t < settleSeconds + seconds; t += run.dt)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, c.speed });
			run.Frame();
			if (t >= settleSeconds)
			{
				if (steps0 == 0) { steps0 = run.walker->Report().steps; x0 = run.walker->Report().root.x; }
				float s = run.walker->Report().speed;
				slowest = WalkMin(slowest, s);
				highest = WalkMax(highest, s);
			}
		}

		const IK::WalkReport& r = run.walker->Report();
		float metres = r.root.x - x0;
		float stride = c.speed * (ws.stepSeconds + ws.doubleSupportSeconds);
		printf("Walk steady pace, %s: speed %.4f to %.4f m/s over %.0f s after %.0f s, %.2f m, %d steps, %d forced, %d out of reach (walker %d)\n",
			c.name, slowest, highest, seconds, settleSeconds, metres, r.steps - steps0, r.forcedSteps, run.rigOutOfReach, r.outOfReachFrames);
		VALIDATE(slowest > 0.985f * c.speed && highest < 1.015f * c.speed);
		VALIDATE(fabsf(metres - c.speed * seconds) < 0.01f * c.speed * seconds);
		VALIDATE(fabsf((float)(r.steps - steps0) - metres / stride) < 3.0f); // a foot lands every stepSeconds + doubleSupportSeconds, a stride of the pace
		VALIDATE(run.alternationBreaks == 0 && r.forcedSteps == 0);
		VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0);
		VALIDATE(run.worstSlip < 0.001f);
	}

	printf("Walk steady pace: passed\n");
}

// A run slowed to a walk settles to the walk's pace and stays there: the gait blends to a walk, and the speed neither falls short of the pace nor cycles about it afterwards
void TestWalkRunToWalkSettles()
{
	const float walkSpeed = 1.65f, runSpeed = 3.8f;
	WalkRun run;
	IK::WalkSettings ws = run.walker->GetSettings();
	PaceLikeMarySue(ws, walkSpeed);
	ws.runSpeed = runSpeed;
	ws.runThresholdSpeed = walkSpeed + 0.1f;
	float runStride = ws.runSpeed * (ws.runStepSeconds - ws.runFlightSeconds) * 1.02f;
	if (ws.runMaxStepMetres < runStride) ws.runMaxStepMetres = runStride;
	run.walker->SetSettings(ws);
	run.Start();

	for (float t = 0; t < 8.0f; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, runSpeed });
		run.Frame();
	}
	VALIDATE(run.walker->Report().runBlend == 1.0f);
	VALIDATE(run.walker->Report().speed > 0.97f * runSpeed);

	const float limitSeconds = 8.0f, holdSeconds = 15.0f;
	float settledAt = -1;
	float slowest = 1.0e9f, highest = 0;
	float undershoot = 1.0e9f;
	int32 runBlendRises = 0;
	float lastBlend = run.walker->Report().runBlend;
	for (float t = 0; t < limitSeconds + holdSeconds; t += run.dt)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, walkSpeed });
		run.Frame();
		const IK::WalkReport& r = run.walker->Report();
		if (r.runBlend > lastBlend) runBlendRises++;
		lastBlend = r.runBlend;
		undershoot = WalkMin(undershoot, r.speed);
		if (settledAt < 0 && r.runBlend == 0 && fabsf(r.speed - walkSpeed) < 0.02f * walkSpeed)
		{
			settledAt = t;
		}
		if (settledAt >= 0 && t >= limitSeconds)
		{
			slowest = WalkMin(slowest, r.speed);
			highest = WalkMax(highest, r.speed);
		}
	}

	const IK::WalkReport& r = run.walker->Report();
	printf("Walk run to walk: settled to the walk at %.2f s, then speed %.4f to %.4f m/s over %.0f s after %.0f s (lowest %.3f m/s on the way), %d runBlend rises, %d steps, %d forced, %d out of reach (walker %d)\n",
		settledAt, slowest, highest, holdSeconds, limitSeconds, undershoot, runBlendRises, r.steps, r.forcedSteps, run.rigOutOfReach, r.outOfReachFrames);
	VALIDATE(settledAt >= 0 && settledAt < limitSeconds);
	VALIDATE(slowest > 0.985f * walkSpeed && highest < 1.015f * walkSpeed);
	VALIDATE(runBlendRises == 0 && r.runBlend == 0);
	VALIDATE(run.alternationBreaks == 0 && r.forcedSteps == 0);
	VALIDATE(run.worstSlip < 0.001f);
	printf("Walk run to walk: passed\n");
}

// The heel of a planted foot that trails the body rises smoothly, at most toeOffPitch in a tenth of a second, at any frame rate. It used to wait for the roll of its heel strike to lie flat, then jump to its full rise in one frame
// just before the other foot landed, snapping the stance knee. Seen from outside: the roll of each planted foot, the bend of its knee (bones 2, 3, 4 left, 6, 7, 8 right) and the drop of the pelvis, in MarySue's long stride
void TestWalkHeelRiseSmooth()
{
	const float speed = 1.65f;
	const float rates[] = { 60.0f, 240.0f, 600.0f }; // 1x, 0.25x and 0.1x slow motion of a 60 Hz display
	for (float rate : rates)
	{
		WalkRun run;
		run.dt = 1.0f / rate;
		IK::WalkSettings ws = run.walker->GetSettings();
		PaceLikeMarySue(ws, speed);
		run.walker->SetSettings(ws);
		run.Start();

		auto kneeBend = [&run](int i)
			{
				Matrix4x4 model = run.walker->Model();
				Vec3 hip = BonePosition(*run.pose, model, i == 0 ? 2 : 6);
				Vec3 knee = BonePosition(*run.pose, model, i == 0 ? 3 : 7);
				Vec3 ankle = BonePosition(*run.pose, model, i == 0 ? 4 : 8);
				return AngleBetweenDegrees(hip - knee, ankle - knee);
			};

		const float settleSeconds = 3.0f, seconds = 6.0f;
		float worstRise = 0;       // the largest rise of the roll of a planted foot in a frame, degrees
		float worstKneeStep = 0;   // the largest change of the bend of a stance knee in a frame, while the other foot swings
		float worstDrop = 0;
		float lastRoll[2] = { 0, 0 }, lastKnee[2] = { 0, 0 };
		bool wasPlanted[2] = { false, false };
		int32 heelRises = 0;
		for (float t = 0; t < settleSeconds + seconds; t += run.dt)
		{
			run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, speed });
			run.Frame();
			const IK::WalkReport& r = run.walker->Report();
			for (int i = 0; i < 2; i++)
			{
				const IK::WalkFootReport& f = r.feet[i];
				float knee = kneeBend(i);
				if (t >= settleSeconds && f.isPlanted && wasPlanted[i])
				{
					float rise = f.roll.degrees - lastRoll[i];
					worstRise = WalkMax(worstRise, rise);
					if (f.roll.degrees > 1.0f && lastRoll[i] <= 1.0f) heelRises++;
					bool isOtherSwinging = !r.feet[1 - i].isPlanted;
					if (isOtherSwinging) worstKneeStep = WalkMax(worstKneeStep, fabsf(knee - lastKnee[i]));
				}
				lastRoll[i] = f.roll.degrees;
				lastKnee[i] = knee;
				wasPlanted[i] = f.isPlanted;
			}
			if (t >= settleSeconds) worstDrop = WalkMax(worstDrop, r.pelvisDrop);
		}

		const IK::WalkReport& r = run.walker->Report();
		float mostRise = ws.toeOffPitch.degrees * run.dt / 0.1f;
		printf("Walk heel rise at %.0f Hz: the heel of a planted foot rises %d times, at most %.3f deg a frame (limit %.3f), the stance knee changes at most %.3f deg a frame, the pelvis drops at most %.4f m, %d forced, %d out of reach (walker %d), slip %.4f mm\n",
			rate, heelRises, worstRise, mostRise, worstKneeStep, worstDrop, r.forcedSteps, run.rigOutOfReach, r.outOfReachFrames, 1000.0f * run.worstSlip);
		VALIDATE(heelRises > 0);                           // the trailing heel does rise in this long stride...
		VALIDATE(worstRise < 1.1f * mostRise + 0.01f);   // ...but never in a jump (it rose 20 deg in a frame). The heel strike laying down (footSettleRate) also rolls the foot up, a little slower
		VALIDATE(worstKneeStep < 3.0f + 360.0f * run.dt); // the knee bends smoothly: 7.3, 2.2 and 0.9 deg a frame at 60, 240 and 600 Hz, where the snap was 20.6, 16.4 and 15.6 deg // the knee bends smoothly: no snap of several degrees in one frame at any rate
		VALIDATE(r.forcedSteps == 0 && run.rigOutOfReach == 0 && r.outOfReachFrames == 0);
		VALIDATE(run.worstSlip < 0.001f);
	}

	printf("Walk heel rise: passed\n");
}

// WalkBiped with two eyes in the head, 8 cm forward and 3 cm to either side
struct EyeBiped
{
	Geometry::Bone bones[22];

	EyeBiped()
	{
		WalkBiped body;
		for (int i = 0; i < 20; i++) bones[i] = body.bones[i];
		bones[20] = MakeBone(20, 13, "eye_l", Vec3{ 0.03f, 0.08f, 0.05f });
		bones[21] = MakeBone(21, 13, "eye_r", Vec3{ -0.03f, 0.08f, 0.05f });
	}

	ArrayInternal<Geometry::Bone> Array() { return ArrayInternal<Geometry::Bone>{ bones, 22 }; }
};

// Yaw of a direction about world z, degrees anticlockwise from +Y, the biped's forward
float YawFromY(const Vec3& d)
{
	return atan2f(-d.x, d.y) / DEGREES_TO_RADIANS_QUOTIENT();
}

// The eyes lead the head, within their limits, and saccades are deterministic
void TestEyes()
{
	using namespace IK;
	EyeBiped biped;
	AutoFree<Skinning::ISkeletonPose> pose = Skinning::CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	Matrix4x4 model = Matrix4x4::Identity();
	float dt = 1.0f / 60.0f;

	VALIDATE(Throws([&]() { rig->Eyes().SetEyeBones("eye_l eye_x"); }));
	rig->LookAt().SetLookAtBones("neck_01 neck_02 head", "eye_l eye_r");
	VALIDATE(Throws([&]() { rig->Eyes().SetEyeBones("eye_q"); }));
	auto badEyes = [&](auto change)
		{
			EyeSettings s;
			change(s);
			return Throws([&]() { rig->Eyes().SetEyeSettings(s); });
		};
	VALIDATE(badEyes([](EyeSettings& s) { s.maxYaw = Degrees{ 95 }; }));
	VALIDATE(badEyes([](EyeSettings& s) { s.maxPitch = Degrees{ -1 }; }));
	VALIDATE(badEyes([](EyeSettings& s) { s.trackRate = -1; }));
	VALIDATE(badEyes([](EyeSettings& s) { s.saccadeSeconds = 0; }));
	VALIDATE(badEyes([](EyeSettings& s) { s.saccadeAmplitude = Degrees{ 20 }; }));
	VALIDATE(badEyes([](EyeSettings& s) { s.trackRate = std::numeric_limits<float>::quiet_NaN(); }));

	LookAtSettings ls = rig->LookAt().GetLookAtSettings();
	ls.blendRate = 0;
	rig->LookAt().SetLookAtSettings(ls); // the head eases at turnRate 8, the eyes at 25
	VALIDATE(rig->Eyes().GetEyeSettings().maxYaw.degrees == ls.eyeYawLimit);

	Vec3 eyeAt = BonePosition(*pose, model, 20);
	auto solve = [&]()
		{
			pose->ClearIKCorrections();
			rig->Solve(*pose, model, dt, DollSurroundings{});
			return rig->LastReport();
		};

	// Looking ahead, then 50 degrees to the left: after a tenth of a second the eyes are further round than the head. The first look snaps, as there is no direction to ease from
	rig->LookAt().SetLookAt(eyeAt + Vec3{ 0, 2.0f, 0 }, 1.0f);
	for (int i = 0; i < 30; i++) solve();
	Vec3 target = eyeAt + Vec3{ -sinf(50.0f * DEGREES_TO_RADIANS_QUOTIENT()), cosf(50.0f * DEGREES_TO_RADIANS_QUOTIENT()), 0 } * 2.0f;
	rig->LookAt().SetLookAt(target, 1.0f);
	RigReport early;
	for (int i = 0; i < 6; i++) early = solve();
	float eyeEarly = YawFromY(early.eyeDirection), headEarly = YawFromY(early.lookDirection);
	for (int i = 0; i < 180; i++) solve();
	RigReport late = solve();
	Vec3 eyeNow = BonePosition(*pose, model, 20);
	float onTarget = AngleBetweenDegrees(late.eyeDirection, target - eyeNow);
	printf("IK eyes: after 0.1 s eyes at %.2f, head at %.2f deg; after 3 s %.3f deg off the target, eyes %.2f deg of the head\n", eyeEarly, headEarly, onTarget, late.eyeYaw.degrees);
	VALIDATE(eyeEarly > headEarly + 10.0f);
	VALIDATE(late.eyeYaw.degrees >= 0 && late.eyeYaw.degrees <= 30.001f);
	VALIDATE(onTarget < 1.0f);

	// Far behind to the left the head stops at its yaw limit and the eyes at theirs
	Vec3 behind = eyeAt + Vec3{ -1.5f, -1.0f, 0 };
	rig->LookAt().SetLookAt(behind, 1.0f);
	for (int i = 0; i < 240; i++) solve();
	RigReport clamped = solve();
	printf("IK eyes: behind, head %.2f deg, eyes %.2f deg of the head\n", YawFromY(clamped.lookDirection), clamped.eyeYaw.degrees);
	VALIDATE(fabsf(clamped.eyeYaw.degrees - 30.0f) < 0.05f);

	// High above: the eye pitch is clamped at maxPitch
	EyeSettings es = rig->Eyes().GetEyeSettings();
	es.maxPitch = Degrees{ 10 };
	rig->Eyes().SetEyeSettings(es);
	VALIDATE(rig->LookAt().GetLookAtSettings().eyePitchLimit == 10.0f);
	rig->LookAt().SetLookAt(eyeAt + Vec3{ 0, 1.0f, 3.0f }, 1.0f);
	for (int i = 0; i < 240; i++) solve();
	RigReport up = solve();
	printf("IK eyes: above, eye pitch %.2f deg\n", up.eyePitch.degrees);
	VALIDATE(fabsf(up.eyePitch.degrees - 10.0f) < 0.05f);

	// Saccades: with a fixed target the gaze jumps about it, within the amplitude, and two rigs do the same
	auto saccades = [&](IDollRig& r, Skinning::ISkeletonPose& p, float* yaws, int n)
		{
			LookAtSettings l = r.LookAt().GetLookAtSettings();
			l.blendRate = 0;
			l.turnRate = 0;
			r.LookAt().SetLookAtSettings(l);
			EyeSettings e;
			e.saccadeAmplitude = Degrees{ 3 };
			e.saccadeSeconds = 0.4f;
			e.saccadeSeed = 7;
			r.Eyes().SetEyeSettings(e);
			r.LookAt().SetLookAt(eyeAt + Vec3{ 0, 2.0f, 0 }, 1.0f);
			for (int i = 0; i < n; i++)
			{
				p.ClearIKCorrections();
				r.Solve(p, model, dt, DollSurroundings{});
				yaws[i] = YawFromY(r.LastReport().eyeDirection);
			}
		};
	const int N = 240;
	float a[N], b[N];
	saccades(*rig, *pose, a, N);
	AutoFree<Skinning::ISkeletonPose> pose2 = Skinning::CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig2 = CreateDollRig(biped.Array());
	rig2->LookAt().SetLookAtBones("neck_01 neck_02 head", "eye_l eye_r");
	saccades(*rig2, *pose2, b, N);
	int jumps = 0;
	float most = 0, worstDiff = 0;
	for (int i = 60; i < N; i++)
	{
		if (fabsf(a[i] - a[i - 1]) > 0.5f) jumps++;
		most = WalkMax(most, fabsf(a[i]));
		worstDiff = WalkMax(worstDiff, fabsf(a[i] - b[i]));
	}
	printf("IK eyes: saccades %d jumps in 3 s, most %.2f deg off, rigs differ by %.5f deg\n", jumps, most, worstDiff);
	VALIDATE(jumps >= 3);
	VALIDATE(most <= 3.0f + 0.3f && most > 0.5f);
	VALIDATE(worstDiff < 1.0e-4f);

	// Eyes alone, without a look-at chain, and blank eyes turn them off
	AutoFree<IDollRig> eyesOnly = CreateDollRig(biped.Array());
	eyesOnly->Eyes().SetEyeBones("eye_l eye_r");
	LookAtSettings el = eyesOnly->LookAt().GetLookAtSettings();
	el.blendRate = 0;
	el.turnRate = 0;
	eyesOnly->LookAt().SetLookAtSettings(el);
	eyesOnly->LookAt().SetLookAt(eyeAt + Vec3{ -0.5f, 2.0f, 0 }, 1.0f);
	pose->ClearIKCorrections();
	eyesOnly->Solve(*pose, model, dt, DollSurroundings{});
	float alone = AngleBetweenDegrees(eyesOnly->LastReport().eyeDirection, Vec3{ -0.5f, 2.0f, 0 });
	printf("IK eyes: eyes alone %.3f deg off\n", alone);
	VALIDATE(alone < 0.5f);
	eyesOnly->Eyes().SetEyeBones("");
	VALIDATE(Throws([&]() { eyesOnly->LookAt().SetLookAt(eyeAt, 1.0f); }));
	printf("IK eyes: passed\n");
}

// A flight of five steps up, each rise high and tread deep, a landing 1.2 m long, and five down, from x = start. The boxes nest, so the highest under a point is its floor
void AddStairFlight(IK::IStepFloorSupervisor& floor, float start, float rise, float tread)
{
	const float landing = 1.2f;
	float end = start + 8.0f * tread + landing;
	for (int k = 0; k < 5; k++)
	{
		floor.AddStep(start + k * tread, -1.0f, end - k * tread, 1.0f, (k + 1) * rise);
	}
}

// Up and down a flight of stairs: the stair gait blends in, the stride and pace shorten, the torso leans into the climb and back on the descent, and no heel or ball goes into a tread or riser
void TestWalkStairs()
{
	WalkRun run;
	run.rig->Spine().SetLeanSpine("spine_01");
	const float start = 1.0f, rise = 0.17f, tread = 0.28f;
	AddStairFlight(*run.floor, start, rise, tread);
	const float top = start + 4.0f * tread, down = start + 4.0f * tread + 1.2f; // the top tread, the landing, starts at top and the descent at down
	run.Start();

	IK::WalkSettings ws = run.walker->GetSettings();
	VALIDATE(ws.stairMinRiseMetres == 0.06f && ws.stairStrideFraction == 0.6f && ws.stairLeanUp.degrees == 6.0f && ws.stairLeanDown.degrees == 3.0f);
	VALIDATE(Throws([&]() { IK::WalkSettings bad = ws; bad.stairStrideFraction = 0.1f; run.walker->SetSettings(bad); }));
	VALIDATE(Throws([&]() { IK::WalkSettings bad = ws; bad.stairLeanUp = Degrees{ std::numeric_limits<float>::quiet_NaN() }; run.walker->SetSettings(bad); }));
	VALIDATE(Throws([&]() { IK::WalkSettings bad = ws; bad.stairMinRiseMetres = 0; run.walker->SetSettings(bad); }));

	float climbSpeed = 0, descentSpeed = 0, climbLean = 0, descentLean = 0, maxBlend = 0, minBlend = 0;
	int32 climbOnStairs = 0, descentOnStairs = 0;
	const float goalX = start + 8.0f * tread + 1.2f + 2.0f;
	bool arrived = false;
	for (float t = 0; t < 30.0f; t += run.dt)
	{
		const IK::WalkReport& r = run.walker->Report();
		if (r.root.x > goalX) { arrived = true; break; }
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();

		float x = r.root.x;
		maxBlend = WalkMax(maxBlend, r.stairBlend);
		minBlend = WalkMin(minBlend, r.stairBlend);
		if (x > start + tread && x < top - tread)
		{
			climbLean = WalkMax(climbLean, r.leanPitch.degrees);
			if (r.isOnStairs) climbOnStairs++;
			if (r.stairBlend > 0.9f) climbSpeed = WalkMax(climbSpeed, r.speed);
		}
		if (x > down + tread && x < down + 3.0f * tread)
		{
			descentLean = WalkMin(descentLean, r.leanPitch.degrees);
			if (r.isOnStairs) descentOnStairs++;
			if (r.stairBlend < -0.9f) descentSpeed = WalkMax(descentSpeed, r.speed);
		}
	}
	VALIDATE(arrived);
	for (int i = 0; i < 90; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 0.9f });
		run.Frame();
	}
	const IK::WalkReport& r = run.walker->Report();
	float blendOnFlat = r.stairBlend;
	VALIDATE(run.StopAndSettle(4.0f));
	run.Print("stairs");
	printf("Walk stairs: %d stair steps, fastest climbing %.3f, descending %.3f m/s, lean climbing %.2f, descending %.2f deg, blend %.2f to %.2f (%.3f back on the flat), deepest sole %.4f mm, landings %d\n",
		r.stairSteps, climbSpeed, descentSpeed, climbLean, descentLean, minBlend, maxBlend, blendOnFlat, 1000.0f * r.worstSolePenetration, r.landings);
	VALIDATE(r.stairSteps >= 8);
	VALIDATE(maxBlend > 0.9f && minBlend < -0.9f && fabsf(blendOnFlat) < 0.05f);
	VALIDATE(climbOnStairs > 30 && descentOnStairs > 20);
	VALIDATE(climbSpeed > 0.3f && climbSpeed < 0.75f * ws.speed && descentSpeed > 0.3f && descentSpeed < 0.75f * ws.speed);
	VALIDATE(climbLean > 4.0f && descentLean < -1.5f);
	VALIDATE(r.worstSolePenetration < 0.002f);
	VALIDATE(run.worstToeBelow < 0.002f);
	VALIDATE(run.rigOutOfReach == 0 && r.outOfReachFrames == 0 && run.alternationBreaks == 0);
	VALIDATE(r.landings <= 2); // the first step down the flight, and perhaps the foot that follows it onto the same tread, land as a drop; the rest are a controlled descent

	printf("Walk stairs: passed\n");
}

// With the torso leaned, as running leans it, the free arms hang straight down from the leaned shoulders, rather than reaching back to below where the shoulders would be upright
void TestWalkLeanedArms()
{
	WalkRun run;
	run.rig->Spine().SetLeanSpine("spine_01");
	IK::WalkSettings ws = run.walker->GetSettings();
	ws.armSwingMetres = 0;
	ws.runArmSwingMetres = 0;
	run.walker->SetSettings(ws);
	run.Start();

	float worstPitchError = 0, worstLength = 0, lean = 0;
	for (int i = 0; i < 360; i++)
	{
		run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, 3.0f });
		run.Frame();
		if (i < 240) continue;

		const IK::WalkReport& r = run.walker->Report();
		Matrix4x4 model = run.walker->Model();
		Vec3 spineUp = Normalize(BonePosition(*run.pose, model, 11) - BonePosition(*run.pose, model, 10));
		float spinePitch = atan2f(Dot(spineUp, r.forward), spineUp.z) / DEGREES_TO_RADIANS_QUOTIENT();
		lean = WalkMax(lean, spinePitch);
		for (int arm = 0; arm < 2; arm++)
		{
			int32 shoulderBone = arm == 0 ? 14 : 17, handBone = arm == 0 ? 16 : 19;
			Vec3 d = BonePosition(*run.pose, model, handBone) - BonePosition(*run.pose, model, shoulderBone);
			float armPitch = atan2f(Dot(d, r.forward), -d.z) / DEGREES_TO_RADIANS_QUOTIENT(); // forward of straight down
			worstPitchError = WalkMax(worstPitchError, fabsf(armPitch)); // hanging straight down from the leaned shoulder
			worstLength = WalkMax(worstLength, fabsf(Length(d) - Length(Vec3{ 0, ws.armOutwardsMetres, ws.runArmHangFraction * 0.53f }))); // the arm is 0.53 m long
		}
	}
	printf("Walk leaned arms: spine leans %.2f deg, hands off the leaned hang by %.3f deg, hang length off by %.4f m\n", lean, worstPitchError, worstLength);
	VALIDATE(lean > 5.0f);
	VALIDATE(worstPitchError < 1.0f);
	VALIDATE(worstLength < 0.01f);
	VALIDATE(run.rigOutOfReach == 0);
	printf("Walk leaned arms: passed\n");
}

// The damped springs of secondary motion: an impulse swings the spine, head or a limb out, it overshoots and settles, it is clamped, and bad input throws
void TestSecondaryMotion()
{
	using namespace IK;
	WalkBiped biped;
	AutoFree<Skinning::ISkeletonPose> pose = Skinning::CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	InstantHands(*rig);
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 0, 0, 0 });
	const float dt = 1.0f / 60.0f;
	auto solve = [&]()
		{
			pose->ClearIKCorrections();
			rig->Solve(*pose, model, dt, DollSurroundings{ nullptr });
		};
	const RigReport& r = rig->LastReport();

	// Without the bones there is nothing to spring
	VALIDATE(Throws([&]() { rig->Springs().ApplySpineImpulse(Degrees{ 100 }, Degrees{ 0 }, Degrees{ 0 }); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplyHeadImpulse(Degrees{ 100 }, Degrees{ 0 }); }));
	rig->Spine().SetLeanSpine("spine_01");
	rig->LookAt().SetLookAtBones("neck_01 neck_02 head", "");

	SpringSettings ss = rig->Springs().GetSpringSettings();
	VALIDATE(ss.stiffness == 120.0f && ss.damping == 12.0f && ss.maxAngle.degrees == 25.0f && ss.maxOffset == 0.15f);
	VALIDATE(Throws([&]() { SpringSettings bad = ss; bad.stiffness = 0; rig->Springs().SetSpringSettings(bad); }));
	VALIDATE(Throws([&]() { SpringSettings bad = ss; bad.maxAngle = Degrees{ 95 }; rig->Springs().SetSpringSettings(bad); }));
	VALIDATE(Throws([&]() { SpringSettings bad = ss; bad.damping = std::numeric_limits<float>::quiet_NaN(); rig->Springs().SetSpringSettings(bad); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplySpineImpulse(Degrees{ std::numeric_limits<float>::quiet_NaN() }, Degrees{ 0 }, Degrees{ 0 }); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplySpineImpulse(Degrees{ 20000 }, Degrees{ 0 }, Degrees{ 0 }); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplyHeadImpulse(Degrees{ 0 }, Degrees{ std::numeric_limits<float>::infinity() }); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplyLimbImpulse("upperarm_l lowerarm_l hand_l", Vec3{ 0, std::numeric_limits<float>::quiet_NaN(), 0 }); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplyLimbImpulse("upperarm_l hand_l lowerarm_l", Vec3{ 0, 1, 0 }); }));
	VALIDATE(Throws([&]() { rig->Springs().ApplyLimbImpulse("upperarm_l lowerarm_l hand_x", Vec3{ 0, 1, 0 }); }));

	// At rest the springs do nothing
	solve();
	Vec3 neckAtRest = BonePosition(*pose, model, 11);
	VALIDATE(r.springSpinePitch.degrees == 0 && r.springHeadYaw.degrees == 0 && r.springLimbOffset == 0);

	// The spine: 100 degrees a second forward swings it out, it overshoots back, and it settles within 2 seconds
	rig->Springs().ApplySpineImpulse(Degrees{ 100 }, Degrees{ 0 }, Degrees{ 0 });
	float peak = 0, overshoot = 0, neckMoved = 0;
	for (int i = 0; i < 120; i++)
	{
		solve();
		peak = WalkMax(peak, r.springSpinePitch.degrees);
		overshoot = WalkMin(overshoot, r.springSpinePitch.degrees);
		neckMoved = WalkMax(neckMoved, Length(BonePosition(*pose, model, 11) - neckAtRest));
	}
	float settled = fabsf(r.springSpinePitch.degrees);
	printf("Springs: spine peak %.3f deg, overshoot %.3f deg, settled to %.5f deg, the neck moved %.4f m\n", peak, overshoot, settled, neckMoved);
	VALIDATE(peak > 3.0f && peak < 25.0f);
	VALIDATE(overshoot < -0.05f);
	VALIDATE(settled < 0.01f);
	VALIDATE(neckMoved > 0.2f * sinf(3.0f * DEGREES_TO_RADIANS_QUOTIENT()));
	VALIDATE(Length(BonePosition(*pose, model, 11) - neckAtRest) < 1.0e-3f);

	// A huge impulse is clamped to maxAngle
	rig->Springs().ApplySpineImpulse(Degrees{ 0 }, Degrees{ 9000 }, Degrees{ 0 });
	float worstRoll = 0;
	for (int i = 0; i < 60; i++) { solve(); worstRoll = WalkMax(worstRoll, fabsf(r.springSpineRoll.degrees)); }
	VALIDATE(worstRoll <= 25.0f + 1.0e-3f && worstRoll > 20.0f);

	// The head nods and settles
	rig->Springs().ApplyHeadImpulse(Degrees{ 0 }, Degrees{ 150 });
	float headPeak = 0;
	for (int i = 0; i < 150; i++) { solve(); headPeak = WalkMax(headPeak, r.springHeadYaw.degrees); }
	VALIDATE(headPeak > 4.0f && fabsf(r.springHeadYaw.degrees) < 0.01f);

	// A limb: the hand is thrown sideways and swings back
	Vec3 handAtRest = BonePosition(*pose, model, 16);
	rig->Springs().ApplyLimbImpulse("upperarm_l lowerarm_l hand_l", Vec3{ 0, 1.0f, 0 });
	float handPeak = 0, offsetPeak = 0;
	for (int i = 0; i < 150; i++)
	{
		solve();
		handPeak = WalkMax(handPeak, Length(BonePosition(*pose, model, 16) - handAtRest));
		offsetPeak = WalkMax(offsetPeak, r.springLimbOffset);
	}
	printf("Springs: head peak %.3f deg, hand moved up to %.4f m (spring %.4f m), back to %.5f m\n", headPeak, handPeak, offsetPeak, Length(BonePosition(*pose, model, 16) - handAtRest));
	VALIDATE(offsetPeak > 0.03f && offsetPeak <= 0.15f + 1.0e-4f);
	VALIDATE(handPeak > 0.02f);
	VALIDATE(Length(BonePosition(*pose, model, 16) - handAtRest) < 1.0e-3f);

	// Four limbs have springs at once, and a fifth has no room
	rig->Springs().ApplyLimbImpulse("upperarm_l lowerarm_l hand_l", Vec3{ 0, 1, 0 });
	rig->Springs().ApplyLimbImpulse("upperarm_r lowerarm_r hand_r", Vec3{ 0, 1, 0 });
	rig->Springs().ApplyLimbImpulse("thigh_l calf_l foot_l", Vec3{ 0, 1, 0 });
	rig->Springs().ApplyLimbImpulse("thigh_r calf_r foot_r", Vec3{ 0, 1, 0 });
	rig->Springs().ApplyLimbImpulse("upperarm_l lowerarm_l hand_l", Vec3{ 0, 0.5f, 0 }); // again, into its own slot
	VALIDATE(Throws([&]() { rig->Springs().ApplyLimbImpulse("spine_01 neck_01 neck_02", Vec3{ 0, 1, 0 }); }));
	for (int i = 0; i < 180; i++) solve();
	rig->Springs().ApplyLimbImpulse("spine_01 neck_01 neck_02", Vec3{ 0, 1, 0 }); // the slots freed once settled

	printf("Secondary motion springs: passed\n");
}

// Breathing: off by default, a smooth cycle of the chest and shoulders at the set rate when on, faster and deeper when exerted
void TestBreathing()
{
	using namespace IK;
	WalkBiped biped;
	AutoFree<Skinning::ISkeletonPose> pose = Skinning::CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 0, 0, 0 });
	const float dt = 1.0f / 60.0f;
	auto solve = [&]()
		{
			pose->ClearIKCorrections();
			rig->Solve(*pose, model, dt, DollSurroundings{ nullptr });
		};
	const RigReport& r = rig->LastReport();

	BreathingSettings bs = rig->Breathing().GetBreathingSettings();
	VALIDATE(!bs.enabled && bs.rateHz == 0.25f && bs.chestPitch.degrees == 1.5f);
	VALIDATE(Throws([&]() { rig->Breathing().SetBreathingBones("spine_x", ""); }));
	VALIDATE(Throws([&]() { rig->Breathing().SetBreathingBones("neck_01 spine_01", ""); })); // not root first
	VALIDATE(Throws([&]() { BreathingSettings bad = bs; bad.rateHz = 0; rig->Breathing().SetBreathingSettings(bad); }));
	VALIDATE(Throws([&]() { BreathingSettings bad = bs; bad.chestPitch = Degrees{ 20 }; rig->Breathing().SetBreathingSettings(bad); }));
	VALIDATE(Throws([&]() { BreathingSettings bad = bs; bad.exertion = std::numeric_limits<float>::quiet_NaN(); rig->Breathing().SetBreathingSettings(bad); }));
	rig->Breathing().SetBreathingBones("spine_01", "upperarm_l upperarm_r");

	// Off: nothing moves
	for (int i = 0; i < 60; i++) solve();
	VALIDATE(r.breathPitch.degrees == 0 && r.breathLift == 0 && !pose->HasIKCorrections());
	Vec3 shoulderAtRest = BonePosition(*pose, model, 14);

	// On, at rest: the top of the breath comes at 2 s, at a quarter of a breath a second, and the pitch changes smoothly
	bs.enabled = true;
	rig->Breathing().SetBreathingSettings(bs);
	float maxPitch = 0, maxStep = 0, last = 0, maxLift = 0;
	for (int i = 0; i < 120; i++)
	{
		solve();
		maxPitch = WalkMax(maxPitch, r.breathPitch.degrees);
		maxLift = WalkMax(maxLift, BonePosition(*pose, model, 14).z - shoulderAtRest.z);
		maxStep = WalkMax(maxStep, fabsf(r.breathPitch.degrees - last));
		last = r.breathPitch.degrees;
	}
	printf("Breathing: at rest pitch %.4f deg at phase %.4f, shoulders up %.5f m, largest change a frame %.5f deg\n", r.breathPitch.degrees, r.breathPhase, maxLift, maxStep);
	VALIDATE(NearlyEqual(r.breathPhase, 0.5f, 1.0e-3f));
	VALIDATE(NearlyEqual(maxPitch, 1.5f, 1.0e-3f) && NearlyEqual(r.breathPitch.degrees, 1.5f, 1.0e-3f));
	VALIDATE(NearlyEqual(maxLift, 0.006f, 1.0e-4f));
	VALIDATE(maxStep < 0.05f);

	// Exerted: deeper and faster
	rig->Breathing().SetExertion(1.0f);
	float exertedPitch = 0;
	float phaseBefore = r.breathPhase;
	for (int i = 0; i < 60; i++) { solve(); exertedPitch = WalkMax(exertedPitch, r.breathPitch.degrees); }
	float advanced = r.breathPhase - phaseBefore;
	if (advanced < 0) advanced += 1.0f;
	printf("Breathing: exerted pitch up to %.4f deg, phase advanced %.4f in 1 s\n", exertedPitch, advanced);
	VALIDATE(exertedPitch > 2.0f * 1.5f - 0.05f);
	VALIDATE(NearlyEqual(advanced, 0.25f * 2.2f, 1.0e-3f));

	// Off again: the phase resets and nothing moves
	rig->Breathing().SetExertion(0);
	bs.enabled = false;
	rig->Breathing().SetBreathingSettings(bs);
	solve();
	VALIDATE(r.breathPitch.degrees == 0 && !pose->HasIKCorrections());

	printf("Breathing: passed\n");
}

// ---- Hand contacts, posture and two dolls ----

Vec3 MatrixColumn(const Matrix4x4& m, int j)
{
	const float* r0 = &m.row0.x;
	const float* r1 = &m.row1.x;
	const float* r2 = &m.row2.x;
	return Vec3{ r0[j], r1[j], r2[j] };
}

// Wall brace, ledge grab and door handle on the left arm of the walk biped, solved in the world of a turned and moved model: the palm point lands on the contact with zero penetration, the palm turns to the surface,
// the hand glides in and out at the contact's rate, a contact out of reach stops short of the surface, and bad contacts throw
void TestHandContacts()
{
	using namespace IK;
	using namespace Skinning;

	WalkBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	HandSettings hs = rig->Limbs().GetHandSettings();
	hs.maxWristSwing = 110.0f; // the biped's hand hangs straight down the forearm at the bind pose, so a flat palm on a wall in front needs a wrist bent further than the default 70
	hs.maxForearmTwist = 120.0f;
	rig->Limbs().SetHandSettings(hs);

	const int32 SHOULDER_L = 14, HAND_L = 16;
	cstr arm = "upperarm_l lowerarm_l hand_l";
	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 1, 2, 0.1f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 30 });
	auto toWorld = [&](Vec3 p) { return Apply(model, p); };
	auto dirToWorld = [&](Vec3 d) { return Rotate3(model, d); };
	auto solve = [&]() -> const RigReport&
		{
			pose->ClearIKCorrections();
			rig->Solve(*pose, model, dt, DollSurroundings{});
			return rig->LastReport();
		};

	Matrix4x4 handFrame = rig->Limbs().LimbEndFrame(arm);
	Vec3 fingersLocal = MatrixColumn(handFrame, 0), palmLocal = MatrixColumn(handFrame, 1);
	auto handWorld = [&]() { return model * pose->GetBoneWorld(HAND_L); };
	Vec3 animatedHand = BonePosition(*pose, model, HAND_L);
	Vec3 shoulder = BonePosition(*pose, model, SHOULDER_L);
	float armLength = 0.28f + 0.25f;

	// Errors: unknown chains, values not finite or out of range, a zero normal, an up along the normal, an unknown kind
	HandContactTarget wall;
	wall.kind = EHandContactKind::WallBrace;
	wall.worldPoint = toWorld(Vec3{ 0.25f, 0.35f, 1.5f });
	wall.worldNormal = dirToWorld(Vec3{ 0, -1, 0 });
	wall.worldUp = dirToWorld(Vec3{ 0, 0, 1 });
	wall.blendRate = 6.0f;
	wall.palmOffset = 0.02f;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	VALIDATE(Throws([&]() { rig->Contacts().SetHandContact("upperarm_l lowerarm_l nohand", wall); }));
	VALIDATE(Throws([&]() { rig->Contacts().SetHandContact("upperarm_l hand_l", wall); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.worldPoint.x = nan; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.worldNormal = Vec3{ 0, 0, 0 }; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.worldUp = t.worldNormal * 2.0f; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.weight = nan; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.blendRate = -1; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.maxReachFraction = 0.05f; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.palmOffset = 0.6f; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(Throws([&]() { HandContactTarget t = wall; t.kind = (EHandContactKind)99; rig->Contacts().SetHandContact(arm, t); }));
	VALIDATE(!rig->Contacts().HasHandContact(arm) && !rig->IsActive());

	// The wall brace eases in: no frame jumps, the palm point never goes behind the wall plane, and after two seconds it is on the wall, palm flat to it
	rig->Contacts().SetHandContact(arm, wall);
	VALIDATE(rig->Contacts().HasHandContact(arm));
	Vec3 n = wall.worldNormal;
	Vec3 surface = wall.worldPoint;
	Vec3 last = animatedHand;
	float worstStep = 0, worstPenetration = 0, previousWeight = 0;
	bool isMonotonic = true;
	for (int i = 0; i < 120; i++)
	{
		const RigReport& r = solve();
		Vec3 hand = BonePosition(*pose, model, HAND_L);
		worstStep = WalkMax(worstStep, Length(hand - last));
		last = hand;
		worstPenetration = WalkMax(worstPenetration, -(Dot(hand - surface, n) - (i == 119 ? wall.palmOffset : 0.0f)));
		if (r.contactWeight < previousWeight) isMonotonic = false;
		previousWeight = r.contactWeight;
	}
	const RigReport& braced = rig->LastReport();
	Vec3 hand = BonePosition(*pose, model, HAND_L);
	float gap = Length(hand - (surface + n * wall.palmOffset));
	Vec3 palm = Rotate3(handWorld(), palmLocal);
	Vec3 fingers = Rotate3(handWorld(), fingersLocal);
	float palmError = AngleBetweenDegrees(palm, n * -1.0f);
	float fingerError = AngleBetweenDegrees(fingers, wall.worldUp);
	printf("Hand contact wall brace: step %.4f m/frame, penetration %.5f m, gap %.5f m, palm %.3f deg off the wall normal, fingers %.3f deg off up, weight %.4f, reached %d of %d, %d clamped\n",
		worstStep, worstPenetration, gap, palmError, fingerError, braced.contactWeight, braced.contactsReached, braced.contactsActive, braced.endsClamped);
	VALIDATE(isMonotonic && worstStep < 0.07f && worstPenetration < 1.0e-4f); // the start is 0.67 m from the wall point, at a blend rate of 6
	VALIDATE(gap < 1.0e-3f && braced.contactsActive == 1 && braced.contactsReached == 1 && braced.contactGap < 1.0e-3f && braced.contactWeight == 1.0f);
	VALIDATE(palmError < 1.0f && fingerError < 1.0f && braced.limbsOutOfReach == 0);

	// Cleared, it eases off at its own rate and the arm is as animated, the slot freed
	rig->Contacts().ClearHandContact(arm);
	worstStep = 0;
	last = hand;
	for (int i = 0; i < 180; i++)
	{
		solve();
		Vec3 h = BonePosition(*pose, model, HAND_L);
		worstStep = WalkMax(worstStep, Length(h - last));
		last = h;
	}
	float home = Length(BonePosition(*pose, model, HAND_L) - animatedHand);
	printf("Hand contact released: step %.4f m/frame, %.6f m from the animation\n", worstStep, home);
	VALIDATE(worstStep < 0.07f && home < 1.0e-4f && !rig->Contacts().HasHandContact(arm) && rig->LastReport().contactsActive == 0);

	// Out of reach: a wall 0.9 m ahead. The hand stops at maxReachFraction of the arm from the shoulder, short of the wall
	HandContactTarget far = wall;
	far.worldPoint = toWorld(Vec3{ 0.25f, 0.9f, 1.5f });
	far.blendRate = 0;
	rig->Contacts().SetHandContact(arm, far);
	const RigReport& short1 = solve();
	Vec3 farHand = BonePosition(*pose, model, HAND_L);
	float fromShoulder = Length(farHand - BonePosition(*pose, model, SHOULDER_L));
	printf("Hand contact out of reach: hand %.4f m from the shoulder (limit %.4f), gap %.4f m, reached %d\n", fromShoulder, far.maxReachFraction * armLength, short1.contactGap, short1.contactsReached);
	VALIDATE(short1.contactsReached == 0 && short1.contactsActive == 1 && short1.contactGap > 0.3f && short1.limbsOutOfReach == 0);
	VALIDATE(fromShoulder < far.maxReachFraction * armLength + 1.0e-3f && Dot(farHand - far.worldPoint, far.worldNormal) > 0.3f);
	UNUSED(shoulder);

	// The spine follows through towards it with SetReachSpine and SetLimbReachBones, as for any far target
	rig->Reach().SetReachSpine("spine_01");
	rig->Reach().SetLimbReachBones(arm, "");
	for (int i = 0; i < 60; i++) solve();
	VALIDATE(rig->LastReport().limbsAssisted == 1 && rig->LastReport().spineTurn.degrees > 1.0f);
	rig->Reach().ClearLimbReachBones(arm);
	for (int i = 0; i < 120; i++) solve();

	// A ledge at 1.25 m, its face 0.3 m ahead: the palm lies on its top, palm down, fingers over the edge
	HandContactTarget ledge = wall;
	ledge.kind = EHandContactKind::LedgeGrab;
	ledge.worldPoint = toWorld(Vec3{ 0.2f, 0.3f, 1.25f });
	ledge.blendRate = 0;
	rig->Contacts().SetHandContact(arm, ledge);
	const RigReport& grabbed = solve();
	Vec3 ledgeHand = BonePosition(*pose, model, HAND_L);
	float ledgeGap = Length(ledgeHand - (ledge.worldPoint + ledge.worldUp * ledge.palmOffset));
	float ledgePalm = AngleBetweenDegrees(Rotate3(handWorld(), palmLocal), ledge.worldUp * -1.0f);
	float ledgeFingers = AngleBetweenDegrees(Rotate3(handWorld(), fingersLocal), ledge.worldNormal * -1.0f);
	printf("Hand contact ledge: gap %.5f m, palm %.3f deg off down, fingers %.3f deg off over the edge, reached %d\n", ledgeGap, ledgePalm, ledgeFingers, grabbed.contactsReached);
	VALIDATE(ledgeGap < 1.0e-3f && grabbed.contactsReached == 1 && ledgePalm < 1.0f && ledgeFingers < 1.0f);

	// A level door handle across the doll's front: palm to the door, knuckles along the handle, fingers down across it
	HandContactTarget door = wall;
	door.kind = EHandContactKind::DoorHandle;
	door.worldPoint = toWorld(Vec3{ 0.3f, 0.3f, 1.2f });
	door.worldUp = dirToWorld(Vec3{ 1, 0, 0 });
	door.blendRate = 0;
	door.palmOffset = 0.03f;
	rig->Contacts().SetHandContact(arm, door);
	const RigReport& held = solve();
	Vec3 doorHand = BonePosition(*pose, model, HAND_L);
	float doorGap = Length(doorHand - (door.worldPoint + door.worldNormal * door.palmOffset));
	float doorPalm = AngleBetweenDegrees(Rotate3(handWorld(), palmLocal), door.worldNormal * -1.0f);
	float doorFingers = AngleBetweenDegrees(Rotate3(handWorld(), fingersLocal), Vec3{ 0, 0, -1 });
	printf("Hand contact door handle: gap %.5f m, palm %.3f deg off the door, fingers %.3f deg off down, reached %d\n", doorGap, doorPalm, doorFingers, held.contactsReached);
	VALIDATE(doorGap < 1.0e-3f && held.contactsReached == 1 && doorPalm < 1.0f && doorFingers < 1.0f);

	// A limb target replaces the contact; kind None clears it
	rig->Limbs().SetLimbTarget(arm, toWorld(Vec3{ 0.3f, 0.2f, 1.0f }), toWorld(Vec3{ 1, 0, 1 }), 1.0f);
	VALIDATE(!rig->Contacts().HasHandContact(arm));
	rig->Contacts().SetHandContact(arm, door);
	VALIDATE(rig->Contacts().HasHandContact(arm));
	HandContactTarget none = door;
	none.kind = EHandContactKind::None;
	rig->Contacts().SetHandContact(arm, none);
	for (int i = 0; i < 2; i++) solve();
	VALIDATE(!rig->Contacts().HasHandContact(arm));

	printf("IK hand contacts: passed\n");
}

// IDollReach on the walk biped, in the world of a turned and moved model: a press puts the fingertip on a button and comes into Contact, a grip holds a lever's handle as it swings while Acting,
// release eases the hand back to the animation with the end offset put back, a target out of reach gives up without Contact, Auto chooses the free hand, and bad input throws
void TestDollReach()
{
	using namespace IK;
	using namespace Skinning;

	WalkBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	HandSettings hs = rig->Limbs().GetHandSettings();
	hs.maxWristSwing = 110.0f; // as for TestHandContacts: the biped's hand hangs straight down the forearm
	hs.maxForearmTwist = 120.0f;
	rig->Limbs().SetHandSettings(hs);

	const int32 HAND_L = 16, HAND_R = 19;
	cstr left = "upperarm_l lowerarm_l hand_l";
	cstr right = "upperarm_r lowerarm_r hand_r";
	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ 1, 2, 0.1f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 30 });
	auto toWorld = [&](Vec3 p) { return Apply(model, p); };
	auto dirToWorld = [&](Vec3 d) { return Rotate3(model, d); };

	AutoFree<IDollReach> reach = CreateDollReach(*rig);
	const ReachStatus& s = reach->Status();
	const float nan = std::numeric_limits<float>::quiet_NaN();

	auto frame = [&]()
		{
			reach->Advance(dt, *pose, model);
			pose->ClearIKCorrections();
			rig->Solve(*pose, model, dt, DollSurroundings{});
		};

	// Errors
	VALIDATE(Throws([&]() { reach->SetArms("upperarm_l lowerarm_l nohand", right); }));
	VALIDATE(Throws([&]() { reach->SetArms(left, "upperarm_r hand_r"); }));
	VALIDATE(Throws([&]() { reach->SetFingertip(EReachHand::Auto, Vec3{ 0, 0, 0 }); }));
	VALIDATE(Throws([&]() { reach->SetFingertip(EReachHand::Left, Vec3{ 0, 0, 2 }); }));
	VALIDATE(Throws([&]() { reach->SetPalm(EReachHand::Right, Vec3{ nan, 0, 0 }); }));
	VALIDATE(Throws([&]() { DollReachSettings bad = reach->Settings(); bad.contactMetres = 0; reach->SetSettings(bad); }));
	VALIDATE(Throws([&]() { DollReachSettings bad = reach->Settings(); bad.maxReachFraction = 1.5f; reach->SetSettings(bad); }));
	VALIDATE(Throws([&]() { DollReachSettings bad = reach->Settings(); bad.blendRate = nan; reach->SetSettings(bad); }));
	reach->SetArms(left, right);
	VALIDATE(strcmp(reach->ArmChain(EReachHand::Left), left) == 0 && strcmp(reach->ArmChain(EReachHand::Right), right) == 0);

	const Vec3 tipLocal{ 0, 0, -0.08f }, palmLocal{ 0, 0, -0.05f }, heldOffset{ 0, 0, -0.03f };
	reach->SetFingertip(EReachHand::Left, tipLocal);
	reach->SetFingertip(EReachHand::Right, tipLocal);
	reach->SetPalm(EReachHand::Left, palmLocal);
	rig->Limbs().SetLimbEndOffset(left, heldOffset); // the host's own end offset, which the reach has to put back

	ReachTarget button;
	button.kind = EReachKind::Press;
	button.worldPoint = toWorld(Vec3{ 0.25f, 0.35f, 1.45f });
	button.worldNormal = dirToWorld(Vec3{ 0, -1, 0 });
	button.worldAxis = dirToWorld(Vec3{ 0, 0, 1 });
	VALIDATE(Throws([&]() { ReachTarget t = button; t.worldNormal = Vec3{ 0, 0, 0 }; (void)reach->Start(*pose, model, t, EReachHand::Auto); }));
	VALIDATE(Throws([&]() { ReachTarget t = button; t.worldAxis = t.worldNormal; (void)reach->Start(*pose, model, t, EReachHand::Auto); }));
	VALIDATE(Throws([&]() { ReachTarget t = button; t.worldPoint.z = nan; (void)reach->Start(*pose, model, t, EReachHand::Auto); }));
	VALIDATE(Throws([&]() { (void)reach->Start(*pose, model, button, EReachHand::None); }));
	VALIDATE(s.state == EReachState::Idle && s.hand == EReachHand::None && !reach->Act());

	pose->ClearIKCorrections();
	rig->Solve(*pose, model, dt, DollSurroundings{});
	Vec3 animatedLeft = BonePosition(*pose, model, HAND_L);

	// Choosing: the left of the chest goes to the left hand, to the right when the left is busy and the right can reach, to the busy left when only it can, and far off to none
	Vec3 nearLeft = toWorld(Vec3{ 0.3f, 0.3f, 1.4f });
	Vec3 farLeft = toWorld(Vec3{ 0.55f, 0.3f, 1.45f });
	Vec3 beyond = toWorld(Vec3{ 0, 1.3f, 1.4f });
	VALIDATE(reach->ChooseHand(*pose, model, nearLeft, EReachHand::Auto) == EReachHand::Left);
	reach->SetHandBusy(EReachHand::Left, true);
	VALIDATE(reach->IsHandBusy(EReachHand::Left) && !reach->IsHandBusy(EReachHand::Right));
	VALIDATE(reach->ChooseHand(*pose, model, nearLeft, EReachHand::Auto) == EReachHand::Right);
	VALIDATE(reach->ChooseHand(*pose, model, farLeft, EReachHand::Auto) == EReachHand::Left);
	VALIDATE(reach->ChooseHand(*pose, model, farLeft, EReachHand::Right) == EReachHand::None);
	VALIDATE(reach->ChooseHand(*pose, model, beyond, EReachHand::Auto) == EReachHand::None);
	reach->SetHandBusy(EReachHand::Left, false);

	// Out of reach at Start: nothing starts
	ReachTarget far = button;
	far.worldPoint = beyond;
	VALIDATE(reach->Start(*pose, model, far, EReachHand::Auto) == EReachHand::None && s.isOutOfReach && s.state == EReachState::Idle && !rig->Contacts().HasHandContact(left));

	// A press: the fingertip goes onto the button and the reach comes into Contact, once, with no frame jumps
	VALIDATE(reach->Start(*pose, model, button, EReachHand::Auto) == EReachHand::Left && s.state == EReachState::Reaching && !s.isOutOfReach);
	VALIDATE(Length(rig->Limbs().GetLimbEndOffset(left) - tipLocal) < 1.0e-6f);
	int32 contactFrame = -1;
	float worstStep = 0;
	Vec3 last = animatedLeft;
	for (int i = 0; i < 120 && contactFrame < 0; i++)
	{
		frame();
		Vec3 h = BonePosition(*pose, model, HAND_L);
		worstStep = WalkMax(worstStep, Length(h - last));
		last = h;
		if (s.state == EReachState::Contact) contactFrame = i;
	}
	Vec3 tip = Apply(model * pose->GetBoneWorld(HAND_L), tipLocal);
	Vec3 pressGoal = button.worldPoint + button.worldNormal * reach->Settings().pressOffset;
	float tipGap = Length(tip - pressGoal);
	printf("Reach press: contact after %d frames, fingertip %.4f m from the button, step %.4f m/frame, weight %.3f\n", contactFrame, tipGap, worstStep, s.weight);
	VALIDATE(contactFrame > 0 && tipGap <= reach->Settings().contactMetres + 1.0e-4f && s.contacts == 1 && s.hand == EReachHand::Left && s.kind == EReachKind::Press);
	VALIDATE(worstStep < 0.09f); // the hand starts 0.6 m from the button at a blend rate of 8, so the first frame eases it 13% of the way
	for (int i = 0; i < 10; i++) frame();
	VALIDATE(s.state == EReachState::Contact && s.contacts == 1);

	// Released: the hand eases back to the animation, the reach is Idle and the host's end offset is back
	reach->Release();
	VALIDATE(s.state == EReachState::Releasing);
	int32 idleFrame = -1;
	for (int i = 0; i < 240 && idleFrame < 0; i++)
	{
		frame();
		if (s.state == EReachState::Idle) idleFrame = i;
	}
	for (int i = 0; i < 2; i++) frame();
	float home = Length(BonePosition(*pose, model, HAND_L) - animatedLeft);
	printf("Reach released: idle after %d frames, hand %.6f m from the animation\n", idleFrame, home);
	VALIDATE(idleFrame > 0 && home < 1.0e-3f && !rig->Contacts().HasHandContact(left) && Length(rig->Limbs().GetLimbEndOffset(left) - heldOffset) < 1.0e-6f);

	// A grip on a lever's handle, swung down its arc while Acting: the palm point follows it
	ReachTarget handle;
	handle.kind = EReachKind::Grip;
	Vec3 pivot{ 0.25f, 0.45f, 1.2f };
	auto handleAt = [&](float degrees)
		{
			float r = degrees * 3.14159265f / 180.0f;
			ReachTarget t = handle;
			Vec3 arm{ 0, -0.15f * cosf(r), 0.15f * sinf(r) };  // from the pivot, towards the doll, tipped up
			t.worldPoint = toWorld(pivot + arm);
			t.worldNormal = dirToWorld(Vec3{ 0, -cosf(r), sinf(r) });
			t.worldAxis = dirToWorld(Vec3{ 1, 0, 0 });
			return t;
		};
	VALIDATE(reach->Start(*pose, model, handleAt(30.0f), EReachHand::Left) == EReachHand::Left);
	for (int i = 0; i < 120 && s.state == EReachState::Reaching; i++) frame();
	VALIDATE(s.state == EReachState::Contact && s.contacts == 2 && s.kind == EReachKind::Grip);
	VALIDATE(Length(rig->Limbs().GetLimbEndOffset(left) - palmLocal) < 1.0e-6f);
	VALIDATE(reach->Act() && s.state == EReachState::Acting && !reach->Act());
	float worstFollow = 0;
	for (int i = 0; i <= 60; i++)
	{
		ReachTarget t = handleAt(30.0f - i);
		reach->MoveTarget(t);
		frame();
		Vec3 palm = Apply(model * pose->GetBoneWorld(HAND_L), palmLocal);
		worstFollow = WalkMax(worstFollow, Length(palm - (t.worldPoint + t.worldNormal * reach->Settings().gripOffset)));
	}
	printf("Reach grip: the palm followed the handle down 60 degrees to within %.4f m\n", worstFollow);
	VALIDATE(s.state == EReachState::Acting && worstFollow < 0.01f);
	VALIDATE(Throws([&]() { ReachTarget t = handleAt(0); t.kind = EReachKind::Press; reach->MoveTarget(t); }));
	reach->Release();
	for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) frame();
	VALIDATE(s.state == EReachState::Idle && Length(rig->Limbs().GetLimbEndOffset(left) - heldOffset) < 1.0e-6f);

	// Out of reach in the solve: with a generous extraReachMetres Start takes it, the hand stops short, and the reach gives up with no Contact
	DollReachSettings generous = reach->Settings();
	generous.extraReachMetres = 0.6f;
	reach->SetSettings(generous);
	ReachTarget wide = button;
	wide.worldPoint = toWorld(Vec3{ 0.25f, 0.85f, 1.45f });
	VALIDATE(reach->Start(*pose, model, wide, EReachHand::Left) == EReachHand::Left);
	int32 gaveUp = -1;
	for (int i = 0; i < 240 && gaveUp < 0; i++)
	{
		frame();
		if (s.state == EReachState::Releasing) gaveUp = i;
	}
	printf("Reach out of reach: gave up after %d frames, gap %.3f m\n", gaveUp, s.gap);
	VALIDATE(gaveUp > 0 && s.isOutOfReach && s.contacts == 2);
	for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) frame();
	VALIDATE(s.state == EReachState::Idle && Length(rig->Limbs().GetLimbEndOffset(left) - heldOffset) < 1.0e-6f);
	reach->SetSettings(DollReachSettings{});

	// Changing hands: a reach with the right hand while the left reaches eases the left off and puts its offset back
	VALIDATE(reach->Start(*pose, model, button, EReachHand::Left) == EReachHand::Left);
	for (int i = 0; i < 10; i++) frame();
	ReachTarget rightButton = button;
	rightButton.worldPoint = toWorld(Vec3{ -0.25f, 0.35f, 1.45f });
	VALIDATE(reach->Start(*pose, model, rightButton, EReachHand::Auto) == EReachHand::Right && s.hand == EReachHand::Right);
	VALIDATE(Throws([&]() { reach->SetArms(left, right); })); // under way
	for (int i = 0; i < 120 && s.state == EReachState::Reaching; i++) frame();
	for (int i = 0; i < 120 && rig->Contacts().HasHandContact(left); i++) frame();
	frame();
	Vec3 rightTip = Apply(model * pose->GetBoneWorld(HAND_R), tipLocal);
	VALIDATE(s.state == EReachState::Contact && s.contacts == 3 && Length(rightTip - (rightButton.worldPoint + rightButton.worldNormal * reach->Settings().pressOffset)) <= 0.0101f);
	VALIDATE(!rig->Contacts().HasHandContact(left) && Length(rig->Limbs().GetLimbEndOffset(left) - heldOffset) < 1.0e-6f);
	reach->Release();
	for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) frame();
	VALIDATE(s.state == EReachState::Idle && !rig->Contacts().HasHandContact(right) && Length(rig->Limbs().GetLimbEndOffset(right)) == 0);

	// A stretch: with stretchMetres a target beyond the arm is reached for as far as the arm goes, and the reach comes into Contact with the arm at full stretch, isStretched set and the hand short of the target,
	// where without it the reach gives up. A target beyond the stretch is still out of reach at Start, and the range is checked
	VALIDATE(!s.isStretched);
	VALIDATE(Throws([&]() { DollReachSettings bad = reach->Settings(); bad.stretchMetres = -0.1f; reach->SetSettings(bad); }));
	VALIDATE(Throws([&]() { DollReachSettings bad = reach->Settings(); bad.stretchMetres = 6.0f; reach->SetSettings(bad); }));
	DollReachSettings stretchy = reach->Settings();
	stretchy.stretchMetres = 0.55f;
	reach->SetSettings(stretchy);
	VALIDATE(reach->ChooseHand(*pose, model, wide.worldPoint, EReachHand::Left) == EReachHand::Left);
	VALIDATE(reach->ChooseHand(*pose, model, beyond, EReachHand::Auto) == EReachHand::None); // 1.3 m ahead is beyond the stretch too
	VALIDATE(reach->Start(*pose, model, wide, EReachHand::Left) == EReachHand::Left && !s.isStretched);
	int32 stretchFrame = -1;
	for (int i = 0; i < 240 && stretchFrame < 0; i++)
	{
		frame();
		if (s.state == EReachState::Contact) stretchFrame = i;
		VALIDATE(s.state != EReachState::Releasing);
	}
	Vec3 stretchedTip = Apply(model * pose->GetBoneWorld(HAND_L), tipLocal);
	float shortOfTarget = Length(stretchedTip - wide.worldPoint);
	printf("Reach stretch: Contact after %d frames, the fingertip %.3f m short of a point %.3f m out\n", stretchFrame, shortOfTarget, Length(wide.worldPoint - toWorld(Vec3{ 0.25f, 0.35f, 1.45f })));
	VALIDATE(stretchFrame > 0 && s.state == EReachState::Contact && s.isStretched && !s.isOutOfReach && s.contacts == 4);
	VALIDATE(shortOfTarget > 0.05f && shortOfTarget < 0.6f); // out along the line to the point, not at it
	VALIDATE(reach->Act() && s.state == EReachState::Acting);
	reach->Release();
	for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) frame();
	VALIDATE(s.state == EReachState::Idle && Length(rig->Limbs().GetLimbEndOffset(left) - heldOffset) < 1.0e-6f);
	// A stretch seen from an eye (SetSight): the hand goes to the furthest point on the line from the eye to the target that the arm reaches, unclamped, so from the eye the fingertip lies over the target,
	// not low and to the side of it as along the shoulder's line. The fingertip moves smoothly: no frame goes back on the one before (no two position jitter), through the approach, Contact, a hold and the release
	VALIDATE(Throws([&]() { reach->SetSight(Vec3{ nan, 0, 0 }); }));
	const Vec3 eye = toWorld(Vec3{ 0, 0.05f, 1.65f });
	reach->SetSight(eye);
	VALIDATE(reach->Start(*pose, model, wide, EReachHand::Left) == EReachHand::Left);
	int32 sightFrame = -1, reversals = 0;
	Vec3 lastTip = Apply(model * pose->GetBoneWorld(HAND_L), tipLocal), lastStep{ 0, 0, 0 };
	auto trackTip = [&]()
		{
			Vec3 tip = Apply(model * pose->GetBoneWorld(HAND_L), tipLocal);
			Vec3 step = tip - lastTip;
			// Steps of 2 mm or more: the two places of a ghosting hand are centimetres apart, while the last millimetre as a contact eases out settles either way
			if (Length(step) > 0.002f && Length(lastStep) > 0.002f && Dot(step, lastStep) < 0) reversals++;
			if (Length(step) > 0.002f) lastStep = step;
			lastTip = tip;
			return tip;
		};
	for (int i = 0; i < 240 && sightFrame < 0; i++)
	{
		frame();
		trackTip();
		if (s.state == EReachState::Contact) sightFrame = i;
	}
	for (int i = 0; i < 30; i++) { frame(); trackTip(); } // held in Contact
	Vec3 sightTip = lastTip;
	Vec3 toTip = sightTip - eye, toTarget = wide.worldPoint - eye;
	float offSight = Length(Cross(toTip, toTarget)) / (Length(toTip) * Length(toTarget));
	float offDegrees = asinf(offSight > 1.0f ? 1.0f : offSight) * 57.2957795f;
	printf("Reach stretch on sight: Contact after %d frames, the fingertip %.3f degrees off the line from the eye to the target and %.3f m short of it, %d reversals\n", sightFrame, offDegrees, Length(sightTip - wide.worldPoint), reversals);
	VALIDATE(sightFrame > 0 && sightFrame < stretchFrame && s.state == EReachState::Contact && s.isStretched && !s.isOutOfReach);
	VALIDATE(offDegrees < 0.5f && Length(sightTip - wide.worldPoint) > 0.05f);
	reach->Release();
	lastStep = Vec3{ 0, 0, 0 };
	for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) { frame(); trackTip(); }
	VALIDATE(s.state == EReachState::Idle && reversals == 0);
	reach->ClearSight();

	// A press turns the hand along the forearm to the button, so the wrist barely bends and the roll of the palm stays as the pose has it. The fingers once went along the arm's line across the button's surface, which is no direction at all when the arm points
	// straight at the button: a button a little above or below, left or right of the shoulder had the fingers point down, up or sideways, so the hand turned half a circle between neighbouring buttons. Both hands, a grid of buttons about each shoulder
	{
		struct PokeSide { EReachHand hand; cstr chain; int32 handBone; int32 elbowBone; float side; };
		const PokeSide pkSides[2] = { { EReachHand::Left, left, HAND_L, 15, 1.0f }, { EReachHand::Right, right, HAND_R, 18, -1.0f } };
		const float pkXs[7] = { 0.05f, 0.10f, 0.15f, 0.20f, 0.25f, 0.30f, 0.35f };
		const float pkZs[3] = { 1.35f, 1.45f, 1.55f };
		float pkWorstAlong = 0, pkWorstStep = 0;
		int32 pkClamped = 0, pkMissed = 0, pkSamples = 0;
		for (const PokeSide& pk : pkSides)
		{
			Vec3 pkFingers[3][7], pkPalm[3][7];
			for (int32 zi = 0; zi < 3; zi++)
			{
				for (int32 xi = 0; xi < 7; xi++)
				{
					ReachTarget t = button;
					t.worldPoint = toWorld(Vec3{ pk.side * pkXs[xi], 0.35f, pkZs[zi] });
					VALIDATE(reach->Start(*pose, model, t, pk.hand) == pk.hand);
					int32 got = -1;
					for (int i = 0; i < 150 && got < 0; i++)
					{
						frame();
						if (s.state == EReachState::Contact) got = i;
					}
					for (int i = 0; i < 10; i++) frame();
					if (got < 0 || s.state != EReachState::Contact) pkMissed++;
					if (rig->LastReport().endsClamped > 0) pkClamped++;

					Matrix4x4 endFrame = rig->Limbs().LimbEndFrame(pk.chain);
					Matrix4x4 handWorld = model * pose->GetBoneWorld(pk.handBone);
					pkFingers[zi][xi] = Rotate3(handWorld, Vec3{ endFrame.row0.x, endFrame.row1.x, endFrame.row2.x });
					pkPalm[zi][xi] = Rotate3(handWorld, Vec3{ endFrame.row0.y, endFrame.row1.y, endFrame.row2.y });
					Vec3 pkElbow = BonePosition(*pose, model, pk.elbowBone);
					pkWorstAlong = WalkMax(pkWorstAlong, AngleBetweenDegrees(pkFingers[zi][xi], BonePosition(*pose, model, pk.handBone) - pkElbow)); // the bend of the wrist
					pkSamples++;

					reach->Release();
					for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) frame();
					VALIDATE(s.state == EReachState::Idle);
				}
			}

			for (int32 zi = 0; zi < 3; zi++)
			{
				for (int32 xi = 0; xi < 7; xi++)
				{
					if (xi + 1 < 7)
					{
						pkWorstStep = WalkMax(pkWorstStep, WalkMax(AngleBetweenDegrees(pkFingers[zi][xi], pkFingers[zi][xi + 1]), AngleBetweenDegrees(pkPalm[zi][xi], pkPalm[zi][xi + 1])));
					}
					if (zi + 1 < 3)
					{
						pkWorstStep = WalkMax(pkWorstStep, WalkMax(AngleBetweenDegrees(pkFingers[zi][xi], pkFingers[zi + 1][xi]), AngleBetweenDegrees(pkPalm[zi][xi], pkPalm[zi + 1][xi])));
					}
				}
			}
		}

		printf("Reach press hand turn: %d buttons about both shoulders, %d without Contact, %d with a clamped wrist, the wrist bent worst %.1f degrees, worst %.1f degrees turn of the hand between neighbouring buttons 5 cm apart\n",
			pkSamples, pkMissed, pkClamped, pkWorstAlong, pkWorstStep);
		VALIDATE(pkMissed == 0 && pkClamped == 0);
		VALIDATE(pkWorstAlong < 25.0f); // the wrist barely bends
		VALIDATE(pkWorstStep < 35.0f); // the hand moves 5 cm along a 0.35 m reach, about 8 degrees of arm and wrist; it does not flip
	}
	reach->SetSettings(DollReachSettings{});

	// The flag follows the reach: the next reach, that gets to its target, is not a stretched one
	VALIDATE(reach->Start(*pose, model, button, EReachHand::Left) == EReachHand::Left);
	for (int i = 0; i < 120 && s.state == EReachState::Reaching; i++) frame();
	VALIDATE(s.state == EReachState::Contact && !s.isStretched);
	reach->Release();
	for (int i = 0; i < 240 && s.state != EReachState::Idle; i++) frame();

	printf("IK reach: passed\n");
}

// Crouching and sitting with feet planted on the floor: the pelvis eases down to the posture's drop with no jumps, the feet stay where they are with nothing out of reach, the knees go forward and the spine pitches,
// standing again restores the pose exactly, and standing by default changes nothing
void TestPosture()
{
	using namespace IK;
	using namespace Skinning;

	IKBiped biped;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(biped.Array());
	AutoFree<IDollRig> rig = CreateDollRig(biped.Array());
	AutoFree<IDollRig> plain = CreateDollRig(biped.Array());

	const int32 PELVIS = 1, KNEE_L = 3, ANKLE_L = 4, KNEE_R = 7, ANKLE_R = 8, HEAD = 13;
	VALIDATE(Throws([&]() { rig->Posture().SetPosture(EPosture::Crouching); })); // no foot bones yet
	VALIDATE(Throws([&]() { rig->Posture().SetPosture((EPosture)7); }));
	rig->Posture().SetPosture(EPosture::Standing); // standing needs no legs

	PostureSettings ps = rig->Posture().GetPostureSettings();
	VALIDATE(ps.crouchDropMetres == 0.3f && ps.seatDropMetres == 0.45f && ps.blendRate == 4.0f && ps.crouchSpeedFraction == 0.5f && ps.crouchSpinePitch.degrees == 15.0f && ps.seatSpinePitch.degrees == 5.0f);
	VALIDATE(Throws([&]() { PostureSettings bad = ps; bad.crouchDropMetres = -0.1f; rig->Posture().SetPostureSettings(bad); }));
	VALIDATE(Throws([&]() { PostureSettings bad = ps; bad.seatDropMetres = 2.0f; rig->Posture().SetPostureSettings(bad); }));
	VALIDATE(Throws([&]() { PostureSettings bad = ps; bad.crouchSpeedFraction = 0; rig->Posture().SetPostureSettings(bad); }));
	VALIDATE(Throws([&]() { PostureSettings bad = ps; bad.crouchSpinePitch = Degrees{ 70 }; rig->Posture().SetPostureSettings(bad); }));
	VALIDATE(Throws([&]() { PostureSettings bad = ps; bad.blendRate = std::numeric_limits<float>::quiet_NaN(); rig->Posture().SetPostureSettings(bad); }));
	VALIDATE(rig->Posture().PostureSpeedFraction() == 1.0f);

	FootSettings fs;
	fs.rate = 0;
	fs.blendRate = 0;
	for (IDollRig* r : { rig.operator->(), plain.operator->() })
	{
		r->Feet().SetFootBones("thigh_l calf_l foot_l", "thigh_r calf_r foot_r", "pelvis");
		r->Feet().SetFootSettings(fs);
		r->Feet().EnableFootIK(true);
		r->Spine().SetLeanSpine("spine_01");
	}

	AutoFree<IStepFloorSupervisor> floor = CreateStepFloor();
	floor->SetPlane(0.05f, Vec3{ 0, 0, 1 }); // the feet's soles are on z = 0 in the model, so the floor lifts them 5 cm
	const float dt = 1.0f / 60.0f;
	Matrix4x4 model = Matrix4x4::Translate(Vec3{ -1, 0.5f, 0 }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ -40 });
	auto solveWith = [&](IDollRig& r) -> const RigReport&
		{
			pose->ClearIKCorrections();
			r.Solve(*pose, model, dt, DollSurroundings{ floor });
			return r.LastReport();
		};

	// Standing, the default, is the same pose as a rig that never heard of postures
	solveWith(*plain);
	Vec3 plainHead = BonePosition(*pose, model, HEAD), plainAnkle = BonePosition(*pose, model, ANKLE_L);
	const RigReport& standing = solveWith(*rig);
	VALIDATE(standing.postureDrop == 0 && standing.crouchBlend == 0 && standing.seatBlend == 0 && standing.posturePitch.degrees == 0);
	VALIDATE(Length(BonePosition(*pose, model, HEAD) - plainHead) < 1.0e-6f && Length(BonePosition(*pose, model, ANKLE_L) - plainAnkle) < 1.0e-6f);
	Vec3 ankles[2] = { BonePosition(*pose, model, ANKLE_L), BonePosition(*pose, model, ANKLE_R) };
	float standingPelvis = BonePosition(*pose, model, PELVIS).z;
	Vec3 forward = Rotate3(model, Vec3{ 0, 1, 0 });

	struct Watch { float worstStep = 0, worstAnkle = 0, minKneeForward = 1; int32 outOfReach = 0; };
	auto run = [&](EPosture p, int frames) -> Watch
		{
			rig->Posture().SetPosture(p);
			Watch w;
			float lastPelvis = BonePosition(*pose, model, PELVIS).z;
			for (int i = 0; i < frames; i++)
			{
				const RigReport& r = solveWith(*rig);
				float z = BonePosition(*pose, model, PELVIS).z;
				w.worstStep = WalkMax(w.worstStep, fabsf(z - lastPelvis));
				lastPelvis = z;
				w.outOfReach += r.limbsOutOfReach;
				w.worstAnkle = WalkMax(w.worstAnkle, Length(BonePosition(*pose, model, ANKLE_L) - ankles[0]));
				w.worstAnkle = WalkMax(w.worstAnkle, Length(BonePosition(*pose, model, ANKLE_R) - ankles[1]));
				if (r.postureDrop > 0.05f)
				{
					// The knees forward of the ankles
					w.minKneeForward = WalkMin(w.minKneeForward, Dot(BonePosition(*pose, model, KNEE_L) - BonePosition(*pose, model, ANKLE_L), forward));
					w.minKneeForward = WalkMin(w.minKneeForward, Dot(BonePosition(*pose, model, KNEE_R) - BonePosition(*pose, model, ANKLE_R), forward));
				}
			}
			return w;
		};

	Watch crouch = run(EPosture::Crouching, 180);
	const RigReport& crouched = rig->LastReport();
	float crouchPelvis = BonePosition(*pose, model, PELVIS).z;
	printf("Posture crouch: pelvis %.4f -> %.4f m (drop %.4f), step %.4f m/frame, ankles moved %.6f m, knees %.3f m forward, spine pitch %.2f deg, speed fraction %.3f, %d out of reach\n",
		standingPelvis, crouchPelvis, crouched.postureDrop, crouch.worstStep, crouch.worstAnkle, crouch.minKneeForward, crouched.posturePitch.degrees, rig->Posture().PostureSpeedFraction(), crouch.outOfReach);
	VALIDATE(rig->Posture().GetPosture() == EPosture::Crouching && crouched.crouchBlend == 1.0f && crouched.seatBlend == 0);
	VALIDATE(NearlyEqual(crouched.postureDrop, 0.3f, 1.0e-5f) && NearlyEqual(standingPelvis - crouchPelvis, 0.3f, 1.0e-3f));
	VALIDATE(crouch.worstStep < 0.025f && crouch.worstAnkle < 1.0e-3f && crouch.outOfReach == 0 && crouch.minKneeForward > 0.05f);
	VALIDATE(NearlyEqual(crouched.posturePitch.degrees, 15.0f, 1.0e-3f) && NearlyEqual(rig->Posture().PostureSpeedFraction(), 0.5f, 1.0e-5f));
	VALIDATE(crouched.footPlanted[0] && crouched.footPlanted[1]);

	Watch seat = run(EPosture::Seated, 180);
	const RigReport& seated = rig->LastReport();
	float seatPelvis = BonePosition(*pose, model, PELVIS).z;
	printf("Posture seated: pelvis %.4f m (drop %.4f), step %.4f m/frame, ankles moved %.6f m, knees %.3f m forward, spine pitch %.2f deg, speed fraction %.3f, %d out of reach\n",
		seatPelvis, seated.postureDrop, seat.worstStep, seat.worstAnkle, seat.minKneeForward, seated.posturePitch.degrees, rig->Posture().PostureSpeedFraction(), seat.outOfReach);
	VALIDATE(NearlyEqual(seated.postureDrop, 0.45f, 1.0e-5f) && NearlyEqual(standingPelvis - seatPelvis, 0.45f, 1.0e-3f) && seated.seatBlend == 1.0f && seated.crouchBlend == 0);
	VALIDATE(seat.worstStep < 0.025f && seat.worstAnkle < 1.0e-3f && seat.outOfReach == 0 && seat.minKneeForward > 0.05f && rig->Posture().PostureSpeedFraction() == 0);

	Watch stand = run(EPosture::Standing, 240);
	const RigReport& stood = rig->LastReport();
	float headError = Length(BonePosition(*pose, model, HEAD) - plainHead);
	printf("Posture standing again: pelvis %.4f m, head %.6f m from the plain rig's, step %.4f m/frame\n", BonePosition(*pose, model, PELVIS).z, headError, stand.worstStep);
	VALIDATE(stood.postureDrop == 0 && stood.crouchBlend == 0 && stood.seatBlend == 0 && headError < 1.0e-5f && stand.worstStep < 0.035f && stand.worstAnkle < 1.0e-3f);
	VALIDATE(rig->Posture().PostureSpeedFraction() == 1.0f);

	printf("IK posture: passed\n");
}

// A crouching doll walks at crouchSpeedFraction of the speed with its pelvis lower and does not run; seated it stops; standing it walks and runs as before
void TestWalkCrouch()
{
	auto measure = [](IK::EPosture posture, float speed, float& topSpeed, float& pelvisZ, float& runBlend, int32& outOfReach, float& toeBelow)
		{
			WalkRun run;
			if (posture != IK::EPosture::Standing)
			{
				IK::PostureSettings ps = run.rig->Posture().GetPostureSettings();
				ps.blendRate = 0;
				run.rig->Posture().SetPostureSettings(ps);
				run.rig->Posture().SetPosture(posture);
			}
			run.Start();
			topSpeed = 0;
			runBlend = 0;
			pelvisZ = 0;
			for (int i = 0; i < 300; i++)
			{
				run.walker->SetIntent(IK::WalkIntent{ Vec3{ 1, 0, 0 }, speed });
				run.Frame();
				if (i > 120)
				{
					topSpeed = WalkMax(topSpeed, Length(run.walker->Report().velocity));
					runBlend = WalkMax(runBlend, run.walker->Report().runBlend);
					pelvisZ += BonePosition(*run.pose, run.walker->Model(), 1).z / 179.0f;
				}
			}
			outOfReach = run.rigOutOfReach + run.walker->Report().outOfReachFrames;
			toeBelow = run.worstToeBelow;
			VALIDATE(run.alternationBreaks == 0);
		};

	float standSpeed, standPelvis, standRun, crouchSpeed, crouchPelvis, crouchRun, seatSpeed, seatPelvis, seatRun, crouchRunSpeed, crouchRunPelvis, crouchRunBlend;
	int32 standOut, crouchOut, seatOut, crouchRunOut;
	float standToe, crouchToe, seatToe, crouchRunToe;
	measure(IK::EPosture::Standing, 0.9f, standSpeed, standPelvis, standRun, standOut, standToe);
	measure(IK::EPosture::Crouching, 0.9f, crouchSpeed, crouchPelvis, crouchRun, crouchOut, crouchToe);
	measure(IK::EPosture::Crouching, 3.0f, crouchRunSpeed, crouchRunPelvis, crouchRunBlend, crouchRunOut, crouchRunToe);
	measure(IK::EPosture::Seated, 0.9f, seatSpeed, seatPelvis, seatRun, seatOut, seatToe);
	printf("Walk crouch: standing %.3f m/s pelvis %.3f m; crouched %.3f m/s pelvis %.3f m (%d out of reach, toe %.4f m); crouched asked to run %.3f m/s, run blend %.3f; seated %.3f m/s\n",
		standSpeed, standPelvis, crouchSpeed, crouchPelvis, crouchOut, crouchToe, crouchRunSpeed, crouchRunBlend, seatSpeed);
	VALIDATE(standOut == 0 && crouchOut == 0 && crouchRunOut == 0);
	VALIDATE(crouchSpeed > 0.4f * standSpeed && crouchSpeed < 0.6f * standSpeed);
	VALIDATE(standPelvis - crouchPelvis > 0.25f);
	VALIDATE(crouchRunBlend == 0 && crouchRunSpeed < 0.6f * standSpeed + 0.05f);
	VALIDATE(seatSpeed < 0.02f);
	VALIDATE(crouchToe < 0.001f && crouchRunToe < 0.001f);
	printf("Walk crouch: passed\n");
}

// Two dolls, each with its own rig and pose: A's left hand reaches for a point on B's right hand, and A's right hand for a point on a prop held in B's left hand, each frame after B is solved, as the doll house orders them.
// B's hands move every frame. A's hands land on B's solved bones within a tenth of a millimetre, and A's head looks at B's
void TestPairedRigs()
{
	using namespace IK;
	using namespace Skinning;

	WalkBiped bipedA, bipedB;
	AutoFree<ISkeletonPose> poseA = CreateSkeletonPose(bipedA.Array());
	AutoFree<ISkeletonPose> poseB = CreateSkeletonPose(bipedB.Array());
	AutoFree<IDollRig> rigA = CreateDollRig(bipedA.Array());
	AutoFree<IDollRig> rigB = CreateDollRig(bipedB.Array());
	InstantHands(*rigA);
	InstantHands(*rigB);
	rigA->LookAt().SetLookAtBones("neck_01 neck_02 head", "");
	LookAtSettings ls = rigA->LookAt().GetLookAtSettings();
	ls.turnRate = 0;
	ls.blendRate = 0;
	rigA->LookAt().SetLookAtSettings(ls);

	const int32 HAND_L = 16, HAND_R = 19, HEAD = 13;
	// A at the origin facing +Y, B 0.9 m ahead facing A
	Matrix4x4 modelA = Matrix4x4::Identity();
	Matrix4x4 modelB = Matrix4x4::Translate(Vec3{ 0, 0.9f, 0 }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 180 });
	Matrix4x4 socket = Matrix4x4::Translate(Vec3{ 0.0f, 0.0f, -0.08f }) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ 25 }); // a prop in B's left hand
	Vec3 propPoint{ 0.02f, 0.0f, -0.05f };  // a point on the prop, such as its blade
	Vec3 wristPoint{ 0.0f, 0.0f, -0.03f };  // a point in the space of B's right hand
	const float dt = 1.0f / 60.0f;

	float worstHand = 0, worstProp = 0, worstLook = 0;
	int32 outOfReach = 0;
	for (int i = 0; i < 120; i++)
	{
		float t = (float)i * dt;
		float sway = 0.05f * sinf(3.0f * t);

		// B moves its hands, solved first
		poseB->ClearIKCorrections();
		rigB->Limbs().SetLimbTarget("upperarm_r lowerarm_r hand_r", Vec3{ 0.2f + sway, 0.45f, 1.3f }, Vec3{ 0.6f, 0.9f, 1.0f }, 1.0f);
		rigB->Limbs().SetLimbTarget("upperarm_l lowerarm_l hand_l", Vec3{ -0.2f, 0.47f - sway, 1.25f }, Vec3{ -0.6f, 0.9f, 1.0f }, 1.0f);
		rigB->Solve(*poseB, modelB, dt, DollSurroundings{});

		// A takes its targets from B as solved this frame
		Vec3 bWrist = Apply(modelB * poseB->GetBoneWorld(HAND_R), wristPoint);
		Vec3 bProp = Apply(modelB * poseB->GetBoneWorld(HAND_L) * socket, propPoint);
		Vec3 bHead = BonePosition(*poseB, modelB, HEAD);
		poseA->ClearIKCorrections();
		rigA->Limbs().SetLimbTargetBending("upperarm_l lowerarm_l hand_l", bWrist, 1.0f);
		rigA->Limbs().SetLimbTargetBending("upperarm_r lowerarm_r hand_r", bProp, 1.0f);
		rigA->LookAt().SetLookAt(bHead, 1.0f);
		rigA->Solve(*poseA, modelA, dt, DollSurroundings{});
		outOfReach += rigA->LastReport().limbsOutOfReach;

		worstHand = WalkMax(worstHand, Length(BonePosition(*poseA, modelA, HAND_L) - bWrist));
		worstProp = WalkMax(worstProp, Length(BonePosition(*poseA, modelA, HAND_R) - bProp));
		Vec3 toB = bHead - BonePosition(*poseA, modelA, HEAD);
		worstLook = WalkMax(worstLook, AngleBetweenDegrees(BipedHeadForward(*poseA, modelA), toB));
	}

	// The elbows bend the way the arms bend as posed: out to the sides, not through the body
	Vec3 elbowL = BonePosition(*poseA, modelA, 15), elbowR = BonePosition(*poseA, modelA, 18);
	printf("Paired rigs: A's hand on B's hand %.6f m, on B's prop %.6f m, look %.3f deg off B's head, elbows x %.3f %.3f m, %d out of reach\n", worstHand, worstProp, worstLook, elbowL.x, elbowR.x, outOfReach);
	VALIDATE(worstHand < 1.0e-4f && worstProp < 1.0e-4f && worstLook < 0.5f && outOfReach == 0);
	VALIDATE(elbowL.x > -0.05f && elbowR.x < 0.05f);
	VALIDATE(Throws([&]() { rigA->Limbs().SetLimbTargetBending("upperarm_l hand_l", Vec3{ 0, 0, 0 }, 1.0f); }));
	VALIDATE(Throws([&]() { rigA->Limbs().SetLimbTargetBending("upperarm_l lowerarm_l hand_l", Vec3{ std::numeric_limits<float>::quiet_NaN(), 0, 0 }, 1.0f); }));
	printf("IK paired rigs: passed\n");
}

void TestWalk()
{
	TestWalkErrors();
	TestRampFloor();
	TestWalkCourse();
	TestWalkPatrol();
	TestWalkSlope();
	TestWalkRoll();
	TestWalkBusyArm();
	TestWalkAnyDirection();
	TestWalkPivot();
	TestWalkFreeLook();
	TestWalkRun();
	TestWalkLaunch();
	TestWalkRunHoldsPace();
	TestWalkRunBounce();
	TestWalkRunPelvisKeepsReach();
	TestWalkHeelRiseRamp();
	TestFootBallTurn();
	TestWalkToesOnBall();
	TestHipSway();
	TestWalkTightrope();
	TestWalkRestartAfterSolve();
	TestWalkLanding();
	TestWalkLean();
	TestWalkBalance();
	TestWalkSteadyPace();
	TestWalkRunToWalkSettles();
	TestWalkHeelRiseSmooth();
	TestWalkLeanedArms();
	TestWalkStairs();
	TestSecondaryMotion();
	TestBreathing();
	TestEyes();
	TestHandContacts();
	TestDollReach();
	TestPosture();
	TestWalkCrouch();
	TestPairedRigs();
}

// ---- Body slots (EAnimationSlot): animations on the LowerBody, UpperBody and Head of a body at once ----

// A rig with no MarySue bone names, to show that slots know nothing of any doll:
//   base (root), hips, leg_a, shin_a under the hips, torso under the hips, arm_a, hand_a, fist_a under the torso, neck under the torso and skull under the neck
struct SlotRig
{
	enum { BONE_COUNT = 10 };
	Geometry::Bone bones[BONE_COUNT];

	SlotRig()
	{
		bones[0] = MakeBone(0, -1, "base", Vec3{ 0, 0, 0 });
		bones[1] = MakeBone(1, 0, "hips", Vec3{ 0, 0, 1 });
		bones[2] = MakeBone(2, 1, "leg_a", Vec3{ 0.1f, 0, 0 });
		bones[3] = MakeBone(3, 2, "shin_a", Vec3{ 0, 0, -0.5f });
		bones[4] = MakeBone(4, 1, "torso", Vec3{ 0, 0, 0.3f });
		bones[5] = MakeBone(5, 4, "arm_a", Vec3{ 0.2f, 0, 0.2f });
		bones[6] = MakeBone(6, 5, "hand_a", Vec3{ 0.3f, 0, 0 });
		bones[7] = MakeBone(7, 6, "fist_a", Vec3{ 0.25f, 0, 0 });
		bones[8] = MakeBone(8, 4, "neck", Vec3{ 0, 0, 0.3f });
		bones[9] = MakeBone(9, 8, "skull", Vec3{ 0, 0, 0.1f });
	}

	ArrayInternal<Geometry::Bone> Array() { return ArrayInternal<Geometry::Bone>{ bones, BONE_COUNT }; }
};

// A clip of 3 frames over a second (2 fps) for the named bones. At time t (clamped) each bone's local translation is (tag + 0.02 t, 0.01 k, 0), where k is the bone's place in the list,
// so the x of a bone's local transform tells which clip drives it, and at what time
HString SlotClipText(cstr name, float tag, std::initializer_list<cstr> boneNames)
{
	AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(64_kilobytes);
	auto& sb = dsb->Builder();
	sb.AppendFormat("(Bones %d ", (int32)boneNames.size());
	int32 k = 0;
	for (cstr bone : boneNames)
	{
		float y = 0.01f * (float)k;
		sb << Bone3(bone, AnimFrame(0, tag, y, 0), AnimFrame(1, tag + 0.01f, y, 0), AnimFrame(2, tag + 0.02f, y, 0));
		k++;
	}
	sb << ")";
	return AnimFile("1.0.0.0", "metres", name, "1.0", "", HString((*sb).buffer));
}

HString SlotClipAllBones(cstr name, float tag)
{
	return SlotClipText(name, tag, { "base", "hips", "leg_a", "shin_a", "torso", "arm_a", "hand_a", "fist_a", "neck", "skull" });
}

float LocalX(const Skinning::ISkeletonPose& pose, int32 bone)
{
	return pose.GetBoneLocal(bone).GetPosition().x;
}

void ValidateLocalX(const Skinning::ISkeletonPose& pose, std::initializer_list<int32> bones, float expected, cstr what)
{
	for (int32 bone : bones)
	{
		float x = LocalX(pose, bone);
		if (!NearlyEqual(x, expected, 1.0e-4f))
		{
			printf("Slots, %s: bone %d has local x %.5f, expected %.5f\n", what, bone, x, expected);
		}
		VALIDATE(NearlyEqual(x, expected, 1.0e-4f));
	}
}

void TestSlotErrorsAndOwnership()
{
	using namespace Skinning;

	SlotRig rig;
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString text = SlotClipAllBones("Upper", 0.3f);
	auto& clip = loader->LoadFromSExprString(text.to_fstring(), "Upper", [](const IDollAnimation&) {});

	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(rig.Array());

	// Every bone starts in the FullBody, and the other slots have no bones, so playing on them is an error rather than nothing happening
	VALIDATE(mixer->SlotBoneCount(EAnimationSlot::FullBody) == SlotRig::BONE_COUNT);
	VALIDATE(mixer->SlotBoneCount(EAnimationSlot::UpperBody) == 0);
	VALIDATE(mixer->BoneSlot("skull") == EAnimationSlot::FullBody);
	VALIDATE(Throws([&]() { (void) mixer->PlaySlot(EAnimationSlot::UpperBody, clip, false, 1.0f, 0.0f); }));
	VALIDATE(Throws([&]() { (void) mixer->PlaySlot(EAnimationSlot::Head, clip, false, 1.0f, 0.0f); }));
	VALIDATE(!mixer->IsSlotPlaying(EAnimationSlot::UpperBody));

	// Bad slot bones are refused, leaving the slots as they were
	VALIDATE(Throws([&]() { (void) mixer->SetSlotBones(EAnimationSlot::FullBody, "hips"); }));
	VALIDATE(Throws([&]() { (void) mixer->SetSlotBones(EAnimationSlot::LowerBody, "hips pelvis"); })); // pelvis is a MarySue bone, not one of this rig
	VALIDATE(Throws([&]() { (void) mixer->SetSlotBones(EAnimationSlot::LowerBody, " , "); }));
	VALIDATE(Throws([&]() { (void) mixer->SetSlotBones(EAnimationSlot::LowerBody, nullptr); }));
	VALIDATE(Throws([&]() { (void) mixer->SetSlotBones((EAnimationSlot)4, "hips"); }));
	VALIDATE(Throws([&]() { (void) mixer->BoneSlot("pelvis"); }));
	VALIDATE(Throws([&]() { (void) GetSlotName((EAnimationSlot)-1); }));
	VALIDATE(mixer->SlotBoneCount(EAnimationSlot::LowerBody) == 0);

	// The more specific slot takes the bones of the less specific: the LowerBody's hips subtree is everything above the base, until the UpperBody and the Head take theirs
	VALIDATE(mixer->SetSlotBones(EAnimationSlot::LowerBody, "hips") == 9);
	VALIDATE(mixer->SetSlotBones(EAnimationSlot::UpperBody, "torso") == 6);
	VALIDATE(mixer->SlotBoneCount(EAnimationSlot::LowerBody) == 3);
	VALIDATE(mixer->SetSlotBones(EAnimationSlot::Head, "neck") == 2);
	VALIDATE(mixer->SlotBoneCount(EAnimationSlot::UpperBody) == 4);
	VALIDATE(mixer->SlotBoneCount(EAnimationSlot::FullBody) == 1);
	VALIDATE(mixer->BoneSlot("base") == EAnimationSlot::FullBody);
	VALIDATE(mixer->BoneSlot("shin_a") == EAnimationSlot::LowerBody);
	VALIDATE(mixer->BoneSlot("fist_a") == EAnimationSlot::UpperBody);
	VALIDATE(mixer->BoneSlot("skull") == EAnimationSlot::Head);

	// Several roots, separated by commas or spaces, replace the roots the slot had
	VALIDATE(mixer->SetSlotBones(EAnimationSlot::UpperBody, "arm_a, neck") == 3); // neck and skull stay in the Head
	VALIDATE(mixer->BoneSlot("torso") == EAnimationSlot::LowerBody);
	VALIDATE(mixer->SetSlotBones(EAnimationSlot::UpperBody, "torso") == 4);

	// An animation that animates none of the slot's bones is refused
	HString legsText = SlotClipText("Legs", 0.5f, { "leg_a", "shin_a" });
	auto& legs = loader->LoadFromSExprString(legsText.to_fstring(), "Legs", [](const IDollAnimation&) {});
	VALIDATE(Throws([&]() { (void) mixer->PlaySlot(EAnimationSlot::Head, legs, false, 1.0f, 0.0f); }));
	VALIDATE(mixer->PlaySlot(EAnimationSlot::LowerBody, legs, false, 1.0f, 0.0f) == 2);

	// The matched count of a slot is of its own bones and those of the slots that fall back to it: the UpperBody animates the head too while the Head plays nothing
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, clip, false, 1.0f, 0.0f) == 6);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::Head, clip, false, 1.0f, 0.0f) == 2);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::FullBody, clip, false, 1.0f, 0.0f) == SlotRig::BONE_COUNT);
	mixer->StopSlot(EAnimationSlot::UpperBody, 0);
	VALIDATE(Throws([&]() { mixer->SetSlotTime(EAnimationSlot::UpperBody, 0.5f); }));
	VALIDATE(Throws([&]() { mixer->StopSlot(EAnimationSlot::Head, -1.0f); }));
	VALIDATE(GetFallbackSlot(EAnimationSlot::Head) == EAnimationSlot::UpperBody);
	VALIDATE(GetFallbackSlot(EAnimationSlot::LowerBody) == EAnimationSlot::FullBody);
	VALIDATE(strcmp(GetSlotName(EAnimationSlot::LowerBody), "LowerBody") == 0);
}

void TestSlotLayering()
{
	using namespace Skinning;
	using namespace IK;

	SlotRig rig;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(rig.Array());
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString fullText = SlotClipAllBones("Full", 0.1f);
	HString lowerText = SlotClipAllBones("Lower", 0.2f);
	HString upperText = SlotClipAllBones("Upper", 0.3f);
	HString headText = SlotClipAllBones("Head", 0.4f);
	HString armText = SlotClipText("Arm", 0.6f, { "arm_a" });
	auto& full = loader->LoadFromSExprString(fullText.to_fstring(), "Full", [](const IDollAnimation&) {});
	auto& lower = loader->LoadFromSExprString(lowerText.to_fstring(), "Lower", [](const IDollAnimation&) {});
	auto& upper = loader->LoadFromSExprString(upperText.to_fstring(), "Upper", [](const IDollAnimation&) {});
	auto& head = loader->LoadFromSExprString(headText.to_fstring(), "Head", [](const IDollAnimation&) {});
	auto& arm = loader->LoadFromSExprString(armText.to_fstring(), "Arm", [](const IDollAnimation&) {});

	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(rig.Array());

	// Slots that are given bones but play nothing change nothing: the mixer poses exactly as SampleAnimation does, as it did before slots
	(void) mixer->SetSlotBones(EAnimationSlot::LowerBody, "hips");
	(void) mixer->SetSlotBones(EAnimationSlot::UpperBody, "torso");
	(void) mixer->SetSlotBones(EAnimationSlot::Head, "neck");
	VALIDATE(mixer->Play(full, false, 1.0f, 0.0f) == SlotRig::BONE_COUNT);
	AutoFree<IAnimationBinding> fullBinding = CreateAnimationBinding(full, rig.Array());
	AutoFree<ISkeletonPose> direct = CreateSkeletonPose(rig.Array());
	for (float t : { 0.0f, 0.3f, 1.0f })
	{
		mixer->SetTime(t);
		mixer->Sample(*pose);
		SampleAnimation(*fullBinding, t, false, *direct);
		for (int32 b = 0; b < SlotRig::BONE_COUNT; b++)
		{
			VALIDATE(NearlyEqual3(pose->GetBoneWorld(b).GetPosition(), direct->GetBoneWorld(b).GetPosition(), 1.0e-6f));
		}
	}

	// Four animations at four times at once: each bone follows the slot that owns it, with no bleed between them
	mixer->SetTime(0);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::LowerBody, lower, false, 1.0f, 0.0f) == 3);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, upper, false, 1.0f, 0.0f) == 6);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::Head, head, false, 1.0f, 0.0f) == 2);
	mixer->SetSlotTime(EAnimationSlot::LowerBody, 0.25f);
	mixer->SetSlotTime(EAnimationSlot::UpperBody, 0.5f);
	mixer->SetSlotTime(EAnimationSlot::Head, 0.75f);
	VALIDATE(NearlyEqual(mixer->SlotTime(EAnimationSlot::Head), 0.75f, 1.0e-6f));
	VALIDATE(mixer->SlotAnimation(EAnimationSlot::UpperBody) == &upper);
	VALIDATE(mixer->CurrentAnimation() == &full);
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 0 }, 0.1f, "base in the FullBody");
	ValidateLocalX(*pose, { 1, 2, 3 }, 0.205f, "legs in the LowerBody");
	ValidateLocalX(*pose, { 4, 5, 6, 7 }, 0.31f, "torso and arm in the UpperBody");
	ValidateLocalX(*pose, { 8, 9 }, 0.415f, "neck and skull in the Head");
	VALIDATE(NearlyEqual(pose->GetBoneLocal(9).GetPosition().y, 0.09f, 1.0e-5f)); // the skull's own channel of the Head clip

	// IK solves on top of the layered pose: an arm limb and a look-at, with bones named by the caller, as for any doll
	{
		AutoFree<IDollRig> ik = CreateDollRig(rig.Array());
		VALIDATE(Throws([&]() { ik->LookAt().SetLookAt(Vec3{ 0, 5, 2 }, 1.0f); })); // no look-at bones yet
		ik->LookAt().SetLookAtBones("neck skull", "");
		ik->SetModelForward(Vec3{ 0, 1, 0 });
		LookAtSettings ls;
		ls.turnRate = 0;
		ls.blendRate = 0;
		ik->LookAt().SetLookAtSettings(ls);
		InstantHands(*ik);

		Matrix4x4 model = Matrix4x4::Identity();
		Vec3 shoulder = pose->GetBoneWorld(5).GetPosition();
		Vec3 fist = pose->GetBoneWorld(7).GetPosition();
		Vec3 target = shoulder + (fist - shoulder) * 0.8f + Vec3{ 0, 0, 0.05f };
		Vec3 legBefore = pose->GetBoneWorld(3).GetPosition();
		Vec3 skull = pose->GetBoneWorld(9).GetPosition();
		Vec3 lookTarget = skull + Vec3{ 0.3f, 2.0f, 0.2f };

		ik->Limbs().SetLimbTarget("arm_a hand_a fist_a", target, shoulder + Vec3{ 0, 0, 1 }, 1.0f);
		ik->LookAt().SetLookAt(lookTarget, 1.0f);
		pose->ClearIKCorrections();
		ik->Solve(*pose, model, 1.0f / 60.0f, DollSurroundings{});
		const RigReport& r = ik->LastReport();
		float reach = Length(pose->GetBoneWorld(7).GetPosition() - target);
		float lookError = AngleBetweenDegrees(r.lookDirection, lookTarget - pose->GetBoneWorld(9).GetPosition());
		printf("Slots: IK on the layered pose, fist %.6f m from its target, look error %.3f degrees, %d limbs\n", reach, lookError, r.limbsSolved);
		VALIDATE(reach < 1.0e-3f);
		VALIDATE(r.limbsSolved == 1 && r.limbsOutOfReach == 0);
		VALIDATE(lookError < 1.0f);

		// IK corrects the pose without touching what the slots animate: the local transforms are as sampled, and the legs did not move
		ValidateLocalX(*pose, { 1, 2, 3 }, 0.205f, "legs after IK");
		ValidateLocalX(*pose, { 8, 9 }, 0.415f, "head after IK");
		VALIDATE(NearlyEqual3(pose->GetBoneWorld(3).GetPosition(), legBefore, 1.0e-6f));
		pose->ClearIKCorrections();
	}

	// Stopping the Head shows the UpperBody on the head, and stopping the UpperBody shows the FullBody on the torso, arm and head. The LowerBody plays on
	mixer->StopSlot(EAnimationSlot::Head, 0);
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 8, 9 }, 0.31f, "head after the Head stopped");
	mixer->StopSlot(EAnimationSlot::UpperBody, 0);
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 4, 5, 6, 7, 8, 9 }, 0.1f, "upper body after the UpperBody stopped");
	ValidateLocalX(*pose, { 1, 2, 3 }, 0.205f, "legs after the UpperBody stopped");

	// A bone of a playing slot that its animation does not animate shows the fallback slot, not the bind pose
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, arm, false, 1.0f, 0.0f) == 1);
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 5 }, 0.6f, "the arm of the Arm clip");
	ValidateLocalX(*pose, { 4, 6, 7, 8, 9 }, 0.1f, "the rest of the upper body, from the FullBody");

	// Stopping the FullBody leaves the slots playing: bones of the FullBody go to the bind pose, the LowerBody plays on
	mixer->Stop(0);
	mixer->StopSlot(EAnimationSlot::UpperBody, 0);
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 1, 2, 3 }, 0.205f, "legs with the FullBody stopped");
	VALIDATE(NearlyEqual3(pose->GetBoneLocal(4).GetPosition(), Vec3{ 0, 0, 0.3f }, 1.0e-6f)); // torso at its bind pose
}

void TestSlotCrossfade()
{
	using namespace Skinning;

	SlotRig rig;
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(rig.Array());
	AutoFree<IDollAnimationLoaderSupervisor> loader = CreateDollAnimationLoader();
	HString fullText = SlotClipAllBones("Full", 0.1f);
	HString upperText = SlotClipAllBones("Upper", 0.3f);
	auto& full = loader->LoadFromSExprString(fullText.to_fstring(), "Full", [](const IDollAnimation&) {});
	auto& upper = loader->LoadFromSExprString(upperText.to_fstring(), "Upper", [](const IDollAnimation&) {});

	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(rig.Array());
	(void) mixer->SetSlotBones(EAnimationSlot::UpperBody, "torso");
	(void) mixer->SetSlotBones(EAnimationSlot::Head, "neck");
	VALIDATE(mixer->Play(full, false, 1.0f, 0.0f) == SlotRig::BONE_COUNT);

	// The UpperBody fades in from the FullBody over a second, eased: half way at half a second
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, upper, false, 1.0f, 1.0f) == 6);
	VALIDATE(mixer->IsSlotBlending(EAnimationSlot::UpperBody));
	VALIDATE(!mixer->IsBlending()); // the FullBody is not blending
	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 4, 5, 9 }, 0.5f * (0.11f + 0.31f), "the UpperBody half faded in");
	ValidateLocalX(*pose, { 1, 2 }, 0.11f, "the legs, in the FullBody");

	VALIDATE(mixer->Advance(0.5f));
	VALIDATE(!mixer->IsSlotBlending(EAnimationSlot::UpperBody));
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 4, 5, 9 }, 0.32f, "the UpperBody faded in");

	// It fades out to the FullBody, still running its own clock as it does
	mixer->StopSlot(EAnimationSlot::UpperBody, 1.0f);
	VALIDATE(!mixer->IsSlotPlaying(EAnimationSlot::UpperBody));
	VALIDATE(mixer->IsSlotBlending(EAnimationSlot::UpperBody));
	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 4, 5, 9 }, 0.5f * (0.32f + 0.12f), "the UpperBody half faded out");
	VALIDATE(mixer->Advance(0.5f));
	VALIDATE(!mixer->IsSlotBlending(EAnimationSlot::UpperBody));
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 4, 5, 9 }, 0.12f, "the UpperBody faded out");

	// A new animation during a fade fades from what is on show
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, upper, false, 1.0f, 1.0f) == 6);
	VALIDATE(mixer->Advance(0.5f));
	mixer->Sample(*pose);
	float halfIn = LocalX(*pose, 4);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, full, false, 1.0f, 1.0f) == 6);
	mixer->Sample(*pose);
	ValidateLocalX(*pose, { 4 }, halfIn, "a new blend starting from what was on show");
}

void TestSlotsOnDoll(const IDollModel& doll, const IDollAnimation& dance)
{
	using namespace Skinning;

	// MarySue is layered as any doll is, by naming her bones: the slots have no defaults for her
	const Geometry::ISubModel& body = doll.GetSubModel(0);
	auto bones = body.GetBoneArray();
	AutoFree<IAnimationMixer> mixer = CreateAnimationMixer(bones);
	AutoFree<ISkeletonPose> pose = CreateSkeletonPose(bones);
	VALIDATE(Throws([&]() { (void) mixer->PlaySlot(EAnimationSlot::UpperBody, dance, true, 1.0f, 0.0f); }));

	int32 lowerBones = mixer->SetSlotBones(EAnimationSlot::LowerBody, "pelvis");
	int32 upperBones = mixer->SetSlotBones(EAnimationSlot::UpperBody, "spine_01");
	int32 headBones = mixer->SetSlotBones(EAnimationSlot::Head, "neck_01");
	lowerBones = mixer->SlotBoneCount(EAnimationSlot::LowerBody);
	upperBones = mixer->SlotBoneCount(EAnimationSlot::UpperBody);
	printf("Slots on %s: FullBody %d, LowerBody %d, UpperBody %d, Head %d bones\n", body.Name(), mixer->SlotBoneCount(EAnimationSlot::FullBody), lowerBones, upperBones, headBones);
	VALIDATE(lowerBones > 0 && upperBones > 0 && headBones > 0);
	VALIDATE(mixer->BoneSlot("thigh_l") == EAnimationSlot::LowerBody);
	VALIDATE(mixer->BoneSlot("hand_r") == EAnimationSlot::UpperBody);
	VALIDATE(mixer->BoneSlot("head") == EAnimationSlot::Head);

	// The dance on the three slots at three times: each bone is as the dance has it at the time of its slot
	float tLower = 1.0f, tUpper = 2.5f, tHead = 4.0f;
	VALIDATE(mixer->PlaySlot(EAnimationSlot::LowerBody, dance, true, 1.0f, 0.0f) > 0);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::UpperBody, dance, true, 1.0f, 0.0f) > 0);
	VALIDATE(mixer->PlaySlot(EAnimationSlot::Head, dance, true, 1.0f, 0.0f) > 0);
	mixer->SetSlotTime(EAnimationSlot::LowerBody, tLower);
	mixer->SetSlotTime(EAnimationSlot::UpperBody, tUpper);
	mixer->SetSlotTime(EAnimationSlot::Head, tHead);
	mixer->Sample(*pose);

	AutoFree<IAnimationBinding> binding = CreateAnimationBinding(dance, bones);
	AutoFree<ISkeletonPose> atLower = CreateSkeletonPose(bones);
	AutoFree<ISkeletonPose> atUpper = CreateSkeletonPose(bones);
	AutoFree<ISkeletonPose> atHead = CreateSkeletonPose(bones);
	SampleAnimation(*binding, tLower, true, *atLower);
	SampleAnimation(*binding, tUpper, true, *atUpper);
	SampleAnimation(*binding, tHead, true, *atHead);

	int32 checked = 0, mismatched = 0;
	for (int32 b = 0; b < (int32)bones.nElements; b++)
	{
		EAnimationSlot slot = mixer->BoneSlot(bones.data[b].boneName);
		const ISkeletonPose* expected = nullptr;
		switch (slot)
		{
		case EAnimationSlot::LowerBody: expected = atLower; break;
		case EAnimationSlot::UpperBody: expected = atUpper; break;
		case EAnimationSlot::Head: expected = atHead; break;
		default: continue; // the FullBody plays nothing, so its bones are at the bind pose
		}

		Vec3 p = Apply(pose->GetBoneLocal(b), Vec3{ 0.1f, 0.2f, 0.3f });
		Vec3 q = Apply(expected->GetBoneLocal(b), Vec3{ 0.1f, 0.2f, 0.3f });
		if (!NearlyEqual3(p, q, 1.0e-5f)) mismatched++;
		checked++;
	}

	printf("Slots on %s: %d bones checked against the dance at the time of their slot, %d mismatched\n", body.Name(), checked, mismatched);
	VALIDATE(checked > 0 && mismatched == 0);
}

void TestSlots()
{
	TestSlotErrorsAndOwnership();
	TestSlotLayering();
	TestSlotCrossfade();
}

// ---- The seam of the Body and the Face under a stride ----

// The helper bones of MarySue's Face, as content/animatrix/dolls/marysue.doll.sexml gives them in (SkinFold (SubModel "Face") (Bones ...)). Her Face shares a few of the Body's helpers, which are skinned to its seam vertices,
// so folding the Body alone leaves the seam's two sides skinned with different weights. A pattern that matches no bone is an error, so the list is the Body's patterns that reach the Face's bones
static const char* const MARYSUE_FACE_HELPERS = "*_correctiveroot_* *_fwd_* *_bck_* *_in_* *_out_* *_scap_* *_pec_* *_latissimus_*";

// Pairs of vertices of the two LODs at the same place in the bind pose: where the meshes meet
struct SeamPair
{
	size_t bodyVertex;
	size_t faceVertex;
};

std::vector<SeamPair> FindSeamPairs(const Geometry::ILod& body, const Geometry::ILod& face)
{
	typedef std::tuple<int64_t, int64_t, int64_t> Cell;

	// Cells of 0.05 mm
	auto quantize = [](const Vec3& p)
	{
		return Cell((int64_t) floorf(p.x * 20000.0f + 0.5f), (int64_t) floorf(p.y * 20000.0f + 0.5f), (int64_t) floorf(p.z * 20000.0f + 0.5f));
	};

	std::map<Cell, size_t> bodyByPosition;
	auto bodyVertices = body.GetVertexArray();
	for (size_t i = 0; i < bodyVertices.nElements; i++)
	{
		bodyByPosition.emplace(quantize(bodyVertices.data[i].position), i);
	}

	std::vector<SeamPair> pairs;
	auto faceVertices = face.GetVertexArray();
	for (size_t i = 0; i < faceVertices.nElements; i++)
	{
		auto it = bodyByPosition.find(quantize(faceVertices.data[i].position));
		if (it != bodyByPosition.end())
		{
			pairs.push_back({ it->second, i });
		}
	}
	return pairs;
}

struct SeamGap
{
	float worstMetres = 0;
	int32 over01mm = 0;
};

// How far apart the renderer puts the two vertices of each pair: the Body's skinned with its skin and pose, and the Face's with its skin and its pose, which follows the Body's
SeamGap MeasureSeamGap(const Geometry::ILod& bodyLod, const Skinning::ISubModelSkin& bodySkin, const std::vector<Matrix4x4>& bodySkinMatrices,
	const Geometry::ILod& faceLod, const Skinning::ISubModelSkin& faceSkin, const std::vector<Matrix4x4>& faceSkinMatrices, const std::vector<SeamPair>& pairs)
{
	SeamGap result;
	for (const SeamPair& p : pairs)
	{
		Vec3 onBody = PoseWithSkin(bodyLod.GetVertexArray().data[p.bodyVertex], bodySkin.VertexWeights().data[p.bodyVertex], bodySkin.PaletteBones(), bodySkinMatrices);
		Vec3 onFace = PoseWithSkin(faceLod.GetVertexArray().data[p.faceVertex], faceSkin.VertexWeights().data[p.faceVertex], faceSkin.PaletteBones(), faceSkinMatrices);
		float gap = Length(onBody - onFace);
		if (gap > result.worstMetres) result.worstMetres = gap;
		if (gap > 1.0e-4f) result.over01mm++;
	}
	return result;
}

// A running stride: the pelvis tilts, the spine bends and twists, the arms swing 45 degrees (the left back, the right forward) and the collars roll. The Face follows the Body's pose.
// Where the two meshes meet, along the collars and the fronts and tops of the shoulders, their vertices have the same bind position and the same weights, so they have to be posed in the same place, whatever the skin folding
void TestSeamUnderStride(const IDollModel& doll)
{
	using namespace Skinning;
	using namespace IK;

	const Geometry::ISubModel& body = doll.GetSubModel(0);
	const Geometry::ISubModel& face = doll.GetSubModel(1);
	auto bodyBones = body.GetBoneArray();
	auto faceBones = face.GetBoneArray();
	const Geometry::ILod& bodyLod = body.Lod(0);
	const Geometry::ILod& faceLod = face.Lod(0);

	std::vector<SeamPair> pairs = FindSeamPairs(bodyLod, faceLod);
	VALIDATE(pairs.size() > 50);

	std::vector<int32> bodyTargets(bodyBones.nElements);
	VALIDATE(MapSkinFolds(bodyBones, MARYSUE_BODY_HELPERS, bodyTargets.data(), (int32) bodyTargets.size()) > 0);
	std::vector<int32> faceTargets(faceBones.nElements);
	VALIDATE(MapSkinFolds(faceBones, MARYSUE_FACE_HELPERS, faceTargets.data(), (int32) faceTargets.size()) > 0);

	AutoFree<ISubModelSkin> bodyFolded = BuildSubModelSkin(bodyLod, (int32) bodyBones.nElements, 1024, { bodyTargets.data(), bodyTargets.size() });
	AutoFree<ISubModelSkin> faceFolded = BuildSubModelSkin(faceLod, (int32) faceBones.nElements, 1024, { faceTargets.data(), faceTargets.size() });
	AutoFree<ISubModelSkin> bodyPlain = BuildSubModelSkin(bodyLod, (int32) bodyBones.nElements, 1024);
	AutoFree<ISubModelSkin> facePlain = BuildSubModelSkin(faceLod, (int32) faceBones.nElements, 1024);

	// Wherever both skeletons have a folded bone, they fold it to a bone of the same name
	for (size_t i = 0; i < faceBones.nElements; i++)
	{
		int32 b = body.GetBoneIndex(faceBones.data[i].boneName);
		if (b >= 0 && faceTargets[i] != (int32) i)
		{
			VALIDATE(bodyTargets[b] != b);
			VALIDATE(Eq(bodyBones.data[bodyTargets[b]].boneName, faceBones.data[faceTargets[i]].boneName));
		}
	}

	std::vector<int32> map(faceBones.nElements);
	VALIDATE(MapBonesByName(bodyBones, faceBones, map.data(), (int32) map.size()) > 0);

	AutoFree<ISkeletonPose> bodyPose = CreateSkeletonPose(bodyBones);
	AutoFree<ISkeletonPose> facePose = CreateSkeletonPose(faceBones);

	auto turn = [&](cstr name, const Matrix4x4& rotation)
	{
		int32 bone = body.GetBoneIndex(name);
		VALIDATE(bone >= 0);
		TurnBoneInModelSpace(*bodyPose, bone, rotation);
	};

	turn("pelvis", Euler(0, 12, 8));
	turn("spine_01", Euler(10, 0, 0));
	turn("spine_03", Euler(0, 0, 6));
	turn("upperarm_l", Matrix4x4::RotateRHAnticlockwiseY(Degrees{ 45 }));
	turn("upperarm_r", Matrix4x4::RotateRHAnticlockwiseY(Degrees{ -45 }));
	turn("clavicle_l", Euler(0, 6, 4));
	turn("clavicle_r", Euler(0, -6, 4));

	FollowLeaderPose(*bodyPose, *facePose, { map.data(), map.size() });
	std::vector<Matrix4x4> bodyMatrices = SkinOfEveryBone(*bodyPose);
	std::vector<Matrix4x4> faceMatrices = SkinOfEveryBone(*facePose);

	SeamGap folded = MeasureSeamGap(bodyLod, *bodyFolded, bodyMatrices, faceLod, *faceFolded, faceMatrices, pairs);
	SeamGap bothPlain = MeasureSeamGap(bodyLod, *bodyPlain, bodyMatrices, faceLod, *facePlain, faceMatrices, pairs);
	SeamGap bodyOnly = MeasureSeamGap(bodyLod, *bodyFolded, bodyMatrices, faceLod, *facePlain, faceMatrices, pairs);

	printf("Seam of the Body and the Face under a stride: %llu vertex pairs. Worst gap with both folded %.4f mm (%d over 0.1 mm), neither folded %.4f mm (%d), only the Body folded %.4f mm (%d)\n",
		(unsigned long long) pairs.size(), folded.worstMetres * 1000.0f, folded.over01mm, bothPlain.worstMetres * 1000.0f, bothPlain.over01mm, bodyOnly.worstMetres * 1000.0f, bodyOnly.over01mm);

	VALIDATE(folded.worstMetres < 1.0e-4f && folded.over01mm == 0);
	VALIDATE(bothPlain.worstMetres < 1.0e-4f);

	// Folding the Body and not the Face opens the seam by millimetres at the fronts of the shoulders, so the test would have caught it
	VALIDATE(bodyOnly.worstMetres > 1.0e-3f);
}

int main(int argc, char* argv[])
{
	UNUSED(argc);
	UNUSED(argv);

	OS::SetBreakPoints(OS::Flags::BreakFlag_All);

	try
	{
		// The tests of crossfading are first. They need no doll
		TestCrossfade();
		TestSlots();
		TestIK();
		TestWalk();

		AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
		AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
		AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);

		auto& doll = LoadDoll("!models/MarySue.doll.s", *loader);
		VALIDATE(doll.Id().value > 0);
		TestSectionTexturing(doll);
		TestFilteredDolls(doll, *loader);
		TestIKOnDoll(doll);
		TestWalkToesOnBallOnDoll(doll);
		TestWalkTightropeOnDoll(doll);
		TestFollowLeaderPoseOnDoll(doll);
		TestSeamUnderStride(doll);
		TestUnrealToRococoConversion(doll);
		TestSkinning(doll);
		TestAnimation(doll);
		TestPlayback(doll);
		TestCache();
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}
