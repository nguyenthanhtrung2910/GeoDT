#include "BuildingGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ImagePipelinePreset.h"
#include "LandscapeGenerator.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildingOverpassQueryTest, "GeoSim.Buildings.Overpass.Query",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildingOverpassQueryTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	ABuildingGenerator* Buildings{World->SpawnActor<ABuildingGenerator>()};
	ALandscapeGenerator* Terrain{World->SpawnActor<ALandscapeGenerator>()};
	Buildings->LandscapeGenerator = Terrain;
	Terrain->HeightmapPreset = NewObject<UImagePipelinePreset>();
	auto* Preset = Terrain->HeightmapPreset.Get();
	Preset->Minimum = FVector2D{37.75, 44.71};
	Preset->Maximum = FVector2D{37.78, 44.73};
	Buildings->GenerateOverpassQuery();
	TestTrue(TEXT("Correct south west north east order"),
		Buildings->OverpassQuery.Contains(TEXT("(44.7100000,37.7500000,44.7300000,37.7800000)")));
	TestTrue(TEXT("Includes multipolygon buildings"), Buildings->OverpassQuery.Contains(TEXT("relation[\"type\"=\"multipolygon\"]")));
	TestTrue(TEXT("Includes referenced nodes and way members"), Buildings->OverpassQuery.Contains(TEXT("(._; >;);")));
	TestTrue(TEXT("Standard OSM XML output"), Buildings->OverpassQuery.Contains(TEXT("[out:xml]"))
		&& Buildings->OverpassQuery.Contains(TEXT("out body;")));
	Preset->AreaInput = EImagePipelineAreaInput::Area;
	Preset->Center = FVector2D{37.765, 44.72};
	Preset->HalfExtent = FVector2D{0.015, 0.01};
	Buildings->GenerateOverpassQuery();
	TestFalse(TEXT("Center/extent area produces a query"), Buildings->OverpassQuery.IsEmpty());
	Preset->AreaInput = EImagePipelineAreaInput::Bounds;
	Preset->CoordinateReferenceSystem = TEXT("EPSG:3857");
	Preset->Minimum = FVector2D{0.0, 0.0};
	Preset->Maximum = FVector2D{111319.490793, 111325.142866};
	Buildings->GenerateOverpassQuery();
	TestTrue(TEXT("Projected bounds converted to degrees"), Buildings->OverpassQuery.Contains(TEXT("(0.0000000,0.0000000,1.0000000,1.0000000)")));
	Buildings->LandscapeGenerator = nullptr;
	Buildings->GenerateOverpassQuery();
	TestTrue(TEXT("Invalid selection clears stale query"), Buildings->OverpassQuery.IsEmpty());
	return true;
}
#endif
