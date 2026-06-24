#include "AngelscriptTestCommandlet.h"
#include "AngelscriptManager.h"

int32 UAngelscriptTestCommandlet::Main(const FString& Params)
{
	// Angelscript is always compiled when running any commandlet,
	// so all we have to do is return the right exit status with
	// whether the compile succeeded or not! EZPZ
	return FAngelscriptManager::Get().bDidInitialCompileSucceed ? 0 : 1;
}