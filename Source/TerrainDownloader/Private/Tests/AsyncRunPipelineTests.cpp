#include "AsyncRunPipelineTests.h"
#if WITH_DEV_AUTOMATION_TESTS

FTestImageBlock::FTestImageBlock(FImagePipeline& InPipeline, TSharedRef<FPipelineTestState, ESPMode::ThreadSafe> InState, bool bInFail, bool bInCancelAfter)
    : IImagePipelineBlock{InPipeline}, State(InState), bFail(bInFail), bCancelAfter(bInCancelAfter) {}
TImagePipelineResult<void> FTestImageBlock::Execute(const FBlockContext&) const
{
    using FResult = TImagePipelineResult<void>;
    State->RanOnWorker.Store(!IsInGameThread());
    if (bCancelAfter) State->Cancellation.Cancel();
    if (bFail) return FResult::Failure({.Code = TEXT("TestFailure"), .Message = TEXT("Expected test failure")});
    Pipeline.Heightmap.Emplace(FHeightMapResult{.Width = 42});
    return FResult::Success();
}
FWaitForPipelineCompletion::FWaitForPipelineCompletion(TSharedRef<FPipelineTestState, ESPMode::ThreadSafe> InState, FAutomationTestBase* InTest)
    : State(InState), Test(InTest), Deadline(FPlatformTime::Seconds() + 15) {}
bool FWaitForPipelineCompletion::Update()
{
    if (State->Callbacks == 0 && FPlatformTime::Seconds() < Deadline) return false;
    Test->TestEqual(TEXT("Completion called exactly once"), State->Callbacks, 1);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncRunPipelineTest, "GeoSim.Terrain.AsyncRunPipeline",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAsyncRunPipelineTest::RunTest(const FString&)
{
    for (int32 Case = 0; Case < 4; ++Case)
    {
        const auto State = MakeShared<FPipelineTestState, ESPMode::ThreadSafe>();
        if (Case == 2) State->Cancellation.Cancel();
        const EImagePipelineResultStatus Expected = Case >= 2 ? EImagePipelineResultStatus::Cancelled
            : Case == 1 ? EImagePipelineResultStatus::Failure : EImagePipelineResultStatus::Success;
        {
            const auto Pipeline = MakeShared<FImagePipeline, ESPMode::ThreadSafe>();
            Pipeline->Add(MakeUnique<FTestImageBlock>(*Pipeline, State, Case == 1, Case == 3));
            Pipeline->AsyncRun({.Cancellation = State->Cancellation.GetToken()},
                [this, State, Expected, Case, WeakPipeline = TWeakPtr<FImagePipeline, ESPMode::ThreadSafe>{Pipeline}](TImagePipelineResult<void>& Result)
                {
                    ++State->Callbacks;
                    TestTrue(TEXT("Completion runs on game thread"), IsInGameThread());
                    TestTrue(TEXT("Expected completion status"), Result.GetStatus() == Expected);
                    TestTrue(TEXT("Run executes on worker or is skipped for pre-cancellation"), Case == 2 ? !State->RanOnWorker.Load() : State->RanOnWorker.Load());
                    if (Result.GetStatus() == EImagePipelineResultStatus::Success) TestEqual(TEXT("Output delivered"), WeakPipeline.Pin()->Heightmap->Width, 42);
                    if (Result.GetStatus() == EImagePipelineResultStatus::Failure) TestEqual(TEXT("Error delivered"), Result.GetError().Code, FName(TEXT("TestFailure")));
                });
            TestEqual(TEXT("Completion is deferred until a later tick"), State->Callbacks, 0);
        } // Caller drops its pipeline reference immediately; the async job retains it.
        ADD_LATENT_AUTOMATION_COMMAND(FWaitForPipelineCompletion(State, this));
    }
    return true;
}
#endif
