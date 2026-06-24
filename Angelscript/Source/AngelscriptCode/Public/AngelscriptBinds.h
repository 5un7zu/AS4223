#pragma once

#include "CoreMinimal.h"
#include "UObject/Class.h"

// Unfortunately we need Angelscript here, since we need access
// to asSMethodPtr to make the template magic work.
// Dependency inversion on the bind event means we 
// don't really include this file outside the Binds folder
// though, thankfully.
#include "AngelscriptInclude.h"
#include "AngelscriptBindDatabase.h"
#include "AngelscriptBindString.h"
#include "AngelscriptType.h"
#include "StaticJIT/StaticJITBinds.h"

// Need to disable some casting warnings. Trust us MSVC we know what we're doing
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4191)
#endif

#ifdef _MSC_VER
#define CDECL __cdecl
#else
#define CDECL
#endif

#if AS_CAN_GENERATE_JIT
#define METHODPR(Ret,Cls,Name,Args) ((Ret(Cls::*)Args)&Cls::Name), #Cls, #Name, false
#define METHODPR_TRIVIAL(Ret,Cls,Name,Args) ((Ret(Cls::*)Args)&Cls::Name), #Cls, #Name, true
#define METHOD(Cls,Name) (&Cls::Name), #Cls, #Name, false
#define METHOD_TRIVIAL(Cls,Name) (&Cls::Name), #Cls, #Name, true
#define FUNCPR(Ret,Name,Args) ((Ret(*)Args)&Name), #Name, false
#define FUNCPR_TRIVIAL(Ret,Name,Args) ((Ret(*)Args)&Name), #Name, true
#define FUNC(Name) (&Name), #Name, false
#define FUNC_TRIVIAL(Name) (&Name), #Name, true
#else
#define METHODPR(Ret,Cls,Name,Args) ((Ret(Cls::*)Args)&Cls::Name)
#define METHODPR_TRIVIAL(Ret,Cls,Name,Args) ((Ret(Cls::*)Args)&Cls::Name)
#define METHOD(Cls,Name) (&Cls::Name)
#define METHOD_TRIVIAL(Cls,Name) (&Cls::Name)
#define FUNCPR(Ret,Name,Args) ((Ret(*)Args)&Name)
#define FUNCPR_TRIVIAL(Ret,Name,Args) ((Ret(*)Args)&Name)
#define FUNC(Name) (&Name)
#define FUNC_TRIVIAL(Name) (&Name)
#endif

/* Template metamagic for determining function pointer type from lambda. */
template<class> struct TRemoveFuncConst;
template<class Value, class... Args>
struct TRemoveFuncConst<Value(Args...)>
{
	using Type = Value(CDECL *)(Args...);
};

template<class Value, class... Args>
struct TRemoveFuncConst<Value(Args...) const>
{
	using Type = Value(CDECL *)(Args...);
};

template< class > struct TRemoveMethodPtr;
template< class C, class T > struct TRemoveMethodPtr< T C::* >
{
	typedef typename TRemoveFuncConst<T>::Type Type;
};

template< class T > struct TLambdaFuncPtr
{
	typedef typename TRemoveMethodPtr< decltype(&T::operator()) >::Type Type;
};

struct FBindFlags
{
	bool bPOD = false;
	bool bTemplate = false;
	FBindString TemplateType;
	int Alignment = -1;
	int ExtraFlags = 0;
};

struct FSystemFunctionArgument
{
	FBindString Name;
	FBindString DefaultValue;
	FAngelscriptTypeUsage Type;
	bool bReference = false;
	bool bConst = false;
};

struct FSystemFunctionBind
{
	FBindString Name;
	FAngelscriptTypeUsage ReturnType;
	TArray<FSystemFunctionArgument, TInlineAllocator<4>> Arguments;
	bool bConst = false;
	FBindString Namespace;
	TSharedPtr<FAngelscriptType> ObjectType;
};

struct ANGELSCRIPTCODE_API FAngelscriptBinds
{
	/* 
	* Class-specific binding.
	*/
	static FAngelscriptBinds ReferenceClass(FBindString Name);
	static FAngelscriptBinds ExistingClass(FBindString Name);

	template<typename T>
	static FAngelscriptBinds ValueClass(FBindString Name, FBindFlags Flags)
	{
		if (Flags.Alignment == -1)
			Flags.Alignment = alignof(T);
		Flags.ExtraFlags |= asGetTypeTraits<T>();
		return ValueClass(Name, Flags, sizeof(T));
	}

	static FAngelscriptBinds ValueClass(FBindString Name, UScriptStruct* StructType, FBindFlags Flags)
	{
		/*
		* NOTE: std::is_trivially_copy_constructible() is weird on MVSC compiler.
		* it returns false when the type has a non-trivial destructor, even if the
		* copy constructor is in fact trivial (ie not user specified).
		*
		* Unfortunately, types are passed in registers even if they have a non-trivial
		* destructor, it only checks for trivial copy-constructors, so we have no way
		* of detecting the _K flag to angelscript properly :/
		*
		*  This will break if a small struct has no user-declared copy-constructor,
		*  but does have a user-declared destructor, because MSVC will pass it in 
		*  a register, but angelscript thinks it should go on the stack.
		*/

		auto* Ops = StructType->GetCppStructOps();
		Flags.ExtraFlags |= GetStructFlags(StructType);
		if (Flags.Alignment == -1)
			Flags.Alignment = StructType->GetMinAlignment() ;
		return ValueClass(Name, Flags, Ops->GetSize());
	}

	static FAngelscriptBinds ValueClass(FBindString Name, SIZE_T Size, FBindFlags Flags)
	{
		Flags.ExtraFlags |= asOBJ_APP_CLASS_CDAK;
		return ValueClass(Name, Flags, Size);
	}

	static int GetStructFlags(UScriptStruct* StructType);

	template<typename C, typename Value, typename... Args>
	inline void Method(FBindString Signature, Value(C::*Fun)(Args...), void* UserData = nullptr)
	{
		return BindMethod(Signature, asSMethodPtr<sizeof(void(C::*)())>::Convert((void(C::*)())(Fun)), UserData);
	}

	template<typename C, typename Value, typename... Args>
	inline void Method(FBindString Signature, Value(C::*Fun)(Args...)const, void* UserData = nullptr)
	{
		return BindMethod(Signature, asSMethodPtr<sizeof(void(C::*)())>::Convert((void(C::*)())(Fun)), UserData);
	}

	template<typename Value, typename... Args>
	inline int Method(FBindString Signature, Value(CDECL *fun)(Args...), void* UserData = nullptr)
	{
		return BindExternMethod(Signature, asFUNCTION(fun), UserData);
	}

	template<typename C, typename Value, typename... Args>
	inline void Method(FBindString Signature, Value(C::*Fun)(Args...)const, FBindString MethodClass, FBindString MethodName, bool bTrivial, void* UserData = nullptr)
	{
		BindMethod(Signature, asSMethodPtr<sizeof(void(C::*)())>::Convert((void(C::*)())(Fun)), UserData);
		SCRIPT_NATIVE_METHOD(*this, MethodName.ToCString_EnsureConstant(), bTrivial);
	}

	template<typename C, typename Value, typename... Args>
	inline void Method(FBindString Signature, Value(C::*Fun)(Args...), FBindString MethodClass, FBindString MethodName, bool bTrivial, void* UserData = nullptr)
	{
		BindMethod(Signature, asSMethodPtr<sizeof(void(C::*)())>::Convert((void(C::*)())(Fun)), UserData);
		SCRIPT_NATIVE_METHOD(*this, MethodName.ToCString_EnsureConstant(), bTrivial);
	}

	template<typename Value, typename... Args>
	inline int Method(FBindString Signature, Value(CDECL *fun)(Args...), FBindString FuncName, bool bTrivial, void* UserData = nullptr)
	{
		int Result = BindExternMethod(Signature, asFUNCTION(fun), UserData);
		SCRIPT_NATIVE_FUNCTION(FuncName.ToCString_EnsureConstant(), bTrivial);
		return Result;
	}

	template<typename T>
	inline int Method(FBindString Signature, T Function, void* UserData = nullptr)
	{
		return BindExternMethod(Signature, asFUNCTION((typename TLambdaFuncPtr<T>::Type)Function), UserData);
	}

	void GenericMethod(FBindString Signature, void(CDECL *Fun)(asIScriptGeneric*), void* UserData);

	template<typename T>
	inline void GenericMethod(FBindString Signature, T Function, void* UserData)
	{
		return GenericMethod(Signature, (typename TLambdaFuncPtr<T>::Type)Function, UserData);
	}

	template<typename C, typename T>
	inline void Property(FBindString Signature, T C::*Ptr)
	{
		return BindProperty(Signature, (size_t)&(((C*)nullptr)->*Ptr));
	}

	inline void Property(FBindString Signature, size_t Offset)
	{
		return BindProperty(Signature, Offset);
	}

	template<typename Value, typename... Args>
	inline void Factory(FBindString Signature, Value(CDECL *Fun)(Args...), void* UserData = nullptr)
	{
		return BindStaticBehaviour(asBEHAVE_FACTORY, Signature, asFUNCTION(Fun), UserData);
	}

	template<typename Value, typename... Args>
	inline void Destructor(FBindString Signature, Value(CDECL *Fun)(Args...), void* UserData = nullptr)
	{
		return BindExternBehaviour(asBEHAVE_DESTRUCT, Signature, asFUNCTION(Fun), UserData);
	}

	template<typename T>
	inline void Destructor(FBindString Signature, T Function, void* UserData = nullptr)
	{
		return Destructor(Signature, (typename TLambdaFuncPtr<T>::Type)Function, UserData);
	}

	template<typename T>
	inline void Factory(FBindString Signature, T Function, void* UserData = nullptr)
	{
		return Factory(Signature, (typename TLambdaFuncPtr<T>::Type)Function, UserData);
	}

	template<typename Value, typename... Args>
	inline void Constructor(FBindString Signature, Value(CDECL *Fun)(Args...), void* UserData = nullptr)
	{
		return BindExternBehaviour(asBEHAVE_CONSTRUCT, Signature, asFUNCTION(Fun), UserData);
	}

	template<typename T>
	inline void Constructor(FBindString Signature, T Function, void* UserData = nullptr)
	{
		return Constructor(Signature, (typename TLambdaFuncPtr<T>::Type)Function, UserData);
	}

	template<typename Value, typename... Args>
	inline void TemplateCallback(FBindString Signature, Value(CDECL *Fun)(Args...))
	{
		return BindStaticBehaviour(asBEHAVE_TEMPLATE_CALLBACK, Signature, asFUNCTION(Fun));
	}

	template<typename T>
	inline void TemplateCallback(FBindString Signature, T Function)
	{
		return TemplateCallback(Signature, (typename TLambdaFuncPtr<T>::Type)Function);
	}

	/* 
	* Global binding
	*/
	template<typename Value, typename... Args>
	static inline int BindGlobalFunction(FBindString Signature, Value(*Fun)(Args...), void* UserData = nullptr)
	{
		return BindGlobalFunction(Signature, asFUNCTION(Fun), UserData);
	}

	template<typename Value, typename... Args>
	static inline int BindGlobalFunction(FBindString Signature, Value(*Fun)(Args...), FBindString FuncName, bool bTrivial, void* UserData = nullptr)
	{
		return BindGlobalFunction(Signature, asFUNCTION(Fun), FuncName, bTrivial, UserData);
	}

	template<typename T>
	static inline int BindGlobalFunction(FBindString Signature, T Function, void* UserData = nullptr)
	{
		return BindGlobalFunction(Signature, asFUNCTION((typename TLambdaFuncPtr<T>::Type)Function), UserData);
	}

	/**
	 * Enum Binding
	 */
	class ANGELSCRIPTCODE_API FEnumBind
	{
	public:
		FEnumBind(FBindString Name);
		FBindString EnumName;

		struct ANGELSCRIPTCODE_API FEnumElement
		{
			FEnumBind* Bind;
			FBindString Name;

			void operator=(int32 Value);

			template<typename E>
			void operator=(E Value)
			{
				*this = (int32)Value;
			}
		};

		FEnumElement operator[](FBindString Name)
		{
			return FEnumElement{this, Name};
		}
	};

	inline static FEnumBind Enum(FBindString Name)
	{
		return FEnumBind(Name);
	}

	/* Register functions to be called at bind-time. */
	enum class EOrder : int32
	{
		Early = -100,
		Normal = 0,
		Late = 100,
	};

	struct ANGELSCRIPTCODE_API FBind
	{
		FBind(int32 BindOrder, TFunction<void()> Function)
		{
			FAngelscriptBinds::RegisterBinds(BindOrder, Function);
		}

		FBind(EOrder BindOrder, TFunction<void()> Function)
		{
			FAngelscriptBinds::RegisterBinds((int32)BindOrder, Function);
		}

		FBind(TFunction<void()> Function)
		{
			FAngelscriptBinds::RegisterBinds(0, Function);
		}
	};

	static void RegisterBinds(int32 BindOrder, TFunction<void()> Function);

	struct ANGELSCRIPTCODE_API FNamespace
	{
		FBindString PrevNamespace;

		FNamespace(FBindString Name);
		~FNamespace();
	};

	static int BindGlobalFunction(FBindString Signature, asSFuncPtr Function, void* UserData = nullptr);
	static int BindGlobalFunction(FBindString Signature, asSFuncPtr Function, FBindString FuncName, bool bTrivial, void* UserData = nullptr);
	static int BindGlobalFunctionDirect(FBindString Signature, asSFuncPtr Function, asECallConvTypes CallConv = asCALL_CDECL, void* UserData = nullptr);
	static void BindGlobalVariable(FBindString Signature, const void* Address);
	static int BindMethodDirect(FBindString ClassName, FBindString Signature, asSFuncPtr Function, asECallConvTypes CallConv = asCALL_THISCALL, void* UserData = nullptr);

	asITypeInfo* GetTypeInfo();
	bool HasMethod(const FString& MethodName);
	bool HasGetter(const FString& PropertyName);
	bool HasSetter(const FString& PropertyName);

	static asIScriptFunction* GetPreviousBind();

private:
	static FAngelscriptBinds ValueClass(FBindString Name, FBindFlags Flags, int32 Size);


	explicit FAngelscriptBinds(FBindString Name, int32 Flags, int32 Size);
	explicit FAngelscriptBinds(FBindString Name);

	FBindString ClassName;
	asITypeInfo* ScriptType = nullptr;

	void BindBehaviour(asEBehaviours Beh, FBindString Signature, asSFuncPtr Ptr);
	void BindExternBehaviour(asEBehaviours Beh, FBindString Signature, asSFuncPtr Ptr, void* UserData = nullptr);
	void BindStaticBehaviour(asEBehaviours Beh, FBindString Signature, asSFuncPtr Ptr, void* UserData = nullptr);
	void BindMethod(FBindString Signature, asSFuncPtr Ptr, void* UserData = nullptr);
	int BindExternMethod(FBindString Signature, asSFuncPtr Ptr, void* UserData = nullptr);
	void BindProperty(FBindString Signature, size_t Offset);

	static void OnBind(int FunctionId, void* UserData);
	static int PreviouslyBoundFunction;

	friend struct FAngelscriptManager;
	static void CallBinds();
};

// Re-enable any warnings we disabled
#ifdef _MSC_VER
#pragma warning(pop)
#endif
