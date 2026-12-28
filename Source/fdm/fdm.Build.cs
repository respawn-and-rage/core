using UnrealBuildTool;
public class fdm : ModuleRules
{
    public fdm(ReadOnlyTargetRules Target) : base(Target)
    {
        // Slate and the native Dock icon read these loose files at runtime.
        RuntimeDependencies.Add("$(ProjectDir)/Branding/logo.png", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Branding/icon.png", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Branding/Credits.txt", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Build/GameVersion.txt", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Branding/Fonts/Teko/Fonts/Teko-SemiBold.ttf", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Branding/Fonts/Teko/Fonts/Teko-Variable.ttf", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Branding/Fonts/Teko/ThirdPartyLicenses/Teko-OFL.txt", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Branding/Fonts/Teko/CREDITS.txt", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Config/GameplayMessages/respawn-and-rage-gameplay-messages.en-US.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/scripts/export-match-stats.py", StagedFileType.NonUFS);
        PrivateDependencyModuleNames.Add("Json");
        // Clients ship the untrusted P2P credential; the dedicated server gets its own credential from RR_EOS_* at runtime.
        if (Target.Type != TargetType.Server && System.IO.File.Exists(System.IO.Path.Combine(ModuleDirectory, "../../Config/EOS.local.ini")))
            RuntimeDependencies.Add("$(ProjectDir)/Config/EOS.local.ini", StagedFileType.NonUFS);
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        if (Target.Platform == UnrealTargetPlatform.Mac) PublicFrameworks.Add("QuartzCore");
        if (Target.Platform == UnrealTargetPlatform.Mac && Target.Configuration != UnrealTargetConfiguration.Shipping)
            PrivateIncludePathModuleNames.Add("MetalRHI");
        PublicDependencyModuleNames.AddRange(new [] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "UMG", "Slate", "SlateCore", "AIModule", "Niagara" });
        PrivateDependencyModuleNames.AddRange(new [] { "RenderCore", "RHI", "Sockets", "Networking", "OnlineSubsystemEOS", "OnlineSubsystem", "OnlineSubsystemUtils", "SocketSubsystemEOS", "Icmp", "EOSSDK", "EOSShared" });
        PrivateDependencyModuleNames.AddRange(new [] { "ApplicationCore", "AudioMixer" });
        PrivateDependencyModuleNames.AddRange(new [] { "PhysicsCore", "CascadeRuntime" });
        PrivateDependencyModuleNames.AddRange(new [] { "ClothingSystemRuntimeCommon", "ClothingSystemRuntimeInterface", "ChaosCloth" });
        PrivateDependencyModuleNames.AddRange(new [] { "PCG" });
        PrivateDependencyModuleNames.AddRange(new [] { "GeometryCore", "GeometryFramework", "NetCore" });
        if (Target.bBuildEditor) PrivateDependencyModuleNames.AddRange(new [] { "MeshDescription", "StaticMeshDescription", "SkeletalMeshDescription", "AnimationCore", "AssetRegistry", "NiagaraEditor", "ClothingSystemEditor", "ClothingSystemEditorInterface", "SkeletalMeshEditor", "AnimGraph", "AnimGraphRuntime", "BlueprintGraph", "SourceControl", "UnrealEd" });
    }
}
