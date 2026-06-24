#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_StructType.h"
#include "Helper_ToString.h"

struct FIntVectorType : TAngelscriptCppType<FIntVector>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FIntVector");
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}
};

FAngelscriptBinds::FBind Bind_FIntVector(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.ExtraFlags = asOBJ_APP_CLASS_ALLINTS;
	Flags.bPOD = true;

	auto FIntVector_ = FAngelscriptBinds::ValueClass<FIntVector>("FIntVector", Flags);

	FIntVector_.Constructor("void f(int32 X, int32 Y, int32 Z)", [](FIntVector* Address, int32 X, int32 Y, int32 Z)
	{
		new(Address) FIntVector(X, Y, Z);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FIntVector_, "FIntVector");

	FIntVector_.Constructor("void f()", [](FIntVector* Address)
	{
		new(Address) FIntVector(0);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR_CUSTOMFORM(FIntVector_, "FIntVector", "0");

	FIntVector_.Constructor("void f(int32 F)", [](FIntVector* Address, int32 I)
	{
		new(Address) FIntVector(I);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FIntVector_, "FIntVector");

	FIntVector_.Constructor("void f(const FIntVector& Other)", [](FIntVector* Address, const FIntVector& Other)
	{
		new(Address) FIntVector(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FIntVector_, "FIntVector");

	FIntVector_.Property("int32 X", &FIntVector::X);
	FIntVector_.Property("int32 Y", &FIntVector::Y);
	FIntVector_.Property("int32 Z", &FIntVector::Z);

	FIntVector_.Method("FIntVector& opAssign(const FIntVector& Other)", METHODPR_TRIVIAL(FIntVector&, FIntVector, operator=, (const FIntVector&)));

	FIntVector_.Method("FIntVector opAdd(const FIntVector& Other) const", METHODPR_TRIVIAL(FIntVector, FIntVector, operator+, (const FIntVector&) const));
	FIntVector_.Method("FIntVector opSub(const FIntVector& Other) const", METHODPR_TRIVIAL(FIntVector, FIntVector, operator-, (const FIntVector&) const));

	FIntVector_.Method("FIntVector opMul(int32 Scale) const", METHODPR_TRIVIAL(FIntVector, FIntVector, operator*, (int32) const));
	FIntVector_.Method("FIntVector opDiv(int32 Divisor) const", METHODPR_TRIVIAL(FIntVector, FIntVector, operator/, (int32) const));

	FIntVector_.Method("FIntVector& opMulAssign(int32 Scale) const", METHODPR_TRIVIAL(FIntVector&, FIntVector, operator*=, (int32)));
	FIntVector_.Method("FIntVector& opDivAssign(int32 Scale) const", METHODPR_TRIVIAL(FIntVector&, FIntVector, operator/=, (int32)));

	FIntVector_.Method("const int32& opIndex(int32 Index)", METHODPR_TRIVIAL(int32&, FIntVector, operator[], (const int32)));

	FIntVector_.Method("bool opEquals(const FIntVector& Other) const", METHODPR_TRIVIAL(bool, FIntVector, operator==, (const FIntVector&) const));

	FIntVector_.Method("float GetMax() const", METHOD_TRIVIAL(FIntVector, GetMax));
	FIntVector_.Method("float GetMin() const", METHOD_TRIVIAL(FIntVector, GetMin));
	FIntVector_.Method("int32 Size() const", METHOD_TRIVIAL(FIntVector, Size));

	FIntVector_.Method("bool IsZero() const", METHOD_TRIVIAL(FIntVector, IsZero));

	FToStringHelper::Register(TEXT("FIntVector"), [](void* Ptr, FString& Str)
	{
		Str += ((FIntVector*)Ptr)->ToString();
	});

	auto VectorType = MakeShared<FIntVectorType>();
	FAngelscriptType::Register(VectorType);
});
