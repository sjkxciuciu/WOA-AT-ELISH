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
 * State.h --
 *    State declarations.
 */


#include "DriverIncludes.h"
#include "util/u_hash_table.h"
#include "cso_cache/cso_context.h"

#define SUPPORT_MSAA 0
#define SUPPORT_D3D10_1 1   /* elish D2g-1: FL 10_1 (the 10.1 entry points exist upstream) */
#define SUPPORT_D3D11 1     /* elish D2g-2: D3D11.0 DDI (FL 11_0); CS/HS/DS/UAV are stubs for now */


struct Adapter
{
   struct pipe_screen *screen;
};


static inline Adapter *
CastAdapter(D3D10DDI_HADAPTER hAdapter)
{
   return static_cast<Adapter *>(hAdapter.pDrvPrivate);
}

struct Shader
{
   void *handle;
   uint type;
   struct pipe_shader_state state;
   unsigned output_mapping[PIPE_MAX_SHADER_OUTPUTS];
   bool output_resolved;
   unsigned cs_block[3];   /* elish D2h: compute thread group size */

   /* elish D2i: tessellation.  HS: the tess state its declarations set.  DS: a copy of
    * the bytecode and TES variants per (partitioning, output primitive) of the HS. */
   int tess_partitioning;
   int tess_output_primitive;
   unsigned *ds_code;
   struct {
      int key;
      void *handle;
      const struct tgsi_token *tokens;
   } ds_var[4];
   unsigned ds_nvar;
};

/* elish D2h: unordered access view */
struct UnorderedAccessView
{
   struct pipe_resource *resource;
   enum pipe_format format;      /* typed view format (R32_UINT for raw/structured) */
   bool buffer;
   unsigned offset, size;        /* buffers: byte range */
   unsigned level, first_layer, last_layer;
};

#define ELISH_CS_UAV_SLOTS 8

struct Query;
struct ElementLayout;

struct Device
{
   struct pipe_context *pipe;

   struct cso_context *cso;
   struct pipe_framebuffer_state fb;
   struct pipe_vertex_buffer vertex_buffers[PIPE_MAX_ATTRIBS];
   unsigned vertex_strides[PIPE_MAX_ATTRIBS];
   struct pipe_resource *index_buffer;
   unsigned restart_index;
   unsigned index_size;
   unsigned ib_offset;
   void *samplers[MESA_SHADER_STAGES][PIPE_MAX_SAMPLERS];
   struct pipe_sampler_view *sampler_views[MESA_SHADER_STAGES][PIPE_MAX_SHADER_SAMPLER_VIEWS];

   void *empty_fs;
   void *empty_vs;

   enum mesa_prim primitive;

   struct pipe_stream_output_target *so_targets[PIPE_MAX_SO_BUFFERS];
   struct pipe_stream_output_target *draw_so_target;
   Shader *bound_empty_gs;
   Shader *bound_vs;
   /* elish D1b-3i: CSO handles bound in the pipe (gallium forbids deleting a bound shader:
    * zink kept a freed program as curr_program and DWM crashed at device teardown) */
   void *bound_vs_handle, *bound_fs_handle, *bound_gs_handle;

   unsigned max_dual_source_render_targets;

   D3D10DDI_HRTCORELAYER  hRTCoreLayer;

   HANDLE hDevice;
   HANDLE hContext;

   D3DDDI_DEVICECALLBACKS KTCallbacks;
   D3D10DDI_CORELAYER_DEVICECALLBACKS UMCallbacks;
   DXGI_DDI_BASE_CALLBACKS *pDXGIBaseCallbacks;

   INT LastEmittedQuerySeqNo;
   INT LastFinishedQuerySeqNo;

   Query *pPredicate;
   BOOL PredicateValue;

   ElementLayout *element_layout;
   BOOL velems_changed;
   BOOL vbuffers_changed;

   /* elish D2h: compute */
   Shader *bound_cs;
   UnorderedAccessView *cs_uavs[ELISH_CS_UAV_SLOTS];

   /* elish D2i: tessellation */
   Shader *bound_hs;
   Shader *bound_ds;
   void *bound_tes;
   bool tess_dirty;
   unsigned patch_vertices;

   /* elish D2l: shared resources created or opened on this device (Flush waits when > 0) */
   int shared_count;

   /* elish D1b-4i: kernel-made GDI surfaces (window redirection, wallpaper) opened by DWM.
    * Their pixels live in the WDDM allocation (written by win32k on the CPU); a zink texture
    * mirrors them and is refreshed at most once per Present when DWM samples or copies it. */
#define ELISH_MAX_GDI 128
   struct Resource *gdi[ELISH_MAX_GDI];
   unsigned ngdi;
   unsigned present_serial;
   /* elish D1b-4j: GDI refresh cost since the last report (logged every 200 frames) */
   double gdi_ms;
   unsigned gdi_checks, gdi_rows;
   /* elish D1b-5b: full GDI check on frame gdi_full_serial (every row hashed: rows the 1-in-8 sampling
    * had missed are counted, logged and uploaded) */
   unsigned gdi_full_serial, gdi_full_surfaces, gdi_full_stale, gdi_full_rows;
   double gdi_full_ms;
   /* elish D1b-5c: 1 = GDI surfaces read fast (Cached allocations): every row is compared on every
    * refresh; -1 = slow (uncached): sampled, with an exact rescan around detected changes; 0 unknown
    * (= sampled until a surface of >= 2 MB was measured) */
   int gdi_exact;
   /* elish D1b-6: GDI surfaces sampled by the GPU in place (no mirror, no compare): the paging queue
    * used to make them resident / map them, its fence, and counters */
   UINT gdi_paging_queue;
   volatile UINT64 *gdi_paging_fence;
   unsigned gdi_direct_ok, gdi_direct_fail;

   /* elish D1b-4k: rows written since a swap-chain buffer last matched the framebuffer.  Entries
    * exist only for buffers that were presented (or refilled by the rotation copy); a buffer with
    * no entry is "unknown" and is presented whole.  y0 >= y1 = nothing written. */
#define ELISH_DIRTY_SLOTS 8
   struct { struct pipe_resource *res; int y0, y1; } edirty[ELISH_DIRTY_SLOTS];
   unsigned edirty_next;
   bool rs_scissor;
   int sc_y0, sc_y1;
   float vp_y0, vp_y1;
   /* elish D1b-6u: rest of viewport / scissor 0 and VS constant buffer 0, for the draw capture */
   int sc_x0, sc_x1;
   float vp_x0, vp_x1;
   struct pipe_resource *vs_cb0;
   unsigned vs_cb0_off, vs_cb0_size;
};

/* elish D1b-6u: draw capture of the frames DWM dumps (Draw.cpp) */
extern bool g_elish_draw_arm;
void ElishDrawRec(struct Device *pDevice, const char *kind, unsigned count, unsigned start, int base,
                  unsigned instances, unsigned start_instance);
void ElishDrawFrameEnd(bool dumped, unsigned slot);
/* elish D1b-6v: write the recorded draws (if any) to path with a header note, reset; returns bytes */
unsigned ElishDrawWrite(const char *path, const char *note);
/* elish D1b-6v: burst capture when DWM creates a big render target (DxgiFns.cpp) */
void ElishBurstNewRt(struct pipe_resource *res);
bool ElishBurstFrame(struct pipe_context *pipe, struct pipe_resource *frame, bool test);
void ElishSyncCpuWrite(struct pipe_context *pipe, unsigned kind);   /* elish D1b-6z2/6z5 (Draw.cpp) */
/* kinds: 0 map WRITE/READWRITE, 1 map WRITE_DISCARD, 2 map WRITE_NOOVERWRITE, 3 UpdateSubresourceUP buffer, 4 UpdateSubresourceUP texture */

/* elish D1b-4k: dirty-row tracking of swap-chain buffers (Resource.cpp) */
void ElishDirtyAdd(struct Device *pDevice, struct pipe_resource *res, int y0, int y1);
void ElishDirtyFull(struct Device *pDevice, struct pipe_resource *res);
void ElishDirtyForgetAll(struct Device *pDevice);
void ElishDirtyReset(struct Device *pDevice, struct pipe_resource *res);
bool ElishDirtyGet(struct Device *pDevice, struct pipe_resource *res, int *y0, int *y1);
void ElishDirtyDraw(struct Device *pDevice);


static inline Device *
CastDevice(D3D10DDI_HDEVICE hDevice)
{
   return static_cast<Device *>(hDevice.pDrvPrivate);
}


static inline struct pipe_context *
CastPipeContext(D3D10DDI_HDEVICE hDevice)
{
   Device *pDevice = CastDevice(hDevice);
   return pDevice ? pDevice->pipe : NULL;
}


static inline Device *
CastDevice(DXGI_DDI_HDEVICE hDevice)
{
   return reinterpret_cast<Device *>(hDevice);
}


static inline struct pipe_context *
CastPipeDevice(DXGI_DDI_HDEVICE hDevice)
{
   Device *pDevice = CastDevice(hDevice);
   return pDevice ? pDevice->pipe : NULL;
}


static inline void
SetError(D3D10DDI_HDEVICE hDevice, HRESULT hr)
{
   if (FAILED(hr)) {
      Device *pDevice = CastDevice(hDevice);
      pDevice->UMCallbacks.pfnSetErrorCb(pDevice->hRTCoreLayer, hr);
   }
}


struct Resource
{
   DXGI_FORMAT Format;
   UINT MipLevels;
   UINT NumSubResources;
   bool buffer;
   struct pipe_resource *resource;
   struct pipe_transfer **transfers;
   struct pipe_stream_output_target *so_target;
   UINT ByteStride;   /* elish D2h: D3D11 structured buffer stride */
   /* elish D2k-2: D3D11 shared resources */
   HANDLE hRTResource;   /* runtime handle (pfnDeallocateCb) */
   bool shared_alloc;    /* we made the runtime placeholder allocation */
   bool opened;          /* opened from another process / device */
   UINT kmt;             /* global (KMT) handle of the real GPU memory */
   UINT hShareAlloc;     /* elish D1b-6m: the runtime allocation made for sharing (pfnPresentCb source) */
   /* elish D1b-6s: an app's shared PRESENT buffer (the one DWM opens and samples).  The app renders into a
    * private shadow (resource); each present copies the finished frame in here.  NULL = no shadow. */
   struct pipe_resource *shareRes;
   /* elish D1b-4a: runtime primary allocation (pfnAllocateCb, Flags.Primary) for DWM's flip chain;
    * handed to DXGI's pfnPresentCb so dxgkrnl flips and reports completion.  0 = none. */
   UINT hPrimaryAlloc;
   /* elish D1b-4i: opened kernel GDI surface (0 = not one): allocation, pitch, last refresh */
   UINT hGdiAlloc;
   UINT gdiPitch;
   UINT gdiSerial;
   UINT gdiFails;
   /* elish D1b-4j: per-row hashes (rows sampled in 8 rotating phases) - only changed rows upload */
   uint32_t *gdiRowHash;
   /* elish D1b-6: the texture IS the GDI allocation (GPU VA mapped through the runtime, imported into
    * turnip by token); ElishGdiRefresh does nothing.  Released in DestroyResource. */
   bool gdiDirect;
   bool gdiLocked;       /* CPU view held (pfnLockCb) for turnip's host-transfer path */
   bool gdiResident;     /* pfnMakeResidentCb succeeded (evict on release) */
   unsigned gdiToken;
   UINT64 gdiVa, gdiVaSize;
};

/* elish D1b-6c: swap-chain buffers whose content is "the newest frame, copy pending" after
 * _RotateResourceIdentities (DxgiFns.cpp).  Resolve (= do the copy) before a stale buffer is read or
 * partly written; full_overwrite = the caller replaces every pixel (the copy is dropped instead). */
void ElishStaleResolve(struct pipe_context *pipe, struct pipe_resource *res, bool full_overwrite);
/* elish D1b-6n: DWM frame dumps after an app window buffer was opened (DxgiFns.cpp) */
void ElishShadowNoteUse(struct pipe_resource *res);                    /* elish D1b-6t */
void ElishShadowSync(struct Device *pDevice, struct Resource *only);   /* elish D1b-6t */
void ElishLogSrv(const struct pipe_resource *res, UINT viewDxgiFmt, UINT dim,
                 const struct pipe_sampler_view *v);   /* elish D1b-6r */
extern struct pipe_resource *g_elish_dump_src;
extern ULONGLONG g_elish_dump_trigger_ms;
void ElishStaleForget(struct pipe_resource *res);

/* elish D1b-4i: refresh a GDI-surface mirror (Resource.cpp); cheap no-op for other resources */
void ElishGdiRefresh(struct Device *pDevice, struct Resource *pResource);
void ElishGdiRefreshTexture(struct Device *pDevice, struct pipe_resource *texture);


static inline Resource *
CastResource(D3D10DDI_HRESOURCE hResource)
{
   return static_cast<Resource *>(hResource.pDrvPrivate);
}


static inline Resource *
CastResource(DXGI_DDI_HRESOURCE hResource)
{
   return reinterpret_cast<Resource *>(hResource);
}


static inline struct pipe_resource *
CastPipeResource(D3D10DDI_HRESOURCE hResource)
{
   Resource *pResource = CastResource(hResource);
   return pResource ? pResource->resource : NULL;
}


static inline struct pipe_resource *
CastPipeResource(DXGI_DDI_HRESOURCE hResource)
{
   Resource *pResource = CastResource(hResource);
   return pResource ? pResource->resource : NULL;
}


static inline struct pipe_resource *
CastPipeBuffer(D3D10DDI_HRESOURCE hResource)
{
   Resource *pResource = CastResource(hResource);
   if (!pResource) {
      return NULL;
   }
   return static_cast<struct pipe_resource *>(pResource->resource);
}


struct RenderTargetView
{
   struct pipe_surface surface;
   D3D10DDI_HRTRENDERTARGETVIEW hRTRenderTargetView;
};


static inline RenderTargetView *
CastRenderTargetView(D3D10DDI_HRENDERTARGETVIEW hRenderTargetView)
{
   return static_cast<RenderTargetView *>(hRenderTargetView.pDrvPrivate);
}


static inline struct pipe_surface *
CastPipeRenderTargetView(D3D10DDI_HRENDERTARGETVIEW hRenderTargetView)
{
   RenderTargetView *pRenderTargetView = CastRenderTargetView(hRenderTargetView);
   return pRenderTargetView ? &pRenderTargetView->surface : NULL;
}


struct DepthStencilView
{
   struct pipe_surface surface;
   D3D10DDI_HRTDEPTHSTENCILVIEW hRTDepthStencilView;
};


static inline DepthStencilView *
CastDepthStencilView(D3D10DDI_HDEPTHSTENCILVIEW hDepthStencilView)
{
   return static_cast<DepthStencilView *>(hDepthStencilView.pDrvPrivate);
}


static inline struct pipe_surface *
CastPipeDepthStencilView(D3D10DDI_HDEPTHSTENCILVIEW hDepthStencilView)
{
   DepthStencilView *pDepthStencilView = CastDepthStencilView(hDepthStencilView);
   return pDepthStencilView ? &pDepthStencilView->surface : NULL;
}


struct BlendState
{
   void *handle;
};


static inline BlendState *
CastBlendState(D3D10DDI_HBLENDSTATE hBlendState)
{
   return static_cast<BlendState *>(hBlendState.pDrvPrivate);
}


static inline void *
CastPipeBlendState(D3D10DDI_HBLENDSTATE hBlendState)
{
   BlendState *pBlendState = CastBlendState(hBlendState);
   return pBlendState ? pBlendState->handle : NULL;
}


struct DepthStencilState
{
   void *handle;
};


static inline DepthStencilState *
CastDepthStencilState(D3D10DDI_HDEPTHSTENCILSTATE hDepthStencilState)
{
   return static_cast<DepthStencilState *>(hDepthStencilState.pDrvPrivate);
}


static inline void *
CastPipeDepthStencilState(D3D10DDI_HDEPTHSTENCILSTATE hDepthStencilState)
{
   DepthStencilState *pDepthStencilState = CastDepthStencilState(hDepthStencilState);
   return pDepthStencilState ? pDepthStencilState->handle : NULL;
}


struct RasterizerState
{
   void *handle;
   bool scissor;   /* elish D1b-4k: for the dirty rows of draws */
};


static inline RasterizerState *
CastRasterizerState(D3D10DDI_HRASTERIZERSTATE hRasterizerState)
{
   return static_cast<RasterizerState *>(hRasterizerState.pDrvPrivate);
}


static inline void *
CastPipeRasterizerState(D3D10DDI_HRASTERIZERSTATE hRasterizerState)
{
   RasterizerState *pRasterizerState = CastRasterizerState(hRasterizerState);
   return pRasterizerState ? pRasterizerState->handle : NULL;
}


static inline Shader *
CastShader(D3D10DDI_HSHADER hShader)
{
   return static_cast<Shader *>(hShader.pDrvPrivate);
}


static inline void *
CastPipeShader(D3D10DDI_HSHADER hShader)
{
   Shader *pShader = static_cast<Shader *>(hShader.pDrvPrivate);
   return pShader ? pShader->handle : NULL;
}


struct ElementLayout
{
   struct cso_velems_state state;
};


static inline ElementLayout *
CastElementLayout(D3D10DDI_HELEMENTLAYOUT hElementLayout)
{
   return static_cast<ElementLayout *>(hElementLayout.pDrvPrivate);
}

struct SamplerState
{
   void *handle;
};


static inline SamplerState *
CastSamplerState(D3D10DDI_HSAMPLER hSampler)
{
   return static_cast<SamplerState *>(hSampler.pDrvPrivate);
}


static inline void *
CastPipeSamplerState(D3D10DDI_HSAMPLER hSampler)
{
   SamplerState *pSamplerState = CastSamplerState(hSampler);
   return pSamplerState ? pSamplerState->handle : NULL;
}


struct ShaderResourceView
{
   struct pipe_sampler_view *handle;
};


static inline ShaderResourceView *
CastShaderResourceView(D3D10DDI_HSHADERRESOURCEVIEW hShaderResourceView)
{
   return static_cast<ShaderResourceView *>(hShaderResourceView.pDrvPrivate);
}


static inline struct pipe_sampler_view *
CastPipeShaderResourceView(D3D10DDI_HSHADERRESOURCEVIEW hShaderResourceView)
{
   ShaderResourceView *pSRView = CastShaderResourceView(hShaderResourceView);
   return pSRView ? pSRView->handle : NULL;
}


struct Query
{
   D3D10DDI_QUERY Type;
   UINT Flags;

   unsigned pipe_type;
   struct pipe_query *handle;
   INT SeqNo;
   UINT GetDataCount;

   D3D10_DDI_QUERY_DATA_PIPELINE_STATISTICS Statistics;
};


static inline Query *
CastQuery(D3D10DDI_HQUERY hQuery)
{
   return static_cast<Query *>(hQuery.pDrvPrivate);
}


static inline struct pipe_query *
CastPipeQuery(D3D10DDI_HQUERY hQuery)
{
   Query *pQuery = CastQuery(hQuery);
   return pQuery ? pQuery->handle : NULL;
}
