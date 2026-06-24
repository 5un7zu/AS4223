#pragma once

#include "CoreMinimal.h"

#include "AngelscriptManager.h"

#include "ASStruct.generated.h"

UCLASS()
class ANGELSCRIPTCODE_API UASStruct : public UScriptStruct
{
	GENERATED_BODY()
public:
	UASStruct* NewerVersion = nullptr;
	class asITypeInfo* ScriptType = nullptr;
	FGuid Guid;

	UScriptStruct* GetNewestVersion() override
	{
		return NewerVersion == nullptr ? this : NewerVersion->GetNewestVersion();
	}

	FGuid GetCustomGuid() const override
	{
		return Guid;
	}

	void SetGuid(FName FromName);

	UASStruct(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	void UpdateScriptType();
	ICppStructOps* CreateCppStructOps();
};