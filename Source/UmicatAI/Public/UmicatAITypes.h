// Copyright (c) 2026 Colorface Inc. MIT License.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

/**
 * Plain C++ types for the umicat AI SDK. Not USTRUCTs: the request/reply carry
 * arbitrary JSON (observation, history, actions, usage), which maps to
 * TSharedPtr<FJsonObject> rather than a fixed UPROPERTY layout. Blueprint nodes
 * can be layered on later.
 */

/** Why a call failed. Code is stable; Status is the HTTP status (0 before a response). */
struct FUmicatError
{
    FString Code;
    int32 Status = 0;
    FString Message;
    /** The service's own reason when it gives one (feature_not_enabled, memory_needs_player, ...); else empty. */
    FString Reason;
};

/** One action the character chose. Args matches the arg shape your game declared. */
struct FUmicatAction
{
    FString Name;
    TSharedPtr<FJsonObject> Args;
};

/** A call that broke a limit declared on the action's args (enum, min, max). Reason is for a developer to read, not to branch on. */
struct FUmicatRejectedAction
{
    FString Name;
    TSharedPtr<FJsonObject> Args;
    FString Reason;
};

/** What a character said and chose to do. Never thrown: check bOk. */
struct FUmicatActResult
{
    bool bOk = false;
    FString Say;
    TArray<FUmicatAction> Do;
    TSharedPtr<FJsonObject> Usage;
    /** True when the reply stopped at maxTokens: the line may be cut off or missing (and was still charged). Raise maxTokens, or leave it unset. */
    bool bTruncated = false;
    /** Calls that broke a declared limit. Not in Do; never carried out by the server. */
    TArray<FUmicatRejectedAction> Rejected;
    /** Actions declared with "required": true that have no accepted call this turn. Your game decides what that means. */
    TArray<FString> Missing;
    /** True when the request asked for memory; then the two fields below say what happened. */
    bool bHasMemory = false;
    /** Characters of stored conversation attached to the call. */
    int32 MemoryAttachedChars = 0;
    /** True when this turn was stored. */
    bool bMemoryStored = false;
    FUmicatError Error;
};

/** A one-shot completion with no playbook. */
struct FUmicatCompleteResult
{
    bool bOk = false;
    FString Text;
    /** True when the reply stopped at maxTokens: the line may be cut off or missing (and was still charged). Raise maxTokens, or leave it unset. */
    bool bTruncated = false;
    FUmicatError Error;
};

/** The result of signing in. */
struct FUmicatSession
{
    bool bOk = false;
    FString SteamId;
    FUmicatError Error;
};

/** Options for Configure. Every field is optional. */
struct FUmicatOptions
{
    /** Override the API base URL. Defaults to https://api.umicat.ai. */
    FString BaseUrl;
    /** Seconds before an HTTP call gives up with "timeout". 0 = leave the default (30). */
    float TimeoutSeconds = 0.f;
    /** A umicat access token for signing in as yourself from the editor, instead of UMICAT_DEV_TOKEN. Editor builds only. */
    FString DevToken;
    /** Developer sessions only: call the workspace playbooks, not the release. Default true. */
    bool bUseDrafts = true;
    /** Developer sessions only: made-up replies, no model call, no cost. Default false. */
    bool bFakeReplies = false;
};

/** Delegates handed the finished result. */
DECLARE_DELEGATE_OneParam(FUmicatActDelegate, const FUmicatActResult&);
DECLARE_DELEGATE_OneParam(FUmicatCompleteDelegate, const FUmicatCompleteResult&);
DECLARE_DELEGATE_OneParam(FUmicatSignInDelegate, const FUmicatSession&);

/** A memory call's answer: the service's JSON as it came (memories / entries / cleared). */
struct FUmicatMemoryResult
{
    bool bOk = false;
    TSharedPtr<FJsonObject> Body;
    FUmicatError Error;
};
DECLARE_DELEGATE_OneParam(FUmicatMemoryDelegate, const FUmicatMemoryResult&);

/** Broadcast once per successful sign-in (shared concurrent callers counted once). */
DECLARE_MULTICAST_DELEGATE_OneParam(FUmicatSignedInEvent, const FUmicatSession&);

/**
 * The developer supplies this. It obtains a hex-encoded Steam Web API ticket for
 * the identity "umicat" (GetAuthTicketForWebApi("umicat")) for the current player,
 * then calls the continuation with the hex, or an empty string on failure. The SDK
 * stays wrapper-agnostic: produce the ticket from the Steamworks SDK directly (most
 * likely), or any binding you use. You own the ticket handle — cancel it after.
 */
using FUmicatTicketProvider = TFunction<void(TFunction<void(const FString& /*HexTicket*/)>)>;
