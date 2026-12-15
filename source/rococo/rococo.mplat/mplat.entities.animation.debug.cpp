#include "rococo.mplat.h"
#include <rococo.maths.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.components.skeleton.h>
#include "mplat.components.h"

using namespace Rococo;
using namespace Rococo::Entities;
using namespace Rococo::Graphics;
using namespace Rococo::Components;

namespace
{
	void AddDirectionArrow(cr_m4x4 model, IRenderContext& rc, RGBAb colour, IRodTesselatorSupervisor& rod)
	{
		MaterialVertexData mat;
		mat.colour = colour;
		mat.gloss = 0;

		rod.SetMaterialTop(mat);
		rod.SetMaterialMiddle(mat);
		rod.SetMaterialBottom(mat);

		rod.Clear();
		rod.AddTube(0.3_metres, 0.01_metres, 0.01_metres, 3);
		rod.AddPyramid(0.05_metres, { -0.01f, 0.01f }, { 0.01f, 0.01f }, { 0.01f, -0.01f }, { -0.01f, -0.01f });
		rod.TransformVertices(model);
		rc.Gui3D().Add3DGuiTriangles(rod.begin(), rod.end());
		rod.Clear();
	}

	void AddDirectionArrow_Up(cr_m4x4 model, IRenderContext& rc, IRodTesselatorSupervisor& rod)
	{
		AddDirectionArrow(model, rc, RGBAb(255, 0, 0, 0), rod);
	}

	void AddDirectionArrow_Right(cr_m4x4 model, IRenderContext& rc, IRodTesselatorSupervisor& rod)
	{
		Matrix4x4 M = model * Matrix4x4::RotateRHAnticlockwiseY(-90.0_degrees);
		AddDirectionArrow(M, rc, RGBAb(0, 255, 0, 0), rod);
	}

	void AddDirectionArrow_Forward(cr_m4x4 model, IRenderContext& rc, IRodTesselatorSupervisor& rod)
	{
		Matrix4x4 M = model * Matrix4x4::RotateRHAnticlockwiseX(-90.0_degrees);
		AddDirectionArrow(M, rc, RGBAb(0, 0, 255, 0), rod);
	}

	void AddOrientationArrows(cr_m4x4 model, IRenderContext& rc, IRodTesselatorSupervisor& rod)
	{
		AddDirectionArrow_Up(model, rc, rod);
		AddDirectionArrow_Right(model, rc, rod);
		AddDirectionArrow_Forward(model, rc, rod);
	}

	// Draws a bone of a doll pose as a tube from the origin of its parent to its own origin, both in world space
	void DrawBone(cr_vec3 parentOrigin, cr_vec3 origin, IRenderContext& rc, IRodTesselatorSupervisor& rod)
	{
		Vec3 delta = origin - parentOrigin;
		float length = Length(delta);
		if (length <= 0.0001f)
		{
			return;
		}

		// The rod tesselator builds tubes along +Z from the origin, so the tube is put in a frame whose Z axis is along the bone
		Vec3 zAxis = delta * (1.0f / length);
		Vec3 helper = fabsf(zAxis.z) < 0.9f ? Vec3{ 0, 0, 1.0f } : Vec3{ 1.0f, 0, 0 };
		Vec3 xAxis = Normalize(Cross(helper, zAxis));
		Vec3 yAxis = Cross(zAxis, xAxis);

		Matrix4x4 frame =
		{
			{ xAxis.x, yAxis.x, zAxis.x, parentOrigin.x },
			{ xAxis.y, yAxis.y, zAxis.y, parentOrigin.y },
			{ xAxis.z, yAxis.z, zAxis.z, parentOrigin.z },
			{ 0,       0,       0,       1.0f }
		};

		MaterialVertexData mat;
		mat.colour = RGBAb(255, 255, 255, 255);
		mat.gloss = 0;

		rod.Clear();

		rod.SetMaterialTop(mat);
		rod.SetMaterialMiddle(mat);
		rod.SetMaterialBottom(mat);

		rod.AddTube(Metres{ length }, 0.005_metres, 0.005_metres, 6);
		rod.TransformVertices(frame);
		rc.Gui3D().Add3DGuiTriangles(rod.begin(), rod.end());
		rod.Clear();
	}
}

namespace Rococo::Entities
{
	// Draws the bones of the doll pose in the entity's skeleton component, and the orientation of its body
	void AddDebugBones(ID_ENTITY id, IRenderContext& rc, IRodTesselatorSupervisor& rod)
	{
		auto skeletonComponent = Components::API::ForISkeletonComponent::Get(id);
		auto* pose = skeletonComponent ? skeletonComponent->DollPose() : nullptr;
		if (!pose)
		{
			return;
		}

		auto body = API::ForIBodyComponent::Get(id);
		if (!body)
		{
			return;
		}

		const Matrix4x4& model = body->Model();
		AddOrientationArrows(model, rc, rod);

		for (int32 bone = 0; bone < pose->BoneCount(); bone++)
		{
			int32 parent = pose->Parent(bone);
			if (parent >= 0)
			{
				Vec3 parentOrigin = (model * pose->GetBoneWorld(parent)).GetPosition();
				Vec3 origin = (model * pose->GetBoneWorld(bone)).GetPosition();
				DrawBone(parentOrigin, origin, rc, rod);
			}
		}
	}
}
