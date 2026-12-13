#pragma once
#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

// Apply standard Slippy georeferencing using each tile's retained ID.
class TERRAINDOWNLOADER_API FGeoreferenceTiles : public IImagePipelineBlock
{
public:
	explicit FGeoreferenceTiles(FImagePipeline& InPipeline, FGeoreferenceParams InParams = {});
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;

private:
	FGeoreferenceParams Params;
	static TOptional<FImagePipelineError> CalculateBoundsAndSpan(FGeoBounds& Bounds, double& Span,
	                                                             const FElevationTileId& Id);
	TOptional<FImagePipelineError> AddGeoreference(FRasterDataset& Raster, const FGeoBounds& Bounds,
	                                               const FVector2D& Span) const;
};
