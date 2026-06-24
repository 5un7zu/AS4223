#include "ClassGenerator/ASStruct.h"

#include "Misc/SecureHash.h"

#include "AngelscriptManager.h"
#include "AngelscriptInclude.h"

#include "StartAngelscriptHeaders.h"
#include "as_config.h"
#include "as_scriptengine.h"
#include "as_scriptobject.h"
#include "as_objecttype.h"
#include "EndAngelscriptHeaders.h"

struct FASStructOps : UASStruct::ICppStructOps
{
	UASStruct* Struct;
	asCObjectType* ScriptType;

	asIScriptFunction* EqualsFunction;
	asIScriptFunction* ConstructFunction;

	FASStructOps(UASStruct* InStruct, int32 InSize, int32 InAlignment)
		: UASStruct::ICppStructOps(InSize, InAlignment)
		, Struct(InStruct)
		, ScriptType((asCObjectType*)InStruct->ScriptType)
	{
		SetFromStruct(InStruct);
	}

	void SetFromStruct(UASStruct* InStruct)
	{
		check(InStruct == Struct);
		ScriptType = (asCObjectType*)InStruct->ScriptType;

		if (ScriptType != nullptr)
		{
			auto& Manager = FAngelscriptManager::Get();
			if (ScriptType->beh.construct != 0)
				ConstructFunction = Manager.Engine->GetFunctionById(ScriptType->beh.construct);
			else
				ConstructFunction = nullptr;

			FString StructName = ANSI_TO_TCHAR(ScriptType->GetName());
			FString EqualsDecl = FString::Printf(TEXT("bool opEquals(const %s&) const"), *StructName);
			EqualsFunction = ScriptType->GetMethodByDecl(TCHAR_TO_ANSI(*EqualsDecl), true);
		}
		else
		{
			EqualsFunction = nullptr;
			ConstructFunction = nullptr;
		}
	}

	bool HasNoopConstructor() override
	{
		return false;
	}

	bool HasZeroConstructor() override
	{
		return false;
	}

	void Construct(void *Dest) override
	{
		if (ScriptType == nullptr)
		{
			FMemory::Memzero(Dest, GetSize());
			return;
		}

		new(Dest) asCScriptObject(ScriptType);

		if (ConstructFunction != nullptr)
		{
			// Call the angelscript constructor of the scriptobject
			FAngelscriptContext Context;
			Context->Prepare(ConstructFunction);
			Context->SetObject((asIScriptObject*)Dest);
			Context->Execute();
		}
		else
		{
			FMemory::Memzero(Dest, GetSize());
		}
	}

	bool HasDestructor() override
	{
		return true;
	}

	void Destruct(void *Dest) override
	{
		if (ScriptType == nullptr)
		{
			FMemory::Memzero(Dest, GetSize());
			return;
		}

		auto* ScriptObject = (asCScriptObject*)(Dest);
		ScriptObject->CallDestructor(ScriptType);
	}

	bool HasCopy() override
	{
		return true;
	}

	bool Copy(void* Dest, void const* Src, int32 ArrayDim) override
	{
		if (ScriptType == nullptr)
			return true;

		auto* DestObject = (asCScriptObject*)(Dest);
		auto* SourceObject = (asCScriptObject*)(Src);
		DestObject->PerformCopy(SourceObject, ScriptType, ScriptType);
		return true;
	}

	bool HasIdentical() override
	{
		return EqualsFunction != nullptr;
	}

	bool Identical(const void* A, const void* B, uint32 PortFlags, bool& bOutResult) override
	{
		if (ScriptType == nullptr)
			return false;
		if (EqualsFunction == nullptr)
			return false;

		// Call the angelscript compare function
		FAngelscriptContext Context;
		Context->Prepare(EqualsFunction);
		Context->SetObject((asIScriptObject*)A);
		Context->SetArgAddress(0, (void*)B);
		Context->Execute();
		bOutResult = (Context->GetReturnByte() != 0);
		return true;
	}

	bool HasSerializer() override
	{
		return false;
	}

	bool Serialize(FArchive& Ar, void *Data) override
	{
		return false;
	}

	bool HasPostSerialize() override
	{
		return false;
	}

	void PostSerialize(const FArchive& Ar, void *Data) override
	{
	}

	bool HasNetSerializer() override
	{
		return false;
	}

	bool HasNetSharedSerialization() override
	{
		return false;
	}

	bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess, void *Data) override
	{
		return false;
	}

	bool HasNetDeltaSerializer()
	{
		return false;
	}

	bool NetDeltaSerialize(FNetDeltaSerializeInfo & DeltaParms, void *Data) override
	{
		return false;
	}

	bool HasPostScriptConstruct() override
	{
		return false;
	}

	void PostScriptConstruct(void *Data) override
	{
	}

	bool IsPlainOldData() override
	{
		return false;
	}

	bool HasExportTextItem() override
	{
		return false;
	}

	bool ExportTextItem(FString& ValueStr, const void* PropertyValue, const void* DefaultValue, class UObject* Parent, int32 PortFlags, class UObject* ExportRootScope) override
	{
		return false;
	}

	bool HasImportTextItem() override
	{
		return false;
	}

	bool ImportTextItem(const TCHAR*& Buffer, void* Data, int32 PortFlags, class UObject* OwnerObject, FOutputDevice* ErrorText) override
	{
		return false;
	}

	bool HasAddStructReferencedObjects() override
	{
		return false;
	}

	virtual TPointerToAddStructReferencedObjects AddStructReferencedObjects() override
	{
		return nullptr;
	}

	bool HasSerializeFromMismatchedTag() override
	{
		return false;
	}

	bool SerializeFromMismatchedTag(struct FPropertyTag const& Tag, FArchive& Ar, void *Data) override
	{
		return false;
	}

	bool HasGetTypeHash() override
	{
		return false;
	}

	uint32 GetTypeHash(const void* Src) override
	{
		return 0;
	}

	EPropertyFlags GetComputedPropertyFlags() const override
	{
		return CPF_None;
	}

	bool IsAbstract() const override
	{
		return false;
	}

	void GetCppTraits(bool& OutHasConstructor, bool& OutHasDestructor, bool& OutHasAssignmentOperator, bool& OutHasCopyConstructor) const
	{
		OutHasConstructor        = true;
		OutHasDestructor         = true;
		OutHasAssignmentOperator = true;
		OutHasCopyConstructor    = true;
	}

	bool HasStructuredSerializer() override
	{
		return false;
	}

	bool HasStructuredSerializeFromMismatchedTag() override
	{
		return false;
	}

	bool Serialize(FStructuredArchive::FSlot Slot, void *Data) override
	{
		return false;
	}

	bool StructuredSerializeFromMismatchedTag(struct FPropertyTag const& Tag, FStructuredArchive::FSlot Slot, void *Data) override
	{
		return false;
	}
};

UASStruct::UASStruct(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UASStruct::ICppStructOps* UASStruct::CreateCppStructOps()
{
	return new FASStructOps(this, GetPropertiesSize(), GetMinAlignment());
}

void UASStruct::UpdateScriptType()
{
	((FASStructOps*)GetCppStructOps())->SetFromStruct(this);
}

void UASStruct::SetGuid(FName FromName)
{
	FString HashString = TEXT("Script:");
	HashString += FromName.ToString();

	ensure(HashString.Len());

	const uint32 BufferLength = HashString.Len() * sizeof(HashString[0]);
	uint32 HashBuffer[5];
	FSHA1::HashBuffer(*HashString, BufferLength, reinterpret_cast<uint8*>(HashBuffer));
	Guid = FGuid(HashBuffer[1], HashBuffer[2], HashBuffer[3], HashBuffer[4]);
}