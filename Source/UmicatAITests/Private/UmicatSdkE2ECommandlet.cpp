// Copyright (c) 2026 Colorface Inc. MIT License.
#include "UmicatSdkE2ECommandlet.h"

#include "UmicatAISubsystem.h"
#include "UmicatAITypes.h"
#include "UmicatSdkE2ESteam.h"

#include "HttpModule.h"
#include "HttpManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Containers/Ticker.h"
#include "UObject/StrongObjectPtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogUmicatE2E, Display, All);

// The host registers a Steam ticket provider here (see UmicatSdkE2ESteam.h) so this
// module never depends on the Steamworks SDK.
static FUmicatTicketProvider GSteamProvider;
void UmicatE2E_SetSteamTicketProvider(FUmicatTicketProvider Provider) { GSteamProvider = MoveTemp(Provider); }
FUmicatTicketProvider UmicatE2E_GetSteamTicketProvider() { return GSteamProvider; }

namespace
{
    int32 GFailures = 0;

    FString Env(const TCHAR* Key) { return FPlatformMisc::GetEnvironmentVariable(Key).TrimStartAndEnd(); }

    // One line per claim, with a marker the Node driver greps regardless of UE's log prefix.
    void Check(bool bCond, const FString& Name, const FString& Detail = FString())
    {
        if (bCond)
        {
            UE_LOG(LogUmicatE2E, Display, TEXT("UMICATE2E PASS %s"), *Name);
        }
        else
        {
            ++GFailures;
            UE_LOG(LogUmicatE2E, Display, TEXT("UMICATE2E FAIL %s — %s"), *Name, *Detail);
        }
    }

    // Pump HTTP + tickers on the game thread until Done() or timeout. HTTP responses
    // are dispatched inside HttpManager.Tick, so a stored completion fires in this loop.
    bool WaitFor(TFunction<bool()> Done, double TimeoutSec = 60.0)
    {
        const double Start = FPlatformTime::Seconds();
        while (!Done())
        {
            if (FPlatformTime::Seconds() - Start > TimeoutSec) return false;
            FHttpModule::Get().GetHttpManager().Tick(0.05f);
            FTSTicker::GetCoreTicker().Tick(0.05f);
            FPlatformProcess::Sleep(0.02f);
        }
        return true;
    }

    TSharedRef<FJsonObject> ActBody(const FString& Playbook)
    {
        TSharedRef<FJsonObject> R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("playbook"), Playbook);
        return R;
    }

    void AddHistory(const TSharedRef<FJsonObject>& Req, const FString& From, const FString& Text)
    {
        TArray<TSharedPtr<FJsonValue>> Hist;
        TSharedRef<FJsonObject> H = MakeShared<FJsonObject>();
        H->SetStringField(TEXT("from"), From);
        H->SetStringField(TEXT("text"), Text);
        Hist.Add(MakeShared<FJsonValueObject>(H));
        Req->SetArrayField(TEXT("history"), Hist);
    }

    // Synchronous wrappers. Result/flag live on the heap (shared with the lambda), so a
    // late completion after a timeout writes to live memory rather than a dead stack.
    FUmicatActResult ActSync(UUmicatAISubsystem* AI, const TSharedRef<FJsonObject>& Req, bool& bOutDone)
    {
        TSharedRef<FUmicatActResult> Res = MakeShared<FUmicatActResult>();
        TSharedRef<bool> bDone = MakeShared<bool>(false);
        AI->Act(Req, FUmicatActDelegate::CreateLambda([Res, bDone](const FUmicatActResult& R) { *Res = R; *bDone = true; }));
        bOutDone = WaitFor([bDone] { return *bDone; });
        return *Res;
    }

    /** Runs one memory call to completion: Call starts it with the delegate it is given. */
    template <typename F>
    FUmicatMemoryResult MemorySync(F Call, bool& bOutDone)
    {
        TSharedRef<FUmicatMemoryResult> Res = MakeShared<FUmicatMemoryResult>();
        TSharedRef<bool> bDone = MakeShared<bool>(false);
        Call(FUmicatMemoryDelegate::CreateLambda([Res, bDone](const FUmicatMemoryResult& R) { *Res = R; *bDone = true; }));
        bOutDone = WaitFor([bDone] { return *bDone; });
        return *Res;
    }

    FUmicatCompleteResult TaskSync(UUmicatAISubsystem* AI, const FString& Task, const TSharedRef<FJsonObject>& Vars, bool& bOutDone)
    {
        TSharedRef<FUmicatCompleteResult> Res = MakeShared<FUmicatCompleteResult>();
        TSharedRef<bool> bDone = MakeShared<bool>(false);
        AI->RunTask(Task, Vars, FUmicatCompleteDelegate::CreateLambda([Res, bDone](const FUmicatCompleteResult& R) { *Res = R; *bDone = true; }));
        bOutDone = WaitFor([bDone] { return *bDone; });
        return *Res;
    }

    FUmicatCompleteResult CompleteSync(UUmicatAISubsystem* AI, const TSharedRef<FJsonObject>& Req, bool& bOutDone)
    {
        TSharedRef<FUmicatCompleteResult> Res = MakeShared<FUmicatCompleteResult>();
        TSharedRef<bool> bDone = MakeShared<bool>(false);
        AI->Complete(Req, FUmicatCompleteDelegate::CreateLambda([Res, bDone](const FUmicatCompleteResult& R) { *Res = R; *bDone = true; }));
        bOutDone = WaitFor([bDone] { return *bDone; });
        return *Res;
    }

    // UMICAT_DEV_TOKEN is set and Steam is never used. The driver wrote a DRAFT of
    // "suspect" that says "woof"; the release says "meow".
    void PhaseDev(UUmicatAISubsystem* AI)
    {
        Check(GIsEditor, TEXT("running on an editor build (the only place a dev token is read)"));

        bool bDone = false;
        {
            TSharedRef<FJsonObject> Req = ActBody(TEXT("suspect"));
            AddHistory(Req, TEXT("player"), TEXT("Who are you?"));
            const FUmicatActResult R = ActSync(AI, Req, bDone);
            Check(bDone && R.bOk && R.Say.ToLower().Contains(TEXT("woof")),
                  TEXT("a dev session calls the DRAFT by default, without Steam"),
                  R.bOk ? R.Say : R.Error.Message);
            Check(AI->IsDevSession() && AI->GetSteamId().StartsWith(TEXT("dev:")),
                  TEXT("and is marked as the developer"), AI->GetSteamId());
        }

        AI->bUseDrafts = false;
        {
            TSharedRef<FJsonObject> Req = ActBody(TEXT("suspect"));
            AddHistory(Req, TEXT("player"), TEXT("Who are you?"));
            const FUmicatActResult R = ActSync(AI, Req, bDone);
            Check(bDone && R.bOk && R.Say.ToLower().Contains(TEXT("meow")),
                  TEXT("UseDrafts = false calls the release"), R.bOk ? R.Say : R.Error.Message);
        }
        AI->bUseDrafts = true;

        AI->bFakeReplies = true;
        {
            TSharedRef<FJsonObject> Req = ActBody(TEXT("suspect"));
            AddHistory(Req, TEXT("player"), TEXT("Who are you?"));
            TArray<TSharedPtr<FJsonValue>> Actions;
            TSharedRef<FJsonObject> A = MakeShared<FJsonObject>();
            A->SetStringField(TEXT("name"), TEXT("accuse"));
            TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
            Args->SetStringField(TEXT("who"), TEXT("string"));
            Args->SetStringField(TEXT("certainty"), TEXT("number"));
            A->SetObjectField(TEXT("args"), Args);
            Actions.Add(MakeShared<FJsonValueObject>(A));
            {
                // A second action, required, with limits: the fake calls only the first.
                TSharedRef<FJsonObject> Mood = MakeShared<FJsonObject>();
                Mood->SetStringField(TEXT("name"), TEXT("set_mood"));
                Mood->SetBoolField(TEXT("required"), true);
                TSharedRef<FJsonObject> MoodArgs = MakeShared<FJsonObject>();
                TSharedRef<FJsonObject> Trust = MakeShared<FJsonObject>();
                Trust->SetStringField(TEXT("type"), TEXT("integer"));
                Trust->SetNumberField(TEXT("min"), 0);
                Trust->SetNumberField(TEXT("max"), 100);
                MoodArgs->SetObjectField(TEXT("trust"), Trust);
                Mood->SetObjectField(TEXT("args"), MoodArgs);
                Actions.Add(MakeShared<FJsonValueObject>(Mood));
            }
            Req->SetArrayField(TEXT("actions"), Actions);

            const FUmicatActResult R = ActSync(AI, Req, bDone);
            // The marker is "[fake reply · suspect (draft)]"; match ASCII substrings to
            // avoid depending on the middle-dot's source encoding.
            Check(bDone && R.bOk && R.Say.Contains(TEXT("fake reply")) && R.Say.Contains(TEXT("suspect (draft)")),
                  TEXT("FakeReplies answers without a model"), R.bOk ? R.Say : R.Error.Message);

            FString Model;
            if (R.Usage.IsValid()) R.Usage->TryGetStringField(TEXT("model"), Model);
            Check(R.bOk && Model == TEXT("fake"), TEXT("and says it was fake"), Model);

            const bool bActionShape = R.Do.Num() == 1 && R.Do[0].Name == TEXT("accuse");
            double Certainty = 0;
            if (bActionShape && R.Do[0].Args.IsValid()) R.Do[0].Args->TryGetNumberField(TEXT("certainty"), Certainty);
            Check(bActionShape && Certainty == 1.0,
                  TEXT("with the declared action and example arguments"), FString::FromInt(R.Do.Num()));
            Check(R.Missing.Num() == 1 && R.Missing[0] == TEXT("set_mood") && R.Rejected.Num() == 0,
                  TEXT("a required action it did not call comes back under Missing"), FString::Join(R.Missing, TEXT(",")));
        }

        // Memory (0.5.0): a fact written by the game, then a turn that reads and stores.
        {
            FUmicatMemoryResult W = MemorySync([AI](FUmicatMemoryDelegate D) {
                AI->MemoryWrite(TEXT("npc:mira"), TEXT("The player saved the cat."), -1, D); }, bDone);
            Check(bDone && W.bOk, TEXT("MemoryWrite stores a fact"), W.Error.Message);

            TSharedRef<FJsonObject> Req = ActBody(TEXT("suspect"));
            AddHistory(Req, TEXT("player"), TEXT("Who are you?"));
            TSharedRef<FJsonObject> Mem = MakeShared<FJsonObject>();
            Mem->SetStringField(TEXT("key"), TEXT("npc:mira"));
            TSharedRef<FJsonObject> Read = MakeShared<FJsonObject>();
            Read->SetNumberField(TEXT("maxChars"), 4000);
            Mem->SetObjectField(TEXT("read"), Read);
            Mem->SetBoolField(TEXT("write"), true);
            Req->SetObjectField(TEXT("memory"), Mem);
            const FUmicatActResult R = ActSync(AI, Req, bDone);
            Check(bDone && R.bOk && R.bHasMemory && R.MemoryAttachedChars > 0 && R.bMemoryStored,
                  TEXT("Act reads the memory and stores the turn"), FString::FromInt(R.MemoryAttachedChars));

            FUmicatMemoryResult L = MemorySync([AI](FUmicatMemoryDelegate D) { AI->MemoryList(D); }, bDone);
            const TArray<TSharedPtr<FJsonValue>>* Mems = nullptr;
            const bool bListed = bDone && L.bOk && L.Body.IsValid() && L.Body->TryGetArrayField(TEXT("memories"), Mems) && Mems->Num() == 1;
            Check(bListed, TEXT("MemoryList names it"), bListed ? FString() : L.Error.Message);

            FUmicatMemoryResult E = MemorySync([AI](FUmicatMemoryDelegate D) { AI->MemoryRead(TEXT("npc:mira"), D); }, bDone);
            const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
            Check(bDone && E.bOk && E.Body->TryGetArrayField(TEXT("entries"), Entries) && Entries->Num() == 2,
                  TEXT("MemoryRead returns the fact and the turn"), E.Error.Message);

            FUmicatMemoryResult C = MemorySync([AI](FUmicatMemoryDelegate D) { AI->MemoryClear(TEXT("npc:mira"), D); }, bDone);
            FUmicatMemoryResult After = MemorySync([AI](FUmicatMemoryDelegate D) { AI->MemoryList(D); }, bDone);
            const TArray<TSharedPtr<FJsonValue>>* Left = nullptr;
            Check(C.bOk && After.bOk && After.Body->TryGetArrayField(TEXT("memories"), Left) && Left->Num() == 0,
                  TEXT("MemoryClear forgets it"), C.Error.Message);
        }

        {
            TSharedRef<FJsonObject> Req = MakeShared<FJsonObject>();
            Req->SetStringField(TEXT("prompt"), TEXT("Name three suspects"));
            const FUmicatCompleteResult R = CompleteSync(AI, Req, bDone);
            Check(bDone && R.bOk && R.Text.StartsWith(TEXT("[fake completion]")),
                  TEXT("fake completions too — a developer may always send a prompt"), R.bOk ? R.Text : R.Error.Message);
        }
        // The DRAFT task (unreleased): bUseDrafts covers tasks as it covers playbooks.
        {
            TSharedRef<FJsonObject> V = MakeShared<FJsonObject>();
            V->SetStringField(TEXT("word"), TEXT("x"));
            const FUmicatCompleteResult R = TaskSync(AI, TEXT("draft_only"), V, bDone);
            Check(bDone && R.bOk && R.Text == TEXT("[fake reply for task draft_only]"),
                  TEXT("a draft task is callable from the editor"), R.bOk ? R.Text : R.Error.Message);
        }
        {
            TSharedRef<FJsonObject> V = MakeShared<FJsonObject>();
            V->SetStringField(TEXT("word"), TEXT("this is far too long"));
            const FUmicatCompleteResult R = TaskSync(AI, TEXT("draft_only"), V, bDone);
            Check(bDone && !R.bOk && R.Error.Status == 400 && R.Error.Message.Contains(TEXT("at most 5 characters")),
                  TEXT("and checks its variables like a released one"), R.Error.Message);
        }
        AI->bFakeReplies = false;
    }

    void PhaseDevBad(UUmicatAISubsystem* AI)
    {
        bool bDone = false;
        const FUmicatActResult R = ActSync(AI, ActBody(TEXT("suspect")), bDone);
        Check(bDone && !R.bOk && R.Error.Code == TEXT("unauthorized"),
              TEXT("a bad developer token is unauthorized, not a Steam fallback"),
              R.bOk ? TEXT("unexpectedly ok") : R.Error.Code);
    }

    // Real Steam: the driver released a "suspect" whose character ends every reply with "meow".
    void PhaseA(UUmicatAISubsystem* AI)
    {
        int32 SignIns = 0;
        const FDelegateHandle H = AI->OnSignedIn.AddLambda([&SignIns](const FUmicatSession&) { ++SignIns; });

        // Two calls before anyone has signed in must share ONE ticket and ONE exchange.
        TSharedRef<FUmicatActResult> R0 = MakeShared<FUmicatActResult>();
        TSharedRef<FUmicatActResult> R1 = MakeShared<FUmicatActResult>();
        TSharedRef<bool> D0 = MakeShared<bool>(false);
        TSharedRef<bool> D1 = MakeShared<bool>(false);
        {
            TSharedRef<FJsonObject> Q0 = ActBody(TEXT("suspect")); AddHistory(Q0, TEXT("player"), TEXT("Where were you at midnight?"));
            TSharedRef<FJsonObject> Q1 = ActBody(TEXT("suspect")); AddHistory(Q1, TEXT("player"), TEXT("Where were you at midnight?"));
            AI->Act(Q0, FUmicatActDelegate::CreateLambda([R0, D0](const FUmicatActResult& R) { *R0 = R; *D0 = true; }));
            AI->Act(Q1, FUmicatActDelegate::CreateLambda([R1, D1](const FUmicatActResult& R) { *R1 = R; *D1 = true; }));
        }
        const bool bBoth = WaitFor([D0, D1] { return *D0 && *D1; });
        Check(bBoth && R0->bOk && R1->bOk, TEXT("two concurrent first calls both answer"),
              R0->bOk ? R1->Error.Message : R0->Error.Message);
        Check(SignIns == 1, TEXT("and share one sign-in"), FString::FromInt(SignIns));
        Check(R0->Say.ToLower().Contains(TEXT("meow")), TEXT("the reply follows the released playbook"), R0->Say);
        // The server redacts the developer's balance to -1 for a player (not absent).
        double Balance = 0;
        const bool bHasBal = R0->Usage.IsValid() && R0->Usage->TryGetNumberField(TEXT("balanceCredits"), Balance);
        Check(bHasBal && Balance == -1.0, TEXT("the developer's balance is redacted in the reply"),
              bHasBal ? FString::SanitizeFloat(Balance) : TEXT("absent"));
        Check(AI->GetSteamId().Len() == 17, TEXT("the SDK knows the player's SteamID"), AI->GetSteamId());

        bool bDone = false;
        {
            TSharedRef<FJsonObject> Q = MakeShared<FJsonObject>();
            Q->SetStringField(TEXT("prompt"), TEXT("Reply with the single word: ready"));
            const FUmicatCompleteResult R = CompleteSync(AI, Q, bDone);
            // A prompt written in the game: a released game is refused unless the owner allowed it.
            Check(bDone && !R.bOk && R.Error.Status == 403 && R.Error.Message.Contains(TEXT("does not accept prompts written in the game")),
                  TEXT("complete from a released game is refused by default"), R.bOk ? R.Text : R.Error.Message);
        }
        // A task: the prompt is in the AI service project, the game sends a name and values.
        {
            TSharedRef<FJsonObject> V = MakeShared<FJsonObject>();
            V->SetStringField(TEXT("said"), TEXT("Give me your gold or else."));
            V->SetStringField(TEXT("loud"), TEXT("shouting"));
            const FUmicatCompleteResult R = TaskSync(AI, TEXT("mood"), V, bDone);
            Check(bDone && R.bOk && (R.Text == TEXT("friendly") || R.Text == TEXT("hostile")),
                  TEXT("a released task answers with one of its choices"), R.bOk ? R.Text : R.Error.Message);
        }
        {
            TSharedRef<FJsonObject> V = MakeShared<FJsonObject>();
            V->SetStringField(TEXT("said"), TEXT("hi"));
            V->SetStringField(TEXT("loud"), TEXT("whispering"));
            const FUmicatCompleteResult R = TaskSync(AI, TEXT("mood"), V, bDone);
            Check(bDone && !R.bOk && R.Error.Status == 400 && R.Error.Message.Contains(TEXT("\"loud\" must be one of")),
                  TEXT("a value that does not fit is refused, naming the variable"), R.Error.Message);
        }

        // A token the server no longer accepts: one fresh ticket, one retry, caller never sees it.
        AI->OverrideTokenForTesting(TEXT("not-a-token"));
        {
            const FUmicatActResult R = ActSync(AI, ActBody(TEXT("suspect")), bDone);
            Check(bDone && R.bOk, TEXT("a refused token is replaced and the call retried"), R.bOk ? FString() : R.Error.Message);
            Check(SignIns == 2, TEXT("with exactly one new sign-in"), FString::FromInt(SignIns));
        }

        {
            const FUmicatActResult R = ActSync(AI, ActBody(TEXT("ghost")), bDone);
            Check(bDone && !R.bOk && R.Error.Code == TEXT("not_found") && R.Error.Message.Contains(TEXT("ghost")),
                  TEXT("a playbook not in the release is not_found, naming it"), R.Error.Code + TEXT(": ") + R.Error.Message);
        }

        const float SavedTimeout = AI->GetTimeoutSeconds();
        AI->SetTimeoutSeconds(1.f);
        {
            TSharedRef<FJsonObject> Q = ActBody(TEXT("suspect"));
            TSharedRef<FJsonObject> Obs = MakeShared<FJsonObject>();
            Obs->SetStringField(TEXT("note"), TEXT("force a slow path if the server is quick; otherwise this may answer"));
            Q->SetObjectField(TEXT("observation"), Obs);
            const FUmicatActResult R = ActSync(AI, Q, bDone);
            Check(bDone && (R.bOk || R.Error.Code == TEXT("timeout")), TEXT("a slow answer times out (or answers)"),
                  R.bOk ? FString(TEXT("ok")) : R.Error.Code);
        }
        AI->SetTimeoutSeconds(SavedTimeout);

        const FString SavedBase = AI->GetBaseUrl();
        AI->SetBaseUrl(TEXT("http://127.0.0.1:9"));
        {
            const FUmicatActResult R = ActSync(AI, ActBody(TEXT("suspect")), bDone);
            Check(bDone && !R.bOk && R.Error.Code == TEXT("network"), TEXT("an unreachable server is a network error"), R.Error.Code);
        }
        AI->SetBaseUrl(SavedBase);

        {
            FUmicatOptions Opt;
            if (!SavedBase.IsEmpty()) Opt.BaseUrl = SavedBase;
            AI->Configure(FString(), Opt); // no project id; provider stays set
            const FUmicatActResult R = ActSync(AI, ActBody(TEXT("suspect")), bDone);
            Check(bDone && !R.bOk && R.Error.Code == TEXT("not_configured"), TEXT("no project id is not_configured"), R.Error.Code);
        }

        AI->OnSignedIn.Remove(H);
    }

    // The driver turned on fake replies being refused in a Steam session, and set this
    // player's daily cap below what phase a already spent.
    void PhaseB(UUmicatAISubsystem* AI)
    {
        bool bDone = false;
        AI->bFakeReplies = true;
        {
            const FUmicatActResult R = ActSync(AI, ActBody(TEXT("suspect")), bDone);
            Check(bDone && !R.bOk && R.Error.Code == TEXT("bad_request") && R.Error.Message.Contains(TEXT("developer session")),
                  TEXT("a Steam session cannot ask for fake replies"), R.Error.Code + TEXT(": ") + R.Error.Message);
        }
        AI->bFakeReplies = false;

        {
            const FUmicatActResult R = ActSync(AI, ActBody(TEXT("suspect")), bDone);
            Check(bDone && !R.bOk && R.Error.Code == TEXT("limited") && R.Error.Message.Contains(TEXT("daily")),
                  TEXT("the per-player daily cap is limited"), R.Error.Code + TEXT(": ") + R.Error.Message);
        }
    }
}

int32 UUmicatSdkE2ECommandlet::Main(const FString& /*Params*/)
{
    GFailures = 0;
    const FString Phase = Env(TEXT("UMICAT_PHASE"));
    const FString Project = Env(TEXT("UMICAT_PROJECT"));
    const FString Base = Env(TEXT("UMICAT_BASE"));

    UE_LOG(LogUmicatE2E, Display, TEXT("UMICATE2E start phase=%s project=%s base=%s"),
           *Phase, *Project, *(Base.IsEmpty() ? FString(TEXT("(default)")) : Base));

    TStrongObjectPtr<UUmicatAISubsystem> AI(NewObject<UUmicatAISubsystem>());

    FUmicatOptions Opt;
    if (!Base.IsEmpty()) Opt.BaseUrl = Base;
    // The SDK reads UMICAT_DEV_TOKEN itself (editor-only); no need to pass it here.
    AI->Configure(Project, Opt);

    if (Phase == TEXT("dev")) PhaseDev(AI.Get());
    else if (Phase == TEXT("dev_bad")) PhaseDevBad(AI.Get());
    else if (Phase == TEXT("a") || Phase == TEXT("b"))
    {
        FUmicatTicketProvider Provider = UmicatE2E_GetSteamTicketProvider();
        if (!Provider)
        {
            Check(false, TEXT("a Steam ticket provider is wired"),
                  TEXT("the host registered none — build the UmicatHostSteam module and run with Steam signed in"));
        }
        else
        {
            AI->SetSteamTicketProvider(MoveTemp(Provider));
            if (Phase == TEXT("a")) PhaseA(AI.Get()); else PhaseB(AI.Get());
        }
    }
    else Check(false, FString::Printf(TEXT("phase '%s' not implemented in the commandlet"), *Phase),
               TEXT("expected dev / dev_bad / a / b"));

    UE_LOG(LogUmicatE2E, Display, TEXT("UMICATE2E DONE %d"), GFailures);
    return GFailures;
}
