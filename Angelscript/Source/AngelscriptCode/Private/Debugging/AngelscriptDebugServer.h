#pragma once

#include "CoreMinimal.h"
#include "Containers/Queue.h"
#include "Sockets.h"

#include "AngelscriptType.h"
#include "Common/TcpListener.h"
#include "Common/UdpSocketReceiver.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"

enum class EDebugMessageType : uint8
{
	Diagnostics,
	RequestDebugDatabase,
	DebugDatabase,

	StartDebugging,
	StopDebugging,
	Pause,
	Continue,

	RequestCallStack,
	CallStack,

	ClearBreakpoints,
	SetBreakpoint,

	HasStopped,
	HasContinued,

	StepOver,
	StepIn,
	StepOut,

	EngineBreak,

	RequestVariables,
	Variables,

	RequestEvaluate,
	Evaluate,
	GoToDefinition,

	BreakOptions,
	RequestBreakFilters,
	BreakFilters,

	Disconnect,
};

struct FDebugMessage
{
};

struct FEmptyMessage : FDebugMessage
{
	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FEmptyMessage& Msg)
	{
		return Ar;
	}
};

struct FStoppedMessage : FDebugMessage
{
	FString Reason;
	FString Description;
	FString Text;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FStoppedMessage& Msg)
	{
		Ar << Msg.Reason;
		Ar << Msg.Description;
		Ar << Msg.Text;
		return Ar;
	}
};

struct FAngelscriptDiagnostic : FDebugMessage
{
	FString Message;
	int32 Line;
	int32 Character;
	bool bIsError;
	bool bIsInfo;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptDiagnostic& Diagnostic)
	{
		Ar << Diagnostic.Message;
		Ar << Diagnostic.Line;
		Ar << Diagnostic.Character;
		Ar << Diagnostic.bIsError;
		Ar << Diagnostic.bIsInfo;
		return Ar;
	}
};

struct FAngelscriptDiagnostics : FDebugMessage
{
	FString Filename;
	TArray<FAngelscriptDiagnostic> Diagnostics;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptDiagnostics& List)
	{
		Ar << List.Filename;
		Ar << List.Diagnostics;
		return Ar;
	}
};


struct FAngelscriptRequestDebugDatabase : FDebugMessage
{
	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptRequestDebugDatabase& DB)
	{
		return Ar;
	}
};

struct FAngelscriptDebugDatabase : FDebugMessage
{
	FString Database;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptDebugDatabase& DB)
	{
		Ar << DB.Database;
		return Ar;
	}
};

struct FAngelscriptCallFrame : FDebugMessage
{
	FString Name;
	FString Source;
	int32 LineNumber;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptCallFrame& Frame)
	{
		Ar << Frame.Name;
		Ar << Frame.Source;
		Ar << Frame.LineNumber;
		return Ar;
	}
};

struct FAngelscriptCallStack : FDebugMessage
{
	TArray<FAngelscriptCallFrame> Frames;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptCallStack& Stack)
	{
		Ar << Stack.Frames;
		return Ar;
	}
};

struct FAngelscriptBreakpoint : FDebugMessage
{
	FString Filename;
	int32 LineNumber;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptBreakpoint& BP)
	{
		Ar << BP.Filename;
		Ar << BP.LineNumber;
		return Ar;
	}
};

struct FAngelscriptClearBreakpoints : FDebugMessage
{
	FString Filename;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptClearBreakpoints& BP)
	{
		Ar << BP.Filename;
		return Ar;
	}
};

struct FAngelscriptVariable : FDebugMessage
{
	FString Name;
	FString Value;
	FString Type;
	bool bHasMembers = false;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptVariable& Msg)
	{
		Ar << Msg.Name;
		Ar << Msg.Value;
		Ar << Msg.Type;
		Ar << Msg.bHasMembers;
		return Ar;
	}
};

struct FAngelscriptVariables : FDebugMessage
{
	TArray<FAngelscriptVariable> Variables;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptVariables& Msg)
	{
		Ar << Msg.Variables;
		return Ar;
	}
};

struct FAngelscriptGoToDefinition : FDebugMessage
{
	FString TypeName;
	FString SymbolName;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptGoToDefinition& Msg)
	{
		Ar << Msg.TypeName;
		Ar << Msg.SymbolName;
		return Ar;
	}
};

struct FAngelscriptBreakOptions : FDebugMessage
{
	TArray<FString> Filters;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptBreakOptions& Msg)
	{
		int32 FilterCount = Msg.Filters.Num();
		Ar << FilterCount;
		if (Ar.IsLoading())
			Msg.Filters.SetNum(FilterCount);

		for (int32 i = 0; i < FilterCount; ++i)
			Ar << Msg.Filters[i];
		return Ar;
	}
};

struct FAngelscriptBreakFilters : FDebugMessage
{
	TArray<FString> Filters;
	TArray<FString> FilterTitles;

	FORCEINLINE friend FArchive& operator<<(FArchive& Ar, FAngelscriptBreakFilters& Msg)
	{
		int32 FilterCount = Msg.Filters.Num();
		Ar << FilterCount;
		if (Ar.IsLoading())
		{
			Msg.Filters.SetNum(FilterCount);
			Msg.FilterTitles.SetNum(FilterCount);
		}

		for (int32 i = 0; i < FilterCount; ++i)
		{
			Ar << Msg.Filters[i];
			Ar << Msg.FilterTitles[i];
		}
		return Ar;
	}
};

class FAngelscriptDebugServer
{
	class FTcpListener* Listener;
	TQueue<class FSocket*, EQueueMode::Mpsc> PendingClients;
	TArray<class FSocket*> Clients;

	bool HandleConnectionAccepted(class FSocket* ClientSocket, const FIPv4Endpoint& ClientEndpoint);

public:
	bool bBreakNextScriptLine = false;
	bool bIsPaused = false;
	bool bIsDebugging = false;
	int32 PokeSocketCounter = 0;

	TArray<FName> BreakOptions;
	bool ShouldBreakOnActiveSide();

	void ProcessScriptLine(class asIScriptContext* Context);
	void ProcessException(class asIScriptContext* Context);
	void PauseExecution(FStoppedMessage* StopMessage = nullptr);
	void SleepForCommunicate(float Duration);

public:


	/*
		Debugger paths are formatted as:

		{Frame}:Variable.Member.Member

		Example:

		0:Owner.Name
	*/

	bool GetDebuggerValue(const FString& Path, FDebuggerValue& Value, int32* InOutFrame = nullptr, TArray<FDebuggerValue>* OutInnerValues = nullptr);
	bool GetDebuggerScope(const FString& Path, FDebuggerScope& Scope);

	void GoToDefinition(const FAngelscriptGoToDefinition GoTo);

public:
	FAngelscriptDebugServer();
	~FAngelscriptDebugServer();

	void Tick();
	void ProcessMessages();

	void HandleMessage(EDebugMessageType MessageType, FArrayReaderPtr Datagram, class FSocket* Client);

	template<typename T>
	void SendMessageToAll(EDebugMessageType MessageType, T& Message)
	{
		TArray<uint8> Body;
		FMemoryWriter BodyWriter(Body);
		BodyWriter << Message;

		TArray<uint8> Buffer;
		FMemoryWriter Writer(Buffer);
		// prepend a header
		int32 MessageLength = Body.Num();
		uint8 MessageTypeByte = (uint8)MessageType;
		Writer << MessageLength;
		Writer << MessageTypeByte;
		Buffer.Append(Body);

		for (auto* Client : Clients)
		{
			FQueuedMessage& Msg = QueuedSends.FindOrAdd(Client).Emplace_GetRef();
			Msg.Buffer = Buffer;

			TrySendingMessages(Client);
		}
	}

	template<typename T>
	void SendMessageToClient(FSocket* Client, EDebugMessageType MessageType, T& Message)
	{
		TArray<uint8> Body;
		FMemoryWriter BodyWriter(Body);
		BodyWriter << Message;

		FQueuedMessage& Msg = QueuedSends.FindOrAdd(Client).Emplace_GetRef();
		TArray<uint8>& Buffer = Msg.Buffer;
		FMemoryWriter Writer(Buffer);

		// prepend a header
		int32 MessageLength = Body.Num();
		uint8 MessageTypeByte = (uint8)MessageType;
		Writer << MessageLength;
		Writer << MessageTypeByte;
		Buffer.Append(Body);

		TrySendingMessages(Client);
	}

	void SendDebugDatabase(FSocket* Client);
	void SendCallStack(FSocket* Client);

	struct FFileBreakpoints
	{
		TSet<int32> Lines;
	};

	FString CanonizeFilename(const FString& Filename);

	struct FQueuedMessage
	{
		TArray<uint8> Buffer;
		double FirstTry = -1.0;
	};

	TMap<FSocket*, TArray<FQueuedMessage>> QueuedSends;

	void TrySendingMessages(FSocket* Client);

	int32 BreakpointCount = 0;
	TMap<FString, TSharedPtr<FFileBreakpoints>> Breakpoints;
	TMap<const char*, TSharedPtr<FFileBreakpoints>> SectionBreakpoints;
	TArray<FSocket*> CallstackRequests;

	const char* IgnoreBreakSection = nullptr;
	int32 IgnoreBreakLine = -1;

	class asIScriptFunction* ConditionBreakFunction = nullptr;
	int32 ConditionBreakFrame = -1;

	void* StackFrameThis[32];
};
