#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "ClassGenerator/ASClass.h"

#include "Containers/Set.h"
#include "UObject/UnrealType.h"

#include "StartAngelscriptHeaders.h"
#include "as_context.h"
#include "as_scriptengine.h"
#include "as_scriptfunction.h"
#include "EndAngelscriptHeaders.h"

struct FSetOperations
{
	bool bValid;
	FAngelscriptTypeUsage Type;
	FScriptSetLayout Layout;
	int32 ValueSize;

	bool bNeedConstruct;
	bool bNeedDestruct;
	bool bNeedCopy;

	FSetOperations()
	{
		bValid = false;
	}

	FSetOperations(const FAngelscriptTypeUsage& Usage)
	{
		Type = Usage;
		ValueSize = Type.GetValueSize();
		Layout = FScriptSet::GetScriptLayout(ValueSize, Type.GetValueAlignment());

		bNeedConstruct = Type.NeedConstruct();
		bNeedDestruct = Type.NeedDestruct();
		bNeedCopy = Type.NeedCopy();
	}

	FORCEINLINE void* GetElement(FScriptSet& Set, int32 Index)
	{
		return Set.GetData(Index, Layout);
	}

	FORCEINLINE_DEBUGGABLE int32 FindIndex(FScriptSet& Set, void* Value)
	{
		auto GetKeyHash = [this](const void* Ptr) -> uint32
		{
			return Type.GetHash(Ptr);
		};

		auto Compare = [this](const void* A, const void* B) -> bool
		{
			return Type.IsValueEqual((void*)A, (void*)B);
		};

		return Set.FindIndex(Value, Layout, GetKeyHash, Compare);
	}

	FORCEINLINE_DEBUGGABLE void Empty(FScriptSet& Set, int32 Slack)
	{
		if (bNeedDestruct)
		{
			int32 Count = Set.GetMaxIndex();
			for (int32 i = 0; i < Count; ++i)
			{
				if (Set.IsValidIndex(i))
					Type.DestructValue(GetElement(Set, i));
			}
		}
		Set.Empty(Slack, Layout);
	}

	FORCEINLINE_DEBUGGABLE void RemoveAt(FScriptSet& Set, int32 Index)
	{
		if (bNeedDestruct)
			Type.DestructValue(GetElement(Set, Index));
		Set.RemoveAt(Index, Layout);
	}

	FORCEINLINE_DEBUGGABLE void Add(FScriptSet& Set, void* Value)
	{
		auto GetKeyHash = [this](const void* Ptr) -> uint32
		{
			return Type.GetHash(Ptr);
		};

		auto Compare = [this](const void* A, const void* B) -> bool
		{
			return Type.IsValueEqual((void*)A, (void*)B);
		};

		auto Construct = [this, Value](void* Ptr)
		{
			if (bNeedConstruct)
				Type.ConstructValue(Ptr);

			if (bNeedCopy)
				Type.CopyValue(Value, Ptr);
			else
				FMemory::Memcpy(Ptr, Value, ValueSize);
		};

		auto Destruct = [this](void* Ptr)
		{
			if (bNeedDestruct)
				Type.DestructValue(Ptr);
		};

		Set.Add(Value, Layout, GetKeyHash, Compare, Construct, Destruct);
	}

	FORCEINLINE_DEBUGGABLE int32 FindNextIndex(FScriptSet& Set, int32 Index)
	{
		int32 MaxIndex = Set.GetMaxIndex();
		for (int32 NextIndex = Index + 1; NextIndex < MaxIndex; ++NextIndex)
		{
			if (Set.IsValidIndex(NextIndex))
				return NextIndex;
		}
		return -1;
	}
};

struct FAngelscriptSetType : public FAngelscriptType
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("TSet");
	}

	virtual bool CanQueryPropertyType() const { return false; }

	bool HasReferences(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Usage.SubTypes.Num() != 1)
			return false;
		return Usage.SubTypes[0].HasReferences();
	}

	bool RequiresProperty(const FAngelscriptTypeUsage& Usage) const
	{
		return HasReferences(Usage);
	}

	void EmitReferenceInfo(const FAngelscriptTypeUsage& Usage, class UASClass* Class, SIZE_T AtOffset) const override
	{
		// This should never be called, RequiresProperty() ensures that
		// we always GC TSet<>s through UPropertys instead.
		check(false);
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Usage.SubTypes.Num() != 1)
			return false;
		return Usage.SubTypes[0].CanCreateProperty() && Usage.SubTypes[0].CanHashValue();
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		auto* SetProp = NewObject<USetProperty>(Params.Outer, Params.PropertyName, RF_Public);

		FPropertyParams InnerParams = Params;
		InnerParams.Outer = SetProp;
		InnerParams.PropertyName = *(Params.PropertyName.ToString() + TEXT("_Element"));

		SetProp->SetLayout = FScriptSet::GetScriptLayout(Usage.SubTypes[0].GetValueSize(), Usage.SubTypes[0].GetValueAlignment());
		SetProp->ElementProp = Usage.SubTypes[0].CreateProperty(InnerParams);

		return SetProp;
	}

	bool CanCopy(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].CanCopy()
			&& Usage.SubTypes[0].CanConstruct() && Usage.SubTypes[0].CanDestruct();
	}
	bool NeedCopy(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void CopyValue(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		FScriptSet& Source = *(FScriptSet*)SourcePtr;
		FScriptSet& Destination = *(FScriptSet*)DestinationPtr;

		FSetOperations Ops(Usage.SubTypes[0]);
		Ops.Empty(Destination, Source.Num());
		for (int32 i = 0, Num = Source.GetMaxIndex(); i < Num; ++i)
		{
			if (Source.IsValidIndex(i))
				Ops.Add(Destination, Ops.GetElement(Source, i));
		}
	}

	bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].CanConstruct();
	}
	bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void ConstructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
	{
		new(DestinationPtr) FScriptSet();
	}

	bool CanDestruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].CanDestruct();
	}
	bool NeedDestruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void DestructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
	{
		FScriptSet& Destination = *(FScriptSet*)DestinationPtr;

		FSetOperations Ops(Usage.SubTypes[0]);
		Ops.Empty(Destination, 0);

		Destination.~FScriptSet();
	}

	int32 GetValueSize(const FAngelscriptTypeUsage& Usage) const override
	{
		return sizeof(FScriptSet);
	}

	int32 GetValueAlignment(const FAngelscriptTypeUsage& Usage) const
	{
		return alignof(FScriptSet);
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		FScriptSet* Arg = (FScriptSet*)Data.StackPtr;
		new(Arg) FScriptSet();

		if (Usage.bIsReference)
		{
			FScriptSet& Ref = Stack.StepCompiledInRef<USetProperty,FScriptSet>(Arg);
			Context->SetArgAddress(ArgumentIndex, &Ref);
		}
		else
		{
			Stack.StepCompiledIn<USetProperty>(Arg);
			Context->SetArgObject(ArgumentIndex, Arg);
		}
	}

	bool CanBeReturned(const FAngelscriptTypeUsage& Usage) const override
	{
		return true;
	}

	void GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const override
	{
		if (Usage.bIsReference)
		{
			*(void**)Destination = Context->GetReturnAddress();
		}
		else
		{
			void* ReturnedObject = Context->GetReturnObject();
			if (ReturnedObject == nullptr)
				return;
			CopyValue(Usage, ReturnedObject, Destination);
		}
	}

	bool GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const override
	{
		if (Usage.SubTypes.Num() != 1)
			return false;

		const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
		FScriptSet& Set = Usage.ResolvePrimitive<FScriptSet>(Address);

		Value.Usage = Usage;
		Value.Address = Address;
		Value.bHasMembers = true;
		Value.Type = Usage.GetAngelscriptDeclaration();

		int32 Num = Set.Num();
		if (Num == 0)
		{
			Value.Value = TEXT("Empty");
		}
		else
		{
			Value.Value = FString::Printf(TEXT("Num = %d"), Num);
		}

		return true;
	}

	bool GetDebuggerScope(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerScope& Scope) const override
	{
		if (Usage.SubTypes.Num() != 1)
			return false;

		const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
		FScriptSet& Set = Usage.ResolvePrimitive<FScriptSet>(Address);

		FSetOperations Ops(SubType);
		for (int32 i = 0, Num = Set.GetMaxIndex(); i < Num; ++i)
		{
			if (!Set.IsValidIndex(i))
				continue;

			void* ElemPtr = Ops.GetElement(Set, i);

			FDebuggerValue ElemValue;
			if (SubType.GetDebuggerValue(ElemPtr, ElemValue))
			{
				ElemValue.Name = FString::Printf(TEXT("[%d]"), i);
				Scope.Values.Add(MoveTemp(ElemValue));
			}
		}

		{
			FDebuggerValue NumValue;
			NumValue.Name = TEXT("Num");
			NumValue.Type = TEXT("int");
			NumValue.Value = LexToString(Set.Num());
			Scope.Values.Add(MoveTemp(NumValue));
		}

		return true;
	}

	bool GetDebuggerMember(const FAngelscriptTypeUsage& Usage, void* Address, const FString& Member, struct FDebuggerValue& Value) const override
	{
		if (Usage.SubTypes.Num() != 1)
			return false;

		const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
		FScriptSet& Set = Usage.ResolvePrimitive<FScriptSet>(Address);

		if (Member.StartsWith(TEXT("[")) && Member.EndsWith(TEXT("]")))
		{
			int32 Index = -1;
			LexFromString(Index, *Member.Mid(1, Member.Len() - 2));

			if (!Set.IsValidIndex(Index))
				return false;

			FSetOperations Ops(SubType);
			void* ElemPtr = Ops.GetElement(Set, Index);

			if (SubType.GetDebuggerValue(ElemPtr, Value))
			{
				Value.Name = FString::Printf(TEXT("[%d]"), Index);
				return true;
			}

			return false;
		}
		else if (Member == TEXT("Num"))
		{
			Value.Name = TEXT("Num");
			Value.Type = TEXT("int");
			Value.Value = LexToString(Set.Num());
			return true;
		}

		return true;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		if (Usage.SubTypes.Num() != 1)
			return false;

		FCppForm CppInner;
		if (!Usage.SubTypes[0].GetCppForm(CppInner))
			return false;

		if (CppInner.CppType.Len() != 0)
		{
			OutCppForm.CppType = FString::Printf(TEXT("TSet<%s>"), *CppInner.CppType);
			OutCppForm.CppHeader = CppInner.CppHeader;
		}

		if (CppInner.CppGenericType.Len() != 0)
		{
			OutCppForm.CppGenericType = FString::Printf(TEXT("TSet<%s>"), *CppInner.CppGenericType);
		}

		return true;
	}
};

bool ValidateSetOperations(asITypeInfo* TemplateType);

static FORCEINLINE_DEBUGGABLE FSetOperations* GetSetOperations()
{
	asCScriptFunction* Function = (asCScriptFunction*)asGetActiveFunction();
	check(Function != nullptr);
	check(Function->objectType->plainUserData != 0);
	return (FSetOperations*)Function->objectType->plainUserData;
}

FAngelscriptBinds::FBind Bind_TSet(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bTemplate = true;
	Flags.TemplateType = "<T>";

	auto TSet_ = FAngelscriptBinds::ValueClass<FScriptSet>("TSet<class T>", Flags);
	TSet_.Constructor("void f(int&in Type)", [](FScriptSet* Address, asITypeInfo* TemplateType)
	{
		ValidateSetOperations(TemplateType);
		new(Address) FScriptSet();
	});

	TSet_.Destructor("void f()", [](FScriptSet& Set)
	{
		auto* Ops = GetSetOperations();
		if (Ops->bNeedDestruct)
		{
			int32 Count = Set.GetMaxIndex();
			for (int32 i = 0; i < Count; ++i)
			{
				if (Set.IsValidIndex(i))
					Ops->Type.DestructValue(Ops->GetElement(Set, i));
			}
		}
		Set.~FScriptSet();
	});

	TSet_.TemplateCallback("bool f(int&in Type, bool&out bSkipGC)",
	[](asITypeInfo* TemplateType, bool* bSkipGC) -> bool
	{
		*bSkipGC = true;
		return ValidateSetOperations(TemplateType);
	});

	TSet_.Method("void Add(const T&in if_handle_then_const Value)", [](FScriptSet& Set, void* Value)
	{
		auto* Ops = GetSetOperations();
		Ops->Add(Set, Value);
	});

	TSet_.Method("bool Contains(const T&in if_handle_then_const Value) const", [](FScriptSet& Set, void* Value)
	{
		auto* Ops = GetSetOperations();
		int32 Index = Ops->FindIndex(Set, Value);
		return Index != INDEX_NONE;
	});

	TSet_.Method("bool Remove(const T&in if_handle_then_const Value)", [](FScriptSet& Set, void* Value)
	{
		auto* Ops = GetSetOperations();

		int32 Index = Ops->FindIndex(Set, Value);
		if (Index == INDEX_NONE)
			return false;

		Ops->RemoveAt(Set, Index);
		return true;
	});

	TSet_.Method("TSet<T>& opAssign(const TSet<T>& Other)",
	[](FScriptSet& DestinationSet, FScriptSet& SourceSet) -> FScriptSet&
	{
		auto* Ops = GetSetOperations();
		Ops->Empty(DestinationSet, SourceSet.Num());

		for (int32 i = 0, Num = SourceSet.GetMaxIndex(); i < Num; ++i)
		{
			if (SourceSet.IsValidIndex(i))
				Ops->Add(DestinationSet, Ops->GetElement(SourceSet, i));
		}

		return DestinationSet;
	});

	TSet_.Method("void Empty(int32 Slack = 0)", [](FScriptSet& Set, int32 Slack)
	{
		auto* Ops = GetSetOperations();
		Ops->Empty(Set, Slack);
	});

	TSet_.Method("void Reset()", [](FScriptSet& Set)
	{
		auto* Ops = GetSetOperations();
		Ops->Empty(Set, Set.Num());
	});

	TSet_.Method("int32 Num() const", [](FScriptSet& Set) -> int32
	{
		return Set.Num();
	});

	auto SetType = MakeShared<FAngelscriptSetType>();
	FAngelscriptType::Register(SetType);

	FAngelscriptType::RegisterTypeFinder([SetType](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		USetProperty* SetProp = Cast<USetProperty>(Property);
		if (SetProp == nullptr)
			return false;

		FAngelscriptTypeUsage InnerUsage = FAngelscriptTypeUsage::FromProperty(SetProp->ElementProp);
		if (!InnerUsage.IsValid())
			return false;

		Usage.Type = SetType;
		Usage.SubTypes.Add(InnerUsage);
		return true;
	});

	struct FSetIterator
	{
		FScriptSet* Set;
		FSetOperations* Ops;

		int32 Index;
		int32 NextIndex;
		bool bCanProceed;

		FSetIterator() {}
		FSetIterator& operator=(const FSetIterator& Other) = default;
	};

	FBindFlags ItFlags;
	ItFlags.bTemplate = true;
	ItFlags.TemplateType = "<T>";

	auto TSetIterator_ = FAngelscriptBinds::ValueClass<FSetIterator>("TSetIterator<class T>", ItFlags);
	TSetIterator_.Constructor("void f(int&in Type, const TSetIterator<T>& Other)",
	[](FSetIterator& Iterator, asITypeInfo* TemplateType, const FSetIterator& Other)
	{
		Iterator = Other;
	});

	TSetIterator_.Method("TSetIterator<T>& opAssign(const TSetIterator<T>& Other)",
	[](FSetIterator& Iterator, const FSetIterator& Other)
	{
		Iterator = Other;
		return Iterator;
	});

	TSetIterator_.Property("bool CanProceed", &FSetIterator::bCanProceed);

	TSetIterator_.Method("T& Proceed()", [](FSetIterator& Iterator) -> void*
	{
		if (Iterator.NextIndex == -1)
		{
			FAngelscriptManager::Throw("Iterator out of bounds.");
			return nullptr;
		}

		Iterator.Index = Iterator.NextIndex;
		Iterator.NextIndex = Iterator.Ops->FindNextIndex(*Iterator.Set, Iterator.Index);
		Iterator.bCanProceed = Iterator.NextIndex != -1;

		return Iterator.Ops->GetElement(*Iterator.Set, Iterator.Index);
	});

	TSet_.Method("TSetIterator<T> Iterator() const", [](FScriptSet& Set) -> FSetIterator
	{
		auto* Ops = GetSetOperations();

		FSetIterator It;
		It.Set = &Set;
		It.Ops = Ops;
		It.Index = -1;
		It.NextIndex = It.Ops->FindNextIndex(Set, -1);
		It.bCanProceed = It.NextIndex != -1;
		return It;
	});
});

bool ValidateSetOperations(asITypeInfo* TemplateType)
{
	FSetOperations* Ops = (FSetOperations*)TemplateType->GetUserData();
	if (Ops != nullptr)
		return Ops->bValid;
		
	int32 SubTypeId = TemplateType->GetSubTypeId(0);
	auto Type = FAngelscriptTypeUsage::FromTypeId(SubTypeId);

	Ops = new FSetOperations(Type);
	Ops->bValid = Type.CanConstruct() && Type.CanDestruct() && Type.CanCopy() && Type.CanCompare() && Type.CanHashValue();
	TemplateType->SetUserData(Ops);

	return Ops->bValid;
}
