#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"

enum class ETerrainResultStatus : uint8
{
	Success,
	Failure,
	Cancelled
};

struct FTerrainError
{
	FName Code;
	FString Message;
};

// Only success owns an output. Accessors and factories will enforce that invariant.
template <typename TValue>
class TTerrainResult
{
public:
	static TTerrainResult Success(TValue Value)
	{
		TTerrainResult Result;
		Result.Status = ETerrainResultStatus::Success;
		Result.Output.Emplace(MoveTemp(Value));
		return Result;
	}
	static TTerrainResult Failure(FTerrainError InError)
	{
		TTerrainResult Result;
		Result.Status = ETerrainResultStatus::Failure;
		Result.Error.Emplace(MoveTemp(InError));
		return Result;
	}
	static TTerrainResult Cancelled() { return TTerrainResult(); }

	ETerrainResultStatus GetStatus() const { return Status; }
	TValue TakeOutput()
	{
		check(Status == ETerrainResultStatus::Success && Output.IsSet());
		TValue Value = MoveTemp(Output.GetValue());
		Output.Reset();
		return Value;
	}
	const FTerrainError& GetError() const
	{
		check(Status == ETerrainResultStatus::Failure && Error.IsSet());
		return Error.GetValue();
	}

private:
	TTerrainResult() = default;
	ETerrainResultStatus Status = ETerrainResultStatus::Cancelled;
	TOptional<TValue> Output;
	TOptional<FTerrainError> Error;
};
