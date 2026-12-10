/*
	Sexy Scripting Language - Copright(c)2013. Mark Anthony Taylor. All rights reserved.

	https://github.com/theabstraction/rococo

	Email: mark.anthony.taylor@gmail.com

	The Sexy copyright holder is Mark Anthony Taylor, the English author of 'Lazy Bloke Ghosts of Parliament', 'Lazy Bloke in the 35th Century', 'King of the Republic', 'Origin of the Species' 
	

	1. This software is open-source. It can be freely copied, distributed, compiled and the compilation executed.
	
	1.a Modification of the software is not allowed where such modifcations fail to include this exact comment header in each source file, or alter, reduce or extend the Sexy language.
	The purpose of this limitation is to prevent different incompatible versions of the Sexy language emerging. 

	1.b You are allowed to fix bugs and implement performance improvements providing you inform Sexy's copyright owner via email. Such changes may then be incorporated in
	later versions of Sexy without compromising Sexy's copyright license.
	
	2. You are not permitted to copyright derivative versions of the source code. You are free to compile the code into binary libraries and include the binaries in a commercial application. 

	3. THERE IS NO WARRANTY FOR THE PROGRAM, TO THE EXTENT PERMITTED BY APPLICABLE LAW. EXCEPT WHEN OTHERWISE STATED IN WRITING THE COPYRIGHT HOLDERS AND/OR OTHER PARTIES PROVIDE THE PROGRAM 'AS IS' WITHOUT
	WARRANTY OF ANY KIND, EITHER EXPRESSED OR IMPLIED, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE. THE ENTIRE RISK AS TO THE QUALITY
	AND PERFORMANCE OF THE PROGRAM IS WITH YOU. SHOULD THE PROGRAM PROVE DEFECTIVE, YOU ASSUME THE COST OF ALL NECESSARY SERVICING, REPAIR OR CORRECTION.

	4. IN NO EVENT UNLESS REQUIRED BY APPLICABLE LAW OR AGREED TO IN WRITING WILL ANY COPYRIGHT HOLDER, OR ANY OTHER PARTY WHO MODIFIES AND/OR CONVEYS THE PROGRAM AS PERMITTED ABOVE, BE LIABLE TO YOU FOR
	DAMAGES, INCLUDING ANY GENERAL, SPECIAL, INCIDENTAL OR CONSEQUENTIAL DAMAGES ARISING OUT OF THE USE OR INABILITY TO USE THE PROGRAM (INCLUDING BUT NOT LIMITED TO LOSS OF DATA OR DATA BEING RENDERED
	INACCURATE OR LOSSES SUSTAINED BY YOU OR THIRD PARTIES OR A FAILURE OF THE PROGRAM TO OPERATE WITH ANY OTHER PROGRAMS), EVEN IF SUCH HOLDER OR OTHER PARTY HAS BEEN ADVISED OF THE POSSIBILITY OF
	SUCH DAMAGES.

	5. Any program that distributes this software in source or binary form must include an obvious credit to the the language, its copyright holder, and the language homepage. This must be the case in its
	principal credit screen and its principal readme file.
*/

#include "sexy.script.stdafx.h"

#include <rococo.strings.h>
#include "sexy.compiler.helpers.h"
#include "Sexy.S-Parser.h"
#include <sexy.vector.h>

#include <sexy.stdstrings.h>
#include <sexy.list.h>
#include <sexy.security.h>

#include <rococo.sexy.api.h>
#include <rococo.os.h>
#include <rococo.io.h>
#include <rococo.debugging.h>

#include <rococo.package.h>

#include "sexy.internal.api.h"

#include <rococo.time.h>
#include <rococo.api.h>
#include <sexy.unordered_map.h>

#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h> // STRUNCATE, returned by strncpy_s with _TRUNCATE
#include <algorithm>

using namespace Rococo;
using namespace Rococo::Script;
using namespace Rococo::Compiler;
using namespace Rococo::Sex;
using namespace Rococo::VM;
using namespace Rococo::Strings;

namespace
{
	WideFilePath defaultNativeSourcePath;
	WideFilePath defaultNativeBinPath;

	// Careful that we had enough buffer space
	void AddSlashToDirectory(wchar_t* buffer)
	{
		// Terminate with slash

		wchar_t* s = buffer;
		for (; *s != 0; s++)
		{

		}

		if (s[-1] != L'\\' && s[-1] != L'/')
		{
			s[0] = OS_DIRECTORY_SLASH;
			s[1] = 0;
		}
	}
}

namespace Rococo::OS
{
	void GetEnvVariable(wchar_t* data, size_t capacity, crwstr envVariable);
}

namespace Rococo::Script
{
	void AddSysIO(IScriptSystem& ss);

	void AppendDeconstructAll(CCompileEnvironment& ce, cr_sex sequence);

	SCRIPTEXPORT_API void SetDefaultNativeSourcePath(crwstr pathname)
	{
		if (pathname == nullptr)
		{
			defaultNativeSourcePath.buf[0] = 0;
			return;
		}

		Format(defaultNativeSourcePath, L"%ls", pathname);

		// Terminate with slash
		AddSlashToDirectory(defaultNativeSourcePath.buf);
	}

	SCRIPTEXPORT_API void SetDefaultNativeBinPath(crwstr pathname)
	{
		if (pathname == nullptr)
		{
			defaultNativeBinPath.buf[0] = 0;
			return;
		}

		Format(defaultNativeBinPath, L"%ls", pathname);

		// Terminate with slash
		AddSlashToDirectory(defaultNativeBinPath.buf);
	}

	ISexyPackagerSupervisor* CreatePackager(IScriptSystem& ss);
}

namespace Rococo
{
	namespace OS
	{
		FN_CreateLib GetLibCreateFunction(crwstr dynamicLinkLibOfNativeCalls, bool throwOnError);
		FN_CreateLib GetLibCreateFunction(cstr origin, const void* DLLmemoryBuffer, int32 nBytesLength);
	}

	namespace Script
	{
		typedef TSexyStringMap<cstr> TMapMethodToMember;
	}

	namespace Compiler
	{
		SEXYUTIL_API INamespaceBuilder* MatchNamespace(IModuleBuilder& module, cstr name);
		SEXYUTIL_API IStructureBuilder* MatchStructure(ILog& logger, cstr type, IModuleBuilder& module);
	}

	using TMapNameToSTree = TSexyHashMapByStdString<ISParserTree*>;
}

#ifdef __APPLE__
# define _strcmpi strcasecmp
#endif
namespace Rococo {
	namespace Script
	{
		const char* const THIS_POINTER_TOKEN = ("this");

		void DeleteMembers(IScriptSystem& ss, const IStructure& type, uint8* pInstance);

		VM_CALLBACK(Serialize)
		{
			InterfacePointer sip = (InterfacePointer)registers[5].vPtrValue;
			auto* sStub = InterfaceToInstance(sip);

			IScriptSystem* ss = (IScriptSystem*)context;

			if (sStub->Desc->TypeInfo != &ss->ProgramObject().Common().SysReflectionExpression())
			{
				Throw(0, "serialize <src> -> <target>: src must be an interface to class Expression from Sys.Reflection.sxy");
			}

			auto* cce = (CClassExpression*)sStub;

			cr_sex s = *cce->ExpressionPtr;

			auto* target = registers[7].vPtrValue;
			auto* targetType = (const IStructure*)registers[4].vPtrValue;

			uint8* targetData;

			if (targetType->InterfaceCount() == 0)
			{
				targetData = (uint8*)target;
			}
			else
			{
				auto* targetStub = InterfaceToInstance((InterfacePointer)target);
				targetData = (uint8*)targetStub;
				targetType = targetStub->Desc->TypeInfo;
			}

			cstr err = "Expecting a compound element with three atomic elements: (<type> <name> <value>)";

			if (s.NumberOfElements() != 3)
			{
				Throw(s, err);
			}

			cr_sex sType = s[0];
			cr_sex sName = s[1];
			cr_sex sValue = s[2];

			if (!IsAtomic(sType)) Throw(sType, err);
			if (!IsAtomic(sName)) Throw(sName, err);
			if (!IsAtomic(sValue) && !IsStringLiteral(sValue)) Throw(sValue, err);

			auto srcType = sType.String();
			auto srcName = sName.String();
			auto srcValue = sValue.String();

			int offset = 0;
			const IMember* member = nullptr;

			for (int i = 0; i < targetType->MemberCount(); ++i)
			{
				auto& m = targetType->GetMember(i);

				if (m.Name()[0] != '_' && _strcmpi(srcName->Buffer, m.Name()) == 0)
				{
					member = &m;
					break;
				}

				offset += m.SizeOfMember();
			}

			if (member == nullptr)
			{
				Throw(sName, "Cannot find %s in %s of %s", srcName->Buffer, targetType->Name(), targetType->Module().Name());
			}

			switch (member->UnderlyingType()->VarType())
			{
			case SexyVarType_Bool:
				if (!AreEqual(srcType, "B32")) Throw(sType, "Expecting B32 to match Bool %s in %s of %s", srcName->Buffer, targetType->Name(), targetType->Module().Name());
				{
					boolean32 bValue = AreEqual(srcValue->Buffer, "true") ? 1 : 0;
					boolean32* bTargetValue = (boolean32*)(targetData + offset);
					*bTargetValue = bValue;
				}
				break;
			case SexyVarType_Int32:
				if (!AreEqual(srcType, "I32")) Throw(sType, "Expecting I32 to match Int32 %s in %s of %s", srcName->Buffer, targetType->Name(), targetType->Module().Name());
				{
					int32 value = atoi(srcValue->Buffer);
					int32* bTargetValue = (int32*)(targetData + offset);
					*bTargetValue = value;
				}
				break;
			case SexyVarType_Int64:
				if (!AreEqual(srcType, "I64")) Throw(sType, "Expecting I64 to match Int64 %s in %s of %s", srcName->Buffer, targetType->Name(), targetType->Module().Name());
				{
					int64 value = atoll(srcValue->Buffer);
					int64* bTargetValue = (int64*)(targetData + offset);
					*bTargetValue = value;
				}
				break;
			case SexyVarType_Float32:
				if (!AreEqual(srcType, "F32")) Throw(sType, "Expecting F32 to match Float32 %s in %s of %s", srcName->Buffer, targetType->Name(), targetType->Module().Name());
				{
					float32 value = (float)atof(srcValue->Buffer);
					float32* fTargetValue = (float32*)(targetData + offset);
					*fTargetValue = value;
				}
				break;
			case SexyVarType_Float64:
				if (!AreEqual(srcType, "F64")) Throw(sType, "Expecting F64 to match Float64 %s in %s of %s", srcName->Buffer, targetType->Name(), targetType->Module().Name());
				{
					float64 value = atof(srcValue->Buffer);
					float64* fTargetValue = (float64*)(targetData + offset);
					*fTargetValue = value;
				}
				break;
			case SexyVarType_Derivative:
				if (&member->UnderlyingType()->GetInterface(0) == &ss->ProgramObject().Common().SysTypeIString())
				{
					auto** ipString = (InterfacePointer*)(targetData + offset);
					ss->ProgramObject().DecrementRefCount(*ipString);
					
					auto* sc = ss->ReflectImmutableStringPointer(srcValue->Buffer);
					auto* scip = (InterfacePointer)&sc->header.pVTables[0];
					ss->ProgramObject().IncrementRefCount(scip);
					*ipString = scip;
				}
				else
				{
					Throw(sName, "Member variable %s from %s of %s. Cannot serialize derivative type", member->Name(), targetType->Name(), targetType->Module().Name());
				}
				break;
			default:
				Throw(sName, "Member variable%s from %s of %s. Cannot serialize this type", member->Name(), targetType->Name(), targetType->Module().Name());
			}
		}
	} // Script
} // Rococo

VM_CALLBACK(TestD4neqD5_retBoolD7)
{
	UNUSED(context);
	auto diff = registers[4].int64Value - registers[5].int64Value;
	registers[7].int64Value = diff != 0 ? 1 : 0;
}

void NativeSysTimeTickHz(NativeCallEnvironment& _nce)
{
	Rococo::uint8* _sf = _nce.cpu.SF();
	ptrdiff_t _offset = 2 * sizeof(size_t);

	int64 value = Rococo::Time::TickHz();
	_offset += sizeof(value);
	WriteOutput(value, _sf, -_offset);
}

void NativeSysTimeTickCount(NativeCallEnvironment& _nce)
{
	Rococo::uint8* _sf = _nce.cpu.SF();
	ptrdiff_t _offset = 2 * sizeof(size_t);

	int64 value = Rococo::Time::TickCount();
	_offset += sizeof(value);
	WriteOutput(value, _sf, -_offset);
}

void NativeAppendCTime(NativeCallEnvironment& _nce)
{
	InterfacePointer interfacePtr;
	ReadInput(0, interfacePtr, _nce);
	auto* stub = InterfaceToInstance(interfacePtr);
	auto& ss = (IScriptSystem&)_nce.ss;

	auto* sbType = ss.ProgramObject().GetModule(0).FindStructure("FastStringBuilder");

	if (stub->Desc->TypeInfo != sbType)
	{
		Throw(0, "NativeAppendCTime -> The string builder must be a FastStringBuilder");
	}

	auto& sb = *(FastStringBuilder*)stub;

	char timestamp[26];
	Rococo::Time::GetTimestamp(timestamp);

	// Format into a local buffer, then append with the builder's own rules. Formatting straight into the builder added SafeFormat's -1 to the length when the
	// timestamp did not fit, and ignored expandability. Fixed builders now truncate, or throw with ThrowIfAppendWouldTruncate, and expandable builders grow
	char text[25];
	int nText = SafeFormat(text, sizeof text, "%.24s", timestamp);
	if (nText < 0)
	{
		nText = 0;
	}

	auto& pool = *(IStringPool*)_nce.context;
	int32 chars = pool.AppendToBuilder(_nce.ss, sb, text, nText);

	WriteOutput(0, chars, _nce);
	
}

namespace Rococo::Sex
{
	IExpressionTransform* CreateExpressionTransform(cr_sex s);
}

namespace Rococo::Script
{
	IIOSystem* CreateIOSystem(IScriptSystem& ss);

	void CopyStringTochar(char* output, size_t bufferCapacity, const char* input, size_t inputLength)
	{
		UNUSED(bufferCapacity);

		if (inputLength > bufferCapacity)
		{
			Throw(0, __FUNCTION__ ": bad bufferCapacity %llu vs inputLength %llu", bufferCapacity, inputLength);
		}

		for (size_t i = 0; i < inputLength; ++i)
		{
			output[i] = input[i];
		}
	}
#ifdef char_IS_WIDE
	void CopyStringTochar(char* output, size_t bufferCapacity, cstr input, size_t inputLength)
	{
		if (inputLength > bufferCapacity)
		{
			Throw(0, __FUNCTION__ ": bad bufferCapacity %llu vs inputLength %llu", bufferCapacity, inputLength);
		}

		for (size_t i = 0; i < inputLength; ++i)
		{
			output[i] = (char)input[i];
		}
	}
#endif

	struct NativeFunction
	{
		DEFINE_SEXY_ALLOCATORS_FOR_CLASS

		NativeCallEnvironment e;
		FN_NATIVE_CALL NativeCallback;
		rstdstring Archetype;
		rstdstring sourceFile;
		int lineNumber;
		bool declaredSomewhere = false;
		bool compiled = false;

		NativeFunction(IPublicScriptSystem& ss, const IFunction& f, CPU& cpu, void* context, cstr _sourceFile, int _lineNumber) :
			e(ss, f, cpu, context), sourceFile(_sourceFile), lineNumber(_lineNumber) {}
	};

	struct CommonSource
	{
		stdstring SexySourceCode;
		ISourceCode* Src;
		ISParserTree* Tree;
	};

	void Print(NativeCallEnvironment& e)
	{
		const char* pData;
		ReadInput(0, (void*&)pData, e);

		int len = 0;
		if (pData != NULL)
		{
			len = e.ss.RawPutString(pData);
		}
		WriteOutput(0, len, e);
	}

	typedef TSexyHashMapByStdString<NativeFunction*> TMapFQNToNativeCall;
	typedef TSexyList<INativeLib*> TNativeLibs;

	void CALLTYPE_C RouteToNative(VariantValue* registers, void* context)
	{
		UNUSED(registers);
		NativeFunction* nf = (NativeFunction*)context;
		nf->NativeCallback(nf->e);
	}

	static const char* NativeModuleSrc = ("_NativeModule_");

	void AppendNativeCallsAsAliases(IN const TMapFQNToNativeCall& nativeCalls, StringBuilder& sb)
	{
		int index = 1;
		for (auto i = nativeCalls.begin(); i != nativeCalls.end(); ++i)
		{
			cstr fqName = i->first.c_str();
			UNUSED(fqName);

			NativeFunction& nf = *i->second;

			if (!nf.declaredSomewhere)
			{
				nf.declaredSomewhere = true;

				NamespaceSplitter splitter(i->first.c_str());

				cstr body, publicName;
				if (!splitter.SplitTail(OUT body, OUT publicName))
				{
					char fullError[2048];
					SafeFormat(fullError, 2048, ("%s: Expecting fully qualified name A.B.C.D."), nf.Archetype.c_str());
					ParseException nativeError(Vec2i{ 0,0 }, Vec2i{ 0,0 }, NativeModuleSrc, fullError, (""), NULL);
					Throw(nativeError);
				}

				sb.AppendFormat("\n(function %s%d %s : (source \"%s\" %d))\n", publicName, index, nf.Archetype.c_str() + strlen(publicName), nf.sourceFile.c_str(), nf.lineNumber);
				sb.AppendFormat("(alias %s%d %s)\n", publicName, index, i->first.c_str());
			}

			index++;
		}
	}

	void InstallNativeCallNamespaces(IN const TMapFQNToNativeCall& nativeCalls, REF INamespaceBuilder& rootNS)
	{
		for (auto i = nativeCalls.begin(); i != nativeCalls.end(); ++i)
		{
			NativeFunction& nf = *i->second;
			NamespaceSplitter splitter(i->first.c_str());

			cstr body, publicName;
			if (!splitter.SplitTail(OUT body, OUT publicName))
			{
				char fullError[2048];
				SafeFormat(fullError, 2048, ("%s: Expecting fully qualified name A.B.C.D."), nf.Archetype.c_str());
				ParseException nativeError(Vec2i{ 0,0 }, Vec2i{ 0,0 }, NativeModuleSrc, fullError, (""), NULL);
				Throw(nativeError);
			}

			INamespaceBuilder& ns = rootNS.AddNamespace(body, ADDNAMESPACEFLAGS_CREATE_ROOTS);
			UNUSED(ns);
		}
	}

	void InstallRawReflections(TSexyStringMap<RawReflectionBinding*>& rawReflections, Rococo::VM::ICore& core)
	{
		struct ANON
		{
			static void CALLTYPE_C RouteToRawReflection(VariantValue* registers, void* context)
			{
				RawReflectionBinding& reflect = *(RawReflectionBinding*)context;
				auto* ss = reinterpret_cast<IPublicScriptSystem*>(registers[VM::REGISTER_D9].vPtrValue);
				auto* sInvocation = reinterpret_cast<const ISExpression*>(registers[VM::REGISTER_D10].vPtrValue);
				auto* lhsType = reinterpret_cast<const IStructure*>(registers[VM::REGISTER_D11].vPtrValue);
				auto* lhsValue = registers[VM::REGISTER_D12].vPtrValue;
				auto* rhsName = reinterpret_cast<cstr>(registers[VM::REGISTER_D13].vPtrValue);
				auto* rhsType = reinterpret_cast<const IStructure*>(registers[VM::REGISTER_D14].vPtrValue);
				auto* rhsValue = registers[VM::REGISTER_D15].vPtrValue;

				ReflectionArguments args
				{
					*sInvocation, *lhsType, lhsValue, rhsName, *rhsType, rhsValue, *ss
				};

				reflect.fnCall(reflect.context, args);
			}
		};

		int counter = 0;

		for (auto& i : rawReflections)
		{
			cstr functionName = i.first;
			auto* binding = i.second;

			char symbol[256];
			SafeFormat(symbol, "Reflect-C++: %s%d", functionName, counter++);

			binding->callbackId = core.RegisterCallback(ANON::RouteToRawReflection, binding, symbol);
		}
	}

	// This may well be one of the most CPU intensive functions where there are huge numbers of scripts that
	// need compiling per execution session. I guess having TMapFQNToNativeCall & f->TryResolveArguments() compiled once
	// globally would be a great optimization -> MAT

	void InstallNativeCalls(IN const TMapFQNToNativeCall& nativeCalls, REF INamespaceBuilder& rootNS, bool throwUnresolvedErrors)
	{
		for (auto i = nativeCalls.begin(); i != nativeCalls.end(); ++i)
		{
			NativeFunction& nf = *i->second;

			if (nf.compiled)
			{
				continue;
			}

			NamespaceSplitter splitter(i->first.c_str());

			cstr body, publicName;
			if (!splitter.SplitTail(OUT body, OUT publicName))
			{
				char fullError[2048];
				SafeFormat(fullError, "%s: Expecting fully qualified name A.B.C.D.", nf.Archetype.c_str());
				ParseException nativeError(Vec2i{ 0,0 }, Vec2i{ 0,0 }, NativeModuleSrc, fullError, (""), NULL);
				Throw(nativeError);
			}

			INamespaceBuilder& ns = *rootNS.FindSubspace(body);

			IFunctionBuilder* f = (IFunctionBuilder*)&nf.e.function;
			ns.Alias(publicName, *f);

			if (!f->TryResolveArguments())
			{
				if (throwUnresolvedErrors)
				{
					char fullError[2048];
					StackStringBuilder sb(fullError, sizeof(fullError));
					sb << nf.Archetype.c_str() << ": Could not resolve argument\n";
					sb << "Module: " << nf.e.function.Module().Name() << "\n";
					ParseException nativeError(Vec2i{ 0,0 }, Vec2i{ 0,0 }, NativeModuleSrc, fullError, (""), NULL);
					Throw(nativeError);
				}
				else
				{
					continue;
				}
			}

			ICodeBuilder& builder = f->Builder();

			try
			{
				builder.Begin();
				ID_API_CALLBACK idCallback = rootNS.Object().VirtualMachine().Core().RegisterCallback(RouteToNative, i->second, i->first.c_str());
				builder.Assembler().Append_Invoke(idCallback);
				builder.Assembler().Append_Pop(f->GetExtraPopBytes());
				builder.End();			
				builder.Assembler().Clear();
				nf.compiled = true;
			}
			catch (IException& e)
			{
				char fullError[2048];
				SafeFormat(fullError, 2048, ("%s: %s"), nf.Archetype.c_str(), e.Message());
				ParseException nativeError(Vec2i{ 0,0 }, Vec2i{ 0,0 }, NativeModuleSrc, fullError, (""), NULL);
				Throw(nativeError);
			}
		}
	}

	cstr GetArgTypeFromExpression(cr_sex s)
	{
		AssertCompound(s);
		AssertNotTooFewElements(s, 2);
		AssertNotTooManyElements(s, 3);

		if (s.NumberOfElements() == 3)
		{
			cr_sex sQualifier = GetAtomicArg(s, 0);
			cstr qualifier = sQualifier.c_str();
			if (AreEqual(qualifier, "const") || AreEqual(qualifier, "out") || AreEqual(qualifier, "ref"))
			{
				// Just dandy
			}
			else
			{
				Throw(sQualifier, "Unexpected qualifier in expression. Expecting one of const|out|ref");
			}
			return GetAtomicArg(s, 1).c_str();
		}
		else
		{
			return GetAtomicArg(s, 0).c_str();
		}
	}

	cstr GetArgNameFromExpression(cr_sex s)
	{
		AssertCompound(s);
		AssertNotTooFewElements(s, 2);
		AssertNotTooManyElements(s, 3);

		return GetAtomicArg(s, s.NumberOfElements() == 2 ? 1 : 2).c_str();
	}

	void CALLTYPE_C OnCallbackInvoked(VariantValue* registers, void* context)
	{
		UNUSED(registers);
		NativeFunction* nf = (NativeFunction*)context;
		nf->NativeCallback(nf->e);
	}

	void AddNativeCallViaTree(REF TMapFQNToNativeCall& nativeCalls, REF IModuleBuilder& module, REF IScriptSystem& ss, IN const INamespace& ns, IN FN_NATIVE_CALL callback, void* context, IN Sex::ISParserTree& tree, IN int nativeCallIndex, cstr sourceFile, int lineNumber, bool checkName, int popBytes, IN const NativeSecurityHandler* security, bool ignoreDuplicateNativeCalls)
	{
		cr_sex archetype = tree.Root();
		AssertCompound(archetype);
		if (archetype.NumberOfElements() == 1)
		{
			char fullError[512];
			SafeFormat(fullError, 512, "Element defined in %s had one element. Ensure that the native call spec is not encapsulated in parenthesis. %s line %d", ns.FullName()->Buffer, sourceFile, lineNumber);
			Throw(archetype, fullError);
		}

		AssertNotTooFewElements(archetype, 2);

		enum { MAX_ARGS_PER_NATIVE_CALL = 40 };
		AssertNotTooManyElements(archetype, MAX_ARGS_PER_NATIVE_CALL);

		cr_sex fnameArg = GetAtomicArg(archetype, 0);
		cstr publicName = fnameArg.c_str();

		TokenBuffer nativeName;
		StringPrint(nativeName, ("_%d_%s"), nativeCallIndex, publicName);

		int mapIndex = GetIndexOf(1, archetype, ("->"));
		if (mapIndex < 0)
		{
			char fullError[512];
			SafeFormat(fullError, 512, "Cannot find the mapping token -> in the archetype: %s. %s. %s line %d", ns.FullName()->Buffer, publicName, sourceFile, lineNumber);
			Throw(archetype, fullError);
		}

		if (checkName) AssertValidFunctionName(fnameArg);

		TokenBuffer fullyQualifiedName;
		StringPrint(fullyQualifiedName, ("%s.%s"), ns.FullName()->Buffer, publicName);

		auto fqn = nativeCalls.find(fullyQualifiedName.Text);
		if (fqn != nativeCalls.end())
		{
			if (ignoreDuplicateNativeCalls)
			{
				// BeginPartialCompilation has already registered this call; Clear() keeps nativeCalls and rebinds them into the new namespace tree
				return;
			}

			Throw(archetype, "%s: Duplicate native call name: %s. %s line %d", __func__, fullyQualifiedName.Text, sourceFile, lineNumber);
		}

		IFunctionBuilder& f = module.DeclareFunction(FunctionPrototype(nativeName, false), &archetype, popBytes);
		f.DeclareNative();

		char commentary[512];
		SafeFormat(commentary, "Src: %s #%d", sourceFile, lineNumber);
		f.SetCommentary(commentary);

		if (security) f.AddSecurity(*security);

		for (int i = mapIndex + 1; i < archetype.NumberOfElements(); ++i)
		{
			cr_sex outputDef = archetype.GetElement(i);
			cstr type = GetArgTypeFromExpression(outputDef);
			cstr name = GetArgNameFromExpression(outputDef);
			f.AddOutput(NameString::From(name), TypeString::From(type), (void*)&outputDef);
		}

		for (int i = 1; i < mapIndex; ++i)
		{
			cr_sex inputDef = archetype.GetElement(i);
			cstr type = GetArgTypeFromExpression(inputDef);
			cstr name = GetArgNameFromExpression(inputDef);
			f.AddInput(NameString::From(name), TypeString::From(type), (void*)&inputDef);
		}

		NativeFunction* nf = new NativeFunction(ss, f, ss.ProgramObject().VirtualMachine().Cpu(), context, sourceFile, lineNumber);
		nf->NativeCallback = callback;
		nf->Archetype = tree.Source().SourceStart();

		nativeCalls.insert(std::make_pair(rstdstring(fullyQualifiedName.Text), nf));
	}

	void AddNullFields(IStructureBuilder* s)
	{
		s->AddMember(NameString::From(("_typeInfo")), TypeString::From(("Pointer")));
		s->AddMember(NameString::From(("_refCount")), TypeString::From(("Int64")));
		s->AddMember(NameString::From(("_vTable1")), TypeString::From(("Pointer")));
	}

	const IStructure& GetTypeForSource(IProgramObject& po, cstr concreteType, cstr sourceFile)
	{
		for (int i = 0; i < po.ModuleCount(); ++i)
		{
			auto& m = po.GetModule(i);
			if (Eq(m.Name(), sourceFile))
			{
				auto* type = m.FindStructure(concreteType);
				if (!type)
				{
					Throw(0, "No object found for %s of \"%s\". Source found, but type unrecognized", concreteType, sourceFile);
				}
				return *type;
			}
		}

		if (Eq(sourceFile, "!Intrinsics!"))
		{
			auto* type = po.IntrinsicModule().FindStructure(concreteType);
			if (!type)
			{
				Throw(0, "No object found for %s of \"%s\". Source found, but type unrecognized", concreteType, sourceFile);
			}
			return *type;
		}

		Throw(0, "No universal object found for %s of \"%s\". Source not found", concreteType, sourceFile);
	}
}

namespace Rococo::Script
{
	WideFilePath hashDir;

	SCRIPTEXPORT_API void SetHashDirectory(crwstr _hashDir)
	{
		Format(hashDir, L"%s", _hashDir);
		IO::EndDirectoryWithSlash(hashDir.buf, WideFilePath::CAPACITY);
		IO::ToSysPath(hashDir.buf);
		IO::NormalizePath(hashDir);
	}

	class CScriptSystem : public IScriptSystem, private INativeSecurity, public IPutString, public ISTransformResolver
	{
	private:
		TMemoAllocator memoAllocator;
		AutoFree<IProgramObject> progObjProxy;
		Auto<ISParser> sexParserProxy;
		IScripts* scripts;
		ScriptCallbacks callbacks;

		IStructureBuilder* nativeInt32;
		IStructureBuilder* nativeInt64;
		IStructureBuilder* nativeFloat32;
		IStructureBuilder* nativeFloat64;
		IStructureBuilder* nativeBool;
		IStructureBuilder* nativePtr;

		int nativeCallIndex;

		TMapFQNToNativeCall nativeCalls;
		TNativeLibs nativeLibs;

		ID_API_CALLBACK jitId;
		ID_API_CALLBACK arrayPushId;
		ID_API_CALLBACK serializeId;

		WideFilePath srcEnvironment;
		WideFilePath nativeBinDirectory;

		TMapMethodToMember methodMap;

		typedef TSexyHashMap<const Sex::ISExpression*, Script::CClassExpression*> TSReflectMap;
		TSReflectMap sreflectMap;

		TSexyVector<Sex::ISExpressionProxy*> expressionProxies;

		struct CharSequence
		{
			TSexyVector<char> buffer;
		};

		TSexyVector<CharSequence> persistentStrings;

		AutoFree<ISexyPackagerSupervisor> packager;

		bool hasNullFunction = false;

		IPutString* putStringInterface;

		int64 scriptContext = 0;

		struct EnumType
		{
			HString origin;
			int lineNumber;
			SexyVarType underlyingType;
		};

		stringmap<EnumType> enumTypes;

		Sex::ISTransformResolver& Resolver()
		{
			return *this;
		}

		void CreateEnumType(const Rococo::Compiler::INamespace& ns, cstr origin, int lineNumber, cstr typeName, SexyVarType underlyingType) override
		{
			if (origin == nullptr)
			{
				origin = __FUNCTION__;
				lineNumber = __LINE__;
			}

			if (typeName == nullptr || *typeName == 0)
			{
				Throw(0, __FUNCTION__ ": null [typeName]");
			}

			enum { MAX_HANDLE_NAME_LEN = 63 };

			if (strlen(typeName) > MAX_HANDLE_NAME_LEN)
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] must be less than 64 characters in length", typeName);
			}

			if (!isupper(*typeName))
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] must start with a capital letter", typeName);
			}

			for (cstr p = typeName + 1; *p != 0; p++)
			{
				if (!IsAlphaNumeric(*p))
				{
					Throw(0, __FUNCTION__ ": [typeName=%s] must consist of alphanumerics", typeName);
				}
			}

			if (&ns == &PublicProgramObject().GetRootNamespace())
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] namespace was root, which is disallowed", typeName);
			}

			switch (underlyingType)
			{
			case SexyVarType_Int32:
			case SexyVarType_Int64:
				break;
			default:
				Throw(0, __FUNCTION__, ":[typeName: %s] only int32 and int64 supported for enum types", typeName);
			}

			char fqName[256];
			SafeFormat(fqName, "%s.%s", ns.FullName()->Buffer, typeName);
			enumTypes.insert(fqName, EnumType{ origin, lineNumber, underlyingType });
		}

		void AddEnumValues(const Rococo::Compiler::INamespace& ns, cstr enumType, const EnumBinding* bindings, size_t numberOfBindings) override
		{
			auto* e = ns.FindStructure(enumType);
			if (e == nullptr)
			{
				Throw(0, "Could not find %s in %s", enumType, ns.FullName()->Buffer);
			}

			auto& type = *static_cast<IStructureBuilder*>(const_cast<IStructure*>(e));

			auto* end = bindings + numberOfBindings;
			for (auto* b = bindings; b != end; b++)
			{
				type.AddEnum(b->name, b->value);
			}
		}

		struct HandleType
		{
			HString origin;
			int lineNumber;
		};

		stringmap<HandleType> handleTypes;

		void CreateHandleType(const Rococo::Compiler::INamespace& ns, cstr origin, int lineNumber, cstr typeName) override
		{
			if (origin == nullptr)
			{
				origin = __FUNCTION__;
				lineNumber = __LINE__;
			}

			if (typeName == nullptr || *typeName == 0)
			{
				Throw(0, __FUNCTION__ ": null [typeName]");
			}

			enum { MAX_HANDLE_NAME_LEN = 63 };

			if (strlen(typeName) > MAX_HANDLE_NAME_LEN)
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] must be less than 64 characters in length", typeName);
			}

			if (!isupper(*typeName))
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] must start with a capital letter", typeName);
			}

			for (cstr p = typeName+1; *p != 0; p++)
			{
				if (!IsAlphaNumeric(*p))
				{
					Throw(0, __FUNCTION__ ": [typeName=%s] must consist of alphanumerics", typeName);
				}
			}

			if (&ns == &PublicProgramObject().GetRootNamespace())
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] namespace was root, which is disallowed", typeName);
			}

			char fqName[256];
			SafeFormat(fqName, "%s.%s", ns.FullName()->Buffer, typeName);
			handleTypes.insert(fqName, HandleType{ origin, lineNumber });
		}

		struct RockType
		{
			HString origin;
			int lineNumber;
			size_t alignedSize;
		};

		stringmap<RockType> rockTypes;

		
		size_t /* aligned size */ CreateRockType(const Rococo::Compiler::INamespace& ns, cstr origin, int lineNumber, cstr typeName, size_t sizeOfNativeType) override
		{
			if (origin == nullptr)
			{
				origin = __FUNCTION__;
				lineNumber = __LINE__;
			}

			if (typeName == nullptr || *typeName == 0)
			{
				Throw(0, __FUNCTION__ ": null [typeName]");
			}

			enum { MAX_HANDLE_NAME_LEN = 63 };

			if (strlen(typeName) > MAX_HANDLE_NAME_LEN)
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] must be less than 64 characters in length. %s #%d", typeName, origin, lineNumber);
			}

			if (!isupper(*typeName))
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] must start with a capital letter. %s #%d", typeName, origin, lineNumber);
			}

			for (cstr p = typeName + 1; *p != 0; p++)
			{
				if (!IsAlphaNumeric(*p))
				{
					Throw(0, __FUNCTION__ ": [typeName=%s] must only consist of alphanumerics. %s #%d", typeName, origin, lineNumber);
				}
			}

			if (&ns == &PublicProgramObject().GetRootNamespace())
			{
				Throw(0, __FUNCTION__ ": [typeName=%s] namespace was root, which is disallowed. Pick a subspace. %s #%d", typeName, origin, lineNumber);
			}

			if (sizeOfNativeType >= 1_megabytes)
			{
				Throw(0, __FUNCTION__ ": [sizeOfNativeType] limited to 1 megabyte. %s #%d", origin, lineNumber);
			}

			// Round size upwards to the nearest multiple of 8 (sizeof int64)
			size_t alignedSize = (sizeOfNativeType + 7) & 0xFFFFFFF8;
			if (alignedSize == 0)
			{
				// Sexy types require a minimum size
				alignedSize = 8;
			}

			char fqName[256];
			SafeFormat(fqName, "%s.%s", ns.FullName()->Buffer, typeName);
			auto i = rockTypes.insert(fqName, RockType{ origin, lineNumber, alignedSize });
			if (!i.second)
			{
				const auto& rock = i.first->second;
				// Duplicate
				if (alignedSize != rock.alignedSize)
				{
					Throw(0, __FUNCTION__ ": Inconsistent rock definitions\n%s %d vs %s %d, with size %llu != size %llu\n", origin, lineNumber, rock.origin.c_str(), rock.lineNumber, alignedSize, rock.alignedSize);
				}
			}

			return alignedSize;
		}

		void RegisterEnums()
		{
			for (auto& e : enumTypes)
			{
				cstr fqNSandName = e.first;
				NamespaceSplitter splitter(fqNSandName);

				cstr ns, name;
				if (!splitter.SplitTail(OUT ns, OUT name))
				{
					Throw(0, __FUNCTION__ ": expected to be able to split %s", fqNSandName);
				}

				auto& nsRef = AddNativeNamespace(ns);
				RegisterEnumType(nsRef, name, e.second.origin, e.second.lineNumber, e.second.underlyingType);
			}

			enumTypes.clear();
		}

		void RegisterHandles()
		{
			for (auto& item : handleTypes)
			{
				cstr key = item.first;
				NamespaceSplitter splitter(key);

				cstr body, tail;
				if (!splitter.SplitTail(OUT body, OUT tail))
				{
					Throw(0, __FUNCTION__ ": expected to be able to split %s", key);
				}

				auto& ns = AddNativeNamespace(body);
				RegisterHandleType(ns, tail, item.second.origin, item.second.lineNumber);
			}

			handleTypes.clear();
		}

		void RegisterRocks()
		{
			for (auto& rock : rockTypes)
			{
				cstr fqNSandName = rock.first;
				NamespaceSplitter splitter(fqNSandName);

				cstr ns, name;
				if (!splitter.SplitTail(OUT ns, OUT name))
				{
					Throw(0, __FUNCTION__ ": expected to be able to split %s", fqNSandName);
				}

				auto& nsRef = AddNativeNamespace(ns);
				RegisterRockType(nsRef, name, rock.second.origin, rock.second.lineNumber, rock.second.alignedSize);
			}

			rockTypes.clear();
		}

		void RegisterEnumType(const Rococo::Compiler::INamespace& ns, cstr typeName, cstr origin, int lineNumber, SexyVarType underlyingType)
		{
			IStructureBuilder& sb = progObjProxy->IntrinsicModule().DeclareStrongType(typeName, underlyingType);
			auto& mutable_ns = const_cast<Rococo::Compiler::INamespace&>(ns);
			auto& nb = static_cast<Rococo::Compiler::INamespaceBuilder&>(mutable_ns);

			const void* errSrc;
			if (!Rococo::Compiler::TryResolveStruct(progObjProxy->Log(), sb, true, &errSrc))
			{
				Throw(*reinterpret_cast<const ISExpression*>(errSrc), "Error resolving handle %s. Check logs", typeName);
			}

			auto* currentAlias = nb.FindStructure(typeName);
			if (currentAlias == nullptr)
			{
				nb.Alias(typeName, sb);
				return;
			}

			if (currentAlias != &sb)
			{
				Throw(0, __FUNCTION__  ": %s (line %d): current alias for [%s] in namespace does not match the enum type", origin, lineNumber, typeName);
			}
		}

		void RegisterHandleType(const Rococo::Compiler::INamespace& ns, cstr typeName, cstr origin, int lineNumber)
		{
			IStructureBuilder& s = progObjProxy->AddHandleStruct(typeName, origin, lineNumber);
			auto& mutable_ns = const_cast<Rococo::Compiler::INamespace&>(ns);
			auto& nb = static_cast<Rococo::Compiler::INamespaceBuilder&>(mutable_ns);

			const void* errSrc;
			if (!Rococo::Compiler::TryResolveStruct(progObjProxy->Log(), s, true, &errSrc))
			{
				Throw(*reinterpret_cast<const ISExpression*>(errSrc), "Error resolving handle %s. Check logs", typeName);
			}

			auto* currentAlias = nb.FindStructure(typeName);
			if (currentAlias == nullptr)
			{
				nb.Alias(typeName, s);
				return;
			}

			if (currentAlias != &s)
			{
				Throw(0, __FUNCTION__  ": %s (line %d): current alias for [%s] in namespace does not match the newly created handle type", origin, lineNumber, typeName);
			}
		}

		void RegisterRockType(const Rococo::Compiler::INamespace& ns, cstr typeName, cstr origin, int lineNumber, size_t alignedSize)
		{
			IStructureBuilder& s = progObjProxy->AddRockStruct(typeName, origin, lineNumber, alignedSize);
			auto& mutable_ns = const_cast<Rococo::Compiler::INamespace&>(ns);
			auto& nb = static_cast<Rococo::Compiler::INamespaceBuilder&>(mutable_ns);

			const void* errSrc;
			if (!Rococo::Compiler::TryResolveStruct(progObjProxy->Log(), s, true, &errSrc))
			{
				Throw(*reinterpret_cast<const ISExpression*>(errSrc), "Error resolving rock %s. Check logs", typeName);
			}

			auto* currentAlias = nb.FindStructure(typeName);
			if (currentAlias == nullptr)
			{
				nb.Alias(typeName, s);
				return;
			}

			if (currentAlias != &s)
			{
				Throw(0, __FUNCTION__  ": %s (line %d): current alias for [%s] in namespace does not match the newly created rock type", origin, lineNumber, typeName);
			}
		}


		int64 GetScriptContext() const override
		{
			return scriptContext;
		}

		void SetScriptContext(int64 context) override
		{
			scriptContext = context;
		}

		void SetPutString(IPutString* putString) override
		{
			this->putStringInterface = putString == nullptr ? this : putString;
		}

		int PutString(const char* text) override
		{
			if (text == nullptr)
			{
				return 0;
			}

			int32 len = StringLength(text);
			ProgramObject().Log().Write(text);
			return len;
		}

		int RawPutString(const char* text) override
		{
			return putStringInterface->PutString(text);
		}

		void InstallNullFunction()
		{
			if (!hasNullFunction)
			{
				IFunctionBuilder& nullFunction = progObjProxy->IntrinsicModule().DeclareFunction(FunctionPrototype(("_nothing"), false), NULL);
				nullFunction.Builder().Begin();
				nullFunction.Builder().End();
				nullFunction.Builder().Assembler().Clear();
				hasNullFunction = true;
			}
		}

		IStructure* stringConstantStruct;

		IModuleBuilder& ReflectionModule()
		{
			return this->progObjProxy->GetModule((int) EModule::Reflection);
		}

		IModuleBuilder& ReflectionModule() const
		{
			return const_cast<CScriptSystem&>(*this).ReflectionModule();
		}

		IModule& SysTypeMemoModule()
		{
			return this->progObjProxy->GetModule(0);
		}

		IIOSystem& IOSystem()
		{
			if (!ioSystem) Throw(0, "IOSystem has not been initialized");
			return *ioSystem;
		}

		TSexyVector<HString> commandLineArgs;

		void SetCommandLine(int argc, char* argv[]) override
		{
			commandLineArgs.reserve(argc);
			for (int i = 0; i < argc; i++)
			{
				commandLineArgs.push_back(HString(argv[i]));
			}
		}

		cstr GetCommandLineArg(int i) override
		{
			if (i < 0 || i >= (int32) commandLineArgs.size())
			{
				return "";
			}
			else
			{
				return commandLineArgs[i];
			}
		}

		IMemberLife* GetListLifetimeManager() override
		{
			if (!listLifetimeManager)
			{
				listLifetimeManager = CreateListLifetimeManager(*this);
			}

			return listLifetimeManager;
		}

		IMemberLife* GetArrayLifetimeManager() override
		{
			if (!arrayLifetimeManager)
			{
				arrayLifetimeManager = CreateArrayLifetimeManager(*this);
			}

			return arrayLifetimeManager;
		}

		IMemberLife* GetMapLifetimeManager() override
		{
			if (!mapLifetimeManager)
			{
				mapLifetimeManager = CreateMapLifetimeManager(*this);
			}

			return mapLifetimeManager;
		}

		AutoFree<IMemberLifeSupervisor> listLifetimeManager = nullptr;
		AutoFree<IMemberLifeSupervisor> mapLifetimeManager = nullptr;
		AutoFree<IMemberLifeSupervisor> arrayLifetimeManager = nullptr;

		typedef TSexyHashMap<cstr, CStringConstant*> TReflectedStrings;
		TReflectedStrings reflectedStrings;

		typedef TSexyHashMap<const void*, stdstring> TSymbols;
		TSymbols symbols;

		typedef TSexyHashMap<void*, CReflectedClass*> TReflectedPointers;
		TReflectedPointers reflectedReflectedClassInstances;
		TReflectedPointers representations;

		CScriptSystemClass* reflectionRoot;

		ReflectionCallbacks reflectionCallbacks;
		ArrayCallbacks arrayCallbacks;
		ListCallbacks listCallbacks;
		MapCallbacks mapCallbacks;

		TMapNameToSTree& nativeSources;
		int nextId;

		TTransformMap mapExpressionToTransform;

		// nativeCalls survives Clear(), so a later BeginPartialCompilation must not try to register the same names again
		bool nativeCallsDeclared = false;

		bool usesSysIO;

		AutoFree<IIOSystem> ioSystem;

		// This is a volatile map, because namespaces can vanish each time code is cleared for rebuild
		TSexyHashMap<const INamespace*, NativeSecurityHandler*> nsToSecurityVolatile;

		// This is persistent, as it is keyed by persistent strings
		TSexyStringMap<NativeSecurityHandler*> nsToSecurity;

		int numberOfNativeSources = 4;

		IScriptSystemFactory& ssFactory;

		IScriptSystemHook* hook = nullptr;

		AutoFree<ISExpressionTransformationsSupervisor> transforms = CreateSTransformationsContainer();
	public:
		CScriptSystem(IScriptSystemFactory& _ssFactory, TMapNameToSTree& _nativeSources, const ProgramInitParameters& pip, ILog& _logger) :

			progObjProxy(CreateProgramObject_1_0_0_0(pip, _logger)), 
			nativeCallIndex(1), 
			stringConstantStruct(NULL),
			reflectionRoot(NULL), 
			nextId(0), 
			nativeSources(_nativeSources), 
			sexParserProxy(CreateSexParser_2_0(Memory::GetSexyAllocator())),
			packager(CreatePackager(*this)),
			usesSysIO(pip.addIO),
			ssFactory(_ssFactory),
			putStringInterface(this)
		{
			try
			{
				if (pip.NativeSourcePath != 0)
				{
					Format(srcEnvironment, L"%ls", pip.NativeSourcePath);
				}
				else if (*defaultNativeSourcePath != 0)
				{
					Format(srcEnvironment, L"%ls", defaultNativeSourcePath.buf);
				}
				else
				{
					OS::GetEnvVariable(srcEnvironment.buf, _MAX_PATH, L"SEXY_NATIVE_SRC_DIR");
				}

				IO::NormalizePath(srcEnvironment);
				IO::ToSysPath(srcEnvironment.buf);
				AddSlashToDirectory(srcEnvironment.buf);

				if (*defaultNativeBinPath != 0)
				{
					Format(nativeBinDirectory, L"%ls", defaultNativeBinPath.buf);
				}
				else if (pip.NativeBinPath == nullptr)
				{
					nativeBinDirectory = srcEnvironment;
				}
				else
				{
					Format(nativeBinDirectory, L"%ls", pip.NativeBinPath);
				}

				IO::EndDirectoryWithSlash(nativeBinDirectory.buf, WideFilePath::CAPACITY);
				IO::ToSysPath(nativeBinDirectory.buf);
				IO::NormalizePath(nativeBinDirectory);
			}
			catch (IException& innerEx)
			{
				char message[1024];
				SafeFormat(message, sizeof(message), "%hs:\nFailed to get sexy environment.\nUse Rococo::Script::SetDefaultNativeSourcePath(...) or ProgramInitParameters or environment variable SEXY_NATIVE_SRC_DIR", innerEx.Message());
				_logger.Write(message);
				Rococo::Throw(innerEx.ErrorCode(), "%s", message);
			}

			scripts = NewCScripts(*progObjProxy, *this);

			nativeInt32 = &progObjProxy->AddIntrinsicStruct("Int32", sizeof(int32), SexyVarType_Int32, NULL);
			nativeInt64 = &progObjProxy->AddIntrinsicStruct("Int64", sizeof(int64), SexyVarType_Int64, NULL);
			nativeFloat32 = &progObjProxy->AddIntrinsicStruct("Float32", sizeof(float32), SexyVarType_Float32, NULL);
			nativeFloat64 = &progObjProxy->AddIntrinsicStruct("Float64", sizeof(float64), SexyVarType_Float64, NULL);
			nativeBool = &progObjProxy->AddIntrinsicStruct("Bool", sizeof(int32), SexyVarType_Bool, NULL);
			nativePtr = &progObjProxy->AddIntrinsicStruct("Pointer", sizeof(size_t), SexyVarType_Pointer, NULL);

			try
			{
				AddCommonSource("Sys.Type.Strings.sxy"); // Module 0 -> This comes first, as module 0 is directly used to get a concrete class for string literals
				AddCommonSource("Sys.Type.sxy"); // Module 1
				AddCommonSource("Sys.Maths.sxy"); // Module 2			
				AddCommonSource("Sys.Reflection.sxy"); // Module 3

				if (pip.addIO)
				{
					AddCommonSource("Sys.IO.sxy"); // Module 4
					numberOfNativeSources++;
				}

				auto* construction = ssFactory.GetSSConstruction();
				if (!construction)
				{
#ifdef _WIN32
					// bool useDebug = pip.useDebugLibs;
					bool useDebug = false; // Disabled for now, as we are changing how DLLs are generated and where they are located (via sharpmake)
#else
					bool useDebug = false; // APPLE build script doesn't generate debug extension, so just use whatever files have been built
#endif

					AddNativeLibrary(useDebug ? "sexy.nativelib.reflection.debug" : "sexy.nativelib.reflection");
					AddNativeLibrary(useDebug ? "sexy.nativelib.maths.debug" : "sexy.nativelib.maths");

					if (pip.addCoroutineLib)
					{
						AddNativeLibrary(useDebug ? "sexy.nativelib.coroutines.debug" : "sexy.nativelib.coroutines");
					}
				}
				else
				{
					for (size_t i = 0;; i++)
					{
						cstr nativeName = construction->GetNativeLibName(i, pip.useDebugLibs);
						if (!nativeName)
						{
							break;
						}
						AddNativeLibrary(nativeName);
					}
				}
			}
			catch (ParseException& ex)
			{
				char msg[2048];
				SafeFormat(msg, "Sexy: Error reading native files %ls\n", srcEnvironment.buf);
				_logger.Write(msg);

				SafeFormat(msg, "%s: %s (%d,%d) to (%d,%d)\n", ex.Message(), ex.Name(), ex.Start().x, ex.Start().y, ex.End().x, ex.End().y);
				_logger.Write(msg);

				Delete(scripts);
				throw;
			}
			catch (IException& ex)
			{
				char msg[2048];
				SafeFormat(msg, sizeof(msg), "Sexy: Error reading native files: %s\nExpecting them in %ls\n", ex.Message(), srcEnvironment.buf);
				_logger.Write(msg);
				Delete(scripts);
				throw;
			}

			auto& core = progObjProxy->VirtualMachine().Core();

			jitId = core.RegisterCallback(Compile_JIT, this, "Compile_JIT");

			RegisterReflectionCallbacks(reflectionCallbacks, core, *this);
			RegisterArrays(arrayCallbacks, core, *this);
			RegisterLists(listCallbacks, core, *this);
			RegisterMaps(mapCallbacks, core, *this);
			RegisterMiscAPI(callbacks, core, *this);

			callbacks.idTestD4neqD5_retBoolD7 = core.RegisterCallback(OnInvokeTestD4neqD5_retBoolD7, &ProgramObject().VirtualMachine(), "TestD4neqD5_retBoolD7");
			methodMap[("Capacity")] = ("_elementCapacity");
			methodMap[("Length")] = ("_length");
			serializeId = core.RegisterCallback(OnInvokeSerialize, this, "serialize");
		}

		TSexyVector<Sex::ISExpressionProxy*>& SProxies()
		{
			return expressionProxies;
		}

		void AddCompilationHook(IScriptSystemHook* hook) override
		{
			this->hook = hook;
		}

		ISExpressionBuilder* CreateMacroTransform(cr_sex src) override
		{
			//IExpressionTransform& transform = src.TransformThis();
			// return &transform.Root();
					
			auto i = mapExpressionToTransform.find(&src);
			if (i != mapExpressionToTransform.end())
			{
				return &i->second.transform->Root();
			}
			else
			{
				TransformData td;
				IExpressionTransform& transform =  src.TransformThis(*transforms);
				td.transform = &transform;
				mapExpressionToTransform[&src] = td;
				return &td.transform->Root();
			}
		}

		ISExpressionBuilder* CreateMacroTransformClonedFromParent(cr_sex sChild) override
		{
			auto* pParent = sChild.Parent();
			if (pParent == nullptr)
			{
				Throw(sChild, "%s: expression has no parent", __ROCOCO_FUNCTION__);
			}

			cr_sex sParent = *pParent;

			const ISExpression* sTParent = GetTransform(sParent);
			if (!sTParent)
			{
				ISExpressionBuilder* sParentTransform = CreateMacroTransform(sParent);

				for (int i = 0; i < sParent.NumberOfElements(); ++i)
				{
					auto& sElement = sParent[i];

					const ISExpression* sTElement = GetTransform(sElement);
					if (sTElement)
					{
						sParentTransform->AddRef(*sTElement);
					}
					else
					{
						sParentTransform->AddRef(sElement);
					}
				}

				return sParentTransform;
			}

			return (ISExpressionBuilder*)sTParent;
		}

		const ISExpression* GetTransform(cr_sex src) override
		{
			auto i = mapExpressionToTransform.find(&src);
			return i == mapExpressionToTransform.end() ? nullptr : &i->second.transform->Root();
		}

		cr_sex Resolve(cr_sex src) const override
		{
			auto i = mapExpressionToTransform.find(&src);
			return i == mapExpressionToTransform.end() ? src : i->second.transform->Root();
		}

		bool IsALockedResolver() const override
		{
			return true;
		}

		const ScriptCallbacks& GetScriptCallbacks() override
		{
			return callbacks;
		}

		~CScriptSystem();

		const IStructure& GetTypeForSource(cstr concreteType, cstr sourceFile)
		{
			return ::GetTypeForSource(*progObjProxy, concreteType, sourceFile);
		}

		ObjectStub* CreateScriptObject(cstr instanceType, cstr instanceSource) override
		{
			if (StartsWith(instanceType, "_Null"))
			{
				InterfacePointer ip = GetUniversalNullObject(instanceType, instanceSource);
				return InterfaceToInstance(ip);
			}

			const IStructure& type = GetTypeForSource(instanceType, instanceSource);

			int allocSize = type.SizeOfStruct();

			auto& allocator = progObjProxy->GetDefaultObjectAllocator();

			auto* object = (ObjectStub*) allocator.AllocateObject(allocSize);
			memset(object, 0, allocSize);

			object->Desc = (ObjectDesc*)type.GetVirtualTable(0);
			object->refCount = 1;

			int nInterfaces = type.InterfaceCount();
			for (int i = 0; i < nInterfaces; ++i)
			{
				object->pVTables[i] = (VirtualTable*)type.GetVirtualTable(i + 1);
			}

			return object;
		}

		ObjectStub* CreateScriptObjectDirect(size_t sizeofObject, const IStructure& compilersView) override
		{
			int allocSize = compilersView.SizeOfStruct();
			if (allocSize > sizeofObject)
			{
				Throw(0, "%s: the supplied size of %llu bytes was insufficient to allocate objects of type %s", __ROCOCO_FUNCTION__, sizeofObject, GetFriendlyName(compilersView));
			}

			auto& allocator = progObjProxy->GetDefaultObjectAllocator();

			auto* object = (ObjectStub*)allocator.AllocateObject(sizeofObject);
			memset(object, 0, sizeofObject);

			object->Desc = (ObjectDesc*)compilersView.GetVirtualTable(0);
			object->refCount = 1;

			int nInterfaces = compilersView.InterfaceCount();
			for (int i = 0; i < nInterfaces; ++i)
			{
				object->pVTables[i] = (VirtualTable*)compilersView.GetVirtualTable(i + 1);
			}

			return object;
		}

		ArrayImage* CreateArrayImage(const IStructure& elementType) override
		{
			return Rococo::Script::CreateArrayImage(*this, elementType, 0);
		}

		MapImage* CreateMapImage(const IStructure& keyType, const IStructure& valueType) override
		{
			return Rococo::Script::CreateMapImage(*this, keyType, valueType);
		}

		ListImage* CreateListImage(const IStructure& valueType) override
		{
			return Rococo::Script::CreateListImage(*this, valueType);
		}

		uint8* AppendListNode(ListImage& image) override
		{
			return Rococo::Script::AppendListNode(*this, image);
		}

		InterfacePointer GetUniversalNullObject(cstr instanceType, cstr instanceSource) override
		{
			if (!StartsWith(instanceType, "_Null"))
			{
				Throw(0, "No universal object found for %s of \"%s\". instance type was not a universal null object", instanceType, instanceSource);
			}

			const IStructure& type = GetTypeForSource(instanceType, instanceSource);
			if (type.InterfaceCount() < 1)
			{
				Throw(0, "No universal object found for %s of \"%s\". Interface count was zero", instanceType, instanceSource);
			}
			ObjectStub* stub = type.GetInterface(0).UniversalNullInstance();
			return stub->pVTables;
		}

		void RegisterPackage(IPackage* package) override
		{
			packager->RegisterNamespacesInPackage(package);
		}

		void LoadSubpackages(cstr namespaceFilter, cstr packageName) override
		{
			packager->LoadSubpackages(namespaceFilter, packageName);
		}

		ID_API_CALLBACK GetIdSerializeCallback() const override
		{
			return serializeId;
		}

		IStringPool* stringPool = nullptr;

		IStringPool& StringPool()
		{
			return *stringPool;
		}

		const IStructure* GetStringBuilderType() const override
		{
			return stringPool->FastStringBuilderType();
		}

		cstr GetPersistentString(cstr text, int textLength = -1) override
		{
			if (textLength < 0) textLength = StringLength(text);

			CharSequence cs;
			cs.buffer.resize((size_t)(textLength + 1));
			memcpy_s(cs.buffer.data(), cs.buffer.size(), text, textLength);
			cs.buffer[textLength] = 0;

			persistentStrings.push_back(cs);

			return persistentStrings.back().buffer.data();
		}

		typedef TSexyHashMapByStdString<MethodInfo> TMapNameToMethod;
		typedef TSexyHashMap<const Rococo::Compiler::IStructure*, TMapNameToMethod> TMapTypeToMethodMap;
		TMapTypeToMethodMap typeToMethodMap;

		TMapTypeToMethodMap::iterator CacheAllMethods(const Rococo::Compiler::IStructure& concreteClassType)
		{
			TMapNameToMethod nameToMethod;
			auto& module = concreteClassType.Module();

			for (int j = 0; j < module.FunctionCount(); j++)
			{
				auto& f = module.GetFunction(j);
				auto* ftype = f.GetType();
				if (ftype == &concreteClassType)
				{
					NamespaceSplitter splitter(f.Name());
					cstr instance, method;
					splitter.SplitTail(instance, method);

					if (AreEqual(method, "Construct") || AreEqual(method, "Destruct"))
					{
						// do not allow cache these methods
					}
					else
					{
						ptrdiff_t offset;

						int index = GetInterfaceImplementingMethod(concreteClassType, method);
						if (index < 0)
						{				
							// method does not contribute to an implementation of an interface. so use instance
							offset = 0;
						}
						else
						{
							offset = ObjectStub::BYTECOUNT_INSTANCE_TO_INTERFACE0 + sizeof(VirtualTable*) * index;
						}

						nameToMethod[method] = MethodInfo{ &f, offset };
					}
				}
			}

			return typeToMethodMap.insert(std::make_pair(&concreteClassType, nameToMethod)).first;
		}

		const MethodInfo GetMethodByName(cstr methodName, const Rococo::Compiler::IStructure& concreteClassType) override
		{
			auto i = typeToMethodMap.find(&concreteClassType);
			if (i == typeToMethodMap.end())
			{
				i = CacheAllMethods(concreteClassType);
			}

			auto& nameToMethod = i->second;
			auto k = nameToMethod.find(methodName);
			return k != nameToMethod.end() ? k->second : MethodInfo{ nullptr,0 };
		}

		virtual CReflectedClass* GetRepresentation(void* pSourceInstance) override
		{
			auto i = representations.find(pSourceInstance);
			return (i != representations.end()) ? i->second : NULL;
		}

		virtual CReflectedClass* Represent(const Rococo::Compiler::IStructure& st, void* pSourceInstance) override
		{
			auto i = representations.find(pSourceInstance);
			if (i == representations.end())
			{
				if (st.InterfaceCount() != 1)
				{
					LogError(progObjProxy->Log(), ("The structure '%s' must implement one and only one interface to reflect a native object"), st.Name());
					return NULL;
				}

				if (IsNullType(st))
				{
					LogError(progObjProxy->Log(), ("Null structures, including '%s', cannot be used to reflect a native object"), st.Name());
					return NULL;
				}

				CReflectedClass* rep = (CReflectedClass*)AlignedMalloc(sizeof(size_t), sizeof(CReflectedClass));
				rep->context = pSourceInstance;
				rep->header.Desc = (ObjectDesc*)st.GetVirtualTable(0);
				rep->header.refCount = ObjectStub::NO_REF_COUNT;
				rep->header.pVTables[0] = (VirtualTable*) st.GetVirtualTable(1);

				i = representations.insert(std::make_pair(pSourceInstance, rep)).first;
			}

			return i->second;
		}

		void CancelRepresentation(void* pSourceInstance) override
		{
			auto i = representations.find(pSourceInstance);
			if (i != representations.end())
			{
				CReflectedClass* rep = i->second;
				AlignedFree(rep);
				representations.erase(i);
			}
		}

		void EnumRepresentations(IRepresentationEnumeratorCallback& callback) override
		{
			for (auto i = representations.begin(); i != representations.end();)
			{
				ENUM_REPRESENT result = callback.OnRepresentation(i->second);
				if (result == ENUM_REPRESENT_BREAK)
				{
					return;
				}
				else if (result == ENUM_REPRESENT_CONTINUE)
				{
					++i;
				}
				else // delete
				{
					AlignedFree(i->second);
					i = representations.erase(i);
				}
			}
		}

		// The last bytecode id that ValidateNativeDispatchShape accepted, so repeated callbacks to one closure skip the function search
		ID_BYTECODE lastValidNativeDispatchId = 0;
		bool hasValidNativeDispatchId = false;

		// DispatchToSexyClosure pushes {byteCodeId, parentSF} then pArgBuffer, and the callee finds parentSF just below its last argument (see CodeBuilder::AssignClosureParentSFtoD6).
		// That layout is right only for no outputs and either no inputs or one pointer-sized input (an interface, a struct reference or a Pointer), so refuse anything else
		void ValidateNativeDispatchShape(const ArchetypeCallback& target)
		{
			if (hasValidNativeDispatchId && lastValidNativeDispatchId == target.byteCodeId)
			{
				return;
			}

			const IFunction* f = GetFunctionFromBytecode(ProgramObject(), target.byteCodeId);
			if (f == nullptr)
			{
				Throw(0, "DispatchToSexyClosure: no function or closure has bytecode id %lld", (int64) target.byteCodeId);
			}

			if (f->NumberOfOutputs() != 0)
			{
				Throw(0, "DispatchToSexyClosure: %s has %d output(s). Native dispatch supports only archetypes with no outputs", f->Name(), f->NumberOfOutputs());
			}

			if (f->NumberOfInputs() > 1)
			{
				Throw(0, "DispatchToSexyClosure: %s has %d inputs. Native dispatch supports at most one input, passed as the argument pointer", f->Name(), f->NumberOfInputs());
			}

			if (f->NumberOfInputs() == 1)
			{
				SexyVarType inputType = f->GetArgumentType(0).VarType();
				if (inputType != SexyVarType_Derivative && inputType != SexyVarType_Pointer)
				{
					Throw(0, "DispatchToSexyClosure: the input of %s is a %s. Native dispatch supports only an interface, struct reference or Pointer input", f->Name(), GetFriendlyName(f->GetArgumentType(0)));
				}
			}

			lastValidNativeDispatchId = target.byteCodeId;
			hasValidNativeDispatchId = true;
		}

		void DispatchToSexyClosure(void* pArgBuffer, const ArchetypeCallback& target) override
		{
			ValidateNativeDispatchShape(target);

			VM::IVirtualMachine& vm(ProgramObject().VirtualMachine());
			VM::CPU& cpu(vm.Cpu());
			VM::IProgramMemory& program(ProgramObject().ProgramMemory());

			const uint8* context = cpu.SF();
			const uint8 *returnAddress = cpu.PC();
			const uint8* sp = cpu.SP();

			cpu.Push(target);
			cpu.Push(pArgBuffer);

			cpu.SetPC(cpu.ProgramStart);

			auto targetOffset = program.GetFunctionAddress(target.byteCodeId);
			auto targetAddress = cpu.ProgramStart + targetOffset;

			cpu.D[5].uint8PtrValue = targetAddress;

			VM::ExecutionFlags currentFlags;
			vm.GetLastFlags(currentFlags);

			VM::ExecutionFlags flags{ currentFlags.ThrowToQuit, true, true };
			EXECUTERESULT er = vm.Execute(flags, nullptr);

			if (er == EXECUTERESULT_TERMINATED)
			{
				vm.SetStatus(EXECUTERESULT_RUNNING);

				cpu.SetPC(returnAddress);
				cpu.SetSF(context);
				cpu.D[VM::REGISTER_SP].uint8PtrValue = (uint8*)sp;
			}
			else
			{
				Throw(0, "Callback terminated prematurely");
			}
		}

		bool ValidateMemory() override
		{
			return true;
		}

		void SetGlobalVariablesToDefaults() override
		{
			auto& vm = progObjProxy->VirtualMachine();
			scripts->SetGlobalVariablesToDefaults(vm);
		}

		virtual int NextID() override
		{
			return nextId++;
		}

		void ThrowFromNativeCodeF(int32 errorCode, cstr format, ...) override
		{
			va_list ap;
			va_start(ap, format);
			scripts->ExceptionLogic().ThrowFromNativeCode(errorCode, format, ap);
		}

		void* AlignedMalloc(int32 alignment, int32 capacity) override
		{
			return Rococo::Memory::AlignedAlloc(capacity, alignment, Rococo::Memory::AllocateSexyMemory);
		}

		void AlignedFree(void* alignedData) override
		{
			return Rococo::Memory::AlignedFree(alignedData, Rococo::Memory::FreeSexyUnknownMemory);
		}

		const void* GetMethodMap() override
		{
			return &methodMap;
		}

		ID_API_CALLBACK JITCallbackId() const
		{
			return jitId;
		}

		const ReflectionCallbacks& GetReflectionCallbacks() const
		{
			return reflectionCallbacks;
		}

		const ArrayCallbacks& GetArrayCallbacks() const
		{
			return arrayCallbacks;
		}

		const ListCallbacks& GetListCallbacks() const
		{
			return listCallbacks;
		}

		const MapCallbacks& GetMapCallbacks() const
		{
			return mapCallbacks;
		}

		virtual CReflectedClass* GetReflectedClass(void* ptr) override
		{
			auto i = reflectedReflectedClassInstances.find(ptr);
			return i != reflectedReflectedClassInstances.end() ? i->second : NULL;
		}

		IStructure* GetClassFromModuleElseLog(IModuleBuilder& module, cstr className)
		{
			IStructure *s = module.FindStructure(className);
			if (s == NULL)
			{
				TokenBuffer token;
				StringPrint(token, ("Cannot find %s in module %s"), className, module.Name());
				progObjProxy->Log().Write(token);
				return NULL;
			}
			return s;
		}

		CReflectedClass* CreateReflectionClass(cstr className, void* context) override
		{
			IStructure* s = GetClassFromModuleElseLog(ReflectionModule(), className);

			if (s->SizeOfStruct() != sizeof(CReflectedClass))
			{
				TokenBuffer token;
				StringPrint(token, ("%s in reflection module is not equivalent to CReflectedClass"), className);
				progObjProxy->Log().Write(token);
				return NULL;
			}

			CReflectedClass* instance = (CReflectedClass*)DynamicCreateClass(*s, 0);
			reflectedReflectedClassInstances.insert(std::make_pair(context, instance));
			instance->context = context;
			return instance;
		}

		bool ConstructExpressionBuilder(CClassExpressionBuilder& builderContainer, Rococo::Sex::ISExpressionBuilder* builder) override
		{
			IStructure* s = GetClassFromModuleElseLog(ReflectionModule(), "ExpressionBuilder");
			if (s == NULL)
			{
				return false;
			}
			else
			{
				builderContainer.BuilderPtr = builder;
				builderContainer.Header.refCount = ObjectStub::NO_REF_COUNT;
				builderContainer.Header.Desc = (ObjectDesc*)s->GetVirtualTable(0);
				builderContainer.Header.pVTables[0] = (VirtualTable*) s->GetVirtualTable(1);
				return true;
			}
		}

		void* DynamicCreateClass(const IStructure& s, int interfaceIndex)
		{
			if (interfaceIndex != 0)
			{
				Rococo::Throw(0, "This function was only ever tested with interfaceIndex of 0");
			}

			int nBytes = s.SizeOfStruct();
			if (nBytes <= 0)
			{
				Rococo::Throw(0, "The structure size was not postive");
			}

			ObjectStub* instance = (ObjectStub*) new char[nBytes];

			if (s.Prototype().IsClass)
			{
				instance->Desc = (ObjectDesc*)s.GetVirtualTable(0);
				instance->refCount = ObjectStub::NO_REF_COUNT;

				for (int i = 0; i < s.InterfaceCount(); ++i)
				{
					instance->pVTables[i] = (VirtualTable*)s.GetVirtualTable(i + 1);
				}
			}

			return instance;
		}

		void FreeDynamicClass(ObjectStub* header)
		{
			if (header)
			{
				delete[](char*) header;
			}
		}

		mutable IStructure* expressStruct = nullptr;

		const IStructure* GetExpressionType() const
		{
			if (expressStruct == nullptr)
			{
				IModuleBuilder& reflectionModule = ReflectionModule();
				expressStruct = reflectionModule.FindStructure(("Expression"));

				if (expressStruct == nullptr)
				{
					Rococo::Throw(0, "Could not find class [Expression] in module Sys.Reflection.sxy");
				}
			}

			return expressStruct;
		}

		mutable IStructure* expressBuilderStruct = nullptr;

		const IStructure* GetExpressionBuilderType() const
		{
			if (expressBuilderStruct == nullptr)
			{
				IModuleBuilder& reflectionModule = ReflectionModule();
				expressBuilderStruct = reflectionModule.FindStructure(("ExpressionBuilder"));
			}

			return expressBuilderStruct;
		}

		CClassExpression* CreateReflection(cr_sex s)
		{
			if (expressStruct == nullptr)
			{
				IModuleBuilder& reflectionModule = ReflectionModule();
				expressStruct = reflectionModule.FindStructure(("Expression"));

				if (expressStruct == NULL)
				{
					Rococo::Throw(0, ("Cannot find 'Expression' in the reflection module"));
				}
			}

			CClassExpression* express = (CClassExpression*)DynamicCreateClass(*expressStruct, 0);
			express->ExpressionPtr = (Rococo::Sex::ISExpression*) &s;
			return express;
		}

		const CClassExpression* GetExpressionReflection(cr_sex s) override
		{
			auto i = sreflectMap.find(&s);
			if (i == sreflectMap.end())
			{
				CClassExpression* pReflection = CreateReflection(s);
				sreflectMap.insert(std::make_pair(&s, pReflection));
				return pReflection;
			}
			else
			{
				return i->second;
			}
		}

		CStringConstant* ReflectImmutableStringPointer(const char* const s, int stringLength) override
		{
			if (stringLength < 0) stringLength = StringLength(s);

			auto i = reflectedStrings.find(s);
			if (i == reflectedStrings.end())
			{
				const IStructure& stringConstantStruct = *SysTypeMemoModule().FindStructure(("StringConstant"));

#ifdef _DEBUG
				if (sizeof(CStringConstant) != stringConstantStruct.SizeOfStruct())
				{
					Throw(0, "sizeof(CStringConstant) != stringConstantStruct.SizeOfStruct() -> internal compiler error");
				}
#endif
				CStringConstant* pSC = (CStringConstant*)DynamicCreateClass(stringConstantStruct, 0);
				pSC->pointer = s;
				pSC->length = stringLength;
				pSC->srcExpression = NULL;
				reflectedStrings.insert(std::make_pair(s, pSC));
				return pSC;
			}
			else
			{
				return i->second;
			}
		}

		FastStringBuilder* CreateAndPopulateFastStringBuilder(const fstring& text, int32 capacity)
		{
			if (!stringPool)
			{
				Throw(0, "%s: No string pool", __ROCOCO_FUNCTION__);
			}

			if (capacity < 1 || capacity > 1024_megabytes)
			{
				Throw(0, "CreateAndPopulateFastStringBuilder: capacity must be greater than zero and less than 1 gigabyte. %d was specified", capacity);
			}

			if (text.length >= capacity || text.length < 0)
			{
				Throw(0, "CreateAndPopulateFastStringBuilder(..., %d,%d): must range from 0 to capacity - 1", text.length, capacity);
			}

			// Host builders keep their historic behaviour: the pooled sizes (64, 260 and 1024) are fixed, other capacities are expandable
			bool isExpandable = capacity != 64 && capacity != 260 && capacity != 1024;
			auto* sb = stringPool->CreateAndInitFields(capacity, isExpandable);
			memcpy_s(sb->buffer, sb->capacity, text, text.length);
			sb->buffer[text.length] = 0;
			sb->length = text.length;
			return sb;
		}

		CStringConstant* ReflectTransientStringByDuplication(cstr source, int32 stringLength = -1) override
		{
			if (source == nullptr)
			{
				const IStructure& stringConstantStruct = *SysTypeMemoModule().FindStructure(("StringConstant"));

				CStringConstant* pSC = (CStringConstant*)DynamicCreateClass(stringConstantStruct, 0);
				pSC->pointer = nullptr;
				pSC->length = 0;
				pSC->srcExpression = NULL;
				return pSC;
			}
			cstr persistentString = GetPersistentString(source, stringLength);
			return ReflectImmutableStringPointer(persistentString, stringLength);
		}

		CScriptSystemClass* GetScriptSystemClass() override
		{
			if (reflectionRoot == NULL)
			{
				const IStructure& classStruct = *ReflectionModule().FindStructure(("ScriptSystem"));
				reflectionRoot = (CScriptSystemClass*)DynamicCreateClass(classStruct, 0);
			}

			return reflectionRoot;
		}

		IProgramObject& ProgramObject() override
		{
			return  *progObjProxy;
		}

		IPublicProgramObject& PublicProgramObject() override
		{
			return *progObjProxy;
		}

		Sex::ISParser& SParser() override
		{
			return sexParserProxy();
		}

		IModule* AddTree(ISParserTree& tree) override
		{
			CScript* m = scripts->CreateModule(tree);
			return &m->ProgramModule();
		}

	    void ReleaseTree(Sex::ISParserTree* tree) override
		{
			scripts->ReleaseModule(*tree);
		}

		void DefinePrimitives(INamespaceBuilder& sysTypes)
		{
			sysTypes.Alias(("Int32"), *nativeInt32);
			sysTypes.Alias(("Int64"), *nativeInt64);
			sysTypes.Alias(("Float32"), *nativeFloat32);
			sysTypes.Alias(("Float64"), *nativeFloat64);
			sysTypes.Alias(("Bool"), *nativeBool);
			sysTypes.Alias(("Pointer"), *nativePtr);

			AddNativeCall(sysTypes, Print, NULL, "NativePrint (Sys.Type.Pointer s) -> (Int32 charCount)", __FILE__, __LINE__, false, 0);
		}

		const INamespace& AddNativeNamespace(cstr name) override
		{
			return progObjProxy->GetRootNamespace().AddNamespace(name, Compiler::ADDNAMESPACEFLAGS_CREATE_ROOTS);
		}

		void DefineSysNative(const INamespace& sysNative)
		{
			Rococo::Script::DefineSysNative(sysNative, *this, stringPool, memoAllocator);
			AddNativeCall(sysNative, CScriptSystem::_PublishAPI, this, "PublishAPI ->", __FILE__, __LINE__, false, 0);
		}

		static void _PublishAPI(NativeCallEnvironment& nce)
		{
			CScriptSystem* ss = (CScriptSystem*) nce.context;
			ss->PublishAPI(nce);
		}

		void PublishAPI(NativeCallEnvironment& nce)
		{
			auto& nsRoot = progObjProxy->GetRootNamespace();

			AutoFree<IDynamicStringBuilder> sbc ( CreateDynamicStringBuilder(65536) );

			auto& sb = sbc->Builder();

			sb << "<html<body>";
			sb << "<h1>Sexy API</h1>";
			sb << "<p>Documentation was automatically generated by a call to (Sys.Publish API) on ";

			char theTime[26];
			Time::GetTimestamp(theTime);
	
			sb.AppendFormat("%s", theTime + 4);
			sb << "<p><table>";

			for (int i = 0; i < nsRoot.ChildCount(); ++i)
			{
				auto& nsc = nsRoot.GetChild(i);
				sb.AppendFormat("<tr><td><a href=\"%s.html\"><b>%s</b></a></td></tr>", nsc.FullName()->Buffer, nsc.FullName()->Buffer);
			}

			sb << "</table></body></html>";

			Rococo::IO::EnsureUserDocumentFolderExists(L"sexydoc");
			Rococo::IO::SaveAsciiTextFile(IO::TargetDirectory_UserDocuments, L"sexydoc\\index.html", *sbc->Builder());

			for (int i = 0; i < nsRoot.ChildCount(); ++i)
			{
				Publish_NS_API(nsRoot.GetChild(i), nce, 1);
			}
		}

		void Publish_NS_API(const INamespace& ns, NativeCallEnvironment& nce, int depth)
		{
			AutoFree<IDynamicStringBuilder> sbc ( CreateDynamicStringBuilder(65536) );
			sbc->Builder() << "<html><style>" <<
				"ul { font-family: \"Courier New\"; }" <<
				".factory { color:blue; font-weight: bold; } " <<
				".interface { color:green; font-weight: bold; }" <<
				".struct { color:darkblue; font-weight: bold; }" <<
				".function { color:red; font-weight: bold; }" <<
				"</style><body>";

			auto& sb = sbc->Builder();

			struct : ICallback<const IFunction, cstr>
			{
				StringBuilder* sb;
				const INamespace* ns;
				CALLBACK_CONTROL operator()(const IFunction& f, cstr name) override
				{
					if (strstr(ns->FullName()->Buffer, "Native") == 0 && name[0] != '_')
					{
						sb->AppendFormat("<li><span class=\"function\">function</span> %s.%s\n", ns->FullName()->Buffer, name);
						int nInputs = f.NumberOfInputs();
						int nOutputs = f.NumberOfOutputs();
						int nArgs = nInputs + nOutputs;

						UNUSED(nArgs);

						for (int i = 0; i < nInputs; i++)
						{
							cstr argName = f.GetArgName(i + nOutputs);
							auto& argType = f.GetArgumentType(i + nOutputs);

							sb->AppendFormat(" (<span class=\"struct\">%s</span> %s)", GetFriendlyName(argType), argName);
						}

						if (nOutputs > 0)
						{
							*sb << " ->";
						}

						for (int i = 0; i < nOutputs; i++)
						{
							cstr argName = f.GetArgName(i);
							auto& argType = f.GetArgumentType(i);
							sb->AppendFormat(" (<span class=\"struct\">%s</span> %s)", GetFriendlyName(argType), argName);
						}

						*sb << "</li>\n";
					}
					return CALLBACK_CONTROL_CONTINUE;
				}
			} forEachFunction;
			forEachFunction.sb = &sb;
			forEachFunction.ns = &ns;

			sb.AppendFormat("<b>%s</b>\n", ns.FullName()->Buffer);

			sb << "<ul>\n";
			ns.EnumerateFunctions(forEachFunction);

			sb << "<p></p>\n";

			for (int i = 0; i < ns.InterfaceCount(); i++)
			{
				auto& I = ns.GetInterface(i);

				sb.AppendFormat("<li><span class=\"interface\">interface</span> %s\n<ul>", I.Name());

				for (int j = 0; j < I.MethodCount(); j++)
				{
					auto& m = I.GetMethod(j);
					sb.AppendFormat("<li>(method %s", m.Name());
					int nInputs = m.NumberOfInputs();
					int nOutputs = m.NumberOfOutputs();
					int nArgs = nInputs + nOutputs;

					UNUSED(nArgs);

					for (int k = 0; k < nInputs - 1; k++)
					{
						cstr argName = m.GetArgName(k + nOutputs);
						auto& argType = m.GetArgumentType(k + nOutputs);

						sb.AppendFormat(" (<span class=\"struct\">%s</span> %s)", GetFriendlyName(argType), argName);
					}

					if (nOutputs > 0)
					{
						sb << " ->";
					}

					for (int k = 0; k < nOutputs; k++)
					{
						cstr argName = m.GetArgName(k);
						auto& argType = m.GetArgumentType(k);
						sb.AppendFormat(" (<span class=\"struct\">%s</span> %s)", GetFriendlyName(argType), argName);
					}
					
					sb << ")</li>";
				}
				sb << "<p></p></ul></li>";
			}

			struct : ICallback<const IFactory, cstr>
			{
				StringBuilder* sb;
				const INamespace* ns;
				CALLBACK_CONTROL operator()(const IFactory& fac, cstr name) override
				{
					sb->AppendFormat("<li><span class=\"factory\">factory</span> %s.%s <span class=\"interface\">%s</span>", ns->FullName()->Buffer, name, fac.ThisInterface().Name());
					auto& f = fac.Constructor();

					for (int i = 0; i < f.NumberOfInputs() - 1; ++i)
					{
						cstr argName = f.GetArgName(i);
						auto& argType = f.GetArgumentType(i);
						sb->AppendFormat(" (<span class=\"struct\">%s</span> %s)", GetFriendlyName(argType), argName);
					}

					*sb << "</li><p></p>";

					return CALLBACK_CONTROL_CONTINUE;
				}
			} foreachFactory;
			foreachFactory.sb = &sb;
			foreachFactory.ns = &ns;


			ns.EnumerateFactories(foreachFactory);

			struct : ICallback<const IStructure, cstr>
			{
				StringBuilder* sb;
				const INamespace* ns;
				CALLBACK_CONTROL operator()(const IStructure& s, cstr name) override
				{
					auto type = s.VarType();

					if (!IsNullType(s) && type != SexyVarType_Closure)
					{
						if (type != SexyVarType_Derivative)
						{
							sb->AppendFormat("<li><span class=\"struct\">alias</span> %s.%s for ", ns->FullName()->Buffer, name);
							
							switch (type)
							{
							case SexyVarType_Bool:
								*sb << "Bool (32-bit boolean)";
								break;
							case SexyVarType_Float32:
								*sb << "Float32";
								break;
							case SexyVarType_Float64:
								*sb << "Float64";
								break;
							case SexyVarType_Int32:
								*sb << "Int32";
								break;
							case SexyVarType_Int64:
								*sb << "Int64";
								break;
							case SexyVarType_Pointer:
								*sb << "Pointer";
								break;
							default:
								*sb << "Type unknown ???";
								break;
							}

							*sb << "</li>";
						}
						else
						{
							sb->AppendFormat("<li><span class=\"struct\">struct</span> %s.%s</li>", ns->FullName()->Buffer, name);
							*sb << "<ul>";

							for (int i = 0; i < s.MemberCount(); i++)
							{
								auto& m = s.GetMember(i);
								if (m.UnderlyingType() != nullptr) sb->AppendFormat("<li><span class=\"struct\">%s</span> %s</li>", GetFriendlyName(*m.UnderlyingType()), m.Name());
							}

							*sb << "</ul>";
						}

						*sb << "<p>";
					}

					return CALLBACK_CONTROL_CONTINUE;
				}
			} forEachStruct;
			forEachStruct.sb = &sb;
			forEachStruct.ns = &ns;

			ns.EnumerateStrutures(forEachStruct);

			sb << "</ul>\n";

			sb << "<table>";

			sb.AppendFormat("<tr><td><a href=\"index.html\"><b>Home</b></a></td></tr>");

			auto* parent = ((INamespaceBuilder&)ns).Parent();
			if (parent != &this->progObjProxy->GetRootNamespace())
			{
				sb.AppendFormat("<tr><td><a href=\"%s.html\"><b>%s (parent)</b></a></td></tr>", parent->FullName()->Buffer, parent->FullName()->Buffer);
			}

			for (int i = 0; i < ns.ChildCount(); ++i)
			{
				auto& nsc = ns.GetChild(i);
				sb.AppendFormat("<tr><td><a href=\"%s.html\"><b>%s</b></a></td></tr>", nsc.FullName()->Buffer, nsc.FullName()->Buffer);
			}

			sb << "</table>";

			sbc->Builder() << "</body></html>";

			WideFilePath filename;
			Format(filename, L"sexydoc\\%hs.html", ns.FullName()->Buffer);
			Rococo::IO::SaveAsciiTextFile(IO::TargetDirectory_UserDocuments, filename, *sbc->Builder());

			for (int i = 0; i < ns.ChildCount(); ++i)
			{
				Publish_NS_API(ns.GetChild(i), nce, depth + 1);
			}
		}

		void AddSymbol(cstr symbol, const void* ptr)
		{
			symbols.insert(std::make_pair(ptr, symbol));
		}

		cstr GetSymbol(const void* ptr) const override
		{
			auto i = symbols.find(ptr);
			return i == symbols.end() ? NULL : i->second.c_str();
		}

		void BuildExtraSymbols()
		{
			for (int j = 0; j < progObjProxy->ModuleCount(); ++j)
			{
				IModuleBuilder& module = progObjProxy->GetModule(j);
				for (int i = 0; i < module.StructCount(); ++i)
				{
					char symbol[256];
					IStructure& s = module.GetStructure(i);
					if (s.Prototype().IsClass)
					{
						SafeFormat(symbol, 256, "%s-typeInfo", s.Name());
						AddSymbol(symbol, s.GetVirtualTable(0));

						for (int k = 1; k <= s.InterfaceCount(); ++k)
						{
							SafeFormat(symbol, 256, "%s-vTable%d", s.Name(), k);
							AddSymbol(symbol, s.GetVirtualTable(k));
						}
					}

					SafeFormat(symbol, 256, "%s%s", AreEqual(s.Name(), "_Null_", 6) ? "null " : "", GetFriendlyName(s));
					AddSymbol(symbol, &s);
				}
			}
		}

		void Clear()
		{
			for (auto i = nativeLibs.begin(); i != nativeLibs.end(); ++i)
			{
				INativeLib* lib = *i;
				lib->ClearResources(); // Note that the lib here is still active, we just asked the lib to clear out session data, not to free itself, so nativeLibs is still valid
			}

			hasNullFunction = false;
			expressStruct = nullptr;
			expressBuilderStruct = nullptr;
			ioSystem = nullptr;

			symbols.clear();

			// The container owns the transforms. The map only caches them, so clear the container first, then the cache
			transforms->ClearTransforms();
			mapExpressionToTransform.clear();

			for (auto i : nativeCalls)
			{
				i.second->compiled = false;
				i.second->declaredSomewhere = false;
			}
			
			scripts->ExceptionLogic().Clear();
			progObjProxy->GetRootNamespace().Clear();
			progObjProxy->ClearCustomAllocators();

			for (auto i = reflectedStrings.begin(); i != reflectedStrings.end(); ++i)
			{
				FreeDynamicClass(&i->second->header);
			}

			reflectedStrings.clear();

			for (auto i : reflectedReflectedClassInstances)
			{
				auto* instance = i.second;
				FreeDynamicClass(&instance->header);
			}

			reflectedReflectedClassInstances.clear();

			// Represent() allocates a CReflectedClass per native object from the sexy allocator, and nothing freed them when the script system was cleared or destroyed,
			// so every environment script that handed a native object to Sexy, such as HV's sector layout, triangle and brick lists, leaked one block
			for (auto i : representations)
			{
				AlignedFree(i.second);
			}

			representations.clear();

			typeToMethodMap.clear();

			for (auto j = sreflectMap.begin(); j != sreflectMap.end(); ++j)
			{
				FreeDynamicClass(&j->second->Header);
			}

			sreflectMap.clear();

			FreeDynamicClass(&reflectionRoot->header);
		
			nsToSecurityVolatile.clear();

			if (stringPool)
			{
				stringPool->Free();
				stringPool = nullptr;
			}
		}

		void BeginPartialCompilation(StringBuilder* declarationBuilder) override
		{
			UNUSED(declarationBuilder); // We currently does not declare anything here, the nativecall map built here is later used in PartialCompile(...)

			Clear();

			if (hook)
			{
				hook->OnBeginPartialCompilePostClear(*this);
			}

			for (auto i : nsToSecurity)
			{
				auto& nativeNamespaceText = i.first;
				auto& ns = AddNativeNamespace(nativeNamespaceText);
				auto* requirements = i.second;

				if (StartsWith(requirements->security.callersPingPath, "Package["))
				{
					auto* p = requirements->package = &packager->GetPackage(requirements->security.callersPingPath);
					ValidateSecureFile(p->FriendlyName(), p->RawData(), p->RawLength());
				}
				else
				{
					requirements->package = nullptr;
				}

				nsToSecurityVolatile[&ns] = requirements;
			}

			stringPool = NewStringPool();

			RegisterEnums();
			RegisterHandles();
			RegisterRocks();

			INamespaceBuilder& sysTime = progObjProxy->GetRootNamespace().AddNamespace("Sys.Time", ADDNAMESPACEFLAGS_CREATE_ROOTS);
			AddNativeCall(sysTime, NativeAppendCTime, stringPool, "AppendCTime (Sys.Type.IStringBuilder sb)->(Int32 nChars)", __FILE__, __LINE__, false, 0);

			INamespaceBuilder& sysTypes = progObjProxy->GetRootNamespace().AddNamespace("Sys.Type", ADDNAMESPACEFLAGS_CREATE_ROOTS);
			DefinePrimitives(sysTypes);

			INamespaceBuilder& sysNative = progObjProxy->GetRootNamespace().AddNamespace("Sys.Native", ADDNAMESPACEFLAGS_CREATE_ROOTS);
			DefineSysNative(sysNative);

			INamespaceBuilder& sysTypeStrings = progObjProxy->GetRootNamespace().AddNamespace("Sys.Type.Strings", ADDNAMESPACEFLAGS_CREATE_ROOTS);
			DefineSysTypeStrings(sysTypeStrings, *this);

			AddNativeCall(sysTime, NativeSysTimeTickHz, nullptr, "TickHz -> (Int64 hz)", __FILE__, __LINE__, false, 0);
			AddNativeCall(sysTime, NativeSysTimeTickCount, nullptr, "TickCount -> (Int64 tickCount)", __FILE__, __LINE__, false, 0);

			const void* pSrcError = nullptr;
			progObjProxy->ResolveNativeTypes(&pSrcError);

			scripts->Clear();
			scripts->ExceptionLogic().InstallThrowHandler();

			for (auto i = nativeLibs.begin(); i != nativeLibs.end(); ++i)
			{
				INativeLib* lib = *i;
				lib->AddNativeCalls();
			}

			InstallNativeCallNamespaces(IN nativeCalls, REF ProgramObject().GetRootNamespace());

			nativeCallsDeclared = true;
		}

		void PartialCompile(StringBuilder* declarationBuilder) override
		{
			RegisterEnums();
			RegisterHandles();
			RegisterRocks();

			// We need namespaces first, because macros do not have be fully-qualified, this means we cannot macro namespaces or using directives, but these are rare use-cases, and the cost would be FQ each macro.
			scripts->CompileNamespaces();
			scripts->CompileTopLevelMacros(numberOfNativeSources);
			scripts->CompileDeclarations();
			scripts->CompileEnumsAndConstants();
			
			InstallNullFunction();

			if (usesSysIO && !ioSystem) ioSystem = CreateIOSystem(*this);

			if (declarationBuilder)
			{
				AppendNativeCallsAsAliases(IN nativeCalls, *declarationBuilder);
			}

			InstallNativeCalls(IN nativeCalls, REF ProgramObject().GetRootNamespace(), false);
			
			scripts->CompileBytecode();

			BuildExtraSymbols();

			scripts->SetGlobalVariablesToDefaults(this->progObjProxy->VirtualMachine());

			auto* typeFSB = progObjProxy->GetModule(0).FindStructure("FastStringBuilder");
			if (typeFSB == nullptr) Throw(0, "Cannot find FastStringBuilder in module 0");
			stringPool->SetStringBuilderType(typeFSB);

			progObjProxy->AllocatorMap().SetAllocator(typeFSB, stringPool->GetBinding());;
		}

		void Compile(StringBuilder* declarationBuilder) override
		{
			BeginPartialCompilation(declarationBuilder);

			InstallRawReflections(IN rawReflectionBindings, ProgramObject().VirtualMachine().Core());

			scripts->EnterCompileLimits(0, numberOfNativeSources);
			PartialCompile(declarationBuilder);
			scripts->ReleaseCompileLimits();

			if (hook)
			{
				hook->OnCompilePostSysNativeCompilation(*this);
			}

			PartialCompile(declarationBuilder);
		}

		void Free() override
		{
			this->~CScriptSystem();
			Memory::FreeSexyMemory(this, sizeof CScriptSystem);
		}

		Sex::ISParserTree* GetSourceCode(const IModule& module) const override
		{
			return scripts->GetSourceCode(module);
		}

		void AddNativeCallSecurityForNS(const Compiler::INamespace& nativeNamespace, const NativeCallSecurity& security)
		{
			auto i = nsToSecurity.insert(nativeNamespace.FullName()->Buffer, nullptr);
			if (!i.second)
			{
				auto pair = i.first;
				const NativeSecurityHandler* originalRef = pair->second;
				if (memcmp(&security, &originalRef->security, sizeof NativeCallSecurity) != 0)
				{
					Throw(0, "%s: the namespace %s is already secured by a NativeCallSecurity that differs by at least one bit from the argument supplied in the method.", __ROCOCO_FUNCTION__, nativeNamespace.FullName()->Buffer);
				}
			}
			else
			{
				auto* dst = i.first->second = new NativeSecurityHandler();
				dst->handler = static_cast<INativeSecurity*>(this);
				memcpy(&dst->security, &security, sizeof security);
				nsToSecurityVolatile.insert(std::pair<const INamespace*, NativeSecurityHandler*>(&nativeNamespace, dst));
			}
		}

		bool IsCallerPermitted(const NativeSecurityHandler& required, cr_sex callersCode) override
		{
			if (required.package != nullptr)
			{
				if (required.package != callersCode.Tree().Source().Package())
				{
					cstr sourceName = callersCode.Tree().Source().Name();
					Throw(0, "Only %s is permitted to call the function. Call was incorrectly invoked from %s. Consult the former for the correct API.", required.package->FriendlyName(), sourceName);
				}
			}
			else
			{
				cstr sourceName = callersCode.Tree().Source().Name();
				if (!Eq(required.security.callersPingPath, sourceName))
				{
					Throw(0, "Only %s is permitted to call the function. Call was incorrectly invoked from %s. Consult the former for the correct API.", required.security.callersPingPath.buf, sourceName);
				}
			}

			return true;
		}

		void AddNativeCallSecurityForNS(const Compiler::INamespace& ns, cstr permittedPingPath)
		{
			if (permittedPingPath == nullptr || *permittedPingPath == 0)
			{
				Throw(0, "%s('%s', [permittedPingPath=blank]", __ROCOCO_FUNCTION__, ns.FullName()->Buffer);
			}

			NativeCallSecurity security;
			memset(&security, 0, sizeof security);
			Format(security.callersPingPath, "%s", permittedPingPath);
			AddNativeCallSecurityForNS(ns, security);
		}

		Compiler::IModuleBuilder* nativeCallTargetModule = nullptr;

		void SetNativeCallTarget(Compiler::IModule* module) override
		{
			nativeCallTargetModule = static_cast<Compiler::IModuleBuilder*>(module);
		}

		void AddNativeCall(const Compiler::INamespace& ns, FN_NATIVE_CALL callback, void* context, cstr archetype, cstr sourceFile, int lineNumber, bool checkName, int popBytes) override
		{
			enum { MAX_ARCHETYPE_LEN = 1024 };

			if (callback == NULL)
			{
				Rococo::Throw(0, "ss.AddNativeCall: The [callback] pointer was NULL");
			}

			if (archetype == NULL)
			{
				Rococo::Throw(0, "ss.AddNativeCall: The [archetype] pointer was NULL");
			}

			size_t len = StringLength(archetype);
			if (len > (MAX_ARCHETYPE_LEN - 1))
			{
				Rococo::Throw(0, "ss.AddNativeCall: The [archetype] string length exceed the maximum");
			}

			const NativeSecurityHandler* security = nullptr;
			auto sref = nsToSecurityVolatile.find(&ns);
			if (sref != nsToSecurityVolatile.end())
			{
				security = sref->second;
			}
			else
			{
				if (strstr(ns.FullName()->Buffer, ".Native") != nullptr)
				{
					Rococo::Throw(0,"AddNativeCall to namespace[%s]:\n (%s)\n  - The namespace contained the substring [.Native] which marks it as requiring security.\n"
									"    Call Rococo::Script::AddNativeCallSecurity(ss, \"%s\", <legal caller>)\n", ns.FullName()->Buffer, archetype, ns.FullName()->Buffer);
				}
				else
				{
					// The namespace was not marked Native, so it does not require security
					nsToSecurityVolatile[&ns] = nullptr;
				}
			}

			char sxArchetype[MAX_ARCHETYPE_LEN];
			CopyStringTochar(sxArchetype, MAX_ARCHETYPE_LEN, archetype, len + 1);

			char srcName[MAX_ARCHETYPE_LEN + 64];
			SafeFormat(srcName, MAX_ARCHETYPE_LEN + 64, "Source: '%s'", sxArchetype);
			Auto<ISourceCode> src = SParser().ProxySourceBuffer(sxArchetype, (int)len, Vec2i{ 0,0 }, srcName, nullptr);

			try
			{
				Auto<ISParserTree> tree = SParser().CreateTree(src());

				auto* module = nativeCallTargetModule == nullptr ? &ProgramObject().IntrinsicModule() : nativeCallTargetModule;
				AddNativeCallViaTree(REF nativeCalls, REF *module, IN *this, IN ns, IN callback, IN context, IN tree(), IN nativeCallIndex, IN sourceFile, IN lineNumber, IN checkName, IN popBytes, IN security, nativeCallsDeclared);
				nativeCallIndex++;
			}
			catch (ParseException& e)
			{
				char message[256];
				SafeFormat(message, "Error in %s line %d", sourceFile, lineNumber);
				ProgramObject().Log().Write(message);
				ParseException ex(e.Start(), e.End(), archetype, e.Message(), e.Specimen(), NULL);
				throw ex;
			}
			catch (...)
			{
				char message[256];
				SafeFormat(message, "Error in %s line %d", sourceFile, lineNumber);
				ProgramObject().Log().Write(message);
			}
		}

		TSexyStringMap<RawReflectionBinding*> rawReflectionBindings;

		void AddRawNativeReflectionCall(cstr functionId, FN_RAW_NATIVE_REFLECTION_CALL fnCall, void* context) override
		{
			if (functionId == nullptr)
			{
				Throw(0, "AddRawNativeReflectionCall: <functionId> was nullptr");
			}

			if (!isupper(*functionId))
			{
				Throw(0, "AddRawNativeReflectionCall: <%s> expecting first character to be a capital letter", functionId);
			}

			for (cstr c = functionId + 1; *c != 0; c++)
			{
				if (!IsAlphaNumeric(*c))
				{
					Throw(0, "AddRawNativeReflectionCall: <%s> expecting trailing character to be alphanumerics", functionId);
				}
			}

			if (fnCall == nullptr)
			{
				Throw(0, "AddRawNativeReflectionCall: %s: <fnCall> was nullptr", functionId);
			}

			auto i = rawReflectionBindings.find(functionId);
			if (i != rawReflectionBindings.end())
			{
				Throw(0, "Duplicate function-id specified in %s(%s ...)", __ROCOCO_FUNCTION__, functionId);
			}

			rawReflectionBindings.insert(functionId, new RawReflectionBinding { context, fnCall });
		}

		ID_API_CALLBACK TryGetRawReflectionCallbackId(cstr functionId) const override
		{
			auto i = rawReflectionBindings.find(functionId);
			return i == rawReflectionBindings.end() ? 0 : i->second->callbackId;
		}
		
		enum { MAX_NATIVE_SRC_LEN = 32768 };
		TSexyVector<char> sourceBuffer;

		void AddCommonSource(const char *sexySourceFile) override
		{
			CommonSource src;
			src.SexySourceCode = sexySourceFile;

			auto i = nativeSources.find(sexySourceFile);
			if (i == nativeSources.end())
			{
				sourceBuffer.resize(MAX_NATIVE_SRC_LEN);
				
				WideFilePath fullPath;
				Format(fullPath, L"%ls%hs", srcEnvironment.buf, sexySourceFile);

				size_t sourceLength = 0;

				try
				{
					sourceLength = IO::LoadAsciiTextFile(sourceBuffer.data(), sourceBuffer.size(), fullPath);
				}
				catch (Rococo::IException&)
				{
					throw;
				}

				U8FilePath pingPath;
				Format(pingPath, "!scripts/native/%s", sexySourceFile);

				// Hash only the bytes of the file. The buffer is reused for every native source, so hashing all of it would also hash what earlier, longer files left beyond this file's end, and the hash would depend on load order
				ValidateSecureFile(pingPath, sourceBuffer.data(), sourceLength);

				src.Src = sexParserProxy().DuplicateSourceBuffer(sourceBuffer.data(), -1, Vec2i{ 1,1 }, pingPath);
				src.Tree = sexParserProxy().CreateTree(*src.Src);

				nativeSources.insert(std::make_pair(sexySourceFile, src.Tree));
			}
			else
			{
				src.Tree = i->second;
				src.Src = const_cast<ISourceCode*>(&i->second->Source());
			}

			AddTree(*src.Tree)->MakeSystem();
		}
		
#ifdef _WIN32
		const char* const DLL_EXT = "dll";
#else
		const char* const DLL_EXT = "mac.dylib";
#endif

		void AddNativeLibrary(const char* dynamicLinkLibOfNativeCalls) override
		{
			WideFilePath srcEnvironmentDll;
			Format(srcEnvironmentDll, L"%ls%hs", nativeBinDirectory.buf, dynamicLinkLibOfNativeCalls);

			FN_CreateLib create = Rococo::OS::GetLibCreateFunction(srcEnvironmentDll, false);
			if (!create)
			{
				// Could not find DLL in native source path, so check the default paths
				WideFilePath srcDefaultDll;
				Assign(srcDefaultDll, dynamicLinkLibOfNativeCalls);

				try
				{
					create = Rococo::OS::GetLibCreateFunction(srcDefaultDll, true);
				}
				catch(IException& ex)
				{
					Throw(ex.ErrorCode(), "Error loading library: %ls.%hs", srcEnvironmentDll.buf, DLL_EXT);
				}
			}

			INativeLib* lib = create(*this);
			nativeLibs.push_back(lib);
		}

		void ValidateSafeToWrite(cstr pathname) override
		{
			if (currentSecuritySystem == nullptr)
			{
				ThrowFromNativeCodeF(0, "%s(%s): There is no security module set for the Sexy Script system, so the request to write to the path is rejected, sorry.\n"
					"The application host programmer needs to add IPublicScriptSystem::SetSecurityHandler to the script object", __ROCOCO_FUNCTION__, pathname);
				return;
			}
			else
			{
				currentSecuritySystem->ValidateSafeToWrite(*this, pathname);
			}
		}

		void ValidateSafeToRead(cstr pathname) override
		{
			if (currentSecuritySystem == nullptr)
			{
				ThrowFromNativeCodeF(0, "%s(%s): There is no security module set for the Sexy Script system, so the request to read from the path is rejected, sorry.\n"
					"The application host programmer needs to add IPublicScriptSystem::SetSecurityHandler to the script object", __ROCOCO_FUNCTION__, pathname);
				return;
			}
			else
			{
				currentSecuritySystem->ValidateSafeToRead(*this, pathname);
			}
		}

		TSexyStringMap<SecureHashInfo> hashes;

#ifdef _DEBUG
		TSexyStringMap<int> hashWarningIssuedInDeveloperMode;
#endif

		void ValidateSecureFile(cstr fileId, const char* source, size_t length) override
		{
			if (fileId && EndsWith(fileId, "partial-compile.sxy"))
			{
				return;
			}

			if (!hashes.empty())
			{
				auto i = hashes.find(fileId);
				if (i != hashes.end())
				{
					auto& hashes = i->second;
					UNUSED(hashes);

					SecureHashInfo forBuffer;
					Strings::GetSecureHashInfo(forBuffer, source, length);

					if (forBuffer == hashes)
					{
						// Dandy
						return;
					}
					else
					{
						char msg[320];
						SafeFormat(msg, "Security violation! Bad hash for [%s]:\nExpecting %s", (cstr)i->first, forBuffer.hash);
#ifdef _DEBUG				
						auto w = hashWarningIssuedInDeveloperMode.insert((cstr)i->first, 1);

						if (w.second)
						{
							Debugging::AddCriticalLog(msg);
						}
						w.first->second++;
						return;
#else
						Throw(0, "%s", msg);
#endif
					}
				}
				Throw(0, "Security violation! No hash for [%s] in $(BIN)native.hashes.sxy", fileId);
			}

			AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();

			if (*hashDir == 0)
			{
				ios->GetBinDirectoryAbsolute(hashDir);
			}

			WideFilePath wSecurityFile;
			Format(wSecurityFile, L"%snative.hashes.sxy", hashDir.buf);

			Auto<ISourceCode> src = sexParserProxy().LoadSource(wSecurityFile, Vec2i{ 0,0 });
			Auto<ISParserTree> tree;
			
			TSexyStringMap<SecureHashInfo> localHashes;

			try
			{
				tree = sexParserProxy().CreateTree(*src);

				cr_sex root = tree->Root();

				for (int i = 0; i < root.NumberOfElements(); i++)
				{
					cr_sex sDirective = root[i];
					if (sDirective.NumberOfElements() == 4)
					{
						fstring assign = GetAtomicArg(sDirective[0]);
						if (Eq(assign, "require-hash-of"))
						{
							// An assign directive (require-hash-of <path> = <hash> )
							fstring securePath = GetAtomicArg(sDirective[1]);
							fstring equals = GetAtomicArg(sDirective[2]);
							fstring hash = GetAtomicArg(sDirective[3]);

							if (!Eq(equals, "="))
							{
								Throw(0, "Expecting = at position 3 in directive %d", i + 1);
							}

							SecureHashInfo shi;
							SafeFormat(shi.hash, "%s", (cstr)hash);

							localHashes.insert(securePath, shi);
						}
						else
						{
							Throw(0, "Unknown directive %d", i + 1);
						}
					}
				}
			}
			catch (ParseException& ex)
			{
				Throw(0, "Error in %ls: line %d\n%s", wSecurityFile.buf, ex.Start().y + 1, ex.Message());
			}
			catch (IException& ex)
			{
				Throw(0, "Error in %ls:\n%s", wSecurityFile.buf, ex.Message());
			}

			if (localHashes.empty())
			{
				Throw(0, "Error in %ls: no assignment found\n%s", wSecurityFile.buf);
			}

			hashes = localHashes;

			ValidateSecureFile(fileId, source, length);
		}

		ISecuritySystem* currentSecuritySystem = nullptr;

		void SetSecurityHandler(ISecuritySystem& system) override
		{
			currentSecuritySystem = &system;
		}

		int32 GetIntrinsicModuleCount() const override
		{
			return 4;
		}

		void ThrowNative(int errorNumber, cstr source, cstr message) override
		{
			char msg[1024];
			SafeFormat(msg, sizeof(msg), "Native Error %d (%s): %s", errorNumber, source, message);
			progObjProxy->Log().Write(msg);
			progObjProxy->VirtualMachine().Throw();
		}
	}; // CScriptSystem

	CScriptSystem::~CScriptSystem()
	{
		Clear();

		for (auto i = nativeCalls.begin(); i != nativeCalls.end(); ++i)
		{
			NativeFunction* nf = i->second;
			delete nf;
		}

		for (auto& i : rawReflectionBindings)
		{
			delete i.second;
		}

		for (auto i = nativeLibs.begin(); i != nativeLibs.end(); ++i)
		{
			INativeLib* lib = *i;
			lib->Release();
		}

		nativeLibs.clear();

		delete scripts;

		progObjProxy = nullptr;
		if (stringPool) stringPool->Free();

		for (auto i : nsToSecurity)
		{
			delete i.second;
		}

		for (auto* i : expressionProxies)
		{
			i->Free();
		}

		expressionProxies.clear();

		nsToSecurity.clear();
	}

	ID_API_CALLBACK JITCallbackId(IScriptSystem& ss)
	{
		CScriptSystem& css = (CScriptSystem&) ss;
		return css.JITCallbackId();
	}

	IProgramObject& GetProgramObject(CScript& script)
	{
		return script.Object();
	}

	const ReflectionCallbacks& GetReflectionCallbacks(CCompileEnvironment& ce)
	{
		CScriptSystem& css = (CScriptSystem&)GetSystem(ce.Script);
		return css.GetReflectionCallbacks();
	}

	const ArrayCallbacks& GetArrayCallbacks(CCompileEnvironment& ce)
	{
		CScriptSystem& css = (CScriptSystem&) GetSystem(ce.Script);
		return css.GetArrayCallbacks();
	}

	const ListCallbacks& GetListCallbacks(CCompileEnvironment& ce)
	{
		CScriptSystem& css = (CScriptSystem&) GetSystem(ce.Script);
		return css.GetListCallbacks();
	}

	const MapCallbacks& GetMapCallbacks(CCompileEnvironment& ce)
	{
		CScriptSystem& css = (CScriptSystem&) GetSystem(ce.Script);
		return css.GetMapCallbacks();
	}

	const IStructure& CCompileEnvironment::StructArray()
	{
		if (arrayStruct == NULL)
		{
			arrayStruct = Object.Common().SysNative().FindStructure("_Array");
		}

		return *arrayStruct;
	}

	const IStructure& CCompileEnvironment::StructExpressionInterface()
	{
		if (expressionInterface == NULL)
		{
			enum { MODULE_REFLECTION = 3 };
			expressionInterface = Object.GetModule(MODULE_REFLECTION).FindStructure("_Null_Sys_Reflection_IExpression");
			if (!expressionInterface)
			{
				Throw(0, "Object.GetModule(MODULE_REFLECTION).FindStructure('_Null_Sys_Reflection_IExpression') returned nullptr");
			}
		}

		return *expressionInterface;
	}

	const IStructure& CCompileEnvironment::StructExpressionBuilderInterface()
	{
		if (expressionBuilderInterface == NULL)
		{
			enum { MODULE_REFLECTION = 3 };
			expressionBuilderInterface = Object.GetModule(MODULE_REFLECTION).FindStructure("_Null_Sys_Reflection_IExpressionBuilder");
			if (!expressionBuilderInterface)
			{
				Throw(0, "Object.GetModule(MODULE_REFLECTION).FindStructure('_Null_Sys_Reflection_IExpressionBuilder') returned nullptr");
			}
		}

		return *expressionBuilderInterface;
	}

	const IStructure& CCompileEnvironment::StructList()
	{
		if (listStruct == NULL)
		{
			listStruct = Object.Common().SysNative().FindStructure("_List");
		}

		return *listStruct;
	}

	const IStructure& CCompileEnvironment::StructMap()
	{
		if (mapStruct == NULL)
		{
			mapStruct = Object.Common().SysNative().FindStructure("_Map");
		}

		return *mapStruct;
	}
	
	CCompileEnvironment::CCompileEnvironment(CScript& script, ICodeBuilder& builder, const IFactory* _factory):
		Builder(builder), Script(script),
		arrayStruct(NULL), listStruct(NULL),
		mapStruct(NULL),
		expressionBuilderInterface(NULL),
		expressionInterface(NULL),
		factory(_factory),
		RootNS(script.Object().GetRootNamespace()),
		methodMap(*(const TMapMethodToMember*) script.System().GetMethodMap()),
		SS(script.System()),
		Object(script.Object())
	{

	}

	Rococo::Sex::ISExpressionProxy& CreateExpressionProxy(CCompileEnvironment& ce, cr_sex sInner, int numberOfElements)
	{
		CScriptSystem& ss = static_cast<CScriptSystem&>(ce.SS);

		// Inserted a new proxy

		Sex::ISExpressionProxy* proxy = nullptr;

		try
		{
			proxy = Rococo::Sex::CreateExpressionProxy(sInner, Rococo::Memory::GetSexyAllocator(), numberOfElements);
			ss.SProxies().push_back(proxy);
			return *proxy;
		}
		catch (...)
		{
			if (proxy)
			{
				proxy->Free();
			}
			throw;
		}	
	}

	GlobalValue* GetGlobalValue(CScript& script, cstr buffer)
	{
		return script.GetGlobalValue(buffer);
	}

	NativeCallEnvironment::NativeCallEnvironment(IPublicScriptSystem& _ss, const  Compiler::IFunction& _function, CPU& _cpu, void* _context) :
		ss(_ss), function(_function), code(_function.Code()), cpu(_cpu), context(_context)
	{
	}

	CScriptSystemProxy::~CScriptSystemProxy()
	{
		if (ss) ss->Free();
		if (factory) factory->Free();
	}

	SCRIPTEXPORT_API void CClassSysTypeStringBuilder::AppendAndTruncate(const fstring& text)
	{
		if (!header.Desc->flags.IsSystem)
		{
			Throw(0, "Expecting the object to be a System IStringBuilder. It was of type %s", header.Desc->TypeInfo->Name());
		}

		int32 bufferLeft = capacity - length;

		if (bufferLeft < 0)
		{
			Throw(0, "CClassSysTypeStringBuilder had length > capacity");
		}

		// Note that this does not expand expandable builders: it writes at most capacity - length - 1 chars
		int32 room = bufferLeft - 1; // Leave space for the nul terminator

		if (text.length > 0 && text.buffer != nullptr && room > 0)
		{
			char* dst = buffer + length;

			// strncpy_s with a count that does not fit raises the invalid parameter handler (by default terminating the process) and empties the destination.
			// _TRUNCATE copies as much as fits and returns STRUNCATE instead
			errno_t err;
			if (text.length > room)
			{
				err = strncpy_s(dst, (size_t)bufferLeft, text.buffer, _TRUNCATE);
			}
			else
			{
				err = strncpy_s(dst, (size_t)bufferLeft, text.buffer, (size_t)text.length);
			}

			if (err != 0 && err != STRUNCATE)
			{
				buffer[length] = 0;
				Throw(0, "AppendAndTruncate: strncpy_s failed with error %d", (int) err);
			}

			length += (int32)strnlen(dst, (size_t)bufferLeft);
		}
	}

	SCRIPTEXPORT_API void AddNativeCallSecurity_ToSysNatives(Rococo::Script::IPublicScriptSystem & ss)
	{
		AddNativeCallSecurity(ss, "Sys.Native", "!scripts/native/Sys.Type.sxy");
		AddNativeCallSecurity(ss, "Sys.Reflection.Native", "!scripts/native/Sys.Reflection.sxy");
		AddNativeCallSecurity(ss, "Sys.IO.Native", "!scripts/native/Sys.IO.sxy");
		AddNativeCallSecurity(ss, "Sys.Strings.Native", "!scripts/native/Sys.Type.Strings.sxy");
	}
}//Rococo::Script

namespace Anon
{
	struct SSFactory : public Rococo::Script::IScriptSystemFactory
	{
		IScriptSystemConstruction* construction = nullptr;
		TMapNameToSTree nativeSourceTrees;

		SSFactory()
		{

		}

		~SSFactory()
		{
			for (auto& i : nativeSourceTrees)
			{
				ISourceCode& src = const_cast<ISourceCode&>(i.second->Source());
				src.Release();
				i.second->Release();
			}
		}

		IScriptSystemConstruction* GetSSConstruction() override
		{
			return construction;
		}

		void SetSSConstruction(IScriptSystemConstruction* construction) override
		{
			this->construction = construction;
		}

		IPublicScriptSystem* CreateScriptSystem(const Rococo::Compiler::ProgramInitParameters& pip, ILog& logger) override
		{
			void* data = Memory::AllocateSexyMemory(sizeof(CScriptSystem));
			CScriptSystem* ss = new (data) CScriptSystem(*this, nativeSourceTrees, pip, logger);
			ss->PublicProgramObject().VirtualMachine().Core().SetLogger(&logger);
			return ss;
		}

		void Free() override
		{
			this->~SSFactory();
			Memory::FreeSexyMemory(this, sizeof SSFactory);
		}
	};
}

extern "C" SCRIPTEXPORT_API Rococo::Script::IScriptSystemFactory* CreateScriptSystemFactory_1_5_0_0()
{
	try
	{

		void* data = Memory::AllocateSexyMemory(sizeof Anon::SSFactory);
		auto* factory = new (data) Anon::SSFactory();
		return factory;
	}
	catch(Rococo::IException& ex)
	{
		char errLog[256];
        SafeFormat(errLog, 256, ("Sexy CreateScriptSystemFactory_1_5_0_0(...) returning NULL. Error: %d, %s."), ex.ErrorCode(), ex.Message());
		Throw(ex.ErrorCode(), "%s", errLog);
	}
}

namespace Rococo::Script
{
	CScriptSystemProxy::CScriptSystemProxy(const Rococo::Compiler::ProgramInitParameters& pip, ILog& logger)
	{
		factory = CreateScriptSystemFactory_1_5_0_0();
		ss = factory->CreateScriptSystem(pip, logger);
	}
}