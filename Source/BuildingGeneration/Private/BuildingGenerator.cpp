#include "BuildingGenerator.h"

#include "Pipeline/BuildingPipeline.h"
#include "Building.h"
#include "BuildingPipelinePreset.h"
#include "WallComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Landscape.h"
#include "LandscapeGenerator.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"

ABuildingGenerator::ABuildingGenerator()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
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
				Point = Hit.ImpactPoint + Hit.ImpactNormal * Preset->PreviewHeightOffsetCm;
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
	if (!IsValid(Preset) || !IsValid(LandscapeGenerator) || LandscapeGenerator->GetWorld() != GetWorld()
		|| !IsValid(Landscape) || Landscape->GetWorld() != GetWorld() || LandscapeGenerator->LandscapeCRS.IsEmpty())
	{
		Status = TEXT("Assign a BuildingPipelinePreset and LandscapeGenerator with a generated landscape.");
		return;
	}
	if (LandscapeGenerator->bIsRunning || !FMath::IsFinite(Preset->PreviewHeightOffsetCm) || Preset->
		PreviewHeightOffsetCm < 0.0
		|| !FMath::IsFinite(Preset->DefaultBuildingHeightCm) || Preset->DefaultBuildingHeightCm <= 0.0
		|| !FMath::IsFinite(Preset->FloorHeightCm) || Preset->FloorHeightCm <= 0.0
		|| LandscapeGenerator->GeographicToLandscape.ContainsNaN()
		|| LandscapeGenerator->GeographicToLandscape.GetScale3D().GetAbsMin() <= SMALL_NUMBER)
	{
		Status = TEXT("Wait for landscape generation; use valid landscape mapping and a nonnegative preview offset.");
		return;
	}
	FBuildingPipeline Pipeline{};
	if (const auto Error = Pipeline.Configure(*Preset); Error.IsSet())
	{
		Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
		return;
	}
	Pipeline.Params.TargetCRS = LandscapeGenerator->LandscapeCRS;
	Pipeline.Params.Origin = LandscapeGenerator->GeographicOrigin;
	const auto Completion{Pipeline.Run(FBlockContext{})};
	if (Completion.GetStatus() != EPipelineResultStatus::Success)
	{
		Status = Completion.GetStatus() == EPipelineResultStatus::Cancelled
			         ? TEXT("Cancelled")
			         : Completion.GetError().Code.ToString() + TEXT(": ") + Completion.GetError().Message;
		return;
	}
	if (!Pipeline.Output.IsSet())
	{
		Status = TEXT("Building pipeline succeeded without producing output.");
		return;
	}
	TArray<FBuildingSplineFootprint>& Footprints{Pipeline.Output.GetValue()};
	TArray<FBuildingSplineFootprint> Prepared{};
	int32 Skipped = 0;
	for (FBuildingSplineFootprint& Footprint : Footprints)
	{
		bool bCovered{ProjectRing(Footprint.Exterior, *Landscape)};
		if (bCovered)
		{
			for (FBuildingSplineRing& Ring : Footprint.Interiors)
				if (!ProjectRing(Ring, *Landscape))
				{
					bCovered = false;
					break;
				}
		}
		if (!bCovered)
		{
			if (!Preset->bSkipUncoveredBuildings)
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
		Status = TEXT(
			"No covered footprints found. Check the file, filter, landscape coverage and collision. Existing splines were kept.");
		return;
	}
	const FScopedTransaction Transaction{
		NSLOCTEXT("BuildingGeneration", "GenerateSplines", "Generate building splines")
	};
	Modify();
	TArray<TObjectPtr<ABuilding>> NewBuildings{};
	const bool bUseModularWalls{IsValid(Preset->WallMesh)};
	int32 ModularBuildings{};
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
		Building->BuildingHeightCm = Preset->ResolveBuildingHeightCm(Footprint.Attributes);
		if (bUseModularWalls && !Building->WallLayers.IsEmpty())
			Preset->ConfigureWallLayer(*Building->WallLayers[0], Building->BuildingHeightCm);
		Building->SetFootprint(Footprint, bUseModularWalls);
		if (bUseModularWalls && !Building->BuildingMesh->IsVisible()) ++ModularBuildings;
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
	if (bUseModularWalls)
		Status += FString::Printf(TEXT(" Modular walls: %d. Solid fallback: %d."),
			ModularBuildings, GeneratedBuildings.Num() - ModularBuildings);
}
