// Copyright (c) 2026 Colorface Inc. MIT License.
#pragma once

#include "CoreMinimal.h"
#include "UmicatAITypes.h" // FUmicatTicketProvider

/**
 * The seam that keeps this test module free of any Steam dependency. The HOST
 * project (which may depend on the Steamworks SDK) registers a ticket provider
 * here before the e2e commandlet runs; the commandlet uses it for the Steam
 * phases (a, b). Exactly the ADR-070 contract — the developer supplies the
 * ticket; the SDK stays wrapper-agnostic — mirrored for the test harness, the way
 * the Unity test discovers its provider by reflection.
 *
 * The provider must mint a FRESH hex Web API ticket (identity "umicat") each call:
 * a ticket is single-use and phase a signs in twice.
 */
UMICATAITESTS_API void UmicatE2E_SetSteamTicketProvider(FUmicatTicketProvider Provider);
UMICATAITESTS_API FUmicatTicketProvider UmicatE2E_GetSteamTicketProvider();
