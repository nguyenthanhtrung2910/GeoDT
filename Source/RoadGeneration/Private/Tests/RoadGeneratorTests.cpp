#include "RoadGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "RoadPipelinePreset.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "LandscapeGenerator.h"
#include "Landscape.h"
#include "Components/SplineComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationEditorCommon.h"
#include "ScopedTransaction.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadMeshUndoTest, "GeoSim.Roads.Actor.MeshUndo",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadMeshUndoTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    AActor* Road{World->SpawnActor<AActor>()};
    URoadMeshComponent* Component{NewObject<URoadMeshComponent>(Road, NAME_None, RF_Transactional)};
    Road->SetRootComponent(Component);
    Road->AddInstanceComponent(Component);
    Component->RegisterComponent();
    UStaticMesh* Mesh{LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))};
    if (!TestNotNull(TEXT("Road mesh component"), Component) || !TestNotNull(TEXT("Fixture mesh"), Mesh)) return false;
    Component->SetStaticMesh(Mesh);
    Road->SetFlags(RF_Transactional);
    Component->SetFlags(RF_Transactional);
    {
        const FScopedTransaction Transaction{NSLOCTEXT("RoadGenerationTests", "MeshUndo", "Delete road mesh fixture")};
        Road->Modify();
        Component->Modify();
        World->EditorDestroyActor(Road, true);
    }
    TestTrue(TEXT("Road deletion took effect"), Road->IsActorBeingDestroyed());
    for (int32 Cycle = 0; Cycle < 2; ++Cycle)
    {
        GEditor->UndoTransaction();
        TestFalse(TEXT("Undo restores road actor"), Road->IsActorBeingDestroyed());
        TestTrue(TEXT("Undo retains the exact mesh and drawable geometry"), Component->GetStaticMesh() == Mesh
            && Component->GetStaticMesh()->GetNumVertices(0) > 0);
        TestTrue(TEXT("Undo restores registered mesh component"), Component->IsRegistered());
        GEditor->RedoTransaction();
        TestTrue(TEXT("Redo deletes road again"), Road->IsActorBeingDestroyed());
    }
    return true;
}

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadDirectGenerationTest, "GeoSim.Roads.Actor.DirectPipeline",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadDirectGenerationTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    ALandscapeGenerator* Terrain{World->SpawnActor<ALandscapeGenerator>()};
    FHeightmapResult Heightmap{
        .Bounds = FGeoBounds{.CoordinateReferenceSystem = TEXT("EPSG:3857"),
            .MinX = 111300.0, .MinY = 111300.0, .MaxX = 111584.0, .MaxY = 111580.0},
        .Resolution = FIntPoint{71, 70}, .MinElevationMeters = 0.0, .MaxElevationMeters = 100.0};
    Heightmap.HeightData.Init(32768, 71 * 70);
    if (!TestFalse(TEXT("Spawn terrain"), Terrain->SpawnLandscape(Heightmap).IsSet())) return false;
    ARoadGenerator* Roads{World->SpawnActor<ARoadGenerator>()};
    Roads->LandscapeGenerator = Terrain;
    Roads->Preset = NewObject<URoadPipelinePreset>();
    Roads->Preset->RoadStyle = LoadObject<URoadStyle>(nullptr,
        TEXT("/RoadBuilder/RoadStyles/Street-Main-4-Lanes.Street-Main-4-Lanes"));
    const FString Path{FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("DirectRoads"), TEXT(".osm"))};
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
    const FString XML{TEXT(
        "<osm version=\"0.6\"><node id=\"1\" lat=\"1.0005\" lon=\"1\"/>"
        "<node id=\"2\" lat=\"1.0005\" lon=\"1.001\"/>"
        "<node id=\"3\" lat=\"1.0005\" lon=\"1.002\"/>"
        "<node id=\"4\" lat=\"1.0015\" lon=\"1.001\"/>"
        "<way id=\"10\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/>"
        "<tag k=\"highway\" v=\"residential\"/></way>"
        "<way id=\"11\"><nd ref=\"2\"/><nd ref=\"4\"/><tag k=\"highway\" v=\"service\"/></way></osm>")};
    if (!FFileHelper::SaveStringToFile(XML, *Path)) return false;
    Roads->Preset->OSMFile.FilePath = Path;
    Roads->GenerateRoads();
    AddInfo(Roads->Status);
    ARoadScene* First{Roads->GeneratedRoadScene};
    if (!TestNotNull(TEXT("Direct pipeline creates a road network"), First)) return false;
    TestEqual(TEXT("Direct pipeline splits main road at shared node"), First->Roads.Num(), 3);
    TestEqual(TEXT("Direct pipeline creates shared-node junction"), First->Junctions.Num(), 1);
    TestTrue(TEXT("No preview results created"), Roads->GeneratedSplines.IsEmpty());
    TArray<USplineComponent*> Components{};
    Roads->GetComponents(Components);
    TestEqual(TEXT("No spline components created"), Components.Num(), 0);
    TestTrue(TEXT("Direct road follows terrain and placement offset"),
        FMath::IsNearlyEqual(First->Roads[0]->GetHeight(0.0), 5010.0, 0.1));
    bool bSawNewNetworkActor = false;
    TArray<AActor*> PreviousActors{};
    First->GetAttachedActors(PreviousActors, true, true);
    TMap<UStaticMeshComponent*, UStaticMesh*> OriginalMeshes{};
    TMap<UInstancedStaticMeshComponent*, int32> OriginalInstances{};
    for (AActor* Actor : PreviousActors)
    {
        TArray<UStaticMeshComponent*> Meshes{};
        Actor->GetComponents(Meshes);
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            if (!Mesh->GetStaticMesh()) continue;
            OriginalMeshes.Add(Mesh, Mesh->GetStaticMesh());
            if (UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Mesh))
                OriginalInstances.Add(Instances, Instances->GetInstanceCount());
        }
    }
    TestTrue(TEXT("Captured rendered network geometry before regeneration"), !OriginalMeshes.IsEmpty());
    const auto CheckRestoredGeometry = [this, &OriginalMeshes, &OriginalInstances]()
    {
        for (const auto& Entry : OriginalMeshes)
        {
            UStaticMeshComponent* Mesh{Entry.Key};
            TestTrue(TEXT("Undo restores mesh component registration"), IsValid(Mesh) && Mesh->IsRegistered());
            TestTrue(TEXT("Undo restores exact mesh asset"), IsValid(Mesh) && Mesh->GetStaticMesh() == Entry.Value);
            TestTrue(TEXT("Undo restores nonempty render geometry"), IsValid(Mesh) && Mesh->GetStaticMesh()
                && Mesh->GetStaticMesh()->GetNumVertices(0) > 0);
        }
        for (const auto& Entry : OriginalInstances)
            TestTrue(TEXT("Undo restores prop instances"), IsValid(Entry.Key) && Entry.Key->GetInstanceCount() == Entry.Value);
    };
    const FDelegateHandle SpawnCheck{World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda(
        [this, First, &PreviousActors, &bSawNewNetworkActor](AActor* Actor)
        {
            if (!Actor->IsA<ARoadScene>() && !Actor->IsA<ARoadActor>()) return;
            bSawNewNetworkActor = true;
            TestTrue(TEXT("Previous scene deleted before any new road/network actor spawns"), First->IsActorBeingDestroyed());
            for (AActor* Previous : PreviousActors)
                TestTrue(TEXT("Previous network children deleted before generation"), !IsValid(Previous) || Previous->IsActorBeingDestroyed());
        }))};
    Roads->GenerateRoads();
    World->RemoveOnActorSpawnedHandler(SpawnCheck);
    TestTrue(TEXT("Spawn order was checked during regeneration"), bSawNewNetworkActor);
    TestTrue(TEXT("Direct regeneration replaces network"), Roads->GeneratedRoadScene != First && First->IsActorBeingDestroyed());
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo restores direct network"), Roads->GeneratedRoadScene == First && !First->IsActorBeingDestroyed());
    CheckRestoredGeometry();
    Roads->Preset->OSMFile.FilePath = Path + TEXT(".missing");
    Roads->GenerateRoads();
    TestTrue(TEXT("Import failure preserves network"), Roads->GeneratedRoadScene == First);
    Roads->GetComponents(Components);
    TestEqual(TEXT("Failure creates no spline components"), Components.Num(), 0);
    Roads->Preset->OSMFile.FilePath = Path;
    Roads->GenerateRoadSplines();
    if (!TestEqual(TEXT("Preview splines available before removal"), Roads->GeneratedSplines.Num(), 2)) return false;
    const TArray<TObjectPtr<USplineComponent>> Previews{Roads->GeneratedSplines};
    TArray<AActor*> NetworkActors{};
    First->GetAttachedActors(NetworkActors, true, true);
    ARoadScene* UnrelatedScene{World->SpawnActor<ARoadScene>()};
    USplineComponent* ManualSpline{NewObject<USplineComponent>(Roads, NAME_None, RF_Transactional)};
    ManualSpline->SetupAttachment(Roads->GetRootComponent());
    Roads->AddInstanceComponent(ManualSpline);
    ManualSpline->RegisterComponent();
    Roads->Preset = nullptr; // Cleanup does not require the import preset or landscape generator.
    Roads->LandscapeGenerator = nullptr;
    Roads->RemoveGeneratedRoadsAndSplines();
    TestTrue(TEXT("Generated references cleared"), !Roads->GeneratedRoadScene && Roads->GeneratedSplines.IsEmpty());
    TestTrue(TEXT("Generated scene removed"), First->IsActorBeingDestroyed());
    for (AActor* Actor : NetworkActors)
        TestTrue(TEXT("Network children removed"), !IsValid(Actor) || Actor->IsActorBeingDestroyed());
    Roads->GetComponents(Components);
    TestTrue(TEXT("Only generated splines removed"), Components.Num() == 1 && Components[0] == ManualSpline);
    TestTrue(TEXT("Unrelated scene kept"), IsValid(UnrelatedScene) && !UnrelatedScene->IsActorBeingDestroyed());
    Roads->RemoveGeneratedRoadsAndSplines(); // Empty cleanup should not add an undo transaction.
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo restores network reference"), Roads->GeneratedRoadScene == First && !First->IsActorBeingDestroyed());
    CheckRestoredGeometry();
    TestTrue(TEXT("Undo restores preview references"), Roads->GeneratedSplines == Previews);
    for (USplineComponent* Spline : Previews)
        TestTrue(TEXT("Undo restores preview components"), IsValid(Spline) && Spline->IsRegistered());
    for (ARoadActor* Road : First->Roads)
        TestTrue(TEXT("Undo restores network roads"), IsValid(Road) && !Road->IsActorBeingDestroyed());
    GEditor->RedoTransaction();
    TestTrue(TEXT("Redo removes network geometry again"), !Roads->GeneratedRoadScene && First->IsActorBeingDestroyed());
    GEditor->UndoTransaction();
    TestTrue(TEXT("Repeated undo restores network"), Roads->GeneratedRoadScene == First && !First->IsActorBeingDestroyed());
    CheckRestoredGeometry();


    return true;
}
#endif
