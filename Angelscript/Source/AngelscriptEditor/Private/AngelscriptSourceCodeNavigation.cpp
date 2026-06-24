#include "SourceCodeNavigation.h"
#include "ClassGenerator/ASClass.h"

class FAngelscriptSourceCodeNavigation : public ISourceCodeNavigationHandler
{
public:
	virtual bool CanNavigateToClass(const UClass* InClass) override
	{
		auto* ASClass = Cast<const UASClass>(InClass);
		if (ASClass != nullptr)
			return true;
		return false;
	};

	virtual bool NavigateToClass(const UClass* InClass) override
	{
		auto* ASClass = Cast<const UASClass>(InClass);
		if (ASClass == nullptr)
			return false;
		FString Path = ASClass->GetSourceFilePath();
		if (Path.Len() == 0)
			return false;
		OpenFile(Path);
		return true;
	};

	virtual bool CanNavigateToFunction(const UFunction* InFunction) override
	{
		auto* ASFunc = Cast<const UASFunction>(InFunction);
		if (ASFunc == nullptr)
			return false;
		return true;
	};

	virtual bool NavigateToFunction(const UFunction* InFunction) override
	{
		auto* ASFunc = Cast<const UASFunction>(InFunction);
		if (ASFunc == nullptr)
			return false;
		FString Path = ASFunc->GetSourceFilePath();
		if (Path.Len() == 0)
			return false;

		OpenFile(Path, ASFunc->GetSourceLineNumber());
		return true;
	};

	void OpenFile(const FString& Path, int LineNo = -1)
	{
		if (LineNo != -1)
			FPlatformMisc::OsExecute(nullptr, TEXT("code"), *FString::Printf(TEXT("--goto \"%s:%d\""), *Path, LineNo));
		else
			FPlatformMisc::OsExecute(nullptr, TEXT("code"), *FString::Printf(TEXT("\"%s\""), *Path));
	}
};

void RegisterAngelscriptSourceNavigation()
{
	FSourceCodeNavigation::AddNavigationHandler(new FAngelscriptSourceCodeNavigation);
}
