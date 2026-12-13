#include "Blocks/PlanTiles.h"
#include "Pipeline/ImagePipeline.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanTilesCRSTest, "GeoSim.Terrain.PlanTilesCRS",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPlanTilesCRSTest::RunTest(const FString&)
{
    for (const FGeoBounds& Input : TArray<FGeoBounds>{
        {TEXT("EPSG:4326"), 1, 2, 1.01, 2.01},
        {TEXT("EPSG:2227"), 6300000, 2100000, 6301000, 2101500}})
    {
        FGeoBounds Converted = Input;
        if (!TestFalse(TEXT("Reference conversion succeeds"), Converted.ConvertToCRS(TEXT("EPSG:3857")).IsSet())) return false;
        FImagePipeline Original{}, Reference{};
        FTileParams OriginalTilesSettings = FTileParams{.Level = 8, .Bounds = Input};
        FTileParams ReferenceTilesSettings = FTileParams{.Level = 8, .Bounds = Converted};
        Original.Add(MakeUnique<FPlanTiles>(Original, OriginalTilesSettings));
        Reference.Add(MakeUnique<FPlanTiles>(Reference, ReferenceTilesSettings));
        auto OriginalResult = Original.Run({});
        auto ConvertedResult = Reference.Run({});
        if (!TestTrue(TEXT("Planner converts the input CRS"), OriginalResult.GetStatus() == EImagePipelineResultStatus::Success)) return false;
        if (!TestTrue(TEXT("Already converted input succeeds"), ConvertedResult.GetStatus() == EImagePipelineResultStatus::Success)) return false;
        const auto& Tiles = Original.Tiles;
        const auto& Expected = Reference.Tiles;
        if (TestEqual(TEXT("Same tile count for both CRSs"), Tiles.Num(), Expected.Num()))
            for (int32 Index = 0; Index < Tiles.Num(); ++Index)
            {
                TestEqual(TEXT("Same column"), Tiles[Index].Id.Column, Expected[Index].Id.Column);
                TestEqual(TEXT("Same row"), Tiles[Index].Id.Row, Expected[Index].Id.Row);
            }
        TestTrue(TEXT("Caller bounds stay in their original units"), Input.MinX == (Input.CoordinateReferenceSystem == TEXT("EPSG:4326") ? 1.0 : 6300000.0));
    }
    FImagePipeline InvalidPipeline{};
    FTileParams InvalidPipelineTilesSettings = FTileParams{.Level = 8,
        .Bounds = {.CoordinateReferenceSystem = TEXT(""), .MinX = 0, .MinY = 0, .MaxX = 1, .MaxY = 1}};
    InvalidPipeline.Add(MakeUnique<FPlanTiles>(InvalidPipeline, InvalidPipelineTilesSettings));
    auto Invalid = InvalidPipeline.Run({});
    if (TestTrue(TEXT("Missing source CRS rejected"), Invalid.GetStatus() == EImagePipelineResultStatus::Failure))
        TestEqual(TEXT("Conversion error propagated"), Invalid.GetError().Code, FName(TEXT("InvalidBounds")));
    return true;
}
#endif
