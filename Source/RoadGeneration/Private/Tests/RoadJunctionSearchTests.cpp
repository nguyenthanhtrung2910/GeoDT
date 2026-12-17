#include "RoadBuilderGeneration.h"
#include "Algo/Reverse.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Pipeline/RoadPipeline.h"
#include "RoadPipelinePreset.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "LaneShape.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadJunctionSearchTest, "GeoSim.Roads.RoadBuilder.ShortJunctionDirection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadJunctionSearchTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    URoadStyle* Style{NewObject<URoadStyle>()};
    ULaneShape* Shape{LoadObject<ULaneShape>(nullptr, TEXT("/RoadBuilder/LaneShapes/Driving.Driving"))};
    if (!TestNotNull(TEXT("Driving lane shape"), Shape)) return false;
    Style->LeftLanes.Add(FRoadLaneStyle{.Width = 350.0, .LaneType = ELaneType::Driving, .LaneShape = Shape});
    Style->RightLanes = Style->LeftLanes;
    URoadPipelinePreset* Preset{NewObject<URoadPipelinePreset>()};
    const auto BuildSignature = [this, World, Style, Preset](double Length, bool bReversed)
    {
        ARoadScene* Scene{World->SpawnActor<ARoadScene>()};
        ARoadActor* Left{Scene->AddRoad(Style, 0.0)};
        ARoadActor* Right{Scene->AddRoad(Style, 0.0)};
        ARoadActor* Branch{Scene->AddRoad(Style, 0.0)};
        const FRoadSplinePath LeftPath{.Points = {FVector{-6000, 0, 0}, FVector{0, 0, 0}}};
        const FRoadSplinePath RightPath{.Points = {FVector{0, 0, 0}, FVector{6000, 0, 0}}};
        const FVector Far{0.0, Length, 0.0};
        const FRoadSplinePath BranchPath{.Points = bReversed ? TArray<FVector>{Far, FVector::ZeroVector}
            : TArray<FVector>{FVector::ZeroVector, Far}};
        InitializeRoadBuilderGeometry(*Left, LeftPath, *Preset);
        InitializeRoadBuilderGeometry(*Right, RightPath, *Preset);
        InitializeRoadBuilderGeometry(*Branch, BranchPath, *Preset);
        AJunctionActor* Junction{Scene->AddJunction(Left, Left->Length(), Right, 0.0)};
        Junction->AddRoad(Branch, bReversed ? Branch->Length() : 0.0);
        Junction->LinkRadius = 500.0;
        Scene->Rebuild(false);
        TestEqual(TEXT("Short road retains a three-arm junction"), Scene->Junctions.Num(), 1);
        TArray<FVector> Signature{};
        for (const FJunctionGate& Gate : Junction->Gates)
            for (int32 Side = 0; Side < 2; ++Side)
            {
                Signature.Add(Gate.Road->GetRoadEdge(Side)->GetPos(Gate.CornerDists[Side]));
                Signature.Add(Gate.Road->GetRoadEdge(Side)->GetPos(Gate.CutDists[Side]));
            }
        Signature.Sort([](const FVector& A, const FVector& B)
        {
            if (!FMath::IsNearlyEqual(A.X, B.X, 0.001)) return A.X < B.X;
            if (!FMath::IsNearlyEqual(A.Y, B.Y, 0.001)) return A.Y < B.Y;
            return A.Z < B.Z;
        });
        UStaticMeshComponent* Mesh{Cast<UStaticMeshComponent>(Junction->GetRootComponent())};
        TestTrue(TEXT("Short-road junction has a surface mesh"), Mesh && Mesh->GetStaticMesh()
            && Mesh->GetStaticMesh()->GetNumVertices(0) > 0);
        return Signature;
    };
    // These lengths produce two sampled boundary segments with the default 800 cm spacing.
    // Includes both short OSM roads' approximate projected lengths and the single-segment case.
    for (double Length : {1800.0, 1842.0, 1775.0, 1000.0})
    {
        const TArray<FVector> Forward{BuildSignature(Length, false)};
        const TArray<FVector> Reversed{BuildSignature(Length, true)};
        if (!TestEqual(TEXT("Same number of corner/cut positions"), Forward.Num(), Reversed.Num())) return false;
        double MaxDifference = 0.0;
        for (int32 Index = 0; Index < Forward.Num(); ++Index)
            MaxDifference = FMath::Max(MaxDifference, FVector::Distance(Forward[Index], Reversed[Index]));
        TestTrue(FString::Printf(TEXT("Junction corners independent of branch point order at %.0f cm (difference %.3f cm)"),
            Length, MaxDifference), MaxDifference < 0.01);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadDegenerateArcTest, "GeoSim.Roads.RoadBuilder.DegenerateConnector",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadDegenerateArcTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    ARoadActor* Road{World->SpawnActor<ARoadActor>()};
    // OSM contributors (ODbL): rounded failing connector from roads.osm / L_MIPT.
    const FVector2D Source{33501.797, 30628.410};
    const FVector2D Destination{33501.804, 30628.407};
    const FVector2D Direction{FVector2D{0.960, -0.281}.GetSafeNormal()};
    Road->AddArcs(Source, Direction, Destination, Direction, 500.00189173150483, 100, 100.001);
    if (!TestEqual(TEXT("Tiny connector becomes one straight segment"), Road->RoadSegments.Num(), 1)) return false;
    FRoadSegment& Tiny{Road->RoadSegments[0]};
    TestTrue(TEXT("Tiny connector retains endpoints"), Tiny.StartPos.Equals(Source, 1.e-8)
        && Tiny.GetPos(Tiny.Length).Equals(Destination, 1.e-8));
    TestTrue(TEXT("Tiny connector has finite heading and height"), FMath::IsFinite(Tiny.StartRadian)
        && FMath::IsNearlyEqual(Road->GetHeight(Road->Length()), 100.001, 1.e-8));
    Road->ClearSegments();
    // These nearly unit tangent vectors make both midpoint controls exactly (50, .0005).
    Road->AddArcs(FVector2D::ZeroVector, FVector2D{1, 1.e-5}, FVector2D{100, 0}, FVector2D{1, -1.e-5}, 500, 10, 20);
    if (!TestEqual(TEXT("Coincident midpoint controls avoid division by zero"), Road->RoadSegments.Num(), 1)) return false;
    TestTrue(TEXT("Fallback reaches destination with finite heading"), Road->RoadSegments[0].GetPos(Road->Length()).Equals(FVector2D{100, 0}, 1.e-8)
        && FMath::IsFinite(Road->RoadSegments[0].StartRadian));
    const int32 Count{Road->RoadSegments.Num()};
    Road->AddArcs(Destination, Direction, Destination, Direction, 500, 20, 20);
    TestEqual(TEXT("Coincident endpoints add no zero-length segment"), Road->RoadSegments.Num(), Count);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOSMShortJunctionSearchTest, "GeoSim.Roads.RoadBuilder.OSMShortJunctions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOSMShortJunctionSearchTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    URoadStyle* Style{NewObject<URoadStyle>()};
    ULaneShape* Shape{LoadObject<ULaneShape>(nullptr, TEXT("/RoadBuilder/LaneShapes/Driving.Driving"))};
    if (!TestNotNull(TEXT("Driving lane shape"), Shape)) return false;
    Style->LeftLanes.Add(FRoadLaneStyle{.Width = 350.0, .LaneType = ELaneType::Driving, .LaneShape = Shape});
    Style->RightLanes = Style->LeftLanes;
    URoadPipelinePreset* Preset{NewObject<URoadPipelinePreset>()};
    // OSM contributors (ODbL): original XY from road.osm in EPSG:3857 centimeters,
    // relative to node 11896652344. Heights are flattened to isolate the junction search.
    const FVector JointA{0.0, 0.0, 0.0};
    const FVector JointB{-1469.417278469, 2214.985612780, 0.0};
    const TArray<FRoadSplinePath> Source{
        FRoadSplinePath{.FeatureId = 495707376,
            .Points = {FVector{2866.476888023, -4325.033477414, 0.0}, JointA, JointB,
                FVector{-6708.112515137, 10117.772076465, 0.0}},
            .NodeIds = {1208905111, 11896652344, 11896667376, 343395553}},
        FRoadSplinePath{.FeatureId = 1281927162,
            .Points = {FVector{1509.492295235, 1055.800040346, 0.0}, JointA},
            .NodeIds = {11896652345, 11896652344}},
        FRoadSplinePath{.FeatureId = 1281927171,
            .Points = {JointB, FVector{-15.584728774, 3233.187933173, 0.0}},
            .NodeIds = {11896667376, 11896667377}}
    };
    TArray<FVector> Reference{};
    for (int32 Variant = 0; Variant < 4; ++Variant)
    {
        TArray<FRoadSplinePath> Paths{Source};
        for (int32 Branch = 0; Branch < 2; ++Branch)
            if (Variant & (1 << Branch))
            {
                Algo::Reverse(Paths[Branch + 1].Points);
                Algo::Reverse(Paths[Branch + 1].NodeIds);
            }
        ARoadScene* Scene{World->SpawnActor<ARoadScene>()};
        TMap<int64, TArray<FRoadBuilderNodeConnection>> Connections{};
        for (const FRoadSplinePath& Section : SplitRoadBuilderPaths(MergeRoadBuilderPaths(Paths)))
        {
            ARoadActor* Road{Scene->AddRoad(Style, 0.0)};
            InitializeRoadBuilderGeometry(*Road, Section, *Preset);
            Connections.FindOrAdd(Section.NodeIds[0]).Add(FRoadBuilderNodeConnection{.Road = Road, .Distance = 0.0});
            Connections.FindOrAdd(Section.NodeIds.Last()).Add(FRoadBuilderNodeConnection{.Road = Road, .Distance = Road->Length()});
        }
        for (const auto& Entry : Connections)
        {
            if (Entry.Value.Num() != 3) continue;
            const auto& A{Entry.Value[0]};
            const auto& B{Entry.Value[1]};
            const auto& C{Entry.Value[2]};
            AJunctionActor* Junction{Scene->AddJunction(A.Road, A.Distance, B.Road, B.Distance)};
            Junction->AddRoad(C.Road, C.Distance);
            Junction->LinkRadius = 500.0;
        }
        Scene->Rebuild(false);
        if (!TestEqual(TEXT("Both OSM short roads retain their junctions"), Scene->Junctions.Num(), 2)) return false;
        TArray<FVector> Signature{};
        for (AJunctionActor* Junction : Scene->Junctions)
        {
            UStaticMeshComponent* Mesh{Cast<UStaticMeshComponent>(Junction->GetRootComponent())};
            TestTrue(TEXT("Both OSM junction surfaces built"), Mesh && Mesh->GetStaticMesh()
                && Mesh->GetStaticMesh()->GetNumVertices(0) > 0);
            for (const FJunctionGate& Gate : Junction->Gates)
                for (int32 Side = 0; Side < 2; ++Side)
                {
                    Signature.Add(Gate.Road->GetRoadEdge(Side)->GetPos(Gate.CornerDists[Side]));
                    Signature.Add(Gate.Road->GetRoadEdge(Side)->GetPos(Gate.CutDists[Side]));
                }
        }
        Signature.Sort([](const FVector& A, const FVector& B)
        {
            if (!FMath::IsNearlyEqual(A.X, B.X, 0.001)) return A.X < B.X;
            if (!FMath::IsNearlyEqual(A.Y, B.Y, 0.001)) return A.Y < B.Y;
            return A.Z < B.Z;
        });
        if (Variant == 0) Reference = Signature;
        else
        {
            if (!TestEqual(TEXT("OSM junction signature size unchanged"), Signature.Num(), Reference.Num())) return false;
            double MaxDifference = 0.0;
            for (int32 Index = 0; Index < Signature.Num(); ++Index)
                MaxDifference = FMath::Max(MaxDifference, FVector::Distance(Signature[Index], Reference[Index]));
            TestTrue(FString::Printf(TEXT("Both OSM junctions consistent for branch reversal variant %d (difference %.6f cm)"),
                Variant, MaxDifference), MaxDifference < 0.01);
        }
    }
    return true;
}
#endif
