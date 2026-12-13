#include "ProcessingPipeline.h"
#include "Async/Async.h"

FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count)
{
	const auto Callback = FProgressCallback::CreateLambda(
		[Progress = Context.Progress, Index, Count](double Fraction, const FString& Message)
		{
			Progress.Report((Index + Fraction) / Count, Message);
		});
	return {.Cancellation = Context.Cancellation, .Progress = FStageProgressReporter{Callback, 0, 1}};
}

void FProcessingPipeline::AsyncRun(const FBlockContext& Context, TFunction<void(FResult&)> Completion)
{
	check(IsInGameThread());
	const auto Pipeline = AsShared();
	Async(EAsyncExecution::ThreadPool, [Pipeline, Context, Completion = MoveTemp(Completion)]() mutable
	{
		auto Result = Pipeline->Run(Context);
		Async(EAsyncExecution::TaskGraphMainTick,
		      [Pipeline, Result = MoveTemp(Result), Cancellation = Context.Cancellation, Completion =
			      MoveTemp(Completion)]() mutable
		      {
			      check(IsInGameThread());
			      if (Cancellation.IsCancellationRequested() && Result.GetStatus() ==
				      EPipelineResultStatus::Success)
				      Result = FResult::Cancelled();
			      if (Completion) Completion(Result);
		      });
	});
}

