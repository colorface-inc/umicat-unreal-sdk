// Copyright (c) 2026 Colorface Inc. MIT License.

using UnrealBuildTool;

// Editor-only test module (ADR-070 layer 3). Holds the headless e2e commandlet that
// drives UUmicatAISubsystem against prod. Never part of a packaged game — the .uplugin
// lists it as "Editor". Not shipped behaviour; the SDK itself is the "UmicatAI" module.
public class UmicatAITests : ModuleRules
{
    public UmicatAITests(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "HTTP",
            "Json",
            "UmicatAI",
        });
    }
}
