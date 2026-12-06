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
 * Device.cpp --
 *    Functions that provide the 3D device functionality.
 */


#include "Draw.h"
#include "DxgiFns.h"
#include "InputAssembly.h"
#include "OutputMerger.h"
#include "Query.h"
#include "Rasterizer.h"
#include "Resource.h"
#include "Shader.h"
#include "State.h"
#include "Format.h"

#include "Debug.h"

#include "util/u_sampler.h"
#include "util/u_framebuffer.h"
#include "util/u_inlines.h"
#include "util/box.h"
#include "util/format/u_format.h"
#include "util/os_time.h"


static void APIENTRY DestroyDevice(D3D10DDI_HDEVICE hDevice);
static void APIENTRY RelocateDeviceFuncs(D3D10DDI_HDEVICE hDevice,
                                __in struct D3D10DDI_DEVICEFUNCS *pDeviceFunctions);
static void APIENTRY RelocateDeviceFuncs1(D3D10DDI_HDEVICE hDevice,
                                __in struct D3D10_1DDI_DEVICEFUNCS *pDeviceFunctions);
static void APIENTRY Flush(D3D10DDI_HDEVICE hDevice);
static void APIENTRY CheckFormatSupport(D3D10DDI_HDEVICE hDevice, DXGI_FORMAT Format,
                               __out UINT *pFormatCaps);
static void APIENTRY CheckMultisampleQualityLevels(D3D10DDI_HDEVICE hDevice,
                                          DXGI_FORMAT Format,
                                          UINT SampleCount,
                                          __out UINT *pNumQualityLevels);
static void APIENTRY SetTextFilterSize(D3D10DDI_HDEVICE hDevice, UINT Width, UINT Height);
#if SUPPORT_D3D11
static void FillDeviceFuncs11(D3D11DDI_DEVICEFUNCS *f);
static void FillDeviceFuncs11_1(D3D11_1DDI_DEVICEFUNCS *f);   /* elish D1b-2b */
static void FillDeviceFuncs2_0(D3DWDDM2_0DDI_DEVICEFUNCS *f);   /* elish D1b-2c */
#endif


/*
 * ----------------------------------------------------------------------
 *
 * CalcPrivateDeviceSize --
 *
 *    The CalcPrivateDeviceSize function determines the size of a memory
 *    region that the user-mode display driver requires from the Microsoft
 *    Direct3D runtime to store frequently-accessed data.
 *
 * ----------------------------------------------------------------------
 */

SIZE_T APIENTRY
CalcPrivateDeviceSize(D3D10DDI_HADAPTER hAdapter,                          // IN
                      __in const D3D10DDIARG_CALCPRIVATEDEVICESIZE *pData) // IN
{
   DebugPrintf("elishumd: CalcPrivateDeviceSize interface 0x%08x version 0x%08x flags 0x%x\n",
               pData->Interface, pData->Version, pData->Flags);
   return sizeof(Device);
}

/*
 * ----------------------------------------------------------------------
 *
 * CreateDevice --
 *
 *    The CreateDevice function creates a graphics context that is
 *    referenced in subsequent calls.
 *
 * ----------------------------------------------------------------------
 */

HRESULT APIENTRY
CreateDevice(D3D10DDI_HADAPTER hAdapter,                 // IN
             __in D3D10DDIARG_CREATEDEVICE *pCreateData) // IN
{
   LOG_ENTRYPOINT();

   if (0) {
      DebugPrintf("hAdapter = %p\n", hAdapter);
      DebugPrintf("pKTCallbacks = %p\n", pCreateData->pKTCallbacks);
      DebugPrintf("p10_1DeviceFuncs = %p\n", pCreateData->p10_1DeviceFuncs);
      DebugPrintf("hDrvDevice = %p\n", pCreateData->hDrvDevice);
      DebugPrintf("DXGIBaseDDI = %p\n", pCreateData->DXGIBaseDDI);
      DebugPrintf("hRTCoreLayer = %p\n", pCreateData->hRTCoreLayer);
      DebugPrintf("pUMCallbacks = %p\n", pCreateData->pUMCallbacks);
   }

   switch (pCreateData->Interface) {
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
   case D3D11_1_DDI_INTERFACE_VERSION:   /* elish D1b-2b */
   case D3DWDDM2_0_DDI_INTERFACE_VERSION:   /* elish D1b-2c */
#endif
      break;
   default:
      DebugPrintf("%s: unsupported interface version 0x%08x\n",
                  __func__, pCreateData->Interface);
      return E_FAIL;
   }
   DebugPrintf("elishumd: CreateDevice interface 0x%08x version 0x%08x flags 0x%x\n",
               pCreateData->Interface, pCreateData->Version, pCreateData->Flags);

   Adapter *pAdapter = CastAdapter(hAdapter);

   Device *pDevice = CastDevice(pCreateData->hDrvDevice);
   memset(pDevice, 0, sizeof *pDevice);

   struct pipe_screen *screen = pAdapter->screen;
   struct pipe_context *pipe = screen->context_create(screen, NULL, 0);
   pDevice->pipe = pipe;
   ElishWrapFlush(pipe);   /* elish D1b-6z8: time pipe->flush */
   pDevice->cso = cso_create_context(pipe, CSO_NO_VBUF);

   pDevice->empty_vs = CreateEmptyShader(pDevice, MESA_SHADER_VERTEX);
   pDevice->empty_fs = CreateEmptyShader(pDevice, MESA_SHADER_FRAGMENT);

   pipe->bind_vs_state(pipe, pDevice->empty_vs);
   pipe->bind_fs_state(pipe, pDevice->empty_fs);
   pDevice->bound_vs_handle = pDevice->empty_vs;   /* D1b-3i */
   pDevice->bound_fs_handle = pDevice->empty_fs;
   pDevice->bound_gs_handle = NULL;

   pDevice->max_dual_source_render_targets =
         screen->caps.max_dual_source_render_targets;

   pDevice->hRTCoreLayer = pCreateData->hRTCoreLayer;
   pDevice->hDevice = (HANDLE)pCreateData->hRTDevice.handle;
   pDevice->KTCallbacks = *pCreateData->pKTCallbacks;
   pDevice->UMCallbacks = *pCreateData->pUMCallbacks;
   pDevice->pDXGIBaseCallbacks = pCreateData->DXGIBaseDDI.pDXGIBaseCallbacks;

   pDevice->draw_so_target = NULL;

   /* elish D2l2: a runtime (dxgkrnl) context on node 0.  Rendering goes through turnip's own
    * context, but the runtime ties keyed-mutex releases (and later presents) to the device's
    * runtime context; without one IDXGIKeyedMutex::ReleaseSync failed with E_INVALIDARG on
    * the tablet.  Nothing is submitted on it yet. */
   pDevice->hContext = NULL;
   if (pDevice->KTCallbacks.pfnCreateContextCb) {
      D3DDDICB_CREATECONTEXT cc;
      memset(&cc, 0, sizeof cc);
      cc.NodeOrdinal = 0;
      HRESULT hr = pDevice->KTCallbacks.pfnCreateContextCb(pDevice->hDevice, &cc);
      DebugPrintf("elishumd: runtime context = 0x%08lx, hContext %p, command buffer %p (%u B)\n",
                  (unsigned long)hr, cc.hContext, cc.pCommandBuffer, cc.CommandBufferSize);
      if (SUCCEEDED(hr))
         pDevice->hContext = cc.hContext;
   }

   if (0) {
      DebugPrintf("pDevice = %p\n", pDevice);
   }

   st_debug_parse();

   /* elish D2k-2: gallium-level sharing self-test, once per process */
   {
      static bool share_selftest_done;
      char sv[8];
      if (!share_selftest_done && !ElishScreenIsSoft(pipe->screen) &&   /* D1b-3i: no sharing on softpipe */
          GetEnvironmentVariableA("ELISH_SHARE_SELFTEST", sv, sizeof sv) > 0) {
         share_selftest_done = true;
         ElishShareSelfTest(pipe);
      }
   }

#if SUPPORT_D3D11
   if (pCreateData->Interface == D3DWDDM2_0_DDI_INTERFACE_VERSION) {
      FillDeviceFuncs2_0(pCreateData->pWDDM2_0DeviceFuncs);
      /* elish D1b-2c: list the entries left NULL (a NULL the runtime calls = crash at pc 0) */
      void **slots = (void **)pCreateData->pWDDM2_0DeviceFuncs;
      for (unsigned i = 0; i < sizeof(D3DWDDM2_0DDI_DEVICEFUNCS) / sizeof(void *); i++)
         if (!slots[i])
            DebugPrintf("elishumd: WDDM2.0 device func slot %u is NULL\n", i);
   } else if (pCreateData->Interface == D3D11_1_DDI_INTERFACE_VERSION) {
      FillDeviceFuncs11_1(pCreateData->p11_1DeviceFuncs);
   } else if (pCreateData->Interface == D3D11_0_DDI_INTERFACE_VERSION ||
       pCreateData->Interface == D3D11_0_7_DDI_INTERFACE_VERSION) {
      FillDeviceFuncs11(pCreateData->p11DeviceFuncs);
   } else
#endif
   {
   /*
    * Fill in the D3D10 DDI functions
    */
   D3D10DDI_DEVICEFUNCS *pDeviceFuncs = pCreateData->pDeviceFuncs;
   pDeviceFuncs->pfnDefaultConstantBufferUpdateSubresourceUP = ResourceUpdateSubResourceUP;
   pDeviceFuncs->pfnVsSetConstantBuffers = VsSetConstantBuffers;
   pDeviceFuncs->pfnPsSetShaderResources = PsSetShaderResources;
   pDeviceFuncs->pfnPsSetShader = PsSetShader;
   pDeviceFuncs->pfnPsSetSamplers = PsSetSamplers;
   pDeviceFuncs->pfnVsSetShader = VsSetShader;
   pDeviceFuncs->pfnDrawIndexed = DrawIndexed;
   pDeviceFuncs->pfnDraw = Draw;
   pDeviceFuncs->pfnDynamicIABufferMapNoOverwrite = ResourceMap;
   pDeviceFuncs->pfnDynamicIABufferUnmap = ResourceUnmap;
   pDeviceFuncs->pfnDynamicConstantBufferMapDiscard = ResourceMap;
   pDeviceFuncs->pfnDynamicIABufferMapDiscard = ResourceMap;
   pDeviceFuncs->pfnDynamicConstantBufferUnmap = ResourceUnmap;
   pDeviceFuncs->pfnPsSetConstantBuffers = PsSetConstantBuffers;
   pDeviceFuncs->pfnIaSetInputLayout = IaSetInputLayout;
   pDeviceFuncs->pfnIaSetVertexBuffers = IaSetVertexBuffers;
   pDeviceFuncs->pfnIaSetIndexBuffer = IaSetIndexBuffer;
   pDeviceFuncs->pfnDrawIndexedInstanced = DrawIndexedInstanced;
   pDeviceFuncs->pfnDrawInstanced = DrawInstanced;
   pDeviceFuncs->pfnDynamicResourceMapDiscard = ResourceMap;
   pDeviceFuncs->pfnDynamicResourceUnmap = ResourceUnmap;
   pDeviceFuncs->pfnGsSetConstantBuffers = GsSetConstantBuffers;
   pDeviceFuncs->pfnGsSetShader = GsSetShader;
   pDeviceFuncs->pfnIaSetTopology = IaSetTopology;
   pDeviceFuncs->pfnStagingResourceMap = ResourceMap;
   pDeviceFuncs->pfnStagingResourceUnmap = ResourceUnmap;
   pDeviceFuncs->pfnVsSetShaderResources = VsSetShaderResources;
   pDeviceFuncs->pfnVsSetSamplers = VsSetSamplers;
   pDeviceFuncs->pfnGsSetShaderResources = GsSetShaderResources;
   pDeviceFuncs->pfnGsSetSamplers = GsSetSamplers;
   pDeviceFuncs->pfnSetRenderTargets = SetRenderTargets;
   pDeviceFuncs->pfnShaderResourceViewReadAfterWriteHazard = ShaderResourceViewReadAfterWriteHazard;
   pDeviceFuncs->pfnResourceReadAfterWriteHazard = ResourceReadAfterWriteHazard;
   pDeviceFuncs->pfnSetBlendState = SetBlendState;
   pDeviceFuncs->pfnSetDepthStencilState = SetDepthStencilState;
   pDeviceFuncs->pfnSetRasterizerState = SetRasterizerState;
   pDeviceFuncs->pfnQueryEnd = QueryEnd;
   pDeviceFuncs->pfnQueryBegin = QueryBegin;
   pDeviceFuncs->pfnResourceCopyRegion = ResourceCopyRegion;
   pDeviceFuncs->pfnResourceUpdateSubresourceUP = ResourceUpdateSubResourceUP;
   pDeviceFuncs->pfnSoSetTargets = SoSetTargets;
   pDeviceFuncs->pfnDrawAuto = DrawAuto;
   pDeviceFuncs->pfnSetViewports = SetViewports;
   pDeviceFuncs->pfnSetScissorRects = SetScissorRects;
   pDeviceFuncs->pfnClearRenderTargetView = ClearRenderTargetView;
   pDeviceFuncs->pfnClearDepthStencilView = ClearDepthStencilView;
   pDeviceFuncs->pfnSetPredication = SetPredication;
   pDeviceFuncs->pfnQueryGetData = QueryGetData;
   pDeviceFuncs->pfnFlush = Flush;
   pDeviceFuncs->pfnGenMips = GenMips;
   pDeviceFuncs->pfnResourceCopy = ResourceCopy;
   pDeviceFuncs->pfnResourceResolveSubresource = ResourceResolveSubResource;
   pDeviceFuncs->pfnResourceMap = ResourceMap;
   pDeviceFuncs->pfnResourceUnmap = ResourceUnmap;
   pDeviceFuncs->pfnResourceIsStagingBusy = ResourceIsStagingBusy;
   pDeviceFuncs->pfnRelocateDeviceFuncs = RelocateDeviceFuncs;
   pDeviceFuncs->pfnCalcPrivateResourceSize = CalcPrivateResourceSize;
   pDeviceFuncs->pfnCalcPrivateOpenedResourceSize = CalcPrivateOpenedResourceSize;
   pDeviceFuncs->pfnCreateResource = CreateResource;
   pDeviceFuncs->pfnOpenResource = OpenResource;
   pDeviceFuncs->pfnDestroyResource = DestroyResource;
   pDeviceFuncs->pfnCalcPrivateShaderResourceViewSize = CalcPrivateShaderResourceViewSize;
   pDeviceFuncs->pfnCreateShaderResourceView = CreateShaderResourceView;
   pDeviceFuncs->pfnDestroyShaderResourceView = DestroyShaderResourceView;
   pDeviceFuncs->pfnCalcPrivateRenderTargetViewSize = CalcPrivateRenderTargetViewSize;
   pDeviceFuncs->pfnCreateRenderTargetView = CreateRenderTargetView;
   pDeviceFuncs->pfnDestroyRenderTargetView = DestroyRenderTargetView;
   pDeviceFuncs->pfnCalcPrivateDepthStencilViewSize = CalcPrivateDepthStencilViewSize;
   pDeviceFuncs->pfnCreateDepthStencilView = CreateDepthStencilView;
   pDeviceFuncs->pfnDestroyDepthStencilView = DestroyDepthStencilView;
   pDeviceFuncs->pfnCalcPrivateElementLayoutSize = CalcPrivateElementLayoutSize;
   pDeviceFuncs->pfnCreateElementLayout = CreateElementLayout;
   pDeviceFuncs->pfnDestroyElementLayout = DestroyElementLayout;
   pDeviceFuncs->pfnCalcPrivateBlendStateSize = CalcPrivateBlendStateSize;
   pDeviceFuncs->pfnCreateBlendState = CreateBlendState;
   pDeviceFuncs->pfnDestroyBlendState = DestroyBlendState;
   pDeviceFuncs->pfnCalcPrivateDepthStencilStateSize = CalcPrivateDepthStencilStateSize;
   pDeviceFuncs->pfnCreateDepthStencilState = CreateDepthStencilState;
   pDeviceFuncs->pfnDestroyDepthStencilState = DestroyDepthStencilState;
   pDeviceFuncs->pfnCalcPrivateRasterizerStateSize = CalcPrivateRasterizerStateSize;
   pDeviceFuncs->pfnCreateRasterizerState = CreateRasterizerState;
   pDeviceFuncs->pfnDestroyRasterizerState = DestroyRasterizerState;
   pDeviceFuncs->pfnCalcPrivateShaderSize = CalcPrivateShaderSize;
   pDeviceFuncs->pfnCreateVertexShader = CreateVertexShader;
   pDeviceFuncs->pfnCreateGeometryShader = CreateGeometryShader;
   pDeviceFuncs->pfnCreatePixelShader = CreatePixelShader;
   pDeviceFuncs->pfnCalcPrivateGeometryShaderWithStreamOutput = CalcPrivateGeometryShaderWithStreamOutput;
   pDeviceFuncs->pfnCreateGeometryShaderWithStreamOutput = CreateGeometryShaderWithStreamOutput;
   pDeviceFuncs->pfnDestroyShader = DestroyShader;
   pDeviceFuncs->pfnCalcPrivateSamplerSize = CalcPrivateSamplerSize;
   pDeviceFuncs->pfnCreateSampler = CreateSampler;
   pDeviceFuncs->pfnDestroySampler = DestroySampler;
   pDeviceFuncs->pfnCalcPrivateQuerySize = CalcPrivateQuerySize;
   pDeviceFuncs->pfnCreateQuery = CreateQuery;
   pDeviceFuncs->pfnDestroyQuery = DestroyQuery;
   pDeviceFuncs->pfnCheckFormatSupport = CheckFormatSupport;
   pDeviceFuncs->pfnCheckMultisampleQualityLevels = CheckMultisampleQualityLevels;
   pDeviceFuncs->pfnCheckCounterInfo = CheckCounterInfo;
   pDeviceFuncs->pfnCheckCounter = CheckCounter;
   pDeviceFuncs->pfnDestroyDevice = DestroyDevice;
   pDeviceFuncs->pfnSetTextFilterSize = SetTextFilterSize;
   if (pCreateData->Interface == D3D10_1_DDI_INTERFACE_VERSION ||
       pCreateData->Interface == D3D10_1_x_DDI_INTERFACE_VERSION ||
       pCreateData->Interface == D3D10_1_7_DDI_INTERFACE_VERSION) {
      D3D10_1DDI_DEVICEFUNCS *p10_1DeviceFuncs = pCreateData->p10_1DeviceFuncs;
      p10_1DeviceFuncs->pfnRelocateDeviceFuncs = RelocateDeviceFuncs1;
      p10_1DeviceFuncs->pfnCalcPrivateShaderResourceViewSize = CalcPrivateShaderResourceViewSize1;
      p10_1DeviceFuncs->pfnCreateShaderResourceView = CreateShaderResourceView1;
      p10_1DeviceFuncs->pfnCalcPrivateBlendStateSize = CalcPrivateBlendStateSize1;
      p10_1DeviceFuncs->pfnCreateBlendState = CreateBlendState1;
      p10_1DeviceFuncs->pfnResourceConvert = ResourceCopy;
      p10_1DeviceFuncs->pfnResourceConvertRegion = ResourceCopyRegion;
   }
   }   /* elish D2g-2: end of the D3D10/10.1 table */

   /*
    * Fill in DXGI DDI functions
    */
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnPresent =
      _Present;
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnGetGammaCaps =
      _GetGammaCaps;
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnSetDisplayMode =
      _SetDisplayMode;
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnSetResourcePriority =
      _SetResourcePriority;
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnQueryResourceResidency =
      _QueryResourceResidency;
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnRotateResourceIdentities =
      _RotateResourceIdentities;
   pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions->pfnBlt =
      _Blt;
#if SUPPORT_D3D11
   /* elish D1b-2b: the 11.1 DDI comes with the DXGI 1.2 table (same leading entries). */
   if (pCreateData->Interface == D3D11_1_DDI_INTERFACE_VERSION) {
      DXGI1_2_DDI_BASE_FUNCTIONS *d = pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions3;
      d->pfnResolveSharedResource = _ResolveSharedResource;
      d->pfnBlt1 = _Blt1;
      d->pfnOfferResources = _OfferResources;
      d->pfnReclaimResources = _ReclaimResources;
      d->pfnGetMultiplaneOverlayCaps = _GetMultiplaneOverlayCaps;
      d->pfnGetMultiplaneOverlayFilterRange = _GetMultiplaneOverlayFilterRange;
      d->pfnCheckMultiplaneOverlaySupport = _CheckMultiplaneOverlaySupport;
      d->pfnPresentMultiplaneOverlay = _PresentMultiplaneOverlay;
   } else if (pCreateData->Interface == D3DWDDM2_0_DDI_INTERFACE_VERSION) {
      /* elish D1b-2c: WDDM 2.0 comes with the DXGI 1.4 table (layout differs from 1.2 after
       * GetMultiplaneOverlayCaps). */
      DXGI1_4_DDI_BASE_FUNCTIONS *d = pCreateData->DXGIBaseDDI.pDXGIDDIBaseFunctions5;
      d->pfnResolveSharedResource = _ResolveSharedResource;
      d->pfnBlt1 = _Blt1;
      d->pfnOfferResources = _OfferResources;
      d->pfnReclaimResources = _ReclaimResources;
      d->pfnGetMultiplaneOverlayCaps = _GetMultiplaneOverlayCaps;
      d->pfnGetMultiplaneOverlayGroupCaps = _GetMultiplaneOverlayGroupCaps;
      d->pfnReserved1 = NULL;
      d->pfnPresentMultiplaneOverlay = _PresentMultiplaneOverlay;
      d->pfnReserved2 = NULL;
      d->pfnPresent1 = _Present1;
      d->pfnCheckPresentDurationSupport = _CheckPresentDurationSupport;
      d->pfnTrimResidencySet = _TrimResidencySet;
      d->pfnCheckMultiplaneOverlayColorSpaceSupport = _CheckMultiplaneOverlayColorSpaceSupport;
      d->pfnPresentMultiplaneOverlay1 = _PresentMultiplaneOverlay1;
   }
#endif

   if (0) {
      return S_OK;
   } else {
      // Tell DXGI to not use the shared resource presentation path when
      // communicating with DWM:
      // http://msdn.microsoft.com/en-us/library/windows/hardware/ff569887(v=vs.85).aspx
      return DXGI_STATUS_NO_REDIRECTION;
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * DestroyDevice --
 *
 *    The DestroyDevice function destroys a graphics context.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
DestroyDevice(D3D10DDI_HDEVICE hDevice)   // IN
{
   unsigned i;

   LOG_ENTRYPOINT();

   Device *pDevice = CastDevice(hDevice);
   struct pipe_context *pipe = pDevice->pipe;

   pipe->flush(pipe, NULL, 0);

   /* elish D2l2: the runtime context made in CreateDevice */
   if (pDevice->hContext && pDevice->KTCallbacks.pfnDestroyContextCb) {
      D3DDDICB_DESTROYCONTEXT dc;
      dc.hContext = pDevice->hContext;
      HRESULT hr = pDevice->KTCallbacks.pfnDestroyContextCb(pDevice->hDevice, &dc);
      DebugPrintf("elishumd: runtime context %p destroyed = 0x%08lx\n", pDevice->hContext,
                  (unsigned long)hr);
      pDevice->hContext = NULL;
   }

   for (i = 0; i < PIPE_MAX_SO_BUFFERS; ++i) {
      pipe_so_target_reference(&pDevice->so_targets[i], NULL);
   }
   if (pDevice->draw_so_target) {
      pipe_so_target_reference(&pDevice->draw_so_target, NULL);
   }

   pipe->bind_fs_state(pipe, NULL);
   pipe->bind_vs_state(pipe, NULL);
   cso_unbind_context(pDevice->cso);
   cso_destroy_context(pDevice->cso);

   DeleteEmptyShader(pDevice, MESA_SHADER_FRAGMENT, pDevice->empty_fs);
   DeleteEmptyShader(pDevice, MESA_SHADER_VERTEX, pDevice->empty_vs);

   util_unreference_framebuffer_state(&pDevice->fb);

   for (i = 0; i < PIPE_MAX_ATTRIBS; ++i) {
      if (!pDevice->vertex_buffers[i].is_user_buffer) {
         pipe_resource_reference(&pDevice->vertex_buffers[i].buffer.resource, NULL);
      }
   }

   pipe_resource_reference(&pDevice->index_buffer, NULL);

   static struct pipe_sampler_view * sampler_views[PIPE_MAX_SHADER_SAMPLER_VIEWS];
   memset(sampler_views, 0, sizeof sampler_views);
   /* elish D2h: 32 views per stage in zink (see SetShaderResources); compute too. */
   pipe->set_sampler_views(pipe, MESA_SHADER_FRAGMENT, 0,
                           PIPE_MAX_SAMPLERS, 0, sampler_views);
   pipe->set_sampler_views(pipe, MESA_SHADER_VERTEX, 0,
                           PIPE_MAX_SAMPLERS, 0, sampler_views);
   pipe->set_sampler_views(pipe, MESA_SHADER_GEOMETRY, 0,
                           PIPE_MAX_SAMPLERS, 0, sampler_views);
   pipe->set_sampler_views(pipe, MESA_SHADER_COMPUTE, 0,
                           PIPE_MAX_SAMPLERS, 0, sampler_views);
   pipe->bind_compute_state(pipe, NULL);

   pipe->destroy(pipe);
}


/*
 * ----------------------------------------------------------------------
 *
 * RelocateDeviceFuncs --
 *
 *    The RelocateDeviceFuncs function notifies the user-mode
 *    display driver about the new location of the driver function table.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
RelocateDeviceFuncs(D3D10DDI_HDEVICE hDevice,                           // IN
                    __in struct D3D10DDI_DEVICEFUNCS *pDeviceFunctions) // IN
{
   LOG_ENTRYPOINT();

   /*
    * Nothing to do as we don't store a pointer to this entity.
    */
}


/*
 * ----------------------------------------------------------------------
 *
 * RelocateDeviceFuncs1 --
 *
 *    The RelocateDeviceFuncs1 function notifies the user-mode
 *    display driver about the new location of the driver function table.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
RelocateDeviceFuncs1(D3D10DDI_HDEVICE hDevice,                           // IN
                    __in struct D3D10_1DDI_DEVICEFUNCS *pDeviceFunctions) // IN
{
   LOG_ENTRYPOINT();

   /*
    * Nothing to do as we don't store a pointer to this entity.
    */
}


/*
 * ----------------------------------------------------------------------
 *
 * Flush --
 *
 *    The Flush function submits outstanding hardware commands that
 *    are in the hardware command buffer to the display miniport driver.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
Flush(D3D10DDI_HDEVICE hDevice)  // IN
{
   LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   Device *pDevice = CastDevice(hDevice);

   ElishShadowSync(pDevice, NULL);   /* elish D1b-6t: finished app drawing -> the shared textures DWM samples */

   {  /* elish D1b-6u host bed: ELISH_DRAWCAP_TEST=1 writes the draw records at every Flush (slot 9) */
      static int drawcap = -1;
      if (drawcap < 0) {
         char v[8];
         drawcap = GetEnvironmentVariableA("ELISH_DRAWCAP_TEST", v, sizeof v) ? 1 : 0;
      }
      if (drawcap) {
         ElishDrawFrameEnd(g_elish_draw_arm, 9);
         g_elish_draw_arm = true;
      }
      /* elish D1b-6v host bed: ELISH_BURST_TEST=1 treats every Flush as a DWM frame end, the bound
       * render target as the frame */
      static int bursttest = -1;
      if (bursttest < 0) {
         char v[8];
         bursttest = GetEnvironmentVariableA("ELISH_BURST_TEST", v, sizeof v) ? 1 : 0;
      }
      if (bursttest)
         ElishBurstFrame(pipe, pDevice->fb.nr_cbufs ? pDevice->fb.cbufs[0].texture : NULL, true);
   }

   /* elish D2l: with shared resources alive, Flush also waits for the GPU.  Another process
    * reads them on its own turnip context; the D3D runtime syncs keyed mutexes / app handoffs
    * on the CPU (or on runtime contexts we do not use), so "flushed" must mean "finished". */
   /* elish D1b-6z11 (2026-11-28): not in dwm.exe.  dwm only consumes shared surfaces; since turnip's
    * async submits (6z10) this wait cost dwm ~7 ms per frame (D1b-6z10 log: Flush 7.3 ms with pipe->flush
    * 0.25 ms).  dwm's batches are still submitted here, and the single GPU ring runs them before any
    * later producer batch.  ELISH_FLUSH_WAIT=1 = wait in dwm too. */
   static int flush_wait_all = -1;
   if (flush_wait_all < 0) {
      char v[4] = "", exe[MAX_PATH] = "";
      const bool forced = GetEnvironmentVariableA("ELISH_FLUSH_WAIT", v, sizeof v) && v[0] == '1';
      GetModuleFileNameA(NULL, exe, sizeof exe);
      const char *b = strrchr(exe, '\\');
      b = b ? b + 1 : exe;
      flush_wait_all = (forced || _stricmp(b, "dwm.exe") != 0) ? 1 : 0;
      DebugPrintf("elishumd: D1b-6z11: Flush waits for the GPU with shared resources: %s\n",
                  flush_wait_all ? "yes" : "no (dwm)");
   }
   if (pDevice->shared_count > 0 && flush_wait_all) {
      struct pipe_fence_handle *f = NULL;
      pipe->flush(pipe, &f, 0);
      if (f) {
         pipe->screen->fence_finish(pipe->screen, NULL, f, OS_TIMEOUT_INFINITE);
         pipe->screen->fence_reference(pipe->screen, &f, NULL);
      }
      return;
   }
   pipe->flush(pipe, NULL, 0);
}


/*
 * ----------------------------------------------------------------------
 *
 * CheckFormatSupport --
 *
 *    The CheckFormatSupport function retrieves the capabilites that
 *    the device has with the specified format.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
CheckFormatSupport(D3D10DDI_HDEVICE hDevice, // IN
                   DXGI_FORMAT Format,       // IN
                   __out UINT *pFormatCaps)  // OUT
{
   //LOG_ENTRYPOINT();

   struct pipe_context *pipe = CastPipeContext(hDevice);
   struct pipe_screen *screen = pipe->screen;

   *pFormatCaps = 0;

   enum pipe_format format = FormatTranslate(Format, false);
   if (format == PIPE_FORMAT_NONE) {
      *pFormatCaps = D3D10_DDI_FORMAT_SUPPORT_NOT_SUPPORTED;
      return;
   }

   if (Format == DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM) {
      /*
       * We only need to support creation.
       * http://msdn.microsoft.com/en-us/library/windows/hardware/ff552818.aspx
       */
      return;
   }

   if (screen->is_format_supported(screen, format, PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_RENDER_TARGET)) {
      *pFormatCaps |= D3D10_DDI_FORMAT_SUPPORT_RENDERTARGET;
      *pFormatCaps |= D3D10_DDI_FORMAT_SUPPORT_BLENDABLE;

#if SUPPORT_MSAA
      if (screen->is_format_supported(screen, format, PIPE_TEXTURE_2D, 4, 4,
                                      PIPE_BIND_RENDER_TARGET)) {
         *pFormatCaps |= D3D10_DDI_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET;
      }
#endif
   }

   if (screen->is_format_supported(screen, format, PIPE_TEXTURE_2D, 0, 0,
                                   PIPE_BIND_SAMPLER_VIEW)) {
      *pFormatCaps |= D3D10_DDI_FORMAT_SUPPORT_SHADER_SAMPLE;

#if SUPPORT_MSAA
      if (screen->is_format_supported(screen, format, PIPE_TEXTURE_2D, 4, 4,
                                      PIPE_BIND_RENDER_TARGET)) {
         *pFormatCaps |= D3D10_DDI_FORMAT_SUPPORT_MULTISAMPLE_LOAD;
      }
#endif
   }
}


/*
 * ----------------------------------------------------------------------
 *
 * CheckMultisampleQualityLevels --
 *
 *    The CheckMultisampleQualityLevels function retrieves the number
 *    of quality levels that the device supports for the specified
 *    number of samples.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
CheckMultisampleQualityLevels(D3D10DDI_HDEVICE hDevice,        // IN
                              DXGI_FORMAT Format,              // IN
                              UINT SampleCount,                // IN
                              __out UINT *pNumQualityLevels)   // OUT
{
   //LOG_ENTRYPOINT();

   /* XXX: Disable MSAA */
   *pNumQualityLevels = 0;
}


/*
 * ----------------------------------------------------------------------
 *
 * SetTextFilterSize --
 *
 *    The SetTextFilterSize function sets the width and height
 *    of the monochrome convolution filter.
 *
 * ----------------------------------------------------------------------
 */

void APIENTRY
SetTextFilterSize(D3D10DDI_HDEVICE hDevice,  // IN
                  UINT Width,                // IN
                  UINT Height)               // IN
{
   LOG_ENTRYPOINT();

   LOG_UNSUPPORTED(Width != 1 || Height != 1);
}


#if SUPPORT_D3D11
/*
 * ----------------------------------------------------------------------
 *
 * elish D2g-2: the D3D11.0 DDI table.
 *
 *    The D3D11.0 table is the 10.1 table with a few changed argument
 *    structs (resource / SRV / DSV / GS-with-SO / SetRenderTargets) plus
 *    the 11.0 additions.  Changed structs are converted to the 10.x ones
 *    and handed to the existing code.  The 11.0 additions (hull, domain
 *    and compute shaders, UAVs, indirect draws) are accepted but not
 *    implemented yet: they are logged once and do nothing, so an FL 11_0
 *    device can be created and SM 5.0 vertex/pixel shaders work.
 *
 * ----------------------------------------------------------------------
 */

static void
elish_unimpl(const char *what)
{
   static const char *seen[32];
   for (unsigned i = 0; i < 32; i++) {
      if (seen[i] == what)
         return;
      if (!seen[i]) {
         seen[i] = what;
         DebugPrintf("elishumd: D3D11 %s not implemented yet\n", what);
         return;
      }
   }
}

static void APIENTRY
RelocateDeviceFuncs11(D3D10DDI_HDEVICE hDevice,
                      __in struct D3D11DDI_DEVICEFUNCS *pDeviceFunctions)
{
   /* Nothing to do: the driver keeps no pointers into the table. */
}

static SIZE_T APIENTRY
CalcPrivateResourceSize11(D3D10DDI_HDEVICE hDevice,
                          __in const D3D11DDIARG_CREATERESOURCE *pCreateResource)
{
   /* D3D11DDIARG_CREATERESOURCE starts with the D3D10DDIARG_CREATERESOURCE fields. */
   return CalcPrivateResourceSize(hDevice, (const D3D10DDIARG_CREATERESOURCE *)pCreateResource);
}

static void APIENTRY
CreateResource11(D3D10DDI_HDEVICE hDevice,
                 __in const D3D11DDIARG_CREATERESOURCE *pCreateResource,
                 D3D10DDI_HRESOURCE hResource,
                 D3D10DDI_HRTRESOURCE hRTResource)
{
   CreateResource(hDevice, (const D3D10DDIARG_CREATERESOURCE *)pCreateResource, hResource, hRTResource);
   CastResource(hResource)->ByteStride = pCreateResource->ByteStride;   /* elish D2h */
}

static void
ConvertSRV11(const D3D11DDIARG_CREATESHADERRESOURCEVIEW *in, D3D10_1DDIARG_CREATESHADERRESOURCEVIEW *out)
{
   memset(out, 0, sizeof *out);
   out->hDrvResource = in->hDrvResource;
   out->Format = in->Format;
   out->ResourceDimension = in->ResourceDimension;
   switch (in->ResourceDimension) {
   case D3D10DDIRESOURCE_BUFFER:
      out->Buffer = in->Buffer;
      if (in->Format == DXGI_FORMAT_UNKNOWN) {
         /* elish D2h: structured buffer view -> R32_UINT view over the same bytes
          * (the shader reads it as a storage buffer at BUFFER[16 + t#]). */
         Resource *res = CastResource(in->hDrvResource);
         UINT words = res && res->ByteStride ? res->ByteStride / 4 : 1;
         out->Format = DXGI_FORMAT_R32_UINT;
         out->Buffer.FirstElement = in->Buffer.FirstElement * words;
         out->Buffer.NumElements = in->Buffer.NumElements * words;
      }
      break;
   case D3D11DDIRESOURCE_BUFFEREX:
      /* elish D2h: raw view (R32_TYPELESS) -> R32_UINT buffer view */
      out->ResourceDimension = D3D10DDIRESOURCE_BUFFER;
      out->Format = DXGI_FORMAT_R32_UINT;
      out->Buffer.FirstElement = in->BufferEx.FirstElement;
      out->Buffer.NumElements = in->BufferEx.NumElements;
      break;
   case D3D10DDIRESOURCE_TEXTURE1D:
      out->Tex1D = in->Tex1D;
      break;
   case D3D10DDIRESOURCE_TEXTURE2D:
      out->Tex2D = in->Tex2D;
      break;
   case D3D10DDIRESOURCE_TEXTURE3D:
      out->Tex3D = in->Tex3D;
      break;
   case D3D10DDIRESOURCE_TEXTURECUBE:
      out->TexCube = in->TexCube;
      break;
   default:
      break;
   }
}

static SIZE_T APIENTRY
CalcPrivateShaderResourceViewSize11(D3D10DDI_HDEVICE hDevice,
                                    __in const D3D11DDIARG_CREATESHADERRESOURCEVIEW *pCreate)
{
   D3D10_1DDIARG_CREATESHADERRESOURCEVIEW v;
   ConvertSRV11(pCreate, &v);
   return CalcPrivateShaderResourceViewSize1(hDevice, &v);
}

static void APIENTRY
CreateShaderResourceView11(D3D10DDI_HDEVICE hDevice,
                           __in const D3D11DDIARG_CREATESHADERRESOURCEVIEW *pCreate,
                           D3D10DDI_HSHADERRESOURCEVIEW hView,
                           D3D10DDI_HRTSHADERRESOURCEVIEW hRTView)
{
   D3D10_1DDIARG_CREATESHADERRESOURCEVIEW v;
   ConvertSRV11(pCreate, &v);
   CreateShaderResourceView1(hDevice, &v, hView, hRTView);
}

static void
ConvertDSV11(const D3D11DDIARG_CREATEDEPTHSTENCILVIEW *in, D3D10DDIARG_CREATEDEPTHSTENCILVIEW *out)
{
   memset(out, 0, sizeof *out);
   out->hDrvResource = in->hDrvResource;
   out->Format = in->Format;
   out->ResourceDimension = in->ResourceDimension;
   /* Read-only depth/stencil flags (in->Flags) have no 10.x equivalent; ignored. */
   switch (in->ResourceDimension) {
   case D3D10DDIRESOURCE_TEXTURE1D:
      out->Tex1D = in->Tex1D;
      break;
   case D3D10DDIRESOURCE_TEXTURE2D:
      out->Tex2D = in->Tex2D;
      break;
   case D3D10DDIRESOURCE_TEXTURECUBE:
      out->TexCube = in->TexCube;
      break;
   default:
      break;
   }
}

static SIZE_T APIENTRY
CalcPrivateDepthStencilViewSize11(D3D10DDI_HDEVICE hDevice,
                                  __in const D3D11DDIARG_CREATEDEPTHSTENCILVIEW *pCreate)
{
   D3D10DDIARG_CREATEDEPTHSTENCILVIEW v;
   ConvertDSV11(pCreate, &v);
   return CalcPrivateDepthStencilViewSize(hDevice, &v);
}

static void APIENTRY
CreateDepthStencilView11(D3D10DDI_HDEVICE hDevice,
                         __in const D3D11DDIARG_CREATEDEPTHSTENCILVIEW *pCreate,
                         D3D10DDI_HDEPTHSTENCILVIEW hView,
                         D3D10DDI_HRTDEPTHSTENCILVIEW hRTView)
{
   D3D10DDIARG_CREATEDEPTHSTENCILVIEW v;
   ConvertDSV11(pCreate, &v);
   CreateDepthStencilView(hDevice, &v, hView, hRTView);
}

static void
ConvertGSSO11(const D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *in,
              D3D10DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *out)
{
   out->pShaderCode = in->pShaderCode;
   /* The 11.0 entry adds a Stream field at the end; the 10.x code only walks entries by
    * index through its own struct type, so pass only stream-0 entries via a copy. */
   out->pOutputStreamDecl = NULL;
   out->NumEntries = 0;
   out->StreamOutputStrideInBytes = (in->NumStrides && in->BufferStridesInBytes) ? in->BufferStridesInBytes[0] : 0;
}

static SIZE_T APIENTRY
CalcPrivateGeometryShaderWithStreamOutput11(D3D10DDI_HDEVICE hDevice,
                                            __in const D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *pData,
                                            __in const D3D10DDIARG_STAGE_IO_SIGNATURES *pSignatures)
{
   return sizeof(Shader);
}

static void APIENTRY
CreateGeometryShaderWithStreamOutput11(D3D10DDI_HDEVICE hDevice,
                                       __in const D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *pData,
                                       D3D10DDI_HSHADER hShader, D3D10DDI_HRTSHADER hRTShader,
                                       __in const D3D10DDIARG_STAGE_IO_SIGNATURES *pSignatures)
{
   D3D10DDIARG_STREAM_OUTPUT_DECLARATION_ENTRY decl[4 * 128];   /* 4 streams x 128 components */
   D3D10DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT v;
   ConvertGSSO11(pData, &v);
   UINT n = 0;
   for (UINT i = 0; i < pData->NumEntries && n < ARRAYSIZE(decl); i++) {
      const D3D11DDIARG_STREAM_OUTPUT_DECLARATION_ENTRY *e = &pData->pOutputStreamDecl[i];
      if (e->Stream != 0) {
         elish_unimpl("stream output to streams 1-3");
         continue;
      }
      decl[n].OutputSlot = e->OutputSlot;
      decl[n].RegisterIndex = e->RegisterIndex;
      decl[n].RegisterMask = e->RegisterMask;
      n++;
   }
   if (pData->NumStrides > 1)
      elish_unimpl("stream output to several buffers with different strides");
   v.pOutputStreamDecl = decl;
   v.NumEntries = n;
   CreateGeometryShaderWithStreamOutput(hDevice, &v, hShader, hRTShader, pSignatures);
}

static void APIENTRY
SetRenderTargets11(D3D10DDI_HDEVICE hDevice,
                   __in_ecount(NumRTVs) const D3D10DDI_HRENDERTARGETVIEW *phRTV,
                   UINT NumRTVs, UINT ClearSlots, D3D10DDI_HDEPTHSTENCILVIEW hDSV,
                   const D3D11DDI_HUNORDEREDACCESSVIEW *phUAV, const UINT *pUAVInitialCounts,
                   UINT UAVStartSlot, UINT NumUAVs, UINT UAVRangeStart, UINT UAVRangeSize)
{
   for (UINT i = 0; i < NumUAVs; i++) {
      if (phUAV && phUAV[i].pDrvPrivate) {
         elish_unimpl("pixel shader UAVs (OMSetRenderTargetsAndUnorderedAccessViews)");
         break;
      }
   }
   SetRenderTargets(hDevice, phRTV, NumRTVs, ClearSlots, hDSV);
}

/* Draws / dispatches that are not implemented yet. */
static void APIENTRY
DrawIndexedInstancedIndirect11(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hBuffer, UINT Offset)
{
   elish_unimpl("DrawIndexedInstancedIndirect");
}

static void APIENTRY
DrawInstancedIndirect11(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hBuffer, UINT Offset)
{
   elish_unimpl("DrawInstancedIndirect");
}

/* elish D2h: bind the compute UAVs (as images and storage buffers at the same slot - the
 * shader declares only the kind it uses) and the raw/structured SRVs (storage buffers
 * 16 + t#), then launch. */
static void
LaunchCompute(Device *pDevice, UINT x, UINT y, UINT z, struct pipe_resource *indirect,
              UINT indirect_offset)
{
   struct pipe_context *pipe = pDevice->pipe;
   Shader *cs = pDevice->bound_cs;

   if (!cs || !cs->handle) {
      elish_unimpl("Dispatch without a valid compute shader");
      return;
   }

   struct pipe_image_view images[ELISH_CS_UAV_SLOTS];
   struct pipe_shader_buffer buffers[PIPE_MAX_SHADER_BUFFERS];
   memset(images, 0, sizeof images);
   memset(buffers, 0, sizeof buffers);

   for (unsigned i = 0; i < ELISH_CS_UAV_SLOTS; i++) {
      UnorderedAccessView *uav = pDevice->cs_uavs[i];
      if (!uav || !uav->resource)
         continue;
      if (uav->format != PIPE_FORMAT_NONE) {   /* typed views only */
         images[i].resource = uav->resource;
         images[i].format = uav->format;
         images[i].access = PIPE_IMAGE_ACCESS_READ_WRITE;
         images[i].shader_access = PIPE_IMAGE_ACCESS_READ_WRITE;
      }
      if (uav->buffer) {
         if (uav->format != PIPE_FORMAT_NONE) {
            images[i].u.buf.offset = uav->offset;
            images[i].u.buf.size = uav->size;
         }
         buffers[i].buffer = uav->resource;
         buffers[i].buffer_offset = uav->offset;
         buffers[i].buffer_size = uav->size;
      } else {
         images[i].u.tex.level = uav->level;
         images[i].u.tex.first_layer = uav->first_layer;
         images[i].u.tex.last_layer = uav->last_layer;
      }
   }
   for (unsigned t = 0; t + 16 < PIPE_MAX_SHADER_BUFFERS; t++) {
      struct pipe_sampler_view *sv = pDevice->sampler_views[MESA_SHADER_COMPUTE][t];
      if (sv && sv->target == PIPE_BUFFER && sv->texture) {
         buffers[16 + t].buffer = sv->texture;
         buffers[16 + t].buffer_offset = sv->u.buf.offset;
         buffers[16 + t].buffer_size = sv->u.buf.size;
      }
   }

   pipe->set_shader_images(pipe, MESA_SHADER_COMPUTE, 0, ELISH_CS_UAV_SLOTS, 0, images);
   pipe->set_shader_buffers(pipe, MESA_SHADER_COMPUTE, 0, PIPE_MAX_SHADER_BUFFERS, buffers,
                            (1u << ELISH_CS_UAV_SLOTS) - 1);

   struct pipe_grid_info info;
   memset(&info, 0, sizeof info);
   info.block[0] = cs->cs_block[0];
   info.block[1] = cs->cs_block[1];
   info.block[2] = cs->cs_block[2];
   info.grid[0] = x;
   info.grid[1] = y;
   info.grid[2] = z;
   info.last_block[0] = info.last_block[1] = info.last_block[2] = 0;
   info.indirect = indirect;
   info.indirect_offset = indirect_offset;
   if (!indirect && (!x || !y || !z))
      return;
   ElishDirtyForgetAll(pDevice);   /* elish D1b-4k: compute writes are not tracked */
   pipe->launch_grid(pipe, &info);
}

static void APIENTRY
Dispatch11(D3D10DDI_HDEVICE hDevice, UINT x, UINT y, UINT z)
{
   LOG_ENTRYPOINT();
   LaunchCompute(CastDevice(hDevice), x, y, z, NULL, 0);
}

static void APIENTRY
DispatchIndirect11(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hBuffer, UINT Offset)
{
   LOG_ENTRYPOINT();
   LaunchCompute(CastDevice(hDevice), 0, 0, 0, CastPipeResource(hBuffer), Offset);
}

/* Hull / domain / compute shaders: accepted as empty shader objects (handle NULL, so
 * DestroyShader frees nothing and binding them is a no-op). */
static SIZE_T APIENTRY
CalcPrivateTessellationShaderSize11(D3D10DDI_HDEVICE hDevice, const UINT *pCode,
                                    const D3D11DDIARG_TESSELLATION_IO_SIGNATURES *pSignatures)
{
   return sizeof(Shader);
}

static void
CreateStubShader(D3D10DDI_HSHADER hShader, unsigned type)
{
   Shader *pShader = CastShader(hShader);
   memset(pShader, 0, sizeof *pShader);
   pShader->type = type;
   pShader->output_resolved = true;
}

static void APIENTRY
CreateHullShader11(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                   D3D10DDI_HRTSHADER hRTShader, const D3D11DDIARG_TESSELLATION_IO_SIGNATURES *pSignatures)
{
   elish_unimpl("hull shaders (tessellation)");
   CreateStubShader(hShader, MESA_SHADER_TESS_CTRL);
}

static void APIENTRY
CreateDomainShader11(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                     D3D10DDI_HRTSHADER hRTShader, const D3D11DDIARG_TESSELLATION_IO_SIGNATURES *pSignatures)
{
   elish_unimpl("domain shaders (tessellation)");
   CreateStubShader(hShader, MESA_SHADER_TESS_EVAL);
}


static void APIENTRY
SetShaderStub11(D3D10DDI_HDEVICE hDevice, D3D10DDI_HSHADER hShader)
{
   if (hShader.pDrvPrivate)
      elish_unimpl("binding hull / domain / compute shaders");
}

static void APIENTRY
SetShaderResourcesStub11(D3D10DDI_HDEVICE hDevice, UINT Offset, UINT NumViews,
                         const D3D10DDI_HSHADERRESOURCEVIEW *phViews)
{
}

static void APIENTRY
SetSamplersStub11(D3D10DDI_HDEVICE hDevice, UINT Offset, UINT NumSamplers,
                  const D3D10DDI_HSAMPLER *phSamplers)
{
}

static void APIENTRY
SetConstantBuffersStub11(D3D10DDI_HDEVICE hDevice, UINT StartBuffer, UINT NumBuffers,
                         const D3D10DDI_HRESOURCE *phBuffers)
{
}

/* Class linkage (interfaces): only the plain shader is honoured. */
#define ELISH_WITH_IFACES(name, target)                                                     \
   static void APIENTRY name(D3D10DDI_HDEVICE hDevice, D3D10DDI_HSHADER hShader,            \
                             UINT NumClassInstances, const UINT *pIfaces,                   \
                             const D3D11DDIARG_POINTERDATA *pPointerData)                   \
   {                                                                                        \
      if (NumClassInstances)                                                                \
         elish_unimpl("shader class linkage (interfaces)");                                 \
      target(hDevice, hShader);                                                             \
   }
ELISH_WITH_IFACES(VsSetShaderWithIfaces11, VsSetShader)
ELISH_WITH_IFACES(PsSetShaderWithIfaces11, PsSetShader)
ELISH_WITH_IFACES(GsSetShaderWithIfaces11, GsSetShader)
ELISH_WITH_IFACES(CsSetShaderWithIfaces11, CsSetShader)
ELISH_WITH_IFACES(HsSetShaderWithIfaces11, HsSetShader)
ELISH_WITH_IFACES(DsSetShaderWithIfaces11, DsSetShader)
ELISH_WITH_IFACES(StubSetShaderWithIfaces11, SetShaderStub11)
#undef ELISH_WITH_IFACES

/* elish D2h: unordered access views. */
static inline UnorderedAccessView *
CastUav(D3D11DDI_HUNORDEREDACCESSVIEW h)
{
   return static_cast<UnorderedAccessView *>(h.pDrvPrivate);
}

static SIZE_T APIENTRY
CalcPrivateUnorderedAccessViewSize11(D3D10DDI_HDEVICE hDevice,
                                     const D3D11DDIARG_CREATEUNORDEREDACCESSVIEW *pCreate)
{
   return sizeof(UnorderedAccessView);
}

static void APIENTRY
CreateUnorderedAccessView11(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CREATEUNORDEREDACCESSVIEW *pCreate,
                            D3D11DDI_HUNORDEREDACCESSVIEW hView, D3D11DDI_HRTUNORDEREDACCESSVIEW hRTView)
{
   LOG_ENTRYPOINT();

   UnorderedAccessView *uav = CastUav(hView);
   Resource *res = CastResource(pCreate->hDrvResource);
   memset(uav, 0, sizeof *uav);
   if (!res || !res->resource)
      return;
   pipe_resource_reference(&uav->resource, res->resource);

   switch (pCreate->ResourceDimension) {
   case D3D10DDIRESOURCE_BUFFER: {
      uav->buffer = true;
      unsigned elem;
      if (pCreate->Buffer.Flags & D3D11_DDI_BUFFER_UAV_FLAG_RAW) {
         elem = 4;                                   /* raw: R32_TYPELESS */
         uav->format = PIPE_FORMAT_NONE;
      } else if (pCreate->Format == DXGI_FORMAT_UNKNOWN) {
         elem = res->ByteStride ? res->ByteStride : 4;   /* structured */
         uav->format = PIPE_FORMAT_NONE;
      } else {
         uav->format = FormatTranslate(pCreate->Format, false);
         elem = util_format_get_blocksize(uav->format);
      }
      if (pCreate->Buffer.Flags & (D3D11_DDI_BUFFER_UAV_FLAG_APPEND | D3D11_DDI_BUFFER_UAV_FLAG_COUNTER))
         elish_unimpl("UAV append/counter flags");
      uav->offset = pCreate->Buffer.FirstElement * elem;
      uav->size = pCreate->Buffer.NumElements * elem;
      break;
   }
   case D3D10DDIRESOURCE_TEXTURE1D:
      uav->format = FormatTranslate(pCreate->Format, false);
      uav->level = pCreate->Tex1D.MipSlice;
      uav->first_layer = pCreate->Tex1D.FirstArraySlice;
      uav->last_layer = pCreate->Tex1D.FirstArraySlice + MAX2(pCreate->Tex1D.ArraySize, 1u) - 1;
      break;
   case D3D10DDIRESOURCE_TEXTURE2D:
      uav->format = FormatTranslate(pCreate->Format, false);
      uav->level = pCreate->Tex2D.MipSlice;
      uav->first_layer = pCreate->Tex2D.FirstArraySlice;
      uav->last_layer = pCreate->Tex2D.FirstArraySlice + MAX2(pCreate->Tex2D.ArraySize, 1u) - 1;
      break;
   case D3D10DDIRESOURCE_TEXTURE3D:
      uav->format = FormatTranslate(pCreate->Format, false);
      uav->level = pCreate->Tex3D.MipSlice;
      uav->first_layer = pCreate->Tex3D.FirstW;
      uav->last_layer = pCreate->Tex3D.WSize == ~0u ? res->resource->depth0 - 1
                                                    : pCreate->Tex3D.FirstW + pCreate->Tex3D.WSize - 1;
      break;
   default:
      elish_unimpl("UAV of this resource dimension");
      break;
   }
}

static void APIENTRY
DestroyUnorderedAccessView11(D3D10DDI_HDEVICE hDevice, D3D11DDI_HUNORDEREDACCESSVIEW hView)
{
   LOG_ENTRYPOINT();
   Device *pDevice = CastDevice(hDevice);
   UnorderedAccessView *uav = CastUav(hView);
   for (unsigned i = 0; i < ELISH_CS_UAV_SLOTS; i++)
      if (pDevice->cs_uavs[i] == uav)
         pDevice->cs_uavs[i] = NULL;
   pipe_resource_reference(&uav->resource, NULL);
}

static void
ClearUav(Device *pDevice, UnorderedAccessView *uav, const void *rgba, bool is_float)
{
   struct pipe_context *pipe = pDevice->pipe;
   if (!uav->resource)
      return;
   if (uav->buffer) {
      if (uav->format == PIPE_FORMAT_NONE) {
         /* raw / structured: the first component is the 32-bit pattern */
         uint32_t v = is_float ? (uint32_t)((const float *)rgba)[0] : ((const uint32_t *)rgba)[0];
         pipe->clear_buffer(pipe, uav->resource, uav->offset, uav->size, &v, 4);
      } else {
         uint8_t packed[16];
         unsigned bs = util_format_get_blocksize(uav->format);
         util_format_pack_rgba(uav->format, packed, rgba, 1);
         pipe->clear_buffer(pipe, uav->resource, uav->offset, uav->size, packed, bs);
      }
      return;
   }
   union pipe_color_union color;
   memcpy(&color, rgba, 16);
   uint8_t packed[16];
   util_format_pack_rgba(uav->format, packed, &color, 1);
   struct pipe_box box;
   unsigned w = u_minify(uav->resource->width0, uav->level);
   unsigned h = u_minify(uav->resource->height0, uav->level);
   if (uav->resource->target == PIPE_TEXTURE_3D)
      u_box_3d(0, 0, uav->first_layer, w, h, uav->last_layer - uav->first_layer + 1, &box);
   else
      u_box_3d(0, 0, uav->first_layer, w, h, uav->last_layer - uav->first_layer + 1, &box);
   ElishDirtyForgetAll(pDevice);   /* elish D1b-4k: UAV writes are not tracked */
   pipe->clear_texture(pipe, uav->resource, uav->level, &box, packed);
}

static void APIENTRY
ClearUnorderedAccessViewUint11(D3D10DDI_HDEVICE hDevice, D3D11DDI_HUNORDEREDACCESSVIEW hView, const UINT v[4])
{
   LOG_ENTRYPOINT();
   ClearUav(CastDevice(hDevice), CastUav(hView), v, false);
}

static void APIENTRY
ClearUnorderedAccessViewFloat11(D3D10DDI_HDEVICE hDevice, D3D11DDI_HUNORDEREDACCESSVIEW hView, const FLOAT v[4])
{
   LOG_ENTRYPOINT();
   ClearUav(CastDevice(hDevice), CastUav(hView), v, true);
}

static void APIENTRY
CsSetUnorderedAccessViews11(D3D10DDI_HDEVICE hDevice, UINT StartSlot, UINT NumViews,
                            const D3D11DDI_HUNORDEREDACCESSVIEW *phViews, const UINT *pInitialCounts)
{
   LOG_ENTRYPOINT();
   Device *pDevice = CastDevice(hDevice);
   for (UINT i = 0; i < NumViews; i++) {
      if (StartSlot + i < ELISH_CS_UAV_SLOTS)
         pDevice->cs_uavs[StartSlot + i] = phViews ? CastUav(phViews[i]) : NULL;
   }
}

static void APIENTRY
SetResourceMinLOD11(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hResource, FLOAT MinLOD)
{
}

static void APIENTRY
CopyStructureCount11(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hDstBuffer, UINT DstOffset,
                     D3D11DDI_HUNORDEREDACCESSVIEW hSrcView)
{
   elish_unimpl("CopyStructureCount");
}

static void
FillDeviceFuncs11(D3D11DDI_DEVICEFUNCS *f)
{
   f->pfnDefaultConstantBufferUpdateSubresourceUP = ResourceUpdateSubResourceUP;
   f->pfnVsSetConstantBuffers = VsSetConstantBuffers;
   f->pfnPsSetShaderResources = PsSetShaderResources;
   f->pfnPsSetShader = PsSetShader;
   f->pfnPsSetSamplers = PsSetSamplers;
   f->pfnVsSetShader = VsSetShader;
   f->pfnDrawIndexed = DrawIndexed;
   f->pfnDraw = Draw;
   f->pfnDynamicIABufferMapNoOverwrite = ResourceMap;
   f->pfnDynamicIABufferUnmap = ResourceUnmap;
   f->pfnDynamicConstantBufferMapDiscard = ResourceMap;
   f->pfnDynamicIABufferMapDiscard = ResourceMap;
   f->pfnDynamicConstantBufferUnmap = ResourceUnmap;
   f->pfnPsSetConstantBuffers = PsSetConstantBuffers;
   f->pfnIaSetInputLayout = IaSetInputLayout;
   f->pfnIaSetVertexBuffers = IaSetVertexBuffers;
   f->pfnIaSetIndexBuffer = IaSetIndexBuffer;
   f->pfnDrawIndexedInstanced = DrawIndexedInstanced;
   f->pfnDrawInstanced = DrawInstanced;
   f->pfnDynamicResourceMapDiscard = ResourceMap;
   f->pfnDynamicResourceUnmap = ResourceUnmap;
   f->pfnGsSetConstantBuffers = GsSetConstantBuffers;
   f->pfnGsSetShader = GsSetShader;
   f->pfnIaSetTopology = IaSetTopology;
   f->pfnStagingResourceMap = ResourceMap;
   f->pfnStagingResourceUnmap = ResourceUnmap;
   f->pfnVsSetShaderResources = VsSetShaderResources;
   f->pfnVsSetSamplers = VsSetSamplers;
   f->pfnGsSetShaderResources = GsSetShaderResources;
   f->pfnGsSetSamplers = GsSetSamplers;
   f->pfnSetRenderTargets = SetRenderTargets11;
   f->pfnShaderResourceViewReadAfterWriteHazard = ShaderResourceViewReadAfterWriteHazard;
   f->pfnResourceReadAfterWriteHazard = ResourceReadAfterWriteHazard;
   f->pfnSetBlendState = SetBlendState;
   f->pfnSetDepthStencilState = SetDepthStencilState;
   f->pfnSetRasterizerState = SetRasterizerState;
   f->pfnQueryEnd = QueryEnd;
   f->pfnQueryBegin = QueryBegin;
   f->pfnResourceCopyRegion = ResourceCopyRegion;
   f->pfnResourceUpdateSubresourceUP = ResourceUpdateSubResourceUP;
   f->pfnSoSetTargets = SoSetTargets;
   f->pfnDrawAuto = DrawAuto;
   f->pfnSetViewports = SetViewports;
   f->pfnSetScissorRects = SetScissorRects;
   f->pfnClearRenderTargetView = ClearRenderTargetView;
   f->pfnClearDepthStencilView = ClearDepthStencilView;
   f->pfnSetPredication = SetPredication;
   f->pfnQueryGetData = QueryGetData;
   f->pfnFlush = Flush;
   f->pfnGenMips = GenMips;
   f->pfnResourceCopy = ResourceCopy;
   f->pfnResourceResolveSubresource = ResourceResolveSubResource;
   f->pfnResourceMap = ResourceMap;
   f->pfnResourceUnmap = ResourceUnmap;
   f->pfnResourceIsStagingBusy = ResourceIsStagingBusy;
   f->pfnRelocateDeviceFuncs = RelocateDeviceFuncs11;
   f->pfnCalcPrivateResourceSize = CalcPrivateResourceSize11;
   f->pfnCalcPrivateOpenedResourceSize = CalcPrivateOpenedResourceSize;
   f->pfnCreateResource = CreateResource11;
   f->pfnOpenResource = OpenResource;
   f->pfnDestroyResource = DestroyResource;
   f->pfnCalcPrivateShaderResourceViewSize = CalcPrivateShaderResourceViewSize11;
   f->pfnCreateShaderResourceView = CreateShaderResourceView11;
   f->pfnDestroyShaderResourceView = DestroyShaderResourceView;
   f->pfnCalcPrivateRenderTargetViewSize = CalcPrivateRenderTargetViewSize;
   f->pfnCreateRenderTargetView = CreateRenderTargetView;
   f->pfnDestroyRenderTargetView = DestroyRenderTargetView;
   f->pfnCalcPrivateDepthStencilViewSize = CalcPrivateDepthStencilViewSize11;
   f->pfnCreateDepthStencilView = CreateDepthStencilView11;
   f->pfnDestroyDepthStencilView = DestroyDepthStencilView;
   f->pfnCalcPrivateElementLayoutSize = CalcPrivateElementLayoutSize;
   f->pfnCreateElementLayout = CreateElementLayout;
   f->pfnDestroyElementLayout = DestroyElementLayout;
   f->pfnCalcPrivateBlendStateSize = CalcPrivateBlendStateSize1;
   f->pfnCreateBlendState = CreateBlendState1;
   f->pfnDestroyBlendState = DestroyBlendState;
   f->pfnCalcPrivateDepthStencilStateSize = CalcPrivateDepthStencilStateSize;
   f->pfnCreateDepthStencilState = CreateDepthStencilState;
   f->pfnDestroyDepthStencilState = DestroyDepthStencilState;
   f->pfnCalcPrivateRasterizerStateSize = CalcPrivateRasterizerStateSize;
   f->pfnCreateRasterizerState = CreateRasterizerState;
   f->pfnDestroyRasterizerState = DestroyRasterizerState;
   f->pfnCalcPrivateShaderSize = CalcPrivateShaderSize;
   f->pfnCreateVertexShader = CreateVertexShader;
   f->pfnCreateGeometryShader = CreateGeometryShader;
   f->pfnCreatePixelShader = CreatePixelShader;
   f->pfnCalcPrivateGeometryShaderWithStreamOutput = CalcPrivateGeometryShaderWithStreamOutput11;
   f->pfnCreateGeometryShaderWithStreamOutput = CreateGeometryShaderWithStreamOutput11;
   f->pfnDestroyShader = DestroyShader;
   f->pfnCalcPrivateSamplerSize = CalcPrivateSamplerSize;
   f->pfnCreateSampler = CreateSampler;
   f->pfnDestroySampler = DestroySampler;
   f->pfnCalcPrivateQuerySize = CalcPrivateQuerySize;
   f->pfnCreateQuery = CreateQuery;
   f->pfnDestroyQuery = DestroyQuery;
   f->pfnCheckFormatSupport = CheckFormatSupport;
   f->pfnCheckMultisampleQualityLevels = CheckMultisampleQualityLevels;
   f->pfnCheckCounterInfo = CheckCounterInfo;
   f->pfnCheckCounter = CheckCounter;
   f->pfnDestroyDevice = DestroyDevice;
   f->pfnSetTextFilterSize = SetTextFilterSize;
   f->pfnResourceConvert = ResourceCopy;
   f->pfnResourceConvertRegion = ResourceCopyRegion;

   /* 11.0 additions */
   f->pfnDrawIndexedInstancedIndirect = DrawIndexedInstancedIndirect11;
   f->pfnDrawInstancedIndirect = DrawInstancedIndirect11;
   f->pfnCommandListExecute = NULL;   /* no D3D11DDICAPS_COMMANDLISTS: the runtime emulates */
   f->pfnHsSetShaderResources = HsSetShaderResources;
   f->pfnHsSetShader = HsSetShader;
   f->pfnHsSetSamplers = HsSetSamplers;
   f->pfnHsSetConstantBuffers = HsSetConstantBuffers;
   f->pfnDsSetShaderResources = DsSetShaderResources;
   f->pfnDsSetShader = DsSetShader;
   f->pfnDsSetSamplers = DsSetSamplers;
   f->pfnDsSetConstantBuffers = DsSetConstantBuffers;
   f->pfnCreateHullShader = CreateHullShader;
   f->pfnCreateDomainShader = CreateDomainShader;
   f->pfnCalcPrivateTessellationShaderSize = CalcPrivateTessellationShaderSize11;
   f->pfnPsSetShaderWithIfaces = PsSetShaderWithIfaces11;
   f->pfnVsSetShaderWithIfaces = VsSetShaderWithIfaces11;
   f->pfnGsSetShaderWithIfaces = GsSetShaderWithIfaces11;
   f->pfnHsSetShaderWithIfaces = HsSetShaderWithIfaces11;
   f->pfnDsSetShaderWithIfaces = DsSetShaderWithIfaces11;
   f->pfnCsSetShaderWithIfaces = CsSetShaderWithIfaces11;
   f->pfnCreateComputeShader = CreateComputeShader;
   f->pfnCsSetShader = CsSetShader;
   f->pfnCsSetShaderResources = CsSetShaderResources;
   f->pfnCsSetSamplers = CsSetSamplers;
   f->pfnCsSetConstantBuffers = CsSetConstantBuffers;
   f->pfnCalcPrivateUnorderedAccessViewSize = CalcPrivateUnorderedAccessViewSize11;
   f->pfnCreateUnorderedAccessView = CreateUnorderedAccessView11;
   f->pfnDestroyUnorderedAccessView = DestroyUnorderedAccessView11;
   f->pfnClearUnorderedAccessViewUint = ClearUnorderedAccessViewUint11;
   f->pfnClearUnorderedAccessViewFloat = ClearUnorderedAccessViewFloat11;
   f->pfnCsSetUnorderedAccessViews = CsSetUnorderedAccessViews11;
   f->pfnDispatch = Dispatch11;
   f->pfnDispatchIndirect = DispatchIndirect11;
   f->pfnSetResourceMinLOD = SetResourceMinLOD11;
   f->pfnCopyStructureCount = CopyStructureCount11;
}


/*
 * ----------------------------------------------------------------------
 *
 * D3D11.1 DDI (elish D1b-2b) --
 *
 *    DWM opened the adapter, saw no 11.1 entry in GetSupportedVersions and
 *    closed it again (97 times in the D1b-2a run): the compositor needs the
 *    11.1 DDI (DXGI 1.2 table).  The 11.1 table is the 11.0 one with new
 *    argument types for a few entries plus five new functions; the changed
 *    entries are converted to the 11.0 / 10.x calls.
 *
 * ----------------------------------------------------------------------
 */

static void APIENTRY
ResourceUpdateSubResourceUP11_1(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hDst, UINT DstSub,
                                const D3D10_DDI_BOX *pBox, const VOID *pData, UINT RowPitch,
                                UINT DepthPitch, UINT CopyFlags)
{
   /* CopyFlags (NO_OVERWRITE / DISCARD) are hints; the plain update is always correct. */
   ResourceUpdateSubResourceUP(hDevice, hDst, DstSub, pBox, pData, RowPitch, DepthPitch);
}

static void APIENTRY
ResourceCopyRegion11_1(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hDst, UINT DstSub, UINT X,
                       UINT Y, UINT Z, D3D10DDI_HRESOURCE hSrc, UINT SrcSub,
                       const D3D10_DDI_BOX *pBox, UINT CopyFlags)
{
   ResourceCopyRegion(hDevice, hDst, DstSub, X, Y, Z, hSrc, SrcSub, pBox);
}

static BOOL APIENTRY
Flush11_1(D3D10DDI_HDEVICE hDevice, UINT FlushFlags)
{
   Flush(hDevice);
   return TRUE;
}

static void APIENTRY
RelocateDeviceFuncs11_1(D3D10DDI_HDEVICE hDevice, struct D3D11_1DDI_DEVICEFUNCS *pFuncs)
{
}

static void
ConvertBlend11_1(const D3D11_1_DDI_BLEND_DESC *in, D3D10_1_DDI_BLEND_DESC *out)
{
   memset(out, 0, sizeof *out);
   out->AlphaToCoverageEnable = in->AlphaToCoverageEnable;
   out->IndependentBlendEnable = in->IndependentBlendEnable;
   for (unsigned i = 0; i < D3D10_DDI_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) {
      const D3D11_1_DDI_RENDER_TARGET_BLEND_DESC *s = &in->RenderTarget[i];
      D3D10_DDI_RENDER_TARGET_BLEND_DESC1 *d = &out->RenderTarget[i];
      d->BlendEnable = s->BlendEnable;
      d->SrcBlend = s->SrcBlend;
      d->DestBlend = s->DestBlend;
      d->BlendOp = s->BlendOp;
      d->SrcBlendAlpha = s->SrcBlendAlpha;
      d->DestBlendAlpha = s->DestBlendAlpha;
      d->BlendOpAlpha = s->BlendOpAlpha;
      d->RenderTargetWriteMask = s->RenderTargetWriteMask;
   }
}

static SIZE_T APIENTRY
CalcPrivateBlendStateSize11_1(D3D10DDI_HDEVICE hDevice, const D3D11_1_DDI_BLEND_DESC *pDesc)
{
   D3D10_1_DDI_BLEND_DESC d;
   ConvertBlend11_1(pDesc, &d);
   return CalcPrivateBlendStateSize1(hDevice, &d);
}

static void APIENTRY
CreateBlendState11_1(D3D10DDI_HDEVICE hDevice, const D3D11_1_DDI_BLEND_DESC *pDesc,
                     D3D10DDI_HBLENDSTATE hState, D3D10DDI_HRTBLENDSTATE hRTState)
{
   D3D10_1_DDI_BLEND_DESC d;
   ConvertBlend11_1(pDesc, &d);
   /* D1b-2d: the logic op (render target 0 only in D3D11.1) goes into the gallium blend state */
   ElishCreateBlendStateLogicOp(hDevice, &d, hState, pDesc->RenderTarget[0].LogicOpEnable,
                                (UINT)pDesc->RenderTarget[0].LogicOp);
}

static void
ConvertRasterizer11_1(const D3D11_1_DDI_RASTERIZER_DESC *in, D3D10_DDI_RASTERIZER_DESC *out)
{
   out->FillMode = in->FillMode;
   out->CullMode = in->CullMode;
   out->FrontCounterClockwise = in->FrontCounterClockwise;
   out->DepthBias = in->DepthBias;
   out->DepthBiasClamp = in->DepthBiasClamp;
   out->SlopeScaledDepthBias = in->SlopeScaledDepthBias;
   out->DepthClipEnable = in->DepthClipEnable;
   out->ScissorEnable = in->ScissorEnable;
   out->MultisampleEnable = in->MultisampleEnable;
   out->AntialiasedLineEnable = in->AntialiasedLineEnable;
   if (in->ForcedSampleCount > 1)
      elish_unimpl("ForcedSampleCount (target-independent rasterization)");
}

static SIZE_T APIENTRY
CalcPrivateRasterizerStateSize11_1(D3D10DDI_HDEVICE hDevice, const D3D11_1_DDI_RASTERIZER_DESC *pDesc)
{
   D3D10_DDI_RASTERIZER_DESC d;
   ConvertRasterizer11_1(pDesc, &d);
   return CalcPrivateRasterizerStateSize(hDevice, &d);
}

static void APIENTRY
CreateRasterizerState11_1(D3D10DDI_HDEVICE hDevice, const D3D11_1_DDI_RASTERIZER_DESC *pDesc,
                          D3D10DDI_HRASTERIZERSTATE hState, D3D10DDI_HRTRASTERIZERSTATE hRTState)
{
   D3D10_DDI_RASTERIZER_DESC d;
   ConvertRasterizer11_1(pDesc, &d);
   CreateRasterizerState(hDevice, &d, hState, hRTState);
}

/* Shaders: the 10.x / 11.0 code does not read the stage signatures (only hull shaders read the
 * tessellation ones, converted below). */
static SIZE_T APIENTRY
CalcPrivateShaderSize11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode,
                          const D3D11_1DDIARG_STAGE_IO_SIGNATURES *pSig)
{
   return sizeof(Shader);
}

static void APIENTRY
CreateVertexShader11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                       D3D10DDI_HRTSHADER hRTShader, const D3D11_1DDIARG_STAGE_IO_SIGNATURES *pSig)
{
   /* D1b-3g: time the first shader creations (the first dwm of a boot stalled in one) */
   static volatile LONG n;
   LONG i = InterlockedIncrement(&n);
   double t0 = ElishNowMs();
   if (g_elish_trace && i <= 3) {
      char l[96];
      _snprintf(l, sizeof l - 1, "elishumd: CreateVertexShader #%ld begin (%u tokens)", i, pCode ? pCode[1] : 0);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   CreateVertexShader(hDevice, pCode, hShader, hRTShader, NULL);
   double dt = ElishNowMs() - t0;
   if (g_elish_trace && (i <= 24 || dt > 200.0)) {
      char l[96];
      _snprintf(l, sizeof l - 1, "elishumd: CreateVertexShader #%ld %.1f ms", i, dt);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
}

static void APIENTRY
CreateGeometryShader11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                         D3D10DDI_HRTSHADER hRTShader, const D3D11_1DDIARG_STAGE_IO_SIGNATURES *pSig)
{
   CreateGeometryShader(hDevice, pCode, hShader, hRTShader, NULL);
}

static void APIENTRY
CreatePixelShader11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                      D3D10DDI_HRTSHADER hRTShader, const D3D11_1DDIARG_STAGE_IO_SIGNATURES *pSig)
{
   static volatile LONG n;
   LONG i = InterlockedIncrement(&n);
   double t0 = ElishNowMs();
   if (g_elish_trace && i <= 3) {
      char l[96];
      _snprintf(l, sizeof l - 1, "elishumd: CreatePixelShader #%ld begin (%u tokens)", i, pCode ? pCode[1] : 0);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
   CreatePixelShader(hDevice, pCode, hShader, hRTShader, NULL);
   double dt = ElishNowMs() - t0;
   if (g_elish_trace && (i <= 24 || dt > 200.0)) {
      char l[96];
      _snprintf(l, sizeof l - 1, "elishumd: CreatePixelShader #%ld %.1f ms", i, dt);
      l[sizeof l - 1] = 0;
      ElishTraceLine(l);
   }
}

static SIZE_T APIENTRY
CalcPrivateGeometryShaderWithStreamOutput11_1(D3D10DDI_HDEVICE hDevice,
                                              const D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *pData,
                                              const D3D11_1DDIARG_STAGE_IO_SIGNATURES *pSig)
{
   return sizeof(Shader);
}

static void APIENTRY
CreateGeometryShaderWithStreamOutput11_1(D3D10DDI_HDEVICE hDevice,
                                         const D3D11DDIARG_CREATEGEOMETRYSHADERWITHSTREAMOUTPUT *pData,
                                         D3D10DDI_HSHADER hShader, D3D10DDI_HRTSHADER hRTShader,
                                         const D3D11_1DDIARG_STAGE_IO_SIGNATURES *pSig)
{
   CreateGeometryShaderWithStreamOutput11(hDevice, pData, hShader, hRTShader, NULL);
}

static SIZE_T APIENTRY
CalcPrivateTessellationShaderSize11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode,
                                      const D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *pSig)
{
   return sizeof(Shader);
}

/* 11.1 signature entries are larger (ENTRY2); the hull shader code reads SystemValue/Register. */
static D3D10DDIARG_SIGNATURE_ENTRY *
ConvertSigEntries11_1(const D3D11_1DDIARG_SIGNATURE_ENTRY2 *in, UINT n, D3D10DDIARG_SIGNATURE_ENTRY *buf,
                      UINT cap)
{
   if (!in)
      return NULL;
   for (UINT i = 0; i < n && i < cap; i++) {
      buf[i].SystemValue = in[i].SystemValue;
      buf[i].Register = in[i].Register;
      buf[i].Mask = in[i].Mask;
   }
   return buf;
}

static void
ConvertTessSig11_1(const D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *in, D3D11DDIARG_TESSELLATION_IO_SIGNATURES *out,
                   D3D10DDIARG_SIGNATURE_ENTRY *ibuf, D3D10DDIARG_SIGNATURE_ENTRY *obuf,
                   D3D10DDIARG_SIGNATURE_ENTRY *pbuf, UINT cap)
{
   memset(out, 0, sizeof *out);
   if (!in)
      return;
   out->NumInputSignatureEntries = MIN2(in->NumInputSignatureEntries, cap);
   out->pInputSignature = ConvertSigEntries11_1(in->pInputSignature, out->NumInputSignatureEntries, ibuf, cap);
   out->NumOutputSignatureEntries = MIN2(in->NumOutputSignatureEntries, cap);
   out->pOutputSignature = ConvertSigEntries11_1(in->pOutputSignature, out->NumOutputSignatureEntries, obuf, cap);
   out->NumPatchConstantSignatureEntries = MIN2(in->NumPatchConstantSignatureEntries, cap);
   out->pPatchConstantSignature = ConvertSigEntries11_1(in->pPatchConstantSignature,
                                                        out->NumPatchConstantSignatureEntries, pbuf, cap);
}

static void APIENTRY
CreateHullShader11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                     D3D10DDI_HRTSHADER hRTShader, const D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *pSig)
{
   D3D10DDIARG_SIGNATURE_ENTRY ib[64], ob[64], pb[64];
   D3D11DDIARG_TESSELLATION_IO_SIGNATURES s;
   ConvertTessSig11_1(pSig, &s, ib, ob, pb, 64);
   CreateHullShader(hDevice, pCode, hShader, hRTShader, pSig ? &s : NULL);
}

static void APIENTRY
CreateDomainShader11_1(D3D10DDI_HDEVICE hDevice, const UINT *pCode, D3D10DDI_HSHADER hShader,
                       D3D10DDI_HRTSHADER hRTShader, const D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *pSig)
{
   D3D10DDIARG_SIGNATURE_ENTRY ib[64], ob[64], pb[64];
   D3D11DDIARG_TESSELLATION_IO_SIGNATURES s;
   ConvertTessSig11_1(pSig, &s, ib, ob, pb, 64);
   CreateDomainShader(hDevice, pCode, hShader, hRTShader, pSig ? &s : NULL);
}

#define ELISH_SETCB11_1(name, stage)                                                          \
   static void APIENTRY name(D3D10DDI_HDEVICE hDevice, UINT Start, UINT Num,                  \
                             const D3D10DDI_HRESOURCE *phBuffers, const UINT *pFirst,         \
                             const UINT *pNum)                                                \
   {                                                                                          \
      ElishSetConstantBuffers1(stage, hDevice, Start, Num, phBuffers, pFirst, pNum);          \
   }
ELISH_SETCB11_1(VsSetConstantBuffers11_1, MESA_SHADER_VERTEX)
ELISH_SETCB11_1(PsSetConstantBuffers11_1, MESA_SHADER_FRAGMENT)
ELISH_SETCB11_1(GsSetConstantBuffers11_1, MESA_SHADER_GEOMETRY)
ELISH_SETCB11_1(HsSetConstantBuffers11_1, MESA_SHADER_TESS_CTRL)
ELISH_SETCB11_1(DsSetConstantBuffers11_1, MESA_SHADER_TESS_EVAL)
ELISH_SETCB11_1(CsSetConstantBuffers11_1, MESA_SHADER_COMPUTE)
#undef ELISH_SETCB11_1

/* New 11.1 entries. */
static void APIENTRY
Discard11_1(D3D10DDI_HDEVICE hDevice, D3D11DDI_HANDLETYPE HandleType, VOID *hResourceOrView,
            const D3D10_DDI_RECT *pRects, UINT NumRects)
{
   /* A hint that the contents may be dropped: doing nothing is correct. */
}

static void APIENTRY
AssignDebugBinary11_1(D3D10DDI_HDEVICE hDevice, D3D10DDI_HSHADER hShader, UINT uBinarySize,
                      const VOID *pBinary)
{
}

static void APIENTRY
CheckDirectFlipSupport11_1(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hResource1,
                           D3D10DDI_HRESOURCE hResource2, UINT CheckDirectFlipFlags, BOOL *pSupported)
{
   if (pSupported)
      *pSupported = FALSE;   /* no direct flip yet: DWM composes */
}

static void APIENTRY
ClearView11_1(D3D10DDI_HDEVICE hDevice, D3D11DDI_HANDLETYPE viewType, VOID *hView, const FLOAT Color[4],
              const D3D10_DDI_RECT *pRects, UINT NumRects)
{
   Device *pDevice = CastDevice(hDevice);
   struct pipe_context *pipe = pDevice->pipe;
   FLOAT c[4] = { Color[0], Color[1], Color[2], Color[3] };

   if (viewType == D3D10DDI_HT_RENDERTARGETVIEW) {
      D3D10DDI_HRENDERTARGETVIEW h;
      h.pDrvPrivate = hView;
      if (!pRects || NumRects == 0) {
         ClearRenderTargetView(hDevice, h, c);
         return;
      }
      struct pipe_surface *surface = CastPipeRenderTargetView(h);
      if (!surface)
         return;
      ElishStaleResolve(pipe, surface->texture, false);   /* elish D1b-6c: partial clear */
      union pipe_color_union cc;
      memcpy(cc.f, c, sizeof c);
      for (UINT i = 0; i < NumRects; i++) {
         int x0 = MAX2(pRects[i].left, 0), y0 = MAX2(pRects[i].top, 0);
         int x1 = pRects[i].right, y1 = pRects[i].bottom;
         if (x1 > x0 && y1 > y0) {
            ElishDirtyAdd(pDevice, surface->texture, y0, y1);   /* elish D1b-4k */
            pipe->clear_render_target(pipe, surface, &cc, x0, y0, x1 - x0, y1 - y0, false);
         }
      }
   } else if (viewType == D3D11DDI_HT_UNORDEREDACCESSVIEW) {
      D3D11DDI_HUNORDEREDACCESSVIEW h;
      h.pDrvPrivate = hView;
      if (NumRects)
         elish_unimpl("ClearView rects on UAVs");
      ClearUnorderedAccessViewFloat11(hDevice, h, c);
   } else {
      elish_unimpl("ClearView on this view type");
   }
}

static void
FillDeviceFuncs11_1(D3D11_1DDI_DEVICEFUNCS *f)
{
   f->pfnDefaultConstantBufferUpdateSubresourceUP = ResourceUpdateSubResourceUP11_1;
   f->pfnVsSetConstantBuffers = VsSetConstantBuffers11_1;
   f->pfnPsSetShaderResources = PsSetShaderResources;
   f->pfnPsSetShader = PsSetShader;
   f->pfnPsSetSamplers = PsSetSamplers;
   f->pfnVsSetShader = VsSetShader;
   f->pfnDrawIndexed = DrawIndexed;
   f->pfnDraw = Draw;
   f->pfnDynamicIABufferMapNoOverwrite = ResourceMap;
   f->pfnDynamicIABufferUnmap = ResourceUnmap;
   f->pfnDynamicConstantBufferMapDiscard = ResourceMap;
   f->pfnDynamicIABufferMapDiscard = ResourceMap;
   f->pfnDynamicConstantBufferUnmap = ResourceUnmap;
   f->pfnPsSetConstantBuffers = PsSetConstantBuffers11_1;
   f->pfnIaSetInputLayout = IaSetInputLayout;
   f->pfnIaSetVertexBuffers = IaSetVertexBuffers;
   f->pfnIaSetIndexBuffer = IaSetIndexBuffer;
   f->pfnDrawIndexedInstanced = DrawIndexedInstanced;
   f->pfnDrawInstanced = DrawInstanced;
   f->pfnDynamicResourceMapDiscard = ResourceMap;
   f->pfnDynamicResourceUnmap = ResourceUnmap;
   f->pfnGsSetConstantBuffers = GsSetConstantBuffers11_1;
   f->pfnGsSetShader = GsSetShader;
   f->pfnIaSetTopology = IaSetTopology;
   f->pfnStagingResourceMap = ResourceMap;
   f->pfnStagingResourceUnmap = ResourceUnmap;
   f->pfnVsSetShaderResources = VsSetShaderResources;
   f->pfnVsSetSamplers = VsSetSamplers;
   f->pfnGsSetShaderResources = GsSetShaderResources;
   f->pfnGsSetSamplers = GsSetSamplers;
   f->pfnSetRenderTargets = SetRenderTargets11;
   f->pfnShaderResourceViewReadAfterWriteHazard = ShaderResourceViewReadAfterWriteHazard;
   f->pfnResourceReadAfterWriteHazard = ResourceReadAfterWriteHazard;
   f->pfnSetBlendState = SetBlendState;
   f->pfnSetDepthStencilState = SetDepthStencilState;
   f->pfnSetRasterizerState = SetRasterizerState;
   f->pfnQueryEnd = QueryEnd;
   f->pfnQueryBegin = QueryBegin;
   f->pfnResourceCopyRegion = ResourceCopyRegion11_1;
   f->pfnResourceUpdateSubresourceUP = ResourceUpdateSubResourceUP11_1;
   f->pfnSoSetTargets = SoSetTargets;
   f->pfnDrawAuto = DrawAuto;
   f->pfnSetViewports = SetViewports;
   f->pfnSetScissorRects = SetScissorRects;
   f->pfnClearRenderTargetView = ClearRenderTargetView;
   f->pfnClearDepthStencilView = ClearDepthStencilView;
   f->pfnSetPredication = SetPredication;
   f->pfnQueryGetData = QueryGetData;
   f->pfnFlush = Flush11_1;
   f->pfnGenMips = GenMips;
   f->pfnResourceCopy = ResourceCopy;
   f->pfnResourceResolveSubresource = ResourceResolveSubResource;
   f->pfnResourceMap = ResourceMap;
   f->pfnResourceUnmap = ResourceUnmap;
   f->pfnResourceIsStagingBusy = ResourceIsStagingBusy;
   f->pfnRelocateDeviceFuncs = RelocateDeviceFuncs11_1;
   f->pfnCalcPrivateResourceSize = CalcPrivateResourceSize11;
   f->pfnCalcPrivateOpenedResourceSize = CalcPrivateOpenedResourceSize;
   f->pfnCreateResource = CreateResource11;
   f->pfnOpenResource = OpenResource;
   f->pfnDestroyResource = DestroyResource;
   f->pfnCalcPrivateShaderResourceViewSize = CalcPrivateShaderResourceViewSize11;
   f->pfnCreateShaderResourceView = CreateShaderResourceView11;
   f->pfnDestroyShaderResourceView = DestroyShaderResourceView;
   f->pfnCalcPrivateRenderTargetViewSize = CalcPrivateRenderTargetViewSize;
   f->pfnCreateRenderTargetView = CreateRenderTargetView;
   f->pfnDestroyRenderTargetView = DestroyRenderTargetView;
   f->pfnCalcPrivateDepthStencilViewSize = CalcPrivateDepthStencilViewSize11;
   f->pfnCreateDepthStencilView = CreateDepthStencilView11;
   f->pfnDestroyDepthStencilView = DestroyDepthStencilView;
   f->pfnCalcPrivateElementLayoutSize = CalcPrivateElementLayoutSize;
   f->pfnCreateElementLayout = CreateElementLayout;
   f->pfnDestroyElementLayout = DestroyElementLayout;
   f->pfnCalcPrivateBlendStateSize = CalcPrivateBlendStateSize11_1;
   f->pfnCreateBlendState = CreateBlendState11_1;
   f->pfnDestroyBlendState = DestroyBlendState;
   f->pfnCalcPrivateDepthStencilStateSize = CalcPrivateDepthStencilStateSize;
   f->pfnCreateDepthStencilState = CreateDepthStencilState;
   f->pfnDestroyDepthStencilState = DestroyDepthStencilState;
   f->pfnCalcPrivateRasterizerStateSize = CalcPrivateRasterizerStateSize11_1;
   f->pfnCreateRasterizerState = CreateRasterizerState11_1;
   f->pfnDestroyRasterizerState = DestroyRasterizerState;
   f->pfnCalcPrivateShaderSize = CalcPrivateShaderSize11_1;
   f->pfnCreateVertexShader = CreateVertexShader11_1;
   f->pfnCreateGeometryShader = CreateGeometryShader11_1;
   f->pfnCreatePixelShader = CreatePixelShader11_1;
   f->pfnCalcPrivateGeometryShaderWithStreamOutput = CalcPrivateGeometryShaderWithStreamOutput11_1;
   f->pfnCreateGeometryShaderWithStreamOutput = CreateGeometryShaderWithStreamOutput11_1;
   f->pfnDestroyShader = DestroyShader;
   f->pfnCalcPrivateSamplerSize = CalcPrivateSamplerSize;
   f->pfnCreateSampler = CreateSampler;
   f->pfnDestroySampler = DestroySampler;
   f->pfnCalcPrivateQuerySize = CalcPrivateQuerySize;
   f->pfnCreateQuery = CreateQuery;
   f->pfnDestroyQuery = DestroyQuery;
   f->pfnCheckFormatSupport = CheckFormatSupport;
   f->pfnCheckMultisampleQualityLevels = CheckMultisampleQualityLevels;
   f->pfnCheckCounterInfo = CheckCounterInfo;
   f->pfnCheckCounter = CheckCounter;
   f->pfnDestroyDevice = DestroyDevice;
   f->pfnSetTextFilterSize = SetTextFilterSize;
   f->pfnResourceConvert = ResourceCopy;
   f->pfnResourceConvertRegion = ResourceCopyRegion11_1;

   /* 11.0 entries */
   f->pfnDrawIndexedInstancedIndirect = DrawIndexedInstancedIndirect11;
   f->pfnDrawInstancedIndirect = DrawInstancedIndirect11;
   f->pfnCommandListExecute = NULL;
   f->pfnHsSetShaderResources = HsSetShaderResources;
   f->pfnHsSetShader = HsSetShader;
   f->pfnHsSetSamplers = HsSetSamplers;
   f->pfnHsSetConstantBuffers = HsSetConstantBuffers11_1;
   f->pfnDsSetShaderResources = DsSetShaderResources;
   f->pfnDsSetShader = DsSetShader;
   f->pfnDsSetSamplers = DsSetSamplers;
   f->pfnDsSetConstantBuffers = DsSetConstantBuffers11_1;
   f->pfnCreateHullShader = CreateHullShader11_1;
   f->pfnCreateDomainShader = CreateDomainShader11_1;
   f->pfnCalcPrivateTessellationShaderSize = CalcPrivateTessellationShaderSize11_1;
   f->pfnPsSetShaderWithIfaces = PsSetShaderWithIfaces11;
   f->pfnVsSetShaderWithIfaces = VsSetShaderWithIfaces11;
   f->pfnGsSetShaderWithIfaces = GsSetShaderWithIfaces11;
   f->pfnHsSetShaderWithIfaces = HsSetShaderWithIfaces11;
   f->pfnDsSetShaderWithIfaces = DsSetShaderWithIfaces11;
   f->pfnCsSetShaderWithIfaces = CsSetShaderWithIfaces11;
   f->pfnCreateComputeShader = CreateComputeShader;
   f->pfnCsSetShader = CsSetShader;
   f->pfnCsSetShaderResources = CsSetShaderResources;
   f->pfnCsSetSamplers = CsSetSamplers;
   f->pfnCsSetConstantBuffers = CsSetConstantBuffers11_1;
   f->pfnCalcPrivateUnorderedAccessViewSize = CalcPrivateUnorderedAccessViewSize11;
   f->pfnCreateUnorderedAccessView = CreateUnorderedAccessView11;
   f->pfnDestroyUnorderedAccessView = DestroyUnorderedAccessView11;
   f->pfnClearUnorderedAccessViewUint = ClearUnorderedAccessViewUint11;
   f->pfnClearUnorderedAccessViewFloat = ClearUnorderedAccessViewFloat11;
   f->pfnCsSetUnorderedAccessViews = CsSetUnorderedAccessViews11;
   f->pfnDispatch = Dispatch11;
   f->pfnDispatchIndirect = DispatchIndirect11;
   f->pfnSetResourceMinLOD = SetResourceMinLOD11;
   f->pfnCopyStructureCount = CopyStructureCount11;

   /* 11.1 additions */
   f->pfnDiscard = Discard11_1;
   f->pfnAssignDebugBinary = AssignDebugBinary11_1;
   f->pfnDynamicConstantBufferMapNoOverwrite = ResourceMap;
   f->pfnCheckDirectFlipSupport = CheckDirectFlipSupport11_1;
   f->pfnClearView = ClearView11_1;
}


/*
 * ----------------------------------------------------------------------
 *
 * WDDM 2.0 DDI (elish D1b-2c) --
 *
 *    With 11.1 listed DWM still closed the adapter after GetSupportedVersions
 *    (D1b-2b run): elishrgpu is a WDDM 2.0 KMD and the compositor wants the
 *    matching UMD DDI.  The WDDM 2.0 table (header minor 25 = 2.0 build 9) is
 *    the 11.1 table in the same order plus new entries; a few entries take
 *    new argument structs (views with PlaneSlice, queries with a context
 *    type, rasterizer with conservative mode, flush with a context type).
 *    Tiled resources, markers and hardware protection are not supported
 *    (caps report none) and are logged no-ops.
 *
 * ----------------------------------------------------------------------
 */

static BOOL APIENTRY
Flush2_0(D3D10DDI_HDEVICE hDevice, UINT contextType, UINT FlushFlags)
{
   Flush(hDevice);
   return TRUE;
}

static void APIENTRY
RelocateDeviceFuncs2_0(D3D10DDI_HDEVICE hDevice, struct D3DWDDM2_0DDI_DEVICEFUNCS *pFuncs)
{
}

static void
ConvertSRV2_0(const D3DWDDM2_0DDIARG_CREATESHADERRESOURCEVIEW *in, D3D11DDIARG_CREATESHADERRESOURCEVIEW *out)
{
   memset(out, 0, sizeof *out);
   out->hDrvResource = in->hDrvResource;
   out->Format = in->Format;
   out->ResourceDimension = in->ResourceDimension;
   switch (in->ResourceDimension) {
   case D3D10DDIRESOURCE_BUFFER:      out->Buffer = in->Buffer; break;
   case D3D11DDIRESOURCE_BUFFEREX:    out->BufferEx = in->BufferEx; break;
   case D3D10DDIRESOURCE_TEXTURE1D:   out->Tex1D = in->Tex1D; break;
   case D3D10DDIRESOURCE_TEXTURE3D:   out->Tex3D = in->Tex3D; break;
   case D3D10DDIRESOURCE_TEXTURECUBE: out->TexCube = in->TexCube; break;
   case D3D10DDIRESOURCE_TEXTURE2D:
      out->Tex2D.MostDetailedMip = in->Tex2D.MostDetailedMip;
      out->Tex2D.FirstArraySlice = in->Tex2D.FirstArraySlice;
      out->Tex2D.MipLevels = in->Tex2D.MipLevels;
      out->Tex2D.ArraySize = in->Tex2D.ArraySize;
      if (in->Tex2D.PlaneSlice)
         elish_unimpl("planar SRVs (PlaneSlice > 0)");
      break;
   default: break;
   }
}

static SIZE_T APIENTRY
CalcPrivateShaderResourceViewSize2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATESHADERRESOURCEVIEW *p)
{
   D3D11DDIARG_CREATESHADERRESOURCEVIEW v;
   ConvertSRV2_0(p, &v);
   return CalcPrivateShaderResourceViewSize11(hDevice, &v);
}

static void APIENTRY
CreateShaderResourceView2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATESHADERRESOURCEVIEW *p,
                            D3D10DDI_HSHADERRESOURCEVIEW hView, D3D10DDI_HRTSHADERRESOURCEVIEW hRTView)
{
   D3D11DDIARG_CREATESHADERRESOURCEVIEW v;
   ConvertSRV2_0(p, &v);
   CreateShaderResourceView11(hDevice, &v, hView, hRTView);
}

static void
ConvertRTV2_0(const D3DWDDM2_0DDIARG_CREATERENDERTARGETVIEW *in, D3D10DDIARG_CREATERENDERTARGETVIEW *out)
{
   memset(out, 0, sizeof *out);
   out->hDrvResource = in->hDrvResource;
   out->Format = in->Format;
   out->ResourceDimension = in->ResourceDimension;
   switch (in->ResourceDimension) {
   case D3D10DDIRESOURCE_BUFFER:      out->Buffer = in->Buffer; break;
   case D3D10DDIRESOURCE_TEXTURE1D:   out->Tex1D = in->Tex1D; break;
   case D3D10DDIRESOURCE_TEXTURE3D:   out->Tex3D = in->Tex3D; break;
   case D3D10DDIRESOURCE_TEXTURECUBE: out->TexCube = in->TexCube; break;
   case D3D10DDIRESOURCE_TEXTURE2D:
      out->Tex2D.MipSlice = in->Tex2D.MipSlice;
      out->Tex2D.FirstArraySlice = in->Tex2D.FirstArraySlice;
      out->Tex2D.ArraySize = in->Tex2D.ArraySize;
      if (in->Tex2D.PlaneSlice)
         elish_unimpl("planar RTVs (PlaneSlice > 0)");
      break;
   default: break;
   }
}

static SIZE_T APIENTRY
CalcPrivateRenderTargetViewSize2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATERENDERTARGETVIEW *p)
{
   D3D10DDIARG_CREATERENDERTARGETVIEW v;
   ConvertRTV2_0(p, &v);
   return CalcPrivateRenderTargetViewSize(hDevice, &v);
}

static void APIENTRY
CreateRenderTargetView2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATERENDERTARGETVIEW *p,
                          D3D10DDI_HRENDERTARGETVIEW hView, D3D10DDI_HRTRENDERTARGETVIEW hRTView)
{
   D3D10DDIARG_CREATERENDERTARGETVIEW v;
   ConvertRTV2_0(p, &v);
   CreateRenderTargetView(hDevice, &v, hView, hRTView);
}

static void
ConvertUAV2_0(const D3DWDDM2_0DDIARG_CREATEUNORDEREDACCESSVIEW *in, D3D11DDIARG_CREATEUNORDEREDACCESSVIEW *out)
{
   memset(out, 0, sizeof *out);
   out->hDrvResource = in->hDrvResource;
   out->Format = in->Format;
   out->ResourceDimension = in->ResourceDimension;
   switch (in->ResourceDimension) {
   case D3D10DDIRESOURCE_BUFFER:    out->Buffer = in->Buffer; break;
   case D3D10DDIRESOURCE_TEXTURE1D: out->Tex1D = in->Tex1D; break;
   case D3D10DDIRESOURCE_TEXTURE3D: out->Tex3D = in->Tex3D; break;
   case D3D10DDIRESOURCE_TEXTURE2D:
      out->Tex2D.MipSlice = in->Tex2D.MipSlice;
      out->Tex2D.FirstArraySlice = in->Tex2D.FirstArraySlice;
      out->Tex2D.ArraySize = in->Tex2D.ArraySize;
      if (in->Tex2D.PlaneSlice)
         elish_unimpl("planar UAVs (PlaneSlice > 0)");
      break;
   default: break;
   }
}

static SIZE_T APIENTRY
CalcPrivateUnorderedAccessViewSize2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATEUNORDEREDACCESSVIEW *p)
{
   return sizeof(UnorderedAccessView);
}

static void APIENTRY
CreateUnorderedAccessView2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATEUNORDEREDACCESSVIEW *p,
                             D3D11DDI_HUNORDEREDACCESSVIEW hView, D3D11DDI_HRTUNORDEREDACCESSVIEW hRTView)
{
   D3D11DDIARG_CREATEUNORDEREDACCESSVIEW v;
   ConvertUAV2_0(p, &v);
   CreateUnorderedAccessView11(hDevice, &v, hView, hRTView);
}

static void
ConvertRasterizer2_0(const D3DWDDM2_0DDI_RASTERIZER_DESC *in, D3D10_DDI_RASTERIZER_DESC *out)
{
   out->FillMode = in->FillMode;
   out->CullMode = in->CullMode;
   out->FrontCounterClockwise = in->FrontCounterClockwise;
   out->DepthBias = in->DepthBias;
   out->DepthBiasClamp = in->DepthBiasClamp;
   out->SlopeScaledDepthBias = in->SlopeScaledDepthBias;
   out->DepthClipEnable = in->DepthClipEnable;
   out->ScissorEnable = in->ScissorEnable;
   out->MultisampleEnable = in->MultisampleEnable;
   out->AntialiasedLineEnable = in->AntialiasedLineEnable;
   if (in->ForcedSampleCount > 1)
      elish_unimpl("ForcedSampleCount (target-independent rasterization)");
   if (in->ConservativeRasterizationMode)
      elish_unimpl("conservative rasterization");
}

static SIZE_T APIENTRY
CalcPrivateRasterizerStateSize2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDI_RASTERIZER_DESC *pDesc)
{
   D3D10_DDI_RASTERIZER_DESC d;
   ConvertRasterizer2_0(pDesc, &d);
   return CalcPrivateRasterizerStateSize(hDevice, &d);
}

static void APIENTRY
CreateRasterizerState2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDI_RASTERIZER_DESC *pDesc,
                         D3D10DDI_HRASTERIZERSTATE hState, D3D10DDI_HRTRASTERIZERSTATE hRTState)
{
   D3D10_DDI_RASTERIZER_DESC d;
   ConvertRasterizer2_0(pDesc, &d);
   CreateRasterizerState(hDevice, &d, hState, hRTState);
}

static SIZE_T APIENTRY
CalcPrivateQuerySize2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATEQUERY *p)
{
   D3D10DDIARG_CREATEQUERY q;
   q.Query = p->Query;
   q.MiscFlags = p->MiscFlags;
   return CalcPrivateQuerySize(hDevice, &q);
}

static void APIENTRY
CreateQuery2_0(D3D10DDI_HDEVICE hDevice, const D3DWDDM2_0DDIARG_CREATEQUERY *p, D3D10DDI_HQUERY hQuery,
               D3D10DDI_HRTQUERY hRTQuery)
{
   D3D10DDIARG_CREATEQUERY q;
   q.Query = p->Query;
   q.MiscFlags = p->MiscFlags;
   CreateQuery(hDevice, &q, hQuery, hRTQuery);
}

static void APIENTRY
CheckMultisampleQualityLevels1_3(D3D10DDI_HDEVICE hDevice, DXGI_FORMAT Format, UINT SampleCount, UINT Flags,
                                 UINT *pNumQualityLevels)
{
   if (Flags) {   /* tiled-resource quality levels: none */
      *pNumQualityLevels = 0;
      return;
   }
   CheckMultisampleQualityLevels(hDevice, Format, SampleCount, pNumQualityLevels);
}

/* Tiled resources (D3DWDDM1_3DDICAPS_D3D11_OPTIONS1 reports tier 0, so only stray calls arrive). */
static void APIENTRY
UpdateTileMappings1_3(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hTiledResource, UINT NumRegions,
                      const D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *pCoords,
                      const D3DWDDM1_3DDI_TILE_REGION_SIZE *pSizes, D3D10DDI_HRESOURCE hTilePool,
                      UINT NumRanges, const UINT *pRangeFlags, const UINT *pTilePoolStartOffsets,
                      const UINT *pRangeTileCounts, UINT Flags)
{
   elish_unimpl("tiled resources (UpdateTileMappings)");
}

static void APIENTRY
CopyTileMappings1_3(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hDst,
                    const D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *pDstCoord, D3D10DDI_HRESOURCE hSrc,
                    const D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *pSrcCoord,
                    const D3DWDDM1_3DDI_TILE_REGION_SIZE *pSize, UINT Flags)
{
   elish_unimpl("tiled resources (CopyTileMappings)");
}

static void APIENTRY
CopyTiles1_3(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hTiled,
             const D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *pCoord, const D3DWDDM1_3DDI_TILE_REGION_SIZE *pSize,
             D3D10DDI_HRESOURCE hBuffer, UINT64 BufferStartOffsetInBytes, UINT Flags)
{
   elish_unimpl("tiled resources (CopyTiles)");
}

static void APIENTRY
UpdateTiles1_3(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hDst,
               const D3DWDDM1_3DDI_TILED_RESOURCE_COORDINATE *pCoord, const D3DWDDM1_3DDI_TILE_REGION_SIZE *pSize,
               const VOID *pSourceTileData, UINT Flags)
{
   elish_unimpl("tiled resources (UpdateTiles)");
}

static void APIENTRY
TiledResourceBarrier1_3(D3D10DDI_HDEVICE hDevice, D3D11DDI_HANDLETYPE BeforeType, VOID *hBefore,
                        D3D11DDI_HANDLETYPE AfterType, VOID *hAfter)
{
}

static void APIENTRY
GetMipPacking1_3(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hTiled, UINT *pNumPackedMips,
                 UINT *pNumTilesForPackedMips)
{
   *pNumPackedMips = 0;
   *pNumTilesForPackedMips = 0;
}

static void APIENTRY
ResizeTilePool1_3(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hTilePool, UINT64 NewSizeInBytes)
{
   elish_unimpl("tiled resources (ResizeTilePool)");
}

static void APIENTRY
SetMarker1_3(D3D10DDI_HDEVICE hDevice)
{
}

static void APIENTRY
SetMarkerMode1_3(D3D10DDI_HDEVICE hDevice, D3DWDDM1_3DDI_MARKER_TYPE Type, UINT Flags)
{
}

static void APIENTRY
SetHardwareProtection2_0(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hResource, BOOL Protected)
{
   if (Protected)
      elish_unimpl("hardware content protection");
}

static void APIENTRY
GetResourceLayout2_0(D3D10DDI_HDEVICE hDevice, D3D10DDI_HRESOURCE hResource, UINT SubresourceCount,
                     D3DKMT_HANDLE *phAllocation, D3DWDDM2_0DDI_TEXTURE_LAYOUT *pLayout,
                     UINT *pMipLevelSwizzleTransition, D3DWDDM2_0DDI_SUBRESOURCE_LAYOUT *pSubresources)
{
   /* Only for D3D12 interop / standard swizzle; not used by D3D11 apps or DWM. */
   elish_unimpl("GetResourceLayout");
}

static HRESULT APIENTRY
RetrieveShaderComment2_0(D3D10DDI_HDEVICE hDevice, D3D10DDI_HSHADER hShader, WCHAR *pBuffer,
                         SIZE_T *pCharacterCountIncludingNullTerminator)
{
   if (pBuffer && pCharacterCountIncludingNullTerminator && *pCharacterCountIncludingNullTerminator)
      pBuffer[0] = 0;
   if (pCharacterCountIncludingNullTerminator)
      *pCharacterCountIncludingNullTerminator = 1;
   return S_OK;
}

static void APIENTRY
SetHardwareProtectionState2_0(D3D10DDI_HDEVICE hDevice, BOOL HwProtectionEnable)
{
}

/* Driver command lists are not supported (THREADING caps 0, the runtime emulates deferred
 * contexts), but the WDDM 2.0 runtime crashed on a NULL entry (host bed, pc 0 right after the
 * GPUVA caps query): every entry gets a function. */
static void APIENTRY
CommandListExecute2_0(D3D10DDI_HDEVICE hDevice, D3D11DDI_HCOMMANDLIST hCommandList)
{
   elish_unimpl("driver command lists (CommandListExecute)");
}

static void APIENTRY
CheckDeferredContextHandleSizes2_0(D3D10DDI_HDEVICE hDevice, UINT *pHSizes, D3D11DDI_HANDLESIZE *pHandleSize)
{
   if (pHSizes)
      *pHSizes = 0;   /* no driver-side deferred handles */
}

static SIZE_T APIENTRY
CalcDeferredContextHandleSize2_0(D3D10DDI_HDEVICE hDevice, D3D11DDI_HANDLETYPE HandleType, VOID *hHandle)
{
   return 0;
}

static SIZE_T APIENTRY
CalcPrivateDeferredContextSize2_0(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CALCPRIVATEDEFERREDCONTEXTSIZE *p)
{
   elish_unimpl("driver deferred contexts");
   return sizeof(Device);
}

static void APIENTRY
CreateDeferredContext2_0(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CREATEDEFERREDCONTEXT *p)
{
   elish_unimpl("driver deferred contexts (CreateDeferredContext)");
}

static void APIENTRY
AbandonCommandList2_0(D3D10DDI_HDEVICE hDevice)
{
}

static SIZE_T APIENTRY
CalcPrivateCommandListSize2_0(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CREATECOMMANDLIST *p)
{
   return 16;
}

static void APIENTRY
CreateCommandList2_0(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CREATECOMMANDLIST *p,
                     D3D11DDI_HCOMMANDLIST hList, D3D11DDI_HRTCOMMANDLIST hRTList)
{
   elish_unimpl("driver command lists (CreateCommandList)");
}

static void APIENTRY
DestroyCommandList2_0(D3D10DDI_HDEVICE hDevice, D3D11DDI_HCOMMANDLIST hList)
{
}

static void APIENTRY
RecycleCommandList2_0(D3D10DDI_HDEVICE hDevice, D3D11DDI_HCOMMANDLIST hList)
{
}

static HRESULT APIENTRY
RecycleCreateCommandList2_0(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CREATECOMMANDLIST *p,
                            D3D11DDI_HCOMMANDLIST hList, D3D11DDI_HRTCOMMANDLIST hRTList)
{
   return E_NOTIMPL;
}

static HRESULT APIENTRY
RecycleCreateDeferredContext2_0(D3D10DDI_HDEVICE hDevice, const D3D11DDIARG_CREATEDEFERREDCONTEXT *p)
{
   return E_NOTIMPL;
}

static void
FillDeviceFuncs2_0(D3DWDDM2_0DDI_DEVICEFUNCS *f)
{
   /* Same order as the 11.1 table for the first 157 entries (checked against d3d10umddi.h). */
   FillDeviceFuncs11_1(reinterpret_cast<D3D11_1DDI_DEVICEFUNCS *>(f));

   f->pfnFlush = Flush2_0;
   f->pfnRelocateDeviceFuncs = RelocateDeviceFuncs2_0;
   f->pfnCalcPrivateShaderResourceViewSize = CalcPrivateShaderResourceViewSize2_0;
   f->pfnCreateShaderResourceView = CreateShaderResourceView2_0;
   f->pfnCalcPrivateRenderTargetViewSize = CalcPrivateRenderTargetViewSize2_0;
   f->pfnCreateRenderTargetView = CreateRenderTargetView2_0;
   f->pfnCalcPrivateRasterizerStateSize = CalcPrivateRasterizerStateSize2_0;
   f->pfnCreateRasterizerState = CreateRasterizerState2_0;
   f->pfnCalcPrivateQuerySize = CalcPrivateQuerySize2_0;
   f->pfnCreateQuery = CreateQuery2_0;
   f->pfnCheckMultisampleQualityLevels = CheckMultisampleQualityLevels1_3;
   f->pfnCalcPrivateUnorderedAccessViewSize = CalcPrivateUnorderedAccessViewSize2_0;
   f->pfnCreateUnorderedAccessView = CreateUnorderedAccessView2_0;

   f->pfnUpdateTileMappings = UpdateTileMappings1_3;
   f->pfnCopyTileMappings = CopyTileMappings1_3;
   f->pfnCopyTiles = CopyTiles1_3;
   f->pfnUpdateTiles = UpdateTiles1_3;
   f->pfnTiledResourceBarrier = TiledResourceBarrier1_3;
   f->pfnGetMipPacking = GetMipPacking1_3;
   f->pfnResizeTilePool = ResizeTilePool1_3;
   f->pfnSetMarker = SetMarker1_3;
   f->pfnSetMarkerMode = SetMarkerMode1_3;
   f->pfnSetHardwareProtection = SetHardwareProtection2_0;
   f->pfnGetResourceLayout = GetResourceLayout2_0;
   f->pfnRetrieveShaderComment = RetrieveShaderComment2_0;
   f->pfnSetHardwareProtectionState = SetHardwareProtectionState2_0;

   f->pfnCommandListExecute = CommandListExecute2_0;
   f->pfnCheckDeferredContextHandleSizes = CheckDeferredContextHandleSizes2_0;
   f->pfnCalcDeferredContextHandleSize = CalcDeferredContextHandleSize2_0;
   f->pfnCalcPrivateDeferredContextSize = CalcPrivateDeferredContextSize2_0;
   f->pfnCreateDeferredContext = CreateDeferredContext2_0;
   f->pfnAbandonCommandList = AbandonCommandList2_0;
   f->pfnCalcPrivateCommandListSize = CalcPrivateCommandListSize2_0;
   f->pfnCreateCommandList = CreateCommandList2_0;
   f->pfnDestroyCommandList = DestroyCommandList2_0;
   f->pfnRecycleCommandList = RecycleCommandList2_0;
   f->pfnRecycleCreateCommandList = RecycleCreateCommandList2_0;
   f->pfnRecycleCreateDeferredContext = RecycleCreateDeferredContext2_0;
   f->pfnRecycleDestroyCommandList = DestroyCommandList2_0;
}
#endif /* SUPPORT_D3D11 */
