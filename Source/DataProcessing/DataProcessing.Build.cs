using UnrealBuildTool;

public class DataProcessing : ModuleRules
{
    public DataProcessing(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(["Core", "Engine"]);
    }
}
