#pragma once
#include "CoreMinimal.h"
#include "AngelscriptInclude.h"
#include <cmath>

#include "Kismet/KismetMathLibrary.h"

#include "StartAngelscriptHeaders.h"
#include "as_scriptfunction.h"
#include "as_callfunc.h"
#include "as_typeinfo.h"
#include "as_context.h"
#include "as_scriptengine.h"
#include "as_scriptobject.h"
#include "EndAngelscriptHeaders.h"

#ifdef _MSC_VER
// Disable some warnings we dgaf about in static jit
#pragma warning(disable : 4102)
#pragma warning(disable : 4191)
#endif

enum class EJITException : uint8
{
	NullPointer,
	Div0,
	Overflow,
	UnboundFunction,
	OutOfBounds,
};

struct ANGELSCRIPTCODE_API FStaticJITFunction
{
	FStaticJITFunction(const FGuid& FunctionGuid, int32 JitEntry, asJITFunction Function);

	static void ScriptCallLineCallback(asSVMRegisters* Registers);
	static void ScriptFinishConstruct(asSVMRegisters* Registers, asIScriptObject* Object, asITypeInfo* TypeInfo);
	static void SetException(asSVMRegisters* Registers, EJITException Exception);

	FORCEINLINE static bool ScriptCallSystem(asSVMRegisters* Registers, asCScriptFunction* Function, asDWORD*& l_sp)
	{
		l_sp += CallSystemFunction(Function->id, (asCContext*)Registers->ctx);
		return ((asCContext*)Registers->ctx)->m_status == asEXECUTION_ACTIVE;
	}
};

struct FScopeInformSystemFunction
{
	asIScriptFunction* PrevActiveFunction;
	asCThreadLocalData* TLD;

	FORCEINLINE FScopeInformSystemFunction(asIScriptFunction* ScriptFunc)
	{
		TLD = asCThreadManager::GetLocalData();
		PrevActiveFunction = TLD->activeFunction;
		TLD->activeFunction = ScriptFunc;
	}

	FORCEINLINE ~FScopeInformSystemFunction()
	{
		TLD->activeFunction = PrevActiveFunction;
	}
};

template<typename T>
struct TAutoDereference
{
	T* Ptr;

	TAutoDereference(T* InPtr)
		: Ptr(InPtr)
	{}

	TAutoDereference(T& InPtr)
		: Ptr(&InPtr)
	{}

	FORCEINLINE operator T&()
	{
		return *Ptr;
	}

	FORCEINLINE operator T*()
	{
		return Ptr;
	}
};

#define SCRIPT_CALLSTACK_FRAME_SIZE 10

#define INIT_REGS() \
	auto l_bc_entry = Registers->programPointer;\
	auto l_sp = Registers->stackPointer;\
	auto l_fp = Registers->stackFramePointer;

#define SKIP_JIT_ENTRY_INSTR() 

#define RETURN_REGS(bc_offset) \
	Registers->programPointer = l_bc_entry + bc_offset;\
	Registers->stackPointer = l_sp;

#define RECOPY_REGS() \
	l_sp = Registers->stackPointer;\
	l_fp = Registers->stackFramePointer;

#define RETURN_FP()\
	Registers->stackFramePointer = l_fp;

#define INIT_VALUE_REGISTER()\
	auto l_valueRegister = Registers->valueRegister;

#define RETURN_VALUE_REGISTER()\
	Registers->valueRegister = l_valueRegister;

#define RECOPY_VALUE_REGISTER()\
	l_valueRegister = Registers->valueRegister;

#define INIT_OBJECT_REGISTER()\
	auto l_objectRegister = Registers->objectRegister;\
	auto l_objectType = Registers->objectType;

#define RETURN_OBJECT_REGISTER()\
	Registers->objectRegister = l_objectRegister;\
	Registers->objectType = l_objectType;

#define RECOPY_OBJECT_REGISTER()\
	l_objectRegister = Registers->objectRegister;\
	l_objectType = Registers->objectType;

#define V_ADDRESS(frame_offset) (l_fp - frame_offset)

#define SCRIPT_CONTEXT ((asCContext*)Registers->ctx)
#define SCRIPT_ENGINE (((asCContext*)Registers->ctx)->m_engine)

#define SCRIPT_LINECALLBACK() \
	FStaticJITFunction::ScriptCallLineCallback(Registers);

#define SCRIPT_CALL_SYSTEM(Function) FStaticJITFunction::ScriptCallSystem(Registers, Function, l_sp)

#define SCRIPT_COMPILE_SUSPENDS (!UE_BUILD_TEST && !UE_BUILD_SHIPPING && PLATFORM_WINDOWS)

#define SCRIPT_NULL_POINTER_EXCEPTION() \
	FStaticJITFunction::SetException(Registers, EJITException::NullPointer);

#define SCRIPT_FINISH_CONSTRUCT(Object, TypeInfo) \
	FStaticJITFunction::ScriptFinishConstruct(Registers, Object, TypeInfo);

#define SCRIPT_DIV0_EXCEPTION() \
	FStaticJITFunction::SetException(Registers, EJITException::Div0);

#define SCRIPT_OVERFLOW_EXCEPTION() \
	FStaticJITFunction::SetException(Registers, EJITException::Overflow);

#define SCRIPT_UNBOUND_EXCEPTION() \
	FStaticJITFunction::SetException(Registers, EJITException::UnboundFunction);

#define SCRIPT_OUT_OF_BOUNDS_EXCEPTION() \
	FStaticJITFunction::SetException(Registers, EJITException::OutOfBounds);

#if PLATFORM_WINDOWS || PLATFORM_XBOXONE
#define SCRIPT_ASSUME_NOT_NULL(V) __assume(V != 0);
#elif PLATFORM_PS4
#define SCRIPT_ASSUME_NOT_NULL(V) __builtin_assume(V != 0);
#else
#define SCRIPT_ASSUME_NOT_NULL(V) 
#endif

//#define SCRIPT_DROPPED_TO_VM() ensure(false);
#define SCRIPT_DROPPED_TO_VM() 
