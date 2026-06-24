#include "Engine/NetSerialization.h"
#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"

#include "Helper_PropertyBind.h"
#include "AngelscriptDocs.h"

#include "UObject/UObjectIterator.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/ScriptMacros.h"

#include "ClassGenerator/ASClass.h"
#include "ClassGenerator/ASStruct.h"

static const FName NAME_Struct_Tooltip("ToolTip");

struct FUStructType : FAngelscriptType
{
	UScriptStruct* Struct = nullptr;
	asITypeInfo* ScriptTypeInfo = nullptr;
	FString StructName;

	FUStructType(UScriptStruct* InStruct, const FString& InStructName)
		: Struct(InStruct), StructName(InStructName)
	{
	}

	bool IsValidType(const FAngelscriptTypeUsage& Usage) const
	{
		return Struct != nullptr || Usage.ScriptClass != nullptr;
	}

	UStruct* GetUnrealStruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return GetStruct(Usage);
	}

	FORCEINLINE UScriptStruct* GetStruct(const FAngelscriptTypeUsage& Usage) const
	{
		if (Struct != nullptr)
			return Struct;
		if (Usage.ScriptClass == nullptr)
			return nullptr;
		return (UScriptStruct*)Usage.ScriptClass->GetUserData();
	}

	FORCEINLINE asITypeInfo* GetScriptType(const FAngelscriptTypeUsage& Usage) const
	{
		if (Usage.ScriptClass != nullptr)
			return Usage.ScriptClass;
		return ScriptTypeInfo;
	}

	FORCEINLINE UScriptStruct::ICppStructOps* GetOps(const FAngelscriptTypeUsage& Usage) const
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		if (UsedStruct == nullptr)
			return nullptr;
		return UsedStruct->GetCppStructOps();
	}

	virtual FString GetAngelscriptTypeName() const override
	{
		ensure(Struct != nullptr);
		return StructName;
	}

	FString GetAngelscriptTypeName(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Struct != nullptr)
			return StructName;
		else if (Usage.ScriptClass != nullptr)
			return ANSI_TO_TCHAR(Usage.ScriptClass->GetName());

		ensure(false);
		return TEXT("");
	}

	virtual void* GetData() const override
	{
		return Struct;
	}

	bool HasReferences(const FAngelscriptTypeUsage& Usage) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);

		// We're a script struct, but we haven't been generated yet.
		//  Let's just assume we have references for now.
		if (UsedStruct == nullptr)
			return true;

		if (UsedStruct->StructFlags & STRUCT_AddStructReferencedObjects)
			return true;

		TArray<const UStructProperty*> EncounteredStructProps;

		UProperty* Property = UsedStruct->PropertyLink;
		while( Property )
		{
			if (Property->ContainsObjectReference(EncounteredStructProps))
				return true;
			Property = Property->PropertyLinkNext;
		}

		return false;
	}

	void EmitReferenceInfo(const FAngelscriptTypeUsage& Usage, class UASClass* Class, SIZE_T AtOffset) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		check(UsedStruct);

		if (!HasReferences(Usage))
			return;

		if (UsedStruct->StructFlags & STRUCT_AddStructReferencedObjects)
		{
			UScriptStruct::ICppStructOps* CppStructOps = UsedStruct->GetCppStructOps();
			check(CppStructOps); // else should not have STRUCT_AddStructReferencedObjects

			Class->EmitObjectReference(AtOffset, NAME_None, GCRT_AddStructReferencedObjects);

			void *FunctionPtr = (void*)CppStructOps->AddStructReferencedObjects();
			Class->ReferenceTokenStream.EmitPointer(FunctionPtr);

			return;
		}

		TArray<const UStructProperty*> EncounteredStructProps;

		UProperty* Property = UsedStruct->PropertyLink;
		while( Property )
		{
			Property->EmitReferenceInfo(*Class, AtOffset, EncounteredStructProps);
			Property = Property->PropertyLinkNext;
		}
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		return IsValidType(Usage);
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);

		auto* StructProp = NewObject<UStructProperty>(Params.Outer, Params.PropertyName, RF_Public);
		StructProp->Struct = UsedStruct;

		return StructProp;
	}

	bool CanQueryPropertyType() const override
	{
		return false;
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		UStructProperty* StructProp = Cast<UStructProperty>(Property);
		if (StructProp == nullptr)
			return false;

		UScriptStruct* UsedStruct = GetStruct(Usage);
		if (UsedStruct == nullptr)
		{
			// Workaround: We don't know our actual type yet, so
			// we compare the script types by name.
			check(Usage.ScriptClass != nullptr);
			FString CheckName = ANSI_TO_TCHAR(Usage.ScriptClass->GetName());
			CheckName.RemoveFromStart(TEXT("F"));

			FString PropClassName = StructProp->Struct->GetName();
			return PropClassName == CheckName;
		}
		else
		{
			if (StructProp->Struct != GetStruct(Usage))
				return false;
			return true;
		}
	}

	bool CanCopy(const FAngelscriptTypeUsage& Usage) const override
	{
		return IsValidType(Usage);
	}

	bool NeedCopy(const FAngelscriptTypeUsage& Usage) const override
	{
		auto* Ops = GetOps(Usage);
		return Ops == nullptr || !Ops->IsPlainOldData();
	}

	void CopyValue(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		return UsedStruct->CopyScriptStruct(DestinationPtr, SourcePtr, 1);
	}

	bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return IsValidType(Usage);
	}

	bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		if (UsedStruct == nullptr)
			return true;

		auto* Ops = GetOps(Usage);
		return !Ops->HasZeroConstructor() || UsedStruct->GetPropertiesSize() > Ops->GetSize();
	}

	void ConstructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		UsedStruct->InitializeStruct(DestinationPtr, 1);
	}

	bool CanDestruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return IsValidType(Usage);
	}

	bool NeedDestruct(const FAngelscriptTypeUsage& Usage) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		if (UsedStruct == nullptr)
			return true;

		return !(UsedStruct->StructFlags & (STRUCT_IsPlainOldData | STRUCT_NoDestructor));
	}

	void DestructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		UsedStruct->DestroyStruct(DestinationPtr, 1);
	}

	int32 GetValueSize(const FAngelscriptTypeUsage& Usage) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		if (UsedStruct == nullptr)
			return Usage.ScriptClass->GetSize();
		return UsedStruct->GetPropertiesSize();
	}

	bool CanCompare(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	bool IsValueEqual(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		return UsedStruct->CompareScriptStruct(SourcePtr, DestinationPtr, 0);
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		uint8* StructMemory = (uint8*)Data.StackPtr;
		UsedStruct->InitializeStruct(StructMemory, 1);

		if (Usage.bIsReference)
		{
			uint8& RefValue = Stack.StepCompiledInRef<UStructProperty, uint8>(StructMemory);
			Context->SetArgAddress(ArgumentIndex, &RefValue);
		}
		else
		{
			Stack.StepCompiledIn<UStructProperty>(StructMemory);
			Context->SetArgObject(ArgumentIndex, StructMemory);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		if (Usage.bIsReference)
		{
			*(void**)Destination = Context->GetReturnAddress();
		}
		else
		{
			void* ReturnedObject = Context->GetReturnObject();
			if (ReturnedObject == nullptr)
				return;

			UScriptStruct* UsedStruct = GetStruct(Usage);
			UsedStruct->CopyScriptStruct(Destination, ReturnedObject, 1);
		}
	}

	int32 GetValueAlignment(const FAngelscriptTypeUsage& Usage) const
	{
		UScriptStruct* UsedStruct = GetStruct(Usage);
		if (UsedStruct != nullptr)
			return UsedStruct->GetMinAlignment();
		if (Usage.ScriptClass != nullptr)
			return Usage.ScriptClass->alignment;

		checkf(false, TEXT("Attempted to request alignment from an angelscript struct type without type information."));
		return 8;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		void* NativeValue = (void*)&Usage.ResolvePrimitive<int>(Address);
		auto* UsedStruct = GetStruct(Usage);

		if (Struct != nullptr)
			Value.Type = Struct->GetStructCPPName();
		else if(Usage.ScriptClass != nullptr)
			Value.Type = Usage.ScriptClass->GetName();

		bool bHasToString = false;

		auto* ScriptType = GetScriptType(Usage);
		if (ScriptType != nullptr)
		{
			auto* Func = ScriptType->GetMethodByDecl("FString ToString() const");
			if (Func != nullptr)
			{
				FAngelscriptContext Context;
				Context->Prepare(Func);
				Context->SetObject(NativeValue);
				Context->Execute();

				Value.Value = *(FString*)Context->GetReturnObject();
				bHasToString = true;
			}
		}

		if(!bHasToString)
			Value.Value = FString::Printf(TEXT("%s{}"), *Value.Type);

		Value.Usage = Usage;
		Value.Address = Address;
		Value.bHasMembers = true;

		return true;
	}

	bool GetDebuggerScope(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerScope& Scope) const override
	{
		void* NativeValue = (void*)&Usage.ResolvePrimitive<int>(Address);

		bool bHasMembers = false;
		auto* UsedStruct = GetStruct(Usage);

		TSet<FString> FoundProperties;

		for (TFieldIterator<UProperty> It(UsedStruct); It; ++It)
		{
			UProperty* Property = *It;
			if (Struct != nullptr && !Property->HasAnyPropertyFlags(CPF_BlueprintVisible | CPF_Edit))
				continue;

			// Can't bind static arrays. SAD!
			if (Property->ArrayDim != 1)
				continue;

			FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!PropUsage.IsValid())
				continue;

			FDebuggerValue DbgValue;
			if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(NativeValue), DbgValue, Property))
			{
				DbgValue.Name = Property->GetName();
				FoundProperties.Add(DbgValue.Name);
				Scope.Values.Add(MoveTemp(DbgValue));
				bHasMembers = true;
			}
		}

		auto* ScriptType = GetScriptType(Usage);
		if (ScriptType != nullptr)
		{
			int32 PropCount = ScriptType->GetPropertyCount();
			for (int32 i = 0; i < PropCount; ++i)
			{
				const char* PropName;
				int32 Offset;
				ScriptType->GetProperty(i, &PropName, nullptr, nullptr, nullptr, &Offset);

				FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(ScriptType, i);

				FDebuggerValue VarValue;
				if (PropUsage.GetDebuggerValue((void*)((SIZE_T)NativeValue + (SIZE_T)Offset), VarValue))
				{
					VarValue.Name = ANSI_TO_TCHAR(PropName);
					if (!FoundProperties.Contains(VarValue.Name))
					{
						Scope.Values.Add(MoveTemp(VarValue));
						FoundProperties.Add(VarValue.Name);
						bHasMembers = true;
					}
				}
			}
		}

		if (ScriptType != nullptr)
		{
			int32 FuncCount = ScriptType->GetMethodCount();
			for (int32 i = 0; i < FuncCount; ++i)
			{
				asIScriptFunction* ScriptFunction = ScriptType->GetMethodByIndex(i);
				if (!ScriptFunction->IsReadOnly())
					continue;
				if (ScriptFunction->GetParamCount() != 0)
					continue;

				FString FuncName = ANSI_TO_TCHAR(ScriptFunction->GetName());
				if (FuncName.StartsWith(TEXT("Get")))
				{
					FString VarName = FuncName.Mid(3);

					FDebuggerValue VarValue;
					if (!FoundProperties.Contains(VarName))
					{
						if (GetDebuggerValueFromFunction(ScriptFunction, NativeValue, VarValue))
						{
							VarValue.Name = VarName;
							Scope.Values.Add(MoveTemp(VarValue));
						}
						FoundProperties.Add(VarName);
					}
				}
			}
		}

		return bHasMembers;
	}

	bool GetDebuggerMember(const FAngelscriptTypeUsage& Usage, void* Address, const FString& Member, struct FDebuggerValue& Value) const override
	{
		void* NativeValue = (void*)&Usage.ResolvePrimitive<int>(Address);
		auto* UsedStruct = GetStruct(Usage);

		for (TFieldIterator<UProperty> It(UsedStruct); It; ++It)
		{
			UProperty* Property = *It;
			if (Struct != nullptr && !Property->HasAnyPropertyFlags(CPF_BlueprintVisible | CPF_Edit))
				continue;

			if (Property->GetName() != Member)
				continue;

			if (Property->ArrayDim != 1)
				continue;

			FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!PropUsage.IsValid())
				continue;

			if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(NativeValue), Value, Property))
				return true;
		}

		auto* ScriptType = GetScriptType(Usage);
		if (ScriptType != nullptr)
		{
			int32 PropCount = ScriptType->GetPropertyCount();
			for (int32 i = 0; i < PropCount; ++i)
			{
				const char* PropName;
				int32 Offset;
				ScriptType->GetProperty(i, &PropName, nullptr, nullptr, nullptr, &Offset);

				FString Name = ANSI_TO_TCHAR(PropName);
				if (Name != Member)
					continue;

				FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
				if (PropUsage.GetDebuggerValue((void*)((SIZE_T)NativeValue + (SIZE_T)Offset), Value))
				{
					Value.Name = Name;
					return true;
				}
			}
		}

		if (ScriptType != nullptr)
		{
			FString FunctionName = TEXT("Get") + Member;
			asIScriptFunction* ScriptFunction = ScriptType->GetMethodByName(TCHAR_TO_ANSI(*FunctionName));
			if (ScriptFunction != nullptr && ScriptFunction->IsReadOnly())
			{
				if (GetDebuggerValueFromFunction(ScriptFunction, NativeValue, Value))
				{
					Value.Name = Member;
					return true;
				}
			}
		}

		return false;
	}
};

static void BindStructBehaviors(FAngelscriptBinds& Binds, const FString& TypeName, UScriptStruct* Struct)
{
	auto* Ops = Struct->GetCppStructOps();

	// Bind constructor
	if (Ops->HasNoopConstructor())
	{
		Binds.Constructor("void f()", [](void* Ptr) {});
	}
	else if (Ops->HasZeroConstructor())
	{
		Binds.Constructor("void f()", [](void* Ptr)
		{
			UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
			FMemory::Memzero(Ptr, Ops->GetSize());
		}, Ops);
	}
	else
	{
		Binds.Constructor("void f()", [](void* Ptr)
		{
			UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
			Ops->Construct(Ptr);
		}, Ops);
	}

	// Bind destructor
	if (Ops->HasDestructor())
	{
		Binds.Destructor("void f()", [](void* Ptr)
		{
			UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
			Ops->Destruct(Ptr);
		}, Ops);
	}
	else
	{
		Binds.Destructor("void f()", [](void* Ptr) {});
	}

	// Bind copy operations
	FString CopyConstructDecl = FString::Printf(TEXT("void f(const %s& Other)"), *TypeName);
	FString AssignDecl = FString::Printf(TEXT("%s& opAssign(const %s& Other)"), *TypeName, *TypeName);
	if (Ops->IsPlainOldData())
	{
		Binds.Constructor(CopyConstructDecl, [](void* Destination, void* Source)
		{
			UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
			FMemory::Memcpy(Destination, Source, Ops->GetSize());
		}, Ops);

		Binds.Method(AssignDecl, [](void* Destination, void* Source) -> void*
		{
			UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
			FMemory::Memcpy(Destination, Source, Ops->GetSize());
			return Destination;
		}, Ops);
	}
	else if (Ops->HasCopy())
	{
		if (Ops->HasNoopConstructor())
		{
			Binds.Constructor(CopyConstructDecl, [](void* Destination, void* Source)
			{
				UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
				Ops->Copy(Destination, Source, 1);
			}, Ops);
		}
		else if (Ops->HasZeroConstructor())
		{
			Binds.Constructor(CopyConstructDecl, [](void* Destination, void* Source)
			{
				UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
				FMemory::Memzero(Destination, Ops->GetSize());
				Ops->Copy(Destination, Source, 1);
			}, Ops);
		}
		else
		{
			Binds.Constructor(CopyConstructDecl, [](void* Destination, void* Source)
			{
				UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
				Ops->Construct(Destination);
				Ops->Copy(Destination, Source, 1);
			}, Ops);
		}

		Binds.Method(AssignDecl, [](void* Destination, void* Source) -> void*
		{
			UScriptStruct::ICppStructOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<UScriptStruct::ICppStructOps>();
			Ops->Copy(Destination, Source, 1);
			return Destination;
		}, Ops);
	}
}

static void BindStructType(const FString& TypeName, UScriptStruct* Struct, FBindFlags& BindFlags)
{
	auto Binds = FAngelscriptBinds::ValueClass(TypeName, Struct, BindFlags);

	// Register angelscript type
	auto Type = MakeShared<FUStructType>(Struct, TypeName);
	Type->ScriptTypeInfo = Binds.GetTypeInfo();
	FAngelscriptType::Register(Type);
}

static void BindStructTypeLookups()
{
	// Script structs should be generically typed
	FAngelscriptType::SetScriptStruct(MakeShared<FUStructType>(nullptr, TEXT("")));

	// Register a type finder into the type system that
	// can look up a StructProperty's inner angelscript type.
	FAngelscriptType::RegisterTypeFinder([](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UStructProperty* StructProperty = Cast<UStructProperty>(Property);
		if (StructProperty == nullptr)
			return false;

		auto Type = FAngelscriptType::GetByData(StructProperty->Struct);
		if (Type.IsValid())
		{
			Usage.Type = Type;
			return true;
		}

		return false;
	});
}

#if AS_USE_BIND_DB
FAngelscriptBinds::FBind Bind_StructDeclarations((int32)FAngelscriptBinds::EOrder::Early + 1, []
{
	for (auto& DBBind : FAngelscriptBindDatabase::Get().Structs)
	{
		UScriptStruct* Struct = FindObject<UScriptStruct>(nullptr, *DBBind.UnrealPath);
		if (Struct == nullptr)
			continue;

		FBindFlags BindFlags;
		if (DBBind.bPassAsInt)
			BindFlags.ExtraFlags |= asOBJ_APP_CLASS_ALLINTS;
		else if (DBBind.bPassAsFloat)
			BindFlags.ExtraFlags |= asOBJ_APP_CLASS_ALLFLOATS;
		else if (DBBind.bPassAsMemory)
			BindFlags.ExtraFlags |= asOBJ_APP_CLASS_PASSMEM;

		DBBind.ResolvedStruct = Struct;
		BindStructType(DBBind.TypeName, Struct, BindFlags);
	}

	BindStructTypeLookups();
});

FAngelscriptBinds::FBind Bind_StructDetails(FAngelscriptBinds::EOrder::Late, []
{
	for (auto& DBBind : FAngelscriptBindDatabase::Get().Structs)
	{
		UScriptStruct* Struct = DBBind.ResolvedStruct;
		if (Struct == nullptr)
			continue;

		auto Type = FAngelscriptType::GetByData(Struct);
		if (!Type.IsValid())
			continue;

		auto Binds = FAngelscriptBinds::ExistingClass(DBBind.TypeName);
		BindStructBehaviors(Binds, DBBind.TypeName, Struct);

		for (auto& DBProp : DBBind.Properties)
		{
			UProperty* Property = Struct->FindPropertyByName(*DBProp.UnrealPath);
			if (Property == nullptr)
				continue;

			if (DBProp.Declaration.Len() != 0)
			{
				Binds.Property(DBProp.Declaration, Property->GetOffset_ForUFunction());
			}
			else
			{
				FAngelscriptTypeUsage Usage = FAngelscriptTypeUsage::FromProperty(Property);
				if (!Usage.IsValid())
					continue;

				FAngelscriptType::FBindParams Params;
				Params.BindClass = &Binds;
				Params.NameOverride = DBProp.UnrealPath;
				Params.bCanRead = DBProp.bCanRead;
				Params.bCanWrite = DBProp.bCanWrite;
				Usage.Type->BindProperty(Usage, Params, Property);
			}
		}
	}
});
#else // if !AS_USE_BIND_DB

static const FName NAME_Meta_PassAsInt("PassAsInt");
static const FName NAME_Meta_PassAsFloat("PassAsFloat");
static const FName NAME_Meta_PassAsMemory("PassAsMemory");

static const FName NAME_STRUCT_BlueprintType("BlueprintType");
static const FName NAME_STRUCT_NotBlueprintType("NotBlueprintType");
bool ShouldBindEngineType(UScriptStruct* Struct)
{
	if (Struct == nullptr)
		return false;

	// Only bind native classes
	if (!(Struct->StructFlags & STRUCT_Native))
		return false;

	// BlueprintType always gets bound
	if (Struct->GetBoolMetaData(NAME_STRUCT_BlueprintType))
		return true;
	if (Struct->GetBoolMetaData(NAME_STRUCT_NotBlueprintType))
		return false;

	// If the class has any BlueprintVisible properties, also bind it
	for (TFieldIterator<UProperty> It(Struct); It; ++It)
	{
		UProperty* Property = *It;
		if (Property->HasAnyPropertyFlags(CPF_BlueprintVisible))
			return true;
		if (Property->HasAnyPropertyFlags(CPF_Edit))
			return true;
		if (Property->HasAnyPropertyFlags(CPF_BlueprintAssignable))
			return true;
	}

	return false;
}

void HardCodeCallingMetaForUnrealStructs();
FAngelscriptBinds::FBind Bind_StructDeclarations((int32)FAngelscriptBinds::EOrder::Early+1, []
{
	HardCodeCallingMetaForUnrealStructs();

	for (UScriptStruct* Struct : TObjectRange<UScriptStruct>())
	{
		if (!ShouldBindEngineType(Struct))
			continue;

		FString TypeName = Struct->GetStructCPPName();

		// Bind into angelscript engine
		FBindFlags BindFlags;
		if (Struct->HasMetaData(NAME_Meta_PassAsInt))
			BindFlags.ExtraFlags |= asOBJ_APP_CLASS_ALLINTS;
		else if (Struct->HasMetaData(NAME_Meta_PassAsFloat))
			BindFlags.ExtraFlags |= asOBJ_APP_CLASS_ALLFLOATS;
		else if (Struct->HasMetaData(NAME_Meta_PassAsMemory))
			BindFlags.ExtraFlags |= asOBJ_APP_CLASS_PASSMEM;

		BindStructType(TypeName, Struct, BindFlags);
	}

	BindStructTypeLookups();
});

FAngelscriptBinds::FBind Bind_StructDetails(FAngelscriptBinds::EOrder::Late, []
{
	for (UScriptStruct* Struct : TObjectRange<UScriptStruct>())
	{
		if (!ShouldBindEngineType(Struct))
			continue;

		auto Type = FAngelscriptType::GetByData(Struct);
		if (!Type.IsValid())
			continue;

		FString TypeName = Type->GetAngelscriptTypeName();
		auto Binds = FAngelscriptBinds::ExistingClass(TypeName);
		auto* Ops = Struct->GetCppStructOps();

		BindStructBehaviors(Binds, TypeName, Struct);

		auto* ScriptType = Binds.GetTypeInfo();
		auto ScriptFlags = ScriptType->GetFlags();

#if WITH_EDITOR
		const FString& Tooltip = Struct->GetMetaData(NAME_Struct_Tooltip);
		if (Tooltip.Len() != 0)
			FAngelscriptDocs::AddUnrealDocumentationForType(ScriptType->GetTypeId(), Tooltip);
#endif

		FAngelscriptStructBind DBBind;
		DBBind.TypeName = TypeName;
		DBBind.UnrealPath = Struct->GetPathName();
		DBBind.bPassAsInt = ScriptFlags & asOBJ_APP_CLASS_ALLINTS;
		DBBind.bPassAsFloat = ScriptFlags & asOBJ_APP_CLASS_ALLFLOATS;
		DBBind.bPassAsMemory = ScriptFlags & asOBJ_APP_CLASS_PASSMEM;

		// Bind actual properties
		for (TFieldIterator<UProperty> It(Struct); It; ++It)
		{
			UProperty* Property = *It;

			FAngelscriptType::FBindParams Params = GetPropertyBindParams(Property);
			Params.BindClass = &Binds;

			if(!Params.bCanRead && !Params.bCanWrite)
				continue;

			// Bind using angelscript type system otherwise
			FAngelscriptTypeUsage Usage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!Usage.IsValid())
				continue;

			if (Usage.Type->BindProperty(Usage, Params, Property))
			{
				// Need to replicate the BindProperty in the database
				FAngelscriptPropertyBind DBProp;
				DBProp.UnrealPath = Property->GetName();
				DBProp.bCanWrite = Params.bCanWrite;
				DBProp.bCanRead = Params.bCanRead;

				if (!Property->HasAnyPropertyFlags(CPF_EditorOnly))
					DBBind.Properties.Add(DBProp);
				continue;
			}

			if (!Params.bCanWrite && !Usage.bIsHandle)
				Usage.bIsConst = true;

#if WITH_EDITOR
			const FString& PropertyTooltip = Property->GetMetaData(NAME_Struct_Tooltip);
			if (PropertyTooltip.Len() != 0)
				FAngelscriptDocs::AddUnrealDocumentationForProperty(ScriptType->GetTypeId(), Property->GetOffset_ForUFunction(), PropertyTooltip);
#endif

			FString Declaration = FString::Printf(TEXT("%s %s"), *Usage.GetAngelscriptDeclaration(), *Property->GetName());
			Binds.Property(Declaration, Property->GetOffset_ForUFunction());

			// Simple declarations can be stored in the database by declaration
			FAngelscriptPropertyBind DBProp;
			DBProp.UnrealPath = Property->GetName();
			DBProp.Declaration = Declaration;
			DBProp.Offset = Property->GetOffset_ForUFunction();

			if (!Property->HasAnyPropertyFlags(CPF_EditorOnly))
				DBBind.Properties.Add(DBProp);
		}

		// TODO: We need some way of determining whether this struct
		// even exists in cooked, but I can't come up with one right now,
		// so we'll just rely on ignoring it in cooked.
		FAngelscriptBindDatabase::Get().Structs.Add(DBBind);
	}
});

void HardCodeCallingMetaForUnrealStructs()
{
	auto PassAsFloat = [](const TCHAR* Path)
	{
		auto* Struct = FindObject<UStruct>(nullptr, Path);
		if (ensure(Struct))
			Struct->SetMetaData(NAME_Meta_PassAsFloat, TEXT(""));
	};

	auto PassAsInt = [](const TCHAR* Path)
	{
		auto* Struct = FindObject<UStruct>(nullptr, Path);
		if (ensure(Struct))
			Struct->SetMetaData(NAME_Meta_PassAsInt, TEXT(""));
	};

	auto PassAsMemory = [](const TCHAR* Path)
	{
		auto* Struct = FindObject<UStruct>(nullptr, Path);
		if (ensure(Struct))
			Struct->SetMetaData(NAME_Meta_PassAsMemory, TEXT(""));
	};


	PassAsInt(TEXT("/Script/GameplayTags.GameplayTag"));
	PassAsInt(TEXT("/Script/Engine.SourceEffectChainEntry"));
	PassAsInt(TEXT("/Script/Engine.TimerHandle"));
	PassAsInt(TEXT("/Script/UMG.SlateChildSize"));
	PassAsInt(TEXT("/Script/MeshDescription.PolygonID"));
	PassAsInt(TEXT("/Script/MeshDescription.EdgeID"));
	PassAsInt(TEXT("/Script/MeshDescription.VertexID"));
	PassAsInt(TEXT("/Script/MeshDescription.PolygonGroupID"));
	PassAsInt(TEXT("/Script/MeshDescription.VertexInstanceID"));
	PassAsInt(TEXT("/Script/MeshDescription.MeshTriangle"));
	PassAsInt(TEXT("/Script/Paper2D.PaperTileInfo"));
	PassAsInt(TEXT("/Script/AugmentedReality.ARVideoFormat"));

	PassAsFloat(TEXT("/Script/Slate.Anchors"));
	PassAsFloat(TEXT("/Script/SlateCore.Margin"));

	PassAsMemory(TEXT("/Script/MovieSceneCapture.FrameMetrics"));
}
#endif // AS_USE_BIND_DB