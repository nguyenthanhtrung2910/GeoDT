#include "BuildingGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BuildingPipelinePreset.h"
#include "Building.h"
#include "LandscapeGenerator.h"
#include "Landscape.h"
#include "Components/SplineComponent.h"
#include "SplineArchitectBuilding.h"
#include "SplineArchitectBuildingFootprintComponent.h"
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
	double ExpectedMeanZ = 0.0;
	TArray<FVector> TerrainCorners{};
	for (int32 Index = 0; Index < Building->FootprintSpline->GetNumberOfSplinePoints(); ++Index)
	{
		const FVector Point{Building->FootprintSpline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World)};
		ExpectedMeanZ += Point.Z;
		TerrainCorners.Add(Point);
	}
	ExpectedMeanZ /= TerrainCorners.Num();
	Buildings->Preset->bUseSplineArchitect = true;
	Buildings->GenerateBuildingSplines();
	TestTrue(TEXT("Missing architect preset preserves old buildings"), Buildings->GeneratedBuildings.Num() == 1);
	UDataTable* Styles{NewObject<UDataTable>()};
	Styles->RowStruct = FBuildingPreset::StaticStruct();
	// An empty style tests the adapter without depending on external mesh assets.
	const FBuildingPreset Style{};
	Styles->AddRow(TEXT("Test"), Style);
	Buildings->Preset->SplineArchitectBuildingPreset.DataTable = Styles;
	Buildings->Preset->SplineArchitectBuildingPreset.RowName = TEXT("Test");
	Buildings->GenerateBuildingSplines();
	if (!TestEqual(TEXT("Architect building spawned"), Buildings->GeneratedArchitectBuildings.Num(), 1)) return false;
	ASplineArchitectBuilding* Architect{Buildings->GeneratedArchitectBuildings[0]};
	TestEqual(TEXT("Simple building replaced"), Buildings->GeneratedBuildings.Num(), 0);
	TArray<USplineArchitectBuildingFootprintComponent*> Outlines{};
	Architect->GetComponents(Outlines);
	if (!TestEqual(TEXT("Architect owns imported outline"), Outlines.Num(), 1)) return false;
	TestTrue(TEXT("Architect height from OSM"), FMath::IsNearlyEqual(Outlines[0]->HeightMetres, 12.5f));
	TestTrue(TEXT("Architect outline closed"), Outlines[0]->IsClosedLoop());
	auto CheckClockwise = [this](const USplineComponent& Outline)
	{
		const FVector Origin{Outline.GetLocationAtSplinePoint(0, ESplineCoordinateSpace::World)};
		double TwiceArea = 0.0;
		for (int32 Index = 0; Index < Outline.GetNumberOfSplinePoints(); ++Index)
		{
			const FVector A{Outline.GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World) - Origin};
			const FVector B{Outline.GetLocationAtSplinePoint((Index + 1) % Outline.GetNumberOfSplinePoints(), ESplineCoordinateSpace::World) - Origin};
			TwiceArea += A.X * B.Y - A.Y * B.X;
		}
		TestTrue(TEXT("Architect footprint is clockwise"), TwiceArea < 0.0);
	};
	CheckClockwise(*Outlines[0]);
	TestTrue(TEXT("Architect pivot uses mean terrain height"), FMath::IsNearlyEqual(Architect->GetActorLocation().Z, ExpectedMeanZ, 0.01));
	for (int32 Index = 0; Index < Outlines[0]->GetNumberOfSplinePoints(); ++Index)
	{
		const FVector Point{Outlines[0]->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World)};
		TestTrue(TEXT("Architect corners share mean terrain height"), FMath::IsNearlyEqual(Point.Z, ExpectedMeanZ, 0.01));
		TestTrue(TEXT("Architect preserves corner XY"), TerrainCorners.ContainsByPredicate([&](const FVector& Original)
			{ return FMath::IsNearlyEqual(Point.X, Original.X, 0.01) && FMath::IsNearlyEqual(Point.Y, Original.Y, 0.01); }));
	}
	TestTrue(TEXT("Architect owned by generator"), Architect->GetOwner() == Buildings);
	Buildings->GenerateBuildingSplines();
	TestEqual(TEXT("Architect regeneration replaces actors"), Buildings->GeneratedArchitectBuildings.Num(), 1);
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo restores architect actor"), Buildings->GeneratedArchitectBuildings.Num() == 1
		&& Buildings->GeneratedArchitectBuildings[0] == Architect && IsValid(Architect));
	Buildings->Preset->bUseSplineArchitect = false;
	Buildings->GenerateBuildingSplines();
	TestEqual(TEXT("Switching back removes architect output"), Buildings->GeneratedArchitectBuildings.Num(), 0);
	TestEqual(TEXT("Switching back restores simple generation"), Buildings->GeneratedBuildings.Num(), 1);
	return true;
}

#endif
