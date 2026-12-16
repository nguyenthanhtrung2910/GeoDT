#include "BuildingGenerator.h"

#include "Pipeline/BuildingPipeline.h"
#include "Building.h"
#include "BuildingPipelinePreset.h"
#include "BuildingGenerationPreset.h"
#include "WallGenerationPreset.h"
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

void ABuildingGenerator::LevelFootprint(FBuildingSplineFootprint& Footprint)
{
	double HeightSum{};
	int64 PointCount{};
	auto Accumulate = [&](const FBuildingSplineRing& Ring)
	{
		for (const FVector& Point : Ring.Points) HeightSum += Point.Z;
		PointCount += Ring.Points.Num();
	};
	Accumulate(Footprint.Exterior);
	for (const FBuildingSplineRing& Ring : Footprint.Interiors) Accumulate(Ring);
	if (PointCount == 0) return;

	const double MeanHeight{HeightSum / PointCount};
	auto LevelRing = [MeanHeight](FBuildingSplineRing& Ring)
	{
		for (FVector& Point : Ring.Points) Point.Z = MeanHeight;
		if (Ring.Points.Num() < 3) return;
		const FVector Origin{Ring.Points[0]};
		double SignedDoubleArea{};
		for (int32 Index = 1; Index + 1 < Ring.Points.Num(); ++Index)
		{
			const FVector A{Ring.Points[Index] - Origin};
			const FVector B{Ring.Points[Index + 1] - Origin};
			SignedDoubleArea += A.X * B.Y - A.Y * B.X;
		}
		if (SignedDoubleArea > 0.0)
		{
			// Preserve the first point, which also anchors the spawned actor.
			for (int32 Left = 1, Right = Ring.Points.Num() - 1; Left < Right; ++Left, --Right)
				Ring.Points.Swap(Left, Right);
		}
	};
	LevelRing(Footprint.Exterior);
	for (FBuildingSplineRing& Ring : Footprint.Interiors) LevelRing(Ring);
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

bool ABuildingGenerator::RemoveGeneratedBuildings(int32& DeletedCount)
{
	DeletedCount = 0;
	GeneratedBuildings.RemoveAll([&](ABuilding* Building)
	{
		if (!IsValid(Building) || Building->GetOwner() != this) return true;
		if (!GetWorld()->EditorDestroyActor(Building, true)) return false;
		++DeletedCount;
		return true;
	});

	for (USplineComponent* Spline : GeneratedSplines)
	{
		if (IsValid(Spline) && Spline->GetOwner() == this)
		{
			Spline->Modify();
			RemoveInstanceComponent(Spline);
			Spline->DestroyComponent();
		}
	}
	GeneratedSplines.Reset();
	return GeneratedBuildings.IsEmpty();
}

void ABuildingGenerator::DeleteGeneratedBuildings()
{
	if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor)
	{
		Status = TEXT("Deleting generated buildings requires an editor world.");
		return;
	}
	if (GeneratedBuildings.IsEmpty() && GeneratedSplines.IsEmpty())
	{
		Status = TEXT("No generated buildings to delete.");
		return;
	}
	const FScopedTransaction Transaction{
		NSLOCTEXT("BuildingGeneration", "DeleteGeneratedBuildings", "Delete Generated Buildings")
	};
	Modify();
	int32 DeletedCount{};
	const bool bRemovedAll{RemoveGeneratedBuildings(DeletedCount)};
	Status = FString::Printf(TEXT("Deleted %d generated buildings."), DeletedCount);
	if (!bRemovedAll) Status += TEXT(" Some buildings could not be deleted.");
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
	const bool bUseModularWalls{IsValid(GenerationPreset) && GenerationPreset->HasModularWalls()};
	const UWallGenerationPreset* SelectedWallPreset{
		bUseModularWalls ? GenerationPreset->GetWallPreset(WallPresetIndex) : nullptr
	};
	const double WallFloorHeight{bUseModularWalls ? GenerationPreset->GetWallFloorHeightCm(WallPresetIndex) : 0.0};
	if (bUseModularWalls && (!IsValid(SelectedWallPreset) || !FMath::IsFinite(WallFloorHeight) || WallFloorHeight <=
		0.0))
	{
		Status = FString::Printf(
			TEXT(
				"Wall preset index %d must select a wall preset with a valid mesh and positive floor height. Existing buildings were kept."),
			WallPresetIndex);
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
		LevelFootprint(Footprint);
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
	int32 DeletedCount{};
	if (!RemoveGeneratedBuildings(DeletedCount))
	{
		Status = TEXT("Could not remove all previous buildings. Undo to restore any that were removed.");
		return;
	}
	GeneratedBuildings.Reserve(Prepared.Num());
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
			int32 RemovedPartialCount{};
			RemoveGeneratedBuildings(RemovedPartialCount);
			Status = TEXT("Could not spawn a building. Undo to restore the previous buildings.");
			return;
		}
		Building->SetActorLabel(FString::Printf(TEXT("Building_%lld_Part_%d"), Footprint.FeatureId, Index));
		Building->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
		Building->BuildingHeightCm = Preset->ResolveBuildingHeightCm(Footprint.Attributes);
		Building->BuildingGenerationPreset = GenerationPreset;
		if (bUseModularWalls)
		{
			Building->ImportedWallPresetIndex = WallPresetIndex;
			Building->ImportedNumFloors = Preset->ResolveNumFloors(Footprint.Attributes, WallFloorHeight,
			                                                       DefaultNumFloors);
		}
		Building->SetFootprint(Footprint, bUseModularWalls);
		if (bUseModularWalls && !Building->BuildingMesh->IsVisible()) ++ModularBuildings;
		GeneratedBuildings.Add(Building);
	}
	MarkPackageDirty();
	Status = FString::Printf(TEXT("Created %d building actors; skipped %d uncovered footprints."),
	                         GeneratedBuildings.Num(), Skipped);
	if (bUseModularWalls)
		Status += FString::Printf(TEXT(" Modular walls: %d. Solid fallback: %d."),
		                          ModularBuildings, GeneratedBuildings.Num() - ModularBuildings);
}
