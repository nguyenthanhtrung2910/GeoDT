#pragma once

#include "CoreMinimal.h"

class ARoadActor;
class ARoadScene;
class URoadStyle;
class URoadPipelinePreset;
struct FRoadSplinePath;

struct FRoadBuilderNodeConnection
{
    ARoadActor* Road = nullptr;
    double Distance = 0.0;
};

struct FRoadLandscapeSplineCurve
{
    ARoadActor* Road = nullptr;
    double StartDistance = 0.0;
    double EndDistance = 0.0;
};

TArray<FRoadLandscapeSplineCurve> GetLandscapeSplineRoadCurves(ARoadScene& Scene);

TArray<FRoadSplinePath> MergeRoadBuilderPaths(const TArray<FRoadSplinePath>& Paths);
TArray<FRoadSplinePath> MergeNearbyRoadBuilderNodes(const TArray<FRoadSplinePath>& Paths, double DistanceCm);
TArray<FRoadSplinePath> SplitRoadBuilderPaths(const TArray<FRoadSplinePath>& Paths);
URoadStyle* ResolveRoadBuilderStyle(const URoadStyle& Style, double WidthScale = 1.0);
bool IsUsableRoadBuilderStyle(const URoadStyle& Style);
void InitializeRoadBuilderGeometry(ARoadActor& Road, const FRoadSplinePath& Path, const URoadPipelinePreset& Preset);
void DestroyGeneratedRoadBuilderScene(ARoadScene& Scene);
