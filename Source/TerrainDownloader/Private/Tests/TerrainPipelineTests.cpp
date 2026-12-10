#include "Pipeline/TerrainPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/AppTime.h"

namespace TerrainPipelineTests
{
struct FAdd
{
	using FInput = int32;
	using FOutput = int32;
	int32 Amount;
	TTerrainResult<int32> Execute(int32 Value, const FStageContext&)
	{
		return TTerrainResult<int32>::Success(Value + Amount);
	}
};

struct FAsyncDouble
{
	using FInput = int32;
	using FOutput = TUniquePtr<int32>;
	TFuture<TTerrainResult<FOutput>> Execute(int32 Value, const FStageContext&)
	{
		return Async(EAsyncExecution::ThreadPool, [Value]
		{
			return TTerrainResult<FOutput>::Success(MakeUnique<int32>(Value * 2));
		});
	}
};

struct FUnwrap
{
	using FInput = TUniquePtr<int32>;
	using FOutput = int32;
	TTerrainResult<int32> Execute(FInput Value, const FStageContext&)
	{
		return TTerrainResult<int32>::Success(*Value);
	}
};

struct FDeferred
{
	using FInput = int32;
	using FOutput = int32;
	TSharedRef<TPromise<void>, ESPMode::ThreadSafe> Started;
	TSharedRef<TPromise<TTerrainResult<int32>>, ESPMode::ThreadSafe> Completion;
	TFuture<TTerrainResult<int32>> Execute(int32, const FStageContext&)
	{
		auto Future = Completion->GetFuture();
		Started->SetValue();
		return Future;
	}
};

struct FGameThreadStage
{
	using FInput = int32;
	using FOutput = int32;
	TTerrainResult<int32> Execute(int32 Value, const FStageContext& Context)
	{
		Context.Progress.Report(1.0, TEXT("Game-thread stage complete"));
		return TTerrainResult<int32>::Success(IsInGameThread() ? Value : -1);
	}
};

struct FCheckAppTime
{
	using FInput = int32;
	using FOutput = int32;
	double ExpectedTime;
	TTerrainResult<int32> Execute(int32 Value, const FStageContext&)
	{
		// This accessor ensures when called on a worker without inherited time context.
		if (FAppTime::GetCurrentTime() != ExpectedTime)
			return TTerrainResult<int32>::Failure({.Code = TEXT("WrongAppTime"), .Message = TEXT("Pipeline did not preserve the inherited frame time.")});
		return TTerrainResult<int32>::Success(Value);
	}
};

class FCheckGameThreadResult : public IAutomationLatentCommand
{
public:
	FCheckGameThreadResult(TFuture<TTerrainResult<int32>> InFuture, FAutomationTestBase* InTest)
		: Future(MoveTemp(InFuture)), Test(InTest), Deadline(FPlatformTime::Seconds() + 5.0) {}
	virtual bool Update() override
	{
		if (!Future.IsReady())
		{
			if (FPlatformTime::Seconds() < Deadline) return false;
			Test->AddError(TEXT("Game-thread continuation timed out"));
			return true;
		}
		auto Result = Future.Consume();
		Test->TestTrue(TEXT("Game-thread chain succeeds"), Result.GetStatus() == ETerrainResultStatus::Success);
		if (Result.GetStatus() == ETerrainResultStatus::Success)
			Test->TestEqual(TEXT("Worker/game-thread/worker scheduling"), Result.TakeOutput(), 10);
		return true;
	}
private:
	TFuture<TTerrainResult<int32>> Future;
	FAutomationTestBase* Test;
	double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainPipelineTest, "GeoSim.TerrainPipeline.Execution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTerrainPipelineTest::RunTest(const FString&)
{
	using namespace TerrainPipelineTests;
	const FTimespan Timeout = FTimespan::FromSeconds(5);
	auto Pipeline = MakeTerrainPipeline<int32>().Then(FAdd{3}).Then(FAsyncDouble{}).Then(FUnwrap{});
	auto Run = MoveTemp(Pipeline).Start(4);
	auto Future = Run.TakeCompletion();
	if (!TestTrue(TEXT("Mixed chain completes without game-thread work"), Future.WaitFor(Timeout))) return false;
	auto Result = Future.Consume();
	TestTrue(TEXT("Mixed chain succeeds"), Result.GetStatus() == ETerrainResultStatus::Success);
	if (Result.GetStatus() == ETerrainResultStatus::Success)
		TestEqual(TEXT("Typed move-only intermediate is passed to the next stage"), Result.TakeOutput(), 14);

	for (bool bCancel : {false, true})
	{
		auto Started = MakeShared<TPromise<void>, ESPMode::ThreadSafe>();
		auto StartedFuture = Started->GetFuture();
		auto Completion = MakeShared<TPromise<TTerrainResult<int32>>, ESPMode::ThreadSafe>();
		auto DeferredRun = MakeTerrainPipeline<int32>().Then(FDeferred{Started, Completion}).Then(FAdd{1}).Start(0);
		auto DeferredFuture = DeferredRun.TakeCompletion();
		if (!TestTrue(TEXT("Async stage started"), StartedFuture.WaitFor(Timeout))) return false;
		TestFalse(TEXT("Pending stage does not complete the run"), DeferredFuture.IsReady());
		if (bCancel)
		{
			DeferredRun.Cancel();
			TestFalse(TEXT("Cancellation waits for active work"), DeferredFuture.IsReady());
			Completion->SetValue(TTerrainResult<int32>::Success(7));
		}
		else
		{
			Completion->SetValue(TTerrainResult<int32>::Failure({TEXT("TestFailure"), TEXT("Expected")}));
		}
		if (!TestTrue(TEXT("Deferred run completes"), DeferredFuture.WaitFor(Timeout))) return false;
		auto DeferredResult = DeferredFuture.Consume();
		TestTrue(TEXT("Terminal outcome is propagated"), DeferredResult.GetStatus() ==
			(bCancel ? ETerrainResultStatus::Cancelled : ETerrainResultStatus::Failure));
		if (!bCancel) TestEqual(TEXT("Error retained"), DeferredResult.GetError().Code, FName(TEXT("TestFailure")));
	}

	auto EmptyRun = MakeTerrainPipeline<int32>().Start(42);
	TestEqual(TEXT("Empty chain returns input"), EmptyRun.TakeCompletion().Consume().TakeOutput(), 42);
	auto GameRun = MakeTerrainPipeline<int32>().Then(FAdd{2})
		.Then(FGameThreadStage{}, EStageExecutor::GameThread).Then(FAdd{3}).Start(5);
	ADD_LATENT_AUTOMATION_COMMAND(FCheckGameThreadResult(GameRun.TakeCompletion(), this));
	// FAsyncDouble completes on a raw thread-pool thread without its own context.
	// Both the future continuation and each following stage must preserve the snapshot.
	const double FrameTime = FAppTime::GetCurrentTime();
	auto TimeRun = MakeTerrainPipeline<int32>().Then(FCheckAppTime{FrameTime})
		.Then(FAsyncDouble{}).Then(FUnwrap{}).Then(FCheckAppTime{FrameTime})
		.Then(FCheckAppTime{FrameTime}, EStageExecutor::GameThread)
		.Then(FCheckAppTime{FrameTime}).Start(5);
	ADD_LATENT_AUTOMATION_COMMAND(FCheckGameThreadResult(TimeRun.TakeCompletion(), this));
	return true;
}
#endif
