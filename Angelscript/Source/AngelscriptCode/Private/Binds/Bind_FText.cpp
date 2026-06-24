#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Containers/UnrealString.h"
#include "UObject/TextProperty.h"

#include "Helper_CppType.h"
#include "Helper_ToString.h"

struct FTextType : TAngelscriptCppPropertyType<UTextProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FText");
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		FText& NativeValue = Usage.ResolvePrimitive<FText>(Address);

		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Address = Address;
		Value.Value = TEXT("FText: \"") + NativeValue.ToString() + TEXT("\"");

		return true;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}
};

FAngelscriptBinds::FBind Bind_FText(FAngelscriptBinds::EOrder::Early, []
{
	// Register text type
	auto FText_ = FAngelscriptBinds::ValueClass<FText>("FText", FBindFlags());
	FAngelscriptType::Register(MakeShared<FTextType>());

	FText_.Constructor("void f()", [](FText* Address)
	{
		new(Address) FText();
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FText_, "FText");

	FText_.Constructor("void f(const FText& Other)", [](FText* Address, const FText& Other)
	{
		new(Address) FText(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FText_, "FText");

	FText_.Destructor("void f()", [](FText& Str)
	{
		Str.~FText();
	});
	SCRIPT_TRIVIAL_NATIVE_DESTRUCTOR(FText_, "FText");
	
	// Bind operator overloads
	FText_.Method("FText& opAssign(const FText& Other)", METHODPR_TRIVIAL(FText&, FText, operator=, (const FText&)));

	FToStringHelper::Register(TEXT("FText"), [](void* Ptr, FString& Str)
	{
		Str += ((FText*)Ptr)->ToString();
	});
});

FAngelscriptBinds::FBind Bind_FText_Operations(FAngelscriptBinds::EOrder::Late, []
{
	auto FText_ = FAngelscriptBinds::ExistingClass("FText");

	{
		FAngelscriptBinds::FNamespace ns("FText");
		FAngelscriptBinds::BindGlobalFunction("FText FromName(const FName& Val)", FUNC_TRIVIAL(FText::FromName));
		FAngelscriptBinds::BindGlobalFunction("FText FromString(const FString& Val)", FUNCPR_TRIVIAL(FText, FText::FromString, (const FString&)));
	}
});