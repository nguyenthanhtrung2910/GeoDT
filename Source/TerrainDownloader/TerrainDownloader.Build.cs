using UnrealBuildTool;

public class TerrainDownloader : ModuleRules
{
	public TerrainDownloader(ReadOnlyTargetRules target) : base(target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");

		// Keep HTTP, service metadata parsing, and raster processing behind this module's API.
		PrivateDependencyModuleNames.AddRange(
			[
				"HTTP",
				"Json",
				"GDALWrapper"
			]
		);
	}
}
