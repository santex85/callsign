using UnrealBuildTool;

public class CallsignProbeTarget : TargetRules
{
	public CallsignProbeTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		ExtraModuleNames.Add("CallsignProbe");
	}
}
