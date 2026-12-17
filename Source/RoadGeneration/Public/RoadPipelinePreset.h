#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RoadPipelinePreset.generated.h"

class URoadStyle;

UCLASS(BlueprintType)
class ROADGENERATION_API URoadPipelinePreset : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="RoadBuilder")
    TSoftObjectPtr<URoadStyle> RoadStyle;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Junctions")
    bool bGenerateJunctions = true;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Junctions", meta=(Units="cm", ClampMin="1", EditCondition="bGenerateJunctions", ToolTip="Requested radius for junction corner and connector curves. RoadBuilder limits corners to the available road length."))
    double JunctionRadiusCm = 1000.0;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Junctions", meta=(Units="cm", ClampMin="0", ToolTip="Merge shared junction nodes within this world-space distance. Nearby nodes form connected groups at their average position; short internal connections are removed. Zero disables merging."))
    double SharedNodeMergeDistanceCm = 0.0;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Shape", meta=(ClampMin="0.01", ToolTip="Multiplies lane widths from the assigned style without changing the style asset."))
    double RoadWidthScale = 1.0;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Shape", meta=(ToolTip="Round interior bends with RoadBuilder curves. Shared junction nodes and section endpoints remain fixed."))
    bool bSmoothRoadCurves = false;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Shape", meta=(Units="cm", ClampMin="1", EditCondition="bSmoothRoadCurves", ToolTip="Maximum bend radius. Larger values round bends more widely; short segments limit the available radius."))
    double RoadBendRadiusCm = 50000.0;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Shape", meta=(ClampMin="0", ClampMax="1", EditCondition="bSmoothRoadCurves", ToolTip="0 uses circular arcs; 1 uses spiral transitions; intermediate values blend both."))
    double RoadCurvatureBlend = 0.0;
    UPROPERTY(EditAnywhere, Category="RoadBuilder|Shape", meta=(Units="cm", ClampMin="0", EditCondition="bSmoothRoadCurves", ToolTip="Distance used to soften changes in the road height profile."))
    double HeightSmoothingRangeCm = 3000.0;
    UPROPERTY(EditAnywhere, Category="Import", meta=(FilePathFilter="osm"))
    FFilePath OSMFile;
    UPROPERTY(EditAnywhere, Category="Import")
    FString LayerName{TEXT("lines")};
    UPROPERTY(EditAnywhere, Category="Import")
    FString AttributeFilter{TEXT("highway IS NOT NULL AND highway <> 'no'")};
    // Only used by standalone pipeline callers. RoadGenerator derives orientation from the landscape mapping.
    UPROPERTY(EditAnywhere, Category="Coordinates", meta=(ToolTip="Standalone pipeline only. RoadGenerator always uses the referenced landscape's east/south mapping."))
    bool bInvertY = true;
    UPROPERTY(EditAnywhere, Category="Coordinates", meta=(Units="cm"))
    double ElevationCm = 0.0;
    UPROPERTY(EditAnywhere, Category="Placement", meta=(Units="cm", ClampMin="0"))
    double PreviewHeightOffsetCm = 10.0;
    UPROPERTY(EditAnywhere, Category="Placement")
    bool bSkipUncoveredRoads = true;
};
