#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Pipeline/ImagePipelineExecution.h"
#include "BlockIOs.h"
#include "TerrainDownloadActor.generated.h"

class ALandscape;

UENUM()
enum class ETerrainAreaInput : uint8
{
	Bounds UMETA(DisplayName = "GeoBounds (Minimum / Maximum)"),
	Area UMETA(DisplayName = "GeoArea (Center / Half Extent)")
};

// Editor controls for the bounds -> tiles -> mosaic -> crop -> PNG pipeline.
UCLASS()
class TERRAINDOWNLOADER_API ATerrainDownloadActor : public AActor
{
	GENERATED_BODY()

public:
	ATerrainDownloadActor();

	UPROPERTY(EditAnywhere, Category = "Terrain|Area")
	ETerrainAreaInput AreaInput = ETerrainAreaInput::Bounds;

	UPROPERTY(EditAnywhere, Category = "Terrain|Area", meta = (ToolTip = "CRS of the requested bounds, such as EPSG:4326 or EPSG:3857. Coordinates use this CRS's native units."))
	FString CoordinateReferenceSystem = TEXT("EPSG:4326");

	UPROPERTY(EditAnywhere, Category = "Terrain|Area", meta = (EditCondition = "AreaInput == ETerrainAreaInput::Bounds", EditConditionHides, ToolTip = "Bottom-left X/Y in CRS units. Geographic CRS: longitude/latitude; projected CRS: easting/northing."))
	FVector2D Minimum = FVector2D(0.0, 0.0);

	UPROPERTY(EditAnywhere, Category = "Terrain|Area", meta = (EditCondition = "AreaInput == ETerrainAreaInput::Bounds", EditConditionHides, ToolTip = "Top-right X/Y in the same CRS units as Minimum."))
	FVector2D Maximum = FVector2D(0.01, 0.01);

	UPROPERTY(EditAnywhere, Category = "Terrain|Area", meta = (EditCondition = "AreaInput == ETerrainAreaInput::Area", EditConditionHides, ToolTip = "Center X/Y in the selected CRS's native units."))
	FVector2D Center = FVector2D(0.005, 0.005);

	UPROPERTY(EditAnywhere, Category = "Terrain|Area", meta = (EditCondition = "AreaInput == ETerrainAreaInput::Area", EditConditionHides, ClampMin = "0", ToolTip = "Distance from the center to each edge, in the selected CRS's native units. Full size is twice this value."))
	FVector2D HalfExtent = FVector2D(0.005, 0.005);

	UPROPERTY(EditAnywhere, Category = "Terrain|Tiles", meta = (ToolTip = "Standard Slippy tile URL template. Substitutes {z}, {x}, {y} without appending a path."))
	FString TileUrlTemplate = TEXT("https://elevation3d.arcgis.com/arcgis/rest/services/WorldElevation3D/Terrain3D/ImageServer/tile/{z}/{y}/{x}");

	UPROPERTY(EditAnywhere, Category = "Terrain|Tiles", meta = (ClampMin = "0", ClampMax = "30", ToolTip = "Slippy zoom level. The service must provide tiles at this level."))
	int32 ZoomLevel = 12;

	UPROPERTY(EditAnywhere, Category = "Terrain|Download", meta = (ClampMin = "1"))
	int32 MaxConcurrentRequests = 4;

	UPROPERTY(EditAnywhere, Category = "Terrain|Download", meta = (ClampMin = "0"))
	int32 MaxRetries = 3;

	UPROPERTY(EditAnywhere, Category = "Terrain|Download", meta = (ClampMin = "0.1"))
	double TimeoutSeconds = 30.0;

	UPROPERTY(EditAnywhere, Category = "Terrain|Download", meta = (ClampMin = "1", ToolTip = "Limit for retained downloaded payloads in MiB; decoded datasets use additional memory."))
	int32 MaxDownloadedMiB = 256;

	UPROPERTY(EditAnywhere, Category = "Terrain|PNG", meta = (ToolTip = "Save the encoded height samples to PNG as well as returning them in memory."))
	bool bSavePNGToFile = true;

	UPROPERTY(EditAnywhere, Category = "Terrain|PNG", meta = (EditCondition = "bSavePNGToFile", ToolTip = "Destination PNG file. Relative paths are resolved from the project's Saved directory. An existing file is overwritten."))
	FString OutputFilePath = TEXT("Terrain/heightmap.png");

	UPROPERTY(EditAnywhere, Category = "Terrain|Landscape", meta = (ToolTip = "Remove ceil(padding / quads per component) component rows or columns from the fitted layout. May crop real image data. Keeps at least one component per axis."))
	bool bTrimLandscapePadding = false;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "Terrain|Landscape")
	TWeakObjectPtr<ALandscape> SpawnedLandscape;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "Terrain|Landscape")
	bool bHasCachedHeightmap = false;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Terrain|Status")
	bool bIsRunning = false;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Terrain|Status", meta = (ClampMin = "0", ClampMax = "1"))
	double Progress = 0.0;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Terrain|Status")
	FString Status = TEXT("Ready");

	UPROPERTY(VisibleAnywhere, Transient, Category = "Terrain|Status")
	double MinElevationMeters = 0.0;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Terrain|Status")
	double MaxElevationMeters = 0.0;

	UFUNCTION(CallInEditor, Category = "Terrain", meta = (DisplayName = "Prepare Heightmap"))
	void DownloadPNG();

	UFUNCTION(CallInEditor, Category = "Terrain", meta = (DisplayName = "Spawn Landscape"))
	void SpawnLandscape();

	// Game-thread handoff: take ownership of an encoded heightmap without spawning terrain.
	void CacheHeightmap(FPNGResult Heightmap);

	UFUNCTION(CallInEditor, Category = "Terrain", meta = (DisplayName = "Cancel Download"))
	void CancelDownload();

	virtual void Destroyed() override;
	virtual void BeginDestroy() override;

private:
	TOptional<TTerrainPipelineRun<FPNGResult>> ActiveRun;
	TOptional<FPNGResult> CachedHeightmap;
};
