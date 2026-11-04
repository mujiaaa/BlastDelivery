// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class BlastDelivery568 : ModuleRules
{
	public BlastDelivery568(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// Keep file-local helpers isolated in clean editor and packaged builds.
		bUseUnity = false;
	
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "PhysicsCore", "AIModule", "NavigationSystem" });
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd" });
		}

		PrivateDependencyModuleNames.AddRange(new string[] { "RenderCore", "Slate", "SlateCore", "ApplicationCore", "MeshDescription", "StaticMeshDescription" });

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });
		
		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
