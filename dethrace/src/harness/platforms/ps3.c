#include <rsxkit/rsxkit.h>
#include <rsxkit/text.h>
#include "harness/hooks.h"
#include "harness/config.h"
#include "globvars.h"

#include <rsx/rsx.h>
#include <rsx/gcm_sys.h>
#include <rsx/mm.h>
#include <sysutil/video.h>
#include <io/pad.h>
#include <sys/systime.h>

/* PS3 UDP diagnostics (based on the working Xash3D implementation). */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#include <net/net.h>
#include <sysmodule/sysmodule.h>
#pragma GCC diagnostic pop
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdarg.h>

#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <stdint.h>

#define PS3_SCREEN_WIDTH  1280
#define PS3_SCREEN_HEIGHT 720
#define PS3_BUFFER_COUNT  2
#define PS3_IO_SIZE       (32 * 1024 * 1024)
#define PS3_CMD_SIZE      (0x100000)

#ifdef DETHRACE_PS3_DIAGNOSTICS
#ifndef PS3_DEBUG_LOG_IP
#define PS3_DEBUG_LOG_IP "127.0.0.1"
#endif
#define PS3_DEBUG_LOG_PORT 18194

static int ps3_log_socket = -1;
static struct sockaddr_in ps3_log_addr;

void PS3_UDP_Log(const char* fmt, ...)
{
    static char buffer[1024];
    va_list ap;

    if (ps3_log_socket < 0) return;

    va_start(ap, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);

    sendto(ps3_log_socket, buffer, strlen(buffer), 0,
        (struct sockaddr*)&ps3_log_addr, sizeof(ps3_log_addr));
}

void PS3_UDP_Init(void)
{
    if (ps3_log_socket >= 0) return;
    int module_ret = sysModuleLoad(SYSMODULE_NET);
    int net_ret = netInitialize();

    ps3_log_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (ps3_log_socket < 0) return;

    memset(&ps3_log_addr, 0, sizeof(ps3_log_addr));
    ps3_log_addr.sin_family = AF_INET;
    ps3_log_addr.sin_port = htons(PS3_DEBUG_LOG_PORT);
    ps3_log_addr.sin_addr.s_addr = inet_addr(PS3_DEBUG_LOG_IP);
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("Dethrace: UDP logger online\n");
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("Dethrace: sysModuleLoad=%d netInitialize=%d\n", module_ret, net_ret);
#endif
}

#else
void PS3_UDP_Log(const char* fmt, ...) { (void)fmt; }
void PS3_UDP_Init(void) {}
#endif

#define PS3_SCALE_MAX_WIDTH 640
#define PS3_SCALE_MAX_HEIGHT 480

static rsxkit_fb* ps3_fb = NULL;
static uint32_t* ps3_pixels = NULL;
static uint32_t ps3_palette[256];
static int ps3_initialized = 0;

static const rsxkit_view ps3_view = {
    .scale = RSXKIT_SCALE_FIT,
    .filter = RSXKIT_FILTER_NEAREST,
    .aspect = 0.0f
};

static padData ps3_pad_data;
static int ps3_pad_initialized = 0;
static int ps3_pad_connected = 0;
static br_uint_32 ps3_key_state[8];
static void (*ps3_key_handler)(void);

static void PS3_SetKey(int code, int pressed)
{
    br_uint_32 mask = 1u << (code & 31);
    br_uint_32* word = &ps3_key_state[code >> 5];

    if (pressed)
        *word |= mask;
    else
        *word &= ~mask;
}

static void PS3_UpdateController(void)
{
    padInfo info;
    padData new_data;
    br_uint_32 old_keys[8];
    int changed = 0;
    int i;

    if (!ps3_pad_initialized)
        return;

    memcpy(old_keys, ps3_key_state, sizeof(old_keys));

    memset(&info, 0, sizeof(info));
    if (ioPadGetInfo(&info) != 0 || info.connected == 0) {
        ps3_pad_connected = 0;
        memset(&ps3_pad_data, 0, sizeof(ps3_pad_data));
    } else {
        if (!ps3_pad_connected) {
            int result = ioPadSetPressMode(0, PAD_PRESS_MODE_ON);
#ifdef DETHRACE_PS3_DIAGNOSTICS
            PS3_UDP_Log("PAD: pressure mode result=%d\n", result);
#endif
        }
        ps3_pad_connected = 1;
        memset(&new_data, 0, sizeof(new_data));

        if (ioPadGetData(0, &new_data) == 0 && new_data.len > 0)
            memcpy(&ps3_pad_data, &new_data, sizeof(ps3_pad_data));
    }

    memset(ps3_key_state, 0, sizeof(ps3_key_state));

    if (ps3_pad_connected) {
        if (gProgram_state.racing && !gInterface_within_race_mode && !gAction_replay_mode) {
            PS3_SetKey(0x39, ps3_pad_data.BTN_CROSS);
            PS3_SetKey(0x2C, ps3_pad_data.BTN_SQUARE);
            PS3_SetKey(0xD2, ps3_pad_data.BTN_TRIANGLE);
            PS3_SetKey(0x2E, ps3_pad_data.BTN_CIRCLE);
            PS3_SetKey(0x0E, ps3_pad_data.BTN_L1);
            PS3_SetKey(0x1C, ps3_pad_data.BTN_R1);
            PS3_SetKey(0x0F, ps3_pad_data.BTN_SELECT);
            PS3_SetKey(0x01, ps3_pad_data.BTN_START);
            PS3_SetKey(0xD3, ps3_pad_data.BTN_UP);
            PS3_SetKey(0xCF, ps3_pad_data.BTN_LEFT);
            PS3_SetKey(0xD1, ps3_pad_data.BTN_RIGHT);
            PS3_SetKey(0x10, ps3_pad_data.ANA_R_H < 64);
            PS3_SetKey(0x12, ps3_pad_data.ANA_R_H > 192);
            PS3_SetKey(0x11, ps3_pad_data.ANA_R_V < 64 || ps3_pad_data.BTN_R3);
        } else {
        PS3_SetKey(0xCB, ps3_pad_data.BTN_LEFT);
        PS3_SetKey(0xD0, ps3_pad_data.BTN_DOWN);
        PS3_SetKey(0xCD, ps3_pad_data.BTN_RIGHT);
        PS3_SetKey(0xC8, ps3_pad_data.BTN_UP);
        PS3_SetKey(0x1C, ps3_pad_data.BTN_CROSS);
        PS3_SetKey(0x01, ps3_pad_data.BTN_CIRCLE);
        PS3_SetKey(0x2C, ps3_pad_data.BTN_L1);
        }
    }

    for (i = 0; i < 8; i++) {
        if (old_keys[i] != ps3_key_state[i]) {
            changed = 1;
            break;
        }
    }

    if (changed && ps3_key_handler != NULL)
        ps3_key_handler();
}

static void PS3_SetKeyHandler(void (*handler_func)(void))
{
    ps3_key_handler = handler_func;
}

static void PS3_GetKeyboardState(br_uint_32* buffer)
{
    PS3_UpdateController();
    memcpy(buffer, ps3_key_state, sizeof(ps3_key_state));
}

static int PS3_GetControllerAxes(int* steering, int* throttle, int* brake)
{
    int value;

    PS3_UpdateController();

    *steering = 0;
    *throttle = 0;
    *brake = 0;

    if (!ps3_pad_connected)
        return 0;

    value = (int)ps3_pad_data.ANA_L_H - 128;
    *steering = value * 65535 / (value < 0 ? 128 : 127);

    *throttle = (int)ps3_pad_data.PRE_R2 * 257;
    *brake = (int)ps3_pad_data.PRE_L2 * 257;

    return 1;
}


static br_uint_32 PS3_GetTicks(void)
{
    u64 sec = 0;
    u64 nsec = 0;

    sysGetCurrentTime(&sec, &nsec);
    return (br_uint_32)(sec * 1000ULL + nsec / 1000000ULL);
}

static void PS3_Sleep(br_uint_32 milliseconds)
{
    if (milliseconds != 0)
        sysUsleep(milliseconds * 1000);
}


static void PS3_PaletteChanged(br_colour entries[256])
{
    int i;

    for (i = 0; i < 256; i++) {
        ps3_palette[i] =
            0xff000000u |
            ((uint32_t)BR_RED(entries[i]) << 16) |
            ((uint32_t)BR_GRN(entries[i]) << 8) |
            (uint32_t)BR_BLU(entries[i]);
    }
}

#ifdef DETHRACE_PS3_DIAGNOSTICS
static uint32_t ps3_perf_start = 0;
static uint32_t ps3_perf_frames = 0;
static uint32_t ps3_perf_scale_ms = 0;
static uint32_t ps3_perf_wait_ms = 0;
static uint32_t ps3_perf_last_frame = 0;
static uint32_t ps3_perf_frame_ms = 0;
#endif



static void PS3_Swap(br_pixelmap* src)
{
    if (!ps3_initialized || !ps3_fb || !ps3_pixels ||
        !src || !src->pixels ||
        src->width == 0 || src->height == 0)
        return;

    if (src->width > PS3_SCALE_MAX_WIDTH ||
        src->height > PS3_SCALE_MAX_HEIGHT)
        return;

    PS3_UpdateController();

#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint32_t perf_begin = PS3_GetTicks();
#endif

    for (int y = 0; y < src->height; y++) {
        const uint8_t* row =
            (const uint8_t*)src->pixels +
            ((int)src->base_y + y) * src->row_bytes +
            (int)src->base_x;

        uint32_t* dst = ps3_pixels + y * src->width;

        for (int x = 0; x < src->width; x++)
            dst[x] = ps3_palette[row[x]];
    }

#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint32_t perf_scaled = PS3_GetTicks();
#endif

    int ret = rsxkit_fb_upload(
        ps3_fb,
        ps3_pixels,
        src->width,
        src->height,
        src->width * sizeof(uint32_t),
        RSXKIT_XRGB8888
    );

    if (ret != 0) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("RSXKit: upload FAILED (%d)\n", ret);
#endif
        return;
    }

    rsxkit_frame_begin(0x000000);
    rsxkit_fb_draw(ps3_fb, &ps3_view, NULL);
    rsxkit_frame_end();

#ifdef DETHRACE_PS3_DIAGNOSTICS
    uint32_t perf_end = PS3_GetTicks();

    if (ps3_perf_start == 0)
        ps3_perf_start = perf_begin;

    ps3_perf_frames++;
    ps3_perf_scale_ms += perf_scaled - perf_begin;
    ps3_perf_wait_ms += perf_end - perf_scaled;

    if (ps3_perf_last_frame != 0)
        ps3_perf_frame_ms += perf_end - ps3_perf_last_frame;

    ps3_perf_last_frame = perf_end;

    if (perf_end - ps3_perf_start >= 5000) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log(
            "RSXKIT PERF: %ux%u FPS=%.2f CONVERT=%.2fms RSX=%.2fms FRAME=%.2fms\n",
            (unsigned)src->width,
            (unsigned)src->height,
            1000.0 * ps3_perf_frames /
                (perf_end - ps3_perf_start),
            (double)ps3_perf_scale_ms / ps3_perf_frames,
            (double)ps3_perf_wait_ms / ps3_perf_frames,
            (double)ps3_perf_frame_ms / ps3_perf_frames
        );
#endif

        ps3_perf_start = perf_end;
        ps3_perf_frames = 0;
        ps3_perf_scale_ms = 0;
        ps3_perf_wait_ms = 0;
        ps3_perf_frame_ms = 0;
    }
#endif

}

static void PS3_ProcessWindowMessages(void)
{
    PS3_UpdateController();
}

static int PS3_GetMouseButtons(int* button_1, int* button_2)
{
    if (button_1 != NULL) *button_1 = 0;
    if (button_2 != NULL) *button_2 = 0;
    return 0;
}

static int PS3_GetMousePosition(int* x, int* y)
{
    if (x != NULL) *x = 0;
    if (y != NULL) *y = 0;
    return 0;
}

static void PS3_DestroyWindow(void)
{
}

static void PS3_CreateWindow(const char* title, int width, int height,
                             tHarness_window_type window_type)
{
    (void)title;
    (void)width;
    (void)height;
    (void)window_type;
}

static int PS3_ShowErrorMessage(char* title, char* message)
{
    fprintf(stderr, "%s: %s\n",
            title != NULL ? title : "PS3",
            message != NULL ? message : "Nieznany błąd");
    return 0;
}

static int PS3_Harness_Platform_Init(tHarness_platform* platform)
{

    static int udp_initialized = 0;
    if (!udp_initialized) {
        PS3_UDP_Init();
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: entering platform init\n");
#endif
        udp_initialized = 1;
    }

    if (platform == NULL) {
        return 1;
    }

    platform->SetKeyHandler = PS3_SetKeyHandler;
    platform->GetKeyboardState = PS3_GetKeyboardState;
    platform->GetControllerAxes = PS3_GetControllerAxes;
    platform->GetTicks = PS3_GetTicks;
    platform->Sleep = PS3_Sleep;
    platform->ProcessWindowMessages = PS3_ProcessWindowMessages;
    platform->GetMouseButtons = PS3_GetMouseButtons;
    platform->GetMousePosition = PS3_GetMousePosition;
    platform->DestroyWindow = PS3_DestroyWindow;
    platform->CreateWindow_ = PS3_CreateWindow;
    platform->ShowErrorMessage = PS3_ShowErrorMessage;
    platform->Swap = PS3_Swap;
    platform->PaletteChanged = PS3_PaletteChanged;

    if (!ps3_pad_initialized) {
        if (ioPadInit(1) == 0) {
            ps3_pad_initialized = 1;
        } else {
            fprintf(stderr, "PS3: nie udalo sie uruchomic kontrolera\n");
        }
    }

    if (ps3_initialized) {
        return 0;
    }


    static const int32_t modes[] = {
        VIDEO_RESOLUTION_720
    };

    const rsxkit_config config = {
        .cmd_size = PS3_CMD_SIZE,
        .host_size = PS3_IO_SIZE,
        .modes = modes,
        .num_modes = 1
    };
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("Dethrace: starting RSXKit\n");
#endif

    int ret = rsxkit_init(&config);

    if (ret != RSXKIT_OK) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("RSXKit: init FAILED (%d)\n", ret);
#endif
        return 1;
    }

    const rsxkit_screen* screen = rsxkit_screen_info();
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("RSXKit: screen %ux%u\n",
        (unsigned)screen->width,
        (unsigned)screen->height);
#endif

    ps3_fb = rsxkit_fb_create(
        PS3_SCALE_MAX_WIDTH,
        PS3_SCALE_MAX_HEIGHT
    );

    if (!ps3_fb) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("RSXKit: framebuffer FAILED\n");
#endif
        rsxkit_shutdown();
        return 1;
    }

    ps3_pixels = malloc(
        PS3_SCALE_MAX_WIDTH *
        PS3_SCALE_MAX_HEIGHT *
        sizeof(uint32_t)
    );

    if (!ps3_pixels) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("RSXKit: CPU buffer FAILED\n");
#endif
        rsxkit_fb_destroy(ps3_fb);
        ps3_fb = NULL;
        rsxkit_shutdown();
        return 1;
    }

    rsxkit_frame_begin(0x000000);
    rsxkit_frame_end();

    ps3_initialized = 1;
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("RSXKit: platform initialization COMPLETE\n");
#endif

    return 0;
}

const tPlatform_bootstrap PS3_bootstrap = {
    "ps3",
    "PlayStation 3 RSX software video backend",
    ePlatform_cap_software,
    PS3_Harness_Platform_Init,
};

#include "ps3_dualgame_art.h"

static void PS3_DualGameArtwork(uint32_t* pixels, int x, int y, int index)
{
    int row, col;
    for (row = 0; row < 420; ++row) {
        for (col = 0; col < 340; ++col) {
            unsigned v = dualgame_art[index][row * 340 + col];
            unsigned r = ((v >> 11) & 31) * 255 / 31;
            unsigned g = ((v >> 5) & 63) * 255 / 63;
            unsigned b = (v & 31) * 255 / 31;
            pixels[(y + row) * 1280 + x + col] = 0xff000000u | (r << 16) | (g << 8) | b;
        }
    }
}

/* Select the data root before the engine detects the game edition. */
int PS3_SelectGame(void)
{
    static const char* roots[] = {
        "/dev_hdd0/game/DTHR00001/USRDIR/CARMAGEDDON",
        "/dev_hdd0/game/DTHR00001/USRDIR/SPLATPACK"
    };
    static const char* names[] = { "CARMAGEDDON", "SPLAT PACK" };
    int available[2], selected, armed = 0, previous = 0;
    char path[256];
    int i;
    uint32_t* menu_pixels;
    rsxkit_fb* menu_fb;
    int result = 1;
    for (i = 0; i < 2; ++i) {
        snprintf(path, sizeof(path), "%s/DATA/GENERAL.TXT", roots[i]);
        available[i] = access(path, F_OK) == 0;
    }
    if (!available[0] && !available[1]) {
        /* Preserve v0.1 installations using USRDIR/DATA. */
        PS3_UDP_Log("DUAL01: legacy data layout\n");
        return 0;
    }
    if (!ps3_pad_initialized || !ps3_initialized || !ps3_pixels)
        return 1;
    menu_pixels = malloc(1280 * 720 * sizeof(uint32_t));
    if (!menu_pixels) return 1;
    menu_fb = rsxkit_fb_create(1280, 720);
    if (!menu_fb) { free(menu_pixels); return 1; }
    const rsxkit_canvas canvas = { menu_pixels, 1280, 720, 1280 * 4, RSXKIT_XRGB8888 };
    selected = available[0] ? 0 : 1;
    for (;;) {
        padInfo info;
        padData data;
        int buttons = 0;
        memset(&info, 0, sizeof(info));
        memset(&data, 0, sizeof(data));
        if (ioPadGetInfo(&info) == 0 && info.connected && ioPadGetData(0, &data) == 0) {
            if (data.len > 0) {
                buttons = ((data.BTN_UP || data.BTN_LEFT) ? 1 : 0) | ((data.BTN_DOWN || data.BTN_RIGHT) ? 2 : 0) |
                    (data.BTN_CROSS ? 4 : 0) | (data.BTN_CIRCLE ? 8 : 0);
                if (!buttons) armed = 1;
            } else {
                buttons = previous;
            }
        } else {
            armed = 0;
        }
        if (armed) {
            int pressed = buttons & ~previous;
            if ((pressed & 3) && available[1 - selected]) selected = 1 - selected;
            if (pressed & 8) break;
            if (pressed & 4) {
                snprintf(harness_game_config.selected_dir, sizeof(harness_game_config.selected_dir), "%s", roots[selected]);
                PS3_UDP_Log("DUAL01: selected %s\n", roots[selected]);
                memset(&ps3_pad_data, 0, sizeof(ps3_pad_data));
                result = 0;
                break;
            }
        }
        previous = buttons;
        rsxkit_fill(&canvas, 0, 0, 1280, 720, 0x17191c);
        rsxkit_text_draw(&canvas, 448, 22, "DETHRACE PS3", 0, 0xe04439, 4);
        rsxkit_text_draw(&canvas, 512, 82, "SELECT YOUR GAME", 0, 0xaeb0b5, 2);
        for (i = 0; i < 2; ++i) {
            int x = 238 + i * 440;
            if (i == selected) {
                rsxkit_fill(&canvas, x, 125, 364, 490, 0xe33b30);
                rsxkit_fill(&canvas, x + 5, 130, 354, 480, 0x63201c);
            }
            PS3_DualGameArtwork(menu_pixels, x + 12, 137, i);
            rsxkit_text_draw(&canvas, x + (364 - (int)strlen(names[i]) * 16) / 2, 568,
                names[i], 0, available[i] ? 0xffffff : 0x888888, 2);
            if (!available[i])
                rsxkit_text_draw(&canvas, x + 126, 596, "DATA NOT FOUND", 0, 0xe7a060, 1);
        }
        rsxkit_fill(&canvas, 48, 640, 1184, 1, 0x656870);
        rsxkit_text_draw(&canvas, 48, 666, "X PLAY    < > SELECT    O EXIT", 0, 0xc5c8ce, 2);
        rsxkit_text_draw(&canvas, 1136, 666, "v0.5.0", 0, 0xc5c8ce, 2);
        if (rsxkit_fb_upload(menu_fb, menu_pixels, 1280, 720, 1280 * 4, RSXKIT_XRGB8888) != 0)
            break;
        rsxkit_frame_begin(0);
        rsxkit_fb_draw(menu_fb, &ps3_view, NULL);
        rsxkit_frame_end();
    }
    rsxkit_fb_destroy(menu_fb);
    free(menu_pixels);
    return result;
}
