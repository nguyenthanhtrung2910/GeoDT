using UnrealBuildTool;

public class RoadGeneration : ModuleRules
{
    public RoadGeneration(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(["Core", "CoreUObject", "Engine", "GDALBridge", "DataProcessing"]);
        PrivateDependencyModuleNames.AddRange(["GDALLibrary", "TerrainDownloader", "Landscape", "UnrealEd", "RoadBuilder", "PCG"]);
    }
}
