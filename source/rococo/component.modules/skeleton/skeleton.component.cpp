#define ROCOCO_COMPONENTS_SKELETON_API __declspec(dllexport)

#include <components/rococo.components.skeleton.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <components/rococo.ecs.builder.inl>
#include <new>
#include <vector>

#include <allocators/rococo.allocators.dll.inl>

DEFINE_DLL_IALLOCATOR(g_iAllocator)
DEFINE_FACTORY_DLL_IALLOCATOR_AS_BLOCK(g_iAllocator, 128, SkeletonModule)

#include <allocators/rococo.allocators.inl>

DeclareAllocator(DefaultAllocator, SkeletonModule, g_allocator)
Rococo::Memory::AllocatorMonitor<SkeletonModule> monitor; // When the progam terminates this object is cleared up and triggers the allocator log
OVERRIDE_MODULE_ALLOCATORS_WITH_FUNCTOR(g_allocator)

namespace Rococo::Components
{
    using namespace Rococo::Dolls;

	struct SkeletonComponent : ISkeletonComponent
	{	
        FPSAngles fpsOrientation{ 0,0,0 };

        // The pose of the entity's skinned doll body, and the sub model it poses. Doll models live as long as the doll loader
        const Geometry::ISubModel* subModel = nullptr;
        AutoFree<Skinning::ISkeletonPose> pose;

        // The doll bones in the palette, in palette order, and the palette computed from the pose
        std::vector<int32> paletteBones;
        std::vector<Matrix4x4> palette;
        bool isPaletteStale = true;

        SkeletonComponent(InstanceInfo&)
        {
        }

        ComponentTypeInfo TypeInfo() const override
        {
            return ComponentTypeInfo{ "SkeletonComponent" };
        };

        void Reflect(ComponentReflectionInfo& info) override
        {
            UNUSED(info);
        }

        void SetFPSOrientation(const FPSAngles& orientation) override
        {
            fpsOrientation = orientation;
        }

        const FPSAngles& FPSOrientation() const override
        {
            return fpsOrientation;
        }

        void BindDollPose(const Geometry::ISubModel& _subModel, Skinning::ISkeletonPose* _pose, ArrayInternal<int32> _paletteBones) override
        {
            AutoFree<Skinning::ISkeletonPose> newPose = _pose; // Owned from here, so freed if we throw

            if (!newPose)
            {
                Throw(0, "%s: the pose was null", __ROCOCO_FUNCTION__);
            }

            if ((size_t) newPose->BoneCount() != _subModel.GetBoneArray().nElements)
            {
                Throw(0, "%s: the pose has %d bones, but sub model '%s' has %llu", __ROCOCO_FUNCTION__, newPose->BoneCount(), _subModel.Name(), (unsigned long long) _subModel.GetBoneArray().nElements);
            }

            std::vector<int32> newPaletteBones(_paletteBones.data, _paletteBones.data + _paletteBones.nElements);

            subModel = &_subModel;
            paletteBones.swap(newPaletteBones);
            palette.clear();
            pose = newPose.Detach();
            isPaletteStale = true;
        }

        void UnbindDollPose() override
        {
            pose = nullptr;
            subModel = nullptr;
            paletteBones.clear();
            palette.clear();
            isPaletteStale = true;
        }

        const Geometry::ISubModel* DollSubModel() const override
        {
            return subModel;
        }

        Skinning::ISkeletonPose* DollPose() override
        {
            return pose;
        }

        void MarkPaletteStale() override
        {
            isPaletteStale = true;
        }

        bool TryGetBonePalette(OUT const Matrix4x4*& outPalette, OUT uint32& nMatrices) override
        {
            if (!pose)
            {
                return false;
            }

            if (isPaletteStale)
            {
                palette.resize(paletteBones.size());
                pose->ComputePalette({ paletteBones.data(), paletteBones.size() }, palette.data());
                isPaletteStale = false;
            }

            outPalette = palette.data();
            nMatrices = (uint32) palette.size();
            return true;
        }
	};
}

DEFINE_AND_EXPORT_SINGLETON_METHODS_WITH_DEFAULT_FACTORY(ROCOCO_COMPONENTS_SKELETON_API, ISkeletonComponent, SkeletonComponent)
