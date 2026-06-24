#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_StructType.h"
#include "Helper_ToString.h"

struct FTransformType : TAngelscriptBaseStructType<FTransform>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FTransform");
	}

	bool CanCompare(const FAngelscriptTypeUsage& Usage) const override { return false; }
	bool IsValueEqual(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		return false;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		OutCppForm.CppType = GetAngelscriptTypeName();
		return true;
	}
};

FAngelscriptBinds::FBind Bind_FTransform(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bPOD = true;

	auto FTransform_ = FAngelscriptBinds::ValueClass<FTransform>("FTransform", Flags);
	FAngelscriptType::Register(MakeShared<FTransformType>());

	FTransform_.Constructor("void f()", [](FTransform* Address)
	{
		new(Address) FTransform();
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Constructor("void f(const FTransform& Other)", [](FTransform* Address, const FTransform& Other)
	{
		new(Address) FTransform(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	{
		FAngelscriptBinds::FNamespace ns("FTransform");
		FAngelscriptBinds::BindGlobalVariable("const FTransform Identity", &FTransform::Identity);
	}

	FToStringHelper::Register(TEXT("FTransform"), [](void* Ptr, FString& Str)
	{
		Str += ((FTransform*)Ptr)->ToString();
	});
});

FAngelscriptBinds::FBind Bind_FTransform_Interactions(FAngelscriptBinds::EOrder::Late, []
{
	auto FTransform_ = FAngelscriptBinds::ExistingClass("FTransform");

	FTransform_.Constructor("void f(const FVector& InTranslation)", [](FTransform* Address, const FVector& InTranslation)
	{
		new(Address) FTransform(InTranslation);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Constructor("void f(const FQuat& InRotation)", [](FTransform* Address, const FQuat& InRotation)
	{
		new(Address) FTransform(InRotation);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Constructor("void f(const FRotator& InRotation)", [](FTransform* Address, const FRotator& InRotation)
	{
		new(Address) FTransform(InRotation);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Constructor("void f(const FQuat& InRotation, const FVector& InTranslation, const FVector& InScale3D = FVector::OneVector)",
	[](FTransform* Address, const FQuat& InRotation, const FVector& InTranslation, const FVector& InScale3D)
	{
		new(Address) FTransform(InRotation, InTranslation, InScale3D);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Constructor("void f(const FRotator& InRotation, const FVector& InTranslation, const FVector& InScale3D = FVector::OneVector)",
	[](FTransform* Address, const FRotator& InRotation, const FVector& InTranslation, const FVector& InScale3D)
	{
		new(Address) FTransform(InRotation, InTranslation, InScale3D);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Constructor("void f(const FVector& InX, const FVector& InY, const FVector& InZ, const FVector& InTranslation)",
	[](FTransform* Address, const FVector& InX, const FVector& InY, const FVector& InZ, const FVector& InTranslation)
	{
		new(Address) FTransform(InX, InY, InZ, InTranslation);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FTransform_, "FTransform");

	FTransform_.Method("FTransform& opAssign(const FTransform& Other)", METHOD_TRIVIAL(FTransform, operator=));
	FTransform_.Method("FTransform Inverse() const", METHOD_TRIVIAL(FTransform, Inverse));
	FTransform_.Method("void Blend(const FTransform& Atom1, const FTransform& Atom2, float Alpha)", METHOD_TRIVIAL(FTransform, Blend));
	FTransform_.Method("void BlendWith(const FTransform& OtherAtom, float Alpha)", METHOD_TRIVIAL(FTransform, BlendWith));

	FTransform_.Method("FTransform opMul(const FTransform& Other) const", METHODPR_TRIVIAL(FTransform, FTransform, operator*, (const FTransform&)const));
	FTransform_.Method("FTransform opMul(const FQuat& Other) const", METHODPR_TRIVIAL(FTransform, FTransform, operator*, (const FQuat&)const));

	FTransform_.Method("void opMulAssign(const FTransform& Other)", METHODPR_TRIVIAL(void, FTransform, operator*=, (const FTransform&)));
	FTransform_.Method("void opMulAssign(const FQuat& Other)", METHODPR_TRIVIAL(void, FTransform, operator*=, (const FQuat&)));

	FTransform_.Method("void ScaleTranslation(const FVector& InScale3D)", METHODPR_TRIVIAL(void, FTransform, ScaleTranslation, (const FVector&)));
	FTransform_.Method("void ScaleTranslation(const float& Scale)", METHODPR_TRIVIAL(void, FTransform, ScaleTranslation, (const float&)));
	FTransform_.Method("void RemoveScaling(float Tolerance=SMALL_NUMBER)", METHOD_TRIVIAL(FTransform, RemoveScaling));

	FTransform_.Method("void SetToRelativeTransform(const FTransform& Other)", METHOD_TRIVIAL(FTransform, SetToRelativeTransform));
	FTransform_.Method("void Accumulate(const FTransform& SourceAtom)", METHODPR_TRIVIAL(void, FTransform, Accumulate, (const FTransform&)));

	FTransform_.Method("float GetMaximumAxisScale() const", METHOD_TRIVIAL(FTransform, GetMaximumAxisScale));
	FTransform_.Method("float GetMinimumAxisScale() const", METHOD_TRIVIAL(FTransform, GetMinimumAxisScale));

	FTransform_.Method("FTransform GetRelativeTransform(const FTransform& Other) const", METHOD_TRIVIAL(FTransform, GetRelativeTransform));
	FTransform_.Method("FTransform GetRelativeTransformReverse(const FTransform& Other) const", METHOD_TRIVIAL(FTransform, GetRelativeTransformReverse));

	FTransform_.Method("FVector TransformPosition(const FVector& V) const", METHOD_TRIVIAL(FTransform, TransformPosition));
	FTransform_.Method("FVector TransformPositionNoScale(const FVector& V) const", METHOD_TRIVIAL(FTransform, TransformPositionNoScale));

	FTransform_.Method("FVector InverseTransformPosition(const FVector& V) const", METHOD_TRIVIAL(FTransform, InverseTransformPosition));
	FTransform_.Method("FVector InverseTransformPositionNoScale(const FVector& V) const", METHOD_TRIVIAL(FTransform, InverseTransformPositionNoScale));

	FTransform_.Method("FVector TransformVector(const FVector& V) const", METHOD_TRIVIAL(FTransform, TransformVector));
	FTransform_.Method("FVector TransformVectorNoScale(const FVector& V) const", METHOD_TRIVIAL(FTransform, TransformVectorNoScale));

	FTransform_.Method("FVector InverseTransformVector(const FVector& V) const", METHOD_TRIVIAL(FTransform, InverseTransformVector));
	FTransform_.Method("FVector InverseTransformVectorNoScale(const FVector& V) const", METHOD_TRIVIAL(FTransform, InverseTransformVectorNoScale));

	FTransform_.Method("FQuat TransformRotation(const FQuat& Q) const", METHOD_TRIVIAL(FTransform, TransformRotation));
	FTransform_.Method("FQuat InverseTransformRotation(const FQuat& Q) const", METHOD_TRIVIAL(FTransform, InverseTransformRotation));

	FTransform_.Method("FVector SubtractTranslations(const FTransform& B) const", FUNC_TRIVIAL(FTransform::SubtractTranslations));

	FTransform_.Method("void NormalizeRotation()", METHOD_TRIVIAL(FTransform, NormalizeRotation));

	FTransform_.Method("bool IsRotationNormalized() const", METHOD_TRIVIAL(FTransform, IsRotationNormalized));

	FTransform_.Method("bool TranslationEquals(const FTransform& Other, float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FTransform, TranslationEquals));

	FTransform_.Method("bool EqualsNoScale(const FTransform& Other, float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FTransform, EqualsNoScale));

	FTransform_.Method("bool Equals(const FTransform& Other, float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FTransform, EqualsNoScale));

	FTransform_.Method("FVector GetLocation() const", METHOD_TRIVIAL(FTransform, GetLocation));

	FTransform_.Method("bool ContainsNaN() const", METHOD_TRIVIAL(FTransform, ContainsNaN));
	FTransform_.Method("bool IsValid() const", METHOD_TRIVIAL(FTransform, IsValid));

	FTransform_.Method("float GetDeterminant() const", METHOD_TRIVIAL(FTransform, GetDeterminant));
	FTransform_.Method("FRotator Rotator() const", METHOD_TRIVIAL(FTransform, Rotator));

	FTransform_.Method("FVector GetTranslation() const", METHOD_TRIVIAL(FTransform, GetTranslation));
	FTransform_.Method("FVector GetScale3D() const", METHOD_TRIVIAL(FTransform, GetScale3D));
	FTransform_.Method("FQuat GetRotation() const", METHOD_TRIVIAL(FTransform, GetRotation));

	FTransform_.Method("void SetLocation(const FVector& Origin)", METHOD_TRIVIAL(FTransform, SetLocation));
	FTransform_.Method("void SetTranslation(const FVector& Origin)", METHOD_TRIVIAL(FTransform, SetTranslation));

	FTransform_.Method("void AddToTranslation(const FVector& Origin)", METHOD_TRIVIAL(FTransform, AddToTranslation));

	FTransform_.Method("void ConcatenateRotation(const FQuat& DeltaRotation)", METHOD_TRIVIAL(FTransform, ConcatenateRotation));

	FTransform_.Method("void SetRotation(const FQuat& NewRotation)", METHOD_TRIVIAL(FTransform, SetRotation));
	FTransform_.Method("void SetRotation(const FRotator& NewRotation)", 
	[](FTransform& Tranform, const FRotator& Rotation)
	{
		Tranform.SetRotation(Rotation.Quaternion());
	});
	
	FTransform_.Method("void SetScale3D(const FVector& NewScale3D)", METHOD_TRIVIAL(FTransform, SetScale3D));
	FTransform_.Method("void SetTranslationAndScale3D(const FVector& NewTranslation, const FVector& NewScale3D)", METHOD_TRIVIAL(FTransform, SetTranslationAndScale3D));

	{
		FAngelscriptBinds::FNamespace ns("FTransform");
		FAngelscriptBinds::BindGlobalFunction("FTransform MakeFromXY(const FVector& XAxis, const FVector& YAxis)", 
		[](const FVector& XAxis, const FVector& YAxis)
		{
			return FTransform(FRotationMatrix::MakeFromXY(XAxis, YAxis));
		});

		FAngelscriptBinds::BindGlobalFunction("FTransform MakeFromXZ(const FVector& XAxis, const FVector& ZAxis)",
		[](const FVector& XAxis, const FVector& ZAxis)
		{
			return FTransform(FRotationMatrix::MakeFromXZ(XAxis, ZAxis));
		});

		FAngelscriptBinds::BindGlobalFunction("FTransform MakeFromYX(const FVector& YAxis, const FVector& XAxis)",
		[](const FVector& YAxis, const FVector& XAxis)
		{
			return FTransform(FRotationMatrix::MakeFromYX(YAxis, XAxis));
		});

		FAngelscriptBinds::BindGlobalFunction("FTransform MakeFromYZ(const FVector& YAxis, const FVector& ZAxis)",
		[](const FVector& YAxis, const FVector& ZAxis)
		{
			return FTransform(FRotationMatrix::MakeFromYZ(YAxis, ZAxis));
		});

		FAngelscriptBinds::BindGlobalFunction("FTransform MakeFromZX(const FVector& ZAxis, const FVector& XAxis)",
		[](const FVector& ZAxis, const FVector& XAxis)
		{
			return FTransform(FRotationMatrix::MakeFromZX(ZAxis, XAxis));
		});

		FAngelscriptBinds::BindGlobalFunction("FTransform MakeFromZY(const FVector& ZAxis, const FVector& YAxis)",
		[](const FVector& ZAxis, const FVector& YAxis)
		{
			return FTransform(FRotationMatrix::MakeFromZY(ZAxis, YAxis));
		});
	}
});