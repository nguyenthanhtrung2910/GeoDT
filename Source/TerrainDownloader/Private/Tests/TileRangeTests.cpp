#include "Blocks/PlanTiles.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTileRangeTest, "GeoSim.Terrain.TileRange",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTileRangeTest::RunTest(const FString&)
{
    constexpr double World = 20037508.342789244;
    auto CheckRange = [this](const FGeoBounds& Bounds, int32 Zoom, int32 Min, int32 Max)
    {
        auto Result = FPlanTiles::CalculateTileRange(Bounds, Zoom);
        if (!TestTrue(TEXT("Slippy range succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return;
        const auto Range = Result.TakeOutput();
        TestEqual(TEXT("Min column"), Range.MinColumn, Min);
        TestEqual(TEXT("Max column"), Range.MaxColumn, Max);
        TestEqual(TEXT("Min row"), Range.MinRow, Min);
        TestEqual(TEXT("Max row"), Range.MaxRow, Max);
    };
    CheckRange({TEXT("EPSG:3857"), -World, -World, World, World}, 0, 0, 0);
    CheckRange({TEXT("EPSG:3857"), -World, -World, World, World}, 2, 0, 3);
    CheckRange({TEXT("EPSG:3857"), -World, 0, 0, World}, 1, 0, 0);
    CheckRange({TEXT("EPSG:3857"), 0, -World, World, 0}, 1, 1, 1);
    CheckRange({TEXT("EPSG:3857"), -2*World, -2*World, 2*World, 2*World}, 2, 0, 3);
    auto Known = FPlanTiles::ConvertBoundsTo3857({TEXT("EPSG:4326"), 139.700, 35.659, 139.701, 35.660});
    if (TestTrue(TEXT("Known OSM location converts"), Known.GetStatus() == EImagePipelineResultStatus::Success))
    {
        auto Result = FPlanTiles::CalculateTileRange(Known.TakeOutput(), 18);
        if (TestTrue(TEXT("Known range succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success))
        {
            const auto Range = Result.TakeOutput();
            TestEqual(TEXT("Known Slippy column"), Range.MinColumn, 232798);
            TestEqual(TEXT("Northern edge Slippy row"), Range.MinRow, 103245);
        }
    }
    for (const int32 Zoom : {-1, 31})
        TestTrue(TEXT("Unsupported zoom rejected"), FPlanTiles::CalculateTileRange(
            {TEXT("EPSG:3857"), 0, 0, 1, 1}, Zoom).GetStatus() == EImagePipelineResultStatus::Failure);
    TestTrue(TEXT("Non-Mercator input rejected"), FPlanTiles::CalculateTileRange(
        {TEXT("EPSG:4326"), 0, 0, 1, 1}, 1).GetStatus() == EImagePipelineResultStatus::Failure);
    TestTrue(TEXT("Outside world rejected"), FPlanTiles::CalculateTileRange(
        {TEXT("EPSG:3857"), 2*World, 0, 3*World, 1}, 1).GetStatus() == EImagePipelineResultStatus::Failure);
    return true;
}
#endif
