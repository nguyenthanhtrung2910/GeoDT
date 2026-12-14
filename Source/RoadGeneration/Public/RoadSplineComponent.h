#pragma once

#include "CoreMinimal.h"
#include "Components/SplineComponent.h"
#include "RoadSplineComponent.generated.h"

UCLASS()
class ROADGENERATION_API URoadSplineComponent : public USplineComponent
{
    GENERATED_BODY()
public:
    UPROPERTY(VisibleAnywhere, Category="OSM")
    int64 OSMWayId = -1;
    // Zero denotes a generated clipping endpoint; it must never create a junction.
    UPROPERTY(VisibleAnywhere, Category="OSM")
    TArray<int64> OSMNodeIds;
};
