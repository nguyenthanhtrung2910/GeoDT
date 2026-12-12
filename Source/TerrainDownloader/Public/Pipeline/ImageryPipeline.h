#pragma once
#include "Pipeline/ImagePipeline.h"
#include "Blocks/PlanTiles.h"
#include "Blocks/DownloadTiles.h"
#include "Blocks/OpenTiles.h"
#include "Blocks/GeoreferenceTiles.h"
#include "Blocks/BuildMosaic.h"
#include "Blocks/CropRaster.h"
#include "Blocks/EncodeImagePNG.h"

class TERRAINDOWNLOADER_API FImageryPipeline : public TImagePipeline<FImageryResult>
{
public:
	FImageryPipeline(const FTileParams& TileParams, FDownloadParams DownloadParams, FImagePNGParams PNGParams,
	                 FGeoreferenceParams GeoParams = {.PixelLayout = ETilePixelLayout::ImagePixels},
	                 FBuildMosaicParams MosaicParams = {.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource});
	virtual FResult Run(const FBlockContext& Context) const override;

private:
	FPlanTiles Plan;
	FDownloadTiles Download;
	FOpenTiles Open;
	FGeoreferenceTiles Georeference;
	FBuildMosaic Mosaic;
	FCropRaster Crop;
	FEncodeImagePNG Encode;
};
