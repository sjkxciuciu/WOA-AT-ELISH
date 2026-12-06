/**************************************************************************
 *
 * Copyright 2012-2021 VMware, Inc.
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
 * THE COPYRIGHT HOLDERS, AUTHORS AND/OR ITS SUPPLIERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
 * USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 **************************************************************************/

/*
 * Adpater.cpp --
 *    Driver entry point.
 */


#include "DriverIncludes.h"
#include "Device.h"
#include "State.h"

#include "Debug.h"

#include "util/u_memory.h"


EXTERN_C struct pipe_screen *
d3d10_create_screen(void);
EXTERN_C struct pipe_screen *
d3d10_create_screen_named(const char *driver);

/*
 * elish D1b-3i: CPU fallback while the Adreno is not running yet.  The KMD attaches the A650 about
 * 2 min after boot; until then every submission completes "software only" and DWM's frames stay
 * empty (D1b-3h).  For allow-listed processes OpenAdapter first runs a 4x4 clear on the zink screen
 * and reads it back; if the GPU did not really run it, the adapter gets a softpipe (CPU) screen.
 * The softpipe device's Present re-tests the GPU every few seconds and, once it works, reports
 * DEVICEREMOVED so DWM rebuilds its device - on zink this time.
 */
#include "pipe/p_context.h"
#include "util/u_inlines.h"
#include "util/box.h"
#include "util/os_time.h"
#include "util/u_pack_color.h"

extern "C" uint32_t zink_debug;   /* elish D1b-6y: zink_screen.c, to log that noreorder took */

static struct pipe_screen *volatile g_soft_screen;   /* never destroyed */
volatile LONG g_elish_gpu_alive;                      /* 1 once a probe rendered correctly */
static ULONGLONG g_last_probe_ms;

static bool
ElishProbeGpu(struct pipe_screen *screen)
{
   if (!screen)
      return false;
   struct pipe_context *pipe = screen->context_create(screen, NULL, 0);
   if (!pipe)
      return false;
   struct pipe_resource templ;
   memset(&templ, 0, sizeof templ);
   templ.target = PIPE_TEXTURE_2D;
   templ.format = PIPE_FORMAT_R8G8B8A8_UNORM;
   templ.width0 = 4;
   templ.height0 = 4;
   templ.depth0 = 1;
   templ.array_size = 1;
   templ.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW;
   struct pipe_resource *res = screen->resource_create(screen, &templ);
   bool ok = false;
   uint32_t got = 0;
   if (res) {
      union pipe_color_union c;
      memset(&c, 0, sizeof c);
      c.f[0] = 0x44 / 255.0f;   /* expect 0x11223344 (R=0x44 G=0x33 B=0x22 A=0x11) */
      c.f[1] = 0x33 / 255.0f;
      c.f[2] = 0x22 / 255.0f;
      c.f[3] = 0x11 / 255.0f;
      struct pipe_box box;
      u_box_2d(0, 0, 4, 4, &box);
      uint8_t texel[16];
      util_pack_color_union(templ.format, (union util_color *)texel, &c);
      pipe->clear_texture(pipe, res, 0, &box, texel);
      struct pipe_fence_handle *fence = NULL;
      pipe->flush(pipe, &fence, 0);
      if (fence) {
         screen->fence_finish(screen, pipe, fence, 2000ull * 1000 * 1000);
         screen->fence_reference(screen, &fence, NULL);
      }
      struct pipe_transfer *t = NULL;
      const uint32_t *map = (const uint32_t *)pipe->texture_map(pipe, res, 0, PIPE_MAP_READ, &box, &t);
      if (map) {
         got = map[0];
         ok = got == 0x11223344u;
         pipe->texture_unmap(pipe, t);
      }
      pipe_resource_reference(&res, NULL);
   }
   pipe->destroy(pipe);
   char l[120];
   _snprintf(l, sizeof l - 1, "elishumd: gpu probe %s (pixel 0x%08x)", ok ? "OK - GPU renders" : "FAILED", got);
   l[sizeof l - 1] = 0;
   ElishTraceLine(l);
   if (ok)
      InterlockedExchange(&g_elish_gpu_alive, 1);
   return ok;
}

static struct pipe_screen *
ElishSoftScreen(void)
{
   struct pipe_screen *s = g_soft_screen;
   if (!s) {
      s = d3d10_create_screen_named("softpipe");
      if (s && InterlockedCompareExchangePointer((PVOID volatile *)&g_soft_screen, s, NULL) != NULL) {
         s->destroy(s);
         s = g_soft_screen;
      }
   }
   return s;
}

/* Called from the softpipe device's Present: true once the Adreno renders (rate-limited). */
bool
ElishGpuBecameAlive(void)
{
   char fs[4];
   if (GetEnvironmentVariableA("ELISH_FORCE_SOFT", fs, sizeof fs))   /* host bed: stay on softpipe */
      return false;
   if (g_elish_gpu_alive)
      return true;
   ULONGLONG now = GetTickCount64();
   if (now - g_last_probe_ms < 5000)   /* D1b-3j: 3 s -> 5 s (each probe makes a zink context) */
      return false;
   g_last_probe_ms = now;
   /* borrow the kept zink screen (CloseAdapter / OpenAdapter hand it over atomically) */
   extern struct pipe_screen *volatile g_kept_screen;
   struct pipe_screen *z = (struct pipe_screen *)InterlockedExchangePointer((PVOID volatile *)&g_kept_screen, NULL);
   if (!z)
      return false;
   bool ok = ElishProbeGpu(z);
   if (InterlockedCompareExchangePointer((PVOID volatile *)&g_kept_screen, z, NULL) != NULL) {
      /* someone parked another zink screen meanwhile: keep theirs, ours is leaked on purpose
       * (destroying zink inside dwm.exe aborts, D1b-3d) */
   }
   return ok;
}

bool
ElishScreenIsSoft(struct pipe_screen *s)
{
   return s && s == g_soft_screen;
}

/* elish D1b-4g: D1b-4f froze for good: dwm.exe on softpipe stopped (no crash, no more Presents)
 * 4 s after its start, so the handover check in Present never ran again even though the Adreno
 * came up 40 s later.  A watchdog thread in dwm.exe now probes the GPU every 5 s on its own and
 * ends the process once it renders - winlogon restarts dwm.exe and the new one gets zink -
 * whatever the CPU-rendered device is doing (hung, looping, crashed thread). */
static volatile LONG g_watchdog_started;

static DWORD WINAPI
ElishSoftWatchdog(LPVOID)
{
   ULONGLONG t0 = GetTickCount64();
   ElishTraceLine("elishumd: watchdog: dwm.exe runs on the CPU renderer - checking the GPU every 5 s");
   for (unsigned n = 1;; n++) {
      Sleep(5000);
      if (ElishGpuBecameAlive()) {
         char l[128];
         _snprintf(l, sizeof l - 1, "elishumd: watchdog: GPU is up after %u s - ending this dwm.exe "
                   "so winlogon restarts it on the Adreno", (unsigned)((GetTickCount64() - t0) / 1000));
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
         TerminateProcess(GetCurrentProcess(), 0xE15D0002u);
      }
      if (n % 12 == 0) {
         char l[96];
         _snprintf(l, sizeof l - 1, "elishumd: watchdog: GPU still down after %u s",
                   (unsigned)((GetTickCount64() - t0) / 1000));
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }
   return 0;
}

static void
ElishStartSoftWatchdog(void)
{
   char fs[4];
   if (GetEnvironmentVariableA("ELISH_FORCE_SOFT", fs, sizeof fs))   /* host bed */
      return;
   char exe[MAX_PATH] = "";
   GetModuleFileNameA(NULL, exe, sizeof exe);
   const char *base = strrchr(exe, '\\');
   base = base ? base + 1 : exe;
   if (_stricmp(base, "dwm.exe") != 0)
      return;
   if (InterlockedCompareExchange(&g_watchdog_started, 1, 0) != 0)
      return;
   /* keep this module loaded for the thread's lifetime even if d3d11 unloads the UMD */
   HMODULE self = NULL;
   GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                      (LPCSTR)&ElishSoftWatchdog, &self);
   HANDLE h = CreateThread(NULL, 0, ElishSoftWatchdog, NULL, 0, NULL);
   if (h)
      CloseHandle(h);
   else
      ElishTraceLine("elishumd: watchdog: CreateThread failed");
}


static HRESULT APIENTRY CloseAdapter(D3D10DDI_HADAPTER hAdapter);

/*
 * elish D1b: one line into the elishrgpu KMD log (elish-gpu-kmd.log) through a driver-private
 * D3DKMTEscape (struct elish_escape_log in the KMD's elish_abi.h).  For processes that cannot
 * write files - which system processes (dwm.exe, LogonUI) try this adapter is what decides the
 * display takeover.  The thunks come from gdi32.dll: this module also exports the host-bed
 * D3DKMT* emulation (D3DKMT.cpp), which a direct call would reach instead.  Never fails loudly.
 */
#define ELISH_ESCAPE_LOG_MAGIC 0x474c5345u      /* "ESLG" */
struct elish_escape_log {
   unsigned int magic;
   unsigned int pid;
   char text[120];
};

typedef NTSTATUS (APIENTRY *PFN_ELISH_ENUM2)(D3DKMT_ENUMADAPTERS2 *);
typedef NTSTATUS (APIENTRY *PFN_ELISH_QAI)(const D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS (APIENTRY *PFN_ELISH_ESCAPE)(const D3DKMT_ESCAPE *);
typedef NTSTATUS (APIENTRY *PFN_ELISH_CLOSE)(const D3DKMT_CLOSEADAPTER *);

static void
ElishKmdLog(const char *fmt, ...)
{
   struct elish_escape_log msg;
   va_list ap;
   memset(&msg, 0, sizeof msg);
   msg.magic = ELISH_ESCAPE_LOG_MAGIC;
   msg.pid = GetCurrentProcessId();
   va_start(ap, fmt);
   _vsnprintf(msg.text, sizeof msg.text - 1, fmt, ap);
   va_end(ap);

   /* D1b-0 run: not one escape reached the KMD (not even sysd3d11test's "accepted").  Every
    * step now reports its status as an "elishumd:" debug line (crashwrap shows those for
    * sysd3d11test), and the line also goes to C:\elish\umdgate.log, which LogonUI (SYSTEM)
    * and dwm.exe (DWM-n, Authenticated Users) can append to without the KMD. */
   {
      HANDLE f = CreateFileA("C:\\elish\\umdgate.log", FILE_APPEND_DATA,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, NULL);
      if (f != INVALID_HANDLE_VALUE) {
         char line[200];
         SYSTEMTIME t;
         GetLocalTime(&t);
         int len = _snprintf(line, sizeof line - 1, "%02u:%02u:%02u.%03u pid %u %s\r\n",
                             t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                             (unsigned)msg.pid, msg.text);
         if (len < 0 || len > (int)sizeof line - 1)
            len = (int)strlen(line);
         DWORD wr = 0;
         WriteFile(f, line, (DWORD)len, &wr, NULL);
         CloseHandle(f);
      } else {
         DebugPrintf("elishumd: kmdlog: umdgate.log open failed (%lu)\n", GetLastError());
      }
   }

   HMODULE g = GetModuleHandleA("gdi32.dll");
   if (!g)
      g = LoadLibraryA("gdi32.dll");
   if (!g) {
      DebugPrintf("elishumd: kmdlog: no gdi32 (%lu)\n", GetLastError());
      return;
   }
   PFN_ELISH_ENUM2 enum2 = (PFN_ELISH_ENUM2)GetProcAddress(g, "D3DKMTEnumAdapters2");
   PFN_ELISH_QAI qai = (PFN_ELISH_QAI)GetProcAddress(g, "D3DKMTQueryAdapterInfo");
   PFN_ELISH_ESCAPE esc = (PFN_ELISH_ESCAPE)GetProcAddress(g, "D3DKMTEscape");
   PFN_ELISH_CLOSE close = (PFN_ELISH_CLOSE)GetProcAddress(g, "D3DKMTCloseAdapter");
   if (!enum2 || !qai || !esc || !close) {
      DebugPrintf("elishumd: kmdlog: thunks %p %p %p %p\n", (void *)enum2, (void *)qai,
                  (void *)esc, (void *)close);
      return;
   }
   D3DKMT_ENUMADAPTERS2 e;
   memset(&e, 0, sizeof e);
   NTSTATUS st = enum2(&e);
   /* The count call returns the adapter slot count, not just live adapters (34 on the host PC):
    * the old "> 16 -> give up" check is why the D1b-0 run never reached the KMD. */
   if (st != 0 || e.NumAdapters == 0 || e.NumAdapters > 1024) {
      DebugPrintf("elishumd: kmdlog: EnumAdapters2(count) = 0x%08lx, %lu adapters\n",
                  (unsigned long)st, (unsigned long)e.NumAdapters);
      return;
   }
   ULONG cap = e.NumAdapters;
   D3DKMT_ADAPTERINFO *infos = (D3DKMT_ADAPTERINFO *)calloc(cap, sizeof *infos);
   if (!infos)
      return;
   e.pAdapters = infos;
   st = enum2(&e);
   if (st != 0) {
      DebugPrintf("elishumd: kmdlog: EnumAdapters2 = 0x%08lx (cap %lu)\n", (unsigned long)st,
                  (unsigned long)cap);
      free(infos);
      return;
   }
   for (ULONG i = 0; i < e.NumAdapters && i < cap; i++) {
      unsigned int priv[16];
      memset(priv, 0, sizeof priv);
      D3DKMT_QUERYADAPTERINFO q;
      memset(&q, 0, sizeof q);
      q.hAdapter = infos[i].hAdapter;
      q.Type = KMTQAITYPE_UMDRIVERPRIVATE;
      q.pPrivateDriverData = priv;
      q.PrivateDriverDataSize = sizeof priv;
      NTSTATUS qs = qai(&q);
      NTSTATUS es = (NTSTATUS)0xFFFFFFFF;
      if (qs == 0 && priv[0] == 0x454c4750u) {   /* 'ELGP' */
         D3DKMT_ESCAPE x;
         memset(&x, 0, sizeof x);
         x.hAdapter = infos[i].hAdapter;
         x.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
         x.pPrivateDriverData = &msg;
         x.PrivateDriverDataSize = sizeof msg;
         es = esc(&x);
      }
      DebugPrintf("elishumd: kmdlog: adapter %lu luid %08lx:%08lx qai 0x%08lx priv0 0x%08x escape 0x%08lx\n",
                  (unsigned long)i, (unsigned long)infos[i].AdapterLuid.HighPart,
                  (unsigned long)infos[i].AdapterLuid.LowPart, (unsigned long)qs, priv[0],
                  (unsigned long)es);
      D3DKMT_CLOSEADAPTER c;
      c.hAdapter = infos[i].hAdapter;
      (void)close(&c);
   }
   free(infos);
}

/*
 * elish D1b-3c: watch dwm.exe's own D3D11CreateDevice.
 *
 * The D1b-3b boot probes showed every DWM-style create (flags 0xa9 / 0x10a9, FL 12_1..9_1) works on the
 * tablet, yet dwm.exe only ever opens elishumd once (dxgi CheckInterfaceSupport(ID3D10Device1) inside
 * dwmcore CD3DDevice::GetMaxFeatureLevel) and never for the real device.  The first time dwm.exe opens
 * us, the D3D11CreateDevice import of dwmcore.dll is redirected to a logger that writes the arguments,
 * the result and the feature level to umdgate.log and returns the original result unchanged.  The
 * module pins itself so the patched import never points into an unloaded DLL.
 */
typedef HRESULT (WINAPI *PFN_ELISH_D3D11CREATEDEVICE)(void *, int, HMODULE, UINT, const UINT *, UINT, UINT,
                                                      void **, UINT *, void **);
static PFN_ELISH_D3D11CREATEDEVICE g_real_d3d11createdevice;

static HRESULT WINAPI
ElishHookD3D11CreateDevice(void *adapter, int type, HMODULE sw, UINT flags, const UINT *fls, UINT nfl, UINT sdk,
                           void **dev, UINT *fl, void **ctx)
{
   char line[200];
   _snprintf(line, sizeof line - 1, "dwm D3D11CreateDevice(adapter %p, type %d, flags 0x%x, %u FLs first 0x%x, sdk %u, "
             "out %d%d%d)", adapter, type, flags, nfl, (fls && nfl) ? fls[0] : 0, sdk, dev != NULL, fl != NULL,
             ctx != NULL);
   line[sizeof line - 1] = '\0';
   ElishTraceLine(line);
   HRESULT hr = g_real_d3d11createdevice(adapter, type, sw, flags, fls, nfl, sdk, dev, fl, ctx);
   _snprintf(line, sizeof line - 1, "dwm D3D11CreateDevice = 0x%08lx, feature level 0x%x, device %p",
             (unsigned long)hr, fl ? *fl : 0, dev ? *dev : NULL);
   line[sizeof line - 1] = '\0';
   ElishTraceLine(line);
   return hr;
}

static void
ElishHookDwmCore(const char *modname)
{
   static volatile LONG done;
   if (InterlockedExchange(&done, 1))
      return;
   HMODULE self = NULL;
   GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                      (LPCSTR)&ElishHookD3D11CreateDevice, &self);
   HMODULE m = GetModuleHandleA(modname);   /* NULL = the exe (host-bed test of the hook) */
   if (!m) {
      ElishTraceLine("dwm hook: dwmcore.dll not loaded");
      return;
   }
   BYTE *base = (BYTE *)m;
   IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
   IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
   IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
   if (!dir->VirtualAddress) {
      ElishTraceLine("dwm hook: no import directory");
      return;
   }
   for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); d->Name; d++) {
      if (_stricmp((const char *)(base + d->Name), "d3d11.dll") != 0)
         continue;
      IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
      IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
      for (; names->u1.AddressOfData; names++, iat++) {
         if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
            continue;
         IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
         if (strcmp((const char *)ibn->Name, "D3D11CreateDevice") != 0)
            continue;
         DWORD old;
         if (!VirtualProtect(&iat->u1.Function, sizeof iat->u1.Function, PAGE_READWRITE, &old)) {
            ElishTraceLine("dwm hook: VirtualProtect failed");
            return;
         }
         g_real_d3d11createdevice = (PFN_ELISH_D3D11CREATEDEVICE)iat->u1.Function;
         InterlockedExchangePointer((PVOID volatile *)&iat->u1.Function, (PVOID)&ElishHookD3D11CreateDevice);
         VirtualProtect(&iat->u1.Function, sizeof iat->u1.Function, old, &old);
         FlushInstructionCache(GetCurrentProcess(), NULL, 0);
         char line[120];
         _snprintf(line, sizeof line - 1, "dwm hook: dwmcore D3D11CreateDevice import redirected (real %p)",
                   (void *)g_real_d3d11createdevice);
         line[sizeof line - 1] = '\0';
         ElishTraceLine(line);
         return;
      }
   }
   ElishTraceLine("dwm hook: D3D11CreateDevice import not found");
}

/* elish D1b-3e: driver-private escape to elishrgpu with a cached adapter handle (opened once, kept for
 * the process lifetime; Present calls this every frame). */
NTSTATUS
ElishKmdEscape(void *data, unsigned size)
{
   static D3DKMT_HANDLE hAdapter;
   static PFN_ELISH_ESCAPE esc;
   if (!hAdapter) {
      HMODULE g = GetModuleHandleA("gdi32.dll");
      if (!g)
         g = LoadLibraryA("gdi32.dll");
      if (!g)
         return (NTSTATUS)0xC0000001;
      PFN_ELISH_ENUM2 enum2 = (PFN_ELISH_ENUM2)GetProcAddress(g, "D3DKMTEnumAdapters2");
      PFN_ELISH_QAI qai = (PFN_ELISH_QAI)GetProcAddress(g, "D3DKMTQueryAdapterInfo");
      PFN_ELISH_CLOSE close = (PFN_ELISH_CLOSE)GetProcAddress(g, "D3DKMTCloseAdapter");
      esc = (PFN_ELISH_ESCAPE)GetProcAddress(g, "D3DKMTEscape");
      if (!enum2 || !qai || !close || !esc)
         return (NTSTATUS)0xC0000001;
      D3DKMT_ENUMADAPTERS2 e;
      memset(&e, 0, sizeof e);
      if (enum2(&e) != 0 || e.NumAdapters == 0 || e.NumAdapters > 1024)
         return (NTSTATUS)0xC0000001;
      ULONG cap = e.NumAdapters;
      D3DKMT_ADAPTERINFO *infos = (D3DKMT_ADAPTERINFO *)calloc(cap, sizeof *infos);
      if (!infos)
         return (NTSTATUS)0xC0000017;
      e.pAdapters = infos;
      if (enum2(&e) == 0) {
         for (ULONG i = 0; i < e.NumAdapters && i < cap; i++) {
            unsigned int priv[16];
            memset(priv, 0, sizeof priv);
            D3DKMT_QUERYADAPTERINFO q;
            memset(&q, 0, sizeof q);
            q.hAdapter = infos[i].hAdapter;
            q.Type = KMTQAITYPE_UMDRIVERPRIVATE;
            q.pPrivateDriverData = priv;
            q.PrivateDriverDataSize = sizeof priv;
            if (!hAdapter && qai(&q) == 0 && priv[0] == 0x454c4750u) {   /* 'ELGP' - keep this one open */
               hAdapter = infos[i].hAdapter;
               continue;
            }
            D3DKMT_CLOSEADAPTER c;
            c.hAdapter = infos[i].hAdapter;
            (void)close(&c);
         }
      }
      free(infos);
      if (!hAdapter)
         return (NTSTATUS)0xC0000225;
   }
   D3DKMT_ESCAPE x;
   memset(&x, 0, sizeof x);
   x.hAdapter = hAdapter;
   x.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
   x.pPrivateDriverData = data;
   x.PrivateDriverDataSize = size;
   return esc(&x);
}

static unsigned long numAdapters = 0;
struct pipe_screen *volatile g_kept_screen;   /* elish D1b-3d (D1b-3i: also borrowed by the GPU probe) */
#if 0
static unsigned long memdbg_no = 0;
#endif

/*
 * ----------------------------------------------------------------------
 *
 * OpenAdapterCommon --
 *
 *    Common code for OpenAdapter10 and OpenAdapter10_2
 *
 * ----------------------------------------------------------------------
 */


static HRESULT
OpenAdapterCommon(__inout D3D10DDIARG_OPENADAPTER *pOpenData)   // IN
{
#if 0
   if (numAdapters == 0) {
      memdbg_no = debug_memory_begin();
   }
#endif
   /* elish D2c: opt-in gate.  System processes enumerate every adapter and LogonUI picked this
    * one in the D2b run, crashed in the UMD and the desktop never came up.  Until the UMD is
    * solid, only processes that set ELISH_UMD=1 get a device; everyone else fails here at once
    * (no zink / Vulkan work), which the runtime reports like the D2a "unsupported" case and
    * LogonUI/DWM fall back to WARP. */
   {
      char gate[8] = "";
      DWORD n = GetEnvironmentVariableA("ELISH_UMD", gate, sizeof gate);
      char exe[MAX_PATH] = "";
      GetModuleFileNameA(NULL, exe, sizeof exe);
      const char *base = strrchr(exe, '\\');
      base = base ? base + 1 : exe;
      /* D1b-2a: registry allow list (elishrgpu\Parameters\UmdAllow, REG_SZ "dwm.exe;other.exe"),
       * written by the install job only with the D1B-UMD-ALLOW marker.  Allowed processes get a
       * device and the DDI trace into umdgate.log. */
      bool allowed = false;
      {
         typedef LONG (WINAPI *PFN_REGGETVALUEA)(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD);
         HMODULE adv = LoadLibraryA("advapi32.dll");
         PFN_REGGETVALUEA rgv = adv ? (PFN_REGGETVALUEA)GetProcAddress(adv, "RegGetValueA") : NULL;
         char list[256] = "";
         DWORD sz = sizeof list - 1;
         if (rgv && rgv(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services\\elishrgpu\\Parameters",
                        "UmdAllow", 0x00000002 /* RRF_RT_REG_SZ */, NULL, list, &sz) == 0) {
            list[sizeof list - 1] = '\0';
            size_t bl = strlen(base);
            for (char *p = list; *p;) {
               char *e = strchr(p, ';');
               size_t l = e ? (size_t)(e - p) : strlen(p);
               if (l == bl && _strnicmp(p, base, l) == 0)
                  allowed = true;
               if (!e)
                  break;
               p = e + 1;
            }
         }
      }
      /* elish S1 (2026-11-29): games.  This x64 build is reached through the ARM64X elishumd.dll
       * forwarder only by x64 programs running under emulation on the tablet; those are allowed without a
       * list entry (ordinary system processes are native ARM64 and keep using the allow list).
       * UmdAllow containing "-x64" turns this off. */
#if defined(__x86_64__) || defined(_M_X64)
      if (!allowed) {
         typedef BOOL (WINAPI *PFN_ISWOW64PROCESS2)(HANDLE, USHORT *, USHORT *);
         HMODULE k32 = GetModuleHandleA("kernel32.dll");
         PFN_ISWOW64PROCESS2 iw2 = k32 ? (PFN_ISWOW64PROCESS2)(void *)GetProcAddress(k32, "IsWow64Process2") : NULL;
         USHORT pm = 0, nm = 0;
         bool off = false;
         {
            typedef LONG (WINAPI *PFN_REGGETVALUEA)(HKEY, LPCSTR, LPCSTR, DWORD, LPDWORD, PVOID, LPDWORD);
            HMODULE adv = LoadLibraryA("advapi32.dll");
            PFN_REGGETVALUEA rgv = adv ? (PFN_REGGETVALUEA)GetProcAddress(adv, "RegGetValueA") : NULL;
            char list[256] = "";
            DWORD sz = sizeof list - 1;
            if (rgv && rgv(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services\\elishrgpu\\Parameters",
                           "UmdAllow", 0x00000002, NULL, list, &sz) == 0)
               off = strstr(list, "-x64") != NULL;
         }
         if (iw2 && iw2(GetCurrentProcess(), &pm, &nm) && nm == 0xAA64 /* IMAGE_FILE_MACHINE_ARM64 */ && !off) {
            allowed = true;
            ElishKmdLog("umd gate: S1 x64 program under emulation %s - allowed", base);
         }
      }
#endif
      char tr[4];
      if (GetEnvironmentVariableA("ELISH_TRACE", tr, sizeof tr))   /* host bed: trace without the registry */
         g_elish_trace = 1;
      if (GetEnvironmentVariableA("ELISH_HOOKTEST", tr, sizeof tr))   /* host bed: the D1b-3c hook on the exe */
         ElishHookDwmCore(NULL);
      if (allowed) {
         g_elish_trace = 1;
         ElishInstallCrashLog();   /* D1b-3g */
         ElishKmdLog("umd gate: ALLOWED by registry %s (interface 0x%08x)", base,
                     (unsigned)pOpenData->Interface);
         if (_stricmp(base, "dwm.exe") == 0)
            ElishHookDwmCore("dwmcore.dll");   /* D1b-3c */
      } else if (n == 0 || gate[0] != '1') {
         DebugPrintf("elishumd: OpenAdapter refused for %s (ELISH_UMD not set)\n", exe);
         ElishKmdLog("umd gate: REFUSED %s (interface 0x%08x)", base,
                     (unsigned)pOpenData->Interface);   /* D1b: who wants this adapter */
         return E_FAIL;
      }
      DebugPrintf("elishumd: OpenAdapter accepted for %s\n", exe);
      ElishKmdLog("umd gate: accepted %s (interface 0x%08x)", base, (unsigned)pOpenData->Interface);
      ElishTraceStack("OpenAdapter");   /* D1b-2h: who opens us inside dwm.exe */
   }

   ++numAdapters;

   Adapter *pAdaptor = (Adapter *)calloc(sizeof *pAdaptor, 1);
   if (!pAdaptor) {
      --numAdapters;
      return E_OUTOFMEMORY;
   }

   /* elish D1b-3d: allow-listed (system) processes reuse one screen; see CloseAdapter */
   pAdaptor->screen = g_elish_trace ?
      (struct pipe_screen *)InterlockedExchangePointer((PVOID volatile *)&g_kept_screen, NULL) : NULL;
   if (pAdaptor->screen)
      DebugPrintf("elishumd: OpenAdapter reuses the kept screen %p\n", (void *)pAdaptor->screen);
   else {
      /* elish D1b-6h (A/B on the GPU drawing side): turnip's safest mode for the desktop - no GMEM
       * (sysmem rendering), no UBWC compression, full cache flush + wait after every draw.  If the
       * garbage goes away, the bug is in turnip's tiled rendering / UBWC / cache handling.  Set
       * before the first screen (turnip reads TU_DEBUG at instance creation); ELISH_NO_TUDEBUG=1 =
       * off; an existing TU_DEBUG wins. */
      if (g_elish_trace) {
         char tv[64];
         if (!GetEnvironmentVariableA("ELISH_NO_TUDEBUG", tv, sizeof tv) &&
             !GetEnvironmentVariableA("TU_DEBUG", tv, sizeof tv)) {
            /* elish D1b-6z3 (2026-11-28): syncdraw dropped (6z2's CPU-write sync fixed the garbage);
             * first step back to speed, the other flags go one at a time */
            SetEnvironmentVariableA("TU_DEBUG", "sysmem,noubwc,nolrz");
            _putenv_s("TU_DEBUG", "sysmem,noubwc,nolrz");
            DebugPrintf("elishumd: D1b-6z4: TU_DEBUG=sysmem,noubwc,nolrz\n");
         }
      }
      /* elish D1b-6y (2026-11-27): no zink command reordering, every process.  6u-6x: every frame a
       * burst recorded (a buffer read-back = sync + batch split after each draw) was clean, the garbage
       * (triangles with straight diagonal edges, stretched textures) only came in unrecorded frames ->
       * an ordering bug inside one batch; turnip already flushes + waits after every draw (syncdraw), so
       * the suspect is zink hoisting buffer uploads into the unordered cmdbuf ahead of earlier draws.
       * zink reads ZINK_DEBUG once, at screen creation, through GetEnvironmentVariableA.
       * ELISH_REORDER=1 = old behaviour; an existing ZINK_DEBUG wins. */
      {
         char zv[64];
         if (!GetEnvironmentVariableA("ELISH_REORDER", zv, sizeof zv) &&
             !GetEnvironmentVariableA("ZINK_DEBUG", zv, sizeof zv)) {
            SetEnvironmentVariableA("ZINK_DEBUG", "noreorder");
            _putenv_s("ZINK_DEBUG", "noreorder");
            ElishKmdLog("D1b-6y: ZINK_DEBUG=noreorder (%s)", g_elish_trace ? "trace process" : "app");
         } else {
            ElishKmdLog("D1b-6y: zink reordering left on (ELISH_REORDER or ZINK_DEBUG set)");
         }
      }
      pAdaptor->screen = d3d10_create_screen();
      ElishKmdLog("D1b-6y: zink_debug 0x%x (noreorder bit 0x40 %s)", (unsigned)zink_debug,
                  (zink_debug & 0x40) ? "SET" : "not set");
   }
   /* elish D1b-3i: allow-listed processes get the CPU renderer until the Adreno really renders.
    * ELISH_FORCE_SOFT=1 (host bed) forces the fallback. */
   if (g_elish_trace && pAdaptor->screen && !g_elish_gpu_alive) {
      char fs[4];
      bool force = GetEnvironmentVariableA("ELISH_FORCE_SOFT", fs, sizeof fs) != 0;
      if (force || !ElishProbeGpu(pAdaptor->screen)) {
         struct pipe_screen *soft = ElishSoftScreen();
         if (soft) {
            /* park the zink screen for the later probes / the next OpenAdapter */
            if (InterlockedCompareExchangePointer((PVOID volatile *)&g_kept_screen, pAdaptor->screen, NULL) != NULL)
               DebugPrintf("elishumd: zink screen %p left parked elsewhere (leaked)\n", (void *)pAdaptor->screen);
            DebugPrintf("elishumd: OpenAdapter uses the CPU renderer (softpipe %p) until the GPU runs\n",
                        (void *)soft);
            pAdaptor->screen = soft;
            ElishStartSoftWatchdog();   /* D1b-4g */
         }
      }
   }
   DebugPrintf("elishumd: OpenAdapter interface 0x%08x version 0x%08x, screen %p\n",
               pOpenData->Interface, pOpenData->Version, (void *)pAdaptor->screen);
   if (!pAdaptor->screen) {
      free(pAdaptor);
      --numAdapters;
      return E_OUTOFMEMORY;
   }

   pOpenData->hAdapter.pDrvPrivate = pAdaptor;

   pOpenData->pAdapterFuncs->pfnCalcPrivateDeviceSize = CalcPrivateDeviceSize;
   pOpenData->pAdapterFuncs->pfnCreateDevice = CreateDevice;
   pOpenData->pAdapterFuncs->pfnCloseAdapter = CloseAdapter;

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * OpenAdapter10 --
 *
 *    The OpenAdapter10 function creates a graphics adapter object
 *    that is referenced in subsequent calls.
 *
 * ----------------------------------------------------------------------
 */


EXTERN_C HRESULT APIENTRY
OpenAdapter10(__inout D3D10DDIARG_OPENADAPTER *pOpenData)   // IN
{
   LOG_ENTRYPOINT();

   /*
    * This is checked here and not on the common code because MSDN docs
    * state that it should be ignored on OpenAdapter10_2.
    */
   switch (pOpenData->Interface) {
   case D3D10_0_DDI_INTERFACE_VERSION:
   case D3D10_0_x_DDI_INTERFACE_VERSION:
   case D3D10_0_7_DDI_INTERFACE_VERSION:
#if SUPPORT_D3D10_1
   case D3D10_1_DDI_INTERFACE_VERSION:
   case D3D10_1_x_DDI_INTERFACE_VERSION:
   case D3D10_1_7_DDI_INTERFACE_VERSION:
#endif
#if SUPPORT_D3D11
   case D3D11_0_DDI_INTERFACE_VERSION:
   case D3D11_0_7_DDI_INTERFACE_VERSION:
   case D3D11_1_DDI_INTERFACE_VERSION:
   case D3DWDDM2_0_DDI_INTERFACE_VERSION:
#endif
      break;
   default:
      if (1) {   /* elish D2b */
         DebugPrintf("%s: unsupported interface version 0x%08x\n",
                     __func__, pOpenData->Interface);
      }
      return E_FAIL;
   }

   return OpenAdapterCommon(pOpenData);
}


static const UINT64
SupportedDDIInterfaceVersions[] = {
   D3D10_0_DDI_SUPPORTED,
   D3D10_0_x_DDI_SUPPORTED,
   D3D10_0_7_DDI_SUPPORTED,
#if SUPPORT_D3D10_1
   D3D10_1_DDI_SUPPORTED,
   D3D10_1_x_DDI_SUPPORTED,
   D3D10_1_7_DDI_SUPPORTED,
#endif
#if SUPPORT_D3D11
   D3D11_0_DDI_SUPPORTED,
   D3D11_0_7_DDI_SUPPORTED,
   D3D11_1_DDI_SUPPORTED,   /* elish D1b-2b: DWM closes adapters without an 11.1 entry */
   /* elish D1b-2c added D3DWDDM2_0_DDI_SUPPORTED here; D1b-2d found the real DWM requirement
    * (feature level 11_1, host probe) and takes it out again: the 2.0 table cannot be tested on
    * the host bed, the 11.1 one can.  The 2.0 code stays (FillDeviceFuncs2_0, DXGI 1.4). */
#endif
};


/*
 * ----------------------------------------------------------------------
 *
 * GetSupportedVersions --
 *
 *    Return a list of interface versions supported by the graphics
 *    adapter.
 *
 * ----------------------------------------------------------------------
 */

static HRESULT APIENTRY
GetSupportedVersions(D3D10DDI_HADAPTER hAdapter,
                     UINT32 *puEntries,
                     UINT64 *pSupportedDDIInterfaceVersions)
{
   LOG_ENTRYPOINT();

   /* host experiments: ELISH_VERSIONS = hex bit mask over SupportedDDIInterfaceVersions[] */
   UINT64 list[ARRAYSIZE(SupportedDDIInterfaceVersions)];
   UINT32 n = 0;
   char v[16] = "";
   unsigned mask = GetEnvironmentVariableA("ELISH_VERSIONS", v, sizeof v) ? strtoul(v, NULL, 16) : ~0u;
   char b[16] = "";
   int build11 = GetEnvironmentVariableA("ELISH_V11BUILD", b, sizeof b) ? (int)strtoul(b, NULL, 16) : -1;
   for (unsigned i = 0; i < ARRAYSIZE(SupportedDDIInterfaceVersions); i++)
      if (mask & (1u << i)) {
         UINT64 e = SupportedDDIInterfaceVersions[i];
         if (build11 >= 0 && (e >> 48) == D3D11_DDI_MAJOR_VERSION)
            e = (e & ~0xffff0000ull) | ((UINT64)build11 << 16);
         list[n++] = e;
      }

   if (pSupportedDDIInterfaceVersions && *puEntries < n) {
      return E_OUTOFMEMORY;
   }

   *puEntries = n;

   if (pSupportedDDIInterfaceVersions) {
      memcpy(pSupportedDDIInterfaceVersions, list, n * sizeof list[0]);
      for (unsigned i = 0; i < n; i++)
         DebugPrintf("elishumd: supported DDI 0x%016llx\n", (unsigned long long)list[i]);
   }

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * GetCaps --
 *
 *    Return the capabilities of the graphics adapter.
 *
 * ----------------------------------------------------------------------
 */

static HRESULT APIENTRY
GetCaps(D3D10DDI_HADAPTER hAdapter,
        const D3D10_2DDIARG_GETCAPS *pData)
{
   LOG_ENTRYPOINT();
   memset(pData->pData, 0, pData->DataSize);
#if SUPPORT_D3D11
   /* elish D2g-2: the D3D11 runtime asks which pipeline levels the driver supports and
    * caps the feature level by the answer.  No free threading / command lists (the runtime
    * emulates deferred contexts), no doubles. */
   switch (pData->Type) {
   case D3D11DDICAPS_3DPIPELINESUPPORT:
      if (pData->DataSize >= sizeof(D3D11DDI_3DPIPELINESUPPORT_CAPS)) {
         ((D3D11DDI_3DPIPELINESUPPORT_CAPS *)pData->pData)->Caps =
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_0) |
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_10_1) |
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11DDI_3DPIPELINELEVEL_11_0) |
            /* elish D1b-2d: dwm.exe asks for feature level 11_1 only (host probe "FL 11_1
             * only" reproduces its open -> caps -> versions -> close sequence exactly). */
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11_1DDI_3DPIPELINELEVEL_11_1);
      }
      break;
   case D3D11DDICAPS_THREADING:
   case D3D11DDICAPS_SHADER: {
      /* Host bed finding: the runtime refuses the 11.0 DDI (DXGI_ERROR_DRIVER_INTERNAL_ERROR,
       * no CreateDevice) unless the shader caps include compute + raw/structured buffers. */
      if (pData->Type == D3D11DDICAPS_SHADER && pData->DataSize >= sizeof(D3D11DDI_SHADER_CAPS))
         ((D3D11DDI_SHADER_CAPS *)pData->pData)->Caps =
            D3D11DDICAPS_SHADER_COMPUTE_PLUS_RAW_AND_STRUCTURED_BUFFERS_IN_SHADER_4_X;
      /* host experiments: ELISH_THREADCAPS / ELISH_SHADERCAPS override (hex) */
      char v[16] = "";
      if (GetEnvironmentVariableA(pData->Type == D3D11DDICAPS_THREADING ? "ELISH_THREADCAPS" : "ELISH_SHADERCAPS",
                                  v, sizeof v) && pData->DataSize >= 4)
         *(UINT *)pData->pData = strtoul(v, NULL, 16);
      break;
   }
   case D3D11_1DDICAPS_D3D11_OPTIONS:
      /* elish D1b-2d: feature level 11_1 requires output-merger logic ops (the runtime closes the
       * adapter after this query otherwise).  Logic ops go to gallium's logicop state. */
      if (pData->DataSize >= sizeof(D3D11_1DDI_D3D11_OPTIONS_DATA))
         ((D3D11_1DDI_D3D11_OPTIONS_DATA *)pData->pData)->OutputMergerLogicOp = TRUE;
      break;
   case D3DWDDM2_0DDICAPS_GPUVA_CAPS:
      /* elish D1b-2c: the WDDM 2.0 DDI fails with DXGI_ERROR_DRIVER_INTERNAL_ERROR when this is 0
       * (host bed).  elishrgpu's GPU VA window is below 4 GB. */
      if (pData->DataSize >= sizeof(D3DWDDM2_0DDI_GPUVA_CAPS_DATA))
         ((D3DWDDM2_0DDI_GPUVA_CAPS_DATA *)pData->pData)->MaxGPUVirtualAddressBitsPerResource = 32;
      break;
   case D3DWDDM2_0DDICAPS_MEMORY_ARCHITECTURE:
      /* SM8250: the Adreno shares system memory with the CPU */
      if (pData->DataSize >= sizeof(D3DWDDM2_0DDI_MEMORY_ARCHITECTURE_CAPS)) {
         ((D3DWDDM2_0DDI_MEMORY_ARCHITECTURE_CAPS *)pData->pData)->UMA = TRUE;
         ((D3DWDDM2_0DDI_MEMORY_ARCHITECTURE_CAPS *)pData->pData)->CacheCoherent = TRUE;
      }
      break;
   default:
      break;
   }
   DebugPrintf("elishumd: GetCaps type %d size %u\n", (int)pData->Type, pData->DataSize);
#endif
   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * OpenAdapter10_2 --
 *
 *    The OpenAdapter10_2 function creates a graphics adapter object
 *    that is referenced in subsequent calls.
 *
 * ----------------------------------------------------------------------
 */


EXTERN_C HRESULT APIENTRY
OpenAdapter10_2(__inout D3D10DDIARG_OPENADAPTER *pOpenData)   // IN
{
   LOG_ENTRYPOINT();

   HRESULT hr = OpenAdapterCommon(pOpenData);

   if (SUCCEEDED(hr)) {
      pOpenData->pAdapterFuncs_2->pfnGetSupportedVersions = GetSupportedVersions;
      pOpenData->pAdapterFuncs_2->pfnGetCaps = GetCaps;
   }

   return hr;
}


/*
 * ----------------------------------------------------------------------
 *
 * CloseAdapter --
 *
 *    The CloseAdapter function releases resources for a
 *    graphics adapter object.
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
CloseAdapter(D3D10DDI_HADAPTER hAdapter)  // IN
{
   LOG_ENTRYPOINT();
   ElishTraceStack("CloseAdapter");   /* D1b-2h: which runtime function gives up on us */

   Adapter *pAdapter = CastAdapter(hAdapter);
   struct pipe_screen *screen = pAdapter->screen;
   /* elish D1b-3d: every dwm.exe died right after this call (D1b-3c: its hooked D3D11CreateDevice was
    * never reached; dwm crashes = abort() c0000409 in ucrtbase): tearing down zink/turnip/the Vulkan
    * loader inside dwm.exe (ACG, strict mitigations) aborts.  Allow-listed system processes keep the
    * screen and the next OpenAdapter reuses it; other processes destroy it as before, logged around
    * the call so a crash there shows up. */
   if (ElishScreenIsSoft(screen)) {
      DebugPrintf("elishumd: CloseAdapter keeps the CPU renderer screen %p\n", (void *)screen);
   } else if (g_elish_trace &&
       InterlockedCompareExchangePointer((PVOID volatile *)&g_kept_screen, screen, NULL) == NULL) {
      DebugPrintf("elishumd: CloseAdapter keeps screen %p for reuse\n", (void *)screen);
   } else {
      DebugPrintf("elishumd: CloseAdapter destroying screen %p\n", (void *)screen);
      screen->destroy(screen);
      DebugPrintf("elishumd: CloseAdapter screen destroyed\n");
   }
   free(pAdapter);

   --numAdapters;
#if 0
   if (numAdapters == 0) {
      debug_memory_end(memdbg_no);
   }
#endif

   return S_OK;
}
