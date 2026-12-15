#include <rococo.dolls.h>
#include "rococo.dolls.cache.h"
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <rococo.allocators.h>
#include <rococo.hashtable.h>
#include <rococo.strings.h>
#include <rococo.functional.h>
#include <rococo.binaries.h>
#include <vector>
#include <rococo.io.h>

using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Dolls::Geometry;
using namespace Rococo::IO;

namespace Rococo::Dolls
{
	namespace Impl
	{
		enum { MAX_NAME_LENGTH = 255 };

		int AssertGetIndex(cr_sex s, cstr err)
		{
			if (!IsAtomic(s))
			{
				Throw(s, "Expecting atomic integer. %s", err);
			}

			cstr svalue = s.c_str();
			int i = atoi(svalue);
			if (i == 0)
			{
				if (!Eq(svalue, "0"))
				{
					Throw(s, "Expecting atomic integer. %s", err);
				}
			}

			return i;
		}

		void AssertAtomicLiteral(cr_sex s, cstr expected, cstr errMsg)
		{
			if (!IsAtomic(s) || !Eq(expected, s.c_str()))
			{
				Throw(s, "%s", errMsg);
			}
		}

		struct Section: ISection
		{
			int32 dollModelMaterialId = 0;
			std::vector<Triangle> triangles;

			int32 MaterialIndex() const override
			{
				return dollModelMaterialId;
			}

			ArrayInternal<Triangle> GetTriangleArray() const override
			{
				return { triangles.data(), triangles.size() };
			}
		};

		struct LOD: ILod
		{
			std::vector<Vertex> vertices;
			std::vector<Section> sections;

			ArrayInternal<Vertex> GetVertexArray() const override
			{
				return { vertices.data(), vertices.size() };
			}

			int32 GetSectionCount() const override
			{
				return (int32) sections.size();
			}

			const ISection& GetSection(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= sections.size())
				{
					Throw(0, "Bad sections index %d", index);
				}
				return sections[index];
			}
		};

		struct SubModel: ISubModel
		{
			HString name;
			stringmap<int32> boneNameToIndex;
			std::vector<Bone> bones;
			std::vector<LOD> lods;

			cstr Name() const override
			{
				return name;
			}

			int32 GetBoneIndex(cstr boneName) const override
			{
				auto i = boneNameToIndex.find(boneName);
				return i != boneNameToIndex.end() ? i->second : -1;
			}

			ArrayInternal<Bone> GetBoneArray() const override
			{
				return { bones.data(), bones.size() };
			}

			int32 GetLODCount() const override
			{
				return (int32) lods.size();
			}

			const ILod& Lod(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= lods.size())
				{
					Throw(0, "Bad Lod index %d", index);
				}
				return lods[i];
			}
		};

		struct DollModel: IDollModelSupervisor
		{
			IdDollModel id;
			cstr name = nullptr;

			IdDollModel Id() const override
			{
				return id;
			}

			cstr Name() const override
			{
				return name;
			}

			void Free() override
			{
				delete this;
			}

			int32 SubModelCount() const override
			{
				return (int32) subModels.size();
			}

			const ISubModel& GetSubModel(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= subModels.size())
				{
					Throw(0, "Bad SubModels index %d", index);
				}
				return subModels[i];
			}

			std::vector<SubModel> subModels;

			// The doll that the binary cache fills in. ReadBinary adds the Hair if the payload has it
			explicit DollModel(IdDollModel _id) : id(_id)
			{
				subModels.resize(2);
				subModels[0].name = "Body";
				subModels[1].name = "Face";
			}

			// The sub models of a doll are Body and Face, in that order, then optionally Hair. The Hair is the hair cards of a groom, such as a MetaHuman's, exported as a sub model with its own skeleton:
			// the chain of bones from the root to the head, with the same names and bind transforms as in the Face, and every vertex bound rigidly to the head. So it is skinned and animated as the Face is,
			// sharing the chain with the Body, and the doll house draws and textures it by its name, as for the other sub models.
			enum { SUB_MODELS_WITHOUT_HAIR = 2, SUB_MODELS_WITH_HAIR = 3 };

			DollModel(IdDollModel _id, cr_sex sRoot): id(_id)
			{
				if (sRoot.NumberOfElements() != 1)
				{
					Throw(sRoot, "Expecting a DollModel to have one and only one child in its root expression");
				}

				cr_sex s = sRoot[0];

				AssertCompound(s);
				if (s.NumberOfElements() != 6 && s.NumberOfElements() != 7)
				{
					Throw(s, "Expecting 6 or 7 elements (Sexy.Doll (Version ...)(Units ...) (Space ...)(Body ...) (Face...) [(Hair ...)])");
				}

				AssertAtomicLiteral(s[0], "Sexy.Doll", "Expecting 'Sexy.Doll'");

				cr_sex sVersion = s[1];
				cr_sex sUnits = s[2];

				if (sVersion.NumberOfElements() != 2)
				{
					Throw(sVersion, "Expecting 2 elements (Version 1.0.0.0)");
				}
				AssertAtomicLiteral(sVersion[0], "Version", "Expecting 'Version'");
				AssertAtomicLiteral(sVersion[1], "1.0.0.0", "Expecting '1.0.0.0'");

				if (sUnits.NumberOfElements() != 2)
				{
					Throw(sUnits, "Expecting 2 elements (Units metres)");
				}
				AssertAtomicLiteral(sUnits[0], "Units", "Expecting 'Units'");
				AssertAtomicLiteral(sUnits[1], "metres", "Expecting 'metres'");

				cr_sex sSpace = s[3];
				if (sSpace.NumberOfElements() != 2)
				{
					Throw(sSpace, "Expecting 2 elements (Space <type>)");
				}

				AssertAtomicLiteral(sSpace[0], "Space", "Expecting 'Space'");
				AssertAtomicLiteral(sSpace[1], "local", "Expecting 'local'");

				cr_sex sBody = s[4];
				cr_sex sFace = s[5];

				if (sBody.NumberOfElements() < 1)
				{
					Throw(sBody, "Expecting at least 1 elements for (Body ...)");
				}

				if (sFace.NumberOfElements() < 1)
				{
					Throw(sFace, "Expecting at least 1 elements for (Face ...)");
				}

				AssertAtomicLiteral(sBody[0], "Body", "Expecting 'Body'");
				AssertAtomicLiteral(sFace[0], "Face", "Expecting 'Face'");

				if (s.NumberOfElements() == SUB_MODELS_WITH_HAIR + 4)
				{
					cr_sex sHair = s[6];
					if (sHair.NumberOfElements() < 1)
					{
						Throw(sHair, "Expecting at least 1 elements for (Hair ...)");
					}

					AssertAtomicLiteral(sHair[0], "Hair", "Expecting 'Hair'. The only sub model allowed after the Face is the Hair");
				}

				subModels.resize(s.NumberOfElements() - 4);

				subModels[0].name = "Body";
				subModels[1].name = "Face";
				LoadModel(sBody, subModels[0]);
				LoadModel(sFace, subModels[1]);

				if (subModels.size() == SUB_MODELS_WITH_HAIR)
				{
					subModels[2].name = "Hair";
					LoadModel(s[6], subModels[2]);
				}
			}

			void LoadModel(cr_sex s, SubModel& model)
			{
				if (s.NumberOfElements() != 3)
				{
					Throw(0, "Expecting 3 elements: (%s (Bones ...)(LODs ...))", s[0].c_str());
				}

				cr_sex sBones = s[1];
				cr_sex sLODs = s[2];

				LoadBones(sBones, model);
				LoadLODs(sLODs, model);
			}

			enum { MAX_BONES = 1024 };

			void LoadBones(cr_sex s, SubModel& model)
			{
				if (s.NumberOfElements() < 3)
				{
					// Note, this guarantees at least one boune in the bone array, so the bone array is NEVER empty post construct
					Throw(s, "Expecting at least three elements in a bones array defintion");
				}

				AssertAtomicLiteral(s[0], "Bones", "Expecting 'Bones'");

				int boneCount = AssertGetIndex(s[1], "bone-count");

				if (boneCount > MAX_BONES)
				{
					Throw(s[1], "Expecting (Bones <bone-count> ...), bone-count=%d > %d", boneCount, MAX_BONES);
				}

				// We have (Bones <bone-count> (Bone ...)(Bone ...) etc)
				if (s.NumberOfElements() != boneCount + 2)
				{
					Throw(s, "Expecting %d elements in Bones. Found %d", boneCount + 2, s.NumberOfElements());
				}

				model.bones.resize(boneCount);

				for (int32 i = 0; i < boneCount; i++)
				{
					LoadBone(s[i + 2], model.bones[i], model, i);
				}
			}

			void LoadBone(cr_sex s, Bone& bone, SubModel& model, int index)
			{
				// (Bone <id> <name> child-of <parent-bone-id> (Transform (Scale ...)(Rtn ...)(Tran ...)))
				if (s.NumberOfElements() != 6)
				{
					Throw(s, "Expecting 6 elements: (Bone <id> <name> child-of <parent-bone-id> (Transform ...))");
				}

				AssertAtomicLiteral(s[0], "Bone", "Expecting 'Bone'");

				int boneId = AssertGetIndex(s[1], "bone-id");
				if (boneId >= (int32) model.bones.size())
				{
					Throw(s[1], "<bone-id> must be < %llu", model.bones.size());
				}

				if (boneId != (int32)index)
				{
					Throw(s[1], "Expecting bone-id to be the index of the bone in s-expression bone list");
				}

				if (!IsAtomic(s[2]))
				{
					Throw(s[2], "Expecting bone-name atomic string");
				}

				cstr boneName = s[2].c_str();
				auto i = model.boneNameToIndex.insert(boneName, index);
				if (!i.second)
				{
					Throw(s[2], "Duplicate bone name. Previous index = %d", i.first->second);
				}

				AssertAtomicLiteral(s[3], "child-of", "Expecting 'child-of'");

				int parentBoneId = AssertGetIndex(s[4], "bone-id");
			
				if (parentBoneId < -1)
				{
					Throw(s[4], "<parent-bone-id> must be >= -1");
				}

				if (parentBoneId >= boneId)
				{
					Throw(s[4], "<parent-bone-id>=%d must not be >= <boneId>=%d", parentBoneId, boneId);
				}

				if (parentBoneId >= (int32)model.bones.size())
				{
					Throw(s[4], "<parent-bone-id> must be < %llu", model.bones.size());
				}

				bone.boneId = boneId;
				bone.parentBoneId = parentBoneId;
				bone.boneName = i.first->first;

				LoadTransform(s[5], bone.transform);
			}

			void LoadTransform(cr_sex s, Transform& transform)
			{
				// (Transform (Scale ...)(Rotn ...)(Tran ...))
				if (s.NumberOfElements() != 4)
				{
					Throw(s, "Expecting 4 elements: (Transform (Scale ...)(Rotn ...)(Tran ...))");
				}

				AssertAtomicLiteral(s[0], "Transform", "Expecting 'Transform'");

				LoadVec3("Scale", s[1], transform.scale);
				LoadQuat("Rotn", s[2], transform.rotation);
				LoadVec3("Tran", s[3], transform.translation);
			}

			void LoadVec3(cstr prefix, cr_sex s, Vec3& v)
			{
				LoadVector<float>(&v.x, 3, prefix, s);
			}

			void LoadQuat(cstr prefix, cr_sex s, Quat& q)
			{
				LoadVector<float>(&q.v.x, 4, prefix, s);
			}

			void LoadColour(cstr prefix, cr_sex s, RGBAb& colour)
			{
				if (s.NumberOfElements() != 5)
				{
					Throw(s, "Expecting 5 elements in a colour definition");
				}

				if (!IsAtomic(s[0]) || !Eq(prefix, s[0].c_str()))
				{
					Throw(s[0], "Expecting %s", prefix);
				}

				auto& sR = s[1];
				auto& sG = s[2];
				auto& sB = s[3];
				auto& sA = s[4];

				int R = AssertGetIndex(sR, "Expecting red component");
				int G = AssertGetIndex(sG, "Expecting green component");
				int B = AssertGetIndex(sB, "Expecting blue component");
				int A = AssertGetIndex(sA, "Expecting alpha component");

				// Components are not ranged checked. Bad values = bad colours, but not a DoS attack or buffer overflow, so safe
				colour = RGBAb((uint8)R, (uint8)G, (uint8)B, (uint8)A);
			}

			template<class T> void LoadVector(T* vectorComponents, int numberOfComponents, cstr prefix, cr_sex s)
			{
				if (numberOfComponents + 1 != s.NumberOfElements())
				{
					Throw(s, "Expecting %d elements in a %s", numberOfComponents, prefix);
				}

				if (!IsAtomic(s[0]) || !Eq(prefix, s[0].c_str()))
				{
					Throw(s[0], "Expecting %s", prefix);
				}

				for (int i = 0; i < numberOfComponents; i++)
				{
					auto& c = s[i + 1];
					if (!IsAtomic(c))
					{
						Throw(c, "Expecting floating point number for %s component %d", prefix, i);
					}

					T value = (T) atof(c.c_str());
					if (isnan(value))
					{
						Throw(c, "NAN read for %s component %d", prefix, i);
					}

					if (!isfinite(value))
					{
						Throw(c, "infinity read for %s component %d", prefix, i);
					}

					vectorComponents[i] = value;
				}
			}

			void LoadLODs(cr_sex s, SubModel& model)
			{
				if (s.NumberOfElements() < 3)
				{
					// Since there is always at least one LOD, then the lods array can never be empty post construct
					Throw(s, "Expecting at least 3 elements (LODs <nLods> (LOD ...)(LOD ...))");
				}

				AssertAtomicLiteral(s[0], "LODs", "Expecting 'LODs'");

				int nLods = AssertGetIndex(s[1], "Expecting <nLods>");
				if (nLods != s.NumberOfElements() - 2)
				{
					Throw(s, "Expecting <nLods>=%d to match LOD count %d", nLods, s.NumberOfElements() - 2);
				}

				model.lods.resize(nLods);

				for (int i = 2; i < s.NumberOfElements(); i++)
				{
					cr_sex sLOD = s[i];
					LoadLOD(sLOD, model.lods[i - 2], model, i - 2);					
				}
			}

			void LoadLOD(cr_sex s, LOD& lod, const SubModel& model, int index)
			{
				if (s.NumberOfElements() != 4)
				{
					Throw(s, "Expecting 4 elements for a LOD (LOD <index> (Vertices ...)(Sections ...)");
				}

				// Expecting (LOD (Vertices ...)(Sections ...))
				AssertAtomicLiteral(s[0], "LOD", "Expecting 'LOD'");

				int lodIndex = AssertGetIndex(s[1], "Expecting <lod-index>");
				if (lodIndex != index)
				{
					Throw(s[1], "Expecting <lod-index>=%d to match LOD index %d", lodIndex, index);
				}

				LoadVertices(s[2], lod, model);
				LoadSections(s[3], lod);
			}

			void LoadVertices(cr_sex s, LOD& lod, const SubModel& model)
			{
				if (s.NumberOfElements() < 3)
				{
					Throw(s, "Expecting >= 3 elements for Vertices (Vertices <n-vertices> (Vertex...)(Vertex...) etc)");
				}

				AssertAtomicLiteral(s[0], "Vertices", "Expecting 'Vertices'");

				int nVertices = AssertGetIndex(s[1], "n-vertices");
				if (nVertices != s.NumberOfElements() - 2)
				{
					Throw(s, "Expecting n-Vertices to match vertex s-expression count");
				}	

				lod.vertices.resize(nVertices);

				for (int i = 2; i < s.NumberOfElements(); i++)
				{
					cr_sex sVertex = s[i];
					LoadVertex(sVertex, lod.vertices[i - 2], i - 2, model);
				}
			}

			void LoadVertex(cr_sex s, Vertex& vertex, int32 index, const SubModel& model)
			{
				if (s.NumberOfElements() != 9)
				{
					Throw(s, "Expecting (Vertex <vertex-id> (Pos ...)(Tan ...)(BiT ...)(Nor ...)(UVs ...)(Influences ...)");
				}

				AssertAtomicLiteral(s[0], "Vertex", "Expecting 'Vertex'");

				int lodId = AssertGetIndex(s[1], "vertex-id");
				if (index != lodId)
				{
					Throw(s, "Expecting vertex-id to match vertex s-expression index");
				}

				LoadVector<float>(&vertex.position.x, 3, "Pos", s[2]);
				LoadVector<float>(&vertex.tangent.x, 3, "Tan", s[3]);
				LoadVector<float>(&vertex.bitangent.x, 3, "BiT", s[4]);
				LoadVector<float>(&vertex.normal.x, 3, "Nor", s[5]);

				LoadColour("RGBA", s[6], OUT vertex.colour);

				LoadVector<float>(&vertex.uv.x, 2, "UV", s[7]);

				cr_sex sInfluences = s[8];
				LoadInfluences(sInfluences, vertex, model);
			}

			void LoadInfluences(cr_sex s, Vertex& vertex, const SubModel& model)
			{
				// (Influeces (Id1 VertexIndex1) ... )
				if (s.NumberOfElements() < 2)
				{
					Throw(s, "Expecting at least 2 elements in an (Influences ...) definition");
				}

				AssertAtomicLiteral(s[0], "Influences", "Expecting 'Influences'");

				int nInfluences = s.NumberOfElements() - 1;
				if (nInfluences > Vertex::MAX_INFLUENCES)
				{
					Throw(s[0], "Maximum %d influences supported. %d were supplied", Vertex::MAX_INFLUENCES, nInfluences);
				}

				int weightSum = 0;

				for (int32 i = 1; i < s.NumberOfElements(); i++)
				{
					cr_sex sInfluence = s[i];
					if (sInfluence.NumberOfElements() != 2)
					{
						Throw(sInfluence, "Expecting 2 elements per influence");
					}
					int boneId = AssertGetIndex(sInfluence[0], "boneId");
					if (boneId < 0 || boneId >= (int32)model.bones.size())
					{
						Throw(sInfluence[0], "Bad bone Id %d. Cap is %llu", boneId, model.bones.size() - 1);
					}

					int weight = AssertGetIndex(sInfluence[1], "weight");

					if (weight < 0 || weight > 100'000)
					{
						Throw(sInfluence[1], "Bad influence weight %d. Cap is 100,000", weight);
					}

					weightSum += weight;

					vertex.influences[i - 1] = { boneId, weight };
				}

				if (weightSum == 0)
				{
					Throw(s, "Sum of weights was zero");
				}
			}

			void LoadSections(cr_sex s, LOD& lod)
			{
				//  (Sections <n-sections>	(Section ...) ...)

				if (s.NumberOfElements() < 3)
				{
					Throw(s, "Expecting (Sections <n-sections> ...");
				}

				AssertAtomicLiteral(s[0], "Sections", "Expecting 'Sections'");

				int32 nSections = AssertGetIndex(s[1], "n-sections");
				if (nSections != s.NumberOfElements() - 2)
				{
					Throw(s[1], "Expecting n-sections %d to match %d", nSections, s.NumberOfElements() - 2);
				}

				lod.sections.resize(s.NumberOfElements() - 2);

				for (int i = 2; i < s.NumberOfElements(); ++i)
				{
					cr_sex sSection = s[i];
					LoadSection(sSection, lod, lod.sections[i - 2], i -2);
				}
			}

			void LoadSection(cr_sex s, const LOD& lod, Section& section, int32 index)
			{
				// (Section 0 material 0 (Triangles ...))
				if (s.NumberOfElements() != 5)
				{
					Throw(s, "Expecting (Section 0 material 0 (Triangles ...))");
				}

				AssertAtomicLiteral(s[0], "Section", "Expecting 'Section'");

				int id = AssertGetIndex(s[1], "section-id");
				if (index != id)
				{
					Throw(s[1], "Expecting section-id %d to match Section index %d", id, index);
				}
				AssertAtomicLiteral(s[2], "material", "Expecting 'material'");

				int materialId = AssertGetIndex(s[3], "material-id");
				if (materialId < 0)
				{
					Throw(s[3], "Material id must be >= 0");
				}

				section.dollModelMaterialId = materialId;

				cr_sex sTriangles = s[4];
				LoadTriangles(sTriangles, lod, section);
			}

			void LoadTriangles(cr_sex s, const LOD& lod, Section& section)
			{
				if (s.NumberOfElements() < 2)
				{
					Throw(s, "Expecting (Triangles <n-triangles> (a b c) ...)");
				}

				AssertAtomicLiteral(s[0], "Triangles", "Expecting 'Triangles'");

				int32 nTriangles = AssertGetIndex(s[1], "n-triangles");
				if (nTriangles != s.NumberOfElements() - 2)
				{
					Throw(s[1], "Expecting n-triangles=%d to match sexpr sequence length %d", nTriangles, s.NumberOfElements() - 2);
				}

				section.triangles.resize(nTriangles);

				for (int i = 2; i < s.NumberOfElements(); i++)
				{
					cr_sex sTriangle = s[i];
					if (sTriangle.NumberOfElements() != 3)
					{
						Throw(sTriangle, "Expecting (A B C)");
					}

					int32 A = AssertGetIndex(sTriangle[0], "A");
					int32 B = AssertGetIndex(sTriangle[1], "B");
					int32 C = AssertGetIndex(sTriangle[2], "C");

					if (A < 0 || A >= (int32)lod.vertices.size())
					{
						Throw(sTriangle[0], "A=%d did not match a vertex id", A);
					}

					if (B < 0 || B >= (int32)lod.vertices.size())
					{
						Throw(sTriangle[1], "B=%d did not match a vertex id", B);
					}

					if (C < 0 || C >= (int32)lod.vertices.size())
					{
						Throw(sTriangle[2], "C=%d did not match a vertex id", C);
					}

					if (A == B || B == C || A == C)
					{
						Throw(sTriangle, "Degenerate triangle");
					}

					section.triangles[i - 2] = { A, B, C };
				}
			}

			// ---- Binary cache. The payload is: u32 subModelCount (2, or 3 with the Hair), then for each of Body, Face and, if there are 3, Hair:
			//   u32 boneCount, then for each bone: i32 parentBoneId, name, 10 floats (rotation xyzw, scale xyz, translation xyz)
			//   u32 lodCount, then for each LOD:
			//     u32 vertexCount, then for each vertex: 14 floats (position, uv, tangent, bitangent, normal), 4 bytes of colour, u8 influenceCount, then that many (i32 boneId, i32 weight)
			//     u32 sectionCount, then for each section: i32 material, u32 triangleCount, then that many (i32 a, i32 b, i32 c)
			// The loader enforces, with the same limits as the s-expression loader: 1 to MAX_BONES bones with unique names and parents that precede them, at least one LOD with at least one vertex and one section,
			// 1 to 12 influences per vertex with bone ids that exist and weights from 0 to 100,000 that are not all zero, material ids >= 0, triangle indices that exist, and finite floats.

			enum
			{
				MIN_BONE_BYTES = 4 + 2 + 1 + 40,
				MIN_VERTEX_BYTES = 56 + 4 + 1 + 8,
				MIN_LOD_BYTES = 4 + MIN_VERTEX_BYTES + 4 + 8,
				MIN_SECTION_BYTES = 8,
				MIN_TRIANGLE_BYTES = 12
			};

			static void ReadTransformBinary(IBinaryCacheReader& r, Transform& t)
			{
				r.Floats(&t.rotation.v.x, 4);
				r.Floats(&t.scale.x, 3);
				r.Floats(&t.translation.x, 3);
			}

			static void ReadSubModelBinary(IBinaryCacheReader& r, SubModel& model)
			{
				uint32 nBones = r.Count(MIN_BONE_BYTES, "bone count");
				if (nBones < 1 || nBones > MAX_BONES)
				{
					Throw(0, "Binary cache: bone count %u not in 1 to %d", nBones, (int32)MAX_BONES);
				}

				model.bones.resize(nBones);

				for (uint32 i = 0; i < nBones; i++)
				{
					Bone& bone = model.bones[i];

					int32 parentBoneId = r.I32();
					if (parentBoneId < -1 || parentBoneId >= (int32)i)
					{
						Throw(0, "Binary cache: parent of bone %u was %d", i, parentBoneId);
					}

					auto j = model.boneNameToIndex.insert(r.Name(), (int32)i);
					if (!j.second)
					{
						Throw(0, "Binary cache: bone %u has the same name as bone %d", i, j.first->second);
					}

					bone.boneId = (int32)i;
					bone.parentBoneId = parentBoneId;
					bone.boneName = j.first->first;
					ReadTransformBinary(r, bone.transform);
				}

				uint32 nLods = r.Count(MIN_LOD_BYTES, "LOD count");
				if (nLods < 1)
				{
					Throw(0, "Binary cache: no LODs");
				}

				model.lods.resize(nLods);

				for (uint32 i = 0; i < nLods; i++)
				{
					ReadLodBinary(r, model.lods[i], nBones);
				}
			}

			static void ReadLodBinary(IBinaryCacheReader& r, LOD& lod, uint32 nBones)
			{
				uint32 nVertices = r.Count(MIN_VERTEX_BYTES, "vertex count");
				if (nVertices < 1)
				{
					Throw(0, "Binary cache: no vertices");
				}

				lod.vertices.resize(nVertices);

				for (uint32 i = 0; i < nVertices; i++)
				{
					Vertex& v = lod.vertices[i];

					// One bulk read for the 14 floats, so as to avoid a virtual call per attribute
					float attributes[14];
					r.Floats(attributes, 14);
					v.position = { attributes[0], attributes[1], attributes[2] };
					v.uv = { attributes[3], attributes[4] };
					v.tangent = { attributes[5], attributes[6], attributes[7] };
					v.bitangent = { attributes[8], attributes[9], attributes[10] };
					v.normal = { attributes[11], attributes[12], attributes[13] };

					uint8 rgbaAndInfluenceCount[5];
					r.Bytes(rgbaAndInfluenceCount, 5);
					v.colour.red = rgbaAndInfluenceCount[0];
					v.colour.green = rgbaAndInfluenceCount[1];
					v.colour.blue = rgbaAndInfluenceCount[2];
					v.colour.alpha = rgbaAndInfluenceCount[3];

					uint32 nInfluences = rgbaAndInfluenceCount[4];
					if (nInfluences < 1 || nInfluences > (uint32)Vertex::MAX_INFLUENCES)
					{
						Throw(0, "Binary cache: %u influences in vertex %u", nInfluences, i);
					}

					// 12 influences of 8 bytes at most, so the sum cannot overflow an int32 when each weight is capped at 100,000
					int32 weightSum = 0;
					int32 pairs[2 * Vertex::MAX_INFLUENCES]; // nInfluences is no more than MAX_INFLUENCES, by the check above
					r.I32s(pairs, 2 * nInfluences);

					for (uint32 k = 0; k < nInfluences; k++)
					{
						int32 boneId = pairs[2 * k];
						int32 weight = pairs[2 * k + 1];
						if (boneId < 0 || (uint32)boneId >= nBones)
						{
							Throw(0, "Binary cache: bone %d in vertex %u", boneId, i);
						}
						if (weight < 0 || weight > 100'000)
						{
							Throw(0, "Binary cache: weight %d in vertex %u", weight, i);
						}
						weightSum += weight;
						v.influences[k] = { boneId, weight };
					}

					if (weightSum == 0)
					{
						Throw(0, "Binary cache: weights of vertex %u sum to zero", i);
					}
				}

				uint32 nSections = r.Count(MIN_SECTION_BYTES, "section count");
				if (nSections < 1)
				{
					Throw(0, "Binary cache: no sections");
				}

				lod.sections.resize(nSections);

				for (uint32 i = 0; i < nSections; i++)
				{
					Section& section = lod.sections[i];
					section.dollModelMaterialId = r.I32();
					if (section.dollModelMaterialId < 0)
					{
						Throw(0, "Binary cache: material %d in section %u", section.dollModelMaterialId, i);
					}

					uint32 nTriangles = r.Count(MIN_TRIANGLE_BYTES, "triangle count");
					section.triangles.resize(nTriangles);

					// Triangles are read in chunks, to avoid a virtual call per triangle
					enum { TRIANGLES_PER_CHUNK = 256 };
					int32 chunk[3 * TRIANGLES_PER_CHUNK];

					for (uint32 k = 0; k < nTriangles; )
					{
						uint32 nInChunk = nTriangles - k < (uint32)TRIANGLES_PER_CHUNK ? nTriangles - k : (uint32)TRIANGLES_PER_CHUNK;
						r.I32s(chunk, 3 * (size_t)nInChunk);

						for (uint32 m = 0; m < nInChunk; m++, k++)
						{
							int32 a = chunk[3 * m];
							int32 b = chunk[3 * m + 1];
							int32 c = chunk[3 * m + 2];
							if ((uint32)a >= nVertices || (uint32)b >= nVertices || (uint32)c >= nVertices)
							{
								Throw(0, "Binary cache: triangle %u of section %u has a vertex index out of range", k, i);
							}
							section.triangles[k] = { a, b, c };
						}
					}
				}
			}

			void ReadBinary(IBinaryCacheReader& r)
			{
				// The count was already in the format, and a binary of a doll without the Hair is as it was, so the Hair did not change the format version
				uint32 nSubModels = r.U32();
				if (nSubModels != SUB_MODELS_WITHOUT_HAIR && nSubModels != SUB_MODELS_WITH_HAIR)
				{
					Throw(0, "Binary cache: expecting %d or %d sub-models, found %u", (int32)SUB_MODELS_WITHOUT_HAIR, (int32)SUB_MODELS_WITH_HAIR, nSubModels);
				}

				if (nSubModels == SUB_MODELS_WITH_HAIR)
				{
					subModels.resize(SUB_MODELS_WITH_HAIR);
					subModels[2].name = "Hair";
				}

				for (SubModel& model : subModels)
				{
					ReadSubModelBinary(r, model);
				}
			}

			static void WriteTransformBinary(IBinaryCacheWriter& w, const Transform& t)
			{
				w.Floats(&t.rotation.v.x, 4);
				w.Floats(&t.scale.x, 3);
				w.Floats(&t.translation.x, 3);
			}

			static void WriteSubModelBinary(IBinaryCacheWriter& w, const SubModel& model)
			{
				w.Count(model.bones.size());
				for (const Bone& bone : model.bones)
				{
					w.I32(bone.parentBoneId);
					w.Name(bone.boneName, MAX_NAME_LENGTH);
					WriteTransformBinary(w, bone.transform);
				}

				w.Count(model.lods.size());
				for (const LOD& lod : model.lods)
				{
					w.Count(lod.vertices.size());
					for (const Vertex& v : lod.vertices)
					{
						w.Floats(&v.position.x, 3);
						w.Floats(&v.uv.x, 2);
						w.Floats(&v.tangent.x, 3);
						w.Floats(&v.bitangent.x, 3);
						w.Floats(&v.normal.x, 3);
						w.U8(v.colour.red);
						w.U8(v.colour.green);
						w.U8(v.colour.blue);
						w.U8(v.colour.alpha);

						// The influences in use are those up to the last that is not {0,0}, which are all that the s-expression loader fills in
						uint32 nInfluences = 1;
						for (uint32 k = 0; k < (uint32)Vertex::MAX_INFLUENCES; k++)
						{
							if (v.influences[k].boneId != 0 || v.influences[k].weight != 0)
							{
								nInfluences = k + 1;
							}
						}

						w.U8((uint8)nInfluences);
						for (uint32 k = 0; k < nInfluences; k++)
						{
							w.I32(v.influences[k].boneId);
							w.I32(v.influences[k].weight);
						}
					}

					w.Count(lod.sections.size());
					for (const Section& section : lod.sections)
					{
						w.I32(section.dollModelMaterialId);
						w.Count(section.triangles.size());
						for (const Triangle& t : section.triangles)
						{
							w.I32(t.A);
							w.I32(t.B);
							w.I32(t.C);
						}
					}
				}
			}

			void WriteBinary(IBinaryCacheWriter& w) const
			{
				w.U32((uint32)subModels.size());
				for (const SubModel& model : subModels)
				{
					WriteSubModelBinary(w, model);
				}
			}
		};

		struct DollLoader : IDollLoaderSupervisor
		{
			AutoFree<IAllocatorSupervisor> allocator = Memory::CreateBlockAllocator(32'000, 0, "DollLoader");
			Auto<ISParser> s_parser;

			stringmap<IDollModel*> nameToDollModel;
			std::vector<IDollModelSupervisor*> dollModels;

			DollLoader()
			{
				s_parser = Rococo::Sex::CreateSexParser_2_0(*allocator);
			}

			virtual ~DollLoader()
			{
				for (auto* d : dollModels)
				{
					d->Free();
				}
			}

			void Free() override
			{
				delete this;
			}

			DollModel* CreateNewDoll(fstring s_expression, cstr sourceName, IdDollModel id)
			{
				Auto<ISourceCode> src = s_parser->ProxySourceBuffer(s_expression, s_expression.length, { 1,1 }, sourceName);
				Auto<ISParserTree> tree;
				
				try
				{
					tree = s_parser->CreateTree(*src);
					return new DollModel(id, tree->Root());
				}
				catch (ParseException& ex)
				{
					// We zap the tree when we return, so we cannot reference it, and we are not persisting huge s-expression model files.
					Throw(0, "Error %s. Line %d Pos %d to Line %d Pos %d\n%s", sourceName, ex.Start().y, ex.Start().x, ex.End().y, ex.End().x, ex.Message());
				}
			}

			IDollModel& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void(const IDollModel&)> onLoad) override
			{
				auto i = nameToDollModel.insert(sourceName, nullptr);
				if (i.second)
				{
					try
					{
						AutoFree<DollModel> doll = CreateNewDoll(s_expression, sourceName, IdDollModel((int32) (dollModels.size() + 1)));
						doll->name = i.first->first;
						i.first->second = doll;
						onLoad(*doll);
						dollModels.push_back(doll);				
						doll.Detach();
					}
					catch (...)
					{
						nameToDollModel.erase(i.first);
						throw;
					}
				}

				return *i.first->second;
			}

			AutoFree<IExpandingBuffer> ioBuffer;

			struct DollCodec : Cache::IAssetCodec
			{
				DollLoader& loader;
				cstr sourceName;
				IdDollModel id;
				AutoFree<DollModel> doll;

				DollCodec(DollLoader& _loader, cstr _sourceName, IdDollModel _id) : loader(_loader), sourceName(_sourceName), id(_id) {}

				void ParseText(fstring s_expression) override
				{
					doll = loader.CreateNewDoll(s_expression, sourceName, id);
				}

				void ReadBinary(IBinaryCacheReader& payload) override
				{
					doll = new DollModel(id);
					doll->ReadBinary(payload);
				}

				void WriteBinary(IBinaryCacheWriter& payload) override
				{
					doll->WriteBinary(payload);
				}

				void Discard() override
				{
					doll = nullptr;
				}
			};

			IDollModel& LoadFromPingPath(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, Rococo::Function<void(const IDollModel&)> onLoad, CacheOutcome* outcome) override
			{
				if (pingPath == nullptr || *pingPath == 0)
				{
					Throw(0, "%s: blank pingPath supplied", __FUNCTION__);
				}

				auto i = nameToDollModel.insert(pingPath, nullptr);
				if (!i.second)
				{
					if (outcome) *outcome = CacheOutcome::AlreadyLoaded;
					return *i.first->second;
				}

				try
				{
					if (!ioBuffer)
					{
						ioBuffer = CreateExpandingBuffer(64_kilobytes);
					}

					static const Cache::AssetKind kind = { Cache::DOLL_MAGIC, L".doll.s" };
					DollCodec codec(*this, i.first->first, IdDollModel((int32)(dollModels.size() + 1)));
					CacheOutcome result = Cache::AcquireAsset(pingPath, installation, maxSourceLength, kind, *ioBuffer, codec);

					codec.doll->name = i.first->first;
					i.first->second = codec.doll;
					onLoad(*codec.doll);
					dollModels.push_back(codec.doll);
					codec.doll.Detach();

					if (outcome) *outcome = result;
				}
				catch (...)
				{
					nameToDollModel.erase(i.first);
					throw;
				}

				return *i.first->second;
			}

			IDollModel* Find(IdDollModel id) override
			{
				if (id.value == 0)
				{
					return nullptr;
				}

				size_t index = ((size_t) id.value) - 1;
				if (index >= dollModels.size())
				{
					Throw(0, "Invalid IdDollModel: %d", id.value);
				}

				return dollModels[index];
			}


			IDollModel* Find(cstr sourceName) override
			{
				if (sourceName == nullptr || *sourceName == 0)
				{
					Throw(0, "%s: blank sourceName supplied", __FUNCTION__);
				}

				auto i = nameToDollModel.find(sourceName);
				return i == nameToDollModel.end() ? nullptr : i->second;
			}

			IDollModel& DeriveFilteredDoll(IdDollModel sourceId, cstr derivedName, const FilteredDollSpec& spec, Rococo::Function<void(const IDollModel&)> onLoad) override
			{
				if (derivedName == nullptr || *derivedName == 0)
				{
					Throw(0, "%s: blank derivedName supplied", __FUNCTION__);
				}

				// Find throws for an id out of range, and returns nullptr for id 0
				IDollModel* source = Find(sourceId);
				if (!source)
				{
					Throw(0, "%s(%s): invalid source doll id %d", __FUNCTION__, derivedName, sourceId.value);
				}

				auto i = nameToDollModel.insert(derivedName, nullptr);
				if (!i.second)
				{
					return *i.first->second;
				}

				try
				{
					AutoFree<IDollModelSupervisor> doll = CreateFilteredDoll(*source, IdDollModel((int32)(dollModels.size() + 1)), i.first->first, spec);
					i.first->second = doll;
					onLoad(*doll);
					dollModels.push_back(doll);
					doll.Detach();
				}
				catch (...)
				{
					nameToDollModel.erase(i.first);
					throw;
				}

				return *i.first->second;
			}
		};
	}

	ROCOCO_DOLLS_API IDollLoaderSupervisor* CreateDollLoader()
	{
		return new Impl::DollLoader();
	}
}