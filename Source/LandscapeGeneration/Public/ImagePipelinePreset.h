#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Pipeline/BlockParams.h"
#include "ImagePipelinePreset.generated.h"

UENUM()
enum class EImagePipelineAreaInput : uint8
{
	Bounds UMETA(DisplayName = "GeoBounds (Minimum / Maximum)"),
	Area UMETA(DisplayName = "GeoArea (Center / Half Extent)")
};

UENUM()
enum class EImagePipelineOutputType : uint8
{
	Heightmap,
	Imagery
};

// Configuration for one pipeline run, including its requested area and output type.
UCLASS(BlueprintType)
class LANDSCAPEGENERATION_API UImagePipelinePreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Output")
	EImagePipelineOutputType OutputType = EImagePipelineOutputType::Heightmap;

	UPROPERTY(EditAnywhere, Category = "Area")
	EImagePipelineAreaInput AreaInput = EImagePipelineAreaInput::Bounds;
	UPROPERTY(EditAnywhere, Category = "Area",
		meta = (ToolTip =
			"CRS of the requested bounds, such as EPSG:4326 or EPSG:3857. Coordinates use this CRS's native units."))
	FString CoordinateReferenceSystem = TEXT("EPSG:4326");
	UPROPERTY(EditAnywhere, Category = "Area",
		meta = (EditCondition = "AreaInput == EImagePipelineAreaInput::Bounds", EditConditionHides, ToolTip =
			"Bottom-left X/Y in CRS units. Geographic CRS: longitude/latitude; projected CRS: easting/northing."))
	FVector2D Minimum = FVector2D(0.0, 0.0);
	UPROPERTY(EditAnywhere, Category = "Area",
		meta = (EditCondition = "AreaInput == EImagePipelineAreaInput::Bounds", EditConditionHides, ToolTip =
			"Top-right X/Y in the same CRS units as Minimum."))
	FVector2D Maximum = FVector2D(0.01, 0.01);
	UPROPERTY(EditAnywhere, Category = "Area",
		meta = (EditCondition = "AreaInput == EImagePipelineAreaInput::Area", EditConditionHides, ToolTip =
			"Center X/Y in the selected CRS's native units."))
	FVector2D Center = FVector2D(0.005, 0.005);
	UPROPERTY(EditAnywhere, Category = "Area",
		meta = (EditCondition = "AreaInput == EImagePipelineAreaInput::Area", EditConditionHides, ClampMin = "0",
			ToolTip =
			"Distance from the center to each edge, in the selected CRS's native units. Full size is twice this value."
		))
	FVector2D HalfExtent = FVector2D(0.005, 0.005);

	UPROPERTY(EditAnywhere, Category="Tiles", meta=(ToolTip="Slippy URL template using {z}, {x}, {y}."))
	FString TileUrlTemplate = TEXT(
		"https://elevation3d.arcgis.com/arcgis/rest/services/WorldElevation3D/Terrain3D/ImageServer/tile/{z}/{y}/{x}");
	UPROPERTY(EditAnywhere, Category="Tiles", meta=(ClampMin="0", ClampMax="30"))
	int32 ZoomLevel = 12;
	UPROPERTY(EditAnywhere, Category="PNG",
		meta=(EditCondition="OutputType == EImagePipelineOutputType::Heightmap", ToolTip=
			"Imagery always saves a PNG file."))
	bool bSavePNGToFile = true;
	UPROPERTY(EditAnywhere, Category="PNG",
		meta=(EditCondition="bSavePNGToFile || OutputType == EImagePipelineOutputType::Imagery", EditConditionHides,
			ToolTip=
			"Relative paths use the project's Saved directory."))
	FString OutputFilePath = TEXT("Terrain/heightmap.png");

	// Download limits for this pipeline run.
	UPROPERTY(EditAnywhere, Category="Download", meta=(ClampMin="1"))
	int32 MaxConcurrentRequests = 4;
	UPROPERTY(EditAnywhere, Category="Download", meta=(ClampMin="0"))
	int32 MaxRetries = 3;
	UPROPERTY(EditAnywhere, Category="Download", meta=(ClampMin="0.1"))
	double TimeoutSeconds = 30;
	UPROPERTY(EditAnywhere, Category="Download", meta=(ClampMin="1"))
	int32 MaxDownloadedMiB = 256;

	FGeoBounds GetBounds() const;
};
