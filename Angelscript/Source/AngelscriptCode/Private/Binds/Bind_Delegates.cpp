#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"

#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include "Helper_CppType.h"

struct FDelegateOps
{
	UDelegateFunction* SignatureFunction;
};

// From Bind_BlueprintEvent.cpp
extern void BindDelegateEvent(FAngelscriptBinds& Delegate_, UFunction* Function, bool bIsMulticast);

struct FScriptDelegateType : TAngelscriptCppType<FScriptDelegate>
{
	FString Name;
	UDelegateFunction* Function;

	FScriptDelegateType(const FString& InName, UDelegateFunction* InFunction)
		: Name(InName)
		, Function(InFunction)
	{
	}

	FScriptDelegateType()
		: Function(nullptr)
	{}

	FORCEINLINE UDelegateFunction* GetSignature(const FAngelscriptTypeUsage& Usage) const
	{
		if (Function != nullptr)
			return Function;
		check(Usage.ScriptClass != nullptr);
		void* UserData = Usage.ScriptClass->GetUserData();
		check(UserData != FAngelscriptType::TAG_UserData_Delegate);
		check(UserData != FAngelscriptType::TAG_UserData_Multicast_Delegate);
		return (UDelegateFunction*)UserData;
	}

	FORCEINLINE UDelegateFunction* GetSignatureMaybeTagged(const FAngelscriptTypeUsage& Usage) const
	{
		if (Function != nullptr)
			return Function;
		check(Usage.ScriptClass != nullptr);
		void* UserData = Usage.ScriptClass->GetUserData();
		if (UserData == FAngelscriptType::TAG_UserData_Delegate)
			return nullptr;
		if (UserData == FAngelscriptType::TAG_UserData_Multicast_Delegate)
			return nullptr;
		return (UDelegateFunction*)UserData;
	}

	void* GetData() const override
	{
		return Function;
	}

	FString GetAngelscriptTypeName() const override
	{
		return Name;
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		auto* Prop = NewObject<UDelegateProperty>(Params.Outer, Params.PropertyName, RF_Public);
		Prop->SignatureFunction = GetSignature(Usage);
		return Prop;
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		FScriptDelegate* ValuePtr = (FScriptDelegate*)Data.StackPtr;
		new(ValuePtr) FScriptDelegate();

		if (Usage.bIsReference)
		{
			FScriptDelegate& ObjRef = Stack.StepCompiledInRef<UDelegateProperty, FScriptDelegate>(ValuePtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<UDelegateProperty>(ValuePtr);
			Context->SetArgObject(ArgumentIndex, ValuePtr);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return !Usage.bIsReference;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		void* ReturnedObject = Context->GetReturnObject();
		if (ReturnedObject == nullptr)
			return;
		*(FScriptDelegate*)Destination = *(FScriptDelegate*)ReturnedObject;
	}

	bool CanQueryPropertyType() const override
	{
		return false;
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		auto* DelegateProp = Cast<UDelegateProperty>(Property);
		if (DelegateProp == nullptr)
			return false;
		auto* Signature = GetSignatureMaybeTagged(Usage);
		if (Signature != nullptr)
		{
			return DelegateProp->SignatureFunction == Signature;
		}
		else
		{
			check(Usage.ScriptClass != nullptr);
			FString CheckName = ANSI_TO_TCHAR(Usage.ScriptClass->GetName());
			return DelegateProp->SignatureFunction->GetFName().GetPlainNameString() == CheckName;
		}
	}

	bool DefaultValue_AngelscriptFallback(const FAngelscriptTypeUsage& Usage, FString& OutAngelscriptValue) const
	{
		OutAngelscriptValue = Name + TEXT("()");
		return true;
	}
};

void DeclareDelegate(UDelegateFunction* Function)
{
	FString Decl = TEXT("F");
	Decl += Function->GetName();
	Decl.RemoveFromEnd(TEXT("__DelegateSignature"));

	FAngelscriptType::Register(MakeShared<FScriptDelegateType>(Decl, Function));

	auto Delegate_ = FAngelscriptBinds::ValueClass<FScriptDelegate>(Decl, FBindFlags());
	Delegate_.Constructor("void f()", [](FScriptDelegate* Delegate)
	{
		new(Delegate) FScriptDelegate();
	});

	Delegate_.Destructor("void f()", [](FScriptDelegate* Delegate)
	{
		Delegate->~FScriptDelegate();
	});

	FString CopyDecl = FString::Printf(TEXT("void f(const %s& Other)"), *Decl);
	Delegate_.Constructor(CopyDecl, [](FScriptDelegate* Delegate, FScriptDelegate* Other)
	{
		new(Delegate) FScriptDelegate(*Other);
	});

	FString AssignDecl = FString::Printf(TEXT("%s& opAssign(const %s& Other)"), *Decl, *Decl);
	Delegate_.Method(AssignDecl, [](FScriptDelegate* Delegate, FScriptDelegate* Other)
	{
		*Delegate = *Other;
	});
}

void BindDelegateUFunction(FScriptDelegate* Delegate, UObject* InObject, const FName& InFunctionName)
{
	if (InObject == nullptr)
	{
		FAngelscriptManager::Throw("Null object passed to BindUFunction.");
		return;
	}

	UFunction* CallFunction = InObject->FindFunction(InFunctionName);
	if (CallFunction == nullptr)
	{
		const FString Debug = FString::Printf(TEXT("\nCould not find function %s\nIs it declared UFUNCTION()?"), *InFunctionName.ToString());
		FAngelscriptManager::Throw(TCHAR_TO_ANSI(*Debug));
		return;
	}

	FDelegateOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<FDelegateOps>();
	if (!CallFunction->IsSignatureCompatibleWith(Ops->SignatureFunction))
	{
		FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
		return;
	}

	Delegate->BindUFunction(InObject, InFunctionName);
}

void DeclareDelegateOperations(UDelegateFunction* Function)
{
	FDelegateOps* Ops = new FDelegateOps;
	Ops->SignatureFunction = Function;

	FString Decl = TEXT("F");
	Decl += Function->GetName();
	Decl.RemoveFromEnd(TEXT("__DelegateSignature"));

	auto Delegate_ = FAngelscriptBinds::ExistingClass(Decl);

	Delegate_.Method("bool IsBound() const", [](FScriptDelegate* Delegate)
	{
		return Delegate->IsBound();
	});

	Delegate_.Method("UObject GetUObject() const", [](FScriptDelegate* Delegate)
	{
		return Delegate->GetUObject();
	});

	Delegate_.Method("FName GetFunctionName() const", [](FScriptDelegate* Delegate)
	{
		return Delegate->GetFunctionName();
	});

	Delegate_.Method("void Clear()", [](FScriptDelegate* Delegate)
	{
		return Delegate->Clear();
	});

	Delegate_.Constructor("void f(UObject Object, const FName& FunctionName)",
	[](FScriptDelegate* Delegate, UObject* InObject, const FName& InFunctionName)
	{
		new(Delegate) FScriptDelegate();
		BindDelegateUFunction(Delegate, InObject, InFunctionName);
	}, Ops);

	Delegate_.Method("void BindUFunction(UObject Object, const FName& FunctionName)", BindDelegateUFunction, Ops);
	Delegate_.Method("void BindUFunction(const FName& FunctionName)",
	[](FScriptDelegate* Delegate, const FName& InFunctionName)
	{
		auto* Global = FAngelscriptManager::Get().FindGlobalFunction(InFunctionName);
		if (Global == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		UObject* InObject = Global->Object.Get();
		UFunction* CallFunction = Global->Function.Get();
		if (InObject == nullptr || CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		BindDelegateUFunction(Delegate, InObject, InFunctionName);
	}, Ops);

	BindDelegateEvent(Delegate_, Function, false);
}

struct FMulticastScriptDelegateType : TAngelscriptCppType<FMulticastScriptDelegate>
{
	FString Name;
	UDelegateFunction* Function;

	FMulticastScriptDelegateType(const FString& InName, UDelegateFunction* InFunction)
		: Name(InName)
		, Function(InFunction)
	{
	}

	FMulticastScriptDelegateType()
		: Function(nullptr)
	{}

	FORCEINLINE UDelegateFunction* GetSignature(const FAngelscriptTypeUsage& Usage) const
	{
		if (Function != nullptr)
			return Function;
		check(Usage.ScriptClass != nullptr);
		void* UserData = Usage.ScriptClass->GetUserData();
		check(UserData != FAngelscriptType::TAG_UserData_Delegate);
		check(UserData != FAngelscriptType::TAG_UserData_Multicast_Delegate);
		return (UDelegateFunction*)UserData;
	}

	FORCEINLINE UDelegateFunction* GetSignatureMaybeTagged(const FAngelscriptTypeUsage& Usage) const
	{
		if (Function != nullptr)
			return Function;
		check(Usage.ScriptClass != nullptr);
		void* UserData = Usage.ScriptClass->GetUserData();
		if (UserData == FAngelscriptType::TAG_UserData_Delegate)
			return nullptr;
		if (UserData == FAngelscriptType::TAG_UserData_Multicast_Delegate)
			return nullptr;
		return (UDelegateFunction*)UserData;
	}

	void* GetData() const override
	{
		return Function;
	}

	FString GetAngelscriptTypeName() const override
	{
		return Name;
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		auto* Prop = NewObject<UMulticastDelegateProperty>(Params.Outer, Params.PropertyName, RF_Public);
		Prop->SignatureFunction = GetSignature(Usage);
		Prop->SetPropertyFlags(CPF_BlueprintAssignable | CPF_BlueprintCallable);
		return Prop;
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override
	{
		return !Usage.bIsReference;
	}

	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		FMulticastScriptDelegate* ValuePtr = (FMulticastScriptDelegate*)Data.StackPtr;
		new(ValuePtr) FMulticastScriptDelegate();

		if (Usage.bIsReference)
		{
			FMulticastScriptDelegate& ObjRef = Stack.StepCompiledInRef<UMulticastDelegateProperty, FMulticastScriptDelegate>(ValuePtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<UMulticastDelegateProperty>(ValuePtr);
			Context->SetArgObject(ArgumentIndex, ValuePtr);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return !Usage.bIsReference;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		void* ReturnedObject = Context->GetReturnObject();
		if (ReturnedObject == nullptr)
			return;
		*(FMulticastScriptDelegate*)Destination = *(FMulticastScriptDelegate*)ReturnedObject;
	}

	bool CanQueryPropertyType() const override
	{
		return false;
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		auto* DelegateProp = Cast<UMulticastDelegateProperty>(Property);
		if (DelegateProp == nullptr)
			return false;
		auto* Signature = GetSignatureMaybeTagged(Usage);
		if (Signature != nullptr)
		{
			return DelegateProp->SignatureFunction == Signature;
		}
		else
		{
			check(Usage.ScriptClass != nullptr);
			FString CheckName = ANSI_TO_TCHAR(Usage.ScriptClass->GetName());
			return DelegateProp->SignatureFunction->GetFName().GetPlainNameString() == CheckName;
		}
	}

	bool DefaultValue_AngelscriptFallback(const FAngelscriptTypeUsage& Usage, FString& OutAngelscriptValue) const
	{
		OutAngelscriptValue = Name + TEXT("()");
		return true;
	}
};

void DeclareMulticastDelegate(UDelegateFunction* Function)
{
	FString Decl = TEXT("F");
	Decl += Function->GetName();
	Decl.RemoveFromEnd(TEXT("__DelegateSignature"));

	FAngelscriptType::Register(MakeShared<FMulticastScriptDelegateType>(Decl, Function));

	auto Delegate_ = FAngelscriptBinds::ValueClass<FMulticastScriptDelegate>(Decl, FBindFlags());
	Delegate_.Constructor("void f()", [](FMulticastScriptDelegate* Delegate)
	{
		new(Delegate) FMulticastScriptDelegate();
	});

	Delegate_.Destructor("void f()", [](FMulticastScriptDelegate* Delegate)
	{
		Delegate->~FMulticastScriptDelegate();
	});

	FString CopyDecl = FString::Printf(TEXT("void f(const %s& Other)"), *Decl);
	Delegate_.Constructor(CopyDecl, [](FMulticastScriptDelegate* Delegate, FMulticastScriptDelegate* Other)
	{
		new(Delegate) FMulticastScriptDelegate(*Other);
	});

	FString AssignDecl = FString::Printf(TEXT("%s& opAssign(const %s& Other)"), *Decl, *Decl);
	Delegate_.Method(AssignDecl, [](FMulticastScriptDelegate* Delegate, FMulticastScriptDelegate* Other)
	{
		*Delegate = *Other;
	});
}

void AddMulticastDelegateUFunction(FMulticastScriptDelegate* Delegate, UObject* InObject, const FName& InFunctionName)
{
	if (InObject == nullptr)
	{
		FAngelscriptManager::Throw("Null object passed to BindUFunction.");
		return;
	}

	UFunction* CallFunction = InObject->FindFunction(InFunctionName);
	if (CallFunction == nullptr)
	{
		FAngelscriptManager::Throw("Could not find function with this name. Is it declared UFUNCTION()?");
		return;
	}

	FDelegateOps* Ops = FAngelscriptManager::GetCurrentFunctionUserData<FDelegateOps>();
	if (!CallFunction->IsSignatureCompatibleWith(Ops->SignatureFunction))
	{
		FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
		return;
	}

	FScriptDelegate InnerDelegate;
	InnerDelegate.BindUFunction(InObject, InFunctionName);

	Delegate->AddUnique(InnerDelegate);
}

void DeclareMulticastDelegateOperations(UDelegateFunction* Function)
{
	FDelegateOps* Ops = new FDelegateOps;
	Ops->SignatureFunction = Function;

	FString Decl = TEXT("F");
	Decl += Function->GetName();
	Decl.RemoveFromEnd(TEXT("__DelegateSignature"));

	auto Delegate_ = FAngelscriptBinds::ExistingClass(Decl);

	Delegate_.Method("bool IsBound() const", [](FMulticastScriptDelegate* Delegate)
	{
		return Delegate->IsBound();
	});

	Delegate_.Method("void Clear()", [](FMulticastScriptDelegate* Delegate)
	{
		return Delegate->Clear();
	});

	Delegate_.Method("void AddUFunction(UObject Object, const FName& FunctionName)", AddMulticastDelegateUFunction, Ops);
	Delegate_.Method("void AddUFunction(const FName& FunctionName)",
	[](FMulticastScriptDelegate* Delegate, const FName& InFunctionName)
	{
		auto* Global = FAngelscriptManager::Get().FindGlobalFunction(InFunctionName);
		if (Global == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		UObject* InObject = Global->Object.Get();
		UFunction* CallFunction = Global->Function.Get();
		if (InObject == nullptr || CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		AddMulticastDelegateUFunction(Delegate, InObject, InFunctionName);
	}, Ops);

	Delegate_.Method("void Unbind(UObject Object, const FName& FunctionName)",
	[](FMulticastScriptDelegate* Delegate, UObject* Object, const FName& InFunctionName)
	{
		Delegate->Remove(Object, InFunctionName);
	});

	Delegate_.Method("void UnbindObject(UObject Object)",
	[](FMulticastScriptDelegate* Delegate, UObject* Object, const FName& InFunctionName)
	{
		Delegate->RemoveAll(Object);
	});

	BindDelegateEvent(Delegate_, Function, true);
}

FAngelscriptBinds::FBind Bind_Delegate_Declarations(FAngelscriptBinds::EOrder::Early, []
{
	FAngelscriptScopeTimer Timer(TEXT("delegate declarations"));

	FAngelscriptType::SetScriptDelegate(MakeShared<FScriptDelegateType>());
	FAngelscriptType::SetScriptMulticastDelegate(MakeShared<FMulticastScriptDelegateType>());

	for (UDelegateFunction* Function : TObjectRange<UDelegateFunction>())
	{
		if (Function->HasAnyFunctionFlags(FUNC_MulticastDelegate))
			DeclareMulticastDelegate(Function);
		else
			DeclareDelegate(Function);
	}

	FAngelscriptType::RegisterTypeFinder([](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UDelegateProperty* DelegateProperty = Cast<UDelegateProperty>(Property);
		if (DelegateProperty == nullptr)
			return false;

		auto Type = FAngelscriptType::GetByData(DelegateProperty->SignatureFunction);
		if (Type.IsValid())
		{
			Usage.Type = Type;
			return true;
		}

		return false;
	});

	FAngelscriptType::RegisterTypeFinder([](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UMulticastDelegateProperty* DelegateProperty = Cast<UMulticastDelegateProperty>(Property);
		if (DelegateProperty == nullptr)
			return false;

		auto Type = FAngelscriptType::GetByData(DelegateProperty->SignatureFunction);
		if (Type.IsValid())
		{
			Usage.Type = Type;
			return true;
		}

		return false;
	});

	auto Delegate_ = FAngelscriptBinds::ValueClass<FScriptDelegate>("_FScriptDelegate", FBindFlags());
	Delegate_.Constructor("void f()", [](FScriptDelegate* Delegate)
	{
		new(Delegate) FScriptDelegate();
	});

	Delegate_.Destructor("void f()", [](FScriptDelegate* Delegate)
	{
		Delegate->~FScriptDelegate();
	});

	Delegate_.Constructor("void f(const _FScriptDelegate& Other)",
	[](FScriptDelegate* Delegate, FScriptDelegate* Other)
	{
		new(Delegate) FScriptDelegate(*Other);
	});

	Delegate_.Method("_FScriptDelegate& opAssign(const _FScriptDelegate& Other)",
	[](FScriptDelegate* Delegate, FScriptDelegate* Other)
	{
		*Delegate = *Other;
	});

	Delegate_.Method("bool IsBound() const",
	[](FScriptDelegate* Delegate)
	{
		return Delegate->IsBound();
	});

	Delegate_.Method("void Clear()",
	[](FScriptDelegate* Delegate)
	{
		Delegate->Clear();
	});

	auto MulticastDelegate_ = FAngelscriptBinds::ValueClass<FMulticastScriptDelegate>("_FMulticastScriptDelegate", FBindFlags());
	MulticastDelegate_.Constructor("void f()", [](FMulticastScriptDelegate* Delegate)
	{
		new(Delegate) FMulticastScriptDelegate();
	});


	MulticastDelegate_.Destructor("void f()", [](FMulticastScriptDelegate* Delegate)
	{
		Delegate->~FMulticastScriptDelegate();
	});

	MulticastDelegate_.Constructor("void f(const _FMulticastScriptDelegate& Other)",
	[](FMulticastScriptDelegate* Delegate, FMulticastScriptDelegate* Other)
	{
		new(Delegate) FMulticastScriptDelegate(*Other);
	});

	MulticastDelegate_.Method("_FMulticastScriptDelegate& opAssign(const _FMulticastScriptDelegate& Other)",
	[](FMulticastScriptDelegate* Delegate, FMulticastScriptDelegate* Other)
	{
		*Delegate = *Other;
	});

	MulticastDelegate_.Method("bool IsBound() const",
	[](FMulticastScriptDelegate* Delegate)
	{
		return Delegate->IsBound();
	});

	MulticastDelegate_.Method("void Clear()",
	[](FMulticastScriptDelegate* Delegate)
	{
		Delegate->Clear();
	});
});

FAngelscriptBinds::FBind Bind_Delegates(FAngelscriptBinds::EOrder::Late, []
{
	FAngelscriptScopeTimer Timer(TEXT("delegate bindings"));

	for (UDelegateFunction* Function : TObjectRange<UDelegateFunction>())
	{
		if (Function->HasAnyFunctionFlags(FUNC_MulticastDelegate))
			DeclareMulticastDelegateOperations(Function);
		else
			DeclareDelegateOperations(Function);
	}

	// A way to look up the delegate signature from an arbitrary script delegate type,
	// this is used by auto-generated code to bind to generic script delegates.
	FAngelscriptBinds::BindGlobalFunction("UDelegateFunction __DelegateSignature(?&)",
	[](void* Ptr, int TypeId)
	{
		asITypeInfo* Type = FAngelscriptManager::Get().Engine->GetTypeInfoById(TypeId);
		check(Type);
		check(Type->GetFlags() & asOBJ_VALUE);
		return Type->GetUserData();
	});

	auto MulticastDelegate_ = FAngelscriptBinds::ExistingClass("_FMulticastScriptDelegate");
	MulticastDelegate_.Method("void AddUFunction(UObject Object, const FName& FunctionName, UDelegateFunction Signature)",
	[](FMulticastScriptDelegate* Delegate, UObject* InObject, const FName& InFunctionName, UDelegateFunction* Signature)
	{
		if (InObject == nullptr)
		{
			FAngelscriptManager::Throw("Null object passed to AddUFunction.");
			return;
		}

		if (Signature == nullptr)
		{
			FAngelscriptManager::Throw("Null signature passed to AddUFunction.");
			return;
		}

		UFunction* CallFunction = InObject->FindFunction(InFunctionName);
		if (CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find function in object with this name. Is it declared UFUNCTION()?");
			return;
		}

		if (!CallFunction->IsSignatureCompatibleWith(Signature))
		{
			FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
			return;
		}

		FScriptDelegate InnerDelegate;
		InnerDelegate.BindUFunction(InObject, InFunctionName);

		Delegate->AddUnique(InnerDelegate);
	});

	MulticastDelegate_.Method("void AddUFunction(const FName& FunctionName, UDelegateFunction Signature)",
	[](FMulticastScriptDelegate* Delegate, const FName& InFunctionName, UDelegateFunction* Signature)
	{
		if (Signature == nullptr)
		{
			FAngelscriptManager::Throw("Null signature passed to AddUFunction.");
			return;
		}

		auto* Global = FAngelscriptManager::Get().FindGlobalFunction(InFunctionName, true);
		if (Global == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		UObject* InObject = Global->Object.Get();
		UFunction* CallFunction = Global->Function.Get();
		if (InObject == nullptr || CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		if (!CallFunction->IsSignatureCompatibleWith(Signature))
		{
			FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
			return;
		}

		FScriptDelegate InnerDelegate;
		InnerDelegate.BindUFunction(InObject, InFunctionName);

		Delegate->AddUnique(InnerDelegate);
	});

	MulticastDelegate_.Method("void Unbind(UObject Object, const FName& FunctionName)",
	[](FMulticastScriptDelegate* Delegate, UObject* Object, const FName& InFunctionName)
	{
		Delegate->Remove(Object, InFunctionName);
	});

	MulticastDelegate_.Method("void UnbindObject(UObject Object)",
	[](FMulticastScriptDelegate* Delegate, UObject* Object, const FName& InFunctionName)
	{
		Delegate->RemoveAll(Object);
	});

	auto Delegate_ = FAngelscriptBinds::ExistingClass("_FScriptDelegate");
	Delegate_.Method("void BindUFunction(UObject Object, const FName& FunctionName, UDelegateFunction Signature)",
	[](FScriptDelegate* Delegate, UObject* InObject, const FName& InFunctionName, UDelegateFunction* Signature)
	{
		if (InObject == nullptr)
		{
			FAngelscriptManager::Throw("Null object passed to BindUFunction.");
			return;
		}

		if (Signature == nullptr)
		{
			FAngelscriptManager::Throw("Null signature passed to BindUFunction.");
			return;
		}

		UFunction* CallFunction = InObject->FindFunction(InFunctionName);
		if (CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find function in object with this name. Is it declared UFUNCTION()?");
			return;
		}

		if (!CallFunction->IsSignatureCompatibleWith(Signature))
		{
			FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
			return;
		}

		Delegate->BindUFunction(InObject, InFunctionName);
	});

	Delegate_.Constructor("void f(UObject Object, const FName& FunctionName, UDelegateFunction Signature)",
	[](FScriptDelegate* Delegate, UObject* InObject, const FName& InFunctionName, UDelegateFunction* Signature)
	{
		new(Delegate) FScriptDelegate();

		if (InObject == nullptr)
		{
			FAngelscriptManager::Throw("Null object passed to BindUFunction.");
			return;
		}

		if (Signature == nullptr)
		{
			FAngelscriptManager::Throw("Null signature passed to BindUFunction.");
			return;
		}

		UFunction* CallFunction = InObject->FindFunction(InFunctionName);
		if (CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find function in object with this name. Is it declared UFUNCTION()?");
			return;
		}

		if (!CallFunction->IsSignatureCompatibleWith(Signature))
		{
			FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
			return;
		}

		Delegate->BindUFunction(InObject, InFunctionName);
	});

	Delegate_.Method("void BindUFunction(const FName& FunctionName, UDelegateFunction Signature)",
	[](FScriptDelegate* Delegate, const FName& InFunctionName, UDelegateFunction* Signature)
	{
		if (Signature == nullptr)
		{
			FAngelscriptManager::Throw("Null signature passed to BindUFunction.");
			return;
		}

		auto* Global = FAngelscriptManager::Get().FindGlobalFunction(InFunctionName, true);
		if (Global == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		UObject* InObject = Global->Object.Get();
		UFunction* CallFunction = Global->Function.Get();
		if (InObject == nullptr || CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function with this name.");
			return;
		}

		if (!CallFunction->IsSignatureCompatibleWith(Signature))
		{
			FAngelscriptManager::Throw("Function is not compatible with delegate signature.");
			return;
		}

		Delegate->BindUFunction(InObject, InFunctionName);
	});

	Delegate_.Method("UObject GetUObject() const", [](FScriptDelegate* Delegate)
	{
		return Delegate->GetUObject();
	});

	Delegate_.Method("FName GetFunctionName() const", [](FScriptDelegate* Delegate)
	{
		return Delegate->GetFunctionName();
	});
});
