#include "Wall.h"

#include "WallComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DynamicMeshComponent.h"

AWall::AWall()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	Spline = CreateDefaultSubobject<USplineComponent>(TEXT("Spline"));
	Spline->SetupAttachment(GetRootComponent());
	Spline->bInputSplinePointsToConstructionScript = true;
	Spline->ClearSplinePoints(false);
	// 10 m square. Each edge has a start, midpoint and end; corners are shared.
	const FVector Corners[]{
		FVector{0, 0, 0}, FVector{0, 1000, 0},
		FVector{1000, 1000, 0}, FVector{1000, 0, 0}
	};
	for (int32 Edge = 0; Edge < 4; ++Edge)
	{
		Spline->AddSplinePoint(Corners[Edge], ESplineCoordinateSpace::Local, false);
		Spline->AddSplinePoint((Corners[Edge] + Corners[(Edge + 1) % 4]) * 0.5, ESplineCoordinateSpace::Local, false);
	}
	for (int32 Index = 0; Index < 8; ++Index)
		Spline->SetSplinePointType(Index, ESplinePointType::Linear, false);
	Spline->SetClosedLoop(true, true);
	WallComponent = CreateDefaultSubobject<UWallComponent>(TEXT("WallComponent"));
	WallComponent->SetupAttachment(GetRootComponent());
	WallComponent->Spline = Spline;
}

void AWall::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	GenerateWall();
}

void AWall::GenerateWall()
{
	WallComponent->Spline = Spline;
	WallComponent->GenerateWall();
	if (WallComponent->bGenerationSucceeded) RemoveLegacyGeometry();
}

void AWall::ReverseSplineDirection()
{
	WallComponent->Spline = Spline;
	WallComponent->ReverseSplineDirection();
	if (WallComponent->bGenerationSucceeded) RemoveLegacyGeometry();
}

void AWall::PostLoad()
{
	Super::PostLoad();
	if (bLegacySettingsMigrated || !WallMesh_DEPRECATED || !WallComponent) return;
	WallComponent->WallMesh = WallMesh_DEPRECATED;
	WallComponent->PostMesh = PostMesh_DEPRECATED;
	WallComponent->CornerMesh = CornerMesh_DEPRECATED;
	WallComponent->FillerMeshes = FillerMeshes_DEPRECATED;
	WallComponent->WallLengthCm = WallLengthCm_DEPRECATED;
	WallComponent->WallHeightCm = WallHeightCm_DEPRECATED;
	WallComponent->NumFloors = NumFloors_DEPRECATED;
	WallComponent->CornerMergeDistanceCm = CornerMergeDistanceCm_DEPRECATED;
	WallComponent->bDeformCornerMesh = bDeformCornerMesh_DEPRECATED;
	WallComponent->CornerSourceYawDegrees = CornerSourceYawDegrees_DEPRECATED;
	WallComponent->CornerYawOffsetDegrees = CornerYawOffsetDegrees_DEPRECATED;
	WallComponent->FillerGapToleranceCm = FillerGapToleranceCm_DEPRECATED;
	WallComponent->Spline = Spline;
	bLegacySettingsMigrated = true;
}

void AWall::RemoveLegacyGeometry()
{
	// Remove only the previous generator's output once its replacement exists.
	auto DestroyLegacy = [this](UActorComponent* Component)
	{
		if (!IsValid(Component) || Component->GetOwner() != this) return;
		RemoveInstanceComponent(Component);
		Component->DestroyComponent();
	};
	DestroyLegacy(WallInstances_DEPRECATED);
	DestroyLegacy(PostInstances_DEPRECATED);
	DestroyLegacy(CornerInstances_DEPRECATED);
	for (UInstancedStaticMeshComponent* Component : FillerInstances_DEPRECATED) DestroyLegacy(Component);
	for (UDynamicMeshComponent* Component : DeformedCornerComponents_DEPRECATED) DestroyLegacy(Component);
	WallInstances_DEPRECATED = nullptr;
	PostInstances_DEPRECATED = nullptr;
	CornerInstances_DEPRECATED = nullptr;
	FillerInstances_DEPRECATED.Reset();
	DeformedCornerComponents_DEPRECATED.Reset();
}
