#include "RoadGeneration.h"

void FRoadGenerationModule::StartupModule()
{
    FModuleManager::LoadModuleChecked<IModuleInterface>("GDALBridge");
}

IMPLEMENT_MODULE(FRoadGenerationModule, RoadGeneration)
