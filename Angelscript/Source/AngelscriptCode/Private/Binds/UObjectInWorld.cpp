#include "UObjectInWorld.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

UWorld* UObjectInWorld::GetWorld() const
{
	return World;
}

void UObjectInWorld::SetWorld(UWorld* InWorld)
{
	World = InWorld;
}

void UObjectInWorld::SetWorldContext(UObject* WorldContext)
{
	World = GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull);
}