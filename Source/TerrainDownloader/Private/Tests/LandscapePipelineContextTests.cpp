#include "Pipeline/TerrainPipeline.h"
#include "Stages/SpawnLandscape.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Landscape.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "RenderingThread.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{
struct FDeferredHeightmap
{
	using FInput = FPNGResult;
	using FOutput = FPNGResult;
	TFuture<TTerrainResult<FOutput>> Execute(FInput Input, const FStageContext&) const
	{
		// Model a future completed on a bare worker, outside TaskGraph inheritance.
		return Async(EAsyncExecution::ThreadPool, [Input = MoveTemp(Input)]() mutable
		{
			return TTerrainResult<FOutput>::Success(MoveTemp(Input));
		});
	}
};

struct FRenderSpawnedLandscape
{
	using FInput = FSpawnLandscapeResult;
	using FOutput = FSpawnLandscapeResult;
	TTerrainResult<FOutput> Execute(FInput Input, const FStageContext&) const
	{
		check(IsInGameThread());
		if (ALandscape* Landscape = Input.Landscape.Get()) Landscape->ForceLayersFullUpdate();
		return TTerrainResult<FOutput>::Success(MoveTemp(Input));
	}
};

class FCheckLandscapeContext : public IAutomationLatentCommand
{
public:
	FCheckLandscapeContext(TFuture<TTerrainResult<FSpawnLandscapeResult>> InFuture, UWorld* InWorld, FAutomationTestBase* InTest)
		: Future(MoveTemp(InFuture)), World(InWorld), Test(InTest), Deadline(FPlatformTime::Seconds() + 30) {}
	virtual bool Update() override
	{
		if (!Future.IsReady())
		{
			if (FPlatformTime::Seconds() < Deadline) return false;
			Test->AddError(TEXT("Landscape pipeline context test timed out"));
			return true;
		}
		auto Result = Future.Consume();
		if (Test->TestTrue(TEXT("Worker/future/game-thread Landscape pipeline completes"), Result.GetStatus() == ETerrainResultStatus::Success))
		{
			auto Output = Result.TakeOutput();
			if (ALandscape* Landscape = Output.Landscape.Get())
			{
				Test->TestTrue(TEXT("Pipeline created Landscape components"), !Landscape->LandscapeComponents.IsEmpty());
				FlushRenderingCommands();
				World->DestroyActor(Landscape);
				FlushRenderingCommands();
			}
			else Test->AddError(TEXT("Landscape pipeline returned no actor"));
		}
		else if (Result.GetStatus() == ETerrainResultStatus::Failure) Test->AddError(Result.GetError().Message);
		return true;
	}
private:
	TFuture<TTerrainResult<FSpawnLandscapeResult>> Future;
	UWorld* World;
	FAutomationTestBase* Test;
	double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapePipelineContextTest, "GeoSim.TerrainPipeline.LandscapeTimeContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLandscapePipelineContextTest::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("TerrainLandscapeRenderTest")))
	{
		AddInfo(TEXT("Rendering test requires -TerrainLandscapeRenderTest and rendering enabled."));
		return true;
	}
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("Editor test world"), World)) return false;
	FPNGResult Input;
	Input.Width = Input.Height = 64;
	Input.Bounds = {TEXT("EPSG:3857"), 0, 0, 64, 64};
	Input.Encoding = {.MinElevationMeters = 0, .MaxElevationMeters = 100};
	Input.HeightData.Init(32768, 64 * 64);
	auto Run = MakeTerrainPipeline<FPNGResult>().Then(FDeferredHeightmap{})
		.Then(FSpawnLandscape(World), EStageExecutor::GameThread)
		.Then(FRenderSpawnedLandscape{}, EStageExecutor::GameThread).Start(MoveTemp(Input));
	ADD_LATENT_AUTOMATION_COMMAND(FCheckLandscapeContext(Run.TakeCompletion(), World, this));
	return true;
}
#endif
