#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "GameDelegates.h"

#include "UObject/UObjectIterator.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"

static void ASDebugBreak()
{
	volatile TArray<FString> ScriptCallstack = FAngelscriptManager::GetAngelscriptCallstack();
	if (FAngelscriptManager::TryBreakpointAngelscriptDebugging())
		return;

	UE_DEBUG_BREAK();
}

static int32 GEndPlayMapCount = 0;

static bool ASShouldBreakEnsure(const FString& Position)
{
#if DO_CHECK && !USING_CODE_ANALYSIS
	static TMap<FString, int32> PoppedEnsures;
	int32* PreviousPop = PoppedEnsures.Find(Position);
	const bool bShouldBreak = (PreviousPop == nullptr) || (*PreviousPop != GEndPlayMapCount);
	if (bShouldBreak)
		PoppedEnsures.Add(Position, GEndPlayMapCount);
	return bShouldBreak;
#else
	return false;
#endif
}

FAngelscriptBinds::FBind Bind_Debugging([]
{
#if WITH_EDITOR
	FGameDelegates::Get().GetEndPlayMapDelegate().AddLambda([] {
		GEndPlayMapCount += 1;
	});
#endif

	FAngelscriptBinds::BindGlobalFunction("void DebugBreak()", &ASDebugBreak);

	FAngelscriptBinds::BindGlobalFunction("bool ensure(bool Condition)", [](bool Condition) -> bool
	{
		if (!Condition)
		{
			FString Position = FAngelscriptManager::GetAngelscriptExecutionPosition();
			if(ASShouldBreakEnsure(Position))
				ASDebugBreak();
		}
		return Condition;
	});

	FAngelscriptBinds::BindGlobalFunction("bool ensure(bool Condition, const FString& Message)",
	[](bool Condition, const FString& Message) -> bool
	{
#if DO_CHECK
		if (!Condition)
		{
			FString Position = FAngelscriptManager::GetAngelscriptExecutionPosition();
			if (ASShouldBreakEnsure(Position))
			{
				UE_LOG(Angelscript, Error, TEXT("Ensure condition failed: %s"), *Message);
				ASDebugBreak();
			}
		}
#endif
		return Condition;
	});

	FAngelscriptBinds::BindGlobalFunction("bool ensureAlways(bool Condition)", [](bool Condition) -> bool
	{
#if DO_CHECK
		if (!Condition)
		{
			ASDebugBreak();
		}
#endif
		return Condition;
	});

	FAngelscriptBinds::BindGlobalFunction("bool ensureAlways(bool Condition, const FString& Message)",
	[](bool Condition, const FString& Message) -> bool
	{
#if DO_CHECK
		if (!Condition)
		{
			FString Position = FAngelscriptManager::GetAngelscriptExecutionPosition();
			if (ASShouldBreakEnsure(Position))
			{
				UE_LOG(Angelscript, Error, TEXT("Ensure condition failed: %s"), *Message);
				ASDebugBreak();
			}
		}
#endif
		return Condition;
	});

	FAngelscriptBinds::BindGlobalFunction("void throw(const FString& Message)",
	[](const FString& Message)
	{
		FAngelscriptManager::Throw(TCHAR_TO_ANSI(*Message));
	});
});
