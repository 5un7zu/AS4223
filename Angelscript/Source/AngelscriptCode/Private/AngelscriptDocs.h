#pragma once
#include "CoreMinimal.h"

#if WITH_EDITOR
#define AS_DOC(FunctionId, Documentation) FAngelscriptDocs::AddUnrealDocumentation(FunctionId, Documentation);
#else
#define AS_DOC(...) 
#endif

class asIScriptEngine;

struct FAngelscriptDocs
{
	static void AddUnrealDocumentation(int FunctionId, const FString& Documentation, const FString& Category, UFunction* Function);
	static void AddUnrealDocumentationForType(int TypeId, const FString& Documentation);
	static void AddUnrealDocumentationForProperty(int TypeId, int PropertyOffset, const FString& Documentation);

	static const FString& GetUnrealDocumentation(int FunctionId);
	static const struct FPassedDoc& GetFullUnrealDocumentation(int FunctionId);
	static void DumpDocumentation(asIScriptEngine* Engine);

	static const FString& GetUnrealDocumentationForType(int TypeId);
	static const FString& GetUnrealDocumentationForProperty(int TypeId, int PropertyOffset);

	static UFunction* LookupAngelscriptFunction(int FunctionId);
};