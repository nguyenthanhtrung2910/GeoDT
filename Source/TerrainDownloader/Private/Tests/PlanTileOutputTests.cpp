#include "Blocks/PlanTiles.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanTileOutputTest, "GeoSim.Terrain.PlanTileOutput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPlanTileOutputTest::RunTest(const FString&)
{
    auto Result = FPlanTiles{FTileParams{
        .ServiceUrl = TEXT("https://example.test/tiles/{z}/{x}/{y}.lerc?copy={x}&token=keep"), .Level = 2,
        .Bounds = {.CoordinateReferenceSystem = TEXT("EPSG:4326"), .MinX = -90, .MinY = -45, .MaxX = 90, .MaxY = 45}}}.Execute({});
    if (!TestTrue(TEXT("Planning succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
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



    }
    FTerrainCancellationSource Cancellation;
    Cancellation.Cancel();
    auto Cancelled = FPlanTiles{FTileParams{
        .ServiceUrl = TEXT("https://example.test/ImageServer/tile/{z}/{y}/{x}"), .Level = 2,
        .Bounds = {.CoordinateReferenceSystem = TEXT("EPSG:4326"), .MinX = -90, .MinY = -45, .MaxX = 90, .MaxY = 45}}}.Execute(
            {.Cancellation = Cancellation.GetToken(), .Progress = {}});
    TestTrue(TEXT("Cancelled result"), Cancelled.GetStatus() == EImagePipelineResultStatus::Cancelled);
    return true;
}
#endif
