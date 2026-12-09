// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GDALWrapper : ModuleRules
{
	public GDALWrapper(ReadOnlyTargetRules target) : base(target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicIncludePaths.AddRange(
			[
				// ... add public include paths required here ...
			]
		);
				
		
		PrivateIncludePaths.AddRange(
			[
				// ... add other private include paths required here ...
			]
		);
			
		
		PublicDependencyModuleNames.AddRange(
			[
				"Core",
				"GDALLibrary",
				"Projects"
				// ... add other public dependencies that you statically link with here ...
			]
		);
			
		
		PrivateDependencyModuleNames.AddRange(
			[
				// ... add private dependencies that you statically link with here ...	
			]
		);
		
		
		DynamicallyLoadedModuleNames.AddRange(
			[
				// ... add any modules that your module loads dynamically here ...
			]
		);
	}
}
