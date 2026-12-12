# Changelog

## 0.1.0 — unreleased

First Unreal Engine plugin for an umicat AI service (umicat-design ADR-070).
**Compiles on UE 5.9 (macOS arm64, Xcode 27.1); the dev-phase layer-3 e2e passes
on prod (2026-12-11).** Steam phases (a, b) still to run.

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
  `umicat-infra/playwright/ai-service-unreal-sdk-e2e.mjs`. Dev phases green on prod.
- Fixed: each module now has `IMPLEMENT_MODULE` (without it the plugin compiled
  but failed to initialize at load).

Not done: the Steam phases (a, b) of the e2e and the test seams they need,
Blueprint nodes, a packaged-build guard test, timeout vs network refinement,
a Marketplace listing.
