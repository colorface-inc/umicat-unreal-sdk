# umicat AI — Unreal Engine SDK

Give the characters in your Unreal game on Steam something to say and do, by
calling an [umicat AI service](https://docs.umicat.ai/en/docs/ai-service/overview)
over HTTPS. The plugin does the Steam sign-in, holds a short-lived per-player
token, and never ships a model key inside your build.

> Status: **0.1.0.** Builds on UE 5.9 (macOS arm64, Xcode 27.1); the layer-3 e2e
> (incl. real Steam) passes against prod (2026-12-11 — see `TESTING.md`). The
> surface mirrors the [Godot](https://github.com/colorface-inc/umicat-godot-sdk)
> and [Unity](https://github.com/colorface-inc/umicat-unity-sdk) SDKs call for
> call. For any engine, the raw
> [HTTP API](https://docs.umicat.ai/en/docs/ai-service/api) is the whole interface.

## Install

Copy this plugin into your project's `Plugins/UmicatAI/` (or the engine's
`Plugins/`), regenerate project files, and enable **umicat AI** in Edit →
Plugins. It needs the `HTTP`, `Json` and `JsonUtilities` modules (all engine
built-ins). Unreal Engine 5.3+ (uses `IHttpRequest::SetTimeout`, UE 5.4+; on
5.3 set the timeout globally instead).

## Use

The SDK is a `UGameInstanceSubsystem`:

```cpp
#include "UmicatAISubsystem.h"

auto* AI = GetGameInstance()->GetSubsystem<UUmicatAISubsystem>();
AI->SetSteamTicketProvider(MyTicketProvider);   // see below
AI->Configure(TEXT("<your AI service project id>"));

TSharedRef<FJsonObject> Req = MakeShared<FJsonObject>();
Req->SetStringField(TEXT("playbook"), TEXT("innkeeper"));
// ...observation / history / actions as nested JSON...

AI->Act(Req, FUmicatActDelegate::CreateLambda([](const FUmicatActResult& R)
{
    if (R.bOk)
    {
        // R.Say is the line; R.Do are the chosen actions — YOUR game decides.
        UE_LOG(LogTemp, Log, TEXT("%s"), *R.Say);
    }
    else if (R.Error.Code == TEXT("budget") || R.Error.Code == TEXT("limited"))
    {
        // the character is quiet for now; never crash on these
    }
}));
```

## The Steam ticket

Unreal's Online Subsystem Steam usually exposes only the older
`GetAuthSessionTicket`, not the identity-scoped `GetAuthTicketForWebApi` the AI
service needs — so you most likely call the **Steamworks SDK directly**. The SDK
stays out of that: you give it a provider that returns a hex Web API ticket for
the identity `umicat`.

```cpp
FUmicatTicketProvider MyTicketProvider = [](TFunction<void(const FString&)> Done)
{
    // With the Steamworks SDK integrated and SteamAPI_RunCallbacks() ticking:
    //   HAuthTicket h = SteamUser()->GetAuthTicketForWebApi("umicat");
    // then, in the GetTicketForWebApiResponse_t callback, hex-encode the bytes
    // and call Done(Hex). On failure call Done(FString()).
    Done(FString());   // placeholder
};
```

You own the ticket handle — cancel it after the exchange.

## Developing without Steam

In an editor build, set `UMICAT_DEV_TOKEN` to a umicat access token
(**umicat.ai → Settings → Access tokens**) — or pass `FUmicatOptions::DevToken` —
and the SDK signs you in as yourself, no Steam needed. A packaged build ignores
it (guarded by `GIsEditor`). In a dev session, `bUseDrafts` calls the workspace
playbooks and `bFakeReplies` returns a free made-up reply.

## Errors

Nothing fails hard: every delegate gets a result with `bOk`, or `bOk == false`
and `Error { Code, Status, Message }`.

| `Error.Code` | Meaning |
| --- | --- |
| `steam_unavailable` | no ticket provider, or it returned nothing |
| `not_configured` | `Configure()` wasn't called |
| `unauthorized` | refused even with a fresh ticket |
| `forbidden` | Steam access is off, or this player doesn't own the game |
| `not_found` | no such service, or that playbook isn't in the release |
| `conflict` | nothing has been released yet |
| `budget` | the developer's monthly budget or credits are spent |
| `limited` | rate limit, or this player's daily limit |
| `steam_key` | Steam refused the developer's Web API key |
| `bad_request`, `timeout`, `network`, `server` | |

Treat `budget` and `limited` as "the character is quiet for now".

## License

MIT © Colorface Inc. See `LICENSE`.
