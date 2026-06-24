#include "AngelscriptDebugServer.h"
#include "AngelscriptManager.h"
#include "AngelscriptDocs.h"

#include "AngelscriptCodeModule.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Policies/CondensedJsonPrintPolicy.h" 

#include "StartAngelscriptHeaders.h"
#include "AngelscriptInclude.h"
#include "as_scriptfunction.h"
#include "EndAngelscriptHeaders.h"

#if WITH_EDITOR
#include "SourceCodeNavigation.h"
#endif

bool FAngelscriptDebugServer::HandleConnectionAccepted(class FSocket* ClientSocket, const FIPv4Endpoint& ClientEndpoint)
{
	UE_LOG(Angelscript, Log, TEXT("Received angelscript debug connection from %s"), *ClientEndpoint.ToText().ToString());
	PendingClients.Enqueue(ClientSocket);
	return true;
}

FAngelscriptDebugServer::FAngelscriptDebugServer()
{
	Listener = new FTcpListener(FIPv4Endpoint(FIPv4Address::Any, 27099));
	Listener->OnConnectionAccepted().BindRaw(this, &FAngelscriptDebugServer::HandleConnectionAccepted);
	UE_LOG(Angelscript, Log, TEXT("Angelscript debug server listening on %s"), *Listener->GetLocalEndpoint().ToText().ToString());
}

FAngelscriptDebugServer::~FAngelscriptDebugServer()
{
	if (Listener)
	{
		Listener->Stop();
		delete Listener;
		Listener = NULL;
	}
}

void FAngelscriptDebugServer::Tick()
{
	ProcessMessages();
}

void FAngelscriptDebugServer::ProcessException(class asIScriptContext* Context)
{
	if (!bIsDebugging)
	{
		return;
	}

	if (bIsPaused)
	{
		// Maybe we need to do something if an exception occurs while paused?
		return;
	}

	FStoppedMessage StopMsg;
	StopMsg.Reason = TEXT("exception");

	const ANSICHAR* ExceptionString = Context->GetExceptionString();
	if (ExceptionString)
		StopMsg.Text = ANSI_TO_TCHAR(ExceptionString);

	PauseExecution(&StopMsg);
}

void FAngelscriptDebugServer::ProcessScriptLine(class asIScriptContext* Context)
{
	// Every once in a while, process the socket, so we can attach to infinite loops
	if (PokeSocketCounter++ > 100)
	{
		ProcessMessages();
		PokeSocketCounter = 0;
	}
	
	// Early out from the line callback if we're not debugging
	if (!bIsDebugging)
		return;

	// Don't run the line callback if we're already in a breakpoint
	if (bIsPaused)
		return;

	bool bWasStep = false;
	bool bWasIgnored = false;
	if (bBreakNextScriptLine)
	{
		bool bShouldBreak = true;

		if (ConditionBreakFrame != -1 && ConditionBreakFunction != nullptr)
		{
			int32 CallstackSize = Context->GetCallstackSize();
			int32 CheckFrame = CallstackSize - ConditionBreakFrame - 1;
			if (CheckFrame > 0 && Context->GetFunction(CheckFrame) == ConditionBreakFunction)
			{
				bShouldBreak = false;
			}
		}

		if (bShouldBreak)
		{
			bWasStep = true;
			bIsPaused = true;
			bBreakNextScriptLine = false;

			ConditionBreakFrame = -1;
			ConditionBreakFunction = nullptr;
		}
	}
	else if (BreakpointCount > 0)
	{
		const char* Section = nullptr;
		int32 Line = Context->GetLineNumber(0, nullptr, &Section);

		if (Section != nullptr)
		{
			if (Line == IgnoreBreakLine && Section == IgnoreBreakSection)
				bWasIgnored = true;

			TSharedPtr<FFileBreakpoints>& ActiveBreakpoints = SectionBreakpoints.FindOrAdd(Section);
			if (!ActiveBreakpoints.IsValid())
			{
				TSharedPtr<FFileBreakpoints>& BreakpointStore = Breakpoints.FindOrAdd(ANSI_TO_TCHAR(Section));
				if (!BreakpointStore.IsValid())
					BreakpointStore = MakeShared<FFileBreakpoints>();
				ActiveBreakpoints = BreakpointStore;
			}

			if (ActiveBreakpoints->Lines.Contains(Line) && !bWasIgnored)
			{
				if (ShouldBreakOnActiveSide())
				{
					bIsPaused = true;
					IgnoreBreakLine = Line;
					IgnoreBreakSection = Section;
				}
			}
		}
	}

	if (!bWasIgnored && !bIsPaused)
	{
		IgnoreBreakLine = -1;
		IgnoreBreakSection = nullptr;
	}

	if (bIsPaused)
	{
		FStoppedMessage StopMsg;
		StopMsg.Reason = bWasStep ? TEXT("step") : TEXT("breakpoint");

		PauseExecution(&StopMsg);
	}
}

bool FAngelscriptDebugServer::ShouldBreakOnActiveSide()
{
	UObject* WorldContext = FAngelscriptManager::CurrentWorldContext;
	if (WorldContext == nullptr)
		return true;

	auto& Delegate = FAngelscriptCodeModule::GetDebugCheckBreakOptions();
	if (Delegate.IsBound())
	{
		return Delegate.Execute(BreakOptions, WorldContext);
	}

	return true;
}

void FAngelscriptDebugServer::PauseExecution(FStoppedMessage* StopMessage)
{
	bIsPaused = true;

	if (StopMessage != nullptr)
	{
		SendMessageToAll(EDebugMessageType::HasStopped, *StopMessage);
	}
	else
	{
		FStoppedMessage StopMsg;
		StopMsg.Reason = TEXT("pause");

		SendMessageToAll(EDebugMessageType::HasStopped, StopMsg);
	}

	while (bIsPaused)
	{
		ProcessMessages();
		FPlatformProcess::Sleep(0);
	}

	FEmptyMessage ContinueMsg;
	SendMessageToAll(EDebugMessageType::HasContinued, ContinueMsg);
}

void FAngelscriptDebugServer::SleepForCommunicate(float Duration)
{
	double UnSleepTime = FPlatformTime::Seconds() + Duration;
	while (FPlatformTime::Seconds() < UnSleepTime)
	{
		ProcessMessages();
		FPlatformProcess::Sleep(0);
	}
}

void FAngelscriptDebugServer::ProcessMessages()
{
	if (!PendingClients.IsEmpty())
	{
		FSocket* Client = NULL;
		while (PendingClients.Dequeue(Client))
		{
			UE_LOG(Angelscript, Log, TEXT("Added angelscript debug client from %s"), *Client->GetDescription());
			Clients.Add(Client);
		}
	}

	for (int32 ClientIndex = Clients.Num() - 1; ClientIndex >= 0; --ClientIndex)
	{
		TArray<FQueuedMessage>& Queue = QueuedSends.FindOrAdd(Clients[ClientIndex]);
		if (Clients[ClientIndex]->GetConnectionState() != SCS_Connected
			|| (Queue.Num() > 0 && Queue[0].FirstTry >= 0.0 && Queue[0].FirstTry < FPlatformTime::Seconds() - 10.0))
		{
			UE_LOG(Angelscript, Log, TEXT("Removing angelscript debug client from %s"), *Clients[ClientIndex]->GetDescription());
			Clients[ClientIndex]->Close();
			QueuedSends.Remove(Clients[ClientIndex]);
			Clients.RemoveAtSwap(ClientIndex);
		}
	}

	for (TArray<class FSocket*>::TIterator ClientIt(Clients); ClientIt; ++ClientIt)
	{
		FSocket* Client = *ClientIt;
		uint32 DataSize = 0;

		while (Client->HasPendingData(DataSize))
		{
			int32 BytesReceived = 0;
			int32 PacketSize = -1;

			FArrayReaderPtr Datagram = MakeShareable(new FArrayReader(true));
			Datagram->SetNumUninitialized(sizeof(PacketSize));

			// Loop to get packet size
			if (BytesReceived < sizeof(PacketSize))
			{
				while (BytesReceived < sizeof(PacketSize))
				{
					int32 BytesRead = 0;
					Client->Recv(Datagram->GetData(), Datagram->Num() - BytesReceived, BytesRead);
					BytesReceived += BytesRead;
				}

				*Datagram << PacketSize;
			}

			if (PacketSize <= 0 || PacketSize > 1024 * 1024)
				break;

			// Loop until all data received
			BytesReceived = 0;
			Datagram = MakeShareable(new FArrayReader(true));
			Datagram->SetNumUninitialized(PacketSize);
			while (BytesReceived < PacketSize)
			{
				int32 BytesRead = 0;
				Client->Recv(Datagram->GetData(), Datagram->Num() - BytesReceived, BytesRead);
				BytesReceived += BytesRead;
			}

			EDebugMessageType MessageType;
			*Datagram << MessageType;

			HandleMessage(MessageType, Datagram, Client);
		}

		TrySendingMessages(Client);
	}

	if (bIsPaused && CallstackRequests.Num() > 0)
	{
		for(auto* Socket : CallstackRequests)
			SendCallStack(Socket);
		CallstackRequests.Empty();
	}
}

void FAngelscriptDebugServer::HandleMessage(EDebugMessageType MessageType, FArrayReaderPtr Datagram, class FSocket* Client)
{
	if (MessageType == EDebugMessageType::RequestDebugDatabase)
	{
		SendDebugDatabase(Client);
		FAngelscriptManager::Get().EmitDiagnostics(Client);
	}
	else if (MessageType == EDebugMessageType::Pause)
	{
		bBreakNextScriptLine = true;

		ConditionBreakFrame = -1;
		ConditionBreakFunction = nullptr;
	}
	else if (MessageType == EDebugMessageType::Continue)
	{
		bIsPaused = false;
		bBreakNextScriptLine = false;

		ConditionBreakFrame = -1;
		ConditionBreakFunction = nullptr;
	}
	else if (MessageType == EDebugMessageType::StepIn)
	{
		bBreakNextScriptLine = true;
		bIsPaused = false;

		ConditionBreakFrame = -1;
		ConditionBreakFunction = nullptr;
	}
	else if (MessageType == EDebugMessageType::StepOver)
	{
		bBreakNextScriptLine = true;
		bIsPaused = false;

		auto* Context = asGetActiveContext();
		if (Context)
		{
			int32 CallstackSize = Context->GetCallstackSize();
			ConditionBreakFrame = CallstackSize - 1;
			ConditionBreakFunction = Context->GetFunction(0);
		}
		else
		{
			ConditionBreakFrame = -1;
			ConditionBreakFunction = nullptr;
		}
	}
	else if (MessageType == EDebugMessageType::StepOut)
	{
		bBreakNextScriptLine = true;
		bIsPaused = false;

		auto* Context = asGetActiveContext();
		if (Context && Context->GetCallstackSize() >= 2)
		{
			int32 CallstackSize = Context->GetCallstackSize();
			ConditionBreakFrame = CallstackSize - 2;
			ConditionBreakFunction = Context->GetFunction(1);
		}
		else
		{
			ConditionBreakFrame = -1;
			ConditionBreakFunction = nullptr;
		}
	}
	else if (MessageType == EDebugMessageType::StartDebugging)
	{
		bIsDebugging = true;
		BreakOptions.Empty();
		Breakpoints.Empty();
		SectionBreakpoints.Empty();
		BreakpointCount = 0;
	}
	else if (MessageType == EDebugMessageType::StopDebugging)
	{
		bIsDebugging = false;
		bIsPaused = false;

		Breakpoints.Empty();
		SectionBreakpoints.Empty();
		BreakpointCount = 0;
	}
	else if (MessageType == EDebugMessageType::RequestCallStack)
	{
		CallstackRequests.Add(Client);
	}
	else if (MessageType == EDebugMessageType::ClearBreakpoints)
	{
		FAngelscriptClearBreakpoints BP;
		*Datagram << BP;

		BP.Filename = CanonizeFilename(BP.Filename);

		TSharedPtr<FFileBreakpoints>& Active = Breakpoints.FindOrAdd(BP.Filename);
		if (!Active.IsValid())
			Active = MakeShared<FFileBreakpoints>();

		BreakpointCount -= Active->Lines.Num();
		Active->Lines.Empty();
	}
	else if (MessageType == EDebugMessageType::SetBreakpoint)
	{
		FAngelscriptBreakpoint BP;
		*Datagram << BP;

		BP.Filename = CanonizeFilename(BP.Filename);

		TSharedPtr<FFileBreakpoints>& Active = Breakpoints.FindOrAdd(BP.Filename);
		if (!Active.IsValid())
			Active = MakeShared<FFileBreakpoints>();

		if (!Active->Lines.Contains(BP.LineNumber))
		{
			Active->Lines.Add(BP.LineNumber);
			BreakpointCount += 1;
		}
	}
	else if (MessageType == EDebugMessageType::EngineBreak)
	{
		if (bIsPaused)
		{
			UE_DEBUG_BREAK();
			bIsPaused = false;
		}
	}
	else if (MessageType == EDebugMessageType::RequestVariables)
	{
		FString Path;
		*Datagram << Path;

		FAngelscriptVariables Vars;
		FDebuggerScope Scope;

		if (GetDebuggerScope(Path, Scope))
		{
			for (auto& Value : Scope.Values)
			{
				FAngelscriptVariable Var;
				Var.Name = Value.Name;
				Var.Value = Value.Value;
				Var.Type = Value.Type;
				Var.bHasMembers = Value.bHasMembers;

				Vars.Variables.Add(Var);
			}
		}

		SendMessageToClient(Client, EDebugMessageType::Variables, Vars);
	}
	else if (MessageType == EDebugMessageType::RequestEvaluate)
	{
		FString Path;
		*Datagram << Path;

		int32 DefaultFrame;
		*Datagram << DefaultFrame;

		FAngelscriptVariable Var;
		FDebuggerValue Value;

		if (GetDebuggerValue(Path, Value, &DefaultFrame))
		{
			Var.Name = Value.Name;
			Var.Value = Value.Value;
			Var.Type = Value.Type;
			Var.bHasMembers = Value.bHasMembers;
		}

		SendMessageToClient(Client, EDebugMessageType::Evaluate, Var);
	}
	else if (MessageType == EDebugMessageType::GoToDefinition)
	{
		FAngelscriptGoToDefinition GoTo;
		*Datagram << GoTo;

		GoToDefinition(GoTo);
	}
	else if (MessageType == EDebugMessageType::BreakOptions)
	{
		FAngelscriptBreakOptions Options;
		*Datagram << Options;

		BreakOptions.Empty();
		for (auto Filter : Options.Filters)
			BreakOptions.Add(FName(*Filter));
		BreakOptions.Add(FName("break:any"));
	}
	else if (MessageType == EDebugMessageType::RequestBreakFilters)
	{
		TMap<FName, FString> FilterList;
		FAngelscriptCodeModule::GetDebugBreakFilters().ExecuteIfBound(FilterList);

		FAngelscriptBreakFilters Filters;
		for (auto& Elem : FilterList)
		{
			Filters.Filters.Add(Elem.Key.ToString());
			Filters.FilterTitles.Add(Elem.Value);
		}

		SendMessageToClient(Client, EDebugMessageType::BreakFilters, Filters);
	}
	else if (MessageType == EDebugMessageType::Disconnect)
	{
		Client->Close();
	}
}

void FAngelscriptDebugServer::GoToDefinition(const FAngelscriptGoToDefinition GoTo)
{
#if WITH_EDITOR
	auto* Engine = FAngelscriptManager::Get().Engine;
	UE_LOG(Angelscript, Warning, TEXT("GoToDefinition: [%s, %s]"), *GoTo.TypeName, *GoTo.SymbolName);


	asIScriptFunction* ScriptFunction = nullptr;

	// Global functions in a namespace
	if (ScriptFunction == nullptr && GoTo.TypeName.StartsWith(TEXT("__")))
	{
		FString Namespace = GoTo.TypeName.Mid(2);

		auto AnsiNamespace = TCHAR_TO_ANSI(*Namespace);
		auto AnsiSymbol = TCHAR_TO_ANSI(*GoTo.SymbolName);

		int32 FuncCount = Engine->GetGlobalFunctionCount();
		for (int32 i = 0; i < FuncCount; ++i)
		{
			asIScriptFunction* Func = Engine->GetGlobalFunctionByIndex(i);
			if (FCStringAnsi::Strcmp(Func->GetNamespace(), AnsiNamespace) == 0
				&& FCStringAnsi::Strcmp(Func->GetName(), AnsiSymbol) == 0)
			{
				ScriptFunction = Func;
				break;
			}
		}
	}

	// Lookups of functions in C++ bound types
	asITypeInfo* TypeInfo = Engine->GetTypeInfoByName(TCHAR_TO_ANSI(*GoTo.TypeName));
	if (TypeInfo != nullptr && ScriptFunction == nullptr)
	{
		auto AnsiSymbol = TCHAR_TO_ANSI(*GoTo.SymbolName);
		int32 Methods = TypeInfo->GetMethodCount();
		for (int32 i = 0; i < Methods; ++i)
		{
			asIScriptFunction* Method = TypeInfo->GetMethodByIndex(i);
			if (FCStringAnsi::Strcmp(Method->GetName(), AnsiSymbol) == 0)
			{
				ScriptFunction = Method;
				break;
			}
		}
	}

	if (ScriptFunction != nullptr)
	{
		UFunction* UnrealFunction = FAngelscriptDocs::LookupAngelscriptFunction(ScriptFunction->GetId());
		if (UnrealFunction != nullptr)
		{
			FSourceCodeNavigation::NavigateToFunction(UnrealFunction);
			return;
		}
	}

	// Could be a property inside a class
	TSharedPtr<FAngelscriptType> Type = FAngelscriptType::GetByAngelscriptTypeName(GoTo.TypeName);
	if (Type.IsValid())
	{
		UClass* AssociatedClass = Type->GetClass(FAngelscriptTypeUsage::DefaultUsage);
		if (AssociatedClass != nullptr)
		{
			UProperty* Property = AssociatedClass->FindPropertyByName(*GoTo.SymbolName);
			if (Property != nullptr)
			{
				FSourceCodeNavigation::NavigateToProperty(Property);
				return;
			}
		}
	}

	// Direct type lookups
	{
		TSharedPtr<FAngelscriptType> SymbolType = FAngelscriptType::GetByAngelscriptTypeName(GoTo.SymbolName);
		if (SymbolType.IsValid())
		{
			UClass* AssociatedClass = SymbolType->GetClass(FAngelscriptTypeUsage::DefaultUsage);
			if (AssociatedClass != nullptr)
			{
				FSourceCodeNavigation::NavigateToClass(AssociatedClass);
				return;
			}
		}
	}
#endif
}

FString FAngelscriptDebugServer::CanonizeFilename(const FString& Filename)
{
	return Filename.Replace(TEXT("\\"), TEXT("/"));
}

void FAngelscriptDebugServer::SendCallStack(FSocket* Client)
{
	FAngelscriptCallStack Stack;

	auto* Context = asGetActiveContext();
	if (Context != nullptr)
	{
		int32 StackSize = Context->GetCallstackSize();
		for (int32 i = 0; i < StackSize; ++i)
		{
			auto* ScriptFunction = Context->GetFunction(i);

			FAngelscriptCallFrame Frame;
			Frame.Name = ScriptFunction ? ANSI_TO_TCHAR(ScriptFunction->GetName()) : TEXT("unknown()");

			const char* SectionName = nullptr;
			Frame.LineNumber = Context->GetLineNumber(i, nullptr, &SectionName);
			Frame.Source = SectionName ? ANSI_TO_TCHAR(SectionName) : TEXT("");

			Stack.Frames.Add(Frame);
		}
	}

	SendMessageToClient(Client, EDebugMessageType::CallStack, Stack);
}

void FAngelscriptDebugServer::SendDebugDatabase(FSocket* Client)
{
	auto* ScriptEngine = FAngelscriptManager::Get().Engine;

	auto Root = MakeShared<FJsonObject>();
	auto SendTypes = [&]()
	{
		FAngelscriptDebugDatabase DB;

		auto JsonWriter = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&DB.Database);
		FJsonSerializer::Serialize(Root, JsonWriter);

		SendMessageToClient(Client, EDebugMessageType::DebugDatabase, DB);

		Root = MakeShared<FJsonObject>();
	};

	auto GetDecl = [&](int TypeId, asDWORD* Flags = nullptr) -> FString
	{
		if (TypeId == -1)
			return TEXT("?");

		const char* DeclRaw = ScriptEngine->GetTypeDeclaration(TypeId);
		FString Decl = ANSI_TO_TCHAR(DeclRaw);
		if (Decl.EndsWith(TEXT("@")))
			Decl = Decl.LeftChop(1);
		if (Flags != nullptr)
		{
			if((*Flags & asTM_INOUTREF) != 0 && (*Flags & asTM_CONST) == 0)
				Decl += TEXT("&");
		}
		return Decl;
	};

	TArray<TSharedPtr<FJsonValueObject>> Constructors;
	int32 UnsentCount = 0;

	auto MakeFuncDesc = [&](asIScriptFunction* ScriptFunction) -> TSharedPtr<FJsonObject>
	{
		auto FuncDesc = MakeShared<FJsonObject>();

		int32 ArgCount = ScriptFunction->GetParamCount();
		int32 HiddenParam = ((asCScriptFunction*)ScriptFunction)->hiddenArgumentIndex;

		asDWORD Flags;
		FString ReturnType = GetDecl(ScriptFunction->GetReturnTypeId(&Flags), &Flags);

		FString Name = ANSI_TO_TCHAR(ScriptFunction->GetName());
		if (Name.StartsWith(TEXT("__")))
			return nullptr;

		FuncDesc->SetStringField(TEXT("name"), Name);
		FuncDesc->SetStringField(TEXT("return"), ReturnType);

		const FString& Doc = FAngelscriptDocs::GetUnrealDocumentation(ScriptFunction->GetId());
		if (Doc.Len() != 0)
			FuncDesc->SetStringField(TEXT("doc"), Doc);

		bool bParamsValid = true;

		TArray<TSharedPtr<FJsonValue>> ArgDesc;
		for (int32 ArgIndex = 0; ArgIndex < ArgCount; ++ArgIndex)
		{
			if (ArgIndex == HiddenParam)
				continue;

			const char* ParamNameRaw;
			const char* ParamDefaultRaw;
			asDWORD ParamFlags;
			int ParamType;

			ScriptFunction->GetParam(ArgIndex, &ParamType, &ParamFlags, &ParamNameRaw, &ParamDefaultRaw);

			if (ParamType == -1)
			{
				bParamsValid = false;
				break;
			}

			auto ParamDesc = MakeShared<FJsonObject>();

			if (ParamNameRaw != nullptr)
			{
				FString ParamName = ANSI_TO_TCHAR(ParamNameRaw);
				ParamDesc->SetStringField(TEXT("name"), ParamName);
			}

			if (ParamDefaultRaw != nullptr)
			{
				FString ParamDefault = ANSI_TO_TCHAR(ParamDefaultRaw);
				if (ParamDefault.Len() != 0)
					ParamDesc->SetStringField(TEXT("default"), ParamDefault);
			}

			ParamDesc->SetStringField(TEXT("type"), GetDecl(ParamType, &ParamFlags));

			ArgDesc.Add(MakeShared<FJsonValueObject>(ParamDesc));
		}

		FuncDesc->SetArrayField(TEXT("args"), ArgDesc);

		if (!bParamsValid)
			return nullptr;
		else
			return FuncDesc;
	};

	int32 TypeCount = ScriptEngine->GetObjectTypeCount();
	for (int32 TypeIndex = 0; TypeIndex < TypeCount; ++TypeIndex)
	{
		auto* ScriptType = ScriptEngine->GetObjectTypeByIndex(TypeIndex);
		FString TypeName = ANSI_TO_TCHAR(ScriptType->GetName());
		int32 ClassTypeId = ScriptType->GetTypeId();
		UnsentCount += 1;

		auto TypeDesc = MakeShared<FJsonObject>();
		auto Properties = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Methods;
		TSet<asITypeInfo*> InheritTypes;

		int32 PropertyCount = ScriptType->GetPropertyCount();
		for (int32 PropertyIndex = 0; PropertyIndex < PropertyCount; ++PropertyIndex)
		{
			const char* Name;
			int TypeId;
			int Offset;
			ScriptType->GetProperty(PropertyIndex, &Name, &TypeId, nullptr, nullptr, &Offset);

			FString Decl = GetDecl(TypeId);

			TArray<TSharedPtr<FJsonValue>> PropDesc;
			PropDesc.Add(MakeShared<FJsonValueString>(*Decl));

			const FString& Doc = FAngelscriptDocs::GetUnrealDocumentationForProperty(ClassTypeId, Offset);
			if (Doc.Len() != 0)
				PropDesc.Add(MakeShared<FJsonValueString>(Doc));

			UnsentCount += 1;

			Properties->SetArrayField(ANSI_TO_TCHAR(Name), PropDesc);
		}


		int32 MethodCount = ScriptType->GetMethodCount();
		for (int32 MethodIndex = 0; MethodIndex < MethodCount; ++MethodIndex)
		{
			auto* ScriptFunction = ScriptType->GetMethodByIndex(MethodIndex);

			auto FuncDesc = MakeFuncDesc(ScriptFunction);
			if (FuncDesc.IsValid())
			{
				Methods.Add(MakeShared<FJsonValueObject>(FuncDesc));
				UnsentCount += 1;
			}
		}

		int32 BehCount = ScriptType->GetBehaviourCount();
		for (int32 BehIndex = 0; BehIndex < BehCount; ++BehIndex)
		{
			asEBehaviours BehType;
			auto* ScriptFunction = ScriptType->GetBehaviourByIndex(BehIndex, &BehType);

			if ((ScriptType->GetFlags() & asOBJ_REF) != 0)
			{
				if (BehType != asEBehaviours::asBEHAVE_FACTORY)
					continue;
			}
			else
			{
				if (BehType != asEBehaviours::asBEHAVE_CONSTRUCT)
					continue;
			}

			auto FuncDesc = MakeFuncDesc(ScriptFunction);
			if (FuncDesc.IsValid())
			{
				FuncDesc->SetStringField(TEXT("name"), TypeName);
				FuncDesc->SetStringField(TEXT("return"), TypeName);
				Constructors.Add(MakeShared<FJsonValueObject>(FuncDesc));
			}
		}

		if (InheritTypes.Num() != 0)
		{
			TArray<TSharedPtr<FJsonValue>> Inherit;
			for (auto* Type : InheritTypes)
				Inherit.Add(MakeShared<FJsonValueString>(ANSI_TO_TCHAR(Type->GetName())));
			TypeDesc->SetArrayField(TEXT("methods"), Inherit);
		}

		if (ScriptType->GetSubTypeCount() != 0)
		{
			TArray<TSharedPtr<FJsonValue>> SubTypes;
			for (int32 i = 0, Count = ScriptType->GetSubTypeCount(); i < Count; ++i)
			{
				asITypeInfo* SubType = ScriptType->GetSubType(i);
				SubTypes.Add(MakeShared<FJsonValueString>(ANSI_TO_TCHAR(SubType->GetName())));
			}

			TypeDesc->SetArrayField(TEXT("subtypes"), SubTypes);
		}

		auto ASType = FAngelscriptType::GetByAngelscriptTypeName(TypeName);
		if (ASType.IsValid())
		{
			UClass* ClassPtr = ASType->GetClass(FAngelscriptTypeUsage::DefaultUsage);
			if (ClassPtr != nullptr)
			{
				UClass* SuperPtr = ClassPtr->GetSuperClass();
				if (SuperPtr != nullptr)
				{
					FString SuperName = FAngelscriptType::GetBoundClassName(SuperPtr);
					TypeDesc->SetStringField(TEXT("supertype"), SuperName);
				}
			}
		}

		if ((ScriptType->GetFlags() & asOBJ_VALUE) != 0)
			TypeDesc->SetBoolField(TEXT("isStruct"), true);

		const FString& TypeDoc = FAngelscriptDocs::GetUnrealDocumentationForType(ClassTypeId);
		if (TypeDoc.Len() != 0)
			TypeDesc->SetStringField(TEXT("doc"), TypeDoc);

		TypeDesc->SetObjectField(TEXT("properties"), Properties);
		TypeDesc->SetArrayField(TEXT("methods"), Methods);
		Root->SetObjectField(TypeName, TypeDesc);

		const bool bShouldSend = UnsentCount > 10;
		if (bShouldSend)
		{
			SendTypes();
			UnsentCount = 0;
		}
	}

	struct FNS
	{
		TArray<asIScriptFunction*> Functions;
		TArray<int32> Variables;
		TArray<FString> Enums;
	};
	TMap<FString, FNS> NSFunctions;

	int32 GlobalFuncCount = ScriptEngine->GetGlobalFunctionCount();
	for (int32 GlobalFuncIndex = 0; GlobalFuncIndex < GlobalFuncCount; ++GlobalFuncIndex)
	{
		asIScriptFunction* Func = ScriptEngine->GetGlobalFunctionByIndex(GlobalFuncIndex);
		NSFunctions.FindOrAdd(ANSI_TO_TCHAR(Func->GetNamespace())).Functions.Add(Func);
	}

	int32 GlobalVarCount = ScriptEngine->GetGlobalPropertyCount();
	for (int32 GlobalVarIndex = 0; GlobalVarIndex < GlobalVarCount; ++GlobalVarIndex)
	{
		const char* NS;
		ScriptEngine->GetGlobalPropertyByIndex(GlobalVarIndex, nullptr, &NS);

		NSFunctions.FindOrAdd(ANSI_TO_TCHAR(NS)).Variables.Add(GlobalVarIndex);
	}

	int32 EnumCount = ScriptEngine->GetEnumCount();
	for (int32 EnumIndex = 0; EnumIndex < EnumCount; ++EnumIndex)
	{
		auto* EnumType = ScriptEngine->GetEnumByIndex(EnumIndex);
		auto& NS = NSFunctions.FindOrAdd(ANSI_TO_TCHAR(EnumType->GetName()));

		for (int32 i = 0, Count = EnumType->GetEnumValueCount(); i < Count; ++i)
		{
			int32 Value;
			const char* ValueName = EnumType->GetEnumValueByIndex(i, &Value);
			NS.Enums.Add(ANSI_TO_TCHAR(ValueName));
		}
	}

	for (auto& NS : NSFunctions)
	{
		FString NSName = TEXT("__");
		if (NS.Key.Len() != 0)
			NSName += NS.Key;

		auto NSDesc = MakeShared<FJsonObject>();

		auto Properties = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Methods;

		if (NS.Key.Len() == 0)
		{
			for (auto FuncDesc : Constructors)
			{
				Methods.Add(FuncDesc);
				UnsentCount += 1;
			}
		}
		
		for (asIScriptFunction* ScriptFunction : NS.Value.Functions)
		{
			auto FuncDesc = MakeFuncDesc(ScriptFunction);
			if (FuncDesc.IsValid())
			{
				Methods.Add(MakeShared<FJsonValueObject>(FuncDesc));
				UnsentCount += 1;
			}
		}

		for (int32 GlobalVarIndex : NS.Value.Variables)
		{
			const char* Name;
			int TypeId;
			bool isConst;
			ScriptEngine->GetGlobalPropertyByIndex(GlobalVarIndex, &Name, nullptr, &TypeId, &isConst);

			FString Decl = GetDecl(TypeId);
			if (isConst)
				Decl = TEXT("const ") + Decl;

			TArray<TSharedPtr<FJsonValue>> PropDesc;
			PropDesc.Add(MakeShared<FJsonValueString>(*Decl));
			UnsentCount += 1;

			Properties->SetArrayField(ANSI_TO_TCHAR(Name), PropDesc);
		}

		for (FString& EnumValue : NS.Value.Enums)
		{
			TArray<TSharedPtr<FJsonValue>> PropDesc;
			PropDesc.Add(MakeShared<FJsonValueString>(NS.Key));
			UnsentCount += 1;

			Properties->SetArrayField(EnumValue, PropDesc);
		}

		NSDesc->SetObjectField(TEXT("properties"), Properties);
		NSDesc->SetArrayField(TEXT("methods"), Methods);
		Root->SetObjectField(NSName, NSDesc);

		const bool bShouldSend = UnsentCount > 10;
		if (bShouldSend)
		{
			SendTypes();
			UnsentCount = 0;
		}
	}
	
	SendTypes();
}

struct FExprElem
{
	FString Name;
	bool bIsSubscript = false;
};

static void ParseExpression(TArray<FExprElem>& Arr, const FString& Expr)
{
	int32 Pos = 0;
	int32 Len = Expr.Len();
	int32 TermStart = 0;

	int32 Depth = 0;
	while (Pos < Len)
	{
		auto Char = Expr[Pos];
		if (Char == '.')
		{
			if (TermStart != Pos)
			{
				FExprElem Elem;
				Elem.Name = Expr.Mid(TermStart, Pos - TermStart);
				Elem.bIsSubscript = false;
				Arr.Add(Elem);
			}

			TermStart = Pos + 1;
		}
		else if (Char == '[')
		{
			if (Depth == 0 && TermStart != Pos)
			{
				FExprElem Elem;
				Elem.Name = Expr.Mid(TermStart, Pos - TermStart);
				Elem.bIsSubscript = false;
				Arr.Add(Elem);
			}

			Depth += 1;
			TermStart = Pos + 1;
		}
		else if (Char == ']')
		{
			Depth -= 1;
			if (Depth == 0 && TermStart != Pos)
			{
				FExprElem Elem;
				Elem.Name = Expr.Mid(TermStart, Pos - TermStart);
				Elem.bIsSubscript = true;
				Arr.Add(Elem);

				TermStart = Pos + 1;
			}
		}

		++Pos;
	}

	if (TermStart != Pos)
	{
		FExprElem Elem;
		Elem.Name = Expr.Mid(TermStart, Pos - TermStart);
		Elem.bIsSubscript = false;
		Arr.Add(Elem);
	}
}

bool FAngelscriptDebugServer::GetDebuggerValue(const FString& Path, FDebuggerValue& CurrentValue, int32* InOutFrame, TArray<FDebuggerValue>* OutInnerValues)
{
	int32 Frame = 0;
	if (InOutFrame != nullptr)
		Frame = *InOutFrame;

	FString NamePath = Path;

	int32 ColonIndex;
	if (Path.FindChar(':', ColonIndex))
	{
		LexFromString(Frame, *Path.Left(ColonIndex));
		NamePath = Path.RightChop(ColonIndex+1);
	}

	TArray<FExprElem> Expr;
	ParseExpression(Expr, NamePath);

	if (InOutFrame != nullptr)
		*InOutFrame = Frame;

	if (Expr.Num() == 0)
		return false;

	bool bHasPrefix = false;
	bool bPrefixLocal = false;
	bool bPrefixThis = false;
	bool bPrefixModule = false;

	// Prefixes are parsed from the front of the names list
	if (Expr[0].Name == TEXT("%local%"))
	{
		bHasPrefix = true;
		bPrefixLocal = true;
	}
	else if (Expr[0].Name == TEXT("%this%"))
	{
		bHasPrefix = true;
		bPrefixThis = true;
	}
	else if (Expr[0].Name == TEXT("%module%"))
	{
		bHasPrefix = true;
		bPrefixModule = true;
	}

	if (bHasPrefix)
	{
		if (Expr.Num() == 1)
		{
			// This is a scope lookup, so create a dummy value that we can
			// lookup later.
			CurrentValue.Name = Expr[0].Name;
			CurrentValue.bHasMembers = true;
			return true;
		}

		if (bHasPrefix)
			Expr.RemoveAt(0);
	}

	bool bValidValue = false;

	auto* Context = asGetActiveContext();
	auto AnsiStartVar = TCHAR_TO_ANSI(*Expr[0].Name);

	// First lookup is special, it goes through scope detection
	// * Local variable Scope
	if (Context != nullptr && Frame < (int32)Context->GetCallstackSize() && (!bHasPrefix || bPrefixLocal))
	{
		int32 VarCount = Context->GetVarCount(Frame);
		for (int32 i = 0; i < VarCount; ++i)
		{
			if (!Context->IsVarInScope(i, Frame))
				continue;

			const char* VarName = Context->GetVarName(i, Frame);
			if (FCStringAnsi::Strcmp(VarName, AnsiStartVar) == 0)
			{
				auto Usage = FAngelscriptTypeUsage::FromTypeId(Context->GetVarTypeId(i, Frame));
				if (auto* VarAddress = Context->GetAddressOfVar(i, Frame))
				{
					if (Usage.GetDebuggerValue(VarAddress, CurrentValue))
					{
						bValidValue = true;
						break;
					}
				}
			}
		}
	}

	// * this Scope
	if (!bValidValue && Context != nullptr && Frame < (int32)Context->GetCallstackSize() && (!bHasPrefix || bPrefixThis) && Frame < 32)
	{
		int32 ThisTypeId = Context->GetThisTypeId(Frame);
		StackFrameThis[Frame] = ThisTypeId != 0 ? Context->GetThisPointer(Frame) : nullptr;
		if (StackFrameThis[Frame] != nullptr)
		{
			auto Usage = FAngelscriptTypeUsage::FromTypeId(ThisTypeId);

			bool bIsHandle = true;
			if (Usage.ScriptClass != nullptr && (Usage.ScriptClass->GetFlags() & asOBJ_VALUE) != 0)
				bIsHandle = false;

			void* Address = bIsHandle ? &StackFrameThis[Frame] : StackFrameThis[Frame];

			if (Expr[0].Name == TEXT("this"))
			{
				if (Usage.GetDebuggerValue(Address, CurrentValue))
					bValidValue = true;
			}
			else
			{
				if (Usage.GetDebuggerMember(Address, Expr[0].Name, CurrentValue))
					bValidValue = true;
			}
		}
	}

	// * Module Scope
	if (!bValidValue && Context != nullptr && Frame < (int32)Context->GetCallstackSize() && (!bHasPrefix || bPrefixModule))
	{
		auto* Function = Context->GetFunction(Frame);
		auto* Module = Function != nullptr ? Function->GetModule() : nullptr;
		if (Module != nullptr)
		{
			int32 VarCount = Module->GetGlobalVarCount();
			for (int32 i = 0; i < VarCount; ++i)
			{
				const char* VarName;
				int32 TypeId;
				Module->GetGlobalVar(i, &VarName, nullptr, &TypeId);

				if (FCStringAnsi::Strcmp(VarName, AnsiStartVar) == 0)
				{
					auto Usage = FAngelscriptTypeUsage::FromTypeId(TypeId);

					if (Usage.GetDebuggerValue(Module->GetAddressOfGlobalVar(i), CurrentValue))
					{
						bValidValue = true;
						break;
					}
				}
			}
		}
	}

	// * Engine global Scope
	// TODO?

	// No value was found in scope, nothing to show
	if (!bValidValue)
		return false;

	// Subsequent lookups are done from the existing debug value
	TArray<FDebuggerValue> ValueStack;
	ValueStack.Add(MoveTemp(CurrentValue));

	for (int32 i = 1, Count = Expr.Num(); i < Count; ++i)
	{
		const FDebuggerValue& TopValue = ValueStack.Last();
		if (!TopValue.bHasMembers)
		{
			bValidValue = false;
			break;
		}

		FString MemberName = Expr[i].Name;
		if (Expr[i].bIsSubscript)
		{
			// Subscripts should resolve as values to become members if possible
			FDebuggerValue InnerValue;
			int32 InnerFrame = Frame;
			if (GetDebuggerValue(MemberName, InnerValue, &InnerFrame))
				MemberName = InnerValue.Value;

			MemberName = TEXT("[") + MemberName + TEXT("]");
		}

		FDebuggerValue NewValue;
		if (TopValue.Usage.GetDebuggerMember(TopValue.Address, MemberName, NewValue))
		{
			ValueStack.Add(MoveTemp(NewValue));
		}
		else
		{
			break;
		}
	}

	CurrentValue = MoveTemp(ValueStack.Last());
	ValueStack.Pop();

	if (OutInnerValues != nullptr)
	{
		*OutInnerValues = MoveTemp(ValueStack);
		return bValidValue;
	}
	else
	{
		CurrentValue.Address = nullptr;
		CurrentValue.ClearLiteral();
		return bValidValue;
	}
}

bool FAngelscriptDebugServer::GetDebuggerScope(const FString& Path, FDebuggerScope& Scope)
{
	int32 Frame;
	FDebuggerValue CurrentValue;
	TArray<FDebuggerValue> InnerValues;
	if (!GetDebuggerValue(Path, CurrentValue, &Frame, &InnerValues))
		return false;

	// Values without members aren't a scope
	if (!CurrentValue.bHasMembers)
		return false;

	auto* Context = asGetActiveContext();

	// Special scopes are implemented here
	// * Local variable Scope
	if (CurrentValue.Name == TEXT("%local%"))
	{
		if (Context != nullptr && Frame < (int32)Context->GetCallstackSize())
		{
			int32 VarCount = Context->GetVarCount(Frame);
			for (int32 i = 0; i < VarCount; ++i)
			{
				if (!Context->IsVarInScope(i, Frame))
					continue;

				const char* VarName = Context->GetVarName(i, Frame);
				auto Usage = FAngelscriptTypeUsage::FromTypeId(Context->GetVarTypeId(i, Frame));

				FDebuggerValue VarValue;
				if (void* VarAddress = Context->GetAddressOfVar(i, Frame))
				{
					if (Usage.GetDebuggerValue(VarAddress, VarValue))
					{
						VarValue.Name = ANSI_TO_TCHAR(VarName);
						Scope.Values.Add(MoveTemp(VarValue));
					}
				}
			}
		}

		return true;
	}

	// * this Scope
	if (CurrentValue.Name == TEXT("%this%"))
	{
		if (Context != nullptr && Frame < (int32)Context->GetCallstackSize())
		{
			int32 ThisTypeId = Context->GetThisTypeId(Frame);
			void* ThisPtr = ThisTypeId != 0 ? Context->GetThisPointer(Frame) : nullptr;
			if (ThisPtr != nullptr)
			{
				auto Usage = FAngelscriptTypeUsage::FromTypeId(ThisTypeId);
				return Usage.GetDebuggerScope(&ThisPtr, Scope);
			}
		}

		return false;
	}

	// * Module Scope
	if (CurrentValue.Name == TEXT("%module%"))
	{
		if (Context != nullptr && Frame < (int32)Context->GetCallstackSize())
		{
			auto* Function = Context->GetFunction(Frame);
			auto* Module = Function != nullptr ? Function->GetModule() : nullptr;
			if (Module != nullptr)
			{
				int32 VarCount = Module->GetGlobalVarCount();
				for (int32 i = 0; i < VarCount; ++i)
				{
					const char* VarName;
					int32 TypeId;
					Module->GetGlobalVar(i, &VarName, nullptr, &TypeId);
					auto Usage = FAngelscriptTypeUsage::FromTypeId(TypeId);

					FDebuggerValue VarValue;
					if (Usage.GetDebuggerValue(Module->GetAddressOfGlobalVar(i), VarValue))
					{
						VarValue.Name = ANSI_TO_TCHAR(VarName);
						if (!VarValue.Name.StartsWith(TEXT("__")))
						{
							Scope.Values.Add(MoveTemp(VarValue));
						}
					}
				}
			}
		}

		return true;
	}

	// This was a regular variable scope, so perform its lookup
	return CurrentValue.Usage.GetDebuggerScope(CurrentValue.Address, Scope);
}

void FAngelscriptDebugServer::TrySendingMessages(FSocket* Client)
{
	TArray<FQueuedMessage>& Queue = QueuedSends.FindOrAdd(Client);
	while (Queue.Num() != 0)
	{
		FQueuedMessage& Msg = Queue[0];
		if (Msg.FirstTry < 0)
			Msg.FirstTry = FPlatformTime::Seconds();

		int32 BytesSent;
		if (!Client->Send(Msg.Buffer.GetData(), Msg.Buffer.Num(), BytesSent))
			break;

		Queue.RemoveAt(0);
	}
}