#include "RoadGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ImagePipelinePreset.h"
#include "LandscapeGenerator.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadOverpassQueryTest, "GeoSim.Roads.Overpass.Query",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadOverpassQueryTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	ARoadGenerator* Roads{World->SpawnActor<ARoadGenerator>()};
	ALandscapeGenerator* Terrain{World->SpawnActor<ALandscapeGenerator>()};
	Roads->LandscapeGenerator = Terrain;
	Terrain->HeightmapPreset = NewObject<UImagePipelinePreset>();
	auto* Preset = Terrain->HeightmapPreset.Get();
	Preset->Minimum = FVector2D{37.75, 44.71};
	Preset->Maximum = FVector2D{37.78, 44.73};
	Roads->GenerateOverpassQuery();
	TestTrue(TEXT("Correct south west north east order"),
		Roads->OverpassQuery.Contains(TEXT("(44.7100000,37.7500000,44.7300000,37.7800000)")));
	TestTrue(TEXT("Includes highway ways"), Roads->OverpassQuery.Contains(TEXT("way[\"highway\"~")));
	TestTrue(TEXT("Includes referenced nodes and way members"), Roads->OverpassQuery.Contains(TEXT("(._; >;);")));
	TestTrue(TEXT("Standard OSM XML output"), Roads->OverpassQuery.Contains(TEXT("[out:xml]"))
		&& Roads->OverpassQuery.Contains(TEXT("out body;")));
	Preset->AreaInput = EImagePipelineAreaInput::Area;
	Preset->Center = FVector2D{37.765, 44.72};
	Preset->HalfExtent = FVector2D{0.015, 0.01};
	Roads->GenerateOverpassQuery();
	TestFalse(TEXT("Center/extent area produces a query"), Roads->OverpassQuery.IsEmpty());
	Preset->AreaInput = EImagePipelineAreaInput::Bounds;
	Preset->CoordinateReferenceSystem = TEXT("EPSG:3857");
	Preset->Minimum = FVector2D{0.0, 0.0};
	Preset->Maximum = FVector2D{111319.490793, 111325.142866};
	Roads->GenerateOverpassQuery();
	TestTrue(TEXT("Projected bounds converted to degrees"), Roads->OverpassQuery.Contains(TEXT("(0.0000000,0.0000000,1.0000000,1.0000000)")));
    TestTrue(TEXT("Query subtracts bridges"), Roads->OverpassQuery.Contains(TEXT("way[\"bridge\"]")));
    TestTrue(TEXT("Query subtracts tunnels"), Roads->OverpassQuery.Contains(TEXT("way[\"tunnel\"]")));
    TestFalse(TEXT("Footways omitted from highway classes"), Roads->OverpassQuery.Contains(TEXT("footway")));
	Roads->LandscapeGenerator = nullptr;
	Roads->GenerateOverpassQuery();
	TestTrue(TEXT("Invalid selection clears stale query"), Roads->OverpassQuery.IsEmpty());
	return true;
}
#endif
