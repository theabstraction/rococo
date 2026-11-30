#include <rococo.dolls.h>
#include <rococo.dolls.skinning.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.time.h>
#include <stdio.h>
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
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}