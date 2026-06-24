#pragma once
#include "CoreMinimal.h"

#include "AngelscriptInclude.h"

#include "StartAngelscriptHeaders.h"
#include "as_string.h"
#include "EndAngelscriptHeaders.h"

#include "StaticJIT/StaticJITConfig.h"

struct FJITDatabase
{
	TMap<FGuid, TArray<asJITFunction>> Functions;
	TMap<asIScriptFunction*, asIScriptFunction*> TemplateStubMap;
	static FJITDatabase& Get();
};

#if AS_CAN_GENERATE_JIT
struct FJITFile
{
	FString Filename;
	FString JITPrefix;
	TArray<FString> Content;
	TSet<FString> Headers;
};

struct FStaticJITContext
{
	FGuid FunctionGuid;
	asIScriptFunction* ScriptFunction = nullptr;
	asDWORD* BC_FunctionStart = nullptr;
	asDWORD* BC_EntryStart = nullptr;
	asDWORD* BC_End = nullptr;
	asDWORD* BC = nullptr;

	struct FAngelscriptStaticJIT* JIT = nullptr;
	FJITFile* File = nullptr;
	bool bHasEnteredJIT = false;
	asITypeInfo* LastPushedTypeInfo = nullptr;

	enum class EEntryType : uint8
	{
		Line,
		InitRegs,
		InitState,
		SyncRegs,
		Jump,
		ResyncRegs,
	};

	struct FEntryContent
	{
		FString Line;
		asDWORD* BC;
		int32 Id;
		EEntryType Type;
	};

	FString FunctionHead;
	TArray<FEntryContent> FunctionContent;
	FString FunctionFoot;

	struct FLabel
	{
		int32 LabelId;
		int32 AbsBCLocation;
		FString LabelName;
		bool bValid = false;
	};
	
	TArray<FLabel> FunctionLabels;
	TMap<int32, int32> FunctionLabelAbsBCToLabelId;
	FLabel& AddLabel(int32 RelativeBCOffset);
	FLabel& GetLabel(int32 RelativeBCOffset);

	void NewInstruction();

	int32 UsageFlags = 0;

	void AdvanceBC(int32 AdvanceAmount);
	void AdvanceBC();
	int32 GetBCOffset();

	asEBCInstr GetInstr();
	int32 GetInstrSize();

	void ReturnToAngelscriptVM();

	void GenerateNewFunction(asIScriptFunction* ScriptFunction, int32 JITEntryCount);
	void WriteOutFunction();

	void SyncRegs(int32 BCOffset = 0);
	void SyncForSuspend();
	void SyncForReturn();
	void SyncForSystemCall();
	void SyncAfterSystemCall();
	void SyncForException();
	void SyncForEngineCall();
	void SyncForScriptCall(int32 BCOffset);
	void SyncAfterScriptCall();

	bool bInLocalState = false;
	int32 LocalVariableCount = 0;
	FString AllocateLocalVariable(const ANSICHAR* Type);

	void CloseLocalState();

	void AddHeader(const FString& Header);

	// * Retrieve values from bytecode instructions
	FString BCValue_Ptr();
	FString BCValue_DWord(int32 Offset = 0);
	FString BCConstant_QWord();
	FString BCConstant_DWord(int32 Offset = 0);

	// * Local variable management
	FString VArg(int32 ArgumentIndex);
	FString VAddress(short VariableOffset);

	// * Stack management
	struct FStackLocal
	{
		int32 DWords;
		FString VarName;
		bool bIsStatic;
	};

	TArray<FStackLocal> LocalStack;
	int32 LocalStackSize = 0;

	void SyncStackLocals(bool bClearLocalStack);

	void AssumeTopOfStackNonNull();

	void Push(bool bIsStatic, int32 DWords, const TCHAR* Value);
	void Pop(int32 DWords);

	template<typename... Args>
	void PushPtr(bool bIsStatic, const ANSICHAR* Fmt, Args... InArgs)
	{
		Push(bIsStatic, 2, *Format(Fmt, InArgs...));
	}

	template<typename... Args>
	void PushQWord(bool bIsStatic, const ANSICHAR* Fmt, Args... InArgs)
	{
		Push(bIsStatic, 2, *Format(Fmt, InArgs...));
	}

	template<typename... Args>
	void PushDWord(bool bIsStatic, const ANSICHAR* Fmt, Args... InArgs)
	{
		Push(bIsStatic, 1, *Format(Fmt, InArgs...));
	}

	void PopPtr()
	{
		Pop(2);
	}

	FString StackAddress_At(int32 DWordOffset);

	// * Entry State Vars
	struct FStateVar
	{
		FString Type;
		FString Name;
	};

	TArray<FStateVar> StateVars;

	void AddStateVar(const FString& Type, const FString& Name);


	// * Code Output
	void Entry(EEntryType Type);

	void Line(const TCHAR* Content);

	void Line(const ANSICHAR* Content)
	{
		Line(ANSI_TO_TCHAR(Content));
	}

	void LexToArgs(TArray<FStringFormatArg>& OrdArgs)
	{
	}

	template<typename HeadType>
	void LexToArgs(TArray<FStringFormatArg>& OrdArgs, HeadType InArg)
	{
		OrdArgs.Add(FStringFormatArg(InArg));
	}

	template<typename HeadType, typename... Args>
	void LexToArgs(TArray<FStringFormatArg>& OrdArgs, HeadType InArg, Args... InArgs)
	{
		LexToArgs(OrdArgs, InArg);
		LexToArgs(OrdArgs, InArgs...);
	}

	template<typename... Args>
	void Line(const ANSICHAR* Content, Args... InArgs)
	{
		Line(*Format(Content, InArgs...));
	}

	template<typename... Args>
	FString Format(const ANSICHAR* Fmt, Args... InArgs)
	{
		FString FmtStr = ANSI_TO_TCHAR(Fmt);

		TArray<FStringFormatArg> OrdArgs;
		LexToArgs(OrdArgs, InArgs...);

		return FString::Format(*FmtStr, OrdArgs);
	}

	// * Jumps
	void Jump(FLabel& ToLabel);
};
#endif

struct FAngelscriptStaticJIT : public asIJITCompiler
{
	asIScriptFunction* GetSystemFactoryForTemplateStub(asIScriptFunction* Function);

	// Interface for asIJITCompiler
	int CompileFunction(asIScriptFunction* ScriptFunction, asJITFunction* OutJITFunction) override;
    void ReleaseJITFunction(asJITFunction JITFunction) override;

#if AS_CAN_GENERATE_JIT
	bool bGenerateOutputCode = false;
	TMap<asIScriptModule*, TSharedPtr<FJITFile>> JITFiles;
	TSet<FString> UsedUniqueNames;

	FJITFile& GetFile(asIScriptModule* Module);
	FString GetUniqueFunctionName(FJITFile& File, asIScriptFunction* Function, int32 EntryCount);
	FString GetUniqueLabelName(FJITFile& File, asIScriptFunction* Function, int32 BCCount);
	FString GetUniqueModuleName(FJITFile& File, asIScriptModule* Module);

	void GenerateCppCode(asIScriptFunction* ScriptFunction);
	void WriteOutputCode();
#endif
};