#include "Building.h"

#include "Pipeline/BuildingPipeline.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/Material.h"
#include "WallComponent.h"
#include "ScopedTransaction.h"

ABuilding::ABuilding()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	FootprintSpline = CreateDefaultSubobject<USplineComponent>(TEXT("FootprintSpline"));
	FootprintSpline->SetupAttachment(GetRootComponent());
	FootprintSpline->SetClosedLoop(true);
	FootprintSpline->bInputSplinePointsToConstructionScript = true;
	FootprintSpline->ClearSplinePoints(false);
	const FVector Corners[]{FVector{0, 0, 0}, FVector{0, 1000, 0}, FVector{1000, 1000, 0}, FVector{1000, 0, 0}};
	for (int32 Index = 0; Index < 4; ++Index)
	{
		FootprintSpline->AddSplinePoint(Corners[Index], ESplineCoordinateSpace::Local, false);
		FootprintSpline->SetSplinePointType(Index, ESplinePointType::Linear, false);
	}
	FootprintSpline->UpdateSpline();
	UWallComponent* Layer{CreateDefaultSubobject<UWallComponent>(TEXT("WallLayer"))};
	Layer->SetupAttachment(GetRootComponent());
	Layer->Spline = FootprintSpline;
	WallLayers.Add(Layer);
	BuildingMesh = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("BuildingMesh"));
	BuildingMesh->SetupAttachment(GetRootComponent());
	BuildingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BuildingMesh->ConfigureMaterialSet({UMaterial::GetDefaultMaterial(MD_Surface)});
}

void ABuilding::FillSpline(USplineComponent& Spline, const FBuildingSplineRing& Ring)
{
	Spline.Modify();
	Spline.ClearSplinePoints(false);
	for (int32 Index = 0; Index < Ring.Points.Num(); ++Index)
	{
		Spline.AddSplinePoint(Ring.Points[Index], ESplineCoordinateSpace::World, false);
		Spline.SetSplinePointType(Index, ESplinePointType::Linear, false);
	}
	Spline.SetClosedLoop(true, false);
	Spline.UpdateSpline();
}

void ABuilding::SetFootprint(const FBuildingSplineFootprint& Footprint, bool bPreferModularWalls)
{
	Modify();
	FeatureId = Footprint.FeatureId;
	Attributes = Footprint.Attributes;
	FillSpline(*FootprintSpline, Footprint.Exterior);
	for (USplineComponent* Spline : CourtyardSplines)
	{
		if (IsValid(Spline))
		{
			Spline->Modify();
			RemoveInstanceComponent(Spline);
			Spline->DestroyComponent();
		}
	}
	CourtyardSplines.Reset();
	for (const FBuildingSplineRing& Ring : Footprint.Interiors)
	{
		USplineComponent* Spline{NewObject<USplineComponent>(this, NAME_None, RF_Transactional)};
		Spline->SetupAttachment(GetRootComponent());
		AddInstanceComponent(Spline);
		Spline->OnComponentCreated();
		Spline->RegisterComponent();
		Spline->ComponentTags.Add(TEXT("Courtyard"));
		FillSpline(*Spline, Ring);
		CourtyardSplines.Add(Spline);
	}
	MarkPackageDirty();
	GenerateWallLayers();
	const bool bHasModularPanels{bPreferModularWalls && WallLayers.ContainsByPredicate([](const UWallComponent* Layer)
	{
		return IsValid(Layer) && Layer->bGenerationSucceeded
			&& (Layer->WallInstances->GetInstanceCount() > 0 || !Layer->FillerInstances.IsEmpty());
	})};
	if (bPreferModularWalls)
	{
		if (!bHasModularPanels)
			for (UWallComponent* Layer : WallLayers)
				if (IsValid(Layer)) Layer->ClearGeneratedGeometry();
		BuildingMesh->SetVisibility(!bHasModularPanels);
		BuildingMesh->SetHiddenInGame(bHasModularPanels);
	}
	if (!bHasModularPanels) GenerateBuildingMesh();
}

void ABuilding::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	GenerateWallLayers();
}

void ABuilding::AddWallLayer()
{
	const FScopedTransaction Transaction{NSLOCTEXT("BuildingGeneration", "AddWallLayer", "Add Building Wall Layer")};
	Modify();
	UWallComponent* Layer{NewObject<UWallComponent>(this, NAME_None, RF_Transactional)};
	Layer->SetupAttachment(GetRootComponent());
	Layer->Spline = FootprintSpline;
	AddInstanceComponent(Layer);
	Layer->OnComponentCreated();
	Layer->RegisterComponent();
	WallLayers.Add(Layer);
	GenerateWallLayers();
}

void ABuilding::RemoveLastWallLayer()
{
	if (WallLayers.IsEmpty()) return;
	const FScopedTransaction Transaction{NSLOCTEXT("BuildingGeneration", "RemoveWallLayer", "Remove Building Wall Layer")};
	Modify();
	UWallComponent* Layer{WallLayers.Pop()};
	if (IsValid(Layer) && Layer->GetOwner() == this)
	{
		Layer->Modify();
		RemoveInstanceComponent(Layer);
		Layer->DestroyComponent();
	}
	GenerateWallLayers();
}

void ABuilding::GenerateWallLayers()
{
	TSet<UWallComponent*> Seen{};
	double BaseHeight{};
	bool bFailed{};
	int32 Generated{};
	// Clear all layers first, including entries removed from the ordered array.
	TArray<UWallComponent*> OwnedLayers{};
	GetComponents(OwnedLayers);
	for (UWallComponent* Layer : OwnedLayers) Layer->ClearGeneratedGeometry();
	for (UWallComponent* Layer : WallLayers)
	{
		if (!IsValid(Layer) || Layer->GetOwner() != this || Seen.Contains(Layer))
		{
			WallLayerStatus = TEXT("Wall Layers must contain unique components owned by this building.");
			bFailed = true;
			break;
		}
		Seen.Add(Layer);
		Layer->Spline = FootprintSpline;
		Layer->BaseHeightOffsetCm = BaseHeight;
		const double Height{Layer->GetStackHeightCm()};
		if (!FMath::IsFinite(Height) || Height <= 0.0 || !FMath::IsFinite(BaseHeight + Height))
		{
			WallLayerStatus = FString::Printf(TEXT("Layer %d: assign a wall mesh and positive finite height/floor count."), Generated + 1);
			bFailed = true;
			break;
		}
		Layer->GenerateWall();
		if (!Layer->bGenerationSucceeded)
		{
			WallLayerStatus = FString::Printf(TEXT("Layer %d: %s"), Generated + 1, *Layer->Status);
			bFailed = true;
			break;
		}
		BaseHeight += Height;
		++Generated;
	}
	if (bFailed)
	{
		for (UWallComponent* Layer : OwnedLayers) Layer->ClearGeneratedGeometry();
		return;
	}
	WallLayerStatus = FString::Printf(TEXT("Generated %d wall layers; total height %.2f cm."), Generated, BaseHeight);
}
