#include "AngelscriptBytecodes.h"
#if AS_CAN_GENERATE_JIT
#include "StaticJIT/StaticJITBinds.h"
#include "AngelscriptType.h"
#include "AngelscriptManager.h"

#include "StartAngelscriptHeaders.h"
#include "as_scriptfunction.h"
#include "as_callfunc.h"
#include "as_objecttype.h"
#include "EndAngelscriptHeaders.h"

static FAngelscriptBytecode UnimplementedBytecode;

TMap<asEBCInstr, FAngelscriptBytecode*>& FAngelscriptBytecode::GetBytecodeMap()
{
	static TMap<asEBCInstr, FAngelscriptBytecode*> Map;
	return Map;
}

FAngelscriptBytecode& FAngelscriptBytecode::GetBytecode(asEBCInstr Instr)
{
	FAngelscriptBytecode** Bytecode = GetBytecodeMap().Find(Instr);
	if (Bytecode == nullptr)
		return UnimplementedBytecode;
	check(*Bytecode != nullptr);
	return **Bytecode;
}

struct FScriptSystemCall
{
	asCScriptFunction* ScriptFunction;
	asSSystemFunctionInterface* SysFunc;

	bool bHaveNativeFunction = false;
	bool bAllTypesHaveNatives = false;
	bool bAllTypesHaveGenerics = false;
	bool bIsTrivialFunction = false;

	FScriptFunctionNativeForm* NativeForm = nullptr;
	
	enum class ELookupType
	{
		PtrArg,
		IdArg,
		IdArg_AfterPtr,
	};

	FResolvedNativeType ObjectType;
	FResolvedNativeType ReturnType;
	TArray<FResolvedNativeType> ArgumentTypes;
	ELookupType Type;

	FScriptSystemCall(asIScriptFunction* InFunction, ELookupType InType)
		: ScriptFunction((asCScriptFunction*)InFunction)
		, Type(InType)
	{
		SysFunc = ScriptFunction->sysFuncIntf;
	}

	int32 GetUsageFlags()
	{
		int32 Flags = 0;
		if (ScriptFunction->returnType.IsValid() && ScriptFunction->returnType.GetTokenType() != ttVoid)
		{
			if ((ScriptFunction->returnType.IsObject() || ScriptFunction->returnType.IsFuncdef()) && !ScriptFunction->returnType.IsReference())
			{
				if (ScriptFunction->returnType.IsObjectHandle())
				{
					Flags |= BU_l_objectRegister;
				}
			}
			else
			{
				Flags |= BU_l_valueRegister;
			}
		}
		return Flags;
	}

	void MakeCall(FStaticJITContext& Context)
	{
		FNativeFunctionContext NativeContext;
		NativeContext.LastPushedTypeInfo = Context.LastPushedTypeInfo;

		// Comment the actual call we're doing
		Context.Line("// {0}", ScriptFunction->GetDeclaration(true, true, true, false));

		// See if we have a native form for this function
		FindNativeForm();

		// Analyze arguments and determine what to do
		AnalyzeArgumentTypes();

		// Fill native context types
		NativeContext.ArgumentTypes = ArgumentTypes;
		NativeContext.ReturnType = ReturnType;
		NativeContext.ObjectType = ObjectType;

		// Check if we satisfy all condition to make a fully native function call
		bool bCanMakeNativeCall = bHaveNativeFunction && bAllTypesHaveNatives && NativeForm->CanCallNative(NativeContext);
		bool bCanMakeCustomCall = NativeForm != nullptr && NativeForm->CanCallCustom(NativeContext);

		// Proceed to the actual call method to use
		if (bCanMakeCustomCall)
		{
			MakeCustomCall(Context, NativeContext);
		}
		else if (bCanMakeNativeCall)
		{
			MakeNativeCall(Context, NativeContext);
		}
		else if (bAllTypesHaveGenerics && SupportsCallingConventionForGeneric())
		{
			MakePointerCall(Context);
		}
		else
		{
			MakeDynamicCall(Context);
		}
	}

	bool SupportsCallingConventionForGeneric()
	{
		switch (SysFunc->callConv)
		{
		case ICC_CDECL:
		case ICC_CDECL_RETURNINMEM:
		case ICC_CDECL_OBJFIRST:
		case ICC_CDECL_OBJFIRST_RETURNINMEM:
		case ICC_CDECL_OBJLAST:
		case ICC_CDECL_OBJLAST_RETURNINMEM:
		case ICC_THISCALL:
		case ICC_THISCALL_RETURNINMEM:
		case ICC_VIRTUAL_THISCALL:
		case ICC_VIRTUAL_THISCALL_RETURNINMEM:
			return true;
		default:
			return false;
		}
	}

	bool HasObjectPointer()
	{
		switch (SysFunc->callConv)
		{
		case ICC_CDECL_OBJFIRST:
		case ICC_CDECL_OBJFIRST_RETURNINMEM:
		case ICC_CDECL_OBJLAST:
		case ICC_CDECL_OBJLAST_RETURNINMEM:
		case ICC_THISCALL:
		case ICC_THISCALL_RETURNINMEM:
		case ICC_VIRTUAL_THISCALL:
		case ICC_VIRTUAL_THISCALL_RETURNINMEM:
			return true;
		default:
			return false;
		}
	}

	bool IsMethod()
	{
		switch (SysFunc->callConv)
		{
		case ICC_THISCALL:
		case ICC_THISCALL_RETURNINMEM:
		case ICC_VIRTUAL_THISCALL:
		case ICC_VIRTUAL_THISCALL_RETURNINMEM:
			return true;
		default:
			return false;
		}
	}

	bool HasObjectPointerFirst()
	{
		switch (SysFunc->callConv)
		{
		case ICC_CDECL_OBJFIRST:
		case ICC_CDECL_OBJFIRST_RETURNINMEM:
			return true;
		default:
			return false;
		}
	}

	bool HasObjectPointerLast()
	{
		switch (SysFunc->callConv)
		{
		case ICC_CDECL_OBJLAST:
		case ICC_CDECL_OBJLAST_RETURNINMEM:
			return true;
		default:
			return false;
		}
	}

	bool ShouldInformSystemFunction()
	{
		if (bIsTrivialFunction)
			return false;
		if (ScriptFunction->userData != 0)
			return true;
		if (ScriptFunction->GetObjectType() != nullptr)
		{
			if (ScriptFunction->GetObjectType()->GetSubTypeCount() != 0)
				return true;
		}
		return false;
	}

	void LookupScriptFunc(FStaticJITContext& Context)
	{
		switch (Type)
		{
		case ELookupType::PtrArg:
			Context.Line("  asCScriptFunction* ScriptFunc = (asCScriptFunction*){0};", Context.BCValue_Ptr());
		break;
		case ELookupType::IdArg:
			Context.Line("  int FunctionId = (int){0};", Context.BCValue_DWord());
			Context.Line("  asCScriptFunction* ScriptFunc = SCRIPT_ENGINE->scriptFunctions[FunctionId];");
		break;
		case ELookupType::IdArg_AfterPtr:
			Context.Line("  int FunctionId = (int){0};", Context.BCValue_DWord(2));
			Context.Line("  asCScriptFunction* ScriptFunc = SCRIPT_ENGINE->scriptFunctions[FunctionId];");
		break;
		}
	}

	bool NeedNativeScriptFuncLookup()
	{
		if (ShouldInformSystemFunction())
			return true;
		if (SysFunc->cleanArgs.GetLength() != 0)
			return true;
		if (ScriptFunction->returnType.IsValid() && ScriptFunction->returnType.GetTokenType() != ttVoid)
		{
			if ((ScriptFunction->returnType.IsObject() || ScriptFunction->returnType.IsFuncdef()) && !ScriptFunction->returnType.IsReference())
			{
				if (ScriptFunction->returnType.IsObjectHandle())
				{
					return true;
				}
			}
		}
		return false;
	}

	void MakeNativeCall(FStaticJITContext& Context, FNativeFunctionContext& NativeContext)
	{
		if (!bIsTrivialFunction)
			Context.Line("RETURN_REGS({0});", Context.GetBCOffset());

		AddNativeHeaders(Context);

		Context.Line("{");
		if (NeedNativeScriptFuncLookup())
			LookupScriptFunc(Context);

		// Determine type for return value
		bool bHaveReturnValue = ReturnType.HasNativeForm();
		FString ReturnNativeForm = ReturnType.GetNativeForm();

		int32 StackOffset = 0;
		int32 BaseOffset = 0;
		int32 ReturnValueOffset = 0;

		// Find the object pointer to call object functions on
		FString NativeObjectType;
		FString NativeObjectName;

		if (HasObjectPointer())
		{
			check(SysFunc->auxiliary == nullptr);
			
			NativeObjectType = ObjectType.GetNativeForm();
			NativeObjectName = NativeObjectType;

			if (!NativeObjectType.EndsWith(TEXT("*")))
				NativeObjectType += TEXT("*");
			else
				NativeObjectName.RemoveFromEnd(TEXT("*"));

			Context.Line("  {0} Object = *({0}*){1};", NativeObjectType, Context.StackAddress_At(StackOffset));
			Context.Line("  if(Object == nullptr)");
			Context.Line("  {");
			Context.SyncForException();
			Context.Line("  SCRIPT_NULL_POINTER_EXCEPTION();");
			Context.Line("  return false;");
			Context.Line("  }");

			StackOffset += 2;
			BaseOffset += 2;

			NativeContext.ObjectAddress = TEXT("Object");
		}

		if (bHaveReturnValue)
		{
			if (ScriptFunction->DoesReturnOnStack())
			{
				NativeContext.ReturnValueAddress = FString::Printf(TEXT("(*(void**)%s)"), *Context.StackAddress_At(StackOffset));

				ReturnValueOffset = StackOffset;
				StackOffset += 2;
				BaseOffset += 2;
			}
		}

		// Handle arguments
		{
			if (HasObjectPointerFirst() && !NativeForm->ShouldIgnoreObjectArgument())
				NativeContext.ArgumentValues.Add(FString::Printf(TEXT("TAutoDereference<%s>(Object)"), *NativeObjectName));

			for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
			{
				bool bRefToValueOnStack = false;

				auto& ScriptParam = ScriptFunction->parameterTypes[i];
				if (ScriptParam.IsReference())
					bRefToValueOnStack = true;
				else if (ScriptParam.IsObject() && !ScriptParam.IsObjectHandle())
					bRefToValueOnStack = true;

				if (ScriptParam.GetTokenType() == ttQuestion)
				{
					NativeContext.ArgumentValues.Add(
						FString::Printf(
							TEXT("*(void**)%s"),
							*Context.StackAddress_At(StackOffset)
						)
					);

					NativeContext.ArgumentValues.Add(
						FString::Printf(
							TEXT("*(int*)%s"),
							*Context.StackAddress_At(StackOffset + 2)
						)
					);
				}
				else if (bRefToValueOnStack)
				{
					NativeContext.ArgumentValues.Add(
						FString::Printf(
							TEXT("(**(%s**)%s)"),
							*ArgumentTypes[i].GetNativeForm(),
							*Context.StackAddress_At(StackOffset)
						)
					);
				}
				else
				{
					NativeContext.ArgumentValues.Add(
						FString::Printf(
							TEXT("(*(%s*)%s)"),
							*ArgumentTypes[i].GetNativeForm(),
							*Context.StackAddress_At(StackOffset)
						)
					);
				}

				StackOffset += ScriptFunction->parameterTypes[i].GetSizeOnStackDWords();
			}

			if (HasObjectPointerLast() && !NativeForm->ShouldIgnoreObjectArgument())
				NativeContext.ArgumentValues.Add(FString::Printf(TEXT("TAutoDereference<%s>(Object)"), *NativeObjectName));
		}

		// Call the native form
		FNativeFunctionCall Call = NativeForm->GenerateCall(NativeContext);
		if (Call.Header.Len() != 0)
			Context.AddHeader(Call.Header);

		FString CallPrefix;
		FString CallSuffix;

		// Handle return value if needed
		if (!Call.bHandledReturnValue)
		{
			if (bHaveReturnValue)
			{
				if (ScriptFunction->DoesReturnOnStack())
				{
					CallPrefix = FString::Printf(TEXT("new(*(void**)%s) %s("), *Context.StackAddress_At(ReturnValueOffset), *ReturnType.GetNativeForm());
					CallSuffix = TEXT(")");
				}
				else
				{
					FString ReturnNative = ReturnType.GetNativeForm();
					if (ReturnType.Usage.bIsReference)
						ReturnNative = FString::Printf(TEXT("const %s&"), *ReturnNative);
					CallPrefix = FString::Printf(TEXT("%s ReturnValue = "), *ReturnNative);
				}
			}
		}

		// Inform context of what we're calling
		if (ShouldInformSystemFunction())
		{
			Context.Line("  SCRIPT_CONTEXT->m_callingSystemFunction = ScriptFunc;");
			Context.Line("  FScopeInformSystemFunction Inform(ScriptFunc);");
		}

		// Output the function call
		Context.Line("{0}{1}{2};", CallPrefix, Call.CallCode, CallSuffix);

		// Inform context we're no longer calling anything
		if (ShouldInformSystemFunction())
		{
			Context.Line("  SCRIPT_CONTEXT->m_callingSystemFunction = nullptr;");
		}

		// Handle copying return value if needed
		CopyReturnValue(Context, Call.bHandledReturnValue ? Call.ReturnValue : TEXT("ReturnValue"), true);
		DoFunctionCleanup(Context, BaseOffset);

		Context.Line("}");
		Context.Pop(StackOffset);

		// Check for thrown angelscript exceptions
		if (!bIsTrivialFunction)
		{
			Context.Line("if (SCRIPT_CONTEXT->m_status != asEXECUTION_ACTIVE)");
			Context.Line("{");
			Context.SyncForException();
			Context.Line(" return false;");
			Context.Line("}");
		}
	}

	void MakeCustomCall(FStaticJITContext& Context, FNativeFunctionContext& NativeContext)
	{
		if (!bIsTrivialFunction)
			Context.Line("RETURN_REGS({0});", Context.GetBCOffset());

		AddNativeHeaders(Context);

		bool bHaveReturnValue = ScriptFunction->returnType.IsValid() && ScriptFunction->returnType.GetTokenType() != ttVoid;

		int32 StackOffset = 0;
		int32 BaseOffset = 0;
		int32 ReturnValueOffset = 0;

		Context.Line("{");

		if (NativeForm->ShouldCustomLookupScriptFunction(NativeContext))
			LookupScriptFunc(Context);

		if (HasObjectPointer())
		{
			check(SysFunc->auxiliary == nullptr);
			
			Context.Line("  void* Object = *(void**){0};", Context.StackAddress_At(StackOffset));
			Context.Line("  if(Object == nullptr)");
			Context.Line("  {");
			Context.SyncForException();
			Context.Line("  SCRIPT_NULL_POINTER_EXCEPTION();");
			Context.Line("  return false;");
			Context.Line("  }");

			StackOffset += 2;
			BaseOffset += 2;

			NativeContext.ObjectAddress = TEXT("Object");
		}

		if (bHaveReturnValue && ScriptFunction->DoesReturnOnStack())
		{
			NativeContext.ReturnValueAddress = FString::Printf(TEXT("(*(void**)%s)"), *Context.StackAddress_At(StackOffset));

			ReturnValueOffset = StackOffset;
			StackOffset += 2;
			BaseOffset += 2;
		}

		for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
		{
			NativeContext.ArgumentValues.Add(
				FString::Printf(
					TEXT("((void*)%s)"),
					*Context.StackAddress_At(StackOffset)
				)
			);

			auto& ScriptParam = ScriptFunction->parameterTypes[i];
			if (ScriptParam.GetTokenType() == ttQuestion)
			{
				NativeContext.ArgumentValues.Add(
					FString::Printf(
						TEXT("(void*)%s"),
						*Context.StackAddress_At(StackOffset + 2)
					)
				);
			}

			StackOffset += ScriptFunction->parameterTypes[i].GetSizeOnStackDWords();
		}

		// Call the native form
		FNativeFunctionCall Call = NativeForm->GenerateCustomCall(NativeContext, Context);
		if (Call.Header.Len() != 0)
			Context.AddHeader(Call.Header);

		// Output the function call
		if (Call.CallCode.Len() != 0)
			Context.Line("{0};", Call.CallCode);

		if (!Call.bHandledReturnValue && Call.ReturnValue.Len() != 0)
			CopyReturnValue(Context, Call.ReturnValue, false);

		DoFunctionCleanup(Context, BaseOffset);
		Context.Line("}");
		Context.Pop(StackOffset);

		// Check for thrown angelscript exceptions
		if (!bIsTrivialFunction)
		{
			Context.Line("if (SCRIPT_CONTEXT->m_status != asEXECUTION_ACTIVE)");
			Context.Line("{");
			Context.SyncForException();
			Context.Line(" return false;");
			Context.Line("}");
		}
	}

	void MakePointerCall(FStaticJITContext& Context)
	{
		if (!bIsTrivialFunction)
			Context.Line("RETURN_REGS({0});", Context.GetBCOffset());
		Context.Line("{");
		LookupScriptFunc(Context);

		if (IsMethod())
			Context.Line("  asMETHOD_t RawFuncPtr = ScriptFunc->sysFuncIntf->method;");
		else
			Context.Line("  asFUNCTION_t RawFuncPtr = ScriptFunc->sysFuncIntf->func;");

		// Determine type for return value
		bool bHaveReturnValue = ReturnType.HasGenericForm();
		FString ReturnGenericForm = ReturnType.GetGenericForm();

		// Cast the function pointer to something we can use
		FString PtrType;
		if (bHaveReturnValue)
			PtrType += ReturnGenericForm;
		else
			PtrType += TEXT("void");

		if (IsMethod())
			PtrType += TEXT("(asCUnknownClass::*)(");
		else
			PtrType += TEXT("(*)(");
		{
			int32 ArgCount = 0;
			if (HasObjectPointerFirst())
			{
				PtrType += TEXT("void*");
				ArgCount += 1;
			}

			for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
			{
				if (ArgCount != 0)
					PtrType += TEXT(",");
				ArgCount += 1;

				PtrType += ArgumentTypes[i].GetFuncCastForm();

				if (ScriptFunction->parameterTypes[i].GetTokenType() == ttQuestion)
					PtrType += TEXT(",int");
			}

			if (HasObjectPointerLast())
			{
				if (ArgCount != 0)
					PtrType += TEXT(",");
				PtrType += TEXT("void*");
				ArgCount += 1;
			}
		}
		PtrType += TEXT(")");

		Context.Line("  auto CastedFuncPtr = ({0})RawFuncPtr;", PtrType);

		// Inform context of what we're calling
		if (ShouldInformSystemFunction())
		{
			Context.Line("  SCRIPT_CONTEXT->m_callingSystemFunction = ScriptFunc;");
			Context.Line("  FScopeInformSystemFunction Inform(ScriptFunc);");
		}

		int32 StackOffset = 0;
		int32 BaseOffset = 0;

		// Find the object pointer to call object functions on
		if (HasObjectPointer())
		{
			check(SysFunc->auxiliary == nullptr);
			Context.Line("  void* Object = *(void**){0};", Context.StackAddress_At(StackOffset));
			Context.Line("  if(Object == nullptr)");
			Context.Line("  {");
			Context.SyncForException();
			Context.Line("  SCRIPT_NULL_POINTER_EXCEPTION();");
			Context.Line("  return false;");
			Context.Line("  }");

			StackOffset += 2;
			BaseOffset += 2;
		}

		// Call the actual function from its pointer
		FString Call;
		FString CallPrefix;
		FString CallSuffix;

		if (bHaveReturnValue)
		{
			if (ScriptFunction->DoesReturnOnStack())
			{
				CallPrefix = FString::Printf(TEXT("new(*(void**)%s) %s("), *Context.StackAddress_At(StackOffset), *ReturnType.GetGenericForm());
				CallSuffix = TEXT(")");

				StackOffset += 2;
				BaseOffset += 2;
			}
			else
			{
				CallPrefix = FString::Printf(TEXT("%s ReturnValue = "), *ReturnType.GetGenericForm());
			}
		}

		if (IsMethod())
			Call += TEXT("(((asCUnknownClass*)Object)->*CastedFuncPtr)(");
		else
			Call += TEXT("CastedFuncPtr(");

		{
			int32 ArgCount = 0;
			if (HasObjectPointerFirst())
			{
				Call += TEXT("Object");
				ArgCount += 1;
			}

			for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
			{
				if (ArgCount != 0)
					Call += TEXT(",");
				ArgCount += 1;

				bool bRefToValueOnStack = false;

				if (!ArgumentTypes[i].Usage.bIsReference)
				{
					auto& ScriptParam = ScriptFunction->parameterTypes[i];
					check(!ScriptParam.IsReference());

					if (ScriptParam.IsObject() && !ScriptParam.IsObjectHandle())
						bRefToValueOnStack = true;
				}

				if (bRefToValueOnStack)
				{
					Call += TEXT("**(");
					Call += ArgumentTypes[i].GetGenericForm();
					Call += TEXT("**)");
				}
				else
				{
					Call += TEXT("*(");
					Call += ArgumentTypes[i].GetGenericForm();
					Call += TEXT("*)");
				}

				Call += Context.StackAddress_At(StackOffset);

				if (ScriptFunction->parameterTypes[i].GetTokenType() == ttQuestion)
				{
					Call += TEXT(",*(int*)");
					Call += Context.StackAddress_At(StackOffset + 2);
				}

				StackOffset += ScriptFunction->parameterTypes[i].GetSizeOnStackDWords();
			}

			if (HasObjectPointerLast())
			{
				if (ArgCount != 0)
					Call += TEXT(",");
				Call += TEXT("Object");
				ArgCount += 1;
			}
		}
		Call += TEXT(")");

		Context.Line("{0}{1}{2};", CallPrefix, Call, CallSuffix);

		// Inform context we're no longer calling anything
		if (ShouldInformSystemFunction())
			Context.Line("  SCRIPT_CONTEXT->m_callingSystemFunction = nullptr;");

		CopyReturnValue(Context, TEXT("ReturnValue"), false);
		DoFunctionCleanup(Context, BaseOffset);

		Context.Line("}");
		Context.Pop(StackOffset);

		// Check for thrown angelscript exceptions
		if (!bIsTrivialFunction)
		{
			Context.Line("if (SCRIPT_CONTEXT->m_status != asEXECUTION_ACTIVE)");
			Context.Line("{");
			Context.SyncForException();
			Context.Line(" return false;");
			Context.Line("}");
		}
	}

	void CopyReturnValue(FStaticJITContext& Context, const FString& ReturnValue, bool bNativeReference)
	{
		if (ScriptFunction->returnType.IsValid() && ScriptFunction->returnType.GetTokenType() != ttVoid)
		{
			// Store the returned value into the script vm
			if ((ScriptFunction->returnType.IsObject() || ScriptFunction->returnType.IsFuncdef()) && !ScriptFunction->returnType.IsReference())
			{
				if (ScriptFunction->returnType.IsObjectHandle())
				{
					Context.Line("l_objectRegister = (void*){0};", ReturnValue);
					Context.Line("l_objectType = ScriptFunc->returnType.GetTypeInfo();");
				}
				else
				{
					// We already did the setting of the return value when we called the function above
					// TODO: Do we need to clear the object register type here? Doesn't feel like it tbh
					//Context.Line("l_objectType = nullptr;");
				}
			}
			else
			{
				if (ScriptFunction->returnType.IsReference())
				{
					if (bNativeReference)
						Context.Line("l_valueRegister = (asQWORD)(asPWORD)&{0};", ReturnValue);
					else
						Context.Line("l_valueRegister = (asQWORD)(asPWORD){0};", ReturnValue);
				}
				else if (SysFunc->hostReturnSize == 1)
				{
					switch (ScriptFunction->returnType.GetSizeInMemoryBytes())
					{
					case 1:
						Context.Line("l_valueRegister = (asQWORD)*(asBYTE*)&{0};", ReturnValue);
						break;
					case 2:
						Context.Line("l_valueRegister = (asQWORD)*(asWORD*)&{0};", ReturnValue);
						break;
					case 4:
						Context.Line("l_valueRegister = (asQWORD)*(asDWORD*)&{0};", ReturnValue);
						break;
					}
				}
				else
				{
					Context.Line("l_valueRegister = *(asQWORD*)&ReturnValue;");
				}
			}
		}
	}

	void DoFunctionCleanup(FStaticJITContext& Context, int32 BaseOffset)
	{
		if (SysFunc->cleanArgs.GetLength() != 0)
		{
			int32 CleanCount = SysFunc->cleanArgs.GetLength();
			for (int32 i = 0; i < CleanCount; ++i)
			{
				auto& Clean = SysFunc->cleanArgs[i];
				if (Clean.op == 0)
				{
					Context.Line("{");
					Context.Line("  void** addr = (void**){0};", Context.StackAddress_At(BaseOffset + Clean.off));
					Context.Line("  if(*addr != nullptr)");
					Context.Line("  {");
					Context.Line("    SCRIPT_ENGINE->CallObjectMethod(*addr, ScriptFunc->sysFuncIntf->cleanArgs[{0}].ot->beh.release);", i);
					Context.Line("    *addr = nullptr;");
					Context.Line("  }");
					Context.Line("}");
				}
				else
				{
					Context.Line("{");
					Context.Line("  void** addr = (void**){0};", Context.StackAddress_At(BaseOffset + Clean.off));
					if (Clean.op == 2)
						Context.Line("  SCRIPT_ENGINE->CallObjectMethod(*addr, ScriptFunc->sysFuncIntf->cleanArgs[{0}].ot->beh.destruct);", i);
					Context.Line("  SCRIPT_ENGINE->CallFree(*addr);");
					Context.Line("}");
				}
			}
		}
	}

	void MakeDynamicCall(FStaticJITContext& Context)
	{
		// If all else fails, fall back to calling the script VM for the system call
		Context.SyncForSystemCall();
		Context.Line("{");
		LookupScriptFunc(Context);
		Context.Line("  if (!SCRIPT_CALL_SYSTEM(ScriptFunc))");
		Context.Line("    return false;");
		Context.Line("}");
		Context.SyncAfterSystemCall();
	}

	void AddNativeHeaders(FStaticJITContext& Context)
	{
		if (ObjectType.CppForm.CppHeader.Len() != 0)
			Context.AddHeader(ObjectType.CppForm.CppHeader);
		if (ReturnType.CppForm.CppHeader.Len() != 0)
			Context.AddHeader(ReturnType.CppForm.CppHeader);
		for (auto& ArgType : ArgumentTypes)
		{
			if (ArgType.CppForm.CppHeader.Len() != 0)
				Context.AddHeader(ArgType.CppForm.CppHeader);
		}
	}

	void FindNativeForm()
	{
		bHaveNativeFunction = true;

		if (HasObjectPointer())
		{
			ObjectType.Usage = FAngelscriptTypeUsage::FromTypeId(ScriptFunction->GetObjectType()->GetTypeId());
			if (ObjectType.Usage.IsValid())
			{
				ObjectType.Usage.GetCppForm(ObjectType.CppForm);
				if (!ObjectType.HasNativeForm())
					bHaveNativeFunction = false;
			}
		}

		NativeForm = FScriptFunctionNativeForm::GetNativeForm(ScriptFunction);
		if (NativeForm == nullptr)
		{
			bHaveNativeFunction = false;
		}
		else
		{
			bIsTrivialFunction = NativeForm->IsTrivialFunction();
		}
	}

	void AnalyzeArgumentTypes()
	{
		if (ScriptFunction == nullptr)
			return;

		bAllTypesHaveGenerics = true;
		bAllTypesHaveNatives = true;

		// Resolve return type
		ReturnType.Usage = FAngelscriptTypeUsage::FromReturn(ScriptFunction);
		if (ReturnType.Usage.IsValid())
		{
			ReturnType.Usage.GetCppForm(ReturnType.CppForm);
			if (!ReturnType.HasGenericForm())
				bAllTypesHaveGenerics = false;
			if (!ReturnType.HasNativeForm())
				bAllTypesHaveNatives = false;
		}
		else if(ScriptFunction->returnType.IsObjectHandle())
		{
			ReturnType.CppForm.CppGenericType = TEXT("void*");
			bAllTypesHaveNatives = false;
		}
		else if (ScriptFunction->returnType.IsValid() && ScriptFunction->returnType.GetTokenType() != ttVoid)
		{
			bAllTypesHaveGenerics = false;
			bAllTypesHaveNatives = false;
		}

		// Resolve parameter types
		// TODO: Read these from the UFunction where appropriate instead of the script function
		int32 ArgCount = ScriptFunction->GetParamCount();
		for (int32 i = 0; i < ArgCount; ++i)
		{
			auto& ArgType = ArgumentTypes.Emplace_GetRef();
			ArgType.Usage = FAngelscriptTypeUsage::FromParam(ScriptFunction, i);
			if (ArgType.Usage.IsValid())
			{
				ArgType.Usage.GetCppForm(ArgType.CppForm);
				if (!ArgType.HasGenericForm())
					bAllTypesHaveGenerics = false;
				if (!ArgType.HasNativeForm())
					bAllTypesHaveNatives = false;
			}
			else if(ScriptFunction->parameterTypes[0].IsObjectHandle())
			{
				ArgType.CppForm.CppGenericType = TEXT("void*");
				bAllTypesHaveNatives = false;
			}
		}
	}
};

IMPL_BYTECODE(asBC_JitEntry)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Skip any JitEntry instructions we see while already inside the JIT
		return true;
	}
};

IMPL_BYTECODE(asBC_PopPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PopPtr();
		return true;
	}
};

IMPL_BYTECODE(asBC_PshGPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(false, "*(asPWORD*){0}", *Context.BCValue_Ptr());
		return true;
	}
};

IMPL_BYTECODE(asBC_PshC4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Push(true, 1, *Context.BCConstant_DWord());
		return true;
	}
};

IMPL_BYTECODE(asBC_PshV4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushDWord(false, "*(asDWORD*){0}", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_PSF)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(true, "{0}", Context.VArg(0));
		Context.AssumeTopOfStackNonNull();
		return true;
	}
};

IMPL_BYTECODE(asBC_SwapPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asPWORD p = *(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("*(asPWORD*){0} = *(asPWORD*){1};", Context.StackAddress_At(0), Context.StackAddress_At(2));
		Context.Line("*(asPWORD*){0} = (asPWORD)p;", Context.StackAddress_At(2));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_NOT)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(asBYTE*){0} == 0) ? 1 : 0;", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_PshG4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushDWord(false, "*(asDWORD*){0}", Context.BCValue_Ptr());
		return true;
	}
};

IMPL_BYTECODE(asBC_LdGRdR4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Load the address of a global variable in the register, then
		// copy the value of the global variable into a local variable

		Context.Line("l_valueRegister = {0};", Context.BCValue_Ptr());
		Context.Line("*(asDWORD*){0} = **(asDWORD**)&l_valueRegister;", Context.VArg(0));

		return false;
	}

	virtual int32 GetUsageFlags(FStaticJITContext& Context) const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CALL)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Comment the actual call we're doing
		int FunctionId = (int)asBC_DWORDARG(Context.BC);
		auto* ScriptFunction = FAngelscriptManager::Get().Engine->GetFunctionById(FunctionId);
		Context.Line("// {0}", ScriptFunction->GetDeclaration(true, true, true, false));

		Context.SyncForScriptCall(Context.GetInstrSize());
		Context.Line("{");
		Context.Line("  int FunctionId = (int){0};", Context.BCValue_DWord());
		Context.Line("  asCScriptFunction* ScriptFunc = SCRIPT_ENGINE->scriptFunctions[FunctionId];");
		Context.Line("  SCRIPT_CONTEXT->CallScriptFunction(ScriptFunc);");
		Context.Line("  auto* FuncJIT = ScriptFunc->scriptData->jitFunction;");
		Context.Line("  if (FuncJIT == nullptr || !FuncJIT(Registers))");
		Context.Line("  {");
		Context.Line("    SCRIPT_DROPPED_TO_VM();");
		Context.Line("    return false;");
		Context.Line("  }");
		Context.Line("}");
		Context.SyncAfterScriptCall();
		return true;
	}
};

IMPL_BYTECODE(asBC_RET)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Pop(Context.LocalStackSize);
		Context.CloseLocalState();
		Context.SyncRegs();

		Context.Line("{");
		Context.Line("  auto CallstackSize = SCRIPT_CONTEXT->m_callStack.GetLength();");
		Context.Line("  if (CallstackSize == 0 || SCRIPT_CONTEXT->m_callStack[CallstackSize - SCRIPT_CALLSTACK_FRAME_SIZE] == 0)");
		Context.Line("  {");
		Context.Line("    SCRIPT_CONTEXT->m_status = asEXECUTION_FINISHED;");
		Context.Line("    return true;");
		Context.Line("  }");
		Context.Line("  SCRIPT_CONTEXT->PopCallState();");
		Context.Line("  Registers->stackPointer += (asWORD){0};", asBC_WORDARG0(Context.BC));
		Context.Line("  return true;");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_JMP)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		// Unconditional Relative Jump
		Context.CloseLocalState();
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		return true;
	}
};

IMPL_BYTECODE(asBC_JZ)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(l_valueRegister == 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JNZ)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(l_valueRegister != 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JS)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(*(int*)&l_valueRegister < 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JNS)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(*(int*)&l_valueRegister >= 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JP)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(*(int*)&l_valueRegister > 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JNP)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(*(int*)&l_valueRegister <= 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_TZ)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("if(*(int*)&l_valueRegister == 0)");
		Context.Line("   l_valueRegister = (asQWORD)1;");
		Context.Line("else");
		Context.Line("   l_valueRegister = (asQWORD)0;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_TNZ)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("if(*(int*)&l_valueRegister != 0)");
		Context.Line("   l_valueRegister = (asQWORD)1;");
		Context.Line("else");
		Context.Line("   l_valueRegister = (asQWORD)0;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_TS)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("if(*(int*)&l_valueRegister < 0)");
		Context.Line("   l_valueRegister = (asQWORD)1;");
		Context.Line("else");
		Context.Line("   l_valueRegister = (asQWORD)0;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_TNS)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("if(*(int*)&l_valueRegister >= 0)");
		Context.Line("   l_valueRegister = (asQWORD)1;");
		Context.Line("else");
		Context.Line("   l_valueRegister = (asQWORD)0;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_TP)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("if(*(int*)&l_valueRegister > 0)");
		Context.Line("   l_valueRegister = (asQWORD)1;");
		Context.Line("else");
		Context.Line("   l_valueRegister = (asQWORD)0;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_TNP)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("if(*(int*)&l_valueRegister <= 0)");
		Context.Line("   l_valueRegister = (asQWORD)1;");
		Context.Line("else");
		Context.Line("   l_valueRegister = (asQWORD)0;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_NEGi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = - *(int*){0};", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_NEGf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = - *(float*){0};", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_NEGd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = - *(double*){0};", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_INCi16)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(short**)&l_valueRegister)++;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_INCi8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(char**)&l_valueRegister)++;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_DECi16)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(short**)&l_valueRegister)--;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_DECi8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(char**)&l_valueRegister)--;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_INCi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(int**)&l_valueRegister)++;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_DECi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(int**)&l_valueRegister)--;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_INCf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(float**)&l_valueRegister)++;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_DECf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(float**)&l_valueRegister)--;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_INCd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(double**)&l_valueRegister)++;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_DECd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(**(double**)&l_valueRegister)--;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_IncVi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(*(int*){0})++;", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_DecVi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("(*(int*){0})--;", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_BNOT)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = ~*(asDWORD*){0};", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_BAND)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(asDWORD*){1}) & (*(asDWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BOR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(asDWORD*){1}) | (*(asDWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BXOR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(asDWORD*){1}) ^ (*(asDWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BSLL)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(asDWORD*){1}) << (*(asDWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BSRL)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(asDWORD*){1}) >> (*(asDWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BSRA)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (*(int*){1}) >> (*(asDWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_CopyScript)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  auto* objType = (asCObjectType*){0};", Context.BCValue_Ptr());
		Context.Line("  auto* d = *(asCScriptObject**){0};", Context.StackAddress_At(0));
		Context.PopPtr();
		Context.Line("  auto* s = *(asCScriptObject**){0};", Context.StackAddress_At(0));

		Context.Line("  if (s == nullptr || d == nullptr)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");

		Context.Line("  d->PerformCopy(s, objType, objType);");
		Context.Line("  *(void**){0} = d;", Context.StackAddress_At(0));

		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_COPY)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  void* d = *(void**){0};", Context.StackAddress_At(0));
		Context.PopPtr();
		Context.Line("  void* s = *(void**){0};", Context.StackAddress_At(0));

		Context.Line("  if (s == nullptr || d == nullptr)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");

		Context.Line("  FMemory::Memcpy(d, s, {0});", (asBC_WORDARG0(Context.BC)*4));
		Context.Line("  *(void**){0} = d;", Context.StackAddress_At(0));

		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_PshC8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Push(true, 2, *Context.BCConstant_QWord());
		return true;
	}
};

IMPL_BYTECODE(asBC_PshVPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(false, "*(asPWORD*){0}", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_RDSPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD a = *(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  if (a == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  *(asPWORD*){0} = *(asPWORD*)a;", Context.StackAddress_At(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_CMPd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  double Number1 = *(double*){0};", Context.VArg(0));
		Context.Line("  double Number2 = *(double*){0};", Context.VArg(1));
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asDWORD Number1 = *(asDWORD*){0};", Context.VArg(0));
		Context.Line("  asDWORD Number2 = *(asDWORD*){0};", Context.VArg(1));
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  float Number1 = *(float*){0};", Context.VArg(0));
		Context.Line("  float Number2 = *(float*){0};", Context.VArg(1));
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  int Number1 = *(int*){0};", Context.VArg(0));
		Context.Line("  int Number2 = *(int*){0};", Context.VArg(1));
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPIi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  int Number1 = *(int*){0};", Context.VArg(0));
		Context.Line("  asDWORD Number2_Mem = (asDWORD){0};", Context.BCConstant_DWord());
		Context.Line("  int Number2 = *(int*)&Number2_Mem;");
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPIf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  float Number1 = *(float*){0};", Context.VArg(0));
		Context.Line("  asDWORD Number2_Mem = (asDWORD){0};", Context.BCConstant_DWord());
		Context.Line("  float Number2 = *(float*)&Number2_Mem;");
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPIu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asDWORD Number1 = *(asDWORD*){0};", Context.VArg(0));
		Context.Line("  asDWORD Number2 = (asDWORD){0};", Context.BCConstant_DWord());
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JMPP)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Create a new switch statements with jumps inside it
		Context.CloseLocalState();

		Context.Line("switch(*(asDWORD*){0})", Context.VArg(0));
		Context.Line("{");

		int32 LabelIndex = 0;
		while(true)
		{
			Context.AdvanceBC();
			if (Context.GetInstr() == asBC_JMP)
			{
				Context.Line("case {0}:", LabelIndex);
				Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
				Context.Line("break;");

				LabelIndex += 1;
			}
			else
			{
				// Go backwards to the previous jump so our next advance will
				// proceed to the label again.
				Context.AdvanceBC(-asBCTypeSize[asBCInfo[asBC_JMP].type]);
				break;
			}
		}

		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_PopRPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("l_valueRegister = *(asQWORD*){0};", Context.StackAddress_At(0));
		Context.PopPtr();
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_PshRPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(false, "l_valueRegister");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_STR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// This instruction is deprecated. Should never occur in bytecode.
		check(false);
		return false;
	}
};

IMPL_BYTECODE(asBC_CALLSYS)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		auto* ScriptFunction = (asCScriptFunction*)asBC_PTRARG(Context.BC);

		FScriptSystemCall Call(ScriptFunction, FScriptSystemCall::ELookupType::PtrArg);
		Call.MakeCall(Context);
		return true;
	}

	virtual int32 GetUsageFlags(FStaticJITContext& Context) const override
	{
		auto* ScriptFunction = (asCScriptFunction*)asBC_PTRARG(Context.BC);

		FScriptSystemCall Call(ScriptFunction, FScriptSystemCall::ELookupType::PtrArg);
		return Call.GetUsageFlags();
	};
};

IMPL_BYTECODE(asBC_Thiscall1)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		auto* ScriptFunction = (asCScriptFunction*)asBC_PTRARG(Context.BC);

		FScriptSystemCall Call(ScriptFunction, FScriptSystemCall::ELookupType::PtrArg);
		Call.MakeCall(Context);
		return true;
	}

	virtual int32 GetUsageFlags(FStaticJITContext& Context) const override
	{
		auto* ScriptFunction = (asCScriptFunction*)asBC_PTRARG(Context.BC);

		FScriptSystemCall Call(ScriptFunction, FScriptSystemCall::ELookupType::PtrArg);
		return Call.GetUsageFlags();
	};
};

IMPL_BYTECODE(asBC_CALLBND)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.SyncForScriptCall(Context.GetInstrSize());
		Context.Line("{");
		Context.Line("  int FunctionId = SCRIPT_ENGINE->importedFunctions[(int){0} & ~FUNC_IMPORTED]->boundFunctionId;", Context.BCValue_DWord());
		Context.Line("  if (FunctionId == -1)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_UNBOUND_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  asCScriptFunction* ScriptFunc = SCRIPT_ENGINE->scriptFunctions[FunctionId];");
		Context.Line("  SCRIPT_CONTEXT->CallScriptFunction(ScriptFunc);");
		Context.Line("  auto* FuncJIT = ScriptFunc->scriptData->jitFunction;");
		Context.Line("  if (FuncJIT == nullptr || !FuncJIT(Registers))");
		Context.Line("  {");
		Context.Line("    SCRIPT_DROPPED_TO_VM();");
		Context.Line("    return false;");
		Context.Line("  }");
		Context.Line("}");
		Context.SyncAfterScriptCall();
		return true;
	}
};

IMPL_BYTECODE(asBC_SUSPEND)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("#if SCRIPT_COMPILE_SUSPENDS");
		Context.SyncForSuspend();
		Context.Line("SCRIPT_LINECALLBACK();");
		Context.Line("#endif");
		return true;
	}
};

IMPL_BYTECODE(asBC_FinConstruct)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.SyncForEngineCall();

		Context.Line("{");
		Context.Line("  asIScriptObject* Object = *(asIScriptObject**){0};", Context.StackAddress_At(0));
		Context.Line("  asITypeInfo* TypeInfo = (asITypeInfo*){0};", Context.BCValue_Ptr());
		Context.Line("  SCRIPT_FINISH_CONSTRUCT(Object, TypeInfo);");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ALLOC)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		asCObjectType *objType = (asCObjectType*)asBC_PTRARG(Context.BC);
		int func = asBC_INTARG(Context.BC + 2);
		asCScriptFunction* f = (func == 0) ? nullptr : (asCScriptFunction*)FAngelscriptManager::Get().Engine->GetFunctionById(func);

		if ((objType->flags & asOBJ_SCRIPT_OBJECT) != 0)
		{
			Context.SyncForScriptCall(Context.GetInstrSize());
			Context.Line("{");

			Context.Line("  asCObjectType* objType = (asCObjectType*){0};", Context.BCValue_Ptr());
			Context.Line("  asDWORD* mem = (asDWORD*)SCRIPT_ENGINE->AllocScriptObject(objType);");
			Context.Line("  ScriptObject_Construct(objType, (asCScriptObject*)mem);");

			Context.Line("  asDWORD** a = (asDWORD**)*(asPWORD*)(Registers->stackPointer + {0});", f->GetSpaceNeededForArguments());
			Context.Line("  if(a != nullptr) *a = mem;");

			Context.Line("  Registers->stackPointer -= 2;");
			Context.Line("  *(asDWORD**)Registers->stackPointer = mem;");

			Context.Line("  int FunctionId = (int){0};", Context.BCValue_DWord(2));
			Context.Line("  asCScriptFunction* ScriptFunc = SCRIPT_ENGINE->scriptFunctions[FunctionId];");
			Context.Line("  SCRIPT_CONTEXT->CallScriptFunction(ScriptFunc);");
			Context.Line("  auto* FuncJIT = ScriptFunc->scriptData->jitFunction;");
			Context.Line("  if (FuncJIT == nullptr || !FuncJIT(Registers))");
			Context.Line("  {");
			Context.Line("    SCRIPT_DROPPED_TO_VM();");
			Context.Line("    return false;");
			Context.Line("  }");

			Context.Line("}");
			Context.SyncAfterScriptCall();
		}
		else if(f != nullptr)
		{
			Context.AddStateVar("void*", "AllocMemory");

			Context.Line("{");
			Context.Line("  asCObjectType* objType = (asCObjectType*){0};", Context.BCValue_Ptr());
			Context.Line("  AllocMemory = (void*)SCRIPT_ENGINE->CallAlloc(objType);");
			Context.Line("}");

			Context.PushPtr(false, "AllocMemory");
			FScriptSystemCall Call(f, FScriptSystemCall::ELookupType::IdArg_AfterPtr);
			Call.MakeCall(Context);

			Context.Line("{");
			Context.Line("  asDWORD** a = (asDWORD**)*(asPWORD*){0};", Context.StackAddress_At(0));
			Context.PopPtr();
			Context.Line("  if(a != nullptr) *a = (asDWORD*)AllocMemory;");
			Context.Line("}");
		}
		else
		{
			Context.Line("{");
			Context.Line("  asCObjectType* objType = (asCObjectType*){0};", Context.BCValue_Ptr());
			Context.Line("  asDWORD* mem = (asDWORD*)SCRIPT_ENGINE->CallAlloc(objType);");
			Context.Line("  asDWORD** a = (asDWORD**)*(asPWORD*){0};", Context.StackAddress_At(0));
			Context.PopPtr();
			Context.Line("  if(a != nullptr) *a = mem;");
			Context.Line("}");
		}

		return true;
	}
};

IMPL_BYTECODE(asBC_FREE)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		asCObjectType *objType = (asCObjectType*)asBC_PTRARG(Context.BC);

		Context.Line("{");
		Context.Line("  asPWORD* a = (asPWORD*)(asPWORD){0};", Context.VArg(0));

		if ((objType->flags & asOBJ_REF) != 0)
		{
			// We don't implement refcounting here
			check((objType->flags & asOBJ_NOCOUNT) != 0);
		}
		else
		{
			Context.Line("  void* obj = *(void**)a;");
			Context.Line("  if (obj != nullptr)");
			Context.Line("  {");
			Context.Line("    asCObjectType* objType = (asCObjectType*){0};", Context.BCValue_Ptr());

			check((objType->flags & asOBJ_VALUE) != 0);
			if ((objType->flags & asOBJ_SCRIPT_OBJECT) != 0)
			{
				Context.Line("    ((asCScriptObject*)obj)->CallDestructor(objType);");
			}
			else if (objType->beh.destruct != 0)
			{
				Context.Line("    SCRIPT_ENGINE->CallObjectMethod((void*)obj, objType->beh.destruct);");
			}
			else if ((objType->flags & asOBJ_LIST_PATTERN) != 0)
			{
				Context.Line("    SCRIPT_ENGINE->DestroyList((asBYTE*)obj, objType);");
			}

			Context.Line("    SCRIPT_ENGINE->CallFree(*a);");
			Context.Line("  }");
		}

		Context.Line("  *a = 0;");
		Context.Line("}");

		return true;
	}
};

IMPL_BYTECODE(asBC_DestructScript)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.SyncForEngineCall();

		Context.Line("{");
		Context.Line("  asCScriptObject* Object = (asCScriptObject*){0};", Context.VArg(0));
		Context.Line("  asCObjectType* TypeInfo = (asCObjectType*){0};", Context.BCValue_Ptr());
		Context.Line("  Object->CallDestructor(TypeInfo);");
		Context.Line("}");

		return true;
	}
};

IMPL_BYTECODE(asBC_LOADOBJ)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("l_objectType = nullptr;");
		Context.Line("l_objectRegister = *(void**){0};", Context.VArg(0));
		Context.Line("*(void**){0} = nullptr;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_objectRegister;
	};
};

IMPL_BYTECODE(asBC_STOREOBJ)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(void**){0} = l_objectRegister;", Context.VArg(0));
		Context.Line("l_objectRegister = nullptr;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_objectRegister;
	};
};

IMPL_BYTECODE(asBC_GETOBJ)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD* a = (asPWORD*){0};", Context.StackAddress_At(asBC_WORDARG0(Context.BC)));
		Context.Line("  asPWORD offset = *a;");
		Context.Line("  asPWORD* v = (asPWORD*)V_ADDRESS(offset);");
		Context.Line("  *a = *v;");
		Context.Line("  *v = (asPWORD)0;");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_REFCPY)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		asITypeInfo* Type = (asITypeInfo*)asBC_PTRARG(Context.BC);
		check((Type->GetFlags() & asOBJ_NOCOUNT) != 0);

		Context.Line("{");
		Context.Line("  void** d = (void**)*(asPWORD*){0};", Context.StackAddress_At(0));
		Context.PopPtr();
		Context.Line("  void* s = (void*)*(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  *d = s;");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_CHKREF)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD a = *(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  if (a == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_GETOBJREF)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD* a = (asPWORD*){0};", Context.StackAddress_At(asBC_WORDARG0(Context.BC)));
		Context.Line("  *(asPWORD**)a = *(asPWORD**)V_ADDRESS(*a);");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_GETREF)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD* a = (asPWORD*){0};", Context.StackAddress_At(asBC_WORDARG0(Context.BC)));
		Context.Line("  *(asPWORD**)a = (asPWORD*)V_ADDRESS((int)*a);");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_PshNull)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(true, "nullptr");
		return true;
	}
};

IMPL_BYTECODE(asBC_ClrVPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(void**){0} = nullptr;", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_OBJTYPE)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(false, "{0}", Context.BCValue_Ptr());
		return true;
	}
};

IMPL_BYTECODE(asBC_TYPEID)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Push(true, 1, *Context.BCValue_DWord());

		auto* TypeInfo = FAngelscriptManager::Get().Engine->GetTypeInfoById(asBC_INTARG(Context.BC));
		Context.LastPushedTypeInfo = TypeInfo;
		return true;
	}
};

IMPL_BYTECODE(asBC_SetV4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = {1};", Context.VArg(0), Context.BCConstant_DWord());
		return true;
	}
};

IMPL_BYTECODE(asBC_SetV8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = {1};", Context.VArg(0), Context.BCConstant_QWord());
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDSi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD a = *(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  if (a == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  *(asPWORD*){0} = a + (short){1};", Context.StackAddress_At(0), asBC_SWORDARG0(Context.BC));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_CpyVtoV4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = *(asDWORD*){1};", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_CpyVtoV8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = *(asQWORD*){1};", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_CpyVtoR4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*)&l_valueRegister = *(asDWORD*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CpyVtoR8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*)&l_valueRegister = *(asQWORD*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CpyVtoG4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = *(asDWORD*){1};", Context.BCValue_Ptr(), Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_CpyRtoV4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = *(asDWORD*)&l_valueRegister;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CpyRtoV8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = *(asQWORD*)&l_valueRegister;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CpyGtoV4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = *(asDWORD*){1};", Context.VArg(0), Context.BCValue_Ptr());
		return true;
	}
};

IMPL_BYTECODE(asBC_WRTV1)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("**(asBYTE**)&l_valueRegister = *(asBYTE*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_WRTV2)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("**(asWORD**)&l_valueRegister = *(asWORD*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_WRTV4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("**(asDWORD**)&l_valueRegister = *(asDWORD*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_WRTV8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("**(asQWORD**)&l_valueRegister = *(asQWORD*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_RDR1)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (asDWORD)**(asBYTE**)&l_valueRegister;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_RDR2)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (asDWORD)**(asWORD**)&l_valueRegister;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_RDR4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = **(asDWORD**)&l_valueRegister;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_RDR8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = **(asQWORD**)&l_valueRegister;", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_LDG)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asPWORD*)&l_valueRegister = (asPWORD){0};", Context.BCValue_Ptr());
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_LDV)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD**)&l_valueRegister = (asDWORD*){0};", Context.VArg(0));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_PGA)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(true, "{0}", Context.BCValue_Ptr());
		return true;
	}
};

IMPL_BYTECODE(asBC_CmpPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: Optimized this to return 0 or 1, no need to ever return the -1
		Context.Line("l_valueRegister = (*(asPWORD*){0} == *(asPWORD*){1}) ? 0 : 1;",
			Context.VArg(0), Context.VArg(1));
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_VAR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(true, "(asPWORD){0}", asBC_SWORDARG0(Context.BC));
		return true;
	}
};

IMPL_BYTECODE(asBC_iTOf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = float(*(int*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_fTOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(float*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_uTOf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = float(*(asDWORD*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_fTOu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = asDWORD(*(float*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_sbTOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(signed char*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_swTOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(signed short*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_ubTOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(unsigned char*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_uwTOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(unsigned short*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_dTOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(double*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_dTOu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = asDWORD(*(double*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_dTOf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = float(*(double*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_iTOd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = double(*(int*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_uTOd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = double(*(asDWORD*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_fTOd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = double(*(float*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = *(int*){1} + *(int*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_SUBi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = *(int*){1} - *(int*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_MULi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = *(int*){1} * *(int*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_DIVi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  int divider = *(int*){0};", Context.VArg(2));
		Context.Line("  int operand = *(int*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  else if (divider == -1 && operand == int(0x80000000))");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_OVERFLOW_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(int*){0} = operand / divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_MODi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  int divider = *(int*){0};", Context.VArg(2));
		Context.Line("  int operand = *(int*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  else if (divider == -1 && operand == int(0x80000000))");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_OVERFLOW_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(int*){0} = operand % divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = *(float*){1} + *(float*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_SUBf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = *(float*){1} - *(float*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_MULf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = *(float*){1} * *(float*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_DIVf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: We don't implement division by 0 here, no need for it
		Context.Line("*(float*){0} = *(float*){1} / *(float*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_MODf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: We don't implement division by 0 errors here, no need for it
		Context.Line("{");
		Context.Line("float IntegralPart;");
		Context.Line("*(float*){0} = FMath::Modf(*(float*){1} / *(float*){2}, &IntegralPart);", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = *(double*){1} + *(double*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_SUBd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = *(double*){1} - *(double*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_MULd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = *(double*){1} * *(double*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_DIVd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: We don't implement division by 0 here, no need for it
		Context.Line("*(double*){0} = *(double*){1} / *(double*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_MODd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: We don't implement division by 0 errors here, no need for it
		Context.Line("{");
		Context.Line("double IntegralPart;");
		Context.Line("*(double*){0} = FMath::Modf(*(double*){1} / *(double*){2}, &IntegralPart);", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDIi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asDWORD ConstValue = (asDWORD){0};", Context.BCConstant_DWord(1));
		Context.Line("*(int*){0} = *(int*){1} + *(int*)&ConstValue;", Context.VArg(0), Context.VArg(1));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_SUBIi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asDWORD ConstValue = (asDWORD){0};", Context.BCConstant_DWord(1));
		Context.Line("*(int*){0} = *(int*){1} - *(int*)&ConstValue;", Context.VArg(0), Context.VArg(1));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_MULIi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asDWORD ConstValue = (asDWORD){0};", Context.BCConstant_DWord(1));
		Context.Line("*(int*){0} = *(int*){1} * *(int*)&ConstValue;", Context.VArg(0), Context.VArg(1));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDIf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asDWORD ConstValue = (asDWORD){0};", Context.BCConstant_DWord(1));
		Context.Line("*(float*){0} = *(float*){1} + *(float*)&ConstValue;", Context.VArg(0), Context.VArg(1));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_SUBIf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asDWORD ConstValue = (asDWORD){0};", Context.BCConstant_DWord(1));
		Context.Line("*(float*){0} = *(float*){1} - *(float*)&ConstValue;", Context.VArg(0), Context.VArg(1));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_MULIf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("asDWORD ConstValue = (asDWORD){0};", Context.BCConstant_DWord(1));
		Context.Line("*(float*){0} = *(float*){1} * *(float*)&ConstValue;", Context.VArg(0), Context.VArg(1));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_SetG4)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (asDWORD){0};", Context.BCValue_Ptr(),
			FString::Printf(TEXT("0x%xu"), asBC_DWORDARG(Context.BC + 2)));
		return true;
	}
};

IMPL_BYTECODE(asBC_ChkRefS)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD* a = (asPWORD*)*(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  if (*a == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ChkNullV)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asDWORD* a = *(asDWORD**){0};", Context.VArg(0));
		Context.Line("  if (a == nullptr)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_CALLINTF)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Comment the actual call we're doing
		int FunctionId = (int)asBC_DWORDARG(Context.BC);
		auto* ScriptFunction = FAngelscriptManager::Get().Engine->GetFunctionById(FunctionId);
		Context.Line("// {0}", ScriptFunction->GetDeclaration(true, true, true, false));

		Context.SyncForScriptCall(Context.GetInstrSize());
		Context.Line("{");
		Context.Line("  int FunctionId = (int){0};", Context.BCValue_DWord());
		Context.Line("  asCScriptFunction* VirtualScriptFunc = SCRIPT_ENGINE->scriptFunctions[FunctionId];");
		Context.Line("  SCRIPT_CONTEXT->CallInterfaceMethod(VirtualScriptFunc);");
		Context.Line("  asCScriptFunction* RealScriptFunc = SCRIPT_CONTEXT->m_currentFunction;");
		Context.Line("  auto* FuncJIT = RealScriptFunc->scriptData->jitFunction;");
		Context.Line("  if (FuncJIT == nullptr || !FuncJIT(Registers))");
		Context.Line("  {");
		Context.Line("    SCRIPT_DROPPED_TO_VM();");
		Context.Line("    return false;");
		Context.Line("  }");
		Context.Line("}");
		Context.SyncAfterScriptCall();
		return true;
	}
};

IMPL_BYTECODE(asBC_iTOb)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (asDWORD)*(asBYTE*){0};", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_iTOw)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*){0} = (asDWORD)*(asWORD*){0};", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_SetV1)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		//NB: Identical to SetV4, Deprecated
		Context.Line("*(asDWORD*){0} = {1};", Context.VArg(0), Context.BCConstant_DWord());
		return true;
	}
};

IMPL_BYTECODE(asBC_SetV2)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		//NB: Identical to SetV4, Deprecated
		Context.Line("*(asDWORD*){0} = {1};", Context.VArg(0), Context.BCConstant_DWord());
		return true;
	}
};

IMPL_BYTECODE(asBC_Cast)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asDWORD** a = (asDWORD**)*(asPWORD*){0};", Context.StackAddress_At(0));
		Context.PopPtr();
		Context.Line("  if(a && *a)");
		Context.Line("  {");
		Context.Line("    auto* obj = (asCScriptObject*)*a;");
		Context.Line("    auto* objType = (asCObjectType*)obj->GetObjectType();");
		Context.Line("    auto* toType = (asCObjectType*)SCRIPT_ENGINE->GetObjectTypeFromTypeId({0});", Context.BCValue_DWord());
		Context.Line("    if (objType->DerivesFrom(toType) || objType->Implements(toType))");
		Context.Line("    {");
		Context.Line("       l_objectRegister = obj;");
		Context.Line("       l_objectType = nullptr;");
		Context.Line("    } else check(l_objectRegister == 0);");
		Context.Line("  }");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_objectRegister;
	};
};

IMPL_BYTECODE(asBC_i64TOi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(int*){0} = int(*(asINT64*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_uTOi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asINT64*){0} = asINT64(*(asUINT*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_iTOi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asINT64*){0} = asINT64(*(int*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_fTOi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asINT64*){0} = asINT64(*(float*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_dTOi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asINT64*){0} = asINT64(*(double*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_fTOu64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = asQWORD(*(float*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_dTOu64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = asQWORD(*(double*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_i64TOf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = float(*(asINT64*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_u64TOf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(float*){0} = float(*(asQWWORD*){1});", Context.VArg(0), Context.VArg(1));
		return true;
	}
};

IMPL_BYTECODE(asBC_i64TOd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = double(*(asINT64*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_u64TOd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(double*){0} = double(*(asQWWORD*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_NEGi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asINT64*){0} = -(*(asINT64*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_INCi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("++(**(asQWORD**)&l_valueRegister);");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_DECi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("--(**(asQWORD**)&l_valueRegister);");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_BNOT64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = ~(*(asQWORD*){0});", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_ADDi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = *(asQWORD*){1} + *(asQWORD*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_SUBi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = *(asQWORD*){1} - *(asQWORD*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_MULi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = *(asQWORD*){1} * *(asQWORD*){2};", Context.VArg(0), Context.VArg(1), Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_DIVi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asINT64 divider = *(asINT64*){0};", Context.VArg(2));
		Context.Line("  asINT64 operand = *(asINT64*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  else if (divider == -1 && operand == (asINT64(1)<<63)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_OVERFLOW_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(asINT64*){0} = operand / divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_MODi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asINT64 divider = *(asINT64*){0};", Context.VArg(2));
		Context.Line("  asINT64 operand = *(asINT64*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  else if (divider == -1 && operand == (asINT64(1)<<63)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_OVERFLOW_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(asINT64*){0} = operand % divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_BAND64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = (*(asQWORD*){1}) & (*(asQWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BOR64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = (*(asQWORD*){1}) | (*(asQWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BXOR64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = (*(asQWORD*){1}) ^ (*(asQWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BSLL64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = (*(asQWORD*){1}) << (*(asQWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BSRL64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = (*(asQWORD*){1}) >> (*(asQWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_BSRA64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asQWORD*){0} = (*(asINT64*){1}) >> (*(asQWORD*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2)
		);
		return true;
	}
};

IMPL_BYTECODE(asBC_CMPi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asINT64 Number1 = *(asINT64*){0};", Context.VArg(0));
		Context.Line("  asINT64 Number2 = *(asINT64*){0};", Context.VArg(1));
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CMPu64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asQWORD Number1 = *(asQWORD*){0};", Context.VArg(0));
		Context.Line("  asQWORD Number2 = *(asQWORD*){0};", Context.VArg(1));
		Context.Line("  if (Number1 == Number2)     l_valueRegister = 0;");
		Context.Line("  else if (Number1 < Number2) l_valueRegister = -1;");
		Context.Line("  else                        l_valueRegister = 1;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_ChkNullS)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD a = *(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  if (a == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_ClrHi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("*(asDWORD*)&l_valueRegister &= 0x000000FF;");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_CallPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Used for function pointers, we don't really do this at all,
		// would be a pain to implement, so whatever, revert to the VM.
		return false;
	}
};

IMPL_BYTECODE(asBC_FuncPtr)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushPtr(true, "{0}", Context.BCValue_Ptr());
		return true;
	}
};

IMPL_BYTECODE(asBC_LoadThisR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD tmp = *(asPWORD*){0};", Context.VAddress(0));

		// NB: We probably don't need to check the this pointer
		// for nulls, anything that can call a script function will check it for null anyway.

		/*Context.Line("  if (tmp == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");*/

		Context.Line("  tmp = tmp + (short){0};", asBC_SWORDARG0(Context.BC));
		Context.Line("  *(asPWORD*)&l_valueRegister = tmp;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_PshV8)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.PushQWord(false, "*(asQWORD*){0}", Context.VArg(0));
		return true;
	}
};

IMPL_BYTECODE(asBC_DIVu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asUINT divider = *(asUINT*){0};", Context.VArg(2));
		Context.Line("  asUINT operand = *(asUINT*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(asUINT*){0} = operand / divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_MODu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asUINT divider = *(asUINT*){0};", Context.VArg(2));
		Context.Line("  asUINT operand = *(asUINT*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(asUINT*){0} = operand % divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_DIVu64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asQWORD divider = *(asQWORD*){0};", Context.VArg(2));
		Context.Line("  asQWORD operand = *(asQWORD*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(asQWORD*){0} = operand / divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_MODu64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asQWORD divider = *(asQWORD*){0};", Context.VArg(2));
		Context.Line("  asQWORD operand = *(asQWORD*){0};", Context.VArg(1));
		Context.Line("  if (divider == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_DIV0_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("*(asQWORD*){0} = operand % divider;", Context.VArg(0));
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_LoadRObjR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD tmp = *(asPWORD*){0};", Context.VArg(0));
		Context.Line("  if (tmp == 0)");
		Context.Line("  {");
		Context.SyncForException();
		Context.Line("     SCRIPT_NULL_POINTER_EXCEPTION();");
		Context.Line("     return false;");
		Context.Line("  }");
		Context.Line("  tmp = tmp + (short){0};", asBC_SWORDARG1(Context.BC));
		Context.Line("  *(asPWORD*)&l_valueRegister = tmp;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_LoadVObjR)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asPWORD tmp = (asPWORD){0};", Context.VArg(0));
		Context.Line("  tmp = tmp + (short){0};", asBC_SWORDARG1(Context.BC));
		Context.Line("  *(asPWORD*)&l_valueRegister = tmp;");
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_RefCpyV)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		asITypeInfo* Type = (asITypeInfo*)asBC_PTRARG(Context.BC);
		check((Type->GetFlags() & asOBJ_NOCOUNT) != 0);

		Context.Line("{");
		Context.Line("  void** d = (void**)asPWORD({0});", Context.VArg(0));
		Context.Line("  void* s = (void*)*(asPWORD*){0};", Context.StackAddress_At(0));
		Context.Line("  *d = s;");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_JLowZ)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(*(asBYTE*)&l_valueRegister == 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_JLowNZ)
{
	void PrePass(FStaticJITContext& Context) const override
	{
		Context.AddLabel(asBC_INTARG(Context.BC) + 2);
	}

	bool Implement(FStaticJITContext& Context) const override
	{
		Context.CloseLocalState();
		Context.Line("if(*(asBYTE*)&l_valueRegister != 0) {");
		Context.Jump(Context.GetLabel(asBC_INTARG(Context.BC) + 2));
		Context.Line("}");
		return true;
	}

	virtual int32 GetUsageFlags() const override
	{
		return BU_l_valueRegister;
	};
};

IMPL_BYTECODE(asBC_AllocMem)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asUINT size = (asUINT){0};", Context.BCConstant_DWord());
		Context.Line("  asBYTE** var = (asBYTE**){0};", Context.VArg(0));
		Context.Line("  *var = FMemory::Malloc(size);");
		Context.Line("  FMemory::Memzero(*var, size);");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_SetListSize)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asBYTE* var = *(asBYTE**){0};", Context.VArg(0));
		Context.Line("  asUINT off = (asUINT){0};", Context.BCConstant_DWord(0));
		Context.Line("  asUINT size = (asUINT){0};", Context.BCConstant_DWord(1));
		Context.Line("  *(asUINT*)(var+off) = size;");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_PshListElmnt)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asBYTE* var = *(asBYTE**){0};", Context.VArg(0));
		Context.Line("  asUINT off = (asUINT){0};", Context.BCConstant_DWord(0));
		Context.PushPtr(false, "asPWORD(var+off)");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_SetListType)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		Context.Line("{");
		Context.Line("  asBYTE* var = *(asBYTE**){0};", Context.VArg(0));
		Context.Line("  asUINT off = (asUINT){0};", Context.BCConstant_DWord(0));
		Context.Line("  asUINT type = (asUINT){0};", Context.BCValue_DWord(1));
		Context.Line("  *(asUINT*)(var+off) = type;");
		Context.Line("}");
		return true;
	}
};

IMPL_BYTECODE(asBC_POWi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Wtf? Why do we even let you Pow() integers?
		return false;
	}
};

IMPL_BYTECODE(asBC_POWu)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Wtf? Why do we even let you Pow() integers?
		return false;
	}
};

IMPL_BYTECODE(asBC_POWf)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: We skip checking for HUGE_VAL, no point
		Context.Line("*(float*){0} = FMath::Pow(*(float*){1}, *(float*){2});",
			Context.VArg(0),
			Context.VArg(1),
			Context.VArg(2));
		return true;
	}
};

IMPL_BYTECODE(asBC_POWd)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: No double Pow() in unreal, skipping
		return false;
	}
};

IMPL_BYTECODE(asBC_POWdi)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// NB: No double Pow() in unreal, skipping
		return false;
	}
};

IMPL_BYTECODE(asBC_POWi64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Wtf? Why do we even let you Pow() integers?
		return false;
	}
};

IMPL_BYTECODE(asBC_POWu64)
{
	bool Implement(FStaticJITContext& Context) const override
	{
		// Wtf? Why do we even let you Pow() integers?
		return false;
	}
};

FString FAngelscriptBytecode::GetInstrDebugString(asDWORD* BC)
{
	asEBCInstr Instr = (asEBCInstr)*(asBYTE*)BC;
	FString Out = FString::Printf(TEXT("%s "), ANSI_TO_TCHAR(asBCInfo[Instr].name));

	switch( asBCInfo[Instr].type )
	{
	case asBCTYPE_W_ARG:
		Out += FString::Printf(TEXT("%d"), asBC_SWORDARG0(BC));
	break;

	case asBCTYPE_wW_ARG:
	case asBCTYPE_rW_ARG:
		Out += FString::Printf(TEXT("v%d"), asBC_SWORDARG0(BC));
	break;

	case asBCTYPE_wW_rW_ARG:
	case asBCTYPE_rW_rW_ARG:
		Out += FString::Printf(TEXT("v%d, v%d"), asBC_SWORDARG0(BC), asBC_SWORDARG1(BC));
	break;

	case asBCTYPE_wW_W_ARG:
		Out += FString::Printf(TEXT("v%d, %d"), asBC_SWORDARG0(BC), asBC_SWORDARG1(BC));
	break;

	case asBCTYPE_wW_rW_DW_ARG:
	case asBCTYPE_rW_W_DW_ARG:
		switch(Instr)
		{
		case asBC_ADDIf:
		case asBC_SUBIf:
		case asBC_MULIf:
			Out += FString::Printf(TEXT("v%d, v%d, %d"), asBC_SWORDARG0(BC), asBC_SWORDARG1(BC), asBC_FLOATARG(BC+1));
			break;
		default:
			Out += FString::Printf(TEXT("v%d, v%d, %d"), asBC_SWORDARG0(BC), asBC_SWORDARG1(BC), asBC_INTARG(BC+1));
			break;
		}
		break;

	case asBCTYPE_DW_ARG:
		Out += FString::Printf(TEXT("%d"), asBC_INTARG(BC));
	break;

	case asBCTYPE_QW_ARG:
		Out += FString::Printf(TEXT("%I64d"), asBC_QWORDARG(BC));
	break;

	case asBCTYPE_wW_QW_ARG:
	case asBCTYPE_rW_QW_ARG:
		Out += FString::Printf(TEXT("v%d, %I64d"), asBC_SWORDARG0(BC), asBC_QWORDARG(BC));
	break;

	case asBCTYPE_DW_DW_ARG:
		Out += FString::Printf(TEXT("%d, %d"), asBC_DWORDARG(BC), asBC_DWORDARG(BC+1));
	break;

	case asBCTYPE_rW_DW_DW_ARG:
		Out += FString::Printf(TEXT("v%d, %d, %d"), asBC_SWORDARG0(BC), asBC_DWORDARG(BC), asBC_DWORDARG(BC+1));
	break;

	case asBCTYPE_QW_DW_ARG:
		Out += FString::Printf(TEXT("%I64d, %d"), asBC_QWORDARG(BC), asBC_DWORDARG(BC+AS_PTR_SIZE));
	break;

	case asBCTYPE_rW_DW_ARG:
	case asBCTYPE_wW_DW_ARG:
	case asBCTYPE_W_DW_ARG:
		Out += FString::Printf(TEXT("v%d, %d"), asBC_SWORDARG0(BC), asBC_DWORDARG(BC));
		break;

	case asBCTYPE_wW_rW_rW_ARG:
		Out += FString::Printf(TEXT("v%d, v%d, v%d"), asBC_SWORDARG0(BC), asBC_SWORDARG1(BC), asBC_SWORDARG2(BC));
	break;
	}

	return Out;
}

#endif