#include "Engine/Engine.h"

#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/ObjectRedirector.h"

#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptBinds.h"

#include "ClassGenerator/ASClass.h"

#include "Helper_ToString.h"

/**
 * Binds default methods that all UObjects have
 */
FAngelscriptBinds::FBind Bind_UObject_Base((int32)FAngelscriptBinds::EOrder::Late-1, []
{
	auto UObject_ = FAngelscriptBinds::ExistingClass("UObject");
	UObject_.Method("void AddToRoot()", METHOD_TRIVIAL(UObject, AddToRoot));
	UObject_.Method("void RemoveFromRoot()", METHOD_TRIVIAL(UObject, RemoveFromRoot));
	UObject_.Method("bool GetIsRooted() const", METHOD_TRIVIAL(UObject, IsRooted));
	UObject_.Method("bool IsTransient() const", [](UObject* Object) { return Object->HasAnyFlags(RF_Transient); });

	//UObject_.Property("FName FName", &UObject::NamePrivate);
	UObject_.Property("UClass Class", &UObject::ClassPrivate);
	UObject_.Property("UObject Outer", &UObject::OuterPrivate);
	UObject_.Method("UPackage GetOutermost() const", METHOD_TRIVIAL(UObject, GetOutermost));
	UObject_.Method("UWorld GetWorld() const", METHOD_TRIVIAL(UObject, GetWorld));

	UObject_.Method("FString GetName() const", METHODPR_TRIVIAL(FString, UObject, GetName, () const));
	UObject_.Method("FString GetFullName(UObject StopOuter = nullptr) const", METHODPR_TRIVIAL(FString, UObject, GetFullName, (const UObject*) const));
	UObject_.Method("FString GetPathName(UObject StopOuter = nullptr) const", METHODPR_TRIVIAL(FString, UObject, GetPathName, (const UObject*) const));

	UObject_.Method("bool IsA(UClass Class) const", METHODPR_TRIVIAL(bool, UObject, IsA, (const UClass*) const));

	// Save config property changes to ini files
	UObject_.Method("void SaveConfig()", [](UObject* Object)
	{
		Object->SaveConfig();
	});

	// Ability to copy all properties from a different object
	UObject_.Method("void CopyScriptPropertiesFrom(UObject OtherObject)",
	[](UObject* Object, UObject* OtherObject)
	{
		*(asIScriptObject*)Object = *(asIScriptObject*)OtherObject;
	});

	// Down-casting is handled generically so we don't have to register a gajillion different functions
	UObject_.Method("void opCast(?&out)",
	[](UObject* Object, void* OutAddress, int TypeId)
	{
		// Can't cast if it's not a handle, need to store somewhere
		if (!(TypeId & asTYPEID_OBJHANDLE))
			return;

		auto& Manager = FAngelscriptManager::Get();
		asITypeInfo* ScriptType = Manager.Engine->GetTypeInfoById(TypeId);

		// Structs cannot be cast to uobjects
		if (ScriptType->GetFlags() & asOBJ_VALUE)
			return;

		check(ScriptType != nullptr);

		UClass* AssociatedClass = (UClass*)ScriptType->GetUserData();

		check(AssociatedClass != nullptr);

		// The cast is valid if the script type we're casting to
		// has a UClass associated with it that is one of the
		// parent classes of our UObject.
		bool bCastIsValid = false;
		if (Object->IsA(AssociatedClass))
			bCastIsValid = true;

		if (bCastIsValid)
		{
			*(UObject**)OutAddress = Object;
		}
	});
	SCRIPT_TRIVIAL_NATIVE_UOBJECT_CAST(UObject_, TEXT("?"), false);

	FToStringHelper::Register(TEXT("UObject"), [](void* Ptr, FString& Str)
	{
		UObject* Object = (UObject*)Ptr;
		if(Object == nullptr)
			Str += TEXT("{ nullptr }");
		else
			Str += FString::Printf(TEXT("{ %s (%s) at 0x%x }"),
				*Object->GetName(), *Object->GetClass()->GetName(), Object);
	}, /*bImplicitConversion = */false, /*bIsHandleType = */true);
});

/**
 * Binds default methods that all UClasses have
 */
FAngelscriptBinds::FBind Bind_UClass_Base((int32)FAngelscriptBinds::EOrder::Late-1, []
{
	auto UClass_ = FAngelscriptBinds::ExistingClass("UClass");
	UClass_.Method("UObject GetDefaultObject() const", [](UClass* Class)
	{
		return Class->GetDefaultObject();
	});

	UClass_.Method("bool IsChildOf(UClass Other) const", METHODPR_TRIVIAL(bool, UClass, IsChildOf, (const UStruct*) const));

	{
		FAngelscriptBinds::FNamespace ns("UClass");
		FAngelscriptBinds::BindGlobalFunction("TArray<UClass> GetAllSubclassesOf(UClass Class)",
		[](UClass* ParentClass) -> TArray<UClass*>
		{
			TArray<UClass*> Subclasses;
			if (ParentClass == nullptr)
				return Subclasses;

			for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
			{
				UClass* Class = *ClassIt;
				if (!ensure(Class))
					continue;
				if (Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Abstract))
					continue;

				if (!Class->IsChildOf(ParentClass))
					continue;

				Subclasses.Add(Class);
			}

			return Subclasses;
		});
	}
});

static UObject* GetASConstructionScriptObject()
{
	auto* Context = asGetActiveContext();
	if (Context == nullptr)
		return nullptr;

	int32 StackDepth = Context->GetCallstackSize();
	for (int32 Frame = 0; Frame < StackDepth; ++Frame)
	{
		int ThisType = Context->GetThisTypeId(Frame);
		if (ThisType == 0)
			continue;

		auto* TypeInfo = Context->GetEngine()->GetTypeInfoById(ThisType);
		if (TypeInfo == nullptr)
			continue;

		const bool bIsScriptObject = (TypeInfo->GetFlags() & asOBJ_SCRIPT_OBJECT) != 0;
		const bool bIsRefObject = (TypeInfo->GetFlags() & asOBJ_REF) != 0;

		if (!bIsScriptObject || !bIsRefObject)
			continue;

		UObject* ThisObj = (UObject*)Context->GetThisPointer(Frame);
		if (ThisObj == nullptr)
			continue;

		// Check for functions being construct or defaults
		asIScriptFunction* Func = Context->GetFunction(Frame);
		UClass* CheckClass = ThisObj->GetClass();
		while (CheckClass != nullptr)
		{
			UASClass* ASClass = Cast<UASClass>(CheckClass);
			if (ASClass != nullptr)
			{
				if (ASClass->ConstructFunction == Func)
					return ThisObj;
				if (ASClass->DefaultsFunction == Func)
					return ThisObj;
			}

			CheckClass = CheckClass->GetSuperClass();
		}

		// Check for actors running construction scripts
		AActor* Actor = Cast<AActor>(ThisObj);
		if (Actor != nullptr)
		{
			if (Actor->IsRunningUserConstructionScript())
				return Actor;
		}
	}

	return nullptr;
}

static bool IsPlayingPIE()
{
#if WITH_EDITOR
	if (GEngine == nullptr)
		return false;
	for (auto& WorldContext : GEngine->GetWorldContexts())
	{
		if (WorldContext.WorldType == EWorldType::PIE)
			return true;
	}
#endif
	return false;
}

/**
 * Bind global operations manipulating or finding UObjects.
 */
FAngelscriptBinds::FBind Bind_UObject_Operations((int32)FAngelscriptBinds::EOrder::Late-1, []
{
	FAngelscriptBinds::BindGlobalFunction("UPackage GetTransientPackage()", FUNC_TRIVIAL(GetTransientPackage));
	FAngelscriptBinds::BindGlobalFunction("UPackage GetAngelscriptPackage()", []() {
		return FAngelscriptManager::GetPackage();
	});

	FAngelscriptBinds::BindGlobalFunction(
	  "UObject NewObject(UObject Outer, UClass Class, FName Name = NAME_None, bool bTransient = false)",
	[](UObject* Outer, UClass* Class, FName Name, bool bTransient) -> UObject*
	{
		if (Class == nullptr)
		{
			FAngelscriptManager::Throw("Class was nullptr.");
			return nullptr;
		}

		if (Outer == nullptr)
		{
			Outer = GetTransientPackage();
			bTransient = true;
		}

		EObjectFlags Flags = RF_NoFlags;
		if (bTransient)
			Flags |= RF_Transient;

		return NewObject<UObject>(Outer, Class, Name, Flags);
	});

	FAngelscriptBinds::BindGlobalFunction(
  	  "UObject FindObject(const FString& Name)",
	[](const FString& Name) -> UObject*
	{
		return FindObject<UObject>(nullptr, *Name);
	});

	FAngelscriptBinds::BindGlobalFunction(
	  "UObject FindObject(UObject Outer, const FString& Name)",
	[](UObject* Outer, const FString& Name) -> UObject*
	{
		return FindObject<UObject>(Outer, *Name);
	});

	FAngelscriptBinds::BindGlobalFunction(
	  "UObject GetCDOForCurrentModule()",
	[]() -> UObject*
	{
		asIScriptContext* Context = asGetActiveContext();
		if (!Context)
		{
			FAngelscriptManager::Throw("Context was nullptr.");
			return nullptr;
		}

		asIScriptFunction* Function = Context->GetFunction(0);
		if (!Function)
		{
			FAngelscriptManager::Throw("Function was nullptr.");
			return nullptr;
		}

		asIScriptModule* Module = Function->GetModule();
		if (!Module)
		{
			FAngelscriptManager::Throw("Module was nullptr.");
			return nullptr;
		}

		auto* CDO = FAngelscriptManager::Get().GetCDOForCurrentModule(Module);
		check(CDO);
		return CDO;
	});

	auto AssetRef = FAngelscriptBinds::ReferenceClass("Asset");
	AssetRef.Factory("Asset f(const FString& Path)", [](const FString& Path) -> UObject*
	{
#if WITH_EDITOR
		UObject* Asset = nullptr;
		bool bShouldForceLoad = false;

		UObject* ConstructingObject = UASClass::GetConstructingASObject();
		if (ConstructingObject == nullptr)
			ConstructingObject = GetASConstructionScriptObject();

		if (ConstructingObject == nullptr)
		{
			FAngelscriptManager::TraceError("Asset() can only resolve paths within 'default' statements or construction scripts.");
			return nullptr;
		}

		UASClass* ASClass = UASClass::GetFirstASClass(ConstructingObject);

		if (!ConstructingObject->GetClass()->IsChildOf(AActor::StaticClass())
			&& !ConstructingObject->GetClass()->IsChildOf(UActorComponent::StaticClass()))
		{
			FAngelscriptManager::TraceError("Asset() can only resolve paths on actor or component classes.");
			return nullptr;
		}

		// Force load in editor, but not in PIE
		bShouldForceLoad = !IsPlayingPIE() || IsInAsyncLoadingThread();

		bool bMissingIsError = true;
		bool bMissingIsThrow = IsPlayingPIE();

		const bool bIsCooking = IsRunningCommandlet();
		if (bIsCooking)
		{
			bool bCreatingCDO = false;
			if (ConstructingObject != nullptr)
			{
				const bool bIsCDO = ConstructingObject->HasAnyFlags(RF_ClassDefaultObject);
				const bool bIsArchetype = ConstructingObject->HasAnyFlags(RF_ArchetypeObject);
				const bool bIsASClass = ConstructingObject->GetClass()->bIsScriptClass;
				if (bIsASClass && bIsCDO)
				{
					// CDOs for script classes should not resolve assets during cook
					bCreatingCDO = true;
				}
				else if (bIsASClass && bIsArchetype)
				{
					// Archetypes of components inside CDOs for script actor classes should not resolve during cook
					UObject* OuterObject = ConstructingObject->GetOuter();
					if (OuterObject != nullptr && OuterObject->GetClass()->bIsScriptClass && OuterObject->HasAnyFlags(RF_ClassDefaultObject))
						bCreatingCDO = true;
				}
			}

			if (bCreatingCDO)
				return nullptr;

			if (!FAngelscriptManager::bTestErrors)
				bMissingIsError = false;
		}

		// In PIE, if we're dynamically spawning an object (no force load),
		// and the object we're constructing is not a BP subclass, then this
		// load will fail in cooked, so we should error out now.
		if (!bShouldForceLoad)
		{
			bool bWouldAssetBeLoaded = false;

			// If the level we're in is not yet visible, we're duplicating
			// a level during PIE, which should be fine for loading assets
			ULevel* FoundLevel = nullptr;
			auto* CheckForLevel = ConstructingObject;
			while (CheckForLevel != nullptr)
			{
				FoundLevel = Cast<ULevel>(CheckForLevel);
				if (FoundLevel != nullptr)
					break;
				CheckForLevel = CheckForLevel->GetOuter();
			}

			if (FoundLevel != nullptr && !FoundLevel->bIsVisible)
			{
				bWouldAssetBeLoaded = true;
			}

			// If we have a blueprint class, then the property in the blueprint class would
			// have been set, so the asset would definitely be loaded
			if (auto* BPClass = Cast<UBlueprintGeneratedClass>(ConstructingObject->GetClass()))
			{
				bWouldAssetBeLoaded = true;
			}

			// If we are a being created as a default object that's part of a class that
			// is a blueprint class, then the asset will definitely be loaded
			if (auto* Component = Cast<UActorComponent>(ConstructingObject))
			{
				if (auto* Actor = Component->GetOwner())
				{
					if (!Actor->HasActorBegunPlay())
					{
						if (auto* ActorBPClass = Cast<UBlueprintGeneratedClass>(Actor->GetClass()))
						{
							bWouldAssetBeLoaded = true;
						}
					}
				}
			}

			// If this is part of a hot reload, don't bother checking for loaded
			if (FAngelscriptManager::bIsHotReloading)
				bWouldAssetBeLoaded = true;

			// RF_WasLoaded usually indicates we're being loaded or duplicated
			// from something in the level already, which we should allow
			if (ConstructingObject->HasAnyFlags(RF_WasLoaded))
				bWouldAssetBeLoaded = true;

			if (!bWouldAssetBeLoaded)
			{
				FString Msg = FString::Printf(TEXT("Asset() is only allowed on actors/components placed in the level, or if a blueprint subclass exists. Dynamically spawned script class %s cannot load asset at path '%s'."), *ConstructingObject->GetName(), *Path);
				FAngelscriptManager::Throw(TCHAR_TO_ANSI(*Msg));
				return nullptr;
			}
		}

		// Load or find the asset depending on where we're executing
		if (bShouldForceLoad)
			Asset = LoadObject<UObject>(nullptr, *Path);
		else
			Asset = FindObject<UObject>(nullptr, *Path);

		// Show the appropriate error if the asset is missing
		if (Asset == nullptr)
		{
			if (bMissingIsThrow)
			{
				FString Msg = FString::Printf(TEXT("Could not find default Asset() at path %s while constructing %s."), *Path, *ConstructingObject->GetName());
				FAngelscriptManager::Throw(TCHAR_TO_ANSI(*Msg));
			}
			else if (bMissingIsError)
			{
				if (bShouldForceLoad)
				{
					UE_LOG(Angelscript, Error, TEXT("Could not find default Asset() at path %s while constructing %s."), *Path, *ConstructingObject->GetName());
				}
				else
				{
					UE_LOG(Angelscript, Error, TEXT("Default Asset() at path %s was not loaded when object %s was constructed."), *Path, *ConstructingObject->GetName());
				}
			}
			else
			{
				if (bShouldForceLoad)
				{
					UE_LOG(Angelscript, Warning, TEXT("Could not find default Asset() at path %s while constructing %s."), *Path, *ConstructingObject->GetName());
				}
				else
				{
					UE_LOG(Angelscript, Warning, TEXT("Default Asset() at path %s was not loaded when object %s was constructed."), *Path, *ConstructingObject->GetName());
				}
			}

			return nullptr;
		}

		// Resolve a redirector if we loaded one
		if (auto* Redirector = Cast<UObjectRedirector>(Asset))
			Asset = Redirector->DestinationObject;

		return Asset;
#else
		// Outside the editor we should *never* load anything.
		return nullptr;
#endif
	});

	AssetRef.Method("void opImplCast(?&out)", [](UObject* Object, void* OutAddress, int TypeId)
	{
		// Can't cast if it's not a handle, need to store somewhere
		if (!(TypeId & asTYPEID_OBJHANDLE))
			return;

		auto& Manager = FAngelscriptManager::Get();
		asITypeInfo* ScriptType = Manager.Engine->GetTypeInfoById(TypeId);

		// Structs cannot be cast to uobjects
		if (ScriptType->GetFlags() & asOBJ_VALUE)
			return;

		check(ScriptType != nullptr);

		UClass* AssociatedClass = (UClass*)ScriptType->GetUserData();

		check(AssociatedClass != nullptr);

		// The cast is valid if the script type we're casting to
		// has a UClass associated with it that is one of the
		// parent classes of our UObject.
		bool bCastIsValid = false;
		if (Object->IsA(AssociatedClass))
			bCastIsValid = true;

		if (bCastIsValid)
		{
			*(UObject**)OutAddress = Object;
		}
		else
		{
			FAngelscriptManager::Throw("Asset() is not of the right type for variable.");
		}
	});

});