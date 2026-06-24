#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "Kismet/KismetMathLibrary.h"

FAngelscriptBinds::FBind Bind_FMath([]
{
	FAngelscriptBinds::FNamespace ns("FMath");

	FAngelscriptBinds::BindGlobalFunction("int32 RandHelper(int32 Max)", FUNCPR_TRIVIAL(int32, FMath::RandHelper, (int32)));
	FAngelscriptBinds::BindGlobalFunction("int32 RandRange(int32 Min, int32 Max)", FUNCPR_TRIVIAL(int32, FMath::RandRange, (int32, int32)));
	FAngelscriptBinds::BindGlobalFunction("float RandRange(float Min, float Max)", FUNCPR_TRIVIAL(float, FMath::RandRange, (float, float)));
	FAngelscriptBinds::BindGlobalFunction("bool RandBool()", FUNC_TRIVIAL(FMath::RandBool));
	FAngelscriptBinds::BindGlobalFunction("FVector VRand()", FUNC_TRIVIAL(FMath::VRand));

	FAngelscriptBinds::BindGlobalFunction("FVector VRandCone(const FVector& DDir, float ConeHalfAngleRad)",
		FUNCPR_TRIVIAL(FVector, FMath::VRandCone, (const FVector&, float)));

	FAngelscriptBinds::BindGlobalFunction("FVector VRandCone(const FVector& DDir, float HorizontalConeHalfAngleRad, float VerticalConeHalfAngleRad)",
		FUNCPR_TRIVIAL(FVector, FMath::VRandCone, (const FVector&, float, float)));

	FAngelscriptBinds::BindGlobalFunction("FVector GetReflectionVector(const FVector& Direction, const FVector& SurfaceNormal)", FUNC_TRIVIAL(FMath::GetReflectionVector));
	FAngelscriptBinds::BindGlobalFunction("float MakePulsatingValue( const double InCurrentTime, const float InPulsesPerSecond, const float InPhase = 0.0f )", FUNC_TRIVIAL(FMath::MakePulsatingValue));

	FAngelscriptBinds::BindGlobalFunction("bool IsWithin(float TestValue, float MinValue, float MaxValue)", FUNC_TRIVIAL(FMath::IsWithin<float>));
	FAngelscriptBinds::BindGlobalFunction("bool IsWithin(int32 TestValue, int32 MinValue, int32 MaxValue)", FUNC_TRIVIAL(FMath::IsWithin<int32>));
	FAngelscriptBinds::BindGlobalFunction("bool IsWithin(double TestValue, double MinValue, double MaxValue)", FUNC_TRIVIAL(FMath::IsWithin<double>));
	FAngelscriptBinds::BindGlobalFunction("bool IsWithinInclusive(float TestValue, float MinValue, float MaxValue)", FUNC_TRIVIAL(FMath::IsWithinInclusive<float>));
	FAngelscriptBinds::BindGlobalFunction("bool IsWithinInclusive(int32 TestValue, int32 MinValue, int32 MaxValue)", FUNC_TRIVIAL(FMath::IsWithinInclusive<int32>));
	FAngelscriptBinds::BindGlobalFunction("bool IsWithinInclusive(double TestValue, double MiValue, double MaxValue)", FUNC_TRIVIAL(FMath::IsWithinInclusive<double>));

	FAngelscriptBinds::BindGlobalFunction("bool IsNearlyEqual(float A, float B, float ErrorTolerance = SMALL_NUMBER)",
		FUNCPR_TRIVIAL(bool, FMath::IsNearlyEqual, (float, float, float)));
	FAngelscriptBinds::BindGlobalFunction("bool IsNearlyEqual(double A, double B, double ErrorTolerance = SMALL_NUMBER)",
		FUNCPR_TRIVIAL(bool, FMath::IsNearlyEqual, (double, double, double)));

	FAngelscriptBinds::BindGlobalFunction("bool IsNearlyZero(float Value, float ErrorTolerance = SMALL_NUMBER)",
		FUNCPR_TRIVIAL(bool, FMath::IsNearlyZero, (float, float)));
	FAngelscriptBinds::BindGlobalFunction("bool IsNearlyZero(double Value, double ErrorTolerance = SMALL_NUMBER)",
		FUNCPR_TRIVIAL(bool, FMath::IsNearlyZero, (double, double)));

	FAngelscriptBinds::BindGlobalFunction("bool IsPowerOfTwo(int32 Value)", FUNC_TRIVIAL(FMath::IsPowerOfTwo<int32>));

	FAngelscriptBinds::BindGlobalFunction("float Clamp(float X, float Min, float Max)", FUNC_TRIVIAL(FMath::Clamp<float>));
	FAngelscriptBinds::BindGlobalFunction("int32 Clamp(int32 X, int32 Min, int32 Max)", FUNC_TRIVIAL(FMath::Clamp<int32>));
	FAngelscriptBinds::BindGlobalFunction("double Clamp(double X, double Min, double Max)", FUNC_TRIVIAL(FMath::Clamp<double>));

	FAngelscriptBinds::BindGlobalFunction("void SinCos(float& ScalarSin, float& ScalarCos, float Value)", &FMath::SinCos);
	FAngelscriptBinds::BindGlobalFunction("float FastAsin(float Value)", FUNC_TRIVIAL(FMath::FastAsin));

	FAngelscriptBinds::BindGlobalFunction("float RadiansToDegrees(const float& RadVal)", FUNC_TRIVIAL(FMath::RadiansToDegrees<float>));
	FAngelscriptBinds::BindGlobalFunction("float DegreesToRadians(const float& RadVal)", FUNC_TRIVIAL(FMath::DegreesToRadians<float>));

	FAngelscriptBinds::BindGlobalFunction("float ClampAngle(float AngleDegrees, float MinAngleDegrees, float MaxAngleDegrees)", FUNC_TRIVIAL(FMath::ClampAngle));

	FAngelscriptBinds::BindGlobalFunction("float FindDeltaAngleDegrees(float A1, float A2)", FUNC_TRIVIAL(FMath::FindDeltaAngleDegrees));
	FAngelscriptBinds::BindGlobalFunction("float FindDeltaAngleRadians(float A1, float A2)", FUNC_TRIVIAL(FMath::FindDeltaAngleRadians));

	FAngelscriptBinds::BindGlobalFunction("float UnwindDegrees(float A)", FUNC_TRIVIAL(FMath::UnwindDegrees));
	FAngelscriptBinds::BindGlobalFunction("float UnwindRadians(float A)", FUNC_TRIVIAL(FMath::UnwindRadians));

	FAngelscriptBinds::BindGlobalFunction(
		"float LerpStable(const float& A, const float& B, float Alpha)",
		FUNCPR_TRIVIAL(float, FMath::LerpStable<float>, (const float&, const float&, float))
	);

	// The helper macros break due to the , for stuff with multiple template arguments
#if AS_CAN_GENERATE_JIT
	FAngelscriptBinds::BindGlobalFunction("float Lerp(const float& A, const float& B, const float& Alpha)", &FMath::Lerp<float, float>, "FMath::Lerp<float, float>", true);
	FAngelscriptBinds::BindGlobalFunction("FVector Lerp(const FVector& A, const FVector& B, const float& Alpha)", &FMath::Lerp<FVector, float>, "FMath::Lerp<FVector, float>", true);
	FAngelscriptBinds::BindGlobalFunction("FVector VLerp(const FVector& A, const FVector& B, const FVector& Alpha)", &FMath::Lerp<FVector, FVector>, "FMath::Lerp<FVector, FVector>", true);
#else
	FAngelscriptBinds::BindGlobalFunction("float Lerp(const float& A, const float& B, const float& Alpha)", &FMath::Lerp<float, float>);
	FAngelscriptBinds::BindGlobalFunction("FVector Lerp(const FVector& A, const FVector& B, const float& Alpha)", &FMath::Lerp<FVector, float>);
	FAngelscriptBinds::BindGlobalFunction("FVector VLerp(const FVector& A, const FVector& B, const FVector& Alpha)", &FMath::Lerp<FVector, FVector>);
#endif

	FAngelscriptBinds::BindGlobalFunction("FVector CubicCRSplineInterpSafe(const FVector& P0, const FVector& P1, const FVector& P2, const FVector& P3, const float T0, const float T1, const float T2, const float T3, const float T)", FUNC_TRIVIAL(FMath::CubicCRSplineInterpSafe<FVector>));

	FAngelscriptBinds::BindGlobalFunction("FVector VInterpNormalRotationTo(const FVector& Current, const FVector& Target, float DeltaTime, float RotationSpeedDegrees)", FUNC_TRIVIAL(FMath::VInterpNormalRotationTo));
	FAngelscriptBinds::BindGlobalFunction("FVector VInterpConstantTo(const FVector& Current, const FVector& Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::VInterpConstantTo));
	FAngelscriptBinds::BindGlobalFunction("FVector VInterpTo(const FVector& Current, const FVector& Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::VInterpTo));

	FAngelscriptBinds::BindGlobalFunction("FRotator RInterpConstantTo(const FRotator& Current, const FRotator& Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::RInterpConstantTo));
	FAngelscriptBinds::BindGlobalFunction("FRotator RInterpTo(const FRotator& Current, const FRotator& Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::RInterpTo));
	FAngelscriptBinds::BindGlobalFunction("FRotator RotatorFromAxisAndAngle(const FVector& Axis, const float& Angle)", &UKismetMathLibrary::RotatorFromAxisAndAngle);

	// Helper function for lerping rotators using shortest path
	FAngelscriptBinds::BindGlobalFunction("FRotator LerpShortestPath(const FRotator& A, const FRotator& B, float Alpha)",
	[](const FRotator& A, const FRotator& B, float Alpha) -> FRotator
	{
		FQuat AQuat(A);
		FQuat BQuat(B);
		FQuat Result = FQuat::Slerp(AQuat, BQuat, Alpha);
		Result.Normalize();
		return Result.Rotator();
	});

	FAngelscriptBinds::BindGlobalFunction("FQuat QInterpConstantTo(const FQuat& Current, const FQuat& Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::QInterpConstantTo));
	FAngelscriptBinds::BindGlobalFunction("FQuat QInterpTo(const FQuat& Current, const FQuat& Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::QInterpTo));

	FAngelscriptBinds::BindGlobalFunction("float FInterpConstantTo(float Current, float Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::FInterpConstantTo));
	FAngelscriptBinds::BindGlobalFunction("float FInterpTo(float Current, float Target, float DeltaTime, float InterpSpeed)", FUNC_TRIVIAL(FMath::FInterpTo));


	FAngelscriptBinds::BindGlobalFunction("FVector LinePlaneIntersection(const FVector& Point1, const FVector& Point2, const FVector& PlaneOrigin, const FVector& PlaneNormal)",
		FUNCPR_TRIVIAL(FVector, FMath::LinePlaneIntersection, (const FVector&, const FVector&, const FVector&, const FVector&)));

	FAngelscriptBinds::BindGlobalFunction("bool LineSphereIntersection(const FVector& Start, const FVector& Dir, float Length, const FVector& Origin, float Radius)", FUNC_TRIVIAL(FMath::LineSphereIntersection));
	FAngelscriptBinds::BindGlobalFunction("FVector ClosestPointOnLine(const FVector& LineStart, const FVector& LineEnd, const FVector& Point)", FUNC_TRIVIAL(FMath::ClosestPointOnLine));
	FAngelscriptBinds::BindGlobalFunction("FVector ClosestPointOnInfiniteLine(const FVector& LineStart, const FVector& LineEnd, const FVector& Point)", FUNC_TRIVIAL(FMath::ClosestPointOnInfiniteLine));

	FAngelscriptBinds::BindGlobalFunction("int32 TruncToInt(float F)", FUNC_TRIVIAL(FMath::TruncToInt));
	FAngelscriptBinds::BindGlobalFunction("float TruncToFloat(float F)", FUNC_TRIVIAL(FMath::TruncToFloat));

	FAngelscriptBinds::BindGlobalFunction("int32 RoundToInt(float F)", FUNC_TRIVIAL(FMath::RoundToInt));
	FAngelscriptBinds::BindGlobalFunction("float RoundToFloat(float F)", FUNC_TRIVIAL(FMath::RoundToFloat));

	FAngelscriptBinds::BindGlobalFunction("int32 FloorToInt(float F)", FUNC_TRIVIAL(FMath::FloorToInt));
	FAngelscriptBinds::BindGlobalFunction("float FloorToFloat(float F)", FUNC_TRIVIAL(FMath::FloorToFloat));

	FAngelscriptBinds::BindGlobalFunction("int32 CeilToInt(float F)", FUNC_TRIVIAL(FMath::CeilToInt));
	FAngelscriptBinds::BindGlobalFunction("float CeilToFloat(float F)", FUNC_TRIVIAL(FMath::CeilToFloat));

	FAngelscriptBinds::BindGlobalFunction("bool IsNaN(float F)", FUNC_TRIVIAL(FMath::IsNaN));
	FAngelscriptBinds::BindGlobalFunction("bool IsFinite(float F)", FUNC_TRIVIAL(FMath::IsFinite));

	FAngelscriptBinds::BindGlobalFunction("float InvSqrt(float F)", FUNC_TRIVIAL(FMath::InvSqrt));
	FAngelscriptBinds::BindGlobalFunction("float InvSqrtEst(float F)", FUNC_TRIVIAL(FMath::InvSqrtEst));

	FAngelscriptBinds::BindGlobalFunction("float Fractional(float Value)", FUNC_TRIVIAL(FMath::Fractional));
	FAngelscriptBinds::BindGlobalFunction("float Frac(float Value)", FUNC_TRIVIAL(FMath::Frac));

	FAngelscriptBinds::BindGlobalFunction("float Modf(float InValue, float& OutIntPart)", FUNCPR_TRIVIAL(float, FMath::Modf, (const float, float*)));
	FAngelscriptBinds::BindGlobalFunction("double Modf(double InValue, double& OutIntPart)", FUNCPR_TRIVIAL(double, FMath::Modf, (const double, double*)));

	FAngelscriptBinds::BindGlobalFunction("float Exp(float Value)", FUNC_TRIVIAL(FMath::Exp));
	FAngelscriptBinds::BindGlobalFunction("float Exp2(float Value)", FUNC_TRIVIAL(FMath::Exp2));
	FAngelscriptBinds::BindGlobalFunction("float Loge(float Value)", FUNC_TRIVIAL(FMath::Loge));
	FAngelscriptBinds::BindGlobalFunction("float Log2(float Value)", FUNC_TRIVIAL(FMath::Log2));
	FAngelscriptBinds::BindGlobalFunction("float LogX(float Base, float Value)", FUNC_TRIVIAL(FMath::LogX));

	FAngelscriptBinds::BindGlobalFunction("float Fmod(float X, float Y)", FUNC_TRIVIAL(FMath::Fmod));
	FAngelscriptBinds::BindGlobalFunction("float Sin(float Value)", FUNC_TRIVIAL(FMath::Sin));
	FAngelscriptBinds::BindGlobalFunction("float Asin(float Value)", FUNC_TRIVIAL(FMath::Asin));
	FAngelscriptBinds::BindGlobalFunction("float Sinh(float Value)", FUNC_TRIVIAL(FMath::Sinh));
	FAngelscriptBinds::BindGlobalFunction("float Cos(float Value)", FUNC_TRIVIAL(FMath::Cos));
	FAngelscriptBinds::BindGlobalFunction("float Acos(float Value)", FUNC_TRIVIAL(FMath::Acos));
	FAngelscriptBinds::BindGlobalFunction("float Tan(float Value)", FUNC_TRIVIAL(FMath::Tan));
	FAngelscriptBinds::BindGlobalFunction("float Atan(float Value)", FUNC_TRIVIAL(FMath::Atan));
	FAngelscriptBinds::BindGlobalFunction("float Atan2(float Y, float X)", FUNC_TRIVIAL(FMath::Atan2));
	FAngelscriptBinds::BindGlobalFunction("float Sqrt(float Value)", FUNC_TRIVIAL(FMath::Sqrt));
	FAngelscriptBinds::BindGlobalFunction("float Pow(float A, float B)", FUNC_TRIVIAL(FMath::Pow));

	FAngelscriptBinds::BindGlobalFunction("int32 Rand()", FUNC_TRIVIAL(FMath::Rand));
	FAngelscriptBinds::BindGlobalFunction("float FRand()", FUNC_TRIVIAL(FMath::FRand));

	FAngelscriptBinds::BindGlobalFunction("float Abs(float Value)", FUNC_TRIVIAL(FMath::Abs<float>));
	FAngelscriptBinds::BindGlobalFunction("int32 Abs(int32 Value)", FUNC_TRIVIAL(FMath::Abs<int32>));
	FAngelscriptBinds::BindGlobalFunction("double Abs(double Value)", FUNC_TRIVIAL(FMath::Abs<double>));

	FAngelscriptBinds::BindGlobalFunction("float Sign(float Value)", FUNC_TRIVIAL(FMath::Sign<float>));
	FAngelscriptBinds::BindGlobalFunction("int32 Sign(int32 Value)", FUNC_TRIVIAL(FMath::Sign<int32>));
	FAngelscriptBinds::BindGlobalFunction("double Sign(double Value)", FUNC_TRIVIAL(FMath::Sign<double>));

	FAngelscriptBinds::BindGlobalFunction("float Min(float A, float B)", FUNCPR_TRIVIAL(float, FMath::Min<float>, (const float, const float)));
	FAngelscriptBinds::BindGlobalFunction("int32 Min(int32 A, int32 B)", FUNCPR_TRIVIAL(int32, FMath::Min<int32>, (const int32, const int32)));
	FAngelscriptBinds::BindGlobalFunction("double Min(double A, double B)", FUNCPR_TRIVIAL(double, FMath::Min<double>, (const double, const double)));
	FAngelscriptBinds::BindGlobalFunction("FVector Min(const FVector& A, const FVector& B)", [](const FVector& A, const FVector& B)
	{
		return (A.SizeSquared() <= B.SizeSquared()) ? A : B;
	});

	FAngelscriptBinds::BindGlobalFunction("float Max3(float A, float B, float C)", FUNCPR_TRIVIAL(float, FMath::Max3<float>, (const float, const float, const float)));
	FAngelscriptBinds::BindGlobalFunction("float Max(float A, float B)", FUNCPR_TRIVIAL(float, FMath::Max<float>, (const float, const float)));
	FAngelscriptBinds::BindGlobalFunction("int32 Max(int32 A, int32 B)", FUNCPR_TRIVIAL(int32, FMath::Max<int32>, (const int32, const int32)));
	FAngelscriptBinds::BindGlobalFunction("double Max(double A, double B)", FUNCPR_TRIVIAL(double, FMath::Max<double>, (const double, const double)));
	FAngelscriptBinds::BindGlobalFunction("FVector Max(const FVector& A, const FVector& B)", [](const FVector& A, const FVector& B)
	{
		return (A.SizeSquared() >= B.SizeSquared()) ? A : B;
	});

	FAngelscriptBinds::BindGlobalFunction("float Square(float Value)", FUNC_TRIVIAL(FMath::Square<float>));
	FAngelscriptBinds::BindGlobalFunction("int32 Square(int32 Value)", FUNC_TRIVIAL(FMath::Square<int32>));
	FAngelscriptBinds::BindGlobalFunction("double Square(double Value)", FUNC_TRIVIAL(FMath::Square<double>));

	FAngelscriptBinds::BindGlobalFunction("float GetMappedRangeValueClamped(const FVector2D& InputRange, const FVector2D& OutputRange, const float Value)", FUNC_TRIVIAL(FMath::GetMappedRangeValueClamped));
	FAngelscriptBinds::BindGlobalFunction("float GetMappedRangeValueUnclamped(const FVector2D& InputRange, const FVector2D& OutputRange, const float Value)", FUNC_TRIVIAL(FMath::GetMappedRangeValueUnclamped));

	// Ease float
	FAngelscriptBinds::BindGlobalFunction("float EaseIn(const float& A, const float& B, float Alpha, float Exp)", [](const float& A, const float& B, float Alpha, float Exp)
	{
		return FMath::Lerp(A, B, FMath::InterpEaseIn<float>(0.f, 1.f, Alpha, Exp));
	});

	FAngelscriptBinds::BindGlobalFunction("float EaseOut(const float& A, const float& B, float Alpha, float Exp)", [](const float& A, const float& B, float Alpha, float Exp)
	{
		return FMath::Lerp(A, B, FMath::InterpEaseOut<float>(0.f, 1.f, Alpha, Exp));
	});
	
	FAngelscriptBinds::BindGlobalFunction("float EaseInOut(const float& A, const float& B, float Alpha, float Exp)", [](const float& A, const float& B, float Alpha, float Exp)
	{
		return FMath::Lerp(A, B, FMath::InterpEaseInOut<float>(0.f, 1.f, Alpha, Exp));
	});

	FAngelscriptBinds::BindGlobalFunction("float SinusoidalIn(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpSinIn<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float SinusoidalOut(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpSinOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float SinusoidalInOut(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpSinInOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float ExpoIn(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpExpoIn<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float ExpoOut(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpExpoOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float ExpoInOut(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpExpoInOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float CircularIn(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpCircularIn<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float CircularOut(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpCircularOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("float CircularInOut(const float& A, const float& B, float Alpha)", [](const float& A, const float& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpCircularInOut<float>(0.f, 1.f, Alpha));
	});


	// Ease Vector
	FAngelscriptBinds::BindGlobalFunction("FVector EaseIn(const FVector& A, const FVector& B, float Alpha, float Exp)", [](const FVector& A, const FVector& B, float Alpha, float Exp)
	{
		return FMath::Lerp(A, B, FMath::InterpEaseIn<float>(0.f, 1.f, Alpha, Exp));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector EaseOut(const FVector& A, const FVector& B, float Alpha, float Exp)", [](const FVector& A, const FVector& B, float Alpha, float Exp)
	{
		return FMath::Lerp(A, B, FMath::InterpEaseOut<float>(0.f, 1.f, Alpha, Exp));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector EaseInOut(const FVector& A, const FVector& B, float Alpha, float Exp)", [](const FVector& A, const FVector& B, float Alpha, float Exp)
	{
		return FMath::Lerp(A, B, FMath::InterpEaseInOut<float>(0.f, 1.f, Alpha, Exp));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector SinusoidalIn(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpSinIn<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector SinusoidalOut(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpSinOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector SinusoidalInOut(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpSinInOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector ExpoIn(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpExpoIn<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector ExpoOut(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpExpoOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector ExpoInOut(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpExpoInOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector CircularIn(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpCircularIn<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector CircularOut(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpCircularOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("FVector CircularInOut(const FVector& A, const FVector& B, float Alpha)", [](const FVector& A, const FVector& B, float Alpha)
	{
		return FMath::Lerp(A, B, FMath::InterpCircularInOut<float>(0.f, 1.f, Alpha));
	});

	FAngelscriptBinds::BindGlobalFunction("bool IsPointInBox(const FVector& Point, const FVector& BoxOrigin, const FVector& BoxExtent)",
	[](const FVector& Point, const FVector& BoxOrigin, const FVector& BoxExtent) -> bool
	{
		return UKismetMathLibrary::IsPointInBox(Point, BoxOrigin, BoxExtent);
	});

	FAngelscriptBinds::BindGlobalFunction("bool IsPointInBoxWithTransform(const FVector& Point, const FTransform& BoxWorldTransform, const FVector& BoxExtent)",
	[](const FVector& Point, const FTransform& BoxWorldTransform, const FVector& BoxExtent) -> bool
	{
		return UKismetMathLibrary::IsPointInBoxWithTransform(Point, BoxWorldTransform, BoxExtent);
	});
});
