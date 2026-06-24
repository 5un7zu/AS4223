#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Containers/UnrealString.h"

#include "Helper_CppType.h"
#include "Helper_ToString.h"

struct FStringType : TAngelscriptCppPropertyType<UStrProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FString");
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		OutValue = FString::Printf(TEXT("\"%s\""), *OutValue);
		return true;
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		OutValue = InValue.TrimQuotes();
		return true;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		FString& NativeValue = Usage.ResolvePrimitive<FString>(Address);

		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Address = Address;
		Value.Value = TEXT("\"") + NativeValue + TEXT("\"");

		return true;
	}

	bool GetStringIdentifier(const FAngelscriptTypeUsage& Usage, void* Address, FString& OutString) const override
	{
		OutString = *(FString*)Address;
		return true;
	}

	bool FromStringIdentifier(const FAngelscriptTypeUsage& Usage, const FString& InString, void* BufferPtr) const
	{
		new(BufferPtr) FString(InString);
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
		FString& A = Usage.ResolvePrimitive<FString>(Value);
		FString& B = Usage.ResolvePrimitive<FString>(OtherValue);
		return A.Compare(B);
	}
};

FAngelscriptBinds::FBind Bind_FString(FAngelscriptBinds::EOrder::Early, []
{
	// Register string type
	auto FString_ = FAngelscriptBinds::ValueClass<FString>("FString", FBindFlags());
	FAngelscriptType::Register(MakeShared<FStringType>());

	FString_.Constructor("void f()", [](FString* Address)
	{
		new(Address) FString();
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FString_, "FString");

	FString_.Constructor("void f(const FString& Other)", [](FString* Address, const FString& Other)
	{
		new(Address) FString(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FString_, "FString");

	FString_.Destructor("void f()", [](FString& Str)
	{
		Str.~FString();
	});
	SCRIPT_TRIVIAL_NATIVE_DESTRUCTOR(FString_, "FString");
	
	// Bind operator overloads
	FString_.Method("FString& opAssign(const FString& Other)", METHODPR_TRIVIAL(FString&, FString, operator=, (const FString&)));
	FString_.Method("FString& opAddAssign(const FString& Other)", METHODPR_TRIVIAL(FString&, FString, operator+=, (const FString&)));
	FString_.Method("bool opEquals(const FString& Other) const", [](const FString& Left, const FString& Right) -> bool
	{
		return Left == Right;
	});
	FString_.Method("FString opAdd(const FString& Other) const", [](const FString& Left, const FString& Right)
	{
		return Left + Right;
	});

	FString_.Method("int16& opIndex(uint Index)", METHODPR_TRIVIAL(TCHAR&, FString, operator[], (int32)));
	FString_.Method("const int16& opIndex(uint Index) const", METHODPR_TRIVIAL(TCHAR&, FString, operator[], (int32)));

	// Manipulation as array
	FString_.Method("void Empty(int Slack = 0)", METHOD_TRIVIAL(FString, Empty));
	FString_.Method("bool IsEmpty() const", METHOD_TRIVIAL(FString, IsEmpty));
	FString_.Method("void Reset(int NewReservedSize = 0)", METHOD_TRIVIAL(FString, Reset));
	FString_.Method("void Reserve(int Count)", METHOD_TRIVIAL(FString, Reserve));
	FString_.Method("void Shrink()", METHOD_TRIVIAL(FString, Shrink));
	FString_.Method("void IsValidIndex(int Index) const", METHOD_TRIVIAL(FString, IsValidIndex));

	// Handling as string
	FString_.Method("int Len() const", METHOD_TRIVIAL(FString, Len));
	FString_.Method("bool IsNumeric() const", METHOD_TRIVIAL(FString, IsNumeric));
	FString_.Method("FString Reverse() const", METHOD_TRIVIAL(FString, Reverse));

	// Substring handling
	FString_.Method("bool RemoveFromStart(const FString& Prefix, ESearchCase SearchCase = ESearchCase::IgnoreCase)", METHODPR_TRIVIAL(bool, FString, RemoveFromStart, (const FString&,ESearchCase::Type)));
	FString_.Method("bool RemoveFromEnd(const FString& Suffix, ESearchCase SearchCase = ESearchCase::IgnoreCase)", METHODPR_TRIVIAL(bool, FString, RemoveFromEnd, (const FString&,ESearchCase::Type)));

	FString_.Method("FString Left(int Count)", METHOD_TRIVIAL(FString, Left));
	FString_.Method("FString LeftChop(int Count)", METHOD_TRIVIAL(FString, LeftChop));
	FString_.Method("FString Right(int Count)", METHOD_TRIVIAL(FString, Right));
	FString_.Method("FString RightChop(int Count)", METHOD_TRIVIAL(FString, RightChop));
	FString_.Method("FString Mid(int Start, int Count = -1)", METHOD_TRIVIAL(FString, RightChop));

	FString_.Method("bool Split(const FString& Needle, FString& OutLeft, FString& OutRight, "
		"ESearchCase SearchCase = ESearchCase::IgnoreCase, ESearchDir SearchDir = ESearchDir::FromStart) const",
		METHOD_TRIVIAL(FString, Split));

	FString_.Method("FString Replace(const FString& From, const FString& To, ESearchCase SearchCase = ESearchCase::IgnoreCase) const",
	[](const FString& Str, const FString& From, const FString& To, ESearchCase::Type SearchCase) -> FString
	{
		return Str.Replace(*From, *To, SearchCase);
	});

	// Substring finding
	FString_.Method(
		"int Find(const FString& SubStr, ESearchCase SearchCase = ESearchCase::IgnoreCase, "
		"ESearchDir SearchDir = ESearchDir::FromStart, int StartPosition=-1) const",
		METHODPR_TRIVIAL(int32, FString, Find, (const FString&, ESearchCase::Type, ESearchDir::Type, int32)const));

	FString_.Method(
		"bool Contains(const FString& SubStr, ESearchCase SearchCase = ESearchCase::IgnoreCase, "
		"ESearchDir SearchDir = ESearchDir::FromStart) const",
		METHODPR_TRIVIAL(bool, FString, Contains, (const FString&, ESearchCase::Type, ESearchDir::Type)const));

	FString_.Method("bool FindChar(int16 Char, int& Index) const", METHOD_TRIVIAL(FString, FindChar));
	FString_.Method("bool FindLastChar(int16 Char, int& Index) const", METHOD_TRIVIAL(FString, FindLastChar));

	FString_.Method("bool StartsWith(const FString& SubStr, ESearchCase SearchCase = ESearchCase::IgnoreCase) const",
		METHODPR_TRIVIAL(bool, FString, StartsWith, (const FString&, ESearchCase::Type)const));

	FString_.Method("bool EndsWith(const FString& SubStr, ESearchCase SearchCase = ESearchCase::IgnoreCase) const",
		METHODPR_TRIVIAL(bool, FString, EndsWith, (const FString&, ESearchCase::Type)const));

	FString_.Method("bool MatchesWildcard(const FString& Wildcard, ESearchCase SearchCase = ESearchCase::IgnoreCase) const",
		METHODPR_TRIVIAL(bool, FString, MatchesWildcard, (const FString&, ESearchCase::Type)const));

	// Case handling
	FString_.Method("FString ToUpper() const", [](const FString& Str) -> FString
	{
		return Str.ToUpper();
	});

	FString_.Method("FString ToLower() const", [](const FString& Str) -> FString
	{
		return Str.ToLower();
	});

	// Whitespace handling
	FString_.Method("FString LeftPad(int Count)", METHOD_TRIVIAL(FString, LeftPad));
	FString_.Method("FString RightPad(int Count)", METHOD_TRIVIAL(FString, RightPad));
	FString_.Method("FString TrimQuotes(bool& OutQuotesRemoved)", METHOD_TRIVIAL(FString, TrimQuotes));

	FString_.Method("FString TrimStartAndEnd() const", [](const FString& Str) -> FString
	{
		return Str.TrimStartAndEnd();
	});

	FString_.Method("FString TrimStart() const", [](const FString& Str) -> FString
	{
		return Str.TrimStart();
	});

	FString_.Method("FString TrimEnd() const", [](const FString& Str) -> FString
	{
		return Str.TrimEnd();
	});

	class FStringFactory : public asIStringFactory
	{
		const void* GetStringConstant(const char* Data, asUINT Length) override
		{
			auto* Str = new FString(Length, ANSI_TO_TCHAR(Data));
			return Str;
		}

		int ReleaseStringConstant(const void* Str) override
		{
			delete (FString*)Str;
			return 0;
		}

		int GetRawStringData(const void* Str, char* Data, asUINT* Length) const override
		{
			if (Length != nullptr)
			{
				*Length = ((FString*)Str)->Len();
			}
			if (Data != nullptr)
			{
				FMemory::Memcpy(Data, TCHAR_TO_ANSI(**((FString*)Str)), ((FString*)Str)->Len());
			}
			return 0;
		}
	};

	FString_.Method("FString ToDisplayName(bool bIsBool = false) const", 
	[](FString& Str, bool bIsBool) -> FString
	{
		return FName::NameToDisplayString(Str, bIsBool);
	});

	// Register string factory with engine
	FAngelscriptManager::Get().Engine->RegisterStringFactory("FString", new FStringFactory());
});

struct FToStringType
{
	FString TypeName;
	FToStringHelper::FToStringFunction ToString;
	bool bImplicitConversion;
	bool bIsHandleType;
};

static TArray<FToStringType>& GetToStringList()
{
	static TArray<FToStringType> List;
	return List;
}

void FToStringHelper::Register(const FString& TypeName, FToStringHelper::FToStringFunction ToString, bool bImplicitConversion, bool bIsHandleType)
{
	GetToStringList().Add({TypeName, ToString, bImplicitConversion, bIsHandleType});
}

static FString Type_ToString(void* Obj)
{
	auto Func = (FToStringHelper::FToStringFunction)FAngelscriptManager::GetCurrentFunctionUserDataPtr();
	FString Str;
	Func(Obj, Str);
	return Str;
}

static void Generic_AppendToString(FString& AppendTo, void* ValuePtr, int TypeId)
{
	asITypeInfo* TypeInfo = FAngelscriptManager::Get().Engine->GetTypeInfoById(TypeId);
	if (TypeInfo != nullptr)
	{
		asUINT EnumCount = TypeInfo->GetEnumValueCount();
		for(asUINT i = 0; i < EnumCount; ++i)
		{
			int EnumValue;
			const char* ValueName = TypeInfo->GetEnumValueByIndex(i, &EnumValue);
			if (EnumValue == *(uint8*)ValuePtr && ValueName != nullptr)
			{
				AppendTo += FString::Printf(
					TEXT("%s::%s (%d)"),
					ANSI_TO_TCHAR(TypeInfo->GetName()),
					ANSI_TO_TCHAR(ValueName),
					EnumValue
				);
				return;
			}
		}

		if (EnumCount != 0)
		{
			AppendTo += FString::Printf(
				TEXT("Invalid %s (%d)"),
				ANSI_TO_TCHAR(TypeInfo->GetName()),
				*(uint8*)ValuePtr
			);
			return;
		}
	}

	FAngelscriptManager::Throw("Invalid type to append to string.");
};

FAngelscriptBinds::FBind Bind_FString_Conversion((int32)FAngelscriptBinds::EOrder::Late+10, []
{
	auto FString_ = FAngelscriptBinds::ExistingClass("FString");

	for (auto& ToString : GetToStringList())
	{
		FString QualifiedType = ToString.TypeName;
		FString ObjectType = ToString.TypeName;

		if (!ToString.bIsHandleType)
			QualifiedType += TEXT("&");


		{
			FString Decl = FString::Printf(TEXT("FString opAdd(const %s Value) const"), *QualifiedType);
			FString_.Method(Decl, [](FString& Str, void* Value) -> FString
			{
				FString OutValue = Str;

				auto Func = (FToStringHelper::FToStringFunction)FAngelscriptManager::GetCurrentFunctionUserDataPtr();
				Func(Value, OutValue);

				return OutValue;
			}, (void*)ToString.ToString);
		}

		{
			FString Decl = FString::Printf(TEXT("FString& opAddAssign(const %s Value)"), *QualifiedType);
			FString_.Method(Decl, [](FString& Str, void* Value) -> FString&
			{
				auto Func = (FToStringHelper::FToStringFunction)FAngelscriptManager::GetCurrentFunctionUserDataPtr();
				Func(Value, Str);
				return Str;
			}, (void*)ToString.ToString);
		}

		auto* Type = FAngelscriptManager::Get().Engine->GetTypeInfoByName(TCHAR_TO_ANSI(*ObjectType));
		if (Type != nullptr)
		{
			FAngelscriptBinds::BindMethodDirect(Type->GetName(), "FString ToString() const",
				asFUNCTION(Type_ToString), asCALL_CDECL_OBJFIRST, (void*)ToString.ToString);
		}

		if (ToString.bImplicitConversion)
		{
			FString Decl = FString::Printf(TEXT("void f(const %s Value)"), *QualifiedType);
			FString_.Constructor(Decl, [](FString* Str, void* Value)
			{
				new(Str) FString();
				auto Func = (FToStringHelper::FToStringFunction)FAngelscriptManager::GetCurrentFunctionUserDataPtr();
				Func(Value, *Str);
			}, (void*)ToString.ToString);
		}
	}

	FString_.Method("FString opAdd(const ?& Value) const",
	[](const FString& Str, void* ValuePtr, int TypeId) -> FString
	{
		FString NewStr = Str;
		Generic_AppendToString(NewStr, ValuePtr, TypeId);
		return NewStr;
	});

	FString_.Method("FString& opAddAssign(const ?& Value) const",
	[](FString& Str, void* ValuePtr, int TypeId) -> FString&
	{
		Generic_AppendToString(Str, ValuePtr, TypeId);
		return Str;
	});

	// Array parsing
	FString_.Method("int ParseIntoArray(TArray<FString>& OutArray, const FString& Delimiter, bool bCullEmpty = true) const",
	[](const FString& Str, TArray<FString>& OutArray, const FString& Delimiter, bool bCullEmpty) -> int
	{
		return Str.ParseIntoArray(OutArray, *Delimiter, bCullEmpty);
	});

	FString_.Method("int ParseIntoArray(TArray<FString>& OutArray, const TArray<FString>& Delimiters, bool bCullEmpty = true) const",
	[](const FString& Str, TArray<FString>& OutArray, const TArray<FString>& Delimiters, bool bCullEmpty) -> int
	{
		if (Delimiters.Num() > 16)
		{
			FAngelscriptManager::Throw("More than 16 delimiters is not supported by ParseIntoArray.");
			return 0;
		}

		const TCHAR* DelimList[16];
		for (int32 i = 0, Count = Delimiters.Num(); i < Count; ++i)
			DelimList[i] = *Delimiters[i];

		return Str.ParseIntoArray(OutArray, DelimList, Delimiters.Num(), bCullEmpty);
	});
});