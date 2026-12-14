#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RoadGenerator.generated.h"

class ARoadScene;
class ALandscape;
class ULandscapeSplineControlPoint;
class ULandscapeSplineSegment;
class ALandscapeGenerator;
class URoadPipelinePreset;
class USplineComponent;
struct FRoadSplinePath;

UCLASS()
class ROADGENERATION_API ARoadGenerator : public AActor
{
    GENERATED_BODY()
public:
    ARoadGenerator();
    UPROPERTY(EditAnywhere, Category="Roads|Import")
    TObjectPtr<URoadPipelinePreset> Preset;
    UPROPERTY(EditInstanceOnly, Category="Roads|Import")
    TObjectPtr<ALandscapeGenerator> LandscapeGenerator;
    UPROPERTY(VisibleInstanceOnly, Category="Roads|Overpass", meta=(MultiLine="true"))
    FString OverpassQuery;
    UPROPERTY(VisibleInstanceOnly, Transient, Category="Roads|Status")
    FString Status{TEXT("Ready")};
    UPROPERTY(VisibleInstanceOnly, Category="Roads|Results")
    TArray<TObjectPtr<USplineComponent>> GeneratedSplines;

    UPROPERTY(VisibleInstanceOnly, Category="Roads|Results")
    TObjectPtr<ARoadScene> GeneratedRoadScene;

    UPROPERTY(EditAnywhere, Category="Roads|Landscape Splines", meta=(Units="%", ClampMin="0.01", ToolTip="Percentage of the generated road full width at each sample, including the road width scale. 100 matches the road borders."))
    double LandscapeSplineWidthPercent = 100.0;
    UPROPERTY(EditAnywhere, Category="Roads|Landscape Splines", meta=(Units="cm", ClampMin="0"))
    double LandscapeSplineSideFalloffCm = 200.0;
    UPROPERTY(EditAnywhere, Category="Roads|Landscape Splines", meta=(Units="cm", ToolTip="World vertical offset from the generated road surface baseline. Positive is above the road; negative is below."))
    double LandscapeSplineHeightOffsetCm = 0.0;
    UPROPERTY(EditAnywhere, Category="Roads|Landscape Splines", meta=(Units="cm", ClampMin="1"))
    double LandscapeSplinePointSpacingCm = 500.0;
    UPROPERTY(VisibleInstanceOnly, Category="Roads|Results")
    TArray<TObjectPtr<ULandscapeSplineControlPoint>> GeneratedLandscapeSplinePoints;
    UPROPERTY(VisibleInstanceOnly, Category="Roads|Results")
    TArray<TObjectPtr<ULandscapeSplineSegment>> GeneratedLandscapeSplineSegments;

    UFUNCTION(CallInEditor, Category="Roads|Landscape Splines", meta=(DisplayName="Create Landscape Splines from Generated Roads"))
    void CreateLandscapeSplines();

    UFUNCTION(CallInEditor, Category="Roads|Landscape Splines", meta=(DisplayName="Delete Generated Landscape Splines"))
    void DeleteGeneratedLandscapeSplines();

    UFUNCTION(CallInEditor, Category="Roads", meta=(DisplayName="Generate Roads from OSM"))
    void GenerateRoads();

    UFUNCTION(CallInEditor, Category="Roads", meta=(DisplayName="Remove Generated Roads and Splines"))
    void RemoveGeneratedRoadsAndSplines();

    UFUNCTION(CallInEditor, Category="Roads", meta=(DisplayName="Generate Roads from Preview Splines"))
    void GenerateRoadsFromSplines();

    UFUNCTION(CallInEditor, Category="Roads|Overpass", meta=(DisplayName="Generate Overpass Query"))
    void GenerateOverpassQuery();
    UFUNCTION(CallInEditor, Category="Roads", meta=(DisplayName="Generate Road Splines"))
    void GenerateRoadSplines();
private:
    void RemoveLandscapeSplines();
    TOptional<TArray<FRoadSplinePath>> PrepareRoadPaths();
    void BuildRoads(const TArray<FRoadSplinePath>& Paths);
    bool ProjectPath(FRoadSplinePath& Path, const ALandscape& Landscape) const;
};
