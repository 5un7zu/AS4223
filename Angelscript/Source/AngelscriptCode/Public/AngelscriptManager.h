#pragma once

#include "CoreMinimal.h"
#include "Tickable.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/CoreNetTypes.h"

#include "AngelscriptType.h"

#define AS_CAN_HOTRELOAD (PLATFORM_WINDOWS)
#define AS_MAX_POOLED_CONTEXTS 10
#define AS_PRINT_STATS (!UE_BUILD_SHIPPING)
#define WITH_AS_DEBUGSERVER (!UE_BUILD_TEST && !UE_BUILD_SHIPPING && PLATFORM_WINDOWS)
#define AS_USE_BIND_DB (!WITH_EDITOR)

#ifndef WITH_ANGELSCRIPT_HAZE
#define WITH_ANGELSCRIPT_HAZE 0
#endif

ANGELSCRIPTCODE_API DECLARE_LOG_CATEGORY_EXTERN(Angelscript, Log, All);

class asIScriptEngine;
class asIScriptContext;
class asIScriptModule;
class asIScriptFunction;
class asIScriptObject;
class asITypeInfo;

enum class ECompileType : uint8
{
	Initial,
	SoftReloadOnly,
	FullReload,
};

enum class ECompileResult : uint8
{
	Error,
	PartiallyHandled,
	FullyHandled,
};

DECLARE_MULTICAST_DELEGATE(FAngelScriptCompileDone);

struct ANGELSCRIPTCODE_API FAngelscriptManager : FTickableGameObject
{
	static FAngelscriptManager& Get();
	static FString GetScriptRootDirectory();
	static UPackage* GetPackage();
	static UObject* CurrentWorldContext;
	static bool bSimulateCooked;
	static bool bTestErrors;
	static bool bIsHotReloading;

	void Initialize();

	/* Initially bind all engine types to angelscript. */
	void BindScriptTypes();

	/* Initially compile all script files in global folders. */
	void InitialCompile();

	/* Add the listed set of modules into the angelscript engine. 
	 * Modules should already be pre-processed.
	 * Modules array should already be sorted in dependency order. */
	ECompileResult CompileModules(ECompileType CompileType, const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& Modules);
	void CompileModule(ECompileType CompileType, TSharedRef<struct FAngelscriptModuleDesc> Module, const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& ImportedModules);

	/* Perform a hot reload of the specified type if necessary. */
	void CheckForHotReload(ECompileType CompileType);

	/* Manager ticks to detect hot reloads*/
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return true; }
	virtual bool IsTickableWhenPaused() const override { return true; }

	/* Functions can have user data specified at bind-time that can be looked up here. */
	template<typename T>
	static T* GetCurrentFunctionUserData()
	{
		return (T*)GetCurrentFunctionUserDataPtr();
	}

	static void* GetCurrentFunctionUserDataPtr();
	static asITypeInfo* GetCurrentFunctionObjectType();

	/* Outdated flag marking for modules and functions. */
	bool IsOutdated(asIScriptFunction* Function);

	/* Converting from angelscript-visible pointers to uobject pointers. */
	static FORCEINLINE UObject* AngelscriptToUObject(asIScriptObject* Object)
	{
		return (UObject*)Object;
	}

	static FORCEINLINE asIScriptObject* UObjectToAngelscript(UObject* Object)
	{
		return (asIScriptObject*)Object;
	}

	/* Throw an exception to the angelscript VM. */
	static void Throw(const ANSICHAR* Exception);

	/* Show an error with a script stack trace, but continue the script flow without throwing an exception. */
	static void TraceError(const ANSICHAR* Error);

	/* Get string represtantions of all levels of the current angelscript callstack. */
	static TArray<FString> GetAngelscriptCallstack();

	/* Get a string representation of the current angelscript callstack. */
	static FString FormatAngelscriptCallstack();

	/* Get a string representation of the current location of angelscript execution (ie the top most stack frame's position). */
	static FString GetAngelscriptExecutionPosition();

	/* Get the UObject that the current angelscript callstack is operating on. */
	static UObject* GetAngelscriptExecutionThisObject();

	/* If the angelscript debugger is attached, do an angelscript breakpoint. Returns whether we broke in AS debugging. */
	static bool TryBreakpointAngelscriptDebugging(const TCHAR* Message = nullptr);

	/* The root angelscript UPackage everything should belong to. */
	UPackage* AngelscriptPackage = nullptr;

	/* Root path that all scripts are loaded from. */
	FString RootPath;

	/* Internal script data. */
	asIScriptEngine* Engine = nullptr;

	TSharedPtr<struct FAngelscriptModuleDesc> GetModule(const FString& ModuleName)
	{
		auto* ModRef = ActiveModules.Find(ModuleName);
		if (ModRef == nullptr)
			return nullptr;
		else
			return *ModRef;
	}

	TSharedPtr<struct FAngelscriptModuleDesc> GetModule(asIScriptModule* Module);

	TSharedPtr<struct FAngelscriptClassDesc> GetClass(const FString& ClassName, TSharedPtr<struct FAngelscriptModuleDesc>* FoundInModule = nullptr);
	TSharedPtr<struct FAngelscriptEnumDesc> GetEnum(const FString& EnumName, TSharedPtr<struct FAngelscriptModuleDesc>* FoundInModule = nullptr);
	TSharedPtr<struct FAngelscriptDelegateDesc> GetDelegate(const FString& DelegateName, TSharedPtr<struct FAngelscriptModuleDesc>* FoundInModule = nullptr);

	// Find the global function in the current module.
	//  Only works while executing a script function in an active context.
	struct FGlobalFunction
	{
		TWeakObjectPtr<UObject> Object;
		TWeakObjectPtr<UFunction> Function;
	};

	FGlobalFunction* FindGlobalFunction(FName FunctionName, bool bInInnerFrame = false);

	// Captured diagnostic messages during compilation
	struct FDiagnostic
	{
		FString Message;
		int32 Row;
		int32 Column;
		bool bIsError;
		bool bIsInfo;
	};

	void ScriptCompileError(const FString& AbsoluteFilename, const FDiagnostic& Diagnostic);
	void ScriptCompileError(TSharedPtr<FAngelscriptModuleDesc> Module, int32 LineNumber, const FString& Message, bool bIsError = true);

	UObject* GetCDOForCurrentModule(asIScriptModule* Module);

private:
	void SetOutdated(asIScriptModule* OldModule);

	/* Internal state of active modules. */
	TMap<FString, TSharedRef<struct FAngelscriptModuleDesc>> ActiveModules;
	TMap<FString, TArray<TSharedRef<struct FAngelscriptModuleDesc>>> DependentsByRelativeFilename;

	/* Global context pool of contexts that don't belong to a thread right now. */
	friend struct FAngelscriptContext;
	friend struct FAngelscriptContextPool;
	TArray<asIScriptContext*> GlobalContextPool;
	FCriticalSection GlobalContextPoolLock;

	/* Hot reload watch state, maps script files to required data for detecting reloads. */
	struct FHotReloadState
	{
		FDateTime LastFullReload;
		FDateTime LastSoftReload;
	};

	TMap<FString, FHotReloadState> FileHotReloadState;
	void UpdateHotReloadState(const FString& AbsolutePath, const FString& RelativePath, ECompileType CompileType);

	volatile bool bWaitingForHotReloadResults = false;
	volatile ECompileType PendingHotReloadType;
	TArray<FString> FilesQueuedForSoftReload;
	TArray<FString> FilesQueuedForFullReload;

	/* Files that we tried to reload before, but failed to compile, that we should retry later. */
	TArray<FString> PreviouslyFailedReloadFiles;

	/* Map of global static functions by module. */
	struct FGlobalFunctionMap
	{
		TSharedPtr<struct FAngelscriptModuleDesc> ModuleDesc;
		TWeakObjectPtr<UObject> ClassDefaultObject;
		TMap<FName, FGlobalFunction> Functions;
	};

	TMap<asIScriptModule*, FGlobalFunctionMap> CachedGlobalFunctions;

	double NextHotReloadCheck = -1.0;

	bool PerformHotReload(ECompileType CompileType, const TArray<FString>& FileList);
	void ComputeHotReload(ECompileType CompileType);

	void ImportIntoModule(class asIScriptModule* IntoModule, class asIScriptModule* FromModule);

	bool CheckFunctionImportsForNewModules(const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& Modules);

	void ResolveAllDeclaredImports();
	void ResolveDeclaredImports(class asIScriptModule* Module);

	void SwapInModules(const TArray<TSharedRef<struct FAngelscriptModuleDesc>>& Modules, TArray<TSharedRef<struct FAngelscriptModuleDesc>>& DiscardedModules);
	void UpdateGlobalFunctionCache(TSharedRef<struct FAngelscriptModuleDesc> Module);

	// Counter for temporary generated module names
	int32 TempNameIndex = 0;

	friend class UAngelscriptTestCommandlet;

public:
	bool bDidInitialCompileSucceed = true;
	bool bIsInitialCompileFinished = false;

	struct FAngelscriptDebugFrame
	{
		const char* File = nullptr;
		const char* Function = nullptr;
		const char* Class = nullptr;
		int32 LineNumber = -1;
		UObject* This = nullptr;
		struct FDebugValues* Variables = nullptr;
		struct FDebugValuePrototype* Prototype = nullptr;
		asIScriptFunction* ScriptFunction = nullptr;

		~FAngelscriptDebugFrame();
	};

	struct FAngelscriptDebugStack
	{
		TArray<FAngelscriptDebugFrame> Frames;
	};

	struct FDiagnostics
	{
		FString Filename;
		TArray<FDiagnostic> Diagnostics;
	};

#if WITH_AS_DEBUGSERVER
	class FAngelscriptDebugServer* DebugServer = nullptr;
#endif

	TMap<FString, FDiagnostics> Diagnostics;
	bool bDiagnosticsDirty = false;

	FString FormatDiagnostics();
	void ResetDiagnostics();
	void EmitDiagnostics(class FSocket* Client = nullptr);
	void EmitDiagnostics(FDiagnostics& Diag, class FSocket* Client = nullptr);

	void FindAllScriptFilenames(TArray<FString>& OutFilenames);

	FAngelScriptCompileDone OnCompileDone;

	bool bTriggerRecompileAll = false;

	struct FAngelscriptPrecompiledData* PrecompiledData = nullptr;
	bool bGeneratePrecompiledData = false;
	bool bUsePrecompiledData = false;
	bool bUsedPrecompiledDataForPreprocessor = false;
	bool bScriptDevelopmentMode = false;

	// Argument type specializations that were bound by Bind_BlueprintEvent.cpp,
	// the preprocessor uses this list to look up what push argument function to call
	TSet<FString> BoundBlueprintEventArgumentSpecializations;

	void StartHotReloadThread();
	bool bHotReloadThreadStarted = false;
};

struct FAngelscriptContextPool
{
	TArray<asIScriptContext*> FreeContexts;

	~FAngelscriptContextPool();
};

extern thread_local FAngelscriptContextPool GAngelscriptContextPool;
extern FAngelscriptManager::FAngelscriptDebugStack* GAngelscriptStack;

/* Automatically retrieves and manages an angelscript context for the scope of this struct. */
struct FAngelscriptContext
{
	FAngelscriptContext(UObject* WorldContext = nullptr);
	~FAngelscriptContext();

	FAngelscriptContext(FAngelscriptContext&& Other);

	FAngelscriptContext(FAngelscriptContext& Other) = delete;
	void operator=(FAngelscriptContext& Other) = delete;

	bool operator==(asIScriptContext* Ptr) const { return Context == Ptr; }
	bool operator!=(asIScriptContext* Ptr) const { return Context != Ptr; }

	FORCEINLINE asIScriptContext* operator->() const
	{
		return Context;
	}

	operator asIScriptContext*() const
	{
		return Context;
	}

private:
	UObject* PreviousWorldContext;
	asIScriptContext* Context;
	bool bWasNested;
	bool bChangedWorldContext;
};

/**
 * Description of a script property that has been added as an unreal property.
 */
struct FAngelscriptPropertyDesc
{
	/* Name of the property. */
	FString PropertyName;

	/* Literal type in script of the property. */
	FString LiteralType;

	/* Resolved type of the property. */
	FAngelscriptTypeUsage PropertyType;

	/* Metadata for the property. */
	TMap<FName, FString> Meta;

	/* Whether the property can be read in blueprint. */
	bool bBlueprintReadable = false;

	/* Whether the property can be written in blueprint. */
	bool bBlueprintWritable = false;

	/* Whether the property is visible on the class. */
	bool bVisible = false;

	/* Whether the property can be edited on defaults. */
	bool bEditableOnDefaults = false;

	/* Whether the property can be edited on instances. */
	bool bEditableOnInstance = false;

	/* Whether the property is considered a component reference. */
	bool bInstancedReference = false;

	/* Whether the property should be marked as advanced display. */
	bool bAdvancedDisplay = false;

	/* Whether the property is transient. */
	bool bTransient = false;

	/* Whether a UProperty exists in the class for this property. */
	bool bHasUProperty = false;

	/* Whether the property should be replicated. */
	bool bReplicated = false;

	/* Specified replication condition. */
	TEnumAsByte<ELifetimeCondition> ReplicationCondition = COND_None;

	/* Whether we should call a function when this is replicated. */
	bool bRepNotify = false;

	/* Whether this is a config property read from ini files. */
	bool bConfig = false;

	/* Angelscript internal data for the property. */
	int32 ScriptPropertyIndex = -1;
	SIZE_T ScriptPropertyOffset = 0;

	/* Line number in the file of the property. */
	int32 LineNumber = 1;

	bool IsDefinitionEquivalent(const FAngelscriptPropertyDesc& Other) const
	{
		return Other.bBlueprintReadable == bBlueprintReadable
			&& Other.bBlueprintWritable == bBlueprintWritable
			&& Other.bEditableOnDefaults == bEditableOnDefaults
			&& Other.bEditableOnInstance == bEditableOnInstance
			&& Other.bAdvancedDisplay == bAdvancedDisplay
			&& Other.bVisible == bVisible
			&& Other.bInstancedReference == bInstancedReference
			&& Other.bTransient == bTransient
			&& Other.bConfig == bConfig
			&& Other.bReplicated == bReplicated
			&& Other.ReplicationCondition == ReplicationCondition
			&& Other.bRepNotify == bRepNotify
			;
	}
};

/**
 * Description of an argument to an angelscript function.
 */
struct FAngelscriptArgumentDesc
{
	/* Name of the argument. */
	FString ArgumentName;

	/* Stringified default value of the argument. */
	FString DefaultValue;

	/* Angelscript type of the argument. */
	FAngelscriptTypeUsage Type;

	/* Whether to reduce this argument to a value type in blueprint. */
	bool bForceByValueInBlueprint = false;

	/* Whether to force OutParm on this argument in blueprint. */
	bool bForceOutParmInBlueprint = false;

	/* Whether to force ReferenceParm on this argument in blueprint. */
	bool bForceRefParmInBlueprint = false;
};

/**
 * Description of a script function that should be bound as an unreal function.
 */
struct FAngelscriptFunctionDesc
{
	/* Name of the function in unreal. */
	FString FunctionName;

	/* Original name of the function as it was declared if FunctionName has been changed, empty otherwise. */
	FString OriginalFunctionName;

	/* Name of the angelscript function to bind. */
	FString ScriptFunctionName;

	/* Metadata for the function. */
	TMap<FName, FString> Meta;

	/* Return type of the function. */
	FAngelscriptTypeUsage ReturnType;

	/* Types of the arguments to the function. */
	TArray<FAngelscriptArgumentDesc> Arguments;

	/* Whether the function should be marked as blueprint callable. */
	bool bBlueprintCallable = false;

	/* Whether this function is an override for a Blueprint{Implementable,Native}Event. */
	bool bBlueprintOverride = false;

	/* Whether this function can be overridden by blueprint as an event. */
	bool bBlueprintEvent = false;

	/* Whether this function should be marked as pure in blueprint. */
	bool bBlueprintPure = false;

	/* Whether this function is a NetFunction. */
	bool bNetFunction = false;

	/* Whether this function is a NetMulticast. */
	bool bNetMulticast = false;

	/* Whether this function is a Client net function. */
	bool bNetClient = false;

	/* Whether this function is a Server net function. */
	bool bNetServer = false;

	/* Whether to send as unreliable if a netfunction. */
	bool bUnreliable = false;

	/* Whether to tag the function as blueprint authority only. */
	bool bBlueprintAuthorityOnly = false;

	/* Whether the blueprint event can be overridden or not. */
	bool bCanOverrideEvent = true;

	/* Whether this function is marked as a Development Function (shows up in dev-menu) */
	bool bDevFunction = false;

	/* Whether this function is a static global function. */
	bool bIsStatic = false;

	/* Whether this is a const method in angelscript. */
	bool bIsConstMethod = false;

	/* Internal angelscript function this is referencing. */
	class asIScriptFunction* ScriptFunction = nullptr;

	/* Generated UFunction for this script function. */
	UFunction* Function = nullptr;

	/* Line number in the file of the function. */
	int32 LineNumber = 1;

	bool SignatureMatches(TSharedPtr<FAngelscriptFunctionDesc> OtherFunction, bool bCheckNames = false) const;

	bool IsDefinitionEquivalent(const FAngelscriptFunctionDesc& Other) const
	{
		return Other.bBlueprintCallable == bBlueprintCallable
			&& Other.bBlueprintOverride == bBlueprintOverride
			&& Other.bBlueprintEvent == bBlueprintEvent
			&& Other.bBlueprintPure == bBlueprintPure
			&& Other.bNetFunction == bNetFunction
			&& Other.bUnreliable == bUnreliable
			&& Other.bDevFunction == bDevFunction
			&& Other.bNetMulticast == bNetMulticast
			&& Other.bNetClient == bNetClient
			&& Other.bNetServer == bNetServer
			&& Other.bBlueprintAuthorityOnly == bBlueprintAuthorityOnly
			&& Other.bCanOverrideEvent == bCanOverrideEvent
			&& Other.bIsStatic == bIsStatic
			&& Other.bDevFunction == bDevFunction
			&& Other.bIsConstMethod == bIsConstMethod
			;
	}
};

/**
 * Description of a script class during preprocessing.
 */
struct FAngelscriptClassDesc
{
	/* Name of the class that was compiled. */
	FString ClassName;

	/* Angelscript name of the class that should be the super for this angelscript class. */
	FString SuperClass;

	/* Actual UClass of the native class that backs this script type. */
	UClass* CodeSuperClass = nullptr;

	/* Whether the direct superclass of this is a code class. If false, it is an angelscript class. */
	bool bSuperIsCodeClass = false;

	/* Whether this is a generated statics class that does not actually exist in script. */
	bool bIsStaticsClass = false;

	/* Whether this class is abstract. */
	bool bAbstract = false;

	/* Name of the config file to use. */
	FString ConfigName;

	/* Internal angelscript class this is referencing. */
	asITypeInfo* ScriptType = nullptr;

	/* Generated UClass that this class should be instanced as. */
	UClass* Class = nullptr;

	/* Whether this class represents a struct or not. */
	bool bIsStruct = false;

	/* Generated UStruct that this class should be instanced as. */
	UStruct* Struct = nullptr;

	/* Properties we're adding into unreal for this class. */
	TArray<TSharedRef<FAngelscriptPropertyDesc>> Properties;

	/* Functions we're adding into unreal for this class. */
	TArray<TSharedRef<FAngelscriptFunctionDesc>> Methods;

	/* The name of the global variable that should be set in script to this UClass. */
	FString StaticClassGlobalVariableName;

	/* The code used to set default properties for this class. */
	FString DefaultsCode;

	/* Line number in the file of the class. */
	int32 LineNumber = 1;

	/* Whether the class can be placed in levels. */
	bool bPlaceable = true;

	/* Metadata for the class. */
	TMap<FName, FString> Meta;

	/* Composable class */
	TSharedPtr<FAngelscriptClassDesc> ComposeOntoClass;

	// Find the property descriptor by name
	TSharedPtr<FAngelscriptPropertyDesc> GetProperty(const FString& PropName)
	{
		for (auto PropDesc : Properties)
		{
			if (PropName == PropDesc->PropertyName)
			{
				return PropDesc;
			}
		}
		return nullptr;
	}

	// Find the function descriptor by name
	TSharedPtr<FAngelscriptFunctionDesc> GetMethod(const FString& FuncName)
	{
		for (auto FuncDesc : Methods)
		{
			if (FuncName == FuncDesc->FunctionName)
			{
				return FuncDesc;
			}
		}
		return nullptr;
	}

	TSharedPtr<FAngelscriptFunctionDesc> GetMethodByScriptName(const FString& FuncName)
	{
		for (auto FuncDesc : Methods)
		{
			if (FuncName == FuncDesc->ScriptFunctionName)
			{
				return FuncDesc;
			}
		}
		return nullptr;
	}
};

/**
 * Description of a script enum during preprocessing.
 */
struct FAngelscriptEnumDesc
{
	/* Name of the enum that was compiled. */
	FString EnumName;

	/* Enum values to add to the enum. */
	TMap<FString, int32> Values;

	/* Actual generated UEnum for this. */
	UEnum* Enum = nullptr;

	/* Internal angelscript type this is referencing. */
	asITypeInfo* ScriptType = nullptr;

	/* Line number in the file of the enum. */
	int32 LineNumber = 1;
};

/**
 * Description of a delegate signature declared in angelscript.
 */
struct FAngelscriptDelegateDesc
{
	/* Name of the delegate that was compiled. */
	FString DelegateName;

	/* Whether this is a multicast delegate. */
	bool bIsMulticast = false;

	/* Description of the signature function in angelscript. */
	TSharedPtr<FAngelscriptFunctionDesc> Signature;

	/* Actual generated signature UFunction for this. */
	UDelegateFunction* Function = nullptr;

	/* Internal angelscript type this is referencing. */
	asITypeInfo* ScriptType = nullptr;

	/* Line number in the file of the delegate. */
	int32 LineNumber = 1;
};


/**
 * Description of a script module during preprocessing.
 */
struct FAngelscriptModuleDesc
{
	/* Name of the module in angelscript. Usually Dir.SubDir.ModuleName */
	FString ModuleName;

	/* Code sections to add to the module during compilation. Map is filename->processed code. */
	struct FCodeSection
	{
		FString RelativeFilename;
		FString AbsoluteFilename;
		FString Code;
		int64 CodeHash;
	};

	TArray<FCodeSection> Code;

	// Hash of the preprocessed code that was added to this module
	int64 CodeHash = 0;

	/* List of classes that will be compiled in this module. */
	TArray<TSharedRef<FAngelscriptClassDesc>> Classes;

	/* List of enums that will be compiled in this module. */
	TArray<TSharedRef<FAngelscriptEnumDesc>> Enums;

	/* List of delegates that will be compiled in this module. */
	TArray<TSharedRef<FAngelscriptDelegateDesc>> Delegates;

	/* Names of modules that should be imported into this module. */
	TArray<FString> ImportedModules;

	/* Relative filenames that this module is dependent on. */
	TArray<FString> DependencyRelativeFilenames;

	/* Internal angelscript data that get set during compillation. */
	asIScriptModule* ScriptModule = nullptr;
	bool bCompileError = false;
	bool bLoadedPrecompiledCode = false;

	// Find the class descriptor by name in this module
	TSharedPtr<FAngelscriptClassDesc> GetClass(const FString& ClassName)
	{
		for (auto ClassDesc : Classes)
		{
			if (ClassName == ClassDesc->ClassName)
			{
				return ClassDesc;
			}
		}
		return nullptr;
	}

	TSharedPtr<FAngelscriptClassDesc> GetClass(asITypeInfo* Type)
	{
		for (auto ClassDesc : Classes)
		{
			if (ClassDesc->ScriptType == Type)
			{
				return ClassDesc;
			}
		}
		return nullptr;
	}

	// Find the enum descriptor by name in this module
	TSharedPtr<FAngelscriptEnumDesc> GetEnum(const FString& EnumName)
	{
		for (auto EnumDesc : Enums)
		{
			if (EnumName == EnumDesc->EnumName)
			{
				return EnumDesc;
			}
		}
		return nullptr;
	}
};

/* Helper scope struct to print out performance information. */
struct FAngelscriptScopeTimer
{
#if AS_PRINT_STATS
	double StartTime;
	FString Name;
public:
	FAngelscriptScopeTimer(const TCHAR* Name);
	~FAngelscriptScopeTimer();
#else
	FORCEINLINE FAngelscriptScopeTimer(const TCHAR* Name) {}
#endif
};