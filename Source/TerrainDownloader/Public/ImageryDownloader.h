#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Pipeline/BlockContext.h"
#include "ImageryDownloader.generated.h"

UENUM()
enum class EImageryAreaInput : uint8
{
	Bounds UMETA(DisplayName = "GeoBounds (Minimum / Maximum)"),
	Area UMETA(DisplayName = "GeoArea (Center / Half Extent)")
};

// Editor controls for downloading tiled imagery and saving a cropped PNG.
UCLASS()
class TERRAINDOWNLOADER_API AImageryDownloader : public AActor
{
	GENERATED_BODY()

public:
	AImageryDownloader();

	UPROPERTY(EditAnywhere, Category = "Imagery|Area")
	EImageryAreaInput AreaInput = EImageryAreaInput::Bounds;

	UPROPERTY(EditAnywhere, Category = "Imagery|Area", meta = (ToolTip = "CRS of the requested bounds, such as EPSG:4326 or EPSG:3857. Coordinates use this CRS's native units."))
	FString CoordinateReferenceSystem = TEXT("EPSG:4326");

	UPROPERTY(EditAnywhere, Category = "Imagery|Area", meta = (EditCondition = "AreaInput == EImageryAreaInput::Bounds", EditConditionHides, ToolTip = "Bottom-left X/Y in CRS units. Geographic CRS: longitude/latitude; projected CRS: easting/northing."))
	FVector2D Minimum = FVector2D(0.0, 0.0);

	UPROPERTY(EditAnywhere, Category = "Imagery|Area", meta = (EditCondition = "AreaInput == EImageryAreaInput::Bounds", EditConditionHides, ToolTip = "Top-right X/Y in the same CRS units as Minimum."))
	FVector2D Maximum = FVector2D(0.01, 0.01);

	UPROPERTY(EditAnywhere, Category = "Imagery|Area", meta = (EditCondition = "AreaInput == EImageryAreaInput::Area", EditConditionHides, ToolTip = "Center X/Y in the selected CRS's native units."))
	FVector2D Center = FVector2D(0.005, 0.005);

	UPROPERTY(EditAnywhere, Category = "Imagery|Area", meta = (EditCondition = "AreaInput == EImageryAreaInput::Area", EditConditionHides, ClampMin = "0", ToolTip = "Distance from the center to each edge, in the selected CRS's native units. Full size is twice this value."))
	FVector2D HalfExtent = FVector2D(0.005, 0.005);

	UPROPERTY(EditAnywhere, Category = "Imagery|Tiles", meta = (ToolTip = "Standard Slippy tile URL template. Substitutes {z}, {x}, {y} without appending a path."))
	FString TileUrlTemplate = TEXT("https://elevation3d.arcgis.com/arcgis/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}");

	UPROPERTY(EditAnywhere, Category = "Imagery|Tiles", meta = (ClampMin = "0", ClampMax = "30", ToolTip = "Slippy zoom level. The service must provide tiles at this level."))
	int32 ZoomLevel = 12;

	UPROPERTY(EditAnywhere, Category = "Imagery|Download", meta = (ClampMin = "1"))
	int32 MaxConcurrentRequests = 4;

	UPROPERTY(EditAnywhere, Category = "Imagery|Download", meta = (ClampMin = "0"))
	int32 MaxRetries = 3;

	UPROPERTY(EditAnywhere, Category = "Imagery|Download", meta = (ClampMin = "0.1"))
	double TimeoutSeconds = 30.0;

	UPROPERTY(EditAnywhere, Category = "Imagery|Download", meta = (ClampMin = "1", ToolTip = "Limit for retained downloaded payloads in MiB; decoded datasets use additional memory."))
	int32 MaxDownloadedMiB = 256;


    UPROPERTY(EditAnywhere, Category = "Imagery|PNG", meta = (ToolTip = "Relative paths use the project's Saved directory. An existing file is overwritten."))
    FString OutputFilePath = TEXT("Imagery/image.png");

    UPROPERTY(VisibleAnywhere, Transient, Category = "Imagery|Status")
    bool bIsRunning = false;

    UPROPERTY(VisibleAnywhere, Transient, Category = "Imagery|Status")
    double Progress = 0.0;

    UPROPERTY(VisibleAnywhere, Transient, Category = "Imagery|Status")
    FString Status = TEXT("Ready");

    UPROPERTY(VisibleAnywhere, Transient, Category = "Imagery|Status")
    FIntPoint Resolution{};

    UPROPERTY(VisibleAnywhere, Transient, Category = "Imagery|Status")
    FString SavedFilePath;

    UFUNCTION(CallInEditor, Category = "Imagery")
    void DownloadImage();

    UFUNCTION(CallInEditor, Category = "Imagery")
    void CancelDownload();

    virtual void Destroyed() override;
    virtual void BeginDestroy() override;

private:
    TOptional<FTerrainCancellationSource> ActiveCancellation;
};
