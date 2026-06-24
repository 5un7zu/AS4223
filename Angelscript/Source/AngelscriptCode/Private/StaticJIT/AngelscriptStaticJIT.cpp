#include "AngelscriptStaticJIT.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "StaticJIT/PrecompiledData.h"

#include "AngelscriptBytecodes.h"
#include "AngelscriptManager.h"

#include "StartAngelscriptHeaders.h"
#include "as_scriptfunction.h"
#include "as_module.h"
#include "as_scriptengine.h"
#include "as_objecttype.h"
#include "EndAngelscriptHeaders.h"

FJITDatabase& FJITDatabase::Get()
{
	static FJITDatabase Database;
	return Database;
}

asCString GetScriptClassName(asITypeInfo* Type)
{
	asCString Str = Type->GetName();

	int32 SubTypeCount = Type->GetSubTypeCount();
	if (SubTypeCount != 0)
	{
		Str += "<";
		for (int32 i = 0; i < SubTypeCount; ++i)
		{
			if (i != 0)
				Str += ",";
			Str += FAngelscriptManager::Get().Engine->GetTypeDeclaration(Type->GetSubTypeId(i));
		}
		Str += ">";
	}
	return Str;
}

asIScriptFunction* FAngelscriptStaticJIT::GetSystemFactoryForTemplateStub(asIScriptFunction* Function)
{
	asCScriptFunction* Func = (asCScriptFunction*)Function;
	asCObjectType* InstType = Func->objectType;
	if (InstType == nullptr)
		return nullptr;
	asCObjectType* TemplType = InstType->templateBaseType;
	if (TemplType == nullptr)
		return nullptr;

	int32 FuncId = Func->id;
	for (int32 i = 0, Count = InstType->beh.constructors.GetLength(); i < Count; ++i)
	{
		if (InstType->beh.constructors[i] == FuncId)
			return Func->engine->scriptFunctions[TemplType->beh.constructors[i]];
	}

	for (int32 i = 0, Count = InstType->beh.factories.GetLength(); i < Count; ++i)
	{
		if (InstType->beh.factories[i] == FuncId)
			return Func->engine->scriptFunctions[TemplType->beh.constructors[i]];
	}

	ensure(false);
	return nullptr;
}

int FAngelscriptStaticJIT::CompileFunction(asIScriptFunction* ScriptFunction, asJITFunction* OutJITFunction)
{
#if AS_CAN_GENERATE_JIT
	// In generate mode, output the C++ that represents the script function
	if (bGenerateOutputCode)
	{
		GenerateCppCode(ScriptFunction);
		*OutJITFunction = nullptr;
		return 1;
	}
#endif

	*OutJITFunction = nullptr;

	// See if we can find a pre-registered jit entry function for this
	asCScriptFunction* Func = (asCScriptFunction*)ScriptFunction;
	asCModule* Module = (asCModule*)Func->module;
	asCObjectType* Class = Func->objectType;

	FGuid FunctionGuid;

	auto* PrecompiledData = FAngelscriptManager::Get().PrecompiledData;
	if (PrecompiledData == nullptr)
		return 1;

	// If we're compiling a temprate factory stub, look up the GUID
	// for the actual system factory function instead, and reference that function.
	if (auto* TemplateSystemFactory = GetSystemFactoryForTemplateStub(ScriptFunction))
	{
		if (!PrecompiledData->GetGuidForFunction(TemplateSystemFactory, FunctionGuid))
		{
			ensure(false);
			return 1;
		}
	}
	else
	{
		if (!PrecompiledData->GetGuidForFunction(Func, FunctionGuid))
			return 1;
	}

	auto& JITDatabase = FJITDatabase::Get();
	const TArray<asJITFunction>* EntryArray = JITDatabase.Functions.Find(FunctionGuid);
	if (EntryArray == nullptr)
		return 1;

	// Loop through all JIT entries and assign them
	*OutJITFunction = nullptr;

	asUINT BytecodeLength;
	asDWORD* BC = ScriptFunction->GetByteCode(&BytecodeLength);
	asDWORD* BC_End = BC + BytecodeLength;

	int32 JitEntryCount = 0;
	while (BC < BC_End)
	{
		// Check if this is a Jit Entry
		asEBCInstr Instr = (asEBCInstr)*(asBYTE*)BC;
		if (Instr == asBC_JitEntry)
		{
			if (EntryArray->Num() > JitEntryCount)
			{
				auto FunctionPtr = (*EntryArray)[JitEntryCount];
				if (FunctionPtr != nullptr)
				{
					// Jit entry found!
					asBC_PTRARG(BC) = (asPWORD)FunctionPtr;

					if (JitEntryCount == 0)
					{
						// The first becomes the jit function directly
						*OutJITFunction = FunctionPtr;
					}
				}
			}

			JitEntryCount += 1;
		}

		// Advance bytecode pointer
		int32 InstrSize = asBCTypeSize[asBCInfo[Instr].type];
		BC += InstrSize;
	}

	// Succesfully found pre-compiled c++ functions for this script function!
	return 0;
}

void FAngelscriptStaticJIT::ReleaseJITFunction(asJITFunction JITFunction)
{
	// Doesn't do anything, we can't exactly release C++ functions
}

#if AS_CAN_GENERATE_JIT
const FString STANDARD_HEADER =
TEXT("#include \"StaticJIT/StaticJITConfig.h\"\n")
#if UE_BUILD_DEBUGGAME
TEXT("#if UE_BUILD_DEBUGGAME\n")
#elif UE_BUILD_DEBUG
TEXT("#if UE_BUILD_DEBUG\n")
#elif UE_BUILD_DEVELOPMENT
TEXT("#if UE_BUILD_DEVELOPMENT\n")
#elif UE_BUILD_TEST
TEXT("#if UE_BUILD_TEST\n")
#elif UE_BUILD_SHIPPING
TEXT("#if UE_BUILD_SHIPPING\n")
#endif
TEXT("#ifndef AS_SKIP_JITTED_CODE\n\n")
;

const FString STANDARD_INCLUDES =
TEXT("#include \"StaticJIT/StaticJITHeader.h\"\n")
;

const FString STANDARD_FOOTER =
TEXT("#endif\n")
TEXT("#endif\n")
;

FJITFile& FAngelscriptStaticJIT::GetFile(asIScriptModule* Module)
{
	if (!JITFiles.Contains(Module))
	{
		auto File = MakeShared<FJITFile>();
		if (Module != nullptr)
		{
			FString ModuleSymbol = GetUniqueModuleName(*File, Module);
			File->Filename = FString::Printf(TEXT("%s.as.jit.cpp"), *ModuleSymbol);
			File->JITPrefix = TEXT("__AS_JIT__") + ModuleSymbol.Replace(TEXT("."), TEXT("_")) + TEXT("__");
		}
		else
		{
			File->Filename = TEXT("__no_module__.as.jit.cpp");
			File->JITPrefix = TEXT("__AS_JIT__NO_MODULE__");
		}

		JITFiles.Add(Module, File);
		return *File;
	}
	else
	{
		return *JITFiles[Module];
	}
}

FString FAngelscriptStaticJIT::GetUniqueFunctionName(FJITFile& File, asIScriptFunction* ScriptFunction, int32 EntryCount)
{
	FString BaseName;

	auto* ObjectType = ScriptFunction->GetObjectType();
	if (ObjectType != nullptr)
	{
		BaseName = TEXT("__AS_JIT__");
		BaseName += ANSI_TO_TCHAR(ObjectType->GetName());
		BaseName += TEXT("__");
		BaseName += ANSI_TO_TCHAR(ScriptFunction->GetName());
		BaseName += FString::Printf(TEXT("_%d"), EntryCount);
	}
	else
	{
		BaseName = File.JITPrefix + ANSI_TO_TCHAR(ScriptFunction->GetName());
		BaseName += FString::Printf(TEXT("_%d"), EntryCount);
	}

	FString Name;
	int Num = 0;
	do
	{
		Name = BaseName;
		if (Num != 0)
			Name += FString::Printf(TEXT("__%d"), Num);
		Num++;
	} while (UsedUniqueNames.Contains(Name));


	UsedUniqueNames.Add(Name);
	return Name;
}

FString FAngelscriptStaticJIT::GetUniqueLabelName(FJITFile& File, asIScriptFunction* ScriptFunction, int32 BCCount)
{
	FString BaseName;

	auto* ObjectType = ScriptFunction->GetObjectType();
	if (ObjectType != nullptr)
	{
		BaseName = TEXT("LABEL_");
		BaseName += ANSI_TO_TCHAR(ObjectType->GetName());
		BaseName += TEXT("__");
		BaseName += ANSI_TO_TCHAR(ScriptFunction->GetName());
		BaseName += FString::Printf(TEXT("_%d"), BCCount);
	}
	else
	{
		BaseName = TEXT("LABEL_");
		BaseName += ANSI_TO_TCHAR(ScriptFunction->GetName());
		BaseName += FString::Printf(TEXT("_%d"), BCCount);
	}

	FString Name;
	int Num = 0;
	do
	{
		Name = BaseName;
		if (Num != 0)
			Name += FString::Printf(TEXT("__%d"), Num);
		Num++;
	} while (UsedUniqueNames.Contains(Name));

	UsedUniqueNames.Add(Name);
	return Name;
}

FString FAngelscriptStaticJIT::GetUniqueModuleName(FJITFile& File, asIScriptModule* ScriptModule)
{
	FString BaseName = ANSI_TO_TCHAR(ScriptModule->GetName());

	int32 DotIndex;
	if (BaseName.FindLastChar((TCHAR)'.', DotIndex))
		BaseName = BaseName.Mid(DotIndex + 1);

	FString Name;
	int Num = 0;
	do
	{
		Name = BaseName;
		if (Num != 0)
			Name += FString::Printf(TEXT("__%d"), Num);
		Num++;
	} while (UsedUniqueNames.Contains(Name));

	UsedUniqueNames.Add(Name);
	return Name;
}

void FStaticJITContext::AdvanceBC(int32 AdvanceAmount)
{
	BC += AdvanceAmount;
}

void FStaticJITContext::AdvanceBC()
{
	asEBCInstr Instr = (asEBCInstr)*(asBYTE*)BC;
	int32 InstrSize = asBCTypeSize[asBCInfo[Instr].type];
	AdvanceBC(InstrSize);
}

asEBCInstr FStaticJITContext::GetInstr()
{
	return (asEBCInstr)*(asBYTE*)BC;
}

int32 FStaticJITContext::GetInstrSize()
{
	asEBCInstr Instr = (asEBCInstr)*(asBYTE*)BC;
	return asBCTypeSize[asBCInfo[Instr].type];
}

void FStaticJITContext::Line(const TCHAR* Content)
{
	FunctionContent.Add(FEntryContent{ Content, nullptr, 0, EEntryType::Line });
}

void FStaticJITContext::Entry(EEntryType Type)
{
	FunctionContent.Add(FEntryContent{ TEXT(""), nullptr, 0, Type });
}

int32 FStaticJITContext::GetBCOffset()
{
	return (int32)(BC - BC_EntryStart);
}

void FStaticJITContext::SyncRegs(int32 BCOffset)
{
	Entry(EEntryType::SyncRegs);
	Line("RETURN_REGS({0});", (GetBCOffset() + BCOffset));
}

void FStaticJITContext::SyncForSuspend()
{
	SyncRegs();
}

void FStaticJITContext::SyncForReturn()
{
	SyncStackLocals(false);
	SyncRegs();
}

void FStaticJITContext::SyncForSystemCall()
{
	CloseLocalState();
	SyncRegs();
}

void FStaticJITContext::SyncAfterSystemCall()
{
	Entry(EEntryType::ResyncRegs);
}

void FStaticJITContext::SyncForScriptCall(int32 BCOffset)
{
	CloseLocalState();
	SyncRegs(BCOffset);
}

void FStaticJITContext::SyncAfterScriptCall()
{
	Line("RECOPY_REGS();");
	Entry(EEntryType::ResyncRegs);
}

void FStaticJITContext::SyncForException()
{
	if (LocalStackSize != 0)
		Line("l_sp -= {0};", LocalStackSize);
	// We skip syncing stack values, the exception isn't going to
	// do anything with them anyway. (We hope)
	SyncRegs();
}

void FStaticJITContext::SyncForEngineCall()
{
	SyncRegs();
}

FString FStaticJITContext::AllocateLocalVariable(const ANSICHAR* Type)
{
	if (!bInLocalState)
	{
		Line("{");
		bInLocalState = true;
	}

	FString Name = FString::Printf(TEXT("LOCAL_%d"), LocalVariableCount++);
	Line("{0} {1};", Type, Name);
	return Name;
}

void FStaticJITContext::CloseLocalState()
{
	if (!bInLocalState)
		return;
	
	bInLocalState = false;
	SyncStackLocals(true);
	Line("}");
}

void FStaticJITContext::AddHeader(const FString& Header)
{
	File->Headers.Add(Header);
}

void FStaticJITContext::ReturnToAngelscriptVM()
{
	SyncForReturn();
	Line("return false;");
}

void FStaticJITContext::GenerateNewFunction(asIScriptFunction* InScriptFunction, int32 JITEntryCount)
{
	// Init the state for this entry
	BC_EntryStart = BC;
	UsageFlags = 0;
	ScriptFunction = InScriptFunction;

	// Generate the surrounding code for the new function
	check(FunctionHead.Len() == 0);
	check(FunctionFoot.Len() == 0);
	check(FunctionContent.Num() == 0);

	for (auto& Label : FunctionLabels)
		Label.bValid = false;

	FString FunctionName = JIT->GetUniqueFunctionName(*File, ScriptFunction, JITEntryCount);

	// Generate the actual C++ code for the main function
	FunctionHead += FString::Printf(TEXT("static bool %s(asSVMRegisters* Registers)\n{\n"), *FunctionName);
	FunctionHead += FString::Printf(TEXT("// == JitEntry at BC %d ==\n"), (asDWORD)(BC - BC_FunctionStart));

	Entry(EEntryType::InitRegs);
	Entry(EEntryType::InitState);

	FunctionFoot += TEXT("\n}\n");

	// Make sure we're registering the function to the JIT
	FunctionFoot += FString::Printf(TEXT("FStaticJITFunction %s_Register(FGuid(%d, %d, %d, %d), %d, &%s);\n\n"),
		*FunctionName,
		FunctionGuid.A,
		FunctionGuid.B,
		FunctionGuid.C,
		FunctionGuid.D,
		JITEntryCount,
		*FunctionName);
}

void FStaticJITContext::NewInstruction()
{
	int32 AbsBC = (int32)(BC - BC_FunctionStart);
	int32* LabelId = FunctionLabelAbsBCToLabelId.Find(AbsBC);
	if (LabelId != nullptr)
	{
		FLabel& Label = FunctionLabels[*LabelId];
		Label.bValid = true;

		CloseLocalState();
		Line("{0}:", Label.LabelName);
	}
}

FStaticJITContext::FLabel& FStaticJITContext::AddLabel(int32 RelativeBCOffset)
{
	int32 CurrentAbsBC = (int32)(BC - BC_FunctionStart);
	int32 TargetAbsBC = CurrentAbsBC + RelativeBCOffset;

	for (auto& ExistingLabel : FunctionLabels)
	{
		if (ExistingLabel.AbsBCLocation == TargetAbsBC)
		{
			return ExistingLabel;
		}
	}

	FLabel& NewLabel = FunctionLabels.Emplace_GetRef();
	NewLabel.LabelId = FunctionLabels.Num() - 1;
	NewLabel.AbsBCLocation = TargetAbsBC;
	NewLabel.LabelName = JIT->GetUniqueLabelName(*File, ScriptFunction, TargetAbsBC);
	NewLabel.bValid = false;

	FunctionLabelAbsBCToLabelId.Add(TargetAbsBC, NewLabel.LabelId);
	return NewLabel;
}

FStaticJITContext::FLabel& FStaticJITContext::GetLabel(int32 RelativeBCOffset)
{
	int32 CurrentAbsBC = (int32)(BC - BC_FunctionStart);
	int32 TargetAbsBC = CurrentAbsBC + RelativeBCOffset;

	for (auto& ExistingLabel : FunctionLabels)
	{
		if (ExistingLabel.AbsBCLocation == TargetAbsBC)
		{
			return ExistingLabel;
		}
	}

	check(false);
	return FunctionLabels[0];
}

void FStaticJITContext::Jump(FLabel& Label)
{
	FunctionContent.Add({TEXT(""), BC, Label.LabelId, EEntryType::Jump});
}

void FStaticJITContext::WriteOutFunction()
{
	File->Content.Add(FunctionHead);

	TArray<FEntryContent> ActualContent = MoveTemp(FunctionContent);
	FunctionContent.Empty();

	int32 Index = 0;
	int32 Count = ActualContent.Num();

	asDWORD* SavedBC;
	auto StartSubGenerateAt = [&](asDWORD* SubBC)
	{
		SavedBC = BC;
		BC = SubBC;
	};

	auto FinishSubGenerate = [&]()
	{
		Count += FunctionContent.Num();
		ActualContent.Insert(MoveTemp(FunctionContent), Index+1);
		FunctionContent.Empty();
		BC = SavedBC;
	};

	for (; Index < Count; ++Index)
	{
		const FEntryContent& Entry = ActualContent[Index];
		switch(Entry.Type)
		{
		case EEntryType::InitRegs:
			File->Content.Add(TEXT("INIT_REGS();\n"));
			if((UsageFlags & BU_l_valueRegister) != 0)
				File->Content.Add(TEXT("INIT_VALUE_REGISTER();\n"));
			if((UsageFlags & BU_l_objectRegister) != 0)
				File->Content.Add(TEXT("INIT_OBJECT_REGISTER();\n"));
		break;
		case EEntryType::InitState:
			for (FStateVar& Var : StateVars)
				File->Content.Add(FString::Printf(TEXT("%s %s;\n"), *Var.Type, *Var.Name));
		break;
		case EEntryType::SyncRegs:
			if((UsageFlags & BU_l_fp_write) != 0)
				File->Content.Add(TEXT("RETURN_FP();\n"));
			if((UsageFlags & BU_l_valueRegister) != 0)
				File->Content.Add(TEXT("RETURN_VALUE_REGISTER();\n"));
			if((UsageFlags & BU_l_objectRegister) != 0)
				File->Content.Add(TEXT("RETURN_OBJECT_REGISTER();\n"));
		break;
		case EEntryType::ResyncRegs:
			if((UsageFlags & BU_l_valueRegister) != 0)
				File->Content.Add(TEXT("RECOPY_VALUE_REGISTER();\n"));
			if((UsageFlags & BU_l_objectRegister) != 0)
				File->Content.Add(TEXT("RECOPY_OBJECT_REGISTER();\n"));
		break;
		case EEntryType::Line:
			File->Content.Add(Entry.Line + TEXT("\n"));
		break;
		case EEntryType::Jump:
		{
			FLabel& Label = FunctionLabels[Entry.Id];
			if (Label.bValid)
			{
				File->Content.Add(FString::Printf(TEXT("goto %s;\n"), *Label.LabelName));
			}
			else
			{
				// Label wasn't in this entry, return to the angelscript VM to handle the jump instead
				StartSubGenerateAt(Entry.BC);
				Line("// Jump outside of Entry, returning to VM");
				ReturnToAngelscriptVM();
				FinishSubGenerate();
			}
		}
		break;
		}
	}
	File->Content.Add(FunctionFoot);

	check(FunctionContent.Num() == 0);
	FunctionHead.Empty();
	FunctionFoot.Empty();
	FunctionContent.Empty();
	StateVars.Empty();
}

FString FStaticJITContext::BCValue_Ptr()
{
	return Format("*(asPWORD*)(l_bc_entry + {0})", GetBCOffset() + 1);
}

FString FStaticJITContext::BCValue_DWord(int32 Offset)
{
	return Format("*(asDWORD*)(l_bc_entry + {0})", GetBCOffset() + 1 + Offset);
}

FString FStaticJITContext::BCConstant_QWord()
{
	return FString::Printf(TEXT("(asQWORD)0x%llxu"), asBC_PTRARG(BC));
}

FString FStaticJITContext::BCConstant_DWord(int32 Offset)
{
	return FString::Printf(TEXT("(asDWORD)0x%xu"), asBC_DWORDARG(BC + Offset));
}

FString FStaticJITContext::VArg(int32 ArgumentIndex)
{
	if (ArgumentIndex == 0)
	{
		return VAddress(asBC_SWORDARG0(BC));
	}
	else if (ArgumentIndex == 1)
	{
		return VAddress(asBC_SWORDARG1(BC));
	}
	else if (ArgumentIndex == 2)
	{
		return VAddress(asBC_SWORDARG2(BC));
	}
	else
	{
		check(false);
		return TEXT("");
	}
}

FString FStaticJITContext::VAddress(short VariableOffset)
{
	return FString::Printf(TEXT("V_ADDRESS(%d)"), VariableOffset);
}

void FStaticJITContext::SyncStackLocals(bool bClearLocalStack)
{
	if (LocalStack.Num() != 0)
	{
		Line("// Sync Locals to Stack");
		Line("l_sp -= {0};", LocalStackSize);

		int32 Offset = 0;
		for(int32 i = LocalStack.Num() - 1; i >= 0; --i)
		{
			FStackLocal& Local = LocalStack[i];

			if (Local.DWords == 1)
				Line("*(asDWORD*)(l_sp + {0}) = (asDWORD)({1});", Offset, Local.VarName);
			else if(Local.DWords == 2)
				Line("*(asQWORD*)(l_sp + {0}) = (asQWORD)({1});", Offset, Local.VarName);

			Offset += Local.DWords;
		}

		if (bClearLocalStack)
		{
			LocalStack.Empty();
			LocalStackSize = 0;
		}
	}
}

void FStaticJITContext::Push(bool bIsStatic, int32 DWords, const TCHAR* Value)
{
	LocalStackSize += DWords;

	const ANSICHAR* Type = (DWords == 1 ? "asDWORD" : "asQWORD");
	FString LocalVar = AllocateLocalVariable(Type);
	Line("{0} = ({1})({2});", LocalVar, Type, Value);
	LocalStack.Add(FStackLocal{ DWords, LocalVar, bIsStatic });
}

void FStaticJITContext::AssumeTopOfStackNonNull()
{
	if (LocalStack.Num() == 0)
		return;
	Line("SCRIPT_ASSUME_NOT_NULL({0})", LocalStack.Last().VarName);
}

void FStaticJITContext::Pop(int32 DWords)
{
	while (DWords > 0 && LocalStackSize > 0)
	{
		int32 PopDWords = LocalStack.Last().DWords;
		check(DWords >= PopDWords);
		LocalStackSize -= PopDWords;
		DWords -= PopDWords;
		LocalStack.Pop(false);
	}

	if (DWords > 0) 
		Line("l_sp += {0};", DWords);
}

FString FStaticJITContext::StackAddress_At(int32 DWordOffset)
{
	if (DWordOffset < LocalStackSize)
	{
		for(int32 i = LocalStack.Num() - 1; i >= 0; --i)
		{
			FStackLocal& Local = LocalStack[i];
			if (DWordOffset == 0)
				return Format("(&{0})", Local.VarName);

			DWordOffset -= Local.DWords;
			check(DWordOffset >= 0); // Something went wrong, we're getting an offset that isn't aligned to a variable
		}

		check(false); // Why not on stack?
		return TEXT("");
	}
	else
	{
		return Format("(l_sp + {0})", (DWordOffset - LocalStackSize));
	}
}

void FStaticJITContext::AddStateVar(const FString& InType, const FString& InName)
{
	for (FStateVar& Var : StateVars)
	{
		if (Var.Name == InName)
		{
			check(Var.Type == InType);
			return;
		}
	}

	StateVars.Add({InType, InName});
}

void FAngelscriptStaticJIT::GenerateCppCode(asIScriptFunction* ScriptFunction)
{
	auto* PrecompiledData = FAngelscriptManager::Get().PrecompiledData;
	if (PrecompiledData == nullptr)
	{
		ensure(false);
		return;
	}

	FGuid Guid = PrecompiledData->CreateFunctionGuid(ScriptFunction);

	// If we're generating for a template factory stub, only generate
	// once, and then record that we did in our precompiled data.
	if (auto* TemplateSystemFactory = GetSystemFactoryForTemplateStub(ScriptFunction))
	{
		FJITDatabase& DB = FJITDatabase::Get();
		asIScriptFunction** GenFunction = DB.TemplateStubMap.Find(TemplateSystemFactory);
		if (GenFunction != nullptr)
		{
			// Don't generate this stub, we already have another matching one
			return;
		}

		// Continue generating for this function, and mark it for 
		// use as a template stub.
		DB.TemplateStubMap.Add(TemplateSystemFactory, ScriptFunction);
		PrecompiledData->StoreTemplateFactoryGuid(TemplateSystemFactory, Guid);
	}

	FJITFile& File = GetFile(ScriptFunction->GetModule());

	FString Code;

	asUINT BytecodeLength;

	FStaticJITContext Context;
	Context.FunctionGuid = Guid;
	Context.ScriptFunction = ScriptFunction;
	Context.File = &File;
	Context.JIT = this;
	Context.BC = ScriptFunction->GetByteCode(&BytecodeLength);
	Context.BC_FunctionStart = Context.BC;
	Context.BC_End = Context.BC + BytecodeLength;

	while (Context.BC < Context.BC_End)
	{
		asEBCInstr Instr = Context.GetInstr();
		FAngelscriptBytecode& Bytecode = FAngelscriptBytecode::GetBytecode(Instr);
		Bytecode.PrePass(Context);
		Context.AdvanceBC();
	}

	// Reset the context after the pre-pass
	Context.BC = Context.BC_FunctionStart;

	int32 JitEntryCount = 0;
	while (Context.BC < Context.BC_End)
	{
		asEBCInstr Instr = Context.GetInstr();
		if (!Context.bHasEnteredJIT)
		{
			if (Instr == asBC_JitEntry)
			{
				// Start a new function 
				Context.GenerateNewFunction(ScriptFunction, JitEntryCount);
				Context.bHasEnteredJIT = true;
				Context.AdvanceBC();
				JitEntryCount += 1;
				continue;
			}
			else
			{
				// Skip past this bytecode
				Context.AdvanceBC();
				continue;
			}
		}
		else if (Instr == asBC_JitEntry)
		{
			// Skip this jit entry, we're still generating code
			JitEntryCount += 1;
		}

		FAngelscriptBytecode& Bytecode = FAngelscriptBytecode::GetBytecode(Instr);
		Context.NewInstruction();
		Context.UsageFlags |= Bytecode.GetUsageFlags(Context);

		Bytecode.WriteDebugComment(Context);
		if (Bytecode.Implement(Context))
		{
			// Increment bytecode pointer past this instruction, we implemented it
			Context.AdvanceBC();
		}
		else
		{
			// Bytecode wasn't implemented, return back to the angelscript VM
			Context.CloseLocalState();

			const ANSICHAR* InstrName = asBCInfo[Instr].name;
			Context.Line("// UNSUPPORTED: {0}", ANSI_TO_TCHAR(InstrName));

			Context.ReturnToAngelscriptVM();
			Context.bHasEnteredJIT = false;
			Context.WriteOutFunction();
		}
	}

	// Return to the AS VM for the last time at the end of the function
	if (Context.bHasEnteredJIT)
	{
		Context.CloseLocalState();
		Context.ReturnToAngelscriptVM();
		Context.WriteOutFunction();
	}
}

void FAngelscriptStaticJIT::WriteOutputCode()
{
	FString GenDir = FPaths::RootDir() / TEXT("AS_JITTED_CODE");

	// Delete and recreate the folder so we don't keep any old code
	auto& FileManager =	IFileManager::Get();
	if (FileManager.DirectoryExists(*GenDir))
		FileManager.DeleteDirectory(*GenDir, false, true);
	FileManager.MakeDirectory(*GenDir, true);

	// Write each file we have generate code for
	for(auto ModuleElem : JITFiles)
	{
		FJITFile& File = *ModuleElem.Value;
		FString FullFilename = GenDir / File.Filename;

		FString FullContent = STANDARD_HEADER;
		for (const FString& Content : File.Headers)
			FullContent.Append(Content+"\n");
		FullContent += STANDARD_INCLUDES;
		FullContent.Append(TEXT("\n\n"));
		for (const FString& Content : File.Content)
			FullContent.Append(Content);
		FullContent += STANDARD_FOOTER;

		FFileHelper::SaveStringToFile(FullContent, *FullFilename);
	}
}
#endif // AS_CAN_GENERATE_JIT
