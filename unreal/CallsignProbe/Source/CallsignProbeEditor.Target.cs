using UnrealBuildTool;

public class CallsignProbeEditorTarget : TargetRules
{
	public CallsignProbeEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V8;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
		ExtraModuleNames.Add("CallsignProbe");
	}
}
