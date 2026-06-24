#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"

FAngelscriptBinds::FBind Bind_FHitResult(FAngelscriptBinds::EOrder::Late, []
{
	auto FHitResult_ = FAngelscriptBinds::ExistingClass("FHitResult");

	FHitResult_.Constructor("void f(AActor InActor, UPrimitiveComponent InComponent, const FVector& HitLoc, const FVector& HitNorm)", [](FHitResult* Address, class AActor* InActor, class UPrimitiveComponent* InComponent, FVector const& HitLoc, FVector const& HitNorm)
	{
		new(Address) FHitResult(InActor, InComponent, HitLoc, HitNorm);
	});

	FHitResult_.Property("int FaceIndex", &FHitResult::FaceIndex);

	FHitResult_.Property("float PenetrationDepth", &FHitResult::PenetrationDepth);
	FHitResult_.Property("float Distance", &FHitResult::Distance);
	FHitResult_.Property("float Time", &FHitResult::Time);

	FHitResult_.Property("FVector TraceStart", &FHitResult::TraceStart);
	FHitResult_.Property("FVector TraceEnd", &FHitResult::TraceEnd);
	FHitResult_.Property("FVector ImpactNormal", &FHitResult::ImpactNormal);
	FHitResult_.Property("FVector ImpactPoint", &FHitResult::ImpactPoint);
	FHitResult_.Property("FVector Location", &FHitResult::Location);
	FHitResult_.Property("FVector Normal", &FHitResult::Normal);
	FHitResult_.Property("FName BoneName", &FHitResult::BoneName);

	FHitResult_.Method("void SetComponent(UPrimitiveComponent Comp)", [](FHitResult* HitResult, UPrimitiveComponent* Comp)
	{
		HitResult->Component = Comp;
	});
	
	FHitResult_.Method("UPrimitiveComponent GetComponent() const", [](FHitResult* HitResult)->UPrimitiveComponent*
	{
		return HitResult->GetComponent();
	});

	FHitResult_.Method("AActor GetActor() const", [](FHitResult* HitResult)->AActor*
	{
		return HitResult->GetActor();
	});

	FHitResult_.Method("UPhysicalMaterial GetPhysMaterial() const", [](FHitResult* HitResult)->UPhysicalMaterial*
	{
		return HitResult->PhysMaterial.Get();
	});

	FHitResult_.Method("void SetActor(AActor InActor)", [](FHitResult* HitResult, AActor* InActor)
	{
		HitResult->Actor = InActor;
	});

	FHitResult_.Method("void Reset()", [](FHitResult* HitResult)
	{
		HitResult->Reset();
	});

	FHitResult_.Method("bool GetbBlockingHit() const", [](FHitResult* HitResult)->bool
	{
		return HitResult->bBlockingHit;
	});

	FHitResult_.Method("void SetBlockingHit(bool bIsBlocking)", [](FHitResult* HitResult, bool bIsBlocking)
	{
		HitResult->bBlockingHit = bIsBlocking;
	});

	FHitResult_.Method("bool GetStartPenetrating() const", [](FHitResult* HitResult)->bool
	{
		return HitResult->bStartPenetrating;
	});

	FHitResult_.Method("void SetStartPenetrating(bool bStartedPenetrating)", [](FHitResult* HitResult, bool bStartedPenetrating)
	{
		HitResult->bStartPenetrating = bStartedPenetrating;
	});
});