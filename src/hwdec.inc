/* Hardware H.264 decoding on the Allwinner A133 (TrimUI Brick / Brick Pro), 2.8.3 — TEST.
 * Included by player.c (uses P). The firmware's video engine (libvdecoder, "cedarc") decodes
 * 1080p60 without using the CPU cores; the app only copies each picture out (NV21 -> YUV420P).
 * Everything is loaded with dlopen: when a library or a symbol is missing, when the decoder
 * refuses the stream or gives no pictures, playback simply carries on with the software decoder.
 * A marker file guards against a crash inside the vendor library: if the app dies while it is
 * there, the next start turns the setting off (see Player_hwCrashed).
 * SPDX-License-Identifier: GPL-3.0-only */
#include <dlfcn.h>
#include <libavcodec/bsf.h>
#include "vdecoder.h"
#include "memoryAdapter.h"

typedef struct {
    VideoDecoder *dec; struct ScMemOpsS *mem; AVBSFContext *bsf; AVPacket *fp;
    int fed_since_pic, pics;
} HwDec;
static struct {
    bool tried, ok;
    void (*AddVDPlugin)(void);
    int (*AddVDPluginSingle)(char *);
    VideoDecoder *(*Create)(void);
    void (*Destroy)(VideoDecoder *);
    int (*Init)(VideoDecoder *, VideoStreamInfo *, VConfig *);
    void (*Reset)(VideoDecoder *);
    int (*Decode)(VideoDecoder *, int, int, int, int64_t);
    int (*ReqBuf)(VideoDecoder *, int, char **, int *, char **, int *, int);
    int (*Submit)(VideoDecoder *, VideoStreamDataInfo *, int);
    VideoPicture *(*ReqPic)(VideoDecoder *, int);
    int (*RetPic)(VideoDecoder *, VideoPicture *);
    struct ScMemOpsS *(*MemOps)(void);
} CDX;
static void hw_marker(char *p, size_t n) { snprintf(p, n, "%s/hwdec-trying", paths.data); }
/* the last start died inside the hardware decoder: turn it off (main.c asks at start) */
bool Player_hwCrashed(void) {
    char p[1100]; hw_marker(p, sizeof(p));
    if (access(p, F_OK)) return false;
    unlink(p);
    return true;
}
static bool cdx_load(void) {
    if (CDX.tried) return CDX.ok;
    CDX.tried = true;
    static const char *const libs[] = {"libcdc_base.so", "libVE.so", "libMemAdapter.so", "libvideoengine.so", "libvdecoder.so"};
    void *h[5] = {0};
    for (int i = 0; i < 5; i++) {
        h[i] = dlopen(libs[i], RTLD_NOW | RTLD_GLOBAL);
        if (!h[i]) { Log_msg("hardware decoder: %s not available (%s)", libs[i], dlerror()); return false; }
    }
    #define SYM(lib, field, name) *(void **)&CDX.field = dlsym(h[lib], name)
    SYM(3, AddVDPlugin, "AddVDPlugin"); SYM(3, AddVDPluginSingle, "AddVDPluginSingle");
    SYM(4, Create, "CreateVideoDecoder"); SYM(4, Destroy, "DestroyVideoDecoder"); SYM(4, Init, "InitializeVideoDecoder");
    SYM(4, Reset, "ResetVideoDecoder"); SYM(4, Decode, "DecodeVideoStream"); SYM(4, ReqBuf, "RequestVideoStreamBuffer");
    SYM(4, Submit, "SubmitVideoStreamData"); SYM(4, ReqPic, "RequestPicture"); SYM(4, RetPic, "ReturnPicture");
    SYM(2, MemOps, "MemAdapterGetOpsS");
    #undef SYM
    if (!CDX.AddVDPlugin || !CDX.Create || !CDX.Destroy || !CDX.Init || !CDX.Reset || !CDX.Decode || !CDX.ReqBuf ||
        !CDX.Submit || !CDX.ReqPic || !CDX.RetPic || !CDX.MemOps) { Log_msg("hardware decoder: a function is missing in the firmware libraries"); return false; }
    CDX.AddVDPlugin();
    CDX.ok = true;
    return true;
}
static void hw_stop(void) {
    HwDec *h = P.hw; if (!h) return;
    if (h->dec) CDX.Destroy(h->dec);
    if (h->mem) CdcMemClose(h->mem);
    av_bsf_free(&h->bsf); av_packet_free(&h->fp);
    free(h); P.hw = NULL;
    char mk[1100]; hw_marker(mk, sizeof(mk)); unlink(mk);   /* stopped normally: not a crash */
}
static void hw_fail(const char *why) {
    Log_msg("hardware decoder: %s, back to the software decoder", why);
    hw_stop();
    P.hw_failed = true;
    char p[1100]; hw_marker(p, sizeof(p)); unlink(p);
    if (P.vdec) avcodec_flush_buffers(P.vdec);
    P.resyncing = true;               /* the software decoder starts at the next keyframe */
}
static void hw_flush(void) {
    HwDec *h = P.hw; if (!h) return;
    CDX.Reset(h->dec); av_bsf_flush(h->bsf); h->fed_since_pic = 0;
}
static void hw_start(void) {
    AVCodecParameters *par = P.vpar;
    if (!par || par->codec_id != AV_CODEC_ID_H264 || par->width <= 0 || par->width > 1920 || par->height > 1088) { P.hw_failed = true; return; }
    if (par->format >= 0 && par->format != AV_PIX_FMT_YUV420P && par->format != AV_PIX_FMT_YUVJ420P) { P.hw_failed = true; return; }   /* 4:2:0 8-bit only */
    if (!cdx_load()) { P.hw_failed = true; return; }
    HwDec *h = calloc(1, sizeof(*h));
    const AVBitStreamFilter *f = av_bsf_get_by_name("h264_mp4toannexb");
    if (!h || !f || av_bsf_alloc(f, &h->bsf) < 0) { free(h); P.hw_failed = true; return; }
    avcodec_parameters_copy(h->bsf->par_in, par);
    h->bsf->time_base_in = P.vtb;
    if (av_bsf_init(h->bsf) < 0) { av_bsf_free(&h->bsf); free(h); P.hw_failed = true; return; }
    h->fp = av_packet_alloc();
    char mk[1100]; hw_marker(mk, sizeof(mk));
    FILE *m = fopen(mk, "w"); if (m) { fputs("1\n", m); fclose(m); sync(); }
    h->mem = CDX.MemOps();
    if (!h->mem || CdcMemOpen(h->mem) < 0) { Log_msg("hardware decoder: memory adapter refused"); h->mem = NULL; P.hw = h; hw_fail("no memory adapter"); return; }
    h->dec = CDX.Create();
    if (!h->dec) { P.hw = h; hw_fail("CreateVideoDecoder failed"); return; }
    VideoStreamInfo si; memset(&si, 0, sizeof(si));
    si.eCodecFormat = VIDEO_CODEC_FORMAT_H264;
    si.nWidth = par->width; si.nHeight = par->height;
    si.nFrameRate = (int)(P.fps * 1000); si.nFrameDuration = P.fps > 0 ? (int)(1000000 / P.fps) : 0;
    si.bIsFramePackage = 1;           /* one whole picture per submit */
    VConfig vc; memset(&vc, 0, sizeof(vc));
    vc.eOutputPixelFormat = PIXEL_FORMAT_NV21;
    vc.nDeInterlaceHoldingFrameBufferNum = 0;
    vc.nDisplayHoldingFrameBufferNum = 2;
    vc.nRotateHoldingFrameBufferNum = 0;
    vc.nDecodeSmoothFrameBufferNum = 3;
    vc.nVbvBufferSize = 4 * 1024 * 1024;
    vc.memops = h->mem;
    int r = CDX.Init(h->dec, &si, &vc);
    if (r != 0 && CDX.AddVDPluginSingle) {   /* the H.264 plug-in was not registered from cedarc.conf: name it */
        CDX.AddVDPluginSingle((char *)"libawh264.so");
        CDX.Destroy(h->dec); h->dec = CDX.Create();
        r = h->dec ? CDX.Init(h->dec, &si, &vc) : -1;
    }
    if (r != 0) { P.hw = h; hw_fail("InitializeVideoDecoder refused this video"); return; }
    P.hw = h;
    P.vdec->skip_frame = AVDISCARD_DEFAULT;
    Log_msg("hardware decoder: on for %dx%d H.264", par->width, par->height);
}
/* copy one decoded picture out (NV21 -> YUV420P) and queue it like a software frame */
static void hw_take(VideoPicture *pic, int cur, double drop) {
    HwDec *h = P.hw;
    int stride = pic->nLineStride > 0 ? pic->nLineStride : pic->nWidth;
    int bufh = (pic->nHeight + 15) & ~15;
    int x0 = pic->nLeftOffset > 0 ? pic->nLeftOffset : 0, y0 = pic->nTopOffset > 0 ? pic->nTopOffset : 0;
    int w = pic->nRightOffset > x0 ? pic->nRightOffset - x0 : pic->nWidth;
    int hh = pic->nBottomOffset > y0 ? pic->nBottomOffset - y0 : pic->nHeight;
    if (P.vpar && w > P.vpar->width) w = P.vpar->width;
    if (P.vpar && hh > P.vpar->height) hh = P.vpar->height;
    w &= ~1; hh &= ~1;
    if (w <= 0 || hh <= 0 || !pic->pData0 || !pic->pData1) return;
    CdcMemFlushCache(h->mem, pic->pData0, stride * bufh);
    CdcMemFlushCache(h->mem, pic->pData1, stride * bufh / 2);
    AVFrame *o = av_frame_alloc();
    o->format = AV_PIX_FMT_YUV420P; o->width = w; o->height = hh;
    if (av_frame_get_buffer(o, 32) < 0) { av_frame_free(&o); return; }
    for (int y = 0; y < hh; y++) memcpy(o->data[0] + y * o->linesize[0], pic->pData0 + (y + y0) * stride + x0, w);
    for (int y = 0; y < hh / 2; y++) {
        const uint8_t *vu = (const uint8_t *)pic->pData1 + (y + y0 / 2) * stride + (x0 & ~1);
        uint8_t *u = o->data[1] + y * o->linesize[1], *v = o->data[2] + y * o->linesize[2];
        for (int x = 0; x < w / 2; x++) { v[x] = vu[2 * x]; u[x] = vu[2 * x + 1]; }
    }
    double pts = pic->nPts >= 0 ? pic->nPts / 1e6 : -1;
    if (++h->pics == 60) { char mk[1100]; hw_marker(mk, sizeof(mk)); unlink(mk); Log_msg("hardware decoder: working (60 pictures)"); }
    h->fed_since_pic = 0;
    if (pts >= 0 && pts < drop - 0.001) { av_frame_free(&o); return; }
    AVFrame *half = half_size(o);
    if (half) { av_frame_free(&o); o = half; }
    pthread_mutex_lock(&P.lock);
    P.decoded++;
    while (!atomic_load(&P.quit) && P.serial == cur && P.fcount >= VFRAMES && !P.vswitch) pthread_cond_wait(&P.cond, &P.lock);
    if (atomic_load(&P.quit) || P.serial != cur || P.vswitch) { pthread_mutex_unlock(&P.lock); av_frame_free(&o); return; }
    int slot = (P.fhead + P.fcount) % VFRAMES;
    if (!P.frames[slot]) P.frames[slot] = av_frame_alloc();
    av_frame_unref(P.frames[slot]); av_frame_move_ref(P.frames[slot], o); av_frame_free(&o);
    P.fpts[slot] = pts >= 0 ? pts : (P.fcount ? P.fpts[(slot + VFRAMES - 1) % VFRAMES] + 1.0 / (P.fps > 0 ? P.fps : 30) : 0);
    P.fcount++;
    pthread_cond_broadcast(&P.cond);
    pthread_mutex_unlock(&P.lock);
}
static void hw_frames(AVFrame *unused, int cur, double drop) {
    (void)unused;
    VideoPicture *pic;
    while (P.hw && (pic = CDX.ReqPic(((HwDec *)P.hw)->dec, 0))) { hw_take(pic, cur, drop); if (P.hw) CDX.RetPic(((HwDec *)P.hw)->dec, pic); }
}
/* one demuxed packet in: Annex B, into the decoder's stream buffer, decode what it can */
static bool hw_feed(AVPacket *pkt) {
    HwDec *h = P.hw;
    if (!pkt) { CDX.Decode(h->dec, 1, 0, 0, 0); return true; }
    if (av_bsf_send_packet(h->bsf, pkt) < 0) return false;
    while (av_bsf_receive_packet(h->bsf, h->fp) == 0) {
        int len = h->fp->size;
        int64_t pts = h->fp->pts != AV_NOPTS_VALUE ? (int64_t)(h->fp->pts * av_q2d(P.vtb) * 1e6) : -1;
        char *b0 = NULL, *b1 = NULL; int s0 = 0, s1 = 0, tries = 0;
        while (CDX.ReqBuf(h->dec, len, &b0, &s0, &b1, &s1, 0) != 0 || s0 + s1 < len) {
            if (++tries > 20) { av_packet_unref(h->fp); return false; }
            int r = CDX.Decode(h->dec, 0, 0, 0, 0);
            hw_frames(NULL, P.serial, P.drop_v);
            if (!P.hw) { av_packet_unref(h->fp); return true; }
            if (r < 0) { av_packet_unref(h->fp); return false; }
        }
        int first = len < s0 ? len : s0;
        memcpy(b0, h->fp->data, first);
        if (len > first) memcpy(b1, h->fp->data + first, len - first);
        VideoStreamDataInfo di; memset(&di, 0, sizeof(di));
        di.pData = b0; di.nLength = len; di.nPts = pts; di.nPcr = -1;
        di.bIsFirstPart = 1; di.bIsLastPart = 1; di.bValid = 1; di.nStreamIndex = 0;
        av_packet_unref(h->fp);
        if (CDX.Submit(h->dec, &di, 0) != 0) return false;
        h->fed_since_pic++;
        for (int i = 0; i < 6; i++) {
            int r = CDX.Decode(h->dec, 0, 0, 0, 0);
            if (r < 0) { Log_msg("hardware decoder: decode error %d", r); return false; }
            hw_frames(NULL, P.serial, P.drop_v);
            if (!P.hw) return true;
            if (r == VDECODE_RESULT_NO_BITSTREAM || r == VDECODE_RESULT_NO_FRAME_BUFFER || r == VDECODE_RESULT_OK) break;
        }
        if (h->fed_since_pic > 120) { hw_fail("no pictures after 120 packets"); return true; }
    }
    return true;
}
