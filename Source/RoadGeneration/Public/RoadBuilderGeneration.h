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

TArray<FRoadSplinePath> MergeRoadBuilderPaths(const TArray<FRoadSplinePath>& Paths);
TArray<FRoadSplinePath> SplitRoadBuilderPaths(const TArray<FRoadSplinePath>& Paths);
URoadStyle* ResolveRoadBuilderStyle(const URoadStyle& Style, double WidthScale = 1.0);
bool IsUsableRoadBuilderStyle(const URoadStyle& Style);
void InitializeRoadBuilderGeometry(ARoadActor& Road, const FRoadSplinePath& Path, const URoadPipelinePreset& Preset);
void DestroyGeneratedRoadBuilderScene(ARoadScene& Scene);
