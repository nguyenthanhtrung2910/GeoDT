#include "AsyncRunPipelineTests.h"
#if WITH_DEV_AUTOMATION_TESTS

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
    for (const bool bCancel : {false, true})
    {
        const auto State = MakeShared<FPipelineTestState, ESPMode::ThreadSafe>();
        if (bCancel) State->Cancellation.Cancel();
        {
            const auto Pipeline = MakeShared<FImagePipeline, ESPMode::ThreadSafe>();
            Pipeline->Parameters.Tiles.Level = 31;
            Pipeline->AsyncRun({.Cancellation = State->Cancellation.GetToken()},
                [this, State, bCancel, WeakPipeline = TWeakPtr<FImagePipeline, ESPMode::ThreadSafe>{Pipeline}](FImagePipeline::FResult& Result)
                {
                    ++State->Callbacks;
                    TestTrue(TEXT("Completion runs on game thread"), IsInGameThread());
                    TestTrue(TEXT("Pipeline retained until completion"), WeakPipeline.IsValid());
                    TestTrue(TEXT("Expected status"), Result.GetStatus() == (bCancel ? EImagePipelineResultStatus::Cancelled : EImagePipelineResultStatus::Failure));
                    if (!bCancel) TestEqual(TEXT("Stage error propagated"), Result.GetError().Code, FName{TEXT("InvalidTileSettings")});
                });
            TestEqual(TEXT("Completion deferred until next tick"), State->Callbacks, 0);
        }
        ADD_LATENT_AUTOMATION_COMMAND(FWaitForPipelineCompletion(State, this));
    }
    return true;
}
#endif
