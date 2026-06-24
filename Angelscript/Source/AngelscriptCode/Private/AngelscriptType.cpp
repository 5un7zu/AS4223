
#include "AngelscriptType.h"
#include "AngelscriptManager.h"

#include "ClassGenerator/ASClass.h"
#include "Binds/Helper_AngelscriptArguments.h"

#include "UObject/UnrealType.h"

#include "AngelscriptInclude.h"

FAngelscriptTypeUsage FAngelscriptTypeUsage::DefaultUsage;

void* FAngelscriptType::TAG_UserData_Delegate = (void*)(SIZE_T*)0x1;
void* FAngelscriptType::TAG_UserData_Multicast_Delegate = (void*)(SIZE_T*)0x2;

FString FAngelscriptType::GetBoundClassName(UClass* Class)
{
	FString Name = Class->GetPrefixCPP();
	Name += Class->GetName();
	return Name;
}

struct FAngelscriptTypeDatabase
{
	TArray<TSharedRef<FAngelscriptType>> RegisteredTypes;
	TMap<FString, TSharedRef<FAngelscriptType>> TypesByAngelscriptName;
	TMap<UClass*, TSharedRef<FAngelscriptType>> TypesByClass;
	TMap<void*, TSharedRef<FAngelscriptType>> TypesByData;

	TArray<FAngelscriptType::FTypeFinder> TypeFinders;
	TArray<TSharedRef<FAngelscriptType>> TypesImplementingProperties;

	static FAngelscriptTypeDatabase& Get()
	{
		static FAngelscriptTypeDatabase Database;
		return Database;
	}
};

const TArray<TSharedRef<FAngelscriptType>>& FAngelscriptType::GetTypes()
{
	auto& Database = FAngelscriptTypeDatabase::Get();
	return Database.RegisteredTypes;
}

void FAngelscriptType::Register(TSharedRef<FAngelscriptType> Type)
{
	auto& Database = FAngelscriptTypeDatabase::Get();
	Database.RegisteredTypes.Add(Type);

	FString AngelscriptName = Type->GetAngelscriptTypeName();
	if (!Database.TypesByAngelscriptName.Contains(AngelscriptName))
	{
		Database.TypesByAngelscriptName.Add(AngelscriptName, Type);
	}
	else
	{
		UE_LOG(Angelscript, Error, TEXT("Angelscript type %s already exists!"), *AngelscriptName);
		ensure(false);
	}

	UClass* Class = Type->GetClass(FAngelscriptTypeUsage::DefaultUsage);
	if (Class != nullptr)
	{
		if (!Database.TypesByClass.Contains(Class))
		{
			Database.TypesByClass.Add(Class, Type);
		}
		else
		{
			UE_LOG(Angelscript, Error, TEXT("Angelscript type %s is bound to UClass %s that already has a binding!"),
				*AngelscriptName, *Class->GetName());
			ensure(false);
		}
	}

	void* Data = Type->GetData();
	if (Data != nullptr)
	{
		if (!Database.TypesByData.Contains(Data))
		{
			Database.TypesByData.Add(Data, Type);
		}
		else
		{
			UE_LOG(Angelscript, Error, TEXT("Angelscript type %s is bound to Data 0x%x that already has a binding!"),
				*AngelscriptName, Data);
			ensure(false);
		}
	}

	if (Type->CanQueryPropertyType())
	{
		Database.TypesImplementingProperties.Add(Type);
	}
}

void FAngelscriptType::RegisterTypeFinder(FTypeFinder Finder)
{
	auto& Database = FAngelscriptTypeDatabase::Get();
	Database.TypeFinders.Add(Finder);
}

TSharedPtr<FAngelscriptType> FAngelscriptType::GetByAngelscriptTypeName(const FString& Name)
{
	auto* Found = FAngelscriptTypeDatabase::Get().TypesByAngelscriptName.Find(Name);
	if (Found == nullptr)
		return nullptr;
	else
		return *Found;
}

TSharedPtr<FAngelscriptType> FAngelscriptType::GetByClass(UClass* ForClass)
{
	auto* Found = FAngelscriptTypeDatabase::Get().TypesByClass.Find(ForClass);
	if (Found == nullptr)
		return nullptr;
	else
		return *Found;
}

TSharedPtr<FAngelscriptType> FAngelscriptType::GetByData(void* ForData)
{
	auto* Found = FAngelscriptTypeDatabase::Get().TypesByData.Find(ForData);
	if (Found == nullptr)
		return nullptr;
	else
		return *Found;
}

TSharedPtr<FAngelscriptType> FAngelscriptType::GetByProperty(UProperty* Property, bool bQueryTypeFinders)
{
	auto& Database = FAngelscriptTypeDatabase::Get();

	// Query any Type Finders that were registered for a type
	if (bQueryTypeFinders)
	{
		FAngelscriptTypeUsage Usage;
		for (auto& Finder : Database.TypeFinders)
		{
			if (Finder(Property, Usage))
				return Usage.Type;
		}
	}

	// Type finders didn't result in anything, query the list of
	// types that implement properties.
	for (auto& CheckType : Database.TypesImplementingProperties)
	{
		if (CheckType->ImplementsProperty(FAngelscriptTypeUsage::DefaultUsage, Property))
			return CheckType;
	}

	// No implementing type found
	return nullptr;
}

FString FAngelscriptType::GetAngelscriptDeclaration(const FAngelscriptTypeUsage& Usage) const
{
	FString Decl = GetAngelscriptTypeName(Usage);
	if (Usage.SubTypes.Num() != 0)
	{
		Decl += TEXT("<");
		for(int32 i = 0, Num = Usage.SubTypes.Num(); i < Num; ++i)
		{
			if (i != 0)
				Decl += TEXT(", ");
			Decl += Usage.SubTypes[i].GetAngelscriptDeclaration();
		}
		Decl += TEXT(">");
	}
	return Decl;
}

FString FAngelscriptTypeUsage::GetAngelscriptDeclaration() const
{
	if (!Type.IsValid())
		return TEXT("void");

	FString Decl;
	if (bIsConst)
		Decl += TEXT("const ");
	Decl += Type->GetAngelscriptDeclaration(*this);
	if (bIsReference)
		Decl += TEXT("&");
	return Decl;
}

UClass* FAngelscriptTypeUsage::GetClass() const
{
	if (!Type.IsValid())
		return nullptr;

	UClass* Class = Type->GetClass(*this);
	if (Class != nullptr)
		return Class;

	// Might need to look it up from the scriptclass instead
	if (ScriptClass != nullptr)
	{
		if (ScriptClass->GetFlags() & asOBJ_SCRIPT_OBJECT)
		{
			if (ScriptClass->GetFlags() & asOBJ_REF)
			{
				return (UClass*)ScriptClass->GetUserData();
			}
		}
	}

	return nullptr;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromProperty(UProperty* Property)
{
	FAngelscriptTypeUsage Usage;

	// Query any Type Finders that were registered for a type
	auto& Database = FAngelscriptTypeDatabase::Get();
	for (auto& Finder : Database.TypeFinders)
	{
		if (Finder(Property, Usage))
			break;
	}

	if (!Usage.Type.IsValid())
		Usage.Type = FAngelscriptType::GetByProperty(Property, false);

	if (Property->HasAnyPropertyFlags(CPF_ConstParm))
		Usage.bIsConst = true;

	if (Property->HasAnyPropertyFlags(CPF_ReferenceParm))
		Usage.bIsReference = true;

	if (Property->HasAnyPropertyFlags(CPF_ImplementationConstRef))
	{
		Usage.bIsReference = true;
		Usage.bIsConst = true;
	}
	else if (Property->HasAnyPropertyFlags(CPF_ImplementationNonConstRef))
	{
		Usage.bIsReference = true;
		Usage.bIsConst = false;
	}

	// Anything that is a UObject will be a handle to angelscript
	if (Property->IsA<UObjectProperty>())
		Usage.bIsHandle = true;

	return Usage;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromProperty(class asITypeInfo* ScriptType, int32 PropertyIndex)
{
	int TypeId;
	ScriptType->GetProperty(PropertyIndex, nullptr, &TypeId);

	return FAngelscriptTypeUsage::FromTypeId(TypeId);
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromReturn(asIScriptFunction* Function)
{
	asDWORD ReturnFlags;
	int TypeId = Function->GetReturnTypeId(&ReturnFlags);

	auto Type = FAngelscriptTypeUsage::FromTypeId(TypeId);
	Type.bIsReference = (ReturnFlags & asTM_INOUTREF) != 0;
	Type.bIsConst = (ReturnFlags & asTM_CONST) != 0;
	return Type;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromParam(asIScriptFunction* Function, int32 ParamIndex)
{
	int TypeId;
	asDWORD Flags;
	
	// TODO: Default values

	Function->GetParam(ParamIndex, &TypeId, &Flags);

	auto Type = FAngelscriptTypeUsage::FromTypeId(TypeId);
	Type.bIsReference = (Flags & asTM_INOUTREF) != 0;
	Type.bIsConst = (Flags & asTM_CONST) != 0;
	return Type;
}

FAngelscriptTypeUsage FAngelscriptTypeUsage::FromTypeId(int32 TypeId)
{
	FAngelscriptTypeUsage Usage;

	// Look up numerical types
	switch (TypeId & asTYPEID_MASK_SEQNBR)
	{
	case asTYPEID_BOOL: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("bool")); break;
	case asTYPEID_INT8: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("int8")); break;
	case asTYPEID_INT16: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("int16")); break;
	case asTYPEID_INT32: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("int")); break;
	case asTYPEID_INT64: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("int64")); break;
	case asTYPEID_UINT8: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("uint8")); break;
	case asTYPEID_UINT16: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("uint16")); break;
	case asTYPEID_UINT32: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("uint")); break;
	case asTYPEID_UINT64: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("uint64")); break;
	case asTYPEID_FLOAT: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("float")); break;
	case asTYPEID_DOUBLE: Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(TEXT("double")); break;
	}

	// Look up other script types
	if(!Usage.Type.IsValid())
	{
		auto& Manager = FAngelscriptManager::Get();
		asITypeInfo* ScriptType = Manager.Engine->GetTypeInfoById(TypeId);
		if (ScriptType != nullptr)
		{
			// Script objects use a specialized type that isn't in the normal by-name map
			if (ScriptType->GetFlags() & asOBJ_SCRIPT_OBJECT)
			{
				if (ScriptType->GetFlags() & asOBJ_VALUE)
				{
					void* UserData = ScriptType->GetUserData();
					if (UserData == FAngelscriptType::TAG_UserData_Delegate)
					{
						Usage.Type = FAngelscriptType::GetScriptDelegate();
					}
					else if (UserData == FAngelscriptType::TAG_UserData_Multicast_Delegate)
					{
						Usage.Type = FAngelscriptType::GetScriptMulticastDelegate();
					}
					else if (UserData == nullptr)
					{
						Usage.Type = FAngelscriptType::GetScriptStruct();
					}
					else
					{
						UObject* UserObj = (UObject*)UserData;
						UDelegateFunction* DelegateSignature = Cast<UDelegateFunction>(UserObj);
						if (DelegateSignature != nullptr)
						{
							if (DelegateSignature->HasAnyFunctionFlags(FUNC_MulticastDelegate))
								Usage.Type = FAngelscriptType::GetScriptMulticastDelegate();
							else
								Usage.Type = FAngelscriptType::GetScriptDelegate();
						}
						else
						{
							Usage.Type = FAngelscriptType::GetScriptStruct();
						}
					}
				}
				else
					Usage.Type = FAngelscriptType::GetScriptObject();

				Usage.ScriptClass = ScriptType;
				return Usage;
			}

			if (ScriptType->GetFlags() & asOBJ_ENUM)
			{
				if (ScriptType->GetModule() != nullptr)
				{
					// This is a script enum, so we should use our generic script enum type
					Usage.Type = FAngelscriptType::GetScriptEnum();
					Usage.ScriptClass = ScriptType;
					return Usage;
				}
			}

			Usage.Type = FAngelscriptType::GetByAngelscriptTypeName(ANSI_TO_TCHAR(ScriptType->GetName()));

			// Add type usage for template subtypes
			for (int32 i = 0, SubTypeCount = ScriptType->GetSubTypeCount(); i < SubTypeCount; ++i)
			{
				Usage.SubTypes.Add(FAngelscriptTypeUsage::FromTypeId(ScriptType->GetSubTypeId(i)));
				if (!Usage.SubTypes.Last().IsValid())
				{
					Usage.Type = nullptr;
					Usage.SubTypes.Empty();
					break;
				}
			}
		}
	}

	return Usage;
}

bool FAngelscriptTypeUsage::operator==(const FAngelscriptTypeUsage& Other) const
{
	return bIsReference == Other.bIsReference
		&& Type == Other.Type
		&& SubTypes == Other.SubTypes
		&& bIsHandle == Other.bIsHandle
		&& bIsConst == Other.bIsConst;
}

TSharedPtr<FAngelscriptType>& FAngelscriptType::GetScriptObject()
{
	static TSharedPtr<FAngelscriptType> ScriptObjectType;
	return ScriptObjectType;
}

void FAngelscriptType::SetScriptObject(TSharedPtr<FAngelscriptType> Type)
{
	GetScriptObject() = Type;
}

TSharedPtr<FAngelscriptType>& FAngelscriptType::GetScriptStruct()
{
	static TSharedPtr<FAngelscriptType> ScriptStructType;
	return ScriptStructType;
}

void FAngelscriptType::SetScriptStruct(TSharedPtr<FAngelscriptType> Type)
{
	GetScriptStruct() = Type;
}

TSharedPtr<FAngelscriptType>& FAngelscriptType::GetScriptDelegate()
{
	static TSharedPtr<FAngelscriptType> ScriptDelegateType;
	return ScriptDelegateType;
}

void FAngelscriptType::SetScriptDelegate(TSharedPtr<FAngelscriptType> Type)
{
	GetScriptDelegate() = Type;
}

TSharedPtr<FAngelscriptType>& FAngelscriptType::GetScriptMulticastDelegate()
{
	static TSharedPtr<FAngelscriptType> ScriptMulticastDelegateType;
	return ScriptMulticastDelegateType;
}

void FAngelscriptType::SetScriptMulticastDelegate(TSharedPtr<FAngelscriptType> Type)
{
	GetScriptMulticastDelegate() = Type;
}

TSharedPtr<FAngelscriptType>& FAngelscriptType::GetScriptEnum()
{
	static TSharedPtr<FAngelscriptType> ScriptEnumType;
	return ScriptEnumType;
}

void FAngelscriptType::SetScriptEnum(TSharedPtr<FAngelscriptType> Type)
{
	GetScriptEnum() = Type;
}

FString FAngelscriptType::BuildFunctionDeclaration(const FAngelscriptTypeUsage& ReturnType, const FString& FunctionName, const TArray<FAngelscriptTypeUsage>& ArgumentTypes, const TArray<FString>& ArgumentNames, const TArray<FString>& ArgumentDefaults, bool bConstMethod)
{
	// Create the angelscript function declaration
	FString Declaration;
	if (ReturnType.IsValid())
		Declaration = ReturnType.GetAngelscriptDeclaration();
	else
		Declaration = TEXT("void");
	Declaration += TEXT(" ");
	Declaration += FunctionName;
	Declaration += TEXT("(");

	bool bAreDefaultsValid = true;
	int32 LastArgumentWithoutDefault = -1;
	TArray<FString, TInlineAllocator<5>> AngelscriptDefaultValues;
	for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
	{
		bool bValidDefault = false;

		FString& AngelscriptDefaultValue = AngelscriptDefaultValues.Emplace_GetRef();

		// Convert unreal default value to angelscript
		if (ArgumentDefaults.IsValidIndex(i)
			&& ArgumentDefaults[i] != TEXT("-"))
		{
			if (ArgumentTypes[i].DefaultValue_UnrealToAngelscript(ArgumentDefaults[i], AngelscriptDefaultValue))
				bValidDefault = true;
		}
		else
		{
			// Fallback defaults on a per-type basis
			if (ArgumentTypes[i].DefaultValue_AngelscriptFallback(AngelscriptDefaultValue))
				bValidDefault = true;
		}

		// Remember if no default value was available
		if (!bValidDefault)
		{
			LastArgumentWithoutDefault = i;
		}
	}

	bool bFirstArgument = true;
	for(int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
	{
		if (i != 0)
			Declaration += TEXT(",");

		Declaration += ArgumentTypes[i].GetAngelscriptDeclaration();
		Declaration += TEXT(" ");
		Declaration += ArgumentNames[i];

		if (i > LastArgumentWithoutDefault)
		{
			if (AngelscriptDefaultValues.IsValidIndex(i)
				&& AngelscriptDefaultValues[i].Len() > 0)
			{
				Declaration += TEXT(" = ");
				Declaration += AngelscriptDefaultValues[i];
			}
		}
	}

	Declaration += TEXT(")");
	if (bConstMethod)
		Declaration += TEXT(" const");
	return Declaration;
}

bool FAngelscriptType::GetDebuggerValueFromFunction(asIScriptFunction* ScriptFunction, void* Object, FDebuggerValue& OutValue)
{
	if (ScriptFunction->GetParamCount() != 0)
		return false;

	FAngelscriptTypeUsage ReturnValue = FAngelscriptTypeUsage::FromReturn(ScriptFunction);
	if (ReturnValue.IsValid() && ReturnValue.CanCopy())
	{
		FDebuggerValue TempValue;
		void* ValueAddress = TempValue.AllocateLiteral(ReturnValue);

		if (ReturnValue.NeedConstruct())
			ReturnValue.ConstructValue(ValueAddress);
		else
			FMemory::Memzero(ValueAddress, ReturnValue.GetValueSize());

		{
			FAngelscriptContext Context;
			Context->Prepare(ScriptFunction);
			Context->SetObject(Object);
			Context->Execute();

			if (ReturnValue.bIsReference)
			{
				void* ValueRef;
				ReturnValue.GetReturnValue(Context, &ValueRef);
				ReturnValue.CopyValue(ValueRef, ValueAddress);

				ReturnValue.bIsReference = false;
			}
			else
			{
				ReturnValue.GetReturnValue(Context, ValueAddress);
			}
		}

		bool bHadValue = false;
		if (ReturnValue.GetDebuggerValue(ValueAddress, TempValue))
		{
			bHadValue = true;
		}

		if (bHadValue)
			OutValue = MoveTemp(TempValue);
		return bHadValue;
	}

	return false;
}

