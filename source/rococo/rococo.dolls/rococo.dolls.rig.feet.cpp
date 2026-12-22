#include "rococo.dolls.rig.internal.h"
#include <math.h>
#include <string.h>

// The foot planting and the ball of the foot turns of the doll rig (IDollFeet). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
		// The turns of SetFootBallTurn also belong to the chain, and are applied to the ball of its end bone each solve until they are set to zero
		struct BallTurn
		{
			BoneChain2 chain;
			Vec3 worldAxis{ 1, 0, 0 };
			float radians = 0;
			bool isInUse = false;
		};

		struct RigFeetComponent final : IRigFeetComponent
		{
			IRigCore& core;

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

			BallTurn ballTurns[2 * MAX_LIMBS];

			const IRigReachQuery* reachRig = nullptr;
			const IRigSpineQuery* torso = nullptr;
			explicit RigFeetComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigReachQuery& reach, const IRigSpineQuery& torsoQuery) override
			{
				reachRig = &reach;
				torso = &torsoQuery;
			}

			BoneIndex Pelvis() const override
			{
				return pelvis;
			}

			BoneChain2 Leg(int32 index) const override
			{
				return legs[index];
			}

			void EaseWeight(float dt) override
			{
				footWeight = EaseTowards(footWeight, isFootEnabled ? 1.0f : 0.0f, footSettings.blendRate, dt);
			}

			bool IsActive() const override
			{
				return isFootEnabled || footWeight > 0;
			}

			bool HasBallTurns() const override
			{
				for (auto& t : ballTurns)
				{
					if (t.isInUse) return true;
				}
				return false;
			}

			void ClearHistory() override
			{
				hasFootHistory = false;
			}

			void SetFootBones(cstr leftLeg, cstr rightLeg, cstr pelvisBone)
			{
				BoneChain2 left = core.ParseChain2("IDollRig.SetFootBones", leftLeg);
				BoneChain2 right = core.ParseChain2("IDollRig.SetFootBones", rightLeg);
				BoneIndex hips = core.FindBone(pelvisBone);
				if (!hips)
				{
					Throw(0, "IDollRig.SetFootBones: the skeleton has no pelvis bone '%s'", pelvisBone);
				}

				if (!core.IsDescendant(left.root, hips) || !core.IsDescendant(right.root, hips))
				{
					Throw(0, "IDollRig.SetFootBones: the legs have to be descendants of the pelvis '%s'", pelvisBone);
				}

				for (int32 spineIndex = 0; spineIndex < reachRig->ReachSpineCount(); spineIndex++)
				{
					BoneIndex s = reachRig->ReachSpineBone(spineIndex);
					if (s == left.root || s == right.root || core.IsDescendant(left.root, s) || core.IsDescendant(right.root, s))
					{
						Throw(0, "IDollRig.SetFootBones: the reach spine bone '%s' carries the legs, so its follow-through would undo foot planting. Give SetReachSpine bones above the legs", core.BoneName(s));
					}
				}

				for (int32 spineIndex = 0; spineIndex < torso->LeanSpineCount(); spineIndex++)
				{
					BoneIndex s = torso->LeanSpineBone(spineIndex);
					if (s == left.root || s == right.root || core.IsDescendant(left.root, s) || core.IsDescendant(right.root, s))
					{
						Throw(0, "IDollRig.SetFootBones: the lean spine bone '%s' carries the legs, so leaning it would undo foot planting. Give SetLeanSpine bones above the legs", core.BoneName(s));
					}
				}

				legs[0] = left;
				legs[1] = right;
				pelvis = hips;
				hasFootHistory = false;
				MeasureSoles();
				core.UpdateGuessedForward();
			}

			// The sole points of each foot at the bind pose, on the model's z = 0 under the ankle and under the ball, put into the ankle bone's space so they ride the animated foot
			void MeasureSoles()
			{
				for (int k = 0; k < 2; k++)
				{
					BoneIndex ankle = legs[k].end;
					Matrix4x4 toAnkle = InvertMatrix(core.BindWorld(ankle));
					Vec3 a = core.BindOrigin(ankle);
					soleHeel[k] = TransformPosition(toAnkle, Vec3{ a.x, a.y, 0 });

					// The ball is the child of the ankle furthest from it across the floor, so helper bones about the ankle, such as twist or volume bones, are passed over
					float furthest = 0;
					Vec3 ball{ 0, 0, 0 };
					for (size_t i = (size_t)ankle.value + 1; i < (size_t)core.BoneCount(); i++)
					{
						if (core.ParentIndex(BoneIndex((int32)i)) == ankle.value)
						{
							Vec3 c = core.BindOrigin(BoneIndex((int32)i));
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
						soleBall[k] = TransformPosition(toAnkle, Vec3{ ball.x, ball.y, 0 });
					}
				}
			}

			void EnableFootIK(bool isEnabled)
			{
				if (isEnabled && !pelvis)
				{
					Throw(0, "IDollRig.EnableFootIK: the skeleton has no foot bones. Set them with SetFootBones");
				}
				isFootEnabled = isEnabled;
			}

			void SetFootSettings(const FootSettings& settings)
			{
				if (!isfinite(settings.maxPelvisLift) || settings.maxPelvisLift < 0 || settings.maxPelvisLift > 2.0f)
				{
					Throw(0, "IDollRig.SetFootSettings: maxPelvisLift was %g. It has to be from 0 to 2 metres", settings.maxPelvisLift);
				}
				footSettings = settings;
			}

			const FootSettings& GetFootSettings() const
			{
				return footSettings;
			}

			void SetFootBallTurn(cstr chainBones, cr_vec3 worldAxis, Degrees angle)
			{
				BoneChain2 chain = core.ParseChain2("IDollRig.SetFootBallTurn", chainBones);
				Vec3 unit;
				if (!IsFinite(worldAxis) || !TryNormalize(worldAxis, OUT unit, TINY))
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

			// The ball bones of the chains turn about their axes, after the limbs and the end orientations are solved, so they turn the foot as it was placed
			void SolveBallTurns(cr_m4x4 inverseModel)
			{
				for (const auto& t : ballTurns)
				{
					if (!t.isInUse)
					{
						continue;
					}

					BoneIndex ball = core.BallOf(t.chain.end);
					Vec3 axis;
					if (ball && TryNormalize(TransformDirection(inverseModel, t.worldAxis), OUT axis, TINY))
					{
						core.RotateBone(ball, RotationAboutAxis(axis, t.radians));
					}
				}
			}

			void SolveFeet(cr_m4x4 model, cr_m4x4 inverseModel, float dt, const IDollFloorQuery* floor)
			{
				core.EditReport([&](RigReport& report) { report.footWeight = footWeight; });
				if (!pelvis || !(footWeight > 0) || floor == nullptr)
				{
					hasFootHistory = false;
					return;
				}

				const FootSettings& fs = footSettings;
				Vec3 modelUp;
				if (!TryNormalize(TransformDirection(inverseModel, Vec3{ 0, 0, 1 }), OUT modelUp, TINY))
				{
					modelUp = MODEL_UP;
				}

				Vec3 ankles[2];
				float lift[2];
				Vec3 normals[2];
				bool hasFloor[2] = { false, false };

				for (int k = 0; k < 2; k++)
				{
					ankles[k] = core.Position(legs[k].end);
					Vec3 worldAnkle = TransformPosition(model, ankles[k]);

					// The sole plane of the animation is the model's z = 0, so a foot on it rests on the floor under it
					Vec3 soleModel{ ankles[k].x, ankles[k].y, 0 };
					Vec3 worldSole = TransformPosition(model, soleModel);

					UNUSED(worldAnkle);
					FloorHit sample;
					if (floor->TryGetFloor(worldSole, Metres{ fabsf(fs.maxStepUp) }, Metres{ fabsf(fs.maxStepDown) }, OUT sample) && isfinite(sample.height))
					{
						lift[k] = ClampRange(sample.height - worldSole.z, -fabsf(fs.maxStepDown), fabsf(fs.maxStepUp));
						hasFloor[k] = true;
						normals[k] = NormalizeOr(TransformDirection(inverseModel, sample.normal), modelUp, TINY);
					}
					else
					{
						lift[k] = 0;
						normals[k] = modelUp;
					}
				}

				float f = hasFootHistory ? GetEaseFraction(fs.rate, dt) : 1.0f;
				for (int k = 0; k < 2; k++)
				{
					smoothedLift[k] = Lerp(smoothedLift[k], lift[k], f);
					Vec3 blended = Lerp(smoothedNormal[k], normals[k], f);
					smoothedNormal[k] = NormalizeOr(blended, modelUp, TINY);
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

						const Matrix4x4& ankleWorld = core.World(legs[k].end);
						float lowest = TransformPosition(ankleWorld, soleHeel[k]).z;
						if (hasSoleBall[k])
						{
							float ballZ = TransformPosition(ankleWorld, soleBall[k]).z;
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
					footRotation[k] = GetRotationPart(core.World(legs[k].end));
				}

				core.TranslateBone(pelvis, modelUp * pelvisOffset);

				for (int k = 0; k < 2; k++)
				{
					const BoneChain2& leg = legs[k];
					Vec3 target = ankles[k] + modelUp * ((smoothedLift[k] + push[k]) * footWeight);

					// A floor further down than the pelvis can drop would pull the leg straight. The leg reaches no further than maxLegStretch of its length, or than the animation had it, if that is further, so the knee keeps a bend
					Vec3 hip = core.Position(leg.root);
					float legLength = Length(core.Position(leg.mid) - hip) + Length(core.Position(leg.end) - core.Position(leg.mid));
					float animatedReach = Length(core.Position(leg.end) - hip); // the pelvis move carried the ankle with it
					float maxReach = animatedReach > legLength * maxStretch ? animatedReach : legLength * maxStretch;
					Vec3 fromHip = target - hip;
					float reach = Length(fromHip);
					bool isStretched = reach > maxReach + 1.0e-4f;
					if (isStretched)
					{
						target = hip + fromHip * (maxReach / reach);
					}

					bool inReach = core.SolveChain(leg, target, core.DefaultPole(leg));
					core.EditReport([&](RigReport& report) { report.limbsSolved++; });
					if (!inReach || isStretched)
					core.EditReport([&](RigReport& report) { report.limbsOutOfReach++; });

					// Planted once the foot is on the floor under it: the floor was found, the leg reached it, and neither the weight nor the lift is still easing
					core.EditReport([&](RigReport& report) { report.footPlanted[k] = hasFloor[k] && inReach && !isStretched && footWeight >= 1.0f && fabsf(smoothedLift[k] - lift[k]) < 1.0e-3f; });

					// The foot keeps its animated orientation, then tilts to lie on the floor
					Matrix4x4 now = GetRotationPart(core.World(leg.end));
					core.RotateBone(leg.end, footRotation[k] * TransposeMatrix(now));

					Vec3 axis = Cross(modelUp, smoothedNormal[k]);
					float angle = atan2f(Length(axis), Dot(modelUp, smoothedNormal[k]));
					float maxTilt = Radians(Degrees{ fabsf(fs.maxFootTilt) });
					if (angle > maxTilt) angle = maxTilt;
					if (angle > 1.0e-4f)
					{
						core.RotateBone(leg.end, RotationAboutAxis(axis, angle * footWeight));
					}

					core.EditReport([&](RigReport& report) { report.footLift[k] = smoothedLift[k] * footWeight; });
					core.EditReport([&](RigReport& report) { report.footPush[k] = push[k]; });
				}

				core.EditReport([&](RigReport& report) { report.pelvisOffset = pelvisOffset; });
				core.EditReport([&](RigReport& report) { report.pelvisLift = pushLift; });
			}
		};
	}

	IRigFeetComponent* CreateRigFeetComponent(IRigCore& core)
	{
		return new RigFeetComponent(core);
	}
}
