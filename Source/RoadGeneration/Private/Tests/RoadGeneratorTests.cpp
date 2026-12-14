#include "RoadGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "RoadPipelinePreset.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadGeneratorTest, "GeoSim.Roads.Actor.Generate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadGeneratorTest::RunTest(const FString& Parameters)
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
	ARoadGenerator* Roads{World->SpawnActor<ARoadGenerator>()};
	Roads->SetActorLocation(FVector{300.0, 400.0, 100.0});
	Roads->LandscapeGenerator = Terrain;
	Roads->Preset = NewObject<URoadPipelinePreset>();
	const FString Path{FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("RoadActor"), TEXT(".osm"))};
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
	const FString Fixture{TEXT(
		"<osm version=\"0.6\">"
		"<node id=\"1\" lat=\"1\" lon=\"1\"/>"
		"<node id=\"2\" lat=\"1\" lon=\"1.001\"/>"
		"<node id=\"3\" lat=\"1.001\" lon=\"1.001\"/>"
		"<node id=\"4\" lat=\"1.001\" lon=\"1\"/>"
		"<way id=\"10\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/>"
		"<nd ref=\"4\"/><tag k=\"highway\" v=\"residential\"/></way></osm>")};
	if (!TestTrue(TEXT("Write fixture"), FFileHelper::SaveStringToFile(Fixture, *Path)))
		return false;
	Roads->Preset->OSMFile.FilePath = Path;
	Roads->GenerateRoadSplines();
	AddInfo(Roads->Status);
    if (!TestEqual(TEXT("One road generated"), Roads->GeneratedSplines.Num(), 1)) return false;
    USplineComponent* Spline{Roads->GeneratedSplines[0]};
    TestTrue(TEXT("Generator owns spline"), Spline->GetOwner() == Roads);
    TestFalse(TEXT("Open way stays open"), Spline->IsClosedLoop());
    TestEqual(TEXT("Four points"), Spline->GetNumberOfSplinePoints(), 4);
    TestEqual(TEXT("Linear centerline"), Spline->GetSplinePointType(0), ESplinePointType::Linear);
	// Non-flat terrain exposes off-by-one errors in centered raster padding and pixel centers.
	const FVector FirstPoint{Spline->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::World)};
	const double SampleX{(111319.490793 - 111302.0) / 4.0};
	const double SampleY{(111578.0 - 111325.142866) / 4.0};
	const double ExpectedGround{5000.0 + (SampleX * 50.0 + SampleY * 20.0) * 10000.0 / 65534.0};
	TestTrue(TEXT("Projected onto fitted sloping terrain with preview offset"),
		FMath::IsNearlyEqual(FirstPoint.Z, ExpectedGround + 10.0, 0.3));
    Roads->GenerateRoadSplines();
    TestEqual(TEXT("Regeneration replaces splines"), Roads->GeneratedSplines.Num(), 1);
    TArray<USplineComponent*> Components{};
    Roads->GetComponents(Components);
    TestEqual(TEXT("No component accumulation"), Components.Num(), 1);
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo restores previous spline"), Roads->GeneratedSplines.Num() == 1
        && Roads->GeneratedSplines[0] == Spline && IsValid(Spline));
    Roads->LandscapeGenerator = nullptr;
    Roads->GenerateRoadSplines();
    TestTrue(TEXT("Missing terrain preserves results"), Roads->GeneratedSplines.Num() == 1
        && Roads->GeneratedSplines[0] == Spline);
    Roads->LandscapeGenerator = Terrain;
    // Landscape orientation must not depend on a standalone pipeline option in the preset.
    Roads->Preset->bInvertY = false;
    const FString CrossingFixture{TEXT(
        "<osm version=\"0.6\"><node id=\"1\" lat=\"1.0005\" lon=\"0.99\"/>"
        "<node id=\"2\" lat=\"1.0005\" lon=\"1.01\"/>"
        "<way id=\"20\"><nd ref=\"1\"/><nd ref=\"2\"/>"
        "<tag k=\"highway\" v=\"tertiary\"/></way></osm>")};
    if (!FFileHelper::SaveStringToFile(CrossingFixture, *Path)) return false;
    Roads->GenerateRoadSplines();
    AddInfo(Roads->Status);
    if (!TestEqual(TEXT("Road with both endpoints outside is retained"), Roads->GeneratedSplines.Num(), 1)) return false;
    USplineComponent* Crossing{Roads->GeneratedSplines[0]};
    TestTrue(TEXT("Clipped road preserves OSM ID"), Crossing->ComponentTags.Contains(FName{TEXT("OSM:20")}));
    const FVector Start{Crossing->GetLocationAtSplinePoint(0, ESplineCoordinateSpace::World)};
    const FVector End{Crossing->GetLocationAtSplinePoint(Crossing->GetNumberOfSplinePoints() - 1, ESplineCoordinateSpace::World)};
    TestTrue(TEXT("Clipping keeps eastbound order"), Start.X < End.X);
    TestTrue(TEXT("Clipping preserves horizontal centerline"), FMath::IsNearlyEqual(Start.Y, End.Y, 0.001));
    TestTrue(TEXT("Boundary endpoints sit on opposite landscape edges"), Start.X < -20000.0 && End.X > 20000.0);
    return true;
}
#endif
