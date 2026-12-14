#include "RoadGenerator.h"

#include "Pipeline/RoadPipeline.h"
#include "Pipeline/RoadPathClipping.h"
#include "RoadPipelinePreset.h"
#include "RoadSplineComponent.h"
#include "Landscape.h"
#include "LandscapeGenerator.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"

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

void ARoadGenerator::GenerateRoadSplines()
{
    check(IsInGameThread());
    if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
    {
        Status = TEXT("Road generation requires an editor world.");
        return;
    }
    ALandscape* Landscape{IsValid(LandscapeGenerator) ? LandscapeGenerator->SpawnedLandscape.Get() : nullptr};
    if (!IsValid(Preset) || !IsValid(LandscapeGenerator) || LandscapeGenerator->GetWorld() != GetWorld()
        || !IsValid(Landscape) || Landscape->GetWorld() != GetWorld() || LandscapeGenerator->LandscapeCRS.IsEmpty())
    {
        Status = TEXT("Assign a RoadPipelinePreset and LandscapeGenerator with a generated landscape.");
        return;
    }
    if (LandscapeGenerator->bIsRunning || !FMath::IsFinite(Preset->PreviewHeightOffsetCm)
        || Preset->PreviewHeightOffsetCm < 0.0 || LandscapeGenerator->GeographicToLandscape.ContainsNaN()
        || LandscapeGenerator->GeographicToLandscape.GetScale3D().GetAbsMin() <= SMALL_NUMBER)
    {
        Status = TEXT("Wait for landscape generation; use a valid mapping and nonnegative preview offset.");
        return;
    }
    FRoadPipeline Pipeline{};
    if (const auto Error = Pipeline.Configure(*Preset); Error.IsSet())
    {
        Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
        return;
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
        return;
    }
    if (!Pipeline.Output.IsSet())
    {
        Status = TEXT("Road pipeline succeeded without output.");
        return;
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
        Status = TEXT("The referenced landscape has no loaded collision components. Existing splines were kept.");
        return;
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
                    Status = TEXT("A clipped road misses landscape collision. Existing splines were kept.");
                    return;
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
        Status = TEXT("No covered roads found. Check the file, filter and landscape collision. Existing splines were kept.");
        return;
    }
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
    Status = FString::Printf(TEXT("Imported %d roads; %d intersect landscape; created %d splines; skipped %d roads."),
        Pipeline.Output->Num(), CoveredRoads, GeneratedSplines.Num(), Skipped);
}
