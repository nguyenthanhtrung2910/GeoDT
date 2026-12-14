#pragma once

#include "CoreMinimal.h"

struct FRoadSplinePath;

// Clip centerlines to an inclusive XY rectangle. Disconnected pieces remain separate paths.
ROADGENERATION_API TArray<FRoadSplinePath> ClipRoadPath(const FRoadSplinePath& Path, const FBox2D& Bounds);
ROADGENERATION_API bool ClipRoadSegment(const FVector& Start, const FVector& End, const FBox2D& Bounds,
    FVector& ClippedStart, FVector& ClippedEnd);
