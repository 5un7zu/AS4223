#include "CoreMinimal.h"

#include "GameFramework/Actor.h"
#include "Components/PrimitiveComponent.h"

#include "UObject/UObjectIterator.h"
#include "UObject/Class.h"

#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptBinds.h"


FAngelscriptBinds::FBind Bind_UPrimitiveComponent([]
{
	FAngelscriptBinds Binds = FAngelscriptBinds::ExistingClass("UPrimitiveComponent");

	Binds.Method("FVector GetBoundingBoxExtents() const", [](const UPrimitiveComponent* Component)->FVector
	{
		return Component->GetCollisionShape().GetExtent();
	});
});