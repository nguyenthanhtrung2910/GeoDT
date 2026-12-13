#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"

enum class EPipelineResultStatus : uint8
{
	Success,
	Failure,
	Cancelled
};

struct FPipelineError
{
	FName Code;
	FString Message;
};

// Only success owns an output. Accessors and factories will enforce that invariant.
template <typename TValue>
class TPipelineResult
{
public:
	static TPipelineResult Success(TValue Value)
	{
		TPipelineResult Result;
		Result.Status = EPipelineResultStatus::Success;
		Result.Output.Emplace(MoveTemp(Value));
		return Result;
	}

	static TPipelineResult Failure(FPipelineError InError)
	{
		TPipelineResult Result;
		Result.Status = EPipelineResultStatus::Failure;
		Result.Error.Emplace(MoveTemp(InError));
		return Result;
	}

	static TPipelineResult Cancelled() { return TPipelineResult(); }

	EPipelineResultStatus GetStatus() const { return Status; }

	TValue TakeOutput()
	{
		check(Status == EPipelineResultStatus::Success && Output.IsSet());
		TValue Value = MoveTemp(Output.GetValue());
		Output.Reset();
		return Value;
	}

	const FPipelineError& GetError() const
	{
		check(Status == EPipelineResultStatus::Failure && Error.IsSet());
		return Error.GetValue();
	}

private:
	TPipelineResult() = default;
	EPipelineResultStatus Status = EPipelineResultStatus::Cancelled;
	TOptional<TValue> Output;
	TOptional<FPipelineError> Error;
};

// Completion for blocks that modify caller-owned data instead of producing an output.
template <>
class TPipelineResult<void>
{
public:
	static TPipelineResult Success()
	{
		TPipelineResult Result{};
		Result.Status = EPipelineResultStatus::Success;
		return Result;
	}

	static TPipelineResult Failure(FPipelineError InError)
	{
		TPipelineResult Result{};
		Result.Status = EPipelineResultStatus::Failure;
		Result.Error.Emplace(MoveTemp(InError));
		return Result;
	}

	static TPipelineResult Cancelled() { return TPipelineResult{}; }
	EPipelineResultStatus GetStatus() const { return Status; }

	const FPipelineError& GetError() const
	{
		check(Status == EPipelineResultStatus::Failure);
		return Error.GetValue();
	}

private:
	EPipelineResultStatus Status = EPipelineResultStatus::Cancelled;
	TOptional<FPipelineError> Error;
};
