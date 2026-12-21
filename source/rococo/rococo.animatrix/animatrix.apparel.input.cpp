// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Gathers the doll for rococo.apparel from the animatrix's ECS entities, for the skinned shirt, the skinned trousers and the soles
#include "animatrix.impl.h"
#include <rococo.strings.h>

namespace Rococo::Animatrix
{
	namespace ApparelInput
	{
	bool GatherDollApparelInput(const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount,
		std::vector<const Dolls::Geometry::ISubModel*>& followerModels, OUT Apparel::DollApparelInput& input)
	{
		auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
		auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
		auto* pose = skeleton ? skeleton->DollPose() : nullptr;
		if (!skeleton)
		{
			Throw(0, "GatherDollApparelInput: the body %s, entity #%llX, has no skeleton component", doll.body.c_str(), (unsigned long long) bodyId.Value());
		}
		if (!subModel || !pose)
		{
			Throw(0, "GatherDollApparelInput: the body %s, entity #%llX, has not been bound to a doll with BindSkinnedBody", doll.body.c_str(), (unsigned long long) bodyId.Value());
		}
		followerModels.assign((size_t)max(followerCount, 0), nullptr);
		for (int32 i = 0; followerIds && i < followerCount; i++)
		{
			if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
			auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
			followerModels[(size_t)i] = followerSkel ? followerSkel->DollSubModel() : nullptr;
		}
		input.body = subModel;
		input.pose = pose;
		input.followers = followerModels.empty() ? nullptr : followerModels.data();
		input.followerCount = followerCount;
		input.leftLeg = doll.leftLeg.c_str();
		input.rightLeg = doll.rightLeg.c_str();
		input.modelForward = doll.modelForward;
		input.capsules = doll.weaponRig.capsules;
		input.capsuleCount = doll.weaponRig.capsuleCount;
		return true;
	}
}
}
