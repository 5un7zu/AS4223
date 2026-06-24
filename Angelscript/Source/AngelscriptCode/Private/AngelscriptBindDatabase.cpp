#include "AngelscriptBindDatabase.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "StaticJIT/StaticJITConfig.h"
#include "UObject/Class.h"

#if WITH_EDITOR
#include "SourceCodeNavigation.h"
#endif

FAngelscriptBindDatabase FAngelscriptBindDatabase::Instance;

void FAngelscriptBindDatabase::Serialize(FArchive& Archive)
{
	Archive << Structs;
	Archive << Classes;
}

void FAngelscriptBindDatabase::Clear()
{
	Structs.Empty();
}

void FAngelscriptBindDatabase::Save(const FString& Path)
{
	{
		TArray<uint8> Data;
		FMemoryWriter Writer(Data);

		Serialize(Writer);

		FFileHelper::SaveArrayToFile(Data, *Path);
	}

#if WITH_EDITOR
	{
		TArray<uint8> HeaderData;
		FMemoryWriter Writer(HeaderData);

		TArray<FAngelscriptClassHeader> Headers;
		for (auto& Bind : Classes)
		{
			UClass* Class = FindObject<UClass>(nullptr, *Bind.UnrealPath);
			if (Class == nullptr)
				continue;

			FString ClassHeaderPath;
			if (FSourceCodeNavigation::FindClassHeaderPath(Class, ClassHeaderPath) && IFileManager::Get().FileSize(*ClassHeaderPath) != INDEX_NONE)
				Headers.Add(FAngelscriptClassHeader{Bind.UnrealPath, ClassHeaderPath});
		}

		Writer << Headers;

		FFileHelper::SaveArrayToFile(HeaderData, *(Path + TEXT(".Headers")));
	}
#endif
}

void FAngelscriptBindDatabase::Load(const FString& Path)
{
	{
		TArray<uint8> Data;
		FFileHelper::LoadFileToArray(Data, *Path);

		FMemoryReader Reader(Data);
		Serialize(Reader);
	}

#if AS_CAN_GENERATE_JIT
	{
		TArray<uint8> HeaderData;
		FFileHelper::LoadFileToArray(HeaderData, *(Path + TEXT(".Headers")));

		FMemoryReader Reader(HeaderData);

		TArray<FAngelscriptClassHeader> Headers;
		Reader << Headers;

		for (const auto& Header : Headers)
		{
			UClass* Class = FindObject<UClass>(nullptr, *Header.UnrealPath);
			if (Class == nullptr)
				continue;

			HeaderLinks.Add(Class, Header.Header);
		}
	}
#endif
}

FString FAngelscriptBindDatabase::GetHeaderForClass(UClass* Class)
{
#if WITH_EDITOR
	FString ClassHeaderPath;
	if (FSourceCodeNavigation::FindClassHeaderPath(Class, ClassHeaderPath) && IFileManager::Get().FileSize(*ClassHeaderPath) != INDEX_NONE)
		return ClassHeaderPath;
#else
	FString* Found = FAngelscriptBindDatabase::Get().HeaderLinks.Find(Class);
	if (Found != nullptr)
		return *Found;
#endif

	return TEXT("");
}
