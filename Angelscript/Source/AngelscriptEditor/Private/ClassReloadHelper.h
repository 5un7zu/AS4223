#pragma once
#include "CoreMinimal.h"
#include "Editor.h"

#include "GameFramework/Volume.h"

#include "BlueprintActionDatabase.h"
#include "Kismet2/EnumEditorUtils.h"

#include "ComponentTypeRegistry.h"

#include "ClassGenerator/AngelscriptClassGenerator.h"

struct FClassReloadHelper
{
	struct FReloadState
	{
		bool bRefreshAllActions = false;
		bool bReloadedVolume = false;
	};

	static FReloadState& ReloadState()
	{
		static FReloadState State;
		return State;
	}

	static void Init()
	{
		FAngelscriptClassGenerator::OnStructReload.AddLambda(
		[](UScriptStruct* OldStruct, UScriptStruct* NewStruct)
		{
			ReloadState().bRefreshAllActions = true;
		});

		FAngelscriptClassGenerator::OnClassReload.AddLambda(
		[](UClass* OldClass, UClass* NewClass)
		{
			bool bRefreshedAll = false;
			if (ReloadState().bRefreshAllActions)
				bRefreshedAll = true;

			if (OldClass != nullptr)
			{
				if (!bRefreshedAll && GEngine != nullptr)
				{
					auto& Database = FBlueprintActionDatabase::Get();
					Database.RefreshClassActions(OldClass);
				}
			}

			if (NewClass != nullptr)
			{
				if (!bRefreshedAll && GEngine != nullptr)
				{
					auto& Database = FBlueprintActionDatabase::Get();
					Database.RefreshClassActions(NewClass);
				}

				if (NewClass->IsChildOf(UActorComponent::StaticClass()))
					FComponentTypeRegistry::Get().InvalidateClass(NewClass);

				if (NewClass->IsChildOf(AVolume::StaticClass()))
					ReloadState().bReloadedVolume = true;
			}
		});

		FAngelscriptClassGenerator::OnEnumChanged.AddLambda(
		[](UEnum* Enum, const TArray<TPair<FName, int64>>& OldNames)
		{
			// Need to refresh blueprints that depend on this
			FEnumEditorUtils::BroadcastChanges((UUserDefinedEnum*)Enum, OldNames);
		});

		FAngelscriptClassGenerator::OnPostReload.AddLambda(
		[](bool bFullReload)
		{
			// Refresh action list in blueprint, this is what
			// is used to populate the right click menu.
			if (ReloadState().bRefreshAllActions && GEngine != nullptr)
			{
				auto& Database = FBlueprintActionDatabase::Get();
				Database.RefreshAll();
			}

			// Refresh class lists by pretending we just compiled a bp
			if (bFullReload && GEditor != nullptr)
			{
				GEditor->BroadcastBlueprintCompiled();	
			}

			static bool bInitialCompile = true;
			if (bInitialCompile)
			{
				FComponentTypeRegistry::Get().InvalidateClass(nullptr);
				bInitialCompile = false;
			}

			// If we reloaded any volume classes, trigger a geometry rebuild
			if (ReloadState().bReloadedVolume && GEngine != nullptr)
			{
				auto* World = GEditor->GetEditorWorldContext().World();
				GEngine->Exec( World, TEXT("MAP REBUILD ALLVISIBLE") );
			}

			// Reset state
			ReloadState() = FReloadState();
		});
	}
};