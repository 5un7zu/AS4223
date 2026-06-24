#include "Engine/Engine.h"
#include "Engine/World.h"

#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptBinds.h"

FAngelscriptBinds::FBind Bind_World((int32)FAngelscriptBinds::EOrder::Late, []
{
	FAngelscriptBinds::BindGlobalVariable("UObject WorldContext", &FAngelscriptManager::CurrentWorldContext);
	FAngelscriptBinds::BindGlobalFunction("UWorld GetCurrentWorld()",
	[]() -> UWorld*
	{
		return GEngine->GetWorldFromContextObject(FAngelscriptManager::CurrentWorldContext, EGetWorldErrorMode::ReturnNull);
	});

	auto UWorld_ = FAngelscriptBinds::ExistingClass("UWorld");
	UWorld_.Method("bool IsGameWorld()", METHOD_TRIVIAL(UWorld, IsGameWorld));
	UWorld_.Method("bool ServerTravel(const FString& FURL, bool bAbsolute, bool bShouldSkipGameNotify)", METHOD_TRIVIAL(UWorld, ServerTravel));
	
	UWorld_.Method("float GetTimeSeconds() const", METHOD_TRIVIAL(UWorld, GetTimeSeconds));
	UWorld_.Method("float GetUnpausedTimeSeconds() const", METHOD_TRIVIAL(UWorld, GetUnpausedTimeSeconds));
	UWorld_.Method("float GetRealTimeSeconds() const", METHOD_TRIVIAL(UWorld, GetRealTimeSeconds));
	UWorld_.Method("float GetAudioTimeSeconds() const", METHOD_TRIVIAL(UWorld, GetAudioTimeSeconds));
	UWorld_.Method("float GetDeltaSeconds() const", METHOD_TRIVIAL(UWorld, GetDeltaSeconds));

	FAngelscriptBinds::BindGlobalVariable("int GFrameNumber", &GFrameNumber);
});
