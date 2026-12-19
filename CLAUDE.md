# CLAUDE.md — umicat-unreal-sdk

The Unreal Engine client for an umicat AI service (umicat-design ADR-070; the
service is ADR-069). A UE plugin that mirrors the Godot and Unity SDKs call for
call. The server half is game-manager's `/ext/v1/ai-services/{id}/*` (its
CLAUDE.md, "The external API").

`Source/UmicatAI/` is one Runtime module. `UUmicatAISubsystem`
(a `UGameInstanceSubsystem`) does the work, reached like the Godot autoload via
`GetGameInstance()->GetSubsystem<UUmicatAISubsystem>()`. Types and delegates are
in `Public/UmicatAITypes.h`.

## What this SDK does and does not do

The protocol is already the HTTP API (ADR-069 §5). This plugin only wraps it,
and **no policy lives here** — budget, per-player cap, playbook choice, model
choice, ownership, the safety preamble are all server-side. A token pulled out
of a packaged game cannot widen any of them. The SDK carries no reusable secret:
the project id is public, the Steam ticket is per-player and single-use, the
token is short-lived.

## Rules it encodes (each matches the Godot/Unity SDKs)

- **Steam stays pluggable, and that is the Unreal-specific decision.** We do NOT
  depend on OnlineSubsystemSteam. UE's OSS usually exposes only the old
  `GetAuthSessionTicket`, not the identity-scoped `GetAuthTicketForWebApi` the
  service needs, so the developer most likely calls the Steamworks SDK directly
  and hands us the hex via `SetSteamTicketProvider`. A single wrapper dependency
  would be wrong for the ecosystem. The developer owns and cancels the handle.
- **A ticket is exchanged once**, then it is the provider's to cancel.
- **Concurrent first calls share one sign-in** (`bSigningIn` + `PendingSignIns`):
  one ticket, one exchange, all waiters flushed in `FinishSignIn`.
- **401 → one fresh ticket, one retry.** Not more.
- **Nothing fails hard.** Every path hands the delegate a result with `bOk` or
  `bOk == false` + `Error`. Codes map from HTTP status in `CodeForStatus`.
- **The developer path is editor-only, by construction.** `DevToken()` returns
  empty unless `GIsEditor`; the token is `UMICAT_DEV_TOKEN` or
  `FUmicatOptions::DevToken`, never from content, so it is neither committed nor
  packaged. A bad one is `unauthorized`, never a silent Steam fallback.
- **Drafts and fake replies ride query parameters** (`?playbooks=draft`,
  `?fake=1`) added by `DevQuery` ONLY in a dev session.

## Dependencies

Engine built-ins only: `HTTP` (async `FHttpModule` request), `Json` +
`JsonUtilities` (arbitrary JSON in/out). No third-party modules. `IHttpRequest::
SetTimeout` is UE 5.4+; on 5.3 use `FHttpModule::Get().SetHttpTimeout` instead.

## Status / not done

**Fully validated (incl. Steam), 2026-12-11.** Builds clean
against **UE 5.9 on macOS arm64 with Xcode 27.1**, producing
`libUnrealEditor-UmicatAI.dylib`. The first compile surfaced three peripheral
fixes (no logic change): the host Target needed `BuildSettingsVersion.V8` (UE
5.9's new warning-level defaults vs. an installed engine's shared build
environment); the local helper `MakeError` collided with UE's global variadic
`MakeError` template and was renamed `MakeUmicatError`; and a plugin symlinked
out-of-tree confused UBA's paths, so the throwaway host builds with cleaned
Intermediates and `-NoUBA`. Then the e2e itself caught a real defect: **neither
module had `IMPLEMENT_MODULE`**, so the plugin compiled but failed to initialize
at load in any game — fixed with a module-impl .cpp each.

The **layer-3 e2e** is `Source/UmicatAITests/` — an Editor-only module (never
shipped) holding `UUmicatSdkE2ECommandlet`, a headless commandlet that drives the
subsystem against prod and prints `UMICATE2E PASS/FAIL/DONE`, driven by
`umicat-infra/playwright/ai-service-unreal-sdk-e2e.mjs` (the Unity driver with the
per-phase runner swapped for `UnrealEditor -run=UmicatSdkE2E`). **The full e2e
incl. both Steam phases passes on prod (2026-12-11)**: concurrent first calls
share one sign-in, the marker reply, the redacted balance, a refused token
re-exchanged once, not_found/timeout/network/not_configured, draft vs release,
fake replies + completions with example action args, a bad dev token →
unauthorized, fake-in-Steam refused, and the per-player daily cap → limited. The
Steam ticket comes from `TESTING.md`'s host module (engine-bundled Steamworks SDK,
a fresh Web API ticket per sign-in) wired through `UmicatE2E_SetSteamTicketProvider`
— so this SDK's shipped runtime module still depends on no Steam wrapper. Test
seams added for it: `OnSignedIn`, `Get/SetBaseUrl`, `Get/SetTimeoutSeconds`,
`OverrideTokenForTesting`. The coarse bits to revisit:
timeout is reported as `network` (UE doesn't cleanly separate it here), and a
packaged-build test of the `GIsEditor` guard. Real Steam-library launch and the
ownership check wait on umicat's own AppID (ADR-069 layer 4/5), as with Godot.
Blueprint nodes and a Marketplace listing are later.

## Reply flags

`FUmicatActResult::bTruncated` / `FUmicatCompleteResult::bTruncated` (0.3.0):
the reply stopped at `maxTokens` (server ADR-074 D10). Unset `maxTokens` = as
long as the model allows.

`FUmicatActResult::Rejected` / `::Missing` (0.4.0): calls that broke a limit
declared on an arg, and actions sent with `"required": true` that got no
accepted call. The request is raw JSON, so declaring them needed no change.

## Releasing

Public, installed by copying the plugin. Bump `UmicatAI.uplugin` (`Version` and
`VersionName`), the `UserAgent` string in `UmicatAISubsystem.cpp` (it said
0.1.0 until 0.3.0), the README status line and `CHANGELOG.md`; compile through
the e2e host (`Build.sh UmicatHostEditor Mac Development -Project=…`); tag
`vX.Y.Z`. 0.3.0, 0.4.0 and 0.5.0 (memory) on 2026-12-19.
