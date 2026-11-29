#pragma once
#include <rococo.dolls.h>
#include <rococo.maths.h>
#include <math.h>
#include <vector>

// Skinning support for dolls. This is header only, free of any renderer dependencies, and covered by rococo.dolls.test
//
// Conventions:
//  - Doll bone transforms are in Rococo space: metres, right handed, Z up.
//  - Geometry::Transform::rotation is a unit quaternion (v.x, v.y, v.z, s) that rotates column vectors: v' = R v. A zero length quaternion is treated as identity.
//  - A bone's local matrix is T * R * S, and the world matrix of a bone is the world matrix of its parent times its local matrix.
//  - The skinning matrix of a bone, as put in the renderer's bone palette, is world(bone) * inverse(bindWorld(bone)).
//    At the bind pose that is the identity, and a vertex in bind pose model space is posed by: v' = sum( weight[i] * skin[bone[i]] * v ).

namespace Rococo::Dolls::Skinning
{
	[[nodiscard]] inline Matrix4x4 MakeIdentity()
	{
		return Matrix4x4{ Vec4{1,0,0,0}, Vec4{0,1,0,0}, Vec4{0,0,1,0}, Vec4{0,0,0,1} };
	}

	[[nodiscard]] inline Matrix4x4 Multiply(const Matrix4x4& a, const Matrix4x4& b)
	{
		const Vec4* ar[4] = { &a.row0, &a.row1, &a.row2, &a.row3 };
		const Vec4* br[4] = { &b.row0, &b.row1, &b.row2, &b.row3 };

		float r[4][4];
		for (int i = 0; i < 4; i++)
		{
			const float ai[4] = { ar[i]->x, ar[i]->y, ar[i]->z, ar[i]->w };
			for (int j = 0; j < 4; j++)
			{
				float bj[4] = { (&br[0]->x)[j], (&br[1]->x)[j], (&br[2]->x)[j], (&br[3]->x)[j] };
				r[i][j] = ai[0] * bj[0] + ai[1] * bj[1] + ai[2] * bj[2] + ai[3] * bj[3];
			}
		}

		return Matrix4x4{ Vec4{r[0][0], r[0][1], r[0][2], r[0][3]}, Vec4{r[1][0], r[1][1], r[1][2], r[1][3]}, Vec4{r[2][0], r[2][1], r[2][2], r[2][3]}, Vec4{r[3][0], r[3][1], r[3][2], r[3][3]} };
	}

	[[nodiscard]] inline Vec3 TransformPosition(const Matrix4x4& m, const Vec3& p)
	{
		return Vec3{ m.row0.x * p.x + m.row0.y * p.y + m.row0.z * p.z + m.row0.w,
					 m.row1.x * p.x + m.row1.y * p.y + m.row1.z * p.z + m.row1.w,
					 m.row2.x * p.x + m.row2.y * p.y + m.row2.z * p.z + m.row2.w };
	}

	// Rotation matrix for a quaternion. The quaternion is normalized first.
	[[nodiscard]] inline Matrix4x4 RotationFromQuat(const Quat& q)
	{
		float lengthSq = q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
		if (!(lengthSq > 1.0e-12f))
		{
			return MakeIdentity();
		}

		float inv = 1.0f / sqrtf(lengthSq);
		float x = q.v.x * inv, y = q.v.y * inv, z = q.v.z * inv, w = q.s * inv;

		return Matrix4x4
		{
			Vec4{ 1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),     0 },
			Vec4{ 2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),     0 },
			Vec4{ 2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y), 0 },
			Vec4{ 0, 0, 0, 1 }
		};
	}

	// Rotation by degrees about X, then Y, then Z (so the matrix is Rz * Ry * Rx). Right handed, anticlockwise looking down the axis towards the origin
	[[nodiscard]] inline Matrix4x4 RotationFromEulerDegrees(float xDegrees, float yDegrees, float zDegrees)
	{
		const float toRadians = 3.14159265358979f / 180.0f;
		float cx = cosf(xDegrees * toRadians), sx = sinf(xDegrees * toRadians);
		float cy = cosf(yDegrees * toRadians), sy = sinf(yDegrees * toRadians);
		float cz = cosf(zDegrees * toRadians), sz = sinf(zDegrees * toRadians);

		Matrix4x4 rx{ Vec4{1,0,0,0}, Vec4{0,cx,-sx,0}, Vec4{0,sx,cx,0}, Vec4{0,0,0,1} };
		Matrix4x4 ry{ Vec4{cy,0,sy,0}, Vec4{0,1,0,0}, Vec4{-sy,0,cy,0}, Vec4{0,0,0,1} };
		Matrix4x4 rz{ Vec4{cz,-sz,0,0}, Vec4{sz,cz,0,0}, Vec4{0,0,1,0}, Vec4{0,0,0,1} };
		return Multiply(rz, Multiply(ry, rx));
	}

	// T * R * S
	[[nodiscard]] inline Matrix4x4 MatrixFromTransform(const Geometry::Transform& t)
	{
		Matrix4x4 m = RotationFromQuat(t.rotation);

		m.row0.x *= t.scale.x; m.row1.x *= t.scale.x; m.row2.x *= t.scale.x;
		m.row0.y *= t.scale.y; m.row1.y *= t.scale.y; m.row2.y *= t.scale.y;
		m.row0.z *= t.scale.z; m.row1.z *= t.scale.z; m.row2.z *= t.scale.z;

		m.row0.w = t.translation.x;
		m.row1.w = t.translation.y;
		m.row2.w = t.translation.z;
		return m;
	}

	// Inverse of a matrix with a bottom row of 0 0 0 1. Returns false if the 3x3 part is singular.
	[[nodiscard]] inline bool TryInvertAffine(const Matrix4x4& m, Matrix4x4& inverse)
	{
		float a = m.row0.x, b = m.row0.y, c = m.row0.z;
		float d = m.row1.x, e = m.row1.y, f = m.row1.z;
		float g = m.row2.x, h = m.row2.y, i = m.row2.z;

		float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
		float det = a * A + b * B + c * C;

		if (!(fabsf(det) > 1.0e-12f))
		{
			return false;
		}

		float k = 1.0f / det;
		float r00 = A * k,                r01 = -(b * i - c * h) * k, r02 = (b * f - c * e) * k;
		float r10 = B * k,                r11 = (a * i - c * g) * k,  r12 = -(a * f - c * d) * k;
		float r20 = C * k,                r21 = -(a * h - b * g) * k, r22 = (a * e - b * d) * k;

		float tx = m.row0.w, ty = m.row1.w, tz = m.row2.w;

		inverse = Matrix4x4
		{
			Vec4{ r00, r01, r02, -(r00 * tx + r01 * ty + r02 * tz) },
			Vec4{ r10, r11, r12, -(r10 * tx + r11 * ty + r12 * tz) },
			Vec4{ r20, r21, r22, -(r20 * tx + r21 * ty + r22 * tz) },
			Vec4{ 0, 0, 0, 1 }
		};
		return true;
	}

	// Four bone influences of a vertex. Weights are unorm16 and add to 65535. Unused influences have a zero weight.
	struct SkinWeights4
	{
		int32 bone[4];
		uint16 weight[4];
	};

	// Chooses the four heaviest influences and renormalizes them to add to 65535.
	// Influences on the same bone are merged. Zero weights are ignored. Ties are won by the lower bone index.
	// A vertex with no weight at all is given full weight on bone 0.
	// Unused slots have weight 0 and the bone index of the heaviest influence, so the index is always valid.
	[[nodiscard]] inline SkinWeights4 SelectTopInfluences(const Geometry::Influence* influences, int32 count)
	{
		struct Entry { int32 bone; int64 weight; };
		Entry entries[Geometry::Vertex::MAX_INFLUENCES];
		int32 nEntries = 0;

		for (int32 i = 0; i < count && i < Geometry::Vertex::MAX_INFLUENCES; i++)
		{
			if (influences[i].weight <= 0)
			{
				continue;
			}

			bool merged = false;
			for (int32 j = 0; j < nEntries; j++)
			{
				if (entries[j].bone == influences[i].boneId)
				{
					entries[j].weight += influences[i].weight;
					merged = true;
					break;
				}
			}

			if (!merged)
			{
				entries[nEntries++] = { influences[i].boneId, influences[i].weight };
			}
		}

		// Insertion sort, heaviest first
		for (int32 i = 1; i < nEntries; i++)
		{
			Entry e = entries[i];
			int32 j = i - 1;
			while (j >= 0 && (entries[j].weight < e.weight || (entries[j].weight == e.weight && entries[j].bone > e.bone)))
			{
				entries[j + 1] = entries[j];
				j--;
			}
			entries[j + 1] = e;
		}

		SkinWeights4 result = { { 0,0,0,0 }, { 0,0,0,0 } };

		if (nEntries == 0)
		{
			result.weight[0] = 65535;
			return result;
		}

		int32 nKept = nEntries < 4 ? nEntries : 4;

		int64 total = 0;
		for (int32 i = 0; i < nKept; i++)
		{
			total += entries[i].weight;
		}

		int32 assigned = 0;
		for (int32 i = 0; i < nKept; i++)
		{
			result.bone[i] = entries[i].bone;
			result.weight[i] = (uint16)((entries[i].weight * 65535) / total);
			assigned += result.weight[i];
		}

		// Truncation loses a few units. Give them to the heaviest influence, so that the total is exactly 65535
		result.weight[0] = (uint16)(result.weight[0] + (65535 - assigned));

		for (int32 i = nKept; i < 4; i++)
		{
			result.bone[i] = result.bone[0];
		}

		return result;
	}

	// The skin of one LOD of a sub model.
	struct SubModelSkin
	{
		// paletteBones[i] is the doll bone index of palette entry i. The entries are the bones used by the LOD, in ascending bone index order
		std::vector<int32> paletteBones;

		// One entry per vertex of the LOD. The bone indices are palette indices, not doll bone indices.
		std::vector<SkinWeights4> vertexWeights;
	};

	// Selects the top four influences of every vertex, and maps the bones they use to a compact palette. 
	// A character with several hundred bones typically has vertices influenced by fewer than all of them, and the palette is sized to what the mesh uses.
	// Throws if the palette would be larger than paletteCapacity
	[[nodiscard]] inline SubModelSkin BuildSubModelSkin(const Geometry::ILod& lod, int32 boneCount, uint32 paletteCapacity)
	{
		if (boneCount <= 0)
		{
			Throw(0, "BuildSubModelSkin: boneCount = %d", boneCount);
		}

		auto vertices = lod.GetVertexArray();

		SubModelSkin skin;
		skin.vertexWeights.resize(vertices.nElements);

		std::vector<int32> paletteIndex(boneCount, -1);

		for (size_t i = 0; i < vertices.nElements; i++)
		{
			skin.vertexWeights[i] = SelectTopInfluences(vertices.data[i].influences, Geometry::Vertex::MAX_INFLUENCES);

			for (int k = 0; k < 4; k++)
			{
				int32 bone = skin.vertexWeights[i].bone[k];
				if (bone < 0 || bone >= boneCount)
				{
					Throw(0, "BuildSubModelSkin: vertex %llu had bone index %d. Bone count is %d", (unsigned long long) i, bone, boneCount);
				}
				paletteIndex[bone] = 0;
			}
		}

		for (int32 bone = 0; bone < boneCount; bone++)
		{
			if (paletteIndex[bone] == 0)
			{
				paletteIndex[bone] = (int32)skin.paletteBones.size();
				skin.paletteBones.push_back(bone);
			}
		}

		if (skin.paletteBones.size() > paletteCapacity)
		{
			Throw(0, "BuildSubModelSkin: the mesh uses %llu bones, but the palette capacity is %u", (unsigned long long) skin.paletteBones.size(), paletteCapacity);
		}

		for (auto& w : skin.vertexWeights)
		{
			for (int k = 0; k < 4; k++)
			{
				w.bone[k] = paletteIndex[w.bone[k]];
			}
		}

		return skin;
	}

	// The pose of a skeleton. Initially it is the bind pose, and each bone can be given a rotation relative to its bind pose, which is applied in the bone's own space about the bone's origin.
	class SkeletonPose
	{
		std::vector<int32> parents;
		std::vector<Matrix4x4> bindLocal;
		std::vector<Matrix4x4> inverseBindWorld;
		std::vector<Matrix4x4> rotationDelta;
		std::vector<Matrix4x4> world; // scratch
		std::vector<Vec3> bindOrigins;

	public:
		// Bones must be in the order of the doll: a parent is always before its children.
		explicit SkeletonPose(ArrayInternal<Geometry::Bone> bones)
		{
			size_t n = bones.nElements;
			parents.resize(n);
			bindLocal.resize(n);
			inverseBindWorld.resize(n);
			rotationDelta.assign(n, MakeIdentity());
			world.resize(n);
			bindOrigins.resize(n);

			std::vector<Matrix4x4> bindWorld(n);

			for (size_t i = 0; i < n; i++)
			{
				const Geometry::Bone& b = bones.data[i];

				if (b.parentBoneId >= (int32)i)
				{
					Throw(0, "SkeletonPose: bone %llu (%s) has parent %d. A parent has to precede its children", (unsigned long long) i, b.boneName, b.parentBoneId);
				}

				parents[i] = b.parentBoneId;
				bindLocal[i] = MatrixFromTransform(b.transform);
				bindWorld[i] = b.parentBoneId >= 0 ? Multiply(bindWorld[b.parentBoneId], bindLocal[i]) : bindLocal[i];

				bindOrigins[i] = Vec3{ bindWorld[i].row0.w, bindWorld[i].row1.w, bindWorld[i].row2.w };

				if (!TryInvertAffine(bindWorld[i], inverseBindWorld[i]))
				{
					Throw(0, "SkeletonPose: the bind pose matrix of bone %llu (%s) is singular", (unsigned long long) i, b.boneName);
				}
			}
		}

		[[nodiscard]] int32 BoneCount() const { return (int32) parents.size(); }
		[[nodiscard]] int32 Parent(int32 bone) const { return parents[bone]; }

		// The position of the bone's origin in the bind pose, in doll model space. This is the pivot for rotations of the bone.
		[[nodiscard]] Vec3 BindOrigin(int32 bone) const { return bindOrigins[bone]; }

		void ResetPose()
		{
			rotationDelta.assign(parents.size(), MakeIdentity());
		}

		// Sets a rotation relative to the bone's bind pose rotation. 
		void SetRotation(int32 bone, const Matrix4x4& rotation)
		{
			if (bone < 0 || bone >= BoneCount())
			{
				Throw(0, "SkeletonPose::SetRotation: bone index %d was not in the range 0 to %d", bone, BoneCount() - 1);
			}
			rotationDelta[bone] = rotation;
		}

		// Fills the palette with world(bone) * inverse(bindWorld(bone)) for each bone in paletteBones
		void ComputePalette(const std::vector<int32>& paletteBones, std::vector<Matrix4x4>& palette)
		{
			for (size_t i = 0; i < parents.size(); i++)
			{
				Matrix4x4 local = Multiply(bindLocal[i], rotationDelta[i]);
				world[i] = parents[i] >= 0 ? Multiply(world[parents[i]], local) : local;
			}

			palette.resize(paletteBones.size());
			for (size_t i = 0; i < paletteBones.size(); i++)
			{
				int32 bone = paletteBones[i];
				if (bone < 0 || bone >= BoneCount())
				{
					Throw(0, "SkeletonPose::ComputePalette: palette entry %llu had bone index %d", (unsigned long long) i, bone);
				}
				palette[i] = Multiply(world[bone], inverseBindWorld[bone]);
			}
		}
	};
}