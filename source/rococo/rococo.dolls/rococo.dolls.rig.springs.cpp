#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The secondary motion of the doll rig: the springs of the spine, the head and the limbs (IDollSprings). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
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

		struct RigSpringsComponent final : IRigSpringsComponent
		{
			IRigCore& core;

			SpringSettings springSettings;
			AngularSpring spineSpring;
			AngularSpring headSpring;
			LimbSpring limbSprings[MAX_LIMBS];

			const IRigSpineQuery* torso = nullptr;
			const IRigLookAtQuery* lookAt = nullptr;
			explicit RigSpringsComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigSpineQuery& torsoQuery, const IRigLookAtQuery& look) override
			{
				torso = &torsoQuery;
				lookAt = &look;
			}

			bool IsActive() const override
			{
				if (spineSpring.IsMoving() || headSpring.IsMoving()) return true;
				for (auto& ls : limbSprings)
				{
					if (ls.isInUse) return true;
				}
				return false;
			}

			static void CheckRate(cstr functionName, cstr name, float value, float limit)
			{
				if (!isfinite(value) || fabsf(value) > limit)
				{
					Throw(0, "%s: %s was %g. It has to be finite and within %g", functionName, name, value, limit);
				}
			}

			void ApplySpineImpulse(Degrees pitchRate, Degrees rollRate, Degrees yawRate)
			{
				cstr fn = "IDollRig.ApplySpineImpulse";
				CheckRate(fn, "pitchRate", pitchRate.degrees, 10000.0f);
				CheckRate(fn, "rollRate", rollRate.degrees, 10000.0f);
				CheckRate(fn, "yawRate", yawRate.degrees, 10000.0f);
				if (torso->LeanSpineCount() == 0)
				{
					Throw(0, "%s: the rig has no lean spine for the spring to turn. Give it one with SetLeanSpine (IDollHouse.SetWalkSpine)", fn);
				}
				spineSpring.v[0] += Radians(pitchRate);
				spineSpring.v[1] += Radians(rollRate);
				spineSpring.v[2] += Radians(yawRate);
			}

			void ApplyHeadImpulse(Degrees pitchRate, Degrees yawRate)
			{
				cstr fn = "IDollRig.ApplyHeadImpulse";
				CheckRate(fn, "pitchRate", pitchRate.degrees, 10000.0f);
				CheckRate(fn, "yawRate", yawRate.degrees, 10000.0f);
				if (lookAt->LookChainCount() == 0)
				{
					Throw(0, "%s: the rig has no look-at chain for the spring to turn. Give it one with SetLookAtBones", fn);
				}
				headSpring.v[0] += Radians(pitchRate);
				headSpring.v[2] += Radians(yawRate);
			}

			void ApplyLimbImpulse(cstr chainBones, cr_vec3 worldVelocity)
			{
				cstr fn = "IDollRig.ApplyLimbImpulse";
				CheckRate(fn, "velocity.x", worldVelocity.x, 100.0f);
				CheckRate(fn, "velocity.y", worldVelocity.y, 100.0f);
				CheckRate(fn, "velocity.z", worldVelocity.z, 100.0f);
				if (Length(worldVelocity) > 100.0f)
				{
					Throw(0, "%s: the velocity was faster than 100 m/s", fn);
				}

				BoneChain2 chain = core.ParseChain2(fn, chainBones);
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

			void SetSpringSettings(const SpringSettings& settings)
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

			const SpringSettings& GetSpringSettings() const
			{
				return springSettings;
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

			// The spine spring on the lean spine, after the lean, so the arms and head ride it
			void SolveSpineSpring()
			{
				if (!spineSpring.IsMoving())
				{
					return;
				}
				BoneIndex leanSpine[MAX_SPINE_BONES];
				for (int32 i = 0; i < torso->LeanSpineCount(); i++) leanSpine[i] = torso->LeanSpineBone(i);
				core.TurnBones(leanSpine, torso->LeanSpineCount(), spineSpring.x[0], spineSpring.x[1], spineSpring.x[2]);
				core.EditReport([&](RigReport& report) { report.springSpinePitch = Degrees(Radians{ spineSpring.x[0] }); });
				core.EditReport([&](RigReport& report) { report.springSpineRoll = Degrees(Radians{ spineSpring.x[1] }); });
				core.EditReport([&](RigReport& report) { report.springSpineYaw = Degrees(Radians{ spineSpring.x[2] }); });
			}

			// The head spring on the look-at chain, after the look-at
			void SolveHeadSpring()
			{
				if (!headSpring.IsMoving())
				{
					return;
				}
				std::vector<BoneIndex> lookChain((size_t)lookAt->LookChainCount());
				for (int32 i = 0; i < lookAt->LookChainCount(); i++) lookChain[(size_t)i] = lookAt->LookChainBone(i);
				core.TurnBones(lookChain.data(), (int32)lookChain.size(), headSpring.x[0], 0, headSpring.x[2]);
				core.EditReport([&](RigReport& report) { report.springHeadPitch = Degrees(Radians{ headSpring.x[0] }); });
				core.EditReport([&](RigReport& report) { report.springHeadYaw = Degrees(Radians{ headSpring.x[2] }); });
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

					Vec3 offset = TransformDirection(inverseModel, ls.x);
					float length = Length(offset);
					if (length < 1.0e-6f)
					{
						continue;
					}

					BoneIndex end = ls.chain.end;
					Matrix4x4 endRotation = GetRotationPart(core.World(end));
					bool inReach = core.SolveChain(ls.chain, core.Position(end) + offset, core.DefaultPole(ls.chain));
					UNUSED(inReach); // a spring pushing a straight limb further is only as far as it reaches
					core.RotateBone(end, endRotation * TransposeMatrix(GetRotationPart(core.World(end))));
					core.EditReport([&](RigReport& report) { report.springLimbOffset = length > report.springLimbOffset ? length : report.springLimbOffset; });
				}
			}
		};
	}

	IRigSpringsComponent* CreateRigSpringsComponent(IRigCore& core)
	{
		return new RigSpringsComponent(core);
	}
}
