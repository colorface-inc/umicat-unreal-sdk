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

**Not compiled or run.** This is a reference-implementation skeleton written
without an Unreal install. Before trusting it: build it in a UE project, and
port the layer-3 e2e (as the Godot/Unity SDKs have) — a minimal UE project
driving the subsystem against prod (shared sign-in, 401 re-exchange, error
codes, the per-player cap, reverse-verified). The coarse bits to revisit first:
timeout is reported as `network` (UE doesn't cleanly separate it here), and a
packaged-build test of the `GIsEditor` guard. Real Steam-library launch and the
ownership check wait on umicat's own AppID (ADR-069 layer 4/5), as with Godot.
Blueprint nodes and a Marketplace listing are later.
