#pragma once
#include <rococo.dolls.h>

namespace Rococo::Graphics
{
	DECLARE_ROCOCO_INTERFACE IRenderer;
	DECLARE_ROCOCO_INTERFACE IMeshBuilderSupervisor;
	DECLARE_ROCOCO_INTERFACE IEntityAnimator;
}

namespace Rococo::Dolls
{
	DECLARE_ROCOCO_INTERFACE IDollHouse;
	DECLARE_ROCOCO_INTERFACE IDollLoader;

	namespace IK
	{
		DECLARE_ROCOCO_INTERFACE IDollFloorQuery;
	}

	ROCOCO_INTERFACE IDollHouseSupervisor
	{
		virtual void Free() = 0;
		virtual IDollHouse& Interop() = 0;

		// Advances the animation playback of skinned doll bodies, to be given to the scene with ISceneSupervisor::SetEntityAnimator
		virtual Graphics::IEntityAnimator& Animator() = 0;

		// Sets an animator that Animator().Update calls once the dolls of the frame are posed: after their animation playback, IK, walk and the props in their sockets,
		// so that what follows the posed dolls, such as the doll dresser components of rococo.apparel.rendering, sees this frame's pose. It is also called when dt is 0 or less,
		// or no body is bound, when the dolls are not advanced, so that a caller can refresh what follows the dolls with ISceneSupervisor::AdvanceAnimations(Seconds{ 0 }).
		// The animator has to outlive the doll house, or be removed with nullptr first. Null, none, until set
		virtual void SetPostPoseAnimator(Graphics::IEntityAnimator* animator) = 0;

		// The floor that foot IK plants feet on, such as HV's sector floors, or null for the test floor of IDollHouse.SetIKFloorPlane and AddIKFloorStep. The query has to outlive the doll house or be replaced first
		virtual void SetFloorQuery(const IK::IDollFloorQuery* query) = 0;

		// Sets the heel slope pitch (0 to 45 degrees, 0 for flat shoes) on the entity's active walker, if it has one. Returns true if the entity has an active walker
		virtual bool SetWalkHeelPitch(Components::ROID entityId, Degrees heelPitch) = 0;

		// Applies a reversible bind-pose morph to the loaded doll model and uploads updated positions and normals to its GPU meshes
		virtual void ApplyDollMorph(IdDollModel id, const DollMorphLandmarks& landmarks, const DollMorphSettings& morph) = 0;

		// Copies the doll with the source id as it was before any morph, gives the copy renderer meshes of its own, named from cloneName, and copies the source's section looks
		// (textures, hair shading, hidden and two sided sections) onto them, so the copy is drawn as the source is. If a doll already has the clone name it is returned as it is.
		// The copy can then be morphed apart from the source, for a second doll of the same model with a morph of its own. Throws if the source id is invalid
		virtual IdDollModel CloneUnmorphedDoll(IdDollModel sourceId, const fstring& cloneName) = 0;

		// Draws a textured section of LOD0 of a sub model as an eyeball, for every instance of the doll model: the section is marked as an eye in the G-buffer,
		// and the final pass lights it with a tight wet cornea highlight, a lid and lash shadow band and a tear line along the lower lid. See doll.g.cn.eye.ps.
		// The section needs a colour map and a normal map, and neither an SRMF map nor hair shading. With isEye false the section goes back to the shader of its maps.
		// The setting is kept when SetSectionTextures changes the maps. Throws if the section cannot be drawn as an eye, in which case it is unchanged
		virtual void SetSectionEyeShading(IdDollModel dollId, const fstring& subModelName, int32 sectionIndex, bool isEye) = 0;
	};

	// The doll house keeps what is shared by every doll body: the doll models' renderer meshes, the animation loader and the portfolio library.
	// The pose of each skinned body is kept by the entity's skeleton component and its animation playback by its animation component, which BindSkinnedBody adds, so they die with the entity.
	// The ecs and the skeleton and animation component tables have to outlive the doll house, which unbinds the doll state of every entity when it is freed.
	[[nodiscard]] IDollHouseSupervisor* CreateDollHouse(Graphics::IRenderer& renderer, Graphics::IMeshBuilderSupervisor& meshes, IDollLoader& dollLoader);
}