#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <vector>
#include <ctype.h>

using namespace Rococo::Dolls::Geometry;

namespace Rococo::Dolls::Skinning
{
	SkinWeights4 SelectTopInfluences(const Influence* influences, int32 count)
	{
		return SelectTopInfluences(influences, count, ArrayInternal<int32>{ nullptr, 0 });
	}

	SkinWeights4 SelectTopInfluences(const Influence* influences, int32 count, ArrayInternal<int32> foldTargets)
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

			int32 bone = influences[i].boneId;
			if (bone >= 0 && (size_t)bone < foldTargets.nElements)
			{
				bone = foldTargets.data[bone];
			}

			bool merged = false;
			for (int32 j = 0; j < nEntries; j++)
			{
				if (entries[j].bone == bone)
				{
					entries[j].weight += influences[i].weight;
					merged = true;
					break;
				}
			}

			if (!merged)
			{
				entries[nEntries++] = { bone, influences[i].weight };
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

	// True if the name matches the pattern, in which * matches any run of characters, ignoring case
	[[nodiscard]] static bool MatchesPattern(cstr name, const char* pattern, size_t patternLength)
	{
		size_t n = 0, p = 0;
		size_t starP = (size_t)-1, starN = 0;

		while (name[n] != 0)
		{
			if (p < patternLength && pattern[p] == '*')
			{
				starP = p++;
				starN = n;
			}
			else if (p < patternLength && tolower((unsigned char)pattern[p]) == tolower((unsigned char)name[n]))
			{
				p++;
				n++;
			}
			else if (starP != (size_t)-1)
			{
				// Let the last star take one more character and try again from there
				p = starP + 1;
				n = ++starN;
			}
			else
			{
				return false;
			}
		}

		while (p < patternLength && pattern[p] == '*')
		{
			p++;
		}

		return p == patternLength;
	}

	[[nodiscard]] static bool IsPatternSeparator(char c)
	{
		return c == ' ' || c == ',' || c == '\t' || c == '\r' || c == '\n';
	}

	int32 MapSkinFolds(ArrayInternal<Bone> bones, cstr helperPatterns, int32* foldTargets, int32 capacity)
	{
		if (capacity < (int32)bones.nElements || (bones.nElements > 0 && !foldTargets))
		{
			Throw(0, "MapSkinFolds: the map has room for %d bones, but the skeleton has %llu", capacity, (unsigned long long) bones.nElements);
		}

		struct Pattern { const char* text; size_t length; };
		std::vector<Pattern> patterns;

		for (const char* s = helperPatterns ? helperPatterns : ""; *s != 0; )
		{
			if (IsPatternSeparator(*s))
			{
				s++;
				continue;
			}

			const char* start = s;
			while (*s != 0 && !IsPatternSeparator(*s))
			{
				s++;
			}
			patterns.push_back({ start, (size_t)(s - start) });
		}

		std::vector<uint8> isHelper(bones.nElements, 0);

		for (const Pattern& pattern : patterns)
		{
			int32 matches = 0;
			for (size_t i = 0; i < bones.nElements; i++)
			{
				cstr name = bones.data[i].boneName;
				if (name && MatchesPattern(name, pattern.text, pattern.length))
				{
					isHelper[i] = 1;
					matches++;
				}
			}

			if (matches == 0)
			{
				Throw(0, "MapSkinFolds: the helper pattern '%.*s' matched no bone", (int)pattern.length, pattern.text);
			}
		}

		int32 folded = 0;
		for (size_t i = 0; i < bones.nElements; i++)
		{
			int32 target = (int32)i;
			while (target >= 0 && isHelper[target])
			{
				int32 parent = bones.data[target].parentBoneId;
				if (parent >= target)
				{
					Throw(0, "MapSkinFolds: bone %d (%s) has parent %d. A parent has to precede its children", target, bones.data[target].boneName, parent);
				}
				target = parent;
			}

			if (target < 0)
			{
				Throw(0, "MapSkinFolds: bone %llu (%s) matches a helper pattern, but neither it nor any of its ancestors is a bone that can take its weight", (unsigned long long) i, bones.data[i].boneName);
			}

			foldTargets[i] = target;
			if (target != (int32)i)
			{
				folded++;
			}
		}

		return folded;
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
		return BuildSubModelSkin(lod, boneCount, paletteCapacity, ArrayInternal<int32>{ nullptr, 0 });
	}

	ISubModelSkin* BuildSubModelSkin(const ILod& lod, int32 boneCount, uint32 paletteCapacity, ArrayInternal<int32> foldTargets)
	{
		if (boneCount <= 0)
		{
			Throw(0, "BuildSubModelSkin: boneCount = %d", boneCount);
		}

		if (foldTargets.nElements > 0)
		{
			if (foldTargets.nElements != (size_t)boneCount)
			{
				Throw(0, "BuildSubModelSkin: there are %llu fold targets, but the bone count is %d", (unsigned long long) foldTargets.nElements, boneCount);
			}

			for (int32 bone = 0; bone < boneCount; bone++)
			{
				if (foldTargets.data[bone] < 0 || foldTargets.data[bone] >= boneCount)
				{
					Throw(0, "BuildSubModelSkin: bone %d folds into %d, which is not a bone index", bone, foldTargets.data[bone]);
				}
			}
		}

		auto vertices = lod.GetVertexArray();

		AutoFree<SubModelSkin> skin = new SubModelSkin();
		skin->vertexWeights.resize(vertices.nElements);

		std::vector<int32> paletteIndex(boneCount, -1);

		for (size_t i = 0; i < vertices.nElements; i++)
		{
			skin->vertexWeights[i] = SelectTopInfluences(vertices.data[i].influences, Vertex::MAX_INFLUENCES, foldTargets);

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
		std::vector<Matrix4x4> bindWorld;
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
			bindWorld.resize(n);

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

		Matrix4x4 GetBindWorld(int32 bone) const override
		{
			ValidateBone("GetBindWorld", bone);
			return bindWorld[bone];
		}

		Matrix4x4 GetSkinMatrix(int32 bone) const override
		{
			ValidateBone("GetSkinMatrix", bone);
			return GetBoneWorld(bone) * inverseBindWorld[bone];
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