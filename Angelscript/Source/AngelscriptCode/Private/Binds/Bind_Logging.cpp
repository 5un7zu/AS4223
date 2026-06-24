#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Kismet/KismetSystemLibrary.h"

FAngelscriptBinds::FBind Bind_Logging([]
{
	FAngelscriptBinds::BindGlobalFunction("void Log(const FString& Text)", [](const FString& Text)
	{
		UE_LOG(Angelscript, Log, TEXT("%s"), *Text);
	});

	FAngelscriptBinds::BindGlobalFunction("void LogInfo(const FString& Text)", [](const FString& Text)
	{
		UE_LOG(Angelscript, Log, TEXT("[Information] %s"), *Text);
	});

	FAngelscriptBinds::BindGlobalFunction("void Error(const FString& Text)", [](const FString& Text)
	{
		UE_LOG(Angelscript, Error, TEXT("%s"), *Text);
	});

	FAngelscriptBinds::BindGlobalFunction("void Warning(const FString& Text)", [](const FString& Text)
	{
		UE_LOG(Angelscript, Warning, TEXT("%s"), *Text);
	});

	FAngelscriptBinds::BindGlobalFunction("void Throw(const FString& Text)", [](const FString& Text)
	{
		FAngelscriptManager::Throw(TCHAR_TO_ANSI(*Text));
	});

	FAngelscriptBinds::BindGlobalFunction("void Print(const FString& Text, float Duration = 0.f, FLinearColor Color = FLinearColor::LucBlue)",
	[](const FString& Text, float Duration, FLinearColor Color)
	{
		UKismetSystemLibrary::PrintString(FAngelscriptManager::CurrentWorldContext, Text, true, true, Color, Duration);
	});

	FAngelscriptBinds::BindGlobalFunction("void PrintFromObject(UObject WorldContextObject, const FString& Text, float Duration = 0.f, FLinearColor Color = FLinearColor::LucBlue)",
	[](UObject* WorldContextObject, const FString& Text, float Duration, FLinearColor Color)
	{
		UKismetSystemLibrary::PrintString(WorldContextObject, Text, true, true, Color, Duration);
	});

	FAngelscriptBinds::BindGlobalFunction("void PrintToScreen(const FString& Text, float Duration = 0.f, FLinearColor Color = FLinearColor::LucBlue)",
	[](const FString& Text, float Duration, FLinearColor Color)
	{
		UKismetSystemLibrary::PrintString(FAngelscriptManager::CurrentWorldContext, Text, true, false, Color, Duration);
	});

	FAngelscriptBinds::BindGlobalFunction("void PrintWarning(const FString& Text, float Duration = 8.f, FLinearColor Color = FLinearColor::Yellow)",
	[](const FString& Text, float Duration, FLinearColor Color)
	{
	 	const FString& WarningText = FString::Printf(TEXT("[Warning] ")) + Text;
		UKismetSystemLibrary::PrintString(FAngelscriptManager::CurrentWorldContext, WarningText, true, true, Color, Duration);
	});

	FAngelscriptBinds::BindGlobalFunction("void PrintError(const FString& Text, float Duration = 8.f, FLinearColor Color = FLinearColor::Red)",
	[](const FString& Text, float Duration, FLinearColor Color)
	{
	 	const FString& ErrorText = FString::Printf(TEXT("[Error] ")) + Text;
		UKismetSystemLibrary::PrintString(FAngelscriptManager::CurrentWorldContext, ErrorText, true, true, Color, Duration);
	});
});