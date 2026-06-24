#include "ClassGenerator/ASClass.h"

#include "AngelscriptManager.h"

#include "UObject/Package.h"
#include "UObject/ScriptMacros.h"
#include "UObject/UObjectThreadContext.h"

#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"

#include "StartAngelscriptHeaders.h"
#include "as_config.h"
#include "as_scriptengine.h"
#include "as_scriptobject.h"
#include "EndAngelscriptHeaders.h"

UObject* UASClass::OverrideConstructingObject = nullptr;

UASClass::UASClass(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

static FORCEINLINE_DEBUGGABLE void AngelscriptCall(UFunction* Function, UObject* Object, FFrame& Stack, RESULT_DECL)
{
	auto* ASFunction = CastChecked<UASFunction>(Function);

	uint8* ArgStack = (uint8*)FMemory_Alloca(ASFunction->ArgStackSize + 16);
	ArgStack = Align(ArgStack, 16);

	FAngelscriptContext Context(nullptr);
	Context->Prepare(ASFunction->ScriptFunction);

	const bool bInGameThread = IsInGameThread();
	bool bChangedWorldContext = false;
	UObject* PrevWorldContext = nullptr;

	for(int32 i = 0, Num = ASFunction->Arguments.Num(); i < Num; ++i)
	{
		auto& Arg = ASFunction->Arguments[i];

		FAngelscriptType::FArgData Data;
		Data.StackPtr = ArgStack + Arg.StackOffset;

		Arg.Type.SetArgument(i, Context, Stack, Data);
	}

	if (!Function->HasAnyFunctionFlags(FUNC_Static))
	{
		if (bInGameThread)
		{
			PrevWorldContext = (UObject*)FAngelscriptManager::CurrentWorldContext;
			FAngelscriptManager::CurrentWorldContext = Object;
			bChangedWorldContext = true;
			check(IsInGameThread());
		}
		Context->SetObject(Object);
	}
	else if(ASFunction->bIsWorldContextGenerated)
	{
		check(ASFunction->WorldContextIndex == ASFunction->Arguments.Num());

		P_GET_OBJECT(UObject, WorldContext);

		if (bInGameThread)
		{
			PrevWorldContext = (UObject*)FAngelscriptManager::CurrentWorldContext;
			FAngelscriptManager::CurrentWorldContext = WorldContext;
			bChangedWorldContext = true;
			check(IsInGameThread());
		}
	}
	else if (ASFunction->WorldContextIndex >= 0)
	{
		UObject* WorldContext = *(UObject**)Context->GetAddressOfArg(ASFunction->WorldContextIndex);

		if (bInGameThread)
		{
			PrevWorldContext = (UObject*)FAngelscriptManager::CurrentWorldContext;
			FAngelscriptManager::CurrentWorldContext = WorldContext;
			bChangedWorldContext = true;
			check(IsInGameThread());
		}
	}
	else
	{
		// All static functions need a world context pin right now
		check(false);
	}

	P_FINISH;

	Context->Execute();

	if (ASFunction->ReturnArgument.Property != nullptr)
	{
		ASFunction->ReturnArgument.Type.GetReturnValue(Context, RESULT_PARAM);
	}

	for (int32 i = 0, Num = ASFunction->DestroyArguments.Num(); i < Num; ++i)
	{
		auto& Arg = ASFunction->Arguments[i];
		Arg.Type.DestructValue(ArgStack + Arg.StackOffset);
	}

	if (bChangedWorldContext)
	{
		*(volatile UObject**)&FAngelscriptManager::CurrentWorldContext = PrevWorldContext;
		check(IsInGameThread());
	}
}

void UASClass::RuntimeCallFunction(UFunction* Function, UObject* Object, FFrame& Stack, RESULT_DECL)
{
	AngelscriptCall(Function, Object, Stack, RESULT_PARAM);
}

void UASClass::RuntimeCallEvent(UFunction* Function, UObject* Object, FFrame& Stack, RESULT_DECL)
{
	AngelscriptCall(Function, Object, Stack, RESULT_PARAM);
}

void UASFunction::FinalizeArguments()
{
	ArgStackSize = 0;
	for (int32 i = 0, Num = Arguments.Num(); i < Num; ++i)
	{
		auto& Arg = Arguments[i];

		int32 ArgSize = Arg.Type.GetValueSize();
		int32 ArgAlign = Arg.Type.GetValueAlignment();

		int32 AlignOffset = (Align(ArgStackSize, ArgAlign) - ArgStackSize);
		ArgStackSize += AlignOffset;

		Arg.StackOffset = ArgStackSize;

		if (Arg.Type.CanDestruct() && Arg.Type.NeedDestruct())
			DestroyArguments.Add(Arg);

		ArgStackSize += ArgSize;
	}
}

void UASClass::GetLifetimeScriptReplicationList(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	for (TFieldIterator<UProperty> It(this, EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		UProperty * Prop = *It;
		if (Prop != NULL && Prop->GetPropertyFlags() & CPF_Net)
		{
			OutLifetimeProps.AddUnique(FLifetimeProperty(Prop->RepIndex, Prop->GetBlueprintReplicationCondition()));
		}
	}

	UASClass* SuperScriptClass = Cast<UASClass>(GetSuperStruct());
	if (SuperScriptClass != NULL)
	{
		SuperScriptClass->GetLifetimeScriptReplicationList(OutLifetimeProps);
	}
}

UClass* UASClass::GetMostUpToDateClass()
{
	if (NewerVersion == nullptr)
		return this;
	else
		return NewerVersion;
}

UASClass* UASClass::GetFirstASClass(UClass* Class)
{
	UClass* Parent = Class;
	while (Parent != nullptr)
	{
		if (Cast<UASClass>(Parent) != nullptr)
			return (UASClass*)Parent;
		Parent = Parent->GetSuperClass();
	}
	return nullptr;
}

UASClass* UASClass::GetFirstASClass(UObject* Object)
{
	UClass* Parent = Object->GetClass();
	while (Parent != nullptr)
	{
		if (Cast<UASClass>(Parent) != nullptr)
			return (UASClass*)Parent;
		Parent = Parent->GetSuperClass();
	}
	return nullptr;
}

void UASClass::RuntimeDestroyObject(UObject* Object)
{
#if WITH_AS_DEBUGVALUES
	if (Object->Debug != nullptr)
		DebugValues.Free(Object->Debug);
#endif

	check(!HasAnyFlags(RF_CreateNoDefaults) || !HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject));

	if (ScriptTypePtr == nullptr)
		return;

	auto* ScriptObject = (asCScriptObject*)(Object);
	ScriptObject->CallDestructor((asCObjectType*)ScriptTypePtr);
}

static TArray<FObjectInitializer> CurrentObjectInitializers;

UObject* UASClass::GetConstructingASObject()
{
	if (UASClass::OverrideConstructingObject != nullptr)
		return UASClass::OverrideConstructingObject;

	FUObjectThreadContext& ThreadContext = FUObjectThreadContext::Get();
	auto* Initializer = ThreadContext.TopInitializer();
	if (Initializer == nullptr)
		return nullptr;
	UObject* Object = Initializer->GetObj();
	if (Object == nullptr)
		return nullptr;
	if (Object->GetClass()->ScriptTypePtr == nullptr)
		return nullptr;
	return Object;
}

void* UASClass::AllocScriptObject(class asITypeInfo* ScriptType, size_t Size)
{
	if (ScriptType->GetFlags() & asOBJ_VALUE)
	{
		void* Mem = FMemory::Malloc(Size, ScriptType->alignment);
		FMemory::Memzero(Mem, Size);
		return Mem;
	}

	UASClass* Class = (UASClass*)ScriptType->GetUserData();
	/*
	
		This code comes from StaticConstructObject_Internal.

		In order to split it into an allocate and a native construct part
		it has been copied and split into AllocScriptObject and FinishConstructObject.

	*/

	auto* InClass = Class;
	auto* InOuter = GetTransientPackage();
	auto InName = NAME_None;
	auto InFlags = RF_SkipRuntimeConstruct;
	auto InternalSetFlags = EInternalObjectFlags::None;
	UObject* InTemplate = nullptr;
	bool bCopyTransientsFromClassDefaults = false;
	FObjectInstancingGraph* InInstanceGraph = nullptr;
	bool bAssumeTemplateIsArchetype = false;

	UObject* Result = NULL;

	// Subobjects are always created in the constructor, no need to re-create them unless their archetype != CDO or they're blueprint generated.
	// If the existing subobject is to be re-used it can't have BeginDestroy called on it so we need to pass this information to StaticAllocateObject.	
	const bool bIsNativeClass = InClass->HasAnyClassFlags(CLASS_Native | CLASS_Intrinsic);
	const bool bIsNativeFromCDO = bIsNativeClass &&
		(
			!InTemplate || 
			(InName != NAME_None && (bAssumeTemplateIsArchetype || InTemplate == UObject::GetArchetypeFromRequiredInfo(InClass, InOuter, InName, InFlags)))
		);
	const bool bCanRecycleSubObjects = false; // No recycling, we won't know we've done it in FinishConstructObject
	bool bRecycledSubobject = false;	
	Result = StaticAllocateObject(InClass, InOuter, InName, InFlags, InternalSetFlags, bCanRecycleSubObjects, &bRecycledSubobject);
	check(Result != NULL);

	// We delay destroying the initializer until we know our constructor has been called,
	// since it's script calling the constructor instead of our ClassConstructor static function.
	FObjectInitializer& Initializer = CurrentObjectInitializers.Emplace_GetRef(
		Result, nullptr, false, true, nullptr
	);

	(*Class->ClassConstructor)( Initializer );

	return Result;
}

void UASClass::FinishConstructObject(class asIScriptObject* ScriptObject, class asITypeInfo* ScriptType)
{
	UObject* Object = FAngelscriptManager::AngelscriptToUObject(ScriptObject);

	if (Object->HasAnyFlags(RF_SkipRuntimeConstruct))
	{
		UASClass* TopClass = UASClass::GetFirstASClass(Object);

#if AS_CAN_HOTRELOAD
		bool bIsInTree = false;
		UASClass* CheckClass = TopClass;
		while (CheckClass != nullptr)
		{
			if (CheckClass->ScriptTypePtr == ScriptType)
			{
				bIsInTree = true;
				break;
			}
			CheckClass = Cast<UASClass>(CheckClass->GetSuperClass());
		}

		if (!bIsInTree)
		{
			Object->ClearFlags(RF_SkipRuntimeConstruct);
			CurrentObjectInitializers.RemoveAt(CurrentObjectInitializers.Num() - 1, 1, false);
			return;
		}
#endif

		if (TopClass->ScriptTypePtr == ScriptType)
		{
			CurrentObjectInitializers.RemoveAt(CurrentObjectInitializers.Num() - 1, 1, false);
		}
	}
}

static FORCEINLINE_DEBUGGABLE void ExecuteDefaultsFunctions(UObject* Object, UASClass* Class)
{
	UASClass* DefaultsClass = Class;
	UASClass* ParentDefaults = Cast<UASClass>(Class->GetSuperClass());

	if (ParentDefaults == nullptr)
	{
		if (Class->DefaultsFunction != nullptr)
		{
			FAngelscriptContext Context(Object);
			Context->Prepare(Class->DefaultsFunction);
			Context->SetObject(Object);
			Context->Execute();
		}
	}
	else
	{
		TArray<asIScriptFunction*, TFixedAllocator<32>> DefaultsFunctions;
		while (DefaultsClass != nullptr)
		{
			if (DefaultsClass->DefaultsFunction != nullptr)
				DefaultsFunctions.Add(DefaultsClass->DefaultsFunction);
			DefaultsClass = Cast<UASClass>(DefaultsClass->GetSuperClass());
		}

		for (int32 i = DefaultsFunctions.Num() - 1; i >= 0; --i)
		{
			FAngelscriptContext Context(Object);
			Context->Prepare(DefaultsFunctions[i]);
			Context->SetObject(Object);
			Context->Execute();
		}
	}
}

static FORCEINLINE_DEBUGGABLE void ExecuteConstructFunction(UObject* Object, UASClass* Class)
{
	if (Class->ConstructFunction != nullptr)
	{
		FAngelscriptContext Context(Object);
		Context->Prepare(Class->ConstructFunction);
		Context->SetObject(Object);
		Context->Execute();
	}
}

void UASClass::EnsureObjectFullyConstructed(UObject* Object)
{
#if WITH_EDITOR
	if (!Object->HasAnyFlags(RF_CreateNoDefaults))
		return;

	if (auto* SuperClass = Object->GetClass()->GetSuperClass())
		UASClass::EnsureObjectFullyConstructed(SuperClass->GetDefaultObject());

	if (auto* ScriptClass = Cast<UASClass>(Object->GetClass()))
	{
		// Make sure all the default subobjects we create in script are also initialized
		ForEachObjectWithOuter(Object, [](UObject* SubObject)
		{
			UASClass::EnsureObjectFullyConstructed(SubObject);
		}, false);

		// Fully initialize this object
		TGuardValue<UObject*> ScopedConstructingObject(UASClass::OverrideConstructingObject, Object);
		ExecuteConstructFunction(Object, ScriptClass);
		ExecuteDefaultsFunctions(Object, ScriptClass);
	}
	else
		ensure(false);

	Object->ClearFlags(RF_CreateNoDefaults);
#endif
}

static FORCEINLINE_DEBUGGABLE void DefaultConstructFunction(UObject* Object, UASClass* Class, const FObjectInitializer& Initializer)
{
#if WITH_EDITOR
	{
		/* 
			The stuff below is a pretty weird hack for improving editor startup performance.

			Essentially, we're keeping CDOs for script types in an uninitialized state to prevent them
			from loading stuff until we create an instance that actually inherits from them.

			This is not a problem in cooked because CDOs are not allowed to load anything there,
			but in editor we need to load assets as they are used, so this will allow us to avoid
			loading a bunch of assets we won't necessarily need.
		*/

		bool bCreatingCDO = false;

		const bool bRequiresInit = Object->GetClass()->HasAnyClassFlags(CLASS_Config);

		const bool bIsCDO = Object->HasAnyFlags(RF_ClassDefaultObject);
		const bool bIsArchetype = Object->HasAnyFlags(RF_ArchetypeObject);
		const bool bIsASClass = Object->GetClass()->bIsScriptClass;
		if (bIsASClass && bIsCDO)
		{
			// CDOs for script classes
			bCreatingCDO = true;
		}
		else if (bIsASClass && bIsArchetype)
		{
			// Archetypes of components inside CDOs for script actor classes
			UObject* OuterObject = Object->GetOuter();
			if (OuterObject != nullptr && OuterObject->GetClass()->bIsScriptClass && OuterObject->HasAnyFlags(RF_ClassDefaultObject))
				bCreatingCDO = true;
		}

		if (bCreatingCDO && !bRequiresInit && !FAngelscriptManager::Get().bIsInitialCompileFinished && Class->bAllowIncompleteInstances)
		{
			// Don't execute the defaults function of CDOs or archetypes inside
			// script objects, we don't want to load the assets until we need them.
			Object->SetFlags(RF_CreateNoDefaults);
			return;
		}
		else
		{
			// We're creating something that may be using CDOs or archetypes
			// that do not have any defaults created, so make sure we initialize
			// their defaults right now before we apply our own.
			UASClass::EnsureObjectFullyConstructed(Class->GetDefaultObject());
			if(auto* Archetype = Initializer.GetArchetype())
				UASClass::EnsureObjectFullyConstructed(Archetype);
		}
	}
#endif

	if (!Object->HasAnyFlags(RF_SkipRuntimeConstruct))
		ExecuteConstructFunction(Object, Class);

	if (!Object->HasAnyFlags(RF_CreateNoDefaults))
		ExecuteDefaultsFunctions(Object, Class);
}

static FORCEINLINE_DEBUGGABLE void CreateDefaultComponents(const FObjectInitializer& Initializer, AActor* Actor, UASClass* ScriptClass)
{
	// Parent class should get a chance to create components first
	if (UASClass* ParentClass = Cast<UASClass>(ScriptClass->GetSuperClass()))
	{
		CreateDefaultComponents(Initializer, Actor, ParentClass);
	}

	TArray<TPair<USceneComponent*, int32>, TInlineAllocator<4>> DelayedComponentAttach;
	for(int32 i = 0, Count = ScriptClass->DefaultComponents.Num(); i < Count; ++i)
	{
		auto& DefaultComponent = ScriptClass->DefaultComponents[i];
		UActorComponent* Component = (UActorComponent*)Initializer.CreateDefaultSubobject(
			Actor,
			DefaultComponent.ComponentName,
			DefaultComponent.ComponentClass,
			DefaultComponent.ComponentClass,
			true,
			false,
			false
		);

		// Set the new component on the variable in the script class
		UActorComponent** VariablePtr = (UActorComponent**)((SIZE_T)Actor + DefaultComponent.VariableOffset);
		*VariablePtr = Component;

		// Handle attachments for scene components
		if (auto* SceneComponent = Cast<USceneComponent>(Component))
		{
			if (DefaultComponent.bIsRoot)
			{
				auto* PreviousRoot = Actor->GetRootComponent();

				// Component should become the root component
				SceneComponent->SetupAttachment(nullptr);
				Actor->SetRootComponent(SceneComponent);

				// Attach previous root component to this component
				if (PreviousRoot != nullptr)
					PreviousRoot->SetupAttachment(SceneComponent);
			}
			else if (DefaultComponent.Attach == NAME_None)
			{
				if (Actor->GetRootComponent() == nullptr)
				{
					// Component should become the root component, since we don't have any
					SceneComponent->SetupAttachment(nullptr);
					Actor->SetRootComponent(SceneComponent);
				}
				else
				{
					// Component should automatically be attached to the existing root component
					SceneComponent->SetupAttachment(Actor->GetRootComponent(), DefaultComponent.AttachSocket);
				}
			}
			else
			{
				// Attach the component later, when all components have been created
				DelayedComponentAttach.Add( TPair<USceneComponent*, int32>{ SceneComponent, i } );
			}
		}
	}

	for (auto& DelayedAttach : DelayedComponentAttach)
	{
		auto& DefaultComponent = ScriptClass->DefaultComponents[DelayedAttach.Value];

		// Find the component to attach to
		USceneComponent* AttachTo = nullptr;
		for (auto* CheckComponent : Actor->GetComponents())
		{
			if (CheckComponent->GetFName() == DefaultComponent.Attach)
			{
				if (auto* CheckSceneComponent = Cast<USceneComponent>(CheckComponent))
				{
					AttachTo = CheckSceneComponent;
					break;
				}
			}
		}

		// If we can't find the thing to attach to, attach to the root instead
		if (AttachTo == nullptr)
		{
			if (Actor->GetRootComponent() != nullptr)
			{
				DelayedAttach.Key->SetupAttachment(Actor->GetRootComponent(), DefaultComponent.AttachSocket);
			}
			else
			{
				DelayedAttach.Key->SetupAttachment(nullptr);
				Actor->SetRootComponent(DelayedAttach.Key);
			}
		}
		else
		{
			DelayedAttach.Key->SetupAttachment(AttachTo, DefaultComponent.AttachSocket);
		}
	}
}

void UASClass::StaticActorConstructor(const FObjectInitializer& Initializer)
{
	UObject* Object = Initializer.GetObj();
	UASClass* Class = GetFirstASClass(Object);
	asCObjectType* ScriptType = (asCObjectType*)Class->ScriptTypePtr;
	AActor* Actor = (AActor*)Object;

	// We need to run the C++ constructor first so everything is valid
	Class->CodeSuperClass->ClassConstructor(Initializer);
	Actor->PrimaryActorTick.bCanEverTick = Class->bCanEverTick;

	// Construct the C++ part of the angelscript scriptobject
	if (!Object->HasAnyFlags(RF_SkipRuntimeConstruct) && ScriptType != nullptr)
		new(Object) asCScriptObject(ScriptType);

#if WITH_AS_DEBUGVALUES
	// Init the object's debug value
	Object->Debug = Class->DebugValues.Instantiate(Object);
#endif

	// Construct any default components we have marked in our hierarchy
	CreateDefaultComponents(Initializer, Actor, Class);

	// Call the script constructor function
	DefaultConstructFunction(Object, Class, Initializer);
}

void UASClass::StaticComponentConstructor(const FObjectInitializer& Initializer)
{
	UObject* Object = Initializer.GetObj();
	UASClass* Class = GetFirstASClass(Object);
	asCObjectType* ScriptType = (asCObjectType*)Class->ScriptTypePtr;
	UActorComponent* Component = (UActorComponent*)Object;

	// We need to run the C++ constructor first so everything is valid
	Class->CodeSuperClass->ClassConstructor(Initializer);
	Component->PrimaryComponentTick.bCanEverTick = Class->bCanEverTick;

	// Construct the C++ part of the angelscript scriptobject
	if (!Object->HasAnyFlags(RF_SkipRuntimeConstruct) && ScriptType != nullptr)
		new(Object) asCScriptObject(ScriptType);

#if WITH_AS_DEBUGVALUES
	// Init the object's debug value
	Object->Debug = Class->DebugValues.Instantiate(Object);
#endif

	// Call the script constructor function
	DefaultConstructFunction(Object, Class, Initializer);
}

void UASClass::StaticObjectConstructor(const FObjectInitializer& Initializer)
{
	UObject* Object = Initializer.GetObj();
	UASClass* Class = GetFirstASClass(Object);
	asCObjectType* ScriptType = (asCObjectType*)Class->ScriptTypePtr;

	// We need to run the C++ constructor first so everything is valid
	Class->CodeSuperClass->ClassConstructor(Initializer);

#if WITH_AS_DEBUGVALUES
	// Init the object's debug value
	Object->Debug = Class->DebugValues.Instantiate(Object);
#endif

	// Construct the C++ part of the angelscript scriptobject
	if (!Object->HasAnyFlags(RF_SkipRuntimeConstruct) && ScriptType != nullptr)
		new(Object) asCScriptObject(ScriptType);

	// Call the script constructor function
	DefaultConstructFunction(Object, Class, Initializer);
}

FString UASClass::GetSourceFilePath() const
{
	if (ScriptTypePtr == nullptr)
		return TEXT("");
	auto& Manager = FAngelscriptManager::Get();
	auto Module = Manager.GetModule(((asITypeInfo*)ScriptTypePtr)->GetModule());
	if (!Module.IsValid())
		return TEXT("");
	if (Module->Code.Num() == 0)
		return TEXT("");
	return Module->Code[0].AbsoluteFilename;
}

FString UASFunction::GetSourceFilePath() const
{
	if (ScriptFunction == nullptr)
		return TEXT("");
	auto& Manager = FAngelscriptManager::Get();
	auto Module = Manager.GetModule(ScriptFunction->GetModule());
	if (!Module.IsValid())
		return TEXT("");
	if (Module->Code.Num() == 0)
		return TEXT("");
	return Module->Code[0].AbsoluteFilename;
}

int UASFunction::GetSourceLineNumber() const
{
	if (ScriptFunction == nullptr)
		return -1;

	auto* RealFunc = ((asCScriptFunction*)ScriptFunction);
	if (RealFunc->funcType == asFUNC_VIRTUAL)
	{
		auto* FuncClass = (asCObjectType*)RealFunc->GetObjectType();
		if (FuncClass != nullptr)
		{
			RealFunc = FuncClass->virtualFunctionTable[RealFunc->vfTableIdx];
		}
	}


	auto* scriptData = RealFunc->scriptData;
	if (scriptData == nullptr)
		return -1;

	return scriptData->declaredAt & 0xFFFFF;
}