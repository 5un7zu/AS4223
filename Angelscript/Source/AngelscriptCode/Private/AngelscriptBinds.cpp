#include "AngelscriptBinds.h"

#include "AngelscriptManager.h"

#include "AngelscriptInclude.h"

struct FBindFunction
{
	int32 BindOrder;
	TFunction<void()> Function;

	bool operator<(const FBindFunction& Other) const
	{
		return BindOrder < Other.BindOrder;
	}
};

static TArray<FBindFunction>& GetBindArray()
{
	static TArray<FBindFunction> BindArray;
	return BindArray;
}

void FAngelscriptBinds::RegisterBinds(int32 BindOrder, TFunction<void()> Function)
{
	GetBindArray().Add({BindOrder, Function});
}

void FAngelscriptBinds::CallBinds()
{
	GetBindArray().Sort();
	for (auto& Function : GetBindArray())
		Function.Function();
}

FAngelscriptBinds FAngelscriptBinds::ReferenceClass(FBindString Name)
{
	return FAngelscriptBinds(Name, asOBJ_REF | asOBJ_NOCOUNT | asOBJ_IMPLICIT_HANDLE, 0);
}

FAngelscriptBinds FAngelscriptBinds::ExistingClass(FBindString Name)
{
	return FAngelscriptBinds(Name);
}

int FAngelscriptBinds::GetStructFlags(UScriptStruct* StructType)
{
	auto* Ops = StructType->GetCppStructOps();

	bool HasConstructor;
	bool HasDestructor;
	bool HasAssignmentOperator;
	bool HasCopyConstructor;

	Ops->GetCppTraits(HasConstructor, HasDestructor, HasAssignmentOperator, HasCopyConstructor);

	asDWORD flags = asOBJ_APP_CLASS;
	if( HasConstructor )
		flags |= asOBJ_APP_CLASS_CONSTRUCTOR;
	if( HasDestructor )
		flags |= asOBJ_APP_CLASS_DESTRUCTOR;
	if( HasAssignmentOperator )
		flags |= asOBJ_APP_CLASS_ASSIGNMENT;
	if( HasCopyConstructor )
		flags |= asOBJ_APP_CLASS_COPY_CONSTRUCTOR;

	return flags;
}

FAngelscriptBinds FAngelscriptBinds::ValueClass(FBindString Name, FBindFlags Flags, int32 Size)
{
	auto asFlags = asOBJ_VALUE | Flags.ExtraFlags;
	if (Flags.bPOD)
		asFlags |= asOBJ_POD;
	if (Flags.bTemplate)
		asFlags |= asOBJ_TEMPLATE;

	auto Binds = FAngelscriptBinds(Name, asFlags, Size);
	if (Flags.bTemplate && !Flags.TemplateType.IsEmpty())
	{
		auto& Manager = FAngelscriptManager::Get();
		int32 TemplatePos = Binds.ClassName.ToFString().Find(TEXT("<"));
		Binds.ClassName = Binds.ClassName.ToFString().Left(TemplatePos);
		Binds.ScriptType = Manager.Engine->GetTypeInfoByName(Binds.ClassName.ToCString());
		Binds.ClassName = Binds.ClassName.ToFString() + Flags.TemplateType.ToFString();
	}

	if (Flags.Alignment != -1)
		Binds.ScriptType->alignment = Flags.Alignment;
	return Binds;
}

FAngelscriptBinds::FAngelscriptBinds(FBindString Name, int32 Flags, int32 Size)
	: ClassName(Name)
{
	auto& Manager = FAngelscriptManager::Get();
	int TypeId = Manager.Engine->RegisterObjectType(ClassName.ToCString(), Size, Flags);
	ScriptType = Manager.Engine->GetTypeInfoById(TypeId);
}

FAngelscriptBinds::FAngelscriptBinds(FBindString Name)
	: ClassName(Name)
{
}

void FAngelscriptBinds::GenericMethod(FBindString Signature, void(CDECL *Fun)(asIScriptGeneric*), void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterObjectMethod(ClassName.ToCString(), Signature.ToCString(), asFUNCTION(Fun), asCALL_GENERIC);
	OnBind(FunctionId, UserData);
}

void FAngelscriptBinds::BindBehaviour(asEBehaviours Beh, FBindString Signature, asSFuncPtr Ptr)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterObjectBehaviour(ClassName.ToCString(), Beh, Signature.ToCString(), Ptr, asCALL_THISCALL);
	OnBind(FunctionId, nullptr);
}

int FAngelscriptBinds::PreviouslyBoundFunction = -1;
asIScriptFunction* FAngelscriptBinds::GetPreviousBind()
{
	if (PreviouslyBoundFunction == -1)
		return nullptr;

	auto& Manager = FAngelscriptManager::Get();
	return Manager.Engine->GetFunctionById(PreviouslyBoundFunction);
}

void FAngelscriptBinds::OnBind(int FunctionId, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	if (UserData != nullptr)
	{
		asIScriptFunction* ScriptFunction = Manager.Engine->GetFunctionById(FunctionId);
		if(ScriptFunction != nullptr)
			ScriptFunction->SetUserData(UserData);
	}
	
	PreviouslyBoundFunction = FunctionId;
}

void FAngelscriptBinds::BindExternBehaviour(asEBehaviours Beh, FBindString Signature, asSFuncPtr Ptr, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterObjectBehaviour(ClassName.ToCString(), Beh, Signature.ToCString(), Ptr, asCALL_CDECL_OBJFIRST);
	OnBind(FunctionId, UserData);
}

void FAngelscriptBinds::BindStaticBehaviour(asEBehaviours Beh, FBindString Signature, asSFuncPtr Ptr, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterObjectBehaviour(ClassName.ToCString(), Beh, Signature.ToCString(), Ptr, asCALL_CDECL);
	OnBind(FunctionId, UserData);
}

void FAngelscriptBinds::BindMethod(FBindString Signature, asSFuncPtr Ptr, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterObjectMethod(ClassName.ToCString(), Signature.ToCString(), Ptr, asCALL_THISCALL);
	OnBind(FunctionId, UserData);
}

int FAngelscriptBinds::BindMethodDirect(FBindString ClassName, FBindString Signature, asSFuncPtr Function, asECallConvTypes CallConv, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int32 FunctionId = Manager.Engine->RegisterObjectMethod(ClassName.ToCString(), Signature.ToCString(), Function, CallConv);
	OnBind(FunctionId, UserData);
	return FunctionId;
}

int FAngelscriptBinds::BindExternMethod(FBindString Signature, asSFuncPtr Ptr, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterObjectMethod(ClassName.ToCString(), Signature.ToCString(), Ptr, asCALL_CDECL_OBJFIRST);
	OnBind(FunctionId, UserData);

	return FunctionId;
}

void FAngelscriptBinds::BindProperty(FBindString Signature, size_t Offset)
{
	auto& Manager = FAngelscriptManager::Get();
	Manager.Engine->RegisterObjectProperty(ClassName.ToCString(), Signature.ToCString(), Offset);
}

int FAngelscriptBinds::BindGlobalFunction(FBindString Signature, asSFuncPtr Function, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterGlobalFunction(Signature.ToCString(), Function, asCALL_CDECL);
	OnBind(FunctionId, UserData);

	return FunctionId;
}

int FAngelscriptBinds::BindGlobalFunction(FBindString Signature, asSFuncPtr Function, FBindString FuncName, bool bTrivial, void* UserData)
{
	int Result = BindGlobalFunction(Signature.ToCString(), Function, UserData);
	SCRIPT_NATIVE_FUNCTION(FuncName.ToCString_EnsureConstant(), bTrivial);
	return Result;
}

int FAngelscriptBinds::BindGlobalFunctionDirect(FBindString Signature, asSFuncPtr Function, asECallConvTypes CallConv, void* UserData)
{
	auto& Manager = FAngelscriptManager::Get();
	int FunctionId = Manager.Engine->RegisterGlobalFunction(Signature.ToCString(), Function, CallConv);
	OnBind(FunctionId, UserData);

	return FunctionId;
}

void FAngelscriptBinds::BindGlobalVariable(FBindString Signature, const void* Address)
{
	auto& Manager = FAngelscriptManager::Get();
	Manager.Engine->RegisterGlobalProperty(Signature.ToCString(), (void*)Address);
}

FAngelscriptBinds::FEnumBind::FEnumBind(FBindString Name)
{
	EnumName = Name;

	auto& Manager = FAngelscriptManager::Get();
	auto* PrevNamespace = Manager.Engine->GetDefaultNamespace();

	Manager.Engine->RegisterEnum(Name.ToCString());
}

void FAngelscriptBinds::FEnumBind::FEnumElement::operator=(int32 Value)
{
	auto& Manager = FAngelscriptManager::Get();
	auto* PrevNamespace = Manager.Engine->GetDefaultNamespace();

	auto AnsiEnumName = Bind->EnumName.ToCString();
	Manager.Engine->RegisterEnumValue(AnsiEnumName, Name.ToCString(), Value);
}

FAngelscriptBinds::FNamespace::FNamespace(FBindString Name)
{
	auto& Manager = FAngelscriptManager::Get();
	PrevNamespace.SetDynamic(Manager.Engine->GetDefaultNamespace());
	Manager.Engine->SetDefaultNamespace(Name.ToCString());
}

FAngelscriptBinds::FNamespace::~FNamespace()
{
	auto& Manager = FAngelscriptManager::Get();
	Manager.Engine->SetDefaultNamespace(PrevNamespace.ToCString());
}

asITypeInfo* FAngelscriptBinds::GetTypeInfo()
{
	if (ScriptType == nullptr && !ClassName.IsEmpty())
	{
		auto& Manager = FAngelscriptManager::Get();
		ScriptType = Manager.Engine->GetTypeInfoByName(ClassName.ToCString());
	}
	return ScriptType;
}

bool FAngelscriptBinds::HasMethod(const FString& MethodName)
{
	auto* Type = GetTypeInfo();
	if (!ensure(Type != nullptr))
		return false;
	return Type->GetMethodByName(TCHAR_TO_ANSI(*MethodName)) != nullptr;
}

bool FAngelscriptBinds::HasGetter(const FString& PropertyName)
{
	TArray<ANSICHAR, TInlineAllocator<64>> FuncName;
	FuncName.SetNumUninitialized(PropertyName.Len() + 4);
	FuncName[0] = 'G';
	FuncName[1] = 'e';
	FuncName[2] = 't';
	for (int32 i = 0, Count = PropertyName.Len(); i < Count; ++i)
		FuncName[i + 3] = (ANSICHAR)PropertyName[i];
	FuncName[FuncName.Num() - 1] = '\0';

	auto* Type = GetTypeInfo();
	if (!ensure(Type != nullptr))
		return false;
	return Type->GetMethodByName(&FuncName[0]) != nullptr;
}

bool FAngelscriptBinds::HasSetter(const FString& PropertyName)
{
	TArray<ANSICHAR, TInlineAllocator<64>> FuncName;
	FuncName.SetNumUninitialized(PropertyName.Len() + 4);
	FuncName[0] = 'S';
	FuncName[1] = 'e';
	FuncName[2] = 't';
	for (int32 i = 0, Count = PropertyName.Len(); i < Count; ++i)
		FuncName[i + 3] = (ANSICHAR)PropertyName[i];
	FuncName[FuncName.Num() - 1] = '\0';

	auto* Type = GetTypeInfo();
	if (!ensure(Type != nullptr))
		return false;
	return Type->GetMethodByName(&FuncName[0]) != nullptr;
}