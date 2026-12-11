# Changelog

## 0.1.0 — unreleased

First skeleton of the Unreal Engine plugin for an umicat AI service
(umicat-design ADR-070). A reference implementation — **not yet compiled or run**.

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

Not done: a build in a real UE project, a ported layer-3 e2e, Blueprint nodes,
a packaged-build guard test, timeout vs network refinement, a Marketplace listing.
