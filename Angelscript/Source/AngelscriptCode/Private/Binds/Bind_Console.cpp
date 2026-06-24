#include "HAL/IConsoleManager.h"
#include "Engine/World.h"

#include "AngelscriptManager.h"
#include "AngelscriptBinds.h"
#include "AngelscriptSharedPtr.h"

template<typename VarType>
struct FScriptConsoleVariable
{
	IConsoleVariable* Variable = nullptr;

	FScriptConsoleVariable(const FString& Name, VarType DefaultValue)
	{
		Variable = IConsoleManager::Get().FindConsoleVariable(*Name);
		if (Variable == nullptr)
			Variable = IConsoleManager::Get().RegisterConsoleVariable(*Name, DefaultValue, TEXT(""));
	}

	float GetFloat() const
	{
		if (Variable == nullptr)
			return 0.f;
		return Variable->GetFloat();
	}

	float GetInt() const
	{
		if (Variable == nullptr)
			return 0.f;
		return Variable->GetInt();
	}
};

FAngelscriptBinds::FBind Bind_ConsoleVariables((int32)FAngelscriptBinds::EOrder::Late - 1, []
{
	FBindFlags Flags;
	auto FConsoleVariable_ = FAngelscriptBinds::ValueClass<FScriptConsoleVariable<int32>>("FConsoleVariable", Flags);

	FConsoleVariable_.Constructor("void f(const FString& Name, int DefaultValue)",
	[](void* Memory, const FString& Name, int32 DefaultValue)
	{
		new(Memory) FScriptConsoleVariable<int32>(Name, DefaultValue);
	});

	FConsoleVariable_.Constructor("void f(const FString& Name, float DefaultValue)",
	[](void* Memory, const FString& Name, float DefaultValue)
	{
		new(Memory) FScriptConsoleVariable<float>(Name, DefaultValue);
	});

	FConsoleVariable_.Destructor("void f()",
	[](FScriptConsoleVariable<int32>* Memory)
	{
		Memory->~FScriptConsoleVariable<int32>();
	});


	FConsoleVariable_.Method("float GetFloat() const", &FScriptConsoleVariable<float>::GetFloat);
	FConsoleVariable_.Method("int GetInt() const", &FScriptConsoleVariable<int>::GetInt);
});

struct FScriptConsoleCommand
{
	IConsoleCommand* Command = nullptr;

	FScriptConsoleCommand(const FString& Name, const FString& FunctionName)
	{
#if !UE_BUILD_SHIPPING
		auto* Context = asGetActiveContext();
		asIScriptFunction* Function = Context->GetFunction();
		if (!ensure(Function != nullptr))
			return;

		asIScriptModule* Module = Function->GetModule();
		if (!ensure(Module != nullptr))
			return;

		FString Decl = FString::Printf(TEXT("void %s(const TArray<FString>& Args)"), *FunctionName);
		auto* CallFunction = Module->GetFunctionByDecl(TCHAR_TO_ANSI(*Decl));
		if (CallFunction == nullptr)
		{
			FAngelscriptManager::Throw("Could not find global function to bind as console command.");
			return;
		}

		TAngelscriptSharedPtr<asIScriptFunction> FunPtr = CallFunction;

		auto* Existing = IConsoleManager::Get().FindConsoleObject(*Name);
		if (Existing != nullptr)
			IConsoleManager::Get().UnregisterConsoleObject(Existing);

		Command = IConsoleManager::Get().RegisterConsoleCommand(*Name, TEXT(""),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[FunPtr](const TArray<FString>& Args, UWorld* World)
		{
			if (!FunPtr.IsValid())
				return;
			auto* Module = FunPtr->GetModule();
			if (Module == nullptr)
				return;

			FAngelscriptContext Context(World);
			Context->Prepare(FunPtr.Get());
			Context->SetArgAddress(0, (void*)&Args);
			Context->Execute();
		}));
#endif
	}

	~FScriptConsoleCommand()
	{
#if !UE_BUILD_SHIPPING
		IConsoleManager::Get().UnregisterConsoleObject(Command);
#endif
	}
};

FAngelscriptBinds::FBind Bind_ConsoleCommands((int32)FAngelscriptBinds::EOrder::Late - 1, []
{
	FBindFlags Flags;
	auto FConsoleCommand_ = FAngelscriptBinds::ValueClass<FScriptConsoleCommand>("FConsoleCommand", Flags);

	FConsoleCommand_.Constructor("void f(const FString& Name, const FName& FunctionName)",
	[](void* Memory, const FString& Name, const FName& FunctionName)
	{
		new(Memory) FScriptConsoleCommand(Name, FunctionName.ToString());
	});

	FConsoleCommand_.Destructor("void f()",
	[](FScriptConsoleCommand* Memory)
	{
		Memory->~FScriptConsoleCommand();
	});
});