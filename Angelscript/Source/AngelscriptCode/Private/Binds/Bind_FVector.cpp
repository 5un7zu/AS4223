#include "Misc/DefaultValueHelper.h"

#include "Engine/NetSerialization.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_StructType.h"
#include "Helper_ToString.h"

struct FVectorType : TAngelscriptBaseStructType<FVector>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FVector");
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		UStructProperty* StructProp = Cast<UStructProperty>(Property);
		if (StructProp == nullptr)
			return false;
		if (StructProp->Struct == GetStruct(Usage))
			return true;
		if (StructProp->Struct == FVector_NetQuantize::StaticStruct())
			return true;
		if (StructProp->Struct == FVector_NetQuantize10::StaticStruct())
			return true;
		if (StructProp->Struct == FVector_NetQuantize100::StaticStruct())
			return true;
		if (StructProp->Struct == FVector_NetQuantizeNormal::StaticStruct())
			return true;
		return false;
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		if (InValue == TEXT(""))
		{
			OutValue = TEXT("FVector()");
			return true;
		}
		FVector Value;
		if (FDefaultValueHelper::ParseVector(InValue, Value))
		{
			OutValue = FString::Printf(TEXT("FVector(%f,%f,%f)"), Value.X, Value.Y, Value.Z);
			return true;
		}
		return false;
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& CppForm, FString& OutForm) const override
	{
		FString Parameters;
		if(FDefaultValueHelper::Is( CppForm, TEXT("FVector::ZeroVector") ))
		{
			return true;
		}
		else if(FDefaultValueHelper::Is(CppForm, TEXT("FVector::UpVector")))
		{
			OutForm = FString::Printf(TEXT("%f,%f,%f"),
				FVector::UpVector.X, FVector::UpVector.Y, FVector::UpVector.Z);
		}
		else if(FDefaultValueHelper::Is(CppForm, TEXT("FVector::ForwardVector")))
		{
			OutForm = FString::Printf(TEXT("%f,%f,%f"),
				FVector::ForwardVector.X, FVector::ForwardVector.Y, FVector::ForwardVector.Z);
		}
		else if(FDefaultValueHelper::Is(CppForm, TEXT("FVector::RightVector")))
		{
			OutForm = FString::Printf(TEXT("%f,%f,%f"),
				FVector::RightVector.X, FVector::RightVector.Y, FVector::RightVector.Z);
		}
		else if( FDefaultValueHelper::GetParameters(CppForm, TEXT("FVector"), Parameters) )
		{
			FVector Vector;
			float Value;
			if (FDefaultValueHelper::ParseVector(Parameters, Vector))
			{
				OutForm = FString::Printf(TEXT("%f,%f,%f"),
					Vector.X, Vector.Y, Vector.Z);
			}
			else if (FDefaultValueHelper::ParseFloat(Parameters, Value))
			{
				OutForm = FString::Printf(TEXT("%f,%f,%f"),
					Value, Value, Value);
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

FAngelscriptBinds::FBind Bind_FVector(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bPOD = true;
	Flags.ExtraFlags = asOBJ_APP_CLASS_ALLFLOATS;

	auto FVector_ = FAngelscriptBinds::ValueClass<FVector>("FVector", Flags);

	FVector_.Constructor("void f(float X, float Y, float Z)", [](FVector* Address, float X, float Y, float Z)
	{
		new(Address) FVector(X, Y, Z);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FVector_, "FVector");

	FVector_.Constructor("void f()", [](FVector* Address)
	{
		new(Address) FVector(0.f);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR_CUSTOMFORM(FVector_, "FVector", "0.f");

	FVector_.Constructor("void f(float F)", [](FVector* Address, float F)
	{
		new(Address) FVector(F);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FVector_, "FVector");

	FVector_.Constructor("void f(const FVector& Other)", [](FVector* Address, const FVector& Other)
	{
		new(Address) FVector(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FVector_, "FVector");

	FVector_.Property("float X", &FVector::X);
	FVector_.Property("float Y", &FVector::Y);
	FVector_.Property("float Z", &FVector::Z);

	FVector_.Method("FVector& opAssign(const FVector& Other)", METHODPR_TRIVIAL(FVector&, FVector, operator=, (const FVector&)));

	FVector_.Method("FVector opAdd(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator+, (const FVector&) const));
	FVector_.Method("FVector opSub(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator-, (const FVector&) const));
	FVector_.Method("FVector opMul(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator*, (const FVector&) const));
	FVector_.Method("FVector opDiv(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator/, (const FVector&) const));

	FVector_.Method("FVector opMul(float Scale) const", METHODPR_TRIVIAL(FVector, FVector, operator*, (float) const));
	FVector_.Method("FVector opDiv(float Scale) const", METHODPR_TRIVIAL(FVector, FVector, operator/, (float) const));
	FVector_.Method("FVector opAdd(float Bias) const", METHODPR_TRIVIAL(FVector, FVector, operator+, (float) const));

	FVector_.Method("FVector opSub(float Bias) const", METHODPR_TRIVIAL(FVector, FVector, operator-, (float) const));
	FVector_.Method("FVector opNeg() const", METHODPR_TRIVIAL(FVector, FVector, operator-, () const));

	FVector_.Method("FVector opMulAssign(float Scale) const", METHODPR_TRIVIAL(FVector, FVector, operator*=, (float)));
	FVector_.Method("FVector opDivAssign(float Scale) const", METHODPR_TRIVIAL(FVector, FVector, operator/=, (float)));

	FVector_.Method("FVector opMulAssign(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator*=, (const FVector&)));
	FVector_.Method("FVector opDivAssign(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator/=, (const FVector&)));

	FVector_.Method("FVector opAddAssign(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator+=, (const FVector&)));
	FVector_.Method("FVector opSubAssign(const FVector& Other) const", METHODPR_TRIVIAL(FVector, FVector, operator-=, (const FVector&)));

	FVector_.Method("float& opIndex(int32 Index)", METHODPR_TRIVIAL(float&, FVector, operator[], (int32)));
	FVector_.Method("float opIndex(int32 Index) const", METHODPR_TRIVIAL(float, FVector, operator[], (int32) const));

	FVector_.Method("bool opEquals(const FVector& Other) const", METHODPR_TRIVIAL(bool, FVector, operator==, (const FVector&) const));
	FVector_.Method("bool Equals(const FVector& Other, float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, Equals));

	FVector_.Method("FVector CrossProduct(const FVector& Other) const", FUNC_TRIVIAL(FVector::CrossProduct));
	FVector_.Method("float DotProduct(const FVector& Other) const", FUNC_TRIVIAL(FVector::DotProduct));

	FVector_.Method("bool AllComponentsEqual(float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, AllComponentsEqual));

	FVector_.Method("float GetMax() const", METHOD_TRIVIAL(FVector, GetMax));
	FVector_.Method("float GetAbsMax() const", METHOD_TRIVIAL(FVector, GetAbsMax));
	FVector_.Method("float GetMin() const", METHOD_TRIVIAL(FVector, GetMin));
	FVector_.Method("float GetAbsMin() const", METHOD_TRIVIAL(FVector, GetAbsMin));

	FVector_.Method("FVector ComponentMin(const FVector& Other) const", METHOD_TRIVIAL(FVector, ComponentMin));
	FVector_.Method("FVector ComponentMax(const FVector& Other) const", METHOD_TRIVIAL(FVector, ComponentMax));
	FVector_.Method("FVector GetAbs() const", METHOD_TRIVIAL(FVector, GetAbs));
	FVector_.Method("float Size() const", METHOD_TRIVIAL(FVector, Size));
	FVector_.Method("float SizeSquared() const", METHOD_TRIVIAL(FVector, SizeSquared));
	FVector_.Method("float Size2D() const", METHOD_TRIVIAL(FVector, Size2D));
	FVector_.Method("float SizeSquared2D() const", METHOD_TRIVIAL(FVector, SizeSquared2D));

	FVector_.Method("float Size2D(const FVector& Up) const",
	[](const FVector& Vector, const FVector& Up)
	{
		return FVector::VectorPlaneProject(Vector, Up).Size();
	});

	FVector_.Method("float SizeSquared2D(const FVector& Up) const",
	[](const FVector& Vector, const FVector& Up)
	{
		return FVector::VectorPlaneProject(Vector, Up).SizeSquared();
	});

	FVector_.Method("FVector PointPlaneProject(const FVector& PlaneBase, const FVector& PlaneNormal) const",
	[](const FVector& Vector, const FVector& PlaneBase, const FVector& PlaneNormal)
	{
		return FVector::PointPlaneProject(Vector, PlaneBase, PlaneNormal);
	});

	FVector_.Method("bool IsNearlyZero(float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, IsNearlyZero));
	FVector_.Method("bool IsZero() const", METHOD_TRIVIAL(FVector, IsZero));

	FVector_.Method("bool Normalize(float Tolerance = SMALL_NUMBER)", METHOD_TRIVIAL(FVector, Normalize));
	FVector_.Method("bool IsNormalized() const", METHOD_TRIVIAL(FVector, IsNormalized));

	FVector_.Method("void ToDirectionAndLength(FVector& OutDir, float& OutLength) const", METHOD_TRIVIAL(FVector, ToDirectionAndLength));
	FVector_.Method("FVector GetSignVector() const", METHOD_TRIVIAL(FVector, GetSignVector));
	FVector_.Method("FVector Projection() const", METHOD_TRIVIAL(FVector, Projection));
	FVector_.Method("FVector GetUnsafeNormal() const", METHOD_TRIVIAL(FVector, GetUnsafeNormal));
	FVector_.Method("FVector GridSnap(const float& GridSize) const", METHOD_TRIVIAL(FVector, GridSnap));

	FVector_.Method("FVector BoundToCube(float Radius) const", METHOD_TRIVIAL(FVector, BoundToCube));
	FVector_.Method("FVector GetClampedToSize(float Min, float Max) const", METHOD_TRIVIAL(FVector, GetClampedToSize));
	FVector_.Method("FVector GetClampedToSize2D(float Min, float Max) const", METHOD_TRIVIAL(FVector, GetClampedToSize2D));
	FVector_.Method("FVector GetClampedToMaxSize(float Max) const", METHOD_TRIVIAL(FVector, GetClampedToMaxSize));
	FVector_.Method("FVector GetClampedToMaxSize2D(float Max) const", METHOD_TRIVIAL(FVector, GetClampedToMaxSize2D));

	FVector_.Method("void AddBounded(const FVector& V, float Radius=MAX_int16) const", METHOD_TRIVIAL(FVector, AddBounded));
	FVector_.Method("FVector Reciprocal() const", METHOD_TRIVIAL(FVector, Reciprocal));
	FVector_.Method("bool IsUniform(float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, IsUniform));

	FVector_.Method("FVector MirrorByVector(const FVector& MirrorNormal) const", METHOD_TRIVIAL(FVector, MirrorByVector));
	FVector_.Method("FVector VectorPlaneProject(const FVector& PlaneNormal) const", FUNC_TRIVIAL(FVector::VectorPlaneProject));

	FVector_.Method("FVector RotateAngleAxis(float AngleDeg, const FVector& Axis) const", METHOD_TRIVIAL(FVector, RotateAngleAxis));

	FVector_.Method("FVector GetSafeNormal(float Tolerance = SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, GetSafeNormal));
	FVector_.Method("FVector GetSafeNormal2D(float Tolerance = SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, GetSafeNormal2D));


	FVector_.Method("float CosineAngle2D(FVector B) const", METHOD_TRIVIAL(FVector, CosineAngle2D));
	FVector_.Method("FVector ProjectOnTo(const FVector& A) const", METHOD_TRIVIAL(FVector, ProjectOnTo));
	FVector_.Method("FVector ProjectOnToNormal(const FVector& Normal) const", METHOD_TRIVIAL(FVector, ProjectOnToNormal));

	FVector_.Method("void FindBestAxisVectors(FVector& Axis1, FVector& Axis2) const", METHOD_TRIVIAL(FVector, FindBestAxisVectors));
	FVector_.Method("void UnwindEuler() const", METHOD_TRIVIAL(FVector, UnwindEuler));
	FVector_.Method("bool ContainsNaN() const", METHOD_TRIVIAL(FVector, ContainsNaN));

	FVector_.Method("bool IsUnit(float LengthSquaredTolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FVector, IsUnit));

	FVector_.Method("float HeadingAngle() const", METHOD_TRIVIAL(FVector, HeadingAngle));
	FVector_.Method("bool PointsAreSame(const FVector& P2) const", FUNC_TRIVIAL(FVector::PointsAreSame));
	FVector_.Method("bool PointsAreNear(const FVector& P2, float Dist) const", FUNC_TRIVIAL(FVector::PointsAreNear));

	FVector_.Method("float Distance(const FVector& Other) const", FUNC_TRIVIAL(FVector::Distance));
	FVector_.Method("float DistSquared(const FVector& Other) const", FUNC_TRIVIAL(FVector::DistSquared));
	FVector_.Method("float Dist2D(const FVector& Other) const", FUNC_TRIVIAL(FVector::Dist2D));
	FVector_.Method("float DistXY(const FVector& Other) const", FUNC_TRIVIAL(FVector::DistXY));
	FVector_.Method("float DistSquaredXY(const FVector& Other) const", FUNC_TRIVIAL(FVector::DistSquaredXY));
	FVector_.Method("float DistSquared2D(const FVector& Other) const", FUNC_TRIVIAL(FVector::DistSquared2D));

	FVector_.Method("float Dist2D(const FVector& Other, const FVector& Up) const",
	[](const FVector& Vector, const FVector& Other, const FVector& Up)
	{		
		return FMath::Sqrt(FVector::DistSquaredXY(FVector::VectorPlaneProject(Vector, Up), FVector::VectorPlaneProject(Other, Up)));
	});

	FVector_.Method("float DistSquared2D(const FVector& Other, const FVector& Up) const",
	[](const FVector& Vector, const FVector& Other, const FVector& Up)
	{
		return FVector::DistSquaredXY(FVector::VectorPlaneProject(Vector, Up), FVector::VectorPlaneProject(Other, Up));
	});

	FVector_.Method("float AngularDistance(const FVector& Other) const",
	[](const FVector& A, const FVector& B)
	{
		return FMath::Acos(FVector::DotProduct(A, B) / FMath::Sqrt(A.SizeSquared() * B.SizeSquared()));
	});

	FVector_.Method("float AngularDistanceForNormals(const FVector& Other) const",
	[](const FVector& A, const FVector& B)
	{
		return FMath::Acos(FVector::DotProduct(A, B));
	});

	{
		FAngelscriptBinds::FNamespace ns("FVector");
		FAngelscriptBinds::BindGlobalVariable("const FVector ZeroVector", &FVector::ZeroVector);
		FAngelscriptBinds::BindGlobalVariable("const FVector OneVector", &FVector::OneVector);
		FAngelscriptBinds::BindGlobalVariable("const FVector UpVector", &FVector::UpVector);
		FAngelscriptBinds::BindGlobalVariable("const FVector ForwardVector", &FVector::ForwardVector);
		FAngelscriptBinds::BindGlobalVariable("const FVector RightVector", &FVector::RightVector);
	}

	FToStringHelper::Register(TEXT("FVector"), [](void* Ptr, FString& Str)
	{
		Str += ((FVector*)Ptr)->ToString();
	});

	auto VectorType = MakeShared<FVectorType>();
	FAngelscriptType::Register(VectorType);
	FAngelscriptType::RegisterTypeFinder([VectorType](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UStructProperty* StructProp = Cast<UStructProperty>(Property);
		if (StructProp == nullptr)
			return false;

		if (StructProp->Struct == FVector_NetQuantize::StaticStruct()
			|| StructProp->Struct == FVector_NetQuantize10::StaticStruct()
			|| StructProp->Struct == FVector_NetQuantize100::StaticStruct()
			|| StructProp->Struct == FVector_NetQuantizeNormal::StaticStruct())
		{
			Usage.Type = VectorType;
			return true;
		}

		return false;
	});
});

FAngelscriptBinds::FBind Bind_FVector_Conversion(FAngelscriptBinds::EOrder::Late, []
{
	auto FVector_ = FAngelscriptBinds::ExistingClass("FVector");
	FVector_.Method("FRotator ToOrientationRotator() const", METHOD_TRIVIAL(FVector, ToOrientationRotator));
	FVector_.Method("FQuat ToOrientationQuat() const", METHOD_TRIVIAL(FVector, ToOrientationQuat));
	FVector_.Method("FRotator Rotation() const", METHOD_TRIVIAL(FVector, Rotation));

	FVector_.Method("FVector ConstrainToPlane(const FVector& PlaneUp) const",
	[](const FVector& Vector, const FVector& PlaneUp)
	{
		return FVector::VectorPlaneProject(Vector, PlaneUp);
	});

	FVector_.Method("FVector ConstrainToDirection(const FVector& Direction) const",
	[](const FVector& Vector, const FVector& Direction)
	{
		return Direction * FVector::DotProduct(Vector, Direction);
	});

	FVector_.Method("FString ToColorString() const",
	[](const FVector& Vector)
	{
		FString XString = FString::Printf(TEXT("<Red>X=%3.3f </>"), Vector.X);
		FString YString = FString::Printf(TEXT("<Green>Y=%3.3f </>"), Vector.Y);
		FString ZString = FString::Printf(TEXT("<Blue>Z=%3.3f </>"), Vector.Z);
		return XString + YString + ZString;
	});
});