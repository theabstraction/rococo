// rococo.hash.updater: recomputes the SHA256 hashes in a Sexy hash file (native.hashes.sxy).
//
// The file is a list of directives: (require-hash-of <id> = <sha256 hex>)
// For each directive the tool hashes the file that the script system hashes at runtime and, if the hash is stale, overwrites
// only the 64 hex characters of the hash. Every other byte (comments, spacing, line endings) is preserved. When nothing is
// stale the file is not written, so its timestamp does not change and nothing downstream rebuilds.
//
// What the runtime hashes (see CScriptSystem::ValidateSecureFile in sexy.script.cpp):
//   !ping/path.sxy  The raw bytes of the file, SHA256 via Rococo::Strings::GetSecureHashInfo, lowercase hex. The ping path is resolved
//                   against the content directory, so '!scripts/native/Sys.IO.sxy' is <content>\scripts\native\Sys.IO.sxy.
//   name            A package, e.g. mhost. The hash is of the raw bytes of the package file, which the caller maps with --package name=file
//   ...partial-compile.sxy is a compiler marker, not a file. It is left alone, as the runtime ignores it.

#include <rococo.api.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.allocators.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace Rococo;
using namespace Rococo::IO;
using namespace Rococo::Strings;

namespace
{
	void PrintUsage()
	{
		fputs(
			"Usage:\n"
			"    rococo.hash.updater.exe [--check] [--package <name>=<file>]... <hash-file> <content-dir> [<content-dir>...]\n"
			"\n"
			"    <hash-file>     The native.hashes.sxy file to update in place\n"
			"    <content-dir>   Content roots against which !ping/paths are resolved. The first root containing the file wins\n"
			"    --package n=f   The file hashed for a package entry such as 'mhost'\n"
			"    --check         Write nothing. Exit code 2 if any hash is stale\n"
			"\n"
			"Exit codes: 0 up to date or updated, 1 error (a listed file is missing, bad syntax), 2 stale in --check mode\n",
			stderr);
	}

	struct PackageMapping
	{
		HString name;
		HString file;
	};

	struct Options
	{
		HString hashFile;
		std::vector<HString> contentRoots;
		std::vector<PackageMapping> packages;
		bool checkOnly = false;
	};

	bool ParseArguments(int argc, char* argv[], Options& options)
	{
		bool haveHashFile = false;

		for (int i = 1; i < argc; ++i)
		{
			cstr arg = argv[i];

			if (Eq(arg, "--check"))
			{
				options.checkOnly = true;
			}
			else if (Eq(arg, "--package"))
			{
				if (i + 1 >= argc)
				{
					fputs("--package requires <name>=<file>\n", stderr);
					return false;
				}

				cstr mapping = argv[++i];
				cstr equals = strchr(mapping, '=');
				if (equals == nullptr || equals == mapping || equals[1] == 0)
				{
					fprintf(stderr, "Bad --package argument '%s'. Expecting <name>=<file>\n", mapping);
					return false;
				}

				PackageMapping pm;
				std::string name(mapping, (size_t)(equals - mapping));
				pm.name = name.c_str();
				pm.file = equals + 1;
				options.packages.push_back(pm);
			}
			else if (StartsWith(arg, "--"))
			{
				fprintf(stderr, "Unknown option '%s'\n", arg);
				return false;
			}
			else if (!haveHashFile)
			{
				options.hashFile = arg;
				haveHashFile = true;
			}
			else
			{
				options.contentRoots.push_back(HString(arg));
			}
		}

		if (!haveHashFile)
		{
			fputs("No hash file was specified\n", stderr);
			return false;
		}

		if (options.contentRoots.empty() && options.packages.empty())
		{
			fputs("No content directory was specified\n", stderr);
			return false;
		}

		return true;
	}

	struct FileBytes : IBinaryFileLoader
	{
		std::vector<uint8> data;

		uint8* LockWriter(size_t length) override
		{
			data.resize(length);
			return data.data();
		}

		void Unlock() override
		{
		}
	};

	enum { MAX_FILE_LENGTH = 1024 * 1024 * 1024 };

	void LoadFile(FileBytes& bytes, crwstr sysPath)
	{
		bytes.data.clear();
		LoadBinaryFile(bytes, sysPath, MAX_FILE_LENGTH);
	}

	// A span of the hash file text
	struct Span
	{
		size_t start;
		size_t end;
	};

	struct Directive
	{
		size_t openOffset;
		std::vector<Span> tokens;
	};

	int LineOf(const std::string& text, size_t offset)
	{
		int line = 1;
		for (size_t i = 0; i < offset && i < text.size(); ++i)
		{
			if (text[i] == '\n') line++;
		}
		return line;
	}

	bool IsSpace(char c)
	{
		return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
	}

	// If a comment starts at offset, returns the offset after it, otherwise returns offset
	size_t SkipComment(const std::string& text, size_t offset)
	{
		if (text[offset] != '/' || offset + 1 >= text.size())
		{
			return offset;
		}

		if (text[offset + 1] == '/')
		{
			size_t eol = text.find('\n', offset);
			return eol == std::string::npos ? text.size() : eol;
		}

		if (text[offset + 1] == '*')
		{
			size_t close = text.find("*/", offset + 2);
			if (close == std::string::npos)
			{
				Throw(0, "line %d: unterminated block comment", LineOf(text, offset));
			}
			return close + 2;
		}

		return offset;
	}

	// The hash file grammar is a flat list of (atom atom atom atom) expressions and comments.
	// We locate the tokens by offset, rather than build a tree, so the hash tokens can be replaced in place.
	void ParseDirectives(const std::string& text, std::vector<Directive>& directives)
	{
		size_t i = 0;
		while (i < text.size())
		{
			char c = text[i];

			if (IsSpace(c))
			{
				i++;
				continue;
			}

			size_t afterComment = SkipComment(text, i);
			if (afterComment != i)
			{
				i = afterComment;
				continue;
			}

			if (c != '(')
			{
				Throw(0, "line %d: expecting a (require-hash-of <path> = <hash>) directive or a comment", LineOf(text, i));
			}

			Directive d;
			d.openOffset = i;
			i++;

			for (;;)
			{
				if (i >= text.size())
				{
					Throw(0, "line %d: missing close parenthesis", LineOf(text, d.openOffset));
				}

				c = text[i];

				if (IsSpace(c))
				{
					i++;
					continue;
				}

				afterComment = SkipComment(text, i);
				if (afterComment != i)
				{
					i = afterComment;
					continue;
				}

				if (c == ')')
				{
					i++;
					break;
				}

				if (c == '(' || c == '"')
				{
					Throw(0, "line %d: nested expressions and quoted strings are not expected in a hash directive", LineOf(text, i));
				}

				Span token{ i, i };
				while (i < text.size() && !IsSpace(text[i]) && text[i] != '(' && text[i] != ')')
				{
					i++;
				}
				token.end = i;
				d.tokens.push_back(token);
			}

			directives.push_back(d);
		}
	}

	std::string Token(const std::string& text, const Span& span)
	{
		return text.substr(span.start, span.end - span.start);
	}

	void EnsureTrailingSlashAndSysPath(WideFilePath& path)
	{
		EndDirectoryWithSlash(path.buf, WideFilePath::CAPACITY);
		ToSysPath(path.buf);
	}

	// Find the file for a ping path under the content roots. Throws if it cannot be found
	void ResolvePingPath(WideFilePath& resolved, cstr pingPath, const std::vector<HString>& roots)
	{
		cstr relative = pingPath + 1; // skip the '!'

		if (*relative == 0 || strstr(relative, "..") != nullptr)
		{
			Throw(0, "'%s' is not a valid ping path", pingPath);
		}

		std::string tried;

		for (const HString& root : roots)
		{
			WideFilePath candidate;
			Assign(candidate, root.c_str());
			EnsureTrailingSlashAndSysPath(candidate);

			WideFilePath relativeWide;
			Assign(relativeWide, relative);
			ToSysPath(relativeWide.buf);

			if (wcslen(candidate.buf) + wcslen(relativeWide.buf) >= WideFilePath::CAPACITY)
			{
				Throw(0, "Path too long: %ls%ls", candidate.buf, relativeWide.buf);
			}

			wcscat_s(candidate.buf, WideFilePath::CAPACITY, relativeWide.buf);

			if (IsFileExistant((crwstr)candidate.buf))
			{
				resolved = candidate;
				return;
			}

			char narrow[1024];
			SafeFormat(narrow, "\n    %ls", candidate.buf);
			tried += narrow;
		}

		Throw(0, "Could not find %s. Looked for:%s", pingPath, tried.c_str());
	}

	struct Replacement
	{
		Span hashToken;
		std::string id;
		std::string oldHash;
		SecureHashInfo newHash;
	};

	struct UpdateResult
	{
		size_t entryCount = 0;
		size_t skipCount = 0;
		std::vector<Replacement> stale;
		std::vector<std::string> errors;
	};

	void Evaluate(const Options& options, const std::string& text, UpdateResult& result)
	{
		std::vector<Directive> directives;
		ParseDirectives(text, directives);

		for (const Directive& d : directives)
		{
			int line = LineOf(text, d.openOffset);

			if (d.tokens.size() != 4 || !Eq(Token(text, d.tokens[0]).c_str(), "require-hash-of") || !Eq(Token(text, d.tokens[2]).c_str(), "="))
			{
				Throw(0, "line %d: expecting (require-hash-of <path> = <hash>)", line);
			}

			std::string id = Token(text, d.tokens[1]);
			std::string oldHash = Token(text, d.tokens[3]);

			if (EndsWith(id.c_str(), "partial-compile.sxy"))
			{
				result.skipCount++;
				continue;
			}

			result.entryCount++;

			try
			{
				WideFilePath file;

				if (*id.c_str() == '!')
				{
					ResolvePingPath(file, id.c_str(), options.contentRoots);
				}
				else
				{
					const PackageMapping* mapping = nullptr;
					for (const PackageMapping& pm : options.packages)
					{
						if (Eq(pm.name.c_str(), id.c_str()))
						{
							mapping = &pm;
							break;
						}
					}

					if (mapping == nullptr)
					{
						Throw(0, "'%s' is not a ping path, and no --package %s=<file> was given", id.c_str(), id.c_str());
					}

					Assign(file, mapping->file.c_str());
					ToSysPath(file.buf);

					if (!IsFileExistant((crwstr)file.buf))
					{
						Throw(0, "Could not find package file %ls for '%s'", file.buf, id.c_str());
					}
				}

				FileBytes bytes;
				LoadFile(bytes, file);

				SecureHashInfo info;
				GetSecureHashInfo(info, (const char*)bytes.data.data(), bytes.data.size());

				if (!Eq(info.hash, oldHash.c_str()))
				{
					result.stale.push_back(Replacement{ d.tokens[3], id, oldHash, info });
				}
			}
			catch (IException& ex)
			{
				char msg[2048];
				SafeFormat(msg, "line %d: %s", line, ex.Message());
				result.errors.push_back(msg);
			}
		}
	}

	std::string Apply(const std::string& text, const std::vector<Replacement>& stale)
	{
		// stale is in file order, so a single forward pass splices the new hashes in
		std::string out;
		out.reserve(text.size());

		size_t pos = 0;
		for (const Replacement& r : stale)
		{
			out.append(text, pos, r.hashToken.start - pos);
			out.append(r.newHash.hash);
			pos = r.hashToken.end;
		}

		out.append(text, pos, std::string::npos);
		return out;
	}

	int Run(const Options& options)
	{
		WideFilePath hashFile;
		Assign(hashFile, options.hashFile.c_str());
		ToSysPath(hashFile.buf);

		FileBytes original;
		LoadFile(original, hashFile);

		std::string text((const char*)original.data.data(), original.data.size());

		UpdateResult result;
		Evaluate(options, text, result);

		if (!result.errors.empty())
		{
			for (const std::string& e : result.errors)
			{
				fprintf(stderr, "rococo.hash.updater: %s: %s\n", options.hashFile.c_str(), e.c_str());
			}
			fprintf(stderr, "rococo.hash.updater: %s was not modified. %zu error(s)\n", options.hashFile.c_str(), result.errors.size());
			return 1;
		}

		if (result.stale.empty())
		{
			printf("rococo.hash.updater: %s: %zu hashes up to date\n", options.hashFile.c_str(), result.entryCount);
			return 0;
		}

		for (const Replacement& r : result.stale)
		{
			printf("rococo.hash.updater: %s %s %.8s... -> %.8s...\n", options.checkOnly ? "stale" : "updating", r.id.c_str(), r.oldHash.c_str(), r.newHash.hash);
		}

		if (options.checkOnly)
		{
			printf("rococo.hash.updater: %s: %zu of %zu hashes are stale\n", options.hashFile.c_str(), result.stale.size(), result.entryCount);
			return 2;
		}

		std::string updated = Apply(text, result.stale);
		SaveBinaryFile((crwstr)hashFile.buf, (const uint8*)updated.data(), updated.size());

		printf("rococo.hash.updater: %s: updated %zu of %zu hashes\n", options.hashFile.c_str(), result.stale.size(), result.entryCount);
		return 0;
	}
}

int main(int argc, char* argv[])
{
	using namespace Rococo::Memory;

	AllocatorLogFlags flags;
	flags.LogDetailedMetrics = false;
	flags.LogLeaks = false;
	flags.LogOnModuleExit = false;
	SetAllocatorLogFlags(flags);

	Options options;

	if (!ParseArguments(argc, argv, options))
	{
		PrintUsage();
		return 1;
	}

	try
	{
		return Run(options);
	}
	catch (IException& ex)
	{
		fprintf(stderr, "rococo.hash.updater: %s: %s\n", options.hashFile.c_str(), ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : 1;
	}
	catch (...)
	{
		fprintf(stderr, "rococo.hash.updater: unhandled exception updating %s\n", options.hashFile.c_str());
		return 1;
	}
}
