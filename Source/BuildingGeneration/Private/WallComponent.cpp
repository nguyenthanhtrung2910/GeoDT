#include "WallComponent.h"
#include "GameFramework/Actor.h"
#include "Building.h"

#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "CompGeom/Delaunay2.h"
#include "Materials/Material.h"
#include "UDynamicMesh.h"

UWallComponent::UWallComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UWallComponent::GenerateWall()
{
	const FWallGenerationSettings Settings{ResolveSettings()};
	using namespace UE::Geometry;
	bGenerationSucceeded = false;
	ClearGeneratedGeometry();
	if (!IsValid(GetOwner()) || !IsValid(Spline) || Spline->GetOwner() != GetOwner())
	{
		Status = TEXT("Assign a spline owned by this component's actor.");
		return;
	}
	if (!FMath::IsFinite(BaseHeightOffsetCm))
	{
		Status = TEXT("Layer base height must be finite.");
		return;
	}
	auto CreateInstances = [&](TObjectPtr<UInstancedStaticMeshComponent>& Component)
	{
		if (!IsValid(Component))
		{
			Component = NewObject<UInstancedStaticMeshComponent>(GetOwner(), NAME_None, RF_Transactional);
			Component->SetupAttachment(this);
			GetOwner()->AddInstanceComponent(Component);
			Component->OnComponentCreated();
			Component->RegisterComponent();
		}
	};
	CreateInstances(WallInstances);
	CreateInstances(PostInstances);
	CreateInstances(CornerInstances);
	WallInstances->SetStaticMesh(Settings.WallMesh);
	PostInstances->SetStaticMesh(Settings.PostMesh);
	CornerInstances->SetStaticMesh(Settings.CornerMesh);
	RunCount = 0;
	if (Settings.NumFloors < 1)
	{
		Status = TEXT("Num Floors must be at least one.");
		return;
	}
	const int32 PanelLimit{100000 / Settings.NumFloors};
	if (!FMath::IsFinite(Settings.CornerMergeDistanceCm) || Settings.CornerMergeDistanceCm < 0.0)
	{
		Status = TEXT("Corner merge distance must be finite and nonnegative.");
		return;
	}
	if (!FMath::IsFinite(Settings.WallLengthCm) || Settings.WallLengthCm < 0.0
		|| !FMath::IsFinite(Settings.WallHeightCm) || Settings.WallHeightCm < 0.0)
	{
		Status = TEXT("Wall panel length and height must be finite and nonnegative.");
		return;
	}
	if (!FMath::IsFinite(Settings.FillerGapToleranceCm) || Settings.FillerGapToleranceCm < 0.0)
	{
		Status = TEXT("Filler gap tolerance must be finite and nonnegative.");
		return;
	}
	if (!IsValid(Settings.WallMesh))
	{
		Status = TEXT("Assign a wall panel mesh.");
		return;
	}
	const double FloorHeight{
		Settings.WallHeightCm > 0.0 ? Settings.WallHeightCm : Settings.WallMesh->GetBoundingBox().GetSize().Z
	};
	if (Settings.NumFloors > 1 && (!FMath::IsFinite(FloorHeight) || FloorHeight <= UE_DOUBLE_SMALL_NUMBER
		|| !FMath::IsFinite(FloorHeight * (Settings.NumFloors - 1))))
	{
		Status = TEXT("Stacking floors needs a positive finite wall height and finite total Z offset.");
		return;
	}
	FVector CornerAnchor{};
	FVector CornerScale{FVector::OneVector};
	FDynamicMesh3 CornerSource{};
	if (IsValid(Settings.CornerMesh))
	{
		const FBox MeshBounds{Settings.CornerMesh->GetBoundingBox()};
		if (!MeshBounds.IsValid || MeshBounds.Min.ContainsNaN() || MeshBounds.Max.ContainsNaN() || (!Settings.
			bDeformCornerMesh && !FMath::IsFinite(Settings.CornerYawOffsetDegrees)))
		{
			Status = TEXT("Corner mesh bounds and yaw offset must be finite.");
			return;
		}
		CornerAnchor = FVector{MeshBounds.GetCenter().X, MeshBounds.GetCenter().Y, MeshBounds.Min.Z};
		if (Settings.bDeformCornerMesh && !PrepareCornerSource(CornerSource, Settings)) return;
		if (!Settings.bDeformCornerMesh && Settings.WallHeightCm > 0.0)
		{
			const double MeshHeight{MeshBounds.GetSize().Z};
			if (MeshHeight <= UE_DOUBLE_SMALL_NUMBER)
			{
				Status = TEXT("Corner mesh needs positive height.");
				return;
			}
			CornerScale.Z = Settings.WallHeightCm / MeshHeight;
		}
	}
	FVector PostAnchor{};
	FVector PostScale{FVector::OneVector};
	if (IsValid(Settings.PostMesh))
	{
		const FBox MeshBounds{Settings.PostMesh->GetBoundingBox()};
		if (!MeshBounds.IsValid || MeshBounds.Min.ContainsNaN() || MeshBounds.Max.ContainsNaN())
		{
			Status = TEXT("Post mesh needs finite bounds.");
			return;
		}
		PostAnchor = FVector{MeshBounds.GetCenter().X, MeshBounds.GetCenter().Y, MeshBounds.Min.Z};
		if (Settings.WallHeightCm > 0.0)
		{
			if (MeshBounds.GetSize().Z <= UE_DOUBLE_SMALL_NUMBER)
			{
				Status = TEXT("Post mesh needs positive height.");
				return;
			}
			PostScale.Z = Settings.WallHeightCm / MeshBounds.GetSize().Z;
		}
	}
	TArray<FTransform> PostPlacements{};
	TSet<FVector> PostLocations{};
	auto AddPost = [&](const FVector& Position, const FVector& Direction)
	{
		if (!IsValid(Settings.PostMesh)) return;
		// Snap only the lookup key to avoid duplicate posts at coincident joins.
		const FVector Key{
			FMath::GridSnap(Position.X, 0.001), FMath::GridSnap(Position.Y, 0.001), FMath::GridSnap(Position.Z, 0.001)
		};
		if (PostLocations.Contains(Key)) return;
		PostLocations.Add(Key);
		const FQuat Rotation{FRotator{0.0, Direction.Rotation().Yaw, 0.0}.Quaternion()};
		PostPlacements.Add(FTransform{Rotation, Position - Rotation.RotateVector(PostAnchor * PostScale), PostScale});
	};
	TArray<UStaticMesh*> Meshes{Settings.WallMesh};
	for (UStaticMesh* Mesh : Settings.FillerMeshes)
		if (IsValid(Mesh) && !Meshes.Contains(Mesh)) Meshes.Add(Mesh);
	TArray<double> Lengths{};
	TArray<TArray<FTransform>> Placements{};
	for (UStaticMesh* Mesh : Meshes)
	{
		const FBox MeshBounds{Mesh->GetBoundingBox()};
		const double Length{MeshBounds.GetSize().X};
		if (!MeshBounds.IsValid || MeshBounds.Min.ContainsNaN() || MeshBounds.Max.ContainsNaN()
			|| !FMath::IsFinite(Length) || Length <= UE_DOUBLE_SMALL_NUMBER)
		{
			Status = TEXT("Every panel mesh needs finite bounds and a positive local X length.");
			return;
		}
		Lengths.Add(Mesh == Settings.WallMesh && Settings.WallLengthCm > 0.0 ? Settings.WallLengthCm : Length);
		if (Settings.WallHeightCm > 0.0 && MeshBounds.GetSize().Z <= UE_DOUBLE_SMALL_NUMBER)
		{
			Status = TEXT("Every panel mesh needs positive height.");
			return;
		}
		Placements.Emplace();
	}
	const FTransform SplineToInstances{
		Spline->GetComponentTransform().GetRelativeTransform(WallInstances->GetComponentTransform())
	};
	TArray<FVector> Points{};
	for (int32 Index = 0; Index < Spline->GetNumberOfSplinePoints(); ++Index)
	{
		const FVector Point{
			SplineToInstances.TransformPosition(Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::Local))
			+ FVector{0, 0, BaseHeightOffsetCm}
		};
		if (Point.ContainsNaN())
		{
			Status = TEXT("Spline contains invalid coordinates.");
			return;
		}
		if (Points.IsEmpty() || !Points.Last().Equals(Point, 0.001)) Points.Add(Point);
	}
	const bool bClosed{Spline->IsClosedLoop()};
	if (bClosed && Points.Num() > 1 && Points[0].Equals(Points.Last(), 0.001)) Points.Pop();
	// Remove only forward collinear interior vertices; preserve bends, reversals and open endpoints.
	bool bRemoved = true;
	while (bRemoved && Points.Num() > 2)
	{
		bRemoved = false;
		for (int32 Index = bClosed ? 0 : 1; Index < Points.Num() - (bClosed ? 0 : 1); ++Index)
		{
			const FVector A{Points[Index] - Points[(Index + Points.Num() - 1) % Points.Num()]};
			const FVector B{Points[(Index + 1) % Points.Num()] - Points[Index]};
			if (FVector::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()) > 1.0 - 1.e-10)
			{
				Points.RemoveAt(Index);
				bRemoved = true;
				break;
			}
		}
	}
	MergeNearbyBends(Points, bClosed, Settings.CornerMergeDistanceCm);
	if (Settings.bReverseSplineDirection)
	{
		// Reverse the simplified layout, retaining the seam on closed loops.
		for (int32 Left{bClosed && Points.Num() >= 3 ? 1 : 0}, Right{Points.Num() - 1}; Left < Right; ++Left, --Right)
			Points.Swap(Left, Right);
	}
	const int32 Runs{bClosed && Points.Num() >= 3 ? Points.Num() : FMath::Max(Points.Num() - 1, 0)};
	TArray<FTransform> CornerPlacements{};
	TArray<FDynamicMesh3> DeformedCorners{};
	TArray<FVector2D> CornerArmLengths{};
	CornerArmLengths.Init(FVector2D::ZeroVector, Points.Num());
	TArray<FVector2D> CornerExtensions{};
	CornerExtensions.Init(FVector2D::ZeroVector, Points.Num());
	TArray<int32> CornerAtPoint{};
	CornerAtPoint.Init(INDEX_NONE, Points.Num());
	if (IsValid(Settings.CornerMesh) && Points.Num() >= 3)
	{
		for (int32 Index = bClosed ? 0 : 1; Index < Points.Num() - (bClosed ? 0 : 1); ++Index)
		{
			if (Settings.bDeformCornerMesh)
			{
				FDynamicMesh3& Mesh{DeformedCorners.Emplace_GetRef(CornerSource)};
				const FVector Incoming{Points[Index] - Points[(Index + Points.Num() - 1) % Points.Num()]};
				const FVector Outgoing{Points[(Index + 1) % Points.Num()] - Points[Index]};
				if (!DeformCorner(Mesh, Incoming, Outgoing, FVector2D::ZeroVector, CornerArmLengths[Index],
				                  Settings.WallHeightCm)) return;
				CornerAtPoint[Index] = CornerPlacements.Add(FTransform{
					FQuat::Identity, Points[Index], FVector::OneVector
				});
				continue;
			}
			const FVector PreviousArm{
				(Points[(Index + Points.Num() - 1) % Points.Num()] - Points[Index]).GetSafeNormal2D()
			};
			const FVector NextArm{(Points[(Index + 1) % Points.Num()] - Points[Index]).GetSafeNormal2D()};
			// Fall back to the outgoing arm when horizontal projection has no bisector.
			FVector Bisector{(PreviousArm + NextArm).GetSafeNormal()};
			if (Bisector.IsNearlyZero()) Bisector = NextArm;
			const FQuat Rotation{
				FRotator{0.0, Bisector.Rotation().Yaw + Settings.CornerYawOffsetDegrees, 0.0}.Quaternion()
			};
			CornerAtPoint[Index] = CornerPlacements.Add(FTransform{
				Rotation, Points[Index] - Rotation.RotateVector(CornerAnchor * CornerScale), CornerScale
			});
		}
	}
	int32 TotalPanels = 0;
	double TotalGap = 0.0;
	// Maximum extent of a transformed box along an arm, relative to its spline anchor.
	auto Reach = [](const FBox& MeshBounds, const FTransform& Transform, const FVector& Direction)
	{
		const FVector Extent{MeshBounds.GetExtent()};
		return FVector::DotProduct(Transform.TransformPosition(MeshBounds.GetCenter()), Direction)
			+ FMath::Abs(FVector::DotProduct(Transform.TransformVector(FVector{Extent.X, 0, 0}), Direction))
			+ FMath::Abs(FVector::DotProduct(Transform.TransformVector(FVector{0, Extent.Y, 0}), Direction))
			+ FMath::Abs(FVector::DotProduct(Transform.TransformVector(FVector{0, 0, Extent.Z}), Direction));
	};
	for (int32 Run = 0; Run < Runs; ++Run)
	{
		const int32 EndIndex{(Run + 1) % Points.Num()};
		const FVector Delta{Points[EndIndex] - Points[Run]};
		const double RunLength{Delta.Size()};
		if (!FMath::IsFinite(RunLength))
		{
			Status = TEXT("Spline length is invalid.");
			return;
		}
		if (RunLength <= UE_DOUBLE_SMALL_NUMBER) continue;
		const FVector Direction{Delta / RunLength};
		const FQuat Rotation{FRotationMatrix::MakeFromX(Direction).ToQuat()};
		double PostForward{};
		double PostBackward{};
		if (IsValid(Settings.PostMesh))
		{
			const FQuat PostRotation{FRotator{0.0, Direction.Rotation().Yaw, 0.0}.Quaternion()};
			const FTransform PostTransform{PostRotation, -PostRotation.RotateVector(PostAnchor * PostScale), PostScale};
			PostForward = Reach(Settings.PostMesh->GetBoundingBox(), PostTransform, Direction);
			PostBackward = Reach(Settings.PostMesh->GetBoundingBox(), PostTransform, -Direction);
		}
		const double PostWidth{FMath::Max(0.0, PostForward + PostBackward)};
		auto CornerReach = [&](int32 PointIndex, const FVector& Arm, bool bOutgoing)
		{
			if (CornerAtPoint[PointIndex] == INDEX_NONE) return 0.0;
			if (Settings.bDeformCornerMesh) return bOutgoing
				                                       ? CornerArmLengths[PointIndex].Y
				                                       : CornerArmLengths[PointIndex].X;
			FTransform Transform{CornerPlacements[CornerAtPoint[PointIndex]]};
			Transform.AddToTranslation(-Points[PointIndex]);
			return FMath::Max(0.0, Reach(Settings.CornerMesh->GetBoundingBox(), Transform, Arm));
		};
		const double StartTrim{!bClosed && Run == 0 ? FMath::Max(0.0, PostForward) : CornerReach(Run, Direction, true)};
		const double EndTrim{
			!bClosed && Run == Runs - 1 ? FMath::Max(0.0, PostBackward) : CornerReach(EndIndex, -Direction, false)
		};
		const double Length{FMath::Max(0.0, RunLength - StartTrim - EndTrim)};
		if (Settings.bDeformCornerMesh && (CornerAtPoint[Run] != INDEX_NONE || CornerAtPoint[EndIndex] != INDEX_NONE)
			&& StartTrim + EndTrim > RunLength + 0.001)
		{
			Status = TEXT(
				"Corner wings are too wide for an adjacent spline run. Increase its length or use a narrower corner strip.");
			return;
		}
		if (Length <= UE_DOUBLE_SMALL_NUMBER) continue;
		const FVector Start{Points[Run] + Direction * StartTrim};
		// Charge a post for every panel, then credit the absent trailing post.
		const double Budget{Length + PostWidth};
		const double CountValue{FMath::FloorToDouble(Budget / (Lengths[0] + PostWidth) + 1.e-8)};
		if (CountValue > PanelLimit - TotalPanels)
		{
			Status = TEXT("Wall exceeds the 100,000 panel limit including all floors.");
			return;
		}
		const int32 MainCount{static_cast<int32>(CountValue)};
		const double Remainder{FMath::Max(0.0, Budget - MainCount * (Lengths[0] + PostWidth))};
		// Bounded-resolution unbounded knapsack avoids greedy filler dead ends.
		// Rounding filler lengths upward ensures a selected combination cannot overrun the span.
		const double Step{FMath::Max(0.01, Remainder / 100000.0)};
		const int32 Capacity{static_cast<int32>(FMath::FloorToDouble(Remainder / Step + 1.e-8))};
		TArray<int32> Choice{};
		Choice.Init(INDEX_NONE, Capacity + 1);
		Choice[0] = 0;
		TArray<int32> PieceCount{};
		PieceCount.Init(MAX_int32, Capacity + 1);
		PieceCount[0] = 0;
		TArray<int32> Weights{};
		Weights.Init(0, Meshes.Num());
		for (int32 Type = 1; Type < Meshes.Num(); ++Type)
			if (Lengths[Type] + PostWidth <= Remainder + 1.e-8)
				Weights[Type] = FMath::Max(1, FMath::CeilToInt((Lengths[Type] + PostWidth) / Step - 1.e-8));
		int32 Best = 0;
		for (int32 Used = 1; Used <= Capacity; ++Used)
			for (int32 Type = 1; Type < Meshes.Num(); ++Type)
				if (Weights[Type] > 0 && Weights[Type] <= Used && Choice[Used - Weights[Type]] != INDEX_NONE
					&& PieceCount[Used - Weights[Type]] + 1 < PieceCount[Used])
				{
					Choice[Used] = Type;
					PieceCount[Used] = PieceCount[Used - Weights[Type]] + 1;
					Best = Used;
				}
		// Decorative bounds are rarely exact multiples: prefer fewer panels when
		// the loss of coverage is within the user's tolerance, rather than many strips.
		int32 Selected{Best};
		const int32 FirstCandidate{
			static_cast<int32>(FMath::Max(0.0, Best - FMath::FloorToDouble(Settings.FillerGapToleranceCm / Step)))
		};
		for (int32 Candidate = Best - 1; Candidate >= FirstCandidate; --Candidate)
			if (Choice[Candidate] != INDEX_NONE && PieceCount[Candidate] < PieceCount[Selected])
				Selected = Candidate;
		Best = Selected;
		TArray<int32> Fillers{};
		double Filled = 0.0;
		while (Best > 0)
		{
			const int32 Type{Choice[Best]};
			Fillers.Add(Type);
			Filled += Lengths[Type] + PostWidth;
			Best -= Weights[Type];
		}
		if (MainCount + Fillers.Num() > PanelLimit - TotalPanels)
		{
			Status = TEXT("Wall exceeds the 100,000 panel limit including all floors.");
			return;
		}
		const double Gap{MainCount + Fillers.Num() > 0 ? FMath::Max(0.0, Remainder - Filled) : Length};
		double UncoveredGap{Gap};
		if (Settings.bDeformCornerMesh && MainCount + Fillers.Num() > 0)
		{
			if (CornerAtPoint[Run] != INDEX_NONE)
			{
				CornerExtensions[Run].Y = Gap * 0.5;
				UncoveredGap -= Gap * 0.5;
			}
			if (CornerAtPoint[EndIndex] != INDEX_NONE)
			{
				CornerExtensions[EndIndex].X = Gap * 0.5;
				UncoveredGap -= Gap * 0.5;
			}
		}
		TotalGap += UncoveredGap;
		// Balance whole filler panels between both ends, keeping main panels together.
		TArray<int32> LeftFillers{};
		TArray<int32> RightFillers{};
		double LeftLength{};
		double RightLength{};
		for (const int32 Type : Fillers)
		{
			if (LeftLength <= RightLength)
			{
				LeftFillers.Add(Type);
				LeftLength += Lengths[Type] + PostWidth;
			}
			else
			{
				RightFillers.Add(Type);
				RightLength += Lengths[Type] + PostWidth;
			}
		}
		TArray<int32> PanelTypes{LeftFillers};
		for (int32 Panel = 0; Panel < MainCount; ++Panel) PanelTypes.Add(0);
		PanelTypes.Append(RightFillers);
		if (MainCount + Fillers.Num() > 0)
		{
			// Run boundaries are corners; only open spline endpoints receive posts.
			if (!bClosed && Run == 0) AddPost(Points[Run], Direction);
			if (!bClosed && Run == Runs - 1) AddPost(Points.Last(), Direction);
		}
		double Distance{Gap * 0.5};
		for (int32 Panel = 0; Panel < PanelTypes.Num(); ++Panel)
		{
			const int32 Type{PanelTypes[Panel]};
			const FBox MeshBounds{Meshes[Type]->GetBoundingBox()};
			const FVector Anchor{MeshBounds.GetCenter().X, MeshBounds.GetCenter().Y, MeshBounds.Min.Z};
			const FVector Scale{
				Lengths[Type] / MeshBounds.GetSize().X, 1.0,
				Settings.WallHeightCm > 0.0 ? Settings.WallHeightCm / MeshBounds.GetSize().Z : 1.0
			};
			const FVector Position{
				Start + Direction * (Distance + Lengths[Type] * 0.5) - Rotation.RotateVector(Anchor * Scale)
			};
			Placements[Type].Add(FTransform{Rotation, Position, Scale});
			Distance += Lengths[Type];
			if (Panel + 1 < PanelTypes.Num())
			{
				AddPost(Start + Direction * (Distance + PostBackward), Direction);
				Distance += PostWidth;
			}
		}
		TotalPanels += MainCount + Fillers.Num();
	}
	// Extend the generated wings to the fitted end panels. Always deform a fresh source copy.
	if (Settings.bDeformCornerMesh)
	{
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			if (CornerAtPoint[Index] == INDEX_NONE) continue;
			FDynamicMesh3& Mesh{DeformedCorners[CornerAtPoint[Index]]};
			Mesh = CornerSource;
			const FVector Incoming{Points[Index] - Points[(Index + Points.Num() - 1) % Points.Num()]};
			const FVector Outgoing{Points[(Index + 1) % Points.Num()] - Points[Index]};
			if (!DeformCorner(Mesh, Incoming, Outgoing, CornerExtensions[Index], CornerArmLengths[Index],
			                  Settings.WallHeightCm)) return;
		}
	}
	const int32 CornersPerFloor{CornerPlacements.Num()};
	if (static_cast<int64>(CornersPerFloor) * Settings.NumFloors > 100000
		|| static_cast<int64>(PostPlacements.Num()) * Settings.NumFloors > 100000)
	{
		Status = TEXT("Wall exceeds the 100,000 corner or post limit including all floors.");
		return;
	}
	for (TArray<FTransform>& TypePlacements : Placements) StackFloors(TypePlacements, FloorHeight, Settings.NumFloors);
	StackFloors(PostPlacements, FloorHeight, Settings.NumFloors);
	if (!Settings.bDeformCornerMesh) StackFloors(CornerPlacements, FloorHeight, Settings.NumFloors);
	if (!PlaceWallVariants(Settings, Placements[0])) return;
	PostInstances->AddInstances(PostPlacements, false, false);
	if (!Settings.bDeformCornerMesh) CornerInstances->AddInstances(CornerPlacements, false, false);
	for (int32 Index = 0; Index < DeformedCorners.Num(); ++Index)
	{
		for (int32 Floor = 0; Floor < Settings.NumFloors; ++Floor)
		{
			UDynamicMeshComponent* Component{NewObject<UDynamicMeshComponent>(GetOwner(), NAME_None, RF_Transactional)};
			Component->SetupAttachment(this);
			FTransform Placement{CornerPlacements[Index]};
			Placement.AddToTranslation(FVector{0.0, 0.0, Floor * FloorHeight});
			Component->SetRelativeTransform(Placement * WallInstances->GetRelativeTransform());
			TArray<UMaterialInterface*> Materials{};
			for (const FStaticMaterial& Material : Settings.CornerMesh->GetStaticMaterials()) Materials.Add(
				Material.MaterialInterface);
			Component->ConfigureMaterialSet(Materials);
			Component->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
			FDynamicMesh3 Mesh{DeformedCorners[Index]};
			Component->SetMesh(MoveTemp(Mesh));
			GetOwner()->AddInstanceComponent(Component);
			Component->OnComponentCreated();
			Component->RegisterComponent();
			DeformedCornerComponents.Add(Component);
		}
	}
	for (int32 Type = 1; Type < Meshes.Num(); ++Type)
	{
		if (Placements[Type].IsEmpty()) continue;
		UInstancedStaticMeshComponent* Component{
			NewObject<UInstancedStaticMeshComponent>(GetOwner(), NAME_None, RF_Transactional)
		};
		Component->SetupAttachment(this);
		Component->SetRelativeTransform(WallInstances->GetRelativeTransform());
		Component->SetStaticMesh(Meshes[Type]);
		GetOwner()->AddInstanceComponent(Component);
		Component->OnComponentCreated();
		Component->RegisterComponent();
		Component->AddInstances(Placements[Type], false, false);
		FillerInstances.Add(Component);
	}
	if (!GenerateFloorAndRoof(Settings))
	{
		ClearGeneratedGeometry();
		return;
	}
	bGenerationSucceeded = true;
	RunCount = Runs;
	Status = FString::Printf(
		TEXT(
			"Placed %d panels, %d posts and %d %s corners across %d runs on %d floors; floor spacing %.2f cm; unfilled length %.2f cm (centered at run ends)."),
		TotalPanels * Settings.NumFloors, PostPlacements.Num(), CornersPerFloor * Settings.NumFloors,
		Settings.bDeformCornerMesh ? TEXT("deformed") : TEXT("rigid"), Runs, Settings.NumFloors, FloorHeight,
		TotalGap * Settings.NumFloors);
}

bool UWallComponent::PlaceWallVariants(const FWallGenerationSettings& Settings, const TArray<FTransform>& Placements)
{
	TArray<UStaticMesh*> Meshes{Settings.WallMesh};
	for (UStaticMesh* Mesh : Settings.WallMeshes)
		if (IsValid(Mesh) && !Meshes.Contains(Mesh)) Meshes.Add(Mesh);
	if (Meshes.Num() == 1)
	{
		WallInstances->AddInstances(Placements, false, false);
		return true;
	}
	TArray<FVector> Anchors{};
	TArray<FVector> Scales{};
	TArray<TArray<FTransform>> ByMesh{};
	const FBox MainBounds{Settings.WallMesh->GetBoundingBox()};
	const FVector MainAnchor{MainBounds.GetCenter().X, MainBounds.GetCenter().Y, MainBounds.Min.Z};
	const double Length{Settings.WallLengthCm > 0.0 ? Settings.WallLengthCm : MainBounds.GetSize().X};
	const double Height{Settings.WallHeightCm > 0.0 ? Settings.WallHeightCm : MainBounds.GetSize().Z};
	for (UStaticMesh* Mesh : Meshes)
	{
		const FBox MeshBounds{Mesh->GetBoundingBox()};
		if (!MeshBounds.IsValid || MeshBounds.Min.ContainsNaN() || MeshBounds.Max.ContainsNaN()
			|| MeshBounds.GetSize().X <= UE_DOUBLE_SMALL_NUMBER || MeshBounds.GetSize().Z <= UE_DOUBLE_SMALL_NUMBER)
		{
			Status = TEXT("Wall variants require finite bounds and positive X length and Z height.");
			return false;
		}
		Anchors.Add(FVector{MeshBounds.GetCenter().X, MeshBounds.GetCenter().Y, MeshBounds.Min.Z});
		Scales.Add(FVector{Length / MeshBounds.GetSize().X, 1.0, Height / MeshBounds.GetSize().Z});
		ByMesh.Emplace();
	}
	FRandomStream Random{Settings.WallMeshRandomSeed};
	for (const FTransform& Placement : Placements)
	{
		const int32 Index{Random.RandRange(0, Meshes.Num() - 1)};
		const FVector Center{Placement.TransformPosition(MainAnchor)};
		ByMesh[Index].Add(FTransform{
			Placement.GetRotation(),
			Center - Placement.GetRotation().RotateVector(Anchors[Index] * Scales[Index]), Scales[Index]
		});
	}
	WallInstances->AddInstances(ByMesh[0], false, false);
	for (int32 Index = 1; Index < Meshes.Num(); ++Index)
	{
		if (ByMesh[Index].IsEmpty()) continue;
		UInstancedStaticMeshComponent* Component{
			NewObject<UInstancedStaticMeshComponent>(GetOwner(), NAME_None, RF_Transactional)
		};
		Component->SetupAttachment(this);
		Component->SetRelativeTransform(WallInstances->GetRelativeTransform());
		Component->SetStaticMesh(Meshes[Index]);
		GetOwner()->AddInstanceComponent(Component);
		Component->OnComponentCreated();
		Component->RegisterComponent();
		Component->AddInstances(ByMesh[Index], false, false);
		WallVariantInstances.Add(Component);
	}
	return true;
}

bool UWallComponent::GenerateFloorAndRoof(const FWallGenerationSettings& Settings)
{
	using namespace UE::Geometry;
	if ((!Settings.bGenerateFloor && !Settings.bGenerateRoof) || !Spline->IsClosedLoop()) return true;
	const FTransform WorldToLocal{GetComponentTransform().Inverse()};
	double BaseZ{-TNumericLimits<double>::Max()};
	auto ReadPolygon = [&](const USplineComponent* Source, FPolygon2d& Polygon)
	{
		if (!IsValid(Source) || !Source->IsClosedLoop() || Source->GetNumberOfSplinePoints() < 3) return false;
		for (int32 Index = 0; Index < Source->GetNumberOfSplinePoints(); ++Index)
		{
			if (Source->GetSplinePointType(Index) != ESplinePointType::Linear) return false;
			const FVector Point{
				WorldToLocal.TransformPosition(Source->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World))
			};
			if (Point.ContainsNaN()) return false;
			Polygon.AppendVertex(FVector2d{Point.X, Point.Y});
			BaseZ = FMath::Max(BaseZ, Point.Z);
		}
		if (Polygon.Area() <= UE_DOUBLE_SMALL_NUMBER) return false;
		for (int32 A = 0; A < Polygon.VertexCount(); ++A)
			for (int32 B = A + 1; B < Polygon.VertexCount(); ++B)
				if (B != A + 1 && !(A == 0 && B == Polygon.VertexCount() - 1)
					&& Polygon.Segment(A).Intersects(Polygon.Segment(B)))
					return false;
		return true;
	};
	FPolygon2d Exterior{};
	if (!ReadPolygon(Spline, Exterior))
	{
		Status = TEXT("Floor and roof require a simple closed linear spline with finite distinct XY corners.");
		return false;
	}
	if (Exterior.IsClockwise()) Exterior.Reverse();
	FGeneralPolygon2d Footprint{Exterior};
	if (const ABuilding* Building{Cast<ABuilding>(GetOwner())}; Building && Spline == Building->FootprintSpline)
	{
		for (const USplineComponent* Courtyard : Building->CourtyardSplines)
		{
			FPolygon2d Hole{};
			if (!ReadPolygon(Courtyard, Hole))
			{
				Status = TEXT("Floor and roof courtyard geometry is invalid.");
				return false;
			}
			if (!Hole.IsClockwise()) Hole.Reverse();
			if (!Footprint.AddHole(Hole))
			{
				Status = TEXT("Floor and roof courtyards must lie inside the exterior without overlap.");
				return false;
			}
		}
	}
	FDelaunay2 Triangulator{};
	TArray<FIndex3i> Triangles{};
	TArray<FVector2d> Points{};
	if (!Triangulator.Triangulate(Footprint, &Triangles, &Points) || Triangles.IsEmpty())
	{
		Status = TEXT("Could not triangulate the floor and roof footprint.");
		return false;
	}
	BaseZ += BaseHeightOffsetCm;
	const double TopZ{BaseZ + GetStackHeightCm() + (Settings.bGenerateRoof ? Settings.RoofOffsetCm : 0.0)};
	if (!FMath::IsFinite(BaseZ) || !FMath::IsFinite(TopZ))
	{
		Status = TEXT("Floor and roof heights must be finite.");
		return false;
	}
	auto CreateSurface = [&](TObjectPtr<UDynamicMeshComponent>& Component, double Z, UMaterialInterface* Material)
	{
		FDynamicMesh3 Mesh{};
		for (const FVector2d& Point : Points) Mesh.AppendVertex(FVector3d{Point.X, Point.Y, Z});
		for (FIndex3i Triangle : Triangles)
		{
			const FVector2d AB{Points[Triangle.B] - Points[Triangle.A]};
			const FVector2d AC{Points[Triangle.C] - Points[Triangle.A]};
			if (AB.X * AC.Y - AB.Y * AC.X > 0.0) Swap(Triangle.B, Triangle.C);
			if (Mesh.AppendTriangle(Triangle) < 0) return false;
		}
		Mesh.EnableAttributes();
		FMeshNormals::InitializeOverlayToPerTriangleNormals(Mesh.Attributes()->PrimaryNormals());
		FDynamicMeshUVOverlay* UVs{Mesh.Attributes()->PrimaryUV()};
		for (int32 TriangleId : Mesh.TriangleIndicesItr())
		{
			const FIndex3i Vertices{Mesh.GetTriangle(TriangleId)};
			FIndex3i Elements{};
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector3d Position{Mesh.GetVertex(Vertices[Corner])};
				Elements[Corner] = UVs->AppendElement(FVector2f{
					static_cast<float>(Position.X / 100.0), static_cast<float>(Position.Y / 100.0)
				});
			}
			UVs->SetTriangle(TriangleId, Elements);
		}
		Component = NewObject<UDynamicMeshComponent>(GetOwner(), NAME_None, RF_Transactional);
		Component->SetupAttachment(this);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->ConfigureMaterialSet({Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface)});
		GetOwner()->AddInstanceComponent(Component);
		Component->OnComponentCreated();
		Component->RegisterComponent();
		Component->GetDynamicMesh()->SetMesh(MoveTemp(Mesh));
		return true;
	};
	if ((Settings.bGenerateFloor && !CreateSurface(FloorMesh, BaseZ, Settings.FloorMaterial))
		|| (Settings.bGenerateRoof && !CreateSurface(RoofMesh, TopZ, Settings.RoofMaterial)))
	{
		Status = TEXT("Could not construct floor or roof topology.");
		return false;
	}
	return true;
}

void UWallComponent::StackFloors(TArray<FTransform>& Placements, double FloorHeight, int32 FloorCount) const
{
	const int32 PerFloor{Placements.Num()};
	if (PerFloor == 0 || FloorCount == 1) return;
	Placements.Reserve(PerFloor * FloorCount);
	for (int32 Floor = 1; Floor < FloorCount; ++Floor)
	{
		const FVector Offset{0.0, 0.0, Floor * FloorHeight};
		for (int32 Index = 0; Index < PerFloor; ++Index)
		{
			FTransform Transform{Placements[Index]};
			Transform.AddToTranslation(Offset);
			Placements.Add(Transform);
		}
	}
}

void UWallComponent::MergeNearbyBends(TArray<FVector>& Points, bool bClosed, double MergeDistance)
{
	if (MergeDistance <= 0.0 || Points.Num() < 4) return;
	const int32 Count{Points.Num()};
	TArray<FVector> Ordered{};
	Ordered.Reserve(Count);
	int32 First{};
	if (bClosed)
	{
		// Start after the longest edge, so a rounded corner can span the original loop seam.
		double Longest{};
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const double Length{FVector::DistSquared(Points[Index], Points[(Index + 1) % Count])};
			if (Length > Longest)
			{
				Longest = Length;
				First = (Index + 1) % Count;
			}
		}
	}
	for (int32 Index = 0; Index < Count; ++Index) Ordered.Add(Points[(First + Index) % Count]);
	auto TurnAt = [&](int32 Index)
	{
		if (!bClosed && (Index == 0 || Index == Count - 1)) return 0.0;
		const FVector In{(Ordered[Index] - Ordered[(Index + Count - 1) % Count]).GetSafeNormal2D()};
		const FVector Out{(Ordered[(Index + 1) % Count] - Ordered[Index]).GetSafeNormal2D()};
		if (In.IsNearlyZero() || Out.IsNearlyZero()) return 0.0;
		return FMath::Atan2(In.X * Out.Y - In.Y * Out.X, FVector::DotProduct(In, Out));
	};
	const double DistanceSquared{MergeDistance * MergeDistance};
	TArray<FVector> Result{};
	for (int32 Start = 0; Start < Count;)
	{
		const double InitialTurn{TurnAt(Start)};
		int32 BestEnd{Start};
		FVector BestCorner{Ordered[Start]};
		if (FMath::Abs(InitialTurn) > 1.e-8 && FMath::Abs(InitialTurn) < UE_DOUBLE_PI - 1.e-4)
		{
			FBox GroupBounds{Ordered[Start], Ordered[Start]};
			double TotalTurn{InitialTurn};
			for (int32 End = Start + 1; End < Count - (bClosed ? 0 : 1); ++End)
			{
				if (bClosed && End - Start + 1 > Count - 2) break;
				const double Turn{TurnAt(End)};
				if (Turn * InitialTurn <= 0.0) break;
				TotalTurn += Turn;
				if (FMath::Abs(TotalTurn) >= UE_DOUBLE_PI - 1.e-4) break;
				GroupBounds += Ordered[End];
				// Bound the entire cluster, not just each neighboring point pair.
				if (GroupBounds.GetSize().SizeSquared() > DistanceSquared) break;
				const FVector InDelta{Ordered[Start] - Ordered[(Start + Count - 1) % Count]};
				const FVector OutDelta{Ordered[(End + 1) % Count] - Ordered[End]};
				const double InLength{InDelta.Size2D()};
				const double OutLength{OutDelta.Size2D()};
				if (InLength <= UE_DOUBLE_SMALL_NUMBER || OutLength <= UE_DOUBLE_SMALL_NUMBER) continue;
				const FVector In{InDelta / InLength};
				const FVector Out{OutDelta / OutLength};
				const double Cross{In.X * Out.Y - In.Y * Out.X};
				if (FMath::Abs(Cross) < 1.e-4) continue;
				const FVector Between{Ordered[End] - Ordered[Start]};
				const double InDistance{(Between.X * Out.Y - Between.Y * Out.X) / Cross};
				const double OutDistance{(Between.X * In.Y - Between.Y * In.X) / Cross};
				// A rounded corner extends the incoming arm forward and outgoing arm backward.
				if (InDistance < -0.001 || OutDistance > 0.001) continue;
				FVector Corner{Ordered[Start] + In * InDistance};
				Corner.Z = (Corner.Z + Ordered[End].Z + Out.Z * OutDistance) * 0.5;
				const FVector Farthest{(Corner - GroupBounds.GetCenter()).GetAbs() + GroupBounds.GetExtent()};
				if (Corner.ContainsNaN() || Farthest.SizeSquared() > DistanceSquared) continue;
				BestCorner = Corner;
				BestEnd = End;
			}
		}
		Result.Add(BestCorner);
		Start = BestEnd + 1;
	}
	if (Result.Num() == Points.Num() || (bClosed && Result.Num() < 3)) return;
	Points = MoveTemp(Result);
}

bool UWallComponent::PrepareCornerSource(UE::Geometry::FDynamicMesh3& Mesh, const FWallGenerationSettings& Settings)
{
	using namespace UE::Geometry;
	if (!FMath::IsFinite(Settings.CornerSourceYawDegrees))
	{
		Status = TEXT("Corner source yaw must be finite.");
		return false;
	}
	const FMeshDescription* Description{Settings.CornerMesh->GetMeshDescription(0)};
	if (!Description)
	{
		Status = TEXT("Corner mesh has no LOD0 source geometry to copy.");
		return false;
	}
	FMeshDescriptionToDynamicMesh Converter{};
	Converter.bUseCompactedPolygonGroupIDValues = true;
	TArray<int32> SectionMaterials{};
	for (int32 Section = 0; Section < Settings.CornerMesh->GetNumSections(0); ++Section)
		SectionMaterials.Add(Settings.CornerMesh->GetSectionInfoMap().Get(0, Section).MaterialIndex);
	Converter.SetPolygonGroupToMaterialIndexMap(SectionMaterials);
	Converter.Convert(Description, Mesh);
	if (Mesh.VertexCount() == 0)
	{
		Status = TEXT("Corner mesh source is empty.");
		return false;
	}
	const FVector BuildScale{Settings.CornerMesh->GetSourceModel(0).BuildSettings.BuildScale3D};
	const FQuat SourceRotation{FRotator{0.0, Settings.CornerSourceYawDegrees, 0.0}.Quaternion()};
	FBox MeshBounds{ForceInit};
	for (int32 Vertex : Mesh.VertexIndicesItr())
	{
		const FVector Position{SourceRotation.RotateVector(FVector{Mesh.GetVertex(Vertex)} * BuildScale)};
		if (Position.ContainsNaN())
		{
			Status = TEXT("Corner source has invalid vertices.");
			return false;
		}
		Mesh.SetVertex(Vertex, Position);
		MeshBounds += Position;
	}
	if (MeshBounds.GetSize().X <= UE_DOUBLE_SMALL_NUMBER || MeshBounds.GetSize().Z <= UE_DOUBLE_SMALL_NUMBER)
	{
		Status = TEXT("Corner strip needs positive local X width and Z height after source rotation.");
		return false;
	}
	const FVector Anchor{MeshBounds.GetCenter().X, MeshBounds.GetCenter().Y, MeshBounds.Min.Z};
	for (int32 Vertex : Mesh.VertexIndicesItr()) Mesh.SetVertex(Vertex, Mesh.GetVertex(Vertex) - Anchor);
	if (BuildScale.X * BuildScale.Y * BuildScale.Z < 0.0) Mesh.ReverseOrientation();
	// Split original edges crossing the fold; SplitEdge also interpolates UVs and other overlays.
	TArray<int32> Edges{};
	for (int32 Edge : Mesh.EdgeIndicesItr()) Edges.Add(Edge);
	for (int32 Edge : Edges)
	{
		const FIndex2i Vertices{Mesh.GetEdgeV(Edge)};
		const double A{Mesh.GetVertex(Vertices.A).X};
		const double B{Mesh.GetVertex(Vertices.B).X};
		if ((A < -1.e-6 && B > 1.e-6) || (B < -1.e-6 && A > 1.e-6))
		{
			FDynamicMesh3::FEdgeSplitInfo Split{};
			if (Mesh.SplitEdge(Edge, Split, A / (A - B)) != EMeshResult::Ok)
			{
				Status = TEXT("Could not split corner source triangles at the fold.");
				return false;
			}
		}
	}
	return true;
}

bool UWallComponent::DeformCorner(UE::Geometry::FDynamicMesh3& Mesh, const FVector& Incoming, const FVector& Outgoing,
                                  const FVector2D& Extensions, FVector2D& ArmLengths, double TargetHeight)
{
	using namespace UE::Geometry;
	const FVector In{Incoming.GetSafeNormal2D()};
	const FVector Out{Outgoing.GetSafeNormal2D()};
	const double Denominator{1.0 + FVector::DotProduct(In, Out)};
	if (In.IsNearlyZero() || Out.IsNearlyZero() || Denominator < 0.005)
	{
		Status = TEXT("Cannot fold a corner with a vertical arm or a near-180 degree reversal.");
		return false;
	}
	const FVector InNormal{-In.Y, In.X, 0.0};
	const FVector OutNormal{-Out.Y, Out.X, 0.0};
	const FVector Miter{(InNormal + OutNormal) / Denominator};
	const FAxisAlignedBox3d MeshBounds{Mesh.GetBounds()};
	const double HalfWidth{MeshBounds.Max.X};
	const double HalfDepth{FMath::Max(FMath::Abs(MeshBounds.Min.Y), FMath::Abs(MeshBounds.Max.Y))};
	// Extend the wings for acute bends rather than collapsing thick geometry at the miter.
	const double ArmLength{
		FMath::Max(HalfWidth, FMath::Abs(FVector::DotProduct(Miter - OutNormal, Out)) * HalfDepth + 0.1)
	};
	const FVector2D SlopeFactors{Incoming.Size() / Incoming.Size2D(), Outgoing.Size() / Outgoing.Size2D()};
	ArmLengths = FVector2D{ArmLength * SlopeFactors.X + Extensions.X, ArmLength * SlopeFactors.Y + Extensions.Y};
	const double HeightScale{TargetHeight > 0.0 ? TargetHeight / MeshBounds.Max.Z : 1.0};
	for (int32 Vertex : Mesh.VertexIndicesItr())
	{
		const FVector P{Mesh.GetVertex(Vertex)};
		const bool bIncoming{P.X < 0.0};
		const FVector Arm{bIncoming ? In : Out};
		const FVector Normal{bIncoming ? InNormal : OutNormal};
		const double Blend{FMath::Clamp(1.0 - FMath::Abs(P.X) / HalfWidth, 0.0, 1.0)};
		const double TargetLength{bIncoming ? ArmLengths.X / SlopeFactors.X : ArmLengths.Y / SlopeFactors.Y};
		const double Along{P.X / HalfWidth * TargetLength};
		const double Slope{bIncoming ? Incoming.Z / Incoming.Size2D() : Outgoing.Z / Outgoing.Size2D()};
		Mesh.SetVertex(Vertex, Arm * Along + (Normal + (Miter - Normal) * Blend) * P.Y
		               + FVector{0.0, 0.0, P.Z * HeightScale + Along * Slope});
	}
	// UV coordinates/material IDs survive; normals and render tangents follow the new geometry.
	FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
	return true;
}

double UWallComponent::GetStackHeightCm() const
{
	const FWallGenerationSettings Settings{ResolveSettings()};
	if (!IsValid(Settings.WallMesh) || Settings.NumFloors < 1) return 0.0;
	const double Height{
		Settings.WallHeightCm > 0.0 ? Settings.WallHeightCm : Settings.WallMesh->GetBoundingBox().GetSize().Z
	};
	return Height * Settings.NumFloors;
}

void UWallComponent::ClearGeneratedGeometry()
{
	bGenerationSucceeded = false;
	RunCount = 0;
	if (IsValid(WallInstances)) WallInstances->ClearInstances();
	if (IsValid(PostInstances)) PostInstances->ClearInstances();
	if (IsValid(CornerInstances)) CornerInstances->ClearInstances();
	auto DestroyGenerated = [&](UActorComponent* Component)
	{
		if (!IsValid(Component)) return;
		if (GetOwner()) GetOwner()->RemoveInstanceComponent(Component);
		Component->DestroyComponent();
	};
	for (UDynamicMeshComponent* Component : DeformedCornerComponents) DestroyGenerated(Component);
	DestroyGenerated(FloorMesh);
	DestroyGenerated(RoofMesh);
	FloorMesh = nullptr;
	RoofMesh = nullptr;
	for (UInstancedStaticMeshComponent* Component : FillerInstances) DestroyGenerated(Component);
	for (UInstancedStaticMeshComponent* Component : WallVariantInstances) DestroyGenerated(Component);
	WallVariantInstances.Reset();
	DeformedCornerComponents.Reset();
	FillerInstances.Reset();
}

void UWallComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	ClearGeneratedGeometry();
	for (UInstancedStaticMeshComponent* Component : {WallInstances.Get(), PostInstances.Get(), CornerInstances.Get()})
	{
		if (!IsValid(Component)) continue;
		if (GetOwner()) GetOwner()->RemoveInstanceComponent(Component);
		Component->DestroyComponent();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

#if WITH_EDITOR
void UWallComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (!IsValid(this) || IsTemplate() || !GetOwner()) return;
	if (ABuilding* Building{Cast<ABuilding>(GetOwner())}) Building->GenerateWallLayers();
	else GenerateWall();
}
#endif


void UWallComponent::SetImportedPreset(UWallGenerationPreset& Source, bool bCopyInlinePreset, double TotalHeightCm,
                                       int32 NumFloorsOverride)
{
	OwnedPreset = bCopyInlinePreset ? DuplicateObject<UWallGenerationPreset>(&Source, this) : nullptr;
	Preset = bCopyInlinePreset ? nullptr : &Source;
	ImportedTotalHeightCm = TotalHeightCm;
	ImportedNumFloors = NumFloorsOverride;
}

FWallGenerationSettings UWallComponent::ResolveSettings() const
{
	FWallGenerationSettings Settings{};
	const UWallGenerationPreset* ActivePreset{IsValid(Preset) ? Preset.Get() : OwnedPreset.Get()};
	if (IsValid(ActivePreset))
	{
		Settings = ActivePreset->Settings;
		if (!Settings.WallMeshes.IsEmpty()) Settings.WallMesh = Settings.WallMeshes[0];
	}
	else
	{
		Settings.WallLengthCm = WallLengthCm;
		Settings.WallHeightCm = WallHeightCm;
		Settings.NumFloors = NumFloors;
		Settings.WallMesh = WallMesh;
		Settings.PostMesh = PostMesh;
		Settings.CornerMesh = CornerMesh;
		Settings.CornerMergeDistanceCm = CornerMergeDistanceCm;
		Settings.bDeformCornerMesh = bDeformCornerMesh;
		Settings.CornerSourceYawDegrees = CornerSourceYawDegrees;
		Settings.CornerYawOffsetDegrees = CornerYawOffsetDegrees;
		Settings.FillerMeshes = FillerMeshes;
		Settings.FillerGapToleranceCm = FillerGapToleranceCm;
		Settings.bReverseSplineDirection = bReverseSplineDirection;
	}
	if (ImportedNumFloors > 0) Settings.NumFloors = ImportedNumFloors;
	if (ImportedTotalHeightCm > 0.0 && Settings.NumFloors > 0)
		Settings.WallHeightCm = ImportedTotalHeightCm / Settings.NumFloors;
	return Settings;
}
