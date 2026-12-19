// Copyright (c) 2026 Colorface Inc. MIT License.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UmicatAITypes.h"
#include "UmicatAISubsystem.generated.h"

/**
 * umicat AI for a game on Steam. A GameInstance subsystem, so it is reachable
 * anywhere the Godot SDK's `UmicatAI` autoload would be:
 *
 *   auto* AI = GetGameInstance()->GetSubsystem<UUmicatAISubsystem>();
 *   AI->SetSteamTicketProvider(MyProvider);
 *   AI->Configure(TEXT("<your AI service project id>"));
 *
 *   TSharedRef<FJsonObject> Req = MakeShared<FJsonObject>();
 *   Req->SetStringField(TEXT("playbook"), TEXT("innkeeper"));
 *   AI->Act(Req, FUmicatActDelegate::CreateLambda(
 *       [](const FUmicatActResult& R){ if (R.bOk) UE_LOG(LogTemp, Log, TEXT("%s"), *R.Say); }));
 *
 * It signs the player in by itself: it asks the ticket provider for a Web API
 * ticket, exchanges it once for a short-lived token, and keeps the token until it
 * is about to expire or the server refuses it — then it gets a fresh ticket and
 * retries the call once. Nothing fails hard: every delegate gets a result with
 * bOk, or bOk == false and an Error {Code, Status, Message}.
 *
 * Error codes: steam_unavailable, not_configured, unauthorized(401),
 * forbidden(403), not_found(404), conflict(409), budget(402), limited(429),
 * bad_request(400), steam_key(502), timeout, network, server. Treat budget and
 * limited as "the character is quiet for now".
 *
 * DEVELOPING WITHOUT STEAM: in an editor build, set UMICAT_DEV_TOKEN (or
 * FUmicatOptions::DevToken) to a umicat access token and the SDK signs in as you,
 * no Steam needed. A packaged game ignores it (guarded by GIsEditor).
 */
UCLASS()
class UMICATAI_API UUmicatAISubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()

public:
    void Configure(const FString& ProjectId, const FUmicatOptions& Options = FUmicatOptions());

    /** The developer's Steam ticket source. Must be set before a Steam (non-dev) sign-in. */
    void SetSteamTicketProvider(FUmicatTicketProvider Provider) { TicketProvider = MoveTemp(Provider); }

    /** Ask a playbook's character what it says and does. Request is the server's act body as JSON. */
    void Act(const TSharedRef<FJsonObject>& Request, FUmicatActDelegate OnDone);

    /**
     * Run a task: a prompt you wrote in the AI service project
     * (public/tasks/<name>.md), by name, with the values it declares. The game
     * never sends the prompt. Variables is a JSON object: {"rarity":"rare","level":12}.
     *
     * A value that does not fit what the task declares comes back with bOk=false
     * and Error.Status 400 naming the variable; no model is called. A task whose
     * output is one-of answers with one of its choices, or bOk=false with no text
     * when the model's answer was none of them.
     */
    void RunTask(const FString& Task, const TSharedRef<FJsonObject>& Variables, FUmicatCompleteDelegate OnDone);

    /**
     * A completion whose PROMPT the game supplies. A released game gets 403 from
     * this unless the project's owner turned on "Accept prompts written in the
     * game" — use RunTask instead. It always works in a developer session.
     */
    void Complete(const TSharedRef<FJsonObject>& Request, FUmicatCompleteDelegate OnDone);

    /**
     * Conversation memory (0.5.0). Add "memory": {"key", "read": {"maxChars"}, "write",
     * "expiresInDays"} to an Act request and the service puts this player's stored
     * conversation in front of "history" and stores the turn (send only the NEW lines).
     * These four manage it: {memories:[...]}, {key, entries:[...]}, {cleared, entries}, {written}.
     * ExpiresInDays < 0 keeps the memory's expiry, 0 = never.
     */
    void MemoryList(FUmicatMemoryDelegate OnDone);
    void MemoryRead(const FString& Key, FUmicatMemoryDelegate OnDone);
    void MemoryClear(const FString& Key, FUmicatMemoryDelegate OnDone);
    void MemoryWrite(const FString& Key, const FString& Fact, int32 ExpiresInDays, FUmicatMemoryDelegate OnDone);

    /** Sign in now rather than on the first call. Concurrent callers share one sign-in. */
    void SignIn(FUmicatSignInDelegate OnDone);

    void SignOut();

    bool IsSignedIn() const;
    bool IsDevSession() const { return SteamId.StartsWith(TEXT("dev:")); }
    const FString& GetSteamId() const { return SteamId; }

    /** Developer sessions only: call the workspace playbooks, not the release. */
    bool bUseDrafts = true;
    /** Developer sessions only: made-up replies, no model call, no cost. */
    bool bFakeReplies = false;

    /** Fires after each successful sign-in. Useful to know when the player is ready. */
    FUmicatSignedInEvent OnSignedIn;

    /** The HTTP base URL in use (default https://api.umicat.ai). */
    const FString& GetBaseUrl() const { return BaseUrl; }
    /** Override the HTTP base URL (trailing slashes trimmed). Mostly for tests / self-hosting. */
    void SetBaseUrl(const FString& InBaseUrl) { BaseUrl = InBaseUrl; while (BaseUrl.EndsWith(TEXT("/"))) BaseUrl.LeftChopInline(1); }
    /** Seconds before an HTTP call gives up with "timeout". */
    float GetTimeoutSeconds() const { return TimeoutSeconds; }
    void SetTimeoutSeconds(float InSeconds) { if (InSeconds > 0.f) TimeoutSeconds = InSeconds; }

    /** TEST SEAM — force a token the server will reject, to exercise the 401 re-sign path. Not for game code. */
    void OverrideTokenForTesting(const FString& InToken) { Token = InToken; TokenExpiresMs = NowMs() + 3600 * 1000; }

private:
    // ---- internal plumbing ----
    struct FPostResult
    {
        bool bOk = false;
        TSharedPtr<FJsonObject> Body;
        FUmicatError Error;
    };
    DECLARE_DELEGATE_OneParam(FPostDelegate, const FPostResult&);

    void CallRaw(const FString& Path, const TSharedRef<FJsonObject>& Body, FPostDelegate OnDone);
    void MemoryCall(const FString& Path, const TSharedRef<FJsonObject>& Body, FUmicatMemoryDelegate OnDone);
    void Post(const FString& Path, const TSharedRef<FJsonObject>& Body, bool bWithToken, const FString& BearerOverride, FPostDelegate OnDone);

    void ExchangeFreshTicket(FUmicatSignInDelegate OnDone);
    void DevSession(const FString& AccessToken, FUmicatSignInDelegate OnDone);
    FUmicatSession AdoptSession(const TSharedPtr<FJsonObject>& Body);
    void FinishSignIn(const FUmicatSession& Session);

    FString DevToken() const;
    FString DevQuery(const FString& Path) const;

    static FString CodeForStatus(int32 Status);
    static FUmicatError Fail(const FString& Code, int32 Status, const FString& Message);
    static int64 NowMs();

    FString ProjectId;
    FString BaseUrl = TEXT("https://api.umicat.ai");
    float TimeoutSeconds = 30.f;
    FString DevTokenOverride;
    FUmicatTicketProvider TicketProvider;

    FString Token;
    int64 TokenExpiresMs = 0;
    FString SteamId;

    bool bSigningIn = false;
    TArray<FUmicatSignInDelegate> PendingSignIns;
};
