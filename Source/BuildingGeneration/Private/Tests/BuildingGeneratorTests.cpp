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
	const double MeanSampleX{((111319.490793 + 111430.810284) * 0.5 - 111302.0) / 4.0};
	const double MeanSampleY{(111578.0 - (111325.142866 + 111436.479332) * 0.5) / 4.0};
	const double ExpectedMeanGround{5000.0 + (MeanSampleX * 50.0 + MeanSampleY * 20.0) * 10000.0 / 65534.0};
	TestTrue(TEXT("Footprint is leveled to mean projected terrain height with preview offset"),
		FMath::IsNearlyEqual(FirstPoint.Z, ExpectedMeanGround + 10.0, 0.3));
	double SignedDoubleArea{};
	for (int32 Index = 0; Index < Spline->GetNumberOfSplinePoints(); ++Index)
	{
		const FVector A{Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World) - FirstPoint};
		const FVector B{Spline->GetLocationAtSplinePoint((Index + 1) % Spline->GetNumberOfSplinePoints(), ESplineCoordinateSpace::World) - FirstPoint};
		TestTrue(TEXT("All spline points share the mean height"), FMath::IsNearlyZero(A.Z));
		SignedDoubleArea += A.X * B.Y - A.Y * B.X;
	}
	TestTrue(TEXT("Imported spline is clockwise in XY"), SignedDoubleArea < 0.0);
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("Regeneration replaces buildings"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	ABuilding* Replacement{Buildings->GeneratedBuildings[0]};
	TestTrue(TEXT("Previous building removed"), Building->IsActorBeingDestroyed());
	TArray<USplineComponent*> Components{};
	Buildings->GetComponents(Components);
	TestEqual(TEXT("Generator does not own footprint splines"), Components.Num(), 0);
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo restores previous building"), Buildings->GeneratedBuildings.Num() == 1
		&& IsValid(Buildings->GeneratedBuildings[0]) && Buildings->GeneratedBuildings[0] == Building);
	TestTrue(TEXT("Undo restores spline ownership"), IsValid(Building->FootprintSpline)
		&& Building->FootprintSpline->GetOwner() == Building);
	GEditor->RedoTransaction();
	TestTrue(TEXT("Redo restores the replacement building"), Buildings->GeneratedBuildings.Num() == 1
		&& IsValid(Replacement) && Buildings->GeneratedBuildings[0] == Replacement && Building->IsActorBeingDestroyed());
	GEditor->UndoTransaction();
	ABuilding* ManualBuilding{World->SpawnActor<ABuilding>()};
	Buildings->DeleteGeneratedBuildings();
	TestTrue(TEXT("Delete clears only generated buildings"), Buildings->GeneratedBuildings.IsEmpty()
		&& Building->IsActorBeingDestroyed() && IsValid(ManualBuilding));
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo delete restores the generated building"), Buildings->GeneratedBuildings.Num() == 1
		&& IsValid(Building) && Buildings->GeneratedBuildings[0] == Building);
	GEditor->RedoTransaction();
	TestTrue(TEXT("Redo delete removes the generated building again"), Buildings->GeneratedBuildings.IsEmpty()
		&& Building->IsActorBeingDestroyed() && IsValid(ManualBuilding));
	GEditor->UndoTransaction();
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
	TestEqual(TEXT("Layer uses mesh height for each floor"), Layer->GetStackHeightCm(), 1300.0);
	TestEqual(TEXT("Building height is its layer height"), ModularBuilding->BuildingHeightCm, 1300.0);
	TestFalse(TEXT("Solid mesh does not cover modular walls"), ModularBuilding->BuildingMesh->IsVisible());
	UWallGenerationPreset* UpperPreset{NewObject<UWallGenerationPreset>(Buildings->GenerationPreset)};
	UpperPreset->Settings.WallMeshes = {Cube};
	UpperPreset->Settings.WallHeightCm = 200.0;
	Buildings->GenerationPreset->WallLayers.Add(FBuildingWallLayerPreset{.InlinePreset = UpperPreset});
	TestEqual(TEXT("Separate generation settings keep OSM preset unchanged"), Buildings->Preset->WallLayers.Num(), 0);
	Buildings->WallPresetIndex = 1;
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("One building imported with the selected wall preset"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	ABuilding* SelectedBuilding{Buildings->GeneratedBuildings[0]};
	if (!TestEqual(TEXT("OSM generation retains both preset layers"), SelectedBuilding->WallLayers.Num(), 2)) return false;
	const UWallComponent* GroundLayer{SelectedBuilding->WallLayers[0]};
	const UWallComponent* SelectedLayer{SelectedBuilding->WallLayers[1]};
	TestEqual(TEXT("The unselected layer retains its preset floor count"), GroundLayer->ResolveSettings().NumFloors, 4);
	TestEqual(TEXT("The selected layer stacks above the unselected layer"), SelectedLayer->BaseHeightOffsetCm, 400.0);
	TestTrue(TEXT("Inline preset at index one generated"), SelectedLayer->bGenerationSucceeded);
	TestEqual(TEXT("Selected floor height is preserved"), SelectedLayer->ResolveSettings().WallHeightCm, 200.0);
	TestEqual(TEXT("1250 cm rounds to six 200 cm floors"), SelectedLayer->ResolveSettings().NumFloors, 6);
	TestEqual(TEXT("Generation leaves the source preset floor count intact"), UpperPreset->Settings.NumFloors, 1);
	TestEqual(TEXT("The building uses the full realized stack height"), SelectedBuilding->BuildingHeightCm, 1600.0);
	Buildings->WallPresetIndex = 2;
	Buildings->GenerateBuildingSplines();
	TestTrue(TEXT("Invalid preset index preserves the previous building"),
		Buildings->GeneratedBuildings.Num() == 1 && Buildings->GeneratedBuildings[0] == SelectedBuilding);
	Buildings->WallPresetIndex = 1;
	Buildings->DefaultNumFloors = 3;
	const FString UntaggedFixture{Fixture.Replace(TEXT("<tag k=\"height\" v=\"12.5\"/><tag k=\"building:levels\" v=\"4\"/>"), TEXT(""))};
	if (!TestTrue(TEXT("Write fixture without height or floor tags"), FFileHelper::SaveStringToFile(UntaggedFixture, *Path))) return false;
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("One untagged building imported"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	TestEqual(TEXT("Generator default adds three 200 cm floors above the 400 cm ground layer"), Buildings->GeneratedBuildings[0]->BuildingHeightCm, 1000.0);
	Buildings->WallPresetIndex = 0;
	Buildings->GenerationPreset->WallLayers.SetNum(1);
	GroundPreset->Settings.WallLengthCm = 1000000.0;
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("One fallback building imported"), Buildings->GeneratedBuildings.Num(), 1)) return false;
	TestTrue(TEXT("A layout without fitting panels uses the solid fallback"), Buildings->GeneratedBuildings[0]->BuildingMesh->IsVisible());
	TestTrue(TEXT("Generator reports the solid fallback"), Buildings->Status.Contains(TEXT("Solid fallback: 1")));
	return true;
}

#endif
