#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptDebugValue.h"

#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/ScriptMacros.h"

struct FEnumType : FAngelscriptType
{
	UEnum* Enum;

	FEnumType(UEnum* InEnum)
		: Enum(InEnum)
	{}

	FString GetAngelscriptTypeName() const override
	{
		if (Enum == nullptr)
		{
			ensure(false); // Should not happen
			return "int";
		}
		return Enum->GetName();
	}

	FString GetAngelscriptTypeName(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Enum != nullptr)
			return Enum->GetName();
		else if (Usage.ScriptClass != nullptr)
			return ANSI_TO_TCHAR(Usage.ScriptClass->GetName());

		ensure(false);
		return TEXT("");
	}

	void* GetData() const override
	{
		return Enum;
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		return Enum != nullptr || Usage.ScriptClass != nullptr;
	}

	bool CanQueryPropertyType() const override
	{
		return false;
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		auto* EnumProp = Cast<UEnumProperty>(Property);
		UEnum* PropertyEnum = nullptr;
		if (EnumProp != nullptr)
		{
			PropertyEnum = EnumProp->Enum;
		}
		else
		{
			auto* ByteProp = Cast<UByteProperty>(Property);
			if (ByteProp != nullptr)
				PropertyEnum = ByteProp->Enum;
		}

		if (PropertyEnum == nullptr)
			return false;

		auto* UsedEnum = Enum != nullptr ? Enum : (UEnum*)Usage.ScriptClass->GetUserData();
		return PropertyEnum == UsedEnum;
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		auto* UsedEnum = Enum != nullptr ? Enum : (UEnum*)Usage.ScriptClass->GetUserData();
		check(UsedEnum);

		// TODO: Arrays of this won't work because of the uint32/uint8 difference between
		// angelscript and unreal.
		auto* EnumProp = NewObject<UEnumProperty>(Params.Outer, Params.PropertyName, RF_Public);
		auto* ByteProp = NewObject<UByteProperty>(EnumProp, TEXT("UnderlyingType"));

		EnumProp->UnderlyingProp = ByteProp;
		EnumProp->Enum = UsedEnum;

		return EnumProp;
	}

	bool CanCopy(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool NeedCopy(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void CopyValue(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		*(uint8*)DestinationPtr = *(uint8*)SourcePtr;
	}

	bool CanCompare(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool IsValueEqual(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		return *(uint8*)DestinationPtr == *(uint8*)SourcePtr;
	}

	bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override { return false; }
	void ConstructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override {}

	bool CanDestruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool NeedDestruct(const FAngelscriptTypeUsage& Usage) const override { return false; }
	void DestructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override {}

	int32 GetValueSize(const FAngelscriptTypeUsage& Usage) const override
	{
		return 1;
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		uint8* ValuePtr = (uint8*)Data.StackPtr;
		if (Usage.bIsReference)
		{
			uint8& ObjRef = Stack.StepCompiledInRef<UEnumProperty, uint8>(ValuePtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<UEnumProperty>(ValuePtr);
			Context->SetArgByte(ArgumentIndex, *ValuePtr);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return !Usage.bIsReference;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		*(uint8*)Destination = (uint8)Context->GetReturnByte();
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		OutValue = InValue;
		if (!OutValue.Contains(TEXT("::")))
		{
			FString EnumName = Enum != nullptr ? Enum->GetName() : ANSI_TO_TCHAR(Usage.ScriptClass->GetName());
			OutValue = FString::Printf(TEXT("%s::%s"), *EnumName, *OutValue);
		}
		return true;
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		OutValue = InValue;
		int32 ScopePos = OutValue.Find(TEXT("::"));
		if (ScopePos != -1)
		{
			OutValue = OutValue.Mid(ScopePos+2);
			OutValue.TrimStartAndEndInline();
		}
		return true;
	}

	int32 GetValueAlignment(const FAngelscriptTypeUsage& Usage) const
	{
		return 1;
	}

	bool CanHashValue(const FAngelscriptTypeUsage& Usage) const
	{
		return true;
	}

	uint32 GetHash(const FAngelscriptTypeUsage& Usage, const void* Address) const
	{
		return GetTypeHash(*(uint8*)Address);
	}

	FASDebugValue* CreateDebugValue(const FAngelscriptTypeUsage& Usage, FDebugValuePrototype& Values, int32 Offset) const override
	{
		if(Usage.bIsReference)
			return Values.Create<TDebug<uint8*>>(Offset);
		else
			return Values.Create<TDebug<uint8>>(Offset);
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		auto* UsedEnum = Enum != nullptr ? Enum : (UEnum*)Usage.ScriptClass->GetUserData();
		int32 EnumValue = 0;

		EnumValue = Usage.ResolvePrimitive<uint8>(Address);
		FString EnumName = UsedEnum->GetNameByValue(EnumValue).ToString();

		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Address = Address;
		Value.Value = FString::Printf(TEXT("%s (%d)"), *EnumName, EnumValue);

		return true;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		if (Enum == nullptr)
			return false;

		int32 EnumSize = 0;
		if (Enum->GetCppForm() == UEnum::ECppForm::EnumClass)
			EnumSize = 1;
		else if (Usage.TypeIndex != 0)
			EnumSize = Usage.TypeIndex;

		if (EnumSize == 0)
			return false;

		OutCppForm.CppGenericType = TEXT("uint8");
		if (EnumSize == 4)
			OutCppForm.OverrideFuncCastType = TEXT("int32");

		return true;
	}
};

static const FName NAME_Enum_BlueprintType("BlueprintType");
static const FName NAME_Enum_NotBlueprintType("NotBlueprintType");
bool ShouldBindEngineType(UEnum* Enum)
{
	if (Enum == nullptr)
		return false;

#if WITH_EDITOR
	if (Enum->GetBoolMetaData(NAME_Enum_NotBlueprintType))
		return false;

	// Apparently not all enums have blueprinttype even if they
	// should be usable by blueprint ??
	/*if (Enum->GetBoolMetaData(NAME_Enum_BlueprintType))
		return true;*/
#endif
	
	return true;
}

FAngelscriptBinds::FBind Bind_Enums((int32)FAngelscriptBinds::EOrder::Early-1, []
{
	// Register each BlueprintType UEnum
	for (UEnum* Enum : TObjectRange<UEnum>())
	{
		if (!ShouldBindEngineType(Enum))
			continue;

		// Angelscript should know the values
		auto EnumBind = FAngelscriptBinds::Enum(Enum->GetName());
		for (int32 Index = 0, Num = Enum->NumEnums(); Index < Num; ++Index)
		{
			FString Name = Enum->GetNameByIndex(Index).ToString();

			int32 ColonPos;
			if (Name.FindLastChar((TCHAR)':', ColonPos))
				Name = Name.RightChop(ColonPos+1);

			EnumBind[Name] = Enum->GetValueByIndex(Index);
		}

		// We need to create a type for it so we can use it
		FAngelscriptType::Register(MakeShared<FEnumType>(Enum));
	}

	// Register a type finder into the type system that
	// can look up an EnumProperty's inner angelscript type.
	FAngelscriptType::RegisterTypeFinder([](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UEnumProperty* EnumProperty = Cast<UEnumProperty>(Property);
		if (EnumProperty != nullptr)
		{
			Usage.Type = FAngelscriptType::GetByData(EnumProperty->Enum);
			if (EnumProperty->GetUnderlyingProperty()->IsA<UByteProperty>())
			{
				Usage.TypeIndex = 1;
				return true;
			}
			else if (EnumProperty->GetUnderlyingProperty()->IsA<UIntProperty>())
			{
				Usage.TypeIndex = 4;
				return true;
			}
			else
			{
				return false;
			}
		}

		UByteProperty* ByteProperty = Cast<UByteProperty>(Property);
		if (ByteProperty != nullptr && ByteProperty->Enum != nullptr)
		{
			Usage.Type = FAngelscriptType::GetByData(ByteProperty->Enum);
			Usage.TypeIndex = 1;
			return true;
		}
		return false;
	});

	// Register a type that handles script enums generically
	auto ScriptEnumType = MakeShared<FEnumType>(nullptr);
	FAngelscriptType::SetScriptEnum(ScriptEnumType);
});