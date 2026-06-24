#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"

#include "Helper_PODType.h"
#include "Helper_AngelscriptArguments.h"
#include "Helper_ToString.h"

template<typename NativeType, typename PropertyType>
struct TPrimitiveAngelscriptType : TAngelscriptPODType<NativeType>
{
	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override { return true; }

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FAngelscriptType::FPropertyParams& Params) const override
	{
		auto* Property = NewObject<PropertyType>(Params.Outer, Params.PropertyName, RF_Public);
		Property->SetPropertyFlags(CPF_HasGetValueTypeHash);
		return Property;
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		return Property->IsA<PropertyType>();
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FAngelscriptType::FArgData& Data) const override
	{
		NativeType* ValuePtr = (NativeType*)Data.StackPtr;
		if (Usage.bIsReference)
		{
			NativeType& ObjRef = Stack.StepCompiledInRef<PropertyType, NativeType>(ValuePtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<PropertyType>(ValuePtr);
			TSetAngelscriptArgument<NativeType>(Context, ArgumentIndex, *ValuePtr);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return !Usage.bIsReference;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		*(NativeType*)Destination = TGetAngelscriptReturnValue<NativeType>(Context);
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& UnrealValue, FString& OutAngelscriptValue) const override
	{
		if (Usage.bIsReference)
			return false;

		// Numbers are the same in both systems
		OutAngelscriptValue = UnrealValue;
		return true;
	}

	// Makes an unreal default value string from an angelscript default value
	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& AngelscriptValue, FString& OutUnrealValue) const override
	{
		if (Usage.bIsReference)
			return false;

		// Numbers are the same in both systems
		OutUnrealValue = AngelscriptValue;
		if (OutUnrealValue.StartsWith("- "))
			OutUnrealValue = TEXT("-") + AngelscriptValue.Mid(1).TrimStartAndEnd();

		return true;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const
	{
		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Value = LexToString(Usage.ResolvePrimitive<NativeType>(Address));
		Value.bHasMembers = false;
		return true;
	}

#if AS_CAN_GENERATE_JIT
	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FAngelscriptType::FCppForm& OutCppForm) const override
	{
		OutCppForm.bIsPrimitive = true;
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}
#endif
};

template<typename NativeType, typename PropertyType>
struct TNumericAngelscriptType : TPrimitiveAngelscriptType<NativeType, PropertyType>
{
	virtual bool IsOrdered(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	virtual int32 CompareOrder(const FAngelscriptTypeUsage& Usage, void* Value, void* OtherValue) const override
	{
		NativeType A = *(NativeType*)Value;
		NativeType B = *(NativeType*)OtherValue;
		if (A < B)
			return -1;
		else if (A == B)
			return 0;
		else
			return 1;
	}
};

template<typename NativeType, typename PropertyType>
struct TIntegralAngelscriptType : TNumericAngelscriptType<NativeType, PropertyType>
{
	bool GetStringIdentifier(const FAngelscriptTypeUsage& Usage, void* Address, FString& OutString) const override
	{
		OutString = LexToString(*(NativeType*)Address);
		return true;
	}

	bool FromStringIdentifier(const FAngelscriptTypeUsage& Usage, const FString& InString, void* BufferPtr) const
	{
		LexFromString(*(NativeType*)BufferPtr, *InString);
		return true;
	}
};

struct FIntType : TIntegralAngelscriptType<int32, UIntProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("int");
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.bIsPrimitive = true;
		OutCppForm.CppType = TEXT("int32");
		return true;
	}
};

struct FUIntType : TIntegralAngelscriptType<uint32, UUInt32Property>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("uint");
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.bIsPrimitive = true;
		OutCppForm.CppType = TEXT("uint32");
		return true;
	}
};

struct FBoolType : TPrimitiveAngelscriptType<bool, UBoolProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("bool");
	}

	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		bool* ValuePtr = (bool*)Data.StackPtr;

		// We need to clear the bool here, because our stack memory isn't necessarily
		// cleared, and bool properties only copy 1 bit, not the full byte for some reason.
		*ValuePtr = false;

		if (Usage.bIsReference)
		{
			bool& ObjRef = Stack.StepCompiledInRef<UBoolProperty, bool>(ValuePtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<UBoolProperty>(ValuePtr);
			TSetAngelscriptArgument<bool>(Context, ArgumentIndex, *ValuePtr);
		}
	}

	bool BindProperty(const FAngelscriptTypeUsage& Usage, const FBindParams& Params, UProperty* NativeProperty) const override
	{
		// We need to do some special stuff for bool properties with bitmasks
		UBoolProperty* BoolProp = Cast<UBoolProperty>(NativeProperty);
		if (!ensure(BoolProp != nullptr))
			return false;
		if (BoolProp->IsNativeBool())
			return false;

		FString PropName;
		if (Params.NameOverride.Len() != 0)
			PropName = Params.NameOverride;
		else
			PropName = NativeProperty->GetName();

		auto& BindClass = *Params.BindClass;
		if (Params.bCanRead && !BindClass.HasGetter(NativeProperty->GetName()))
		{
			FString Decl = FString::Printf(TEXT("bool Get%s() const"), *PropName);
			BindClass.Method(Decl, [](UObject* Object) -> bool
			{
				auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UBoolProperty>();
				return Prop->GetPropertyValue_InContainer(Object);
			}, (void*)NativeProperty);
		}

		if (Params.bCanWrite && !BindClass.HasSetter(NativeProperty->GetName()))
		{
			FString Decl = FString::Printf(TEXT("void Set%s(bool Value)"), *PropName);
			BindClass.Method(Decl, [](UObject* Object, bool Value)
			{
				auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UBoolProperty>();
				Prop->SetPropertyValue_InContainer(Object, Value);
			}, (void*)NativeProperty);
		}

		return true;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Value = LexToString(Usage.ResolvePrimitive<bool>(Address));
		Value.bHasMembers = false;
		return true;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value, UProperty* NativeProperty) const override
	{
		UBoolProperty* BoolProp = Cast<UBoolProperty>(NativeProperty);
		if (!ensure(BoolProp != nullptr))
			return false;
		if (BoolProp->IsNativeBool())
			return GetDebuggerValue(Usage, Address, Value);

		uint8* MemPtr = &Usage.ResolvePrimitive<uint8>(Address);
		bool BoolValue = BoolProp->GetPropertyValue(MemPtr);

		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Value = LexToString(BoolValue);
		Value.bHasMembers = false;
		return true;
	}
};

struct FFloatType : TNumericAngelscriptType<float, UFloatProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("float");
	}
};

struct FDoubleType : TNumericAngelscriptType<double, UDoubleProperty>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("double");
	}
};

struct FInt64Type : TIntegralAngelscriptType<int64, UInt64Property>
{
	virtual FString GetAngelscriptTypeName() const
	{
		return TEXT("int64");
	}
};

struct FUInt64Type : TIntegralAngelscriptType<uint64, UUInt64Property>
{
	virtual FString GetAngelscriptTypeName() const
	{
		return TEXT("uint64");
	}
};

struct FInt16Type : TIntegralAngelscriptType<int16, UInt16Property>
{
	virtual FString GetAngelscriptTypeName() const
	{
		return TEXT("int16");
	}
};

struct FUInt16Type : TIntegralAngelscriptType<uint16, UUInt16Property>
{
	virtual FString GetAngelscriptTypeName() const
	{
		return TEXT("uint16");
	}
};

struct FInt8Type : TIntegralAngelscriptType<int8, UInt8Property>
{
	virtual FString GetAngelscriptTypeName() const
	{
		return TEXT("int8");
	}
};

struct FUInt8Type : TIntegralAngelscriptType<uint8, UInt8Property>
{
	virtual FString GetAngelscriptTypeName() const
	{
		return TEXT("uint8");
	}
};

static uint8 AS_MIN_uint8 = MIN_uint8;
static uint16 AS_MIN_uint16 = MIN_uint16;
static uint32 AS_MIN_uint32 = MIN_uint32;
static uint64 AS_MIN_uint64 = MIN_uint64;
static int8 AS_MIN_int8 = MIN_int8;
static int16 AS_MIN_int16 = MIN_int16;
static int32 AS_MIN_int32 = MIN_int32;
static int64 AS_MIN_int64 = MIN_int64;

static uint8 AS_MAX_uint8 = MAX_uint8;
static uint16 AS_MAX_uint16 = MAX_uint16;
static uint32 AS_MAX_uint32 = MAX_uint32;
static uint64 AS_MAX_uint64 = MAX_uint64;
static int8 AS_MAX_int8 = MAX_int8;
static int16 AS_MAX_int16 = MAX_int16;
static int32 AS_MAX_int32 = MAX_int32;
static int64 AS_MAX_int64 = MAX_int64;

static float AS_MIN_flt = MIN_flt;
static float AS_MAX_flt = MAX_flt;
static double AS_MIN_dbl = MIN_dbl;
static double AS_MAX_dbl = MAX_dbl;

static float AS_PI = PI;
static float AS_HALF_PI = HALF_PI;
static float AS_TAU = 2.f*PI;
static float AS_SMALL_NUMBER = SMALL_NUMBER;
static float AS_KINDA_SMALL_NUMBER = KINDA_SMALL_NUMBER;
static float AS_BIG_NUMBER = BIG_NUMBER;
static float AS_EULERS_NUMBER = EULERS_NUMBER;
static float AS_THRESH_VECTOR_NORMALIZED = THRESH_VECTOR_NORMALIZED;
static float AS_DEG_TO_RAD = PI / 180;
static float AS_RAD_TO_DEG = 180 / PI;

static float AS_NAN_flt = NAN;
static double AS_NAN_dbl = NAN;

FAngelscriptBinds::FBind Bind_PrimitiveTypes(FAngelscriptBinds::EOrder::Early, []
{
	FAngelscriptType::Register(MakeShared<FIntType>());
	FAngelscriptType::Register(MakeShared<FUIntType>());
	FAngelscriptType::Register(MakeShared<FBoolType>());
	FAngelscriptType::Register(MakeShared<FFloatType>());
	FAngelscriptType::Register(MakeShared<FDoubleType>());
	FAngelscriptType::Register(MakeShared<FInt64Type>());
	FAngelscriptType::Register(MakeShared<FUInt64Type>());
	FAngelscriptType::Register(MakeShared<FInt16Type>());
	FAngelscriptType::Register(MakeShared<FUInt16Type>());
	FAngelscriptType::Register(MakeShared<FInt8Type>());
	FAngelscriptType::Register(MakeShared<FUInt8Type>());

	FAngelscriptBinds::BindGlobalVariable("const uint8 MIN_uint8", &AS_MIN_uint8);
	FAngelscriptBinds::BindGlobalVariable("const uint16 MIN_uint16", &AS_MIN_uint16);
	FAngelscriptBinds::BindGlobalVariable("const uint32 MIN_uint32", &AS_MIN_uint32);
	FAngelscriptBinds::BindGlobalVariable("const uint64 MIN_uint64", &AS_MIN_uint64);
	FAngelscriptBinds::BindGlobalVariable("const int8 MIN_int8", &AS_MIN_int8);
	FAngelscriptBinds::BindGlobalVariable("const int16 MIN_int16", &AS_MIN_int16);
	FAngelscriptBinds::BindGlobalVariable("const int32 MIN_int32", &AS_MIN_int32);
	FAngelscriptBinds::BindGlobalVariable("const int64 MIN_int64", &AS_MIN_int64);

	FAngelscriptBinds::BindGlobalVariable("const uint8 MAX_uint8", &AS_MAX_uint8);
	FAngelscriptBinds::BindGlobalVariable("const uint16 MAX_uint16", &AS_MAX_uint16);
	FAngelscriptBinds::BindGlobalVariable("const uint32 MAX_uint32", &AS_MAX_uint32);
	FAngelscriptBinds::BindGlobalVariable("const uint64 MAX_uint64", &AS_MAX_uint64);
	FAngelscriptBinds::BindGlobalVariable("const int8 MAX_int8", &AS_MAX_int8);
	FAngelscriptBinds::BindGlobalVariable("const int16 MAX_int16", &AS_MAX_int16);
	FAngelscriptBinds::BindGlobalVariable("const int32 MAX_int32", &AS_MAX_int32);
	FAngelscriptBinds::BindGlobalVariable("const int64 MAX_int64", &AS_MAX_int64);

	FAngelscriptBinds::BindGlobalVariable("const float MIN_flt", &AS_MIN_flt);
	FAngelscriptBinds::BindGlobalVariable("const float MAX_flt", &AS_MAX_flt);
	FAngelscriptBinds::BindGlobalVariable("const float MIN_dbl", &AS_MIN_dbl);
	FAngelscriptBinds::BindGlobalVariable("const float MAX_dbl", &AS_MAX_dbl);

	FAngelscriptBinds::BindGlobalVariable("const float NAN_flt", &AS_NAN_flt);
	FAngelscriptBinds::BindGlobalVariable("const float NAN_dbl", &AS_NAN_dbl);

	FAngelscriptBinds::BindGlobalVariable("const float EULERS_NUMBER", &AS_EULERS_NUMBER);
	FAngelscriptBinds::BindGlobalVariable("const float PI", &AS_PI);
	FAngelscriptBinds::BindGlobalVariable("const float HALF_PI", &AS_HALF_PI);
	FAngelscriptBinds::BindGlobalVariable("const float TAU", &AS_TAU);
	FAngelscriptBinds::BindGlobalVariable("const float SMALL_NUMBER", &AS_SMALL_NUMBER);
	FAngelscriptBinds::BindGlobalVariable("const float KINDA_SMALL_NUMBER", &AS_KINDA_SMALL_NUMBER);
	FAngelscriptBinds::BindGlobalVariable("const float BIG_NUMBER", &AS_BIG_NUMBER);
	FAngelscriptBinds::BindGlobalVariable("const float THRESH_VECTOR_NORMALIZED", &AS_THRESH_VECTOR_NORMALIZED);
	FAngelscriptBinds::BindGlobalVariable("const float RAD_TO_DEG", &AS_RAD_TO_DEG);
	FAngelscriptBinds::BindGlobalVariable("const float DEG_TO_RAD", &AS_DEG_TO_RAD);

	FToStringHelper::Register(TEXT("int8"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%d"), *(int8*)Ptr);
	});

	FToStringHelper::Register(TEXT("int16"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%d"), *(int16*)Ptr);
	});

	FToStringHelper::Register(TEXT("int32"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%d"), *(int32*)Ptr);
	});

	FToStringHelper::Register(TEXT("int64"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%ll"), *(int64*)Ptr);
	});

	FToStringHelper::Register(TEXT("uint8"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%u"), *(uint8*)Ptr);
	});

	FToStringHelper::Register(TEXT("uint16"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%u"), *(uint16*)Ptr);
	});

	FToStringHelper::Register(TEXT("uint32"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%u"), *(uint32*)Ptr);
	});

	FToStringHelper::Register(TEXT("uint64"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%llu"), *(uint64*)Ptr);
	});

	FToStringHelper::Register(TEXT("float"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%f"), *(float*)Ptr);
	});

	FToStringHelper::Register(TEXT("double"), [](void* Ptr, FString& Str)
	{
		Str += FString::Printf(TEXT("%g"), *(double*)Ptr);
	});

	FToStringHelper::Register(TEXT("bool"), [](void* Ptr, FString& Str)
	{
		Str += *(bool*)Ptr ? TEXT("true") : TEXT("false");
	});
});

