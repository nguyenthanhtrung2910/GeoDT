#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"

struct FTerrainCancellationState;
struct FTerrainProgressState;
DECLARE_DELEGATE_TwoParams(FTerrainProgressCallback, double, const FString&);

class TERRAINDOWNLOADER_API FCancellationToken
{
public:
    bool IsCancellationRequested() const;
private:
    TSharedPtr<FTerrainCancellationState, ESPMode::ThreadSafe> State;
    friend class FTerrainCancellationSource;
};

class TERRAINDOWNLOADER_API FTerrainCancellationSource
{
public:
    FTerrainCancellationSource();
    FCancellationToken GetToken() const;
    void Cancel() const;
private:
    TSharedPtr<FTerrainCancellationState, ESPMode::ThreadSafe> State;
};

class TERRAINDOWNLOADER_API FStageProgressReporter
{
public:
    FStageProgressReporter() = default;
    FStageProgressReporter(FTerrainProgressCallback Callback, int32 StageIndex, int32 StageCount);
    void Report(double Fraction, const FString& Message) const;
private:
    TSharedPtr<FTerrainProgressState, ESPMode::ThreadSafe> State;
};

// Shared block controls. The caller chooses execution order and how to wait.
struct FBlockContext
{
    FCancellationToken Cancellation;
    FStageProgressReporter Progress;
};
