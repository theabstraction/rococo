#include <rococo.dolls.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <rococo.allocators.h>
#include <rococo.hashtable.h>
#include <rococo.strings.h>
#include <rococo.functional.h>
#include <vector>

using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Dolls::Geometry;

namespace Rococo::Dolls
{
	namespace Impl
	{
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

			DollModel(IdDollModel _id, cr_sex sRoot): id(_id)
			{
				if (sRoot.NumberOfElements() != 1)
				{
					Throw(sRoot, "Expecting a DollModel to have one and only one child in its root expression");
				}

				cr_sex s = sRoot[0];

				AssertCompound(s);
				if (s.NumberOfElements() != 6)
				{
					Throw(s, "Expecting 6 elements (Sexy.Doll (Version ...)(Units ...) (Space ...)(Body ...) (Face...))");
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

				subModels.resize(2);

				subModels[0].name = "Body";
				subModels[1].name = "Face";
				LoadModel(sBody, subModels[0]);
				LoadModel(sFace, subModels[1]);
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
		};
	}

	ROCOCO_DOLLS_API IDollLoaderSupervisor* CreateDollLoader()
	{
		return new Impl::DollLoader();
	}
}