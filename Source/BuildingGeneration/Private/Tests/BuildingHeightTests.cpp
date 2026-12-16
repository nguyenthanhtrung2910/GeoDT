#include "BuildingPipelinePreset.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildingHeightTest, "GeoSim.Buildings.Height.Fallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildingHeightTest::RunTest(const FString& Parameters)
{
	UBuildingPipelinePreset* Preset{NewObject<UBuildingPipelinePreset>()};
	Preset->DefaultBuildingHeightCm = 800.0;
	Preset->FloorHeightCm = 320.0;
	TMap<FString, FString> Tags{};
	TestEqual(TEXT("Missing OSM tags use the supplied default floor count"), Preset->ResolveNumFloors(Tags, 300.0, 3), 3);
	TestEqual(TEXT("Missing tags use default"), Preset->ResolveBuildingHeightCm(Tags), 800.0);
	Tags.Add(TEXT("building:levels"), TEXT("4"));
	TestEqual(TEXT("OSM levels are used directly"), Preset->ResolveNumFloors(Tags, 500.0, 3), 4);
	TestEqual(TEXT("Levels estimate"), Preset->ResolveBuildingHeightCm(Tags), 1280.0);
	Tags.Add(TEXT("height"), TEXT("12.5"));
	TestEqual(TEXT("OSM height takes priority and rounds to nearest floor"), Preset->ResolveNumFloors(Tags, 250.0, 3), 5);
	TestEqual(TEXT("Short buildings still receive one floor"), Preset->ResolveNumFloors(Tags, 4000.0, 3), 1);
	TestEqual(TEXT("Meters take priority over levels"), Preset->ResolveBuildingHeightCm(Tags), 1250.0);
	Tags[TEXT("height")] = TEXT(" 12.5 m ");
	TestEqual(TEXT("Explicit meters"), Preset->ResolveBuildingHeightCm(Tags), 1250.0);
	Tags[TEXT("height")] = TEXT("10 ft");
	TestTrue(TEXT("Feet"), FMath::IsNearlyEqual(Preset->ResolveBuildingHeightCm(Tags), 304.8));
	Tags[TEXT("height")] = TEXT("10'6\"");
	TestTrue(TEXT("Feet and inches"), FMath::IsNearlyEqual(Preset->ResolveBuildingHeightCm(Tags), 320.04));
	for (const FString Value : {TEXT("unknown"), TEXT("-5"), TEXT("0"), TEXT("nan"), TEXT("12;15")})
	{
		Tags[TEXT("height")] = Value;
		TestEqual(TEXT("Invalid height falls back to levels"), Preset->ResolveBuildingHeightCm(Tags), 1280.0);
		TestEqual(TEXT("Invalid height uses the OSM floor count"), Preset->ResolveNumFloors(Tags, 500.0, 3), 4);
	}
	for (const FString Value : {TEXT("0"), TEXT("-1"), TEXT("2.5"), TEXT("unknown")})
	{
		Tags[TEXT("building:levels")] = Value;
		TestEqual(TEXT("Invalid levels use default"), Preset->ResolveBuildingHeightCm(Tags), 800.0);
		TestEqual(TEXT("Invalid tags use the supplied default floor count"), Preset->ResolveNumFloors(Tags, 500.0, 3), 3);
	}
	return true;
}
#endif
