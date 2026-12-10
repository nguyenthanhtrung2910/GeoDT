#include "Blocks/PlanTiles.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanTilesCRSTest, "GeoSim.Terrain.PlanTilesCRS",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlanTilesCRSTest::RunTest(const FString&)
{
    const FGeoBounds Input{TEXT("EPSG:4326"), 1, 2, 3, 4};
    auto Result = FPlanTiles::ConvertBoundsTo3857(Input);
    if (!TestTrue(TEXT("Converts to fixed service CRS"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
    const auto Converted = Result.TakeOutput();
    TestEqual(TEXT("Always EPSG:3857"), Converted.CoordinateReferenceSystem, FString(TEXT("EPSG:3857")));
    TestTrue(TEXT("Longitude/latitude axis order"), FMath::IsNearlyEqual(Converted.MinX, 111319.490793, 0.001)
        && FMath::IsNearlyEqual(Converted.MinY, 222684.208506, 0.001));
    TestEqual(TEXT("Original bounds unchanged"), Input.MinX, 1.0);
    auto Same = FPlanTiles::ConvertBoundsTo3857(Converted);
    if (TestTrue(TEXT("Matching CRS succeeds"), Same.GetStatus() == EImagePipelineResultStatus::Success))
        TestEqual(TEXT("Matching CRS preserves coordinates"), Same.TakeOutput().MaxX, Converted.MaxX);
    auto Feet = FPlanTiles::ConvertBoundsTo3857({TEXT("EPSG:2227"), 6300000, 2100000, 6301000, 2101500});
    if (TestTrue(TEXT("Other source units supported"), Feet.GetStatus() == EImagePipelineResultStatus::Success))
        TestEqual(TEXT("Feet transformed to Slippy CRS"), Feet.TakeOutput().CoordinateReferenceSystem, FString(TEXT("EPSG:3857")));
    TestTrue(TEXT("Missing source CRS rejected"), FPlanTiles::ConvertBoundsTo3857(
        {TEXT(""), 0, 0, 1, 1}).GetStatus() == EImagePipelineResultStatus::Failure);
    return true;
}
#endif
