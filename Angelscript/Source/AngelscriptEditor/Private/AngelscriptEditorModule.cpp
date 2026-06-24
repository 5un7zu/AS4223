#include "AngelscriptEditorModule.h"
#include "ClassReloadHelper.h"

IMPLEMENT_MODULE(FAngelscriptEditorModule, AngelscriptEditor);

extern void RegisterAngelscriptSourceNavigation();

void FAngelscriptEditorModule::StartupModule()
{
	FClassReloadHelper::Init();
	RegisterAngelscriptSourceNavigation();
}

void FAngelscriptEditorModule::ShutdownModule()
{
}
