#include "compat/bus/console.h"
#include "compat/psyq/_backend.h"
#include "compat/psyq/kernel.h"

#include <cstdint>

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void PsxBackend_KernelDmaComplete(int channel) {
    psx::ActiveConsole()->events.DmaComplete(channel);
}

void* DMACallback(int channel, void (*callback)()) {
    return psx::ActiveConsole()->events.DmaCallback(channel, callback);
}

void PsxBackend_KernelRaise(unsigned int desc, unsigned int spec) {
    psx::ActiveConsole()->events.Raise(desc, spec);
}

void PsxBackend_KernelPoll(void) {
    psx::ActiveConsole()->events.Poll();
}

void PsxBackend_KernelVBlank(void) {
    psx::ActiveConsole()->events.VBlank();
}

void PS1_EnterCriticalSection(void) {
    psx::ActiveConsole()->events.EnterCriticalSection();
}

void PS1_ExitCriticalSection(void) {
    psx::ActiveConsole()->events.ExitCriticalSection();
}

i32 OpenEvent(u32 desc, i32 spec, i32 mode, i32 (*func)()) {
    return psx::ActiveConsole()->events.OpenEvent(desc, static_cast<u32>(spec), mode, func);
}

i32 CloseEvent(i32 event) {
    return psx::ActiveConsole()->events.CloseEvent(event);
}

i32 EnableEvent(i32 event) {
    return psx::ActiveConsole()->events.EnableEvent(event);
}

i32 DisableEvent(i32 event) {
    return psx::ActiveConsole()->events.DisableEvent(event);
}

i32 TestEvent(i32 event) {
    return psx::ActiveConsole()->events.TestEvent(event);
}

i32 WaitEvent(i32 event) {
    return psx::ActiveConsole()->events.WaitEvent(event);
}

void PsyzWaitEvent(i32 event) {
    (void)WaitEvent(event);
}

void DeliverEvent(u32 ev1, i32 ev2) {
    psx::ActiveConsole()->events.DeliverEvent(ev1, static_cast<u32>(ev2));
}

i32 SetRCnt(i32 spec, u16 target, i32 mode) {
    return psx::ActiveConsole()->events.SetRCnt(spec, target, mode);
}

i32 ResetRCnt(i32 spec) {
    return psx::ActiveConsole()->events.ResetRCnt(spec);
}

iptr VSyncCallback(void (*f)()) {
    return psx::ActiveConsole()->events.VSyncCallback(f);
}

void* InterruptCallback(int irq, void (*cb)()) {
    return psx::ActiveConsole()->events.InterruptCallback(irq, cb);
}

int ResetCallback(void) {
    return psx::ActiveConsole()->events.ResetCallback();
}

int StopCallback(void) {
    return psx::ActiveConsole()->events.StopCallback();
}

int RestartCallback(void) {
    return psx::ActiveConsole()->events.RestartCallback();
}

int CheckCallback(void) {
    return psx::ActiveConsole()->events.CheckCallback();
}
}
// NOLINTEND(readability-identifier-naming)
