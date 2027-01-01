using System.IO;
using UnrealBuildTool;

public class CallsignProbe : ModuleRules
{
	public CallsignProbe(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] {
			"ApplicationCore", "Core", "CoreUObject", "Engine", "InputCore", "RenderCore", "RHI", "MeshDescription", "StaticMeshDescription", "Slate", "SlateCore"
		});
		// Только заголовок границы на чистом C. Сама библиотека ядра открывается при запуске по пути из командной строки.
		PrivateIncludePaths.Add(Path.GetFullPath(Path.Combine(ModuleDirectory, "../../../bridge")));
	}
}
