#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RoadGenerator.generated.h"

class ARoadScene;
class ALandscape;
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
    TOptional<TArray<FRoadSplinePath>> PrepareRoadPaths();
    void BuildRoads(const TArray<FRoadSplinePath>& Paths);
    bool ProjectPath(FRoadSplinePath& Path, const ALandscape& Landscape) const;
};
