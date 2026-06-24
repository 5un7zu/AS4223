#include "Misc/DefaultValueHelper.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_StructType.h"
#include "Helper_ToString.h"

struct FBoxType : TAngelscriptBaseStructType<FBox>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FBox");
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}
};

FAngelscriptBinds::FBind Bind_FBox(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bPOD = true;

	auto FBox_ = FAngelscriptBinds::ValueClass<FBox>("FBox", Flags);
	FAngelscriptType::Register(MakeShared<FBoxType>());

	FBox_.Constructor("void f()", [](FBox* Address)
	{
		new(Address) FBox(ForceInit);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FBox_, "FBox");

	FBox_.Method("FBox opAdd(const FBox& Other) const", METHODPR_TRIVIAL(FBox, FBox, operator+, (const FBox&) const));
	FBox_.Method("FBox& opAddAssign(const FBox& Other) const", METHODPR_TRIVIAL(FBox&, FBox, operator+=, (const FBox&)));
	FBox_.Method("bool opEquals(const FBox& Other) const", METHODPR_TRIVIAL(bool, FBox, operator==, (const FBox&) const));
	FBox_.Method("bool Intersect(const FBox& other) const", METHOD_TRIVIAL(FBox, Intersect));

	FToStringHelper::Register(TEXT("FBox"), [](void* Ptr, FString& Str)
	{
		Str += ((FBox*)Ptr)->ToString();
	});
});

FAngelscriptBinds::FBind Bind_FBox_Late(FAngelscriptBinds::EOrder::Late, []
{
	auto FBox_ = FAngelscriptBinds::ExistingClass("FBox");

	FBox_.Constructor("void f(const FVector& InMin, const FVector& InMax)", [](FBox* Address, const FVector& InMin, const FVector& InMax)
	{
		new(Address) FBox(InMin, InMax);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FBox_, "FBox");

	FBox_.Property("FVector Min", &FBox::Min);
	FBox_.Property("FVector Max", &FBox::Max);
	FBox_.Method("FBox opAdd(const FVector& Other) const", METHODPR_TRIVIAL(FBox, FBox, operator+, (const FVector&) const));
	FBox_.Method("FBox& opAddAssign(const FVector& Other) const", METHODPR_TRIVIAL(FBox&, FBox, operator+=, (const FVector&)));
	FBox_.Method("FVector& opIndex(int32 Index)", METHODPR_TRIVIAL(FVector&, FBox, operator[], (int32)));
	FBox_.Method("FVector GetCenter() const", METHOD_TRIVIAL(FBox, GetCenter));
	FBox_.Method("FVector GetExtent() const", METHOD_TRIVIAL(FBox, GetExtent));
	FBox_.Method("void GetCenterAndExtents(FVector& Center, FVector& Extents) const", METHOD_TRIVIAL(FBox, GetCenterAndExtents));
	FBox_.Method("FBox InverseTransformBy( const FTransform& M ) const", METHOD_TRIVIAL(FBox, InverseTransformBy));

	FBox_.Method("FBox TransformBy( const FTransform& M ) const", METHODPR_TRIVIAL(FBox, FBox, TransformBy, (const FTransform&) const));

	FBox_.Method("bool IsInside( const FVector& In ) const", METHODPR_TRIVIAL(bool, FBox, IsInside, (const FVector&) const));
 	FBox_.Method("bool IsInsideOrOn( const FVector& In ) const", METHODPR_TRIVIAL(bool, FBox, IsInsideOrOn, (const FVector&) const));

	{
		FAngelscriptBinds::FNamespace ns("FBox");
 		FAngelscriptBinds::BindGlobalFunction("FBox BuildAABB( const FVector& Origin, const FVector& Extent)", FUNC_TRIVIAL(FBox::BuildAABB));
	}

});