#include "Stages/PlanTiles.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanTileOutputTest, "GeoSim.Terrain.PlanTileOutput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPlanTileOutputTest::RunTest(const FString&)
{
    auto Result = FPlanTiles({TEXT("https://example.test/tiles/{z}/{x}/{y}.lerc?copy={x}&token=keep"), 2}).Execute(
        {TEXT("EPSG:4326"), -90, -45, 90, 45}, {});
    if (!TestTrue(TEXT("Planning succeeds"), Result.GetStatus() == ETerrainResultStatus::Success)) return false;
    auto Tiles = Result.TakeOutput();
    if (!TestEqual(TEXT("Four intersecting tiles"), Tiles.Num(), 4)) return false;
    for (int32 Index = 0; Index < Tiles.Num(); ++Index)
    {
        const auto& Tile = Tiles[Index];
        TestEqual(TEXT("Level"), Tile.Id.Level, 2);
        TestEqual(TEXT("Row-major columns"), Tile.Id.Column, 1 + Index % 2);
        TestEqual(TEXT("Row-major rows"), Tile.Id.Row, 1 + Index / 2);
        TestEqual(TEXT("URL placeholders replaced; suffix and query preserved"), Tile.Url, FString::Printf(
            TEXT("https://example.test/tiles/2/%d/%d.lerc?copy=%d&token=keep"),
            Tile.Id.Column, Tile.Id.Row, Tile.Id.Column));
        TestTrue(TEXT("Bytes unset"), Tile.DownloadedBytes.IsEmpty());
        TestNull(TEXT("Dataset unset"), Tile.Dataset);
        TestFalse(TEXT("Bounds unset"), Tile.Bounds.IsValid());
    }
    FTerrainCancellationSource Cancellation;
    Cancellation.Cancel();
    auto Cancelled = FPlanTiles({TEXT("https://example.test/ImageServer/tile/{z}/{y}/{x}"), 2}).Execute(
        {TEXT("EPSG:4326"), -90, -45, 90, 45}, {Cancellation.GetToken(), {}});
    TestTrue(TEXT("Cancelled result"), Cancelled.GetStatus() == ETerrainResultStatus::Cancelled);
    return true;
}
#endif
