#include "Pipeline/BlockIOs.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConvertAreaToBoundsTest, "GeoSim.Terrain.AreaToBounds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FConvertAreaToBoundsTest::RunTest(const FString&)
{
    // Degrees, projected meters, and US survey feet remain unchanged.
    // Longitude values beyond 180 are retained: this function does not wrap coordinates.
    for (const FGeoArea& Area : TArray<FGeoArea>{
        {TEXT("EPSG:4326"), 179, 20, 2, 1},
        {TEXT("EPSG:3857"), 1000000, 2000000, 500, 750},
        {TEXT("EPSG:2227"), 6300000, 2100000, 1000, 1500}})
    {
        const FGeoBounds Bounds = Area.ToBounds();
        TestEqual(TEXT("CRS preserved"), Bounds.CoordinateReferenceSystem, Area.CoordinateReferenceSystem);
        TestEqual(TEXT("MinX in original units"), Bounds.MinX, Area.CenterX - Area.HalfExtentX);
        TestEqual(TEXT("MaxX in original units"), Bounds.MaxX, Area.CenterX + Area.HalfExtentX);
        TestEqual(TEXT("MinY in original units"), Bounds.MinY, Area.CenterY - Area.HalfExtentY);
        TestEqual(TEXT("MaxY in original units"), Bounds.MaxY, Area.CenterY + Area.HalfExtentY);
        TestTrue(TEXT("Bounds accept native coordinates"), Bounds.IsValid());
    }

    for (const FGeoArea& Invalid : TArray<FGeoArea>{
        {TEXT("EPSG:4326"), 0, 0, 0, 1},
        {TEXT("EPSG:4326"), std::numeric_limits<double>::quiet_NaN(), 0, 1, 1},
        {TEXT("EPSG:3857"), 0, 0, -1, 1},
        {TEXT(""), 0, 0, 1, 1}})
    {
        TestFalse(TEXT("Caller can validate invalid area"), Invalid.IsValid());
    }
    TestFalse(TEXT("Bounds require CRS"), (FGeoBounds{TEXT(""), 0, 0, 1, 1}).IsValid());
    TestFalse(TEXT("Bounds require ordered limits"), (FGeoBounds{TEXT("EPSG:3857"), 1, 0, 0, 1}).IsValid());
    return true;
}
#endif
