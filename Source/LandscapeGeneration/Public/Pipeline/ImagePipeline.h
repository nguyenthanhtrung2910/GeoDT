#pragma once
#include "ProcessingPipeline.h"
#include "Pipeline/BlockParams.h"

struct FTileRange
{
	int32 MinColumn = 0;
	int32 MaxColumn = 0;
	int32 MinRow = 0;
	int32 MaxRow = 0;
};


// Owns stage parameters and all intermediate/output data.
class LANDSCAPEGENERATION_API FImagePipeline : public FProcessingPipeline
{
public:
	FImagePipeline();
	virtual ~FImagePipeline() override;
	FImagePipeline(const FImagePipeline&) = delete;
	FImagePipeline& operator=(const FImagePipeline&) = delete;
	FImagePipeline(FImagePipeline&&) = delete;
	FImagePipeline& operator=(FImagePipeline&&) = delete;

	// Declaration order ensures cropped/mosaic datasets close before borrowed tiles.
	TArray<FTile> Tiles;
	FRasterDataset Mosaic;
	FRasterDataset Cropped;
	TOptional<FHeightmapResult> Heightmap;
	TOptional<FImageryResult> Imagery;
	
	FImagePipelineParams Parameters{};

	// Stage 1: PlanTiles.
	FResult PlanTiles(const FBlockContext& Context);
	// Stage 2: DownloadTiles.
	FResult DownloadTiles(const FBlockContext& Context);
	// Stage 3: OpenTiles.
	FResult OpenTiles(const FBlockContext& Context);
	// Stage 4: GeoreferenceTiles.
	FResult GeoreferenceTiles(const FBlockContext& Context);
	// Stage 5: BuildMosaic.
	FResult BuildMosaic(const FBlockContext& Context);
	// Stage 6: CropRaster.
	FResult CropRaster(const FBlockContext& Context);
	// Stage 7: EncodeHeightmapPNG.
	FResult EncodeHeightmapPNG(const FBlockContext& Context);
	FResult EncodeImagePNG(const FBlockContext& Context);

	virtual TOptional<FPipelineError> Configure(const UDataAsset& Asset) override;
	virtual FResult Run(const FBlockContext& Context) override;

private:
	// Planning stage helper.
	static TPipelineResult<FTileRange> CalculateTileRange(const FGeoBounds& Bounds, int32 Zoom);
	// Opening stage helper.
	static TOptional<FPipelineError> PopulateRasterDataset(FRasterDataset& Raster, const FTile& Tile,
	                                                            const FBlockContext& Context);
	// Georeferencing stage helpers.
	static TOptional<FPipelineError> CalculateBoundsAndSpan(FGeoBounds& Bounds, double& Span,
	                                                             const FElevationTileId& Id);
	TOptional<FPipelineError> AddGeoreference(FRasterDataset& Raster, const FGeoBounds& Bounds,
	                                               const FVector2D& Span) const;
};

