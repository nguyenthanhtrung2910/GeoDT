#include "Stages/DownloadTiles.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
class FCheckTileDownload : public IAutomationLatentCommand
{
public:
    FCheckTileDownload(TFuture<TTerrainResult<TArray<FTile>>> InFuture, FAutomationTestBase* InTest,
        ETerrainResultStatus InExpected, int32 InCount, FTerrainCancellationSource InCancellation, bool InCancel)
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
        if (Expected == ETerrainResultStatus::Success)
        {
            auto Tiles = Result.TakeOutput();
            Test->TestEqual(TEXT("All tiles returned"), Tiles.Num(), Count);
            for (const auto& Tile : Tiles)
            {
                Test->TestTrue(TEXT("Exact binary bytes retained"), Tile.DownloadedBytes == TArray<uint8>({0, 1, 2, 255}));
                Test->TestNull(TEXT("No dataset created"), Tile.Dataset);
                Test->TestEqual(TEXT("Bounds preserved"), Tile.Bounds.MinX, 123.0);
            }
        }
        return true;
    }
private:
    TFuture<TTerrainResult<TArray<FTile>>> Future;
    FAutomationTestBase* Test;
    ETerrainResultStatus Expected;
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
    auto Queue = [this, &BaseUrl](TArray<FString> Paths, ETerrainResultStatus Expected, int64 Budget, bool bCancel)
    {
        TArray<FTile> Tiles;
        for (const auto& Path : Paths)
        {
            auto& Tile = Tiles.Emplace_GetRef();
            Tile.Url = BaseUrl + Path;
            Tile.Bounds = {TEXT("EPSG:3857"), 123, 0, 124, 1};
        }
        FDownloadSettings Settings;
        Settings.MaxConcurrentRequests = 2;
        Settings.MaxRetries = 1;
        Settings.TimeoutSeconds = 5;
        Settings.MaxResidentBytes = Budget;
        FTerrainCancellationSource Cancellation;
        auto Future = FDownloadTiles(Settings).Execute(MoveTemp(Tiles), {Cancellation.GetToken(), {}});
        ADD_LATENT_AUTOMATION_COMMAND(FCheckTileDownload(MoveTemp(Future), this, Expected, Paths.Num(), Cancellation, bCancel));
    };
    Queue({TEXT("/one"), TEXT("/two"), TEXT("/retry")}, ETerrainResultStatus::Success, 1024, false);
    Queue({TEXT("/missing")}, ETerrainResultStatus::Failure, 1024, false);
    Queue({TEXT("/large")}, ETerrainResultStatus::Failure, 1, false);
    Queue({TEXT("/slow")}, ETerrainResultStatus::Cancelled, 1024, true);
    Queue({}, ETerrainResultStatus::Success, 1024, false);
    return true;
}
#endif
