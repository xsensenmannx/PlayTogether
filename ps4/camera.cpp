/*
 * PS4-Kamera (libSceCamera) fuer den QR-Import.
 *
 * Die Bibliothek wird dynamisch geladen und nur fuer die Dauer des
 * QR-Bildschirms geoeffnet. Es wird das YUV422-Bild in 1280x800 bei
 * 60 Bildern/s angefordert; die Vorschau und der QR-Decoder lesen nur
 * die Y-Ebene, damit weder Farbkonvertierung noch Kopieren des ganzen
 * Frames noetig sind.
 */

#include "camera.h"

#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/libkernel.h>

namespace
{

constexpr uint32_t kCameraWidth = 1280;
constexpr uint32_t kCameraHeight = 800;
constexpr uint32_t kSystemUserId = 0x10000000u;

enum CameraResolution
{
    CAMERA_RESOLUTION_1280X800 = 0
};

enum CameraFramerate
{
    CAMERA_FRAMERATE_60 = 60
};

enum CameraBaseFormat
{
    CAMERA_FORMAT_YUV422 = 0
};

enum CameraScaleFormat
{
    CAMERA_SCALE_FORMAT_Y8 = 4
};

enum CameraConfigType
{
    CAMERA_CONFIG_TYPE1 = 1
};

struct CameraOpenParameter
{
    uint32_t sizeThis;
    uint32_t reserved1;
    uint32_t reserved2;
    uint32_t reserved3;
};

struct CameraFormat
{
    uint32_t formatLevel0;
    uint32_t formatLevel1;
    uint32_t formatLevel2;
    uint32_t formatLevel3;
};

struct CameraConfigExtension
{
    CameraFormat format;
    uint32_t resolution;
    uint32_t framerate;
    uint32_t width;
    uint32_t height;
    uint32_t reserved1;
    void *pBaseOption;
};

struct CameraConfig
{
    uint32_t sizeThis;
    uint32_t configType;
    CameraConfigExtension configExtension[2];
};

struct CameraStartParameter
{
    uint32_t sizeThis;
    uint32_t formatLevel[2];
    void *pStartOption;
};

struct CameraFramePosition
{
    uint32_t x;
    uint32_t y;
    uint32_t xSize;
    uint32_t ySize;
};

struct CameraExposureGain
{
    uint32_t exposureControl;
    uint32_t exposure;
    uint32_t gain;
    uint32_t mode;
};

struct CameraWhiteBalance
{
    uint32_t whiteBalanceControl;
    uint32_t gainRed;
    uint32_t gainBlue;
    uint32_t gainGreen;
};

struct CameraGamma
{
    uint32_t gammaControl;
    uint32_t value;
    uint8_t reserved[16];
};

struct CameraMeta
{
    uint32_t metaMode;
    uint32_t format[2][4];
    uint64_t frame[2];
    uint64_t timestamp[2];
    uint32_t deviceTimestamp[2];
    CameraExposureGain exposureGain[2];
    CameraWhiteBalance whiteBalance[2];
    CameraGamma gamma[2];
    uint32_t luminance[2];
    float accelerationX;
    float accelerationY;
    float accelerationZ;
    uint64_t vcounter;
    uint32_t reserved[14];
};

struct CameraFrameData
{
    uint32_t sizeThis;
    uint32_t readMode;
    CameraFramePosition framePosition[2][4];
    void *pFramePointerList[2][4];
    uint32_t frameSize[2][4];
    uint32_t status[2];
    CameraMeta meta;
    void *pFramePointerListGarlic[2][4];
};

static_assert(sizeof(CameraFrameData) == 584, "OrbisCameraFrameData muss 584 Byte sein");

typedef int (*CameraIsAttachedFn)(int index);
typedef int (*CameraOpenFn)(uint32_t user_id, int type, int index,
                            CameraOpenParameter *parameter);
typedef int (*CameraSetConfigFn)(int handle, CameraConfig *config);
typedef int (*CameraStartFn)(int handle, CameraStartParameter *parameter);
typedef int (*CameraStopFn)(int handle);
typedef int (*CameraCloseFn)(int handle);
typedef int (*CameraGetFrameDataFn)(int handle, CameraFrameData *frame);

struct CameraApi
{
    bool loaded;
    int module;
    int handle;
    CameraIsAttachedFn is_attached;
    CameraOpenFn open;
    CameraSetConfigFn set_config;
    CameraStartFn start;
    CameraStopFn stop;
    CameraCloseFn close;
    CameraGetFrameDataFn get_frame;
};

CameraApi g_api = {};

bool resolve(int module, const char *name, void **out)
{
    int rc = sceKernelDlsym(module, name, out);
    if (rc != 0 || !*out)
    {
        rp_log_write("camera", "Dlsym %s -> 0x%08x", name, (unsigned)rc);
        return false;
    }
    return true;
}

bool load_api(char *error, size_t error_size)
{
    if (g_api.loaded)
        return true;

    memset(&g_api, 0, sizeof(g_api));
    g_api.module = -1;
    g_api.handle = -1;

    int module = (int)sceKernelLoadStartModule("/system/common/lib/libSceCamera.sprx",
                                               0, nullptr, 0, nullptr, nullptr);
    if (module < 0)
        module = (int)sceKernelLoadStartModule("libSceCamera.sprx",
                                               0, nullptr, 0, nullptr, nullptr);
    if (module < 0)
    {
        snprintf(error, error_size, "libSceCamera nicht verfuegbar (0x%08x).",
                 (unsigned)module);
        return false;
    }

    if (!resolve(module, "sceCameraOpen", (void **)&g_api.open) ||
        !resolve(module, "sceCameraSetConfig", (void **)&g_api.set_config) ||
        !resolve(module, "sceCameraStart", (void **)&g_api.start) ||
        !resolve(module, "sceCameraStop", (void **)&g_api.stop) ||
        !resolve(module, "sceCameraClose", (void **)&g_api.close) ||
        !resolve(module, "sceCameraGetFrameData", (void **)&g_api.get_frame))
    {
        snprintf(error, error_size, "libSceCamera meldet unbekannte Symbole.");
        return false;
    }

    /* Optional: fehlt die Abfrage, wird das Oeffnen trotzdem versucht. */
    resolve(module, "sceCameraIsAttached", (void **)&g_api.is_attached);

    g_api.module = module;
    g_api.loaded = true;
    rp_log_write("camera", "libSceCamera geladen");
    return true;
}

} // namespace

bool rp_camera_open(uint32_t user_id, char *error, size_t error_size)
{
    rp_camera_close();
    if (!load_api(error, error_size))
        return false;

    if (g_api.is_attached && g_api.is_attached(0) != 1)
    {
        snprintf(error, error_size, "Keine PS4-Kamera angeschlossen.");
        return false;
    }

    CameraOpenParameter open_parameter;
    memset(&open_parameter, 0, sizeof(open_parameter));
    open_parameter.sizeThis = sizeof(open_parameter);

    int handle = g_api.open(user_id, 0, 0, &open_parameter);
    if (handle <= 0 && user_id != kSystemUserId)
        handle = g_api.open(kSystemUserId, 0, 0, &open_parameter);
    if (handle <= 0)
    {
        snprintf(error, error_size, "Kamera laesst sich nicht oeffnen (0x%08x).",
                 (unsigned)handle);
        return false;
    }
    g_api.handle = handle;

    CameraConfig config;
    memset(&config, 0, sizeof(config));
    config.sizeThis = sizeof(config);
    config.configType = CAMERA_CONFIG_TYPE1;
    for (int index = 0; index < 2; index++)
    {
        CameraConfigExtension &extension = config.configExtension[index];
        extension.format.formatLevel0 = CAMERA_FORMAT_YUV422;
        extension.format.formatLevel1 = CAMERA_SCALE_FORMAT_Y8;
        extension.format.formatLevel2 = CAMERA_SCALE_FORMAT_Y8;
        extension.format.formatLevel3 = CAMERA_SCALE_FORMAT_Y8;
        extension.resolution = CAMERA_RESOLUTION_1280X800;
        extension.framerate = CAMERA_FRAMERATE_60;
        extension.width = kCameraWidth;
        extension.height = kCameraHeight;
    }
    int rc = g_api.set_config(handle, &config);
    if (rc < 0)
        rp_log_write("camera", "SetConfig -> 0x%08x (versuche Start trotzdem)",
                     (unsigned)rc);

    CameraStartParameter start_parameter;
    memset(&start_parameter, 0, sizeof(start_parameter));
    start_parameter.sizeThis = sizeof(start_parameter);
    start_parameter.formatLevel[0] = 0;
    start_parameter.formatLevel[1] = 1;
    rc = g_api.start(handle, &start_parameter);
    if (rc < 0)
    {
        snprintf(error, error_size, "Kamera startet nicht (0x%08x).", (unsigned)rc);
        g_api.close(handle);
        g_api.handle = -1;
        return false;
    }

    rp_log_write("camera", "Kamera bereit: %ux%u YUV422", kCameraWidth, kCameraHeight);
    return true;
}

bool rp_camera_update(RpCameraView *view, char *error, size_t error_size)
{
    if (!view)
        return false;
    view->yuy2 = nullptr;
    view->width = 0;
    view->height = 0;
    if (!g_api.loaded || g_api.handle <= 0)
    {
        snprintf(error, error_size, "Kamera ist nicht geoeffnet.");
        return false;
    }

    CameraFrameData frame;
    memset(&frame, 0, sizeof(frame));
    frame.sizeThis = sizeof(frame);
    int rc = g_api.get_frame(g_api.handle, &frame);
    if (rc < 0)
    {
        snprintf(error, error_size, "Kamerabild: 0x%08x", (unsigned)rc);
        return false;
    }
    if (frame.status[0] != 1 || !frame.pFramePointerList[0][0])
    {
        snprintf(error, error_size, "Kamera liefert noch kein Bild.");
        return false;
    }

    int width = kCameraWidth;
    int height = kCameraHeight;
    if (frame.framePosition[0][0].xSize >= 160 &&
        frame.framePosition[0][0].ySize >= 100)
    {
        width = (int)frame.framePosition[0][0].xSize;
        height = (int)frame.framePosition[0][0].ySize;
    }
    view->yuy2 = (const uint8_t *)frame.pFramePointerList[0][0];
    view->width = width;
    view->height = height;
    return true;
}

void rp_camera_close()
{
    if (!g_api.loaded)
        return;
    if (g_api.handle > 0)
    {
        if (g_api.stop)
            g_api.stop(g_api.handle);
        if (g_api.close)
            g_api.close(g_api.handle);
        g_api.handle = -1;
    }
}

bool rp_camera_active()
{
    return g_api.loaded && g_api.handle > 0;
}
