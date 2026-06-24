#pragma once
#include "CoreMinimal.h"
#include "Containers/ScriptArray.h"

struct ANGELSCRIPTCODE_API FArrayIterator
{
	FScriptArray* Array;
	int32 Stride;
	int32 Index;
	bool bCanProceed;

	FArrayIterator() {}
	FArrayIterator& operator=(const FArrayIterator& Other) = default;
};
