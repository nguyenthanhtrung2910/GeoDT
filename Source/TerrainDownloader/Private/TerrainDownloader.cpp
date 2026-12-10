#include "TerrainDownloader.h"

#include "Modules/ModuleManager.h"

void FTerrainDownloaderModule::StartupModule()
{
	// Build dependencies do not guarantee StartupModule order. Initialize the wrapper
	// before terrain jobs can use GDAL and keep it available through our shutdown.
	FModuleManager::LoadModuleChecked<IModuleInterface>("GDALWrapper");
	// Load HTTP here so workers never need to initialize its module on first use.
	FModuleManager::LoadModuleChecked<IModuleInterface>("HTTP");
}

void FTerrainDownloaderModule::ShutdownModule()
{
	// Future download/processing jobs must be cancelled and joined here before GDAL shuts down.
}

IMPLEMENT_MODULE(FTerrainDownloaderModule, TerrainDownloader)
