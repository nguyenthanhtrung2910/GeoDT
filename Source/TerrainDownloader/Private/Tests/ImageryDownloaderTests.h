#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
class AImageryDownloader;

class FWaitForImageryDownload : public IAutomationLatentCommand
{
public:
	FWaitForImageryDownload(AImageryDownloader* InActor, FAutomationTestBase* InTest);
	virtual bool Update() override;
private:
	AImageryDownloader* Actor;
	FAutomationTestBase* Test;
	double Deadline;
};
#endif
