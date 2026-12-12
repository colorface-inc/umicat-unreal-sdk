# Testing

The layer-3 e2e (ADR-070) drives the SDK against **prod** and asserts the
SDK-specific behaviour — shared sign-in, the 401 re-exchange, every error code,
the per-player cap — the Unreal port of the Godot/Unity e2e.

- **UE side:** `Source/UmicatAITests/` — an Editor-only module (never shipped)
  holding `UUmicatSdkE2ECommandlet`, a headless commandlet that drives the
  subsystem and prints `UMICATE2E PASS/FAIL/DONE`.
- **Driver:** `umicat-infra/playwright/ai-service-unreal-sdk-e2e.mjs` — creates an
  AI service on prod, releases a marker playbook, turns on Steam access for AppID
  480, runs the commandlet per phase, then deletes the project. The test account
  pays a fraction of a cent.

Phases: `dev` / `dev_bad` need no Steam; `a` / `b` need a real Steam ticket.
`DEV_ONLY=1` runs only the no-Steam phases.

**Validated 2026-12-11** on **UE 5.9 (macOS arm64, Xcode 27.1)**: the full e2e,
both Steam phases, `ALL CHECKS PASSED`.

## Build the commandlet

The commandlet is a package test, so it needs a host project that embeds this
plugin. A throwaway host (not committed) with the plugin symlinked (or copied)
into `Plugins/UmicatAI`, then:

```
"/Users/Shared/Epic Games/UE_5.9/Engine/Build/BatchFiles/Mac/Build.sh" \
  UmicatHostEditor Mac Development -project=<host>.uproject -waitmutex -NoUBA
```

`-NoUBA` avoids a path-aliasing issue when the plugin is symlinked out of tree.

## Run

```
UE="/Users/Shared/Epic Games/UE_5.9/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" \
UPROJECT=<abs>/host.uproject \
  node ai-service-unreal-sdk-e2e.mjs          # add DEV_ONLY=1 for no-Steam only
```

## The Steam ticket (Steam phases)

The commandlet gets a ticket from whatever the host registered via
`UmicatE2E_SetSteamTicketProvider` (declared in the test module's
`Public/UmicatSdkE2ESteam.h`) — found at runtime, so **this SDK never depends on a
Steam wrapper**. The host provides it; the host depends on Steam.

UE 5.9 bundles the Steamworks SDK (`Steamv164`), so no separate Valve download is
needed. Add this **host** module (Editor type in the host `.uproject`), put
`steam_appid.txt` = `480` in the host root (the driver also sets `SteamAppId=480`),
and have the Steam client running and signed in.

`Source/UmicatHostSteam/UmicatHostSteam.Build.cs`:

```csharp
using UnrealBuildTool;

public class UmicatHostSteam : ModuleRules
{
    public UmicatHostSteam(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Core", "CoreUObject", "Engine", "Projects", "UmicatAI", "UmicatAITests",
        });
        AddEngineThirdPartyPrivateStaticDependencies(Target, "Steamworks");
    }
}
```

`Source/UmicatHostSteam/Private/UmicatHostSteam.cpp`:

```cpp
#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"
#include "UmicatSdkE2ESteam.h"

THIRD_PARTY_INCLUDES_START
#include "steam/steam_api.h"
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogUmicatHostSteam, Display, All);

// A FRESH ticket per call — single-use, and phase a signs in twice. SteamAPI is
// pumped on the core ticker, which the e2e commandlet's wait loop drives.
class FUmicatSteamTicket
{
public:
    static FUmicatSteamTicket& Get() { static FUmicatSteamTicket I; return I; }

    void Request(TFunction<void(const FString&)> Cont)
    {
        if (!EnsureInit()) { Cont(FString()); return; }
        Pending.Add(MoveTemp(Cont));
        SteamUser()->GetAuthTicketForWebApi("umicat");   // identity MUST be "umicat"
    }

private:
    bool bInited = false;
    FTSTicker::FDelegateHandle TickHandle;
    TArray<TFunction<void(const FString&)>> Pending;

    bool EnsureInit()
    {
        if (bInited) return true;
        if (!SteamAPI_Init())
        {
            UE_LOG(LogUmicatHostSteam, Error, TEXT("SteamAPI_Init failed — Steam running and signed in, SteamAppId=480?"));
            return false;
        }
        TickHandle = FTSTicker::GetCoreTicker().AddTicker(
            FTickerDelegate::CreateLambda([](float){ SteamAPI_RunCallbacks(); return true; }), 0.f);
        bInited = true;
        return true;
    }

    STEAM_CALLBACK(FUmicatSteamTicket, OnTicket, GetTicketForWebApiResponse_t);
};

void FUmicatSteamTicket::OnTicket(GetTicketForWebApiResponse_t* R)
{
    FString Hex;
    if (R->m_eResult == k_EResultOK)
        for (int32 i = 0; i < R->m_cubTicket; ++i) Hex += FString::Printf(TEXT("%02x"), R->m_rgubTicket[i]);
    TArray<TFunction<void(const FString&)>> Waiters = MoveTemp(Pending);
    Pending.Reset();
    for (auto& W : Waiters) W(Hex);
}

class FUmicatHostSteamModule : public IModuleInterface
{
public:
    virtual void StartupModule() override
    {
        UmicatE2E_SetSteamTicketProvider([](TFunction<void(const FString&)> Cont)
        {
            FUmicatSteamTicket::Get().Request(MoveTemp(Cont));
        });
    }
};

IMPLEMENT_MODULE(FUmicatHostSteamModule, UmicatHostSteam);
```

This same code is what a real game adapts: hand the hex to the SDK's
`SetSteamTicketProvider` directly instead of through the test seam.
