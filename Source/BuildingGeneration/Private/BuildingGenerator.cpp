#include "BuildingGenerator.h"

#include "Pipeline/BuildingPipeline.h"
#include "Building.h"
#include "BuildingPipelinePreset.h"
#include "Landscape.h"
#include "LandscapeGenerator.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"
#include "SplineArchitectBuilding.h"
#include "SplineArchitectBuildingFootprintComponent.h"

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
	if (LandscapeGenerator->bIsRunning || !FMath::IsFinite(Preset->PreviewHeightOffsetCm) || Preset->PreviewHeightOffsetCm < 0.0
		|| !FMath::IsFinite(Preset->DefaultBuildingHeightCm) || Preset->DefaultBuildingHeightCm <= 0.0
		|| !FMath::IsFinite(Preset->FloorHeightCm) || Preset->FloorHeightCm <= 0.0
		|| LandscapeGenerator->GeographicToLandscape.ContainsNaN()
		|| LandscapeGenerator->GeographicToLandscape.GetScale3D().GetAbsMin() <= SMALL_NUMBER)
	{
		Status = TEXT("Wait for landscape generation; use valid landscape mapping and a nonnegative preview offset.");
		return;
	}
	FBuildingPipeline Pipeline{};
	if (Preset->bUseSplineArchitect)
	{
		const auto& Row = Preset->SplineArchitectBuildingPreset;
		if (!Row.DataTable || Row.RowName.IsNone() || Row.DataTable->GetRowStruct() != FBuildingPreset::StaticStruct()
			|| !Row.GetRow<FBuildingPreset>(TEXT("GeoSim building import")))
		{
			Status = TEXT("Select a valid Spline Architect Building preset DataTable row.");
			return;
		}
	}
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
		Status = Completion.GetStatus() == EPipelineResultStatus::Cancelled ? TEXT("Cancelled")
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
				if (!ProjectRing(Ring, *Landscape)) { bCovered = false; break; }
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
		Status = TEXT("No covered footprints found. Check the file, filter, landscape coverage and collision. Existing splines were kept.");
		return;
	}
	if (Preset->bUseSplineArchitect && Prepared.ContainsByPredicate([](const FBuildingSplineFootprint& Footprint)
		{ return !Footprint.Interiors.IsEmpty(); }))
	{
		Status = TEXT("Spline Architect import does not yet support courtyard footprints. Existing buildings were kept.");
		return;
	}
	const FScopedTransaction Transaction{NSLOCTEXT("BuildingGeneration", "GenerateSplines", "Generate building splines")};
	Modify();
	TArray<TObjectPtr<ABuilding>> NewBuildings{};
	TArray<TObjectPtr<ASplineArchitectBuilding>> NewArchitectBuildings{};
	for (int32 Index = 0; Index < Prepared.Num(); ++Index)
	{
		const FBuildingSplineFootprint& Footprint{Prepared[Index]};
		if (Preset->bUseSplineArchitect)
		{
			ASplineArchitectBuilding* Architect{SpawnArchitectBuilding(Footprint, Index)};
			if (!Architect)
			{
				for (ASplineArchitectBuilding* Created : NewArchitectBuildings)
					GetWorld()->EditorDestroyActor(Created, true);
				Status = TEXT("Spline Architect actor creation failed. Existing buildings were kept.");
				return;
			}
			NewArchitectBuildings.Add(Architect);
			continue;
		}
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
		Building->SetFootprint(Footprint);
		NewBuildings.Add(Building);
	}
	for (ABuilding* Building : GeneratedBuildings)
		if (IsValid(Building) && Building->GetOwner() == this)
			GetWorld()->EditorDestroyActor(Building, true);
	GeneratedBuildings = MoveTemp(NewBuildings);
	for (ASplineArchitectBuilding* Building : GeneratedArchitectBuildings)
		if (IsValid(Building) && Building->GetOwner() == this)
			GetWorld()->EditorDestroyActor(Building, true);
	GeneratedArchitectBuildings = MoveTemp(NewArchitectBuildings);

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
		GeneratedBuildings.Num() + GeneratedArchitectBuildings.Num(), Skipped);
}

ASplineArchitectBuilding* ABuildingGenerator::SpawnArchitectBuilding(const FBuildingSplineFootprint& Footprint, int32 PartIndex)
{
	const TArray<FVector>& Points{Footprint.Exterior.Points};
	double MeanZ = Points[0].Z;
	double HeightOffsetSum = 0.0;
	for (const FVector& Point : Points) HeightOffsetSum += Point.Z - MeanZ;
	MeanZ += HeightOffsetSum / Points.Num();
	const FVector Location{Points[0].X, Points[0].Y, MeanZ};
	FActorSpawnParameters SpawnParams{};
	SpawnParams.Owner = this;
	SpawnParams.OverrideLevel = GetLevel();
	SpawnParams.ObjectFlags |= RF_Transactional;
	SpawnParams.bDeferConstruction = true;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform Transform{Location};
	ASplineArchitectBuilding* Building{GetWorld()->SpawnActor<ASplineArchitectBuilding>(ASplineArchitectBuilding::StaticClass(), Transform, SpawnParams)};
	if (!Building) return nullptr;
	Building->Modify();
	Building->DataTableBuildingPreset = Preset->SplineArchitectBuildingPreset;
	Building->Seed = PartIndex;
	Building->AutoGridify = false;
	Building->bRenameActorOnBuildingPresetSelection = false;
	// Remove any default outline so only the imported footprint is generated.
	TArray<USplineComponent*> ExistingSplines{};
	Building->GetComponents(ExistingSplines);
	for (USplineComponent* Existing : ExistingSplines) Existing->DestroyComponent();
	USplineArchitectBuildingFootprintComponent* Spline{NewObject<USplineArchitectBuildingFootprintComponent>(Building, TEXT("ImportedFootprint"), RF_Transactional)};
	Spline->SetupAttachment(Building->GetRootComponent());
	Building->AddInstanceComponent(Spline);
	Spline->OnComponentCreated();
	Spline->RegisterComponent();
	Spline->bOverrideHeight = true;
	Spline->HeightMetres = static_cast<float>(Preset->ResolveBuildingHeightCm(Footprint.Attributes) / 100.0);
	Spline->bFitFloorsToHeight = true;
	Spline->bAllowBeyondPresetRange = true;
	Spline->SourceTags = Footprint.Attributes;
	const FString WayId{Footprint.Attributes.FindRef(TEXT("osm_way_id"))};
	const FString RelationId{Footprint.Attributes.FindRef(TEXT("osm_id"))};
	Spline->SourceIdentity = !WayId.IsEmpty() ? TEXT("way/") + WayId : TEXT("relation/") + RelationId;
	// Spline Architect expects clockwise footprints in world XY.
	// Subtract a nearby origin to keep the signed-area calculation precise.
	const FVector Origin{Points[0]};
	double TwiceArea = 0.0;
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FVector A{Points[Index] - Origin};
		const FVector B{Points[(Index + 1) % Points.Num()] - Origin};
		TwiceArea += A.X * B.Y - A.Y * B.X;
	}
	Spline->ClearSplinePoints(false);
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		// Keep the first corner/pivot fixed while reversing counterclockwise input.
		const int32 SourceIndex{TwiceArea > 0.0 && Index > 0 ? Points.Num() - Index : Index};
		const FVector Point{Points[SourceIndex].X, Points[SourceIndex].Y, MeanZ};
		Spline->AddSplinePoint(Point, ESplineCoordinateSpace::World, false);
		Spline->SetSplinePointType(Index, ESplinePointType::Linear, false);
	}
	Spline->SetClosedLoop(true, true);
	Building->EditorSetGenerationSpline(Spline);
	Building->FinishSpawning(Transform);
	Building->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
	Building->SetActorLabel(FString::Printf(TEXT("SA_Building_%lld_Part_%d"), Footprint.FeatureId, PartIndex));
	Building->ForceRegenerateTree();
	Building->MarkPackageDirty();
	return Building;
}
