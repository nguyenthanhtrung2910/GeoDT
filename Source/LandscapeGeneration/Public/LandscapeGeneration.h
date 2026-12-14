#pragma once

#include "Modules/ModuleManager.h"

// Coordinates terrain downloads and processing; GDALBridge owns GDAL's lifetime.
class LANDSCAPEGENERATION_API FLandscapeGenerationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
