#pragma once

#include "Modules/ModuleManager.h"

// Coordinates terrain downloads and processing; GDALBridge owns GDAL's lifetime.
class TERRAINDOWNLOADER_API FTerrainDownloaderModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
