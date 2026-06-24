#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "ClassGenerator/ASClass.h"

#include "Containers/Set.h"
#include "Containers/Map.h"
#include "UObject/UnrealType.h"

#include "StartAngelscriptHeaders.h"
#include "as_context.h"
#include "as_scriptengine.h"
#include "as_scriptfunction.h"
#include "EndAngelscriptHeaders.h"

struct FMapOperations
{
	bool bValid;

	FAngelscriptTypeUsage KeyType;
	FAngelscriptTypeUsage ValueType;

	FScriptMapLayout Layout;

	int32 KeySize;
	int32 KeyAlignment;

	int32 ValueSize;
	int32 ValueAlignment;

	bool bKeyNeedConstruct;
	bool bKeyNeedCopy;
	bool bKeyNeedDestruct;

	bool bValueNeedConstruct;
	bool bValueNeedCopy;
	bool bValueNeedDestruct;

	FMapOperations()
	{
		bValid = false;
	}

	FMapOperations(const FAngelscriptTypeUsage& InKeyType, const FAngelscriptTypeUsage& InValueType)
	{
		KeyType = InKeyType;
		ValueType = InValueType;

		ValueSize = ValueType.GetValueSize();
		ValueAlignment = ValueType.GetValueAlignment();

		KeySize = KeyType.GetValueSize();
		KeyAlignment = KeyType.GetValueAlignment();

		bKeyNeedConstruct = KeyType.NeedConstruct();
		bKeyNeedCopy = KeyType.NeedCopy();
		bKeyNeedDestruct = KeyType.NeedDestruct();

		bValueNeedConstruct = ValueType.NeedConstruct();
		bValueNeedCopy = ValueType.NeedCopy();
		bValueNeedDestruct = ValueType.NeedDestruct();

		Layout = FScriptMap::GetScriptLayout(KeySize, KeyAlignment, ValueSize, ValueAlignment);
	}

	FORCEINLINE void* GetPair(FScriptMap& Map, int32 Index)
	{
		return Map.GetData(Index, Layout);
	}

	FORCEINLINE void* GetKey(FScriptMap& Map, int32 Index)
	{
		return (void*)((SIZE_T)Map.GetData(Index, Layout));
	}

	FORCEINLINE void* GetValue(FScriptMap& Map, int32 Index)
	{
		return (void*)((SIZE_T)Map.GetData(Index, Layout) + (SIZE_T)Layout.ValueOffset);
	}

	FORCEINLINE_DEBUGGABLE int32 FindPairIndex(FScriptMap& Map, void* Key)
	{
		auto GetKeyHash = [this](const void* Ptr) -> uint32
		{
			return KeyType.GetHash(Ptr);
		};

		auto CompareKeys = [this](const void* A, const void* B) -> bool
		{
			return KeyType.IsValueEqual((void*)A, (void*)B);
		};

		return Map.FindPairIndex(Key, Layout, GetKeyHash, CompareKeys);
	}

	FORCEINLINE_DEBUGGABLE int32 AddDefaulted(FScriptMap& Map, void* Key)
	{
		auto GetKeyHash = [this](const void* Ptr) -> uint32
		{
			return KeyType.GetHash(Ptr);
		};

		int32 Index = Map.AddUninitialized(Layout);

		if (bKeyNeedConstruct)
			KeyType.ConstructValue(GetKey(Map, Index));
		if (bValueNeedConstruct)
			ValueType.ConstructValue(GetValue(Map, Index));

		Map.Rehash(Layout, GetKeyHash);

		return Index;
	}

	FORCEINLINE_DEBUGGABLE void Add(FScriptMap& Map, void* Key, void* Value)
	{
		auto GetKeyHash = [this](const void* Ptr) -> uint32
		{
			return KeyType.GetHash(Ptr);
		};

		auto KeyEqualityFn = [this](const void* A, const void* B) -> bool
		{
			return KeyType.IsValueEqual((void*)A, (void*)B);
		};

		auto KeyConstructAndAssignFn = [this, Key](void* Ptr)
		{
			if (bKeyNeedConstruct)
				KeyType.ConstructValue(Ptr);

			if (bKeyNeedCopy)
				KeyType.CopyValue(Key, Ptr);
			else
				FMemory::Memcpy(Ptr, Key, KeySize);
		};

		auto ValueConstructAndAssignFn = [this, Value](void* Ptr)
		{
			if (bValueNeedConstruct)
				ValueType.ConstructValue(Ptr);

			if (bValueNeedCopy)
				ValueType.CopyValue(Value, Ptr);
			else
				FMemory::Memcpy(Ptr, Value, ValueSize);
		};

		auto ValueAssignFn = [this, Value](void* Ptr)
		{
			if (bValueNeedCopy)
				ValueType.CopyValue(Value, Ptr);
			else
				FMemory::Memcpy(Ptr, Value, ValueSize);
		};

		auto DestructKeyFn = [this](void* Ptr)
		{
			if (bKeyNeedDestruct)
				KeyType.DestructValue(Ptr);
		};

		auto DestructValueFn = [this](void* Ptr)
		{
			if (bValueNeedDestruct)
				ValueType.DestructValue(Ptr);
		};

		Map.Add(Key, Value, Layout,
			GetKeyHash,
			KeyEqualityFn,
			KeyConstructAndAssignFn,
			ValueConstructAndAssignFn,
			ValueAssignFn,
			DestructKeyFn,
			DestructValueFn);
	}

	FORCEINLINE_DEBUGGABLE void Empty(FScriptMap& Map, int32 Slack)
	{
		if (bKeyNeedDestruct)
		{
			int32 Count = Map.GetMaxIndex();
			for (int32 i = 0; i < Count; ++i)
			{
				if (Map.IsValidIndex(i))
					KeyType.DestructValue(GetKey(Map, i));
			}
		}

		if (bValueNeedDestruct)
		{
			int32 Count = Map.GetMaxIndex();
			for (int32 i = 0; i < Count; ++i)
			{
				if (Map.IsValidIndex(i))
					ValueType.DestructValue(GetValue(Map, i));
			}
		}

		Map.Empty(Slack, Layout);
	}

	FORCEINLINE_DEBUGGABLE void RemoveAt(FScriptMap& Map, int32 Index)
	{
		if (bKeyNeedDestruct)
			KeyType.DestructValue(GetKey(Map, Index));
		if (bValueNeedDestruct)
			ValueType.DestructValue(GetValue(Map, Index));
		Map.RemoveAt(Index, Layout);
	}

	FORCEINLINE_DEBUGGABLE int32 FindNextIndex(FScriptMap& Map, int32 Index)
	{
		int32 MaxIndex = Map.GetMaxIndex();
		for (int32 NextIndex = Index + 1; NextIndex < MaxIndex; ++NextIndex)
		{
			if (Map.IsValidIndex(NextIndex))
				return NextIndex;
		}
		return -1;
	}
};

struct FAngelscriptMapType : public FAngelscriptType
{
	FString GetAngelscriptTypeName() const override
	{
		return TEXT("TMap");
	}

	virtual bool CanQueryPropertyType() const { return false; }

	bool HasReferences(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Usage.SubTypes.Num() != 2)
			return false;
		return Usage.SubTypes[0].HasReferences() || Usage.SubTypes[1].HasReferences();
	}

	bool RequiresProperty(const FAngelscriptTypeUsage& Usage) const
	{
		return HasReferences(Usage);
	}

	void EmitReferenceInfo(const FAngelscriptTypeUsage& Usage, class UASClass* Class, SIZE_T AtOffset) const override
	{
		// This should never be called, RequiresProperty() ensures that
		// we always GC TMap<>s through UPropertys instead.
		check(false);
	}

	bool CanCreateProperty(const FAngelscriptTypeUsage& Usage) const override
	{
		if (Usage.SubTypes.Num() != 2)
			return false;
		return Usage.SubTypes[0].CanCreateProperty() && Usage.SubTypes[0].CanHashValue()
			&& Usage.SubTypes[1].CanCreateProperty();
	}

	UProperty* CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const override
	{
		auto* MapProp = NewObject<UMapProperty>(Params.Outer, Params.PropertyName, RF_Public);

		{
			FPropertyParams InnerParams = Params;
			InnerParams.Outer = MapProp;
			InnerParams.PropertyName = *(Params.PropertyName.ToString() + TEXT("_Key"));

			MapProp->KeyProp = Usage.SubTypes[0].CreateProperty(InnerParams);
		}

		{
			FPropertyParams InnerParams = Params;
			InnerParams.Outer = MapProp;
			InnerParams.PropertyName = *(Params.PropertyName.ToString() + TEXT("_Value"));

			MapProp->ValueProp = Usage.SubTypes[1].CreateProperty(InnerParams);
		}

		MapProp->MapLayout = FScriptMap::GetScriptLayout(
			Usage.SubTypes[0].GetValueSize(),
			Usage.SubTypes[0].GetValueAlignment(),
			Usage.SubTypes[1].GetValueSize(),
			Usage.SubTypes[1].GetValueAlignment()
		);

		return MapProp;
	}

	bool CanCopy(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() == 2
			&& Usage.SubTypes[0].CanCopy()
			&& Usage.SubTypes[0].CanConstruct()
			&& Usage.SubTypes[0].CanDestruct()
			&& Usage.SubTypes[1].CanCopy()
			&& Usage.SubTypes[1].CanConstruct()
			&& Usage.SubTypes[1].CanDestruct();
	}

	bool NeedCopy(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void CopyValue(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const override
	{
		FScriptMap& Source = *(FScriptMap*)SourcePtr;
		FScriptMap& Destination = *(FScriptMap*)DestinationPtr;

		FMapOperations Ops(Usage.SubTypes[0], Usage.SubTypes[1]);
		Ops.Empty(Destination, Source.Num());
		for (int32 i = 0, Num = Source.GetMaxIndex(); i < Num; ++i)
		{
			if (Source.IsValidIndex(i))
				Ops.Add(Destination, Ops.GetKey(Source, i), Ops.GetValue(Source, i));
		}
	}

	bool CanConstruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() == 2 && Usage.SubTypes[0].CanConstruct() && Usage.SubTypes[1].CanConstruct();
	}
	bool NeedConstruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void ConstructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
	{
		new(DestinationPtr) FScriptMap();
	}

	bool CanDestruct(const FAngelscriptTypeUsage& Usage) const override
	{
		return Usage.SubTypes.Num() == 2 && Usage.SubTypes[0].CanDestruct() && Usage.SubTypes[1].CanDestruct();
	}
	bool NeedDestruct(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void DestructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const override
	{
		FScriptMap& Destination = *(FScriptMap*)DestinationPtr;

		FMapOperations Ops(Usage.SubTypes[0], Usage.SubTypes[1]);
		Ops.Empty(Destination, 0);

		Destination.~FScriptMap();
	}

	int32 GetValueSize(const FAngelscriptTypeUsage& Usage) const override
	{
		return sizeof(FScriptMap);
	}

	int32 GetValueAlignment(const FAngelscriptTypeUsage& Usage) const
	{
		return alignof(FScriptMap);
	}

	bool CanBeArgument(const FAngelscriptTypeUsage& Usage) const override { return true; }
	void SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const override
	{
		FScriptMap* Arg = (FScriptMap*)Data.StackPtr;
		new(Arg) FScriptMap();

		if (Usage.bIsReference)
		{
			FScriptMap& Ref = Stack.StepCompiledInRef<UMapProperty,FScriptMap>(Arg);
			Context->SetArgAddress(ArgumentIndex, &Ref);
		}
		else
		{
			Stack.StepCompiledIn<UMapProperty>(Arg);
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
		if (Usage.SubTypes.Num() != 2)
			return false;

		const FAngelscriptTypeUsage& KeyType = Usage.SubTypes[0];
		const FAngelscriptTypeUsage& ValueType = Usage.SubTypes[1];

		FScriptMap& Map = Usage.ResolvePrimitive<FScriptMap>(Address);

		Value.Usage = Usage;
		Value.Address = Address;
		Value.bHasMembers = true;
		Value.Type = Usage.GetAngelscriptDeclaration();

		int32 Num = Map.Num();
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
		if (Usage.SubTypes.Num() != 2)
			return false;

		const FAngelscriptTypeUsage& KeyType = Usage.SubTypes[0];
		const FAngelscriptTypeUsage& ValueType = Usage.SubTypes[1];

		FScriptMap& Map = Usage.ResolvePrimitive<FScriptMap>(Address);

		FMapOperations Ops(KeyType, ValueType);

		if (Usage.TypeIndex != 0)
		{
			// We're looking inside a key,value pair
			int32 MapIndex = Usage.TypeIndex - 1;
			if (!Map.IsValidIndex(MapIndex))
				return false;

			void* ValuePtr = Ops.GetValue(Map, MapIndex);
			void* KeyPtr = Ops.GetKey(Map, MapIndex);

			FDebuggerValue KeyValue;
			if (KeyType.GetDebuggerValue(KeyPtr, KeyValue))
			{
				KeyValue.Name = TEXT("Key");
				Scope.Values.Add(MoveTemp(KeyValue));
			}

			FDebuggerValue ElemValue;
			if (ValueType.GetDebuggerValue(ValuePtr, ElemValue))
			{
				ElemValue.Name = TEXT("Value");
				Scope.Values.Add(MoveTemp(ElemValue));
			}

			return true;
		}

		for (int32 i = 0, Num = Map.GetMaxIndex(); i < Num; ++i)
		{
			if (!Map.IsValidIndex(i))
				continue;

			void* ValuePtr = Ops.GetValue(Map, i);
			void* KeyPtr = Ops.GetKey(Map, i);

			FDebuggerValue ElemValue;
			if (ValueType.GetDebuggerValue(ValuePtr, ElemValue))
			{
				if (KeyType.GetStringIdentifier(KeyPtr, ElemValue.Name))
				{
					ElemValue.Name = FString::Printf(TEXT("[%s]"), *ElemValue.Name);
					Scope.Values.Add(MoveTemp(ElemValue));
				}
				else
				{
					FDebuggerValue KeyValue;
					if (KeyType.GetDebuggerValue(KeyPtr, KeyValue))
					{
						FDebuggerValue PairValue;
						PairValue.Type = FString::Printf(TEXT("<%s,%s>"), *KeyValue.Type, *ElemValue.Type);
						PairValue.Name = FString::Printf(TEXT("[%d]"), i);
						PairValue.Value = FString::Printf(TEXT("%s: %s"), *KeyValue.Value, *ElemValue.Value);
						PairValue.Address = Address;
						PairValue.Usage = Usage;
						PairValue.Usage.TypeIndex = 1 + i;
						PairValue.bHasMembers = true;

						Scope.Values.Add(MoveTemp(PairValue));
					}
				}
			}
		}

		{
			FDebuggerValue NumValue;
			NumValue.Name = TEXT("Num");
			NumValue.Type = TEXT("int");
			NumValue.Value = LexToString(Map.Num());
			Scope.Values.Add(MoveTemp(NumValue));
		}

		return true;
	}

	bool GetDebuggerMember(const FAngelscriptTypeUsage& Usage, void* Address, const FString& Member, struct FDebuggerValue& Value) const override
	{
		if (Usage.SubTypes.Num() != 2)
			return false;

		const FAngelscriptTypeUsage& KeyType = Usage.SubTypes[0];
		const FAngelscriptTypeUsage& ValueType = Usage.SubTypes[1];

		FScriptMap& Map = Usage.ResolvePrimitive<FScriptMap>(Address);

		FMapOperations Ops(KeyType, ValueType);

		if (Usage.TypeIndex != 0)
		{
			// We're looking inside a key,value pair
			int32 MapIndex = Usage.TypeIndex - 1;
			if (!Map.IsValidIndex(MapIndex))
				return false;

			if (Member == TEXT("Key"))
			{
				void* KeyPtr = Ops.GetKey(Map, MapIndex);
				if (KeyType.GetDebuggerValue(KeyPtr, Value))
				{
					Value.Name = TEXT("Key");
					return true;
				}

				return false;
			}
			else if (Member == TEXT("Value"))
			{
				void* ValuePtr = Ops.GetValue(Map, MapIndex);
				if (ValueType.GetDebuggerValue(ValuePtr, Value))
				{
					Value.Name = TEXT("Value");
					return true;
				}

				return false;
			}
		}
		else
		{
			if (Member == TEXT("Num"))
			{
				Value.Name = TEXT("Num");
				Value.Type = TEXT("int");
				Value.Value = LexToString(Map.Num());
				return true;
			}
			else if (Member.StartsWith(TEXT("[")) && Member.EndsWith(TEXT("]")))
			{
				FString Identifier = Member.Mid(1, Member.Len() - 2);

				int32 Index = -1;

				void* KeyBuffer = (void*)FMemory_Alloca(Ops.KeySize);
				bool bHasKeyBuffer = false;
				if (KeyType.FromStringIdentifier(Identifier, KeyBuffer))
				{
					Index = Ops.FindPairIndex(Map, KeyBuffer);
					bHasKeyBuffer = true;
				}
				else
				{
					LexFromString(Index, *Identifier);
				}

				bool bValidValue = false;
				if (Map.IsValidIndex(Index))
				{
					void* ValuePtr = Ops.GetValue(Map, Index);
					void* KeyPtr = Ops.GetKey(Map, Index);

					FDebuggerValue ElemValue;
					if (ValueType.GetDebuggerValue(ValuePtr, ElemValue))
					{
						if (KeyType.GetStringIdentifier(KeyPtr, ElemValue.Name))
						{
							ElemValue.Name = FString::Printf(TEXT("[%s]"), *ElemValue.Name);
							Value = MoveTemp(ElemValue);

							bValidValue = true;
						}
						else
						{
							FDebuggerValue KeyValue;
							if (KeyType.GetDebuggerValue(KeyPtr, KeyValue))
							{
								Value.Type = FString::Printf(TEXT("<%s,%s>"), *KeyValue.Type, *ElemValue.Type);
								Value.Name = FString::Printf(TEXT("[%d]"), Index);
								Value.Value = FString::Printf(TEXT("%s: %s"), *KeyValue.Value, *ElemValue.Value);
								Value.Address = Address;
								Value.Usage = Usage;
								Value.Usage.TypeIndex = 1 + Index;
								Value.bHasMembers = true;

								bValidValue = true;
							}
						}
					}
				}

				if(bHasKeyBuffer && KeyType.CanDestruct() && KeyType.NeedDestruct())
					KeyType.DestructValue(KeyBuffer);

				return bValidValue;
			}
		}

		return false;
	}

	bool GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const override
	{
		if (Usage.SubTypes.Num() != 2)
			return false;

		FCppForm CppInnerKey;
		if (!Usage.SubTypes[0].GetCppForm(CppInnerKey))
			return false;

		FCppForm CppInnerValue;
		if (!Usage.SubTypes[1].GetCppForm(CppInnerValue))
			return false;

		if (CppInnerKey.CppType.Len() != 0 && CppInnerValue.CppType.Len() != 0)
		{
			OutCppForm.CppType = FString::Printf(TEXT("TMap<%s,%s>"), *CppInnerKey.CppType, *CppInnerValue.CppType);
			OutCppForm.CppHeader = CppInnerKey.CppHeader + TEXT("\n") + CppInnerValue.CppHeader;
		}

		FString KeyGeneric = CppInnerKey.CppGenericType.Len() != 0 ? CppInnerKey.CppGenericType : CppInnerKey.CppType;
		FString ValueGeneric = CppInnerValue.CppGenericType.Len() != 0 ? CppInnerValue.CppGenericType : CppInnerValue.CppType;

		if (KeyGeneric.Len() != 0 && ValueGeneric.Len() != 0)
		{
			OutCppForm.CppGenericType = FString::Printf(TEXT("TMap<%s,%s>"), *KeyGeneric, *ValueGeneric);
		}

		return true;
	}
};

bool ValidateMapOperations(asITypeInfo* TemplateType);

static FORCEINLINE_DEBUGGABLE FMapOperations* GetMapOperations()
{
	asCScriptFunction* Function = (asCScriptFunction*)asGetActiveFunction();
	check(Function != nullptr);
	check(Function->objectType->plainUserData != 0);
	return (FMapOperations*)Function->objectType->plainUserData;
}

FAngelscriptBinds::FBind Bind_TMap(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bTemplate = true;
	Flags.TemplateType = "<K,V>";

	auto TMap_ = FAngelscriptBinds::ValueClass<FScriptMap>("TMap<class K, class V>", Flags);
	TMap_.Constructor("void f(int&in Type)", [](FScriptMap* Address, asITypeInfo* TemplateType)
	{
		ValidateMapOperations(TemplateType);
		new(Address) FScriptMap();
	});

	TMap_.Destructor("void f()", [](FScriptMap& Map)
	{
		auto* Ops = GetMapOperations();
		Ops->Empty(Map, 0);
		Map.~FScriptMap();
	});

	TMap_.TemplateCallback("bool f(int&in Type, bool&out bSkipGC)",
		[](asITypeInfo* TemplateType, bool* bSkipGC) -> bool
	{
		*bSkipGC = true;
		return ValidateMapOperations(TemplateType);
	});
	
	TMap_.Method("V& opIndex(const K&in if_handle_then_const Key)", [](FScriptMap& Map, void* Key) -> void*
	{
		auto* Ops = GetMapOperations();

		int32 Index = Ops->FindPairIndex(Map, Key);
		if (!Map.IsValidIndex(Index))
		{
			FAngelscriptManager::Throw("Could not find key in map for index operator.");
			return nullptr;
		}

		return Ops->GetValue(Map, Index);
	});

	TMap_.Method("const V& opIndex(const K&in if_handle_then_const Key) const", [](FScriptMap& Map, void* Key) -> void*
	{
		auto* Ops = GetMapOperations();

		int32 Index = Ops->FindPairIndex(Map, Key);
		if (!Map.IsValidIndex(Index))
		{
			FAngelscriptManager::Throw("Could not find key in map for index operator.");
			return nullptr;
		}

		return Ops->GetValue(Map, Index);
	});

	TMap_.Method("void Add(const K&in if_handle_then_const Key, const V&in if_handle_then_const Value)", [](FScriptMap& Map, void* Key, void* Value)
	{
		auto* Ops = GetMapOperations();
		Ops->Add(Map, Key, Value);
	});

	TMap_.Method("bool Contains(const K&in if_handle_then_const Key) const", [](FScriptMap& Map, void* Key)
	{
		auto* Ops = GetMapOperations();
		int32 Index = Ops->FindPairIndex(Map, Key);
		return Index != INDEX_NONE;
	});

	TMap_.Method("bool Remove(const K&in if_handle_then_const Key)", [](FScriptMap& Map, void* Key)
	{
		auto* Ops = GetMapOperations();

		int32 Index = Ops->FindPairIndex(Map, Key);
		if (Index == INDEX_NONE)
			return false;

		Ops->RemoveAt(Map, Index);
		return true;
	});

	TMap_.Method("int32 Num() const", [](FScriptMap& Map)
	{
		return Map.Num();
	});

	TMap_.Method("V& FindOrAdd(const K&in if_handle_then_const Key)", [](FScriptMap& Map, void* Key) -> void*
	{
		auto* Ops = GetMapOperations();

		int32 Index = Ops->FindPairIndex(Map, Key);
		if (Index == INDEX_NONE)
		{
			TArray<uint8, TInlineAllocator<64>> TempValue;
			TempValue.SetNumZeroed(Ops->ValueSize + 16);

			void* ValuePtr = Align(TempValue.GetData(), Ops->ValueAlignment);
			if (Ops->bValueNeedConstruct)
				Ops->ValueType.ConstructValue(ValuePtr);

			Ops->Add(Map, Key, ValuePtr);
			Index = Ops->FindPairIndex(Map, Key);

			if (Ops->bValueNeedDestruct)
				Ops->ValueType.DestructValue(ValuePtr);
		}

		return Ops->GetValue(Map, Index);
	});

	TMap_.Method("bool Find(const K&in if_handle_then_const Key, V& OutValue) const", [](FScriptMap& Map, void* Key, void* OutValue) -> bool
	{
		auto* Ops = GetMapOperations();

		int32 Index = Ops->FindPairIndex(Map, Key);
		if (Index == INDEX_NONE)
			return false;

		void* FoundValue = Ops->GetValue(Map, Index);
		if (Ops->bValueNeedCopy)
			Ops->ValueType.CopyValue(FoundValue, OutValue);
		else
			FMemory::Memcpy(OutValue, FoundValue, Ops->ValueSize);
		return true;
	});

	TMap_.Method("TMap<K,V>& opAssign(const TMap<K,V>& Other)",
	[](FScriptMap& Destination, FScriptMap& Source) -> FScriptMap&
	{
		auto* Ops = GetMapOperations();
		Ops->Empty(Destination, Source.Num());

		for (int32 i = 0, Num = Source.GetMaxIndex(); i < Num; ++i)
		{
			if (Source.IsValidIndex(i))
				Ops->Add(Destination, Ops->GetKey(Source, i), Ops->GetValue(Source, i));
		}

		return Destination;
	});

	TMap_.Method("void Empty(int32 Slack = 0)", [](FScriptMap& Map, int32 Slack)
	{
		auto* Ops = GetMapOperations();
		Ops->Empty(Map, Slack);
	});

	TMap_.Method("void Reset()", [](FScriptMap& Map)
	{
		auto* Ops = GetMapOperations();
		Ops->Empty(Map, Map.Num());
	});

	auto MapType = MakeShared<FAngelscriptMapType>();
	FAngelscriptType::Register(MapType);

	FAngelscriptType::RegisterTypeFinder([MapType](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UMapProperty* MapProp = Cast<UMapProperty>(Property);
		if (MapProp == nullptr)
			return false;

		FAngelscriptTypeUsage KeyType = FAngelscriptTypeUsage::FromProperty(MapProp->KeyProp);
		if (!KeyType.IsValid())
			return false;

		FAngelscriptTypeUsage ValueType = FAngelscriptTypeUsage::FromProperty(MapProp->ValueProp);
		if (!ValueType.IsValid())
			return false;

		Usage.Type = MapType;
		Usage.SubTypes.Add(KeyType);
		Usage.SubTypes.Add(ValueType);
		return true;
	});

	struct FMapIterator
	{
		FScriptMap* Map;
		FMapOperations* Ops;

		int32 Index;
		int32 NextIndex;
		bool bCanProceed;

		FMapIterator() {}
		FMapIterator& operator=(const FMapIterator& Other) = default;
	};

	FBindFlags ItFlags;
	ItFlags.bTemplate = true;
	ItFlags.TemplateType = "<K,V>";

	auto TMapIterator_ = FAngelscriptBinds::ValueClass<FMapIterator>("TMapIterator<class K, class V>", ItFlags);
	TMapIterator_.Constructor("void f(int&in Type, const TMapIterator<K,V>& Other)",
	[](FMapIterator& Iterator, asITypeInfo* TemplateType, const FMapIterator& Other)
	{
		Iterator = Other;
	});

	TMapIterator_.Method("TMapIterator<K,V>& opAssign(const TMapIterator<K,V>& Other)",
	[](FMapIterator& Iterator, const FMapIterator& Other)
	{
		Iterator = Other;
		return Iterator;
	});

	TMapIterator_.Property("bool CanProceed", &FMapIterator::bCanProceed);

	TMapIterator_.Method("const K& GetKey() const", [](FMapIterator& Iterator) -> void*
	{
		if (!Iterator.Map->IsValidIndex(Iterator.Index))
		{
			FAngelscriptManager::Throw("Iterator out of bounds.");
			return nullptr;
		}

		return Iterator.Ops->GetKey(*Iterator.Map, Iterator.Index);
	});

	TMapIterator_.Method("V& GetValue()", [](FMapIterator& Iterator) -> void*
	{
		if (!Iterator.Map->IsValidIndex(Iterator.Index))
		{
			FAngelscriptManager::Throw("Iterator out of bounds.");
			return nullptr;
		}

		return Iterator.Ops->GetValue(*Iterator.Map, Iterator.Index);
	});

	TMapIterator_.Method("void SetValue(V& NewValue)", [](FMapIterator& Iterator, void* NewValue)
	{
		if (!Iterator.Map->IsValidIndex(Iterator.Index))
		{
			FAngelscriptManager::Throw("Iterator out of bounds.");
			return;
		}

		void* ValueInMap = Iterator.Ops->GetValue(*Iterator.Map, Iterator.Index);
		if (Iterator.Ops->bValueNeedCopy)
			Iterator.Ops->ValueType.CopyValue(NewValue, ValueInMap);
		else
			FMemory::Memcpy(ValueInMap, NewValue, Iterator.Ops->ValueSize);
	});

	TMapIterator_.Method("TMapIterator<K,V>& Proceed()", [](FMapIterator& Iterator) -> FMapIterator&
	{
		if (Iterator.NextIndex == -1)
		{
			FAngelscriptManager::Throw("Iterator out of bounds.");
			return Iterator;
		}

		Iterator.Index = Iterator.NextIndex;
		Iterator.NextIndex = Iterator.Ops->FindNextIndex(*Iterator.Map, Iterator.Index);

		Iterator.bCanProceed = Iterator.NextIndex != -1;
		return Iterator;
	});

	TMap_.Method("TMapIterator<K,V> Iterator() const", [](FScriptMap& Map) -> FMapIterator
	{
		auto* Ops = GetMapOperations();

		FMapIterator It;
		It.Map = &Map;
		It.Ops = Ops;
		It.Index = -1;
		It.NextIndex = It.Ops->FindNextIndex(Map, -1);
		It.bCanProceed = It.NextIndex != -1;

		return It;
	});
});

bool ValidateMapOperations(asITypeInfo* TemplateType)
{
	FMapOperations* Ops = (FMapOperations*)TemplateType->GetUserData();
	if (Ops != nullptr)
		return Ops->bValid;
		
	int32 KeyTypeId = TemplateType->GetSubTypeId(0);
	int32 ValueTypeId = TemplateType->GetSubTypeId(1);

	auto KeyType = FAngelscriptTypeUsage::FromTypeId(KeyTypeId);
	auto ValueType = FAngelscriptTypeUsage::FromTypeId(ValueTypeId);

	Ops = new FMapOperations(KeyType, ValueType);
	Ops->bValid = KeyType.CanConstruct() && KeyType.CanDestruct() && KeyType.CanCopy() && KeyType.CanCompare() && KeyType.CanHashValue()
		&& ValueType.CanConstruct() && ValueType.CanDestruct() && ValueType.CanCopy();

	TemplateType->SetUserData(Ops);

	return Ops->bValid;
}
