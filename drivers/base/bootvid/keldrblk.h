/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Helpers to determine the kernel loader parameter block pointer
 *              (KeLoaderBlock) when its value is NOT imported by the Windows
 *              kernel (on Vista and later).
 * COPYRIGHT:   Copyright 2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#pragma once

#ifndef CONFIG_SMP
#define CONFIG_SMP // FIXME for using generic definitions instead of hardcoded UP values
#endif
// // FIXME: Use the dynamic KeGetPcr() definition, not the one that hardcodes KIP0PCRADDRESS/K0IPCR
// #include <ntifs.h>
#include <ndk/halfuncs.h> // For PLOADER_PARAMETER_BLOCK

#define NOEXTAPI
#include <wdbgexts.h>

/* PSEH for SEH Support */
#include <pseh/pseh2.h>

#include "debug0.h"

/* KeLoaderBlock DETERMINATION ROUTINES ***************************************/

ULONG MajorVersion, MinorVersion, BuildNumber;
PVOID RealKeLoaderBlock = NULL;

#if defined(_M_IX86)

FORCEINLINE
ULONG_PTR
KeGetContextPc(PCONTEXT Context)
{
    return Context->Eip;
}

FORCEINLINE
ULONG_PTR
KeGetContextFrameRegister(PCONTEXT Context)
{
    return Context->Ebp;
}

FORCEINLINE
VOID
KeSetContextFrameRegister(PCONTEXT Context, ULONG_PTR Frame)
{
    Context->Ebp = Frame;
}

#elif defined(_M_AMD64)

FORCEINLINE
ULONG_PTR
KeGetContextPc(PCONTEXT Context)
{
    return Context->Rip;
}

FORCEINLINE
ULONG_PTR
KeGetContextFrameRegister(PCONTEXT Context)
{
    return Context->Rbp;
}

FORCEINLINE
VOID
KeSetContextFrameRegister(PCONTEXT Context, ULONG_PTR Frame)
{
    Context->Rbp = Frame;
}

#elif defined(_M_ARM)

FORCEINLINE
ULONG_PTR
KeGetContextPc(
    _In_ PCONTEXT Context)
{
    return Context->Pc;
}

FORCEINLINE
ULONG_PTR
KeGetContextFrameRegister(
    _In_ PCONTEXT Context)
{
    return Context->R11;
}

FORCEINLINE
VOID
KeSetContextFrameRegister(
    _Inout_ PCONTEXT Context,
    _In_ ULONG_PTR Frame)
{
    Context->R11 = Frame;
}

#elif defined(_M_ARM64)

FORCEINLINE
ULONG_PTR
KeGetContextPc(
    _In_ PCONTEXT Context)
{
    return Context->Pc;
}

FORCEINLINE
ULONG_PTR
KeGetContextFrameRegister(
    _In_ PCONTEXT Context)
{
    return Context->Fp;
}

FORCEINLINE
VOID
KeSetContextFrameRegister(
    _Inout_ PCONTEXT Context,
    _In_ ULONG_PTR Frame)
{
    Context->Fp = Frame;
}

#else
    #error Unknown architecture
#endif

#define KdbpPrint KdpDbgPrint

NTSTATUS
KdbpSafeReadMemory(
    _Out_ PVOID Dest,
    _In_ PVOID Src,
    _In_ ULONG Bytes)
{
    PVOID CurrentPage, PreviousPage = ((PVOID)-1);
    PUCHAR ptr1 = Src, ptr2 = Dest;
    ULONG size;

    while (Bytes)
    {
        CurrentPage = PAGE_ALIGN(ptr1);
        if (CurrentPage != PreviousPage)
        {
            /* We are crossing a new page, verify whether it's valid
             * and bail out if it isn't */
            if (!MmIsAddressValid(CurrentPage))
                return STATUS_UNSUCCESSFUL;
            PreviousPage = CurrentPage;
        }

        size = PAGE_SIZE - (ptr1 - (PUCHAR)CurrentPage);
        size = min(size, Bytes);
        RtlCopyMemory(ptr2, ptr1, size);
        ptr1 += size;
        ptr2 += size;
        Bytes -= size;
    }

    return STATUS_SUCCESS;
}

ULONG
KdbpCmdBackTrace(
    _In_ ULONG FramesToSkip,
    _In_ ULONG FramesToCapture,
    _Out_writes_to_(FramesToCapture, return) PVOID *BackTrace)
{
    ULONG Result = 0;
    CONTEXT Context;
    ULONG_PTR Frame;
    ULONG_PTR Address;

    RtlCaptureContext(&Context);
    Frame = KeGetContextFrameRegister(&Context);

    /* Initial frame (this function) */
    if (FramesToSkip)
    {
        /* Skip it */
        --FramesToSkip;
    }
    else if (FramesToCapture)
    {
        /* Get it */
        *BackTrace++ = (PVOID)KeGetContextPc(&Context);
        --FramesToCapture, ++Result;
    }

    /* Walk through the frames */
    while (FramesToCapture)
    {
        BOOLEAN GotNextFrame;

        if (Frame == 0)
            goto CheckForParentTask;

        Address = 0;
        if (!NT_SUCCESS(KdbpSafeReadMemory(&Address, (PVOID)(Frame + sizeof(ULONG_PTR)), sizeof(ULONG_PTR))))
        {
            KdbpPrint("Couldn't access memory at 0x%p!\n", Frame + sizeof(ULONG_PTR));
            goto CheckForParentTask;
        }

        if (Address == 0)
            goto CheckForParentTask;

        GotNextFrame = NT_SUCCESS(KdbpSafeReadMemory(&Frame, (PVOID)Frame, sizeof(ULONG_PTR)));
        if (GotNextFrame)
        {
            KeSetContextFrameRegister(&Context, Frame);
        }
        // else
            // Frame = 0;

        if (FramesToSkip)
        {
            /* Skip it */
            --FramesToSkip;
        }
        else if (FramesToCapture)
        {
            /* Get it */
            *BackTrace++ = (PVOID)Address;
            --FramesToCapture, ++Result;
        }

        if (!GotNextFrame)
        {
            KdbpPrint("Couldn't access memory at 0x%p!\n", Frame);
            goto CheckForParentTask; // break;
        }

        continue;

CheckForParentTask:
#ifdef _M_IX86
        /* We have ended the stack walking for the current (active) TSS.
         * We only care about this one, and won't handle any parent nested TSS. */
#else
        /* There is no real equivalent to TSS'es on other platforms */
#endif
        break;
    }

    return Result;
}

VOID
TestStackTraces(_In_ INT Phase)
{
    PVOID CallersAddress, CallersCaller;
    ULONG_PTR LowLimit = 0, HighLimit = 0;
    PVOID Backtrace[64];
    ULONG ActualCount, i;
    //KIRQL OldIrql;

KdpDbgPrint("--> In TestStackTraces\n");
//    /* Check if we're at high level or lower */
//    OldIrql = KeGetCurrentIrql();
//    if (OldIrql <= HIGH_LEVEL)
//    {
//        /* Raise IRQL to high level (NOTE: dispatch level is not enough!) */
//        KeRaiseIrql(HIGH_LEVEL, &OldIrql);
//KdpDbgPrint("--> Raised to HIGH_LEVEL\n");
//    }
KdpDbgPrint("--> Here! Now let's test stuff\n");

    PKTHREAD kThread = KeGetCurrentThread();
    PVOID InitialStack = IoGetInitialStack();
#ifdef _WIN64 // Offsets for x64 Win10 20H2
    PVOID* pkThrInitialStack = (PVOID*)((ULONG_PTR)kThread + 0x28);
    PVOID* pkThrStackLimit   = (PVOID*)((ULONG_PTR)kThread + 0x30);
    PVOID* pkThrStackBase    = (PVOID*)((ULONG_PTR)kThread + 0x38);
    PVOID* pkThrKernelStack  = (PVOID*)((ULONG_PTR)kThread + 0x58);
#else // Offsets for x86 Win7
    PVOID* pkThrInitialStack = (PVOID*)((ULONG_PTR)kThread + 0x28);
    PVOID* pkThrStackLimit   = (PVOID*)((ULONG_PTR)kThread + 0x2C);
    PVOID* pkThrStackBase    = (PVOID*)((ULONG_PTR)kThread + 0x190);
    PVOID* pkThrKernelStack  = (PVOID*)((ULONG_PTR)kThread + 0x30);
#endif
KdpDbgPrint("--> Thread 0x%p:\n"
            "    InitialStack: 0x%p (0x%p)\n"
            "    StackLimit  : 0x%p\n"
            "    StackBase   : 0x%p\n"
            "    KernelStack : 0x%p\n",
            kThread, InitialStack, *pkThrInitialStack,
            *pkThrStackLimit, *pkThrStackBase, *pkThrKernelStack);

KdpDbgPrint("--> Approximate current RSP: 0x%p\n", &CallersAddress);

    PKPCR Pcr = KeGetPcr();
    if (Pcr)
    {
KdpDbgPrint("--> PCR 0x%p:\n"
            "    NtTib.StackLimit: 0x%p\n"
            "    NtTib.StackBase : 0x%p\n",
            Pcr, Pcr->NtTib.StackLimit, Pcr->NtTib.StackBase);
    }
#ifdef _WIN64
// NOTE: KPRCB::RspBase *always* at offset 0x28
// from WinXP x64 up to Windows 11 26H2 included.
    PKPRCB Prcb = KeGetCurrentPrcb();// Pcr->CurrentPrcb;
KdpDbgPrint("--> Prcb 0x%p:\n"
            "    RspBase         : 0x%p\n",
            Prcb, *(PVOID*)((ULONG_PTR)Prcb + 0x28 /*RspBase*/));
            (void)Prcb->RspBase;
    // Usually same value as KTHREAD::StackBase

    /*
     * On non-x86 platforms (e.g. x64, ARM, ...), RtlCaptureStackBackTrace/
     * Rtl(p)WalkFrameChain and also IoGetStackLimits, invoke RtlpGetStackLimits,
     * which calls KeQueryCurrentStackInformation and ___fastfail(4) on Win10
     * (or BSoDs DRIVER_VERIFIER_DETECTED_VIOLATION (0xC4) with parameter 0x91)
     * if it fails.
     */
    BOOLEAN PrcbRspBaseHacked = FALSE;
    if (InitialStack == NULL)
    {
        if (InitialStack == *(PVOID*)((ULONG_PTR)Prcb + 0x28))
        {
            *(PVOID*)((ULONG_PTR)Prcb + 0x28) = (PVOID)1;
            // Or we could instead set the InitialStack to non-zero...

            /////// *pkThrStackLimit = Pcr->NtTib.StackLimit;
            /////// *pkThrStackBase  = Pcr->NtTib.StackBase;

            PrcbRspBaseHacked = TRUE;
        }
    }
#endif

    IoGetStackLimits(&LowLimit, &HighLimit);
KdpDbgPrint("  IoGetStackLimits: LowLimit: 0x%p, HighLimit: 0x%p\n\n", LowLimit, HighLimit);

#ifdef _WIN64
    if (PrcbRspBaseHacked)
    {
        *pkThrStackLimit = (PVOID)LowLimit;
        *pkThrStackBase  = (PVOID)HighLimit;
    }
#endif

    RtlGetCallersAddress(&CallersAddress, &CallersCaller);
KdpDbgPrint("  CallersAddress: 0x%p, CallersCaller: 0x%p\n\n", CallersAddress, CallersCaller);

    RtlZeroMemory(Backtrace, sizeof(Backtrace));
    _SEH2_TRY
    {
    ActualCount = RtlCaptureStackBackTrace(0, RTL_NUMBER_OF(Backtrace), Backtrace, NULL);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
KdpDbgPrint(" *** RtlCaptureStackBackTrace(0) failed, exception 0x%lx\n", _SEH2_GetExceptionCode());
    ActualCount = 0;
    }
    _SEH2_END;
KdpDbgPrint("  RtlCaptureStackBackTrace(0) - Count: %u\n", ActualCount);
    for (i = 0; i < ActualCount; ++i)
        KdpDbgPrint("  Backtrace[%u]:\t0x%p\n", i, Backtrace[i]);
KdpDbgPrint("  END RtlCaptureStackBackTrace(0)--------\n\n");

    RtlZeroMemory(Backtrace, sizeof(Backtrace));
    _SEH2_TRY
    {
    ActualCount = RtlCaptureStackBackTrace(2, RTL_NUMBER_OF(Backtrace), Backtrace, NULL);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
KdpDbgPrint(" *** RtlCaptureStackBackTrace(2) failed, exception 0x%lx\n", _SEH2_GetExceptionCode());
    ActualCount = 0;
    }
    _SEH2_END;
KdpDbgPrint("  RtlCaptureStackBackTrace(2) - Count: %u\n", ActualCount);
    for (i = 0; i < ActualCount; ++i)
        KdpDbgPrint("  Backtrace[%u]:\t0x%p\n", i, Backtrace[i]);
KdpDbgPrint("  END RtlCaptureStackBackTrace(2)--------\n\n");

    RtlZeroMemory(Backtrace, sizeof(Backtrace));
    _SEH2_TRY
    {
    ActualCount = RtlWalkFrameChain(Backtrace, RTL_NUMBER_OF(Backtrace), 2 << 8);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
KdpDbgPrint(" *** RtlWalkFrameChain(2) failed, exception 0x%lx\n", _SEH2_GetExceptionCode());
    ActualCount = 0;
    }
KdpDbgPrint("  RtlWalkFrameChain(2) - Count: %u\n", ActualCount);
    for (i = 0; i < ActualCount; ++i)
        KdpDbgPrint("  Backtrace[%u]:\t0x%p\n", i, Backtrace[i]);
KdpDbgPrint("  END RtlWalkFrameChain(2)--------\n\n");

    RtlZeroMemory(Backtrace, sizeof(Backtrace));
    ActualCount = KdbpCmdBackTrace(2, RTL_NUMBER_OF(Backtrace), Backtrace);
KdpDbgPrint("  Using KDBG routine - Count: %u\n", ActualCount);
    for (i = 0; i < ActualCount; ++i)
        KdpDbgPrint("  Backtrace[%u]:\t0x%p\n", i, Backtrace[i]);
KdpDbgPrint("  ------------------------------\n\n");

Quit:
#ifdef _WIN64
    if (PrcbRspBaseHacked)
    {
        *(PVOID*)((ULONG_PTR)Prcb + 0x28) = NULL;
        *pkThrStackLimit = NULL;
        *pkThrStackBase  = NULL;
    }
#endif
//    /* If we were at high level or lower, restore the old IRQL */
//    if (OldIrql <= HIGH_LEVEL)
//        KeLowerIrql(OldIrql);
}

/**
 * @brief
 * Try to find the KeLoaderBlock pointer, by retrieving it from the
 * KdDebuggerDataBlock, obtained in turn via KdVersionBlock from the
 * processor 0 KPCR.
 *
 * @note
 * - This routine works only when run from processor 0.
 * - This routine is usable only on Windows XP and above.
 * - The KPCR structure member offsets (up until PrcbData) are stable
 *   across all NT versions.
 **/
// #if (NTDDI_VERSION >= NTDDI_WINXP)
PLOADER_PARAMETER_BLOCK
FindKeLoaderBlockViaKPCR(_In_ INT Phase)
{
    PVOID RealKeLoaderBlock = NULL; // FIXME: Shadows the global
    PDBGKD_GET_VERSION64 KdVersionBlock = NULL;
    PKPCR Pcr = KeGetPcr();

    /* Not supported on NT versions below 5.1 (XP) */
    if ((MajorVersion < 5) || (MajorVersion == 5 && MinorVersion < 1))
        return NULL;

KdpDbgPrint("FindKeLoaderBlockViaKPCR() - Pcr: 0x%p\n", Pcr);
    if (Pcr)
        KdVersionBlock = Pcr->KdVersionBlock;
KdpDbgPrint("  KdVersionBlock: 0x%p\n", KdVersionBlock);
    /*
     * See https://scudette.blogspot.com/2012/11/finding-kernel-debugger-block.html
     * that mentions that KdVersionBlock can be NULL, which will be the case
     * when the kernel debugger hasn't been initialized yet (x86 systems),
     * or always (non-x86 systems).
     */
    if (KdVersionBlock && (KdVersionBlock->Flags & DBGKD_VERS_FLAG_DATA))
    {
        PLIST_ENTRY DebuggerDataList;
        PKDDEBUGGER_DATA64 KdDebuggerDataBlock = NULL;
        PVOID* KeLoaderBlockPtr = NULL;

        DebuggerDataList = *(PLIST_ENTRY*)&KdVersionBlock->DebuggerDataList;
KdpDbgPrint("    DebuggerDataList: 0x%p\n", DebuggerDataList);
        if (DebuggerDataList && !IsListEmpty(DebuggerDataList))
            KdDebuggerDataBlock = CONTAINING_RECORD(DebuggerDataList->Flink, KDDEBUGGER_DATA64, Header.List);
KdpDbgPrint("    KdDebuggerDataBlock: 0x%p (TAG %08x)\n",
        KdDebuggerDataBlock, KdDebuggerDataBlock ? KdDebuggerDataBlock->Header.OwnerTag : -1);
        if (KdDebuggerDataBlock)
            KeLoaderBlockPtr = *(PVOID**)&KdDebuggerDataBlock->KeLoaderBlock;

KdpDbgPrint("    KeLoaderBlockPtr: 0x%p\n", KeLoaderBlockPtr);
        _SEH2_TRY
        {
            /*
             * IMPORTANT NOTE: The KeLoaderBlock pointer value retrieved
             * there (and set by Windows), is, for Windows 7+, shifted by:
             *   FIELD_OFFSET(LOADER_PARAMETER_BLOCK, LoadOrderListHead)
             * for backwards-compatibility purposes, skipping the new
             * OsMajor/MinorVersion, Size, and Reserved fields.
             * In KdInitSystem(), the KdDebuggerDataBlock entry KeLoaderBlock
             * is changed to point to KdpLoaderDebuggerBlock, that is set
             * to the KeLoaderBlock address + the offset.
             * That variable is later set to NULL at Phase 1 initialization.
             */
            if (KeLoaderBlockPtr)
            {
                if (MmIsAddressValid(KeLoaderBlockPtr))
                    RealKeLoaderBlock = *KeLoaderBlockPtr;
                else
KdpDbgPrint("  ** BUGGY KeLoaderBlockPtr: 0x%p **\n", KeLoaderBlockPtr);
                if (RealKeLoaderBlock && !MmIsAddressValid(RealKeLoaderBlock))
                {
KdpDbgPrint("  ** BUGGY RealKeLoaderBlock: 0x%p **\n", RealKeLoaderBlock);
                    RealKeLoaderBlock = NULL;
                }
            }
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
KdpDbgPrint("  ** BUGGY KeLoaderBlockPtr: 0x%p **\n", KeLoaderBlockPtr);
            RealKeLoaderBlock = NULL;
        }
        _SEH2_END;
    }
KdpDbgPrint("    RealKeLoaderBlock: 0x%p\n\n", RealKeLoaderBlock);
    return (PLOADER_PARAMETER_BLOCK)RealKeLoaderBlock;
}
// #endif // (NTDDI_VERSION >= NTDDI_WINXP)



const UCHAR*
CheckPattern(
    _In_reads_(PatternSize) const UCHAR* Buffer,
    _In_reads_(PatternSize) const UCHAR* Pattern,
    _In_reads_(PatternSize) const UCHAR* Mask,
    _In_ SIZE_T PatternSize)
{
    SIZE_T i;
    for (i = 0; i < PatternSize; ++i)
    {
        if ((Mask[i] != '?') && (Buffer[i] != Pattern[i]))
            return NULL;
    }
    return Buffer;
}

#if 0
PUCHAR
FindPattern(
    _In_reads_(BufferSize) const UCHAR* Buffer,
    _In_ SIZE_T BufferSize,
    _In_ const UCHAR* Pattern,
    _In_ PCWSTR Mask)
{
    const UCHAR* ptr = Buffer;
    SIZE_T PatternLen = strlen(Mask);
    SIZE_T i;

    if (BufferSize == 0)
        return NULL;
    if (BufferSize < PatternLen)
        return NULL;

    BufferSize -= PatternLen;


    if ((Mask[i] != '?') && (Buffer[i] != Pattern[i]))
        return NULL;

    return Buffer;
}
#endif

/**
 * @brief
 * Determine the beginning of nt!KiSystemStartup, by walking up the call chains.
 *
 * @note
 * - This routine must be invoked from a call chain that *originated* from KiSystemStartup.
 * - Since the NT kernel isn't relocated after being loaded by NTLDR/winload.exe,
 *   the retrieved KiSystemStartup address remains stable while the system is running.
 **/
PVOID
FindKiSystemStartup(VOID)
{
    static PVOID pfnKiSystemStartup = NULL;
    PVOID Backtrace[64];
    ULONG ActualCount, i;

    /* If the KiSystemStartup address has been previously determined, just return it */
    //if (pfnKiSystemStartup)
    //    return pfnKiSystemStartup;
    pfnKiSystemStartup = NULL; // Test scanning....

    /* Find the bottommost call site, which should originate from KiSystemStartup */
    RtlZeroMemory(Backtrace, sizeof(Backtrace));
    ActualCount = RtlWalkFrameChain(Backtrace, RTL_NUMBER_OF(Backtrace), 0);
    for (i = 0; i < ActualCount; ++i)
    {
        if (Backtrace[i] == NULL)
        {
            /* The first entry before a NULL entry is the one sought */
            if (i > 0)
                --i; // Address: Backtrace[i]
            break;
        }
    }
    /* If not found already, always consider the bottommost entry if it's there */
    if ((i >= ActualCount) && (ActualCount > 0))
        i = ActualCount - 1; // Address: Backtrace[i]

    /* If NULL, bail out */
    if (!Backtrace[i])
    {
        KdpDbgPrint("%s(): cannot find bottommost call site, bail out\n", __FUNCTION__);
        return NULL;
    }

    /* Now, attempt to determine the beginning of KiSystemStartup
     * (if it's the function we really originated from) */
    {
#if defined(_M_IX86)
    /* push ebp; mov ebp, esp; sub esp, 20h; mov ebx, [ebp+8] */ /* mov m32, ebx */
    const UCHAR Pattern[] = "\x55\x8B\xEC\x83\xEC\x20\x8B\x5D\x08" /*"\x89\x1D\x00\x00\x00\x00"*/;
    const UCHAR Mask[]    =  {'.','.','.','.','.','?','.','.','.'} /* ,'.','.','?','?','?','?' */;
#elif defined(_M_AMD64)
    /* sub rsp, 38h; mov [rsp+38h-8h], r15; */              /* mov r15, rsp; mov m64, rcx */
    const UCHAR Pattern[] = "\x48\x83\xEC\x38\x4C\x89\x7C\x24\x30" /*"\x4C\x8B\xFC\x48\x89\x0D\x00\x00\x00\x00"*/;
    const UCHAR Mask[]    =  {'.','.','.','?','.','.','.','.','?'} /*  '.','.','.','.','.','.','?','?','?','?' */;
// #elif defined(_M_ARM)
// #elif defined(_M_ARM64)
#else
    #error Unknown architecture
#endif
    PUCHAR pEnd = Backtrace[i]; // We scan a region that ends there.
    PUCHAR ptr = pEnd;
    ///PVOID CurrentPage, PreviousPage = ((PVOID)-1);

    ptr -= sizeof(Mask);
    KdpDbgPrint("%s(): end @ 0x%p, start scanning @ 0x%p backwards\n", __FUNCTION__, pEnd, ptr);
    while (pEnd - ptr < 3*PAGE_SIZE) // Scan at most 3 pages backwards.
    {
        // TODO: Verify validity of memory range [ptr - sizeof(Mask); ptr]

        KdpDbgPrint(".");
        if (CheckPattern(ptr, Pattern, Mask, sizeof(Mask)) == ptr)
        {
            /* Found it */
            pfnKiSystemStartup = ptr;
            break;
        }
        --ptr;
    }
    KdpDbgPrint("\n");
    }

    if (pfnKiSystemStartup)
        KdpDbgPrint("%s(): KiSystemStartup found @ 0x%p\n", __FUNCTION__, pfnKiSystemStartup);
    else
        KdpDbgPrint("%s(): KiSystemStartup not found\n", __FUNCTION__);
    return pfnKiSystemStartup;
}

PLOADER_PARAMETER_BLOCK
FindKeLoaderBlockViaKiSystemStartup(_In_ INT Phase)
{
    PVOID RealKeLoaderBlock = NULL; // FIXME: Shadows the global
    PVOID pfnKiSystemStartup;

    PEPROCESS CurrProcess = PsGetCurrentProcess();
    PETHREAD CurrThread = PsGetCurrentThread();
KdpDbgPrint("FindKeLoaderBlockViaKiSystemStartup() - CurrProcess: 0x%p, CurrThread: 0x%p\n", CurrProcess, CurrThread);
// NOTE: We cannot use CurrThread->StartAddress nor CurrProcess->Peb->ImageBaseAddress,
// because neither StartAddress nor Peb are initialized for the kernel initial/idle thread.

    TestStackTraces(Phase);

    pfnKiSystemStartup = ((Phase >= 0) ? FindKiSystemStartup() : NULL);
KdpDbgPrint("  pfnKiSystemStartup: 0x%p\n", pfnKiSystemStartup);
    if (pfnKiSystemStartup)
    {
#include <pshpack1.h>
        typedef union _UNALIGNED_LONG32
        {
            UCHAR Value[4];
            LONG  AsLong32;
        } UNALIGNED_LONG32;
        typedef union _UNALIGNED_LONG64
        {
            UCHAR Value[8];
            LONGLONG AsLong64;
        } UNALIGNED_LONG64;
#include <poppack.h>

        const UCHAR* ptr = pfnKiSystemStartup;
        PVOID CurrentPage, PreviousPage = ((PVOID)-1);

        ULONG_PTR KeLoaderBlockPtr = 0;

        KdpDbgPrint("\n");
        DbgDumpBuffer(pfnKiSystemStartup, 0, 0x100, TRUE);
        KdpDbgPrint("\n");

#if defined(_M_IX86)
        /*
         * On Windows, find the first instance of:
         * mov ebx, [ebp+8]
         * mov ds:KeLoaderBlock, ebx
         */
        while (ptr - (PUCHAR)pfnKiSystemStartup < 0x100)
        {
            CurrentPage = PAGE_ALIGN(ptr);
            if (CurrentPage != PreviousPage)
            {
                /* We are crossing a new page, verify whether it's valid
                 * and bail out if it isn't */
                if (!MmIsAddressValid(CurrentPage))
                    break;
                PreviousPage = CurrentPage;
            }

            if (ptr[0] == 0x8B &&     // mov r32, m32 (== lea r32, m32)
                ptr[1] == 0x5D &&     //     ebx
                ptr[2] == 0x08)       //          [ebp+8]
            {
                ptr += 3;
                if (ptr[0] == 0x89 && // mov m32, ebx
                    ptr[1] == 0x1D)   // on x64: mov dword ptr [rip+moffs32], ebx
                {
                    UNALIGNED_LONG32 memloc;
                    ptr += 2;
                    memloc.Value[0] = ptr[0];
                    memloc.Value[1] = ptr[1];
                    memloc.Value[2] = ptr[2];
                    memloc.Value[3] = ptr[3];
KdpDbgPrint("    (2:ebx) memloc.AsLong32: 0x%lx\n", memloc.AsLong32);
                    KeLoaderBlockPtr = (ULONG_PTR)memloc.AsLong32;
                    break;
                }
                else
                if (ptr[0] == 0x89 && // mov m32, ebx
                    ptr[1] == 0x1C && ptr[2] == 0x25)
                {
                    UNALIGNED_LONG32 memloc;
                    ptr += 3;
                    memloc.Value[0] = ptr[0];
                    memloc.Value[1] = ptr[1];
                    memloc.Value[2] = ptr[2];
                    memloc.Value[3] = ptr[3];
KdpDbgPrint("    (3:ebx) memloc.AsLong32: %ld\n", memloc.AsLong32);
                    KeLoaderBlockPtr = (ULONG_PTR)memloc.AsLong32;
                    break;
                }
            }
            /*
             * Alternative is:
             * mov eax, [ebp+8]
             * mov ds:KeLoaderBlock, eax
             */
            else
            if (ptr[0] == 0x8B &&   // mov r32, m32 (== lea r32, m32)
                ptr[1] == 0x45 &&   //     eax
                ptr[2] == 0x08)     //          [ebp+8]
            {
                ptr += 3;
                if (ptr[0] == 0xA3) // mov moffs32, eax // Offset relative to selector base.
                {
                    UNALIGNED_LONG32 offset;
                    ptr++;
                    offset.Value[0] = ptr[0];
                    offset.Value[1] = ptr[1];
                    offset.Value[2] = ptr[2];
                    offset.Value[3] = ptr[3];
KdpDbgPrint("    (1:eax) offset.AsLong32: %ld (0x%lx)\n", offset.AsLong32, offset.AsLong32);
                    /* NOTE: The offset is sign-extended */
                    KeLoaderBlockPtr = (LONG_PTR)offset.AsLong32;
                    break;
                }
                else
                if (ptr[0] == 0x89 && // mov m32, eax
                    ptr[1] == 0x05)   // on x64: mov dword ptr [rip+moffs32], eax
                {
                    UNALIGNED_LONG32 memloc;
                    ptr += 2;
                    memloc.Value[0] = ptr[0];
                    memloc.Value[1] = ptr[1];
                    memloc.Value[2] = ptr[2];
                    memloc.Value[3] = ptr[3];
KdpDbgPrint("    (2:eax) memloc.AsLong32: 0x%lx\n", memloc.AsLong32);
                    KeLoaderBlockPtr = (ULONG_PTR)memloc.AsLong32;
                    break;
                }
                else
                if (ptr[0] == 0x89 && // mov m32, eax
                    ptr[1] == 0x04 && ptr[2] == 0x25)
                {
                    UNALIGNED_LONG32 memloc;
                    ptr += 3;
                    memloc.Value[0] = ptr[0];
                    memloc.Value[1] = ptr[1];
                    memloc.Value[2] = ptr[2];
                    memloc.Value[3] = ptr[3];
KdpDbgPrint("    (3:eax) memloc.AsLong32: 0x%lx\n", memloc.AsLong32);
                    KeLoaderBlockPtr = (ULONG_PTR)memloc.AsLong32;
                    break;
                }
            }
            else
            {
                /* Something else */
                ptr++;
            }
        }
#elif defined(_M_AMD64)
        /*
         * On Windows, find the first instance of:
         * mov cs:KeLoaderBlock, rcx
         */
        while (ptr - (PUCHAR)pfnKiSystemStartup < 0x100)
        {
            CurrentPage = PAGE_ALIGN(ptr);
            if (CurrentPage != PreviousPage)
            {
                /* We are crossing a new page, verify whether it's valid
                 * and bail out if it isn't */
                if (!MmIsAddressValid(CurrentPage))
                    break;
                PreviousPage = CurrentPage;
            }

            // Note: alternatively, we could find: 'mov <stack>, rcx' ... 'mov <reg>, <stack>' 'mov cs:KeLoaderBlock, <reg>'
            // or, 'mov <reg1>, rcx' ... 'mov <reg2>, <reg1>' 'mov cs:KeLoaderBlock, <reg2>'
            if (ptr[0] == 0x48 && // REX.W
                ptr[1] == 0x89 && // mov qword ptr [rip+moffs32], rcx
                ptr[2] == 0x0D)
            {
                UNALIGNED_LONG32 offset;
                ptr += 3;
                offset.Value[0] = ptr[0];
                offset.Value[1] = ptr[1];
                offset.Value[2] = ptr[2];
                offset.Value[3] = ptr[3];
                ptr += 4;
KdpDbgPrint("    (3:rcx) offset.AsLong32: %ld (0x%lx)\n", offset.AsLong32, offset.AsLong32);
                /* NOTE: The 32-bit offset is sign-extended */
                KeLoaderBlockPtr = (ULONG_PTR)ptr + (LONG_PTR)offset.AsLong32;
                break;
            }
            else
            if (ptr[0] == 0x48 && // REX.W
                ptr[1] == 0x89 && // mov qword ptr [disp32], rcx
                ptr[2] == 0x0C && ptr[3] == 0x25)
            {
                UNALIGNED_LONG32 memloc;
                ptr += 4;
                memloc.Value[0] = ptr[0];
                memloc.Value[1] = ptr[1];
                memloc.Value[2] = ptr[2];
                memloc.Value[3] = ptr[3];
KdpDbgPrint("    (4:rcx) memloc.AsLong32: 0x%lx\n", memloc.AsLong32);
                /* NOTE: The 32-bit displacement is sign-extended */
                KeLoaderBlockPtr = (ULONG_PTR)(LONG_PTR)memloc.AsLong32;
                break;
            }
            else
            {
                /* Something else */
                ptr++;
            }
        }
#elif defined(_M_ARM)
        /*
         * On Windows ARMv7 Thumb-2 little-endian, find the first instance of:
         * LDR R1, =KeLoaderBlock
         * STR R0, [R1]
         */
        while (ptr - (PUCHAR)pfnKiSystemStartup < 0x100)
        {
            USHORT inst;
            PULONG label;

            CurrentPage = PAGE_ALIGN(ptr);
            if (CurrentPage != PreviousPage)
            {
                /* We are crossing a new page, verify whether it's valid
                 * and bail out if it isn't */
                if (!MmIsAddressValid(CurrentPage))
                    break;
                PreviousPage = CurrentPage;
            }

            // https://support.arm.com/documentation/ddi0406/c/Application-Level-Architecture/Instruction-Details/Alphabetical-list-of-instructions/LDR--literal-?lang=en
            // https://support.arm.com/documentation/ddi0406/c/Application-Level-Architecture/Thumb-Instruction-Set-Encoding/16-bit-Thumb-instruction-encoding/Load-store-single-data-item?lang=en
            // https://support.arm.com/documentation/ddi0406/c/Application-Level-Architecture/Instruction-Details/Alphabetical-list-of-instructions/STR--immediate--Thumb-?lang=en
            inst = *(PUSHORT)ptr;
            if ((inst >> 8) & 0xFF == 0x49) // LDR R1, <label> (01001.001)
            {
                /* Retrieve the candidate label address */
                ptr += 2;
                label = (PULONG)(ALIGN_UP_BY(ptr, 4) + ((inst & 0xFF) << 2));

                /* Check whether we are storing R0 in it */
                inst = *(PUSHORT)ptr;
                if (inst == 0x6008) // STR R0, [R1] (0110.0.<imm5>.<R1>.<R0>)
                {
                    /* OK, the candidate label will contain the address &KeLoaderBlock */
                    KeLoaderBlockPtr = (ULONG_PTR)*label;
                    break;
                }
            }
            ptr += 2; // Thumb-2 instructions are 2 or 4 bytes long.
        }
//#elif defined(_M_ARM64)
#else
    #error Unknown architecture
#endif

KdpDbgPrint("    KeLoaderBlockPtr: 0x%p\n", (PVOID*)KeLoaderBlockPtr);
        _SEH2_TRY
        {
            if (KeLoaderBlockPtr)
            {
                if (MmIsAddressValid((PVOID*)KeLoaderBlockPtr))
                    RealKeLoaderBlock = *(PVOID*)KeLoaderBlockPtr;
                else
KdpDbgPrint("  ** BUGGY KeLoaderBlockPtr: 0x%p **\n", KeLoaderBlockPtr);
                if (RealKeLoaderBlock && !MmIsAddressValid(RealKeLoaderBlock))
                {
KdpDbgPrint("  ** BUGGY RealKeLoaderBlock: 0x%p **\n", RealKeLoaderBlock);
                    RealKeLoaderBlock = NULL;
                }
            }
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
KdpDbgPrint("  ** BUGGY KeLoaderBlockPtr: 0x%p **\n", KeLoaderBlockPtr);
            RealKeLoaderBlock = NULL;
        }
        _SEH2_END;
    }
KdpDbgPrint("    RealKeLoaderBlock: 0x%p\n\n", RealKeLoaderBlock);
    return (PLOADER_PARAMETER_BLOCK)RealKeLoaderBlock;
}


VOID
__init_KeLoaderBlock_Support(
    _In_ INT Phase)
{
#if defined(_M_IX86)
    PCSTR Arch = "x86";
#elif defined(_M_AMD64)
    PCSTR Arch = "x64";
#elif defined(_M_ARM)
    PCSTR Arch = "ARM";
#elif defined(_M_ARM64)
    PCSTR Arch = "ARM64";
#else
    #error Unknown architecture
#endif
    (void)PsGetVersion(&MajorVersion, &MinorVersion, &BuildNumber, NULL);
    KdpDbgPrint("%s() for NT %lu.%lu.%lu %s\n",
                __FUNCTION__, MajorVersion, MinorVersion, BuildNumber, Arch);

    RealKeLoaderBlock = KeLoaderBlock;
    if (!RealKeLoaderBlock)
        KdpDbgPrint("KeLoaderBlock not initialized by NT kernel, we will determine it...\n");

    ///////
    //if (Phase < 0)
    //    return;
    ///////
#if DBG
    if ((Phase >= 0) && !KD_DEBUGGER_NOT_PRESENT)
        __debugbreak();
#endif

    RealKeLoaderBlock = FindKeLoaderBlockViaKPCR(Phase);
    //if (!RealKeLoaderBlock) // TODO: Reenable once code works
        RealKeLoaderBlock = FindKeLoaderBlockViaKiSystemStartup(Phase);
    KdpDbgPrint("%s(): RealKeLoaderBlock: 0x%p\n\n", __FUNCTION__, RealKeLoaderBlock);
}

/* EOF */
