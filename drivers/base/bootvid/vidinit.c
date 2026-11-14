/*
 * PROJECT:     ReactOS Boot Video Driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Forward-compatible VidInitialize() entry-point
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#define CONFIG_SMP // FIXME for using generic definitions instead of hardcoded UP values
// FIXME: Use the dynamic KeGetPcr() definition, not the one that hardcodes KIP0PCRADDRESS/K0IPCR
#include <ntifs.h>
#include <ndk/ketypes.h> // For KeLoaderBlock

#include "keldrblk.h"


/* PUBLIC FUNCTIONS ***********************************************************/

/**
 * @brief   Generic VidInitializeEx() implemented by the bootvid modules.
 **/
BOOLEAN
NTAPI
VidInitializeEx(
    _In_ INT Phase,
    _In_ BOOLEAN SetMode,
    _In_opt_ PVOID LoaderBlock);

//#if (BOOTVID_EXPORTS_VERSION >= _WIN32_WINNT_WIN6)
/**
 * @brief   VidInitialize() implementation for Windows Vista+ (NT 6.x).
 **/
BOOLEAN
NTAPI
VidInitialize_NT6(
    _In_ INT Phase,
    _In_ BOOLEAN SetMode)
{
    /* On Vista+, VidInitialize() is only invoked with
     * the default kernel loader parameter block.
     * IMPORTANT NOTE: The KeLoaderBlock kernel export
     * *MAY NOT* be initialized in Vista+ !! */
KdpDbgPrint("%s(%d, %u)\n", __FUNCTION__, Phase, SetMode);

    __init_KeLoaderBlock_Support(Phase);

    return VidInitializeEx(Phase, SetMode, KeLoaderBlock);
}
//#else
/**
 * @brief   VidInitialize() implementation for Windows 2000-2003 (NT 5.x).
 **/
BOOLEAN
NTAPI
VidInitialize_NT5(
    _In_ BOOLEAN SetMode)
{
    /* On NT 5.x, VidInitialize() is only invoked at phase 1
     * with the default kernel loader parameter block */
KdpDbgPrint("%s(%u)\n", __FUNCTION__, SetMode);
    return VidInitializeEx(1, SetMode, KeLoaderBlock);
}
//#endif


/* Forward-declare the trampoline and function pointer */
typedef BOOLEAN (__cdecl *PVID_INITIALIZE_STUB)(PVOID p1, PVOID p2);
BOOLEAN __cdecl VidInitialize_Trampoline(PVOID p1, PVOID p2); // Defined in vidinit.S

/* Initially points to the trampoline, then atomically updated to VidInitialize_NT*() */
volatile PVID_INITIALIZE_STUB VidInitialize_Stub = VidInitialize_Trampoline;

/**
 * @brief
 * Selects the VidInitialize_NT*() implementation.
 *
 * @note
 * The routine is marked no-inline, so that it isn't inlined
 * into the trampoline and messes with its stack.
 * Ensure also no stripping or alteration under LTO (/GL or -flto).
 **/
DECLSPEC_NOINLINE
#if defined(__GNUC__) || defined(__clang__)
__attribute__((used))
#endif
VOID
__cdecl
init_VidInitialize(VOID)
{
    ULONG MajorVersion, MinorVersion;
    PVOID Target;

    KdpInitDebug();

    (void)PsGetVersion(&MajorVersion, &MinorVersion, NULL, NULL);
    KdpDbgPrint("init_VidInitialize for NT %lu.%lu\n", MajorVersion, MinorVersion);

    if (MajorVersion < 6)
        Target = (PVOID)(ULONG_PTR)VidInitialize_NT5;
    else // if (MajorVersion >= 6)
        Target = (PVOID)(ULONG_PTR)VidInitialize_NT6;

    (void)InterlockedExchangePointer((PVOID*)&VidInitialize_Stub, Target);

#if 0
    if (MajorVersion >= 6)
        __init_KeLoaderBlock_Support(...);
#endif
}


#if !defined(_M_IX86) && !defined(_M_AMD64) && !defined(_M_ARM) && !defined(_M_ARM64)
#error "Please implement an assembler version for this platform! (see vidinit.S)"
#endif

/* EOF */
