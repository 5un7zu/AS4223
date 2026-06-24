#pragma once
#include "CoreMinimal.h"
#include "AngelscriptStaticJIT.h"
#include "StaticJIT/StringInArchive.h"
#include "StaticJIT/PrecompiledDataAllocator.h"
#include "AngelscriptManager.h"

struct FAngelscriptPrecompiledData;

struct FAngelscriptPrecompiledReference
{
	int64 OldReference = 0;

	bool IsNull() const
	{
		return OldReference == 0;
	}

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledReference& Data)
	{
		Ar << Data.OldReference;
		return Ar;
	}
};

struct FAngelscriptPrecompiledDataType
{
	bool bIsReference = false;
	bool bIsObjectConst = false;
	bool bIsObjectHandle = false;
	bool bIsConstHandle = false;
	bool bIsAuto = false;
	bool bIfHandleThenConst = false;

	FAngelscriptPrecompiledReference TypeInfo;
	int32 TokenType = -1;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledDataType& Data)
	{
		Ar << Data.bIsReference;
		Ar << Data.bIsObjectConst;
		Ar << Data.bIsObjectHandle;
		Ar << Data.bIsConstHandle;
		Ar << Data.bIsAuto;
		Ar << Data.bIfHandleThenConst;
		Ar << Data.TypeInfo;
		Ar << Data.TokenType;
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCDataType& DataType);
	void Create(FAngelscriptPrecompiledData& Context, class asCDataType& DataType) const;
};

struct FAngelscriptPrecompiledFunctionSignature
{
	FStringInArchive Name;
	FStringInArchive Namespace;
	TArray<FAngelscriptPrecompiledDataType, TPrecompiledAllocator<>> ParameterTypes;
	TArray<int32, TPrecompiledAllocator<>> ParameterFlags;
	TArray<FStringInArchive, TPrecompiledAllocator<>> ParameterDefaultArgs;
	FAngelscriptPrecompiledDataType ReturnType;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledFunctionSignature& Data)
	{
		Ar << Data.Name;
		Ar << Data.Namespace;
		Ar << Data.ParameterTypes;
		Ar << Data.ParameterFlags;
		Ar << Data.ParameterDefaultArgs;
		Ar << Data.ReturnType;
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCScriptFunction* Function);
	void Create(FAngelscriptPrecompiledData& Context, struct FAppliedFunctionSignature& OutSignature) const;
};

struct FAngelscriptPrecompiledFunction
{
	// Angelscript data
	FStringInArchive FunctionName;
	FStringInArchive Namespace;
	FAngelscriptPrecompiledDataType ReturnType;
	TArray<FAngelscriptPrecompiledDataType, TPrecompiledAllocator<>> ParameterTypes;
	TArray<FStringInArchive, TPrecompiledAllocator<>> ParameterNames;
	TArray<int32, TPrecompiledAllocator<>> ParameterFlags;
	TArray<FStringInArchive, TPrecompiledAllocator<>> ParameterDefaultArgs;
	int32 FunctionTraits;
	TArray<int32, TPrecompiledAllocator<>> ByteCode;
	int32 VariableSpace = -1;
	TArray<FAngelscriptPrecompiledReference, TPrecompiledAllocator<>> ObjVariableTypes;
	TArray<int32, TPrecompiledAllocator<>> ObjVariablePos;
	int32 ObjVariablesOnHeap = -1;
	TArray<int32, TPrecompiledAllocator<>> VariableInfoProgramPos;
	TArray<int32, TPrecompiledAllocator<>> VariableInfoOffset;
	TArray<int32, TPrecompiledAllocator<>> VariableInfoOption;
	int32 StackNeeded = -1;
	FGuid Guid;
	int32 DeclaredAt = 0;
	TArray<int32, TPrecompiledAllocator<>> LineNumbers;

	// Preprocessor data
	bool bIsUFunction = false;
	FStringInArchive UnrealFunctionName;
	TArray<FStringInArchive, TPrecompiledAllocator<>> MetaSpec;
	TArray<FStringInArchive, TPrecompiledAllocator<>> MetaValues;
	bool bBlueprintCallable;
	bool bBlueprintOverride;
	bool bBlueprintEvent;
	bool bBlueprintPure;
	bool bNetFunction;
	bool bNetMulticast;
	bool bNetClient;
	bool bNetServer;
	bool bUnreliable;
	bool bBlueprintAuthorityOnly;
	bool bCanOverrideEvent;
	bool bDevFunction;
	bool bIsStatic;
	bool bIsConstMethod;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledFunction& Data)
	{
		Ar << Data.FunctionName;
		Ar << Data.Namespace;
		Ar << Data.ReturnType;
		Ar << Data.ParameterTypes;
		Ar << Data.ParameterNames;
		Ar << Data.ParameterFlags;
		Ar << Data.ParameterDefaultArgs;
		Ar << Data.FunctionTraits;
		Ar << Data.ByteCode;
		Ar << Data.VariableSpace;
		Ar << Data.ObjVariableTypes;
		Ar << Data.ObjVariablePos;
		Ar << Data.ObjVariablesOnHeap;
		Ar << Data.VariableInfoProgramPos;
		Ar << Data.VariableInfoOffset;
		Ar << Data.VariableInfoOption;
		Ar << Data.StackNeeded;
		Ar << Data.Guid;
		Ar << Data.DeclaredAt;
		Ar << Data.LineNumbers;

		Ar << Data.bIsUFunction;
		if (Data.bIsUFunction)
		{
			Ar << Data.UnrealFunctionName;
			Ar << Data.MetaSpec;
			Ar << Data.MetaValues;
			Ar << Data.bBlueprintCallable;
			Ar << Data.bBlueprintOverride;
			Ar << Data.bBlueprintEvent;
			Ar << Data.bBlueprintPure;
			Ar << Data.bNetFunction;
			Ar << Data.bNetMulticast;
			Ar << Data.bNetClient;
			Ar << Data.bNetServer;
			Ar << Data.bUnreliable;
			Ar << Data.bBlueprintAuthorityOnly;
			Ar << Data.bCanOverrideEvent;
			Ar << Data.bDevFunction;
			Ar << Data.bIsStatic;
			Ar << Data.bIsConstMethod;
		}
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCModule* Module, class asCScriptFunction* Function);

	asCScriptFunction* Create(FAngelscriptPrecompiledData& Context, class asCModule* Module) const;
	void Process(FAngelscriptPrecompiledData& Context, asCScriptFunction* Function) const;

	TSharedPtr<FAngelscriptFunctionDesc> MakeDesc() const;
};

struct FAngelscriptPrecompiledProperty
{
	// Angelscript data
	FStringInArchive Name;
	FAngelscriptPrecompiledDataType Type;
	int32 ByteOffset;
	bool bIsPrivate = false;
	bool bIsProtected = false;

	// Preprocessor data
	bool bIsUProperty;
	TArray<FStringInArchive, TPrecompiledAllocator<>> MetaSpec;
	TArray<FStringInArchive, TPrecompiledAllocator<>> MetaValues;
	bool bBlueprintReadable;
	bool bBlueprintWritable;
	bool bVisible;
	bool bEditableOnDefaults;
	bool bEditableOnInstance;
	bool bInstancedReference;
	bool bAdvancedDisplay;
	bool bTransient;
	bool bReplicated;
	int32 ReplicationCondition;
	bool bRepNotify;
	bool bConfig;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledProperty& Data)
	{
		Ar << Data.Name;
		Ar << Data.Type;
		Ar << Data.ByteOffset;
		Ar << Data.bIsPrivate;
		Ar << Data.bIsProtected;

		Ar << Data.bIsUProperty;
		if (Data.bIsUProperty)
		{
			Ar << Data.MetaSpec;
			Ar << Data.MetaValues;
			Ar << Data.bBlueprintReadable;
			Ar << Data.bBlueprintWritable;
			Ar << Data.bVisible;
			Ar << Data.bEditableOnDefaults;
			Ar << Data.bEditableOnInstance;
			Ar << Data.bInstancedReference;
			Ar << Data.bAdvancedDisplay;
			Ar << Data.bTransient;
			Ar << Data.bReplicated;
			if (Data.bReplicated)
			{
				Ar << Data.ReplicationCondition;
				Ar << Data.bRepNotify;
			}
			Ar << Data.bConfig;
		}
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCObjectProperty* Property);
	class asCObjectProperty* Create(FAngelscriptPrecompiledData& Context) const;
};

struct FAngelscriptPrecompiledClass
{
	// Angelscript data
	FStringInArchive ClassName;
	FStringInArchive Namespace;
	int32 Size;
	int32 Alignment;
	int32 BasePropertyOffset;
	int32 Flags;
	TArray<FAngelscriptPrecompiledProperty, TPrecompiledAllocator<>> Properties;
	TArray<FAngelscriptPrecompiledFunction, TPrecompiledAllocator<>> Methods;
	TArray<int32, TPrecompiledAllocator<>> MethodTable;
	FAngelscriptPrecompiledReference DerivedFrom;
	FAngelscriptPrecompiledReference ShadowType;
	TArray<FAngelscriptPrecompiledReference, TPrecompiledAllocator<>> Behaviors;
	TArray<FAngelscriptPrecompiledFunction, TPrecompiledAllocator<>> Constructors;
	TArray<FAngelscriptPrecompiledFunction, TPrecompiledAllocator<>> Factories;

	// Preprocessor data
	bool bIsInPreprocessor;
	FStringInArchive SuperClass;
	FStringInArchive CodeSuperClass;
	bool bSuperIsCodeClass;
	bool bIsStaticsClass;
	bool bAbstract;
	FStringInArchive ConfigName;
	FStringInArchive StaticClassGlobalVariableName;
	bool bPlaceable;
	TArray<FStringInArchive, TPrecompiledAllocator<>> MetaSpec;
	TArray<FStringInArchive, TPrecompiledAllocator<>> MetaValues;
	FStringInArchive ComposeOntoClassModule;
	FStringInArchive ComposeOntoClassName;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledClass& Data)
	{
		Ar << Data.ClassName;
		Ar << Data.Namespace;
		Ar << Data.Size;
		Ar << Data.Alignment;
		Ar << Data.BasePropertyOffset;
		Ar << Data.Flags;
		Ar << Data.Properties;
		Ar << Data.Methods;
		Ar << Data.MethodTable;
		Ar << Data.DerivedFrom;
		Ar << Data.ShadowType;
		Ar << Data.Behaviors;
		Ar << Data.Constructors;
		Ar << Data.Factories;

		Ar << Data.bIsInPreprocessor;
		if (Data.bIsInPreprocessor)
		{
			Ar << Data.SuperClass;
			Ar << Data.CodeSuperClass;
			Ar << Data.bSuperIsCodeClass;
			Ar << Data.bAbstract;
			Ar << Data.ConfigName;
			Ar << Data.StaticClassGlobalVariableName;
			Ar << Data.bPlaceable;
			Ar << Data.MetaSpec;
			Ar << Data.MetaValues;
			Ar << Data.ComposeOntoClassModule;
			Ar << Data.ComposeOntoClassName;
		}
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCModule* Module, class asCObjectType* Type);

	asCObjectType* Create(FAngelscriptPrecompiledData& Context, class asCModule* Module) const;
	void ProcessProperties(FAngelscriptPrecompiledData& Context, asCObjectType* Type) const;
	void PreProcessFunctions(FAngelscriptPrecompiledData& Context, asCObjectType* Type) const;
	void ProcessFunctions(FAngelscriptPrecompiledData& Context, asCObjectType* Type) const;
};

struct FAngelscriptPrecompiledEnum
{
	FStringInArchive Name;
	FStringInArchive Namespace;
	TArray<FStringInArchive, TPrecompiledAllocator<>> EnumNames;
	TArray<int32, TPrecompiledAllocator<>> EnumValues;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledEnum& Data)
	{
		Ar << Data.Name;
		Ar << Data.Namespace;
		Ar << Data.EnumNames;
		Ar << Data.EnumValues;
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCModule* Module, class asCEnumType* Type);
	class asCEnumType* Create(FAngelscriptPrecompiledData& Context, class asCModule* Module) const;
};

struct FAngelscriptPrecompiledGlobalVariable
{
	FStringInArchive Name;
	FStringInArchive Namespace;
	FAngelscriptPrecompiledDataType Type;
	bool bHasInitFunction = false;
	FAngelscriptPrecompiledFunction InitFunc;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledGlobalVariable& Data)
	{
		Ar << Data.Name;
		Ar << Data.Namespace;
		Ar << Data.Type;
		Ar << Data.bHasInitFunction;
		Ar << Data.InitFunc;
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCModule* Module, class asCGlobalProperty* Property);
	class asCGlobalProperty* Create(FAngelscriptPrecompiledData& Context, class asCModule* Module) const;
	void Process(FAngelscriptPrecompiledData& Context, class asCModule* Module, class asCGlobalProperty* Property) const;
};

struct FAngelscriptPrecompiledFunctionImport
{
	FStringInArchive ImportedFromModule;
	FAngelscriptPrecompiledFunctionSignature Signature;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledFunctionImport& Data)
	{
		Ar << Data.ImportedFromModule;
		Ar << Data.Signature;
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCModule* Module, struct sBindInfo* BindInfo);
	void AddToModule(FAngelscriptPrecompiledData& Context, class asCModule* Module) const;
};

struct FAngelscriptPrecompiledModule
{
	FStringInArchive ModuleName;
	TArray<FAngelscriptPrecompiledFunction, TPrecompiledAllocator<>> Functions;
	TArray<FAngelscriptPrecompiledClass, TPrecompiledAllocator<>> Classes;
	TArray<FAngelscriptPrecompiledEnum, TPrecompiledAllocator<>> Enums;
	TArray<FAngelscriptPrecompiledGlobalVariable, TPrecompiledAllocator<>> GlobalVariables;
	TArray<FAngelscriptPrecompiledFunctionImport, TPrecompiledAllocator<>> FunctionImports;

	int64 CodeHash = 0;
	TArray<FStringInArchive, TPrecompiledAllocator<>> ImportedModules;
	FStringInArchive StaticsClassName;
	TArray<FStringInArchive, TPrecompiledAllocator<>> DeclaredEvents;
	TArray<FStringInArchive, TPrecompiledAllocator<>> DeclaredDelegates;
	FStringInArchive ScriptRelativeFilename;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledModule& Data)
	{
		Ar << Data.ModuleName;
		Ar << Data.Functions;
		Ar << Data.Classes;
		Ar << Data.Enums;
		Ar << Data.GlobalVariables;
		Ar << Data.FunctionImports;
		Ar << Data.CodeHash;
		Ar << Data.ImportedModules;
		Ar << Data.StaticsClassName;
		Ar << Data.DeclaredEvents;
		Ar << Data.DeclaredDelegates;
		Ar << Data.ScriptRelativeFilename;
		return Ar;
	}

	void InitFrom(FAngelscriptPrecompiledData& Context, class asCModule* Module);
	void ApplyToModule(FAngelscriptPrecompiledData& Context, class asIScriptModule* Module) const;
};

struct FAngelscriptTypeReference
{
	FStringInArchive Name;
	FStringInArchive Module;
	FStringInArchive Namespace;
	TArray<FAngelscriptPrecompiledDataType, TPrecompiledAllocator<>> SubTypes;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptTypeReference& Data)
	{
		Ar << Data.Name;
		Ar << Data.Module;
		Ar << Data.Namespace;
		Ar << Data.SubTypes;
		return Ar;
	}
};

struct FAngelscriptFunctionReference
{
	FStringInArchive Name;
	FStringInArchive Module;
	FStringInArchive Namespace;
	bool bIsConst = false;
	bool bIsImportedDecl = false;
	bool bIsVirtual = false;
	bool bIsMethod = false;
	FAngelscriptPrecompiledReference ObjectType;
	TArray<FAngelscriptPrecompiledDataType> ParameterTypes;
	FAngelscriptPrecompiledDataType ReturnType;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptFunctionReference& Data)
	{
		Ar << Data.Name;
		Ar << Data.Module;
		Ar << Data.Namespace;
		Ar << Data.bIsConst;
		Ar << Data.bIsImportedDecl;
		Ar << Data.bIsVirtual;
		Ar << Data.bIsMethod;
		Ar << Data.ObjectType;
		Ar << Data.ParameterTypes;
		Ar << Data.ReturnType;
		return Ar;
	}

	bool MatchesSignature(FAngelscriptPrecompiledData& Context, class asCScriptFunction* Function) const;
};

struct FAngelscriptGlobalReference
{
	FStringInArchive Name;
	FStringInArchive Module;
	FStringInArchive Namespace;
	bool bIsString = false;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptGlobalReference& Data)
	{
		Ar << Data.Name;
		Ar << Data.Module;
		Ar << Data.Namespace;
		Ar << Data.bIsString;
		return Ar;
	}
};

struct FAngelscriptPrecompiledData
{
	// Saved data
	TMap<FString, FAngelscriptPrecompiledModule> Modules;
	TMap<int64, FAngelscriptTypeReference> TypeReferences;
	TMap<int, int64> TypeIdReferenceToPointer;
	TMap<int64, FAngelscriptFunctionReference> FunctionReferences;
	TMap<int, int64> FunctionIdReferenceToPointer;
	TMap<int64, FAngelscriptGlobalReference> GlobalReferences;
	int32 BuildIdentifier = -1;
	TMap<FGuid, FAngelscriptPrecompiledReference> TemplateFactoryGuids;

	// We keep the original loaded data so we can reference strings inside it
	TArray<uint8> LoadedData;
	FMemMark AllocMark;

	inline friend FArchive& operator<<(FArchive& Ar, FAngelscriptPrecompiledData& Data)
	{
		Ar << Data.BuildIdentifier;
		Ar << Data.Modules;
		Ar << Data.TypeReferences;
		Ar << Data.TypeIdReferenceToPointer;
		Ar << Data.FunctionReferences;
		Ar << Data.FunctionIdReferenceToPointer;
		Ar << Data.GlobalReferences;
		Ar << Data.TemplateFactoryGuids;
		return Ar;
	}

	FAngelscriptPrecompiledData(asIScriptEngine* InEngine);
	~FAngelscriptPrecompiledData();

	void InitFromActiveScript();

	int32 GetCurrentBuildIdentifier();
	bool IsValidForCurrentBuild();

	void Save(const FString& Filename);
	void Load(const FString& Filename);

	void ApplyJITToTemplateTypes();

	struct asSNameSpace* GetNamespace(const FStringInArchive& Namespace);
	void AddRefTo(const class asCDataType& DataType);

	// Serve loaded data that would normally come from preprocessor
	TArray<TSharedRef<FAngelscriptModuleDesc>> GetModulesToCompile();

	// Processed function guid maps
	TMap<asIScriptFunction*, FGuid> ProcessedFunctionToGuid;

	FGuid CreateFunctionGuid(asIScriptFunction* Function);
	void MapFunctionGuid(asIScriptFunction* Function, const FGuid& Guid);
	void StoreTemplateFactoryGuid(asIScriptFunction* Function, const FGuid& Guid);

	bool GetGuidForFunction(asIScriptFunction* Function, FGuid& OutGuid);

	// Context state and reference maps
	asCScriptEngine* Engine = nullptr;
	TMap<int64, void*> CachedPointerReferences;
	TMap<int, void*> CachedFunctionIdReferences;
	TMap<int, int> CachedTypeIdReferences;

	int32 ScriptSectionIdx = -1;
	TSharedPtr<FAngelscriptModuleDesc> ModuleDesc;
	TSharedPtr<FAngelscriptClassDesc> ClassDesc;
	TSharedPtr<FAngelscriptPropertyDesc> PropertyDesc;
	TSharedPtr<FAngelscriptFunctionDesc> FunctionDesc;

	// References
	FAngelscriptPrecompiledReference ReferenceTypeInfo(class asITypeInfo* TypeInfo);
	class asCTypeInfo* GetTypeInfo(const FAngelscriptPrecompiledReference& Reference, bool bAddRef = false);

	FAngelscriptPrecompiledReference ReferenceTypeId(int TypeId);
	int GetTypeId(const FAngelscriptPrecompiledReference& Reference, bool bAddRef = false);

	FAngelscriptPrecompiledReference ReferenceFunction(class asIScriptFunction* Function);
	class asCScriptFunction* GetFunction(const FAngelscriptPrecompiledReference& Reference, bool bAddRef = false);

	FAngelscriptPrecompiledReference ReferenceFunctionId(int FunctionId);
	int GetFunctionId(const FAngelscriptPrecompiledReference& Reference, bool bAddRef = false);

	FAngelscriptPrecompiledReference ReferenceGlobalVariable(void* Pointer);
	void* GetGlobalVariable(const FAngelscriptPrecompiledReference& Reference, class asCGlobalProperty** OutProperty = nullptr);
};
