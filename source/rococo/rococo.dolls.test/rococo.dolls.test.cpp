#include <rococo.dolls.h>
#include <rococo.dolls.skinning.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.time.h>
#include <stdio.h>
#include <math.h>
#include <map>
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

void TestRotationFromQuat()
{
	using namespace Skinning;

	VALIDATE(IsNearlyIdentity(RotationFromQuat(Quat()), 1.0e-6f));

	// 90 degrees about +Z rotates +X to +Y, in a right handed system. The matrix pre-multiplies column vectors
	const float s = sqrtf(0.5f);
	Matrix4x4 rz = RotationFromQuat(Quat(Vec3{ 0, 0, s }, s));
	Vec3 p = TransformPosition(rz, Vec3{ 1, 0, 0 });
	VALIDATE(NearlyEqual(p.x, 0, 1.0e-6f) && NearlyEqual(p.y, 1, 1.0e-6f) && NearlyEqual(p.z, 0, 1.0e-6f));

	// The quaternion is normalized, so (0,0,2s,2s) is the same rotation
	Matrix4x4 rz2 = RotationFromQuat(Quat(Vec3{ 0, 0, 2 * s }, 2 * s));
	p = TransformPosition(rz2, Vec3{ 1, 0, 0 });
	VALIDATE(NearlyEqual(p.x, 0, 1.0e-6f) && NearlyEqual(p.y, 1, 1.0e-6f));

	// 90 degrees about +X rotates +Y to +Z
	Matrix4x4 rx = RotationFromQuat(Quat(Vec3{ s, 0, 0 }, s));
	p = TransformPosition(rx, Vec3{ 0, 1, 0 });
	VALIDATE(NearlyEqual(p.y, 0, 1.0e-6f) && NearlyEqual(p.z, 1, 1.0e-6f));

	// 90 degrees about +Y rotates +Z to +X
	Matrix4x4 ry = RotationFromQuat(Quat(Vec3{ 0, s, 0 }, s));
	p = TransformPosition(ry, Vec3{ 0, 0, 1 });
	VALIDATE(NearlyEqual(p.x, 1, 1.0e-6f) && NearlyEqual(p.z, 0, 1.0e-6f));

	// A zero quaternion is treated as the identity
	VALIDATE(IsNearlyIdentity(RotationFromQuat(Quat(Vec3{ 0, 0, 0 }, 0)), 1.0e-6f));

	// Euler angles agree with the quaternions
	Matrix4x4 e = RotationFromEulerDegrees(0, 0, 90);
	p = TransformPosition(e, Vec3{ 1, 0, 0 });
	VALIDATE(NearlyEqual(p.x, 0, 1.0e-5f) && NearlyEqual(p.y, 1, 1.0e-5f));

	// The inverse of a rotation and translation undoes it
	Geometry::Transform t;
	t.rotation = Quat(Vec3{ 0.1f, 0.5f, 0.2f }, 0.8f);
	t.scale = Vec3{ 1, 1, 1 };
	t.translation = Vec3{ 3, -2, 0.5f };
	Matrix4x4 m = MatrixFromTransform(t);
	Matrix4x4 inv;
	VALIDATE(TryInvertAffine(m, inv));
	VALIDATE(IsNearlyIdentity(Multiply(m, inv), 1.0e-5f));
	VALIDATE(IsNearlyIdentity(Multiply(inv, m), 1.0e-5f));

	// A singular matrix cannot be inverted
	t.scale = Vec3{ 1, 0, 1 };
	VALIDATE(!TryInvertAffine(MatrixFromTransform(t), inv));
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

	SkeletonPose pose(ArrayInternal<Geometry::Bone>{ bones, 4 });
	VALIDATE(pose.BoneCount() == 4);

	std::vector<int32> all = { 0, 1, 2, 3 };
	std::vector<Matrix4x4> palette;

	// Bind pose is the identity palette
	pose.ComputePalette(all, palette);
	VALIDATE(palette.size() == 4);
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-6f));
	}

	// Turn the middle bone by 90 degrees about Z. The tip, at x = 2 in bind pose, swings about the middle bone at x = 1 to (1,1,0)
	pose.SetRotation(1, RotationFromEulerDegrees(0, 0, 90));
	pose.ComputePalette(all, palette);

	Vec3 tip = TransformPosition(palette[2], Vec3{ 2, 0, 0 });
	VALIDATE(NearlyEqual(tip.x, 1, 1.0e-5f) && NearlyEqual(tip.y, 1, 1.0e-5f) && NearlyEqual(tip.z, 0, 1.0e-5f));

	// The middle bone's own origin stays where it is
	Vec3 mid = TransformPosition(palette[1], Vec3{ 1, 0, 0 });
	VALIDATE(NearlyEqual(mid.x, 1, 1.0e-5f) && NearlyEqual(mid.y, 0, 1.0e-5f));

	// A point on the root and on the bone that is not a descendant do not move
	VALIDATE(IsNearlyIdentity(palette[0], 1.0e-6f));
	VALIDATE(IsNearlyIdentity(palette[3], 1.0e-6f));

	// Palettes can be compact: only the tip
	std::vector<int32> tipOnly = { 2 };
	std::vector<Matrix4x4> tipPalette;
	pose.ComputePalette(tipOnly, tipPalette);
	VALIDATE(tipPalette.size() == 1);
	Vec3 tip2 = TransformPosition(tipPalette[0], Vec3{ 2, 0, 0 });
	VALIDATE(NearlyEqual(tip2.x, 1, 1.0e-5f) && NearlyEqual(tip2.y, 1, 1.0e-5f));

	// The bind pose can be restored
	pose.ResetPose();
	pose.ComputePalette(all, palette);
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
	SkeletonPose rotatedPose(ArrayInternal<Geometry::Bone>{ rotated, 3 });
	std::vector<int32> three = { 0, 1, 2 };
	rotatedPose.ComputePalette(three, palette);
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-5f));
	}

	// A parent after its child is rejected
	Geometry::Bone bad[2] = { MakeBone(0, 1, "a", Vec3{ 0,0,0 }), MakeBone(1, -1, "b", Vec3{ 0,0,0 }) };
	bool threw = false;
	try
	{
		SkeletonPose badPose(ArrayInternal<Geometry::Bone>{ bad, 2 });
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);
}

void TestSubModelSkin(const Geometry::ISubModel& subModel)
{
	using namespace Skinning;

	auto bones = subModel.GetBoneArray();
	const auto& lod = subModel.Lod(0);
	auto vertices = lod.GetVertexArray();

	SubModelSkin skin = BuildSubModelSkin(lod, (int32)bones.nElements, 1024);

	VALIDATE(skin.vertexWeights.size() == vertices.nElements);
	VALIDATE(!skin.paletteBones.empty() && skin.paletteBones.size() <= bones.nElements);

	// Ascending and unique
	for (size_t i = 1; i < skin.paletteBones.size(); i++)
	{
		VALIDATE(skin.paletteBones[i] > skin.paletteBones[i - 1]);
	}

	// Palette indices are in range, weights add to 65535, and the heaviest bone of each vertex is in the vertex's influences
	for (size_t i = 0; i < vertices.nElements; i++)
	{
		const SkinWeights4& w = skin.vertexWeights[i];
		VALIDATE((int)w.weight[0] + w.weight[1] + w.weight[2] + w.weight[3] == 65535);

		for (int k = 0; k < 4; k++)
		{
			VALIDATE(w.bone[k] >= 0 && w.bone[k] < (int32)skin.paletteBones.size());
		}

		int32 dollBone = skin.paletteBones[w.bone[0]];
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
		auto tooSmall = BuildSubModelSkin(lod, (int32)bones.nElements, (uint32)skin.paletteBones.size() - 1);
		VALIDATE(tooSmall.paletteBones.empty());
	}
	catch (IException&)
	{
		threw = true;
	}
	VALIDATE(threw);

	// At the bind pose the palette is the identity
	SkeletonPose pose(bones);
	std::vector<Matrix4x4> palette;
	pose.ComputePalette(skin.paletteBones, palette);

	VALIDATE(palette.size() == skin.paletteBones.size());
	for (auto& m : palette)
	{
		VALIDATE(IsNearlyIdentity(m, 1.0e-3f));
	}

	// Rotating one bone changes the palette of that bone and its descendants only
	int32 armBone = subModel.GetBoneIndex("upperarm_l");
	VALIDATE(armBone >= 0);

	pose.SetRotation(armBone, RotationFromEulerDegrees(0, 0, 45));
	pose.ComputePalette(skin.paletteBones, palette);

	size_t nMoved = 0;
	for (size_t i = 0; i < skin.paletteBones.size(); i++)
	{
		int32 bone = skin.paletteBones[i];

		bool isDescendant = false;
		for (int32 b = bone; b >= 0; b = pose.Parent(b))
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

	printf("Sub model %s: palette of %llu bones of %llu. Rotating upperarm_l moved %llu\n", subModel.Name(), (unsigned long long) skin.paletteBones.size(), (unsigned long long) bones.nElements, (unsigned long long) nMoved);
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
	Skinning::SkeletonPose pose(bones);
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

		Vec3 o = pose.BindOrigin((int32)i);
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
	TestRotationFromQuat();
	TestChainPose();

	for (int32 i = 0; i < doll.SubModelCount(); i++)
	{
		TestSubModelSkin(doll.GetSubModel(i));
		ReportSkinDataQuality(doll.GetSubModel(i));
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
		TestSkinning(doll);
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}