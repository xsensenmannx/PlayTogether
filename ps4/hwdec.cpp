/*
 * H.264-Hardwaredecoder fuer die PS4 (libSceVideodec2).
 *
 * Die ABI-Definitionen und der Ablauf (Compute-Queue, Direct-Memory-Typen,
 * Framebuffer-Rotation, NV12-Ausgabe) folgen dem auf PS4 validierten
 * Moonlight-ps4-Port. Der Decoder wird dynamisch geladen; schlaegt etwas fehl,
 * bleibt der FFmpeg-Pfad in video.cpp unveraendert nutzbar.
 */

#include "hwdec.h"

#include "log.h"

#include <atomic>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include <emmintrin.h>
#include <smmintrin.h>

#include <orbis/GnmDriver.h>
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

namespace
{

constexpr int kOutWidth = 1920;
constexpr int kOutHeight = 1080;
constexpr int kBandRows = 32;
constexpr int kConvertWorkers = 4;

constexpr int kMaxFrameWidth = 1920;
constexpr int kMaxFrameHeight = 1088; /* 1080 auf 16 ausgerichtet */
constexpr int kPipelineDepth = 2;
constexpr int kDpbFrames = 4;
constexpr int kFbCount = kPipelineDepth + 2;
constexpr int kAuCount = 4; /* wie Framebuffer: depth + 2 in Flug */
constexpr size_t kAuInitial = 1024 * 1024;

constexpr size_t kDmemAlign = 0x4000;
constexpr int32_t kMemOnion = 0;      /* ORBIS_KERNEL_WB_ONION */
constexpr int32_t kMemGarlic = 3;     /* ORBIS_KERNEL_WC_GARLIC */
constexpr int32_t kMemWbGarlic = 10;  /* ORBIS_KERNEL_WB_GARLIC */
constexpr int32_t kProtRw = 0x33;

constexpr uint32_t kCodecAvc = 1;
constexpr uint32_t kCodecHevc = 974921; /* SCE_VIDEODEC2_CODEC_TYPE_HEVC */
constexpr uint32_t kResourceEmbedded = 1;
constexpr uint32_t kProfileHigh = 100;
constexpr uint32_t kHevcProfileMain = 1;
constexpr uint32_t kLevel51 = 51;
constexpr uint32_t kHevcLevel41 = 123;
constexpr uint64_t kAffinityAll = 0x3Full;
constexpr int32_t kThreadPrio = 700;
constexpr int kHevcDpbFrames = 6;
constexpr int kHevcGpuLoadLevel = 3;

/* ------------------------------------------------------------------ */
/* libSceVideodec2 ABI (reversed, auf PS4 validiert)                   */
/* ------------------------------------------------------------------ */

typedef struct
{
    uint64_t thisSize;
    uint16_t computePipeId;
    uint16_t computeQueueId;
    bool checkMemoryType;
    uint8_t reserved0;
    uint16_t reserved1;
} Videodec2ComputeConfigInfo;

typedef struct
{
    uint64_t thisSize;
    uint64_t cpuGpuMemorySize;
    void *cpuGpuMemory;
} Videodec2ComputeMemoryInfo;

typedef struct
{
    uint64_t thisSize;
    uint32_t resourceType;
    uint32_t codecType;
    uint32_t profile;
    uint32_t maxLevel;
    int32_t maxFrameWidth;
    int32_t maxFrameHeight;
    int32_t maxDpbFrameCount;
    uint32_t decodePipelineDepth;
    void *computeQueue;
    uint64_t cpuAffinityMask;
    int32_t cpuThreadPriority;
    bool optimizeProgressiveVideo;
    bool checkMemoryType;
    uint8_t reserved0;
    uint8_t reserved1;
    void *extraConfigInfo;
} Videodec2DecoderConfigInfo;

typedef struct
{
    uint64_t thisSize;
    uint64_t cpuMemorySize;
    void *cpuMemory;
    uint64_t gpuMemorySize;
    void *gpuMemory;
    uint64_t cpuGpuMemorySize;
    void *cpuGpuMemory;
    uint64_t maxFrameBufferSize;
    uint32_t frameBufferAlignment;
    uint32_t reserved0;
} Videodec2DecoderMemoryInfo;

/* Nur fuer HEVC. Die Bibliothek liest Tier, Bit-Tiefe und GPU-Last hier
 * heraus; ein NULL-Zeiger laesst Defaults stehen, die nicht zum Stream
 * passen und den Decoder-Core stoeren. */
typedef struct
{
    uint64_t thisSize;
    int32_t tierType;
    int8_t maxBitDepthLuma;
    int8_t maxBitDepthChroma;
    uint16_t reserved0;
    int32_t maxTemporalIdToDecode;
    uint32_t hdrFrameFormat;
    uint32_t gpuLoadLevel;
} Videodec2HevcExtraConfigInfo;

typedef struct
{
    uint64_t thisSize;
    void *auData;
    uint64_t auSize;
    uint64_t ptsData;
    uint64_t dtsData;
    uint64_t attachedData;
} Videodec2InputData;

typedef struct
{
    uint64_t thisSize;
    bool isValid;
    bool isErrorFrame;
    uint8_t pictureCount;
    uint32_t codecType;
    uint32_t frameWidth;
    uint32_t framePitch;
    uint32_t frameHeight;
    void *frameBuffer;
    uint64_t frameBufferSize;
    uint32_t frameFormat;
    uint32_t framePitchInBytes;
} Videodec2OutputInfo;

typedef struct
{
    uint64_t thisSize;
    void *frameBuffer;
    uint64_t frameBufferSize;
    bool isAccepted;
} Videodec2FrameBuffer;

typedef void *Videodec2Decoder;
typedef void *Videodec2ComputeQueue;

typedef int32_t (*QueryComputeMemoryInfoFn)(Videodec2ComputeMemoryInfo *);
typedef int32_t (*AllocateComputeQueueFn)(const Videodec2ComputeConfigInfo *,
                                          const Videodec2ComputeMemoryInfo *,
                                          Videodec2ComputeQueue *);
typedef int32_t (*ReleaseComputeQueueFn)(Videodec2ComputeQueue);
typedef int32_t (*QueryDecoderMemoryInfoFn)(const Videodec2DecoderConfigInfo *,
                                            Videodec2DecoderMemoryInfo *);
typedef int32_t (*CreateDecoderFn)(const Videodec2DecoderConfigInfo *,
                                   const Videodec2DecoderMemoryInfo *,
                                   Videodec2Decoder *);
typedef int32_t (*DeleteDecoderFn)(Videodec2Decoder);
typedef int32_t (*DecodeFn)(Videodec2Decoder, const Videodec2InputData *,
                            Videodec2FrameBuffer *, Videodec2OutputInfo *);
typedef int32_t (*FlushFn)(Videodec2Decoder, Videodec2FrameBuffer *,
                           Videodec2OutputInfo *);
typedef int32_t (*ResetFn)(Videodec2Decoder);

struct HwApi
{
    bool loaded;
    int module;
    int refs;
    Videodec2ComputeQueue queue;
    void *compute_mem;
    off_t compute_off;
    size_t compute_size;
    QueryComputeMemoryInfoFn QueryComputeMemoryInfo;
    AllocateComputeQueueFn AllocateComputeQueue;
    ReleaseComputeQueueFn ReleaseComputeQueue;
    QueryDecoderMemoryInfoFn QueryDecoderMemoryInfo;
    CreateDecoderFn CreateDecoder;
    DeleteDecoderFn DeleteDecoder;
    DecodeFn Decode;
    FlushFn Flush;
    ResetFn Reset;
};

HwApi g_api;
pthread_mutex_t g_api_mutex = PTHREAD_MUTEX_INITIALIZER;

/* ------------------------------------------------------------------ */
/* Direct Memory                                                       */
/* ------------------------------------------------------------------ */

bool alloc_dmem(size_t need, int32_t type, void **ptr, off_t *off, size_t *cap)
{
    need = (need + kDmemAlign - 1) & ~(kDmemAlign - 1);
    if (need < kDmemAlign)
        need = kDmemAlign;
    if (*ptr && *cap >= need)
        return true;
    if (*ptr)
    {
        sceKernelMunmap(*ptr, *cap);
        sceKernelReleaseDirectMemory(*off, *cap);
        *ptr = nullptr;
        *off = 0;
        *cap = 0;
    }

    int rc = sceKernelAllocateDirectMemory(0, (off_t)sceKernelGetDirectMemorySize(),
                                           need, kDmemAlign, type, off);
    if (rc < 0)
        return false;
    rc = sceKernelMapDirectMemory(ptr, need, kProtRw, 0, *off, kDmemAlign);
    if (rc < 0)
    {
        sceKernelReleaseDirectMemory(*off, need);
        *off = 0;
        return false;
    }
    *cap = need;
    return true;
}

void free_dmem(void **ptr, off_t *off, size_t *cap)
{
    if (*ptr && *cap)
    {
        sceKernelMunmap(*ptr, *cap);
        sceKernelReleaseDirectMemory(*off, *cap);
    }
    *ptr = nullptr;
    *off = 0;
    *cap = 0;
}

/* ------------------------------------------------------------------ */
/* Videodec2 laden                                                     */
/* ------------------------------------------------------------------ */

int load_sprx(const char *path)
{
    int rc = (int)sceKernelLoadStartModule(path, 0, nullptr, 0, nullptr, nullptr);
    if (rc < 0)
        rp_log_write("video", "videodec2: %s -> 0x%08x", path, (unsigned)rc);
    return rc;
}

void load_vdec_deps()
{
    static const char *modules[] = {
        "/system/common/lib/libSceVdecCore.sprx",
        "/system/common/lib/libSceVdecSavc.sprx",
        "/system/common/lib/libSceVdecSavc2.sprx",
        "/system/common/lib/libSceVdecwrap.sprx",
    };
    for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); i++)
    {
        int rc = load_sprx(modules[i]);
        if (rc < 0)
            rp_log_write("video", "videodec2: optional %s -> 0x%08x",
                         modules[i], (unsigned)rc);
    }
    uint32_t rc = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_VDECCORE);
    if ((int32_t)rc < 0)
        rp_log_write("video", "videodec2: VDECCORE -> 0x%08x", (unsigned)rc);
}

bool dlsym_fn(int module, const char *name, void **out)
{
    int rc = sceKernelDlsym(module, name, out);
    if (rc != 0 || !*out)
    {
        rp_log_write("video", "videodec2: Dlsym %s -> 0x%08x", name, (unsigned)rc);
        return false;
    }
    return true;
}

bool ensure_compute_queue_locked()
{
    if (g_api.queue)
        return true;

    Videodec2ComputeMemoryInfo mi;
    memset(&mi, 0, sizeof(mi));
    mi.thisSize = sizeof(mi);
    int rc = g_api.QueryComputeMemoryInfo(&mi);
    if (rc < 0 || mi.cpuGpuMemorySize == 0)
    {
        rp_log_write("video", "videodec2: QueryComputeMemoryInfo -> 0x%08x",
                     (unsigned)rc);
        return false;
    }
    if (!alloc_dmem((size_t)mi.cpuGpuMemorySize, kMemOnion, &g_api.compute_mem,
                    &g_api.compute_off, &g_api.compute_size))
    {
        rp_log_write("video", "videodec2: Compute-Speicher (%llu Byte) fehlt",
                     (unsigned long long)mi.cpuGpuMemorySize);
        return false;
    }
    mi.cpuGpuMemory = g_api.compute_mem;

    static const uint16_t pipes[] = { 0, 0, 1, 1, 2, 3, 4 };
    static const uint16_t queues[] = { 0, 1, 0, 1, 0, 0, 0 };
    for (size_t i = 0; i < sizeof(pipes) / sizeof(pipes[0]); i++)
    {
        Videodec2ComputeConfigInfo ci;
        memset(&ci, 0, sizeof(ci));
        ci.thisSize = sizeof(ci);
        ci.computePipeId = pipes[i];
        ci.computeQueueId = queues[i];
        ci.checkMemoryType = true;

        Videodec2ComputeQueue queue = nullptr;
        rc = g_api.AllocateComputeQueue(&ci, &mi, &queue);
        if (rc == 0 && queue)
        {
            g_api.queue = queue;
            rp_log_write("video", "videodec2: Compute-Queue pipe=%u queue=%u",
                         pipes[i], queues[i]);
            return true;
        }
        if ((unsigned)rc == 0x811d0109u)
            rp_log_write("video", "videodec2: Compute-Speicher ist nicht ONION");
    }

    free_dmem(&g_api.compute_mem, &g_api.compute_off, &g_api.compute_size);
    return false;
}

bool load_api_locked()
{
    if (g_api.loaded)
        return true;

    memset(&g_api, 0, sizeof(g_api));
    g_api.module = -1;

    load_vdec_deps();

    int module = load_sprx("/system/common/lib/libSceVideodec2.sprx");
    if (module < 0)
        module = load_sprx("libSceVideodec2.sprx");
    if (module < 0)
        return false;

    if (!dlsym_fn(module, "sceVideodec2QueryComputeMemoryInfo",
                  (void **)&g_api.QueryComputeMemoryInfo) ||
        !dlsym_fn(module, "sceVideodec2AllocateComputeQueue",
                  (void **)&g_api.AllocateComputeQueue) ||
        !dlsym_fn(module, "sceVideodec2ReleaseComputeQueue",
                  (void **)&g_api.ReleaseComputeQueue) ||
        !dlsym_fn(module, "sceVideodec2QueryDecoderMemoryInfo",
                  (void **)&g_api.QueryDecoderMemoryInfo) ||
        !dlsym_fn(module, "sceVideodec2CreateDecoder",
                  (void **)&g_api.CreateDecoder) ||
        !dlsym_fn(module, "sceVideodec2DeleteDecoder",
                  (void **)&g_api.DeleteDecoder) ||
        !dlsym_fn(module, "sceVideodec2Decode", (void **)&g_api.Decode) ||
        !dlsym_fn(module, "sceVideodec2Flush", (void **)&g_api.Flush) ||
        !dlsym_fn(module, "sceVideodec2Reset", (void **)&g_api.Reset))
        return false;

    if (!ensure_compute_queue_locked())
        return false;

    g_api.module = module;
    g_api.loaded = true;
    rp_log_write("video", "videodec2: Bibliothek geladen");
    return true;
}

bool acquire_api()
{
    pthread_mutex_lock(&g_api_mutex);
    bool ok = load_api_locked();
    if (ok)
        g_api.refs++;
    pthread_mutex_unlock(&g_api_mutex);
    return ok;
}

void release_api()
{
    pthread_mutex_lock(&g_api_mutex);
    if (g_api.refs > 0)
        g_api.refs--;
    pthread_mutex_unlock(&g_api_mutex);
}

void fill_decoder_config(Videodec2DecoderConfigInfo *config,
                         Videodec2ComputeQueue queue, int width, int height,
                         bool hevc, Videodec2HevcExtraConfigInfo *extra)
{
    memset(config, 0, sizeof(*config));
    config->thisSize = sizeof(*config);
    config->resourceType = kResourceEmbedded;
    if (hevc)
    {
        config->codecType = kCodecHevc;
        config->profile = kHevcProfileMain;
        config->maxLevel = kHevcLevel41;
        config->maxFrameWidth = (width + 63) & ~63;
        config->maxFrameHeight = (height + 63) & ~63;
        config->maxDpbFrameCount = kHevcDpbFrames;
        config->decodePipelineDepth = kPipelineDepth;
        config->computeQueue = queue;
        config->cpuAffinityMask = kAffinityAll;
        config->cpuThreadPriority = kThreadPrio;
        config->optimizeProgressiveVideo = true;
        config->checkMemoryType = false;
        if (extra)
        {
            memset(extra, 0, sizeof(*extra));
            extra->thisSize = sizeof(*extra);
            extra->tierType = 1; /* High tier; deckt Main-Streams mit ab. */
            extra->maxBitDepthLuma = 8;
            extra->maxBitDepthChroma = 8;
            extra->maxTemporalIdToDecode = -1;
            extra->hdrFrameFormat = 0;
            extra->gpuLoadLevel = kHevcGpuLoadLevel;
            config->extraConfigInfo = extra;
        }
        return;
    }

    config->codecType = kCodecAvc;
    config->profile = kProfileHigh;
    config->maxLevel = kLevel51;
    config->maxFrameWidth = width;
    config->maxFrameHeight = (height + 15) & ~15;
    config->maxDpbFrameCount = kDpbFrames;
    config->decodePipelineDepth = kPipelineDepth;
    config->computeQueue = queue;
    config->cpuAffinityMask = kAffinityAll;
    config->cpuThreadPriority = kThreadPrio;
    config->optimizeProgressiveVideo = true;
    config->checkMemoryType = false;
    config->extraConfigInfo = 0;
}

/* ------------------------------------------------------------------ */
/* NV12 -> BGRA (SSE2, BT.601)                                         */
/* ------------------------------------------------------------------ */

inline int clamp_u8(int value)
{
    return value < 0 ? 0 : (value > 255 ? 255 : value);
}

inline void nv12_to_bgra_px(uint8_t *dst, int y, int u, int v)
{
    dst[0] = (uint8_t)clamp_u8(y + ((227 * u) >> 7));
    dst[1] = (uint8_t)clamp_u8(y - ((44 * u + 92 * v) >> 7));
    dst[2] = (uint8_t)clamp_u8(y + ((179 * v) >> 7));
    dst[3] = 0xFF;
}

inline __attribute__((always_inline)) void
bgra_store8(uint8_t *dst, __m128i y16, __m128i rv, __m128i guv, __m128i bu,
            __m128i a255)
{
    __m128i r = _mm_add_epi16(y16, rv);
    __m128i g = _mm_sub_epi16(y16, guv);
    __m128i b = _mm_add_epi16(y16, bu);
    __m128i br = _mm_packus_epi16(b, r);
    __m128i ga = _mm_packus_epi16(g, a255);
    __m128i bg0 = _mm_unpacklo_epi8(br, ga);
    __m128i ra0 = _mm_unpackhi_epi8(br, ga);
    __m128i px0 = _mm_unpacklo_epi16(bg0, ra0);
    __m128i px1 = _mm_unpackhi_epi16(bg0, ra0);
    _mm_storeu_si128((__m128i *)(void *)dst, px0);
    _mm_storeu_si128((__m128i *)(void *)(dst + 16), px1);
}

/*
 * 16 Pixel pro Iteration, zwei Y-Zeilen pro UV-Zeile. WC=true liest den
 * Decoder-Framebuffer per MOVNTDQA (SSE4.1); das ist der richtige Zugriff auf
 * Write-Combining-Speicher. Fuer cachebare Aliase reichen normale Loads.
 */
template <bool WC>
__attribute__((target("sse4.1")))
void nv12_to_bgra_impl(uint8_t *dst, int dst_pitch, int width, int height,
                       const uint8_t *y, const uint8_t *uv,
                       int pitch_y, int pitch_uv)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i m00ff = _mm_set1_epi16(0x00FF);
    const __m128i c128 = _mm_set1_epi16(128);
    const __m128i c179 = _mm_set1_epi16(179);
    const __m128i c44 = _mm_set1_epi16(44);
    const __m128i c92 = _mm_set1_epi16(92);
    const __m128i c227 = _mm_set1_epi16(227);
    const __m128i a255 = _mm_set1_epi16(255);

    int row = 0;
    for (; row + 1 < height; row += 2)
    {
        uint8_t *drow0 = dst + (size_t)row * (size_t)dst_pitch;
        uint8_t *drow1 = drow0 + dst_pitch;
        const uint8_t *yrow0 = y + (size_t)row * (size_t)pitch_y;
        const uint8_t *yrow1 = yrow0 + pitch_y;
        const uint8_t *uvrow = uv + (size_t)(row / 2) * (size_t)pitch_uv;

        int x = 0;
        for (; x + 15 < width; x += 16)
        {
            _mm_prefetch((const char *)(yrow1 + pitch_y + x), _MM_HINT_T0);
            _mm_prefetch((const char *)(uvrow + pitch_uv + x), _MM_HINT_T0);

            __m128i uv8;
            if constexpr (WC)
                uv8 = _mm_stream_load_si128((const __m128i *)(const void *)(uvrow + x));
            else
                uv8 = _mm_loadu_si128((const __m128i *)(const void *)(uvrow + x));

            __m128i u16 = _mm_sub_epi16(_mm_and_si128(uv8, m00ff), c128);
            __m128i v16 = _mm_sub_epi16(_mm_srli_epi16(uv8, 8), c128);
            __m128i rv = _mm_srai_epi16(_mm_mullo_epi16(v16, c179), 7);
            __m128i guv = _mm_srai_epi16(
                _mm_add_epi16(_mm_mullo_epi16(u16, c44),
                              _mm_mullo_epi16(v16, c92)), 7);
            __m128i bu = _mm_srai_epi16(_mm_mullo_epi16(u16, c227), 7);

            __m128i rv_lo = _mm_unpacklo_epi16(rv, rv);
            __m128i rv_hi = _mm_unpackhi_epi16(rv, rv);
            __m128i guv_lo = _mm_unpacklo_epi16(guv, guv);
            __m128i guv_hi = _mm_unpackhi_epi16(guv, guv);
            __m128i bu_lo = _mm_unpacklo_epi16(bu, bu);
            __m128i bu_hi = _mm_unpackhi_epi16(bu, bu);

            __m128i y0;
            __m128i y1;
            if constexpr (WC)
            {
                y0 = _mm_stream_load_si128((const __m128i *)(const void *)(yrow0 + x));
                y1 = _mm_stream_load_si128((const __m128i *)(const void *)(yrow1 + x));
            }
            else
            {
                y0 = _mm_loadu_si128((const __m128i *)(const void *)(yrow0 + x));
                y1 = _mm_loadu_si128((const __m128i *)(const void *)(yrow1 + x));
            }

            bgra_store8(drow0 + (size_t)x * 4, _mm_unpacklo_epi8(y0, zero),
                        rv_lo, guv_lo, bu_lo, a255);
            bgra_store8(drow0 + (size_t)x * 4 + 32, _mm_unpackhi_epi8(y0, zero),
                        rv_hi, guv_hi, bu_hi, a255);
            bgra_store8(drow1 + (size_t)x * 4, _mm_unpacklo_epi8(y1, zero),
                        rv_lo, guv_lo, bu_lo, a255);
            bgra_store8(drow1 + (size_t)x * 4 + 32, _mm_unpackhi_epi8(y1, zero),
                        rv_hi, guv_hi, bu_hi, a255);
        }

        for (; x < width; x++)
        {
            int uu = (int)uvrow[(x / 2) * 2] - 128;
            int vv = (int)uvrow[(x / 2) * 2 + 1] - 128;
            nv12_to_bgra_px(drow0 + (size_t)x * 4, yrow0[x], uu, vv);
            nv12_to_bgra_px(drow1 + (size_t)x * 4, yrow1[x], uu, vv);
        }
    }

    for (; row < height; row++)
    {
        uint8_t *drow = dst + (size_t)row * (size_t)dst_pitch;
        const uint8_t *yrow = y + (size_t)row * (size_t)pitch_y;
        const uint8_t *uvrow = uv + (size_t)(row / 2) * (size_t)pitch_uv;
        for (int x = 0; x < width; x++)
        {
            int uu = (int)uvrow[(x / 2) * 2] - 128;
            int vv = (int)uvrow[(x / 2) * 2 + 1] - 128;
            nv12_to_bgra_px(drow + (size_t)x * 4, yrow[x], uu, vv);
        }
    }
}

void nv12_to_bgra_rows(uint8_t *dst, int dst_pitch, int width,
                       int row0, int row1,
                       const uint8_t *y, const uint8_t *uv,
                       int pitch_y, int pitch_uv)
{
    if (row1 <= row0)
        return;
    nv12_to_bgra_impl<false>(
        dst + (size_t)row0 * (size_t)dst_pitch, dst_pitch, width, row1 - row0,
        y + (size_t)row0 * (size_t)pitch_y,
        uv + (size_t)(row0 / 2) * (size_t)pitch_uv, pitch_y, pitch_uv);
}

void nv12_to_bgra_rows_wc(uint8_t *dst, int dst_pitch, int width,
                          int row0, int row1,
                          const uint8_t *y, const uint8_t *uv,
                          int pitch_y, int pitch_uv)
{
    if (row1 <= row0)
        return;
    uint8_t *d = dst + (size_t)row0 * (size_t)dst_pitch;
    const uint8_t *yp = y + (size_t)row0 * (size_t)pitch_y;
    const uint8_t *uvp = uv + (size_t)(row0 / 2) * (size_t)pitch_uv;
    bool aligned = (((uintptr_t)d | (uintptr_t)yp | (uintptr_t)uvp |
                     (uintptr_t)pitch_y | (uintptr_t)pitch_uv) & 15u) == 0;
    if (aligned)
        nv12_to_bgra_impl<true>(d, dst_pitch, width, row1 - row0, yp, uvp,
                                pitch_y, pitch_uv);
    else
        nv12_to_bgra_impl<false>(d, dst_pitch, width, row1 - row0, yp, uvp,
                                 pitch_y, pitch_uv);
}

void nv12_to_bgra_scaled_rows(uint8_t *dst, int dst_pitch, int dst_w,
                              int row0, int row1, int dst_h,
                              const uint8_t *y, const uint8_t *uv,
                              int pitch_y, int pitch_uv,
                              int src_h, const int *x_lut)
{
    for (int row = row0; row < row1; row++)
    {
        int src_row = (int)(((int64_t)row * src_h) / dst_h);
        if (src_row >= src_h)
            src_row = src_h - 1;
        if (src_row < 0)
            src_row = 0;
        uint8_t *drow = dst + (size_t)row * (size_t)dst_pitch;
        const uint8_t *yrow = y + (size_t)src_row * (size_t)pitch_y;
        const uint8_t *uvrow = uv + (size_t)(src_row / 2) * (size_t)pitch_uv;
        for (int x = 0; x < dst_w; x++)
        {
            int sx = x_lut[x];
            int uvx = (sx / 2) * 2;
            nv12_to_bgra_px(drow + (size_t)x * 4, yrow[sx],
                            (int)uvrow[uvx] - 128,
                            (int)uvrow[uvx + 1] - 128);
        }
    }
}

/* WC_GARLIC -> cachebarer Puffer (MOVNTDQA, SSE4.1). */
__attribute__((target("sse4.1")))
void wc_bounce_copy(uint8_t *dst, const uint8_t *src, size_t size)
{
    size_t head = 0;
    while (head < size && (((uintptr_t)(src + head)) & 15u) != 0)
    {
        dst[head] = src[head];
        head++;
    }
    size_t blocks = (size - head) / 16u;
    const __m128i *s = (const __m128i *)(const void *)(src + head);
    __m128i *d = (__m128i *)(void *)(dst + head);
    for (size_t i = 0; i < blocks; i++)
        _mm_storeu_si128(d + i, _mm_stream_load_si128(s + i));
    head += blocks * 16u;
    while (head < size)
    {
        dst[head] = src[head];
        head++;
    }
    _mm_sfence();
}

void invalidate_cache(const void *data, size_t size)
{
    uintptr_t address = (uintptr_t)data & ~(uintptr_t)63u;
    uintptr_t end = (uintptr_t)data + size;
    for (; address < end; address += 64u)
        _mm_clflush((void *)address);
    _mm_mfence();
}

/* 1088 -> 1080, 736 -> 720: die Videodec2-Ausgabe ist auf Makroblockhoehe
 * aufgefuellt. Nur die bekannten Ausgabeformate werden beschnitten. */
int display_height(int coded_width, int coded_height)
{
    if (coded_height <= 1080)
        return coded_height;
    if (coded_width >= 1920 && coded_height <= 1088)
        return 1080;
    if (coded_width >= 1280 && coded_height <= 736)
        return 720;
    return coded_height > kMaxFrameHeight ? kMaxFrameHeight : coded_height;
}

struct ConvertJob
{
    uint8_t *dst;
    int dst_pitch;
    int dst_w;
    int dst_h;
    const uint8_t *y;
    const uint8_t *uv;
    int pitch_y;
    int pitch_uv;
    int src_w;
    int src_h;
    const int *x_lut;
    bool wc;
};

} // namespace

/* ------------------------------------------------------------------ */
/* Decoder-Instanz                                                     */
/* ------------------------------------------------------------------ */

struct RpHwH264Decoder::Impl
{
    Impl();
    ~Impl();

    void reset_state();
    bool create(bool hevc, char *error, size_t error_size);
    void destroy();
    int decode(const uint8_t *data, size_t size, uint8_t *destination);

    bool start_workers();
    void stop_workers();
    void build_lut(int src_w);
    void convert(uint8_t *dst, const uint8_t *src, int pitch,
                 int coded_h, int disp_w, int disp_h);

    static void *worker_entry(void *arg);
    static void run_bands(Impl *im);

    Videodec2Decoder decoder;
    Videodec2DecoderConfigInfo config;
    Videodec2HevcExtraConfigInfo hevc_extra;
    bool hevc;
    bool api_acquired;

    void *cpu_mem;
    off_t cpu_off;
    size_t cpu_size;
    void *gpu_mem;
    off_t gpu_off;
    size_t gpu_size;
    void *cpugpu_mem;
    off_t cpugpu_off;
    size_t cpugpu_size;

    uint8_t *fb_mem;
    uint8_t *fb_cpu;
    off_t fb_off;
    size_t fb_size;
    size_t fb_stride;
    int fb_count;
    int fb_index;
    bool fb_alias;
    bool fb_wc;

    uint8_t *au_mem[kAuCount];
    off_t au_off[kAuCount];
    size_t au_cap[kAuCount];
    int au_index;
    uint64_t pts;

    unsigned err_streak;

    pthread_t workers[kConvertWorkers];
    int worker_count;
    bool workers_stop;
    pthread_mutex_t job_mutex;
    pthread_cond_t job_cv;
    int job_seq;
    int job_done;
    ConvertJob job;
    std::atomic<int> next_band;

    int *x_lut;
    int x_lut_src_w;

    uint8_t *wc_scratch;
    size_t wc_scratch_size;
};

RpHwH264Decoder::Impl::Impl()
    : decoder(nullptr), hevc(false), api_acquired(false),
      cpu_mem(nullptr), cpu_off(0), cpu_size(0),
      gpu_mem(nullptr), gpu_off(0), gpu_size(0),
      cpugpu_mem(nullptr), cpugpu_off(0), cpugpu_size(0),
      fb_mem(nullptr), fb_cpu(nullptr), fb_off(0), fb_size(0), fb_stride(0),
      fb_count(0), fb_index(0), fb_alias(false), fb_wc(true),
      au_index(0), pts(0), err_streak(0), worker_count(0),
      workers_stop(false), job_seq(0), job_done(0), next_band(0),
      x_lut(nullptr), x_lut_src_w(0), wc_scratch(nullptr), wc_scratch_size(0)
{
    memset(&config, 0, sizeof(config));
    memset(&hevc_extra, 0, sizeof(hevc_extra));
    memset(au_mem, 0, sizeof(au_mem));
    memset(au_off, 0, sizeof(au_off));
    memset(au_cap, 0, sizeof(au_cap));
    memset(&job, 0, sizeof(job));
    memset(workers, 0, sizeof(workers));
    pthread_mutex_init(&job_mutex, nullptr);
    pthread_cond_init(&job_cv, nullptr);
}

RpHwH264Decoder::Impl::~Impl()
{
    destroy();
    pthread_cond_destroy(&job_cv);
    pthread_mutex_destroy(&job_mutex);
}

void RpHwH264Decoder::Impl::reset_state()
{
    decoder = nullptr;
    memset(&config, 0, sizeof(config));
    memset(&hevc_extra, 0, sizeof(hevc_extra));
    cpu_mem = nullptr; cpu_off = 0; cpu_size = 0;
    gpu_mem = nullptr; gpu_off = 0; gpu_size = 0;
    cpugpu_mem = nullptr; cpugpu_off = 0; cpugpu_size = 0;
    fb_mem = nullptr; fb_cpu = nullptr; fb_off = 0; fb_size = 0;
    fb_stride = 0; fb_count = 0; fb_index = 0;
    fb_alias = false; fb_wc = true;
    memset(au_mem, 0, sizeof(au_mem));
    memset(au_off, 0, sizeof(au_off));
    memset(au_cap, 0, sizeof(au_cap));
    au_index = 0;
    pts = 0;
    err_streak = 0;
    job_seq = 0;
    job_done = 0;
    x_lut_src_w = 0;
}

bool RpHwH264Decoder::Impl::create(bool hevc, char *error, size_t error_size)
{
    destroy();
    reset_state();
    this->hevc = hevc;

    if (!acquire_api())
    {
        snprintf(error, error_size, "libSceVideodec2 nicht verfuegbar");
        return false;
    }
    api_acquired = true;

    fill_decoder_config(&config, g_api.queue, kMaxFrameWidth, kMaxFrameHeight,
                        hevc, &hevc_extra);

    Videodec2DecoderMemoryInfo memory;
    memset(&memory, 0, sizeof(memory));
    memory.thisSize = sizeof(memory);
    int rc = g_api.QueryDecoderMemoryInfo(&config, &memory);
    if (rc < 0)
    {
        snprintf(error, error_size, "QueryDecoderMemoryInfo: 0x%08x", (unsigned)rc);
        destroy();
        return false;
    }

    if (memory.cpuMemorySize &&
        !alloc_dmem((size_t)memory.cpuMemorySize, kMemOnion,
                    &cpu_mem, &cpu_off, &cpu_size))
    {
        snprintf(error, error_size, "Decoder-CPU-Speicher fehlt");
        destroy();
        return false;
    }
    memory.cpuMemory = cpu_mem;

    if (memory.gpuMemorySize &&
        !alloc_dmem((size_t)memory.gpuMemorySize, kMemGarlic,
                    &gpu_mem, &gpu_off, &gpu_size))
    {
        snprintf(error, error_size, "Decoder-GPU-Speicher fehlt");
        destroy();
        return false;
    }
    memory.gpuMemory = gpu_mem;

    if (memory.cpuGpuMemorySize &&
        !alloc_dmem((size_t)memory.cpuGpuMemorySize, kMemOnion,
                    &cpugpu_mem, &cpugpu_off, &cpugpu_size))
    {
        snprintf(error, error_size, "Decoder-CPU/GPU-Speicher fehlt");
        destroy();
        return false;
    }
    memory.cpuGpuMemory = cpugpu_mem;

    if (memory.maxFrameBufferSize == 0)
    {
        snprintf(error, error_size, "Decoder meldet keinen Framebuffer");
        destroy();
        return false;
    }

    size_t align = memory.frameBufferAlignment ? memory.frameBufferAlignment : 0x100;
    if (align < kDmemAlign)
        align = kDmemAlign;
    size_t stride = ((size_t)memory.maxFrameBufferSize + align - 1) & ~(align - 1);
    size_t total = stride * (size_t)kFbCount;

    rc = sceKernelAllocateDirectMemory(0, (off_t)sceKernelGetDirectMemorySize(),
                                       total, align, kMemGarlic, &fb_off);
    if (rc < 0)
    {
        snprintf(error, error_size, "Framebuffer-Speicher: 0x%08x", (unsigned)rc);
        destroy();
        return false;
    }
    fb_size = total;
    fb_stride = stride;
    fb_count = kFbCount;
    fb_index = 0;
    fb_alias = false;
    fb_wc = true;

    static const struct
    {
        int32_t type;
        size_t align;
        const char *name;
    } tries[] = {
        { kMemOnion, align, "ONION" },
        { kMemOnion, kDmemAlign, "ONION/16k" },
        { kMemWbGarlic, align, "WB_GARLIC" },
        { kMemWbGarlic, kDmemAlign, "WB_GARLIC/16k" },
    };
    for (size_t i = 0; i < sizeof(tries) / sizeof(tries[0]); i++)
    {
        void *mapped = nullptr;
        int map_rc = sceKernelMapDirectMemory2(&mapped, total, tries[i].type,
                                               kProtRw, 0, fb_off, tries[i].align);
        if (map_rc == 0 && mapped)
        {
            fb_mem = (uint8_t *)mapped;
            fb_cpu = (uint8_t *)mapped;
            fb_alias = true;
            fb_wc = false;
            rp_log_write("video", "videodec2: Framebuffer %s %zu x%d",
                         tries[i].name, stride, kFbCount);
            break;
        }
        rp_log_write("video", "videodec2: FB Map2 %s -> 0x%08x",
                     tries[i].name, (unsigned)map_rc);
    }

    if (!fb_mem)
    {
        rc = sceKernelMapDirectMemory((void **)&fb_mem, total, kProtRw, 0,
                                      fb_off, align);
        if (rc < 0)
        {
            sceKernelReleaseDirectMemory(fb_off, total);
            fb_off = 0;
            fb_size = 0;
            snprintf(error, error_size, "Framebuffer-Mapping: 0x%08x", (unsigned)rc);
            destroy();
            return false;
        }
        fb_cpu = nullptr;
        fb_alias = false;
        fb_wc = true;
        rp_log_write("video", "videodec2: Framebuffer WC_GARLIC %zu x%d",
                     stride, kFbCount);
    }

    for (int i = 0; i < kAuCount; i++)
    {
        if (!alloc_dmem(kAuInitial, kMemOnion, (void **)&au_mem[i],
                        &au_off[i], &au_cap[i]))
        {
            snprintf(error, error_size, "Access-Unit-Speicher fehlt");
            destroy();
            return false;
        }
    }
    au_index = 0;

    if (!start_workers())
    {
        snprintf(error, error_size, "Konvertierungs-Threads fehlen");
        destroy();
        return false;
    }

    rc = g_api.CreateDecoder(&config, &memory, &decoder);
    if (rc < 0)
    {
        snprintf(error, error_size, "CreateDecoder: 0x%08x", (unsigned)rc);
        destroy();
        return false;
    }

    rp_log_write("video",
                 "videodec2: %s bereit %dx%d (coded %dx%d) dpb=%d depth=%d "
                 "fb=%zu x%d %s workers=%d",
                 hevc ? "HEVC" : "H.264",
                 kMaxFrameWidth, kMaxFrameHeight, config.maxFrameWidth,
                 config.maxFrameHeight, config.maxDpbFrameCount, kPipelineDepth,
                 fb_stride, fb_count, fb_alias ? "cacheable" : "WC_GARLIC",
                 worker_count);
    return true;
}

void RpHwH264Decoder::Impl::destroy()
{
    if (decoder && g_api.DeleteDecoder)
        g_api.DeleteDecoder(decoder);
    decoder = nullptr;

    stop_workers();

    for (int i = 0; i < kAuCount; i++)
        free_dmem((void **)&au_mem[i], &au_off[i], &au_cap[i]);

    if (fb_mem && fb_size)
    {
        sceKernelMunmap(fb_mem, fb_size);
        sceKernelReleaseDirectMemory(fb_off, fb_size);
    }
    fb_mem = nullptr;
    fb_cpu = nullptr;
    fb_off = 0;
    fb_size = 0;
    fb_stride = 0;
    fb_count = 0;
    fb_index = 0;
    fb_alias = false;
    fb_wc = true;

    free_dmem(&cpu_mem, &cpu_off, &cpu_size);
    free_dmem(&gpu_mem, &gpu_off, &gpu_size);
    free_dmem(&cpugpu_mem, &cpugpu_off, &cpugpu_size);

    free(wc_scratch);
    wc_scratch = nullptr;
    wc_scratch_size = 0;

    free(x_lut);
    x_lut = nullptr;
    x_lut_src_w = 0;

    if (api_acquired)
    {
        release_api();
        api_acquired = false;
    }
}

bool RpHwH264Decoder::Impl::start_workers()
{
    worker_count = 0;
    workers_stop = false;
    job_seq = 0;
    job_done = 0;
    for (int i = 0; i < kConvertWorkers; i++)
    {
        if (pthread_create(&workers[i], nullptr, worker_entry, this) != 0)
        {
            rp_log_write("video", "videodec2: Konvertierungs-Thread %d fehlt", i);
            break;
        }
        worker_count++;
    }
    return true;
}

void RpHwH264Decoder::Impl::stop_workers()
{
    if (worker_count <= 0)
        return;
    pthread_mutex_lock(&job_mutex);
    workers_stop = true;
    pthread_cond_broadcast(&job_cv);
    pthread_mutex_unlock(&job_mutex);
    for (int i = 0; i < worker_count; i++)
        pthread_join(workers[i], nullptr);
    worker_count = 0;
    workers_stop = false;
}

void RpHwH264Decoder::Impl::build_lut(int src_w)
{
    if (!x_lut)
    {
        x_lut = (int *)malloc(sizeof(int) * kOutWidth);
        if (!x_lut)
            return;
        x_lut_src_w = 0;
    }
    if (src_w == x_lut_src_w)
        return;
    for (int x = 0; x < kOutWidth; x++)
    {
        int sx = (int)(((int64_t)x * src_w) / kOutWidth);
        if (sx >= src_w)
            sx = src_w - 1;
        if (sx < 0)
            sx = 0;
        x_lut[x] = sx;
    }
    x_lut_src_w = src_w;
}

void RpHwH264Decoder::Impl::convert(uint8_t *dst, const uint8_t *src,
                                    int pitch, int coded_h,
                                    int disp_w, int disp_h)
{
    const uint8_t *y = src;
    const uint8_t *uv = src + (size_t)pitch * (size_t)coded_h;
    bool wc = fb_wc;
    bool scaled = disp_w != kOutWidth || disp_h != kOutHeight;

    if (wc && scaled)
    {
        size_t need = (size_t)pitch * (size_t)coded_h * 3u / 2u;
        if (!wc_scratch || wc_scratch_size < need)
        {
            free(wc_scratch);
            wc_scratch = (uint8_t *)malloc(need);
            wc_scratch_size = wc_scratch ? need : 0;
        }
        if (wc_scratch)
        {
            wc_bounce_copy(wc_scratch, src, need);
            y = wc_scratch;
            uv = wc_scratch + (size_t)pitch * (size_t)coded_h;
            wc = false;
        }
    }

    const int *lut = nullptr;
    if (scaled)
    {
        build_lut(disp_w);
        lut = x_lut;
    }

    pthread_mutex_lock(&job_mutex);
    job.dst = dst;
    job.dst_pitch = kOutWidth * 4;
    job.dst_w = kOutWidth;
    job.dst_h = kOutHeight;
    job.y = y;
    job.uv = uv;
    job.pitch_y = pitch;
    job.pitch_uv = pitch;
    job.src_w = disp_w;
    job.src_h = disp_h;
    job.x_lut = lut;
    job.wc = wc;
    next_band.store(0, std::memory_order_relaxed);
    job_done = 0;
    job_seq++;
    pthread_cond_broadcast(&job_cv);
    pthread_mutex_unlock(&job_mutex);

    run_bands(this);

    pthread_mutex_lock(&job_mutex);
    while (job_done < worker_count)
        pthread_cond_wait(&job_cv, &job_mutex);
    pthread_mutex_unlock(&job_mutex);
}

void *RpHwH264Decoder::Impl::worker_entry(void *arg)
{
    Impl *im = (Impl *)arg;
    int seen = 0;
    for (;;)
    {
        pthread_mutex_lock(&im->job_mutex);
        while (im->job_seq == seen && !im->workers_stop)
            pthread_cond_wait(&im->job_cv, &im->job_mutex);
        if (im->workers_stop)
        {
            pthread_mutex_unlock(&im->job_mutex);
            break;
        }
        seen = im->job_seq;
        pthread_mutex_unlock(&im->job_mutex);

        run_bands(im);

        pthread_mutex_lock(&im->job_mutex);
        im->job_done++;
        if (im->job_done >= im->worker_count)
            pthread_cond_broadcast(&im->job_cv);
        pthread_mutex_unlock(&im->job_mutex);
    }
    return nullptr;
}

void RpHwH264Decoder::Impl::run_bands(Impl *im)
{
    const ConvertJob &j = im->job;
    int bands = (j.dst_h + kBandRows - 1) / kBandRows;
    for (;;)
    {
        int band = im->next_band.fetch_add(1, std::memory_order_relaxed);
        if (band >= bands)
            break;
        int row0 = band * kBandRows;
        int row1 = row0 + kBandRows;
        if (row1 > j.dst_h)
            row1 = j.dst_h;
        if (j.x_lut)
            nv12_to_bgra_scaled_rows(j.dst, j.dst_pitch, j.dst_w, row0, row1,
                                     j.dst_h, j.y, j.uv, j.pitch_y, j.pitch_uv,
                                     j.src_h, j.x_lut);
        else if (j.wc)
            nv12_to_bgra_rows_wc(j.dst, j.dst_pitch, j.dst_w, row0, row1,
                                 j.y, j.uv, j.pitch_y, j.pitch_uv);
        else
            nv12_to_bgra_rows(j.dst, j.dst_pitch, j.dst_w, row0, row1,
                              j.y, j.uv, j.pitch_y, j.pitch_uv);
    }
    _mm_sfence();
}

int RpHwH264Decoder::Impl::decode(const uint8_t *data, size_t size,
                                  uint8_t *destination)
{
    if (!decoder || !data || size == 0 || !destination)
        return -1;
    if (size > 8u * 1024u * 1024u)
        return -1;

    /* Streng rotieren: bei depth>1 darf der Vdec-Worker die vorherigen AUs
     * noch lesen. Mit vier Slots ist der Slot, der jetzt vergroessert wird,
     * drei Aufrufe alt und damit sicher frei. */
    size_t need = size + 128;
    int slot = (au_index + 1) % kAuCount;
    if (au_cap[slot] < need)
    {
        size_t grow = need + need / 2;
        if (!alloc_dmem(grow, kMemOnion, (void **)&au_mem[slot],
                        &au_off[slot], &au_cap[slot]))
        {
            rp_log_write("video", "videodec2: AU-Speicher (%zu Byte) fehlt", grow);
            return -1;
        }
    }
    au_index = slot;
    memcpy(au_mem[slot], data, size);

    Videodec2InputData input;
    memset(&input, 0, sizeof(input));
    input.thisSize = sizeof(input);
    input.auData = au_mem[slot];
    input.auSize = size;
    input.ptsData = pts + 16683; /* ~60 Hz, nur monoton noetig */
    input.dtsData = input.ptsData;
    pts = input.ptsData;

    Videodec2FrameBuffer framebuffer;
    memset(&framebuffer, 0, sizeof(framebuffer));
    framebuffer.thisSize = sizeof(framebuffer);
    framebuffer.frameBuffer = fb_mem + (size_t)fb_index * fb_stride;
    framebuffer.frameBufferSize = fb_stride;
    fb_index = (fb_index + 1) % (fb_count > 0 ? fb_count : 1);

    Videodec2OutputInfo output;
    memset(&output, 0, sizeof(output));
    output.thisSize = sizeof(output);

    int rc = g_api.Decode(decoder, &input, &framebuffer, &output);
    if (rc < 0)
    {
        err_streak++;
        if (err_streak == 1)
            rp_log_write("video", "videodec2: Decode -> 0x%08x (AU %zu Byte)",
                         (unsigned)rc, size);
        if (err_streak >= 30 && g_api.Reset)
        {
            g_api.Reset(decoder);
            err_streak = 0;
            rp_log_write("video", "videodec2: Reset nach Decode-Fehlern");
        }
        return -1;
    }

    if (!output.isValid || !output.frameBuffer)
    {
        if (output.isErrorFrame)
        {
            err_streak++;
            if (err_streak >= 30 && g_api.Reset)
            {
                g_api.Reset(decoder);
                err_streak = 0;
                rp_log_write("video", "videodec2: Reset nach Fehlerbildern");
                return -1;
            }
        }
        return 0;
    }
    err_streak = 0;

    sceGnmFlushGarlic();

    const uint8_t *src = (const uint8_t *)output.frameBuffer;
    if (fb_alias && fb_cpu && fb_mem)
    {
        ptrdiff_t offset = src - fb_mem;
        if (offset >= 0 && (size_t)offset < fb_size)
            src = fb_cpu + offset;
        else
            src = fb_cpu;
    }

    int pitch = output.framePitchInBytes ? (int)output.framePitchInBytes
                                         : (int)output.framePitch;
    if (pitch <= 0)
        pitch = kMaxFrameWidth;
    int coded_w = output.frameWidth ? (int)output.frameWidth : kMaxFrameWidth;
    int coded_h = output.frameHeight ? (int)output.frameHeight : kMaxFrameHeight;
    int disp_w = coded_w > kMaxFrameWidth ? kMaxFrameWidth : coded_w;
    int disp_h = display_height(coded_w, coded_h);

    if (fb_alias)
    {
        size_t bytes = (size_t)pitch * (size_t)coded_h * 3u / 2u;
        if (bytes > fb_stride)
            bytes = fb_stride;
        invalidate_cache(src, bytes);
    }

    convert(destination, src, pitch, coded_h, disp_w, disp_h);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Oeffentliche Schnittstelle                                          */
/* ------------------------------------------------------------------ */

RpHwH264Decoder::RpHwH264Decoder()
    : impl(new Impl())
{
}

RpHwH264Decoder::~RpHwH264Decoder()
{
    delete impl;
    impl = nullptr;
}

bool RpHwH264Decoder::start(char *error, size_t error_size)
{
    return start(false, error, error_size);
}

bool RpHwH264Decoder::start(bool hevc, char *error, size_t error_size)
{
    if (!impl)
        impl = new Impl();
    return impl->create(hevc, error, error_size);
}

void RpHwH264Decoder::stop()
{
    if (impl)
        impl->destroy();
}

bool RpHwH264Decoder::running() const
{
    return impl && impl->decoder != nullptr;
}

int RpHwH264Decoder::decode(const uint8_t *data, size_t size,
                            uint8_t *destination)
{
    if (!impl)
        return -1;
    return impl->decode(data, size, destination);
}

/* ------------------------------------------------------------------ */
/* HEVC-Verfuegbarkeit                                                 */
/* ------------------------------------------------------------------ */

namespace
{

bool probe_hevc_decoder()
{
    if (!acquire_api())
        return false;

    Videodec2DecoderConfigInfo config;
    Videodec2HevcExtraConfigInfo extra;
    fill_decoder_config(&config, g_api.queue, kMaxFrameWidth, kMaxFrameHeight,
                        true, &extra);

    Videodec2DecoderMemoryInfo memory;
    memset(&memory, 0, sizeof(memory));
    memory.thisSize = sizeof(memory);
    int rc = g_api.QueryDecoderMemoryInfo(&config, &memory);
    if (rc < 0)
    {
        rp_log_write("video", "videodec2: HEVC QueryDecoderMemoryInfo -> 0x%08x",
                     (unsigned)rc);
        release_api();
        return false;
    }

    void *cpu_mem = nullptr, *gpu_mem = nullptr, *cpugpu_mem = nullptr;
    off_t cpu_off = 0, gpu_off = 0, cpugpu_off = 0;
    size_t cpu_size = 0, gpu_size = 0, cpugpu_size = 0;
    bool allocated = true;
    if (memory.cpuMemorySize)
        allocated = allocated && alloc_dmem((size_t)memory.cpuMemorySize, kMemOnion,
                                            &cpu_mem, &cpu_off, &cpu_size);
    if (allocated && memory.gpuMemorySize)
        allocated = alloc_dmem((size_t)memory.gpuMemorySize, kMemGarlic,
                               &gpu_mem, &gpu_off, &gpu_size);
    if (allocated && memory.cpuGpuMemorySize)
        allocated = alloc_dmem((size_t)memory.cpuGpuMemorySize, kMemOnion,
                               &cpugpu_mem, &cpugpu_off, &cpugpu_size);

    bool supported = false;
    if (allocated)
    {
        memory.cpuMemory = cpu_mem;
        memory.gpuMemory = gpu_mem;
        memory.cpuGpuMemory = cpugpu_mem;
        Videodec2Decoder decoder = nullptr;
        rc = g_api.CreateDecoder(&config, &memory, &decoder);
        if (rc >= 0 && decoder)
        {
            supported = true;
            g_api.DeleteDecoder(decoder);
        }
        else
        {
            rp_log_write("video", "videodec2: HEVC CreateDecoder -> 0x%08x",
                         (unsigned)rc);
        }
    }
    else
    {
        rp_log_write("video", "videodec2: HEVC-Probe ohne Speicher");
    }

    free_dmem(&cpu_mem, &cpu_off, &cpu_size);
    free_dmem(&gpu_mem, &gpu_off, &gpu_size);
    free_dmem(&cpugpu_mem, &cpugpu_off, &cpugpu_size);
    release_api();
    return supported;
}

} // namespace

bool rp_hw_hevc_supported()
{
    static std::atomic<int> cached(0);
    int value = cached.load();
    if (value != 0)
        return value > 0;

    bool supported = probe_hevc_decoder();
    cached.store(supported ? 1 : -1);
    return supported;
}
