#include "AngelscriptCodeModule.h"
#include "AngelscriptManager.h"

IMPLEMENT_MODULE(FAngelscriptCodeModule, AngelscriptCode);

void FAngelscriptCodeModule::StartupModule()
{
}

void FAngelscriptCodeModule::ShutdownModule()
{
}

FAngelscriptGetDynamicSpawnLevel& FAngelscriptCodeModule::GetDynamicSpawnLevel()
{
	static FAngelscriptGetDynamicSpawnLevel Delegate;
	return Delegate;
}

FAngelscriptDebugCheckBreakOptions& FAngelscriptCodeModule::GetDebugCheckBreakOptions()
{
	static FAngelscriptDebugCheckBreakOptions Delegate;
	return Delegate;
}

FAngelscriptGetDebugBreakFilters& FAngelscriptCodeModule::GetDebugBreakFilters()
{
	static FAngelscriptGetDebugBreakFilters Delegate;
	return Delegate;
}

FAngelscriptDebugObjectSuffix& FAngelscriptCodeModule::GetDebugObjectSuffix()
{
	static FAngelscriptDebugObjectSuffix Delegate;
	return Delegate;
}

FAngelscriptComponentCreated& FAngelscriptCodeModule::GetComponentCreated()
{
	static FAngelscriptComponentCreated Delegate;
	return Delegate;
}

void FAngelscriptCodeModule::InitializeAngelscript()
{
	static bool bInitialized = false;
	if (bInitialized)
		return;

	bInitialized = true;
	FModuleManager::Get().LoadModuleChecked(TEXT("AngelscriptCode"));
	FAngelscriptManager::Get().Initialize();
}
