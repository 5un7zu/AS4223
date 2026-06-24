#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

#include "AngelscriptType.h"

#if WITH_EDITOR
inline FAngelscriptType::FBindParams GetPropertyBindParams(UProperty* Property)
{
	static const FName NAME_ScriptReadOnly("ScriptReadOnly");
	static const FName NAME_ScriptReadWrite("ScriptReadWrite");
	static const FName NAME_NotInAngelscript("NotInAngelscript");

	FAngelscriptType::FBindParams Params;

	// Can't bind static arrays. SAD!
	if (Property->ArrayDim != 1)
	{
		Params.bCanRead = false;
		Params.bCanWrite = false;
		return Params;
	}

	const bool bHasScriptReadOnly = Property->HasMetaData(NAME_ScriptReadOnly);
	const bool bHasScriptReadWrite = Property->HasMetaData(NAME_ScriptReadWrite);
	const bool bHasNotInAngelscript = Property->HasMetaData(NAME_NotInAngelscript);

	if (bHasNotInAngelscript)
	{
		Params.bCanRead = false;
		Params.bCanWrite = false;
	}
	else if (bHasScriptReadOnly)
	{
		Params.bCanRead = true;
		Params.bCanWrite = false;
	}
	else if(bHasScriptReadWrite)
	{
		Params.bCanRead = true;
		Params.bCanWrite = true;
	}
	else
	{
		Params.bCanRead = false;
		Params.bCanWrite = false;

		if (Property->HasAnyPropertyFlags(CPF_BlueprintVisible))
		{
			Params.bCanRead = true;
			if (!Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
				Params.bCanWrite = true;
		}

		if (Property->HasAnyPropertyFlags(CPF_Edit))
		{
			Params.bCanRead = true;
			if (!Property->HasAnyPropertyFlags(CPF_EditConst))
				Params.bCanWrite = true;
		}

		if (Property->HasAnyPropertyFlags(CPF_BlueprintAssignable))
		{
			Params.bCanRead = true;
			Params.bCanWrite = true;
		}
	}

	return Params;
}
#endif