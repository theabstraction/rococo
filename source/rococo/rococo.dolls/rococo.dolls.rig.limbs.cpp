#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The two bone limbs and the hand contacts of the doll rig (IDollLimbs, IDollContacts). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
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
			float lastForearmTwist = 0;  // Radians of forearm roll applied by the last end-orientation solve
			bool hasForearmTwist = false;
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

		// The end offsets of SetLimbEndOffset belong to the chain, not to the slot of its target, so they outlive a slot that eases out and goes idle
		struct EndOffset
		{
			BoneChain2 chain;
			Vec3 offset{ 0, 0, 0 };
			bool isInUse = false;
		};

		struct RigLimbsComponent final : IRigLimbsComponent
		{
			IRigCore& core;

			Limb limbs[MAX_LIMBS];
			EndOffset endOffsets[2 * MAX_LIMBS];
			HandSettings handSettings;
			explicit RigLimbsComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			HandSettings Hand() const override
			{
				return handSettings;
			}

			void EaseWeights(float dt) override
			{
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
			}

			bool IsActive() const override
			{
				for (auto& limb : limbs)
				{
					if (limb.isInUse && !limb.IsIdle()) return true;
				}
				return false;
			}

			void SetLimbTarget(cstr chainBones, cr_vec3 worldTarget, cr_vec3 worldPole, float weight)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetLimbTarget", chainBones);

				if (!IsFinite(worldTarget) || !IsFinite(worldPole))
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
						limb.bindRelation = TransposeMatrix(GetRotationPart(core.BindWorld(chain.mid))) * GetRotationPart(core.BindWorld(chain.end));
						return limb;
					}
				}

				Throw(0, "%s: there is no room for '%s'. A rig has at most %d limbs. Clear one with ClearLimbTarget", functionName, chainBones, (int)MAX_LIMBS);
			}

			// The fingers, palm and their cross product of the end bone of the chain, as the columns of a rotation in the end bone's space. See SetLimbEndOrientation in rococo.dolls.ik.h
			[[nodiscard]] Matrix4x4 ComputeEndFrame(const BoneChain2& chain) const
			{
				BoneIndex end = chain.end;
				Vec3 origin = core.BindOrigin(end);

				// The fingers point to the mean of the descendants, else along the middle bone
				Vec3 sum{ 0, 0, 0 };
				int32 count = 0;
				for (int32 i = end.value + 1; i < core.BoneCount(); i++)
				{
					if (core.IsDescendant(BoneIndex(i), end))
					{
						sum += core.BindOrigin(BoneIndex(i));
						count++;
					}
				}

				Vec3 fingers;
				if (count == 0 || !TryNormalize(sum * (1.0f / (float)count) - origin, OUT fingers, TINY))
				{
					if (!TryNormalize(origin - core.BindOrigin(chain.mid), OUT fingers, TINY))
					{
						fingers = core.ModelForward();
					}
				}

				// The palm faces the way the finger chains bend: each chain goes from the end down the main child of each bone. Chains that bend another way from the rest, such as a thumb, are left out
				std::vector<Vec3> axes;
				for (int32 childIndex = 0; childIndex < core.ChildCount(end); childIndex++)
				{
					BoneIndex child = core.Child(end, childIndex);
					// The chain starts at the child, as the step from the end to a finger root is the splay of the finger, not its bend
					BoneIndex chainBones[16];
					int32 n = 0;
					for (BoneIndex b = child; b && n < 16; b = core.MainChild(b))
					{
						chainBones[n++] = b;
					}

					Vec3 axis;
					if (core.TryGetBindBendAxis(chainBones, n, OUT axis))
					{
						axes.push_back(axis);
					}
				}

				Vec3 meanAxis{ 0, 0, 0 };
				for (auto& a : axes) meanAxis += a;

				Vec3 unitMean;
				Vec3 palm;
				bool hasPalm = false;
				if (TryNormalize(meanAxis, OUT unitMean, TINY))
				{
					Vec3 agreed{ 0, 0, 0 };
					for (auto& a : axes)
					{
						if (Dot(a, unitMean) > 0.5f) agreed += a; // within 60 degrees
					}

					Vec3 bendAxis;
					hasPalm = (TryNormalize(agreed, OUT bendAxis, TINY) || TryNormalize(meanAxis, OUT bendAxis, TINY)) && TryNormalize(Cross(bendAxis, fingers), OUT palm, TINY);
				}

				Matrix4x4 frame;
				if (!(hasPalm && TryMakeFrame(fingers, palm, OUT frame)) && !TryMakeFrame(fingers, core.ModelForward(), OUT frame) && !TryMakeFrame(fingers, MODEL_UP * -1.0f, OUT frame))
				{
					frame = Matrix4x4::Identity();
				}

				return TransposeMatrix(GetRotationPart(core.BindWorld(end))) * frame;
			}

			void SetLimbEndOrientation(cstr chainBones, cr_vec3 worldFingers, cr_vec3 worldPalm, float weight)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetLimbEndOrientation", chainBones);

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

			void SetLimbEndOffset(cstr chainBones, cr_vec3 localOffset)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetLimbEndOffset", chainBones);
				if (!IsFinite(localOffset) || Length(localOffset) > 1.0f)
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
				BoneIndex anchor = core.FindBone(anchorBone ? anchorBone : "");
				if (!anchor)
				{
					Throw(0, "%s: the skeleton has no anchor bone '%s'", functionName, anchorBone ? anchorBone : "");
				}

				if (anchor == chain.root || anchor == chain.mid || anchor == chain.end || core.IsDescendant(anchor, chain.root))
				{
					Throw(0, "%s: the anchor bone '%s' moves with the limb '%s', so the limb cannot reach for it", functionName, anchorBone, chainBones);
				}

				return anchor;
			}

			void SetLimbTargetOnBone(cstr chainBones, cstr anchorBone, cr_vec3 anchorPoint, cr_vec3 worldPole, float weight)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetLimbTargetOnBone", chainBones);
				BoneIndex anchor = ParseAnchor("IDollRig.SetLimbTargetOnBone", chainBones, chain, anchorBone);

				if (!IsFinite(anchorPoint) || !IsFinite(worldPole) || !isfinite(weight))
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

			void SetLimbEndOrientationOnBone(cstr chainBones, cstr anchorBone, cr_vec3 anchorFingers, cr_vec3 anchorPalm, float weight)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetLimbEndOrientationOnBone", chainBones);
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

			void SetLimbTargetBending(cstr chainBones, cr_vec3 worldTarget, float weight)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetLimbTargetBending", chainBones);

				if (!IsFinite(worldTarget) || !isfinite(weight))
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

			void SetHandContact(cstr chainBones, const HandContactTarget& target)
			{
				cstr fn = "IDollRig.SetHandContact";
				BoneChain2 chain = core.ParseChain2(fn, chainBones);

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

				if (!IsFinite(target.worldPoint) || !IsFinite(target.worldNormal) || !IsFinite(target.worldUp) || !isfinite(target.weight))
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
				if (!TryNormalize(target.worldNormal, OUT normal, TINY))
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

			void ClearHandContact(cstr chainBones)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.ClearHandContact", chainBones);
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

			bool HasHandContact(cstr chainBones) const
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.HasHandContact", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain && limb.HasContact())
					{
						return true;
					}
				}
				return false;
			}

			HandContactStatus GetHandContactStatus(cstr chainBones) const
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.GetHandContactStatus", chainBones);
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
						status.effectorWorld = limb.isContactSolved ? TransformPosition(core.LastModel(), limb.contactEffector) : Vec3{ 0, 0, 0 };
						break;
					}
				}
				return status;
			}

			LimbMeasure MeasureLimb(const ISkeletonPose& pose, cr_m4x4 model, cstr chainBones) const
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.MeasureLimb", chainBones);
				if (pose.BoneCount() != core.BoneCount())
				{
					Throw(0, "IDollRig.MeasureLimb: the pose has %d bones, but the rig was made for %d", pose.BoneCount(), core.BoneCount());
				}

				LimbMeasure m;
				m.rootWorld = TransformPosition(model, core.PoseWorld(pose, chain.root.value).GetPosition());
				Vec3 root = core.BindWorld(chain.root).GetPosition();
				Vec3 mid = core.BindWorld(chain.mid).GetPosition();
				Vec3 end = core.BindWorld(chain.end).GetPosition();
				m.length = Length(mid - root) + Length(end - mid) + Length(RememberedEndOffset(chain));
				return m;
			}

			Vec3 GetLimbEndOffset(cstr chainBones) const
			{
				return RememberedEndOffset(core.ParseChain2("IDollRig.GetLimbEndOffset", chainBones));
			}

			// Where the palm point goes for a contact with a unit normal: off the surface by palmOffset, along the normal, or for a ledge along the up, as the palm lies on its top
			[[nodiscard]] static Vec3 ContactPalmPoint(const HandContactTarget& c)
			{
				if (c.kind == EHandContactKind::LedgeGrab)
				{
					Vec3 up = c.worldUp - c.worldNormal * Dot(c.worldUp, c.worldNormal);
					Vec3 unitUp;
					if (TryNormalize(up, OUT unitUp, TINY))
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
				if (!TryNormalize(up, OUT unitUp, TINY))
				{
					unitUp = GetAnyPerpendicular(n);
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
					Vec3 goal = TransformPosition(inverseModel, ContactPalmPoint(c));
					limb.contactGoal = goal;

					// The goal itself, so the reach follow-through turns towards the contact, not towards where the arm can get to now. ClampContactGoals cuts it back after the follow-through
					limb.worldTarget = TransformPosition(model, goal);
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
					Vec3 root = core.Position(limb.chain.root);
					Vec3 mid = core.Position(limb.chain.mid);
					float length = Length(mid - root) + Length(core.Position(limb.chain.end) - mid) + Length(limb.endOffset);
					float maxReach = length * limb.contact.maxReachFraction;
					Vec3 fromRoot = goal - root;
					float distance = Length(fromRoot);
					limb.isContactClamped = distance > maxReach && distance > 1.0e-6f;
					Vec3 reached = limb.isContactClamped ? root + fromRoot * (maxReach / distance) : goal;
					limb.worldTarget = TransformPosition(model, reached);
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

					core.EditReport([&](RigReport& report) { report.contactsActive++; });
					core.EditReport([&](RigReport& report) { report.contactWeight = limb.weight > report.contactWeight ? limb.weight : report.contactWeight; });
					limb.contactEffector = EndEffector(limb, GetRotationPart(core.World(limb.chain.end)));
					float gap = Length(limb.contactEffector - limb.contactGoal);
					limb.contactGap = gap;
					limb.isContactSolved = true;
					core.EditReport([&](RigReport& report) { report.contactGap = gap > report.contactGap ? gap : report.contactGap; });
					if (gap < 1.0e-3f && limb.weight >= 0.999f && limb.goalWeight > 0)
					{
						core.EditReport([&](RigReport& report) { report.contactsReached++; });
					}
				}
			}

			// A pole for a limb that bends as posed: in front of its middle joint, on the side it bends to now, or, straight, the side it bent to at the bind pose, turned with its root bone, or else forward
			[[nodiscard]] Vec3 BendingPole(const BoneChain2& chain) const
			{
				Vec3 a = core.Position(chain.root), b = core.Position(chain.mid), c = core.Position(chain.end);
				Vec3 along;
				if (TryNormalize(c - a, OUT along, TINY))
				{
					Vec3 bend;
					Vec3 perpendicular = (b - a) - along * Dot(b - a, along);
					if (Length(perpendicular) > 0.01f && TryNormalize(perpendicular, OUT bend, TINY))
					{
						return b + bend * 0.5f;
					}

					Vec3 ba = core.BindWorld(chain.root).GetPosition(), bb = core.BindWorld(chain.mid).GetPosition(), bc = core.BindWorld(chain.end).GetPosition();
					Vec3 bindAlong;
					if (TryNormalize(bc - ba, OUT bindAlong, TINY))
					{
						Vec3 bindPerpendicular = (bb - ba) - bindAlong * Dot(bb - ba, bindAlong);
						if (Length(bindPerpendicular) > 0.005f)
						{
							// From the bind pose into the root bone's space, and out by where the root is now
							Vec3 local = TransformDirection(TransposeMatrix(GetRotationPart(core.BindWorld(chain.root))), bindPerpendicular);
							Vec3 now = TransformDirection(core.World(chain.root), local);
							Vec3 sideNow = now - along * Dot(now, along);
							if (TryNormalize(sideNow, OUT bend, TINY))
							{
								return b + bend * 0.5f;
							}
						}
					}
				}
				return b + core.ModelForward() * 0.5f;
			}

			Matrix4x4 LimbEndFrame(cstr chainBones) const
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.LimbEndFrame", chainBones);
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
						limb.worldTarget = TransformPosition(model, TransformPosition(core.World(limb.targetAnchor), limb.anchorTarget));
					}

					if (limb.endAnchor)
					{
						const Matrix4x4& a = core.World(limb.endAnchor);
						limb.worldFingers = TransformDirection(model, TransformDirection(a, limb.anchorFingers));
						limb.worldPalm = TransformDirection(model, TransformDirection(a, limb.anchorPalm));
					}
				}
			}

			void SetHandSettings(const HandSettings& settings)
			{
				handSettings = settings;
			}

			const HandSettings& GetHandSettings() const
			{
				return handSettings;
			}

			void ClearLimbTarget(cstr chainBones)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.ClearLimbTarget", chainBones);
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

			void SnapLimbToTarget(cstr chainBones)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SnapLimbToTarget", chainBones);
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

			float LimbWeight(cstr chainBones) const
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.LimbWeight", chainBones);
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain)
					{
						return limb.weight;
					}
				}
				return 0;
			}

			// The target of the limb with the chain, if it has a target with a weight
			[[nodiscard]] RigLimbTarget FindTargetedLimb(BoneChain2 chain) const override
			{
				for (auto& limb : limbs)
				{
					if (limb.isInUse && limb.chain == chain && limb.weight > 0)
					{
						RigLimbTarget target;
						target.isFound = true;
						target.endOffset = limb.endOffset;
						target.worldTarget = limb.worldTarget;
						target.weight = limb.weight;
						return target;
					}
				}
				return RigLimbTarget{};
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
				return core.Position(limb.chain.end) + TransformDirection(endRotation, limb.endOffset);
			}

			// The share of the way to its goal a limb goes for an eased weight: the weight, or its smoothstep for a hand contact
			[[nodiscard]] static float BlendOf(const Limb& limb, float weight)
			{
				return limb.HasContact() ? SmoothStep01(weight) : weight;
			}

			// Puts the end effector of the limb (the end bone's origin plus its offset) on the target, then turns the end to its orientation, if it has one.
			// With no offset this is a single two bone solve. With an offset the wrist target is the target less the offset turned by the rotation the end will have, which the solve changes, so:
			// without an end orientation the end rides the forearm, and up to eight passes converge on it, stopping within a tenth of a millimetre; with one, the wrist is placed again for the solved orientation, which is then put back, so the point lands on the target and the hand keeps its turn
			void SolveLimbPosition(Limb& limb, cr_m4x4 inverseModel)
			{
				BoneIndex end = limb.chain.end;
				Vec3 target = TransformPosition(inverseModel, limb.worldTarget);
				Vec3 pole = limb.isBending ? BendingPole(limb.chain) : TransformPosition(inverseModel, limb.worldPole);
				bool hasOffset = Length(limb.endOffset) > 1.0e-6f;

				// The weight blends the effector from where the animation put it to the target. A hand contact blends on a smoothstep of it, so the hand sets off and arrives gently
				Vec3 blendedTarget = Lerp(EndEffector(limb, GetRotationPart(core.World(end))), target, BlendOf(limb, limb.weight));

				bool inReach = true;
				int32 passes = (hasOffset && limb.endWeight <= 0) ? 8 : 1;
				for (int32 i = 0; i < passes; i++)
				{
					Matrix4x4 rotation = GetRotationPart(core.World(end));
					inReach = core.SolveChain(limb.chain, blendedTarget - TransformDirection(rotation, limb.endOffset), pole);
					if (Length(EndEffector(limb, GetRotationPart(core.World(end))) - blendedTarget) < 1.0e-4f)
					{
						break; // within a tenth of a millimetre
					}
				}

				if (limb.endWeight > 0)
				{
					SolveEndOrientation(limb, inverseModel);

					if (hasOffset)
					{
						Matrix4x4 solved = GetRotationPart(core.World(end));
						inReach = core.SolveChain(limb.chain, blendedTarget - TransformDirection(solved, limb.endOffset), pole);
						core.RotateBone(end, solved * TransposeMatrix(GetRotationPart(core.World(end))));
					}
				}

				core.EditReport([&](RigReport& report) { report.limbsSolved++; });
				if (!inReach)
				core.EditReport([&](RigReport& report) { report.limbsOutOfReach++; });
			}

			// Turns the end of the limb to its target orientation, after its position is solved. The roll about the middle bone goes to the middle bone, and the rest is clamped to the wrist cone
			// The fingers and palm, in model space, of a hand that pokes at its contact: the fingers carry on from the elbow to the point, and the palm is the one the hand has now, as the forearm and the pose carried it, turned about the fingers to be square to them.
			// So the hand turns the least it can to point at the contact, however the arm comes to it, with no twist of the forearm that the pose did not already have
			void PokeDirections(const Limb& limb, OUT Vec3& fingers, OUT Vec3& palm) const
			{
				Matrix4x4 carried = GetRotationPart(core.World(limb.chain.end));
				Vec3 nowFingers = TransformDirection(carried, Vec3{ limb.endFrameLocal.row0.x, limb.endFrameLocal.row1.x, limb.endFrameLocal.row2.x });
				Vec3 nowPalm = TransformDirection(carried, Vec3{ limb.endFrameLocal.row0.y, limb.endFrameLocal.row1.y, limb.endFrameLocal.row2.y });
				fingers = nowFingers;
				palm = nowPalm;

				Vec3 along;
				if (!TryNormalize(limb.contactGoal - core.Position(limb.chain.mid), OUT along, TINY))
				{
					return;
				}

				Vec3 square = nowPalm - along * Dot(nowPalm, along);
				Vec3 unitSquare;
				if (!TryNormalize(square, OUT unitSquare, TINY))
				{
					unitSquare = GetAnyPerpendicular(along); // the palm faces along the way the fingers have to point: there is no roll to keep
				}

				fingers = along;
				palm = unitSquare;
			}

			void SolveEndOrientation(Limb& limb, cr_m4x4 inverseModel)
			{
				Vec3 goalFingers = TransformDirection(inverseModel, limb.worldFingers);
				Vec3 goalPalm = TransformDirection(inverseModel, limb.worldPalm);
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
				if (TryNormalize(core.Position(end) - core.Position(mid), OUT axis, TINY))
				{
					Matrix4x4 neutral = GetRotationPart(core.World(mid)) * limb.bindRelation;
					float twist = TwistAbout(desired * TransposeMatrix(neutral), axis);
					float maxTwist = Radians(Degrees{ fabsf(hs.maxForearmTwist) });
					// TwistAbout is the short way, in [-pi, pi]. When the wanted roll passes a half turn its sign flips, and clamping each side to maxForearmTwist
					// then turns the forearm from one limit to the other, about 180 degrees. Take the equivalent turn nearer the roll applied last solve.
					if (limb.hasForearmTwist && fabsf(twist) > maxTwist)
					{
						constexpr float FULL_TURN = 6.2831853f; // Radians
						float alternate = twist > 0.0f ? twist - FULL_TURN : twist + FULL_TURN;
						if (fabsf(alternate - limb.lastForearmTwist) < fabsf(twist - limb.lastForearmTwist))
						{
							twist = alternate;
						}
					}
					if (fabsf(twist) > maxTwist + 1.0e-4f)
					{
						isClamped = true;
					}
					twist = ClampRange(twist, -maxTwist, maxTwist) * w;
					limb.lastForearmTwist = twist;
					limb.hasForearmTwist = true;
					if (fabsf(twist) > 1.0e-6f)
					{
						core.RotateBone(mid, RotationAboutAxis(axis, twist));
					}
				}

				// What is left is clamped to the wrist cone about the neutral wrist
				Matrix4x4 neutral = GetRotationPart(core.World(mid)) * limb.bindRelation;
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
				float turn = RotationAngle(goal * TransposeMatrix(GetRotationPart(core.World(end))), OUT turnAxis);
				if (turn * w > 1.0e-6f)
				{
					core.RotateBone(end, RotationAboutAxis(turnAxis, turn * w));
				}

				core.EditReport([&](RigReport& report) { report.endsOriented++; });
				if (isClamped)
				core.EditReport([&](RigReport& report) { report.endsClamped++; });
			}
		};
	}

	IRigLimbsComponent* CreateRigLimbsComponent(IRigCore& core)
	{
		return new RigLimbsComponent(core);
	}
}
