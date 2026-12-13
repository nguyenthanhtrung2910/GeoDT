#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "Pipeline/ImagePipeline.h"
#include "Pipeline/ImagePipelineBlock.h"
#include "Misc/AutomationTest.h"

struct FPipelineTestState
{
    TAtomic<bool> RanOnWorker{false};
    int32 Callbacks = 0;
    FTerrainCancellationSource Cancellation;
};
class FTestImageBlock : public IImagePipelineBlock
{
public:
    FTestImageBlock(FImagePipeline& InPipeline, TSharedRef<FPipelineTestState, ESPMode::ThreadSafe> InState, bool bInFail, bool bInCancelAfter);
    TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;
private:
    TSharedRef<FPipelineTestState, ESPMode::ThreadSafe> State;
    bool bFail;
    bool bCancelAfter;
};
class FWaitForPipelineCompletion : public IAutomationLatentCommand
{
public:
    FWaitForPipelineCompletion(TSharedRef<FPipelineTestState, ESPMode::ThreadSafe> InState, FAutomationTestBase* InTest);
    bool Update() override;
private:
    TSharedRef<FPipelineTestState, ESPMode::ThreadSafe> State;
    FAutomationTestBase* Test;
    double Deadline;
};
#endif
