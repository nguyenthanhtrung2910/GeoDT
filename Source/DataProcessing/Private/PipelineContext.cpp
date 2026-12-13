#include "PipelineContext.h"
#include "Async/Async.h"
#include <atomic>

struct FCancellationState
{
	std::atomic<bool> Requested{false};
};

struct FProgressState
{
	FProgressCallback Callback;
	int32 StageIndex = 0;
	int32 StageCount = 1;
};

bool FCancellationToken::IsCancellationRequested() const
{
	return State && State->Requested.load();
}

FCancellationSource::FCancellationSource()
	: State(MakeShared<FCancellationState, ESPMode::ThreadSafe>())
{
}

FCancellationToken FCancellationSource::GetToken() const
{
	FCancellationToken Token;
	Token.State = State;
	return Token;
}

void FCancellationSource::Cancel() const { State->Requested.store(true); }

FStageProgressReporter::FStageProgressReporter(FProgressCallback Callback, const int32 StageIndex,
                                               const int32 StageCount)
	: State(MakeShared<FProgressState, ESPMode::ThreadSafe>())
{
	check(StageCount > 0);
	State->Callback = MoveTemp(Callback);
	State->StageIndex = StageIndex;
	State->StageCount = StageCount;
}

void FStageProgressReporter::Report(const double Fraction, const FString& Message) const
{
	if (!State || !FMath::IsFinite(Fraction)) return;
	const double Overall = (State->StageIndex + FMath::Clamp(Fraction, 0.0, 1.0)) / State->StageCount;
	AsyncTask(ENamedThreads::GameThread, [Progress = State, Overall, Message]
	{
		Progress->Callback.ExecuteIfBound(Overall, Message);
	});
}
