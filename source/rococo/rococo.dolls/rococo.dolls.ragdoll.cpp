#include <rococo.dolls.ragdoll.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>

// The ragdoll of a doll: see rococo.dolls.ragdoll.h for the rules. Its physics is the particle physics of rococo.maths

using namespace Rococo;
using namespace Rococo::Dolls;
using namespace Rococo::Dolls::Ragdoll;

namespace Rococo::Dolls::Ragdoll
{
	namespace
	{
		using Maths::Physics::PhysicsParticle;
		using Maths::Physics::ParticleLink;
		using Maths::Physics::ParticleSeparation;

		enum class ERole : int32
		{
			Path = 0,    // A bone between a chain and the pelvis, which no setting names
			Pelvis,
			Spine,
			Head,
			Clavicle,
			LimbRoot,
			LimbMiddle,
			LimbEnd
		};

		enum class EFrameKind : int32
		{
			Inherit = 0, // Turns with its parent: a chain's end with no tip
			Transport,   // Turns with its parent, then by the least turn of its segment (to its one child or tip) about its joint's reference axis: a swing with no twist of its own
			Cluster      // Turns with the rigid cluster it is part of, by the best fit rotation of the cluster
		};

		enum class ELimitKind : int32
		{
			Cone = 0,
			Hinge
		};

		struct Node
		{
			int32 bone = -1;
			int32 parent = -1;      // The node of the nearest simulated ancestor, -1 for the pelvis
			ERole role = ERole::Path;
			bool isLeg = false;     // Of a leg, for the roles of the limbs
			int32 childCount = 0;
			int32 onlyChild = -1;   // The node of its one child, if it has exactly one
			int32 tip = -1;         // Its tip particle, for a chain's end, else -1
			Vec3 tipLocal{ 0, 0, 0 }; // The tip in the bone's own space
			int32 end = -1;         // The particle at the far end of its segment: its one child's, or its tip, else -1
			EFrameKind frame = EFrameKind::Inherit;
			int32 cluster = -1;     // The cluster whose rotation it takes, for EFrameKind::Cluster
			Matrix4x4 startRotation = Matrix4x4::Identity(); // The rotation and scale of the bone in the world when the ragdoll started, its translation zero
			Matrix4x4 delta = Matrix4x4::Identity();         // The turn of the bone since then, a rotation
			Vec3 referenceStart{ 0, 0, 1 };  // For EFrameKind::Transport: the axis its swing is measured from, in the world when the ragdoll started: its cone's axis, or for a knee or elbow the bone above it
			Matrix4x4 startSwingInverse = Matrix4x4::Identity(); // The inverse of the least turn from referenceStart to the direction of its segment when the ragdoll started
			Vec3 lastSwingAxis{ 1, 0, 0 };   // The axis of its last swing, so a swing near a half turn keeps turning the same way
		};

		struct Cluster
		{
			std::vector<int32> nodes;     // Their particles are the node indices
			std::vector<Vec3> rest;       // Offsets from the centroid when the ragdoll started
			std::vector<Vec3> offsets;    // Scratch: the offsets now, for the best fit rotation
			std::vector<float> weights;   // Masses
			Matrix4x4 rotation = Matrix4x4::Identity();
		};

		struct Limit
		{
			ELimitKind kind = ELimitKind::Cone;
			int32 frameNode = -1;   // The node whose turn carries the axis
			int32 parent = -1;      // Particle, for a hinge: the start of the parent segment
			int32 joint = -1;       // Particle
			int32 child = -1;       // Particle
			Vec3 startAxis{ 0, 0, 1 }; // The cone's axis, or the hinge's, in the world when the ragdoll started
			float minRadians = 0;   // For a hinge
			float maxRadians = 0;
		};

		[[nodiscard]] Matrix4x4 RotationPart(cr_m4x4 m)
		{
			Matrix4x4 r = m;
			r.row0.w = r.row1.w = r.row2.w = 0;
			r.row3 = Vec4{ 0, 0, 0, 1 };
			return r;
		}

		// The rotation made orthonormal again, as products of many small turns drift
		[[nodiscard]] Matrix4x4 Orthonormalized(cr_m4x4 r)
		{
			Matrix4x4 result = Matrix4x4::Identity();
			if (Maths::Kinematics::TryMakeFrame(Vec3{ r.row0.x, r.row1.x, r.row2.x }, Vec3{ r.row0.y, r.row1.y, r.row2.y }, OUT result)) return result;
			return r;
		}

		[[nodiscard]] Vec3 AnyPerpendicular(cr_vec3 v)
		{
			return NormalizeOr(Cross(v, fabsf(v.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
		}

		[[nodiscard]] float ToRadians(Degrees angle)
		{
			Radians r = angle;
			return r.radians;
		}

		[[nodiscard]] float AngleBetween(cr_vec3 a, cr_vec3 b)
		{
			Vec3 ua = NormalizeOr(a, Vec3{ 0, 0, 1 });
			Vec3 ub = NormalizeOr(b, Vec3{ 0, 0, 1 });
			return acosf(clamp(Dot(ua, ub), -1.0f, 1.0f));
		}

		class DollRagdoll final : public IDollRagdoll
		{
			RagdollSettings settings;
			int32 boneCount = 0;
			std::vector<Node> nodes;
			std::vector<Cluster> clusters;
			std::vector<PhysicsParticle> particles;
			std::vector<Vec3> startVelocities;
			std::vector<Vec3> positionsBefore; // Scratch: the positions at the start of each substep's constraint passes
			std::vector<ParticleLink> links;
			std::vector<ParticleSeparation> separations;
			std::vector<Limit> limits;
			std::vector<int32> particleCluster; // The cluster of each particle, -1 for none or more than one
			std::vector<int32> headGroup;       // The particles of the head chain, its tip and the top of the spine it hangs from, damped together by settings.headDamping
			Matrix4x4 modelToWorld = Matrix4x4::Identity();
			Vec3 modelForward{ 1, 0, 0 };
			bool isRunning = false;
			bool isAsleep = false;
			bool hasStartVelocities = false;
			float stillSeconds = 0;

		public:
			DollRagdoll(const Skinning::ISkeletonPose& pose, const RagdollBody& body, const RagdollSettings& _settings) : settings(_settings)
			{
				Build(pose, body);
			}

			void Free() override
			{
				delete this;
			}

			void Build(const Skinning::ISkeletonPose& pose, const RagdollBody& body)
			{
				boneCount = pose.BoneCount();
				modelForward = NormalizeOr(body.modelForward, Vec3{ 1, 0, 0 });
				int32 pelvis = body.pelvis.value;
				if (pelvis < 0 || pelvis >= boneCount) Throw(0, "CreateDollRagdoll: the pelvis, bone %d, is not a bone of the skeleton", pelvis);

				std::vector<int32> nodeOf((size_t)boneCount, -1);
				std::vector<ERole> roles((size_t)boneCount, ERole::Path);
				std::vector<bool> legs((size_t)boneCount, false);
				std::vector<bool> isSimulated((size_t)boneCount, false);
				isSimulated[pelvis] = true;
				roles[pelvis] = ERole::Pelvis;

				auto mark = [&](IK::BoneIndex index, ERole role, bool isLeg, cstr what)
				{
					int32 bone = index.value;
					if (bone < 0 || bone >= boneCount) Throw(0, "CreateDollRagdoll: the %s, bone %d, is not a bone of the skeleton", what, bone);
					for (int32 i = bone; i != pelvis; i = pose.Parent(i))
					{
						if (i < 0) Throw(0, "CreateDollRagdoll: the %s, bone %d, is not below the pelvis", what, bone);
						isSimulated[i] = true;
					}
					if (bone != pelvis)
					{
						roles[bone] = role;
						legs[bone] = isLeg;
					}
				};

				for (int32 i = 0; i < body.spineCount; i++) mark(body.spine[i], ERole::Spine, false, "spine");
				for (int32 i = 0; i < body.headCount; i++) mark(body.head[i], ERole::Head, false, "head chain");
				for (int32 i = 0; i < 2; i++)
				{
					if (body.clavicles[i]) mark(body.clavicles[i], ERole::Clavicle, false, "clavicle");
				}
				for (int32 limb = 0; limb < (int32)ERagdollLimb::Count; limb++)
				{
					bool isLeg = limb == (int32)ERagdollLimb::LeftLeg || limb == (int32)ERagdollLimb::RightLeg;
					mark(body.limbs[limb][0], ERole::LimbRoot, isLeg, "root of a limb");
					mark(body.limbs[limb][1], ERole::LimbMiddle, isLeg, "middle of a limb");
					mark(body.limbs[limb][2], ERole::LimbEnd, isLeg, "end of a limb");
				}

				// The nodes in the order of the bones, so a parent is always before its children
				nodes.clear();
				for (int32 bone = 0; bone < boneCount; bone++)
				{
					if (!isSimulated[bone]) continue;
					Node node;
					node.bone = bone;
					node.role = roles[bone];
					node.isLeg = legs[bone];
					if (bone != pelvis)
					{
						int32 ancestor = pose.Parent(bone);
						while (ancestor >= 0 && !isSimulated[ancestor]) ancestor = pose.Parent(ancestor);
						node.parent = ancestor >= 0 ? nodeOf[ancestor] : -1;
					}
					nodeOf[bone] = (int32)nodes.size();
					nodes.push_back(node);
				}

				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					int32 parent = nodes[i].parent;
					if (parent < 0) continue;
					nodes[parent].childCount++;
					nodes[parent].onlyChild = nodes[parent].childCount == 1 ? i : -1;
				}

				// One particle a node, at the same index, and a tip for each end of a chain
				int32 nodeCount = (int32)nodes.size();
				particles.assign((size_t)nodeCount, PhysicsParticle());
				for (int32 i = 0; i < nodeCount; i++)
				{
					particles[i].radius = settings.defaultRadius;
				}

				for (int32 v = 0; v < body.volumeCount; v++)
				{
					auto& volume = body.volumes[v];
					int32 from = volume.from.value >= 0 && volume.from.value < boneCount ? nodeOf[volume.from.value] : -1;
					int32 to = volume.to.value >= 0 && volume.to.value < boneCount ? nodeOf[volume.to.value] : -1;
					if (from >= 0) particles[from].radius = max(particles[from].radius, volume.radius);
					if (to >= 0) particles[to].radius = max(particles[to].radius, volume.radius);
				}

				for (int32 i = 0; i < nodeCount; i++)
				{
					auto& node = nodes[i];
					if (node.childCount > 0) continue;

					Matrix4x4 bindWorld = pose.GetBindWorld(node.bone);
					Matrix4x4 inverseBind = InvertMatrix(bindWorld);
					float tipRadius = settings.defaultRadius;
					bool hasTip = false;

					// A volume of the bone alone reaches to its tip, as a head's; the offsets are in the model space of the bind pose
					for (int32 v = 0; v < body.volumeCount && !hasTip; v++)
					{
						auto& volume = body.volumes[v];
						if (volume.from.value == node.bone && volume.to.value == node.bone)
						{
							node.tipLocal = TransformPosition(inverseBind, bindWorld.GetPosition() + volume.toOffset);
							tipRadius = volume.radius;
							hasTip = Length(node.tipLocal) > 0.01f;
						}
					}

					// Else its farthest child, as a hand's middle finger or a foot's ball
					if (!hasTip)
					{
						float farthest = 0.01f;
						for (int32 child = node.bone + 1; child < boneCount; child++)
						{
							if (pose.Parent(child) != node.bone) continue;
							float d = Length(pose.BindOrigin(child) - bindWorld.GetPosition());
							if (d > farthest)
							{
								farthest = d;
								node.tipLocal = TransformPosition(inverseBind, pose.BindOrigin(child));
								hasTip = true;
							}
						}
					}

					if (hasTip)
					{
						PhysicsParticle tip;
						tip.radius = tipRadius;
						node.tip = (int32)particles.size();
						particles.push_back(tip);
					}
				}

				for (auto& p : particles)
				{
					p.inverseMass = 1.0f / (0.4f + 60.0f * p.radius * p.radius);
				}

				for (auto& node : nodes)
				{
					node.end = node.onlyChild >= 0 ? node.onlyChild : node.tip;
				}

				// The head and neck with the top of the spine they hang from, damped as one so the head goes with her chest
				headGroup.clear();
				for (int32 i = 0; i < nodeCount; i++)
				{
					auto& node = nodes[i];
					if (node.role != ERole::Head) continue;
					headGroup.push_back(i);
					if (node.tip >= 0) headGroup.push_back(node.tip);
					if (node.parent >= 0 && nodes[node.parent].role != ERole::Head) headGroup.push_back(node.parent);
				}

				// The rigid clusters, where the body branches: the bone, its parent, its children, and the bones out to the roots of the limbs that hang from it
				clusters.clear();
				std::vector<int32> clusterOfOwner((size_t)nodeCount, -1);
				for (int32 i = 0; i < nodeCount; i++)
				{
					if (nodes[i].childCount < 2) continue;
					Cluster c;
					c.nodes.push_back(i);
					if (nodes[i].parent >= 0) c.nodes.push_back(nodes[i].parent);
					for (int32 j = 0; j < nodeCount; j++)
					{
						if (nodes[j].parent == i) c.nodes.push_back(j);
					}
					clusterOfOwner[i] = (int32)clusters.size();
					clusters.push_back(c);
				}

				auto addToCluster = [](Cluster& c, int32 node)
				{
					for (int32 n : c.nodes) if (n == node) return;
					c.nodes.push_back(node);
				};

				for (int32 limb = 0; limb < (int32)ERagdollLimb::Count; limb++)
				{
					int32 root = nodeOf[body.limbs[limb][0].value];
					std::vector<int32> between;
					int32 a = nodes[root].parent;
					while (a >= 0 && clusterOfOwner[a] < 0)
					{
						between.push_back(a);
						a = nodes[a].parent;
					}
					if (a < 0) continue;
					auto& c = clusters[clusterOfOwner[a]];
					for (int32 n : between) addToCluster(c, n);
					addToCluster(c, root);
				}

				particleCluster.assign(particles.size(), -1);
				for (int32 k = 0; k < (int32)clusters.size(); k++)
				{
					for (int32 n : clusters[k].nodes)
					{
						particleCluster[n] = particleCluster[n] == -1 ? k : -2;
					}
				}

				auto inCluster = [this](int32 k, int32 particle)
				{
					if (particle < 0 || particle >= (int32)nodes.size()) return false;
					for (int32 n : clusters[k].nodes) if (n == particle) return true;
					return false;
				};

				// How each bone turns
				for (int32 i = 0; i < nodeCount; i++)
				{
					auto& node = nodes[i];
					if (clusterOfOwner[i] >= 0)
					{
						node.frame = EFrameKind::Cluster;
						node.cluster = clusterOfOwner[i];
						continue;
					}

					for (int32 k = 0; k < (int32)clusters.size() && node.end >= 0; k++)
					{
						if (inCluster(k, i) && inCluster(k, node.end))
						{
							node.frame = EFrameKind::Cluster;
							node.cluster = k;
							break;
						}
					}

					if (node.frame != EFrameKind::Cluster)
					{
						node.frame = node.end >= 0 ? EFrameKind::Transport : EFrameKind::Inherit;
					}
				}

				// The weights of the clusters, the masses of their particles
				for (auto& c : clusters)
				{
					c.weights.clear();
					for (int32 n : c.nodes) c.weights.push_back(1.0f / particles[n].inverseMass);
					c.rest.assign(c.nodes.size(), Vec3{ 0, 0, 0 });
					c.offsets.assign(c.nodes.size(), Vec3{ 0, 0, 0 });
				}

				startVelocities.assign(particles.size(), Vec3{ 0, 0, 0 });
			}

			// The bind pose position of the far end of the node's segment, in model space
			Vec3 BindEnd(const Skinning::ISkeletonPose& pose, const Node& node) const
			{
				if (node.onlyChild >= 0) return pose.BindOrigin(nodes[node.onlyChild].bone);
				return TransformPosition(pose.GetBindWorld(node.bone), node.tipLocal);
			}

			Degrees ConeOf(const Node& node) const
			{
				switch (node.role)
				{
				case ERole::LimbRoot: return node.isLeg ? settings.hipCone : settings.shoulderCone;
				case ERole::LimbEnd: return node.isLeg ? settings.ankleCone : settings.wristCone;
				case ERole::Head: return settings.neckCone;
				default: return settings.spineCone;
				}
			}

			void Start(const Skinning::ISkeletonPose& pose, const RagdollStart& start) override
			{
				if (pose.BoneCount() != boneCount) Throw(0, "IDollRagdoll::Start: the pose has %d bones, the ragdoll's skeleton %d", pose.BoneCount(), boneCount);

				modelToWorld = start.modelToWorld;
				int32 nodeCount = (int32)nodes.size();

				// Every particle where its bone is now
				for (int32 i = 0; i < nodeCount; i++)
				{
					auto& node = nodes[i];
					Matrix4x4 world = modelToWorld * pose.GetBoneWorld(node.bone);
					particles[i].position = particles[i].previous = world.GetPosition();
					node.startRotation = RotationPart(world);
					node.delta = Matrix4x4::Identity();
					if (node.tip >= 0)
					{
						auto& tip = particles[node.tip];
						tip.position = tip.previous = TransformPosition(world, node.tipLocal);
					}
				}

				// Each segment's swing is measured from its own direction until BuildLimits gives it the axis of its joint
				for (int32 i = 0; i < nodeCount; i++)
				{
					auto& node = nodes[i];
					node.referenceStart = node.end >= 0 ? NormalizeOr(particles[node.end].position - particles[i].position, Vec3{ 0, 0, 1 }) : Vec3{ 0, 0, 1 };
				}

				// Links: each bone and its tip their lengths as she is now, and each cluster rigid
				links.clear();
				auto link = [this](int32 a, int32 b)
				{
					for (auto& l : links)
					{
						if ((l.a == a && l.b == b) || (l.a == b && l.b == a)) return;
					}
					ParticleLink l;
					l.a = a;
					l.b = b;
					l.length = Length(particles[b].position - particles[a].position);
					links.push_back(l);
				};

				for (int32 i = 0; i < nodeCount; i++)
				{
					if (nodes[i].parent >= 0) link(nodes[i].parent, i);
					if (nodes[i].tip >= 0) link(i, nodes[i].tip);
				}

				for (auto& c : clusters)
				{
					for (size_t a = 0; a < c.nodes.size(); a++)
					{
						for (size_t b = a + 1; b < c.nodes.size(); b++)
						{
							link(c.nodes[a], c.nodes[b]);
						}
					}
				}

				for (auto& c : clusters)
				{
					Vec3 centre = Centroid(c);
					for (size_t k = 0; k < c.nodes.size(); k++) c.rest[k] = particles[c.nodes[k]].position - centre;
					c.rotation = Matrix4x4::Identity();
				}

				BuildLimits(pose);
				BuildSeparations();
				BuildStartVelocities(start);
				BuildSwingFrames();

				hasStartVelocities = true;
				isRunning = true;
				isAsleep = false;
				stillSeconds = 0;
			}

			Vec3 Centroid(const Cluster& c) const
			{
				Vec3 sum{ 0, 0, 0 };
				float total = 0;
				for (size_t k = 0; k < c.nodes.size(); k++)
				{
					sum = sum + particles[c.nodes[k]].position * c.weights[k];
					total += c.weights[k];
				}
				return total > 0 ? sum * (1.0f / total) : Vec3{ 0, 0, 0 };
			}

			void BuildLimits(const Skinning::ISkeletonPose& pose)
			{
				limits.clear();
				Vec3 forward = NormalizeOr(TransformDirection(modelToWorld, modelForward), Vec3{ 1, 0, 0 });

				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					auto& node = nodes[i];
					if (node.parent < 0 || node.end < 0) continue;
					auto& parent = nodes[node.parent];
					Vec3 at = particles[i].position;
					Vec3 direction = particles[node.end].position - at;

					if (node.frame == EFrameKind::Cluster)
					{
						// The bone by which a cluster hangs from a parent outside it: its directions to the rest of the cluster stay within the spine's cone of where they were, so the cluster bends and twists only so far
						bool isParentInCluster = false;
						for (int32 n : clusters[node.cluster].nodes) if (n == node.parent) isParentInCluster = true;
						if (isParentInCluster) continue;
						for (int32 n : clusters[node.cluster].nodes)
						{
							if (n == i) continue;
							Limit cone;
							cone.kind = ELimitKind::Cone;
							cone.frameNode = node.parent;
							cone.joint = i;
							cone.child = n;
							cone.startAxis = NormalizeOr(particles[n].position - at, Vec3{ 0, 0, 1 });
							cone.maxRadians = ToRadians(settings.spineCone);
							limits.push_back(cone);
						}
						continue;
					}

					if (node.frame != EFrameKind::Transport) continue;

					if (node.role == ERole::LimbMiddle)
					{
						// A knee or an elbow: a hinge about the axis it bends on as she dies, carried by the turn of the bone above it. A straight one bends a knee back and an elbow forward
						Vec3 upper = at - particles[node.parent].position;
						Vec3 axis{ 0, 0, 1 };
						if (AngleBetween(upper, direction) > ToRadians(Degrees{ 6.0f }))
						{
							axis = NormalizeOr(Cross(upper, direction), AnyPerpendicular(upper));
						}
						else
						{
							Vec3 bendTowards = node.isLeg ? -forward : forward;
							axis = NormalizeOr(Cross(upper, bendTowards), AnyPerpendicular(upper));
						}

						Vec3 flat = NormalizeOr(upper - axis * Dot(upper, axis), Vec3{ 1, 0, 0 });
						Vec3 bend = Cross(axis, flat);
						float angle = atan2f(Dot(direction, bend), Dot(direction, flat));
						float most = ToRadians(node.isLeg ? settings.kneeBend : settings.elbowBend);

						Limit hinge;
						hinge.kind = ELimitKind::Hinge;
						hinge.frameNode = node.parent;
						hinge.parent = node.parent;
						hinge.joint = i;
						hinge.child = node.end;
						hinge.startAxis = axis;
						hinge.minRadians = min(ToRadians(Degrees{ -2.0f }), angle - 0.02f);
						hinge.maxRadians = max(most, angle + 0.02f);
						limits.push_back(hinge);
						node.referenceStart = NormalizeOr(upper, node.referenceStart);
						continue;
					}

					// A cone about the direction the bone has from its parent in the bind pose, wide enough to hold the pose she dies in
					Matrix4x4 parentBind = pose.GetBindWorld(parent.bone);
					Vec3 bindDirection = BindEnd(pose, node) - pose.BindOrigin(node.bone);
					Vec3 local = TransformDirection(InvertMatrix(RotationPart(parentBind)), bindDirection);
					Vec3 axis = NormalizeOr(TransformDirection(parent.startRotation, local), NormalizeOr(direction, Vec3{ 0, 0, 1 }));

					Limit cone;
					cone.kind = ELimitKind::Cone;
					cone.frameNode = node.parent;
					cone.joint = i;
					cone.child = node.end;
					cone.startAxis = axis;
					cone.maxRadians = max(ToRadians(ConeOf(node)), AngleBetween(axis, direction) + 0.05f);
					limits.push_back(cone);
					node.referenceStart = axis;
				}
			}

			// The swing of each segment from its reference axis as she starts, which UpdateFrames takes off again, so every frame starts as the pose she died in
			void BuildSwingFrames()
			{
				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					auto& node = nodes[i];
					node.startSwingInverse = Matrix4x4::Identity();
					node.lastSwingAxis = AnyPerpendicular(node.referenceStart);
					if (node.frame != EFrameKind::Transport || node.end < 0) continue;
					Vec3 direction = particles[node.end].position - particles[i].position;
					Matrix4x4 swing = Maths::Kinematics::RotationBetween(node.referenceStart, direction, node.lastSwingAxis);
					node.startSwingInverse = TransposeMatrix(RotationPart(swing));
					Vec3 axis = Cross(node.referenceStart, direction);
					node.lastSwingAxis = NormalizeOr(axis, node.lastSwingAxis);
				}
			}

			// Particles of parts that are not neighbours keep apart, by their radii, or by most of the distance they had when she died if that was less
			void BuildSeparations()
			{
				separations.clear();
				int32 count = (int32)particles.size();
				std::vector<std::vector<int32>> neighbours((size_t)count);
				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					if (nodes[i].parent >= 0)
					{
						neighbours[i].push_back(nodes[i].parent);
						neighbours[nodes[i].parent].push_back(i);
					}
					if (nodes[i].tip >= 0)
					{
						neighbours[i].push_back(nodes[i].tip);
						neighbours[nodes[i].tip].push_back(i);
					}
				}

				std::vector<int32> hops((size_t)count, -1);
				std::vector<int32> queue;
				queue.reserve((size_t)count);
				for (int32 a = 0; a < count; a++)
				{
					hops.assign((size_t)count, -1);
					queue.clear();
					hops[a] = 0;
					queue.push_back(a);
					for (size_t q = 0; q < queue.size(); q++)
					{
						int32 at = queue[q];
						if (hops[at] >= 3) continue;
						for (int32 n : neighbours[at])
						{
							if (hops[n] < 0)
							{
								hops[n] = hops[at] + 1;
								queue.push_back(n);
							}
						}
					}

					for (int32 b = a + 1; b < count; b++)
					{
						if (hops[b] >= 0 && hops[b] <= 2) continue;
						if (particleCluster[a] >= 0 && particleCluster[a] == particleCluster[b]) continue;
						float startDistance = Length(particles[b].position - particles[a].position);
						float minDistance = min(particles[a].radius + particles[b].radius, 0.85f * startDistance);
						if (minDistance < 0.01f) continue;
						ParticleSeparation s;
						s.a = a;
						s.b = b;
						s.minDistance = minDistance;
						separations.push_back(s);
					}
				}
			}

			void BuildStartVelocities(const RagdollStart& start)
			{
				Vec3 forward = NormalizeOr(TransformDirection(modelToWorld, modelForward), Vec3{ 1, 0, 0 });
				float pelvisZ = particles[0].position.z;
				float top = pelvisZ;
				for (auto& p : particles) top = max(top, p.position.z);
				float height = max(0.1f, top - pelvisZ);

				for (size_t i = 0; i < particles.size(); i++)
				{
					Vec3 v = start.velocity;
					// The upper body is pushed more the higher it is above the pelvis, so it topples rather than shifts
					float above = clamp((particles[i].position.z - pelvisZ) / height, 0.0f, 1.0f);
					v = v + start.upperBodyPush * above;
					startVelocities[i] = v;
				}

				// The knees buckle forward of the line from hip to ankle
				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					auto& node = nodes[i];
					if (node.role != ERole::LimbMiddle || !node.isLeg || node.parent < 0 || node.end < 0) continue;
					Vec3 middle = (particles[node.parent].position + particles[node.end].position) * 0.5f;
					Vec3 out = particles[i].position - middle;
					out.z = 0;
					startVelocities[i] = startVelocities[i] + NormalizeOr(out, forward) * start.kneeBuckleSpeed;
				}
			}

			void Stop() override
			{
				isRunning = false;
				isAsleep = false;
			}

			bool IsRunning() const override
			{
				return isRunning;
			}

			void ApplyLimits()
			{
				int32 count = (int32)particles.size();
				for (auto& limit : limits)
				{
					Vec3 axis = NormalizeOr(TransformDirection(nodes[limit.frameNode].delta, limit.startAxis), limit.startAxis);
					if (limit.kind == ELimitKind::Hinge)
					{
						Maths::Physics::SolveParticleHingeLimit(particles.data(), count, limit.parent, limit.joint, limit.child, axis, limit.minRadians, limit.maxRadians);
					}
					else
					{
						Maths::Physics::SolveParticleConeLimit(particles.data(), count, limit.joint, limit.child, axis, limit.maxRadians);
					}
				}
			}

			// The velocity part of the limits: a joint at the edge of its cone or hinge loses the velocity that would take it further
			void ApplyLimitVelocities(float dt)
			{
				int32 count = (int32)particles.size();
				float tolerance = ToRadians(settings.limitTolerance);
				for (auto& limit : limits)
				{
					Vec3 axis = NormalizeOr(TransformDirection(nodes[limit.frameNode].delta, limit.startAxis), limit.startAxis);
					if (limit.kind == ELimitKind::Hinge)
					{
						Maths::Physics::SolveParticleHingeLimitVelocity(particles.data(), count, limit.parent, limit.joint, limit.child, axis, limit.minRadians, limit.maxRadians, tolerance, dt);
					}
					else
					{
						Maths::Physics::SolveParticleConeLimitVelocity(particles.data(), count, limit.joint, limit.child, axis, limit.maxRadians, tolerance, dt);
					}
				}
			}

			void UpdateFrames()
			{
				for (auto& c : clusters)
				{
					Vec3 centre = Centroid(c);
					for (size_t k = 0; k < c.nodes.size(); k++) c.offsets[k] = particles[c.nodes[k]].position - centre;
					c.rotation = Maths::Physics::GetBestFitRotation(c.rest.data(), c.offsets.data(), c.weights.data(), (int32)c.nodes.size(), c.rotation, 3);
				}

				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					auto& node = nodes[i];
					switch (node.frame)
					{
					case EFrameKind::Cluster:
						node.delta = clusters[node.cluster].rotation;
						break;
					case EFrameKind::Transport:
						{
							// Hierarchical: the bone first turns with its parent, which carries its reference axis, then swings from that axis to its segment as it is now. Its twist about its
							// own length is so its parent's, whatever way she lies, and the twist between parent and child stays as it was when she died: no candy wrapper at a knee or waist
							Vec3 direction{ 0, 0, 1 };
							if (TryNormalize(particles[node.end].position - particles[i].position, OUT direction, 1.0e-5f))
							{
								Matrix4x4 parentDelta = node.parent >= 0 ? nodes[node.parent].delta : Matrix4x4::Identity();
								Vec3 reference = NormalizeOr(TransformDirection(parentDelta, node.referenceStart), node.referenceStart);
								Matrix4x4 swing = Maths::Kinematics::RotationBetween(reference, direction, node.lastSwingAxis);
								Vec3 swingAxis = Cross(reference, direction);
								if (LengthSq(swingAxis) > 1.0e-6f) node.lastSwingAxis = Normalize(swingAxis);
								node.delta = Orthonormalized(swing * parentDelta * node.startSwingInverse);
							}
						}
						break;
					default:
						node.delta = node.parent >= 0 ? nodes[node.parent].delta : Matrix4x4::Identity();
						break;
					}
				}
			}

			// Each cluster held to its shape as she died, turned and moved as a rigid body, keeping its momentum. Its links alone hold only its edges, and the points of a cluster are
			// nearly in a plane, the pelvis between the hips and the chest between the shoulders, so it would fold through that plane: the best fit rotation of the cluster, and with it
			// the frames of the bones on it and the axes of the limits they carry, would swing far from the bones, and the limits would fling her limbs about, spinning her as she fell
			void SolveClusterShapes()
			{
				int32 count = (int32)particles.size();
				for (auto& c : clusters)
				{
					Maths::Physics::SolveParticleRigidShape(particles.data(), count, c.nodes.data(), c.rest.data(), c.weights.data(), (int32)c.nodes.size(), c.rotation, c.offsets.data(), 2);
				}
			}

			// Each cluster's particles made to move as a rigid body, keeping its momentum
			void SolveClusterVelocities(float dt)
			{
				int32 count = (int32)particles.size();
				for (auto& c : clusters)
				{
					Maths::Physics::SolveParticleRigidVelocities(particles.data(), count, c.nodes.data(), (int32)c.nodes.size(), dt);
				}
			}

			void Advance(float dt) override
			{
				if (!isRunning || isAsleep) return;
				dt = min(dt, settings.maxFrameSeconds);
				if (!(dt > 0)) return;

				int32 substeps = clamp(settings.substeps, 1, 32);
				int32 passes = clamp(settings.passes, 1, 16);
				int32 velocityPasses = clamp(settings.velocityPasses, 1, 16);
				float h = dt / (float)substeps;
				int32 count = (int32)particles.size();
				auto* p = particles.data();

				if (hasStartVelocities)
				{
					for (int32 i = 0; i < count; i++) Maths::Physics::SetParticleVelocity(p[i], startVelocities[i], h);
					hasStartVelocities = false;
				}

				Maths::Physics::ParticleFloor floor;
				floor.height = settings.floorHeight;
				floor.friction = settings.friction;
				floor.restingSpeed = settings.restingSpeed;
				Vec3 gravity{ 0, 0, -settings.gravity };

				positionsBefore.resize(particles.size());

				float fastest = 0;
				for (int32 s = 0; s < substeps; s++)
				{
					Maths::Physics::IntegrateParticles(p, count, gravity, h);

					// Position only: the constraints put the particles where they may be, without changing their velocities, then the velocity solve takes away only the velocity
					// that would break a constraint in force. Projected positions alone give velocity to whatever they move, and joint limits fighting the clusters pumped energy into her
					for (int32 i = 0; i < count; i++) positionsBefore[i] = p[i].position;
					for (int32 pass = 0; pass < passes; pass++)
					{
						Maths::Physics::SolveParticleLinks(p, count, links.data(), (int32)links.size());
						SolveClusterShapes();
						ApplyLimits();
						Maths::Physics::SolveParticleSeparations(p, count, separations.data(), (int32)separations.size());
						Maths::Physics::SolveParticleFloor(p, count, settings.floorHeight);
					}
					Maths::Physics::CarryParticleCorrections(p, count, positionsBefore.data());

					for (int32 pass = 0; pass < velocityPasses; pass++)
					{
						Maths::Physics::SolveParticleLinkVelocities(p, count, links.data(), (int32)links.size(), h);
						SolveClusterVelocities(h);
						ApplyLimitVelocities(h);
						Maths::Physics::SolveParticleSeparationVelocities(p, count, separations.data(), (int32)separations.size(), settings.contactTolerance, h);
						Maths::Physics::SolveParticleFloorVelocities(p, count, floor, settings.contactTolerance, h);
					}
					Maths::Physics::StopRestingParticles(p, count, floor, settings.contactTolerance, h);

					Maths::Physics::DampParticleMotion(p, count, settings.linearDamping, settings.relativeDamping, h);
					Maths::Physics::DampParticleGroupMotion(p, count, headGroup.data(), (int32)headGroup.size(), settings.headDamping, h);
					Maths::Physics::ClampParticleSpeeds(p, count, settings.maxSpeed, h);
					UpdateFrames();
					fastest = max(fastest, Maths::Physics::GetMaxParticleSpeed(p, count, h));
				}

				stillSeconds = fastest < settings.sleepSpeed ? stillSeconds + dt : 0.0f;
				if (stillSeconds >= settings.sleepSeconds) isAsleep = true;
			}

			void Apply(Skinning::ISkeletonPose& pose) const override
			{
				if (!isRunning || pose.BoneCount() != boneCount) return;
				Matrix4x4 worldToModel = InvertMatrix(modelToWorld);
				for (int32 i = 0; i < (int32)nodes.size(); i++)
				{
					auto& node = nodes[i];
					Matrix4x4 world = node.delta * node.startRotation;
					world.SetPosition(particles[i].position);
					Matrix4x4 model = worldToModel * world;

					int32 parentBone = pose.Parent(node.bone);
					Matrix4x4 parentWorld = parentBone >= 0 ? pose.GetBoneWorld(parentBone) : Matrix4x4::Identity();
					Matrix4x4 posed = parentWorld * pose.GetBoneLocal(node.bone);
					if (!(fabsf(Determinant(posed)) > 1.0e-12f)) continue;
					pose.SetIKCorrection(node.bone, InvertMatrix(posed) * model);
				}
			}

			bool IsAsleep() const override
			{
				return isAsleep;
			}

			Vec3 PelvisInWorld() const override
			{
				return isRunning && !particles.empty() ? particles[0].position : Vec3{ 0, 0, 0 };
			}

			int32 BoneCount() const override
			{
				return (int32)nodes.size();
			}

			int32 ParticleCount() const override
			{
				return (int32)particles.size();
			}
		};
	}

	IDollRagdoll* CreateDollRagdoll(const Skinning::ISkeletonPose& pose, const RagdollBody& body, const RagdollSettings& settings)
	{
		return new DollRagdoll(pose, body, settings);
	}
}
