#ifdef _WIN32
#include <string.h>
#include <windows.h>

#include "imports.h"
#include "layout.h"
#include "log.h"
#include "veh.h"

static LONG CALLBACK handler(EXCEPTION_POINTERS *ep)
{
    EXCEPTION_RECORD *er = ep->ExceptionRecord;
    CONTEXT *cx = ep->ContextRecord;
    if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || er->NumberParameters < 2)
        return EXCEPTION_CONTINUE_SEARCH;
    uint32_t eip = cx->Eip, fault = (uint32_t)er->ExceptionInformation[1], to;
    int fetch = (uint32_t)(uintptr_t)er->ExceptionAddress == eip && fault == eip;

    if (fetch && fault_redirect(eip, &to)) {
        cx->Eip = to;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (fastfive_dump_is_writer())
        return EXCEPTION_CONTINUE_SEARCH;
    static volatile LONG in_handler;
    LONG me = (LONG)GetCurrentThreadId();
    if (in_handler == me)
        return EXCEPTION_CONTINUE_SEARCH;
    const char *missing = imports_guard_name(fault);
    if (missing) {
        fastfive_log("\n[MISSING DATA] game touched unimplemented data import %s at eip 0x%08x\n", missing, eip);
        fastfive_dump_note(ep);
        fastfive_fatal(4, "The game used data this port does not have yet: %s.", missing);
    }
    if (InterlockedCompareExchange(&in_handler, me, 0) != 0)
        Sleep(INFINITE);
    int access = er->ExceptionInformation[0] == 8 ? FASTFIVE_ACCESS_EXEC : er->ExceptionInformation[0] ? FASTFIVE_ACCESS_WRITE
                                                                                               : FASTFIVE_ACCESS_READ;
    fastfive_regs r = {eip, cx->Eax, cx->Ecx, cx->Edx, cx->Ebx, cx->Esi, cx->Edi, cx->Ebp, cx->Esp};
    fault_report(&r, access, fault);
    if (fault_stop_note()) {
        fastfive_dump_note(ep);
        fastfive_fatal(6, "The game crashed: a bad memory %s at 0x%08x, in %s.",
                 access == FASTFIVE_ACCESS_EXEC ? "jump" : fault_access_name(access), eip, fault_where(eip));
    }
    in_handler = 0;
    return EXCEPTION_CONTINUE_SEARCH;
}

static LONG CALLBACK last_chance(EXCEPTION_POINTERS *ep)
{
    uint32_t eip = (uint32_t)(uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    fastfive_log("\n[fault] unhandled exception 0x%08lx at eip 0x%08x in %s\n",
           ep->ExceptionRecord->ExceptionCode, eip, fault_where(eip));
    fastfive_dump_note(ep);
    fastfive_fatal(9, "The game crashed: exception 0x%08lx at 0x%08x, in %s.",
             ep->ExceptionRecord->ExceptionCode, eip, fault_where(eip));
}

int veh_install(uint32_t code_lo, uint32_t code_hi)
{
    fault_set_low_range(code_lo, code_hi);
    SetUnhandledExceptionFilter(last_chance);
    return AddVectoredExceptionHandler(1, handler) ? 0 : -1;
}
#endif
