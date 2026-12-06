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
 * DxgiFns.cpp --
 *    DXGI related functions.
 */

#include <stdio.h>
#include <stdarg.h>

#include "DxgiFns.h"
#include "Format.h"
#include "State.h"

#include "Debug.h"

#include "util/format/u_format.h"
#include "util/box.h"
#include "util/u_inlines.h"   /* elish D1b-5: pipe_resource_reference */
#include "util/os_time.h"     /* elish D1b-5b: OS_TIMEOUT_INFINITE */
#include "frontend/winsys_handle.h"   /* elish D1b-6b: buffer 1 import */

#include <stdlib.h>
#include <string.h>
#include <d3dkmthk.h>   /* elish D2f: D3DKMT_PRESENT (window of the DXGI context) */


/*
 * ----------------------------------------------------------------------
 *
 * _Present --
 *
 *    This is turned into kernel callbacks rather than directly emitted
 *    as fifo packets.
 *
 * ----------------------------------------------------------------------
 */

/*
 * elish D1b-3e: a present without a window (dwm.exe's output swap chain - elishrgpu owns the screen)
 * goes to the framebuffer: map the back buffer (zink copies it to a staging buffer and waits for the GPU)
 * and hand the user pointer to the KMD in a driver-private escape; the KMD copies the rows into the
 * framebuffer.  Only for allow-listed processes (DWM); everything else keeps the GDI window path.
 */
#define ELISH_ESCAPE_PRESENT_MAGIC 0x53525045u   /* "EPRS", elish_abi.h */
struct elish_escape_present {
   unsigned int magic;
   unsigned int width;
   unsigned int height;
   unsigned int pitch;
   unsigned int flags;          /* bit 0: RGBA source; bit 1 (D1b-4k): copy rows reserved..height-1 */
   unsigned int reserved;       /* D1b-4k: first row when flags bit 1 */
   unsigned long long pixels;   /* row 0 (rows below `reserved` are not touched with bit 1) */
};
#define ELISH_ESCAPE_PRESENT_ROWS 2u

/* D1b-4k: set when the KMD refused a partial (row range) present - presents go whole again */
static bool g_partial_off;

/*
 * elish D1b-5: the GPU copies DWM's frame straight into the scanout memory.  The KMD maps the
 * framebuffer into every GPU address space (elish_abi.h ELISH_FB_GPU_VA, escape "EFBQ" says whether
 * it is live); turnip (same DLL) turns the next BO of the right size into a BO at that address when
 * elish_fb_bo_request asks for it.  A linear B8G8R8A8 texture on that BO is the framebuffer as
 * gallium sees it; a present is pipe->blit of the changed rows + flush.  Any failure on the way =
 * the CPU escape present as before.  turnip is vulkan_freedreno.dll (loaded by the Vulkan loader for
 * zink): its two exported variables are found with GetProcAddress.
 */
static volatile LONG *g_fbreq, *g_fbclaimed;
#define ELISH_ESCAPE_FBINFO_MAGIC 0x51424645u   /* "EFBQ", elish_abi.h */
struct elish_escape_fbinfo {
   unsigned int magic, version, width, height, pitch, format;
   unsigned long long gpu_va, size;
};
static struct pipe_resource *g_fbtex;      /* the framebuffer texture (owned forever) */
static struct pipe_screen *g_fbscreen;
static int g_fbtex_state;                  /* 0 untried, 1 ready, -1 failed / off */
static unsigned g_fbw, g_fbh;              /* the screen (the texture has a few spare rows) */

static void
ElishFbLog(const char *fmt, ...)
{
   if (!g_elish_trace)
      return;
   char l[200];
   va_list ap;
   va_start(ap, fmt);
   _vsnprintf(l, sizeof l - 1, fmt, ap);
   va_end(ap);
   l[sizeof l - 1] = 0;
   ElishTraceLine(l);
}

static bool
ElishFbTexReady(struct pipe_screen *screen, struct pipe_resource *src)
{
   if (g_fbtex_state < 0)
      return false;
   if (g_fbtex_state > 0)
      return screen == g_fbscreen && src->width0 == g_fbw && src->height0 == g_fbh &&
             src->target == PIPE_TEXTURE_2D && src->nr_samples <= 1;
   if (ElishScreenIsSoft(screen))
      return false;              /* softpipe: not marked, the GPU device comes later */
   g_fbtex_state = -1;
   static int off = -1;
   if (off < 0) {
      char v[4];
      off = GetEnvironmentVariableA("ELISH_NO_FBBLIT", v, sizeof v) ? 1 : 0;
   }
   if (off) {
      ElishFbLog("elishumd: fbblit: off (ELISH_NO_FBBLIT)");
      return false;
   }
   HMODULE tu = GetModuleHandleA("vulkan_freedreno.dll");
   if (tu) {
      g_fbreq = (volatile LONG *)GetProcAddress(tu, "elish_fb_bo_request");
      g_fbclaimed = (volatile LONG *)GetProcAddress(tu, "elish_fb_bo_claimed");
   }
   if (!g_fbreq || !g_fbclaimed) {
      ElishFbLog("elishumd: fbblit: turnip has no framebuffer window support (module %p) - CPU present", (void *)tu);
      return false;
   }
   struct elish_escape_fbinfo q;
   memset(&q, 0, sizeof q);
   q.magic = ELISH_ESCAPE_FBINFO_MAGIC;
   LONG st = ElishKmdEscape(&q, sizeof q);
   if (st != 0 || q.version != 1 || q.gpu_va == 0 || q.width == 0 || q.height == 0 ||
       q.pitch < q.width * 4 || q.size < (unsigned long long)q.pitch * q.height || q.size > 0x7FFFFFFF ||
       q.format != 21 /* D3DDDIFMT_A8R8G8B8 */) {
      ElishFbLog("elishumd: fbblit: KMD has no framebuffer window (escape 0x%08lx version %u) - CPU present",
                 (unsigned long)st, q.version);
      return false;
   }
   /* A few rows taller than the screen (still inside the 16 MiB window; the extra rows are never
    * written): a size no other resource has, so zink's buffer cache cannot hand back an old
    * allocation instead of asking turnip, and DWM's own 1600x2560 buffers never match the request. */
   unsigned rows = q.height + 40;
   if ((unsigned long long)rows * q.pitch > 0x1000000ull)
      rows = (unsigned)(0x1000000ull / q.pitch);
   struct pipe_resource templ;
   memset(&templ, 0, sizeof templ);
   templ.target = PIPE_TEXTURE_2D;
   templ.format = PIPE_FORMAT_B8G8R8A8_UNORM;
   templ.width0 = q.width;
   templ.height0 = (uint16_t)rows;
   templ.depth0 = 1;
   templ.array_size = 1;
   templ.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_LINEAR;
   templ.usage = PIPE_USAGE_DEFAULT;
   InterlockedExchange(g_fbclaimed, 0);
   InterlockedExchange(g_fbreq, (LONG)((unsigned long long)rows * q.pitch));
   struct pipe_resource *t = screen->resource_create(screen, &templ);
   InterlockedExchange(g_fbreq, 0);
   uint64_t stride = 0, offset = ~0ull;
   if (t) {
      screen->resource_get_param(screen, NULL, t, 0, 0, 0, PIPE_RESOURCE_PARAM_STRIDE, 0, &stride);
      screen->resource_get_param(screen, NULL, t, 0, 0, 0, PIPE_RESOURCE_PARAM_OFFSET, 0, &offset);
   }
   if (!t || !*g_fbclaimed || stride != q.pitch || offset != 0) {
      ElishFbLog("elishumd: fbblit: framebuffer texture refused (res %p claimed %ld stride %llu offset %llu, want %u) - CPU present",
                 (void *)t, (long)*g_fbclaimed, (unsigned long long)stride, (unsigned long long)offset, q.pitch);
      if (t)
         pipe_resource_reference(&t, NULL);
      return false;
   }
   g_fbtex = t;
   g_fbscreen = screen;
   g_fbw = q.width;
   g_fbh = q.height;
   g_fbtex_state = 1;
   ElishFbLog("elishumd: fbblit: READY - framebuffer %ux%u pitch %u at GPU va 0x%llx, presents are GPU blits",
              q.width, q.height, q.pitch, q.gpu_va);
   return ElishFbTexReady(screen, src);
}

static enum pipe_format
ElishLinearFormat(enum pipe_format f)
{
   switch (f) {
   case PIPE_FORMAT_R8G8B8A8_SRGB: return PIPE_FORMAT_R8G8B8A8_UNORM;
   case PIPE_FORMAT_B8G8R8A8_SRGB: return PIPE_FORMAT_B8G8R8A8_UNORM;
   case PIPE_FORMAT_B8G8R8X8_SRGB: return PIPE_FORMAT_B8G8R8X8_UNORM;
   default: return f;
   }
}

/* D1b-5b diagnostics: after a GPU present, wait for the GPU, map the presented buffer and let the KMD
 * compare 32 framebuffer rows with it (escape "EFBC"), once at once and once 40 ms later.  Tells
 * whether the GPU's writes reach the scanout memory (stale / garbage on the panel with fbblit) or the
 * buffer DWM presented already looks like that. */
#define ELISH_ESCAPE_FBCHECK_MAGIC 0x43424645u   /* "EFBC", elish_abi.h */
struct elish_escape_fbcheck {
   unsigned int magic, nrows, pitch, flags;
   unsigned long long pixels;
   unsigned int rows[32];
   unsigned int mismatches, bad_rows, first_y, first_x, fb_value, src_value;
};

static void
ElishFbCheck(struct pipe_context *pipe, struct pipe_resource *res, unsigned frame)
{
   struct pipe_screen *screen = pipe->screen;
   struct pipe_fence_handle *fence = NULL;
   pipe->flush(pipe, &fence, 0);
   if (fence) {
      screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
      screen->fence_reference(screen, &fence, NULL);
   }
   struct pipe_transfer *t = NULL;
   struct pipe_box box;
   u_box_2d(0, 0, res->width0, res->height0, &box);
   const uint8_t *map = (const uint8_t *)pipe->texture_map(pipe, res, 0, PIPE_MAP_READ, &box, &t);
   if (!map) {
      ElishFbLog("elishumd: fbcheck frame %u: map failed", frame);
      return;
   }
   const bool rgba = res->format == PIPE_FORMAT_R8G8B8A8_UNORM || res->format == PIPE_FORMAT_R8G8B8X8_UNORM ||
                     res->format == PIPE_FORMAT_R8G8B8A8_SRGB;
   struct elish_escape_fbcheck c[2];
   for (unsigned pass = 0; pass < 2; pass++) {
      if (pass == 1)
         Sleep(40);
      memset(&c[pass], 0, sizeof c[pass]);
      c[pass].magic = ELISH_ESCAPE_FBCHECK_MAGIC;
      c[pass].nrows = 32;
      c[pass].pitch = t->stride;
      c[pass].flags = rgba ? 1u : 0u;
      c[pass].pixels = (unsigned long long)(uintptr_t)map;
      for (unsigned i = 0; i < 32; i++)
         c[pass].rows[i] = (res->height0 * (2 * i + 1)) / 64;
      LONG st = ElishKmdEscape(&c[pass], sizeof c[pass]);
      if (st != 0) {
         ElishFbLog("elishumd: fbcheck frame %u: escape 0x%08lx (KMD without EFBC?)", frame, (unsigned long)st);
         pipe->texture_unmap(pipe, t);
         return;
      }
   }
   pipe->texture_unmap(pipe, t);
   ElishFbLog("elishumd: fbcheck frame %u: now %u px / %u of 32 rows differ (first y %u x %u fb %08x src %08x); after 40 ms %u px / %u rows (first y %u x %u fb %08x src %08x)",
              frame, c[0].mismatches, c[0].bad_rows, c[0].first_y, c[0].first_x, c[0].fb_value, c[0].src_value,
              c[1].mismatches, c[1].bad_rows, c[1].first_y, c[1].first_x, c[1].fb_value, c[1].src_value);
}

/*
 * elish D1b-6a: tear-free framebuffer blits.  The framebuffer IS the scanout memory, so a blit while the
 * panel scans the same rows shows half old / half new pictures (bands, offsets, ghosting when windows
 * move).  The GPU writes rows top to bottom much faster than the panel scans them (16.7 ms per frame),
 * so a blit that starts on the GPU while the scan is in the lower part of the screen or in the
 * blanking writes every row after the scan passed it in this refresh and before it comes back in the
 * next one.  The KMD reports the INTF_1 line counter (escape "ESCN", elish_abi.h); DWM's composition is
 * finished first (fence) so the blit starts right after the flush.  Flush window: active rows
 * [ELISH_SCAN_FROM, ELISH_SCAN_TO) (defaults 2300 / 2620, i.e. ~1.5 ms before the end of the active
 * area up to the blanking); outside it the present waits (high resolution timer) for the window.
 * Off with ELISH_NO_SCANSYNC; any escape failure = blit at once as before.
 */
struct elish_escape_scanpos {
   unsigned int magic, version, line, frame, vtotal, htotal, v_active_start, v_active_end;
   unsigned long long qpc, qpc_freq;
};
#define ELISH_ESCAPE_SCANPOS_MAGIC 0x4E435345u  /* "ESCN" */
static int g_scan_state;          /* 0 untried, 1 on, -1 off */
static double g_line_us;          /* measured time per counter line */
static int g_scan_from = 2300, g_scan_to = 2620;
static HANDLE g_scan_timer;
/* statistics, reported with the fb line every 200 frames */
static double g_scan_wait_ms, g_scan_comp_ms, g_scan_blit_ms;
static long long g_scan_row_go, g_scan_row_done;
static unsigned g_scan_n, g_scan_late;

static bool
ElishScanRead(struct elish_escape_scanpos *q)
{
   memset(q, 0, sizeof *q);
   q->magic = ELISH_ESCAPE_SCANPOS_MAGIC;
   return ElishKmdEscape(q, sizeof *q) == 0 && q->version == 1 && q->vtotal > 0 &&
          q->v_active_end > q->v_active_start && q->qpc_freq > 0;
}

static void
ElishSleepUs(double us)
{
   if (us < 50)
      return;
   if (!g_scan_timer)
      g_scan_timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                            0x1F0003 /* TIMER_ALL_ACCESS */);
   if (g_scan_timer) {
      LARGE_INTEGER due;
      due.QuadPart = -(LONGLONG)(us * 10.0);
      if (SetWaitableTimer(g_scan_timer, &due, 0, NULL, NULL, FALSE)) {
         WaitForSingleObject(g_scan_timer, 100);
         return;
      }
   }
   Sleep((DWORD)(us / 1000.0));
}

static int
ElishEnvInt(const char *name, int def)
{
   char v[16];
   DWORD n = GetEnvironmentVariableA(name, v, sizeof v);
   return (n > 0 && n < sizeof v) ? atoi(v) : def;
}

/* active row of the scan (negative = vsync / back porch, >= height = front porch) */
static inline int
ElishScanRow(const struct elish_escape_scanpos *q)
{
   return (int)q->line - (int)q->v_active_start;
}

/* D1b-6a's blit window made tearing worse on the tablet (the panel runs at 120 Hz, the blit takes
 * 0.6 refresh): since D1b-6b it is only used when ELISH_SCANSYNC is set; the scan measurement itself
 * (g_line_us) is kept for the double-buffer flip wait. */
static bool g_scan_sync;

static bool
ElishScanInit(void)
{
   char v[4];
   g_scan_sync = GetEnvironmentVariableA("ELISH_SCANSYNC", v, sizeof v) != 0;
   g_scan_from = ElishEnvInt("ELISH_SCAN_FROM", g_scan_from);
   g_scan_to = ElishEnvInt("ELISH_SCAN_TO", g_scan_to);
   struct elish_escape_scanpos a, b;
   if (!ElishScanRead(&a)) {
      ElishFbLog("elishumd: scansync: KMD has no scan position - blits not synchronised");
      return false;
   }
   ElishSleepUs(5000);
   if (!ElishScanRead(&b)) {
      ElishFbLog("elishumd: scansync: second scan read failed");
      return false;
   }
   const long long lines = (long long)(b.frame - a.frame) * a.vtotal + (long long)b.line - (long long)a.line;
   const double us = (double)(b.qpc - a.qpc) * 1e6 / (double)a.qpc_freq;
   const double lu = lines > 0 ? us / (double)lines : 0;
   ElishFbLog("elishumd: scansync: vtotal %u htotal %u active %u-%u, lines %lld in %.0f us = %.3f us/line (%.1f Hz), frame %u->%u, window rows %d-%d",
              a.vtotal, a.htotal, a.v_active_start, a.v_active_end, lines, us, lu,
              lu > 0 ? 1e6 / (lu * a.vtotal) : 0.0, a.frame, b.frame, g_scan_from, g_scan_to);
   if (lu < 1.0 || lu > 40.0) {
      ElishFbLog("elishumd: scansync: implausible line time (counter not running?) - off");
      return false;
   }
   g_line_us = lu;
   return true;
}

/* wait until the scan is inside the flush window; returns the active row at the end (or -99999) */
static int
ElishScanWait(void)
{
   if (g_scan_state == 0)
      g_scan_state = ElishScanInit() ? 1 : -1;
   if (g_scan_state < 0 || !g_scan_sync)
      return -99999;
   struct elish_escape_scanpos q;
   int row = -99999;
   for (int i = 0; i < 8; i++) {
      if (!ElishScanRead(&q))
         return -99999;
      row = ElishScanRow(&q);
      if (row >= g_scan_from && row < g_scan_to)
         return row;
      /* lines until the window opens (this frame or the next one) */
      int lines = g_scan_from - row;
      if (lines <= 0)
         lines += (int)q.vtotal;
      double us = lines * g_line_us;
      if (us > 20000)
         us = 20000;
      ElishSleepUs(us > 300 ? us - 200 : 0);
      if (us <= 300) {
         /* short: poll the counter */
         const double end = ElishNowMs() + us / 1000.0 + 0.5;
         while (ElishNowMs() < end) {
            if (!ElishScanRead(&q))
               return -99999;
            row = ElishScanRow(&q);
            if (row >= g_scan_from && row < g_scan_to)
               return row;
         }
      }
   }
   g_scan_late++;
   return row;
}

static void ElishFbBlitNow(struct pipe_context *pipe, struct pipe_resource *res, int y0, int y1);

/* rows [y0, y1) of res -> the same rows of the framebuffer, on the GPU */
static void
ElishFbBlit(struct pipe_context *pipe, struct pipe_resource *res, int y0, int y1)
{
   /* D1b-6a: DWM's composition first, then the blit inside the scan window (ELISH_SCANSYNC only) */
   if (g_scan_state == 0)
      g_scan_state = ElishScanInit() ? 1 : -1;
   if (g_scan_state > 0 && g_scan_sync) {
      struct pipe_screen *screen = pipe->screen;
      struct pipe_fence_handle *fence = NULL;
      const double c0 = ElishNowMs();
      pipe->flush(pipe, &fence, 0);
      if (fence) {
         screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
         screen->fence_reference(screen, &fence, NULL);
      }
      const double c1 = ElishNowMs();
      const int row_go = ElishScanWait();
      const double c2 = ElishNowMs();
      if (row_go != -99999) {
         struct pipe_blit_info b;
         memset(&b, 0, sizeof b);
         b.src.resource = res;
         b.src.format = ElishLinearFormat(res->format);
         u_box_2d(0, y0, res->width0, y1 - y0, &b.src.box);
         b.dst.resource = g_fbtex;
         b.dst.format = g_fbtex->format;
         u_box_2d(0, y0, res->width0, y1 - y0, &b.dst.box);
         b.mask = PIPE_MASK_RGBA;
         b.filter = PIPE_TEX_FILTER_NEAREST;
         pipe->blit(pipe, &b);
         pipe->flush(pipe, &fence, 0);
         if (fence) {
            screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
            screen->fence_reference(screen, &fence, NULL);
         }
         const double c3 = ElishNowMs();
         struct elish_escape_scanpos q;
         const int row_done = ElishScanRead(&q) ? ElishScanRow(&q) : row_go;
         g_scan_comp_ms += c1 - c0;
         g_scan_wait_ms += c2 - c1;
         g_scan_blit_ms += c3 - c2;
         g_scan_row_go += row_go;
         g_scan_row_done += row_done;
         g_scan_n++;
         return;
      }
   }
   ElishFbBlitNow(pipe, res, y0, y1);
}

static void
ElishFbBlitNow(struct pipe_context *pipe, struct pipe_resource *res, int y0, int y1)
{
   struct pipe_blit_info b;
   memset(&b, 0, sizeof b);
   b.src.resource = res;
   b.src.format = ElishLinearFormat(res->format);
   b.src.level = 0;
   u_box_2d(0, y0, res->width0, y1 - y0, &b.src.box);
   b.dst.resource = g_fbtex;
   b.dst.format = g_fbtex->format;
   b.dst.level = 0;
   u_box_2d(0, y0, res->width0, y1 - y0, &b.dst.box);
   b.mask = PIPE_MASK_RGBA;
   b.filter = PIPE_TEX_FILTER_NEAREST;
   pipe->blit(pipe, &b);
   pipe->flush(pipe, NULL, 0);
}

/*
 * elish D1b-6b: double buffering.  Buffer 0 = g_fbtex (the boot framebuffer at GPU VA 0x30000000),
 * buffer 1 = g_fbtex1 (PA 0x9D000000 at GPU VA 0x31000000, imported into turnip with an
 * elish_ext_register token like D1b-6's GDI surfaces).  Each frame: make sure the last flip latched
 * (else the "back" buffer is still being scanned out), blit the whole frame into the back buffer, wait
 * for the GPU, flip (escape "EFLP": the KMD repoints the DPU pipes, latched at the next frame start).
 * Any failure = single buffer (buffer 0) as before.  Off with ELISH_NO_DOUBLEBUF.
 */
struct elish_escape_flip {
   unsigned int magic, buffer, max_wait_us, version, front, pending, waited_us, timeouts;
   unsigned long long gpu_va1;
};
#define ELISH_ESCAPE_FLIP_MAGIC 0x504C4645u   /* "EFLP" */
#define ELISH_FLIP_QUERY        0xFFFFFFFEu
#define ELISH_FLIP_WAIT         0xFFFFFFFFu
static struct pipe_resource *g_fbtex1;
static int g_db;                  /* 0 untried, 1 on, -1 off */
static unsigned g_front;          /* buffer shown (or flip pending to it) */
static unsigned g_db_frames, g_db_waits, g_db_timeouts;
static double g_db_wait_ms, g_db_blit_ms;

static LONG
ElishFlipEscape(unsigned buffer, unsigned max_wait_us, struct elish_escape_flip *f)
{
   memset(f, 0, sizeof *f);
   f->magic = ELISH_ESCAPE_FLIP_MAGIC;
   f->buffer = buffer;
   f->max_wait_us = max_wait_us;
   LONG st = ElishKmdEscape(f, sizeof *f);
   if (st == 0 && f->version != 1)
      st = (LONG)0xC00000BB;
   return st;
}

typedef unsigned (*ElishExtRegisterFn2)(unsigned long long iova, unsigned long long size, void *cpu);
typedef void (*ElishExtUnregisterFn2)(unsigned token);

static bool
ElishDbInit(struct pipe_screen *screen)
{
   char v[4];
   if (GetEnvironmentVariableA("ELISH_NO_DOUBLEBUF", v, sizeof v)) {
      ElishFbLog("elishumd: doublebuf: off (ELISH_NO_DOUBLEBUF)");
      return false;
   }
   struct elish_escape_flip f;
   LONG st = ElishFlipEscape(ELISH_FLIP_QUERY, 0, &f);
   if (st != 0 || f.gpu_va1 == 0) {
      ElishFbLog("elishumd: doublebuf: KMD refused (escape 0x%08lx) - single buffer", (unsigned long)st);
      return false;
   }
   HMODULE tu = GetModuleHandleA("vulkan_freedreno.dll");
   ElishExtRegisterFn2 reg = tu ? (ElishExtRegisterFn2)(void *)GetProcAddress(tu, "elish_ext_register") : NULL;
   ElishExtUnregisterFn2 unreg = tu ? (ElishExtUnregisterFn2)(void *)GetProcAddress(tu, "elish_ext_unregister") : NULL;
   if (!reg || !unreg || !screen->resource_from_handle) {
      ElishFbLog("elishumd: doublebuf: turnip has no external memory import - single buffer");
      return false;
   }
   unsigned token = reg(f.gpu_va1, 0x1000000ull, NULL);
   if (!token) {
      ElishFbLog("elishumd: doublebuf: elish_ext_register failed - single buffer");
      return false;
   }
   struct pipe_resource templ = *g_fbtex;
   templ.next = NULL;
   templ.screen = NULL;
   struct winsys_handle wh;
   memset(&wh, 0, sizeof wh);
   wh.type = WINSYS_HANDLE_TYPE_SHARED;
   wh.handle = (HANDLE)(uintptr_t)token;
   wh.format = templ.format;
   struct pipe_resource *t = screen->resource_from_handle(screen, &templ, &wh, 0);
   unreg(token);
   uint64_t stride = 0, offset = ~0ull, stride0 = 0;
   if (t) {
      screen->resource_get_param(screen, NULL, t, 0, 0, 0, PIPE_RESOURCE_PARAM_STRIDE, 0, &stride);
      screen->resource_get_param(screen, NULL, t, 0, 0, 0, PIPE_RESOURCE_PARAM_OFFSET, 0, &offset);
   }
   screen->resource_get_param(screen, NULL, g_fbtex, 0, 0, 0, PIPE_RESOURCE_PARAM_STRIDE, 0, &stride0);
   if (!t || stride != stride0 || offset != 0) {
      ElishFbLog("elishumd: doublebuf: buffer 1 texture refused (res %p stride %llu want %llu offset %llu) - single buffer",
                 (void *)t, (unsigned long long)stride, (unsigned long long)stride0, (unsigned long long)offset);
      if (t)
         pipe_resource_reference(&t, NULL);
      return false;
   }
   g_fbtex1 = t;
   g_front = f.front;
   if (g_scan_state == 0)
      g_scan_state = ElishScanInit() ? 1 : -1;   /* line time for the flip wait */
   ElishFbLog("elishumd: doublebuf: READY - buffer 1 at GPU va 0x%llx, front %u, flips at frame start",
              f.gpu_va1, f.front);
   return true;
}

/* the frame -> the back buffer, then flip.  false = double buffering failed (caller blits buffer 0) */
static bool
ElishDbPresent(struct pipe_context *pipe, struct pipe_resource *res)
{
   struct pipe_screen *screen = pipe->screen;
   struct elish_escape_flip f;
   const double t0 = ElishNowMs();
   /* 1. the last flip must have latched: until then the back buffer is still on screen */
   LONG st = ElishFlipEscape(ELISH_FLIP_WAIT, 0, &f);
   if (st == 0 && f.pending) {
      g_db_waits++;
      struct elish_escape_scanpos q;
      if (g_scan_state > 0 && ElishScanRead(&q)) {
         /* latched at the next frame start: sleep until the line counter wraps */
         const double us = (double)(q.vtotal - q.line) * g_line_us;
         ElishSleepUs(us > 300 ? us - 200 : 0);
      }
      st = ElishFlipEscape(ELISH_FLIP_WAIT, 20000, &f);
   }
   if (st != 0)
      return false;
   if (f.waited_us == ~0u)
      g_db_timeouts++;
   const double t1 = ElishNowMs();
   /* 2. blit into the back buffer and wait for the GPU */
   const unsigned back = g_front ^ 1u;
   struct pipe_blit_info b;
   memset(&b, 0, sizeof b);
   b.src.resource = res;
   b.src.format = ElishLinearFormat(res->format);
   u_box_2d(0, 0, res->width0, res->height0, &b.src.box);
   b.dst.resource = back ? g_fbtex1 : g_fbtex;
   b.dst.format = b.dst.resource->format;
   u_box_2d(0, 0, res->width0, res->height0, &b.dst.box);
   b.mask = PIPE_MASK_RGBA;
   b.filter = PIPE_TEX_FILTER_NEAREST;
   pipe->blit(pipe, &b);
   struct pipe_fence_handle *fence = NULL;
   pipe->flush(pipe, &fence, 0);
   if (fence) {
      screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
      screen->fence_reference(screen, &fence, NULL);
   }
   const double t2 = ElishNowMs();
   /* 3. show it */
   st = ElishFlipEscape(back, 0, &f);
   if (st != 0)
      return false;
   g_front = back;
   g_db_frames++;
   g_db_wait_ms += t1 - t0;
   g_db_blit_ms += t2 - t1;
   return true;
}

/* double buffering failed: back to buffer 0 (the KMD flips back itself for CPU writes) */
static void
ElishDbOff(const char *why)
{
   ElishFbLog("elishumd: doublebuf: %s - single buffer from now on", why);
   g_db = -1;
   if (g_front != 0) {
      struct elish_escape_flip f;
      if (ElishFlipEscape(0, 0, &f) == 0) {
         ElishFlipEscape(ELISH_FLIP_WAIT, 20000, &f);
         g_front = 0;
      } else {
         g_fbtex_state = -1;     /* buffer 0 may not be on screen: use the CPU present (flips back) */
      }
   }
}

/* elish D1b-6c: stale swap-chain buffers (copy of the newest frame pending), see _RotateResourceIdentities */
struct ElishStale {
   struct pipe_resource *dst;      /* referenced */
   struct pipe_resource *src;      /* referenced */
   struct pipe_context *pipe;
};
#define ELISH_STALE_MAX 8
static struct ElishStale g_stale[ELISH_STALE_MAX];
static unsigned g_stale_marked, g_stale_resolved, g_stale_dropped;

static void
ElishStaleDrop(unsigned i)
{
   pipe_resource_reference(&g_stale[i].dst, NULL);
   pipe_resource_reference(&g_stale[i].src, NULL);
   g_stale[i].pipe = NULL;
}

static void
ElishStaleMark(struct pipe_context *pipe, struct pipe_resource *dst, struct pipe_resource *src)
{
   unsigned free_i = ELISH_STALE_MAX;
   for (unsigned i = 0; i < ELISH_STALE_MAX; i++) {
      if (g_stale[i].dst == dst) {           /* still stale from an earlier frame: newer source */
         pipe_resource_reference(&g_stale[i].src, src);
         g_stale[i].pipe = pipe;
         g_stale_marked++;
         return;
      }
      if (!g_stale[i].dst && free_i == ELISH_STALE_MAX)
         free_i = i;
   }
   if (free_i == ELISH_STALE_MAX) {           /* table full: copy at once */
      struct pipe_box all;
      u_box_3d(0, 0, 0, src->width0, src->height0, src->depth0, &all);
      pipe->resource_copy_region(pipe, dst, 0, 0, 0, 0, src, 0, &all);
      g_stale_resolved++;
      return;
   }
   pipe_resource_reference(&g_stale[free_i].dst, dst);
   pipe_resource_reference(&g_stale[free_i].src, src);
   g_stale[free_i].pipe = pipe;
   g_stale_marked++;
}

/* elish D1b-6p: which frame each of DWM's output buffers holds.  D1b-6n's dumps showed areas of an OLDER
 * frame in the buffer DWM had just drawn (it redraws only its dirty region and keeps the rest), although the
 * eager rotation copies the newest frame into every rotated buffer.  Every buffer DWM presents (window-less)
 * gets the frame serial; the rotation copies give the others the same serial.  Whenever DWM touches one of
 * them (render target, clear, copy, map, upload, texture - every ElishStaleResolve site) and it holds an
 * older frame, the newest frame is copied in first (safety net) and that is logged with the pointers, so the
 * log says which way the stale content got in.  Full-size render targets that are not DWM buffers are
 * counted too (a DWM intermediate surface would show there). */
struct ElishBuf {
   struct pipe_resource *res;      /* referenced */
   unsigned serial;
};
#define ELISH_BUF_MAX 6
static struct ElishBuf g_bufs[ELISH_BUF_MAX];
static struct pipe_resource *g_newest;   /* referenced: the frame DWM presented last */
static unsigned g_frame_serial;
static unsigned g_fix_count, g_fix_logged, g_other_rt, g_other_logged;
static struct pipe_resource *g_other_seen[8];   /* pointer compare only */

static int
ElishBufFind(struct pipe_resource *res)
{
   for (unsigned i = 0; i < ELISH_BUF_MAX; i++)
      if (g_bufs[i].res == res)
         return (int)i;
   return -1;
}

static void
ElishBufSet(struct pipe_resource *res, unsigned serial)
{
   int i = ElishBufFind(res);
   if (i < 0) {
      unsigned best = 0;
      for (unsigned j = 0; j < ELISH_BUF_MAX; j++) {
         if (!g_bufs[j].res) { best = j; break; }
         if (g_bufs[j].serial < g_bufs[best].serial)
            best = j;
      }
      i = (int)best;
      pipe_resource_reference(&g_bufs[i].res, res);
   }
   g_bufs[i].serial = serial;
}

/* a window-less DWM present: res is the newest frame */
static void
ElishBufPresented(struct pipe_resource *res)
{
   g_frame_serial++;
   ElishBufSet(res, g_frame_serial);
   if (g_newest != res) {
      static unsigned clogged;
      if (g_newest && clogged++ < 30) {   /* DWM presented a different buffer than last time */
         char l[160];
         _snprintf(l, sizeof l - 1, "elishumd: D1b-6p: frame %u presents %p (previous frame %p)", g_frame_serial,
                   (void *)res, (void *)g_newest);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
      pipe_resource_reference(&g_newest, res);
   }
   if (g_frame_serial % 600 == 0) {
      char l[200];
      _snprintf(l, sizeof l - 1, "elishumd: D1b-6p: frame %u: %u stale-buffer fixes, %u other full-size targets so far",
                g_frame_serial, g_fix_count, g_other_rt);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
}

static void
ElishBufCheck(struct pipe_context *pipe, struct pipe_resource *res, bool full_overwrite)
{
   if (!g_newest || !pipe || res == g_newest)
      return;
   int i = ElishBufFind(res);
   if (i < 0) {
      /* not a DWM output buffer: only count full-size 2D targets of the same format (intermediates) */
      if (res->target == PIPE_TEXTURE_2D && res->width0 == g_newest->width0 &&
          res->height0 == g_newest->height0 && (res->bind & PIPE_BIND_RENDER_TARGET)) {
         unsigned k;
         for (k = 0; k < 8 && g_other_seen[k] && g_other_seen[k] != res; k++)
            ;
         if (k < 8 && !g_other_seen[k]) {
            g_other_seen[k] = res;
            g_other_rt++;
            if (g_other_logged++ < 16) {
               char l[200];
               _snprintf(l, sizeof l - 1, "elishumd: D1b-6p: full-size target %p (format %d bind 0x%x) is not a DWM output buffer, frame %u",
                         (void *)res, (int)res->format, res->bind, g_frame_serial);
               l[sizeof l - 1] = 0;
               ElishTraceLine(l);
            }
         }
      }
      return;
   }
   if (g_bufs[i].serial >= g_frame_serial)
      return;
   const unsigned had = g_bufs[i].serial;
   if (!full_overwrite && res->width0 == g_newest->width0 && res->height0 == g_newest->height0 &&
       res->format == g_newest->format) {
      struct pipe_box all;
      u_box_3d(0, 0, 0, g_newest->width0, g_newest->height0, 1, &all);
      pipe->resource_copy_region(pipe, res, 0, 0, 0, 0, g_newest, 0, &all);
      g_fix_count++;
      if (g_fix_logged++ < 40) {
         char l[200];
         _snprintf(l, sizeof l - 1, "elishumd: D1b-6p: STALE buffer %p held frame %u, newest %u (%p) - newest copied in (fix #%u)",
                   (void *)res, had, g_frame_serial, (void *)g_newest, g_fix_count);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }
   g_bufs[i].serial = g_frame_serial;
}

void
ElishStaleResolve(struct pipe_context *pipe, struct pipe_resource *res, bool full_overwrite)
{
   if (!res)
      return;
   ElishShadowNoteUse(res);   /* elish D1b-6t */
   ElishBufCheck(pipe, res, full_overwrite);   /* elish D1b-6p */
   for (unsigned i = 0; i < ELISH_STALE_MAX; i++) {
      if (g_stale[i].dst != res)
         continue;
      if (full_overwrite) {
         g_stale_dropped++;
      } else {
         struct pipe_resource *src = g_stale[i].src;
         struct pipe_box all;
         u_box_3d(0, 0, 0, src->width0, src->height0, src->depth0, &all);
         (pipe ? pipe : g_stale[i].pipe)->resource_copy_region(pipe ? pipe : g_stale[i].pipe, res, 0, 0, 0, 0,
                                                              src, 0, &all);
         g_stale_resolved++;
      }
      ElishStaleDrop(i);
      return;
   }
}

/* a resource is going away, or (as source) was just presented: no copy into / out of it any more is
 * pending as a destination; entries that copy FROM it are resolved first */
void
ElishStaleForget(struct pipe_resource *res)
{
   if (!res)
      return;
   for (unsigned i = 0; i < ELISH_STALE_MAX; i++) {
      if (g_stale[i].dst == res)
         ElishStaleDrop(i);
   }
}

/* D1b-3j: the buffer the last window-less (DWM) present showed (pointer compare only) */
static struct pipe_resource *g_last_present_res;

/* D1b-3h: the last rotation list (DWM's swap chain buffers) */
static struct pipe_resource *g_rot[4];
static unsigned g_rot_n;

/* dark samples out of 1536 (32 x 48 grid), ~0u if the map fails */
static unsigned
ElishSampleDark(struct pipe_context *pipe, struct pipe_resource *res, uint32_t *hash_out)
{
   struct pipe_transfer *t = NULL;
   struct pipe_box box;
   u_box_2d(0, 0, res->width0, res->height0, &box);
   const uint8_t *map = (const uint8_t *)pipe->texture_map(pipe, res, 0, PIPE_MAP_READ, &box, &t);
   if (!map)
      return ~0u;
   unsigned dark = 0;
   uint32_t hash = 2166136261u;
   for (unsigned sy = 0; sy < 48; sy++) {
      const uint32_t *row = (const uint32_t *)(map + (size_t)((res->height0 * (2 * sy + 1)) / 96) * t->stride);
      for (unsigned sx = 0; sx < 32; sx++) {
         const uint32_t v = row[(res->width0 * (2 * sx + 1)) / 64];
         if ((v & 0xff) < 12 && ((v >> 8) & 0xff) < 12 && ((v >> 16) & 0xff) < 12)
            dark++;
         hash = (hash ^ v) * 16777619u;
      }
   }
   pipe->texture_unmap(pipe, t);
   if (hash_out)
      *hash_out = hash;
   return dark;
}

/* D1b-4k: rows [y0, y1) changed since the framebuffer last matched this buffer (0, height = all,
 * y0 >= y1 = nothing).  Returns false when the framebuffer may not match the buffer afterwards. */
static bool
ElishPresentToFb(struct pipe_context *pipe, struct pipe_resource *res, int y0, int y1)
{
   /* D1b-3h's extra samples of the render target / rotation buffers are gone (D1b-3j polish):
    * RT0 always was the presented buffer, and each extra map cost a 16 MB read per frame.  The
    * unrendered-frame check now uses the single map below. */

   static unsigned logged;
   const bool rgba = res->format == PIPE_FORMAT_R8G8B8A8_UNORM || res->format == PIPE_FORMAT_R8G8B8X8_UNORM ||
                     res->format == PIPE_FORMAT_R8G8B8A8_SRGB;
   const bool bgra = res->format == PIPE_FORMAT_B8G8R8A8_UNORM || res->format == PIPE_FORMAT_B8G8R8X8_UNORM ||
                     res->format == PIPE_FORMAT_B8G8R8A8_SRGB || res->format == PIPE_FORMAT_B8G8R8X8_SRGB;
   if (!rgba && !bgra) {
      if (logged < 4) {
         logged++;
         DebugPrintf("elishumd: present to fb: unsupported format %d (%ux%u)\n", (int)res->format,
                     res->width0, res->height0);
      }
      return false;
   }
   /* D1b-3g: per-frame statistics (the user sees a flash on every UI change) */
   static unsigned frames, darklogged, faillogged;
   static double last_t;
   const unsigned frame = ++frames;
   /* D1b-4k: rows copied / frames skipped, reported every 200 frames */
   static unsigned stat_skipped, stat_partial, stat_full;
   static unsigned long long stat_rows;
   static double stat_ms;
   if (g_elish_trace && frame % 200 == 0) {
      char l[200];
      _snprintf(l, sizeof l - 1, "elishumd: fb: last 200 frames: %u unchanged (skipped), %u partial, %u whole, %llu rows (%.0f/frame), %.1f ms in map+escape",
                stat_skipped, stat_partial, stat_full, stat_rows, stat_rows / 200.0, stat_ms);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
      if (g_stale_marked || g_stale_resolved || g_stale_dropped) {   /* D1b-6c */
         _snprintf(l, sizeof l - 1, "elishumd: rotate: last 200 frames: %u buffers marked stale, %u copies done on use, %u dropped (overwritten)",
                   g_stale_marked, g_stale_resolved, g_stale_dropped);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
         g_stale_marked = g_stale_resolved = g_stale_dropped = 0;
      }
      if (g_db_frames) {   /* D1b-6b */
         _snprintf(l, sizeof l - 1, "elishumd: doublebuf: %u flips, %u waited for the previous flip (avg %.2f ms incl. check), blit+gpu avg %.2f ms, %u timeouts, front %u",
                   g_db_frames, g_db_waits, g_db_wait_ms / g_db_frames, g_db_blit_ms / g_db_frames, g_db_timeouts, g_front);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
         g_db_frames = g_db_waits = g_db_timeouts = 0;
         g_db_wait_ms = g_db_blit_ms = 0;
      }
      if (g_scan_n) {   /* D1b-6a */
         _snprintf(l, sizeof l - 1, "elishumd: scansync: %u blits: avg composition %.2f ms, wait %.2f ms, blit %.2f ms, row at flush %.0f, row when done %.0f, %u late",
                   g_scan_n, g_scan_comp_ms / g_scan_n, g_scan_wait_ms / g_scan_n, g_scan_blit_ms / g_scan_n,
                   (double)g_scan_row_go / g_scan_n, (double)g_scan_row_done / g_scan_n, g_scan_late);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
         g_scan_n = g_scan_late = 0;
         g_scan_comp_ms = g_scan_wait_ms = g_scan_blit_ms = 0;
         g_scan_row_go = g_scan_row_done = 0;
      }
      stat_skipped = stat_partial = stat_full = 0;
      stat_rows = 0;
      stat_ms = 0;
   }
   const int H = (int)res->height0;
   if (y0 < 0)
      y0 = 0;
   if (y1 > H)
      y1 = H;
   /* D1b-5a: the user saw stale regions with D1b-5 (first flash of the D1b-4k row tracking).  The
    * GPU blit of a whole frame costs ~1-2 ms, so on that path the tracking is not used at all: every
    * present copies the whole frame.  On the CPU path the safety refresh (every 60th frame) now runs
    * even when the tracking says nothing changed (D1b-4k skipped it then, so a missed write path
    * stayed stale forever). */
   const bool fbblit = ElishFbTexReady(pipe->screen, res);
   /* D1b-5a: safety refresh every 20th frame (was 60: ~1.5 s of stale rows the user noticed) */
   const bool safety = g_partial_off || (frame <= 20) || (frame % 200 == 0) || (frame % 20 == 0);
   if (y0 >= y1 && !fbblit && !safety) {   /* nothing drawn since the framebuffer matched this buffer */
      stat_skipped++;
      return true;
   }
   /* whole: GPU path, first frames, thumbnails (every 200th) and the safety refresh */
   if (fbblit || safety || y0 >= y1) {
      y0 = 0;
      y1 = H;
   }
   const bool partial = !(y0 == 0 && y1 == H);
   /* D1b-5: the GPU writes the framebuffer itself - no map, no escape */
   if (fbblit) {
      const double b0 = ElishNowMs();
      /* D1b-6b: double buffering first */
      if (g_db == 0)
         g_db = ElishDbInit(pipe->screen) ? 1 : -1;
      bool shown = false;
      if (g_db > 0) {
         shown = ElishDbPresent(pipe, res);
         if (!shown)
            ElishDbOff("flip escape failed");
      }
      if (!shown) {
         if (g_fbtex_state <= 0)
            return false;        /* buffer 0 not on screen: the next present takes the CPU path */
         ElishFbBlit(pipe, res, y0, y1);
      }
      const double b1 = ElishNowMs();
      stat_ms += b1 - b0;
      stat_rows += (unsigned)(y1 - y0);
      if (partial)
         stat_partial++;
      else
         stat_full++;
      if (g_elish_trace && (frame <= 20 || frame % 200 == 0)) {
         char l[200];
         _snprintf(l, sizeof l - 1, "elishumd: frame %u res %p fbblit rows %d-%d blit+flush %.1f ms since last %.0f ms",
                   frame, (void *)res, y0, y1, b1 - b0, last_t ? b0 - last_t : 0.0);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
      /* D1b-5b: FB vs presented buffer on frames 30, 31, 100 and every 200th from 300 on */
      if (g_elish_trace && g_db <= 0 &&
          (frame == 30 || frame == 31 || frame == 100 || (frame >= 300 && frame % 200 == 100)))
         ElishFbCheck(pipe, res, frame);
      last_t = b0;
      return true;
   }
   struct pipe_transfer *transfer = NULL;
   struct pipe_box box;
   u_box_2d(0, y0, res->width0, y1 - y0, &box);
   const double t0 = ElishNowMs();
   const uint8_t *map = (const uint8_t *)pipe->texture_map(pipe, res, 0, PIPE_MAP_READ, &box, &transfer);
   const double t1 = ElishNowMs();
   if (!map) {
      if (logged < 4) {
         logged++;
         DebugPrintf("elishumd: present to fb: map failed (%ux%u)\n", res->width0, res->height0);
      }
      return false;
   }
   /* sparse sample: 32 x 48 points, dark = all colour channels < 12 (whole frames only) */
   unsigned dark = 0, samples = 0;
   uint32_t hash = 2166136261u;
   for (unsigned sy = 0; sy < 48 && !partial; sy++) {
      const unsigned y = (res->height0 * (2 * sy + 1)) / 96;
      const uint32_t *row = (const uint32_t *)(map + (size_t)y * transfer->stride);
      for (unsigned sx = 0; sx < 32; sx++) {
         const uint32_t v = row[(res->width0 * (2 * sx + 1)) / 64];
         if ((v & 0xff) < 12 && ((v >> 8) & 0xff) < 12 && ((v >> 16) & 0xff) < 12)
            dark++;
         samples++;
         hash = (hash ^ v) * 16777619u;
      }
   }
   /* D1b-3m: a 40x64 thumbnail of every distinct frame (up to 12 per process) into the log, so the
    * frames DWM alternates between (hash c2fbbc3d every other frame = the flicker) can be seen:
    * "thumb <hash> <row> <40 x RRGGBB>", 64 rows. */
   /* D1b-4f: was off (filled the 4 MB log during DWM crash loops).  D1b-4h: back on for GPU frames
    * only, frames 20 / 200 / 400 / ..., at most 6 distinct per process (the user sees a scrambled
    * picture on the GPU path: thumbnails show whether the rendered frame itself is wrong). */
   if (g_elish_trace && !partial && !ElishScreenIsSoft(pipe->screen) && (frame == 20 || frame % 200 == 0)) {
      static uint32_t seen[6];
      static unsigned nseen;
      bool known = false;
      for (unsigned i = 0; i < nseen; i++)
         if (seen[i] == hash)
            known = true;
      if (!known && nseen < 6) {
         seen[nseen++] = hash;
         for (unsigned ty = 0; ty < 64; ty++) {
            char l[300];
            int n = _snprintf(l, sizeof l - 1, "thumb %08x %02u ", hash, ty);
            const uint32_t *row = (const uint32_t *)(map + (size_t)((res->height0 * (2 * ty + 1)) / 128) * transfer->stride);
            for (unsigned tx = 0; tx < 40 && n > 0 && n < 290; tx++) {
               uint32_t v = row[(res->width0 * (2 * tx + 1)) / 80];
               unsigned r = rgba ? (v & 0xff) : ((v >> 16) & 0xff);
               unsigned g = (v >> 8) & 0xff;
               unsigned b = rgba ? ((v >> 16) & 0xff) : (v & 0xff);
               n += _snprintf(l + n, sizeof l - 1 - n, "%02x%02x%02x", r, g, b);
            }
            l[sizeof l - 1] = 0;
            ElishTraceLine(l);
         }
      }
   }
   /* D1b-3i: every sample exactly 0x00000000 = the GPU never rendered this frame (the A650
    * attaches ~2 min after boot; until then submissions complete in software only).  Keep what
    * is on the panel instead of flashing it black. */
   if (!partial && dark == samples && hash == 0xf5ebd5c5u) {
      pipe->texture_unmap(pipe, transfer);
      static unsigned skipped;
      if (g_elish_trace && (++skipped <= 20 || skipped % 100 == 0)) {
         char l[96];
         _snprintf(l, sizeof l - 1, "elishumd: unrendered frame not shown (%u so far)", skipped);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
      return false;
   }
   struct elish_escape_present p;
   memset(&p, 0, sizeof p);
   p.magic = ELISH_ESCAPE_PRESENT_MAGIC;
   p.width = res->width0;
   p.height = (unsigned)y1;          /* rows [reserved, height) with ELISH_ESCAPE_PRESENT_ROWS */
   p.pitch = transfer->stride;
   p.flags = (rgba ? 1u : 0u) | (partial ? ELISH_ESCAPE_PRESENT_ROWS : 0u);
   p.reserved = partial ? (unsigned)y0 : 0u;
   /* the map starts at row y0; the KMD indexes rows from row 0 and reads only rows >= y0 */
   p.pixels = (unsigned long long)((uintptr_t)map - (uintptr_t)y0 * transfer->stride);
   LONG st = ElishKmdEscape(&p, sizeof p);
   pipe->texture_unmap(pipe, transfer);
   const double t2 = ElishNowMs();
   stat_ms += t2 - t0;
   stat_rows += (unsigned)(y1 - y0);
   if (partial)
      stat_partial++;
   else
      stat_full++;
   if (partial && st != 0) {
      /* an older KMD (no row ranges) faults on row 0 and refuses: go back to whole frames */
      g_partial_off = true;
      char l[120];
      _snprintf(l, sizeof l - 1, "elishumd: fb: partial present refused (0x%08lx) - whole frames from now on", (unsigned long)st);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
      return false;
   }
   if (logged < 8) {
      logged++;
      DebugPrintf("elishumd: present to fb %ux%u pitch %u format %d -> escape 0x%08lx\n", p.width, p.height,
                  p.pitch, (int)res->format, (unsigned long)st);
   }
   const bool darkframe = !partial && dark * 2 >= samples;
   bool talk = frame <= 20 || frame % 200 == 0;   /* D1b-4f: 20 + every 200th (log budget) */
   /* D1b-3n: per-frame DDI histogram for frames 20..80 (what DWM does between presents) */
   if (g_elish_trace && 0) {   /* D1b-4f: histogram off */
      if (frame == 19)
         ElishResetDdiHistogram();
      if (frame >= 20 && frame <= 80)
         ElishDumpDdiHistogram(frame);
      g_elish_ddi_window = (frame >= 19 && frame < 80) ? 1 : 0;
   }
   if (darkframe && darklogged < 10) {   /* D1b-4f: 80 -> 10 */
      darklogged++;
      talk = true;
   }
   if (st != 0 && faillogged < 20) {
      faillogged++;
      talk = true;
   }
   if (g_elish_trace && talk) {
      char l[200];
      _snprintf(l, sizeof l - 1,
                "elishumd: frame %u res %p dark %u/%u hash %08x map %.1f ms escape %.1f ms since last %.0f ms st 0x%08lx%s",
                frame, (void *)res, dark, samples, hash, t1 - t0, t2 - t1, last_t ? t0 - last_t : 0.0,
                (unsigned long)st, darkframe ? " DARK" : "");
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   last_t = t0;
   return st == 0;
}

/*
 * elish D1b-6n: what does DWM really compose?  After DWM opened a window-sized app buffer (Settings,
 * Task Manager: Resource.cpp OpenResource from KMT), save DWM's finished frame (= what goes to the
 * framebuffer) and that app buffer (= what DWM samples) as half-size top-down BMPs, 4 pairs at most,
 * >= 3 s apart, within 90 s of the open: C:\Users\Public\elish-frame-<pid>-<n>-{dwm|app}-WxH.bmp.
 * Garbage in the dwm frame -> DWM's drawing on our UMD; dwm frame clean but the panel garbled -> the
 * framebuffer blit / flip / scanout; app buffer garbled -> the app side.
 */
struct pipe_resource *g_elish_dump_src;
ULONGLONG g_elish_dump_trigger_ms;

static bool
ElishSaveBmp(struct pipe_context *pipe, struct pipe_resource *res, const char *path, bool talk,
             unsigned shift = 1)
{
   /* elish D1b-6v: shift = 1 half size, 2 quarter size; 2-byte formats (R16_UINT ...) saved as
    * R = high byte, G = low byte */
   if (!res || res->target != PIPE_TEXTURE_2D)
      return false;
   const unsigned bsz = util_format_get_blocksize(res->format);
   if ((bsz != 4 && bsz != 2) || util_format_is_compressed(res->format))
      return false;
   const unsigned step = 1u << shift;
   struct pipe_transfer *transfer = NULL;
   struct pipe_box box;
   u_box_2d(0, 0, res->width0, res->height0, &box);
   const uint8_t *map = (const uint8_t *)pipe->texture_map(pipe, res, 0, PIPE_MAP_READ, &box, &transfer);
   if (!map)
      return false;
   bool ok = false;
   HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   if (f != INVALID_HANDLE_VALUE) {
      const unsigned W2 = MAX2(res->width0 >> shift, 1u), H2 = MAX2(res->height0 >> shift, 1u),
                     row = W2 * 4u, img = row * H2;
      uint8_t hdr[54];
      memset(hdr, 0, sizeof hdr);
      hdr[0] = 'B'; hdr[1] = 'M';
      *(uint32_t *)(hdr + 2) = 54u + img;
      *(uint32_t *)(hdr + 10) = 54u;
      *(uint32_t *)(hdr + 14) = 40u;
      *(int32_t *)(hdr + 18) = (int32_t)W2;
      *(int32_t *)(hdr + 22) = -(int32_t)H2;
      *(uint16_t *)(hdr + 26) = 1;
      *(uint16_t *)(hdr + 28) = 32;
      *(uint32_t *)(hdr + 34) = img;
      DWORD wr;
      WriteFile(f, hdr, sizeof hdr, &wr, NULL);
      uint32_t *line = (uint32_t *)malloc(row);
      for (unsigned y = 0; line && y < H2; y++) {
         const uint8_t *srow = map + (size_t)MIN2(y * step, res->height0 - 1) * transfer->stride;
         for (unsigned x = 0; x < W2; x++) {
            const unsigned sx = MIN2(x * step, res->width0 - 1);
            if (bsz == 4) {
               line[x] = ((const uint32_t *)srow)[sx];
            } else {
               const uint16_t v = ((const uint16_t *)srow)[sx];
               line[x] = 0xff000000u | ((uint32_t)(v >> 8) << 16) | ((uint32_t)(v & 0xff) << 8);
            }
         }
         WriteFile(f, line, row, &wr, NULL);
      }
      free(line);
      FlushFileBuffers(f);   /* elish D1b-6t: D1b-6s lost 3 of 4 dumps (zeros) at the long-press power-off */
      CloseHandle(f);
      ok = true;
   }
   const unsigned stride = transfer->stride;
   pipe->texture_unmap(pipe, transfer);
   if (talk || !ok) {
      char l[200];
      _snprintf(l, sizeof l - 1, "elishumd: D1b-6o: frame dump %s %ux%u (format %d stride %u) %s", path,
                res->width0, res->height0, (int)res->format, stride, ok ? "saved" : "FAILED");
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   return ok;
}

/* elish D1b-6o (user: "改成一直存"): rolling dumps for the whole session instead of 4 sets after an
 * app opened.  From 30 s after DWM's first present, every 3 s: DWM's frame + the newest window-sized app
 * buffer DWM opened, into 4 slots that are overwritten in turn (C:\Users\Public\elish-roll-s<slot>-dwm.bmp
 * / -app.bmp, fixed names: ~28 MB on disk, under the 32 MiB log pick).  So the last ~12 s before the
 * power-off are always there.  C:\Users\Public\elish-roll-index.txt says which dump number / tick /
 * size each slot holds (rewritten every time).  Costs one ~100 ms stall every 3 s in dwm. */
/*
 * elish D1b-6v (2026-11-27): burst capture.  D1b-6u fixed the flyout itself, but while it is open the
 * Settings window behind it keeps garbage (title bar gone, a sheared strip on the left, blank cards) that
 * was drawn in the frames right after the flyout opened (04:04:04.7 in d1b6u), long before the next
 * rolling dump; the dumped frames only redraw the taskbar.  So: the first time (>= 30 s after DWM's first
 * frame) DWM creates a render target of at least 400x400 that is not screen-sized - the flyout's
 * 672x464 / 672x948 intermediates - the next 24 frames are recorded: every draw of each frame
 * (elish-burst-fNN-draws.txt), the frame itself at quarter size (frames 0-11, then every 3rd:
 * elish-burst-fNN-dwm.bmp), and at frames 3 and 12 every render target DWM created since the trigger
 * (max 8, half size: elish-burst-rNN-K-WxH-fF.bmp).  elish-burst-index.txt lists it all.  ~25 MB at
 * most.  Only the first burst is kept; later triggers are only logged.
 */
/* elish D1b-6x (2026-11-27): up to 4 short bursts instead of one long one - the user saw garbage in 6w
 * but its single burst went to the Settings-open animation.  Every >= 1000x1000 RT event (after the
 * previous burst ended) starts a burst of 8 frames: draws (all bursts together <= 3 MB), the frame at
 * 1/8 size every frame, at burst frame 2 the RTs created since the trigger (big ones quarter, max 6)
 * and the window-sized app buffer DWM samples (g_elish_dump_src, quarter).  New file prefix
 * C:\Users\Public\elish-b6x-b<K>-... so the 6v/6w burst files left on disk are not collected;
 * elish-b6x-index.txt covers all bursts. */
#define ELISH_BURST_FRAMES 8
#define ELISH_BURST_MAXRT 6
#define ELISH_BURST_MAX 4
static bool g_burst_dwm;            /* this process does the frame dumps (DWM) */
static ULONGLONG g_burst_first_ms;  /* DWM's first frame */
static unsigned g_burst_fw, g_burst_fh;
static int g_burst_state;           /* 0 idle, 1 triggered, 2 running, 3 all bursts done */
static unsigned g_burst_frame, g_burst_bytes, g_burst_later, g_burst_k;
static ULONGLONG g_burst_trig_ms, g_burst_end_ms;   /* D1b-6x: 2 s gap between bursts */
static struct pipe_resource *g_burst_rt[ELISH_BURST_MAXRT];
static ULONGLONG g_burst_rt_ms[ELISH_BURST_MAXRT];
static unsigned g_burst_nrt;
static char g_burst_idx[32768];
static int g_burst_idxlen;

static void
ElishBurstIdx(const char *fmt, ...)
{
   if (g_burst_idxlen < 0 || g_burst_idxlen > (int)sizeof g_burst_idx - 400)
      return;
   va_list ap;
   va_start(ap, fmt);
   int n = _vsnprintf(g_burst_idx + g_burst_idxlen, sizeof g_burst_idx - 1 - g_burst_idxlen, fmt, ap);
   va_end(ap);
   if (n > 0)
      g_burst_idxlen += n;
}

static void
ElishBurstIdxWrite(void)
{
   HANDLE f = CreateFileA("C:\\Users\\Public\\elish-b6x-index.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   if (f == INVALID_HANDLE_VALUE)
      return;
   DWORD wr;
   WriteFile(f, g_burst_idx, (DWORD)g_burst_idxlen, &wr, NULL);
   FlushFileBuffers(f);
   CloseHandle(f);
}

/* elish D1b-6y: draw recording reads buffers back after every draw (= a sync + batch split mid-frame),
 * which hid the garbage in 6v/6w; off unless ELISH_DRAWCAP=1 (or the ELISH_DRAWCAP_TEST host bed) */
static bool
ElishDrawcapOn(void)
{
   static int on = -1;
   if (on < 0) {
      char v[8];
      on = (GetEnvironmentVariableA("ELISH_DRAWCAP", v, sizeof v) ||
            GetEnvironmentVariableA("ELISH_DRAWCAP_TEST", v, sizeof v)) ? 1 : 0;
   }
   return on == 1;
}

static bool
ElishBurstTest(void)
{
   static int t = -1;
   if (t < 0) {
      char v[8];
      t = GetEnvironmentVariableA("ELISH_BURST_TEST", v, sizeof v) ? 1 : 0;
   }
   return t == 1;
}

void
ElishBurstNewRt(struct pipe_resource *res)
{
   const bool test = ElishBurstTest();
   if (!res || (!g_burst_dwm && !test) || res->target != PIPE_TEXTURE_2D || res->nr_samples > 1 ||
       !(res->bind & PIPE_BIND_RENDER_TARGET))
      return;
   const ULONGLONG now = GetTickCount64();
   if (!test && now - g_burst_first_ms < 3000)   /* elish D1b-6y: 30 s -> 3 s (6x: Settings opened at +3..8 s) */
      return;
   /* elish D1b-6w: 6v's flyout burst (>= 400x400) was all clean; the garbage comes with the >= 1000x1000
    * work-area / window-sized intermediates (1600x2464, 1626x2490, 1004x1067, 1282x1334 in d1b6v) */
   const bool screen = res->width0 == g_burst_fw && res->height0 == g_burst_fh;
   const bool big = res->width0 >= 1000 && res->height0 >= 1000 && !screen;
   char l[220];
   /* elish D1b-6w: layout of every new >= 400x400 RT (zink: Vulkan subresource layout of turnip's image) */
   static unsigned laylogged;
   if (res->width0 >= 400 && res->height0 >= 400 && laylogged < 60) {
      laylogged++;
      uint64_t stride = 0, offset = 0, mod = 0, lstride = 0;
      struct pipe_screen *scr = res->screen;
      bool okS = false, okO = false, okM = false, okL = false;
      if (scr && scr->resource_get_param) {
         okS = scr->resource_get_param(scr, NULL, res, 0, 0, 0, PIPE_RESOURCE_PARAM_STRIDE, 0, &stride);
         okO = scr->resource_get_param(scr, NULL, res, 0, 0, 0, PIPE_RESOURCE_PARAM_OFFSET, 0, &offset);
         okM = scr->resource_get_param(scr, NULL, res, 0, 0, 0, PIPE_RESOURCE_PARAM_MODIFIER, 0, &mod);
         okL = scr->resource_get_param(scr, NULL, res, 0, 0, 0, PIPE_RESOURCE_PARAM_LAYER_STRIDE, 0, &lstride);
      }
      _snprintf(l, sizeof l - 1,
                "elishumd: D1b-6w: new RT %p %ux%u fmt %d bind 0x%x | stride %llu%s (= %llu px) offset %llu%s size %llu%s mod 0x%llx%s",
                (void *)res, res->width0, res->height0, (int)res->format, res->bind,
                (unsigned long long)stride, okS ? "" : "?", (unsigned long long)(stride / 4), (unsigned long long)offset,
                okO ? "" : "?", (unsigned long long)lstride, okL ? "" : "?", (unsigned long long)mod, okM ? "" : "?");
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
      if (g_burst_state == 1 || g_burst_state == 2)
         ElishBurstIdx("%s\r\n", l + 10);
   }
   if (g_burst_state == 0 && big && (!g_burst_end_ms || now - g_burst_end_ms >= 2000)) {
      g_burst_state = 1;
      g_burst_trig_ms = now;
      g_burst_frame = 0;
      g_burst_nrt = 0;
      if (g_burst_bytes <= (3u << 20))
         g_elish_draw_arm = ElishDrawcapOn();   /* the rest of this frame is recorded too */
      ElishBurstIdx("==== burst %u: pid %lu trigger at %llu ms (DWM first frame %llu ms): new RT %p %ux%u fmt %d bind 0x%x\r\n",
                    g_burst_k, (unsigned long)GetCurrentProcessId(), (unsigned long long)now,
                    (unsigned long long)g_burst_first_ms, (void *)res, res->width0, res->height0,
                    (int)res->format, res->bind);
      _snprintf(l, sizeof l - 1, "elishumd: D1b-6x: burst %u triggered by new RT %ux%u fmt %d", g_burst_k,
                res->width0, res->height0, (int)res->format);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   } else if (g_burst_state == 3 && big && g_burst_later < 10) {
      g_burst_later++;
      _snprintf(l, sizeof l - 1, "elishumd: D1b-6x: later big RT %ux%u fmt %d (all bursts taken)",
                res->width0, res->height0, (int)res->format);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   if ((g_burst_state == 1 || g_burst_state == 2) && g_burst_nrt < ELISH_BURST_MAXRT) {
      pipe_resource_reference(&g_burst_rt[g_burst_nrt], res);
      g_burst_rt_ms[g_burst_nrt] = now;
      ElishBurstIdx("rt %u: %p %ux%u fmt %d bind 0x%x created at +%llu ms (burst frame %u)\r\n", g_burst_nrt,
                    (void *)res, res->width0, res->height0, (int)res->format, res->bind,
                    (unsigned long long)(now - g_burst_trig_ms), g_burst_frame);
      g_burst_nrt++;
   }
}

/* called at the end of every DWM frame (before it goes to the framebuffer); true = burst frame taken */
bool
ElishBurstFrame(struct pipe_context *pipe, struct pipe_resource *frame, bool test)
{
   const ULONGLONG now = GetTickCount64();
   if (!test) {
      g_burst_dwm = true;
      if (!g_burst_first_ms)
         g_burst_first_ms = now;
   }
   if (frame) {
      g_burst_fw = frame->width0;
      g_burst_fh = frame->height0;
   }
   if (g_burst_state != 1 && g_burst_state != 2)
      return false;
   g_burst_state = 2;
   const unsigned i = g_burst_frame++;
   const unsigned K = g_burst_k;
   char path[MAX_PATH], note[120];
   unsigned b = 0;
   if (g_burst_bytes <= (3u << 20)) {
      _snprintf(note, sizeof note - 1, "burst %u frame %u at +%llu ms", K, i,
                (unsigned long long)(now - g_burst_trig_ms));
      note[sizeof note - 1] = 0;
      _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-b6x-b%u-f%02u-draws.txt", K, i);
      path[sizeof path - 1] = 0;
      b = ElishDrawWrite(path, note);
      g_burst_bytes += b;
   } else {
      ElishDrawFrameEnd(false, 0);   /* draw budget used up: drop the records */
   }
   bool saved = false;
   if (frame) {
      _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-b6x-b%u-f%02u-dwm.bmp", K, i);
      path[sizeof path - 1] = 0;
      saved = ElishSaveBmp(pipe, frame, path, false, 3);
   }
   ElishBurstIdx("b%u f%02u +%llu ms draws-bytes %u frame %p %ux%u %s\r\n", K, i,
                 (unsigned long long)(now - g_burst_trig_ms), b, (void *)frame, frame ? frame->width0 : 0,
                 frame ? frame->height0 : 0, saved ? "bmp 1/8" : "-");
   if (i == 2) {
      unsigned rtbytes = 0;   /* <= 3 MB of RT BMPs per burst (4 bursts + rolls under the 32 MiB pick) */
      for (unsigned k = 0; k < g_burst_nrt; k++) {
         struct pipe_resource *r = g_burst_rt[k];
         const bool bigr = r->width0 >= 1000 || r->height0 >= 1000;
         const unsigned est = (r->width0 >> (bigr ? 2 : 1)) * (r->height0 >> (bigr ? 2 : 1)) * 4u;
         if (rtbytes + est > (3u << 20)) {
            ElishBurstIdx("  b%u rt %u: %ux%u skipped (RT BMP budget)\r\n", K, k, r->width0, r->height0);
            continue;
         }
         rtbytes += est;
         _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-b6x-b%u-rt%u-%ux%u-f%d.bmp", K, k,
                   r->width0, r->height0, (int)r->format);
         path[sizeof path - 1] = 0;
         const bool ok = ElishSaveBmp(pipe, r, path, false, bigr ? 2 : 1);
         ElishBurstIdx("  b%u rt %u: %s %s\r\n", K, k, path + 16, ok ? (bigr ? "saved quarter" : "saved half") : "NOT saved");
      }
      /* the window-sized app buffer DWM samples (Settings' shared atlas) */
      if (g_elish_dump_src) {
         struct pipe_resource *a = g_elish_dump_src;
         _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-b6x-b%u-app-%ux%u.bmp", K, a->width0, a->height0);
         path[sizeof path - 1] = 0;
         const bool ok = ElishSaveBmp(pipe, a, path, false, 2);
         ElishBurstIdx("  b%u app buffer %p: %s %s\r\n", K, (void *)a, path + 16, ok ? "saved quarter" : "NOT saved");
      }
   }
   if (g_burst_frame >= ELISH_BURST_FRAMES) {
      g_elish_draw_arm = false;
      for (unsigned k = 0; k < g_burst_nrt; k++)
         pipe_resource_reference(&g_burst_rt[k], NULL);
      g_burst_nrt = 0;
      g_burst_k++;
      g_burst_end_ms = now;
      g_burst_state = g_burst_k >= ELISH_BURST_MAX ? 3 : 0;   /* 0 = the next big RT starts the next burst */
      ElishBurstIdx("burst %u done: %u frames, %u draw bytes so far\r\n", K, g_burst_frame, g_burst_bytes);
      char l[160];
      _snprintf(l, sizeof l - 1, "elishumd: D1b-6x: burst %u done, %u frames, %u draw bytes so far", K,
                g_burst_frame, g_burst_bytes);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   } else {
      g_elish_draw_arm = ElishDrawcapOn() && g_burst_bytes <= (3u << 20);
   }
   ElishBurstIdxWrite();
   return true;
}

static void
ElishFrameDump(struct pipe_context *pipe, struct pipe_resource *frame)
{
   static unsigned n;
   static ULONGLONG first_ms, last_ms;
   static struct { unsigned n; ULONGLONG ms; unsigned dw, dh, aw, ah; } slot[4];
   {  /* elish D1b-6y: frame pacing, every 200 DWM frames: interval min / avg / max, > 50 ms and > 100 ms
       * counts (burst / dump frames included - they are marked by the burst / roll logs) */
      static LARGE_INTEGER freq, prev;
      static double sum, mn = 1e9, mx;
      static unsigned cnt, over50, over100;
      LARGE_INTEGER t;
      if (!freq.QuadPart)
         QueryPerformanceFrequency(&freq);
      QueryPerformanceCounter(&t);
      if (prev.QuadPart) {
         const double ms = (double)(t.QuadPart - prev.QuadPart) * 1000.0 / (double)freq.QuadPart;
         sum += ms;
         mn = MIN2(mn, ms);
         mx = MAX2(mx, ms);
         cnt++;
         over50 += ms > 50.0;
         over100 += ms > 100.0;
         if (cnt == 200) {
            char l[200];
            _snprintf(l, sizeof l - 1,
                      "elishumd: D1b-6y: pacing 200 frames: avg %.1f ms (%.1f fps) min %.1f max %.1f, >50 ms %u, >100 ms %u",
                      sum / cnt, 1000.0 * cnt / sum, mn, mx, over50, over100);
            l[sizeof l - 1] = 0;
            ElishTraceLine(l);
            {  /* elish D1b-6z7: where the frame goes - time inside the UMD's DDI calls vs outside */
               extern unsigned long long ElishSyncUsTotal(void);
               static LONG64 last_ns, last_calls;
               static unsigned long long last_sync;
               const LONG64 ns = g_elish_ddi_ns, calls = g_elish_ddi_calls;
               const unsigned long long sy = ElishSyncUsTotal();
               const double in_ms = (double)(ns - last_ns) / 1e6 / cnt;
               _snprintf(l, sizeof l - 1,
                         "elishumd: D1b-6z7: per frame: %.0f DDI calls, %.2f ms inside the UMD (sync %.2f), %.2f ms outside",
                         (double)(calls - last_calls) / cnt, in_ms, (double)(sy - last_sync) / 1e3 / cnt,
                         sum / cnt - in_ms);
               l[sizeof l - 1] = 0;
               ElishTraceLine(l);
               last_ns = ns;
               last_calls = calls;
               last_sync = sy;
               /* elish D1b-6z8: which entry points, and pipe->flush */
               extern volatile LONG64 g_elish_flush_ns, g_elish_flush_n;
               static LONG64 last_fns, last_fn;
               const LONG64 fns = g_elish_flush_ns, fn = g_elish_flush_n;
               char t8[400];
               ElishDdiTopLine(t8, sizeof t8, cnt);
               ElishTraceLine(t8);
               _snprintf(l, sizeof l - 1, "elishumd: D1b-6z8: pipe->flush %.1f per frame, %.2f ms per frame",
                         (double)(fn - last_fn) / cnt, (double)(fns - last_fns) / 1e6 / cnt);
               l[sizeof l - 1] = 0;
               ElishTraceLine(l);
               last_fns = fns;
               last_fn = fn;            }
            sum = 0;
            mn = 1e9;
            mx = 0;
            cnt = over50 = over100 = 0;
         }
      }
      prev = t;
   }
   if (ElishBurstFrame(pipe, frame, false))   /* elish D1b-6v: burst frames skip the rolling dump */
      return;
   const ULONGLONG now = GetTickCount64();
   if (!first_ms)
      first_ms = now;
   if (now - first_ms < 30000 || (last_ms && now - last_ms < 3000)) {
      /* elish D1b-6u: drop this frame's draw records; arm the capture once a dump is <= 100 ms away,
       * so the frame that gets dumped is the one recorded */
      ElishDrawFrameEnd(false, 0);
      if (now - first_ms >= 29900 && (!last_ms || now - last_ms >= 2900))
         g_elish_draw_arm = ElishDrawcapOn();
      return;
   }
   last_ms = now;
   const unsigned s = n % 4u;
   /* elish D1b-6u: the draws of this frame (recorded when armed), next to its BMPs.  A stale file of an
    * older dump in this slot is not left behind: an unarmed frame writes nothing, so delete-free overwrite
    * only happens when there is data; the header's tick tells which dump it belongs to. */
   ElishDrawFrameEnd(g_elish_draw_arm, s);
   g_elish_draw_arm = false;
   const bool talk = n < 8 || n % 100 == 0;
   char path[MAX_PATH];
   _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-roll-s%u-dwm.bmp", s);
   path[sizeof path - 1] = 0;
   /* elish D1b-6v: quarter size, and no app-buffer dump (room for the burst in the 32 MiB log pick) */
   const bool okd = ElishSaveBmp(pipe, frame, path, talk, 2);
   const bool oka = false;
   slot[s].n = n;
   slot[s].ms = now;
   slot[s].dw = okd ? frame->width0 : 0;
   slot[s].dh = okd ? frame->height0 : 0;
   slot[s].aw = oka ? g_elish_dump_src->width0 : 0;
   slot[s].ah = oka ? g_elish_dump_src->height0 : 0;
   n++;
   HANDLE f = CreateFileA("C:\\Users\\Public\\elish-roll-index.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   if (f != INVALID_HANDLE_VALUE) {
      char t[900];
      int len = _snprintf(t, sizeof t - 1, "pid %lu dumps %u now %llu ms (app buffer opened at %llu ms) frame %u stale-fixes %u other-full-targets %u\r\n",
                          (unsigned long)GetCurrentProcessId(), n, (unsigned long long)now,
                          (unsigned long long)g_elish_dump_trigger_ms, g_frame_serial, g_fix_count, g_other_rt);
      for (unsigned i = 0; i < 4 && len > 0 && len < (int)sizeof t - 100; i++)
         len += _snprintf(t + len, sizeof t - 1 - len, "slot %u: dump #%u at %llu ms (%llu s before now) dwm %ux%u app %ux%u\r\n",
                          i, slot[i].n, (unsigned long long)slot[i].ms,
                          (unsigned long long)((now - slot[i].ms) / 1000), slot[i].dw, slot[i].dh,
                          slot[i].aw, slot[i].ah);
      DWORD wr;
      if (len > 0)
         WriteFile(f, t, (DWORD)len, &wr, NULL);
      FlushFileBuffers(f);   /* elish D1b-6t */
      CloseHandle(f);
   }
}

HRESULT APIENTRY
_Present(DXGI_DDI_ARG_PRESENT *pPresentData)
{

   LOG_ENTRYPOINT();

   struct Device *device = CastDevice(pPresentData->hDevice);
   Resource *pSrcResource = CastResource(pPresentData->hSurfaceToPresent);
   struct pipe_context *pipe = device->pipe;
   struct pipe_resource *res = pSrcResource->resource;
   device->present_serial++;   /* elish D1b-4i: GDI surface mirrors refresh once per frame */
   /* elish D1b-5b: report the full GDI check of the frame that just ended, schedule one every 50 frames */
   if (device->gdi_full_serial && device->present_serial == device->gdi_full_serial + 1) {
      if (g_elish_trace && device->gdi_full_surfaces) {
         static unsigned flogged;
         if (++flogged <= 60) {
            char l[200];
            _snprintf(l, sizeof l - 1, "elishumd: gdi full check frame %u (%s): %u surfaces, %u rows, %u changed rows the normal refresh would have missed, %.1f ms",
                      device->gdi_full_serial, device->gdi_exact > 0 ? "exact mode" : "sampled mode",
                      device->gdi_full_surfaces, device->gdi_full_rows,
                      device->gdi_full_stale, device->gdi_full_ms);
            l[sizeof l - 1] = 0;
            ElishTraceLine(l);
         }
      }
      device->gdi_full_surfaces = device->gdi_full_stale = device->gdi_full_rows = 0;
      device->gdi_full_ms = 0;
   }
   if (device->present_serial % 50 == 0)
      device->gdi_full_serial = device->present_serial;
   /* elish D1b-4j: GDI refresh cost per 200 frames */
   if (g_elish_trace && device->present_serial % 200 == 0 && device->gdi_checks) {
      char l[200];
      _snprintf(l, sizeof l - 1, "elishumd: gdi: last 200 frames: %u refreshes, %u rows uploaded, %.1f ms (%.2f ms/frame), %u surfaces",
                device->gdi_checks, device->gdi_rows, device->gdi_ms, device->gdi_ms / 200.0, device->ngdi);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
      device->gdi_ms = 0;
      device->gdi_checks = device->gdi_rows = 0;
   }

   /* elish D1b-3i: a CPU-renderer (softpipe) device hands over to the GPU once the Adreno works:
    * DEVICEREMOVED makes DWM rebuild its device, and OpenAdapter then picks zink. */
   if (g_elish_trace && ElishScreenIsSoft(pipe->screen)) {
      static unsigned softframes;
      if (++softframes <= 3 || softframes % 100 == 0) {
         char l[96];
         _snprintf(l, sizeof l - 1, "elishumd: CPU-rendered present #%u", softframes);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
      if (ElishGpuBecameAlive()) {
         /* D1b-3k: D1b-3j reported DEVICEREMOVED here; DWM rebuilt its device but then composed
          * only on clock ticks (frozen screen).  In D1b-3i DWM happened to crash right after the
          * handover and the fresh dwm.exe started by winlogon ran normally on the GPU.  So end
          * this dwm.exe: winlogon restarts it within seconds and the new one gets zink at once
          * (its OpenAdapter probe passes).  Other allow-listed processes get DEVICEREMOVED. */
         char exe[MAX_PATH] = "";
         GetModuleFileNameA(NULL, exe, sizeof exe);
         const char *base = strrchr(exe, '\\');
         base = base ? base + 1 : exe;
         if (_stricmp(base, "dwm.exe") == 0) {
            ElishTraceLine("elishumd: GPU is up - ending this dwm.exe so winlogon restarts it on the Adreno");
            TerminateProcess(GetCurrentProcess(), 0xE15D0001u);
         }
         ElishTraceLine("elishumd: GPU is up - reporting DEVICEREMOVED to move onto the Adreno");
         D3D10DDI_HDEVICE hd;
         hd.pDrvPrivate = (void *)device;
         SetError(hd, D3DDDIERR_DEVICEREMOVED);
         return D3DDDIERR_DEVICEREMOVED;
      }
   }

   /* elish D2f: zink ignores the GDI sw winsys (its flush_frontbuffer only presents kopper
    * swapchains), so present here: map the back buffer (zink copies it to a staging buffer and
    * waits for the GPU) and blit it into the window with GDI.  The window comes from the DXGI
    * context, which for this present path is a D3DKMT_PRESENT (as upstream d3d10_gdi.c assumed). */
   pipe->flush(pipe, NULL, 0);

   D3DKMT_PRESENT *kmt = (D3DKMT_PRESENT *)pPresentData->pDXGIContext;
   HWND hWnd = kmt ? kmt->hWindow : NULL;
   static unsigned logged;
   if (logged < (unsigned)(g_elish_trace ? 12 : 3)) {
      logged++;
      DebugPrintf("elishumd: Present ctx %p hWindow %p IsWindow %d format %d %ux%u dst %p flags 0x%x \n",
                  pPresentData->pDXGIContext, (void *)hWnd, hWnd ? IsWindow(hWnd) : 0,
                  (int)res->format, res->width0, res->height0, pPresentData->hDstResource,
                  (unsigned)pPresentData->Flags.Value);
   }
   /* D1b-3j host bed: ELISH_FORCE_FBPRESENT=1 sends every present down DWM's window-less path */
   static int force_fb = -1;
   if (force_fb < 0) {
      char v[4];
      force_fb = GetEnvironmentVariableA("ELISH_FORCE_FBPRESENT", v, sizeof v) ? 1 : 0;
   }
   /* elish D1b-6m: only dwm.exe owns the screen.  D1b-6l let SystemSettings / Taskmgr onto the Adreno and
    * their window-less (composition swap chain) presents went down DWM's framebuffer path below: each app
    * frame was blitted straight into the scanned-out framebuffer over DWM's composition ("花屏更多").
    * Every other process now presents the standard way - pfnPresentCb with the buffer's runtime
    * allocation, after its GPU work is finished - so dxgkrnl hands the buffer to DWM, which composes it.
    * The framebuffer is never touched from here.  ELISH_FORCE_FBPRESENT (host bed) keeps the old path. */
   static int is_dwm = -1;
   if (is_dwm < 0) {
      char exe[MAX_PATH] = "";
      GetModuleFileNameA(NULL, exe, sizeof exe);
      const char *b = strrchr(exe, '\\');
      b = b ? b + 1 : exe;
      is_dwm = _stricmp(b, "dwm.exe") == 0 ? 1 : 0;
   }
   if (!is_dwm && !force_fb && (!hWnd || !IsWindow(hWnd))) {
      ElishStaleResolve(pipe, res, false);
      /* elish D1b-6s/6t: the finished frame -> the shared buffer DWM samples (the app drew into a shadow);
       * other dirty shadows of this device (the XAML atlas) go along */
      if (pSrcResource->shareRes)
         ElishShadowSync(device, pSrcResource);
      struct pipe_fence_handle *fence = NULL;
      pipe->flush(pipe, &fence, 0);
      if (fence) {
         pipe->screen->fence_finish(pipe->screen, NULL, fence, OS_TIMEOUT_INFINITE);
         pipe->screen->fence_reference(pipe->screen, &fence, NULL);
      }
      const UINT alloc = pSrcResource->hShareAlloc ? pSrcResource->hShareAlloc : pSrcResource->hPrimaryAlloc;
      HRESULT hr = S_OK;
      const bool can = alloc && device->pDXGIBaseCallbacks && device->pDXGIBaseCallbacks->pfnPresentCb;
      if (can) {
         DXGIDDICB_PRESENT cb;
         memset(&cb, 0, sizeof cb);
         cb.hSrcAllocation = alloc;
         cb.hDstAllocation = 0;
         cb.pDXGIContext = pPresentData->pDXGIContext;
         cb.hContext = device->hContext;
         cb.BroadcastContextCount = 0;
         hr = device->pDXGIBaseCallbacks->pfnPresentCb(device->hDevice, &cb);
      }
      static unsigned alogged, afail;
      if (alogged < 20 || (FAILED(hr) && afail < 20)) {
         alogged++;
         if (FAILED(hr))
            afail++;
         char l[200];
         _snprintf(l, sizeof l - 1, "elishumd: D1b-6m: app present %ux%u alloc 0x%x (share 0x%x primary 0x%x) flags 0x%x -> %s 0x%08lx",
                   res->width0, res->height0, alloc, pSrcResource->hShareAlloc, pSrcResource->hPrimaryAlloc,
                   (unsigned)pPresentData->Flags.Value, can ? "pfnPresentCb" : "NOTHING (no allocation)",
                   (unsigned long)hr);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
      return S_OK;   /* a refused present only leaves the window stale; never fail the app's device */
   }
   if (!hWnd || !IsWindow(hWnd) || force_fb) {
      if (g_elish_trace)
         ElishBufPresented(res);   /* elish D1b-6p: first, so the check below never copies over this frame */
      ElishStaleResolve(pipe, res, false);   /* elish D1b-6c: presenting a buffer DWM did not draw */
      if (g_elish_trace) {  /* D1b-3e: DWM's output -> framebuffer */
         g_last_present_res = res;   /* D1b-3j: the newest frame, for _RotateResourceIdentities */
         /* D1b-4k: only the rows drawn since this buffer last matched the framebuffer */
         int dy0 = 0, dy1 = (int)res->height0;
         if (!ElishDirtyGet(device, res, &dy0, &dy1)) {
            dy0 = 0;
            dy1 = (int)res->height0;
         }
         if (is_dwm)
            ElishFrameDump(pipe, res);   /* elish D1b-6n */
         if (ElishPresentToFb(pipe, res, dy0, dy1))
            ElishDirtyReset(device, res);
         else
            ElishDirtyForgetAll(device);
         /* D1b-4a: and let dxgkrnl flip to this buffer's runtime primary, so DWM gets its flip
          * completions (vsync with the flipped address) instead of timing out every frame.  The
          * map in ElishPresentToFb already waited for the GPU. */
         if (pSrcResource->hPrimaryAlloc && device->pDXGIBaseCallbacks &&
             device->pDXGIBaseCallbacks->pfnPresentCb) {
            DXGIDDICB_PRESENT cb;
            memset(&cb, 0, sizeof cb);
            cb.hSrcAllocation = pSrcResource->hPrimaryAlloc;
            cb.hDstAllocation = 0;
            cb.pDXGIContext = pPresentData->pDXGIContext;
            cb.hContext = device->hContext;
            cb.BroadcastContextCount = 0;
            HRESULT hr = device->pDXGIBaseCallbacks->pfnPresentCb(device->hDevice, &cb);
            static unsigned plogged, pfail;
            if (plogged < 10 || (FAILED(hr) && pfail < 20)) {
               plogged++;
               if (FAILED(hr))
                  pfail++;
               char l[160];
               _snprintf(l, sizeof l - 1, "elishumd: pfnPresentCb(alloc 0x%x, ctx %p, flags 0x%x) = 0x%08lx",
                         cb.hSrcAllocation, cb.hContext, (unsigned)pPresentData->Flags.Value, (unsigned long)hr);
               l[sizeof l - 1] = 0;
               ElishTraceLine(l);
            }
            if (FAILED(hr))
               return S_OK;   /* the escape copy already showed the frame */
            return hr;
         }
      }
      return S_OK;
   }

   struct pipe_transfer *transfer = NULL;
   struct pipe_box box;
   u_box_2d(0, 0, res->width0, res->height0, &box);
   const uint8_t *map = (const uint8_t *)pipe->texture_map(pipe, res, 0, PIPE_MAP_READ, &box, &transfer);
   if (!map)
      return S_OK;

   const unsigned w = res->width0, h = res->height0;
   const bool swap_rb = res->format == PIPE_FORMAT_R8G8B8A8_UNORM ||
                        res->format == PIPE_FORMAT_R8G8B8X8_UNORM ||
                        res->format == PIPE_FORMAT_R8G8B8A8_SRGB;
   const bool bgra = res->format == PIPE_FORMAT_B8G8R8A8_UNORM ||
                     res->format == PIPE_FORMAT_B8G8R8X8_UNORM ||
                     res->format == PIPE_FORMAT_B8G8R8A8_SRGB;
   if (swap_rb || bgra) {
      /* Copy rows out in bulk first (the map may be uncached GPU memory), swap in system memory. */
      static uint32_t *pixels;
      static size_t pixels_size;
      size_t need = (size_t)w * h * 4;
      if (pixels_size < need) {
         free(pixels);
         pixels = (uint32_t *)malloc(need);
         pixels_size = pixels ? need : 0;
      }
      if (pixels) {
         for (unsigned y = 0; y < h; y++)
            memcpy(pixels + (size_t)y * w, map + (size_t)y * transfer->stride, (size_t)w * 4);
         if (swap_rb) {
            for (size_t i = 0; i < (size_t)w * h; i++) {
               uint32_t v = pixels[i];
               pixels[i] = (v & 0xff00ff00u) | ((v & 0xffu) << 16) | ((v >> 16) & 0xffu);
            }
         }
         BITMAPINFO bmi;
         memset(&bmi, 0, sizeof bmi);
         bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
         bmi.bmiHeader.biWidth = (LONG)w;
         bmi.bmiHeader.biHeight = -(LONG)h;   /* top-down */
         bmi.bmiHeader.biPlanes = 1;
         bmi.bmiHeader.biBitCount = 32;
         bmi.bmiHeader.biCompression = BI_RGB;
         RECT rc;
         GetClientRect(hWnd, &rc);
         HDC hdc = GetDC(hWnd);
         if (hdc) {
            if ((LONG)w == rc.right && (LONG)h == rc.bottom) {
               SetDIBitsToDevice(hdc, 0, 0, w, h, 0, 0, 0, h, pixels, &bmi, DIB_RGB_COLORS);
            } else {
               SetStretchBltMode(hdc, COLORONCOLOR);
               StretchDIBits(hdc, 0, 0, rc.right, rc.bottom, 0, 0, w, h, pixels, &bmi,
                             DIB_RGB_COLORS, SRCCOPY);
            }
            ReleaseDC(hWnd, hdc);
         }
      }
   } else if (logged < 4) {
      logged++;
      DebugPrintf("elishumd: Present: unsupported back buffer format %d\n", (int)res->format);
   }
   pipe->texture_unmap(pipe, transfer);

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * _GetGammaCaps --
 *
 *    Return gamma capabilities.
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
_GetGammaCaps( DXGI_DDI_ARG_GET_GAMMA_CONTROL_CAPS *GetCaps )
{
   LOG_ENTRYPOINT();

   DXGI_GAMMA_CONTROL_CAPABILITIES *pCaps;

   pCaps = GetCaps->pGammaCapabilities;

   pCaps->ScaleAndOffsetSupported = false;
   pCaps->MinConvertedValue = 0.0;
   pCaps->MaxConvertedValue = 1.0;
   pCaps->NumGammaControlPoints = 17;

   for (UINT i = 0; i < pCaps->NumGammaControlPoints; i++) {
      pCaps->ControlPointPositions[i] = (float)i / (float)(pCaps->NumGammaControlPoints - 1);
   }

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * _SetDisplayMode --
 *
 *    Set the resource that is used to scan out to the display.
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
_SetDisplayMode( DXGI_DDI_ARG_SETDISPLAYMODE *SetDisplayMode )
{
   LOG_ENTRYPOINT();

   /* elish D1b-4b: make the resource's runtime primary the scan-out surface (pfnSetDisplayModeCb).
    * In D1b-4a this was a no-op: dxgkrnl switched the VidPN source invisible when DWM made its
    * primaries ("source visible = 0") and never flipped to them - pfnPresentCb returned S_OK but
    * DxgkDdiSetVidPnSourceAddress was never called. */
   Device *pDevice = CastDevice(SetDisplayMode->hDevice);
   Resource *pResource = CastResource(SetDisplayMode->hResource);
   HRESULT hr = S_OK;
   if (pDevice && pResource && pResource->hPrimaryAlloc && pDevice->KTCallbacks.pfnSetDisplayModeCb) {
      D3DDDICB_SETDISPLAYMODE sdm;
      memset(&sdm, 0, sizeof sdm);
      sdm.hPrimaryAllocation = pResource->hPrimaryAlloc;
      hr = pDevice->KTCallbacks.pfnSetDisplayModeCb(pDevice->hDevice, &sdm);
   }
   static unsigned logged;
   if (logged < 12) {
      logged++;
      char l[160];
      _snprintf(l, sizeof l - 1, "elishumd: SetDisplayMode(res %p sub %u alloc 0x%x) -> pfnSetDisplayModeCb = 0x%08lx",
                (void *)pResource, SetDisplayMode->SubResourceIndex,
                pResource ? pResource->hPrimaryAlloc : 0, (unsigned long)hr);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   /* a refusal keeps the D1b-3 behaviour (S_OK, frames by escape) instead of failing DWM */
   return SUCCEEDED(hr) ? hr : S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * _SetResourcePriority --
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
_SetResourcePriority( DXGI_DDI_ARG_SETRESOURCEPRIORITY *SetResourcePriority )
{
   LOG_ENTRYPOINT();

   /* ignore */

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * _QueryResourceResidency --
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
_QueryResourceResidency( DXGI_DDI_ARG_QUERYRESOURCERESIDENCY *QueryResourceResidency )
{
   LOG_ENTRYPOINT();

   for (UINT i = 0; i < QueryResourceResidency->Resources; ++i) {
      QueryResourceResidency->pStatus[i] = DXGI_DDI_RESIDENCY_FULLY_RESIDENT;
   }

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * _RotateResourceIdentities --
 *
 *    Rotate a list of resources by recreating their views with
 *    the updated rotations.
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
_RotateResourceIdentities( DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES *RotateResourceIdentities )
{
   LOG_ENTRYPOINT();

   {  /* D1b-3g: which buffers rotate (a stale back buffer would show as a flash) */
      static unsigned rlogged;
      /* (D1b-3j polish: no more references to the rotation buffers - only logged) */
      if (g_elish_trace && rlogged < 6) {
         rlogged++;
         char l[200];
         UINT n = RotateResourceIdentities->Resources;
         _snprintf(l, sizeof l - 1, "elishumd: rotate %u resources: %p %p %p %p", n,
                   n > 0 ? (void *)CastPipeResource(RotateResourceIdentities->pResources[0]) : NULL,
                   n > 1 ? (void *)CastPipeResource(RotateResourceIdentities->pResources[1]) : NULL,
                   n > 2 ? (void *)CastPipeResource(RotateResourceIdentities->pResources[2]) : NULL,
                   n > 3 ? (void *)CastPipeResource(RotateResourceIdentities->pResources[3]) : NULL);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }

   if (RotateResourceIdentities->Resources <= 1) {
      return S_OK;
   }

   /* elish D1b-4a: the runtime primary allocations rotate with the identities (resource i takes
    * resource i+1's, the last takes the first's), as dxgkrnl tracks them; contents are handled
    * below. */
   {
      UINT n = RotateResourceIdentities->Resources;
      Resource *r0 = CastResource(RotateResourceIdentities->pResources[0]);
      if (r0 && r0->hPrimaryAlloc) {
         UINT first = r0->hPrimaryAlloc;
         for (UINT i = 0; i + 1 < n; i++) {
            Resource *ri = CastResource(RotateResourceIdentities->pResources[i]);
            Resource *rn = CastResource(RotateResourceIdentities->pResources[i + 1]);
            if (ri && rn)
               ri->hPrimaryAlloc = rn->hPrimaryAlloc;
         }
         Resource *rl = CastResource(RotateResourceIdentities->pResources[n - 1]);
         if (rl)
            rl->hPrimaryAlloc = first;
      }
   }

   struct pipe_context *pipe = CastPipeDevice(RotateResourceIdentities->hDevice);
   struct pipe_screen *screen = pipe->screen;

   struct pipe_resource *resource0 = CastPipeResource(RotateResourceIdentities->pResources[0]);

   assert(resource0);
   LOG_UNSUPPORTED(resource0->last_level);

   /* elish D1b-3j: DWM redraws only what changed since the frame it believes each buffer holds;
    * the copy rotation below did not match that and an old frame kept coming back (flicker on every
    * UI change, frame hash c2fbbc3d recurring in D1b-3i).  For the window-less (DWM) swap chain copy
    * the frame just presented into every buffer instead: whatever buffer DWM draws into next holds
    * the newest image, so redrawing any "changed since" region on top of it is always correct. */
   if (g_elish_trace && g_last_present_res) {
      UINT n = RotateResourceIdentities->Resources, k = n;
      for (UINT i = 0; i < n; i++)
         if (CastPipeResource(RotateResourceIdentities->pResources[i]) == g_last_present_res)
            k = i;
      /* elish D1b-6c: the copies are deferred: DWM keeps drawing into the buffer it just presented
       * (the log always showed the same index), so copying 16 MB into each of the other buffers every
       * frame (~2 x 3 ms of GPU) was almost always wasted.  They are only marked stale and copied when
       * something actually reads or draws into them (ElishStaleResolve).  ELISH_ROTATE_COPY=1 = copy at
       * once as before. */
      static int eager = -1;
      if (eager < 0) {
         char v[4];
         /* elish D1b-6d: the lazy path broke the screen on the device (stacked old frames of the
          * Settings open animation; dwm used the "stale" buffers 18-44 times per 200 frames, and a
          * buffer that stays bound across frames, or a copy taken after the source was drawn again,
          * gets the wrong content).  Eager copy is the default again; ELISH_ROTATE_LAZY=1 = lazy. */
         eager = GetEnvironmentVariableA("ELISH_ROTATE_LAZY", v, sizeof v) ? 0 : 1;
      }
      if (k < n && !eager) {
         for (UINT i = 0; i < n; i++) {
            struct pipe_resource *dst = CastPipeResource(RotateResourceIdentities->pResources[i]);
            if (i == k || !dst || dst->width0 != g_last_present_res->width0 ||
                dst->height0 != g_last_present_res->height0 || dst->format != g_last_present_res->format)
               continue;
            ElishStaleMark(pipe, dst, g_last_present_res);
            ElishDirtyReset(CastDevice(RotateResourceIdentities->hDevice), dst);
         }
         ElishStaleForget(g_last_present_res);   /* it IS the newest frame */
         static unsigned dlogged;
         if (dlogged < 3) {
            dlogged++;
            char l[120];
            _snprintf(l, sizeof l - 1, "elishumd: rotate: newest frame (index %u of %u), other buffers marked stale (copy on use)", k, n);
            l[sizeof l - 1] = 0;
            ElishTraceLine(l);
         }
         g_last_present_res = NULL;
         return S_OK;
      }
      if (k < n) {
         struct pipe_box all;
         u_box_3d(0, 0, 0, g_last_present_res->width0, g_last_present_res->height0,
                  g_last_present_res->depth0, &all);
         for (UINT i = 0; i < n; i++) {
            struct pipe_resource *dst = CastPipeResource(RotateResourceIdentities->pResources[i]);
            if (i == k || !dst || dst->width0 != g_last_present_res->width0 ||
                dst->height0 != g_last_present_res->height0 || dst->format != g_last_present_res->format)
               continue;
            pipe->resource_copy_region(pipe, dst, 0, 0, 0, 0, g_last_present_res, 0, &all);
            /* elish D1b-4k: this buffer now holds what the framebuffer shows */
            ElishDirtyReset(CastDevice(RotateResourceIdentities->hDevice), dst);
            if (g_last_present_res == g_newest)
               ElishBufSet(dst, g_frame_serial);   /* elish D1b-6p */
         }
         /* elish D1b-6p: did the copies land?  Sampled hash of every rotated buffer (first 3 rotations,
          * then every 3 s): all equal = yes.  Costs a GPU wait + 3 small reads. */
         {
            static unsigned vcount;
            static ULONGLONG vlast;
            const ULONGLONG now = GetTickCount64();
            if (vcount < 3 || now - vlast >= 3000) {
               vlast = now;
               char l[240];
               int len = _snprintf(l, sizeof l - 1, "elishumd: D1b-6p: rotate check #%u frame %u newest index %u of %u:",
                                   vcount, g_frame_serial, k, n);
               bool same = true;
               uint32_t h0 = 0;
               for (UINT i = 0; i < n && i < 4 && len > 0 && len < (int)sizeof l - 40; i++) {
                  struct pipe_resource *r = CastPipeResource(RotateResourceIdentities->pResources[i]);
                  uint32_t h = 0;
                  if (!r || ElishSampleDark(pipe, r, &h) == ~0u)
                     h = 0;
                  if (i == 0)
                     h0 = h;
                  else if (h != h0)
                     same = false;
                  len += _snprintf(l + len, sizeof l - 1 - len, " %p=%08x", (void *)r, h);
               }
               if (len > 0 && len < (int)sizeof l - 20)
                  _snprintf(l + len, sizeof l - 1 - len, same ? " SAME" : " DIFFER");
               l[sizeof l - 1] = 0;
               if (vcount < 3 || !same || vcount % 20 == 0)
                  ElishTraceLine(l);
               vcount++;
            }
         }
         static unsigned clogged;
         if (clogged < 3) {
            clogged++;
            char l[120];
            _snprintf(l, sizeof l - 1, "elishumd: rotate: newest frame (index %u of %u) copied into all buffers", k, n);
            l[sizeof l - 1] = 0;
            ElishTraceLine(l);
         }
         g_last_present_res = NULL;   /* one use per present: never match a recycled pointer */
         return S_OK;
      }
   }

   ElishDirtyForgetAll(CastDevice(RotateResourceIdentities->hDevice));   /* elish D1b-4k */

   /*
    * XXX: Copying is not very efficient, but it is much simpler than the
    * alternative of recreating all views.
    */

   struct pipe_resource *temp_resource;
   temp_resource = screen->resource_create(screen, resource0);
   assert(temp_resource);
   if (!temp_resource) {
      return E_OUTOFMEMORY;
   }

   struct pipe_box src_box;
   src_box.x = 0;
   src_box.y = 0;
   src_box.z = 0;
   src_box.width  = resource0->width0;
   src_box.height = resource0->height0;
   src_box.depth  = resource0->depth0;

   for (UINT i = 0; i < RotateResourceIdentities->Resources + 1; ++i) {
      struct pipe_resource *src_resource;
      struct pipe_resource *dst_resource;

      if (i < RotateResourceIdentities->Resources) {
         src_resource = CastPipeResource(RotateResourceIdentities->pResources[i]);
      } else {
         src_resource = temp_resource;
      }

      if (i > 0) {
         dst_resource = CastPipeResource(RotateResourceIdentities->pResources[i - 1]);
      } else {
         dst_resource = temp_resource;
      }

      assert(dst_resource);
      assert(src_resource);

      pipe->resource_copy_region(pipe,
                                 dst_resource,
                                 0, // dst_level
                                 0, 0, 0, // dst_x,y,z
                                 src_resource,
                                 0, // src_level
                                 &src_box);
   }

   pipe_resource_reference(&temp_resource, NULL);

   return S_OK;
}


/*
 * ----------------------------------------------------------------------
 *
 * _Blt --
 *
 *    Do a blt between two subresources. Apply MSAA resolve, format
 *    conversion and stretching.
 *
 * ----------------------------------------------------------------------
 */

/*
 * elish D1b-4f: DXGI Blt / Blt1 were no-ops ("unsupported", S_OK).  Since D1b-4b DWM's frames go
 * through real flips; the screen then kept stale content (the Start menu stayed after it was closed),
 * and DXGI copies between presentation surfaces with these DDIs.  Do them with pipe->blit (scaling
 * and format conversion; rotation is not applied - the panel mode is unrotated).
 */
static HRESULT
ElishDxgiBlt(DXGI_DDI_HDEVICE hDevice, DXGI_DDI_HRESOURCE hDst, UINT dstSub,
             UINT dl, UINT dt, UINT dr, UINT db,
             DXGI_DDI_HRESOURCE hSrc, UINT srcSub, const RECT *srcRect, const char *what)
{
   struct pipe_context *pipe = CastPipeDevice(hDevice);
   Resource *pDst = CastResource(hDst);
   Resource *pSrc = CastResource(hSrc);
   static unsigned logged;
   if (!pipe || !pDst || !pSrc || !pDst->resource || !pSrc->resource)
      return S_OK;
   struct pipe_resource *dst = pDst->resource, *src = pSrc->resource;
   ElishDirtyFull(CastDevice(hDevice), dst);   /* elish D1b-4k */
   unsigned dlevel = dstSub % (dst->last_level + 1), dlayer = dstSub / (dst->last_level + 1);
   unsigned slevel = srcSub % (src->last_level + 1), slayer = srcSub / (src->last_level + 1);

   struct pipe_blit_info info;
   memset(&info, 0, sizeof info);
   info.dst.resource = dst;
   info.dst.level = dlevel;
   info.dst.format = dst->format;
   if (dr <= dl || db <= dt) {
      dl = 0; dt = 0;
      dr = u_minify(dst->width0, dlevel);
      db = u_minify(dst->height0, dlevel);
   }
   u_box_3d(dl, dt, dlayer, dr - dl, db - dt, 1, &info.dst.box);
   info.src.resource = src;
   info.src.level = slevel;
   info.src.format = src->format;
   if (srcRect && srcRect->right > srcRect->left && srcRect->bottom > srcRect->top)
      u_box_3d(srcRect->left, srcRect->top, slayer, srcRect->right - srcRect->left,
               srcRect->bottom - srcRect->top, 1, &info.src.box);
   else
      u_box_3d(0, 0, slayer, u_minify(src->width0, slevel), u_minify(src->height0, slevel), 1,
               &info.src.box);
   info.mask = PIPE_MASK_RGBA;
   info.filter = (info.src.box.width == info.dst.box.width &&
                  info.src.box.height == info.dst.box.height) ? PIPE_TEX_FILTER_NEAREST
                                                              : PIPE_TEX_FILTER_LINEAR;
   pipe->blit(pipe, &info);
   if (g_elish_trace && logged < 12) {
      logged++;
      char l[200];
      _snprintf(l, sizeof l - 1, "elishumd: %s src %p %ux%u (%d,%d %dx%d) -> dst %p %ux%u (%u,%u-%u,%u)",
                what, (void *)src, src->width0, src->height0, info.src.box.x, info.src.box.y,
                info.src.box.width, info.src.box.height, (void *)dst, dst->width0, dst->height0,
                dl, dt, dr, db);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   return S_OK;
}

HRESULT APIENTRY
_Blt(DXGI_DDI_ARG_BLT *Blt)
{
   LOG_ENTRYPOINT();
   return ElishDxgiBlt(Blt->hDevice, Blt->hDstResource, Blt->DstSubresource, Blt->DstLeft,
                       Blt->DstTop, Blt->DstRight, Blt->DstBottom, Blt->hSrcResource,
                       Blt->SrcSubresource, NULL, "Blt");
}


/*
 * elish D1b-2b: DXGI 1.2 entries for the D3D11.1 DDI.  Offer/Reclaim keep the
 * memory (never discarded); no multiplane overlays; Blt1 / ResolveSharedResource
 * are logged (unimplemented) so the trace shows if DWM needs them.
 */

HRESULT APIENTRY
_ResolveSharedResource(DXGI_DDI_ARG_RESOLVESHAREDRESOURCE *pResolve)
{
   LOG_ENTRYPOINT();
   return S_OK;
}

HRESULT APIENTRY
_Blt1(DXGI_DDI_ARG_BLT1 *pBlt)
{
   LOG_ENTRYPOINT();
   RECT sr = { (LONG)pBlt->SrcLeft, (LONG)pBlt->SrcTop, (LONG)pBlt->SrcRight, (LONG)pBlt->SrcBottom };
   return ElishDxgiBlt(pBlt->hDevice, pBlt->hDstResource, pBlt->DstSubresource, pBlt->DstLeft,
                       pBlt->DstTop, pBlt->DstRight, pBlt->DstBottom, pBlt->hSrcResource,
                       pBlt->SrcSubresource, &sr, "Blt1");
}

HRESULT APIENTRY
_OfferResources(DXGI_DDI_ARG_OFFERRESOURCES *pOffer)
{
   LOG_ENTRYPOINT();
   return S_OK;
}

HRESULT APIENTRY
_ReclaimResources(DXGI_DDI_ARG_RECLAIMRESOURCES *pReclaim)
{
   LOG_ENTRYPOINT();
   if (pReclaim->pDiscarded) {
      for (UINT i = 0; i < pReclaim->Resources; i++)
         pReclaim->pDiscarded[i] = FALSE;
   }
   return S_OK;
}

HRESULT APIENTRY
_GetMultiplaneOverlayCaps(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYCAPS *pCaps)
{
   LOG_ENTRYPOINT();
   memset(&pCaps->MultiplaneOverlayCaps, 0, sizeof pCaps->MultiplaneOverlayCaps);
   return S_OK;
}

HRESULT APIENTRY
_GetMultiplaneOverlayFilterRange(void *p)
{
   LOG_UNSUPPORTED_ENTRYPOINT();
   return E_NOTIMPL;
}

HRESULT APIENTRY
_CheckMultiplaneOverlaySupport(DXGI_DDI_ARG_CHECKMULTIPLANEOVERLAYSUPPORT *pCheck)
{
   LOG_ENTRYPOINT();
   pCheck->Supported = FALSE;
   return S_OK;
}

HRESULT APIENTRY
_PresentMultiplaneOverlay(DXGI_DDI_ARG_PRESENTMULTIPLANEOVERLAY *pPresent)
{
   LOG_UNSUPPORTED_ENTRYPOINT();
   return E_NOTIMPL;
}


/*
 * elish D1b-2c: DXGI 1.3 / 1.4 entries (WDDM 2.0 DDI).  Present1 (flip model, several
 * surfaces) goes through the same path as Present with the first surface.
 */

HRESULT APIENTRY
_GetMultiplaneOverlayGroupCaps(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYGROUPCAPS *pCaps)
{
   LOG_ENTRYPOINT();
   memset(&pCaps->MultiplaneOverlayGroupCaps, 0, sizeof pCaps->MultiplaneOverlayGroupCaps);
   return S_OK;
}

HRESULT APIENTRY
_Present1(DXGI_DDI_ARG_PRESENT1 *p)
{
   LOG_ENTRYPOINT();
   static unsigned logged;
   if (logged < (unsigned)(g_elish_trace ? 12 : 2)) {
      logged++;
      DebugPrintf("elishumd: Present1 surfaces %u dst %p flags 0x%x interval %u dirty %u\n",
                  p->SurfacesToPresent, p->hDstResource, (unsigned)p->Flags.Value,
                  (unsigned)p->FlipInterval, p->DirtyRects);
   }
   if (!p->phSurfacesToPresent || p->SurfacesToPresent == 0)
      return S_OK;
   DXGI_DDI_ARG_PRESENT a;
   memset(&a, 0, sizeof a);
   a.hDevice = p->hDevice;
   a.hSurfaceToPresent = p->phSurfacesToPresent[0].hSurface;
   a.SrcSubResourceIndex = p->phSurfacesToPresent[0].SubResourceIndex;
   a.hDstResource = p->hDstResource;
   a.DstSubResourceIndex = p->DstSubResourceIndex;
   a.pDXGIContext = p->pDXGIContext;
   a.Flags = p->Flags;
   a.FlipInterval = p->FlipInterval;
   return _Present(&a);
}

HRESULT APIENTRY
_CheckPresentDurationSupport(DXGI_DDI_ARG_CHECKPRESENTDURATIONSUPPORT *p)
{
   LOG_ENTRYPOINT();
   p->ClosestSmallerDuration = 0;   /* no custom present durations */
   p->ClosestLargerDuration = 0;
   return S_OK;
}

HRESULT APIENTRY
_TrimResidencySet(DXGI_DDI_ARG_TRIMRESIDENCYSET *p)
{
   LOG_ENTRYPOINT();
   return S_OK;
}

HRESULT APIENTRY
_CheckMultiplaneOverlayColorSpaceSupport(DXGI_DDI_ARG_CHECKMULTIPLANEOVERLAYCOLORSPACESUPPORT *p)
{
   LOG_ENTRYPOINT();
   p->Supported = FALSE;
   return S_OK;
}

HRESULT APIENTRY
_PresentMultiplaneOverlay1(DXGI_DDI_ARG_PRESENTMULTIPLANEOVERLAY1 *p)
{
   LOG_UNSUPPORTED_ENTRYPOINT();
   return E_NOTIMPL;
}
