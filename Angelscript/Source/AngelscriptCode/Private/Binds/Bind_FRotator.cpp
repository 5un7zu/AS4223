#include "Misc/DefaultValueHelper.h"
#include "Kismet/KismetMathLibrary.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_StructType.h"
#include "Helper_ToString.h"

struct FRotatorType : TAngelscriptBaseStructType<FRotator>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FRotator");
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		if (InValue == TEXT(""))
		{
			OutValue = TEXT("FRotator()");
			return true;
		}
		FRotator Value;
		if (FDefaultValueHelper::ParseRotator(InValue, Value))
		{
			OutValue = FString::Printf(TEXT("FRotator(%f,%f,%f)"), Value.Pitch, Value.Yaw, Value.Roll);
			return true;
		}
		return false;
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& CppForm, FString& OutForm) const override
	{
		if (FDefaultValueHelper::Is( CppForm, TEXT("FRotator::ZeroRotator") ))
		{
			return true;
		}
		FString Parameters;
		if( FDefaultValueHelper::GetParameters(CppForm, TEXT("FRotator"), Parameters) )
		{
			FRotator Rotator;
			if(FDefaultValueHelper::ParseRotator(Parameters, Rotator))
			{
				OutForm = FString::Printf(TEXT("%f,%f,%f"),
					Rotator.Pitch, Rotator.Yaw, Rotator.Roll);
			}
		}

		return !OutForm.IsEmpty();
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}
};

FAngelscriptBinds::FBind Bind_FRotator(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bPOD = true;
	Flags.ExtraFlags = asOBJ_APP_CLASS_ALLFLOATS;

	auto FRotator_ = FAngelscriptBinds::ValueClass<FRotator>("FRotator", Flags);
	FAngelscriptType::Register(MakeShared<FRotatorType>());

	FRotator_.Constructor("void f(float Pitch, float Yaw, float Roll)", [](FRotator* Address, float Pitch, float Yaw, float Roll)
	{
		new(Address) FRotator(Pitch, Yaw, Roll);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FRotator_, "FRotator");

	FRotator_.Constructor("void f()", [](FRotator* Address)
	{
		new(Address) FRotator(0.f);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR_CUSTOMFORM(FRotator_, "FRotator", "0.f");

	FRotator_.Constructor("void f(float F)", [](FRotator* Address, float F)
	{
		new(Address) FRotator(F);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FRotator_, "FRotator");

	FRotator_.Constructor("void f(const FRotator& Other)", [](FRotator* Address, const FRotator& Other)
	{
		new(Address) FRotator(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FRotator_, "FRotator");

	FRotator_.Property("float Pitch", &FRotator::Pitch);
	FRotator_.Property("float Yaw", &FRotator::Yaw);
	FRotator_.Property("float Roll", &FRotator::Roll);

	FRotator_.Method("FRotator& opAssign(const FRotator& Other)", [](FRotator* Rotator, const FRotator& Other) -> FRotator*
	{
		*Rotator = Other;
		return Rotator;
	});
	SCRIPT_TRIVIAL_NATIVE_ASSIGNMENT(FRotator_, "FRotator");

	FRotator_.Method("FRotator opAdd(const FRotator& R) const", METHOD_TRIVIAL(FRotator, operator+));
	FRotator_.Method("FRotator opAddAssign(const FRotator& R)", METHOD_TRIVIAL(FRotator, operator+=));

	FRotator_.Method("FRotator opSub(const FRotator& R) const", METHOD_TRIVIAL(FRotator, operator-));
	FRotator_.Method("FRotator opSubAssign(const FRotator& R)", METHOD_TRIVIAL(FRotator, operator-=));

	FRotator_.Method("FRotator opMul(float Scale) const", METHOD_TRIVIAL(FRotator, operator*));
	FRotator_.Method("FRotator opMulAssign(float Scale)", METHOD_TRIVIAL(FRotator, operator*=));

	FRotator_.Method("bool opEquals(const FRotator& R) const", METHOD_TRIVIAL(FRotator, operator==));

	FRotator_.Method("bool IsNearlyZero(float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FRotator, IsNearlyZero));
	FRotator_.Method("bool IsZero() const", METHOD_TRIVIAL(FRotator, IsZero));

	FRotator_.Method("bool Equals(const FRotator& R, float Tolerance=KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FRotator, Equals));
	FRotator_.Method("FRotator GetInverse() const", METHOD_TRIVIAL(FRotator, GetInverse));

	FRotator_.Method("FRotator Clamp() const", METHOD_TRIVIAL(FRotator, Clamp));
	FRotator_.Method("FRotator GetNormalized() const", METHOD_TRIVIAL(FRotator, GetNormalized));
	FRotator_.Method("FRotator GetDenormalized() const", METHOD_TRIVIAL(FRotator, GetDenormalized));
	FRotator_.Method("void GetWindingAndRemainder(FRotator& Winding, FRotator& Remainder) const", METHOD_TRIVIAL(FRotator, GetWindingAndRemainder));
	FRotator_.Method("float GetManhattanDistance(const FRotator& Rotator) const", METHOD_TRIVIAL(FRotator, GetManhattanDistance));

	FRotator_.Method("void Normalize()", METHOD_TRIVIAL(FRotator, Normalize));
	FRotator_.Method("bool ContainsNaN()", METHOD_TRIVIAL(FRotator, ContainsNaN));

	{
		FAngelscriptBinds::FNamespace ns("FRotator");
		FAngelscriptBinds::BindGlobalVariable("const FRotator ZeroRotator", &FRotator::ZeroRotator);
		FAngelscriptBinds::BindGlobalFunction("float NormalizeAxis(float Angle)", FUNC_TRIVIAL(FRotator::NormalizeAxis));
		FAngelscriptBinds::BindGlobalFunction("float ClampAxis(float Angle)", FUNC_TRIVIAL(FRotator::ClampAxis));
	}

	FToStringHelper::Register(TEXT("FRotator"), [](void* Ptr, FString& Str)
	{
		Str += ((FRotator*)Ptr)->ToString();
	});

	FRotator_.Method("FRotator Compose(FRotator& B) const",
		[](const FRotator& A, FRotator& B)
	{
		const FQuat AQuat(A);
		const FQuat BQuat(B);

		return FRotator(BQuat*AQuat);
	});
});

FAngelscriptBinds::FBind Bind_FRotator_Interaction(FAngelscriptBinds::EOrder::Late, []
{
	auto FRotator_ = FAngelscriptBinds::ExistingClass("FRotator");

	{
		FAngelscriptBinds::FNamespace ns("FRotator");
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromEuler(const FVector& Euler)", FUNC_TRIVIAL(FRotator::MakeFromEuler));

		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromX(const FVector& XAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromX));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromY(const FVector& YAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromY));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromZ(const FVector& ZAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromZ));

		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromXY(const FVector& XAxis, const FVector& YAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromXY));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromXZ(const FVector& XAxis, const FVector& ZAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromXZ));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromYX(const FVector& YAxis, const FVector& XAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromYX));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromYZ(const FVector& YAxis, const FVector& ZAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromYZ));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromZX(const FVector& ZAxis, const FVector& XAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromZX));
		FAngelscriptBinds::BindGlobalFunction("FRotator MakeFromZY(const FVector& ZAxis, const FVector& YAxis)", FUNC_TRIVIAL(UKismetMathLibrary::MakeRotFromZY));
	}

	FRotator_.Method("FVector Vector() const", METHOD_TRIVIAL(FRotator, Vector));
	FRotator_.Method("FQuat Quaternion() const", METHOD_TRIVIAL(FRotator, Quaternion));
	FRotator_.Method("FVector Euler() const", METHOD_TRIVIAL(FRotator, Euler));

	FRotator_.Method("FVector GetForwardVector() const", [](const FRotator& InRot) -> FVector
	{
		return InRot.Vector();
	});

	FRotator_.Method("FVector GetRightVector() const", [](const FRotator& InRot) -> FVector
	{
		return FRotationMatrix(InRot).GetScaledAxis(EAxis::Y);
	});

	FRotator_.Method("FVector GetUpVector() const", [](const FRotator& InRot) -> FVector
	{
		return FRotationMatrix(InRot).GetScaledAxis(EAxis::Z);
	});

	FRotator_.Method("FVector RotateVector(const FVector& V) const", METHOD_TRIVIAL(FRotator, RotateVector));
	FRotator_.Method("FVector UnrotateVector(const FVector& V) const", METHOD_TRIVIAL(FRotator, UnrotateVector));

	FRotator_.Constructor("void f(const FQuat& Quat)", [](FRotator* Address, const FQuat& Quat)
	{
		new(Address) FRotator(Quat);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FRotator_, "FRotator");
});

FAngelscriptBinds::FBind Bind_FRotator_Conversion(FAngelscriptBinds::EOrder::Late, []
{
	auto FRotator_ = FAngelscriptBinds::ExistingClass("FRotator");

	FRotator_.Method("FString ToColorString() const",
	[](const FRotator& Rotator)
	{
		FString PitchString = FString::Printf(TEXT("<Green>P=%3.3f </>"), Rotator.Pitch);
		FString YawString = FString::Printf(TEXT("<Blue>Y=%3.3f </>"), Rotator.Yaw);
		FString RollString = FString::Printf(TEXT("<Red>R=%3.3f </>"), Rotator.Roll);
		return YawString + PitchString + RollString;
	});
});