#include "RoadGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "RoadBuilderGeneration.h"
#include "RoadPipelinePreset.h"
#include "RoadSplineComponent.h"
#include "Pipeline/RoadPipeline.h"
#include "LandscapeGenerator.h"
#include "Landscape.h"
#include "LandscapeSplinesComponent.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadLandscapeSplineTest, "GeoSim.Roads.LandscapeSplines.GeneratedCurves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadLandscapeSplineTest::RunTest(const FString& Parameters)
{
    UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
    ALandscapeGenerator* Terrain{World->SpawnActor<ALandscapeGenerator>()};
    FHeightmapResult Heightmap{.Bounds = FGeoBounds{.CoordinateReferenceSystem = TEXT("EPSG:3857"),
        .MinX = 0.0, .MinY = 0.0, .MaxX = 256.0, .MaxY = 256.0},
        .Resolution = FIntPoint{64, 64}, .MinElevationMeters = 0.0, .MaxElevationMeters = 100.0};
    Heightmap.HeightData.Init(32768, 64 * 64);
    if (!TestFalse(TEXT("Create terrain"), Terrain->SpawnLandscape(Heightmap).IsSet())) return false;
    ALandscape* Landscape{Terrain->SpawnedLandscape.Get()};
    Landscape->CreateSplineComponent(FVector::OneVector);
    ULandscapeSplinesComponent* Component{Landscape->GetSplinesComponent()};
    ULandscapeSplineControlPoint* Manual{NewObject<ULandscapeSplineControlPoint>(Component, NAME_None, RF_Transactional)};
    Manual->Location = FVector{-5000.0, 5000.0, 5000.0};
    Component->GetControlPoints().Add(Manual);
    ARoadGenerator* Generator{World->SpawnActor<ARoadGenerator>()};
    Generator->LandscapeGenerator = Terrain;
    FActorSpawnParameters Spawn{};
    Spawn.Owner = Generator;
    Spawn.ObjectFlags |= RF_Transactional;
    ARoadScene* Scene{World->SpawnActor<ARoadScene>(ARoadScene::StaticClass(), FTransform::Identity, Spawn)};
    Generator->GeneratedRoadScene = Scene;
    URoadStyle* Style{LoadObject<URoadStyle>(nullptr, TEXT("/RoadBuilder/RoadStyles/Street-Main-4-Lanes.Street-Main-4-Lanes"))};
    ARoadActor* Road{Scene->AddRoad(Style, 0.0)};
    URoadPipelinePreset* Preset{NewObject<URoadPipelinePreset>()};
    Preset->bSmoothRoadCurves = true;
    Preset->RoadBendRadiusCm = 2000.0;
    Preset->RoadCurvatureBlend = 0.5;
    const FRoadSplinePath Path{.Points = {FVector{-10000, -10000, 5100}, FVector{0, -10000, 5100}, FVector{0, 0, 5100}}};
    InitializeRoadBuilderGeometry(*Road, Path, *Preset);
    Road->BuildMesh({});
    Road->SetActorLocation(FVector{200.0, 300.0, 400.0});
    Generator->LandscapeSplineWidthPercent = 125.0;
    Generator->LandscapeSplineSideFalloffCm = 250.0;
    Generator->LandscapeSplinePointSpacingCm = 400.0;
    Generator->CreateLandscapeSplines();
    AddInfo(Generator->Status);
    if (!TestTrue(TEXT("Native landscape control points generated"), Generator->GeneratedLandscapeSplinePoints.Num() > 3)) return false;
    const int32 Count{Generator->GeneratedLandscapeSplinePoints.Num()};
    TestEqual(TEXT("One segment between adjacent points"), Generator->GeneratedLandscapeSplineSegments.Num(), Count - 1);
    const FVector Scale{Component->GetComponentTransform().GetScale3D().GetAbs()};
    const double RoadWidth{FMath::Abs(Road->GetRoadBorder(0)->GetOffset(0.0) - Road->GetRoadBorder(1)->GetOffset(0.0))};
    const double ExpectedHalfWidth{RoadWidth * 1.25 * 0.5};
    bool bRoundedBend = false;
    for (ULandscapeSplineControlPoint* Point : Generator->GeneratedLandscapeSplinePoints)
    {
        TestTrue(TEXT("125 percent uses generated road width and converts to local half width"), FMath::IsNearlyEqual(Point->Width * Scale.X, ExpectedHalfWidth, 0.01));
        TestTrue(TEXT("Falloff converted to world centimeters"), FMath::IsNearlyEqual(Point->SideFalloff * Scale.X, 250.0, 0.01));
        const FVector WorldPoint{Component->GetComponentTransform().TransformPosition(Point->Location)};
        const FVector NativePoint{Road->GetActorTransform().InverseTransformPosition(WorldPoint)};
        bRoundedBend |= NativePoint.X > -1900.0 && NativePoint.X < -100.0 && NativePoint.Y > -9900.0 && NativePoint.Y < -8100.0;
        TestTrue(TEXT("Generated road elevation and actor transform retained"), FMath::IsNearlyEqual(WorldPoint.Z, 5500.0, 0.01));
    }
    TestTrue(TEXT("Control points follow final rounded road rather than original right-angle polyline"), bRoundedBend);
    for (ULandscapeSplineSegment* Segment : Generator->GeneratedLandscapeSplineSegments)
        TestTrue(TEXT("Landscape segments have evaluated spline geometry"), Segment->GetPoints().Num() >= 2);
    Generator->LandscapeSplineWidthPercent = 100.0;
    Generator->CreateLandscapeSplines();
    for (ULandscapeSplineControlPoint* Point : Generator->GeneratedLandscapeSplinePoints)
        TestTrue(TEXT("100 percent matches generated full road width"), FMath::IsNearlyEqual(Point->Width * Scale.X * 2.0, RoadWidth, 0.01));
    for (double Offset : {75.0, -50.0, 0.0})
    {
        Generator->LandscapeSplineHeightOffsetCm = Offset;
        Generator->CreateLandscapeSplines();
        TestEqual(TEXT("Height offset regeneration replaces points"), Component->GetControlPoints().Num(), Count + 1);
        for (ULandscapeSplineControlPoint* Point : Generator->GeneratedLandscapeSplinePoints)
        {
            const FVector WorldPoint{Component->GetComponentTransform().TransformPosition(Point->Location)};
            TestTrue(TEXT("Height offset is relative to transformed generated road in world centimeters"),
                FMath::IsNearlyEqual(WorldPoint.Z, 5500.0 + Offset, 0.01));
        }
    }
    const auto Original{Generator->GeneratedLandscapeSplinePoints};
    Generator->CreateLandscapeSplines();
    for (ULandscapeSplineControlPoint* Previous : Original)
        TestFalse(TEXT("Previous generated control point removed before replacement"), Component->GetControlPoints().Contains(Previous));
    TestEqual(TEXT("Regeneration replaces generated points"), Component->GetControlPoints().Num(), Count + 1);
    TestTrue(TEXT("Manual landscape spline point preserved"), Component->GetControlPoints().Contains(Manual));
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo restores previous point references"), Generator->GeneratedLandscapeSplinePoints == Original);
    TestTrue(TEXT("Undo restores previous points on landscape"), Component->GetControlPoints().Contains(Original[0]));
    Generator->DeleteGeneratedLandscapeSplines();
    TestTrue(TEXT("Dedicated deletion clears tracked native splines"), Generator->GeneratedLandscapeSplinePoints.IsEmpty()
        && Generator->GeneratedLandscapeSplineSegments.IsEmpty());
    TestTrue(TEXT("Dedicated deletion preserves road network"), Generator->GeneratedRoadScene == Scene && !Scene->IsActorBeingDestroyed());
    TestTrue(TEXT("Dedicated deletion preserves manual point"), Component->GetControlPoints().Num() == 1
        && Component->GetControlPoints().Contains(Manual) && Component->GetSegments().IsEmpty());
    Generator->DeleteGeneratedLandscapeSplines(); // Empty deletion must not add another undo entry.
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo dedicated deletion restores native splines"), Generator->GeneratedLandscapeSplinePoints == Original
        && Component->GetControlPoints().Num() == Count + 1);
    for (ULandscapeSplineSegment* Segment : Generator->GeneratedLandscapeSplineSegments)
        TestTrue(TEXT("Undo restores evaluated native spline geometry"), Segment->GetPoints().Num() >= 2);
    const auto OriginalSegments{Generator->GeneratedLandscapeSplineSegments};
    Generator->RemoveGeneratedRoadsAndSplines();
    TestTrue(TEXT("Road cleanup keeps Landscape spline references"), Generator->GeneratedLandscapeSplinePoints == Original
        && Generator->GeneratedLandscapeSplineSegments == OriginalSegments);
    TestTrue(TEXT("Road cleanup keeps native Landscape spline geometry"), Component->GetControlPoints().Num() == Count + 1
        && Component->GetSegments().Num() == OriginalSegments.Num());
    TestTrue(TEXT("Road cleanup still removes road scene"), !Generator->GeneratedRoadScene && Scene->IsActorBeingDestroyed());
    GEditor->UndoTransaction();
    TestTrue(TEXT("Undo road cleanup leaves Landscape splines unchanged"), Generator->GeneratedLandscapeSplinePoints == Original);
    // Build through the preview route to exercise road replacement while native splines exist.
    Generator->Preset = Preset;
    Generator->Preset->RoadStyle = Style;
    URoadSplineComponent* Preview{NewObject<URoadSplineComponent>(Generator, NAME_None, RF_Transactional)};
    Preview->SetupAttachment(Generator->GetRootComponent());
    Generator->AddInstanceComponent(Preview);
    Preview->RegisterComponent();
    Preview->ClearSplinePoints(false);
    Preview->OSMWayId = 50;
    Preview->OSMNodeIds = {1, 2, 3};
    for (const FVector& Point : Path.Points) Preview->AddSplinePoint(Point, ESplineCoordinateSpace::World, false);
    Preview->UpdateSpline();
    Generator->GeneratedSplines.Add(Preview);
    Generator->GenerateRoadsFromSplines();
    TestTrue(TEXT("Road regeneration replaces network"), Generator->GeneratedRoadScene != Scene
        && IsValid(Generator->GeneratedRoadScene));
    TestTrue(TEXT("Road regeneration keeps existing Landscape spline references"), Generator->GeneratedLandscapeSplinePoints == Original
        && Generator->GeneratedLandscapeSplineSegments == OriginalSegments);
    for (ULandscapeSplineSegment* Segment : OriginalSegments)
        TestTrue(TEXT("Road regeneration preserves Landscape segment geometry"), Component->GetSegments().Contains(Segment)
            && Segment->GetPoints().Num() >= 2);
    Generator->RemoveGeneratedRoadsAndSplines();
    Generator->DeleteGeneratedLandscapeSplines();
    TestTrue(TEXT("Dedicated deletion works after roads are gone"), Generator->GeneratedLandscapeSplinePoints.IsEmpty()
        && Generator->GeneratedLandscapeSplineSegments.IsEmpty() && Component->GetSegments().IsEmpty());
    TestTrue(TEXT("Manual point remains after dedicated deletion"), Component->GetControlPoints().Num() == 1
        && Component->GetControlPoints().Contains(Manual));

    ARoadScene* JunctionScene{World->SpawnActor<ARoadScene>(ARoadScene::StaticClass(), FTransform::Identity, Spawn)};
    Generator->GeneratedRoadScene = JunctionScene;
    Preset->bSmoothRoadCurves = false;
    URoadStyle* JunctionStyle{ResolveRoadBuilderStyle(*Style)};
    TArray<ARoadActor*> Arms{};
    for (const FVector& End : {FVector{-10000, 0, 5100}, FVector{10000, 0, 5100}, FVector{0, 10000, 5100}})
    {
        ARoadActor* Arm{JunctionScene->AddRoad(JunctionStyle, 0.0)};
        InitializeRoadBuilderGeometry(*Arm, FRoadSplinePath{.Points = {FVector{0, 0, 5100}, End}}, *Preset);
        Arms.Add(Arm);
    }
    AJunctionActor* Junction{JunctionScene->AddJunction(Arms[0], 0, Arms[1], 0)};
    Junction->AddRoad(Arms[2], 0);
    JunctionScene->Rebuild(false);
    const auto Curves{GetLandscapeSplineRoadCurves(*JunctionScene)};
    TestEqual(TEXT("Three visible arms plus three junction corners"), Curves.Num(), 6);
    int32 MainCount = 0;
    for (const FRoadLandscapeSplineCurve& Curve : Curves)
    {
        if (Arms.Contains(Curve.Road))
        {
            ++MainCount;
            TestTrue(TEXT("Trimmed main road excludes junction interior"), Curve.StartDistance > 0);
        }
        else
        {
            bool bCorner = false;
            for (const FJunctionGate& Gate : Junction->Gates)
                bCorner |= Gate.Links[AJunctionActor::CornerIndex].Road == Curve.Road;
            TestTrue(TEXT("Only corner links create Landscape curves"), bCorner);
        }
    }
    TestEqual(TEXT("All main road arms retained"), MainCount, 3);
    Generator->LandscapeSplinePointSpacingCm = 100000;
    Generator->CreateLandscapeSplines();
    TestEqual(TEXT("Smooth junction curves need only two endpoints at large spacing"), Generator->GeneratedLandscapeSplinePoints.Num(), 12);
    TestEqual(TEXT("No interior turn links become Landscape segments"), Generator->GeneratedLandscapeSplineSegments.Num(), 6);
    Generator->DeleteGeneratedLandscapeSplines();
    TestTrue(TEXT("Manual Landscape point preserved with junction regeneration"), Component->GetControlPoints().Num() == 1
        && Component->GetControlPoints().Contains(Manual));
    return true;
}
#endif
