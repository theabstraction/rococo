#pragma once
#include <components/rococo.ecs.ex.h>
#include <rococo.meshes.h>
#include <rococo.dolls.skinning.h>
#include "../../component.modules/skeleton/code-gen/skeleton.sxh.h"

#ifndef ROCOCO_COMPONENTS_SKELETON_API
# define ROCOCO_COMPONENTS_SKELETON_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Components
{
    // The skeleton of an entity: the pose of its skinned doll body and the bone palette computed from it, and its first person orientation.
    // The doll house binds the pose (IDollHouse.BindSkinnedBody) and poses it. The skinning library and the doll models are shared, and are not part of the component.
    ROCOCO_INTERFACE ISkeletonComponent : Rococo::Components::Generated::ISkeletonBase
    {
        virtual void SetFPSOrientation(const FPSAngles& orientation) = 0;
        [[nodiscard]] virtual const FPSAngles& FPSOrientation() const = 0;

        // Gives the entity the pose of a sub model of a doll, replacing any pose it had. The component takes ownership of the pose, and frees it when it is replaced, unbound or the component dies, even if this throws.
        // The sub model has to outlive the binding: doll models live as long as the doll loader. The palette bones are copied: paletteBones[i] is the doll bone index of palette entry i.
        // Throws if the pose is null or does not have as many bones as the sub model.
        virtual void BindDollPose(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose* pose, ArrayInternal<int32> paletteBones) = 0;

        // Frees the pose, if there is one, and forgets the sub model
        virtual void UnbindDollPose() = 0;

        // The sub model whose pose is bound, or nullptr if no pose is bound
        [[nodiscard]] virtual const Dolls::Geometry::ISubModel* DollSubModel() const = 0;

        // The pose, or nullptr if no pose is bound. After posing it, call MarkPaletteStale
        [[nodiscard]] virtual Dolls::Skinning::ISkeletonPose* DollPose() = 0;

        // Tells the component the pose has changed, so that the next TryGetBonePalette computes the palette again
        virtual void MarkPaletteStale() = 0;

        // If a pose is bound (or shared via SharePaletteFrom), sets the palette to the skinning matrices of the palette bones, computing them if the pose has changed since they were last computed, and returns true.
        // The palette is owned by the bound component and is valid until the pose is changed, unbound or that component dies. Returns false, leaving the arguments as they were, if no pose is bound or shared
        [[nodiscard]] virtual bool TryGetBonePalette(OUT const Matrix4x4*& palette, OUT uint32& nMatrices) = 0;

        // Shares the bone palette of another entity's skeleton component, for a skinned garment that follows a doll body without owning a second pose.
        // Calling BindDollPose or UnbindDollPose clears the shared source; pass a null ROID to stop sharing
        virtual void SharePaletteFrom(ROID sourceEntityId) = 0;
    };
}

DECLARE_SINGLETON_METHODS(ROCOCO_COMPONENTS_SKELETON_API, ISkeletonComponent)