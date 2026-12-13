#include "Building.h"

#include "Pipeline/BuildingPipeline.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Materials/Material.h"

ABuilding::ABuilding()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	FootprintSpline = CreateDefaultSubobject<USplineComponent>(TEXT("FootprintSpline"));
	FootprintSpline->SetupAttachment(GetRootComponent());
	FootprintSpline->SetClosedLoop(true);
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

void ABuilding::SetFootprint(const FBuildingSplineFootprint& Footprint)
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
	GenerateBuildingMesh();
}
