#include <rococo.dolls.h>
#include <rococo.dolls.skinning.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.time.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <map>
#include <vector>
#include <rococo.strings.h>
#include <rococo.maths.h>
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

	// Rotating one bone changes the palette of that bone and its descendants only
	int32 armBone = subModel.GetBoneIndex("upperarm_l");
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

	printf("Sub model %s: palette of %llu bones of %llu. Rotating upperarm_l moved %llu\n", subModel.Name(), (unsigned long long) paletteBones.nElements, (unsigned long long) bones.nElements, (unsigned long long) nMoved);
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

void TestSkinning(const IDollModel& doll)
{
	TestSelectTopInfluences();
	TestChainPose();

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
	Check(ComputeAnimationFrames(3, 2.0f, INFINITY, false), 0, 0, 0.0f);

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

		// Every body bone has a channel. The face shares a few bones with the body (the spine, neck and head), and the rest of the face rig is untouched by the animation
		if (Eq(subModel.Name(), "Body"))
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

	VALIDATE(doll.SubModelCount() == 2);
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
	TestPortfolios(doll, *dance);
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
		TestSkinning(doll);
		TestAnimation(doll);
		TestPlayback(doll);
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}