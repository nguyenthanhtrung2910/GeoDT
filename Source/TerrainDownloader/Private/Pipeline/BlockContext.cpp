#include "Pipeline/BlockContext.h"
#include "Async/Async.h"
#include <atomic>

struct FTerrainCancellationState
{
    std::atomic<bool> Requested{false};
};
struct FTerrainProgressState
{
    FTerrainProgressCallback Callback;
    int32 StageIndex = 0;
    int32 StageCount = 1;
};
bool FCancellationToken::IsCancellationRequested() const
{
    return State && State->Requested.load();
}
FTerrainCancellationSource::FTerrainCancellationSource()
    : State(MakeShared<FTerrainCancellationState, ESPMode::ThreadSafe>()) {}
FCancellationToken FTerrainCancellationSource::GetToken() const
{
    FCancellationToken Token;
    Token.State = State;
    return Token;
}
void FTerrainCancellationSource::Cancel() const { State->Requested.store(true); }
FStageProgressReporter::FStageProgressReporter(FTerrainProgressCallback Callback, int32 StageIndex, int32 StageCount)
    : State(MakeShared<FTerrainProgressState, ESPMode::ThreadSafe>())
{
    check(StageCount > 0);
    State->Callback = MoveTemp(Callback);
    State->StageIndex = StageIndex;
    State->StageCount = StageCount;
}
void FStageProgressReporter::Report(double Fraction, const FString& Message) const
{
    if (!State || !FMath::IsFinite(Fraction)) return;
    const double Overall = (State->StageIndex + FMath::Clamp(Fraction, 0.0, 1.0)) / State->StageCount;
    AsyncTask(ENamedThreads::GameThread, [Progress = State, Overall, Message]
    {
        Progress->Callback.ExecuteIfBound(Overall, Message);
    });
}
