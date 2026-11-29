#include <rococo.types.h>

// #define RAL_PIPELINE_API ROCOCO_API_EXPORT

#include <rococo.renderer.types.h>
#include <rococo.renderer.h>
#include <rococo.time.h>
#include <rococo.visitors.h>
#include <RAL\RAL.h>
#include <RAL\RAL.pipeline.h>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::RAL;

struct RALBoneStateBuffer : IRAL_BoneStateBufferSupervisor
{
	IRAL& ral;
	IRenderStates& renderStates;

	// Staging copy of the palette. Only the first count matrices are uploaded.
	BoneMatrices boneMatrices = { 0 };

	AutoFree<IRALConstantDataBuffer> boneMatricesStateBuffer;

	RALBoneStateBuffer(IRAL& _ral, IRenderStates& _renderStates) :
		ral(_ral), renderStates(_renderStates)
	{
		boneMatricesStateBuffer = ral.CreateConstantBuffer(sizeof BoneMatrices, 1);
	}

	void Free() override
	{
		delete this;
	}

	void SetBonePalette(const Matrix4x4* matrices, uint32 count) override
	{
		if (count > BoneMatrices::BONE_MATRIX_CAPACITY)
		{
			Throw(0, "SetBonePalette: %u bone matrices were supplied, but the capacity is %u", count, (uint32) BoneMatrices::BONE_MATRIX_CAPACITY);
		}

		if (count == 0)
		{
			return;
		}

		if (matrices == nullptr)
		{
			Throw(0, "SetBonePalette: matrices was null with count = %u", count);
		}

		for (uint32 i = 0; i < count; i++)
		{
			Matrix4x4& target = boneMatrices.bones[i];
			target = matrices[i];
			target.row3 = Vec4{ 0, 0, 0, 1.0f };
		}

		// Upload now, rather than once per frame. Each skinned entity has its own palette, so it has to be on the GPU before that entity's draw call.
		boneMatricesStateBuffer->CopyDataToBuffer(&boneMatrices, count * sizeof(Matrix4x4));
		boneMatricesStateBuffer->AssignToVS(CBUFFER_INDEX_BONE_MATRICES);
	}
};

namespace Rococo::RAL
{
	IRAL_BoneStateBufferSupervisor* CreateRALBoneStateBuffer(IRAL& ral, IRenderStates& renderStates)
	{
		return new RALBoneStateBuffer(ral, renderStates);
	}
}