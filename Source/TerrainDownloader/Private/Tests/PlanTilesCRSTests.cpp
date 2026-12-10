#include "Stages/PlanTiles.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanTilesCRSTest, "GeoSim.Terrain.PlanTilesCRS",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlanTilesCRSTest::RunTest(const FString&)
{
    const FGeoBounds Input{TEXT("EPSG:4326"), 1, 2, 3, 4};
    auto Result = FPlanTiles::ConvertBoundsToServiceCRS(Input);
    if (!TestTrue(TEXT("Converts to fixed service CRS"), Result.GetStatus() == ETerrainResultStatus::Success)) return false;
    const auto Converted = Result.TakeOutput();
    TestEqual(TEXT("Always EPSG:3857"), Converted.CoordinateReferenceSystem, FString(TEXT("EPSG:3857")));
    TestTrue(TEXT("Longitude/latitude axis order"), FMath::IsNearlyEqual(Converted.MinX, 111319.490793, 0.001)
        && FMath::IsNearlyEqual(Converted.MinY, 222684.208506, 0.001));
    TestEqual(TEXT("Original bounds unchanged"), Input.MinX, 1.0);
    auto Same = FPlanTiles::ConvertBoundsToServiceCRS(Converted);
    if (TestTrue(TEXT("Matching CRS succeeds"), Same.GetStatus() == ETerrainResultStatus::Success))
        TestEqual(TEXT("Matching CRS preserves coordinates"), Same.TakeOutput().MaxX, Converted.MaxX);
    auto Feet = FPlanTiles::ConvertBoundsToServiceCRS({TEXT("EPSG:2227"), 6300000, 2100000, 6301000, 2101500});
    if (TestTrue(TEXT("Other source units supported"), Feet.GetStatus() == ETerrainResultStatus::Success))
        TestEqual(TEXT("Feet transformed to Slippy CRS"), Feet.TakeOutput().CoordinateReferenceSystem, FString(TEXT("EPSG:3857")));
    TestTrue(TEXT("Missing source CRS rejected"), FPlanTiles::ConvertBoundsToServiceCRS(
        {TEXT(""), 0, 0, 1, 1}).GetStatus() == ETerrainResultStatus::Failure);
    return true;
}
#endif
