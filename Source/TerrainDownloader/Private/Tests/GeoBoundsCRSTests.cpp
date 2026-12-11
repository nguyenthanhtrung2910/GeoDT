#include "Pipeline/BlockIOs.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeoBoundsCRSTest, "GeoSim.Terrain.GeoBoundsCRS",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeoBoundsCRSTest::RunTest(const FString&)
{
    const FGeoBounds Original{TEXT("EPSG:4326"), 1, 2, 3, 4};
    FGeoBounds Bounds = Original;
    if (!TestFalse(TEXT("Geographic to projected succeeds"), Bounds.ConvertToCRS(TEXT("EPSG:3857")).IsSet())) return false;
    TestEqual(TEXT("CRS updated in place"), Bounds.CoordinateReferenceSystem, FString(TEXT("EPSG:3857")));
    TestTrue(TEXT("Longitude/latitude use X/Y order"), FMath::IsNearlyEqual(Bounds.MinX, 111319.490793, 0.001)
        && FMath::IsNearlyEqual(Bounds.MinY, 222684.208506, 0.001));
    if (TestFalse(TEXT("Projected to geographic succeeds"), Bounds.ConvertToCRS(TEXT("EPSG:4326")).IsSet()))
        TestTrue(TEXT("Round trip restores coordinates in degrees"), FMath::IsNearlyEqual(Bounds.MinX, Original.MinX, 1.e-8)
            && FMath::IsNearlyEqual(Bounds.MaxY, Original.MaxY, 1.e-8));
    Bounds = Original;
    TestFalse(TEXT("Matching CRS succeeds"), Bounds.ConvertToCRS(TEXT("EPSG:4326")).IsSet());
    TestEqual(TEXT("Matching CRS preserves exact coordinates"), Bounds.MaxY, Original.MaxY);
    const FGeoBounds Feet{TEXT("EPSG:2227"), 6300000, 2100000, 6301000, 2101500};
    Bounds = Feet;
    if (TestFalse(TEXT("Native feet can convert to native meters"), Bounds.ConvertToCRS(TEXT("EPSG:26943")).IsSet()))
    {
        TestTrue(TEXT("CRS unit conversion is respected"), FMath::IsNearlyEqual(Bounds.MinX, Feet.MinX * 1200.0 / 3937.0, 0.001));
        if (TestFalse(TEXT("Target feet supported"), Bounds.ConvertToCRS(TEXT("EPSG:2227")).IsSet()))
            TestTrue(TEXT("Coordinates are returned in feet"), FMath::IsNearlyEqual(Bounds.MaxY, Feet.MaxY, 0.001));
    }
    auto CheckUnchanged = [this](const FGeoBounds& Before, const FString& Target)
    {
        FGeoBounds Actual = Before;
        TestTrue(TEXT("Conversion failure reported"), Actual.ConvertToCRS(Target).IsSet());
        TestEqual(TEXT("Failed conversion preserves CRS"), Actual.CoordinateReferenceSystem, Before.CoordinateReferenceSystem);
        TestEqual(TEXT("Failed conversion preserves MinX"), Actual.MinX, Before.MinX);
        TestEqual(TEXT("Failed conversion preserves MinY"), Actual.MinY, Before.MinY);
        TestEqual(TEXT("Failed conversion preserves MaxX"), Actual.MaxX, Before.MaxX);
        TestEqual(TEXT("Failed conversion preserves MaxY"), Actual.MaxY, Before.MaxY);
    };
    CheckUnchanged(Original, TEXT(""));
    CheckUnchanged(Original, TEXT("EPSG:4978"));
    CheckUnchanged({}, TEXT("EPSG:3857"));
    // Parsing succeeds, but these latitudes cannot be projected into Web Mercator.
    CheckUnchanged({TEXT("EPSG:4326"), 1, 95, 2, 96}, TEXT("EPSG:3857"));
    return true;
}
#endif
