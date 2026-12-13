using UnrealBuildTool;

public class BuildingGeneration : ModuleRules
{
	public BuildingGeneration(ReadOnlyTargetRules target) : base(target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(["Core", "CoreUObject", "Engine"]);
		// Load GDAL through its wrapper and link native API calls through GDALLibrary.
		PrivateDependencyModuleNames.AddRange(["GDALWrapper", "GDALLibrary", "TerrainDownloader", "Landscape", "UnrealEd", "GeometryCore", "GeometryFramework"]);
	}
}
