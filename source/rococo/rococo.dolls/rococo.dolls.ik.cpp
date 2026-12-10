#include <rococo.dolls.ik.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>
#include <string.h>

// Inverse kinematics of dolls, see rococo.dolls.ik.h for the conventions and where it sits in the pose pipeline

using namespace Rococo::Dolls::Geometry;
using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Strings;

namespace Rococo::Dolls::IK
{
	namespace
	{
		constexpr float TINY = 1.0e-6f;
		const Vec3 MODEL_UP{ 0, 0, 1 };

		// TransformDirection and TransformPosition of rococo.maths, returning the result
		[[nodiscard]] Vec3 TransformedDirection(cr_m4x4 m, cr_vec3 v)
		{
			Vec3 result;
			TransformDirection(m, v, OUT result);
			return result;
		}

		[[nodiscard]] Vec3 TransformedPosition(cr_m4x4 m, cr_vec3 v)
		{
			Vec3 result;
			TransformPosition(m, v, OUT result);
			return result;
		}

		// The unit vector along v. False, leaving unit unchanged, if v is too short or not finite
		[[nodiscard]] bool TryUnit(cr_vec3 v, OUT Vec3& unit)
		{
			// TryNormalize of rococo.maths refuses vectors under about 3e-4 long, so the length is checked here, at a micron, as the IK did before
			if (!isfinite(v.x) || !isfinite(v.y) || !isfinite(v.z) || !(Length(v) > TINY))
			{
				return false;
			}
			return TryNormalize(v, OUT unit);
		}

		// The rotation of a rigid matrix, without its translation
		[[nodiscard]] Matrix4x4 RotationPart(cr_m4x4 m)
		{
			Matrix4x4 r = m;
			r.SetPosition(Vec3{ 0, 0, 0 });
			r.row3 = Vec4{ 0, 0, 0, 1 };
			return r;
		}

		// A unit vector perpendicular to the unit vector
		[[nodiscard]] Vec3 AnyPerpendicular(cr_vec3 unit)
		{
			Vec3 helper = fabsf(unit.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 p;
			return TryNormalize(Cross(unit, helper), OUT p) ? p : Vec3{ 0, 0, 1 };
		}

		// The fraction of the way a value moves to its goal in dt seconds at the rate. Rates of 0 or less are instant
		[[nodiscard]] float EaseFraction(float rate, float dt)
		{
			if (!(rate > 0.0f) || !isfinite(rate))
			{
				return 1.0f;
			}

			if (!(dt > 0.0f) || !isfinite(dt))
			{
				return 0.0f;
			}

			return 1.0f - expf(-rate * dt);
		}

		[[nodiscard]] float EaseTowards(float value, float goal, float rate, float dt)
		{
			float next = Lerp(value, goal, EaseFraction(rate, dt));
			return fabsf(next - goal) < 1.0e-4f ? goal : next;
		}

		// Brings degrees into [-180, 180]
		[[nodiscard]] float WrapDegrees(float degrees)
		{
			while (degrees > 180.0f) degrees -= 360.0f;
			while (degrees < -180.0f) degrees += 360.0f;
			return degrees;
		}

		[[nodiscard]] Vec3 Horizontal(cr_vec3 v)
		{
			return Vec3{ v.x, v.y, 0 };
		}

		[[nodiscard]] float Clamp01(float x)
		{
			if (!(x > 0.0f)) return 0.0f; // and NaN
			return x < 1.0f ? x : 1.0f;
		}

		[[nodiscard]] float ClampRange(float x, float lo, float hi)
		{
			if (!(x > lo)) return lo;
			return x < hi ? x : hi;
		}
	}

	Matrix4x4 RotationAboutAxis(cr_vec3 axis, float radians)
	{
		Vec3 n;
		if (!TryUnit(axis, OUT n) || !isfinite(radians))
		{
			return Matrix4x4::Identity();
		}

		// The quaternion (n sin(t/2), cos(t/2)) of the rotation, turned into a matrix for column vectors by rococo.maths
		float half = 0.5f * radians;
		Quat q(n * sinf(half), cosf(half));

		Matrix4x4 m;
		Matrix4x4::FromQuatAndThenTranspose(q, OUT m);
		return m;
	}

	Matrix4x4 RotationBetween(cr_vec3 a, cr_vec3 b)
	{
		Vec3 ua, ub;
		if (!TryUnit(a, OUT ua) || !TryUnit(b, OUT ub))
		{
			return Matrix4x4::Identity();
		}

		Vec3 axis = Cross(ua, ub);
		float s = Length(axis);
		float c = Dot(ua, ub);

		if (s < 1.0e-7f)
		{
			return c > 0 ? Matrix4x4::Identity() : RotationAboutAxis(AnyPerpendicular(ua), PI());
		}

		return RotationAboutAxis(axis, atan2f(s, c));
	}

	TwoBoneSolution SolveTwoBone(cr_vec3 root, cr_vec3 mid, cr_vec3 end, cr_vec3 target, cr_vec3 pole)
	{
		float upperLength = Length(mid - root);
		float lowerLength = Length(end - mid);

		if (!(upperLength > TINY) || !(lowerLength > TINY))
		{
			return TwoBoneSolution{ mid, end, false };
		}

		// The direction from the root to the target, or if the target is at the root, the direction the limb points now
		Vec3 direction;
		float distance = Length(target - root);
		if (!(distance > TINY) || !TryUnit(target - root, OUT direction))
		{
			distance = 0;
			if (!TryUnit(end - root, OUT direction) && !TryUnit(mid - root, OUT direction))
			{
				direction = Vec3{ 0, 0, -1 };
			}
		}

		constexpr float margin = 1.0e-3f; // A millimetre short of straight or folded, so the bend direction is never lost
		float maxReach = upperLength + lowerLength - margin;
		float minReach = fabsf(upperLength - lowerLength) + margin;
		if (minReach > maxReach)
		{
			minReach = maxReach;
		}

		float reach = ClampRange(distance, minReach, maxReach);

		// The side the middle joint bends to: towards the pole, else the side it bends to now, else anything
		auto perpendicularOf = [&direction](cr_vec3 v) { return v - direction * Dot(v, direction); };

		Vec3 bend;
		if (!TryUnit(perpendicularOf(pole - root), OUT bend) || Length(perpendicularOf(pole - root)) < 1.0e-5f)
		{
			if (!TryUnit(perpendicularOf(mid - root), OUT bend) || Length(perpendicularOf(mid - root)) < 1.0e-5f)
			{
				bend = AnyPerpendicular(direction);
			}
		}

		float cosRoot = (upperLength * upperLength + reach * reach - lowerLength * lowerLength) / (2.0f * upperLength * reach);
		cosRoot = ClampRange(cosRoot, -1.0f, 1.0f);
		float sinRoot = sqrtf(1.0f - cosRoot * cosRoot);

		TwoBoneSolution solution;
		solution.mid = root + (direction * cosRoot + bend * sinRoot) * upperLength;
		solution.end = root + direction * reach;
		solution.isInReach = Length(solution.end - target) <= margin + 1.0e-4f; // A limb that is straight, or folded, by a millimetre still reaches
		return solution;
	}

	YawPitch GetYawPitch(cr_vec3 direction, cr_vec3 forward)
	{
		Vec3 f;
		if (!TryUnit(Horizontal(forward), OUT f))
		{
			f = Vec3{ 0, 1, 0 };
		}

		Vec3 left = Cross(MODEL_UP, f);

		float x = Dot(direction, f);
		float y = Dot(direction, left);
		float horizontal = sqrtf(x * x + y * y);

		YawPitch yp;
		yp.yaw = Degrees(Radians{ horizontal > TINY ? atan2f(y, x) : 0.0f });
		yp.pitch = Degrees(Radians{ atan2f(direction.z, horizontal) });
		return yp;
	}

	Vec3 DirectionFromYawPitch(YawPitch angles, cr_vec3 forward)
	{
		Vec3 f;
		if (!TryUnit(Horizontal(forward), OUT f))
		{
			f = Vec3{ 0, 1, 0 };
		}

		Vec3 left = Cross(MODEL_UP, f);
		float yaw = Radians(Degrees{ angles.yaw });
		float pitch = Radians(Degrees{ angles.pitch });
		float cp = cosf(pitch);
		return f * (cosf(yaw) * cp) + left * (sinf(yaw) * cp) + MODEL_UP * sinf(pitch);
	}

	YawPitch ClampYawPitch(YawPitch angles, float yawLimit, float pitchUpLimit, float pitchDownLimit)
	{
		yawLimit = fabsf(yawLimit);
		pitchUpLimit = fabsf(pitchUpLimit);
		pitchDownLimit = fabsf(pitchDownLimit);
		return YawPitch{ ClampRange(angles.yaw, -yawLimit, yawLimit), ClampRange(angles.pitch, -pitchDownLimit, pitchUpLimit) };
	}

	namespace
	{
		struct StepBox
		{
			float x0, y0, x1, y1, height;
		};

		struct StepFloor final : IStepFloorSupervisor
		{
			std::vector<StepBox> boxes;
			bool hasPlane = false;
			float planeHeight = 0;
			Vec3 planeNormal{ 0, 0, 1 };

			void Free() override
			{
				delete this;
			}

			void Clear() override
			{
				boxes.clear();
				hasPlane = false;
			}

			void SetPlane(float baseHeight, cr_vec3 normal) override
			{
				Vec3 n;
				if (!isfinite(baseHeight) || !TryUnit(normal, OUT n) || n.z < 0.1f)
				{
					Throw(0, "IStepFloor.SetPlane: the height has to be finite, and the normal (%g, %g, %g) has to point up", normal.x, normal.y, normal.z);
				}

				hasPlane = true;
				planeHeight = baseHeight;
				planeNormal = n;
			}

			void AddStep(float x0, float y0, float x1, float y1, float height) override
			{
				if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1) || !isfinite(height) || x0 == x1 || y0 == y1)
				{
					Throw(0, "IStepFloor.AddStep: the box (%g, %g) to (%g, %g) at height %g has to be finite with an area", x0, y0, x1, y1, height);
				}

				boxes.push_back(StepBox{ x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x0 < x1 ? x1 : x0, y0 < y1 ? y1 : y0, height });
			}

			bool IsEmpty() const override
			{
				return boxes.empty() && !hasPlane;
			}

			bool TryGetFloor(cr_vec3 footWorldPos, Metres searchUp, Metres searchDown, OUT FloorHit& outHit) const override
			{
				float x = footWorldPos.x, y = footWorldPos.y;
				float zTop = footWorldPos.z + fabsf(searchUp.value);
				float zBottom = footWorldPos.z - fabsf(searchDown.value);
				bool found = false;

				if (hasPlane)
				{
					// n.(p - (0,0,h)) = 0, so z = h - (nx x + ny y) / nz
					float z = planeHeight - (planeNormal.x * x + planeNormal.y * y) / planeNormal.z;
					if (z <= zTop && z >= zBottom)
					{
						outHit.height = z;
						outHit.normal = planeNormal;
						found = true;
					}
				}

				for (auto& b : boxes)
				{
					if (x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1 && b.height <= zTop && b.height >= zBottom && (!found || b.height > outHit.height))
					{
						outHit.height = b.height;
						outHit.normal = Vec3{ 0, 0, 1 };
						found = true;
					}
				}

				return found;
			}
		};
	}

	IStepFloorSupervisor* CreateStepFloor()
	{
		return new StepFloor();
	}

	namespace
	{
		struct BoneChain2
		{
			BoneIndex root;
			BoneIndex mid;
			BoneIndex end;

			[[nodiscard]] bool IsValid() const
			{
				return root && mid && end;
			}

			[[nodiscard]] bool operator == (const BoneChain2& other) const
			{
				return root == other.root && mid == other.mid && end == other.end;
			}
		};

		struct Limb
		{
			BoneChain2 chain;
			Vec3 worldTarget{ 0,0,0 };
			Vec3 worldPole{ 0,0,0 };
			float goalWeight = 0;
			float weight = 0;
			bool isInUse = false;
		};

		enum { MAX_LIMBS = 4 };

		struct DollRig final : IDollRig
		{
			std::vector<int32> parents;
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

			std::vector<BoneIndex> lookChain;
			std::vector<BoneIndex> eyes;
			LookAtSettings lookSettings;
			Vec3 lookTarget{ 0, 0, 0 };
			float lookGoalWeight = 0;
			float lookWeight = 0;
			YawPitch lookSmoothed{ 0, 0 };
			bool hasLookSmoothed = false;

			BoneChain2 legs[2];
			BoneIndex pelvis;
			FootSettings footSettings;
			bool isFootEnabled = false;
			float footWeight = 0;
			float smoothedLift[2] = { 0, 0 };
			Vec3 smoothedNormal[2] = { { 0, 0, 1 }, { 0, 0, 1 } };
			bool hasFootHistory = false;

			Limb limbs[MAX_LIMBS];

			RigReport report{};

			DollRig(ArrayInternal<Bone> bones)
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

				// Defaults, of the bones the skeleton has
				BoneIndex neck1 = FindBone("neck_01"), neck2 = FindBone("neck_02"), head = FindBone("head");
				for (BoneIndex b : { neck1, neck2, head })
				{
					if (b && (lookChain.empty() || IsDescendant(b, lookChain.back())))
					{
						lookChain.push_back(b);
					}
				}

				for (cstr eye : { "facial_l_eye", "facial_r_eye" })
				{
					BoneIndex b = FindBone(eye);
					if (b) eyes.push_back(b);
				}

				BoneChain2 left{ FindBone("thigh_l"), FindBone("calf_l"), FindBone("foot_l") };
				BoneChain2 right{ FindBone("thigh_r"), FindBone("calf_r"), FindBone("foot_r") };
				BoneIndex hips = FindBone("pelvis");
				if (left.IsValid() && right.IsValid() && hips && IsChain(left) && IsChain(right) && IsDescendant(left.root, hips) && IsDescendant(right.root, hips))
				{
					legs[0] = left;
					legs[1] = right;
					pelvis = hips;
				}

				modelForward = GuessForward();
				ComputeLocalForwards();
			}

			void Free() override
			{
				delete this;
			}

			int32 BoneCount() const override
			{
				return (int32)parents.size();
			}

			[[nodiscard]] BoneIndex FindBone(cstr name) const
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
			[[nodiscard]] bool IsDescendant(BoneIndex bone, BoneIndex ancestor) const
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

			[[nodiscard]] bool IsChain(const BoneChain2& chain) const
			{
				return IsDescendant(chain.mid, chain.root) && IsDescendant(chain.end, chain.mid);
			}

			[[nodiscard]] Vec3 BindOrigin(BoneIndex b) const
			{
				return bindWorld[b.value].GetPosition();
			}

			[[nodiscard]] Vec3 GuessForward() const
			{
				Vec3 sum{ 0, 0, 0 };
				for (auto side : { std::make_pair("foot_l", "ball_l"), std::make_pair("foot_r", "ball_r") })
				{
					BoneIndex foot = FindBone(side.first), ball = FindBone(side.second);
					if (foot && ball)
					{
						sum += Horizontal(BindOrigin(ball) - BindOrigin(foot));
					}
				}

				Vec3 forward;
				if (TryUnit(sum, OUT forward))
				{
					return forward;
				}

				BoneIndex head = FindBone("head");
				if (head && !eyes.empty())
				{
					Vec3 eyeSum{ 0,0,0 };
					for (auto e : eyes) eyeSum += BindOrigin(e) - BindOrigin(head);
					if (TryUnit(Horizontal(eyeSum), OUT forward))
					{
						return forward;
					}
				}

				return Vec3{ 0, 1, 0 };
			}

			void ComputeLocalForwards()
			{
				for (size_t i = 0; i < bindWorld.size(); i++)
				{
					// Bind rotations are orthonormal, so the inverse is the transpose
					Matrix4x4 inverseRotation = TransposeMatrix(RotationPart(bindWorld[i]));
					Vec3 local = TransformedDirection(inverseRotation, modelForward);
					Vec3 unit;
					localForward[i] = TryUnit(local, OUT unit) ? unit : Vec3{ 0, 1, 0 };
				}
			}

			// Parses "a b c" or "a,b,c" into bones. Throws on unknown names
			void ParseBones(cstr functionName, cstr list, std::vector<BoneIndex>& result) const
			{
				result.clear();
				if (list == nullptr) return;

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
			}

			[[nodiscard]] BoneChain2 ParseChain2(cstr functionName, cstr list) const
			{
				std::vector<BoneIndex> bones;
				ParseBones(functionName, list, bones);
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

			void SetLookAtBones(cstr chainBones, cstr eyeBones) override
			{
				std::vector<BoneIndex> chain, newEyes;
				ParseBones("IDollRig.SetLookAtBones", chainBones, chain);
				ParseBones("IDollRig.SetLookAtBones", eyeBones, newEyes);

				for (size_t i = 1; i < chain.size(); i++)
				{
					if (!IsDescendant(chain[i], chain[i - 1]))
					{
						Throw(0, "IDollRig.SetLookAtBones: in '%s' bone '%s' is not a descendant of '%s'", chainBones, names[chain[i].value].c_str(), names[chain[i - 1].value].c_str());
					}
				}

				lookChain = chain;
				eyes = newEyes;
			}

			void SetLookAt(cr_vec3 worldTarget, float weight) override
			{
				if (!isfinite(worldTarget.x) || !isfinite(worldTarget.y) || !isfinite(worldTarget.z))
				{
					Throw(0, "IDollRig.SetLookAt: the target was not finite");
				}
				lookTarget = worldTarget;
				lookGoalWeight = Clamp01(weight);
			}

			void ClearLookAt() override
			{
				lookGoalWeight = 0;
			}

			void SetLookAtSettings(const LookAtSettings& settings) override
			{
				lookSettings = settings;
			}

			const LookAtSettings& GetLookAtSettings() const override
			{
				return lookSettings;
			}

			void SetFootBones(cstr leftLeg, cstr rightLeg, cstr pelvisBone) override
			{
				BoneChain2 left = ParseChain2("IDollRig.SetFootBones", leftLeg);
				BoneChain2 right = ParseChain2("IDollRig.SetFootBones", rightLeg);
				BoneIndex hips = FindBone(pelvisBone);
				if (!hips)
				{
					Throw(0, "IDollRig.SetFootBones: the skeleton has no pelvis bone '%s'", pelvisBone);
				}

				if (!IsDescendant(left.root, hips) || !IsDescendant(right.root, hips))
				{
					Throw(0, "IDollRig.SetFootBones: the legs have to be descendants of the pelvis '%s'", pelvisBone);
				}

				legs[0] = left;
				legs[1] = right;
				pelvis = hips;
				hasFootHistory = false;
			}

			void EnableFootIK(bool isEnabled) override
			{
				if (isEnabled && !pelvis)
				{
					Throw(0, "IDollRig.EnableFootIK: the skeleton has no foot bones. Set them with SetFootBones");
				}
				isFootEnabled = isEnabled;
			}

			void SetFootSettings(const FootSettings& settings) override
			{
				footSettings = settings;
			}

			const FootSettings& GetFootSettings() const override
			{
				return footSettings;
			}

			void SetLimbTarget(cstr chainBones, cr_vec3 worldTarget, cr_vec3 worldPole, float weight) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetLimbTarget", chainBones);

				if (!isfinite(worldTarget.x) || !isfinite(worldTarget.y) || !isfinite(worldTarget.z) || !isfinite(worldPole.x) || !isfinite(worldPole.y) || !isfinite(worldPole.z))
				{
					Throw(0, "IDollRig.SetLimbTarget: the target and pole have to be finite");
				}

				Limb* slot = nullptr;
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						slot = &limb;
						break;
					}
				}

				if (!slot)
				{
					for (auto& limb : limbs)
					{
						if (!limb.isInUse)
						{
							slot = &limb;
							slot->isInUse = true;
							slot->chain = chain;
							slot->weight = 0;
							break;
						}
					}
				}

				if (!slot)
				{
					Throw(0, "IDollRig.SetLimbTarget: there is no room for '%s'. A rig has at most %d limbs. Clear one with ClearLimbTarget", chainBones, (int) MAX_LIMBS);
				}

				slot->worldTarget = worldTarget;
				slot->worldPole = worldPole;
				slot->goalWeight = Clamp01(weight);
			}

			void ClearLimbTarget(cstr chainBones) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.ClearLimbTarget", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						limb.goalWeight = 0;
					}
				}
			}

			void SetModelForward(cr_vec3 forward) override
			{
				Vec3 f;
				if (!TryUnit(Horizontal(forward), OUT f))
				{
					Throw(0, "IDollRig.SetModelForward: (%g, %g, %g) has no horizontal direction", forward.x, forward.y, forward.z);
				}
				modelForward = f;
				ComputeLocalForwards();
			}

			Vec3 ModelForward() const override
			{
				return modelForward;
			}

			bool IsActive() const override
			{
				if (lookGoalWeight > 0 || lookWeight > 0) return true;
				if (isFootEnabled || footWeight > 0) return true;
				for (auto& limb : limbs)
				{
					if (limb.isInUse && (limb.goalWeight > 0 || limb.weight > 0)) return true;
				}
				return false;
			}

			const RigReport& LastReport() const override
			{
				return report;
			}

			// ---- Solving ----

			void RecomputeFrom(int32 bone)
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
			void SetBoneWorld(BoneIndex bone, cr_m4x4 newWorld)
			{
				int32 b = bone.value;
				// world = parentWorld * local * correction, so correction' = correction * world^-1 * newWorld
				corrections[b] = corrections[b] * InvertMatrix(world[b]) * newWorld;
				touched[b] = 1;
				RecomputeFrom(b);
			}

			// Rotates the bone about its origin by a model space rotation
			void RotateBone(BoneIndex bone, cr_m4x4 rotation)
			{
				const Matrix4x4& current = world[bone.value];
				Matrix4x4 rotated = rotation * current;
				rotated.SetPosition(current.GetPosition());
				SetBoneWorld(bone, rotated);
			}

			void TranslateBone(BoneIndex bone, cr_vec3 delta)
			{
				Matrix4x4 moved = world[bone.value];
				moved.SetPosition(moved.GetPosition() + delta);
				SetBoneWorld(bone, moved);
			}

			[[nodiscard]] Vec3 Position(BoneIndex bone) const
			{
				return world[bone.value].GetPosition();
			}

			[[nodiscard]] Vec3 Forward(BoneIndex bone) const
			{
				Vec3 f = TransformedDirection(world[bone.value], localForward[bone.value]);
				Vec3 unit;
				return TryUnit(f, OUT unit) ? unit : modelForward;
			}

			// Solves a two bone chain for a model space target and pole, returns true if in reach
			bool SolveChain(const BoneChain2& chain, cr_vec3 target, cr_vec3 pole)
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
			[[nodiscard]] Vec3 DefaultPole(const BoneChain2& chain) const
			{
				Vec3 a = Position(chain.root), b = Position(chain.mid), c = Position(chain.end);
				Vec3 along;
				Vec3 bend;
				if (TryUnit(c - a, OUT along))
				{
					Vec3 perpendicular = (b - a) - along * Dot(b - a, along);
					if (Length(perpendicular) > 0.01f && TryUnit(perpendicular, OUT bend))
					{
						return b + bend * 0.5f;
					}
				}
				return b + modelForward * 0.5f;
			}

			void SolveFeet(cr_m4x4 model, cr_m4x4 inverseModel, float dt, const IDollFloorQuery* floor)
			{
				report.footWeight = footWeight;
				if (!pelvis || !(footWeight > 0) || floor == nullptr)
				{
					hasFootHistory = false;
					return;
				}

				const FootSettings& fs = footSettings;
				Vec3 modelUp;
				if (!TryUnit(TransformedDirection(inverseModel, Vec3{ 0, 0, 1 }), OUT modelUp))
				{
					modelUp = MODEL_UP;
				}

				Vec3 ankles[2];
				float lift[2];
				Vec3 normals[2];

				for (int k = 0; k < 2; k++)
				{
					ankles[k] = Position(legs[k].end);
					Vec3 worldAnkle = TransformedPosition(model, ankles[k]);

					// The sole plane of the animation is the model's z = 0, so a foot on it rests on the floor under it
					Vec3 soleModel{ ankles[k].x, ankles[k].y, 0 };
					Vec3 worldSole = TransformedPosition(model, soleModel);

					UNUSED(worldAnkle);
					FloorHit sample;
					if (floor->TryGetFloor(worldSole, Metres{ fabsf(fs.maxStepUp) }, Metres{ fabsf(fs.maxStepDown) }, OUT sample) && isfinite(sample.height))
					{
						lift[k] = ClampRange(sample.height - worldSole.z, -fabsf(fs.maxStepDown), fabsf(fs.maxStepUp));
						Vec3 n;
						normals[k] = TryUnit(TransformedDirection(inverseModel, sample.normal), OUT n) ? n : modelUp;
					}
					else
					{
						lift[k] = 0;
						normals[k] = modelUp;
					}
				}

				float f = hasFootHistory ? EaseFraction(fs.rate, dt) : 1.0f;
				for (int k = 0; k < 2; k++)
				{
					smoothedLift[k] = Lerp(smoothedLift[k], lift[k], f);
					Vec3 blended = Lerp(smoothedNormal[k], normals[k], f);
					Vec3 unit;
					smoothedNormal[k] = TryUnit(blended, OUT unit) ? unit : modelUp;
				}
				hasFootHistory = true;

				float lower = smoothedLift[0] < smoothedLift[1] ? smoothedLift[0] : smoothedLift[1];
				float pelvisOffset = ClampRange(lower, -fabsf(fs.maxPelvisDrop), fabsf(fs.maxPelvisRaise)) * footWeight;

				Matrix4x4 footRotation[2];
				for (int k = 0; k < 2; k++)
				{
					footRotation[k] = RotationPart(world[legs[k].end.value]);
				}

				TranslateBone(pelvis, modelUp * pelvisOffset);

				for (int k = 0; k < 2; k++)
				{
					const BoneChain2& leg = legs[k];
					Vec3 target = ankles[k] + modelUp * (smoothedLift[k] * footWeight);
					bool inReach = SolveChain(leg, target, DefaultPole(leg));
					report.limbsSolved++;
					if (!inReach) report.limbsOutOfReach++;

					// The foot keeps its animated orientation, then tilts to lie on the floor
					Matrix4x4 now = RotationPart(world[leg.end.value]);
					RotateBone(leg.end, footRotation[k] * TransposeMatrix(now));

					Vec3 axis = Cross(modelUp, smoothedNormal[k]);
					float angle = atan2f(Length(axis), Dot(modelUp, smoothedNormal[k]));
					float maxTilt = Radians(Degrees{ fabsf(fs.maxFootTilt) });
					if (angle > maxTilt) angle = maxTilt;
					if (angle > 1.0e-4f)
					{
						RotateBone(leg.end, RotationAboutAxis(axis, angle * footWeight));
					}

					report.footLift[k] = smoothedLift[k] * footWeight;
				}

				report.pelvisOffset = pelvisOffset;
			}

			void SolveLimbs(cr_m4x4 inverseModel)
			{
				for (auto& limb : limbs)
				{
					if (!limb.isInUse || !(limb.weight > 0))
					{
						continue;
					}

					Vec3 end = Position(limb.chain.end);
					Vec3 target = TransformedPosition(inverseModel, limb.worldTarget);
					Vec3 pole = TransformedPosition(inverseModel, limb.worldPole);
					Vec3 blendedTarget = Lerp(end, target, limb.weight);

					bool inReach = SolveChain(limb.chain, blendedTarget, pole);
					report.limbsSolved++;
					if (!inReach) report.limbsOutOfReach++;
				}
			}

			// Turns the bone so that the forward of the reference bone moves from its yaw and pitch to the goal, by the fraction
			void TurnTowards(BoneIndex bone, BoneIndex reference, YawPitch goal, float fraction)
			{
				Vec3 f = Forward(reference);
				YawPitch now = GetYawPitch(f, modelForward);
				float yaw = Radians(Degrees{ WrapDegrees(goal.yaw - now.yaw) * fraction });
				float pitch = Radians(Degrees{ (goal.pitch - now.pitch) * fraction });

				// Pitch about the horizontal right of the reference forward (positive is up), then yaw about up (positive is left), so neither disturbs the other
				Vec3 right = Cross(Horizontal(f), MODEL_UP);
				Vec3 unitRight;
				if (!TryUnit(right, OUT unitRight))
				{
					unitRight = Cross(modelForward, MODEL_UP);
				}

				RotateBone(bone, RotationAboutAxis(MODEL_UP, yaw) * RotationAboutAxis(unitRight, pitch));
			}

			void SolveLookAt(cr_m4x4 inverseModel, float dt)
			{
				report.lookWeight = lookWeight;

				if (!(lookWeight > 0) || (lookChain.empty() && eyes.empty()))
				{
					hasLookSmoothed = false;
					return;
				}

				const LookAtSettings& ls = lookSettings;
				Vec3 target = TransformedPosition(inverseModel, lookTarget);

				if (!lookChain.empty())
				{
					BoneIndex head = lookChain.back();
					Vec3 toTarget;
					if (TryUnit(target - Position(head), OUT toTarget))
					{
						YawPitch goal = ClampYawPitch(GetYawPitch(toTarget, modelForward), ls.yawLimit, ls.pitchUpLimit, ls.pitchDownLimit);
						if (!hasLookSmoothed)
						{
							lookSmoothed = goal;
							hasLookSmoothed = true;
						}
						else
						{
							float f = EaseFraction(ls.turnRate, dt);
							lookSmoothed.yaw += WrapDegrees(goal.yaw - lookSmoothed.yaw) * f;
							lookSmoothed.pitch += (goal.pitch - lookSmoothed.pitch) * f;
						}

						// The weight blends the animated head direction with the goal
						YawPitch animated = GetYawPitch(Forward(head), modelForward);
						YawPitch blended{ animated.yaw + WrapDegrees(lookSmoothed.yaw - animated.yaw) * lookWeight, animated.pitch + (lookSmoothed.pitch - animated.pitch) * lookWeight };

						// More of the turn goes to the bones nearer the head: shares 1, 2, 3 ... of the total. The last bone takes what is left, so the head reaches the goal
						float remaining = 0;
						for (size_t i = 0; i < lookChain.size(); i++) remaining += (float)(i + 1);

						for (size_t i = 0; i < lookChain.size(); i++)
						{
							float share = (float)(i + 1);
							TurnTowards(lookChain[i], head, blended, share / remaining);
							remaining -= share;
						}

						report.lookGoal = lookSmoothed;
					}

					report.lookDirection = Forward(head);
				}

				// Each eye aims at the target, within its limits of the forward of its parent, the head
				for (BoneIndex eye : eyes)
				{
					int32 parent = parents[eye.value];
					BoneIndex reference = parent >= 0 ? BoneIndex(parent) : eye;

					Vec3 toTarget;
					if (!TryUnit(target - Position(eye), OUT toTarget))
					{
						continue;
					}

					YawPitch want = GetYawPitch(toTarget, modelForward);
					YawPitch base = GetYawPitch(Forward(reference), modelForward);
					YawPitch relative{ WrapDegrees(want.yaw - base.yaw), want.pitch - base.pitch };
					relative = ClampYawPitch(relative, ls.eyeYawLimit, ls.eyePitchLimit, ls.eyePitchLimit);

					YawPitch animated = GetYawPitch(Forward(eye), modelForward);
					YawPitch goal{ base.yaw + relative.yaw, base.pitch + relative.pitch };
					YawPitch blended{ animated.yaw + WrapDegrees(goal.yaw - animated.yaw) * lookWeight, animated.pitch + (goal.pitch - animated.pitch) * lookWeight };
					TurnTowards(eye, eye, blended, 1.0f);
				}

				if (lookChain.empty() && !eyes.empty())
				{
					report.lookDirection = Forward(eyes[0]);
				}
			}

			void Solve(ISkeletonPose& pose, cr_m4x4 model, float dt, const DollSurroundings& surroundings) override
			{
				int32 n = (int32)parents.size();
				if (pose.BoneCount() != n)
				{
					Throw(0, "IDollRig.Solve: the pose has %d bones, but the rig was made for %d", pose.BoneCount(), n);
				}

				// Ease the weights
				lookWeight = EaseTowards(lookWeight, lookGoalWeight, lookSettings.blendRate, dt);
				footWeight = EaseTowards(footWeight, isFootEnabled ? 1.0f : 0.0f, footSettings.blendRate, dt);
				for (auto& limb : limbs)
				{
					if (limb.isInUse)
					{
						limb.weight = EaseTowards(limb.weight, limb.goalWeight, lookSettings.blendRate, dt);
						if (limb.weight == 0 && limb.goalWeight == 0)
						{
							limb.isInUse = false;
						}
					}
				}

				report = RigReport{};
				report.lookDirection = modelForward;

				if (!IsActive())
				{
					hasLookSmoothed = false;
					hasFootHistory = false;
					return;
				}

				for (int32 i = 0; i < n; i++)
				{
					locals[i] = pose.GetBoneLocal(i);
					touched[i] = pose.TryGetIKCorrection(i, OUT corrections[i]) ? 1 : 0;
					world[i] = (parents[i] >= 0 ? world[parents[i]] : Matrix4x4::Identity()) * locals[i] * corrections[i];
				}

				if (Determinant(model) == 0)
				{
					Throw(0, "IDollRig.Solve: the model matrix is singular");
				}

				Matrix4x4 inverseModel = InvertMatrix(model);

				// Feet first, as the pelvis carries the rest of the body. Then the hands, then the head, which looks from where the body ended up
				SolveFeet(model, inverseModel, dt, surroundings.floor);
				SolveLimbs(inverseModel);
				SolveLookAt(inverseModel, dt);

				for (int32 i = 0; i < n; i++)
				{
					if (touched[i])
					{
						pose.SetIKCorrection(i, corrections[i]);
					}
				}
			}
		};
	}

	IDollRig* CreateDollRig(ArrayInternal<Bone> bones)
	{
		return new DollRig(bones);
	}

	int32 MapBonesByName(ArrayInternal<Bone> leaderBones, ArrayInternal<Bone> followerBones, int32* map, int32 mapCapacity)
	{
		if (mapCapacity < (int32)followerBones.nElements)
		{
			Throw(0, "MapBonesByName: the map has room for %d bones, but the follower has %llu", mapCapacity, (unsigned long long) followerBones.nElements);
		}

		int32 matched = 0;
		for (size_t i = 0; i < followerBones.nElements; i++)
		{
			map[i] = -1;
			cstr name = followerBones.data[i].boneName;
			for (size_t j = 0; j < leaderBones.nElements && name; j++)
			{
				if (leaderBones.data[j].boneName && EqI(name, leaderBones.data[j].boneName))
				{
					map[i] = (int32)j;
					matched++;
					break;
				}
			}
		}
		return matched;
	}

	void CopyIKCorrections(const ISkeletonPose& leader, ISkeletonPose& follower, ArrayInternal<int32> map)
	{
		if ((int32)map.nElements != follower.BoneCount())
		{
			Throw(0, "CopyIKCorrections: the map has %llu entries, but the follower has %d bones", (unsigned long long) map.nElements, follower.BoneCount());
		}

		if (!leader.HasIKCorrections())
		{
			return;
		}

		for (int32 i = 0; i < (int32)map.nElements; i++)
		{
			int32 j = map.data[i];
			if (j >= 0 && j < leader.BoneCount())
			{
				Matrix4x4 correction;
				if (leader.TryGetIKCorrection(j, OUT correction))
				{
					follower.SetIKCorrection(i, correction);
				}
			}
		}
	}
}
