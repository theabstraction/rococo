// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The animatrix app: an MPLAT IApp, as Hyperverse's is. It owns the stage and the GR overlay, routes the keys and the mouse, cycles the presets in content/animatrix/, hot reloads the active preset when it is saved
// (the mechanism of HV: IOS::EnumerateModifiedFiles each frame, on the content directory that mplat monitors) and runs the self-tests of -selftest
#include "animatrix.impl.h"
#include <rococo.apparel.rendering.h>
#include <rococo.apparel.profile.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.fonts.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.ui.h>
#include <rococo.clock.h>
#include <rococo.time.h>
#include <rococo.maths.h>
#include <rococo.gui.retained.h>
#include <rococo.api.h>
#include <rococo.sexml.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <components/rococo.ecs.h>
#include <math.h>
#include <mutex>
#include <vector>
#include <algorithm>
#include <unordered_map>
#include <stdarg.h>
#include <string.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Gui;
using namespace Rococo::Animatrix;
using namespace Rococo::Dolls::IK;

namespace
{
	constexpr cstr MORPH_FOLDER_PING = "!animatrix/morphs";
	constexpr cstr MORPH_EXT = ".morph.sexml";
	constexpr cstr PRESET_FOLDER = "!animatrix/";
	constexpr cstr DOLL_FOLDER = "!animatrix/dolls/";
	constexpr cstr DEFAULT_PRESET = "!animatrix/default.sexml";
	constexpr cstr SELFTEST_PRESET = "!animatrix/selftest.hotreload.sexml";
	constexpr int32 MAX_PRESETS = 64;

	// A held turn key turns her this many degrees a real second
	constexpr float KEY_TURN_DEGREES_PER_SECOND = 90.0f;

	// The free camera of the Weapons mode moves this many metres a real second, and this many times faster while Shift is held
	constexpr float FREE_CAMERA_METRES_PER_SECOND = 2.5f;
	constexpr float FREE_CAMERA_FAST_MULTIPLIER = 4.0f;

	// A click on a turn button turns her this many degrees
	constexpr float VIEW_TURN_BUTTON_DEGREES = 15.0f;

	// Raw Windows virtual key codes, as the VKCode_ names of rococo.vkeys.h do not cover the OEM keys
	enum : uint16
	{
		KEY_BACK = 0x08,
		KEY_TAB = 0x09,
		KEY_ENTER = 0x0D,
		KEY_ESCAPE = 0x1B,
		KEY_SPACE = 0x20,
		KEY_LEFT = 0x25,
		KEY_RIGHT = 0x27,
		KEY_E = 0x45,
		KEY_L = 0x4C,
		KEY_SHIFT = 0x10,
		KEY_UP = 0x26,
		KEY_DOWN = 0x28,
		KEY_A = 0x41,
		KEY_D = 0x44,
		KEY_S = 0x53,
		KEY_W = 0x57,
		KEY_Q = 0x51,
		KEY_G = 0x47,
		KEY_F5 = 0x74,
		KEY_F9 = 0x78,
		KEY_DELETE = 0x2E,
		KEY_1 = 0x31,
		KEY_2 = 0x32,
		KEY_3 = 0x33,
		KEY_4 = 0x34,
		KEY_5 = 0x35,
		KEY_6 = 0x36,
		KEY_7 = 0x37,
		KEY_8 = 0x38,
		KEY_9 = 0x39,
		KEY_NUMPAD1 = 0x61,
		KEY_NUMPAD2 = 0x62,
		KEY_NUMPAD3 = 0x63,
		KEY_NUMPAD4 = 0x64,
		KEY_NUMPAD5 = 0x65,
		KEY_NUMPAD6 = 0x66,
		KEY_NUMPAD7 = 0x67,
		KEY_NUMPAD8 = 0x68,
		KEY_NUMPAD9 = 0x69,
		KEY_R = 0x52,
		KEY_B = 0x42,
		KEY_ADD = 0x6B,       // Numpad +
		KEY_SUBTRACT = 0x6D,  // Numpad -
		KEY_OEM_PLUS = 0xBB,  // = and +
		KEY_OEM_COMMA = 0xBC,
		KEY_OEM_MINUS = 0xBD, // - and _
		KEY_OEM_PERIOD = 0xBE,
		KEY_OEM_4 = 0xDB,     // [
		KEY_OEM_6 = 0xDD      // ]
	};

	const float TIME_SCALE_STEPS[] = { 0.05f, 0.1f, 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };

	bool EndsWith(cstr s, cstr suffix)
	{
		size_t n = strlen(s);
		size_t m = strlen(suffix);
		return n >= m && EqI(s + n - m, suffix);
	}

	float NextTimeScale(float current, int32 direction)
	{
		int32 n = (int32)(sizeof TIME_SCALE_STEPS / sizeof TIME_SCALE_STEPS[0]);
		if (direction > 0)
		{
			for (int32 i = 0; i < n; i++) if (TIME_SCALE_STEPS[i] > current + 0.001f) return TIME_SCALE_STEPS[i];
			return TIME_SCALE_STEPS[n - 1];
		}
		else
		{
			for (int32 i = n - 1; i >= 0; i--) if (TIME_SCALE_STEPS[i] < current - 0.001f) return TIME_SCALE_STEPS[i];
			return TIME_SCALE_STEPS[0];
		}
	}

	class AnimatrixApp final : public IApp, public IScene, public IEventCallback<FileModifiedArgs>, public IAnimatrixTestHost, public IGuiLogListener
	{
		Platform& platform;
		AnimatrixOptions options;
		AutoFree<IStage> stage;
		AutoFree<IAnimatrixGui> gui;
		AutoFree<IWeaponStage> weaponStage; // The scene of the Weapons mode, its own and apart from the track's
		AutoFree<IClothStage> clothStage;   // The scene of the Cloth mode, its own and apart from the others
		AutoFree<IShoeStage> shoeStage;     // The scene of the Shoe Design mode, close-up lower leg and shoe inspector
		AutoFree<IGarmentStage> garmentStages[(int32)Apparel::EGarmentStudioKind::Count]; // Shirt, Trousers, Shirt & Trousers, and Tights debugging stages
		AutoFree<IPoseStage> poseStage;      // The scene of the Key Frames pose editor mode
		AutoFree<IHairStage> hairStage;
		AutoFree<IBraidStage> braidStage;
		AutoFree<IAnalysisStage> analysisStage;
		std::vector<HString> savedCombatLogs;
		int32 selectedCombatLogIdx = -1;

		void RefreshSavedCombatLogs(cstr selectFileName = nullptr)
		{
			ListSavedCombatLogs(platform, OUT savedCombatLogs);
			if (selectFileName && *selectFileName)
			{
				selectedCombatLogIdx = -1;
				for (int32 i = 0; i < (int32)savedCombatLogs.size(); ++i)
				{
					if (EqI(savedCombatLogs[(size_t)i].c_str(), selectFileName))
					{
						selectedCombatLogIdx = i;
						break;
					}
				}
			}
			if (selectedCombatLogIdx < 0 && !savedCombatLogs.empty()) selectedCombatLogIdx = 0;
			if (selectedCombatLogIdx >= (int32)savedCombatLogs.size()) selectedCombatLogIdx = savedCombatLogs.empty() ? -1 : 0;
			if (gui)
			{
				std::vector<cstr> names;
				names.reserve(savedCombatLogs.size());
				for (const auto& n : savedCombatLogs) names.push_back(n.c_str());
				gui->SetSavedCombatLogNames(names.empty() ? nullptr : names.data(), (int32)names.size(), selectedCombatLogIdx);
			}
		}
		std::vector<SavedHairStyleEntry> savedHairStyles;
		int32 selectedHairStyleIdx = -1;
		std::vector<HString> savedBunSpecs;
		int32 selectedBunSpecIdx = -1;
		std::vector<HString> savedMorphs;          // The names of the saved morphs, content/animatrix/morphs/<name>.morph.sexml, sorted
		HString chosenMorphs[2];                   // The saved morph chosen for the main fighter and the opponent, or empty
		DollMorphSettings pendingMorph[2];         // Coalesced live morph per fighter, applied at most once per frame
		HString pendingMorphName[2];
		bool morphDirty[2] = { false, false };
		bool sharedDollMorphStale = false;         // True if fighter 0 morphed in Opponent mode and the shared locomotion doll has not yet synced

		// Lists the saved morphs again and gives them to the morph combos
		void RefreshSavedMorphs()
		{
			savedMorphs.clear();
			try
			{
				HairResourceListing listing(platform, MORPH_FOLDER_PING);
				platform.plumbing.utilities.EnumerateFiles(listing, MORPH_FOLDER_PING);
				size_t extLen = strlen(MORPH_EXT);
				for (const auto& file : listing.names)
				{
					cstr name = file.c_str();
					size_t len = strlen(name);
					if (len > extLen && EqI(name + len - extLen, MORPH_EXT))
					{
					char stem[128] = {};
					SafeFormat(stem, "%s", name);
					stem[len - extLen] = 0;
					savedMorphs.push_back(stem);
					}
				}
			}
			catch (IException&)
			{
			}
			std::sort(savedMorphs.begin(), savedMorphs.end(), [](const HString& a, const HString& b) { return strcmp(a.c_str(), b.c_str()) < 0; });
			if (gui)
			{
				std::vector<cstr> names;
				for (const auto& n : savedMorphs) names.push_back(n.c_str());
				gui->SetSavedMorphNames(names.empty() ? nullptr : names.data(), (int32)names.size(), chosenMorphs[0].c_str(), chosenMorphs[1].c_str());
			}
		}

		// The file of a morph name: only letters, digits, spaces, - and _ are kept, so the name cannot leave the morph folder
		static bool MorphPingOf(cstr name, OUT char* ping, size_t capacity, OUT char* cleanName, size_t cleanCapacity)
		{
			size_t w = 0;
			for (cstr p = name ? name : ""; *p && w + 1 < cleanCapacity; p++)
			{
				char c = *p;
				bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_';
				if (ok) cleanName[w++] = c;
			}
			while (w > 0 && cleanName[w - 1] == ' ') w--;
			cleanName[w] = 0;
			size_t start = 0;
			while (cleanName[start] == ' ') start++;
			if (start > 0) memmove(cleanName, cleanName + start, w - start + 1);
			if (!cleanName[0]) return false;
			SafeFormat(ping, capacity, "%s/%s%s", MORPH_FOLDER_PING, cleanName, MORPH_EXT);
			return true;
		}

		bool SaveMorphPreset(cstr name, const DollMorphSettings& m)
		{
			char ping[256] = {};
			char clean[64] = {};
			if (!MorphPingOf(name, OUT ping, sizeof(ping), OUT clean, sizeof(clean)))
			{
				SetStatus("Give the morph a name to save it");
				return false;
			}
			try
			{
				char pingDir[256] = {};
				SafeFormat(pingDir, "%s", MORPH_FOLDER_PING);
				WideFilePath sysDir;
				platform.os.installation.ConvertPingPathToSysPath(pingDir, OUT sysDir);
				if (!IO::IsDirectory(sysDir)) IO::CreateDirectoryFolder(sysDir);
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(ping, OUT sysPath);

				OS::SaveSXMLBySysPath(sysPath, false, [&m, clean](Rococo::Sex::SEXML::ISEXMLBuilder& b)
				{
					b.AddDirective("Morph");
					b.AddStringLiteral("Name", clean);
					b.AddAtomicAttribute("WaistNipPct", m.waistNipPercent);
					auto put = [&b](cstr key, float v)
					{
						char buf[32] = {};
						SafeFormat(buf, "%.5f", (double)v);
						b.AddAtomicAttribute(key, buf);
					};
					put("WaistNipAbove", m.waistNipAbove);
					put("WaistNipBelow", m.waistNipBelow);
					put("UpperLegLen", m.upperLegLengthen);
					put("LowerLegLen", m.lowerLegLengthen);
					put("Bulk", m.bulk);
					put("TorsoLen", m.torsoLength);
					put("ArmSize", m.armSize);
					put("HeadSize", m.headSize);
					put("LegSize", m.legSize);
					put("TShape", m.tShape);
					b.CloseDirective();
				});
				SetStatus("Saved morph %s", ping);
				return true;
			}
			catch (IException& ex)
			{
				SetStatus("Could not save morph %s: %s", ping, ex.Message());
				return false;
			}
		}

		// Reads a saved morph. A field that is missing keeps its default, and every field is clamped to its slider's range
		bool LoadMorphPreset(cstr name, OUT DollMorphSettings& m)
		{
			char ping[256] = {};
			char clean[64] = {};
			m = DollMorphSettings();
			if (!MorphPingOf(name, OUT ping, sizeof(ping), OUT clean, sizeof(clean)))
			{
				SetStatus("Give the morph a name to load it");
				return false;
			}
			try
			{
				HairSEXMLResource resource;
				if (!resource.TryLoad(platform, ping))
				{
					SetStatus("No saved morph %s", ping);
					return false;
				}
				std::vector<char> text = resource.Text();
				bool found = false;
				DollMorphSettings read;
				OS::ParseSXMLFromString(ping, text.data(), [&read, &found](const Rococo::Sex::SEXML::ISEXMLDirectiveList& top)
				{
					for (size_t i = 0; i < top.NumberOfDirectives(); i++)
					{
						auto& d = top[i];
						if (!EqI(d.FQName(), "Morph")) continue;
						found = true;
						auto num = [&d](cstr key, float fallback) -> float
						{
							const auto* a = d.FindAttributeByName(key);
							if (!a) return fallback;
							cstr s = AsString(a->Value()).c_str();
							return s && *s ? (float)atof(s) : fallback;
						};
						read.waistNipPercent = (int32)floorf(num("WaistNipPct", (float)read.waistNipPercent) + 0.5f);
						read.waistNipAbove = num("WaistNipAbove", read.waistNipAbove);
						read.waistNipBelow = num("WaistNipBelow", read.waistNipBelow);
						read.upperLegLengthen = num("UpperLegLen", read.upperLegLengthen);
						read.lowerLegLengthen = num("LowerLegLen", read.lowerLegLengthen);
						read.bulk = num("Bulk", read.bulk);
						read.torsoLength = num("TorsoLen", read.torsoLength);
						read.armSize = num("ArmSize", read.armSize);
						read.headSize = num("HeadSize", read.headSize);
						read.legSize = num("LegSize", read.legSize);
						read.tShape = num("TShape", read.tShape);
					}
				});
				if (!found)
				{
					SetStatus("%s has no (Morph ...) directive", ping);
					return false;
				}
				m = ClampMorph(read);
				SetStatus("Loaded morph %s", ping);
				return true;
			}
			catch (IException& ex)
			{
				SetStatus("Could not load morph %s: %s", ping, ex.Message());
				return false;
			}
		}

		static DollMorphSettings ClampMorph(const DollMorphSettings& morph)
		{
			DollMorphSettings c{};
			c.waistNipPercent = clamp(morph.waistNipPercent, 0, 10);
			c.waistNipAbove = clamp(morph.waistNipAbove, 0.02f, 0.30f);
			c.waistNipBelow = clamp(morph.waistNipBelow, 0.02f, 0.30f);
			c.upperLegLengthen = clamp(morph.upperLegLengthen, 0.0f, 0.5f);
			c.lowerLegLengthen = clamp(morph.lowerLegLengthen, 0.0f, 0.5f);
			c.bulk = clamp(morph.bulk, 0.75f, 2.0f);
			c.torsoLength = clamp(morph.torsoLength, 0.75f, 1.25f);
			c.armSize = clamp(morph.armSize, 0.75f, 3.0f);
			c.headSize = clamp(morph.headSize, 1.0f, 1.2f);
			c.legSize = clamp(morph.legSize, 0.8f, 1.5f);
			c.tShape = clamp(morph.tShape, 0.0f, 0.25f);
			return c;
		}

		void RefreshSavedHairLists()
		{
			ListSavedHairStyles(platform, OUT savedHairStyles);
			ListSavedBunSpecs(platform, OUT savedBunSpecs);
			if (gui)
			{
				std::vector<cstr> sNames;
				sNames.reserve(savedHairStyles.size());
				for (const auto& e : savedHairStyles) sNames.push_back(e.fileName.c_str());
				cstr mainH = weaponStage ? weaponStage->FighterHairstyle(0) : config.mainHairstyle.c_str();
				cstr oppH = weaponStage ? weaponStage->FighterHairstyle(1) : config.opponentHairstyle.c_str();
				gui->SetSavedHairStyleNames(sNames.empty() ? nullptr : sNames.data(), (int32)sNames.size(), mainH, oppH);

				std::vector<cstr> bNames;
				bNames.reserve(savedBunSpecs.size());
				for (const auto& b : savedBunSpecs) bNames.push_back(b.c_str());
				gui->SetSavedBunSpecNames(bNames.empty() ? nullptr : bNames.data(), (int32)bNames.size());
			}
			if (selectedHairStyleIdx >= (int32)savedHairStyles.size()) selectedHairStyleIdx = savedHairStyles.empty() ? -1 : 0;
			if (selectedBunSpecIdx >= (int32)savedBunSpecs.size()) selectedBunSpecIdx = savedBunSpecs.empty() ? -1 : 0;
		}      // The scene of the Hair Editor mode: the head alone, bald

		static bool IsGarmentMode(EAnimatrixMode m)
		{
			return m == EAnimatrixMode::ShirtDesign || m == EAnimatrixMode::TrousersDesign || m == EAnimatrixMode::OutfitDesign || m == EAnimatrixMode::TightsDesign || m == EAnimatrixMode::BodywearDesign;
		}

		static int32 GarmentKindIndex(EAnimatrixMode m)
		{
			if (m == EAnimatrixMode::TrousersDesign) return (int32)Apparel::EGarmentStudioKind::Trousers;
			if (m == EAnimatrixMode::OutfitDesign) return (int32)Apparel::EGarmentStudioKind::Outfit;
			if (m == EAnimatrixMode::TightsDesign) return (int32)Apparel::EGarmentStudioKind::Tights;
			if (m == EAnimatrixMode::BodywearDesign) return (int32)Apparel::EGarmentStudioKind::Bodywear;
			return (int32)Apparel::EGarmentStudioKind::Shirt;
		}

		IGarmentStage* ActiveGarmentStage()
		{
			return IsGarmentMode(mode) ? (IGarmentStage*)garmentStages[GarmentKindIndex(mode)] : nullptr;
		}

		AnimatrixConfig config;
		Dolls::IK::WalkSettings presetWalk; // The walk of the preset as it was loaded, to which Reset to preset takes the sliders back
		HString presetPing;
		HString dollOverride;   // The ping path of -doll:, or blank
		HString assetFolderInUse; // The AssetFolder that -assets: stands in for
		HString watchedDoll;    // The doll file whose changes reload the preset: the one the preset names, or the override, even if it failed to load
		HString presets[MAX_PRESETS];
		int32 presetCount = 0;
		HString status;

		int64 frameCount = 0;
		bool isDragging = false;
		bool isDraggingPartingVertex = false;
		static constexpr int32 CLICK_SLOP_PIXELS = 4;   // A press and release that moves no further than this is a click, not a drag
		// A left press in the Shoe Design viewport: a release within CLICK_SLOP_PIXELS of it, that never went further, is a click that picks a shoe triangle
		bool isShoePress = false;
		Vec2i shoePressPos{ 0, 0 };
		int32 shoePressTravel = 0;

		// Shoe Design mesh painter state (view state, synced across all stages via SetPaintedTriangles)
		bool paintMode = false;
		Apparel::EShoePaintFillMode shoePaintFillMode = Apparel::EShoePaintFillMode::Triangle;
		RGBAb paintColour{ 212, 52, 52, 255 };
		std::unordered_map<int32, RGBAb> paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Count];
		bool isLeftPainting = false;
		bool isMiddleErasing = false;

		// The skinning of her face, fetched from the stage once and kept for all the nodes, and for every draw, hover and pick, until the pose can have changed: the stage is updated, the doll or its config reloads or the mode changes.
		// Fetching it for each node copied every bone matrix of her face again and again
		mutable std::vector<Matrix4x4> faceSkin;
		mutable std::vector<int32> faceFolds;
		mutable bool hasFaceSkin = false;

		int32 hotReloads = 0;

		// The turn keys held now, one bit for each of Q and Left, which turn her anticlockwise seen from above, and E and Right, which turn her clockwise
		int32 turnLeftKeys = 0;
		// The keys that move the free camera of the Weapons mode, held: forward W, back S, left A, right D, up the Up arrow and down the Down arrow
		bool freeForwardKey = false;
		bool freeBackKey = false;
		bool freeLeftKey = false;
		bool freeRightKey = false;
		bool freeUpKey = false;
		bool freeDownKey = false;
		bool isShiftHeld = false;
		int32 turnRightKeys = 0;

		// What the platform logs, kept for the status line. The platform's own log draws a translucent grey box up the bottom of the screen, 400 pixels tall, over the view, so the app takes the messages instead
		std::mutex logSync;
		HString pendingLog;
		bool hasPendingLog = false;

		// Character Customization: her face, the mode the toolbar shows, and the node the left button is dragging
		AutoFree<IFaceStudio> faceStudio;
		EAnimatrixMode mode = EAnimatrixMode::Locomotion;

		// The camera and her face's model matrix as the renderer drew the skinned objects of the last frame, captured in RenderObjects.
		// The node handles are drawn from these, so they use the transforms of the frame being rendered, taken at draw time
		bool hasDrawnFaceFrame = false;
		Matrix4x4 drawnWorldToScreen{ Matrix4x4::Identity() };
		Matrix4x4 drawnFaceModel{ Matrix4x4::Identity() };
		bool hasDrawnFaceModel = false;
		Vec3 drawnEye{ 0, 0, 0 };

		// The nodes of her face, the circles drawn on her landmarks: the one under the cursor, and the one the left button drags, its offset as the drag began and how far the mouse has gone since
		Face::FaceNodeIndex hoverNode;
		Face::FaceNodeIndex dragNode;
		float dragStartOffset = 0;
		Vec2 dragMotion{ 0, 0 };
		Vec2i lastCursor{ -1, -1 };
		Vec2i dragCursor{ 0, 0 };     // The cursor at the last node drag event
		bool isExitRequested = false;
	public:
		AnimatrixApp(Platform& _platform, const AnimatrixOptions& _options) : platform(_platform), options(_options)
		{
			// The doll dresser component table, before any ROID is made and before the stages, which add a doll dresser component to the body entity of each doll they make
			Apparel::LinkDollDresserComponents(platform);

			stage = CreateStage(platform);
			weaponStage = CreateWeaponStage(platform);
			clothStage = CreateClothStage(platform);
			shoeStage = CreateShoeStage(platform);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Shirt] = CreateGarmentStage(platform, Apparel::EGarmentStudioKind::Shirt);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Trousers] = CreateGarmentStage(platform, Apparel::EGarmentStudioKind::Trousers);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Outfit] = CreateGarmentStage(platform, Apparel::EGarmentStudioKind::Outfit);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Tights] = CreateGarmentStage(platform, Apparel::EGarmentStudioKind::Tights);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Bodywear] = CreateGarmentStage(platform, Apparel::EGarmentStudioKind::Bodywear);
			poseStage = CreatePoseStage(platform);
			hairStage = CreateHairStage(platform);
			braidStage = CreateBraidStage(platform);
			analysisStage = CreateAnalysisStage(platform);
			gui = CreateAnimatrixGui(platform, *this);

			// The cloth of the Cloth mode is a material of HV's, !textures/hv/materials/hi-rez/fabric.sexml, which is in the cooked assets, as mhost takes it
			if (options.assets.length() > 0)
			{
				WideFilePath wPath;
				Format(wPath, L"%hs", options.assets.c_str());
				platform.os.installation.AddAssetDirectoryOverride(wPath, "!textures/hv/materials/");
			}
			faceStudio = CreateFaceStudio(platform, options.isNullRenderer);
			platform.graphics.gui.SetLogListener(this);
		}

		void Free() override
		{
			platform.graphics.gui.SetLogListener(nullptr);
			delete this;
		}

		// ---- IGuiLogListener: on the thread that logged ----

		void Keep(cstr text)
		{
			std::lock_guard<std::mutex> lock(logSync);
			pendingLog = text;
			hasPendingLog = true;
		}

		void OnLogMessage(cstr text) override
		{
			Keep(text);
			if (options.isSelfTest)
			{
				SelfTestPrintf("  log: %s\n", text);
			}
		}

		void OnFileError(cstr file, cstr message) override
		{
			char line[1024];
			SafeFormat(line, "%s: %s", file, message);
			Keep(line);
			if (options.isSelfTest)
			{
				SelfTestPrintf("  file error: %s\n", line);
			}
		}

		void OnFileErrorsCleared(cstr file) override
		{
			UNUSED(file);
		}

		// ---- IScene, to the platform's scene, with the GR overlay and the log drawn over it ----

		RGBA GetClearColour() const override
		{
			return platform.graphics.scene.GetClearColour();
		}

		void OnGuiResize(Vec2i screenSpan) override
		{
			UNUSED(screenSpan);
		}

		void RenderHairCardOverlay(IGuiRenderContext& g)
		{
			if (mode != EAnimatrixMode::HairEditor) return;
			HairCardOverlay overlay{};
			hairStage->GetCardOverlay(OUT overlay);
			HairPartingOverlay partOverlay{};
			hairStage->GetPartingOverlay(OUT partOverlay);
			if (gui) partOverlay.highlightSide = gui->HoveredPartingGenerateSide(lastCursor);
			bool hasCardOverlay = overlay.hasOutline && overlay.rowCount >= 2;
			bool hasFlowOverlay = partOverlay.isDrawingFlow || partOverlay.flow[0].curveCount >= 2 || partOverlay.flow[1].curveCount >= 2;
			bool hasBunOverlay = partOverlay.bunPickMode != 0 || partOverlay.hasBunCursor || partOverlay.hasSelectedBun;
			bool hasPartOverlay = partOverlay.hasCurve || partOverlay.vertexCount > 0 || partOverlay.hasCursorMarker || hasFlowOverlay || hasBunOverlay;
			if (!hasCardOverlay && !hasPartOverlay) return;

			Matrix4x4 worldToScreen, world, proj;
			Vec4 eye, viewDir;
			platform.graphics.scene.GetCamera(OUT worldToScreen, OUT world, OUT proj, OUT eye, OUT viewDir);
			GuiMetrics metrics{};
			g.Renderer().GetGuiMetrics(metrics);
			if (metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return;

			auto project = [&](cr_vec3 wp, OUT Vec2i& outPt) -> bool
			{
				Vec4 clip = worldToScreen * Vec4{ wp.x, wp.y, wp.z, 1.0f };
				if (!isfinite(clip.w) || clip.w <= 0.001f) return false;
				float nx = clip.x / clip.w;
				float ny = clip.y / clip.w;
				outPt.x = (int32)floorf((nx + 1.0f) * 0.5f * (float)metrics.screenSpan.x);
				outPt.y = (int32)floorf((1.0f - ny) * 0.5f * (float)metrics.screenSpan.y);
				return true;
			};

			const RGBAb borderCol = overlay.isPreview ? RGBAb(96, 224, 255, 235) : RGBAb(255, 212, 64, 240);
			const RGBAb centreCol = overlay.isPreview ? RGBAb(180, 244, 255, 190) : RGBAb(255, 236, 140, 190);

			auto drawStrip = [&](const Vec3* pts, int32 count, RGBAb col, int32 thickness)
			{
				Vec2i prev{};
				bool hasPrev = false;
				for (int32 i = 0; i < count; i++)
				{
					Vec2i cur{};
					if (project(pts[i], OUT cur))
					{
						if (hasPrev) Graphics::DrawLine(g, thickness, prev, cur, col);
						prev = cur;
						hasPrev = true;
					}
					else
					{
						hasPrev = false;
					}
				}
			};

			auto drawCircle = [&](Vec2i centre, float radius, RGBAb col, int32 thickness)
			{
				constexpr int32 SEGS = 16;
				Vec2i prev{ centre.x + (int32)roundf(radius), centre.y };
				for (int32 i = 1; i <= SEGS; i++)
				{
					Radians theta{ 2.0f * PI() * (float)i / (float)SEGS };
					Vec2i next{ centre.x + (int32)roundf(radius * Cos(theta)), centre.y + (int32)roundf(radius * Sin(theta)) };
					Graphics::DrawLine(g, thickness, prev, next, col);
					prev = next;
				}
			};

			if (hasCardOverlay)
			{
				drawStrip(overlay.leftEdge, overlay.rowCount, borderCol, 2);
				drawStrip(overlay.rightEdge, overlay.rowCount, borderCol, 2);
				drawStrip(overlay.centreLine, overlay.rowCount, centreCol, 1);

				// Top (root) and bottom (tip) cap bars
				Vec2i p0{}, p1{};
				if (project(overlay.leftEdge[0], OUT p0) && project(overlay.rightEdge[0], OUT p1))
				{
					Graphics::DrawLine(g, 2, p0, p1, borderCol);
				}
				int32 last = overlay.rowCount - 1;
				if (project(overlay.leftEdge[last], OUT p0) && project(overlay.rightEdge[last], OUT p1))
				{
					Graphics::DrawLine(g, 2, p0, p1, borderCol);
				}

				// Root anchor ring
				Vec2i rootPt{};
				if (project(overlay.rootPos, OUT rootPt))
				{
					drawCircle(rootPt, 6.0f, borderCol, 2);
				}
			}

			if (hasPartOverlay)
			{
				const RGBAb curveCol = partOverlay.isPreview ? RGBAb(110, 255, 160, 235) : RGBAb(64, 240, 224, 245);
				if (partOverlay.sideCombCount >= 2 && partOverlay.highlightSide >= 0)
				{
					const bool rightSide = partOverlay.highlightSide == 1;
					const RGBAb sideCol = rightSide ? RGBAb(255, 168, 32, 255) : RGBAb(255, 64, 220, 255);
					const int32 sideThickness = 2;
					const Vec3* sideDir = rightSide ? partOverlay.sideCombDirRight : partOverlay.sideCombDir;
					Vec2i outer[HairPartingOverlay::SIDE_COMB_PTS] = {};
					bool visible[HairPartingOverlay::SIDE_COMB_PTS] = {};
					constexpr float PROBE = 0.01f;
					for (int32 k = 0; k < partOverlay.sideCombCount && k < HairPartingOverlay::SIDE_COMB_PTS; ++k)
					{
						Vec2i a{}, b{};
						if (!project(partOverlay.sideCombBase[k], OUT a)) continue;
						if (!project(partOverlay.sideCombBase[k] + sideDir[k] * PROBE, OUT b)) continue;
						const float dx = (float)(b.x - a.x);
						const float dy = (float)(b.y - a.y);
						const float len = sqrtf(dx * dx + dy * dy);
						if (len < 0.001f) continue;
						const float stroke = clamp(len, 18.0f, 40.0f);
						outer[k] = Vec2i{ a.x + (int32)roundf(dx * stroke / len), a.y + (int32)roundf(dy * stroke / len) };
						visible[k] = true;
						Graphics::DrawLine(g, sideThickness, a, outer[k], sideCol);
						if (k > 0 && visible[k - 1]) Graphics::DrawLine(g, sideThickness + 1, outer[k - 1], outer[k], sideCol);
					}
					const int32 mid = partOverlay.sideCombCount / 2;
					if (visible[mid])
					{
						cstr sideLabel = rightSide ? "Right" : "Left";
						Graphics::RenderVerticalCentredText(g, sideLabel, sideCol, 16, Vec2i{ outer[mid].x + 6, outer[mid].y - 12 }, nullptr);
					}
				}
				if (partOverlay.hasCurve && partOverlay.curveCount >= 2)
				{
					drawStrip(partOverlay.curvePts, partOverlay.curveCount, curveCol, 3);
				}
				for (int32 i = 0; i < partOverlay.vertexCount; i++)
				{
					Vec2i vp{};
					if (!project(partOverlay.vertices[i], OUT vp)) continue;
					bool active = (i == partOverlay.selectedVertex || i == partOverlay.hoveredVertex);
					bool isEnd = (i == 0 || i == partOverlay.vertexCount - 1);
					RGBAb vCol = active ? RGBAb(255, 224, 64, 255) : (isEnd ? RGBAb(255, 255, 255, 245) : curveCol);
					drawCircle(vp, active ? 7.5f : (isEnd ? 6.5f : 5.5f), vCol, active ? 3 : 2);
				}
				const RGBAb sideFlowCol[2] = { RGBAb(255, 64, 220, 250), RGBAb(255, 168, 32, 250) };
				if (partOverlay.isMirrored && partOverlay.mirrorCurveCount >= 2)
				{
					const RGBAb mirrorCol = RGBAb(150, 200, 255, 220);
					drawStrip(partOverlay.mirrorCurvePts, partOverlay.mirrorCurveCount, mirrorCol, 2);
					for (int32 i = 0; i < partOverlay.mirrorVertexCount; i++)
					{
						Vec2i vp{};
						if (!project(partOverlay.mirrorVertices[i], OUT vp)) continue;
						drawCircle(vp, 4.5f, mirrorCol, 1);
					}
					for (int32 s = 0; s < 2; ++s)
					{
						const auto& mf = partOverlay.isDrawingFlow && partOverlay.drawingFlowSide == s ? partOverlay.mirrorDraftFlow : partOverlay.mirrorFlow[s];
						if (mf.curvePts && mf.curveCount >= 2) drawStrip(mf.curvePts, mf.curveCount, sideFlowCol[s], 1);
						if (mf.vertices && mf.vertexCount > 0)
						{
							for (int32 i = 0; i < mf.vertexCount; ++i)
							{
								Vec2i vp{};
								if (project(mf.vertices[i], OUT vp)) drawCircle(vp, 3.5f, sideFlowCol[s], 1);
							}
						}
					}
				}
				for (int32 s = 0; s < 2; ++s)
				{
					if (partOverlay.isDrawingFlow && partOverlay.drawingFlowSide == s) continue;
					const auto& fc = partOverlay.flow[s];
					if (fc.curvePts && fc.curveCount >= 2)
					{
						drawStrip(fc.curvePts, fc.curveCount, sideFlowCol[s], 2);
					}
					if (fc.vertices && fc.vertexCount > 0)
					{
						for (int32 i = 0; i < fc.vertexCount; ++i)
						{
							Vec2i vp{};
							if (!project(fc.vertices[i], OUT vp)) continue;
							bool active = (partOverlay.selectedFlowSide == s && partOverlay.selectedFlowVertex == i)
								|| (partOverlay.hoveredFlowSide == s && partOverlay.hoveredFlowVertex == i);
							bool isEnd = (i == 0 || i == fc.vertexCount - 1);
							RGBAb vCol = active ? RGBAb(255, 224, 64, 255) : (isEnd ? RGBAb(255, 255, 255, 245) : sideFlowCol[s]);
							drawCircle(vp, active ? 7.0f : (isEnd ? 6.0f : 5.0f), vCol, active ? 3 : 2);
						}
					}
				}
				if (partOverlay.isDrawingFlow && partOverlay.drawingFlowSide >= 0 && partOverlay.drawingFlowSide <= 1)
				{
					const RGBAb col = sideFlowCol[partOverlay.drawingFlowSide];
					const auto& df = partOverlay.draftFlow;
					if (df.curvePts && df.curveCount >= 2)
					{
						drawStrip(df.curvePts, df.curveCount, col, 3);
					}
					if (df.vertices && df.vertexCount > 0)
					{
						for (int32 i = 0; i < df.vertexCount; ++i)
						{
							Vec2i vp{};
							if (!project(df.vertices[i], OUT vp)) continue;
							drawCircle(vp, i == 0 ? 6.5f : 5.5f, i == 0 ? RGBAb(255, 255, 255, 250) : col, 2);
						}
					}
					if (partOverlay.hasFlowPreviewPt)
					{
						Vec2i cp{};
						if (project(partOverlay.flowPreviewPt, OUT cp))
						{
							RGBAb pCol = partOverlay.flowPreviewOnHead ? RGBAb(96, 255, 128, 250) : RGBAb(140, 210, 255, 250);
							drawCircle(cp, 6.5f, pCol, 2);
						}
					}
				}
				if (partOverlay.hasSelectedBun)
				{
					Vec2i bp{};
					if (project(partOverlay.selectedBunPos, OUT bp))
					{
						drawCircle(bp, 8.0f, RGBAb(255, 224, 64, 240), 2);
					}
					if (partOverlay.hasBunAxis)
					{
						const RGBAb axisCol = RGBAb(255, 120, 255, 235);
						Vec2i ring[HairPartingOverlay::BUN_RING_PTS + 1] = {};
						bool ok[HairPartingOverlay::BUN_RING_PTS + 1] = {};
						int32 n = min(partOverlay.bunRingCount, HairPartingOverlay::BUN_RING_PTS);
						for (int32 i = 0; i < n; i++) ok[i] = project(partOverlay.bunRing[i], OUT ring[i]);
						if (n > 0)
						{
							ring[n] = ring[0];
							ok[n] = ok[0];
						}
						for (int32 i = 0; i < n; i++)
						{
							if (ok[i] && ok[i + 1]) Graphics::DrawLine(g, 2, ring[i], ring[i + 1], axisCol);
						}
						Vec2i a0{}, a1{};
						if (project(partOverlay.bunAxisBase, OUT a0) && project(partOverlay.bunAxisTip, OUT a1))
						{
							Graphics::DrawLine(g, 2, a0, a1, axisCol);
							drawCircle(a1, 3.5f, axisCol, 2);
						}
					}
				}
				if (partOverlay.hasBunCursor)
				{
					Vec2i bp{};
					if (project(partOverlay.bunCursorPos, OUT bp))
					{
						drawCircle(bp, 8.0f, RGBAb(96, 255, 128, 250), 2);
					}
				}
				if (partOverlay.hasCursorMarker)
				{
					Vec2i cp{};
					if (project(partOverlay.cursorPos, OUT cp))
					{
						RGBAb cCol = partOverlay.cursorValid ? RGBAb(96, 255, 128, 250) : RGBAb(255, 72, 72, 250);
						drawCircle(cp, 7.0f, cCol, 2);
						if (!partOverlay.cursorValid)
						{
							Graphics::DrawLine(g, 2, Vec2i{ cp.x - 5, cp.y - 5 }, Vec2i{ cp.x + 5, cp.y + 5 }, cCol);
							Graphics::DrawLine(g, 2, Vec2i{ cp.x + 5, cp.y - 5 }, Vec2i{ cp.x - 5, cp.y + 5 }, cCol);
						}
					}
				}
			}
		}

		void RenderPartingHint(IGuiRenderContext& g)
		{
			if (mode != EAnimatrixMode::HairEditor || !hairStage) return;
			HairPartingOverlay overlay{};
			hairStage->GetPartingOverlay(OUT overlay);
			if (!overlay.isPreview && !overlay.isDrawingFlow && overlay.bunPickMode == 0 && (overlay.vertexCount == 0 || hairStage->IsPlantingCard())) return;

			GuiMetrics metrics{};
			g.Renderer().GetGuiMetrics(metrics);
			if (metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return;
			GuiRect view{ 0, 0, metrics.screenSpan.x, metrics.screenSpan.y };
			if (platform.graphics.GR.IsVisible() && gui) view = gui->HairViewRect(metrics.screenSpan);
			view.left = max(0, view.left);
			view.top = max(0, view.top);
			view.right = min(metrics.screenSpan.x, view.right);
			view.bottom = min(metrics.screenSpan.y, view.bottom);

			constexpr int32 MARGIN = 10;
			constexpr int32 PADDING = 8;
			constexpr int32 FONT = 16;
			int32 available = view.right - view.left - 2 * MARGIN;
			if (available <= 2 * PADDING || view.bottom - view.top <= 2 * (MARGIN + PADDING)) return;
			int32 boxWidth = min(620, available);
			int32 textWidth = boxWidth - 2 * PADDING;

			const RGBAb titleColour(255, 168, 24, 255);
			const RGBAb textColour(235, 235, 245, 255);
			const RGBAb errorColour(255, 120, 120, 255);
			cstr title = "Edit parting";
			struct Message { cstr text; RGBAb colour; };
			std::vector<Message> messages;
			if (overlay.bunPickMode != 0)
			{
				title = overlay.bunPickMode == 1 ? "New hair bun" : "Move hair bun";
				messages.push_back({ "Left-click anywhere on the head to attach the bun. Its flat base aligns automatically to the head surface.", textColour });
				messages.push_back({ "Esc: cancel. Right-drag: turn the view.", RGBAb(255, 190, 120, 255) });
			}
			else if (overlay.isDrawingFlow)
			{
				bool rightSide = overlay.drawingFlowSide == 1;
				title = rightSide ? "Draw Right flow spline" : "Draw Left flow spline";
				if (overlay.draftFlow.vertexCount == 0)
				{
					messages.push_back({ "Left-click to place the start point on the parting curve.", textColour });
				}
				else
				{
					messages.push_back({ "Left-click to add points along the hair path. Green cursor sits on the head; blue cursor sits in mid-air facing the camera.", textColour });
					messages.push_back({ "Enter: finish spline (marks side stale, no cards built yet). Backspace: undo last point. Esc: cancel.", RGBAb(255, 190, 120, 255) });
				}
			}
			else if (overlay.isPreview)
			{
				if (overlay.vertexCount == 0)
				{
					title = "New parting - step 1 of 2";
					messages.push_back({ "Left-click a green circle on the scalp to set the start of the parting curve.", textColour });
				}
				else
				{
					title = "New parting - step 2 of 2";
					messages.push_back({ "Left-click a green circle on the scalp to finish the parting curve. No hair cards are generated yet.", textColour });
				}
				if (overlay.hasCursorMarker && !overlay.cursorValid)
				{
					messages.push_back({ "Red cursor: below the allowed scalp area. Move above eye/ear level on the front and sides, or above the nape hairline at the back.", errorColour });
				}
				else if (!overlay.hasCursorMarker)
				{
					messages.push_back({ "Move the cursor onto the scalp. At the back of the head, partings are allowed down to the nape hairline.", textColour });
				}
				else if (overlay.vertexCount > 0 && overlay.cursorTooClose)
				{
					messages.push_back({ "End point is too close to the start point. Choose a point at least 1.5 cm away.", errorColour });
				}
			}
			else if (overlay.selectedFlowSide >= 0 && overlay.selectedFlowVertex >= 0)
			{
				title = overlay.selectedFlowSide == 1 ? "Edit Right flow - dragging point" : "Edit Left flow - dragging point";
				if (overlay.selectedFlowVertex == 0)
					messages.push_back({ "Drag along the parting curve to slide the flow start point. Release the left button to place it.", textColour });
				else
					messages.push_back({ "Drag on the head surface or in mid-air (camera plane). Release the left button to place it. That side is marked stale until Generate.", textColour });
			}
			else if (overlay.selectedVertex >= 0)
			{
				title = "Edit parting - dragging vertex";
				messages.push_back({ "Move the mouse over the scalp and release the left button to place the vertex. Existing cards on both sides will be marked stale until you press that side's Generate.", textColour });
				if (overlay.dragRejection == 1)
					messages.push_back({ "Cannot move here: below the allowed scalp area. Move above eye/ear level on the front and sides, or above the nape hairline at the back.", errorColour });
				else if (overlay.dragRejection == 2)
					messages.push_back({ "The cursor is not on the head. Move back onto the scalp to keep moving the vertex.", errorColour });
				else if (overlay.dragRejection == 3)
					messages.push_back({ "A mirrored parting must stay entirely on its own side of the head's centre line.", errorColour });
			}
			else
			{
				messages.push_back({ "Left-drag a parting vertex or flow spline point to reshape it.", textColour });
				messages.push_back({ "Use Flow / No flow under Left or Right to guide hair direction, Gather (0-100%) to converge onto the guide end, and Generate to build cards.", textColour });
				messages.push_back({ "Hover a side's Generate button to show that side: Left is pink, Right is orange.", RGBAb(255, 190, 120, 255) });
			}
			cstr footer = "Right-drag: turn the view.";
			if (overlay.isDrawingFlow) footer = "Right-drag: turn the view. Enter: finish. Backspace: undo. Esc: cancel.";
			else if (overlay.isPreview) footer = "Right-drag: turn the view. Esc: cancel this parting.";
			messages.push_back({ footer, textColour });

			struct MeasureJob : Fonts::IDrawTextJob
			{
				cstr text = "";
				void OnDraw(Fonts::IGlyphBuilder& builder) override
				{
					builder.SetFontIndex(0);
					builder.SetFontHeight(16);
					builder.SetShadow(false);
					for (cstr c = text; *c; ++c)
					{
						GuiRectf glyph{};
						builder.AppendChar(*c, glyph);
					}
				}
			};
			auto measure = [&](cstr text) -> Vec2i
			{
				MeasureJob job;
				job.text = text;
				return g.EvalSpan(Vec2i{ 0, 0 }, job);
			};

			struct Line { char text[192] = {}; RGBAb colour; };
			std::vector<Line> lines;
			auto addWrapped = [&](cstr text, RGBAb colour)
			{
				cstr p = text;
				while (*p)
				{
					while (*p == ' ') ++p;
					if (!*p) break;
					Line line;
					line.colour = colour;
					size_t len = 0;
					while (*p)
					{
						size_t word = 0;
						while (p[word] && p[word] != ' ') ++word;
						size_t gap = len > 0 ? 1 : 0;
						if (len + gap + word >= sizeof(line.text))
						{
							if (len == 0)
							{
								len = sizeof(line.text) - 1;
								memcpy(line.text, p, len);
								line.text[len] = 0;
								p += len;
							}
							break;
						}
						char candidate[192] = {};
						memcpy(candidate, line.text, len);
						if (gap) candidate[len] = ' ';
						memcpy(candidate + len + gap, p, word);
						size_t candidateLen = len + gap + word;
						candidate[candidateLen] = 0;
						if (len > 0 && measure(candidate).x > textWidth) break;
						if (len == 0 && measure(candidate).x > textWidth)
						{
							// A single word wider than a very narrow viewport is split to keep it inside the box.
							size_t part = word;
							while (part > 1)
							{
								candidate[--part] = 0;
								if (measure(candidate).x <= textWidth) break;
							}
							memcpy(line.text, candidate, part + 1);
							len = part;
							p += part;
							break;
						}
						memcpy(line.text, candidate, candidateLen + 1);
						len = candidateLen;
						p += word;
						while (*p == ' ') ++p;
					}
					lines.push_back(line);
				}
			};
			addWrapped(title, titleColour);
			for (const auto& message : messages) addWrapped(message.text, message.colour);

			int32 lineHeight = max(FONT, (int32)measure("Ag").y) + 3;
			int32 maxLines = (view.bottom - view.top - 2 * (MARGIN + PADDING)) / lineHeight;
			if (maxLines <= 0) return;
			int32 count = min((int32)lines.size(), maxLines);
			int32 boxHeight = count * lineHeight + 2 * PADDING;
			int32 left = view.left + (view.right - view.left - boxWidth) / 2;
			int32 top = view.bottom - MARGIN - boxHeight;
			GuiRect box{ left, top, left + boxWidth, top + boxHeight };
			const RGBAb back(0, 0, 24, 240);
			const RGBAb edge(160, 160, 176, 255);
			Graphics::DrawRectangle(g, box, back, back);
			Graphics::DrawBorderAround(g, box, Vec2i{ 1, 1 }, edge, edge);
			for (int32 i = 0; i < count; ++i)
			{
				Graphics::RenderVerticalCentredText(g, lines[(size_t)i].text, lines[(size_t)i].colour,
					FONT, Vec2i{ left + PADDING, top + PADDING + i * lineHeight + lineHeight / 2 }, &box);
			}
		}

		void RenderGui(IGuiRenderContext& g) override
		{
			RenderFaceNodes(g); // Before the panel, which covers a node behind it
			RenderHairCardOverlay(g);
			RenderPartingHint(g);
			RenderCombatBubbles(g);
			RenderAnalysisOverlay(g);

			if (platform.graphics.GR.IsVisible())
			{
				// The panel docks to the right of the screen, as tall as it, so it follows the window as it resizes
				GuiMetrics metrics;
				g.Renderer().GetGuiMetrics(metrics);
				gui->Layout(metrics.screenSpan);

				{
					// The preview is part of the Hair Card panel, so dropdowns, hints and menus drawn later cover it
					HairPreviewCallback callback{ *this };
					struct Registration
					{
						IAnimatrixGui& target;
						~Registration() { target.SetHairPreviewRenderer(nullptr); }
					} registration{ *gui };
					gui->SetHairPreviewRenderer((mode == EAnimatrixMode::HairEditor || mode == EAnimatrixMode::BraidEditor) ? &callback : nullptr);
					platform.graphics.GR_Custodian.Render(g, platform.graphics.GR);
				}
				gui->DrawLockedClothing(g); // Over GR: the clothing rows the design screen on show locks are dimmed

			}

			RenderPerformance(g);

			// No platform.graphics.gui.RenderLog: the app is the log listener, and the messages show in the status line of the panel
		}

		void GetCamera(Matrix4x4& worldToScreen, Matrix4x4& world, Matrix4x4& proj, Vec4& eye, Vec4& viewDir) override
		{
			platform.graphics.scene.GetCamera(worldToScreen, world, proj, eye, viewDir);
		}

		ID_CUBE_TEXTURE GetEnvironmentMap() const override
		{
			return platform.graphics.scene.GetEnvironmentMap();
		}

		ID_CUBE_TEXTURE GetSkyboxCubeId() const override
		{
			return platform.graphics.scene.GetSkyboxCubeId();
		}

		void RenderObjects(IRenderContext& rc, EShadowCasterFilter filter) override
		{
			float replayStrength = -1.0f;
			if (mode == EAnimatrixMode::Analysis) replayStrength = clamp(config.clothing.armour.buttons.shadowStrength, 0.0f, 1.0f);
			BindButtonContactShadows(platform, filter == EShadowCasterFilter::UnskinnedCastersOnly, replayStrength);
			if (filter == EShadowCasterFilter::SkinnedCastersOnly && mode == EAnimatrixMode::Face)
			{
				Matrix4x4 worldToCamera{ Matrix4x4::Identity() }, proj{ Matrix4x4::Identity() };
				Vec4 eye{ 0, 0, 0, 0 }, viewDir{ 0, 0, 0, 0 };
				platform.graphics.scene.GetCamera(drawnWorldToScreen, worldToCamera, proj, eye, viewDir);
				drawnEye = Vec3{ eye.x, eye.y, eye.z };
				hasDrawnFaceModel = stage->TryGetFaceViewModelMatrix(drawnFaceModel);
				hasDrawnFaceFrame = true;
			}
			platform.graphics.scene.RenderObjects(rc, filter);
			if (mode == EAnimatrixMode::BraidEditor && braidStage && braidStage->IsActive() && filter == EShadowCasterFilter::UnskinnedCastersOnly)
			{
				braidStage->DrawFibres();
			}
		}

		Lights GetLights() const override
		{
			return platform.graphics.scene.GetLights();
		}

		void RenderShadowPass(const DepthRenderData& drd, IRenderContext& rc, EShadowCasterFilter filter) override
		{
			platform.graphics.scene.RenderShadowPass(drd, rc, filter);
		}

		// ---- Presets ----

		void ScanPresets()
		{
			presetCount = 0;

			WideFilePath folder;
			platform.os.installation.ConvertPingPathToSysPath(PRESET_FOLDER, folder);

			struct : IEventCallback<IO::FileItemData>
			{
				AnimatrixApp* app;
				void OnEvent(IO::FileItemData& item) override
				{
					if (item.isDirectory) return;

					U8FilePath u8;
					Assign(u8, item.itemRelContainer);
					if (!EndsWith(u8, ".sexml") || strstr(u8, ".hotreload.") != nullptr) return;

					if (app->presetCount < MAX_PRESETS)
					{
						char ping[U8FilePath::CAPACITY + 16];
						SafeFormat(ping, "%s%s", PRESET_FOLDER, u8.buf);
						app->presets[app->presetCount++] = ping;
					}
				}
			} onFile;
			onFile.app = this;

			try
			{
				IO::ForEachFileInDirectory(folder, onFile, false);
			}
			catch (IException& ex)
			{
				platform.graphics.gui.LogMessage("Animatrix: could not list %s: %s", PRESET_FOLDER, ex.Message());
			}

			// Sorted by name, so next and previous go in a known order
			for (int32 i = 1; i < presetCount; i++)
			{
				for (int32 j = i; j > 0 && strcmp(presets[j - 1].c_str(), presets[j].c_str()) > 0; j--)
				{
					HString t = presets[j];
					presets[j] = presets[j - 1];
					presets[j - 1] = t;
				}
			}
		}

		int32 PresetIndex() const
		{
			for (int32 i = 0; i < presetCount; i++)
			{
				if (platform.os.installation.DoPingsMatch(presets[i], presetPing)) return i;
			}
			return -1;
		}

		// The doll's textures come from the cooked assets, as HV and mhost take them: -assets:<dir> stands in for the folder the doll file names, before the stage loads the textures
		void UseAssets(const AnimatrixConfig& c)
		{
			if (options.assets.length() == 0 || c.doll.assetFolder.length() == 0 || Eq(c.doll.assetFolder, assetFolderInUse))
			{
				return;
			}

			WideFilePath wPath;
			Format(wPath, L"%hs", options.assets.c_str());
			platform.os.installation.AddAssetDirectoryOverride(wPath, c.doll.assetFolder.c_str());
			assetFolderInUse = c.doll.assetFolder;
		}

		// A ping path as it is, else the name of a doll file in the doll folder: marysue is !animatrix/dolls/marysue.doll.sexml
		static void ToDollPing(cstr name, char* ping, size_t capacity)
		{
			if (name == nullptr || *name == 0)
			{
				*ping = 0;
			}
			else if (*name == '!' || *name == '#')
			{
				SafeFormat(ping, capacity, "%s", name);
			}
			else
			{
				SafeFormat(ping, capacity, "%s%s%s", DOLL_FOLDER, name, EndsWith(name, ".sexml") ? "" : ".doll.sexml");
			}
		}

		static void ToPresetPing(cstr name, char* ping, size_t capacity)
		{
			if (name == nullptr || *name == 0)
			{
				SafeFormat(ping, capacity, "%s", DEFAULT_PRESET);
			}
			else if (*name == '!' || *name == '#')
			{
				SafeFormat(ping, capacity, "%s", name);
			}
			else
			{
				SafeFormat(ping, capacity, "%s%s%s", PRESET_FOLDER, name, EndsWith(name, ".sexml") ? "" : ".sexml");
			}
		}

		void SetStatus(cstr format, ...)
		{
			char text[1024];
			va_list args;
			va_start(args, format);
			SafeVFormat(text, sizeof text, format, args);
			va_end(args);
			status = text;
		}

		// Loads the preset. An error throws, except during an automatic hot reload, which returns false with the status saying what went wrong and where
		bool TryLoad(cstr pingPath, AnimatrixConfig& target, bool isHotReload = false)
		{
			if (dollOverride.length() > 0)
			{
				watchedDoll = dollOverride;
			}

			try
			{
				LoadConfig(platform.os.installation, pingPath, target, dollOverride.length() > 0 ? dollOverride.c_str() : nullptr);
				watchedDoll = target.dollFile;
				return true;
			}
			catch (Sex::ParseException& ex)
			{
				SetStatus("%s line %d pos %d: %s", pingPath, ex.Start().y, ex.Start().x, ex.Message());
				if (!isHotReload) Throw(ex.ErrorCode(), "%s", status.c_str());
			}
			catch (IException& ex)
			{
				// A doll file that fails to load is still the one to watch, so that fixing and saving it reloads the preset
				if (target.dollFile.length() > 0)
				{
					watchedDoll = target.dollFile;
				}
				SetStatus("%s: %s", pingPath, ex.Message());
				if (!isHotReload) Throw(ex.ErrorCode(), "%s", status.c_str());
			}
			return false;
		}

		bool SwitchPreset(cstr pingPath)
		{
			AnimatrixConfig loaded;
			if (!TryLoad(pingPath, loaded))
			{
				return false;
			}

			presetPing = pingPath;
			config = loaded;
			ApplyClothingGloss();
			presetWalk = config.walk;
			UseAssets(config);
			BuildStage();
			ReportDollError("Loaded");
			return true;
		}

		void ReportDollError(cstr verb)
		{
			if (*stage->DollError())
			{
				SetStatus("%s %s, but %s", verb, presetPing.c_str(), stage->DollError());
			}
			else
			{
				StageTelemetry t;
				stage->GetTelemetry(t);

				if (t.untexturedSections == 0)
				{
					SetStatus("%s %s", verb, presetPing.c_str());
				}
				else if (options.assets.length() == 0)
				{
					SetStatus("%s %s. The doll is untextured (%d sections show flat colour) because its textures are cooked assets and no -assets: folder was given. Start with -assets:<the assets-cooked folder> to see her textured", verb, presetPing.c_str(), t.untexturedSections);
				}
				else
				{
					SetStatus("%s %s. The doll is untextured (%d sections show flat colour) because -assets:%s does not hold the texture files her doll file names. Check that it is the assets-cooked folder", verb, presetPing.c_str(), t.untexturedSections, options.assets.c_str());
				}
			}
		}

		void ReloadPreset(cstr why, bool isHotReload = false)
		{
			HotReloadDollScope hotReload(isHotReload);
			AnimatrixConfig loaded;
			if (!TryLoad(presetPing, loaded, isHotReload))
			{
				return;
			}

			config = loaded;
			ApplyClothingGloss();
			presetWalk = config.walk;
			UseAssets(config);
			// The weapon stage's bodies are let go first, as the track's stage cannot fold the doll's skin while any body is bound to it
			bool wasWeapons = weaponStage->IsActive();
			weaponStage->Deactivate();
			bool isRebuilt = stage->Apply(config);
			if (isRebuilt) OnDollBuilt();
			weaponStage->Build(config);
			if (wasWeapons) weaponStage->Activate();
				RefreshSavedHairLists();
			clothStage->Build(config);
			if (mode == EAnimatrixMode::Cloth) clothStage->Activate(); // The track's stage may have taken the scene back as it rebuilt
			if (mode == EAnimatrixMode::ShoeDesign) shoeStage->Activate();
			shoeStage->Build(config);
			if (mode == EAnimatrixMode::ShoeDesign) shoeStage->Activate();
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->Build(config);
			if (auto* gs = ActiveGarmentStage()) gs->Activate();
			poseStage->Build(config);
			if (mode == EAnimatrixMode::KeyFramePose) poseStage->Activate();
			hairStage->Build(config);
			if (mode == EAnimatrixMode::HairEditor) hairStage->Activate();
			braidStage->Build(config);
			if (mode == EAnimatrixMode::BraidEditor) braidStage->Activate();
			analysisStage->Build(config);
			if (mode == EAnimatrixMode::Analysis) analysisStage->Activate();
			RefreshSavedHairLists();
			RefreshSavedMorphs();
			RefreshSavedCombatLogs();
			char verb[128];
			SafeFormat(verb, "%s: %s", why, isRebuilt ? "stage rebuilt from" : "walk applied live from");
			ReportDollError(verb);
		}

		void CyclePreset(int32 delta)
		{
			ScanPresets();
			if (presetCount == 0)
			{
				SetStatus("No presets in %s", PRESET_FOLDER);
				return;
			}

			int32 index = PresetIndex();
			index = index < 0 ? 0 : (index + delta + presetCount) % presetCount;
			SwitchPreset(presets[index]);
		}

		// The live state of the stage, as a config, so a save keeps what the buttons changed
		void CaptureLiveState(AnimatrixConfig& live) const
		{
			live = config;
			live.playback.speed = stage->TargetSpeed();
			live.playback.timeScale = stage->TimeScale();

			StageTelemetry t;
			stage->GetTelemetry(t);
			live.display.bodyTransparency = t.bodyTransparency;
			live.display.showBones = t.showBones;
			live.stage.camera = t.camera;
			live.stage.viewYaw = t.viewYaw;
			live.stage.stepsEnabled = t.stepsEnabled;

			WalkSettings walk;
			if (stage->TryGetLiveWalkSettings(walk))
			{
				live.walk = walk;
			}

			StageTelemetry clothingTelemetry{};
			stage->GetTelemetry(clothingTelemetry);
			live.clothing.shirt = clothingTelemetry.shirt.gloss;
			live.clothing.trousers = clothingTelemetry.trousers.gloss;
			live.clothing.sole = clothingTelemetry.soles.soleGloss;
			live.clothing.upper = clothingTelemetry.soles.upperGloss;
			live.clothing.upperStyle = clothingTelemetry.soles.upperStyle;
			live.clothing.bootHeight = clothingTelemetry.soles.bootHeight;
			live.clothing.heelSlope = clothingTelemetry.soles.heelSlope;
			live.clothing.wellingtonToeCap = clothingTelemetry.soles.wellingtonToeCap;
			live.clothing.wellingtonToeCapThickness = clothingTelemetry.soles.wellingtonToeCapThickness;
			live.clothing.shirtFront = clothingTelemetry.shirt.front;
			live.clothing.shirtBoning = clothingTelemetry.shirt.boning;
			live.clothing.shirtBoningStiffness = clothingTelemetry.shirt.boningStiffness;
			live.clothing.shirtSeamDepth = clothingTelemetry.shirt.seamDepth;
			live.clothing.trouserBoningSeams = clothingTelemetry.trousers.boningSeams;
			live.clothing.trouserBoningPockets = clothingTelemetry.trousers.boningPockets;
			live.clothing.cloth = clothStage->ClothGloss();
		}

		// Saves beside the preset as <name>.saved.sexml, so the commented presets are never overwritten

		// Applies the clothing gloss of a loaded config to the shirt, trousers and shoes of every stage, and to the hanging cloth
		void ApplyClothingGloss()
		{
			StageTelemetry t{};
			stage->GetTelemetry(t);
			ShirtSettings shirt = t.shirt;
			shirt.gloss = config.clothing.shirt;
			if (config.clothing.hasShirtFront) shirt.front = config.clothing.shirtFront;
			if (config.clothing.hasShirtBoning) shirt.boning = config.clothing.shirtBoning;
			if (config.clothing.hasShirtBoningStiffness) shirt.boningStiffness = clamp(config.clothing.shirtBoningStiffness, 0.0f, 1.0f);
			if (config.clothing.hasShirtSeamDepth) shirt.seamDepth = clamp(config.clothing.shirtSeamDepth, 0.0f, 0.006f);
			stage->SetShirtSettings(shirt, false);
			weaponStage->SetShirtSettings(shirt, false);
			clothStage->SetShirtSettings(shirt, false);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetShirtSettings(shirt);
			TrousersSettings trousers = t.trousers;
			trousers.gloss = config.clothing.trousers;
			if (config.clothing.hasTrouserBoningSeams) trousers.boningSeams = config.clothing.trouserBoningSeams;
			if (config.clothing.hasTrouserBoningPockets) trousers.boningPockets = config.clothing.trouserBoningPockets;
			stage->SetTrousersSettings(trousers, false);
			weaponStage->SetTrousersSettings(trousers, false);
			clothStage->SetTrousersSettings(trousers, false);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetTrousersSettings(trousers);
			ShoeSettings soles = t.soles;
			soles.soleGloss = config.clothing.sole;
			soles.upperGloss = config.clothing.upper;
			if (config.clothing.hasUpperStyle) soles.upperStyle = config.clothing.upperStyle;
			if (config.clothing.hasBootHeight) soles.bootHeight = config.clothing.bootHeight;
			if (config.clothing.hasHeelSlope) soles.heelSlope = config.clothing.heelSlope;
			if (config.clothing.hasWellingtonToeCap) soles.wellingtonToeCap = config.clothing.wellingtonToeCap;
			if (config.clothing.hasWellingtonToeCapThickness) soles.wellingtonToeCapThickness = config.clothing.wellingtonToeCapThickness;
			stage->SetSolesSettings(soles);
			weaponStage->SetSolesSettings(soles);
			clothStage->SetSolesSettings(soles);
			shoeStage->SetSolesSettings(soles);
			TightsSettings tights = t.tights;
			if (config.clothing.hasTightsSheerness) tights.sheerness = config.clothing.tightsSheerness;
			if (config.clothing.hasTightsGloss) tights.gloss = config.clothing.tightsGloss;
			if (config.clothing.hasTightsBandHeightMm) tights.waistBandHeightMm = config.clothing.tightsBandHeightMm;
			if (config.clothing.hasTightsBandThicknessMm) tights.waistBandThicknessMm = config.clothing.tightsBandThicknessMm;
			stage->SetTightsSettings(tights, false);
			weaponStage->SetTightsSettings(tights, false);
			clothStage->SetTightsSettings(tights, false);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetTightsSettings(tights);

			BodywearSettings bodywear = t.bodywear;
			if (config.clothing.hasBodywearStyle) bodywear.style = config.clothing.bodywearStyle;
			if (config.clothing.hasBodywearSheerness) bodywear.sheerness = config.clothing.bodywearSheerness;
			if (config.clothing.hasBodywearGloss) bodywear.gloss = config.clothing.bodywearGloss;
			if (config.clothing.hasBodywearVCutAngle) bodywear.vCutAngleDegrees = config.clothing.bodywearVCutAngleDegrees;
			if (config.clothing.hasBodywearBriefHeight) bodywear.briefHeight = config.clothing.bodywearBriefHeight;
			if (config.clothing.hasBodywearBackCurve) bodywear.backCurve = config.clothing.bodywearBackCurve;
			if (config.clothing.hasBodywearCupRadius) bodywear.cupRadius = clamp(config.clothing.bodywearCupRadius, 0.1f, 0.35f);
			if (config.clothing.hasBodywearMeshTop) bodywear.swimsuitMeshTop = config.clothing.bodywearMeshTop;
			if (config.clothing.hasBodywearMeshTopSheerness) bodywear.meshTopSheerness = clamp(config.clothing.bodywearMeshTopSheerness, 0.0f, 1.0f);
			if (config.clothing.hasBodywearMeshTopColour) bodywear.meshTopColour = config.clothing.bodywearMeshTopColour;
			if (config.clothing.hasBodywearMeshCollarColour) bodywear.meshCollarColour = config.clothing.bodywearMeshCollarColour;
			if (config.clothing.hasBodywearMeshCollarSheerness) bodywear.meshCollarSheerness = clamp(config.clothing.bodywearMeshCollarSheerness, 0.0f, 1.0f);
			if (config.clothing.hasBodywearMeshCollarHeightMm) bodywear.meshCollarHeightMm = clamp(config.clothing.bodywearMeshCollarHeightMm, 10.0f, 30.0f);
			if (config.clothing.hasBodywearLeotardSleeve) bodywear.leotardSleeve = config.clothing.bodywearLeotardSleeve;
			if (config.clothing.hasBodywearMeshBodysuit) bodywear.leotardMeshBodysuit = config.clothing.bodywearMeshBodysuit;
			if (config.clothing.hasBodywearMeshBodysuitSleeves) bodywear.meshBodysuitSleeves = config.clothing.bodywearMeshBodysuitSleeves;
			else if (config.clothing.hasBodywearMeshBodysuit) bodywear.meshBodysuitSleeves = Apparel::EMeshBodysuitSleeves::Sleeved; // Older files covered the whole arms
			meshBodysuitColourChosen[0] = config.clothing.hasBodywearMeshBodysuitColour;
			if (config.clothing.hasBodywearMeshBodysuitColour) bodywear.meshBodysuitColour = config.clothing.bodywearMeshBodysuitColour;
			EnsureNeckSkinSampled();
			if (!config.clothing.hasBodywearMeshBodysuitColour && hasSampledNeckSkin)
			{
				bodywear.meshBodysuitColour = sampledNeckSkin;
			}
			if (config.clothing.hasBodywearMeshBodysuitSheerness) bodywear.meshBodysuitSheerness = clamp(config.clothing.bodywearMeshBodysuitSheerness, 0.0f, 1.0f);
			if (config.clothing.hasBodywearMeshBodysuitGloss) bodywear.meshBodysuitGloss = clamp(config.clothing.bodywearMeshBodysuitGloss, 0.0f, 1.0f);
			bodywear.meshBodysuitThicknessMm = clamp(config.clothing.bodywearMeshBodysuitThicknessMm, 0.0f, 5.0f);
			if (config.clothing.hasBodywearLeotardNeckline) bodywear.leotardNeckline = config.clothing.bodywearLeotardNeckline;
			if (config.clothing.hasBodywearExtrusionMm) bodywear.extrusionMm = clamp(config.clothing.bodywearExtrusionMm, 0.0f, 3.0f);
			stage->SetBodywearSettings(bodywear, false);
			weaponStage->SetBodywearSettings(bodywear, false);
			clothStage->SetBodywearSettings(bodywear, false);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetBodywearSettings(bodywear);
			if (hasSampledNeckSkin && !meshBodysuitColourChosen[1] && weaponStage)
			{
				StageTelemetry opp{};
				weaponStage->GetFighterApparel(1, opp);
				BodywearSettings obw = opp.bodywear;
				obw.meshBodysuitColour = sampledNeckSkin;
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetBodywearSettings(obw, false);
				weaponStage->SetApparelToOpponent(false);
			}
			clothStage->SetClothGloss(config.clothing.cloth);

			DollMorphSettings morph = t.modelMorph;
			if (config.clothing.hasModelMorphWaistNipPercent) morph.waistNipPercent = clamp((int32)(config.clothing.modelMorphWaistNipPercent + 0.5f), 0, 10);
			if (config.clothing.hasModelMorphWaistAbove) morph.waistNipAbove = clamp(config.clothing.modelMorphWaistAbove, 0.02f, 0.30f);
			if (config.clothing.hasModelMorphWaistBelow) morph.waistNipBelow = clamp(config.clothing.modelMorphWaistBelow, 0.02f, 0.30f);
			if (config.clothing.hasModelMorphUpperLeg) morph.upperLegLengthen = clamp(config.clothing.modelMorphUpperLeg, 0.0f, 0.5f);
			if (config.clothing.hasModelMorphLowerLeg) morph.lowerLegLengthen = clamp(config.clothing.modelMorphLowerLeg, 0.0f, 0.5f);
			if (config.clothing.hasModelMorphBulk) morph.bulk = clamp(config.clothing.modelMorphBulk, 0.75f, 2.0f);
			if (config.clothing.hasModelMorphTorsoLength) morph.torsoLength = clamp(config.clothing.modelMorphTorsoLength, 0.75f, 1.25f);
			if (config.clothing.hasModelMorphArmSize) morph.armSize = clamp(config.clothing.modelMorphArmSize, 0.75f, 3.0f);
			if (config.clothing.hasModelMorphHeadSize) morph.headSize = clamp(config.clothing.modelMorphHeadSize, 1.0f, 1.2f);
			if (config.clothing.hasModelMorphLegSize) morph.legSize = clamp(config.clothing.modelMorphLegSize, 0.8f, 1.5f);
			if (config.clothing.hasModelMorphTShape) morph.tShape = clamp(config.clothing.modelMorphTShape, 0.0f, 0.25f);
			if (config.clothing.hasModelMorphWaistNipPercent || config.clothing.hasModelMorphWaistAbove || config.clothing.hasModelMorphWaistBelow || config.clothing.hasModelMorphUpperLeg || config.clothing.hasModelMorphLowerLeg || config.clothing.hasModelMorphBulk || config.clothing.hasModelMorphTorsoLength || config.clothing.hasModelMorphArmSize || config.clothing.hasModelMorphHeadSize || config.clothing.hasModelMorphLegSize || config.clothing.hasModelMorphTShape)
			{
				ApplyModelMorph(morph);
			}
			if (config.clothing.hasArmour)
			{
				ApplyArmourSettings(config.clothing.armour);
			}
		}

		bool SavePreset(HString& savedPing)
		{
			char ping[U8FilePath::CAPACITY];
			cstr src = presetPing.c_str();
			size_t len = strlen(src);
			if (EndsWith(src, ".saved.sexml"))
			{
				SafeFormat(ping, "%s", src);
			}
			else if (EndsWith(src, ".sexml"))
			{
				SafeFormat(ping, "%.*s.saved.sexml", (int)(len - 6), src);
			}
			else
			{
				SafeFormat(ping, "%s.saved.sexml", src);
			}

			try
			{
				AnimatrixConfig live;
				CaptureLiveState(live);

				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(ping, sysPath);
				SaveConfig(sysPath, live);
				savedPing = ping;
				SetStatus("Saved %s", ping);
				return true;
			}
			catch (IException& ex)
			{
				SetStatus("Could not save %s: %s", ping, ex.Message());
				return false;
			}
		}

		// ---- IApp ----

		void OnCreate() override
		{
			char dollPing[U8FilePath::CAPACITY];
			ToDollPing(options.doll, dollPing, sizeof dollPing);
			dollOverride = dollPing;

			gui->Build();
			ScanPresets();

			char ping[U8FilePath::CAPACITY];
			ToPresetPing(options.config, ping, sizeof ping);

			// Save writes <preset>.saved.sexml and leaves the commented preset alone, so a restart loads that saved file when it is there
			if (!EndsWith(ping, ".saved.sexml"))
			{
				char savedPing[U8FilePath::CAPACITY];
				size_t len = strlen(ping);
				if (EndsWith(ping, ".sexml"))
				{
					SafeFormat(savedPing, "%.*s.saved.sexml", (int)(len - 6), ping);
				}
				else
				{
					SafeFormat(savedPing, "%s.saved.sexml", ping);
				}

				WideFilePath savedSys;
				platform.os.installation.ConvertPingPathToSysPath(savedPing, savedSys);
				if (IO::IsFileExistant(savedSys))
				{
					SafeFormat(ping, "%s", savedPing);
				}
			}

			// A preset or doll file that fails to load throws, so the platform shows the error instead of a scene without a doll
			AnimatrixConfig loaded;
			TryLoad(ping, loaded);

			presetPing = ping;
			config = loaded;
			presetWalk = config.walk;

			if (options.speed >= 0) config.playback.speed = options.speed;
			if (options.timeScale > 0) config.playback.timeScale = options.timeScale;

			UseAssets(config);
			BuildStage();
			ApplyClothingGloss();

			ReportDollError("Loaded");
		}

		// ---- The performance overlay, top right of the 3D view in every mode: smoothed frame rate, frame time, the CPU time of the scene's update (solve) and of building and presenting the frame (render) ----

		static constexpr float PERFORMANCE_TIME_CONSTANT = 0.25f; // Seconds. The averages settle over about half a second
		float smoothedFrameMs = 0;
		float smoothedSolveMs = 0;
		float smoothedRenderMs = 0;
		float smoothedClothSimMs = 0;   // The Cloth mode's own: its physics,
		float smoothedClothMeshMs = 0;  // and its normals and vertex update
		float smoothedShirtSimMs = 0;   // The tailored shirt's physics,
		float smoothedShirtMeshMs = 0;  // and its normals and vertex update
		bool hasShirtPerformance = false;
		bool hasPerformance = false;
		bool hasClothPerformance = false;

		void RecordPerformance(Time::ticks frameTicks, Time::ticks solveTicks, Time::ticks renderTicks)
		{
			float frameMs = (float)Time::ToMilliseconds(frameTicks);
			float solveMs = (float)Time::ToMilliseconds(solveTicks);
			float renderMs = (float)Time::ToMilliseconds(renderTicks);
			float dt = 0.001f * frameMs;
			bool isFirst = !hasPerformance;
			using Maths::Smoothing::GetExponentialAverage;
			smoothedFrameMs = GetExponentialAverage(smoothedFrameMs, frameMs, dt, PERFORMANCE_TIME_CONSTANT, isFirst);
			smoothedSolveMs = GetExponentialAverage(smoothedSolveMs, solveMs, dt, PERFORMANCE_TIME_CONSTANT, isFirst);
			smoothedRenderMs = GetExponentialAverage(smoothedRenderMs, renderMs, dt, PERFORMANCE_TIME_CONSTANT, isFirst);
			if (mode == EAnimatrixMode::Cloth)
			{
				ClothTelemetry ct{};
				clothStage->GetTelemetry(ct);
				bool isFirstCloth = !hasClothPerformance;
				smoothedClothSimMs = GetExponentialAverage(smoothedClothSimMs, ct.simulationMs, dt, PERFORMANCE_TIME_CONSTANT, isFirstCloth);
				smoothedClothMeshMs = GetExponentialAverage(smoothedClothMeshMs, ct.meshMs, dt, PERFORMANCE_TIME_CONSTANT, isFirstCloth);
				hasClothPerformance = true;
				bool isFirstShirt = !hasShirtPerformance;
				hasShirtPerformance = ct.hasShirt;
				if (ct.hasShirt)
				{
					smoothedShirtSimMs = GetExponentialAverage(smoothedShirtSimMs, ct.shirtSimulationMs, dt, PERFORMANCE_TIME_CONSTANT, isFirstShirt);
					smoothedShirtMeshMs = GetExponentialAverage(smoothedShirtMeshMs, ct.shirtMeshMs, dt, PERFORMANCE_TIME_CONSTANT, isFirstShirt);
				}
			}
			else
			{
				hasClothPerformance = false;
				hasShirtPerformance = false;
			}
			hasPerformance = true;
		}

		void RenderAnalysisOverlay(IGuiRenderContext& g)
		{
			if (mode != EAnimatrixMode::Analysis || !analysisStage || !analysisStage->IsActive()) return;
			AnalysisTelemetry at;
			analysisStage->GetTelemetry(OUT at);

			char text[160] = {};
			if (at.isLoaded)
			{
				char loopPart[48] = {};
				if (at.isLooping)
				{
					SafeFormat(loopPart, "  [LOOP %llu..%llu]", (unsigned long long)at.loopStartFrameIndex, (unsigned long long)at.loopEndFrameIndex);
				}
				SafeFormat(text, "Frame %llu  (%d/%d)  t=%.2fs  %s%s",
					(unsigned long long)at.currentFrameIndex,
					at.currentPos + 1, at.frameCount,
					at.currentTime,
					at.isPlaying ? "[PLAY]" : "[PAUSED]",
					loopPart);
			}
			else
			{
				SafeFormat(text, "Analysis: no combat log loaded");
			}

			constexpr int32 FONT = 18;
			constexpr int32 PAD_X = 10;
			constexpr int32 PAD_Y = 6;
			int32 left = 12;
			int32 top = 54; // Top left of the 3D window, clear of the toolbar strip
			int32 textLen = Strings::StringLength(text);
			int32 boxW = max(220, textLen * 10 + 2 * PAD_X);
			int32 boxH = FONT + 2 * PAD_Y + 4;
			GuiRect box{ left, top, left + boxW, top + boxH };
			const RGBAb back(8, 12, 22, 220);
			const RGBAb edge(120, 180, 240, 255);
			const RGBAb col = at.isLoaded ? RGBAb(245, 248, 255, 255) : RGBAb(195, 200, 210, 255);
			Graphics::DrawRectangle(g, box, back, back);
			Graphics::DrawBorderAround(g, box, Vec2i{ 1, 1 }, edge, edge);
			Graphics::RenderVerticalCentredText(g, text, col, FONT, Vec2i{ left + PAD_X, top + boxH / 2 }, &box);
		}

		void RenderCombatBubbles(IGuiRenderContext& g)
		{
			if (mode != EAnimatrixMode::Weapons || !weaponStage || !weaponStage->IsActive()) return;

			CombatIntentionBubble bubbles[2];
			int32 count = weaponStage->GetIntentionBubbles(bubbles, 2);
			if (count <= 0) return;

			GuiMetrics metrics;
			g.Renderer().GetGuiMetrics(metrics);
			int32 viewRight = metrics.screenSpan.x;
			if (platform.graphics.GR.IsVisible())
			{
				Vec2i span{ 0, 0 };
				GuiRect panelRect{ 0, 0, 0, 0 };
				gui->GetLayout(span, panelRect);
				if (panelRect.right > panelRect.left && panelRect.left > 0) viewRight = min(viewRight, panelRect.left);
			}

			Matrix4x4 worldToScreen{ Matrix4x4::Identity() }, worldToCamera{ Matrix4x4::Identity() }, proj{ Matrix4x4::Identity() };
			Vec4 eye{ 0, 0, 0, 0 }, viewDir{ 0, 0, 0, 0 };
			platform.graphics.scene.GetCamera(worldToScreen, worldToCamera, proj, eye, viewDir);

			struct PlacedBubble
			{
				bool valid = false;
				GuiRect rect{ 0, 0, 0, 0 };
				int32 tailX = 0;
				int32 anchorY = 0;
				CombatIntentionBubble data;
			};
			PlacedBubble placed[2];

			constexpr int32 HEADER_FONT = 13;
			constexpr int32 BODY_FONT = 16;
			constexpr int32 BUBBLE_HEIGHT = 48;
			constexpr int32 TAIL_HEIGHT = 10;
			constexpr int32 MARGIN = 8;

			for (int32 i = 0; i < count; i++)
			{
				const auto& b = bubbles[i];
				if (!b.isVisible || !b.intention || !*b.intention) continue;

				Vec4 clip = worldToScreen * Vec4{ b.worldAnchor.x, b.worldAnchor.y, b.worldAnchor.z, 1.0f };
				if (!isfinite(clip.w) || clip.w <= 0.001f) continue;

				float nx = clip.x / clip.w;
				float ny = clip.y / clip.w;
				int32 ax = (int32)floorf((nx + 1.0f) * 0.5f * metrics.screenSpan.x);
				int32 ay = (int32)floorf((1.0f - ny) * 0.5f * metrics.screenSpan.y);

				int32 nameLen = b.fighterName ? (int32)strlen(b.fighterName) : 0;
				int32 textLen = (int32)strlen(b.intention);
				int32 width = clamp(max(nameLen * 8, textLen * 9) + 28, 140, max(140, min(380, viewRight - 2 * MARGIN)));

				int32 left = clamp(ax - width / 2, MARGIN, max(MARGIN, viewRight - MARGIN - width));
				int32 top = clamp(ay - TAIL_HEIGHT - BUBBLE_HEIGHT, MARGIN, max(MARGIN, metrics.screenSpan.y - MARGIN - TAIL_HEIGHT - BUBBLE_HEIGHT));

				placed[i].valid = true;
				placed[i].rect = GuiRect{ left, top, left + width, top + BUBBLE_HEIGHT };
				placed[i].tailX = clamp(ax, left + 14, left + width - 14);
				placed[i].anchorY = ay;
				placed[i].data = b;
			}

			// Keep the two speech bubbles from overlapping when fighters close to melee distance
			if (count == 2 && placed[0].valid && placed[1].valid)
			{
				auto& a = placed[0].rect;
				auto& b = placed[1].rect;
				bool overlapX = a.left < b.right + 6 && b.left < a.right + 6;
				bool overlapY = a.top < b.bottom + 6 && b.top < a.bottom + 6;
				if (overlapX && overlapY)
				{
					int32 lift = (a.bottom + 8) - b.top;
					if (b.top >= a.top)
					{
						int32 newTop = max(MARGIN, a.top - (BUBBLE_HEIGHT + 8));
						a.top = newTop;
						a.bottom = newTop + BUBBLE_HEIGHT;
					}
					else
					{
						int32 newTop = max(MARGIN, b.top - lift);
						b.top = newTop;
						b.bottom = newTop + BUBBLE_HEIGHT;
					}
				}
			}

			for (int32 i = 0; i < count; i++)
			{
				if (!placed[i].valid) continue;
				const auto& r = placed[i].rect;
				const auto& d = placed[i].data;
				float f = clamp(d.flash, 0.0f, 1.0f);

				RGBAb fill(
					(uint8)clamp((int32)(248.0f + 7.0f * f), 0, 255),
					(uint8)clamp((int32)(246.0f - 8.0f * f), 0, 255),
					(uint8)clamp((int32)(236.0f - 46.0f * f), 0, 255),
					236);
				RGBAb border(
					(uint8)clamp((int32)(48.0f + 188.0f * f), 0, 255),
					(uint8)clamp((int32)(56.0f + 92.0f * f), 0, 255),
					(uint8)clamp((int32)(70.0f - 50.0f * f), 0, 255),
					255);

				Graphics::DrawRoundedRectangle(g, r, fill, 8);
				Graphics::DrawRoundedEdge(g, r, border, 8);

				GuiRect tailRect{ placed[i].tailX - 7, r.bottom - 1, placed[i].tailX + 7, r.bottom + TAIL_HEIGHT };
				Graphics::DrawTriangleFacingDown(g, tailRect, fill);
				Graphics::DrawLine(g, 1, Vec2i{ tailRect.left, tailRect.top }, Vec2i{ placed[i].tailX, tailRect.bottom }, border);
				Graphics::DrawLine(g, 1, Vec2i{ tailRect.right, tailRect.top }, Vec2i{ placed[i].tailX, tailRect.bottom }, border);

				int32 midX = (r.left + r.right) / 2;
				if (d.fighterName && *d.fighterName)
				{
					Graphics::RenderHorizontalCentredText(g, d.fighterName, RGBAb(82, 92, 108, 255), HEADER_FONT, Vec2i{ midX, r.top + 5 });
				}
				Graphics::RenderHorizontalCentredText(g, d.intention, RGBAb(18, 22, 30, 255), BODY_FONT, Vec2i{ midX, r.top + 23 });
			}
		}

		void SyncHairViewRect()
		{
			GuiMetrics metrics{};
			platform.graphics.renderer.GetGuiMetrics(metrics);
			if (!gui || metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return;
			GuiRect visible{ 0, 0, metrics.screenSpan.x, metrics.screenSpan.y };
			if (platform.graphics.GR.IsVisible()) visible = gui->HairViewRect(metrics.screenSpan);
			hairStage->SetViewRect(metrics.screenSpan, visible);
		}

		void RenderHairStripPreview(IGuiRenderContext& g)
		{
			GuiRect area = gui->HairStripPreviewRect();
			int32 areaW = area.right - area.left;
			int32 areaH = area.bottom - area.top;
			if (areaW < 16 || areaH < 32) return;

			// Neutral mid-grey backing so both dark and light hair strands read clearly
			GuiRect pad{ area.left + 6, area.top + 6, area.right - 6, area.bottom - 6 };
			DrawRectangle(g, pad, RGBAb(128, 128, 128, 255), RGBAb(128, 128, 128, 255));
			DrawBorderAround(g, pad, { 1, 1 }, RGBAb(64, 70, 82, 255), RGBAb(64, 70, 82, 255));

			ID_TEXTURE tex = (mode == EAnimatrixMode::BraidEditor && braidStage) ? braidStage->PreviewStripTexture() : hairStage->PreviewStripTexture();
			if (!tex) return;

			// Fit the 256 x 2048 (1:8) strip inside the preview box while preserving aspect ratio
			int32 innerW = max(8, (pad.right - pad.left) - 8);
			int32 innerH = max(8, (pad.bottom - pad.top) - 8);
			int32 stripH = innerH;
			int32 stripW = max(8, (stripH * (int32)HAIR_CARD_WIDTH) / (int32)HAIR_CARD_HEIGHT);
			if (stripW > innerW)
			{
				stripW = innerW;
				stripH = max(8, (stripW * (int32)HAIR_CARD_HEIGHT) / (int32)HAIR_CARD_WIDTH);
			}
			int32 cx = (pad.left + pad.right) / 2;
			int32 cy = (pad.top + pad.bottom) / 2;
			GuiRect fit{ cx - stripW / 2, cy - stripH / 2, cx - stripW / 2 + stripW, cy - stripH / 2 + stripH };

			// Saturation 0 keeps the texture colour and alpha. The last component 1 keeps the UVs in 0..1 instead of dividing them by the sprite atlas width
			SpriteVertexData direct{ 0.0f, 0.0f, 0.0f, 1.0f };
			RGBAb white(255, 255, 255, 255);
			GuiVertex quad[6] =
			{
				{ { (float)fit.left, (float)fit.top },     { { 0, 0 }, 0 }, direct, white },
				{ { (float)fit.right, (float)fit.top },    { { 1, 0 }, 0 }, direct, white },
				{ { (float)fit.right, (float)fit.bottom }, { { 1, 1 }, 0 }, direct, white },
				{ { (float)fit.right, (float)fit.bottom }, { { 1, 1 }, 0 }, direct, white },
				{ { (float)fit.left, (float)fit.bottom },  { { 0, 1 }, 0 }, direct, white },
				{ { (float)fit.left, (float)fit.top },     { { 0, 0 }, 0 }, direct, white }
			};
			g.DrawCustomTexturedMesh(fit, tex, "!shaders/compiled/gui.texture.select.ps", quad, 6);
		}

		void DrawBraidTextureTile(IGuiRenderContext& g, const GuiRect& cell, ID_TEXTURE tex, cstr caption, int32 channelMode)
		{
			constexpr int32 CAPTION_H = 18;
			const int32 cellW = cell.right - cell.left;
			const int32 cellH = cell.bottom - cell.top - CAPTION_H;
			if (cellW < 16 || cellH < 16) return;

			const int32 side = min(cellW, cellH);
			const int32 left = cell.left + (cellW - side) / 2;
			const int32 top = cell.top + (cellH - side) / 2;
			GuiRect imgRect{ left, top, left + side, top + side };

			DrawRectangle(g, imgRect, RGBAb(48, 52, 60, 255), RGBAb(48, 52, 60, 255));
			if (tex)
			{
				SpriteVertexData direct{ 0.0f, 0.0f, (float)channelMode, 1.0f };
				RGBAb white(255, 255, 255, 255);
				GuiVertex quad[6] =
				{
					{ { (float)imgRect.left, (float)imgRect.top },     { { 0, 0 }, 0 }, direct, white },
					{ { (float)imgRect.right, (float)imgRect.top },    { { 1, 0 }, 0 }, direct, white },
					{ { (float)imgRect.right, (float)imgRect.bottom }, { { 1, 1 }, 0 }, direct, white },
					{ { (float)imgRect.right, (float)imgRect.bottom }, { { 1, 1 }, 0 }, direct, white },
					{ { (float)imgRect.left, (float)imgRect.bottom },  { { 0, 1 }, 0 }, direct, white },
					{ { (float)imgRect.left, (float)imgRect.top },     { { 0, 0 }, 0 }, direct, white }
				};
				g.DrawCustomTexturedMesh(imgRect, tex, "!shaders/compiled/gui.texture.channel.ps", quad, 6);
			}
			DrawBorderAround(g, imgRect, { 1, 1 }, RGBAb(90, 98, 114, 255), RGBAb(90, 98, 114, 255));
			RenderTopLeftAlignedText(g, caption, RGBAb(225, 230, 240, 255), 13, Vec2i{ imgRect.left + 2, imgRect.bottom + 2 });
		}

		void RenderHairBraidPreview(IGuiRenderContext& g)
		{
			GuiRect area = gui->HairBraidPreviewRect();
			int32 areaW = area.right - area.left;
			int32 areaH = area.bottom - area.top;
			if (areaW < 32 || areaH < 32) return;

			GuiRect pad{ area.left + 6, area.top + 6, area.right - 6, area.bottom - 6 };
			DrawRectangle(g, pad, RGBAb(34, 38, 46, 255), RGBAb(34, 38, 46, 255));
			DrawBorderAround(g, pad, { 1, 1 }, RGBAb(64, 70, 82, 255), RGBAb(64, 70, 82, 255));

			ID_TEXTURE scales, normal, srmf, tangent;
			bool isStraight = true;
			float depthStrength = 1.0f;
			hairStage->GetLiveBraidTextures(OUT scales, OUT normal, OUT srmf, OUT tangent, OUT isStraight, OUT depthStrength);

			const ID_TEXTURE maps[4] = { scales, normal, srmf, tangent };
			static constexpr cstr LABELS[4] =
			{
				"Colour (RG scales)",
				"Normal (XY, A=shade)",
				"SRMF (R=sp G=rgh A=AO)",
				"Tangent (RG=dir B=slp)"
			};

			const int32 channel = hairStage->BraidChannel();
			const int32 zoom = hairStage->BraidZoom();
			GuiRect inner{ pad.left + 4, pad.top + 4, pad.right - 4, pad.bottom - 4 };

			if (zoom >= 1 && zoom <= 4)
			{
				char cap[64] = {};
				SafeFormat(cap, "%s (click for 2x2)", LABELS[zoom - 1]);
				DrawBraidTextureTile(g, inner, maps[zoom - 1], cap, channel);
				return;
			}

			constexpr int32 GAP = 6;
			const int32 halfW = (inner.right - inner.left - GAP) / 2;
			const int32 halfH = (inner.bottom - inner.top - GAP) / 2;
			for (int32 i = 0; i < 4; i++)
			{
				const int32 col = i & 1;
				const int32 row = i >> 1;
				GuiRect cell{
					inner.left + col * (halfW + GAP),
					inner.top + row * (halfH + GAP),
					inner.left + col * (halfW + GAP) + halfW,
					inner.top + row * (halfH + GAP) + halfH
				};
				DrawBraidTextureTile(g, cell, maps[i], LABELS[i], channel);
			}
		}

		struct HairPreviewCallback : IHairPreviewRenderer
		{
			AnimatrixApp& app;
			explicit HairPreviewCallback(AnimatrixApp& _app) : app(_app) {}
			void RenderHairPreview(IGuiRenderContext& g) override
			{
				app.RenderHairStripPreview(g);
			}
			void RenderHairBraidPreview(IGuiRenderContext& g) override
			{
				app.RenderHairBraidPreview(g);
			}
		};

		void RenderPerformance(IGuiRenderContext& g)
		{
			if (!hasPerformance) return;

			// The right edge of the 3D view: the left of the panel while it shows, else the screen's
			GuiMetrics metrics;
			g.Renderer().GetGuiMetrics(metrics);
			int32 right = metrics.screenSpan.x;
			if (platform.graphics.GR.IsVisible())
			{
				Vec2i span{ 0, 0 };
				GuiRect panelRect{ 0, 0, 0, 0 };
				gui->GetLayout(span, panelRect);
				if (panelRect.right > panelRect.left && panelRect.left > 0) right = min(right, panelRect.left);
			}

			char lines[8][48];
			SafeFormat(lines[0], "%.0f fps", smoothedFrameMs > 0 ? 1000.0f / smoothedFrameMs : 0.0f);
			SafeFormat(lines[1], "frame %.2f ms", smoothedFrameMs);
			SafeFormat(lines[2], "solve %.2f ms", smoothedSolveMs);
			SafeFormat(lines[3], "render %.2f ms", smoothedRenderMs);
			int32 lineCount = 4;

			// The Cloth mode breaks its part of the solve down: the physics of the cloth, and its normals and vertex update. Both are within the solve
			if (mode == EAnimatrixMode::Cloth)
			{
				SafeFormat(lines[lineCount++], "cloth sim %.2f ms", smoothedClothSimMs);
				SafeFormat(lines[lineCount++], "cloth mesh %.2f ms", smoothedClothMeshMs);
				if (hasShirtPerformance)
				{
					SafeFormat(lines[lineCount++], "shirt sim %.2f ms", smoothedShirtSimMs);
					SafeFormat(lines[lineCount++], "shirt mesh %.2f ms", smoothedShirtMeshMs);
				}
			}

			// Light text with a dark shadow, legible over the sky and the floor alike
			constexpr int32 FONT_SIZE = 16;
			int32 y = 8;
			for (int32 i = 0; i < lineCount; i++)
			{
				cstr line = lines[i];
				Vec2i topRight{ right - 10, y };
				RenderTopRightAlignedText(g, line, RGBAb(0, 0, 0, 200), FONT_SIZE, Vec2i{ topRight.x + 1, topRight.y + 1 });
				Vec2i span = RenderTopRightAlignedText(g, line, RGBAb(255, 255, 160, 255), FONT_SIZE, topRight);
				y += max(FONT_SIZE, span.y) + 2;
			}
		}

		uint32 OnFrameUpdated(const IUltraClock& clock) override
		{
			platform.os.installation.OS().EnumerateModifiedFiles(*this);
			platform.plumbing.publisher.Deliver();

			Apparel::BeginApparelProfileFrame();
			Time::ticks solveStart = Time::TickCount();
			ApplyHeldKeys(clock.DT());
			UpdateScene(Seconds{ clock.DT() });
			hasFaceSkin = false;
			faceStudio->Flush();
			Time::ticks solveEnd = Time::TickCount();
			Apparel::EndApparelProfileFrame(solveEnd - solveStart);

			RefreshGui();

			Time::ticks renderStart = Time::TickCount();
			platform.graphics.renderer.RenderToBackBufferAndPresent(*this);
			Time::ticks renderEnd = Time::TickCount();
			RecordPerformance(clock.FrameDelta(), solveEnd - solveStart, renderEnd - renderStart);
			frameCount++;

			// The self-tests wait for two frames, so GR has laid out the panel that the button test clicks
			if (options.isSelfTest && frameCount == 2)
			{
				RunSelfTests();
			}

			platform.world.ECS.CollectGarbage();
			OS::ThrowOnThreadError();
			return 5;
		}

		// Only the scene on show is advanced, so the track's walk is frozen as it was while the Weapons mode shows, and the weapon stage is idle while the track shows
		void UpdateScene(Seconds dt)
		{
			FlushPendingMorphs();
			if (mode == EAnimatrixMode::Weapons)
			{
				weaponStage->Update(dt);
				char paletteWarning[160] = {};
				if (weaponStage->CheckMissingBonePalette(OUT paletteWarning, sizeof(paletteWarning)))
				{
					status = paletteWarning;
				}
			}
			else if (mode == EAnimatrixMode::Cloth)
			{
				clothStage->Update(dt);
			}
			else if (mode == EAnimatrixMode::ShoeDesign)
			{
				shoeStage->Update(dt);
			}
			else if (auto* gs = ActiveGarmentStage())
			{
				gs->Update(dt);
			}
			else if (mode == EAnimatrixMode::KeyFramePose)
			{
				poseStage->Update(dt);
			}
			else if (mode == EAnimatrixMode::HairEditor)
			{
				SyncHairViewRect();
				hairStage->Update(dt);
			}
			else if (mode == EAnimatrixMode::BraidEditor)
			{
				braidStage->Update(dt);
			}
			else if (mode == EAnimatrixMode::Analysis)
			{
				analysisStage->Update(dt);
			}
			else
			{
				stage->Update(dt);
			}
		}

		// Lets go of every held camera key, so a key-up missed while the window was not focused cannot leave the camera moving or turning
		void ReleaseCameraKeys()
		{
			freeForwardKey = freeBackKey = freeLeftKey = freeRightKey = freeUpKey = freeDownKey = false;
			isShiftHeld = false;
			turnLeftKeys = turnRightKeys = 0;
		}

		// The turn keys act for as long as they are held, in real time, so that she turns smoothly whatever the key repeat of the system
		void ApplyHeldKeys(float realSeconds)
		{
			if (mode == EAnimatrixMode::Weapons && weaponStage->IsFreeCamera())
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = FREE_CAMERA_METRES_PER_SECOND * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					weaponStage->MoveFreeCamera(forward, right, up, speed, realSeconds);
				}
			}
			else if (mode == EAnimatrixMode::Cloth)
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = FREE_CAMERA_METRES_PER_SECOND * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					clothStage->MoveView(forward, right, up, speed, realSeconds);
				}
			}
			else if (mode == EAnimatrixMode::ShoeDesign)
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = 0.6f * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					shoeStage->MoveView(forward, right, up, speed, realSeconds);
				}
			}
			else if (auto* gs = ActiveGarmentStage())
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = 1.0f * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					gs->MoveView(forward, right, up, speed, realSeconds);
				}
			}
			else if (mode == EAnimatrixMode::KeyFramePose)
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = 1.0f * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					poseStage->MoveView(forward, right, up, speed, realSeconds);
				}
			}
			else if (mode == EAnimatrixMode::HairEditor)
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = 0.50f * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					hairStage->MoveView(forward, right, up, speed, Seconds{ realSeconds });
				}
			}
			else if (mode == EAnimatrixMode::BraidEditor)
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = 0.60f * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					braidStage->MoveView(forward, right, up, speed, Seconds{ realSeconds });
				}
			}
			else if (mode == EAnimatrixMode::Analysis)
			{
				float forward = (freeForwardKey ? 1.0f : 0.0f) - (freeBackKey ? 1.0f : 0.0f);
				float right = (freeRightKey ? 1.0f : 0.0f) - (freeLeftKey ? 1.0f : 0.0f);
				float up = (freeUpKey ? 1.0f : 0.0f) - (freeDownKey ? 1.0f : 0.0f);
				if (forward != 0 || right != 0 || up != 0)
				{
					float speed = 2.0f * (isShiftHeld ? FREE_CAMERA_FAST_MULTIPLIER : 1.0f);
					analysisStage->MoveFreeCamera(forward, right, up, speed, realSeconds);
				}
			}

			float direction = (turnLeftKeys != 0 ? 1.0f : 0.0f) - (turnRightKeys != 0 ? 1.0f : 0.0f);
			if (direction != 0)
			{
				Degrees turn{ direction * KEY_TURN_DEGREES_PER_SECOND * realSeconds };
				if (mode == EAnimatrixMode::Weapons) weaponStage->RotateViewBy(turn);
				else if (mode == EAnimatrixMode::Cloth) clothStage->RotateViewBy(turn);
				else if (mode == EAnimatrixMode::ShoeDesign) shoeStage->RotateViewBy(turn);
				else if (auto* gs = ActiveGarmentStage()) gs->RotateViewBy(turn);
				else if (mode == EAnimatrixMode::KeyFramePose) poseStage->RotateViewBy(turn);
				else if (mode == EAnimatrixMode::HairEditor) hairStage->RotateViewBy(turn);
				else if (mode == EAnimatrixMode::BraidEditor) braidStage->RotateViewBy(turn);
				else if (mode == EAnimatrixMode::Analysis) analysisStage->RotateViewBy(turn);
				else stage->RotateViewBy(turn);
			}
		}

		void RefreshGui()
		{
			{
				std::lock_guard<std::mutex> lock(logSync);
				if (hasPendingLog)
				{
					status = pendingLog;
					hasPendingLog = false;
				}
			}

			StageTelemetry t;
			stage->GetTelemetry(t);
			UpdateFacePage();

			// The sliders show the walk the doll has, which is the config's unless the walker refused it
			WalkSettings walk;
			if (!stage->TryGetLiveWalkSettings(walk))
			{
				walk = config.walk;
			}

			int32 index = PresetIndex();
			char name[U8FilePath::CAPACITY + 32];
			SafeFormat(name, "%s%s (%d/%d)", config.name.length() > 0 ? config.name.c_str() : presetPing.c_str(), "", index + 1, presetCount);
			WeaponTelemetry wt{};
			weaponStage->GetTelemetry(wt);
			gui->UpdateWeaponsPage(wt);
			ClothTelemetry ct{};
			clothStage->GetTelemetry(ct);
			gui->UpdateClothPage(ct);
			ShoeDesignTelemetry st;
			shoeStage->GetTelemetry(st);
			st.paintMode = paintMode;
			st.paintFillMode = shoePaintFillMode;
			st.paintColour = paintColour;
			st.paintedTriangleCount = (int32)paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Shoes].size();
			gui->UpdateShoeDesignPage(st);
			PoseStageTelemetry pt;
			poseStage->GetTelemetry(pt);
			gui->UpdatePosePage(pt);
			gui->UpdateHairPage(hairStage->Telemetry());
			gui->UpdateBraidPage(braidStage->Telemetry());
			{
				AnalysisTelemetry at;
				analysisStage->GetTelemetry(OUT at);
				gui->UpdateAnalysisPage(at);
			}
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++)
			{
				GarmentDesignTelemetry gt;
				garmentStages[i]->GetTelemetry(gt);
				if (i == (int32)Apparel::EGarmentStudioKind::Tights)
				{
					gt.paintMode = paintMode;
					gt.paintFillMode = shoePaintFillMode;
					gt.paintColour = paintColour;
					gt.paintedTriangleCount = (int32)paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Tights].size();
				}
				else if (i == (int32)Apparel::EGarmentStudioKind::Bodywear)
				{
					gt.paintMode = paintMode;
					gt.paintFillMode = shoePaintFillMode;
					gt.paintColour = paintColour;
					gt.paintedTriangleCount = (int32)paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Bodywear].size();
				}
				gui->UpdateGarmentDesignPage((Apparel::EGarmentStudioKind)i, gt);
			}
			if (mode == EAnimatrixMode::Weapons)
			{
				StageTelemetry apparel{};
				weaponStage->GetFighterApparel(0, apparel);
				if (morphDirty[0]) apparel.modelMorph = pendingMorph[0];
				gui->SetCombatApparel(0, apparel);
				weaponStage->GetFighterApparel(1, apparel);
				if (morphDirty[1]) apparel.modelMorph = pendingMorph[1];
				gui->SetCombatApparel(1, apparel);
			}
			if (morphDirty[0]) t.modelMorph = pendingMorph[0];
			gui->Update(t, walk, name, status);
			gui->UpdateApparelProfile();
			UpdateHighlight();
		}

		// The bones of the tuning whose slider is active are lit, and its guide drawn, or none
		void UpdateHighlight()
		{
			stage->SetTuningHighlight(gui->ActiveTuning());
		}

		void SetWalkTuning(EWalkTuning tuning, float value) override
		{
			if (tuning == EWalkTuning::None || (int32)tuning >= (int32)EWalkTuning::Count)
			{
				return;
			}

			WalkSettings walk = config.walk;
			SetWalkTuningValue(walk, tuning, value);

			HString error;
			if (!stage->TrySetWalkSettings(walk, error))
			{
				SetStatus("%s: the walk refused %g: %s", GetWalkTuning(tuning).label, value, error.c_str());
				return;
			}

			config.walk = walk;

			auto& spec = GetWalkTuning(tuning);
			char now[32], was[32];
			SafeFormat(now, spec.format, GetWalkTuningValue(walk, tuning));
			SafeFormat(was, spec.format, GetWalkTuningValue(presetWalk, tuning));
			SetStatus("%s %s (preset %s). Save keeps it, Reset to preset undoes the walk", spec.label, now, was);
		}

		// The walk back to the preset's as it was loaded, live, keeping the rest of what is on show
		void ResetWalk()
		{
			HString error;
			if (!stage->TrySetWalkSettings(presetWalk, error))
			{
				SetStatus("Reset to preset: the walk refused the preset's settings: %s", error.c_str());
				return;
			}

			config.walk = presetWalk;
			SetStatus("The walk is the preset's again: %s", presetPing.c_str());
		}

		void OnEvent(FileModifiedArgs& args) override
		{
			hasFaceSkin = false;
			U8FilePath pingName;
			platform.os.installation.ConvertSysPathToPingPath(args.sysPath, pingName);

			if (platform.os.installation.DoPingsMatch(pingName, presetPing))
			{
				hotReloads++;
				ReloadPreset("Hot reload", true);
			}
			else if (watchedDoll.length() > 0 && platform.os.installation.DoPingsMatch(pingName, watchedDoll))
			{
				hotReloads++;
				ReloadPreset("Hot reload of the doll file", true);
			}
			else if (config.weaponsFile.length() > 0 && platform.os.installation.DoPingsMatch(pingName, config.weaponsFile))
			{
				hotReloads++;
				ReloadPreset("Hot reload of the weapons file", true);
			}
			else if (EndsWith(pingName, ".sexml"))
			{
				ScanPresets();
			}
		}

		// Which garment an apparel action of the clothing panel belongs to: 0 none, 1 shirt, 2 trousers, 3 tights, 4 shoes, 5 the mesh painter of the Shoe and Tights Design screens
		static int32 ApparelGroupOf(EAnimatrixAction action)
		{
			switch (action)
			{
			case EAnimatrixAction::ToggleStageShirt:
			case EAnimatrixAction::CycleStageSkinLinks:
			case EAnimatrixAction::ResetStageShirt:
			case EAnimatrixAction::ToggleShirtDiag:
			case EAnimatrixAction::DumpShirtSnapshot:
			case EAnimatrixAction::ToggleClothShirtWind:
			case EAnimatrixAction::ShirtTuckUntucked:
			case EAnimatrixAction::ShirtTuckTucked:
				return 1;
			case EAnimatrixAction::ToggleStageTrousers:
			case EAnimatrixAction::CycleTrouserSkinLinks:
				return 2;
			case EAnimatrixAction::ToggleStageTights:
				return 3;
			case EAnimatrixAction::BodywearMeshBodysuitSleeveless: // Appended after the bodywear action range
			case EAnimatrixAction::ToggleStageBodywear:
				return 6;
			case EAnimatrixAction::ToggleStageSoles:
				return 4;
			case EAnimatrixAction::PainterModeSelect:
			case EAnimatrixAction::PainterModePaint:
			case EAnimatrixAction::PainterClearAll:
			case EAnimatrixAction::PainterFillTriangle:
			case EAnimatrixAction::PainterFillQuad:
			case EAnimatrixAction::PainterFillRing:
			case EAnimatrixAction::PainterFillColumn:
				return 5;
			default:
				if (action >= EAnimatrixAction::ShirtSleeveMatch && action <= EAnimatrixAction::ShirtMesh640k) return 1;
				if (action >= EAnimatrixAction::ShirtBoningNone && action <= EAnimatrixAction::ShirtBoningDiamond) return 1;
				if (action >= EAnimatrixAction::TrouserLengthShorts && action <= EAnimatrixAction::TrouserBoningPockets) return 2;
				if (action >= EAnimatrixAction::TightsColourBlack && action <= EAnimatrixAction::TightsColourGold) return 3;
				if (action >= EAnimatrixAction::BodywearStyleVCutBriefs && action <= EAnimatrixAction::BodywearColourGold) return 6;
				if (action >= EAnimatrixAction::ShoeUpperNone && action <= EAnimatrixAction::ShoeWellingtonToeCap) return 4;
				return 0;
			}
		}

		// On a design screen only the apparel actions of the garment, or garments, that screen designs are allowed
		bool IsApparelActionLocked(EAnimatrixAction action) const
		{
			int32 group = ApparelGroupOf(action);
			if (group == 0) return false;
			switch (mode)
			{
			case EAnimatrixMode::ShirtDesign: return group != 1;
			case EAnimatrixMode::TrousersDesign: return group != 2;
			case EAnimatrixMode::OutfitDesign: return group != 1 && group != 2;
			case EAnimatrixMode::TightsDesign: return group != 3 && group != 5;
			case EAnimatrixMode::BodywearDesign: return group != 6 && group != 5;
			case EAnimatrixMode::ShoeDesign: return group != 4 && group != 5;
			default: return false;
			}
		}

		int32 apparelEditFighter = 0; // 1 while the left panel's opposition apparel is being edited
		RGBAb sampledNeckSkin{ 26, 26, 30, 255 }; // Average of 10 neck texels of the face colour map, computed once per doll texture
		bool hasSampledNeckSkin = false;
		char sampledNeckTexture[260] = { 0 }; // Ping path the cached neck sample came from

		void EnsureNeckSkinSampled()
		{
			cstr tex = NeckColourTexture(config);
			if (!tex || !tex[0])
			{
				hasSampledNeckSkin = false;
				sampledNeckTexture[0] = 0;
				return;
			}
			if (hasSampledNeckSkin && Eq(sampledNeckTexture, tex)) return;
			RGBAb neckSkin{ 26, 26, 30, 255 };
			if (TrySampleNeckSkinColour(platform, tex, OUT neckSkin))
			{
				sampledNeckSkin = neckSkin;
				hasSampledNeckSkin = true;
				SafeFormat(sampledNeckTexture, sizeof(sampledNeckTexture), "%s", tex);
			}
			else
			{
				hasSampledNeckSkin = false;
				sampledNeckTexture[0] = 0;
			}
		}
		bool meshBodysuitColourChosen[2] = { false, false }; // True once that fighter's bodysuit colour was saved or picked

		void SetApparelEditFighter(int32 fighter) override
		{
			apparelEditFighter = fighter == 1 ? 1 : 0;
		}

		bool EditingOpponentApparel() const
		{
			return apparelEditFighter == 1 && mode == EAnimatrixMode::Weapons;
		}

		void Execute(EAnimatrixAction action) override
		{
			if (IsApparelActionLocked(action))
			{
				return;
			}

			switch (action)
			{
			case EAnimatrixAction::PresetNext: CyclePreset(1); break;
			case EAnimatrixAction::PresetPrevious: CyclePreset(-1); break;
			case EAnimatrixAction::ReloadConfig: ReloadPreset("Reload"); break;
			case EAnimatrixAction::SaveConfig: { HString saved; if (!SavePreset(saved)) return; } break;
			case EAnimatrixAction::PauseResume: stage->SetPaused(!stage->IsPaused()); break;
			case EAnimatrixAction::SingleStep: stage->SetPaused(true); stage->SingleStep(); break;
			case EAnimatrixAction::TimeScale_0_1: stage->SetTimeScale(0.1f); break;
			case EAnimatrixAction::TimeScale_0_25: stage->SetTimeScale(0.25f); break;
			case EAnimatrixAction::TimeScale_0_5: stage->SetTimeScale(0.5f); break;
			case EAnimatrixAction::TimeScale_1: stage->SetTimeScale(1.0f); break;
			case EAnimatrixAction::TimeScaleDown: stage->SetTimeScale(NextTimeScale(stage->TimeScale(), -1)); break;
			case EAnimatrixAction::TimeScaleUp: stage->SetTimeScale(NextTimeScale(stage->TimeScale(), 1)); break;
			case EAnimatrixAction::SpeedIdle: stage->SetTargetSpeed(0); break;
			case EAnimatrixAction::SpeedWalk: stage->SetTargetSpeed(1.4f); break;
			case EAnimatrixAction::SpeedJog: stage->SetTargetSpeed(2.6f); break;
			case EAnimatrixAction::SpeedRun: stage->SetTargetSpeed(3.5f); break;
			case EAnimatrixAction::SpeedSprint: stage->SetTargetSpeed(4.5f); break;
			case EAnimatrixAction::SpeedDown: stage->SetTargetSpeed(stage->TargetSpeed() - 0.1f); break;
			case EAnimatrixAction::SpeedUp: stage->SetTargetSpeed(stage->TargetSpeed() + 0.1f); break;
			case EAnimatrixAction::RestartWalk: stage->RestartWalk(); break;
			case EAnimatrixAction::TurnAround: stage->TurnAround(); break;
			case EAnimatrixAction::ToggleSteps:
				{
					StageTelemetry t;
					stage->GetTelemetry(t);
					stage->SetStepsEnabled(!t.stepsEnabled);
				}
				break;
			case EAnimatrixAction::CameraSide: stage->SetCameraMode(ECameraMode::Side); break;
			case EAnimatrixAction::CameraThreeQuarter: stage->SetCameraMode(ECameraMode::ThreeQuarterRear); break;
			case EAnimatrixAction::CameraFront: stage->SetCameraMode(ECameraMode::Front); break;
			case EAnimatrixAction::CameraOrbit: stage->SetCameraMode(ECameraMode::Orbit); break;
			case EAnimatrixAction::ViewTurnLeft: stage->RotateViewBy(Degrees{ VIEW_TURN_BUTTON_DEGREES }); break;
			case EAnimatrixAction::ViewTurnRight: stage->RotateViewBy(Degrees{ -VIEW_TURN_BUTTON_DEGREES }); break;
			case EAnimatrixAction::ViewReset: stage->ResetView(); stage->SetViewSpin(false); break;
			case EAnimatrixAction::ViewSpin: stage->SetViewSpin(!stage->IsViewSpinning()); break;
			case EAnimatrixAction::ToggleBones:
				{
					StageTelemetry t;
					stage->GetTelemetry(t);
					stage->SetShowBones(!t.showBones);
				}
				break;
			case EAnimatrixAction::ToggleStageShirt:
				// The Shirt button of the clothing panel, which every mode shares: it turns the shirt of the mode on show on or off
				if (EditingOpponentApparel())
				{
					StageTelemetry ot{};
					weaponStage->GetFighterApparel(1, ot);
					weaponStage->SetApparelToOpponent(true);
					weaponStage->SetShowShirt(!ot.showShirt);
					weaponStage->SetApparelToOpponent(false);
				}
				else if (mode == EAnimatrixMode::Weapons)
				{
					WeaponTelemetry wt{};
					weaponStage->GetTelemetry(wt);
					weaponStage->SetShowShirt(!wt.showShirt);
				}
				else if (mode == EAnimatrixMode::Cloth)
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					clothStage->SetShirtOn(!ct.isShirtOn);
				}
				else if (mode == EAnimatrixMode::ShirtDesign || mode == EAnimatrixMode::OutfitDesign)
				{
					// A design screen shows its own shirt. The track's stage must not rebuild its scene list here, as that would replace this screen's scene with the track
					if (auto* gs = ActiveGarmentStage())
					{
						GarmentDesignTelemetry gt{};
						gs->GetTelemetry(gt);
						gs->SetShirtShown(!gt.isShirtShown);
					}
				}
				else
				{
					StageTelemetry t;
					ReadApparelTelemetry(t);
					stage->SetShowShirt(!t.showShirt);
				}
				break;
			case EAnimatrixAction::CycleStageSkinLinks:
				if (mode == EAnimatrixMode::ShirtDesign || mode == EAnimatrixMode::OutfitDesign)
				{
					// A design screen draws its own shirt's links. The track's stage must not rebuild its scene list here, as that would replace this screen's scene with the track
					if (auto* gs = ActiveGarmentStage())
					{
						GarmentDesignTelemetry gt{};
						gs->GetTelemetry(gt);
						gs->SetSkinLinkDebug((gt.skinLinkDebug + 1) % 3);
					}
				}
				else if (mode == EAnimatrixMode::Cloth)
				{
					ClothTelemetry ct;
					clothStage->GetTelemetry(ct);
					clothStage->SetSkinLinkDebug((ct.skinLinkDebug + 1) % 3);
				}
				else
				{
					StageTelemetry t;
					ReadApparelTelemetry(t);
					stage->SetSkinLinkDebug((t.skinLinkDebug + 1) % 3);
				}
				break;
			case EAnimatrixAction::TabStage: SetMode(EAnimatrixMode::Locomotion); gui->SelectTab(EPanelTab::Stage); UpdateHighlight(); break;
			case EAnimatrixAction::TabWalk: SetMode(EAnimatrixMode::Locomotion); gui->SelectTab(EPanelTab::Walk); UpdateHighlight(); break;
			case EAnimatrixAction::TabRun: SetMode(EAnimatrixMode::Locomotion); gui->SelectTab(EPanelTab::Run); UpdateHighlight(); break;
			case EAnimatrixAction::TabBody: SetMode(EAnimatrixMode::Locomotion); gui->SelectTab(EPanelTab::Body); UpdateHighlight(); break;
			case EAnimatrixAction::TabShirt: SetMode(EAnimatrixMode::Locomotion); gui->SelectTab(EPanelTab::Shirt); UpdateHighlight(); break;
			case EAnimatrixAction::ResetStageShirt:
				ApplyShirtSettings(ShirtSettings());
				break;
			case EAnimatrixAction::ShirtSleeveMatch: ApplyShirtSleeveColour(EGarmentColour::MatchBodice); break;
			case EAnimatrixAction::ShirtSleeveWhite: ApplyShirtSleeveColour(EGarmentColour::White); break;
			case EAnimatrixAction::ShirtSleeveBlack: ApplyShirtSleeveColour(EGarmentColour::Black); break;
			case EAnimatrixAction::ShirtSleeveRed:   ApplyShirtSleeveColour(EGarmentColour::Red); break;
			case EAnimatrixAction::ShirtSleeveBlue:  ApplyShirtSleeveColour(EGarmentColour::Blue); break;
			case EAnimatrixAction::ShirtSleeveGreen: ApplyShirtSleeveColour(EGarmentColour::Green); break;
			case EAnimatrixAction::ShirtSleeveNavy:  ApplyShirtSleeveColour(EGarmentColour::Navy); break;
			case EAnimatrixAction::ShirtSleeveGold:  ApplyShirtSleeveColour(EGarmentColour::Gold); break;
			case EAnimatrixAction::ShirtCuffMatch: ApplyShirtCuffColour(EGarmentColour::MatchBodice); break;
			case EAnimatrixAction::ShirtCuffWhite: ApplyShirtCuffColour(EGarmentColour::White); break;
			case EAnimatrixAction::ShirtCuffBlack: ApplyShirtCuffColour(EGarmentColour::Black); break;
			case EAnimatrixAction::ShirtCuffRed: ApplyShirtCuffColour(EGarmentColour::Red); break;
			case EAnimatrixAction::ShirtCuffBlue: ApplyShirtCuffColour(EGarmentColour::Blue); break;
			case EAnimatrixAction::ShirtCuffGreen: ApplyShirtCuffColour(EGarmentColour::Green); break;
			case EAnimatrixAction::ShirtCuffNavy: ApplyShirtCuffColour(EGarmentColour::Navy); break;
			case EAnimatrixAction::ShirtCuffGold: ApplyShirtCuffColour(EGarmentColour::Gold); break;
			case EAnimatrixAction::ShirtBodyDefault: ApplyShirtBodyColour(EGarmentColour::MatchBodice); break;
			case EAnimatrixAction::ShirtBodyWhite:   ApplyShirtBodyColour(EGarmentColour::White); break;
			case EAnimatrixAction::ShirtBodyBlack:   ApplyShirtBodyColour(EGarmentColour::Black); break;
			case EAnimatrixAction::ShirtBodyRed:     ApplyShirtBodyColour(EGarmentColour::Red); break;
			case EAnimatrixAction::ShirtBodyBlue:    ApplyShirtBodyColour(EGarmentColour::Blue); break;
			case EAnimatrixAction::ShirtBodyGreen:   ApplyShirtBodyColour(EGarmentColour::Green); break;
			case EAnimatrixAction::ShirtBodyNavy:    ApplyShirtBodyColour(EGarmentColour::Navy); break;
			case EAnimatrixAction::ShirtBodyGold:    ApplyShirtBodyColour(EGarmentColour::Gold); break;
			case EAnimatrixAction::ShirtWeavePlain:       ApplyShirtWeave(EShirtWeave::Plain); break;
			case EAnimatrixAction::ShirtWeaveTwill:       ApplyShirtWeave(EShirtWeave::Twill); break;
			case EAnimatrixAction::ShirtWeaveHerringbone: ApplyShirtWeave(EShirtWeave::Herringbone); break;
			case EAnimatrixAction::ShirtWeaveBasket:      ApplyShirtWeave(EShirtWeave::Basket); break;
			case EAnimatrixAction::ShirtCollarNone:   ApplyShirtCollar(EShirtCollar::None); break;
			case EAnimatrixAction::ShirtCollarCollar: ApplyShirtCollar(EShirtCollar::Collar); break;
			case EAnimatrixAction::ShirtCollarLapel:  ApplyShirtCollar(EShirtCollar::Lapel); break;
			case EAnimatrixAction::ShirtFrontClosed:  ApplyShirtFront(EShirtFront::Closed); break;
			case EAnimatrixAction::ShirtFrontOpen:    ApplyShirtFront(EShirtFront::Open); break;
			case EAnimatrixAction::ShirtBoningNone:       ApplyShirtBoning(EShirtBoning::None); break;
			case EAnimatrixAction::ShirtBoningSeams:      ApplyShirtBoning(EShirtBoning::Seams); break;
			case EAnimatrixAction::ShirtBoningPrincess:   ApplyShirtBoning(EShirtBoning::Princess); break;
			case EAnimatrixAction::ShirtBoningHorizontal: ApplyShirtBoning(EShirtBoning::Horizontal); break;
			case EAnimatrixAction::ShirtBoningChevron:    ApplyShirtBoning(EShirtBoning::Chevron); break;
			case EAnimatrixAction::ShirtBoningDiamond:    ApplyShirtBoning(EShirtBoning::Diamond); break;
			case EAnimatrixAction::ShirtTuckUntucked:
			case EAnimatrixAction::ShirtTuckTucked:
				{
					ShirtSettings s = CurrentShirtSettings();
					s.tucked = action == EAnimatrixAction::ShirtTuckTucked;
					ApplyShirtSettings(s);
				}
				break;
			case EAnimatrixAction::ShirtMesh10k:  ApplyShirtMeshDensity(0); break;
			case EAnimatrixAction::ShirtMesh20k:  ApplyShirtMeshDensity(1); break;
			case EAnimatrixAction::ShirtMesh40k:  ApplyShirtMeshDensity(2); break;
			case EAnimatrixAction::ShirtMesh80k:  ApplyShirtMeshDensity(3); break;
			case EAnimatrixAction::ShirtMesh160k: ApplyShirtMeshDensity(4); break;
			case EAnimatrixAction::ShirtMesh320k: ApplyShirtMeshDensity(5); break;
			case EAnimatrixAction::ShirtMesh640k: ApplyShirtMeshDensity(6); break;
			case EAnimatrixAction::ToggleStageTrousers:
				{
					StageTelemetry t;
					ReadApparelTelemetry(t);
					bool isShown = !t.showTrousers;
					if (EditingOpponentApparel())
					{
						weaponStage->SetApparelToOpponent(true);
						weaponStage->SetShowTrousers(isShown);
						weaponStage->SetApparelToOpponent(false);
					}
					else
					{
						stage->SetShowTrousers(isShown);
						weaponStage->SetShowTrousers(isShown);
						clothStage->SetShowTrousers(isShown);
					}
				}
				break;
			case EAnimatrixAction::ToggleStageTights:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					bool isShown = !t.showTights;
					if (EditingOpponentApparel())
					{
						weaponStage->SetApparelToOpponent(true);
						weaponStage->SetShowTights(isShown);
						weaponStage->SetApparelToOpponent(false);
					}
					else
					{
						stage->SetShowTights(isShown);
						weaponStage->SetShowTights(isShown);
						clothStage->SetShowTights(isShown);
					}
				}
				break;
			case EAnimatrixAction::TightsColourBlack:
			case EAnimatrixAction::TightsColourNavy:
			case EAnimatrixAction::TightsColourRed:
			case EAnimatrixAction::TightsColourWhite:
			case EAnimatrixAction::TightsColourGreen:
			case EAnimatrixAction::TightsColourBlue:
			case EAnimatrixAction::TightsColourGold:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					TightsSettings tg = t.tights;
					tg.useCustomColour = false;
					tg.colour = action == EAnimatrixAction::TightsColourNavy ? EGarmentColour::Navy : action == EAnimatrixAction::TightsColourRed ? EGarmentColour::Red : action == EAnimatrixAction::TightsColourWhite ? EGarmentColour::White : action == EAnimatrixAction::TightsColourGreen ? EGarmentColour::Green : action == EAnimatrixAction::TightsColourBlue ? EGarmentColour::Blue : action == EAnimatrixAction::TightsColourGold ? EGarmentColour::Gold : EGarmentColour::Black;
					ApplyTightsSettings(tg, mode != EAnimatrixMode::TightsDesign);
				}
				break;
			case EAnimatrixAction::ToggleStageBodywear:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					bool isShown = !t.showBodywear;
					if (EditingOpponentApparel())
					{
						weaponStage->SetApparelToOpponent(true);
						weaponStage->SetShowBodywear(isShown);
						weaponStage->SetApparelToOpponent(false);
					}
					else
					{
						stage->SetShowBodywear(isShown);
						weaponStage->SetShowBodywear(isShown);
						clothStage->SetShowBodywear(isShown);
					}
				}
				break;
			case EAnimatrixAction::BodywearStyleVCutBriefs:
			case EAnimatrixAction::BodywearStyleVCutSwimsuit:
			case EAnimatrixAction::BodywearStyleLeotard:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					bw.style = action == EAnimatrixAction::BodywearStyleVCutSwimsuit ? EBodywearStyle::VCutSwimsuit : action == EAnimatrixAction::BodywearStyleLeotard ? EBodywearStyle::Leotard : EBodywearStyle::VCutBriefs;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			case EAnimatrixAction::BodywearLeotardSleeveSleeveless:
			case EAnimatrixAction::BodywearLeotardSleeveCap:
			case EAnimatrixAction::BodywearLeotardSleeveShort:
			case EAnimatrixAction::BodywearLeotardSleeveLong:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					if (bw.style == EBodywearStyle::Leotard && bw.leotardNeckline == ELeotardNeckline::Halter) break; // Halter is always sleeveless; keep the stored choice
					bw.leotardSleeve = action == EAnimatrixAction::BodywearLeotardSleeveCap ? ELeotardSleeve::Cap : action == EAnimatrixAction::BodywearLeotardSleeveShort ? ELeotardSleeve::Short : action == EAnimatrixAction::BodywearLeotardSleeveLong ? ELeotardSleeve::Long : ELeotardSleeve::Sleeveless;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			case EAnimatrixAction::BodywearMeshBodysuitOff:
			case EAnimatrixAction::BodywearMeshBodysuitSleeveless:
			case EAnimatrixAction::BodywearMeshBodysuitOn:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					bw.leotardMeshBodysuit = action != EAnimatrixAction::BodywearMeshBodysuitOff;
					bw.meshBodysuitSleeves = action == EAnimatrixAction::BodywearMeshBodysuitOn ? Apparel::EMeshBodysuitSleeves::Sleeved : Apparel::EMeshBodysuitSleeves::Sleeveless;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			case EAnimatrixAction::BodywearMeshBodysuitMatchSkin:
			{
				EnsureNeckSkinSampled();
				if (hasSampledNeckSkin)
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					bw.meshBodysuitColour = sampledNeckSkin;
					meshBodysuitColourChosen[EditingOpponentApparel() ? 1 : 0] = false;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			}
			case EAnimatrixAction::BodywearLeotardNecklineScoop:
			case EAnimatrixAction::BodywearLeotardNecklineCrew:
			case EAnimatrixAction::BodywearLeotardNecklineVNeck:
			case EAnimatrixAction::BodywearLeotardNecklineSquare:
			case EAnimatrixAction::BodywearLeotardNecklineSweetheart:
			case EAnimatrixAction::BodywearLeotardNecklineHalter:
			case EAnimatrixAction::BodywearLeotardNecklineTurtleneck:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					bw.leotardNeckline =
						action == EAnimatrixAction::BodywearLeotardNecklineCrew ? ELeotardNeckline::Crew :
						action == EAnimatrixAction::BodywearLeotardNecklineVNeck ? ELeotardNeckline::VNeck :
						action == EAnimatrixAction::BodywearLeotardNecklineSquare ? ELeotardNeckline::Square :
						action == EAnimatrixAction::BodywearLeotardNecklineSweetheart ? ELeotardNeckline::Sweetheart :
						action == EAnimatrixAction::BodywearLeotardNecklineHalter ? ELeotardNeckline::Halter :
						action == EAnimatrixAction::BodywearLeotardNecklineTurtleneck ? ELeotardNeckline::Turtleneck :
						ELeotardNeckline::Scoop;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			case EAnimatrixAction::BodywearMeshTopNone:
			case EAnimatrixAction::BodywearMeshTopSleeveless:
			case EAnimatrixAction::BodywearMeshTopSleeved:
			case EAnimatrixAction::BodywearMeshTopUnderbust:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					bw.swimsuitMeshTop = action == EAnimatrixAction::BodywearMeshTopSleeveless ? ESwimsuitMeshTop::Sleeveless
						: action == EAnimatrixAction::BodywearMeshTopSleeved ? ESwimsuitMeshTop::Sleeved
						: action == EAnimatrixAction::BodywearMeshTopUnderbust ? ESwimsuitMeshTop::UnderbustTurtleneck
						: ESwimsuitMeshTop::None;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			case EAnimatrixAction::ModelMorphWaistNip0:
			case EAnimatrixAction::ModelMorphWaistNip4:
			case EAnimatrixAction::ModelMorphWaistNip7:
			case EAnimatrixAction::ModelMorphWaistNip10:
				{
					int32 party = EditingOpponentApparel() ? 1 : 0;
					DollMorphSettings morph = ReadMorphForParty(party);
					morph.waistNipPercent = action == EAnimatrixAction::ModelMorphWaistNip4 ? 4
						: action == EAnimatrixAction::ModelMorphWaistNip7 ? 7
						: action == EAnimatrixAction::ModelMorphWaistNip10 ? 10
						: 0;
					QueueFighterMorph(party, morph, "");
				}
				break;
			case EAnimatrixAction::HeadwearNone:
			case EAnimatrixAction::HeadwearBowler:
			case EAnimatrixAction::HeadwearTopHat:
			case EAnimatrixAction::HeadwearArmet:
			case EAnimatrixAction::HeadwearBascinet:
			case EAnimatrixAction::HeadwearPokeBonnet:
			case EAnimatrixAction::HeadwearSpoonBonnet:
			case EAnimatrixAction::HeadwearCapoteBonnet:
			case EAnimatrixAction::ToggleArmourCuirass:
			case EAnimatrixAction::ToggleArmourShoulderStraps:
			case EAnimatrixAction::ToggleArmourCuisse:
			case EAnimatrixAction::ToggleArmourPoleyn:
			case EAnimatrixAction::ToggleArmourGreave:
			case EAnimatrixAction::ToggleArmourRerebrace:
			case EAnimatrixAction::ToggleArmourCouter:
			case EAnimatrixAction::ToggleArmourVambrace:
			case EAnimatrixAction::ToggleArmourGauntlets:
			case EAnimatrixAction::ToggleArmourSabatons:
			case EAnimatrixAction::ShieldNone:
			case EAnimatrixAction::ShieldBuckler:
			case EAnimatrixAction::ShieldHeater:
			case EAnimatrixAction::ShieldKite:
			case EAnimatrixAction::ShieldRound:
			case EAnimatrixAction::MailNone:
			case EAnimatrixAction::MailChainmail:
			case EAnimatrixAction::MailScale:
		case EAnimatrixAction::ButtonsSleeveOff:
		case EAnimatrixAction::ButtonsSleeveOn:
		case EAnimatrixAction::ButtonsShirtOff:
		case EAnimatrixAction::ButtonsShirtOn:
		case EAnimatrixAction::ButtonsCollarOff:
		case EAnimatrixAction::ButtonsCollarOn:
		case EAnimatrixAction::ButtonsHalterOff:
		case EAnimatrixAction::ButtonsHalterOn:
		case EAnimatrixAction::ButtonsHalterAuto:
		case EAnimatrixAction::BodywearClosureAuto:
		case EAnimatrixAction::BodywearClosureButtons:
		case EAnimatrixAction::BodywearClosureZip:
		case EAnimatrixAction::BodywearClosureNone:
		case EAnimatrixAction::ZipperMetalBrass:
		case EAnimatrixAction::ZipperMetalNickel:
		case EAnimatrixAction::ZipperMetalGunmetal:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					ArmourSettings ar = t.armour;
					switch (action)
					{
					case EAnimatrixAction::HeadwearNone: ar.headwear.type = EHeadwearType::None; break;
					case EAnimatrixAction::HeadwearBowler: ar.headwear.type = EHeadwearType::Bowler; break;
					case EAnimatrixAction::HeadwearTopHat: ar.headwear.type = EHeadwearType::TopHat; break;
					case EAnimatrixAction::HeadwearArmet: ar.headwear.type = EHeadwearType::Armet; break;
					case EAnimatrixAction::HeadwearBascinet: ar.headwear.type = EHeadwearType::Bascinet; break;
					case EAnimatrixAction::HeadwearPokeBonnet: ar.headwear.type = EHeadwearType::PokeBonnet; break;
					case EAnimatrixAction::HeadwearSpoonBonnet: ar.headwear.type = EHeadwearType::SpoonBonnet; break;
					case EAnimatrixAction::HeadwearCapoteBonnet: ar.headwear.type = EHeadwearType::CapoteBonnet; break;
					case EAnimatrixAction::ToggleArmourCuirass: ar.showCuirass = !ar.showCuirass; break;
					case EAnimatrixAction::ToggleArmourShoulderStraps: ar.showShoulderStraps = !ar.showShoulderStraps; break;
					case EAnimatrixAction::ToggleArmourCuisse: ar.showCuisse = !ar.showCuisse; break;
					case EAnimatrixAction::ToggleArmourPoleyn: ar.showPoleyn = !ar.showPoleyn; break;
					case EAnimatrixAction::ToggleArmourGreave: ar.showGreave = !ar.showGreave; break;
					case EAnimatrixAction::ToggleArmourRerebrace: ar.showRerebrace = !ar.showRerebrace; break;
					case EAnimatrixAction::ToggleArmourCouter: ar.showCouter = !ar.showCouter; break;
					case EAnimatrixAction::ToggleArmourVambrace: ar.showVambrace = !ar.showVambrace; break;
					case EAnimatrixAction::ToggleArmourGauntlets: ar.showGauntlets = !ar.showGauntlets; break;
					case EAnimatrixAction::ToggleArmourSabatons: ar.showSabatons = !ar.showSabatons; break;
					case EAnimatrixAction::ShieldNone: ar.shieldType = ArmourSettings::EShieldType::None; break;
					case EAnimatrixAction::ShieldBuckler: ar.shieldType = ArmourSettings::EShieldType::Buckler; break;
					case EAnimatrixAction::ShieldHeater: ar.shieldType = ArmourSettings::EShieldType::Heater; break;
					case EAnimatrixAction::ShieldKite: ar.shieldType = ArmourSettings::EShieldType::Kite; break;
					case EAnimatrixAction::ShieldRound: ar.shieldType = ArmourSettings::EShieldType::Round; break;
					case EAnimatrixAction::MailNone: ar.mailType = ArmourSettings::EMailType::None; break;
					case EAnimatrixAction::MailChainmail: ar.mailType = ArmourSettings::EMailType::Chainmail; break;
					case EAnimatrixAction::MailScale: ar.mailType = ArmourSettings::EMailType::Scale; break;
				case EAnimatrixAction::ButtonsSleeveOff: ar.buttons.sleeveEnds = false; break;
				case EAnimatrixAction::ButtonsSleeveOn: ar.buttons.sleeveEnds = true; break;
				case EAnimatrixAction::ButtonsShirtOff: ar.buttons.shirtFront = false; break;
				case EAnimatrixAction::ButtonsShirtOn: ar.buttons.shirtFront = true; break;
				case EAnimatrixAction::ButtonsCollarOff: ar.buttons.collar = false; break;
				case EAnimatrixAction::ButtonsCollarOn: ar.buttons.collar = true; break;
				case EAnimatrixAction::ButtonsHalterOff:
				case EAnimatrixAction::BodywearClosureNone:
					ar.buttons.bodywearClosure = ArmourSettings::EBodywearClosure::None;
					ar.buttons.halterAuto = false;
					ar.buttons.halterTop = false;
					break;
				case EAnimatrixAction::ButtonsHalterOn:
				case EAnimatrixAction::BodywearClosureButtons:
					ar.buttons.bodywearClosure = ArmourSettings::EBodywearClosure::Buttons;
					ar.buttons.halterAuto = false;
					ar.buttons.halterTop = true;
					break;
				case EAnimatrixAction::ButtonsHalterAuto:
				case EAnimatrixAction::BodywearClosureAuto:
					ar.buttons.bodywearClosure = ArmourSettings::EBodywearClosure::Auto;
					ar.buttons.halterAuto = true;
					ar.buttons.halterTop = false;
					break;
				case EAnimatrixAction::BodywearClosureZip:
					ar.buttons.bodywearClosure = ArmourSettings::EBodywearClosure::Zip;
					ar.buttons.halterAuto = false;
					ar.buttons.halterTop = false;
					break;
				case EAnimatrixAction::ZipperMetalBrass: ar.buttons.zipperMetal = ArmourSettings::EZipperMetal::Brass; break;
				case EAnimatrixAction::ZipperMetalNickel: ar.buttons.zipperMetal = ArmourSettings::EZipperMetal::Nickel; break;
				case EAnimatrixAction::ZipperMetalGunmetal: ar.buttons.zipperMetal = ArmourSettings::EZipperMetal::Gunmetal; break;
					default: break;
					}
					ApplyArmourSettings(ar);
				}
				break;
			case EAnimatrixAction::BodywearColourBlack:
			case EAnimatrixAction::BodywearColourNavy:
			case EAnimatrixAction::BodywearColourRed:
			case EAnimatrixAction::BodywearColourWhite:
			case EAnimatrixAction::BodywearColourGreen:
			case EAnimatrixAction::BodywearColourBlue:
			case EAnimatrixAction::BodywearColourGold:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					BodywearSettings bw = t.bodywear;
					bw.useCustomColour = false;
					bw.colour = action == EAnimatrixAction::BodywearColourNavy ? EGarmentColour::Navy : action == EAnimatrixAction::BodywearColourRed ? EGarmentColour::Red : action == EAnimatrixAction::BodywearColourWhite ? EGarmentColour::White : action == EAnimatrixAction::BodywearColourGreen ? EGarmentColour::Green : action == EAnimatrixAction::BodywearColourBlue ? EGarmentColour::Blue : action == EAnimatrixAction::BodywearColourGold ? EGarmentColour::Gold : EGarmentColour::Black;
					ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				}
				break;
			case EAnimatrixAction::ShoeUpperNone:
			case EAnimatrixAction::ShoeUpperShoe:
			case EAnimatrixAction::ShoeUpperOpenToe:
			case EAnimatrixAction::ShoeUpperSandal:
			case EAnimatrixAction::ShoeUpperBoot:
			case EAnimatrixAction::ShoeUpperHeeledShoe:
			case EAnimatrixAction::ShoeUpperWellington:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.upperStyle = action == EAnimatrixAction::ShoeUpperNone ? EShoeUpperStyle::None : action == EAnimatrixAction::ShoeUpperShoe ? EShoeUpperStyle::Shoe : action == EAnimatrixAction::ShoeUpperOpenToe ? EShoeUpperStyle::OpenToe : action == EAnimatrixAction::ShoeUpperBoot ? EShoeUpperStyle::Boot : action == EAnimatrixAction::ShoeUpperHeeledShoe ? EShoeUpperStyle::HeeledShoe : action == EAnimatrixAction::ShoeUpperWellington ? EShoeUpperStyle::Wellington : EShoeUpperStyle::Sandal;
				ApplySolesSettings(s);
			}
			break;
			case EAnimatrixAction::FootwearNone:
			{
				if (hasSavedFootwearBeforeSabaton)
				{
					hasSavedFootwearBeforeSabaton = false;
					ArmourSettings ar = config.clothing.armour;
					ar.showSabatons = false;
					ApplyArmourSettings(ar);
				}
				ApplyShowSoles(false);
			}
			break;
			case EAnimatrixAction::FootwearSolesOnly:
			case EAnimatrixAction::FootwearShoe:
			case EAnimatrixAction::FootwearOpenToe:
			case EAnimatrixAction::FootwearSandal:
			case EAnimatrixAction::FootwearBoot:
			case EAnimatrixAction::FootwearHeeledShoe:
			case EAnimatrixAction::FootwearWellington:
			{
				if (hasSavedFootwearBeforeSabaton)
				{
					hasSavedFootwearBeforeSabaton = false;
					ArmourSettings ar = config.clothing.armour;
					ar.showSabatons = false;
					ApplyArmourSettings(ar);
				}
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.upperStyle = action == EAnimatrixAction::FootwearSolesOnly ? EShoeUpperStyle::None
					: action == EAnimatrixAction::FootwearShoe ? EShoeUpperStyle::Shoe
					: action == EAnimatrixAction::FootwearOpenToe ? EShoeUpperStyle::OpenToe
					: action == EAnimatrixAction::FootwearBoot ? EShoeUpperStyle::Boot
					: action == EAnimatrixAction::FootwearHeeledShoe ? EShoeUpperStyle::HeeledShoe
					: action == EAnimatrixAction::FootwearWellington ? EShoeUpperStyle::Wellington
					: EShoeUpperStyle::Sandal;
				ApplySolesSettings(s);
				if (!t.showSoles)
				{
					ApplyShowSoles(true);
				}
			}
			break;
			case EAnimatrixAction::ShoeToeCapQuartic:
			case EAnimatrixAction::ShoeToeCapConcentric:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.toeCapMode = action == EAnimatrixAction::ShoeToeCapConcentric ? EShoeToeCapMode::Concentric : EShoeToeCapMode::Quartic;
				ApplySolesSettings(s);
			}
			break;
			case EAnimatrixAction::ShoeMatchFootTop:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.matchFootTop = !s.matchFootTop;
				ApplySolesSettings(s);
			}
			break;
			case EAnimatrixAction::ShoeWellingtonToeCap:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.wellingtonToeCap = !s.wellingtonToeCap;
				ApplySolesSettings(s);
			}
			break;
			case EAnimatrixAction::ToggleStageSoles:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					bool isShown = !t.showSoles;
					if (EditingOpponentApparel())
					{
						weaponStage->SetApparelToOpponent(true);
						weaponStage->SetShowSoles(isShown);
						weaponStage->SetApparelToOpponent(false);
					}
					else
					{
						stage->SetShowSoles(isShown);
						weaponStage->SetShowSoles(isShown);
						clothStage->SetShowSoles(isShown);
					}
				}
				break;
			case EAnimatrixAction::CycleTrouserSkinLinks:
				{
					StageTelemetry t{};
					ReadApparelTelemetry(t);
					int32 next = (t.trouserSkinLinkDebug + 1) % 3;
					if (EditingOpponentApparel())
					{
						weaponStage->SetApparelToOpponent(true);
						weaponStage->SetTrouserSkinLinkDebug(next);
						weaponStage->SetApparelToOpponent(false);
					}
					else
					{
						stage->SetTrouserSkinLinkDebug(next);
						weaponStage->SetTrouserSkinLinkDebug(next);
						clothStage->SetTrouserSkinLinkDebug(next);
					}
				}
				break;
			case EAnimatrixAction::TrouserLengthShorts: ApplyTrouserChoice(0, 0); break;
			case EAnimatrixAction::TrouserLengthKnee: ApplyTrouserChoice(0, 1); break;
			case EAnimatrixAction::TrouserLengthCapri: ApplyTrouserChoice(0, 2); break;
			case EAnimatrixAction::TrouserLengthFull: ApplyTrouserChoice(0, 3); break;
			case EAnimatrixAction::TrouserFitLoose: ApplyTrouserChoice(1, 0); break;
			case EAnimatrixAction::TrouserFitRegular: ApplyTrouserChoice(1, 1); break;
			case EAnimatrixAction::TrouserFitFitted: ApplyTrouserChoice(1, 2); break;
			case EAnimatrixAction::TrouserColourNavy: ApplyTrouserChoice(2, 0); break;
			case EAnimatrixAction::TrouserColourBlack: ApplyTrouserChoice(2, 1); break;
			case EAnimatrixAction::TrouserColourGrey: ApplyTrouserChoice(2, 2); break;
			case EAnimatrixAction::TrouserColourKhaki: ApplyTrouserChoice(2, 3); break;
			case EAnimatrixAction::TrouserWeavePlain: ApplyTrouserChoice(3, 0); break;
			case EAnimatrixAction::TrouserWeaveTwill: ApplyTrouserChoice(3, 1); break;
			case EAnimatrixAction::TrouserWeaveHerringbone: ApplyTrouserChoice(3, 2); break;
			case EAnimatrixAction::TrouserWeaveBasket: ApplyTrouserChoice(3, 3); break;
			case EAnimatrixAction::TrouserBoningSeams:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				TrousersSettings s = t.trousers;
				s.boningSeams = !s.boningSeams;
				ApplyTrousersSettings(s);
			}
			break;
			case EAnimatrixAction::TrouserBoningPockets:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				TrousersSettings s = t.trousers;
				s.boningPockets = !s.boningPockets;
				ApplyTrousersSettings(s);
			}
			break;
			case EAnimatrixAction::ShirtPresetTee:
			case EAnimatrixAction::ShirtPresetCrop:
			case EAnimatrixAction::ShirtPresetLongSleeve:
			case EAnimatrixAction::ShirtPresetFitted:
			case EAnimatrixAction::ShirtPresetLoose:
			{
				// A preset sets the cut and keeps the colours, weave, collar and mesh density
				ShirtSettings s = CurrentShirtSettings();
				EGarmentColour bodyCol = s.bodyColour;
				EGarmentColour colour = s.sleeveColour;
				EGarmentColour cuff = s.cuffColour;
				float cuffHeight = s.cuffHeight;
				EShirtWeave weave = s.weave;
				EShirtCollar collar = s.collar;
				EShirtFront front = s.front;
				EShirtBoning boning = s.boning;
				int32 meshExp = s.meshDensityExp;
				ShirtSettings before = s;
				s = ShirtSettings();
				s.bodyColour = bodyCol;
				s.sleeveColour = colour;
			s.useCustomSleeveColour = false;
				s.cuffColour = cuff;
				s.cuffHeight = cuffHeight;
				s.weave = weave;
				s.collar = collar;
				s.front = front;
				s.boning = boning;
				s.meshDensityExp = meshExp;
				s.useCustomBodyColour = before.useCustomBodyColour; s.customBodyColour = before.customBodyColour;
				s.useCustomSleeveColour = before.useCustomSleeveColour; s.customSleeveColour = before.customSleeveColour;
				s.useCustomCuffColour = before.useCustomCuffColour; s.customCuffColour = before.customCuffColour;
				if (action == EAnimatrixAction::ShirtPresetCrop)
				{
					s.lengthBelowWaist = -0.08f;
					s.sleeveLength = 0.35f;
				}
				else if (action == EAnimatrixAction::ShirtPresetLongSleeve)
				{
					s.lengthBelowWaist = 0.10f;
					s.sleeveLength = 1.90f;
					s.wristTaper = 0.3f;
				}
				else if (action == EAnimatrixAction::ShirtPresetFitted)
				{
					s.fit = 0.7f;
					s.upperArmTaper = 0.5f;
					s.wristTaper = 0.5f;
				}
				else if (action == EAnimatrixAction::ShirtPresetLoose)
				{
					s.fit = -0.7f;
					s.upperArmTaper = -0.6f;
					s.wristTaper = -0.5f;
				}
				ApplyShirtSettings(s);
				break;
			}
			case EAnimatrixAction::FileMenu: gui->SetKeyFramesMenuOpen(false); gui->SetFileMenuOpen(!gui->IsFileMenuOpen()); break;
			case EAnimatrixAction::KeyFramesMenu: gui->SetFileMenuOpen(false); gui->SetKeyFramesMenuOpen(!gui->IsKeyFramesMenuOpen()); break;
			case EAnimatrixAction::FileLoad: gui->SetFileMenuOpen(false); FileLoad(); break;
			case EAnimatrixAction::FileSave: gui->SetFileMenuOpen(false); FileSave(); break;
			case EAnimatrixAction::FileExit: gui->SetFileMenuOpen(false); Exit(); break;
			case EAnimatrixAction::ModeLocomotion: SetMode(EAnimatrixMode::Locomotion); break;
			case EAnimatrixAction::ModeFace: SetMode(EAnimatrixMode::Face); break;
			case EAnimatrixAction::ModeWeapons: SetMode(EAnimatrixMode::Weapons); break;
			case EAnimatrixAction::ModeCloth: SetMode(EAnimatrixMode::Cloth); break;
			case EAnimatrixAction::ModeShoeDesign: SetMode(EAnimatrixMode::ShoeDesign); break;
			case EAnimatrixAction::ShoeViewReset: shoeStage->ResetView(); ReleaseCameraKeys(); break;
			case EAnimatrixAction::ShoeLegOpaque: shoeStage->SetLegMode(Apparel::ELegDisplayMode::Opaque); break;
			case EAnimatrixAction::ShoeLegTranslucent: shoeStage->SetLegMode(Apparel::ELegDisplayMode::Translucent); break;
			case EAnimatrixAction::ShoeLegTranslucentWire: shoeStage->SetLegMode(Apparel::ELegDisplayMode::TranslucentWire); break;
			case EAnimatrixAction::ShoeLegWireframe: shoeStage->SetLegMode(Apparel::ELegDisplayMode::Wireframe); break;
			case EAnimatrixAction::ShoeLegHidden: shoeStage->SetLegMode(Apparel::ELegDisplayMode::Hidden); break;
			case EAnimatrixAction::ToggleShoeBones: { ShoeDesignTelemetry st; shoeStage->GetTelemetry(st); shoeStage->SetShowBones(!st.showBones); break; }
			case EAnimatrixAction::ToggleShoeNormals: { ShoeDesignTelemetry st; shoeStage->GetTelemetry(st); shoeStage->SetShowNormals(!st.showNormals); break; }
			case EAnimatrixAction::ToggleShoeWinding: { ShoeDesignTelemetry st; shoeStage->GetTelemetry(st); shoeStage->SetShowWinding(!st.showWinding); break; }
			case EAnimatrixAction::ToggleShoeWireOverlay: { ShoeDesignTelemetry st; shoeStage->GetTelemetry(st); shoeStage->SetShowWireframeOverlay(!st.showWireframeOverlay); break; }
			case EAnimatrixAction::ShoeLayersAllOpaque: shoeStage->SetAllLayersMode(Apparel::EShoeLayerRenderMode::Opaque); break;
			case EAnimatrixAction::ShoeLayersAllTranslucent: shoeStage->SetAllLayersMode(Apparel::EShoeLayerRenderMode::Translucent); break;
			case EAnimatrixAction::ShoeLayersAllWireframe: shoeStage->SetAllLayersMode(Apparel::EShoeLayerRenderMode::Wireframe); break;
			case EAnimatrixAction::ShoeLayerCycleSole: shoeStage->CycleLayerMode(Apparel::EShoeLayer::Sole); break;
			case EAnimatrixAction::ShoeLayerCycleUpperOuter: shoeStage->CycleLayerMode(Apparel::EShoeLayer::UpperOuter); break;
			case EAnimatrixAction::ShoeLayerCycleUpperInner: shoeStage->CycleLayerMode(Apparel::EShoeLayer::UpperInner); break;
			case EAnimatrixAction::ShoeLayerCycleRimCaps: shoeStage->CycleLayerMode(Apparel::EShoeLayer::RimCaps); break;
			case EAnimatrixAction::ShoeLayerCycleCollarRim: shoeStage->CycleLayerMode(Apparel::EShoeLayer::CollarRim); break;
			case EAnimatrixAction::ShoeLayerCycleQuarterWalls: shoeStage->CycleLayerMode(Apparel::EShoeLayer::QuarterWalls); break;
			case EAnimatrixAction::ModeShirtDesign: SetMode(EAnimatrixMode::ShirtDesign); break;
			case EAnimatrixAction::ModeTrousersDesign: SetMode(EAnimatrixMode::TrousersDesign); break;
			case EAnimatrixAction::ModeOutfitDesign: SetMode(EAnimatrixMode::OutfitDesign); break;
			case EAnimatrixAction::ModeTightsDesign: SetMode(EAnimatrixMode::TightsDesign); break;
			case EAnimatrixAction::ModeBodywearDesign: SetMode(EAnimatrixMode::BodywearDesign); break;
			case EAnimatrixAction::ModeKeyFramePose: SetMode(EAnimatrixMode::KeyFramePose); break;
			case EAnimatrixAction::ModeHairEditor: SetMode(EAnimatrixMode::HairEditor); break;
			case EAnimatrixAction::ModeBraidEditor: SetMode(EAnimatrixMode::BraidEditor); break;
			case EAnimatrixAction::BraidPatternPlain: { BraidEditorSettings bs = braidStage->Settings(); bs.pattern = EBraidPattern::Plain; braidStage->SetSettings(bs); break; }
			case EAnimatrixAction::BraidPatternRound4: { BraidEditorSettings bs = braidStage->Settings(); bs.pattern = EBraidPattern::Round4; braidStage->SetSettings(bs); break; }
			case EAnimatrixAction::BraidPatternFishtail: { BraidEditorSettings bs = braidStage->Settings(); bs.pattern = EBraidPattern::Fishtail; braidStage->SetSettings(bs); break; }
			case EAnimatrixAction::BraidPatternRope: { BraidEditorSettings bs = braidStage->Settings(); bs.pattern = EBraidPattern::Rope; braidStage->SetSettings(bs); break; }
			case EAnimatrixAction::BraidApplyTexture: braidStage->SetShowFibres(true); break;
			case EAnimatrixAction::BraidClearTexture: braidStage->SetShowFibres(false); break;
			case EAnimatrixAction::BraidViewReset: braidStage->ResetView(); ReleaseCameraKeys(); break;
			case EAnimatrixAction::ModeAnalysis:
			{
				RefreshSavedCombatLogs();
				SetMode(EAnimatrixMode::Analysis);
				break;
			}
			case EAnimatrixAction::CombatRecordToggle:
			{
				char st[256] = {};
				weaponStage->ToggleRecording(OUT st, sizeof(st));
				if (st[0]) SetStatus(st);
				break;
			}
			case EAnimatrixAction::CombatSnapshot:
			{
				char savedName[192] = {};
				char st[256] = {};
				if (weaponStage->SnapshotRecording(OUT savedName, sizeof(savedName), OUT st, sizeof(st)))
				{
					RefreshSavedCombatLogs(savedName);
				}
				if (st[0]) SetStatus(st);
				break;
			}
			case EAnimatrixAction::AnalysisRefreshLogs:
			{
				RefreshSavedCombatLogs();
				SetStatus("Combat log list refreshed.");
				break;
			}
			case EAnimatrixAction::AnalysisPlayPause:
				analysisStage->TogglePlayPause();
				break;
			case EAnimatrixAction::AnalysisStepBack:
				analysisStage->StepFrame(-1);
				break;
			case EAnimatrixAction::AnalysisStepForward:
				analysisStage->StepFrame(1);
				break;
			case EAnimatrixAction::AnalysisToggleLoop:
			{
				AnalysisTelemetry at;
				analysisStage->GetTelemetry(OUT at);
				analysisStage->SetLooping(!at.isLooping);
				break;
			}
			case EAnimatrixAction::AnalysisSaveLoop:
			{
				char savedName[192] = {};
				char st[256] = {};
				if (analysisStage->SaveLoopClip(OUT savedName, sizeof(savedName), OUT st, sizeof(st)))
				{
					RefreshSavedCombatLogs(savedName);
				}
				if (st[0]) SetStatus(st);
				break;
			}
			case EAnimatrixAction::AnalysisResetView:
				analysisStage->ResetView();
				break;
			case EAnimatrixAction::HairToggleShow: hairStage->SetShowHair(!hairStage->ShowHair()); break;
			case EAnimatrixAction::HairApplyCards: hairStage->ApplyToHairCards(); break;
			case EAnimatrixAction::HairCardAdd: hairStage->BeginPlantingCard(); break;
			case EAnimatrixAction::HairCardRemove: hairStage->RemoveSelectedCard(); break;
			case EAnimatrixAction::HairPartingNew: hairStage->BeginNewParting(); break;
			case EAnimatrixAction::HairPartingDelete: hairStage->DeleteSelectedParting(); break;
			case EAnimatrixAction::HairPartingMirror: hairStage->ToggleSelectedPartingMirror(); break;
			case EAnimatrixAction::HairPartingShow: hairStage->ToggleSelectedPartingShown(); break;
			case EAnimatrixAction::HairPartingGenerateLeft: hairStage->GenerateSelectedPartingSide(0); break;
			case EAnimatrixAction::HairPartingGenerateRight: hairStage->GenerateSelectedPartingSide(1); break;
			case EAnimatrixAction::HairPartingClearLeft: hairStage->ClearSelectedPartingSide(0); break;
			case EAnimatrixAction::HairPartingClearRight: hairStage->ClearSelectedPartingSide(1); break;
			case EAnimatrixAction::HairPartingFlowLeft: hairStage->BeginFlowSpline(0); break;
			case EAnimatrixAction::HairPartingFlowRight: hairStage->BeginFlowSpline(1); break;
			case EAnimatrixAction::HairPartingClearFlowLeft: hairStage->ClearFlowSpline(0); break;
			case EAnimatrixAction::HairPartingClearFlowRight: hairStage->ClearFlowSpline(1); break;
			case EAnimatrixAction::HairBunNew: hairStage->BeginNewBun(); break;
			case EAnimatrixAction::HairBunMove: hairStage->BeginMoveBun(); break;
			case EAnimatrixAction::HairBunDelete: hairStage->DeleteSelectedBun(); break;
			case EAnimatrixAction::HairBunGenerate: hairStage->GenerateSelectedBun(); break;
			case EAnimatrixAction::HairBunShapeRing:
			case EAnimatrixAction::HairBunShapePonytail:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.shape = action == EAnimatrixAction::HairBunShapePonytail ? 1 : 0;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixAction::HairBunSpecSave:
			{
				char nameBuf[96] = {};
				if (gui) gui->GetHairBunSpecNameText(OUT nameBuf, (int32)sizeof(nameBuf));
				if (hairStage->SaveBunSpec(nameBuf)) RefreshSavedHairLists();
				break;
			}
			case EAnimatrixAction::HairBunSpecLoad:
			{
				if (selectedBunSpecIdx >= 0 && (size_t)selectedBunSpecIdx < savedBunSpecs.size())
				{
					hairStage->LoadBunSpec(savedBunSpecs[(size_t)selectedBunSpecIdx].c_str());
				}
				break;
			}
			case EAnimatrixAction::HairStyleSaveSEXML:
			{
				char nameBuf[96] = {};
				if (gui) gui->GetHairStyleNameText(OUT nameBuf, (int32)sizeof(nameBuf));
				if (hairStage->SaveEditableHairStyle(nameBuf)) RefreshSavedHairLists();
				break;
			}
			case EAnimatrixAction::HairStyleSaveModel:
			{
				char nameBuf[96] = {};
				if (gui) gui->GetHairStyleNameText(OUT nameBuf, (int32)sizeof(nameBuf));
				if (hairStage->SaveBakedHairStyle(nameBuf)) RefreshSavedHairLists();
				break;
			}
			case EAnimatrixAction::HairStyleLoad:
			{
				if (selectedHairStyleIdx >= 0 && (size_t)selectedHairStyleIdx < savedHairStyles.size())
				{
					hairStage->LoadHairStyle(savedHairStyles[(size_t)selectedHairStyleIdx].fileName.c_str());
				}
				break;
			}
			case EAnimatrixAction::HairStyleRefresh:
				RefreshSavedHairLists();
				break;
			case EAnimatrixAction::MorphSave:
			{
				int32 party = EditingOpponentApparel() ? 1 : 0;
				char nameBuf[96] = {};
				if (gui) gui->GetMorphNameText(party, OUT nameBuf, (int32)sizeof(nameBuf));
				if (SaveMorphPreset(nameBuf, ClampMorph(ReadMorphForParty(party)))) RefreshSavedMorphs();
				break;
			}
			case EAnimatrixAction::MorphLoad:
			{
				int32 party = EditingOpponentApparel() ? 1 : 0;
				char nameBuf[96] = {};
				if (gui) gui->GetMorphNameText(party, OUT nameBuf, (int32)sizeof(nameBuf));
				DollMorphSettings morph;
				if (LoadMorphPreset(nameBuf, OUT morph))
				{
					QueueFighterMorph(party, morph, nameBuf);
					RefreshSavedMorphs();
				}
				break;
			}
			case EAnimatrixAction::HairStyleClearBaked:
				hairStage->ClearBakedView();
				break;
			case EAnimatrixAction::HairPartingMoveUp: hairStage->MoveSelectedPartingUp(); break;
			case EAnimatrixAction::HairPartingMoveDown: hairStage->MoveSelectedPartingDown(); break;
			case EAnimatrixAction::HairViewFront: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::Front); break;
			case EAnimatrixAction::HairViewBack: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::Back); break;
			case EAnimatrixAction::HairViewLeft: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::Left); break;
			case EAnimatrixAction::HairViewRight: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::Right); break;
			case EAnimatrixAction::HairViewFrontLeft: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::FrontLeft); break;
			case EAnimatrixAction::HairViewFrontRight: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::FrontRight); break;
			case EAnimatrixAction::HairViewBackThreeQuarter: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::BackThreeQuarter); break;
			case EAnimatrixAction::HairViewTop: SyncHairViewRect(); hairStage->SetViewAngle(EHairViewAngle::Top); break;
			case EAnimatrixAction::HairBraidChannelRGB: hairStage->SetBraidChannel(0); break;
			case EAnimatrixAction::HairBraidChannelR: hairStage->SetBraidChannel(1); break;
			case EAnimatrixAction::HairBraidChannelG: hairStage->SetBraidChannel(2); break;
			case EAnimatrixAction::HairBraidChannelB: hairStage->SetBraidChannel(3); break;
			case EAnimatrixAction::HairBraidChannelA: hairStage->SetBraidChannel(4); break;
			case EAnimatrixAction::HairBraidZoomAll: hairStage->SetBraidZoom(0); break;
			case EAnimatrixAction::HairBraidZoomColour: hairStage->SetBraidZoom(1); break;
			case EAnimatrixAction::HairBraidZoomNormal: hairStage->SetBraidZoom(2); break;
			case EAnimatrixAction::HairBraidZoomSRMF: hairStage->SetBraidZoom(3); break;
			case EAnimatrixAction::HairBraidZoomTangent: hairStage->SetBraidZoom(4); break;
			case EAnimatrixAction::HairPreviewColour:
			case EAnimatrixAction::HairPreviewNormal:
			case EAnimatrixAction::HairPreviewGloss:
			case EAnimatrixAction::HairPreviewAO:
			case EAnimatrixAction::HairPreviewTangent:
			{
				HairCardSettings hs = hairStage->CardSettings();
				hs.previewMap =
					action == EAnimatrixAction::HairPreviewNormal ? EHairMapPreview::Normal :
					action == EAnimatrixAction::HairPreviewGloss ? EHairMapPreview::Gloss :
					action == EAnimatrixAction::HairPreviewAO ? EHairMapPreview::AO :
					action == EAnimatrixAction::HairPreviewTangent ? EHairMapPreview::Tangent :
					EHairMapPreview::Colour;
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				break;
			}
			case EAnimatrixAction::PoseGroupFullBody: poseStage->SetBoneGroup(EPoseBoneGroup::FullBody); break;
			case EAnimatrixAction::PoseGroupHeadNeck: poseStage->SetBoneGroup(EPoseBoneGroup::HeadNeck); break;
			case EAnimatrixAction::PoseGroupLeftArm: poseStage->SetBoneGroup(EPoseBoneGroup::LeftArm); break;
			case EAnimatrixAction::PoseGroupRightArm: poseStage->SetBoneGroup(EPoseBoneGroup::RightArm); break;
			case EAnimatrixAction::PoseGroupLeftHand: poseStage->SetBoneGroup(EPoseBoneGroup::LeftHand); break;
			case EAnimatrixAction::PoseGroupRightHand: poseStage->SetBoneGroup(EPoseBoneGroup::RightHand); break;
			case EAnimatrixAction::PoseGroupLeftLeg: poseStage->SetBoneGroup(EPoseBoneGroup::LeftLeg); break;
			case EAnimatrixAction::PoseGroupRightLeg: poseStage->SetBoneGroup(EPoseBoneGroup::RightLeg); break;
			case EAnimatrixAction::PoseGroupLeftToes: poseStage->SetBoneGroup(EPoseBoneGroup::LeftToes); break;
			case EAnimatrixAction::PoseGroupRightToes: poseStage->SetBoneGroup(EPoseBoneGroup::RightToes); break;
			case EAnimatrixAction::PoseBonePrev: poseStage->CycleBone(-1); break;
			case EAnimatrixAction::PoseBoneNext: poseStage->CycleBone(1); break;
			case EAnimatrixAction::PoseResetBone: poseStage->ResetSelectedBone(); break;
			case EAnimatrixAction::PoseHandGripCylinder:
			case EAnimatrixAction::PoseHandFlatPalm:
			{
				PoseStageTelemetry handInfo;
				poseStage->GetTelemetry(OUT handInfo);
				if (handInfo.group == EPoseBoneGroup::LeftHand || handInfo.group == EPoseBoneGroup::RightHand)
				{
					poseStage->SetHandPose(handInfo.group == EPoseBoneGroup::LeftHand ? 0 : 1, action == EAnimatrixAction::PoseHandGripCylinder);
				}
				break;
			}
			case EAnimatrixAction::PoseResetGroup:
			case EAnimatrixAction::PoseResetAll:
			{
				gui->SetKeyFramesMenuOpen(false);
				bool resetAll = action == EAnimatrixAction::PoseResetAll;
				cstr question = resetAll ? "Are you sure you want to reset all bones of the pose?" : "Are you sure you want to reset the bones of the current group?";
				if (platform.plumbing.utilities.QueryYesNo(platform.os.mainWindow, question, "Are You Sure"))
				{
					if (resetAll) poseStage->ResetAllBones();
					else poseStage->ResetGroupBones();
				}
				break;
			}
			case EAnimatrixAction::PoseToggleRestrictToGroup:
			{
				PoseStageTelemetry pt;
				poseStage->GetTelemetry(pt);
				poseStage->SetRestrictToGroup(!pt.restrictToGroup);
				break;
			}
			case EAnimatrixAction::PoseToggleBones:
			{
				PoseStageTelemetry pt;
				poseStage->GetTelemetry(pt);
				poseStage->SetShowBones(!pt.showBones);
				break;
			}
			case EAnimatrixAction::PoseToggleSeeThrough:
			{
				PoseStageTelemetry pt;
				poseStage->GetTelemetry(pt);
				poseStage->SetBodyTranslucent(!pt.bodyTranslucent);
				break;
			}
			case EAnimatrixAction::PoseFocusGroup: poseStage->FocusActiveGroup(); ReleaseCameraKeys(); break;
			case EAnimatrixAction::PoseViewReset: poseStage->ResetView(); ReleaseCameraKeys(); break;
			case EAnimatrixAction::PoseSavedPrev: poseStage->CycleSavedPose(-1); break;
			case EAnimatrixAction::PoseSavedNext: poseStage->CycleSavedPose(1); break;
			case EAnimatrixAction::PoseNew: poseStage->NewPose(); break;
			case EAnimatrixAction::PoseSave:
			{
				char poseNameBuf[128] = {};
				gui->GetPoseNameText(OUT poseNameBuf, (int32)sizeof(poseNameBuf));
				char msg[320] = {};
				poseStage->SaveCurrentPose(poseNameBuf, OUT msg, sizeof(msg));
				SetStatus("%s", msg);
				break;
			}
			case EAnimatrixAction::PoseDelete:
			{
				char msg[320] = {};
				poseStage->DeleteSelectedPose(OUT msg, sizeof(msg));
				SetStatus("%s", msg);
				break;
			}
			case EAnimatrixAction::GarmentViewReset: if (auto* gs = ActiveGarmentStage()) { gs->ResetView(); ReleaseCameraKeys(); } break;
			case EAnimatrixAction::GarmentBodyOpaque: if (auto* gs = ActiveGarmentStage()) gs->SetBodyMode(Apparel::ELegDisplayMode::Opaque); break;
			case EAnimatrixAction::GarmentBodyTranslucent: if (auto* gs = ActiveGarmentStage()) gs->SetBodyMode(Apparel::ELegDisplayMode::Translucent); break;
			case EAnimatrixAction::GarmentBodyTranslucentWire: if (auto* gs = ActiveGarmentStage()) gs->SetBodyMode(Apparel::ELegDisplayMode::TranslucentWire); break;
			case EAnimatrixAction::GarmentBodyWireframe: if (auto* gs = ActiveGarmentStage()) gs->SetBodyMode(Apparel::ELegDisplayMode::Wireframe); break;
			case EAnimatrixAction::GarmentBodyHidden: if (auto* gs = ActiveGarmentStage()) gs->SetBodyMode(Apparel::ELegDisplayMode::Hidden); break;
			case EAnimatrixAction::ToggleGarmentBones: if (auto* gs = ActiveGarmentStage()) { GarmentDesignTelemetry gt; gs->GetTelemetry(gt); gs->SetShowBones(!gt.showBones); } break;
			case EAnimatrixAction::ToggleGarmentNormals: if (auto* gs = ActiveGarmentStage()) { GarmentDesignTelemetry gt; gs->GetTelemetry(gt); gs->SetShowNormals(!gt.showNormals); } break;
			case EAnimatrixAction::ToggleGarmentWinding: if (auto* gs = ActiveGarmentStage()) { GarmentDesignTelemetry gt; gs->GetTelemetry(gt); gs->SetShowWinding(!gt.showWinding); } break;
			case EAnimatrixAction::ToggleGarmentWireOverlay: if (auto* gs = ActiveGarmentStage()) { GarmentDesignTelemetry gt; gs->GetTelemetry(gt); gs->SetShowWireframeOverlay(!gt.showWireframeOverlay); } break;
			case EAnimatrixAction::ToggleGarmentSeams: if (auto* gs = ActiveGarmentStage()) { GarmentDesignTelemetry gt; gs->GetTelemetry(gt); gs->SetShowSeamsOverlay(!gt.showSeamsOverlay); } break;
			case EAnimatrixAction::GarmentLayersAllOpaque: if (auto* gs = ActiveGarmentStage()) gs->SetAllLayersMode(Apparel::EShoeLayerRenderMode::Opaque); break;
			case EAnimatrixAction::GarmentLayersAllTranslucent: if (auto* gs = ActiveGarmentStage()) gs->SetAllLayersMode(Apparel::EShoeLayerRenderMode::Translucent); break;
			case EAnimatrixAction::GarmentLayersAllWireframe: if (auto* gs = ActiveGarmentStage()) gs->SetAllLayersMode(Apparel::EShoeLayerRenderMode::Wireframe); break;
			case EAnimatrixAction::GarmentLayerCycleBodice: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::Bodice); break;
			case EAnimatrixAction::GarmentLayerCycleSleeves: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::Sleeves); break;
			case EAnimatrixAction::GarmentLayerCycleCuffs: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::Cuffs); break;
			case EAnimatrixAction::GarmentLayerCycleCollar: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::Collar); break;
			case EAnimatrixAction::GarmentLayerCycleTrousers: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::Trousers); break;
			case EAnimatrixAction::GarmentLayerCycleTightsWaistband: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::TightsWaistband); break;
			case EAnimatrixAction::GarmentLayerCycleTightsBrief: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::TightsBrief); break;
			case EAnimatrixAction::GarmentLayerCycleTightsLegs: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::TightsLegs); break;
			case EAnimatrixAction::GarmentLayerCycleBodywearFabric: if (auto* gs = ActiveGarmentStage()) gs->CycleLayerMode(Apparel::EGarmentLayer::BodywearFabric); break;
			case EAnimatrixAction::ClothReset: clothStage->ResetCloth(); break;
			case EAnimatrixAction::ClothViewReset: clothStage->ResetView(); ReleaseCameraKeys(); break;
			case EAnimatrixAction::ToggleClothWind:
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					clothStage->SetWindOn(!ct.isWindOn);
				}
				break;
			case EAnimatrixAction::ToggleClothDoll:
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					clothStage->SetDollShown(!ct.isDollShown);
				}
				break;
			case EAnimatrixAction::ToggleClothShirt:
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					clothStage->SetShirtOn(!ct.isShirtOn);
				}
				break;
			case EAnimatrixAction::ToggleClothWireframe:
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					clothStage->SetWireframe(!ct.isWireframe);
				}
				break;
			case EAnimatrixAction::ToggleShirtDiag:
				if (mode == EAnimatrixMode::Cloth)
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					bool next = !ct.isDiagOverlay;
					clothStage->SetDiagOverlay(next);
					SetStatus(next ? "Shirt diag overlay ON (cyan neck, yellow shoulder, magenta armhole, green side, white pins, red bad tris)" : "Shirt diag overlay OFF");
				}
				else
				{
					StageTelemetry st{};
					stage->GetTelemetry(st);
					bool next = !st.isShirtDiag;
					stage->SetShirtDiagOverlay(next);
					SetStatus(next ? "Shirt diag overlay ON (cyan neck, yellow shoulder, magenta armhole, green side, white pins, red bad tris)" : "Shirt diag overlay OFF");
				}
				break;
			case EAnimatrixAction::DumpShirtSnapshot:
				{
					char outPath[768] = { 0 };
					char outErr[256] = { 0 };
					bool ok = (mode == EAnimatrixMode::Cloth)
						? clothStage->DumpShirtSnapshot(outPath, sizeof outPath, outErr, sizeof outErr)
						: stage->DumpShirtSnapshot(outPath, sizeof outPath, outErr, sizeof outErr);
					if (ok) SetStatus("Dumped %s", outPath);
					else SetStatus("Dump shirt failed: %s", outErr[0] ? outErr : "unknown error");
				}
				break;
			case EAnimatrixAction::ToggleClothShirtWind:
				{
					ClothTelemetry ct{};
					clothStage->GetTelemetry(ct);
					clothStage->SetShirtWindOn(!ct.isShirtWindOn);
				}
				break;
			case EAnimatrixAction::WeaponNext: weaponStage->CycleWeapon(1); break;
			case EAnimatrixAction::WeaponPrevious: weaponStage->CycleWeapon(-1); break;
			case EAnimatrixAction::GuardNext: weaponStage->CycleGuard(1); break;
			case EAnimatrixAction::GuardPrevious: weaponStage->CycleGuard(-1); break;
			case EAnimatrixAction::SwingNext: weaponStage->CycleSwing(1); break;
			case EAnimatrixAction::SwingPrevious: weaponStage->CycleSwing(-1); break;
			case EAnimatrixAction::SwingPlay: weaponStage->PlaySwing(); break;
			case EAnimatrixAction::ToggleWeaponKeyframes:
			{
				WeaponTelemetry wt{};
				weaponStage->GetTelemetry(wt);
				weaponStage->SetKeyframeMode(!wt.isKeyframeMode);
				break;
			}
			case EAnimatrixAction::WeaponKeyframePrev: weaponStage->CycleKeyframe(-1); break;
			case EAnimatrixAction::WeaponKeyframeNext: weaponStage->CycleKeyframe(1); break;
			case EAnimatrixAction::CapturePoseToKeyFrames:
			{
				const Dolls::Skinning::ISkeletonPose* srcPose = nullptr;
				cstr sourceLabel = "";
				if (mode == EAnimatrixMode::Locomotion)
				{
					srcPose = stage->GetBodyPose();
					sourceLabel = "Locomotion";
				}
				else if (mode == EAnimatrixMode::Weapons)
				{
					srcPose = weaponStage->GetBodyPose();
					sourceLabel = "Combat";
				}
				if (!srcPose)
				{
					SetStatus("No live character pose to capture");
				}
				else
				{
					char msg[320] = {};
					if (poseStage->CaptureFromPose(*srcPose, sourceLabel, OUT msg, sizeof(msg)))
					{
						SetMode(EAnimatrixMode::KeyFramePose);
						PoseStageTelemetry pt;
						poseStage->GetTelemetry(pt);
						SetStatus("%s", pt.statusText.length() > 0 ? pt.statusText.c_str() : msg);
					}
					else
					{
						SetStatus("%s", msg);
					}
				}
				break;
			}
			case EAnimatrixAction::ToggleWeaponVolumes:
				{
					WeaponTelemetry wt{};
					weaponStage->GetTelemetry(wt);
					weaponStage->SetShowVolumes(!wt.showVolumes);
				}
				break;
			case EAnimatrixAction::ToggleWeaponShirt:
				{
					WeaponTelemetry wt{};
					weaponStage->GetTelemetry(wt);
					weaponStage->SetShowShirt(!wt.showShirt);
				}
				break;
			case EAnimatrixAction::WeaponViewReset: weaponStage->ResetView(); break;
			case EAnimatrixAction::WeaponCameraFollow: weaponStage->SetFreeCamera(false); break;
			case EAnimatrixAction::WeaponCameraFree: weaponStage->SetFreeCamera(true); break;
			case EAnimatrixAction::CombatViewFreeLook: weaponStage->SetFirstPersonView(0); break;
			case EAnimatrixAction::CombatViewFPMain: weaponStage->SetFirstPersonView(1); break;
			case EAnimatrixAction::CombatViewFPOpponent: weaponStage->SetFirstPersonView(2); break;
			case EAnimatrixAction::ToggleWeaponAI:
				{
					WeaponTelemetry wt{};
					weaponStage->GetTelemetry(wt);
					weaponStage->SetAIMode(!wt.isAI);
				}
				break;
			case EAnimatrixAction::ToggleDummyMotion:
				{
					WeaponTelemetry wt{};
					weaponStage->GetTelemetry(wt);
					weaponStage->SetDummyMoving(!wt.isDummyMoving);
				}
				break;
			case EAnimatrixAction::DummyModeNone:
				if (sharedDollMorphStale) { ApplyModelMorph(pendingMorph[0]); sharedDollMorphStale = false; }
				weaponStage->SetDummyMode(ESparringMode::None);
				break;
			case EAnimatrixAction::DummyModeDummy:
				if (sharedDollMorphStale) { ApplyModelMorph(pendingMorph[0]); sharedDollMorphStale = false; }
				weaponStage->SetDummyMode(ESparringMode::Dummy);
				break;
			case EAnimatrixAction::DummyModeOpponent:
				weaponStage->SetDummyMode(ESparringMode::Opponent);
				break;
			case EAnimatrixAction::PoseVariationOff: weaponStage->SetPoseVariation(false); break;
			case EAnimatrixAction::PoseVariationOn: weaponStage->SetPoseVariation(true); break;
			case EAnimatrixAction::CombatModeSport: weaponStage->SetCombatRulesMode(ECombatRulesMode::Sport); break;
			case EAnimatrixAction::CombatModeCombat: weaponStage->SetCombatRulesMode(ECombatRulesMode::Combat); break;
			case EAnimatrixAction::FxEnabledOff:
			case EAnimatrixAction::FxEnabledOn:
			{
				if (!weaponStage) break;
				CombatEffectsSettings fx = weaponStage->CombatEffects();
				fx.enabled = action == EAnimatrixAction::FxEnabledOn;
				weaponStage->SetCombatEffects(fx);
				break;
			}
			case EAnimatrixAction::OpponentWeaponNext: weaponStage->CycleOpponentWeapon(1); break;
			case EAnimatrixAction::OpponentWeaponPrevious: weaponStage->CycleOpponentWeapon(-1); break;
			case EAnimatrixAction::ToggleKill: weaponStage->ToggleKill(); break;
			case EAnimatrixAction::FaceUndo: if (faceStudio->Sculpt()) faceStudio->Sculpt()->Undo(); break;
			case EAnimatrixAction::FaceReset: if (faceStudio->Sculpt()) faceStudio->Sculpt()->Reset(); break;
			case EAnimatrixAction::MakeoverNext: CycleMakeover(1); break;
			case EAnimatrixAction::MakeoverPrevious: CycleMakeover(-1); break;
			case EAnimatrixAction::MakeoverSaveNew: SaveFace(true); break;
			case EAnimatrixAction::ResetWalk: ResetWalk(); break;
			case EAnimatrixAction::PainterModeSelect:
				paintMode = false;
				isLeftPainting = false;
				isMiddleErasing = false;
				break;
			case EAnimatrixAction::PainterModePaint:
				paintMode = true;
				shoeStage->ClearPick();
				if (auto* gs = ActiveGarmentStage()) gs->ClearPick();
				break;
			case EAnimatrixAction::PainterClearAll:
				if (mode == EAnimatrixMode::TightsDesign)
				{
					paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Tights].clear();
					SyncPaintedTriangles(Apparel::EGarmentPaintTarget::Tights);
				}
				else if (mode == EAnimatrixMode::BodywearDesign)
				{
					paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Bodywear].clear();
					SyncPaintedTriangles(Apparel::EGarmentPaintTarget::Bodywear);
				}
				else
				{
					paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Shoes].clear();
					SyncPaintedTriangles(Apparel::EGarmentPaintTarget::Shoes);
				}
				break;
			case EAnimatrixAction::PainterFillTriangle: shoePaintFillMode = Apparel::EShoePaintFillMode::Triangle; break;
			case EAnimatrixAction::PainterFillQuad:     shoePaintFillMode = Apparel::EShoePaintFillMode::Quad; break;
			case EAnimatrixAction::PainterFillRing:     shoePaintFillMode = Apparel::EShoePaintFillMode::Ring; break;
			case EAnimatrixAction::PainterFillColumn:   shoePaintFillMode = Apparel::EShoePaintFillMode::Column; break;
			case EAnimatrixAction::TogglePanel: gui->SetPanelCollapsed(!gui->IsPanelCollapsed()); UpdateHighlight(); break;
			default: break;
			}
		}

		// The shirt fit and sleeve colour are kept by the runner's stage, and given to the Cloth and Weapons stages too, so every mode shows the same shirt
		void ApplySolesSettings(const ShoeSettings& s)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetSolesSettings(s);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			stage->SetSolesSettings(s);
			weaponStage->SetSolesSettings(s);
			clothStage->SetSolesSettings(s);
			shoeStage->SetSolesSettings(s);
		}

		void ApplyShowSoles(bool isShown)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetShowSoles(isShown);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			stage->SetShowSoles(isShown);
			weaponStage->SetShowSoles(isShown);
			clothStage->SetShowSoles(isShown);
		}

		void ApplyTrousersSettingsKeepShown(const TrousersSettings& s)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetTrousersSettings(s, false);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			stage->SetTrousersSettings(s, false);
			weaponStage->SetTrousersSettings(s, false);
			clothStage->SetTrousersSettings(s, false);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetTrousersSettings(s);
		}

		void ReadApparelTelemetry(StageTelemetry& t)
		{
			if (EditingOpponentApparel()) weaponStage->GetFighterApparel(1, t);
			else stage->GetTelemetry(t);
		}

		ShirtSettings CurrentShirtSettings()
		{
			StageTelemetry t{};
			ReadApparelTelemetry(t);
			return t.shirt;
		}

		void ApplyTrousersSettings(const TrousersSettings& s)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetTrousersSettings(s, true);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			// The trousers are shared by every mode, as the shirt settings are
			stage->SetTrousersSettings(s, true);
			weaponStage->SetTrousersSettings(s, true);
			clothStage->SetTrousersSettings(s, true);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetTrousersSettings(s);
			
			// A choice turns the trousers on; keep the runner's state, which the toggle reads, in step
			StageTelemetry t{};
			stage->GetTelemetry(t);
			if (t.showTrousers)
			{
				weaponStage->SetShowTrousers(true);
				clothStage->SetShowTrousers(true);
			}
		}

		void ApplyShirtSettings(const ShirtSettings& s)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetShirtSettings(s, true);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			// Only the stage of the mode on show puts its shirt on if it was off; the others keep the settings for when their shirt is next shown
			stage->SetShirtSettings(s, mode == EAnimatrixMode::Locomotion);
			clothStage->SetShirtSettings(s, mode == EAnimatrixMode::Cloth);
			weaponStage->SetShirtSettings(s, mode == EAnimatrixMode::Weapons);
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetShirtSettings(s);
		}

		void ApplyShirtSleeveColour(EGarmentColour colour)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.sleeveColour = colour;
			ApplyShirtSettings(s);
		}

		void ApplyShirtBodyColour(EGarmentColour colour)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.bodyColour = colour;
			s.useCustomBodyColour = false;
			ApplyShirtSettings(s);
		}

		void ApplyShirtCuffColour(EGarmentColour colour)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.cuffColour = colour;
			s.useCustomCuffColour = false;
			ApplyShirtSettings(s);
		}

		void ApplyShirtWeave(EShirtWeave weave)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.weave = weave;
			ApplyShirtSettings(s);
		}

		void ApplyShirtCollar(EShirtCollar collar)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.collar = collar;
			ApplyShirtSettings(s);
		}

		void ApplyShirtFront(EShirtFront front)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.front = front;
			ApplyShirtSettings(s);
		}

		void ApplyShirtBoning(EShirtBoning boning)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.boning = boning;
			ApplyShirtSettings(s);
		}

		// Trouser choices from the Shirt page: kind 0 length, 1 fit, 2 colour, 3 weave
		void ApplyTrouserChoice(int32 kind, int32 value)
		{
			StageTelemetry t;
			ReadApparelTelemetry(t);
			TrousersSettings s = t.trousers;
			switch (kind)
			{
			case 0: s.length = (ETrousersLength)clamp(value, 0, 3); break;
			case 1: s.fit = value == 0 ? -1.0f : value == 2 ? 1.0f : 0.0f; break;
			case 2: s.useCustomColour = false; s.colour = value == 1 ? EGarmentColour::Black : value == 2 ? EGarmentColour::MatchBodice : value == 3 ? EGarmentColour::Gold : EGarmentColour::Navy; break;
			default: s.weave = (EShirtWeave)clamp(value, 0, 3); break;
			}
			ApplyTrousersSettings(s);
		}

		void ApplyShirtMeshDensity(int32 exp)
		{
			ShirtSettings s = CurrentShirtSettings();
			s.meshDensityExp = clamp(exp, 0, 6);
			ApplyShirtSettings(s);
		}

		void SyncPaintedTriangles(Apparel::EGarmentPaintTarget target)
		{
			const auto& map = paintedTriangles[(int32)target];
			std::vector<Apparel::TriangleColourOverride> list;
			list.reserve(map.size());
			for (const auto& kv : map)
			{
				Apparel::TriangleColourOverride ov;
				ov.triangleIndex = kv.first;
				ov.colour = kv.second;
				list.push_back(ov);
			}
			const Apparel::TriangleColourOverride* data = list.empty() ? nullptr : list.data();
			int32 count = (int32)list.size();
			stage->SetPaintedTriangles(target, data, count);
			weaponStage->SetPaintedTriangles(target, data, count);
			clothStage->SetPaintedTriangles(target, data, count);
			if (target == Apparel::EGarmentPaintTarget::Shoes)
			{
				shoeStage->SetPaintedTriangles(data, count);
			}
			else
			{
				for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++)
				{
					garmentStages[i]->SetPaintedTriangles(target, data, count);
				}
			}
		}

		void ApplyShoePaintAt(Vec2i cursor, bool restoreDefault)
		{
			Apparel::ShoeTrianglePick pick;
			if (!shoeStage->PickAt(cursor, OUT pick) || !pick.hit) return;
			static constexpr int32 MAX_FILL_TRIS = 4096;
			int32 tris[MAX_FILL_TRIS];
			int32 count = shoeStage->CollectPaintFillTriangles(pick.triangleIndex, shoePaintFillMode, OUT tris, MAX_FILL_TRIS);
			if (count <= 0) return;

			auto& map = paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Shoes];
			bool changed = false;
			for (int32 i = 0; i < count; i++)
			{
				int32 tri = tris[i];
				if (restoreDefault)
				{
					if (map.erase(tri) > 0) changed = true;
				}
				else
				{
					auto it = map.find(tri);
					if (it == map.end() || it->second.red != paintColour.red || it->second.green != paintColour.green || it->second.blue != paintColour.blue)
					{
						map[tri] = paintColour;
						changed = true;
					}
				}
			}
			if (changed)
			{
				SyncPaintedTriangles(Apparel::EGarmentPaintTarget::Shoes);
			}
		}

		void ApplyTightsSettings(const TightsSettings& tg, bool showIfOff)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetTightsSettings(tg, showIfOff);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			stage->SetTightsSettings(tg, showIfOff);
			weaponStage->SetTightsSettings(tg, showIfOff);
			clothStage->SetTightsSettings(tg, showIfOff);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Tights]->SetTightsSettings(tg);
			config.clothing.tightsSheerness = tg.sheerness;
			config.clothing.hasTightsSheerness = true;
			config.clothing.tightsGloss = tg.gloss;
			config.clothing.hasTightsGloss = true;
			config.clothing.tightsBandHeightMm = tg.waistBandHeightMm;
			config.clothing.hasTightsBandHeightMm = true;
			config.clothing.tightsBandThicknessMm = tg.waistBandThicknessMm;
			config.clothing.hasTightsBandThicknessMm = true;
		}

		void ApplyTightsPaintAt(Vec2i cursor, bool restoreDefault)
		{
			auto& gs = garmentStages[(int32)Apparel::EGarmentStudioKind::Tights];
			if (!gs) return;
			Apparel::GarmentTrianglePick pick;
			if (!gs->PickAt(cursor, OUT pick) || !pick.hit || pick.sourceTriangleIndex < 0) return;
			static constexpr int32 MAX_FILL_TRIS = 8192;
			int32 tris[MAX_FILL_TRIS];
			int32 count = gs->CollectTightsPaintFillTriangles(pick.sourceTriangleIndex, shoePaintFillMode, OUT tris, MAX_FILL_TRIS);
			if (count <= 0) return;
			auto& map = paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Tights];
			bool changed = false;
			for (int32 i = 0; i < count; i++)
			{
				int32 tri = tris[i];
				if (restoreDefault)
				{
					if (map.erase(tri) > 0) changed = true;
				}
				else
				{
					auto it = map.find(tri);
					if (it == map.end() || it->second.red != paintColour.red || it->second.green != paintColour.green || it->second.blue != paintColour.blue)
					{
						map[tri] = paintColour;
						changed = true;
					}
				}
			}
			if (changed)
			{
				SyncPaintedTriangles(Apparel::EGarmentPaintTarget::Tights);
			}
		}

		void SaveMainMorphToConfig(const DollMorphSettings& clamped)
		{
			config.clothing.modelMorphWaistNipPercent = (float)clamped.waistNipPercent;
			config.clothing.hasModelMorphWaistNipPercent = true;
			config.clothing.modelMorphWaistAbove = clamped.waistNipAbove;
			config.clothing.hasModelMorphWaistAbove = true;
			config.clothing.modelMorphWaistBelow = clamped.waistNipBelow;
			config.clothing.hasModelMorphWaistBelow = true;
			config.clothing.modelMorphUpperLeg = clamped.upperLegLengthen;
			config.clothing.hasModelMorphUpperLeg = true;
			config.clothing.modelMorphLowerLeg = clamped.lowerLegLengthen;
			config.clothing.hasModelMorphLowerLeg = true;
			config.clothing.modelMorphBulk = clamped.bulk;
			config.clothing.hasModelMorphBulk = true;
			config.clothing.modelMorphTorsoLength = clamped.torsoLength;
			config.clothing.hasModelMorphTorsoLength = true;
			config.clothing.modelMorphArmSize = clamped.armSize;
			config.clothing.hasModelMorphArmSize = true;
			config.clothing.modelMorphHeadSize = clamped.headSize;
			config.clothing.hasModelMorphHeadSize = true;
			config.clothing.modelMorphLegSize = clamped.legSize;
			config.clothing.hasModelMorphLegSize = true;
			config.clothing.modelMorphTShape = clamped.tShape;
			config.clothing.hasModelMorphTShape = true;
		}

		DollMorphSettings ReadMorphForParty(int32 party) const
		{
			int32 p = party == 1 ? 1 : 0;
			if (morphDirty[p]) return pendingMorph[p];
			if (mode == EAnimatrixMode::Weapons && weaponStage)
			{
				StageTelemetry t{};
				weaponStage->GetFighterApparel(p, t);
				return t.modelMorph;
			}
			StageTelemetry t{};
			stage->GetTelemetry(t);
			return t.modelMorph;
		}

		void QueueFighterMorph(int32 party, const DollMorphSettings& morph, cstr presetName)
		{
			int32 p = party == 1 ? 1 : 0;
			DollMorphSettings clamped = ClampMorph(morph);
			pendingMorph[p] = clamped;
			pendingMorphName[p] = presetName ? presetName : "";
			morphDirty[p] = true;
			chosenMorphs[p] = presetName ? presetName : "";
			if (p == 0)
			{
				SaveMainMorphToConfig(clamped);
			}
		}

		void FlushPendingMorphs()
		{
			bool combat = mode == EAnimatrixMode::Weapons;
			bool opponentMode = combat && weaponStage && WeaponTelemetryIsOpponent();
			if (morphDirty[0])
			{
				morphDirty[0] = false;
				if (opponentMode)
				{
					weaponStage->ApplyFighterMorph(0, pendingMorph[0], pendingMorphName[0].c_str());
					sharedDollMorphStale = true;
				}
				else
				{
					ApplyModelMorph(pendingMorph[0]);
					if (weaponStage) weaponStage->ApplyFighterMorph(0, pendingMorph[0], pendingMorphName[0].c_str());
					sharedDollMorphStale = false;
				}
			}
			if (morphDirty[1])
			{
				morphDirty[1] = false;
				if (weaponStage)
				{
					weaponStage->ApplyFighterMorph(1, pendingMorph[1], pendingMorphName[1].c_str());
				}
			}
		}

		void ApplyModelMorph(const DollMorphSettings& morph)
		{
			DollMorphSettings clamped = ClampMorph(morph);
			pendingMorph[0] = clamped;

			stage->SetModelMorph(clamped);
			if (weaponStage) weaponStage->ApplyFighterMorph(0, clamped, chosenMorphs[0].c_str());
			weaponStage->OnDollMorphed();
			clothStage->OnDollMorphed();
			shoeStage->OnDollMorphed();
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++)
			{
				garmentStages[i]->OnDollMorphed();
			}

			config.clothing.modelMorphWaistNipPercent = (float)clamped.waistNipPercent;
			config.clothing.hasModelMorphWaistNipPercent = true;
			config.clothing.modelMorphWaistAbove = clamped.waistNipAbove;
			config.clothing.hasModelMorphWaistAbove = true;
			config.clothing.modelMorphWaistBelow = clamped.waistNipBelow;
			config.clothing.hasModelMorphWaistBelow = true;
			config.clothing.modelMorphUpperLeg = clamped.upperLegLengthen;
			config.clothing.hasModelMorphUpperLeg = true;
			config.clothing.modelMorphLowerLeg = clamped.lowerLegLengthen;
			config.clothing.hasModelMorphLowerLeg = true;
			config.clothing.modelMorphBulk = clamped.bulk;
			config.clothing.hasModelMorphBulk = true;
			config.clothing.modelMorphTorsoLength = clamped.torsoLength;
			config.clothing.hasModelMorphTorsoLength = true;
			config.clothing.modelMorphArmSize = clamped.armSize;
			config.clothing.hasModelMorphArmSize = true;
			config.clothing.modelMorphHeadSize = clamped.headSize;
			config.clothing.hasModelMorphHeadSize = true;
			config.clothing.modelMorphLegSize = clamped.legSize;
			config.clothing.hasModelMorphLegSize = true;
			config.clothing.modelMorphTShape = clamped.tShape;
			config.clothing.hasModelMorphTShape = true;
		}

		bool hasSavedFootwearBeforeSabaton = false;
		bool savedShowSolesBeforeSabaton = false;
		ShoeSettings savedSolesBeforeSabaton{};

		void ApplyOpponentArmour(const ArmourSettings& ar)
		{
			StageTelemetry before{};
			weaponStage->GetFighterApparel(1, before);
			weaponStage->SetApparelToOpponent(true);
			weaponStage->SetArmourSettings(ar);
			if (ar.showSabatons)
			{
				ShoeSettings sab = before.soles;
				sab.upperStyle = EShoeUpperStyle::Sabaton;
				sab.upperColour = ar.metalColour;
				sab.upperGloss = clamp(ar.metalGloss, 0.0f, 1.0f);
				sab.colour = RGBAb(
					(uint8)clamp((int32)(ar.metalColour.red * 0.36f + 0.5f), 0, 255),
					(uint8)clamp((int32)(ar.metalColour.green * 0.36f + 0.5f), 0, 255),
					(uint8)clamp((int32)(ar.metalColour.blue * 0.36f + 0.5f), 0, 255),
					255);
				sab.soleGloss = clamp(ar.metalGloss * 0.45f, 0.0f, 1.0f);
				sab.bootHeight = clamp(ar.sabatonCuffHeight, 0.08f, 0.24f);
				sab.sabatonLameCount = clamp(ar.sabatonLameCount, 3, 10);
				sab.sabatonLameThickness = clamp(ar.sabatonLameThickness, 0.002f, 0.008f);
				sab.sabatonToePoint = clamp(ar.sabatonToePoint, 0.0f, 0.045f);
				weaponStage->SetSolesSettings(sab);
				weaponStage->SetShowSoles(true);
			}
			else if (before.armour.showSabatons && before.soles.upperStyle == EShoeUpperStyle::Sabaton)
			{
				weaponStage->SetShowSoles(false);
			}
			weaponStage->SetApparelToOpponent(false);
		}

		void ApplyArmourSettings(const ArmourSettings& ar)
		{
			if (EditingOpponentApparel())
			{
				ApplyOpponentArmour(ar);
				return;
			}
			stage->SetArmourSettings(ar);
			weaponStage->SetArmourSettings(ar);
			clothStage->SetArmourSettings(ar);
			config.clothing.armour = ar;
			config.clothing.hasArmour = true;

			if (ar.showSabatons)
			{
				if (!hasSavedFootwearBeforeSabaton)
				{
					StageTelemetry cur{};
					stage->GetTelemetry(cur);
					savedShowSolesBeforeSabaton = cur.showSoles;
					savedSolesBeforeSabaton = cur.soles;
					hasSavedFootwearBeforeSabaton = true;
				}
				ShoeSettings sab = savedSolesBeforeSabaton;
				sab.upperStyle = EShoeUpperStyle::Sabaton;
				sab.upperColour = ar.metalColour;
				sab.upperGloss = clamp(ar.metalGloss, 0.0f, 1.0f);
				sab.colour = RGBAb(
					(uint8)clamp((int32)(ar.metalColour.red * 0.36f + 0.5f), 0, 255),
					(uint8)clamp((int32)(ar.metalColour.green * 0.36f + 0.5f), 0, 255),
					(uint8)clamp((int32)(ar.metalColour.blue * 0.36f + 0.5f), 0, 255),
					255);
				sab.soleGloss = clamp(ar.metalGloss * 0.45f, 0.0f, 1.0f);
				sab.bootHeight = clamp(ar.sabatonCuffHeight, 0.08f, 0.24f);
				sab.sabatonLameCount = clamp(ar.sabatonLameCount, 3, 10);
				sab.sabatonLameThickness = clamp(ar.sabatonLameThickness, 0.002f, 0.008f);
				sab.sabatonToePoint = clamp(ar.sabatonToePoint, 0.0f, 0.045f);
				stage->SetSolesSettings(sab);
				weaponStage->SetSolesSettings(sab);
				clothStage->SetSolesSettings(sab);
				stage->SetShowSoles(true);
				weaponStage->SetShowSoles(true);
				clothStage->SetShowSoles(true);
			}
			else if (hasSavedFootwearBeforeSabaton)
			{
				stage->SetSolesSettings(savedSolesBeforeSabaton);
				weaponStage->SetSolesSettings(savedSolesBeforeSabaton);
				clothStage->SetSolesSettings(savedSolesBeforeSabaton);
				stage->SetShowSoles(savedShowSolesBeforeSabaton);
				weaponStage->SetShowSoles(savedShowSolesBeforeSabaton);
				clothStage->SetShowSoles(savedShowSolesBeforeSabaton);
				hasSavedFootwearBeforeSabaton = false;
			}
		}

		void ApplyBodywearSettings(const BodywearSettings& bw, bool showIfOff)
		{
			if (EditingOpponentApparel())
			{
				weaponStage->SetApparelToOpponent(true);
				weaponStage->SetBodywearSettings(bw, showIfOff);
				weaponStage->SetApparelToOpponent(false);
				return;
			}
			stage->SetBodywearSettings(bw, showIfOff);
			weaponStage->SetBodywearSettings(bw, showIfOff);
			clothStage->SetBodywearSettings(bw, showIfOff);
			garmentStages[(int32)Apparel::EGarmentStudioKind::Bodywear]->SetBodywearSettings(bw);
			config.clothing.bodywearSheerness = bw.sheerness;
			config.clothing.hasBodywearSheerness = true;
			config.clothing.bodywearGloss = bw.gloss;
			config.clothing.hasBodywearGloss = true;
			config.clothing.bodywearStyle = bw.style;
			config.clothing.hasBodywearStyle = true;
			config.clothing.bodywearVCutAngleDegrees = bw.vCutAngleDegrees;
			config.clothing.hasBodywearVCutAngle = true;
			config.clothing.bodywearBriefHeight = bw.briefHeight;
			config.clothing.hasBodywearBriefHeight = true;
			config.clothing.bodywearBackCurve = bw.backCurve;
			config.clothing.hasBodywearBackCurve = true;
			config.clothing.bodywearCupRadius = clamp(bw.cupRadius, 0.1f, 0.35f);
			config.clothing.hasBodywearCupRadius = true;
			config.clothing.bodywearMeshTop = bw.swimsuitMeshTop;
			config.clothing.hasBodywearMeshTop = true;
			config.clothing.bodywearMeshTopSheerness = clamp(bw.meshTopSheerness, 0.0f, 1.0f);
			config.clothing.hasBodywearMeshTopSheerness = true;
			config.clothing.bodywearMeshTopColour = bw.meshTopColour;
			config.clothing.hasBodywearMeshTopColour = true;
			config.clothing.bodywearMeshCollarColour = bw.meshCollarColour;
			config.clothing.hasBodywearMeshCollarColour = true;
			config.clothing.bodywearMeshCollarSheerness = clamp(bw.meshCollarSheerness, 0.0f, 1.0f);
			config.clothing.hasBodywearMeshCollarSheerness = true;
			config.clothing.bodywearMeshCollarHeightMm = clamp(bw.meshCollarHeightMm, 10.0f, 30.0f);
			config.clothing.hasBodywearMeshCollarHeightMm = true;
			config.clothing.bodywearLeotardSleeve = bw.leotardSleeve;
			config.clothing.hasBodywearLeotardSleeve = true;
			config.clothing.bodywearMeshBodysuit = bw.leotardMeshBodysuit;
			config.clothing.hasBodywearMeshBodysuit = true;
			config.clothing.bodywearMeshBodysuitSleeves = bw.meshBodysuitSleeves;
			config.clothing.hasBodywearMeshBodysuitSleeves = true;
			config.clothing.bodywearMeshBodysuitColour = bw.meshBodysuitColour;
			config.clothing.hasBodywearMeshBodysuitColour = true;
			config.clothing.bodywearMeshBodysuitSheerness = clamp(bw.meshBodysuitSheerness, 0.0f, 1.0f);
			config.clothing.hasBodywearMeshBodysuitSheerness = true;
			config.clothing.bodywearMeshBodysuitGloss = clamp(bw.meshBodysuitGloss, 0.0f, 1.0f);
			config.clothing.hasBodywearMeshBodysuitGloss = true;
			config.clothing.bodywearMeshBodysuitThicknessMm = clamp(bw.meshBodysuitThicknessMm, 0.0f, 5.0f);
			config.clothing.bodywearLeotardNeckline = bw.leotardNeckline;
			config.clothing.hasBodywearLeotardNeckline = true;
			config.clothing.bodywearExtrusionMm = clamp(bw.extrusionMm, 0.0f, 3.0f);
			config.clothing.hasBodywearExtrusionMm = true;
		}

		void ApplyBodywearPaintAt(Vec2i cursor, bool restoreDefault)
		{
			auto& gs = garmentStages[(int32)Apparel::EGarmentStudioKind::Bodywear];
			if (!gs) return;
			Apparel::GarmentTrianglePick pick;
			if (!gs->PickAt(cursor, OUT pick) || !pick.hit || pick.sourceTriangleIndex < 0) return;
			static constexpr int32 MAX_FILL_TRIS = 8192;
			int32 tris[MAX_FILL_TRIS];
			int32 count = gs->CollectBodywearPaintFillTriangles(pick.sourceTriangleIndex, shoePaintFillMode, OUT tris, MAX_FILL_TRIS);
			if (count <= 0) return;
			auto& map = paintedTriangles[(int32)Apparel::EGarmentPaintTarget::Bodywear];
			bool changed = false;
			for (int32 i = 0; i < count; i++)
			{
				int32 tri = tris[i];
				if (restoreDefault)
				{
					if (map.erase(tri) > 0) changed = true;
				}
				else
				{
					auto it = map.find(tri);
					if (it == map.end() || it->second.red != paintColour.red || it->second.green != paintColour.green || it->second.blue != paintColour.blue)
					{
						map[tri] = paintColour;
						changed = true;
					}
				}
			}
			if (changed)
			{
				SyncPaintedTriangles(Apparel::EGarmentPaintTarget::Bodywear);
			}
		}

		void SelectHairParting(int32 index) override
		{
			hairStage->SelectParting(index);
		}

		void SelectHairBun(int32 index) override
		{
			if (hairStage) hairStage->SelectBun(index);
		}

		void SelectHairBunSpec(int32 index) override
		{
			selectedBunSpecIdx = index;
		}

		void SelectHairStyleItem(int32 index) override
		{
			selectedHairStyleIdx = index;
		}

		void SelectAnalysisLog(int32 index) override
		{
			if (index < 0 || index >= (int32)savedCombatLogs.size()) return;
			selectedCombatLogIdx = index;
			char st[256] = {};
			analysisStage->LoadLog(savedCombatLogs[(size_t)index].c_str(), OUT st, sizeof(st));
			if (st[0]) SetStatus(st);
		}

		bool WeaponTelemetryIsOpponent() const
		{
			WeaponTelemetry wt{};
			weaponStage->GetTelemetry(wt);
			return wt.dummyMode == ESparringMode::Opponent;
		}

		void SelectMorphPreset(int32 fighterIndex, int32 index) override
		{
			if (index == -1) return; // (Current): leave the morph as it is
			int32 party = fighterIndex == 1 ? 1 : 0;
			DollMorphSettings morph;
			cstr name = "";
			if (index >= 0)
			{
				if ((size_t)index >= savedMorphs.size()) return;
				name = savedMorphs[(size_t)index].c_str();
				if (!LoadMorphPreset(name, OUT morph)) return;
			}
			QueueFighterMorph(party, morph, name);
			RefreshSavedMorphs();
		}

		void SelectCombatHairstyle(int32 fighterIndex, int32 index) override
		{
			cstr fileName = (index >= 0 && (size_t)index < savedHairStyles.size()) ? savedHairStyles[(size_t)index].fileName.c_str() : "";
			if (fighterIndex == 1) config.opponentHairstyle = fileName;
			else config.mainHairstyle = fileName;
			if (weaponStage) weaponStage->SetFighterHairstyle(fighterIndex, fileName);
		}

		void SetClothingColour(int32 part, RGBAb colour) override
		{
			RGBAb rgb(colour.red, colour.green, colour.blue, 255);
			if (part >= 25 && part <= 27)
			{
				HairCardSettings hs = hairStage->CardSettings();
				if (part == 25) hs.rootColour = rgb;
				else if (part == 26) hs.tipColour = rgb;
				else if (part == 27) hs.variationColour = rgb;
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				return;
			}
			if (part >= 19 && part <= 24)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ArmourSettings ar = t.armour;
				if (part == 19) ar.headwear.colour = rgb;
				else if (part == 20) ar.headwear.trimColour = rgb;
				else if (part == 21) ar.metalColour = rgb;
				else if (part == 22) ar.strapColour = rgb;
				else if (part == 23) ar.shieldFaceColour = rgb;
				else ar.mailColour = rgb;
				ApplyArmourSettings(ar);
				return;
			}
			if (part == 29)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ArmourSettings ar = t.armour;
				ar.buttons.colour = rgb;
				ApplyArmourSettings(ar);
				return;
			}
			if (part == 28)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				BodywearSettings bw = t.bodywear;
				bw.meshBodysuitColour = rgb;
				meshBodysuitColourChosen[EditingOpponentApparel() ? 1 : 0] = true;
				ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				return;
			}
			if (part == 10)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				BodywearSettings bw = t.bodywear;
				bw.meshCollarColour = rgb;
				ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				return;
			}
			if (part == 9)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				BodywearSettings bw = t.bodywear;
				bw.meshTopColour = rgb;
				ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				return;
			}
			if (part == 8)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				BodywearSettings bw = t.bodywear;
				bw.useCustomColour = true;
				bw.customColour = rgb;
				ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				return;
			}
			if (part == 7)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				TightsSettings tg = t.tights;
				tg.useCustomColour = true;
				tg.customColour = rgb;
				ApplyTightsSettings(tg, mode != EAnimatrixMode::TightsDesign);
				return;
			}
			if (part == 6)
			{
				paintColour = rgb;
				return;
			}
			if (part == 5)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.upperColour = rgb;
				ApplySolesSettings(s);
				return;
			}
			if (part == 4)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				s.colour = rgb;
				ApplySolesSettings(s);
				return;
			}
			if (part == 3)
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				TrousersSettings s = t.trousers;
				s.useCustomColour = true;
				s.customColour = rgb;
				ApplyTrousersSettings(s);
				return;
			}

			ShirtSettings s = CurrentShirtSettings();
			if (part == 0)
			{
				s.useCustomBodyColour = true;
				s.customBodyColour = rgb;
			}
			else if (part == 1)
			{
				s.useCustomSleeveColour = true;
				s.customSleeveColour = rgb;
			}
			else if (part == 2)
			{
				s.useCustomCuffColour = true;
				s.customCuffColour = rgb;
			}
			else
			{
				return;
			}
			ApplyShirtSettings(s);
		}

		void SetSetting(EAnimatrixSetting setting, float value) override
		{
			switch (setting)
			{
			case EAnimatrixSetting::TimeScale: stage->SetTimeScale(value); break;
			case EAnimatrixSetting::Speed: stage->SetTargetSpeed(value); break;
			case EAnimatrixSetting::BodyTransparency: stage->SetBodyTransparency(value); break;
			case EAnimatrixSetting::SwingSpeed: weaponStage->SetSwingSpeed(value); break;
			case EAnimatrixSetting::PoseVariationRange: weaponStage->SetPoseVariationRange(value); break;
			case EAnimatrixSetting::PoseVariationPeriod: weaponStage->SetPoseVariationPeriod(value * 0.001f); break;
			case EAnimatrixSetting::DummyDistance: weaponStage->SetDummyDistance(value); break;
			case EAnimatrixSetting::Aggression: weaponStage->SetAggression(value); break;
			case EAnimatrixSetting::CombatTimeScale: weaponStage->SetTimeScale(value); break;
			case EAnimatrixSetting::CombatIntentionInterval: weaponStage->SetIntentionInterval(false, value); break;
			case EAnimatrixSetting::OpponentIntentionInterval: weaponStage->SetIntentionInterval(true, value); break;
			case EAnimatrixSetting::CombatHitRagdoll: weaponStage->SetHitRagdollDuration(value); break;
			case EAnimatrixSetting::CombatGuardReflex: weaponStage->SetDefenceReactionSeconds(value); break;
			case EAnimatrixSetting::HairStrandCount:
			{
				HairCardSettings hs = hairStage->CardSettings();
				hs.strandCount = (int32)(value + 0.5f);
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				break;
			}
			case EAnimatrixSetting::HairLength:
			{
				HairCardSettings hs = hairStage->CardSettings();
				hs.hairLength = value;
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				break;
			}
			case EAnimatrixSetting::HairTangleChance:
			{
				HairCardSettings hs = hairStage->CardSettings();
				hs.tangleChance = value;
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				break;
			}
			case EAnimatrixSetting::HairTangleAmount:
			{
				HairCardSettings hs = hairStage->CardSettings();
				hs.tangleAmount = value;
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				break;
			}
			case EAnimatrixSetting::HairSeed:
			{
				HairCardSettings hs = hairStage->CardSettings();
				hs.seed = (int32)(value + 0.5f);
				hairStage->SetCardSettings(hs);
				braidStage->SetCardSettings(hs);
				break;
			}
			case EAnimatrixSetting::BraidStrandCount:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.strandCount = (int32)(value + 0.5f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidCrossingPitch:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.crossingPitch = value;
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidLateralSpread:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.lateralSpread = value;
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidTubeRadius:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.tubeRadius = value;
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidTaper:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.taper = value;
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidTightness:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.tightness = value;
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidTotalLength:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.totalLength = value;
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidLengthSegments:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.lengthSegments = (int32)(value + 0.5f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidRadialSegments:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.radialSegments = (int32)(value + 0.5f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidFibreCount:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.fibresPerBundle = (int32)(value + 0.5f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidStrays:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.strays = clamp(value, 0.0f, 1.0f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidClumps:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.clumps = (int32)(value + 0.5f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidClumpTightness:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.clumpTightness = clamp(value, 0.0f, 1.0f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::BraidFlatness:
			{
				BraidEditorSettings bs = braidStage->Settings();
				bs.flatness = clamp(value, 0.0f, 1.0f);
				braidStage->SetSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairCardLength:
				hairStage->SetActiveCardLength(value);
				break;
			case EAnimatrixSetting::HairCardTipWidth:
				hairStage->SetActiveCardTipWidth(value);
				break;
			case EAnimatrixSetting::HairPartingCardsPerLayer:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.cardsPerLayer = (int32)roundf(value);
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingLayers:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.layerCount = (int32)roundf(value);
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingLayerSpacing:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.layerSpacing = value;
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingFanAngle:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.fanAngleDeg = value;
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingLength:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.length = value;
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingTipWidth:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.tipWidth = value;
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingLateral:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.lateralLevel = (int32)roundf(value);
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingCurl:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.curlLevel = (int32)roundf(value);
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightCardsPerLayer:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.cardsPerLayer = (int32)roundf(value);
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightLayers:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.layerCount = (int32)roundf(value);
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightLayerSpacing:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.layerSpacing = value;
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightFanAngle:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.fanAngleDeg = value;
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightLength:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.length = value;
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightTipWidth:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.tipWidth = value;
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightLateral:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.lateralLevel = (int32)roundf(value);
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightCurl:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.curlLevel = (int32)roundf(value);
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingGather:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(0);
				ps.gather = value;
				hairStage->SetPartingSideSettings(0, ps);
				break;
			}
			case EAnimatrixSetting::HairPartingRightGather:
			{
				HairPartingSideSettings ps = hairStage->PartingSideSettings(1);
				ps.gather = value;
				hairStage->SetPartingSideSettings(1, ps);
				break;
			}
			case EAnimatrixSetting::HairBunRings:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.ringCount = (int32)roundf(value);
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairBunTubeRadius:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.tubeRadius = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairBunBraidPitch:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.braidPitch = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairBunRadius:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.ringRadius = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairBunHeight:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.height = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::CombatRecordBufferMB:
				weaponStage->SetRecordBufferMB((int32)roundf(value));
				break;
			case EAnimatrixSetting::FxMaxParticles:
			case EAnimatrixSetting::FxSparkLifetime:
			case EAnimatrixSetting::FxSparkCount:
			case EAnimatrixSetting::FxSparkSize:
			case EAnimatrixSetting::FxSparkBrightness:
			case EAnimatrixSetting::FxSparkSpeed:
			case EAnimatrixSetting::FxBloodLifetime:
			case EAnimatrixSetting::FxBloodCount:
			case EAnimatrixSetting::FxBloodSize:
			case EAnimatrixSetting::FxBloodBrightness:
			case EAnimatrixSetting::FxCutLifetime:
			case EAnimatrixSetting::FxCutSize:
			case EAnimatrixSetting::FxCutSpacing:
			case EAnimatrixSetting::FxDripInterval:
			{
				if (!weaponStage) break;
				CombatEffectsSettings fx = weaponStage->CombatEffects();
				switch (setting)
				{
				case EAnimatrixSetting::FxMaxParticles: fx.maxParticles = clamp((int32)roundf(value), 1024, 65536); break;
				case EAnimatrixSetting::FxSparkLifetime: fx.sparkLifetime = clamp(value, 0.2f, 0.6f); break;
				case EAnimatrixSetting::FxSparkCount: fx.sparkCount = clamp((int32)roundf(value), 1, 64); break;
				case EAnimatrixSetting::FxSparkSize: fx.sparkSize = clamp(value, 0.002f, 0.040f); break;
				case EAnimatrixSetting::FxSparkBrightness: fx.sparkBrightness = clamp(value, 0.0f, 2.0f); break;
				case EAnimatrixSetting::FxSparkSpeed: fx.sparkSpeed = clamp(value, 0.0f, 4.0f); break;
				case EAnimatrixSetting::FxBloodLifetime: fx.bloodLifetime = clamp(value, 0.05f, 5.0f); break;
				case EAnimatrixSetting::FxBloodCount: fx.bloodCount = clamp((int32)roundf(value), 1, 64); break;
				case EAnimatrixSetting::FxBloodSize: fx.bloodSize = clamp(value, 0.002f, 0.040f); break;
				case EAnimatrixSetting::FxBloodBrightness: fx.bloodBrightness = clamp(value, 0.0f, 2.0f); break;
				case EAnimatrixSetting::FxCutLifetime: fx.cutLifetime = clamp(value, 0.1f, 600.0f); break;
				case EAnimatrixSetting::FxCutSize: fx.cutSize = clamp(value, 0.002f, 0.030f); break;
				case EAnimatrixSetting::FxCutSpacing: fx.cutSpacing = clamp(value, 0.003f, 0.050f); break;
				case EAnimatrixSetting::FxDripInterval: fx.dripInterval = clamp(value, 0.0f, 10.0f); break;
				default: break;
				}
				weaponStage->SetCombatEffects(fx);
				break;
			}
			case EAnimatrixSetting::AnalysisScrubFrame:
				analysisStage->SetScrubPos((int32)roundf(value));
				break;
			case EAnimatrixSetting::AnalysisSpeed:
				analysisStage->SetPlaybackSpeed(value);
				break;
			case EAnimatrixSetting::AnalysisLoopStart:
				analysisStage->SetLoopStartPos((int32)roundf(value));
				break;
			case EAnimatrixSetting::AnalysisLoopEnd:
				analysisStage->SetLoopEndPos((int32)roundf(value));
				break;
			case EAnimatrixSetting::HairBunTwist:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.twistDeg = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairBunTilt:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.tiltDeg = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairBunDepth:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.depthStrength = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairTailLength:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.tailLength = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairTailRootRadius:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.rootRadius = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairTailTipRadius:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.tipRadius = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::HairTailCurve:
			{
				HairBunSettings bs = hairStage->BunSettings();
				bs.curve = value;
				hairStage->SetBunSettings(bs);
				break;
			}
			case EAnimatrixSetting::PoseBonePitch: poseStage->SetSelectedBonePitch(value); break;
			case EAnimatrixSetting::PoseBoneYaw: poseStage->SetSelectedBoneYaw(value); break;
			case EAnimatrixSetting::PoseBoneRoll: poseStage->SetSelectedBoneRoll(value); break;
			case EAnimatrixSetting::WindSpeed: clothStage->SetWindSpeed(value); break;
			case EAnimatrixSetting::WindYaw: clothStage->SetWindYaw(Degrees{ value }); break;
			case EAnimatrixSetting::Gustiness: clothStage->SetGustiness(value); break;
			case EAnimatrixSetting::ClothStiffness: clothStage->SetBendStiffness(value); break;
			case EAnimatrixSetting::ClothDamping: clothStage->SetDamping(value); break;
			case EAnimatrixSetting::SoleHeight:
			case EAnimatrixSetting::SoleToeRise:
			case EAnimatrixSetting::SoleHeelElevation:
			case EAnimatrixSetting::ShoeCollarHeight:
			case EAnimatrixSetting::TightsSheerness:
			case EAnimatrixSetting::TightsGloss:
			case EAnimatrixSetting::TightsBandHeightMm:
			case EAnimatrixSetting::TightsBandThicknessMm:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				TightsSettings tg = t.tights;
				if (setting == EAnimatrixSetting::TightsSheerness) tg.sheerness = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::TightsGloss) tg.gloss = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::TightsBandHeightMm) tg.waistBandHeightMm = clamp(value, 10.0f, 60.0f);
				else if (setting == EAnimatrixSetting::TightsBandThicknessMm) tg.waistBandThicknessMm = clamp(value, 0.5f, 5.0f);
				ApplyTightsSettings(tg, mode != EAnimatrixMode::TightsDesign);
				break;
			}
			case EAnimatrixSetting::BodywearSheerness:
			case EAnimatrixSetting::BodywearGloss:
			case EAnimatrixSetting::BodywearVCutAngle:
			case EAnimatrixSetting::BodywearBriefHeight:
			case EAnimatrixSetting::BodywearBackCurve:
			case EAnimatrixSetting::BodywearCupRadius:
			case EAnimatrixSetting::BodywearMeshTopSheerness:
			case EAnimatrixSetting::BodywearExtrusionMm:
			case EAnimatrixSetting::BodywearMeshCollarSheerness:
			case EAnimatrixSetting::BodywearMeshCollarHeightMm:
			case EAnimatrixSetting::BodywearMeshBodysuitSheerness:
			case EAnimatrixSetting::BodywearMeshBodysuitGloss:
			case EAnimatrixSetting::BodywearMeshBodysuitThickness:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				BodywearSettings bw = t.bodywear;
				if (setting == EAnimatrixSetting::BodywearSheerness) bw.sheerness = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearGloss) bw.gloss = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearVCutAngle) bw.vCutAngleDegrees = clamp(value, 30.0f, 60.0f);
				else if (setting == EAnimatrixSetting::BodywearBriefHeight) bw.briefHeight = clamp(value, 0.45f, 1.15f);
				else if (setting == EAnimatrixSetting::BodywearBackCurve) bw.backCurve = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearCupRadius) bw.cupRadius = clamp(value, 0.1f, 0.35f);
				else if (setting == EAnimatrixSetting::BodywearMeshTopSheerness) bw.meshTopSheerness = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearExtrusionMm) bw.extrusionMm = clamp(value, 0.0f, 3.0f);
				else if (setting == EAnimatrixSetting::BodywearMeshCollarSheerness) bw.meshCollarSheerness = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearMeshCollarHeightMm) bw.meshCollarHeightMm = clamp(value, 10.0f, 30.0f);
				else if (setting == EAnimatrixSetting::BodywearMeshBodysuitSheerness) bw.meshBodysuitSheerness = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearMeshBodysuitGloss) bw.meshBodysuitGloss = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::BodywearMeshBodysuitThickness) bw.meshBodysuitThicknessMm = clamp(value, 0.0f, 5.0f);
				ApplyBodywearSettings(bw, mode != EAnimatrixMode::BodywearDesign);
				break;
			}
			case EAnimatrixSetting::ModelMorphWaistAbove:
			case EAnimatrixSetting::ModelMorphWaistBelow:
			case EAnimatrixSetting::ModelMorphUpperLeg:
			case EAnimatrixSetting::ModelMorphLowerLeg:
			case EAnimatrixSetting::ModelMorphBulk:
			case EAnimatrixSetting::ModelMorphTorsoLength:
			case EAnimatrixSetting::ModelMorphArmSize:
			case EAnimatrixSetting::ModelMorphHeadSize:
			case EAnimatrixSetting::ModelMorphLegSize:
			case EAnimatrixSetting::ModelMorphTShape:
			{
				int32 party = EditingOpponentApparel() ? 1 : 0;
				DollMorphSettings morph = ReadMorphForParty(party);
				if (setting == EAnimatrixSetting::ModelMorphWaistAbove) morph.waistNipAbove = clamp(value, 0.02f, 0.30f);
				else if (setting == EAnimatrixSetting::ModelMorphWaistBelow) morph.waistNipBelow = clamp(value, 0.02f, 0.30f);
				else if (setting == EAnimatrixSetting::ModelMorphUpperLeg) morph.upperLegLengthen = clamp(value, 0.0f, 0.5f);
				else if (setting == EAnimatrixSetting::ModelMorphLowerLeg) morph.lowerLegLengthen = clamp(value, 0.0f, 0.5f);
				else if (setting == EAnimatrixSetting::ModelMorphBulk) morph.bulk = clamp(value, 0.75f, 2.0f);
				else if (setting == EAnimatrixSetting::ModelMorphTorsoLength) morph.torsoLength = clamp(value, 0.75f, 1.25f);
				else if (setting == EAnimatrixSetting::ModelMorphArmSize) morph.armSize = clamp(value, 0.75f, 3.0f);
				else if (setting == EAnimatrixSetting::ModelMorphHeadSize) morph.headSize = clamp(1.0f + value * 0.01f, 1.0f, 1.2f);
				else if (setting == EAnimatrixSetting::ModelMorphLegSize) morph.legSize = clamp(1.0f + value * 0.01f, 0.8f, 1.5f);
				else if (setting == EAnimatrixSetting::ModelMorphTShape) morph.tShape = clamp(value * 0.01f, 0.0f, 0.25f);
				QueueFighterMorph(party, morph, "");
				break;
			}
			case EAnimatrixSetting::HeadwearScale:
			case EAnimatrixSetting::HeadwearClearance:
			case EAnimatrixSetting::HeadwearVerticalOffset:
			case EAnimatrixSetting::HeadwearTilt:
			case EAnimatrixSetting::HeadwearThickness:
			case EAnimatrixSetting::HeadwearCrownHeight:
			case EAnimatrixSetting::HeadwearBrimWidth:
			case EAnimatrixSetting::HeadwearBrimCurl:
			case EAnimatrixSetting::HeadwearCrownFlare:
			case EAnimatrixSetting::HeadwearRingCount:
			case EAnimatrixSetting::HeadwearEyeSlotHeight:
			case EAnimatrixSetting::HeadwearEyeSlotAngle:
			case EAnimatrixSetting::HeadwearVisorProjection:
			case EAnimatrixSetting::HeadwearCrownPoint:
			case EAnimatrixSetting::HeadwearNasalLength:
			case EAnimatrixSetting::HeadwearNasalWidth:
			case EAnimatrixSetting::HeadwearNasalProjection:
			case EAnimatrixSetting::HeadwearBonnetBrimDepth:
			case EAnimatrixSetting::HeadwearBonnetBrimFlare:
			case EAnimatrixSetting::HeadwearBonnetCrownHeight:
			case EAnimatrixSetting::HeadwearBonnetRibbonLength:
			case EAnimatrixSetting::HeadwearGloss:
			case EAnimatrixSetting::ArmourCuirassClearance:
			case EAnimatrixSetting::ArmourCuirassThickness:
			case EAnimatrixSetting::ArmourCuirassLowerTrim:
			case EAnimatrixSetting::ArmourCuirassUpperTrim:
			case EAnimatrixSetting::ArmourStrapWidth:
			case EAnimatrixSetting::ArmourStrapThickness:
			case EAnimatrixSetting::ArmourLegRingCount:
			case EAnimatrixSetting::ArmourLegClearance:
			case EAnimatrixSetting::ArmourLegThickness:
			case EAnimatrixSetting::ArmourPoleynRadius:
			case EAnimatrixSetting::ArmourArmRingCount:
			case EAnimatrixSetting::ArmourArmClearance:
			case EAnimatrixSetting::ArmourArmThickness:
			case EAnimatrixSetting::ArmourCouterRadius:
			case EAnimatrixSetting::ArmourGauntletClearance:
			case EAnimatrixSetting::ArmourGauntletThickness:
			case EAnimatrixSetting::ArmourFingerStrapWidth:
			case EAnimatrixSetting::ArmourFingerStrapThickness:
			case EAnimatrixSetting::ArmourMetalGloss:
			case EAnimatrixSetting::ArmourSabatonLameCount:
			case EAnimatrixSetting::ArmourSabatonLameThickness:
			case EAnimatrixSetting::ArmourSabatonCuffHeight:
			case EAnimatrixSetting::ArmourSabatonToePoint:
			case EAnimatrixSetting::ArmourShieldScale:
			case EAnimatrixSetting::ArmourShieldThickness:
			case EAnimatrixSetting::ArmourShieldCurvature:
			case EAnimatrixSetting::ArmourShieldBossRadius:
			case EAnimatrixSetting::ArmourShieldFaceGloss:
			case EAnimatrixSetting::ArmourMailSize:
			case EAnimatrixSetting::ArmourMailDensity:
			case EAnimatrixSetting::ButtonSize:
			case EAnimatrixSetting::ButtonSpacing:
			case EAnimatrixSetting::ButtonShadow:
			case EAnimatrixSetting::ZipperLength:
			case EAnimatrixSetting::ZipperPullPosition:
			case EAnimatrixSetting::ZipperToothSize:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ArmourSettings ar = t.armour;
				switch (setting)
				{
				case EAnimatrixSetting::HeadwearScale: ar.headwear.scale = clamp(value, 0.70f, 1.40f); break;
				case EAnimatrixSetting::HeadwearClearance: ar.headwear.clearance = clamp(value, 0.0f, 0.030f); break;
				case EAnimatrixSetting::HeadwearVerticalOffset: ar.headwear.verticalOffset = clamp(value, -0.06f, 0.06f); break;
				case EAnimatrixSetting::HeadwearTilt: ar.headwear.tiltDegrees = clamp(value, -25.0f, 25.0f); break;
				case EAnimatrixSetting::HeadwearThickness: ar.headwear.thickness = clamp(value, 0.001f, 0.015f); break;
				case EAnimatrixSetting::HeadwearCrownHeight: ar.headwear.crownHeight = clamp(value, 0.06f, 0.30f); break;
				case EAnimatrixSetting::HeadwearBrimWidth: ar.headwear.brimWidth = clamp(value, 0.01f, 0.12f); break;
				case EAnimatrixSetting::HeadwearBrimCurl: ar.headwear.brimCurl = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::HeadwearCrownFlare: ar.headwear.crownFlare = clamp(value, -0.15f, 0.25f); break;
				case EAnimatrixSetting::HeadwearRingCount: ar.headwear.ringCount = clamp((int32)(value + 0.5f), 6, 20); break;
				case EAnimatrixSetting::HeadwearEyeSlotHeight: ar.headwear.eyeSlotHeight = clamp(value, 0.006f, 0.035f); break;
				case EAnimatrixSetting::HeadwearEyeSlotAngle: ar.headwear.eyeSlotAngleDeg = clamp(value, 25.0f, 90.0f); break;
				case EAnimatrixSetting::HeadwearVisorProjection: ar.headwear.visorProjection = clamp(value, 0.0f, 0.08f); break;
				case EAnimatrixSetting::HeadwearCrownPoint: ar.headwear.crownPoint = clamp(value, 0.0f, 0.12f); break;
				case EAnimatrixSetting::HeadwearNasalLength: ar.headwear.nasalLength = clamp(value, 0.03f, 0.14f); break;
				case EAnimatrixSetting::HeadwearNasalWidth: ar.headwear.nasalWidth = clamp(value, 0.006f, 0.035f); break;
				case EAnimatrixSetting::HeadwearNasalProjection: ar.headwear.nasalProjection = clamp(value, 0.004f, 0.045f); break;
				case EAnimatrixSetting::HeadwearBonnetBrimDepth: ar.headwear.bonnetBrimDepth = clamp(value, 0.03f, 0.20f); break;
				case EAnimatrixSetting::HeadwearBonnetBrimFlare: ar.headwear.bonnetBrimFlare = clamp(value, -0.20f, 0.80f); break;
				case EAnimatrixSetting::HeadwearBonnetCrownHeight: ar.headwear.bonnetCrownHeight = clamp(value, 0.0f, 0.12f); break;
				case EAnimatrixSetting::HeadwearBonnetRibbonLength: ar.headwear.bonnetRibbonLength = clamp(value, 0.0f, 0.35f); break;
				case EAnimatrixSetting::HeadwearGloss: ar.headwear.gloss = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::ArmourCuirassClearance: ar.cuirassClearance = clamp(value, 0.002f, 0.030f); break;
				case EAnimatrixSetting::ArmourCuirassThickness: ar.cuirassThickness = clamp(value, 0.001f, 0.015f); break;
				case EAnimatrixSetting::ArmourCuirassLowerTrim: ar.cuirassLowerTrim = clamp(value, 0.0f, 0.55f); break;
				case EAnimatrixSetting::ArmourCuirassUpperTrim: ar.cuirassUpperTrim = clamp(value, 0.55f, 1.0f); break;
				case EAnimatrixSetting::ArmourStrapWidth: ar.strapWidth = clamp(value, 0.010f, 0.070f); break;
				case EAnimatrixSetting::ArmourStrapThickness: ar.strapThickness = clamp(value, 0.001f, 0.012f); break;
				case EAnimatrixSetting::ArmourLegRingCount: ar.legRingCount = clamp((int32)(value + 0.5f), 3, 14); break;
				case EAnimatrixSetting::ArmourLegClearance: ar.legClearance = clamp(value, 0.002f, 0.025f); break;
				case EAnimatrixSetting::ArmourLegThickness: ar.legThickness = clamp(value, 0.001f, 0.012f); break;
				case EAnimatrixSetting::ArmourPoleynRadius: ar.poleynRadius = clamp(value, 0.004f, 0.045f); break;
				case EAnimatrixSetting::ArmourArmRingCount: ar.armRingCount = clamp((int32)(value + 0.5f), 3, 12); break;
				case EAnimatrixSetting::ArmourArmClearance: ar.armClearance = clamp(value, 0.002f, 0.025f); break;
				case EAnimatrixSetting::ArmourArmThickness: ar.armThickness = clamp(value, 0.001f, 0.012f); break;
				case EAnimatrixSetting::ArmourCouterRadius: ar.couterRadius = clamp(value, 0.004f, 0.035f); break;
				case EAnimatrixSetting::ArmourGauntletClearance: ar.gauntletClearance = clamp(value, 0.001f, 0.012f); break;
				case EAnimatrixSetting::ArmourGauntletThickness: ar.gauntletThickness = clamp(value, 0.001f, 0.008f); break;
				case EAnimatrixSetting::ArmourFingerStrapWidth: ar.fingerStrapWidth = clamp(value, 0.003f, 0.016f); break;
				case EAnimatrixSetting::ArmourFingerStrapThickness: ar.fingerStrapThickness = clamp(value, 0.001f, 0.006f); break;
				case EAnimatrixSetting::ArmourMetalGloss: ar.metalGloss = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::ArmourSabatonLameCount: ar.sabatonLameCount = clamp((int32)(value + 0.5f), 3, 10); break;
				case EAnimatrixSetting::ArmourSabatonLameThickness: ar.sabatonLameThickness = clamp(value, 0.002f, 0.008f); break;
				case EAnimatrixSetting::ArmourSabatonCuffHeight: ar.sabatonCuffHeight = clamp(value, 0.08f, 0.24f); break;
				case EAnimatrixSetting::ArmourSabatonToePoint: ar.sabatonToePoint = clamp(value, 0.0f, 0.045f); break;
				case EAnimatrixSetting::ArmourShieldScale: ar.shieldScale = clamp(value, 0.6f, 1.6f); break;
				case EAnimatrixSetting::ArmourShieldThickness: ar.shieldThickness = clamp(value, 0.005f, 0.030f); break;
				case EAnimatrixSetting::ArmourShieldCurvature: ar.shieldCurvature = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::ArmourShieldBossRadius: ar.shieldBossRadius = clamp(value, 0.025f, 0.140f); break;
				case EAnimatrixSetting::ArmourShieldFaceGloss: ar.shieldFaceGloss = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::ArmourMailSize: ar.mailSize = clamp(value, 0.006f, 0.040f); break;
				case EAnimatrixSetting::ArmourMailDensity: ar.mailDensity = clamp(value, 0.4f, 2.5f); break;
				case EAnimatrixSetting::ButtonSize: ar.buttons.sizeMm = clamp(value, 4.0f, 30.0f); break;
				case EAnimatrixSetting::ButtonSpacing: ar.buttons.spacingMm = clamp(value, 6.0f, 80.0f); break;
				case EAnimatrixSetting::ButtonShadow: ar.buttons.shadowStrength = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::ZipperLength: ar.buttons.zipperLengthMm = clamp(value, 60.0f, 450.0f); break;
				case EAnimatrixSetting::ZipperPullPosition: ar.buttons.zipperPullPosition = clamp(value, 0.0f, 1.0f); break;
				case EAnimatrixSetting::ZipperToothSize: ar.buttons.zipperToothSizeMm = clamp(value, 2.0f, 8.0f); break;
				default: break;
				}
				ApplyArmourSettings(ar);
				break;
			}
			case EAnimatrixSetting::BootHeight:
			case EAnimatrixSetting::ShoeToeCapArch:
			case EAnimatrixSetting::ShoeHeelSlope:
			case EAnimatrixSetting::ShoeWellingtonToeCapThickness:
			case EAnimatrixSetting::SoleGloss:
			case EAnimatrixSetting::UpperGloss:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShoeSettings s = t.soles;
				if (setting == EAnimatrixSetting::SoleHeight) s.soleHeight = clamp(value, 0.005f, 0.05f);
				else if (setting == EAnimatrixSetting::SoleToeRise) s.toeRise = clamp(value, 0.0f, 0.03f);
				else if (setting == EAnimatrixSetting::SoleHeelElevation) s.heelElevation = clamp(value, 0.0f, 0.03f);
				else if (setting == EAnimatrixSetting::ShoeCollarHeight) s.collarHeight = clamp(value, 0.02f, 0.12f);
				else if (setting == EAnimatrixSetting::BootHeight) s.bootHeight = clamp(value, 0.08f, 0.42f);
				else if (setting == EAnimatrixSetting::ShoeToeCapArch) s.toeCapArch = clamp(value, -0.02f, 0.06f);
				else if (setting == EAnimatrixSetting::ShoeHeelSlope) s.heelSlope = clamp(value, 5.0f, 45.0f);
				else if (setting == EAnimatrixSetting::ShoeWellingtonToeCapThickness) s.wellingtonToeCapThickness = clamp(value, 0.001f, 0.003f);
				else if (setting == EAnimatrixSetting::SoleGloss) s.soleGloss = clamp(value, 0.0f, 1.0f);
				else s.upperGloss = clamp(value, 0.0f, 1.0f);
				ApplySolesSettings(s);
				break;
			}
			case EAnimatrixSetting::ShoeFootBend:
				shoeStage->SetFootBend(Degrees{ clamp(value, -50.0f, 30.0f) });
				break;
			case EAnimatrixSetting::ShirtGloss:
			{
				ShirtSettings s = CurrentShirtSettings();
				s.gloss = clamp(value, 0.0f, 1.0f);
				ApplyShirtSettings(s);
			}
			break;
			case EAnimatrixSetting::TrouserGloss:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				TrousersSettings s = t.trousers;
				s.gloss = clamp(value, 0.0f, 1.0f);
				ApplyTrousersSettingsKeepShown(s);
				for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->SetTrousersSettings(s);
			}
			break;
			case EAnimatrixSetting::ClothGloss:
				clothStage->SetClothGloss(clamp(value, 0.0f, 1.0f));
				break;
			case EAnimatrixSetting::ShirtNarrowness:
			case EAnimatrixSetting::ShirtLength:
			case EAnimatrixSetting::ShirtSleeveLength:
			case EAnimatrixSetting::ShirtUpperArmTaper:
			case EAnimatrixSetting::ShirtWristTaper:
			case EAnimatrixSetting::ShirtCuffHeight:
			case EAnimatrixSetting::ShirtBoningStiffness:
			case EAnimatrixSetting::ShirtSeamDepth:
			{
				StageTelemetry t{};
				ReadApparelTelemetry(t);
				ShirtSettings s = t.shirt;
				if (setting == EAnimatrixSetting::ShirtNarrowness) s.fit = clamp(value, -1.0f, 1.0f);
				else if (setting == EAnimatrixSetting::ShirtLength) s.lengthBelowWaist = clamp(value, -0.12f, 1.0f);
				else if (setting == EAnimatrixSetting::ShirtSleeveLength) s.sleeveLength = clamp(value, 0.20f, 1.95f);
				else if (setting == EAnimatrixSetting::ShirtUpperArmTaper) s.upperArmTaper = clamp(value, -1.0f, 1.0f);
				else if (setting == EAnimatrixSetting::ShirtWristTaper) s.wristTaper = clamp(value, -1.0f, 1.0f);
				else if (setting == EAnimatrixSetting::ShirtCuffHeight) s.cuffHeight = clamp(value, 0.0f, 0.12f);
				else if (setting == EAnimatrixSetting::ShirtBoningStiffness) s.boningStiffness = clamp(value, 0.0f, 1.0f);
				else if (setting == EAnimatrixSetting::ShirtSeamDepth) s.seamDepth = clamp(value, 0.0f, 0.006f);
				ApplyShirtSettings(s);
				break;
			}
			default: break;
			}
		}

		// ---- Character Customization ----

		void BuildStage()
		{
			// The weapon stage lets go of its bodies first, as the track's stage cannot fold the doll's skin while any body is bound to it
			bool wasWeapons = weaponStage->IsActive();
			weaponStage->Deactivate();
			stage->Build(config);
			OnDollBuilt();
			weaponStage->Build(config);
			if (wasWeapons && mode == EAnimatrixMode::Weapons) weaponStage->Activate();
			clothStage->Build(config);
			if (mode == EAnimatrixMode::Cloth) clothStage->Activate(); // The track's stage may have taken the scene back as it rebuilt
			shoeStage->Build(config);
			if (mode == EAnimatrixMode::ShoeDesign) shoeStage->Activate();
			for (int32 i = 0; i < (int32)Apparel::EGarmentStudioKind::Count; i++) garmentStages[i]->Build(config);
			if (auto* gs = ActiveGarmentStage()) gs->Activate();
			poseStage->Build(config);
			if (mode == EAnimatrixMode::KeyFramePose) poseStage->Activate();
			hairStage->Build(config);
			if (mode == EAnimatrixMode::HairEditor) hairStage->Activate();
			braidStage->Build(config);
			if (mode == EAnimatrixMode::BraidEditor) braidStage->Activate();
			analysisStage->Build(config);
			if (mode == EAnimatrixMode::Analysis) analysisStage->Activate();
			// List the saved hair styles, buns, morphs and combat logs, so their combos are filled from the start rather than only after a reload
			RefreshSavedHairLists();
			RefreshSavedMorphs();
			RefreshSavedCombatLogs();
		}

		// The doll was built afresh: her face is bound to its new mesh, keeping the makeover she wore, and the face view is put back if it was on
		void OnDollBuilt()
		{
			dragNode = Face::FaceNodeIndex::Invalid();
			hoverNode = Face::FaceNodeIndex::Invalid();
			faceStudio->Unbind();

			HString meshName;
			auto& doll = config.doll;
			if (doll.face.length() > 0 && stage->TryGetSubModelMeshName(doll.face, meshName))
			{
				try
				{
					Face::FaceNodeSpec nodes[MAX_FACE_NODES];
					for (int32 i = 0; i < doll.faceNodeCount; i++)
					{
						auto& n = doll.faceNodes[i];
						nodes[i].name = n.name.c_str();
						nodes[i].boneName = n.bone.c_str();
						nodes[i].axis = n.axis;
						nodes[i].minOffset = n.minOffset;
						nodes[i].maxOffset = n.maxOffset;
						nodes[i].pickRadius = n.pickRadius;
						nodes[i].facing = n.hasFacing ? n.facing : Vec3{ 0, 0, 0 };
					}
					faceStudio->Bind(doll.path, doll.face, doll.body, meshName, nodes, doll.faceNodeCount);
					faceStudio->ScanMakeovers();
				}
				catch (IException& ex)
				{
					if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "Face: %s", ex.Message());
					SetStatus("Face: %s", ex.Message());
				}
			}

			if (mode == EAnimatrixMode::Face)
			{
				EnterFaceView();
			}
		}

		void EnterFaceView()
		{
			auto* sculpt = faceStudio->Sculpt();
			if (!sculpt)
			{
				SetStatus("Character Customization: the doll has no face to sculpt. Name it with (Face <sub model>) in the (Doll ...) of the doll file");
				return;
			}

			Vec3 lo, hi;
			sculpt->GetBindBounds(lo, hi);
			Vec3 centre = (lo + hi) * 0.5f;
			float height = max(hi.z - lo.z, max(hi.y - lo.y, hi.x - lo.x));
			stage->SetFaceView(true, centre, max(0.3f, 2.2f * height));
		}

		void SetMode(EAnimatrixMode newMode)
		{
			if (dragNode && faceStudio->Sculpt())
			{
				faceStudio->Sculpt()->EndStroke();
			}
			dragNode = Face::FaceNodeIndex::Invalid();
			hoverNode = Face::FaceNodeIndex::Invalid();

			EAnimatrixMode oldMode = mode;
			if (oldMode != newMode) ReleaseCameraKeys();
			mode = newMode;
			hasFaceSkin = false;
			gui->SetMode(mode);

			// The Weapons mode has a scene of its own. Entering it starts her afresh in her fighting stance; leaving it gives the screen back to the track's stage as it was left
			if (oldMode == EAnimatrixMode::Weapons && mode != EAnimatrixMode::Weapons)
			{
				weaponStage->Deactivate();
				if (sharedDollMorphStale)
				{
					ApplyModelMorph(pendingMorph[0]);
					sharedDollMorphStale = false;
				}
				stage->ActivateScene();
			}

			// So has the Cloth mode. Entering it hangs the cloth afresh; leaving it gives the screen back to the track's stage
			if (oldMode == EAnimatrixMode::Cloth && mode != EAnimatrixMode::Cloth)
			{
				clothStage->Deactivate();
				stage->ActivateScene();
			}

			if (oldMode == EAnimatrixMode::ShoeDesign && mode != EAnimatrixMode::ShoeDesign)
			{
				shoeStage->Deactivate();
				stage->ActivateScene();
			}

			if (IsGarmentMode(oldMode) && oldMode != mode)
			{
				garmentStages[GarmentKindIndex(oldMode)]->Deactivate();
				if (!IsGarmentMode(mode) && mode != EAnimatrixMode::ShoeDesign && mode != EAnimatrixMode::Cloth && mode != EAnimatrixMode::Weapons && mode != EAnimatrixMode::KeyFramePose && mode != EAnimatrixMode::HairEditor && mode != EAnimatrixMode::Analysis && mode != EAnimatrixMode::BraidEditor)
				{
					stage->ActivateScene();
				}
			}

			if (oldMode == EAnimatrixMode::KeyFramePose && mode != EAnimatrixMode::KeyFramePose)
			{
				poseStage->Deactivate();
				if (!IsGarmentMode(mode) && mode != EAnimatrixMode::ShoeDesign && mode != EAnimatrixMode::Cloth && mode != EAnimatrixMode::Weapons && mode != EAnimatrixMode::HairEditor && mode != EAnimatrixMode::Analysis && mode != EAnimatrixMode::BraidEditor)
				{
					stage->ActivateScene();
				}
			}

			if (mode == EAnimatrixMode::Face)
			{
				EnterFaceView();
			}
			else
			{
				stage->SetFaceView(false, Vec3{ 0,0,0 }, 0);
			}

			if (mode == EAnimatrixMode::Weapons)
			{
				weaponStage->Activate();
			}

			if (mode == EAnimatrixMode::Cloth && oldMode != EAnimatrixMode::Cloth)
			{
				clothStage->Activate();
			}

			if (mode == EAnimatrixMode::ShoeDesign && oldMode != EAnimatrixMode::ShoeDesign)
			{
				shoeStage->Activate();
			}

			if (IsGarmentMode(mode) && oldMode != mode)
			{
				StageTelemetry t{};
				stage->GetTelemetry(t);
				IGarmentStage* gs = garmentStages[GarmentKindIndex(mode)];
				gs->SetShirtSettings(t.shirt);
				gs->SetTrousersSettings(t.trousers);
				if (mode == EAnimatrixMode::TightsDesign) gs->SetTightsSettings(t.tights);
				if (mode == EAnimatrixMode::BodywearDesign) gs->SetBodywearSettings(t.bodywear);
				gs->Activate();
			}

			if (mode == EAnimatrixMode::KeyFramePose && oldMode != EAnimatrixMode::KeyFramePose)
			{
				poseStage->Activate();
			}

			// So has the Hair Editor. Entering it shows the head afresh; leaving it gives the screen back to the track's stage, unless the new mode has a scene of its own
			if (oldMode == EAnimatrixMode::HairEditor && mode != EAnimatrixMode::HairEditor && mode != EAnimatrixMode::Analysis)
			{
				// Deactivate clears the editor, so copy what it is showing now onto the locomotion doll first
				HairEditorSnapshot hairNow{};
				hairStage->ExportCurrentHair(OUT hairNow);
				stage->ApplyHairEditorSnapshot(hairNow);
				if (weaponStage) weaponStage->ApplyHairEditorSnapshot(hairNow);
				hairStage->Deactivate();
				if (!IsGarmentMode(mode) && mode != EAnimatrixMode::ShoeDesign && mode != EAnimatrixMode::Cloth && mode != EAnimatrixMode::Weapons && mode != EAnimatrixMode::KeyFramePose && mode != EAnimatrixMode::Analysis && mode != EAnimatrixMode::BraidEditor)
				{
					stage->ActivateScene();
				}
			}

			if (mode == EAnimatrixMode::HairEditor && oldMode != EAnimatrixMode::HairEditor)
			{
				hairStage->Activate();
			}

			// Hair editor left active across Analysis: copy it when the locomotion screen is shown again
			if (mode == EAnimatrixMode::Locomotion && oldMode != EAnimatrixMode::Locomotion && hairStage && hairStage->IsActive() && oldMode != EAnimatrixMode::HairEditor)
			{
				HairEditorSnapshot hairNow{};
				hairStage->ExportCurrentHair(OUT hairNow);
				stage->ApplyHairEditorSnapshot(hairNow);
			}

			if (mode == EAnimatrixMode::Weapons && oldMode != EAnimatrixMode::Weapons && oldMode != EAnimatrixMode::HairEditor && hairStage && hairStage->IsActive())
			{
				HairEditorSnapshot hairNow{};
				hairStage->ExportCurrentHair(OUT hairNow);
				if (weaponStage) weaponStage->ApplyHairEditorSnapshot(hairNow);
			}

			if (oldMode == EAnimatrixMode::Analysis && mode != EAnimatrixMode::Analysis)
			{
				analysisStage->Deactivate();
				if (!IsGarmentMode(mode) && mode != EAnimatrixMode::ShoeDesign && mode != EAnimatrixMode::Cloth && mode != EAnimatrixMode::Weapons && mode != EAnimatrixMode::KeyFramePose && mode != EAnimatrixMode::HairEditor && mode != EAnimatrixMode::BraidEditor)
				{
					stage->ActivateScene();
				}
			}

			if (mode == EAnimatrixMode::Analysis && oldMode != EAnimatrixMode::Analysis)
			{
				analysisStage->Activate();
				AnalysisTelemetry at;
				analysisStage->GetTelemetry(OUT at);
				if (!at.isLoaded && selectedCombatLogIdx >= 0 && selectedCombatLogIdx < (int32)savedCombatLogs.size())
				{
					char st[256] = {};
					analysisStage->LoadLog(savedCombatLogs[(size_t)selectedCombatLogIdx].c_str(), OUT st, sizeof(st));
					if (st[0]) SetStatus(st);
				}
			}
			if (oldMode == EAnimatrixMode::BraidEditor && mode != EAnimatrixMode::BraidEditor)
			{
				braidStage->Deactivate();
				if (!IsGarmentMode(mode) && mode != EAnimatrixMode::ShoeDesign && mode != EAnimatrixMode::Cloth && mode != EAnimatrixMode::Weapons && mode != EAnimatrixMode::KeyFramePose && mode != EAnimatrixMode::HairEditor && mode != EAnimatrixMode::Analysis)
				{
					stage->ActivateScene();
				}
			}

			if (mode == EAnimatrixMode::BraidEditor && oldMode != EAnimatrixMode::BraidEditor)
			{
				braidStage->SetCardSettings(hairStage->CardSettings());
				braidStage->Activate();
			}

			// The track's stage and the Face view draw the track's scene. Every other mode has a scene of its own,
			// and the track's stage must not replace it when a clothing setting changes
			stage->SetSceneListed(mode == EAnimatrixMode::Locomotion || mode == EAnimatrixMode::Face);
			UpdateHighlight();
		}

		void UpdateFacePage()
		{
			FacePageInfo info{};
			auto* sculpt = faceStudio->Sculpt();
			info.isBound = sculpt != nullptr;
			info.makeover = faceStudio->SelectedMakeover();
			info.makeoverCount = faceStudio->MakeoverCount();
			info.makeoverIndex = 0;
			for (int32 i = 0; i < info.makeoverCount; i++)
			{
				if (EqI(faceStudio->MakeoverName(i), info.makeover)) info.makeoverIndex = i + 1;
			}
			if (sculpt)
			{
				info.editedVertices = sculpt->EditedVertexCount();
				info.undoDepth = sculpt->UndoDepth();
			}
			gui->UpdateFacePage(info);
		}

		void CycleMakeover(int32 delta)
		{
			try
			{
				faceStudio->CycleMakeover(delta);
				cstr name = faceStudio->SelectedMakeover();
				SetStatus("Face: %s", *name ? name : "(Default)");
			}
			catch (IException& ex)
			{
				SetStatus("Face: %s", ex.Message());
			}
		}

		void SaveFace(bool asNew)
		{
			if (!faceStudio->Sculpt())
			{
				SetStatus("Face: there is no face to save");
				return;
			}

			try
			{
				cstr selected = faceStudio->SelectedMakeover();
				if (asNew || *selected == 0)
				{
					faceStudio->SaveNewMakeover();
				}
				else
				{
					HString name = selected;
					faceStudio->SaveMakeover(name.c_str());
				}
				SetStatus("Face saved as %s in content/save/makeovers/", faceStudio->SelectedMakeover());
			}
			catch (IException& ex)
			{
				SetStatus("Face: %s", ex.Message());
			}
		}

		// File > Load: in Locomotion the preset is reloaded; in Character Customization the selected makeover is put back on her face, undoing what was done since
		void FileLoad()
		{
			if (mode == EAnimatrixMode::Face)
			{
				try
				{
					HString name = faceStudio->SelectedMakeover();
					faceStudio->SelectMakeover(name.c_str());
					SetStatus("Face loaded: %s", name.length() > 0 ? name.c_str() : "(Default)");
				}
				catch (IException& ex)
				{
					SetStatus("Face: %s", ex.Message());
				}
			}
			else
			{
				ReloadPreset("Load");
			}
		}

		// File > Save: the preset in Locomotion, her face as its makeover in Character Customization
		void FileSave()
		{
			if (mode == EAnimatrixMode::Face)
			{
				SaveFace(false);
			}
			else if (mode == EAnimatrixMode::Weapons)
			{
				SetStatus("The weapons, guards and swings are edited in %s, which reloads as it is saved", config.weaponsFile.length() > 0 ? config.weaponsFile.c_str() : "the weapons file of the preset");
			}
			else if (mode == EAnimatrixMode::Cloth)
			{
				SetStatus("The Cloth mode has nothing to save: its wind and fabric are set by the sliders");
			}
			else if (mode == EAnimatrixMode::KeyFramePose)
			{
				char poseNameBuf[128] = {};
				gui->GetPoseNameText(OUT poseNameBuf, (int32)sizeof(poseNameBuf));
				char msg[320] = {};
				poseStage->SaveCurrentPose(poseNameBuf, OUT msg, sizeof(msg));
				SetStatus("%s", msg);
			}
			else
			{
				HString saved;
				if (SavePreset(saved)) SetStatus("Saved %s", saved.c_str());
			}
		}

		void Exit()
		{
			isExitRequested = true;
			if (!options.isSelfTest)
			{
				Windows::SendCloseEvent(platform.os.mainWindow);
			}
		}

		// The camera of the face view exactly as the renderer draws it: its world to screen matrix, the inverse, the eye, and the screen span the renderer projects onto.
		// Rococo's projection takes the field of view as the horizontal one (A = 1 / tan, B = aspect / tan), so a hand-built projection that takes it as vertical misplaces points off the centre
		bool TryGetFaceCamera(Matrix4x4& worldToScreen, Matrix4x4& screenToWorld, Vec3& eye, Vec2i& span, Matrix4x4& model) const
		{
			if (!stage->TryGetFaceViewModelMatrix(model))
			{
				return false;
			}

			GuiMetrics metrics;
			platform.graphics.renderer.GetGuiMetrics(metrics);
			span = metrics.screenSpan;
			if (span.x <= 0 || span.y <= 0)
			{
				return false;
			}

			Matrix4x4 world, proj;
			Vec4 eye4, viewDir;
			platform.graphics.scene.GetCamera(worldToScreen, world, proj, eye4, viewDir);
			eye = Vec3{ eye4.x, eye4.y, eye4.z };

			// Prefer the transforms the skinned pass of this frame was drawn with, captured at draw time
			if (hasDrawnFaceFrame)
			{
				worldToScreen = drawnWorldToScreen;
				eye = drawnEye;
				if (hasDrawnFaceModel)
				{
					model = drawnFaceModel;
				}
			}

			screenToWorld = InvertMatrix(worldToScreen);
			return true;
		}

		// The world point of a point of clip space, before the divide
		static bool TryUnproject(const Matrix4x4& screenToWorld, float ndcX, float ndcY, float ndcZ, Vec3& world)
		{
			Vec4 h = screenToWorld * Vec4{ ndcX, ndcY, ndcZ, 1.0f };
			if (!isfinite(h.w) || fabsf(h.w) < 1.0e-12f) return false;
			world = Vec3{ h.x / h.w, h.y / h.w, h.z / h.w };
			return IsFinite(world);
		}

		// Model space of her face from world space, by the inverse of her model matrix, a rotation and a translation
		static Vec3 WorldToModelDirection(const Matrix4x4& model, cr_vec3 w)
		{
			return Vec3{ model.row0.x * w.x + model.row1.x * w.y + model.row2.x * w.z, model.row0.y * w.x + model.row1.y * w.y + model.row2.y * w.z, model.row0.z * w.x + model.row1.z * w.y + model.row2.z * w.z };
		}

		bool TryPickFace(Vec2i screen, Face::FacePick& pick, float& depth) const
		{
			auto* sculpt = faceStudio->Sculpt();
			Matrix4x4 worldToScreen, screenToWorld;
			Vec3 eye;
			Vec2i span;
			Matrix4x4 model;
			if (!sculpt || !TryGetFaceCamera(worldToScreen, screenToWorld, eye, span, model))
			{
				return false;
			}

			// The ray through the pixel, from the near plane to the far plane of the renderer's projection, in the model space of her face
			float nx = 2.0f * (screen.x + 0.5f) / span.x - 1.0f;
			float ny = 1.0f - 2.0f * (screen.y + 0.5f) / span.y;
			Vec3 nearPoint, farPoint;
			if (!TryUnproject(screenToWorld, nx, ny, 0.0f, nearPoint) || !TryUnproject(screenToWorld, nx, ny, 1.0f, farPoint))
			{
				return false;
			}

			Vec3 translation{ model.row0.w, model.row1.w, model.row2.w };
			Vec3 origin = WorldToModelDirection(model, nearPoint - translation);
			Vec3 direction = WorldToModelDirection(model, farPoint - nearPoint);
			if (!sculpt->TryPick(origin, direction, pick))
			{
				return false;
			}

			depth = Length(TransformPosition(model, pick.point) - eye);
			return true;
		}

		// Where a point of the model space of her face is on the screen, in pixels, unrounded, its depth along the view, and how many pixels a metre spans at that depth. False if the face view is off or the point is behind the camera
		bool TryProjectModelPointF(cr_vec3 modelPoint, Vec2& screen, float& depth, float& pixelsPerMetre) const
		{
			Matrix4x4 worldToScreen, screenToWorld;
			Vec3 eye;
			Vec2i span;
			Matrix4x4 model;
			if (!TryGetFaceCamera(worldToScreen, screenToWorld, eye, span, model))
			{
				return false;
			}

			Vec3 world = TransformPosition(model, modelPoint);
			Vec4 clip = worldToScreen * Vec4{ world.x, world.y, world.z, 1.0f };
			if (!isfinite(clip.w) || clip.w <= 0.001f) return false; // Behind the camera
			float nx = clip.x / clip.w;
			float ny = clip.y / clip.w;
			screen = Vec2{ (nx + 1.0f) * 0.5f * span.x, (1.0f - ny) * 0.5f * span.y };
			depth = Length(world - eye);

			// Pixels a metre spans across the screen at that depth: a small step along the camera's right, from the world to camera matrix
			Matrix4x4 worldToCamera, proj;
			Vec4 eye4, viewDir;
			Matrix4x4 unused;
			platform.graphics.scene.GetCamera(unused, worldToCamera, proj, eye4, viewDir);
			Vec3 right{ worldToCamera.row0.x, worldToCamera.row0.y, worldToCamera.row0.z };
			Vec2 shifted;
			Vec4 clip2 = worldToScreen * Vec4{ world.x + right.x * 0.001f, world.y + right.y * 0.001f, world.z + right.z * 0.001f, 1.0f };
			pixelsPerMetre = 0;
			if (clip2.w > 0.001f)
			{
				shifted = Vec2{ (clip2.x / clip2.w + 1.0f) * 0.5f * span.x, (1.0f - clip2.y / clip2.w) * 0.5f * span.y };
				pixelsPerMetre = Length(Vec2{ shifted.x - screen.x, shifted.y - screen.y }) * 1000.0f;
			}
			return true;
		}

		bool TryProjectModelPoint(cr_vec3 modelPoint, Vec2i& screen) const override
		{
			Vec2 s;
			float depth, pixelsPerMetre;
			if (!TryProjectModelPointF(modelPoint, s, depth, pixelsPerMetre))
			{
				return false;
			}

			screen = Vec2i{ (int32)floorf(s.x), (int32)floorf(s.y) };
			return true;
		}

		// ---- The nodes of her face ----

		static constexpr float MIN_NODE_PIXELS = 6.0f;  // A node is drawn and picked no smaller than this radius on the screen, and no larger than the next, whatever its pick radius and the zoom
		static constexpr float MAX_NODE_PIXELS = 24.0f;
		static constexpr float NODE_OCCLUSION = 0.02f;  // A node more than this many metres behind her skin under it, as from behind her head, is hidden. Bones lie under the skin, the nose tip some 8 mm

		// Fills faceSkin and faceFolds from the stage unless they are already those of this frame. False if she has no face skinning
		bool RefreshFaceSkin() const
		{
			if (hasFaceSkin) return !faceSkin.empty();

			int32 boneCount = 0;
			if (!stage->TryGetFaceSkinning(nullptr, nullptr, 0, boneCount) || boneCount <= 0)
			{
				faceSkin.clear();
				faceFolds.clear();
				return false;
			}

			faceSkin.assign((size_t)boneCount, Matrix4x4::Identity());
			faceFolds.assign((size_t)boneCount, 0);
			if (!stage->TryGetFaceSkinning(faceSkin.data(), faceFolds.data(), boneCount, boneCount))
			{
				faceSkin.clear();
				faceFolds.clear();
				return false;
			}

			hasFaceSkin = true;
			return true;
		}

		// Where the node's handle is on her face, and the way it faces, in model space: the anchor vertex of the node, the LOD0 vertex the node moves most,
		// skinned by the current bone matrices of her face as the GPU skins it, node offsets and edits included. If there is no such vertex, the bone's bind origin plus offset, and the node's facing
		bool GetNodeHandlePose(const Face::IFaceSculpt& sculpt, Face::FaceNodeIndex index, const Face::FaceNode& node, Vec3& position, Vec3& facing) const
		{
			position = node.position;
			facing = node.facing;

			if (!RefreshFaceSkin()) return false;

			Vec3 p{ 0, 0, 0 }, n{ 0, 0, 0 };
			if (!sculpt.TryGetNodeAnchor(index, { faceSkin.data(), faceSkin.size() }, { faceFolds.data(), faceFolds.size() }, p, n)) return false;
			position = p;
			facing = n;
			return true;
		}

		// True if the normal of the node's anchor vertex, skinned and turned into the world by her current model matrix, points towards the camera. A node facing away is hidden and cannot be picked
		bool IsFacingCamera(cr_vec3 position, cr_vec3 facing) const
		{
			Matrix4x4 worldToScreen, screenToWorld;
			Vec3 eye{ 0, 0, 0 };
			Vec2i span{ 0, 0 };
			Matrix4x4 model = Matrix4x4::Identity();
			if (!TryGetFaceCamera(worldToScreen, screenToWorld, eye, span, model))
			{
				return false;
			}

			Vec4 f = model * Vec4{ facing.x, facing.y, facing.z, 0.0f };
			Vec3 world = TransformPosition(model, position);
			return Dot(Vec3{ f.x, f.y, f.z }, eye - world) > 0.0f;
		}

		// Where the node's circle is on the screen, and its radius in pixels. False if it is off the view, faces away from the camera, or is hidden behind her face.
		// The circle is a screen aligned billboard: its centre is the node's bone, bind origin plus offset, under her current model matrix, projected by the renderer's world to screen matrix, and its shape is a circle whatever the view
		bool TryGetNodeCircle(Face::FaceNodeIndex index, Vec2& centre, float& radius) const
		{
			auto* sculpt = faceStudio->Sculpt();
			Face::FaceNode node;
			float depth, pixelsPerMetre;
			if (!sculpt || !sculpt->TryGetNode(index, node))
			{
				return false;
			}

			Vec3 handlePosition{ 0, 0, 0 }, handleFacing{ 0, 0, 0 };
			GetNodeHandlePose(*sculpt, index, node, handlePosition, handleFacing);
			if (!TryProjectModelPointF(handlePosition, centre, depth, pixelsPerMetre))
			{
				return false;
			}

			if (!IsFacingCamera(handlePosition, handleFacing))
			{
				return false;
			}

			Face::FacePick pick;
			float skinDepth;
			if (TryPickFace(Vec2i{ (int32)floorf(centre.x), (int32)floorf(centre.y) }, pick, skinDepth) && skinDepth < depth - NODE_OCCLUSION)
			{
				return false;
			}

			radius = clamp(node.pickRadius * pixelsPerMetre, MIN_NODE_PIXELS, MAX_NODE_PIXELS);
			return true;
		}

		// The node whose circle the cursor is in, the nearest centre if several, or none
		Face::FaceNodeIndex PickNodeAt(Vec2i cursor) const
		{
			auto* sculpt = faceStudio->Sculpt();
			Face::FaceNodeIndex best;
			float bestSq = 0;
			for (int32 k = 0; sculpt && k < sculpt->NodeCount(); k++)
			{
				Vec2 centre;
				float radius;
				if (!TryGetNodeCircle(Face::FaceNodeIndex(k), centre, radius)) continue;
				Vec2 d{ cursor.x + 0.5f - centre.x, cursor.y + 0.5f - centre.y };
				float dSq = Dot(d, d);
				if (dSq <= radius * radius && (!best || dSq < bestSq))
				{
					best = Face::FaceNodeIndex(k);
					bestSq = dSq;
				}
			}
			return best;
		}

		static constexpr float NODE_DRAG_PIXELS_PER_RANGE = 180.0f; // Screen pixels of drag along the node's axis that take it from Min to Max, whatever the zoom and the window size

		// The left button drags the node along its axis as it appears on the screen, with a fixed gain: NODE_DRAG_PIXELS_PER_RANGE pixels take it across its whole range,
		// so it can be set finely. Following the axis one to one on the screen made the whole +-5 mm range of the nose tip only some 17 pixels at the face zoom, so a drag jumped to one end or the other.
		// The motion is the change of the cursor position, in pixels, not the raw mouse deltas, which are in the mouse's own units
		void DragNode()
		{
			auto* sculpt = faceStudio->Sculpt();
			Face::FaceNode node;
			if (!sculpt || !sculpt->TryGetNode(dragNode, node)) return;

			constexpr float PROBE = 0.01f; // Metres along the axis whose image gives the axis on the screen
			Vec2 a, b;
			float depthA, depthB, ppmA, ppmB;
			if (!TryProjectModelPointF(node.bindOrigin, a, depthA, ppmA) || !TryProjectModelPointF(node.bindOrigin + node.axis * PROBE, b, depthB, ppmB))
			{
				return;
			}

			Vec2 s{ b.x - a.x, b.y - a.y };
			float sLen = Length(s);
			if (sLen < 2.0f)
			{
				return; // The axis points at the camera, and its image is under 2 pixels long: turn her to drag it
			}

			float range = node.maxOffset - node.minOffset;
			float pixelsAlong = Dot(dragMotion, s) / sLen;
			float offset = dragStartOffset + pixelsAlong * range / NODE_DRAG_PIXELS_PER_RANGE;
			float taken = sculpt->SetNodeOffset(dragNode, offset);
			SetStatus("%s: %+.2f mm (%+.1f to %+.1f mm)", node.name, 1000.0f * taken, 1000.0f * node.minOffset, 1000.0f * node.maxOffset);
		}

		// The circles of the nodes over her face: white, yellow under the cursor, orange while dragged
		void RenderFaceNodes(IGuiRenderContext& g)
		{
			auto* sculpt = faceStudio->Sculpt();
			if (mode != EAnimatrixMode::Face || !sculpt) return;

			for (int32 k = 0; k < sculpt->NodeCount(); k++)
			{
				Face::FaceNodeIndex index(k);
				Vec2 centre;
				float radius;
				if (!TryGetNodeCircle(index, centre, radius)) continue;

				RGBAb colour = index == dragNode ? RGBAb(255, 160, 32, 255) : (index == hoverNode ? RGBAb(255, 240, 64, 255) : RGBAb(255, 255, 255, 230));
				int32 thickness = (index == dragNode || index == hoverNode) ? 2 : 1;
				constexpr int32 SEGMENTS = 24;
				Vec2i last{ (int32)(centre.x + radius), (int32)centre.y };
				for (int32 i = 1; i <= SEGMENTS; i++)
				{
					Radians theta{ 2.0f * PI() * i / SEGMENTS };
					Vec2i next{ (int32)(centre.x + radius * Cos(theta)), (int32)(centre.y + radius * Sin(theta)) };
					Graphics::DrawLine(g, thickness, last, next, colour);
					last = next;
				}
			}
		}

		// The mouse in Character Customization: the left button drags a node, the right turns and tilts the view about her face, and the wheel zooms. True if it took the event
		bool OnFaceMouse(const MouseEvent& me, bool isOverPanel)
		{
			auto* sculpt = faceStudio->Sculpt();
			Vec2i previousCursor = lastCursor;
			lastCursor = me.cursorPos;

			if (dragNode)
			{
				if (me.HasFlag(MouseEvent::LUp))
				{
					if (sculpt) sculpt->EndStroke();
					dragNode = Face::FaceNodeIndex::Invalid();
				}
				else if (!me.HasFlag(MouseEvent::LDown) && previousCursor.x >= 0 && (me.cursorPos.x != previousCursor.x || me.cursorPos.y != previousCursor.y))
				{
					dragMotion.x += (float)(me.cursorPos.x - dragCursor.x);
					dragMotion.y += (float)(me.cursorPos.y - dragCursor.y);
					dragCursor = me.cursorPos;
					DragNode();
				}
				return true;
			}

			hoverNode = !isOverPanel ? PickNodeAt(me.cursorPos) : Face::FaceNodeIndex::Invalid();

			// The nodes come first: a press in a node's circle drags the node, one undo step for the drag
			if (me.HasFlag(MouseEvent::LDown) && !isOverPanel && sculpt && hoverNode)
			{
				Face::FaceNode node;
				if (sculpt->TryGetNode(hoverNode, node))
				{
					sculpt->BeginStroke();
					dragNode = hoverNode;
					dragStartOffset = node.offset;
					dragMotion = Vec2{ 0, 0 };
					dragCursor = me.cursorPos;
					return true;
				}
			}

			return false;
		}

		void OnKeyboardEvent(const KeyboardEventEx& key) override
		{
			if (key.VKey == KEY_SHIFT)
			{
				isShiftHeld = !key.IsUp();
			}

			if (gui->IsEditingText())
			{
				if (platform.graphics.GR.IsVisible())
				{
					auto routing = platform.graphics.GR_Custodian.RouteKeyboardEvent(key, platform.graphics.GR);
					UNUSED(routing);
				}
				// Enter or Escape ends typing in the pose name box, even if Enter found nothing else to move the focus to
				if (key.IsUp() && (key.VKey == KEY_ENTER || key.VKey == KEY_ESCAPE) && gui->IsEditingText())
				{
					platform.graphics.GR.SetFocus(-1);
				}
				return;
			}

			// The free camera moves while W A S D are held (and Up/Down arrows outside HairEditor; HairEditor uses E/Q for camera up/down so arrows edit the hair card)
			{
				bool* held = nullptr;
				switch (key.VKey)
				{
				case KEY_W: held = &freeForwardKey; break;
				case KEY_S: held = &freeBackKey; break;
				case KEY_A: held = &freeLeftKey; break;
				case KEY_D: held = &freeRightKey; break;
				case KEY_UP: if (mode != EAnimatrixMode::HairEditor) held = &freeUpKey; break;
				case KEY_DOWN: if (mode != EAnimatrixMode::HairEditor) held = &freeDownKey; break;
				case KEY_E: if (mode == EAnimatrixMode::HairEditor) held = &freeUpKey; break;
				case KEY_Q: if (mode == EAnimatrixMode::HairEditor) held = &freeDownKey; break;
				default: break;
				}
				if (held)
				{
					*held = !key.IsUp();
					return;
				}
			}
			// Q and Left turn her one way and E and Right the other, for as long as they are held (except HairEditor, where E/Q move camera up/down and Left/Right resize card tip width)
			if (mode != EAnimatrixMode::HairEditor && (key.VKey == KEY_Q || key.VKey == KEY_LEFT || key.VKey == KEY_E || key.VKey == KEY_RIGHT))
			{
				int32& held = (key.VKey == KEY_Q || key.VKey == KEY_LEFT) ? turnLeftKeys : turnRightKeys;
				int32 bit = (key.VKey == KEY_Q || key.VKey == KEY_E) ? 1 : 2;
				held = key.IsUp() ? (held & ~bit) : (held | bit);
				return;
			}

			// While a colour picker of the clothing panel is being typed into, the keys go to it, not to the shortcuts,
			// unless the design screen on show locks that picker, in which case it loses the focus and the key is dropped
			if (gui->IsEditingColour())
			{
				if (gui->DropLockedColourFocus())
				{
					return;
				}
				if (platform.graphics.GR.IsVisible())
				{
					auto routing = platform.graphics.GR_Custodian.RouteKeyboardEvent(key, platform.graphics.GR);
					UNUSED(routing);
				}
				return;
			}

			EAnimatrixAction action = EAnimatrixAction::None;
			if (mode == EAnimatrixMode::Weapons)
			{
				// While the combat recorder runs, releasing the space bar saves the log and ends the recording, as the camera button does.
				// The press is dropped, so that it does not also start a swing in the last frames of the log
				if (key.VKey == KEY_SPACE && weaponStage->IsRecording())
				{
					if (key.IsUp()) Execute(EAnimatrixAction::CombatSnapshot);
					return;
				}

				// The Weapons mode has none of the walk's shortcuts
				switch (key.VKey)
				{
				case KEY_SPACE: action = EAnimatrixAction::SwingPlay; break;
				case KEY_R: action = EAnimatrixAction::WeaponViewReset; break;
				case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
				case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
				default: break;
				}

				if (action != EAnimatrixAction::None)
				{
					bool isRepeat = (key.Flags & 0x4000) != 0;
					if (!key.IsUp() && !isRepeat)
					{
						Execute(action);
					}
					return;
				}
			}
			else if (mode == EAnimatrixMode::KeyFramePose)
			{
				switch (key.VKey)
				{
				case KEY_R: action = EAnimatrixAction::PoseViewReset; break;
				case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
				case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
				default: break;
				}

				if (action != EAnimatrixAction::None)
				{
					bool isRepeat = (key.Flags & 0x4000) != 0;
					if (!key.IsUp() && !isRepeat)
					{
						Execute(action);
					}
					return;
				}
			}
			else if (mode == EAnimatrixMode::ShoeDesign || IsGarmentMode(mode))
			{
				switch (key.VKey)
				{
				case KEY_R: action = mode == EAnimatrixMode::ShoeDesign ? EAnimatrixAction::ShoeViewReset : EAnimatrixAction::GarmentViewReset; break;
				case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
				case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
				default: break;
				}

				if (action != EAnimatrixAction::None)
				{
					bool isRepeat = (key.Flags & 0x4000) != 0;
					if (!key.IsUp() && !isRepeat)
					{
						Execute(action);
					}
					return;
				}
			}
			else if (mode == EAnimatrixMode::HairEditor)
			{
				// Hair Editor has its own card editor keys and never fires walk shortcuts
				if (!key.IsUp())
				{
					bool isRepeat = (key.Flags & 0x4000) != 0;
					switch (key.VKey)
					{
					case KEY_LEFT:
						hairStage->AdjustActiveCardTipWidth(-0.005f);
						return;
					case KEY_RIGHT:
						hairStage->AdjustActiveCardTipWidth(0.005f);
						return;
					case KEY_UP:
						hairStage->AdjustActiveCardLength(0.015f);
						return;
					case KEY_DOWN:
						hairStage->AdjustActiveCardLength(-0.015f);
						return;
					case KEY_NUMPAD1: case KEY_NUMPAD2: case KEY_NUMPAD3:
					case KEY_NUMPAD4: case KEY_NUMPAD5: case KEY_NUMPAD6:
					case KEY_NUMPAD7: case KEY_NUMPAD8: case KEY_NUMPAD9:
						if (!isRepeat) hairStage->SetActiveCardLateralCurve(1 + (int32)(key.VKey - KEY_NUMPAD1));
						return;
					case KEY_1: case KEY_2: case KEY_3:
					case KEY_4: case KEY_5: case KEY_6:
					case KEY_7: case KEY_8: case KEY_9:
						if (!isRepeat) hairStage->SetActiveCardEndCurl(1 + (int32)(key.VKey - KEY_1));
						return;
					case KEY_ENTER:
						if (!isRepeat)
						{
							if (hairStage->IsDrawingFlowSpline()) hairStage->FinishFlowSpline();
							else if (hairStage->IsPlantingCard()) hairStage->ConfirmPlantCard();
						}
						return;
					case KEY_SPACE:
						if (!isRepeat && hairStage->IsPlantingCard()) hairStage->ConfirmPlantCard();
						return;
					case KEY_BACK:
						if (!isRepeat && hairStage->IsDrawingFlowSpline()) hairStage->UndoFlowSplinePoint();
						return;
					case KEY_ESCAPE:
						if (!isRepeat)
						{
							HairPartingOverlay ov{};
							hairStage->GetPartingOverlay(OUT ov);
							if (hairStage->IsDrawingFlowSpline()) hairStage->CancelFlowSpline();
							else if (hairStage->IsCreatingParting()) hairStage->CancelNewParting();
							else if (ov.bunPickMode != 0) hairStage->CancelBunPick();
							else if (hairStage->IsPlantingCard()) hairStage->CancelPlantingCard();
							else hairStage->DeselectCard();
						}
						return;
					case KEY_DELETE:
						if (!isRepeat) hairStage->RemoveSelectedCard();
						return;
					case KEY_R:
						if (!isRepeat)
						{
							SyncHairViewRect();
							hairStage->ResetView();
						}
						return;
					case KEY_F5:
						if (!isRepeat) Execute(EAnimatrixAction::ReloadConfig);
						return;
					case KEY_TAB:
						if (!isRepeat) Execute(EAnimatrixAction::TogglePanel);
						return;
					default:
						break;
					}
				}
				return;
			}
			else if (mode == EAnimatrixMode::BraidEditor)
			{
				switch (key.VKey)
				{
				case KEY_R: action = EAnimatrixAction::BraidViewReset; break;
				case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
				case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
				default: break;
				}
				if (action != EAnimatrixAction::None && !key.IsUp() && (key.Flags & 0x4000) == 0)
				{
					Execute(action);
				}
			}
			else if (mode == EAnimatrixMode::Analysis)
			{
				// The Analysis mode has none of the walk's shortcuts. The steps repeat while held
				switch (key.VKey)
				{
				case KEY_SPACE: action = EAnimatrixAction::AnalysisPlayPause; break;
				case KEY_OEM_COMMA: action = EAnimatrixAction::AnalysisStepBack; break;
				case KEY_OEM_PERIOD: action = EAnimatrixAction::AnalysisStepForward; break;
				case KEY_R: action = EAnimatrixAction::AnalysisResetView; break;
				case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
				case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
				default: break;
				}

				if (action != EAnimatrixAction::None)
				{
					bool isStep = action == EAnimatrixAction::AnalysisStepBack || action == EAnimatrixAction::AnalysisStepForward;
					bool isRepeat = (key.Flags & 0x4000) != 0;
					if (!key.IsUp() && (isStep || !isRepeat))
					{
						Execute(action);
					}
					return;
				}
			}
			else if (mode == EAnimatrixMode::Cloth)
			{
				// The Cloth mode has none of the walk's shortcuts
				switch (key.VKey)
				{
				case KEY_SPACE: action = EAnimatrixAction::ClothReset; break;
				case KEY_L: action = EAnimatrixAction::CycleStageSkinLinks; break;
				case KEY_G: action = EAnimatrixAction::ToggleShirtDiag; break;
				case KEY_F9: action = EAnimatrixAction::DumpShirtSnapshot; break;
				case KEY_R: action = EAnimatrixAction::ClothViewReset; break;
				case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
				case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
				default: break;
				}

				if (action != EAnimatrixAction::None)
				{
					bool isRepeat = (key.Flags & 0x4000) != 0;
					if (!key.IsUp() && !isRepeat)
					{
						Execute(action);
					}
					return;
				}
			}
			else switch (key.VKey)
			{
			case KEY_SPACE: action = EAnimatrixAction::PauseResume; break;
			case KEY_OEM_PERIOD: action = EAnimatrixAction::SingleStep; break;
			case KEY_OEM_4: action = EAnimatrixAction::TimeScaleDown; break;
			case KEY_OEM_6: action = EAnimatrixAction::TimeScaleUp; break;
			case KEY_OEM_MINUS:
			case KEY_SUBTRACT: action = EAnimatrixAction::SpeedDown; break;
			case KEY_OEM_PLUS:
			case KEY_ADD: action = EAnimatrixAction::SpeedUp; break;
			case KEY_1: action = EAnimatrixAction::CameraSide; break;
			case KEY_2: action = EAnimatrixAction::CameraThreeQuarter; break;
			case KEY_3: action = EAnimatrixAction::CameraFront; break;
			case KEY_4: action = EAnimatrixAction::CameraOrbit; break;
			case KEY_R: action = EAnimatrixAction::ViewReset; break;
			case KEY_F5: action = EAnimatrixAction::ReloadConfig; break;
			case KEY_TAB: action = EAnimatrixAction::TogglePanel; break;
			case KEY_B: action = EAnimatrixAction::ToggleBones; break;
			case KEY_L: action = EAnimatrixAction::CycleStageSkinLinks; break;
			case KEY_G: action = EAnimatrixAction::ToggleShirtDiag; break;
			case KEY_F9: action = EAnimatrixAction::DumpShirtSnapshot; break;
			default: break;
			}

			if (action != EAnimatrixAction::None)
			{
				// The shortcuts act as the key goes down, and repeat while it is held, except those that toggle
				bool isToggle = action == EAnimatrixAction::PauseResume || action == EAnimatrixAction::TogglePanel || action == EAnimatrixAction::ReloadConfig || action == EAnimatrixAction::ToggleBones || action == EAnimatrixAction::CycleStageSkinLinks || action == EAnimatrixAction::ToggleShirtDiag || action == EAnimatrixAction::DumpShirtSnapshot;
				if (!key.IsUp() && !(isToggle && (key.Flags & 0x4000) != 0))
				{
					Execute(action);
				}
				return;
			}

			if (platform.graphics.GR.IsVisible())
			{
				auto routing = platform.graphics.GR_Custodian.RouteKeyboardEvent(key, platform.graphics.GR);
				UNUSED(routing);
			}
		}

		void RouteMouseEventToGR(const MouseEvent& me)
		{
			GRKeyContextFlags context;
			context.isAltHeld = me.contextFlags.isAltHeld;
			context.isCtrlHeld = me.contextFlags.isCtrlHeld;
			context.isShiftHeld = me.contextFlags.isShiftHeld;
			platform.graphics.GR_Custodian.RouteMouseEvent(me, context, platform.graphics.GR);
		}

		void OnMouseEvent(const MouseEvent& me) override
		{
			bool isOverPanel = gui->IsOverPanel(me.cursorPos);

			// The panel learns which tuning slider is hovered or dragged before GR moves the slider, so the bones it moves light as the drag starts
			gui->OnMouse(me);

			// On a design screen the clothing rows of the other garments are locked, and take no mouse input
			bool isClothingLocked = gui->BlocksClothingMouse(me);

			if (platform.graphics.GR.IsVisible() && !isClothingLocked)
			{
				RouteMouseEventToGR(me);
			}

			UpdateHighlight();

			bool endedPartingDrag = me.HasFlag(MouseEvent::LUp) && isDraggingPartingVertex;
			if (me.HasFlag(MouseEvent::LUp))
			{
				isLeftPainting = false;
				if (isDraggingPartingVertex)
				{
					isDraggingPartingVertex = false;
					hairStage->EndPartingVertexDrag();
				}
			}
			if (me.HasFlag(MouseEvent::MUp))
			{
				isMiddleErasing = false;
			}

			// A left press in the Shoe Design viewport ends on the release wherever it is, even over the panel or after the mode changed, so a later release cannot pick
			if (me.HasFlag(MouseEvent::LUp) && isShoePress)
			{
				isShoePress = false;
				shoePressTravel = max(shoePressTravel, max(abs(me.cursorPos.x - shoePressPos.x), abs(me.cursorPos.y - shoePressPos.y)));
				if (mode == EAnimatrixMode::HairEditor && hairStage)
				{
					HairPartingDebug& dbg = hairStage->PartingDebug();
					if (isOverPanel) SafeFormat(dbg.click, "ignored - released over a panel");
					else if (shoePressTravel > CLICK_SLOP_PIXELS) SafeFormat(dbg.click, "ignored - moved %d px (max %d)", (int)shoePressTravel, (int)CLICK_SLOP_PIXELS);
				}
				if (shoePressTravel <= CLICK_SLOP_PIXELS && !isOverPanel)
				{
					if (mode == EAnimatrixMode::ShoeDesign) shoeStage->ClickAt(me.cursorPos);
					else if (auto* gs = ActiveGarmentStage()) gs->ClickAt(me.cursorPos);
					else if (mode == EAnimatrixMode::KeyFramePose) poseStage->ClickAt(me.cursorPos);
					else if (mode == EAnimatrixMode::HairEditor) hairStage->ClickAt(me.cursorPos);
				}
			}

			if (mode == EAnimatrixMode::HairEditor && hairStage && endedPartingDrag)
			{
				SafeFormat(hairStage->PartingDebug().click, "vertex drag finished");
			}

			if (mode == EAnimatrixMode::Face && OnFaceMouse(me, isOverPanel))
			{
				return;
			}

			// Drag with the right button off the panel to turn her about the up axis and tilt the view, in any camera, on every stage. The left button never turns the view. The wheel zooms
			if (me.HasFlag(MouseEvent::RDown) && !isOverPanel)
			{
				isDragging = true;
			}

			bool isPaintableStage = (mode == EAnimatrixMode::ShoeDesign || mode == EAnimatrixMode::TightsDesign || mode == EAnimatrixMode::BodywearDesign);
			auto applyActivePaint = [&](Vec2i pos, bool restore)
			{
				if (mode == EAnimatrixMode::TightsDesign) ApplyTightsPaintAt(pos, restore);
				else if (mode == EAnimatrixMode::BodywearDesign) ApplyBodywearPaintAt(pos, restore);
				else ApplyShoePaintAt(pos, restore);
			};

			if (isPaintableStage && !isOverPanel)
			{
				if (me.HasFlag(MouseEvent::MDown))
				{
					isMiddleErasing = true;
					applyActivePaint(me.cursorPos, true);
				}
				else if (isMiddleErasing)
				{
					applyActivePaint(me.cursorPos, true);
				}
			}

			if (isPaintableStage && paintMode)
			{
				if (me.HasFlag(MouseEvent::LDown) && !isOverPanel)
				{
					isLeftPainting = true;
					applyActivePaint(me.cursorPos, false);
				}
				else if (isLeftPainting && !isOverPanel)
				{
					applyActivePaint(me.cursorPos, false);
				}
			}
			else if (mode == EAnimatrixMode::HairEditor && me.HasFlag(MouseEvent::LDown) && !isOverPanel && hairStage->BeginPartingVertexDrag(me.cursorPos))
			{
				isDraggingPartingVertex = true;
				SafeFormat(hairStage->PartingDebug().click, "dragging an existing parting vertex");
			}
			else if (isDraggingPartingVertex && mode == EAnimatrixMode::HairEditor)
			{
				hairStage->DragPartingVertex(me.cursorPos);
			}
			else if ((mode == EAnimatrixMode::ShoeDesign || IsGarmentMode(mode) || mode == EAnimatrixMode::KeyFramePose || mode == EAnimatrixMode::HairEditor) && me.HasFlag(MouseEvent::LDown) && !isOverPanel)
			{
				isShoePress = true;
				shoePressPos = me.cursorPos;
				shoePressTravel = 0;
				if (mode == EAnimatrixMode::HairEditor && hairStage) SafeFormat(hairStage->PartingDebug().click, "pressed - awaiting release");
			}
			else if (isShoePress)
			{
				shoePressTravel = max(shoePressTravel, max(abs(me.cursorPos.x - shoePressPos.x), abs(me.cursorPos.y - shoePressPos.y)));
			}

			if (mode == EAnimatrixMode::HairEditor && !isOverPanel && !isDragging && !isDraggingPartingVertex)
			{
				hairStage->HoverAt(me.cursorPos);
			}
			else if (mode == EAnimatrixMode::HairEditor && !isOverPanel && isDragging && hairStage)
			{
				SafeFormat(hairStage->PartingDebug().spot, "ignored - turning the view");
			}

			if (me.HasFlag(MouseEvent::RUp))
			{
				isDragging = false;
			}

			if (isDragging && (me.dx != 0 || me.dy != 0))
			{
				if (mode == EAnimatrixMode::Weapons) weaponStage->DragView(me.dx, me.dy);
				else if (mode == EAnimatrixMode::Cloth) clothStage->DragView(me.dx, me.dy);
				else if (mode == EAnimatrixMode::ShoeDesign) shoeStage->DragView(me.dx, me.dy);
				else if (auto* gs = ActiveGarmentStage()) gs->DragView(me.dx, me.dy);
				else if (mode == EAnimatrixMode::KeyFramePose) poseStage->DragView(me.dx, me.dy);
				else if (mode == EAnimatrixMode::HairEditor) hairStage->DragView(me.dx, me.dy);
				else if (mode == EAnimatrixMode::BraidEditor) braidStage->DragView(me.dx, me.dy);
				else if (mode == EAnimatrixMode::Analysis) analysisStage->DragView(me.dx, me.dy);
				else stage->DragView(me.dx, me.dy);
			}

			if (me.HasFlag(MouseEvent::MouseWheel) && !isOverPanel)
			{
				int32 delta = (int16)me.uButtons.data.buttonData;
				int32 clicks = delta > 0 ? 1 : (delta < 0 ? -1 : 0);
				if (mode == EAnimatrixMode::Weapons) weaponStage->ZoomBy(clicks);
				else if (mode == EAnimatrixMode::Cloth) clothStage->ZoomBy(clicks);
				else if (mode == EAnimatrixMode::ShoeDesign) shoeStage->ZoomBy(clicks);
				else if (auto* gs = ActiveGarmentStage()) gs->ZoomBy(clicks);
				else if (mode == EAnimatrixMode::KeyFramePose) poseStage->ZoomBy(clicks);
				else if (mode == EAnimatrixMode::HairEditor)
				{
					if (hairStage->HasSelectedCard()) hairStage->RotateSelectedCardBy(clicks);
					else hairStage->ZoomBy(clicks);
				}
				else if (mode == EAnimatrixMode::BraidEditor) braidStage->ZoomBy(clicks);
				else if (mode == EAnimatrixMode::Analysis) analysisStage->ZoomBy(clicks);
				else stage->ZoomBy(clicks);
			}
		}

		// ---- IAnimatrixTestHost: what the self-tests may do and see ----

		void PressKey(uint16 vkey, bool isUp) override
		{
			KeyboardEventEx key = {};
			key.VKey = vkey;
			key.Flags = isUp ? 0x0001 : 0;
			OnKeyboardEvent(key);
		}

		void SendMouse(const MouseEvent& me) override
		{
			OnMouseEvent(me);
		}

		void AdvanceFrames(int32 frames) override
		{
			for (int32 i = 0; i < frames; i++)
			{
				ApplyHeldKeys(1.0f / 60.0f);
				UpdateScene(Seconds{ 1.0f / 60.0f });
				hasFaceSkin = false;
				faceStudio->Flush();
				RefreshGui();

				// Drawn as a frame is, so that GR lays out the panel, such as the page of a tab just selected, before the tests look for its sliders
				platform.graphics.renderer.RenderToBackBufferAndPresent(*this);
			}
		}

		void PumpFileChanges() override
		{
			platform.os.installation.OS().EnumerateModifiedFiles(*this);
		}

		void SetDollOverride(cstr pingPathOrName) override
		{
			char ping[U8FilePath::CAPACITY];
			ToDollPing(pingPathOrName, ping, sizeof ping);
			dollOverride = ping;
		}

		bool LoadPreset(cstr pingPath) override
		{
			hasFaceSkin = false;
			return SwitchPreset(pingPath);
		}

		void ShowConfig(const AnimatrixConfig& shown) override
		{
			config = shown;
			ApplyClothingGloss();
			hasFaceSkin = false;
			presetWalk = config.walk;
			UseAssets(config);
			BuildStage();
		}

		bool TrySaveShown(HString& savedPingPath) override
		{
			return SavePreset(savedPingPath);
		}

		const AnimatrixConfig& Config() const override
		{
			return config;
		}

		cstr PresetPingPath() const override
		{
			return presetPing.c_str();
		}

		int32 PresetCount() const override
		{
			return presetCount;
		}

		int32 HotReloadCount() const override
		{
			return hotReloads;
		}

		cstr Status() const override
		{
			return status.c_str();
		}

		cstr DollError() const override
		{
			return stage->DollError();
		}

		void GetTelemetry(StageTelemetry& telemetry) const override
		{
			stage->GetTelemetry(telemetry);
		}

		bool TryGetLiveWalkSettings(WalkSettings& walk) const override
		{
			return stage->TryGetLiveWalkSettings(walk);
		}

		void GetCameraPose(Vec3& eye, Vec3& target) const override
		{
			stage->GetCameraPose(eye, target);
		}

		bool TryGetKeyLight(Vec3& position) const override
		{
			Lights lights = platform.graphics.scene.GetLights();
			if (lights.lightArray == nullptr || lights.count == 0)
			{
				return false;
			}

			position = lights.lightArray[0].position;
			return true;
		}

		void GetWorldToCamera(Matrix4x4& worldToCamera) const override
		{
			Matrix4x4 worldToScreen, proj;
			Vec4 eye, viewDir;
			platform.graphics.scene.GetCamera(worldToScreen, worldToCamera, proj, eye, viewDir);
		}

		void GetWorldToScreen(Matrix4x4& worldToScreen) const override
		{
			Matrix4x4 worldToCamera, proj;
			Vec4 eye, viewDir;
			platform.graphics.scene.GetCamera(worldToScreen, worldToCamera, proj, eye, viewDir);
		}

		bool TryGetFaceViewModelMatrix(Matrix4x4& model) const override
		{
			return stage->TryGetFaceViewModelMatrix(model);
		}

		bool TryGetDrawnFaceFrame(Matrix4x4& worldToScreen, Matrix4x4& model) const override
		{
			if (!hasDrawnFaceFrame || !hasDrawnFaceModel) return false;
			worldToScreen = drawnWorldToScreen;
			model = drawnFaceModel;
			return true;
		}

		bool TryGetFaceNodeHandle(int32 node, Vec2& centre, float& radius) const override
		{
			return mode == EAnimatrixMode::Face && node >= 0 && TryGetNodeCircle(Face::FaceNodeIndex(node), centre, radius);
		}

		bool TryGetButtonCentre(EAnimatrixAction action, Vec2i& centre) const override
		{
			return gui->TryGetButtonCentre(action, centre);
		}

		bool IsOverPanel(Vec2i screenPoint) const override
		{
			return gui->IsOverPanel(screenPoint);
		}

		bool IsPanelCollapsed() const override
		{
			return gui->IsPanelCollapsed();
		}

		bool TryGetSliderPoint(EAnimatrixSetting setting, float fraction, Vec2i& point) const override
		{
			return gui->TryGetSliderPoint(setting, fraction, point);
		}

		bool TryGetTuningSliderPoint(EWalkTuning tuning, float fraction, Vec2i& point) const override
		{
			return gui->TryGetTuningSliderPoint(tuning, fraction, point);
		}

		void GetPanelLayout(Vec2i& screenSpan, GuiRect& panelRect) const override
		{
			gui->GetLayout(screenSpan, panelRect);
		}

		bool TryGetSpeedSliderText(char* text, size_t capacity) const override
		{
			return gui->TryGetSpeedSliderText(text, capacity);
		}

		bool TryGetHintBox(HintBoxInfo& info) const override
		{
			return gui->TryGetHintBox(info);
		}

		EPanelTab SelectedTab() const override
		{
			return gui->SelectedTab();
		}

		EBoneMeshPart BoneMeshTrianglePart(int32 index) const override
		{
			return stage->BoneMeshTrianglePart(index);
		}

		int32 BoneMeshTriangleCount() const override
		{
			return stage->BoneMeshTriangleCount();
		}

		bool TryGetBoneMeshTriangle(int32 index, Vec3& a, Vec3& b, Vec3& c) const override
		{
			return stage->TryGetBoneMeshTriangle(index, a, b, c);
		}

		EAnimatrixMode Mode() const override
		{
			return mode;
		}

		bool IsFileMenuOpen() const override
		{
			return gui->IsFileMenuOpen();
		}

		cstr ToolIconPath(EAnimatrixAction action) const override
		{
			return gui->ToolIconPath(action);
		}

		void GetWeaponTelemetry(WeaponTelemetry& telemetry) const override
		{
			weaponStage->GetTelemetry(telemetry);
		}

		void GetClothTelemetry(ClothTelemetry& telemetry) const override
		{
			clothStage->GetTelemetry(telemetry);
		}

		void GetShoeDesignTelemetry(ShoeDesignTelemetry& telemetry) const override
		{
			shoeStage->GetTelemetry(telemetry);
		}

		void GetGarmentDesignTelemetry(Apparel::EGarmentStudioKind kind, GarmentDesignTelemetry& telemetry) const override
		{
			int32 k = (int32)kind;
			if (k >= 0 && k < (int32)Apparel::EGarmentStudioKind::Count)
			{
				garmentStages[k]->GetTelemetry(telemetry);
			}
		}

		bool WasExitRequested() const override
		{
			return isExitRequested;
		}

		IFaceStudio& FaceStudio() override
		{
			return *faceStudio;
		}

		void RunSelfTests()
		{
			int32 failures = RunAnimatrixSelfTests(platform, *this, options);
			if (*SelfTestLogPath())
			{
				platform.graphics.gui.LogMessage("Animatrix self-test: %d checks failed. See %s", failures, SelfTestLogPath());
			}

			// Back as the preset left it
			SetMode(EAnimatrixMode::Locomotion);
			BuildStage();
		}
	};
}

namespace Rococo::Animatrix
{
	IApp* CreateAnimatrixApp(Platform& platform, const AnimatrixOptions& options)
	{
		return new AnimatrixApp(platform, options);
	}
}
