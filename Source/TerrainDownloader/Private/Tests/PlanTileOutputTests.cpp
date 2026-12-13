#include "Blocks/PlanTiles.h"
#include "Pipeline/ImagePipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanTileOutputTest, "GeoSim.Terrain.PlanTileOutput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPlanTileOutputTest::RunTest(const FString&)
{
    FImagePipeline Pipeline{};
    FTileParams PipelineTilesSettings = FTileParams{.Level = 2,
        .Bounds = {.CoordinateReferenceSystem = TEXT("EPSG:4326"), .MinX = -90, .MinY = -45, .MaxX = 90, .MaxY = 45}};
    Pipeline.Add(MakeUnique<FPlanTiles>(Pipeline, PipelineTilesSettings));
    auto Result = Pipeline.Run({});
    if (!TestTrue(TEXT("Planning succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
    const auto& Tiles = Pipeline.Tiles;
    if (!TestEqual(TEXT("Four intersecting tiles"), Tiles.Num(), 4)) return false;
    for (int32 Index = 0; Index < Tiles.Num(); ++Index)
    {
        const auto& Tile = Tiles[Index];
        TestEqual(TEXT("Level"), Tile.Id.Level, 2);
        TestEqual(TEXT("Row-major columns"), Tile.Id.Column, 1 + Index % 2);
        TestEqual(TEXT("Row-major rows"), Tile.Id.Row, 1 + Index / 2);
    }
    FTerrainCancellationSource Cancellation;
    Cancellation.Cancel();
    auto Cancelled = Pipeline.Run({.Cancellation = Cancellation.GetToken(), .Progress = {}});
    TestEqual(TEXT("Cancellation preserves existing tiles"), Pipeline.Tiles.Num(), 4);
    TestTrue(TEXT("Cancelled result"), Cancelled.GetStatus() == EImagePipelineResultStatus::Cancelled);
    return true;
}
#endif
