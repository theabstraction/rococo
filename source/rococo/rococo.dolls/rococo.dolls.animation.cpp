#include <rococo.dolls.h>
#include "rococo.dolls.cache.h"
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <rococo.allocators.h>
#include <rococo.hashtable.h>
#include <rococo.strings.h>
#include <rococo.functional.h>
#include <rococo.maths.h>
#include <rococo.binaries.h>
#include <vector>
#include <math.h>
#include <stdlib.h>

using namespace Rococo::Sex;
using namespace Rococo::Strings;
using namespace Rococo::Dolls::Animation;
using namespace Rococo::IO;

// The animation importer. It follows the doll loader in rococo.dolls.cpp: the s-expression file is parsed and validated
// into immutable objects behind interfaces, and the loader caches them by source name and by id.
//
// (Sexy.DollAnimation (Version 1.0.0.0) (Units metres) (Name <sequence-name>) (Duration <seconds>) [(FPS <frames-per-second>)] [(Frames <frame-count>)]
//    (Bones <bone-count>
//       (Bone <bone-name>
//          (Frame 0 (Pos x y z)(Rot x y z w)(Scale x y z))
//          (Frame 1 ... )
//       )
//       ...
//    )
// )
//
// The (FPS) and (Frames) tokens are optional. When they are absent they are derived from the channel data and the duration. When present they must agree with it.

namespace Rococo::Dolls
{
	namespace Impl::Anim
	{
		enum { MAX_BONES = 1024, MAX_FRAMES = 65'536, MAX_NAME_LENGTH = 255};

		// These are deliberately local to this file, the equivalents in rococo.dolls.cpp are not shared through a header.
		// Anything that is not a clean integer is an error
		static int AssertGetInteger(cr_sex s, cstr err)
		{
			if (!IsAtomic(s))
			{
				Throw(s, "Expecting atomic integer. %s", err);
			}

			cstr svalue = s.c_str();
			char* end = nullptr;
			long long value = strtoll(svalue, &end, 10);
			if (end == svalue || *end != 0 || value < -0x7FFFFFFFLL || value > 0x7FFFFFFFLL)
			{
				Throw(s, "Expecting atomic integer. %s", err);
			}

			return (int) value;
		}

		// TODO stick these asserts in the s-parser library
		static void AssertAtomicLiteral(cr_sex s, cstr expected, cstr errMsg)
		{
			if (!IsAtomic(s) || !Eq(expected, s.c_str()))
			{
				Throw(s, "%s", errMsg);
			}
		}

		// Anything that is not a clean, finite number is an error. atof would convert junk to zero
		static float AssertGetFloat(cr_sex s, cstr prefix)
		{
			if (!IsAtomic(s))
			{
				Throw(s, "Expecting floating point number for %s", prefix);
			}

			cstr svalue = s.c_str();
			char* end = nullptr;
			double d = strtod(svalue, &end);
			if (end == svalue || *end != 0)
			{
				Throw(s, "Expecting floating point number for %s. Found '%s'", prefix, svalue);
			}

			if (isnan(d))
			{
				Throw(s, "NAN read for %s", prefix);
			}

			float value = (float)d;
			if (!isfinite(value))
			{
				Throw(s, "infinity or overflow read for %s", prefix);
			}

			return value;
		}

		static void LoadVector(float* vectorComponents, int numberOfComponents, cstr prefix, cr_sex s)
		{
			if (numberOfComponents + 1 != s.NumberOfElements())
			{
				Throw(s, "Expecting %d elements in a %s", numberOfComponents, prefix);
			}

			if (!IsAtomic(s[0]) || !Eq(prefix, s[0].c_str()))
			{
				Throw(s[0], "Expecting %s", prefix);
			}

			for (int i = 0; i < numberOfComponents; i++)
			{
				vectorComponents[i] = AssertGetFloat(s[i + 1], prefix);
			}
		}

		// Reads (<prefix> <value>) where value is a positive, finite float
		static float LoadPositiveFloat(cr_sex s, cstr prefix)
		{
			if (s.NumberOfElements() != 2)
			{
				Throw(s, "Expecting 2 elements (%s <value>)", prefix);
			}

			AssertAtomicLiteral(s[0], prefix, "Unexpected header token");

			float value = AssertGetFloat(s[1], prefix);
			if (value <= 0)
			{
				Throw(s[1], "Expecting (%s <value>) with value > 0", prefix);
			}
			return value;
		}

		struct DollBoneChannel : IDollBoneChannel
		{
			HString boneName;
			std::vector<Frame> frames;

			cstr BoneName() const override
			{
				return boneName;
			}

			ArrayInternal<Frame> GetFrameArray() const override
			{
				return { frames.data(), frames.size() };
			}

			void LoadFrames(cr_sex s)
			{
				// (Bone <bone-name> (Frame 0 ...)(Frame 1 ...) ...). The bone has no frames if it is not animated.
				if (s.NumberOfElements() < 2)
				{
					Throw(s, "Expecting at least 2 elements: (Bone <bone-name> (Frame ...) ...)");
				}

				AssertAtomicLiteral(s[0], "Bone", "Expecting 'Bone'");

				int32 nFrames = s.NumberOfElements() - 2;
				if (nFrames > MAX_FRAMES)
				{
					Throw(s, "Bone %s: %d frames > %d", boneName.c_str(), nFrames, (int32)MAX_FRAMES);
				}

				frames.resize(nFrames);

				for (int32 i = 0; i < nFrames; i++)
				{
					LoadFrame(s[i + 2], frames[i], i);
				}
			}

			void LoadFrame(cr_sex s, Frame& frame, int32 index)
			{
				// (Frame <index> (Pos x y z)(Rot x y z w)(Scale x y z))
				if (s.NumberOfElements() != 5)
				{
					Throw(s, "Expecting 5 elements: (Frame <index> (Pos x y z)(Rot x y z w)(Scale x y z))");
				}

				AssertAtomicLiteral(s[0], "Frame", "Expecting 'Frame'");

				int32 frameIndex = AssertGetInteger(s[1], "frame-index");
				if (frameIndex != index)
				{
					Throw(s[1], "Expecting frame-index to be the index of the frame in the bone's frame list (%d)", index);
				}

				LoadVector(&frame.position.x, 3, "Pos", s[2]);
				LoadVector(&frame.rotation.v.x, 4, "Rot", s[3]);
				LoadVector(&frame.scale.x, 3, "Scale", s[4]);

				// Exports are meant to have unit quaternions. A little drift is repaired, but anything gross is a bad export
				const Quat& q = frame.rotation;
				float lengthSq = q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
				if (lengthSq < 0.99f || lengthSq > 1.01f)
				{
					Throw(s[3], "Rot is not a unit quaternion. Length squared = %f", lengthSq);
				}

				Quat unit;
				if (!TryNormalize(frame.rotation, unit))
				{
					Throw(s[3], "Rot could not be normalized");
				}

				frame.rotation = unit;
			}
		};

		struct DollAnimation : IDollAnimationSupervisor
		{
			IdDollAnimation id;
			HString name;
			HString sequenceName;
			float duration = 0;
			float framesPerSecond = 0;
			int32 frameCount = 1;

			std::vector<DollBoneChannel> channels;
			stringmap<int32> boneNameToChannel;

			// The animation that the binary cache fills in
			explicit DollAnimation(IdDollAnimation _id) : id(_id)
			{
			}

			DollAnimation(IdDollAnimation _id, cr_sex sRoot) : id(_id)
			{
				if (sRoot.NumberOfElements() != 1)
				{
					Throw(sRoot, "Expecting a DollAnimation to have one and only one child in its root expression");
				}

				cr_sex s = sRoot[0];

				AssertCompound(s);

				// (Sexy.DollAnimation (Version ...)(Units ...)(Name ...)(Duration ...) [(FPS ...)] [(Frames ...)] (Bones ...))
				if (s.NumberOfElements() < 6 || s.NumberOfElements() > 8)
				{
					Throw(s, "Expecting 6 to 8 elements (Sexy.DollAnimation (Version ...)(Units ...)(Name ...)(Duration ...) [(FPS ...)] [(Frames ...)] (Bones ...))");
				}

				AssertAtomicLiteral(s[0], "Sexy.DollAnimation", "Expecting 'Sexy.DollAnimation'");

				cr_sex sVersion = s[1];
				cr_sex sUnits = s[2];
				cr_sex sName = s[3];
				cr_sex sDuration = s[4];

				if (sVersion.NumberOfElements() != 2)
				{
					Throw(sVersion, "Expecting 2 elements (Version 1.0.0.0)");
				}
				AssertAtomicLiteral(sVersion[0], "Version", "Expecting 'Version'");
				AssertAtomicLiteral(sVersion[1], "1.0.0.0", "Expecting '1.0.0.0'");

				if (sUnits.NumberOfElements() != 2)
				{
					Throw(sUnits, "Expecting 2 elements (Units metres)");
				}
				AssertAtomicLiteral(sUnits[0], "Units", "Expecting 'Units'");
				AssertAtomicLiteral(sUnits[1], "metres", "Expecting 'metres'");

				if (sName.NumberOfElements() != 2)
				{
					Throw(sName, "Expecting 2 elements (Name <sequence-name>)");
				}
				AssertAtomicLiteral(sName[0], "Name", "Expecting 'Name'");
				if (!IsAtomic(sName[1]) || *sName[1].c_str() == 0)
				{
					Throw(sName[1], "Expecting a non-blank atomic sequence name");
				}
				sequenceName = sName[1].c_str();

				duration = LoadPositiveFloat(sDuration, "Duration");

				// Optional (FPS) and (Frames) in any order, then (Bones)
				bool hasFPS = false;
				bool hasFrames = false;
				float declaredFPS = 0;
				int32 declaredFrames = 0;

				int32 lastIndex = s.NumberOfElements() - 1;
				for (int32 i = 5; i < lastIndex; i++)
				{
					cr_sex sOption = s[i];
					if (sOption.NumberOfElements() != 2 || !IsAtomic(sOption[0]))
					{
						Throw(sOption, "Expecting (FPS <frames-per-second>) or (Frames <frame-count>)");
					}

					if (Eq(sOption[0].c_str(), "FPS"))
					{
						if (hasFPS)
						{
							Throw(sOption, "Duplicate FPS");
						}
						declaredFPS = LoadPositiveFloat(sOption, "FPS");
						hasFPS = true;
					}
					else if (Eq(sOption[0].c_str(), "Frames"))
					{
						if (hasFrames)
						{
							Throw(sOption, "Duplicate Frames");
						}
						declaredFrames = AssertGetInteger(sOption[1], "frame-count");
						if (declaredFrames < 1 || declaredFrames > MAX_FRAMES)
						{
							Throw(sOption[1], "Expecting (Frames <frame-count>) with 1 <= frame-count <= %d", (int32)MAX_FRAMES);
						}
						hasFrames = true;
					}
					else
					{
						Throw(sOption[0], "Expecting 'FPS' or 'Frames'");
					}
				}

				LoadBones(s[lastIndex]);

				// Frame counts. Every channel has no frames, one constant frame, or a frame for each frame of the animation
				int32 maxChannelFrames = 1;
				for (const auto& channel : channels)
				{
					if ((int32)channel.frames.size() > maxChannelFrames)
					{
						maxChannelFrames = (int32)channel.frames.size();
					}
				}

				frameCount = hasFrames ? declaredFrames : maxChannelFrames;

				for (const auto& channel : channels)
				{
					int32 n = (int32)channel.frames.size();
					if (n != 0 && n != 1 && n != frameCount)
					{
						if (hasFrames)
						{
							Throw(s, "Bone %s has %d frames. Expecting 0, 1 or %d, the (Frames %d) of the animation", channel.boneName.c_str(), n, frameCount, frameCount);
						}
						else
						{
							Throw(s, "Bone %s has %d frames. Expecting 0, 1 or %d, the frame count of the longest channel", channel.boneName.c_str(), n, frameCount);
						}
					}
				}

				// Timing. A key at frame i is at time i / fps, so the last key of the animation is at the duration
				if (frameCount > 1)
				{
					if (!hasFPS)
					{
						framesPerSecond = (float)((double)(frameCount - 1) / (double)duration);
					}
					else
					{
						framesPerSecond = declaredFPS;
						double expectedDuration = (double)(frameCount - 1) / (double)declaredFPS;
						if (fabs(expectedDuration - (double)duration) > 0.5 / (double)declaredFPS)
						{
							Throw(s, "Duration %f seconds does not match %d frames at %f FPS, which is %f seconds", duration, frameCount, declaredFPS, expectedDuration);
						}
					}
				}
				else
				{
					// A single frame has no rate to derive. Whatever is declared is kept.
					framesPerSecond = hasFPS ? declaredFPS : 0.0f;
				}
			}

			void LoadBones(cr_sex s)
			{
				if (s.NumberOfElements() < 2)
				{
					Throw(s, "Expecting at least two elements in a bones array definition (Bones <bone-count> (Bone ...) ...)");
				}

				AssertAtomicLiteral(s[0], "Bones", "Expecting 'Bones'");

				int boneCount = AssertGetInteger(s[1], "bone-count");

				if (boneCount < 1 || boneCount > MAX_BONES)
				{
					Throw(s[1], "Expecting (Bones <bone-count> ...), 1 <= bone-count <= %d, but bone-count=%d", (int32)MAX_BONES, boneCount);
				}

				// We have (Bones <bone-count> (Bone ...)(Bone ...) etc)
				if (s.NumberOfElements() != boneCount + 2)
				{
					Throw(s, "Expecting %d elements in Bones. Found %d", boneCount + 2, s.NumberOfElements());
				}

				channels.resize(boneCount);

				for (int32 i = 0; i < boneCount; i++)
				{
					cr_sex sBone = s[i + 2];

					AssertCompound(sBone);

					if (sBone.NumberOfElements() < 2 || !IsAtomic(sBone[1]) || *sBone[1].c_str() == 0)
					{
						Throw(sBone, "Expecting (Bone <bone-name> (Frame ...) ...), with a non-blank atomic bone-name");
					}

					cstr boneName = sBone[1].c_str();
					auto j = boneNameToChannel.insert(boneName, i);
					if (!j.second)
					{
						Throw(sBone[1], "Duplicate bone name. Previous index = %d", j.first->second);
					}

					channels[i].boneName = boneName;
					channels[i].LoadFrames(sBone);
				}
			}

			// ---- Binary cache. The payload is: name (the sequence name), f32 duration, f32 framesPerSecond, u32 frameCount, u32 channelCount, then for each channel:
			//   name (the bone name), u32 frameCount (0, 1 or the frameCount of the animation), then for each frame 10 floats: position xyz, rotation xyzw, scale xyz
			// The loader enforces, with the same limits as the s-expression loader: 1 to MAX_BONES channels with unique names, 1 to MAX_FRAMES frames, channels with 0, 1 or all of the frames,
			// a duration > 0, a frame rate >= 0 that is > 0 if there are two or more frames, and finite floats.

			enum { MIN_CHANNEL_BYTES = 2 + 1 + 4, FRAME_BYTES = 40 };

			void ReadBinary(IBinaryCacheReader& r)
			{
				sequenceName = r.Name();

				duration = r.F32();
				if (duration <= 0)
				{
					Throw(0, "Binary cache: duration %f", duration);
				}

				framesPerSecond = r.F32();
				if (framesPerSecond < 0)
				{
					Throw(0, "Binary cache: frames per second %f", framesPerSecond);
				}

				uint32 nFrames = r.U32();
				if (nFrames < 1 || nFrames > (uint32)MAX_FRAMES)
				{
					Throw(0, "Binary cache: frame count %u not in 1 to %d", nFrames, (int32)MAX_FRAMES);
				}

				if (nFrames > 1 && framesPerSecond <= 0)
				{
					Throw(0, "Binary cache: frame rate is zero for %u frames", nFrames);
				}

				frameCount = (int32)nFrames;

				uint32 nChannels = r.Count(MIN_CHANNEL_BYTES, "channel count");
				if (nChannels < 1 || nChannels > (uint32)MAX_BONES)
				{
					Throw(0, "Binary cache: channel count %u not in 1 to %d", nChannels, (int32)MAX_BONES);
				}

				channels.resize(nChannels);

				for (uint32 i = 0; i < nChannels; i++)
				{
					DollBoneChannel& channel = channels[i];

					cstr boneName = r.Name();
					auto j = boneNameToChannel.insert(boneName, (int32)i);
					if (!j.second)
					{
						Throw(0, "Binary cache: duplicate bone name %s", boneName);
					}

					channel.boneName = boneName;

					uint32 nKeys = r.Count(FRAME_BYTES, "key count");
					if (nKeys != 0 && nKeys != 1 && nKeys != nFrames)
					{
						Throw(0, "Binary cache: channel %u has %u keys. Expecting 0, 1 or %u", i, nKeys, nFrames);
					}

					channel.frames.resize(nKeys);
					for (uint32 k = 0; k < nKeys; k++)
					{
						Frame& frame = channel.frames[k];
						float f[10]; // one bulk read for the key, to avoid a virtual call per attribute
						r.Floats(f, 10);
						frame.position = { f[0], f[1], f[2] };
						frame.rotation.v = { f[3], f[4], f[5] };
						frame.rotation.s = f[6];
						frame.scale = { f[7], f[8], f[9] };
					}
				}
			}

			void WriteBinary(IBinaryCacheWriter& w) const
			{
				w.Name(sequenceName, MAX_NAME_LENGTH);
				w.F32(duration);
				w.F32(framesPerSecond);
				w.U32((uint32)frameCount);
				w.Count(channels.size());

				for (const DollBoneChannel& channel : channels)
				{
					w.Name(channel.boneName, MAX_NAME_LENGTH);
					w.Count(channel.frames.size());
					for (const Frame& frame : channel.frames)
					{
						w.Floats(&frame.position.x, 3);
						w.Floats(&frame.rotation.v.x, 4);
						w.Floats(&frame.scale.x, 3);
					}
				}
			}

			IdDollAnimation Id() const override
			{
				return id;
			}

			cstr Name() const override
			{
				return name;
			}

			cstr SequenceName() const override
			{
				return sequenceName;
			}

			float Duration() const override
			{
				return duration;
			}

			float FramesPerSecond() const override
			{
				return framesPerSecond;
			}

			int32 FrameCount() const override
			{
				return frameCount;
			}

			int32 ChannelCount() const override
			{
				return (int32)channels.size();
			}

			const IDollBoneChannel& GetChannel(int32 index) const override
			{
				size_t i = (size_t)index;
				if (i >= channels.size())
				{
					Throw(0, "Bad channel index %d", index);
				}
				return channels[i];
			}

			const IDollBoneChannel* FindChannel(cstr boneName) const override
			{
				auto i = boneNameToChannel.find(boneName);
				return i != boneNameToChannel.end() ? &channels[i->second] : nullptr;
			}

			void Free() override
			{
				delete this;
			}
		};

		struct DollAnimationLoader : IDollAnimationLoaderSupervisor
		{
			AutoFree<IAllocatorSupervisor> allocator = Memory::CreateBlockAllocator(32'000, 0, "DollAnimationLoader");
			Auto<ISParser> s_parser;

			stringmap<IDollAnimation*> nameToAnimation;
			std::vector<IDollAnimationSupervisor*> animations;

			DollAnimationLoader()
			{
				s_parser = Rococo::Sex::CreateSexParser_2_0(*allocator);
			}

			virtual ~DollAnimationLoader()
			{
				for (auto* a : animations)
				{
					a->Free();
				}
			}

			void Free() override
			{
				delete this;
			}

			DollAnimation* CreateNewAnimation(fstring s_expression, cstr sourceName, IdDollAnimation id)
			{
				Auto<ISourceCode> src = s_parser->ProxySourceBuffer(s_expression, s_expression.length, { 1,1 }, sourceName);
				Auto<ISParserTree> tree;

				try
				{
					tree = s_parser->CreateTree(*src);
					return new DollAnimation(id, tree->Root());
				}
				catch (ParseException& ex)
				{
					// We zap the tree when we return, so we cannot reference it, and we are not persisting huge s-expression files.
					Throw(0, "Error %s. Line %d Pos %d to Line %d Pos %d\n%s", sourceName, ex.Start().y, ex.Start().x, ex.End().y, ex.End().x, ex.Message());
				}
			}

			IDollAnimation& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void(const IDollAnimation&)> onLoad) override
			{
				auto i = nameToAnimation.insert(sourceName, nullptr);
				if (i.second)
				{
					try
					{
						AutoFree<DollAnimation> animation = CreateNewAnimation(s_expression, sourceName, IdDollAnimation((int32)(animations.size() + 1)));
						animation->name = i.first->first;
						i.first->second = animation;
						onLoad(*animation);
						animations.push_back(animation);
						animation.Detach();
					}
					catch (...)
					{
						nameToAnimation.erase(i.first);
						throw;
					}
				}

				return *i.first->second;
			}

			AutoFree<IExpandingBuffer> ioBuffer;

			struct AnimationCodec : Cache::IAssetCodec
			{
				DollAnimationLoader& loader;
				cstr sourceName;
				IdDollAnimation id;
				AutoFree<DollAnimation> animation;

				AnimationCodec(DollAnimationLoader& _loader, cstr _sourceName, IdDollAnimation _id) : loader(_loader), sourceName(_sourceName), id(_id) {}

				void ParseText(fstring s_expression) override
				{
					animation = loader.CreateNewAnimation(s_expression, sourceName, id);
				}

				void ReadBinary(IBinaryCacheReader& payload) override
				{
					animation = new DollAnimation(id);
					animation->ReadBinary(payload);
				}

				void WriteBinary(IBinaryCacheWriter& payload) override
				{
					animation->WriteBinary(payload);
				}

				void Discard() override
				{
					animation = nullptr;
				}
			};

			IDollAnimation& LoadFromPingPath(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, Rococo::Function<void(const IDollAnimation&)> onLoad, CacheOutcome* outcome) override
			{
				if (pingPath == nullptr || *pingPath == 0)
				{
					Throw(0, "%s: blank pingPath supplied", __FUNCTION__);
				}

				auto i = nameToAnimation.insert(pingPath, nullptr);
				if (!i.second)
				{
					if (outcome) *outcome = CacheOutcome::AlreadyLoaded;
					return *i.first->second;
				}

				try
				{
					if (!ioBuffer)
					{
						ioBuffer = CreateExpandingBuffer(64_kilobytes);
					}

					static const Cache::AssetKind kind = { Cache::ANIM_MAGIC, L".anim.s" };
					AnimationCodec codec(*this, i.first->first, IdDollAnimation((int32)(animations.size() + 1)));
					CacheOutcome result = Cache::AcquireAsset(pingPath, installation, maxSourceLength, kind, *ioBuffer, codec);

					codec.animation->name = i.first->first;
					i.first->second = codec.animation;
					onLoad(*codec.animation);
					animations.push_back(codec.animation);
					codec.animation.Detach();

					if (outcome) *outcome = result;
				}
				catch (...)
				{
					nameToAnimation.erase(i.first);
					throw;
				}

				return *i.first->second;
			}

			IDollAnimation* Find(IdDollAnimation id) override
			{
				if (id.value == 0)
				{
					return nullptr;
				}

				size_t index = ((size_t)id.value) - 1;
				if (index >= animations.size())
				{
					Throw(0, "Invalid IdDollAnimation: %d", id.value);
				}

				return animations[index];
			}

			IDollAnimation* Find(cstr sourceName) override
			{
				if (sourceName == nullptr || *sourceName == 0)
				{
					Throw(0, "%s: blank sourceName supplied", __FUNCTION__);
				}

				auto i = nameToAnimation.find(sourceName);
				return i == nameToAnimation.end() ? nullptr : i->second;
			}
		};
	}

	ROCOCO_DOLLS_API IDollAnimationLoaderSupervisor* CreateDollAnimationLoader()
	{
		return new Impl::Anim::DollAnimationLoader();
	}
}
