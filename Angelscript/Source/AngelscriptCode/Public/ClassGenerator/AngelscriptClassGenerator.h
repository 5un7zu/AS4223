#pragma once

#include "CoreMinimal.h"

#include "AngelscriptManager.h"

typedef const TArray<TPair<FName, int64>>& EnumNameList;
DECLARE_MULTICAST_DELEGATE_OneParam(FOnAngelscriptPostReload, bool);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAngelscriptClassReload, UClass*, UClass*);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAngelscriptEnumChanged, UEnum*, EnumNameList);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAngelscriptStructReload, UScriptStruct*, UScriptStruct*);

struct FAngelscriptClassGenerator
{
	enum EReloadRequirement
	{
		SoftReload,
		FullReloadSuggested,
		FullReloadRequired,
		Error,
	};

	static ANGELSCRIPTCODE_API FOnAngelscriptClassReload OnClassReload;
	static ANGELSCRIPTCODE_API FOnAngelscriptEnumChanged OnEnumChanged;
	static ANGELSCRIPTCODE_API FOnAngelscriptStructReload OnStructReload;
	static ANGELSCRIPTCODE_API FOnAngelscriptPostReload OnPostReload;

	void AddModule(TSharedRef<FAngelscriptModuleDesc> Module);

	EReloadRequirement Setup();

	void PerformFullReload();
	void PerformSoftReload();

	bool WantsFullReload(TSharedRef<FAngelscriptModuleDesc> Module);
	bool NeedsFullReload(TSharedRef<FAngelscriptModuleDesc> Module);

private:
	struct FClassData
	{
		TSharedPtr<FAngelscriptClassDesc> NewClass;
		TSharedPtr<FAngelscriptClassDesc> OldClass;
		bool bAnalyzed = false;
		bool bReloaded = false;
		bool bPropagated = false;
		UASClass* ReplacedClass = nullptr;
		UStruct* ReplacedStruct = nullptr;
		EReloadRequirement ReloadReq = EReloadRequirement::SoftReload;
	};

	struct FEnumData
	{
		TSharedPtr<FAngelscriptEnumDesc> NewEnum;
		TSharedPtr<FAngelscriptEnumDesc> OldEnum;
		bool bNeedReload = false;
	};

	struct FDelegateData
	{
		TSharedPtr<FAngelscriptDelegateDesc> NewDelegate;
		TSharedPtr<FAngelscriptDelegateDesc> OldDelegate;
		bool bAnalyzed = false;
		bool bPropagated = false;
		EReloadRequirement ReloadReq = EReloadRequirement::SoftReload;
	};

	struct FModuleData
	{
		TSharedPtr<FAngelscriptModuleDesc> NewModule;
		TSharedPtr<FAngelscriptModuleDesc> OldModule;
		TArray<FEnumData> Enums;
		TArray<FClassData> Classes;
		TArray<FDelegateData> Delegates;
		EReloadRequirement ReloadReq = EReloadRequirement::SoftReload;

		TArray<TSharedPtr<FAngelscriptClassDesc>> RemovedClasses;
	};

	bool bIsDoingFullReload = false;
	bool bReinstancingAny = false;
	int32 NextUniqueNumber = 0;

	bool ShouldFullReload(FClassData& Class);
	bool ShouldFullReload(FEnumData& Enum);
	bool ShouldFullReload(FDelegateData& Enum);

	void PerformReload(bool bFullReload);
	EReloadRequirement PropagateReloadRequirements(const FAngelscriptTypeUsage& Type);
	void PropagateReloadRequirements(FModuleData& Module, FClassData& Class);
	void PropagateReloadRequirements(FModuleData& Module, FDelegateData& Delegate);

	TArray<FModuleData> Modules;
	TMap<class asITypeInfo*, FString> ReloadingScriptTypes;
	TMap<class asITypeInfo*, class asITypeInfo*> UpdatedScriptTypeMap;
	TArray<UClass*> AddedClasses;

	bool GetDataFor(int TypeId, FModuleData*& OutModule, FClassData*& OutClass, FDelegateData*& OutDelegate);
	bool GetDataFor(class asITypeInfo* Type, FModuleData*& OutModule, FClassData*& OutClass, FDelegateData*& OutDelegate);

	void EnsureClassObjectsFullyConstructed(FModuleData& Module, FClassData& Class);

	void EnsureReloaded(FModuleData& Module, FClassData& Class);
	void EnsureReloaded(UASClass* Class);
	void EnsureReloaded(int TypeId);

	void Analyze(FModuleData& Module);
	void Analyze(FModuleData& Module, FClassData& Class);
	void Analyze(FModuleData& Module, FDelegateData& Class);

	void InitEnums(FModuleData& Module);
	void AnalyzeEnums(FModuleData& Module);

	void CreateFullReloadClass(FModuleData& Module, FClassData& Class);
	void CreateFullReloadStruct(FModuleData& Module, FClassData& Class);
	void CreateFullReloadDelegate(FModuleData& Module, FDelegateData& Delegate);
	void DoFullReload(FModuleData& Module, FClassData& Class);
	void DoFullReloadClass(FModuleData& Module, FClassData& Class);
	void DoFullReloadStruct(FModuleData& Module, FClassData& Class);
	void DoFullReload(FModuleData& Module, FEnumData& Enum);
	void DoFullReload(FModuleData& Module, FDelegateData& DelegateData);

	void SoftReloadFunction(UFunction* Function);
	void SoftReloadType(FAngelscriptTypeUsage& Usage);

	int32 AddClassProperties(TSharedPtr<FAngelscriptClassDesc> Class);
	UProperty* AddFunctionReturnType(UFunction* NewFunction, const FAngelscriptTypeUsage& ReturnType);
	UProperty* AddFunctionArgument(UFunction* NewFunction, const FAngelscriptArgumentDesc& ArgDesc, bool bAddToArgList = true);

	void LinkSoftReloadClasses(FModuleData& Module, FEnumData& Enum);
	void LinkSoftReloadClasses(FModuleData& Module, FClassData& Class);
	void LinkSoftReloadClasses(FModuleData& Module, FDelegateData& Delegate);
	void DoSoftReload(FModuleData& Module, FClassData& Class);

	void CleanupRemovedClass(TSharedPtr<FAngelscriptClassDesc> Class);

	bool IsReloadingModule(TSharedPtr<FAngelscriptModuleDesc> Module);
	TSharedPtr<FAngelscriptClassDesc> EnsureClassAnalyzed(const FString& ClassName);
	TSharedPtr<FAngelscriptClassDesc> GetClassDesc(const FString& ClassName);

	void DestructScriptObject(class asCScriptObject* ScriptObject, UASClass* NewClass, class asCObjectType* OldObjectType);
	void ReinitializeScriptObject(class asCScriptObject* ScriptObject, UASClass* NewClass, class asCObjectType* OldObjectType);

	void DetectAngelscriptReferences(TSharedPtr<FAngelscriptClassDesc> Class);
	void CreateDebugValuePrototype(TSharedPtr<FAngelscriptClassDesc> Class);

	void FinalizeClass(FModuleData& ModuleData, FClassData& ClassData);
	void FinalizeActorClass(FModuleData& ModuleData, TSharedPtr<FAngelscriptClassDesc> ClassDesc);
	void FinalizeComponentClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc);
	void FinalizeObjectClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc);

	void InitDefaultObject(FModuleData& ModuleData, FClassData& ClassData);
	void InitDefaultActorObject(FModuleData& ModuleData, TSharedPtr<FAngelscriptClassDesc> ClassDesc);
	void InitDefaultComponentObject(TSharedPtr<FAngelscriptClassDesc> ClassDesc);

	void SetScriptStaticClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc, UClass* Class);
	void UpdateConstructAndDefaultsFunctions(TSharedPtr<FAngelscriptClassDesc> ClassDesc, UASClass* Class);

	FString GetUnrealName(bool bIsStruct, const FString& ClassName);
	TSet<FString> UsedUnrealNames;
};
