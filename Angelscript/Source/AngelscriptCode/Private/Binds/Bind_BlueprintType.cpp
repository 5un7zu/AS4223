#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptCodeModule.h"
#include "ClassGenerator/ASClass.h"

#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/Package.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"

#include "Helper_AngelscriptArguments.h"
#include "Helper_PODType.h"
#include "Helper_ToString.h"
#include "Helper_PropertyBind.h"

#include "AngelscriptDocs.h"

#if WITH_EDITOR
#include "HAL/FileManager.h"
#include "SourceCodeNavigation.h"
#endif

static const FName NAME_BlueprintType("BlueprintType");
static const FName NAME_NotBlueprintType("NotBlueprintType");
static const FName NAME_NotInAngelscript("NotInAngelscript");
static const FName NAME_ScriptCallable("ScriptCallable");
static const FName NAME_Func_Tooltip("ToolTip");

/**
 * Type operations for an UObject type.
 */
struct FUObjectType : TAngelscriptPODType<UObject*>
{
	UClass* Class = nullptr;
	FString ClassName;
	asITypeInfo* ClassScriptType = nullptr;

	FUObjectType(UClass* InClass, const FString& InClassName, asITypeInfo* InScriptType = nullptr)
		: Class(InClass), ClassName(InClassName), ClassScriptType(InScriptType)
	{
	}

	FUObjectType() {}

	virtual FString GetAngelscriptTypeName() const override
	{
		ensure(Class != nullptr);
		return ClassName;
	}

	virtual class asITypeInfo* GetAngelscriptTypeInfo(const FAngelscriptTypeUsage& Usage) const override
	{
		return ClassScriptType;
	}

	virtual FString GetAngelscriptTypeName(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Class != nullptr)
			return ClassName;
		else if (Usage.ScriptClass != nullptr)
			return ANSI_TO_TCHAR(Usage.ScriptClass->GetName());

		ensure(false);
		return TEXT("");
	}

	virtual UClass* GetClass(const FAngelscriptTypeUsage& Usage) const override
	{
		return Class;
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		return Class != nullptr || Usage.ScriptClass != nullptr;
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		auto* Property = NewObject<UObjectProperty>(Params.Outer, Params.PropertyName, RF_Public);
		if (Class != nullptr)
			Property->PropertyClass = Class;
		else
			Property->PropertyClass = (UClass*)Usage.ScriptClass->GetUserData();

		return Property;
	}

	// UObject Types are never directly queried for a property implementation.
	// These are returned by a specialized type finder for performance reasons.
	bool CanQueryPropertyType() const override
	{
		return false;
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		UObjectProperty* ObjectProp = Cast<UObjectProperty>(Property);
		if (ObjectProp == nullptr)
			return false;

		if (Class != nullptr)
		{
			return ObjectProp->PropertyClass == Class;
		}
		else
		{
			check(Usage.ScriptClass != nullptr);
			UClass* AssociatedClass = (UClass*)Usage.ScriptClass->GetUserData();
			if (AssociatedClass != nullptr)
			{
				return ObjectProp->PropertyClass == AssociatedClass;
			}
			else
			{
				// Workaround: We don't know our actual type yet, so
				// we compare the script types by name.
				FString CheckName = ANSI_TO_TCHAR(Usage.ScriptClass->GetName());
				CheckName.RemoveFromStart(TEXT("U"));
				CheckName.RemoveFromStart(TEXT("A"));

				FString PropClassName = ObjectProp->PropertyClass->GetName();
				return PropClassName == CheckName;
			}
		}

		UClass* CheckClass = Class ? Class : (UClass*)Usage.ScriptClass->GetUserData();
	}

	bool HasReferences(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool IsObjectPointer() const override { return true; }
	void EmitReferenceInfo(const FAngelscriptTypeUsage& Usage, class UASClass* GeneratedClass, SIZE_T AtOffset) const override
	{
		GeneratedClass->EmitObjectReference(AtOffset, NAME_None, GCRT_Object);
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		UObject** ArgPtr = (UObject**)Data.StackPtr;
		if (Usage.bIsReference)
		{
			UObject*& ObjRef = Stack.StepCompiledInRef<UObjectPropertyBase, UObject*>(ArgPtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<UObjectPropertyBase>(ArgPtr);
			TSetAngelscriptArgument<UObject*>(Context, ArgumentIndex, *ArgPtr);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return !Usage.bIsReference;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		*(UObject**)Destination = TGetAngelscriptReturnValue<UObject*>(Context);
	}

	bool DefaultValue_UnrealToAngelscript(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		if (InValue == TEXT("null") || InValue == TEXT("nullptr") || InValue == TEXT(""))
		{
			OutValue = TEXT("nullptr");
			return true;
		}
		if (InValue == TEXT("this"))
		{
			OutValue = TEXT("this");
			return true;
		}
		if (InValue == TEXT("WorldContext"))
		{
			OutValue = TEXT("WorldContext");
			return true;
		}
		return false;
	}

	bool DefaultValue_AngelscriptToUnreal(const FAngelscriptTypeUsage& Usage, const FString& InValue, FString& OutValue) const override
	{
		if (InValue == TEXT("null") || InValue == TEXT("nullptr"))
		{
			OutValue = TEXT("");
			return true;
		}
		return false;
	}

	bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }

	void ConstructValue(const FAngelscriptTypeUsage& Usage, void* Address) const override
	{
		*(UObject**)Address = nullptr;
	}

	int32 GetValueAlignment(const FAngelscriptTypeUsage& Usage) const
	{
		return alignof(UObject*);
	}

	bool CanHashValue(const FAngelscriptTypeUsage& Usage) const
	{
		return true;
	}

	uint32 GetHash(const FAngelscriptTypeUsage& Usage, const void* Address) const
	{
		return GetTypeHash(*(UObject**)Address);
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		UObject*& Object = Usage.ResolvePrimitive<UObject*>(Address);

		if (Class != nullptr)
		{
			const TCHAR* Prefix = (Class->HasAnyClassFlags(CLASS_Native) || Class->bIsScriptClass) ? Class->GetPrefixCPP() : TEXT("");
			Value.Type = Prefix + Class->GetName();
		}
		else if (Usage.ScriptClass != nullptr)
		{
			Value.Type = Usage.ScriptClass->GetName();
		}

		Value.Usage = Usage;
		Value.Address = Address;

		if (Object == nullptr)
		{
			Value.Value = TEXT("nullptr");
			Value.bHasMembers = false;
		}
		else
		{
			FString Suffix;
			auto& Delegate = FAngelscriptCodeModule::GetDebugObjectSuffix();
			if (Delegate.IsBound())
			{
				Delegate.Execute(Object, Suffix);
			}

			auto* ObjClass = Object->GetClass();
			Value.Value = FString::Printf(TEXT("{ %s %s(%s%s) }"),
				*Object->GetName(),
				*Suffix,
				(ObjClass->HasAnyClassFlags(CLASS_Native) || ObjClass->bIsScriptClass) ? ObjClass->GetPrefixCPP() : TEXT(""),
				*ObjClass->GetName());


			auto* ScriptType = (asITypeInfo*)ObjClass->ScriptTypePtr;
			Value.bHasMembers = ObjClass->PropertyLink != nullptr || (ScriptType != nullptr && ScriptType->GetPropertyCount() != 0);
		}

		return true;
	}

	bool GetDebuggerScope(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerScope& Scope) const override
	{
		UObject*& Object = Usage.ResolvePrimitive<UObject*>(Address);

		if (Object == nullptr)
			return false;

		TSet<FString> FoundProperties;

		FDebuggerValue NameValue;
		NameValue.Name = TEXT("Name");
		NameValue.Type = TEXT("FString");
		NameValue.Value = TEXT("n\"") + Object->GetName() + TEXT("\"");
		Scope.Values.Add(MoveTemp(NameValue));

		auto* ObjClass = Object->GetClass();
		for (TFieldIterator<UProperty> It(ObjClass); It; ++It)
		{
			UProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_BlueprintVisible | CPF_Edit))
				continue;

			// Can't bind static arrays. SAD!
			if (Property->ArrayDim != 1)
				continue;

			FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!PropUsage.IsValid())
				continue;

			FDebuggerValue DbgValue;
			if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(Object), DbgValue, Property))
			{
				DbgValue.Name = Property->GetName();
				FoundProperties.Add(DbgValue.Name);
				Scope.Values.Add(MoveTemp(DbgValue));
			}
		}

		auto* ScriptType = (asITypeInfo*)ObjClass->ScriptTypePtr;
		if (ScriptType == nullptr)
		{
			auto ASType = FAngelscriptType::GetByClass(ObjClass);
			if (ASType.IsValid())
				ScriptType = ASType->GetAngelscriptTypeInfo(FAngelscriptTypeUsage::DefaultUsage);
		}

		if (ScriptType != nullptr)
		{
			int32 PropCount = ScriptType->GetPropertyCount();
			for (int32 i = 0; i < PropCount; ++i)
			{
				const char* PropName;
				int32 Offset;
				ScriptType->GetProperty(i, &PropName, nullptr, nullptr, nullptr, &Offset);

				FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(ScriptType, i);

				FDebuggerValue VarValue;
				if (PropUsage.GetDebuggerValue((void*)((SIZE_T)Object + (SIZE_T)Offset), VarValue))
				{
					VarValue.Name = ANSI_TO_TCHAR(PropName);
					if (!FoundProperties.Contains(VarValue.Name))
					{
						Scope.Values.Add(MoveTemp(VarValue));
						FoundProperties.Add(VarValue.Name);
					}
				}
			}
		}

		if (ScriptType != nullptr)
		{
			int32 FuncCount = ScriptType->GetMethodCount();
			for (int32 i = 0; i < FuncCount; ++i)
			{
				asIScriptFunction* ScriptFunction = ScriptType->GetMethodByIndex(i);
				if (!ScriptFunction->IsReadOnly())
					continue;
				if (ScriptFunction->GetParamCount() != 0)
					continue;
				if (ScriptFunction->GetObjectType()->GetUserData() == UObject::StaticClass())
					continue;

				FString FuncName = ANSI_TO_TCHAR(ScriptFunction->GetName());
				if (FuncName.StartsWith(TEXT("Get")))
				{
					FString VarName = FuncName.Mid(3);

					FDebuggerValue VarValue;
					if (!FoundProperties.Contains(VarName))
					{
						if (GetDebuggerValueFromFunction(ScriptFunction, Object, VarValue))
						{
							VarValue.Name = VarName;
							Scope.Values.Add(MoveTemp(VarValue));
						}
						FoundProperties.Add(VarName);
					}
				}
			}
		}

		return true;
	}

	bool GetDebuggerMember(const FAngelscriptTypeUsage& Usage, void* Address, const FString& Member, struct FDebuggerValue& Value) const override
	{
		UObject*& Object = Usage.ResolvePrimitive<UObject*>(Address);

		if (Object == nullptr)
			return false;

		if (Member == TEXT("Name"))
		{
			Value.Name = TEXT("Name");
			Value.Type = TEXT("FString");
			Value.Value = TEXT("n\"") + Object->GetName() + TEXT("\"");
			return true;
		}

		auto* ObjClass = Object->GetClass();
		auto* ScriptType = (asITypeInfo*)ObjClass->ScriptTypePtr;
		if (ScriptType == nullptr)
		{
			auto ASType = FAngelscriptType::GetByClass(ObjClass);
			if (ASType.IsValid())
				ScriptType = ASType->GetAngelscriptTypeInfo(FAngelscriptTypeUsage::DefaultUsage);
		}

		if (Member.EndsWith(TEXT("()")) && ScriptType != nullptr)
		{
			FString FunctionName = Member.Mid(0, Member.Len() - 2);
			asIScriptFunction* ScriptFunction = ScriptType->GetMethodByName(TCHAR_TO_ANSI(*FunctionName));
			if (ScriptFunction != nullptr)
			{
				if (GetDebuggerValueFromFunction(ScriptFunction, Object, Value))
				{
					Value.Name = Member;
					return true;
				}
			}
		}

		for (TFieldIterator<UProperty> It(ObjClass); It; ++It)
		{
			UProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_BlueprintVisible | CPF_Edit))
				continue;

			if (Property->GetName() != Member)
				continue;

			// Can't bind static arrays. SAD!
			if (Property->ArrayDim != 1)
				continue;

			FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!PropUsage.IsValid())
				continue;

			if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(Object), Value, Property))
			{
				Value.Name = Property->GetName();
				return true;
			}
		}

		if (ScriptType != nullptr)
		{
			int32 PropCount = ScriptType->GetPropertyCount();
			for (int32 i = 0; i < PropCount; ++i)
			{
				const char* PropName;
				int32 Offset;
				ScriptType->GetProperty(i, &PropName, nullptr, nullptr, nullptr, &Offset);

				FString Name = ANSI_TO_TCHAR(PropName);
				if (Name != Member)
					continue;

				FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(ScriptType, i);
				if (PropUsage.GetDebuggerValue((void*)((SIZE_T)Object + (SIZE_T)Offset), Value))
				{
					Value.Name = Name;
					return true;
				}
			}
		}

		if (ScriptType != nullptr)
		{
			FString FunctionName = TEXT("Get") + Member;
			asIScriptFunction* ScriptFunction = ScriptType->GetMethodByName(TCHAR_TO_ANSI(*FunctionName));
			if (ScriptFunction != nullptr && ScriptFunction->IsReadOnly())
			{
				if (GetDebuggerValueFromFunction(ScriptFunction, Object, Value))
				{
					Value.Name = Member;
					return true;
				}
			}
		}

		return false;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		FString ClassHeaderPath = FAngelscriptBindDatabase::GetHeaderForClass(Class);
		if (ClassHeaderPath.Len() != 0)
		{
			OutCppForm.CppType = ClassName + TEXT("*");
			if (!ClassHeaderPath.Contains(TEXT("NoExportTypes.h")))
				OutCppForm.CppHeader = FString::Printf(TEXT("#include \"%s\""), *ClassHeaderPath);
		}

		OutCppForm.CppGenericType = TEXT("UObject*");
		return true;
	}
};

static void BindUClass(UClass* Class, const FString& TypeName)
{
	// Bind into angelscript engine
	auto Class_ = FAngelscriptBinds::ReferenceClass(TypeName);

	// Register angelscript type
	auto Type = MakeShared<FUObjectType>(Class, TypeName, Class_.GetTypeInfo());
	FAngelscriptType::Register(Type);

	// Tell the angelscript type what UClass is associated with it
	auto* TypeInfo = Class_.GetTypeInfo();
	if (TypeInfo)
		TypeInfo->SetUserData(Class);

#if WITH_EDITOR
	const FString& Tooltip = Class->GetMetaData(NAME_Func_Tooltip);
	if (Tooltip.Len() != 0)
		FAngelscriptDocs::AddUnrealDocumentationForType(TypeInfo->GetTypeId(), Tooltip);
#endif
}

static void BindUClassLookup()
{
	// Register a type finder into the type system that
	// can look up an ObjectProperty's inner angelscript type.
	FAngelscriptType::RegisterTypeFinder([](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UObjectProperty* ObjectProperty = Cast<UObjectProperty>(Property);
		if (ObjectProperty == nullptr)
			return false;

		Usage.Type = FAngelscriptType::GetByClass(ObjectProperty->PropertyClass);
		return true;
	});

	// Register a type that handles script object types generically
	auto ScriptObjectType = MakeShared<FUObjectType>(nullptr, TEXT("UObject"));
	FAngelscriptType::SetScriptObject(ScriptObjectType);
}

static void BindTypeCasting(FAngelscriptBinds& Binds, const FString& TypeName)
{
	// This is a little bit weird:
	//  Classes implement an opImplCast to their own type, which then
	//  gets copied into subclasses automatically to allow up-casting
	FString Decl = FString::Printf(
		TEXT("%s opImplCast() const"),
		*TypeName
	);
	Binds.Method(Decl, [](UObject* Object) -> UObject*
	{
		return Object;
	});

	SCRIPT_TRIVIAL_NATIVE_UOBJECT_CAST(Binds, TypeName, true);
}

static void BindStaticClass(FAngelscriptBinds& Binds, const FString& TypeName, UClass* Class)
{
	// Bind the StaticClass() function.
	{
		FAngelscriptBinds::FNamespace ns(TypeName);
		FAngelscriptBinds::BindGlobalFunction("UClass StaticClass()", []()
		{
			return FAngelscriptManager::GetCurrentFunctionUserData<UClass>();
		}, Class);
	}
}

// From Bind_BlueprintEvent.cpp
extern void BindBlueprintEvent(TSharedRef<FAngelscriptType> InType, UFunction* Function, FAngelscriptMethodBind& DBMethod);

// From Bind_BlueprintCallable.cpp
extern void BindBlueprintCallable(TSharedRef<FAngelscriptType> InType, UFunction* Function, FAngelscriptMethodBind& DBMethod);

#if AS_USE_BIND_DB
FAngelscriptBinds::FBind Bind_BlueprintType_Declarations(FAngelscriptBinds::EOrder::Early, []
{
	for (auto& DBBind : FAngelscriptBindDatabase::Get().Classes)
	{
		UClass* Class = FindObject<UClass>(nullptr, *DBBind.UnrealPath);
		if (Class == nullptr)
			continue;

		DBBind.ResolvedClass = Class;
		BindUClass(Class, DBBind.TypeName);
	}

	BindUClassLookup();
});

FAngelscriptBinds::FBind Bind_Defaults((int32)FAngelscriptBinds::EOrder::Late + 100, []
{
	FAngelscriptScopeTimer Timer(TEXT("blueprinttype bindings"));
	auto* ScriptEngine = FAngelscriptManager::Get().Engine;

	for (auto& DBBind : FAngelscriptBindDatabase::Get().Classes)
	{
		UClass* Class = DBBind.ResolvedClass;
		if (Class == nullptr)
			continue;

		auto ClassType = FAngelscriptType::GetByClass(Class);
		auto* SuperClass = Class->GetSuperClass();

		for (auto& DBFunc : DBBind.Methods)
		{
			UFunction* Function = Class->FindFunctionByName(*DBFunc.UnrealPath);
			if (Function == nullptr)
				return;

			if (Function->HasAnyFunctionFlags(FUNC_BlueprintEvent | FUNC_NetFuncFlags))
				BindBlueprintEvent(ClassType.ToSharedRef(), Function, DBFunc);
#if WITH_ANGELSCRIPT_HAZE
			else if (Function->HasAnyFunctionFlags(FUNC_NetFunction))
				BindBlueprintEvent(ClassType.ToSharedRef(), Function, DBFunc);
#endif
			else
				BindBlueprintCallable(ClassType.ToSharedRef(), Function, DBFunc);
		}
	}

	for (auto& DBBind : FAngelscriptBindDatabase::Get().Classes)
	{
		UClass* Class = DBBind.ResolvedClass;
		if (Class == nullptr)
			continue;
	
		FAngelscriptBinds Binds = FAngelscriptBinds::ExistingClass(DBBind.TypeName);
		auto* ScriptType = Binds.GetTypeInfo();

		// Inherit properties an functions from the parent class
		if (Class->GetSuperClass() != nullptr)
		{
			auto InheritType = FAngelscriptType::GetByClass(Class->GetSuperClass());
			auto* InheritScriptType = ScriptEngine->GetTypeInfoByName(TCHAR_TO_ANSI(*InheritType->GetAngelscriptTypeName()));

			if (InheritScriptType != nullptr)
			{
				ScriptType->CopySystemType(InheritScriptType);
			}
		}

		BindTypeCasting(Binds, DBBind.TypeName);

		// Bind Properties from database
		for (auto& DBProp : DBBind.Properties)
		{
			UProperty* Property = Class->FindPropertyByName(*DBProp.UnrealPath);
			if (Property == nullptr)
				continue;

			if (DBProp.bGeneratedSetter || DBProp.bGeneratedGetter)
			{
				const FString& PropertyName = DBProp.GeneratedName;
				const FString& PropertyType = DBProp.Declaration;

				if (DBProp.bGeneratedGetter)
				{
					FString Decl = FString::Printf(TEXT("%s Get%s() const"), *PropertyType, *PropertyName);

					if (DBProp.bGeneratedHandle)
					{
						Binds.Method(Decl, [](UObject* Object) -> void*
						{
							auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
							return *(void**)Prop->ContainerPtrToValuePtr<void>(Object);
						}, (void*)Property);
					}
					else
					{
						Binds.Method(Decl, [](UObject* Object) -> void*
						{
							auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
							return Prop->ContainerPtrToValuePtr<void>(Object);
						}, (void*)Property);
					}
				}

				if (DBProp.bGeneratedSetter)
				{
					FString Decl = FString::Printf(TEXT("void Set%s(%s Value) const"), *PropertyName, *PropertyType);

					if (DBProp.bGeneratedHandle)
					{
						Binds.Method(Decl, [](UObject* Object, void* NewValue)
						{
							auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
							Prop->CopySingleValue(Prop->ContainerPtrToValuePtr<void>(Object), &NewValue);
						}, (void*)Property);
					}
					else
					{
						Binds.Method(Decl, [](UObject* Object, void* NewValue)
						{
							auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
							Prop->CopySingleValue(Prop->ContainerPtrToValuePtr<void>(Object), NewValue);
						}, (void*)Property);
					}
				}
			}
			else if (DBProp.Declaration.Len() != 0)
			{
				Binds.Property(DBProp.Declaration, Property->GetOffset_ForUFunction());
			}
			else
			{
				FAngelscriptTypeUsage Usage = FAngelscriptTypeUsage::FromProperty(Property);
				if (!Usage.IsValid())
					continue;

				FAngelscriptType::FBindParams Params;
				Params.BindClass = &Binds;
				Params.NameOverride = DBProp.UnrealPath;
				Params.bCanRead = DBProp.bCanRead;
				Params.bCanWrite = DBProp.bCanWrite;
				Usage.Type->BindProperty(Usage, Params, Property);
			}
		}

		BindStaticClass(Binds, DBBind.TypeName, Class);
	}
});

#elif !AS_USE_BIND_DB

/**
 * Binds declarations of all BlueprintType UObjects at the earliest possible
 * moment in bind order.
 */

#if WITH_EDITOR
bool IsEditorOnlyClass(UClass* Class)
{
	static TMap<UClass*, bool> CachedEditorClasses;
	bool* CachedValue = CachedEditorClasses.Find(Class);
	if (CachedValue != nullptr)
		return *CachedValue;

	bool bIsEditor = false;

	// See if we can find the module that this class is in
	FString ClassHeaderPath;
	if (FSourceCodeNavigation::FindClassHeaderPath(Class, ClassHeaderPath))
	{
		if (ClassHeaderPath.Contains(TEXT("/Source/Editor/")) || ClassHeaderPath.Contains(TEXT("\\Source\\Editor\\")))
			bIsEditor = true;
	}

	if (!bIsEditor && Class->GetSuperClass() != nullptr)
		bIsEditor = IsEditorOnlyClass(Class->GetSuperClass());

	CachedEditorClasses.Add(Class, bIsEditor);
	return bIsEditor;
}
#endif

bool ShouldBindEngineType(UClass* Class)
{
	if (Class == nullptr)
		return false;

	// UObject always gets bound
	if (Class == UObject::StaticClass())
		return true;

	// Only bind native classes
	if (!Class->HasAnyClassFlags(CLASS_Native))
		return false;

#if WITH_EDITOR
	// Don't bind classes in editor modules in simulate-cooked mode
	if (FAngelscriptManager::bSimulateCooked)
	{
		if (IsEditorOnlyClass(Class))
			return false;
	}
#endif

	// Ignore runtime generated types (impossible?)
	if (Class->bIsScriptClass)
		return false;

	// BlueprintType always gets bound
	if (Class->HasMetaData(NAME_NotInAngelscript))
		return false;
	if (Class->GetBoolMetaData(NAME_BlueprintType))
		return true;
	if (Class->HasMetaData(NAME_NotBlueprintType))
		return false;

	// If the class has any BlueprintCallable functions, also bind it
	UClass* CheckClass = Class;
	bool bHasBlueprintCallable = false;
	while (CheckClass != nullptr && !bHasBlueprintCallable)
	{
		auto& FuncMap = CheckClass->GetFunctionMap();
		for (auto& Elem : FuncMap)
		{
			if (Elem.Value->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintEvent))
			{
				bHasBlueprintCallable = true;
				break;
			}
		}
		CheckClass = CheckClass->GetSuperClass();
	}

	if (bHasBlueprintCallable)
		return true;

	return false;
}

FAngelscriptBinds::FBind Bind_BlueprintType_Declarations(FAngelscriptBinds::EOrder::Early, []
{
	// Bind any clasess that are BlueprintType
	for (UClass* Class : TObjectRange<UClass>())
	{
		if (!ShouldBindEngineType(Class))
			continue;

		// Bind into angelscript engine
		FString ClassName = FAngelscriptType::GetBoundClassName(Class);
		BindUClass(Class, ClassName);
	}

	BindUClassLookup();
});

/**
 * Binds everything that was declared as a blueprint accessible UPROPERTY()
 */
static const FName NAME_Property_ScriptName("ScriptName");
void BindProperties(FAngelscriptBinds Binds, TSharedRef<FAngelscriptType> Type, TArray<FAngelscriptPropertyBind>& DBProperties)
{
	UClass* Class = Type->GetClass(FAngelscriptTypeUsage::DefaultUsage);

	for (TFieldIterator<UProperty> It(Class); It; ++It)
	{
		UProperty* Property = *It;

		// Parent properties will be inherited, not bound
		if (Property->GetOuter() != Class)
			continue;

		// Don't bind editor-only stuff in simulate cooked mode
		if (FAngelscriptManager::bSimulateCooked && Property->HasAnyPropertyFlags(CPF_EditorOnly))
			continue;

		FAngelscriptType::FBindParams Params = GetPropertyBindParams(Property);
		Params.BindClass = &Binds;

		if(!Params.bCanRead && !Params.bCanWrite)
			continue;

		// Bind using angelscript type system otherwise
		FAngelscriptTypeUsage Usage = FAngelscriptTypeUsage::FromProperty(Property);
		if (!Usage.IsValid())
			continue;

		// Don't bind properties that have a Get or Set accessor bound already
		FString PropertyName = Property->GetName();

#if WITH_EDITOR
		const FString& ScriptName = Property->GetMetaData(NAME_Property_ScriptName);
		if (ScriptName.Len() != 0)
			PropertyName = ScriptName;

		const FString& Tooltip = Property->GetMetaData(NAME_Func_Tooltip);
		if (Tooltip.Len() != 0)
			FAngelscriptDocs::AddUnrealDocumentationForProperty(Binds.GetTypeInfo()->GetTypeId(), Property->GetOffset_ForUFunction(), Tooltip);
#endif

		FString PropertyType = Usage.GetAngelscriptDeclaration();

		bool bHasGetter = Binds.HasGetter(PropertyName);
		bool bHasSetter = Binds.HasSetter(PropertyName);

		if (Usage.Type->BindProperty(Usage, Params, Property))
		{
			// Need to replicate the BindProperty in the database
			FAngelscriptPropertyBind DBProp;
			DBProp.UnrealPath = Property->GetName();
			DBProp.bCanWrite = Params.bCanWrite;
			DBProp.bCanRead = Params.bCanRead;

			if (!Property->HasAnyPropertyFlags(CPF_EditorOnly))
				DBProperties.Add(DBProp);
			continue;
		}

		if (!Params.bCanWrite && !Usage.bIsHandle)
			Usage.bIsConst = true;

		FAngelscriptPropertyBind DBProp;
		DBProp.UnrealPath = Property->GetName();

		if (bHasSetter || bHasGetter)
		{
			DBProp.bGeneratedGetter = !bHasGetter && Params.bCanRead;
			DBProp.bGeneratedSetter = !bHasSetter && Params.bCanWrite;

			FString AccessorType;
			if (DBProp.bGeneratedGetter || DBProp.bGeneratedSetter)
			{
				AccessorType = PropertyType;
				if (!Usage.bIsHandle)
					AccessorType = FString::Printf(TEXT("const %s&"), *AccessorType);
				DBProp.bGeneratedHandle = Usage.bIsHandle;
			}

			// Bind a generated getter if the property should be readable but
			// we only have a setter declared.
			if (DBProp.bGeneratedGetter)
			{
				FString Decl = FString::Printf(TEXT("%s Get%s() const"), *AccessorType, *PropertyName);

				if (DBProp.bGeneratedHandle)
				{
					Binds.Method(Decl, [](UObject* Object) -> void*
					{
						auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
						return *(void**)Prop->ContainerPtrToValuePtr<void>(Object);
					}, (void*)Property);
				}
				else
				{
					Binds.Method(Decl, [](UObject* Object) -> void*
					{
						auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
						return Prop->ContainerPtrToValuePtr<void>(Object);
					}, (void*)Property);
				}
			}

			// Bind a generated setter if the property should be writable
			// but we only have a getter declared.
			if (DBProp.bGeneratedSetter)
			{
				FString Decl = FString::Printf(TEXT("void Set%s(%s Value) const"), *PropertyName, *AccessorType);
				if (DBProp.bGeneratedHandle)
				{
					Binds.Method(Decl, [](UObject* Object, void* NewValue)
					{
						auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
						Prop->CopySingleValue(Prop->ContainerPtrToValuePtr<void>(Object), &NewValue);
					}, (void*)Property);
				}
				else
				{
					Binds.Method(Decl, [](UObject* Object, void* NewValue)
					{
						auto* Prop = FAngelscriptManager::GetCurrentFunctionUserData<UProperty>();
						Prop->CopySingleValue(Prop->ContainerPtrToValuePtr<void>(Object), NewValue);
					}, (void*)Property);
				}
			}

			if (DBProp.bGeneratedGetter || DBProp.bGeneratedSetter)
			{
				DBProp.Declaration = AccessorType;
				DBProp.GeneratedName = PropertyName;
				DBProperties.Add(DBProp);
			}
		}
		else
		{
			FString Declaration = FString::Printf(TEXT("%s %s"), *PropertyType, *PropertyName);
			Binds.Property(Declaration, Property->GetOffset_ForUFunction());

			// Simple declarations can be stored in the database by declaration
			DBProp.Declaration = Declaration;

			if (!Property->HasAnyPropertyFlags(CPF_EditorOnly))
				DBProperties.Add(DBProp);
		}
	}
}

FAngelscriptBinds::FBind Bind_Defaults((int32)FAngelscriptBinds::EOrder::Late+100, []
{
	FAngelscriptScopeTimer Timer(TEXT("blueprinttype bindings"));
	auto* ScriptEngine = FAngelscriptManager::Get().Engine;

	struct FBindOrder
	{
		UClass* Class = nullptr;
		TSharedPtr<FAngelscriptType> Type;
		asITypeInfo* ScriptType = nullptr;
		TSharedPtr<FAngelscriptType> InheritType;
		asITypeInfo* InheritScriptType = nullptr;
		FAngelscriptClassBind DBBind;
	};

	TArray<FBindOrder> ClassesToBind;
	TSet<UClass*> VisitedClasses;

	struct FClassVisiter
	{
		static void Visit(asIScriptEngine* ScriptEngine, UClass* Class, TArray<FBindOrder>& ClassesToBind, TSet<UClass*>& VisitedClasses)
		{
			bool bAlreadyVisited = false;
			VisitedClasses.Add(Class, &bAlreadyVisited);

			if (bAlreadyVisited)
				return;

			FBindOrder BindOrder;
			BindOrder.Class = Class;
			BindOrder.Type = FAngelscriptType::GetByClass(Class);
			if (!BindOrder.Type.IsValid())
				return;

			BindOrder.ScriptType = ScriptEngine->GetTypeInfoByName(TCHAR_TO_ANSI(*BindOrder.Type->GetAngelscriptTypeName()));

			if (auto* SuperClass = Class->GetSuperClass())
			{
				Visit(ScriptEngine, Class->GetSuperClass(), ClassesToBind, VisitedClasses);

				BindOrder.InheritType = FAngelscriptType::GetByClass(Class->GetSuperClass());
				if (BindOrder.InheritType.IsValid())
					BindOrder.InheritScriptType = ScriptEngine->GetTypeInfoByName(TCHAR_TO_ANSI(*BindOrder.InheritType->GetAngelscriptTypeName()));
			}

			ClassesToBind.Add(BindOrder);
		};
	};

	for (UClass* Class : TObjectRange<UClass>())
		FClassVisiter::Visit(ScriptEngine, Class, ClassesToBind, VisitedClasses);

	for (auto& BindOrder : ClassesToBind)
	{
		auto ClassType = BindOrder.Type;
		auto* SuperClass = BindOrder.Class->GetSuperClass();

		// Bind blueprint accessible functions
		for (auto& Elem : BindOrder.Class->GetFunctionMap())
		{
			UFunction* Function = Elem.Value;

			// Don't bind inherited functions, we already bound these
			// as virtual methods in the superclass.
			if (Function->GetSuperFunction() != nullptr)
				continue;
			if (SuperClass != nullptr && SuperClass->FindFunctionByName(Function->GetFName()) != nullptr)
				continue;

			FAngelscriptMethodBind DBMethod;

			if (Function->HasAnyFunctionFlags(FUNC_BlueprintEvent | FUNC_NetFuncFlags))
				BindBlueprintEvent(ClassType.ToSharedRef(), Function, DBMethod);
#if WITH_ANGELSCRIPT_HAZE
			else if (Function->HasAnyFunctionFlags(FUNC_NetFunction))
				BindBlueprintEvent(ClassType.ToSharedRef(), Function, DBMethod);
#endif
			else if (Function->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintPure))
				BindBlueprintCallable(ClassType.ToSharedRef(), Function, DBMethod);
			else if (Function->HasMetaData(NAME_ScriptCallable))
				BindBlueprintCallable(ClassType.ToSharedRef(), Function, DBMethod);

			if (DBMethod.UnrealPath.Len() != 0 && !Function->HasAnyFunctionFlags(FUNC_EditorOnly))
				BindOrder.DBBind.Methods.Add(DBMethod);
		}
	}

	for (auto& BindOrder : ClassesToBind)
	{
		auto ClassType = BindOrder.Type;
		auto* SuperClass = BindOrder.Class->GetSuperClass();

		FString TypeName = BindOrder.Type->GetAngelscriptTypeName();
		FAngelscriptBinds Binds = FAngelscriptBinds::ExistingClass(TypeName);

		if (BindOrder.InheritScriptType != nullptr)
		{
			// Inherit everything from superclass
			BindOrder.ScriptType->CopySystemType(BindOrder.InheritScriptType);
		}

		BindTypeCasting(Binds, TypeName);

		// Bind UObject properties
		BindProperties(Binds, ClassType.ToSharedRef(), BindOrder.DBBind.Properties);

		BindStaticClass(Binds, TypeName, BindOrder.Class);

		BindOrder.DBBind.TypeName = TypeName;
		BindOrder.DBBind.UnrealPath = BindOrder.Class->GetPathName();
		FAngelscriptBindDatabase::Get().Classes.Add(BindOrder.DBBind);
	}
});

#endif // AS_USE_BIND_DB

/*
 * Bind TSubclassOf<> template
 */
FAngelscriptBinds::FBind Bind_TSubclassOf_Declaration((int32)FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bTemplate = true;
	Flags.TemplateType = "<T>";

	auto TSubclassOf_ = FAngelscriptBinds::ValueClass<UClass*>("TSubclassOf<class T>", Flags);
	TSubclassOf_.Constructor("void f(int&in Type)", [](UClass** Ptr, asITypeInfo* TemplateType)
	{
		*Ptr = nullptr;
	});

	TSubclassOf_.Constructor("void f(int&in Type, const TSubclassOf<T>& Other)", [](UClass** Ptr, asITypeInfo* TemplateType, UClass** Other)
	{
		*Ptr = *Other;
	});

	TSubclassOf_.Destructor("void f()", [](UClass** Ptr)
	{
	});

	TSubclassOf_.Method("TSubclassOf<T> opAssign(const TSubclassOf<T>& Other)", [](UClass** Ptr, UClass** Other)
	{
		*Ptr = *Other;
	});
});

struct FSubclassOfType : FUObjectType
{
	FSubclassOfType()
	{
		Class = UClass::StaticClass();
		ClassName = TEXT("TSubclassOf");
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Usage.SubTypes.Num() == 0)
			return false;

		if (!Usage.SubTypes[0].IsValid())
			return false;

		// At analyze-time we don't have an actual UClass yet for script classes, so assume it will be created in time
		if (Usage.SubTypes[0].Type->IsObjectPointer() && Usage.SubTypes[0].Type.Get() != this && Usage.SubTypes[0].ScriptClass != nullptr)
			return true;

		UClass* SubClass = Usage.SubTypes[0].GetClass();
		if (SubClass == nullptr)
			return false;

		return true;
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		if (Usage.SubTypes.Num() == 0)
			return nullptr;

		UClass* SubClass = Usage.SubTypes[0].GetClass();
		check(SubClass);

		auto* Property = NewObject<UClassProperty>(Params.Outer, Params.PropertyName, RF_Public);
		Property->PropertyClass = UClass::StaticClass();
		Property->SetMetaClass(SubClass);

		return Property;
	}

	virtual UClass* GetClass(const FAngelscriptTypeUsage& Usage) const override
	{
		return nullptr;
	}

	bool DescribesCompleteType(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() >= 1;
	}
};

FAngelscriptBinds::FBind Bind_TSubclassOf((int32)FAngelscriptBinds::EOrder::Late, []
{
	auto TSubclassOf_ = FAngelscriptBinds::ExistingClass("TSubclassOf<T>");
	TSubclassOf_.Constructor("void f(int&in Type, UClass Class)", [](UClass** Ptr, asITypeInfo* TemplateType, UClass* InClass)
	{
		if (InClass == nullptr)
		{
			*Ptr = nullptr;
			return;
		}

		auto* SubType = TemplateType->GetSubType(0);
		if (SubType->GetFlags() & asOBJ_VALUE)
		{
			*Ptr = nullptr;
			return;
		}

		UClass* TemplateClass = (UClass*)SubType->GetUserData();
		if (InClass->IsChildOf(TemplateClass))
		{
			*Ptr = InClass;
		}
		else
		{
			FAngelscriptManager::Throw("Class set to TSubclassOf<> was not a child of templated class.");
			*Ptr = nullptr;
		}
	});

	TSubclassOf_.Method("UClass opImplConv() const", [](UClass** Ptr)
	{
		return *Ptr;
	});

	auto SetTSubclassOf = [](UClass** Ptr, UClass* InClass)
	{
		if (InClass == nullptr)
		{
			*Ptr = nullptr;
			return;
		}

		asITypeInfo* TemplateType = FAngelscriptManager::GetCurrentFunctionObjectType();
		auto* SubType = TemplateType->GetSubType(0);

		if (SubType->GetFlags() & asOBJ_VALUE)
		{
			*Ptr = nullptr;
			return;
		}


		UClass* TemplateClass = (UClass*)SubType->GetUserData();
		if (InClass->IsChildOf(TemplateClass))
		{
			*Ptr = InClass;
		}
		else
		{
			FAngelscriptManager::Throw("Class set to TSubclassOf<> was not a child of templated class.");
			*Ptr = nullptr;
		}
	};

	TSubclassOf_.Method("void Set(UClass Class) const", SetTSubclassOf);
	TSubclassOf_.Method("void opAssign(UClass Class) const", SetTSubclassOf);

	TSubclassOf_.Method("UClass Get() const", [](UClass** Ptr)
	{
		return *Ptr;
	});

	TSubclassOf_.Method("bool IsValid() const", [](UClass** Ptr)
	{
		return *Ptr != nullptr;
	});

	FAngelscriptType::Register(MakeShared<FSubclassOfType>());
});

FAngelscriptBinds::FBind Bind_UClass((int32)FAngelscriptBinds::EOrder::Late, []
{
	auto UClass_ = FAngelscriptBinds::ExistingClass("UClass");
	UClass_.Method("bool IsChildOf(UClass OtherClass)", [](UClass* Class, UClass* CheckClass)
	{
		if (CheckClass == nullptr)
		{
			FAngelscriptManager::Throw("Null class specified to IsChildOf.");
			return false;
		}
		return Class->IsChildOf(CheckClass);
	});
});