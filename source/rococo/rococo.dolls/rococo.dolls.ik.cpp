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

	namespace
	{
		// The unit quaternion of a rotation matrix of the IK, with s >= 0. The IK's matrices rotate column vectors, as FromQuatAndThenTranspose makes them, so GetRotationQuat is given the transpose
		[[nodiscard]] Quat QuatOf(cr_m4x4 rotation)
		{
			Quat q;
			Matrix4x4::GetRotationQuat(TransposeMatrix(rotation), OUT q);
			Quat unit;
			if (!TryNormalize(q, OUT unit))
			{
				return Quat();
			}
			return unit.s < 0 ? Quat(unit.v * -1.0f, -unit.s) : unit;
		}

		// The matrix with the columns x, y and z
		[[nodiscard]] Matrix4x4 FromColumns(cr_vec3 x, cr_vec3 y, cr_vec3 z)
		{
			Matrix4x4 m;
			m.row0 = Vec4{ x.x, y.x, z.x, 0 };
			m.row1 = Vec4{ x.y, y.y, z.y, 0 };
			m.row2 = Vec4{ x.z, y.z, z.z, 0 };
			m.row3 = Vec4{ 0, 0, 0, 1 };
			return m;
		}
	}

	float RotationAngle(cr_m4x4 rotation, OUT Vec3& axis)
	{
		Quat q = QuatOf(rotation);
		float sinHalf = Length(q.v);
		if (!(sinHalf > 1.0e-7f) || !TryUnit(q.v, OUT axis))
		{
			axis = Vec3{ 0, 0, 1 };
			return 0;
		}
		return 2.0f * atan2f(sinHalf, q.s);
	}

	Matrix4x4 ClampRotation(cr_m4x4 rotation, float maxRadians)
	{
		Vec3 axis;
		float angle = RotationAngle(rotation, OUT axis);
		float limit = fabsf(maxRadians);
		if (!(angle > limit) || !isfinite(limit))
		{
			return rotation;
		}
		return RotationAboutAxis(axis, limit);
	}

	float TwistAbout(cr_m4x4 rotation, cr_vec3 axis)
	{
		Vec3 n;
		if (!TryUnit(axis, OUT n))
		{
			return 0;
		}

		// The twist is the quaternion (n (q.v . n), q.s), normalized. s >= 0, so the angle is in [-pi, pi]
		Quat q = QuatOf(rotation);
		float along = Dot(q.v, n);
		if (fabsf(along) < 1.0e-7f && fabsf(q.s) < 1.0e-7f)
		{
			return 0; // a half turn about a perpendicular axis has no twist
		}
		return 2.0f * atan2f(along, q.s);
	}

	bool TryMakeFrame(cr_vec3 x, cr_vec3 side, OUT Matrix4x4& frame)
	{
		Vec3 ux, uside;
		if (!TryUnit(x, OUT ux) || !TryUnit(side, OUT uside))
		{
			return false;
		}

		Vec3 perpendicular = uside - ux * Dot(uside, ux);
		Vec3 uy;
		if (!(Length(perpendicular) > 0.0087f) || !TryUnit(perpendicular, OUT uy)) // sin(0.5 degrees)
		{
			return false;
		}

		frame = FromColumns(ux, uy, Cross(ux, uy));
		return true;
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

		struct Ramp
		{
			Vec2 start;
			Vec2 axis;       // unit, start to end
			float length;
			float halfWidth;
			float startHeight;
			float endHeight;
			Vec3 normal;
		};

		struct StepFloor final : IStepFloorSupervisor
		{
			std::vector<StepBox> boxes;
			std::vector<Ramp> ramps;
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
				ramps.clear();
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

			void AddRamp(cr_vec2 start, cr_vec2 end, float width, float startHeight, float endHeight) override
			{
				Vec2 d{ end.x - start.x, end.y - start.y };
				float length = sqrtf(d.x * d.x + d.y * d.y);
				bool isFinite = isfinite(start.x) && isfinite(start.y) && isfinite(end.x) && isfinite(end.y) && isfinite(width) && isfinite(startHeight) && isfinite(endHeight);
				if (!isFinite || !(length >= 0.01f) || !(width > 0) || fabsf(endHeight - startHeight) > 5.67f * length) // tan 80 degrees
				{
					Throw(0, "IStepFloor.AddRamp: the ramp (%g, %g) at %g to (%g, %g) at %g, %g wide, has to be finite, at least a centimetre long, with a width, and less steep than 80 degrees", start.x, start.y, startHeight, end.x, end.y, endHeight, width);
				}

				Ramp r;
				r.start = start;
				r.axis = Vec2{ d.x / length, d.y / length };
				r.length = length;
				r.halfWidth = 0.5f * width;
				r.startHeight = startHeight;
				r.endHeight = endHeight;
				float slope = (endHeight - startHeight) / length;
				Vec3 n{ -slope * r.axis.x, -slope * r.axis.y, 1.0f };
				r.normal = n * (1.0f / Length(n));
				ramps.push_back(r);
			}

			bool IsEmpty() const override
			{
				return boxes.empty() && ramps.empty() && !hasPlane;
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

				for (auto& r : ramps)
				{
					float px = x - r.start.x, py = y - r.start.y;
					float along = px * r.axis.x + py * r.axis.y;
					float across = -px * r.axis.y + py * r.axis.x;
					if (along < 0 || along > r.length || fabsf(across) > r.halfWidth)
					{
						continue;
					}

					float z = r.startHeight + (r.endHeight - r.startHeight) * (along / r.length);
					if (z <= zTop && z >= zBottom && (!found || z > outHit.height))
					{
						outHit.height = z;
						outHit.normal = r.normal;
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

			// The end orientation of SetLimbEndOrientation
			Vec3 worldFingers{ 0, 0, 1 };
			Vec3 worldPalm{ 0, 1, 0 };
			float endGoalWeight = 0;
			float endWeight = 0;
			Matrix4x4 endFrameLocal;     // The columns are the fingers, palm and their cross product of the end bone, in its own space
			Matrix4x4 bindRelation;      // The rotation of the end relative to the middle bone at the bind pose, the neutral wrist
			Vec3 endOffset{ 0, 0, 0 };   // The point of the end bone put on the target, in its own space

			// SetLimbTargetOnBone and SetLimbEndOrientationOnBone: the target point and the finger and palm directions in the space of an anchor bone, put into worldTarget, worldFingers and worldPalm each solve
			BoneIndex targetAnchor;
			Vec3 anchorTarget{ 0, 0, 0 };
			BoneIndex endAnchor;
			Vec3 anchorFingers{ 0, 0, 1 };
			Vec3 anchorPalm{ 0, 1, 0 };

			// SetLimbTargetBending and hand contacts: the pole is taken each solve from the way the limb bends as posed
			bool isBending = false;

			// SetHandContact: the contact, the model space point the palm point should be on, before the reach limit, and whether the limit moved it
			HandContactTarget contact;
			Vec3 contactGoal{ 0, 0, 0 };
			bool isContactClamped = false;
			bool isContactSolved = false;      // ReportContacts has measured the contact since it was set
			float contactGap = 0;              // The distance of the end effector from contactGoal after the last solve, metres
			Vec3 contactEffector{ 0, 0, 0 };   // The end effector after the last solve, model space

			[[nodiscard]] bool HasContact() const
			{
				return contact.kind != EHandContactKind::None;
			}

			[[nodiscard]] bool IsAnchored() const
			{
				return targetAnchor || endAnchor;
			}

			[[nodiscard]] bool IsIdle() const
			{
				return weight == 0 && goalWeight == 0 && endWeight == 0 && endGoalWeight == 0;
			}
		};

		enum { MAX_LIMBS = 4, MAX_GRIPS = 4, MAX_FINGERS = 5, MAX_FINGER_JOINTS = 4, MAX_SPINE_BONES = 8 };

		// A limb that follows through with its clavicle and the spine when it reaches far (SetLimbReachBones)
		struct ReachLimb
		{
			BoneChain2 chain;
			BoneIndex clavicle;          // Invalid for spine follow-through alone
			Vec3 target{ 0, 0, 0 };      // The model space point the limb last reached for, kept while the follow-through eases out after the limb is cleared
			float amount = 0;            // The eased follow-through, 0 to 1
			bool hasTarget = false;
			bool isClearing = false;     // ClearLimbReachBones was called, so it eases out and is freed
			bool isInUse = false;
		};

		struct Finger
		{
			BoneIndex joints[MAX_FINGER_JOINTS];
			Vec3 axisLocal[MAX_FINGER_JOINTS]; // The bend axis of each joint, in the joint's own space, so a positive turn about it curls the finger
			int32 jointCount = 0;
		};

		struct Grip
		{
			Finger fingers[MAX_FINGERS];
			int32 fingerCount = 0;
			float curl = 0;       // The eased curl
			float goalCurl = 0;   // The curl of the last SetGrip
			float goalWeight = 0;
			float weight = 0;
			bool isInUse = false;

			[[nodiscard]] bool HasSameBones(const Grip& other) const
			{
				if (fingerCount != other.fingerCount) return false;
				for (int32 i = 0; i < fingerCount; i++)
				{
					if (fingers[i].jointCount != other.fingers[i].jointCount) return false;
					for (int32 j = 0; j < fingers[i].jointCount; j++)
					{
						if (fingers[i].joints[j] != other.fingers[i].joints[j]) return false;
					}
				}
				return true;
			}
		};

		struct DollRig final : IDollRig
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

			std::vector<BoneIndex> lookChain;
			std::vector<BoneIndex> eyes;
			LookAtSettings lookSettings;
			Vec3 lookTarget{ 0, 0, 0 };
			float lookGoalWeight = 0;
			float lookWeight = 0;
			YawPitch lookSmoothed{ 0, 0 };
			bool hasLookSmoothed = false;

			// The eyes: each holds its own smoothed direction, yaw and pitch in the body's frame, and the gaze jumps by a shared saccade offset
			EyeSettings eyeSettings;
			std::vector<YawPitch> eyeSmoothed;
			bool hasEyeSmoothed = false;
			YawPitch saccadeOffset{ 0, 0 };
			float saccadeClock = 0;
			float saccadeWait = 0;
			uint32 saccadeIndex = 0;

			// The torso lean of SetBodyLean, spread over the lean spine. Radians
			std::vector<BoneIndex> leanSpine;
			float leanGoalPitch = 0, leanGoalRoll = 0;
			float leanPitch = 0, leanRoll = 0;
			float bodyTwist = 0; // SetBodyTwist, radians, applied as given
			float hipSway = 0;   // SetHipSway, metres to the doll's left, applied as given

			// Secondary motion: the spine and head springs, radians, pitch, roll and yaw (the head has no roll), and the limb springs, world metres
			struct AngularSpring
			{
				float x[3] = { 0, 0, 0 };
				float v[3] = { 0, 0, 0 };

				[[nodiscard]] bool IsMoving() const
				{
					return x[0] != 0 || x[1] != 0 || x[2] != 0 || v[0] != 0 || v[1] != 0 || v[2] != 0;
				}
			};
			struct LimbSpring
			{
				BoneChain2 chain;
				Vec3 x{ 0, 0, 0 };
				Vec3 v{ 0, 0, 0 };
				bool isInUse = false;
			};
			SpringSettings springSettings;
			AngularSpring spineSpring;
			AngularSpring headSpring;
			LimbSpring limbSprings[MAX_LIMBS];

			// Breathing: the chest bones (blank for the lean spine), the shoulder bones, the phase of the breath, 0 to 1, and the exertion the walker gives
			BreathingSettings breathingSettings;
			std::vector<BoneIndex> breathChest;
			std::vector<BoneIndex> breathShoulders;
			float breathPhase = 0;
			float exertion = 0;

			BoneChain2 legs[2];
			Vec3 soleHeel[2];   // The sole under the ankle and under the ball (the ankle's child furthest from it across the floor) at the bind pose, in the ankle bone's space, for the push down of FootSettings.allowPelvisLift
			Vec3 soleBall[2];
			bool hasSoleBall[2] = { false, false };
			BoneIndex pelvis;
			FootSettings footSettings;
			bool isFootEnabled = false;
			float footWeight = 0;
			float smoothedLift[2] = { 0, 0 };
			Vec3 smoothedNormal[2] = { { 0, 0, 1 }, { 0, 0, 1 } };
			bool hasFootHistory = false;

			Limb limbs[MAX_LIMBS];

			// The posture of SetPosture: the eased shares of the crouch and the seat, 0 to 1
			EPosture posture = EPosture::Standing;
			PostureSettings postureSettings;
			float crouchBlend = 0;
			float seatBlend = 0;

			// The end offsets of SetLimbEndOffset belong to the chain, not to the slot of its target, so they outlive a slot that eases out and goes idle
			struct EndOffset
			{
				BoneChain2 chain;
				Vec3 offset{ 0, 0, 0 };
				bool isInUse = false;
			};
			EndOffset endOffsets[2 * MAX_LIMBS];

			// The turns of SetFootBallTurn also belong to the chain, and are applied to the ball of its end bone each solve until they are set to zero
			struct BallTurn
			{
				BoneChain2 chain;
				Vec3 worldAxis{ 1, 0, 0 };
				float radians = 0;
				bool isInUse = false;
			};
			BallTurn ballTurns[2 * MAX_LIMBS];

			Grip grips[MAX_GRIPS];
			HandSettings handSettings;
			ReachLimb reaches[MAX_LIMBS];
			std::vector<BoneIndex> reachSpine;
			ReachSettings reachSettings;
			std::vector<int32> subtreeSize; // The number of descendants of each bone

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

			// The forward guessed from the bones the caller gave: from the end bone of each leg (the ankle) to the mean of its children (such as the ball of the foot), or else from the last bone of the look-at chain (the head) to the eyes, or else +Y
			[[nodiscard]] Vec3 GuessForward() const
			{
				Vec3 sum{ 0, 0, 0 };
				if (pelvis)
				{
					for (const BoneChain2& leg : legs)
					{
						Vec3 childSum{ 0, 0, 0 };
						int32 nChildren = 0;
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
				if (TryUnit(sum, OUT forward))
				{
					return forward;
				}

				if (!lookChain.empty() && !eyes.empty())
				{
					BoneIndex head = lookChain.back();
					Vec3 eyeSum{ 0,0,0 };
					for (auto e : eyes) eyeSum += BindOrigin(e) - BindOrigin(head);
					if (TryUnit(Horizontal(eyeSum), OUT forward))
					{
						return forward;
					}
				}

				return Vec3{ 0, 1, 0 };
			}

			// Called when the bones change: the forward follows the bones unless the caller set it
			void UpdateGuessedForward()
			{
				if (!isForwardExplicit)
				{
					modelForward = GuessForward();
					ComputeLocalForwards();
				}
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
				hasEyeSmoothed = false;
				UpdateGuessedForward();
			}

			void SetEyeBones(cstr eyeBones) override
			{
				std::vector<BoneIndex> newEyes;
				ParseBones("IDollRig.SetEyeBones", eyeBones, newEyes);
				eyes = newEyes;
				hasEyeSmoothed = false;
				UpdateGuessedForward();
			}

			static void CheckEyeRange(cstr name, float value, float lo, float hi)
			{
				if (!isfinite(value) || value < lo || value > hi)
				{
					Throw(0, "IDollRig.SetEyeSettings: %s was %g. It has to be from %g to %g", name, value, lo, hi);
				}
			}

			void SetEyeSettings(const EyeSettings& settings) override
			{
				CheckEyeRange("maxYaw", settings.maxYaw.degrees, 0, 89.0f);
				CheckEyeRange("maxPitch", settings.maxPitch.degrees, 0, 89.0f);
				CheckEyeRange("trackRate", settings.trackRate, 0, 1000.0f);
				CheckEyeRange("saccadeSeconds", settings.saccadeSeconds, 0.05f, 60.0f);
				CheckEyeRange("saccadeAmplitude", settings.saccadeAmplitude.degrees, 0, 10.0f);
				eyeSettings = settings;
				lookSettings.eyeYawLimit = settings.maxYaw.degrees;
				lookSettings.eyePitchLimit = settings.maxPitch.degrees;
				if (settings.saccadeAmplitude.degrees == 0)
				{
					saccadeOffset = YawPitch{ 0, 0 };
				}
			}

			const EyeSettings& GetEyeSettings() const override
			{
				return eyeSettings;
			}

			void SetLeanSpine(cstr spineBones) override
			{
				cstr fn = "IDollRig.SetLeanSpine";
				std::vector<BoneIndex> spine;
				ParseBones(fn, spineBones, spine);
				if (spine.size() > MAX_SPINE_BONES)
				{
					Throw(0, "%s: '%s' names %llu bones. The most is %d", fn, spineBones, (unsigned long long) spine.size(), (int)MAX_SPINE_BONES);
				}

				for (size_t i = 1; i < spine.size(); i++)
				{
					if (!IsDescendant(spine[i], spine[i - 1]))
					{
						Throw(0, "%s: in '%s' bone '%s' is not a descendant of '%s'", fn, spineBones, names[spine[i].value].c_str(), names[spine[i - 1].value].c_str());
					}
				}

				if (pelvis)
				{
					for (BoneIndex b : spine)
					{
						for (const BoneChain2& leg : legs)
						{
							if (b == leg.root || IsDescendant(leg.root, b))
							{
								Throw(0, "%s: '%s' carries the leg from '%s', so leaning it would undo foot planting. Give the spine bones above the legs", fn, names[b.value].c_str(), names[leg.root.value].c_str());
							}
						}
					}
				}

				leanSpine = spine;
			}

			void SetBodyLean(Degrees pitchForward, Degrees rollLeft) override
			{
				if (!isfinite(pitchForward.degrees) || !isfinite(rollLeft.degrees) || fabsf(pitchForward.degrees) > 45.0f || fabsf(rollLeft.degrees) > 45.0f)
				{
					Throw(0, "IDollRig.SetBodyLean: the pitch (%g) and roll (%g) have to be finite and within 45 degrees", pitchForward.degrees, rollLeft.degrees);
				}
				leanGoalPitch = Radians(pitchForward);
				leanGoalRoll = Radians(rollLeft);
			}

			void SetBodyTwist(Degrees yawLeft) override
			{
				if (!isfinite(yawLeft.degrees) || fabsf(yawLeft.degrees) > 120.0f)
				{
					Throw(0, "IDollRig.SetBodyTwist: the yaw (%g) has to be finite and within 120 degrees", yawLeft.degrees);
				}
				bodyTwist = Radians(yawLeft);
			}

			void SetHipSway(float metresToLeft) override
			{
				if (!isfinite(metresToLeft) || fabsf(metresToLeft) > 0.5f)
				{
					Throw(0, "IDollRig.SetHipSway: the sway (%g) has to be finite and within half a metre", metresToLeft);
				}
				hipSway = metresToLeft;
			}

			static void CheckRate(cstr functionName, cstr name, float value, float limit)
			{
				if (!isfinite(value) || fabsf(value) > limit)
				{
					Throw(0, "%s: %s was %g. It has to be finite and within %g", functionName, name, value, limit);
				}
			}

			void ApplySpineImpulse(Degrees pitchRate, Degrees rollRate, Degrees yawRate) override
			{
				cstr fn = "IDollRig.ApplySpineImpulse";
				CheckRate(fn, "pitchRate", pitchRate.degrees, 10000.0f);
				CheckRate(fn, "rollRate", rollRate.degrees, 10000.0f);
				CheckRate(fn, "yawRate", yawRate.degrees, 10000.0f);
				if (leanSpine.empty())
				{
					Throw(0, "%s: the rig has no lean spine for the spring to turn. Give it one with SetLeanSpine (IDollHouse.SetWalkSpine)", fn);
				}
				spineSpring.v[0] += Radians(pitchRate);
				spineSpring.v[1] += Radians(rollRate);
				spineSpring.v[2] += Radians(yawRate);
			}

			void ApplyHeadImpulse(Degrees pitchRate, Degrees yawRate) override
			{
				cstr fn = "IDollRig.ApplyHeadImpulse";
				CheckRate(fn, "pitchRate", pitchRate.degrees, 10000.0f);
				CheckRate(fn, "yawRate", yawRate.degrees, 10000.0f);
				if (lookChain.empty())
				{
					Throw(0, "%s: the rig has no look-at chain for the spring to turn. Give it one with SetLookAtBones", fn);
				}
				headSpring.v[0] += Radians(pitchRate);
				headSpring.v[2] += Radians(yawRate);
			}

			void ApplyLimbImpulse(cstr chainBones, cr_vec3 worldVelocity) override
			{
				cstr fn = "IDollRig.ApplyLimbImpulse";
				CheckRate(fn, "velocity.x", worldVelocity.x, 100.0f);
				CheckRate(fn, "velocity.y", worldVelocity.y, 100.0f);
				CheckRate(fn, "velocity.z", worldVelocity.z, 100.0f);
				if (Length(worldVelocity) > 100.0f)
				{
					Throw(0, "%s: the velocity was faster than 100 m/s", fn);
				}

				BoneChain2 chain = ParseChain2(fn, chainBones);
				LimbSpring* slot = nullptr;
				for (auto& ls : limbSprings)
				{
					if (ls.isInUse && ls.chain == chain)
					{
						slot = &ls;
						break;
					}
				}

				if (!slot)
				{
					for (auto& ls : limbSprings)
					{
						if (!ls.isInUse)
						{
							slot = &ls;
							slot->chain = chain;
							slot->x = Vec3{ 0, 0, 0 };
							slot->v = Vec3{ 0, 0, 0 };
							slot->isInUse = true;
							break;
						}
					}
				}

				if (!slot)
				{
					Throw(0, "%s: there is no room for a spring on '%s'. %d limbs have springs that have not settled", fn, chainBones, (int)MAX_LIMBS);
				}

				slot->v += worldVelocity;
			}

			void SetSpringSettings(const SpringSettings& settings) override
			{
				cstr fn = "IDollRig.SetSpringSettings";
				auto check = [fn](cstr name, float value, float lo, float hi)
					{
						if (!isfinite(value) || value < lo || value > hi)
						{
							Throw(0, "%s: %s was %g. It has to be from %g to %g", fn, name, value, lo, hi);
						}
					};
				check("stiffness", settings.stiffness, 1.0f, 10000.0f);
				check("damping", settings.damping, 0, 1000.0f);
				check("maxAngle", settings.maxAngle.degrees, 0, 89.0f);
				check("maxOffset", settings.maxOffset, 0, 1.0f);
				springSettings = settings;
			}

			const SpringSettings& GetSpringSettings() const override
			{
				return springSettings;
			}

			void SetBreathingBones(cstr chestBones, cstr shoulderBones) override
			{
				cstr fn = "IDollRig.SetBreathingBones";
				std::vector<BoneIndex> chest, shoulders;
				ParseBones(fn, chestBones, chest);
				ParseBones(fn, shoulderBones, shoulders);
				if (chest.size() > MAX_SPINE_BONES)
				{
					Throw(0, "%s: '%s' names %llu chest bones. The most is %d", fn, chestBones, (unsigned long long) chest.size(), (int)MAX_SPINE_BONES);
				}

				if (shoulders.size() > 4)
				{
					Throw(0, "%s: '%s' names %llu shoulder bones. The most is 4", fn, shoulderBones, (unsigned long long) shoulders.size());
				}

				for (size_t i = 1; i < chest.size(); i++)
				{
					if (!IsDescendant(chest[i], chest[i - 1]))
					{
						Throw(0, "%s: in '%s' bone '%s' is not a descendant of '%s'", fn, chestBones, names[chest[i].value].c_str(), names[chest[i - 1].value].c_str());
					}
				}

				if (pelvis)
				{
					for (BoneIndex b : chest)
					{
						for (const BoneChain2& leg : legs)
						{
							if (b == leg.root || IsDescendant(leg.root, b))
							{
								Throw(0, "%s: '%s' carries the leg from '%s', so breathing with it would undo foot planting. Give chest bones above the legs", fn, names[b.value].c_str(), names[leg.root.value].c_str());
							}
						}
					}
				}

				breathChest = chest;
				breathShoulders = shoulders;
			}

			void SetBreathingSettings(const BreathingSettings& settings) override
			{
				cstr fn = "IDollRig.SetBreathingSettings";
				auto check = [fn](cstr name, float value, float lo, float hi)
					{
						if (!isfinite(value) || value < lo || value > hi)
						{
							Throw(0, "%s: %s was %g. It has to be from %g to %g", fn, name, value, lo, hi);
						}
					};
				check("rateHz", settings.rateHz, 0.01f, 5.0f);
				check("chestPitch", settings.chestPitch.degrees, 0, 10.0f);
				check("shoulderLift", settings.shoulderLift, 0, 0.05f);
				check("exertedRateScale", settings.exertedRateScale, 1.0f, 5.0f);
				check("exertedDepthScale", settings.exertedDepthScale, 1.0f, 5.0f);
				check("exertion", settings.exertion, 0, 1.0f);
				if (!settings.enabled)
				{
					breathPhase = 0;
				}
				breathingSettings = settings;
			}

			const BreathingSettings& GetBreathingSettings() const override
			{
				return breathingSettings;
			}

			void SetExertion(float value) override
			{
				if (!isfinite(value))
				{
					Throw(0, "IDollRig.SetExertion: the exertion was not finite");
				}
				exertion = Clamp01(value);
			}

			void SetLookAt(cr_vec3 worldTarget, float weight) override
			{
				if (!isfinite(worldTarget.x) || !isfinite(worldTarget.y) || !isfinite(worldTarget.z))
				{
					Throw(0, "IDollRig.SetLookAt: the target was not finite");
				}

				if (lookChain.empty() && eyes.empty())
				{
					Throw(0, "IDollRig.SetLookAt: the rig has no look-at bones. Give it the look-at chain and the eyes with SetLookAtBones");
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
				eyeSettings.maxYaw = Degrees{ settings.eyeYawLimit };
				eyeSettings.maxPitch = Degrees{ settings.eyePitchLimit };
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

				for (BoneIndex s : reachSpine)
				{
					if (s == left.root || s == right.root || IsDescendant(left.root, s) || IsDescendant(right.root, s))
					{
						Throw(0, "IDollRig.SetFootBones: the reach spine bone '%s' carries the legs, so its follow-through would undo foot planting. Give SetReachSpine bones above the legs", names[s.value].c_str());
					}
				}

				for (BoneIndex s : leanSpine)
				{
					if (s == left.root || s == right.root || IsDescendant(left.root, s) || IsDescendant(right.root, s))
					{
						Throw(0, "IDollRig.SetFootBones: the lean spine bone '%s' carries the legs, so leaning it would undo foot planting. Give SetLeanSpine bones above the legs", names[s.value].c_str());
					}
				}

				legs[0] = left;
				legs[1] = right;
				pelvis = hips;
				hasFootHistory = false;
				MeasureSoles();
				UpdateGuessedForward();
			}

			// The sole points of each foot at the bind pose, on the model's z = 0 under the ankle and under the ball, put into the ankle bone's space so they ride the animated foot
			void MeasureSoles()
			{
				for (int k = 0; k < 2; k++)
				{
					BoneIndex ankle = legs[k].end;
					Matrix4x4 toAnkle = InvertMatrix(bindWorld[ankle.value]);
					Vec3 a = BindOrigin(ankle);
					soleHeel[k] = TransformedPosition(toAnkle, Vec3{ a.x, a.y, 0 });

					// The ball is the child of the ankle furthest from it across the floor, so helper bones about the ankle, such as twist or volume bones, are passed over
					float furthest = 0;
					Vec3 ball{ 0, 0, 0 };
					for (size_t i = (size_t)ankle.value + 1; i < parents.size(); i++)
					{
						if (parents[i] == ankle.value)
						{
							Vec3 c = BindOrigin(BoneIndex((int32)i));
							float across = (c.x - a.x) * (c.x - a.x) + (c.y - a.y) * (c.y - a.y);
							if (across > furthest)
							{
								furthest = across;
								ball = c;
							}
						}
					}

					hasSoleBall[k] = furthest > 0;
					if (hasSoleBall[k])
					{
						soleBall[k] = TransformedPosition(toAnkle, Vec3{ ball.x, ball.y, 0 });
					}
				}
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
				if (!isfinite(settings.maxPelvisLift) || settings.maxPelvisLift < 0 || settings.maxPelvisLift > 2.0f)
				{
					Throw(0, "IDollRig.SetFootSettings: maxPelvisLift was %g. It has to be from 0 to 2 metres", settings.maxPelvisLift);
				}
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

				Limb& slot = LimbSlot("IDollRig.SetLimbTarget", chainBones, chain);
				ForgetContact(slot);
				slot.isBending = false;
				slot.targetAnchor = BoneIndex::Invalid();
				slot.worldTarget = worldTarget;
				slot.worldPole = worldPole;
				slot.goalWeight = Clamp01(weight);
			}

			// The slot of the chain, or a new one, with its weights at 0. Throws if there is no room
			[[nodiscard]] Limb& LimbSlot(cstr functionName, cstr chainBones, const BoneChain2& chain)
			{
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						return limb;
					}
				}

				for (auto& limb : limbs)
				{
					if (!limb.isInUse)
					{
						limb = Limb{};
						limb.isInUse = true;
						limb.chain = chain;
						limb.endOffset = RememberedEndOffset(chain);
						limb.endFrameLocal = ComputeEndFrame(chain);
						limb.bindRelation = TransposeMatrix(RotationPart(bindWorld[chain.mid.value])) * RotationPart(bindWorld[chain.end.value]);
						return limb;
					}
				}

				Throw(0, "%s: there is no room for '%s'. A rig has at most %d limbs. Clear one with ClearLimbTarget", functionName, chainBones, (int)MAX_LIMBS);
			}

			// The bones directly under the bone
			void GetChildren(BoneIndex bone, std::vector<BoneIndex>& children) const
			{
				children.clear();
				for (int32 i = bone.value + 1; i < (int32)parents.size(); i++)
				{
					if (parents[i] == bone.value)
					{
						children.push_back(BoneIndex(i));
					}
				}
			}

			// The child with the most descendants, so a finger chain goes on down the finger rather than into a helper bone such as a bulge corrective. Invalid if there are no children
			[[nodiscard]] BoneIndex MainChild(BoneIndex bone) const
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
			[[nodiscard]] bool TryGetBindBendAxis(const BoneIndex* chain, int32 count, OUT Vec3& unitAxis) const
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

				return TryUnit(sum, OUT unitAxis);
			}

			// The fingers, palm and their cross product of the end bone of the chain, as the columns of a rotation in the end bone's space. See SetLimbEndOrientation in rococo.dolls.ik.h
			[[nodiscard]] Matrix4x4 ComputeEndFrame(const BoneChain2& chain) const
			{
				BoneIndex end = chain.end;
				Vec3 origin = BindOrigin(end);

				// The fingers point to the mean of the descendants, else along the middle bone
				Vec3 sum{ 0, 0, 0 };
				int32 count = 0;
				for (int32 i = end.value + 1; i < (int32)parents.size(); i++)
				{
					if (IsDescendant(BoneIndex(i), end))
					{
						sum += BindOrigin(BoneIndex(i));
						count++;
					}
				}

				Vec3 fingers;
				if (count == 0 || !TryUnit(sum * (1.0f / (float)count) - origin, OUT fingers))
				{
					if (!TryUnit(origin - BindOrigin(chain.mid), OUT fingers))
					{
						fingers = modelForward;
					}
				}

				// The palm faces the way the finger chains bend: each chain goes from the end down the main child of each bone. Chains that bend another way from the rest, such as a thumb, are left out
				std::vector<BoneIndex> children;
				GetChildren(end, children);
				std::vector<Vec3> axes;
				for (BoneIndex child : children)
				{
					// The chain starts at the child, as the step from the end to a finger root is the splay of the finger, not its bend
					BoneIndex chainBones[16];
					int32 n = 0;
					for (BoneIndex b = child; b && n < 16; b = MainChild(b))
					{
						chainBones[n++] = b;
					}

					Vec3 axis;
					if (TryGetBindBendAxis(chainBones, n, OUT axis))
					{
						axes.push_back(axis);
					}
				}

				Vec3 meanAxis{ 0, 0, 0 };
				for (auto& a : axes) meanAxis += a;

				Vec3 unitMean;
				Vec3 palm;
				bool hasPalm = false;
				if (TryUnit(meanAxis, OUT unitMean))
				{
					Vec3 agreed{ 0, 0, 0 };
					for (auto& a : axes)
					{
						if (Dot(a, unitMean) > 0.5f) agreed += a; // within 60 degrees
					}

					Vec3 bendAxis;
					hasPalm = (TryUnit(agreed, OUT bendAxis) || TryUnit(meanAxis, OUT bendAxis)) && TryUnit(Cross(bendAxis, fingers), OUT palm);
				}

				Matrix4x4 frame;
				if (!(hasPalm && TryMakeFrame(fingers, palm, OUT frame)) && !TryMakeFrame(fingers, modelForward, OUT frame) && !TryMakeFrame(fingers, MODEL_UP * -1.0f, OUT frame))
				{
					frame = Matrix4x4::Identity();
				}

				return TransposeMatrix(RotationPart(bindWorld[end.value])) * frame;
			}

			void SetLimbEndOrientation(cstr chainBones, cr_vec3 worldFingers, cr_vec3 worldPalm, float weight) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetLimbEndOrientation", chainBones);

				Matrix4x4 frame;
				if (!TryMakeFrame(worldFingers, worldPalm, OUT frame))
				{
					Throw(0, "IDollRig.SetLimbEndOrientation: the fingers (%g, %g, %g) and palm (%g, %g, %g) have to be finite, non zero and not parallel", worldFingers.x, worldFingers.y, worldFingers.z, worldPalm.x, worldPalm.y, worldPalm.z);
				}

				if (!isfinite(weight))
				{
					Throw(0, "IDollRig.SetLimbEndOrientation: the weight was not finite");
				}

				Limb& slot = LimbSlot("IDollRig.SetLimbEndOrientation", chainBones, chain);
				ForgetContact(slot);
				slot.endAnchor = BoneIndex::Invalid();
				slot.worldFingers = worldFingers;
				slot.worldPalm = worldPalm;
				slot.endGoalWeight = Clamp01(weight);
			}

			void SetLimbEndOffset(cstr chainBones, cr_vec3 localOffset) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetLimbEndOffset", chainBones);
				if (!isfinite(localOffset.x) || !isfinite(localOffset.y) || !isfinite(localOffset.z) || Length(localOffset) > 1.0f)
				{
					Throw(0, "IDollRig.SetLimbEndOffset: the offset (%g, %g, %g) has to be finite and at most a metre long", localOffset.x, localOffset.y, localOffset.z);
				}

				RememberEndOffset(chainBones, chain, localOffset);

				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						limb.endOffset = localOffset;
					}
				}
			}

			void SetFootBallTurn(cstr chainBones, cr_vec3 worldAxis, Degrees angle) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetFootBallTurn", chainBones);
				Vec3 unit;
				if (!isfinite(worldAxis.x) || !isfinite(worldAxis.y) || !isfinite(worldAxis.z) || !TryUnit(worldAxis, OUT unit))
				{
					Throw(0, "IDollRig.SetFootBallTurn: the axis (%g, %g, %g) has to be finite and not zero", worldAxis.x, worldAxis.y, worldAxis.z);
				}

				if (!isfinite(angle.degrees) || fabsf(angle.degrees) > 90.0f)
				{
					Throw(0, "IDollRig.SetFootBallTurn: the angle %g degrees has to be finite and within 90 degrees", angle.degrees);
				}

				for (auto& t : ballTurns)
				{
					if (t.isInUse && t.chain == chain)
					{
						t.worldAxis = unit;
						t.radians = Radians(angle);
						t.isInUse = angle.degrees != 0; // zero is the default, which is forgotten
						return;
					}
				}

				if (angle.degrees == 0)
				{
					return;
				}

				for (auto& t : ballTurns)
				{
					if (!t.isInUse)
					{
						t.chain = chain;
						t.worldAxis = unit;
						t.radians = Radians(angle);
						t.isInUse = true;
						return;
					}
				}

				Throw(0, "IDollRig.SetFootBallTurn: there is no room for '%s'. A rig keeps the ball turns of at most %d chains. Set the turn of one to zero to free it", chainBones, (int)(2 * MAX_LIMBS));
			}

			// The child of the end bone furthest from it across the floor at the bind pose, as MeasureSoles takes the ball, or an invalid index if the bone has no child
			[[nodiscard]] BoneIndex BallOf(BoneIndex end) const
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

			// The ball bones of the chains turn about their axes, after the limbs and the end orientations are solved, so they turn the foot as it was placed
			void SolveBallTurns(cr_m4x4 inverseModel)
			{
				for (const auto& t : ballTurns)
				{
					if (!t.isInUse)
					{
						continue;
					}

					BoneIndex ball = BallOf(t.chain.end);
					Vec3 axis;
					if (ball && TryUnit(TransformedDirection(inverseModel, t.worldAxis), OUT axis))
					{
						RotateBone(ball, RotationAboutAxis(axis, t.radians));
					}
				}
			}

			[[nodiscard]] Vec3 RememberedEndOffset(const BoneChain2& chain) const
			{
				for (auto& e : endOffsets)
				{
					if (e.isInUse && e.chain == chain)
					{
						return e.offset;
					}
				}
				return Vec3{ 0, 0, 0 };
			}

			// A zero offset forgets the chain's entry, as zero is the default
			void RememberEndOffset(cstr chainBones, const BoneChain2& chain, cr_vec3 offset)
			{
				bool isZero = offset.x == 0 && offset.y == 0 && offset.z == 0;
				for (auto& e : endOffsets)
				{
					if (e.isInUse && e.chain == chain)
					{
						e.offset = offset;
						e.isInUse = !isZero;
						return;
					}
				}

				if (isZero)
				{
					return;
				}

				for (auto& e : endOffsets)
				{
					if (!e.isInUse)
					{
						e.chain = chain;
						e.offset = offset;
						e.isInUse = true;
						return;
					}
				}

				Throw(0, "IDollRig.SetLimbEndOffset: there is no room for '%s'. A rig keeps the end offsets of at most %d chains. Set the offset of one to zero to free it", chainBones, (int)(2 * MAX_LIMBS));
			}

			// The anchor of SetLimbTargetOnBone and SetLimbEndOrientationOnBone. Throws if it is not found, or is in the chain or carried by its root, as it would then move with the limb it places
			[[nodiscard]] BoneIndex ParseAnchor(cstr functionName, cstr chainBones, const BoneChain2& chain, cstr anchorBone) const
			{
				BoneIndex anchor = FindBone(anchorBone ? anchorBone : "");
				if (!anchor)
				{
					Throw(0, "%s: the skeleton has no anchor bone '%s'", functionName, anchorBone ? anchorBone : "");
				}

				if (anchor == chain.root || anchor == chain.mid || anchor == chain.end || IsDescendant(anchor, chain.root))
				{
					Throw(0, "%s: the anchor bone '%s' moves with the limb '%s', so the limb cannot reach for it", functionName, anchorBone, chainBones);
				}

				return anchor;
			}

			void SetLimbTargetOnBone(cstr chainBones, cstr anchorBone, cr_vec3 anchorPoint, cr_vec3 worldPole, float weight) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetLimbTargetOnBone", chainBones);
				BoneIndex anchor = ParseAnchor("IDollRig.SetLimbTargetOnBone", chainBones, chain, anchorBone);

				if (!isfinite(anchorPoint.x) || !isfinite(anchorPoint.y) || !isfinite(anchorPoint.z) || !isfinite(worldPole.x) || !isfinite(worldPole.y) || !isfinite(worldPole.z) || !isfinite(weight))
				{
					Throw(0, "IDollRig.SetLimbTargetOnBone: the point, pole and weight have to be finite");
				}

				Limb& slot = LimbSlot("IDollRig.SetLimbTargetOnBone", chainBones, chain);
				ForgetContact(slot);
				slot.isBending = false;
				slot.targetAnchor = anchor;
				slot.anchorTarget = anchorPoint;
				slot.worldPole = worldPole;
				slot.goalWeight = Clamp01(weight);
			}

			void SetLimbEndOrientationOnBone(cstr chainBones, cstr anchorBone, cr_vec3 anchorFingers, cr_vec3 anchorPalm, float weight) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetLimbEndOrientationOnBone", chainBones);
				BoneIndex anchor = ParseAnchor("IDollRig.SetLimbEndOrientationOnBone", chainBones, chain, anchorBone);

				Matrix4x4 frame;
				if (!TryMakeFrame(anchorFingers, anchorPalm, OUT frame))
				{
					Throw(0, "IDollRig.SetLimbEndOrientationOnBone: the fingers (%g, %g, %g) and palm (%g, %g, %g) have to be finite, non zero and not parallel", anchorFingers.x, anchorFingers.y, anchorFingers.z, anchorPalm.x, anchorPalm.y, anchorPalm.z);
				}

				if (!isfinite(weight))
				{
					Throw(0, "IDollRig.SetLimbEndOrientationOnBone: the weight was not finite");
				}

				Limb& slot = LimbSlot("IDollRig.SetLimbEndOrientationOnBone", chainBones, chain);
				ForgetContact(slot);
				slot.endAnchor = anchor;
				slot.anchorFingers = anchorFingers;
				slot.anchorPalm = anchorPalm;
				slot.endGoalWeight = Clamp01(weight);
			}

			// A target or orientation set on a limb with a hand contact replaces the contact: its turn eases out, unless an orientation is being set, and the limb eases at HandSettings.limbBlendRate again
			static void ForgetContact(Limb& slot)
			{
				if (slot.HasContact())
				{
					slot.contact.kind = EHandContactKind::None;
					slot.endGoalWeight = 0;
					slot.isBending = false;
					slot.isContactClamped = false;
				}
			}

			void SetLimbTargetBending(cstr chainBones, cr_vec3 worldTarget, float weight) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SetLimbTargetBending", chainBones);

				if (!isfinite(worldTarget.x) || !isfinite(worldTarget.y) || !isfinite(worldTarget.z) || !isfinite(weight))
				{
					Throw(0, "IDollRig.SetLimbTargetBending: the target and weight have to be finite");
				}

				Limb& slot = LimbSlot("IDollRig.SetLimbTargetBending", chainBones, chain);
				ForgetContact(slot);
				slot.isBending = true;
				slot.targetAnchor = BoneIndex::Invalid();
				slot.worldTarget = worldTarget;
				slot.goalWeight = Clamp01(weight);
			}

			[[nodiscard]] static bool IsFinite3(cr_vec3 v)
			{
				return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
			}

			void SetHandContact(cstr chainBones, const HandContactTarget& target) override
			{
				cstr fn = "IDollRig.SetHandContact";
				BoneChain2 chain = ParseChain2(fn, chainBones);

				if (target.kind == EHandContactKind::None)
				{
					ClearHandContact(chainBones);
					return;
				}

				switch (target.kind)
				{
				case EHandContactKind::WallBrace:
				case EHandContactKind::LedgeGrab:
				case EHandContactKind::DoorHandle:
				case EHandContactKind::PropReach:
				case EHandContactKind::Poke:
					break;
				default:
					Throw(0, "%s: unknown contact kind %d for '%s'", fn, (int)target.kind, chainBones);
				}

				if (!IsFinite3(target.worldPoint) || !IsFinite3(target.worldNormal) || !IsFinite3(target.worldUp) || !isfinite(target.weight))
				{
					Throw(0, "%s: the point (%g, %g, %g), normal (%g, %g, %g), up (%g, %g, %g) and weight (%g) of '%s' have to be finite", fn, target.worldPoint.x, target.worldPoint.y, target.worldPoint.z,
						target.worldNormal.x, target.worldNormal.y, target.worldNormal.z, target.worldUp.x, target.worldUp.y, target.worldUp.z, target.weight, chainBones);
				}

				if (!isfinite(target.blendRate) || target.blendRate < 0 || target.blendRate > 1000.0f)
				{
					Throw(0, "%s: blendRate was %g. It has to be from 0 to 1000", fn, target.blendRate);
				}

				if (!isfinite(target.maxReachFraction) || target.maxReachFraction < 0.1f || target.maxReachFraction > 1.0f)
				{
					Throw(0, "%s: maxReachFraction was %g. It has to be from 0.1 to 1", fn, target.maxReachFraction);
				}

				if (!isfinite(target.palmOffset) || target.palmOffset < 0 || target.palmOffset > 0.5f)
				{
					Throw(0, "%s: palmOffset was %g. It has to be from 0 to 0.5 metres", fn, target.palmOffset);
				}

				Vec3 normal;
				if (!TryUnit(target.worldNormal, OUT normal))
				{
					Throw(0, "%s: the normal of the contact of '%s' is zero", fn, chainBones);
				}

				Matrix4x4 frame;
				if (!TryMakeFrame(normal, target.worldUp, OUT frame))
				{
					Throw(0, "%s: the up (%g, %g, %g) of the contact of '%s' is zero or parallel to its normal (%g, %g, %g)", fn, target.worldUp.x, target.worldUp.y, target.worldUp.z, chainBones, normal.x, normal.y, normal.z);
				}

				Limb& slot = LimbSlot(fn, chainBones, chain);
				if (!slot.HasContact())
				{
					slot.isContactSolved = false;
				}
				slot.targetAnchor = BoneIndex::Invalid();
				slot.endAnchor = BoneIndex::Invalid();
				slot.isBending = true;
				slot.contact = target;
				slot.contact.worldNormal = normal;
				slot.goalWeight = Clamp01(target.weight);
				slot.endGoalWeight = slot.goalWeight;

				// Its goals now, so a solve before the next pose sees a sensible target. Solve puts them in place for the pose
				slot.worldTarget = ContactPalmPoint(slot.contact);
				ContactDirections(slot.contact, OUT slot.worldFingers, OUT slot.worldPalm);
			}

			void ClearHandContact(cstr chainBones) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.ClearHandContact", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain && limb.HasContact())
					{
						// The contact stays, so the hand eases off it at its own rate, from where it is
						limb.goalWeight = 0;
						limb.endGoalWeight = 0;
					}
				}
			}

			bool HasHandContact(cstr chainBones) const override
			{
				BoneChain2 chain = ParseChain2("IDollRig.HasHandContact", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain && limb.HasContact())
					{
						return true;
					}
				}
				return false;
			}

			HandContactStatus GetHandContactStatus(cstr chainBones) const override
			{
				BoneChain2 chain = ParseChain2("IDollRig.GetHandContactStatus", chainBones);
				HandContactStatus status;
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain && limb.HasContact())
					{
						status.hasContact = true;
						status.isSolved = limb.isContactSolved;
						status.isClamped = limb.isContactSolved && limb.isContactClamped;
						status.weight = limb.weight;
						status.goalWeight = limb.goalWeight;
						status.gap = limb.isContactSolved ? limb.contactGap : 0.0f;
						status.effectorWorld = limb.isContactSolved ? TransformedPosition(lastModel, limb.contactEffector) : Vec3{ 0, 0, 0 };
						break;
					}
				}
				return status;
			}

			// The world of a bone of the pose, from its ancestors' locals and IK corrections
			[[nodiscard]] Matrix4x4 PoseWorld(const ISkeletonPose& pose, int32 bone) const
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

			LimbMeasure MeasureLimb(const ISkeletonPose& pose, cr_m4x4 model, cstr chainBones) const override
			{
				BoneChain2 chain = ParseChain2("IDollRig.MeasureLimb", chainBones);
				if (pose.BoneCount() != (int32)parents.size())
				{
					Throw(0, "IDollRig.MeasureLimb: the pose has %d bones, but the rig was made for %d", pose.BoneCount(), (int32)parents.size());
				}

				LimbMeasure m;
				m.rootWorld = TransformedPosition(model, PoseWorld(pose, chain.root.value).GetPosition());
				Vec3 root = bindWorld[chain.root.value].GetPosition();
				Vec3 mid = bindWorld[chain.mid.value].GetPosition();
				Vec3 end = bindWorld[chain.end.value].GetPosition();
				m.length = Length(mid - root) + Length(end - mid) + Length(RememberedEndOffset(chain));
				return m;
			}

			Vec3 GetLimbEndOffset(cstr chainBones) const override
			{
				return RememberedEndOffset(ParseChain2("IDollRig.GetLimbEndOffset", chainBones));
			}

			// Where the palm point goes for a contact with a unit normal: off the surface by palmOffset, along the normal, or for a ledge along the up, as the palm lies on its top
			[[nodiscard]] static Vec3 ContactPalmPoint(const HandContactTarget& c)
			{
				if (c.kind == EHandContactKind::LedgeGrab)
				{
					Vec3 up = c.worldUp - c.worldNormal * Dot(c.worldUp, c.worldNormal);
					Vec3 unitUp;
					if (TryUnit(up, OUT unitUp))
					{
						return c.worldPoint + unitUp * c.palmOffset;
					}
				}
				return c.worldPoint + c.worldNormal * c.palmOffset;
			}

			// The world finger and palm directions of a contact, from its unit normal and its up, by kind. See EHandContactKind
			static void ContactDirections(const HandContactTarget& c, OUT Vec3& fingers, OUT Vec3& palm)
			{
				Vec3 n = c.worldNormal;
				Vec3 up = c.worldUp - n * Dot(c.worldUp, n);
				Vec3 unitUp;
				if (!TryUnit(up, OUT unitUp))
				{
					unitUp = AnyPerpendicular(n);
				}

				switch (c.kind)
				{
				case EHandContactKind::LedgeGrab:
					palm = unitUp * -1.0f;
					fingers = n * -1.0f;
					break;
				case EHandContactKind::DoorHandle:
					{
						palm = n * -1.0f;
						Vec3 across = Cross(unitUp, n);
						fingers = across.z > 1.0e-4f ? across * -1.0f : across; // down across a level handle
					}
					break;
				default:
					palm = n * -1.0f;
					fingers = unitUp;
					break;
				}
			}

			// Puts the goals of the hand contacts in place for the pose as it is now: the palm point's target on the surface, cut back to maxReachFraction of the limb's length from its root, and the turn of the hand
			void UpdateContactGoals(cr_m4x4 model, cr_m4x4 inverseModel)
			{
				for (auto& limb : limbs)
				{
					if (!limb.isInUse || !limb.HasContact())
					{
						continue;
					}

					const HandContactTarget& c = limb.contact;
					Vec3 goal = TransformedPosition(inverseModel, ContactPalmPoint(c));
					limb.contactGoal = goal;

					// The goal itself, so the reach follow-through turns towards the contact, not towards where the arm can get to now. ClampContactGoals cuts it back after the follow-through
					limb.worldTarget = TransformedPosition(model, goal);
					ContactDirections(c, OUT limb.worldFingers, OUT limb.worldPalm);
				}
			}

			// A contact beyond maxReachFraction of the limb from its root, as the reach follow-through left it, is reached for along the line to it, so the hand stops short of the surface
			void ClampContactGoals(cr_m4x4 model)
			{
				for (auto& limb : limbs)
				{
					if (!limb.isInUse || !limb.HasContact())
					{
						continue;
					}

					Vec3 goal = limb.contactGoal;
					Vec3 root = Position(limb.chain.root);
					Vec3 mid = Position(limb.chain.mid);
					float length = Length(mid - root) + Length(Position(limb.chain.end) - mid) + Length(limb.endOffset);
					float maxReach = length * limb.contact.maxReachFraction;
					Vec3 fromRoot = goal - root;
					float distance = Length(fromRoot);
					limb.isContactClamped = distance > maxReach && distance > 1.0e-6f;
					Vec3 reached = limb.isContactClamped ? root + fromRoot * (maxReach / distance) : goal;
					limb.worldTarget = TransformedPosition(model, reached);
				}
			}

			// How the hand contacts went, after the limbs are solved
			void ReportContacts()
			{
				for (auto& limb : limbs)
				{
					if (!limb.isInUse || !limb.HasContact())
					{
						continue;
					}

					report.contactsActive++;
					report.contactWeight = limb.weight > report.contactWeight ? limb.weight : report.contactWeight;
					limb.contactEffector = EndEffector(limb, RotationPart(world[limb.chain.end.value]));
					float gap = Length(limb.contactEffector - limb.contactGoal);
					limb.contactGap = gap;
					limb.isContactSolved = true;
					report.contactGap = gap > report.contactGap ? gap : report.contactGap;
					if (gap < 1.0e-3f && limb.weight >= 0.999f && limb.goalWeight > 0)
					{
						report.contactsReached++;
					}
				}
			}

			// A pole for a limb that bends as posed: in front of its middle joint, on the side it bends to now, or, straight, the side it bent to at the bind pose, turned with its root bone, or else forward
			[[nodiscard]] Vec3 BendingPole(const BoneChain2& chain) const
			{
				Vec3 a = Position(chain.root), b = Position(chain.mid), c = Position(chain.end);
				Vec3 along;
				if (TryUnit(c - a, OUT along))
				{
					Vec3 bend;
					Vec3 perpendicular = (b - a) - along * Dot(b - a, along);
					if (Length(perpendicular) > 0.01f && TryUnit(perpendicular, OUT bend))
					{
						return b + bend * 0.5f;
					}

					Vec3 ba = bindWorld[chain.root.value].GetPosition(), bb = bindWorld[chain.mid.value].GetPosition(), bc = bindWorld[chain.end.value].GetPosition();
					Vec3 bindAlong;
					if (TryUnit(bc - ba, OUT bindAlong))
					{
						Vec3 bindPerpendicular = (bb - ba) - bindAlong * Dot(bb - ba, bindAlong);
						if (Length(bindPerpendicular) > 0.005f)
						{
							// From the bind pose into the root bone's space, and out by where the root is now
							Vec3 local = TransformedDirection(TransposeMatrix(RotationPart(bindWorld[chain.root.value])), bindPerpendicular);
							Vec3 now = TransformedDirection(world[chain.root.value], local);
							Vec3 sideNow = now - along * Dot(now, along);
							if (TryUnit(sideNow, OUT bend))
							{
								return b + bend * 0.5f;
							}
						}
					}
				}
				return b + modelForward * 0.5f;
			}

			// ---- Posture ----

			void SetPosture(EPosture value) override
			{
				switch (value)
				{
				case EPosture::Standing:
				case EPosture::Crouching:
				case EPosture::Seated:
					break;
				default:
					Throw(0, "IDollRig.SetPosture: unknown posture %d", (int)value);
				}

				if (value != EPosture::Standing && (!pelvis || !legs[0].IsValid() || !legs[1].IsValid()))
				{
					Throw(0, "IDollRig.SetPosture: the rig has no foot bones. Call SetFootBones first, as the posture lowers the pelvis and bends the legs");
				}

				posture = value;
			}

			EPosture GetPosture() const override
			{
				return posture;
			}

			void SetPostureSettings(const PostureSettings& s) override
			{
				auto check = [](cstr name, float value, float lo, float hi)
					{
						if (!isfinite(value) || value < lo || value > hi)
						{
							Throw(0, "IDollRig.SetPostureSettings: %s was %g. It has to be from %g to %g", name, value, lo, hi);
						}
					};
				check("crouchDropMetres", s.crouchDropMetres, 0, 1.5f);
				check("seatDropMetres", s.seatDropMetres, 0, 1.5f);
				check("blendRate", s.blendRate, 0, 1000.0f);
				check("crouchSpeedFraction", s.crouchSpeedFraction, 0.05f, 1.0f);
				check("crouchSpinePitch", s.crouchSpinePitch.degrees, -60.0f, 60.0f);
				check("seatSpinePitch", s.seatSpinePitch.degrees, -60.0f, 60.0f);
				postureSettings = s;
			}

			const PostureSettings& GetPostureSettings() const override
			{
				return postureSettings;
			}

			float PostureSpeedFraction() const override
			{
				float crouched = Lerp(1.0f, postureSettings.crouchSpeedFraction, crouchBlend);
				return crouched * (1.0f - seatBlend);
			}

			[[nodiscard]] bool HasPosture() const
			{
				return posture != EPosture::Standing || crouchBlend > 0 || seatBlend > 0;
			}

			// Lowers the pelvis by the eased drop of the posture and solves the legs back to where their ankles were, each foot keeping its turn, with the knees bent forward over the feet
			void SolvePosture()
			{
				const PostureSettings& ps = postureSettings;
				float drop = crouchBlend * ps.crouchDropMetres + seatBlend * ps.seatDropMetres;
				report.crouchBlend = crouchBlend;
				report.seatBlend = seatBlend;
				if (!pelvis || !legs[0].IsValid() || !legs[1].IsValid() || !(drop > 0))
				{
					return;
				}

				Vec3 ankles[2];
				Matrix4x4 footRotation[2];
				for (int k = 0; k < 2; k++)
				{
					ankles[k] = Position(legs[k].end);
					footRotation[k] = RotationPart(world[legs[k].end.value]);
				}

				TranslateBone(pelvis, MODEL_UP * -drop);

				for (int k = 0; k < 2; k++)
				{
					const BoneChain2& leg = legs[k];
					Vec3 pole = Position(leg.mid) + modelForward * 0.5f;
					bool inReach = SolveChain(leg, ankles[k], pole);
					if (!inReach) report.limbsOutOfReach++;

					Matrix4x4 now = RotationPart(world[leg.end.value]);
					RotateBone(leg.end, footRotation[k] * TransposeMatrix(now));
				}

				report.postureDrop = drop;
			}
			Matrix4x4 LimbEndFrame(cstr chainBones) const override
			{
				BoneChain2 chain = ParseChain2("IDollRig.LimbEndFrame", chainBones);
				Matrix4x4 frame = ComputeEndFrame(chain);
				Vec3 offset = RememberedEndOffset(chain);
				frame.row0.w = offset.x;
				frame.row1.w = offset.y;
				frame.row2.w = offset.z;
				return frame;
			}

			// Puts the anchored goals of the limbs into the world from where their anchors are now in the solve
			void UpdateAnchoredGoals(cr_m4x4 model)
			{
				for (auto& limb : limbs)
				{
					if (!limb.isInUse)
					{
						continue;
					}

					if (limb.targetAnchor)
					{
						limb.worldTarget = TransformedPosition(model, TransformedPosition(world[limb.targetAnchor.value], limb.anchorTarget));
					}

					if (limb.endAnchor)
					{
						const Matrix4x4& a = world[limb.endAnchor.value];
						limb.worldFingers = TransformedDirection(model, TransformedDirection(a, limb.anchorFingers));
						limb.worldPalm = TransformedDirection(model, TransformedDirection(a, limb.anchorPalm));
					}
				}
			}

			// Parses "a b c; d e f" into fingers, with their bend axes. Throws on bad input
			void ParseGrip(cstr functionName, cstr fingerChains, OUT Grip& grip) const
			{
				grip = Grip{};
				if (fingerChains == nullptr || *fingerChains == 0)
				{
					Throw(0, "%s: no fingers were given", functionName);
				}

				std::vector<BoneIndex> bones;
				char segment[512];
				cstr p = fingerChains;
				while (*p)
				{
					size_t len = 0;
					while (p[len] && p[len] != ';') len++;
					if (len >= sizeof(segment))
					{
						Throw(0, "%s: a finger in '%s' was too long", functionName, fingerChains);
					}

					memcpy(segment, p, len);
					segment[len] = 0;
					p += len;
					if (*p == ';') p++;

					ParseBones(functionName, segment, bones);
					if (bones.empty())
					{
						continue; // blank between semicolons
					}

					if (grip.fingerCount == MAX_FINGERS)
					{
						Throw(0, "%s: '%s' has more than %d fingers", functionName, fingerChains, (int)MAX_FINGERS);
					}

					if (bones.size() > MAX_FINGER_JOINTS)
					{
						Throw(0, "%s: the finger '%s' has more than %d bones", functionName, segment, (int)MAX_FINGER_JOINTS);
					}

					Finger& f = grip.fingers[grip.fingerCount++];
					f.jointCount = (int32)bones.size();
					for (int32 i = 0; i < f.jointCount; i++)
					{
						if (i > 0 && !IsDescendant(bones[i], bones[i - 1]))
						{
							Throw(0, "%s: in the finger '%s' each bone has to be a descendant of the one before it", functionName, segment);
						}
						f.joints[i] = bones[i];
					}
				}

				if (grip.fingerCount == 0)
				{
					Throw(0, "%s: no fingers were given in '%s'", functionName, fingerChains);
				}

				// The bend axis of each finger, from the bone before its root, through its joints, to the main child of its last joint
				Vec3 axes[MAX_FINGERS];
				bool isBent[MAX_FINGERS];
				Vec3 sum{ 0, 0, 0 };
				for (int32 i = 0; i < grip.fingerCount; i++)
				{
					const Finger& f = grip.fingers[i];
					BoneIndex chain[MAX_FINGER_JOINTS + 2];
					int32 n = 0;
					int32 parent = parents[f.joints[0].value];
					if (parent >= 0) chain[n++] = BoneIndex(parent);
					for (int32 j = 0; j < f.jointCount; j++) chain[n++] = f.joints[j];
					BoneIndex tip = MainChild(f.joints[f.jointCount - 1]);
					if (tip) chain[n++] = tip;

					isBent[i] = TryGetBindBendAxis(chain, n, OUT axes[i]);
					if (isBent[i]) sum += axes[i];
				}

				Vec3 mean;
				if (!TryUnit(sum, OUT mean))
				{
					Throw(0, "%s: every finger of '%s' is straight at the bind pose, so the way they bend is not known", functionName, fingerChains);
				}

				for (int32 i = 0; i < grip.fingerCount; i++)
				{
					Finger& f = grip.fingers[i];
					Vec3 axis = axes[i];
					if (!isBent[i])
					{
						// The mean axis, made perpendicular to the finger
						Vec3 along;
						BoneIndex next = f.jointCount > 1 ? f.joints[1] : MainChild(f.joints[0]);
						bool isPerpendicular = next && TryUnit(BindOrigin(next) - BindOrigin(f.joints[0]), OUT along) && TryUnit(mean - along * Dot(mean, along), OUT axis);
						if (!isPerpendicular)
						{
							axis = mean;
						}
					}

					for (int32 j = 0; j < f.jointCount; j++)
					{
						Vec3 local = TransformedDirection(TransposeMatrix(RotationPart(bindWorld[f.joints[j].value])), axis);
						if (!TryUnit(local, OUT f.axisLocal[j]))
						{
							f.axisLocal[j] = Vec3{ 1, 0, 0 };
						}
					}
				}
			}

			void SetGrip(cstr fingerChains, float curl, float weight) override
			{
				if (!isfinite(curl) || !isfinite(weight))
				{
					Throw(0, "IDollRig.SetGrip: the curl and weight have to be finite");
				}

				Grip parsed;
				ParseGrip("IDollRig.SetGrip", fingerChains, OUT parsed);

				Grip* slot = nullptr;
				for (auto& g : grips)
				{
					if (g.isInUse && g.HasSameBones(parsed))
					{
						slot = &g;
						break;
					}
				}

				if (!slot)
				{
					for (auto& g : grips)
					{
						if (!g.isInUse)
						{
							slot = &g;
							*slot = parsed;
							slot->isInUse = true;
							// A new grip starts at its curl, and its weight eases in from 0
							slot->curl = Clamp01(curl);
							break;
						}
					}
				}

				if (!slot)
				{
					Throw(0, "IDollRig.SetGrip: there is no room for '%s'. A rig has at most %d grips. Clear one with ClearGrip", fingerChains, (int)MAX_GRIPS);
				}

				slot->goalCurl = Clamp01(curl);
				slot->goalWeight = Clamp01(weight);
			}

			float GripWeight(cstr fingerChains) const override
			{
				Grip parsed;
				ParseGrip("IDollRig.GripWeight", fingerChains, OUT parsed);
				for (auto& g : grips)
				{
					if (g.isInUse && g.HasSameBones(parsed))
					{
						return g.weight;
					}
				}
				return 0;
			}

			void ClearGrip(cstr fingerChains) override
			{
				Grip parsed;
				ParseGrip("IDollRig.ClearGrip", fingerChains, OUT parsed);
				for (auto& g : grips)
				{
					if (g.isInUse && g.HasSameBones(parsed))
					{
						g.goalWeight = 0;
					}
				}
			}

			// Throws if the spine cannot carry the reaching limb: see SetLimbReachBones and SetReachSpine in rococo.dolls.ik.h
			void ValidateReach(cstr functionName, const std::vector<BoneIndex>& spine, const BoneChain2& chain, BoneIndex clavicle) const
			{
				if (spine.empty())
				{
					return;
				}

				BoneIndex top = spine.back();
				BoneIndex carried = clavicle ? clavicle : chain.root;
				for (BoneIndex s : spine)
				{
					if (clavicle && s == clavicle)
					{
						Throw(0, "%s: the clavicle '%s' is in the reach spine. A clavicle turns on its own, after the spine", functionName, names[clavicle.value].c_str());
					}
				}

				if (!IsDescendant(carried, top))
				{
					Throw(0, "%s: the last spine bone '%s' is not an ancestor of '%s', so the spine cannot carry the limb", functionName, names[top.value].c_str(), names[carried.value].c_str());
				}
			}

			void SetLimbReachBones(cstr chainBones, cstr clavicleBone) override
			{
				cstr fn = "IDollRig.SetLimbReachBones";
				BoneChain2 chain = ParseChain2(fn, chainBones);

				std::vector<BoneIndex> clavicles;
				ParseBones(fn, clavicleBone, clavicles);
				if (clavicles.size() > 1)
				{
					Throw(0, "%s: '%s' has to name one clavicle bone, or be blank", fn, clavicleBone);
				}

				BoneIndex clavicle = clavicles.empty() ? BoneIndex::Invalid() : clavicles[0];
				if (clavicle && !IsDescendant(chain.root, clavicle))
				{
					Throw(0, "%s: the clavicle '%s' is not an ancestor of '%s', the root of '%s'", fn, names[clavicle.value].c_str(), names[chain.root.value].c_str(), chainBones);
				}

				ValidateReach(fn, reachSpine, chain, clavicle);

				for (auto& r : reaches)
				{
					if (r.isInUse && r.chain == chain)
					{
						r.clavicle = clavicle;
						r.isClearing = false;
						return;
					}
				}

				for (auto& r : reaches)
				{
					if (!r.isInUse)
					{
						r = ReachLimb{};
						r.isInUse = true;
						r.chain = chain;
						r.clavicle = clavicle;
						return;
					}
				}

				Throw(0, "%s: there is no room for '%s'. A rig has at most %d reaching limbs. Clear one with ClearLimbReachBones", fn, chainBones, (int)MAX_LIMBS);
			}

			void ClearLimbReachBones(cstr chainBones) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.ClearLimbReachBones", chainBones);
				for (auto& r : reaches)
				{
					if (r.isInUse && r.chain == chain)
					{
						// Eases out from where it is, and SolveReach frees it at 0
						r.isClearing = true;
						if (r.amount == 0) r = ReachLimb{};
					}
				}
			}

			void SetReachSpine(cstr spineBones) override
			{
				cstr fn = "IDollRig.SetReachSpine";
				std::vector<BoneIndex> spine;
				ParseBones(fn, spineBones, spine);
				if (spine.size() > MAX_SPINE_BONES)
				{
					Throw(0, "%s: '%s' names %llu bones. The most is %d", fn, spineBones, (unsigned long long) spine.size(), (int)MAX_SPINE_BONES);
				}

				for (size_t i = 1; i < spine.size(); i++)
				{
					if (!IsDescendant(spine[i], spine[i - 1]))
					{
						Throw(0, "%s: in '%s' bone '%s' is not a descendant of '%s'", fn, spineBones, names[spine[i].value].c_str(), names[spine[i - 1].value].c_str());
					}
				}

				if (pelvis)
				{
					for (BoneIndex b : spine)
					{
						for (const BoneChain2& leg : legs)
						{
							if (b == leg.root || IsDescendant(leg.root, b))
							{
								Throw(0, "%s: '%s' carries the leg from '%s', so its follow-through would undo foot planting. Give the spine bones above the legs", fn, names[b.value].c_str(), names[leg.root.value].c_str());
							}
						}
					}
				}

				for (auto& r : reaches)
				{
					if (r.isInUse)
					{
						ValidateReach(fn, spine, r.chain, r.clavicle);
					}
				}

				reachSpine = spine;
			}

			void SetReachSettings(const ReachSettings& settings) override
			{
				reachSettings = settings;
			}

			const ReachSettings& GetReachSettings() const override
			{
				return reachSettings;
			}

			void SetHandSettings(const HandSettings& settings) override
			{
				handSettings = settings;
			}

			const HandSettings& GetHandSettings() const override
			{
				return handSettings;
			}

			void ClearLimbTarget(cstr chainBones) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.ClearLimbTarget", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						// The target, pole, offset and orientation stay, so the limb eases back to the animation from where it is
						limb.goalWeight = 0;
						limb.endGoalWeight = 0;
					}
				}
			}

			void SnapLimbToTarget(cstr chainBones) override
			{
				BoneChain2 chain = ParseChain2("IDollRig.SnapLimbToTarget", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						limb.weight = limb.goalWeight;
						limb.endWeight = limb.endGoalWeight;
						return;
					}
				}
			}

			float LimbWeight(cstr chainBones) const override
			{
				BoneChain2 chain = ParseChain2("IDollRig.LimbWeight", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						return limb.weight;
					}
				}
				return 0;
			}

			void SetModelForward(cr_vec3 forward) override
			{
				Vec3 f;
				if (!TryUnit(Horizontal(forward), OUT f))
				{
					Throw(0, "IDollRig.SetModelForward: (%g, %g, %g) has no horizontal direction", forward.x, forward.y, forward.z);
				}
				modelForward = f;
				isForwardExplicit = true;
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
					if (limb.isInUse && !limb.IsIdle()) return true;
				}
				for (auto& g : grips)
				{
					if (g.isInUse && (g.goalWeight > 0 || g.weight > 0)) return true;
				}
				for (auto& r : reaches)
				{
					if (r.isInUse && r.amount > 0) return true;
				}
				if (!leanSpine.empty() && (leanGoalPitch != 0 || leanGoalRoll != 0 || leanPitch != 0 || leanRoll != 0)) return true;
				if (spineSpring.IsMoving() || headSpring.IsMoving()) return true;
				for (auto& ls : limbSprings)
				{
					if (ls.isInUse) return true;
				}
				for (auto& t : ballTurns)
				{
					if (t.isInUse) return true;
				}
				if (IsBreathing()) return true;
				if (HasPosture()) return true;
				return false;
			}

			[[nodiscard]] bool IsBreathing() const
			{
				return breathingSettings.enabled && (!breathChest.empty() || !breathShoulders.empty() || !leanSpine.empty());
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
				bool hasFloor[2] = { false, false };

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
						hasFloor[k] = true;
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

				// The pelvis drops by the lift of the lower foot, so that leg keeps the length the animation gave it, and the higher knee bends. It rises only when both feet are on higher floor
				float lower = smoothedLift[0] < smoothedLift[1] ? smoothedLift[0] : smoothedLift[1];
				float pelvisOffset = ClampRange(lower, -fabsf(fs.maxPelvisDrop), fabsf(fs.maxPelvisRaise)) * footWeight;
				float maxStretch = ClampRange(isfinite(fs.maxLegStretch) ? fs.maxLegStretch : 1.0f, 0.5f, 1.0f);

				// Push down: a foot the animation puts below its sole plane would go into the floor. Its target rises by the push, so it stays on the floor, and the pelvis rises by the deepest push, as the push lifts the body.
				// The other leg then reaches down for its own foot, and a foot it cannot reach lifts with the body (the stretch limit below)
				float push[2] = { 0, 0 };
				float pushLift = 0;
				if (fs.allowPelvisLift)
				{
					for (int k = 0; k < 2; k++)
					{
						if (!hasFloor[k])
						{
							continue;
						}

						const Matrix4x4& ankleWorld = world[legs[k].end.value];
						float lowest = TransformedPosition(ankleWorld, soleHeel[k]).z;
						if (hasSoleBall[k])
						{
							float ballZ = TransformedPosition(ankleWorld, soleBall[k]).z;
							lowest = ballZ < lowest ? ballZ : lowest;
						}
						push[k] = lowest < 0 ? -lowest : 0.0f;
						pushLift = push[k] > pushLift ? push[k] : pushLift;
					}
					pushLift = ClampRange(pushLift, 0.0f, fabsf(fs.maxPelvisLift)) * footWeight;
					pelvisOffset += pushLift;
				}

				Matrix4x4 footRotation[2];
				for (int k = 0; k < 2; k++)
				{
					footRotation[k] = RotationPart(world[legs[k].end.value]);
				}

				TranslateBone(pelvis, modelUp * pelvisOffset);

				for (int k = 0; k < 2; k++)
				{
					const BoneChain2& leg = legs[k];
					Vec3 target = ankles[k] + modelUp * ((smoothedLift[k] + push[k]) * footWeight);

					// A floor further down than the pelvis can drop would pull the leg straight. The leg reaches no further than maxLegStretch of its length, or than the animation had it, if that is further, so the knee keeps a bend
					Vec3 hip = Position(leg.root);
					float legLength = Length(Position(leg.mid) - hip) + Length(Position(leg.end) - Position(leg.mid));
					float animatedReach = Length(Position(leg.end) - hip); // the pelvis move carried the ankle with it
					float maxReach = animatedReach > legLength * maxStretch ? animatedReach : legLength * maxStretch;
					Vec3 fromHip = target - hip;
					float reach = Length(fromHip);
					bool isStretched = reach > maxReach + 1.0e-4f;
					if (isStretched)
					{
						target = hip + fromHip * (maxReach / reach);
					}

					bool inReach = SolveChain(leg, target, DefaultPole(leg));
					report.limbsSolved++;
					if (!inReach || isStretched) report.limbsOutOfReach++;

					// Planted once the foot is on the floor under it: the floor was found, the leg reached it, and neither the weight nor the lift is still easing
					report.footPlanted[k] = hasFloor[k] && inReach && !isStretched && footWeight >= 1.0f && fabsf(smoothedLift[k] - lift[k]) < 1.0e-3f;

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
					report.footPush[k] = push[k];
				}

				report.pelvisOffset = pelvisOffset;
				report.pelvisLift = pushLift;
			}

			// The slot of the limb with the chain, if it has a target with a weight, else null
			[[nodiscard]] const Limb* FindTargetedLimb(const BoneChain2& chain) const
			{
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain && limb.weight > 0)
					{
						return &limb;
					}
				}
				return nullptr;
			}

			// The turn about the pivot that takes the point towards the target, by up to maxRadians, times the fraction. False if there is no turn to make
			[[nodiscard]] static bool TryTurnTowards(cr_vec3 pivot, cr_vec3 from, cr_vec3 target, float maxRadians, float fraction, OUT Vec3& axis, OUT float& radians)
			{
				Vec3 a = from - pivot, b = target - pivot;
				Vec3 unitA, unitB;
				if (!TryUnit(a, OUT unitA) || !TryUnit(b, OUT unitB))
				{
					return false;
				}

				float angle = RotationAngle(RotationBetween(unitA, unitB), OUT axis);
				radians = (angle < maxRadians ? angle : maxRadians) * fraction;
				return radians > TINY;
			}

			// Turns the spine and the clavicles of the reaching limbs towards their targets by the eased demand of each: 0 until the target is ReachSettings.startFraction of the limb's length from its root, rising smoothly (smoothstep) to 1 at full length, times the limb's eased weight.
			// The demand is measured on the pose as the feet left it, so the follow-through does not feed back on itself. The spine turns by the sum of the limbs' turn vectors, clamped, spread evenly over its bones; then each clavicle turns for its own limb
			void SolveReach(cr_m4x4 inverseModel, float dt)
			{
				const ReachSettings& rs = reachSettings;
				float start = rs.startFraction > 0 ? rs.startFraction : 0.0f;
				float maxSpine = Radians(Degrees{ fabsf(rs.maxSpineTurn.degrees) });
				float maxClavicle = Radians(Degrees{ fabsf(rs.maxClavicleTurn.degrees) });

				for (auto& r : reaches)
				{
					if (!r.isInUse)
					{
						continue;
					}

					float demand = 0;
					const Limb* limb = r.isClearing ? nullptr : FindTargetedLimb(r.chain);
					if (limb && start < 1.0f)
					{
						Vec3 root = Position(r.chain.root);
						Vec3 mid = Position(r.chain.mid);
						float length = Length(mid - root) + Length(Position(r.chain.end) - mid) + Length(limb->endOffset);
						Vec3 target = TransformedPosition(inverseModel, limb->worldTarget);
						if (length > 1.0e-4f)
						{
							// The target's own distance, not that of the effector gliding to it, so a limb animated straight, such as an arm hanging, does not count as reaching, and the demand falls with the weight as the limb eases out
							float f = Clamp01((Length(target - root) / length - start) / (1.0f - start));
							demand = f * f * (3.0f - 2.0f * f) * limb->weight;
						}
						r.target = target;
						r.hasTarget = true;
					}

					r.amount = EaseTowards(r.amount, demand, rs.blendRate, dt);
					if (r.amount == 0 && r.isClearing)
					{
						r = ReachLimb{};
					}
				}

				if (!reachSpine.empty() && maxSpine > 0)
				{
					Vec3 pivot = Position(reachSpine[0]);
					Vec3 sum{ 0, 0, 0 };
					for (auto& r : reaches)
					{
						Vec3 axis;
						float radians;
						if (r.isInUse && r.hasTarget && r.amount > 0 && TryTurnTowards(pivot, Position(r.chain.root), r.target, maxSpine, r.amount, OUT axis, OUT radians))
						{
							sum += axis * radians;
						}
					}

					float total = Length(sum);
					if (total > TINY)
					{
						Vec3 axis = sum * (1.0f / total);
						total = total < maxSpine ? total : maxSpine;
						Matrix4x4 step = RotationAboutAxis(axis, total / (float)reachSpine.size());
						for (BoneIndex b : reachSpine)
						{
							RotateBone(b, step);
						}
						report.spineTurn = Degrees(Radians{ total });
					}
				}

				for (auto& r : reaches)
				{
					if (!r.isInUse || !r.hasTarget || !(r.amount > 0))
					{
						continue;
					}

					Vec3 axis;
					float radians;
					if (r.clavicle && maxClavicle > 0 && TryTurnTowards(Position(r.clavicle), Position(r.chain.root), r.target, maxClavicle, r.amount, OUT axis, OUT radians))
					{
						RotateBone(r.clavicle, RotationAboutAxis(axis, radians));
						Degrees turn = Radians{ radians };
						if (turn.degrees > report.clavicleTurn.degrees) report.clavicleTurn = turn;
					}

					report.limbsAssisted++;
				}
			}


			// The limbs with world goals first, then those anchored to bones (SetLimbTargetOnBone, SetLimbEndOrientationOnBone), whose goals are put into the world from where their anchors ended up, such as the other hand after its own IK
			void SolveLimbs(cr_m4x4 model, cr_m4x4 inverseModel)
			{
				bool hasAnchored = false;
				for (int32 pass = 0; pass < 2; pass++)
				{
					if (pass == 1)
					{
						if (!hasAnchored)
						{
							break;
						}
						UpdateAnchoredGoals(model);
					}

					for (auto& limb : limbs)
					{
						if (!limb.isInUse)
						{
							continue;
						}

						if (limb.IsAnchored() != (pass == 1))
						{
							hasAnchored = hasAnchored || limb.IsAnchored();
							continue;
						}

						if (limb.weight > 0)
						{
							SolveLimbPosition(limb, inverseModel);
						}
						else if (limb.endWeight > 0)
						{
							SolveEndOrientation(limb, inverseModel);
						}
					}
				}
			}

			// The model space point of the end that goes on the target: the end bone's origin plus its offset turned by the rotation
			[[nodiscard]] Vec3 EndEffector(const Limb& limb, cr_m4x4 endRotation) const
			{
				return Position(limb.chain.end) + TransformedDirection(endRotation, limb.endOffset);
			}

			// The share of the way to its goal a limb goes for an eased weight: the weight, or its smoothstep for a hand contact
			[[nodiscard]] static float BlendOf(const Limb& limb, float weight)
			{
				return limb.HasContact() ? weight * weight * (3.0f - 2.0f * weight) : weight;
			}

			// Puts the end effector of the limb (the end bone's origin plus its offset) on the target, then turns the end to its orientation, if it has one.
			// With no offset this is a single two bone solve. With an offset the wrist target is the target less the offset turned by the rotation the end will have, which the solve changes, so:
			// without an end orientation the end rides the forearm, and up to eight passes converge on it, stopping within a tenth of a millimetre; with one, the wrist is placed again for the solved orientation, which is then put back, so the point lands on the target and the hand keeps its turn
			void SolveLimbPosition(const Limb& limb, cr_m4x4 inverseModel)
			{
				BoneIndex end = limb.chain.end;
				Vec3 target = TransformedPosition(inverseModel, limb.worldTarget);
				Vec3 pole = limb.isBending ? BendingPole(limb.chain) : TransformedPosition(inverseModel, limb.worldPole);
				bool hasOffset = Length(limb.endOffset) > 1.0e-6f;

				// The weight blends the effector from where the animation put it to the target. A hand contact blends on a smoothstep of it, so the hand sets off and arrives gently
				Vec3 blendedTarget = Lerp(EndEffector(limb, RotationPart(world[end.value])), target, BlendOf(limb, limb.weight));

				bool inReach = true;
				int32 passes = (hasOffset && limb.endWeight <= 0) ? 8 : 1;
				for (int32 i = 0; i < passes; i++)
				{
					Matrix4x4 rotation = RotationPart(world[end.value]);
					inReach = SolveChain(limb.chain, blendedTarget - TransformedDirection(rotation, limb.endOffset), pole);
					if (Length(EndEffector(limb, RotationPart(world[end.value])) - blendedTarget) < 1.0e-4f)
					{
						break; // within a tenth of a millimetre
					}
				}

				if (limb.endWeight > 0)
				{
					SolveEndOrientation(limb, inverseModel);

					if (hasOffset)
					{
						Matrix4x4 solved = RotationPart(world[end.value]);
						inReach = SolveChain(limb.chain, blendedTarget - TransformedDirection(solved, limb.endOffset), pole);
						RotateBone(end, solved * TransposeMatrix(RotationPart(world[end.value])));
					}
				}

				report.limbsSolved++;
				if (!inReach) report.limbsOutOfReach++;
			}

			// Turns the end of the limb to its target orientation, after its position is solved. The roll about the middle bone goes to the middle bone, and the rest is clamped to the wrist cone
			// The fingers and palm, in model space, of a hand that pokes at its contact: the fingers carry on from the elbow to the point, and the palm is the one the hand has now, as the forearm and the pose carried it, turned about the fingers to be square to them.
			// So the hand turns the least it can to point at the contact, however the arm comes to it, with no twist of the forearm that the pose did not already have
			void PokeDirections(const Limb& limb, OUT Vec3& fingers, OUT Vec3& palm) const
			{
				Matrix4x4 carried = RotationPart(world[limb.chain.end.value]);
				Vec3 nowFingers = TransformedDirection(carried, Vec3{ limb.endFrameLocal.row0.x, limb.endFrameLocal.row1.x, limb.endFrameLocal.row2.x });
				Vec3 nowPalm = TransformedDirection(carried, Vec3{ limb.endFrameLocal.row0.y, limb.endFrameLocal.row1.y, limb.endFrameLocal.row2.y });
				fingers = nowFingers;
				palm = nowPalm;

				Vec3 along;
				if (!TryUnit(limb.contactGoal - Position(limb.chain.mid), OUT along))
				{
					return;
				}

				Vec3 square = nowPalm - along * Dot(nowPalm, along);
				Vec3 unitSquare;
				if (!TryUnit(square, OUT unitSquare))
				{
					unitSquare = AnyPerpendicular(along); // the palm faces along the way the fingers have to point: there is no roll to keep
				}

				fingers = along;
				palm = unitSquare;
			}

			void SolveEndOrientation(const Limb& limb, cr_m4x4 inverseModel)
			{
				Vec3 goalFingers = TransformedDirection(inverseModel, limb.worldFingers);
				Vec3 goalPalm = TransformedDirection(inverseModel, limb.worldPalm);
				if (limb.HasContact() && limb.contact.kind == EHandContactKind::Poke)
				{
					PokeDirections(limb, OUT goalFingers, OUT goalPalm);
				}

				Matrix4x4 targetFrame;
				if (!TryMakeFrame(goalFingers, goalPalm, OUT targetFrame))
				{
					return;
				}

				const HandSettings& hs = handSettings;
				float w = BlendOf(limb, limb.endWeight);
				BoneIndex mid = limb.chain.mid, end = limb.chain.end;
				bool isClamped = false;

				// The rotation of the end that puts its finger and palm frame on the target frame
				Matrix4x4 desired = targetFrame * TransposeMatrix(limb.endFrameLocal);

				// The roll about the middle bone, relative to the neutral wrist, twists the middle bone. Its end stays where it is, as it is on the axis
				Vec3 axis;
				if (TryUnit(Position(end) - Position(mid), OUT axis))
				{
					Matrix4x4 neutral = RotationPart(world[mid.value]) * limb.bindRelation;
					float twist = TwistAbout(desired * TransposeMatrix(neutral), axis);
					float maxTwist = Radians(Degrees{ fabsf(hs.maxForearmTwist) });
					if (fabsf(twist) > maxTwist + 1.0e-4f)
					{
						isClamped = true;
					}
					twist = ClampRange(twist, -maxTwist, maxTwist) * w;
					if (fabsf(twist) > 1.0e-6f)
					{
						RotateBone(mid, RotationAboutAxis(axis, twist));
					}
				}

				// What is left is clamped to the wrist cone about the neutral wrist
				Matrix4x4 neutral = RotationPart(world[mid.value]) * limb.bindRelation;
				Matrix4x4 deviation = desired * TransposeMatrix(neutral);
				Vec3 swingAxis;
				float swing = RotationAngle(deviation, OUT swingAxis);
				float maxSwing = Radians(Degrees{ fabsf(hs.maxWristSwing) });
				if (swing > maxSwing + 1.0e-4f)
				{
					isClamped = true;
					deviation = RotationAboutAxis(swingAxis, maxSwing);
				}

				// The end turns from where it is by the weight of the way to the goal
				Matrix4x4 goal = deviation * neutral;
				Vec3 turnAxis;
				float turn = RotationAngle(goal * TransposeMatrix(RotationPart(world[end.value])), OUT turnAxis);
				if (turn * w > 1.0e-6f)
				{
					RotateBone(end, RotationAboutAxis(turnAxis, turn * w));
				}

				report.endsOriented++;
				if (isClamped) report.endsClamped++;
			}

			// Curls the fingers of the grips about their bend axes, root joint first, so each joint carries the ones beyond it
			void SolveGrips()
			{
				for (auto& g : grips)
				{
					if (!g.isInUse || !(g.weight > 0) || !(g.curl > 0))
					{
						continue;
					}

					for (int32 i = 0; i < g.fingerCount; i++)
					{
						const Finger& f = g.fingers[i];
						for (int32 j = 0; j < f.jointCount; j++)
						{
							float angle = Radians(Degrees{ handSettings.maxCurl[j] }) * g.curl * g.weight;
							if (angle != 0)
							{
								RotateBone(f.joints[j], RotationAboutAxis(TransformedDirection(world[f.joints[j].value], f.axisLocal[j]), angle));
							}
						}
						report.fingersCurled++;
					}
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

			// A hash of the seed and an index, 0 to 1
			[[nodiscard]] static float Hash01(int32 seed, uint32 index)
			{
				uint32 h = (uint32)seed * 0x9E3779B1u ^ (index + 0x7F4A7C15u) * 0x85EBCA77u;
				h ^= h >> 15;
				h *= 0x2C1B3C6Du;
				h ^= h >> 12;
				h *= 0x297A2D39u;
				h ^= h >> 15;
				return (float)(h & 0xFFFFFF) / (float)0xFFFFFF;
			}

			// The gaze jumps to a new offset from the target every 0.6 to 1.4 saccadeSeconds, by the hash of the seed and the jump's number
			void UpdateSaccade(float dt)
			{
				const EyeSettings& es = eyeSettings;
				if (!(es.saccadeAmplitude.degrees > 0))
				{
					saccadeOffset = YawPitch{ 0, 0 };
					return;
				}

				saccadeClock += dt;
				if (saccadeClock < saccadeWait)
				{
					return;
				}

				saccadeClock = 0;
				saccadeIndex++;
				float a = es.saccadeAmplitude.degrees;
				saccadeOffset.yaw = a * (2.0f * Hash01(es.saccadeSeed, 3 * saccadeIndex) - 1.0f);
				saccadeOffset.pitch = 0.5f * a * (2.0f * Hash01(es.saccadeSeed, 3 * saccadeIndex + 1) - 1.0f);
				saccadeWait = es.saccadeSeconds * (0.6f + 0.8f * Hash01(es.saccadeSeed, 3 * saccadeIndex + 2));
			}

			// Moves the pelvis and the legs hanging from it sideways by the hip sway, and the first bone of the lean spine, which carries the torso, back by as much, so the upper body stays where it was
			void SolveHipSway()
			{
				if (hipSway == 0 || !pelvis)
				{
					return;
				}

				Vec3 shift = Cross(MODEL_UP, modelForward) * hipSway;
				TranslateBone(pelvis, shift);
				if (!leanSpine.empty())
				{
					TranslateBone(leanSpine[0], shift * -1.0f);
				}
			}

			// Leans the torso: the lean eases to its goal, and each bone of the lean spine turns by an even share, pitch about the body's left, then roll about its forward
			void SolveLean(float dt)
			{
				leanPitch = EaseTowards(leanPitch, leanGoalPitch, reachSettings.blendRate, dt);
				leanRoll = EaseTowards(leanRoll, leanGoalRoll, reachSettings.blendRate, dt);
				if (fabsf(leanPitch) < 1.0e-6f && leanGoalPitch == 0) leanPitch = 0;
				if (fabsf(leanRoll) < 1.0e-6f && leanGoalRoll == 0) leanRoll = 0;

				// The posture pitches the torso too, on top of the lean
				const PostureSettings& ps = postureSettings;
				float posturePitch = Radians(Degrees{ crouchBlend * ps.crouchSpinePitch.degrees + seatBlend * ps.seatSpinePitch.degrees });

				if (leanSpine.empty() || (leanPitch == 0 && leanRoll == 0 && posturePitch == 0 && bodyTwist == 0))
				{
					return;
				}

				report.posturePitch = Degrees(Radians{ posturePitch });

				Vec3 left = Cross(MODEL_UP, modelForward);
				float n = (float)leanSpine.size();
				Matrix4x4 step = RotationAboutAxis(left, (leanPitch + posturePitch) / n) * RotationAboutAxis(modelForward, -leanRoll / n) * RotationAboutAxis(MODEL_UP, bodyTwist / n);
				for (BoneIndex b : leanSpine)
				{
					RotateBone(b, step);
				}
				report.leanPitch = Degrees(Radians{ leanPitch });
				report.leanRoll = Degrees(Radians{ leanRoll });
				report.bodyTwist = Degrees(Radians{ bodyTwist });
			}

			// Moves the springs on by dt in steps of at most 1/240 s. A spring is held within its limit, losing the speed that would take it further, and stops once it is back at rest
			void AdvanceSprings(float dt)
			{
				const SpringSettings& ss = springSettings;
				if (!(dt > 0))
				{
					return;
				}

				int32 n = (int32)ceilf(dt * 240.0f);
				n = n < 1 ? 1 : (n > 240 ? 240 : n);
				float h = dt / (float)n;
				float maxAngle = Radians(Degrees{ fabsf(ss.maxAngle.degrees) });

				auto advanceAngular = [&](AngularSpring& a)
					{
						if (!a.IsMoving()) return;
						for (int32 i = 0; i < n; i++)
						{
							for (int j = 0; j < 3; j++)
							{
								a.v[j] += (-ss.stiffness * a.x[j] - ss.damping * a.v[j]) * h;
								a.x[j] += a.v[j] * h;
								if (a.x[j] > maxAngle) { a.x[j] = maxAngle; if (a.v[j] > 0) a.v[j] = 0; }
								if (a.x[j] < -maxAngle) { a.x[j] = -maxAngle; if (a.v[j] < 0) a.v[j] = 0; }
							}
						}

						bool isAtRest = true;
						for (int j = 0; j < 3; j++)
						{
							if (fabsf(a.x[j]) > 1.0e-5f || fabsf(a.v[j]) > 1.0e-4f) isAtRest = false;
						}
						if (isAtRest)
						{
							a = AngularSpring{};
						}
					};

				advanceAngular(spineSpring);
				advanceAngular(headSpring);

				float maxOffset = fabsf(ss.maxOffset);
				for (auto& ls : limbSprings)
				{
					if (!ls.isInUse) continue;
					for (int32 i = 0; i < n; i++)
					{
						ls.v += (ls.x * -ss.stiffness - ls.v * ss.damping) * h;
						ls.x += ls.v * h;
						float length = Length(ls.x);
						if (length > maxOffset)
						{
							Vec3 out = length > 0 ? ls.x * (1.0f / length) : Vec3{ 0, 0, 0 };
							ls.x = out * maxOffset;
							float outwards = Dot(ls.v, out);
							if (outwards > 0) ls.v = ls.v - out * outwards;
						}
					}

					if (Length(ls.x) < 1.0e-5f && Length(ls.v) < 1.0e-4f)
					{
						ls = LimbSpring{};
					}
				}
			}

			// Turns each bone of the chain by an even share of a pitch forward about the body's left, a roll to the left about its forward and a yaw to the left about up, radians
			void TurnChain(const std::vector<BoneIndex>& chain, float pitch, float roll, float yaw)
			{
				if (chain.empty() || (pitch == 0 && roll == 0 && yaw == 0))
				{
					return;
				}

				Vec3 left = Cross(MODEL_UP, modelForward);
				float n = (float)chain.size();
				Matrix4x4 step = RotationAboutAxis(left, pitch / n) * RotationAboutAxis(modelForward, -roll / n) * RotationAboutAxis(MODEL_UP, yaw / n);
				for (BoneIndex b : chain)
				{
					RotateBone(b, step);
				}
			}

			// The spine spring on the lean spine, after the lean, so the arms and head ride it
			void SolveSpineSpring()
			{
				if (!spineSpring.IsMoving())
				{
					return;
				}
				TurnChain(leanSpine, spineSpring.x[0], spineSpring.x[1], spineSpring.x[2]);
				report.springSpinePitch = Degrees(Radians{ spineSpring.x[0] });
				report.springSpineRoll = Degrees(Radians{ spineSpring.x[1] });
				report.springSpineYaw = Degrees(Radians{ spineSpring.x[2] });
			}

			// The head spring on the look-at chain, after the look-at
			void SolveHeadSpring()
			{
				if (!headSpring.IsMoving())
				{
					return;
				}
				TurnChain(lookChain, headSpring.x[0], 0, headSpring.x[2]);
				report.springHeadPitch = Degrees(Radians{ headSpring.x[0] });
				report.springHeadYaw = Degrees(Radians{ headSpring.x[2] });
			}

			// The limb springs move the ends of their limbs after the limbs are solved, each end keeping its turn
			void SolveLimbSprings(cr_m4x4 inverseModel)
			{
				for (auto& ls : limbSprings)
				{
					if (!ls.isInUse)
					{
						continue;
					}

					Vec3 offset = TransformedDirection(inverseModel, ls.x);
					float length = Length(offset);
					if (length < 1.0e-6f)
					{
						continue;
					}

					BoneIndex end = ls.chain.end;
					Matrix4x4 endRotation = RotationPart(world[end.value]);
					bool inReach = SolveChain(ls.chain, Position(end) + offset, DefaultPole(ls.chain));
					UNUSED(inReach); // a spring pushing a straight limb further is only as far as it reaches
					RotateBone(end, endRotation * TransposeMatrix(RotationPart(world[end.value])));
					report.springLimbOffset = length > report.springLimbOffset ? length : report.springLimbOffset;
				}
			}

			// Breathing: the phase moves on at the rate of the exertion, and at the top of the breath the chest pitches back by chestPitch and the shoulders rise by shoulderLift, deeper when exerted
			void SolveBreathing(float dt)
			{
				const BreathingSettings& bs = breathingSettings;
				if (!IsBreathing())
				{
					return;
				}

				float e = exertion > bs.exertion ? exertion : bs.exertion;
				float rate = bs.rateHz * Lerp(1.0f, bs.exertedRateScale, e);
				if (dt > 0 && isfinite(dt))
				{
					breathPhase = fmodf(breathPhase + rate * dt, 1.0f);
				}

				float depth = Lerp(1.0f, bs.exertedDepthScale, e);
				float breath = 0.5f - 0.5f * cosf(2.0f * 3.14159265f * breathPhase); // 0 breathed out, 1 at the top of the breath, smooth at both
				float pitch = Radians(Degrees{ bs.chestPitch.degrees }) * depth * breath;
				float lift = bs.shoulderLift * depth * breath;

				TurnChain(breathChest.empty() ? leanSpine : breathChest, -pitch, 0, 0);
				if (lift > 0)
				{
					for (BoneIndex b : breathShoulders)
					{
						TranslateBone(b, MODEL_UP * lift);
					}
				}

				report.breathPitch = Degrees(Radians{ pitch });
				report.breathLift = lift;
				report.breathPhase = breathPhase;
			}

			void SolveLookAt(cr_m4x4 inverseModel, float dt)
			{
				report.lookWeight = lookWeight;

				if (!(lookWeight > 0) || (lookChain.empty() && eyes.empty()))
				{
					hasLookSmoothed = false;
					hasEyeSmoothed = false;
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

				// Each eye aims at the target, within its limits of the forward of its parent, the head. It follows faster than the head (EyeSettings.trackRate) and holds its direction in the body's frame between frames,
				// so the gaze leads the head and stays on the target as the head turns under it. The saccade offset jumps the gaze about the target
				UpdateSaccade(dt);
				if (eyeSmoothed.size() != eyes.size())
				{
					eyeSmoothed.assign(eyes.size(), YawPitch{ 0, 0 });
					hasEyeSmoothed = false;
				}

				float eyeRate = 0;
				if (ls.turnRate > 0 && eyeSettings.trackRate > 0)
				{
					eyeRate = eyeSettings.trackRate > ls.turnRate ? eyeSettings.trackRate : ls.turnRate;
				}
				float eyeFraction = (hasEyeSmoothed && eyeRate > 0) ? EaseFraction(eyeRate, dt) : 1.0f;

				for (size_t k = 0; k < eyes.size(); k++)
				{
					BoneIndex eye = eyes[k];
					int32 parent = parents[eye.value];
					BoneIndex reference = parent >= 0 ? BoneIndex(parent) : eye;

					Vec3 toTarget;
					if (!TryUnit(target - Position(eye), OUT toTarget))
					{
						continue;
					}

					YawPitch want = GetYawPitch(toTarget, modelForward);
					YawPitch base = GetYawPitch(Forward(reference), modelForward);
					YawPitch relative{ WrapDegrees(want.yaw - base.yaw) + saccadeOffset.yaw, want.pitch - base.pitch + saccadeOffset.pitch };
					relative = ClampYawPitch(relative, ls.eyeYawLimit, ls.eyePitchLimit, ls.eyePitchLimit);
					YawPitch goal{ base.yaw + relative.yaw, base.pitch + relative.pitch };

					YawPitch& smoothed = eyeSmoothed[k];
					if (eyeFraction >= 1.0f)
					{
						smoothed = goal;
					}
					else
					{
						smoothed.yaw += WrapDegrees(goal.yaw - smoothed.yaw) * eyeFraction;
						smoothed.pitch += (goal.pitch - smoothed.pitch) * eyeFraction;
					}

					// Within the limits of the head as it is now
					YawPitch held{ WrapDegrees(smoothed.yaw - base.yaw), smoothed.pitch - base.pitch };
					held = ClampYawPitch(held, ls.eyeYawLimit, ls.eyePitchLimit, ls.eyePitchLimit);
					smoothed = YawPitch{ base.yaw + held.yaw, base.pitch + held.pitch };

					YawPitch animated = GetYawPitch(Forward(eye), modelForward);
					YawPitch blended{ animated.yaw + WrapDegrees(smoothed.yaw - animated.yaw) * lookWeight, animated.pitch + (smoothed.pitch - animated.pitch) * lookWeight };
					TurnTowards(eye, eye, blended, 1.0f);

					if (k == 0)
					{
						YawPitch solved = GetYawPitch(Forward(eye), modelForward);
						YawPitch head = GetYawPitch(Forward(reference), modelForward);
						report.eyeYaw = Degrees{ WrapDegrees(solved.yaw - head.yaw) };
						report.eyePitch = Degrees{ solved.pitch - head.pitch };
						report.eyeDirection = Forward(eye);
					}
				}
				hasEyeSmoothed = !eyes.empty();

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
						float rate = limb.HasContact() ? limb.contact.blendRate : handSettings.limbBlendRate;
						limb.weight = EaseTowards(limb.weight, limb.goalWeight, rate, dt);
						limb.endWeight = EaseTowards(limb.endWeight, limb.endGoalWeight, rate, dt);
						if (limb.IsIdle())
						{
							limb.isInUse = false;
						}
					}
				}
				for (auto& g : grips)
				{
					if (g.isInUse)
					{
						g.weight = EaseTowards(g.weight, g.goalWeight, handSettings.gripBlendRate, dt);
						g.curl = EaseTowards(g.curl, g.goalCurl, handSettings.gripBlendRate, dt);
						if (g.weight == 0 && g.goalWeight == 0)
						{
							g.isInUse = false;
						}
					}
				}

				AdvanceSprings(dt);

				crouchBlend = EaseTowards(crouchBlend, posture == EPosture::Crouching ? 1.0f : 0.0f, postureSettings.blendRate, dt);
				seatBlend = EaseTowards(seatBlend, posture == EPosture::Seated ? 1.0f : 0.0f, postureSettings.blendRate, dt);

				report = RigReport{};
				report.lookDirection = modelForward;
				report.eyeDirection = modelForward;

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

				// Feet first, as the pelvis carries the rest of the body. Then the spine and clavicles follow through for far reaching limbs, bringing the shoulders nearer their targets,
				// then the limbs, each placed and then its end turned, then the fingers, which curl in the space of the hand that carries them, then the head, which looks from where the body ended up
				// The posture lowers the pelvis after the feet are planted, keeping them where they are, and pitches the torso with the lean. Hand contacts take their goals from the body as it then is
				SolveFeet(model, inverseModel, dt, surroundings.floor);
				SolvePosture();
				SolveHipSway();
				SolveLean(dt);
				SolveSpineSpring();
				SolveBreathing(dt);
				UpdateAnchoredGoals(model); // so the follow-through of an anchored limb reaches for where its anchor is before the limbs are solved
				lastModel = model;
				UpdateContactGoals(model, inverseModel);
				SolveReach(inverseModel, dt);
				ClampContactGoals(model);
				SolveLimbs(model, inverseModel);
				ReportContacts();
				SolveLimbSprings(inverseModel);
				SolveGrips();
				SolveBallTurns(inverseModel);
				SolveLookAt(inverseModel, dt);
				SolveHeadSpring();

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

	void FollowLeaderPose(const ISkeletonPose& leader, ISkeletonPose& follower, ArrayInternal<int32> map)
	{
		int32 n = follower.BoneCount();
		if ((int32)map.nElements != n)
		{
			Throw(0, "FollowLeaderPose: the map has %llu entries, but the follower has %d bones", (unsigned long long) map.nElements, n);
		}

		// The world matrices of the follower as it will be posed. A parent precedes its children, so each bone finds its parent's matrix already made
		std::vector<Matrix4x4> world((size_t)n);

		for (int32 i = 0; i < n; i++)
		{
			int32 parent = follower.Parent(i);
			Matrix4x4 parentWorld = parent >= 0 ? world[parent] : Matrix4x4::Identity();

			int32 j = map.data[i];
			if (j >= 0 && j < leader.BoneCount())
			{
				// The follower bone takes the skinning matrix of the leader bone: world = skin(leader) * bindWorld(follower). The correction in its own space makes parentWorld * local * correction equal that
				Matrix4x4 target = leader.GetSkinMatrix(j) * follower.GetBindWorld(i);
				Matrix4x4 posedWithoutCorrection = parentWorld * follower.GetBoneLocal(i);

				if (!(fabsf(Determinant(posedWithoutCorrection)) > 1.0e-12f))
				{
					Throw(0, "FollowLeaderPose: follower bone %d is posed with a singular matrix", i);
				}

				follower.SetIKCorrection(i, InvertMatrix(posedWithoutCorrection) * target);
				world[i] = target;
			}
			else
			{
				Matrix4x4 correction;
				bool hasCorrection = follower.TryGetIKCorrection(i, OUT correction);
				world[i] = hasCorrection ? parentWorld * follower.GetBoneLocal(i) * correction : parentWorld * follower.GetBoneLocal(i);
			}
		}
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
