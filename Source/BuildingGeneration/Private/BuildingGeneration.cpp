#include "BuildingGeneration.h"

void FBuildingGenerationModule::StartupModule()
{
	// Build dependencies alone do not guarantee module startup order.
	FModuleManager::LoadModuleChecked<IModuleInterface>("GDALWrapper");
}

IMPLEMENT_MODULE(FBuildingGenerationModule, BuildingGeneration)
