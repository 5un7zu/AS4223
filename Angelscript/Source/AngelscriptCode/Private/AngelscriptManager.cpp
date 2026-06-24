#include "AngelscriptManager.h"
#include "Preprocessor/AngelscriptPreprocessor.h"
#include "ClassGenerator/AngelscriptClassGenerator.h"
#include "ClassGenerator/ASClass.h"
#include "Debugging/AngelscriptDebugServer.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopedSlowTask.h"
#include "Async/Async.h"
#include "Engine/Engine.h"
#include "UObject/Package.h"
#include "Kismet/KismetSystemLibrary.h"

#include "AngelscriptInclude.h"
#include "AngelscriptBinds.h"
#include "AngelscriptDocs.h"
#include "AngelscriptBindDatabase.h"

#include "StaticJIT/PrecompiledData.h"
#include "StaticJIT/AngelscriptStaticJIT.h"

#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBorder.h"

#include "StartAngelscriptHeaders.h"
#include "as_context.h"
#include "as_scriptengine.h"
#include "as_scriptfunction.h"
#include "as_module.h"
#include "EndAngelscriptHeaders.h"

#include "DynamicJIT/jitconfig.h"
#if AS_ENABLE_DYNAMIC_JIT
	#include "DynamicJIT/as_jit.h"
#endif


DEFINE_LOG_CATEGORY(Angelscript);

FAngelscriptManager::FAngelscriptDebugStack* GAngelscriptStack = nullptr;
static FAngelscriptManager GAngelscriptManager;
static bool GAngelscriptLineReentry = false;
bool FAngelscriptManager::bSimulateCooked = false;
bool FAngelscriptManager::bTestErrors = false;
bool FAngelscriptManager::bIsHotReloading = false;

UObject* FAngelscriptManager::CurrentWorldContext = nullptr;
thread_local FAngelscriptContextPool GAngelscriptContextPool;

void LogAngelscriptError(asSMessageInfo* Message, void* DataPtr);
void LogAngelscriptException(asIScriptContext* Context);
void AngelscriptLineCallback(asIScriptContext* Context, void* DataPtr);

void* AngelscriptMalloc(size_t Size, size_t Alignment);
void AngelscriptFree(void* Address);

static FAutoConsoleCommand ConsoleRecompileAllScripts(
	TEXT("Angelscript.RecompileAllScripts"),
	TEXT("Mark all scripts for recompile the next time hot reload is calculated. Only works if hot reloading is enabled."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
	[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		FAngelscriptManager::Get().bTriggerRecompileAll = true;
	})
);

FAngelscriptManager& FAngelscriptManager::Get()
{
	return GAngelscriptManager;
}

FString FAngelscriptManager::GetScriptRootDirectory()
{
	return GAngelscriptManager.RootPath;
}

UPackage* FAngelscriptManager::GetPackage()
{
	return GAngelscriptManager.AngelscriptPackage;
}

void FAngelscriptManager::Initialize()
{
	FAngelscriptManager::bSimulateCooked = FParse::Param(FCommandLine::Get(), TEXT("as-simulate-cooked"));
	FAngelscriptManager::bTestErrors = FParse::Param(FCommandLine::Get(), TEXT("as-test-errors"));

	RootPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Script"));

	// Store the angelscript package we create everything into
	AngelscriptPackage = NewObject<UPackage>(nullptr, FName(TEXT("/Script/Angelscript")), RF_Public | RF_Standalone);
	AngelscriptPackage->SetPackageFlags(PKG_CompiledIn);
	AngelscriptPackage->AddToRoot();

	// Create the script root folder if it doesn't exist
	auto& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*GetScriptRootDirectory()))
		FileManager.MakeDirectory(*GetScriptRootDirectory(), true);

	/**
	 * Tell angelscript to use the appropriate allocators.
	 */
	asSetGlobalMemoryFunctions(&AngelscriptMalloc, &AngelscriptFree);
	asSetAllocScriptObjectFunction(&UASClass::AllocScriptObject, &UASClass::FinishConstructObject);
	asIScriptObject::OffsetToClass = offsetof(UObject, ClassPrivate);
	asIScriptObject::OffsetToScriptType = offsetof(UClass, ScriptTypePtr);

	/**
	 * Set up angelscript engine, used to bind c++ functions
	 * and compile script modules.
	 */
	Engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);

	Engine->SetEngineProperty(asEP_ALLOW_UNSAFE_REFERENCES, 1);
	Engine->SetEngineProperty(asEP_USE_CHARACTER_LITERALS, 1);
	Engine->SetEngineProperty(asEP_ALLOW_MULTILINE_STRINGS, 1);
	Engine->SetEngineProperty(asEP_SCRIPT_SCANNER, 1);

	Engine->SetEngineProperty(asEP_OPTIMIZE_BYTECODE, 1);

	Engine->SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT, 0);
	Engine->SetEngineProperty(asEP_ALTER_SYNTAX_NAMED_ARGS, 1);

	Engine->SetEngineProperty(asEP_DISALLOW_VALUE_ASSIGN_FOR_REF_TYPE, 1);
	Engine->SetEngineProperty(asEP_ALLOW_IMPLICIT_HANDLE_TYPES, 1);
	Engine->SetEngineProperty(asEP_REQUIRE_ENUM_SCOPE, 1);
	Engine->SetEngineProperty(asEP_ALWAYS_IMPL_DEFAULT_CONSTRUCT, 1);

	Engine->SetMessageCallback(asFUNCTION(LogAngelscriptError), 0, asCALL_CDECL);

	FAngelscriptStaticJIT* StaticJIT = nullptr;

	bGeneratePrecompiledData = FParse::Param(FCommandLine::Get(), TEXT("as-generate-precompiled-data"));
	bUsePrecompiledData = !bGeneratePrecompiledData && !FParse::Param(FCommandLine::Get(), TEXT("as-ignore-precompiled-data")) && !IsRunningCommandlet();
	bScriptDevelopmentMode = GIsEditor || FParse::Param(FCommandLine::Get(), TEXT("as-development-mode"));

	if (bGeneratePrecompiledData)
		PrecompiledData = new FAngelscriptPrecompiledData(Engine);

#if AS_ENABLE_DYNAMIC_JIT
	if (FParse::Param(FCommandLine::Get(), TEXT("as-dynamic-jit")))
	{
		// The dynamic JIT can be used to speed up angelscript code during development
		//  It should not be used in cooked games, we use the static JIT for that.
		Engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, 1);

		asCJITCompiler* JITCompiler = new asCJITCompiler(JIT_NO_SUSPEND | JIT_SYSCALL_FPU_NORESET);
		Engine->SetJITCompiler(JITCompiler);
	}
	else
#endif
	if (bGeneratePrecompiledData || bUsePrecompiledData)
	{
		Engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, 1);

		StaticJIT = new FAngelscriptStaticJIT();

#if AS_CAN_GENERATE_JIT
		StaticJIT->bGenerateOutputCode = bGeneratePrecompiledData;
#endif

		Engine->SetJITCompiler(StaticJIT);
	}
	else
	{
#if !WITH_AS_DEBUGSERVER && !WITH_AS_DEBUGVALUES
		Engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, 1);
#endif
	}

	/*
	Start the debug server that external tools can connect to.
	*/
#if WITH_AS_DEBUGSERVER
	if (!bGeneratePrecompiledData)
		DebugServer = new FAngelscriptDebugServer;
#endif

#if AS_USE_BIND_DB
	{
		FAngelscriptScopeTimer Timer(TEXT("load bind database"));
		FAngelscriptBindDatabase::Get().Load(GetScriptRootDirectory() / TEXT("Binds.Cache"));
	}
#endif

	/**
	 * Set everything up for angelscript usage.
	 */
	{
		FAngelscriptScopeTimer Timer(TEXT("== bindings total =="));
		BindScriptTypes();
	}
	
#if !AS_USE_BIND_DB
	// If we aren't using the database, write it during cook
	if (IsRunningCommandlet() || FParse::Param(FCommandLine::Get(), TEXT("write-bind-db")))
		FAngelscriptBindDatabase::Get().Save(GetScriptRootDirectory() / TEXT("Binds.Cache"));
#elif AS_USE_BIND_DB
	FAngelscriptBindDatabase::Get().Clear();
#endif

	// Load precompiled data if it is available and we can use it
	if (bUsePrecompiledData)
	{
		FAngelscriptScopeTimer Timer(TEXT("load precompiled data"));

		FString Filename = GetScriptRootDirectory() / TEXT("PrecompiledScript.Cache");
		if (IFileManager::Get().FileExists(*Filename))
		{
			PrecompiledData = new FAngelscriptPrecompiledData(Engine);
			PrecompiledData->Load(Filename);

			if (!PrecompiledData->IsValidForCurrentBuild())
			{
				delete PrecompiledData;
				PrecompiledData = nullptr;

				UE_LOG(Angelscript, Warning, TEXT("Loaded angelscript precompiled data was for a different build configuration. Discarding all precompiled data."));
			}

			if (PrecompiledData != nullptr)
				PrecompiledData->ApplyJITToTemplateTypes();
		}
	}

	// Perform the initial compile of all script files
	InitialCompile();

	bool bForcedExit = false;

#if AS_CAN_GENERATE_JIT
	// If we're in static jit generate mode, write it to the output files
	if (StaticJIT != nullptr && StaticJIT->bGenerateOutputCode)
	{
		StaticJIT->WriteOutputCode();
		bForcedExit = true;
	}
#endif

	// Save out precompiled data if we indicated we should
	if (bGeneratePrecompiledData)
	{
		FString Filename = GetScriptRootDirectory() / TEXT("PrecompiledScript.Cache");
		PrecompiledData->InitFromActiveScript();
		PrecompiledData->Save(Filename);
		bForcedExit = true;
	}

	// Delete any precompiled data we used during initial compile
	if (PrecompiledData != nullptr)
	{
		delete PrecompiledData;
		PrecompiledData = nullptr;
	}

	// We may have requested an exit due to compilation
	if (bForcedExit)
	{
		FPlatformMisc::RequestExitWithStatus(false, 0);
	}

	StartHotReloadThread();
}

void FAngelscriptManager::StartHotReloadThread()
{
	if (bUsedPrecompiledDataForPreprocessor)
		return;
	if (bHotReloadThreadStarted)
		return;
	bHotReloadThreadStarted = true;

#if AS_CAN_HOTRELOAD
	struct FAngelscriptHotReloadThread : public FRunnable
	{
		bool bRunning = true;

		uint32 Run() override
		{
			auto& Manager = FAngelscriptManager::Get();
			while(bRunning)
			{
				if (Manager.bWaitingForHotReloadResults)
				{
					Manager.ComputeHotReload(Manager.PendingHotReloadType);
					Manager.bWaitingForHotReloadResults = false;
				}
				FPlatformProcess::Sleep(0.001f);
			}
			return 0;
		}

		void Stop() override { bRunning = false; }
		void Exit() override { bRunning = false; }
	};

	FRunnableThread::Create(new FAngelscriptHotReloadThread(), TEXT("AngelscriptHotReload"), 0, EThreadPriority::TPri_Lowest);
#endif
}

FAngelscriptContext::FAngelscriptContext(UObject* WorldContext)
{
	if (WorldContext != nullptr && IsInGameThread())
	{
		PreviousWorldContext = FAngelscriptManager::CurrentWorldContext;
		FAngelscriptManager::CurrentWorldContext = WorldContext;
		bChangedWorldContext = true;
	}
	else
	{
		bChangedWorldContext = false;
	}

	asIScriptContext* ActiveContext = asGetActiveContext();
	if (ActiveContext != nullptr && ActiveContext->GetState() == asEXECUTION_ACTIVE)
	{
		Context = ActiveContext;
		Context->PushState();
		bWasNested = true;
		return;
	}

	// Take a context from the thread-local pool if we have one
	auto& LocalPool = GAngelscriptContextPool;
	if (LocalPool.FreeContexts.Num() > 0)
	{
		Context = LocalPool.FreeContexts.Pop(false);
		check(Context->GetState() != asEXECUTION_ACTIVE);
		check(Context->GetState() != asEXECUTION_SUSPENDED);
		bWasNested = false;
		return;
	}

	// Take a context from the global pool if we have one
	auto& Manager = FAngelscriptManager::Get();
	if (Manager.GlobalContextPool.Num() > 0)
	{
		FScopeLock Lock(&Manager.GlobalContextPoolLock);
		if (Manager.GlobalContextPool.Num() > 0)
		{
			Context = Manager.GlobalContextPool.Pop(false);
			check(Context->GetState() != asEXECUTION_ACTIVE);
			check(Context->GetState() != asEXECUTION_SUSPENDED);
			bWasNested = false;
			return;
		}
	}

	// Create a new context if none was found
	Context = Manager.Engine->CreateContext();
	Context->SetExceptionCallback(asFUNCTION(LogAngelscriptException), 0, asCALL_CDECL);
#if WITH_AS_DEBUGVALUES || WITH_AS_DEBUGSERVER
	Context->SetLineCallback(asFUNCTION(AngelscriptLineCallback), 0, asCALL_CDECL);
#endif
	bWasNested = false;
}

FAngelscriptContext::FAngelscriptContext(FAngelscriptContext&& Other)
{
	Context = Other.Context;
	bWasNested = Other.bWasNested;
	Other.Context = nullptr;
}

FAngelscriptContext::~FAngelscriptContext()
{
	if (bChangedWorldContext)
	{
		check(IsInGameThread());
		FAngelscriptManager::CurrentWorldContext = PreviousWorldContext;
	}

	if (Context == nullptr)
		return;

	if (bWasNested)
	{
		Context->PopState();
		return;
	}

	check(Context->GetState() != asEXECUTION_ACTIVE);
	check(Context->GetState() != asEXECUTION_SUSPENDED);

	// Return context to the thread local context poos
	auto& LocalPool = GAngelscriptContextPool;
	if (LocalPool.FreeContexts.Num() < AS_MAX_POOLED_CONTEXTS)
	{
		LocalPool.FreeContexts.Push(Context);
		return;
	}

	// Local context pool is full, return it to the global one
	auto& Manager = FAngelscriptManager::Get();
	{
		FScopeLock Lock(&Manager.GlobalContextPoolLock);
		if (Manager.GlobalContextPool.Num() < AS_MAX_POOLED_CONTEXTS)
		{
			Manager.GlobalContextPool.Push(Context);
			return;
		}
	}

	// Global context pool is also full, just deallocate the context
	Context->Release();
}

FAngelscriptContextPool::~FAngelscriptContextPool()
{
	// NOTE: Don't access FAngelscriptManager here since this destructor is being called at the destruction of every thread (it's a thread_local)
	// and there's no guarantee AngelscriptManager is still around (e.g. if another global static destroys a thread in the destructor).
	for (auto* Context : FreeContexts)
	{
		Context->Release();
	}
}

void FAngelscriptManager::BindScriptTypes()
{
	FAngelscriptBinds::CallBinds();
}

void FAngelscriptManager::FindAllScriptFilenames(TArray<FString>& OutFilenames)
{
	TArray<FString> AllFiles;
	IFileManager::Get().FindFilesRecursive(AllFiles, *GetScriptRootDirectory(), TEXT("*.as"), true, false);

	OutFilenames.Reserve(AllFiles.Num());
	for (const FString& ScriptFile : AllFiles)
	{
		/* Cooked builds skip a bunch of irrelevant script files here. */
		if (!WITH_EDITOR || FAngelscriptManager::bSimulateCooked || IsRunningGame())
		{
			// Skip editor scripts
			if (ScriptFile.Contains(TEXT("/Editor/")))
				continue;
			// Skip example scripts
			if (ScriptFile.Contains(TEXT("/Examples/")))
				continue;
			// Skip dev-specific scripts
			if (ScriptFile.Contains(TEXT("/Dev/")))
				continue;
		}

		OutFilenames.Add(ScriptFile);
	}
}

void FAngelscriptManager::InitialCompile()
{
	FString RootDir = GetScriptRootDirectory();

	bool bSuccess = true;
	TArray<TSharedRef<FAngelscriptModuleDesc>> ModulesToCompile;
	TArray<FString> Filenames;

	if (PrecompiledData != nullptr && bUsePrecompiledData && !bScriptDevelopmentMode)
	{
		FAngelscriptScopeTimer Timer(TEXT("instantiating precompiled descriptors"));

		// Use precompiled data instead of the preprocessor
		bUsedPrecompiledDataForPreprocessor = true;
		ModulesToCompile = PrecompiledData->GetModulesToCompile();
		
#if AS_CAN_HOTRELOAD
		UE_LOG(Angelscript, Warning, TEXT("Using fully precompiled scripts. Hot reloading is disabled for this run."));
		UE_LOG(Angelscript, Warning, TEXT("Delete PrecompiledScript.Cache or run with -as-development-mode flag to enable hot reload."));
#endif
	}
	else
	{
		// Use preprocessor to read script files from disk
		FAngelscriptPreprocessor Preprocessor(RootDir);

		/* Add all files from the script root recursively.*/
		FindAllScriptFilenames(Filenames);

		RootDir += TEXT("/"); // Needed for MakePathRelativeTo to work
		for (FString& Filename : Filenames)
		{
			FString RelativePath = Filename;
			FPaths::MakePathRelativeTo(RelativePath, *RootDir);
			Preprocessor.AddFile(RelativePath);

			UpdateHotReloadState(Filename, RelativePath, ECompileType::Initial);
		}

		bSuccess = Preprocessor.Preprocess();
		ModulesToCompile = Preprocessor.GetModulesToCompile();
	}

	if (bSuccess)
	{
		ECompileResult Result = CompileModules(ECompileType::Initial, ModulesToCompile);
		if (Result == ECompileResult::Error)
		{
			bSuccess = false;
		}
	}
	else
	{
		UE_LOG(Angelscript, Error, TEXT("Angelscript preprocessing failed!"));
	}

	if (!bSuccess && !IsRunningCommandlet())
	{
		// Next hot-reload compiles everything, since it's hard to tell what needs reloading.
		for (const FString& Filename : Filenames)
		{
			FString RelativePath = Filename;
			FPaths::MakePathRelativeTo(RelativePath, *RootDir);

			PreviouslyFailedReloadFiles.Add(RelativePath);
		}

		// Prematurely start the hot reload thread since we will be using it in our modal window
		StartHotReloadThread();

		auto PromptWindow = SNew(SWindow)
			.Title(FText::FromString("Angelscript Compile Errors"))
			.ClientSize(FVector2D(800, 600))
			.SizingRule(ESizingRule::UserSized);

		auto PromptText = SNew(STextBlock);
		PromptWindow->SetContent(
			SNew(SBorder)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
					.Padding(10.f)
					[
						PromptText
					]
			]);

		auto TickHandle = FSlateApplication::Get().GetOnModalLoopTickEvent().AddLambda([&](float DeltaTime)
		{
			if (PreviouslyFailedReloadFiles.Num() == 0)
			{
				// We succesfully compiled! Close the prompt.
				FSlateApplication::Get().RequestDestroyWindow(PromptWindow);
				bSuccess = true;
			}

			// Show an error and prompt for retry
			FString Callstack = FormatDiagnostics();
			FString Message = FString::Printf(
				TEXT("Angelscript code failed to compile at engine startup.\n")
				TEXT("Various assets will not load correctly without working angelscript code.\n")
				TEXT("\n\nPlease fix the errors and save the script files to proceed to open the editor.")
				TEXT("\n\n%s"),
				*Callstack);
			PromptText->SetText(FText::FromString(Message));

			// Make sure we detect hot reloads when we need them
			CheckForHotReload(ECompileType::FullReload);

			// Run the debug server if we have one to send diagnostics through
#if WITH_AS_DEBUGSERVER
			if (DebugServer != nullptr)
				DebugServer->ProcessMessages();
#endif
		});

		FSlateApplication::Get().AddModalWindow(PromptWindow, nullptr);
		FSlateApplication::Get().GetOnModalLoopTickEvent().Remove(TickHandle);

		if (!bSuccess)
			FPlatformMisc::RequestExit(false);
	}

	bDidInitialCompileSucceed = bSuccess;
	bIsInitialCompileFinished = true;

#if WITH_EDITOR
	if (FParse::Param(FCommandLine::Get(), TEXT("dump-as-doc")))
	{
		FAngelscriptDocs::DumpDocumentation(Engine);
		FPlatformMisc::RequestExit(false);
	}
#endif
}

bool FAngelscriptManager::PerformHotReload(ECompileType CompileType, const TArray<FString>& InReloadFiles)
{
	TGuardValue<bool> ScopeHotReloading(FAngelscriptManager::bIsHotReloading, true);
	FAngelscriptScopeTimer Timer(TEXT("==script reload total =="));

	// Create progress indicator
	FScopedSlowTask SlowTask(3.f, FText::FromString(TEXT("Angelscript Hot Reload")));
	if (CompileType == ECompileType::FullReload && bIsInitialCompileFinished)
		SlowTask.MakeDialogDelayed(0.5f);
	SlowTask.EnterProgressFrame(0.5f);

	ResetDiagnostics();

	FString RootDir = GetScriptRootDirectory();
	FAngelscriptPreprocessor Preprocessor(RootDir);

	TArray<FString> FileList;
	FileList.Append(InReloadFiles);

	// Any files we tried to reload before but failed to should also be reload now.
	auto& FileManager = IFileManager::Get();
	for (FString& FailedFile : PreviouslyFailedReloadFiles)
	{
		// Ignore files that failed before and now don't exist anymore
		if (!FileManager.FileExists(*(RootDir / FailedFile)))
			continue;

		FileList.AddUnique(FailedFile);
	}
	PreviouslyFailedReloadFiles.Empty();

	// If we're reloading a file, all modules dependent on that file should also reload.
	TArray<FString> DependenciesToReload;
	for (const FString& ReloadFile : FileList)
	{
		auto* Dependents = DependentsByRelativeFilename.Find(ReloadFile);
		if (Dependents != nullptr)
		{
			for (auto DependentModule : *Dependents)
			{
				for (auto& ModuleCode : DependentModule->Code)
				{
					DependenciesToReload.AddUnique(ModuleCode.RelativeFilename);
				}
			}
		}
	}

	for (const FString& Dependency : DependenciesToReload)
	{
		FileList.AddUnique(Dependency);
	}

	// Mark all needed files for preprocessing
	for (const FString& RelativePath : FileList)
	{
		UE_LOG(Angelscript, Log, TEXT("Hot reloading angelscript file %s."), *RelativePath);
		Preprocessor.AddFile(RelativePath);

		// We mark the file as reloaded regardless of whether our compile
		// fails later or not, so we don't continually try to reload it.
		UpdateHotReloadState(RootDir / RelativePath, RelativePath, CompileType);
	}

	bool bPreprocessSuccess = Preprocessor.Preprocess();
	if (!bPreprocessSuccess)
	{
		UE_LOG(Angelscript, Error, TEXT("Hot reload failed in preprocessing. Keeping all old angelscript code."));
		PreviouslyFailedReloadFiles.Append(FileList);
		EmitDiagnostics();
		return false;
	}

	// Notify for progress after preprocessor
	SlowTask.EnterProgressFrame(2.5f);

	ECompileResult Result = CompileModules(CompileType, Preprocessor.GetModulesToCompile());
	if (Result == ECompileResult::Error)
	{
		PreviouslyFailedReloadFiles.Append(FileList);
		return false;
	}

	// If the compilation was fully handled, we consider it a full reload for 
	// timestamp purposes. Not all soft reloads should queue a full reload
	// since they may not have changed anything that needs it.
	if (Result == ECompileResult::FullyHandled)
	{
		for (const FString& RelativePath : FileList)
		{
			FHotReloadState& FileState = FileHotReloadState.FindOrAdd(RelativePath);
			FileState.LastFullReload = FileState.LastSoftReload;
		}
	}

	return true;
}

void FAngelscriptManager::CheckForHotReload(ECompileType CompileType)
{
	// Still waiting for hot reload results to come back,
	// so don't do anything for now.
	if (bWaitingForHotReloadResults)
		return;

	// If we used precompiled data we can't hot reload at all
	if (bUsedPrecompiledDataForPreprocessor)
		return;

	// Check if anything is queued for hot reload
	auto& FileList = (CompileType == ECompileType::FullReload) ? FilesQueuedForFullReload : FilesQueuedForSoftReload;
	if (FileList.Num() != 0)
	{
		// Background task gave us stuff to reload, so do it now
		PerformHotReload(CompileType, FileList);
		FileList.Empty();
	}
	else
	{
		// If we asked to recompile everything, clear the hot reload state so all files appear as new files
		if (bTriggerRecompileAll)
		{
			FileHotReloadState.Empty();
			bTriggerRecompileAll = false;
		}

		// Spawn new background task to check for reloads
		PendingHotReloadType = CompileType;
		bWaitingForHotReloadResults = true;
	}
}

static bool HasGameWorld()
{
	for(const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if(Context.World()->IsGameWorld())
		{
			return true;
		}
	}
	return false;
}

void FAngelscriptManager::Tick(float DeltaTime)
{
#if AS_CAN_HOTRELOAD
	// Only check for hot reloads periodically instead of every tick
	double CurrentTime = FPlatformTime::Seconds();
	if (NextHotReloadCheck > CurrentTime && !bWaitingForHotReloadResults)
		return;

	NextHotReloadCheck = CurrentTime + 0.1;

	// If we're in PIE or cooked, only soft reloads are allowed,
	// otherwise we can do a full reload and reinstantiate all
	// editor objects using unreal's hot reload mechanisms.
	if (!GIsEditor || HasGameWorld())
	{
		CheckForHotReload(ECompileType::SoftReloadOnly);
	}
	else
	{
		CheckForHotReload(ECompileType::FullReload);
	}
#endif
#if WITH_AS_DEBUGSERVER
	if(DebugServer != nullptr)
		DebugServer->Tick();
#endif
}

TStatId FAngelscriptManager::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FAngelscriptManager, STATGROUP_Tickables);
}

void FAngelscriptManager::UpdateHotReloadState(const FString& AbsolutePath, const FString& RelativePath, ECompileType CompileType)
{
	auto& FileManager = IFileManager::Get();
	FDateTime FileTime = FileManager.GetTimeStamp(*AbsolutePath);

	FHotReloadState& FileState = FileHotReloadState.FindOrAdd(RelativePath);

	// Soft reload timestamp is always updated, even for a full
	// reload, since a full reload implies a soft reload.
	FileState.LastSoftReload = FileTime;

	// Soft reloads do not update the full reload timestamp,
	// so next time we are able to do a full reload we automatically
	// trigger it and update everything.
	if (CompileType != ECompileType::SoftReloadOnly)
		FileState.LastFullReload = FileTime;
}

void FAngelscriptManager::ComputeHotReload(ECompileType CompileType)
{
	// Clear any previous data we had
	FilesQueuedForFullReload.Empty();
	FilesQueuedForSoftReload.Empty();

	auto& FileList = (CompileType == ECompileType::FullReload) ? FilesQueuedForFullReload : FilesQueuedForSoftReload;

	// Check all files in script directory for hot reload need
	FString RootDir = GetScriptRootDirectory();
	auto& FileManager = IFileManager::Get();

	TArray<FString> Filenames;
	FindAllScriptFilenames(Filenames);

	RootDir += TEXT("/"); // Needed for MakePathRelativeTo to work

	for (FString& Filename : Filenames)
	{
		FString RelativePath = Filename;
		FPaths::MakePathRelativeTo(RelativePath, *RootDir);

		FHotReloadState* FileState = FileHotReloadState.Find(RelativePath);
		if (FileState == nullptr)
		{
			// File didn't exist before, so definitely hot reload it
			FileList.Add(RelativePath);
		}
		else
		{
			// Check the modified time of the file with our recorded one
			FDateTime CompiledTime = (CompileType == ECompileType::FullReload) ? FileState->LastFullReload : FileState->LastSoftReload;
			FDateTime FileTime = FileManager.GetTimeStamp(*Filename);

			if (CompiledTime != FileTime)
			{
				// File on disk is newer, queue reload
				FileList.Add(RelativePath);
			}
		}
	}
}

FAngelscriptManager::FGlobalFunction* FAngelscriptManager::FindGlobalFunction(FName FunctionName, bool bInInnerFrame)
{
	asIScriptContext* Context = asGetActiveContext();
	if (Context == nullptr)
	{
		ensure(false);
		return nullptr;
	}

	asIScriptFunction* Function = Context->GetFunction(bInInnerFrame ? 1 : 0);
	if (Function == nullptr)
	{
		ensure(false);
		return nullptr;
	}

	asIScriptModule* Module = Function->GetModule();
	FGlobalFunctionMap* Functions = CachedGlobalFunctions.Find(Module);
	if (Functions == nullptr)
	{
		return nullptr;
	}

	return Functions->Functions.Find(FunctionName);
}

void FAngelscriptManager::SwapInModules(const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& Modules, TArray<TSharedRef<FAngelscriptModuleDesc>>& DiscardedModules)
{
	for (auto Module : Modules)
	{
		// Mark old modules as outdated
		auto* OldModule = ActiveModules.Find(Module->ModuleName);
		if (OldModule != nullptr)
		{
			DiscardedModules.Add(*OldModule);

			// Need to rename the angelscript module to something so
			// we don't look it up later.
			FString TrashName = FString::Printf(TEXT("%s_OLD_%d"), *Module->ModuleName, TempNameIndex);
			TempNameIndex += 1;

			if ((*OldModule)->ScriptModule)
			{
				SetOutdated((*OldModule)->ScriptModule);
				(*OldModule)->ScriptModule->SetName(TCHAR_TO_ANSI(*TrashName));
			}
		}

		if (Module->ScriptModule != nullptr)
		{
			// Rename the new module to the right name
			Module->ScriptModule->SetName(TCHAR_TO_ANSI(*Module->ModuleName));
		}

		ActiveModules.Add(Module->ModuleName, Module);

		// Mark dependencies for new modules
		for (FString& Dependency : Module->DependencyRelativeFilenames)
			DependentsByRelativeFilename.FindOrAdd(Dependency).AddUnique(Module);
	}

	// Update dependencies for discarded modules
	for (auto OldModule : DiscardedModules)
	{
		for (FString& Dependency : OldModule->DependencyRelativeFilenames)
			DependentsByRelativeFilename.FindOrAdd(Dependency).Remove(OldModule);
		if (OldModule->ScriptModule)
			CachedGlobalFunctions.Remove(OldModule->ScriptModule);
	}
}

TSharedPtr<struct FAngelscriptModuleDesc> FAngelscriptManager::GetModule(asIScriptModule* Module)
{
	FGlobalFunctionMap* Functions = CachedGlobalFunctions.Find(Module);
	if (Functions == nullptr)
		return nullptr;
	return Functions->ModuleDesc;
}

void FAngelscriptManager::UpdateGlobalFunctionCache(TSharedRef<FAngelscriptModuleDesc> Module)
{
	if (Module->ScriptModule == nullptr)
		return;

	FGlobalFunctionMap& Functions = CachedGlobalFunctions.FindOrAdd(Module->ScriptModule);
	Functions.ModuleDesc = Module;

	// Imported modules
	for (FString& ImportName : Module->ImportedModules)
	{
		auto OtherModule = GetModule(ImportName);
		if (!OtherModule.IsValid())
			continue;
		if (OtherModule->ScriptModule == nullptr)
			continue;
	
		FGlobalFunctionMap& OtherFunctions = CachedGlobalFunctions.FindOrAdd(OtherModule->ScriptModule);
		Functions.Functions.Append(OtherFunctions.Functions);
	}

	// Declared functions
	for (auto ClassDesc : Module->Classes)
	{
		if (ClassDesc->Class == nullptr)
			continue;

		if (ClassDesc->bIsStaticsClass)
			Functions.ClassDefaultObject = ClassDesc->Class->GetDefaultObject();

		for (auto FunctionDesc : ClassDesc->Methods)
		{
			if (!FunctionDesc->bIsStatic)
				continue;
			if (FunctionDesc->Function == nullptr)
				continue;

			Functions.Functions.Add(
				FunctionDesc->Function->GetFName(),
				{ ClassDesc->Class->GetDefaultObject(), FunctionDesc->Function });
		}
	}
}

ECompileResult FAngelscriptManager::CompileModules(ECompileType CompileType, const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& Modules)
{
	// Create progress indicator
	FScopedSlowTask SlowTask(3.f, FText::FromString(TEXT("Script Module Compilation")));
	if (CompileType == ECompileType::FullReload && bIsInitialCompileFinished)
		SlowTask.MakeDialogDelayed(0.5f);

	bool bWasFullyHandled = true;
	bool bHadCompileErrors = false;

	// Set up captures for diagnostic messages
	ResetDiagnostics();
	for (auto Module : Modules)
	{
		for (auto Section : Module->Code)
		{
			auto& Diag = Diagnostics.FindOrAdd(Section.AbsoluteFilename);
			Diag.Filename = Section.AbsoluteFilename;
		}
	}

	// Always compile every module in the list
	{
		FAngelscriptScopeTimer Timer(TEXT("script compilation"));
		int32 ProgressUpdateCounter = 0;
		int32 ProgressUpdatesDone = 0;
		for (auto Module : Modules)
		{
			// Update progress indicator
			if (--ProgressUpdateCounter <= 0 && ProgressUpdatesDone < 10)
			{
				SlowTask.EnterProgressFrame(0.1f);
				ProgressUpdateCounter = FMath::Max(Modules.Num() / 10, 10);
				ProgressUpdatesDone += 1;
			}

			// Find all modules, either old or currently compiling, that we should import.
			bool bImportErrors = false;

			TArray<TSharedRef<FAngelscriptModuleDesc>> ImportedModules;
			for (FString& ImportName : Module->ImportedModules)
			{
				TSharedPtr<FAngelscriptModuleDesc> FoundModule;
				bool bFound = false;
				for (auto OtherModule : Modules)
				{
					if (OtherModule->ModuleName == ImportName)
					{
						FoundModule = OtherModule;
						break;
					}
				}
				if (!FoundModule.IsValid())
				{
					auto* ExistingModule = ActiveModules.Find(ImportName);
					if (ExistingModule != nullptr)
						FoundModule = *ExistingModule;
				}

				if (FoundModule.IsValid() && !FoundModule->bCompileError)
				{
					ImportedModules.Add(FoundModule.ToSharedRef());
				}
				else
				{
					if (FoundModule.IsValid() && FoundModule->bCompileError)
					{
						UE_LOG(Angelscript, Error,
							TEXT("Could not compile module %s: imported module %s had compile errors."),
							*Module->ModuleName, *ImportName);
					}
					else
					{
						ScriptCompileError(Module, 1, FString::Printf(
							TEXT("Could not compile module %s: could not find module %s to import."),
							*Module->ModuleName, *ImportName));
					}
					bImportErrors = true;
				}
			}

			if (bImportErrors)
			{
				// Don't even try to compile if we couldn't import everything
				Module->bCompileError = true;
				bHadCompileErrors = true;
			}
			else
			{
				// Actually compile the angelscript module
				CompileModule(CompileType, Module, ImportedModules);

				// Cancel out on a compile error if we're
				// doing a hot-reload compile.
				if (Module->bCompileError)
					bHadCompileErrors = true;
			}
		}
	}

	// Check if any function imports would error out later
	if (!CheckFunctionImportsForNewModules(Modules))
	{
		bHadCompileErrors = true;
	}

	// Decide whether to swap in the new modules or not
	bool bShouldSwapInModules = true;

	// In script reloads, don't swap in anything unless
	// *everything* compiled without errors, so we don't
	// end up in inconsistent state.
	if (bHadCompileErrors)
	{
		UE_LOG(Angelscript, Error, TEXT("Hot reload failed due to script compile errors. Keeping all old script code."));
		bShouldSwapInModules = false;
	}

	TArray<TSharedRef<FAngelscriptModuleDesc>> DiscardedModules;


	if (bShouldSwapInModules)
	{
		FAngelscriptClassGenerator ClassGenerator;

		for (auto Module : Modules)
		{
			if (Module->ScriptModule != nullptr)
			{
				// Generate classes for the module based on the preprocessed data and the compiled angelscript data
				ClassGenerator.AddModule(Module);
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.5f, FText::FromString(TEXT("Class Generator Setup")));

		// Perform the actual reload
		auto ReloadReq = ClassGenerator.Setup();

		// Emit diagnostics before we go into potentially very slow unreal reload
		EmitDiagnostics();

		// Update progress indicator
		SlowTask.EnterProgressFrame(1.5f, FText::FromString(TEXT("Class Generation")));

		switch (ReloadReq)
		{
		case FAngelscriptClassGenerator::EReloadRequirement::SoftReload:
			SwapInModules(Modules, DiscardedModules);
			ClassGenerator.PerformSoftReload();
		break;
		case FAngelscriptClassGenerator::EReloadRequirement::FullReloadSuggested:
			if (CompileType == ECompileType::SoftReloadOnly)
			{
#if WITH_EDITOR
				FString Msg =
					TEXT("Performing a Soft Reload during PIE. New UPROPERTY()s and UFUNCTION()s won't show up")
					TEXT(" until full reload. A Full Reload will be queued for after PIE ends.");
				UE_LOG(Angelscript, Warning, TEXT("%s"), *Msg);

				for (auto Module : Modules)
				{
					if (ClassGenerator.WantsFullReload(Module))
						ScriptCompileError(Module, 1, Msg, false);
				}
#endif
				bWasFullyHandled = false;
				SwapInModules(Modules, DiscardedModules);
				ClassGenerator.PerformSoftReload();
			}
			else
			{
				SwapInModules(Modules, DiscardedModules);
				ClassGenerator.PerformFullReload();
			}
		break;
		case FAngelscriptClassGenerator::EReloadRequirement::FullReloadRequired:
			if (CompileType == ECompileType::SoftReloadOnly)
			{
				FString Msg =
					TEXT("Full Reload is required due to UPROPERTY() or UFUNCTION() changes, but cannot")
					TEXT(" perform a full reload right now. Keeping old angelscript code active.");
				UE_LOG(Angelscript, Error, TEXT("%s"), *Msg);

				for (auto Module : Modules)
				{
					if (ClassGenerator.NeedsFullReload(Module))
						ScriptCompileError(Module, 1, Msg, true);
				}
				bShouldSwapInModules = false;
			}
			else
			{
				SwapInModules(Modules, DiscardedModules);
				ClassGenerator.PerformFullReload();
			}
		break;
		case FAngelscriptClassGenerator::EReloadRequirement::Error:
			UE_LOG(Angelscript, Error, TEXT("An error was encountered during angelscript hot reload. Keeping old angelscript code active."));
			bShouldSwapInModules = false;
			bHadCompileErrors = true;
		break;
		}
	}

	if (bShouldSwapInModules)
	{
		// Actually delete old modules
		{
			FAngelscriptScopeTimer PostTimer(TEXT("old module cleanup"));
			for (auto OldModule : DiscardedModules)
			{
				if (OldModule->ScriptModule != nullptr)
				{
					// Discard it from the engine as well
					Engine->DiscardModule(OldModule->ScriptModule->GetName());
					OldModule->ScriptModule = nullptr;
				}
			}
		}

		// We keep a cache of all global functions so we can look them up faster at runtime
		{
			FAngelscriptScopeTimer PostTimer(TEXT("update global function cache"));
			for (auto Module : Modules)
				UpdateGlobalFunctionCache(Module);
		}

		// We changed some modules, so we should re-resolve all declared imports in all modules
		//  Technically we could store dependencies for these as well and only re-resolve as needed,
		//  but it's not expensive at all so not worth doing.
		{
			FAngelscriptScopeTimer PostTimer(TEXT("resolve declared imports"));
			ResolveAllDeclaredImports();
		}
	}
	else
	{
		// Discard script modules for stuff we haven't decided to swap in
		for (auto Module : Modules)
		{
			if (Module->ScriptModule != nullptr)
			{
				Engine->DiscardModule(Module->ScriptModule->GetName());
				Module->ScriptModule = nullptr;
			}
		}
	}

	// If we have any new diagnostics, emit them again
	if (bDiagnosticsDirty)
		EmitDiagnostics();

	if (!bShouldSwapInModules || bHadCompileErrors)
		return ECompileResult::Error;

	if (OnCompileDone.IsBound())
		OnCompileDone.Broadcast();

	if (!bWasFullyHandled)
		return ECompileResult::PartiallyHandled;
	return ECompileResult::FullyHandled;
}

void FAngelscriptManager::CompileModule(ECompileType CompileType, TSharedRef<struct FAngelscriptModuleDesc> Module, const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& ImportedModules)
{
	// Modules always compile with a temporary name, the code
	// then later decides whether to use them and rename them.
	FString TempName = Module->ModuleName;
	if (CompileType != ECompileType::Initial)
	{
		TempName = FString::Printf(TEXT("%s_NEW_%d"), *TempName, TempNameIndex);
		TempNameIndex += 1;
	}

	// Generate the angelscript module
	auto* ScriptModule = Engine->GetModule(TCHAR_TO_ANSI(*TempName), asGM_ALWAYS_CREATE);

	// Add stuff from all imported modules into the newly generated module
	bool bAllImportsPreCompiled = true;
	for (auto ImportModule : ImportedModules)
	{
		if (ensure(ImportModule->ScriptModule != nullptr))
		{
			Module->DependencyRelativeFilenames.Append(ImportModule->DependencyRelativeFilenames);
			ImportIntoModule(ScriptModule, ImportModule->ScriptModule);
		}

		// If any of our imports are not precompiled, we should not use precompiled code either
		if (!ImportModule->bLoadedPrecompiledCode)
		{
			bAllImportsPreCompiled = false;
		}
	}

	// Check if we have precompiled data for this module and use it if we can
	if (PrecompiledData != nullptr && bAllImportsPreCompiled && bUsePrecompiledData)
	{
		const FAngelscriptPrecompiledModule* CompiledModule = PrecompiledData->Modules.Find(Module->ModuleName);
		if (CompiledModule != nullptr)
		{
			// Check if file content hashes are the same or not
			if (CompiledModule->CodeHash == Module->CodeHash)
			{
				CompiledModule->ApplyToModule(*PrecompiledData, ScriptModule);

				Module->bCompileError = false;
				Module->ScriptModule = ScriptModule;
				Module->bLoadedPrecompiledCode = true;

#if AS_CAN_HOTRELOAD
				// Make sure we still note down code dependencies
				for (auto& Section : Module->Code)
					Module->DependencyRelativeFilenames.Add(Section.RelativeFilename);
#endif

				return;
			}
			else
			{
				UE_LOG(Angelscript, Warning, TEXT("Angelscript precompiled data for module '%s' did not match script as loaded from file. Discarding precompiled data."), *Module->ModuleName);
			}
		}
		else
		{
			UE_LOG(Angelscript, Warning, TEXT("Angelscript precompiled data did not include any code for module '%s'."), *Module->ModuleName);
		}
	}

	// Set up proper pre-class data, this tells angelscript how
	// to treat compilation for classes derived from code classes.
	for (auto ClassDesc : Module->Classes)
	{
		if (ClassDesc->CodeSuperClass == nullptr)
			continue;

		asPreClassData Data;
		Data.PropertyOffset = ClassDesc->CodeSuperClass->GetPropertiesSize();
		Data.ShadowType = Engine->GetTypeInfoByName(TCHAR_TO_ANSI(*FAngelscriptType::GetBoundClassName(ClassDesc->CodeSuperClass)));

		ScriptModule->AddPreClassData(TCHAR_TO_ANSI(*ClassDesc->ClassName), Data);
	}

	// Add all code we need
	for (auto& Section : Module->Code)
	{
		Module->DependencyRelativeFilenames.Add(Section.RelativeFilename);
		ScriptModule->AddScriptSection(TCHAR_TO_ANSI(*Section.AbsoluteFilename), TCHAR_TO_ANSI(*Section.Code));
	}
	
	// Compile the angelscript code
	auto Result = ScriptModule->Build();
	if (Result == asSUCCESS)
	{
		Module->bCompileError = false;
		Module->ScriptModule = ScriptModule;
	}
	else
	{
		Module->bCompileError = true;
	}
}

void FAngelscriptManager::ImportIntoModule(class asIScriptModule* IntoModule, class asIScriptModule* FromModuleIntf)
{
	asCModule* FromModule = (asCModule*)FromModuleIntf;

	// Import all types from the other module
	for (int32 TypeIndex = 0, TypeCount = FromModule->GetObjectTypeCount(); TypeIndex < TypeCount; ++TypeIndex)
		IntoModule->ImportType(FromModule->GetObjectTypeByIndex(TypeIndex));

	for (int32 TypeIndex = 0, TypeCount = (int32)FromModule->importedClassTypes.GetLength(); TypeIndex < TypeCount; ++TypeIndex)
		IntoModule->ImportType(FromModule->importedClassTypes[TypeIndex]);

	// Import all enums from the other module
	for (int32 EnumIndex = 0, EnumCount = FromModule->GetEnumCount(); EnumIndex < EnumCount; ++EnumIndex)
		IntoModule->ImportType(FromModule->GetEnumByIndex(EnumIndex));

	for (int32 EnumIndex = 0, EnumCount = (int32)FromModule->importedEnumTypes.GetLength(); EnumIndex < EnumCount; ++EnumIndex)
		IntoModule->ImportType(FromModule->importedEnumTypes[EnumIndex]);

	// Import all global functions from the other module
	for (int32 FunctionIndex = 0, FunctionCount = FromModule->GetFunctionCount(); FunctionIndex < FunctionCount; ++FunctionIndex)
		IntoModule->ImportGlobalFunction(FromModule->GetFunctionByIndex(FunctionIndex));

	for (int32 FunctionIndex = 0, FunctionCount = (int32)FromModule->importedGlobalFunctions.GetSize(); FunctionIndex < FunctionCount; ++FunctionIndex)
		IntoModule->ImportGlobalFunction(FromModule->importedGlobalFunctions.Get(FunctionIndex));

	// Import all global variables from the other module
	int32 GlobalCount = FromModule->GetGlobalVarCount();
	for (int32 VarIndex = 0; VarIndex < GlobalCount; ++VarIndex)
		IntoModule->ImportGlobalVariable(FromModule, VarIndex);

	for (int32 VarIndex = 0, VarCount = (int32)FromModule->importedGlobals.GetSize(); VarIndex < VarCount; ++VarIndex)
		IntoModule->ImportGlobalVariable(FromModule, VarIndex + GlobalCount);
}

void FAngelscriptManager::ResolveAllDeclaredImports()
{
	for (auto& Elem : ActiveModules)
		ResolveDeclaredImports(Elem.Value->ScriptModule);
}

FString FAngelscriptManager::FormatDiagnostics()
{
	FString Str;
	for (auto& FileDiagElem : Diagnostics)
	{
		if (FileDiagElem.Value.Diagnostics.Num() == 0)
			continue;
		Str += TEXT("\n");
		Str += FileDiagElem.Value.Filename;
		Str += TEXT(":\n");
		for (auto& Diag : FileDiagElem.Value.Diagnostics)
		{
			if (Diag.Row || Diag.Column)
				Str += FString::Printf(TEXT("(%d:%d) "), Diag.Row, Diag.Column);
			Str += Diag.Message;
			Str += TEXT("\n");
		}
	}
	return Str;
}

void FAngelscriptManager::ResetDiagnostics()
{
	Diagnostics.Empty();
}

void FAngelscriptManager::EmitDiagnostics(class FSocket* Client)
{
	// Output captured diagnostic messages to debugger
	for(auto& Elem : Diagnostics)
		EmitDiagnostics(Elem.Value, Client);
	bDiagnosticsDirty = false;
}

void FAngelscriptManager::EmitDiagnostics(FDiagnostics& Diag, class FSocket* Client)
{
#if WITH_AS_DEBUGSERVER
	if (DebugServer == nullptr)
		return;

	FAngelscriptDiagnostics Message;
	Message.Filename = Diag.Filename;
	for (auto& Ms : Diag.Diagnostics)
	{
		FAngelscriptDiagnostic New;
		New.Message = Ms.Message;
		New.Line = Ms.Row;
		New.Character = Ms.Column;
		New.bIsError = Ms.bIsError;
		New.bIsInfo = Ms.bIsInfo;
		Message.Diagnostics.Add(New);
	}

	if (Client == nullptr)
		DebugServer->SendMessageToAll(EDebugMessageType::Diagnostics, Message);
	else
		DebugServer->SendMessageToClient(Client, EDebugMessageType::Diagnostics, Message);
#endif
}

void FAngelscriptManager::ResolveDeclaredImports(class asIScriptModule* Module)
{
	if (Module == nullptr)
		return;

	auto ToModuleDesc = GetModule(ANSI_TO_TCHAR(Module->GetName()));

	for (int32 ImportIndex = 0, ImportCount = Module->GetImportedFunctionCount(); ImportIndex < ImportCount; ++ImportIndex)
	{
		const char* Decl = Module->GetImportedFunctionDeclaration(ImportIndex);

		FString FromModuleName = ANSI_TO_TCHAR(Module->GetImportedFunctionSourceModule(ImportIndex));
		auto FromModule = GetModule(FromModuleName);
		if (!FromModule.IsValid() || FromModule->ScriptModule == nullptr)
		{
			// Errors already presented by CheckFunctionImportsForNewModules
			Module->UnbindImportedFunction(ImportIndex);
			continue;
		}

		asIScriptFunction* Function = FromModule->ScriptModule->GetFunctionByDecl(Decl);
		if (Function == nullptr)
		{
			// Errors already presented by CheckFunctionImportsForNewModules
			Module->UnbindImportedFunction(ImportIndex);
			continue;
		}

		Module->BindImportedFunction(ImportIndex, Function);
	}
}

bool FAngelscriptManager::CheckFunctionImportsForNewModules(const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& Modules)
{
	bool bValid = true;

	TMap<FString, TSharedRef<struct FAngelscriptModuleDesc>> SwappingModules;
	for (auto Module : Modules)
		SwappingModules.Add(Module->ModuleName, Module);

	auto FindModule = [&](const FString& Name) -> TSharedPtr<FAngelscriptModuleDesc>
	{
		auto* SwapModule = SwappingModules.Find(Name);
		if (SwapModule != nullptr)
			return *SwapModule;
		return GetModule(Name);
	};

	auto CheckModule = [&](TSharedRef<struct FAngelscriptModuleDesc> Module)
	{	
		auto* ScriptModule = Module->ScriptModule;
		bool bModuleValid = ScriptModule != nullptr;

		if (bModuleValid)
		{
			for (int32 ImportIndex = 0, ImportCount = ScriptModule->GetImportedFunctionCount(); ImportIndex < ImportCount; ++ImportIndex)
			{
				const char* Decl = ScriptModule->GetImportedFunctionDeclaration(ImportIndex);

				FString FromModuleName = ANSI_TO_TCHAR(ScriptModule->GetImportedFunctionSourceModule(ImportIndex));
				auto FromModule = FindModule(FromModuleName);
				if (!FromModule.IsValid() || FromModule->ScriptModule == nullptr)
				{
					ScriptCompileError(Module, 1, FString::Printf(
						TEXT("Error resolving import in module %s of function %s: could not find module %s to import from."),
						ANSI_TO_TCHAR(ScriptModule->GetName()), ANSI_TO_TCHAR(Decl), *FromModuleName));
					bModuleValid = false;
					continue;
				}

				asIScriptFunction* Function = FromModule->ScriptModule->GetFunctionByDecl(Decl);
				if (Function == nullptr)
				{
					ScriptCompileError(Module, 1, FString::Printf(
						TEXT("Error resolving import in module %s of function %s: could not find function with this signature in module %s."),
						ANSI_TO_TCHAR(ScriptModule->GetName()), ANSI_TO_TCHAR(Decl), *FromModuleName));
					bModuleValid = false;
					continue;
				}
			}
		}
	
		if (!bModuleValid)
		{
			bValid = false;

			// Make sure this module is added to the next reload
			for (auto& Section : Module->Code)
				PreviouslyFailedReloadFiles.AddUnique(Section.RelativeFilename);
		}
	};

	// Check new modules
	for (auto Module : Modules)
		CheckModule(Module);

	// Check any old modules we aren't swapping in
	for (auto OldElem : ActiveModules)
	{
		if (SwappingModules.Contains(OldElem.Value->ModuleName))
			continue;
		CheckModule(OldElem.Value);
	}

	return bValid;
}

void* FAngelscriptManager::GetCurrentFunctionUserDataPtr()
{
	auto* Function = (asCScriptFunction*)asGetActiveFunction();
	if (Function == nullptr)
		return nullptr;
	return Function->userData;
}

asITypeInfo* FAngelscriptManager::GetCurrentFunctionObjectType()
{
	auto* Function = (asCScriptFunction*)asGetActiveFunction();
	if (Function == nullptr)
		return nullptr;
	return Function->GetObjectType();
}

bool FAngelscriptManager::IsOutdated(asIScriptFunction* Function)
{
	// Outdated functions will have a null module set,
	// since the module has been discarded.
	return Function->GetModule() == nullptr;
}

void FAngelscriptManager::SetOutdated(asIScriptModule* OldModule)
{
}

TSharedPtr<FAngelscriptClassDesc> FAngelscriptManager::GetClass(const FString& ClassName, TSharedPtr<FAngelscriptModuleDesc>* FoundInModule)
{
	for (auto ModulePair : ActiveModules)
	{
		auto Module = ModulePair.Value;
		for (auto Class : Module->Classes)
		{
			if(Class->ClassName == ClassName)
			{
				if (FoundInModule != nullptr)
					*FoundInModule = Module;
				return Class;
			}
		}
	}

	if (FoundInModule != nullptr)
		*FoundInModule = nullptr;
	return nullptr;
}

TSharedPtr<FAngelscriptEnumDesc> FAngelscriptManager::GetEnum(const FString& EnumName, TSharedPtr<FAngelscriptModuleDesc>* FoundInModule)
{
	for (auto ModulePair : ActiveModules)
	{
		auto Module = ModulePair.Value;
		for (auto EnumDesc : Module->Enums)
		{
			if(EnumDesc->EnumName == EnumName)
			{
				if (FoundInModule != nullptr)
					*FoundInModule = Module;
				return EnumDesc;
			}
		}
	}

	if (FoundInModule != nullptr)
		*FoundInModule = nullptr;
	return nullptr;
}

TSharedPtr<FAngelscriptDelegateDesc> FAngelscriptManager::GetDelegate(const FString& DelegateName, TSharedPtr<FAngelscriptModuleDesc>* FoundInModule)
{
	for (auto ModulePair : ActiveModules)
	{
		auto Module = ModulePair.Value;
		for (auto DelegateDesc : Module->Delegates)
		{
			if(DelegateDesc->DelegateName == DelegateName)
			{
				if (FoundInModule != nullptr)
					*FoundInModule = Module;
				return DelegateDesc;
			}
		}
	}

	if (FoundInModule != nullptr)
		*FoundInModule = nullptr;
	return nullptr;
}

bool FAngelscriptFunctionDesc::SignatureMatches(TSharedPtr<FAngelscriptFunctionDesc> OtherFunction, bool bCheckNames) const
{
	if (ReturnType != OtherFunction->ReturnType)
		return false;
	if (Arguments.Num() != OtherFunction->Arguments.Num())
		return false;

	for (int32 i = 0, ArgCount = Arguments.Num(); i < ArgCount; ++i)
	{
		if (Arguments[i].Type != OtherFunction->Arguments[i].Type)
			return false;
		if (bCheckNames && Arguments[i].ArgumentName != OtherFunction->Arguments[i].ArgumentName)
			return false;
	}

	return true;
}

void FAngelscriptManager::Throw(const ANSICHAR* Exception)
{
	auto* Context = asGetActiveContext();
	if (Context != nullptr)
		Context->SetException(Exception);
}

void FAngelscriptManager::ScriptCompileError(const FString& AbsoluteFilename, const FDiagnostic& Diagnostic)
{
	bDiagnosticsDirty = true;

	auto& FileDiagnostics = Diagnostics.FindOrAdd(AbsoluteFilename);
	FileDiagnostics.Filename = AbsoluteFilename;
	FileDiagnostics.Diagnostics.Add(Diagnostic);

	if (Diagnostic.bIsError)
	{
		UE_LOG(Angelscript, Error, TEXT("%s"), *Diagnostic.Message);
	}
	else
	{
		UE_LOG(Angelscript, Warning, TEXT("%s"), *Diagnostic.Message);
	}
}

void FAngelscriptManager::ScriptCompileError(TSharedPtr<FAngelscriptModuleDesc> Module, int32 LineNumber, const FString& Message, bool bIsError)
{
	FAngelscriptManager::FDiagnostic Diagnostic;
	Diagnostic.Message = Message;
	Diagnostic.Row = LineNumber;
	Diagnostic.Column = 1;
	Diagnostic.bIsError = bIsError;
	Diagnostic.bIsInfo = false;

	if (Module->Code.Num() != 0)
		ScriptCompileError(Module->Code[0].AbsoluteFilename, Diagnostic);
	else
		ScriptCompileError(Module->ModuleName, Diagnostic);
}

UObject* FAngelscriptManager::GetCDOForCurrentModule(asIScriptModule* Module)
{
	return CachedGlobalFunctions[Module].ClassDefaultObject.Get();
}

void LogAngelscriptError(asSMessageInfo* Message, void* DataPtr)
{
	static FString PreviousSection;
	static int32 PreviousType;

	bool bPrintSection = false;
	if (Message->section)
	{
		if (PreviousSection != Message->section || PreviousType != Message->type)
		{
			PreviousSection = Message->section;
			PreviousType = Message->type;

			bPrintSection = true;
		}
	}

	FString ErrorMessage;
	if (Message->col || Message->row)
	{
		ErrorMessage = FString::Printf(TEXT("(%d:%d): %s"),
			Message->row, Message->col,
			ANSI_TO_TCHAR(Message->message)
		);
	}
	else
	{
		ErrorMessage = Message->message;
	}

	FString Section = ANSI_TO_TCHAR(Message->section);

	if (Message->type == asMSGTYPE_INFORMATION)
	{
		if (bPrintSection)
			UE_LOG(Angelscript, Log, TEXT("%s:"), *Section);
		UE_LOG(Angelscript, Log, TEXT(" %s"), *ErrorMessage);
	}
	else if (Message->type == asMSGTYPE_ERROR)
	{
		if (bPrintSection)
			UE_LOG(Angelscript, Error, TEXT("%s:"), *Section);
		UE_LOG(Angelscript, Error, TEXT(" %s"), *ErrorMessage);
	}
	else
	{
		if (bPrintSection)
			UE_LOG(Angelscript, Warning, TEXT("%s:"), *Section);
		UE_LOG(Angelscript, Warning, TEXT(" %s"), *ErrorMessage);
	}

	// Check if this message should be captured as a diagnostic
	auto& Manager = FAngelscriptManager::Get();
	auto* FileDiagnostics = Manager.Diagnostics.Find(Section);
	if (FileDiagnostics != nullptr)
	{
		FileDiagnostics->Diagnostics.Add({ ANSI_TO_TCHAR(Message->message), Message->row, Message->col,
			Message->type == asMSGTYPE_ERROR, Message->type == asMSGTYPE_INFORMATION });
		Manager.bDiagnosticsDirty = true;
	}
}

void GetStackTrace(asIScriptContext* Context, TArray<FString>& OutTrace)
{
	if (Context == nullptr)
	{
		OutTrace.Add(TEXT("No Angelscript Context"));
		return;
	}

	int32 FrameCount = FMath::Min((int32)Context->GetCallstackSize(), 64);
	for (int32 i = 0; i < FrameCount; ++i)
	{
		asIScriptFunction* ScriptFunction = Context->GetFunction(i);

		if (ScriptFunction)
		{
			if (i == 0)
			{
				const ANSICHAR* Section = ScriptFunction->GetScriptSectionName();
				if (Section)
					OutTrace.Add(ANSI_TO_TCHAR(Section));
				else
					OutTrace.Add(TEXT(" <Unknown>"));
			}

			int32 Line, Column;
			Line = Context->GetLineNumber(i, &Column);

			FString ModuleName = ANSI_TO_TCHAR(ScriptFunction->GetModuleName());
			FString Declaration = ANSI_TO_TCHAR(ScriptFunction->GetDeclaration(true, false, false, true));

			OutTrace.Add(FString::Printf(TEXT("  %s::%s | Line %d | Col %d"),
				*ModuleName, *Declaration,
				Line, Column));
		}
		else {
			OutTrace.Add(TEXT("  <Unknown function>"));
		}
	}
}

void LogScriptStack()
{
	TArray<FString> Trace;
	GetStackTrace(asGetActiveContext(), Trace);

	for (FString& Line : Trace)
		UE_LOG(Angelscript, Warning, TEXT("%s"),*Line);
}

FString GetScriptStack()
{
	TArray<FString> Trace;
	GetStackTrace(asGetActiveContext(), Trace);
	return FString::Join(Trace, TEXT("\n"));
}

void LogAngelscriptException(asIScriptContext* Context)
{
	TGuardValue<bool> LineReentry(GAngelscriptLineReentry, true);

	const ANSICHAR* ExceptionString = Context->GetExceptionString();
	if (ExceptionString == nullptr)
		ExceptionString = "None";

	UE_LOG(Angelscript, Error, TEXT("%s"), ANSI_TO_TCHAR(ExceptionString));

	TArray<FString> Trace;
	GetStackTrace(asGetActiveContext(), Trace);

	for (FString& Line : Trace)
		UE_LOG(Angelscript, Error, TEXT("%s"),*Line);

	// Print angelscript exceptions on screen
	if (GEngine != nullptr)
	{
		UKismetSystemLibrary::PrintString(
			FAngelscriptManager::CurrentWorldContext,
			FString::Printf(
				TEXT("Angelscript Exception: %s\n%s"),
				ANSI_TO_TCHAR(ExceptionString),
				Trace.Num() >= 2 ? *Trace[1] : TEXT("")),
			true, false,
			FLinearColor::Red, 30.f);
	}

#if WITH_AS_DEBUGSERVER
	if (IsInGameThread())
	{
		if (auto* DebugServer = FAngelscriptManager::Get().DebugServer)
			DebugServer->ProcessException(Context);
	}
#endif
}

void FAngelscriptManager::TraceError(const ANSICHAR* Error)
{
	UE_LOG(Angelscript, Error, TEXT("%s"), ANSI_TO_TCHAR(Error));

	TArray<FString> Trace;
	GetStackTrace(asGetActiveContext(), Trace);

	for (FString& Line : Trace)
		UE_LOG(Angelscript, Error, TEXT("%s"),*Line);
}

FAngelscriptManager::FAngelscriptDebugStack& GetStack(asIScriptContext* Context)
{
	asCContext* Ctx = (asCContext*)Context;
	if (Ctx->DebugFramePtr == nullptr)
		Ctx->DebugFramePtr = new FAngelscriptManager::FAngelscriptDebugStack;
	return *(FAngelscriptManager::FAngelscriptDebugStack*)Ctx->DebugFramePtr;
}

FDebugValuePrototype* GetDebugPrototype(asIScriptFunction* Function)
{
	asCScriptFunction* Func = (asCScriptFunction*)Function;
	if (Func->DebugPrototypePtr != nullptr)
		return (FDebugValuePrototype*)Func->DebugPrototypePtr;

	FDebugValuePrototype* Proto = new FDebugValuePrototype;

	int32 VarCount = Function->GetVarCount();
	for (int32 i = 0; i < VarCount; ++i)
	{
		const char* VarName;
		int VarTypeId;

		Function->GetVar(i, &VarName, &VarTypeId);

		FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromTypeId(VarTypeId);
		if (!Type.IsValid())
			continue;

		int32 Offset = Func->scriptData->variables[i]->stackOffset;
		if( (Func->scriptData->variables[i]->type.IsObject() && !Func->scriptData->variables[i]->type.IsObjectHandle()) || (Offset <= 0) )
		{
			// Determine if the object is really on the heap
			bool onHeap = false;
			if( Func->scriptData->variables[i]->type.IsObject() &&
				!Func->scriptData->variables[i]->type.IsObjectHandle() )
			{
				onHeap = true;
				if( Func->scriptData->variables[i]->type.GetTypeInfo()->GetFlags() & asOBJ_VALUE )
				{
					for( asUINT n = 0; n < Func->scriptData->objVariablePos.GetLength(); n++ )
					{
						if( Func->scriptData->objVariablePos[n] == Offset )
						{
							onHeap = n < Func->scriptData->objVariablesOnHeap;
							break;
						}
					}
				}
			}

			// If it wasn't an object on the heap, then check if it is a reference parameter
			if( !onHeap && Offset <= 0 )
			{
				// Determine what function argument this position matches
				int stackPos = 0;
				if( Func->objectType )
					stackPos -= AS_PTR_SIZE;

				if( Func->DoesReturnOnStack() )
					stackPos -= AS_PTR_SIZE;

				for( asUINT n = 0; n < Func->parameterTypes.GetLength(); n++ )
				{
					if( stackPos == Offset )
					{
						// The right argument was found. Is this a reference parameter?
						if( Func->inOutFlags[n] != asTM_NONE )
							onHeap = true;
						break;
					}

					stackPos -= Func->parameterTypes[n].GetSizeOnStackDWords();
				}
			}

			// Heap variables are references on the stack
			if (onHeap)
				Type.bIsReference = true;
		}

		FASDebugValue* DebugValue = Type.CreateDebugValue(*Proto, -Offset * 4);
		if (DebugValue != nullptr)
			DebugValue->Name = FName(ANSI_TO_TCHAR(VarName));
	}

	Func->DebugPrototypePtr = Proto;
	return Proto;
}

FAngelscriptManager::FAngelscriptDebugFrame::~FAngelscriptDebugFrame()
{
#if WITH_AS_DEBUGVALUES
	if (Variables != nullptr)
		Prototype->Free(Variables);
#endif
}

void AngelscriptLineCallback(asIScriptContext* Context, void* DataPtr)
{
	// Only do this for things running on the game thread
	if (!IsInGameThread())
		return;

	// Guard for reentry on this function. Script called
	// inside of a line callback is not considered for line callbacks.
	if (GAngelscriptLineReentry)
		return;
	GAngelscriptLineReentry = true;

#if WITH_AS_DEBUGVALUES
	auto& Stack = GetStack(Context);
	GAngelscriptStack = &Stack;

	int32 StackSize = Context->GetCallstackSize();
	if (StackSize != Stack.Frames.Num()
		|| (StackSize != 0 && Stack.Frames[0].ScriptFunction != Context->GetFunction(0)))
	{
		Stack.Frames.SetNum(StackSize, false);

		for (int32 i = 0; i < StackSize; ++i)
		{
			auto& Frame = Stack.Frames[i];
			auto* ScriptFunction = Context->GetFunction(i);
			if (ScriptFunction == Frame.ScriptFunction)
				continue;

			Frame.ScriptFunction = Context->GetFunction(i);
			Frame.LineNumber = Context->GetLineNumber(i, nullptr, &Frame.File);

			if (Frame.Prototype && Frame.Variables)
			{
				Frame.Prototype->Free(Frame.Variables);
				Frame.Variables = nullptr;
			}

			if (Frame.ScriptFunction != nullptr)
			{
				Frame.Function = Frame.ScriptFunction->GetName();
				auto* ScriptClass = Frame.ScriptFunction->GetObjectType();
				Frame.Class = ScriptClass ? ScriptClass->GetName() : nullptr;

				Frame.Prototype = GetDebugPrototype(Frame.ScriptFunction);
				if (Frame.Prototype != nullptr)
				{
					Frame.Variables = (FDebugValues*)Frame.Prototype->Instantiate(
						((asCContext*)Context)->GetStackFrame(i)
					);
				}
			}
			else
			{
				Frame.Function = nullptr;
				Frame.Class = nullptr;
				Frame.Prototype = nullptr;
			}

			Frame.This = (UObject*)Context->GetThisPointer(i);
		}
	}
	else if(StackSize != 0)
	{
		auto& Frame = Stack.Frames[0];
		Frame.LineNumber = Context->GetLineNumber(0);
	}
#endif

#if WITH_AS_DEBUGSERVER
	if (auto* DebugServer = FAngelscriptManager::Get().DebugServer)
		DebugServer->ProcessScriptLine(Context);
#endif

	GAngelscriptLineReentry = false;
}

TArray<FString> FAngelscriptManager::GetAngelscriptCallstack()
{
	TArray<FString> Trace;
	GetStackTrace(asGetActiveContext(), Trace);
	return Trace;
}

FString FAngelscriptManager::FormatAngelscriptCallstack()
{
	return GetScriptStack();
}

FString FAngelscriptManager::GetAngelscriptExecutionPosition()
{
	auto* Context = asGetActiveContext();
	if (Context == nullptr)
		return TEXT("");

	if (Context->GetCallstackSize() == 0)
		return TEXT("");

	const char* Filename;
	int32 LineNumber = Context->GetLineNumber(0, nullptr, &Filename);

	return FString::Printf(TEXT("%s::%d"), ANSI_TO_TCHAR(Filename), LineNumber);
}

UObject* FAngelscriptManager::GetAngelscriptExecutionThisObject()
{
	auto* Context = asGetActiveContext();
	if (Context == nullptr)
		return nullptr;

	void* ThisPtr = Context->GetThisPointer();
	if (ThisPtr != nullptr)
	{
		asITypeInfo* ThisType = Context->GetEngine()->GetTypeInfoById(Context->GetThisTypeId());
		if (ThisType != nullptr && (ThisType->GetFlags() & asOBJ_REF) != 0)
		{
			return(UObject*)ThisPtr;
		}
	}
	return nullptr;
}

bool FAngelscriptManager::TryBreakpointAngelscriptDebugging(const TCHAR* Message)
{
#if WITH_AS_DEBUGSERVER
	auto& Manager = FAngelscriptManager::Get();
	if (Manager.DebugServer == nullptr)
		return false;
	if (!Manager.DebugServer->bIsDebugging)
		return false;
	if (Manager.DebugServer->bIsPaused)
		return false;

	FStoppedMessage StopMessage;
	if (Message != nullptr)
	{
		StopMessage.Reason = TEXT("exception");
		StopMessage.Text = Message;
	}
	else
	{
		StopMessage.Reason = TEXT("breakpoint");
	}

	Manager.DebugServer->PauseExecution(&StopMessage);
	return true;
#else
	return false;
#endif
}

DECLARE_MEMORY_STAT(TEXT("Angelscript Memory"), STAT_AngelscriptMemory, STATGROUP_Memory);

void* AngelscriptMalloc(size_t Size, size_t Alignment)
{
	INC_MEMORY_STAT_BY(STAT_AngelscriptMemory, Size);
	return FMemory::Malloc(Size, Alignment);
}

void AngelscriptFree(void* Address)
{
	DEC_MEMORY_STAT_BY(STAT_AngelscriptMemory, FMemory::GetAllocSize(Address));
	FMemory::Free(Address);
}

#if AS_PRINT_STATS
FAngelscriptScopeTimer::FAngelscriptScopeTimer(const TCHAR* InName)
	: StartTime(FPlatformTime::Seconds())
	, Name(InName)
{
}

FAngelscriptScopeTimer::~FAngelscriptScopeTimer()
{
	double EndTime = FPlatformTime::Seconds();
	UE_LOG(Angelscript, Log, TEXT("%s took %.3f ms"), *Name, (EndTime - StartTime) * 1000);
}
#endif