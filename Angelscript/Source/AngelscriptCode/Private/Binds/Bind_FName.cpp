#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_PODType.h"
#include "Helper_ToString.h"

struct FNameType : TAngelscriptPODPropertyType<UNameProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FName");
	}

	bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }

	void ConstructValue(const FAngelscriptTypeUsage& Usage, void* Address) const override
	{
		new(Address) FName();
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		if (InValue == TEXT("None") || InValue == TEXT("NAME_None"))
		{
			OutValue = TEXT("NAME_None");
			return true;
		}
		else
		{
			OutValue = FString::Printf(TEXT("FName(\"%s\")"), *OutValue);
			return true;
		}
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		OutValue = InValue;
		OutValue.TrimStartAndEndInline();
		if (OutValue == TEXT("None") || OutValue == TEXT("NAME_None"))
		{
			OutValue = TEXT("None");
			return true;
		}

		if (OutValue.RemoveFromStart(TEXT("FName")))
		{
			OutValue.TrimStartAndEndInline();
			OutValue.RemoveFromStart(TEXT("("));
			OutValue.RemoveFromEnd(TEXT(")"));
		}

		OutValue.TrimStartAndEndInline();
		OutValue = OutValue.TrimQuotes();
		return true;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		FName& NativeValue = Usage.ResolvePrimitive<FName>(Address);

		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Address = Address;
		Value.Value = TEXT("n\"") + NativeValue.ToString() + TEXT("\"");

		return true;
	}

	bool GetStringIdentifier(const FAngelscriptTypeUsage& Usage, void* Address, FString& OutString) const override
	{
		if (((FName*)Address)->GetNumber() == 0)
		{
			OutString = ((FName*)Address)->GetPlainNameString();
			return true;
		}
		else
		{
			return false;
		}
	}

	bool FromStringIdentifier(const FAngelscriptTypeUsage& Usage, const FString& InString, void* BufferPtr) const
	{
		new(BufferPtr) FName(*InString);
		return true;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}

	virtual bool IsOrdered(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	virtual int32 CompareOrder(const FAngelscriptTypeUsage& Usage, void* Value, void* OtherValue) const override
	{
		FName& A = Usage.ResolvePrimitive<FName>(Value);
		FName& B = Usage.ResolvePrimitive<FName>(OtherValue);
		return A.Compare(B);
	}
};

static FName SCRIPT_NAME_None(NAME_None);

FAngelscriptBinds::FBind Bind_FName((int32)FAngelscriptBinds::EOrder::Early+1, []
{
	FBindFlags Flags;
	Flags.bPOD = true;
	Flags.ExtraFlags = asOBJ_APP_CLASS_ALLINTS;

	auto FName_ = FAngelscriptBinds::ValueClass<FName>("FName", Flags);
	FAngelscriptType::Register(MakeShared<FNameType>());

	FName_.Constructor("void f()", [](FName* Address)
	{
		new(Address) FName();
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FName_, "FName");

	FName_.Constructor("void f(const FName& Other)", [](FName* Address, const FName& Other)
	{
		new(Address) FName(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FName_, "FName");

	FName_.Constructor("void f(const FString& Other)", [](FName* Address, const FString& Other)
	{
		new(Address) FName(*Other);
	});

	FName_.Method("FName& opAssign(const FName& Other)", METHODPR_TRIVIAL(FName&, FName, operator=, (const FName&)));
	FName_.Method("bool opEquals(const FName& Other) const", METHODPR_TRIVIAL(bool, FName, operator==, (const FName&) const));

	FAngelscriptBinds::BindGlobalVariable("const FName NAME_None", &SCRIPT_NAME_None);

	FToStringHelper::Register(TEXT("FName"), [](void* Ptr, FString& Str)
	{
		Str += ((FName*)Ptr)->ToString();
	});
});
