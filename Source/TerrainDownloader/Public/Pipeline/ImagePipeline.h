#pragma once
#include "Pipeline/BlockContext.h"
#include "Async/Async.h"
#include "Pipeline/ImagePipelineResult.h"
#include "Pipeline/BlockParams.h"

struct FTileRange
{
	int32 MinColumn = 0;
	int32 MaxColumn = 0;
	int32 MinRow = 0;
	int32 MaxRow = 0;
};

class UImagePipelinePreset;

// Owns stage parameters and all intermediate/output data.
class TERRAINDOWNLOADER_API FImagePipeline : public TSharedFromThis<FImagePipeline, ESPMode::ThreadSafe>
{
public:
	using FResult = TImagePipelineResult<void>;
	FImagePipeline();
	~FImagePipeline();
	FImagePipeline(const FImagePipeline&) = delete;
	FImagePipeline& operator=(const FImagePipeline&) = delete;
	FImagePipeline(FImagePipeline&&) = delete;
	FImagePipeline& operator=(FImagePipeline&&) = delete;

	// Declaration order ensures cropped/mosaic datasets close before borrowed tiles.
	TArray<FTile> Tiles;
	FRasterDataset Mosaic;
	FRasterDataset Cropped;
	TOptional<FHeightMapResult> Heightmap;
	TOptional<FImageryResult> Imagery;

	void Configure(const UImagePipelinePreset& Preset, bool bImagery);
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

	FResult Run(const FBlockContext& Context);
	void AsyncRun(const FBlockContext& Context, TFunction<void(FResult&)> Completion);

private:
	// Planning stage helper.
	static TImagePipelineResult<FTileRange> CalculateTileRange(const FGeoBounds& Bounds, int32 Zoom);
	// Opening stage helper.
	static TOptional<FImagePipelineError> PopulateRasterDataset(FRasterDataset& Raster, const FTile& Tile,
	                                                            const FBlockContext& Context);
	// Georeferencing stage helpers.
	static TOptional<FImagePipelineError> CalculateBoundsAndSpan(FGeoBounds& Bounds, double& Span,
	                                                             const FElevationTileId& Id);
	TOptional<FImagePipelineError> AddGeoreference(FRasterDataset& Raster, const FGeoBounds& Bounds,
	                                               const FVector2D& Span) const;
};

// Map a block's progress into its portion of the pipeline's progress.
TERRAINDOWNLOADER_API FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count);
