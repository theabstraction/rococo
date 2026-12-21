// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Gathers the doll for rococo.apparel from the animatrix's ECS entities, for the skinned shirt, the skinned trousers and the soles
#include "animatrix.impl.h"
#include <rococo.strings.h>

namespace Rococo::Animatrix
{
	namespace ApparelInput
	{
	void GatherDollApparelInput(const DollSettings& doll, Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount,
		std::vector<const Dolls::Geometry::ISubModel*>& appendageModels, OUT Apparel::DollApparelInput& input)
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
		appendageModels.assign((size_t)max(appendageCount, 0), nullptr);
		for (int32 i = 0; appendageIds && i < appendageCount; i++)
		{
			if (i < doll.appendageCount && Strings::EqI(doll.appendages[i].c_str(), "Hair")) continue;
			auto appendageSkel = Components::API::ForISkeletonComponent::Get(appendageIds[i]);
			auto* appendageModel = appendageSkel ? appendageSkel->DollSubModel() : nullptr;
			if (!appendageModel)
			{
				cstr appendageName = i < doll.appendageCount ? doll.appendages[i].c_str() : "";
				Throw(0, "GatherDollApparelInput: the appendage %s, entity #%llX, of the body %s has no skeleton sub model. Bind it to the doll with BindSkinnedBody", appendageName, (unsigned long long) appendageIds[i].Value(), doll.body.c_str());
			}
			appendageModels[(size_t)i] = appendageModel;
		}
		input.body = subModel;
		input.pose = pose;
		input.appendages = appendageModels.empty() ? nullptr : appendageModels.data();
		input.appendageCount = appendageCount;
		input.leftLeg = doll.leftLeg.c_str();
		input.rightLeg = doll.rightLeg.c_str();
		input.modelForward = doll.modelForward;
		input.capsules = doll.weaponRig.capsules;
		input.capsuleCount = doll.weaponRig.capsuleCount;
	}
}
}
