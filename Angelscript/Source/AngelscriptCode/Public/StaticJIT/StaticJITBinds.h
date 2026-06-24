#pragma once
#include "CoreMinimal.h"
#include "StaticJITConfig.h"

#if AS_CAN_GENERATE_JIT

struct FAngelscriptBinds;
struct FNativeFunctionContext;

struct FNativeFunctionCall
{
	FString CallCode;
	FString ReturnValue;
	FString Header;
	bool bHandledReturnValue = false;
};

struct ANGELSCRIPTCODE_API FScriptFunctionNativeForm
{
	virtual ~FScriptFunctionNativeForm() {}
	virtual FNativeFunctionCall GenerateCall(FNativeFunctionContext& Context) const { return FNativeFunctionCall{}; };
	virtual bool ShouldIgnoreObjectArgument() const { return false; }
	virtual bool IsTrivialFunction() const { return false; }
	virtual bool CanCallNative(const FNativeFunctionContext& Context) const { return true; }

	virtual bool CanCallCustom(const FNativeFunctionContext& Context) const { return false; }
	virtual bool ShouldCustomLookupScriptFunction(const FNativeFunctionContext& Context) const { return false; }
	virtual FNativeFunctionCall GenerateCustomCall(FNativeFunctionContext& Context, struct FStaticJITContext& JITContext) const { return FNativeFunctionCall{}; }

	static FScriptFunctionNativeForm* GetNativeForm(class asIScriptFunction* ScriptFunction);

	static void BindNativeConstructor(FAngelscriptBinds& Binds, const ANSICHAR* Name, bool bTrivial, const ANSICHAR* CustomForm = nullptr);
	static void BindNativeDestructor(FAngelscriptBinds& Binds, const ANSICHAR* Name, bool bTrivial);
	static void BindNativeUObjectCast(FAngelscriptBinds& Binds, const FString& TargetType, bool bGuaranteed);
	static void BindNativeAssignment(FAngelscriptBinds& Binds, const ANSICHAR* Name, bool bTrivial);
	static void BindNativeMethod(FAngelscriptBinds& Binds, const ANSICHAR* Name, bool bTrivial);
	static void BindNativeFunction(const ANSICHAR* Name, bool bTrivial);
	static void BindUFunction(class UFunction* Function, const FString& Name);

	static void BindTArrayNum(FAngelscriptBinds& Binds);
	static void BindTArrayIndex(FAngelscriptBinds& Binds);
	static void BindTArrayIteratorProceed(FAngelscriptBinds& Binds);
};

#define SCRIPT_NATIVE_CONSTRUCTOR(Binds, Name) FScriptFunctionNativeForm::BindNativeConstructor(Binds, Name, false);
#define SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(Binds, Name) FScriptFunctionNativeForm::BindNativeConstructor(Binds, Name, true);
#define SCRIPT_TRIVIAL_NATIVE_DESTRUCTOR(Binds, Name) FScriptFunctionNativeForm::BindNativeDestructor(Binds, Name, true);
#define SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR_CUSTOMFORM(Binds, Name, CustomForm) FScriptFunctionNativeForm::BindNativeConstructor(Binds, Name, true, CustomForm);
#define SCRIPT_TRIVIAL_NATIVE_ASSIGNMENT(Binds, Name) FScriptFunctionNativeForm::BindNativeAssignment(Binds, Name, true);
#define SCRIPT_TRIVIAL_NATIVE_UOBJECT_CAST(Binds, TargetType, Guaranteed) FScriptFunctionNativeForm::BindNativeUObjectCast(Binds, TargetType, Guaranteed);
#define SCRIPT_NATIVE_METHOD(Binds, Name, Trivial) FScriptFunctionNativeForm::BindNativeMethod(Binds, Name, Trivial);
#define SCRIPT_NATIVE_FUNCTION(Name, Trivial) FScriptFunctionNativeForm::BindNativeFunction(Name, Trivial);
#define SCRIPT_NATIVE_UFUNCTION(UnrealFunction, Name) FScriptFunctionNativeForm::BindUFunction(UnrealFunction, Name)
#define SCRIPT_NATIVE_TARRAY_NUM(Binds) FScriptFunctionNativeForm::BindTArrayNum(Binds)
#define SCRIPT_NATIVE_TARRAY_INDEX(Binds) FScriptFunctionNativeForm::BindTArrayIndex(Binds)
#define SCRIPT_NATIVE_TARRAY_ITERATOR_PROCEED(Binds) FScriptFunctionNativeForm::BindTArrayIteratorProceed(Binds)

#else // AS_CAN_GENERATE_JIT

#define SCRIPT_NATIVE_CONSTRUCTOR(Binds, Name)
#define SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR(Binds, Name)
#define SCRIPT_TRIVIAL_NATIVE_DESTRUCTOR(Binds, Name)
#define SCRIPT_TRIVIAL_NATIVE_CONSTRUCTOR_CUSTOMFORM(Binds, Name, CustomForm)
#define SCRIPT_TRIVIAL_NATIVE_ASSIGNMENT(Binds, Name)
#define SCRIPT_TRIVIAL_NATIVE_UOBJECT_CAST(Binds, TargetType, Guaranteed)
#define SCRIPT_NATIVE_METHOD(Binds, Name, Trivial)
#define SCRIPT_NATIVE_FUNCTION(Name, Trivial) 
#define SCRIPT_NATIVE_UFUNCTION(UnrealFunction)
#define SCRIPT_NATIVE_TARRAY_NUM(Binds) 
#define SCRIPT_NATIVE_TARRAY_INDEX(Binds) 
#define SCRIPT_NATIVE_TARRAY_ITERATOR_PROCEED(Binds) 

#endif // AS_CAN_GENERATE_JIT