#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <vector>

using namespace Rococo::Dolls::Geometry;

namespace Rococo::Dolls::Skinning
{
	SkinWeights4 SelectTopInfluences(const Influence* influences, int32 count)
	{
		struct Entry { int32 bone; int64 weight; };
		Entry entries[Vertex::MAX_INFLUENCES];
		int32 nEntries = 0;

		for (int32 i = 0; i < count && i < Vertex::MAX_INFLUENCES; i++)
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

	struct SubModelSkin : ISubModelSkin
	{
		std::vector<int32> paletteBones;
		std::vector<SkinWeights4> vertexWeights;

		void Free() override
		{
			delete this;
		}

		ArrayInternal<SkinWeights4> VertexWeights() const override
		{
			return { vertexWeights.data(), vertexWeights.size() };
		}

		ArrayInternal<int32> PaletteBones() const override
		{
			return { paletteBones.data(), paletteBones.size() };
		}
	};

	ISubModelSkin* BuildSubModelSkin(const ILod& lod, int32 boneCount, uint32 paletteCapacity)
	{
		if (boneCount <= 0)
		{
			Throw(0, "BuildSubModelSkin: boneCount = %d", boneCount);
		}

		auto vertices = lod.GetVertexArray();

		AutoFree<SubModelSkin> skin = new SubModelSkin();
		skin->vertexWeights.resize(vertices.nElements);

		std::vector<int32> paletteIndex(boneCount, -1);

		for (size_t i = 0; i < vertices.nElements; i++)
		{
			skin->vertexWeights[i] = SelectTopInfluences(vertices.data[i].influences, Vertex::MAX_INFLUENCES);

			for (int k = 0; k < 4; k++)
			{
				int32 bone = skin->vertexWeights[i].bone[k];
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
				paletteIndex[bone] = (int32)skin->paletteBones.size();
				skin->paletteBones.push_back(bone);
			}
		}

		if (skin->paletteBones.size() > paletteCapacity)
		{
			Throw(0, "BuildSubModelSkin: the mesh uses %llu bones, but the palette capacity is %u", (unsigned long long) skin->paletteBones.size(), paletteCapacity);
		}

		for (auto& w : skin->vertexWeights)
		{
			for (int k = 0; k < 4; k++)
			{
				w.bone[k] = paletteIndex[w.bone[k]];
			}
		}

		return skin.Detach();
	}

	// T * R * S. The rotation is normalized, as bone quaternions in a doll file are not guaranteed to have unit length.
	[[nodiscard]] static Matrix4x4 MatrixFromTransform(const Transform& t)
	{
		Quat unitRotation;
		if (!TryNormalize(t.rotation, OUT unitRotation))
		{
			unitRotation = Quat(); // Identity
		}

		Matrix4x4 rotation;
		Matrix4x4::FromQuatAndThenTranspose(unitRotation, OUT rotation);

		return Matrix4x4::Translate(t.translation) * rotation * Matrix4x4::Scale(t.scale.x, t.scale.y, t.scale.z);
	}

	struct SkeletonPose : ISkeletonPose
	{
		std::vector<int32> parents;
		std::vector<Matrix4x4> bindLocal;
		std::vector<Matrix4x4> inverseBindWorld;
		std::vector<Matrix4x4> rotationDelta;
		std::vector<Matrix4x4> localOverride;
		std::vector<uint8> hasLocalOverride;
		std::vector<Matrix4x4> world; // scratch
		std::vector<Vec3> bindOrigins;
		std::vector<Matrix4x4> ikCorrection; // The IK layer, see rococo.dolls.ik.h
		std::vector<uint8> hasIKCorrection;
		int32 ikCorrectionCount = 0;

		SkeletonPose(ArrayInternal<Bone> bones)
		{
			size_t n = bones.nElements;
			parents.resize(n);
			bindLocal.resize(n);
			inverseBindWorld.resize(n);
			rotationDelta.assign(n, Matrix4x4::Identity());
			localOverride.assign(n, Matrix4x4::Identity());
			hasLocalOverride.assign(n, 0);
			world.resize(n);
			bindOrigins.resize(n);
			ikCorrection.assign(n, Matrix4x4::Identity());
			hasIKCorrection.assign(n, 0);

			std::vector<Matrix4x4> bindWorld(n);

			for (size_t i = 0; i < n; i++)
			{
				const Bone& b = bones.data[i];

				if (b.parentBoneId >= (int32)i)
				{
					Throw(0, "SkeletonPose: bone %llu (%s) has parent %d. A parent has to precede its children", (unsigned long long) i, b.boneName, b.parentBoneId);
				}

				parents[i] = b.parentBoneId;
				bindLocal[i] = MatrixFromTransform(b.transform);
				bindWorld[i] = b.parentBoneId >= 0 ? bindWorld[b.parentBoneId] * bindLocal[i] : bindLocal[i];
				bindOrigins[i] = bindWorld[i].GetPosition();

				// A zero determinant has no inverse
				if (!(fabsf(Determinant(bindWorld[i])) > 1.0e-12f))
				{
					Throw(0, "SkeletonPose: the bind pose matrix of bone %llu (%s) is singular", (unsigned long long) i, b.boneName);
				}

				inverseBindWorld[i] = InvertMatrix(bindWorld[i]);
			}
		}

		void Free() override
		{
			delete this;
		}

		int32 BoneCount() const override
		{
			return (int32)parents.size();
		}

		int32 Parent(int32 bone) const override
		{
			return parents[bone];
		}

		Vec3 BindOrigin(int32 bone) const override
		{
			return bindOrigins[bone];
		}

		void ResetPose() override
		{
			rotationDelta.assign(parents.size(), Matrix4x4::Identity());
			hasLocalOverride.assign(parents.size(), 0);
		}

		void ValidateBone(cstr functionName, int32 bone) const
		{
			if (bone < 0 || bone >= BoneCount())
			{
				Throw(0, "SkeletonPose::%s: bone index %d was not in the range 0 to %d", functionName, bone, BoneCount() - 1);
			}
		}

		void SetLocalTransform(int32 bone, const Transform& local) override
		{
			ValidateBone("SetLocalTransform", bone);
			localOverride[bone] = MatrixFromTransform(local);
			hasLocalOverride[bone] = 1;
		}

		void ClearLocalTransform(int32 bone) override
		{
			ValidateBone("ClearLocalTransform", bone);
			hasLocalOverride[bone] = 0;
		}

		void SetRotation(int32 bone, const Matrix4x4& rotation) override
		{
			if (bone < 0 || bone >= BoneCount())
			{
				Throw(0, "SkeletonPose::SetRotation: bone index %d was not in the range 0 to %d", bone, BoneCount() - 1);
			}
			rotationDelta[bone] = rotation;
		}

		// The local transform with the IK correction
		[[nodiscard]] Matrix4x4 PosedLocal(size_t i) const
		{
			Matrix4x4 local = (hasLocalOverride[i] ? localOverride[i] : bindLocal[i]) * rotationDelta[i];
			return hasIKCorrection[i] ? local * ikCorrection[i] : local;
		}

		void ComputePalette(ArrayInternal<int32> paletteBones, Matrix4x4* palette) override
		{
			for (size_t i = 0; i < parents.size(); i++)
			{
				Matrix4x4 local = PosedLocal(i);
				world[i] = parents[i] >= 0 ? world[parents[i]] * local : local;
			}

			for (size_t i = 0; i < paletteBones.nElements; i++)
			{
				int32 bone = paletteBones.data[i];
				if (bone < 0 || bone >= BoneCount())
				{
					Throw(0, "SkeletonPose::ComputePalette: palette entry %llu had bone index %d", (unsigned long long) i, bone);
				}
				palette[i] = world[bone] * inverseBindWorld[bone];
			}
		}

		Matrix4x4 GetBoneWorld(int32 bone) const override
		{
			ValidateBone("GetBoneWorld", bone);

			// world(bone) = local(root) * ... * local(parent) * local(bone). The chain is walked from the bone to the root, so each local transform is put in front of what has been built so far
			// This does not touch the scratch world array of ComputePalette, so it is const, and costs one product per ancestor
			Matrix4x4 result = Matrix4x4::Identity();
			for (int32 i = bone; i >= 0; i = parents[i])
			{
				result = PosedLocal(i) * result;
			}

			return result;
		}

		Matrix4x4 GetBoneLocal(int32 bone) const override
		{
			ValidateBone("GetBoneLocal", bone);
			return (hasLocalOverride[bone] ? localOverride[bone] : bindLocal[bone]) * rotationDelta[bone];
		}

		void SetIKCorrection(int32 bone, const Matrix4x4& correction) override
		{
			ValidateBone("SetIKCorrection", bone);
			if (!hasIKCorrection[bone])
			{
				hasIKCorrection[bone] = 1;
				ikCorrectionCount++;
			}
			ikCorrection[bone] = correction;
		}

		bool TryGetIKCorrection(int32 bone, OUT Matrix4x4& correction) const override
		{
			ValidateBone("TryGetIKCorrection", bone);
			correction = hasIKCorrection[bone] ? ikCorrection[bone] : Matrix4x4::Identity();
			return hasIKCorrection[bone] != 0;
		}

		void ClearIKCorrections() override
		{
			if (ikCorrectionCount > 0)
			{
				hasIKCorrection.assign(parents.size(), 0);
				ikCorrectionCount = 0;
			}
		}

		bool HasIKCorrections() const override
		{
			return ikCorrectionCount > 0;
		}
	};

	ISkeletonPose* CreateSkeletonPose(ArrayInternal<Bone> bones)
	{
		return new SkeletonPose(bones);
	}
}