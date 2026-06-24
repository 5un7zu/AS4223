#include "Components/SceneComponent.h"

#include "UObject/UObjectThreadContext.h"

#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptBinds.h"

/**
 * Binds default methods that all USceneComponents have
 */
FAngelscriptBinds::FBind Bind_USceneComponent_Base((int32)FAngelscriptBinds::EOrder::Late-1, []
{
	auto USceneComponent_ = FAngelscriptBinds::ExistingClass("USceneComponent");

	USceneComponent_.Method("FVector GetRelativeLocation()", [](USceneComponent* Component)
	{
		return Component->RelativeLocation;
	});

	USceneComponent_.Method("FRotator GetRelativeRotation()", [](USceneComponent* Component)
	{
		return Component->RelativeRotation;
	});

	USceneComponent_.Method("FVector GetRelativeScale3D()", [](USceneComponent* Component)
	{
		return Component->RelativeScale3D;
	});

	USceneComponent_.Method("void SetRelativeLocation(const FVector& NewLocation)",
	[](USceneComponent* Component, const FVector& NewLocation)
	{
		Component->SetRelativeLocation(NewLocation);
	});

	USceneComponent_.Method("void SetRelativeRotation(const FRotator& NewRotation)",
	[](USceneComponent* Component, const FRotator& NewRotation)
	{
		Component->SetRelativeRotation(NewRotation);
	});

	USceneComponent_.Method("void SetRelativeRotation(const FQuat& NewRotation)",
	[](USceneComponent* Component, const FQuat& NewRotation)
	{
		Component->SetRelativeRotation(NewRotation);
	});

	USceneComponent_.Method("void SetRelativeTransform(const FTransform& NewTransform)",
	[](USceneComponent* Component, const FTransform& NewTransform)
	{
		Component->SetRelativeTransform(NewTransform);
	});

	USceneComponent_.Method("void SetRelativeLocationAndRotation(const FVector& NewLocation, const FRotator& Rotation)",
	[](USceneComponent* Component, const FVector& NewLocation, const FRotator& NewRotation)
	{
		Component->SetRelativeLocationAndRotation(NewLocation, NewRotation);
	});

	USceneComponent_.Method("void SetRelativeLocationAndRotation(const FVector& NewLocation, const FQuat& Rotation)",
	[](USceneComponent* Component, const FVector& NewLocation, const FQuat& NewRotation)
	{
		Component->SetRelativeLocationAndRotation(NewLocation, NewRotation);
	});

	USceneComponent_.Method("FQuat GetSocketQuaternion(const FName& SocketName) const",
		[](const USceneComponent* Component, const FName& SocketName)->FQuat
	{
		return Component->GetSocketQuaternion(SocketName);
	});

	USceneComponent_.Method("FQuat GetComponentQuat() const",
		[](const USceneComponent* Component)->FQuat
	{
		return Component->GetComponentQuat();
	});

	USceneComponent_.Method("void AddRelativeLocation(const FVector& DeltaLocation)",
	[](USceneComponent* Component, const FVector& DeltaLocation)
	{
		Component->AddRelativeLocation(DeltaLocation);
	});

	USceneComponent_.Method("void AddRelativeRotation(const FRotator& DeltaRotation)",
	[](USceneComponent* Component, const FRotator& DeltaRotation)
	{
		Component->AddRelativeRotation(DeltaRotation);
	});

	USceneComponent_.Method("void AddRelativeRotation(const FQuat& DeltaRotation)",
	[](USceneComponent* Component, const FQuat& DeltaRotation)
	{
		Component->AddRelativeRotation(DeltaRotation);
	});

	USceneComponent_.Method("void AddLocalOffset(const FVector& DeltaLocation)",
	[](USceneComponent* Component, const FVector& DeltaLocation)
	{
		Component->AddLocalOffset(DeltaLocation);
	});

	USceneComponent_.Method("void AddLocalRotation(const FRotator& DeltaRotation)",
	[](USceneComponent* Component, const FRotator& DeltaRotation)
	{
		Component->AddLocalRotation(DeltaRotation);
	});

	USceneComponent_.Method("void AddLocalRotation(const FQuat& DeltaRotation)",
	[](USceneComponent* Component, const FQuat& DeltaRotation)
	{
		Component->AddLocalRotation(DeltaRotation);
	});

	USceneComponent_.Method("void AddLocalTransform(const FTransform& DeltaTransform)",
	[](USceneComponent* Component, const FTransform& Delta)
	{
		Component->AddLocalTransform(Delta);
	});

	USceneComponent_.Method("void SetWorldLocation(const FVector& NewLocation)",
	[](USceneComponent* Component, const FVector& NewLocation)
	{
		Component->SetWorldLocation(NewLocation);
	});

	USceneComponent_.Method("void SetWorldRotation(const FRotator& NewRotation)",
	[](USceneComponent* Component, const FRotator& NewRotation)
	{
		Component->SetWorldRotation(NewRotation);
	});

	USceneComponent_.Method("void SetWorldRotation(const FQuat& NewRotation)",
	[](USceneComponent* Component, const FQuat& NewRotation)
	{
		Component->SetWorldRotation(NewRotation);
	});

	USceneComponent_.Method("void SetWorldLocationAndRotation(const FVector& NewLocation, const FRotator& Rotation)",
	[](USceneComponent* Component, const FVector& NewLocation, const FRotator& NewRotation)
	{
		Component->SetWorldLocationAndRotation(NewLocation, NewRotation);
	});

	USceneComponent_.Method("void SetWorldLocationAndRotation(const FVector& NewLocation, const FQuat& Rotation)",
	[](USceneComponent* Component, const FVector& NewLocation, const FQuat& NewRotation)
	{
		Component->SetWorldLocationAndRotation(NewLocation, NewRotation);
	});

	USceneComponent_.Method("void SetWorldTransform(const FTransform& NewTransform)",
	[](USceneComponent* Component, const FTransform& NewTransform)
	{
		Component->SetWorldTransform(NewTransform);
	});

	USceneComponent_.Method("void AddWorldOffset(const FVector& DeltaLocation)",
	[](USceneComponent* Component, const FVector& DeltaLocation)
	{
		Component->AddWorldOffset(DeltaLocation);
	});

	USceneComponent_.Method("void AddWorldRotation(const FRotator& DeltaRotation)",
	[](USceneComponent* Component, const FRotator& DeltaRotation)
	{
		Component->AddWorldRotation(DeltaRotation);
	});

	USceneComponent_.Method("void AddWorldRotation(const FQuat& DeltaRotation)",
	[](USceneComponent* Component, const FQuat& DeltaRotation)
	{
		Component->AddWorldRotation(DeltaRotation);
	});

	USceneComponent_.Method("void AddWorldTransform(const FTransform& DeltaTransform)",
	[](USceneComponent* Component, const FTransform& Delta)
	{
		Component->AddWorldTransform(Delta);
	});

	USceneComponent_.Method("void AttachToComponent(USceneComponent Parent, FName SocketName = NAME_None, EAttachmentRule AttachmentRule = EAttachmentRule::SnapToTarget)",
	[](USceneComponent* Component, USceneComponent* Parent, FName SocketName, EAttachmentRule AttachmentRule)
	{
#if WITH_EDITOR
		FUObjectThreadContext& ThreadContext = FUObjectThreadContext::Get();
		if (ThreadContext.IsInConstructor)
		{
			FAngelscriptManager::Throw("Calling AttachToComponent in a default statement is invalid. Please use the 'Attach =' and 'AttachSocket = ' UPROPERTY specifiers instead.");
			return;
		}
#endif
		Component->K2_AttachToComponent(Parent, SocketName, AttachmentRule, AttachmentRule, EAttachmentRule::KeepWorld, false);
	});

	USceneComponent_.Method("void SetbVisualizeComponent(bool bVisualize)",
	[](USceneComponent* Component, bool bVisualize)
	{
#if WITH_EDITORONLY_DATA
		Component->bVisualizeComponent = bVisualize;
#endif
	});

	USceneComponent_.Method("bool IsAttachedTo(USceneComponent Other) const", &USceneComponent::IsAttachedTo);

	USceneComponent_.Method("bool IsAttachedTo(AActor Actor) const",
	[](USceneComponent* Component, AActor* CheckActor)
	{
		USceneComponent* CheckComp = Component;
		while(CheckComp != nullptr)
		{
			if (CheckComp->GetOwner() == CheckActor)
				return true;
			CheckComp = CheckComp->GetAttachParent();
		}

		return false;
	});

	USceneComponent_.Method("FVector GetShapeCenter() const",
		[](USceneComponent* Component)
	{
		return Component->Bounds.Origin;
	});
});