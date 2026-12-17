#include "RoadGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RoadBuilderGeneration.h"
#include "Algo/Reverse.h"
#include "RoadPipelinePreset.h"
#include "RoadSplineComponent.h"
#include "Pipeline/RoadPipeline.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadBuilderNetworkTest, "GeoSim.Roads.RoadBuilder.Network",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadBuilderNetworkTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    ARoadGenerator* Generator{World->SpawnActor<ARoadGenerator>()};
    Generator->Preset = NewObject<URoadPipelinePreset>();
    URoadStyle* Style{LoadObject<URoadStyle>(nullptr, TEXT("/RoadBuilder/RoadStyles/Street-Main-4-Lanes.Street-Main-4-Lanes"))};
    if (!TestNotNull(TEXT("Load RoadBuilder style"), Style)) return false;
    Generator->Preset->RoadStyle = Style;
    const auto AddSpline = [Generator](const FRoadSplinePath& Path)
    {
        URoadSplineComponent* Spline{NewObject<URoadSplineComponent>(Generator, NAME_None, RF_Transactional)};
        Spline->SetupAttachment(Generator->GetRootComponent());
        Generator->AddInstanceComponent(Spline);
        Spline->RegisterComponent();
        Spline->ClearSplinePoints(false);
        Spline->OSMWayId = Path.FeatureId;
        Spline->OSMNodeIds = Path.NodeIds;
        for (const FVector& Point : Path.Points) Spline->AddSplinePoint(Point, ESplineCoordinateSpace::World, false);
        Spline->SetClosedLoop(Path.bClosedLoop, true);
        Generator->GeneratedSplines.Add(Spline);
    };
    AddSpline(FRoadSplinePath{.FeatureId = 100,
        .Points = {FVector{-20000, 0, 100}, FVector{0, 0, 100}, FVector{20000, 0, 100}}, .NodeIds = {1, 10, 2}});
    AddSpline(FRoadSplinePath{.FeatureId = 101,
        .Points = {FVector{0, 0, 100}, FVector{0, 20000, 100}}, .NodeIds = {10, 3}});
    // These cross geometrically, without sharing an OSM node.
    AddSpline(FRoadSplinePath{.FeatureId = 102,
        .Points = {FVector{-15000, -15000, 100}, FVector{15000, -15000, 100}}, .NodeIds = {20, 21}});
    AddSpline(FRoadSplinePath{.FeatureId = 103,
        .Points = {FVector{0, -25000, 100}, FVector{0, -5000, 100}}, .NodeIds = {30, 31}});
    AddSpline(FRoadSplinePath{.FeatureId = 104,
        .Points = {FVector{30000, 0, 100}, FVector{20000, 0, 100}}, .NodeIds = {4, 2}});
    Generator->GenerateRoadsFromSplines();
    AddInfo(Generator->Status);
    ARoadScene* Scene{Generator->GeneratedRoadScene};
    if (!TestNotNull(TEXT("RoadBuilder scene generated"), Scene)) return false;
    TestEqual(TEXT("Main road split at shared node"), Scene->Roads.Num(), 5);
    bool bMergedContinuation = false;
    for (ARoadActor* Road : Scene->Roads)
        bMergedContinuation |= Road->Tags.Contains(FName{TEXT("OSM:100")}) && Road->Tags.Contains(FName{TEXT("OSM:104")})
            && Road->RoadPoints.Num() == 3;
    TestTrue(TEXT("Two-arm continuation becomes one road with both source IDs"), bMergedContinuation);
    TestEqual(TEXT("Only shared-node intersection becomes junction"), Scene->Junctions.Num(), 1);
    TestTrue(TEXT("Scene belongs to generator"), Scene->GetOwner() == Generator);
    if (!Scene->Junctions.IsEmpty())
    {
        TestTrue(TEXT("Junction records shared OSM node"), Scene->Junctions[0]->Tags.Contains(FName{TEXT("OSMNode:10")}));
        UStaticMeshComponent* JunctionMesh{Cast<UStaticMeshComponent>(Scene->Junctions[0]->GetRootComponent())};
        TestTrue(TEXT("Junction surface mesh built"), JunctionMesh && JunctionMesh->GetStaticMesh()
            && JunctionMesh->GetStaticMesh()->GetNumVertices(0) > 0);
    }
    for (ARoadActor* Road : Scene->Roads)
    {
        TestEqual(TEXT("Style lane count applied"), Road->Lanes.Num(), Style->LeftLanes.Num() + Style->RightLanes.Num());
        UStaticMeshComponent* Mesh{Cast<UStaticMeshComponent>(Road->GetRootComponent())};
        TestTrue(TEXT("Road mesh built"), Mesh && Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetNumVertices(0) > 0);
        TestTrue(TEXT("World-space spline heights retained"), FMath::IsNearlyEqual(Road->GetHeight(0.0), 100.0));
    }
    Generator->Preset->JunctionRadiusCm = 1500.0;
    Generator->Preset->RoadWidthScale = 1.25;
    Generator->GenerateRoadsFromSplines();
    ARoadScene* AdjustedScene{Generator->GeneratedRoadScene};
    if (!TestNotNull(TEXT("Adjusted network generated"), AdjustedScene)) return false;
    double ExpectedRightWidth = 0.0;
    for (const FRoadLaneStyle& Lane : Style->RightLanes) ExpectedRightWidth += Lane.Width * 1.25;
    TestTrue(TEXT("Width scale changes generated road geometry"), FMath::IsNearlyEqual(
        AdjustedScene->Roads[0]->GetRoadBorder(0)->GetOffset(0.0), ExpectedRightWidth, 0.01));
    bool bRequestedRadiusUsed = false;
    for (AJunctionActor* Junction : AdjustedScene->Junctions)
    {
        TestEqual(TEXT("Junction receives requested radius"), Junction->LinkRadius, 1500.0);
        for (const FJunctionGate& Gate : Junction->Gates)
            for (int32 Index = 0; Index < Gate.Links.Num(); ++Index)
                if (Index != AJunctionActor::CornerIndex && Gate.Links[Index].Road)
                    bRequestedRadiusUsed |= FMath::IsNearlyEqual(Gate.Links[Index].Radius, 1500.0);
    }
    TestTrue(TEXT("Requested radius used by built junction links"), bRequestedRadiusUsed);
    TestTrue(TEXT("Regeneration replaces scene"), IsValid(Generator->GeneratedRoadScene)
        && Generator->GeneratedRoadScene != Scene && Scene->IsActorBeingDestroyed());
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo restores previous network"), Generator->GeneratedRoadScene == Scene && IsValid(Scene)
        && !Scene->IsActorBeingDestroyed());
    for (ARoadActor* Road : Scene->Roads)
        TestTrue(TEXT("Undo restores original roads"), IsValid(Road) && !Road->IsActorBeingDestroyed());
    for (AJunctionActor* Junction : Scene->Junctions)
    {
        TestTrue(TEXT("Undo restores original junction"), IsValid(Junction) && !Junction->IsActorBeingDestroyed());
        for (const FJunctionGate& Gate : Junction->Gates)
            for (const FJunctionLink& Link : Gate.Links)
                if (Link.Road) TestTrue(TEXT("Undo restores junction link roads"), IsValid(Link.Road) && !Link.Road->IsActorBeingDestroyed());
    }
    const FRoadSplinePath Loop{.Points = {FVector{0, 0, 0}, FVector{1000, 0, 0}, FVector{1000, 1000, 0}, FVector{0, 1000, 0}},
        .bClosedLoop = true, .NodeIds = {40, 41, 42, 43}};
    const TArray<FRoadSplinePath> LoopSections{SplitRoadBuilderPaths({Loop})};
    TestTrue(TEXT("Closed spline becomes two open sections"), LoopSections.Num() == 2
        && !LoopSections[0].bClosedLoop && !LoopSections[1].bClosedLoop
        && LoopSections[0].NodeIds.Last() == LoopSections[1].NodeIds[0]
        && LoopSections[1].NodeIds.Last() == LoopSections[0].NodeIds[0]);
    Generator->Preset->JunctionRadiusCm = 0.0;
    Generator->GenerateRoadsFromSplines();
    TestTrue(TEXT("Invalid settings preserve network"), Generator->GeneratedRoadScene == Scene);
    Generator->Preset->JunctionRadiusCm = 1500.0;
    Generator->Preset->bGenerateJunctions = false;
    Generator->GenerateRoadsFromSplines();
    ARoadScene* NoJunctions{Generator->GeneratedRoadScene};
    TestTrue(TEXT("Junction generation can be disabled"), IsValid(NoJunctions) && NoJunctions->Junctions.IsEmpty());
    Generator->Preset->RoadStyle.Reset();
    Generator->GenerateRoadsFromSplines();
    TestTrue(TEXT("Missing style preserves existing scene"), Generator->GeneratedRoadScene == NoJunctions);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadBuilderCurvatureTest, "GeoSim.Roads.RoadBuilder.Curvature",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadBuilderCurvatureTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    ARoadScene* Scene{World->SpawnActor<ARoadScene>()};
    ARoadActor* Road{Scene->AddRoad()};
    Road->Init(0.0);
    URoadPipelinePreset* Preset{NewObject<URoadPipelinePreset>()};
    const FRoadSplinePath Path{.Points = {FVector{0, 0, 0}, FVector{10000, 0, 50}, FVector{10000, 10000, 100}},
        .NodeIds = {1, 2, 3}};
    InitializeRoadBuilderGeometry(*Road, Path, *Preset);
    TestEqual(TEXT("Default preserves original polyline length"), Road->Length(), 20000.0);
    Preset->bSmoothRoadCurves = true;
    Preset->RoadBendRadiusCm = 2000.0;
    Preset->HeightSmoothingRangeCm = 1000.0;
    InitializeRoadBuilderGeometry(*Road, Path, *Preset);
    const double SmallRadiusLength{Road->Length()};
    bool bArc = false;
    for (const FRoadSegment& Segment : Road->RoadSegments) bArc |= !FMath::IsNearlyZero(Segment.StartCurv);
    TestTrue(TEXT("Smoothing produces curved road segments"), bArc && SmallRadiusLength < 20000.0);
    Preset->RoadBendRadiusCm = 4000.0;
    InitializeRoadBuilderGeometry(*Road, Path, *Preset);
    TestTrue(TEXT("Larger bend radius rounds the corner more widely"), Road->Length() < SmallRadiusLength);
    Preset->RoadCurvatureBlend = 0.5;
    InitializeRoadBuilderGeometry(*Road, Path, *Preset);
    bool bSpiral = false;
    for (const FRoadSegment& Segment : Road->RoadSegments)
    {
        bSpiral |= !FMath::IsNearlyEqual(Segment.StartCurv, Segment.EndCurv);
        TestTrue(TEXT("Curved segments remain finite with positive length"), FMath::IsFinite(Segment.Length) && Segment.Length > 0.0
            && FMath::IsFinite(Segment.StartCurv) && FMath::IsFinite(Segment.EndCurv));
    }
    TestTrue(TEXT("Curvature blend introduces spiral transitions"), bSpiral);
    TestTrue(TEXT("Smoothing retains start"), Road->GetPos(0.0).Equals(FVector2D{0.0, 0.0}, 0.01));
    TestTrue(TEXT("Smoothing retains end"), Road->GetPos(Road->Length()).Equals(FVector2D{10000.0, 10000.0}, 0.01));
    TestTrue(TEXT("Smoothing retains end elevation"), FMath::IsNearlyEqual(Road->GetHeight(Road->Length()), 100.0, 0.01));
    TestEqual(TEXT("Height smoothing parameter applied"), Road->HeightPoints[1].Range, 1000.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadBuilderMergeTest, "GeoSim.Roads.RoadBuilder.MergeContinuations",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadBuilderMergeTest::RunTest(const FString& Parameters)
{
    const FRoadSplinePath A{.FeatureId = 100, .Points = {FVector{0, 0, 0}, FVector{1000, 0, 0}}, .NodeIds = {1, 2}};
    const FRoadSplinePath B{.FeatureId = 101, .Points = {FVector{1000, 0, 0}, FVector{2000, 0, 0}}, .NodeIds = {2, 3}};
    for (int32 Orientation = 0; Orientation < 4; ++Orientation)
    {
        FRoadSplinePath First{A}, Second{B};
        if (Orientation & 1)
        {
            Algo::Reverse(First.Points);
            Algo::Reverse(First.NodeIds);
        }
        if (Orientation & 2)
        {
            Algo::Reverse(Second.Points);
            Algo::Reverse(Second.NodeIds);
        }
        const TArray<FRoadSplinePath> Merged{MergeRoadBuilderPaths({First, Second})};
        if (!TestEqual(TEXT("All endpoint orientations merge"), Merged.Num(), 1)) return false;
        TestTrue(TEXT("Joint appears once and order is continuous"), Merged[0].NodeIds == TArray<int64>{1, 2, 3});
        TestTrue(TEXT("Both OSM way IDs retained"), Merged[0].SourceWayIds == TArray<int64>{100, 101});
        TestEqual(TEXT("No redundant road section"), SplitRoadBuilderPaths(Merged).Num(), 1);
    }
    const FRoadSplinePath C{.FeatureId = 102, .Points = {FVector{3000, 0, 0}, FVector{2000, 0, 0}}, .NodeIds = {4, 3}};
    const auto Chain{MergeRoadBuilderPaths({A, B, C})};
    TestTrue(TEXT("Entire chain merges"), Chain.Num() == 1 && Chain[0].NodeIds == TArray<int64>{1, 2, 3, 4});
    const FRoadSplinePath Branch{.FeatureId = 103, .Points = {FVector{1000, 0, 0}, FVector{1000, 1000, 0}}, .NodeIds = {2, 5}};
    TestEqual(TEXT("Three-arm junction not merged"), MergeRoadBuilderPaths({A, B, Branch}).Num(), 3);
    const FRoadSplinePath Through{.FeatureId = 104, .Points = {FVector{0, 0, 0}, FVector{1000, 0, 0}, FVector{2000, 0, 0}},
        .NodeIds = {1, 2, 3}};
    TestEqual(TEXT("Two ways meeting at a T still form three arms"), MergeRoadBuilderPaths({Through, Branch}).Num(), 2);
    FRoadSplinePath Unconnected{B};
    Unconnected.NodeIds[0] = 50;
    TestEqual(TEXT("Coincident geometry with different node IDs stays separate"), MergeRoadBuilderPaths({A, Unconnected}).Num(), 2);
    FRoadSplinePath ClippedA{A}, ClippedB{B};
    ClippedA.NodeIds.Last() = 0;
    ClippedB.NodeIds[0] = 0;
    TestEqual(TEXT("Artificial boundary endpoints stay separate"), MergeRoadBuilderPaths({ClippedA, ClippedB}).Num(), 2);
    const FRoadSplinePath Return{.FeatureId = 105, .Points = {FVector{2000, 0, 0}, FVector{1000, 1000, 0}, FVector{0, 0, 0}},
        .NodeIds = {3, 6, 1}};
    const auto Ring{MergeRoadBuilderPaths({A, B, Return})};
    TestTrue(TEXT("Cycle becomes a closed path without duplicate closing node"), Ring.Num() == 1
        && Ring[0].bClosedLoop && Ring[0].NodeIds.Num() == 4 && Ring[0].NodeIds[0] != Ring[0].NodeIds.Last());
    TestTrue(TEXT("Source paths unchanged"), A.NodeIds == TArray<int64>{1, 2} && B.NodeIds == TArray<int64>{2, 3});
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadBuilderNearbyNodesTest, "GeoSim.Roads.RoadBuilder.MergeNearbySharedNodes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadBuilderNearbyNodesTest::RunTest(const FString& Parameters)
{
    const TArray<FRoadSplinePath> Paths{
        {.FeatureId = 100, .Points = {FVector{-20000, 0, 100}, FVector{0, 0, 100}, FVector{100, 0, 100}, FVector{200, 0, 100}, FVector{20000, 0, 100}}, .NodeIds = {1, 10, 11, 20, 2}},
        {.FeatureId = 101, .Points = {FVector{0, 0, 100}, FVector{0, 20000, 100}}, .NodeIds = {10, 3}},
        {.FeatureId = 102, .Points = {FVector{200, 0, 100}, FVector{200, -20000, 100}}, .NodeIds = {20, 4}}
    };
    TestEqual(TEXT("Zero disables merging"), MergeNearbyRoadBuilderNodes(Paths, 0)[0].Points.Num(), 5);
    TestEqual(TEXT("Outside threshold unchanged"), MergeNearbyRoadBuilderNodes(Paths, 199)[0].Points.Num(), 5);
    const auto Merged{MergeNearbyRoadBuilderNodes(Paths, 201)};
    TestTrue(TEXT("Internal connector contracted"), Merged[0].NodeIds == TArray<int64>{1, 10, 2});
    TestTrue(TEXT("Both branches use canonical node"), Merged[1].NodeIds[0] == 10 && Merged[2].NodeIds[0] == 10);
    TestTrue(TEXT("Junction is average position"), Merged[0].Points[1].Equals(FVector{100, 0, 100}));
    TestTrue(TEXT("Source geometry is untouched"), Paths[0].NodeIds == TArray<int64>{1, 10, 11, 20, 2});
    TestEqual(TEXT("Four surviving junction arms"), SplitRoadBuilderPaths(MergeRoadBuilderPaths(Merged)).Num(), 4);
    TArray<FRoadSplinePath> WithConnector{Paths};
    WithConnector[0].Points = {FVector{-20000, 0, 100}, FVector{0, 0, 100}};
    WithConnector[0].NodeIds = {1, 10};
    WithConnector.Add(FRoadSplinePath{.FeatureId = 103, .Points = {FVector{0, 0, 100}, FVector{200, 0, 100}}, .NodeIds = {10, 20}});
    WithConnector.Add(FRoadSplinePath{.FeatureId = 104, .Points = {FVector{200, 0, 100}, FVector{20000, 0, 100}}, .NodeIds = {20, 2}});
    TestEqual(TEXT("Collapsed standalone connector removed"), MergeNearbyRoadBuilderNodes(WithConnector, 201).Num(), 4);
    const FRoadSplinePath Unshared{.Points = {FVector{20, 0, 100}, FVector{50, 0, 100}}, .NodeIds = {50, 0}};
    WithConnector.Add(Unshared);
    const auto Protected{MergeNearbyRoadBuilderNodes(WithConnector, 201)};
    TestTrue(TEXT("Unshared and artificial nodes protected"), Protected.Last().NodeIds == Unshared.NodeIds
        && Protected.Last().Points == Unshared.Points);

    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    ARoadGenerator* Generator{World->SpawnActor<ARoadGenerator>()};
    Generator->Preset = NewObject<URoadPipelinePreset>();
    Generator->Preset->SharedNodeMergeDistanceCm = 201;
    Generator->Preset->RoadStyle = LoadObject<URoadStyle>(nullptr, TEXT("/RoadBuilder/RoadStyles/Street-Main-4-Lanes.Street-Main-4-Lanes"));
    for (const FRoadSplinePath& Path : Paths)
    {
        URoadSplineComponent* Spline{NewObject<URoadSplineComponent>(Generator)};
        Spline->SetupAttachment(Generator->GetRootComponent());
        Generator->AddInstanceComponent(Spline);
        Spline->RegisterComponent();
        Spline->ClearSplinePoints(false);
        Spline->OSMWayId = Path.FeatureId;
        Spline->OSMNodeIds = Path.NodeIds;
        for (const FVector& Point : Path.Points) Spline->AddSplinePoint(Point, ESplineCoordinateSpace::World, false);
        Spline->UpdateSpline();
        Generator->GeneratedSplines.Add(Spline);
    }
    Generator->GenerateRoadsFromSplines();
    if (!TestNotNull(TEXT("Merged network generated"), Generator->GeneratedRoadScene.Get())) return false;
    TestEqual(TEXT("Single merged junction generated"), Generator->GeneratedRoadScene->Junctions.Num(), 1);
    TestEqual(TEXT("Four roads generated"), Generator->GeneratedRoadScene->Roads.Num(), 4);
    for (AJunctionActor* Junction : Generator->GeneratedRoadScene->Junctions)
    {
        TestEqual(TEXT("Four junction gates"), Junction->Gates.Num(), 4);
        const auto* Mesh{Cast<UStaticMeshComponent>(Junction->GetRootComponent())};
        TestTrue(TEXT("Merged junction mesh generated"), Mesh && Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetNumVertices(0) > 0);
    }
    return true;
}
#endif

#include "RoadMesh.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "StaticMeshCompiler.h"
#include "PackageTools.h"
#include "UObject/SavePackage.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadMeshPersistenceTest, "GeoSim.Roads.Mesh.SaveReload",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadMeshPersistenceTest::RunTest(const FString& Parameters)
{
    const FString PackageName{TEXT("/Game/Tests/RoadMesh_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)};
    const FString Filename{FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension())};
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Filename); };
    UPackage* Package{CreatePackage(*PackageName)};
    FStaticRoadMesh Builder{};
    Builder.AddTriangles(nullptr, {FIndex3i{0, 1, 2}, FIndex3i{0, 2, 3}},
        TArray<FVector>{FVector{100, 200, 300}, FVector{2100, 200, 300}, FVector{2100, 900, 320}, FVector{100, 900, 320}}, FVector::UpVector);
    UStaticMesh* Mesh{Builder.CreateMesh(Package, TEXT("Road"), RF_Public | RF_Standalone)};
    if (!TestNotNull(TEXT("Road mesh built"), Mesh)) return false;
    const FBoxSphereBounds Before{Mesh->GetRenderData()->Bounds};
    TestTrue(TEXT("Original render bounds finite"), !Before.Origin.ContainsNaN() && !Before.BoxExtent.ContainsNaN()
        && FMath::IsFinite(Before.SphereRadius));
    FSavePackageArgs Save{};
    Save.TopLevelFlags = RF_Public | RF_Standalone;
    Save.SaveFlags = SAVE_NoError;
    if (!TestTrue(TEXT("Save road mesh"), UPackage::SavePackage(Package, Mesh, *Filename, Save))) return false;
    FText Error{};
    if (!TestTrue(TEXT("Reload road mesh package"), UPackageTools::ReloadPackages({Package}, Error,
        EReloadPackagesInteractionMode::AssumePositive)))
    {
        AddError(Error.ToString());
        return false;
    }
    UStaticMesh* Reloaded{LoadObject<UStaticMesh>(nullptr, *(PackageName + TEXT(".Road")))};
    if (!TestNotNull(TEXT("Reloaded road mesh"), Reloaded)) return false;
    FStaticMeshCompilingManager::Get().FinishCompilation({Reloaded});
    const FStaticMeshRenderData* Data{Reloaded->GetRenderData()};
    if (!TestNotNull(TEXT("Reloaded render resources"), Data)) return false;
    TestTrue(TEXT("Reloaded bounds finite"), !Data->Bounds.Origin.ContainsNaN() && !Data->Bounds.BoxExtent.ContainsNaN()
        && FMath::IsFinite(Data->Bounds.SphereRadius));
    TestTrue(TEXT("Reload retains bounds"), Data->Bounds.Origin.Equals(Before.Origin, 0.01)
        && Data->Bounds.BoxExtent.Equals(Before.BoxExtent, 0.01));
    TestTrue(TEXT("Reload retains triangles"), !Data->LODResources.IsEmpty() && Data->LODResources[0].GetNumTriangles() == 2);
    FStaticRoadMesh Degenerate{};
    Degenerate.AddTriangles(nullptr, {FIndex3i{0, 1, 2}},
        TArray<FVector>{FVector{0, 0, 0}, FVector{100, 0, 0}, FVector{200, 0, 0}}, FVector::UpVector);
    TestNull(TEXT("Degenerate-only geometry is not attached as an invalid mesh"), Degenerate.CreateMesh(GetTransientPackage()));
    return true;
}
#endif
