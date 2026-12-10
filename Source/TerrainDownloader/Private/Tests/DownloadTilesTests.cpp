#include "Blocks/DownloadTiles.h"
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
    FCheckTileDownload(TFuture<TImagePipelineResult<TArray<FTileBytes>>> InFuture, FAutomationTestBase* InTest,
        EImagePipelineResultStatus InExpected, int32 InCount, FTerrainCancellationSource InCancellation, bool InCancel)
        : Future(MoveTemp(InFuture)), Test(InTest), Expected(InExpected), Count(InCount),
          Cancellation(InCancellation), bCancel(InCancel), Deadline(FPlatformTime::Seconds() + 10) {}
    virtual bool Update() override
    {
        if (bCancel) { Cancellation.Cancel(); bCancel = false; }
        if (!Future.IsReady())
        {
            if (FPlatformTime::Seconds() < Deadline) return false;
            Test->AddError(TEXT("Download test timed out"));
            Cancellation.Cancel();
            return true;
        }
        auto Result = Future.Consume();
        if (!Test->TestTrue(TEXT("Download outcome"), Result.GetStatus() == Expected)) return true;
        if (Expected == EImagePipelineResultStatus::Success)
        {
            auto Tiles = Result.TakeOutput();
            Test->TestEqual(TEXT("All tiles returned"), Tiles.Num(), Count);
            int32 Column = 0;
            for (const auto& Tile : Tiles)
            {
                Test->TestTrue(TEXT("Exact binary bytes retained"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
                Test->TestEqual(TEXT("Tile ID preserved through download"), Tile.Id.Column, Column++);
            }
        }
        return true;
    }
private:
    TFuture<TImagePipelineResult<TArray<FTileBytes>>> Future;
    FAutomationTestBase* Test;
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
    TArray<FTileDescriptor> BlockingTiles;
    BlockingTiles.Add({{2, 0, 1}, BaseUrl + TEXT("/one")});
    BlockingTiles.Add({{2, 1, 1}, BaseUrl + TEXT("/two")});
    FTerrainCancellationSource BlockingCancellation;
    auto BlockingFuture = Async(EAsyncExecution::Thread,
        [Tiles = MoveTemp(BlockingTiles), Token = BlockingCancellation.GetToken()]() mutable
        {
            // Caller chooses to wait synchronously for this asynchronous block.
            return FDownloadTiles({}).Execute(MoveTemp(Tiles), {Token, {}}).Consume();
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
        auto Tiles = BlockingResult.TakeOutput();
        TestEqual(TEXT("Both tiles downloaded"), Tiles.Num(), 2);
        for (const auto& Tile : Tiles)
            TestTrue(TEXT("Downloaded bytes preserved"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
    }

    auto Queue = [this, &BaseUrl](TArray<FString> Paths, EImagePipelineResultStatus Expected, int64 Budget, bool bCancel)
    {
        TArray<FTileDescriptor> Tiles;
        for (const auto& Path : Paths)
        {
            auto& Tile = Tiles.Emplace_GetRef();
            Tile.Url = BaseUrl + Path;
            Tile.Id = {.Level = 2, .Column = Tiles.Num() - 1, .Row = 1};
        }
        FDownloadParams Settings;
        Settings.MaxConcurrentRequests = 2;
        Settings.MaxRetries = 1;
        Settings.TimeoutSeconds = 5;
        Settings.MaxResidentBytes = Budget;
        FTerrainCancellationSource Cancellation;
        auto Future = FDownloadTiles(Settings).Execute(MoveTemp(Tiles), {Cancellation.GetToken(), {}});
        ADD_LATENT_AUTOMATION_COMMAND(FCheckTileDownload(MoveTemp(Future), this, Expected, Paths.Num(), Cancellation, bCancel));
    };
    Queue({TEXT("/one"), TEXT("/two"), TEXT("/retry")}, EImagePipelineResultStatus::Success, 1024, false);
    Queue({TEXT("/missing")}, EImagePipelineResultStatus::Failure, 1024, false);
    Queue({TEXT("/large")}, EImagePipelineResultStatus::Failure, 1, false);
    Queue({TEXT("/slow")}, EImagePipelineResultStatus::Cancelled, 1024, true);
    Queue({}, EImagePipelineResultStatus::Success, 1024, false);
    return true;
}
#endif
