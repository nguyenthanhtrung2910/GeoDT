using UnrealBuildTool;

public class LandscapeGeneration : ModuleRules
{
	public LandscapeGeneration(ReadOnlyTargetRules target) : base(target)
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
