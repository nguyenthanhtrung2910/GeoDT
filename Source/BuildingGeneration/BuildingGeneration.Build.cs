using UnrealBuildTool;

public class BuildingGeneration : ModuleRules
{
	public BuildingGeneration(ReadOnlyTargetRules target) : base(target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(["Core", "CoreUObject", "Engine", "GDALBridge", "DataProcessing", "PCG"]);
		// Load GDAL through its wrapper and link native API calls through GDALLibrary.
		PrivateDependencyModuleNames.AddRange([
			"GDALLibrary",
			"LandscapeGeneration",
			"Landscape",
			"UnrealEd",
			"PropertyEditor",
			"GeometryCore",
			"GeometryFramework",
			"MeshConversion",
			"MeshDescription"
		]);
	}
}
