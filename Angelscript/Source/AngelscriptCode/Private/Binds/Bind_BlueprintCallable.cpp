#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptDocs.h"

#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include "Helper_FunctionSignature.h"

// Bind a native function to angelscript, provided all
// argument and return types are known as FAngelscriptTypes.
static const FName NAME_Function_DeprecatedFunction("DeprecatedFunction");
static const FName NAME_Function_NotInAngelscript("NotInAngelscript");
static const FName NAME_Function_BlueprintInternalUseOnly("BlueprintInternalUseOnly");
void BindBlueprintCallable(TSharedRef<FAngelscriptType> InType, UFunction* Function, FAngelscriptMethodBind& DBBind)
{
#if !AS_USE_BIND_DB
	// Don't bind functions that aren't native
	if (!Function->HasAnyFunctionFlags(FUNC_Native))
		return;

	// Don't bind functions that are deprecated
	if (Function->HasMetaData(NAME_Function_DeprecatedFunction))
		return;

	// Specifically excluded functions are not bound
	if (Function->HasMetaData(NAME_Function_NotInAngelscript))
		return;

	// BlueprintInternalUseOnly functions are not bound
	if (Function->HasMetaData(NAME_Function_BlueprintInternalUseOnly))
		return;
#endif

	UClass* OwningClass = CastChecked<UClass>(Function->GetOuter());
	FGenericFuncPtr* DirectNativePointer = OwningClass->GenericFuncPtrMap.Find(Function->GetFName());

	// Don't bind functions without a native pointer
	if (DirectNativePointer == nullptr)
		return;
	if (!DirectNativePointer->IsBound())
		return;

#if AS_USE_BIND_DB
	FAngelscriptFunctionSignature Signature;
	Signature.InitFromDB(InType, Function, DBBind, /* bInitTypes= */ false);

#elif !AS_USE_BIND_DB
	FAngelscriptFunctionSignature Signature(InType, Function);

	// Don't bind things that have types that are unknown to us
	if (!Signature.bAllTypesValid)
		return;
#endif

	// FGenericFuncPtr is a copy of asSFuncPtr, so do a direct memcpy
	asSFuncPtr ASFuncPtr;
	static_assert(sizeof(asSFuncPtr) == sizeof(FGenericFuncPtr), "FGenericFuncPtr must be the same struct as asSFuncPtr");
	FMemory::Memcpy(&ASFuncPtr, DirectNativePointer, sizeof(asSFuncPtr));

	// Actually bind into angelscript engine
	if (Signature.bStaticInScript)
	{
		// Some functions have a meta tag to put them in global scope
		if (Signature.bGlobalScope)
		{
			int GlobalFunctionId = FAngelscriptBinds::BindGlobalFunction(Signature.Declaration, ASFuncPtr);
			Signature.ModifyScriptFunction(GlobalFunctionId);
		}

		// Static functions should be bound as a global function in a namespace
		FAngelscriptBinds::FNamespace ns(Signature.ClassName);
		int FunctionId = FAngelscriptBinds::BindGlobalFunction(Signature.Declaration, ASFuncPtr);
		Signature.ModifyScriptFunction(FunctionId);
	}
	else if (Signature.bStaticInUnreal)
	{
		// This is a static function converted through mixin to a script member function
		int FunctionId = FAngelscriptBinds::BindMethodDirect(
			Signature.ClassName,
			Signature.Declaration, ASFuncPtr,
			asCALL_CDECL_OBJFIRST);
		Signature.ModifyScriptFunction(FunctionId);
	}
	else
	{
		// Member methods should be bound as THISCALL
		int FunctionId = FAngelscriptBinds::BindMethodDirect(
			InType->GetAngelscriptTypeName(),
			Signature.Declaration, ASFuncPtr);
		Signature.ModifyScriptFunction(FunctionId);
	}

#if AS_CAN_GENERATE_JIT
#if AS_USE_BIND_DB
	SCRIPT_NATIVE_UFUNCTION(Function, FPackageName::ObjectPathToObjectName(DBBind.UnrealPath));
#else
	SCRIPT_NATIVE_UFUNCTION(Function, Function->GetName());
#endif
#endif

#if !AS_USE_BIND_DB
	Signature.WriteToDB(DBBind);
#endif
}