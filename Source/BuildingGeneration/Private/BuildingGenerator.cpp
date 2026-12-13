#include "BuildingGenerator.h"

#include "BuildingPipeline.h"
#include "Building.h"
#include "LandscapeGenerator.h"
#include "Landscape.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"

ABuildingGenerator::ABuildingGenerator()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	OSMFile.FilePath = TEXT("C:/Users/snowmen/Downloads/building.osm");
}

bool ABuildingGenerator::ProjectRing(FBuildingSplineRing& Ring, const ALandscape& Landscape) const
{
	const FTransform LandscapeTransform{Landscape.GetActorTransform()};
	const FCollisionQueryParams Query{SCENE_QUERY_STAT(BuildingFootprint), true};
	for (FVector& Point : Ring.Points)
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
				Point = Hit.ImpactPoint + Hit.ImpactNormal * PreviewHeightOffsetCm;
				bHit = true;
				break;
			}
		}
		if (!bHit)
			return false;
	}
	return true;
}

void ABuildingGenerator::GenerateBuildingSplines()
{
	check(IsInGameThread());
	if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
	{
		Status = TEXT("Building generation requires an editor world.");
		return;
	}
	ALandscape* Landscape{IsValid(LandscapeGenerator) ? LandscapeGenerator->SpawnedLandscape.Get() : nullptr};
	if (!IsValid(Landscape) || Landscape->GetWorld() != GetWorld() || LandscapeGenerator->LandscapeCRS.IsEmpty())
	{
		Status = TEXT("Assign a landscape generator and generate its landscape to store geographic placement.");
		return;
	}
	if (LandscapeGenerator->bIsRunning || !FMath::IsFinite(PreviewHeightOffsetCm) || PreviewHeightOffsetCm < 0.0)
	{
		Status = TEXT("Wait for landscape generation and use a finite, nonnegative preview offset.");
		return;
	}
	FBuildingPipeline Pipeline{};
	Pipeline.Params = FBuildingImportParams{
		.FilePath = OSMFile.FilePath, .LayerName = LayerName, .AttributeFilter = AttributeFilter,
		.TargetCRS = LandscapeGenerator->LandscapeCRS, .Origin = LandscapeGenerator->GeographicOrigin};
	FBuildingPipelineResult Result{Pipeline.Run()};
	if (!Result.IsSuccess())
	{
		Status = Result.Error->Code.ToString() + TEXT(": ") + Result.Error->Message;
		return;
	}
	TArray<FBuildingSplineFootprint> Prepared{};
	int32 Skipped = 0;
	for (FBuildingSplineFootprint& Footprint : Result.Footprints)
	{
		bool bCovered{ProjectRing(Footprint.Exterior, *Landscape)};
		if (bCovered)
		{
			for (FBuildingSplineRing& Ring : Footprint.Interiors)
				if (!ProjectRing(Ring, *Landscape)) { bCovered = false; break; }
		}
		if (!bCovered)
		{
			if (!bSkipUncoveredBuildings)
			{
				Status = TEXT("A footprint misses landscape collision. Existing splines were kept.");
				return;
			}
			++Skipped;
			continue;
		}
		Prepared.Add(MoveTemp(Footprint));
	}
	if (Prepared.IsEmpty())
	{
		Status = TEXT("No covered footprints found. Check the file, filter, landscape coverage and collision. Existing splines were kept.");
		return;
	}
	const FScopedTransaction Transaction{NSLOCTEXT("BuildingGeneration", "GenerateSplines", "Generate building splines")};
	Modify();
	TArray<TObjectPtr<ABuilding>> NewBuildings{};
	for (int32 Index = 0; Index < Prepared.Num(); ++Index)
	{
		const FBuildingSplineFootprint& Footprint{Prepared[Index]};
		FActorSpawnParameters SpawnParams{};
		SpawnParams.Owner = this;
		SpawnParams.OverrideLevel = GetLevel();
		SpawnParams.ObjectFlags |= RF_Transactional;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		const FTransform Transform{Footprint.Exterior.Points[0]};
		ABuilding* Building{GetWorld()->SpawnActor<ABuilding>(ABuilding::StaticClass(), Transform, SpawnParams)};
		if (!Building)
		{
			for (ABuilding* Created : NewBuildings)
				GetWorld()->EditorDestroyActor(Created, true);
			Status = TEXT("Could not spawn a building. Existing buildings were kept.");
			return;
		}
		Building->SetActorLabel(FString::Printf(TEXT("Building_%lld_Part_%d"), Footprint.FeatureId, Index));
		Building->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
		Building->SetFootprint(Footprint);
		NewBuildings.Add(Building);
	}
	for (ABuilding* Building : GeneratedBuildings)
		if (IsValid(Building) && Building->GetOwner() == this)
			GetWorld()->EditorDestroyActor(Building, true);
	GeneratedBuildings = MoveTemp(NewBuildings);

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
	MarkPackageDirty();
	Status = FString::Printf(TEXT("Created %d building actors; skipped %d uncovered footprints."),
		GeneratedBuildings.Num(), Skipped);
}
