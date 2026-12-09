// Copyright Epic Games, Inc. All Rights Reserved.

#include "GDALWrapper.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "HAL/FileManager.h"

THIRD_PARTY_INCLUDES_START
#include "cpl_conv.h"
#include "gdal.h"
#include "ogr_srs_api.h"
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogGDALWrapper, Log, All);

void FGDALWrapperModule::StartupModule()
{
	const FString BaseDir = IPluginManager::Get().FindPlugin("GeoSim")->GetBaseDir();
	const FString LibraryDir = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(BaseDir, TEXT("Binaries/ThirdParty/GDALLibrary/Win64")));
	const FString LibraryPath = FPaths::Combine(LibraryDir, TEXT("gdal313.dll"));
	// Delay linking lets us explicitly load GDAL from the plugin before the first API call.
	// Temporarily expose sibling DLLs (PROJ, SQLite, etc.) while resolving GDAL's dependencies.
	FPlatformProcess::PushDllDirectory(*LibraryDir);
	GDALLibraryHandle = FPlatformProcess::GetDllHandle(*LibraryPath);
	if (!GDALLibraryHandle)
	{
		FPlatformProcess::PopDllDirectory(*LibraryDir);
		UE_LOG(LogGDALWrapper, Error, TEXT("Failed to load GDAL from %s; check its dependent DLLs."), *LibraryPath);
		return;
	}
	FPlatformProcess::PopDllDirectory(*LibraryDir);

	// Tell GDAL where its supporting files live
	// Pass UTF-8 so plugin paths containing non-ASCII characters are supported
	const FString DataDir = FPaths::Combine(BaseDir, TEXT("Resources/GDAL"));
	const FString GdalDataDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataDir, TEXT("gdal")));
	const FString ProjDataDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(DataDir, TEXT("proj")));
	if (!IFileManager::Get().DirectoryExists(*GdalDataDir)
		|| !IFileManager::Get().FileExists(*FPaths::Combine(ProjDataDir, TEXT("proj.db"))))
	{
		UE_LOG(LogGDALWrapper, Error, TEXT("Missing GDAL/PROJ runtime data under %s"), *DataDir);
		return;
	}
	CPLSetConfigOption("GDAL_DATA", TCHAR_TO_UTF8(*GdalDataDir));
	const FTCHARToUTF8 ProjPathUtf8(*ProjDataDir);
	const char* ProjPaths[] = { ProjPathUtf8.Get(), nullptr };
	OSRSetPROJSearchPaths(ProjPaths);
	// Register the available raster and vector drivers after configuring resource paths.
	GDALAllRegister();

	UE_LOG(LogGDALWrapper, Log, TEXT("Initialized GDAL %s with %d drivers."),
		UTF8_TO_TCHAR(GDALVersionInfo("RELEASE_NAME")), GDALGetDriverCount());
}

void FGDALWrapperModule::ShutdownModule()
{
	if (GDALLibraryHandle)
	{
		// Consumers must close datasets and stop GDAL work before this module shuts down.
		// Release GDAL driver state and PROJ resources before releasing our DLL handle.
		GDALDestroy();
		OSRCleanup();
		FPlatformProcess::FreeDllHandle(GDALLibraryHandle);
		GDALLibraryHandle = nullptr;
	}
}

IMPLEMENT_MODULE(FGDALWrapperModule, GDALWrapper)
