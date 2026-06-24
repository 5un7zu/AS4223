#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

#include "AngelscriptManager.h"
#include "AngelscriptType.h"
#include "AngelscriptDocs.h"
#include "AngelscriptBindDatabase.h"

#include "StartAngelscriptHeaders.h"
#include "as_scriptfunction.h"
#include "EndAngelscriptHeaders.h"

static const FName NAME_Signature_ScriptName("ScriptName");
static const FName NAME_Signature_WorldContext("WorldContext");
static const FName NAME_Signature_ScriptGlobalScope("ScriptGlobalScope");
static const FName NAME_Signature_ToolTip("ToolTip");
static const FName NAME_Signature_Category("Category");
static const FName NAME_Signature_ScriptMixin("ScriptMixin");
static const FName NAME_AS_Tooltip("ScriptTooltip");

struct FAngelscriptFunctionSignature
{
	TArray<FAngelscriptTypeUsage> ArgumentTypes;
	FAngelscriptTypeUsage ReturnType;

	TArray<FString> ArgumentNames;
	TArray<FString> ArgumentDefaults;

	bool bAllTypesValid = true;
	int32 WorldContextArgument = -1;

	FString Declaration;
	FString ClassName;

	bool bStaticInScript = false;
	bool bStaticInUnreal = false;

	bool bGlobalScope = false;
	FString ScriptName;

	UFunction* Function;

	FAngelscriptFunctionSignature()
	{
	}

#if WITH_EDITOR
	FAngelscriptFunctionSignature(TSharedRef<FAngelscriptType> InType, UFunction* InFunction)
	{
		InitFromFunction(InType, InFunction);
	}
	
	void InitFromFunction(TSharedRef<FAngelscriptType> InType, UFunction* InFunction)
	{
		Function = InFunction;

		// Map all properties in the UFunction to FAngelscriptTypes
		for( TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & CPF_Parm); ++It )
		{
			UProperty* Property = *It;
			FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromProperty(Property);

			if (!Type.IsValid())
			{
				bAllTypesValid = false;
				break;
			}

			if( Property->PropertyFlags & CPF_ReturnParm )
			{
				ensure(!ReturnType.IsValid());
				ReturnType = Type;
			}
			else
			{
				ArgumentTypes.Add(Type);
				ArgumentNames.Add(Property->GetName());

				FString DefaultMeta = TEXT("CPP_Default_");
				DefaultMeta += Property->GetName();

				FName MetaName = *DefaultMeta;
				if (Function->HasMetaData(MetaName))
				{
					FString MetaStr = Function->GetMetaData(MetaName);
					if (MetaStr == TEXT("None"))
						MetaStr = TEXT("");
					ArgumentDefaults.Add(MetaStr);
				}
				else
				{
					ArgumentDefaults.Add(TEXT("-"));
				}
			}
		}

		// If the function has a world context pin, we should default it
		const FString& WorldContextParam = Function->GetMetaData(NAME_Signature_WorldContext);
		if (WorldContextParam.Len() != 0)
		{
			for (int32 ArgIndex = 0, ArgCount = ArgumentTypes.Num(); ArgIndex < ArgCount; ++ArgIndex)
			{
				if (ArgumentNames[ArgIndex] == WorldContextParam)
				{
					ArgumentDefaults[ArgIndex] = TEXT("WorldContext");
					WorldContextArgument = ArgIndex;
					break;
				}
			}
		}

		// Determine the actual name of the function to bind
		ScriptName = Function->GetName();
		if (Function->HasMetaData(NAME_Signature_ScriptName))
		{
			ScriptName = Function->GetMetaData(NAME_Signature_ScriptName);

			// Functions with - as their script name are excluded from being bound
			if (ScriptName == TEXT("-"))
				return;
		}
		else
		{
			bool bChangedName = false;
			bChangedName |= ScriptName.RemoveFromStart(TEXT("K2_"));
			bChangedName |= ScriptName.RemoveFromStart(TEXT("BP_"));

			if (Function->HasAnyFunctionFlags(FUNC_BlueprintEvent))
			{
				bChangedName |= ScriptName.RemoveFromStart(TEXT("Received_"));
				bChangedName |= ScriptName.RemoveFromStart(TEXT("Receive"));
			}

			if (bChangedName)
			{
				// If another function already exists with this name, don't bind it without the prefix
				UClass* OwningClass = CastChecked<UClass>(Function->GetOuter());
				if (UFunction* ExistingFunction = OwningClass->FindFunctionByName(*ScriptName))
				{
					if (ExistingFunction != Function && ExistingFunction->HasAnyFunctionFlags(FUNC_BlueprintCallable | FUNC_BlueprintPure | FUNC_BlueprintEvent))
					{
						ScriptName = Function->GetName();
					}
				}
			}
		}

		// Figure out the namespace for static functions
		bool bForceConst = false;
		bStaticInUnreal = Function->HasAnyFunctionFlags(FUNC_Static);
		if (bStaticInUnreal)
		{
			FString Namespace = InType->GetAngelscriptTypeName();
			bGlobalScope = Function->HasMetaData(NAME_Signature_ScriptGlobalScope);

			// Chop off common redundant prefixes from static namespaces
			if (Namespace.EndsWith(TEXT("Statics")))
			{
				if (Namespace.StartsWith(TEXT("UHaze")))
					Namespace = Namespace.Mid(5, Namespace.Len() - 5 - 7);
				else if (Namespace.StartsWith(TEXT("U")))
					Namespace = Namespace.Mid(1, Namespace.Len() - 1 - 7);
			}
			else if (Namespace.EndsWith(TEXT("Library")))
			{
				if (Namespace.EndsWith(TEXT("FunctionLibrary")))
				{
					if (Namespace.StartsWith(TEXT("UKismet")))
						Namespace = Namespace.Mid(7, Namespace.Len() - 7 - 15);
					else if (Namespace.StartsWith(TEXT("UBlueprint")))
						Namespace = Namespace.Mid(10, Namespace.Len() - 10 - 15);
					else if (Namespace.StartsWith(TEXT("U")))
						Namespace = Namespace.Mid(1, Namespace.Len() - 1 - 15);
				}
				else
				{
					if (Namespace.StartsWith(TEXT("UKismet")))
						Namespace = Namespace.Mid(7, Namespace.Len() - 7 - 7);
					else if (Namespace.StartsWith(TEXT("UBlueprint")))
						Namespace = Namespace.Mid(10, Namespace.Len() - 10 - 7);
					else if (Namespace.StartsWith(TEXT("U")))
						Namespace = Namespace.Mid(1, Namespace.Len() - 1 - 7);
				}
			}

			// If our class is marked as a 'script mixin', and our argument matches, bind it as a member
			bool bFoundMixin = false;
			const FString& MixinClasses = Function->GetOuterUClass()->GetMetaData(NAME_Signature_ScriptMixin);
			if (MixinClasses.Len() != 0 && ArgumentTypes.Num() > 0)
			{
				TArray<FString> MixinList;
				MixinClasses.ParseIntoArray(MixinList, TEXT(" "));

				FString FirstParamType = ArgumentTypes[0].Type->GetAngelscriptTypeName();
				for (const FString& Mixin : MixinList)
				{
					if (FirstParamType == Mixin)
					{
						if (ArgumentTypes[0].bIsConst)
							bForceConst = true;

						ArgumentTypes.RemoveAt(0);
						ArgumentNames.RemoveAt(0);
						ArgumentDefaults.RemoveAt(0);
						ClassName = Mixin;

						bStaticInScript = false;
						bFoundMixin = true;
						break;
					}
				}
			}

			if (!bFoundMixin)
			{
				ClassName = Namespace;
				bStaticInScript = true;
			}
		}
		else
		{
			ClassName = InType->GetAngelscriptTypeName();
		}

		// Build the declaration for the function
		Declaration = FAngelscriptType::BuildFunctionDeclaration(ReturnType, ScriptName, ArgumentTypes, ArgumentNames, ArgumentDefaults,
			(Function->HasAnyFunctionFlags(FUNC_Const) && !bStaticInScript) || bForceConst);
	}
#endif

	void InitFromDB(TSharedRef<FAngelscriptType> InType, UFunction* InFunction, const FAngelscriptMethodBind& DBBind, bool bInitTypes)
	{
		Function = InFunction;
		Declaration = DBBind.Declaration;
		WorldContextArgument = DBBind.WorldContextArgument;
		bStaticInUnreal = DBBind.bStaticInUnreal;
		bStaticInScript = DBBind.bStaticInScript;
		bGlobalScope = DBBind.bGlobalScope;
		ClassName = DBBind.ClassName.Len() != 0 ? DBBind.ClassName : InType->GetAngelscriptTypeName();
		bAllTypesValid = bInitTypes;
		ScriptName = DBBind.ScriptName.Len() != 0 ? DBBind.ScriptName : InFunction->GetName();

		// Map all properties in the UFunction to FAngelscriptTypes
		if (bInitTypes)
		{
			for (TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & CPF_Parm); ++It)
			{
				UProperty* Property = *It;
				FAngelscriptTypeUsage Type = FAngelscriptTypeUsage::FromProperty(Property);

				if (!Type.IsValid())
				{
					bAllTypesValid = false;
					break;
				}

				if (Property->PropertyFlags & CPF_ReturnParm)
				{
					ensure(!ReturnType.IsValid());
					ReturnType = Type;
				}
				else
				{
					ArgumentTypes.Add(Type);
					ArgumentNames.Add(Property->GetName());
				}
			}
		}
	}

	void WriteToDB(FAngelscriptMethodBind& DBBind)
	{
		DBBind.Declaration = Declaration;
		DBBind.UnrealPath = Function->GetName();
		if (bStaticInUnreal)
			DBBind.ClassName = ClassName;
		DBBind.WorldContextArgument = WorldContextArgument;
		DBBind.bStaticInUnreal = bStaticInUnreal;
		DBBind.bStaticInScript = bStaticInScript;
		DBBind.bGlobalScope = bGlobalScope;
		if (Function->HasAnyFunctionFlags(FUNC_BlueprintEvent))
			DBBind.ScriptName = ScriptName;
	}

	void ModifyScriptFunction(int FunctionId)
	{
		if (WorldContextArgument != -1 && (bStaticInScript || !bStaticInUnreal))
		{
			auto* ScriptFunction = (asCScriptFunction*)FAngelscriptManager::Get().Engine->GetFunctionById(FunctionId);
			if (ScriptFunction != nullptr)
			{
				ScriptFunction->hiddenArgumentIndex = WorldContextArgument;
				ScriptFunction->hiddenArgumentDefault = "WorldContext";
			}
		}

#if WITH_EDITOR
		FAngelscriptDocs::AddUnrealDocumentation(
			FunctionId,
			Function->GetMetaData(NAME_Signature_ToolTip),
			Function->GetMetaData(NAME_Signature_Category),
			Function);

		FString ScriptTooltip;
		/*if (ArgumentTypes.Num() > 0)
		{
			for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
			{
				ScriptTooltip += FString::Printf(TEXT("%s %s;\n"),
					*ArgumentTypes[i].GetAngelscriptDeclaration(),
					*ArgumentNames[i]);
			}
			ScriptTooltip += TEXT("\n");
		}*/

		if (!bStaticInScript)
			ScriptTooltip += FString::Printf(TEXT("%s Target;\n"), *ClassName);
		if (ReturnType.IsValid())
		{
			ScriptTooltip += ReturnType.GetAngelscriptDeclaration();
			ScriptTooltip += TEXT(" ReturnValue = ");
		}

		if (bStaticInScript)
		{
			ScriptTooltip += ClassName;
			ScriptTooltip += TEXT("::");
		}
		else
		{
			ScriptTooltip += TEXT("Target.");
		}

		ScriptTooltip += ScriptName;
		ScriptTooltip += TEXT("(");
		for (int32 i = 0, Count = ArgumentTypes.Num(); i < Count; ++i)
		{
			if (i != 0)
				ScriptTooltip += TEXT(", ");
			ScriptTooltip += ArgumentNames[i];
		}
		ScriptTooltip += TEXT(");");

		Function->SetMetaData(NAME_AS_Tooltip, *ScriptTooltip);
#endif
	}
};