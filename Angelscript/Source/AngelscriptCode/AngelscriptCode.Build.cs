using System.IO;
using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class AngelscriptCode : ModuleRules
	{
		public AngelscriptCode(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Json",
				"Networking",
				"Sockets",
				"InputCore",
				"SlateCore",
				"Slate",
				"UMG",
			});

			if (Target.bBuildEditor)
			{
				PublicDependencyModuleNames.AddRange(new string[] 
				{
					"UnrealEd", 
				});
			}

			var PluginPath = Path.Combine("..", "Plugins", "Angelscript");

			/* Link to Angelscript */
			PublicIncludePaths.Add(PluginPath + "/ThirdParty/include");
			PublicIncludePaths.Add(PluginPath + "/ThirdParty/source");

			PublicLibraryPaths.Add(PluginPath + "/ThirdParty/lib");

			if (Target.Platform == UnrealTargetPlatform.PS4)
			{
				PublicDefinitions.Add("AS_PS4=1");
				PublicAdditionalLibraries.Add("angelscript-ps4");
			}
			else if (Target.Platform == UnrealTargetPlatform.XboxOne)
			{
				PublicAdditionalLibraries.Add("angelscript-xb1.lib");
			}
			else
			{
				PublicAdditionalLibraries.Add("angelscript64.lib");
				//PublicAdditionalLibraries.Add("angelscript64d.lib");
			}

			/* Make sure we have a macro for debuggame */
			if (Target.Configuration == UnrealTargetConfiguration.DebugGame)
				PublicDefinitions.Add("UE_BUILD_DEBUGGAME=1");
			else
				PublicDefinitions.Add("UE_BUILD_DEBUGGAME=0");
		}
	}
}
