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
	using Rococo::Maths::ClampRange;
	using Rococo::Maths::SmoothStep01;
	using Rococo::Maths::WrapToHalfTurn;
	using Rococo::Maths::Kinematics::RotateVectorAboutAxis;
	using Rococo::Maths::Smoothing::GetEaseFraction;

	namespace
	{
		constexpr float PI_F = 3.14159265f;
		const Vec3 UP{ 0, 0, 1 };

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
			w = RotateVectorAboutAxis(w, l, pitch);
			return RotateVectorAboutAxis(w, f, turn.slopeRoll);
		}

		// The alignment of a foot heading along yaw to a floor of unit normal n, within the ankle limits, radians. An up normal gives zero
		void AlignToNormal(cr_vec3 n, float yaw, float maxPitch, float maxRoll, OUT float& pitch, OUT float& roll)
		{
			float a = Dot(n, Forward(yaw));
			float b = Dot(n, Leftward(yaw));
			float c = n.z;
			pitch = ClampRange(asinf(ClampRange(a, -1.0f, 1.0f)), -maxPitch, maxPitch);
			roll = ClampRange(atan2f(-b, c > 0.01f ? c : 0.01f), -maxRoll, maxRoll);
		}

		// Where the swinging foot is at t, 0 to 1, of its swing: smoothly along the ground, rising early when it steps up and dropping late when it steps down, so it clears the edge, plus lift times sin(pi t).
		// With earlyLift, as for a stair step up, the lift peaks at about a third of the swing rather than half way, and the foot moves forward a little later, so the toes are high before they reach the riser
		[[nodiscard]] Vec3 SwingArc(cr_vec3 from, cr_vec3 to, float t, float lift, bool earlyLift)
		{
			float s = earlyLift ? SmoothStep01((t - 0.1f) / 0.9f) : SmoothStep01(t);
			Vec3 p = Lerp(from, to, s);
			float rise = to.z - from.z;
			float base = from.z + rise * (rise > 0 ? SmoothStep01((earlyLift ? 4.0f : 3.0f) * t) : SmoothStep01(3.0f * t - 2.0f));
			float tl = earlyLift ? powf(ClampRange(t, 0, 1), 0.6f) : t;
			p.z = base + lift * sinf(PI_F * tl);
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
			float ballForward = 0;    // how far the ball joint (the child of the ankle furthest from it across the floor, which the rig turns back when the heel rises) is ahead of the ankle, at least 0. Helper bones about the ankle, which pull toeForward back, are passed over
			Vec3 fingers{ 1, 0, 0 };  // the end frame of the chain (IDollRig::LimbEndFrame) at the bind pose
			Vec3 palm{ 0, 0, 1 };
		};

		struct WalkArm
		{
			HString chain;
			BoneTriple bones;
			float length = 0;
			int32 anchor = -1;        // the parent of the arm's root, such as a clavicle, that its targets are fixed to, so the hand rides the lean of the torso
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
			float facingAlong = 0;    // how far it is ahead of its place under the hip along the facing, without the sideways stride of a strafe. The same as along when the body travels the way it faces
			float reach = 0;          // hip to shown ankle over the leg's length
			float ballRoll = 0;       // the toes down roll of a foot that landed ball first, easing out as the heel lowers
		};

		// The swing of a foot, world space. Two swing at once only in the flight of a run
		struct Swing
		{
			bool active = false;
			bool moving = false;      // a step of the walk, not a settling step
			float t = 0;              // 0 to 1 through the swing
			float seconds = 0.5f;     // how long it swings, fixed when it lifts
			float lift = 0.08f;
			float toeOff = 0;         // radians, toes down as it pushes off
			float strike = 0;         // radians, toes up as the heel strikes, negative for toes down as the ball lands first
			float swingOut = 0;       // metres out from the other foot at mid swing: the strafe's (baseSwingOut) and the bow that clears a planted foot on the same line (TIGHTROPE_PASS_METRES)
			float baseSwingOut = 0;
			float baseLift = 0.08f;   // the lift of the gait, before any stair lift
			bool isStair = false;     // it steps up or down by stairMinRiseMetres or more
			int32 order = 0;          // the order in which the swings began
			Vec3 fromPos{ 0, 0, 0 };
			FootTurn fromTurn;
			float fromGround = 0;
			Vec3 toPos{ 0, 0, 0 };
			FootTurn toTurn;
			float toGround = 0;
			Vec3 toNormal{ 0, 0, 1 };
		};

		struct FloorSample
		{
			float height;
			Vec3 normal;
		};

		// Running, the planted leg lets the body go further past it before it holds the body back (WalkSettings.leashStartReach and leashEndReach are the walk's). A run has a flight and long strides, the planted foot trails the hip
		// for most of a stance, and the walk's leash held the body back for the frames until the other foot landed, which stalled a run over about 3.2 m/s: the speed fell to 0 and the body restarted, over and over
		constexpr float RUN_LEASH_START_REACH = 0.6f;
		constexpr float RUN_LEASH_END_REACH = 0.8f;

		// A running planted foot lifts up to this many half strides behind its hip (StrideFor: it lands half a stride ahead), with the hip's offset and the frame the lift waits for. The run's leash starts past that trail,
		// within the end of the leash, so a long stride (MarySue's 1 m at 4.5 m/s on legs that reach 0.79 m) is not held back each stance
		// Measured on MarySue (legs that reach 0.79 m) running 2.6 to 4.5 m/s, a foot is still up to 1.35 half strides behind the middle of its stance in the frames the lift waits for, and trails further as the swing starts
		constexpr float RUN_LIFT_TRAIL = 1.35f;

		// A walking planted foot trails its hip by about half a stride (StrideFor) when its stance ends, and a little more with the hip's offset and the frame the lift waits for. The walk's leash starts past that trail, so a long stride
		// (MarySue's 1.4 m/s walk on legs that reach 0.79 m trails 0.39 m, over her leashStartReach of 0.4 at 0.316 m) is not held back at every stance, which cycled the speed between 0.76 and 1.40 m/s without ever settling.
		// The leash keeps its length (leashEndReach less leashStartReach) and stays within WALK_LEASH_MAX_FORCED of the reach a planted foot is forced to step at (forcedStepReach)
		constexpr float WALK_LEASH_TRAIL = 1.15f;
		constexpr float WALK_LEASH_MAX_FORCED = 0.95f;

		// A run's stride, the distance the body goes while a foot is on the ground, is at most this many times the reach of the shorter leg (WalkSettings.legStretch of its length), the cadence quickening above it,
		// down to RUN_MIN_CADENCE_SCALE of the run's times. MarySue's legs reach 0.79 m, and at 4.5 m/s the run's 0.22 s on the ground would be a 1 m stride
		// (RunStrideMost keeps a stride within what the legs reach at the lift, which is shorter than this for legs that reach 0.79 m, this being the ceiling for long legs)
		constexpr float RUN_STRIDE_REACH = 1.0f;

		// RunStrideMost lets the leg of a planted foot that lifts reach it with the pelvis this far below its lowest bounce, at mid stance: the lift is a few frames before the flight, when the pelvis has begun to rise, and a stride
		// that kept the pelvis up at the lift, the bounce at its lowest, quickened the cadence of a jog from 3 to 4.7 steps a second. From 4 cm it fell twice a step again
		constexpr float RUN_LIFT_EXTRA_DROP = 0.02f;
		constexpr float RUN_MIN_CADENCE_SCALE = 0.6f;

		// WalkSettings.walkLean fades in with the speed from standing, all of it by this many metres a second, so a slow walk leans fully and a standing body is upright
		constexpr float WALK_LEAN_FULL_SPEED = 0.2f;

		// WalkSettings.pelvisForwardMetres fades in with the speed as walkLean does, along the travel relative to the facing: none standing, so she stands balanced over her feet, all of it walking forwards, back when backpedalling, none strafing.
		// Running it leads RUN_PELVIS_FORWARD_GAIN times as far, as a runner's weight falls further ahead of the feet. Its share eases to its goal at PELVIS_LEAD_RATE a second, so a sudden turn of the travel does not jerk the pelvis
		constexpr float RUN_PELVIS_FORWARD_GAIN = 1.5f;
		constexpr float PELVIS_LEAD_RATE = 8.0f;

		// A heel rising on a planted foot that trails the body turns at most toeOffPitch in this many seconds, so a heel that opens at once, as when the roll of its heel strike has just settled, lifts over a few frames rather than in one
		constexpr float HEEL_RISE_SECONDS = 0.1f;
		constexpr float HEEL_RISE_BEHIND_METRES = 0.01f; // a planted heel does not rise until its foot is this far behind its place under the hip...
		constexpr float HEEL_RISE_RAMP_METRES = 0.15f;  // ...and may rise by all of toeOffPitch this much further back

// WalkSettings.tightrope brings the line each foot lands on in towards the body's centre line (LineShare), more as the body goes faster, all of it by this many metres a second, so a standing body stands with its feet apart at their hip width
// and a stop opens the feet out again, rather than one foot coming to rest on the other
constexpr float TIGHTROPE_FULL_SPEED = 0.3f;

// Feet on one line pass each other with their ankles at least this far apart across it, a shin and an ankle's width. A swinging foot bows out to its own side by what the lines leave short of that, so it clears the planted shin
constexpr float TIGHTROPE_PASS_METRES = 0.07f;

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
			Swing swings[2];
			int32 swingOrder = 0;
			EWalkSide swing = EWalkSide::None;      // the foot that lifted last of those in the air, or None
			EWalkSide lastSwing = EWalkSide::None;  // the foot that landed last
			float supportClock = 0;

			// Facing apart from the travel (WalkIntent.facing). In the default the travel is the heading
			float travelYaw = 0;
			Vec3 facingWant{ 1, 0, 0 };
			bool hasFacing = false;
			bool isChasingFacing = true; // With WalkSettings.facingDeadZone and the body nearly still: false while the body holds its heading and the facing turns within the dead zone
			float lastViewYaw = 0;       // The facing at the last Steer, and how fast it is turning, radians a second, smoothed, for the end of a turn to it
			float viewYawRate = 0;
			bool hasLastViewYaw = false;
			float torsoTwist = 0;        // The torso twist given to the rig, radians, to the left positive (WalkSettings.maxTorsoTwist)

			float runBlend = 0;       // 0 walking, 1 running
			float hipSwayNow = 0;     // How far the hips are swayed to the left of the body frame by SetHipSway, metres, the share of the pelvis shift that is not the whole body's
			float pelvisLead = 0;     // The share of WalkSettings.pelvisForwardMetres the pelvis is ahead of the root: 0 standing, 1 walking forwards, -1 backpedalling, up to RUN_PELVIS_FORWARD_GAIN running

			// The landing spring: how far the pelvis is dipped, metres, and how fast it moves down
			float dip = 0;
			float dipVelocity = 0;
			float dipPerVelocity = 0.06f; // the deepest dip of the spring for an initial speed of 1 m/s, from the stiffness and damping
			int32 landings = 0;

			// The torso lean, radians, from the smoothed acceleration of the body
			float leanPitch = 0;
			float leanRoll = 0;
			Vec3 lastVelocity{ 0, 0, 0 };
			Vec3 smoothedAcceleration{ 0, 0, 0 };
			bool hasVelocity = false;

			// Stairs: the goal of the blend (1 up, -1 down, 0 flat), the blend, the stair steps taken, whether the last landing was a step down a stair, and the deepest a sole went below its floor
			float stairGoal = 0;
			float stairBlend = 0;
			int32 stairSteps = 0;
			bool lastLandingWasStairDown = false;
			float worstPenetration = 0;
			float heelPitchRad = 0; // Heeled shoe foot slope, radians (0 for flat shoes)

			int32 steps = 0;
			int32 forcedSteps = 0;
			int32 outOfReachFrames = 0;
			int32 flightFrames = 0;
			int32 crossoverFrames = 0;
			float footGap = 0;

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
				dipPerVelocity = MeasureDipPerVelocity(ws.landingStiffness, ws.landingDamping);
			}

			void Free() override
			{
				delete this;
			}

			void ClearReport()
			{
				report = WalkReport{};
				report.state = EWalkState::Off;
				report.swingFoot = EWalkSide::None;
				report.lastSwingFoot = EWalkSide::None;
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

			// The ball joint of a foot at the bind pose, as the rig takes the ball: the child of the ankle furthest from it across the floor
			void MeasureBall(WalkLeg& leg) const
			{
				leg.ballForward = 0;

				const int32 count = (int32)parents.size();
				float furthest = 0;
				for (int32 i = leg.bones.end + 1; i < count; i++)
				{
					if (parents[i] == leg.bones.end)
					{
						Vec3 c = ToBody(BindOrigin(i));
						float across = (c.x - leg.ankle.x) * (c.x - leg.ankle.x) + (c.y - leg.ankle.y) * (c.y - leg.ankle.y);
						if (across > furthest)
						{
							furthest = across;
							leg.ballForward = fmaxf(c.x - leg.ankle.x, 0.0f);
						}
					}
				}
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

				MeasureBall(leg);

				// The end frame of the chain, the end bone's space at the bind pose, in the body frame
				Matrix4x4 frame = rig.Limbs().LimbEndFrame(leg.chain);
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
					rig.Limbs().ClearLimbTarget(arm.chain);
					arm.isDriven = false;
				}

				if (!chainBones || !*chainBones)
				{
					arm.chain = "";
					arm.bones = BoneTriple{};
					arm.length = 0;
					arm.anchor = -1;
					return;
				}

				BoneTriple t = ParseChain("IDollWalker.SetArms", chainBones);
				arm.chain = chainBones;
				arm.bones = t;
				arm.length = Length(BindOrigin(t.mid) - BindOrigin(t.root)) + Length(BindOrigin(t.end) - BindOrigin(t.mid));
				arm.anchor = parents[t.root];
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
				CheckRange("pelvisForwardMetres", s.pelvisForwardMetres, -0.3f, 0.3f);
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
				CheckRange("tightrope", s.tightrope, 0, 1.0f);
				CheckRange("armSwingMetres", s.armSwingMetres, 0, 2.0f);
				CheckRange("armHangFraction", s.armHangFraction, 0, 1.0f);
				CheckRange("armOutwardsMetres", s.armOutwardsMetres, -2.0f, 2.0f);
				CheckRange("strafeSpeedFraction", s.strafeSpeedFraction, 0.05f, 1.0f);
				CheckRange("backpedalSpeedFraction", s.backpedalSpeedFraction, 0.05f, 1.0f);
				CheckRange("footClearanceMetres", s.footClearanceMetres, 0, 1.0f);
				CheckRange("strafeSwingOutMetres", s.strafeSwingOutMetres, 0, 1.0f);
				CheckRange("ballStrikePitch", s.ballStrikePitch, 0, 89.0f);
				CheckRange("pivotTurnRate", s.pivotTurnRate, 1.0f, 3600.0f);
				CheckRange("runThresholdSpeed", s.runThresholdSpeed, 0.01f, 20.0f);
				CheckRange("runSpeed", s.runSpeed, 0.01f, 20.0f);
				CheckRange("runStepSeconds", s.runStepSeconds, 0.05f, 10.0f);
				CheckRange("runFlightSeconds", s.runFlightSeconds, 0, 10.0f);
				if (!(2.0f * s.runFlightSeconds < s.runStepSeconds - 0.05f))
				{
					Throw(0, "IDollWalker.SetSettings: runFlightSeconds (%g) has to be under half of runStepSeconds (%g) less 0.025 s, so a foot is on the ground between flights", s.runFlightSeconds, s.runStepSeconds);
				}
				CheckRange("runMaxStepMetres", s.runMaxStepMetres, 0.01f, 10.0f);
				CheckRange("runLiftMetres", s.runLiftMetres, 0, 2.0f);
				CheckRange("runCrouchMetres", s.runCrouchMetres, 0, 2.0f);
				CheckRange("runBounceMetres", s.runBounceMetres, 0, 1.0f);
				CheckRange("runAcceleration", s.runAcceleration, 0.01f, 100.0f);
				CheckRange("runBlendRate", s.runBlendRate, 0, 1000.0f);
				CheckRange("runArmSwingMetres", s.runArmSwingMetres, 0, 2.0f);
				CheckRange("runArmHangFraction", s.runArmHangFraction, 0, 1.0f);
				CheckRange("runLandingImpact", s.runLandingImpact, 0, 20.0f);
				CheckRange("landingDipMetres", s.landingDipMetres, 0, 1.0f);
				CheckRange("maxLandingDipMetres", s.maxLandingDipMetres, 0, 1.0f);
				CheckRange("landingStiffness", s.landingStiffness, 1.0f, 10000.0f);
				CheckRange("landingDamping", s.landingDamping, 0.1f, 1000.0f);
				CheckRange("autoLandingDropMetres", s.autoLandingDropMetres, 0.01f, 10.0f);
				CheckRange("leanPerAcceleration", s.leanPerAcceleration, 0, 20.0f);
				CheckRange("runLean", s.runLean, 0, 45.0f);
				CheckRange("walkLean", s.walkLean, -20.0f, 30.0f);
				CheckRange("bankPerAcceleration", s.bankPerAcceleration, 0, 20.0f);
				CheckRange("maxLeanPitch", s.maxLeanPitch, 0, 45.0f);
				CheckRange("maxLeanRoll", s.maxLeanRoll, 0, 45.0f);
				CheckRange("leanRate", s.leanRate, 0, 1000.0f);
				CheckRange("stairMinRiseMetres", s.stairMinRiseMetres, 0.01f, 2.0f);
				CheckRange("stairStrideFraction", s.stairStrideFraction, 0.2f, 1.0f);
				CheckRange("stairLiftExtraMetres", s.stairLiftExtraMetres, 0, 1.0f);
				CheckRange("stairLeanUp", s.stairLeanUp, 0, 30.0f);
				CheckRange("stairLeanDown", s.stairLeanDown, 0, 30.0f);
				CheckRange("stairBlendRate", s.stairBlendRate, 0, 1000.0f);
				CheckRange("facingDeadZone", s.facingDeadZone, 0, 89.0f);
				CheckRange("maxTorsoTwist", s.maxTorsoTwist, 0, 120.0f);
				CheckRange("torsoTwistRate", s.torsoTwistRate, 0, 1000.0f);
				ws = s;
				dipPerVelocity = MeasureDipPerVelocity(ws.landingStiffness, ws.landingDamping);
			}

			[[nodiscard]] bool HasHeelPitch() const
			{
				return heelPitchRad > 1.0e-4f && ws.orientFeet;
			}

			[[nodiscard]] float HeelAnkleRiseZ() const
			{
				if (!HasHeelPitch()) return 0.0f;
				float s = sinf(heelPitchRad);
				float oneMinusC = 1.0f - cosf(heelPitchRad);
				float sum = 0.0f;
				for (int i = 0; i < 2; i++)
				{
					float rise = PivotForward(i) * s - legs[i].ankle.z * oneMinusC;
					if (rise > 0.0f) sum += rise;
				}
				return 0.5f * sum;
			}

			void SetHeelPitch(Degrees heelPitch) override
			{
				float deg = isfinite(heelPitch.degrees) ? ClampRange(heelPitch.degrees, 0.0f, 45.0f) : 0.0f;
				float next = Radiansf(Degrees{ deg });
				if (fabsf(next - heelPitchRad) <= 1.0e-6f) return;
				heelPitchRad = next;
				if (state != EWalkState::Off && hasLegs)
				{
					for (int i = 0; i < 2; i++)
					{
						if (!swings[i].active)
						{
							feet[i].turn.roll = HasHeelPitch() ? heelPitchRad : 0.0f;
							feet[i].ballRoll = 0.0f;
							feet[i].shown = RolledAnkle(i, feet[i].pinned, feet[i].turn);
						}
					}
					snapRoot = true;
				}
			}

			[[nodiscard]] Degrees HeelPitch() const override
			{
				return Degrees{ heelPitchRad / DEGREES_TO_RADIANS_QUOTIENT() };
			}

			// The deepest dip of the landing spring, x'' = -stiffness x - damping x', from x = 0 at a speed of 1 m/s
			[[nodiscard]] static float MeasureDipPerVelocity(float stiffness, float damping)
			{
				float x = 0, v = 1.0f, peak = 0;
				const float h = 0.0005f;
				for (int32 i = 0; i < 8000 && v > 0; i++)
				{
					v += (-stiffness * x - damping * v) * h;
					x += v * h;
					peak = x > peak ? x : peak;
				}
				return peak > 1.0e-5f ? peak : 1.0e-5f;
			}

			// ---- The gait between walking and running, by runBlend ----

			// The longest stride a run can have, the distance the body goes while a foot is on the ground: the planted foot lifts RUN_LIFT_TRAIL half strides behind the middle of its stance, which is under the root, and so behind the hips
			// by pelvisForwardMetres more (RUN_PELVIS_FORWARD_GAIN times as much running), and its leg has to reach it there with the pelvis no lower than RUN_LIFT_EXTRA_DROP under its lowest bounce (runCrouchMetres and half runBounceMetres below standing)
			// and the heel raised as far as toeOffPitch lets it. A longer stride made ReachRootZ drop the pelvis for the trailing foot as it lifted, and in the flight after, far below its low at mid stance, so the pelvis fell twice a step,
			// the lower fall in the flight, rather than once, on the ground. The legs of the shorter reach set it
			[[nodiscard]] float RunStrideMost() const
			{
				float most = 1.0e9f;
				float lead = ws.pelvisForwardMetres * RUN_PELVIS_FORWARD_GAIN;
				for (int i = 0; i < 2; i++)
				{
					FootTurn toeOff{};
					toeOff.roll = Radiansf(ws.toeOffPitch);
					float ankleZ = RolledAnkle(i, Vec3{ 0, 0, legs[i].ankle.z }, toeOff).z;
					float up = legs[i].hip.z - ws.runCrouchMetres - 0.5f * ws.runBounceMetres - RUN_LIFT_EXTRA_DROP - ankleZ;
					float reach = Reach(i);
					float trail = up < reach ? sqrtf(reach * reach - up * up) : 0.0f;
					most = fminf(most, 2.0f * (trail - (lead > 0 ? lead : 0.0f)) / RUN_LIFT_TRAIL);
				}
				return most;
			}

			// A run's times scale by this, 1 or less: a fast run on short legs would take strides longer than the legs reach (RUN_STRIDE_REACH), the planted foot trailing so far behind the hip as it lifts that the leg
			// could not reach it from the bounce of the pelvis, so the cadence quickens: the swing, the flight and the time on the ground shorten together, and the stride with them, at the same speed
			[[nodiscard]] float RunCadenceScale() const
			{
				float ground = ws.runStepSeconds - 2.0f * ws.runFlightSeconds;
				float stride = speed * ground;
				float reach = Reach(0) < Reach(1) ? Reach(0) : Reach(1);
				float most = fminf(RUN_STRIDE_REACH * reach, RunStrideMost());
				float k = stride > most && stride > 0 ? most / stride : 1.0f;
				return k > RUN_MIN_CADENCE_SCALE ? k : RUN_MIN_CADENCE_SCALE;
			}

			[[nodiscard]] float StepSecondsNow() const { return Lerp(ws.stepSeconds, ws.runStepSeconds * RunCadenceScale(), runBlend); }

			// Both feet planted between steps when positive, both in the air when negative (the flight)
			[[nodiscard]] float DoubleSupportNow() const { return Lerp(ws.doubleSupportSeconds, -ws.runFlightSeconds * RunCadenceScale(), runBlend); }

			// From the lift of one foot to the lift of the other
			[[nodiscard]] float PeriodNow() const { return StepSecondsNow() + DoubleSupportNow(); }

			[[nodiscard]] float MaxStepNow() const { return Lerp(ws.maxStepMetres, ws.runMaxStepMetres, runBlend); }
			[[nodiscard]] float AccelerationNow() const { return Lerp(ws.acceleration, ws.runAcceleration, runBlend); }
			[[nodiscard]] float CrouchNow() const { return Lerp(ws.crouchMetres, ws.runCrouchMetres, runBlend); }

			// The time over which a landed foot is aimed half a stride ahead: the step period walking, the time on the ground running, so a running foot lands as far ahead as it leaves behind
			[[nodiscard]] float StrideSecondsNow() const { return Lerp(ws.stepSeconds + ws.doubleSupportSeconds, (ws.runStepSeconds - 2.0f * ws.runFlightSeconds) * RunCadenceScale(), runBlend); }

			[[nodiscard]] float StrideFor(float v) const
			{
				float stride = v * StrideSecondsNow();
				float cap = MaxStepNow();
				return stride < cap ? stride : cap;
			}

			// The side of the body frame foot i is on, from the legs at the bind pose: 1 for +y (the body's left), -1 for its right. The legs SetLegs names left and right are taken as given, so a doll whose 'left' leg is on its right still walks
			[[nodiscard]] float Sigma(int i) const
			{
				float gap = legs[i].ankle.y - legs[1 - i].ankle.y;
				return gap >= 0 ? 1.0f : -1.0f;
			}

			// The sideways part of the travel relative to the facing, -1 to 1, to the left positive
			[[nodiscard]] float TravelSideways() const
			{
				return sinf(WrapToHalfTurn(Radians{ travelYaw - yaw }).radians);
			}

			[[nodiscard]] float TravelForwards() const
			{
				return cosf(WrapToHalfTurn(Radians{ travelYaw - yaw }).radians);
			}

			// How far, 0 to 1, the feet are brought in from their own sides to the centre line (WalkSettings.tightrope) at speed v: by the share of the travel along the facing, forwards or backwards, squared, so a strafe keeps them apart,
			// and by the speed, so a standing body has its feet at their places under its hips
			[[nodiscard]] float LineShare(float v) const
			{
				float along = TravelForwards();
				return ws.tightrope * along * along * SmoothStep01(ClampRange(v / TIGHTROPE_FULL_SPEED, 0, 1));
			}

			// Where foot i stands in the body frame at speed v: its place at the bind pose with its line moved in towards the centre line by LineShare
			[[nodiscard]] Vec3 FootLocal(int i, float v) const
			{
				Vec3 local = legs[i].ankle;
				local.y *= 1.0f - LineShare(v);
				return local;
			}

			const WalkSettings& GetSettings() const override
			{
				return ws;
			}

			[[nodiscard]] float Reach(int i) const
			{
				return legs[i].span * ws.legStretch;
			}

			// The walking leash of foot i in metres: from where a planted foot starts to hold the body back (leashStartReach of the leg's reach) to where it stops it (leashEndReach). A foot trails its hip by about half the stride the body
			// is heading for (the faster of its pace and the pace asked, as the foot's landing aims by it) as its stance ends, so the leash starts past that trail, and keeps its length unless that would pass the reach of a forced step
			void WalkLeash(int i, float& startR, float& endR) const
			{
				float reach = Reach(i);
				startR = ws.leashStartReach * reach;
				endR = ws.leashEndReach * reach;

				float trail = WALK_LEASH_TRAIL * 0.5f * StrideFor(fmaxf(speed, goalSpeed)) + LeadAlongTravel();
				if (trail > startR)
				{
					float length = endR - startR;
					float newEnd = trail + length;
					float cap = WALK_LEASH_MAX_FORCED * ws.forcedStepReach * reach;
					if (newEnd > cap)
					{
						newEnd = fmaxf(endR, cap);
					}
					endR = newEnd;
					startR = newEnd - length;
				}
			}

			// How far a planted foot is from under its hip, seen from above, when its leg holds the body back fully (leashEndReach, more when running)...
			[[nodiscard]] float LeashEnd(int i) const
			{
				float walkStart, walkEnd;
				WalkLeash(i, OUT walkStart, OUT walkEnd);
				return Lerp(walkEnd, fmaxf(ws.leashEndReach, RUN_LEASH_END_REACH) * Reach(i), runBlend);
			}

			// ...and from where it starts to (leashStartReach). A running foot lands half a stride ahead and lifts about as far behind, the time on the ground being short (StrideSecondsNow), so a run's leash starts past that trail
			[[nodiscard]] float LeashStart(int i) const
			{
				float walkStart, walkEnd;
				WalkLeash(i, OUT walkStart, OUT walkEnd);
				float startR = Lerp(walkStart, fmaxf(ws.leashStartReach, RUN_LEASH_START_REACH) * Reach(i), runBlend);
				if (runBlend > 0)
				{
					float trail = RUN_LIFT_TRAIL * 0.5f * StrideFor(speed) + LeadAlongTravel();
					float runStart = fminf(trail, LeashEnd(i) - 0.01f);
					startR = fmaxf(startR, runBlend * runStart);
				}
				return startR;
			}

			// How far the hips are ahead of the root along the travel by pelvisForwardMetres (pelvisLead), 0 if behind. The feet land about the root, so a planted foot trails the hips by that much more, and the leash starts as much further back
			[[nodiscard]] float LeadAlongTravel() const
			{
				float along = ws.pelvisForwardMetres * pelvisLead * Dot(Forward(yaw), Forward(travelYaw));
				return along > 0 ? along : 0.0f;
			}

			// How far planted foot i trails its hip, seen from above: the part of the gap behind the hip along the travel and the part to the side of it. A foot ahead of its hip, as one that has just landed half a stride ahead is,
			// does not trail it, as the body moves towards it, so it never holds the body back (the leash in Steer) nor counts as trailing far (TryStep)
			[[nodiscard]] float TrailSpan(int i) const
			{
				float behind = TrailBehind(i);
				float aside = Dot(feet[i].pinned - HipWorld(i), Leftward(travelYaw));
				return sqrtf(behind * behind + aside * aside);
			}

			// How far planted foot i is behind its hip along the travel, seen from above, 0 if it is level with it or ahead
			[[nodiscard]] float TrailBehind(int i) const
			{
				float behind = -Dot(feet[i].pinned - HipWorld(i), Forward(travelYaw));
				return behind > 0 ? behind : 0.0f;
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

			// How far ahead of the ankle a foot hinges as its heel rises: at its ball joint, which turns back to keep the toes flat on the floor, or at the mean of the ankle's children when the foot has no ball or the feet are not turned.
			// The mean is behind the ball on a foot with helper bones about the ankle, such as MarySue's, and hinging there tipped the toes into the floor
			[[nodiscard]] float PivotForward(int i) const
			{
				if (!ws.orientFeet || legs[i].ballForward <= 0)
				{
					return legs[i].toeForward;
				}

				return legs[i].ballForward;
			}

			// The ankle target of a foot: pinned turned about the ball (toes down) or the heel (toes up) by its roll, so the ball or heel stays put. PivotForward says where the ball is
			[[nodiscard]] Vec3 RolledAnkle(int i, cr_vec3 pinned, const FootTurn& turn) const
			{
				if (!ws.orientFeet || turn.roll == 0)
				{
					return pinned;
				}

				Vec3 pivot{ turn.roll > 0 ? PivotForward(i) : 0.0f, 0, -legs[i].ankle.z };
				return pinned + TurnFootVector(turn, pivot, false) - TurnFootVector(turn, pivot, true);
			}

			void Start(const ISkeletonPose& pose, cr_m4x4 model, const IDollFloorQuery* floor) override
			{
				StartFrom(pose, model, floor);
			}

			void StartMoving(const ISkeletonPose& pose, cr_m4x4 model, const IDollFloorQuery* floor, cr_vec3 velocity) override
			{
				if (!IsFinite(velocity))
				{
					Throw(0, "IDollWalker.StartMoving: the velocity has to be finite");
				}

				StartFrom(pose, model, floor);
				Launch(Vec3{ velocity.x, velocity.y, 0 }, floor);
			}

			// The walk's first state, standing, easing in: the feet planted under the ankles of the pose as animated. The pose's world transforms carry the IK corrections of the rig's last solve, which a restart has not cleared and which put
			// the ankles, and with them the floor the walk thinks it stands on, wherever the last walk's pelvis drop and the model's new height leave them: a body started again after a solve stood 3 cm above its floor (the crouch of the walk)
			void StartFrom(const ISkeletonPose& pose, cr_m4x4 model, const IDollFloorQuery* floor)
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
					TransformPosition(model, AnimatedWorld(pose, legs[i].bones.end).GetPosition(), OUT ankle);
					FloorSample s = SampleFloor(floor, ankle.x, ankle.y, ankle.z - legs[i].ankle.z);
					Foot& f = feet[i];
					f.turn = FootTurn{};
					f.turn.yaw = yaw;
					Align(s.normal, yaw, OUT f.turn.slopePitch, OUT f.turn.slopeRoll);
					f.ground = s.height;
					f.normal = s.normal;
					f.turn.roll = HasHeelPitch() ? heelPitchRad : 0.0f;
					f.pinned = StandingAnkle(i, Vec3{ ankle.x, ankle.y, s.height }, f.turn);
					f.shown = RolledAnkle(i, f.pinned, f.turn);
				}

				swing = EWalkSide::None;
				lastSwing = EWalkSide::None;
				swings[0] = Swing{};
				swings[1] = Swing{};
				swingOrder = 0;
				supportClock = ws.doubleSupportSeconds;
				steps = 0;
				forcedSteps = 0;
				outOfReachFrames = 0;
				flightFrames = 0;
				crossoverFrames = 0;
				snapRoot = true;
				state = EWalkState::EasingIn;
				travelYaw = yaw;
				hasFacing = false;
				facingWant = Forward(yaw);
				runBlend = 0;
				pelvisLead = 0;
				dip = 0;
				dipVelocity = 0;
				landings = 0;
				leanPitch = 0;
				leanRoll = 0;
				isChasingFacing = true;
				hasLastViewYaw = false;
				torsoTwist = 0;
				hasVelocity = false;
				smoothedAcceleration = Vec3{ 0, 0, 0 };
				stairGoal = 0;
				stairBlend = 0;
				stairSteps = 0;
				lastLandingWasStairDown = false;
				worstPenetration = 0;
				rig.Spine().SetBodyLean(Degrees{ 0 }, Degrees{ 0 });
				rig.Spine().SetBodyTwist(Degrees{ 0 });
				rig.Breathing().SetExertion(0);

				for (auto& arm : arms)
				{
					arm.isDriven = false;
				}

				rig.Feet().EnableFootIK(false);
				MeasureFeet();
				UpdateBody(0);
				FillReport();
			}

			// Plants foot i on the floor under a point, aligned to it, heading with the body
			void PlantFootAt(int i, cr_vec3 at, const IDollFloorQuery* floor)
			{
				Foot& f = feet[i];
				FloorSample s = SampleFloor(floor, at.x, at.y, f.ground);
				f.turn = FootTurn{};
				f.turn.yaw = yaw;
				Align(s.normal, yaw, OUT f.turn.slopePitch, OUT f.turn.slopeRoll);
				f.ground = s.height;
				f.normal = s.normal;
				f.pinned = StandingAnkle(i, Vec3{ at.x, at.y, s.height }, f.turn);
				f.shown = f.pinned;
			}

			// Takes a walk just started to a body that is moving at velocity (flat): the speed and travel, the run if it is one, and a stride in progress, so a body already running is not left behind by a walk that eases in from rest
			// and is held back by its planted foot while it gets up to speed (the leash). One foot is in the air 70% through its swing, aimed to land half a stride ahead of the body as AimSwing does, and the other is planted a little behind its place,
			// where the body has just passed over it. The legs take their targets at once
			void Launch(cr_vec3 velocity, const IDollFloorQuery* floor)
			{
				float flat = sqrtf(velocity.x * velocity.x + velocity.y * velocity.y);
				if (!(flat >= 0.05f))
				{
					return;
				}

				float fastest = ws.runSpeed > ws.speed ? ws.runSpeed : ws.speed;
				float launched = flat < fastest ? flat : fastest;

				want = Vec3{ velocity.x / flat, velocity.y / flat, 0 };
				travelYaw = atan2f(want.y, want.x);
				speed = launched;
				wantSpeed = launched;
				goalSpeed = launched;

				bool wantsRun = launched > ws.runThresholdSpeed && TravelForwards() > 0.906f && rig.Posture().PostureSpeedFraction() > 0.99f;
				runBlend = wantsRun ? 1.0f : 0.0f;
				pelvisLead = PelvisLeadGoal();

				const int stance = 1, air = 0;
				const float progress = 0.7f;
				float stride = StrideFor(launched);
				Vec3 travel = Forward(travelYaw);
				float seconds = StepSecondsNow();

				PlantFootAt(stance, FootPlace(stance) - travel * (0.15f * stride), floor);
				Vec3 lift = FootPlace(air) - travel * (0.5f * stride + launched * progress * seconds);
				PlantFootAt(air, lift, floor);

				// The swinging foot never stood where its swing began, which may be beyond a step behind the body: it starts from the stance foot's floor, so the swing is not taken for a step up or down onto stairs
				Foot& lifted = feet[air];
				const Foot& planted = feet[stance];
				if (lifted.ground != planted.ground)
				{
					lifted.turn = planted.turn;
					lifted.ground = planted.ground;
					lifted.normal = planted.normal;
					lifted.pinned = StandingAnkle(air, Vec3{ lift.x, lift.y, planted.ground }, lifted.turn);
					lifted.shown = lifted.pinned;
				}

				BeginStep(air, true, floor);
				swings[air].t = progress;
				lastSwing = FootOf(stance);
				AdvanceSwing(0, floor);

				snapRoot = true;
				state = EWalkState::Walking;
				MeasureFeet();
				UpdateBody(0);
				DriveLegs();
				rig.Limbs().SnapLimbToTarget(legs[0].chain);
				rig.Limbs().SnapLimbToTarget(legs[1].chain);
				FillReport();
			}

			void SetIntent(const WalkIntent& intent) override
			{
				if (!isfinite(intent.direction.x) || !isfinite(intent.direction.y) || !isfinite(intent.speed) || !isfinite(intent.facing.x) || !isfinite(intent.facing.y))
				{
					Throw(0, "IDollWalker.SetIntent: the direction, speed and facing have to be finite");
				}

				float len = sqrtf(intent.direction.x * intent.direction.x + intent.direction.y * intent.direction.y);
				if (len > 1.0e-4f)
				{
					want = Vec3{ intent.direction.x / len, intent.direction.y / len, 0 };
				}

				float faceLen = sqrtf(intent.facing.x * intent.facing.x + intent.facing.y * intent.facing.y);
				if (faceLen > 1.0e-4f)
				{
					facingWant = Vec3{ intent.facing.x / faceLen, intent.facing.y / faceLen, 0 };
					hasFacing = true;
				}
				else
				{
					if (hasFacing && len <= 1.0e-4f)
					{
						// Letting go of the facing with no new direction, as a stop does, keeps the body facing the way it does now, rather than turning it to the last travel, which may be sideways or behind
						want = Forward(yaw);
					}
					hasFacing = false;
				}

				// Up to the fastest walk, or the fastest run. Steer caps a walk at speed
				float fastest = ws.runSpeed > ws.speed ? ws.runSpeed : ws.speed;
				float capped = intent.speed < fastest ? intent.speed : fastest;
				wantSpeed = capped > 0 ? capped : 0;
			}

			void NotifyLanding(float impactSpeed) override
			{
				if (!isfinite(impactSpeed) || impactSpeed < 0)
				{
					Throw(0, "IDollWalker.NotifyLanding: the impact speed (%g) has to be finite and not negative", impactSpeed);
				}

				if (state == EWalkState::Off)
				{
					return;
				}

				Impact(impactSpeed);
			}

			// The landing spring takes the impact: the pelvis dips landingDipMetres for each metre a second, up to maxLandingDipMetres
			void Impact(float impactSpeed)
			{
				if (!(impactSpeed > 0))
				{
					return;
				}

				float depth = impactSpeed * ws.landingDipMetres;
				depth = depth < ws.maxLandingDipMetres ? depth : ws.maxLandingDipMetres;
				dipVelocity += depth / dipPerVelocity;
				landings++;
			}

			// Moves the landing spring on by dt in steps of at most 1/240 s
			void AdvanceDip(float dt)
			{
				if (dip == 0 && dipVelocity == 0)
				{
					return;
				}

				int32 n = (int32)ceilf(dt * 240.0f);
				n = n < 1 ? 1 : (n > 240 ? 240 : n);
				float h = dt / (float)n;
				for (int32 i = 0; i < n; i++)
				{
					dipVelocity += (-ws.landingStiffness * dip - ws.landingDamping * dipVelocity) * h;
					dip += dipVelocity * h;
				}

				if (fabsf(dip) < 1.0e-5f && fabsf(dipVelocity) < 1.0e-4f)
				{
					dip = 0;
					dipVelocity = 0;
				}
			}

			EWalkSide ArmOfChain(cstr chainBones) const override
			{
				BoneTriple t;
				char why[256];
				if (!TryParseChain(chainBones, OUT t, OUT why))
				{
					return EWalkSide::None;
				}

				for (int i = 0; i < 2; i++)
				{
					const BoneTriple& a = arms[i].bones;
					if (a.root >= 0 && a.root == t.root && a.mid == t.mid && a.end == t.end)
					{
						return FootOf(i);
					}
				}
				return EWalkSide::None;
			}

			void SetArmBusy(EWalkSide side, bool isBusy) override
			{
				if (side != EWalkSide::Left && side != EWalkSide::Right)
				{
					return;
				}

				WalkArm& arm = arms[side == EWalkSide::Left ? 0 : 1];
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
					rig.Limbs().ClearLimbTarget(legs[0].chain);
					rig.Limbs().ClearLimbTarget(legs[1].chain);
					rig.Feet().SetFootBallTurn(legs[0].chain, Vec3{ 0, 1, 0 }, Degrees{ 0 });
					rig.Feet().SetFootBallTurn(legs[1].chain, Vec3{ 0, 1, 0 }, Degrees{ 0 });
					rig.Spine().SetHipSway(0);
				}

				for (auto& arm : arms)
				{
					if (arm.isDriven)
					{
						rig.Limbs().ClearLimbTarget(arm.chain);
						arm.isDriven = false;
					}
				}

				rig.Spine().SetBodyLean(Degrees{ 0 }, Degrees{ 0 });
				rig.Spine().SetBodyTwist(Degrees{ 0 });
				rig.Breathing().SetExertion(0);
				leanPitch = 0;
				leanRoll = 0;
				torsoTwist = 0;
				isChasingFacing = true;
				hasLastViewYaw = false;
				stairGoal = 0;
				stairBlend = 0;
				dip = 0;
				dipVelocity = 0;
				swings[0].active = false;
				swings[1].active = false;
				state = EWalkState::Off;
				swing = EWalkSide::None;
				FillReport();
			}

			[[nodiscard]] Vec3 HipWorld(int i) const
			{
				return BodyPoint(shown, yaw, HipLocal(i));
			}

			// The hip of leg i in the body frame as the pelvis has it: where the bind pose put it, moved sideways by the hips' own sway (hipSwayNow)
			[[nodiscard]] Vec3 HipLocal(int i) const
			{
				return Vec3{ legs[i].hip.x, legs[i].hip.y + hipSwayNow, legs[i].hip.z };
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
					bool isWarm = rig.Limbs().LimbWeight(legs[0].chain) > 0.99f && rig.Limbs().LimbWeight(legs[1].chain) > 0.99f;
					if (isWarm)
					{
						state = EWalkState::Standing;
					}
				}

				Steer(dt);
				UpdateLean(dt);
				UpdateTorsoTwist(dt);
				AdvanceSwing(dt, floor);
				MeasureFeet();
				TryStep(dt, floor);
				SettleFeet(dt);
				UpdateBody(dt);
				UpdateState();
				DriveLegs();
				DriveArms(pose);
				CountFrame();
				MeasurePenetration(floor);
				float climb = stairBlend > 0 ? 0.5f * stairBlend : 0.0f;
				rig.Breathing().SetExertion(runBlend > climb ? runBlend : climb);
				FillReport();
			}

			[[nodiscard]] bool IsEasingIn() const
			{
				return state == EWalkState::EasingIn;
			}

			// The swing begun first of those in the air, whose phase the pelvis follows, or -1
			[[nodiscard]] int PrimarySwing() const
			{
				if (swings[0].active && swings[1].active) return swings[0].order < swings[1].order ? 0 : 1;
				if (swings[0].active) return 0;
				if (swings[1].active) return 1;
				return -1;
			}

			// The swing begun last, or -1
			[[nodiscard]] int NewestSwing() const
			{
				if (swings[0].active && swings[1].active) return swings[0].order > swings[1].order ? 0 : 1;
				return PrimarySwing();
			}

			[[nodiscard]] int ActiveSwings() const
			{
				return (swings[0].active ? 1 : 0) + (swings[1].active ? 1 : 0);
			}

			// The yaw the body turns to for a facing (or travel) at viewYaw. With WalkSettings.facingDeadZone, the body nearly still holds its heading while the facing is within the dead zone, turns once it is beyond, and keeps turning until it faces it (within a degree) and the facing has stopped turning
			float FacingGoalYaw(float viewYaw, float dt)
			{
				// How fast the facing turns, so a body that has caught up with a facing that is still turning goes on following it, and ends aligned when the facing stops
				if (hasLastViewYaw && dt > 0)
				{
					float rate = fabsf(WrapToHalfTurn(Radians{ viewYaw - lastViewYaw }).radians) / dt;
					viewYawRate += (rate - viewYawRate) * GetEaseFraction(20.0f, dt);
				}
				else
				{
					viewYawRate = 0;
				}

				lastViewYaw = viewYaw;
				hasLastViewYaw = true;

				float zone = Radiansf(ws.facingDeadZone);
				if (!hasFacing || !(zone > 0) || !IsHoldingStill())
				{
					isChasingFacing = true;
					return viewYaw;
				}

				float error = fabsf(WrapToHalfTurn(Radians{ viewYaw - yaw }).radians);
				if (!isChasingFacing && error > zone)
				{
					isChasingFacing = true;
				}
				else if (isChasingFacing && error < Radiansf(Degrees{ 1.0f }) && viewYawRate < Radiansf(Degrees{ 5.0f }))
				{
					isChasingFacing = false;
				}

				return isChasingFacing ? viewYaw : yaw;
			}

			// Twists the torso to the facing by the part of the angle that is beyond the dead zone, up to maxTorsoTwist, so the shoulders and arms follow a view that the pelvis and feet are slower to turn to
			void UpdateTorsoTwist(float dt)
			{
				float goal = 0;
				float maxTwist = Radiansf(ws.maxTorsoTwist);
				if (maxTwist > 0 && hasFacing)
				{
					float error = WrapToHalfTurn(Radians{ atan2f(facingWant.y, facingWant.x) - yaw }).radians;
					float zone = IsHoldingStill() ? Radiansf(ws.facingDeadZone) : 0.0f;
					float excess = fabsf(error) > zone ? error - (error > 0 ? zone : -zone) : 0.0f;
					goal = ClampRange(excess, -maxTwist, maxTwist);
				}

				torsoTwist += (goal - torsoTwist) * GetEaseFraction(ws.torsoTwistRate, dt);
				if (goal == 0 && fabsf(torsoTwist) < 1.0e-5f) torsoTwist = 0;
				rig.Spine().SetBodyTwist(Degrees{ torsoTwist / DEGREES_TO_RADIANS_QUOTIENT() });
			}

			// Turns the facing towards the facing asked for (or the direction asked for, by default) at turnRate, the travel towards the direction asked for, eases the speed towards the speed asked for
			// (less while the travel is far off, sideways or backwards, more running, and nothing while easing in), and moves the root along the travel
			void Steer(float dt)
			{
				float goal = IsEasingIn() ? 0.0f : wantSpeed;
				float wantYaw = atan2f(want.y, want.x);
				float faceYaw = FacingGoalYaw(hasFacing ? atan2f(facingWant.y, facingWant.x) : wantYaw, dt);
				float delta = WrapToHalfTurn(Radians{ faceYaw - yaw }).radians;

				// Nearly still, the facing turns at pivotTurnRate. With a facing (WalkIntent.facing) the turn also waits for a planted foot twisted far from it to step, so a turn on the spot goes in pivot steps.
				// Without one the walk turns as it always has, so the default gait is unchanged
				float rate = speed < 0.2f ? Radiansf(ws.pivotTurnRate) : Radiansf(ws.turnRate);
				float maxTwist = Radiansf(ws.maxFootTwist);
				float worstTwist = 0;
				for (int i = 0; i < 2; i++)
				{
					if (!swings[i].active && Twist(i) > worstTwist) worstTwist = Twist(i);
				}
				float turnLeash = hasFacing ? ClampRange((2.4f * maxTwist - worstTwist) / (0.6f * maxTwist), 0, 1) : 1.0f;
				float maxTurn = rate * dt * turnLeash;
				float turn = ClampRange(delta, -maxTurn, maxTurn);
				if (!IsEasingIn())
				{
					yaw = WrapToHalfTurn(Radians{ yaw + turn }).radians;
				}

				// The travel. By default it is the heading. With a facing it turns towards the direction asked for at turnRate, at once while the body is still
				float travelGoal = hasFacing ? wantYaw : yaw;
				float travelDelta = WrapToHalfTurn(Radians{ travelGoal - travelYaw }).radians;
				if (!hasFacing && fabsf(travelDelta) < 1.0e-4f)
				{
					travelYaw = yaw;
				}
				else if (speed < 0.05f && hasFacing)
				{
					travelYaw = travelGoal;
				}
				else if (!IsEasingIn())
				{
					float maxTravelTurn = 2.0f * Radiansf(ws.turnRate) * dt;
					travelYaw = WrapToHalfTurn(Radians{ travelYaw + ClampRange(travelDelta, -maxTravelTurn, maxTravelTurn) }).radians;
				}

				// The speed falls as the cosine of the error of the travel scaled so it reaches 0 at turnSlowdown: she stands to turn sharply, and only walks on when she is nearly round,
				// so she does not leave a planted foot behind her on the outside of the turn
				float slowdown = Radiansf(ws.turnSlowdown);
				float travelError = hasFacing ? WrapToHalfTurn(Radians{ wantYaw - travelYaw }).radians : WrapToHalfTurn(Radians{ wantYaw - yaw }).radians;
				float scaled = fabsf(travelError) * (0.5f * PI_F / (slowdown < 0.5f * PI_F ? slowdown : 0.5f * PI_F));
				float alignment = scaled < 0.5f * PI_F ? cosf(scaled) : 0.0f;

				// Sideways and backwards are slower. Running blends in when asked for more than runThresholdSpeed nearly along the facing
				float c = TravelForwards(), sn = TravelSideways();
				float direction = c >= 0 ? c * c + sn * sn * ws.strafeSpeedFraction : c * c * ws.backpedalSpeedFraction + sn * sn * ws.strafeSpeedFraction;
				float postureSpeed = rig.Posture().PostureSpeedFraction(); // crouched slower, seated not at all (IDollRig::SetPosture)
				// The body runs while it is asked to or is still going at a run's pace: slowing from a run it keeps running strides, braking, until its speed falls below runThresholdSpeed, as a runner does, rather than taking walking strides at a run's speed
				float paceForGait = wantSpeed > speed ? wantSpeed : speed;
				bool wantsRun = !IsEasingIn() && paceForGait > ws.runThresholdSpeed && c > 0.906f && postureSpeed > 0.99f; // within 25 degrees, and standing
				runBlend += ((wantsRun ? 1.0f : 0.0f) - runBlend) * GetEaseFraction(ws.runBlendRate, dt);
				if (runBlend < 1.0e-4f) runBlend = 0;
				if (runBlend > 1.0f - 1.0e-4f) runBlend = 1.0f;

				float limit = Lerp(ws.speed * direction, ws.runSpeed, runBlend);
				goal = goal < limit ? goal : limit;
				goal *= alignment;
				goal *= StairStrideScale(); // on stairs the stride is shorter, and so the pace
				goal *= postureSpeed;

				// The stride is the speed times the step period, at most the longest step
				float cap = MaxStepNow() / PeriodNow();
				goal = goal < cap ? goal : cap;

				// The pace the body heads for before the leash: the swinging foot aims its landing by it (AimSwing), so a brief hold of the leash does not shorten a stride in the air to a step beside the other foot
				goalSpeed = goal;

				// The planted leg holds the body back: from leashStartReach of the leg's reach behind or beside its hip (TrailSpan) the body slows, and it stops at leashEndReach, until the other foot steps.
				// A foot ahead of its hip, as one that has just landed half a stride ahead is, does not hold the body back: the body moves towards it
				float leash = 1;
				for (int i = 0; i < 2; i++)
				{
					if (swings[i].active)
					{
						continue;
					}

					float span = TrailSpan(i);
					float endR = LeashEnd(i);
					float startR = LeashStart(i);
					float lengthR = endR - startR > 0.001f ? endR - startR : 0.001f;
					float l = ClampRange((endR - span) / lengthR, 0, 1);
					leash = l < leash ? l : leash;

					// How far the pelvis would have to drop below its natural height for the leg to reach the foot, with the heel raised as far as it may be, counted by how much the foot is to the side of the hip rather than behind it, along the travel,
					// or turned from the heading. A foot straight behind is the stride, which the heel raise and the bob take up, and it steps next. A foot left to the side or turned, as in a sharp turn, holds the body back
					Vec3 hip = HipWorld(i);
					float dx = feet[i].pinned.x - hip.x, dy = feet[i].pinned.y - hip.y;
					float across = fabsf(-dx * sinf(travelYaw) + dy * cosf(travelYaw));
					float flat = sqrtf(dx * dx + dy * dy);
					float sideways = flat > 0.001f ? across / flat : 0;
					float turned = maxTwist > 0.001f ? ClampRange(Twist(i) / maxTwist, 0, 1) : 1.0f;
					float drop = DropFor(i) * (sideways > turned ? sideways : turned);
					float d = ClampRange((ws.leashEndDropMetres - drop) / (ws.leashEndDropMetres - ws.leashStartDropMetres), 0, 1);
					leash = d < leash ? d : leash;
				}

				goal *= leash;
				float maxDv = AccelerationNow() * dt;
				speed += ClampRange(goal - speed, -maxDv, maxDv);
				if (leash < 1 && speed > goal)
				{
					speed = goal;
				}
				if (speed < 0.0001f)
				{
					speed = 0;
				}

				float travel = speed * dt;
				root.x += travel * cosf(travelYaw);
				root.y += travel * sinf(travelYaw);
			}

			// The torso leans into the acceleration of the body, smoothed, along the facing (pitch) and across it (roll, banking into turns), and forward when running
			void UpdateLean(float dt)
			{
				Vec3 velocity = Forward(travelYaw) * speed;
				if (!hasVelocity)
				{
					lastVelocity = velocity;
					hasVelocity = true;
				}

				if (dt > 0)
				{
					Vec3 acceleration = (velocity - lastVelocity) * (1.0f / dt);
					smoothedAcceleration = smoothedAcceleration + (acceleration - smoothedAcceleration) * GetEaseFraction(2.0f * ws.leanRate, dt);
				}
				lastVelocity = velocity;

				float along = Dot(smoothedAcceleration, Forward(yaw));
				float across = Dot(smoothedAcceleration, Leftward(yaw));
				float maxPitch = Radiansf(ws.maxLeanPitch);
				float maxRoll = Radiansf(ws.maxLeanRoll);
				if (!IsMoving())
				{
					stairGoal = 0; // standing on stairs she stands upright
				}
				stairBlend += (stairGoal - stairBlend) * GetEaseFraction(ws.stairBlendRate, dt);
				if (fabsf(stairBlend - stairGoal) < 1.0e-4f) stairBlend = stairGoal;
				float stairLean = stairBlend > 0 ? Radiansf(ws.stairLeanUp) * stairBlend : Radiansf(ws.stairLeanDown) * stairBlend;
				// The lean of the gait: walkLean walking, by the speed up to WALK_LEAN_FULL_SPEED and along the travel relative to the facing (back when backpedalling, none strafing), blending into runLean as the gait runs
				float travelAlong = Dot(Forward(travelYaw), Forward(yaw));
				float walkLean = Radiansf(ws.walkLean) * ClampRange(speed / WALK_LEAN_FULL_SPEED, 0, 1) * travelAlong;
				float leadGoal = IsEasingIn() ? 0.0f : PelvisLeadGoal();
				pelvisLead += (leadGoal - pelvisLead) * GetEaseFraction(PELVIS_LEAD_RATE, dt);
				if (fabsf(pelvisLead - leadGoal) < 1.0e-4f) pelvisLead = leadGoal;
				float gaitLean = Lerp(walkLean, Radiansf(ws.runLean), runBlend);
				float pitchGoal = ClampRange(Radiansf(ws.leanPerAcceleration) * along + gaitLean + stairLean, -maxPitch, maxPitch);
				float rollGoal = ClampRange(Radiansf(ws.bankPerAcceleration) * across, -maxRoll, maxRoll);
				if (IsEasingIn())
				{
					pitchGoal = 0;
					rollGoal = 0;
				}

				float k = GetEaseFraction(ws.leanRate, dt);
				leanPitch += (pitchGoal - leanPitch) * k;
				leanRoll += (rollGoal - leanRoll) * k;
				if (fabsf(leanPitch) < 1.0e-5f) leanPitch = 0;
				if (fabsf(leanRoll) < 1.0e-5f) leanRoll = 0;
				rig.Spine().SetBodyLean(Degrees{ leanPitch / DEGREES_TO_RADIANS_QUOTIENT() }, Degrees{ leanRoll / DEGREES_TO_RADIANS_QUOTIENT() });
			}

			// The share of pelvisForwardMetres the pelvis should lead by now (see RUN_PELVIS_FORWARD_GAIN): faded in by the speed up to WALK_LEAN_FULL_SPEED, along the travel relative to the facing, more running
			[[nodiscard]] float PelvisLeadGoal() const
			{
				float travelAlong = Dot(Forward(travelYaw), Forward(yaw));
				return ClampRange(speed / WALK_LEAN_FULL_SPEED, 0, 1) * travelAlong * Lerp(1.0f, RUN_PELVIS_FORWARD_GAIN, runBlend);
			}

			// Moves the swinging feet along their arcs, rolling them, and plants each when it lands
			void AdvanceSwing(float dt, const IDollFloorQuery* floor)
			{
				for (int i = 0; i < 2; i++)
				{
					Swing& sw = swings[i];
					if (!sw.active)
					{
						continue;
					}

					sw.t += dt / sw.seconds;

					// The foot keeps aiming at where it should land as the body moves and turns, until the last quarter of the swing, when it settles on its spot
					if (sw.t < 0.75f)
					{
						AimSwing(i, floor);
					}

					Foot& f = feet[i];
					if (sw.t >= 1)
					{
						bool fromFlight = swings[1 - i].active;
						sw.t = 1;
						f.pinned = sw.toPos;
						f.turn = sw.toTurn;
						if (HasHeelPitch())
						{
							f.turn.roll = heelPitchRad;
							f.ballRoll = 0.0f;
						}
						else
						{
							f.turn.roll = -sw.strike; // the heel strikes, and SettleFeet lays the foot down, or the ball lands and RaiseHeel lowers the heel
							f.ballRoll = f.turn.roll > 0 ? f.turn.roll : 0;
						}
						f.ground = sw.toGround;
						f.normal = sw.toNormal;
						lastSwing = FootOf(i);
						sw.active = false;
						steps++;
						supportClock = 0;

						// A step down beyond autoLandingDropMetres lands as a fall from the height above it, and a landing from flight as runLandingImpact.
						// Going on down a flight of stairs, each foot landing below the other after a stair step down, is a controlled descent, not a fall, so only the first step down a flight dips the pelvis
						float drop = sw.fromGround - sw.toGround;
						bool isStairDown = sw.isStair && drop > 0 && feet[1 - i].ground - sw.toGround >= ws.stairMinRiseMetres;
						bool isDescending = isStairDown && lastLandingWasStairDown;
						float impact = (drop > ws.autoLandingDropMetres && !isDescending) ? sqrtf(2.0f * 9.81f * (drop - ws.autoLandingDropMetres)) : 0.0f;
						lastLandingWasStairDown = isStairDown;
						if (sw.isStair)
						{
							stairSteps++;
						}
						else if (sw.moving)
						{
							stairGoal = 0;
						}
						if (fromFlight)
						{
							float flightImpact = ws.runLandingImpact * runBlend;
							impact = flightImpact > impact ? flightImpact : impact;
						}
						Impact(impact);
					}
					else
					{
						float s = SmoothStep01(sw.t);
						bool earlyLift = sw.isStair && sw.toGround > sw.fromGround;
						f.pinned = SwingArc(sw.fromPos, sw.toPos, sw.t, sw.lift, earlyLift);
						if (sw.swingOut > 0)
						{
							f.pinned = f.pinned + Leftward(yaw) * (Sigma(i) * sw.swingOut * sinf(PI_F * sw.t));
						}
						f.turn.yaw = sw.fromTurn.yaw + WrapToHalfTurn(Radians{ sw.toTurn.yaw - sw.fromTurn.yaw }).radians * s;
						f.turn.slopePitch = Lerp(sw.fromTurn.slopePitch, sw.toTurn.slopePitch, s);
						f.turn.slopeRoll = Lerp(sw.fromTurn.slopeRoll, sw.toTurn.slopeRoll, s);
						if (HasHeelPitch())
						{
							float swingRoll = SwingRoll(sw.t, sw.fromTurn.roll, sw.toeOff, 0.0f);
							f.turn.roll = swingRoll > heelPitchRad ? swingRoll : heelPitchRad;
						}
						else
						{
							f.turn.roll = SwingRoll(sw.t, sw.fromTurn.roll, sw.toeOff, sw.strike);
						}
						f.ground = sw.fromGround < sw.toGround ? sw.fromGround : sw.toGround;
						f.normal = sw.toNormal;
						ClearSwingingSole(i, floor);
					}
				}

				int newest = NewestSwing();
				swing = newest < 0 ? EWalkSide::None : FootOf(newest);
			}

			// Planted feet: the roll of heel strike eases to 0, and the alignment eases to the floor's, about the heel, so the heel stays put
			void SettleFeet(float dt)
			{
				float k = GetEaseFraction(ws.footSettleRate, dt);
				for (int i = 0; i < 2; i++)
				{
					if (swings[i].active)
					{
						continue;
					}

					Foot& f = feet[i];
					float pitch, roll;
					Align(f.normal, f.turn.yaw, OUT pitch, OUT roll);
					if (HasHeelPitch())
					{
						f.turn.roll = heelPitchRad;
					}
					else if (f.turn.roll < 0)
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

			// Where foot i should be under its hip: its place at the bind pose turned with the body, moved along the travel by its part of a sideways stride,
			// the leading foot of a strafe further out and the trailing one nearer, so the feet keep apart. Without sideways travel it is the place under the hip
			[[nodiscard]] Vec3 FootPlace(int i) const
			{
				float bias = Sigma(i) * TravelSideways() * 0.5f * StrideFor(speed);
				return BodyPoint(root, yaw, FootLocal(i, speed)) + Forward(travelYaw) * bias;
			}

			// How far each foot is ahead of, and away from, its place (FootPlace), along the travel, and ahead of its place under the hip along the facing
			void MeasureFeet()
			{
				Vec3 travel = Forward(travelYaw);
				Vec3 forward = Forward(yaw);
				for (int i = 0; i < 2; i++)
				{
					Vec3 place = FootPlace(i);
					Vec3 d = feet[i].pinned - place;
					feet[i].along = Dot(d, travel);
					feet[i].off = FlatDistance(feet[i].pinned, place);
					feet[i].facingAlong = Dot(feet[i].pinned - BodyPoint(root, yaw, legs[i].ankle), forward);
				}
			}

			[[nodiscard]] float Twist(int i) const
			{
				return fabsf(WrapToHalfTurn(Radians{ yaw - feet[i].turn.yaw }).radians);
			}

			[[nodiscard]] static EWalkSide FootOf(int i)
			{
				return i == 0 ? EWalkSide::Left : EWalkSide::Right;
			}

			// Nearly still enough to look round with a head turn: slower than the pivot turn speed of 0.2 m/s, as a body that shuffles its root to keep up with a player who is standing still is not travelling
			[[nodiscard]] bool IsHoldingStill() const
			{
				return !IsEasingIn() && wantSpeed < 0.2f && speed < 0.2f;
			}

			[[nodiscard]] bool IsMoving() const
			{
				return !IsEasingIn() && (wantSpeed > 0.01f || speed > 0.05f);
			}

			// With both feet planted for doubleSupportSeconds, chooses the next swinging foot.
			// Moving (Mark's rule): the foot that is behind the other along the travel swings once it is triggerMetres behind its place under the hip, or turnTriggerMetres from that place as the body turns, or twisted maxFootTwist from the heading.
			// When the feet are level, the foot that did not swing last goes. Stopped: the trailing foot steps up when the feet are more than settleMetres apart along the travel and it is that far from its place, else the foot further from its place steps into it if it is more than settleMetres away, or a twisted foot turns.
			// A planted foot that its leg can hardly reach (forcedStepReach) steps first whatever the rules say, and counts as a forced step if it stepped last too.
			// Running (DoubleSupportNow negative), the planted foot lifts runFlightSeconds before the swinging one lands, if it is behind its place: the flight
			void TryStep(float dt, const IDollFloorQuery* floor)
			{
				if (IsEasingIn())
				{
					return;
				}

				int active = ActiveSwings();
				if (active == 2)
				{
					return;
				}

				bool isMoving = IsMoving();
				float support = DoubleSupportNow();

				if (active == 1)
				{
					int i = swings[0].active ? 0 : 1;
					int j = 1 - i;
					const Swing& sw = swings[i];
					float remaining = (1.0f - sw.t) * sw.seconds;
					// Or sooner, if it trails its hip as far as the leash starts (LeashStart): speeding up, a foot that landed at the slower pace would hold the body back and stretch its leg as it lifts, so it lifts and the flight is longer
					bool isTrailingFar = TrailSpan(j) > LeashStart(j);
					if (support < 0 && isMoving && sw.moving && (remaining <= -support || isTrailingFar) && feet[j].along < 0)
					{
						BeginStep(j, true, floor);
					}
					return;
				}

				supportClock += dt;

				// Walking fast, a trailing foot pushes off as soon as it would be behind its hip by the start of the leash (LeashStart) in the next frame, cutting the double support short, as a walker's does as the pace rises,
				// rather than holding the body back while both feet are planted. Only the part of the trail along the travel counts, travelling (over 0.2 m/s) with the foot turned less than maxFootTwist from the heading: a foot left to the side or twisted in a turn is the leash's to hold and the turn rules' to step
				bool isPushingOff = false;
				if (isMoving && support > 0 && speed > 0.2f)
				{
					for (int k = 0; k < 2; k++)
					{
						if (feet[k].along < 0 && Twist(k) < Radiansf(ws.maxFootTwist) && TrailBehind(k) + speed * dt > LeashStart(k))
						{
							isPushingOff = true;
						}
					}
				}

				if (supportClock < (support > 0 ? support : 0.0f) && !isPushingOff)
				{
					return;
				}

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
					if (lastSwing == EWalkSide::None)
					{
						trailing = feet[1].off > feet[0].off ? 1 : 0;
					}
					else
					{
						trailing = lastSwing == EWalkSide::Left ? 1 : 0;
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
					// Stopped: with the feet apart along the travel the trailing foot comes up beside the other, as a walk stops in alternation; else the foot further from its place, or the more twisted one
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

			// Lifts the foot towards its next spot (AimSwing). The swing's time, lift and roll are those of the gait as it is now: toe off and heel strike along the facing, fading sideways,
			// and stepping backwards a landing ball first
			void BeginStep(int i, bool isMoving, const IDollFloorQuery* floor)
			{
				const Foot& f = feet[i];
				Swing& sw = swings[i];
				sw = Swing{};
				sw.active = true;
				sw.moving = isMoving;
				sw.t = 0;
				sw.seconds = StepSecondsNow();
				sw.lift = Lerp(ws.liftMetres, ws.runLiftMetres, runBlend);
				sw.baseLift = sw.lift;
				sw.order = ++swingOrder;
				sw.fromPos = f.pinned;
				sw.fromTurn = f.turn; // the swing rolls on from the heel rise, or a heel strike not yet laid down
				sw.fromGround = f.ground;

				float forwards = 1.0f, backwards = 0, sideways = 0;
				if (isMoving)
				{
					float c = TravelForwards();
					forwards = c > 0 ? c : 0.0f;
					backwards = c < 0 ? -c : 0.0f;
					sideways = fabsf(TravelSideways());
				}

				if (HasHeelPitch())
				{
					float toeOff = Radiansf(ws.toeOffPitch) * forwards;
					sw.toeOff = toeOff > heelPitchRad ? toeOff : heelPitchRad;
					sw.strike = 0.0f;
				}
				else
				{
					sw.toeOff = ws.orientFeet ? Radiansf(ws.toeOffPitch) * forwards : 0.0f;
					sw.strike = ws.orientFeet ? Radiansf(ws.heelStrikePitch) * forwards - Radiansf(ws.ballStrikePitch) * backwards : 0.0f;
				}
				sw.baseSwingOut = ws.strafeSwingOutMetres * sideways;
				sw.swingOut = sw.baseSwingOut;

				swing = FootOf(i);
				AimSwing(i, floor);
			}

			// Where the swinging foot lands. Moving: half a stride ahead along the travel of where the body will be when it lands (Travel over the rest of the swing), the stride being the speed it will have then times the step period,
			// so the last step of a stop lands beside the other foot. Sideways, the leading foot reaches half a stride further and the trailing foot half a stride less, so it closes up beside the other.
			// Stopped: its place under the hip where the body comes to rest. Either way beside the hip, heading with the body, on the floor
			void AimSwing(int i, const IDollFloorQuery* floor)
			{
				Swing& sw = swings[i];
				float remaining = (1.0f - sw.t) * sw.seconds;
				float accel = AccelerationNow();
				float lead;
				float arrivalSpeed = 0; // the speed it lands at, by which the feet are brought in to the centre line (LineShare)
				if (sw.moving)
				{
					float travel = Travel(speed, goalSpeed, accel, remaining);
					float change = accel * remaining;
					float landingSpeed = speed + ClampRange(goalSpeed - speed, -change, change);
					arrivalSpeed = landingSpeed;
					float stride = StrideFor(landingSpeed); // the stair stride is in the speed, which StairStrideScale slows
					lead = travel + 0.5f * stride + Sigma(i) * TravelSideways() * 0.5f * stride;
				}
				else
				{
					float rest = speed / accel;
					lead = Travel(speed, 0, accel, rest);
				}

				// The tightrope: on its own line the foot lands where it would, on the centre line it lands in front of the other, and the swinging foot bows out to its own side to pass the planted one
				float line = LineShare(arrivalSpeed);
				Vec3 local = FootLocal(i, arrivalSpeed);
				float lineGap = fabsf(legs[0].ankle.y - legs[1].ankle.y) * (1.0f - line);
				sw.swingOut = sw.baseSwingOut + (sw.moving ? line * fmaxf(TIGHTROPE_PASS_METRES - lineGap, 0.0f) : 0.0f);

				local.z = 0;
				Vec3 spot = BodyPoint(root, yaw, local) + Forward(travelYaw) * lead;
				Vec3 home = BodyPoint(root, yaw, local);

				// With a facing apart from the travel the feet never cross: the landing keeps footClearanceMetres to its own side of the other foot, across the facing. The default walk, which travels the way it faces, is left as it was
				int o = 1 - i;
				Vec3 left = Leftward(yaw);
				Vec3 other = swings[o].active ? swings[o].toPos : feet[o].pinned;
				float mine = Dot(spot - root, left);
				float theirs = Dot(other - root, left);
				float clearance = ws.footClearanceMetres * (1.0f - line); // feet on one line are ahead and behind each other, not beside
				if (hasFacing && Sigma(i) * (mine - theirs) < clearance)
				{
					spot = spot + left * (theirs + Sigma(i) * clearance - mine);
				}

				// The floor is searched from the floor the foot stands on now, so a step within maxStepUpMetres or maxStepDownMetres of it is found
				float reference = feet[o].ground > sw.fromGround ? feet[o].ground : sw.fromGround;
				FloorSample s = SampleFloor(floor, spot.x, spot.y, reference);

				// Stairs: a step up or down by stairMinRiseMetres or more, from a level floor to a level floor (a ramp is not a stair), shortens to the stair stride, and its landing moves so the whole sole is on one tread
				sw.isStair = false;
				if (sw.moving && floor)
				{
					const float levelZ = 0.985f; // within about 10 degrees of level
					bool fromLevel = feet[i].normal.z > levelZ;
					auto isStairTo = [&](const FloorSample& to) { return fromLevel && to.normal.z > levelZ && fabsf(to.height - sw.fromGround) >= ws.stairMinRiseMetres; };
					bool isStair = isStairTo(s);
					if (isStair && stairBlend * (s.height - sw.fromGround) <= 0 && ws.stairStrideFraction < 1.0f)
					{
						// The first step onto stairs: the stride shortens now, rather than as the blend comes in
						spot = home + (spot - home) * ws.stairStrideFraction;
						s = SampleFloor(floor, spot.x, spot.y, reference);
						isStair = isStairTo(s);
					}

					if (fromLevel && s.normal.z > levelZ && FitSoleToTread(i, floor, reference, OUT spot))
					{
						s = SampleFloor(floor, spot.x, spot.y, reference);
						isStair = isStairTo(s);
					}

					if (isStair)
					{
						sw.isStair = true;
						stairGoal = s.height > sw.fromGround ? 1.0f : -1.0f;
					}
				}
				sw.lift = sw.baseLift + (sw.isStair ? (s.height > sw.fromGround ? ws.stairLiftExtraMetres : 0.5f * ws.stairLiftExtraMetres) : 0.0f);

				sw.toTurn = FootTurn{};
				sw.toTurn.yaw = yaw;
				Align(s.normal, yaw, OUT sw.toTurn.slopePitch, OUT sw.toTurn.slopeRoll);
				sw.toGround = s.height;
				sw.toNormal = s.normal;
				sw.toPos = StandingAnkle(i, Vec3{ spot.x, spot.y, s.height }, sw.toTurn);
			}

			// The fraction of the flat stride and pace on stairs, by the stair blend
			[[nodiscard]] float StairStrideScale() const
			{
				return Lerp(1.0f, ws.stairStrideFraction, fabsf(stairBlend));
			}

			// The sole of foot i along its heading, from the ankle: from the heel, behind the ankle by a quarter of the ankle to ball length, to the toe tips, ahead of the ball by half that length.
			// The walker knows only the ankle and the ball, so the heel and toes are taken in proportion to them
			[[nodiscard]] float HeelBack(int i) const { return 0.25f * legs[i].toeForward; }
			[[nodiscard]] float ToeFront(int i) const { return 1.5f * legs[i].toeForward; }

			// Moves a stair landing along the travel, by up to 25 cm, to the nearest spot where the heel, the ankle, the ball and the toes are on one floor, so no part of the foot hangs over a step's nose or lands against a riser.
			// The floor under the spot sets the height. False if the spot already fits, or no spot within reach does
			[[nodiscard]] bool FitSoleToTread(int i, const IDollFloorQuery* floor, float reference, IN OUT Vec3& spot) const
			{
				Vec3 f = Forward(yaw);
				Vec3 travel = Forward(travelYaw);
				auto fits = [&](cr_vec3 p)
					{
						float h0 = SampleFloor(floor, p.x, p.y, reference).height;
						const float along[3] = { -HeelBack(i), legs[i].toeForward, ToeFront(i) };
						for (float a : along)
						{
							Vec3 q = p + f * a;
							if (fabsf(SampleFloor(floor, q.x, q.y, reference).height - h0) > 0.5f * ws.stairMinRiseMetres) return false;
						}
						return true;
					};

				if (legs[i].toeForward <= 0 || fits(spot))
				{
					return false;
				}

				for (int32 k = 1; k <= 25; k++)
				{
					float d = 0.01f * (float)k;
					Vec3 ahead = spot + travel * d;
					if (fits(ahead)) { spot = ahead; return true; }
					Vec3 behind = spot - travel * d;
					if (fits(behind)) { spot = behind; return true; }
				}
				return false;
			}

			// How far the floor under the point is above it, from a search maxStepUpMetres up and 5 cm down. 0 or less if the point is on or over the floor, or there is no floor there
			[[nodiscard]] float PenetrationAt(const IDollFloorQuery* floor, cr_vec3 p) const
			{
				FloorHit hit;
				if (floor && floor->TryGetFloor(p, Metres{ ws.maxStepUpMetres }, Metres{ 0.05f }, OUT hit) && isfinite(hit.height))
				{
					return hit.height - p.z;
				}
				return 0;
			}

			// A swinging foot whose heel, ball or toes would go into the floor, as into a riser or over a step's nose, is lifted clear of it.
			// The heel is the point under the ankle, as WalkReport has it, since a heel strike turns the foot about it. The toes are checked only while the foot is not up on its ball, as the toes bend at a toe off
			void ClearSwingingSole(int i, const IDollFloorQuery* floor)
			{
				if (!floor)
				{
					return;
				}

				Foot& f = feet[i];
				Vec3 shownNow = RolledAnkle(i, f.pinned, f.turn);
				float sole = -legs[i].ankle.z;
				const float ball = f.turn.roll > 0 ? PivotForward(i) : legs[i].toeForward;
				const Vec3 points[3] = { Vec3{ 0, 0, sole }, Vec3{ ball, 0, sole }, Vec3{ ToeFront(i), 0, sole } };
				int32 nPoints = f.turn.roll > 0 ? 2 : 3;
				float worst = 0;
				for (int32 k = 0; k < nPoints; k++)
				{
					float pen = PenetrationAt(floor, shownNow + TurnFootVector(f.turn, points[k], true));
					worst = pen > worst ? pen : worst;
				}

				if (worst > 0)
				{
					f.pinned.z += worst;
				}
			}

			// The deepest that the heel or ball of either foot (as WalkReport reports them) is below the floor under it, kept since Start
			void MeasurePenetration(const IDollFloorQuery* floor)
			{
				if (!floor)
				{
					return;
				}

				for (int i = 0; i < 2; i++)
				{
					const Foot& f = feet[i];
					Vec3 heel = f.shown + TurnFootVector(f.turn, Vec3{ 0, 0, -legs[i].ankle.z }, true);
					Vec3 ball = f.shown + TurnFootVector(f.turn, Vec3{ legs[i].toeForward, 0, -legs[i].ankle.z }, true);
					float a = PenetrationAt(floor, heel), b = PenetrationAt(floor, ball);
					float worst = a > b ? a : b;
					worstPenetration = worst > worstPenetration ? worst : worstPenetration;
				}
			}

			// The bounce of a run as a fraction of its half height, -1 at the lowest (mid stance) to +1 at the highest (mid flight). The swing p is the one the pelvis follows and t its progress, 0 to 1.
			// Of the swing's time the last runFlightSeconds is flight, as the next foot lifts that long before it lands, so the swing a landing hands the pelvis to has already run that fraction, f, of its time:
			// t runs from f at a landing to 1 - f at the lift of the next step (mid stance at t = 0.5), then to 1 at the next landing (mid flight at 1 - f / 2), and a whole bounce takes 1 - f of the swing.
			// Over that bounce -cos is lowest at t = 0.5 and highest in mid flight, and at t = 1 and the t = f of the swing that takes over it has the same height and slope, so the pelvis does not jump as a foot lands
			[[nodiscard]] float RunBounceUnit(int p, float t) const
			{
				if (p < 0)
				{
					return -1.0f;
				}

				float seconds = swings[p].seconds;
				float flight = seconds > 0 ? ws.runFlightSeconds * RunCadenceScale() / seconds : 0.0f;
				float f = ClampRange(flight, 0.0f, 0.45f);
				return -cosf(2.0f * PI_F * (t - 0.5f) / (1.0f - f));
			}

			// The root: the floor of the stance feet less the crouch, plus the bob at mid swing (walking) or the bounce (running: highest in flight, lowest at mid stance), shifted towards the stance foot at mid swing when walking,
			// and dropped so that each leg reaches its foot. It rises at riseRate (faster running) and drops at once. Then the landing spring dips it. The rolled ankle targets are found first, as the legs reach for them
			void UpdateBody(float dt)
			{
				int p = PrimarySwing();
				float t = p >= 0 ? swings[p].t : 0.0f;
				float phase = p >= 0 ? sinf(PI_F * t) : 0.0f;
				
				float ground;
				if (swings[0].active && swings[1].active)
				{
					ground = feet[0].ground < feet[1].ground ? feet[0].ground : feet[1].ground;
				}
				else if (swings[0].active)
				{
					ground = feet[1].ground;
				}
				else if (swings[1].active)
				{
					ground = feet[0].ground;
				}
				else
				{
					ground = feet[0].ground > feet[1].ground ? feet[0].ground : feet[1].ground;
				}

				float walkBob = ws.bobMetres * phase;
				float runBob = 0.5f * ws.runBounceMetres * RunBounceUnit(p, t);
				float bob = Lerp(walkBob, runBob, runBlend);
				float crouch = CrouchNow();
				float heelLift = HeelAnkleRiseZ();
				float natural = ground + heelLift - crouch + bob;

				// The pelvis sits its share (pelvisLead) of pelvisForwardMetres ahead of the root, over the feet that land about the root, so the hips, and the reach of the legs below, are measured from where it is.
				// The setting multiplies the share here rather than easing with it, so a change to it shows at once, even paused
				// The pelvis shifts shiftMetres towards the side of the stance foot at mid swing. On the tightrope (LineShare) the stance foot is on the centre line, over which the weight of the body already is, so the body keeps to the line
				// and only the hips take the shift (IDollRig::SetHipSway), the torso, arms and head staying level over the line: the more the feet are on the line, the more of the shift is the hips'
				float shift = p >= 0 ? ws.shiftMetres * phase * Sigma(1 - p) * (1.0f - runBlend) : 0.0f;
				float hipShare = LineShare(speed);
				hipSwayNow = shift * hipShare;
				rig.Spine().SetHipSway(hipSwayNow);
				Vec3 origin = BodyPoint(Vec3{ root.x, root.y, 0 }, yaw, Vec3{ ws.pelvisForwardMetres * pelvisLead, shift - hipSwayNow, 0 });

				for (int i = 0; i < 2; i++)
				{
					if (IsPlanted(i))
					{
						RaiseHeel(i, BodyPoint(origin, yaw, HipLocal(i)), natural, dt);
					}
					feet[i].shown = RolledAnkle(i, feet[i].pinned, feet[i].turn);
				}

				float reachable = 1.0e9f;
				for (int i = 0; i < 2; i++)
				{
					Vec3 hip = BodyPoint(origin, yaw, HipLocal(i));
					float z = ReachRootZ(hip, feet[i].shown, Reach(i));
					reachable = z < reachable ? z : reachable;
				}

				float z = natural < reachable ? natural : reachable;

				// The pelvis drops at most maxPelvisDropMetres below the lower of the feet's floors, so a leg on lower floor behind a step up can still reach
				float lowGround = feet[0].ground < feet[1].ground ? feet[0].ground : feet[1].ground;
				float lowest = lowGround + heelLift - crouch - ws.maxPelvisDropMetres;
				if (z < lowest)
				{
					z = lowest;
				}

				if (!snapRoot && z > root.z)
				{
					float riseRate = ws.riseRate * (1.0f + 3.0f * runBlend);
					float k = riseRate * dt;
					if (riseRate > 0 && k < 1)
					{
						z = root.z + (z - root.z) * k;
					}
				}

				snapRoot = false;
				root.z = z;
				AdvanceDip(dt);
				origin.z = z - dip;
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
				Vec3 hip = BodyPoint(Vec3{ shown.x, shown.y, 0 }, yaw, HipLocal(i));
				FootTurn t = f.turn;
				if (HasHeelPitch())
				{
					t.roll = heelPitchRad;
				}
				else
				{
					float mostRoll = Radiansf(ws.toeOffPitch) * HeelRiseShare(f);
					if (ws.orientFeet && mostRoll > t.roll && legs[i].toeForward > 0 && t.roll >= 0)
					{
						t.roll = mostRoll;
					}
				}
				return (f.ground + HeelAnkleRiseZ() - CrouchNow()) - ReachRootZ(hip, RolledAnkle(i, f.pinned, t), Reach(i));
			}

			// How much of toeOffPitch a planted heel may be raised, by how far its foot is behind its place under the hip along the facing: none up to a centimetre behind, so a foot beside the hip, as in a strafe, does not raise its heel for rounding,
			// rising smoothly to all of it at HEEL_RISE_RAMP_METRES further back. A hard line at a centimetre sent a heel from flat to its full rise in a tenth of a second the frame its foot crossed it
			[[nodiscard]] static float HeelRiseShare(const Foot& f)
			{
				return SmoothStep01((-f.facingAlong - HEEL_RISE_BEHIND_METRES) / HEEL_RISE_RAMP_METRES);
			}

			[[nodiscard]] bool IsPlanted(int i) const
			{
				return !swings[i].active;
			}

			// A planted foot behind its hip that its leg cannot reach with the pelvis at its natural height (for a root height of 0, hip is the hip at that root) rises onto its ball, as a heel does in late stance,
			// by as little as lets the leg reach, up to toeOffPitch. So the pelvis need not drop for a trailing leg, and the swing then rolls on from it into toe off. A foot that landed ball first lowers its heel at footSettleRate
			void RaiseHeel(int i, cr_vec3 hip, float goalZ, float dt)
			{
				Foot& f = feet[i];
				if (HasHeelPitch())
				{
					f.turn.roll = heelPitchRad;
					f.ballRoll = 0.0f;
					return;
				}
				if (!ws.orientFeet || legs[i].toeForward <= 0)
				{
					return;
				}

				if (f.ballRoll > 0)
				{
					f.ballRoll *= 1.0f - GetEaseFraction(ws.footSettleRate, dt);
					if (f.ballRoll < 1.0e-3f) f.ballRoll = 0;
				}

				// A heel that struck (negative roll) is laid down by SettleFeet, but it may rise from there if its leg cannot reach. Waiting for it to lie flat first held the pelvis down, then snapped the heel up in a frame
				bool isStruck = f.turn.roll < 0;
				float before = f.turn.roll;

				if (!isStruck && !IsMoving() && ActiveSwings() == 0)
				{
					// Standing she stands flat footed, and the pelvis comes down instead. A raised heel eases down about its toe
					float k = ws.footSettleRate * dt;
					f.turn.roll = (ws.footSettleRate > 0 && k < 1) ? f.turn.roll * (1 - k) : 0;
					if (f.turn.roll < 1.0e-3f) f.turn.roll = 0;
					f.ballRoll = f.ballRoll < f.turn.roll ? f.ballRoll : f.turn.roll;
					return;
				}

				// A heel no longer needing to be raised eases down at footSettleRate rather than slapping down in a frame
				if (!isStruck)
				{
					float settle = ws.footSettleRate * dt;
					float eased = (ws.footSettleRate > 0 && settle < 1) ? f.turn.roll * (1 - settle) : 0;
					f.turn.roll = eased > f.ballRoll ? eased : f.ballRoll;
				}

				float fullRoll = Radiansf(ws.toeOffPitch);
				float maxRoll = fullRoll * HeelRiseShare(f);
				if (maxRoll <= 0 || ReachRootZ(hip, f.pinned, Reach(i)) >= goalZ)
				{
					return;
				}

				// The least roll that lets the leg reach, up to toeOffPitch
				float goal = maxRoll;
				FootTurn t = f.turn;
				t.roll = maxRoll;
				if (ReachRootZ(hip, RolledAnkle(i, f.pinned, t), Reach(i)) >= goalZ)
				{
					float lo = 0, hi = maxRoll;
					for (int k = 0; k < 12; k++)
					{
						t.roll = 0.5f * (lo + hi);
						if (ReachRootZ(hip, RolledAnkle(i, f.pinned, t), Reach(i)) < goalZ) lo = t.roll; else hi = t.roll;
					}
					goal = hi;
				}

				goal = goal > f.ballRoll ? goal : f.ballRoll;
				if (goal <= f.turn.roll)
				{
					return; // the heel is high enough already, and eases down as above
				}

				// The heel rises at most toeOffPitch in HEEL_RISE_SECONDS, from where it was this frame; meanwhile the pelvis dips the little the leg still needs
				// A frame of no time (a start or restart) places it at once
				// A struck heel comes down flat in its frame before it rises, so the foot turns about its heel and then about its ball, and neither slides
				float most = dt > 0 ? before + fullRoll * dt / HEEL_RISE_SECONDS : goal;
				if (isStruck && most > 0) most = 0;
				f.turn.roll = goal < most ? goal : most;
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
				bool isFacing = !hasFacing || !isChasingFacing || fabsf(WrapToHalfTurn(Radians{ atan2f(facingWant.y, facingWant.x) - yaw }).radians) < 0.01f;
				bool isSettled = isFacing && feet[0].off <= ws.settleMetres && feet[1].off <= ws.settleMetres && stagger <= ws.settleMetres && Twist(0) <= settleTwist && Twist(1) <= settleTwist;
				state = (ActiveSwings() == 0 && speed < 0.01f && isSettled) ? EWalkState::Standing : EWalkState::Settling;
			}

			// A foot whose heel is raised (toes down by its roll) has its ball bone turned back by the roll about the foot's left axis, so the toes lie as flat as the foot did before the heel rose.
			// With the heel down, or the feet not turned, the turn is zero, which forgets it
			void DriveBall(int i)
			{
				const Foot& f = feet[i];
				float roll = HasHeelPitch()
					? (legs[i].ballForward > 0 ? heelPitchRad : 0.0f)
					: ((ws.orientFeet && legs[i].ballForward > 0 && f.turn.roll > 0) ? f.turn.roll : 0.0f);
				Vec3 left = TurnFootVector(f.turn, Vec3{ 0, 1, 0 }, true);
				rig.Feet().SetFootBallTurn(legs[i].chain, left, Degrees(Radians{ -roll }));
			}

			// The ankles of the legs on the feet by two bone limb IK, the knees bending along the facing, and the feet turned as the walker turns them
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
					rig.Limbs().SetLimbTarget(legs[i].chain, f.shown, pole, 1.0f);

					if (ws.orientFeet)
					{
						Vec3 fingers = TurnFootVector(f.turn, legs[i].fingers, true);
						Vec3 palm = TurnFootVector(f.turn, legs[i].palm, true);
						rig.Limbs().SetLimbEndOrientation(legs[i].chain, fingers, palm, 1.0f);
					}

					DriveBall(i);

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

			// The frame's counts: both feet in the air, and the gap across the facing between the ankle targets
			void CountFrame()
			{
				if (swings[0].active && swings[1].active)
				{
					flightFrames++;
				}

				footGap = Sigma(0) * Dot(feet[0].shown - feet[1].shown, Leftward(yaw));
				// Feet brought to one line (tightrope) have no gap to keep, and are crossed only when the one is over the other's side by a centimetre
				float line = LineShare(speed);
				if (footGap < 0.5f * ws.footClearanceMetres * (1.0f - line) - 0.01f * line)
				{
					crossoverFrames++;
				}
			}

			// The arm on the side of a foot swings against that foot: -1 (back) when the foot is half the longest step ahead of its place under the hip, along the facing, 1 (forward) when it is that far behind
			[[nodiscard]] float ArmSwing(int i) const
			{
				float half = 0.5f * Lerp(ws.maxStepMetres, 0.6f * ws.runMaxStepMetres, runBlend);
				return ClampRange(-feet[i].facingAlong / half, -1.0f, 1.0f);
			}

			// Hangs a free arm from its shoulder, armHangFraction of its length down and armOutwardsMetres out to its side, and swings it armSwingMetres forwards and back against the foot on its side, the elbow bending back.
			// Running the hands pump further and hang higher (runArmSwingMetres, runArmHangFraction)
			void DriveArms(const ISkeletonPose& pose)
			{
				Matrix4x4 model = Model();
				float swingMetres = Lerp(ws.armSwingMetres, ws.runArmSwingMetres, runBlend);
				float hang = Lerp(ws.armHangFraction, ws.runArmHangFraction, runBlend);
				for (int i = 0; i < 2; i++)
				{
					WalkArm& arm = arms[i];
					if (arm.bones.root < 0 || arm.isBusy)
					{
						continue;
					}

					// The shoulder as animated, without the IK of the last solve. The target is fixed to the bone that carries the arm (its anchor), so when the rig leans and banks the torso the target moves with the shoulder,
					// and the arm hangs from the leaned shoulder rather than reaching back to where the shoulder would be upright. The hang below the shoulder is turned back by the lean first, so after the rig leans it the hand still hangs down
					Vec3 shoulder;
					TransformPosition(model, AnimatedWorld(pose, arm.bones.root).GetPosition(), OUT shoulder);
					float sideSign = i == 0 ? 1.0f : -1.0f;
					Vec3 handLocal{ swingMetres * ArmSwing(i), ws.armOutwardsMetres * sideSign, -hang * arm.length };
					Vec3 hand = shoulder + ToWorldDirection(handLocal);
					Vec3 elbowOffset = ToWorldDirection(Vec3{ -0.5f, 0.2f * sideSign, 0 });
					Vec3 pole = Lerp(shoulder, hand, 0.5f) + elbowOffset;
					if (arm.anchor >= 0)
					{
						Vec3 hangUnleaned = RotateVectorAboutAxis(RotateVectorAboutAxis(hand - shoulder, Leftward(yaw), -leanPitch), Forward(yaw), leanRoll); // the lean is a pitch about the body's left, then a roll to the left
						Matrix4x4 toAnchor = InvertMatrix(model * AnimatedWorld(pose, arm.anchor));
						Vec3 anchorPoint;
						TransformPosition(toAnchor, shoulder + hangUnleaned, OUT anchorPoint);
						rig.Limbs().SetLimbTargetOnBone(arm.chain, names[arm.anchor], anchorPoint, pole, 1.0f);
					}
					else
					{
						rig.Limbs().SetLimbTarget(arm.chain, hand, pole, 1.0f);
					}
					arm.isDriven = true;
				}
			}

			// The model space transform of the bone as animated: its local transforms from the root, without IK corrections
			[[nodiscard]] Matrix4x4 AnimatedWorld(const ISkeletonPose& pose, int32 bone) const
			{
				Matrix4x4 m = pose.GetBoneLocal(bone);
				for (int32 p = parents[bone]; p >= 0; p = parents[p])
				{
					m = pose.GetBoneLocal(p) * m;
				}
				return m;
			}

			void FillReport()
			{
				int newest = NewestSwing();
				report.state = state;
				report.swingFoot = swing;
				report.lastSwingFoot = lastSwing;
				report.swingProgress = newest >= 0 ? swings[newest].t : 0.0f;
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
					r.isPlanted = !swings[i].active;
				r.swingPhase = swings[i].active ? swings[i].t : 0.0f;
				const float swingX = swings[i].toPos.x - swings[i].fromPos.x;
				const float swingY = swings[i].toPos.y - swings[i].fromPos.y;
				r.swingStride = sqrtf(swingX * swingX + swingY * swingY);
				}

				report.velocity = Forward(travelYaw) * speed;
				report.travelHeading = Degrees{ travelYaw / DEGREES_TO_RADIANS_QUOTIENT() };
				report.hasFacing = hasFacing;
				report.isAirborne = state != EWalkState::Off && swings[0].active && swings[1].active;
				report.flightFrames = flightFrames;
				report.runBlend = runBlend;
				report.landings = landings;
				report.landingDip = dip;
				report.footGap = footGap;
				report.crossoverFrames = crossoverFrames;
				report.leanPitch = Degrees{ leanPitch / DEGREES_TO_RADIANS_QUOTIENT() };
				report.leanRoll = Degrees{ leanRoll / DEGREES_TO_RADIANS_QUOTIENT() };
				report.torsoTwist = Degrees{ torsoTwist / DEGREES_TO_RADIANS_QUOTIENT() };
				report.isHoldingFacing = hasFacing && !isChasingFacing;
				report.stairBlend = stairBlend;
				report.isOnStairs = fabsf(stairBlend) > 0.5f;
				report.stairSteps = stairSteps;
				report.worstSolePenetration = worstPenetration;
			}
		};
	}

	IDollWalker* CreateDollWalker(IDollRig& rig, ArrayInternal<Bone> bones)
	{
		return new DollWalker(rig, bones);
	}
}
