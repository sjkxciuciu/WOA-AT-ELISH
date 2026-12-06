#include "Debug.h"
#include "pipe/p_context.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>


#if MESA_DEBUG

unsigned st_debug = 0;

static const
struct debug_named_value st_debug_flags[] = {
   {"oldtexops", ST_DEBUG_OLD_TEX_OPS, "oldtexops"},
   {"tgsi", ST_DEBUG_TGSI, "tgsi"},
   DEBUG_NAMED_VALUE_END
};
void
st_debug_parse(void)
{
   st_debug = debug_get_flags_option("ST_DEBUG", st_debug_flags, st_debug);
}

#endif


void
DebugPrintf(const char *format, ...)
{
    char buf[4096];

    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof buf, format, ap);
    va_end(ap);

    if (IsDebuggerPresent())   /* elish D1b-6z7: no kernel round trip when nobody listens */
       OutputDebugStringA(buf);

    if (g_elish_trace && (strstr(buf, "XXX") || strstr(buf, "elishumd:") || strstr(buf, "Assertion") ||
                          strstr(buf, ": 0x8")))
       ElishTraceLine(buf);
}


/* elish D1b-2a: see Debug.h.  Lines go to C:\elish\umdgate.log, at most 600 per process. */
int g_elish_trace = 0;
volatile LONG g_elish_ddi_count[512];      /* D1b-3n: calls per entry point since the last dump */
int g_elish_ddi_window = 0;
const char *g_elish_ddi_name[512];

/* D1b-3n: one line per present for a window of frames: "ddi frame N: Name=count ..." */
void
ElishDumpDdiHistogram(unsigned frame)
{
   char l[380];
   int n = _snprintf(l, sizeof l - 1, "ddi frame %u:", frame);
   for (int i = 0; i < 512 && n > 0 && n < 340; i++) {
      LONG c = InterlockedExchange(&g_elish_ddi_count[i], 0);
      if (c && g_elish_ddi_name[i])
         n += _snprintf(l + n, sizeof l - 1 - n, " %s=%ld", g_elish_ddi_name[i], c);
   }
   l[sizeof l - 1] = 0;
   ElishTraceLine(l);
}

void
ElishResetDdiHistogram(void)
{
   for (int i = 0; i < 512; i++)
      InterlockedExchange(&g_elish_ddi_count[i], 0);
}
struct pipe_resource *g_elish_last_rt0 = NULL;

void
ElishTraceLine(const char *line)
{
   static volatile LONG count;
   if (InterlockedIncrement(&count) > 3000)   /* D1b-3g: 600 -> 1500; D1b-3n: 3000 (thumbs + histogram) */
      return;
   /* host bed: ELISH_TRACE_FILE overrides the tablet path */
   static char path[MAX_PATH];
   if (!path[0] && !GetEnvironmentVariableA("ELISH_TRACE_FILE", path, sizeof path))
      strcpy(path, "C:\\elish\\umdgate.log");
   /* opened once and kept (append writes are atomic; data survives a process crash) */
   static HANDLE f = INVALID_HANDLE_VALUE;
   if (f == INVALID_HANDLE_VALUE) {
      HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
      if (h == INVALID_HANDLE_VALUE)
         return;
      /* DWM restarts in a loop when it fails: stop tracing once the file passes 4 MB */
      LARGE_INTEGER fs;
      if (GetFileSizeEx(h, &fs) && fs.QuadPart > 4 * 1024 * 1024) {
         CloseHandle(h);
         count = 1000;
         return;
      }
      if (InterlockedCompareExchangePointer((PVOID volatile *)&f, h, INVALID_HANDLE_VALUE) != INVALID_HANDLE_VALUE)
         CloseHandle(h);
   }
   char out[400];   /* D1b-3m: thumbnail rows are ~280 chars + prefix */
   SYSTEMTIME t;
   GetLocalTime(&t);
   int len = _snprintf(out, sizeof out - 3, "%02u:%02u:%02u.%03u pid %u %s", t.wHour, t.wMinute,
                       t.wSecond, t.wMilliseconds, (unsigned)GetCurrentProcessId(), line);
   if (len < 0 || len > (int)sizeof out - 3)
      len = (int)sizeof out - 3;
   while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r'))
      len--;
   out[len++] = '\r';
   out[len++] = '\n';
   DWORD wr = 0;
   WriteFile(f, out, (DWORD)len, &wr, NULL);
}

/* elish D1b-2h: the caller chain of an entry point, as module+offset per frame (mapped offline
 * with the Microsoft public symbols of d3d11.dll / dxgi.dll / dwmcore.dll).  At most 4 stacks
 * per process. */
void
ElishTraceStack(const char *tag)
{
   static volatile LONG stacks;
   if (!g_elish_trace || InterlockedIncrement(&stacks) > 4)
      return;
   void *frames[32];
   USHORT n = RtlCaptureStackBackTrace(1, 32, frames, NULL);
   char line[200];
   _snprintf(line, sizeof line - 1, "stack %s: %u frames", tag, (unsigned)n);
   line[sizeof line - 1] = '\0';
   ElishTraceLine(line);
   for (USHORT i = 0; i < n; i++) {
      HMODULE m = NULL;
      char name[MAX_PATH] = "?";
      if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             (LPCSTR)frames[i], &m) && m) {
         char full[MAX_PATH];
         if (GetModuleFileNameA(m, full, sizeof full)) {
            const char *b = strrchr(full, '\\');
            strncpy(name, b ? b + 1 : full, sizeof name - 1);
            name[sizeof name - 1] = '\0';
         }
      }
      _snprintf(line, sizeof line - 1, "  #%u %s+0x%llx", (unsigned)i, name,
                (unsigned long long)((uintptr_t)frames[i] - (uintptr_t)m));
      line[sizeof line - 1] = '\0';
      ElishTraceLine(line);
   }
}

/* elish D1b-3g: the first dwm.exe of a boot stalled ~20 s in its first CreateVertexShader and was
 * replaced (D1b-3f).  A CRT assert in a GUI process without a console shows an invisible message box
 * (DWM's desktop) = a hang until DWM's watchdog kills it.  For allow-listed processes without a
 * console: asserts go to stderr, stderr goes into umdgate.log, SIGABRT and fatal exceptions log a
 * stack before the process dies. */
#include <signal.h>
#include <io.h>
#include <fcntl.h>

static void
ElishStackLine(const char *tag, void **frames, USHORT n)
{
   char line[200];
   _snprintf(line, sizeof line - 1, "crash stack %s: %u frames", tag, (unsigned)n);
   line[sizeof line - 1] = '\0';
   ElishTraceLine(line);
   for (USHORT i = 0; i < n; i++) {
      HMODULE m = NULL;
      char name[MAX_PATH] = "?";
      if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             (LPCSTR)frames[i], &m) && m) {
         char full[MAX_PATH];
         if (GetModuleFileNameA(m, full, sizeof full)) {
            const char *b = strrchr(full, '\\');
            strncpy(name, b ? b + 1 : full, sizeof name - 1);
            name[sizeof name - 1] = '\0';
         }
      }
      _snprintf(line, sizeof line - 1, "  #%u %s+0x%llx", (unsigned)i, name,
                (unsigned long long)((uintptr_t)frames[i] - (uintptr_t)m));
      line[sizeof line - 1] = '\0';
      ElishTraceLine(line);
   }
}

static void __cdecl
ElishAbortHandler(int sig)
{
   void *frames[40];
   USHORT n = RtlCaptureStackBackTrace(0, 40, frames, NULL);
   fflush(stderr);
   ElishTraceLine("elishumd: SIGABRT (abort) in this process");
   ElishStackLine("abort", frames, n);
   signal(sig, SIG_DFL);
}

static LONG CALLBACK
ElishVectoredHandler(PEXCEPTION_POINTERS ep)
{
   static volatile LONG logged;
   DWORD code = ep->ExceptionRecord->ExceptionCode;
   if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
       code != EXCEPTION_BREAKPOINT && code != EXCEPTION_INT_DIVIDE_BY_ZERO &&
       code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_DATATYPE_MISALIGNMENT)
      return EXCEPTION_CONTINUE_SEARCH;
   if (InterlockedIncrement(&logged) > 3)
      return EXCEPTION_CONTINUE_SEARCH;
   char line[200];
   HMODULE m = NULL;
   char name[MAX_PATH] = "?";
   void *addr = ep->ExceptionRecord->ExceptionAddress;
   if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCSTR)addr, &m) && m) {
      char full[MAX_PATH];
      if (GetModuleFileNameA(m, full, sizeof full)) {
         const char *b = strrchr(full, '\\');
         strncpy(name, b ? b + 1 : full, sizeof name - 1);
         name[sizeof name - 1] = '\0';
      }
   }
   _snprintf(line, sizeof line - 1, "elishumd: exception 0x%08lx at %s+0x%llx (first chance, info %llx %llx)",
             (unsigned long)code, name, (unsigned long long)((uintptr_t)addr - (uintptr_t)m),
             (unsigned long long)(ep->ExceptionRecord->NumberParameters > 0 ? ep->ExceptionRecord->ExceptionInformation[0] : 0),
             (unsigned long long)(ep->ExceptionRecord->NumberParameters > 1 ? ep->ExceptionRecord->ExceptionInformation[1] : 0));
   line[sizeof line - 1] = '\0';
   ElishTraceLine(line);
   void *frames[40];
   USHORT n = RtlCaptureStackBackTrace(0, 40, frames, NULL);
   ElishStackLine("exception", frames, n);
   return EXCEPTION_CONTINUE_SEARCH;
}

double
ElishNowMs(void)
{
   static LARGE_INTEGER f;
   LARGE_INTEGER c;
   if (!f.QuadPart)
      QueryPerformanceFrequency(&f);
   QueryPerformanceCounter(&c);
   return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

void
ElishInstallCrashLog(void)
{
   static volatile LONG done;
   if (InterlockedExchange(&done, 1))
      return;
   signal(SIGABRT, ElishAbortHandler);
   AddVectoredExceptionHandler(0, ElishVectoredHandler);
   HANDLE se = GetStdHandle(STD_ERROR_HANDLE);
   if (se != NULL && se != INVALID_HANDLE_VALUE) {
      ElishTraceLine("elishumd: crash log installed (stderr kept, process has one)");
      return;
   }
   _set_error_mode(_OUT_TO_STDERR);
   char path[MAX_PATH];
   if (!GetEnvironmentVariableA("ELISH_TRACE_FILE", path, sizeof path))
      strcpy(path, "C:\\elish\\umdgate.log");
   HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   int fd = h != INVALID_HANDLE_VALUE ? _open_osfhandle((intptr_t)h, _O_APPEND | _O_WRONLY | _O_BINARY) : -1;
   if (fd >= 0 && _dup2(fd, 2) == 0) {
      setvbuf(stderr, NULL, _IONBF, 0);
      /* elish D1b-6c: turnip's el_trace writes to GetStdHandle(STD_ERROR_HANDLE), which dwm.exe
       * does not have (its import failures were invisible): give the process one as well */
      HANDLE eh = (HANDLE)_get_osfhandle(2);
      if (eh != NULL && eh != INVALID_HANDLE_VALUE)
         SetStdHandle(STD_ERROR_HANDLE, eh);
      ElishTraceLine("elishumd: crash log installed (asserts / stderr / turnip trace -> this log)");
   } else {
      ElishTraceLine("elishumd: crash log installed (stderr redirect failed)");
   }
}

volatile LONG64 g_elish_ddi_ns, g_elish_ddi_calls;   /* elish D1b-6z7 */
static volatile LONG64 g_elish_ddi_ns_by[512];        /* elish D1b-6z8: outermost time per entry point */
static thread_local int t_ddi_depth;
static double g_qpc_to_ns;

ElishDdiScope::ElishDdiScope(const char *func)
{
   slot = ElishTraceEntry(func);
   if (IsDebuggerPresent())
      DebugPrintf("%s\n", func);
   outer = t_ddi_depth++ == 0;
   if (outer)
      QueryPerformanceCounter(&t0);
}

ElishDdiScope::~ElishDdiScope()
{
   t_ddi_depth--;
   if (!outer)
      return;
   LARGE_INTEGER t1;
   QueryPerformanceCounter(&t1);
   if (g_qpc_to_ns == 0.0) {
      LARGE_INTEGER f;
      QueryPerformanceFrequency(&f);
      g_qpc_to_ns = 1e9 / (double)f.QuadPart;
   }
   const LONG64 dns = (LONG64)((double)(t1.QuadPart - t0.QuadPart) * g_qpc_to_ns);
   InterlockedAdd64(&g_elish_ddi_ns, dns);
   if (slot >= 0 && slot < 512)
      InterlockedAdd64(&g_elish_ddi_ns_by[slot], dns);   /* D1b-6z8 */
   InterlockedIncrement64(&g_elish_ddi_calls);
}
int
ElishTraceEntry(const char *func)
{
   /* first call of each entry point only (function names are distinct string literals) */
   static const char *seen[512];
   static volatile LONG nseen;
   if (!g_elish_trace)
      return -1;
   /* elish D1b-6t host bed: ELISH_DDI_ALL=1 logs EVERY entry (first 4000) - which DDI calls a DComp
    * BeginDraw / EndDraw / Commit really makes */
   {
      static int all = -1;
      static volatile LONG nall;
      if (all < 0) {
         char v[4];
         all = GetEnvironmentVariableA("ELISH_DDI_ALL", v, sizeof v) ? 1 : 0;
      }
      if (all && InterlockedIncrement(&nall) <= 4000) {
         char line[160];
         _snprintf(line, sizeof line - 1, "ddi* %s", func);
         line[sizeof line - 1] = '\0';
         ElishTraceLine(line);
      }
   }
   LONG n = nseen;
   for (LONG i = 0; i < n && i < 512; i++)
      if (seen[i] == func) {
         InterlockedIncrement(&g_elish_ddi_count[i]);   /* D1b-3n: per-frame DDI histogram */
         return (int)i;
      }
   LONG slot = InterlockedIncrement(&nseen) - 1;
   if (slot < 512) {
      seen[slot] = func;
      g_elish_ddi_name[slot] = func;
      InterlockedIncrement(&g_elish_ddi_count[slot]);
   }
   char line[160];
   _snprintf(line, sizeof line - 1, "ddi %s", func);
   line[sizeof line - 1] = '\0';
   ElishTraceLine(line);
   return slot < 512 ? (int)slot : -1;
}


/**
 * Produce a human readable message from HRESULT.
 *
 * @sa http://msdn.microsoft.com/en-us/library/ms679351(VS.85).aspx
 */
void
CheckHResult(HRESULT hr, const char *function, unsigned line)
{
   if (FAILED(hr)) {
      LPSTR lpMessageBuffer = NULL;

      FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                     FORMAT_MESSAGE_FROM_SYSTEM,
                     NULL,
                     hr,
                     MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                     (LPSTR)&lpMessageBuffer,
                     0,
                     NULL);

      DebugPrintf("%s: %u: 0x%08lX: %s", function, line, hr, lpMessageBuffer);

      LocalFree(lpMessageBuffer);
   }
}


void
AssertFail(const char *expr,
           const char *file,
           unsigned line,
           const char *function)
{
   DebugPrintf("%s:%u:%s: Assertion `%s' failed.\n", file, line, function, expr);
#if defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
   __asm("int3");
#elif defined(__GNUC__)
   /* elish D2a: ARM64 has no int3; __builtin_debugtrap emits brk #0xf000 (the Windows debug break). */
   __builtin_debugtrap();
#elif defined(_MSC_VER)
   __debugbreak();
#else
   DebugBreak();
#endif
}

/* elish D1b-6z8: the 8 entry points that took the most time since the last call, ms per frame. */
int
ElishDdiTopLine(char *buf, int size, unsigned frames)
{
   static LONG64 last[512];
   LONG64 d[512];
   for (int i = 0; i < 512; i++) {
      const LONG64 v = g_elish_ddi_ns_by[i];
      d[i] = v - last[i];
      last[i] = v;
   }
   int n = _snprintf(buf, size - 1, "elishumd: D1b-6z8: top ms/frame:");
   for (int k = 0; k < 8 && n > 0 && n < size - 48; k++) {
      int best = -1;
      for (int i = 0; i < 512; i++)
         if (d[i] > 0 && (best < 0 || d[i] > d[best]))
            best = i;
      if (best < 0)
         break;
      const char *name = g_elish_ddi_name[best] ? g_elish_ddi_name[best] : "?";
      n += _snprintf(buf + n, size - 1 - n, " %s=%.2f", name, (double)d[best] / 1e6 / (frames ? frames : 1));
      d[best] = 0;
   }
   buf[size - 1] = 0;
   return n;
}

/* elish D1b-6z8: time spent in pipe->flush (zink batch submit -> turnip -> KMD) */
volatile LONG64 g_elish_flush_ns, g_elish_flush_n;
static struct { struct pipe_context *pipe; void (*orig)(struct pipe_context *, struct pipe_fence_handle **, unsigned); } g_flush_tab[8];

static void
ElishTimedFlush(struct pipe_context *pipe, struct pipe_fence_handle **fence, unsigned flags)
{
   void (*orig)(struct pipe_context *, struct pipe_fence_handle **, unsigned) = NULL;
   for (int i = 0; i < 8; i++)
      if (g_flush_tab[i].pipe == pipe) {
         orig = g_flush_tab[i].orig;
         break;
      }
   if (!orig)
      return;
   LARGE_INTEGER t0, t1;
   QueryPerformanceCounter(&t0);
   orig(pipe, fence, flags);
   QueryPerformanceCounter(&t1);
   if (g_qpc_to_ns == 0.0) {
      LARGE_INTEGER f;
      QueryPerformanceFrequency(&f);
      g_qpc_to_ns = 1e9 / (double)f.QuadPart;
   }
   InterlockedAdd64(&g_elish_flush_ns, (LONG64)((double)(t1.QuadPart - t0.QuadPart) * g_qpc_to_ns));
   InterlockedIncrement64(&g_elish_flush_n);
}

void
ElishWrapFlush(struct pipe_context *pipe)
{
   if (!pipe || !pipe->flush || pipe->flush == ElishTimedFlush)
      return;
   for (int i = 0; i < 8; i++)   /* a new context at a destroyed one's address: replace its entry */
      if (g_flush_tab[i].pipe == pipe) {
         g_flush_tab[i].orig = pipe->flush;
         pipe->flush = ElishTimedFlush;
         return;
      }
   for (int i = 0; i < 8; i++)
      if (!g_flush_tab[i].pipe) {
         g_flush_tab[i].orig = pipe->flush;
         g_flush_tab[i].pipe = pipe;
         pipe->flush = ElishTimedFlush;
         return;
      }
}