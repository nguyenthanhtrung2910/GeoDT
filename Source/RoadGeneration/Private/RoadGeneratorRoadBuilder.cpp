#include "RoadGenerator.h"

#include "RoadBuilderGeneration.h"
#include "RoadPipelinePreset.h"
#include "RoadSplineComponent.h"
#include "Pipeline/RoadPipeline.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"
#include "UObject/StrongObjectPtr.h"

void ARoadGenerator::GenerateRoads()
{
    check(IsInGameThread());
    if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
    {
        Status = TEXT("RoadBuilder generation requires an editor world.");
        return;
    }
    if (!IsValid(Preset) || !FMath::IsFinite(Preset->JunctionRadiusCm) || Preset->JunctionRadiusCm < 1.0
        || !FMath::IsFinite(Preset->RoadWidthScale) || Preset->RoadWidthScale < 0.01
        || !FMath::IsFinite(Preset->RoadBendRadiusCm) || Preset->RoadBendRadiusCm < 1.0
        || !FMath::IsFinite(Preset->RoadCurvatureBlend) || Preset->RoadCurvatureBlend < 0.0 || Preset->RoadCurvatureBlend > 1.0
        || !FMath::IsFinite(Preset->HeightSmoothingRangeCm) || Preset->HeightSmoothingRangeCm < 0.0)
    {
        Status = TEXT("Use a valid preset: radii >= 1 cm, width scale >= 0.01, curvature blend 0..1, and height smoothing >= 0 cm. Existing roads were kept.");
        return;
    }
    URoadStyle* Style{IsValid(Preset) ? Preset->RoadStyle.LoadSynchronous() : nullptr};
    const TStrongObjectPtr<URoadStyle> ResolvedStyle{IsValid(Style) ? ResolveRoadBuilderStyle(*Style, Preset->RoadWidthScale) : nullptr};
    if (!ResolvedStyle.IsValid() || !IsUsableRoadBuilderStyle(*ResolvedStyle))
    {
        Status = TEXT("Assign a RoadBuilder Road Style with positive lane widths. Driving lanes need a Lane Shape or a valid RoadBuilder default driving shape.");
        return;
    }
    if (GeneratedSplines.IsEmpty())
    {
        Status = TEXT("Generate road splines first. Existing RoadBuilder roads were kept.");
        return;
    }
    TArray<FRoadSplinePath> Paths{};
    TMap<int64, FVector> SharedPositions{};
    for (USplineComponent* Component : GeneratedSplines)
    {
        const URoadSplineComponent* Spline{Cast<URoadSplineComponent>(Component)};
        if (!IsValid(Spline) || Spline->GetOwner() != this || Spline->OSMNodeIds.Num() != Spline->GetNumberOfSplinePoints())
        {
            Status = TEXT("Regenerate road splines to restore OSM node IDs before building roads. Existing roads were kept.");
            return;
        }
        const int32 Count{Spline->GetNumberOfSplinePoints()};
        if (Count < (Spline->IsClosedLoop() ? 3 : 2))
        {
            Status = TEXT("A spline has too few points. Existing roads were kept.");
            return;
        }
        FRoadSplinePath Path{.FeatureId = Spline->OSMWayId, .bClosedLoop = Spline->IsClosedLoop(),
            .NodeIds = Spline->OSMNodeIds};
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const FVector Point{Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World)};
            if (Point.ContainsNaN())
            {
                Status = TEXT("A spline has invalid coordinates. Existing roads were kept.");
                return;
            }
            const int64 NodeId{Path.NodeIds[Index]};
            if (NodeId > 0)
            {
                if (const FVector* Existing = SharedPositions.Find(NodeId); Existing && !Existing->Equals(Point, 1.0))
                {
                    Status = TEXT("Shared OSM node positions no longer agree. Move shared spline points together or regenerate splines.");
                    return;
                }
                SharedPositions.Add(NodeId, Point);
            }
            Path.Points.Add(Point);
        }
        for (int32 Index = 0; Index < Count - (Path.bClosedLoop ? 0 : 1); ++Index)
            if (FVector2D::Distance(FVector2D{Path.Points[Index]}, FVector2D{Path.Points[(Index + 1) % Count]}) < 0.01)
            {
                Status = TEXT("A spline has coincident horizontal points. Existing roads were kept.");
                return;
            }
        if (Preset->bSmoothRoadCurves)
            for (int32 Index = 1; Index + 1 < Count; ++Index)
            {
                const FVector2D Before{FVector2D{Path.Points[Index] - Path.Points[Index - 1]}.GetSafeNormal()};
                const FVector2D After{FVector2D{Path.Points[Index + 1] - Path.Points[Index]}.GetSafeNormal()};
                if ((Before | After) < -0.9999)
                {
                    Status = TEXT("A spline reverses direction at a point. Disable smoothing or fix the spline. Existing roads were kept.");
                    return;
                }
            }
        Paths.Add(MoveTemp(Path));
    }
    const TArray<FRoadSplinePath> MergedPaths{MergeRoadBuilderPaths(Paths)};
    const TArray<FRoadSplinePath> Sections{SplitRoadBuilderPaths(MergedPaths)};
    const FScopedTransaction Transaction{NSLOCTEXT("RoadGeneration", "BuildRoads", "Generate RoadBuilder roads")};
    Modify();
    FActorSpawnParameters SpawnParams{};
    SpawnParams.Owner = this;
    SpawnParams.OverrideLevel = GetLevel();
    SpawnParams.ObjectFlags |= RF_Transactional;
    SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ARoadScene* Scene{GetWorld()->SpawnActor<ARoadScene>(ARoadScene::StaticClass(), FTransform::Identity, SpawnParams)};
    if (!Scene)
    {
        Status = TEXT("Could not spawn RoadBuilder scene. Existing roads were kept.");
        return;
    }
    Scene->SetActorLabel(TEXT("Generated RoadBuilder Network"));
    Scene->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
    TMap<int64, TArray<FRoadBuilderNodeConnection>> Connections{};
    for (const FRoadSplinePath& Section : Sections)
    {
        ARoadActor* Road{GetWorld()->SpawnActor<ARoadActor>(ARoadActor::StaticClass(), FTransform::Identity, SpawnParams)};
        if (!Road)
        {
            DestroyGeneratedRoadBuilderScene(*Scene);
            Status = TEXT("Could not spawn a road. Existing roads were kept.");
            return;
        }
        Road->AttachToActor(Scene, FAttachmentTransformRules::KeepWorldTransform);
        Scene->Roads.Add(Road);
        Road->SetActorLabel(FString::Printf(TEXT("Road_%lld"), Section.FeatureId));
        for (int64 WayId : Section.SourceWayIds)
            Road->Tags.Add(FName{*FString::Printf(TEXT("OSM:%lld"), WayId)});
        Road->InitWithStyle(ResolvedStyle.Get());
        InitializeRoadBuilderGeometry(*Road, Section, *Preset);
        if (Section.NodeIds[0] > 0)
            Connections.FindOrAdd(Section.NodeIds[0]).Add(FRoadBuilderNodeConnection{.Road = Road, .Distance = 0.0});
        if (Section.NodeIds.Last() > 0)
            Connections.FindOrAdd(Section.NodeIds.Last()).Add(FRoadBuilderNodeConnection{.Road = Road, .Distance = Road->Length()});
    }
    for (const auto& Entry : Connections)
    {
        if (!Preset->bGenerateJunctions || Entry.Value.Num() < 3) continue;
        const FRoadBuilderNodeConnection& First{Entry.Value[0]};
        const FRoadBuilderNodeConnection& Second{Entry.Value[1]};
        AJunctionActor* Junction{Scene->AddJunction(First.Road, First.Distance, Second.Road, Second.Distance)};
        Junction->LinkRadius = Preset->JunctionRadiusCm;
        Junction->SetFlags(RF_Transactional);
        Junction->SetOwner(this);
        Junction->SetActorLabel(FString::Printf(TEXT("Junction_OSM_%lld"), Entry.Key));
        Junction->Tags.Add(FName{*FString::Printf(TEXT("OSMNode:%lld"), Entry.Key)});
        for (int32 Index = 2; Index < Entry.Value.Num(); ++Index)
            Junction->AddRoad(Entry.Value[Index].Road, Entry.Value[Index].Distance);
    }
    Scene->Rebuild(false);
    // RoadBuilder spawns its own junction links and mesh attachments.
    TArray<AActor*> NetworkActors{};
    Scene->GetAttachedActors(NetworkActors, true, true);
    for (AActor* Child : NetworkActors)
    {
        Child->SetFlags(RF_Transactional);
        Child->SetOwner(this);
        Child->Modify();
    }
    if (IsValid(GeneratedRoadScene) && GeneratedRoadScene->GetOwner() == this)
        DestroyGeneratedRoadBuilderScene(*GeneratedRoadScene);
    GeneratedRoadScene = Scene;
    MarkPackageDirty();
    Status = FString::Printf(TEXT("Built %d RoadBuilder road sections and %d junctions from %d splines (%d continuous paths after merging)."),
        Scene->Roads.Num(), Scene->Junctions.Num(), Paths.Num(), MergedPaths.Num());
}
