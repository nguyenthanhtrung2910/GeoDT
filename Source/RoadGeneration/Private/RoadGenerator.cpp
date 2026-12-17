#include "RoadGenerator.h"

#include "Pipeline/RoadPipeline.h"
#include "Pipeline/RoadPathClipping.h"
#include "RoadPipelinePreset.h"
#include "RoadSplineComponent.h"
#include "Landscape.h"
#include "LandscapeSplinesComponent.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"
#include "Algo/Sort.h"
#include "LandscapeGenerator.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"
#include "RoadBuilderGeneration.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "UObject/StrongObjectPtr.h"
#include "Pipeline/RoadImportFilter.h"
#include "ImagePipelinePreset.h"

ARoadGenerator::ARoadGenerator()
{
    PrimaryActorTick.bCanEverTick = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

bool ARoadGenerator::ProjectPath(FRoadSplinePath& Path, const ALandscape& Landscape) const
{
	const FTransform LandscapeTransform{Landscape.GetActorTransform()};
	const FCollisionQueryParams Query{SCENE_QUERY_STAT(RoadCenterline), true};
	for (FVector& Point : Path.Points)
	{
		const FVector Local{LandscapeGenerator->GeographicToLandscape.TransformPosition(Point)};
		const FVector Start{LandscapeTransform.TransformPosition(FVector{Local.X, Local.Y, 1024.0})};
		const FVector End{LandscapeTransform.TransformPosition(FVector{Local.X, Local.Y, -1024.0})};
		bool bHit = false;
		for (const auto& Collision : Landscape.CollisionComponents)
		{
			FHitResult Hit{};
			// Trace only the selected landscape, ignoring other actors in the level.
			if (IsValid(Collision) && Collision->LineTraceComponent(Hit, Start, End, Query))
			{
				// Preserve the centerline XY; only its height follows the terrain.
                Point = Hit.ImpactPoint + LandscapeTransform.GetUnitAxis(EAxis::Z) * Preset->PreviewHeightOffsetCm;
				bHit = true;
				break;
			}
		}
		if (!bHit)
			return false;
	}
	return true;
}

TOptional<TArray<FRoadSplinePath>> ARoadGenerator::PrepareRoadPaths()
{
    check(IsInGameThread());
    if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
    {
        Status = TEXT("Road generation requires an editor world.");
        return {};
    }
    ALandscape* Landscape{IsValid(LandscapeGenerator) ? LandscapeGenerator->SpawnedLandscape.Get() : nullptr};
    if (!IsValid(Preset) || !IsValid(LandscapeGenerator) || LandscapeGenerator->GetWorld() != GetWorld()
        || !IsValid(Landscape) || Landscape->GetWorld() != GetWorld() || LandscapeGenerator->LandscapeCRS.IsEmpty())
    {
        Status = TEXT("Assign a RoadPipelinePreset and LandscapeGenerator with a generated landscape.");
        return {};
    }
    if (LandscapeGenerator->bIsRunning || !FMath::IsFinite(Preset->PreviewHeightOffsetCm)
        || Preset->PreviewHeightOffsetCm < 0.0 || LandscapeGenerator->GeographicToLandscape.ContainsNaN()
        || LandscapeGenerator->GeographicToLandscape.GetScale3D().GetAbsMin() <= SMALL_NUMBER)
    {
        Status = TEXT("Wait for landscape generation; use a valid mapping and nonnegative preview offset.");
        return {};
    }
    FRoadPipeline Pipeline{};
    if (const auto Error = Pipeline.Configure(*Preset); Error.IsSet())
    {
        Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
        return {};
    }
    Pipeline.Params.TargetCRS = LandscapeGenerator->LandscapeCRS;
    Pipeline.Params.Origin = LandscapeGenerator->GeographicOrigin;
    // GeographicToLandscape is defined for east/south offsets from the raster origin.
    Pipeline.Params.bInvertY = true;
    const auto Completion{Pipeline.Run(FBlockContext{})};
    if (Completion.GetStatus() != EPipelineResultStatus::Success)
    {
        Status = Completion.GetStatus() == EPipelineResultStatus::Cancelled ? TEXT("Cancelled")
            : Completion.GetError().Code.ToString() + TEXT(": ") + Completion.GetError().Message;
        return {};
    }
    if (!Pipeline.Output.IsSet())
    {
        Status = TEXT("Road pipeline succeeded without output.");
        return {};
    }
    FBox2D Coverage{ForceInit};
    for (const auto& Collision : Landscape->CollisionComponents)
    {
        if (!IsValid(Collision)) continue;
        const FIntPoint Base{Collision->GetSectionBase()};
        const double Size{Collision->CollisionSizeQuads * Collision->CollisionScale};
        Coverage += FVector2D{static_cast<double>(Base.X), static_cast<double>(Base.Y)};
        Coverage += FVector2D{Base.X + Size, Base.Y + Size};
    }
    if (!Coverage.bIsValid)
    {
        Status = TEXT("The referenced landscape has no loaded collision components. Existing results were kept.");
        return {};
    }
    // Keep boundary traces just inside the heightfield to avoid numerical edge misses.
    constexpr double BoundaryInset{1.e-4};
    Coverage.Min += FVector2D{BoundaryInset, BoundaryInset};
    Coverage.Max -= FVector2D{BoundaryInset, BoundaryInset};
    TArray<FRoadSplinePath> Prepared{};
    int32 Skipped = 0;
    int32 CoveredRoads = 0;
    for (const FRoadSplinePath& Path : Pipeline.Output.GetValue())
    {
        FRoadSplinePath LocalPath{.FeatureId = Path.FeatureId, .Attributes = Path.Attributes,
            .bClosedLoop = Path.bClosedLoop, .NodeIds = Path.NodeIds};
        for (const FVector& Point : Path.Points)
            LocalPath.Points.Add(LandscapeGenerator->GeographicToLandscape.TransformPosition(Point));
        TArray<FRoadSplinePath> Pieces{ClipRoadPath(LocalPath, Coverage)};
        bool bCovered = false;
        for (FRoadSplinePath& Piece : Pieces)
        {
            for (FVector& Point : Piece.Points)
                Point = LandscapeGenerator->GeographicToLandscape.InverseTransformPosition(Point);
            if (!ProjectPath(Piece, *Landscape))
            {
                if (!Preset->bSkipUncoveredRoads)
                {
                    Status = TEXT("A clipped road misses landscape collision. Existing results were kept.");
                    return {};
                }
                continue;
            }
            bCovered = true;
            Prepared.Add(MoveTemp(Piece));
        }
        if (bCovered) ++CoveredRoads;
        else ++Skipped;
    }
    if (Prepared.IsEmpty())
    {
        Status = TEXT("No covered roads found. Check the file, filter and landscape collision. Existing results were kept.");
        return {};
    }
    Status = FString::Printf(TEXT("Imported %d roads; %d intersect landscape; skipped %d roads."),
        Pipeline.Output->Num(), CoveredRoads, Skipped);
    return Prepared;
}

void ARoadGenerator::GenerateRoadSplines()
{
    const auto PreparedResult{PrepareRoadPaths()};
    if (!PreparedResult.IsSet()) return;
    const TArray<FRoadSplinePath>& Prepared{PreparedResult.GetValue()};
    const FString ImportStatus{Status};
    const FScopedTransaction Transaction{NSLOCTEXT("RoadGeneration", "GenerateSplines", "Generate road splines")};
    Modify();
    for (USplineComponent* Spline : GeneratedSplines)
    {
        if (IsValid(Spline))
        {
            Spline->Modify();
            RemoveInstanceComponent(Spline);
            Spline->DestroyComponent();
        }
    }
    GeneratedSplines.Reset();
    for (const FRoadSplinePath& Path : Prepared)
    {
        URoadSplineComponent* Spline{NewObject<URoadSplineComponent>(this, NAME_None, RF_Transactional)};
        Spline->OSMWayId = Path.FeatureId;
        Spline->OSMNodeIds = Path.NodeIds;
        Spline->SetupAttachment(GetRootComponent());
        AddInstanceComponent(Spline);
        Spline->RegisterComponent();
        Spline->ClearSplinePoints(false);
        for (const FVector& Point : Path.Points)
        {
            const int32 Index{Spline->GetNumberOfSplinePoints()};
            Spline->AddSplinePoint(Point, ESplineCoordinateSpace::World, false);
            Spline->SetSplinePointType(Index, ESplinePointType::Linear, false);
        }
        Spline->SetClosedLoop(Path.bClosedLoop, true);
        Spline->ComponentTags.Add(FName{*FString::Printf(TEXT("OSM:%lld"), Path.FeatureId)});
        for (const auto& Attribute : Path.Attributes)
        {
            // Raw HSTORE fields can exceed the length supported by component name tags.
            if (Attribute.Key == TEXT("other_tags") || Attribute.Key == TEXT("all_tags")) continue;
            const FString Tag{Attribute.Key + TEXT("=") + Attribute.Value};
            if (Tag.Len() < NAME_SIZE) Spline->ComponentTags.Add(FName{*Tag});
        }
        Spline->bSplineHasBeenEdited = true;
        GeneratedSplines.Add(Spline);
    }
    MarkPackageDirty();
    Status = ImportStatus + FString::Printf(TEXT(" Created %d preview splines."), GeneratedSplines.Num());
}

void ARoadGenerator::RemoveLandscapeSplines()
{
    TSet<ULandscapeSplinesComponent*> Changed{};
    for (ULandscapeSplineSegment* Segment : GeneratedLandscapeSplineSegments)
    {
        if (!IsValid(Segment)) continue;
        ULandscapeSplinesComponent* Component{Cast<ULandscapeSplinesComponent>(Segment->GetOuter())};
        if (!Component) continue;
        Component->Modify();
        Segment->Modify();
        for (auto& Connection : Segment->Connections)
            if (ULandscapeSplineControlPoint* Point = Connection.ControlPoint)
            {
                Point->Modify();
                Point->ConnectedSegments.RemoveAll([Segment](const FLandscapeSplineConnection& Link) { return Link.Segment == Segment; });
            }
        Segment->DeleteSplinePoints();
        Component->GetSegments().Remove(Segment);
        Changed.Add(Component);
    }
    for (ULandscapeSplineControlPoint* Point : GeneratedLandscapeSplinePoints)
    {
        if (!IsValid(Point) || !Point->ConnectedSegments.IsEmpty()) continue;
        ULandscapeSplinesComponent* Component{Cast<ULandscapeSplinesComponent>(Point->GetOuter())};
        if (!Component) continue;
        Component->Modify();
        Point->Modify();
        Point->DeleteSplinePoints();
        Component->GetControlPoints().Remove(Point);
        Changed.Add(Component);
    }
    GeneratedLandscapeSplineSegments.Reset();
    GeneratedLandscapeSplinePoints.Reset();
    for (ULandscapeSplinesComponent* Component : Changed)
    {
        Component->RebuildAllSplines(false);
        Component->MarkPackageDirty();
    }
}

void ARoadGenerator::DeleteGeneratedLandscapeSplines()
{
    check(IsInGameThread());
    if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
    {
        Status = TEXT("Deleting Landscape splines requires an editor world.");
        return;
    }
    if (GeneratedLandscapeSplinePoints.IsEmpty() && GeneratedLandscapeSplineSegments.IsEmpty())
    {
        Status = TEXT("No generated Landscape splines to delete.");
        return;
    }
    const FScopedTransaction Transaction{NSLOCTEXT("RoadGeneration", "DeleteLandscapeSplines", "Delete generated Landscape splines")};
    Modify();
    RemoveLandscapeSplines();
    MarkPackageDirty();
    Status = TEXT("Deleted generated Landscape splines.");
}

void ARoadGenerator::CreateLandscapeSplines()
{
    check(IsInGameThread());
    ALandscape* Landscape{IsValid(LandscapeGenerator) ? LandscapeGenerator->SpawnedLandscape.Get() : nullptr};
    if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor || !IsValid(GeneratedRoadScene)
        || GeneratedRoadScene->GetOwner() != this || !IsValid(Landscape) || Landscape->GetWorld() != GetWorld())
    {
        Status = TEXT("Assign the referenced landscape and generate RoadBuilder roads first.");
        return;
    }
    if (!FMath::IsFinite(LandscapeSplineHeightOffsetCm) || !FMath::IsFinite(LandscapeSplineWidthPercent) || LandscapeSplineWidthPercent < 0.01
        || !FMath::IsFinite(LandscapeSplineSideFalloffCm) || LandscapeSplineSideFalloffCm < 0.0
        || !FMath::IsFinite(LandscapeSplinePointSpacingCm) || LandscapeSplinePointSpacingCm < 1.0)
    {
        Status = TEXT("Use a finite height offset, positive Landscape spline width and spacing, and nonnegative falloff.");
        return;
    }
    const TArray<FRoadLandscapeSplineCurve> Curves{GetLandscapeSplineRoadCurves(*GeneratedRoadScene)};
    if (Curves.IsEmpty())
    {
        Status = TEXT("The generated network has no road curves.");
        return;
    }
    const FScopedTransaction Transaction{NSLOCTEXT("RoadGeneration", "LandscapeSplines", "Create Landscape splines from generated roads")};
    Modify();
    Landscape->Modify();
    if (!Landscape->GetSplinesComponent()) Landscape->CreateSplineComponent(FVector::OneVector);
    ULandscapeSplinesComponent* Component{Landscape->GetSplinesComponent()};
    if (!Component)
    {
        Status = TEXT("Could not create the Landscape splines component.");
        return;
    }
    const FTransform Transform{Component->GetComponentTransform()};
    const FVector Scale{Transform.GetScale3D().GetAbs()};
    if (Transform.ContainsNaN() || Scale.GetMin() <= SMALL_NUMBER || !FMath::IsNearlyEqual(Scale.X, Scale.Y, 0.0001))
    {
        Status = TEXT("Landscape spline component requires a valid transform and uniform horizontal scale.");
        return;
    }
    // Delete tracked points and segments before allocating their replacements.
    RemoveLandscapeSplines();
    Component->SetFlags(RF_Transactional);
    Component->Modify();
    for (const FRoadLandscapeSplineCurve& Curve : Curves)
    {
        ARoadActor* Road{Curve.Road};
        TArray<double> Distances{Curve.StartDistance, Curve.EndDistance};
        for (double Distance = Curve.StartDistance + LandscapeSplinePointSpacingCm; Distance < Curve.EndDistance; Distance += LandscapeSplinePointSpacingCm)
            // Avoid an extra control point immediately before the final endpoint.
            if (Curve.EndDistance - Distance >= LandscapeSplinePointSpacingCm * 0.25)
                Distances.Add(Distance);
        for (int32 Index = 1; Index < Road->RoadSegments.Num(); ++Index)
        {
            FRoadSegment& Segment{Road->RoadSegments[Index]};
            FRoadSegment& PreviousSegment{Road->RoadSegments[Index - 1]};
            // Smooth arc/spiral transitions do not need additional Landscape control points.
            if (Segment.Dist > Curve.StartDistance && Segment.Dist < Curve.EndDistance
                && FMath::Abs(WrapRadian(Segment.StartRadian - PreviousSegment.GetR(PreviousSegment.Length))) > 0.01)
                Distances.Add(Segment.Dist);
        }
        Distances.Sort();
        TArray<double> Samples{};
        for (double Distance : Distances)
            if (Samples.IsEmpty() || Distance - Samples.Last() > 0.01) Samples.Add(Distance);
        ULandscapeSplineControlPoint* Previous = nullptr;
        for (double Distance : Samples)
        {
            const FVector2D XY{Road->GetPos(Distance)};
            const FVector World{Road->GetActorTransform().TransformPosition(FVector{XY.X, XY.Y, Road->GetHeight(Distance)})
                + FVector{0.0, 0.0, LandscapeSplineHeightOffsetCm}};
            ULandscapeSplineControlPoint* Point{NewObject<ULandscapeSplineControlPoint>(Component, NAME_None, RF_Transactional)};
            Point->Location = Transform.InverseTransformPosition(World);
            Point->Rotation = Transform.InverseTransformVector(Road->GetActorTransform().TransformVector(Road->GetDir(Distance))).Rotation();
            const double RoadWidth{FMath::Abs(Road->GetRoadBorder(0)->GetOffset(Distance)
                - Road->GetRoadBorder(1)->GetOffset(Distance))
                * Road->GetActorTransform().TransformVector(Road->GetRight(Distance)).Size()};
            Point->Width = RoadWidth * LandscapeSplineWidthPercent * 0.005 / Scale.X;
            Point->SideFalloff = LandscapeSplineSideFalloffCm / Scale.X;
            Point->EndFalloff = LandscapeSplineSideFalloffCm / Scale.X;
            Point->bRaiseTerrain = true;
            Point->bLowerTerrain = true;
            Component->GetControlPoints().Add(Point);
            GeneratedLandscapeSplinePoints.Add(Point);
            if (Previous)
            {
                ULandscapeSplineSegment* Segment{NewObject<ULandscapeSplineSegment>(Component, NAME_None, RF_Transactional)};
                Segment->Connections[0].ControlPoint = Previous;
                Segment->Connections[1].ControlPoint = Point;
                const float Tangent{static_cast<float>(FVector::Distance(Previous->Location, Point->Location))};
                Segment->Connections[0].TangentLen = Tangent;
                Segment->Connections[1].TangentLen = Tangent;
                Segment->bRaiseTerrain = true;
                Segment->bLowerTerrain = true;
                Previous->ConnectedSegments.Add(FLandscapeSplineConnection{Segment, 0});
                Point->ConnectedSegments.Add(FLandscapeSplineConnection{Segment, 1});
                Segment->AutoFlipTangents();
                Component->GetSegments().Add(Segment);
                GeneratedLandscapeSplineSegments.Add(Segment);
            }
            Previous = Point;
        }
    }
    Component->RebuildAllSplines(false);
    Component->MarkPackageDirty();
    MarkPackageDirty();
    Status = FString::Printf(TEXT("Created %d Landscape spline points and %d segments from %d generated road curves."),
        GeneratedLandscapeSplinePoints.Num(), GeneratedLandscapeSplineSegments.Num(), Curves.Num());
}

void ARoadGenerator::RemoveGeneratedRoadsAndSplines()
{
    check(IsInGameThread());
    if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
    {
        Status = TEXT("Removing generated roads requires an editor world.");
        return;
    }
    if (!IsValid(GeneratedRoadScene) && GeneratedSplines.IsEmpty())
    {
        Status = TEXT("No generated roads or splines to remove.");
        return;
    }
    const FScopedTransaction Transaction{NSLOCTEXT("RoadGeneration", "RemoveGenerated", "Remove generated roads and splines")};
    Modify();
    bool bRemovedNetwork = false;
    if (IsValid(GeneratedRoadScene) && GeneratedRoadScene->GetOwner() == this)
    {
        DestroyGeneratedRoadBuilderScene(*GeneratedRoadScene);
        bRemovedNetwork = true;
    }
    GeneratedRoadScene = nullptr;
    int32 RemovedSplines = 0;
    for (USplineComponent* Spline : GeneratedSplines)
    {
        if (!IsValid(Spline) || Spline->GetOwner() != this) continue;
        Spline->Modify();
        RemoveInstanceComponent(Spline);
        Spline->DestroyComponent();
        ++RemovedSplines;
    }
    GeneratedSplines.Reset();
    MarkPackageDirty();
    Status = FString::Printf(TEXT("Removed %d generated road network and %d preview splines."),
        bRemovedNetwork ? 1 : 0, RemovedSplines);
}

void ARoadGenerator::GenerateRoads()
{
    const auto Paths{PrepareRoadPaths()};
    if (Paths.IsSet()) BuildRoads(Paths.GetValue());
}

void ARoadGenerator::GenerateRoadsFromSplines()
{
    check(IsInGameThread());
    TArray<FRoadSplinePath> Paths{};
    for (USplineComponent* Component : GeneratedSplines)
    {
        const URoadSplineComponent* Spline{Cast<URoadSplineComponent>(Component)};
        if (!IsValid(Spline) || Spline->GetOwner() != this || Spline->OSMNodeIds.Num() != Spline->GetNumberOfSplinePoints())
        {
            Status = TEXT("Regenerate road splines to restore OSM node IDs. Existing roads were kept.");
            return;
        }
        FRoadSplinePath Path{.FeatureId = Spline->OSMWayId, .bClosedLoop = Spline->IsClosedLoop(), .NodeIds = Spline->OSMNodeIds};
        for (int32 Index = 0; Index < Spline->GetNumberOfSplinePoints(); ++Index)
            Path.Points.Add(Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World));
        Paths.Add(MoveTemp(Path));
    }
    BuildRoads(Paths);
}

void ARoadGenerator::BuildRoads(const TArray<FRoadSplinePath>& Paths)
{
	check(IsInGameThread());
	if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
	{
		Status = TEXT("RoadBuilder generation requires an editor world.");
		return;
	}
	if (!IsValid(Preset) || !FMath::IsFinite(Preset->JunctionRadiusCm) || Preset->JunctionRadiusCm < 1.0
		|| !FMath::IsFinite(Preset->SharedNodeMergeDistanceCm) || Preset->SharedNodeMergeDistanceCm < 0.0
		|| !FMath::IsFinite(Preset->RoadWidthScale) || Preset->RoadWidthScale < 0.01
		|| !FMath::IsFinite(Preset->RoadBendRadiusCm) || Preset->RoadBendRadiusCm < 1.0
		|| !FMath::IsFinite(Preset->RoadCurvatureBlend) || Preset->RoadCurvatureBlend < 0.0 || Preset->
		RoadCurvatureBlend > 1.0
		|| !FMath::IsFinite(Preset->HeightSmoothingRangeCm) || Preset->HeightSmoothingRangeCm < 0.0)
	{
		Status = TEXT(
			"Use a valid preset: radii >= 1 cm, width scale >= 0.01, curvature blend 0..1, and merge distance and height smoothing >= 0 cm. Existing roads were kept.");
		return;
	}
	URoadStyle* Style{IsValid(Preset) ? Preset->RoadStyle.LoadSynchronous() : nullptr};
	const TStrongObjectPtr<URoadStyle> ResolvedStyle{
		IsValid(Style) ? ResolveRoadBuilderStyle(*Style, Preset->RoadWidthScale) : nullptr
	};
	if (!ResolvedStyle.IsValid() || !IsUsableRoadBuilderStyle(*ResolvedStyle))
	{
		Status = TEXT(
			"Assign a RoadBuilder Road Style with positive lane widths. Driving lanes need a Lane Shape or a valid RoadBuilder default driving shape.");
		return;
	}
    if (Paths.IsEmpty())
    {
        Status = TEXT("No road paths supplied. Existing roads were kept.");
        return;
    }
    TMap<int64, FVector> SharedPositions{};
    for (const FRoadSplinePath& Path : Paths)
    {
        const int32 Count{Path.Points.Num()};
        if (Count < (Path.bClosedLoop ? 3 : 2) || Path.NodeIds.Num() != Count)
        {
            Status = TEXT("A road path has invalid points or node IDs. Existing roads were kept.");
            return;
        }
        for (int32 Index = 0; Index < Count; ++Index)
        {
            const FVector& Point{Path.Points[Index]};
            if (Point.ContainsNaN())
            {
                Status = TEXT("A road path has invalid coordinates. Existing roads were kept.");
                return;
            }
            const int64 NodeId{Path.NodeIds[Index]};
            if (NodeId > 0)
            {
                if (const FVector* Existing = SharedPositions.Find(NodeId); Existing && !Existing->Equals(Point, 1.0))
                {
                    Status = TEXT("Shared OSM node positions no longer agree. Move shared points together or regenerate.");
                    return;
                }
                SharedPositions.Add(NodeId, Point);
            }
        }
        for (int32 Index = 0; Index < Count - (Path.bClosedLoop ? 0 : 1); ++Index)
            if (FVector2D::Distance(FVector2D{Path.Points[Index]}, FVector2D{Path.Points[(Index + 1) % Count]}) < 0.01)
            {
                Status = TEXT("A road path has coincident horizontal points. Existing roads were kept.");
                return;
            }
        if (Preset->bSmoothRoadCurves)
            for (int32 Index = 0; Index < Count; ++Index)
            {
                if (!Path.bClosedLoop && (Index == 0 || Index == Count - 1)) continue;
                const FVector2D Before{FVector2D{Path.Points[Index] - Path.Points[(Index + Count - 1) % Count]}.GetSafeNormal()};
                const FVector2D After{FVector2D{Path.Points[(Index + 1) % Count] - Path.Points[Index]}.GetSafeNormal()};
                if ((Before | After) < -0.9999)
                {
                    Status = TEXT("A road path reverses direction. Disable smoothing or fix the path. Existing roads were kept.");
                    return;
                }
            }
    }
	const TArray<FRoadSplinePath> SnappedPaths{MergeNearbyRoadBuilderNodes(Paths, Preset->SharedNodeMergeDistanceCm)};
	const TArray<FRoadSplinePath> MergedPaths{MergeRoadBuilderPaths(SnappedPaths)};
	const TArray<FRoadSplinePath> Sections{SplitRoadBuilderPaths(MergedPaths)};
	if (Sections.IsEmpty())
	{
		Status = TEXT("No road sections remain after merging shared nodes. Existing roads were kept.");
		return;
	}
	const FScopedTransaction Transaction{NSLOCTEXT("RoadGeneration", "BuildRoads", "Generate RoadBuilder roads")};
	Modify();
    if (IsValid(GeneratedRoadScene) && GeneratedRoadScene->GetOwner() == this)
        DestroyGeneratedRoadBuilderScene(*GeneratedRoadScene);
    GeneratedRoadScene = nullptr;
	FActorSpawnParameters SpawnParams{};
	SpawnParams.Owner = this;
	SpawnParams.OverrideLevel = GetLevel();
	SpawnParams.ObjectFlags |= RF_Transactional;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ARoadScene* Scene{GetWorld()->SpawnActor<ARoadScene>(ARoadScene::StaticClass(), FTransform::Identity, SpawnParams)};
	if (!Scene)
	{
		Status = TEXT("Could not spawn RoadBuilder scene. Undo generation to restore the previous network.");
		return;
	}
	Scene->SetActorLabel(TEXT("Generated RoadBuilder Network"));
	Scene->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
	TMap<int64, TArray<FRoadBuilderNodeConnection>> Connections{};
	for (const FRoadSplinePath& Section : Sections)
	{
		ARoadActor* Road{
			GetWorld()->SpawnActor<ARoadActor>(ARoadActor::StaticClass(), FTransform::Identity, SpawnParams)
		};
		if (!Road)
		{
			DestroyGeneratedRoadBuilderScene(*Scene);
			Status = TEXT("Could not spawn a road. Undo generation to restore the previous network.");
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
			Connections.FindOrAdd(Section.NodeIds.Last()).Add(FRoadBuilderNodeConnection{
				.Road = Road, .Distance = Road->Length()
			});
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
	GeneratedRoadScene = Scene;
	MarkPackageDirty();
	Status = FString::Printf(
		TEXT(
			"Built %d RoadBuilder road sections and %d junctions from %d paths (%d continuous paths after merging)."),
		Scene->Roads.Num(), Scene->Junctions.Num(), Paths.Num(), MergedPaths.Num());
}

void ARoadGenerator::GenerateOverpassQuery()
{
	check(IsInGameThread());
	const FScopedTransaction Transaction{
		NSLOCTEXT("RoadGeneration", "OverpassQuery", "Generate Overpass road query")
	};
	Modify();
	OverpassQuery.Empty();
	if (!IsValid(LandscapeGenerator) || !IsValid(LandscapeGenerator->HeightmapPreset))
	{
		Status = TEXT("Assign a LandscapeGenerator with a heightmap preset to calculate the query area.");
		return;
	}
	FGeoBounds Bounds{LandscapeGenerator->HeightmapPreset->GetBounds()};
	if (const auto Error = Bounds.ConvertToCRS(TEXT("EPSG:4326")); Error.IsSet())
	{
		Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
		return;
	}
	if (!Bounds.IsValid() || Bounds.MinY < -90.0 || Bounds.MaxY > 90.0
		|| Bounds.MinX < -180.0 || Bounds.MaxX > 180.0)
	{
		Status = TEXT("Query bounds must be a valid latitude/longitude rectangle without crossing the antimeridian.");
		return;
	}
	// Overpass uses south, west, north, east. Round outward to preserve area coverage.
	constexpr double Precision{10000000.0};
	const FString BBox{
		FString::Printf(TEXT("%.7f,%.7f,%.7f,%.7f"),
		                FMath::FloorToDouble(Bounds.MinY * Precision) / Precision,
		                FMath::FloorToDouble(Bounds.MinX * Precision) / Precision,
		                FMath::CeilToDouble(Bounds.MaxY * Precision) / Precision,
		                FMath::CeilToDouble(Bounds.MaxX * Precision) / Precision)
	};
    OverpassQuery = FString::Printf(TEXT(
        "[out:xml][timeout:60];\n"
        "(\n"
        "  way[\"highway\"~\"%s\"](%s);\n"
        "  - (\n"
        "    way[\"bridge\"][\"bridge\"!~\"^(no|false|0)$\"](%s);\n"
        "    way[\"tunnel\"][\"tunnel\"!~\"^(no|false|0)$\"](%s);\n"
        "  );\n"
        ");\n"
        "(._; >;);\n"
        "out body;\n"), *GroundRoadHighwayPattern(), *BBox, *BBox, *BBox);
	MarkPackageDirty();
	Status = TEXT("Overpass query ready for the heightmap preset area. Copy it from Roads | Overpass.");
}
