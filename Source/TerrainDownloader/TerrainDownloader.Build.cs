using UnrealBuildTool;

public class TerrainDownloader : ModuleRules
{
	public TerrainDownloader(ReadOnlyTargetRules target) : base(target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(["Core", "CoreUObject", "Engine", "GDALBridge", "DataProcessing"]);

		// Keep HTTP, service metadata parsing, and raster processing behind this module's API.
		PrivateDependencyModuleNames.AddRange(
			[
				"HTTP",
                "AssetTools",
				"Json",
				"Landscape",
				"LandscapeEditor",
				"Foliage",
				"UnrealEd",
				"GDALLibrary"
			]
		);
	}
}
