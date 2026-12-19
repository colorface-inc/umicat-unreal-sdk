# Changelog

## 0.5.0 — 2026-12-19

- Conversation memory (ADR-078): a `"memory"` object on the Act request is
  passed through; `FUmicatActResult::bHasMemory` / `MemoryAttachedChars` /
  `bMemoryStored`; `MemoryList`, `MemoryRead`, `MemoryClear`, `MemoryWrite`
  (`FUmicatMemoryResult` carries the service's JSON).
- `FUmicatError::Reason`: the service's own reason when it gives one.

## 0.4.0 — 2026-12-19

- `FUmicatActResult::Rejected` (calls that broke a limit declared on an arg:
  `{"type": "integer", "min": 0, "max": 100}` or `{"enum": [...]}`; not in `Do`)
  and `FUmicatActResult::Missing` (actions sent with `"required": true` that have
  no accepted call this turn). The request is your own JSON, so declaring limits
  and `required` needs no SDK change.

## 0.3.0 — 2026-12-19

- `bTruncated` on `FUmicatActResult` and `FUmicatCompleteResult`: true when the
  reply stopped at `maxTokens` — the line may be cut off or missing, and was
  still charged. Raise `maxTokens`, or leave it unset: with no cap the reply may
  be as long as the model allows (server change, same day).
- The `User-Agent` now carries the real version (it said 0.1.0).

## 0.2.0 — 2026-12-16

- `RunTask(Task, Variables, OnDone)`: run a task of the AI service by name
  (umicat-design ADR-075). The prompt is a file in the project; the game sends
  the name and the values it declares. `bUseDrafts` covers tasks as it covers
  playbooks.
- `Complete` is documented as what it is on the server: refused (403) for a
  released game unless the project's owner turned on "Accept prompts written in
  the game". It always works in a developer session.

## 0.1.0 — unreleased

First Unreal Engine plugin for an umicat AI service (umicat-design ADR-070).
**Compiles on UE 5.9 (macOS arm64, Xcode 27.1); the full layer-3 e2e incl. both
Steam phases passes on prod (2026-12-11).**

- `UUmicatAISubsystem` (GameInstance subsystem): `Configure`, `Act`, `Complete`,
  `SignIn`, `IsDevSession`, `bUseDrafts`, `bFakeReplies`, mirroring the Godot and
  Unity SDKs. Delegate-based async over `FHttpModule`.
- Steam sign-in through a pluggable `SetSteamTicketProvider` (hex Web API ticket
  for identity `umicat`) — no dependency on OnlineSubsystemSteam.
- Short-lived token with renew margin; one fresh ticket and one retry on 401;
  shared sign-in for concurrent callers.
- Editor-only developer path (`UMICAT_DEV_TOKEN` / `FUmicatOptions::DevToken`)
  with `?playbooks=draft` and `?fake=1`.
- HTTP status mapped to stable error codes; never fails hard.

- Layer-3 e2e: an Editor-only `UmicatAITests` module with a headless commandlet
  (`UUmicatSdkE2ECommandlet`) driven by
  `umicat-infra/playwright/ai-service-unreal-sdk-e2e.mjs`. Full run incl. both
  Steam phases green on prod; the Steam ticket is supplied by a host module
  (engine-bundled Steamworks SDK) via `UmicatE2E_SetSteamTicketProvider`, so the
  shipped runtime module depends on no Steam wrapper. See `TESTING.md`.
- Test seams on the subsystem: `OnSignedIn`, `Get/SetBaseUrl`,
  `Get/SetTimeoutSeconds`, `OverrideTokenForTesting`.
- Fixed: each module now has `IMPLEMENT_MODULE` (without it the plugin compiled
  but failed to initialize at load).

Not done: Blueprint nodes, a packaged-build guard test, timeout vs network
refinement, a Marketplace listing.
