#include <rococo.dolls.walk.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>
#include <string.h>

// Procedural walking of dolls, see rococo.dolls.walk.h for the rules. Ported from the Sexy prototype T3D.Walk (t3d.walk.sxy), with the feet keeping their own heading while planted,
// floor normals with ankle limits, heel and toe roll, a turn slowdown that keeps the body from walking out of a sharp turn on a stretched leg, and a pelvis floor taken from the lower foot

using namespace Rococo::Dolls::Geometry;
using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Strings;

namespace Rococo::Dolls::IK
{
	namespace
	{
		constexpr float PI_F = 3.14159265f;
		const Vec3 UP{ 0, 0, 1 };

		[[nodiscard]] float Clampf(float x, float lo, float hi)
		{
			return x < lo ? lo : (x > hi ? hi : x);
		}

		[[nodiscard]] float SmoothStep01(float t)
		{
			t = Clampf(t, 0, 1);
			return t * t * (3.0f - 2.0f * t);
		}

		// The fraction of a gap a rate closes in dt, 1 for a rate of 0 or less (instant)
		[[nodiscard]] float RateFraction(float rate, float dt)
		{
			return rate > 0 ? 1.0f - expf(-rate * dt) : 1.0f;
		}

		[[nodiscard]] float WrapRadians(float a)
		{
			if (!isfinite(a))
			{
				return 0;
			}

			a = fmodf(a + PI_F, 2.0f * PI_F);
			if (a < 0)
			{
				a += 2.0f * PI_F;
			}
			return a - PI_F;
		}

		[[nodiscard]] float FlatDistance(cr_vec3 a, cr_vec3 b)
		{
			float dx = a.x - b.x, dy = a.y - b.y;
			return sqrtf(dx * dx + dy * dy);
		}

		[[nodiscard]] Vec3 Forward(float yaw)
		{
			return Vec3{ cosf(yaw), sinf(yaw), 0 };
		}

		[[nodiscard]] Vec3 Leftward(float yaw)
		{
			return Vec3{ -sinf(yaw), cosf(yaw), 0 };
		}

		// A direction of the body frame (x forward, y left, z up) for a heading of yaw radians
		[[nodiscard]] Vec3 BodyDirection(float yaw, cr_vec3 local)
		{
			return Forward(yaw) * local.x + Leftward(yaw) * local.y + UP * local.z;
		}

		[[nodiscard]] Vec3 BodyPoint(cr_vec3 root, float yaw, cr_vec3 local)
		{
			return root + BodyDirection(yaw, local);
		}

		// v turned by radians about the unit axis, anticlockwise looking down the axis towards the origin (Rodrigues)
		[[nodiscard]] Vec3 RotateAbout(cr_vec3 v, cr_vec3 unitAxis, float radians)
		{
			float c = cosf(radians), s = sinf(radians);
			return v * c + Cross(unitAxis, v) * s + unitAxis * (Dot(unitAxis, v) * (1.0f - c));
		}

		// How a foot is turned: its heading, the alignment to its floor (pitch about its side, then roll about its forward), and its heel and toe roll, which adds to the pitch. Radians
		struct FootTurn
		{
			float yaw = 0;
			float slopePitch = 0; // toes down positive
			float slopeRoll = 0;  // about the foot's forward
			float roll = 0;       // heel and toe roll, toes down positive
		};

		// A vector of the frame of a foot (x forward, y left, z up, the foot level and heading along yaw) put into the world as the foot is turned. With isAligned only, the roll is left out
		[[nodiscard]] Vec3 TurnFootVector(const FootTurn& turn, cr_vec3 local, bool withRoll)
		{
			Vec3 f = Forward(turn.yaw);
			Vec3 l = Leftward(turn.yaw);
			Vec3 w = f * local.x + l * local.y + UP * local.z;
			float pitch = turn.slopePitch + (withRoll ? turn.roll : 0.0f);
			w = RotateAbout(w, l, pitch);
			return RotateAbout(w, f, turn.slopeRoll);
		}

		// The alignment of a foot heading along yaw to a floor of unit normal n, within the ankle limits, radians. An up normal gives zero
		void AlignToNormal(cr_vec3 n, float yaw, float maxPitch, float maxRoll, OUT float& pitch, OUT float& roll)
		{
			float a = Dot(n, Forward(yaw));
			float b = Dot(n, Leftward(yaw));
			float c = n.z;
			pitch = Clampf(asinf(Clampf(a, -1.0f, 1.0f)), -maxPitch, maxPitch);
			roll = Clampf(atan2f(-b, c > 0.01f ? c : 0.01f), -maxRoll, maxRoll);
		}

		// Where the swinging foot is at t, 0 to 1, of its swing: smoothly along the ground, rising early when it steps up and dropping late when it steps down, so it clears the edge, plus lift times sin(pi t)
		[[nodiscard]] Vec3 SwingArc(cr_vec3 from, cr_vec3 to, float t, float lift)
		{
			float s = SmoothStep01(t);
			Vec3 p = Lerp(from, to, s);
			float rise = to.z - from.z;
			float base = from.z + rise * (rise > 0 ? SmoothStep01(3.0f * t) : SmoothStep01(3.0f * t - 2.0f));
			p.z = base + lift * sinf(PI_F * t);
			return p;
		}

		// The roll of a swinging foot at t, radians, toes down positive: toe off over the first 40% of the swing, from the heel rise it lifted off with to toeOff at 15% and back to neutral by 40%,
		// then heel strike, the toes rising to heelStrike at landing from 60%
		[[nodiscard]] float SwingRoll(float t, float startRoll, float toeOff, float heelStrike)
		{
			float peak = toeOff > startRoll ? toeOff : startRoll;
			float toe = Lerp(startRoll, peak, SmoothStep01(t / 0.15f)) * (1.0f - SmoothStep01((t - 0.15f) / 0.25f));
			float heel = heelStrike * SmoothStep01((t - 0.6f) / 0.4f);
			return toe - heel;
		}

		// How far the body travels in seconds from speed v, easing towards the speed goal at accel metres a second a second
		[[nodiscard]] float Travel(float v, float goal, float accel, float seconds)
		{
			if (accel <= 0)
			{
				return goal * seconds;
			}

			float gap = goal - v;
			float a = accel;
			if (gap < 0)
			{
				gap = -gap;
				a = -accel;
			}

			float reachTime = gap / accel;
			float distance;
			if (reachTime >= seconds)
			{
				distance = v * seconds + 0.5f * a * seconds * seconds;
			}
			else
			{
				float rest = seconds - reachTime;
				distance = v * reachTime + 0.5f * a * reachTime * reachTime + goal * rest;
			}
			return distance < 0 ? 0 : distance;
		}

		// The highest root height at which a leg whose hip is at hip (world, for a root height of 0) reaches the foot with a leg of reach metres. The foot's height less the hip's if it cannot reach at all
		[[nodiscard]] float ReachRootZ(cr_vec3 hip, cr_vec3 foot, float reach)
		{
			float h = FlatDistance(hip, foot);
			if (h >= reach)
			{
				return foot.z - hip.z;
			}
			return foot.z + sqrtf(reach * reach - h * h) - hip.z;
		}

		struct BoneTriple
		{
			int32 root = -1;
			int32 mid = -1;
			int32 end = -1;
		};

		// A leg measured at the bind pose. Positions and directions in the body frame: x the rig's model forward, y left, z up, from the model origin
		struct WalkLeg
		{
			HString chain;
			BoneTriple bones;
			Vec3 hip{ 0, 0, 0 };      // the root of the chain
			Vec3 ankle{ 0, 0, 0 };    // the end of the chain. Its z is its height above the floor
			float length = 0;         // thigh plus calf
			float span = 0;           // hip to ankle in a straight line
			float toeForward = 0;     // how far the ball (the mean of the ankle's children) is ahead of the ankle, at least 0
			Vec3 fingers{ 1, 0, 0 };  // the end frame of the chain (IDollRig::LimbEndFrame) at the bind pose
			Vec3 palm{ 0, 0, 1 };
		};

		struct WalkArm
		{
			HString chain;
			BoneTriple bones;
			float length = 0;
			bool isBusy = false;      // the host uses it
			bool isDriven = false;    // the walker gave it a target, which Stop clears
		};

		// A foot of the walk, world space
		struct Foot
		{
			Vec3 pinned{ 0, 0, 0 };   // the ankle as the foot stands, before roll. Fixed while planted
			Vec3 shown{ 0, 0, 0 };    // the ankle target, rolled about the ball or heel
			FootTurn turn;
			float ground = 0;         // the floor under the foot
			Vec3 normal{ 0, 0, 1 };   // its normal
			float along = 0;          // how far the foot is ahead of its place under the hip, along the heading
			float off = 0;            // how far it is from that place, seen from above
			float reach = 0;          // hip to shown ankle over the leg's length
		};

		struct FloorSample
		{
			float height;
			Vec3 normal;
		};

		struct DollWalker final : IDollWalker
		{
			IDollRig& rig;
			std::vector<Matrix4x4> bindWorld;
			std::vector<int32> parents;
			std::vector<HString> names;

			WalkSettings ws;
			WalkLeg legs[2];
			WalkArm arms[2];
			bool hasLegs = false;

			// Model space axes of the body frame, from the rig's model forward
			Vec3 modelForward{ 0, 1, 0 };
			Vec3 modelLeft{ -1, 0, 0 };

			// The model matrix the walk started with, its rotation and heading
			Matrix4x4 startRotation = Matrix4x4::Identity();
			float startYaw = 0;

			EWalkState state = EWalkState::Off;
			Vec3 root{ 0, 0, 0 };     // x and y travel with the body, z is the root height solved each frame
			Vec3 shown{ 0, 0, 0 };    // the root with the weight shift: the model origin
			float yaw = 0;
			float speed = 0;
			Vec3 want{ 1, 0, 0 };
			float wantSpeed = 0;
			float goalSpeed = 0;
			float naturalZ = 0;
			bool snapRoot = true;

			Foot feet[2];
			EWalkFoot swing = EWalkFoot::None;
			EWalkFoot lastSwing = EWalkFoot::None;
			bool swingMoving = false;
			float swingT = 0;
			float supportClock = 0;
			Vec3 swingFromPos{ 0, 0, 0 };
			FootTurn swingFromTurn;
			float swingFromGround = 0;
			Vec3 swingToPos{ 0, 0, 0 };
			FootTurn swingToTurn;
			float swingToGround = 0;
			Vec3 swingToNormal{ 0, 0, 1 };

			int32 steps = 0;
			int32 forcedSteps = 0;
			int32 outOfReachFrames = 0;

			WalkReport report{};

			DollWalker(IDollRig& _rig, ArrayInternal<Bone> bones) : rig(_rig)
			{
				size_t n = bones.nElements;
				if (n == 0 || (int32)n != rig.BoneCount())
				{
					Throw(0, "CreateDollWalker: the skeleton has %llu bones and the rig %d. The walker is made for the skeleton of its rig", (unsigned long long) n, rig.BoneCount());
				}

				bindWorld.resize(n);
				parents.resize(n);
				names.resize(n);
				for (size_t i = 0; i < n; i++)
				{
					const Bone& b = bones.data[i];
					if (b.parentBoneId >= (int32)i)
					{
						Throw(0, "CreateDollWalker: bone %llu (%s) has parent %d. A parent has to precede its children", (unsigned long long) i, b.boneName, b.parentBoneId);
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

				ClearReport();
			}

			void Free() override
			{
				delete this;
			}

			void ClearReport()
			{
				report = WalkReport{};
				report.state = EWalkState::Off;
				report.swingFoot = EWalkFoot::None;
				report.lastSwingFoot = EWalkFoot::None;
				report.forward = Vec3{ 1, 0, 0 };
				for (auto& f : report.feet)
				{
					f.floorNormal = UP;
					f.soleUp = UP;
				}
			}

			[[nodiscard]] int32 FindBone(cstr name) const
			{
				for (size_t i = 0; i < names.size(); i++)
				{
					if (EqI(names[i], name))
					{
						return (int32)i;
					}
				}
				return -1;
			}

			[[nodiscard]] bool IsDescendant(int32 bone, int32 ancestor) const
			{
				for (int32 i = parents[bone]; i >= 0; i = parents[i])
				{
					if (i == ancestor)
					{
						return true;
					}
				}
				return false;
			}

			// Parses "a b c" or "a,b,c" into three bones, parent to child. False if the list is not that, with the reason in why
			[[nodiscard]] bool TryParseChain(cstr list, OUT BoneTriple& chain, OUT char (&why)[256]) const
			{
				int32 found[3] = { -1, -1, -1 };
				int32 count = 0;
				why[0] = 0;
				cstr p = list ? list : "";
				while (*p)
				{
					while (*p == ' ' || *p == ',' || *p == '\t') p++;
					if (!*p) break;

					char name[128];
					size_t len = 0;
					while (*p && *p != ' ' && *p != ',' && *p != '\t')
					{
						if (len + 1 >= sizeof name)
						{
							SafeFormat(why, "a bone name in '%s' was too long", list);
							return false;
						}
						name[len++] = *p++;
					}
					name[len] = 0;

					if (count == 3)
					{
						SafeFormat(why, "'%s' has to name three bones, root, middle and end, such as \"thigh_l calf_l foot_l\"", list);
						return false;
					}

					int32 b = FindBone(name);
					if (b < 0)
					{
						SafeFormat(why, "the skeleton has no bone '%s'", name);
						return false;
					}
					found[count++] = b;
				}

				if (count != 3)
				{
					SafeFormat(why, "'%s' has to name three bones, root, middle and end, such as \"thigh_l calf_l foot_l\"", list);
					return false;
				}

				if (!IsDescendant(found[1], found[0]) || !IsDescendant(found[2], found[1]))
				{
					SafeFormat(why, "in '%s' each bone has to be a descendant of the one before it", list);
					return false;
				}

				chain.root = found[0];
				chain.mid = found[1];
				chain.end = found[2];
				return true;
			}

			[[nodiscard]] BoneTriple ParseChain(cstr functionName, cstr list) const
			{
				BoneTriple chain;
				char why[256];
				if (!TryParseChain(list, OUT chain, OUT why))
				{
					Throw(0, "%s: %s", functionName, why);
				}
				return chain;
			}

			[[nodiscard]] Vec3 BindOrigin(int32 bone) const
			{
				return bindWorld[bone].GetPosition();
			}

			// A point of model space in the body frame
			[[nodiscard]] Vec3 ToBody(cr_vec3 p) const
			{
				return Vec3{ Dot(p, modelForward), Dot(p, modelLeft), p.z };
			}

			void UpdateModelAxes()
			{
				Vec3 f = rig.ModelForward();
				f.z = 0;
				Vec3 unit;
				if (!TryNormalize(f, OUT unit))
				{
					unit = Vec3{ 0, 1, 0 };
				}
				modelForward = unit;
				modelLeft = Vec3{ -unit.y, unit.x, 0 };
			}

			void MeasureLeg(WalkLeg& leg) const
			{
				Vec3 hipModel = BindOrigin(leg.bones.root);
				Vec3 kneeModel = BindOrigin(leg.bones.mid);
				Vec3 ankleModel = BindOrigin(leg.bones.end);
				leg.hip = ToBody(hipModel);
				leg.ankle = ToBody(ankleModel);
				leg.length = Length(kneeModel - hipModel) + Length(ankleModel - kneeModel);
				leg.span = Length(ankleModel - hipModel);

				// The ball: the mean of the ankle's children
				Vec3 sum{ 0, 0, 0 };
				int32 count = 0;
				for (int32 i = leg.bones.end + 1; i < (int32)parents.size(); i++)
				{
					if (parents[i] == leg.bones.end)
					{
						sum += BindOrigin(i);
						count++;
					}
				}
				leg.toeForward = 0;
				if (count > 0)
				{
					Vec3 ball = ToBody(sum * (1.0f / count));
					leg.toeForward = ball.x - leg.ankle.x;
					if (leg.toeForward < 0) leg.toeForward = 0;
				}

				// The end frame of the chain, the end bone's space at the bind pose, in the body frame
				Matrix4x4 frame = rig.LimbEndFrame(leg.chain);
				Vec3 fingersBone{ frame.row0.x, frame.row1.x, frame.row2.x };
				Vec3 palmBone{ frame.row0.y, frame.row1.y, frame.row2.y };
				Vec3 fingersModel, palmModel;
				TransformDirection(bindWorld[leg.bones.end], fingersBone, OUT fingersModel);
				TransformDirection(bindWorld[leg.bones.end], palmBone, OUT palmModel);
				leg.fingers = ToBody(fingersModel);
				leg.palm = ToBody(palmModel);
			}

			void SetLegs(cstr leftLeg, cstr rightLeg) override
			{
				BoneTriple l = ParseChain("IDollWalker.SetLegs", leftLeg);
				BoneTriple r = ParseChain("IDollWalker.SetLegs", rightLeg);
				int32 lb[3] = { l.root, l.mid, l.end }, rb[3] = { r.root, r.mid, r.end };
				for (int32 a : lb)
				{
					for (int32 b : rb)
					{
						if (a == b)
						{
							Throw(0, "IDollWalker.SetLegs: the legs '%s' and '%s' share the bone '%s'", leftLeg, rightLeg, names[a].c_str());
						}
					}
				}

				if (!(BindOrigin(l.end).z < BindOrigin(l.root).z - 0.05f) || !(BindOrigin(r.end).z < BindOrigin(r.root).z - 0.05f))
				{
					Throw(0, "IDollWalker.SetLegs: the ankles of '%s' and '%s' have to be at least 5 cm below their hips at the bind pose", leftLeg, rightLeg);
				}

				if (state != EWalkState::Off)
				{
					Stop();
				}

				UpdateModelAxes();
				legs[0].chain = leftLeg;
				legs[0].bones = l;
				legs[1].chain = rightLeg;
				legs[1].bones = r;
				MeasureLeg(legs[0]);
				MeasureLeg(legs[1]);
				hasLegs = true;
			}

			void SetArm(WalkArm& arm, cstr chainBones)
			{
				if (arm.isDriven)
				{
					rig.ClearLimbTarget(arm.chain);
					arm.isDriven = false;
				}

				if (!chainBones || !*chainBones)
				{
					arm.chain = "";
					arm.bones = BoneTriple{};
					arm.length = 0;
					return;
				}

				BoneTriple t = ParseChain("IDollWalker.SetArms", chainBones);
				arm.chain = chainBones;
				arm.bones = t;
				arm.length = Length(BindOrigin(t.mid) - BindOrigin(t.root)) + Length(BindOrigin(t.end) - BindOrigin(t.mid));
			}

			void SetArms(cstr leftArm, cstr rightArm) override
			{
				// Both are parsed before either is changed, so a bad name changes nothing
				BoneTriple ignore;
				char why[256];
				if (leftArm && *leftArm && !TryParseChain(leftArm, OUT ignore, OUT why)) Throw(0, "IDollWalker.SetArms: %s", why);
				if (rightArm && *rightArm && !TryParseChain(rightArm, OUT ignore, OUT why)) Throw(0, "IDollWalker.SetArms: %s", why);
				SetArm(arms[0], leftArm);
				SetArm(arms[1], rightArm);
			}

			static void CheckRange(cstr name, float value, float lo, float hi)
			{
				if (!isfinite(value) || value < lo || value > hi)
				{
					Throw(0, "IDollWalker.SetSettings: %s was %g. It has to be from %g to %g", name, value, lo, hi);
				}
			}

			void SetSettings(const WalkSettings& s) override
			{
				CheckRange("speed", s.speed, 0.01f, 20.0f);
				CheckRange("stepSeconds", s.stepSeconds, 0.05f, 10.0f);
				CheckRange("doubleSupportSeconds", s.doubleSupportSeconds, 0, 10.0f);
				CheckRange("maxStepMetres", s.maxStepMetres, 0.01f, 10.0f);
				CheckRange("acceleration", s.acceleration, 0.01f, 100.0f);
				CheckRange("turnRate", s.turnRate, 1.0f, 3600.0f);
				CheckRange("turnSlowdown", s.turnSlowdown, 1.0f, 180.0f);
				CheckRange("triggerMetres", s.triggerMetres, 0, 10.0f);
				CheckRange("turnTriggerMetres", s.turnTriggerMetres, 0.001f, 10.0f);
				CheckRange("maxFootTwist", s.maxFootTwist, 1.0f, 89.0f);
				CheckRange("settleMetres", s.settleMetres, 0.001f, 10.0f);
				CheckRange("forcedStepReach", s.forcedStepReach, 0.05f, 1.0f);
				CheckRange("leashStartReach", s.leashStartReach, 0, 1.0f);
				CheckRange("leashEndReach", s.leashEndReach, 0, 1.0f);
				CheckRange("leashStartDropMetres", s.leashStartDropMetres, 0, 2.0f);
				CheckRange("leashEndDropMetres", s.leashEndDropMetres, 0.001f, 2.0f);
				if (!(s.leashStartDropMetres < s.leashEndDropMetres))
				{
					Throw(0, "IDollWalker.SetSettings: leashStartDropMetres (%g) has to be less than leashEndDropMetres (%g)", s.leashStartDropMetres, s.leashEndDropMetres);
				}
				if (!(s.leashStartReach < s.leashEndReach))
				{
					Throw(0, "IDollWalker.SetSettings: leashStartReach (%g) has to be less than leashEndReach (%g)", s.leashStartReach, s.leashEndReach);
				}
				CheckRange("liftMetres", s.liftMetres, 0, 2.0f);
				CheckRange("crouchMetres", s.crouchMetres, 0, 2.0f);
				CheckRange("bobMetres", s.bobMetres, 0, 1.0f);
				CheckRange("shiftMetres", s.shiftMetres, 0, 1.0f);
				CheckRange("legStretch", s.legStretch, 0.5f, 1.0f);
				CheckRange("riseRate", s.riseRate, 0, 1000.0f);
				CheckRange("maxPelvisDropMetres", s.maxPelvisDropMetres, 0, 2.0f);
				CheckRange("kneePoleMetres", s.kneePoleMetres, 0.01f, 10.0f);
				CheckRange("maxStepUpMetres", s.maxStepUpMetres, 0, 10.0f);
				CheckRange("maxStepDownMetres", s.maxStepDownMetres, 0, 10.0f);
				CheckRange("maxAnklePitch", s.maxAnklePitch, 0, 89.0f);
				CheckRange("maxAnkleRoll", s.maxAnkleRoll, 0, 89.0f);
				CheckRange("toeOffPitch", s.toeOffPitch, 0, 89.0f);
				CheckRange("heelStrikePitch", s.heelStrikePitch, 0, 89.0f);
				CheckRange("footSettleRate", s.footSettleRate, 0, 1000.0f);
				CheckRange("armSwingMetres", s.armSwingMetres, 0, 2.0f);
				CheckRange("armHangFraction", s.armHangFraction, 0, 1.0f);
				CheckRange("armOutwardsMetres", s.armOutwardsMetres, -2.0f, 2.0f);
				ws = s;
			}

			const WalkSettings& GetSettings() const override
			{
				return ws;
			}

			[[nodiscard]] float Reach(int i) const
			{
				return legs[i].span * ws.legStretch;
			}

			[[nodiscard]] float Radiansf(Degrees d) const
			{
				return d.degrees * DEGREES_TO_RADIANS_QUOTIENT();
			}

			// The floor under the point, searching from the reference height. With no floor in range, or no floor query, the reference height and an up normal
			[[nodiscard]] FloorSample SampleFloor(const IDollFloorQuery* floor, float x, float y, float referenceZ) const
			{
				FloorSample s{ referenceZ, UP };
				FloorHit hit;
				if (floor && floor->TryGetFloor(Vec3{ x, y, referenceZ }, Metres{ ws.maxStepUpMetres }, Metres{ ws.maxStepDownMetres }, OUT hit) && isfinite(hit.height))
				{
					s.height = hit.height;
					Vec3 n;
					if (TryNormalize(hit.normal, OUT n) && n.z > 0.1f)
					{
						s.normal = n;
					}
				}
				return s;
			}

			// The alignment of a foot of heading yaw to a floor normal, within the limits, or flat
			void Align(cr_vec3 normal, float footYaw, OUT float& pitch, OUT float& roll) const
			{
				pitch = 0;
				roll = 0;
				if (ws.orientFeet && ws.alignToFloor)
				{
					AlignToNormal(normal, footYaw, Radiansf(ws.maxAnklePitch), Radiansf(ws.maxAnkleRoll), OUT pitch, OUT roll);
				}
			}

			// The ankle of a foot standing on the floor point under it: up from the floor along the aligned foot's up by the ankle's height
			[[nodiscard]] Vec3 StandingAnkle(int i, cr_vec3 floorPoint, const FootTurn& turn) const
			{
				return floorPoint + TurnFootVector(turn, Vec3{ 0, 0, legs[i].ankle.z }, false);
			}

			// The ankle target of a foot: pinned turned about the ball (toes down) or the heel (toes up) by its roll, so the ball or heel stays put
			[[nodiscard]] Vec3 RolledAnkle(int i, cr_vec3 pinned, const FootTurn& turn) const
			{
				if (!ws.orientFeet || turn.roll == 0)
				{
					return pinned;
				}

				Vec3 pivot{ turn.roll > 0 ? legs[i].toeForward : 0.0f, 0, -legs[i].ankle.z };
				return pinned + TurnFootVector(turn, pivot, false) - TurnFootVector(turn, pivot, true);
			}

			void Start(const ISkeletonPose& pose, cr_m4x4 model, const IDollFloorQuery* floor) override
			{
				if (!hasLegs)
				{
					Throw(0, "IDollWalker.Start: the walker has no legs. Give it them with SetLegs");
				}

				if (pose.BoneCount() != (int32)parents.size())
				{
					Throw(0, "IDollWalker.Start: the pose has %d bones and the skeleton %llu", pose.BoneCount(), (unsigned long long) parents.size());
				}

				UpdateModelAxes();
				MeasureLeg(legs[0]);
				MeasureLeg(legs[1]);

				startRotation = model;
				startRotation.row0.w = 0;
				startRotation.row1.w = 0;
				startRotation.row2.w = 0;

				Vec3 worldForward;
				TransformDirection(model, modelForward, OUT worldForward);
				if (!(fabsf(worldForward.x) + fabsf(worldForward.y) > 1.0e-4f))
				{
					Throw(0, "IDollWalker.Start: the model matrix turns the doll's forward vertical");
				}
				startYaw = atan2f(worldForward.y, worldForward.x);
				yaw = startYaw;

				root = model.GetPosition();
				shown = root;
				speed = 0;
				wantSpeed = 0;
				goalSpeed = 0;
				want = Forward(yaw);

				for (int i = 0; i < 2; i++)
				{
					Vec3 ankle;
					TransformPosition(model, pose.GetBoneWorld(legs[i].bones.end).GetPosition(), OUT ankle);
					FloorSample s = SampleFloor(floor, ankle.x, ankle.y, ankle.z - legs[i].ankle.z);
					Foot& f = feet[i];
					f.turn = FootTurn{};
					f.turn.yaw = yaw;
					Align(s.normal, yaw, OUT f.turn.slopePitch, OUT f.turn.slopeRoll);
					f.ground = s.height;
					f.normal = s.normal;
					f.pinned = StandingAnkle(i, Vec3{ ankle.x, ankle.y, s.height }, f.turn);
					f.shown = f.pinned;
				}

				swing = EWalkFoot::None;
				lastSwing = EWalkFoot::None;
				swingT = 0;
				supportClock = ws.doubleSupportSeconds;
				steps = 0;
				forcedSteps = 0;
				outOfReachFrames = 0;
				snapRoot = true;
				state = EWalkState::EasingIn;

				for (auto& arm : arms)
				{
					arm.isDriven = false;
				}

				rig.EnableFootIK(false);
				MeasureFeet();
				UpdateBody(0);
				FillReport();
			}

			void SetIntent(const WalkIntent& intent) override
			{
				if (!isfinite(intent.direction.x) || !isfinite(intent.direction.y) || !isfinite(intent.speed))
				{
					Throw(0, "IDollWalker.SetIntent: the direction and speed have to be finite");
				}

				float len = sqrtf(intent.direction.x * intent.direction.x + intent.direction.y * intent.direction.y);
				if (len > 1.0e-4f)
				{
					want = Vec3{ intent.direction.x / len, intent.direction.y / len, 0 };
				}

				float capped = intent.speed < ws.speed ? intent.speed : ws.speed;
				wantSpeed = capped > 0 ? capped : 0;
			}

			EWalkFoot ArmOfChain(cstr chainBones) const override
			{
				BoneTriple t;
				char why[256];
				if (!TryParseChain(chainBones, OUT t, OUT why))
				{
					return EWalkFoot::None;
				}

				for (int i = 0; i < 2; i++)
				{
					const BoneTriple& a = arms[i].bones;
					if (a.root >= 0 && a.root == t.root && a.mid == t.mid && a.end == t.end)
					{
						return FootOf(i);
					}
				}
				return EWalkFoot::None;
			}

			void SetArmBusy(EWalkFoot side, bool isBusy) override
			{
				if (side != EWalkFoot::Left && side != EWalkFoot::Right)
				{
					return;
				}

				WalkArm& arm = arms[side == EWalkFoot::Left ? 0 : 1];
				arm.isBusy = isBusy;
				if (isBusy)
				{
					arm.isDriven = false; // the host's target replaces the walker's in the same limb slot
				}
			}

			void Stop() override
			{
				if (state != EWalkState::Off && hasLegs)
				{
					rig.ClearLimbTarget(legs[0].chain);
					rig.ClearLimbTarget(legs[1].chain);
				}

				for (auto& arm : arms)
				{
					if (arm.isDriven)
					{
						rig.ClearLimbTarget(arm.chain);
						arm.isDriven = false;
					}
				}

				state = EWalkState::Off;
				swing = EWalkFoot::None;
				FillReport();
			}

			[[nodiscard]] Vec3 HipWorld(int i) const
			{
				return BodyPoint(shown, yaw, legs[i].hip);
			}

			Matrix4x4 Model() const override
			{
				float turn = yaw - startYaw;
				Matrix4x4 m = Matrix4x4::RotateRHAnticlockwiseZ(Radians{ turn }) * startRotation;
				m.row0.w = shown.x;
				m.row1.w = shown.y;
				m.row2.w = shown.z;
				return m;
			}

			Vec3 ToWorldPoint(cr_vec3 bodyPoint) const override
			{
				return BodyPoint(shown, yaw, bodyPoint);
			}

			Vec3 ToWorldDirection(cr_vec3 bodyDirection) const override
			{
				return BodyDirection(yaw, bodyDirection);
			}

			const WalkReport& Report() const override
			{
				return report;
			}

			void Advance(float dt, const ISkeletonPose& pose, const IDollFloorQuery* floor) override
			{
				if (state == EWalkState::Off)
				{
					return;
				}

				if (!isfinite(dt) || dt < 0)
				{
					dt = 0;
				}

				if (state == EWalkState::EasingIn)
				{
					// The body waits until the legs have eased onto the planted feet, so neither slides as the legs take over from the pose
					bool isWarm = rig.LimbWeight(legs[0].chain) > 0.99f && rig.LimbWeight(legs[1].chain) > 0.99f;
					if (isWarm)
					{
						state = EWalkState::Standing;
					}
				}

				Steer(dt);
				AdvanceSwing(dt, floor);
				MeasureFeet();
				if (swing == EWalkFoot::None)
				{
					TryStep(dt, floor);
				}
				SettleFeet(dt);
				UpdateBody(dt);
				UpdateState();
				DriveLegs();
				DriveArms(pose);
				FillReport();
			}

			[[nodiscard]] bool IsEasingIn() const
			{
				return state == EWalkState::EasingIn;
			}

			// Turns the heading towards the direction asked for at turnRate, eases the speed towards the speed asked for (less while the heading is far off, and nothing while easing in), and moves the root
			void Steer(float dt)
			{
				float goal = IsEasingIn() ? 0.0f : wantSpeed;
				float wantYaw = atan2f(want.y, want.x);
				float delta = WrapRadians(wantYaw - yaw);
				float maxTurn = Radiansf(ws.turnRate) * dt;
				float turn = Clampf(delta, -maxTurn, maxTurn);
				if (!IsEasingIn())
				{
					yaw = WrapRadians(yaw + turn);
				}

				// The speed falls as the cosine of the heading error scaled so it reaches 0 at turnSlowdown: she stands to turn sharply, and only walks on when she is nearly round,
				// so she does not leave a planted foot behind her on the outside of the turn
				float slowdown = Radiansf(ws.turnSlowdown);
				float scaled = fabsf(WrapRadians(wantYaw - yaw)) * (0.5f * PI_F / (slowdown < 0.5f * PI_F ? slowdown : 0.5f * PI_F));
				float alignment = scaled < 0.5f * PI_F ? cosf(scaled) : 0.0f;
				goal *= alignment;

				// The stride is the speed times the step period, at most maxStepMetres
				float period = ws.stepSeconds + ws.doubleSupportSeconds;
				float cap = ws.maxStepMetres / period;
				goal = goal < cap ? goal : cap;

				// The planted leg holds the body back: from leashStartReach of the leg's reach from under its hip the body slows, and it stops at leashEndReach, until the other foot steps
				float leash = 1;
				for (int i = 0; i < 2; i++)
				{
					if (swing == (i == 0 ? EWalkFoot::Left : EWalkFoot::Right))
					{
						continue;
					}

					float span = FlatDistance(HipWorld(i), feet[i].pinned);
					float endR = ws.leashEndReach * Reach(i);
					float startR = ws.leashStartReach * Reach(i);
					float lengthR = endR - startR > 0.001f ? endR - startR : 0.001f;
					float l = Clampf((endR - span) / lengthR, 0, 1);
					leash = l < leash ? l : leash;

					// How far the pelvis would have to drop below its natural height for the leg to reach the foot, with the heel raised as far as it may be, counted by how much the foot is to the side of the hip rather than behind it,
					// or turned from the heading. A foot straight behind is the stride, which the heel raise and the bob take up, and it steps next. A foot left to the side or turned, as in a sharp turn, holds the body back
					Vec3 hip = HipWorld(i);
					float dx = feet[i].pinned.x - hip.x, dy = feet[i].pinned.y - hip.y;
					float across = fabsf(-dx * sinf(yaw) + dy * cosf(yaw));
					float flat = sqrtf(dx * dx + dy * dy);
					float sideways = flat > 0.001f ? across / flat : 0;
					float maxTwist = Radiansf(ws.maxFootTwist);
					float turned = maxTwist > 0.001f ? Clampf(Twist(i) / maxTwist, 0, 1) : 1.0f;
					float drop = DropFor(i) * (sideways > turned ? sideways : turned);
					float d = Clampf((ws.leashEndDropMetres - drop) / (ws.leashEndDropMetres - ws.leashStartDropMetres), 0, 1);
					leash = d < leash ? d : leash;
				}

				goal *= leash;
				goalSpeed = goal;
				float maxDv = ws.acceleration * dt;
				speed += Clampf(goal - speed, -maxDv, maxDv);
				if (leash < 1 && speed > goal)
				{
					speed = goal;
				}
				if (speed < 0.0001f)
				{
					speed = 0;
				}

				float travel = speed * dt;
				root.x += travel * cosf(yaw);
				root.y += travel * sinf(yaw);
			}

			[[nodiscard]] int SwingIndex() const
			{
				return swing == EWalkFoot::Left ? 0 : 1;
			}

			// Moves the swinging foot along its arc, rolling it, and plants it when it lands
			void AdvanceSwing(float dt, const IDollFloorQuery* floor)
			{
				if (swing == EWalkFoot::None)
				{
					return;
				}

				swingT += dt / ws.stepSeconds;

				// The foot keeps aiming at where it should land as the body moves and turns, until the last quarter of the swing, when it settles on its spot
				if (swingT < 0.75f)
				{
					AimSwing(floor);
				}

				int i = SwingIndex();
				Foot& f = feet[i];
				float toeOff = ws.orientFeet ? Radiansf(ws.toeOffPitch) : 0.0f;
				float heelStrike = ws.orientFeet ? Radiansf(ws.heelStrikePitch) : 0.0f;

				if (swingT >= 1)
				{
					swingT = 1;
					f.pinned = swingToPos;
					f.turn = swingToTurn;
					f.turn.roll = -heelStrike; // the heel strikes, and SettleFeet lays the foot down
					f.ground = swingToGround;
					f.normal = swingToNormal;
					lastSwing = swing;
					swing = EWalkFoot::None;
					steps++;
					supportClock = 0;
				}
				else
				{
					float s = SmoothStep01(swingT);
					f.pinned = SwingArc(swingFromPos, swingToPos, swingT, ws.liftMetres);
					f.turn.yaw = swingFromTurn.yaw + WrapRadians(swingToTurn.yaw - swingFromTurn.yaw) * s;
					f.turn.slopePitch = Lerp(swingFromTurn.slopePitch, swingToTurn.slopePitch, s);
					f.turn.slopeRoll = Lerp(swingFromTurn.slopeRoll, swingToTurn.slopeRoll, s);
					f.turn.roll = SwingRoll(swingT, swingFromTurn.roll, toeOff, heelStrike);
					f.ground = swingFromGround < swingToGround ? swingFromGround : swingToGround;
					f.normal = swingToNormal;
				}
			}

			// Planted feet: the roll of heel strike eases to 0, and the alignment eases to the floor's, about the heel, so the heel stays put
			void SettleFeet(float dt)
			{
				float k = RateFraction(ws.footSettleRate, dt);
				for (int i = 0; i < 2; i++)
				{
					if (swing != EWalkFoot::None && SwingIndex() == i)
					{
						continue;
					}

					Foot& f = feet[i];
					float pitch, roll;
					Align(f.normal, f.turn.yaw, OUT pitch, OUT roll);
					if (f.turn.roll < 0)
					{
						// The heel strike lays down. A heel rise (positive roll) is UpdateBody's
						f.turn.roll += (0 - f.turn.roll) * k;
						if (f.turn.roll > -1.0e-3f) f.turn.roll = 0; // a twentieth of a degree
					}

					if (fabsf(pitch - f.turn.slopePitch) > 1.0e-6f || fabsf(roll - f.turn.slopeRoll) > 1.0e-6f)
					{
						// Turning the alignment about the heel keeps the heel on its spot
						Vec3 heel = f.pinned - TurnFootVector(f.turn, Vec3{ 0, 0, legs[i].ankle.z }, false);
						f.turn.slopePitch += (pitch - f.turn.slopePitch) * k;
						f.turn.slopeRoll += (roll - f.turn.slopeRoll) * k;
						f.pinned = StandingAnkle(i, heel, f.turn);
					}
				}
			}

			// How far each foot is ahead of, and away from, its place under the hip (the ankle of the bind pose, turned with the body)
			void MeasureFeet()
			{
				Vec3 forward = Forward(yaw);
				for (int i = 0; i < 2; i++)
				{
					Vec3 place = BodyPoint(root, yaw, legs[i].ankle);
					Vec3 d = feet[i].pinned - place;
					feet[i].along = Dot(d, forward);
					feet[i].off = FlatDistance(feet[i].pinned, place);
				}
			}

			[[nodiscard]] float Twist(int i) const
			{
				return fabsf(WrapRadians(yaw - feet[i].turn.yaw));
			}

			[[nodiscard]] static EWalkFoot FootOf(int i)
			{
				return i == 0 ? EWalkFoot::Left : EWalkFoot::Right;
			}

			[[nodiscard]] bool IsMoving() const
			{
				return !IsEasingIn() && (wantSpeed > 0.01f || speed > 0.05f);
			}

			// With both feet planted for doubleSupportSeconds, chooses the next swinging foot.
			// Moving (Mark's rule): the foot that is behind the other along the heading swings once it is triggerMetres behind its place under the hip, or turnTriggerMetres from that place as the body turns, or twisted maxFootTwist from the heading.
			// When the feet are level, the foot that did not swing last goes. Stopped: the trailing foot steps up when the feet are more than settleMetres apart along the heading and it is that far from its place, else the foot further from its place steps into it if it is more than settleMetres away, or a twisted foot turns.
			// A planted foot that its leg can hardly reach (forcedStepReach) steps first whatever the rules say, and counts as a forced step if it stepped last too
			void TryStep(float dt, const IDollFloorQuery* floor)
			{
				if (IsEasingIn())
				{
					return;
				}

				supportClock += dt;
				if (supportClock < ws.doubleSupportSeconds)
				{
					return;
				}

				bool isMoving = IsMoving();
				float limit[2], span[2];
				for (int i = 0; i < 2; i++)
				{
					span[i] = FlatDistance(HipWorld(i), feet[i].pinned);
					limit[i] = ws.forcedStepReach * Reach(i);
				}

				if (span[0] > limit[0] || span[1] > limit[1])
				{
					int farFoot = (span[1] - limit[1]) > (span[0] - limit[0]) ? 1 : 0;
					if (lastSwing == FootOf(farFoot))
					{
						forcedSteps++;
					}
					BeginStep(farFoot, isMoving, floor);
					return;
				}

				// The trailing foot, or when the feet are level the one that did not swing last
				int trailing = feet[1].along < feet[0].along ? 1 : 0;
				float level = fabsf(feet[0].along - feet[1].along);
				if (level < 0.02f)
				{
					if (lastSwing == EWalkFoot::None)
					{
						trailing = feet[1].off > feet[0].off ? 1 : 0;
					}
					else
					{
						trailing = lastSwing == EWalkFoot::Left ? 1 : 0;
					}
				}
				int leading = 1 - trailing;
				float maxTwist = Radiansf(ws.maxFootTwist);

				if (isMoving)
				{
					if (feet[trailing].along < -ws.triggerMetres || feet[trailing].off > ws.turnTriggerMetres || Twist(trailing) > maxTwist)
					{
						BeginStep(trailing, true, floor);
						return;
					}

					if (feet[leading].off > ws.turnTriggerMetres || Twist(leading) > maxTwist)
					{
						BeginStep(leading, true, floor);
					}
				}
				else
				{
					// Stopped: with the feet apart along the heading the trailing foot comes up beside the other, as a walk stops in alternation; else the foot further from its place, or the more twisted one
					float settleTwist = 0.3f * maxTwist;
					int worst = feet[leading].off > feet[trailing].off ? leading : trailing;
					if (level > ws.settleMetres && feet[trailing].off > ws.settleMetres)
					{
						worst = trailing;
					}
					if (feet[worst].off > ws.settleMetres || level > ws.settleMetres)
					{
						BeginStep(worst, false, floor);
						return;
					}

					int twisted = Twist(1) > Twist(0) ? 1 : 0;
					if (Twist(twisted) > settleTwist)
					{
						BeginStep(twisted, false, floor);
					}
				}
			}

			// Lifts the foot towards its next spot (AimSwing)
			void BeginStep(int i, bool isMoving, const IDollFloorQuery* floor)
			{
				const Foot& f = feet[i];
				swingFromPos = f.pinned;
				swingFromTurn = f.turn; // the swing rolls on from the heel rise, or a heel strike not yet laid down
				swingFromGround = f.ground;
				swing = FootOf(i);
				swingMoving = isMoving;
				swingT = 0;
				AimSwing(floor);
			}

			// Where the swinging foot lands. Moving: half a stride ahead of where the body will be when it lands (Travel over the rest of the swing), the stride being the speed it will have then times the step period, so the last step of a stop lands beside the other foot.
			// Stopped: its place under the hip where the body comes to rest. Either way beside the hip, heading with the body, and on the floor
			void AimSwing(const IDollFloorQuery* floor)
			{
				int i = SwingIndex();
				Vec3 local = legs[i].ankle;
				float remaining = (1.0f - swingT) * ws.stepSeconds;
				float lead;
				if (swingMoving)
				{
					float travel = Travel(speed, goalSpeed, ws.acceleration, remaining);
					float change = ws.acceleration * remaining;
					float landingSpeed = speed + Clampf(goalSpeed - speed, -change, change);
					float stride = landingSpeed * (ws.stepSeconds + ws.doubleSupportSeconds);
					stride = stride < ws.maxStepMetres ? stride : ws.maxStepMetres;
					lead = travel + 0.5f * stride;
				}
				else
				{
					float rest = speed / ws.acceleration;
					lead = Travel(speed, 0, ws.acceleration, rest);
				}

				local.x += lead;
				local.z = 0;
				Vec3 spot = BodyPoint(root, yaw, local);

				// The floor is searched from the floor the foot stands on now, so a step within maxStepUpMetres or maxStepDownMetres of it is found
				float reference = feet[1 - i].ground > swingFromGround ? feet[1 - i].ground : swingFromGround;
				FloorSample s = SampleFloor(floor, spot.x, spot.y, reference);
				swingToTurn = FootTurn{};
				swingToTurn.yaw = yaw;
				Align(s.normal, yaw, OUT swingToTurn.slopePitch, OUT swingToTurn.slopeRoll);
				swingToGround = s.height;
				swingToNormal = s.normal;
				swingToPos = StandingAnkle(i, Vec3{ spot.x, spot.y, s.height }, swingToTurn);
			}

			// The root: the floor of the stance feet less crouchMetres, plus bobMetres at mid swing, shifted shiftMetres towards the stance foot at mid swing, and dropped so that each leg reaches its foot. It rises at riseRate and drops at once.
			// The rolled ankle targets are found first, as the legs reach for them
			void UpdateBody(float dt)
			{
				float phase = 0;
				float side = 0;
				if (swing != EWalkFoot::None)
				{
					phase = sinf(PI_F * swingT);
					side = swing == EWalkFoot::Left ? -1.0f : 1.0f;
				}

				float ground;
				if (swing == EWalkFoot::Left)
				{
					ground = feet[1].ground;
				}
				else if (swing == EWalkFoot::Right)
				{
					ground = feet[0].ground;
				}
				else
				{
					ground = feet[0].ground > feet[1].ground ? feet[0].ground : feet[1].ground;
				}

				float bob = ws.bobMetres * phase;
				float natural = ground - ws.crouchMetres + bob;

				Vec3 origin = BodyPoint(Vec3{ root.x, root.y, 0 }, yaw, Vec3{ 0, ws.shiftMetres * phase * side, 0 });

				for (int i = 0; i < 2; i++)
				{
					if (IsPlanted(i))
					{
						RaiseHeel(i, BodyPoint(origin, yaw, legs[i].hip), natural, dt);
					}
					feet[i].shown = RolledAnkle(i, feet[i].pinned, feet[i].turn);
				}

				float reachable = 1.0e9f;
				for (int i = 0; i < 2; i++)
				{
					Vec3 hip = BodyPoint(origin, yaw, legs[i].hip);
					float z = ReachRootZ(hip, feet[i].shown, Reach(i));
					reachable = z < reachable ? z : reachable;
				}

				float z = natural < reachable ? natural : reachable;

				// The pelvis drops at most maxPelvisDropMetres below the lower of the feet's floors, so a leg on lower floor behind a step up can still reach
				float lowGround = feet[0].ground < feet[1].ground ? feet[0].ground : feet[1].ground;
				float lowest = lowGround - ws.crouchMetres - ws.maxPelvisDropMetres;
				if (z < lowest)
				{
					z = lowest;
				}

				if (!snapRoot && z > root.z)
				{
					float k = ws.riseRate * dt;
					if (ws.riseRate > 0 && k < 1)
					{
						z = root.z + (z - root.z) * k;
					}
				}

				snapRoot = false;
				root.z = z;
				origin.z = z;
				shown = origin;
				naturalZ = natural;

				for (int i = 0; i < 2; i++)
				{
					feet[i].reach = Length(feet[i].shown - HipWorld(i)) / legs[i].length;
				}
			}

			// How far below its natural height over the foot's own floor the root has to be for leg i to reach its planted foot from where the hip is now, with the heel raised as far as toeOffPitch lets it if the foot is behind. 0 or less if it reaches.
			// The foot's own floor, not the higher one, so a step up, which has to lower the pelvis to the trailing foot, does not hold the body back
			[[nodiscard]] float DropFor(int i) const
			{
				const Foot& f = feet[i];
				Vec3 hip = BodyPoint(Vec3{ shown.x, shown.y, 0 }, yaw, legs[i].hip);
				FootTurn t = f.turn;
				if (ws.orientFeet && f.along < 0 && legs[i].toeForward > 0 && t.roll >= 0)
				{
					t.roll = Radiansf(ws.toeOffPitch);
				}
				return (f.ground - ws.crouchMetres) - ReachRootZ(hip, RolledAnkle(i, f.pinned, t), Reach(i));
			}

			[[nodiscard]] bool IsPlanted(int i) const
			{
				return !(swing != EWalkFoot::None && SwingIndex() == i);
			}

			// A planted foot behind its hip that its leg cannot reach with the pelvis at its natural height (for a root height of 0, hip is the hip at that root) rises onto its ball, as a heel does in late stance,
			// by as little as lets the leg reach, up to toeOffPitch. So the pelvis need not drop for a trailing leg, and the swing then rolls on from it into toe off
			void RaiseHeel(int i, cr_vec3 hip, float goalZ, float dt)
			{
				Foot& f = feet[i];
				if (!ws.orientFeet || f.turn.roll < 0 || legs[i].toeForward <= 0)
				{
					return;
				}

				if (!IsMoving() && swing == EWalkFoot::None)
				{
					// Standing she stands flat footed, and the pelvis comes down instead. A raised heel eases down about its toe
					float k = ws.footSettleRate * dt;
					f.turn.roll = (ws.footSettleRate > 0 && k < 1) ? f.turn.roll * (1 - k) : 0;
					if (f.turn.roll < 1.0e-3f) f.turn.roll = 0;
					return;
				}

				f.turn.roll = 0;
				float maxRoll = Radiansf(ws.toeOffPitch);
				if (maxRoll <= 0 || f.along >= 0 || ReachRootZ(hip, f.pinned, Reach(i)) >= goalZ)
				{
					return;
				}

				FootTurn t = f.turn;
				t.roll = maxRoll;
				if (ReachRootZ(hip, RolledAnkle(i, f.pinned, t), Reach(i)) < goalZ)
				{
					f.turn.roll = maxRoll;
					return;
				}

				float lo = 0, hi = maxRoll;
				for (int k = 0; k < 12; k++)
				{
					t.roll = 0.5f * (lo + hi);
					if (ReachRootZ(hip, RolledAnkle(i, f.pinned, t), Reach(i)) < goalZ) lo = t.roll; else hi = t.roll;
				}
				f.turn.roll = hi;
			}

			// Walking while the body wants to move; then Settling while it stops and steps its feet into place; then Standing
			void UpdateState()
			{
				if (state == EWalkState::Off || state == EWalkState::EasingIn)
				{
					return;
				}

				if (wantSpeed > 0.01f)
				{
					state = EWalkState::Walking;
					return;
				}

				float stagger = fabsf(feet[0].along - feet[1].along);
				float settleTwist = 0.3f * Radiansf(ws.maxFootTwist);
				bool isSettled = feet[0].off <= ws.settleMetres && feet[1].off <= ws.settleMetres && stagger <= ws.settleMetres && Twist(0) <= settleTwist && Twist(1) <= settleTwist;
				state = (swing == EWalkFoot::None && speed < 0.01f && isSettled) ? EWalkState::Standing : EWalkState::Settling;
			}

			// The ankles of the legs on the feet by two bone limb IK, the knees bending forwards, and the feet turned as the walker turns them
			void DriveLegs()
			{
				Vec3 forward = Forward(yaw);
				bool isOut = false;
				for (int i = 0; i < 2; i++)
				{
					const Foot& f = feet[i];
					Vec3 hip = HipWorld(i);
					Vec3 middle = Lerp(hip, f.shown, 0.5f);
					Vec3 pole = middle + forward * ws.kneePoleMetres;
					rig.SetLimbTarget(legs[i].chain, f.shown, pole, 1.0f);

					if (ws.orientFeet)
					{
						Vec3 fingers = TurnFootVector(f.turn, legs[i].fingers, true);
						Vec3 palm = TurnFootVector(f.turn, legs[i].palm, true);
						rig.SetLimbEndOrientation(legs[i].chain, fingers, palm, 1.0f);
					}

					// The rig's two bone solve misses a target more than a millimetre beyond the leg's length
					if (f.reach * legs[i].length > legs[i].length + 0.001f)
					{
						isOut = true;
					}
				}

				if (isOut)
				{
					outOfReachFrames++;
				}
			}

			// The arm on the side of a foot swings against that foot: -1 (back) when the foot is half the longest step ahead of its place, 1 (forward) when it is that far behind
			[[nodiscard]] float ArmSwing(int i) const
			{
				float half = 0.5f * ws.maxStepMetres;
				return Clampf(-feet[i].along / half, -1.0f, 1.0f);
			}

			// Hangs a free arm from its shoulder, armHangFraction of its length down and armOutwardsMetres out to its side, and swings it armSwingMetres forwards and back against the foot on its side, the elbow bending back
			void DriveArms(const ISkeletonPose& pose)
			{
				Matrix4x4 model = Model();
				for (int i = 0; i < 2; i++)
				{
					WalkArm& arm = arms[i];
					if (arm.bones.root < 0 || arm.isBusy)
					{
						continue;
					}

					Vec3 shoulder;
					TransformPosition(model, pose.GetBoneWorld(arm.bones.root).GetPosition(), OUT shoulder);
					float sideSign = i == 0 ? 1.0f : -1.0f;
					Vec3 handLocal{ ws.armSwingMetres * ArmSwing(i), ws.armOutwardsMetres * sideSign, -ws.armHangFraction * arm.length };
					Vec3 hand = shoulder + ToWorldDirection(handLocal);
					Vec3 elbowOffset = ToWorldDirection(Vec3{ -0.5f, 0.2f * sideSign, 0 });
					Vec3 pole = Lerp(shoulder, hand, 0.5f) + elbowOffset;
					rig.SetLimbTarget(arm.chain, hand, pole, 1.0f);
					arm.isDriven = true;
				}
			}

			void FillReport()
			{
				report.state = state;
				report.swingFoot = swing;
				report.lastSwingFoot = lastSwing;
				report.swingProgress = swingT;
				report.steps = steps;
				report.forcedSteps = forcedSteps;
				report.outOfReachFrames = outOfReachFrames;
				report.speed = speed;
				report.heading = Degrees{ yaw / DEGREES_TO_RADIANS_QUOTIENT() };
				report.root = shown;
				report.forward = Forward(yaw);
				report.pelvisDrop = naturalZ - root.z;
				report.stagger = fabsf(feet[0].along - feet[1].along);
				report.worstOffset = feet[0].off > feet[1].off ? feet[0].off : feet[1].off;
				for (int i = 0; i < 2; i++)
				{
					const Foot& f = feet[i];
					WalkFootReport& r = report.feet[i];
					r.ankle = f.shown;
					r.floorNormal = f.normal;
					r.soleUp = TurnFootVector(f.turn, UP, true);
					r.heel = f.shown + TurnFootVector(f.turn, Vec3{ 0, 0, -legs[i].ankle.z }, true);
					r.ball = f.shown + TurnFootVector(f.turn, Vec3{ legs[i].toeForward, 0, -legs[i].ankle.z }, true);
					r.floorHeight = f.ground;
					r.roll = Degrees{ f.turn.roll / DEGREES_TO_RADIANS_QUOTIENT() };
					r.slopePitch = Degrees{ f.turn.slopePitch / DEGREES_TO_RADIANS_QUOTIENT() };
					r.slopeRoll = Degrees{ f.turn.slopeRoll / DEGREES_TO_RADIANS_QUOTIENT() };
					r.reach = f.reach;
					r.isPlanted = !(swing != EWalkFoot::None && SwingIndex() == i);
				}
			}
		};
	}

	IDollWalker* CreateDollWalker(IDollRig& rig, ArrayInternal<Bone> bones)
	{
		return new DollWalker(rig, bones);
	}
}
