#include "AngelscriptPreprocessor.h"

#include "GameFramework/Actor.h"
#include "Misc/ScopedSlowTask.h"

#include "Helper_CommentFormat.h"

#include "AngelscriptType.h"

#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"

#define XXH_PRIVATE_API
#include "Hash/xxhash.h"

FAngelscriptPreprocessor::FAngelscriptPreprocessor(const FString& ScriptRootDir)
	: RootDirectory(ScriptRootDir)
{
	PreprocessorFlags.Add(TEXT("EDITOR"), WITH_EDITOR && !IsRunningCommandlet() && !IsRunningGame());
	PreprocessorFlags.Add(TEXT("RELEASE"), UE_BUILD_SHIPPING || UE_BUILD_TEST);
	PreprocessorFlags.Add(TEXT("TEST"), !UE_BUILD_SHIPPING);

#if WITH_EDITOR
	if (FAngelscriptManager::bSimulateCooked)
		PreprocessorFlags.Add(TEXT("EDITOR"), false);
#endif
}

TArray<TSharedRef<FAngelscriptModuleDesc>> FAngelscriptPreprocessor::GetModulesToCompile()
{
	ensureMsgf(bIsPreprocessed, TEXT("Must preprocess before retrieving modules."));

	TArray<TSharedRef<FAngelscriptModuleDesc>> OutArray;
	for (auto& File : Files)
		OutArray.AddUnique(File.Module.ToSharedRef());

	return OutArray;
}

FString FAngelscriptPreprocessor::FilenameToModuleName(const FString& Filename)
{
	return Filename.Replace(TEXT(".as"), TEXT("")).Replace(TEXT("/"), TEXT("."));
}

void FAngelscriptPreprocessor::AddFile(const FString& RelativeFilename)
{
	if (!ensureMsgf(!bIsPreprocessed, TEXT("Cannot add files after preprocessing is done.")))
		return;

	FString AbsoluteFilename = RootDirectory / RelativeFilename;

	FFile& File = Files.AddDefaulted_GetRef();

	TSharedRef<FAngelscriptModuleDesc> Module = MakeShared<FAngelscriptModuleDesc>();
	Module->ModuleName = FilenameToModuleName(RelativeFilename);

	File.Module = Module;
	File.AbsoluteFilename = AbsoluteFilename;
	File.RelativeFilename = RelativeFilename;

	int32 Tries = 0;
	for (; Tries < 5; ++Tries)
	{
		if (FFileHelper::LoadFileToString(File.RawCode, *AbsoluteFilename))
			break;

		UE_LOG(Angelscript, Warning, TEXT("Unable to open script file %s, retrying."), *AbsoluteFilename);
		FPlatformProcess::Sleep(0.2f);
	}

	if (Tries >= 5)
		UE_LOG(Angelscript, Warning, TEXT("Unable to open script file %s after 5 tries. Treating file as deleted."), *AbsoluteFilename);
}

bool FAngelscriptPreprocessor::Preprocess()
{
	FScopedSlowTask SlowTask(1.f, FText::FromString("Script Preprocessing"));
	SlowTask.EnterProgressFrame(1.f);

	FAngelscriptScopeTimer Timer(TEXT("preprocessing"));
	if (!ensureMsgf(!bIsPreprocessed, TEXT("Can only preprocess once.")))
		return false;

	// First step, parse into chunks
	for (FFile& File : Files)
		ParseIntoChunks(File);

	// Put the files in the correct order to satisfy imports
	TArray<FFile> SortedFiles;
	for (FFile& File : Files)
		ProcessImports(File, SortedFiles, nullptr);
	Files = SortedFiles;

	// Early out if there were errors during importing
	if (bHasError)
		return false;

	// Record which classes are created by the angelscript code
	for (FFile& File : Files)
		DetectClasses(File);

	// Early out if there were errors during detection
	if (bHasError)
		return false;

	// Analyze the classes in the files
	for (FFile& File : Files)
		AnalyzeClasses(File);

	// Process found macros in the chunks
	for (FFile& File : Files)
		ProcessMacros(File);

	// Process any delegate signatures we have
	for (FFile& File : Files)
		ProcessDelegates(File);

	// Process any class default statements
	for (FFile& File : Files)
	{
		for(FChunk& Chunk : File.ChunkedCode)
		{
			ProcessDefaults(File, Chunk);
		}
	}

	// Process any composable settings tags
	for (FFile& File : Files)
	{
		for (FChunk& Chunk : File.ChunkedCode)
		{
			ProcessComposableSettings(File, Chunk);
		}
	}

	// Condense the chunks back into final processed code
	for (FFile& File : Files)
		CondenseFromChunks(File);

	// Run post-processing steps
	for (FFile& File : Files)
	{
		PostProcessRangeBasedFor(File);
		PostProcessLiteralSettings(File);
	}

	// Add the processed code into the module
	for (FFile& File : Files)
	{
		FAngelscriptModuleDesc::FCodeSection Section;
		Section.RelativeFilename = File.RelativeFilename;
		Section.AbsoluteFilename = File.AbsoluteFilename;
		Section.Code = File.ProcessedCode;
		Section.CodeHash = 0;

		if (File.ProcessedCode.Len() > 0)
		{
			Section.CodeHash = XXH64(&File.ProcessedCode[0], File.ProcessedCode.Len() * sizeof(TCHAR), 0);
			File.Module->CodeHash ^= Section.CodeHash;
		}

		File.Module->Code.Emplace(MoveTemp(Section));
	}

	bIsPreprocessed = true;
	return !bHasError;
}

void FAngelscriptPreprocessor::ProcessImports(FFile& File, TArray<FFile>& OutSortedFiles, FImportChain* PrevChain)
{
	if (File.bImportsResolved)
		return;

	// If there is a circular import loop, we should show a nice message
	if (File.bIsResolvingImports)
	{
		FileWideError(File, FString::Printf(TEXT("Detected circular import of module %s. Import chain:"), *File.Module->ModuleName));
		while (PrevChain != nullptr)
		{
			FileWideError(File, FString::Printf(TEXT("   => %s"), *PrevChain->File->Module->ModuleName));
			PrevChain = PrevChain->Previous;
		}
		bHasError = true;
		return;
	}
	
	FImportChain Chain;
	Chain.File = &File;
	Chain.Previous = PrevChain;

	File.bIsResolvingImports = true;

	for (FImport& ImportDesc : File.Imports)
	{
		// Check if we're currently preprocessing the file that contains this module or not
		FFile* ProcessingModule = nullptr;
		for (FFile& OtherFile : Files)
		{
			if (OtherFile.Module->ModuleName == ImportDesc.ModuleName)
			{
				ProcessingModule = &OtherFile;
				break;
			}
		}

		if (ProcessingModule != nullptr)
		{
			// Need to make sure the module we're importing is resolved first
			ProcessImports(*ProcessingModule, OutSortedFiles, &Chain);
		}

		File.Module->ImportedModules.Add(ImportDesc.ModuleName);
		ReplaceWithBlank(File.ChunkedCode[ImportDesc.ChunkIndex], ImportDesc.StartPosInChunk, ImportDesc.EndPosInChunk+1);
	}

	File.bImportsResolved = true;

	// All our imports have been addded to the list now, so we should add ourselves
	OutSortedFiles.Add(File);
}

static FString GetReturnInit(const FString& ReturnType)
{
	static bool bHaveInitMap = false;
	static TMap<FString, FString> InitMap;

	if (!bHaveInitMap)
	{
		// We need to initialize primitive return values so AS doesn't
		// think we are leaving them uninitialized.
		InitMap.Add(TEXT("bool"), TEXT(" = false"));
		InitMap.Add(TEXT("int"), TEXT(" = 0"));
		InitMap.Add(TEXT("int16"), TEXT(" = 0"));
		InitMap.Add(TEXT("int32"), TEXT(" = 0"));
		InitMap.Add(TEXT("int64"), TEXT(" = 0"));
		InitMap.Add(TEXT("int8"), TEXT(" = 0"));
		InitMap.Add(TEXT("uint"), TEXT(" = 0"));
		InitMap.Add(TEXT("uint16"), TEXT(" = 0"));
		InitMap.Add(TEXT("uint32"), TEXT(" = 0"));
		InitMap.Add(TEXT("uint64"), TEXT(" = 0"));
		InitMap.Add(TEXT("float"), TEXT(" = 0.f"));
		InitMap.Add(TEXT("double"), TEXT(" = 0.0"));
		bHaveInitMap = true;
	}

	FString* ReturnInit = InitMap.Find(ReturnType);
	if (ReturnInit != nullptr)
		return *ReturnInit;
	return TEXT("");
}

FString FAngelscriptPreprocessor::GetPushArgumentSuffix(const FString& Type)
{
	if (Type.Contains(TEXT("<")))
	{
		// Template types are always passed using the generic push argument syntax
		return TEXT("");
	}

	FString PushType = Type;
	PushType.RemoveFromStart(TEXT("const "));
	PushType.RemoveFromEnd(TEXT("&"));
	PushType.TrimStartAndEndInline();

	// If we don't have a specialization for this type, call the generic push functions
	if(!FAngelscriptManager::Get().BoundBlueprintEventArgumentSpecializations.Contains(PushType))
	{
		return TEXT("");
	}

	PushType = TEXT("__") + PushType;
	return PushType;
}

void FAngelscriptPreprocessor::ProcessDelegates(FFile& File)
{
	for (FDelegateDesc& Delegate : File.Delegates)
	{
		FString GeneratedCode;

		FChunk& Chunk = File.ChunkedCode[Delegate.ChunkIndex];

		int32 NameEnd = Delegate.BracketPos;
		int32 NameStart = NameEnd - 1;
		while (
			(Chunk.Content[NameStart] >= 'a' && Chunk.Content[NameStart] <= 'z')
			|| (Chunk.Content[NameStart] >= 'A' && Chunk.Content[NameStart] <= 'Z')
			|| (Chunk.Content[NameStart] >= '9' && Chunk.Content[NameStart] <= '9')
			|| Chunk.Content[NameStart] == '_')
		{
			NameStart -= 1;
			if (NameStart <= Delegate.StartPosInChunk)
				break;
		}

		FString DelegateName = Chunk.Content.Mid(NameStart+1, NameEnd-NameStart-1);

		auto Desc = MakeShared<FAngelscriptDelegateDesc>();
		Desc->LineNumber = Delegate.FileLineNumber;
		Desc->DelegateName = DelegateName;
		Desc->bIsMulticast = Delegate.bIsMulticast;
		File.Module->Delegates.Add(Desc);

		FMacro FakeMacro;
		FakeMacro.NameStartPos = NameStart-1;
		FakeMacro.NameEndPos = NameEnd;

		GeneratedCode += FString::Printf( TEXT("struct %s {") , *DelegateName);

		if (Delegate.bIsMulticast)
		{
			GeneratedCode += TEXT("_FMulticastScriptDelegate _Inner;");
		}
		else
		{
			GeneratedCode += TEXT("_FScriptDelegate _Inner;");
		}

		GeneratedCode += FString::Printf(TEXT("%s() {}"), *DelegateName);
		GeneratedCode += FString::Printf(TEXT("%s(const %s& Other) { this = Other; }"), *DelegateName, *DelegateName);
		GeneratedCode += FString::Printf(TEXT("%s& opAssign(const %s& Other) { _Inner = Other._Inner; return this; }"), *DelegateName, *DelegateName);

		TArray<FString> ArgumentNames;
		TArray<FString> ArgumentTypes;
		FString Arguments = ExtractArgumentList(Chunk, FakeMacro, ArgumentNames, ArgumentTypes);
		FString ReturnType = ExtractReturnType(Chunk, FakeMacro);
		ReturnType.RemoveFromStart(TEXT("delegate "));
		ReturnType.RemoveFromStart(TEXT("event "));

		FString PushArgumentCode;
		for (int32 ArgIndex = 0, ArgCount = ArgumentNames.Num(); ArgIndex < ArgCount; ++ArgIndex)
		{
			const FString& Arg = ArgumentNames[ArgIndex];
			const bool bIsRefArgument = ArgumentTypes[ArgIndex].Contains(TEXT("&"));
			if (bIsRefArgument)
			{
				const bool bIsConstRefArgument = ArgumentTypes[ArgIndex].Contains(TEXT("const "));
				PushArgumentCode += FString::Printf(TEXT(" __Evt_PushArgumentRef%s(%s, %s);"),
					*GetPushArgumentSuffix(ArgumentTypes[ArgIndex]),
					*Arg,
					bIsConstRefArgument ? TEXT("true") : TEXT("false"));
			}
			else
				PushArgumentCode += FString::Printf(TEXT(" __Evt_PushArgument%s(%s);"),
					*GetPushArgumentSuffix(ArgumentTypes[ArgIndex]),
					*Arg);
		}

		bool bHaveReturn = ReturnType != TEXT("void");

		if (Delegate.bIsMulticast)
		{
			GeneratedCode += FString::Printf(TEXT("%s Broadcast(%s) const {"), *ReturnType, *Arguments);
			GeneratedCode += TEXT("if (!_Inner.IsBound()) return;");
			GeneratedCode += PushArgumentCode;
			GeneratedCode += TEXT(" __Evt_ExecuteDelegate(_Inner);");
			GeneratedCode += TEXT("}");

			GeneratedCode += TEXT("void AddUFunction(UObject Object, const FName& FunctionName) { _Inner.AddUFunction(Object, FunctionName, __DelegateSignature(this)); }");
			GeneratedCode += TEXT("void AddUFunction(const FName& FunctionName) { _Inner.AddUFunction(FunctionName, __DelegateSignature(this)); }");

			GeneratedCode += TEXT("void Unbind(UObject Object, const FName& FunctionName) { _Inner.Unbind(Object, FunctionName); }");
			GeneratedCode += TEXT("void UnbindObject(UObject Object) { _Inner.UnbindObject(Object); }");
		}
		else
		{
			FString GeneratedReturn;
			FString GeneratedBody;

			if (bHaveReturn)
			{
				GeneratedReturn += FString::Printf(TEXT(" %s ReturnValue%s;"),
					*ReturnType, *GetReturnInit(ReturnType));
				GeneratedBody += FString::Printf(TEXT("__Evt_ReturnInto%s(ReturnValue);"),
					*GetPushArgumentSuffix(ReturnType));
			}

			GeneratedBody += PushArgumentCode;
			GeneratedBody += TEXT(" __Evt_ExecuteDelegate(_Inner);");
			if (bHaveReturn)
				GeneratedBody += TEXT(" return ReturnValue;");
			GeneratedBody += TEXT("}");

			GeneratedCode += FString::Printf(TEXT("%s Execute(%s) const {"), *ReturnType, *Arguments);
			GeneratedCode += GeneratedReturn;
			if (bHaveReturn)
				GeneratedCode += TEXT("if (!_Inner.IsBound()) { Throw(\"Executing unbound delegate.\"); return ReturnValue; }");
			else
				GeneratedCode += TEXT("if (!_Inner.IsBound()) { Throw(\"Executing unbound delegate.\"); return; }");
			GeneratedCode += GeneratedBody;

			GeneratedCode += FString::Printf(TEXT("%s ExecuteIfBound(%s) const {"), *ReturnType, *Arguments);
			GeneratedCode += GeneratedReturn;
			if (bHaveReturn)
				GeneratedCode += TEXT("if (!_Inner.IsBound()) { return ReturnValue; }");
			else
				GeneratedCode += TEXT("if (!_Inner.IsBound()) { return; }");
			GeneratedCode += GeneratedBody;

			GeneratedCode += TEXT("void BindUFunction(UObject Object, const FName& FunctionName) { _Inner.BindUFunction(Object, FunctionName, __DelegateSignature(this)); }");
			GeneratedCode += TEXT("void BindUFunction(const FName& FunctionName) { _Inner.BindUFunction(FunctionName, __DelegateSignature(this)); }");
			GeneratedCode += TEXT("UObject GetUObject() const { return _Inner.GetUObject(); }");
			GeneratedCode += TEXT("FName GetFunctionName() const { return _Inner.GetFunctionName(); }");

			GeneratedCode += FString::Printf(TEXT("%s(UObject Object, const FName& FunctionName) { _Inner.BindUFunction(Object, FunctionName, __DelegateSignature(this)); }"), *DelegateName);
		}

		GeneratedCode +=
			TEXT("bool IsBound() const { return _Inner.IsBound(); }")
			TEXT("void Clear() { _Inner.Clear(); }")
			TEXT("};");

		File.GeneratedCode.Add(GeneratedCode);

		ReplaceWithBlank(File.ChunkedCode[Delegate.ChunkIndex], Delegate.StartPosInChunk, Delegate.EndPosInChunk+1);
	}
}

void FAngelscriptPreprocessor::DetectClasses(FFile& File)
{
	for (FChunk& Chunk : File.ChunkedCode)
	{
		if (Chunk.Type == EChunkType::Class)
			DetectClasses(File, Chunk);
		else if (Chunk.Type == EChunkType::Struct)
			DetectClasses(File, Chunk);
	}
}

bool FAngelscriptPreprocessor::IsPreprocessingModule(const FString& ModuleName)
{
	for (auto& File : Files)
	{
		if (File.Module.IsValid() && File.Module->ModuleName == ModuleName)
			return true;
	}
	return false;
}

static FName PP_NAME_ToolTip("ToolTip");
void FAngelscriptPreprocessor::DetectClasses(FFile& File, FChunk& Chunk)
{
	static const FRegexPattern ClassPattern(TEXT("(class|struct)\\s+([A-Za-z0-9_]+)(\\s*:\\s*[A-Za-z0-9_]+)?"));

	FRegexMatcher MatchClass(ClassPattern, Chunk.Content);
	if (!ensureMsgf(MatchClass.FindNext(), TEXT("Class code chunk did not include a valid class declaration???")))
		return;

	FString ClassName = MatchClass.GetCaptureGroup(2);

	// Add the class into the output module
	TSharedRef<FAngelscriptClassDesc> ClassDesc = MakeShared<FAngelscriptClassDesc>();
	ClassDesc->LineNumber = Chunk.FileLineNumber;
	ClassDesc->ClassName = ClassName;

#if WITH_EDITOR
	if (Chunk.Comment.Len() != 0)
		ClassDesc->Meta.Add(PP_NAME_ToolTip, FormatCommentForToolTip(Chunk.Comment));
#endif

	if (Chunk.Type == EChunkType::Struct)
		ClassDesc->bIsStruct = true;

	// Determine the direct superclass of this type
	ClassDesc->SuperClass = MatchClass.GetCaptureGroup(3);
	if (ClassDesc->SuperClass.Len() == 0)
	{
		if (!ClassDesc->bIsStruct)
		{
			// No superclass specified on a non-struct means this is a type of UObject
			ClassDesc->SuperClass = TEXT("UObject");
		}
	}
	else
	{
		// Remove the colon from the superclass definition
		ClassDesc->SuperClass = ClassDesc->SuperClass.TrimStartAndEnd();
		ClassDesc->SuperClass.RemoveFromStart(TEXT(":"));
		ClassDesc->SuperClass = ClassDesc->SuperClass.TrimStart();
	}

	Chunk.ClassDesc = ClassDesc;
	File.Module->Classes.Add(ClassDesc);

	// Make sure that a class with this name is valid to add
	TSharedPtr<FAngelscriptClassDesc> ExistingClass;
	TSharedPtr<FAngelscriptModuleDesc> ExistingModule;

	ExistingClass = FAngelscriptManager::Get().GetClass(ClassName, &ExistingModule);

	if (ExistingClass.IsValid())
	{
		// If we're not preprocessing this module, and the class already exists, error.
		if (!IsPreprocessingModule(ExistingModule->ModuleName))
		{
			ChunkError(File, Chunk, FString::Printf(TEXT("Cannot declare class %s in module %s. A class with this name already exists in module %s."),
				*ClassName, *File.Module->ModuleName, *ExistingModule->ModuleName));
			bHasError = true;
		}
		else
		{
			// Check if another module we're preprocessing already contains this class
			for (auto& OtherFile : Files)
			{
				if (OtherFile.Module == File.Module)
					continue;

				if (OtherFile.Module->GetClass(ClassName).IsValid())
				{
					ChunkError(File, Chunk, FString::Printf(TEXT("Cannot declare class %s in module %s. A class with this name already exists in module %s."),
						*ClassName, *File.Module->ModuleName, *OtherFile.Module->ModuleName));
					bHasError = true;
				}
			}
		}
	}

	PreprocessingClasses.Add(ClassDesc->ClassName, ClassDesc);

	// Genarate the script chunk containing the static class global variable that will be set
	// to the correct class by AngelscriptClassGenerator later.
	if (Chunk.Type == EChunkType::Class)
	{
		FString ClassVar = FString::Printf(TEXT("__StaticClass_%s"), *ClassDesc->ClassName);
		ClassDesc->StaticClassGlobalVariableName = ClassVar;

		File.GeneratedCode.Add(FString::Printf(TEXT("UClass %s; namespace %s { UClass StaticClass() { return %s; } }"),
			*ClassVar, *ClassDesc->ClassName, *ClassVar));
	}
}

TSharedPtr<FAngelscriptClassDesc> FAngelscriptPreprocessor::GetOrCreateStaticsClass(FFile& File)
{
	if (File.StaticsClass.IsValid())
		return File.StaticsClass;

	FString ClassName = TEXT("Module_");
	ClassName += MakeIdentifier(File.Module->ModuleName);
	ClassName += TEXT("Statics");

	TSharedRef<FAngelscriptClassDesc> ClassDesc = MakeShared<FAngelscriptClassDesc>();
	ClassDesc->ClassName = ClassName;
	ClassDesc->SuperClass = TEXT("UObject");
	ClassDesc->bIsStaticsClass = true;
	ClassDesc->bSuperIsCodeClass = true;
	ClassDesc->CodeSuperClass = UObject::StaticClass();
	ClassDesc->Meta.Add(TEXT("NotBlueprintable"), TEXT("true"));
	ClassDesc->Meta.Add(TEXT("IsBlueprintBase"), TEXT("false"));

	File.Module->Classes.Add(ClassDesc);
	PreprocessingClasses.Add(ClassDesc->ClassName, ClassDesc);

	File.StaticsClass = ClassDesc;
	return ClassDesc;
}

void FAngelscriptPreprocessor::AnalyzeClasses(FFile& File)
{
	for (FChunk& Chunk : File.ChunkedCode)
	{
		if (Chunk.Type == EChunkType::Class)
			AnalyzeClasses(File, Chunk);
		else if (Chunk.Type == EChunkType::Struct)
			AnalyzeStructs(File, Chunk);
	}
}

void FAngelscriptPreprocessor::AnalyzeClasses(FFile& File, FChunk& Chunk)
{
	auto ClassDesc = Chunk.ClassDesc;
	if (!ClassDesc.IsValid())
		return;

	// Determine our first code class parent
	ResolveSuperClass(ClassDesc);

	// If inheriting from a code class we should remove the inheritance from the script
	if (ClassDesc->bSuperIsCodeClass)
	{
		static const FRegexPattern ClassPattern(TEXT("(class|struct)\\s+([A-Za-z0-9_]+)(\\s*:\\s*[A-Za-z0-9_]+)?"));

		FRegexMatcher MatchClass(ClassPattern, Chunk.Content);
		if (!ensureMsgf(MatchClass.FindNext(), TEXT("Class code chunk did not include a valid class declaration???")))
			return;

		int32 InheritBeginPos = MatchClass.GetCaptureGroupBeginning(3);
		int32 InheritEndPos = MatchClass.GetCaptureGroupEnding(3);

		if (InheritBeginPos != -1)
		{
			for (int32 Pos = InheritBeginPos; Pos < InheritEndPos; ++Pos)
				Chunk.Content[Pos] = ' ';
		}
	}

	// Add some auto-generated static functions for the class type
	if (Chunk.Type == EChunkType::Class)
	{
		FString GeneratedStatics;
		GeneratedStatics += FString::Printf(TEXT("namespace %s {"), *ClassDesc->ClassName);

		bool bHasStatics = false;
		if (ClassDesc->CodeSuperClass->IsChildOf(AActor::StaticClass()))
		{
			GeneratedStatics += FString::Printf(
				TEXT("\n void GetAll(TArray<%s>& OutActors) {")
				TEXT("__Actor_GetAllByClass(%s, OutActors);")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			GeneratedStatics += FString::Printf(
				TEXT("\n %s Spawn(const FVector& Location = FVector::ZeroVector,")
				TEXT(" const FRotator& Rotation = FRotator::ZeroRotator,")
				TEXT(" const FName& Name = NAME_None, bool bDeferredSpawn = false, ULevel Level = nullptr) {")
				TEXT("return Cast<%s>(SpawnActor(%s, Location, Rotation, Name, bDeferredSpawn, Level));")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			bHasStatics = true;
		}
		else if (ClassDesc->CodeSuperClass->IsChildOf(UActorComponent::StaticClass()))
		{
			GeneratedStatics += FString::Printf(
				TEXT("\n %s Get(AActor Actor, FName WithName = NAME_None) {")
				TEXT("%s Value; __Actor_GetComponentByClass(Actor, %s, Value, WithName); return Value;")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			GeneratedStatics += FString::Printf(
				TEXT("\n %s GetOrCreate(AActor Actor, FName WithName = NAME_None) {")
				TEXT("%s Value; __Actor_GetOrCreateComponentByClass(Actor, %s, Value, WithName); return Value;")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			GeneratedStatics += FString::Printf(
				TEXT("\n %s Create(AActor Actor, FName WithName = NAME_None) {")
				TEXT("%s Value; __Actor_CreateComponentByClass(Actor, %s, Value, WithName); return Value;")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			GeneratedStatics += FString::Printf(
				TEXT("\n void GetAll(AActor Actor, TArray<%s>& OutComponents) {")
				TEXT("__Actor_GetAllComponentsByClass(Actor, %s, OutComponents);")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			bHasStatics = true;
		}
		else if (ClassDesc->CodeSuperClass != nullptr && ClassDesc->CodeSuperClass->GetName().StartsWith(TEXT("HazeLocomotionFeature")))
		{
			//TODO: This is HAZE-specific preprocessing, but harmless otherwise

			GeneratedStatics += FString::Printf(
				TEXT("\n %s Get(AHazeCharacter Character) {")
				TEXT("if(Character != nullptr) {")
				TEXT("UHazeCharacterSkeletalMeshComponent Mesh = Cast<UHazeCharacterSkeletalMeshComponent>(Character.Mesh);")
				TEXT("if(Mesh != nullptr) { return Cast<%s>(Mesh.GetFeatureByClass(%s)); }")
				TEXT("}")
				TEXT("return nullptr;")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);

			GeneratedStatics += FString::Printf(
				TEXT("\n bool GetAsTotem(AHazePlayerCharacter Player, %s& BodyAsset, %s& HeadAsset) {")
				TEXT("UHazeLocomotionFeatureBase Body; UHazeLocomotionFeatureBase Head; bool bIsValid = false;")
				TEXT("if(Player != nullptr){")
				TEXT("bIsValid = Player.GetTotemBodyPartFeaturesByClass(%s, Head, Body);")
				TEXT("BodyAsset = Cast<%s>(Body);")
				TEXT("HeadAsset = Cast<%s>(Head);}")
				TEXT("return bIsValid;")
				TEXT("}"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName,
				*ClassDesc->ClassName,
				*ClassDesc->ClassName
			);

			bHasStatics = true;
		}

		GeneratedStatics += TEXT("}");

		if (bHasStatics)
			File.GeneratedCode.Add(GeneratedStatics);
	}
}

void FAngelscriptPreprocessor::AnalyzeStructs(FFile& File, FChunk& Chunk)
{
	auto ClassDesc = Chunk.ClassDesc;
	if (!ClassDesc.IsValid())
		return;

	// Structs cannot inherit from anything
	if (ClassDesc->SuperClass.Len() != 0)
	{
		ChunkError(File, Chunk, FString::Printf(TEXT("Error parsing script struct %s. Structs may not inherit from anything."), *ClassDesc->ClassName));
		bHasError = true;
	}
}

void FAngelscriptPreprocessor::ProcessMacros(FFile& File)
{
	for (FChunk& Chunk : File.ChunkedCode)
	{
		for (FMacro& Macro : Chunk.Macros)
		{
			if (Macro.Type == EMacroType::Function)
				ProcessFunctionMacro(File, Chunk, Macro);
			else if (Macro.Type == EMacroType::Property)
				ProcessPropertyMacro(File, Chunk, Macro);
			else if (Macro.Type == EMacroType::Class)
				ProcessClassMacro(File, Chunk, Macro);
		}

		// We do this last of the chunk to make sure whole chunk and all functions within etc. has been processed
		VerifyPropertySpecifiers(File, Chunk.ClassDesc);
	}
}

void FAngelscriptPreprocessor::ProcessDefaults(FFile& File, FChunk& Chunk)
{
	if (Chunk.Defaults.Num() == 0)
		return;

	ProcessReplacements(File, Chunk);

	FString GeneratedDefaults;
	GeneratedDefaults += TEXT("void __InitDefaults() {");
	
	int32 PlacementStart = -1;
	int32 PlacementEnd = -1;

	for (FDefaultsCode& Code : Chunk.Defaults)
	{
		int32 EndPos = Code.StartPos;
		while (EndPos < Chunk.Content.Len() && Chunk.Content[EndPos] != '\n')
			++EndPos;

		FString DefaultsLine = Chunk.Content.Mid(Code.StartPos + 8, EndPos - Code.StartPos - 8).TrimStartAndEnd();
		StripCommentsFromLine(DefaultsLine);
		GeneratedDefaults += DefaultsLine;

		if (PlacementStart == -1)
		{
			PlacementStart = Code.StartPos;
			PlacementEnd = EndPos;
		}
		else
		{
			ReplaceWithBlank(Chunk, Code.StartPos, EndPos);
		}
	}

	GeneratedDefaults += TEXT("}");
	Chunk.ClassDesc->DefaultsCode = GeneratedDefaults;

	ReplaceInChunk(Chunk, PlacementStart, PlacementEnd, GeneratedDefaults);
}


void FAngelscriptPreprocessor::ReplaceWithBlank(FChunk& Chunk, int32 StartPos, int32 EndPos)
{
	if (!Chunk.Content.IsValidIndex(StartPos) || !Chunk.Content.IsValidIndex(EndPos))
		return;
	for (int32 Pos = StartPos; Pos < EndPos; ++Pos)
		Chunk.Content[Pos] = ' ';
}

void FAngelscriptPreprocessor::ReplaceInChunk(FChunk& Chunk, int32 StartPos, int32 EndPos, const FString& Replacement)
{
	Chunk.Replacements.Add({StartPos, EndPos, Replacement});
}

struct FSpecifier
{
	FName Name;
	FString Value;
	TArray<FSpecifier> List;
};

static TArray<FSpecifier> ParseSpecifiers(const FString& Str, int32 Start = 0, int32 End = -1);
static FSpecifier ParseSpecifier(const FString& Str, int32 Start = 0, int32 End = -1)
{
	int32 EqPos = Str.Find(TEXT("="), ESearchCase::IgnoreCase, ESearchDir::FromStart, Start);
	int32 BrPos = Str.Find(TEXT("("), ESearchCase::IgnoreCase, ESearchDir::FromStart, Start);

	if (EqPos >= End)
		EqPos = -1;
	if (BrPos >= End)
		BrPos = -1;

	FSpecifier Spec;

	if (EqPos != -1 && (BrPos == -1 || BrPos > EqPos))
	{
		// Parse the equals sign
		int32 EndBrPos = -1;
		if (BrPos != -1)
			EndBrPos = Str.Find(TEXT(")"), ESearchCase::IgnoreCase, ESearchDir::FromEnd, End);

		Spec.Name = *Str.Mid(Start, EqPos-Start).TrimStartAndEnd();

		if (BrPos != -1 && EndBrPos != -1 && EndBrPos > BrPos)
		{
			Spec.List = ParseSpecifiers(Str, BrPos+1, EndBrPos);
		}
		else
		{
			Spec.Value = Str.Mid(EqPos+1, End-EqPos-1).TrimStartAndEnd().TrimQuotes();
		}
	}
	else
	{
		// Single term
		Spec.Name = *Str.Mid(Start, End-Start).TrimStartAndEnd();
	}

	return Spec;
}

TArray<FSpecifier> ParseSpecifiers(const FString& Str, int32 Start, int32 End)
{
	if (End == -1)
		End = Str.Len();

	int32 BracketDepth = 0;
	TArray<FSpecifier> Specs;

	bool bInQuotes = false;

	int32 TermPos = Start;
	for (int32 Pos = Start; Pos < End; ++Pos)
	{
		int16 Char = Str[Pos];
		switch (Char)
		{
			case '(':
				if(!bInQuotes)
					BracketDepth += 1;
			break;
			case ')':
				if (!bInQuotes)
					BracketDepth -= 1;
			break;
			case '"':
				bInQuotes = !bInQuotes;
			break;
			case ',':
				if (BracketDepth == 0 && !bInQuotes)
				{
					Specs.Add(ParseSpecifier(Str, TermPos, Pos));
					TermPos = Pos + 1;
				}
			break;
		}
	}

	if (TermPos < End)
		Specs.Add(ParseSpecifier(Str, TermPos, End));
	return Specs;
}

static FName PP_NAME_BlueprintCallable("BlueprintCallable");
static FName PP_NAME_NotBlueprintCallable("NotBlueprintCallable");
static FName PP_NAME_BlueprintPure("BlueprintPure");
static FName PP_NAME_BlueprintEvent("BlueprintEvent");
static FName PP_NAME_NetFunction("NetFunction");
static FName PP_NAME_NetMulticast("NetMulticast");
static FName PP_NAME_NetClient("Client");
static FName PP_NAME_NetServer("Server");
static FName PP_NAME_Unreliable("Unreliable");
static FName PP_NAME_BlueprintOverride("BlueprintOverride");
static FName PP_NAME_Meta("Meta");
static FName PP_NAME_DisplayName("DisplayName");
static FName PP_NAME_Keywords("Keywords");
static FName PP_NAME_Category("Category");
static FName PP_NAME_DevFunction("DevFunction");
static FName PP_NAME_CallInEditor("CallInEditor");
static FName PP_NAME_ForcedAssets("ForcedAssets");
static FName PP_NAME_BlueprintAuthorityOnly("BlueprintAuthorityOnly");

void FAngelscriptPreprocessor::ProcessFunctionMacro(FFile& File, FChunk& Chunk, FMacro& Macro)
{
	// Create the function descriptor
	auto FunctionDesc = MakeShared<FAngelscriptFunctionDesc>();
	FunctionDesc->LineNumber = Macro.FileLineNumber;

	TSharedPtr<FAngelscriptClassDesc> ClassDesc;
	if (Chunk.Type == EChunkType::Global)
	{
		// Global functions should go in a specially generated static class
		FunctionDesc->bIsStatic = true;
		ClassDesc = GetOrCreateStaticsClass(File);
	}
	else
	{
		ClassDesc = Chunk.ClassDesc;
	}

	ClassDesc->Methods.Add(FunctionDesc);

	// Structs cannot have functions
	if (ClassDesc->bIsStruct)
	{
		MacroError(File, Macro, FString::Printf(TEXT("Error parsing script struct %s. Structs may not have any UFUNCTION()s."), *ClassDesc->ClassName));
		bHasError = true;
	}

	// UFUNCTIONs are blueprintcallable by default
	FunctionDesc->bBlueprintCallable = true;
	FunctionDesc->FunctionName = Macro.Name;
	FunctionDesc->ScriptFunctionName = Macro.Name;

#if WITH_EDITOR
	if(Macro.Comment.Len() != 0)
		FunctionDesc->Meta.Add(PP_NAME_ToolTip, FormatCommentForToolTip(Macro.Comment));
#endif

	bool bHadNotCallable = false;
	bool bHadCallable = false;

	TArray<FSpecifier> Specs = ParseSpecifiers(Macro.Arguments);
	for (auto& Spec : Specs)
	{
		if (Spec.Name == PP_NAME_BlueprintCallable)
		{
			FunctionDesc->bBlueprintCallable = true;
			bHadCallable = true;
		}
		else if (Spec.Name == PP_NAME_NotBlueprintCallable)
		{
			FunctionDesc->bBlueprintCallable = false;
			bHadNotCallable = true;
		}
		else if (Spec.Name == PP_NAME_BlueprintPure)
		{
			FunctionDesc->bBlueprintCallable = true;
			FunctionDesc->bBlueprintPure = true;
		}
		else if (Spec.Name == PP_NAME_BlueprintEvent)
		{
			if (FunctionDesc->bIsStatic)
			{
				MacroError(File, Macro, FString::Printf(TEXT("Global UFUNCTION() %s may not be marked BlueprintEvent."), *FunctionDesc->FunctionName));
				bHasError = true;
				continue;
			}

			if (FunctionDesc->bBlueprintOverride)
			{
				MacroError(File, Macro, FString::Printf(TEXT("UFUNCTION() %s cannot be both BlueprintEvent and BlueprintOverride."), *FunctionDesc->FunctionName));
				bHasError = true;
				continue;
			}

			bool bAlreadyHasWrapper = FunctionDesc->bBlueprintEvent;

			if (!bHadCallable)
				FunctionDesc->bBlueprintCallable = false;
			FunctionDesc->bBlueprintEvent = true;
			FunctionDesc->bCanOverrideEvent = true;

			if (!bAlreadyHasWrapper)
			{
				// Generate the blueprint event caller wrapper function
				GenerateBlueprintEventWrapper(File, Chunk, Macro, FunctionDesc);

				// Suffix the script function name so it doesn't collide
				FunctionDesc->ScriptFunctionName += TEXT("_Implementation");
			}
		}
#if WITH_ANGELSCRIPT_HAZE
		else if (Spec.Name == PP_NAME_NetFunction)
		{

			if (FunctionDesc->bBlueprintOverride)
			{
				MacroError(File, Macro, FString::Printf(TEXT("UFUNCTION() %s cannot be both NetFunction and BlueprintOverride."), *FunctionDesc->FunctionName));
				bHasError = true;
				continue;
			}

			bool bAlreadyHasWrapper = FunctionDesc->bBlueprintEvent;

			if (!bHadNotCallable)
				FunctionDesc->bBlueprintCallable = true;

			FunctionDesc->bBlueprintEvent = true;
			FunctionDesc->bNetFunction = true;

			if (!bAlreadyHasWrapper)
			{
				// Set it as not blueprint overridable unless we also have BlueprintEvent
				FunctionDesc->bCanOverrideEvent = false;

				// Generate the blueprint event caller wrapper function
				GenerateBlueprintEventWrapper(File, Chunk, Macro, FunctionDesc);

				// Suffix the script function name so it doesn't collide
				FunctionDesc->ScriptFunctionName += TEXT("_Implementation");
			}
		}
		else if (Spec.Name == PP_NAME_DevFunction)
		{
			FunctionDesc->bDevFunction = true;
		}
#else
		else if (Spec.Name == PP_NAME_NetMulticast || Spec.Name == PP_NAME_NetServer || Spec.Name == PP_NAME_NetClient)
		{

			if (FunctionDesc->bBlueprintOverride)
			{
				MacroError(File, Macro, FString::Printf(TEXT("UFUNCTION() %s cannot be both NetFunction and BlueprintOverride."), *FunctionDesc->FunctionName));
				bHasError = true;
				continue;
			}

			bool bAlreadyHasWrapper = FunctionDesc->bBlueprintEvent;

			if (!bHadNotCallable)
				FunctionDesc->bBlueprintCallable = true;

			FunctionDesc->bBlueprintEvent = true;
			FunctionDesc->bNetMulticast = Spec.Name == PP_NAME_NetMulticast;
			FunctionDesc->bNetClient = Spec.Name == PP_NAME_NetClient;
			FunctionDesc->bNetServer = Spec.Name == PP_NAME_NetServer;

			if (!bAlreadyHasWrapper)
			{
				// Set it as not blueprint overridable unless we also have BlueprintEvent
				FunctionDesc->bCanOverrideEvent = false;

				// Generate the blueprint event caller wrapper function
				GenerateBlueprintEventWrapper(File, Chunk, Macro, FunctionDesc);

				// Suffix the script function name so it doesn't collide
				FunctionDesc->ScriptFunctionName += TEXT("_Implementation");
			}
		}
		else if (Spec.Name == PP_NAME_BlueprintAuthorityOnly)
		{
			FunctionDesc->bBlueprintAuthorityOnly = true;
		}
#endif
		else if (Spec.Name == PP_NAME_Unreliable)
		{
			FunctionDesc->bUnreliable = true;
		}
		else if (Spec.Name == PP_NAME_BlueprintOverride)
		{
			if (FunctionDesc->bIsStatic)
			{
				MacroError(File, Macro, FString::Printf(TEXT("Global UFUNCTION() %s may not be BlueprintOverride."), *FunctionDesc->FunctionName));
				bHasError = true;
				continue;
			}

			if (FunctionDesc->bBlueprintEvent)
			{
				MacroError(File, Macro, FString::Printf(TEXT("UFUNCTION() %s cannot be both BlueprintEvent and BlueprintOverride."), *FunctionDesc->FunctionName));
				bHasError = true;
				continue;
			}

			if (!bHadCallable)
				FunctionDesc->bBlueprintCallable = false;

			FunctionDesc->bBlueprintEvent = true;
			FunctionDesc->bBlueprintOverride = true;

			// Don't need a wrapper here, wrapper will already be
			// inherited from the parent class, whether it is AS or Code.

			// Suffix the script function name so it doesn't collide
			FunctionDesc->ScriptFunctionName += TEXT("_Implementation");
		}
		else if (Spec.Name == PP_NAME_CallInEditor)
		{
			FunctionDesc->Meta.Add(Spec.Name, TEXT("true"));
		}
		else if (
			   Spec.Name == PP_NAME_Category
			|| Spec.Name == PP_NAME_Keywords
			|| Spec.Name == PP_NAME_ToolTip
			|| Spec.Name == PP_NAME_DisplayName
		){
			FunctionDesc->Meta.Add(Spec.Name, Spec.Value);
		}
		else if (Spec.Name == PP_NAME_Meta)
		{
			for (auto& Elem : Spec.List)
			{
				FunctionDesc->Meta.Add(Elem.Name, Elem.Value);
			}
		}
		else if (Spec.Name == PP_NAME_ForcedAssets)
		{
			FString AssetsMeta;
			for (auto& Elem : Spec.List)
			{
				if (AssetsMeta.Len() != 0)
					AssetsMeta += TEXT(";");
				AssetsMeta += FString::Printf(TEXT("%s=%s"), *Elem.Name.ToString(), *Elem.Value);
			}

			FunctionDesc->Meta.Add(PP_NAME_ForcedAssets, AssetsMeta);
		}
		else
		{
			MacroError(File, Macro, FString::Printf(TEXT("Unknown function specifier %s on method %s::%s."),
				*Spec.Name.ToString(), *ClassDesc->ClassName, *FunctionDesc->ScriptFunctionName));
			bHasError = true;
		}
	}

	// Replace the script function name if we need to
	if (FunctionDesc->ScriptFunctionName != Macro.Name)
		ReplaceInChunk(Chunk, Macro.NameStartPos, Macro.NameEndPos, FunctionDesc->ScriptFunctionName);

	// Blank out the actual macro from the code angelscript reads
	ReplaceWithBlank(Chunk, Macro.MacroStartPos, Macro.MacroEndPos);
}

const static FName NAME_ComposeSettingsOnto("ComposeSettingsOnto");
const static FName NAME_EditCondition("EditCondition");
const static FName NAME_InlineEditConditionToggle("InlineEditConditionToggle");
const static FName NAME_NoCompose("NoCompose");
const static FName NAME_CustomCompose("CustomCompose");
const static FName NAME_ComposedStruct("ComposedStruct");
void FAngelscriptPreprocessor::ProcessComposableSettings(FFile& File, FChunk& Chunk)
{
	//TODO: This is HAZE-specific preprocessing, but harmless otherwise

	if (Chunk.Type != EChunkType::Class && Chunk.Type != EChunkType::Struct)
		return;

	auto ClassDesc = Chunk.ClassDesc;

	// If the class has compile errors then we don't have a classdesc.
	if (!ClassDesc.IsValid())
		return;

	FString ComposeOntoClass;
	bool bIsDataAsset = false;

	if (Chunk.Type == EChunkType::Class)
	{
		FString* ComposeMeta = ClassDesc->Meta.Find(NAME_ComposeSettingsOnto);
		if (ComposeMeta != nullptr)
		{
			ComposeOntoClass = *ComposeMeta;
			bIsDataAsset = true;
		}
	}
	else if (Chunk.Type == EChunkType::Struct)
	{
		if (ClassDesc->Meta.Contains(NAME_ComposedStruct))
		{
			ComposeOntoClass = ClassDesc->ClassName;
		}
	}

	if (ComposeOntoClass.Len() == 0)
		return;

	// Find the class desc for our compose onto type
	TSharedPtr<FAngelscriptClassDesc> ComposeOntoDesc;

	ComposeOntoDesc = GetClassDescFor(ComposeOntoClass);
	if (!ComposeOntoDesc.IsValid())
		ComposeOntoDesc = FAngelscriptManager::Get().GetClass(ComposeOntoClass);

	if (!ComposeOntoDesc.IsValid())
	{
		ChunkError(File, Chunk, FString::Printf(TEXT("Error in class %s in module %s: Could not find class %s to compose onto."),
			*ClassDesc->ClassName, *File.Module->ModuleName, *ComposeOntoClass));
		bHasError = true;
		return;
	}

	FString ComposeCode;
	FString PropertyCode;
	FString StaticsCode;

	TArray<TSharedRef<FAngelscriptPropertyDesc>> NewProperties;

	// Generate code for any properties added by the script class
	for (auto Property : ClassDesc->Properties)
	{
		if (Property->Meta.Contains(NAME_NoCompose))
			continue;

		const FString& PropertyName = Property->PropertyName;
		const FString& PropertyLiteralType = Property->LiteralType;

		if (Property->Meta.Contains(NAME_ComposedStruct))
		{
			ComposeCode += FString::Printf(
				TEXT("%s.ComposeOnto(Base.%s);"),
				*Property->PropertyName, *Property->PropertyName);

			StaticsCode += FString::Printf(
				TEXT(" void Apply%s(AHazeActor Actor, %s NewValue, UObject Instigator, EHazeSettingsPriority Priority = EHazeSettingsPriority::Script) {")
				TEXT("auto TransientSettings = %s::TakeTransientSettings(Actor, Instigator, Priority);")
				TEXT("TransientSettings.%s = NewValue;")
				TEXT("Actor.ReturnTransientSettings(TransientSettings);")
				TEXT("} "),
				*PropertyName,
				*PropertyLiteralType,
				*ClassDesc->ClassName,
				*PropertyName,
				*PropertyName
			);

			StaticsCode += FString::Printf(
				TEXT(" void Clear%s(AHazeActor Actor, UObject Instigator, EHazeSettingsPriority Priority = EHazeSettingsPriority::Script) {")
				TEXT("auto TransientSettings = %s::TakeTransientSettings(Actor, Instigator, Priority);")
				TEXT("TransientSettings.%s = %s();")
				TEXT("Actor.ReturnTransientSettings(TransientSettings);")
				TEXT("} "),
				*PropertyName,
				*ClassDesc->ClassName,
				*PropertyName,
				*PropertyLiteralType
			);
			continue;
		}

		// Generate the edit condition bool for the property
		FString EditConditionPropertyName = TEXT("bOverride_");
		EditConditionPropertyName += PropertyName;

		auto CondProp = MakeShared<FAngelscriptPropertyDesc>();
		CondProp->PropertyName = EditConditionPropertyName;
		CondProp->bBlueprintReadable = true;
		CondProp->bBlueprintWritable = true;
		CondProp->bVisible = true;
		CondProp->bEditableOnDefaults = true;
		CondProp->bEditableOnInstance = true;
		CondProp->Meta.Add(NAME_InlineEditConditionToggle, TEXT("true"));

		NewProperties.Add(CondProp);
		PropertyCode += FString::Printf(TEXT("bool %s = false; "), *EditConditionPropertyName);

		// Set the property to be hidden by an edit condition
		Property->Meta.Add(NAME_EditCondition, EditConditionPropertyName);

		// Add the compose call to the compose function
		FString* ComposeCall = Property->Meta.Find(NAME_CustomCompose);
		if (ComposeCall == nullptr)
		{
			ComposeCode += FString::Printf(
				TEXT("if(%s) { Base.%s = %s; }; "),
				*EditConditionPropertyName,
				*PropertyName, *PropertyName);
		}
		else
		{
			ComposeCode += FString::Printf(
				TEXT("if(%s) { %s(Base.%s, %s); }; "),
				*EditConditionPropertyName,
				**ComposeCall,
				*PropertyName, *PropertyName);
		}

		// Add the statics to set and clear it on an actor
		if (bIsDataAsset)
		{
			StaticsCode += FString::Printf(
				TEXT(" void Set%s(AHazeActor Actor, %s NewValue, UObject Instigator, EHazeSettingsPriority Priority = EHazeSettingsPriority::Script) {")
				TEXT("auto TransientSettings = %s::TakeTransientSettings(Actor, Instigator, Priority);")
				TEXT("TransientSettings.bOverride_%s = true;")
				TEXT("TransientSettings.%s = NewValue;")
				TEXT("Actor.ReturnTransientSettings(TransientSettings);")
				TEXT("} "),
				*PropertyName,
				*PropertyLiteralType,
				*ClassDesc->ClassName,
				*PropertyName,
				*PropertyName
			);

			StaticsCode += FString::Printf(
				TEXT(" void Clear%s(AHazeActor Actor, UObject Instigator, EHazeSettingsPriority Priority = EHazeSettingsPriority::Script) {")
				TEXT("auto TransientSettings = %s::TakeTransientSettings(Actor, Instigator, Priority);")
				TEXT("TransientSettings.bOverride_%s = false;")
				TEXT("Actor.ReturnTransientSettings(TransientSettings);")
				TEXT("} "),
				*PropertyName,
				*ClassDesc->ClassName,
				*PropertyName
			);
		}
	}

	ClassDesc->Properties.Append(NewProperties);

	// Write out all the generated code and stick it in the class
	if (bIsDataAsset)
	{
		// Generate the FAngelscriptFunctionDesc for the function we're about to override
		auto FuncDesc = MakeShared<FAngelscriptFunctionDesc>();
		FuncDesc->FunctionName = TEXT("_Internal_ComposeOnto");
		FuncDesc->ScriptFunctionName = TEXT("_Internal_ComposeOnto");
		FuncDesc->bBlueprintCallable = false;
		FuncDesc->bBlueprintOverride = true;

		ClassDesc->Methods.Add(FuncDesc);

		// We should also call the super's compose function, to compose any properties we inherited
		if (!ClassDesc->bSuperIsCodeClass)
			ComposeCode += TEXT(" Super::_Internal_ComposeOnto(GenericBase);");

		FString Code = FString::Printf(
			TEXT("%s; void _Internal_ComposeOnto(UHazeComposableSettings GenericBase) const")
			TEXT("{ auto Base = Cast<%s>(GenericBase); %s }"),
			*PropertyCode,
			*ComposeOntoClass,
			*ComposeCode
		);
		ReplaceInChunk(Chunk, Chunk.Content.Len()-1, Chunk.Content.Len()-1, Code);
	}
	else
	{
		FString Code = FString::Printf(
			TEXT("%s; void ComposeOnto(%s& Base) const")
			TEXT("{ %s }"),
			*PropertyCode,
			*ComposeOntoClass,
			*ComposeCode
		);
		ReplaceInChunk(Chunk, Chunk.Content.Len()-1, Chunk.Content.Len()-1, Code);
	}

	// Set the composable settings type on the class
	ClassDesc->ComposeOntoClass = ComposeOntoDesc;

	// Generate a static function to get this data asset from an actor using the
	// component without manually casting.
	if (bIsDataAsset)
	{
		if (ComposeOntoClass == ClassDesc->ClassName)
		{
			StaticsCode += FString::Printf(
				TEXT("%s GetSettings(AHazeActor Actor) { return Cast<%s>(Actor.GetSettings(%s)); }"),
				*ClassDesc->ClassName,
				*ClassDesc->ClassName,
				*ClassDesc->StaticClassGlobalVariableName
			);
		}

		StaticsCode += FString::Printf(
			TEXT("%s TakeTransientSettings(AHazeActor Actor, UObject Instigator, EHazeSettingsPriority Priority = EHazeSettingsPriority::Script) { return Cast<%s>(Actor.TakeTransientSettings(%s, Instigator, Priority)); }"),
			*ClassDesc->ClassName,
			*ClassDesc->ClassName,
			*ClassDesc->StaticClassGlobalVariableName
		);

		File.GeneratedCode.Add(FString::Printf(
			TEXT("namespace %s { %s }"),
			*ClassDesc->ClassName,
			*StaticsCode
		));
	}
}

FString FAngelscriptPreprocessor::ExtractArgumentList(FChunk& Chunk, FMacro& Macro, TArray<FString>& OutArgNames, TArray<FString>& OutArgTypes)
{
	int32 Pos = Macro.NameEndPos;
	int32 Len = Chunk.Content.Len();
	int32 BracketDepth = 0;

	int32 ArgStart = -1;
	int32 ArgEnd = -1;
	bool bRecordedArg = false;

	int32 EndOfPreviousArg = 0;

	auto RecordArg = [&]()
	{
		// Read backwards from end to get name, we are currently on the ; or ( that ends the variable/function name
		int32 EndOfWord = Pos-1;
		while (EndOfWord > 0 && (Chunk.Content[EndOfWord] == ' ' || Chunk.Content[EndOfWord] == '\t'))
			EndOfWord -= 1;
		int32 StartOfWord = EndOfWord;
		while (StartOfWord > 0 && Chunk.Content[StartOfWord] != ' ' && Chunk.Content[StartOfWord] != '\t')
			StartOfWord -= 1;

		bool bMadeArg = false;
		if (EndOfWord > StartOfWord + 1)
		{
			FString Arg = Chunk.Content.Mid(StartOfWord + 1, EndOfWord - StartOfWord).TrimStartAndEnd();
			if (Arg.Len() > 0)
			{
				bMadeArg = true;
				OutArgNames.Add(Arg);
			}
		}

		// Read backwards further to get the argument type
		if (bMadeArg && StartOfWord > 0)
		{
			EndOfWord = StartOfWord - 1;
			while (StartOfWord > EndOfPreviousArg && Chunk.Content[StartOfWord] != ',' && Chunk.Content[StartOfWord] != '(')
				StartOfWord -= 1;

			if (EndOfWord > StartOfWord + 1)
			{
				FString ArgType = Chunk.Content.Mid(StartOfWord + 1, EndOfWord - StartOfWord).TrimStartAndEnd();
				OutArgTypes.Add(ArgType.TrimStartAndEnd());
			}
			else
			{
				OutArgTypes.Add(TEXT(""));
			}
		}

		EndOfPreviousArg = EndOfWord;
	};

	for (; Pos < Len; ++Pos)
	{
		int16 Char = Chunk.Content[Pos];
		switch (Char)
		{
		case '(':
			if (BracketDepth == 0)
			{
				ArgStart = Pos;
				EndOfPreviousArg = Pos;
			}
			BracketDepth += 1;
		break;
		case ',':
			if (BracketDepth == 1)
			{
				if (!bRecordedArg)
					RecordArg();
				bRecordedArg = false;
			}
		break;
		case '=':
			if (BracketDepth == 1)
			{
				RecordArg();
				bRecordedArg = true;
			}
		break;
		case ')':
			BracketDepth -= 1;
			if (BracketDepth == 0)
			{
				if(Pos > ArgStart + 1)
					RecordArg();
				ArgEnd = Pos;
				// Skip to the end
				Pos = Len;
			}
		break;
		}
	}

	check(ArgStart != -1);
	if (ArgEnd == -1)
		return TEXT("invalid");

	return Chunk.Content.Mid(ArgStart+1, ArgEnd - ArgStart - 1);
}

FString FAngelscriptPreprocessor::ExtractReturnType(FChunk& Chunk, FMacro& Macro)
{
	// Read backwards from name to get return type
	int32 EndOfWord = Macro.NameStartPos-1;
	while (EndOfWord >= 0 && (Chunk.Content[EndOfWord] == ' ' || Chunk.Content[EndOfWord] == '\t'))
		EndOfWord -= 1;
	int32 StartOfWord = EndOfWord;
	while (StartOfWord >= 0 && Chunk.Content[StartOfWord] != '\n' && Chunk.Content[StartOfWord] != '\r')
		StartOfWord -= 1;

	return Chunk.Content.Mid(StartOfWord+1, EndOfWord - StartOfWord + 1).TrimStartAndEnd();
}

void FAngelscriptPreprocessor::GenerateBlueprintEventWrapper(FFile& File, FChunk& Chunk, FMacro& Macro, TSharedPtr<FAngelscriptFunctionDesc> FunctionDesc)
{
	TArray<FString> ArgumentNames;
	TArray<FString> ArgumentTypes;
	FString Arguments = ExtractArgumentList(Chunk, Macro, ArgumentNames, ArgumentTypes);
	FString ReturnType = ExtractReturnType(Chunk, Macro);

	bool bHaveReturn = ReturnType != TEXT("void");
	bool bIsStatic = FunctionDesc->bIsStatic;

	// Generate the actual function code for the wrapper
	FString Code;
	Code += FString::Printf(TEXT("%s %s(%s) %s {"),
		*ReturnType, *FunctionDesc->FunctionName, *Arguments,
		bIsStatic ? TEXT("") : TEXT("final")
		);

	if (bHaveReturn)
	{
		Code += FString::Printf(TEXT(" %s ReturnValue%s; __Evt_ReturnInto%s(ReturnValue);"),
			*ReturnType, *GetReturnInit(ReturnType), *GetPushArgumentSuffix(ReturnType));
	}

	for (int32 ArgIndex = 0, ArgCount = ArgumentNames.Num(); ArgIndex < ArgCount; ++ArgIndex)
	{
		const FString& Arg = ArgumentNames[ArgIndex];
		const bool bIsRefArgument = ArgumentTypes[ArgIndex].Contains(TEXT("&"));
		if (bIsRefArgument)
		{
			const bool bIsConstRefArgument = ArgumentTypes[ArgIndex].Contains(TEXT("const "));
			Code += FString::Printf(TEXT(" __Evt_PushArgumentRef%s(%s, %s);"),
				*GetPushArgumentSuffix(ArgumentTypes[ArgIndex]),
				*Arg,
				bIsConstRefArgument ? TEXT("true") : TEXT("false"));
		}
		else
			Code += FString::Printf(TEXT(" __Evt_PushArgument%s(%s);"),
				*GetPushArgumentSuffix(ArgumentTypes[ArgIndex]),
				*Arg);
	}

	if (bIsStatic)
		Code += FString::Printf(TEXT(" __Evt_PushArgument__UObject(WorldContext);"));

	Code += FString::Printf(TEXT(" __Evt_Execute(%s, %s);"), bIsStatic ? TEXT("GetCDOForCurrentModule()") : TEXT("this"), *GenerateStaticName(File, FunctionDesc->FunctionName));

	if (bHaveReturn)
		Code += TEXT(" return ReturnValue;");
	Code += TEXT("}");

	// Replace the macro in the chunk with the code
	ReplaceInChunk(Chunk, Macro.MacroStartPos, Macro.MacroEndPos, Code);
}

FString FAngelscriptPreprocessor::MakeIdentifier(const FString& Str)
{
	FString Result;
	Result.Reserve(Str.Len());

	for (int16 Char : Str)
	{
		if ((Char >= 'A' && Char <= 'Z')
			|| (Char >= 'a' && Char <= 'z')
			|| (Char >= '0' && Char <= '9')
			|| Char == '_'
			)
		{
			Result += (TCHAR)Char;
		}
		else
		{
			Result += (TCHAR)'_';
		}
	}

	return Result;
}

FString FAngelscriptPreprocessor::GenerateStaticName(FFile& File, const FString& Name)
{
	FString* Existing = File.StaticNames.Find(Name);
	if (Existing != nullptr)
		return *Existing;

	FString VarName = FString::Printf(TEXT("__NAME_%s_%s"),
		*MakeIdentifier(File.Module->ModuleName),
		*MakeIdentifier(Name));

	File.StaticNames.Add(Name, VarName);
	File.GeneratedCode.Add(FString::Printf(
		TEXT("const FName %s(\"%s\");"),
		*VarName, *Name));

	return VarName;
}

static FName PP_NAME_HideCategories("HideCategories");
static FName PP_NAME_ComponentWrapperClass("ComponentWrapperClass");
static FName PP_NAME_NotPlaceable("NotPlaceable");
static FName PP_NAME_NotBlueprintable("NotBlueprintable");
static FName PP_NAME_Blueprintable("Blueprintable");
static FName PP_NAME_Abstract("Abstract");
static FName PP_NAME_Config("Config");

void FAngelscriptPreprocessor::ProcessClassMacro(FFile& File, FChunk& Chunk, FMacro& Macro)
{
	auto ClassDesc = Chunk.ClassDesc;
	if (!ensure(ClassDesc.IsValid()))
		return;

	TArray<FSpecifier> Specs = ParseSpecifiers(Macro.Arguments);

	for (auto& Spec : Specs)
	{
		if (Spec.Name == PP_NAME_NotPlaceable)
		{
			ClassDesc->bPlaceable = false;
		}
		else if (Spec.Name == PP_NAME_NotBlueprintable)
		{
			ClassDesc->Meta.Add(TEXT("NotBlueprintable"), TEXT("true"));
			ClassDesc->Meta.Add(TEXT("IsBlueprintBase"), TEXT("false"));
		}
		else if (Spec.Name == PP_NAME_Blueprintable)
		{
			ClassDesc->Meta.Add(TEXT("IsBlueprintBase"), TEXT("true"));
			ClassDesc->Meta.Add(TEXT("Blueprintable"), TEXT("true"));
		}
		else if (Spec.Name == PP_NAME_Abstract)
		{
			ClassDesc->bAbstract = true;
		}
		else if (Spec.Name == PP_NAME_Config)
		{
			ClassDesc->ConfigName = Spec.Value;
		}
		else if (Spec.Name == PP_NAME_HideCategories
			|| Spec.Name == PP_NAME_ComponentWrapperClass)
		{
			ClassDesc->Meta.Add(Spec.Name, Spec.Value);
		}
		else if (Spec.Name == PP_NAME_Meta)
		{
			for (auto& Elem : Spec.List)
			{
				ClassDesc->Meta.Add(Elem.Name, Elem.Value);
			}
		}
		else
		{
			MacroError(File, Macro, FString::Printf(TEXT("Unknown class specifier %s on class %s."),
				*Spec.Name.ToString(), *ClassDesc->ClassName));
			bHasError = true;
		}
	}

	ReplaceWithBlankFilePos(File, Macro.MacroStartPos + Chunk.ChunkStartPos, Macro.MacroEndPos + Chunk.ChunkStartPos);
}

static FName PP_NAME_AutoCollapseCategories("AutoCollapseCategories");
static FName PP_NAME_DefaultComponent("DefaultComponent");
static FName PP_NAME_ShowOnActor("ShowOnActor");
static FName PP_NAME_RootComponent("RootComponent");
static FName PP_NAME_Attach("Attach");
static FName PP_NAME_AttachSocket("AttachSocket");

static FName PP_NAME_BlueprintReadWrite("BlueprintReadWrite");
static FName PP_NAME_BlueprintReadOnly("BlueprintReadOnly");
static FName PP_NAME_BlueprintHidden("BlueprintHidden");

static FName PP_NAME_NotVisible("NotVisible");
static FName PP_NAME_NotEditable("NotEditable");
static FName PP_NAME_EditConst("EditConst");
static FName PP_NAME_EditInline("EditInline");
static FName PP_NAME_EditInlineDefaults("EditInlineDefaults");
static FName PP_NAME_EditInstanceOnly("EditInstanceOnly");
static FName PP_NAME_EditDefaultsOnly("EditDefaultsOnly");
static FName PP_NAME_EditAnywhere("EditAnywhere");
static FName PP_NAME_Transient("Transient");
static FName PP_NAME_Replicated("Replicated");
static FName PP_NAME_ReplicationCondition("ReplicationCondition");
static FName PP_NAME_ReplicatedUsing("ReplicatedUsing");

static FName PP_NAME_AdvancedDisplay("AdvancedDisplay");
static FName PP_NAME_ExposeOnSpawn("ExposeOnSpawn");

void FAngelscriptPreprocessor::ProcessPropertyMacro(FFile& File, FChunk& Chunk, FMacro& Macro)
{
	// Create the property descriptor
	auto PropDesc = MakeShared<FAngelscriptPropertyDesc>();
	PropDesc->LineNumber = Macro.FileLineNumber;

	auto ClassDesc = Chunk.ClassDesc;
	if (!ensure(ClassDesc.IsValid()))
		return;

	ClassDesc->Properties.Add(PropDesc);

	PropDesc->PropertyName = Macro.Name;
	PropDesc->LiteralType = Macro.SubjectType;

	// Default access level for properties
	PropDesc->bBlueprintReadable = true;
	PropDesc->bBlueprintWritable = true;
	PropDesc->bEditableOnDefaults = true;
	PropDesc->bEditableOnInstance = true;
	PropDesc->bVisible = true;

	bool bHadShowOnActor = false;

#if WITH_EDITOR
	if(Macro.Comment.Len() != 0)
		PropDesc->Meta.Add(PP_NAME_ToolTip, FormatCommentForToolTip(Macro.Comment));
#endif

	TArray<FSpecifier> Specs = ParseSpecifiers(Macro.Arguments);
	for (auto& Spec : Specs)
	{
		if (Spec.Name == PP_NAME_BlueprintReadWrite)
		{
			PropDesc->bBlueprintWritable = true;
			PropDesc->bBlueprintReadable = true;
		}
		else if (Spec.Name == PP_NAME_BlueprintReadOnly)
		{
			PropDesc->bBlueprintWritable = false;
			PropDesc->bBlueprintReadable = true;
		}
		else if (Spec.Name == PP_NAME_BlueprintHidden)
		{
			PropDesc->bBlueprintWritable = false;
			PropDesc->bBlueprintReadable = false;
		}
		else if (Spec.Name == PP_NAME_EditInstanceOnly)
		{
			PropDesc->bVisible = true;
			PropDesc->bEditableOnDefaults = false;
			PropDesc->bEditableOnInstance = true;
		}
		else if (Spec.Name == PP_NAME_EditDefaultsOnly)
		{
			PropDesc->bVisible = true;
			PropDesc->bEditableOnDefaults = true;
			PropDesc->bEditableOnInstance = false;
		}
		else if (Spec.Name == PP_NAME_EditAnywhere)
		{
			PropDesc->bVisible = true;
			PropDesc->bEditableOnDefaults = true;
			PropDesc->bEditableOnInstance = true;
		}
		else if (Spec.Name == PP_NAME_NotVisible)
		{
			PropDesc->bVisible = false;
			PropDesc->bEditableOnDefaults = false;
			PropDesc->bEditableOnInstance = false;
		}
		else if (Spec.Name == PP_NAME_NotEditable)
		{
			PropDesc->bVisible = false;
			PropDesc->bEditableOnDefaults = false;
			PropDesc->bEditableOnInstance = false;
		}
		else if (Spec.Name == PP_NAME_EditConst)
		{
			PropDesc->bVisible = true;
			PropDesc->bEditableOnDefaults = false;
			PropDesc->bEditableOnInstance = false;
		}
#if !WITH_ANGELSCRIPT_HAZE
		else if (Spec.Name == PP_NAME_Replicated)
		{
			PropDesc->bReplicated = true;
		}
		else if (Spec.Name == PP_NAME_ReplicationCondition)
		{
			if (Spec.Value == TEXT("None"))
				PropDesc->ReplicationCondition = COND_None;
			else if (Spec.Value == TEXT("InitialOnly"))
				PropDesc->ReplicationCondition = COND_InitialOnly;
			else if (Spec.Value == TEXT("OwnerOnly"))
				PropDesc->ReplicationCondition = COND_OwnerOnly;
			else if (Spec.Value == TEXT("SkipOwner"))
				PropDesc->ReplicationCondition = COND_SkipOwner;
			else if (Spec.Value == TEXT("SimulatedOnly"))
				PropDesc->ReplicationCondition = COND_SimulatedOnly;
			else if (Spec.Value == TEXT("AutonomousOnly"))
				PropDesc->ReplicationCondition = COND_AutonomousOnly;
			else if (Spec.Value == TEXT("SimulatedOrPhysics"))
				PropDesc->ReplicationCondition = COND_SimulatedOrPhysics;
			else if (Spec.Value == TEXT("InitialOrOwner"))
				PropDesc->ReplicationCondition = COND_InitialOrOwner;
			else if (Spec.Value == TEXT("Custom"))
				PropDesc->ReplicationCondition = COND_Custom;
			else if (Spec.Value == TEXT("ReplayOrOwner"))
				PropDesc->ReplicationCondition = COND_ReplayOrOwner;
			else if (Spec.Value == TEXT("ReplayOnly"))
				PropDesc->ReplicationCondition = COND_ReplayOnly;
			else if (Spec.Value == TEXT("SimulatedOnlyNoReplay"))
				PropDesc->ReplicationCondition = COND_SimulatedOnlyNoReplay;
			else if (Spec.Value == TEXT("SimulatedOrPhysicsNoReplay"))
				PropDesc->ReplicationCondition = COND_SimulatedOrPhysicsNoReplay;
			else if (Spec.Value == TEXT("SkipReplay"))
				PropDesc->ReplicationCondition = COND_SkipReplay;
			else
			{
				MacroError(File, Macro, FString::Printf(TEXT("Unknown ReplicationCondition %s on property %s::%s."),
					*Spec.Value, *ClassDesc->ClassName, *PropDesc->PropertyName));
				bHasError = true;
			}
		}
		else if (Spec.Name == PP_NAME_ReplicatedUsing)
		{
			if (!Spec.Value.IsEmpty())
			{
				PropDesc->bReplicated = true;
				PropDesc->bRepNotify = true;
				PropDesc->Meta.Add(PP_NAME_ReplicatedUsing, Spec.Value);
			}
			else
			{
				MacroError(File, Macro, FString::Printf(TEXT("No function specified for ReplicatedUsing on property %s::%s."),
					*ClassDesc->ClassName, *PropDesc->PropertyName));
				bHasError = true;
			}
		}
#endif
		else if (Spec.Name == PP_NAME_AdvancedDisplay)
		{
			PropDesc->bAdvancedDisplay = true;
		}
		else if (Spec.Name == PP_NAME_Transient)
		{
			PropDesc->bTransient = true;
		}
		else if (Spec.Name == PP_NAME_Config)
		{
			PropDesc->bConfig = true;
		}
		else if (Spec.Name == PP_NAME_DefaultComponent)
		{
			if (!bHadShowOnActor)
			{
				PropDesc->bVisible = true;
				PropDesc->bEditableOnDefaults = true;
				PropDesc->bEditableOnInstance = false;
			}

			PropDesc->bBlueprintWritable = false;
			PropDesc->bBlueprintReadable = true;
			PropDesc->bInstancedReference = true;

			//PropDesc->Meta.Add(PP_NAME_Category, TEXT("DefaultComponents"));
			PropDesc->Meta.Add(PP_NAME_EditInlineDefaults, TEXT("true"));
			PropDesc->Meta.Add(Spec.Name, TEXT("True"));
		}
		else if (Spec.Name == PP_NAME_ShowOnActor)
		{
			bHadShowOnActor = true;
			PropDesc->bVisible = true;
			PropDesc->bEditableOnDefaults = true;
			PropDesc->bEditableOnInstance = true;
			PropDesc->Meta.Add(PP_NAME_EditInline, TEXT("true"));
		}
		else if (
			   Spec.Name == PP_NAME_Category
			|| Spec.Name == PP_NAME_Keywords
			|| Spec.Name == PP_NAME_ToolTip
			|| Spec.Name == PP_NAME_DisplayName
			|| Spec.Name == PP_NAME_Attach
			|| Spec.Name == PP_NAME_AttachSocket
			|| Spec.Name == PP_NAME_EditInline
			|| Spec.Name == PP_NAME_RootComponent
			|| Spec.Name == PP_NAME_ExposeOnSpawn
		){
			PropDesc->Meta.Add(Spec.Name, Spec.Value);
		}
		else if (Spec.Name == PP_NAME_Meta)
		{
			for (auto& Elem : Spec.List)
			{
				PropDesc->Meta.Add(Elem.Name, Elem.Value);
			}
		}
		else
		{
			MacroError(File, Macro, FString::Printf(TEXT("Unknown property specifier %s on property %s::%s."),
				*Spec.Name.ToString(), *ClassDesc->ClassName, *PropDesc->PropertyName));
			bHasError = true;
		}
	}

	// Blank out the actual macro from the code angelscript reads
	ReplaceWithBlank(Chunk, Macro.MacroStartPos, Macro.MacroEndPos);
}

void FAngelscriptPreprocessor::VerifyPropertySpecifiers(FFile& File, TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	if (!ClassDesc.IsValid())
		return;

	// Go through and make sure all RepNotify functions exist within the script class
	for (auto Property : ClassDesc->Properties)
	{
		if (Property->bRepNotify)
		{
			FString* RepNotifyFunc = Property->Meta.Find(PP_NAME_ReplicatedUsing);
			if (RepNotifyFunc != nullptr)
			{
				// Make sure there is a script function with this name, otherwise it might silently call C++ functions.
				auto FuncDesc = ClassDesc->GetMethod(*RepNotifyFunc);
				if (!FuncDesc.IsValid())
				{
					LineError(File, Property->LineNumber, FString::Printf(TEXT("Function '%s' specified for ReplicatedUsing on property %s::%s, could not be found within the script class. (It also has to be UFUNCTION())"),
						**RepNotifyFunc, *ClassDesc->ClassName, *Property->PropertyName));
					bHasError = true;
				}
			}
		}
	}
}

TSharedPtr<FAngelscriptClassDesc> FAngelscriptPreprocessor::GetClassDescFor(const FString& ClassName)
{
	auto* Found = PreprocessingClasses.Find(ClassName);
	if (Found != nullptr)
		return *Found;
	else
		return nullptr;
}

FAngelscriptPreprocessor::FFile* FAngelscriptPreprocessor::GetFileForClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	for (auto& OtherFile : Files)
	{
		for (auto& OtherChunk : OtherFile.ChunkedCode)
		{
			if (OtherChunk.ClassDesc == ClassDesc)
			{
				return &OtherFile;
			}
		}
	}

	return nullptr;
}


void FAngelscriptPreprocessor::ResolveSuperClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	if (ClassDesc->CodeSuperClass != nullptr)
		return; // Already resolved earlier

	ResolvingClasses.Add(ClassDesc);
	ClassDesc->bSuperIsCodeClass = false;

	auto SuperType = FAngelscriptType::GetByAngelscriptTypeName(ClassDesc->SuperClass);
	if (SuperType.IsValid())
	{
		UClass* Class = SuperType->GetClass(FAngelscriptTypeUsage::DefaultUsage);
		if (Class != nullptr)
		{
			ClassDesc->bSuperIsCodeClass = true;
			ClassDesc->CodeSuperClass = Class;
		}
	}

	if (!ClassDesc->bSuperIsCodeClass)
	{
		TSharedPtr<FAngelscriptClassDesc> SuperClassDesc;

		SuperClassDesc = GetClassDescFor(ClassDesc->SuperClass);
		if (!SuperClassDesc.IsValid())
		{
			SuperClassDesc = FAngelscriptManager::Get().GetClass(ClassDesc->SuperClass);
		}
		else
		{
			if (ResolvingClasses.Contains(SuperClassDesc))
				SuperClassDesc.Reset();
			else
				ResolveSuperClass(SuperClassDesc);
		}

		// Our super's code super is our code super
		if (SuperClassDesc.IsValid())
		{
			ClassDesc->CodeSuperClass = SuperClassDesc->CodeSuperClass;
		}
		else
		{
			auto* File = GetFileForClass(ClassDesc);
			if (File != nullptr)
			{
				FileWideError(*File, FString::Printf(TEXT("Class %s has an unknown super type %s."),
					*ClassDesc->ClassName, *ClassDesc->SuperClass));
			}
			bHasError = true;
		}
	}

	ResolvingClasses.Remove(ClassDesc);
}

void FAngelscriptPreprocessor::ParseIntoChunks(FFile& File)
{
	// Parse out all the classes from the file into chunks
	int32 ChunkStart = 0;
	int32 ChunkEnd = 0;
	int32 ChunkLine = 0;
	EChunkType ChunkType = EChunkType::Global;
	int32 RawSize = File.RawCode.Len();
	FString ChunkComment;

	bool bInComment = false;
	bool bInLineComment = false;
	bool bInBlockComment = false;
	bool bInString = false;

	TArray<FMacro> PendingMacros;
	TArray<FStreamReplace> PendingReplaces;
	TArray<FDefaultsCode> PendingDefaults;

	TArray<bool> IfDefStack;

	FMacro ParsingMacro;
	bool bIsParsingMacro = false;

	FMacro PendingClassMacro;
	bool bHasClassMacro = false;

	int32 ScopeCount = 0;
	int32 ClassExitScope = 0;
	int32 BracketCount = 0;
	int32 MacroExitScope = -1;
	int32 PrevCommentStart = -1;
	int32 PrevCommentEnd = -1;
	int32 NameLiteralStart = -1;
	int32 LineNumber = 1;

	TArray<FString> NamespaceStack;
	auto IsTopLevelScope = [&]() -> bool
	{
		return ScopeCount <= NamespaceStack.Num();
	};

	auto SubmitChunk = [&]()
	{
		if (ChunkStart == ChunkEnd)
			return;

		int32 ChunkIndex = File.ChunkedCode.Add();
		FChunk& Chunk = File.ChunkedCode[ChunkIndex];

		Chunk.Type = ChunkType;
		Chunk.Content = File.RawCode.Mid(ChunkStart, ChunkEnd-ChunkStart);
		Chunk.FileLineNumber = ChunkLine;
		Chunk.ChunkStartPos = ChunkStart;
		Chunk.ChunkEndPos = ChunkEnd;

		Chunk.Comment = ChunkComment.TrimStartAndEnd();
		ChunkComment = TEXT("");

		if (bHasClassMacro && (ChunkType == EChunkType::Class || ChunkType == EChunkType::Struct))
		{
			Chunk.Macros.Add(PendingClassMacro);
			bHasClassMacro = false;
		}

		Chunk.Macros.Append(PendingMacros);
		for (auto& Macro : Chunk.Macros)
		{
			Macro.NameStartPos -= ChunkStart;
			Macro.NameEndPos -= ChunkStart;
			Macro.MacroStartPos -= ChunkStart;
			Macro.MacroEndPos -= ChunkStart;
		}
		PendingMacros.Empty();

		Chunk.Replacements.Append(PendingReplaces);
		PendingReplaces.Empty();

		Chunk.Defaults.Append(PendingDefaults);
		PendingDefaults.Empty();

		ChunkStart = ChunkEnd;
	};

	auto FinishMacro = [&]()
	{
		// Read arguments between brackets
		ParsingMacro.Arguments = File.RawCode.Mid(ParsingMacro.MacroStartPos + 10, ParsingMacro.MacroEndPos - ParsingMacro.MacroStartPos - 11);

		// Read backwards from end to get name, we are currently on the ; or ( that ends the variable/function name
		int32 EndOfWord = ChunkEnd-1;
		while (EndOfWord > 0 && (File.RawCode[EndOfWord] == ' ' || File.RawCode[EndOfWord] == '\t'))
			EndOfWord -= 1;
		int32 StartOfWord = EndOfWord;
		while (StartOfWord > 0 && File.RawCode[StartOfWord] != ' ' && File.RawCode[StartOfWord] != '\t')
			StartOfWord -= 1;

		ParsingMacro.NameStartPos = StartOfWord + 1;
		ParsingMacro.NameEndPos = EndOfWord + 1;
		ParsingMacro.Name = File.RawCode.Mid(StartOfWord+1, EndOfWord - StartOfWord);
		ParsingMacro.FileLineNumber = LineNumber;

		// Read backwards to parse the type of the property if it is a property
		if (ParsingMacro.Type == EMacroType::Property)
		{
			int32 EndOfType = ParsingMacro.NameStartPos - 1;
			int32 StartOfType = EndOfType;
			while (StartOfType > 0 && File.RawCode[StartOfType] != '\n' && File.RawCode[StartOfType] != ')')
				StartOfType -= 1;

			ParsingMacro.SubjectType = File.RawCode.Mid(StartOfType+1, EndOfType - StartOfType).TrimStartAndEnd();
		}

		PendingMacros.Add(ParsingMacro);
		ParsingMacro = FMacro();
		bIsParsingMacro = false;
	};

	while (ChunkEnd < RawSize)
	{
		int16 Char = File.RawCode[ChunkEnd];

		// Handle preprocessor ifdefs
		if (Char == '#')
		{
			if ((RawSize - ChunkEnd) >= 4
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("#if "), 4) == 0)
			{
				FString PreProc = ReadIdentifier(File, ChunkEnd+4);
				bool bValue = ParsePreProc(File, LineNumber, PreProc);
				KillRawLine(File, ChunkEnd);

				IfDefStack.Push(bValue);

			}
			else if ((RawSize - ChunkEnd) >= 5
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("#else"), 5) == 0)
			{
				KillRawLine(File, ChunkEnd);

				if (IfDefStack.Num() == 0)
				{
					LineError(File, LineNumber, TEXT("Invalid #else, no matching #if found."));
					bHasError = true;
				}
				else
				{
					IfDefStack[0] = !IfDefStack[0];
				}
			}
			else if ((RawSize - ChunkEnd) >= 6
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("#endif"), 6) == 0)
			{
				KillRawLine(File, ChunkEnd);

				if (IfDefStack.Num() == 0)
				{
					LineError(File, LineNumber, TEXT("Invalid #endif, no matching #if found."));
					bHasError = true;
				}
				else
				{
					IfDefStack.Pop();
				}
			}
		}

		if (IfDefStack.Num() != 0)
		{
			// If we're currently ifdefed out, and we're not whitespace, turn into whitespace
			if (!IfDefStack[0] && Char != ' ' && Char != '\n' && Char != '\r' && Char != '\t')
			{
				Char = ' ';
				File.RawCode[ChunkEnd] = ' ';
			}
		}

		// Handle other preprocessor features
		switch (Char)
		{
		case 'c':
			// Does this start a class?
			if ((RawSize - ChunkEnd) >= 6
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("class "), 6) == 0
				&& IsTopLevelScope()
				&& !bInString
				&& !bInComment)
			{
				SubmitChunk();

				// Record the comment that we should add to this chunk
				if (PrevCommentStart != -1)
				{
					ChunkComment = File.RawCode.Mid(PrevCommentStart, PrevCommentEnd-PrevCommentStart);
					PrevCommentStart = -1;
				}

				// Class chunk has started
				ChunkType = EChunkType::Class;
				ChunkLine = LineNumber;
				ClassExitScope = ScopeCount;
			}
		break;
		case 's':
			// Does this start a struct?
			if ((RawSize - ChunkEnd) >= 7
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("struct "), 7) == 0
				&& IsTopLevelScope()
				&& !bInComment
				&& !bInString)
			{
				SubmitChunk();

				// Record the comment that we should add to this chunk
				if (PrevCommentStart != -1)
				{
					ChunkComment = File.RawCode.Mid(PrevCommentStart, PrevCommentEnd-PrevCommentStart);
					PrevCommentStart = -1;
				}

				// Class chunk has started
				ChunkType = EChunkType::Struct;
				ChunkLine = LineNumber;
				ClassExitScope = ScopeCount;
			}
		break;
		case 'U':
			if ((RawSize - ChunkEnd) >= 10
				&& ((IsTopLevelScope() && ChunkType == EChunkType::Global)
					|| (ScopeCount == ClassExitScope + 1 && (ChunkType == EChunkType::Class || ChunkType == EChunkType::Struct)))
				&& !bInComment
				&& !bInString
				&& !bIsParsingMacro)
			{
				if (FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("UPROPERTY("), 10) == 0
					&& (ChunkType == EChunkType::Class || ChunkType == EChunkType::Struct))
				{
					bIsParsingMacro = true;
					ParsingMacro.Type = EMacroType::Property;
				}
				else if (FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("UFUNCTION("), 10) == 0)
				{
					bIsParsingMacro = true;
					ParsingMacro.Type = EMacroType::Function;
				}
				else
				{
					bool bIsClass = FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("UCLASS("), 7) == 0;
					bool bIsStruct = FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("USTRUCT("), 8) == 0;

					if (bIsClass || bIsStruct)
					{
						// Immediately parse this macro, since we don't want to parse the name
						// following it.
						PendingClassMacro = FMacro();
						PendingClassMacro.Type = EMacroType::Class;

						int32 Offset = bIsClass ? 7 : 8;
						
						int32 CloseBracket = FindScopeCloseBracket(File.RawCode, ChunkEnd + Offset - 1);
						if (CloseBracket != -1)
						{
							PendingClassMacro.MacroStartPos = ChunkEnd;
							PendingClassMacro.MacroEndPos = CloseBracket + 1;
							PendingClassMacro.FileLineNumber = LineNumber;
							PendingClassMacro.Arguments = File.RawCode.Mid(ChunkEnd + Offset, CloseBracket - ChunkEnd - Offset);
							bHasClassMacro = true;
						}

						bIsParsingMacro = false;
					}
				}

				if (bIsParsingMacro)
				{
					if (PrevCommentStart != -1)
					{
						ParsingMacro.Comment = File.RawCode.Mid(PrevCommentStart, PrevCommentEnd-PrevCommentStart).TrimStartAndEnd();
						PrevCommentStart = -1;
					}
					MacroExitScope = -1;
					ParsingMacro.MacroStartPos = ChunkEnd;
				}
			}
		break;
		case 'd':
			if (ChunkType == EChunkType::Class
				&& ScopeCount == ClassExitScope + 1
				&& !bInComment
				&& !bInString
				&& !bIsParsingMacro)
			{
				if ((RawSize - ChunkEnd) >= 8
					&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("default "), 8) == 0)
				{
					FDefaultsCode Code;
					Code.StartPos = ChunkEnd - ChunkStart;
					PendingDefaults.Add(Code);
					break;
				}
			}
		case 'e':
			if (IsTopLevelScope()
				&& ChunkType == EChunkType::Global
				&& !bInComment
				&& !bInString)
			{
				bool bIsDelegate = false;
				bool bIsMulticast = false;

				if ((RawSize - ChunkEnd) >= 6
					&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("event "), 6) == 0)
				{
					bIsDelegate = true;
					bIsMulticast = true;
				}
				else if ((RawSize - ChunkEnd) >= 9
					&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("delegate "), 9) == 0)
				{
					bIsDelegate = true;
				}

				if (bIsDelegate)
				{
					bool bInvalidDelegate = false;
					int32 DelegateEnd = ChunkEnd;
					while (DelegateEnd < File.RawCode.Len() && File.RawCode[DelegateEnd] != ';')
					{
						if (File.RawCode[DelegateEnd] == '\n')
							bInvalidDelegate = true;
						DelegateEnd += 1;
					}

					int32 BracketPos = ChunkEnd;
					while (BracketPos < DelegateEnd && File.RawCode[BracketPos] != '(')
					{
						if (File.RawCode[DelegateEnd] == '\n')
							bInvalidDelegate = true;
						BracketPos += 1;
					}

					if (BracketPos == DelegateEnd)
						bInvalidDelegate = true;

					FDelegateDesc Delegate;
					Delegate.ChunkIndex = File.ChunkedCode.Num();
					Delegate.StartPosInChunk = ChunkEnd - ChunkStart;
					Delegate.EndPosInChunk = DelegateEnd - ChunkStart;
					Delegate.BracketPos = BracketPos - ChunkStart;
					Delegate.bIsMulticast = bIsMulticast;
					Delegate.FileLineNumber = LineNumber;

					if(BracketPos < DelegateEnd && !bInvalidDelegate)
						File.Delegates.Add(Delegate);
				}
			}
		break;
		case 'n':
			// Name literals
			if ((RawSize - ChunkEnd) >= 3
				&& !bInComment
				&& !bInString
				&& File.RawCode[ChunkEnd+1] == '"')
			{
				NameLiteralStart = ChunkEnd;
			}
			else if ((RawSize - ChunkEnd) >= 10
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("namespace "), 10) == 0
				&& IsTopLevelScope()
				&& !bInString
				&& !bInComment)
			{
				NamespaceStack.Add(ReadIdentifier(File, ChunkEnd+10));
			}
		break;
		break;
		case 'i':
			// Does this start an import?
			if ((RawSize - ChunkEnd) >= 7
				&& FCString::Strncmp(&File.RawCode[ChunkEnd], TEXT("import "), 7) == 0
				&& IsTopLevelScope()
				&& !bInString
				&& !bInComment)
			{
				int32 ModuleStart = ChunkEnd + 7;
				int32 ModuleEnd = ModuleStart;
				while (ModuleEnd < File.RawCode.Len() && File.RawCode[ModuleEnd] != ';')
					ModuleEnd += 1;

				FImport ImportDesc;
				ImportDesc.StartPosInChunk = ChunkEnd - ChunkStart;
				ImportDesc.EndPosInChunk = ModuleEnd - ChunkStart;
				ImportDesc.ChunkIndex = File.ChunkedCode.Num();
				ImportDesc.ModuleName = File.RawCode.Mid(ModuleStart, ModuleEnd-ModuleStart).TrimStartAndEnd();
				ImportDesc.FileLineNumber = LineNumber;

				// If there's a '(' it's most likely a function-import not a module-import, so ignore it.
				if(!ImportDesc.ModuleName.Contains(TEXT("(")))
					File.Imports.Add(ImportDesc);
			}
		break;
		case '(':
			if (bInString || bInComment)
				break;
			if (bIsParsingMacro)
			{
				if (MacroExitScope == -1)
					MacroExitScope = BracketCount;
				else if (MacroExitScope == BracketCount)
					FinishMacro();
			}
			BracketCount += 1;
		break;
		case ')':
			if (bInString || bInComment)
				break;
			BracketCount -= 1;
			if (BracketCount < 0)
				BracketCount = 0;
			if (bIsParsingMacro && MacroExitScope == BracketCount)
				ParsingMacro.MacroEndPos = ChunkEnd + 1;
		break;
		case ';':
			if (bInString || bInComment)
				break;
			if (bIsParsingMacro && MacroExitScope == BracketCount)
				FinishMacro();
			PrevCommentStart = -1;
		break;
		case '=':
			if (bInString || bInComment)
				break;
			if (bIsParsingMacro && MacroExitScope == BracketCount)
				FinishMacro();
		break;
		case '{':
			if (bInString || bInComment)
				break;
			PrevCommentStart = -1;
			ScopeCount += 1;
		break;
		case '}':
			if (bInString || bInComment)
				break;
			if (IsTopLevelScope() && NamespaceStack.Num() != 0)
				NamespaceStack.Pop();
			PrevCommentStart = -1;
			ScopeCount -= 1;
			if (ScopeCount < 0)
				ScopeCount = 0;
			if (ScopeCount == ClassExitScope
				&& (ChunkType == EChunkType::Class || ChunkType == EChunkType::Struct))
			{
				// Include closing brace in chunk
				ChunkEnd += 1;

				// Class chunk is now over
				SubmitChunk();
				ChunkLine = LineNumber;
				ChunkType = EChunkType::Global;
			}
		break;
		case '/':
			// Deal with comment starts
			if ((RawSize - ChunkEnd) >= 2 && !bInComment && !bInString)
			{
				int64 NextChar = File.RawCode[ChunkEnd + 1];
				if(NextChar == '/')
				{
					bInLineComment = true;
					bInComment = true;

					PrevCommentStart = ChunkEnd;

					// Skip next slash
					ChunkEnd += 1;
				}
				else if(NextChar == '*')
				{
					bInBlockComment = true;
					bInComment = true;

					PrevCommentStart = ChunkEnd;

					// Skip next star
					ChunkEnd += 1;
				}
			}
		break;
		case '*':
			if ((RawSize - ChunkEnd) >= 2 && bInBlockComment)
			{
				int64 NextChar = File.RawCode[ChunkEnd + 1];
				if(NextChar == '/')
				{
					bInBlockComment = false;
					bInComment = false;

					PrevCommentEnd = ChunkEnd+1;

					// Skip next slash
					ChunkEnd += 1;
				}
			}
		break;
		case '"':
			if (!bInComment)
			{
				if (ChunkEnd == 0 || File.RawCode[ChunkEnd - 1] != '\\')
				{
					bInString = !bInString;

					if (!bInString && NameLiteralStart != -1 && NameLiteralStart >= ChunkStart)
					{
						PendingReplaces.Add({NameLiteralStart-ChunkStart, ChunkEnd-ChunkStart+1,
							GenerateStaticName(File, File.RawCode.Mid(NameLiteralStart+2, ChunkEnd - NameLiteralStart - 2))});
						NameLiteralStart = -1;
					}
				}
			}
		break;
		case '\n':
			if (bInLineComment)
			{
				bInLineComment = false;
				bInComment = false;
				PrevCommentEnd = ChunkEnd;
			}
			++LineNumber;
		break;
		}

		ChunkEnd += 1;
	}

	// Submit the last chunk in the file
	SubmitChunk();
}

void FAngelscriptPreprocessor::ProcessReplacements(FFile& File, FChunk& Chunk)
{
	// Deal with stream replaces in the chunk
	if (Chunk.Replacements.Num() == 0)
		return;

	Chunk.Replacements.Sort();

	FString NewCode;
	NewCode.Reset(Chunk.Content.Len());

	for (auto& Def : Chunk.Defaults)
		Def.NewStartPos = Def.StartPos;

	const TCHAR* ContentPtr = &Chunk.Content[0];
	int32 StartPos = 0;
	for (auto& Repl : Chunk.Replacements)
	{
		if (Repl.StartPos > StartPos)
			NewCode.Append(ContentPtr + StartPos, Repl.StartPos - StartPos);
		NewCode += Repl.Replacement;
		StartPos = Repl.EndPos;

		for(auto& Def : Chunk.Defaults)
		{
			if (Def.StartPos >= Repl.StartPos)
				Def.NewStartPos += (Repl.Replacement.Len()) - (Repl.EndPos - Repl.StartPos);
		}
	}

	for (auto& Def : Chunk.Defaults)
		Def.StartPos = Def.NewStartPos;

	if (Chunk.Content.Len() > StartPos)
		NewCode.Append(ContentPtr + StartPos, Chunk.Content.Len() - StartPos);

	Chunk.Content = MoveTemp(NewCode);
	Chunk.Replacements.Empty();
}

void FAngelscriptPreprocessor::CondenseFromChunks(FFile& File)
{
	// Pre-allocate string size for all chunks first
	int32 CodeSize = 0;
	for (auto& Chunk : File.ChunkedCode)
		CodeSize += Chunk.Content.Len();
	for (FString& Generated : File.GeneratedCode)
		CodeSize += Generated.Len() + 2;
	File.ProcessedCode.Reset(CodeSize);

	// Concat all chunks into final code
	for (auto& Chunk : File.ChunkedCode)
	{
		ProcessReplacements(File, Chunk);
		File.ProcessedCode += Chunk.Content;
	}

	// Concat generated code at the end
	for (FString& Generated : File.GeneratedCode)
	{
		File.ProcessedCode += TEXT("\n\n");
		File.ProcessedCode += Generated;
	}
}

void FAngelscriptPreprocessor::PostProcessRangeBasedFor(FFile& File)
{
	static const FRegexPattern RangeBasedForPattern(TEXT("for(\\s*)\\(([^:;{]*):([^;{\n]*)\\)(\\s*)(\\{|.*;)"));

	FString NewCode;
	int32 PrevPosition = 0;
	FRegexMatcher MatchFor(RangeBasedForPattern, File.ProcessedCode);

	while (MatchFor.FindNext())
	{
		int32 ForStart = MatchFor.GetMatchBeginning();
		if (ForStart > PrevPosition)
			NewCode += File.ProcessedCode.Mid(PrevPosition, ForStart - PrevPosition);

		FString FinalGroup = MatchFor.GetCaptureGroup(5);
		bool bSingleLine = (FinalGroup != TEXT("{"));

		FString StoreType = MatchFor.GetCaptureGroup(2);

		// If we're iterating with auto, turn it into auto& for performance reasons
		StoreType.TrimStartAndEndInline();
		if (StoreType.StartsWith("auto "))
			StoreType = TEXT("auto& ") + StoreType.Mid(5);

		NewCode += FString::Printf(
			TEXT("for%s(auto _Iterator = %s.Iterator();")
			TEXT("_Iterator.CanProceed; )")
			TEXT("%s{ %s = _Iterator.Proceed();"),

			*MatchFor.GetCaptureGroup(1),
			*MatchFor.GetCaptureGroup(3),
			bSingleLine ? TEXT("") : *MatchFor.GetCaptureGroup(4),
			*StoreType
		);

		if (bSingleLine)
		{
			NewCode += MatchFor.GetCaptureGroup(4);
			NewCode += FinalGroup;
			NewCode += TEXT("}");
		}

		PrevPosition = MatchFor.GetMatchEnding();
	}

	// If no matches were found at all, don't need to do anything
	if (PrevPosition == 0)
		return;

	if(PrevPosition < File.ProcessedCode.Len())
		NewCode += File.ProcessedCode.Mid(PrevPosition);
	File.ProcessedCode = NewCode;
}

void FAngelscriptPreprocessor::PostProcessLiteralSettings(FFile& File)
{
	static const FRegexPattern LiteralSettingsPattern(TEXT("settings\\s+([A-Za-z0-9]+)\\s+for\\s+([A-Za-z0-9]+)\\s*($|\\r|\\n)"));

	FString NewCode;
	int32 PrevPosition = 0;
	FRegexMatcher MatchSettings(LiteralSettingsPattern, File.ProcessedCode);

	while (MatchSettings.FindNext())
	{
		int32 ForStart = MatchSettings.GetMatchBeginning();
		if (ForStart > PrevPosition)
			NewCode += File.ProcessedCode.Mid(PrevPosition, ForStart - PrevPosition);

		FString AssetName = MatchSettings.GetCaptureGroup(1);
		FString SettingsType = MatchSettings.GetCaptureGroup(2);

		const TCHAR* FormatStr =
			TEXT("{Type} __Global_{Name};")
			TEXT("{Type} Get{Name}()")
			TEXT("`{")
			TEXT("	if (__Global_{Name} != nullptr)")
			TEXT("		return __Global_{Name};")
			TEXT("")
			TEXT("	__Global_{Name} = Cast<{Type}>(ComposableSettings::GetOrCreateScriptSettingsAsset({Type}::StaticClass(), \"{Name}\"));")
			TEXT("	__Init_{Name}(__Global_{Name});")
			TEXT("	__Global_{Name}.OverrideAll();")
			TEXT("	ComposableSettings::AssetUpdatedInRuntime(__Global_{Name});")
			TEXT("	return __Global_{Name};")
			TEXT("} ")
			TEXT("void __Init_{Name}({Type} {Name})");


		TMap<FString, FStringFormatArg> Args;
		Args.Add(TEXT("Name"), AssetName);
		Args.Add(TEXT("Type"), SettingsType);

		NewCode += FString::Format(FormatStr, Args);
		PrevPosition = MatchSettings.GetMatchEnding();
	}

	// If no matches were found at all, don't need to do anything
	if (PrevPosition == 0)
		return;

	if(PrevPosition < File.ProcessedCode.Len())
		NewCode += File.ProcessedCode.Mid(PrevPosition);
	File.ProcessedCode = NewCode;
}

int32 FAngelscriptPreprocessor::FindScopeCloseBracket(const FString& InString, int32 OpenBracketPos)
{
	int32 Len = InString.Len();
	int32 Pos = OpenBracketPos + 1;
	int32 BracketDepth = 1;

	while (Pos < Len)
	{
		auto Char = InString[Pos];
		if (Char == '(')
			BracketDepth += 1;
		if (Char == ')')
		{
			BracketDepth -= 1;
			if (BracketDepth == 0)
			{
				return Pos;
			}
		}
		Pos += 1;
	}

	return -1;
}

FAngelscriptPreprocessor::FChunk& FAngelscriptPreprocessor::ResolveFilePos(FFile& File, int32 FilePos, int32& OutChunkPos)
{
	for (FChunk& Chunk : File.ChunkedCode)
	{
		if (FilePos >= Chunk.ChunkStartPos && FilePos < Chunk.ChunkEndPos)
		{
			OutChunkPos = FilePos - Chunk.ChunkStartPos;
			return Chunk;
		}
	}

	OutChunkPos = -1;
	return File.ChunkedCode[0];
}

void FAngelscriptPreprocessor::ReplaceWithBlankFilePos(FFile& File, int32 StartPos, int32 EndPos)
{
	int32 StartInChunk;
	FChunk& Chunk = ResolveFilePos(File, StartPos, StartInChunk);

	int32 EndInChunk;
	FChunk& ChunkEnd = ResolveFilePos(File, EndPos, EndInChunk);

	if (!ensure(&Chunk == &ChunkEnd))
		return;

	ReplaceWithBlank(Chunk, StartInChunk, EndInChunk);
}

void FAngelscriptPreprocessor::FileWideError(FFile& File, const FString& Message)
{
	FAngelscriptManager::FDiagnostic Diagnostic;
	Diagnostic.Message = Message;
	Diagnostic.Row = 1;
	Diagnostic.Column = 1;
	Diagnostic.bIsError = true;
	Diagnostic.bIsInfo = false;

	FAngelscriptManager::Get().ScriptCompileError(File.AbsoluteFilename, Diagnostic);
}

void FAngelscriptPreprocessor::FileWideWarning(FFile& File, const FString& Message)
{
	FAngelscriptManager::FDiagnostic Diagnostic;
	Diagnostic.Message = Message;
	Diagnostic.Row = 1;
	Diagnostic.Column = 1;
	Diagnostic.bIsError = false;
	Diagnostic.bIsInfo = false;

	FAngelscriptManager::Get().ScriptCompileError(File.AbsoluteFilename, Diagnostic);
}

void FAngelscriptPreprocessor::LineError(FFile& File, int32 Line, const FString& Message)
{
	FAngelscriptManager::FDiagnostic Diagnostic;
	Diagnostic.Message = Message;
	Diagnostic.Row = Line;
	Diagnostic.Column = 1;
	Diagnostic.bIsError = true;
	Diagnostic.bIsInfo = false;

	FAngelscriptManager::Get().ScriptCompileError(File.AbsoluteFilename, Diagnostic);
}

void FAngelscriptPreprocessor::ChunkError(FFile& File, FChunk& Chunk, const FString& Message)
{
	FAngelscriptManager::FDiagnostic Diagnostic;
	Diagnostic.Message = Message;
	Diagnostic.Row = Chunk.FileLineNumber;
	Diagnostic.Column = 1;
	Diagnostic.bIsError = true;
	Diagnostic.bIsInfo = false;

	FAngelscriptManager::Get().ScriptCompileError(File.AbsoluteFilename, Diagnostic);
}

void FAngelscriptPreprocessor::MacroError(FFile& File, FMacro& Macro, const FString& Message)
{
	FAngelscriptManager::FDiagnostic Diagnostic;
	Diagnostic.Message = Message;
	Diagnostic.Row = Macro.FileLineNumber;
	Diagnostic.Column = 1;
	Diagnostic.bIsError = true;
	Diagnostic.bIsInfo = false;

	FAngelscriptManager::Get().ScriptCompileError(File.AbsoluteFilename, Diagnostic);

}

FString FAngelscriptPreprocessor::ReadIdentifier(FFile& File, int32 Pos)
{
	int32 StartPos = Pos;
	int32 EndPos = Pos;
	while (EndPos < File.RawCode.Len())
	{
		int16 Char = File.RawCode[EndPos];
		if (Char == '\n' || Char == '/' || Char == '{')
			break;
		EndPos += 1;
	}

	return File.RawCode.Mid(StartPos, EndPos - StartPos).TrimStartAndEnd();
}

bool FAngelscriptPreprocessor::ParsePreProc(FFile& File, int32 LineNumber, const FString& PreProc)
{
	FString Lookup = PreProc;
	bool bNegate = false;
	if (PreProc.Len() != 0 && PreProc[0] == '!')
	{
		bNegate = true;
		Lookup = Lookup.Mid(1);
	}

	bool* bValue = PreprocessorFlags.Find(Lookup);
	if (bValue == nullptr)
	{
		LineError(File, LineNumber, FString::Printf(TEXT("Invalid preprocessor condition: %s"), *PreProc));
		bHasError = true;
		return false;
	}

	return *bValue != bNegate;
}

void FAngelscriptPreprocessor::KillRawLine(FFile& File, int32 FromPos)
{
	int32 EndPos = FromPos;
	while (EndPos < File.RawCode.Len())
	{
		int16 Char = File.RawCode[EndPos];
		if (Char == '\n' || Char == '/')
			break;

		File.RawCode[EndPos] = ' ';
		EndPos += 1;
	}
}

void FAngelscriptPreprocessor::StripCommentsFromLine(FString& Line)
{
	bool bInLineComment = false;
	bool bInString = false;
	bool bInBlockComment = false;

	for (int32 i = 0, Count = Line.Len(); i < Count; ++i)
	{
		auto Char = Line[i];

		if (Char == '"' && !bInLineComment && !bInBlockComment)
		{
			bInString = !bInString;
		}

		if (Char == '/' && (i < Count-1) && !bInString && !bInLineComment && !bInBlockComment)
		{
			auto NextChar = Line[i + 1];
			if (NextChar == '/')
			{
				bInLineComment = true;
			}
			else if (NextChar == '*')
			{
				bInBlockComment = true;
			}
		}

		if (Char == '\n' && bInLineComment)
		{
			bInLineComment = false;
		}

		if (bInBlockComment || bInLineComment)
		{
			Line[i] = ' ';
		}

		if (Char == '*' && (i < Count - 1) && bInBlockComment)
		{
			auto NextChar = Line[i + 1];
			if (NextChar == '/')
			{
				Line[i + 1] = ' ';
				bInBlockComment = false;
			}
		}
	}
}