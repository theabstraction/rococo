// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The doll dresser: it owns the doll description, the outfit, the garments and their entities, the outfit order, the sole lift and the covered body.
// The order of each frame is the animatrix stages': make the garments that changed, advance the live-physics shirt, layer the shirt with the trousers through
// IOutfitLayering, pose the garments, lift the doll onto its soles, give the garments the lifted doll, and hide the body triangles the garments cover

#include "rococo.apparel.rendering.internal.h"
#include <rococo.mplat.h>
#include <rococo.mplat.dolls.h>
#include <components/rococo.ecs.builder.inl>
#include <new>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <vector>
#include <string.h>
#include <math.h>
#include <rococo.time.h>
#include <rococo.maths.h>

using namespace Rococo;
using namespace Rococo::Apparel;

	// ---- Clothing profiler: fixed slots of CPU time, for the Profiling section of the Animatrix apparel panel ----

	struct ApparelProfileSlotState
	{
		Time::ticks frameTicks = 0;   // Summed over this frame, over every doll dresser
		int32 frameCalls = 0;
		float smoothedMs = 0;        // Exponential average of the frame sums, for the per-frame slots
		float lastMs = 0;            // The last frame in which a generation slot ran: generation times are shown as the last build
		bool hasLast = false;
	};

	ApparelProfileSlotState apparelProfileSlots[(int32)EApparelProfileSlot::Count];
	float apparelProfileSolveMs = 0;
	Time::ticks apparelProfileLastFrameEnd = 0;
	bool apparelProfileHasFrame = false;
	constexpr float APPAREL_PROFILE_TIME_CONSTANT = 0.25f; // Seconds, as the solve/frame overlay

	void AddApparelProfileTicks(EApparelProfileSlot slot, Time::ticks elapsed)
	{
		int32 i = (int32)slot;
		if (i < 0 || i >= (int32)EApparelProfileSlot::Count) return;
		ApparelProfileSlotState& s = apparelProfileSlots[i];
		s.frameTicks += elapsed;
		s.frameCalls++;
	}
namespace
{
	int32 nextDollDresserNumber = 0;

	template<class T> bool SameSettings(const T& a, const T& b)
	{
		return memcmp(&a, &b, sizeof(T)) == 0;
	}

	// Whether the shirt settings differ in the shape of the shirt. The tuck is applied by the layering each frame, and the colours, gloss, weave and mesh density
	// are put on the existing shirt, so none of them needs the shirt made again, as in the animatrix
	bool SameShirtShape(const ShirtSettings& a, const ShirtSettings& b)
	{
		return fabsf(a.fit - b.fit) <= 1.0e-4f &&
			fabsf(a.lengthBelowWaist - b.lengthBelowWaist) <= 1.0e-4f &&
			fabsf(a.sleeveLength - b.sleeveLength) <= 1.0e-4f &&
			fabsf(a.upperArmTaper - b.upperArmTaper) <= 1.0e-4f &&
			fabsf(a.wristTaper - b.wristTaper) <= 1.0e-4f &&
			fabsf(a.cuffHeight - b.cuffHeight) <= 1.0e-4f &&
			a.collar == b.collar;
	}

	// Whether the trousers settings differ in the shape of the trousers, as the animatrix decides it. The colour, gloss and weave are put on the existing trousers
	bool SameTrousersShape(const TrousersSettings& a, const TrousersSettings& b)
	{
		return a.length == b.length && fabsf(a.fit - b.fit) <= 1.0e-4f;
	}

	// Whether the tights settings differ in geometry (waistband height/thickness or style). Colour, sheerness and gloss only rebuild the mesh appearance
	bool SameTightsShape(const TightsSettings& a, const TightsSettings& b)
	{
		return a.style == b.style && fabsf(a.waistBandHeightMm - b.waistBandHeightMm) <= 1.0e-3f && fabsf(a.waistBandThicknessMm - b.waistBandThicknessMm) <= 1.0e-3f;
	}

	bool SameBodywearShape(const BodywearSettings& a, const BodywearSettings& b)
	{
		return a.style == b.style
			&& fabsf(a.vCutAngleDegrees - b.vCutAngleDegrees) <= 1.0e-3f
			&& fabsf(a.briefHeight - b.briefHeight) <= 1.0e-4f
			&& fabsf(a.backCurve - b.backCurve) <= 1.0e-4f
			&& fabsf(a.cupRadius - b.cupRadius) <= 1.0e-4f
			&& a.swimsuitMeshTop == b.swimsuitMeshTop
			&& fabsf(a.meshCollarHeightMm - b.meshCollarHeightMm) <= 1.0e-3f
			&& a.leotardSleeve == b.leotardSleeve
			&& a.leotardNeckline == b.leotardNeckline
			&& fabsf(a.extrusionMm - b.extrusionMm) <= 1.0e-4f;
	}

	// Whether the soles settings differ in the shape of the soles, as the animatrix decides it. The colours and gloss are put on the existing soles
	bool SameSolesShape(const ShoeSettings& a, const ShoeSettings& b)
	{
		return fabsf(a.soleHeight - b.soleHeight) <= 1.0e-5f && fabsf(a.toeRise - b.toeRise) <= 1.0e-5f && fabsf(a.heelElevation - b.heelElevation) <= 1.0e-5f &&
			a.upperStyle == b.upperStyle && a.toeCapMode == b.toeCapMode && fabsf(a.collarHeight - b.collarHeight) <= 1.0e-5f &&
			fabsf(a.toeCapArch - b.toeCapArch) <= 1.0e-5f && a.matchFootTop == b.matchFootTop &&
			!((a.upperStyle == EShoeUpperStyle::Boot || a.upperStyle == EShoeUpperStyle::Wellington || a.upperStyle == EShoeUpperStyle::Sabaton) && fabsf(a.bootHeight - b.bootHeight) > 1.0e-5f) &&
			!(a.upperStyle == EShoeUpperStyle::HeeledShoe && fabsf(a.heelSlope - b.heelSlope) > 1.0e-5f) &&
			!(a.upperStyle == EShoeUpperStyle::Wellington && (a.wellingtonToeCap != b.wellingtonToeCap || (a.wellingtonToeCap && fabsf(a.wellingtonToeCapThickness - b.wellingtonToeCapThickness) > 1.0e-5f))) &&
			!(a.upperStyle == EShoeUpperStyle::Sabaton && (a.sabatonLameCount != b.sabatonLameCount || fabsf(a.sabatonLameThickness - b.sabatonLameThickness) > 1.0e-5f || fabsf(a.sabatonToePoint - b.sabatonToePoint) > 1.0e-5f));
	}

	bool SameMatrix(const Matrix4x4& a, const Matrix4x4& b)
	{
		return memcmp(&a, &b, sizeof(Matrix4x4)) == 0;
	}

	// The doll dresser of one doll, whose body entity is given when it is made and never changes
	class DollDresser : public IDollDresser
	{
		Platform& platform;
		const Components::ROID bodyId; // The body entity the dresser was made for
		HString owner;             // apparel.rendering.<n>, the start of the mesh names of this doll dresser

		DollDescription doll;
		HString dollPing;          // The ping path of the doll file, blank for a doll given by SetDollDescription
		bool hasDoll = false;
		bool dollChanged = false;  // The doll was loaded again since the garments were made

		std::vector<Components::ROID> appendageIds;
		bool entitiesChanged = false;

		Outfit outfit;
		bool hasOutfit = false;
		Outfit builtOutfit;  // The outfit the garments were last made for
		bool outfitChanged = false;

		Vec3 wind{ 0, 0, 0 };
		bool isWindOn = false;
		Matrix4x4 placement = Matrix4x4::Identity();
		Matrix4x4 clothPlacement = Matrix4x4::Identity(); // The placement the live-physics shirt's doll was set with
		float windGustiness = 0.5f;

		AutoFree<IDressedSkinnedShirt> shirt;
		AutoFree<IDressedClothShirt> clothShirt;
		AutoFree<IDressedTrousers> trousers;
		AutoFree<IDressedSoles> soles;
		AutoFree<IDressedTights> tights;
		AutoFree<IDressedBodywear> bodywear;
		AutoFree<IOutfitLayering> apparelOutfit = CreateOutfitLayering();
		AutoFree<IDressedCoveredBody> coveredBody;
		bool clothDollPlaced = false;

		SoleLiftState soleLift;
		float liftApplied = 0;
		bool appliedBindHeelPose = false;

		std::vector<uint8> unionCovered;

		DollDresserBinding Binding() const
		{
			DollDresserBinding b;
			b.doll = &doll;
			b.bodyId = bodyId;
			b.appendageIds = appendageIds.empty() ? nullptr : appendageIds.data();
			b.appendageCount = (int32)appendageIds.size();
			b.owner = owner.c_str();
			return b;
		}

		void RequireReady(cstr method) const
		{
			if (!hasDoll)
			{
				Throw(0, "IDollDresser::%s: no doll is loaded. Load the doll SEXML with LoadDollFile, or give the doll description with SetDollDescription", method);
			}
			if (!hasOutfit)
			{
				Throw(0, "IDollDresser::%s: no outfit is set. Set what the doll wears with SetOutfit", method);
			}
		}

		bool IsLiveShirt() const { return outfit.shirtKind == EShirtKind::Cloth; }

		bool IsShirtCreated() const
		{
			return IsLiveShirt() ? clothShirt->IsCreated() : shirt->IsCreated();
		}

		void DestroyAllGarments()
		{
			shirt->Destroy();
			clothShirt->Destroy();
			trousers->Destroy();
			soles->Destroy();
			tights->Destroy();
			bodywear->Destroy();
		}

		// Makes again the garments whose settings changed, or all of them when the doll or its entities changed
		void MakeChangedGarments()
		{
			bool all = dollChanged || entitiesChanged; // The doll or its entities changed: every garment is made again
			bool kindChanged = outfit.shirtKind != builtOutfit.shirtKind;

			if (dollChanged || entitiesChanged)
			{
				coveredBody->Restore(bodyId);
				coveredBody->Reset();
				DestroyAllGarments();
				clothShirt->ClearDoll();
				clothDollPlaced = false;
				soleLift = SoleLiftState();
				all = true;
			}

			// The trousers and the soles
			bool trousersWanted = outfit.isTrousersShown;
			if (!trousersWanted)
			{
				if (trousers->IsCreated()) trousers->Destroy();
			}
			else if (all || !trousers->IsCreated() || !SameTrousersShape(outfit.trousers, builtOutfit.trousers))
			{
				trousers->Create(Binding(), outfit.trousers);
			}
			else if (!SameSettings(outfit.trousers, builtOutfit.trousers))
			{
				trousers->SetAppearance(outfit.trousers);
			}

			// Build bodywear before tights so tights can exclude fully-covered bodywear triangles when both are worn
			bool bodywearWanted = outfit.isBodywearShown;
			bool tightsWanted = outfit.isTightsShown;
			bool bodywearCoverageChanged = (bodywearWanted != builtOutfit.isBodywearShown) || (bodywearWanted && !SameBodywearShape(outfit.bodywear, builtOutfit.bodywear));
			bool tightsToggleChanged = (tightsWanted != builtOutfit.isTightsShown);

			if (!bodywearWanted)
			{
				if (bodywear->IsCreated()) bodywear->Destroy();
			}
			else if (all || !bodywear->IsCreated() || !SameBodywearShape(outfit.bodywear, builtOutfit.bodywear))
			{
				bodywear->Create(Binding(), outfit.bodywear, tightsWanted);
			}
			else if (tightsToggleChanged || !SameSettings(outfit.bodywear, builtOutfit.bodywear))
			{
				bodywear->SetAppearance(outfit.bodywear, tightsWanted);
			}

			bool solesWanted = outfit.isSolesShown;
			if (!solesWanted)
			{
				if (soles->IsCreated()) soles->Destroy();
			}
			else if (all || !soles->IsCreated() || !SameSolesShape(outfit.soles, builtOutfit.soles))
			{
				soles->Create(Binding(), outfit.soles);
			}
			else if (!SameSettings(outfit.soles, builtOutfit.soles))
			{
				soles->SetAppearance(outfit.soles);
			}

			bool wellingtonNow = solesWanted && outfit.soles.upperStyle == EShoeUpperStyle::Wellington;
			bool wellingtonBefore = builtOutfit.isSolesShown && builtOutfit.soles.upperStyle == EShoeUpperStyle::Wellington;
			bool wellingtonCoverageChanged = (wellingtonNow != wellingtonBefore) || (wellingtonNow && !SameSolesShape(outfit.soles, builtOutfit.soles));

			if (!tightsWanted)
			{
				if (tights->IsCreated()) tights->Destroy();
			}
			else if (all || !tights->IsCreated() || bodywearCoverageChanged || wellingtonCoverageChanged || !SameTightsShape(outfit.tights, builtOutfit.tights))
			{
				int32 bwExclCount = 0;
				const uint8* bwExcl = (bodywearWanted && bodywear->IsCreated()) ? bodywear->FullyCoveredBodyTriangles(OUT bwExclCount) : nullptr;
				int32 footExclCount = 0;
				const uint8* footExcl = (wellingtonNow && soles->IsCreated()) ? soles->CoveredFootTriangles(OUT footExclCount) : nullptr;
				bool nudeBodysuit = bodywearWanted && bodywear->IsCreated() && outfit.bodywear.style != EBodywearStyle::VCutBriefs;
				tights->Create(Binding(), outfit.tights, bwExcl, bwExclCount, nudeBodysuit, footExcl, footExclCount);
			}
			else if (!SameSettings(outfit.tights, builtOutfit.tights))
			{
				tights->SetAppearance(outfit.tights);
			}

			if (bodywearWanted && bodywear->IsCreated())
			{
				int32 tightsExclCount = 0;
				const uint8* tightsExcl = (tightsWanted && tights->IsCreated()) ? tights->CoveredBodyTriangles(OUT tightsExclCount) : nullptr;
				bodywear->SetExcludedNudeTriangles(tightsExcl, tightsExclCount);
			}

			if (trousers->IsCreated())
			{
				BootOpening leftBoot;
				BootOpening rightBoot;
				if (outfit.isSolesShown && soles->IsCreated())
				{
					soles->GetBootOpenings(OUT leftBoot, OUT rightBoot);
				}
				trousers->SetBootOpenings(leftBoot, rightBoot);
			}

			// The shirt
			if (kindChanged)
			{
				shirt->Destroy();
				clothShirt->Destroy();
			}

			if (IsLiveShirt())
			{
				bool placementMoved = clothDollPlaced && !SameMatrix(placement, clothPlacement);
				if (placementMoved)
				{
					clothShirt->ClearDoll();
					clothDollPlaced = false;
				}
				if (!clothDollPlaced)
				{
					clothShirt->SetDoll(Binding(), placement);
					clothPlacement = placement;
					clothDollPlaced = true;
				}

				if (!outfit.isShirtShown)
				{
					if (clothShirt->IsCreated()) clothShirt->Destroy();
				}
				else if (all || placementMoved || !clothShirt->IsCreated() || !SameShirtShape(outfit.shirt, builtOutfit.shirt))
				{
					clothShirt->Create(Binding(), outfit.shirt);
				}
				else if (!SameSettings(outfit.shirt, builtOutfit.shirt))
				{
					clothShirt->SetAppearance(outfit.shirt);
				}
			}
			else
			{
				if (!outfit.isShirtShown)
				{
					if (shirt->IsCreated()) shirt->Destroy();
				}
				else if (all || !shirt->IsCreated() || !SameShirtShape(outfit.shirt, builtOutfit.shirt))
				{
					shirt->Create(Binding(), outfit.shirt);
				}
				else if (!SameSettings(outfit.shirt, builtOutfit.shirt))
				{
					shirt->SetAppearance(outfit.shirt);
				}
			}

			builtOutfit = outfit;
			dollChanged = false;
			entitiesChanged = false;
			outfitChanged = false;
		}

		OutfitVisibility Shown() const
		{
			OutfitVisibility shown;
			shown.isShirtShown = outfit.isShirtShown && IsShirtCreated();
			shown.isTrousersShown = outfit.isTrousersShown && trousers->IsCreated();
			shown.tucked = outfit.shirt.tucked;
			return shown;
		}

		// The outfit of rococo.apparel layers the shirt with the trousers, applies the tuck and flares the waistband, from what is shown and the tucked setting
		void ApplyShirtTrouserLayer(float dt)
		{
			OutfitVisibility shown = Shown();
			if (IsLiveShirt())
			{
				bool hasShirt = clothShirt->IsCreated();
				apparelOutfit->BeginClothShirtLayer(clothShirt->Geometry(), trousers->Geometry(), hasShirt, outfit.isShirtShown, shown);
				if (shown.isTrousersShown)
				{
					trousers->Update(bodyId, dt);
				}
				Matrix4x4 dollModel = Matrix4x4::Identity();
				if (auto dollBodyComponent = Components::API::ForIBodyComponent::Get(bodyId)) dollModel = dollBodyComponent->Model();
				apparelOutfit->LayerWithTrousers(clothShirt->Geometry(), trousers->Geometry(), hasShirt, shown, dollModel);
				if (hasShirt)
				{
					// The clipped shirt carries spare triangles, so its mesh is made again, with its UVs clipped, whenever the clip changes
					clothShirt->RebuildMeshes();
				}
			}
			else
			{
				apparelOutfit->ApplySkinnedTrousersFlare(trousers->Geometry(), shown);
				if (shown.isTrousersShown)
				{
					trousers->Update(bodyId, dt);
				}
				apparelOutfit->LayerWithTrousers(shirt->Geometry(), trousers->Geometry(), shown);
				if (shirt->IsCreated()) shirt->Update(bodyId);
			}
		}

		// The soles ride on the feet, and wearing them raises the doll by their height so their bottoms rest on the floor
		void UpdateSoles()
		{
			bool worn = outfit.isSolesShown && soles->IsCreated();
			bool isHeeled = worn && outfit.soles.upperStyle == EShoeUpperStyle::HeeledShoe;
			Degrees heelPitch = isHeeled ? Degrees{ clamp(outfit.soles.heelSlope, 5.0f, 45.0f) } : Degrees{ 0.0f };
			bool hasWalker = platform.world.dollHouseSupervisor.SetWalkHeelPitch(bodyId, heelPitch);
			float bindHeelLift = 0.0f;
			// A stage that poses the doll with IK itself and has no walker, such as the Weapons stage, leaves IK corrections on the pose
			// and pitches the feet itself before solving its leg IK. Only the ball-bone toe seating is applied here; SoleLift alone places the sole on the floor
			bool posedByStage = false;
			if (!hasWalker && !appliedBindHeelPose)
			{
				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				posedByStage = pose && pose->HasIKCorrections();
			}
			if (posedByStage)
			{
				if (isHeeled)
				{
					auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (pose)
					{
						soles->SeatHeeledToes(*pose);
						skeleton->MarkPaletteStale();
					}
				}
			}
			else if (isHeeled && !hasWalker)
			{
				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (pose && (appliedBindHeelPose || !pose->HasIKCorrections()))
				{
					pose->ClearIKCorrections();
					bindHeelLift = soles->PoseBindFeetForHeel(*pose);
					soles->SeatHeeledToes(*pose);
					skeleton->MarkPaletteStale();
					appliedBindHeelPose = true;
				}
			}
			else if (appliedBindHeelPose && !posedByStage)
			{
				if (!hasWalker)
				{
					auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (pose)
					{
						pose->ClearIKCorrections();
						skeleton->MarkPaletteStale();
					}
				}
				appliedBindHeelPose = false;
			}
			if (isHeeled && hasWalker)
			{
				// The walker pitched the feet this frame. Pitching about the ball on the floor carries the ball joint forward, so move the toes back over the front of the sole
				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (pose)
				{
					soles->SeatHeeledToes(*pose);
					skeleton->MarkPaletteStale();
				}
			}
			ApplySoleLift(bodyId, appendageIds.empty() ? nullptr : appendageIds.data(), (int32)appendageIds.size(), worn ? (soles->SoleLift() + bindHeelLift) : 0.0f, soleLift);
			liftApplied = soleLift.applied ? soleLift.lift : 0.0f;
			if (worn) soles->Update(bodyId);

			// The shirt and trousers take the doll's model matrix in their own update, which runs before the lift, so they are given it again now it is lifted.
			// The live-physics shirt is in world space on an identity matrix, so it is raised by the lift
			if (IsLiveShirt())
			{
				clothShirt->LiftWorld(liftApplied);
			}
			else
			{
				FollowDollModel(bodyId, shirt->EntityId());
			}
			FollowDollModel(bodyId, trousers->EntityId());
			if (outfit.isTightsShown && tights->IsCreated()) tights->Update(bodyId);
			if (outfit.isBodywearShown && bodywear->IsCreated()) bodywear->Update(bodyId);
		}

		// Merges b into the union in merged, and swaps it into unionCovered
		void MergeInto(const uint8* b, int32 bCount, const uint8*& covered, int32& coveredCount)
		{
			if (!b || bCount <= 0) return;
			std::vector<uint8> merged((size_t)max(covered && coveredCount > 0 ? coveredCount : 0, bCount));
			int32 mergedCount = MergeCoveredBodyTriangles(covered, coveredCount, b, bCount, merged.data(), (int32)merged.size());
			unionCovered.swap(merged);
			covered = unionCovered.data();
			coveredCount = mergedCount;
		}

		// Hides the body triangles under the shown shirt, the trousers, and closed or open-toe shoes, and restores them otherwise
		void SyncBodyCover()
		{
			int32 coveredCount = 0;
			const uint8* covered = nullptr;
			if (outfit.isShirtShown && IsShirtCreated())
			{
				covered = IsLiveShirt() ? clothShirt->CoveredBodyTriangles(OUT coveredCount) : shirt->CoveredBodyTriangles(OUT coveredCount);
			}
			// The trousers hide the pelvis and leg triangles they cover: union them with the shirt's, so wearing both hides the body under both
			if (outfit.isTrousersShown && trousers->IsCreated())
			{
				int32 trouserCount = 0;
				const uint8* trouserCovered = trousers->CoveredBodyTriangles(OUT trouserCount);
				MergeInto(trouserCovered, trouserCount, covered, coveredCount);
			}
			// Tights hide the lower torso, underwear and leg triangles they reuse
			if (outfit.isTightsShown && tights->IsCreated())
			{
				int32 tightsCount = 0;
				const uint8* tightsCovered = tights->CoveredBodyTriangles(OUT tightsCount);
				MergeInto(tightsCovered, tightsCount, covered, coveredCount);
			}
			// Bodywear hides every body triangle it overlays (the bodywear mesh renders them instead)
			if (outfit.isBodywearShown && bodywear->IsCreated())
			{
				int32 bodywearCount = 0;
				const uint8* bodywearCovered = bodywear->CoveredBodyTriangles(OUT bodywearCount);
				MergeInto(bodywearCovered, bodywearCount, covered, coveredCount);
			}
			// A closed shoe or an open-toe shoe hides the foot triangles below its collar entrance, while the soles are shown. Sole only and sandals hide none
			if (outfit.isSolesShown && soles->IsCreated())
			{
				int32 footCount = 0;
				const uint8* footHidden = soles->CoveredFootTriangles(OUT footCount);
				MergeInto(footHidden, footCount, covered, coveredCount);
			}
			coveredBody->Sync(Binding(), covered, coveredCount);
		}

	public:
		DollDresser(Platform& _platform, Components::ROID _bodyId) : platform(_platform), bodyId(_bodyId)
		{
			if (!bodyId)
			{
				Throw(0, "IDollDresser: the doll dresser was made for no body entity. Give the entity of the doll's body, bound to its doll with BindSkinnedBody, to CreateDollDresser, or add the doll dresser component to it with ForIDollDresserComponent::Add(bodyId)");
			}

			Strings::Format(owner, "apparel.rendering.%d", ++nextDollDresserNumber);
			shirt = CreateDressedSkinnedShirt(platform);
			clothShirt = CreateDressedClothShirt(platform);
			trousers = CreateDressedTrousers(platform);
			soles = CreateDressedSoles(platform);
			tights = CreateDressedTights(platform);
			bodywear = CreateDressedBodywear(platform);
			HString coveredName;
			Strings::Format(coveredName, "%s.body.covered", owner.c_str());
			coveredBody = CreateDressedCoveredBody(platform, coveredName.c_str());
		}

		void LoadDollFile(cstr dollSexml) override
		{
			if (dollSexml == nullptr || *dollSexml == 0)
			{
				Throw(0, "IDollDresser::LoadDollFile: no doll SEXML was named. Give a ping path starting with ! or #, or the name of a doll file in !animatrix/dolls/, such as marysue");
			}

			char ping[260];
			ToDollPing(dollSexml, ping, sizeof ping);

			DollDescription loaded;
			LoadDollDescription(platform.os.installation, ping, loaded);

			doll = loaded;
			dollPing = ping;
			hasDoll = true;
			dollChanged = true;
		}

		void SetDollDescription(const DollDescription& description) override
		{
			RequireDollDescription("The doll description given to IDollDresser::SetDollDescription", description);
			doll = description;
			dollPing = HString();
			hasDoll = true;
			dollChanged = true;
		}

		void SetAppendages(const Components::ROID* _appendageIds, int32 appendageCount) override
		{
			if (appendageCount < 0 || appendageCount > MAX_DOLL_APPENDAGES || (appendageCount > 0 && _appendageIds == nullptr))
			{
				Throw(0, "IDollDresser::SetAppendages: the appendage count is %d, but %s. Give the appendage entities and their count, from 0 to %d, or null and 0 for a doll without appendages", appendageCount, _appendageIds ? "the appendage array is given" : "no appendage array was given", MAX_DOLL_APPENDAGES);
			}
			appendageIds.assign(_appendageIds, _appendageIds + appendageCount);
			entitiesChanged = true;
		}

		Components::ROID BodyId() const override
		{
			return bodyId;
		}

		void SetOutfit(const Outfit& _outfit) override
		{
			outfit = _outfit;
			hasOutfit = true;
			outfitChanged = true;
		}

		void SetPaintedTriangles(EGarmentPaintTarget target, const TriangleColourOverride* overrides, int32 count) override
		{
			switch (target)
			{
			case EGarmentPaintTarget::Shirt:
				if (shirt) shirt->SetPaintedTriangles(overrides, count);
				if (clothShirt) clothShirt->SetPaintedTriangles(overrides, count);
				break;
			case EGarmentPaintTarget::Trousers:
				if (trousers) trousers->SetPaintedTriangles(overrides, count);
				break;
			case EGarmentPaintTarget::Shoes:
				if (soles) soles->SetPaintedTriangles(overrides, count);
				break;
			case EGarmentPaintTarget::Tights:
				if (tights) tights->SetPaintedTriangles(overrides, count);
				break;
			case EGarmentPaintTarget::Bodywear:
				if (bodywear) bodywear->SetPaintedTriangles(overrides, count);
				break;
			default:
				break;
			}
		}

		void SetWind(cr_vec3 _wind, bool _isWindOn, float gustiness) override
		{
			wind = _wind;
			isWindOn = _isWindOn;
			windGustiness = gustiness;
			clothShirt->SetWind(wind, isWindOn, windGustiness);
			trousers->SetWind(wind, isWindOn, windGustiness);
		}

		void SetPlacement(const Matrix4x4& dollModel) override
		{
			placement = dollModel;
		}

		void Update(float dt) override
		{
			ApparelProfileScope profileScope1(EApparelProfileSlot::Dresser);
			RequireReady("Update");

			{
				ApparelProfileScope profileScope2(EApparelProfileSlot::DresserMakeGarments);
				MakeChangedGarments();
			}

			if (IsLiveShirt())
			{
				// The live-physics shirt is simulated in the world, then drawn
				clothShirt->Advance(dt);
			}

			{
				ApparelProfileScope profileScope3(EApparelProfileSlot::DresserLayer);
				ApplyShirtTrouserLayer(dt);
			}

			// The layering poses the trousers when they are shown and the skinned shirt when it is made. Trousers that are not shown, and the skinned shirt of a live-physics outfit,
			// are destroyed by MakeChangedGarments, so nothing is left to pose here

			{
				ApparelProfileScope profileScope4(EApparelProfileSlot::DresserSoles);
				UpdateSoles();
			}
			{
				ApparelProfileScope profileScope5(EApparelProfileSlot::DresserBodyCover);
				SyncBodyCover();
			}
		}

		void ForEachGarment(Rococo::Function<void(Components::ROID)> lambda) const override
		{
			if (outfit.isShirtShown && IsShirtCreated())
			{
				lambda(IsLiveShirt() ? clothShirt->EntityId() : shirt->EntityId());
			}
			if (outfit.isTrousersShown && trousers->IsCreated())
			{
				lambda(trousers->EntityId());
			}
			if (outfit.isSolesShown && soles->IsCreated())
			{
				lambda(soles->EntityId());
			}
			if (outfit.isTightsShown && tights->IsCreated())
			{
				lambda(tights->EntityId());
			}
			if (outfit.isBodywearShown && bodywear->IsCreated())
			{
				lambda(bodywear->EntityId());
				for (int32 ai = 0; ai < MAX_DOLL_APPENDAGES; ai++)
				{
					Components::ROID overlayId = bodywear->AppendageBodysuitEntityId(ai);
					if (overlayId) lambda(bodywear->AppendageBodysuitEntityId(ai));
				}
			}
		}

		float SoleLift() const override
		{
			return outfit.isSolesShown && soles->IsCreated() ? liftApplied : 0.0f;
		}

		Components::ROID ShirtEntityId() const override
		{
			if (!outfit.isShirtShown) return Components::ROID();
			return IsLiveShirt() ? clothShirt->EntityId() : shirt->EntityId();
		}

		Components::ROID TrousersEntityId() const override
		{
			return trousers->EntityId();
		}

		Components::ROID SolesEntityId() const override
		{
			return soles->EntityId();
		}

		bool IsSolesGpuSkinned() const override
		{
			return soles && soles->IsGpuSkinned();
		}

		Components::ROID TightsEntityId() const override
		{
			return tights->EntityId();
		}

		Components::ROID BodywearEntityId() const override
		{
			return bodywear->EntityId();
		}

		bool IsBodywearEntity(Components::ROID id) const override
		{
			if (!id || !bodywear->IsCreated()) return false;
			if (id == bodywear->EntityId()) return true;
			for (int32 ai = 0; ai < MAX_DOLL_APPENDAGES; ai++)
			{
				if (id == bodywear->AppendageBodysuitEntityId(ai)) return true;
			}
			return false;
		}

		void SetClothStiffnessAndDamping(float bendStiffness, float damping) override
		{
			clothShirt->SetPhysics(bendStiffness, damping);
		}

		void ResetClothShirt() override
		{
			clothShirt->ResetSimulation();
			trousers->ResetSimulation();
		}

		bool InspectSkinnedShirt(Rococo::Function<void(const ISkinnedShirtGeometry&)> lambda) const override
		{
			if (IsLiveShirt() || !outfit.isShirtShown || !shirt->IsCreated()) return false;
			shirt->InspectGeometry(lambda);
			return true;
		}

		bool InspectSkinnedTrousers(Rococo::Function<void(const ISkinnedTrousersGeometry&)> lambda) const override
		{
			if (!outfit.isTrousersShown || !trousers->IsCreated()) return false;
			trousers->InspectGeometry(lambda);
			return true;
		}

		bool InspectTights(Rococo::Function<void(const ITightsGeometry&)> lambda) const override
		{
			if (!outfit.isTightsShown || !tights->IsCreated()) return false;
			tights->InspectGeometry(lambda);
			return true;
		}

		bool InspectBodywear(Rococo::Function<void(const IBodywearGeometry&)> lambda) const override
		{
			if (!outfit.isBodywearShown || !bodywear->IsCreated()) return false;
			bodywear->InspectGeometry(lambda);
			return true;
		}

		bool InspectClothShirt(Rococo::Function<void(const IClothShirtGeometry&)> lambda) const override
		{
			// The doll of the cloth shirt is set even while no shirt is made, and the Cloth mode reads the capsules of the doll from it
			if (!IsLiveShirt()) return false;
			clothShirt->InspectGeometry(lambda);
			return true;
		}

		void GetBootOpenings(OUT BootOpening& leftBoot, OUT BootOpening& rightBoot) const override
		{
			if (outfit.isSolesShown && soles && soles->IsCreated())
			{
				soles->GetBootOpenings(OUT leftBoot, OUT rightBoot);
			}
			else
			{
				leftBoot = BootOpening{};
				rightBoot = BootOpening{};
			}
		}

		void UpdateSkinnedShirtSkinLinks() override
		{
			if (IsLiveShirt() || !outfit.isShirtShown || !shirt->IsCreated()) return;
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose)
			{
				Throw(0, "IDollDresser::UpdateSkinnedShirtSkinLinks: the body entity #%llX has no doll pose. Bind the body to its doll with BindSkinnedBody", (unsigned long long) bodyId.Value());
			}
			shirt->UpdateSkinLinks(*pose);
		}

		void UpdateTrousersSkinLinks() override
		{
			if (!outfit.isTrousersShown || !trousers->IsCreated()) return;
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose)
			{
				Throw(0, "IDollDresser::UpdateTrousersSkinLinks: the body entity #%llX has no doll pose. Bind the body to its doll with BindSkinnedBody", (unsigned long long) bodyId.Value());
			}
			trousers->UpdateSkinLinks(*pose);
		}

		void RefreshClothShirtWireDraw() override
		{
			if (IsLiveShirt() && clothShirt->IsCreated())
			{
				clothShirt->RefreshWireDraw();
			}
		}

		float ClothShirtSimulationMs() const override
		{
			return IsLiveShirt() && clothShirt->IsCreated() ? clothShirt->SimulationMs() : 0.0f;
		}

		float ClothShirtMeshMs() const override
		{
			return IsLiveShirt() && clothShirt->IsCreated() ? clothShirt->MeshMs() : 0.0f;
		}

		// The body's own mesh goes back while the body is still there, and the garment entities go. The garment and covered body objects are freed with the dresser
		void Free() override
		{
			coveredBody->Restore(bodyId);
			DestroyAllGarments();
			delete this;
		}
	};

	// The doll dresser component of a doll's body entity: it owns the dresser of that body, made for the ROID the component was added to, and routes the methods
	// that Sexy sees, of the generated IDollDresserBase, to it
	class DollDresserComponent : public Components::IDollDresserComponent
	{
		AutoFree<IDollDresser> dresser;

	public:
		DollDresserComponent(Platform& platform, Components::InstanceInfo& instance) : dresser(CreateDollDresser(platform, instance.roid))
		{
		}

		Components::ComponentTypeInfo TypeInfo() const override
		{
			return Components::ComponentTypeInfo{ "DollDresserComponent" };
		}

		void Reflect(Components::ComponentReflectionInfo& info) override
		{
			UNUSED(info);
		}

		IDollDresser& Dresser() override
		{
			return *dresser;
		}

		const IDollDresser& Dresser() const override
		{
			return *dresser;
		}

		// ---- Routed to the dresser ----

		void LoadDollFile(const fstring& dollSexml) override
		{
			dresser->LoadDollFile(dollSexml.buffer);
		}

		void SetWind(const Vec3& wind, boolean32 isWindOn, float gustiness) override
		{
			dresser->SetWind(wind, isWindOn != 0, gustiness);
		}

		void SetClothStiffnessAndDamping(float bendStiffness, float damping) override
		{
			dresser->SetClothStiffnessAndDamping(bendStiffness, damping);
		}

		void ResetClothShirt() override
		{
			dresser->ResetClothShirt();
		}

		void SetPlacement(const Matrix4x4& dollModel) override
		{
			dresser->SetPlacement(dollModel);
		}

		float SoleLift() const override
		{
			return dresser->SoleLift();
		}

		Components::ROID ShirtEntityId() const override
		{
			return dresser->ShirtEntityId();
		}

		Components::ROID TrousersEntityId() const override
		{
			return dresser->TrousersEntityId();
		}

		Components::ROID SolesEntityId() const override
		{
			return dresser->SolesEntityId();
		}

		Components::ROID BodyId() const override
		{
			return dresser->BodyId();
		}

		float ClothShirtSimulationMs() const override
		{
			return dresser->ClothShirtSimulationMs();
		}

		float ClothShirtMeshMs() const override
		{
			return dresser->ClothShirtMeshMs();
		}
	};
}

namespace Module::ForIDollDresserComponent
{
	using namespace Rococo::Components;
	IComponentFactory<IDollDresserComponent>* CreateComponentFactory(Platform& platform)
	{
		return new FactoryWithOneArg<IDollDresserComponent, DollDresserComponent, Platform&>(platform);
	}
}

DEFINE_AND_EXPORT_SINGLETON_METHODS_WITH_LINKARG(ROCOCO_APPAREL_RENDERING_API, IDollDresserComponent, Platform&)

namespace
{
	// The post-pose animator of the doll dressers: the doll house calls it from its animator, which ISceneSupervisor::AdvanceAnimations drives once a frame,
	// once the dolls of the frame are posed. It updates every doll dresser component by the frame's dt, so games and apps do not update dressers themselves.
	// It lives in this module, so it outlives the doll house, which is gone before ReleaseDollDresserComponents is called
	bool dollDresserPostPoseUpdatesEnabled = true;

	struct DollDresserPostPoseAnimator : Rococo::Graphics::IEntityAnimator
	{
		void Update(Seconds dt) override
		{
			if (!dollDresserPostPoseUpdatesEnabled) return;
			float dtSeconds = dt.value;
			Components::API::ForIDollDresserComponent::ForEach([dtSeconds](Components::ROID, Components::IDollDresserComponent& component)
				{
					component.Dresser().Update(dtSeconds);
					return EFlowLogic::CONTINUE;
				}
			);
		}
	};

	DollDresserPostPoseAnimator dollDresserPostPoseAnimator;
}

namespace Rococo::Apparel
{
	IDollDresser* CreateDollDresser(Platform& platform, Components::ROID bodyId)
	{
		return new DollDresser(platform, bodyId);
	}

	void LinkDollDresserComponents(Platform& platform)
	{
		// mplat keeps its ECS as the supervisor that links component tables, and gives apps only the IECS& of it. Rococo is built without RTTI, so the supervisor is reached with static_cast:
		// the ECS of an mplat platform is the one mplat makes with CreateECS, which is an IECSSupervisor
		IECSSupervisor& ecs = static_cast<IECSSupervisor&>(platform.world.ECS);

		try
		{
			Components::ECS::LinkToECS_IDollDresserComponentTable(ecs, platform);
		}
		catch (IException& ex)
		{
			Throw(ex.ErrorCode(), "LinkDollDresserComponents: the doll dresser component table could not be linked to the ECS: %s. Link it once, before any ROID is made, for example in the app constructor", ex.Message());
		}

		// From now on the doll house updates every doll dresser component once a frame, after it has posed the dolls
		platform.world.dollHouseSupervisor.SetPostPoseAnimator(&dollDresserPostPoseAnimator);
	}


	void BeginApparelProfileFrame()
	{
		for (int32 i = 0; i < (int32)EApparelProfileSlot::Count; i++)
		{
			apparelProfileSlots[i].frameTicks = 0;
			apparelProfileSlots[i].frameCalls = 0;
		}
	}

	void EndApparelProfileFrame(Time::ticks solveTicks)
	{
		Time::ticks now = Time::TickCount();
		float dt = apparelProfileHasFrame ? (float)(0.001 * Time::ToMilliseconds(now - apparelProfileLastFrameEnd)) : 0.0f;
		apparelProfileLastFrameEnd = now;
		bool isFirst = !apparelProfileHasFrame;
		apparelProfileHasFrame = true;
		apparelProfileSolveMs = Maths::Smoothing::GetExponentialAverage(apparelProfileSolveMs, (float)Time::ToMilliseconds(solveTicks), dt, APPAREL_PROFILE_TIME_CONSTANT, isFirst);
		for (int32 i = 0; i < (int32)EApparelProfileSlot::Count; i++)
		{
			ApparelProfileSlotState& s = apparelProfileSlots[i];
			float ms = (float)Time::ToMilliseconds(s.frameTicks);
			s.smoothedMs = Maths::Smoothing::GetExponentialAverage(s.smoothedMs, ms, dt, APPAREL_PROFILE_TIME_CONSTANT, isFirst);
			if (s.frameCalls > 0)
			{
				s.lastMs = ms;
				s.hasLast = true;
			}
		}
	}

	void GetApparelProfile(OUT ApparelProfileSnapshot& snapshot)
	{
		snapshot.solveMs = apparelProfileSolveMs;
		for (int32 i = 0; i < (int32)EApparelProfileSlot::Count; i++)
		{
			const ApparelProfileSlotState& s = apparelProfileSlots[i];
			snapshot.slotMs[i] = s.smoothedMs;
			snapshot.lastMs[i] = s.hasLast ? s.lastMs : 0.0f;
		}
	}

	void AddApparelProfileTime(EApparelProfileSlot slot, Time::ticks elapsed)
	{
		AddApparelProfileTicks(slot, elapsed);
	}

	void SetDollDresserPostPoseUpdatesEnabled(bool enabled)
	{
		dollDresserPostPoseUpdatesEnabled = enabled;
	}

	void ReleaseDollDresserComponents()
	{
		Components::ECS::ReleaseTablesForIDollDresserComponent();
	}
}
