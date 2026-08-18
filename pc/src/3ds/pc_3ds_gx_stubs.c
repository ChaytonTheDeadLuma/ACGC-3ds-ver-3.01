/* pc_3ds_gx_stubs.c - GENERATED no-op stubs for GX/VI/PAD/AI hardware APIs
 * and assorted excluded pc_* functions, so the game links and boots with
 * rendering/audio/input inert. 'int f(){return 0;}' is link-safe under C
 * (name-only matching), so real typed call sites are satisfied and args are
 * ignored. Replaced by real backends per 3ds/PORTING.md. */
int GXAbortFrame(void) { return 0; }
int GXClearVtxDesc(void) { return 0; }
int GXDrawDone(void) { return 0; }
int GXEnableTexOffsets(void) { return 0; }
int GXFlush(void) { return 0; }
int GXGetGPStatus(void) { return 0; }
int GXInit(void) { return 0; }
int GXInitFifoBase(void) { return 0; }
int GXInitFifoPtrs(void) { return 0; }
int GXInvalidateVtxCache(void) { return 0; }
int GXPixModeSync(void) { return 0; }
int GXReadXfRasMetric(void) { return 0; }
int GXSaveCPUFifo(void) { return 0; }
int GXSetClipMode(void) { return 0; }
int GXSetCoPlanar(void) { return 0; }
int GXSetCopyClamp(void) { return 0; }
int GXSetCurrentGXThread(void) { return 0; }
int GXSetDither(void) { return 0; }
int GXSetDrawDone(void) { return 0; }
int GXSetDrawDoneCallback(void) { return 0; }
int GXSetDstAlpha(void) { return 0; }
int GXSetFieldMask(void) { return 0; }
int GXSetFieldMode(void) { return 0; }
int GXSetFog(void) { return 0; }
int GXSetFogRangeAdj(void) { return 0; }
int GXSetIndTexCoordScale(void) { return 0; }
int GXSetLineWidth(void) { return 0; }
int GXSetNumIndStages(void) { return 0; }
int GXSetNumTexGens(void) { return 0; }
int GXSetPixelFmt(void) { return 0; }
int GXSetPointSize(void) { return 0; }

int GXSetVtxAttrFmt(void) { return 0; }
int GXSetVtxDesc(void) { return 0; }
int GXSetZCompLoc(void) { return 0; }
int GXSetZTexture(void) { return 0; }
int GXSetTevSwapMode(void) { return 0; }
int GXSetTevSwapModeTable(void) { return 0; }
int GXSetTevDirect(void) { return 0; }

/* --- NES emulator (Famicom/ks_nes_draw.cpp) GX calls. The NES framebuffer is
 * rendered through the game's famicom_draw() quad (which uses the real GX
 * backend), so these ks_nes_draw-only calls are inert. */
extern void GXPosition3f32(float x, float y, float z);
extern void GXTexCoord2f32(float s, float t);
void GXPosition2s16(short x, short y) { GXPosition3f32(x, y, 0.0f); }
void GXTexCoord2u16(unsigned short s, unsigned short t) { GXTexCoord2f32((float)s, (float)t); }
int GXSetChanCtrl(void) { return 0; }
int GXSetIndTexMtx(void) { return 0; }
int GXSetIndTexOrder(void) { return 0; }
int GXSetTevIndirect(void) { return 0; }
int GXSetTexCoordBias(void) { return 0; }
int GXSetTexCoordGen(void) { return 0; }
int GXSetTexCoordScaleManually(void) { return 0; }
/* PAD: implemented in pc_3ds_pad.c */
int pc_audio_update_volumes(void) { return 0; }
int pc_crash_get_addr(void) { return 0; }
int pc_crash_get_data_addr(void) { return 0; }
int pc_crash_get_jmpbuf(void) { return 0; }
int pc_crash_protection_init(void) { return 0; }
int pc_crash_set_jmpbuf(void) { return 0; }
int pc_gx_begin_frame(void) { return 0; }
int pc_model_viewer_cleanup(void) { return 0; }
int pc_model_viewer_init(void) { return 0; }
int pc_platform_shutdown(void) { return 0; }
int pc_typing_queue_pop(void) { return 0; }
int VIConfigure(void) { return 0; }
int VIFlush(void) { return 0; }
int VIGetDTVStatus(void) { return 0; }
int VIInit(void) { return 0; }
int VISetBlack(void) { return 0; }
int VISetNextFrameBuffer(void) { return 0; }
int VISetPostRetraceCallback(void) { return 0; }
int VISetPreRetraceCallback(void) { return 0; }
