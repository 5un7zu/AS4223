#include "Misc/DefaultValueHelper.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_StructType.h"
#include "Helper_ToString.h"

struct FLinearColorType : TAngelscriptBaseStructType<FLinearColor>
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("FLinearColor");
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		FLinearColor Value;
		if (Value.InitFromString(InValue))
		{
			OutValue = FString::Printf(TEXT("FLinearColor(%f,%f,%f,%f)"), Value.R, Value.G, Value.B, Value.A);
			return true;
		}
		return false;
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& CppForm, FString& OutForm) const override
	{
		if( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::White") ) )
		{
			OutForm = FLinearColor::White.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Gray") ) )
		{
			OutForm = FLinearColor::Gray.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Black") ) )
		{
			OutForm = FLinearColor::Black.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Transparent") ) )
		{
			OutForm = FLinearColor::Transparent.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Red") ) )
		{
			OutForm = FLinearColor::Red.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Green") ) )
		{
			OutForm = FLinearColor::Green.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Blue") ) )
		{
			OutForm = FLinearColor::Blue.ToString();
		}
		else if ( FDefaultValueHelper::Is( CppForm, TEXT("FLinearColor::Yellow") ) )
		{
			OutForm = FLinearColor::Yellow.ToString();
		}
		else
		{
			FString Parameters;
			if( FDefaultValueHelper::GetParameters(CppForm, TEXT("FLinearColor"), Parameters) )
			{
				FLinearColor Color;
				if( FDefaultValueHelper::ParseLinearColor(Parameters, Color) )
				{
					OutForm = Color.ToString();
				}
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

FAngelscriptBinds::FBind Bind_FLinearColor(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bPOD = true;
	Flags.ExtraFlags = asOBJ_APP_CLASS_ALLFLOATS;

	auto FLinearColor_ = FAngelscriptBinds::ValueClass<FLinearColor>("FLinearColor", Flags);
	FAngelscriptType::Register(MakeShared<FLinearColorType>());

	FLinearColor_.Constructor("void f()", [](FLinearColor* Address)
	{
		new(Address) FLinearColor(0.f, 0.f, 0.f, 1.f);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR_CUSTOMFORM(FLinearColor_, "FLinearColor", "0.f, 0.f, 0.f, 1.f");

	FLinearColor_.Constructor("void f(float R, float G, float B, float A = 1.f)",
	[](FLinearColor* Address, float R, float G, float B, float A)
	{
		new(Address) FLinearColor(R, G, B, A);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FLinearColor_, "FLinearColor");

	FLinearColor_.Constructor("void f(const FLinearColor& Other)", [](FLinearColor* Address, const FLinearColor& Other)
	{
		new(Address) FLinearColor(Other);
	});
	SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(FLinearColor_, "FLinearColor");

	FLinearColor_.Property("float R", &FLinearColor::R);
	FLinearColor_.Property("float G", &FLinearColor::G);
	FLinearColor_.Property("float B", &FLinearColor::B);
	FLinearColor_.Property("float A", &FLinearColor::A);

	FLinearColor_.Method("FLinearColor& opAssign(const FLinearColor& Other)", [](FLinearColor* Color, const FLinearColor& Other) -> FLinearColor*
	{
		*Color = Other;
		return Color;
	});
	SCRIPT_TRIVIAL_NATIVE_ASSIGNMENT(FLinearColor_, "FLinearColor");

	FLinearColor_.Method("FLinearColor opAdd(const FLinearColor& ColorB) const",
		METHODPR_TRIVIAL(FLinearColor, FLinearColor, operator+, (const FLinearColor&) const));
	FLinearColor_.Method("FLinearColor opAddAssign(const FLinearColor& ColorB)",
		METHODPR_TRIVIAL(FLinearColor&, FLinearColor, operator+=, (const FLinearColor&)));

	FLinearColor_.Method("FLinearColor opSub(const FLinearColor& ColorB) const",
		METHODPR_TRIVIAL(FLinearColor, FLinearColor, operator-, (const FLinearColor&) const));
	FLinearColor_.Method("FLinearColor opSubAssign(const FLinearColor& ColorB)",
		METHODPR_TRIVIAL(FLinearColor&, FLinearColor, operator-=, (const FLinearColor&)));

	FLinearColor_.Method("FLinearColor opMul(const FLinearColor& ColorB) const",
		METHODPR_TRIVIAL(FLinearColor, FLinearColor, operator*, (const FLinearColor&) const));
	FLinearColor_.Method("FLinearColor opMulAssign(const FLinearColor& ColorB)",
		METHODPR_TRIVIAL(FLinearColor&, FLinearColor, operator*=, (const FLinearColor&)));

	FLinearColor_.Method("FLinearColor opMul(float Scalar) const",
		METHODPR_TRIVIAL(FLinearColor, FLinearColor, operator*, (float) const));
	FLinearColor_.Method("FLinearColor opMulAssign(float Scalar)",
		METHODPR_TRIVIAL(FLinearColor&, FLinearColor, operator*=, (float)));

	FLinearColor_.Method("FLinearColor opDiv(const FLinearColor& ColorB) const",
		METHODPR_TRIVIAL(FLinearColor, FLinearColor, operator/, (const FLinearColor&) const));
	FLinearColor_.Method("FLinearColor opDivAssign(const FLinearColor& ColorB)",
		METHODPR_TRIVIAL(FLinearColor&, FLinearColor, operator/=, (const FLinearColor&)));

	FLinearColor_.Method("FLinearColor opDiv(float Scalar) const",
		METHODPR_TRIVIAL(FLinearColor, FLinearColor, operator/, (float) const));
	FLinearColor_.Method("FLinearColor opDivAssign(float Scalar)",
		METHODPR_TRIVIAL(FLinearColor&, FLinearColor, operator/=, (float)));

	FLinearColor_.Method("bool opEquals(const FLinearColor& ColorB) const",
		METHODPR_TRIVIAL(bool, FLinearColor, operator==, (const FLinearColor&) const));

	FLinearColor_.Method("FLinearColor GetClamped(float InMin = 0.f, float InMax = 1.f)", METHOD_TRIVIAL(FLinearColor, GetClamped));
	FLinearColor_.Method("bool Equals(const FLinearColor& ColorB, float Tolerance = KINDA_SMALL_NUMBER) const", METHOD_TRIVIAL(FLinearColor, Equals));
	FLinearColor_.Method("bool IsAlmostBlack() const", METHOD_TRIVIAL(FLinearColor, IsAlmostBlack));
	FLinearColor_.Method("float GetMin() const", METHOD_TRIVIAL(FLinearColor, GetMin));
	FLinearColor_.Method("float GetMax() const", METHOD_TRIVIAL(FLinearColor, GetMax));
	FLinearColor_.Method("float GetLuminance() const", METHOD_TRIVIAL(FLinearColor, GetLuminance));

	static const FLinearColor LucBlue = FLinearColor(0.f, 0.66f, 1.f);
	static const FLinearColor DPink = FLinearColor(0.92f, 0.33f, 0.47f);

	{
		FAngelscriptBinds::FNamespace ns("FLinearColor");
		FAngelscriptBinds::BindGlobalFunction("FLinearColor MakeRandomColor()", &FLinearColor::MakeRandomColor);
		FAngelscriptBinds::BindGlobalFunction("FLinearColor MakeFromColorTemperature(float Temp)", &FLinearColor::MakeFromColorTemperature);

		FAngelscriptBinds::BindGlobalVariable("FLinearColor White", &FLinearColor::White);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Gray", &FLinearColor::Gray);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Black", &FLinearColor::Black);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Transparent", &FLinearColor::Transparent);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Red", &FLinearColor::Red);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Green", &FLinearColor::Green);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Blue", &FLinearColor::Blue);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor Yellow", &FLinearColor::Yellow);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor LucBlue", &LucBlue);
		FAngelscriptBinds::BindGlobalVariable("FLinearColor DPink", &DPink);
	}

	FToStringHelper::Register(TEXT("FLinearColor"), [](void* Ptr, FString& Str)
	{
		Str += ((FLinearColor*)Ptr)->ToString();
	});
});
