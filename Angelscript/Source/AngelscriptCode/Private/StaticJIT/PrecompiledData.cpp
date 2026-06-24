#include "PreCompiledData.h"

#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"

#include "AngelscriptManager.h"

#include "StartAngelscriptHeaders.h"
#include "as_scriptfunction.h"
#include "as_objecttype.h"
#include "as_module.h"
#include "as_scriptengine.h"
#include "as_callfunc.h"
#include "EndAngelscriptHeaders.h"

FMemStackBase GScriptPreallocatedMemStack;

struct FAppliedFunctionSignature
{
	asCString funcName;
	asCDataType returnType;
	asCArray<asCDataType> params;
	asCArray<asETypeModifiers> inOutFlags;
	asCArray<asCString*> defaultArgs;
	asSNameSpace* ns = nullptr;
};

void FAngelscriptPrecompiledDataType::InitFrom(FAngelscriptPrecompiledData& Context, asCDataType& DataType)
{
	bIsReference = DataType.IsReference();
	bIsObjectConst = DataType.IsObjectConst();
	bIsConstHandle = DataType.IsReadOnly();
	bIsObjectHandle = DataType.IsObjectHandle();
	bIsAuto = DataType.IsAuto();
	bIfHandleThenConst = DataType.HasIfHandleThenConst();
	TokenType = (int32)DataType.GetTokenType();
	TypeInfo = Context.ReferenceTypeInfo(DataType.GetTypeInfo());
}

void FAngelscriptPrecompiledDataType::Create(FAngelscriptPrecompiledData& Context, class asCDataType& DataType) const
{
	if (bIsAuto)
	{
		DataType = asCDataType::CreateAuto(bIsObjectConst);
		if (bIsObjectHandle)
		{
			DataType.MakeHandle(true);
			DataType.MakeReadOnly(bIsConstHandle);
		}
		if (bIsReference)
			DataType.MakeReference(true);
	}
	else if (!TypeInfo.IsNull())
	{
		if (bIsObjectHandle)
		{
			DataType = asCDataType::CreateObjectHandle(Context.GetTypeInfo(TypeInfo), bIsConstHandle);
			DataType.MakeHandleToConst(bIsObjectConst);
		}
		else
		{
			DataType = asCDataType::CreateType(Context.GetTypeInfo(TypeInfo), bIsObjectConst);
		}

		if (bIsReference)
			DataType.MakeReference(true);
		if (bIfHandleThenConst)
			DataType.SetIfHandleThenConst(true);
	}
	else
	{
		DataType = asCDataType::CreatePrimitive((eTokenType)TokenType, bIsObjectConst);
		if (bIsReference)
			DataType.MakeReference(true);
	}
}

struct FAngelscriptBytecodeReferencer
{
	FAngelscriptPrecompiledData& Context;
	bool bWriting;
	TArray<asCGlobalProperty*, TInlineAllocator<8>> ReferencedProperties;

	FAngelscriptBytecodeReferencer(FAngelscriptPrecompiledData& InContext, bool bIsWriting)
		: Context(InContext)
		, bWriting(bIsWriting)
	{
	}

	void ProcessGlobalPtr(asPWORD& GPtr)
	{
		if (bWriting)
		{
			auto Ref = Context.ReferenceGlobalVariable((void*)GPtr);
			check(Ref.OldReference == (int64)GPtr);
		}
		else
		{
			asCGlobalProperty* Property = nullptr;
			GPtr = (asPWORD)Context.GetGlobalVariable(FAngelscriptPrecompiledReference{ (int64)GPtr }, &Property);

			if (Property != nullptr && !ReferencedProperties.Contains(Property))
			{
				Property->AddRef();
				ReferencedProperties.Add(Property);
			}
		}
	}

	void ProcessFunctionId(int& Id)
	{
		if (bWriting)
		{
			auto Ref = Context.ReferenceFunctionId(Id);
			check(Ref.OldReference == (int64)Id);
		}
		else
		{
			Id = Context.GetFunctionId(FAngelscriptPrecompiledReference{ (int64)Id }, true);
		}
	}

	void ProcessFunctionPtr(asPWORD& Function)
	{
		if (bWriting)
		{
			auto Ref = Context.ReferenceFunction((asCScriptFunction*)Function);
			check(Ref.OldReference == (int64)Function);
		}
		else
		{
			Function = (asPWORD)Context.GetFunction(FAngelscriptPrecompiledReference{ (int64)Function }, true);
		}
	}

	void ProcessTypeInfo(asPWORD& TypeInfo)
	{
		if (bWriting)
		{
			auto Ref = Context.ReferenceTypeInfo((asITypeInfo*)TypeInfo);
			check(Ref.OldReference == (int64)TypeInfo);
		}
		else
		{
			TypeInfo = (asPWORD)Context.GetTypeInfo(FAngelscriptPrecompiledReference{ (int64)TypeInfo }, true);
		}
	}

	void ProcessTypeId(int& Id)
	{
		if (bWriting)
		{
			auto Ref = Context.ReferenceTypeId(Id);
			check(Ref.OldReference == (int64)Id);
		}
		else
		{
			Id = Context.GetTypeId(FAngelscriptPrecompiledReference{ (int64)Id }, true);
		}
	}

	void Process(asDWORD* bc, int32 SizeDWords)
	{
		asDWORD* bc_End = bc + SizeDWords;
		while (bc < bc_End)
		{
			asEBCInstr Instr = (asEBCInstr)*(asBYTE*)bc;

			// Check which references to process in the bytecode
			switch (Instr)
			{
			case asBC_PshGPtr:
			case asBC_PshG4:
			case asBC_LdGRdR4:
			case asBC_CpyVtoG4:
			case asBC_CpyGtoV4:
			case asBC_LDG:
			case asBC_PGA:
			case asBC_SetG4:
				ProcessGlobalPtr(asBC_PTRARG(bc));
			break;
			case asBC_CALL:
			case asBC_CALLBND:
			case asBC_CALLINTF:
				ProcessFunctionId(asBC_INTARG(bc));
			break;
			case asBC_CopyScript:
			case asBC_FinConstruct:
			case asBC_FREE:
			case asBC_DestructScript:
			case asBC_REFCPY:
			case asBC_RefCpyV:
			case asBC_OBJTYPE:
				ProcessTypeInfo(asBC_PTRARG(bc));
			break;
			case asBC_STR:
				check(false);
			break;
			case asBC_CALLSYS:
			case asBC_FuncPtr:
			case asBC_Thiscall1:
				ProcessFunctionPtr(asBC_PTRARG(bc));
			break;
			case asBC_ALLOC:
				ProcessTypeInfo(asBC_PTRARG(bc));
				ProcessFunctionId(asBC_INTARG(bc + AS_PTR_SIZE));
			break;
			case asBC_TYPEID:
			case asBC_Cast:
				ProcessTypeId(asBC_INTARG(bc));
			break;
			case asBC_JitEntry:
				// Clear JIT entry pointers when loading bytecode
				if (!bWriting)
					asBC_PTRARG(bc) = (asPWORD)nullptr;
			break;
			case asBC_SetListType:
				ProcessTypeId(asBC_INTARG(bc+1));
			break;
			}

			// Advance bytecode pointer
			int32 InstrSize = asBCTypeSize[asBCInfo[Instr].type];
			bc += InstrSize;
		}
	}
};

void FAngelscriptPrecompiledFunction::InitFrom(FAngelscriptPrecompiledData& Context, asCModule* Module, asCScriptFunction* Function)
{
	Guid = Context.CreateFunctionGuid(Function);
	FunctionName = Function->GetName();
	Namespace = Function->GetNamespace();

	ReturnType.InitFrom(Context, Function->returnType);

	int32 ParamCount = Function->parameterTypes.GetLength();

	ParameterTypes.SetNum(ParamCount);
	ParameterNames.SetNum(ParamCount);
	ParameterFlags.SetNum(ParamCount);
	ParameterDefaultArgs.SetNum(ParamCount);

	for (int32 i = 0; i < ParamCount; ++i)
	{
		ParameterTypes[i].InitFrom(Context, Function->parameterTypes[i]);
		ParameterNames[i] = Function->parameterNames[i].AddressOf();
		ParameterFlags[i] = (int32)Function->inOutFlags[i];

		if (Function->defaultArgs[i] != nullptr)
			ParameterDefaultArgs[i] = Function->defaultArgs[i]->AddressOf();
		else
			ParameterDefaultArgs[i].Empty();
	}

	FunctionTraits = (int32)Function->traits.traits;

	auto* scriptData = Function->scriptData;
	VariableSpace = (int32)scriptData->variableSpace;

	int32 BytecodeCount = scriptData->byteCode.GetLength();
	ByteCode.SetNum(BytecodeCount);
	FMemory::Memcpy(ByteCode.GetData(), scriptData->byteCode.AddressOf(), BytecodeCount * sizeof(asDWORD));

	// Make sure all references in the bytecode are saved
	FAngelscriptBytecodeReferencer Referencer(Context, true);
	Referencer.Process((asDWORD*)ByteCode.GetData(), BytecodeCount);

	int32 VarCount = scriptData->objVariableTypes.GetLength();
	ObjVariableTypes.SetNum(VarCount);
	ObjVariablePos.SetNum(VarCount);
	for (int32 i = 0; i < VarCount; ++i)
	{
		ObjVariableTypes[i] = Context.ReferenceTypeInfo(scriptData->objVariableTypes[i]);
		ObjVariablePos[i] = scriptData->objVariablePos[i];
	}

	int32 VarInfoCount = scriptData->objVariableInfo.GetLength();
	VariableInfoProgramPos.SetNum(VarInfoCount);
	VariableInfoOffset.SetNum(VarInfoCount);
	VariableInfoOption.SetNum(VarInfoCount);

	for (int32 i = 0; i < VarInfoCount; ++i)
	{
		VariableInfoProgramPos[i] = scriptData->objVariableInfo[i].programPos;
		VariableInfoOffset[i] = scriptData->objVariableInfo[i].variableOffset;
		VariableInfoOption[i] = (int32)scriptData->objVariableInfo[i].option;
	}

	ObjVariablesOnHeap = scriptData->objVariablesOnHeap;
	StackNeeded = scriptData->stackNeeded;

#if !UE_BUILD_SHIPPING
	DeclaredAt = scriptData->declaredAt;

	int32 LineNumberCount = scriptData->lineNumbers.GetLength();
	LineNumbers.SetNum(LineNumberCount);
	for (int32 i = 0; i < LineNumberCount; ++i)
		LineNumbers[i] = scriptData->lineNumbers[i];
#endif

	if (Context.FunctionDesc.IsValid())
	{
		auto FunctionDesc = Context.FunctionDesc;
		bIsUFunction = true;

		for (auto Elem : FunctionDesc->Meta)
		{
			MetaSpec.Add(Elem.Key.ToString());
			MetaValues.Add(Elem.Value);
		}

		if (FunctionDesc->OriginalFunctionName.Len() != 0)
			UnrealFunctionName = FunctionDesc->OriginalFunctionName;
		else
			UnrealFunctionName = FunctionDesc->FunctionName;

		bBlueprintCallable = FunctionDesc->bBlueprintCallable;
		bBlueprintOverride = FunctionDesc->bBlueprintOverride;
		bBlueprintEvent = FunctionDesc->bBlueprintEvent;
		bBlueprintPure = FunctionDesc->bBlueprintPure;
		bNetFunction = FunctionDesc->bNetFunction;
		bNetMulticast = FunctionDesc->bNetMulticast;
		bNetClient = FunctionDesc->bNetClient;
		bNetServer = FunctionDesc->bNetServer;
		bUnreliable = FunctionDesc->bUnreliable;
		bBlueprintAuthorityOnly = FunctionDesc->bBlueprintAuthorityOnly;
		bCanOverrideEvent = FunctionDesc->bCanOverrideEvent;
		bDevFunction = FunctionDesc->bDevFunction;
		bIsStatic = FunctionDesc->bIsStatic;
		bIsConstMethod = FunctionDesc->bIsConstMethod;
	}
	else
	{
		bIsUFunction = false;
	}
}

asCScriptFunction* FAngelscriptPrecompiledFunction::Create(FAngelscriptPrecompiledData& Context, asCModule* Module) const
{
	asCScriptFunction* Function = asNEW(asCScriptFunction)(Context.Engine, Module, asFUNC_SCRIPT);
	Context.MapFunctionGuid(Function, Guid);

	Function->name = *FunctionName;
	Function->nameSpace = Context.GetNamespace(Namespace);

	ReturnType.Create(Context, Function->returnType);
	Context.AddRefTo(Function->returnType);

	int32 ParamCount = ParameterTypes.Num();
	Function->parameterTypes.SetLength(ParamCount);
	Function->parameterNames.SetLength(ParamCount);
	Function->inOutFlags.SetLength(ParamCount);
	Function->defaultArgs.SetLength(ParamCount);

	for (int32 i = 0; i < ParamCount; ++i)
	{
		ParameterTypes[i].Create(Context, Function->parameterTypes[i]);
		Context.AddRefTo(Function->parameterTypes[i]);

		Function->parameterNames[i] = *ParameterNames[i];
		Function->inOutFlags[i] = (asETypeModifiers)ParameterFlags[i];

		Function->defaultArgs[i] = nullptr;
		if (ParameterDefaultArgs[i].Len() != 0)
			Function->defaultArgs[i] = asNEW(asCString)(*ParameterDefaultArgs[i]);
	}

	Function->traits.traits = (asDWORD)FunctionTraits;

	auto* scriptData = Function->scriptData;

	scriptData->byteCode.SetLength(ByteCode.Num());
	FMemory::Memcpy(scriptData->byteCode.AddressOf(), ByteCode.GetData(), ByteCode.Num() * sizeof(asDWORD));

	scriptData->variableSpace = VariableSpace;

	int32 VarCount = ObjVariableTypes.Num();
	scriptData->objVariableTypes.SetLength(VarCount);
	scriptData->objVariablePos.SetLength(VarCount);
	for (int32 i = 0; i < VarCount; ++i)
	{
		scriptData->objVariableTypes[i] = Context.GetTypeInfo(ObjVariableTypes[i]);
		scriptData->objVariablePos[i] = ObjVariablePos[i];
	}

	scriptData->objVariablesOnHeap = ObjVariablesOnHeap;
	scriptData->stackNeeded = StackNeeded;

	int32 VarInfoCount = VariableInfoProgramPos.Num();
	scriptData->objVariableInfo.SetLength(VarInfoCount);

	for (int32 i = 0; i < VarInfoCount; ++i)
	{
		scriptData->objVariableInfo[i].programPos = VariableInfoProgramPos[i];
		scriptData->objVariableInfo[i].variableOffset = VariableInfoOffset[i];
		scriptData->objVariableInfo[i].option = (asEObjVarInfoOption)VariableInfoOption[i];
	}

	scriptData->declaredAt = DeclaredAt;
	scriptData->scriptSectionIdx = Context.ScriptSectionIdx;

	int32 LineNumberCount = LineNumbers.Num();
	scriptData->lineNumbers.SetLength(LineNumberCount);
	for (int32 i = 0; i < LineNumberCount; ++i)
		scriptData->lineNumbers[i] = LineNumbers[i];

	return Function;
}

void FAngelscriptPrecompiledFunction::Process(FAngelscriptPrecompiledData& Context, asCScriptFunction* Function) const
{
	// Replace references in the bytecode with their current versions
	FAngelscriptBytecodeReferencer Referencer(Context, false);
	Referencer.Process(Function->scriptData->byteCode.AddressOf(), Function->scriptData->byteCode.GetLength());
}

void FAngelscriptPrecompiledFunctionSignature::InitFrom(FAngelscriptPrecompiledData& Context, class asCScriptFunction* Function)
{
	Name = Function->GetName();
	Namespace = Function->GetNamespace();

	ReturnType.InitFrom(Context, Function->returnType);

	int32 ParamCount = Function->parameterTypes.GetLength();

	ParameterTypes.SetNum(ParamCount);
	ParameterFlags.SetNum(ParamCount);
	ParameterDefaultArgs.SetNum(ParamCount);

	for (int32 i = 0; i < ParamCount; ++i)
	{
		ParameterTypes[i].InitFrom(Context, Function->parameterTypes[i]);
		ParameterFlags[i] = (int32)Function->inOutFlags[i];

		if (Function->defaultArgs[i] != nullptr)
			ParameterDefaultArgs[i] = Function->defaultArgs[i]->AddressOf();
		else
			ParameterDefaultArgs[i].Empty();
	}
}

void FAngelscriptPrecompiledFunctionSignature::Create(FAngelscriptPrecompiledData& Context, FAppliedFunctionSignature& Sig) const
{
	Sig.funcName = *Name;
	Sig.ns = Context.GetNamespace(Namespace);

	ReturnType.Create(Context, Sig.returnType);

	int32 ParamCount = ParameterTypes.Num();
	Sig.params.SetLength(ParamCount);
	Sig.inOutFlags.SetLength(ParamCount);
	Sig.defaultArgs.SetLength(ParamCount);

	for (int32 i = 0; i < ParamCount; ++i)
	{
		ParameterTypes[i].Create(Context, Sig.params[i]);
		Sig.inOutFlags[i] = (asETypeModifiers)ParameterFlags[i];

		Sig.defaultArgs[i] = nullptr;
		if (ParameterDefaultArgs[i].Len() != 0)
			Sig.defaultArgs[i] = asNEW(asCString)(*ParameterDefaultArgs[i]);
	}
}

void FAngelscriptPrecompiledProperty::InitFrom(FAngelscriptPrecompiledData& Context, asCObjectProperty* Property)
{
	Name = Property->name.AddressOf();
	Type.InitFrom(Context, Property->type);
	ByteOffset = Property->byteOffset;
	bIsPrivate = Property->isPrivate;
	bIsProtected = Property->isProtected;

	if (Context.PropertyDesc.IsValid())
	{
		auto PropertyDesc = Context.PropertyDesc;
		bIsUProperty = true;

		for (auto Elem : PropertyDesc->Meta)
		{
			MetaSpec.Add(Elem.Key.ToString());
			MetaValues.Add(Elem.Value);
		}

		bBlueprintReadable = PropertyDesc->bBlueprintReadable;
		bBlueprintWritable = PropertyDesc->bBlueprintWritable;
		bVisible = PropertyDesc->bVisible;
		bEditableOnDefaults = PropertyDesc->bEditableOnDefaults;
		bEditableOnInstance = PropertyDesc->bEditableOnInstance;
		bInstancedReference = PropertyDesc->bInstancedReference;
		bAdvancedDisplay = PropertyDesc->bAdvancedDisplay;
		bTransient = PropertyDesc->bTransient;
		bReplicated = PropertyDesc->bReplicated;
		bRepNotify = PropertyDesc->bRepNotify;
		bConfig = PropertyDesc->bConfig;
		ReplicationCondition = (int32)PropertyDesc->ReplicationCondition;
	}
	else
	{
		bIsUProperty = false;
	}
}

asCObjectProperty* FAngelscriptPrecompiledProperty::Create(FAngelscriptPrecompiledData& Context) const
{
	asCObjectProperty* Property = asNEW(asCObjectProperty)();
	Property->name = *Name;
	Type.Create(Context, Property->type);
	Property->byteOffset = ByteOffset;
	Property->isPrivate = bIsPrivate;
	Property->isProtected = bIsProtected;

	return Property;
}

void FAngelscriptPrecompiledClass::InitFrom(FAngelscriptPrecompiledData& Context, asCModule* Module, asCObjectType* Type)
{
	ClassName = Type->GetName();
	Namespace = Type->GetNamespace();
	Size = Type->size;
	Alignment = Type->alignment;
	BasePropertyOffset = Type->basePropertyOffset;
	Flags = (int32)Type->flags;

	int32 PropCount = Type->properties.GetLength();
	Properties.Reset();
	for (int32 i = 0; i < PropCount; ++i)
	{
		asCObjectProperty* Property = Type->properties[i];
		if (Property->isInherited)
			continue;
		if (Property->isShadowed)
			continue;

		if (Context.ClassDesc.IsValid())
			Context.PropertyDesc = Context.ClassDesc->GetProperty(ANSI_TO_TCHAR(Property->name.AddressOf()));
		else
			Context.PropertyDesc = nullptr;

		Properties.Emplace_GetRef().InitFrom(Context, Property);
	}

	bool bIsStruct = (Type->flags & asOBJ_VALUE) != 0;
	if (!bIsStruct)
	{
		// Read methods from the virtual function table
		int32 MethodCount = Type->virtualFunctionTable.GetLength();
		MethodTable.Reset(MethodCount);
		Methods.Reset();
		for (int32 i = 0; i < MethodCount; ++i)
		{
			asCScriptFunction* Function = Type->virtualFunctionTable[i];
			if (Function->objectType != Type)
			{
				// Indicate that this entry is from the base class
				MethodTable.Add(-1);
			}
			else
			{
				if (Context.ClassDesc.IsValid())
					Context.FunctionDesc = Context.ClassDesc->GetMethodByScriptName(ANSI_TO_TCHAR(Function->GetName()));
				else
					Context.FunctionDesc = nullptr;

				// Actually add the method data to the method list
				MethodTable.Add(Methods.Num());
				Methods.Emplace_GetRef().InitFrom(Context, Module, Function);
			}
		}
	}
	else
	{
		// Structs don't have virtual methods, so read methods from the normal methods list
		int32 MethodCount = Type->methods.GetLength();
		Methods.SetNum(MethodCount);

		for (int32 i = 0; i < MethodCount; ++i)
		{
			auto* Function = Context.Engine->GetScriptFunction(Type->methods[i]);

			if (Context.ClassDesc.IsValid())
				Context.FunctionDesc = Context.ClassDesc->GetMethodByScriptName(ANSI_TO_TCHAR(Function->GetName()));
			else
				Context.FunctionDesc = nullptr;

			Methods[i].InitFrom(Context, Module, Function);
		}
	}

	Context.FunctionDesc = nullptr;
	Context.PropertyDesc = nullptr;

	DerivedFrom = Context.ReferenceTypeInfo(Type->derivedFrom);
	ShadowType = Context.ReferenceTypeInfo(Type->shadowType);

	auto& beh = Type->beh;
	Behaviors.Reset();
	Behaviors.Add(Context.ReferenceFunctionId(beh.factory));
	Behaviors.Add(Context.ReferenceFunctionId(beh.listFactory));
	Behaviors.Add(Context.ReferenceFunctionId(beh.copyfactory));
	Behaviors.Add(Context.ReferenceFunctionId(beh.construct));
	Behaviors.Add(Context.ReferenceFunctionId(beh.copyconstruct));
	Behaviors.Add(Context.ReferenceFunctionId(beh.destruct));
	Behaviors.Add(Context.ReferenceFunctionId(beh.copy));

	int32 ConstructorCount = beh.constructors.GetLength();
	Constructors.SetNum(ConstructorCount);
	for (int32 i = 0; i < ConstructorCount; ++i)
	{
		auto* Function = Context.Engine->GetScriptFunction(beh.constructors[i]);
		Constructors[i].InitFrom(Context, Module, Function);
	}

	int32 FactoryCount = beh.factories.GetLength();
	Factories.SetNum(FactoryCount);
	for (int32 i = 0; i < FactoryCount; ++i)
	{
		auto* Function = Context.Engine->GetScriptFunction(beh.factories[i]);
		Factories[i].InitFrom(Context, Module, Function);
	}

	// Fill preprocessor data
	if (Context.ClassDesc.IsValid())
	{
		auto ClassDesc = Context.ClassDesc;
		bIsInPreprocessor = true;

		bSuperIsCodeClass = ClassDesc->bSuperIsCodeClass;
		if (ClassDesc->CodeSuperClass != nullptr)
			CodeSuperClass = ClassDesc->CodeSuperClass->GetPathName();
		else
			CodeSuperClass.Empty();

		bAbstract = ClassDesc->bAbstract;
		SuperClass = ClassDesc->SuperClass;
		ConfigName = ClassDesc->ConfigName;
		StaticClassGlobalVariableName = ClassDesc->StaticClassGlobalVariableName;
		bPlaceable = ClassDesc->bPlaceable;

		for (auto Elem : ClassDesc->Meta)
		{
			MetaSpec.Add(Elem.Key.ToString());
			MetaValues.Add(Elem.Value);
		}

		if (ClassDesc->ComposeOntoClass.IsValid())
		{
			ComposeOntoClassModule = ClassDesc->ComposeOntoClass->ScriptType->GetModule()->GetName();
			ComposeOntoClassName = ClassDesc->ComposeOntoClass->ScriptType->GetName();
		}
	}
	else
	{
		bIsInPreprocessor = false;
	}
}

static inline bool ShouldDestructProperty(asCObjectProperty* prop)
{
	if (!prop->isShadowed)
	{
		if (prop->type.IsObject())
		{
			// Destroy the object
			asCObjectType *propType = (asCObjectType*)(prop->type.GetTypeInfo());
			if (prop->type.IsReference() || propType->flags & asOBJ_REF)
			{
			}
			else if (propType->flags & asOBJ_SCRIPT_OBJECT)
			{
				return true;
			}
			else
			{
				if (propType->beh.destruct)
					return true;
			}
		}
		else if (prop->type.IsFuncdef())
		{
			return true;
		}
	}
	return false;
}

asCObjectType* FAngelscriptPrecompiledClass::Create(FAngelscriptPrecompiledData& Context, asCModule* Module) const
{
	asCObjectType* Type = asNEW(asCObjectType)(Context.Engine);

	// Allocate a new typeid for this type in the engine
	Type->typeId = Context.Engine->typeIdSeqNbr++;
	Context.Engine->mapTypeIdToTypeInfo.Insert(Type->typeId, Type);

	Type->name = *ClassName;
	Type->nameSpace = Context.GetNamespace(Namespace);

	Type->size = Size;
	Type->alignment = Alignment;
	Type->basePropertyOffset = BasePropertyOffset;
	Type->flags = (asDWORD)Flags;

	Type->module = Module;
	Module->classTypes.PushLast(Type);

	return Type;
}

void FAngelscriptPrecompiledClass::ProcessProperties(FAngelscriptPrecompiledData& Context, asCObjectType* Type) const
{
	auto* Module = (asCModule*)Type->GetModule();

	int32 PropCount = Properties.Num();
	Type->properties.SetLength(0);
	for (int32 i = 0; i < PropCount; ++i)
	{
		asCObjectProperty* Property = Properties[i].Create(Context);
		Type->properties.PushLast(Property);
		if (auto* TypeInfo = Property->type.GetTypeInfo())
			TypeInfo->AddRefInternal();
		if (ShouldDestructProperty(Property))
			Type->destructProperties.PushLast(Property);
	}

	Type->derivedFrom = (asCObjectType*)Context.GetTypeInfo(DerivedFrom);
	Type->shadowType = Context.GetTypeInfo(ShadowType);

	// Create all functions
	bool bIsStruct = (Type->flags & asOBJ_VALUE) != 0;
	if (!bIsStruct)
	{
		// Construct the virtual function table for this object type
		int32 MethodCount = MethodTable.Num();
		Type->virtualFunctionTable.SetLength(MethodCount);
		Type->methods.SetLength(MethodCount);

		for (int32 i = 0; i < MethodCount; ++i)
		{
			int32 Index = MethodTable[i];
			if (Index == -1)
			{
				Type->virtualFunctionTable[i] = nullptr;
				Type->methods[i] = 0;
			}
			else
			{
				auto* Function = Methods[Index].Create(Context, Module);

				Function->id = Context.Engine->GetNextScriptFunctionId();
				Module->AddScriptFunction(Function);

				Function->objectType = Type;
				Function->objectType->AddRefInternal();
				Function->vfTableIdx = i;

				Function->AddRefInternal();
				Type->virtualFunctionTable[i] = Function;

				// We need to make sure the function has a signature id before we do anything else
				Function->ComputeSignatureId();

				// Create a virtual function to put in the method table
				asCScriptFunction *vf = asNEW(asCScriptFunction)(Context.Engine, Module, asFUNC_VIRTUAL);
				vf->name = Function->name;
				vf->returnType = Function->returnType;
				vf->parameterTypes = Function->parameterTypes;
				vf->inOutFlags = Function->inOutFlags;
				vf->objectType = Function->objectType;
				vf->objectType->AddRefInternal();
				vf->signatureId = Function->signatureId;
				vf->vfTableIdx = i;
				vf->traits = Function->traits;
				Context.Engine->signatureIds.Add(vf);

				vf->id = Context.Engine->GetNextScriptFunctionId();
				Module->AddScriptFunction(vf);

				Type->methods[i] = vf->id;
				Type->methodTable.Add(vf);
				vf->AddRefInternal();
			}
		}
	}
	else
	{
		// Directly load struct functions into the methods list, since structs
		// don't have virtual function tables.
		int32 MethodCount = Methods.Num();
		Type->methods.SetLength(MethodCount);

		for (int32 i = 0; i < MethodCount; ++i)
		{
			auto* Function = Methods[i].Create(Context, Module);

			Function->id = Context.Engine->GetNextScriptFunctionId();
			Module->AddScriptFunction(Function);
			Function->objectType = Type;
			Function->objectType->AddRefInternal();

			Function->AddRefInternal();
			Type->methods[i] = Function->GetId();
			Type->methodTable.Add(Function);
		}
	}

	// Create constructors
	int32 ConstructorCount = Constructors.Num();
	for (int32 i = 0; i < ConstructorCount; ++i)
	{
		auto* Function = Constructors[i].Create(Context, Module);
		Function->objectType = Type;
		Function->objectType->AddRefInternal();

		Function->id = Context.Engine->GetNextScriptFunctionId();
		Module->AddScriptFunction(Function);

		Function->AddRefInternal();
		Type->beh.constructors.PushLast(Function->GetId());
	}

	// Create factories
	int32 FactoryCount = Factories.Num();
	for (int32 i = 0; i < FactoryCount; ++i)
	{
		auto* Function = Factories[i].Create(Context, Module);
		Function->objectType = Type;
		Function->objectType->AddRefInternal();

		Function->id = Context.Engine->GetNextScriptFunctionId();
		Module->AddScriptFunction(Function);

		Function->AddRefInternal();
		Type->beh.factories.PushLast(Function->GetId());
	}

}

void FAngelscriptPrecompiledClass::PreProcessFunctions(FAngelscriptPrecompiledData& Context, asCObjectType* Type) const
{
	auto* Module = (asCModule*)Type->GetModule();

	// Init properties from baseclass
	if (Type->derivedFrom != nullptr)
	{
		for (int32 i = 0, Count = Type->derivedFrom->properties.GetLength(); i < Count; ++i)
		{
			asCObjectProperty* Property = asNEW(asCObjectProperty)(*Type->derivedFrom->properties[i]);
			if (Property->isShadowed)
				continue;

			Type->properties.PushLast(Property);
			if (auto* TypeInfo = Property->type.GetTypeInfo())
				TypeInfo->AddRefInternal();
			if (ShouldDestructProperty(Property))
				Type->destructProperties.PushLast(Property);
		}
	}

	// Init properties from shadowed system type
	if (Type->shadowType != nullptr)
	{
		auto& properties = ((asCObjectType*)Type->shadowType)->properties;
		for (int32 i = 0, Count = properties.GetLength(); i < Count; ++i)
		{
			asCObjectProperty* Property = asNEW(asCObjectProperty)(*properties[i]);
			Property->isShadowed = true;

			Type->properties.PushLast(Property);
			if (auto* TypeInfo = Property->type.GetTypeInfo())
				TypeInfo->AddRefInternal();
		}
	}

	// Create virtual functions for each virtual function table entry
	bool bIsStruct = (Type->flags & asOBJ_VALUE) != 0;
	if (!bIsStruct)
	{
		int32 MethodCount = Type->virtualFunctionTable.GetLength();
		for (int32 i = 0; i < MethodCount; ++i)
		{
			auto* RealFunction = Type->virtualFunctionTable[i];
			if (RealFunction == nullptr)
			{
				// Look up the parent's real function in this slot to place in the vftable
				auto* CheckType = Type->derivedFrom;
				while (CheckType != nullptr)
				{
					if (CheckType->virtualFunctionTable[i] != nullptr)
					{
						RealFunction = CheckType->virtualFunctionTable[i];
						break;
					}
					CheckType = CheckType->derivedFrom;
				}

				Type->virtualFunctionTable[i] = RealFunction;
				RealFunction->AddRefInternal();
			}

			// Find the virtual function to use from the parent if we don't have one ourselves
			if (Type->methods[i] == 0)
			{
				asCScriptFunction* VirtualFunction = nullptr;
				auto* CheckType = Type->derivedFrom;
				while (CheckType != nullptr)
				{
					if (CheckType->methods[i] != 0)
					{
						VirtualFunction = Context.Engine->GetScriptFunction(CheckType->methods[i]);
						break;
					}
					CheckType = CheckType->derivedFrom;
				}

				VirtualFunction->AddRefInternal();
				Type->methods[i] = VirtualFunction->id;
				Type->methodTable.Add(VirtualFunction);
			}
		}
	}

	// Add functions from the shadowed type to the end of the methods list
	// This only adds to the methods list, not to the virtual table
	if (Type->shadowType != nullptr)
	{
		auto& methods = ((asCObjectType*)Type->shadowType)->methods;
		for (int32 i = 0, Count = methods.GetLength(); i < Count; ++i)
		{
			auto* Function = Context.Engine->GetScriptFunction(methods[i]);
			Type->methods.PushLast(Function->id);
			Function->AddRefInternal();

			Type->methodTable.Add(Function);
		}
	}
}

void FAngelscriptPrecompiledClass::ProcessFunctions(FAngelscriptPrecompiledData& Context, asCObjectType* Type) const
{
	// Fill out behavior functions
	int32 BehIndex = 0;
	auto& beh = Type->beh;
	beh.factory = Context.GetFunctionId(Behaviors[BehIndex++]);
	beh.listFactory = Context.GetFunctionId(Behaviors[BehIndex++]);
	beh.copyfactory = Context.GetFunctionId(Behaviors[BehIndex++]);
	beh.construct = Context.GetFunctionId(Behaviors[BehIndex++]);
	beh.copyconstruct = Context.GetFunctionId(Behaviors[BehIndex++]);
	beh.destruct = Context.GetFunctionId(Behaviors[BehIndex++]);
	beh.copy = Context.GetFunctionId(Behaviors[BehIndex++]);

	// Process functions
	bool bIsStruct = (Type->flags & asOBJ_VALUE) != 0;
	if (!bIsStruct)
	{
		int32 MethodCount = MethodTable.Num();
		for (int32 i = 0; i < MethodCount; ++i)
		{
			int32 Index = MethodTable[i];
			if (Index == -1)
				continue;

			auto* Function = Type->virtualFunctionTable[i];
			Methods[Index].Process(Context, Function);
		}
	}
	else
	{
		int32 MethodCount = Methods.Num();
		for (int32 i = 0; i < MethodCount; ++i)
		{
			auto* Function = Context.Engine->GetScriptFunction(Type->methods[i]);
			Methods[i].Process(Context, Function);
		}
	}

	// Process constructors
	int32 ConstructorCount = Constructors.Num();
	for (int32 i = 0; i < ConstructorCount; ++i)
	{
		auto* Function = Context.Engine->GetScriptFunction(beh.constructors[i]);
		Constructors[i].Process(Context, Function);
	}

	// Process factories
	int32 FactoryCount = Factories.Num();
	for (int32 i = 0; i < FactoryCount; ++i)
	{
		auto* Function = Context.Engine->GetScriptFunction(beh.factories[i]);
		Factories[i].Process(Context, Function);
	}
}

void FAngelscriptPrecompiledEnum::InitFrom(FAngelscriptPrecompiledData& Context, asCModule* Module, asCEnumType* Type)
{
	Name = Type->GetName();
	Namespace = Type->GetNamespace();

	int32 ValueCount = Type->enumValues.GetLength();
	EnumNames.SetNum(ValueCount);
	EnumValues.SetNum(ValueCount);
	for (int32 i = 0; i < ValueCount; ++i)
	{
		EnumNames[i] = Type->enumValues[i]->name.AddressOf();
		EnumValues[i] = Type->enumValues[i]->value;
	}
}

asCEnumType* FAngelscriptPrecompiledEnum::Create(FAngelscriptPrecompiledData& Context, asCModule* Module) const
{
	asCEnumType* Type = asNEW(asCEnumType)(Context.Engine);
	Type->name = *Name;
	Type->flags = asOBJ_ENUM;
	Type->size = 1;

	Type->module = Module;
	Type->nameSpace = Context.GetNamespace(Namespace);

	Module->enumTypes.PushLast(Type);

	int32 ValueCount = EnumNames.Num();
	Type->enumValues.SetLength(ValueCount);
	for (int32 i = 0; i < ValueCount; ++i)
	{
		Type->enumValues[i] = asNEW(asSEnumValue)();
		Type->enumValues[i]->name = *EnumNames[i];
		Type->enumValues[i]->value = EnumValues[i];
	}

	return Type;
}

void FAngelscriptPrecompiledGlobalVariable::InitFrom(FAngelscriptPrecompiledData& Context, asCModule* Module, asCGlobalProperty* Property)
{
	Name = Property->name.AddressOf();
	Namespace = Property->nameSpace->name.AddressOf();

	Type.InitFrom(Context, Property->type);

	if (Property->initFunc != nullptr)
	{
		bHasInitFunction = true;
		InitFunc.InitFrom(Context, Module, Property->initFunc);

		// Init functions should never be in the module itself, they are managed by the property
		check(Module->scriptFunctions.IndexOf(Property->initFunc) == -1);
	}
	else
	{
		bHasInitFunction = false;
	}
}

asCGlobalProperty* FAngelscriptPrecompiledGlobalVariable::Create(FAngelscriptPrecompiledData& Context, asCModule* Module) const
{
	asCDataType DataType;
	Type.Create(Context, DataType);

	asCGlobalProperty* Property = Module->AllocateGlobalProperty(
		*Name,
		DataType,
		Context.GetNamespace(Namespace)
	);

	if (bHasInitFunction)
	{
		asCScriptFunction* Function = InitFunc.Create(Context, Module);

		Function->id = Context.Engine->GetNextScriptFunctionId();
		Context.Engine->AddScriptFunction(Function);

		Property->SetInitFunc(Function);
	}

	return Property;
}

void FAngelscriptPrecompiledGlobalVariable::Process(FAngelscriptPrecompiledData& Context, asCModule* Module, asCGlobalProperty* Property) const
{
	if (Property->initFunc != nullptr)
	{
		check(bHasInitFunction);
		InitFunc.Process(Context, Property->initFunc);
	}
}

void FAngelscriptPrecompiledFunctionImport::InitFrom(FAngelscriptPrecompiledData& Context, asCModule* Module, sBindInfo* BindInfo)
{
	ImportedFromModule = BindInfo->importFromModule.AddressOf();
	Signature.InitFrom(Context, BindInfo->importedFunctionSignature);
}

void FAngelscriptPrecompiledFunctionImport::AddToModule(FAngelscriptPrecompiledData& Context, asCModule* Module) const
{
	FAppliedFunctionSignature Sig;
	Signature.Create(Context, Sig);

	asCString moduleName = *ImportedFromModule;
	Module->AddImportedFunction(Module->GetNextImportedFunctionId(),
		Sig.funcName,
		Sig.returnType,
		Sig.params,
		Sig.inOutFlags,
		Sig.defaultArgs,
		Sig.ns,
		moduleName);
}

void FAngelscriptPrecompiledModule::InitFrom(FAngelscriptPrecompiledData& Context, asCModule* Module)
{
	ModuleName = Module->GetName();
	CodeHash = Context.ModuleDesc->CodeHash;
	for (FString& ImportModule : Context.ModuleDesc->ImportedModules)
		ImportedModules.Add(ImportModule);

	TSharedPtr<FAngelscriptClassDesc> StaticsClass;
	for (auto ClassDescInModule : Context.ModuleDesc->Classes)
	{
		if (ClassDescInModule->bIsStaticsClass)
		{
			StaticsClass = ClassDescInModule;
			break;
		}
	}

	if (StaticsClass.IsValid())
		StaticsClassName = StaticsClass->ClassName;
	else
		StaticsClassName.Empty();

	for (int i = 0, Count = Module->scriptFunctions.GetLength(); i < Count; ++i)
	{
		asCScriptFunction* Function = Module->scriptFunctions[i];

		// Functions inside classes are handled by the class
		if (Function->objectType != nullptr)
			continue;

		if (StaticsClass.IsValid())
			Context.FunctionDesc = StaticsClass->GetMethodByScriptName(ANSI_TO_TCHAR(Function->GetName()));
		else
			Context.FunctionDesc = nullptr;

		Functions.Emplace_GetRef().InitFrom(Context, Module, Function);
	}

	Context.FunctionDesc = nullptr;

	for (int i = 0, Count = Module->classTypes.GetLength(); i < Count; ++i)
	{
		Context.ClassDesc = Context.ModuleDesc->GetClass(Module->classTypes[i]);
		Classes.Emplace_GetRef().InitFrom(Context, Module, Module->classTypes[i]);
	}

	for (int i = 0, Count = Module->enumTypes.GetLength(); i < Count; ++i)
		Enums.Emplace_GetRef().InitFrom(Context, Module, Module->enumTypes[i]);

	auto GlobalIt = Module->scriptGlobals.List();
	for (; GlobalIt; GlobalIt++)
		GlobalVariables.Emplace_GetRef().InitFrom(Context, Module, *GlobalIt);

	for (int i = 0, Count = Module->bindInformations.GetLength(); i < Count; ++i)
		FunctionImports.Emplace_GetRef().InitFrom(Context, Module, Module->bindInformations[i]);

	for (auto DelegateDesc : Context.ModuleDesc->Delegates)
	{
		if (DelegateDesc->bIsMulticast)
			DeclaredEvents.Add(DelegateDesc->DelegateName);
		else
			DeclaredDelegates.Add(DelegateDesc->DelegateName);
	}

	if (Context.ModuleDesc->Code.Num() != 0)
		ScriptRelativeFilename = Context.ModuleDesc->Code[0].RelativeFilename;
}

void FAngelscriptPrecompiledModule::ApplyToModule(FAngelscriptPrecompiledData& Context, asIScriptModule* InModule) const
{
	asCModule* Module = (asCModule*)InModule;

	FString ScriptFile = FAngelscriptManager::GetScriptRootDirectory() / ScriptRelativeFilename.UnrealString();
	Context.ScriptSectionIdx = Context.Engine->GetScriptSectionNameIndex(TCHAR_TO_ANSI(*ScriptFile));

	// Create classes for this module
	TArray<asCObjectType*> ClassTypes;
	for (int32 i = 0, Count = Classes.Num(); i < Count; ++i)
	{
		asCObjectType* Type = Classes[i].Create(Context, Module);
		ClassTypes.Add(Type);
	}

	// Create enum types
	for (const FAngelscriptPrecompiledEnum& Enum : Enums)
		Enum.Create(Context, Module);

	// Process properties for all classes we created
	for (int32 i = 0, Count = Classes.Num(); i < Count; ++i)
		Classes[i].ProcessProperties(Context, ClassTypes[i]);

	// Allocate global variables
	TArray<asCGlobalProperty*> GlobalProperties;
	GlobalProperties.SetNum(GlobalVariables.Num());
	for (int32 i = 0, Count = GlobalVariables.Num(); i < Count; ++i)
		GlobalProperties[i] = GlobalVariables[i].Create(Context, Module);

	// Create imported function stubs
	for (const FAngelscriptPrecompiledFunctionImport& ImportedFunction : FunctionImports)
		ImportedFunction.AddToModule(Context, Module);

	// Create global functions
	TArray<asCScriptFunction*> GlobalFunctions;
	GlobalFunctions.SetNum(Functions.Num());
	for (int32 i = 0, Count = Functions.Num(); i < Count; ++i)
	{
		asCScriptFunction* Function = Functions[i].Create(Context, Module);
		Function->id = Context.Engine->GetNextScriptFunctionId();
		Module->AddScriptFunction(Function);

		GlobalFunctions[i] = Function;
		Module->globalFunctions.Put(Function);
	}

	// Do pre-processing on all classes
	for (int32 i = 0, Count = Classes.Num(); i < Count; ++i)
		Classes[i].PreProcessFunctions(Context, ClassTypes[i]);

	// Process data for global functions
	for (int32 i = 0, Count = Functions.Num(); i < Count; ++i)
		Functions[i].Process(Context, GlobalFunctions[i]);

	// Do post-processing on all classes
	for (int32 i = 0, Count = Classes.Num(); i < Count; ++i)
		Classes[i].ProcessFunctions(Context, ClassTypes[i]);

	// Do post-processing on global properties
	for (int32 i = 0, Count = GlobalVariables.Num(); i < Count; ++i)
		GlobalVariables[i].Process(Context, Module, GlobalProperties[i]);

	// Trigger steps normally performed by a call to Build()
	Module->JITCompile();
	Module->ResetGlobalVars(0);
}

asSNameSpace* FAngelscriptPrecompiledData::GetNamespace(const FStringInArchive& Namespace)
{
	if (Namespace.Len() != 0)
		return Engine->AddNameSpace(*Namespace);
	else
		return Engine->defaultNamespace;
}

FAngelscriptPrecompiledReference FAngelscriptPrecompiledData::ReferenceTypeInfo(asITypeInfo* TypeInfo)
{
	if (TypeInfo == nullptr)
		return FAngelscriptPrecompiledReference{ 0 };

	int64 Pointer = (int64)(SIZE_T)TypeInfo;
	if (!TypeReferences.Contains(Pointer))
	{
		FAngelscriptTypeReference Ref;
		Ref.Name = TypeInfo->GetName();

		if ((TypeInfo->GetFlags() & asOBJ_TEMPLATE_SUBTYPE) == 0)
		{
			// Regular types are stored by name and subtypes
			Ref.Namespace = TypeInfo->GetNamespace();

			if (asCModule* Module = (asCModule*)TypeInfo->GetModule())
				Ref.Module = Module->GetName();

			int32 SubTypeCount = TypeInfo->GetSubTypeCount();
			if (SubTypeCount > 0)
			{
				auto* ObjType = (asCObjectType*)TypeInfo;
				if (ObjType->templateBaseType != nullptr)
				{
					Ref.SubTypes.SetNum(SubTypeCount);
					for (int32 i = 0; i < SubTypeCount; ++i)
						Ref.SubTypes[i].InitFrom(*this, ObjType->templateSubTypes[i]);
				}
			}
		}
		else
		{
			// Template generic subtypes are stored specially
			Ref.Module = TEXT("$__T__");

			// Find the template type this is part of
			bool bFoundSubType = false;
			for (int32 i = 0, Count = Engine->registeredTemplateTypes.GetLength(); i < Count; ++i)
			{
				auto* TemplType = Engine->registeredTemplateTypes[i];

				for (int32 j = 0, SubCount = TemplType->templateSubTypes.GetLength(); j < SubCount; ++j)
				{
					auto* SubType = TemplType->templateSubTypes[j].GetTypeInfo();
					if (SubType == TypeInfo)
					{
						Ref.Namespace = TemplType->GetName();
						bFoundSubType = true;
						break;
					}
				}

				if (bFoundSubType)
					break;
			}
		}


		TypeReferences.Add(Pointer, Ref);
		TypeIdReferenceToPointer.Add(TypeInfo->GetTypeId(), Pointer);
	}

	return FAngelscriptPrecompiledReference{ (int64)(SIZE_T)TypeInfo };
}

asCTypeInfo* FAngelscriptPrecompiledData::GetTypeInfo(const FAngelscriptPrecompiledReference& Reference, bool bAddRef)
{
	if (Reference.OldReference == 0)
		return nullptr;

	// Check if it's in the cache
	void** TypeInfoPtr = CachedPointerReferences.Find(Reference.OldReference);
	if (TypeInfoPtr != nullptr)
	{
		if (bAddRef)
			((asCTypeInfo*)*TypeInfoPtr)->AddRefInternal();
		return (asCTypeInfo*)*TypeInfoPtr;
	}

	// Do the reference lookup
	FAngelscriptTypeReference* RefPtr = TypeReferences.Find(Reference.OldReference);
	checkf(RefPtr != nullptr, TEXT("Loaded an angelscript type reference that wasn't saved properly!"));

	FAngelscriptTypeReference& Ref = *RefPtr;

	asCTypeInfo* FoundType = nullptr;
	asSNameSpace* ns = GetNamespace(Ref.Namespace);

	if (Ref.Namespace.Len() != 0 && Ref.Module == "$__T__")
	{
		// This is a special case that refers to a genericized template subtype
		auto* BaseType = (asCObjectType*)Engine->GetTypeInfo(*Ref.Namespace, Engine->defaultNamespace);
		for (int32 i = 0, Count = BaseType->templateSubTypes.GetLength(); i < Count; ++i)
		{
			auto* SubType = BaseType->templateSubTypes[i].GetTypeInfo();
			if (SubType->name == *Ref.Name)
			{
				FoundType = SubType;
				break;
			}
		}
	}
	else if (Ref.Module.Len() != 0 && Ref.SubTypes.Num() == 0)
	{
		// If a module is specified this is a script type
		asCModule* Module = (asCModule*)Engine->GetModule(*Ref.Module, false);
		if (Module != nullptr)
			FoundType = Module->GetType(*Ref.Name, ns);

		checkf(Module != nullptr,
			TEXT("Module '%s' for angelscript reference to type '%s' could not be found"),
			ANSI_TO_TCHAR(*Ref.Module), ANSI_TO_TCHAR(*Ref.Name));
		checkf(FoundType != nullptr,
			TEXT("Angelscript reference to type '%s' in module '%s' could not be found"),
			ANSI_TO_TCHAR(*Ref.Name), ANSI_TO_TCHAR(*Ref.Module));
	}
	else
	{
		// No module, so this is an engine type
		FoundType = (asCTypeInfo*)Engine->GetTypeInfo(*Ref.Name, ns);

		// The two default behavior types have hardcoded special names
		if (FoundType == nullptr)
		{
			if (Ref.Name == "$obj")
				FoundType = &Engine->scriptTypeBehaviours;
			else if (Ref.Name == "$func")
				FoundType = &Engine->functionBehaviours;
		}
	}

	if (FoundType == nullptr)
	{
		checkf(FoundType != nullptr,
			TEXT("Angelscript reference to type '%s' in module '%s' could not be found"),
			ANSI_TO_TCHAR(*Ref.Name), ANSI_TO_TCHAR(*Ref.Module));
		return nullptr;
	}

	// If it's a template type we need to make sure it's instantiated
	if (Ref.SubTypes.Num() != 0)
	{
		asCArray<asCDataType> subTypes;
		subTypes.SetLength(Ref.SubTypes.Num());
		for (int32 i = 0, Count = Ref.SubTypes.Num(); i < Count; ++i)
			Ref.SubTypes[i].Create(*this, subTypes[i]);

		asCObjectType* TemplInst = Engine->GetTemplateInstanceType((asCObjectType*)FoundType, subTypes, nullptr);

		// Keep and leak an external reference to the template type.
		// We're never going to delete this anyway in this case, and assigning
		// it to the appropriate module would be a pain.
		TemplInst->AddRef();
		FoundType = TemplInst;
	}

	if (bAddRef)
		FoundType->AddRefInternal();

	CachedPointerReferences.Add(Reference.OldReference, FoundType);
	return FoundType;
}

FAngelscriptPrecompiledReference FAngelscriptPrecompiledData::ReferenceTypeId(int TypeId)
{
	if (TypeId == 0)
		return FAngelscriptPrecompiledReference{ 0 };
	if (TypeId <= asTYPEID_DOUBLE)
		return FAngelscriptPrecompiledReference{ TypeId };

	asITypeInfo* TypeInfo = Engine->GetTypeInfoById(TypeId);
	ReferenceTypeInfo(TypeInfo);

	check((TypeId & (asTYPEID_MASK_SEQNBR | asTYPEID_MASK_OBJECT)) == TypeInfo->GetTypeId());
	return FAngelscriptPrecompiledReference{ (int64)TypeId };
}

int FAngelscriptPrecompiledData::GetTypeId(const FAngelscriptPrecompiledReference& Reference, bool bAddRef)
{
	if (Reference.OldReference == 0)
		return 0;
	if (Reference.OldReference <= asTYPEID_DOUBLE)
		return (int)Reference.OldReference;

	asDWORD Flags = ((asDWORD)Reference.OldReference) & ~(asTYPEID_MASK_SEQNBR | asTYPEID_MASK_OBJECT);
	int32 TypeInfoId = ((int32)Reference.OldReference) & (asTYPEID_MASK_SEQNBR | asTYPEID_MASK_OBJECT);

	int64* FoundPointer = TypeIdReferenceToPointer.Find(TypeInfoId);
	checkf(FoundPointer != nullptr, TEXT("Loaded an angelscript type id that wasn't saved properly!"));

	asCTypeInfo* TypeInfo = GetTypeInfo(FAngelscriptPrecompiledReference{ *FoundPointer }, bAddRef);
	check(TypeInfo->GetTypeId() != 0);
	return TypeInfo->GetTypeId() | Flags;
}

FAngelscriptPrecompiledReference FAngelscriptPrecompiledData::ReferenceFunction(asIScriptFunction* InFunction)
{
	if (InFunction == nullptr)
		return FAngelscriptPrecompiledReference{ 0 };

	int64 Pointer = (int64)(SIZE_T)InFunction;
	if (!FunctionReferences.Contains(Pointer))
	{
		asCScriptFunction* Function = (asCScriptFunction*)(InFunction);

		FAngelscriptFunctionReference Ref;

		Ref.Name = Function->name.AddressOf();
		Ref.Namespace = Function->GetNamespace();

		if (asCModule* Module = Function->module)
			Ref.Module = Module->GetName();

		int32 ParamCount = Function->parameterTypes.GetLength();
		Ref.ParameterTypes.SetNum(ParamCount);
		for (int32 i = 0; i < ParamCount; ++i)
			Ref.ParameterTypes[i].InitFrom(*this, Function->parameterTypes[i]);

		if (asCObjectType* objectType = Function->objectType)
		{
			Ref.bIsConst = Function->IsReadOnly();
			Ref.bIsMethod = true;
			Ref.ObjectType = ReferenceTypeInfo(objectType);
		}
		else if (Ref.Name == "$beh3" || Ref.Name == "$fact")
		{
			// Factories need to be read from the object type's factory list,
			// but the object type is only located in the return value
			Ref.ObjectType = ReferenceTypeInfo(Function->returnType.GetTypeInfo());
			Ref.bIsMethod = true;
			Ref.bIsConst = false;

			check(((asCObjectType*)Function->returnType.GetTypeInfo())->beh.factories.IndexOf(Function->GetId()) != -1);
		}

		Ref.ReturnType.InitFrom(*this, Function->returnType);
		Ref.bIsImportedDecl = (Function->GetFuncType() == asFUNC_IMPORTED);
		Ref.bIsVirtual = (Function->GetFuncType() == asFUNC_VIRTUAL);

		FunctionReferences.Add(Pointer, Ref);
		FunctionIdReferenceToPointer.Add(Function->GetId(), Pointer);
	}

	return FAngelscriptPrecompiledReference{ Pointer };
}

bool FAngelscriptFunctionReference::MatchesSignature(FAngelscriptPrecompiledData& Context, asCScriptFunction* Function) const
{
	if (Function->IsReadOnly() != bIsConst)
		return false;

	int32 ParamCount = ParameterTypes.Num();
	if (Function->parameterTypes.GetLength() != ParamCount)
		return false;

	asCDataType ReturnDataType;
	ReturnType.Create(Context, ReturnDataType);

	if (Function->returnType != ReturnDataType)
		return false;

	for (int32 i = 0; i < ParamCount; ++i)
	{
		asCDataType ParamDataType;
		ParameterTypes[i].Create(Context, ParamDataType);

		if (ParamDataType != Function->parameterTypes[i])
			return false;
	}

	return true;
}

asCScriptFunction* FAngelscriptPrecompiledData::GetFunction(const FAngelscriptPrecompiledReference& Reference, bool bAddRef)
{
	if (Reference.OldReference == 0)
		return nullptr;

	// Check if it's in the cache
	void** FunctionPtr = CachedPointerReferences.Find(Reference.OldReference);
	if (FunctionPtr != nullptr)
	{
		if (bAddRef)
			((asCScriptFunction*)*FunctionPtr)->AddRefInternal();
		return (asCScriptFunction*)*FunctionPtr;
	}

	// Do the reference lookup
	FAngelscriptFunctionReference* RefPtr = FunctionReferences.Find(Reference.OldReference);
	checkf(RefPtr != nullptr, TEXT("Loaded an angelscript type reference that wasn't saved properly!"));

	FAngelscriptFunctionReference& Ref = *RefPtr;
	asCScriptFunction* FoundFunction = nullptr;

	if (Ref.bIsImportedDecl)
	{
		// Look up the imported function declaration from the appropriate module
		asSNameSpace* ns = GetNamespace(Ref.Namespace);
		asCModule* Module = Engine->GetModule(*Ref.Module, false);

		for (int32 i = 0, Count = Module->bindInformations.GetLength(); i < Count; ++i)
		{
			sBindInfo* BindInfo = Module->bindInformations[i];
			asCScriptFunction* CheckFunc = BindInfo->importedFunctionSignature;

			if (CheckFunc->name != *Ref.Name)
				continue;

			if (!Ref.MatchesSignature(*this, CheckFunc))
				continue;

			FoundFunction = CheckFunc;
			break;
		}
	}
	else if (Ref.bIsMethod)
	{
		// Look up the function from the object type
		asCObjectType* Type = (asCObjectType*)GetTypeInfo(Ref.ObjectType, false);

		Type->methodTable.FindAllUntil(*Ref.Name, [&](asCScriptFunction* CheckFunc)
		{
			if (Ref.MatchesSignature(*this, CheckFunc))
			{
				FoundFunction = CheckFunc;
				return true;
			}
			return false;
		});

		if (FoundFunction == nullptr)
		{
			// See if we can find the function in one of the object's behaviors instead
			// of in its method table.
			auto& beh = Type->beh;
			auto CheckBeh = [&](int BehId)
			{
				if (FoundFunction != nullptr)
					return;
				if (BehId == 0)
					return;

				auto* BehFunction = Engine->GetScriptFunction(BehId);
				if (BehFunction->name == *Ref.Name)
				{
					if (Ref.MatchesSignature(*this, BehFunction))
					{
						FoundFunction = BehFunction;
					}
				}
			};

			CheckBeh(beh.factory);
			CheckBeh(beh.copyfactory);
			CheckBeh(beh.construct);
			CheckBeh(beh.copyconstruct);
			CheckBeh(beh.destruct);
			CheckBeh(beh.copy);
			CheckBeh(beh.templateCallback);

			for (int32 i = 0, Count = beh.constructors.GetLength(); i < Count; ++i)
				CheckBeh(beh.constructors[i]);

			for (int32 i = 0, Count = beh.factories.GetLength(); i < Count; ++i)
				CheckBeh(beh.factories[i]);

			for (int32 i = 0, Count = beh.templateRealConstructors.GetLength(); i < Count; ++i)
				CheckBeh(beh.templateRealConstructors[i]);
		}

		checkf(FoundFunction != nullptr,
			TEXT("Angelscript reference to function '%s' in type '%s' could not be found"),
			ANSI_TO_TCHAR(*Ref.Name), ANSI_TO_TCHAR(Type->GetName()));

		// Do virtual lookup if we requested a real function
		if (!Ref.bIsVirtual)
		{
			if (FoundFunction->GetFuncType() == asFUNC_VIRTUAL)
			{
				FoundFunction = Type->virtualFunctionTable[FoundFunction->vfTableIdx];

				checkf(FoundFunction != nullptr,
					TEXT("Angelscript reference to function '%s' in type '%s' failed virtual function table lookup."),
					ANSI_TO_TCHAR(*Ref.Name), ANSI_TO_TCHAR(Type->GetName()));
			}
		}
	}
	else
	{
		asSNameSpace* ns = GetNamespace(Ref.Namespace);
		if (Ref.Module.Len() != 0)
		{
			// Look up global script function from a module
			asCModule* Module = Engine->GetModule(*Ref.Module, false);

			const asCArray<unsigned int> Indices = Module->globalFunctions.GetIndexes(ns, *Ref.Name);
			for (int32 i = 0, Count = Indices.GetLength(); i < Count; ++i)
			{
				asCScriptFunction* CheckFunc = Module->globalFunctions.Get(Indices[i]);
				if (CheckFunc == nullptr)
					continue;

				if (!Ref.MatchesSignature(*this, CheckFunc))
					continue;

				FoundFunction = CheckFunc;
				break;
			}

			checkf(FoundFunction != nullptr,
				TEXT("Angelscript reference to function '%s' in module '%s' could not be found"),
				ANSI_TO_TCHAR(*Ref.Name), ANSI_TO_TCHAR(*Ref.Module));
		}
		else
		{
			// Look up global system function bound to the engine
			const asCArray<unsigned int> Indices = Engine->registeredGlobalFuncs.GetIndexes(ns, *Ref.Name);
			for (int32 i = 0, Count = Indices.GetLength(); i < Count; ++i)
			{
				asCScriptFunction* CheckFunc = Engine->registeredGlobalFuncs.Get(Indices[i]);
				if (CheckFunc == nullptr)
					continue;

				if (!Ref.MatchesSignature(*this, CheckFunc))
					continue;

				FoundFunction = CheckFunc;
				break;
			}

			checkf(FoundFunction != nullptr,
				TEXT("Angelscript reference to global system function '%s' could not be found"),
				ANSI_TO_TCHAR(*Ref.Name));
		}
	}

	CachedPointerReferences.Add(Reference.OldReference, FoundFunction);

	if (bAddRef)
		FoundFunction->AddRefInternal();
	return FoundFunction;
}


const int AS_FUNC_IMPORTED = 0x40000000;
FAngelscriptPrecompiledReference FAngelscriptPrecompiledData::ReferenceFunctionId(int FunctionId)
{
	if (FunctionId == 0)
		return FAngelscriptPrecompiledReference{ 0 };

	asCScriptFunction* Function;
	if ((FunctionId & AS_FUNC_IMPORTED) != 0)
		Function = Engine->importedFunctions[FunctionId & ~AS_FUNC_IMPORTED]->importedFunctionSignature;
	else
		Function = Engine->GetScriptFunction(FunctionId);

	check(Function->GetId() == FunctionId);

	ReferenceFunction(Function);
	return FAngelscriptPrecompiledReference{ (int64)FunctionId };
}

int FAngelscriptPrecompiledData::GetFunctionId(const FAngelscriptPrecompiledReference& Reference, bool bAddRef)
{
	if (Reference.OldReference == 0)
		return 0;

	int64* FoundPointer = FunctionIdReferenceToPointer.Find((int)Reference.OldReference);
	checkf(FoundPointer != nullptr, TEXT("Loaded an angelscript function id that wasn't saved properly!"));

	asCScriptFunction* Function = GetFunction(FAngelscriptPrecompiledReference{ *FoundPointer }, bAddRef);
	return Function->GetId();
}

FAngelscriptPrecompiledReference FAngelscriptPrecompiledData::ReferenceGlobalVariable(void* GlobalPtr)
{
	if (GlobalPtr == nullptr)
		return FAngelscriptPrecompiledReference{ 0 };

	int64 Pointer = (int64)(SIZE_T)GlobalPtr;
	if (!GlobalReferences.Contains(Pointer))
	{
		FAngelscriptGlobalReference Ref;

		asSMapNode<void*, asCGlobalProperty*>* node;
		if (Engine->varAddressMap.MoveTo(&node, GlobalPtr))
		{
			// This is a global variable managed by the engine
			asCGlobalProperty* Property = node->value;

			Ref.Name = Property->name.AddressOf();
			Ref.Namespace = Property->nameSpace->GetName();

			if (Property->module != nullptr)
				Ref.Module = Property->module->name.AddressOf();
		}
		else
		{
			// This is a string literal global
			Ref.bIsString = true;
			Ref.Name = *(FString*)GlobalPtr;
		}

		GlobalReferences.Add(Pointer, Ref);
	}

	return FAngelscriptPrecompiledReference{ Pointer };
}

void* FAngelscriptPrecompiledData::GetGlobalVariable(const FAngelscriptPrecompiledReference& Reference, asCGlobalProperty** OutProperty)
{
	if (Reference.OldReference == 0)
	{
		if (OutProperty != nullptr)
			*OutProperty = nullptr;
		return nullptr;
	}

	// Check if it's in the cache
	void** GlobalPtr = CachedPointerReferences.Find(Reference.OldReference);
	if (GlobalPtr != nullptr)
	{
		auto* Property = (asCGlobalProperty*)*GlobalPtr;
		if (OutProperty != nullptr)
			*OutProperty = Property;
		return Property->memory;
	}

	// Do the reference lookup
	FAngelscriptGlobalReference* RefPtr = GlobalReferences.Find(Reference.OldReference);
	checkf(RefPtr != nullptr, TEXT("Loaded an angelscript global reference that wasn't saved properly!"));

	FAngelscriptGlobalReference& Ref = *RefPtr;

	asCGlobalProperty* Property = nullptr;

	if (Ref.bIsString)
	{
		// Don't cache here, we need to create a new string for every reference
		if (OutProperty != nullptr)
			*OutProperty = nullptr;

		FString* Str = new FString();
		auto& StrChars = Str->GetCharArray();
		StrChars.SetNumUninitialized(Ref.Name.Len() + 1);
		for (int32 i = 0, Count = Ref.Name.Len(); i < Count; ++i)
			StrChars[i] = (TCHAR)Ref.Name.Ptr[i];
		StrChars[Ref.Name.Len()] = (TCHAR)'\0';
		return Str;
	}
	else
	{
		asSNameSpace* ns = GetNamespace(Ref.Namespace);
		asCString GlobName = *Ref.Name;

		if (Ref.Module.Len() != 0)
		{
			// Look up a script global from a module
			asCModule* Module = Engine->GetModule(*Ref.Module, false);
			Property = Module->scriptGlobals.GetFirst(ns, GlobName);
		}
		else
		{
			// Look up an system global from the engine
			Property = Engine->registeredGlobalProps.GetFirst(ns, GlobName);
		}

		check(Property->memory != nullptr);
		CachedPointerReferences.Add(Reference.OldReference, Property);
	}

	if (OutProperty != nullptr)
		*OutProperty = Property;
	return Property->memory;
}

void FAngelscriptPrecompiledData::AddRefTo(const class asCDataType& DataType)
{
	if (auto* TypeInfo = DataType.GetTypeInfo())
		TypeInfo->AddRefInternal();
}

FAngelscriptPrecompiledData::FAngelscriptPrecompiledData(asIScriptEngine* InEngine)
	: AllocMark(GScriptPreallocatedMemStack)
	, Engine((asCScriptEngine*)InEngine)
{
}

FAngelscriptPrecompiledData::~FAngelscriptPrecompiledData()
{
}

int32 FAngelscriptPrecompiledData::GetCurrentBuildIdentifier()
{
#if UE_BUILD_DEBUG
	return 1;
#elif UE_BUILD_DEVELOPMENT
	return 2;
#elif UE_BUILD_TEST
	return 3;
#elif UE_BUILD_SHIPPING
	return 4;
#else
	return -1;
#endif
}

bool FAngelscriptPrecompiledData::IsValidForCurrentBuild()
{
	return BuildIdentifier == GetCurrentBuildIdentifier() && BuildIdentifier != -1;
}

void FAngelscriptPrecompiledData::InitFromActiveScript()
{
	BuildIdentifier = GetCurrentBuildIdentifier();

	int32 ModuleCount = Engine->GetModuleCount();
	Modules.Reserve(ModuleCount);
	for (int32 i = 0; i < ModuleCount; ++i)
	{
		asCModule* Module = (asCModule*)Engine->GetModuleByIndex(i);
		ModuleDesc = FAngelscriptManager::Get().GetModule(Module);

		FString ModuleName = Module->GetName();
		Modules.FindOrAdd(ModuleName).InitFrom(*this, Module);
	}
}

void FAngelscriptPrecompiledData::Save(const FString& Filename)
{
	TArray<uint8> Data;
	FMemoryWriter Writer(Data, true);
	Writer.SetIsPersistent(true);
	Writer.SetWantBinaryPropertySerialization(true);

	Writer << *this;

	FFileHelper::SaveArrayToFile(Data, *Filename);
}

void FAngelscriptPrecompiledData::Load(const FString& Filename)
{
	FFileHelper::LoadFileToArray(LoadedData, *Filename);

	FMemoryReaderWithPtr Reader(LoadedData);
	Reader.SetIsPersistent(true);
	Reader.SetWantBinaryPropertySerialization(true);

	Reader << *this;
}

void FAngelscriptPrecompiledData::ApplyJITToTemplateTypes()
{
	// Pre-lookup all template factory guids since we will need them
	for (auto Elem : TemplateFactoryGuids)
	{
		asCScriptFunction* Function = GetFunction(Elem.Value, false);
		checkf(Function, TEXT("Missing template factory reference."));

		ProcessedFunctionToGuid.Add(Function, Elem.Key);
	}

	// Redo JIT compilation on all template instantiations we already created
	for (int32 i = 0, Count = Engine->templateInstanceTypes.GetLength(); i < Count; ++i)
	{
		auto* InstType = Engine->templateInstanceTypes[i];
		for (int32 n = 0, FuncCount = InstType->beh.constructors.GetLength(); n < FuncCount; ++n)
		{
			auto* Func = Engine->scriptFunctions[InstType->beh.constructors[n]];
			if (Func->funcType == asFUNC_SCRIPT)
				Func->JITCompile();
		}
		for (int32 n = 0, FuncCount = InstType->beh.factories.GetLength(); n < FuncCount; ++n)
		{
			auto* Func = Engine->scriptFunctions[InstType->beh.factories[n]];
			if (Func->funcType == asFUNC_SCRIPT)
				Func->JITCompile();
		}
	}
}

FGuid FAngelscriptPrecompiledData::CreateFunctionGuid(asIScriptFunction* Function)
{
	FGuid* Found = ProcessedFunctionToGuid.Find(Function);
	if (Found != nullptr)
		return *Found;

	FGuid Guid = FGuid::NewGuid();
	ProcessedFunctionToGuid.Add(Function, Guid);
	return Guid;
}

bool FAngelscriptPrecompiledData::GetGuidForFunction(asIScriptFunction* Function, FGuid& OutGuid)
{
	FGuid* Found = ProcessedFunctionToGuid.Find(Function);
	if (Found == nullptr)
		return false;

	OutGuid = *Found;
	return true;
}

void FAngelscriptPrecompiledData::MapFunctionGuid(asIScriptFunction* Function, const FGuid& Guid)
{
	ProcessedFunctionToGuid.Add(Function, Guid);
}

void FAngelscriptPrecompiledData::StoreTemplateFactoryGuid(asIScriptFunction* Function, const FGuid& Guid)
{
	TemplateFactoryGuids.Add(Guid, ReferenceFunction(Function));
}

TArray<TSharedRef<FAngelscriptModuleDesc>> FAngelscriptPrecompiledData::GetModulesToCompile()
{
	TArray<TSharedRef<FAngelscriptModuleDesc>> ModuleDescs;
	TMap<FString, TSharedPtr<FAngelscriptModuleDesc>> ModuleDescByName;
	FString ScriptRootDir = FAngelscriptManager::GetScriptRootDirectory();

	struct FDelayCompose
	{
		TSharedPtr<FAngelscriptClassDesc> ClassDesc;
		FStringInArchive ModuleName;
		FStringInArchive ClassName;
	};
	TArray<FDelayCompose> ComposeLookupClasses;

	for (auto Elem : Modules)
	{
		FAngelscriptPrecompiledModule& Module = Elem.Value;

		ModuleDesc = MakeShared<FAngelscriptModuleDesc>();
		ModuleDesc->ModuleName = Module.ModuleName.UnrealString();
		ModuleDesc->CodeHash = Module.CodeHash;

		// * Look up all imported modules that this relies on
		for (FStringInArchive& ImportStr : Module.ImportedModules)
			ModuleDesc->ImportedModules.Add(ImportStr.UnrealString());

		// * Add the statics class for this module
		TSharedPtr<FAngelscriptClassDesc> StaticsClass;
		if (Module.StaticsClassName.Len() != 0)
		{
			StaticsClass = MakeShared<FAngelscriptClassDesc>();
			StaticsClass->ClassName = Module.StaticsClassName.UnrealString();
			StaticsClass->SuperClass = TEXT("UObject");
			StaticsClass->bIsStaticsClass = true;
			StaticsClass->bSuperIsCodeClass = true;
			StaticsClass->CodeSuperClass = UObject::StaticClass();
			StaticsClass->Meta.Add(TEXT("NotBlueprintable"), TEXT("true"));
			StaticsClass->Meta.Add(TEXT("IsBlueprintBase"), TEXT("false"));

			ModuleDesc->Classes.Add(StaticsClass.ToSharedRef());
		}

		// * Add static functions that were in the pre-processor
		for (FAngelscriptPrecompiledFunction& GlobalFunction : Module.Functions)
		{
			auto NewFunction = GlobalFunction.MakeDesc();
			if (NewFunction.IsValid())
				StaticsClass->Methods.Add(NewFunction.ToSharedRef());
		}

		// * Add classes that were in the pre-processor
		for (FAngelscriptPrecompiledClass& Class : Module.Classes)
		{
			if (!Class.bIsInPreprocessor)
				continue;

			ClassDesc = MakeShared<FAngelscriptClassDesc>();
			ClassDesc->ClassName = Class.ClassName.UnrealString();
			ClassDesc->SuperClass = Class.SuperClass.UnrealString();
			ClassDesc->bSuperIsCodeClass = Class.bSuperIsCodeClass;

			if(Class.CodeSuperClass.Len() != 0)
			{
				ClassDesc->CodeSuperClass = FindObject<UClass>(nullptr, ANSI_TO_TCHAR(*Class.CodeSuperClass));
				check(ClassDesc->CodeSuperClass != nullptr);
			}

			ClassDesc->bAbstract = Class.bAbstract;
			ClassDesc->ConfigName = Class.ConfigName.UnrealString();
			ClassDesc->bIsStruct = (Class.Flags & asOBJ_VALUE) != 0;
			ClassDesc->StaticClassGlobalVariableName = Class.StaticClassGlobalVariableName.UnrealString();
			ClassDesc->bPlaceable = Class.bPlaceable;

			if (Class.ComposeOntoClassModule.Len() != 0)
				ComposeLookupClasses.Add({ ClassDesc, Class.ComposeOntoClassModule, Class.ComposeOntoClassName });

			for (int32 i = 0, MetaCount = Class.MetaSpec.Num(); i < MetaCount; ++i)
			{
				ClassDesc->Meta.Add(
					ANSI_TO_TCHAR(*Class.MetaSpec[i]),
					Class.MetaValues[i].UnrealString()
				);
			}

			// * Add properties into the class
			for (FAngelscriptPrecompiledProperty& Property : Class.Properties)
			{
				if (!Property.bIsUProperty)
					continue;

				PropertyDesc = MakeShared<FAngelscriptPropertyDesc>();
				PropertyDesc->PropertyName = Property.Name.UnrealString();

				for (int32 i = 0, MetaCount = Property.MetaSpec.Num(); i < MetaCount; ++i)
				{
					PropertyDesc->Meta.Add(
						ANSI_TO_TCHAR(*Property.MetaSpec[i]),
						Property.MetaValues[i].UnrealString()
					);
				}

				PropertyDesc->bBlueprintReadable = Property.bBlueprintReadable;
				PropertyDesc->bBlueprintWritable = Property.bBlueprintWritable;
				PropertyDesc->bVisible = Property.bVisible;
				PropertyDesc->bEditableOnDefaults = Property.bEditableOnDefaults;
				PropertyDesc->bEditableOnInstance = Property.bEditableOnInstance;
				PropertyDesc->bInstancedReference = Property.bInstancedReference;
				PropertyDesc->bAdvancedDisplay = Property.bAdvancedDisplay;
				PropertyDesc->bTransient = Property.bTransient;
				PropertyDesc->bReplicated = Property.bReplicated;
				if (Property.bReplicated)
				{
					PropertyDesc->ReplicationCondition = (ELifetimeCondition)Property.ReplicationCondition;
					PropertyDesc->bRepNotify = Property.bRepNotify;
				}
				PropertyDesc->bConfig = Property.bConfig;

				ClassDesc->Properties.Add(PropertyDesc.ToSharedRef());
			}

			// * Add functions into the class
			for (FAngelscriptPrecompiledFunction& Function : Class.Methods)
			{
				auto NewFunction = Function.MakeDesc();
				if(NewFunction.IsValid())
					ClassDesc->Methods.Add(NewFunction.ToSharedRef());
			}

			ModuleDesc->Classes.Add(ClassDesc.ToSharedRef());
		}

		// * Add delegate descriptors for this module
		for (FStringInArchive& Event : Module.DeclaredEvents)
		{
			auto DelegateDesc = MakeShared<FAngelscriptDelegateDesc>();
			DelegateDesc->DelegateName = Event.UnrealString();
			DelegateDesc->bIsMulticast = true;
			ModuleDesc->Delegates.Add(DelegateDesc);
		}

		for (FStringInArchive& Delegate : Module.DeclaredDelegates)
		{
			auto DelegateDesc = MakeShared<FAngelscriptDelegateDesc>();
			DelegateDesc->DelegateName = Delegate.UnrealString();
			DelegateDesc->bIsMulticast = false;
			ModuleDesc->Delegates.Add(DelegateDesc);
		}

		ModuleDescs.Add(ModuleDesc.ToSharedRef());
		ModuleDescByName.Add(ModuleDesc->ModuleName, ModuleDesc);
	}

	// Do delayed lookups for all composable types
	for (FDelayCompose& Elem : ComposeLookupClasses)
	{
		auto* ComposeToModule = ModuleDescByName.Find(Elem.ModuleName.UnrealString());
		check(ComposeToModule);

		auto ComposeToClass = (*ComposeToModule)->GetClass(Elem.ClassName.UnrealString());
		check(ComposeToClass.IsValid());

		Elem.ClassDesc->ComposeOntoClass = ComposeToClass;
	}

	return ModuleDescs;
}

TSharedPtr<FAngelscriptFunctionDesc> FAngelscriptPrecompiledFunction::MakeDesc() const
{
	if (!bIsUFunction)
		return nullptr;

	auto FunctionDesc = MakeShared<FAngelscriptFunctionDesc>();
	FunctionDesc->FunctionName = UnrealFunctionName.UnrealString();
	FunctionDesc->ScriptFunctionName = FunctionName.UnrealString();

	for (int32 i = 0, MetaCount = MetaSpec.Num(); i < MetaCount; ++i)
	{
		FunctionDesc->Meta.Add(
			ANSI_TO_TCHAR(*MetaSpec[i]),
			MetaValues[i].UnrealString()
		);
	}

	FunctionDesc->bBlueprintCallable = bBlueprintCallable;
	FunctionDesc->bBlueprintOverride = bBlueprintOverride;
	FunctionDesc->bBlueprintEvent = bBlueprintEvent;
	FunctionDesc->bBlueprintPure = bBlueprintPure;
	FunctionDesc->bNetFunction = bNetFunction;
	FunctionDesc->bNetMulticast = bNetMulticast;
	FunctionDesc->bNetClient = bNetClient;
	FunctionDesc->bNetServer = bNetServer;
	FunctionDesc->bUnreliable = bUnreliable;
	FunctionDesc->bBlueprintAuthorityOnly = bBlueprintAuthorityOnly;
	FunctionDesc->bCanOverrideEvent = bCanOverrideEvent;
	FunctionDesc->bDevFunction = bDevFunction;
	FunctionDesc->bIsStatic = bIsStatic;
	FunctionDesc->bIsConstMethod = bIsConstMethod;

	return FunctionDesc;
}