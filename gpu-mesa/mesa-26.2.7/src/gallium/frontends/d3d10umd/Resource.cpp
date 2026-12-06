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
 * Resource.cpp --
 *    Functions that manipulate GPU resources.
 */


#include "Resource.h"
#include "Format.h"
#include "State.h"
#include "Query.h"

#include "Debug.h"

#include "util/u_math.h"
#include "util/u_rect.h"
#include "util/u_surface.h"
#include "frontend/winsys_handle.h"
#include "util/box.h"
#include "util/os_time.h"
#include "util/format/u_format.h"


/*
 * elish D2k-2: D3D11 shared resources.
 *
 * The real GPU memory is a zink/turnip image with KMT-exportable memory (a WDDM shared
 * resource made by turnip on its own D3DKMT device).  The D3D runtime only shares what the
 * UMD allocated through pfnAllocateCb, so the UMD also makes one small runtime allocation
 * for the resource; its private data (kept by dxgkrnl and handed to OpenResource in the
 * opening process) carries the KMT handle of the real memory and the gallium template, so
 * the opener can build the very same image on the same memory.
 */
#define ELISH_SHARE_MAGIC   0x48534C45u   /* 'ELSH' */
#define ELISH_SHARE_VERSION 1u

struct ElishShareInfo {
   UINT64 kmd_size;   /* first field: elishrgpu takes the allocation size from here */
   UINT magic;
   UINT version;
   UINT kmt;
   UINT pid;
   UINT target, format, width0, height0, depth0, array_size, last_level;
   UINT nr_samples, nr_storage_samples, bind, usage, flags;
   UINT dxgi_format, mip_levels;
};

static bool
ElishShareAllocate(Device *pDevice, HANDLE hRTResource, const ElishShareInfo *info, UINT *phAlloc)
{
   /* D3DDDI_ALLOCATIONINFO and D3DDDI_ALLOCATIONINFO2 (WDDM 2) share their leading fields;
    * a zeroed buffer big enough for either is valid whichever the runtime expects. */
   union {
      D3DDDI_ALLOCATIONINFO v1;
      unsigned char pad[160];
   } ai;
   memset(&ai, 0, sizeof ai);
   ai.v1.pPrivateDriverData = (void *)info;
   ai.v1.PrivateDriverDataSize = sizeof *info;

   D3DDDICB_ALLOCATE a;
   memset(&a, 0, sizeof a);
   a.pPrivateDriverData = info;
   a.PrivateDriverDataSize = sizeof *info;
   a.hResource = hRTResource;
   a.NumAllocations = 1;
   a.pAllocationInfo = &ai.v1;

   if (!pDevice->KTCallbacks.pfnAllocateCb) {
      DebugPrintf("elishumd: share: no pfnAllocateCb\n");
      return false;
   }
   HRESULT hr = pDevice->KTCallbacks.pfnAllocateCb(pDevice->hDevice, &a);
   DebugPrintf("elishumd: share: pfnAllocateCb(hRTResource %p, kmt 0x%x) = 0x%08lx, hKMResource 0x%x hAllocation 0x%x\n",
               hRTResource, info->kmt, (unsigned long)hr, (unsigned)a.hKMResource,
               (unsigned)ai.v1.hAllocation);
   if (phAlloc)
      *phAlloc = SUCCEEDED(hr) ? (UINT)ai.v1.hAllocation : 0;   /* elish D1b-6m */
   return SUCCEEDED(hr);
}


/*
 * elish D1b-4a: a runtime primary allocation for each DWM flip-chain buffer (pPrimaryDesc), so the
 * window-less Present can go through DXGI's pfnPresentCb: dxgkrnl then flips with
 * DxgkDdiSetVidPnSourceAddress and DWM gets real flip completions.  The pixels still travel by the
 * elish_escape_present copy (step 1): flags bit 0 tells elishrgpu not to copy this allocation.
 * Layout = elishrgpu's elish_abi.h struct elish_primary_info.
 */
#define ELISH_PRIMARY_MAGIC 0x52504C45u   /* "ELPR" */
struct ElishPrimaryInfo {
   UINT64 kmd_size;
   UINT magic, version;
   UINT width, height, pitch, format;
   UINT vidpn_source;
   UINT flags;
};

static UINT
ElishPrimaryAllocate(Device *pDevice, HANDLE hRTResource, const D3D10DDIARG_CREATERESOURCE *pCreateResource)
{
   const DXGI_DDI_PRIMARY_DESC *pd = pCreateResource->pPrimaryDesc;
   ElishPrimaryInfo info;
   memset(&info, 0, sizeof info);
   info.width = pCreateResource->pMipInfoList[0].TexelWidth;
   info.height = pCreateResource->pMipInfoList[0].TexelHeight;
   info.pitch = info.width * 4u;
   info.kmd_size = (UINT64)info.pitch * info.height;
   info.magic = ELISH_PRIMARY_MAGIC;
   info.version = 1;
   /* D3DDDIFORMAT of the scan-out format: A8R8G8B8 (21) for BGRA, A8B8G8R8 (32) for RGBA */
   switch ((unsigned)pd->ModeDesc.Format) {
   case 28: case 29: info.format = 32; break;     /* DXGI R8G8B8A8_UNORM(_SRGB) */
   default: info.format = 21; break;              /* DXGI B8G8R8A8 / X8 and the rest */
   }
   info.vidpn_source = pd->VidPnSourceId;
   info.flags = 1u;   /* pixels by escape: elishrgpu must not copy this allocation */

   union {
      D3DDDI_ALLOCATIONINFO v1;
      unsigned char pad[160];
   } ai;
   memset(&ai, 0, sizeof ai);
   ai.v1.pPrivateDriverData = &info;
   ai.v1.PrivateDriverDataSize = sizeof info;
   ai.v1.VidPnSourceId = pd->VidPnSourceId;
   ai.v1.Flags.Primary = 1;

   D3DDDICB_ALLOCATE a;
   memset(&a, 0, sizeof a);
   a.hResource = hRTResource;
   a.NumAllocations = 1;
   a.pAllocationInfo = &ai.v1;

   if (!pDevice->KTCallbacks.pfnAllocateCb)
      return 0;
   HRESULT hr = pDevice->KTCallbacks.pfnAllocateCb(pDevice->hDevice, &a);
   static unsigned logged;
   if (logged < 12) {
      logged++;
      DebugPrintf("elishumd: primary: pfnAllocateCb(%ux%u fmt %u src %u) = 0x%08lx, hAllocation 0x%x\n",
                  info.width, info.height, info.format, info.vidpn_source, (unsigned long)hr,
                  (unsigned)ai.v1.hAllocation);
   }
   return SUCCEEDED(hr) ? (UINT)ai.v1.hAllocation : 0;
}


/*
 * elish D2k-2 self-test (ELISH_SHARE_SELFTEST=1, run once from CreateDevice): the gallium
 * half of sharing without the D3D runtime - export a PIPE_BIND_SHARED texture as a KMT handle,
 * import it again with resource_from_handle, write through one and read through the other in
 * both directions.  The D3D runtime refuses shared resources on a software device, so this is
 * what the host bed can check; on the tablet it is an extra diagnostic.
 */
static unsigned
ElishSelfTestRW(struct pipe_context *pipe, struct pipe_resource *res, uint32_t value, bool write)
{
   struct pipe_box box;
   u_box_2d(0, 0, res->width0, res->height0, &box);
   struct pipe_transfer *t = NULL;
   uint8_t *map = (uint8_t *)pipe->texture_map(pipe, res, 0, write ? PIPE_MAP_WRITE : PIPE_MAP_READ,
                                               &box, &t);
   if (!map)
      return 0;
   unsigned good = 0;
   for (unsigned y = 0; y < res->height0; y++) {
      uint32_t *row = (uint32_t *)(map + y * t->stride);
      for (unsigned x = 0; x < res->width0; x++) {
         if (write)
            row[x] = value;
         good += row[x] == value;
      }
   }
   pipe->texture_unmap(pipe, t);
   struct pipe_fence_handle *f = NULL;
   pipe->flush(pipe, &f, 0);
   if (f) {
      pipe->screen->fence_finish(pipe->screen, NULL, f, OS_TIMEOUT_INFINITE);
      pipe->screen->fence_reference(pipe->screen, &f, NULL);
   }
   return good;
}

void
ElishShareSelfTest(struct pipe_context *pipe)
{
   struct pipe_screen *screen = pipe->screen;
   struct pipe_resource templat;
   memset(&templat, 0, sizeof templat);
   templat.target = PIPE_TEXTURE_2D;
   templat.format = PIPE_FORMAT_R8G8B8A8_UNORM;
   templat.width0 = 64;
   templat.height0 = 64;
   templat.depth0 = 1;
   templat.array_size = 1;
   templat.nr_samples = 1;
   templat.nr_storage_samples = 1;
   templat.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW | PIPE_BIND_SHARED;
   templat.usage = PIPE_USAGE_DEFAULT;

   struct pipe_resource *a = screen->resource_create(screen, &templat);
   struct winsys_handle wh;
   memset(&wh, 0, sizeof wh);
   wh.type = WINSYS_HANDLE_TYPE_SHARED;
   bool got = a && screen->resource_get_handle &&
              screen->resource_get_handle(screen, pipe, a, &wh, 0) && wh.handle;
   DebugPrintf("elishumd: share selftest: create %p, export %s, KMT 0x%x\n", a,
               got ? "ok" : "FAILED", (unsigned)(uintptr_t)wh.handle);
   if (!got) {
      pipe_resource_reference(&a, NULL);
      DebugPrintf("elishumd: share selftest FAIL (export)\n");
      return;
   }
   unsigned n = 64 * 64;
   unsigned w1 = ElishSelfTestRW(pipe, a, 0xFF00FF00u, true);
   struct winsys_handle wh2 = wh;
   struct pipe_resource *b = screen->resource_from_handle ?
      screen->resource_from_handle(screen, &templat, &wh2, 0) : NULL;
   unsigned r1 = b ? ElishSelfTestRW(pipe, b, 0xFF00FF00u, false) : 0;
   unsigned w2 = b ? ElishSelfTestRW(pipe, b, 0xFFFF0000u, true) : 0;
   unsigned r2 = b ? ElishSelfTestRW(pipe, a, 0xFFFF0000u, false) : 0;
   DebugPrintf("elishumd: share selftest: import %p; write A %u, read via import %u/%u, "
               "write via import %u, read A %u/%u\n", b, w1, r1, n, w2, r2, n);
   DebugPrintf("elishumd: share selftest %s\n",
               (b && w1 == n && r1 == n && w2 == n && r2 == n) ? "PASS" : "FAIL");
   pipe_resource_reference(&b, NULL);
   pipe_resource_reference(&a, NULL);
}


/*
 * ----------------------------------------------------------------------
 *
 * CalcPrivateResourceSize --
 *
 *    The CalcPrivateResourceSize function determines the size of
 *    the user-mode display driver's private region of memory
 *    (that is, the size of internal driver structures, not the
 *    size of the resource video memory).
 *
 * ----------------------------------------------------------------------
 */

SIZE_T APIENTRY
CalcPrivateResourceSize(D3D10DDI_HDEVICE hDevice,                                // IN
                        __in const D3D10DDIARG_CREATERESOURCE *pCreateResource)  // IN
{
   LOG_ENTRYPOINT();
   return sizeof(Resource);
}


static pipe_resource_usage
translate_resource_usage(UINT usage)
{
   pipe_resource_usage resource_usage = PIPE_USAGE_DEFAULT;

   switch (usage) {
   case D3D10_DDI_USAGE_DEFAULT:
      resource_usage = PIPE_USAGE_DEFAULT;
      break;
   case D3D10_DDI_USAGE_IMMUTABLE:
      resource_usage = PIPE_USAGE_IMMUTABLE;
      break;
   case D3D10_DDI_USAGE_DYNAMIC:
      resource_usage = PIPE_USAGE_DYNAMIC;
      break;
   case D3D10_DDI_USAGE_STAGING:
      resource_usage = PIPE_USAGE_STAGING;
      break;
   default:
      assert(0);
      break;
   }

   return resource_usage;
}


static unsigned
translate_resource_flags(UINT flags)
{
   unsigned bind = 0;

   if (flags & D3D10_DDI_BIND_VERTEX_BUFFER)
      bind |= PIPE_BIND_VERTEX_BUFFER;

   if (flags & D3D10_DDI_BIND_INDEX_BUFFER)
      bind |= PIPE_BIND_INDEX_BUFFER;

   if (flags & D3D10_DDI_BIND_CONSTANT_BUFFER)
      bind |= PIPE_BIND_CONSTANT_BUFFER;

   if (flags & D3D10_DDI_BIND_SHADER_RESOURCE)
      bind |= PIPE_BIND_SAMPLER_VIEW;

   if (flags & D3D10_DDI_BIND_RENDER_TARGET)
      bind |= PIPE_BIND_RENDER_TARGET;

   if (flags & D3D10_DDI_BIND_DEPTH_STENCIL)
      bind |= PIPE_BIND_DEPTH_STENCIL;

   if (flags & D3D10_DDI_BIND_STREAM_OUTPUT)
      bind |= PIPE_BIND_STREAM_OUTPUT;

   if (flags & D3D10_DDI_BIND_PRESENT)
      bind |= PIPE_BIND_DISPLAY_TARGET;

   /* elish D2h: UAVs are storage buffers / storage images */
   if (flags & D3D11_DDI_BIND_UNORDERED_ACCESS)
      bind |= PIPE_BIND_SHADER_BUFFER | PIPE_BIND_SHADER_IMAGE;

   return bind;
}


static enum pipe_texture_target
translate_texture_target( D3D10DDIRESOURCE_TYPE ResourceDimension,
                             UINT ArraySize)
{
   assert(ArraySize >= 1);
   switch(ResourceDimension) {
   case D3D10DDIRESOURCE_BUFFER:
      assert(ArraySize == 1);
      return PIPE_BUFFER;
   case D3D10DDIRESOURCE_TEXTURE1D:
      return ArraySize > 1 ? PIPE_TEXTURE_1D_ARRAY : PIPE_TEXTURE_1D;
   case D3D10DDIRESOURCE_TEXTURE2D:
      return ArraySize > 1 ? PIPE_TEXTURE_2D_ARRAY : PIPE_TEXTURE_2D;
   case D3D10DDIRESOURCE_TEXTURE3D:
      assert(ArraySize == 1);
      return PIPE_TEXTURE_3D;
   case D3D10DDIRESOURCE_TEXTURECUBE:
      assert(ArraySize % 6 == 0);
      return ArraySize > 6 ? PIPE_TEXTURE_CUBE_ARRAY : PIPE_TEXTURE_CUBE;
   default:
      assert(0);
      return PIPE_TEXTURE_1D;
   }
}


static void
subResourceBox(struct pipe_resource *resource, // IN
                 UINT SubResource,  // IN
                 unsigned *pLevel, // OUT
                 struct pipe_box *pBox)   // OUT
{
   UINT MipLevels = resource->last_level + 1;
   unsigned layer;
   unsigned width;
   unsigned height;
   unsigned depth;

   *pLevel = SubResource % MipLevels;
   layer = SubResource / MipLevels;

   width  = u_minify(resource->width0,  *pLevel);
   height = u_minify(resource->height0, *pLevel);
   depth  = u_minify(resource->depth0,  *pLevel);

   pBox->x = 0;
   pBox->y = 0;
   pBox->z = 0 + layer;
   pBox->width  = width;
   pBox->height = height;
   pBox->depth  = depth;
}


/*
 * ----------------------------------------------------------------------
 *
 * CreateResource --
 *
 *    The CreateResource function creates a resource.
 *
 * ----------------------------------------------------------------------
 */

/* elish D1b-6t: D1b-6s's shadows reached the shared texture only in _Present.  Settings' 1024x1024 buffer
 * is XAML's content atlas: drawn into and handed to DWM through DComp without Present (2 presents in a
 * whole session) -> the content area stayed white.  Every shadow is now in a table; any use of it (the
 * ElishStaleResolve sites: render target bind, clears, copies, maps, uploads) marks it dirty, and the DDI
 * Flush and _Present copy dirty shadows - and shadows still bound as render targets - into their shared
 * textures before the GPU wait.  A frame the app has finished and flushed is complete when DWM sees it. */
struct ElishShadowEnt {
   Resource *r;
   struct pipe_context *pipe;
   bool dirty;
};
#define ELISH_SHADOW_MAX 32
static struct ElishShadowEnt g_shadow[ELISH_SHADOW_MAX];
static unsigned g_shadow_syncs, g_shadow_logged;

static void
ElishShadowAdd(Resource *r, struct pipe_context *pipe)
{
   for (unsigned i = 0; i < ELISH_SHADOW_MAX; i++)
      if (!g_shadow[i].r) {
         g_shadow[i].r = r;
         g_shadow[i].pipe = pipe;
         g_shadow[i].dirty = true;
         return;
      }
   DebugPrintf("elishumd: D1b-6t: shadow table full - %p is synced on present only\n", (void *)r);
}

static void
ElishShadowRemove(Resource *r)
{
   for (unsigned i = 0; i < ELISH_SHADOW_MAX; i++)
      if (g_shadow[i].r == r)
         g_shadow[i].r = NULL;
}

void
ElishShadowNoteUse(struct pipe_resource *res)
{
   if (!res)
      return;
   for (unsigned i = 0; i < ELISH_SHADOW_MAX; i++)
      if (g_shadow[i].r && g_shadow[i].r->resource == res) {
         g_shadow[i].dirty = true;
         return;
      }
}

static void
ElishShadowCopy(struct pipe_context *pipe, Resource *r)
{
   struct pipe_resource *src = r->resource, *dst = r->shareRes;
   if (!src || !dst)
      return;
   struct pipe_box all;
   u_box_3d(0, 0, 0, src->width0, src->height0, 1, &all);
   pipe->resource_copy_region(pipe, dst, 0, 0, 0, 0, src, 0, &all);
   g_shadow_syncs++;
   if (g_shadow_logged < 30 || g_shadow_syncs % 500 == 0) {
      g_shadow_logged++;
      DebugPrintf("elishumd: D1b-6t: shadow %ux%u -> shared (sync #%u)\n", src->width0, src->height0, g_shadow_syncs);
   }
}

/* copy the dirty shadows of this context (and those bound as render targets) into the shared textures.
 * only != NULL: that one always (present). */
void
ElishShadowSync(Device *pDevice, Resource *only)
{
   /* host bed negative control: ELISH_SHADOW_NOSYNC=1 skips the Flush-time sync (presents still copy) -
    * with ELISH_SHADOW_TEST=2 dwmcmp must then fail, proving it reads the shared side */
   static int nosync = -1;
   if (nosync < 0) {
      char v[4];
      nosync = GetEnvironmentVariableA("ELISH_SHADOW_NOSYNC", v, sizeof v) ? 1 : 0;
   }
   if (nosync && !only)
      return;
   struct pipe_context *pipe = pDevice->pipe;
   for (unsigned i = 0; i < ELISH_SHADOW_MAX; i++) {
      Resource *r = g_shadow[i].r;
      if (!r || g_shadow[i].pipe != pipe)
         continue;
      bool bound = false;
      for (unsigned c = 0; c < pDevice->fb.nr_cbufs; c++)
         if (pDevice->fb.cbufs[c].texture == r->resource)
            bound = true;
      if (r == only || g_shadow[i].dirty || bound) {
         ElishShadowCopy(pipe, r);
         g_shadow[i].dirty = false;
      }
   }
   /* a shadow outside the table (table full): its present still copies */
   if (only && only->shareRes) {
      bool in = false;
      for (unsigned i = 0; i < ELISH_SHADOW_MAX; i++)
         if (g_shadow[i].r == only)
            in = true;
      if (!in)
         ElishShadowCopy(pipe, only);
   }
}

/* elish D1b-6r: what textures / views / uploads DWM really uses.  D1b-6q's dumps showed Settings' caption
 * strip as magnified flat blocks; every texture use dwmcmp models (mip chains, partial-mip views, arrays,
 * A8 / R8 / 565 / BC formats, boxed uploads) is correct on the host and on the Adreno.  For trace processes
 * (DWM + allow list) every DISTINCT resource shape and view shape is logged once, and the first boxed
 * uploads / copies touching textures with mips, arrays or a format change. */
static bool
ElishUseFirst(unsigned kind, const void *key, size_t len)
{
   uint64_t h = 0xCBF29CE484222325ull ^ kind;
   for (size_t i = 0; i < len; i++)
      h = (h ^ ((const uint8_t *)key)[i]) * 0x100000001B3ull;
   static uint64_t seen[512];
   static unsigned n;
   for (unsigned i = 0; i < n; i++)
      if (seen[i] == h)
         return false;
   if (n >= 512)
      return false;
   seen[n++] = h;
   return true;
}

static void
ElishLogResource(const D3D10DDIARG_CREATERESOURCE *c, const struct pipe_resource *t)
{
   if (!g_elish_trace)
      return;
   struct {
      UINT dim, fmt, w, h, d, mips, arr, bind, misc, usage, map, ms;
   } k = { (UINT)c->ResourceDimension, (UINT)c->Format, c->pMipInfoList[0].TexelWidth,
           c->pMipInfoList[0].TexelHeight, c->pMipInfoList[0].TexelDepth, c->MipLevels, c->ArraySize,
           c->BindFlags, c->MiscFlags, (UINT)c->Usage, c->MapFlags, c->SampleDesc.Count };
   /* buffers: one line per bind / usage combination, not per size */
   if (k.dim == D3D10DDIRESOURCE_BUFFER)
      k.w = k.h = k.d = 0;
   static unsigned logged;
   if (!ElishUseFirst(1, &k, sizeof k) || logged >= 220)
      return;
   logged++;
   char l[260];
   _snprintf(l, sizeof l - 1, "elishumd: D1b-6r: res dim %u fmt %u %s %ux%ux%u mips %u arr %u bind 0x%x misc 0x%x usage %u map 0x%x ms %u -> pipe fmt %d target %d",
             k.dim, k.fmt, FormatToName((DXGI_FORMAT)k.fmt), c->pMipInfoList[0].TexelWidth,
             c->pMipInfoList[0].TexelHeight, c->pMipInfoList[0].TexelDepth, k.mips, k.arr, k.bind, k.misc,
             k.usage, k.map, k.ms, t ? (int)t->format : -1, t ? (int)t->target : -1);
   l[sizeof l - 1] = 0;
   ElishTraceLine(l);
}

void
ElishLogSrv(const struct pipe_resource *res, UINT viewDxgiFmt, UINT dim, const struct pipe_sampler_view *v)
{
   if (!g_elish_trace || !res || !v)
      return;
   struct {
      UINT dim, vfmt, rfmt, w, h, mips, arr, fl, ll, f0, f1;
   } k = { dim, viewDxgiFmt, (UINT)res->format, res->target == PIPE_BUFFER ? 0u : res->width0,
           res->target == PIPE_BUFFER ? 0u : res->height0, (UINT)res->last_level + 1, (UINT)res->array_size,
           res->target == PIPE_BUFFER ? 0u : v->u.tex.first_level,
           res->target == PIPE_BUFFER ? 0u : v->u.tex.last_level,
           res->target == PIPE_BUFFER ? 0u : v->u.tex.first_layer,
           res->target == PIPE_BUFFER ? 0u : v->u.tex.last_layer };
   static unsigned logged;
   if (!ElishUseFirst(2, &k, sizeof k) || logged >= 220)
      return;
   logged++;
   char l[260];
   _snprintf(l, sizeof l - 1, "elishumd: D1b-6r: srv dim %u view fmt %u %s (pipe %d) on res pipe fmt %u %ux%u mips %u arr %u -> levels %u-%u layers %u-%u",
             dim, viewDxgiFmt, FormatToName((DXGI_FORMAT)viewDxgiFmt), (int)v->format, k.rfmt, k.w, k.h,
             k.mips, k.arr, k.fl, k.ll, k.f0, k.f1);
   l[sizeof l - 1] = 0;
   ElishTraceLine(l);
}

/*
 * elish D1b-6u (2026-11-27): zero new resources created without initial data.  dwmcmp's zeroinit check
 * on the PC: after a few dozen scenes, a new 512x512 / 673x464 render target came back 83% / 99.75%
 * filled with an older texture's pixels (zink reuses freed memory of that size class); WARP gives zeros,
 * and so do real Windows drivers in practice.  DWM creates such intermediates when the calendar /
 * notification flyout opens (672x464, 672x948, 24x24, 64x128, ...) and composes from parts it never draws,
 * expecting them transparent - the D1b-6t dumps show an old image smeared diagonally (= read with another
 * pitch) over Settings exactly while the flyout is open.  DEFAULT-usage textures (not multisampled, not
 * block-compressed) are cleared on the GPU, DEFAULT buffers too; DYNAMIC / STAGING / IMMUTABLE are left as
 * they are (written by the CPU or created with data).  ELISH_NO_ZEROINIT=1 = old behaviour.
 */
static void
ElishZeroInit(struct pipe_context *pipe, struct pipe_resource *res, UINT usage)
{
   static int off = -1;
   if (off < 0) {
      char v[4];
      off = GetEnvironmentVariableA("ELISH_NO_ZEROINIT", v, sizeof v) ? 1 : 0;
   }
   if (off || !res || !pipe || usage != D3D10_DDI_USAGE_DEFAULT)
      return;
   static unsigned logged;
   static const uint32_t zero[4] = {0, 0, 0, 0};
   if (res->target == PIPE_BUFFER) {
      if (!pipe->clear_buffer)
         return;
      unsigned size = res->width0 & ~3u;
      if (size)
         pipe->clear_buffer(pipe, res, 0, size, zero, 4);
   } else {
      if (!pipe->clear_texture || res->nr_samples > 1 || util_format_is_compressed(res->format))
         return;
      for (unsigned l = 0; l <= res->last_level; l++) {
         struct pipe_box box;
         const unsigned w = u_minify(res->width0, l), h = u_minify(res->height0, l);
         unsigned d;
         if (res->target == PIPE_TEXTURE_3D)
            d = u_minify(res->depth0, l);
         else
            d = res->array_size;   /* 1D / 2D arrays, cubes (6 x n) */
         if (res->target == PIPE_TEXTURE_1D)
            u_box_3d(0, 0, 0, w, 1, 1, &box);
         else if (res->target == PIPE_TEXTURE_1D_ARRAY)   /* gallium keeps 1D array layers in y */
            u_box_3d(0, 0, 0, w, d, 1, &box);
         else
            u_box_3d(0, 0, 0, w, h, d, &box);
         pipe->clear_texture(pipe, res, l, &box, zero);
      }
   }
   if (logged < 40) {
      logged++;
      char l[200];
      _snprintf(l, sizeof l - 1, "elishumd: D1b-6u: zero-init %s %ux%ux%u fmt %d mips %u arr %u",
                res->target == PIPE_BUFFER ? "buffer" : "texture", res->width0, res->height0, res->depth0,
                (int)res->format, res->last_level + 1, res->array_size);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
}

void APIENTRY
CreateResource(D3D10DDI_HDEVICE hDevice,                                // IN
               __in const D3D10DDIARG_CREATERESOURCE *pCreateResource,  // IN
               D3D10DDI_HRESOURCE hResource,                            // IN
               D3D10DDI_HRTRESOURCE hRTResource)                        // IN
{
   LOG_ENTRYPOINT();

   if ((pCreateResource->MiscFlags & D3D10_DDI_RESOURCE_MISC_SHARED) ||
       (pCreateResource->pPrimaryDesc &&
        pCreateResource->pPrimaryDesc->DriverFlags & DXGI_DDI_PRIMARY_OPTIONAL)) {

      DebugPrintf("%s(%dx%dx%d hResource=%p)\n",
	       __func__,
	       pCreateResource->pMipInfoList[0].TexelWidth,
	       pCreateResource->pMipInfoList[0].TexelHeight,
	       pCreateResource->pMipInfoList[0].TexelDepth,
	       hResource.pDrvPrivate);
      DebugPrintf("  ResourceDimension = %u\n",
	       pCreateResource->ResourceDimension);
      DebugPrintf("  Usage = %u\n",
	       pCreateResource->Usage);
      DebugPrintf("  BindFlags = 0x%x\n",
	       pCreateResource->BindFlags);
      DebugPrintf("  MapFlags = 0x%x\n",
	       pCreateResource->MapFlags);
      DebugPrintf("  MiscFlags = 0x%x\n",
	       pCreateResource->MiscFlags);
      DebugPrintf("  Format = %s\n",
	       FormatToName(pCreateResource->Format));
      DebugPrintf("  SampleDesc.Count = %u\n", pCreateResource->SampleDesc.Count);
      DebugPrintf("  SampleDesc.Quality = %u\n", pCreateResource->SampleDesc.Quality);
      DebugPrintf("  MipLevels = %u\n", pCreateResource->MipLevels);
      DebugPrintf("  ArraySize = %u\n", pCreateResource->ArraySize);
      DebugPrintf("  pPrimaryDesc = %p\n", pCreateResource->pPrimaryDesc);
      if (pCreateResource->pPrimaryDesc) {
	 DebugPrintf("    Flags = 0x%x\n",
		  pCreateResource->pPrimaryDesc->Flags);
	 DebugPrintf("    VidPnSourceId = %u\n", pCreateResource->pPrimaryDesc->VidPnSourceId);
	 DebugPrintf("    ModeDesc.Width = %u\n", pCreateResource->pPrimaryDesc->ModeDesc.Width);
	 DebugPrintf("    ModeDesc.Height = %u\n", pCreateResource->pPrimaryDesc->ModeDesc.Height);
	 DebugPrintf("    ModeDesc.Format = %u)\n",
		  pCreateResource->pPrimaryDesc->ModeDesc.Format);
	 DebugPrintf("    ModeDesc.RefreshRate.Numerator = %u\n", pCreateResource->pPrimaryDesc->ModeDesc.RefreshRate.Numerator);
	 DebugPrintf("    ModeDesc.RefreshRate.Denominator = %u\n", pCreateResource->pPrimaryDesc->ModeDesc.RefreshRate.Denominator);
	 DebugPrintf("    ModeDesc.ScanlineOrdering = %u\n",
		  pCreateResource->pPrimaryDesc->ModeDesc.ScanlineOrdering);
	 DebugPrintf("    ModeDesc.Rotation = %u\n",
		  pCreateResource->pPrimaryDesc->ModeDesc.Rotation);
	 DebugPrintf("    ModeDesc.Scaling = %u\n",
		  pCreateResource->pPrimaryDesc->ModeDesc.Scaling);
	 DebugPrintf("    DriverFlags = 0x%x\n",
		  pCreateResource->pPrimaryDesc->DriverFlags);
      }

   }

   /* elish D1b-2a: one trace line per primary / shared resource (DWM's swap chain shape). */
   if (pCreateResource->pPrimaryDesc || (pCreateResource->MiscFlags & D3D10_DDI_RESOURCE_MISC_SHARED)) {
      const DXGI_DDI_PRIMARY_DESC *pd = pCreateResource->pPrimaryDesc;
      DebugPrintf("elishumd: create %s %ux%u fmt %u bind 0x%x misc 0x%x usage %u mips %u arr %u%s "
                  "primary flags 0x%x src %u mode %ux%u fmt %u rot %u driverflags 0x%x\n",
                  pd ? "PRIMARY" : "shared",
                  pCreateResource->pMipInfoList[0].TexelWidth,
                  pCreateResource->pMipInfoList[0].TexelHeight, (unsigned)pCreateResource->Format,
                  pCreateResource->BindFlags, pCreateResource->MiscFlags, pCreateResource->Usage,
                  pCreateResource->MipLevels, pCreateResource->ArraySize, "",
                  pd ? pd->Flags : 0, pd ? pd->VidPnSourceId : 0, pd ? pd->ModeDesc.Width : 0,
                  pd ? pd->ModeDesc.Height : 0, pd ? (unsigned)pd->ModeDesc.Format : 0,
                  pd ? (unsigned)pd->ModeDesc.Rotation : 0, pd ? pd->DriverFlags : 0);
   }

   struct pipe_context *pipe = CastPipeContext(hDevice);
   struct pipe_screen *screen = pipe->screen;

   Resource *pResource = CastResource(hResource);

   memset(pResource, 0, sizeof *pResource);

#if 0
   if (pCreateResource->pPrimaryDesc) {
      pCreateResource->pPrimaryDesc->DriverFlags = DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT;
      if (!(pCreateResource->pPrimaryDesc->DriverFlags & DXGI_DDI_PRIMARY_OPTIONAL)) {
         // http://msdn.microsoft.com/en-us/library/windows/hardware/ff568846.aspx
         SetError(hDevice, DXGI_DDI_ERR_UNSUPPORTED);
         return;
      }
   }
#endif

   pResource->Format = pCreateResource->Format;
   pResource->MipLevels = pCreateResource->MipLevels;

   struct pipe_resource templat;

   memset(&templat, 0, sizeof templat);

   templat.target     = translate_texture_target( pCreateResource->ResourceDimension,
                                                  pCreateResource->ArraySize );
   pResource->buffer = templat.target == PIPE_BUFFER;

   if (pCreateResource->Format == DXGI_FORMAT_UNKNOWN) {
      assert(pCreateResource->ResourceDimension == D3D10DDIRESOURCE_BUFFER);
      templat.format = PIPE_FORMAT_R8_UINT;
   } else {
      BOOL bindDepthStencil = !!(pCreateResource->BindFlags & D3D10_DDI_BIND_DEPTH_STENCIL);
      templat.format = FormatTranslate(pCreateResource->Format, bindDepthStencil);
   }

   templat.width0     = pCreateResource->pMipInfoList[0].TexelWidth;
   templat.height0    = pCreateResource->pMipInfoList[0].TexelHeight;
   templat.depth0     = pCreateResource->pMipInfoList[0].TexelDepth;
   templat.array_size = pCreateResource->ArraySize;
   templat.last_level = pCreateResource->MipLevels - 1;
   /* elish D2j: single sample = 0 for gallium.  zink refuses SHADER_IMAGE whenever
    * storage_sample_count is non-zero and the device lacks multisampled storage images
    * (A650/turnip) - an RGBA8 UAV texture failed with E_OUTOFMEMORY on the tablet. */
   templat.nr_samples = pCreateResource->SampleDesc.Count;
   templat.nr_storage_samples = pCreateResource->SampleDesc.Count;
   /* elish D2j: zink refuses SHADER_IMAGE whenever storage_sample_count is non-zero and
    * the device lacks multisampled storage images (A650/turnip: an RGBA8 UAV texture failed
    * with E_OUTOFMEMORY on the tablet).  Only for UAV resources: making nr_samples 0 for
    * everything slowed the swapchain present path from ~300 to 5 fps on the host bed. */
   if ((pCreateResource->BindFlags & D3D11_DDI_BIND_UNORDERED_ACCESS) &&
       pCreateResource->SampleDesc.Count <= 1)
      templat.nr_storage_samples = 0;
   templat.bind       = translate_resource_flags(pCreateResource->BindFlags);
   templat.usage      = translate_resource_usage(pCreateResource->Usage);
   /* elish D2h: raw/structured buffer SRVs are read as storage buffers; textures keep
    * SHADER_IMAGE only if they are UAVs (is_format_supported is checked with it). */
   if (templat.target == PIPE_BUFFER) {
      if (templat.bind & PIPE_BIND_SAMPLER_VIEW)
         templat.bind |= PIPE_BIND_SHADER_BUFFER;
   } else {
      templat.bind &= ~PIPE_BIND_SHADER_BUFFER;
   }

   if (templat.target != PIPE_BUFFER) {
      if (!screen->is_format_supported(screen,
                                       templat.format,
                                       templat.target,
                                       templat.nr_samples,
                                       templat.nr_storage_samples,
                                       templat.bind)) {
         debug_printf("%s: unsupported format %s\n",
                     __func__, util_format_name(templat.format));
         SetError(hDevice, E_OUTOFMEMORY);
         return;
      }
   }

   /* elish D2k-2: shared 2D textures get exportable memory + a runtime allocation */
   /* 0x100 = D3D11 RESOURCE_MISC_SHARED_KEYEDMUTEX (the mutex itself is not implemented) */
   bool share = (pCreateResource->MiscFlags & (D3D10_DDI_RESOURCE_MISC_SHARED | 0x100)) != 0;
   if (share) {
      if (templat.target != PIPE_TEXTURE_2D) {
         DebugPrintf("elishumd: share: only 2D textures can be shared (target %d)\n", templat.target);
         SetError(hDevice, E_INVALIDARG);
         return;
      }
      templat.bind |= PIPE_BIND_SHARED;
   }

   pResource->resource = screen->resource_create(screen, &templat);
   ElishLogResource(pCreateResource, pResource->resource);   /* elish D1b-6r */
   if (!pResource->resource) {
      DebugPrintf("%s: failed to create resource\n", __func__);
      SetError(hDevice, E_OUTOFMEMORY);
      return;
   }

   if (share) {
      struct winsys_handle wh;
      memset(&wh, 0, sizeof wh);
      wh.type = WINSYS_HANDLE_TYPE_SHARED;
      if (!screen->resource_get_handle ||
          !screen->resource_get_handle(screen, pipe, pResource->resource, &wh, 0) || !wh.handle) {
         DebugPrintf("elishumd: share: no KMT handle for the %ux%u texture\n",
                     templat.width0, templat.height0);
         pipe_resource_reference(&pResource->resource, NULL);
         SetError(hDevice, E_OUTOFMEMORY);
         return;
      }
      ElishShareInfo info;
      memset(&info, 0, sizeof info);
      info.kmd_size = 4096;
      info.magic = ELISH_SHARE_MAGIC;
      info.version = ELISH_SHARE_VERSION;
      info.kmt = (UINT)(uintptr_t)wh.handle;
      info.pid = GetCurrentProcessId();
      info.target = templat.target;
      info.format = templat.format;
      info.width0 = templat.width0;
      info.height0 = templat.height0;
      info.depth0 = templat.depth0;
      info.array_size = templat.array_size;
      info.last_level = templat.last_level;
      info.nr_samples = templat.nr_samples;
      info.nr_storage_samples = templat.nr_storage_samples;
      info.bind = templat.bind;
      info.usage = templat.usage;
      info.flags = templat.flags;
      info.dxgi_format = pCreateResource->Format;
      info.mip_levels = pCreateResource->MipLevels;
      if (!ElishShareAllocate(CastDevice(hDevice), hRTResource.handle, &info, &pResource->hShareAlloc)) {
         pipe_resource_reference(&pResource->resource, NULL);
         SetError(hDevice, E_OUTOFMEMORY);
         return;
      }
      pResource->hRTResource = hRTResource.handle;
      pResource->shared_alloc = true;
      pResource->kmt = info.kmt;
      CastDevice(hDevice)->shared_count++;   /* D2l */
      DebugPrintf("elishumd: share: created %ux%u %s texture, KMT 0x%x\n",
                  templat.width0, templat.height0, util_format_short_name(templat.format), info.kmt);

      /* elish D1b-6s: D1b-6r showed every app composition swap chain with ONE shared PRESENT buffer
       * (bind 0xa8), presented again and again (same allocation, no rotation), and D1b-6m hands that very
       * buffer to DWM - which samples it while the app is already drawing its next frame into it
       * (Settings' caption strip came out as a black band with flat blocks = a half-drawn frame).  The
       * app now draws into a private shadow; _Present copies the finished frame into the shared buffer
       * first.  Not for dwm.exe.  ELISH_NO_APP_SHADOW=1 = old behaviour. */
      static int shadow_on = -1;
      if (shadow_on < 0) {
         char v[4], exe[MAX_PATH] = "";
         GetModuleFileNameA(NULL, exe, sizeof exe);
         const char *b = strrchr(exe, '\\');
         b = b ? b + 1 : exe;
         shadow_on = (_stricmp(b, "dwm.exe") != 0 &&
                      !GetEnvironmentVariableA("ELISH_NO_APP_SHADOW", v, sizeof v)) ? 1 : 0;
      }
      if (shadow_on && (pCreateResource->BindFlags & 0x80 /* D3D10_DDI_BIND_PRESENT */)) {
         struct pipe_resource t2 = templat;
         t2.bind &= ~PIPE_BIND_SHARED;
         struct pipe_resource *shadow = screen->resource_create(screen, &t2);
         static unsigned slogged;
         if (slogged < 20) {
            slogged++;
            DebugPrintf("elishumd: D1b-6s: app present buffer %ux%u KMT 0x%x -> private shadow %p%s\n",
                        templat.width0, templat.height0, info.kmt, (void *)shadow, shadow ? "" : " FAILED (no shadow)");
         }
         if (shadow) {
            pResource->shareRes = pResource->resource;   /* keeps the creation reference */
            pResource->resource = shadow;
            ElishShadowAdd(pResource, pipe);   /* elish D1b-6t */
         }
      }
   }

   /* elish D1b-6t host bed: ELISH_SHADOW_TEST=1 gives every plain one-level 2D render target a shadow
    * (shareRes = the original, not shared), so the shadow create / dirty / sync / destroy code runs on the
    * PC, where shared PRESENT buffers cannot be made. */
   {
      static int shadow_test = -1;
      if (shadow_test < 0) {
         char v[4];
         shadow_test = GetEnvironmentVariableA("ELISH_SHADOW_TEST", v, sizeof v) ? 1 : 0;
      }
      if (shadow_test && !share && !pCreateResource->pPrimaryDesc && templat.target == PIPE_TEXTURE_2D &&
          templat.last_level == 0 && templat.array_size == 1 && (templat.bind & PIPE_BIND_RENDER_TARGET) &&
          !pResource->shareRes) {
         struct pipe_resource *shadow = screen->resource_create(screen, &templat);
         if (shadow) {
            pResource->shareRes = pResource->resource;
            pResource->resource = shadow;
            ElishShadowAdd(pResource, pipe);
         }
      }
   }

   /* elish D1b-4a: DWM's flip chain gets runtime primary allocations (allow-listed processes) */
   if (pCreateResource->pPrimaryDesc && g_elish_trace && !share) {
      pResource->hPrimaryAlloc = ElishPrimaryAllocate(CastDevice(hDevice), hRTResource.handle, pCreateResource);
      if (pResource->hPrimaryAlloc)
         pResource->hRTResource = hRTResource.handle;
   }

   pResource->NumSubResources = pCreateResource->MipLevels * pCreateResource->ArraySize;
   pResource->transfers = (struct pipe_transfer **)calloc(pResource->NumSubResources,
                                                          sizeof *pResource->transfers);

   if (pCreateResource->pInitialDataUP) {
      if (pResource->buffer) {
         assert(pResource->NumSubResources == 1);
         const D3D10_DDIARG_SUBRESOURCE_UP* pInitialDataUP =
               &pCreateResource->pInitialDataUP[0];

         unsigned level;
         struct pipe_box box;
         subResourceBox(pResource->resource, 0, &level, &box);

         struct pipe_transfer *transfer;
         void *map;
         map = pipe->buffer_map(pipe,
                                pResource->resource,
                                level,
                                PIPE_MAP_WRITE |
                                PIPE_MAP_UNSYNCHRONIZED,
                                &box,
                                &transfer);
         assert(map);
         if (map) {
            memcpy(map, pInitialDataUP->pSysMem, box.width);
            pipe_buffer_unmap(pipe, transfer);
         }
      } else {
         for (UINT SubResource = 0; SubResource < pResource->NumSubResources; ++SubResource) {
            const D3D10_DDIARG_SUBRESOURCE_UP* pInitialDataUP =
                  &pCreateResource->pInitialDataUP[SubResource];

            unsigned level;
            struct pipe_box box;
            subResourceBox(pResource->resource, SubResource, &level, &box);

            struct pipe_transfer *transfer;
            void *map;
            map = pipe->texture_map(pipe,
                                    pResource->resource,
                                    level,
                                    PIPE_MAP_WRITE |
                                    PIPE_MAP_UNSYNCHRONIZED,
                                    &box,
                                    &transfer);
            assert(map);
            if (map) {
               for (int z = 0; z < box.depth; ++z) {
                  uint8_t *dst = (uint8_t*)map + z*transfer->layer_stride;
                  const uint8_t *src = (const uint8_t*)pInitialDataUP->pSysMem + z*pInitialDataUP->SysMemSlicePitch;
                  util_copy_rect(dst,
                                 templat.format,
                                 transfer->stride,
                                 0, 0, box.width, box.height,
                                 src,
                                 pInitialDataUP->SysMemPitch,
                                 0, 0);
               }
               pipe_texture_unmap(pipe, transfer);
            }
         }
      }
   } else {
      ElishZeroInit(pipe, pResource->resource, pCreateResource->Usage);
      if (pResource->shareRes)
         ElishZeroInit(pipe, pResource->shareRes, pCreateResource->Usage);
   }
   ElishBurstNewRt(pResource->resource);   /* elish D1b-6v: DWM's big new RTs start the burst capture */
}


/*
 * ----------------------------------------------------------------------
 *
 * CalcPrivateOpenedResourceSize --
 *
 *    The CalcPrivateOpenedResourceSize function determines the size
 *    of the user-mode display driver's private shared region of memory
 *    (that is, the size of internal driver structures, not the size
 *    of the resource video memory) for an opened resource.
 *
 * ----------------------------------------------------------------------
 */

SIZE_T APIENTRY
CalcPrivateOpenedResourceSize(D3D10DDI_HDEVICE hDevice,                             // IN
                              __in const D3D10DDIARG_OPENRESOURCE *pOpenResource)   // IN
{
   return sizeof(Resource);
}


/*
 * ----------------------------------------------------------------------
 *
 * OpenResource --
 *
 *    The OpenResource function opens a shared resource.
 *
 * ----------------------------------------------------------------------
 */

/* elish D1b-4i: must match EG_STDALLOC in elishrgpu (elishgpu.c) */
#define ELISH_STDALLOC_MAGIC 0x44545345u     /* 'ESTD' */
struct ElishStdAlloc {
   uint64_t Size;
   uint32_t Magic;
   uint32_t StdType, Width, Height, Pitch, Format;
};

/* elish D1b-6z4 (2026-11-28): GDI surfaces are mapped uncached (~244 MB/s measured with 8-byte loads,
 * i.e. one bus transaction per load).  Read 64 bytes per instruction (ld1 {v0-v3}) into four
 * independent lanes; the hash only has to be the same function everywhere. */
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
static inline uint32_t
ElishRowHash(const uint8_t *row, unsigned width)
{
   const unsigned bytes = width * 4u;   /* rows are 4-byte pixels, pitch 256-aligned */
   uint64_t h0 = 0x9E3779B97F4A7C15ull, h1 = 0xC2B2AE3D27D4EB4Full, h2 = 0x165667B19E3779F9ull,
            h3 = 0x27D4EB2F165667C5ull;
   const uint64_t m = 0x100000001B3ull;
   unsigned i = 0;
#if defined(__aarch64__)
   for (; i + 64 <= bytes; i += 64) {
      const uint64x2x4_t v = vld1q_u64_x4((const uint64_t *)(row + i));
      h0 = (h0 ^ vgetq_lane_u64(v.val[0], 0) ^ (vgetq_lane_u64(v.val[0], 1) << 1)) * m;
      h1 = (h1 ^ vgetq_lane_u64(v.val[1], 0) ^ (vgetq_lane_u64(v.val[1], 1) << 1)) * m;
      h2 = (h2 ^ vgetq_lane_u64(v.val[2], 0) ^ (vgetq_lane_u64(v.val[2], 1) << 1)) * m;
      h3 = (h3 ^ vgetq_lane_u64(v.val[3], 0) ^ (vgetq_lane_u64(v.val[3], 1) << 1)) * m;
   }
#else
   for (; i + 64 <= bytes; i += 64) {
      uint64_t v[8];
      memcpy(v, row + i, 64);
      h0 = (h0 ^ v[0] ^ (v[1] << 1)) * m;
      h1 = (h1 ^ v[2] ^ (v[3] << 1)) * m;
      h2 = (h2 ^ v[4] ^ (v[5] << 1)) * m;
      h3 = (h3 ^ v[6] ^ (v[7] << 1)) * m;
   }
#endif
   for (; i + 4 <= bytes; i += 4)
      h0 = (h0 ^ *(const uint32_t *)(row + i)) * m;
   uint64_t h = (h0 ^ (h1 * 31) ^ (h2 * 1009) ^ (h3 * 65537)) * m;
   return (uint32_t)(h ^ (h >> 32));
}

static unsigned
ElishGdiUploadRows(Device *pDevice, struct pipe_resource *res, const uint8_t *base, unsigned pitch,
                   int rs, int re)
{
   struct pipe_box box;
   u_box_2d(0, rs, res->width0, re - rs, &box);
   pDevice->pipe->texture_subdata(pDevice->pipe, res, 0, PIPE_MAP_WRITE, &box,
                                  base + (size_t)rs * pitch, pitch, 0);
   return (unsigned)(re - rs);
}

/*
 * elish D1b-6: the GPU samples GDI surfaces in place.  D1b-4i..5c mirrored each one into a zink
 * texture: rows read back on the CPU (uncached, ~270 MB/s), compared with hashes and uploaded - 8-16 ms
 * per frame, and the 1-in-8 row sampling missed 1-pixel changes (stale selection-rectangle edges).
 * Now the GDI allocation itself is made resident and mapped into the process's GPU address space
 * through the runtime (pfnMakeResidentCb / pfnMapGpuVirtualAddressCb on a paging queue of this
 * device; WDDM 2 has one GPU VA space per process, so turnip's own device sees the same VA), handed
 * to turnip (elish_ext_register in vulkan_freedreno.dll -> token) and imported as a linear texture
 * (zink KMT import path, WINSYS_HANDLE_TYPE_SHARED with the token).  elishrgpu's GDI pitch,
 * align(width * 4, 256), is exactly turnip's linear pitch for 32 bpp.  Any failure = the mirror.
 * Off with ELISH_NO_GDIDIRECT.
 */
typedef unsigned (*ElishExtRegisterFn)(unsigned long long iova, unsigned long long size, void *cpu);
typedef void (*ElishExtUnregisterFn)(unsigned token);
static ElishExtRegisterFn g_ext_register;
static ElishExtUnregisterFn g_ext_unregister;
static int g_gdi_direct_state;     /* 0 untried, 1 available, -1 off */

static bool
ElishPagingWait(Device *pDevice, UINT64 value)
{
   if (value == 0 || !pDevice->gdi_paging_fence)
      return true;
   for (unsigned i = 0; i < 3000; i++) {
      if (*pDevice->gdi_paging_fence >= value)
         return true;
      Sleep(i < 200 ? 0 : 1);
   }
   return *pDevice->gdi_paging_fence >= value;
}

static bool
ElishGdiDirectAvailable(Device *pDevice)
{
   if (g_gdi_direct_state == 0) {
      char v[4];
      /* elish D1b-6e: OFF by default (A/B: D1b-6c/6d showed sheared / smeared window contents,
       * e.g. Settings).  ELISH_GDIDIRECT=1 turns it back on. */
      if (!GetEnvironmentVariableA("ELISH_GDIDIRECT", v, sizeof v) ||
          GetEnvironmentVariableA("ELISH_NO_GDIDIRECT", v, sizeof v)) {
         g_gdi_direct_state = -1;
         DebugPrintf("elishumd: gdi direct: off (default since D1b-6e; ELISH_GDIDIRECT=1 = on)\n");
      } else {
         HMODULE tu = GetModuleHandleA("vulkan_freedreno.dll");
         if (tu) {
            g_ext_register = (ElishExtRegisterFn)(void *)GetProcAddress(tu, "elish_ext_register");
            g_ext_unregister = (ElishExtUnregisterFn)(void *)GetProcAddress(tu, "elish_ext_unregister");
         }
         g_gdi_direct_state = (g_ext_register && g_ext_unregister) ? 1 : -1;
         DebugPrintf("elishumd: gdi direct: turnip %p register %p -> %s\n", (void *)tu,
                     (void *)g_ext_register, g_gdi_direct_state > 0 ? "on" : "off (mirror)");
      }
   }
   if (g_gdi_direct_state < 0)
      return false;
   const D3DDDI_DEVICECALLBACKS *cb = &pDevice->KTCallbacks;
   if (!cb->pfnCreatePagingQueueCb || !cb->pfnMakeResidentCb || !cb->pfnEvictCb ||
       !cb->pfnMapGpuVirtualAddressCb || !cb->pfnFreeGpuVirtualAddressCb ||
       !cb->pfnLockCb || !cb->pfnUnlockCb)
      return false;
   if (!pDevice->gdi_paging_queue) {
      if (pDevice->gdi_direct_fail >= 4)
         return false;
      D3DDDICB_CREATEPAGINGQUEUE pq;
      memset(&pq, 0, sizeof pq);
      pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
      HRESULT hr = cb->pfnCreatePagingQueueCb(pDevice->hDevice, &pq);
      DebugPrintf("elishumd: gdi direct: pfnCreatePagingQueueCb = 0x%08lx queue 0x%x fence %p\n",
                  (unsigned long)hr, pq.hPagingQueue, pq.FenceValueCPUVirtualAddress);
      if (FAILED(hr) || !pq.hPagingQueue) {
         pDevice->gdi_direct_fail = 4;
         return false;
      }
      pDevice->gdi_paging_queue = pq.hPagingQueue;
      pDevice->gdi_paging_fence = (volatile UINT64 *)pq.FenceValueCPUVirtualAddress;
   }
   return true;
}

/* undo whatever ElishGdiDirectOpen / a direct resource holds (the texture is already released) */
static void
ElishGdiDirectRelease(Device *pDevice, Resource *pResource, UINT hAlloc)
{
   const D3DDDI_DEVICECALLBACKS *cb = &pDevice->KTCallbacks;
   D3DKMT_HANDLE h = hAlloc;
   if (pResource->gdiLocked) {
      D3DDDICB_UNLOCK ul;
      memset(&ul, 0, sizeof ul);
      ul.NumAllocations = 1;
      ul.phAllocations = &h;
      cb->pfnUnlockCb(pDevice->hDevice, &ul);
      pResource->gdiLocked = false;
   }
   if (pResource->gdiVa) {
      D3DDDICB_FREEGPUVIRTUALADDRESS f;
      memset(&f, 0, sizeof f);
      f.BaseAddress = pResource->gdiVa;
      f.Size = pResource->gdiVaSize;
      cb->pfnFreeGpuVirtualAddressCb(pDevice->hDevice, &f);
      pResource->gdiVa = 0;
   }
   if (pResource->gdiResident) {
      D3DDDICB_EVICT ev;
      memset(&ev, 0, sizeof ev);
      ev.NumAllocations = 1;
      ev.AllocationList = &h;
      cb->pfnEvictCb(pDevice->hDevice, &ev);
      pResource->gdiResident = false;
   }
}

static bool
ElishGdiDirectOpen(Device *pDevice, Resource *pResource, const ElishStdAlloc *sd, UINT hAlloc,
                   const struct pipe_resource *templat0)
{
   struct pipe_screen *screen = pDevice->pipe->screen;
   if (ElishScreenIsSoft(screen) || !screen->resource_from_handle || !screen->resource_get_param ||
       !ElishGdiDirectAvailable(pDevice))
      return false;
   const unsigned W = templat0->width0, H = templat0->height0;
   const UINT64 bytes = ((UINT64)sd->Pitch * H + 4095) & ~4095ull;
   if (sd->Pitch != ((W * 4u + 255u) & ~255u) || bytes == 0)
      return false;
   const D3DDDI_DEVICECALLBACKS *cb = &pDevice->KTCallbacks;
   D3DKMT_HANDLE h = hAlloc;
   const char *why = NULL;
   HRESULT hr = S_OK;
   uint64_t stride = 0, offset = ~0ull;
   struct pipe_resource *r = NULL;

   D3DDDI_MAKERESIDENT mr;
   memset(&mr, 0, sizeof mr);
   mr.hPagingQueue = pDevice->gdi_paging_queue;
   mr.NumAllocations = 1;
   mr.AllocationList = &h;
   hr = cb->pfnMakeResidentCb(pDevice->hDevice, &mr);
   if (FAILED(hr) && hr != E_PENDING) {
      why = "pfnMakeResidentCb";
      goto fail;
   }
   pResource->gdiResident = true;
   if (!ElishPagingWait(pDevice, mr.PagingFenceValue)) {
      why = "residency paging fence";
      goto fail;
   }

   {
      D3DDDI_MAPGPUVIRTUALADDRESS map;
      memset(&map, 0, sizeof map);
      map.hPagingQueue = pDevice->gdi_paging_queue;
      map.MinimumAddress = 0x40000000ull;       /* elish_abi.h ELISH_GPU_VA_MIN / MAX */
      map.MaximumAddress = 0xFFFFFFFFull;
      map.hAllocation = h;
      map.SizeInPages = bytes >> 12;
      map.Protection.Write = 1;
      hr = cb->pfnMapGpuVirtualAddressCb(pDevice->hDevice, &map);
      if ((FAILED(hr) && hr != E_PENDING) || map.VirtualAddress == 0) {
         why = "pfnMapGpuVirtualAddressCb";
         goto fail;
      }
      pResource->gdiVa = map.VirtualAddress;
      pResource->gdiVaSize = bytes;
      if (!ElishPagingWait(pDevice, map.PagingFenceValue)) {
         why = "map paging fence";
         goto fail;
      }
   }

   {
      /* a CPU view for turnip's host-transfer path (kept until the resource goes) */
      D3DDDICB_LOCK lk;
      memset(&lk, 0, sizeof lk);
      lk.hAllocation = h;
      lk.Flags.LockEntire = 1;
      if (SUCCEEDED(cb->pfnLockCb(pDevice->hDevice, &lk)) && lk.pData)
         pResource->gdiLocked = true;

      pResource->gdiToken = g_ext_register(pResource->gdiVa, bytes, pResource->gdiLocked ? lk.pData : NULL);
      if (!pResource->gdiToken) {
         why = "elish_ext_register";
         goto fail;
      }
      struct pipe_resource templ = *templat0;
      templ.bind |= PIPE_BIND_LINEAR;
      struct winsys_handle wh;
      memset(&wh, 0, sizeof wh);
      wh.type = WINSYS_HANDLE_TYPE_SHARED;
      wh.handle = (HANDLE)(uintptr_t)pResource->gdiToken;
      wh.format = templ.format;
      r = screen->resource_from_handle(screen, &templ, &wh, 0);
      g_ext_unregister(pResource->gdiToken);   /* the BO keeps its slot while it lives */
      if (r) {
         screen->resource_get_param(screen, NULL, r, 0, 0, 0, PIPE_RESOURCE_PARAM_STRIDE, 0, &stride);
         screen->resource_get_param(screen, NULL, r, 0, 0, 0, PIPE_RESOURCE_PARAM_OFFSET, 0, &offset);
      }
      if (!r || stride != sd->Pitch || offset != 0) {
         why = "import";
         if (r)
            pipe_resource_reference(&r, NULL);
         goto fail;
      }
   }
   pResource->resource = r;
   pResource->gdiDirect = true;
   if (++pDevice->gdi_direct_ok <= 24)
      DebugPrintf("elishumd: gdi direct: %ux%u pitch %u alloc 0x%x -> GPU va 0x%llx (%llu KB, cpu view %d) -> %p\n",
                  W, H, sd->Pitch, hAlloc, (unsigned long long)pResource->gdiVa,
                  (unsigned long long)(bytes >> 10), (int)pResource->gdiLocked, (void *)r);
   return true;

fail:
   if (++pDevice->gdi_direct_fail <= 12)
      DebugPrintf("elishumd: gdi direct: %ux%u alloc 0x%x failed at %s (hr 0x%08lx, va 0x%llx, res %p stride %llu offset %llu) - mirror\n",
                  W, H, hAlloc, why, (unsigned long)hr, (unsigned long long)pResource->gdiVa, (void *)r,
                  (unsigned long long)stride, (unsigned long long)offset);
   ElishGdiDirectRelease(pDevice, pResource, hAlloc);
   pResource->gdiToken = 0;
   return false;
}

static void
ElishOpenStdAlloc(D3D10DDI_HDEVICE hDevice, const D3D10DDIARG_OPENRESOURCE *pOpenResource,
                  Resource *pResource, D3D10DDI_HRTRESOURCE hRTResource)
{
   Device *pDevice = CastDevice(hDevice);
   struct pipe_screen *screen = pDevice->pipe->screen;
   const ElishStdAlloc *sd = (const ElishStdAlloc *)pOpenResource->pOpenAllocationInfo[0].pPrivateDriverData;
   const bool x8 = sd->Format == 22;   /* D3DDDIFMT_X8R8G8B8; 21 = A8R8G8B8 */

   struct pipe_resource templat;
   memset(&templat, 0, sizeof templat);
   templat.target = PIPE_TEXTURE_2D;
   templat.format = x8 ? PIPE_FORMAT_B8G8R8X8_UNORM : PIPE_FORMAT_B8G8R8A8_UNORM;
   templat.width0 = sd->Width ? sd->Width : 1;
   templat.height0 = sd->Height ? sd->Height : 1;
   templat.depth0 = 1;
   templat.array_size = 1;
   templat.bind = PIPE_BIND_SAMPLER_VIEW | PIPE_BIND_RENDER_TARGET;
   templat.usage = PIPE_USAGE_DEFAULT;
   /* elish D1b-6: GDI surfaces in place (mirror only when that fails) */
   if (sd->StdType != 4 ||
       !ElishGdiDirectOpen(pDevice, pResource, sd, pOpenResource->pOpenAllocationInfo[0].hAllocation, &templat))
      pResource->resource = screen->resource_create(screen, &templat);

   static unsigned logged;
   if (logged < 40) {
      logged++;
      DebugPrintf("elishumd: gdi: OpenResource std type %u %ux%u pitch %u fmt %u alloc 0x%x -> %p%s\n",
                  sd->StdType, sd->Width, sd->Height, sd->Pitch, sd->Format,
                  pOpenResource->pOpenAllocationInfo[0].hAllocation, pResource->resource,
                  pResource->gdiDirect ? " (direct)" : "");
   }
   if (!pResource->resource) {
      SetError(hDevice, E_OUTOFMEMORY);
      return;
   }
   pResource->Format = x8 ? DXGI_FORMAT_B8G8R8X8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
   pResource->MipLevels = 1;
   pResource->buffer = false;
   pResource->NumSubResources = 1;
   pResource->transfers = (struct pipe_transfer **)calloc(1, sizeof *pResource->transfers);
   pResource->hRTResource = hRTResource.handle;
   pResource->hGdiAlloc = pOpenResource->pOpenAllocationInfo[0].hAllocation;
   pResource->gdiPitch = sd->Pitch ? sd->Pitch : templat.width0 * 4;
   pResource->gdiSerial = 0;
   if (pResource->gdiDirect)
      return;                    /* elish D1b-6: nothing to mirror */
   if (pDevice->ngdi < ELISH_MAX_GDI)
      pDevice->gdi[pDevice->ngdi++] = pResource;
   ElishGdiRefresh(pDevice, pResource);
}

/* elish D1b-6i: save what a window's GDI surface really holds (the CPU view dwm's mirror reads) as
 * a BMP, to compare with the photo of the panel: sheared already in memory -> the producer / KMD side;
 * straight in memory but sheared on the panel -> dwm's GPU drawing.  Window-sized surfaces only
 * (600..1700 wide, 600+ high, not the 1600x2560 desktop), on their 3rd and 25th changed refresh, at most
 * 8 files: C:\Users\Public\elish-gdidump-<n>-<w>x<h>.bmp (top-down 32 bpp, the GDI pitch kept as is
 * would break viewers, so rows are written W*4 wide).  The header line also goes to the log. */
static void
ElishGdiDump(const uint8_t *base, unsigned W, unsigned H, unsigned pitch, unsigned hAlloc, unsigned rows)
{
   /* elish D1b-6j: D1b-6i saw no window-sized surface for Settings - its content changed the
    * 1600x2560 surface instead (2560 rows at once).  Now any surface 600+ x 600+ (the full-screen one
    * included) is saved when one refresh changed 200+ rows, at most one file per 3 s, 8 in all. */
   static unsigned dumps = 8;   /* elish D1b-6n: GDI dumps off (frame dumps instead) */
   static ULONGLONG last_ms;
   static unsigned c;
   if (dumps >= 8 || W < 600 || H < 600 || rows < 200)
      return;
   const ULONGLONG now = GetTickCount64();
   if (last_ms && now - last_ms < 3000)
      return;
   last_ms = now;
   c = rows;
   char path[MAX_PATH];
   _snprintf(path, sizeof path - 1, "C:\\Users\\Public\\elish-gdidump-%lu-%u-%ux%u.bmp",
             (unsigned long)GetCurrentProcessId(), dumps, W, H);
   path[sizeof path - 1] = 0;
   HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   if (f == INVALID_HANDLE_VALUE) {
      DebugPrintf("elishumd: gdi dump: cannot create %s (error %lu)\n", path, GetLastError());
      dumps = 8;
      return;
   }
   dumps++;
   /* half size (every 2nd pixel of every 2nd row): ~1.5 MB per window, the ESP has little room */
   const unsigned W2 = W / 2u, H2 = H / 2u;
   const unsigned row = W2 * 4u, img = row * H2;
   uint8_t hdr[54];
   memset(hdr, 0, sizeof hdr);
   hdr[0] = 'B'; hdr[1] = 'M';
   *(uint32_t *)(hdr + 2) = 54u + img;
   *(uint32_t *)(hdr + 10) = 54u;
   *(uint32_t *)(hdr + 14) = 40u;
   *(int32_t *)(hdr + 18) = (int32_t)W2;
   *(int32_t *)(hdr + 22) = -(int32_t)H2;       /* top-down */
   *(uint16_t *)(hdr + 26) = 1;
   *(uint16_t *)(hdr + 28) = 32;
   *(uint32_t *)(hdr + 34) = img;
   DWORD wr;
   WriteFile(f, hdr, sizeof hdr, &wr, NULL);
   uint32_t *line = (uint32_t *)malloc(row);
   for (unsigned y = 0; line && y < H2; y++) {
      const uint32_t *src = (const uint32_t *)(base + (size_t)(y * 2u) * pitch);
      for (unsigned x = 0; x < W2; x++)
         line[x] = src[x * 2u];
      WriteFile(f, line, row, &wr, NULL);
   }
   free(line);
   CloseHandle(f);
   DebugPrintf("elishumd: gdi dump: %s (alloc 0x%x, pitch %u, %u rows changed)\n", path, hAlloc, pitch, c);
}

void
ElishGdiRefresh(Device *pDevice, Resource *pResource)
{
   if (!pResource || !pResource->hGdiAlloc || !pResource->resource || pResource->gdiDirect)
      return;
   const UINT serial = pDevice->present_serial + 1;   /* 0 = never refreshed */
   if (pResource->gdiSerial == serial || pResource->gdiFails >= 8)
      return;
   pResource->gdiSerial = serial;
   if (!pDevice->KTCallbacks.pfnLockCb || !pDevice->KTCallbacks.pfnUnlockCb)
      return;

   D3DDDICB_LOCK lk;
   memset(&lk, 0, sizeof lk);
   lk.hAllocation = pResource->hGdiAlloc;
   lk.Flags.ReadOnly = 1;
   lk.Flags.LockEntire = 1;
   HRESULT hr = pDevice->KTCallbacks.pfnLockCb(pDevice->hDevice, &lk);
   if (FAILED(hr) || !lk.pData) {
      if (++pResource->gdiFails <= 3)
         DebugPrintf("elishumd: gdi: pfnLockCb(alloc 0x%x) = 0x%08lx (fail %u)\n",
                     pResource->hGdiAlloc, (unsigned long)hr, pResource->gdiFails);
      return;
   }
   struct pipe_resource *res = pResource->resource;
   const int64_t t0 = os_time_get_nano();
   const uint8_t *base = (const uint8_t *)lk.pData;
   const unsigned H = res->height0, W = res->width0, pitch = pResource->gdiPitch;
   unsigned uploaded = 0;
   /* elish D1b-4j: D1b-4i uploaded every bound GDI surface whole on every frame (a full-screen
    * one ~16 MB, ~40 ms: the desktop ran at ~12 fps).  Now the first refresh uploads everything
    * and records a hash per row; later refreshes hash every 8th row (phase rotates with the frame,
    * so every row is looked at within 8 frames) and upload only the rows around changed ones. */
   if (!pResource->gdiRowHash) {
      pResource->gdiRowHash = (uint32_t *)calloc(H, sizeof(uint32_t));
      const int64_t h0 = os_time_get_nano();
      for (unsigned y = 0; pResource->gdiRowHash && y < H; y++)
         pResource->gdiRowHash[y] = ElishRowHash(base + (size_t)y * pitch, W);
      /* elish D1b-5c: how fast are GDI surfaces read?  (D1b-5c KMD: Cached allocations.)  Measured
       * on the first surface of at least 2 MB; >= 1500 MB/s -> compare every row on every refresh. */
      const double bytes = (double)H * W * 4;
      if (pDevice->gdi_exact == 0 && pResource->gdiRowHash && bytes >= 2e6) {
         const double ms = (os_time_get_nano() - h0) / 1e6;
         const double mbps = ms > 0 ? bytes / 1e3 / ms : 1e9;
         /* elish D1b-6q: A/B - exact mode forced (D1b-6p: the sampled refresh missed 88 changed rows in
          * one full check; DWM recomposes a changed area once, so a late mirror leaves the old content on
          * screen).  ~70 ms per frame for the full-screen surface.  ELISH_GDI_SAMPLED=1 = old choice. */
         /* elish D1b-6r: D1b-6q (exact forced) left the garbage unchanged -> back to the measured choice;
          * ELISH_GDI_EXACT=1 still forces exact. */
         static int force_exact = -1;
         if (force_exact < 0) {
            char v[4];
            force_exact = GetEnvironmentVariableA("ELISH_GDI_EXACT", v, sizeof v) ? 1 : 0;
         }
         pDevice->gdi_exact = (force_exact || mbps >= 8000) ? 1 : -1;   /* D1b-6z4: 1500 -> 8000, keep sampling */
         DebugPrintf("elishumd: gdi: reading a %ux%u GDI surface: %.1f ms = %.0f MB/s -> %s%s\n", W, H, ms, mbps,
                     pDevice->gdi_exact > 0 ? "every row compared on every refresh"
                                            : "sampled rows + exact rescan around changes",
                     force_exact ? " (D1b-6q: exact forced)" : "");
      }
      struct pipe_box box;
      u_box_2d(0, 0, W, H, &box);
      pDevice->pipe->texture_subdata(pDevice->pipe, res, 0, PIPE_MAP_WRITE | PIPE_MAP_DISCARD_RANGE,
                                     &box, base, pitch, 0);
      uploaded = H;
   } else {
      /* elish D1b-5c: D1b-4j/5b hashed only every 8th row and uploaded +-7 rows around a changed
       * one.  A change confined to rows between samples (a 1-pixel line: the desktop selection
       * rectangle's top/bottom edge being erased) waited up to 8 frames, while DWM recomposed that area
       * once, right away, from the old mirror -> stale lines stayed on the panel ("划两下就会有残留").
       * Now: with fast (Cached) GDI surfaces every row is compared; otherwise the sample only finds
       * WHERE something changed and rows [first-8, last+9) are then compared exactly.
       * Full-check frames (D1b-5b diagnostics) compare everything and count changed rows outside
       * the range the sampled mode would have rescanned. */
      const bool full = pDevice->gdi_full_serial && pDevice->present_serial == pDevice->gdi_full_serial;
      const unsigned phase = pDevice->present_serial & 7u;
      const bool exact = pDevice->gdi_exact > 0;
      unsigned lo = 0, hi = H;            /* rows compared exactly */
      unsigned slo = H, shi = 0;          /* the sampled mode's rescan range (for the statistics) */
      if (!exact) {
         int mn = -1, mx = -1;
         for (unsigned y = phase; y < H; y += 8) {
            if (ElishRowHash(base + (size_t)y * pitch, W) != pResource->gdiRowHash[y]) {
               if (mn < 0)
                  mn = (int)y;
               mx = (int)y;
            }
         }
         if (mn >= 0) {
            slo = mn >= 8 ? (unsigned)mn - 8 : 0;
            shi = (unsigned)mx + 9 < H ? (unsigned)mx + 9 : H;
         }
         if (!full) {
            lo = slo;
            hi = shi;
         }
      }
      if (full)
         pDevice->gdi_full_surfaces++, pDevice->gdi_full_rows += H;
      int rs = -1, re = -1;   /* pending run of changed rows [rs, re) */
      for (unsigned y = lo; y < hi; y++) {
         const uint32_t h = ElishRowHash(base + (size_t)y * pitch, W);
         if (h == pResource->gdiRowHash[y])
            continue;
         pResource->gdiRowHash[y] = h;
         if (full && !exact && (y < slo || y >= shi))
            pDevice->gdi_full_stale++;
         if (rs >= 0 && (int)y <= re + 8) {   /* merge runs closer than 8 rows: fewer uploads */
            re = (int)y + 1;
            continue;
         }
         if (rs >= 0)
            uploaded += ElishGdiUploadRows(pDevice, res, base, pitch, rs, re);
         rs = (int)y;
         re = (int)y + 1;
      }
      if (rs >= 0)
         uploaded += ElishGdiUploadRows(pDevice, res, base, pitch, rs, re);
   }
   pDevice->gdi_ms += (os_time_get_nano() - t0) / 1e6;
   if (pDevice->gdi_full_serial && pDevice->present_serial == pDevice->gdi_full_serial)
      pDevice->gdi_full_ms += (os_time_get_nano() - t0) / 1e6;
   pDevice->gdi_checks++;
   pDevice->gdi_rows += uploaded;
   if (uploaded)
      ElishGdiDump(base, W, H, pitch, pResource->hGdiAlloc, uploaded);   /* elish D1b-6i/6j */
   D3DDDICB_UNLOCK ul;
   memset(&ul, 0, sizeof ul);
   ul.NumAllocations = 1;
   ul.phAllocations = &pResource->hGdiAlloc;
   pDevice->KTCallbacks.pfnUnlockCb(pDevice->hDevice, &ul);

   static unsigned logged;
   if (logged < 12) {
      logged++;
      DebugPrintf("elishumd: gdi: refreshed %ux%u alloc 0x%x (frame %u) rows %u\n", res->width0,
                  res->height0, pResource->hGdiAlloc, pDevice->present_serial, uploaded);
   }
}

/*
 * elish D1b-4k: dirty rows of swap-chain buffers.  DWM's frame went to the framebuffer whole
 * (16 MB, ~25 ms of uncached reads per frame); now only the rows written since the buffer last
 * matched the framebuffer are copied, and nothing at all when nothing was drawn.
 */
static int
ElishDirtyFind(Device *pDevice, struct pipe_resource *res)
{
   for (int i = 0; i < ELISH_DIRTY_SLOTS; i++)
      if (pDevice->edirty[i].res == res)
         return i;
   return -1;
}

void
ElishDirtyAdd(Device *pDevice, struct pipe_resource *res, int y0, int y1)
{
   if (!res || res->target == PIPE_BUFFER)
      return;
   const int i = ElishDirtyFind(pDevice, res);
   if (i < 0)
      return;   /* not a tracked buffer (or unknown already) */
   const int h = (int)res->height0;
   if (y0 < 0)
      y0 = 0;
   if (y1 > h || y1 < 0)
      y1 = h;
   if (y0 >= y1)
      return;
   if (pDevice->edirty[i].y0 >= pDevice->edirty[i].y1) {
      pDevice->edirty[i].y0 = y0;
      pDevice->edirty[i].y1 = y1;
   } else {
      if (y0 < pDevice->edirty[i].y0)
         pDevice->edirty[i].y0 = y0;
      if (y1 > pDevice->edirty[i].y1)
         pDevice->edirty[i].y1 = y1;
   }
}

void
ElishDirtyFull(Device *pDevice, struct pipe_resource *res)
{
   ElishDirtyAdd(pDevice, res, 0, -1);
}

void
ElishDirtyForgetAll(Device *pDevice)
{
   memset(pDevice->edirty, 0, sizeof pDevice->edirty);
}

void
ElishDirtyReset(Device *pDevice, struct pipe_resource *res)
{
   if (!res)
      return;
   int i = ElishDirtyFind(pDevice, res);
   if (i < 0) {
      i = (int)(pDevice->edirty_next++ % ELISH_DIRTY_SLOTS);
      pDevice->edirty[i].res = res;
   }
   pDevice->edirty[i].y0 = pDevice->edirty[i].y1 = 0;
}

bool
ElishDirtyGet(Device *pDevice, struct pipe_resource *res, int *y0, int *y1)
{
   const int i = ElishDirtyFind(pDevice, res);
   if (i < 0)
      return false;
   *y0 = pDevice->edirty[i].y0;
   *y1 = pDevice->edirty[i].y1;
   return true;
}

/* every draw: the rows it can touch (scissor if enabled, else viewport 0) on each bound RT */
void
ElishDirtyDraw(Device *pDevice)
{
   int y0, y1;
   if (pDevice->rs_scissor) {
      y0 = pDevice->sc_y0;
      y1 = pDevice->sc_y1;
   } else {
      y0 = (int)floorf(pDevice->vp_y0);
      y1 = (int)ceilf(pDevice->vp_y1);
   }
   for (unsigned i = 0; i < pDevice->fb.nr_cbufs && i < PIPE_MAX_COLOR_BUFS; i++)
      ElishDirtyAdd(pDevice, pDevice->fb.cbufs[i].texture, y0, y1);
}

void
ElishGdiRefreshTexture(Device *pDevice, struct pipe_resource *texture)
{
   if (!texture || !pDevice->ngdi)
      return;
   for (unsigned i = 0; i < pDevice->ngdi; i++) {
      if (pDevice->gdi[i]->resource == texture) {
         ElishGdiRefresh(pDevice, pDevice->gdi[i]);
         return;
      }
   }
}

void APIENTRY
OpenResource(D3D10DDI_HDEVICE hDevice,                            // IN
             __in const D3D10DDIARG_OPENRESOURCE *pOpenResource,  // IN
             D3D10DDI_HRESOURCE hResource,                        // IN
             D3D10DDI_HRTRESOURCE hRTResource)                    // IN
{
   LOG_ENTRYPOINT();

   /* elish D2k-2: rebuild a resource shared by CreateResource (any process) */
   struct pipe_context *pipe = CastPipeContext(hDevice);
   struct pipe_screen *screen = pipe->screen;
   Resource *pResource = CastResource(hResource);
   memset(pResource, 0, sizeof *pResource);

   const ElishShareInfo *info = NULL;
   if (pOpenResource->pPrivateDriverData &&
       pOpenResource->PrivateDriverDataSize >= sizeof(ElishShareInfo))
      info = (const ElishShareInfo *)pOpenResource->pPrivateDriverData;
   else if (pOpenResource->NumAllocations >= 1 && pOpenResource->pOpenAllocationInfo &&
            pOpenResource->pOpenAllocationInfo[0].pPrivateDriverData &&
            pOpenResource->pOpenAllocationInfo[0].PrivateDriverDataSize >= sizeof(ElishShareInfo))
      info = (const ElishShareInfo *)pOpenResource->pOpenAllocationInfo[0].pPrivateDriverData;

   DebugPrintf("elishumd: share: OpenResource allocations %u, resource data %u B, alloc data %u B\n",
               pOpenResource->NumAllocations, pOpenResource->PrivateDriverDataSize,
               (pOpenResource->NumAllocations && pOpenResource->pOpenAllocationInfo) ?
               pOpenResource->pOpenAllocationInfo[0].PrivateDriverDataSize : 0);
   /* elish D1b-4i: a kernel-made standard allocation (elishrgpu EG_STDALLOC, 32 B private data):
    * GDI redirection surfaces and the like.  Refusing them (E_INVALIDARG) made DWM drop and
    * recreate its device over and over and left every GDI-drawn area black. */
   if ((!info || info->magic != ELISH_SHARE_MAGIC) &&
       pOpenResource->NumAllocations == 1 && pOpenResource->pOpenAllocationInfo &&
       pOpenResource->pOpenAllocationInfo[0].pPrivateDriverData &&
       pOpenResource->pOpenAllocationInfo[0].PrivateDriverDataSize >= sizeof(ElishStdAlloc) &&
       ((const ElishStdAlloc *)pOpenResource->pOpenAllocationInfo[0].pPrivateDriverData)->Magic ==
          ELISH_STDALLOC_MAGIC) {
      ElishOpenStdAlloc(hDevice, pOpenResource, pResource, hRTResource);
      return;
   }
   if (!info || info->magic != ELISH_SHARE_MAGIC || info->version != ELISH_SHARE_VERSION) {
      DebugPrintf("elishumd: share: OpenResource: not an elishumd shared resource\n");
      SetError(hDevice, E_INVALIDARG);
      return;
   }

   struct pipe_resource templat;
   memset(&templat, 0, sizeof templat);
   templat.target = (enum pipe_texture_target)info->target;
   templat.format = (enum pipe_format)info->format;
   templat.width0 = info->width0;
   templat.height0 = info->height0;
   templat.depth0 = info->depth0;
   templat.array_size = info->array_size;
   templat.last_level = info->last_level;
   templat.nr_samples = info->nr_samples;
   templat.nr_storage_samples = info->nr_storage_samples;
   templat.bind = info->bind;
   templat.usage = (enum pipe_resource_usage)info->usage;
   templat.flags = info->flags;

   struct winsys_handle wh;
   memset(&wh, 0, sizeof wh);
   wh.type = WINSYS_HANDLE_TYPE_SHARED;
   wh.handle = (HANDLE)(uintptr_t)info->kmt;
   wh.format = templat.format;

   pResource->resource = screen->resource_from_handle ?
      screen->resource_from_handle(screen, &templat, &wh, 0) : NULL;
   DebugPrintf("elishumd: share: OpenResource %ux%u %s from KMT 0x%x (pid %u) -> %p\n",
               info->width0, info->height0, util_format_short_name(templat.format),
               info->kmt, info->pid, pResource->resource);
   if (!pResource->resource) {
      SetError(hDevice, E_OUTOFMEMORY);
      return;
   }

   pResource->Format = (DXGI_FORMAT)info->dxgi_format;
   pResource->MipLevels = info->mip_levels;
   pResource->buffer = false;
   pResource->NumSubResources = info->mip_levels * info->array_size;
   pResource->transfers = (struct pipe_transfer **)calloc(pResource->NumSubResources,
                                                          sizeof *pResource->transfers);
   pResource->hRTResource = hRTResource.handle;
   pResource->opened = true;
   pResource->kmt = info->kmt;
   CastDevice(hDevice)->shared_count++;   /* D2l */
   /* elish D1b-6n: a window-sized app buffer opened by DWM starts the frame dumps (DxgiFns.cpp) */
   if (info->width0 >= 600 && info->height0 >= 600 && info->pid != GetCurrentProcessId()) {
      pipe_resource_reference(&g_elish_dump_src, pResource->resource);
      g_elish_dump_trigger_ms = GetTickCount64();
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * DestroyResource --
 *
 *    The DestroyResource function destroys the specified resource
 *    object. The resource object can be destoyed only if it is not
 *    currently bound to a display device, and if all views that
 *    refer to the resource are also destroyed.
 *
 * ----------------------------------------------------------------------
 */


void APIENTRY
DestroyResource(D3D10DDI_HDEVICE hDevice,       // IN
                D3D10DDI_HRESOURCE hResource)   // IN
{
   LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   Resource *pResource = CastResource(hResource);
   ElishStaleForget(pResource->resource);   /* elish D1b-6c */

   if (pResource->so_target) {
      pipe_so_target_reference(&pResource->so_target, NULL);
   }

   for (UINT SubResource = 0; SubResource < pResource->NumSubResources; ++SubResource) {
      if (pResource->transfers[SubResource]) {
         if (pResource->buffer) {
            pipe_buffer_unmap(pipe, pResource->transfers[SubResource]);
         } else {
            pipe_texture_unmap(pipe, pResource->transfers[SubResource]);
         }
         pResource->transfers[SubResource] = NULL;
      }
   }
   free(pResource->transfers);

   /* elish D1b-4i: drop an opened GDI surface from the device list */
   const UINT gdi_alloc = pResource->hGdiAlloc;
   if (pResource->hGdiAlloc) {
      Device *pDev = CastDevice(hDevice);
      for (unsigned i = 0; i < pDev->ngdi; i++) {
         if (pDev->gdi[i] == pResource) {
            pDev->gdi[i] = pDev->gdi[--pDev->ngdi];
            break;
         }
      }
      pResource->hGdiAlloc = 0;
      free(pResource->gdiRowHash);
      pResource->gdiRowHash = NULL;
   }

   if (pResource->shareRes)
      ElishShadowRemove(pResource);   /* elish D1b-6t */
   pipe_resource_reference(&pResource->resource, NULL);
   pipe_resource_reference(&pResource->shareRes, NULL);   /* elish D1b-6s */

   /* elish D1b-6: a GDI surface sampled in place: let the GPU finish whatever still reads it, then
    * give back the GPU VA, the CPU view and the residency (turnip's BO never touches them) */
   if (pResource->gdiDirect) {
      Device *pDev = CastDevice(hDevice);
      struct pipe_fence_handle *f = NULL;
      pipe->flush(pipe, &f, 0);
      if (f) {
         pipe->screen->fence_finish(pipe->screen, NULL, f, OS_TIMEOUT_INFINITE);
         pipe->screen->fence_reference(pipe->screen, &f, NULL);
      }
      ElishGdiDirectRelease(pDev, pResource, gdi_alloc);
      pResource->gdiDirect = false;
   }

   /* elish D2l: one shared resource fewer on this device */
   if (pResource->shared_alloc || pResource->opened) {
      Device *pDev = CastDevice(hDevice);
      if (pDev->shared_count > 0)
         pDev->shared_count--;
      pResource->opened = false;
   }

   /* elish D2k-2: release the runtime placeholder allocation of a shared resource */
   if (pResource->shared_alloc) {
      Device *pDevice = CastDevice(hDevice);
      D3DDDICB_DEALLOCATE d;
      memset(&d, 0, sizeof d);
      d.hResource = pResource->hRTResource;
      if (pDevice->KTCallbacks.pfnDeallocateCb) {
         HRESULT hr = pDevice->KTCallbacks.pfnDeallocateCb(pDevice->hDevice, &d);
         DebugPrintf("elishumd: share: pfnDeallocateCb(KMT 0x%x) = 0x%08lx\n",
                     pResource->kmt, (unsigned long)hr);
      }
      pResource->shared_alloc = false;
   }

   /* elish D1b-4a: release the runtime primary allocation */
   if (pResource->hPrimaryAlloc) {
      Device *pDevice = CastDevice(hDevice);
      D3DDDICB_DEALLOCATE d;
      memset(&d, 0, sizeof d);
      d.hResource = pResource->hRTResource;
      if (pDevice->KTCallbacks.pfnDeallocateCb) {
         HRESULT hr = pDevice->KTCallbacks.pfnDeallocateCb(pDevice->hDevice, &d);
         static unsigned dlogged;
         if (dlogged < 6) {
            dlogged++;
            DebugPrintf("elishumd: primary: pfnDeallocateCb(0x%x) = 0x%08lx\n", pResource->hPrimaryAlloc,
                        (unsigned long)hr);
         }
      }
      pResource->hPrimaryAlloc = 0;
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceMap --
 *
 *    The ResourceMap function maps a subresource of a resource.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceMap(D3D10DDI_HDEVICE hDevice,                                // IN
            D3D10DDI_HRESOURCE hResource,                            // IN
            UINT SubResource,                                        // IN
            D3D10_DDI_MAP DDIMap,                                    // IN
            UINT Flags,                                              // IN
            __out D3D10DDI_MAPPED_SUBRESOURCE *pMappedSubResource)   // OUT
{
   LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   Resource *pResource = CastResource(hResource);
   struct pipe_resource *resource = pResource->resource;
   ElishStaleResolve(pipe, resource, DDIMap == D3D10_DDI_MAP_WRITE_DISCARD);   /* elish D1b-6c */
   if (DDIMap != D3D10_DDI_MAP_READ)   /* elish D1b-6z2 */
      ElishSyncCpuWrite(pipe, !pResource->buffer ? 0u : DDIMap == D3D10_DDI_MAP_WRITE_DISCARD ? 1u : DDIMap == D3D10_DDI_MAP_WRITE_NOOVERWRITE ? 2u : 0u);

   unsigned usage;
   switch (DDIMap) {
   case D3D10_DDI_MAP_READ:
      usage = PIPE_MAP_READ;
      break;
   case D3D10_DDI_MAP_READWRITE:
      usage = PIPE_MAP_READ | PIPE_MAP_WRITE;
      break;
   case D3D10_DDI_MAP_WRITE:
      usage = PIPE_MAP_WRITE;
      break;
   case D3D10_DDI_MAP_WRITE_DISCARD:
      usage = PIPE_MAP_WRITE;
      if (resource->last_level == 0 && resource->array_size == 1) {
         usage |= PIPE_MAP_DISCARD_WHOLE_RESOURCE;
      } else {
         usage |= PIPE_MAP_DISCARD_RANGE;
      }
      break;
   case D3D10_DDI_MAP_WRITE_NOOVERWRITE:
      usage = PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED;
      break;
   default:
      assert(0);
      return;
   }

   assert(SubResource < pResource->NumSubResources);

   unsigned level;
   struct pipe_box box;
   subResourceBox(resource, SubResource, &level, &box);

   assert(!pResource->transfers[SubResource]);

   void *map;
   if (pResource->buffer) {
      map = pipe->buffer_map(pipe,
                             resource,
                             level,
                             usage,
                             &box,
                             &pResource->transfers[SubResource]);
   } else {
      map = pipe->texture_map(pipe,
                              resource,
                              level,
                              usage,
                              &box,
                              &pResource->transfers[SubResource]);
   }
   if (!map) {
      DebugPrintf("%s: failed to map resource\n", __func__);
      SetError(hDevice, E_FAIL);
      return;
   }

   if (usage & PIPE_MAP_WRITE)
      ElishDirtyFull(CastDevice(hDevice), resource);   /* elish D1b-4k: CPU writes */
   pMappedSubResource->pData = map;
   pMappedSubResource->RowPitch = pResource->transfers[SubResource]->stride;
   pMappedSubResource->DepthPitch = pResource->transfers[SubResource]->layer_stride;
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceUnmap --
 *
 *    The ResourceUnmap function unmaps a subresource of a resource.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceUnmap(D3D10DDI_HDEVICE hDevice,      // IN
              D3D10DDI_HRESOURCE hResource,  // IN
              UINT SubResource)              // IN
{
   LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   Resource *pResource = CastResource(hResource);

   assert(SubResource < pResource->NumSubResources);

   if (pResource->transfers[SubResource]) {
      if (pResource->buffer) {
         pipe_buffer_unmap(pipe, pResource->transfers[SubResource]);
      } else {
         pipe_texture_unmap(pipe, pResource->transfers[SubResource]);
      }
      pResource->transfers[SubResource] = NULL;
   }
}


/*
 *----------------------------------------------------------------------
 *
 * areResourcesCompatible --
 *
 *      Check whether two resources can be safely passed to
 *      pipe_context::resource_copy_region method.
 *
 * Results:
 *      As above.
 *
 * Side effects:
 *      None.
 *
 *----------------------------------------------------------------------
 */

static bool
areResourcesCompatible(const struct pipe_resource *src_resource, // IN
                       const struct pipe_resource *dst_resource) // IN
{
   if (src_resource->format == dst_resource->format) {
      /*
       * Trivial.
       */

      return true;
   } else if (src_resource->target == PIPE_BUFFER &&
              dst_resource->target == PIPE_BUFFER) {
      /*
       * Buffer resources are merely a collection of bytes.
       */

      return true;
   } else {
      /*
       * Check whether the formats are supported by
       * the resource_copy_region method.
       */

      const struct util_format_description *src_format_desc;
      const struct util_format_description *dst_format_desc;

      src_format_desc = util_format_description(src_resource->format);
      dst_format_desc = util_format_description(dst_resource->format);

      assert(src_format_desc->block.width  == dst_format_desc->block.width);
      assert(src_format_desc->block.height == dst_format_desc->block.height);
      assert(src_format_desc->block.bits   == dst_format_desc->block.bits);

      return util_is_format_compatible(src_format_desc, dst_format_desc);
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceCopy --
 *
 *    The ResourceCopy function copies an entire source
 *    resource to a destination resource.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceCopy(D3D10DDI_HDEVICE hDevice,          // IN
             D3D10DDI_HRESOURCE hDstResource,   // IN
             D3D10DDI_HRESOURCE hSrcResource)   // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   if (!CheckPredicate(pDevice)) {
      return;
   }

   struct pipe_context *pipe = pDevice->pipe;
   Resource *pDstResource = CastResource(hDstResource);
   Resource *pSrcResource = CastResource(hSrcResource);
   ElishGdiRefresh(pDevice, pSrcResource);   /* elish D1b-4i */
   struct pipe_resource *dst_resource = pDstResource->resource;
   struct pipe_resource *src_resource = pSrcResource->resource;
   /* elish D1b-6t host bed: ELISH_SHADOW_TEST=2 reads whole-resource copies from the SHARED side of a
    * shadowed resource - dwmcmp's readback then shows what DWM would see after the scene's Flush */
   {
      static int shadow_read = -1;
      if (shadow_read < 0) {
         char v[4] = "";
         shadow_read = (GetEnvironmentVariableA("ELISH_SHADOW_TEST", v, sizeof v) && v[0] == '2') ? 1 : 0;
      }
      if (shadow_read && pSrcResource->shareRes)
         src_resource = pSrcResource->shareRes;
   }
   bool compatible;
   ElishDirtyFull(pDevice, dst_resource);   /* elish D1b-4k */
   ElishStaleResolve(pipe, src_resource, false);   /* elish D1b-6c */
   ElishStaleResolve(pipe, dst_resource, true);

   assert(dst_resource->target == src_resource->target);
   assert(dst_resource->width0 == src_resource->width0);
   assert(dst_resource->height0 == src_resource->height0);
   assert(dst_resource->depth0 == src_resource->depth0);
   assert(dst_resource->last_level == src_resource->last_level);
   assert(dst_resource->array_size == src_resource->array_size);

   compatible = areResourcesCompatible(src_resource, dst_resource);

   /* could also use one 3d copy for arrays */
   for (unsigned layer = 0; layer < dst_resource->array_size; ++layer) {
      for (unsigned level = 0; level <= dst_resource->last_level; ++level) {
         struct pipe_box box;
         box.x = 0;
         box.y = 0;
         box.z = 0 + layer;
         box.width  = u_minify(dst_resource->width0,  level);
         box.height = u_minify(dst_resource->height0, level);
         box.depth  = u_minify(dst_resource->depth0,  level);

	 if (compatible) {
            pipe->resource_copy_region(pipe,
                                       dst_resource, level,
                                       0, 0, layer,
                                       src_resource, level,
                                       &box);
         } else {
            util_resource_copy_region(pipe,
                                      dst_resource, level,
                                      0, 0, layer,
                                      src_resource, level,
                                      &box);
         }
      }
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceCopyRegion --
 *
 *    The ResourceCopyRegion function copies a source subresource
 *    region to a location on a destination subresource.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceCopyRegion(D3D10DDI_HDEVICE hDevice,                // IN
                   D3D10DDI_HRESOURCE hDstResource,         // IN
                   UINT DstSubResource,                     // IN
                   UINT DstX,                               // IN
                   UINT DstY,                               // IN
                   UINT DstZ,                               // IN
                   D3D10DDI_HRESOURCE hSrcResource,         // IN
                   UINT SrcSubResource,                     // IN
                   __in_opt const D3D10_DDI_BOX *pSrcBox)   // IN (optional)
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   if (!CheckPredicate(pDevice)) {
      return;
   }

   struct pipe_context *pipe = pDevice->pipe;
   Resource *pDstResource = CastResource(hDstResource);
   Resource *pSrcResource = CastResource(hSrcResource);
   ElishGdiRefresh(pDevice, pSrcResource);   /* elish D1b-4i */
   struct pipe_resource *dst_resource = pDstResource->resource;
   struct pipe_resource *src_resource = pSrcResource->resource;
   ElishStaleResolve(pipe, src_resource, false);   /* elish D1b-6c */
   ElishStaleResolve(pipe, dst_resource, false);
   /* elish D1b-4k: rows written in the destination (any other subresource: all) */
   if (DstSubResource == 0 && pSrcBox)
      ElishDirtyAdd(pDevice, dst_resource, (int)DstY, (int)(DstY + (pSrcBox->bottom - pSrcBox->top)));
   else if (DstSubResource == 0 && src_resource && src_resource->target != PIPE_BUFFER)
      ElishDirtyAdd(pDevice, dst_resource, (int)DstY, (int)(DstY + src_resource->height0));
   else
      ElishDirtyFull(pDevice, dst_resource);

   /* D1b-3n: copies during the logged window of frames */
   if (g_elish_ddi_window) {
      static unsigned clogged;
      if (clogged < 200) {
         clogged++;
         char l[200];
         _snprintf(l, sizeof l - 1, "copyregion dst %p %ux%u <- src %p %ux%u at %u,%u box %d,%d-%d,%d",
                   (void *)dst_resource, dst_resource->width0, dst_resource->height0,
                   (void *)src_resource, src_resource->width0, src_resource->height0, DstX, DstY,
                   pSrcBox ? (int)pSrcBox->left : -1, pSrcBox ? (int)pSrcBox->top : -1,
                   pSrcBox ? (int)pSrcBox->right : -1, pSrcBox ? (int)pSrcBox->bottom : -1);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }

   unsigned dst_level = DstSubResource % (dst_resource->last_level + 1);
   unsigned dst_layer = DstSubResource / (dst_resource->last_level + 1);
   unsigned src_level = SrcSubResource % (src_resource->last_level + 1);
   unsigned src_layer = SrcSubResource / (src_resource->last_level + 1);

   /* elish D1b-6r: copies touching mips / arrays / a format change */
   if (g_elish_trace && src_resource->target != PIPE_BUFFER &&
       (dst_resource->last_level || dst_resource->array_size > 1 || src_resource->last_level ||
        src_resource->array_size > 1 || src_resource->format != dst_resource->format || DstSubResource ||
        SrcSubResource)) {
      static unsigned rlogged;
      if (rlogged < 80) {
         rlogged++;
         char l[260];
         _snprintf(l, sizeof l - 1, "elishumd: D1b-6r: copyregion dst fmt %d %ux%u mips %u arr %u sub %u (lvl %u layer %u) at %u,%u,%u <- src fmt %d %ux%u mips %u arr %u sub %u (lvl %u layer %u) box %d,%d,%d-%d,%d,%d",
                   (int)dst_resource->format, dst_resource->width0, dst_resource->height0,
                   dst_resource->last_level + 1u, (unsigned)dst_resource->array_size, DstSubResource, dst_level,
                   dst_layer, DstX, DstY, DstZ, (int)src_resource->format, src_resource->width0,
                   src_resource->height0, src_resource->last_level + 1u, (unsigned)src_resource->array_size,
                   SrcSubResource, src_level, src_layer, pSrcBox ? (int)pSrcBox->left : -1,
                   pSrcBox ? (int)pSrcBox->top : -1, pSrcBox ? (int)pSrcBox->front : -1,
                   pSrcBox ? (int)pSrcBox->right : -1, pSrcBox ? (int)pSrcBox->bottom : -1,
                   pSrcBox ? (int)pSrcBox->back : -1);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }

   struct pipe_box src_box;
   if (pSrcBox) {
      src_box.x = pSrcBox->left;
      src_box.y = pSrcBox->top;
      src_box.z = pSrcBox->front + src_layer;
      src_box.width  = pSrcBox->right  - pSrcBox->left;
      src_box.height = pSrcBox->bottom - pSrcBox->top;
      src_box.depth  = pSrcBox->back   - pSrcBox->front;
   } else {
      src_box.x = 0;
      src_box.y = 0;
      src_box.z = 0 + src_layer;
      src_box.width  = u_minify(src_resource->width0,  src_level);
      src_box.height = u_minify(src_resource->height0, src_level);
      src_box.depth  = u_minify(src_resource->depth0,  src_level);
   }

   if (areResourcesCompatible(src_resource, dst_resource)) {
      pipe->resource_copy_region(pipe,
                                 dst_resource, dst_level,
                                 DstX, DstY, DstZ + dst_layer,
                                 src_resource, src_level,
                                 &src_box);
   } else {
      util_resource_copy_region(pipe,
                                dst_resource, dst_level,
                                DstX, DstY, DstZ + dst_layer,
                                src_resource, src_level,
                                &src_box);
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceResolveSubResource --
 *
 *    The ResourceResolveSubResource function resolves
 *    multiple samples to one pixel.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceResolveSubResource(D3D10DDI_HDEVICE hDevice,        // IN
                           D3D10DDI_HRESOURCE hDstResource, // IN
                           UINT DstSubResource,             // IN
                           D3D10DDI_HRESOURCE hSrcResource, // IN
                           UINT SrcSubResource,             // IN
                           DXGI_FORMAT ResolveFormat)       // IN
{
   LOG_UNSUPPORTED_ENTRYPOINT();
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceIsStagingBusy --
 *
 *    The ResourceIsStagingBusy function determines whether a
 *    resource is currently being used by the graphics pipeline.
 *
 * ----------------------------------------------------------------------
 */

BOOL APIENTRY
ResourceIsStagingBusy(D3D10DDI_HDEVICE hDevice,       // IN
                      D3D10DDI_HRESOURCE hResource)   // IN
{
   LOG_ENTRYPOINT();

   /* ignore */

   return false;
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceReadAfterWriteHazard --
 *
 *    The ResourceReadAfterWriteHazard function informs the user-mode
 *    display driver that the specified resource was used as an output
 *    from the graphics processing unit (GPU) and that the resource
 *    will be used as an input to the GPU.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceReadAfterWriteHazard(D3D10DDI_HDEVICE hDevice,      // IN
                             D3D10DDI_HRESOURCE hResource)  // IN
{
   LOG_ENTRYPOINT();

   /* Not actually necessary */
}


/*
 * ----------------------------------------------------------------------
 *
 * ResourceUpdateSubResourceUP --
 *
 *    The ResourceUpdateSubresourceUP function updates a
 *    destination subresource region from a source
 *    system memory region.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
ResourceUpdateSubResourceUP(D3D10DDI_HDEVICE hDevice,                // IN
                            D3D10DDI_HRESOURCE hDstResource,         // IN
                            UINT DstSubResource,                     // IN
                            __in_opt const D3D10_DDI_BOX *pDstBox,   // IN
                            __in const void *pSysMemUP,              // IN
                            UINT RowPitch,                           // IN
                            UINT DepthPitch)                         // IN
{
   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   if (!CheckPredicate(pDevice)) {
      return;
   }

   struct pipe_context *pipe = pDevice->pipe;
   Resource *pDstResource = CastResource(hDstResource);
   struct pipe_resource *dst_resource = pDstResource->resource;
   ElishStaleResolve(pipe, dst_resource, false);   /* elish D1b-6c */
   ElishSyncCpuWrite(pipe, pDstResource->buffer ? 3u : 4u);   /* elish D1b-6z2/6z5 */
   if (DstSubResource == 0 && pDstBox)   /* elish D1b-4k */
      ElishDirtyAdd(pDevice, dst_resource, (int)pDstBox->top, (int)pDstBox->bottom);
   else
      ElishDirtyFull(pDevice, dst_resource);

   /* D1b-3n: what DWM uploads during the logged window of frames */
   if (g_elish_ddi_window) {
      static unsigned ulogged;
      if (ulogged < 200) {
         ulogged++;
         char l[200];
         _snprintf(l, sizeof l - 1, "upload dst %p %ux%u fmt %d sub %u box %d,%d-%d,%d pitch %u",
                   (void *)dst_resource, dst_resource->width0, dst_resource->height0, (int)dst_resource->format,
                   DstSubResource, pDstBox ? (int)pDstBox->left : -1, pDstBox ? (int)pDstBox->top : -1,
                   pDstBox ? (int)pDstBox->right : -1, pDstBox ? (int)pDstBox->bottom : -1, RowPitch);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }

   /* elish D1b-6r: texture uploads - into mips / arrays (first 60), boxed into one-level textures (40) */
   if (g_elish_trace && dst_resource->target != PIPE_BUFFER) {
      static unsigned mlogged, blogged;
      const bool multi = dst_resource->last_level || dst_resource->array_size > 1;
      if ((multi && mlogged < 60) || (!multi && pDstBox && blogged < 40)) {
         if (multi) mlogged++; else blogged++;
         char l[240];
         _snprintf(l, sizeof l - 1, "elishumd: D1b-6r: upload dst fmt %d %ux%u mips %u arr %u sub %u box %d,%d,%d-%d,%d,%d pitch %u depthpitch %u",
                   (int)dst_resource->format, dst_resource->width0, dst_resource->height0,
                   dst_resource->last_level + 1u, (unsigned)dst_resource->array_size, DstSubResource,
                   pDstBox ? (int)pDstBox->left : -1, pDstBox ? (int)pDstBox->top : -1,
                   pDstBox ? (int)pDstBox->front : -1, pDstBox ? (int)pDstBox->right : -1,
                   pDstBox ? (int)pDstBox->bottom : -1, pDstBox ? (int)pDstBox->back : -1, RowPitch, DepthPitch);
         l[sizeof l - 1] = 0;
         ElishTraceLine(l);
      }
   }

   unsigned level;
   struct pipe_box box;

   if (pDstBox) {
      UINT DstMipLevels = dst_resource->last_level + 1;
      level = DstSubResource % DstMipLevels;
      unsigned dst_layer = DstSubResource / DstMipLevels;
      box.x = pDstBox->left;
      box.y = pDstBox->top;
      box.z = pDstBox->front + dst_layer;
      box.width  = pDstBox->right  - pDstBox->left;
      box.height = pDstBox->bottom - pDstBox->top;
      box.depth  = pDstBox->back   - pDstBox->front;
   } else {
      subResourceBox(dst_resource, DstSubResource, &level, &box);
   }

   struct pipe_transfer *transfer;
   void *map;
   if (pDstResource->buffer) {
      map = pipe->buffer_map(pipe,
                              dst_resource,
                              level,
                              PIPE_MAP_WRITE | PIPE_MAP_DISCARD_RANGE,
                              &box,
                              &transfer);
   } else {
      map = pipe->texture_map(pipe,
                              dst_resource,
                              level,
                              PIPE_MAP_WRITE | PIPE_MAP_DISCARD_RANGE,
                              &box,
                              &transfer);
   }
   assert(map);
   if (map) {
      for (int z = 0; z < box.depth; ++z) {
         uint8_t *dst = (uint8_t*)map + z*transfer->layer_stride;
         const uint8_t *src = (const uint8_t*)pSysMemUP + z*DepthPitch;
         util_copy_rect(dst,
                        dst_resource->format,
                        transfer->stride,
                        0, 0, box.width, box.height,
                        src,
                        RowPitch,
                        0, 0);
      }
      if (pDstResource->buffer) {
         pipe_buffer_unmap(pipe, transfer);
      } else {
         pipe_texture_unmap(pipe, transfer);
      }
   }
}

