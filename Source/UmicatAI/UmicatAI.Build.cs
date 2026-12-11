// Copyright (c) 2026 Colorface Inc. MIT License.

using UnrealBuildTool;

public class UmicatAI : ModuleRules
{
    public UmicatAI(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "HTTP",
            "Json",
            "JsonUtilities",
        });

        // The SDK deliberately does NOT depend on OnlineSubsystemSteam: the developer
        // supplies the Web API ticket (see UUmicatAISubsystem::SetSteamTicketProvider),
        // because the identity-scoped GetAuthTicketForWebApi is often only reachable
        // through the Steamworks SDK directly, not the online subsystem. See CLAUDE.md.
    }
}
