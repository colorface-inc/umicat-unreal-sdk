// Copyright (c) 2026 Colorface Inc. MIT License.
#include "UmicatSdkE2ECommandlet.h"

#include "UmicatAISubsystem.h"
#include "UmicatAITypes.h"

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
        }

        {
            TSharedRef<FJsonObject> Req = MakeShared<FJsonObject>();
            Req->SetStringField(TEXT("prompt"), TEXT("Name three suspects"));
            const FUmicatCompleteResult R = CompleteSync(AI, Req, bDone);
            Check(bDone && R.bOk && R.Text.StartsWith(TEXT("[fake completion]")),
                  TEXT("fake completions too"), R.bOk ? R.Text : R.Error.Message);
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
    else Check(false, FString::Printf(TEXT("phase '%s' not implemented in the commandlet"), *Phase),
               TEXT("dev / dev_bad only until the Steam ticket provider is wired (phases a, b)"));

    UE_LOG(LogUmicatE2E, Display, TEXT("UMICATE2E DONE %d"), GFailures);
    return GFailures;
}
