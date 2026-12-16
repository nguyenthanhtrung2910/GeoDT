#include "BuildingGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BuildingPipelinePreset.h"
#include "BuildingGenerationPreset.h"
#include "Building.h"
#include "WallComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "LandscapeGenerator.h"
#include "Landscape.h"
#include "Components/SplineComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildingGeneratorTest, "GeoSim.Buildings.Actor.Generate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildingGeneratorTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	ALandscapeGenerator* Terrain{World->SpawnActor<ALandscapeGenerator>()};
	FHeightmapResult Heightmap{
		.Bounds = FGeoBounds{.CoordinateReferenceSystem = TEXT("EPSG:3857"),
			.MinX = 111300.0, .MinY = 111300.0, .MaxX = 111584.0, .MaxY = 111580.0},
		.Resolution = FIntPoint{71, 70}, .MinElevationMeters = 0.0, .MaxElevationMeters = 100.0};
	for (int32 Y = 0; Y < Heightmap.Resolution.Y; ++Y)
		for (int32 X = 0; X < Heightmap.Resolution.X; ++X)
			Heightmap.HeightData.Add(static_cast<uint16>(32768 + X * 50 + Y * 20));
	if (!TestFalse(TEXT("Spawn terrain"), Terrain->SpawnLandscape(Heightmap).IsSet()))
		return false;
	ALandscape* Landscape{Terrain->SpawnedLandscape.Get()};
	ABuildingGenerator* Buildings{World->SpawnActor<ABuildingGenerator>()};
	Buildings->SetActorLocation(FVector{300.0, 400.0, 100.0});
	Buildings->LandscapeGenerator = Terrain;
	Buildings->Preset = NewObject<UBuildingPipelinePreset>();
	const FString Path{FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("BuildingActor"), TEXT(".osm"))};
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
	const FString Fixture{TEXT(
		"<osm version=\"0.6\">"
		"<node id=\"1\" lat=\"1\" lon=\"1\"/>"
		"<node id=\"2\" lat=\"1\" lon=\"1.001\"/>"
		"<node id=\"3\" lat=\"1.001\" lon=\"1.001\"/>"
		"<node id=\"4\" lat=\"1.001\" lon=\"1\"/>"
		"<way id=\"10\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/>"
		"<nd ref=\"4\"/><nd ref=\"1\"/><tag k=\"building\" v=\"yes\"/><tag k=\"height\" v=\"12.5\"/><tag k=\"building:levels\" v=\"4\"/></way></osm>")};
	if (!TestTrue(TEXT("Write fixture"), FFileHelper::SaveStringToFile(Fixture, *Path)))
		return false;
	Buildings->Preset->OSMFile.FilePath = Path;
	Buildings->GenerateBuildingSplines();
	AddInfo(Buildings->Status);
	if (!TestEqual(TEXT("One building generated"), Buildings->GeneratedBuildings.Num(), 1))
		return false;
	ABuilding* Building{Buildings->GeneratedBuildings[0]};
	TestEqual(TEXT("OSM height applied before mesh creation"), Building->BuildingHeightCm, 1250.0);
	USplineComponent* Spline{Building->FootprintSpline};
	TestTrue(TEXT("Building owns its spline"), Spline->GetOwner() == Building);
	TestTrue(TEXT("Generator owns building"), Building->GetOwner() == Buildings);
	TestTrue(TEXT("Building attached to generator"), Building->GetAttachParentActor() == Buildings);
	const FString* BuildingTag{Building->Attributes.Find(TEXT("building"))};
	TestTrue(TEXT("Building retains source attributes"), BuildingTag && *BuildingTag == TEXT("yes"));
	TestTrue(TEXT("Spline is closed"), Spline->IsClosedLoop());
	TestEqual(TEXT("Four corners"), Spline->GetNumberOfSplinePoints(), 4);
	TestEqual(TEXT("Straight walls"), Spline->GetSplinePointType(0), ESplinePointType::Linear);
	TestTrue(TEXT("Footprint is a default subobject"), Spline->HasAnyFlags(RF_DefaultSubObject));
	// Non-flat terrain exposes off-by-one errors in centered raster padding and pixel centers.
	const FVector FirstPoint{Spline->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::World)};
	const double SampleX{(111319.490793 - 111302.0) / 4.0};
	const double SampleY{(111578.0 - 111325.142866) / 4.0};
	const double ExpectedGround{5000.0 + (SampleX * 50.0 + SampleY * 20.0) * 10000.0 / 65534.0};
	TestTrue(TEXT("Projected onto fitted sloping terrain with preview offset"),
		FMath::IsNearlyEqual(FirstPoint.Z, ExpectedGround + 10.0, 0.3));
	Buildings->GenerateBuildingSplines();
	TestEqual(TEXT("Regeneration replaces buildings"), Buildings->GeneratedBuildings.Num(), 1);
	TestTrue(TEXT("Previous building removed"), Building->IsActorBeingDestroyed());
	TArray<USplineComponent*> Components{};
	Buildings->GetComponents(Components);
	TestEqual(TEXT("Generator does not own footprint splines"), Components.Num(), 0);
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo restores previous building"), Buildings->GeneratedBuildings.Num() == 1
		&& IsValid(Buildings->GeneratedBuildings[0]) && Buildings->GeneratedBuildings[0] == Building);
	TestTrue(TEXT("Undo restores spline ownership"), IsValid(Building->FootprintSpline)
		&& Building->FootprintSpline->GetOwner() == Building);
	Buildings->LandscapeGenerator = nullptr;
	Buildings->GenerateBuildingSplines();
	TestTrue(TEXT("Missing generator preserves buildings"), Buildings->GeneratedBuildings.Num() == 1
		&& Buildings->GeneratedBuildings[0] == Building);
	Buildings->LandscapeGenerator = Terrain;
	Terrain->bIsRunning = true;
	Buildings->GenerateBuildingSplines();
	TestTrue(TEXT("Running landscape generator prevents import"), Buildings->Status.StartsWith(TEXT("Wait for landscape")));
	Terrain->bIsRunning = false;
	Buildings->Preset->OSMFile.FilePath = Path + TEXT(".missing");
	Buildings->GenerateBuildingSplines();
	TestTrue(TEXT("Import failure keeps previous building"), Buildings->GeneratedBuildings.Num() == 1
		&& Buildings->GeneratedBuildings[0] == Building);
	Buildings->Preset->OSMFile.FilePath = Path;
	UStaticMesh* Cube{LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))};
	if (!TestNotNull(TEXT("Modular panel mesh"), Cube)) return false;
	UWallGenerationPreset* GroundPreset{NewObject<UWallGenerationPreset>()};
	GroundPreset->Settings.WallMeshes = {Cube};
	GroundPreset->Settings.NumFloors = 4;
	Buildings->GenerationPreset = NewObject<UBuildingGenerationPreset>();
	Buildings->GenerationPreset->WallLayers = {FBuildingWallLayerPreset{.Preset = GroundPreset}};
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("One modular building imported"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	ABuilding* ModularBuilding{Buildings->GeneratedBuildings[0]};
	UWallComponent* Layer{ModularBuilding->WallLayers[0]};
	TestTrue(TEXT("Imported building uses the preset mesh and generates panels"),
		Layer->Preset == GroundPreset && Layer->bGenerationSucceeded && Layer->WallInstances->GetInstanceCount() > 0);
	TestEqual(TEXT("Layer retains its configured floor height"), Layer->ResolveSettings().WallHeightCm, 0.0);
	TestEqual(TEXT("Layer uses mesh height for each floor"), Layer->GetStackHeightCm(), 400.0);
	TestEqual(TEXT("Building height is its layer height"), ModularBuilding->BuildingHeightCm, 400.0);
	TestFalse(TEXT("Solid mesh does not cover modular walls"), ModularBuilding->BuildingMesh->IsVisible());
	UWallGenerationPreset* UpperPreset{NewObject<UWallGenerationPreset>(Buildings->GenerationPreset)};
	UpperPreset->Settings.WallMeshes = {Cube};
	UpperPreset->Settings.WallHeightCm = 200.0;
	Buildings->GenerationPreset->WallLayers.Add(FBuildingWallLayerPreset{.InlinePreset = UpperPreset});
	TestEqual(TEXT("Separate generation settings keep OSM preset unchanged"), Buildings->Preset->WallLayers.Num(), 0);
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("One stacked building imported"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	ABuilding* StackedBuilding{Buildings->GeneratedBuildings[0]};
	TestTrue(TEXT("Generated building retains the generation preset"),
		StackedBuilding->BuildingGenerationPreset == Buildings->GenerationPreset);
	if (!TestEqual(TEXT("Both preset entries generate layers"), StackedBuilding->WallLayers.Num(), 2)) return false;
	const UWallComponent* Ground{StackedBuilding->WallLayers[0]};
	const UWallComponent* Upper{StackedBuilding->WallLayers[1]};
	TestTrue(TEXT("Both preset layers generated"), Ground->bGenerationSucceeded && Upper->bGenerationSucceeded);
	TestTrue(TEXT("Upper layer starts after the configured ground stack"),
		FMath::IsNearlyEqual(Upper->BaseHeightOffsetCm, 400.0));
	TestTrue(TEXT("Building height is the sum of configured stacks"),
		FMath::IsNearlyEqual(StackedBuilding->BuildingHeightCm, 600.0)
		&& FMath::IsNearlyEqual(Upper->BaseHeightOffsetCm + Upper->GetStackHeightCm(), 600.0));
	UpperPreset->Settings.WallMeshes.Reset();
	TestTrue(TEXT("Generated inline preset is an independent copy"), Upper->ResolveSettings().WallMeshes[0] == Cube);
	Buildings->GenerationPreset->WallLayers.SetNum(1);
	GroundPreset->Settings.WallLengthCm = 1000000.0;
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("One fallback building imported"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	TestTrue(TEXT("A layout without fitting panels uses the solid fallback"), Buildings->GeneratedBuildings[0]->BuildingMesh->IsVisible());
	TestTrue(TEXT("Generator reports the solid fallback"), Buildings->Status.Contains(TEXT("Solid fallback: 1")));
	return true;
}

#endif
