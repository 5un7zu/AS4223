#pragma once

#include "AngelscriptType.h"

#include "UObject/UnrealType.h"
#include "UObject/ScriptMacros.h"

#include "Helper_CppType.h"

template<typename NativeType>
struct TAngelscriptBaseStructType : TAngelscriptCppType<NativeType>
{
	UStruct* GetUnrealStruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return TBaseStructure<NativeType>::Get();
	}

	FORCEINLINE UScriptStruct* GetStruct(const FAngelscriptTypeUsage& Usage) const
	{
		return TBaseStructure<NativeType>::Get();
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FAngelscriptType::FPropertyParams& Params) const override
	{
		auto* StructProp = NewObject<UStructProperty>(Params.Outer, Params.PropertyName, RF_Public);
		StructProp->Struct = GetStruct(Usage);
		return StructProp;
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FAngelscriptType::FArgData& Data) const override
	{
		NativeType* ValuePtr = (NativeType*)Data.StackPtr;
		new(ValuePtr) NativeType();

		if (Usage.bIsReference)
		{
			NativeType& ObjRef = Stack.StepCompiledInRef<UStructProperty, NativeType>(ValuePtr);
			Context->SetArgAddress(ArgumentIndex, &ObjRef);
		}
		else
		{
			Stack.StepCompiledIn<UStructProperty>(ValuePtr);
			Context->SetArgObject(ArgumentIndex, ValuePtr);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		if(Usage.bIsReference)
		{
			*(NativeType**)Destination = (NativeType*)Context->GetReturnAddress();
		}
		else
		{
			void* ReturnedObject = Context->GetReturnObject();
			if (ReturnedObject == nullptr)
				return;
			*(NativeType*)Destination = *(NativeType*)ReturnedObject;
		}
	}

	bool ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const override
	{
		UStructProperty* StructProp = Cast<UStructProperty>(Property);
		if (StructProp == nullptr)
			return false;
		if (StructProp->Struct != GetStruct(Usage))
			return false;
		return true;
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		NativeType& NativeValue = Usage.ResolvePrimitive<NativeType>(Address);
		auto* Struct = GetStruct(Usage);

		Value.Value = NativeValue.ToString();
		Value.Type = Usage.GetAngelscriptDeclaration();
		Value.Usage = Usage;
		Value.Address = Address;
		Value.bHasMembers = Struct->PropertyLink !=  nullptr;
		return true;
	}

	bool GetDebuggerScope(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerScope& Scope) const override
	{
		NativeType& NativeValue = Usage.ResolvePrimitive<NativeType>(Address);
		bool bHasMembers = false;
		auto* Struct = GetStruct(Usage);

		for (TFieldIterator<UProperty> It(Struct); It; ++It)
		{
			UProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_BlueprintVisible | CPF_Edit))
				continue;

			// Can't bind static arrays. SAD!
			if (Property->ArrayDim != 1)
				continue;

			FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!PropUsage.IsValid())
				continue;

			FDebuggerValue DbgValue;
			if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(&NativeValue), DbgValue, Property))
			{
				DbgValue.Name = Property->GetName();
				Scope.Values.Add(MoveTemp(DbgValue));
				bHasMembers = true;
			}
		}

		return bHasMembers;
	}

	bool GetDebuggerMember(const FAngelscriptTypeUsage& Usage, void* Address, const FString& Member, struct FDebuggerValue& Value) const override
	{
		NativeType& NativeValue = Usage.ResolvePrimitive<NativeType>(Address);
		auto* Struct = GetStruct(Usage);

		for (TFieldIterator<UProperty> It(Struct); It; ++It)
		{
			UProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_BlueprintVisible | CPF_Edit))
				continue;

			if (Property->GetName() != Member)
				continue;

			if (Property->ArrayDim != 1)
				continue;

			FAngelscriptTypeUsage PropUsage = FAngelscriptTypeUsage::FromProperty(Property);
			if (!PropUsage.IsValid())
				continue;

			if (PropUsage.GetDebuggerValue(Property->ContainerPtrToValuePtr<void>(&NativeValue), Value, Property))
				return true;
		}

		return false;
	}
};
