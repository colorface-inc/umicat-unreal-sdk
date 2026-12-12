// Copyright (c) 2026 Colorface Inc. MIT License.
#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "UmicatSdkE2ECommandlet.generated.h"

/**
 * ADR-070, verification layer 3 (scripted) — the Unreal port of the Godot SDK's
 * tests/sdk_test.gd and the Unity SDK's Tests/SdkE2E.cs. A commandlet so it runs
 * headless with no RHI and no game:
 *
 *   UnrealEditor <proj>.uproject -run=UmicatSdkE2E -unattended -nullrhi -nopause
 *
 * driven per phase by env vars, exactly as the Unity test is driven by -runTests:
 *
 *   UMICAT_PHASE   = dev | dev_bad | a | b
 *   UMICAT_PROJECT = the AI-service project id (public)
 *   UMICAT_BASE    = override the API base (optional; default https://api.umicat.ai)
 *   UMICAT_DEV_TOKEN = a umicat access token for the dev phases
 *
 * It prints one line per claim — "UMICATE2E PASS <name>" / "UMICATE2E FAIL <name> — <detail>" —
 * then "UMICATE2E DONE <failures>", a marker the Node driver
 * (umicat-infra/playwright/ai-service-unreal-sdk-e2e.mjs) greps regardless of UE's
 * log prefix. Exit code is the failure count.
 *
 * The Steam phases (a, b) need a fresh Web API ticket each sign-in; a commandlet
 * has no Steam client, so they are wired through a ticket provider only once the
 * host has the Steamworks SDK. Until then only dev / dev_bad run (driver DEV_ONLY=1).
 */
UCLASS()
class UUmicatSdkE2ECommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    virtual int32 Main(const FString& Params) override;
};
