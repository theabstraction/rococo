#include <rococo.dolls.reach.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <math.h>

// Reaching out to press buttons and pull levers on top of the hand contacts of IDollRig, see rococo.dolls.reach.h for the rules

using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Strings;

namespace Rococo::Dolls::IK
{
	namespace
	{
		constexpr float CONTACT_WEIGHT = 0.97f; // The weight past which a hand stopped short is taken as having got as far as it can
		constexpr float CLOSING_METRES = 0.001f; // A gap shrinking by less than this is no longer closing

		[[nodiscard]] bool IsFinite3(cr_vec3 v)
		{
			return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
		}

		[[nodiscard]] bool TryUnitVec(cr_vec3 v, OUT Vec3& unit)
		{
			float len = Length(v);
			if (!IsFinite3(v) || !(len > 1.0e-6f))
			{
				return false;
			}
			unit = v * (1.0f / len);
			return true;
		}

		// The part of v across the unit normal
		[[nodiscard]] Vec3 Across(cr_vec3 v, cr_vec3 unitNormal)
		{
			return v - unitNormal * Dot(v, unitNormal);
		}

		void CheckRange(cstr fn, cstr name, float value, float lo, float hi)
		{
			if (!isfinite(value) || value < lo || value > hi)
			{
				Throw(0, "%s: %s was %g. It has to be from %g to %g", fn, name, value, lo, hi);
			}
		}

		// The target with a unit normal and an axis across it. Throws if it has none
		[[nodiscard]] ReachTarget CheckedTarget(cstr fn, const ReachTarget& target)
		{
			if (!IsFinite3(target.worldPoint) || !IsFinite3(target.worldNormal) || !IsFinite3(target.worldAxis))
			{
				Throw(0, "%s: the point (%g, %g, %g), normal (%g, %g, %g) and axis (%g, %g, %g) of the target have to be finite", fn, target.worldPoint.x, target.worldPoint.y, target.worldPoint.z,
					target.worldNormal.x, target.worldNormal.y, target.worldNormal.z, target.worldAxis.x, target.worldAxis.y, target.worldAxis.z);
			}

			if (target.kind != EReachKind::Press && target.kind != EReachKind::Grip)
			{
				Throw(0, "%s: unknown reach kind %d", fn, (int)target.kind);
			}

			ReachTarget t = target;
			if (!TryUnitVec(target.worldNormal, OUT t.worldNormal))
			{
				Throw(0, "%s: the normal of the target is zero", fn);
			}

			if (!TryUnitVec(Across(target.worldAxis, t.worldNormal), OUT t.worldAxis))
			{
				Throw(0, "%s: the axis (%g, %g, %g) of the target is zero or along its normal (%g, %g, %g)", fn, target.worldAxis.x, target.worldAxis.y, target.worldAxis.z, t.worldNormal.x, t.worldNormal.y, t.worldNormal.z);
			}

			return t;
		}

		[[nodiscard]] cstr SideName(EReachHand side)
		{
			return side == EReachHand::Left ? "left" : "right";
		}

		struct ReachArm
		{
			HString chain;
			Vec3 fingertip{ 0, 0, 0 };
			Vec3 palm{ 0, 0, 0 };
			Vec3 savedOffset{ 0, 0, 0 }; // The end offset of the limb before the reach, put back once its contact has eased out
			bool hasSavedOffset = false;
			bool isBusy = false;
			bool isReleasing = false;    // The hand is easing off a reach that is no longer the reach under way
		};

		struct DollReach final : IDollReach
		{
			IDollRig& rig;
			ReachArm arms[2];
			DollReachSettings settings;
			ReachStatus status;
			ReachTarget target;
			EReachHand hand = EReachHand::None; // The hand of the reach under way, None when Idle
			bool isAwaitingSolve = false;      // Start or MoveTarget gave the rig a new goal, so what the rig reports is not of it until a solve after the next Advance
			float reachSeconds = 0;            // Since Start
			float stalledSeconds = 0;          // Stopped short, at full weight, the gap not closing
			float bestGap = 0;
			Vec3 sight{ 0, 0, 0 };             // SetSight
			bool hasSight = false;
			bool isGoalOnSight = false;        // The last contact given was short of the target, on the line of sight (GoalPoint)

			DollReach(IDollRig& _rig) : rig(_rig)
			{
			}

			void Free() override
			{
				delete this;
			}

			[[nodiscard]] static int32 Index(cstr fn, EReachHand side)
			{
				if (side == EReachHand::Left) return 0;
				if (side == EReachHand::Right) return 1;
				Throw(0, "%s: the side has to be Left or Right, not %d", fn, (int)side);
			}

			[[nodiscard]] ReachArm& Arm(EReachHand side)
			{
				return arms[side == EReachHand::Left ? 0 : 1];
			}

			void SetArms(cstr leftArm, cstr rightArm) override
			{
				cstr fn = "IDollReach.SetArms";
				if (status.state != EReachState::Idle || arms[0].isReleasing || arms[1].isReleasing)
				{
					Throw(0, "%s: a reach is under way", fn);
				}

				cstr chains[2] = { leftArm ? leftArm : "", rightArm ? rightArm : "" };
				for (int32 i = 0; i < 2; i++)
				{
					if (*chains[i])
					{
						(void)rig.GetLimbEndOffset(chains[i]); // throws if the chain is not found or not parent to child
					}
				}

				for (int32 i = 0; i < 2; i++)
				{
					arms[i].chain = chains[i];
					arms[i].hasSavedOffset = false;
				}
			}

			void SetFingertip(EReachHand side, cr_vec3 localOffset) override
			{
				cstr fn = "IDollReach.SetFingertip";
				int32 i = Index(fn, side);
				if (!IsFinite3(localOffset) || Length(localOffset) > 1.0f)
				{
					Throw(0, "%s: the offset (%g, %g, %g) has to be finite and at most a metre long", fn, localOffset.x, localOffset.y, localOffset.z);
				}
				arms[i].fingertip = localOffset;
			}

			void SetPalm(EReachHand side, cr_vec3 localOffset) override
			{
				cstr fn = "IDollReach.SetPalm";
				int32 i = Index(fn, side);
				if (!IsFinite3(localOffset) || Length(localOffset) > 1.0f)
				{
					Throw(0, "%s: the offset (%g, %g, %g) has to be finite and at most a metre long", fn, localOffset.x, localOffset.y, localOffset.z);
				}
				arms[i].palm = localOffset;
			}

			void SetHandBusy(EReachHand side, bool isBusy) override
			{
				arms[Index("IDollReach.SetHandBusy", side)].isBusy = isBusy;
			}

			bool IsHandBusy(EReachHand side) const override
			{
				return arms[Index("IDollReach.IsHandBusy", side)].isBusy;
			}

			void SetSettings(const DollReachSettings& s) override
			{
				cstr fn = "IDollReach.SetSettings";
				CheckRange(fn, "blendRate", s.blendRate, 0.1f, 100.0f);
				CheckRange(fn, "maxReachFraction", s.maxReachFraction, 0.1f, 1.0f);
				CheckRange(fn, "pressOffset", s.pressOffset, 0, 0.1f);
				CheckRange(fn, "gripOffset", s.gripOffset, 0, 0.1f);
				CheckRange(fn, "contactMetres", s.contactMetres, 0.0005f, 0.1f);
				CheckRange(fn, "outOfReachSeconds", s.outOfReachSeconds, 0, 10.0f);
				CheckRange(fn, "maxReachSeconds", s.maxReachSeconds, 0.1f, 30.0f);
				CheckRange(fn, "extraReachMetres", s.extraReachMetres, 0, 1.0f);
				CheckRange(fn, "stretchMetres", s.stretchMetres, 0, 5.0f);
				settings = s;
			}

			void SetSight(cr_vec3 worldEye) override
			{
				if (!IsFinite3(worldEye))
				{
					Throw(0, "IDollReach.SetSight: the eye (%g, %g, %g) has to be finite", worldEye.x, worldEye.y, worldEye.z);
				}
				sight = worldEye;
				hasSight = true;
			}

			void ClearSight() override
			{
				hasSight = false;
			}

			const DollReachSettings& Settings() const override
			{
				return settings;
			}

			cstr ArmChain(EReachHand side) const override
			{
				return arms[Index("IDollReach.ArmChain", side)].chain.c_str();
			}

			// How far the shoulder of the side is from the point, less how far the arm reaches. Negative or zero is in reach. FLT_MAX for an arm without a chain
			[[nodiscard]] float Shortfall(const ISkeletonPose& pose, cr_m4x4 model, cr_vec3 worldPoint, int32 i) const
			{
				if (arms[i].chain.length() == 0)
				{
					return 3.0e38f;
				}

				LimbMeasure m = rig.MeasureLimb(pose, model, arms[i].chain);
				return Length(worldPoint - m.rootWorld) - (m.length * settings.maxReachFraction + settings.extraReachMetres + settings.stretchMetres);
			}

			EReachHand ChooseHand(const ISkeletonPose& pose, cr_m4x4 model, cr_vec3 worldPoint, EReachHand which) const override
			{
				cstr fn = "IDollReach.ChooseHand";
				if (!IsFinite3(worldPoint))
				{
					Throw(0, "%s: the point (%g, %g, %g) has to be finite", fn, worldPoint.x, worldPoint.y, worldPoint.z);
				}

				if (which == EReachHand::Left || which == EReachHand::Right)
				{
					int32 i = which == EReachHand::Left ? 0 : 1;
					return Shortfall(pose, model, worldPoint, i) <= 0 ? which : EReachHand::None;
				}

				if (which != EReachHand::Auto)
				{
					Throw(0, "%s: the hand has to be Left, Right or Auto, not %d", fn, (int)which);
				}

				float shortfall[2] = { Shortfall(pose, model, worldPoint, 0), Shortfall(pose, model, worldPoint, 1) };
				for (int32 pass = 0; pass < 2; pass++)
				{
					bool wantBusy = pass == 1;
					int32 best = -1;
					for (int32 i = 0; i < 2; i++)
					{
						if (arms[i].isBusy == wantBusy && shortfall[i] <= 0 && (best < 0 || shortfall[i] < shortfall[best]))
						{
							best = i;
						}
					}

					if (best >= 0)
					{
						return best == 0 ? EReachHand::Left : EReachHand::Right;
					}
				}

				return EReachHand::None;
			}

			// Where the hand goes for the target: the target itself, or for a stretch with a line of sight to a target beyond the arm, the furthest point on the line from the eye to the target that is within
			// SIGHT_REACH of the arm's reach from the shoulder, so the hand gets there without being clamped and, from the eye, lies over the target. With no such point the rig clamps the target along the line from the shoulder
			[[nodiscard]] Vec3 GoalPoint(const LimbMeasure& m, OUT bool& isOnSight) const
			{
				isOnSight = false;
				Vec3 b = target.worldPoint;
				float reach = m.length * settings.maxReachFraction;
				if (settings.stretchMetres <= 0 || !hasSight || Length(b - m.rootWorld) <= reach)
				{
					return b;
				}

				constexpr float SIGHT_REACH = 0.92f; // inside the clamp of the rig, which would otherwise pull the hand off the line, with room for the wrist to lay the fingertip on the goal
				float r = reach * SIGHT_REACH;
				Vec3 d = b - sight;
				Vec3 f = sight - m.rootWorld;
				float a = Dot(d, d);
				float bq = 2.0f * Dot(d, f);
				float c = Dot(f, f) - r * r;
				float disc = bq * bq - 4.0f * a * c;
				if (a < 1.0e-8f || disc < 0)
				{
					return b;
				}

				float t = (-bq + sqrtf(disc)) / (2.0f * a); // the far crossing of the sphere of reach, towards the target
				if (!(t > 0))
				{
					return b;
				}

				isOnSight = t < 1.0f;
				return t < 1.0f ? sight + d * t : b;
			}

			// The contact the rig is given for the goal, with the fingers of a press along the line of the arm across the surface, so the wrist barely bends
			[[nodiscard]] HandContactTarget MakeContact(cr_vec3 shoulderWorld, cr_vec3 goal) const
			{
				HandContactTarget c;
				c.worldPoint = goal;
				c.worldNormal = target.worldNormal;
				c.blendRate = settings.blendRate;
				c.maxReachFraction = settings.maxReachFraction;
				c.weight = 1.0f;
				if (target.kind == EReachKind::Press)
				{
					c.kind = EHandContactKind::PropReach;
					c.palmOffset = settings.pressOffset;
					Vec3 along;
					c.worldUp = TryUnitVec(Across(goal - shoulderWorld, target.worldNormal), OUT along) ? along : target.worldAxis;
				}
				else
				{
					c.kind = EHandContactKind::DoorHandle;
					c.palmOffset = settings.gripOffset;
					c.worldUp = target.worldAxis;
				}
				return c;
			}

			void GiveContact(const ISkeletonPose& pose, cr_m4x4 model)
			{
				ReachArm& arm = Arm(hand);
				LimbMeasure m = rig.MeasureLimb(pose, model, arm.chain);
				Vec3 goal = GoalPoint(m, OUT isGoalOnSight);
				rig.SetHandContact(arm.chain, MakeContact(m.rootWorld, goal));
			}

			void SetState(EReachState state)
			{
				status.state = state;
				status.stateSeconds = 0;
			}

			EReachHand Start(const ISkeletonPose& pose, cr_m4x4 model, const ReachTarget& newTarget, EReachHand which) override
			{
				cstr fn = "IDollReach.Start";
				ReachTarget t = CheckedTarget(fn, newTarget);
				if (which != EReachHand::Left && which != EReachHand::Right && which != EReachHand::Auto)
				{
					Throw(0, "%s: the hand has to be Left, Right or Auto, not %d", fn, (int)which);
				}

				EReachHand chosen = ChooseHand(pose, model, t.worldPoint, which);
				if (chosen == EReachHand::None)
				{
					status.isOutOfReach = true;
					return EReachHand::None;
				}

				if (hand != EReachHand::None && hand != chosen)
				{
					ReachArm& old = Arm(hand);
					rig.ClearHandContact(old.chain);
					old.isReleasing = true;
				}

				ReachArm& arm = Arm(chosen);
				arm.isReleasing = false;
				if (!arm.hasSavedOffset)
				{
					arm.savedOffset = rig.GetLimbEndOffset(arm.chain);
					arm.hasSavedOffset = true;
				}

				Vec3 palm = (arm.palm.x == 0 && arm.palm.y == 0 && arm.palm.z == 0) ? arm.savedOffset : arm.palm;
				rig.SetLimbEndOffset(arm.chain, t.kind == EReachKind::Press ? arm.fingertip : palm);

				target = t;
				hand = chosen;
				GiveContact(pose, model);

				status.hand = chosen;
				status.kind = t.kind;
				status.isOutOfReach = false;
				status.isStretched = false;
				status.gap = 0;
				SetState(EReachState::Reaching);
				isAwaitingSolve = true;
				reachSeconds = 0;
				stalledSeconds = 0;
				bestGap = 3.0e38f;
				return chosen;
			}

			void MoveTarget(const ReachTarget& newTarget) override
			{
				ReachTarget t = CheckedTarget("IDollReach.MoveTarget", newTarget);
				if (hand == EReachHand::None || status.state == EReachState::Releasing || status.state == EReachState::Idle)
				{
					return;
				}

				if (t.kind != target.kind)
				{
					Throw(0, "IDollReach.MoveTarget: the kind of the target cannot change during a reach");
				}

				target = t;
				isAwaitingSolve = true;
			}

			bool Act() override
			{
				if (status.state != EReachState::Contact)
				{
					return false;
				}
				SetState(EReachState::Acting);
				return true;
			}

			void Release() override
			{
				if (status.state == EReachState::Idle || status.state == EReachState::Releasing || hand == EReachHand::None)
				{
					return;
				}

				rig.ClearHandContact(Arm(hand).chain);
				SetState(EReachState::Releasing);
			}

			// Puts back the end offset of an arm whose contact has eased out
			void Restore(ReachArm& arm)
			{
				if (arm.hasSavedOffset)
				{
					rig.SetLimbEndOffset(arm.chain, arm.savedOffset);
					arm.hasSavedOffset = false;
				}
				arm.isReleasing = false;
			}

			void Advance(float dt, const ISkeletonPose& pose, cr_m4x4 model) override
			{
				if (!isfinite(dt) || dt < 0)
				{
					Throw(0, "IDollReach.Advance: dt was %g. It has to be finite and not negative", dt);
				}

				for (auto& arm : arms)
				{
					if (arm.isReleasing && !rig.HasHandContact(arm.chain))
					{
						Restore(arm);
					}
				}

				status.stateSeconds += dt;
				if (hand == EReachHand::None)
				{
					return;
				}

				ReachArm& arm = Arm(hand);
				HandContactStatus cs = rig.GetHandContactStatus(arm.chain);
				status.weight = cs.weight;
				if (cs.isSolved)
				{
					status.gap = cs.gap;
				}

				if (status.state == EReachState::Releasing)
				{
					if (!cs.hasContact)
					{
						Restore(arm);
						hand = EReachHand::None;
						status.weight = 0;
						SetState(EReachState::Idle);
					}
					return;
				}

				reachSeconds += dt;
				bool isFresh = !isAwaitingSolve && cs.isSolved;
				isAwaitingSolve = false;

				if (status.state == EReachState::Reaching && isFresh)
				{
					if (!cs.isClamped && cs.gap <= settings.contactMetres)
					{
						status.isStretched = isGoalOnSight;
						SetState(EReachState::Contact);
						status.contacts++;
					}
					else
					{
						// Held short: clamped by the rig, or on the line of sight with the arm near its full stretch, where the wrist may not lay the hand on the goal to within contactMetres
						bool isHeldShort = cs.isClamped || isGoalOnSight;
						if (isHeldShort && cs.weight >= CONTACT_WEIGHT && cs.gap > bestGap - CLOSING_METRES)
						{
							stalledSeconds += dt;
						}
						else
						{
							stalledSeconds = 0;
						}

						if (cs.gap < bestGap - CLOSING_METRES)
						{
							bestGap = cs.gap;
						}

						bool isStopped = isHeldShort && cs.weight >= CONTACT_WEIGHT && stalledSeconds >= settings.outOfReachSeconds;
						if (isStopped && settings.stretchMetres > 0 && Shortfall(pose, model, target.worldPoint, hand == EReachHand::Left ? 0 : 1) <= 0)
						{
							// The arm is at full stretch towards a target that is within the stretch: the hand is as near as it will get
							status.isStretched = true;
							SetState(EReachState::Contact);
							status.contacts++;
						}
						else if (isStopped || reachSeconds >= settings.maxReachSeconds)
						{
							status.isOutOfReach = true;
							Release();
							return;
						}
					}
				}
				else if (status.state == EReachState::Reaching && reachSeconds >= settings.maxReachSeconds)
				{
					status.isOutOfReach = true;
					Release();
					return;
				}

				GiveContact(pose, model);
			}

			const ReachStatus& Status() const override
			{
				return status;
			}
		};
	}

	IDollReach* CreateDollReach(IDollRig& rig)
	{
		return new DollReach(rig);
	}
}
