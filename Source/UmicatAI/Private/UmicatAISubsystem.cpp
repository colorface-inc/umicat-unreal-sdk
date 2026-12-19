// Copyright (c) 2026 Colorface Inc. MIT License.
#include "UmicatAISubsystem.h"

#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/PlatformMisc.h"
#include "Misc/DateTime.h"

namespace
{
    constexpr int64 RenewMarginMs = 60 * 1000; // renew well before expiry, so a call never leaves with a dying token
    const TCHAR* UserAgent = TEXT("umicat-unreal-sdk/0.5.0");

    FUmicatError MakeUmicatError(const FString& Code, int32 Status, const FString& Message)
    {
        FUmicatError E; E.Code = Code; E.Status = Status; E.Message = Message; return E;
    }
}

void UUmicatAISubsystem::Configure(const FString& InProjectId, const FUmicatOptions& Options)
{
    ProjectId = InProjectId.TrimStartAndEnd();
    if (!Options.BaseUrl.IsEmpty())
    {
        BaseUrl = Options.BaseUrl;
        while (BaseUrl.EndsWith(TEXT("/"))) BaseUrl.LeftChopInline(1);
    }
    if (Options.TimeoutSeconds > 0.f) TimeoutSeconds = Options.TimeoutSeconds;
    if (!Options.DevToken.IsEmpty()) DevTokenOverride = Options.DevToken;
    bUseDrafts = Options.bUseDrafts;
    bFakeReplies = Options.bFakeReplies;
    SignOut();
}

void UUmicatAISubsystem::SignOut()
{
    Token.Reset();
    TokenExpiresMs = 0;
}

bool UUmicatAISubsystem::IsSignedIn() const
{
    return !Token.IsEmpty() && NowMs() < TokenExpiresMs - RenewMarginMs;
}

/* ---------------------------------- sign-in ---------------------------------- */

void UUmicatAISubsystem::SignIn(FUmicatSignInDelegate OnDone)
{
    if (IsSignedIn())
    {
        FUmicatSession S; S.bOk = true; S.SteamId = SteamId;
        OnDone.ExecuteIfBound(S);
        return;
    }

    // Concurrent callers share one sign-in: queue them and start once.
    PendingSignIns.Add(OnDone);
    if (bSigningIn) return;
    bSigningIn = true;

    FUmicatSignInDelegate Internal = FUmicatSignInDelegate::CreateUObject(this, &UUmicatAISubsystem::FinishSignIn);
    const FString Dev = DevToken();
    if (!Dev.IsEmpty()) DevSession(Dev, Internal);
    else ExchangeFreshTicket(Internal);
}

void UUmicatAISubsystem::FinishSignIn(const FUmicatSession& Session)
{
    bSigningIn = false;
    if (Session.bOk) OnSignedIn.Broadcast(Session);
    TArray<FUmicatSignInDelegate> Waiters = MoveTemp(PendingSignIns);
    PendingSignIns.Reset();
    for (const FUmicatSignInDelegate& W : Waiters) W.ExecuteIfBound(Session);
}

void UUmicatAISubsystem::ExchangeFreshTicket(FUmicatSignInDelegate OnDone)
{
    if (ProjectId.IsEmpty())
    {
        FUmicatSession S; S.Error = Fail(TEXT("not_configured"), 0, TEXT("call Configure(projectId) first"));
        OnDone.ExecuteIfBound(S);
        return;
    }
    if (!TicketProvider)
    {
        FUmicatSession S; S.Error = Fail(TEXT("steam_unavailable"), 0,
            TEXT("no Steam ticket provider set — call SetSteamTicketProvider with one that returns a hex Web API ticket for identity \"umicat\""));
        OnDone.ExecuteIfBound(S);
        return;
    }

    TicketProvider([this, OnDone](const FString& Hex)
    {
        if (Hex.IsEmpty())
        {
            FUmicatSession S; S.Error = Fail(TEXT("steam_unavailable"), 0, TEXT("the Steam ticket provider returned no ticket"));
            OnDone.ExecuteIfBound(S);
            return;
        }
        TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("ticket"), Hex);
        Post(TEXT("/steam/session"), Body, false, FString(), FPostDelegate::CreateLambda([this, OnDone](const FPostResult& R)
        {
            if (!R.bOk) { FUmicatSession S; S.Error = R.Error; OnDone.ExecuteIfBound(S); return; }
            OnDone.ExecuteIfBound(AdoptSession(R.Body));
        }));
    });
}

void UUmicatAISubsystem::DevSession(const FString& AccessToken, FUmicatSignInDelegate OnDone)
{
    if (ProjectId.IsEmpty())
    {
        FUmicatSession S; S.Error = Fail(TEXT("not_configured"), 0, TEXT("call Configure(projectId) first"));
        OnDone.ExecuteIfBound(S);
        return;
    }
    TSharedRef<FJsonObject> Empty = MakeShared<FJsonObject>();
    Post(TEXT("/dev/session"), Empty, false, AccessToken, FPostDelegate::CreateLambda([this, OnDone](const FPostResult& R)
    {
        if (!R.bOk) { FUmicatSession S; S.Error = R.Error; OnDone.ExecuteIfBound(S); return; }
        OnDone.ExecuteIfBound(AdoptSession(R.Body));
    }));
}

FUmicatSession UUmicatAISubsystem::AdoptSession(const TSharedPtr<FJsonObject>& Body)
{
    FUmicatSession S;
    if (!Body.IsValid())
    {
        S.Error = Fail(TEXT("server"), 200, TEXT("the server answered the sign-in with no body"));
        return S;
    }
    FString T; Body->TryGetStringField(TEXT("token"), T);
    double Expires = 0; Body->TryGetNumberField(TEXT("expiresAt"), Expires);
    FString Sid; Body->TryGetStringField(TEXT("steamId"), Sid);

    Token = T;
    TokenExpiresMs = static_cast<int64>(Expires);
    SteamId = Sid;
    if (Token.IsEmpty())
    {
        S.Error = Fail(TEXT("server"), 200, TEXT("the server answered the sign-in without a token"));
        return S;
    }
    S.bOk = true; S.SteamId = SteamId;
    return S;
}

/* ------------------------------------ calls ----------------------------------- */

void UUmicatAISubsystem::Act(const TSharedRef<FJsonObject>& Request, FUmicatActDelegate OnDone)
{
    CallRaw(TEXT("/act"), Request, FPostDelegate::CreateLambda([OnDone](const FPostResult& R)
    {
        FUmicatActResult Out;
        if (!R.bOk) { Out.bOk = false; Out.Error = R.Error; OnDone.ExecuteIfBound(Out); return; }
        Out.bOk = true;
        R.Body->TryGetStringField(TEXT("say"), Out.Say);
        const TArray<TSharedPtr<FJsonValue>>* DoArr = nullptr;
        if (R.Body->TryGetArrayField(TEXT("do"), DoArr))
        {
            for (const TSharedPtr<FJsonValue>& V : *DoArr)
            {
                const TSharedPtr<FJsonObject> Obj = V.IsValid() ? V->AsObject() : nullptr;
                if (!Obj.IsValid()) continue;
                FUmicatAction A;
                Obj->TryGetStringField(TEXT("name"), A.Name);
                const TSharedPtr<FJsonObject>* ArgsPtr = nullptr;
                if (Obj->TryGetObjectField(TEXT("args"), ArgsPtr)) A.Args = *ArgsPtr;
                Out.Do.Add(MoveTemp(A));
            }
        }
        const TSharedPtr<FJsonObject>* UsagePtr = nullptr;
        if (R.Body->TryGetObjectField(TEXT("usage"), UsagePtr)) Out.Usage = *UsagePtr;
        R.Body->TryGetBoolField(TEXT("truncated"), Out.bTruncated);
        const TArray<TSharedPtr<FJsonValue>>* RejArr = nullptr;
        if (R.Body->TryGetArrayField(TEXT("rejected"), RejArr))
        {
            for (const TSharedPtr<FJsonValue>& V : *RejArr)
            {
                const TSharedPtr<FJsonObject> Obj = V.IsValid() ? V->AsObject() : nullptr;
                if (!Obj.IsValid()) continue;
                FUmicatRejectedAction A;
                Obj->TryGetStringField(TEXT("name"), A.Name);
                Obj->TryGetStringField(TEXT("reason"), A.Reason);
                const TSharedPtr<FJsonObject>* ArgsPtr = nullptr;
                if (Obj->TryGetObjectField(TEXT("args"), ArgsPtr)) A.Args = *ArgsPtr;
                Out.Rejected.Add(MoveTemp(A));
            }
        }
        R.Body->TryGetStringArrayField(TEXT("missing"), Out.Missing);
        const TSharedPtr<FJsonObject>* MemPtr = nullptr;
        if (R.Body->TryGetObjectField(TEXT("memory"), MemPtr) && MemPtr->IsValid())
        {
            Out.bHasMemory = true;
            (*MemPtr)->TryGetNumberField(TEXT("attachedChars"), Out.MemoryAttachedChars);
            (*MemPtr)->TryGetBoolField(TEXT("stored"), Out.bMemoryStored);
        }
        OnDone.ExecuteIfBound(Out);
    }));
}

/* ------------------------------------ memory ---------------------------------- */

void UUmicatAISubsystem::MemoryCall(const FString& Path, const TSharedRef<FJsonObject>& Body, FUmicatMemoryDelegate OnDone)
{
    CallRaw(Path, Body, FPostDelegate::CreateLambda([OnDone](const FPostResult& R)
    {
        FUmicatMemoryResult Out;
        Out.bOk = R.bOk;
        if (R.bOk) Out.Body = R.Body; else Out.Error = R.Error;
        OnDone.ExecuteIfBound(Out);
    }));
}

void UUmicatAISubsystem::MemoryList(FUmicatMemoryDelegate OnDone)
{
    MemoryCall(TEXT("/memory/list"), MakeShared<FJsonObject>(), MoveTemp(OnDone));
}

void UUmicatAISubsystem::MemoryRead(const FString& Key, FUmicatMemoryDelegate OnDone)
{
    TSharedRef<FJsonObject> B = MakeShared<FJsonObject>();
    B->SetStringField(TEXT("key"), Key);
    MemoryCall(TEXT("/memory/read"), B, MoveTemp(OnDone));
}

void UUmicatAISubsystem::MemoryClear(const FString& Key, FUmicatMemoryDelegate OnDone)
{
    TSharedRef<FJsonObject> B = MakeShared<FJsonObject>();
    B->SetStringField(TEXT("key"), Key);
    MemoryCall(TEXT("/memory/clear"), B, MoveTemp(OnDone));
}

void UUmicatAISubsystem::MemoryWrite(const FString& Key, const FString& Fact, int32 ExpiresInDays, FUmicatMemoryDelegate OnDone)
{
    TSharedRef<FJsonObject> B = MakeShared<FJsonObject>();
    B->SetStringField(TEXT("key"), Key);
    B->SetStringField(TEXT("fact"), Fact);
    if (ExpiresInDays >= 0) B->SetNumberField(TEXT("expiresInDays"), ExpiresInDays);
    MemoryCall(TEXT("/memory/write"), B, MoveTemp(OnDone));
}

void UUmicatAISubsystem::RunTask(const FString& Task, const TSharedRef<FJsonObject>& Variables, FUmicatCompleteDelegate OnDone)
{
    TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("task"), Task);
    Request->SetObjectField(TEXT("variables"), Variables);
    CallRaw(TEXT("/task"), Request, FPostDelegate::CreateLambda([OnDone](const FPostResult& R)
    {
        FUmicatCompleteResult Out;
        if (!R.bOk) { Out.bOk = false; Out.Error = R.Error; OnDone.ExecuteIfBound(Out); return; }
        // one-of with no matching choice: the server answers ok:false and no text.
        bool bServerOk = true;
        R.Body->TryGetBoolField(TEXT("ok"), bServerOk);
        Out.bOk = bServerOk;
        R.Body->TryGetStringField(TEXT("text"), Out.Text);
        R.Body->TryGetBoolField(TEXT("truncated"), Out.bTruncated);
        OnDone.ExecuteIfBound(Out);
    }));
}

void UUmicatAISubsystem::Complete(const TSharedRef<FJsonObject>& Request, FUmicatCompleteDelegate OnDone)
{
    CallRaw(TEXT("/complete"), Request, FPostDelegate::CreateLambda([OnDone](const FPostResult& R)
    {
        FUmicatCompleteResult Out;
        if (!R.bOk) { Out.bOk = false; Out.Error = R.Error; OnDone.ExecuteIfBound(Out); return; }
        Out.bOk = true;
        R.Body->TryGetStringField(TEXT("text"), Out.Text);
        R.Body->TryGetBoolField(TEXT("truncated"), Out.bTruncated);
        OnDone.ExecuteIfBound(Out);
    }));
}

void UUmicatAISubsystem::CallRaw(const FString& Path, const TSharedRef<FJsonObject>& Body, FPostDelegate OnDone)
{
    SignIn(FUmicatSignInDelegate::CreateLambda([this, Path, Body, OnDone](const FUmicatSession& S)
    {
        if (!S.bOk) { FPostResult R; R.Error = S.Error; OnDone.ExecuteIfBound(R); return; }

        if (bFakeReplies && !IsDevSession())
        {
            // Said here rather than left to the server's 403, so the fix is in the message.
            FPostResult R; R.Error = Fail(TEXT("bad_request"), 0, TEXT("fake replies need a developer session: run from the editor with a developer token"));
            OnDone.ExecuteIfBound(R);
            return;
        }

        Post(Path + DevQuery(Path), Body, true, FString(), FPostDelegate::CreateLambda([this, Path, Body, OnDone](const FPostResult& R)
        {
            if (R.bOk || R.Error.Status != 401) { OnDone.ExecuteIfBound(R); return; }

            // The token died early: one fresh ticket, one retry.
            SignOut();
            SignIn(FUmicatSignInDelegate::CreateLambda([this, Path, Body, OnDone](const FUmicatSession& S2)
            {
                if (!S2.bOk) { FPostResult RR; RR.Error = S2.Error; OnDone.ExecuteIfBound(RR); return; }
                Post(Path + DevQuery(Path), Body, true, FString(), OnDone);
            }));
        }));
    }));
}

void UUmicatAISubsystem::Post(const FString& Path, const TSharedRef<FJsonObject>& Body, bool bWithToken, const FString& BearerOverride, FPostDelegate OnDone)
{
    FString Json;
    const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
    FJsonSerializer::Serialize(Body, Writer);

    const FString Url = FString::Printf(TEXT("%s/ext/v1/ai-services/%s%s"), *BaseUrl, *FGenericPlatformHttp::UrlEncode(ProjectId), *Path);

    const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
    Req->SetURL(Url);
    Req->SetVerb(TEXT("POST"));
    Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
    Req->SetHeader(TEXT("User-Agent"), UserAgent);
    const FString Bearer = !BearerOverride.IsEmpty() ? BearerOverride : (bWithToken ? Token : FString());
    if (!Bearer.IsEmpty()) Req->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Bearer);
    Req->SetContentAsString(Json);
    Req->SetTimeout(TimeoutSeconds); // UE 5.4+. On older engines use FHttpModule::Get().SetHttpTimeout.

    Req->OnProcessRequestComplete().BindLambda([OnDone](FHttpRequestPtr /*Request*/, FHttpResponsePtr Resp, bool bConnectedOk)
    {
        FPostResult Out;
        if (!bConnectedOk || !Resp.IsValid())
        {
            // UE does not cleanly separate a timeout from other connection failures here;
            // both surface as "network". Refine with GetFailureReason() on UE 5.4+ if needed.
            Out.Error = MakeUmicatError(TEXT("network"), 0, TEXT("the request failed (no response)"));
            OnDone.ExecuteIfBound(Out);
            return;
        }
        const int32 Status = Resp->GetResponseCode();
        const FString Text = Resp->GetContentAsString();

        TSharedPtr<FJsonObject> Parsed;
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
        FJsonSerializer::Deserialize(Reader, Parsed);

        if (Status >= 200 && Status < 300 && Parsed.IsValid())
        {
            Out.bOk = true; Out.Body = Parsed;
            OnDone.ExecuteIfBound(Out);
            return;
        }
        FString Message = Text;
        if (Parsed.IsValid()) Parsed->TryGetStringField(TEXT("message"), Message);
        Out.Error = MakeUmicatError(CodeForStatus(Status), Status, Message);
        if (Parsed.IsValid()) Parsed->TryGetStringField(TEXT("code"), Out.Error.Reason);
        OnDone.ExecuteIfBound(Out);
    });
    Req->ProcessRequest();
}

/* ---------------------------------- helpers ---------------------------------- */

FString UUmicatAISubsystem::DevToken() const
{
    if (!GIsEditor) return FString();
    if (!DevTokenOverride.IsEmpty()) return DevTokenOverride.TrimStartAndEnd();
    return FPlatformMisc::GetEnvironmentVariable(TEXT("UMICAT_DEV_TOKEN")).TrimStartAndEnd();
}

FString UUmicatAISubsystem::DevQuery(const FString& Path) const
{
    if (!IsDevSession()) return FString();
    TArray<FString> Q;
    if (bUseDrafts && Path == TEXT("/act")) Q.Add(TEXT("playbooks=draft"));
    if (bUseDrafts && Path == TEXT("/task")) Q.Add(TEXT("tasks=draft"));
    if (bFakeReplies) Q.Add(TEXT("fake=1"));
    return Q.Num() == 0 ? FString() : TEXT("?") + FString::Join(Q, TEXT("&"));
}

FString UUmicatAISubsystem::CodeForStatus(int32 Status)
{
    switch (Status)
    {
    case 400: return TEXT("bad_request");
    case 401: return TEXT("unauthorized");
    case 402: return TEXT("budget");
    case 403: return TEXT("forbidden");
    case 404: return TEXT("not_found");
    case 409: return TEXT("conflict");
    case 429: return TEXT("limited");
    case 502: return TEXT("steam_key");
    default:  return TEXT("server");
    }
}

FUmicatError UUmicatAISubsystem::Fail(const FString& Code, int32 Status, const FString& Message)
{
    return MakeUmicatError(Code, Status, Message);
}

int64 UUmicatAISubsystem::NowMs()
{
    return FDateTime::UtcNow().ToUnixTimestamp() * 1000;
}
