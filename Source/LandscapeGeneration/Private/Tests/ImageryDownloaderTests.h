#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
class ALandscapeGenerator;

class FWaitForImageryDownload : public IAutomationLatentCommand
{
public:
	FWaitForImageryDownload(ALandscapeGenerator* InActor, FAutomationTestBase* InTest);
	virtual bool Update() override;
private:
	ALandscapeGenerator* Actor;
	FAutomationTestBase* Test;
	double Deadline;
    bool bRegenerated = false;
};
#endif
