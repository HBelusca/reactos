/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 *              or MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Useful debug logging helpers.
 * COPYRIGHT:   Copyright 2025-2026 Hermès Bélusca-Maïto <hermes.belusca-maito@reactos.org>
 */

#pragma once

/* FUNCTIONS ******************************************************************/

#if DBG

#include <cportlib/cportlib.h>
#include <cportlib/uartinfo.h>

static CPPORT KdDebugComPort = {0};

#include <stdio.h>
ULONG KdpDbgPrint(const char *Format, ...)
{
    va_list ap;
    int Length, Len2;
    char* ptr;
    CHAR Buffer[512];

    va_start(ap, Format);
    Length = _vsnprintf(Buffer, sizeof(Buffer), Format, ap);
    va_end(ap);

    /* Check if we went past the buffer */
    if (Length == -1)
    {
        /* Terminate it if we went over-board */
        Buffer[sizeof(Buffer) - 1] = '\n';

        /* Put maximum */
        Length = sizeof(Buffer);
    }
    Len2 = Length;

    ptr = Buffer;
    while (Length--)
    {
        if (*ptr == '\n')
            CpPutByte(&KdDebugComPort, '\r');
        CpPutByte(&KdDebugComPort, *ptr++);
    }

    DbgPrint("%.*s", Len2, Buffer);
    return 0;
}

VOID KdpInitDebug(VOID)
{
    if (KdDebugComPort.Address == NULL)
    {
        /* Check if the port exist; skip the KD port */
        PUCHAR Address = UlongToPtr(BaseArray[2]);
        if (Address && CpDoesPortExist(Address))
            CpInitialize(&KdDebugComPort, Address, 115200);
    }
}

#else // !DBG

#define KdpDbgPrint(Format, ...) (0)
#define KdpInitDebug()

#endif // DBG

#define HOW_MUCH_PER_LINE   32
VOID
DbgDumpBuffer(
    _In_ const UCHAR* MemBuffer,
    _In_ ULONG Begin,
    _In_ ULONG Size,
    _In_ BOOLEAN ShowChars)
{
    ULONG x, y, Offset, LineSize;
    PCHAR ptr;
    const UCHAR* CurrMem;
    PVOID CurrentPage, PreviousPage = ((PVOID)-1);
    BOOLEAN IsPageValid = FALSE;
#ifdef _WIN64
    #define OFFSET_FMT_LEN  (16+1+2)
#else
    #define OFFSET_FMT_LEN  (8+2)
#endif
    CHAR Line[OFFSET_FMT_LEN + (3*HOW_MUCH_PER_LINE) + 1 + HOW_MUCH_PER_LINE + 2];

    if (Size == 0)
        return; /* We are done */

    /* Print the offsets line */
    ptr = Line;
    sprintf(ptr, "%*s", OFFSET_FMT_LEN, ""); // Indentation
    ptr += OFFSET_FMT_LEN;
    for (x = 0; x < HOW_MUCH_PER_LINE; x++)
    {
        sprintf(ptr, "%02X ", x);
        ptr += 3;
    }
    ptr[0] = '\n', ptr[1] = ANSI_NULL;
    KdpDbgPrint("%s", Line);

    /* Separator line */
    ptr = Line;
    sprintf(ptr, "%*s", OFFSET_FMT_LEN, ""); // Indentation
    ptr += OFFSET_FMT_LEN;
    RtlFillMemory(ptr, 3*HOW_MUCH_PER_LINE-1, '-');
    ptr += 3*HOW_MUCH_PER_LINE-1;
    ptr[0] = '\n', ptr[1] = ANSI_NULL;
    KdpDbgPrint("%s", Line);

    /* Dump the data */
    for (y = 0; y < 1 + (Size / HOW_MUCH_PER_LINE); y++)
    {
        LineSize = min(Size - (y * HOW_MUCH_PER_LINE), HOW_MUCH_PER_LINE);
        if (LineSize == 0)
            break; /* We are done */
        Offset = Begin + y * HOW_MUCH_PER_LINE;
        ptr = Line;
#ifdef _WIN64
        sprintf(ptr, "%08lx`%08lx: ",
                (ULONG)(((ULONG_PTR)MemBuffer + Offset) >> 32),
                (ULONG)(((ULONG_PTR)MemBuffer + Offset) & 0xFFFFFFFF));
#else
        sprintf(ptr, "%08lx: ", /**/(ULONG_PTR)MemBuffer +/**/ Offset);
#endif
        ptr += OFFSET_FMT_LEN;
        for (x = 0; x < LineSize; x++)
        {
            CurrMem = (PVOID)((ULONG_PTR)MemBuffer + Offset);
            CurrentPage = PAGE_ALIGN(CurrMem);
            if (CurrentPage != PreviousPage)
            {
                IsPageValid = MmIsAddressValid(CurrentPage);
                PreviousPage = CurrentPage;
            }

            if (IsPageValid)
            {
                sprintf(ptr, "%02x ", *CurrMem);
            }
            else
            {
                ptr[0] = ptr[1] = '?';
                ptr[2] = ' ';
            }
            ptr += 3;
            Offset++;
        }
        for (x = LineSize; x < HOW_MUCH_PER_LINE; x++)
        {
            ptr[0] = ptr[1] = ptr[2] = ' ', ptr += 3;
        }

        if (ShowChars)
        {
            ptr[0] = ' ', ptr += 1;
            Offset = Begin + y * HOW_MUCH_PER_LINE;
            for (x = 0; x < LineSize; x++)
            {
                CurrMem = (PVOID)((ULONG_PTR)MemBuffer + Offset);
                CurrentPage = PAGE_ALIGN(CurrMem);
                if (CurrentPage != PreviousPage)
                {
                    IsPageValid = MmIsAddressValid(CurrentPage);
                    PreviousPage = CurrentPage;
                }

                if (IsPageValid)
                {
                    UCHAR Char = *CurrMem;
                    ptr[0] = (isprint(Char) ? Char : '.');
                }
                else
                {
                    ptr[0] = '?';
                }
                ptr += 1;
                Offset++;
            }
            for (x = LineSize; x < HOW_MUCH_PER_LINE; x++)
            {
                ptr[0] = ' ', ptr += 1;
            }
        }
        ptr[0] = '\n', ptr[1] = ANSI_NULL;
        KdpDbgPrint("%s", Line);
    }
#undef OFFSET_FMT_LEN
}
#undef HOW_MUCH_PER_LINE

/* EOF */
