#include "rococo.dolls.rig.internal.h"
#include <vector>
#include <math.h>
#include <string.h>

// The finger grips of the doll rig (IDollGrips). See rococo.dolls.rig.internal.h

namespace Rococo::Dolls::IK
{
	namespace
	{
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

		struct RigGripsComponent final : IRigGripsComponent
		{
			IRigCore& core;

			Grip grips[MAX_GRIPS];

			const IRigLimbQuery* limbRig = nullptr;
			explicit RigGripsComponent(IRigCore& coreRef) : core(coreRef)
			{
			}

			void Free() override
			{
				delete this;
			}

			void Connect(const IRigLimbQuery& limbs) override
			{
				limbRig = &limbs;
			}

			void EaseWeights(float dt) override
			{
				const HandSettings& handSettings = limbRig->Hand();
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
			}

			bool IsActive() const override
			{
				for (auto& g : grips)
				{
					if (g.isInUse && (g.goalWeight > 0 || g.weight > 0)) return true;
				}
				return false;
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

					bones.resize((size_t)core.ParseBoneList(functionName, segment));
					for (int32 i = 0; i < (int32)bones.size(); i++) bones[i] = core.ParsedBone(i);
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
						if (i > 0 && !core.IsDescendant(bones[i], bones[i - 1]))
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
					int32 parent = core.ParentIndex(f.joints[0]);
					if (parent >= 0) chain[n++] = BoneIndex(parent);
					for (int32 j = 0; j < f.jointCount; j++) chain[n++] = f.joints[j];
					BoneIndex tip = core.MainChild(f.joints[f.jointCount - 1]);
					if (tip) chain[n++] = tip;

					isBent[i] = core.TryGetBindBendAxis(chain, n, OUT axes[i]);
					if (isBent[i]) sum += axes[i];
				}

				Vec3 mean;
				if (!TryNormalize(sum, OUT mean, TINY))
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
						BoneIndex next = f.jointCount > 1 ? f.joints[1] : core.MainChild(f.joints[0]);
						bool isPerpendicular = next && TryNormalize(core.BindOrigin(next) - core.BindOrigin(f.joints[0]), OUT along, TINY) && TryNormalize(mean - along * Dot(mean, along), OUT axis, TINY);
						if (!isPerpendicular)
						{
							axis = mean;
						}
					}

					for (int32 j = 0; j < f.jointCount; j++)
					{
						Vec3 local = TransformDirection(TransposeMatrix(GetRotationPart(core.BindWorld(f.joints[j]))), axis);
						if (!TryNormalize(local, OUT f.axisLocal[j], TINY))
						{
							f.axisLocal[j] = Vec3{ 1, 0, 0 };
						}
					}
				}
			}

			void SetGrip(cstr fingerChains, float curl, float weight)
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

			float GripWeight(cstr fingerChains) const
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

			void ClearGrip(cstr fingerChains)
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
							float angle = Radians(Degrees{ limbRig->Hand().maxCurl[j] }) * g.curl * g.weight;
							if (angle != 0)
							{
								core.RotateBone(f.joints[j], RotationAboutAxis(TransformDirection(core.World(f.joints[j]), f.axisLocal[j]), angle));
							}
						}
						core.EditReport([&](RigReport& report) { report.fingersCurled++; });
					}
				}
			}
		};
	}

	IRigGripsComponent* CreateRigGripsComponent(IRigCore& core)
	{
		return new RigGripsComponent(core);
	}
}
