#include "RoadBuilderGeneration.h"
#include "Algo/Reverse.h"

#include "Pipeline/RoadPipeline.h"
#include "RoadActor.h"
#include "RoadScene.h"
#include "RoadBuilderSettings.h"
#include "RoadPipelinePreset.h"
#include "Engine/World.h"

TArray<FRoadLandscapeSplineCurve> GetLandscapeSplineRoadCurves(ARoadScene& Scene)
{
	TArray<FRoadLandscapeSplineCurve> Curves{};
	for (ARoadActor* Road : Scene.Roads)
	{
		if (!IsValid(Road)) continue;
		const TArray<FJunctionSlot> Slots{Scene.GetJunctionSlots(Road)};
		for (int32 Index = 0; Index <= Slots.Num(); ++Index)
		{
			const double Start{FMath::Clamp(Index > 0 ? Slots[Index - 1].OutputDist() : 0.0, 0.0, Road->Length())};
			const double End{FMath::Clamp(Index < Slots.Num() ? Slots[Index].InputDist() : Road->Length(), 0.0, Road->Length())};
			if (End - Start > 0.01)
				Curves.Add(FRoadLandscapeSplineCurve{.Road = Road, .StartDistance = Start, .EndDistance = End});
		}
	}
	// Turn links cross the junction interior and duplicate the same terrain coverage.
	TSet<ARoadActor*> Corners{};
	for (AJunctionActor* Junction : Scene.Junctions)
	{
		if (!IsValid(Junction)) continue;
		for (const FJunctionGate& Gate : Junction->Gates)
			if (Gate.Links.IsValidIndex(AJunctionActor::CornerIndex))
			{
				ARoadActor* Road{Gate.Links[AJunctionActor::CornerIndex].Road};
				if (IsValid(Road) && Road->Length() > 0.01 && !Corners.Contains(Road))
				{
					Corners.Add(Road);
					Curves.Add(FRoadLandscapeSplineCurve{.Road = Road, .EndDistance = Road->Length()});
				}
			}
	}
	return Curves;
}

TArray<FRoadSplinePath> MergeNearbyRoadBuilderNodes(const TArray<FRoadSplinePath>& Paths, double DistanceCm)
{
	if (!FMath::IsFinite(DistanceCm) || DistanceCm <= 0.0) return Paths;
	TMap<int64, int32> Degrees{};
	TMap<int64, FVector> Positions{};
	for (const FRoadSplinePath& Path : Paths)
		for (int32 Index = 0; Index < Path.NodeIds.Num(); ++Index)
			if (Path.NodeIds[Index] > 0)
			{
				Degrees.FindOrAdd(Path.NodeIds[Index]) +=
					Path.bClosedLoop || (Index > 0 && Index + 1 < Path.Points.Num()) ? 2 : 1;
				Positions.FindOrAdd(Path.NodeIds[Index]) = Path.Points[Index];
			}
	TArray<int64> Candidates{};
	for (const auto& Entry : Degrees)
		if (Entry.Value >= 3) Candidates.Add(Entry.Key);
	Candidates.Sort();
	TMap<int64, int64> CanonicalIds{};
	TMap<int64, FVector> Centers{};
	for (int64 Node : Candidates)
	{
		if (CanonicalIds.Contains(Node)) continue;
		TArray<int64> Group{Node};
		CanonicalIds.Add(Node, Node);
		FVector Sum{FVector::ZeroVector};
		for (int32 Index = 0; Index < Group.Num(); ++Index)
		{
			Sum += Positions[Group[Index]];
			for (int64 Other : Candidates)
				if (!CanonicalIds.Contains(Other)
					&& FVector::Distance(Positions[Group[Index]], Positions[Other]) < DistanceCm)
				{
					CanonicalIds.Add(Other, Node);
					Group.Add(Other);
				}
		}
		// Single junctions retain their original coordinates exactly.
		if (Group.Num() > 1) Centers.Add(Node, Sum / Group.Num());
	}
	TArray<FRoadSplinePath> Result{};
	for (const FRoadSplinePath& Source : Paths)
	{
		FRoadSplinePath Path{Source};
		Path.Points.Reset();
		Path.NodeIds.Reset();
		for (int32 Index = 0; Index < Source.Points.Num(); ++Index)
		{
			const int64 Original{Source.NodeIds[Index]};
			const int64* Canonical{CanonicalIds.Find(Original)};
			const int64 Node{Canonical ? *Canonical : Original};
			const FVector* Center{Centers.Find(Node)};
			if (Center)
			{
				// Contract a connector only when its intermediate geometry is local to this junction.
				const int32 Previous{Path.NodeIds.FindLast(Node)};
				if (Previous != INDEX_NONE)
				{
					bool bLocal = true;
					for (int32 Point = Previous + 1; Point < Path.Points.Num(); ++Point)
						bLocal &= FVector::Distance(Path.Points[Point], *Center) < DistanceCm
							&& !Centers.Contains(Path.NodeIds[Point]);
					if (bLocal)
					{
						Path.Points.SetNum(Previous + 1);
						Path.NodeIds.SetNum(Previous + 1);
						continue;
					}
				}
			}
			const FVector Point{Center ? *Center : Source.Points[Index]};
			if (!Path.Points.IsEmpty() && FVector2D::Distance(FVector2D{Path.Points.Last()}, FVector2D{Point}) < 0.01)
			{
				// Keep the junction identity when snapping reaches an existing intermediate point.
				if (Center) { Path.Points.Last() = Point; Path.NodeIds.Last() = Node; }
				continue;
			}
			Path.Points.Add(Point);
			Path.NodeIds.Add(Node);
		}
		if (Path.bClosedLoop && Path.Points.Num() > 1
			&& FVector2D::Distance(FVector2D{Path.Points[0]}, FVector2D{Path.Points.Last()}) < 0.01)
		{
			Path.Points.Pop();
			Path.NodeIds.Pop();
		}
		if (Path.Points.Num() >= (Path.bClosedLoop ? 3 : 2)) Result.Add(MoveTemp(Path));
	}
	return Result;
}

TArray<FRoadSplinePath> MergeRoadBuilderPaths(const TArray<FRoadSplinePath>& Paths)
{
	TArray<FRoadSplinePath> Merged{Paths};
	TMap<int64, int32> Degrees{};
	for (FRoadSplinePath& Path : Merged)
	{
		if (Path.SourceWayIds.IsEmpty() && Path.FeatureId >= 0) Path.SourceWayIds.Add(Path.FeatureId);
		for (int32 Index = 0; Index < Path.NodeIds.Num(); ++Index)
			if (Path.NodeIds[Index] > 0)
				Degrees.FindOrAdd(Path.NodeIds[Index]) +=
					Path.bClosedLoop || (Index > 0 && Index + 1 < Path.Points.Num()) ? 2 : 1;
	}
	bool bMerged = true;
	while (bMerged)
	{
		bMerged = false;
		for (int32 First = 0; First < Merged.Num() && !bMerged; ++First)
		{
			if (Merged[First].bClosedLoop || Merged[First].Points.Num() < 2) continue;
			for (int32 FirstEnd = 0; FirstEnd < 2 && !bMerged; ++FirstEnd)
			{
				const int64 Node{FirstEnd == 0 ? Merged[First].NodeIds[0] : Merged[First].NodeIds.Last()};
				// Count incident arms, not ways: a T-junction has three even when only two ways meet.
				if (Node <= 0 || Degrees.FindRef(Node) != 2) continue;
				for (int32 Second = First + 1; Second < Merged.Num() && !bMerged; ++Second)
				{
					if (Merged[Second].bClosedLoop || Merged[Second].Points.Num() < 2) continue;
					const bool bSecondStart{Merged[Second].NodeIds[0] == Node};
					const bool bSecondEnd{Merged[Second].NodeIds.Last() == Node};
					if (!bSecondStart && !bSecondEnd) continue;
					FRoadSplinePath& A{Merged[First]};
					FRoadSplinePath& B{Merged[Second]};
					// Orient the first road towards the joint and the second away from it.
					if (FirstEnd == 0)
					{
						Algo::Reverse(A.Points);
						Algo::Reverse(A.NodeIds);
					}
					if (!bSecondStart)
					{
						Algo::Reverse(B.Points);
						Algo::Reverse(B.NodeIds);
					}
					A.Points.Append(B.Points.GetData() + 1, B.Points.Num() - 1);
					A.NodeIds.Append(B.NodeIds.GetData() + 1, B.NodeIds.Num() - 1);
					for (int64 Way : B.SourceWayIds) A.SourceWayIds.AddUnique(Way);
					if (A.NodeIds[0] > 0 && A.NodeIds[0] == A.NodeIds.Last())
					{
						A.bClosedLoop = true;
						A.Points.Pop();
						A.NodeIds.Pop();
					}
					Merged.RemoveAt(Second);
					bMerged = true;
				}
			}
		}
	}
	return Merged;
}

TArray<FRoadSplinePath> SplitRoadBuilderPaths(const TArray<FRoadSplinePath>& Paths)
{
	TMap<int64, int32> Degrees{};
	for (const FRoadSplinePath& Path : Paths)
		for (int32 Index = 0; Index < Path.NodeIds.Num(); ++Index)
			if (Path.NodeIds[Index] > 0)
				Degrees.FindOrAdd(Path.NodeIds[Index]) +=
					Path.bClosedLoop || (Index > 0 && Index + 1 < Path.Points.Num()) ? 2 : 1;
	TArray<FRoadSplinePath> Sections{};
	for (const FRoadSplinePath& Path : Paths)
	{
		const int32 Count{Path.Points.Num()};
		TArray<int32> Cuts{};
		if (!Path.bClosedLoop) Cuts.Add(0);
		for (int32 Index = 0; Index < Count; ++Index)
			if (Degrees.FindRef(Path.NodeIds[Index]) >= 3) Cuts.AddUnique(Index);
		if (Path.bClosedLoop)
		{
			// A closed RoadBuilder road cannot enter and leave the same junction at both ends.
			if (Cuts.IsEmpty()) Cuts.Add(0);
			if (Cuts.Num() == 1) Cuts.Add((Cuts[0] + Count / 2) % Count);
		}
		else Cuts.AddUnique(Count - 1);
		Cuts.Sort();
		const int32 SectionCount{Cuts.Num() - (Path.bClosedLoop ? 0 : 1)};
		for (int32 Index = 0; Index < SectionCount; ++Index)
		{
			const int32 Start{Cuts[Index]};
			int32 End{Cuts[(Index + 1) % Cuts.Num()]};
			if (End <= Start) End += Count;
			FRoadSplinePath Section{
				.FeatureId = Path.FeatureId, .Attributes = Path.Attributes,
				.SourceWayIds = Path.SourceWayIds
			};
			for (int32 Point = Start; Point <= End; ++Point)
			{
				Section.Points.Add(Path.Points[Point % Count]);
				Section.NodeIds.Add(Path.NodeIds[Point % Count]);
			}
			Sections.Add(MoveTemp(Section));
		}
	}
	return Sections;
}

URoadStyle* ResolveRoadBuilderStyle(const URoadStyle& Style, double WidthScale)
{
	URoadStyle* Resolved{DuplicateObject<URoadStyle>(&Style, GetTransientPackage())};
	const USettings_Global* Settings{GetDefault<USettings_Global>()};
	for (TArray<FRoadLaneStyle>* Lanes : {&Resolved->LeftLanes, &Resolved->RightLanes})
		for (FRoadLaneStyle& Lane : *Lanes)
		{
			Lane.Width *= WidthScale;
			if (!IsValid(Lane.LaneShape))
				Lane.LaneShape = Lane.LaneType == ELaneType::Sidewalk
					                 ? Settings->DefaultSidewalkShape.LoadSynchronous()
					                 : Lane.LaneType == ELaneType::Median
					                 ? Settings->DefaultMedianShape.LoadSynchronous()
					                 : Settings->DefaultDrivingShape.LoadSynchronous();
		}
	return Resolved;
}

bool IsUsableRoadBuilderStyle(const URoadStyle& Style)
{
	bool bDriving = false;
	for (const TArray<FRoadLaneStyle>* Lanes : {&Style.LeftLanes, &Style.RightLanes})
	{
		for (const FRoadLaneStyle& Lane : *Lanes)
		{
			if (!FMath::IsFinite(Lane.Width) || Lane.Width <= 0.0) return false;
			if (Lane.LaneType == ELaneType::Driving)
			{
				bDriving = true;
				if (!IsValid(Lane.LaneShape)) return false;
			}
		}
	}
	return bDriving;
}

void InitializeRoadBuilderGeometry(ARoadActor& Road, const FRoadSplinePath& Path, const URoadPipelinePreset& Preset)
{
	Road.ClearSegments();
	Road.RoadPoints.Reset();
	Road.HeightPoints.Reset();
	double Distance = 0.0;
	for (int32 Index = 0; Index < Path.Points.Num(); ++Index)
	{
		const FVector& Point{Path.Points[Index]};
		Road.RoadPoints.Add(FRoadPoint{
			.Pos = FVector2D{Point}, .Dist = Distance,
			.MaxRadius = Preset.RoadBendRadiusCm, .CurvatureBlend = Preset.RoadCurvatureBlend
		});
		Road.HeightPoints.Add(FHeightPoint{
			.Dist = Distance, .Height = Point.Z, .Range = Preset.HeightSmoothingRangeCm
		});
		Road.HeightSegments.Add(FHeightSegment{.Dist = Distance, .Height = Point.Z, .Dir = 0.0});
		if (Index + 1 == Path.Points.Num()) break;
		const FVector2D Delta{FVector2D{Path.Points[Index + 1] - Point}};
		const double Length{Delta.Size()};
		Road.RoadSegments.Add(FRoadSegment{
			.Dist = Distance, .Length = Length, .StartPos = FVector2D{Point},
			.StartRadian = FMath::Atan2(Delta.Y, Delta.X), .StartCurv = 0.0, .EndCurv = 0.0
		});
		Distance += Length;
	}
	if (Preset.bSmoothRoadCurves) Road.UpdateCurve();
	Road.UpdateCurveBySegments();
}

void DestroyGeneratedRoadBuilderScene(ARoadScene& Scene)
{
	TArray<AActor*> Actors{};
	Scene.GetAttachedActors(Actors, true, true);
	Scene.Modify();
	for (AActor* Actor : Actors)
		if (IsValid(Actor))
		{
			Actor->Modify();
			// Mesh references and dynamically generated prop/decal components must
			// be restored with the actor when deletion is undone.
			for (UActorComponent* Component : Actor->GetComponents())
			{
				Component->SetFlags(RF_Transactional);
				Component->Modify();
			}
		}
	// Junction destruction removes its link roads; snapshot children before that happens.
	for (AJunctionActor* Junction : Scene.Junctions)
		if (IsValid(Junction) && !Junction->IsActorBeingDestroyed())
		{
			Junction->Modify();
			Scene.GetWorld()->EditorDestroyActor(Junction, true);
		}
	for (int32 Index = Actors.Num() - 1; Index >= 0; --Index)
		if (IsValid(Actors[Index]) && !Actors[Index]->IsActorBeingDestroyed())
		{
			Actors[Index]->Modify();
			Scene.GetWorld()->EditorDestroyActor(Actors[Index], true);
		}
	Scene.Modify();
	Scene.GetWorld()->EditorDestroyActor(&Scene, true);
}
