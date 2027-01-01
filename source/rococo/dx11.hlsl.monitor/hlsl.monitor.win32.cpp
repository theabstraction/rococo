#include <rococo.os.h>
#include <rococo.io.h>
#include <rococo.strings.h>

#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler.lib")

#include <vector>
#include <rococo.hashtable.h>
#include <rococo.time.h>

using namespace Rococo;
using namespace Rococo::Strings;

namespace
{
	// The shader stages the compiler knows by suffix. Any other .hlsl file is taken to be an include, such as hair.api.hlsl
	cstr compilableSuffixes[] = { ".ps.hlsl", ".vs.hlsl", ".gs.hlsl", ".hs.hlsl", ".ds.hlsl", ".cs.hlsl" };

	bool IsCompilableShader(cstr filename)
	{
		for (cstr suffix : compilableSuffixes)
		{
			if (EndsWith(filename, suffix))
			{
				return true;
			}
		}
		return false;
	}

	// Lower case, backslashes, and no . or .. parts, so that the same file reached by different routes has one key
	void NormalizeShaderPath(U8FilePath& key, cstr path)
	{
		WideFilePath wPath;
		Assign(wPath, path);

		WideFilePath wFull;
		DWORD length = GetFullPathNameW(wPath, WideFilePath::CAPACITY, wFull.buf, nullptr);
		if (length == 0 || length >= WideFilePath::CAPACITY)
		{
			Assign(key, path);
		}
		else
		{
			Assign(key, wFull.buf);
		}

		for (char* c = key.buf; *c; ++c)
		{
			if (*c == '/')
			{
				*c = '\\';
			}
			else if (*c >= 'A' && *c <= 'Z')
			{
				*c = (char)(*c - 'A' + 'a');
			}
		}
	}

	// Finds the #include directives of an HLSL source, outside // and /* */ comments, and appends the names as written
	void ParseIncludes(cstr text, std::vector<HString>& includes)
	{
		bool inBlockComment = false;

		for (cstr p = text; *p; )
		{
			cstr lineStart = p;
			cstr lineEnd = p;
			while (*lineEnd && *lineEnd != '\n')
			{
				lineEnd++;
			}

			cstr q = lineStart;

			if (inBlockComment)
			{
				while (q < lineEnd && !(q[0] == '*' && q + 1 < lineEnd && q[1] == '/'))
				{
					q++;
				}

				if (q < lineEnd)
				{
					inBlockComment = false;
					q += 2;
				}
				else
				{
					p = *lineEnd ? lineEnd + 1 : lineEnd;
					continue;
				}
			}

			// Skip leading whitespace, then look for a directive
			while (q < lineEnd && (*q == ' ' || *q == '\t'))
			{
				q++;
			}

			if (q < lineEnd && *q == '#')
			{
				q++;
				while (q < lineEnd && (*q == ' ' || *q == '\t'))
				{
					q++;
				}

				if (lineEnd - q >= 7 && strncmp(q, "include", 7) == 0)
				{
					q += 7;
					while (q < lineEnd && (*q == ' ' || *q == '\t'))
					{
						q++;
					}

					char closer = 0;
					if (q < lineEnd && *q == '"') closer = '"';
					else if (q < lineEnd && *q == '<') closer = '>';

					if (closer)
					{
						cstr nameStart = q + 1;
						cstr nameEnd = nameStart;
						while (nameEnd < lineEnd && *nameEnd != closer)
						{
							nameEnd++;
						}

						if (nameEnd < lineEnd && nameEnd > nameStart && nameEnd - nameStart < U8FilePath::CAPACITY)
						{
							char name[U8FilePath::CAPACITY];
							memcpy(name, nameStart, nameEnd - nameStart);
							name[nameEnd - nameStart] = 0;
							includes.push_back(name);
						}
					}
				}
			}
			else
			{
				// Not a directive: see whether a block comment opens on this line and runs past its end
				for (cstr c = q; c + 1 < lineEnd; ++c)
				{
					if (c[0] == '/' && c[1] == '/')
					{
						break;
					}
					if (c[0] == '/' && c[1] == '*')
					{
						cstr e = c + 2;
						while (e + 1 < lineEnd && !(e[0] == '*' && e[1] == '/'))
						{
							e++;
						}
						if (e + 1 < lineEnd)
						{
							c = e + 1;
						}
						else
						{
							inBlockComment = true;
							break;
						}
					}
				}
			}

			p = *lineEnd ? lineEnd + 1 : lineEnd;
		}
	}
}


struct HLSL_Monitor: IO::IShaderMonitor, ID3DInclude, IEventCallback<FileModifiedArgs>, OS::IThreadJob
{
	std::vector<D3D_SHADER_MACRO> macros_not_nullterminated;

	bool isDebugging = false;
	bool rowMajor = false;

	std::vector<HString> includePaths;
	HString targetPath;

	AutoFree<IO::IOSSupervisor> io;

	stringmap<Time::ticks> pathToCompileTime;

	// What is known of one .hlsl file during a staleness pass: its stamp and the files it includes directly, resolved
	struct ShaderFileRecord
	{
		bool exists = false;
		uint64 writeTime = 0;
		std::vector<HString> includes;
	};

	// Keyed by normalized path. Cleared at the start of each pass, so each file is stamped and parsed once per pass
	stringmap<ShaderFileRecord> shaderFiles;

	// Every compilable shader under the monitor directory, normalized, listed once per pass to find the dependants of a changed include
	std::vector<HString> compilableShaders;

	bool forceCompile = false;

	// Set by CompileDirectory, acted on by the worker thread, which alone reads and writes shaderFiles
	bool forgetShaderFiles = false;
	uint64 compiledCount = 0;
	uint64 upToDateCount = 0;

	IO::IShaderMonitorEvents& eventHandler;

	AutoFree<OS::IThreadSupervisor> thread;
	AutoFree<OS::ICriticalSection> sync;

	struct Job
	{
		HString filename;
		bool wasResultOfModifiedFile;

		// Set for a shader whose file, or an include of it, was seen to change, so it compiles whatever the timestamps say
		bool compileEvenIfUpToDate;
	};

	struct LogItem
	{
		HString filename;
		HString text;
		IO::EShaderLogPriority priority;
	};

	std::vector<Job> jobs;
	std::vector<LogItem> logs;
	std::vector<Job> skippedJobs;

	HLSL_Monitor(IO::IShaderMonitorEvents& _eventHandler, cstr targetDirectory): io(IO::GetIOS()), eventHandler(_eventHandler)
	{
		this->targetPath = targetDirectory;
		thread = OS::CreateRococoThread(this, 0);
		sync = OS::CreateCriticalSection();
		thread->Resume();
	}

	~HLSL_Monitor()
	{
		thread = nullptr;
	}

	void Free()
	{
		char message[256];
		SafeFormat(message, "Error count: %llu. Message count: %llu\n", errorCount, messageCount);
		eventHandler.OnLog(*this, IO::EShaderLogPriority::Info, "#", message);
		delete this;
	}

	// A watched file changed. A shader is recompiled, and so is every shader that includes the changed file, directly or indirectly,
	// which matters when the changed file is an include such as hair.api.hlsl. Runs on the worker thread
	void QueueChangedFileAndDependants(cstr changedFilename)
	{
		shaderFiles.clear();
		ListCompilableShaders();

		U8FilePath changedKey;
		NormalizeShaderPath(changedKey, changedFilename);

		OS::Lock lock(sync);

		// The changed file itself, as before. An include is skipped later and reported through OnModifiedFileSkipped
		QueueJob(changedFilename, true, IsCompilableShader(changedFilename));

		for (auto& shader : compilableShaders)
		{
			U8FilePath key;
			NormalizeShaderPath(key, shader);

			std::vector<HString> visiting;
			visiting.push_back(key.buf);

			if (DependsOn(shader, changedKey.buf, visiting, 0))
			{
				QueueJob(shader, true, true);
			}
		}

		queueLength = jobs.size();
	}

	void OnEvent(FileModifiedArgs& args) noexcept
	{
		if (!EndsWith(args.sysPath, L".hlsl"))
		{
			return;
		}

		U8FilePath changedFilename;
		Assign(changedFilename, args.sysPath);

		auto i = pathToCompileTime.insert(changedFilename, Time::TickCount());
		if (i.second)
		{
			// A fresh insert, just fine
			QueueChangedFileAndDependants(changedFilename.buf);
			OS::WakeUp(*thread);
		}
		else
		{
			// A renewal
			Time::ticks delta = Time::TickCount() - i.first->second;
			if (delta > Time::TickHz() * 5)
			{
				// 5 secs minimum time between recompiles
				i.second = Time::TickCount();
				QueueChangedFileAndDependants(changedFilename.buf);
				OS::WakeUp(*thread);
			}
		}
	}

	cstr TargetProfileOf(cstr filename)
	{
		if (EndsWith(filename, ".ps.hlsl")) return "ps_5_0"; // A pixel shader
		if (EndsWith(filename, ".vs.hlsl")) return "vs_5_0"; // A vertex shader
		if (EndsWith(filename, ".gs.hlsl")) return "gs_5_0"; // A geometry shader
		if (EndsWith(filename, ".hs.hlsl")) return "hs_5_0"; // A hull shader
		if (EndsWith(filename, ".ds.hlsl")) return "ds_5_0"; // A domain shader
		if (EndsWith(filename, ".cs.hlsl")) return "cs_5_0"; // A compute shader, such as those of the GPU particle system
		return nullptr;
	}

	// The compiled output of a shader: its file name without .hlsl, in the target directory. Subfolders are flattened, as before
	bool TryGetOutputPath(cstr filename, U8FilePath& outputPath)
	{
		size_t length = strlen(filename);
		if (length < 6 || !Eq(GetFileExtension(filename), ".hlsl"))
		{
			return false;
		}

		U8FilePath withoutExtension;
		Format(withoutExtension, "%s", filename);
		withoutExtension.buf[length - 5] = 0;

		Substring s = Substring::ToSubstring(withoutExtension);
		cstr finalSlash = Strings::ReverseFind('\\', s);
		if (finalSlash == nullptr)
		{
			finalSlash = withoutExtension.buf;
		}
		else if (EndsWith((fstring)targetPath, "\\"))
		{
			finalSlash++;
		}

		Format(outputPath, "%s%s", targetPath.c_str(), finalSlash);
		return true;
	}

	const ShaderFileRecord& GetShaderFileRecord(cstr path)
	{
		U8FilePath key;
		NormalizeShaderPath(key, path);

		auto found = shaderFiles.find(key.buf);
		if (found != shaderFiles.end())
		{
			return found->second;
		}

		ShaderFileRecord record;

		WideFilePath wPath;
		Assign(wPath, path);

		IO::FileStamp stamp = { 0, 0 };
		record.exists = IO::TryGetFileStamp(wPath, stamp);
		record.writeTime = stamp.writeTime;

		if (record.exists)
		{
			try
			{
				struct Loader : IO::IBinaryFileLoader
				{
					std::vector<char> text;

					uint8* LockWriter(size_t length) override
					{
						text.assign(length + 1, 0);
						return (uint8*)text.data();
					}

					void Unlock() override
					{
					}
				} loader;

				IO::LoadBinaryFile(loader, wPath, 16_megabytes);

				if (!loader.text.empty())
				{
					std::vector<HString> names;
					ParseIncludes(loader.text.data(), names);
					for (auto& name : names)
					{
						U8FilePath resolved;
						if (TryResolveInclude(path, name, resolved))
						{
							record.includes.push_back(resolved.buf);
						}
						else
						{
							// An include that cannot be found: keep the name, which has no stamp, so the shader counts as out of date and the compiler reports it
							record.includes.push_back(name.c_str());
						}
					}
				}
			}
			catch (IException&)
			{
				// Unreadable: treat it as missing, so the shader is compiled and the compiler reports the error
				record.exists = false;
			}
		}

		return shaderFiles.insert(key.buf, record).first->second;
	}

	// Resolves an include as the D3D include handler does: in each include path in turn. Failing that, beside the file that includes it
	bool TryResolveInclude(cstr includingFile, cstr name, U8FilePath& resolved)
	{
		for (auto& i : includePaths)
		{
			U8FilePath fullPath;
			Format(fullPath, "%s\\%s", i.c_str(), name);
			if (IO::IsFileExistant(fullPath))
			{
				resolved = fullPath;
				return true;
			}
		}

		U8FilePath beside;
		Format(beside, "%s", includingFile);
		Substring s = Substring::ToSubstring(beside);
		cstr slash = Strings::ReverseFind('\\', s);
		cstr forwardSlash = Strings::ReverseFind('/', s);
		if (forwardSlash && (!slash || forwardSlash > slash))
		{
			slash = forwardSlash;
		}

		if (slash)
		{
			beside.buf[slash - beside.buf + 1] = 0;
			U8FilePath fullPath;
			Format(fullPath, "%s%s", beside.buf, name);
			if (IO::IsFileExistant(fullPath))
			{
				resolved = fullPath;
				return true;
			}
		}

		return false;
	}

	// Walks the includes of a file, directly or indirectly. Returns true if any is missing, or newer than the output
	bool IncludesAreNewerThan(cstr path, uint64 outputWriteTime, std::vector<HString>& visiting, int depth)
	{
		if (depth > 32)
		{
			return false;
		}

		std::vector<HString> includes = GetShaderFileRecord(path).includes;

		for (auto& include : includes)
		{
			U8FilePath key;
			NormalizeShaderPath(key, include);

			bool seen = false;
			for (auto& v : visiting)
			{
				if (Eq(v, key.buf))
				{
					seen = true;
					break;
				}
			}

			if (seen)
			{
				continue;
			}

			const ShaderFileRecord& record = GetShaderFileRecord(include);
			if (!record.exists || record.writeTime > outputWriteTime)
			{
				return true;
			}

			visiting.push_back(key.buf);
			bool newer = IncludesAreNewerThan(include, outputWriteTime, visiting, depth + 1);
			visiting.pop_back();

			if (newer)
			{
				return true;
			}
		}

		return false;
	}

	// A shader is out of date when its output is missing, or older than the shader source or any file it includes, directly or indirectly
	bool IsShaderOutOfDate(cstr filename)
	{
		U8FilePath outputPath;
		if (!TryGetOutputPath(filename, outputPath))
		{
			return true;
		}

		WideFilePath wOutput;
		Assign(wOutput, outputPath.buf);

		IO::FileStamp outputStamp = { 0, 0 };
		if (!IO::TryGetFileStamp(wOutput, outputStamp))
		{
			return true;
		}

		WideFilePath wSource;
		Assign(wSource, filename);

		IO::FileStamp sourceStamp = { 0, 0 };
		if (!IO::TryGetFileStamp(wSource, sourceStamp) || sourceStamp.writeTime > outputStamp.writeTime)
		{
			return true;
		}

		std::vector<HString> visiting;
		U8FilePath key;
		NormalizeShaderPath(key, filename);
		visiting.push_back(key.buf);

		return IncludesAreNewerThan(filename, outputStamp.writeTime, visiting, 0);
	}

	// True if the file, or any file it includes directly or indirectly, is the changed file
	bool DependsOn(cstr path, cstr changedKey, std::vector<HString>& visiting, int depth)
	{
		if (depth > 32)
		{
			return false;
		}

		std::vector<HString> includes = GetShaderFileRecord(path).includes;

		for (auto& include : includes)
		{
			U8FilePath key;
			NormalizeShaderPath(key, include);

			if (Eq(key.buf, changedKey))
			{
				return true;
			}

			bool seen = false;
			for (auto& v : visiting)
			{
				if (Eq(v, key.buf))
				{
					seen = true;
					break;
				}
			}

			if (seen)
			{
				continue;
			}

			visiting.push_back(key.buf);
			bool depends = DependsOn(include, changedKey, visiting, depth + 1);
			visiting.pop_back();

			if (depends)
			{
				return true;
			}
		}

		return false;
	}

	void ListCompilableShaders()
	{
		compilableShaders.clear();

		try
		{
			AutoFree<IO::IPathCacheSupervisor> allHlSLfiles = IO::CreatePathCache();
			allHlSLfiles->AddPathsFromDirectory(monitorDirectory, true);

			for (size_t i = 0; i < allHlSLfiles->NumberOfFiles(); ++i)
			{
				cstr filename = allHlSLfiles->GetFileName(i);
				if (IsCompilableShader(filename))
				{
					compilableShaders.push_back(filename);
				}
			}
		}
		catch (IException& ex)
		{
			char message[1024];
			SafeFormat(message, "Error enumerating directory: %0x8.8X:%s", ex.ErrorCode(), ex.Message());
			Log(IO::EShaderLogPriority::Error, monitorDirectory, message);
		}
	}

	// Caller holds the lock
	void QueueJob(cstr filename, bool wasResultOfModifiedFile, bool compileEvenIfUpToDate)
	{
		for (auto& job : jobs)
		{
			if (EqI(job.filename, filename))
			{
				job.compileEvenIfUpToDate = job.compileEvenIfUpToDate || compileEvenIfUpToDate;
				return;
			}
		}

		jobs.push_back({ filename, wasResultOfModifiedFile, compileEvenIfUpToDate });
	}

	void CompileWithFilter(Job& job) noexcept
	{
		cstr filename = job.filename;

		cstr target = TargetProfileOf(filename);
		if (target)
		{
			if (!forceCompile && !job.compileEvenIfUpToDate && IsShaderOutOfDate(filename) == false)
			{
				upToDateCount++;

				char message[256];
				SafeFormat(message, "Up to date");
				Log(IO::EShaderLogPriority::Info, filename, message);
				Log(IO::EShaderLogPriority::Cosmetic, "", "\n");
				return;
			}

			Compile(filename, target);
			return;
		}

		char message[256];
		SafeFormat(message, "Skipping file - it appears to be an intermediary");
		Log(IO::EShaderLogPriority::Info, filename, message);
		Log(IO::EShaderLogPriority::Cosmetic, "", "\n");

		OS::Lock lock(sync);
		skippedJobs.push_back(job);

		queueLength--;
	}

	void CompileDirectory(cstr path)
	{
		if (path == nullptr) path = this->monitorDirectory;

		{
			// A new pass over the directory: the worker forgets the stamps and includes read by the last pass
			OS::Lock lock(sync);
			forgetShaderFiles = true;
		}

		try
		{
			AutoFree<IO::IPathCacheSupervisor> allHlSLfiles = IO::CreatePathCache();
			allHlSLfiles->AddPathsFromDirectory(path, true);
			allHlSLfiles->Sort();

			bool atLeastOne = false;
			for (size_t i = 0; i < allHlSLfiles->NumberOfFiles(); ++i)
			{
				cstr filename = allHlSLfiles->GetFileName(i);
				if (EndsWith(filename, ".hlsl"))
				{
					OS::Lock lock(sync);
					jobs.push_back({ filename, false });
					queueLength = jobs.size();
					atLeastOne = true;
				}
			}

			if (!atLeastOne)
			{
				char msg[256];
				SafeFormat(msg, sizeof(msg), "No HLSL files were detected in % s", path);
				Log(IO::EShaderLogPriority::Warning, "#", msg);
			}

			OS::WakeUp(*thread);
		}
		catch (IException& ex)
		{
			char message[1024];
			SafeFormat(message, "Error enumerating directory: %0x8.8X:%s", ex.ErrorCode(), ex.Message());
			Log(IO::EShaderLogPriority::Error, path, message);
		}
	}

	volatile size_t queueLength = 0;

	size_t QueueLength() const
	{
		return queueLength;
	}

	HString monitorDirectory = R"(\work\rococo\source\rococo\dx11.renderer\shaders\)";

	void SetMonitorDirectory(cstr path)
	{
		WideFilePath wPath;
		Assign(wPath, path);
		io->Monitor(wPath);
		monitorDirectory = path;
	}

	void DoHousekeeping()
	{
		{
			OS::Lock lock(sync);

			for (auto& log : logs)
			{
				eventHandler.OnLog(*this, log.priority, log.filename, log.text);
			}

			logs.clear();
		}

		while (!skippedJobs.empty())
		{
			Job skippedJob;
			{
				OS::Lock lock(sync);
				skippedJob = skippedJobs.back();
				skippedJobs.pop_back();
			}

			if (skippedJob.wasResultOfModifiedFile)
			{
				eventHandler.OnModifiedFileSkipped(*this, skippedJob.filename);
			}
		}		
	}

	void AddMacro(cstr name, cstr value)
	{
		macros_not_nullterminated.push_back({ name, value });
	}

	void AddIncludePath(cstr path)
	{
		for (auto& i : includePaths)
		{
			if (Eq(i, path))
			{
				return;
			}
		}

		includePaths.push_back(path);
	}

	void Log(IO::EShaderLogPriority priority, cstr filename, cstr message)
	{
		OutputDebugStringA(message);
		OS::Lock lock(sync);
		logs.push_back({ filename, message, priority });
	}

	size_t compileCountThisSession = 0;
	void SetForceCompile(bool value) override
	{
		forceCompile = value;
	}

	uint64 CompiledCount() const override
	{
		return compiledCount;
	}

	uint64 UpToDateCount() const override
	{
		return upToDateCount;
	}

	uint64 ErrorCount() const override
	{
		return errorCount;
	}

	size_t errorCount = 0;
	size_t messageCount = 0;

	void Compile(cstr filename, cstr target) noexcept
	{
		std::vector<D3D_SHADER_MACRO> macros = macros_not_nullterminated;
		macros.push_back({ nullptr, nullptr });

		UINT flags = 0;
		if (isDebugging)
		{
			flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
		}
		else
		{
			flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
		}

		if (rowMajor)
		{
			flags |= D3DCOMPILE_PACK_MATRIX_ROW_MAJOR;
		}
		else
		{
			flags |= D3DCOMPILE_PACK_MATRIX_COLUMN_MAJOR;
		}

		flags |= D3DCOMPILE_WARNINGS_ARE_ERRORS;

		UINT flags2 = 0;

		WideFilePath wPath;
		Assign(wPath, filename);
		
		ID3DBlob* blobCode = nullptr;
		ID3DBlob* errorMessages = nullptr;

		compileCountThisSession++;

		U8FilePath path;
		Assign(path, wPath.buf);

		char message[1024];
		SafeFormat(message, "%llu: Compiling", compileCountThisSession);
		// Log(IO::EShaderLogPriority::Info, "#", message);

		Time::ticks now = Time::TickCount();

		HRESULT hr = D3DCompileFromFile(wPath, macros.data(), this, "main", target, flags, flags2, &blobCode, &errorMessages);
		
		if (errorMessages)
		{
			cstr messages = (cstr) errorMessages->GetBufferPointer();

			messageCount++;

			char intro[512];
			SafeFormat(intro, "Error code 0x%8.8X", hr);
			Log(IO::EShaderLogPriority::Cosmetic, "", "\n");
			Log(IO::EShaderLogPriority::ErrorCode, filename, intro);
			Log(IO::EShaderLogPriority::Error, filename, messages);
			errorMessages->Release();
		}

		if FAILED(hr)
		{
			errorCount++;

			if (!errorMessages)
			{
				char intro[512];
				SafeFormat(intro, "Unkown Error compiling file. Code 0x%8.8X", hr);
				Log(IO::EShaderLogPriority::ErrorCode, filename, intro);
			}

			Log(IO::EShaderLogPriority::Cosmetic, "", "\n");

			return;
		}

		Time::ticks end = Time::TickCount();


		SafeFormat(message, "Compiled in %0.0f ms", (end - now) / ((double)Time::TickHz() * 0.001f));
		Log(IO::EShaderLogPriority::Compiled, filename, message);

		U8FilePath targetFullname;
		Format(targetFullname, "%hs", filename);

		cstr ext = GetFileExtension(targetFullname);
		if (Eq(ext, ".hlsl"))
		{
			targetFullname.buf[strlen(filename) - 5] = 0;

			Substring s = Substring::ToSubstring(targetFullname);
			cstr finalSlash = Strings::ReverseFind('\\', s);
			U8FilePath transformedPath;
			if (EndsWith((fstring)targetPath, "\\"))
			{
				finalSlash++;
			}
			
			Format(transformedPath, "%s%s", targetPath.c_str(), finalSlash);
			
			try
			{
				// Write beside the target, then replace it in one step, so that a reader, or another compiler process such as
				// the one Animatrix runs at startup while this monitor runs, never sees a partly written shader
				U8FilePath tempPath;
				Format(tempPath, "%s.%lu.tmp", transformedPath.buf, GetCurrentProcessId());

				IO::SaveBinaryFile(tempPath, (uint8*)blobCode->GetBufferPointer(), blobCode->GetBufferSize());

				WideFilePath wTemp;
				WideFilePath wTarget;
				Assign(wTemp, tempPath.buf);
				Assign(wTarget, transformedPath.buf);

				// Another process may hold the target open for a moment, so retry briefly
				bool replaced = false;
				for (int attempt = 0; attempt < 20 && !replaced; ++attempt)
				{
					replaced = IO::TryReplaceFile(wTemp, wTarget);
					if (!replaced)
					{
						Sleep(25);
					}
				}

				if (replaced)
				{
					compiledCount++;
				}
				else
				{
					IO::TryDeleteFile(wTemp);
					errorCount++;
					SafeFormat(message, "Error replacing %s with the newly compiled shader. Code 0x%8.8X", transformedPath.buf, GetLastError());
					Log(IO::EShaderLogPriority::Error, filename, message);
				}
			}
			catch (IException& ex)
			{
				errorCount++;
				SafeFormat(message, "Error saving file. Code 0x%8.8X: %s", ex.ErrorCode(), ex.Message());
				Log(IO::EShaderLogPriority::Error, filename, message);
			}
		}

		blobCode->Release();

		Log(IO::EShaderLogPriority::Cosmetic, "", "\n");
	}

	STDMETHOD(Open)(D3D_INCLUDE_TYPE IncludeType, cstr pFileName, LPCVOID pParentData, OUT LPCVOID* ppData, OUT UINT* pBytes) override
	{
		cstr parentData = (cstr)pParentData;
		UNUSED(parentData);
		UNUSED(IncludeType);

		try
		{
			for (auto& i : includePaths)
			{
				U8FilePath fullPath;
				Format(fullPath, "%s\\%s", i.c_str(), pFileName);
				if (!IO::IsFileExistant(fullPath))
				{
					continue;
				}

				struct Anon : IO::IBinaryFileLoader
				{
					char* data = 0;
					size_t len = 0;

					uint8* LockWriter(size_t length) override
					{
						len = length;
						data = new char[length + 1];
						return (uint8*)data;
					}

					void Unlock() override
					{
						if (len) data[len] = 0;
					}
				} onLoading;

				IO::LoadBinaryFile(onLoading, fullPath, 1_megabytes);

				*ppData = onLoading.data;
				*pBytes = (UINT)onLoading.len;

				return S_OK;
			}

			return D3D11_ERROR_FILE_NOT_FOUND;
		}
		catch (IException& ex)
		{
			char message[1024];
			SafeFormat(message, "Error loading file: %s", ex.Message());
			Log(IO::EShaderLogPriority::Error, pFileName, message);
			return ex.ErrorCode() == 0 ? E_FAIL : ex.ErrorCode();
		}
		catch (...)
		{
			return E_FAIL;
		}
	}

	STDMETHOD(Close)(THIS_ LPCVOID pData) override
	{
		if (pData)
		{
			uint8* buf = (uint8*) pData;
			delete[] buf;
		}

		return S_OK;
	}

	uint32 RunThread(OS::IThreadControl& control) override
	{
		while (control.IsRunning())
		{
			io->EnumerateModifiedFiles(*this);

			while (!jobs.empty() && control.IsRunning())
			{
				Job back;

				{
					OS::Lock lock(sync);
					if (forgetShaderFiles)
					{
						forgetShaderFiles = false;
						shaderFiles.clear();
					}
				}

				{
					OS::Lock lock(sync);
					back = jobs.back();
					jobs.pop_back();					

					queueLength = jobs.size() + 1;
				}

				CompileWithFilter(back);
			}

			queueLength = 0;

			control.SleepUntilAysncEvent(1000);
		}

		return 0;
	}
};

extern "C" ROCOCO_API_EXPORT IO::IShaderMonitor* RococoGraphics_CreateShaderMonitor(Rococo::IO::IShaderMonitorEvents& eventHandler, cstr targetDirectory)
{
	return new HLSL_Monitor(eventHandler, targetDirectory);
}