#include "AngelscriptBinds/Bind_TArray.h"

#include "AngelscriptBinds.h"
#include "AngelscriptManager.h"

#include "Helper_Reification.h"

#include "ClassGenerator/ASClass.h"

#include "Containers/ScriptArray.h"
#include "UObject/UnrealType.h"

#include "StartAngelscriptHeaders.h"
#include "as_context.h"
#include "as_scriptengine.h"
#include "as_scriptfunction.h"
#include "EndAngelscriptHeaders.h"

FString FAngelscriptArrayType::GetAngelscriptTypeName() const 
{
	return TEXT("TArray");
}

bool FAngelscriptArrayType::CanQueryPropertyType() const { return false; }

bool FAngelscriptArrayType::HasReferences(const FAngelscriptTypeUsage& Usage) const 
{
	return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].HasReferences();
}

void FAngelscriptArrayType::EmitReferenceInfo(const FAngelscriptTypeUsage& Usage, class UASClass* Class, SIZE_T AtOffset) const 
{
	check(HasReferences(Usage));

	if (Usage.SubTypes[0].Type->IsObjectPointer())
	{
		Class->EmitObjectReference(AtOffset, NAME_None, GCRT_ArrayObject);
	}
	else
	{
		Class->EmitObjectReference(AtOffset, NAME_None, GCRT_ArrayStruct);

		Class->ReferenceTokenStream.EmitStride(Usage.SubTypes[0].Type->GetValueSize(Usage.SubTypes[0]));
		const uint32 SkipIndexIndex = Class->ReferenceTokenStream.EmitSkipIndexPlaceholder();

		Usage.SubTypes[0].EmitReferenceInfo(Class, 0);

		const uint32 SkipIndex = Class->ReferenceTokenStream.EmitReturn();
		Class->ReferenceTokenStream.UpdateSkipIndexPlaceholder(SkipIndexIndex, SkipIndex);
	}
}

bool FAngelscriptArrayType::CanCreateProperty(const FAngelscriptTypeUsage& Usage) const 
{
	if (Usage.SubTypes.Num() != 1)
		return false;
	return Usage.SubTypes[0].CanCreateProperty();
}

UProperty* FAngelscriptArrayType::CreateProperty(const FAngelscriptTypeUsage& Usage, const FPropertyParams& Params) const 
{
	auto* ArrayProp = NewObject<UArrayProperty>(Params.Outer, Params.PropertyName, RF_Public);

	FPropertyParams InnerParams = Params;
	InnerParams.Outer = ArrayProp;
	InnerParams.PropertyName = *(Params.PropertyName.ToString() + TEXT("_Inner"));
	ArrayProp->Inner = Usage.SubTypes[0].CreateProperty(InnerParams);

	return ArrayProp;
}

bool FAngelscriptArrayType::ImplementsProperty(const FAngelscriptTypeUsage& Usage, UProperty* Property) const
{
	if (Usage.SubTypes.Num() != 1)
		return false;

	UArrayProperty* ArrayProp = Cast<UArrayProperty>(Property);
	if (ArrayProp == nullptr)
		return false;

	return Usage.SubTypes[0].ImplementsProperty(ArrayProp->Inner);
}

bool FAngelscriptArrayType::CanCopy(const FAngelscriptTypeUsage& Usage) const 
{
	return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].CanCopy()
		&& Usage.SubTypes[0].CanConstruct() && Usage.SubTypes[0].CanDestruct();
}
bool FAngelscriptArrayType::NeedCopy(const FAngelscriptTypeUsage& Usage) const  { return true; }
void FAngelscriptArrayType::CopyValue(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const 
{
	const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
	FScriptArray& SourceArray = *(FScriptArray*)SourcePtr;
	FScriptArray& DestinationArray = *(FScriptArray*)DestinationPtr;
	int32 ElementSize = Usage.SubTypes[0].GetValueSize();

	int32 SourceNum = SourceArray.Num();
	int32 DestNum = DestinationArray.Num();

	if (!SubType.NeedCopy())
	{
		// Totally POD-typed, so just do a direct copy instead of shenanigans
		if (SourceNum > DestNum)
			DestinationArray.Add(SourceNum - DestNum, ElementSize);
		else if(DestNum > SourceNum)
			DestinationArray.Remove(SourceNum, DestNum - SourceNum, ElementSize);
		FMemory::Memcpy(DestinationArray.GetData(), SourceArray.GetData(), SourceNum * ElementSize);
		return;
	}

	if (SourceNum > DestNum)
	{
		DestinationArray.Add(SourceNum - DestNum, ElementSize);

		if (SubType.NeedConstruct())
		{
			for (int32 i = DestNum; i < SourceNum; ++i)
				SubType.ConstructValue((void*)((SIZE_T)DestinationArray.GetData() + (i * ElementSize)));
		}
	}
	else if (DestNum > SourceNum)
	{
		if (SubType.NeedDestruct())
		{
			for (int32 i = SourceNum; i < DestNum; ++i)
				SubType.DestructValue((void*)((SIZE_T)DestinationArray.GetData() + (i * ElementSize)));
		}

		DestinationArray.Remove(SourceNum, DestNum - SourceNum, ElementSize);
	}

	for (int32 i = 0; i < SourceNum; ++i)
	{
		SubType.CopyValue(
			(void*)((SIZE_T)SourceArray.GetData() + (i * ElementSize)),
			(void*)((SIZE_T)DestinationArray.GetData() + (i * ElementSize)));
	}
}

bool FAngelscriptArrayType::CanConstruct(const FAngelscriptTypeUsage& Usage) const 
{
	return Usage.SubTypes.Num() == 1;
}
bool FAngelscriptArrayType::NeedConstruct(const FAngelscriptTypeUsage& Usage) const  { return true; }
void FAngelscriptArrayType::ConstructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const 
{
	new(DestinationPtr) FScriptArray();
}

bool FAngelscriptArrayType::CanDestruct(const FAngelscriptTypeUsage& Usage) const 
{
	return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].CanDestruct();
}
bool FAngelscriptArrayType::NeedDestruct(const FAngelscriptTypeUsage& Usage) const  { return true; }
void FAngelscriptArrayType::DestructValue(const FAngelscriptTypeUsage& Usage, void* DestinationPtr) const 
{
	const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
	FScriptArray& Array = *(FScriptArray*)DestinationPtr;

	int32 ElementSize = SubType.GetValueSize();
	int32 SourceNum = Array.Num();

	if (SubType.NeedDestruct())
	{
		for (int32 i = 0; i < SourceNum; ++i)
			SubType.DestructValue((void*)((SIZE_T)Array.GetData() + (i * ElementSize)));
	}


	Array.~FScriptArray();
}

int32 FAngelscriptArrayType::GetValueSize(const FAngelscriptTypeUsage& Usage) const 
{
	return sizeof(FScriptArray);
}

int32 FAngelscriptArrayType::GetValueAlignment(const FAngelscriptTypeUsage& Usage) const
{
	return alignof(FScriptArray);
}

bool FAngelscriptArrayType::CanBeArgument(const FAngelscriptTypeUsage& Usage) const  { return true; }
void FAngelscriptArrayType::SetArgument(const FAngelscriptTypeUsage& Usage, int32 ArgumentIndex, class asIScriptContext* Context, struct FFrame& Stack, const FArgData& Data) const 
{
	FScriptArray* Arg = (FScriptArray*)Data.StackPtr;
	new(Arg) FScriptArray();

	if (Usage.bIsReference)
	{
		FScriptArray& Ref = Stack.StepCompiledInRef<UArrayProperty,FScriptArray>(Arg);
		Context->SetArgAddress(ArgumentIndex, &Ref);
	}
	else
	{
		Stack.StepCompiledIn<UArrayProperty>(Arg);
		Context->SetArgObject(ArgumentIndex, Arg);
	}
}

bool FAngelscriptArrayType::CanBeReturned(const FAngelscriptTypeUsage& Usage) const 
{
	return true;
}

void FAngelscriptArrayType::GetReturnValue(const FAngelscriptTypeUsage& Usage, class asIScriptContext* Context, void* Destination) const 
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

bool FAngelscriptArrayType::CanCompare(const FAngelscriptTypeUsage& Usage) const 
{
	return Usage.SubTypes.Num() == 1 && Usage.SubTypes[0].CanCompare();
}

bool FAngelscriptArrayType::IsValueEqual(const FAngelscriptTypeUsage& Usage, void* SourcePtr, void* DestinationPtr) const 
{
	const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
	FScriptArray& SourceArray = *(FScriptArray*)SourcePtr;
	FScriptArray& DestArray = *(FScriptArray*)DestinationPtr;

	check(SubType.CanCompare());

	int32 ElementSize = SubType.GetValueSize();
	int32 SourceNum = SourceArray.Num();
	int32 DestNum = DestArray.Num();

	if (SourceNum != DestNum)
		return false;

	for (int32 i = 0; i < SourceNum; ++i)
	{
		void* SourceValue = (void*)((SIZE_T)SourceArray.GetData() + (i * ElementSize));
		void* DestValue = (void*)((SIZE_T)DestArray.GetData() + (i * ElementSize));

		if (!SubType.IsValueEqual(SourceValue, DestValue))
			return false;
	}

	return true;
}

template<typename T>
struct TNativeDebugArray : FASDebugValue
{
	TArray<T>* Value;

	TNativeDebugArray(SIZE_T Offset)
		: Value((TArray<T>*)(void*)Offset)
	{
	}

	void Instantiate(void* ForObject) override
	{
		Value = (TArray<T>*)((SIZE_T)Value + (SIZE_T)ForObject);
	}
};

struct FGenericDebugArray : FASDebugValue
{
	FScriptArray* Value;
	int32 ElementSize;

	FGenericDebugArray(SIZE_T Offset, int32 InElementSize)
		: Value((FScriptArray*)(void*)Offset)
		, ElementSize(InElementSize)
	{
	}

	void Instantiate(void* ForObject) override
	{
		Value = (FScriptArray*)((SIZE_T)Value + (SIZE_T)ForObject);
	}
};

template<typename T>
struct TNativeDebugArrayPtr : FASDebugValue
{
	TArray<T>** Value;

	TNativeDebugArrayPtr(SIZE_T Offset)
		: Value((TArray<T>**)(void*)Offset)
	{
	}

	void Instantiate(void* ForObject) override
	{
		Value = (TArray<T>**)((SIZE_T)Value + (SIZE_T)ForObject);
	}
};

struct FGenericDebugArrayPtr : FASDebugValue
{
	FScriptArray** Value;
	int32 ElementSize;

	FGenericDebugArrayPtr(SIZE_T Offset, int32 InElementSize)
		: Value((FScriptArray**)(void*)Offset)
		, ElementSize(InElementSize)
	{
	}

	void Instantiate(void* ForObject) override
	{
		Value = (FScriptArray**)((SIZE_T)Value + (SIZE_T)ForObject);
	}
};

FASDebugValue* FAngelscriptArrayType::CreateDebugValue(const FAngelscriptTypeUsage& Usage, FDebugValuePrototype& Values, int32 Offset) const
{
	if (Usage.SubTypes.Num() != 1)
		return nullptr;
	if (Usage.bIsReference)
	{
		return ReifyDebugValueTemplate<TNativeDebugArrayPtr, FGenericDebugArrayPtr>(
			Usage.SubTypes[0].GetReifyType(), Values, Offset,
			Usage.SubTypes[0].GetValueSize());
	}
	else
	{
		return ReifyDebugValueTemplate<TNativeDebugArray, FGenericDebugArray>(
			Usage.SubTypes[0].GetReifyType(), Values, Offset,
			Usage.SubTypes[0].GetValueSize());
	}
}

bool FAngelscriptArrayType::GetDebuggerValue(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerValue& Value) const
{
	if (Usage.SubTypes.Num() != 1)
		return false;

	const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
	FScriptArray& Array = Usage.ResolvePrimitive<FScriptArray>(Address);

	Value.Usage = Usage;
	Value.Address = Address;
	Value.bHasMembers = true;
	Value.Type = Usage.GetAngelscriptDeclaration();

	int32 Num = Array.Num();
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

bool FAngelscriptArrayType::GetDebuggerScope(const FAngelscriptTypeUsage& Usage, void* Address, struct FDebuggerScope& Scope) const
{
	if (Usage.SubTypes.Num() != 1)
		return false;

	const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
	FScriptArray& Array = Usage.ResolvePrimitive<FScriptArray>(Address);

	int32 Num = Array.Num();
	int32 ElementSize = SubType.GetValueSize();

	for (int32 i = 0; i < Num; ++i)
	{
		void* ElemPtr = (void*)((SIZE_T)Array.GetData() + (i * ElementSize));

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
		NumValue.Value = LexToString(Array.Num());
		Scope.Values.Add(MoveTemp(NumValue));
	}

	return true;
}

bool FAngelscriptArrayType::GetDebuggerMember(const FAngelscriptTypeUsage& Usage, void* Address, const FString& Member, struct FDebuggerValue& Value) const
{
	if (Usage.SubTypes.Num() != 1)
		return false;

	const FAngelscriptTypeUsage& SubType = Usage.SubTypes[0];
	FScriptArray& Array = Usage.ResolvePrimitive<FScriptArray>(Address);

	if (Member.StartsWith(TEXT("[")) && Member.EndsWith(TEXT("]")))
	{
		int32 Index = -1;
		LexFromString(Index, *Member.Mid(1, Member.Len() - 2));

		if (!Array.IsValidIndex(Index))
			return false;

		int32 ElementSize = SubType.GetValueSize();
		void* ElemPtr = (void*)((SIZE_T)Array.GetData() + (Index * ElementSize));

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
		Value.Value = LexToString(Array.Num());
		return true;
	}

	return true;
}

bool FAngelscriptArrayType::GetCppForm(const FAngelscriptTypeUsage& Usage, FCppForm& OutCppForm) const
{
	if (Usage.SubTypes.Num() != 1)
		return false;

	FCppForm CppInner;
	if (!Usage.SubTypes[0].GetCppForm(CppInner))
		return false;

	if (CppInner.CppType.Len() != 0)
	{
		OutCppForm.CppType = FString::Printf(TEXT("TArray<%s>"), *CppInner.CppType);
		OutCppForm.CppHeader = CppInner.CppHeader;
	}

	if (CppInner.CppGenericType.Len() != 0)
	{
		OutCppForm.CppGenericType = FString::Printf(TEXT("TArray<%s>"), *CppInner.CppGenericType);
	}

	return true;
}

static FORCEINLINE_DEBUGGABLE FArrayOperations* GetOperations()
{
	asCScriptFunction* Function = (asCScriptFunction*)asGetActiveFunction();
	check(Function != nullptr);
	check(Function->objectType->plainUserData != 0);
	return (FArrayOperations*)Function->objectType->plainUserData;
}

FArrayOperations* GetArrayOperations()
{
	return GetOperations();
}

template<int Size>
struct FScriptArraySorter
{
	struct FElement
	{
		uint8 Data[Size];
	};

	bool bDescendingOrder = false;
	FArrayOperations* Ops;

	FScriptArraySorter(FArrayOperations* InOps, bool InDescendingOrder)
		: bDescendingOrder(InDescendingOrder)
		, Ops(InOps)
	{
	}

	bool operator()(const FElement& A, const FElement& B) const
	{
		int32 Order = Ops->Type.CompareOrder((void*)&A, (void*)&B);
		return bDescendingOrder ? Order > 0 : Order < 0;
	}

	static void Sort(FArrayOperations* Ops, FScriptArray& Arr, bool bDescendingOrder)
	{
		TArrayRange<FElement> ArrayRange( (FElement*)Ops->Get(Arr, 0), Arr.Num() );
		Algo::Sort(ArrayRange, FScriptArraySorter<Size>(Ops, bDescendingOrder));
	}
};

FAngelscriptBinds::FBind Bind_TArray(FAngelscriptBinds::EOrder::Early, []
{
	FBindFlags Flags;
	Flags.bTemplate = true;
	Flags.TemplateType = "<T>";

	auto TArray_ = FAngelscriptBinds::ValueClass<FScriptArray>("TArray<class T>", Flags);
	TArray_.Constructor("void f(int&in Type)", [](FScriptArray* Address, asITypeInfo* TemplateType)
	{
		ValidateArrayOperations(TemplateType);
		new(Address) FScriptArray();
	});

	TArray_.Destructor("void f()", [](FScriptArray& Arr)
	{
		// Sometimes destructors get called directly, outside of a script context
		auto* Ops = GetOperations();

		if (Ops->bNeedDestruct)
		{
			for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
				Ops->Type.DestructValue(Ops->Get(Arr, i));
		}
		Arr.~FScriptArray();
	});

	TArray_.TemplateCallback("bool f(int&in Type, bool&out bSkipGC)",
	[](asITypeInfo* TemplateType, bool* bSkipGC) -> bool
	{
		*bSkipGC = true;
		return ValidateArrayOperations(TemplateType) != nullptr;
	});

	TArray_.Method("T& opIndex(int Index)", [](FScriptArray& Arr, int32 Index) -> void*
	{
		auto* Ops = GetOperations();
		if (!Arr.IsValidIndex(Index))
		{
			FAngelscriptManager::Throw("Array index out of bounds.");
			return nullptr;
		}
		else
		{
			return Ops->Get(Arr, Index);
		}
	});
	SCRIPT_NATIVE_TARRAY_INDEX(TArray_);

	TArray_.Method("const T& opIndex(int Index) const", [](FScriptArray& Arr, int32 Index) -> void*
	{
		auto* Ops = GetOperations();
		if (!Arr.IsValidIndex(Index))
		{
			FAngelscriptManager::Throw("Array index out of bounds.");
			return nullptr;
		}
		else
		{
			return Ops->Get(Arr, Index);
		}
	});
	SCRIPT_NATIVE_TARRAY_INDEX(TArray_);

	TArray_.Method("TArray<T>& opAssign(const TArray<T>& Other)", [](FScriptArray& DestinationArray, FScriptArray& SourceArray) -> FScriptArray&
	{
		auto* Ops = GetOperations();

		int32 ElementSize = Ops->NumBytesPerElement;
		int32 SourceNum = SourceArray.Num();
		int32 DestNum = DestinationArray.Num();
		if (!Ops->bNeedCopy)
		{
			// Totally POD-typed, so just do a direct copy instead of shenanigans
			if (SourceNum > DestNum)
				DestinationArray.Add(SourceNum - DestNum, ElementSize);
			else if(DestNum > SourceNum)
				DestinationArray.Remove(SourceNum, DestNum - SourceNum, ElementSize);
			FMemory::Memcpy(DestinationArray.GetData(), SourceArray.GetData(), SourceNum * ElementSize);
			return DestinationArray;
		}

		if (SourceNum > DestNum)
		{
			DestinationArray.Add(SourceNum - DestNum, ElementSize);

			if (Ops->bNeedConstruct)
			{
				for (int32 i = DestNum; i < SourceNum; ++i)
					Ops->Type.ConstructValue((void*)((SIZE_T)DestinationArray.GetData() + (i * ElementSize)));
			}
		}
		else if (DestNum > SourceNum)
		{
			if (Ops->bNeedDestruct)
			{
				for (int32 i = SourceNum; i < DestNum; ++i)
					Ops->Type.DestructValue((void*)((SIZE_T)DestinationArray.GetData() + (i * ElementSize)));
			}

			DestinationArray.Remove(SourceNum, DestNum - SourceNum, ElementSize);
		}

		for (int32 i = 0; i < SourceNum; ++i)
		{
			Ops->Type.CopyValue(
				(void*)((SIZE_T)SourceArray.GetData() + (i * ElementSize)),
				(void*)((SIZE_T)DestinationArray.GetData() + (i * ElementSize)));
		}

		return DestinationArray;
	});

	TArray_.Method("void Add(const T&in if_handle_then_const Value)", [](FScriptArray& Arr, void* Value)
	{
		auto* Ops = GetOperations();

		int32 AddIndex = Arr.Add(1, Ops->NumBytesPerElement);
		void* DestinationAddr = Ops->Get(Arr, AddIndex);
		if (Ops->bNeedConstruct)
			Ops->Type.ConstructValue(DestinationAddr);

		if (Ops->bNeedCopy)
			Ops->Type.CopyValue(Value, DestinationAddr);
		else
			FMemory::Memcpy(DestinationAddr, Value, Ops->NumBytesPerElement);
	});

	TArray_.Method("void Append(const TArray<T>& Other)", [](FScriptArray& DestinationArray, FScriptArray& SourceArray)
	{
		auto* Ops = GetOperations();

		int32 ElementSize = Ops->NumBytesPerElement;
		int32 SourceNum = SourceArray.Num();
		int32 DestNum = DestinationArray.Num();

		DestinationArray.Add(SourceNum, ElementSize);

		if (!Ops->bNeedCopy)
		{
			// Totally POD-typed, so just do a direct copy instead of shenanigans
			FMemory::Memcpy(Ops->Get(DestinationArray, DestNum), SourceArray.GetData(), SourceNum * ElementSize);
		}
		else
		{
			for (int32 i = 0; i < SourceNum; ++i)
			{
				Ops->Type.CopyValue(
					Ops->Get(SourceArray, i),
					Ops->Get(DestinationArray, DestNum + i));
			}
		}
	});

	TArray_.Method("void Shuffle()", [](FScriptArray& Array)
	{
		auto* Ops = GetOperations();

		int32 ElementSize = Ops->NumBytesPerElement;
		int32 ArrayNum = Array.Num();

		int32 LastIndex = ArrayNum - 1;
		for (int32 i = 0; i <= LastIndex; ++i)
		{
			int32 Index = FMath::RandRange(i, LastIndex);
			if (i != Index)
			{
				FMemory::Memswap(
					Ops->Get(Array, i),
					Ops->Get(Array, Index),
					ElementSize
				);
			}
		}
	});

	TArray_.Method("void Swap(int32 FirstIndexToSwap, int32 SecondIndexToSwap)", [](FScriptArray& Arr, int32 FirstIndexToSwap, int32 SecondIndexToSwap)
	{
		check((FirstIndexToSwap >= 0) && (SecondIndexToSwap >= 0));
		check((Arr.Num() > FirstIndexToSwap) && (Arr.Num() > SecondIndexToSwap));
		Arr.SwapMemory(FirstIndexToSwap, SecondIndexToSwap, GetOperations()->NumBytesPerElement);
	});

	TArray_.Method("void SwapMemory(int32 FirstIndexToSwap, int32 SecondIndexToSwap)", [](FScriptArray& Arr, int32 FirstIndexToSwap, int32 SecondIndexToSwap)
	{
		Arr.SwapMemory(FirstIndexToSwap, SecondIndexToSwap, GetOperations()->NumBytesPerElement);
	});

	TArray_.Method("bool IsValidIndex(int32 Index) const", [](FScriptArray& Arr, int32 Index)
	{
		return Arr.IsValidIndex(Index);
	});

	TArray_.Method("const T& Last(int32 IndexFromEnd = 0) const", [](FScriptArray& Arr, int32 IndexFromEnd) -> void*
	{
		if (!Arr.IsValidIndex(Arr.Num() - IndexFromEnd - 1))
		{
			FAngelscriptManager::Throw("Array index out of bounds.");
			return nullptr;
		}
		else 
		{
			auto* Ops = GetOperations();
			return Ops->Get(Arr, Arr.Num() - IndexFromEnd - 1);
		}
	});

	TArray_.Method("void Insert(const T&in if_handle_then_const Value, int32 Index = 0)", [](FScriptArray& Arr, void* Value, int32 Index)
	{
		if (Index > Arr.Num() || Index < 0)
		{
			FAngelscriptManager::Throw("Array index out of bounds. Need to insert between 0 and ArraySize");
			return;
		}

		auto* Ops = GetOperations();
		const int32 ElementSize = Ops->NumBytesPerElement;
		Arr.Insert(Index, 1, ElementSize);


		void* DestinationAddr = Ops->Get(Arr, Index);
		if (Ops->bNeedConstruct)
			Ops->Type.ConstructValue(DestinationAddr);

		if (Ops->bNeedCopy)
			Ops->Type.CopyValue(Value, DestinationAddr);
		else
			FMemory::Memcpy(DestinationAddr, Value, Ops->NumBytesPerElement);	
	});
	
	TArray_.Method("bool AddUnique(const T&in if_handle_then_const Value)", [](FScriptArray& Arr, void* Value) -> bool
	{
		auto* Ops = GetOperations();
		if (Ops->Type.CanCompare())
		{
			for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
			{
				if (Ops->Type.IsValueEqual(Ops->Get(Arr, i), Value))
					return true;
			}
		}

		int32 AddIndex = Arr.Add(1, Ops->NumBytesPerElement);
		void* DestinationAddr = Ops->Get(Arr, AddIndex);
		if (Ops->bNeedConstruct)
			Ops->Type.ConstructValue(DestinationAddr);

		if (Ops->bNeedCopy)
			Ops->Type.CopyValue(Value, DestinationAddr);
		else
			FMemory::Memcpy(DestinationAddr, Value, Ops->NumBytesPerElement);

		return false;
	});

	TArray_.Method("void Empty(int32 ReservedSize = 0)", [](FScriptArray& Arr, int32 ReservedSize)
	{
		auto* Ops = GetOperations();
		if (Ops->bNeedDestruct)
		{
			for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
				Ops->Type.DestructValue(Ops->Get(Arr, i));
		}
		Arr.Empty(ReservedSize, Ops->NumBytesPerElement);
	});

	TArray_.Method("void Reset(int32 ReservedSize = 0)", [](FScriptArray& Arr, int32 ReservedSize)
	{
		auto* Ops = GetOperations();
		if (Ops->bNeedDestruct)
		{
			for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
				Ops->Type.DestructValue(Ops->Get(Arr, i));
		}
		Arr.Empty(FMath::Max(Arr.GetSlack() + Arr.Num(), ReservedSize), Ops->NumBytesPerElement);
	});

	TArray_.Method("void Reserve(int32 ReservedSize = 0)", [](FScriptArray& Arr, int32 ReservedSize)
	{
		if (Arr.Num() > ReservedSize)
			ReservedSize = Arr.Num();

		auto* Ops = GetOperations();
		Arr.ResizeTo(ReservedSize, Ops->NumBytesPerElement);
	});

	TArray_.Method("void SetNum(int32 NewNum = 0)", [](FScriptArray& Arr, int32 NewNum)
	{
		auto* Ops = GetOperations();

		// Destruct values we no longer have
		if (Ops->bNeedDestruct && NewNum < Arr.Num())
		{
			for (int32 i = NewNum, Num = Arr.Num(); i < Num; ++i)
				Ops->Type.DestructValue(Ops->Get(Arr, i));
		}

		int32 PrevNum = Arr.Num();
		Arr.ResizeTo(NewNum, Ops->NumBytesPerElement);
		Arr.ArrayNum = NewNum;

		// Default construct values we added
		if (Ops->bNeedConstruct && NewNum > PrevNum)
		{
			for (int32 i = PrevNum; i < NewNum; ++i)
				Ops->Type.ConstructValue(Ops->Get(Arr, i));
		}
	});

	TArray_.Method("void SetNumZeroed(int32 NewNum = 0)", [](FScriptArray& Arr, int32 NewNum)
	{
		auto* Ops = GetOperations();

		if (Ops->bNeedDestruct || Ops->bNeedConstruct)
		{
			FAngelscriptManager::Throw("SetNumZeroed is not valid for arrays of non-primitive types.");
			return;
		}

		int32 PrevNum = Arr.Num();
		Arr.ResizeTo(NewNum, Ops->NumBytesPerElement);
		Arr.ArrayNum = NewNum;

		if(NewNum > PrevNum)
			FMemory::Memzero(Ops->Get(Arr, PrevNum), (NewNum - PrevNum) * Ops->NumBytesPerElement);
	});

	TArray_.Method("int32 FindIndex(const T&in if_handle_then_const Value) const", [](FScriptArray& Arr, void* Value)
	{
		auto* Ops = GetOperations();
		if (!Ops->Type.CanCompare())
			return -1;

		for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
		{
			if (Ops->Type.IsValueEqual(Ops->Get(Arr, i), Value))
				return i;
		}
		return -1;
	});

	TArray_.Method("bool Contains(const T&in if_handle_then_const Value) const", [](FScriptArray& Arr, void* Value)
	{
		auto* Ops = GetOperations();
		if (!Ops->Type.CanCompare())
			return false;

		for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
		{
			if (Ops->Type.IsValueEqual(Ops->Get(Arr, i), Value))
				return true;
		}
		return false;
	});

	TArray_.Method("bool Remove(const T&in if_handle_then_const Value) const", [](FScriptArray& Arr, void* Value)
	{
		auto* Ops = GetOperations();
		if (!Ops->Type.CanCompare())
			return false;

		for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
		{
			if (Ops->Type.IsValueEqual(Ops->Get(Arr, i), Value))
			{
				Ops->Type.DestructValue(Ops->Get(Arr, i));
				Arr.Remove(i, 1, Ops->NumBytesPerElement);
				return true;
			}
		}
		return false;
	});

	TArray_.Method("bool RemoveSwap(const T&in if_handle_then_const Value) const", [](FScriptArray& Arr, void* Value)
	{
		auto* Ops = GetOperations();
		if (!Ops->Type.CanCompare())
			return false;

		for (int32 i = 0, Num = Arr.Num(); i < Num; ++i)
		{
			if (Ops->Type.IsValueEqual(Ops->Get(Arr, i), Value))
			{
				Ops->Type.DestructValue(Ops->Get(Arr, i));

				int32 SwapWith = Arr.Num() - 1;
				if (SwapWith != i)
					FMemory::Memcpy(Ops->Get(Arr, i), Ops->Get(Arr, SwapWith), Ops->NumBytesPerElement);
				Arr.Remove(SwapWith, 1, Ops->NumBytesPerElement);
				return true;
			}
		}
		return false;
	});

	TArray_.Method("void RemoveAt(int32 Index)", [](FScriptArray& Arr, int32 Index)
	{
		auto* Ops = GetOperations();
		if (!Arr.IsValidIndex(Index))
		{
			FAngelscriptManager::Throw("Array index out of bounds.");
			return;
		}

		if (Ops->bNeedDestruct)
		{
			Ops->Type.DestructValue(Ops->Get(Arr, Index));
		}

		Arr.Remove(Index, 1, Ops->NumBytesPerElement);
	});

	TArray_.Method("void RemoveAtSwap(int32 Index)", [](FScriptArray& Arr, int32 Index)
	{
		auto* Ops = GetOperations();
		if (!Arr.IsValidIndex(Index))
		{
			FAngelscriptManager::Throw("Array index out of bounds.");
			return;
		}

		if (Ops->bNeedDestruct)
		{
			Ops->Type.DestructValue(Ops->Get(Arr, Index));
		}

		int32 SwapWith = Arr.Num() - 1;
		if (SwapWith != Index)
			FMemory::Memcpy(Ops->Get(Arr, Index), Ops->Get(Arr, SwapWith), Ops->NumBytesPerElement);
		Arr.Remove(SwapWith, 1, Ops->NumBytesPerElement);
	});

	TArray_.Method("void Sort(bool bDescendingOrder = false)",
	[](FScriptArray& Arr, bool bDescendingOrder)
	{
		auto* Ops = GetOperations();
		if (!Ops->Type.IsOrdered())
		{
			FAngelscriptManager::Throw("Array element type is not sortable.");
			return;
		}

		int32 Size = Ops->NumBytesPerElement;
		if (Size == 1)
			FScriptArraySorter<1>::Sort(Ops, Arr, bDescendingOrder);
		else if (Size == 2)
			FScriptArraySorter<2>::Sort(Ops, Arr, bDescendingOrder);
		else if (Size == 4)
			FScriptArraySorter<4>::Sort(Ops, Arr, bDescendingOrder);
		else if (Size == 8)
			FScriptArraySorter<8>::Sort(Ops, Arr, bDescendingOrder);
		else if (Size == 12)
			FScriptArraySorter<12>::Sort(Ops, Arr, bDescendingOrder);
		else if (Size == 16)
			FScriptArraySorter<16>::Sort(Ops, Arr, bDescendingOrder);
		else
			FAngelscriptManager::Throw("Array element type is not sortable.");
	});

	TArray_.Method("int Num() const", [](FScriptArray& Arr) -> int32
	{
		return Arr.Num();
	});
	SCRIPT_NATIVE_TARRAY_NUM(TArray_);

	auto ArrayType = MakeShared<FAngelscriptArrayType>();
	FAngelscriptType::Register(ArrayType);
	FAngelscriptType::RegisterTypeFinder([ArrayType](UProperty* Property, FAngelscriptTypeUsage& Usage) -> bool
	{
		UArrayProperty* ArrayProp = Cast<UArrayProperty>(Property);
		if (ArrayProp == nullptr)
			return false;

		FAngelscriptTypeUsage InnerUsage = FAngelscriptTypeUsage::FromProperty(ArrayProp->Inner);
		if (!InnerUsage.IsValid())
			return false;

		Usage.Type = ArrayType;
		Usage.SubTypes.Add(InnerUsage);
		return true;
	});

	FBindFlags ItFlags;
	ItFlags.bTemplate = true;
	ItFlags.TemplateType = "<T>";

	auto TArrayIterator_ = FAngelscriptBinds::ValueClass<FArrayIterator>("TArrayIterator<class T>", ItFlags);
	TArrayIterator_.Constructor("void f(int&in Type, TArray<T>& Array)", [](FArrayIterator& Iterator, asITypeInfo* TemplateType, FScriptArray& Array)
	{
		void* UserData = TemplateType->GetUserData();
		if (UserData == nullptr)
		{
			int32 SubTypeId = TemplateType->GetSubTypeId(0);
			auto Type = FAngelscriptTypeUsage::FromTypeId(SubTypeId);

			UserData = (void*)(SIZE_T)Type.GetValueSize();
			TemplateType->SetUserData(UserData);
		}

		Iterator.Array = &Array;
		Iterator.Stride = (int32)(SIZE_T)UserData;
		Iterator.Index = 0;
		Iterator.bCanProceed = Array.Num() > 0;
	});

	TArrayIterator_.Constructor("void f(int&in Type, const TArrayIterator<T>& Other)",
	[](FArrayIterator& Iterator, asITypeInfo* TemplateType, const FArrayIterator& Other)
	{
		Iterator = Other;
	});

	TArrayIterator_.Method("TArrayIterator<T>& opAssign(const TArrayIterator<T>& Other)",
	[](FArrayIterator& Iterator, const FArrayIterator& Other)
	{
		Iterator = Other;
		return Iterator;
	});

	TArrayIterator_.Property("bool CanProceed", &FArrayIterator::bCanProceed);

	TArrayIterator_.Method("T& Proceed()", [](FArrayIterator& Iterator) -> void*
	{
		int32 Num = Iterator.Array->Num();
		if (Iterator.Index >= Num)
		{
			FAngelscriptManager::Throw("Iterator out of bounds.");
			return nullptr;
		}

		int32 RetIndex = Iterator.Index;
		Iterator.Index += 1;
		Iterator.bCanProceed = Iterator.Index < Num;

		return (void*)((SIZE_T)Iterator.Array->GetData() + ((SIZE_T)Iterator.Stride * RetIndex));
	});
	SCRIPT_NATIVE_TARRAY_ITERATOR_PROCEED(TArrayIterator_);

	TArray_.Method("TArrayIterator<T> Iterator() const", [](FScriptArray& Array) -> FArrayIterator
	{
		auto* Ops = GetOperations();

		FArrayIterator It;
		It.Array = &Array;
		It.Stride = Ops->NumBytesPerElement;
		It.Index = 0;
		It.bCanProceed = Array.Num() > 0;
		return It;
	});
});

FArrayOperations* ValidateArrayOperations(asITypeInfo* TemplateType)
{
	FArrayOperations* Ops = (FArrayOperations*)TemplateType->GetUserData();
	if (Ops != nullptr)
	{
		return Ops->bValid ? Ops : nullptr;
	}
		
	Ops = new FArrayOperations();
	TemplateType->SetUserData(Ops);

	int32 SubTypeId = TemplateType->GetSubTypeId(0);
	auto Type = FAngelscriptTypeUsage::FromTypeId(SubTypeId);
	if (Type.IsValid())
	{
		if (Type.CanConstruct() && Type.CanDestruct() && Type.CanCopy())
		{
			Ops->bValid = true;
			Ops->NumBytesPerElement = Type.GetValueSize();
			Ops->Type = Type;
			Ops->bNeedConstruct = Type.NeedConstruct();
			Ops->bNeedDestruct = Type.NeedDestruct();
			Ops->bNeedCopy = Type.NeedCopy();
		}
	}

	return Ops->bValid ? Ops : nullptr;
}
