#pragma once
#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Apply standard Slippy georeferencing using each tile's retained ID.
class TERRAINDOWNLOADER_API FGeoreferenceTiles
{
public:
    using FInput = TArray<FTile>;
    using FOutput = void;
    explicit FGeoreferenceTiles(FGeoreferenceParams InParams = {});
    TImagePipelineResult<FOutput> Execute(FInput& Input, const FBlockContext& Context) const;
    
private:
    static TOptional<FImagePipelineError> CalculateBoundsAndSpan(FGeoBounds& Bounds, double& Span, const FElevationTileId& Id);
    TOptional<FImagePipelineError> AddGeoreference(FRasterDataset& Raster, const FGeoBounds& Bounds, const FVector2D& Span) const;

    FGeoreferenceParams Params;
};
