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
 * Draw.h --
 *    Functions that render 3D primitives.
 */


#include "Draw.h"
#include "State.h"
#include "Shader.h"

#include "Debug.h"

#include "util/u_draw.h"
#include "util/u_memory.h"
#include "util/u_inlines.h"
#include "util/format/u_format.h"

#include <stdarg.h>
#include <stdio.h>
#include <windows.h>

/*
 * elish D1b-6u (2026-11-27): draw capture of the frames DWM dumps.  D1b-6t's dumps show DWM's own
 * composition garbled (a wallpaper-like image smeared diagonally over Settings' content rows) while the
 * calendar / notification flyout is open; Settings' buffers are fine.  To find the draw that does it,
 * the frame that gets dumped records every draw: topology, counts, index buffer, vertex buffers and
 * layout, render target, viewport / scissor, shaders, pixel-shader views, VS constant buffer 0 (32
 * floats) and the first vertices as the input assembler reads them.  ElishFrameDump (DxgiFns.cpp) arms
 * the capture ~100 ms before a dump is due; the records of the dumped frame are written next to the BMPs
 * as C:\Users\Public\elish-roll-s<slot>-draws.txt.  Records are taken right after draw_vbo, so dynamic
 * buffers still hold what that draw used.
 */
bool g_elish_draw_arm = getenv("ELISH_DRAWCAP_TEST") != NULL;   /* host bed: armed from the start */

/*
 * elish D1b-6z (2026-11-28): brute-force sync.  6u-6y showed the garbage only appears when DWM runs
 * without a CPU/GPU sync mid-frame (draw capture's buffer reads hid it).  Suspect: a dynamic VB/CB
 * written by the CPU (NOOVERWRITE / DISCARD maps) while the GPU still reads the previous contents.
 * So in dwm.exe every draw is flushed and waited for before the next API call can touch a buffer.
 * ELISH_SYNCDRAW=0 = off, =all = every process (host bed).  Slow on purpose: first prove the cause.
 */
#include "pipe/p_screen.h"
#include "util/os_time.h"

/*
 * elish D1b-6z2: 6z (sync after every draw) removed the garbage but is slow.  Narrowed: sync only right
 * before the CPU writes into a resource (ResourceMap with write, UpdateSubresourceUP), and only when this
 * context drew since its last sync.  ELISH_SYNC=draw = 6z behaviour, =map = 6z2 (dwm default), =0 = off;
 * ELISH_SYNC_ALL=1 = every process (host bed).
 */
static int
ElishSyncMode(void)   /* 0 off, 1 per draw, 2 before CPU writes */
{
   static int mode = -1;
   if (mode < 0) {
      char v[8] = "", a[4] = "";
      GetEnvironmentVariableA("ELISH_SYNC", v, sizeof v);
      bool all = GetEnvironmentVariableA("ELISH_SYNC_ALL", a, sizeof a) && a[0] == '1';
#if defined(__x86_64__) || defined(_M_X64)
      /* elish S1: x64 programs (games) on the tablet get the same CPU-write syncs as dwm */
      {
         typedef BOOL (WINAPI *PFN_ISWOW64PROCESS2)(HANDLE, USHORT *, USHORT *);
         HMODULE k32 = GetModuleHandleA("kernel32.dll");
         PFN_ISWOW64PROCESS2 iw2 = k32 ? (PFN_ISWOW64PROCESS2)(void *)GetProcAddress(k32, "IsWow64Process2") : NULL;
         USHORT pm = 0, nm = 0;
         if (iw2 && iw2(GetCurrentProcess(), &pm, &nm) && nm == 0xAA64)
            all = true;
      }
#endif
      char exe[MAX_PATH] = "";
      GetModuleFileNameA(NULL, exe, sizeof exe);
      const char *b = strrchr(exe, '\\');
      b = b ? b + 1 : exe;
      if (!all && _stricmp(b, "dwm.exe") != 0)
         mode = 0;
      else if (v[0] == '0')
         mode = 0;
      else if (!_stricmp(v, "draw"))
         mode = 1;
      else
         mode = 2;
      DebugPrintf("elishumd: D1b-6z2: sync mode %d (%s)\n", mode,
                  mode == 0 ? "off" : mode == 1 ? "every draw" : "before CPU writes");
   }
   return mode;
}

static struct pipe_context *g_sync_pipe[8];
static unsigned g_sync_pending[8];
static unsigned long long g_sync_n, g_sync_skip, g_sync_us;
unsigned long long ElishSyncUsTotal(void) { return g_sync_us; }   /* elish D1b-6z7 */

static unsigned *
ElishSyncSlot(struct pipe_context *pipe)
{
   for (unsigned i = 0; i < 8; i++)
      if (g_sync_pipe[i] == pipe)
         return &g_sync_pending[i];
   for (unsigned i = 0; i < 8; i++)
      if (!g_sync_pipe[i]) {
         g_sync_pipe[i] = pipe;
         return &g_sync_pending[i];
      }
   return NULL;   /* table full: always sync */
}

static void
ElishSyncNow(struct pipe_context *pipe)
{
   struct pipe_screen *screen = pipe->screen;
   struct pipe_fence_handle *fence = NULL;
   const int64_t t0 = os_time_get_nano();
   pipe->flush(pipe, &fence, 0);
   if (fence) {
      screen->fence_finish(screen, NULL, fence, OS_TIMEOUT_INFINITE);
      screen->fence_reference(screen, &fence, NULL);
   }
   g_sync_us += (unsigned long long)((os_time_get_nano() - t0) / 1000);
   if (++g_sync_n % 2000 == 0)
      DebugPrintf("elishumd: D1b-6z2: %llu syncs (%llu skipped, no draw since), avg %llu us\n", g_sync_n,
                  g_sync_skip, g_sync_us / g_sync_n);
}

static void
ElishSyncDraw(Device *pDevice)
{
   const int mode = ElishSyncMode();
   if (mode == 1) {
      ElishSyncNow(pDevice->pipe);
   } else if (mode == 2) {
      unsigned *p = ElishSyncSlot(pDevice->pipe);
      if (p)
         (*p)++;
   }
}

/* elish D1b-6z5 (2026-11-28): which kind of CPU write needs the sync?  Counted per kind; buffer maps
 * with WRITE_NOOVERWRITE no longer sync (the D3D contract: the app writes only ranges no queued draw
 * reads).  ELISH_SYNC_NOOVERWRITE=1 = sync them again (6z2). */
static unsigned long long g_kind_sync[5], g_kind_skip[5], g_kind_free[5];

void
ElishSyncCpuWrite(struct pipe_context *pipe, unsigned kind)
{
   if (ElishSyncMode() != 2)
      return;
   if (kind > 4)
      kind = 0;
   static int sync_noov = -1, sync_upd = -1;
   if (sync_noov < 0) {
      char v[4] = "";
      sync_noov = GetEnvironmentVariableA("ELISH_SYNC_NOOVERWRITE", v, sizeof v) && v[0] == '1' ? 1 : 0;
      v[0] = 0;
      /* elish D1b-6z6: UpdateSubresourceUP into buffers (84% of 6z5's syncs) not synced either;
       * ELISH_SYNC_UPDATEBUF=1 = sync them again */
      sync_upd = GetEnvironmentVariableA("ELISH_SYNC_UPDATEBUF", v, sizeof v) && v[0] == '1' ? 1 : 0;
      DebugPrintf("elishumd: D1b-6z6: NOOVERWRITE maps %s, buffer UpdateSubresource %s\n",
                  sync_noov ? "synced" : "NOT synced", sync_upd ? "synced" : "NOT synced");
   }
   unsigned *p = ElishSyncSlot(pipe);
   if ((kind == 2 && !sync_noov) || (kind == 3 && !sync_upd)) {
      if (++g_kind_free[kind] % 20000 == 0)
         DebugPrintf("elishumd: D1b-6z6: free writes nooverwrite %llu, update-buf %llu; syncs discard %llu, update-tex %llu, map %llu\n",
                     g_kind_free[2], g_kind_free[3], g_kind_sync[1], g_kind_sync[4], g_kind_sync[0]);
      return;   /* pending count stays: the next other write still syncs */
   }
   if (p && !*p) {
      g_sync_skip++;
      g_kind_skip[kind]++;
      return;
   }
   g_kind_sync[kind]++;
   ElishSyncNow(pipe);
   if (p)
      *p = 0;
   if (g_sync_n % 2000 == 0)
      DebugPrintf("elishumd: D1b-6z5: by kind sync/skip/free: map %llu/%llu, discard %llu/%llu, nooverwrite %llu/%llu/%llu, "
                  "update-buf %llu/%llu/%llu, update-tex %llu/%llu\n",
                  g_kind_sync[0], g_kind_skip[0], g_kind_sync[1], g_kind_skip[1], g_kind_sync[2], g_kind_skip[2],
                  g_kind_free[2], g_kind_sync[3], g_kind_skip[3], g_kind_free[3], g_kind_sync[4], g_kind_skip[4]);
}static char *g_drawbuf;
static size_t g_drawlen;
static unsigned g_ndraw;
#define ELISH_DRAWBUF (1u << 20)   /* per dumped frame; 4 slots go into the WinPE log text */

static void
dr_printf(const char *fmt, ...)
{
   if (!g_drawbuf) {
      g_drawbuf = (char *)malloc(ELISH_DRAWBUF);
      g_drawlen = 0;
   }
   if (!g_drawbuf || g_drawlen > ELISH_DRAWBUF - 2048)
      return;
   va_list ap;
   va_start(ap, fmt);
   int n = _vsnprintf(g_drawbuf + g_drawlen, ELISH_DRAWBUF - g_drawlen - 1, fmt, ap);
   va_end(ap);
   if (n > 0)
      g_drawlen += (size_t)n;
}

static bool
dr_read(struct pipe_context *pipe, struct pipe_resource *res, unsigned off, unsigned size, void *dst)
{
   if (!res || res->target != PIPE_BUFFER || off >= res->width0 || !size)
      return false;
   if (size > res->width0 - off)
      size = res->width0 - off;
   memset(dst, 0, size);
   pipe_buffer_read(pipe, res, off, size, dst);
   return true;
}

static void
dr_value(struct pipe_context *pipe, struct pipe_resource *res, unsigned off, enum pipe_format fmt)
{
   unsigned bs = util_format_get_blocksize(fmt);
   if (bs == 0 || bs > 16)
      bs = 16;
   uint32_t v[4] = {0, 0, 0, 0};
   if (!dr_read(pipe, res, off, bs, v)) {
      dr_printf(" (oob @%u)", off);
      return;
   }
   const bool flt = util_format_is_float(fmt) && bs % 4 == 0;
   dr_printf(" [");
   for (unsigned c = 0; c < (bs + 3) / 4; c++) {
      if (flt) {
         float f;
         memcpy(&f, &v[c], 4);
         dr_printf("%s%.5g", c ? " " : "", f);
      } else {
         dr_printf("%s%08x", c ? " " : "", v[c]);
      }
   }
   dr_printf("]");
}

void
ElishDrawRec(Device *pDevice, const char *kind, unsigned count, unsigned start, int base,
             unsigned instances, unsigned start_instance)
{
   if (!g_elish_draw_arm || g_ndraw >= 1500)
      return;
   struct pipe_context *pipe = pDevice->pipe;
   const unsigned n = g_ndraw++;
   const bool indexed = kind[1] == 'I';
   dr_printf("#%u dev %p %s prim %d count %u start %u base %d inst %u+%u\r\n", n, (void *)pDevice, kind,
             (int)pDevice->primitive, count, start, base, instances, start_instance);
   const struct pipe_framebuffer_state *fb = &pDevice->fb;
   dr_printf("  rt:");
   for (unsigned i = 0; i < fb->nr_cbufs && i < 2; i++) {
      const struct pipe_surface *s = &fb->cbufs[i];
      if (s->texture)
         dr_printf(" [%u] %p %ux%u fmt %d lvl %u", i, (void *)s->texture, s->texture->width0,
                   s->texture->height0, (int)s->format, s->level);
   }
   if (fb->zsbuf.texture)
      dr_printf(" zs %p %ux%u fmt %d", (void *)fb->zsbuf.texture, fb->zsbuf.texture->width0,
                fb->zsbuf.texture->height0, (int)fb->zsbuf.format);
   dr_printf(" fb %ux%u | vp x %.1f..%.1f y %.1f..%.1f | sc %s x %d..%d y %d..%d\r\n", fb->width, fb->height,
             pDevice->vp_x0, pDevice->vp_x1, pDevice->vp_y0, pDevice->vp_y1, pDevice->rs_scissor ? "on" : "off",
             pDevice->sc_x0, pDevice->sc_x1, pDevice->sc_y0, pDevice->sc_y1);
   dr_printf("  vs %p ps %p gs %p | ps views:", pDevice->bound_vs_handle, pDevice->bound_fs_handle,
             pDevice->bound_gs_handle);
   for (unsigned i = 0; i < 4; i++) {
      const struct pipe_sampler_view *v = pDevice->sampler_views[MESA_SHADER_FRAGMENT][i];
      if (v && v->texture)
         dr_printf(" [%u] %p %ux%u fmt %d view %d lvl %u-%u", i, (void *)v->texture, v->texture->width0,
                   v->texture->height0, (int)v->texture->format, (int)v->format,
                   v->texture->target == PIPE_BUFFER ? 0 : v->u.tex.first_level,
                   v->texture->target == PIPE_BUFFER ? 0 : v->u.tex.last_level);
   }
   dr_printf("\r\n");

   /* input layout and vertex buffers */
   const struct cso_velems_state *ve = pDevice->element_layout ? &pDevice->element_layout->state : NULL;
   const unsigned nve = ve ? MIN2(ve->count, 6u) : 0;
   dr_printf("  layout:");
   for (unsigned e = 0; e < nve; e++) {
      const struct pipe_vertex_element *el = &ve->velems[e];
      dr_printf(" e%u vb%u +%u %s div %u", e, el->vertex_buffer_index, el->src_offset,
                util_format_short_name((enum pipe_format)el->src_format), el->instance_divisor);
   }
   dr_printf(" | vbs:");
   for (unsigned b = 0; b < 4; b++) {
      const struct pipe_vertex_buffer *vb = &pDevice->vertex_buffers[b];
      if (vb->buffer.resource && !vb->is_user_buffer)
         dr_printf(" vb%u %p size %u off %u stride %u", b, (void *)vb->buffer.resource,
                   vb->buffer.resource->width0, vb->buffer_offset, pDevice->vertex_strides[b]);
   }
   if (indexed && pDevice->index_buffer)
      dr_printf(" | ib %p size %u isz %u ib_off %u restart %08x", (void *)pDevice->index_buffer,
                pDevice->index_buffer->width0, pDevice->index_size, pDevice->ib_offset, pDevice->restart_index);
   dr_printf("\r\n");

   /* VS constant buffer 0, first 32 floats */
   if (pDevice->vs_cb0 && pDevice->vs_cb0->target == PIPE_BUFFER) {
      float cbv[32];
      unsigned sz = MIN2(pDevice->vs_cb0_size, (unsigned)sizeof cbv);
      if (dr_read(pipe, pDevice->vs_cb0, pDevice->vs_cb0_off, sz, cbv)) {
         dr_printf("  vs cb0 %p off %u size %u:", (void *)pDevice->vs_cb0, pDevice->vs_cb0_off, pDevice->vs_cb0_size);
         for (unsigned i = 0; i < sz / 4; i++)
            dr_printf("%s%.5g", i % 4 ? " " : (i ? " | " : " "), cbv[i]);
         dr_printf("\r\n");
      }
   }

   /* the first vertices: indices first for indexed draws */
   int verts[6];
   unsigned nv = MIN2(count, 6u);
   if (indexed && pDevice->index_buffer && (pDevice->index_size == 2 || pDevice->index_size == 4)) {
      uint32_t raw[6] = {0};
      uint16_t raw16[6] = {0};
      const unsigned isz = pDevice->index_size;
      const unsigned off = pDevice->ib_offset + start * isz;
      bool ok = isz == 2 ? dr_read(pipe, pDevice->index_buffer, off, nv * 2, raw16)
                         : dr_read(pipe, pDevice->index_buffer, off, nv * 4, raw);
      dr_printf("  idx:");
      for (unsigned k = 0; k < nv; k++) {
         uint32_t ix = isz == 2 ? raw16[k] : raw[k];
         verts[k] = (int)ix + base;
         dr_printf(" %u", ix);
      }
      if (!ok)
         dr_printf(" (oob)");
      dr_printf("\r\n");
   } else {
      for (unsigned k = 0; k < nv; k++)
         verts[k] = (int)(start + k);
   }
   for (unsigned k = 0; k < MIN2(nv, 4u); k++) {
      dr_printf("  v%d:", verts[k]);
      for (unsigned e = 0; e < nve; e++) {
         const struct pipe_vertex_element *el = &ve->velems[e];
         const struct pipe_vertex_buffer *vb = &pDevice->vertex_buffers[el->vertex_buffer_index];
         if (!vb->buffer.resource || vb->is_user_buffer) {
            dr_printf(" e%u -", e);
            continue;
         }
         const unsigned stride = pDevice->vertex_strides[el->vertex_buffer_index];
         const long long idx = el->instance_divisor ? (long long)start_instance : (long long)verts[k];
         if (idx < 0) {
            dr_printf(" e%u neg", e);
            continue;
         }
         const unsigned long long off = vb->buffer_offset + (unsigned long long)idx * stride + el->src_offset;
         dr_printf(" e%u", e);
         if (off > 0xffffffffull)
            dr_printf(" (oob)");
         else
            dr_value(pipe, vb->buffer.resource, (unsigned)off, (enum pipe_format)el->src_format);
      }
      dr_printf("\r\n");
   }
}

/* elish D1b-6v: header + records to path (header only when nothing was recorded), then reset */
unsigned
ElishDrawWrite(const char *path, const char *note)
{
   unsigned bytes = 0;
   HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   if (f != INVALID_HANDLE_VALUE) {
      char h[300];
      int len = _snprintf(h, sizeof h - 1, "pid %lu tick %llu draws %u bytes %u%s%s%s\r\n",
                          (unsigned long)GetCurrentProcessId(), (unsigned long long)GetTickCount64(),
                          g_ndraw, (unsigned)g_drawlen, g_drawlen > ELISH_DRAWBUF - 2048 ? " TRUNCATED" : "",
                          note ? " | " : "", note ? note : "");
      DWORD wr;
      if (len > 0) {
         WriteFile(f, h, (DWORD)len, &wr, NULL);
         bytes += (unsigned)len;
      }
      if (g_drawbuf && g_drawlen) {
         WriteFile(f, g_drawbuf, (DWORD)g_drawlen, &wr, NULL);
         bytes += (unsigned)g_drawlen;
      }
      FlushFileBuffers(f);
      CloseHandle(f);
   }
   g_drawlen = 0;
   g_ndraw = 0;
   return bytes;
}

void
ElishDrawFrameEnd(bool dumped, unsigned slot)
{
   if (dumped && g_drawbuf && g_drawlen) {
      char path[MAX_PATH];
      _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-roll-s%u-draws.txt", slot);
      path[sizeof path - 1] = 0;
      ElishDrawWrite(path, NULL);
      return;
   }
   g_drawlen = 0;
   g_ndraw = 0;
}

static unsigned
ClampedUAdd(unsigned a,
            unsigned b)
{
   unsigned c = a + b;
   if (c < a) {
      return 0xffffffff;
   }
   return c;
}


/* stride is required in order to set the element data */
static void
update_velems(Device *pDevice)
{
   /* elish D2e: with no input layout ever set, velems_changed is never raised (the runtime
    * filters a NULL IaSetInputLayout when the layout is already NULL), so also come here when
    * no layout is bound; cso drops the repeated identical empty bind. */
   if (!pDevice->velems_changed && pDevice->element_layout)
      return;

   if(pDevice->element_layout) {
      struct cso_velems_state *state = &pDevice->element_layout->state;
      for (unsigned i = 0; i < state->count; i++)
         state->velems[i].src_stride = pDevice->vertex_strides[state->velems[i].vertex_buffer_index];
      cso_set_vertex_elements(pDevice->cso, state);
   } else {
      /* elish D2e: D3D allows drawing with no input layout (vertices made from SV_VertexID).
       * Bind an empty vertex-elements state rather than none: zink dereferences its element
       * state in draws (zink_bind_vertex_buffers_internal crashed on NULL, host test bed). */
      static struct cso_velems_state empty_velems;
      cso_set_vertex_elements(pDevice->cso, &empty_velems);
   }

   pDevice->velems_changed = false;
}

/*
 * We have to resolve the stream output state for empty geometry shaders.
 * In particular we've remapped the output indices when translating the
 * shaders so now the register_index variables in the stream output
 * state are incorrect and we need to remap them back to the correct
 * state.
 */
static void
ResolveState(Device *pDevice)
{
   if (pDevice->bound_empty_gs && pDevice->bound_vs &&
       pDevice->bound_vs->state.tokens) {
      Shader *gs = pDevice->bound_empty_gs;
      Shader *vs = pDevice->bound_vs;
      bool remapped = false;
      struct pipe_context *pipe = pDevice->pipe;
      if (!gs->output_resolved) {
         for (unsigned i = 0; i < gs->state.stream_output.num_outputs; ++i) {
            unsigned mapping =
               ShaderFindOutputMapping(vs, gs->state.stream_output.output[i].register_index);
            if (mapping != gs->state.stream_output.output[i].register_index) {
               gs->state.stream_output.output[i].register_index = mapping;
               remapped = true;
            }
         }
         if (remapped) {
            if (pDevice->bound_gs_handle == gs->handle) {   /* D1b-3i: unbind before delete */
               pipe->bind_gs_state(pipe, NULL);
               pDevice->bound_gs_handle = NULL;
            }
            pipe->delete_gs_state(pipe, gs->handle);
            gs->handle = pipe->create_gs_state(pipe, &gs->state);
         }
         gs->output_resolved = true;
      }
      pDevice->bound_gs_handle = gs->handle;   /* D1b-3i */
      pipe->bind_gs_state(pipe, gs->handle);
   }
   update_velems(pDevice);
   UpdateTessellation(pDevice);   /* elish D2i */

   if (pDevice->vbuffers_changed) {
      cso_set_vertex_buffers(pDevice->cso, PIPE_MAX_ATTRIBS, pDevice->vertex_buffers);
      pDevice->vbuffers_changed = false;
   }
   ElishDirtyDraw(pDevice);   /* elish D1b-4k: every draw comes through here */
}


static struct pipe_resource *
create_null_index_buffer(struct pipe_context *ctx, uint num_indices,
                         unsigned *restart_index, unsigned *index_size,
                         unsigned *ib_offset)
{
   unsigned buf_size = num_indices * sizeof(unsigned);
   unsigned *buf = (unsigned*)MALLOC(buf_size);
   struct pipe_resource *ibuf;

   memset(buf, 0, buf_size);

   ibuf = pipe_buffer_create_with_data(ctx,
                                       PIPE_BIND_INDEX_BUFFER,
                                       PIPE_USAGE_IMMUTABLE,
                                       buf_size, buf);
   *index_size = 4;
   *restart_index = 0xffffffff;
   *ib_offset = 0;

   FREE(buf);

   return ibuf;
}

/*
 * ----------------------------------------------------------------------
 *
 * Draw --
 *
 *    The Draw function draws nonindexed primitives.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
Draw(D3D10DDI_HDEVICE hDevice,   // IN
     UINT VertexCount,           // IN
     UINT StartVertexLocation)   // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);

   ResolveState(pDevice);

   assert(pDevice->primitive < MESA_PRIM_COUNT);
   util_draw_arrays(pDevice->pipe,
                    pDevice->primitive,
                    StartVertexLocation,
                    VertexCount);
   if (g_elish_draw_arm)   /* elish D1b-6u */
      ElishDrawRec(pDevice, "D", VertexCount, StartVertexLocation, 0, 1, 0);
   ElishSyncDraw(pDevice);   /* elish D1b-6z */
}


/*
 * ----------------------------------------------------------------------
 *
 * DrawIndexed --
 *
 *    The DrawIndexed function draws indexed primitives.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
DrawIndexed(D3D10DDI_HDEVICE hDevice,  // IN
            UINT IndexCount,           // IN
            UINT StartIndexLocation,   // IN
            INT BaseVertexLocation)    // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   struct pipe_draw_info info;
   struct pipe_draw_start_count_bias draw;
   struct pipe_resource *null_ib = NULL;
   unsigned restart_index = pDevice->restart_index;
   unsigned index_size = pDevice->index_size;
   unsigned ib_offset = pDevice->ib_offset;

   assert(pDevice->primitive < MESA_PRIM_COUNT);

   /* XXX I don't think draw still needs this? */
   if (!pDevice->index_buffer) {
      null_ib =
         create_null_index_buffer(pDevice->pipe,
                                  StartIndexLocation + IndexCount,
                                  &restart_index, &index_size, &ib_offset);
   }

   ResolveState(pDevice);

   util_draw_init_info(&info);
   info.index_size = index_size;
   info.mode = pDevice->primitive;
   draw.start = ClampedUAdd(StartIndexLocation, ib_offset / index_size);
   draw.count = IndexCount;
   info.index.resource = null_ib ? null_ib : pDevice->index_buffer;
   draw.index_bias = BaseVertexLocation;
   info.primitive_restart = true;
   info.restart_index = restart_index;

   pDevice->pipe->draw_vbo(pDevice->pipe, &info, 0, NULL, &draw, 1);
   if (g_elish_draw_arm)   /* elish D1b-6u */
      ElishDrawRec(pDevice, null_ib ? "DI-nullib" : "DI", IndexCount, StartIndexLocation, BaseVertexLocation, 1, 0);
   ElishSyncDraw(pDevice);   /* elish D1b-6z */

   if (null_ib) {
      pipe_resource_reference(&null_ib, NULL);
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * DrawInstanced --
 *
 *    The DrawInstanced function draws particular instances
 *    of nonindexed primitives.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
DrawInstanced(D3D10DDI_HDEVICE hDevice,      // IN
              UINT VertexCountPerInstance,   // IN
              UINT InstanceCount,            // IN
              UINT StartVertexLocation,      // IN
              UINT StartInstanceLocation)    // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);

   if (!InstanceCount) {
      return;
   }

   ResolveState(pDevice);

   assert(pDevice->primitive < MESA_PRIM_COUNT);
   util_draw_arrays_instanced(pDevice->pipe,
                              pDevice->primitive,
                              StartVertexLocation,
                              VertexCountPerInstance,
                              StartInstanceLocation,
                              InstanceCount);
   if (g_elish_draw_arm)   /* elish D1b-6u */
      ElishDrawRec(pDevice, "Dinst", VertexCountPerInstance, StartVertexLocation, 0, InstanceCount,
                   StartInstanceLocation);
   ElishSyncDraw(pDevice);   /* elish D1b-6z */
}


/*
 * ----------------------------------------------------------------------
 *
 * DrawIndexedInstanced --
 *
 *    The DrawIndexedInstanced function draws particular
 *    instances of indexed primitives.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
DrawIndexedInstanced(D3D10DDI_HDEVICE hDevice,   // IN
                     UINT IndexCountPerInstance, // IN
                     UINT InstanceCount,         // IN
                     UINT StartIndexLocation,    // IN
                     INT BaseVertexLocation,     // IN
                     UINT StartInstanceLocation) // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   struct pipe_draw_info info;
   struct pipe_draw_start_count_bias draw;
   struct pipe_resource *null_ib = NULL;
   unsigned restart_index = pDevice->restart_index;
   unsigned index_size = pDevice->index_size;
   unsigned ib_offset = pDevice->ib_offset;

   assert(pDevice->primitive < MESA_PRIM_COUNT);

   if (!InstanceCount) {
      return;
   }

   /* XXX I don't think draw still needs this? */
   if (!pDevice->index_buffer) {
      null_ib =
         create_null_index_buffer(pDevice->pipe,
                                  StartIndexLocation + IndexCountPerInstance,
                                  &restart_index, &index_size, &ib_offset);
   }

   ResolveState(pDevice);

   util_draw_init_info(&info);
   info.index_size = index_size;
   info.mode = pDevice->primitive;
   draw.start = ClampedUAdd(StartIndexLocation, ib_offset / index_size);
   draw.count = IndexCountPerInstance;
   info.index.resource = null_ib ? null_ib : pDevice->index_buffer;
   draw.index_bias = BaseVertexLocation;
   info.start_instance = StartInstanceLocation;
   info.instance_count = InstanceCount;
   info.primitive_restart = true;
   info.restart_index = restart_index;

   pDevice->pipe->draw_vbo(pDevice->pipe, &info, 0, NULL, &draw, 1);
   if (g_elish_draw_arm)   /* elish D1b-6u */
      ElishDrawRec(pDevice, null_ib ? "DIinst-nullib" : "DIinst", IndexCountPerInstance, StartIndexLocation,
                   BaseVertexLocation, InstanceCount, StartInstanceLocation);
   ElishSyncDraw(pDevice);   /* elish D1b-6z */

   if (null_ib) {
      pipe_resource_reference(&null_ib, NULL);
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * DrawAuto --
 *
 *    The DrawAuto function works similarly to the Draw function,
 *    except DrawAuto is used for the special case where vertex
 *    data is written through the stream-output unit and then
 *    recycled as a vertex buffer. The driver determines the number
 *    of primitives, in part, by how much data was written to the
 *    buffer through stream output.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
DrawAuto(D3D10DDI_HDEVICE hDevice)  // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   struct pipe_draw_info info;
   struct pipe_draw_indirect_info indirect;


   if (!pDevice->draw_so_target) {
      LOG_UNSUPPORTED("DrawAuto without a set source buffer!");
      return;
   }

   assert(pDevice->primitive < MESA_PRIM_COUNT);

   ResolveState(pDevice);

   util_draw_init_info(&info);
   info.mode = pDevice->primitive;
   memset(&indirect, 0, sizeof indirect);
   indirect.count_from_stream_output = pDevice->draw_so_target;

   pDevice->pipe->draw_vbo(pDevice->pipe, &info, 0, &indirect, NULL, 1);
   ElishSyncDraw(pDevice);   /* elish D1b-6z */
}
