#pragma once

#ifdef __MINGW32__
#undef WIN32_LEAN_AND_MEAN /* for DEFINE_GUID macro */
#define _NO_OLDNAMES       /* avoid defining ssize_t */
#include <stdio.h>         /* for vsnprintf */
#undef fileno              /* we redefine this in vm_basic_defs.h */
#endif

#include <windows.h>
#include "util/u_debug.h"

#ifdef __cplusplus
extern "C" {
#endif


#define ST_DEBUG_OLD_TEX_OPS   (1 <<  0)
#define ST_DEBUG_TGSI          (1 <<  1)


#if MESA_DEBUG
extern unsigned st_debug;
#else
#define st_debug 0
#endif


#if MESA_DEBUG
void st_debug_parse(void);
#else
#define st_debug_parse() ((void)0)
#endif


void
DebugPrintf(const char *format, ...);


void
CheckHResult(HRESULT hr, const char *function, unsigned line);


#define CHECK_NTSTATUS(status) \
   CheckNTStatus(status, __func__, __LINE__)


#define CHECK_HRESULT(hr) \
   CheckHResult(hr, __func__, __LINE__)


void
AssertFail(const char *expr, const char *file, unsigned line, const char *function);


#ifndef NDEBUG
#define ASSERT(expr) ((expr) ? (void)0 : AssertFail(#expr, __FILE__, __LINE__, __func__))
#else
#define ASSERT(expr) do { } while (0 && (expr))
#endif


/* elish D1b-2a: DDI trace for processes let through the gate by the registry allow list (dwm.exe):
 * the first call of every entry point, and every "XXX" / "elishumd:" debug line, also go to
 * C:\elish\umdgate.log (capped), since DWM's OutputDebugString is not captured anywhere. */
extern int g_elish_trace;
void ElishTraceLine(const char *line);
int ElishTraceEntry(const char *func);   /* D1b-6z8: returns the histogram slot or -1 */
void ElishTraceStack(const char *tag);   /* D1b-2h: caller chain as module+offset */
LONG ElishKmdEscape(void *data, unsigned size);   /* D1b-3e: private escape to elishrgpu (NTSTATUS) */
void ElishInstallCrashLog(void);   /* D1b-3g: asserts/stderr/abort/exceptions -> umdgate.log */
double ElishNowMs(void);           /* D1b-3g: QPC milliseconds */
void ElishDumpDdiHistogram(unsigned frame);           /* D1b-3n */
void ElishResetDdiHistogram(void);
extern int g_elish_ddi_window;                         /* D1b-3n: >0 while the window of frames is logged */
bool ElishGpuBecameAlive(void);                         /* D1b-3i: Adapter.cpp */
bool ElishScreenIsSoft(struct pipe_screen *s);          /* D1b-3i: softpipe fallback screen */
extern struct pipe_resource *g_elish_last_rt0;   /* D1b-3h: last full-screen RT0 (holds a reference) */

/* elish D2b: on (the D2a/D2b bring-up reads them through crashwrap's OutputDebugString capture). */
#if 1
/* elish D1b-6z7 (2026-11-28): every DDI call used to vsnprintf + OutputDebugStringA its name (an exception
 * through the kernel per call when no debugger listens; dwm makes hundreds of calls per frame).  Now a
 * scope object: histogram as before, the name only goes to OutputDebugString while a debugger is
 * attached, and the outermost DDI call's time is summed (g_elish_ddi_ns / g_elish_ddi_calls). */
#ifdef __cplusplus
extern volatile LONG64 g_elish_ddi_ns, g_elish_ddi_calls;
struct ElishDdiScope {
   LARGE_INTEGER t0;
   bool outer;
   int slot;
   explicit ElishDdiScope(const char *func);
   ~ElishDdiScope();
};
#define LOG_ENTRYPOINT() ElishDdiScope _elish_ddi_scope(__func__)
int ElishDdiTopLine(char *buf, int size, unsigned frames);   /* D1b-6z8 */
void ElishWrapFlush(struct pipe_context *pipe);              /* D1b-6z8 */
#else
#define LOG_ENTRYPOINT() (ElishTraceEntry(__func__), (void)0)
#endif
#else
#define LOG_ENTRYPOINT() (void)0
#endif

#define LOG_UNSUPPORTED_ENTRYPOINT() DebugPrintf("%s XXX\n", __func__)

#define LOG_UNSUPPORTED(expr) \
   do { if (expr) DebugPrintf("%s:%d XXX %s\n", __func__, __LINE__, #expr); } while(0)


#ifdef __cplusplus
}
#endif

