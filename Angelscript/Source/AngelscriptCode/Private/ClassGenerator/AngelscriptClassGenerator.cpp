#include "ClassGenerator/AngelscriptClassGenerator.h"
#include "ClassGenerator/ASClass.h"
#include "ClassGenerator/ASStruct.h"

#include "UObject/Package.h"
#include "UObject/MetaData.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

#include "Misc/ScopedSlowTask.h"

#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"

#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/UserDefinedEnum.h"

#include "AngelscriptType.h"
#include "AngelscriptDebugValue.h"
#include "AngelscriptInclude.h"

#include "StartAngelscriptHeaders.h"
#include "as_config.h"
#include "as_scriptengine.h"
#include "as_scriptfunction.h"
#include "as_objecttype.h"
#include "as_scriptobject.h"
#include "EndAngelscriptHeaders.h"

FOnAngelscriptClassReload FAngelscriptClassGenerator::OnClassReload;
FOnAngelscriptEnumChanged FAngelscriptClassGenerator::OnEnumChanged;
FOnAngelscriptStructReload FAngelscriptClassGenerator::OnStructReload;
FOnAngelscriptPostReload FAngelscriptClassGenerator::OnPostReload;

static int32 UniqueGeneratedCounter = 1;
static FORCEINLINE int32 UniqueCounter()
{
	return UniqueGeneratedCounter++;
}

void FAngelscriptClassGenerator::AddModule(TSharedRef<FAngelscriptModuleDesc> Module)
{
	FModuleData Data;
	Data.OldModule = FAngelscriptManager::Get().GetModule(Module->ModuleName);
	Data.NewModule = Module;

	Modules.Add(Data);
}

// From Bind_BlueprintEvent.cpp
extern UFunction* GetBlueprintEventByScriptName(UClass* Class, const FString& ScriptName);

static const FName NAME_ExposeOnSpawn(TEXT("ExposeOnSpawn"));
static const FName NAME_DisplayName(TEXT("DisplayName"));
static const FName NAME_Evt_ScriptName(TEXT("ScriptName"));

static const FName NAME_Actor_DefaultComponent(TEXT("DefaultComponent"));
static const FName NAME_Actor_RootComponent(TEXT("RootComponent"));
static const FName NAME_Actor_Attach(TEXT("Attach"));
static const FName NAME_Actor_AttachSocket(TEXT("AttachSocket"));

TSharedPtr<FAngelscriptClassDesc> FAngelscriptClassGenerator::EnsureClassAnalyzed(const FString& ClassName)
{
	for (auto& ModuleData : Modules)
	{
		for (auto& ClassData : ModuleData.Classes)
		{
			if (ClassData.NewClass.IsValid() && ClassData.NewClass->ClassName == ClassName)
			{
				// Class is pending analysis, analyze it now and return it
				Analyze(ModuleData, ClassData);
				return ClassData.NewClass;
			}
		}
	}

	// Class isn't pending analysis, look it up from the manager from previous compile
	return FAngelscriptManager::Get().GetClass(ClassName);
}

TSharedPtr<FAngelscriptClassDesc> FAngelscriptClassGenerator::GetClassDesc(const FString& ClassName)
{
	for (auto& ModuleData : Modules)
	{
		for (auto& ClassData : ModuleData.Classes)
		{
			if (ClassData.NewClass.IsValid() && ClassData.NewClass->ClassName == ClassName)
				return ClassData.NewClass;
		}
	}

	return FAngelscriptManager::Get().GetClass(ClassName);
}

FString FAngelscriptClassGenerator::GetUnrealName(bool bIsStruct, const FString& ClassName)
{
	FString UnrealName = ClassName;
	if (UnrealName.Len() >= 2)
	{
		if (bIsStruct ? (UnrealName[0] == 'F') : (UnrealName[0] == 'U' || UnrealName[0] == 'A'))
		{
			if (FChar::IsUpper(UnrealName[1]))
				UnrealName = UnrealName.Mid(1);
		}
	}
	return UnrealName;
}

static const FString STR_Arg_WorldContext(TEXT("WorldContext"));
static const FName NAME_Arg_WorldContext("WorldContext");
static const FName NAME_Arg_AdvancedDisplay("AdvancedDisplay");
void FAngelscriptClassGenerator::Analyze(FModuleData& ModuleData, FClassData& ClassData)
{
	// Ignore if we've already analyzed this class
	if (ClassData.bAnalyzed)
		return;

	// Resolve the compiled script type for the class
	auto* ScriptType = ModuleData.NewModule->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*ClassData.NewClass->ClassName));
	ClassData.NewClass->ScriptType = ScriptType;

	// Add the script type to those being reloaded, so we know
	ReloadingScriptTypes.Add(ScriptType, ModuleData.NewModule->ModuleName);

	if (ClassData.OldClass.IsValid() && ClassData.OldClass->ScriptType)
		UpdatedScriptTypeMap.Add(ClassData.OldClass->ScriptType, ScriptType);

	// Make sure the superclass has been analyzed
	TSharedPtr<FAngelscriptClassDesc> AngelscriptSuperClass;
	if (!ClassData.NewClass->bSuperIsCodeClass)
		AngelscriptSuperClass = EnsureClassAnalyzed(ClassData.NewClass->SuperClass);

	// Analyze all properties in the class
	TMap<FString, int32> PropertyIndexMap;
	TArray<FAngelscriptTypeUsage> PropertyTypes;
	if (ScriptType != nullptr)
	{
		int32 PropertyCount = ScriptType->GetPropertyCount();
		PropertyTypes.SetNum(PropertyCount);
		for (int32 i = 0; i < PropertyCount; ++i)
		{
			// Skip inherited properties here, they will be handled by the parent class
			if (ScriptType->IsPropertyInherited(i))
				continue;

			const char* Name;
			ScriptType->GetProperty(i, &Name);

			FString ScriptPropertyName = ANSI_TO_TCHAR(Name);
			PropertyIndexMap.Add(ScriptPropertyName, i);

			auto PropertyType = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
			PropertyTypes[i] = PropertyType;
		}
	}

	// Make sure the previous class is actually replacable
	FString UnrealName = GetUnrealName(ClassData.NewClass->bIsStruct, ClassData.NewClass->ClassName);
	UObject* ReplacedObj = FindObject<UObject>(FAngelscriptManager::GetPackage(), *UnrealName);
	if (ReplacedObj != nullptr)
	{
		if (ClassData.NewClass->bIsStruct)
		{
			if (!ReplacedObj->IsA<UASStruct>())
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
					TEXT("Struct %s has a name conflict with non-struct unreal object %s."),
					*ClassData.NewClass->ClassName, *ReplacedObj->GetPathName()));
				ClassData.ReloadReq = EReloadRequirement::Error;
			}
			else
			{
				auto* ReplacedScriptType = (asITypeInfo*)((UASStruct*)ReplacedObj)->ScriptType;
				if (ReplacedScriptType != nullptr)
				{
					auto Module = FAngelscriptManager::Get().GetModule(ReplacedScriptType->GetModule());
					if (Module.IsValid() && !IsReloadingModule(Module))
					{
						FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
							TEXT("Name conflict: unreal name %s for script type %s is already in use in module %s."),
							*UnrealName, *ClassData.NewClass->ClassName, *Module->ModuleName));
						ClassData.ReloadReq = EReloadRequirement::Error;
					}
				}
			}
		}
		else
		{
			if (!ReplacedObj->IsA<UASClass>())
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
					TEXT("Class %s has a name conflict with non-class unreal object %s."),
					*ClassData.NewClass->ClassName, *ReplacedObj->GetPathName()));
				ClassData.ReloadReq = EReloadRequirement::Error;
			}
			else
			{
				auto* ReplacedScriptType = (asITypeInfo*)((UASClass*)ReplacedObj)->ScriptTypePtr;
				if (ReplacedScriptType != nullptr)
				{
					auto Module = FAngelscriptManager::Get().GetModule(ReplacedScriptType->GetModule());
					if (Module.IsValid() && !IsReloadingModule(Module))
					{
						FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
							TEXT("Name conflict: unreal name %s for script type %s is already in use in module %s."),
							*UnrealName, *ClassData.NewClass->ClassName, *Module->ModuleName));
						ClassData.ReloadReq = EReloadRequirement::Error;
					}
				}
			}
		}
	}

	if (UsedUnrealNames.Contains(UnrealName))
	{
		FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
			TEXT("Name conflict: unreal name %s for script type %s is already in use."),
			*UnrealName, *ClassData.NewClass->ClassName));
		ClassData.ReloadReq = EReloadRequirement::Error;
	}
	UsedUnrealNames.Add(UnrealName);

	// Some properties without a UPROPERTY() should be added as 
	// hidden properties, for garbage collection purposes.
	//  This will be the case for all properties in structs,
	//  as well as any properties whose type is RequiresProperty()
	for (auto& Elem : PropertyIndexMap)
	{
		bool bShouldMakeProperty = false;
		if (ClassData.NewClass->bIsStruct)
			bShouldMakeProperty = true;
		if (PropertyTypes[Elem.Value].RequiresProperty())
			bShouldMakeProperty = true;

		if (!bShouldMakeProperty)
			continue;

		// Skip properties that are already added
		if (ClassData.NewClass->GetProperty(Elem.Key).IsValid())
			continue;

		// Add new property
		auto PropDesc = MakeShared<FAngelscriptPropertyDesc>();
		PropDesc->PropertyName = Elem.Key;
		PropDesc->bBlueprintReadable = false;
		PropDesc->bBlueprintWritable = false;
		PropDesc->bEditableOnDefaults = false;
		PropDesc->bEditableOnInstance = false;

		ClassData.NewClass->Properties.Add(PropDesc);
	}

	for (auto PropertyDesc : ClassData.NewClass->Properties)
	{
		// Check if this property should be added as a UProperty
		bool bFound = false;

		int32* ScriptIndexPtr = PropertyIndexMap.Find(PropertyDesc->PropertyName);
		if (ScriptIndexPtr != nullptr)
		{
			int32 ScriptIndex = *ScriptIndexPtr;
			const char* Name;
			int PropertyOffset;
			int TypeId;

			ScriptType->GetProperty(ScriptIndex, &Name, &TypeId, nullptr, nullptr, &PropertyOffset);

			auto PropertyType = PropertyTypes[ScriptIndex];
			if (!PropertyType.IsValid())
			{
				// Emit an error, this type is not valid for usage as UProperty
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
					TEXT("Property %s in class %s to reload has an invalid type to be a UPROPERTY()."), *PropertyDesc->PropertyName, *ClassData.NewClass->ClassName));
				ModuleData.ReloadReq = EReloadRequirement::Error;
				break;
			}

			PropertyDesc->PropertyType = PropertyType;
			PropertyDesc->ScriptPropertyIndex = ScriptIndex;
			PropertyDesc->ScriptPropertyOffset = (SIZE_T)PropertyOffset;
		}
		else
		{
			FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
				TEXT("Could not find property %s in class %s to be a UPROPERTY()."), *PropertyDesc->PropertyName, *ClassData.NewClass->ClassName));
			ClassData.ReloadReq = EReloadRequirement::Error;
		}

		// If the property is a default component and a subobject of that type exists in the code parent, error
		if (PropertyDesc->Meta.Contains(NAME_Actor_DefaultComponent))
		{
			UClass* CodeSuperClass = ClassData.NewClass->CodeSuperClass;
			UObject* CodeCDO = CodeSuperClass->GetDefaultObject();
			if (CodeCDO->GetDefaultSubobjectByName(*PropertyDesc->PropertyName) != nullptr)
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, ClassData.NewClass->LineNumber, FString::Printf(
					TEXT("Component with name %s in class %s already exists in parent class."), *PropertyDesc->PropertyName, *ClassData.NewClass->ClassName));
				ClassData.ReloadReq = EReloadRequirement::Error;
			}
		}
	}

	// Collect all functions in the script class for later lookup
	struct FASFunction
	{
		asIScriptFunction* RealScriptFunction;
		asIScriptFunction* VirtualScriptFunction;
	};
	TMap<FString, TArray<FASFunction>> FunctionMap;
	if (ScriptType != nullptr)
	{
		for (int32 i = 0, MethodCount = ScriptType->GetMethodCount(); i < MethodCount; ++i)
		{
			asIScriptFunction* VirtualScriptFunction = ScriptType->GetMethodByIndex(i, true);
			asIScriptFunction* RealScriptFunction = ScriptType->GetMethodByIndex(i, false);

			FString FunctionName = ANSI_TO_TCHAR(VirtualScriptFunction->GetName());

			// Don't consider functions declared in superclasses here, they will be bound by
			// the superclass when we analyze that.
			if (RealScriptFunction->GetObjectType() != ScriptType)
				continue;

			FunctionMap.FindOrAdd(FunctionName).Add({ RealScriptFunction, VirtualScriptFunction });
		}
	}
	else
	{
		asIScriptModule* ScriptModule = ModuleData.NewModule->ScriptModule;
		for (int32 i = 0, FunctionCount = ScriptModule->GetFunctionCount(); i < FunctionCount; ++i)
		{
			asIScriptFunction* ScriptFunction = ScriptModule->GetFunctionByIndex(i);

			FString FunctionName = ANSI_TO_TCHAR(ScriptFunction->GetName());
			FunctionMap.FindOrAdd(FunctionName).Add({ ScriptFunction, ScriptFunction });
		}
	}

#if WITH_EDITOR
	// Expensive check, so editor only. Check to make sure that 
	// functions that we expect to be UFUNCTION(BlueprintOverride) are
	// actually tagged as such.
	{
		UClass* CodeSuperClass = ClassData.NewClass->CodeSuperClass;

		for (auto& Elem : FunctionMap)
		{
			auto FunctionDesc = ClassData.NewClass->GetMethod(Elem.Key);
			if (FunctionDesc.IsValid() && FunctionDesc->bBlueprintOverride)
				continue;

			bool bHaveParentFunction = false;
			auto* UnrealParentFunction = GetBlueprintEventByScriptName(CodeSuperClass, Elem.Key);
			if (UnrealParentFunction != nullptr)
				bHaveParentFunction = true;

			if (bHaveParentFunction && AngelscriptSuperClass.IsValid())
			{
				auto ScriptParentFunction = AngelscriptSuperClass->GetMethod(Elem.Key);
				if (ScriptParentFunction.IsValid())
				{
					if (ScriptParentFunction->bBlueprintOverride)
						bHaveParentFunction = true;
					else if (ScriptParentFunction->bBlueprintEvent)
						bHaveParentFunction = true;
				}
			}

			if (bHaveParentFunction)
			{
				int32 LineNumber = 0;
				auto* ScriptFunction = (asCScriptFunction*)Elem.Value[0].RealScriptFunction;
				if (ScriptFunction != nullptr && ScriptFunction->scriptData != nullptr)
					LineNumber = ScriptFunction->scriptData->declaredAt & 0xFFFFF;

				bool bParentIsEvent = true;
				if (UnrealParentFunction != nullptr)
					bParentIsEvent = UnrealParentFunction->HasAnyFunctionFlags(FUNC_BlueprintEvent);

				if (bParentIsEvent)
				{
					FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, LineNumber, FString::Printf(
						TEXT("Method %s is a BlueprintEvent in the parent class but BlueprintOverride function specifier was not present."),
						*Elem.Key, *ClassData.NewClass->ClassName));
				}
				else
				{
					FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, LineNumber, FString::Printf(
						TEXT("Method %s already exists in the parent class, but is not a BlueprintEvent and cannot be overridden."),
						*Elem.Key, *ClassData.NewClass->ClassName));
				}

				ClassData.ReloadReq = EReloadRequirement::Error;
			}
		}
	}
#endif

	// Analyze all the functions we want to bind
	for (auto FunctionDesc : ClassData.NewClass->Methods)
	{
		// If there are multiple script functions with this name,
		// we can't bind.
		auto* FunctionList = FunctionMap.Find(FunctionDesc->ScriptFunctionName);
		if (FunctionList == nullptr)
		{
			FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
				TEXT("Could not find function %s in class %s to be a UFUNCTION()."), *FunctionDesc->FunctionName, *ClassData.NewClass->ClassName));
			ClassData.ReloadReq = EReloadRequirement::Error;
			continue;
		}
		if (FunctionList->Num() != 1)
		{
			FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
				TEXT("Multiple methods with name %s in class %s found. UFUNCTION()s must have unique names."), *FunctionDesc->FunctionName, *ClassData.NewClass->ClassName));
			ClassData.ReloadReq = EReloadRequirement::Error;
			continue;
		}

		asIScriptFunction* ScriptFunction = (*FunctionList)[0].RealScriptFunction;
		FunctionDesc->ScriptFunction = (*FunctionList)[0].VirtualScriptFunction;

		if (ScriptFunction->IsReadOnly())
			FunctionDesc->bIsConstMethod = true;

		int32 ReturnTypeId = ScriptFunction->GetReturnTypeId();
		if (ReturnTypeId != asTYPEID_VOID)
		{
			FunctionDesc->ReturnType = FAngelscriptTypeUsage::FromReturn(ScriptFunction);
			if (!FunctionDesc->ReturnType.IsValid() || !FunctionDesc->ReturnType.CanCreateProperty() || !FunctionDesc->ReturnType.CanBeReturned())
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
					TEXT("Unknown or invalid return type to function %s in class %s."), *FunctionDesc->FunctionName, *ClassData.NewClass->ClassName));
				ClassData.ReloadReq = EReloadRequirement::Error;
				continue;
			}
		}

		int32 ArgCount = ScriptFunction->GetParamCount();
		for (int32 i = 0; i < ArgCount; ++i)
		{
			const char* ParamName;
			const char* ParamDefaultValue;
			ScriptFunction->GetParam(i, nullptr, nullptr, &ParamName, &ParamDefaultValue);

			auto Type = FAngelscriptTypeUsage::FromParam(ScriptFunction, i);
			if (!Type.IsValid() || !Type.CanBeArgument() || !Type.CanCreateProperty())
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
					TEXT("Unknown or invalid parameter type for parameter %s to function %s in class %s."), 
					ANSI_TO_TCHAR(ParamName), *FunctionDesc->FunctionName, *ClassData.NewClass->ClassName));

				ClassData.ReloadReq = EReloadRequirement::Error;
				break;
			}

			FAngelscriptArgumentDesc ArgDesc;
			ArgDesc.Type = Type;
			ArgDesc.ArgumentName = ANSI_TO_TCHAR(ParamName);
			ArgDesc.DefaultValue = ANSI_TO_TCHAR(ParamDefaultValue);

			// Some types of arguments are forced to be outparam refs
			if (Type.IsValid() && Type.Type->IsParamForcedOutParam() && Type.bIsConst)
			{
				ArgDesc.bForceOutParmInBlueprint = true;
				ArgDesc.bForceRefParmInBlueprint = true;
			}

			// Object arguments named WorldContext are automatically marked
			// as world context pins, if we don't have one yet.
			if (Type.Type->IsObjectPointer() && ArgDesc.ArgumentName.Equals(STR_Arg_WorldContext, ESearchCase::IgnoreCase))
			{
				if (!FunctionDesc->Meta.Contains(NAME_Arg_WorldContext))
					FunctionDesc->Meta.Add(NAME_Arg_WorldContext, ArgDesc.ArgumentName);
			}

			FunctionDesc->Arguments.Add(ArgDesc);
		}

		// Check that BlueprintPure has a return value
		if (FunctionDesc->bBlueprintPure)
		{
			bool bHasOutParams = false;

			if (FunctionDesc->ReturnType.IsValid())
				bHasOutParams = true;

			for (auto& Param : FunctionDesc->Arguments)
			{
				if (Param.Type.bIsReference && !Param.Type.bIsConst)
					bHasOutParams = true;
			}

			if (!bHasOutParams)
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
					TEXT("BlueprintPure method %s in class %s must have return value."), *FunctionDesc->FunctionName, *ClassData.NewClass->ClassName));
				ClassData.ReloadReq = EReloadRequirement::Error;
			}
		}

		UClass* CodeSuperClass = ClassData.NewClass->CodeSuperClass;

		// Check that BlueprintCallable/BlueprintEvent doesn't bump into a superclass function
		if ((FunctionDesc->bBlueprintCallable || FunctionDesc->bBlueprintEvent) && !FunctionDesc->bBlueprintOverride)
		{
			UFunction* ParentFunction = CodeSuperClass->FindFunctionByName(*FunctionDesc->FunctionName);
			if (ParentFunction != nullptr)
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
					TEXT("%s method %s in class %s already specified in superclass %s."),
					FunctionDesc->bBlueprintEvent ? TEXT("BlueprintEvent") : TEXT("BlueprintCallable"),
					*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *ClassData.NewClass->SuperClass));
				ClassData.ReloadReq = EReloadRequirement::Error;
			}
			else
			{
				if (AngelscriptSuperClass.IsValid())
				{
					TSharedPtr<FAngelscriptFunctionDesc> ParentScriptFunction = AngelscriptSuperClass->GetMethod(FunctionDesc->FunctionName);
					if (!FunctionDesc->bBlueprintEvent)
					{
						if (ParentScriptFunction.IsValid() && 
							((!ParentScriptFunction->SignatureMatches(FunctionDesc) && ParentScriptFunction->bBlueprintCallable)
								 || ParentScriptFunction->bBlueprintEvent))
						{
							// Function exists in parent script class, but with a different signature
							FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
								TEXT("BlueprintCallable method %s in class %s is specified in superclass %s with a different signature."),
								*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *ClassData.NewClass->SuperClass));
							ClassData.ReloadReq = EReloadRequirement::Error;
						}
					}
					else
					{
						if (ParentScriptFunction.IsValid() && (ParentScriptFunction->bBlueprintCallable || ParentScriptFunction->bBlueprintEvent))
						{
							// Function exists in parent script class, but with a different signature
							FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
								TEXT("BlueprintEvent method %s in class %s is already specified in superclass %s."),
								*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *ClassData.NewClass->SuperClass));
							ClassData.ReloadReq = EReloadRequirement::Error;
						}
					}

				}
			}
		}

		// Check that BlueprintOverride actually overrides something from a superclass
		if (FunctionDesc->bBlueprintOverride)
		{
			// Check if we should use a displayname override for this function
			FunctionDesc->OriginalFunctionName = FunctionDesc->FunctionName;
			auto* ParentFunction = GetBlueprintEventByScriptName(CodeSuperClass, FunctionDesc->FunctionName);
			if (ParentFunction != nullptr)
				FunctionDesc->FunctionName = ParentFunction->GetName();

			if (ParentFunction == nullptr)
			{
				if (AngelscriptSuperClass.IsValid())
				{
					// Check if our angelscript superclass will create this event before we override it
					auto SuperFunctionDesc = AngelscriptSuperClass->GetMethod(FunctionDesc->FunctionName);
					if (!SuperFunctionDesc.IsValid())
					{
						FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
							TEXT("BlueprintOverride method %s in class %s does not exist in superclass %s."),
							*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *AngelscriptSuperClass->ClassName));
						ClassData.ReloadReq = EReloadRequirement::Error;
					}
					else if (!SuperFunctionDesc->bBlueprintEvent)
					{
						FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
							TEXT("BlueprintOverride method %s in class %s is not marked BlueprintEvent in superclass %s."),
							*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *AngelscriptSuperClass->ClassName));
						ClassData.ReloadReq = EReloadRequirement::Error;
					}
					else if (!SuperFunctionDesc->SignatureMatches(FunctionDesc))
					{
						FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
							TEXT("BlueprintOverride method %s in class %s does not match signature of event declared in superclass %s."),
							*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *AngelscriptSuperClass->ClassName));
						ClassData.ReloadReq = EReloadRequirement::Error;
					}
				}
				else
				{
					FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
						TEXT("BlueprintOverride method %s in class %s does not exist in superclass %s."),
						*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *CodeSuperClass->GetName()));
					ClassData.ReloadReq = EReloadRequirement::Error;
				}
			}
			else
			{
				// Make sure our function signature is the same as the event we're overriding
				bool bASReturnsVoid = !FunctionDesc->ReturnType.IsValid();
				bool bUEReturnsVoid = ParentFunction->GetReturnProperty() == nullptr;

				bool bTypeMismatch = false;
				if (bASReturnsVoid != bUEReturnsVoid)
					bTypeMismatch = true;
				if (!bASReturnsVoid && !bUEReturnsVoid && !FunctionDesc->ReturnType.ImplementsProperty(ParentFunction->GetReturnProperty()))
					bTypeMismatch = true;

				int32 UEParmCount = ParentFunction->NumParms;
				if (!bUEReturnsVoid)
					UEParmCount -= 1;

				if (FunctionDesc->Arguments.Num() != UEParmCount)
					bTypeMismatch = true;

				int32 ArgumentIndex = 0;
				for( TFieldIterator<UProperty> It(ParentFunction); It && (It->PropertyFlags & CPF_Parm); ++It )
				{
					UProperty* Property = *It;
					if (Property->PropertyFlags & CPF_ReturnParm)
						continue;

					if (ArgumentIndex < FunctionDesc->Arguments.Num())
					{
						if (!FunctionDesc->Arguments[ArgumentIndex].Type.ImplementsProperty(Property))
							bTypeMismatch = true;
						auto& OverrideArg = FunctionDesc->Arguments[ArgumentIndex];
						OverrideArg.ArgumentName = Property->GetName();

						if (OverrideArg.Type.bIsReference && !Property->HasAnyPropertyFlags(CPF_ReferenceParm | CPF_OutParm))
							OverrideArg.bForceByValueInBlueprint = true;
						if (OverrideArg.Type.bIsReference && OverrideArg.Type.bIsConst && Property->HasAnyPropertyFlags(CPF_ReferenceParm | CPF_OutParm))
							OverrideArg.bForceRefParmInBlueprint = true;
						if (OverrideArg.Type.bIsReference && Property->HasAnyPropertyFlags(CPF_OutParm))
							OverrideArg.bForceOutParmInBlueprint = true;
					}

					ArgumentIndex += 1;
				}

				if (bTypeMismatch)
				{ 
					FString ExpectedSignature;
					if (ScriptType != nullptr)
					{
						asIScriptFunction* ScriptParentFunction = ScriptType->GetMethodByName(TCHAR_TO_ANSI(*FunctionDesc->OriginalFunctionName));
						if (ScriptParentFunction != nullptr)
						{
							ExpectedSignature = ANSI_TO_TCHAR(ScriptParentFunction->GetDeclaration(false, false, true));
						}
					}

					FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
						TEXT("BlueprintOverride method %s in class %s does not match function signature of event in superclass %s.\nExpected Signature: %s"),
						*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName, *CodeSuperClass->GetName(), *ExpectedSignature));
					ClassData.ReloadReq = EReloadRequirement::Error;
				}

				// Check const correctness separately so we can emit a more specific error
				if (!ScriptFunction->IsReadOnly() && ParentFunction->HasAnyFunctionFlags(FUNC_Const))
				{
					FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, FunctionDesc->LineNumber, FString::Printf(
						TEXT("BlueprintOverride method %s in class %s is not const, but is overriding a const method. Please add 'const' to the end of the function declaration."),
						*FunctionDesc->FunctionName, *ClassData.NewClass->ClassName));
					ClassData.ReloadReq = EReloadRequirement::Error;
				}
			}
		}
	}

	UStruct* PrevStruct = nullptr;
	if (ClassData.OldClass.IsValid())
	{
		if (ClassData.OldClass->Class != nullptr)
			PrevStruct = ClassData.OldClass->Class;
		else if (ClassData.OldClass->Struct != nullptr)
			PrevStruct = ClassData.OldClass->Struct;
	}

	if (PrevStruct != nullptr)
	{
		// If our superclass changed, we need a full reload
		if (ClassData.OldClass->SuperClass != ClassData.NewClass->SuperClass)
		{
			if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
				ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
		}

		// Check if any properties from the old class have been
		// removed or changed type.
		for (auto OldPropertyDesc : ClassData.OldClass->Properties)
		{
			bool bFound = false;
			for (auto PropertyDesc : ClassData.NewClass->Properties)
			{
				if (PropertyDesc->PropertyName == OldPropertyDesc->PropertyName)
				{
					bFound = true;

					// If the property type has changes, we must do a full reload
					if (PropertyDesc->PropertyType != OldPropertyDesc->PropertyType)
					{
						if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
							ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
					}

					// If the definition has changed, we must do a full reload
					if (!PropertyDesc->IsDefinitionEquivalent(*OldPropertyDesc))
					{
						if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
							ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
					}

					// If the metadata changed suggest a full reload
					if (!PropertyDesc->Meta.OrderIndependentCompareEqual(OldPropertyDesc->Meta))
					{
						if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
							ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;
					}
				}
			}

			// If any properties were removed, we must do a full reload
			if (!bFound)
			{
				if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
					ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
			}
		}

		// Check if we added any new properties that weren't in the old class.
		for (auto PropertyDesc : ClassData.NewClass->Properties)
		{
			TSharedPtr<FAngelscriptPropertyDesc> PreviousProperty;
			bool bFound = false;
			for (auto OldPropertyDesc : ClassData.OldClass->Properties)
			{
				if (PropertyDesc->PropertyName == OldPropertyDesc->PropertyName
					&& OldPropertyDesc->bHasUProperty)
				{
					PreviousProperty = OldPropertyDesc;
					bFound = true;
					break;
				}
			}

			// If we added a new property, we should suggest a full reload so we can use it
			if (!bFound)
			{
				if (ClassData.NewClass->bIsStruct || PropertyDesc->PropertyType.RequiresProperty())
				{
					// If the property was required to be added, we need to do a full
					// reload and can't just suggest one.
					if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
						ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
				}
				else
				{
					if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
						ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;
				}
			}
			else
			{
				// In structs, changing the offset of a property also requires a full reload,
				// since we can't loop over all instances of a struct to change them.
				if (ClassData.NewClass->bIsStruct)
				{
					if (PreviousProperty->ScriptPropertyOffset != PropertyDesc->ScriptPropertyOffset)
					{
						if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
							ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
					}
				}
			}
		}

		// Check if any bound methods from the old class have been removed or changed signature
		for (auto OldFunctionDesc : ClassData.OldClass->Methods)
		{
			auto NewFunctionDesc = ClassData.NewClass->GetMethod(OldFunctionDesc->FunctionName);
			if (!NewFunctionDesc.IsValid())
			{
				// Method was removed, need full reload
				if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
					ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
			}
			else
			{
				if (!OldFunctionDesc->SignatureMatches(NewFunctionDesc))
				{
					// Method changed signature, need full reload
					if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
						ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
				}
				else
				{
					// Check if any default values have changed
					for (int32 ArgIndex = 0, ArgCount = NewFunctionDesc->Arguments.Num(); ArgIndex < ArgCount; ++ArgIndex)
					{
						if (!ensure(OldFunctionDesc->Arguments.IsValidIndex(ArgIndex)))
							continue;
						auto& NewArgument = NewFunctionDesc->Arguments[ArgIndex];
						auto& OldArgument = OldFunctionDesc->Arguments[ArgIndex];
						if (NewArgument.DefaultValue != OldArgument.DefaultValue
							|| NewArgument.ArgumentName != OldArgument.ArgumentName)
						{
							// We should suggest a full reload to propagate this change
							if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
								ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;
						}
					}
				}

				// If the definition has changed, we must do a full reload
				if (!OldFunctionDesc->IsDefinitionEquivalent(*NewFunctionDesc))
				{
					if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
						ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
				}

				// If the metadata changed suggest a full reload
				if (!NewFunctionDesc->Meta.OrderIndependentCompareEqual(OldFunctionDesc->Meta))
				{
					if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
						ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;
				}
			}
		}

		// Check if we added any bound methods that weren't in the old class
		for (auto NewFunctionDesc : ClassData.NewClass->Methods)
		{
			auto OldFunctionDesc = ClassData.OldClass->GetMethod(NewFunctionDesc->FunctionName);
			if (!OldFunctionDesc.IsValid() || OldFunctionDesc->Function == nullptr)
			{
				// We added a new function, we should suggest a full reload but not require it
				if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
					ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;

				// Unless this is a BlueprintEvent, which requires a full reload to be added
				// since the event thunk calls back into the blueprint vm to handle the virtualness
				if (NewFunctionDesc->bBlueprintEvent)
				{
					if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
						ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
				}
			}
		}

		// If we changed code in 'default' statements, we need to suggest a full reload
		// to propagate the changes to properties properly.
		if (ClassData.OldClass->DefaultsCode != ClassData.NewClass->DefaultsCode)
		{
			if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
				ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;
		}

		// If the size of the new script type is larger than the old one (+debug slack),
		// then we can't replace the script objects in-place, so we need a full reload
		UASClass* OldClass = (UASClass*)ClassData.OldClass->Class;
		if (OldClass != nullptr && ScriptType != nullptr)
		{
			int32 ScriptSize = ScriptType->GetSize();
			if (ScriptSize > OldClass->GetPropertiesSize())
			{
				if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
					ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
			}
		}

		// If the metadata changed suggest a full reload
		if (!ClassData.NewClass->Meta.OrderIndependentCompareEqual(ClassData.OldClass->Meta))
		{
			if (ClassData.ReloadReq < EReloadRequirement::FullReloadSuggested)
				ClassData.ReloadReq = EReloadRequirement::FullReloadSuggested;
		}
	}
	else
	{
		// This is a new class, if we don't do a full reload things will get confused
		if (ClassData.ReloadReq < EReloadRequirement::FullReloadRequired)
			ClassData.ReloadReq = EReloadRequirement::FullReloadRequired;
	}

	// Make sure any composed structs we're composing have the ComposedStruct metatag on their property
	// as well, or weird stuff will happen.
#if WITH_EDITOR
	if ((ClassData.NewClass->bIsStruct && ClassData.NewClass->Meta.Contains("ComposedStruct"))
		|| ClassData.NewClass->ComposeOntoClass.IsValid())
	{
		for (auto Property : ClassData.NewClass->Properties)
		{
			if (Property->Meta.Contains("NoCompose"))
				continue;
			if (Property->Meta.Contains("CustomCompose"))
				continue;
			if (Property->Meta.Contains("ComposedStruct"))
				continue;

			if (!Property->PropertyType.Type.IsValid())
				continue;

			if (Property->PropertyType.Type != FAngelscriptType::GetScriptStruct())
				continue;

			auto StructData = GetClassDesc(ANSI_TO_TCHAR(Property->PropertyType.ScriptClass->GetName()));
			if (!StructData.IsValid())
				continue;

			if (StructData->Meta.Contains("ComposedStruct"))
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, Property->LineNumber, FString::Printf(
					TEXT("Composed struct property %s does not have ComposedStruct meta in its UPROPERTY()."),
					*Property->PropertyName));
				ClassData.ReloadReq = EReloadRequirement::Error;
			}
		}
	}
#endif

	ClassData.bAnalyzed = true;
}

void FAngelscriptClassGenerator::Analyze(FModuleData& ModuleData, FDelegateData& DelegateData)
{
	// Ignore if we've already analyzed this delegate
	if (DelegateData.bAnalyzed)
		return;
	DelegateData.bAnalyzed = true;

	auto DelegateDesc = DelegateData.NewDelegate;

	// Check already compiled modules for conflicting delegates
	TSharedPtr<FAngelscriptModuleDesc> FoundInModule;
	auto ExistingDelegate = FAngelscriptManager::Get().GetDelegate(DelegateDesc->DelegateName, &FoundInModule);
	if (ExistingDelegate.IsValid() && FoundInModule.IsValid())
	{
		// Only allow this if the module it was in is being reloaded
		if (!IsReloadingModule(FoundInModule))
		{
			FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, 1, FString::Printf(
				TEXT("Delegate/Event %s in module %s already exists in module %s."),
				*DelegateDesc->DelegateName, *ModuleData.NewModule->ModuleName, *FoundInModule->ModuleName));
			ModuleData.ReloadReq = EReloadRequirement::Error;
		}
	}

	// Check other modules we're reloading for conflicting delegates
	for (auto& OtherModule : Modules)
	{
		for (auto& OtherDelegate : OtherModule.Delegates)
		{
			if (OtherDelegate.NewDelegate->DelegateName == DelegateDesc->DelegateName
				&& DelegateDesc != OtherDelegate.NewDelegate)
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, 1, FString::Printf(
					TEXT("Delegate/Event %s in module %s already exists in module %s."),
					*DelegateDesc->DelegateName, *ModuleData.NewModule->ModuleName, *OtherModule.NewModule->ModuleName));
				ModuleData.ReloadReq = EReloadRequirement::Error;
			}
		}
	}

	// Resolve the compiled script type for the delegate
	auto* ScriptType = ModuleData.NewModule->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*DelegateDesc->DelegateName));
	DelegateDesc->ScriptType = ScriptType;

	if (ScriptType == nullptr)
	{
		FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, DelegateData.NewDelegate->LineNumber, FString::Printf(
			TEXT("Could not find generated struct for delegate type %s"), *DelegateDesc->DelegateName));
		DelegateData.ReloadReq = EReloadRequirement::Error;
		return;
	}

	// Tag the script type as a delegate so we can classify it before the
	// actual delegate signature function is generated.
	if (DelegateDesc->bIsMulticast)
		ScriptType->SetUserData(FAngelscriptType::TAG_UserData_Multicast_Delegate);
	else
		ScriptType->SetUserData(FAngelscriptType::TAG_UserData_Delegate);

	// Add the script type to those being reloaded, so we know
	ReloadingScriptTypes.Add(ScriptType, ModuleData.NewModule->ModuleName);

	if (DelegateData.OldDelegate.IsValid() && DelegateData.OldDelegate->ScriptType)
		UpdatedScriptTypeMap.Add(DelegateData.OldDelegate->ScriptType, ScriptType);

	// Find the signature function in the delegate's struct class
	asIScriptFunction* ScriptSignature = nullptr;

	if (DelegateDesc->bIsMulticast)
		ScriptSignature = ScriptType->GetMethodByName("Broadcast");
	else
		ScriptSignature = ScriptType->GetMethodByName("Execute");

	if (ScriptSignature == nullptr)
	{
		FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, DelegateData.NewDelegate->LineNumber, FString::Printf(
			TEXT("Could not find generated execute method for delegate type %s"), *DelegateDesc->DelegateName));
		DelegateData.ReloadReq = EReloadRequirement::Error;
		return;
	}

	auto FunctionDesc = MakeShared<FAngelscriptFunctionDesc>();
	DelegateDesc->Signature = FunctionDesc;

	int32 ReturnTypeId = ScriptSignature->GetReturnTypeId();
	if (ReturnTypeId != asTYPEID_VOID)
	{
		FunctionDesc->ReturnType = FAngelscriptTypeUsage::FromReturn(ScriptSignature);
		if (!FunctionDesc->ReturnType.IsValid() || !FunctionDesc->ReturnType.CanCreateProperty() || !FunctionDesc->ReturnType.CanBeReturned())
		{
			FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, DelegateData.NewDelegate->LineNumber, FString::Printf(
				TEXT("Unknown or invalid return type to function %s in delegate %s."), *FunctionDesc->FunctionName, *DelegateDesc->DelegateName));
			DelegateData.ReloadReq = EReloadRequirement::Error;
		}
	}

	int32 ArgCount = ScriptSignature->GetParamCount();
	for (int32 i = 0; i < ArgCount; ++i)
	{
		const char* ParamName;
		const char* ParamDefaultValue;
		ScriptSignature->GetParam(i, nullptr, nullptr, &ParamName, &ParamDefaultValue);

		auto Type = FAngelscriptTypeUsage::FromParam(ScriptSignature, i);
		if (!Type.IsValid() || !Type.CanBeArgument() || !Type.CanCreateProperty())
		{
			FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, DelegateData.NewDelegate->LineNumber, FString::Printf(
				TEXT("Unknown or invalid parameter type for parameter %s to delegate %s."), 
				ANSI_TO_TCHAR(ParamName), *DelegateDesc->DelegateName));
			DelegateData.ReloadReq = EReloadRequirement::Error;
			break;
		}

		FAngelscriptArgumentDesc ArgDesc;
		ArgDesc.Type = Type;
		ArgDesc.ArgumentName = ANSI_TO_TCHAR(ParamName);
		ArgDesc.DefaultValue = ANSI_TO_TCHAR(ParamDefaultValue);

		// Some types of arguments are forced to be outparam refs
		if (Type.IsValid() && Type.Type->IsParamForcedOutParam() && Type.bIsConst)
		{
			ArgDesc.bForceOutParmInBlueprint = true;
			ArgDesc.bForceRefParmInBlueprint = true;
		}

		FunctionDesc->Arguments.Add(ArgDesc);
	}

	if (DelegateData.OldDelegate.IsValid())
	{
		if (!DelegateData.OldDelegate->Signature.IsValid()
			|| !DelegateData.OldDelegate->Signature->SignatureMatches(FunctionDesc, true)
			|| !DelegateData.OldDelegate->Signature->IsDefinitionEquivalent(*FunctionDesc))
		{
			// Signature changed, need full reload
			if (DelegateData.ReloadReq < EReloadRequirement::FullReloadRequired)
				DelegateData.ReloadReq = EReloadRequirement::FullReloadRequired;
		}
	}
	else
	{
		// New delegate, suggest a full reload
		if (DelegateData.ReloadReq < EReloadRequirement::FullReloadSuggested)
			DelegateData.ReloadReq = EReloadRequirement::FullReloadSuggested;
	}
}

void FAngelscriptClassGenerator::InitEnums(FModuleData& ModuleData)
{
	auto ModuleDesc = ModuleData.NewModule;
	asIScriptModule* ScriptModule = ModuleData.NewModule->ScriptModule;
	if (ScriptModule == nullptr)
	{
		ensure(false);
		return;
	}

	// Create new enum descriptors for all enums found in the script module
	int32 EnumCount = ScriptModule->GetEnumCount();
	for (int32 i = 0; i < EnumCount; ++i)
	{
		asITypeInfo* EnumType = ScriptModule->GetEnumByIndex(i);

		auto EnumDesc = MakeShared<FAngelscriptEnumDesc>();
		EnumDesc->EnumName = ANSI_TO_TCHAR(EnumType->GetName());
		EnumDesc->ScriptType = EnumType;

		FEnumData EnumData;
		EnumData.NewEnum = EnumDesc;

		// Add all values from script into the enum
		int32 ValueCount = EnumType->GetEnumValueCount();
		for (int32 v = 0; v < ValueCount; ++v)
		{
			int32 Value;
			FString Name = ANSI_TO_TCHAR(EnumType->GetEnumValueByIndex(v, &Value));
			EnumDesc->Values.Add(Name, Value);
		}

		// Look up the previous descriptor for the enum
		if (ModuleData.OldModule.IsValid())
		{
			EnumData.OldEnum = ModuleData.OldModule->GetEnum(EnumDesc->EnumName);
			if (EnumData.OldEnum.IsValid())
			{
				EnumData.NewEnum->Enum = EnumData.OldEnum->Enum;
			}
		}

		ModuleData.NewModule->Enums.Add(EnumDesc);
		ModuleData.Enums.Add(EnumData);
	}
}

bool FAngelscriptClassGenerator::IsReloadingModule(TSharedPtr<FAngelscriptModuleDesc> Module)
{
	for (auto& ModuleData : Modules)
	{
		if (ModuleData.OldModule == Module)
			return true;
		if (ModuleData.NewModule == Module)
			return true;
	}
	return false;
}

void FAngelscriptClassGenerator::AnalyzeEnums(FModuleData& ModuleData)
{
	// Make sure our enums don't collide with any other existing enums
	for (auto& EnumData : ModuleData.Enums)
	{
		auto EnumDesc = EnumData.NewEnum;

		// Check already compiled modules
		TSharedPtr<FAngelscriptModuleDesc> FoundInModule;
		auto ExistingEnum = FAngelscriptManager::Get().GetEnum(EnumDesc->EnumName, &FoundInModule);
		if (ExistingEnum.IsValid() && FoundInModule.IsValid())
		{
			// Only allow this if the module it was in is being reloaded
			if (!IsReloadingModule(FoundInModule))
			{
				FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, 1, FString::Printf(
					TEXT("Enum %s in module %s already exists in module %s."),
					*EnumDesc->EnumName, *ModuleData.NewModule->ModuleName, *FoundInModule->ModuleName));
				ModuleData.ReloadReq = EReloadRequirement::Error;
			}
		}

		// Check other modules we're reloading
		for (auto& OtherModule : Modules)
		{
			for (auto& OtherEnum : OtherModule.Enums)
			{
				if (OtherEnum.NewEnum->EnumName == EnumDesc->EnumName
					&& EnumDesc != OtherEnum.NewEnum)
				{
					FAngelscriptManager::Get().ScriptCompileError(ModuleData.NewModule, 1, FString::Printf(
						TEXT("Enum %s in module %s already exists in module %s."),
						*EnumDesc->EnumName, *ModuleData.NewModule->ModuleName, *OtherModule.NewModule->ModuleName));
					ModuleData.ReloadReq = EReloadRequirement::Error;
				}
			}
		}

		// Check if we've changed the enum
		if (EnumData.OldEnum.IsValid())
		{
			if (!EnumData.NewEnum->Values.OrderIndependentCompareEqual(EnumData.OldEnum->Values))
			{
				if (ModuleData.ReloadReq < EReloadRequirement::FullReloadSuggested)
					ModuleData.ReloadReq = EReloadRequirement::FullReloadSuggested;
				EnumData.bNeedReload = true;
			}
		}

		// Check if we've added the enum
		if (!EnumData.OldEnum.IsValid() || EnumData.OldEnum->Enum == nullptr)
		{
			if (ModuleData.ReloadReq < EReloadRequirement::FullReloadSuggested)
				ModuleData.ReloadReq = EReloadRequirement::FullReloadSuggested;
			EnumData.bNeedReload = true;
		}
	}
}

void FAngelscriptClassGenerator::Analyze(FModuleData& ModuleData)
{
	// Create internal class data for each class
	for (auto ClassDesc : ModuleData.NewModule->Classes)
	{	
		FClassData ClassData;
		ClassData.NewClass = ClassDesc;

		// Find the old class we're replacing
		if (ModuleData.OldModule.IsValid())
		{
			for (auto OldClassDesc : ModuleData.OldModule->Classes)
			{
				if (OldClassDesc->ClassName == ClassDesc->ClassName)
				{
					ClassData.OldClass = OldClassDesc;
					break;
				}
			}
		}
		
		ModuleData.Classes.Add(ClassData);
	}

	// Create internal delegate data
	for (auto DelegateDesc : ModuleData.NewModule->Delegates)
	{
		FDelegateData DelegateData;
		DelegateData.NewDelegate = DelegateDesc;

		// Find the old delegate we're replacing
		if (ModuleData.OldModule.IsValid())
		{
			for (auto OldDelegateDesc : ModuleData.OldModule->Delegates)
			{
				if (OldDelegateDesc->DelegateName == DelegateDesc->DelegateName)
				{
					DelegateData.OldDelegate = OldDelegateDesc;
					break;
				}
			}
		}

		ModuleData.Delegates.Add(DelegateData);
	}

	// Analyze each delegate in the module
	for (auto& DelegateData : ModuleData.Delegates)
	{
		Analyze(ModuleData, DelegateData);

		// The delegate that requires the highest reload type should determine it
		if (DelegateData.ReloadReq > ModuleData.ReloadReq)
			ModuleData.ReloadReq = DelegateData.ReloadReq;
	}

	// Analyze each class in the module
	for (auto& ClassData : ModuleData.Classes)
	{
		Analyze(ModuleData, ClassData);

		// The class that requires the highest reload type should determine it
		if (ClassData.ReloadReq > ModuleData.ReloadReq)
			ModuleData.ReloadReq = ClassData.ReloadReq;
	}

	// Make sure enums from the file are analyzed
	InitEnums(ModuleData);
	AnalyzeEnums(ModuleData);

	// If any classes from the old module aren't in the new module,
	// immediately require a full reload.
	if (ModuleData.OldModule.IsValid())
	{
		for (auto OldClassDesc : ModuleData.OldModule->Classes)
		{
			if (!ModuleData.NewModule->GetClass(OldClassDesc->ClassName).IsValid())
			{
				ModuleData.RemovedClasses.Add(OldClassDesc);
				if (ModuleData.ReloadReq < EReloadRequirement::FullReloadRequired)
					ModuleData.ReloadReq = EReloadRequirement::FullReloadRequired;
			}
		}
	}
}

FAngelscriptClassGenerator::EReloadRequirement FAngelscriptClassGenerator::Setup()
{
	FAngelscriptScopeTimer Timer(TEXT("class generator analysis"));

	// Analyze all modules we're generating classes for
	for (auto& ModuleData : Modules)
		Analyze(ModuleData);

	// Make sure all classes have the reload requirements of their
	// dependencies propagated to them.
	for (auto& ModuleData : Modules)
	{
		for (auto& ClassData : ModuleData.Classes)
		{
			PropagateReloadRequirements(ModuleData, ClassData);
		}
		for (auto& DelegateData : ModuleData.Delegates)
		{
			PropagateReloadRequirements(ModuleData, DelegateData);
		}
	}

	// Determine what kind of reload we require
	EReloadRequirement ReloadReq = EReloadRequirement::SoftReload;
	for (auto& ModuleData : Modules)
	{
		if (ModuleData.ReloadReq > ReloadReq)
			ReloadReq = ModuleData.ReloadReq;
	}
	return ReloadReq;
}

FAngelscriptClassGenerator::EReloadRequirement FAngelscriptClassGenerator::PropagateReloadRequirements(const FAngelscriptTypeUsage& Type)
{
	EReloadRequirement Req = EReloadRequirement::SoftReload;

	// Recursively propagate for any subtypes in this type (ex. array element type)
	for (const FAngelscriptTypeUsage& SubType : Type.SubTypes)
	{
		EReloadRequirement SubReq = PropagateReloadRequirements(SubType);
		if (SubReq > Req)
			Req = SubReq;
	}

	// Types that don't have a script class will never reload
	if (Type.ScriptClass == nullptr)
		return Req;

	auto* ScriptType = Type.ScriptClass;
	FString* ModuleName = ReloadingScriptTypes.Find(ScriptType);
	if (ModuleName == nullptr)
		return Req;

	for (auto& ModuleData : Modules)
	{
		if (ModuleData.NewModule->ModuleName == *ModuleName)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (ClassData.NewClass->ScriptType == ScriptType)
				{
					PropagateReloadRequirements(ModuleData, ClassData);
					return ClassData.ReloadReq;
				}
			}

			for (auto& DelegateData : ModuleData.Delegates)
			{
				if (DelegateData.NewDelegate->ScriptType == ScriptType)
				{
					PropagateReloadRequirements(ModuleData, DelegateData);
					return DelegateData.ReloadReq;
				}
			}
		}
	}

	return Req;
}

void FAngelscriptClassGenerator::PropagateReloadRequirements(FModuleData& ModuleData, FClassData& ClassData)
{
	if (ClassData.bPropagated)
		return;
	ClassData.bPropagated = true;

	// Don't need to propagate if we're already forcing a full reload
	if (ClassData.ReloadReq >= EReloadRequirement::FullReloadRequired)
		return;

	auto Propagate = [&](const FAngelscriptTypeUsage& Type)
	{
		auto Req = PropagateReloadRequirements(Type);
		if (Req > ClassData.ReloadReq)
			ClassData.ReloadReq = Req;
	};

	auto ClassDesc = ClassData.NewClass;

	if (!ClassDesc->bSuperIsCodeClass)
	{
		FModuleData* OtherModule = nullptr;
		FClassData* OtherClass = nullptr;
		FDelegateData* OtherDelegate = nullptr;
		asITypeInfo* SuperScriptType = ClassDesc->ScriptType->GetBaseType();

		// Check if it's a class we're reloading
		if (SuperScriptType != nullptr && GetDataFor(SuperScriptType, OtherModule, OtherClass, OtherDelegate))
		{
			if (OtherClass != nullptr)
			{
				PropagateReloadRequirements(*OtherModule, *OtherClass);
				if (OtherClass->ReloadReq > ClassData.ReloadReq)
					ClassData.ReloadReq = OtherClass->ReloadReq;
			}
			if (OtherDelegate != nullptr)
			{
				PropagateReloadRequirements(*OtherModule, *OtherDelegate);
				if (OtherDelegate->ReloadReq > ClassData.ReloadReq)
					ClassData.ReloadReq = OtherDelegate->ReloadReq;
			}
		}
	}

	for (auto Property : ClassDesc->Properties)
	{
		Propagate(Property->PropertyType);
	}

	for (auto Function : ClassDesc->Methods)
	{
		Propagate(Function->ReturnType);
		for (auto Argument : Function->Arguments)
		{
			Propagate(Argument.Type);
		}
	}
}

void FAngelscriptClassGenerator::PropagateReloadRequirements(FModuleData& ModuleData, FDelegateData& DelegateData)
{
	if (DelegateData.bPropagated)
		return;
	DelegateData.bPropagated = true;

	// Don't need to propagate if we're already forcing a full reload
	if (DelegateData.ReloadReq >= EReloadRequirement::FullReloadRequired)
		return;

	auto Propagate = [&](const FAngelscriptTypeUsage& Type)
	{
		auto Req = PropagateReloadRequirements(Type);
		if (Req > DelegateData.ReloadReq)
			DelegateData.ReloadReq = Req;
	};

	auto Function = DelegateData.NewDelegate->Signature;
	Propagate(Function->ReturnType);
	for (auto Argument : Function->Arguments)
		Propagate(Argument.Type);
}

bool FAngelscriptClassGenerator::ShouldFullReload(FClassData& Class)
{
	return bIsDoingFullReload && Class.ReloadReq >= EReloadRequirement::FullReloadSuggested;
}

bool FAngelscriptClassGenerator::ShouldFullReload(FEnumData& Enum)
{
	return bIsDoingFullReload && Enum.bNeedReload;
}

bool FAngelscriptClassGenerator::ShouldFullReload(FDelegateData& Delegate)
{
	return bIsDoingFullReload && Delegate.ReloadReq >= EReloadRequirement::FullReloadSuggested;
}

void FAngelscriptClassGenerator::PerformFullReload()
{
	PerformReload(true);
}

void FAngelscriptClassGenerator::PerformSoftReload()
{
	PerformReload(false);
}

void FAngelscriptClassGenerator::PerformReload(bool bFullReload)
{
	// Create progress indicator
	FScopedSlowTask SlowTask(1.8f);
	if (bFullReload && FAngelscriptManager::Get().bIsInitialCompileFinished)
		SlowTask.MakeDialogDelayed(0.5f);

	bIsDoingFullReload = bFullReload;

	{
		FAngelscriptScopeTimer Timer(TEXT("class generator reload"));

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

#if WITH_EDITOR
		// Make sure all classes we're going to reload have been fully constructed
		// before we do anything to them.
		for (auto& ModuleData : Modules)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				EnsureClassObjectsFullyConstructed(ModuleData, ClassData);
			}
		}
#endif

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Link or create classes to the new script types
		for (auto& ModuleData : Modules)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (ShouldFullReload(ClassData))
				{
					if (ClassData.NewClass->bIsStruct)
						CreateFullReloadStruct(ModuleData, ClassData);
					else
						CreateFullReloadClass(ModuleData, ClassData);
				}
				else
				{
					LinkSoftReloadClasses(ModuleData, ClassData);
				}
			}

			for (auto& EnumData : ModuleData.Enums)
			{
				if (!ShouldFullReload(EnumData))
				{
					LinkSoftReloadClasses(ModuleData, EnumData);
				}
			}

			for (auto& DelegateData : ModuleData.Delegates)
			{
				if (ShouldFullReload(DelegateData))
				{
					CreateFullReloadDelegate(ModuleData, DelegateData);
				}
				else
				{
					LinkSoftReloadClasses(ModuleData, DelegateData);
				}
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Reload any enums that have changed
		for (auto& ModuleData : Modules)
		{
			for (auto& EnumData : ModuleData.Enums)
			{
				if (ShouldFullReload(EnumData))
				{
					DoFullReload(ModuleData, EnumData);
				}
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Structs should reload first
		for (auto& ModuleData : Modules)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (ShouldFullReload(ClassData) && ClassData.NewClass->bIsStruct)
				{
					DoFullReload(ModuleData, ClassData);
				}
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Reload any delegates that have changed
		for (auto& ModuleData : Modules)
		{
			for (auto& DelegateData : ModuleData.Delegates)
			{
				if (ShouldFullReload(DelegateData))
				{
					DoFullReload(ModuleData, DelegateData);
				}
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Reload all classes, now that we have all structs
		for (auto& ModuleData : Modules)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (!ClassData.NewClass->bIsStruct)
				{
					if (ShouldFullReload(ClassData))
					{
						DoFullReload(ModuleData, ClassData);
					}
					else
					{
						DoSoftReload(ModuleData, ClassData);
					}
				}
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Finalize all classes after reload
		for (auto& ModuleData : Modules)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (!ClassData.NewClass->bIsStruct)
				{
					if (ShouldFullReload(ClassData))
					{
						FinalizeClass(ModuleData, ClassData);
					}
				}
			}
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.1f);

		// Initialize default objects for all classes after reload
		for (auto& ModuleData : Modules)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (!ClassData.NewClass->bIsStruct)
				{
					if (ShouldFullReload(ClassData))
					{
						InitDefaultObject(ModuleData, ClassData);
					}
				}
			}
		}
	}

	if (bIsDoingFullReload)
	{
		// Update progress indicator
		if (bReinstancingAny && FAngelscriptManager::Get().bIsInitialCompileFinished)
			SlowTask.MakeDialog();
		SlowTask.EnterProgressFrame(0.5f, FText::FromString(TEXT("Unreal Hot Reload")));

		FAngelscriptScopeTimer PostTimer(TEXT("post full reload"));

		if (bReinstancingAny)
		{
			FAngelscriptScopeTimer Timer(TEXT("unreal hot reload"));
			FCoreUObjectDelegates::ReinstanceHotReloadedClassesDelegate.Broadcast();
		}

		if (AddedClasses.Num() != 0)
		{
			FCoreUObjectDelegates::RegisterHotReloadAddedClassesDelegate.Broadcast(AddedClasses);
		}

		// Update progress indicator
		SlowTask.EnterProgressFrame(0.5f, FText::FromString(TEXT("Unreal Editor Refresh")));

		{
			FAngelscriptScopeTimer Timer(TEXT("new class propagation"));
			for (auto& ModuleData : Modules)
			{
				for (auto& ClassData : ModuleData.Classes)
				{
					if (ClassData.NewClass->bIsStruct)
					{
						UScriptStruct* OldStruct = nullptr;
						UScriptStruct* NewStruct = nullptr;

						if (ClassData.OldClass.IsValid())
							OldStruct = (UScriptStruct*)ClassData.OldClass->Struct;
						if (ClassData.NewClass.IsValid())
							NewStruct = (UScriptStruct*)ClassData.NewClass->Struct;

						if((OldStruct != nullptr || NewStruct != nullptr) && OldStruct != NewStruct)
							OnStructReload.Broadcast(OldStruct, NewStruct);
					}
					else
					{
						UClass* OldClass = nullptr;
						UClass* NewClass = nullptr;

						if (ClassData.OldClass.IsValid())
							OldClass = ClassData.OldClass->Class;
						if (ClassData.NewClass.IsValid())
							NewClass = ClassData.NewClass->Class;

						if((OldClass != nullptr || NewClass != nullptr) && OldClass != NewClass)
							OnClassReload.Broadcast(OldClass, NewClass);
					}
				}
			}

			OnPostReload.Broadcast(bIsDoingFullReload);
		}

		TSet<void*> RemovedScriptTypes;

		for (auto& ModuleData : Modules)
		{
			for (auto RemovedClass : ModuleData.RemovedClasses)
			{
				UASClass* Class = (UASClass*)RemovedClass->Class;
				if (Class && Class->ScriptTypePtr != nullptr)
					RemovedScriptTypes.Add(Class->ScriptTypePtr);

				CleanupRemovedClass(RemovedClass);
			}
		}

		// Null out script types on old classes, we're
		// going to be deleting the module soon.
		if (bReinstancingAny)
		{
			for (auto& ModuleData : Modules)
			{
				for (auto& ClassData : ModuleData.Classes)
				{
					if (ClassData.ReplacedClass != nullptr)
					{
						if (ClassData.ReplacedClass->ScriptTypePtr != nullptr)
							RemovedScriptTypes.Add(ClassData.ReplacedClass->ScriptTypePtr);
						ClassData.ReplacedClass->ScriptTypePtr = nullptr;
					}
				}
			}
		}

		// Delete script types from all classes that were refering to an old one
		if (RemovedScriptTypes.Num() != 0)
		{
			for (UClass* Class : TObjectRange<UClass>())
			{
				if (Class->ScriptTypePtr == nullptr)
					continue;
				if (RemovedScriptTypes.Contains(Class->ScriptTypePtr))
					Class->ScriptTypePtr = nullptr;
			}
		}
	}
	else
	{
		FAngelscriptScopeTimer PostTimer(TEXT("post soft reload"));
		OnPostReload.Broadcast(bIsDoingFullReload);
	}
}

void FAngelscriptClassGenerator::EnsureReloaded(FModuleData& Module, FClassData& Class)
{
	if (Class.bReloaded)
		return;

	if (ShouldFullReload(Class))
		DoFullReload(Module, Class);
	else if (!Class.NewClass->bIsStruct)
		DoSoftReload(Module, Class);
}

void FAngelscriptClassGenerator::EnsureReloaded(UASClass* Class)
{
	for (auto& ModuleData : Modules)
	{
		for (auto& ClassData : ModuleData.Classes)
		{
			if (!ClassData.OldClass.IsValid())
				continue;

			if (ClassData.OldClass->Class == Class)
			{
				EnsureReloaded(ModuleData, ClassData);
				return;
			}
		}
	}
}

void FAngelscriptClassGenerator::EnsureReloaded(int TypeId)
{
	FModuleData* ModuleDataPtr = nullptr;
	FClassData* ClassDataPtr = nullptr;
	FDelegateData* DelegateDataPtr = nullptr;

	asITypeInfo* ScriptType = FAngelscriptManager::Get().Engine->GetTypeInfoById(TypeId);
	if (ScriptType == nullptr)
		return;

	// Also ensure reloads on subtypes
	for (int32 i = 0, SubCount = ScriptType->GetSubTypeCount(); i < SubCount; ++i)
	{
		int32 SubTypeId = ScriptType->GetSubTypeId(i);
		if ((SubTypeId & asTYPEID_OBJHANDLE) == 0)
			EnsureReloaded(SubTypeId);
	}

	// Ensure that the type we're acting on is actually reloaded
	if (GetDataFor(ScriptType, ModuleDataPtr, ClassDataPtr, DelegateDataPtr))
	{
		if (ClassDataPtr != nullptr)
			EnsureReloaded(*ModuleDataPtr, *ClassDataPtr);
	}
}

void FAngelscriptClassGenerator::CreateFullReloadClass(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	FString ClassName = ClassDesc->ClassName;

	FString UnrealName = GetUnrealName(false, ClassName);

	// Check if we're replacing a class
	UASClass* ReplacedClass = FindObject<UASClass>(FAngelscriptManager::GetPackage(), *UnrealName);
	if (ReplacedClass)
	{
		FString OldClassName = FString::Printf(TEXT("%s_REPLACED_%d"), *ReplacedClass->GetName(), UniqueCounter());
		ReplacedClass->Rename(*OldClassName, nullptr, REN_DontCreateRedirectors);
		ReplacedClass->ClassFlags |= CLASS_NewerVersionExists;
		ReplacedClass->ClassDesc = nullptr;
	}

	UASClass* NewClass = NewObject<UASClass>(
		FAngelscriptManager::GetPackage(),
		UASClass::StaticClass(),
		FName(*UnrealName),
		RF_Public | RF_Standalone | RF_MarkAsRootSet
	);

	asITypeInfo* ScriptType = ClassDesc->ScriptType;
	if (ScriptType != nullptr)
		ScriptType->SetUserData(NewClass);

	NewClass->ClassDesc = ClassDesc;

#if WITH_EDITOR
	// If we're doing the initial compile we should allow incomplete instances from this
	// class to prevent loading a bunch of stuff on editor start.
	if (!FAngelscriptManager::Get().bIsInitialCompileFinished)
		NewClass->bAllowIncompleteInstances = true;
#endif

	ClassDesc->Class = NewClass;
	ClassData.ReplacedClass = ReplacedClass;
	SetScriptStaticClass(ClassDesc, NewClass);
}

void FAngelscriptClassGenerator::CreateFullReloadStruct(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	FString ClassName = ClassDesc->ClassName;

	FString UnrealName = GetUnrealName(true, ClassName);

	// Check if we're replacing a struct
	UASStruct* ReplacedStruct = FindObject<UASStruct>(FAngelscriptManager::GetPackage(), *UnrealName);
	if (ReplacedStruct)
	{
		FString OldClassName = FString::Printf(TEXT("%s_REPLACED_%d"), *ReplacedStruct->GetName(), UniqueCounter());
		ReplacedStruct->Rename(*OldClassName, nullptr, REN_DontCreateRedirectors);
	}

	UASStruct* NewStruct = NewObject<UASStruct>(
		FAngelscriptManager::GetPackage(),
		UASStruct::StaticClass(),
		FName(*UnrealName),
		RF_Public | RF_Standalone | RF_MarkAsRootSet
	);

	if (ReplacedStruct != nullptr)
		NewStruct->Guid = ReplacedStruct->Guid;
	else
		NewStruct->SetGuid(NewStruct->GetFName());

	FString DisplayString = NewStruct->GetName();
	DisplayString = FName::NameToDisplayString(DisplayString, false);

#if WITH_EDITOR
	NewStruct->SetMetaData(NAME_DisplayName, *DisplayString);

	for (auto& Elem : ClassDesc->Meta)
		NewStruct->SetMetaData(Elem.Key, *Elem.Value);
#endif

	asITypeInfo* ScriptType = ModuleDesc->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*ClassName));
	ScriptType->SetUserData(NewStruct);
	NewStruct->SetPropertiesSize(ScriptType->GetSize());

	ClassDesc->Struct = NewStruct;
	ClassData.ReplacedStruct = ReplacedStruct;
}

void FAngelscriptClassGenerator::CreateFullReloadDelegate(FModuleData& Module, FDelegateData& Delegate)
{
	auto DelegateDesc = Delegate.NewDelegate;

	FName FunctionName = *(FString::Printf(TEXT("%s"),
			*DelegateDesc->DelegateName
		) + HEADER_GENERATED_DELEGATE_SIGNATURE_SUFFIX);

	UDelegateFunction* ReplacedFunction = FindObject<UDelegateFunction>(FAngelscriptManager::GetPackage(), *FunctionName.ToString());
	if (ReplacedFunction)
	{
		FString OldFunctionName = FString::Printf(TEXT("%s_REPLACED_%d"), *ReplacedFunction->GetName(), UniqueCounter());
		ReplacedFunction->Rename(*OldFunctionName, nullptr, REN_DontCreateRedirectors);
	}

	UDelegateFunction* Function = NewObject<UDelegateFunction>(
		FAngelscriptManager::GetPackage(),
		UDelegateFunction::StaticClass(),
		FunctionName,
		RF_Public | RF_Standalone | RF_MarkAsRootSet
	);

	DelegateDesc->Function = Function;
	if (DelegateDesc->ScriptType)
		DelegateDesc->ScriptType->SetUserData(Function);
}

void FAngelscriptClassGenerator::DoFullReload(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	// Check if we've already performed the reload on this class
	if (ClassData.bReloaded)
		return;
	ClassData.bReloaded = true;

	// Log the reload if needed
	if (ClassData.OldClass.IsValid())
		UE_LOG(Angelscript, Log, TEXT("Full Reload: %s"), *ClassData.NewClass->ClassName);

	// Structs and classes should be handled slightly differently
	if (ClassData.NewClass->bIsStruct)
	{
		DoFullReloadStruct(ModuleData, ClassData);
	}
	else
	{
		DoFullReloadClass(ModuleData, ClassData);
	}

}

int32 FAngelscriptClassGenerator::AddClassProperties(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	auto* ScriptType = ClassDesc->ScriptType;
	if (ScriptType == nullptr)
		return ClassDesc->CodeSuperClass->GetPropertiesSize();

	int32 PropertiesSize = ScriptType->GetSize();
	FArchive ArDummy;

	UStruct* InStruct = ClassDesc->Class ? ClassDesc->Class : ClassDesc->Struct;

	// Add any properties from angelscript as UProperty to the class
	for (int32 i = ScriptType->GetPropertyCount() - 1; i >= 0; --i)
	{
		const char* Name;
		int PropertyOffset;
		int TypeId;

		ScriptType->GetProperty(i, &Name, &TypeId, nullptr, nullptr, &PropertyOffset);

		// Don't create new UProperties for inherited properties, our superclass will have them
		if (ScriptType->IsPropertyInherited(i))
			continue;

		// Make sure the reload for the property type has completed
		if (!(TypeId & asTYPEID_OBJHANDLE))
			EnsureReloaded(TypeId);

		TSharedPtr<FAngelscriptPropertyDesc> PropDesc = ClassDesc->GetProperty(ANSI_TO_TCHAR(Name));
		if (PropDesc.IsValid())
		{
			// Add the property as an exported UPROPERTY() on the class
			FAngelscriptTypeUsage PropertyType = PropDesc->PropertyType;

			FAngelscriptType::FPropertyParams Params;
			Params.Struct = InStruct;
			Params.Outer = InStruct;
			Params.PropertyName = ANSI_TO_TCHAR(Name);

			UProperty* NewProperty = PropertyType.CreateProperty(Params);

			PropDesc->bHasUProperty = true;

#if WITH_EDITOR
			for (auto& Elem : PropDesc->Meta)
				NewProperty->SetMetaData(Elem.Key, *Elem.Value);
#endif

			NewProperty->SetPropertyFlags(CPF_RuntimeGenerated);

			if (PropDesc->bReplicated)
			{
				NewProperty->SetPropertyFlags(CPF_Net);
				NewProperty->SetBlueprintReplicationCondition(PropDesc->ReplicationCondition);

				if (PropDesc->bRepNotify)
				{
					FString* RepNotifyFunc = PropDesc->Meta.Find(TEXT("ReplicatedUsing"));
					if (RepNotifyFunc != nullptr)
					{
						NewProperty->SetPropertyFlags(CPF_RepNotify);
						NewProperty->RepNotifyFunc = FName(**RepNotifyFunc);
					}
				}
			}

			// Read property specifiers from descriptor
			if (PropDesc->bBlueprintReadable || PropDesc->bBlueprintWritable)
			{
				NewProperty->SetPropertyFlags(CPF_BlueprintVisible);
				if (!PropDesc->bBlueprintWritable)
					NewProperty->SetPropertyFlags(CPF_BlueprintReadOnly);
			}

			if (PropDesc->bVisible)
			{
				if (!NewProperty->HasAnyPropertyFlags(CPF_BlueprintAssignable))
				{
					if (PropDesc->bVisible)
					{
						NewProperty->SetPropertyFlags(CPF_Edit);
						if (PropDesc->bEditableOnInstance || PropDesc->bEditableOnDefaults)
						{
							if (!PropDesc->bEditableOnInstance)
								NewProperty->SetPropertyFlags(CPF_DisableEditOnInstance);
							if (!PropDesc->bEditableOnDefaults)
								NewProperty->SetPropertyFlags(CPF_DisableEditOnTemplate);
						}
						else
						{
							NewProperty->SetPropertyFlags(CPF_EditConst);
						}
					}
				}
				else if (PropDesc->Meta.Find(TEXT("BPCannotCallEvent")))
				{
					NewProperty->ClearPropertyFlags(CPF_BlueprintCallable);
				}
			}

			if (PropDesc->bInstancedReference)
			{
				NewProperty->SetPropertyFlags(CPF_InstancedReference | CPF_ExportObject | CPF_EditConst);
			}

			if (PropDesc->bAdvancedDisplay)
				NewProperty->SetPropertyFlags(CPF_AdvancedDisplay);

			if (PropDesc->bTransient)
				NewProperty->SetPropertyFlags(CPF_Transient);

			if (PropDesc->bConfig)
				NewProperty->SetPropertyFlags(CPF_Config);

			if(PropDesc->Meta.Contains(NAME_ExposeOnSpawn))
				NewProperty->SetPropertyFlags(CPF_ExposeOnSpawn);

			// Add property to class children
			NewProperty->Next = InStruct->Children;
			InStruct->Children = NewProperty;

			// Link at the right place in the script 
			// We set the properties size so the property links correctly,
			// then override it with the proper one later. Note that none
			// of these properties take up any 'size' in unreal, because
			// they're all included in the ScriptSize of the angelscript object.
			InStruct->SetPropertiesSize(PropertyOffset);
			NewProperty->Link(ArDummy);

			// If this check fails, there is most likely an alignment difference
			// between the CPP type and the angelscript type. Set the 'alignment'
			// member of the appropriate asITypeInfo to get angelscript to align
			// its properties in accordance with unreal alignment rules.
			check(NewProperty->GetOffset_ForUFunction() == PropertyOffset);
		}
	}

	return PropertiesSize;
}

bool FAngelscriptClassGenerator::GetDataFor(int TypeId, FModuleData*& OutModule, FClassData*& OutClass, FDelegateData*& OutDelegate)
{
	asITypeInfo* ScriptType = FAngelscriptManager::Get().Engine->GetTypeInfoById(TypeId);
	if (ScriptType == nullptr)
		return false;
	return GetDataFor(ScriptType, OutModule, OutClass, OutDelegate);
}

bool FAngelscriptClassGenerator::GetDataFor(class asITypeInfo* ScriptType, FModuleData*& OutModule, FClassData*& OutClass, FDelegateData*& OutDelegate)
{
	FString* ModuleName = ReloadingScriptTypes.Find(ScriptType);
	if (ModuleName == nullptr)
		return false;

	for (auto& ModuleData : Modules)
	{
		if (ModuleData.NewModule->ModuleName == *ModuleName)
		{
			for (auto& ClassData : ModuleData.Classes)
			{
				if (ClassData.NewClass->ScriptType == ScriptType)
				{
					OutModule = &ModuleData;
					OutClass = &ClassData;
					return true;
				}
			}

			for (auto& DelegateData : ModuleData.Delegates)
			{
				if (DelegateData.NewDelegate->ScriptType == ScriptType)
				{
					OutModule = &ModuleData;
					OutDelegate = &DelegateData;
					return true;
				}
			}
		}
	}

	return false;
}

void FAngelscriptClassGenerator::DoFullReloadStruct(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	FString ClassName = ClassDesc->ClassName;
	asITypeInfo* ScriptType = ModuleDesc->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*ClassName));

	UASStruct* NewStruct = (UASStruct*)ClassDesc->Struct;
	UASStruct* ReplacedStruct = (UASStruct*)ClassData.ReplacedStruct;

	// Set up the class' base data
#if WITH_EDITOR
	NewStruct->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
#endif

	NewStruct->PropertyLink = nullptr;
	NewStruct->MinAlignment = ScriptType->alignment;
	NewStruct->Bind();

	// Add all properties from angelscript as UProperty to the class
	int32 PropertiesSize = AddClassProperties(ClassDesc);
	NewStruct->SetPropertiesSize(PropertiesSize);

	// Record data about the class in the descriptor for further pipeline use
	ClassDesc->ScriptType = ScriptType;
	ClassDesc->Struct = NewStruct;
	NewStruct->ScriptType = ScriptType;

	NewStruct->SetCppStructOps(NewStruct->CreateCppStructOps());
	NewStruct->PrepareCppStructOps();

	NewStruct->StaticLink();
	NewStruct->DestructorLink = nullptr;

	// Tell the hot-reloader to replace the old class
	if (ReplacedStruct != nullptr)
	{
		bReinstancingAny = true;
		ReplacedStruct->NewerVersion = NewStruct;
		ReplacedStruct->ScriptType = nullptr;
		ReplacedStruct->UpdateScriptType();
		FCoreUObjectDelegates::RegisterStructForHotReloadReinstancingDelegate.Broadcast(ReplacedStruct, NewStruct);
	}
}

void FAngelscriptClassGenerator::EnsureClassObjectsFullyConstructed(FModuleData& Module, FClassData& Class)
{
#if WITH_EDITOR
	if (Class.OldClass.IsValid() && Class.OldClass->Class != nullptr)
	{
		UASClass* ASClass = (UASClass*)Class.OldClass->Class;
		if (!ASClass->bAllowIncompleteInstances)
			return;

		TArray<UObject*> Instances;
		TArray<UObject*> CDOInstances;
		ForEachObjectOfClass(ASClass, [](UObject* Instance)
		{
			if (Instance->IsPendingKill())
				return;

			if (Instance->HasAnyFlags(RF_CreateNoDefaults))
				UASClass::EnsureObjectFullyConstructed(Instance);
			if (Instance->GetOuter()->HasAnyFlags(RF_CreateNoDefaults))
				UASClass::EnsureObjectFullyConstructed(Instance->GetOuter());
		}, true, RF_NoFlags);

		ASClass->bAllowIncompleteInstances = false;
	}
#endif
}

void FAngelscriptClassGenerator::DoFullReloadClass(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	FString ClassName = ClassDesc->ClassName;
	asITypeInfo* ScriptType = ModuleDesc->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*ClassName));

	UClass* ParentCodeClass = ClassDesc->CodeSuperClass;
	UASClass* ParentASClass = nullptr;

	if (!ClassDesc->bSuperIsCodeClass)
	{
		// If the type's super class is in a module we're currently compiling,
		// force that to do its full reload first.
		asITypeInfo* ScriptSuperType = ScriptType->GetBaseType();
		asIScriptModule* ScriptSuperModule = ScriptSuperType->GetModule();

		bool bFoundInCompilingModules = false;
		for (auto& CheckModuleData : Modules)
		{
			if (CheckModuleData.NewModule->ScriptModule == ScriptSuperModule)
			{
				// Make sure class is actually reloaded
				for (auto& CheckClassData : CheckModuleData.Classes)
				{
					if (CheckClassData.NewClass->ClassName == ClassDesc->SuperClass)
					{
						EnsureReloaded(CheckModuleData, CheckClassData);

						ParentASClass = (UASClass*)CheckClassData.NewClass->Class;
						bFoundInCompilingModules = true;
						break;
					}
				}
				break;
			}
		}

		if (!bFoundInCompilingModules)
		{
			ParentASClass = Cast<UASClass>(FAngelscriptManager::Get().GetClass(ClassDesc->SuperClass)->Class);
			check(ParentASClass);
		}
	}

	UClass* SuperClass = ParentASClass ? ParentASClass : ParentCodeClass;
	UASClass* NewClass = (UASClass*)ClassDesc->Class;
	UASClass* ReplacedClass = ClassData.ReplacedClass;

	// Need to make sure all instances we're going to full reload are fully constructed before we can do anything
	TArray<UObject*> Instances;
	TArray<UObject*> CDOInstances;
	GetObjectsOfClass(ReplacedClass, Instances, true, RF_NoFlags);

	// Set up the class' base data
	NewClass->ClassFlags = CLASS_CompiledFromBlueprint;
	NewClass->bIsScriptClass = true;
	NewClass->ClassFlags |= (SuperClass->ClassFlags & CLASS_ScriptInherit);

	if (ClassDesc->ConfigName.Len() != 0)
	{
		NewClass->ClassFlags |= CLASS_Config;
		NewClass->ClassConfigName = FName(*ClassDesc->ConfigName);
	}
	else
	{
		NewClass->ClassConfigName = SuperClass->ClassConfigName;
	}

	NewClass->PropertyLink = SuperClass->PropertyLink;
	NewClass->SetSuperStruct(SuperClass);

#if WITH_EDITOR
	UMetaData::CopyMetadata(SuperClass, NewClass);

	NewClass->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
	NewClass->SetMetaData(TEXT("IsBlueprintBase"), TEXT("true"));

	if (!ClassDesc->Meta.Contains("DisplayName"))
	{
		FString DisplayString = NewClass->GetName();
		DisplayString = FName::NameToDisplayString(DisplayString, false);
		NewClass->SetMetaData(NAME_DisplayName, *DisplayString);
	}

	for (auto& Elem : ClassDesc->Meta)
		NewClass->SetMetaData(Elem.Key, *Elem.Value);

	if (ClassDesc->Meta.Contains(TEXT("NotBlueprintable")))
	{
		NewClass->SetMetaData(TEXT("IsBlueprintBase"), TEXT("false"));
		NewClass->RemoveMetaData(TEXT("Blueprintable"));
	}
	else if (ClassDesc->Meta.Contains(TEXT("Blueprintable")))
	{
		NewClass->SetMetaData(TEXT("IsBlueprintBase"), TEXT("true"));
		NewClass->RemoveMetaData(TEXT("NotBlueprintable"));
	}
#endif

	NewClass->ClassWithin = UObject::StaticClass();
	NewClass->Bind();

	if(!ClassDesc->bPlaceable)
		NewClass->ClassFlags |= CLASS_NotPlaceable; 
	else
		NewClass->ClassFlags &= ~CLASS_NotPlaceable; 

	if (ClassDesc->bAbstract)
		NewClass->ClassFlags |= CLASS_Abstract; 

#if WITH_EDITOR
	FString HideCategories = NewClass->GetMetaData(TEXT("HideCategories"));
	if (!HideCategories.Contains(TEXT(" DefaultComponents")) && SuperClass->IsChildOf(AActor::StaticClass()))
		NewClass->SetMetaData(TEXT("HideCategories"), *(HideCategories + TEXT(" DefaultComponents")));
#endif

	NewClass->bHasASClassParent = ParentASClass != nullptr;

	// Add all properties from angelscript as UProperty to the class
	int32 PropertiesSize = AddClassProperties(ClassDesc);
	int32 MinAlignment = SuperClass->GetMinAlignment();
	check(PropertiesSize >= SuperClass->GetContainerSize());

	// Add any functions from angelscript as UFunction to the class
	for (auto FunctionDesc : ClassDesc->Methods)
	{
		FName FunctionName(*FunctionDesc->FunctionName);
		UFunction* ParentFunction = SuperClass->FindFunctionByName(FunctionName);

		// Initialize UFunction object
		auto* NewFunction = NewObject<UASFunction>(NewClass, FunctionName, RF_Public);
		NewFunction->SetSuperStruct(ParentFunction);
		NewFunction->ReturnValueOffset = MAX_uint16;
		NewFunction->FirstPropertyToInit = NULL;
		NewFunction->FunctionFlags |= FUNC_RuntimeGenerated;
		NewFunction->ScriptFunction = FunctionDesc->ScriptFunction;
		NewFunction->NumParms = 0;
		NewFunction->ParmsSize = 0;

#if WITH_EDITOR
		for (auto& Elem : FunctionDesc->Meta)
			NewFunction->SetMetaData(Elem.Key, *Elem.Value);
#endif

		FunctionDesc->Function = NewFunction;

		if (FunctionDesc->bBlueprintCallable)
			NewFunction->FunctionFlags |= FUNC_BlueprintCallable;
		if ((FunctionDesc->bBlueprintEvent && FunctionDesc->bCanOverrideEvent) || FunctionDesc->bBlueprintOverride)
			NewFunction->FunctionFlags |= FUNC_BlueprintEvent;
		if (FunctionDesc->bBlueprintPure)
			NewFunction->FunctionFlags |= FUNC_BlueprintPure;
		if (FunctionDesc->bIsStatic)
			NewFunction->FunctionFlags |= FUNC_Static;
		if (FunctionDesc->bNetMulticast)
			NewFunction->FunctionFlags |= FUNC_NetMulticast;
		if (FunctionDesc->bNetClient)
			NewFunction->FunctionFlags |= FUNC_NetClient;
		if (FunctionDesc->bNetServer)
			NewFunction->FunctionFlags |= FUNC_NetServer;
		if (FunctionDesc->bBlueprintAuthorityOnly)
			NewFunction->FunctionFlags |= FUNC_BlueprintAuthorityOnly;
		if ((NewFunction->FunctionFlags & FUNC_NetFuncFlags) != 0)
		{
			NewFunction->FunctionFlags |= FUNC_Net;
			if (!FunctionDesc->bUnreliable)
				NewFunction->FunctionFlags |= FUNC_NetReliable;
		}
#if WITH_ANGELSCRIPT_HAZE
		if (FunctionDesc->bNetFunction)
		{
			NewFunction->FunctionFlags |= FUNC_NetFunction;
			if (!FunctionDesc->bUnreliable)
				NewFunction->FunctionFlags |= FUNC_NetReliable;
		}
		if (FunctionDesc->bDevFunction)
			NewFunction->FunctionFlags |= FUNC_DevFunction;
#endif
		if (FunctionDesc->bIsConstMethod)
			NewFunction->FunctionFlags |= FUNC_Const;

		if (ParentFunction)
		{
			// Copy some flags we need from the parent
			NewFunction->FunctionFlags |= (ParentFunction->FunctionFlags & (FUNC_FuncInherit | FUNC_Public | FUNC_Protected | FUNC_Private | FUNC_BlueprintPure | FUNC_HasOutParms));
#if WITH_EDITOR
			UMetaData::CopyMetadata(ParentFunction, NewFunction);
#endif
		}

		AddFunctionReturnType(NewFunction, FunctionDesc->ReturnType);

		UProperty* WorldContextProperty = nullptr;

		// Generate a hidden world context argument for all static functions by default
		if (FunctionDesc->bIsStatic)
		{
			FString* WorldContextParam = FunctionDesc->Meta.Find(NAME_Arg_WorldContext);

			int32 ParamIndex = -1;
			if (WorldContextParam != nullptr && WorldContextParam->Len() != 0)
			{
				for (int32 ArgIndex = 0, ArgCount = FunctionDesc->Arguments.Num(); ArgIndex < ArgCount; ++ArgIndex)
				{
					if (FunctionDesc->Arguments[ArgIndex].ArgumentName == *WorldContextParam)
					{
						ParamIndex = ArgIndex;
						break;
					}
				}
			}

			if (ParamIndex == -1)
			{
				// No existing world context, generate a fake one
				FAngelscriptArgumentDesc ArgDesc;
				ArgDesc.ArgumentName = TEXT("_World_Context");
				ArgDesc.Type.Type = FAngelscriptType::GetByClass(UObject::StaticClass());

				UProperty* Prop = AddFunctionArgument(NewFunction, ArgDesc, false);
				Prop->PropertyFlags |= CPF_WorldContext;
				WorldContextProperty = Prop;

#if WITH_EDITOR
				NewFunction->SetMetaData(NAME_Arg_WorldContext, *Prop->GetName());
#endif

				NewFunction->WorldContextIndex = FunctionDesc->Arguments.Num();
				NewFunction->bIsWorldContextGenerated = true;
			}
			else
			{
				NewFunction->WorldContextIndex = ParamIndex;
				NewFunction->bIsWorldContextGenerated = false;
			}
		}

		// Add properties to the function for all arguments
		TArray<UProperty*> ArgumentProperties;
		for (auto& ArgDesc : FunctionDesc->Arguments)
		{
			UProperty* Prop = AddFunctionArgument(NewFunction, ArgDesc);
			ArgumentProperties.Add(Prop);

			if (Prop->HasAnyPropertyFlags(CPF_OutParm))
				NewFunction->FunctionFlags |= FUNC_HasOutParms;
		}

		if (WorldContextProperty != nullptr)
			ArgumentProperties.Add(WorldContextProperty);

		// Link arguments in the correct order
		for (int32 i = ArgumentProperties.Num() - 1; i >= 0; --i)
		{
			auto* NewProperty = ArgumentProperties[i];

			// If we were doing a world context, flag it
			if (i == NewFunction->WorldContextIndex)
				NewProperty->PropertyFlags |= CPF_WorldContext;

			NewProperty->Next = NewFunction->Children;
			NewFunction->Children = NewProperty;
		}

		NewFunction->FinalizeArguments();

#if WITH_EDITOR
		// Set advanced display flag on any properties marked that way
		const FString& AdvancedMeta = NewFunction->GetMetaData(NAME_Arg_AdvancedDisplay);
		if (AdvancedMeta.Len() != 0)
		{
			TArray<FString> AdvancedParams;
			AdvancedMeta.ParseIntoArray(AdvancedParams, TEXT(","), true);

			for (FString& AdvParam : AdvancedParams)
			{
				AdvParam.TrimStartAndEndInline();

				for (UProperty* ArgProperty : ArgumentProperties)
				{
					if (ArgProperty->GetName() == AdvParam)
					{
						ArgProperty->PropertyFlags |= CPF_AdvancedDisplay;
						break;
					}
				}
			}
		}
#endif

		// Link into class
		NewFunction->Next = NewClass->Children;
		NewClass->Children = NewFunction;

		// Add the function to it's owner class function name -> function map
		NewClass->AddFunctionToFunctionMap(NewFunction, NewFunction->GetFName());

		// Link function
		NewFunction->StaticLink(true);

		// Record offsets after linking
		if (NewFunction->ReturnArgument.Property != nullptr)
			NewFunction->ReturnValueOffset = NewFunction->ReturnArgument.Property->GetOffset_ForUFunction();

		if (WorldContextProperty != nullptr)
		{
			// If we generated a world context property ourselves, it is always the last argument
			NewFunction->ParmsSize = WorldContextProperty->GetOffset_ForUFunction() + WorldContextProperty->GetSize();
		}
		else if(NewFunction->Arguments.Num() != 0)
		{
			// Parameter size is the byte count after the last argument
			auto* LastArgProperty = NewFunction->Arguments.Last().Property;
			NewFunction->ParmsSize = LastArgProperty->GetOffset_ForUFunction() + LastArgProperty->GetSize();
		}
	}

	NewClass->ContainerSize = PropertiesSize;

#if AS_CAN_HOTRELOAD
	// Add some slack for new properties later
	PropertiesSize += 128;
#endif

	NewClass->SetPropertiesSize(PropertiesSize);
	NewClass->StaticLink(false);
	NewClass->AssembleReferenceTokenStream(true);

	NewClass->MinAlignment = MinAlignment;
	NewClass->ScriptPropertyOffset = ParentCodeClass->GetPropertiesSize();
	NewClass->ScriptTypePtr = ScriptType;
	NewClass->CodeSuperClass = ParentCodeClass;

	// Record data about the class in the descriptor for further pipeline use
	ClassDesc->ScriptType = ScriptType;
	ClassDesc->Class = NewClass;

	UpdateConstructAndDefaultsFunctions(ClassDesc, NewClass);

	// Some properties should be refcounted but are not UProperties, detect them now
	DetectAngelscriptReferences(ClassDesc);

#if WITH_AS_DEBUGVALUES
	CreateDebugValuePrototype(ClassDesc);
#endif

	// Tell the hot-reloader to replace the old class
	if (ReplacedClass != nullptr)
	{
		bReinstancingAny = true;
		ReplacedClass->NewerVersion = NewClass;
		FCoreUObjectDelegates::RegisterClassForHotReloadReinstancingDelegate.Broadcast(ReplacedClass, NewClass, EHotReloadedClassFlags::Changed);
	}
	else
	{
		AddedClasses.Add(NewClass);
	}
}

void FAngelscriptClassGenerator::DoFullReload(FModuleData& ModuleData, FEnumData& EnumData)
{
	// Log the reload if needed
	if (EnumData.OldEnum.IsValid())
		UE_LOG(Angelscript, Log, TEXT("Full Reload: %s"), *EnumData.NewEnum->EnumName);

	auto EnumDesc = EnumData.NewEnum;

	UUserDefinedEnum* Enum = nullptr;
	TArray<TPair<FName, int64>> OldNames;

	bool bExistingEnum = EnumData.OldEnum.IsValid() && EnumData.OldEnum->Enum != nullptr;
	bool bHasChanged = true;
	if (bExistingEnum)
	{
		Enum = (UUserDefinedEnum*)EnumData.OldEnum->Enum;

		TMap <FString, int32> OldValues;
		const int32 EnumeratorsToCopy = Enum->NumEnums() - 1;
		for (int32 Index = 0; Index < EnumeratorsToCopy; Index++)
		{
			OldNames.Emplace(Enum->GetNameByIndex(Index), Enum->GetValueByIndex(Index));
			OldValues.Add(Enum->GetNameByIndex(Index).ToString(), Enum->GetValueByIndex(Index));
		}
		
		bHasChanged = !OldValues.OrderIndependentCompareEqual(EnumDesc->Values);
	}
	else
	{
		Enum = NewObject<UUserDefinedEnum>(
			FAngelscriptManager::GetPackage(),
			UUserDefinedEnum::StaticClass(),
			FName(*EnumDesc->EnumName),
			RF_Public | RF_Standalone | RF_MarkAsRootSet
		);

		TArray<TPair<FName, int64>> EmptyNames;
		Enum->SetEnums(EmptyNames, UEnum::ECppForm::EnumClass);

#if WITH_EDITOR
		Enum->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
#endif
	}

	if (bHasChanged)
	{
		EnumDesc->Enum = Enum;

		TArray<TPair<FName, int64>> Values;
		for (auto& Elem : EnumDesc->Values)
		{
			const FString FullNameStr = Enum->GenerateFullEnumName(*Elem.Key);
			Values.Emplace(*FullNameStr, Elem.Value);
		}

		Enum->SetEnums(Values, UEnum::ECppForm::EnumClass);

		for (auto& Elem : Values)
			Enum->DisplayNameMap.Add(Elem.Key, FText::FromName(Elem.Key));
	}

	// Set the enum on the script type
	EnumDesc->ScriptType->SetUserData(Enum);

	// Need to inform editor if we changed an existing enum
	if (bExistingEnum && bHasChanged)
		OnEnumChanged.Broadcast(Enum, OldNames);
}

void FAngelscriptClassGenerator::LinkSoftReloadClasses(FModuleData& Module, FEnumData& Enum)
{
	if (!Enum.OldEnum.IsValid())
		return;
	Enum.NewEnum->Enum = Enum.OldEnum->Enum;
	Enum.NewEnum->ScriptType->SetUserData(Enum.NewEnum->Enum);
}

void FAngelscriptClassGenerator::DoFullReload(FModuleData& Module, FDelegateData& DelegateData)
{
	auto FunctionDesc = DelegateData.NewDelegate->Signature;
	UDelegateFunction* NewFunction = DelegateData.NewDelegate->Function;
	NewFunction->ReturnValueOffset = MAX_uint16;
	NewFunction->FirstPropertyToInit = NULL;
	NewFunction->FunctionFlags |= FUNC_RuntimeGenerated;
	NewFunction->NumParms = 0;
	NewFunction->ParmsSize = 0;

	NewFunction->FunctionFlags |= FUNC_Delegate;
	if (DelegateData.NewDelegate->bIsMulticast)
		NewFunction->FunctionFlags |= FUNC_MulticastDelegate;

	auto* ReturnProp = AddFunctionReturnType(NewFunction, FunctionDesc->ReturnType);

	// Add properties to the function for all arguments
	TArray<UProperty*> ArgumentProperties;
	for (auto& ArgDesc : FunctionDesc->Arguments)
	{
		UProperty* Prop = AddFunctionArgument(NewFunction, ArgDesc);
		ArgumentProperties.Add(Prop);
	}

	// Link arguments in the correct order
	for (int32 i = ArgumentProperties.Num() - 1; i >= 0; --i)
	{
		auto* NewProperty = ArgumentProperties[i];
		NewProperty->Next = NewFunction->Children;
		NewFunction->Children = NewProperty;
	}

	// Link function
	NewFunction->StaticLink(true);

	// Record offsets after linking
	if (ReturnProp != nullptr)
		NewFunction->ReturnValueOffset = ReturnProp->GetOffset_ForUFunction();
	for (UProperty* ArgProp : ArgumentProperties)
		NewFunction->ParmsSize = ArgProp->GetOffset_ForUFunction() + ArgProp->GetSize();

	// Tell unreal about the change
	if (DelegateData.OldDelegate.IsValid() && DelegateData.OldDelegate->Function != nullptr)
		FCoreUObjectDelegates::RegisterDelegateForHotReloadReinstancingDelegate.Broadcast(DelegateData.OldDelegate->Function, NewFunction);
}

UProperty* FAngelscriptClassGenerator::AddFunctionReturnType(UFunction* NewFunction, const FAngelscriptTypeUsage& ReturnType)
{
	auto* ASFunction = Cast<UASFunction>(NewFunction);

	// Add return property to the function if it doesn't return void
	if (ReturnType.IsValid())
	{
		FAngelscriptType::FPropertyParams Params;
		Params.Struct = nullptr;
		Params.Outer = NewFunction;
		Params.PropertyName = TEXT("ReturnValue");

		// Create uproperty for argument
		UProperty* NewProperty = ReturnType.CreateProperty(Params);
		NewProperty->SetPropertyFlags(CPF_Parm | CPF_OutParm | CPF_ReturnParm);
		NewProperty->SetPropertyFlags(CPF_RuntimeGenerated);

		// Add property into function
		NewProperty->Next = NewFunction->Children;
		NewFunction->Children = NewProperty;

		// Store it in the function for easy lookup
		if(ASFunction != nullptr)
			ASFunction->ReturnArgument = UASFunction::FArgument{NewProperty, ReturnType};
		NewFunction->NumParms += 1;
		return NewProperty;
	}

	return nullptr;
}

UProperty* FAngelscriptClassGenerator::AddFunctionArgument(UFunction* NewFunction, const FAngelscriptArgumentDesc& ArgDesc, bool bAddToArgList)
{
	auto* ASFunction = Cast<UASFunction>(NewFunction);

	FAngelscriptType::FPropertyParams Params;
	Params.Struct = nullptr;
	Params.Outer = NewFunction;
	Params.PropertyName = *ArgDesc.ArgumentName;

	// Create uproperty for argument
	UProperty* NewProperty = ArgDesc.Type.CreateProperty(Params);
	NewProperty->SetPropertyFlags(CPF_Parm);
	NewProperty->SetPropertyFlags(CPF_RuntimeGenerated);

	if (ArgDesc.Type.bIsReference && (!ArgDesc.Type.bIsConst || ArgDesc.bForceRefParmInBlueprint) && !ArgDesc.bForceByValueInBlueprint)
	{
		if (!ArgDesc.Type.bIsConst || ArgDesc.bForceOutParmInBlueprint)
			NewProperty->SetPropertyFlags(CPF_OutParm);
		NewProperty->SetPropertyFlags(CPF_ReferenceParm);
		if (ArgDesc.Type.bIsConst)
			NewProperty->SetPropertyFlags(CPF_ConstParm);
	}

#if WITH_EDITOR
	// Handle default values from angelscript
	if (ArgDesc.DefaultValue.Len() != 0)
	{
		FString UnrealDefaultValue;
		if (ArgDesc.Type.DefaultValue_AngelscriptToUnreal(ArgDesc.DefaultValue, UnrealDefaultValue))
		{
			FString DefaultValueMeta = TEXT("CPP_Default_");
			DefaultValueMeta += ArgDesc.ArgumentName;
			NewFunction->SetMetaData(*DefaultValueMeta, *UnrealDefaultValue);
		}
	}
#endif

	// Store it in the function for easy lookup
	if (ASFunction != nullptr && bAddToArgList)
		ASFunction->Arguments.Add(UASFunction::FArgument{NewProperty, ArgDesc.Type});
	NewFunction->NumParms += 1;

	return NewProperty;
}

void FAngelscriptClassGenerator::LinkSoftReloadClasses(FModuleData& Module, FDelegateData& Delegate)
{
	if (!Delegate.OldDelegate.IsValid())
		return;
	Delegate.NewDelegate->Function = Delegate.OldDelegate->Function;
	Delegate.NewDelegate->ScriptType->SetUserData(Delegate.NewDelegate->Function);
}

void FAngelscriptClassGenerator::LinkSoftReloadClasses(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	asITypeInfo* ScriptType = ModuleDesc->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*ClassDesc->ClassName));

	if (!ClassData.NewClass->bIsStruct)
	{
		UASClass* Class = (UASClass*)ClassData.OldClass->Class;
		Class->ClassDesc = ClassDesc;

		if (ScriptType != nullptr)
			ScriptType->SetUserData(Class);
		SetScriptStaticClass(ClassDesc, Class);
	}
	else
	{
		UASStruct* Struct = (UASStruct*)ClassData.OldClass->Struct;
		if (ScriptType != nullptr)
			ScriptType->SetUserData(Struct);
		if (Struct != nullptr)
		{
			ClassData.NewClass->Struct = Struct;

			Struct->ScriptType = ScriptType;
			Struct->UpdateScriptType();
		}

		for (auto PropDesc : ClassDesc->Properties)
		{
			// Look up the old property so we know if we have a UProperty associated
			auto OldProperty = ClassData.OldClass->GetProperty(PropDesc->PropertyName);
			PropDesc->bHasUProperty = OldProperty.IsValid() && OldProperty->bHasUProperty;
		}
	}
}

void FAngelscriptClassGenerator::DoSoftReload(FModuleData& ModuleData, FClassData& ClassData)
{
	// Ignore any classes that don't exist yet. A queued full reload will create them later.
	if (!ClassData.OldClass.IsValid())
		return;

	// Check if we've already performed the reload on this class
	if (ClassData.bReloaded)
		return;
	ClassData.bReloaded = true;

	// Log the reload if needed
	if (ClassData.OldClass.IsValid())
		UE_LOG(Angelscript, Log, TEXT("Soft Reload: %s"), *ClassData.NewClass->ClassName);

	auto ClassDesc = ClassData.NewClass;
	auto ModuleDesc = ModuleData.NewModule;

	UASClass* Class = (UASClass*)ClassData.OldClass->Class;
	check(Class);

	// Re-create angelscript objects for all direct instances of the class
	TArray<UObject*> Instances;
	TArray<UObject*> CDOInstances;
	GetObjectsOfClass(Class, Instances, true, RF_NoFlags);

	// For soft reloads we need to allocate a CDO without any defaults, to diff to later
	UObject* CDONoDefaults = NewObject<UObject>(GetTransientPackage(), Class,
		MakeUniqueObjectName(GetTransientPackage(), Class, *(Class->GetDefaultObjectName().ToString() + TEXT("_NoDefaults"))),
		RF_ArchetypeObject | RF_CreateNoDefaults);
	Instances.Add(CDONoDefaults);

	// Soft reloads preserve defaults-code, so we shouldn't take the new defaults code yet
	ClassDesc->DefaultsCode = ClassData.OldClass->DefaultsCode;

	// Make sure our parent is soft reloaded so we don't have to re-link properties multiple times
	if (auto* ParentClass = Cast<UASClass>(Class->GetSuperClass()))
	{
		EnsureReloaded(ParentClass);
	}

	// Re-link all the class' properties into the right place
	int32 PropertiesSize = Class->GetPropertiesSize();
	FArchive ArDummy;
	for (auto PropDesc : ClassDesc->Properties)
	{
		// Find UProperty for this
		FName PropName = *PropDesc->PropertyName;

		// Look up the old property so we know if we have a UProperty associated
		auto OldProperty = ClassData.OldClass->GetProperty(PropDesc->PropertyName);
		PropDesc->bHasUProperty = OldProperty.IsValid() && OldProperty->bHasUProperty;

		// Could be a new property that's not in the class. No big deal.
		if (!PropDesc->bHasUProperty)
			continue;

		UProperty* Property = Class->FindPropertyByName(PropName);

		// Only re-link properties directly in this class
		if (Property->GetOuter() != Class)
			continue;

		Class->SetPropertiesSize(PropDesc->ScriptPropertyOffset);
		Property->Link(ArDummy);
	}

	// The associated angelscript type should know which class it is so it can create objects
	asITypeInfo* OldScriptType = ClassData.OldClass->ScriptType;
	asITypeInfo* ScriptType = ModuleDesc->ScriptModule->GetTypeInfoByName(TCHAR_TO_ANSI(*ClassDesc->ClassName));
	Class->ScriptTypePtr = ScriptType;

	Class->SetPropertiesSize(PropertiesSize);
	if (ScriptType != nullptr)
		Class->ContainerSize = ScriptType->GetSize();

	// Re-link all the class' functions so they point to the right script function
	for (auto FuncDesc : ClassDesc->Methods)
	{
		auto OldFuncDesc = ClassData.OldClass->GetMethod(FuncDesc->FunctionName);

		// New function, nothing to soft reload
		if (!OldFuncDesc.IsValid())
			continue;

		if (OldFuncDesc->Function != nullptr && OldFuncDesc->ScriptFunction != nullptr)
		{
			FuncDesc->Function = OldFuncDesc->Function;
			((UASFunction*)FuncDesc->Function)->ScriptFunction = FuncDesc->ScriptFunction;

			// We need to check the function's arguments and update the script types in them
			SoftReloadFunction(OldFuncDesc->Function);
		}
	}

	// Re-assemble the class' tokens for garbage collection
	Class->AssembleReferenceTokenStream(true);

	// Record the old class in the new module
	ClassDesc->ScriptType = ScriptType;
	ClassDesc->Class = Class;

	UpdateConstructAndDefaultsFunctions(ClassDesc, Class);

	// Re-detect all angelscript properties that should be reference collected
	DetectAngelscriptReferences(ClassDesc);

	// We also need to update the script object type for all derived blueprint classes
	ForEachObjectOfClass(UBlueprintGeneratedClass::StaticClass(), [&](UObject* Obj)
	{
		UClass* CheckClass = (UClass*)Obj;
		if (!CheckClass->IsChildOf(Class))
			return;

		// Don't touch classes that have been replaced through a full reload
		if (CheckClass->ScriptTypePtr == nullptr)
		{
			ensure(CheckClass->HasAnyClassFlags(CLASS_NewerVersionExists));
			return;
		}

		UASClass* ASClass = UASClass::GetFirstASClass(CheckClass);
		if (ASClass == Class)
		{
			ensure(CheckClass->ScriptTypePtr == OldScriptType);

			// Update the actual angelscript type we're using
			CheckClass->ScriptTypePtr = Class->ScriptTypePtr;

			// Poke the reference token stream so we update our property offsets
			CheckClass->AssembleReferenceTokenStream(true);
		}
	}, true);

#if WITH_AS_DEBUGVALUES
	CreateDebugValuePrototype(ClassDesc);
#endif

	struct FRawUnrealPropertyType : public FAngelscriptType
	{
		virtual bool CanCopy(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual bool NeedCopy(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual void CopyValue(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const
		{
			Usage.UnrealProperty->CopyCompleteValue(DestinationPtr, SourcePtr);
		}

		virtual bool CanCompare(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual bool IsValueEqual(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
		{
			return Usage.UnrealProperty->Identical(SourcePtr, DestinationPtr);
		}

		virtual bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual void ConstructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
		{
			Usage.UnrealProperty->InitializeValue(DestinationPtr);
		}

		virtual int32 GetValueSize(const FAngelscriptTypeUsage& Usage) const override
		{
			return Usage.UnrealProperty->GetSize();
		}

		virtual bool CanDestruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual bool NeedDestruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
		virtual void DestructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
		{
			Usage.UnrealProperty->DestroyValue(DestinationPtr);
		}
	};

	// Helpers for flattening properties local to a class and expanding structs
	struct FLocalProperty
	{
		FString Name;
		FAngelscriptTypeUsage Type;
		int Offset = -1;
	};

	struct FLocalPropertyContext
	{
		int BaseOffset = 0;
		asITypeInfo* ScriptType = nullptr;
		UStruct* UnrealStruct = nullptr;
		int IgnoreBeforeOffset = 0;
		FString NamePrefix;

		static TSharedPtr<FAngelscriptType> GetRawUnrealPropertyType()
		{
			static TSharedPtr<FAngelscriptType> Type = MakeShared<FRawUnrealPropertyType>();
			return Type;
		}

		void Append(TArray<FLocalProperty>& Properties, const FString& Name, int Offset, const FAngelscriptTypeUsage& Type)
		{
			if (UStruct* InnerStruct = Type.Type->GetUnrealStruct(Type))
			{
				UScriptStruct* ScriptStruct = Cast<UScriptStruct>(InnerStruct);
				if (ScriptStruct == nullptr || (ScriptStruct->StructFlags & STRUCT_Atomic) == 0)
				{
					FLocalPropertyContext InnerContext;
					InnerContext.BaseOffset = Offset + BaseOffset;
					InnerContext.UnrealStruct = InnerStruct;
					InnerContext.NamePrefix = NamePrefix + Name + TEXT(";");

					InnerContext.Resolve(Properties);
					return;
				}
			}

			FLocalProperty LocalProp;
			LocalProp.Name = NamePrefix + Name;
			LocalProp.Type = Type;
			LocalProp.Offset = Offset + BaseOffset;
			Properties.Add(LocalProp);
		}

		void Resolve(TArray<FLocalProperty>& Properties)
		{
			if (ScriptType != nullptr)
			{
				for (int32 i = 0, PropertyCount = ScriptType->GetPropertyCount(); i < PropertyCount; ++i)
				{
					const char* Name;
					int PropertyOffset;
					int TypeId;

					ScriptType->GetProperty(i, &Name, &TypeId, nullptr, nullptr, &PropertyOffset);

					if (PropertyOffset < IgnoreBeforeOffset)
						continue;

					auto PropertyType = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
					if (PropertyType.IsValid())
						Append(Properties, ANSI_TO_TCHAR(Name), PropertyOffset, PropertyType);
				}
			}

			if (UnrealStruct != nullptr)
			{
				for (TFieldIterator<UProperty> It(UnrealStruct); It; ++It)
				{
					UProperty* Property = *It;

					FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromProperty(Property);
					if (!Type.IsValid())
					{
						Type.Type = GetRawUnrealPropertyType();
						Type.UnrealProperty = Property;
					}

					Append(Properties, Property->GetName(), Property->GetOffset_ForUFunction(), Type);
				}
			}
		}
	};


	// Detect which properties can be copied from the old instance to the new 
	struct FPropertyCopy
	{
		FString Name;
		FAngelscriptTypeUsage Type;
		SIZE_T OldOffset = 0;
		SIZE_T NewOffset = 0;
		bool bCanCompare = false;
		bool bNeedConstruct = false;
		bool bNeedDestruct = false;
		bool bIsInstanced = false;
		bool bModifiedByDefaults = false;
	};

	TMap<FString, FPropertyCopy> OldProperties;
	TArray<FPropertyCopy> PropertiesToCopy;

	if (OldScriptType != nullptr)
	{
		auto* BaseCDO = Class->GetDefaultObject();
		asCScriptObject* BaseCDOScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(BaseCDO);

		FLocalPropertyContext Lookup;
		Lookup.ScriptType = OldScriptType;
		// Never copy c++ properties
		Lookup.IgnoreBeforeOffset = ClassData.OldClass->CodeSuperClass->GetPropertiesSize();

		TArray<FLocalProperty> LocalProperties;
		Lookup.Resolve(LocalProperties);

		for (const FLocalProperty& LocalProp : LocalProperties)
		{
			FAngelscriptTypeUsage PropertyType = LocalProp.Type;
			int PropertyOffset = LocalProp.Offset;

			if (PropertyType.CanCopy() && PropertyType.CanConstruct() && PropertyType.CanDestruct())
			{
				FPropertyCopy Copy;
				Copy.Name = LocalProp.Name;
				Copy.Type = PropertyType;
				Copy.OldOffset = PropertyOffset;
				Copy.bCanCompare = PropertyType.CanCompare();
				Copy.bNeedConstruct = PropertyType.NeedConstruct();
				Copy.bNeedDestruct = PropertyType.NeedDestruct();
				Copy.bIsInstanced = PropertyType.IsObjectPointer();

				// We need to determine whether the Base CDO has a different value from the
				// Base CDO without defaults. That tells us whether a default statement changes
				// this property meaning we need to copy it over regardless of the value.
				if (Copy.bCanCompare)
				{
					void* BaseCDOPtr = (void*)((SIZE_T)BaseCDO + Copy.OldOffset);
					void* CDONoDefaultsPtr = (void*)((SIZE_T)CDONoDefaults + Copy.OldOffset);
					if (!Copy.Type.IsValueEqual(BaseCDOPtr, CDONoDefaultsPtr))
					{
						Copy.bModifiedByDefaults = true;
					}
				}

				OldProperties.Add(LocalProp.Name, Copy);
			}
		}
	}

	if (ScriptType != nullptr)
	{
		FLocalPropertyContext Lookup;
		Lookup.ScriptType = ScriptType;
		// Never copy c++ properties
		Lookup.IgnoreBeforeOffset = ClassData.NewClass->CodeSuperClass->GetPropertiesSize();

		TArray<FLocalProperty> LocalProperties;
		Lookup.Resolve(LocalProperties);

		for (const FLocalProperty& LocalProp : LocalProperties)
		{
			FAngelscriptTypeUsage PropertyType = LocalProp.Type;
			int PropertyOffset = LocalProp.Offset;

			if (PropertyType.CanCopy() && PropertyType.CanConstruct() && PropertyType.CanDestruct())
			{
				// See if this property was in the old class
				FPropertyCopy* Copy = OldProperties.Find(LocalProp.Name);
				if (Copy != nullptr && Copy->Type == PropertyType)
				{
					Copy->NewOffset = PropertyOffset;
					PropertiesToCopy.Add(*Copy);
				}
			}
		}

		// Temp buffer is used to copy values to from the old script object
		// so we can copy them back in after constructing the new script object
		// in the same place in memory.
		TArray<uint8> TempBuffer;
		if (ScriptType != nullptr)
			TempBuffer.AddUninitialized(ScriptType->GetSize() + 32);

		uint8* TempData = Align(TempBuffer.GetData(), 16);

		// Temp flags whether values were stored for each property we can copy
		TArray<bool> TempShouldCopy;
		TempShouldCopy.AddUninitialized(PropertiesToCopy.Num());

		auto* BaseCDO = Class->GetDefaultObject();
		asCScriptObject* BaseCDOScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(BaseCDO);

		for (UObject* Instance : Instances)
		{
			asCScriptObject* ScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(Instance);

			// Re-create this only if the script object is directly our script type,
			// descendant types will be handled by that type's soft reload.
			if (ScriptObject->GetObjectType() != ScriptType)
				continue;
			if (Instance->HasAnyFlags(RF_FinishDestroyed))
				continue;

			// CDOs will be reinstanced later, so we can still check their property values
			if (Instance->HasAnyFlags(RF_ClassDefaultObject))
			{
				CDOInstances.Add(Instance);
				continue;
			}

			auto* AssociatedCDO = Instance->GetClass()->GetDefaultObject();
			asCScriptObject* CDOScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(AssociatedCDO);

			// Save properties from old script object to temporary buffer where appropriate
			for (int32 i = 0, PropNum = PropertiesToCopy.Num(); i < PropNum; ++i)
			{
				auto& Copy = PropertiesToCopy[i];
				void* OriginalPtr = (void*)((SIZE_T)ScriptObject + Copy.OldOffset);
				void* CDOPtr = (void*)((SIZE_T)CDOScriptObject + Copy.OldOffset);
				void* NewPtr = (void*)((SIZE_T)TempData + Copy.NewOffset);

				// Only copy values that differ from the original CDO value, or are modified by default statements
				bool bShouldCopy = Copy.bModifiedByDefaults || !Copy.bCanCompare || !Copy.Type.IsValueEqual(CDOPtr, OriginalPtr);

				if (!bShouldCopy && AssociatedCDO != BaseCDO)
				{
					// If our CDO's value was different from the base CDO, we need
					// to copy the CDO's old value to our new instance.
					void* BaseCDOPtr = (void*)((SIZE_T)BaseCDOScriptObject + Copy.OldOffset);
					if (!Copy.Type.IsValueEqual(BaseCDOPtr, CDOPtr))
					{
						OriginalPtr = CDOPtr; // Copy CDO value
						bShouldCopy = true;
					}
				}

				TempShouldCopy[i] = bShouldCopy;
				if (bShouldCopy)
				{
					if (Copy.bNeedConstruct)
						Copy.Type.ConstructValue(NewPtr);
					Copy.Type.CopyValue(OriginalPtr, NewPtr);
				}
			}

			// Recreate the script instance
			DestructScriptObject(ScriptObject, Class, (asCObjectType*)OldScriptType);

			// Copy properties from temporary buffer to new script object at the right place
			for (int32 i = 0, PropNum = PropertiesToCopy.Num(); i < PropNum; ++i)
			{
				if (TempShouldCopy[i])
				{
					auto& Copy = PropertiesToCopy[i];
					if (!Copy.bIsInstanced)
						continue;

					void* OriginalPtr = (void*)((SIZE_T)TempData + Copy.NewOffset);
					void* NewPtr = (void*)((SIZE_T)ScriptObject + Copy.NewOffset);

					Copy.Type.CopyValue(OriginalPtr, NewPtr);
				}
			}

			ReinitializeScriptObject(ScriptObject, Class, (asCObjectType*)OldScriptType);

			// Copy properties from temporary buffer to new script object at the right place
			for (int32 i = 0, PropNum = PropertiesToCopy.Num(); i < PropNum; ++i)
			{
				if (TempShouldCopy[i])
				{
					auto& Copy = PropertiesToCopy[i];

					void* OriginalPtr = (void*)((SIZE_T)TempData + Copy.NewOffset);
					void* NewPtr = (void*)((SIZE_T)ScriptObject + Copy.NewOffset);

					Copy.Type.CopyValue(OriginalPtr, NewPtr);
					if (Copy.bNeedDestruct)
						Copy.Type.DestructValue(OriginalPtr);
				}
			}
		}

		// Recreate all CDO script objects
		struct FCDOReinstanceData
		{
			TArray<uint8> TempBuffer;
			TArray<bool> TempShouldCopy;
			uint8* TempData;
		};

		TArray<FCDOReinstanceData> CDOReinstanceData;
		CDOReinstanceData.AddDefaulted(CDOInstances.Num());

		for (int32 i = 0, CDONum = CDOInstances.Num(); i < CDONum; ++i)
		{
			UObject* CDO = CDOInstances[i];
			asCScriptObject* CDOScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(CDO);

			FCDOReinstanceData& Data = CDOReinstanceData[i];
			Data.TempBuffer.AddUninitialized(ScriptType->GetSize() + 32);
			Data.TempShouldCopy.AddUninitialized(PropertiesToCopy.Num());
			Data.TempData = Align(Data.TempBuffer.GetData(), 16);

			// If this is not the Base CDO of this script class, we have a parent CDO
			UObject* ParentCDO = nullptr;
			asCScriptObject* ParentCDOScriptObject = nullptr;
			if (CDO != BaseCDO)
			{
				ParentCDO = CDO->GetClass()->GetSuperClass()->GetDefaultObject();
				ParentCDOScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(ParentCDO);
			}

			// Save properties from old script object to temporary buffer where appropriate
			for (int32 PropIndex = 0, PropNum = PropertiesToCopy.Num(); PropIndex < PropNum; ++PropIndex)
			{
				auto& Copy = PropertiesToCopy[PropIndex];
				void* CDOPtr = (void*)((SIZE_T)CDOScriptObject + Copy.OldOffset);
				void* SourcePtr = nullptr;

				bool bShouldCopy = false;

				if (Copy.bModifiedByDefaults)
				{
					bShouldCopy = true;
					SourcePtr = CDOPtr;
				}
				else if (ParentCDO != nullptr && Copy.Type.CanCompare())
				{
					// CDO Values should be copied if this CDO is not the base CDO,
					// and then they should be copied if they differ from the parent CDO.
					void* ParentPtr = (void*)((SIZE_T)ParentCDOScriptObject + Copy.OldOffset);
					if (!Copy.Type.IsValueEqual(ParentPtr, CDOPtr))
					{
						SourcePtr = CDOPtr;
						bShouldCopy = true;
					}
					else
					{
						// If our parent's value is different from the base value,
						// we should copy it as well.
						if (ParentCDO != BaseCDO)
						{
							void* BasePtr = (void*)((SIZE_T)BaseCDOScriptObject + Copy.OldOffset);
							if (!Copy.Type.IsValueEqual(ParentPtr, BasePtr))
							{
								SourcePtr = ParentPtr;
								bShouldCopy = true;
							}
						}
					}
				}

				// Instanced properties should always be copied over to the new place first
				if (!bShouldCopy && Copy.bIsInstanced)
				{
					SourcePtr = CDOPtr;
					bShouldCopy = true;
				}

				Data.TempShouldCopy[PropIndex] = bShouldCopy;
				if (bShouldCopy)
				{
					void* DestPtr = (void*)((SIZE_T)Data.TempData + Copy.NewOffset);
					if (Copy.bNeedConstruct)
						Copy.Type.ConstructValue(DestPtr);
					Copy.Type.CopyValue(SourcePtr, DestPtr);
				}
			}
		}

		for (int32 i = 0, CDONum = CDOInstances.Num(); i < CDONum; ++i)
		{
			UObject* CDO = CDOInstances[i];
			FCDOReinstanceData& Data = CDOReinstanceData[i];

			// Actually reinstance the CDO script object
			asCScriptObject* ScriptObject = (asCScriptObject*)FAngelscriptManager::UObjectToAngelscript(CDO);
			DestructScriptObject(ScriptObject, Class, (asCObjectType*)OldScriptType);

			// Copy properties from temporary buffer to new script object at the right place
			for (int32 PropIndex = 0, PropNum = PropertiesToCopy.Num(); PropIndex < PropNum; ++PropIndex)
			{
				if (Data.TempShouldCopy[PropIndex])
				{
					auto& Copy = PropertiesToCopy[PropIndex];
					if (!Copy.bIsInstanced)
						continue;

					void* OriginalPtr = (void*)((SIZE_T)Data.TempData + Copy.NewOffset);
					void* NewPtr = (void*)((SIZE_T)ScriptObject + Copy.NewOffset);

					Copy.Type.CopyValue(OriginalPtr, NewPtr);
				}
			}

			ReinitializeScriptObject(ScriptObject, Class, (asCObjectType*)OldScriptType);

			// Copy properties from temporary buffer to new script object at the right place
			for (int32 PropIndex = 0, PropNum = PropertiesToCopy.Num(); PropIndex < PropNum; ++PropIndex)
			{
				if (Data.TempShouldCopy[PropIndex])
				{
					auto& Copy = PropertiesToCopy[PropIndex];

					void* OriginalPtr = (void*)((SIZE_T)Data.TempData + Copy.NewOffset);
					void* NewPtr = (void*)((SIZE_T)ScriptObject + Copy.NewOffset);

					Copy.Type.CopyValue(OriginalPtr, NewPtr);
					if (Copy.bNeedDestruct)
						Copy.Type.DestructValue(OriginalPtr);
				}
			}
		}
	}

	// Clean up the temporary CDO we created
	CDONoDefaults->MarkPendingKill();
}

void FAngelscriptClassGenerator::SoftReloadFunction(UFunction* Function)
{
	auto* ASFunction = Cast<UASFunction>(Function);
	if (ASFunction == nullptr)
		return;

	for (int32 i = 0, Num = ASFunction->Arguments.Num(); i < Num; ++i)
		SoftReloadType(ASFunction->Arguments[i].Type);
	
	SoftReloadType(ASFunction->ReturnArgument.Type);
}

void FAngelscriptClassGenerator::SoftReloadType(FAngelscriptTypeUsage& Usage)
{
	if (Usage.ScriptClass != nullptr)
	{
		asITypeInfo** NewType = UpdatedScriptTypeMap.Find(Usage.ScriptClass);
		if (NewType != nullptr)
			Usage.ScriptClass = *NewType;
	}

	for (auto& SubType : Usage.SubTypes)
	{
		SoftReloadType(SubType);
	}
}

void FAngelscriptClassGenerator::DestructScriptObject(class asCScriptObject* ScriptObject, UASClass* NewClass, class asCObjectType* OldObjectType)
{
	// Pretend-destroy old object
	if (OldObjectType != nullptr)
		ScriptObject->CallDestructor(OldObjectType);

	auto* NewObjectType = (asCObjectType*)NewClass->ScriptTypePtr;
	if (NewObjectType == nullptr)
		return;

	// Zero out the memory used for the script object, we don't want to have trash data in here still
	UObject* Object = FAngelscriptManager::AngelscriptToUObject(ScriptObject);
	UASClass* ASClass = UASClass::GetFirstASClass(Object);
	FMemory::Memzero((void*)((SIZE_T)Object + ASClass->ScriptPropertyOffset),
		ASClass->GetPropertiesSize() - ASClass->ScriptPropertyOffset);
}

void FAngelscriptClassGenerator::ReinitializeScriptObject(class asCScriptObject* ScriptObject, UASClass* NewClass, class asCObjectType* OldObjectType)
{
	auto* NewObjectType = (asCObjectType*)NewClass->ScriptTypePtr;
	if (NewObjectType == nullptr)
		return;

	((UObject*)ScriptObject)->ClearFlags(RF_SkipRuntimeConstruct);

	// Construct the C++ part of the angelscript scriptobject
	new(ScriptObject) asCScriptObject(NewObjectType);

	if (NewObjectType->beh.construct != 0)
	{
		// Call the angelscript constructor of the scriptobject
		auto& Manager = FAngelscriptManager::Get();
		FAngelscriptContext Context((UObject*)ScriptObject);
		Context->Prepare(Manager.Engine->GetFunctionById(NewObjectType->beh.construct));
		Context->SetObject(ScriptObject);
		Context->Execute();
	}
	else
	{
		ensureMsgf(false, TEXT("Angelscript implemented class does not have a constructor with no arguments. This will crash soon."));
	}
}

void FAngelscriptClassGenerator::DetectAngelscriptReferences(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	UASClass* Class = (UASClass*)ClassDesc->Class;
	asITypeInfo* ScriptType = (asITypeInfo*)Class->ScriptTypePtr;
	if (ScriptType == nullptr)
		return;

	// Pop the End-Of-Stream token from the end of the class' existing stream
	Class->ReferenceTokenStream.PopEOS();

	for (int32 i = 0, PropertyCount = ScriptType->GetPropertyCount(); i < PropertyCount; ++i)
	{
		const char* Name;
		int PropertyOffset;
		int TypeId;

		ScriptType->GetProperty(i, &Name, &TypeId, nullptr, nullptr, &PropertyOffset);

		// Our super class will have dealt with inherited properties
		if (ScriptType->IsPropertyInherited(i))
			continue;

		bool bAddedAsUnrealProperty = false;
		FAngelscriptTypeUsage PropertyType;

		auto PropDesc = ClassDesc->GetProperty(ANSI_TO_TCHAR(Name));
		if (PropDesc.IsValid())
		{
			PropertyType = PropDesc->PropertyType;
			bAddedAsUnrealProperty = PropDesc->bHasUProperty;
		}
		else
		{
			PropertyType = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
		}

		if (!bAddedAsUnrealProperty)
		{
			if(PropertyType.HasReferences())
				PropertyType.EmitReferenceInfo(Class, PropertyOffset);
		}
	}

	// Re-add reference token end of stream
	Class->EmitObjectReference(0, NAME_None, GCRT_EndOfStream);
	Class->ReferenceTokenStream.Shrink();
}

void FAngelscriptClassGenerator::CreateDebugValuePrototype(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	UASClass* Class = (UASClass*)ClassDesc->Class;
	asITypeInfo* ScriptType = (asITypeInfo*)Class->ScriptTypePtr;
	if (ScriptType == nullptr)
		return;

	int32 CodeClassSize = 0;
	if (ClassDesc->CodeSuperClass != nullptr)
		CodeClassSize = ClassDesc->CodeSuperClass->GetPropertiesSize();

	Class->DebugValues.Reset();

	for (int32 i = 0, PropertyCount = ScriptType->GetPropertyCount(); i < PropertyCount; ++i)
	{
		const char* Name;
		int PropertyOffset;
		int TypeId;

		ScriptType->GetProperty(i, &Name, &TypeId, nullptr, nullptr, &PropertyOffset);

		// Don't need to create debug values for code properties
		if (PropertyOffset < CodeClassSize)
			continue;

		FAngelscriptTypeUsage PropertyType = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
		FASDebugValue* Value = PropertyType.CreateDebugValue(Class->DebugValues, PropertyOffset);
		if (Value != nullptr)
			Value->Name = FName(ANSI_TO_TCHAR(Name));
	}
}

void FAngelscriptClassGenerator::SetScriptStaticClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc, UClass* Class)
{
	if (ClassDesc->ScriptType == nullptr)
		return; // Statics classes don't exist in angelscript

	// AngelscriptPreprocessor added a global UClass variable in script
	// that it expects us to fill in with the class we generate,
	// this way, ::StaticClass() works on script classes.
	asIScriptModule* ScriptModule = ClassDesc->ScriptType->GetModule();

	int VarIndex = ScriptModule->GetGlobalVarIndexByName(TCHAR_TO_ANSI(*ClassDesc->StaticClassGlobalVariableName));
	if (VarIndex == -1)
	{
		ensure(false);
		return;
	}

	void* VarAddr = ScriptModule->GetAddressOfGlobalVar(VarIndex);
	if (VarAddr == nullptr)
	{
		ensure(false);
		return;
	}

	*(UClass**)VarAddr = Class;
}

void FAngelscriptClassGenerator::CleanupRemovedClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	UASClass* Class = (UASClass*)ClassDesc->Class;
	if (Class != nullptr)
	{
		Class->ScriptTypePtr = nullptr;
		Class->ConstructFunction = nullptr;
		Class->DefaultsFunction = nullptr;

		for (auto& Elem : Class->GetFunctionMap())
		{
			UASFunction* Function = Cast<UASFunction>(Elem.Value);
			if (Function == nullptr)
				continue;

			Function->ScriptFunction = nullptr;
		}
	}

	UASStruct* Struct = (UASStruct*)ClassDesc->Struct;
	if (Struct != nullptr)
	{
		Struct->ScriptType = nullptr;
		Struct->UpdateScriptType();
	}
}

void FAngelscriptClassGenerator::FinalizeClass(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	UClass* NewClass = ClassDesc->Class;
	if (NewClass == nullptr)
		return;

	NewClass->SetUpRuntimeReplicationData();

	// Actors and components can have some special stuff added to them
	if (NewClass->IsChildOf(AActor::StaticClass()))
		FinalizeActorClass(ModuleData, ClassDesc);
	else if (NewClass->IsChildOf(UActorComponent::StaticClass()))
		FinalizeComponentClass(ClassDesc);
	else
		FinalizeObjectClass(ClassDesc);
}

void FAngelscriptClassGenerator::FinalizeActorClass(FModuleData& ModuleData, TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	// Actors use a special constructor
	ClassDesc->Class->ClassConstructor = &UASClass::StaticActorConstructor;

	// Look for any DefaultComponent properties in the class so we
	// can record them and construct them on the fly.
	for (auto Property : ClassDesc->Properties)
	{
		if (!Property->Meta.Contains(NAME_Actor_DefaultComponent))
			continue;

		UASClass::FDefaultComponent Comp;
		Comp.ComponentClass = Property->PropertyType.GetClass();
		Comp.ComponentName = *Property->PropertyName;
		Comp.VariableOffset = Property->ScriptPropertyOffset;
		Comp.bIsRoot = Property->Meta.Contains(NAME_Actor_RootComponent);

		FString* FoundAttach = Property->Meta.Find(NAME_Actor_Attach);
		if (FoundAttach != nullptr)
			Comp.Attach = **FoundAttach;
		else
			Comp.Attach = NAME_None;

		FString* FoundSocket = Property->Meta.Find(NAME_Actor_AttachSocket);
		if (FoundSocket != nullptr)
			Comp.AttachSocket = **FoundSocket;
		else
			Comp.AttachSocket = NAME_None;

		if (Comp.ComponentClass == nullptr)
		{
			FAngelscriptManager::Get().ScriptCompileError(
				ModuleData.NewModule, Property->LineNumber,
				FString::Printf(TEXT("Property %s::%s was marked as DefaultComponent, but is not a type of component."),
				*ClassDesc->ClassName, *Property->PropertyName), false);
			continue;
		}

		if (Comp.ComponentClass->HasAnyClassFlags(CLASS_Abstract))
		{
			FAngelscriptManager::Get().ScriptCompileError(
				ModuleData.NewModule, Property->LineNumber,
				FString::Printf(TEXT("Property %s::%s was marked as DefaultComponent, but the component class is abstract and cannot be added."),
				*ClassDesc->ClassName, *Property->PropertyName), false);
			continue;
		}

		if (Comp.Attach != NAME_None && !Comp.ComponentClass->IsChildOf(USceneComponent::StaticClass()))
		{
			FAngelscriptManager::Get().ScriptCompileError(
				ModuleData.NewModule, Property->LineNumber,
				FString::Printf(TEXT("Property %s::%s has a component attach set, but is not a type of scene component."),
				*ClassDesc->ClassName, *Property->PropertyName));
		}

		if (Comp.bIsRoot && !Comp.ComponentClass->IsChildOf(USceneComponent::StaticClass()))
		{
			FAngelscriptManager::Get().ScriptCompileError(
				ModuleData.NewModule, Property->LineNumber,
				FString::Printf(TEXT("Property %s::%s has RootComponent set, but is not a type of scene component."),
				*ClassDesc->ClassName, *Property->PropertyName));
		}

		((UASClass*)ClassDesc->Class)->DefaultComponents.Add(Comp);
		ClassDesc->Class->ClassFlags |= CLASS_HasInstancedReference;
	}
}

static const FName NAME_Component_Spawnable("BlueprintSpawnableComponent");
void FAngelscriptClassGenerator::FinalizeComponentClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	// Components use a special constructor
	ClassDesc->Class->ClassConstructor = &UASClass::StaticComponentConstructor;
	
#if WITH_EDITOR
	// All components are blueprint spawnable
	if(ClassDesc->bPlaceable)
		ClassDesc->Class->SetMetaData(NAME_Component_Spawnable, TEXT(""));
#endif
}

void FAngelscriptClassGenerator::FinalizeObjectClass(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	// Objects use a generic static constructor
	ClassDesc->Class->ClassConstructor = &UASClass::StaticObjectConstructor;
}

void FAngelscriptClassGenerator::InitDefaultObject(FModuleData& ModuleData, FClassData& ClassData)
{
	auto ClassDesc = ClassData.NewClass;
	UClass* NewClass = ClassDesc->Class;
	if (NewClass == nullptr)
		return;

	// Actors and components can have some special stuff added to them
	if (NewClass->IsChildOf(AActor::StaticClass()))
		InitDefaultActorObject(ModuleData, ClassDesc);
	else if (NewClass->IsChildOf(UActorComponent::StaticClass()))
		InitDefaultComponentObject(ClassDesc);

	NewClass->GetDefaultObject(true);
}

void FAngelscriptClassGenerator::InitDefaultActorObject(FModuleData& ModuleData, TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	// Make sure the class knows if it has a tick function or not
	AActor* CDO = ClassDesc->Class->GetDefaultObject<AActor>();

	FTickFunction* TickFunction = &CDO->PrimaryActorTick;
	FTickFunction* ParentTickFunction = &ClassDesc->Class->GetSuperClass()->GetDefaultObject<AActor>()->PrimaryActorTick;
	
	TickFunction->bCanEverTick = ParentTickFunction->bCanEverTick;
	if (!TickFunction->bCanEverTick)
	{
		// If the class has a ReceiveTick or a Tick function, it can tick
		auto TickDesc = ClassDesc->GetMethod(TEXT("Tick"));
		if(!TickDesc.IsValid())
			TickDesc = ClassDesc->GetMethod(TEXT("ReceiveTick"));

		if (TickDesc.IsValid())
		{
			// We can't change PostConstructLinkNext on the tick property, because
			// the tick property is the one from UActorComponent, so changing it
			// will fuck up other classes than the one we're trying to edit.
			// If we ever need more PostConstructLinks here, we need to make sure
			// the tick property is always the last one in the linked list so we don't
			// break anything.
			UProperty* TickProperty = ClassDesc->Class->FindPropertyByName(FName("PrimaryActorTick"));
			if (TickProperty != nullptr
				&& ensure(TickProperty->PostConstructLinkNext == nullptr)
				&& ensure(ClassDesc->Class->PostConstructLink == nullptr))
			{
				ClassDesc->Class->PostConstructLink = TickProperty;
			}

			TickFunction->bCanEverTick = true;
		}
	}

	((UASClass*)ClassDesc->Class)->bCanEverTick = TickFunction->bCanEverTick;
}

void FAngelscriptClassGenerator::InitDefaultComponentObject(TSharedPtr<FAngelscriptClassDesc> ClassDesc)
{
	// Make sure the class knows if it has a tick function or not
	UActorComponent* CDO = ClassDesc->Class->GetDefaultObject<UActorComponent>();

	FTickFunction* TickFunction = &CDO->PrimaryComponentTick;
	FTickFunction* ParentTickFunction = &ClassDesc->Class->GetSuperClass()->GetDefaultObject<UActorComponent>()->PrimaryComponentTick;

	TickFunction->bCanEverTick = ParentTickFunction->bCanEverTick;
	if (!TickFunction->bCanEverTick)
	{
		// If the class has a ReceiveTick or a Tick function, it can tick
		auto TickDesc = ClassDesc->GetMethod(TEXT("Tick"));
		if(!TickDesc.IsValid())
			TickDesc = ClassDesc->GetMethod(TEXT("ReceiveTick"));

		if (TickDesc.IsValid())
		{
			// We can't change PostConstructLinkNext on the tick property, because
			// the tick property is the one from UActorComponent, so changing it
			// will fuck up other classes than the one we're trying to edit.
			// If we ever need more PostConstructLinks here, we need to make sure
			// the tick property is always the last one in the linked list so we don't
			// break anything.
			UProperty* TickProperty = ClassDesc->Class->FindPropertyByName(FName("PrimaryComponentTick"));
			if (TickProperty != nullptr
				&& /*ensure*/(TickProperty->PostConstructLinkNext == nullptr)
				&& /*ensure*/(ClassDesc->Class->PostConstructLink == nullptr))
			{
				ClassDesc->Class->PostConstructLink = TickProperty;
			}

			TickFunction->bCanEverTick = true;
		}
	}

	((UASClass*)ClassDesc->Class)->bCanEverTick = TickFunction->bCanEverTick;
}

bool FAngelscriptClassGenerator::WantsFullReload(TSharedRef<FAngelscriptModuleDesc> Module)
{
	for (auto& ModuleData : Modules)
	{
		if (ModuleData.NewModule == Module)
		{
			return ModuleData.ReloadReq >= EReloadRequirement::FullReloadSuggested;
		}
	}
	return false;
}

bool FAngelscriptClassGenerator::NeedsFullReload(TSharedRef<FAngelscriptModuleDesc> Module)
{
	for (auto& ModuleData : Modules)
	{
		if (ModuleData.NewModule == Module)
		{
			return ModuleData.ReloadReq >= EReloadRequirement::FullReloadRequired;
		}
	}
	return false;
}

void FAngelscriptClassGenerator::UpdateConstructAndDefaultsFunctions(TSharedPtr<FAngelscriptClassDesc> ClassDesc, UASClass* Class)
{
	asCObjectType* ObjType = (asCObjectType*)Class->ScriptTypePtr;
	if (ObjType != nullptr)
	{
		Class->ConstructFunction = ObjType->GetEngine()->GetFunctionById(ObjType->beh.construct);
		Class->DefaultsFunction = ObjType->GetMethodByDecl("void __InitDefaults()", false);

		if (Class->DefaultsFunction != nullptr)
		{
			// If this is the defaults function of any of our parent types, don't list it again so
			// we don't end up calling it twice.
			UASClass* CheckClass = Cast<UASClass>(Class->GetSuperClass());
			bool bIsParentDefaults = false;
			while (CheckClass != nullptr)
			{
				if (CheckClass->DefaultsFunction == Class->DefaultsFunction)
				{
					bIsParentDefaults = true;
					break;
				}
				CheckClass = Cast<UASClass>(CheckClass->GetSuperClass());
			}

			if (bIsParentDefaults)
				Class->DefaultsFunction = nullptr;
		}
	}
	else
	{
		Class->ConstructFunction = nullptr;
		Class->DefaultsFunction = nullptr;
	}
}
