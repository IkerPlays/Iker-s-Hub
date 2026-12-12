/* QR scanning with the outer camera. */
#include "app.h"
#include "core/util.h"
#include "i18n.h"
#include "ui.h"

#include <quirc.h>

#define CAM_W 400
#define CAM_H 240
#define CAM_BYTES (CAM_W * CAM_H * 2)

/* Copies the RGB565 frame into a GPU texture, which is stored in 8x8 tiles. */
static void upload(C3D_Tex *tex, const u16 *frame)
{
    u16 *out = tex->data;
    for (u32 y = 0; y < CAM_H; y++) {
        u32 my = ((y & 1) << 1) | ((y & 2) << 2) | ((y & 4) << 3);
        for (u32 x = 0; x < CAM_W; x++) {
            u32 mx = (x & 1) | ((x & 2) << 1) | ((x & 4) << 2);
            out[(((y >> 3) * (512 >> 3) + (x >> 3)) << 6) + mx + my] = frame[y * CAM_W + x];
        }
    }
    C3D_TexFlush(tex);
}

static bool decode(struct quirc *q, const u16 *frame, char *url, size_t size)
{
    static struct quirc_code code;
    static struct quirc_data data;
    int w, h;
    uint8_t *gray = quirc_begin(q, &w, &h);
    for (int i = 0; i < w * h; i++) {
        u16 p = frame[i];
        unsigned r = (p >> 11) << 3, g = ((p >> 5) & 0x3F) << 2, b = (p & 0x1F) << 3;
        gray[i] = (uint8_t)((r * 77 + g * 150 + b * 29) >> 8);
    }
    quirc_end(q);
    int count = quirc_count(q);
    for (int i = 0; i < count; i++) {
        quirc_extract(q, i, &code);
        quirc_decode_error_t error = quirc_decode(&code, &data);
        if (error == QUIRC_ERROR_DATA_ECC) {
            quirc_flip(&code);
            error = quirc_decode(&code, &data);
        }
        if (error || data.payload_len <= 0 || (size_t)data.payload_len >= size) continue;
        memcpy(url, data.payload, data.payload_len);
        url[data.payload_len] = 0;
        url[strcspn(url, "\r\n")] = 0;
        if (url_is_http(url)) return true;
    }
    return false;
}

static bool scan(char *url, size_t size)
{
    u16 *buffer = linearAlloc(CAM_BYTES), *frame = malloc(CAM_BYTES);
    struct quirc *q = quirc_new();
    C3D_Tex tex;
    Tex3DS_SubTexture sub = { CAM_W, CAM_H, 0.0f, 1.0f, CAM_W / 512.0f, 1.0f - CAM_H / 256.0f };
    bool texReady = false, camera = false, found = false;
    Handle events[2] = { 0, 0 }; /* 0 = buffer error, 1 = frame received */
    u32 unit = 0;

    if (!buffer || !frame || !q || quirc_resize(q, CAM_W, CAM_H) < 0) goto out;
    if (!(texReady = C3D_TexInit(&tex, 512, 256, GPU_RGB565))) goto out;
    memset(tex.data, 0, tex.size);
    C3D_TexSetFilter(&tex, GPU_LINEAR, GPU_LINEAR);

    if (R_FAILED(camInit())) {
        ui_error("cam:u");
        goto out;
    }
    camera = true;
    CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A);
    CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A);
    CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_30);
    CAMU_SetNoiseFilter(SELECT_OUT1, true);
    CAMU_SetAutoExposure(SELECT_OUT1, true);
    CAMU_SetAutoWhiteBalance(SELECT_OUT1, true);
    CAMU_SetTrimming(PORT_CAM1, false);
    CAMU_GetMaxBytes(&unit, CAM_W, CAM_H);
    CAMU_SetTransferBytes(PORT_CAM1, unit, CAM_W, CAM_H);
    CAMU_Activate(SELECT_OUT1);
    CAMU_GetBufferErrorInterruptEvent(&events[0], PORT_CAM1);
    CAMU_ClearBuffer(PORT_CAM1);

    bool capturing = false;
    int frames = 0;
    while (!g_quit && !found) {
        if (!events[1]) CAMU_SetReceiving(&events[1], buffer, PORT_CAM1, CAM_BYTES, (s16)unit);
        if (!capturing) {
            CAMU_StartCapture(PORT_CAM1);
            capturing = true;
        }
        s32 index = -1;
        Result result = svcWaitSynchronizationN(&index, events, 2, false, 100000000LL);
        if (result == 0 && index == 0) { /* lost the stream: start again */
            svcCloseHandle(events[1]);
            events[1] = 0;
            capturing = false;
            CAMU_ClearBuffer(PORT_CAM1);
        } else if (result == 0 && index == 1) {
            svcCloseHandle(events[1]);
            events[1] = 0;
            GSPGPU_InvalidateDataCache(buffer, CAM_BYTES);
            memcpy(frame, buffer, CAM_BYTES);
            upload(&tex, frame);
            if (++frames % 3 == 0) found = decode(q, frame, url, size);
        }

        ui_begin();
        ui_top_plain();
        C2D_Image image = { &tex, &sub };
        C2D_DrawImageAt(image, 0, 0, 0.5f, NULL, 1.0f, 1.0f);
        ui_bottom();
        ui_panel(24, 40, 272, 140);
        ui_icon(ICON_QR, 160, 90, 56, COL_BLUE);
        ui_text_center(160, 134, 0.5f, COL_TEXT, tr(STR_QR_HINT));
        ui_tabs(tr(STR_BACK), NULL);
        ui_end();
        hidScanInput();
        u32 down = hidKeysDown();
        if ((down & KEY_B) || ui_tab_touched(down) == 1) break;
    }
    CAMU_StopCapture(PORT_CAM1);
    CAMU_Activate(SELECT_NONE);
    /* a frame without the preview, so the GPU is done with the texture */
    ui_status("QR", "");
    ui_status("QR", "");

out:
    if (events[0]) svcCloseHandle(events[0]);
    if (events[1]) svcCloseHandle(events[1]);
    if (camera) camExit();
    if (texReady) C3D_TexDelete(&tex);
    if (q) quirc_destroy(q);
    linearFree(buffer);
    free(frame);
    return found;
}

void screen_qr(void)
{
    char url[URL_LEN];
    if (scan(url, sizeof(url))) fetch_and_handle(url, true);
}
