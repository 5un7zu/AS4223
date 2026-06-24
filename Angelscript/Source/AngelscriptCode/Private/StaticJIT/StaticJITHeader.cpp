#include "StaticJIT/StaticJITHeader.h"
#include "AngelscriptStaticJIT.h"

#include "StartAngelscriptHeaders.h"
#include "as_context.h"
#include "as_scriptengine.h"
#include "as_scriptobject.h"
#include "as_callfunc.h"
#include "as_texts.h"
#include "EndAngelscriptHeaders.h"

FStaticJITFunction::FStaticJITFunction(const FGuid& FunctionGuid, int32 JitEntry, asJITFunction FunctionPtr)
{
	auto& JITDatabase = FJITDatabase::Get();

	TArray<asJITFunction>& EntryArray = JITDatabase.Functions.FindOrAdd(FunctionGuid);
	EntryArray.SetNumZeroed(JitEntry+1);
	EntryArray[JitEntry] = FunctionPtr;
}

void FStaticJITFunction::ScriptCallLineCallback(asSVMRegisters* Registers)
{
	if (((asCContext*)Registers->ctx)->m_lineCallback)
		((asCContext*)Registers->ctx)->CallLineCallback();
}

void FStaticJITFunction::SetException(asSVMRegisters* Registers, EJITException Exception)
{
	if (Exception == EJITException::NullPointer)
		((asCContext*)Registers->ctx)->SetInternalException(TXT_NULL_POINTER_ACCESS);
	else if (Exception == EJITException::Div0)
		((asCContext*)Registers->ctx)->SetInternalException(TXT_DIVIDE_BY_ZERO);
	else if (Exception == EJITException::Overflow)
		((asCContext*)Registers->ctx)->SetInternalException(TXT_DIVIDE_OVERFLOW);
	else if (Exception == EJITException::UnboundFunction)
		((asCContext*)Registers->ctx)->SetInternalException(TXT_UNBOUND_FUNCTION);
	else if (Exception == EJITException::OutOfBounds)
		((asCContext*)Registers->ctx)->SetInternalException("Index out of bounds.");
	else
		((asCContext*)Registers->ctx)->SetInternalException("Unknown exception.");
}

void FStaticJITFunction::ScriptFinishConstruct(asSVMRegisters* Registers, asIScriptObject* Object, asITypeInfo* TypeInfo)
{
	auto* Engine = (asCScriptEngine*)((asCContext*)Registers->ctx)->m_engine;
	Engine->FinishConstructObject(Object, TypeInfo);
}
