#pragma once

#include "CoreMinimal.h"

#include "AngelscriptManager.h"
#include "AngelscriptDebugValue.h"

#include "ASClass.generated.h"

UCLASS()
class ANGELSCRIPTCODE_API UASClass : public UClass
{
	GENERATED_BODY()
public:
	UClass* CodeSuperClass = nullptr;
	UASClass* NewerVersion = nullptr;
	bool bHasASClassParent = false;
	bool bCanEverTick = false;
	bool bAllowIncompleteInstances = false;
	int32 ContainerSize = 0;
	int32 ScriptPropertyOffset = 0;
	class asIScriptFunction* ConstructFunction;
	class asIScriptFunction* DefaultsFunction;
	TSharedPtr<struct FAngelscriptClassDesc> ClassDesc;

	struct FDefaultComponent
	{
		UClass* ComponentClass;
		FName ComponentName;
		SIZE_T VariableOffset;
		bool bIsRoot;
		FName Attach;
		FName AttachSocket;
	};

	TArray<FDefaultComponent> DefaultComponents;
	FDebugValuePrototype DebugValues;

	UASClass(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	static UASClass* GetFirstASClass(UClass* Object);
	static UASClass* GetFirstASClass(UObject* Object);

	static UObject* GetConstructingASObject();

	virtual UClass* GetMostUpToDateClass() override;
	virtual void RuntimeAddReferencedObjects(UObject* InThis, FReferenceCollector& Collector) override {}

	virtual void RuntimeCallFunction(UFunction* Function, UObject* Object, FFrame& Stack, RESULT_DECL) override;
	virtual void RuntimeCallEvent(UFunction* Function, UObject* Object, FFrame& Stack, RESULT_DECL) override;

	virtual void GetLifetimeScriptReplicationList(TArray<class FLifetimeProperty>& OutLifetimeProps) const override;

	virtual void RuntimeDestroyObject(UObject* Object) override;

	virtual int32 GetContainerSize() const override { return ContainerSize; }

	FString GetSourceFilePath() const;

	static void* AllocScriptObject(class asITypeInfo* ScriptType, size_t Size);
	static void FinishConstructObject(class asIScriptObject* ScriptObject, class asITypeInfo* ScriptType);

	static void StaticActorConstructor(const FObjectInitializer& Initializer);
	static void StaticComponentConstructor(const FObjectInitializer& Initializer);
	static void StaticObjectConstructor(const FObjectInitializer& Initializer);

	static void StaticDestructor(const FObjectInitializer& Initializer);

	static void EnsureObjectFullyConstructed(UObject* Object);

	static UObject* OverrideConstructingObject;
};

UCLASS()
class ANGELSCRIPTCODE_API UASFunction : public UFunction
{
	GENERATED_BODY()
public:

	class asIScriptFunction* ScriptFunction = nullptr;

	struct FArgument
	{
		UProperty* Property = nullptr;
		FAngelscriptTypeUsage Type;
		int32 StackOffset = 0;

		FArgument() {}
		FArgument(UProperty* InProperty, const FAngelscriptTypeUsage& InType)
			: Property(InProperty), Type(InType)
		{
		}
	};

	bool bIsWorldContextGenerated = false;
	int32 WorldContextIndex = -1;

	TArray<FArgument> Arguments;
	TArray<FArgument> DestroyArguments;
	int32 ArgStackSize = 0;
	FArgument ReturnArgument;

	FString GetSourceFilePath() const;
	int GetSourceLineNumber() const;

	void FinalizeArguments();
};