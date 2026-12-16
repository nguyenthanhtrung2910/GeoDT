#pragma once

#include "Modules/ModuleManager.h"

class FPrioritizedCategoryDetails;

// GDALBridge owns GDAL's lifetime; this module handles building generation.
class BUILDINGGENERATION_API FBuildingGenerationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
