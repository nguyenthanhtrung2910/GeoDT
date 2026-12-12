#pragma once
#include "Pipeline/ImagePipeline.h"
#include "Blocks/PlanTiles.h"
#include "Blocks/DownloadTiles.h"
#include "Blocks/OpenTiles.h"
#include "Blocks/GeoreferenceTiles.h"
#include "Blocks/BuildMosaic.h"
#include "Blocks/CropRaster.h"
#include "Blocks/EncodeHeightmapPNG.h"

class TERRAINDOWNLOADER_API FHeightmapPipeline : public TImagePipeline<FHeightMapResult>
{
public:
	FHeightmapPipeline(const FTileParams& TileParams, FDownloadParams DownloadParams, FPNGParams PNGParams,
	                   FGeoreferenceParams GeoParams = {}, FBuildMosaicParams MosaicParams = {});
	virtual FResult Run(const FBlockContext& Context) const override;

private:
	FPlanTiles Plan;
	FDownloadTiles Download;
	FOpenTiles Open;
	FGeoreferenceTiles Georeference;
	FBuildMosaic Mosaic;
	FCropRaster Crop;
	FEncodeHeightmapPNG Encode;
};
