#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The core of the doll rig: the skeleton, the bind pose, the scratch of a solve and the bone routines every component uses. See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	// The core of the doll rig: the skeleton, the bind pose and the scratch of a solve. Declared to the rest of the rig only as IRigCore
	struct RigCore final : IRigCore
	{
		std::vector<int32> parents;
		Matrix4x4 lastModel = Matrix4x4::Identity(); // The model matrix of the last solve, for GetHandContactStatus
		std::vector<HString> names;
		std::vector<Matrix4x4> bindWorld;
		std::vector<Vec3> localForward; // The model forward at the bind pose, in each bone's space

		// Scratch of a solve
		std::vector<Matrix4x4> locals;
		std::vector<Matrix4x4> corrections;
		std::vector<Matrix4x4> world;
		std::vector<uint8> dirty;
		std::vector<uint8> touched;

		Vec3 modelForward{ 0, 1, 0 };
		bool isForwardExplicit = false; // True once SetModelForward has been called, after which the bones no longer guess the forward

		std::vector<int32> subtreeSize; // The number of descendants of each bone

		RigReport report{};

		mutable std::vector<BoneIndex> parsedBones; // The bones of the last ParseBoneList

		// The components the forward is guessed from, set by the master once they are made
		const IRigFeetQuery* feet = nullptr;
		const IRigLookAtQuery* lookAt = nullptr;

		explicit RigCore(ArrayInternal<Bone> bones);

		void Free() override
		{
			delete this;
		}

		void ConnectForwardSources(const IRigFeetQuery& feetQuery, const IRigLookAtQuery& lookAtQuery) override
		{
			feet = &feetQuery;
			lookAt = &lookAtQuery;
		}

		[[nodiscard]] int32 BoneCount() const override;
		[[nodiscard]] BoneIndex FindBone(cstr name) const override;
		[[nodiscard]] cstr BoneName(BoneIndex bone) const override;
		[[nodiscard]] int32 ParentIndex(BoneIndex bone) const override;
		[[nodiscard]] bool IsDescendant(BoneIndex bone, BoneIndex ancestor) const override;
		[[nodiscard]] bool IsChain(BoneChain2 chain) const;
		[[nodiscard]] Vec3 BindOrigin(BoneIndex b) const override;
		[[nodiscard]] Matrix4x4 BindWorld(BoneIndex bone) const override;
		[[nodiscard]] Matrix4x4 World(BoneIndex bone) const override;
		[[nodiscard]] Vec3 ModelForward() const override;
		void SetModelForward(cr_vec3 forward) override;
		[[nodiscard]] Matrix4x4 LastModel() const override;
		void SetLastModel(cr_m4x4 model) override;
		[[nodiscard]] RigReport Report() const override;
		void SetReport(const RigReport& newReport) override;
		[[nodiscard]] Vec3 GuessForward() const;
		void UpdateGuessedForward() override;
		void ComputeLocalForwards();
		[[nodiscard]] int32 ParseBoneList(cstr functionName, cstr list) const override;
		[[nodiscard]] BoneIndex ParsedBone(int32 index) const override;
		[[nodiscard]] BoneChain2 ParseChain2(cstr functionName, cstr list) const override;
		[[nodiscard]] int32 ChildCount(BoneIndex bone) const override;
		[[nodiscard]] BoneIndex Child(BoneIndex bone, int32 index) const override;
		[[nodiscard]] BoneIndex MainChild(BoneIndex bone) const override;
		[[nodiscard]] bool TryGetBindBendAxis(const BoneIndex* chain, int32 count, OUT Vec3& unitAxis) const override;
		[[nodiscard]] BoneIndex BallOf(BoneIndex end) const override;
		[[nodiscard]] Matrix4x4 PoseWorld(const ISkeletonPose& pose, int32 bone) const override;
		void RecomputeFrom(int32 bone);
		void SetBoneWorld(BoneIndex bone, cr_m4x4 newWorld) override;
		void RotateBone(BoneIndex bone, cr_m4x4 rotation) override;
		void TranslateBone(BoneIndex bone, cr_vec3 delta) override;
		[[nodiscard]] Vec3 Position(BoneIndex bone) const override;
		[[nodiscard]] Vec3 Forward(BoneIndex bone) const override;
		bool SolveChain(BoneChain2 chain, cr_vec3 target, cr_vec3 pole) override;
		[[nodiscard]] Vec3 DefaultPole(BoneChain2 chain) const override;
		void TurnBones(const BoneIndex* chain, int32 count, float pitch, float roll, float yaw) override;
		void BeginSolve(const ISkeletonPose& pose) override;
		void EndSolve(ISkeletonPose& pose) override;
	};

	RigCore::RigCore(ArrayInternal<Bone> bones)
	{
		size_t n = bones.nElements;
		if (n == 0)
		{
			Throw(0, "CreateDollRig: the skeleton has no bones");
		}

		parents.resize(n);
		names.resize(n);
		bindWorld.resize(n);
		localForward.resize(n);
		locals.resize(n);
		corrections.resize(n);
		world.resize(n);
		dirty.assign(n, 0);
		touched.assign(n, 0);
		subtreeSize.assign(n, 0);

		for (size_t i = 0; i < n; i++)
		{
			const Bone& b = bones.data[i];
			if (b.parentBoneId >= (int32)i)
			{
				Throw(0, "CreateDollRig: bone %llu (%s) has parent %d. A parent has to precede its children", (unsigned long long) i, b.boneName, b.parentBoneId);
			}

			parents[i] = b.parentBoneId;
			names[i] = b.boneName ? b.boneName : "";

			Quat unitRotation;
			if (!TryNormalize(b.transform.rotation, OUT unitRotation))
			{
				unitRotation = Quat();
			}

			Matrix4x4 rotation;
			Matrix4x4::FromQuatAndThenTranspose(unitRotation, OUT rotation);
			Matrix4x4 local = Matrix4x4::Translate(b.transform.translation) * rotation * Matrix4x4::Scale(b.transform.scale.x, b.transform.scale.y, b.transform.scale.z);
			bindWorld[i] = b.parentBoneId >= 0 ? bindWorld[b.parentBoneId] * local : local;
		}

		for (size_t i = n; i-- > 1; )
		{
			if (parents[i] >= 0)
			{
				subtreeSize[parents[i]] += subtreeSize[i] + 1;
			}
		}

		// The rig knows no bone names: the look-at bones, the legs and the limbs are given by the caller (SetLookAtBones, SetFootBones, SetLimbTarget), so any skeleton can be rigged.
		// Until then the forward is +Y, and once bones are given it is guessed from them, unless SetModelForward has set it
		ComputeLocalForwards();
	}

	[[nodiscard]] BoneIndex RigCore::FindBone(cstr name) const
	{
		for (size_t i = 0; i < names.size(); i++)
		{
			if (EqI(names[i], name))
			{
				return BoneIndex((int32)i);
			}
		}
		return BoneIndex::Invalid();
	}

	// True if the bone is the ancestor or a descendant of it
	[[nodiscard]] bool RigCore::IsDescendant(BoneIndex bone, BoneIndex ancestor) const
	{
		for (int32 i = parents[bone.value]; i >= 0; i = parents[i])
		{
			if (i == ancestor.value)
			{
				return true;
			}
		}
		return false;
	}

	[[nodiscard]] bool RigCore::IsChain(BoneChain2 chain) const
	{
		return IsDescendant(chain.mid, chain.root) && IsDescendant(chain.end, chain.mid);
	}

	[[nodiscard]] Vec3 RigCore::BindOrigin(BoneIndex b) const
	{
		return bindWorld[b.value].GetPosition();
	}

	// The forward guessed from the bones the caller gave: from the end bone of each leg (the ankle) to the mean of its children (such as the ball of the foot), or else from the last bone of the look-at chain (the head) to the eyes, or else +Y
	[[nodiscard]] Vec3 RigCore::GuessForward() const
	{
		Vec3 sum{ 0, 0, 0 };
		if (feet->Pelvis())
		{
			for (int32 k = 0; k < LEG_COUNT; k++)
			{
				Vec3 childSum{ 0, 0, 0 };
				int32 nChildren = 0;
				BoneChain2 leg = feet->Leg(k);
				for (size_t i = (size_t)leg.end.value + 1; i < parents.size(); i++)
				{
					if (parents[i] == leg.end.value)
					{
						childSum += BindOrigin(BoneIndex((int32)i));
						nChildren++;
					}
				}

				if (nChildren > 0)
				{
					sum += Horizontal(childSum * (1.0f / (float)nChildren) - BindOrigin(leg.end));
				}
			}
		}

		Vec3 forward;
		if (TryNormalize(sum, OUT forward, TINY))
		{
			return forward;
		}

		if (lookAt->LookChainCount() > 0 && lookAt->EyeBoneCount() > 0)
		{
			BoneIndex head = lookAt->LookChainBone(lookAt->LookChainCount() - 1);
			Vec3 eyeSum{ 0,0,0 };
			for (int32 k = 0; k < lookAt->EyeBoneCount(); k++) eyeSum += BindOrigin(lookAt->EyeBone(k)) - BindOrigin(head);
			if (TryNormalize(Horizontal(eyeSum), OUT forward, TINY))
			{
				return forward;
			}
		}

		return Vec3{ 0, 1, 0 };
	}

	// Called when the bones change: the forward follows the bones unless the caller set it
	void RigCore::UpdateGuessedForward()
	{
		if (!isForwardExplicit)
		{
			modelForward = GuessForward();
			ComputeLocalForwards();
		}
	}

	void RigCore::ComputeLocalForwards()
	{
		for (size_t i = 0; i < bindWorld.size(); i++)
		{
			// Bind rotations are orthonormal, so the inverse is the transpose
			Matrix4x4 inverseRotation = TransposeMatrix(GetRotationPart(bindWorld[i]));
			Vec3 local = TransformDirection(inverseRotation, modelForward);
			localForward[i] = NormalizeOr(local, Vec3{ 0, 1, 0 }, TINY);
		}
	}

	// Parses "a b c" or "a,b,c" into bones. Throws on unknown names
	[[nodiscard]] int32 RigCore::ParseBoneList(cstr functionName, cstr list) const
	{
		std::vector<BoneIndex>& result = parsedBones;
		result.clear();
		if (list == nullptr) return 0;

		char name[128];
		cstr p = list;
		while (*p)
		{
			while (*p == ' ' || *p == ',' || *p == '\t') p++;
			if (!*p) break;

			size_t len = 0;
			while (p[len] && p[len] != ' ' && p[len] != ',' && p[len] != '\t') len++;
			if (len >= sizeof(name))
			{
				Throw(0, "%s: a bone name in '%s' was too long", functionName, list);
			}

			memcpy(name, p, len);
			name[len] = 0;
			p += len;

			BoneIndex b = FindBone(name);
			if (!b)
			{
				Throw(0, "%s: the skeleton has no bone '%s'", functionName, name);
			}
			result.push_back(b);
		}
		return (int32)result.size();
	}

	[[nodiscard]] BoneChain2 RigCore::ParseChain2(cstr functionName, cstr list) const
	{
		int32 nBones = ParseBoneList(functionName, list);
		UNUSED(nBones);

		const std::vector<BoneIndex>& bones = parsedBones;
		if (bones.size() != 3)
		{
			Throw(0, "%s: '%s' has to name three bones, root, middle and end, such as \"thigh_l calf_l foot_l\"", functionName, list);
		}

		BoneChain2 chain{ bones[0], bones[1], bones[2] };
		if (!IsChain(chain))
		{
			Throw(0, "%s: in '%s' each bone has to be a descendant of the one before it", functionName, list);
		}
		return chain;
	}

	// The bones directly under the bone, in index order
	[[nodiscard]] int32 RigCore::ChildCount(BoneIndex bone) const
	{
		int32 count = 0;
		for (int32 i = bone.value + 1; i < (int32)parents.size(); i++)
		{
			if (parents[i] == bone.value)
			{
				count++;
			}
		}
		return count;
	}

	[[nodiscard]] BoneIndex RigCore::Child(BoneIndex bone, int32 index) const
	{
		int32 count = 0;
		for (int32 i = bone.value + 1; i < (int32)parents.size(); i++)
		{
			if (parents[i] == bone.value)
			{
				if (count == index)
				{
					return BoneIndex(i);
				}
				count++;
			}
		}
		return BoneIndex::Invalid();
	}

	// The child with the most descendants, so a finger chain goes on down the finger rather than into a helper bone such as a bulge corrective. Invalid if there are no children
	[[nodiscard]] BoneIndex RigCore::MainChild(BoneIndex bone) const
	{
		BoneIndex best = BoneIndex::Invalid();
		for (int32 i = bone.value + 1; i < (int32)parents.size(); i++)
		{
			if (parents[i] == bone.value && (!best || subtreeSize[i] > subtreeSize[best.value]))
			{
				best = BoneIndex(i);
			}
		}
		return best;
	}

	// The sum of Cross(b - a, c - b) over consecutive bind positions a, b, c of the bones, the bend axis of a chain weighted by its bone lengths. False if the chain is straight to within about two degrees, or has fewer than three bones
	[[nodiscard]] bool RigCore::TryGetBindBendAxis(const BoneIndex* chain, int32 count, OUT Vec3& unitAxis) const
	{
		Vec3 sum{ 0, 0, 0 };
		float scale = 0;
		for (int32 i = 0; i + 2 < count; i++)
		{
			Vec3 s1 = BindOrigin(chain[i + 1]) - BindOrigin(chain[i]);
			Vec3 s2 = BindOrigin(chain[i + 2]) - BindOrigin(chain[i + 1]);
			sum += Cross(s1, s2);
			scale += Length(s1) * Length(s2);
		}

		if (!(scale > 0) || !(Length(sum) > 0.035f * scale)) // sin(2 degrees)
		{
			return false;
		}

		return TryNormalize(sum, OUT unitAxis, TINY);
	}

	// The child of the end bone furthest from it across the floor at the bind pose, as MeasureSoles takes the ball, or an invalid index if the bone has no child
	[[nodiscard]] BoneIndex RigCore::BallOf(BoneIndex end) const
	{
		Vec3 a = BindOrigin(end);
		float furthest = 0;
		BoneIndex ball;
		for (size_t i = (size_t)end.value + 1; i < parents.size(); i++)
		{
			if (parents[i] == end.value)
			{
				Vec3 c = BindOrigin(BoneIndex((int32)i));
				float across = (c.x - a.x) * (c.x - a.x) + (c.y - a.y) * (c.y - a.y);
				if (across > furthest)
				{
					furthest = across;
					ball = BoneIndex((int32)i);
				}
			}
		}
		return ball;
	}

	// The world of a bone of the pose, from its ancestors' locals and IK corrections
	[[nodiscard]] Matrix4x4 RigCore::PoseWorld(const ISkeletonPose& pose, int32 bone) const
	{
		Matrix4x4 m = Matrix4x4::Identity();
		for (int32 i = bone; i >= 0; i = parents[i])
		{
			Matrix4x4 correction;
			Matrix4x4 local = pose.TryGetIKCorrection(i, OUT correction) ? pose.GetBoneLocal(i) * correction : pose.GetBoneLocal(i);
			m = local * m;
		}
		return m;
	}

	void RigCore::RecomputeFrom(int32 bone)
	{
		int32 n = (int32)parents.size();
		int32 p = parents[bone];
		world[bone] = (p >= 0 ? world[p] : Matrix4x4::Identity()) * locals[bone] * corrections[bone];
		dirty[bone] = 1;

		for (int32 i = bone + 1; i < n; i++)
		{
			int32 parent = parents[i];
			if (parent >= 0 && dirty[parent])
			{
				world[i] = world[parent] * locals[i] * corrections[i];
				dirty[i] = 1;
			}
		}

		for (int32 i = bone; i < n; i++)
		{
			dirty[i] = 0;
		}
	}

	// Moves the bone to the model space transform, by changing its correction, and its descendants with it
	void RigCore::SetBoneWorld(BoneIndex bone, cr_m4x4 newWorld)
	{
		int32 b = bone.value;
		// world = parentWorld * local * correction, so correction' = correction * world^-1 * newWorld
		corrections[b] = corrections[b] * InvertMatrix(world[b]) * newWorld;
		touched[b] = 1;
		RecomputeFrom(b);
	}

	// Rotates the bone about its origin by a model space rotation
	void RigCore::RotateBone(BoneIndex bone, cr_m4x4 rotation)
	{
		const Matrix4x4& current = world[bone.value];
		Matrix4x4 rotated = rotation * current;
		rotated.SetPosition(current.GetPosition());
		SetBoneWorld(bone, rotated);
	}

	void RigCore::TranslateBone(BoneIndex bone, cr_vec3 delta)
	{
		Matrix4x4 moved = world[bone.value];
		moved.SetPosition(moved.GetPosition() + delta);
		SetBoneWorld(bone, moved);
	}

	[[nodiscard]] Vec3 RigCore::Position(BoneIndex bone) const
	{
		return world[bone.value].GetPosition();
	}

	[[nodiscard]] Vec3 RigCore::Forward(BoneIndex bone) const
	{
		Vec3 f = TransformDirection(world[bone.value], localForward[bone.value]);
		return NormalizeOr(f, modelForward, TINY);
	}

	// Solves a two bone chain for a model space target and pole, returns true if in reach
	bool RigCore::SolveChain(BoneChain2 chain, cr_vec3 target, cr_vec3 pole)
	{
		Vec3 a = Position(chain.root);
		Vec3 b = Position(chain.mid);
		Vec3 c = Position(chain.end);

		TwoBoneSolution s = SolveTwoBone(a, b, c, target, pole);

		RotateBone(chain.root, RotationBetween(b - a, s.mid - a));

		Vec3 midNow = Position(chain.mid);
		Vec3 endNow = Position(chain.end);
		RotateBone(chain.mid, RotationBetween(endNow - midNow, s.end - midNow));

		return s.isInReach;
	}

	// A pole in front of the middle joint, on the side it bends to now, or forward if the limb is straight
	[[nodiscard]] Vec3 RigCore::DefaultPole(BoneChain2 chain) const
	{
		Vec3 a = Position(chain.root), b = Position(chain.mid), c = Position(chain.end);
		Vec3 along;
		Vec3 bend;
		if (TryNormalize(c - a, OUT along, TINY))
		{
			Vec3 perpendicular = (b - a) - along * Dot(b - a, along);
			if (Length(perpendicular) > 0.01f && TryNormalize(perpendicular, OUT bend, TINY))
			{
				return b + bend * 0.5f;
			}
		}
		return b + modelForward * 0.5f;
	}

	// Turns each bone of the chain by an even share of a pitch forward about the body's left, a roll to the left about its forward and a yaw to the left about up, radians
	void RigCore::TurnBones(const BoneIndex* chain, int32 count, float pitch, float roll, float yaw)
	{
		if (count == 0 || (pitch == 0 && roll == 0 && yaw == 0))
		{
			return;
		}

		Vec3 left = Cross(MODEL_UP, modelForward);
		float n = (float)count;
		Matrix4x4 step = RotationAboutAxis(left, pitch / n) * RotationAboutAxis(modelForward, -roll / n) * RotationAboutAxis(MODEL_UP, yaw / n);
		for (int32 k = 0; k < count; k++)
		{
			RotateBone(chain[k], step);
		}
	}

	int32 RigCore::BoneCount() const
	{
		return (int32)parents.size();
	}

	[[nodiscard]] cstr RigCore::BoneName(BoneIndex bone) const
	{
		return names[bone.value].c_str();
	}

	[[nodiscard]] int32 RigCore::ParentIndex(BoneIndex bone) const
	{
		return parents[bone.value];
	}

	[[nodiscard]] Matrix4x4 RigCore::BindWorld(BoneIndex bone) const
	{
		return bindWorld[bone.value];
	}

	[[nodiscard]] Matrix4x4 RigCore::World(BoneIndex bone) const
	{
		return world[bone.value];
	}

	[[nodiscard]] Vec3 RigCore::ModelForward() const
	{
		return modelForward;
	}

	// The forward is already horizontal and of unit length: the master checks it
	void RigCore::SetModelForward(cr_vec3 forward)
	{
		modelForward = forward;
		isForwardExplicit = true;
		ComputeLocalForwards();
	}

	[[nodiscard]] Matrix4x4 RigCore::LastModel() const
	{
		return lastModel;
	}

	void RigCore::SetLastModel(cr_m4x4 model)
	{
		lastModel = model;
	}

	[[nodiscard]] RigReport RigCore::Report() const
	{
		return report;
	}

	void RigCore::SetReport(const RigReport& newReport)
	{
		report = newReport;
	}

	[[nodiscard]] BoneIndex RigCore::ParsedBone(int32 index) const
	{
		return parsedBones[(size_t)index];
	}

	void RigCore::BeginSolve(const ISkeletonPose& pose)
	{
		report = RigReport{};
		report.lookDirection = modelForward;
		report.eyeDirection = modelForward;

		int32 n = BoneCount();
		for (int32 i = 0; i < n; i++)
		{
			locals[i] = pose.GetBoneLocal(i);
			touched[i] = pose.TryGetIKCorrection(i, OUT corrections[i]) ? 1 : 0;
			world[i] = (parents[i] >= 0 ? world[parents[i]] : Matrix4x4::Identity()) * locals[i] * corrections[i];
		}
	}

	void RigCore::EndSolve(ISkeletonPose& pose)
	{
		int32 n = BoneCount();
		for (int32 i = 0; i < n; i++)
		{
			if (touched[i])
			{
				pose.SetIKCorrection(i, corrections[i]);
			}
		}
	}

	IRigCore* CreateRigCore(ArrayInternal<Bone> bones)
	{
		return new RigCore(bones);
	}

}
