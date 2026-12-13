#include "Pipeline/ImagePipeline.h"
#include "Async/Async.h"
#include "HAL/PlatformTLS.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
class FCheckTileDownload : public IAutomationLatentCommand
{
public:
    FCheckTileDownload(TFuture<TImagePipelineResult<void>> InFuture, FAutomationTestBase* InTest,
        TSharedRef<FImagePipeline, ESPMode::ThreadSafe> InPipeline, EImagePipelineResultStatus InExpected, int32 InCount, FTerrainCancellationSource InCancellation, bool InCancel)
        : Future(MoveTemp(InFuture)), Pipeline(InPipeline), Test(InTest), Expected(InExpected), Count(InCount),
          Cancellation(InCancellation), bCancel(InCancel), Deadline(FPlatformTime::Seconds() + 10) {}
    virtual bool Update() override
    {
        if (bCancel) { Cancellation.Cancel(); bCancel = false; }
        if (!Future.IsReady())
        {
            if (FPlatformTime::Seconds() < Deadline) return false;
            if (!bTimedOut) Test->AddError(TEXT("Download test timed out"));
            bTimedOut = true;
            Cancellation.Cancel();
            return false;
        }
        auto Result = Future.Consume();
        if (!Test->TestTrue(TEXT("Download outcome"), Result.GetStatus() == Expected)) return true;
        if (Expected == EImagePipelineResultStatus::Success)
        {
            Test->TestEqual(TEXT("All tiles returned"), Pipeline->Tiles.Num(), Count);
            int32 Column = 0;
            for (const auto& Tile : Pipeline->Tiles)
            {
                Test->TestTrue(TEXT("Exact binary bytes retained"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
                Test->TestEqual(TEXT("Tile ID preserved through download"), Tile.Id.Column, Column++);
            }
        }
        return true;
    }
private:
    TFuture<TImagePipelineResult<void>> Future;
    TSharedRef<FImagePipeline, ESPMode::ThreadSafe> Pipeline;
    FAutomationTestBase* Test;
    bool bTimedOut = false;
    EImagePipelineResultStatus Expected;
    int32 Count;
    FTerrainCancellationSource Cancellation;
    bool bCancel;
    double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDownloadTilesTest, "GeoSim.Terrain.DownloadTiles",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDownloadTilesTest::RunTest(const FString&)
{
    FString BaseUrl;
    if (!FParse::Value(FCommandLine::Get(), TEXT("TerrainDownloadTestURL="), BaseUrl))
    {
        AddWarning(TEXT("Local HTTP integration test skipped: start Fixtures/tile_server.py and pass -TerrainDownloadTestURL=http://127.0.0.1:18796"));
        return true;
    }
    // Deliberately do not pump the game thread while real HTTP requests complete.
    // This would time out if startup, completion, or retries still required game-thread callbacks.
    const auto BlockingPipeline = MakeShared<FImagePipeline, ESPMode::ThreadSafe>();
    auto& BlockingTiles = BlockingPipeline->Tiles;
    BlockingTiles.Add({.Id = {.Level = 2, .Column = 0, .Row = 1}});
    BlockingTiles.Add({.Id = {.Level = 2, .Column = 1, .Row = 1}});
    FTerrainCancellationSource BlockingCancellation;
    const FString BlockingURL = BaseUrl + TEXT("/tiles/{z}/{x}/{y}.png?copy={x}&token=keep");
    auto BlockingFuture = Async(EAsyncExecution::Thread,
        [BlockingPipeline, BlockingURL, Token = BlockingCancellation.GetToken()]()
        {
            return [&]() { (*BlockingPipeline).Parameters.Download = FDownloadParams{.ServiceUrl = BlockingURL}; return (*BlockingPipeline).DownloadTiles({Token, {}}); }();
        });
    if (!TestTrue(TEXT("HTTP pipeline completes without game-thread ticks"),
        BlockingFuture.WaitFor(FTimespan::FromSeconds(10))))
    {
        BlockingCancellation.Cancel();
        return false;
    }
    auto BlockingResult = BlockingFuture.Consume();
    if (TestTrue(TEXT("Blocking worker download succeeds"), BlockingResult.GetStatus() == EImagePipelineResultStatus::Success))
    {
        TestEqual(TEXT("Both tiles filled"), BlockingPipeline->Tiles.Num(), 2);
        for (const auto& Tile : BlockingPipeline->Tiles)
            TestTrue(TEXT("Downloaded bytes preserved"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
    }

    auto Queue = [this, &BaseUrl](const FString& Path, int32 Count, EImagePipelineResultStatus Expected, int64 Budget, bool bCancel)
    {
        const auto Pipeline = MakeShared<FImagePipeline, ESPMode::ThreadSafe>();
        auto& Tiles = Pipeline->Tiles;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            auto& Tile = Tiles.Emplace_GetRef();
            Tile.Id = {.Level = 2, .Column = Pipeline->Tiles.Num() - 1, .Row = 1};
        }
        FDownloadParams Settings{.ServiceUrl = BaseUrl + Path};
        Settings.MaxConcurrentRequests = 2;
        Settings.MaxRetries = 1;
        Settings.TimeoutSeconds = 5;
        Settings.MaxResidentBytes = Budget;
        FTerrainCancellationSource Cancellation;
        auto Future = Async(EAsyncExecution::ThreadPool, [Pipeline, Settings, Token = Cancellation.GetToken()]()
        {
            return [&]() { (*Pipeline).Parameters.Download = Settings; return (*Pipeline).DownloadTiles({Token, {}}); }();
        });
        ADD_LATENT_AUTOMATION_COMMAND(FCheckTileDownload(MoveTemp(Future), this, Pipeline, Expected, Count, Cancellation, bCancel));
    };
    Queue(TEXT("/one"), 2, EImagePipelineResultStatus::Success, 1024, false);
    Queue(TEXT("/retry"), 1, EImagePipelineResultStatus::Success, 1024, false);
    Queue(TEXT("/missing"), 1, EImagePipelineResultStatus::Failure, 1024, false);
    Queue(TEXT("/large"), 1, EImagePipelineResultStatus::Failure, 1, false);
    Queue(TEXT("/slow"), 1, EImagePipelineResultStatus::Cancelled, 1024, true);
    Queue(TEXT("/one"), 0, EImagePipelineResultStatus::Success, 1024, false);
    return true;
}
#endif
