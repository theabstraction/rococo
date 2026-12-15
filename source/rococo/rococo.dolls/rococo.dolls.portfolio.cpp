#include <rococo.dolls.h>
#include <rococo.hashtable.h>
#include <rococo.strings.h>
#include <vector>
#include <algorithm>
#include <string.h>

using namespace Rococo::Strings;

// Animation portfolios: named collections of animations for one rig. See the notes in rococo.dolls.h
// The loaders in rococo.dolls.cpp and rococo.dolls.animation.cpp are the model for this file: immutable-ish objects behind interfaces, and a supervisor that owns them and finds them by name.

namespace Rococo::Dolls
{
	namespace Impl::Portfolio
	{
		static bool IsBlank(cstr s)
		{
			return s == nullptr || *s == 0;
		}

		static bool NameLess(const HString& a, const HString& b)
		{
			return strcmp(a.c_str(), b.c_str()) < 0;
		}

		// The names of the bones, sorted. Throws if the names are not valid for a rig
		static std::vector<HString> GetSortedLowerNames(ArrayInternal<Geometry::Bone> bones, cstr caller)
		{
			std::vector<HString> names;
			names.reserve(bones.nElements);

			for (size_t i = 0; i < bones.nElements; i++)
			{
				cstr name = bones.data[i].boneName;
				if (IsBlank(name))
				{
					Throw(0, "%s: bone %llu has no name", caller, (unsigned long long)i);
				}

				names.push_back(HString(name));
			}

			std::sort(names.begin(), names.end(), NameLess);

			for (size_t i = 1; i < names.size(); i++)
			{
				if (Eq(names[i - 1].c_str(), names[i].c_str()))
				{
					Throw(0, "%s: two bones are named '%s'", caller, names[i].c_str());
				}
			}

			return names;
		}

		// 64 bit FNV-1a over each name and a terminating zero, so that ("ab","c") and ("a","bc") differ
		static uint64 HashNames(const std::vector<HString>& sortedNames)
		{
			uint64 h = 14695981039346656037ULL;

			for (const HString& name : sortedNames)
			{
				for (cstr p = name.c_str(); *p != 0; p++)
				{
					h ^= (uint8)*p;
					h *= 1099511628211ULL;
				}

				h ^= 0;
				h *= 1099511628211ULL;
			}

			return h;
		}

		struct AnimationPortfolio : IAnimationPortfolio
		{
			HString name;
			RigSignature rig;
			stringmap<int32> rigNames; // The names of the rig. The value is not used

			struct Entry
			{
				HString shortName;
				const IDollAnimation* animation;
			};

			std::vector<Entry> entries;
			stringmap<int32> shortNameToIndex;

			AnimationPortfolio(cstr _name, ArrayInternal<Geometry::Bone> rigBones) : name(_name)
			{
				std::vector<HString> names = GetSortedLowerNames(rigBones, "CreateAnimationPortfolio");
				if (names.empty())
				{
					Throw(0, "CreateAnimationPortfolio: portfolio '%s' needs a rig of at least one bone", _name);
				}

				rig = RigSignature{ HashNames(names), (int32)names.size() };

				for (const HString& n : names)
				{
					rigNames.insert(n.c_str(), 1);
				}
			}

			cstr Name() const override
			{
				return name.c_str();
			}

			RigSignature Rig() const override
			{
				return rig;
			}

			bool RigHasBone(cstr boneName) const
			{
				return rigNames.find(boneName) != rigNames.end();
			}

			// Throws if the animation was not made for the rig
			void ValidateAnimation(cstr shortName, const IDollAnimation& animation) const
			{
				int32 matched = 0;

				for (int32 i = 0; i < animation.ChannelCount(); i++)
				{
					const IDollBoneChannel& channel = animation.GetChannel(i);

					// A channel with no keys is not animated, and uses the bind pose, so it does not constrain the rig
					if (channel.GetFrameArray().nElements == 0)
					{
						continue;
					}

					if (RigHasBone(channel.BoneName()))
					{
						matched++;
					}
					else
					{
						Throw(0, "Portfolio '%s': cannot add '%s'. Animation '%s' animates bone '%s', which is not in the portfolio's rig of %d bones", name.c_str(), shortName, animation.Name(), channel.BoneName(), rig.boneCount);
					}
				}

				if (matched == 0)
				{
					Throw(0, "Portfolio '%s': cannot add '%s'. Animation '%s' has no animated bone channels", name.c_str(), shortName, animation.Name());
				}
			}

			void Add(cstr shortName, const IDollAnimation& animation) override
			{
				if (IsBlank(shortName))
				{
					Throw(0, "Portfolio '%s': blank animation name", name.c_str());
				}

				if (shortNameToIndex.find(shortName) != shortNameToIndex.end())
				{
					Throw(0, "Portfolio '%s': there is already an animation named '%s'", name.c_str(), shortName);
				}

				ValidateAnimation(shortName, animation);

				// Both containers are updated together, so a failure part way leaves the portfolio as it was
				int32 index = (int32)entries.size();
				entries.push_back(Entry{ HString(shortName), &animation });

				try
				{
					shortNameToIndex.insert(shortName, index);
				}
				catch (...)
				{
					entries.pop_back();
					throw;
				}
			}

			int32 Count() const override
			{
				return (int32)entries.size();
			}

			const Entry& GetEntry(int32 index) const
			{
				if (index < 0 || index >= (int32)entries.size())
				{
					Throw(0, "Portfolio '%s': animation index %d is out of range. There are %d animations", name.c_str(), index, (int32)entries.size());
				}

				return entries[index];
			}

			cstr ShortName(int32 index) const override
			{
				return GetEntry(index).shortName.c_str();
			}

			const IDollAnimation& Animation(int32 index) const override
			{
				return *GetEntry(index).animation;
			}

			const IDollAnimation* Find(cstr shortName) const override
			{
				if (IsBlank(shortName))
				{
					Throw(0, "Portfolio '%s': blank animation name", name.c_str());
				}

				auto i = shortNameToIndex.find(shortName);
				return i == shortNameToIndex.end() ? nullptr : entries[i->second].animation;
			}

			const IDollAnimation& Get(cstr shortName) const override
			{
				const IDollAnimation* animation = Find(shortName);
				if (animation == nullptr)
				{
					HString available;
					for (const Entry& e : entries)
					{
						std::vector<char> text;
						for (cstr p = available.c_str(); *p != 0; p++) text.push_back(*p);
						if (!text.empty()) { text.push_back(','); text.push_back(' '); }
						for (cstr p = e.shortName.c_str(); *p != 0; p++) text.push_back(*p);
						text.push_back(0);
						available = text.data();
					}

					Throw(0, "Portfolio '%s' has no animation named '%s'. It has: %s", name.c_str(), shortName, entries.empty() ? "(nothing)" : available.c_str());
				}

				return *animation;
			}

			RigCompatibility Compare(ArrayInternal<Geometry::Bone> bones) const override
			{
				std::vector<HString> names = GetSortedLowerNames(bones, "IAnimationPortfolio.Compare");

				int32 shared = 0;
				for (const HString& n : names)
				{
					if (RigHasBone(n.c_str()))
					{
						shared++;
					}
				}

				RigCompatibility c;
				c.portfolioBones = rig.boneCount;
				c.targetBones = (int32)names.size();
				c.sharedBones = shared;
				c.isExact = shared == rig.boneCount && shared == c.targetBones;
				return c;
			}

			void ThrowIfIncompatible(ArrayInternal<Geometry::Bone> bones, RigMatch match) const override
			{
				RigCompatibility c = Compare(bones);

				switch (match)
				{
				case RigMatch::Exact:
					if (!c.isExact)
					{
						Throw(0, "Portfolio '%s' is for a rig of %d bones, and the skeleton has %d bones of which %d are in the rig. An exact match is required", name.c_str(), c.portfolioBones, c.targetBones, c.sharedBones);
					}
					break;
				case RigMatch::Partial:
					if (c.sharedBones == 0)
					{
						Throw(0, "Portfolio '%s' is for a rig of %d bones, and none of the %d bones of the skeleton are in the rig", name.c_str(), c.portfolioBones, c.targetBones);
					}
					break;
				default:
					Throw(0, "Portfolio '%s': unknown RigMatch %d", name.c_str(), (int32)match);
				}
			}

			void Free()
			{
				delete this;
			}
		};

		struct AnimationPortfolioLibrary : IAnimationPortfolioLibrarySupervisor
		{
			std::vector<AutoFree<AnimationPortfolio>> portfolios;
			stringmap<int32> nameToIndex;

			virtual ~AnimationPortfolioLibrary()
			{
			}

			void Free() override
			{
				delete this;
			}

			IAnimationPortfolio& Create(cstr name, ArrayInternal<Geometry::Bone> rigBones) override
			{
				if (IsBlank(name))
				{
					Throw(0, "%s: blank portfolio name", __FUNCTION__);
				}

				if (nameToIndex.find(name) != nameToIndex.end())
				{
					Throw(0, "%s: there is already a portfolio named '%s'", __FUNCTION__, name);
				}

				// The portfolio is owned by the temporary until the vector has room for it, so it is not leaked if the vector throws
				portfolios.push_back(AutoFree<AnimationPortfolio>(new AnimationPortfolio(name, rigBones)));

				try
				{
					nameToIndex.insert(name, (int32)portfolios.size() - 1);
				}
				catch (...)
				{
					portfolios.pop_back();
					throw;
				}

				return *portfolios.back();
			}

			IAnimationPortfolio* Find(cstr name) override
			{
				if (IsBlank(name))
				{
					Throw(0, "%s: blank portfolio name", __FUNCTION__);
				}

				auto i = nameToIndex.find(name);
				return i == nameToIndex.end() ? nullptr : portfolios[i->second].operator->();
			}

			int32 Count() const override
			{
				return (int32)portfolios.size();
			}

			IAnimationPortfolio& Get(int32 index) override
			{
				if (index < 0 || index >= (int32)portfolios.size())
				{
					Throw(0, "%s: index %d is out of range. There are %d portfolios", __FUNCTION__, index, (int32)portfolios.size());
				}

				return *portfolios[index];
			}
		};
	}

	bool operator == (const RigSignature& a, const RigSignature& b)
	{
		return a.hash == b.hash && a.boneCount == b.boneCount;
	}

	RigSignature ComputeRigSignature(ArrayInternal<Geometry::Bone> bones)
	{
		std::vector<HString> names = Impl::Portfolio::GetSortedLowerNames(bones, __FUNCTION__);
		return RigSignature{ Impl::Portfolio::HashNames(names), (int32)names.size() };
	}

	IAnimationPortfolioLibrarySupervisor* CreateAnimationPortfolioLibrary()
	{
		return new Impl::Portfolio::AnimationPortfolioLibrary();
	}
}
