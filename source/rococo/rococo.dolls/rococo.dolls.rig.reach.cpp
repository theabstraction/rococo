#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The reach follow-through of the doll rig: the clavicles and the spine (IDollReachFollowThrough). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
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

		struct RigReachComponent final : IRigReachComponent
		{
			IRigCore& core;

			ReachLimb reaches[MAX_LIMBS];
			std::vector<BoneIndex> reachSpine;
			ReachSettings reachSettings;

			const IRigFeetQuery* feet = nullptr;
			const IRigLimbQuery* limbRig = nullptr;
			explicit RigReachComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigFeetQuery& feetQuery, const IRigLimbQuery& limbs) override
			{
				feet = &feetQuery;
				limbRig = &limbs;
			}

			int32 ReachSpineCount() const override
			{
				return (int32)reachSpine.size();
			}

			BoneIndex ReachSpineBone(int32 index) const override
			{
				return reachSpine[(size_t)index];
			}

			ReachSettings Settings() const override
			{
				return reachSettings;
			}

			bool IsActive() const override
			{
				for (auto& r : reaches)
				{
					if (r.isInUse && r.amount > 0) return true;
				}
				return false;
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
						Throw(0, "%s: the clavicle '%s' is in the reach spine. A clavicle turns on its own, after the spine", functionName, core.BoneName(clavicle));
					}
				}

				if (!core.IsDescendant(carried, top))
				{
					Throw(0, "%s: the last spine bone '%s' is not an ancestor of '%s', so the spine cannot carry the limb", functionName, core.BoneName(top), core.BoneName(carried));
				}
			}

			void SetLimbReachBones(cstr chainBones, cstr clavicleBone)
			{
				cstr fn = "IDollRig.SetLimbReachBones";
				BoneChain2 chain = core.ParseChain2(fn, chainBones);

				std::vector<BoneIndex> clavicles;
				clavicles.resize((size_t)core.ParseBoneList(fn, clavicleBone));
				for (int32 i = 0; i < (int32)clavicles.size(); i++) clavicles[i] = core.ParsedBone(i);
				if (clavicles.size() > 1)
				{
					Throw(0, "%s: '%s' has to name one clavicle bone, or be blank", fn, clavicleBone);
				}

				BoneIndex clavicle = clavicles.empty() ? BoneIndex::Invalid() : clavicles[0];
				if (clavicle && !core.IsDescendant(chain.root, clavicle))
				{
					Throw(0, "%s: the clavicle '%s' is not an ancestor of '%s', the root of '%s'", fn, core.BoneName(clavicle), core.BoneName(chain.root), chainBones);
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

			void ClearLimbReachBones(cstr chainBones)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.ClearLimbReachBones", chainBones);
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

			void SetReachSpine(cstr spineBones)
			{
				cstr fn = "IDollRig.SetReachSpine";
				std::vector<BoneIndex> spine;
				spine.resize((size_t)core.ParseBoneList(fn, spineBones));
				for (int32 i = 0; i < (int32)spine.size(); i++) spine[i] = core.ParsedBone(i);
				if (spine.size() > MAX_SPINE_BONES)
				{
					Throw(0, "%s: '%s' names %llu bones. The most is %d", fn, spineBones, (unsigned long long) spine.size(), (int)MAX_SPINE_BONES);
				}

				for (size_t i = 1; i < spine.size(); i++)
				{
					if (!core.IsDescendant(spine[i], spine[i - 1]))
					{
						Throw(0, "%s: in '%s' bone '%s' is not a descendant of '%s'", fn, spineBones, core.BoneName(spine[i]), core.BoneName(spine[i - 1]));
					}
				}

				if (feet->Pelvis())
				{
					for (BoneIndex b : spine)
					{
						for (int32 legIndex = 0; legIndex < LEG_COUNT; legIndex++)
						{
							BoneChain2 leg = feet->Leg(legIndex);
							if (b == leg.root || core.IsDescendant(leg.root, b))
							{
								Throw(0, "%s: '%s' carries the leg from '%s', so its follow-through would undo foot planting. Give the spine bones above the legs", fn, core.BoneName(b), core.BoneName(leg.root));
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

			void SetReachSettings(const ReachSettings& settings)
			{
				reachSettings = settings;
			}

			const ReachSettings& GetReachSettings() const
			{
				return reachSettings;
			}

			// The turn about the pivot that takes the point towards the target, by up to maxRadians, times the fraction. False if there is no turn to make
			[[nodiscard]] static bool TryTurnTowards(cr_vec3 pivot, cr_vec3 from, cr_vec3 target, float maxRadians, float fraction, OUT Vec3& axis, OUT float& radians)
			{
				Vec3 a = from - pivot, b = target - pivot;
				Vec3 unitA, unitB;
				if (!TryNormalize(a, OUT unitA, TINY) || !TryNormalize(b, OUT unitB, TINY))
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
					RigLimbTarget limb = r.isClearing ? RigLimbTarget{} : limbRig->FindTargetedLimb(r.chain);
					if (limb.isFound && start < 1.0f)
					{
						Vec3 root = core.Position(r.chain.root);
						Vec3 mid = core.Position(r.chain.mid);
						float length = Length(mid - root) + Length(core.Position(r.chain.end) - mid) + Length(limb.endOffset);
						Vec3 target = TransformPosition(inverseModel, limb.worldTarget);
						if (length > 1.0e-4f)
						{
							// The target's own distance, not that of the effector gliding to it, so a limb animated straight, such as an arm hanging, does not count as reaching, and the demand falls with the weight as the limb eases out
							float f = Clamp01((Length(target - root) / length - start) / (1.0f - start));
							demand = SmoothStep01(f) * limb.weight;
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
					Vec3 pivot = core.Position(reachSpine[0]);
					Vec3 sum{ 0, 0, 0 };
					for (auto& r : reaches)
					{
						Vec3 axis;
						float radians;
						if (r.isInUse && r.hasTarget && r.amount > 0 && TryTurnTowards(pivot, core.Position(r.chain.root), r.target, maxSpine, r.amount, OUT axis, OUT radians))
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
							core.RotateBone(b, step);
						}
						core.EditReport([&](RigReport& report) { report.spineTurn = Degrees(Radians{ total }); });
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
					if (r.clavicle && maxClavicle > 0 && TryTurnTowards(core.Position(r.clavicle), core.Position(r.chain.root), r.target, maxClavicle, r.amount, OUT axis, OUT radians))
					{
						core.RotateBone(r.clavicle, RotationAboutAxis(axis, radians));
						Degrees turn = Radians{ radians };
						if (turn.degrees > core.Report().clavicleTurn.degrees)
						{
							core.EditReport([&](RigReport& report) { report.clavicleTurn = turn; });
						}
					}

					core.EditReport([&](RigReport& report) { report.limbsAssisted++; });
				}
			}
		};
	}

	IRigReachComponent* CreateRigReachComponent(IRigCore& core)
	{
		return new RigReachComponent(core);
	}
}
