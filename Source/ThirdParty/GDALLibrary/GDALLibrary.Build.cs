// Fill out your copyright notice in the Description page of Project Settings.

using System.IO;
using UnrealBuildTool;
 
public class GDALLibrary : ModuleRules
{
	public GDALLibrary(ReadOnlyTargetRules target) : base(target)
	{
		// This module describes a prebuilt SDK; Unreal does not compile GDAL's source code.
		// GDALWrapper is the Unreal runtime module responsible for loading and initializing it.
		Type = ModuleType.External;
		// Expose headers
		PublicSystemIncludePaths.Add("$(ModuleDir)/Public");

		if (target.Platform == UnrealTargetPlatform.Win64)
		{
			// The import library resolves GDAL function symbols at link time; the DLL is needed at runtime.
			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "Win64", "gdal_i.lib"));

			// Delay-load the DLL, so we can load it from the right place first
			PublicDelayLoadDLLs.Add("gdal313.dll");

			// Stage GDAL and its dependent DLLs, preserving subdirectories beside the main DLL.
			// Native libraries must remain loose files so the operating system can load them.
			var binaryDirectory = Path.Combine(PluginDirectory, "Binaries", "ThirdParty", "GDALLibrary", "Win64");
			foreach (var binaryFile in Directory.GetFiles(binaryDirectory, "*.dll", SearchOption.AllDirectories))
			{
				RuntimeDependencies.Add(binaryFile, StagedFileType.NonUFS);
			}
			
			// GDAL/PROJ read these resources through native file APIs rather than Unreal's pak system.
			// NonUFS keeps gdal/* and proj/* (especially proj.db) as loose files in packaged builds.
			// GDALWrapper.cpp resolves these same plugin-relative locations during startup.
			var dataDirectory = Path.Combine(PluginDirectory, "Resources", "GDAL");
			foreach (var dataFile in Directory.GetFiles(dataDirectory, "*", SearchOption.AllDirectories))
			{
				RuntimeDependencies.Add(dataFile, StagedFileType.NonUFS);
			}
		}
		else
		{
			throw new BuildException("GDALLibrary currently provides binaries only for Win64.");
		}
	}
}
