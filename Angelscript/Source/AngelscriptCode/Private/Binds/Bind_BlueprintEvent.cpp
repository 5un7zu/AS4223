#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"

#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include "Helper_FunctionSignature.h"

#define AS_EVENT_MAX_ARGS 16
#define AS_EVENT_MAX_SIZE 1024

struct FScriptCall;
static FScriptCall* GCurrentCall = nullptr;
static FScriptCall* GStoredCall = nullptr;

static TMap<UClass*, TMap<FString, UFunction*>> GBlueprintEventsByScriptName;

UFunction* GetBlueprintEventByScriptName(UClass* Class, const FString& ScriptName)
{
	UClass* CheckClass = Class;
	while(CheckClass != nullptr)
	{
		auto* List = GBlueprintEventsByScriptName.Find(CheckClass);
		if (List != nullptr)
		{
			auto** Function = List->Find(ScriptName);
			if (Function != nullptr)
			{
				return *Function;
			}
		}
		CheckClass = CheckClass->GetSuperClass();
	}

	return nullptr;
}

#define SCRIPTCALL_INLINE FORCEINLINE_DEBUGGABLE
struct alignas(64) FScriptCall
{
	struct FArgumentInBuffer
	{
		FAngelscriptTypeUsage Type;
		SIZE_T Offset;
		void* Reference;
	};

	uint8 ArgumentBuffer[AS_EVENT_MAX_SIZE];
	FArgumentInBuffer ArgumentTypes[AS_EVENT_MAX_ARGS];
	int32 ArgumentIndex = 0;
	SIZE_T ArgumentOffset = 0;
	void* ReturnRef = nullptr;
	FAngelscriptTypeUsage ReturnType;

	SCRIPTCALL_INLINE void ResetNonArgumentVariables()
	{
		ArgumentIndex = 0;
		ArgumentOffset = 0;
		ReturnRef = nullptr;
		ReturnType.Type = nullptr;
	}

	SCRIPTCALL_INLINE void ResetArguments()
	{
		for (int32 i = 0; i < ArgumentIndex; ++i)
		{
			void* StoredPtr = &ArgumentBuffer[ArgumentTypes[i].Offset];
			ArgumentTypes[i].Type.DestructValue(StoredPtr);
		}

		ResetNonArgumentVariables();
	}

	SCRIPTCALL_INLINE void ResetArgumentsAndCopyBackReferences()
	{
		for (int32 i = 0; i < ArgumentIndex; ++i)
		{
			auto& ArgType = ArgumentTypes[i];
			void* StoredPtr = &ArgumentBuffer[ArgType.Offset];

			if (ArgType.Type.bIsReference && !ArgType.Type.bIsConst)
				ArgType.Type.CopyValue(StoredPtr, ArgType.Reference);

			ArgType.Type.DestructValue(StoredPtr);
		}

		ResetNonArgumentVariables();
	}

	template<bool TCheckErrors = true>
	SCRIPTCALL_INLINE void PushArgument(FAngelscriptTypeUsage& Type, void* ValueRef)
	{
		if ((TCheckErrors || DO_CHECK) && ArgumentIndex >= AS_EVENT_MAX_ARGS)
		{
			ResetArguments();
			FAngelscriptManager::Throw("Too many arguments to event.");
			return;
		}

		int32 ArgumentAlign = Type.GetValueAlignment();
		int32 ArgumentSize = Type.GetValueSize();

		ArgumentOffset = Align(ArgumentOffset, ArgumentAlign);

		if ((TCheckErrors || DO_CHECK) && ArgumentOffset + ArgumentSize >= AS_EVENT_MAX_SIZE)
		{
			ResetArguments();
			FAngelscriptManager::Throw("Arguments to event too large.");
			return;
		}

		auto& ArgType = ArgumentTypes[ArgumentIndex];
		ArgType.Type = Type;
		ArgType.Offset = ArgumentOffset;

		void* StoredPtr = &ArgumentBuffer[ArgumentOffset];
		Type.ConstructValue(StoredPtr);

		if (Type.bIsReference)
		{
			void* OrigValueRef = *(void**)ValueRef;
			Type.CopyValue(OrigValueRef, StoredPtr);
			ArgType.Reference = OrigValueRef;
		}
		else
		{
			Type.CopyValue(ValueRef, StoredPtr);
		}

		ArgumentOffset += ArgumentSize;
		ArgumentIndex += 1;
	}

	SCRIPTCALL_INLINE void ReturnInto(FAngelscriptTypeUsage& Type, void* ValueRef)
	{
		ReturnRef = ValueRef;
		ReturnType = Type;
	}

	SCRIPTCALL_INLINE void ExecutePreamble()
	{
		// TODO: Check argument types to event's argument list so we don't cause crashes

		check(GCurrentCall == this);
		check(IsInGameThread());
		GCurrentCall = nullptr;

		// Make sure we have a return value set if needed
		if (ReturnRef != nullptr)
		{
			ArgumentOffset = Align(ArgumentOffset, ReturnType.GetValueAlignment());

			check(ArgumentOffset + ReturnType.GetValueSize() <= AS_EVENT_MAX_SIZE);
			ReturnType.ConstructValue(&ArgumentBuffer[ArgumentOffset]);
		}
	}

	SCRIPTCALL_INLINE void ExecuteCleanup()
	{
		if (ReturnRef != nullptr)
		{
			ReturnType.CopyValue(&ArgumentBuffer[ArgumentOffset], ReturnRef);
			ReturnType.DestructValue(&ArgumentBuffer[ArgumentOffset]);
		}

		ResetArgumentsAndCopyBackReferences();

		// We store one call struct for future use
		if (GStoredCall == nullptr)
		{
			GStoredCall = this;
		}
		else
		{
			this->~FScriptCall();
			FMemory::Free(this);
		}
	}

	SCRIPTCALL_INLINE void ExecuteEvent(UObject* Object, FName EventName)
	{
		// TODO: Check argument types to event's argument list so we don't cause crashes
		UFunction* Function = Object->FindFunctionChecked(EventName);

		// Make sure we have a return value set if needed
#if DO_CHECK
		if (Function->ReturnValueOffset == MAX_uint16)
		{
			check(ReturnRef == nullptr);
		}
		else
		{
			check(ReturnRef != nullptr);
		}
#endif

		ExecutePreamble();

		check(Function->ReturnValueOffset == MAX_uint16 || ArgumentOffset == Function->ReturnValueOffset);

		Object->ProcessEvent(Function, &ArgumentBuffer[0]);

		ExecuteCleanup();
	}

	SCRIPTCALL_INLINE void ExecuteDelegate(FScriptDelegate& Delegate)
	{
		ExecutePreamble();

		Delegate.ProcessDelegate<UObject>(&ArgumentBuffer[0]);

		ExecuteCleanup();
	}

	SCRIPTCALL_INLINE void ExecuteMulticastDelegate(FMulticastScriptDelegate& Delegate)
	{
		ExecutePreamble();

		Delegate.ProcessMulticastDelegate<UObject>(&ArgumentBuffer[0]);

		ExecuteCleanup();
	}
};

SCRIPTCALL_INLINE FScriptCall& CurrentCall()
{
	if (GCurrentCall == nullptr)
	{
		if (GStoredCall != nullptr)
		{
			GCurrentCall = GStoredCall;
			GStoredCall = nullptr;
		}
		else
		{
			GCurrentCall = (FScriptCall*)FMemory::Malloc(sizeof(FScriptCall), alignof(FScriptCall));
			new(GCurrentCall) FScriptCall();
		}
	}
	return *GCurrentCall;
}

FORCEINLINE FScriptCall& CurrentCall_NoCheck()
{
	return *GCurrentCall;
}

FAngelscriptBinds::FBind Bind_BlueprintEvents(FAngelscriptBinds::EOrder::Late, []
{
	auto& Manager = FAngelscriptManager::Get();
	auto& Types = FAngelscriptType::GetTypes();
	for (auto Type : Types)
	{
		if (!Type->DescribesCompleteType(FAngelscriptTypeUsage::DefaultUsage))
			continue;

		// We need specific operations to be able to use this as an event argument
		if (!Type->CanConstruct(FAngelscriptTypeUsage::DefaultUsage))
			continue;
		if (!Type->CanCopy(FAngelscriptTypeUsage::DefaultUsage))
			continue;
		if (!Type->CanDestruct(FAngelscriptTypeUsage::DefaultUsage))
			continue;

		FString PushTypeName = Type->GetAngelscriptTypeName();
		Manager.BoundBlueprintEventArgumentSpecializations.Add(PushTypeName);

		// Create a 'push argument' function
		TSharedPtr<FAngelscriptType>* TypePtr = new TSharedPtr<FAngelscriptType>(Type);
		FString Decl = FString::Printf(TEXT("void __Evt_PushArgument__%s(const %s& Value)"),
			*PushTypeName,
			*Type->GetAngelscriptDeclaration(FAngelscriptTypeUsage::DefaultUsage));

		FAngelscriptBinds::BindGlobalFunction(Decl, [](void* ArgumentRef)
		{
			FAngelscriptTypeUsage Type;
			Type.Type = *FAngelscriptManager::GetCurrentFunctionUserData<TSharedPtr<FAngelscriptType>>();

			CurrentCall().PushArgument(Type, ArgumentRef);
		}, TypePtr);

		// Create a 'push argument ref' function
		Decl = FString::Printf(TEXT("void __Evt_PushArgumentRef__%s(const %s& Value, bool bConstRef)"),
			*PushTypeName,
			*Type->GetAngelscriptDeclaration(FAngelscriptTypeUsage::DefaultUsage));

		FAngelscriptBinds::BindGlobalFunction(Decl, [](void* ArgumentRef, bool bConstRef)
		{
			FAngelscriptTypeUsage Type;
			Type.Type = *FAngelscriptManager::GetCurrentFunctionUserData<TSharedPtr<FAngelscriptType>>();
			Type.bIsReference = true;
			Type.bIsConst = bConstRef;

			CurrentCall().PushArgument(Type, &ArgumentRef);
		}, TypePtr);

		// Create a 'set return ref' function
		Decl = FString::Printf(TEXT("void __Evt_ReturnInto__%s(const %s& Value)"),
			*PushTypeName,
			*Type->GetAngelscriptDeclaration(FAngelscriptTypeUsage::DefaultUsage));
		FAngelscriptBinds::BindGlobalFunction(Decl, [](void* InRef)
		{
			FAngelscriptTypeUsage Type;
			Type.Type = *FAngelscriptManager::GetCurrentFunctionUserData<TSharedPtr<FAngelscriptType>>();

			CurrentCall().ReturnInto(Type, InRef);
		}, TypePtr);
	}

	// Bind a generic 'push argument' function that does a runtime type lookup
	FAngelscriptBinds::BindGlobalFunction("void __Evt_PushArgument(const ?& Value)", [](void* ArgumentRef, int ArgumentType)
	{
		FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromTypeId(ArgumentType);

		if (!Type.CanConstruct() || !Type.CanCopy() || !Type.CanDestruct())
		{
			ensure(false);
			CurrentCall().ResetArguments();
			FAngelscriptManager::Throw("Attempted to push invalid event argument type.");
			return;
		}

		CurrentCall().PushArgument(Type, ArgumentRef);
	});

	// Bind a generic 'push argument ref' function that does a runtime type lookup
	FAngelscriptBinds::BindGlobalFunction("void __Evt_PushArgumentRef(const ?& Value, bool bConstRef)",
	[](void* ArgumentRef, int ArgumentType, bool bConstRef)
	{
		FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromTypeId(ArgumentType);
		if (!Type.CanConstruct() || !Type.CanCopy() || !Type.CanDestruct())
		{
			ensure(false);
			CurrentCall().ResetArguments();
			FAngelscriptManager::Throw("Attempted to push invalid event argument type.");
			return;
		}

		Type.bIsReference = true;
		Type.bIsConst = bConstRef;

		CurrentCall().PushArgument(Type, &ArgumentRef);
	});

	// Bind a generic 'set return ref' function that does a runtime type lookup
	FAngelscriptBinds::BindGlobalFunction("void __Evt_ReturnInto(const ?& Value)", [](void* InRef, int InType)
	{
		FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromTypeId(InType);
		if (!Type.CanConstruct() || !Type.CanCopy() || !Type.CanDestruct())
		{
			ensure(false);
			CurrentCall().ResetArguments();
			FAngelscriptManager::Throw("Attempted to return event into invalid type.");
			return;
		}

		CurrentCall().ReturnInto(Type, InRef);
	});

	// Bind the actual call execution
	FAngelscriptBinds::BindGlobalFunction("void __Evt_Execute(UObject Object, const FName& Name)", [](UObject* Object, const FName& Name)
	{
		CurrentCall().ExecuteEvent(Object, Name);
	});

	// Generic call delegate
	FAngelscriptBinds::BindGlobalFunction("void __Evt_ExecuteDelegate(const _FScriptDelegate& Delegate)",
	[](FScriptDelegate& Delegate)
	{
		// TODO: Signature checking?

		CurrentCall().ExecuteDelegate(Delegate);
	});

	// Generic call multicast delegate
	FAngelscriptBinds::BindGlobalFunction("void __Evt_ExecuteDelegate(const _FMulticastScriptDelegate& Delegate)",
	[](FMulticastScriptDelegate& Delegate)
	{
		// TODO: Signature checking?

		CurrentCall().ExecuteMulticastDelegate(Delegate);
	});
});

// Called from Bind_BlueprintCallable
struct FBlueprintEventSignature
{
	FAngelscriptTypeUsage ReturnType;
	FAngelscriptTypeUsage Arguments[AS_EVENT_MAX_ARGS];
	FAngelscriptTypeUsage MixinType;
	int32 ArgCount = 0;
	int32 OutReferences[AS_EVENT_MAX_ARGS];
	int32 OutCount = 0;
	FName FunctionName;
	UObject* StaticObject = nullptr;
	bool bInitReturn = false;
	bool bZeroReturnPtr = false;
};

void CallStaticWithSignature(asIScriptGeneric* Generic)
{
	auto* Function = Generic->GetFunction();
	auto* Sig = (FBlueprintEventSignature*)Function->GetUserData();

	FScriptCall& Call = CurrentCall();
	for (int32 Arg = 0; Arg < Sig->ArgCount; ++Arg)
		Call.PushArgument<false>(Sig->Arguments[Arg], Generic->GetAddressOfArg(Arg));
	if (Sig->ReturnType.IsValid())
	{
		void* ReturnPtr = Generic->GetAddressOfReturnLocation();
		if (Sig->bInitReturn)
			Sig->ReturnType.ConstructValue(ReturnPtr);
		else if (Sig->bZeroReturnPtr)
			*(void**)ReturnPtr = nullptr;
		Call.ReturnInto(Sig->ReturnType, ReturnPtr);
	}
	Call.ExecuteEvent(Sig->StaticObject, Sig->FunctionName);
}

void CallEventWithSignature(asIScriptGeneric* Generic)
{
	auto* Function = Generic->GetFunction();
	auto* Sig = (FBlueprintEventSignature*)Function->GetUserData();

	FScriptCall& Call = CurrentCall();
	for (int32 Arg = 0; Arg < Sig->ArgCount; ++Arg)
		Call.PushArgument<false>(Sig->Arguments[Arg], Generic->GetAddressOfArg(Arg));
	if (Sig->ReturnType.IsValid())
	{
		void* ReturnPtr = Generic->GetAddressOfReturnLocation();
		if (Sig->bInitReturn)
			Sig->ReturnType.ConstructValue(ReturnPtr);
		else if (Sig->bZeroReturnPtr)
			*(void**)ReturnPtr = nullptr;
		Call.ReturnInto(Sig->ReturnType, ReturnPtr);
	}
	Call.ExecuteEvent((UObject*)Generic->GetObject(), Sig->FunctionName);
}

void CallMixinWithSignature(asIScriptGeneric* Generic)
{
	auto* Function = Generic->GetFunction();
	auto* Sig = (FBlueprintEventSignature*)Function->GetUserData();

	FScriptCall& Call = CurrentCall();

	UObject* MixinObject = (UObject*)Generic->GetObject();
	Call.PushArgument<false>(Sig->MixinType, &MixinObject);
	for (int32 Arg = 0; Arg < Sig->ArgCount; ++Arg)
		Call.PushArgument<false>(Sig->Arguments[Arg], Generic->GetAddressOfArg(Arg));
	if (Sig->ReturnType.IsValid())
	{
		void* ReturnPtr = Generic->GetAddressOfReturnLocation();
		if (Sig->bInitReturn)
			Sig->ReturnType.ConstructValue(ReturnPtr);
		else if (Sig->bZeroReturnPtr)
			*(void**)ReturnPtr = nullptr;
		Call.ReturnInto(Sig->ReturnType, ReturnPtr);
	}
	Call.ExecuteEvent(Sig->StaticObject, Sig->FunctionName);
}

static const FName NAME_Event_DeprecatedFunction("DeprecatedFunction");
void BindBlueprintEvent(TSharedRef<FAngelscriptType> InType, UFunction* Function, FAngelscriptMethodBind& DBBind)
{

#if AS_USE_BIND_DB
	FAngelscriptFunctionSignature Signature;
	Signature.InitFromDB(InType, Function, DBBind, /* bInitTypes= */ true);

#elif !AS_USE_BIND_DB
	// Don't bind functions that are deprecated
	if (Function->HasMetaData(NAME_Event_DeprecatedFunction))
		return;

	FAngelscriptFunctionSignature Signature(InType, Function);
#endif

	// Don't bind things that have types that are unknown to us
	if (!Signature.bAllTypesValid)
		return;
	if (Signature.ArgumentTypes.Num() > AS_EVENT_MAX_ARGS)
		return;

	auto* Sig = new FBlueprintEventSignature;
	Sig->FunctionName = Function->GetFName();
	Sig->ArgCount = Signature.ArgumentTypes.Num();
	Sig->ReturnType = Signature.ReturnType;
	for (int32 i = 0; i < Sig->ArgCount; ++i)
		Sig->Arguments[i] = Signature.ArgumentTypes[i];

	if (Sig->ReturnType.IsValid())
	{
		Sig->bInitReturn = Sig->ReturnType.CanConstruct() && Sig->ReturnType.NeedConstruct();
		Sig->bZeroReturnPtr = !Sig->bInitReturn && (Sig->ReturnType.bIsReference || Sig->ReturnType.Type->IsObjectPointer());
	}

	if (Signature.bStaticInScript)
	{
		Sig->StaticObject = InType->GetClass(FAngelscriptTypeUsage::DefaultUsage)->ClassDefaultObject;

		FAngelscriptBinds::FNamespace Namespace(Signature.ClassName);
		int32 FunctionId = FAngelscriptBinds::BindGlobalFunctionDirect(Signature.Declaration,
			asFUNCTION(CallStaticWithSignature), asCALL_GENERIC, Sig);
		Signature.ModifyScriptFunction(FunctionId);
	}
	else if (Signature.bStaticInUnreal)
	{
		Sig->StaticObject = InType->GetClass(FAngelscriptTypeUsage::DefaultUsage)->ClassDefaultObject;

		Sig->MixinType = FAngelscriptTypeUsage();
		Sig->MixinType.Type = InType;
		Sig->MixinType.bIsHandle = true;

		int32 FunctionId = FAngelscriptBinds::BindMethodDirect(
			Signature.ClassName,
			Signature.Declaration,
			asFUNCTION(CallMixinWithSignature), asCALL_GENERIC, Sig);
		Signature.ModifyScriptFunction(FunctionId);
	}
	else
	{
		int32 FunctionId = FAngelscriptBinds::BindMethodDirect(InType->GetAngelscriptTypeName(),
			Signature.Declaration,
			asFUNCTION(CallEventWithSignature), asCALL_GENERIC, Sig);
		Signature.ModifyScriptFunction(FunctionId);
	}

	GBlueprintEventsByScriptName.FindOrAdd(CastChecked<UClass>(Function->GetOuter())).Add(Signature.ScriptName, Function);

#if !AS_USE_BIND_DB
	Signature.WriteToDB(DBBind);
#endif
}

template<bool TIsMulticast, bool TErrorIfUnbound>
void CallDelegateEvent(asIScriptGeneric* Generic)
{
	auto* Function = Generic->GetFunction();
	auto* Sig = (FBlueprintEventSignature*)Function->GetUserData();
	void* Object = Generic->GetObject();

	FScriptCall& Call = CurrentCall();
	for (int32 Arg = 0; Arg < Sig->ArgCount; ++Arg)
		Call.PushArgument<false>(Sig->Arguments[Arg], Generic->GetAddressOfArg(Arg));
	if (Sig->ReturnType.IsValid())
	{
		void* ReturnPtr = Generic->GetAddressOfReturnLocation();
		if (Sig->bInitReturn)
			Sig->ReturnType.ConstructValue(ReturnPtr);
		else if (Sig->bZeroReturnPtr)
			*(void**)ReturnPtr = nullptr;
		Call.ReturnInto(Sig->ReturnType, ReturnPtr);
	}

	if (!TIsMulticast)
	{
		FScriptDelegate& ScriptDelegate = *(FScriptDelegate*)Object;
		if (!ScriptDelegate.IsBound())
		{
			if (TErrorIfUnbound)
			{
				FAngelscriptManager::Throw("Executing unbound delegate.");
			}
			Call.ResetArguments();
			return;
		}

		Call.ExecuteDelegate(ScriptDelegate);
	}
	else
	{
		FMulticastScriptDelegate& ScriptDelegate = *(FMulticastScriptDelegate*)Object;
		if (!ScriptDelegate.IsBound())
		{
			if (TErrorIfUnbound)
			{
				FAngelscriptManager::Throw("Executing unbound delegate.");
			}
			Call.ResetArguments();
			return;
		}

		Call.ExecuteMulticastDelegate(ScriptDelegate);
	}
}

void BindDelegateEvent(FAngelscriptBinds& Delegate_, UFunction* Function, bool bIsMulticast)
{
	FAngelscriptTypeUsage ReturnType;
	TArray<FAngelscriptTypeUsage> ArgumentTypes;
	TArray<FString> ArgumentNames;
	TArray<FString> ArgumentDefaults;

	bool bAllTypesValid = true;

	// Map all properties in the UFunction to FAngelscriptTypes
	for( TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & CPF_Parm); ++It )
	{
		UProperty* Property = *It;
		FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromProperty(Property);

		if (!Type.IsValid() || !Type.CanCopy() || !Type.CanConstruct() || !Type.CanDestruct())
		{
			bAllTypesValid = false;
			break;
		}

		if( Property->PropertyFlags & CPF_ReturnParm )
		{
			ensure(!ReturnType.IsValid());
			ReturnType = Type;
		}
		else
		{
			ArgumentTypes.Add(Type);
			ArgumentNames.Add(Property->GetName());
		}
	}

	// Don't bind things that have types that are unknown to us
	if (!bAllTypesValid)
		return;
	if (ArgumentTypes.Num() > AS_EVENT_MAX_ARGS)
		return;

	auto* Sig = new FBlueprintEventSignature;
	Sig->FunctionName = Function->GetFName();
	Sig->ArgCount = ArgumentTypes.Num();
	Sig->ReturnType = ReturnType;
	for (int32 i = 0; i < Sig->ArgCount; ++i)
		Sig->Arguments[i] = ArgumentTypes[i];

	if (Sig->ReturnType.IsValid())
	{
		Sig->bInitReturn = Sig->ReturnType.CanConstruct() && Sig->ReturnType.NeedConstruct();
		Sig->bZeroReturnPtr = !Sig->bInitReturn && (Sig->ReturnType.bIsReference || Sig->ReturnType.Type->IsObjectPointer());
	}

	if (bIsMulticast)
	{
		Delegate_.GenericMethod(
			FAngelscriptType::BuildFunctionDeclaration(ReturnType, TEXT("Broadcast"), ArgumentTypes, ArgumentNames, ArgumentDefaults, true),
			&CallDelegateEvent<true,false>, Sig);
	}
	else
	{
		Delegate_.GenericMethod(
			FAngelscriptType::BuildFunctionDeclaration(ReturnType, TEXT("Execute"), ArgumentTypes, ArgumentNames, ArgumentDefaults, true),
			&CallDelegateEvent<false,true>, Sig);

		Delegate_.GenericMethod(
			FAngelscriptType::BuildFunctionDeclaration(ReturnType, TEXT("ExecuteIfBound"), ArgumentTypes, ArgumentNames, ArgumentDefaults, true),
			&CallDelegateEvent<false,false>, Sig);
	}
}