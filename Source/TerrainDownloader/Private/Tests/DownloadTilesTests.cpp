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
    FCheckTileDownload(TFuture<TImagePipelineResult<void>> InFuture, FAutomationTestBase* InTest,
        TSharedRef<TArray<FTile>> InTiles, EImagePipelineResultStatus InExpected, int32 InCount, FTerrainCancellationSource InCancellation, bool InCancel)
        : Future(MoveTemp(InFuture)), Tiles(InTiles), Test(InTest), Expected(InExpected), Count(InCount),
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
            Test->TestEqual(TEXT("All tiles returned"), Tiles->Num(), Count);
            int32 Column = 0;
            for (const auto& Tile : *Tiles)
            {
                Test->TestTrue(TEXT("Exact binary bytes retained"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
                Test->TestEqual(TEXT("Tile ID preserved through download"), Tile.Id.Column, Column++);
            }
        }
        return true;
    }
private:
    TFuture<TImagePipelineResult<void>> Future;
    TSharedRef<TArray<FTile>> Tiles;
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
    TArray<FTile> BlockingTiles;
    BlockingTiles.Add({.Id = {.Level = 2, .Column = 0, .Row = 1}});
    BlockingTiles.Add({.Id = {.Level = 2, .Column = 1, .Row = 1}});
    FTerrainCancellationSource BlockingCancellation;
    auto BlockingFuture = Async(EAsyncExecution::Thread,
        [Url = BaseUrl + TEXT("/tiles/{z}/{x}/{y}.png?copy={x}&token=keep"), Tiles = MakeShared<TArray<FTile>>(MoveTemp(BlockingTiles)), Token = BlockingCancellation.GetToken()]() mutable
        {
            // Caller chooses to wait synchronously for this asynchronous block.
            auto Result = FDownloadTiles({.ServiceUrl = Url}).Execute(*Tiles, {Token, {}}).Consume();
            return TPair<EImagePipelineResultStatus, TSharedRef<TArray<FTile>>>{Result.GetStatus(), Tiles};
        });
    if (!TestTrue(TEXT("HTTP pipeline completes without game-thread ticks"),
        BlockingFuture.WaitFor(FTimespan::FromSeconds(10))))
    {
        BlockingCancellation.Cancel();
        return false;
    }
    auto BlockingResult = BlockingFuture.Consume();
    if (TestTrue(TEXT("Blocking worker download succeeds"), BlockingResult.Key == EImagePipelineResultStatus::Success))
    {
        TestEqual(TEXT("Both tiles filled"), BlockingResult.Value->Num(), 2);
        for (const auto& Tile : *BlockingResult.Value)
            TestTrue(TEXT("Downloaded bytes preserved"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
    }

    auto Queue = [this, &BaseUrl](const FString& Path, int32 Count, EImagePipelineResultStatus Expected, int64 Budget, bool bCancel)
    {
        auto Tiles = MakeShared<TArray<FTile>>();
        for (int32 Index = 0; Index < Count; ++Index)
        {
            auto& Tile = Tiles->Emplace_GetRef();
            Tile.Id = {.Level = 2, .Column = Tiles->Num() - 1, .Row = 1};
        }
        FDownloadParams Settings{.ServiceUrl = BaseUrl + Path};
        Settings.MaxConcurrentRequests = 2;
        Settings.MaxRetries = 1;
        Settings.TimeoutSeconds = 5;
        Settings.MaxResidentBytes = Budget;
        FTerrainCancellationSource Cancellation;
        auto Future = FDownloadTiles(Settings).Execute(*Tiles, {Cancellation.GetToken(), {}});
        ADD_LATENT_AUTOMATION_COMMAND(FCheckTileDownload(MoveTemp(Future), this, Tiles, Expected, Count, Cancellation, bCancel));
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
