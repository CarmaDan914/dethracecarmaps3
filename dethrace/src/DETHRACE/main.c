#include <string.h>
#ifdef DETHRACE_PLATFORM_PS3
#include <sys/process.h>
#include <sys/systime.h>
SYS_PROCESS_PARAM(1001, 0x100000);
#endif


#include <stdlib.h>
#include <stdio.h>

#ifdef _WIN32
#include <io.h>
#include <stdio.h>
#include <windows.h>
#endif

#include "brender.h"

extern int Harness_Init(int* argc, char* argv[]);
extern int Harness_Quit(void);
extern int original_main(int pArgc, char* pArgv[]);

#ifdef DETHRACE_PLATFORM_PS3
static int ps3_run_game;
#endif

void BR_CALLBACK _BrBeginHook(void) {
    struct br_device* BR_EXPORT BrDrv1SoftPrimBegin(char* arguments);
    struct br_device* BR_EXPORT BrDrv1SoftRendBegin(char* arguments);
struct br_device* BR_EXPORT BrDrv1VirtualFramebufferBegin(char* arguments);

#if !defined(DETHRACE_PLATFORM_PS3)
    struct br_device* BR_EXPORT BrDrv1GLBegin(char* arguments);
#endif

#if _MSC_VER != 1020
    BrDevAddStatic(NULL, BrDrv1SoftPrimBegin, NULL);
    BrDevAddStatic(NULL, BrDrv1SoftRendBegin, NULL);
    BrDevAddStatic(NULL, BrDrv1VirtualFramebufferBegin, NULL);
#ifdef DETHRACE_PLATFORM_PS3
    if (ps3_run_game) {
        extern struct br_device* BR_EXPORT BrDrv1RSXBegin(char* arguments);
        BrDevAddStatic(NULL, BrDrv1RSXBegin, NULL);
    }
#endif
#if !defined(DETHRACE_PLATFORM_PS3)
    BrDevAddStatic(NULL, BrDrv1GLBegin, NULL);
#endif
#endif
}

void BR_CALLBACK _BrEndHook(void) {
}


#if defined(DETHRACE_PLATFORM_PS3) && defined(DETHRACE_PS3_DIAGNOSTICS)


static int PS3_RSX_Transfer_Test(br_pixelmap* back)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_pixelmap* src = NULL;
    br_pixelmap* dst = NULL;

    unsigned int errors = 0;
    int result = 1;

    PS3_UDP_Log("RSXTEST02: Transfer test started\n");

    src = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128, NULL, BR_PMAF_NORMAL);

    dst = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128, NULL, BR_PMAF_NORMAL);

    if (!src || !dst || !src->pixels || !dst->pixels) {
        PS3_UDP_Log("RSXTEST02: RAM allocation FAILED\n");
        goto cleanup;
    }

    src->origin_x = 0;
    src->origin_y = 0;
    dst->origin_x = 0;
    dst->origin_y = 0;

    PS3_UDP_Log("RSXTEST02: RAM pixelmaps OK\n");

    for (int y = 0; y < 128; y++) {

        br_uint_16* row = (br_uint_16*)
            ((char*)src->pixels + y * src->row_bytes);

        for (int x = 0; x < 128; x++) {

            unsigned int r = (x >> 2) & 31;
            unsigned int g = (y >> 1) & 63;
            unsigned int b = ((x ^ y) >> 2) & 31;

            row[x] = (br_uint_16)
                ((r << 11) | (g << 5) | b);
        }
    }

    BrPixelmapFill(dst, 0xDEAD);

    PS3_UDP_Log("RSXTEST02: Pattern generated\n");

    BrPixelmapRectangleCopy(
        back, 256, 176, src, 0, 0, 128, 128);

    PS3_UDP_Log("RSXTEST02: RAM -> VRAM submitted\n");

    BrPixelmapRectangleCopy(
        dst, 0, 0, back, 256, 176, 128, 128);

    PS3_UDP_Log("RSXTEST02: VRAM -> RAM completed\n");

    for (int y = 0; y < 128; y++) {

        const br_uint_16* a = (const br_uint_16*)
            ((const char*)src->pixels + y * src->row_bytes);

        const br_uint_16* b = (const br_uint_16*)
            ((const char*)dst->pixels + y * dst->row_bytes);

        for (int x = 0; x < 128; x++) {

            if (a[x] != b[x]) {

                if (errors < 12) {
                    PS3_UDP_Log(
                        "RSXTEST02: Mismatch x=%d y=%d expected=%04X actual=%04X\n",
                        x, y,
                        (unsigned int)a[x],
                        (unsigned int)b[x]);
                }

                errors++;
            }
        }
    }

    PS3_UDP_Log(
        "RSXTEST02: Pixels checked=16384 errors=%u\n",
        errors);

    result = errors ? 1 : 0;

    PS3_UDP_Log(
        "RSXTEST02: Transfer test %s\n",
        result ? "FAILED" : "PASSED");

cleanup:

    if (dst)
        BrPixelmapFree(dst);

    if (src)
        BrPixelmapFree(src);

    return result;
}


static br_uint_16 PS3_RSX_Test03_Pixel(int x, int y)
{
    unsigned int r = (x * 3 + y) & 31;
    unsigned int g = (x + y * 5) & 63;
    unsigned int b = (x ^ (y * 3)) & 31;

    return (br_uint_16)((r << 11) | (g << 5) | b);
}

static void PS3_RSX_Test03_Pattern(br_pixelmap* pm)
{
    for (int y = 0; y < pm->height; y++) {

        br_uint_16* row = (br_uint_16*)
            ((char*)pm->pixels + y * pm->row_bytes);

        for (int x = 0; x < pm->width; x++)
            row[x] = PS3_RSX_Test03_Pixel(x, y);
    }
}

static int PS3_RSX_Test03_Check(
    const char* name,
    br_pixelmap* ram,
    br_pixelmap* gpu,
    int gx, int gy,
    int w, int h,
    int sx, int sy,
    int scale)
{
    extern void PS3_UDP_Log(const char*, ...);

    unsigned int errors = 0;

    BrPixelmapFill(ram, 0xDEAD);

    BrPixelmapRectangleCopy(
        ram, 0, 0, gpu, gx, gy, w, h);

    for (int y = 0; y < h; y++) {

        const br_uint_16* row = (const br_uint_16*)
            ((const char*)ram->pixels + y * ram->row_bytes);

        for (int x = 0; x < w; x++) {

            br_uint_16 expected =
                PS3_RSX_Test03_Pixel(
                    sx + x / scale,
                    sy + y / scale);

            if (row[x] != expected) {

                if (errors < 8) {
                    PS3_UDP_Log(
                        "RSXTEST03: %s mismatch x=%d y=%d expected=%04X actual=%04X\n",
                        name, x, y,
                        (unsigned int)expected,
                        (unsigned int)row[x]);
                }

                errors++;
            }
        }
    }

    PS3_UDP_Log(
        "RSXTEST03: %s pixels=%u errors=%u %s\n",
        name,
        (unsigned int)(w * h),
        errors,
        errors ? "FAILED" : "PASSED");

    return errors ? 1 : 0;
}


static int PS3_RSX_GPU_Copy_Test(br_pixelmap* screen,
                                br_pixelmap* back)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_pixelmap* ram_src = NULL;
    br_pixelmap* ram_read = NULL;
    br_pixelmap* gpu_a = NULL;
    br_pixelmap* gpu_b = NULL;
    br_pixelmap* gpu_large = NULL;

    int failures = 0;
    int result = 1;

    PS3_UDP_Log("RSXTEST03: GPU copy test started\n");

    ram_src = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128, NULL, BR_PMAF_NORMAL);

    ram_read = BrPixelmapAllocate(
        BR_PMT_RGB_565, 256, 256, NULL, BR_PMAF_NORMAL);

    gpu_a = BrPixelmapMatchSized(
        screen, BR_PMMATCH_OFFSCREEN, 128, 128);

    gpu_b = BrPixelmapMatchSized(
        screen, BR_PMMATCH_OFFSCREEN, 128, 128);

    gpu_large = BrPixelmapMatchSized(
        screen, BR_PMMATCH_OFFSCREEN, 256, 256);

    if (!ram_src || !ram_read ||
        !gpu_a || !gpu_b || !gpu_large ||
        !ram_src->pixels || !ram_read->pixels) {

        PS3_UDP_Log("RSXTEST03: Allocation FAILED\n");
        goto cleanup;
    }

    ram_src->origin_x = ram_src->origin_y = 0;
    ram_read->origin_x = ram_read->origin_y = 0;
    gpu_a->origin_x = gpu_a->origin_y = 0;
    gpu_b->origin_x = gpu_b->origin_y = 0;
    gpu_large->origin_x = gpu_large->origin_y = 0;

    PS3_UDP_Log("RSXTEST03: All buffers allocated\n");

    PS3_RSX_Test03_Pattern(ram_src);

    BrPixelmapRectangleCopy(
        gpu_a, 0, 0, ram_src, 0, 0, 128, 128);

    /*
     * 03A: Full GPU-to-GPU copy.
     */

    PS3_UDP_Log("RSXTEST03: Starting 03A FULL COPY\n");

    BrPixelmapFill(gpu_b, 0xDEAD);

    BrPixelmapCopy(gpu_b, gpu_a);

    failures += PS3_RSX_Test03_Check(
        "03A FULL COPY",
        ram_read, gpu_b,
        0, 0, 128, 128,
        0, 0, 1);

    /*
     * 03B: Partial GPU-to-GPU copy.
     */

    PS3_UDP_Log("RSXTEST03: Starting 03B PARTIAL COPY\n");

    BrPixelmapFill(gpu_b, 0x0000);

    BrPixelmapRectangleCopy(
        gpu_b, 37, 29,
        gpu_a, 11, 17,
        64, 64);

    failures += PS3_RSX_Test03_Check(
        "03B PARTIAL COPY",
        ram_read, gpu_b,
        37, 29, 64, 64,
        11, 17, 1);

    /*
     * 03C: Overlapping copy in the same target.
     */

    PS3_UDP_Log("RSXTEST03: Starting 03C OVERLAP COPY\n");

    BrPixelmapRectangleCopy(
        gpu_a, 25, 27,
        gpu_a, 9, 13,
        64, 64);

    failures += PS3_RSX_Test03_Check(
        "03C OVERLAP COPY",
        ram_read, gpu_a,
        25, 27, 64, 64,
        9, 13, 1);

    /*
     * Restore the original source.
     */

    BrPixelmapRectangleCopy(
        gpu_a, 0, 0, ram_src, 0, 0, 128, 128);

    /*
     * 03D: Nearest-neighbor 2x scaling.
     */

    PS3_UDP_Log("RSXTEST03: Starting 03D SCALE 2X\n");

    BrPixelmapFill(gpu_large, 0xDEAD);

    BrPixelmapRectangleStretchCopy(
        gpu_large, 0, 0, 256, 256,
        gpu_a, 0, 0, 128, 128);

    failures += PS3_RSX_Test03_Check(
        "03D SCALE 2X",
        ram_read, gpu_large,
        0, 0, 256, 256,
        0, 0, 2);

    /*
     * Display the GPU copy results.
     */

    BrPixelmapFill(back, 0x0000);

    BrPixelmapRectangleCopy(
        back, 20, 20,
        gpu_a, 0, 0, 128, 128);

    BrPixelmapRectangleCopy(
        back, 20, 180,
        gpu_b, 0, 0, 128, 128);

    BrPixelmapRectangleCopy(
        back, 220, 100,
        gpu_large, 0, 0, 256, 256);

    PS3_UDP_Log(
        "RSXTEST03: Total tests=4 failed=%d\n",
        failures);

    result = failures ? 1 : 0;

    PS3_UDP_Log(
        "RSXTEST03: GPU copy test %s\n",
        result ? "FAILED" : "PASSED");

cleanup:

    if (gpu_large)
        BrPixelmapFree(gpu_large);

    if (gpu_b)
        BrPixelmapFree(gpu_b);

    if (gpu_a)
        BrPixelmapFree(gpu_a);

    if (ram_read)
        BrPixelmapFree(ram_read);

    if (ram_src)
        BrPixelmapFree(ram_src);

    return result;
}


static br_uint_16 PS3_RSX_Test04_Color(unsigned int i)
{
    unsigned int r = ((i >> 5) & 7) * 4;
    unsigned int g = ((i >> 2) & 7) * 8;
    unsigned int b = (i & 3) * 10;

    return (br_uint_16)((r << 11) | (g << 5) | b);
}

static int PS3_RSX_Test04_Check(
    const char* name,
    br_pixelmap* ram,
    br_pixelmap* gpu,
    int mode)
{
    extern void PS3_UDP_Log(const char*, ...);

    unsigned int errors = 0;

    BrPixelmapFill(ram, 0xDEAD);

    BrPixelmapRectangleCopy(
        ram, 0, 0, gpu, 0, 0, 128, 128);

    for (int y = 0; y < 128; y++) {

        const unsigned char* row =
            (const unsigned char*)ram->pixels +
            y * ram->row_bytes;

        for (int x = 0; x < 128; x++) {

            unsigned int index =
                (x + y * 13) & 255;

            unsigned int expected;
            unsigned int actual;

            if (mode == 1) {

                expected = index;
                actual = row[x];

            } else {

                actual =
                    ((const br_uint_16*)row)[x];

                if (mode == 2 &&
                    (((x / 8 + y / 8) & 1) || index == 0)) {

                    expected = 0x001F;

                } else if (mode == 3) {

                    expected =
                        ((x / 8 + y / 8) & 1)
                        ? 0x001F : 0x07E0;

                } else {

                    expected =
                        PS3_RSX_Test04_Color(index);
                }
            }

            if (actual != expected) {

                if (errors < 8)
                    PS3_UDP_Log(
                        "RSXTEST04: %s mismatch x=%d y=%d expected=%04X actual=%04X\n",
                        name, x, y,
                        expected, actual);

                errors++;
            }
        }
    }

    PS3_UDP_Log(
        "RSXTEST04: %s pixels=16384 errors=%u %s\n",
        name, errors,
        errors ? "FAILED" : "PASSED");

    return errors ? 1 : 0;
}

static int PS3_RSX_Palette_Test(
    br_pixelmap* screen,
    br_pixelmap* back)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_pixelmap* palette = NULL;
    br_pixelmap* indexed = NULL;
    br_pixelmap* indexed_read = NULL;
    br_pixelmap* rgb = NULL;
    br_pixelmap* rgb_read = NULL;
    br_pixelmap* gpu = NULL;

    int failures = 0;
    int result = 1;

    PS3_UDP_Log("RSXTEST04: Palette test started\n");

    palette = BrPixelmapAllocate(
        BR_PMT_RGBX_888, 1, 256,
        NULL, BR_PMAF_NORMAL);

    indexed = BrPixelmapAllocate(
        BR_PMT_INDEX_8, 128, 128,
        NULL, BR_PMAF_NORMAL);

    indexed_read = BrPixelmapAllocate(
        BR_PMT_INDEX_8, 128, 128,
        NULL, BR_PMAF_NORMAL);

    rgb = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128,
        NULL, BR_PMAF_NORMAL);

    rgb_read = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128,
        NULL, BR_PMAF_NORMAL);

    gpu = BrPixelmapMatchSized(
        screen, BR_PMMATCH_OFFSCREEN,
        128, 128);

    if (!palette || !indexed ||
        !indexed_read || !rgb ||
        !rgb_read || !gpu ||
        !palette->pixels ||
        !indexed->pixels ||
        !indexed_read->pixels ||
        !rgb->pixels ||
        !rgb_read->pixels) {

        PS3_UDP_Log(
            "RSXTEST04: Allocation FAILED\n");

        goto cleanup;
    }

    indexed->origin_x = indexed->origin_y = 0;
    indexed_read->origin_x = indexed_read->origin_y = 0;
    rgb->origin_x = rgb->origin_y = 0;
    rgb_read->origin_x = rgb_read->origin_y = 0;
    gpu->origin_x = gpu->origin_y = 0;

    indexed->map = palette;
    indexed_read->map = palette;

    indexed->copy_function = BR_PMCOPY_NORMAL;
    indexed_read->copy_function = BR_PMCOPY_NORMAL;
    rgb->copy_function = BR_PMCOPY_NORMAL;
    rgb_read->copy_function = BR_PMCOPY_NORMAL;

    /*
     * Generate 256 unique RGB565-compatible colours.
     */

    for (unsigned int i = 0; i < 256; i++) {

        br_uint_16 c =
            PS3_RSX_Test04_Color(i);

        unsigned int r = (c >> 11) & 31;
        unsigned int g = (c >> 5) & 63;
        unsigned int b = c & 31;

        r = (r << 3) | (r >> 2);
        g = (g << 2) | (g >> 4);
        b = (b << 3) | (b >> 2);

        br_colour* entry = (br_colour*)
            ((char*)palette->pixels +
             i * palette->row_bytes);

        *entry = BR_COLOUR_RGB(r, g, b);
    }

    for (int y = 0; y < 128; y++) {

        unsigned char* row =
            (unsigned char*)indexed->pixels +
            y * indexed->row_bytes;

        for (int x = 0; x < 128; x++)
            row[x] = (x + y * 13) & 255;
    }

    PS3_UDP_Log(
        "RSXTEST04: Palette and buffers ready\n");

    BrPixelmapFill(back, 0x0000);

    /*
     * 04A: INDEX8 -> VRAM -> RGB565.
     */

    PS3_UDP_Log(
        "RSXTEST04: Starting 04A INDEX8 UPLOAD\n");

    BrPixelmapFill(gpu, 0xDEAD);

    BrPixelmapRectangleCopy(
        gpu, 0, 0, indexed, 0, 0, 128, 128);

    failures += PS3_RSX_Test04_Check(
        "04A INDEX8 UPLOAD",
        rgb_read, gpu, 0);

    BrPixelmapRectangleCopy(
        back, 100, 70, gpu, 0, 0, 128, 128);

    /*
     * 04B: VRAM -> INDEX8.
     */

    PS3_UDP_Log(
        "RSXTEST04: Starting 04B INDEX8 READBACK\n");

    failures += PS3_RSX_Test04_Check(
        "04B INDEX8 READBACK",
        indexed_read, gpu, 1);

    /*
     * 04C: INDEX8 source colour key.
     */

    PS3_UDP_Log(
        "RSXTEST04: Starting 04C INDEX8 COLOR KEY\n");

    for (int y = 0; y < 128; y++) {

        unsigned char* row =
            (unsigned char*)indexed->pixels +
            y * indexed->row_bytes;

        for (int x = 0; x < 128; x++) {

            unsigned int index =
                (x + y * 13) & 255;

            row[x] =
                ((x / 8 + y / 8) & 1)
                ? 0 : index;
        }
    }

    indexed->copy_function = BR_PMCOPY_SRC_KEYED;
    indexed->src_key.low = 0;
    indexed->src_key.high = 0;

    BrPixelmapFill(gpu, 0x001F);

    BrPixelmapRectangleCopy(
        gpu, 0, 0, indexed, 0, 0, 128, 128);

    failures += PS3_RSX_Test04_Check(
        "04C INDEX8 COLOR KEY",
        rgb_read, gpu, 2);

    BrPixelmapRectangleCopy(
        back, 260, 70, gpu, 0, 0, 128, 128);

    indexed->copy_function = BR_PMCOPY_NORMAL;

    /*
     * 04D: RGB565 source colour key.
     */

    PS3_UDP_Log(
        "RSXTEST04: Starting 04D RGB565 COLOR KEY\n");

    for (int y = 0; y < 128; y++) {

        br_uint_16* row = (br_uint_16*)
            ((char*)rgb->pixels +
             y * rgb->row_bytes);

        for (int x = 0; x < 128; x++) {

            row[x] =
                ((x / 8 + y / 8) & 1)
                ? 0xF81F : 0x07E0;
        }
    }

    rgb->copy_function = BR_PMCOPY_SRC_KEYED;
    rgb->src_key.low = 0xF81F;
    rgb->src_key.high = 0xF81F;

    BrPixelmapFill(gpu, 0x001F);

    BrPixelmapRectangleCopy(
        gpu, 0, 0, rgb, 0, 0, 128, 128);

    failures += PS3_RSX_Test04_Check(
        "04D RGB565 COLOR KEY",
        rgb_read, gpu, 3);

    BrPixelmapRectangleCopy(
        back, 420, 70, gpu, 0, 0, 128, 128);

    rgb->copy_function = BR_PMCOPY_NORMAL;

    PS3_UDP_Log(
        "RSXTEST04: Total tests=4 failed=%d\n",
        failures);

    result = failures ? 1 : 0;

    PS3_UDP_Log(
        "RSXTEST04: Palette test %s\n",
        result ? "FAILED" : "PASSED");

cleanup:

    if (gpu)
        BrPixelmapFree(gpu);

    if (rgb_read)
        BrPixelmapFree(rgb_read);

    if (rgb)
        BrPixelmapFree(rgb);

    if (indexed_read) {
        indexed_read->map = NULL;
        BrPixelmapFree(indexed_read);
    }

    if (indexed) {
        indexed->map = NULL;
        BrPixelmapFree(indexed);
    }

    if (palette)
        BrPixelmapFree(palette);

    return result;
}


static int PS3_RSX_Test05_Check(
    const char* name,
    br_pixelmap* ram,
    br_pixelmap* gpu,
    int phase)
{
    extern void PS3_UDP_Log(const char*, ...);

    unsigned int errors = 0;

    BrPixelmapFill(ram, 0xDEAD);

    BrPixelmapRectangleCopy(
        ram, 0, 0, gpu, 0, 0, 128, 128);

    for (int y = 0; y < 128; y++) {

        const br_uint_16* row =
            (const br_uint_16*)
            ((const char*)ram->pixels +
             y * ram->row_bytes);

        for (int x = 0; x < 128; x++) {

            br_uint_16 expected = 0x001F;

            if (x >= 16 && x < 64 &&
                y >= 16 && y < 64)
                expected = 0x07E0;

            if (phase >= 2 &&
                x >= 48 && x < 112 &&
                y >= 48 && y < 112)
                expected = 0xF800;

            if (row[x] != expected) {

                if (errors < 8)
                    PS3_UDP_Log(
                        "RSXTEST05: %s mismatch x=%d y=%d expected=%04X actual=%04X\n",
                        name, x, y,
                        (unsigned)expected,
                        (unsigned)row[x]);

                errors++;
            }
        }
    }

    PS3_UDP_Log(
        "RSXTEST05: %s pixels=16384 errors=%u %s\n",
        name, errors,
        errors ? "FAILED" : "PASSED");

    return errors ? 1 : 0;
}

static int PS3_RSX_Test05_CheckTransparent(
    const char* name,
    br_pixelmap* gpu)
{
    extern void PS3_UDP_Log(const char*, ...);

    unsigned int errors = 0;

    if (!gpu->pixels)
        return 1;

    for (int y = 0; y < 128; y++) {

        const br_uint_16* row =
            (const br_uint_16*)
            ((const char*)gpu->pixels +
             y * gpu->row_bytes);

        for (int x = 0; x < 128; x++) {

            if (row[x] != 0xF81F)
                errors++;
        }
    }

    PS3_UDP_Log(
        "RSXTEST05: %s pixels=16384 errors=%u %s\n",
        name, errors,
        errors ? "FAILED" : "PASSED");

    return errors ? 1 : 0;
}

static int PS3_RSX_HUD_Test(
    br_pixelmap* screen,
    br_pixelmap* back)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_pixelmap* gpu = NULL;
    br_pixelmap* ram = NULL;

    int failures = 0;
    int locked = 0;
    int result = 1;

    PS3_UDP_Log("RSXTEST05: HUD test started\n");

    gpu = BrPixelmapMatchSized(
        screen, BR_PMMATCH_OFFSCREEN,
        128, 128);

    ram = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128,
        NULL, BR_PMAF_NORMAL);

    if (!gpu || !ram || !ram->pixels) {

        PS3_UDP_Log(
            "RSXTEST05: Allocation FAILED\n");

        goto cleanup;
    }

    gpu->origin_x = gpu->origin_y = 0;
    ram->origin_x = ram->origin_y = 0;

    BrPixelmapFill(back, 0x0000);
    BrPixelmapFill(gpu, 0x001F);

    /*
     * 05A: First direct lock.
     */

    PS3_UDP_Log(
        "RSXTEST05: Starting 05A DIRECT LOCK\n");

    if (!BrPixelmapDirectLock(gpu, BR_TRUE)) {

        PS3_UDP_Log(
            "RSXTEST05: 05A DIRECT LOCK FAILED\n");

        goto cleanup;
    }

    locked = 1;

    if (!gpu->pixels || gpu->row_bytes < 256) {

        PS3_UDP_Log(
            "RSXTEST05: Invalid CPU buffer\n");

        goto cleanup;
    }

    PS3_UDP_Log(
        "RSXTEST05: 05A DIRECT LOCK PASSED stride=%d\n",
        (int)gpu->row_bytes);

    /*
     * 05B: Initial transparent CPU overlay.
     */

    failures += PS3_RSX_Test05_CheckTransparent(
        "05B INITIAL TRANSPARENCY", gpu);

    /*
     * Draw a green rectangle directly with PPU.
     */

    for (int y = 16; y < 64; y++) {

        br_uint_16* row = (br_uint_16*)
            ((char*)gpu->pixels +
             y * gpu->row_bytes);

        for (int x = 16; x < 64; x++)
            row[x] = 0x07E0;
    }

    /*
     * 05C: Unlock CPU overlay.
     */

    if (!BrPixelmapDirectUnlock(gpu)) {

        PS3_UDP_Log(
            "RSXTEST05: 05C DIRECT UNLOCK FAILED\n");

        goto cleanup;
    }

    locked = 0;

    if (gpu->pixels != NULL) {

        PS3_UDP_Log(
            "RSXTEST05: 05C PIXELS NOT NULL\n");

        failures++;

    } else {

        PS3_UDP_Log(
            "RSXTEST05: 05C DIRECT UNLOCK PASSED\n");
    }

    /*
     * 05D: First HUD composition.
     */

    PS3_UDP_Log(
        "RSXTEST05: Starting 05D FIRST FLUSH\n");

    if (!BrPixelmapFlush(gpu)) {

        PS3_UDP_Log(
            "RSXTEST05: FIRST FLUSH FAILED\n");

        goto cleanup;
    }

    failures += PS3_RSX_Test05_Check(
        "05D FIRST FLUSH", ram, gpu, 1);

    BrPixelmapRectangleCopy(
        back, 100, 100, gpu, 0, 0, 128, 128);

    /*
     * 05E: Re-lock and verify CPU overlay reset.
     */

    PS3_UDP_Log(
        "RSXTEST05: Starting 05E SECOND LOCK\n");

    if (!BrPixelmapDirectLock(gpu, BR_TRUE)) {

        PS3_UDP_Log(
            "RSXTEST05: SECOND LOCK FAILED\n");

        goto cleanup;
    }

    locked = 1;

    if (!gpu->pixels || gpu->row_bytes < 256)
        goto cleanup;

    failures += PS3_RSX_Test05_CheckTransparent(
        "05E OVERLAY RESET", gpu);

    /*
     * Draw a second red rectangle.
     * It partially overlaps the green rectangle.
     */

    for (int y = 48; y < 112; y++) {

        br_uint_16* row = (br_uint_16*)
            ((char*)gpu->pixels +
             y * gpu->row_bytes);

        for (int x = 48; x < 112; x++)
            row[x] = 0xF800;
    }

    if (!BrPixelmapDirectUnlock(gpu))
        goto cleanup;

    locked = 0;

    /*
     * 05F: Second composition.
     * Old green pixels must remain in VRAM
     * except where overwritten by red pixels.
     */

    PS3_UDP_Log(
        "RSXTEST05: Starting 05F SECOND FLUSH\n");

    if (!BrPixelmapFlush(gpu)) {

        PS3_UDP_Log(
            "RSXTEST05: SECOND FLUSH FAILED\n");

        goto cleanup;
    }

    failures += PS3_RSX_Test05_Check(
        "05F SECOND FLUSH", ram, gpu, 2);

    BrPixelmapRectangleCopy(
        back, 300, 100, gpu, 0, 0, 128, 128);

    PS3_UDP_Log(
        "RSXTEST05: Total tests=6 failed=%d\n",
        failures);

    result = failures ? 1 : 0;

    PS3_UDP_Log(
        "RSXTEST05: HUD test %s\n",
        result ? "FAILED" : "PASSED");

cleanup:

    if (gpu && locked)
        BrPixelmapDirectUnlock(gpu);

    if (ram)
        BrPixelmapFree(ram);

    if (gpu)
        BrPixelmapFree(gpu);

    return result;
}


static int PS3_RSX_Test06_Check(
    const char* name,
    br_pixelmap* ram,
    br_pixelmap* gpu,
    const br_uint_16* expected,
    int w,
    int h)
{
    extern void PS3_UDP_Log(const char*, ...);

    unsigned int errors = 0;

    BrPixelmapFill(ram, 0xDEAD);

    BrPixelmapRectangleCopy(
        ram, 0, 0, gpu, 0, 0, w, h);

    for (int y = 0; y < h; y++) {

        const br_uint_16* row =
            (const br_uint_16*)
            ((const char*)ram->pixels +
             y * ram->row_bytes);

        for (int x = 0; x < w; x++) {

            br_uint_16 e = expected[y * w + x];

            if (row[x] != e) {

                if (errors < 8)
                    PS3_UDP_Log(
                        "RSXTEST06: %s mismatch x=%d y=%d expected=%04X actual=%04X\n",
                        name, x, y,
                        (unsigned)e,
                        (unsigned)row[x]);

                errors++;
            }
        }
    }

    PS3_UDP_Log(
        "RSXTEST06: %s pixels=%u errors=%u %s\n",
        name,
        (unsigned)(w * h),
        errors,
        errors ? "FAILED" : "PASSED");

    return errors ? 1 : 0;
}

static void PS3_RSX_Test06_FillExpected(
    br_uint_16* expected,
    int x,
    int y,
    int w,
    int h,
    br_uint_16 colour)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            expected[(y + j) * 128 + x + i] =
                colour;
}


static int PS3_RSX_Subpixelmap_Test(
    br_pixelmap* screen,
    br_pixelmap* back)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_pixelmap* gpu = NULL;
    br_pixelmap* a = NULL;
    br_pixelmap* b = NULL;
    br_pixelmap* c = NULL;
    br_pixelmap* ram = NULL;
    br_pixelmap* src = NULL;

    static br_uint_16 expected[128 * 128];
    static br_uint_16 small_expected[16 * 16];

    int failures = 0;
    int result = 1;

    PS3_UDP_Log(
        "RSXTEST06: Subpixelmap test started\n");

    gpu = BrPixelmapMatchSized(
        screen, BR_PMMATCH_OFFSCREEN,
        128, 128);

    ram = BrPixelmapAllocate(
        BR_PMT_RGB_565, 128, 128,
        NULL, BR_PMAF_NORMAL);

    src = BrPixelmapAllocate(
        BR_PMT_RGB_565, 16, 16,
        NULL, BR_PMAF_NORMAL);

    if (!gpu || !ram || !src ||
        !ram->pixels || !src->pixels)
        goto cleanup;

    gpu->origin_x = gpu->origin_y = 0;
    ram->origin_x = ram->origin_y = 0;
    src->origin_x = src->origin_y = 0;

    BrPixelmapFill(gpu, 0x001F);

    PS3_RSX_Test06_FillExpected(
        expected, 0, 0, 128, 128, 0x001F);

    /*
     * 06A: Allocate two subpixelmaps.
     */

    PS3_UDP_Log(
        "RSXTEST06: Starting 06A ALLOCATION\n");

    a = BrPixelmapAllocateSub(
        gpu, 16, 16, 48, 48);

    b = BrPixelmapAllocateSub(
        gpu, 72, 72, 48, 48);

    if (!a || !b)
        goto cleanup;

    if (a->width != 48 ||
        a->height != 48 ||
        a->base_x != 16 ||
        a->base_y != 16 ||
        b->width != 48 ||
        b->height != 48 ||
        b->base_x != 72 ||
        b->base_y != 72) {

        PS3_UDP_Log(
            "RSXTEST06: 06A ALLOCATION FAILED\n");

        goto cleanup;
    }

    PS3_UDP_Log(
        "RSXTEST06: 06A ALLOCATION PASSED\n");

    /*
     * 06B: Fill subpixelmap A.
     */

    BrPixelmapFill(a, 0x07E0);

    PS3_RSX_Test06_FillExpected(
        expected, 16, 16, 48, 48, 0x07E0);

    failures += PS3_RSX_Test06_Check(
        "06B SUB FILL",
        ram, gpu, expected, 128, 128);

    /*
     * 06C: Upload RAM pixels into B.
     */

    BrPixelmapFill(src, 0xFFE0);

    BrPixelmapRectangleCopy(
        b, 8, 8, src, 0, 0, 16, 16);

    PS3_RSX_Test06_FillExpected(
        expected, 80, 80, 16, 16, 0xFFE0);

    failures += PS3_RSX_Test06_Check(
        "06C RAM TO SUB",
        ram, gpu, expected, 128, 128);

    /*
     * 06D: Read subpixelmap B into RAM.
     */

    for (int i = 0; i < 16 * 16; i++)
        small_expected[i] = 0xFFE0;

    BrPixelmapFill(ram, 0xDEAD);

    BrPixelmapRectangleCopy(
        ram, 0, 0, b, 8, 8, 16, 16);

    unsigned int errors = 0;

    for (int y = 0; y < 16; y++) {

        const br_uint_16* row =
            (const br_uint_16*)
            ((const char*)ram->pixels +
             y * ram->row_bytes);

        for (int x = 0; x < 16; x++)
            if (row[x] != small_expected[y * 16 + x])
                errors++;
    }

    PS3_UDP_Log(
        "RSXTEST06: 06D SUB TO RAM pixels=256 errors=%u %s\n",
        errors,
        errors ? "FAILED" : "PASSED");

    failures += errors ? 1 : 0;

    /*
     * 06E: Copy A to B.
     * Both share the same VRAM surface.
     */

    BrPixelmapRectangleCopy(
        b, 0, 0, a, 0, 0, 48, 48);

    PS3_RSX_Test06_FillExpected(
        expected, 72, 72, 48, 48, 0x07E0);

    failures += PS3_RSX_Test06_Check(
        "06E SUB TO SUB",
        ram, gpu, expected, 128, 128);

    /*
     * 06F: Nested subpixelmap.
     */

    c = BrPixelmapAllocateSub(
        a, 8, 8, 16, 16);

    if (!c)
        goto cleanup;

    if (c->base_x != 24 ||
        c->base_y != 24 ||
        c->width != 16 ||
        c->height != 16) {

        PS3_UDP_Log(
            "RSXTEST06: Nested offsets FAILED\n");

        goto cleanup;
    }

    BrPixelmapFill(c, 0xF800);

    PS3_RSX_Test06_FillExpected(
        expected, 24, 24, 16, 16, 0xF800);

    failures += PS3_RSX_Test06_Check(
        "06F NESTED SUB",
        ram, gpu, expected, 128, 128);

    /*
     * 06G: Rectangle clipping.
     */

    BrPixelmapRectangleFill(
        b, -8, -8, 24, 24, 0xFFE0);

    PS3_RSX_Test06_FillExpected(
        expected, 72, 72, 16, 16, 0xFFE0);

    BrPixelmapRectangleFill(
        b, 40, 40, 24, 24, 0x07FF);

    PS3_RSX_Test06_FillExpected(
        expected, 112, 112, 8, 8, 0x07FF);

    failures += PS3_RSX_Test06_Check(
        "06G CLIPPING",
        ram, gpu, expected, 128, 128);

    /*
     * Display the final shared surface.
     */

    BrPixelmapFill(back, 0x0000);

    BrPixelmapRectangleStretchCopy(
        back, 192, 112, 256, 256,
        gpu, 0, 0, 128, 128);

    /*
     * 06H: Release parent before children.
     * The owner must remain alive.
     */

    PS3_UDP_Log(
        "RSXTEST06: Starting 06H OWNER LIFETIME\n");

    BrPixelmapFree(a);
    a = NULL;

    BrPixelmapFree(b);
    b = NULL;

    BrPixelmapFree(gpu);
    gpu = NULL;

    /*
     * C must still access the shared surface.
     */

    for (int i = 0; i < 16 * 16; i++)
        small_expected[i] = 0xF800;

    failures += PS3_RSX_Test06_Check(
        "06H OWNER LIFETIME",
        ram, c, small_expected, 16, 16);

    BrPixelmapFree(c);
    c = NULL;

    PS3_UDP_Log(
        "RSXTEST06: Total tests=8 failed=%d\n",
        failures);

    result = failures ? 1 : 0;

    PS3_UDP_Log(
        "RSXTEST06: Subpixelmap test %s\n",
        result ? "FAILED" : "PASSED");

cleanup:

    if (c)
        BrPixelmapFree(c);

    if (b)
        BrPixelmapFree(b);

    if (a)
        BrPixelmapFree(a);

    if (gpu)
        BrPixelmapFree(gpu);

    if (src)
        BrPixelmapFree(src);

    if (ram)
        BrPixelmapFree(ram);

    return result;
}


static int PS3_RSX_3D_Test(
    br_pixelmap* screen,
    br_pixelmap* back,
    br_pixelmap* depth)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_actor* world = NULL;
    br_actor* camera = NULL;
    br_actor* object = NULL;
    br_model* model = NULL;
    br_material* material = NULL;
    br_pixelmap* readback = NULL;

    int result = 1;
    int renderer_started = 0;

    PS3_UDP_Log("TEST07: Starting native RSX 3D test\n");

    BrRendererBegin(back, NULL, NULL, NULL, 0);
    renderer_started = 1;

    PS3_UDP_Log("TEST07A: Renderer initialized\n");

    world = BrActorAllocate(BR_ACTOR_NONE, NULL);
    camera = BrActorAllocate(BR_ACTOR_CAMERA, NULL);
    object = BrActorAllocate(BR_ACTOR_MODEL, NULL);

    model = BrModelAllocate("RSX_TEST_TRIANGLE", 3, 1);
    material = BrMaterialAllocate("RSX_TEST_GREEN");

    if (!world || !camera || !object ||
        !model || !material)
        goto cleanup;

    BrActorAdd(world, camera);
    BrActorAdd(world, object);

    br_camera* cam = camera->type_data;

    cam->type = BR_CAMERA_PERSPECTIVE_FOV;
    cam->field_of_view = BR_ANGLE_DEG(60);
    cam->hither_z = BR_SCALAR(0.1);
    cam->yon_z = BR_SCALAR(100.0);
    cam->aspect = BR_SCALAR(640.0 / 480.0);

    BrVector3Set(&model->vertices[0].p,
        BR_SCALAR(-1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[1].p,
        BR_SCALAR(1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[2].p,
        BR_SCALAR(0.0),
        BR_SCALAR(1.0),
        BR_SCALAR(-3.0));

    for (int i = 0; i < 3; ++i) {
        model->vertices[i].red = 0;
        model->vertices[i].grn = 255;
        model->vertices[i].blu = 0;
    }

    material->colour = BR_COLOUR_RGB(0, 255, 0);
    material->opacity = 255;
    material->flags = BR_MATF_PRELIT |
                      BR_MATF_TWO_SIDED;

    BrMaterialAdd(material);

    model->faces[0].vertices[0] = 0;
    model->faces[0].vertices[1] = 1;
    model->faces[0].vertices[2] = 2;
    model->faces[0].smoothing = 1;
    model->faces[0].material = material;

    model->flags = BR_MODF_FACES_ONLY;

    PS3_UDP_Log("TEST07B: Model created\n");

    BrModelAdd(model);

    PS3_UDP_Log(
        "TEST07C: Model prepared=%p stored=%p\n",
        model->prepared, model->stored);

    object->model = model;
    object->material = material;
    object->render_style = BR_RSTYLE_FACES;

    BrPixelmapFill(back, 0x0000);
    BrPixelmapFill(depth, 0xFFFF);

    PS3_UDP_Log("TEST07D: Rendering scene\n");

    int old_origin_x = back->origin_x;
    int old_origin_y = back->origin_y;

    back->origin_x = back->width / 2;
    back->origin_y = back->height / 2;

    PS3_UDP_Log(
        "TEST07D: Render origin=%d,%d\n",
        back->origin_x, back->origin_y);

    BrRendererFrameBegin();
    BrZbSceneRender(world, camera, back, depth);
    BrRendererFrameEnd();

    back->origin_x = old_origin_x;
    back->origin_y = old_origin_y;

    PS3_UDP_Log("TEST07D: Scene render returned\n");

    BrPixelmapDoubleBuffer(screen, back);

    readback = BrPixelmapAllocate(
        BR_PMT_RGB_565, 640, 480, NULL, 0);

    if (!readback || !readback->pixels)
        goto cleanup;

    BrPixelmapCopy(readback, back);

    unsigned int green = 0;
    unsigned int black = 0;
    unsigned int other = 0;

    for (int y = 0; y < 480; ++y) {
        br_uint_16* row = (br_uint_16*)(
            (char*)readback->pixels +
            y * readback->row_bytes);

        for (int x = 0; x < 640; ++x) {
            if (row[x] == 0x07E0)
                ++green;
            else if (row[x] == 0x0000)
                ++black;
            else
                ++other;
        }
    }

    br_uint_16* centre_row = (br_uint_16*)(
        (char*)readback->pixels +
        240 * readback->row_bytes);

    br_uint_16 centre = centre_row[320];

    PS3_UDP_Log(
        "TEST07E: GREEN=%u BLACK=%u OTHER=%u CENTRE=%04x\n",
        green, black, other, (unsigned int)centre);

    if (green >= 30000 &&
        green <= 40000 &&
        black == 307200 - green &&
        other == 0 &&
        centre == 0x07E0) {

        PS3_UDP_Log("TEST07E: PASSED\n");
        result = 0;

    } else {
        PS3_UDP_Log("TEST07E: FAILED\n");
    }

    sysSleep(10);

cleanup:


    PS3_UDP_Log("TEST07F: Cleanup started\n");

    if (readback) {
        PS3_UDP_Log("TEST07F: Free readback BEGIN\n");
        BrPixelmapFree(readback);
        PS3_UDP_Log("TEST07F: Free readback OK\n");
    }

    if (object) {
        PS3_UDP_Log("TEST07F: Free object BEGIN\n");
        if (object->parent)
            BrActorRemove(object);
        BrActorFree(object);
        PS3_UDP_Log("TEST07F: Free object OK\n");
    }

    if (camera) {
        PS3_UDP_Log("TEST07F: Free camera BEGIN\n");
        if (camera->parent)
            BrActorRemove(camera);
        BrActorFree(camera);
        PS3_UDP_Log("TEST07F: Free camera OK\n");
    }

    if (world) {
        PS3_UDP_Log("TEST07F: Free world BEGIN\n");
        BrActorFree(world);
        PS3_UDP_Log("TEST07F: Free world OK\n");
    }

    if (model) {
        PS3_UDP_Log("TEST07F: ModelRemove BEGIN\n");
        BrModelRemove(model);
        PS3_UDP_Log("TEST07F: ModelRemove OK\n");

        PS3_UDP_Log("TEST07F: ModelFree BEGIN\n");
        BrModelFree(model);
        PS3_UDP_Log("TEST07F: ModelFree OK\n");
    }

    if (material) {
        PS3_UDP_Log("TEST07F: MaterialRemove BEGIN\n");
        BrMaterialRemove(material);
        PS3_UDP_Log("TEST07F: MaterialRemove OK\n");

        PS3_UDP_Log("TEST07F: MaterialFree BEGIN\n");
        BrMaterialFree(material);
        PS3_UDP_Log("TEST07F: MaterialFree OK\n");
    }

    if (renderer_started) {
        PS3_UDP_Log("TEST07F: RendererEnd BEGIN\n");
        BrRendererEnd();
        PS3_UDP_Log("TEST07F: RendererEnd OK\n");
    }

    PS3_UDP_Log("TEST07F: Finished result=%d\n", result);

    return result;
}


static int PS3_RSX_Texture_Test(
    br_pixelmap* screen,
    br_pixelmap* back,
    br_pixelmap* depth)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_actor* world = NULL;
    br_actor* camera = NULL;
    br_actor* object = NULL;
    br_model* model = NULL;
    br_material* material = NULL;
    br_pixelmap* readback = NULL;
    br_pixelmap* texture = NULL;
    int texture_registered = 0;
    int material_registered = 0;
    int model_registered = 0;

    int result = 1;
    int renderer_started = 0;

    PS3_UDP_Log("TEST09: Starting native RSX texture test\n");

    BrRendererBegin(back, NULL, NULL, NULL, 0);
    renderer_started = 1;

    PS3_UDP_Log("TEST09A: Renderer initialized\n");

    world = BrActorAllocate(BR_ACTOR_NONE, NULL);
    camera = BrActorAllocate(BR_ACTOR_CAMERA, NULL);
    object = BrActorAllocate(BR_ACTOR_MODEL, NULL);

    model = BrModelAllocate("RSX_TEST_TEXTURED_TRIANGLE", 3, 1);
    material = BrMaterialAllocate("RSX_TEST_TEXTURE_MATERIAL");

    if (!world || !camera || !object ||
        !model || !material)
        goto cleanup;

    BrActorAdd(world, camera);
    BrActorAdd(world, object);

    br_camera* cam = camera->type_data;

    cam->type = BR_CAMERA_PERSPECTIVE_FOV;
    cam->field_of_view = BR_ANGLE_DEG(60);
    cam->hither_z = BR_SCALAR(0.1);
    cam->yon_z = BR_SCALAR(100.0);
    cam->aspect = BR_SCALAR(640.0 / 480.0);

    BrVector3Set(&model->vertices[0].p,
        BR_SCALAR(-1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[1].p,
        BR_SCALAR(1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[2].p,
        BR_SCALAR(0.0),
        BR_SCALAR(1.0),
        BR_SCALAR(-3.0));

    for (int i = 0; i < 3; ++i) {
        model->vertices[i].red = 0;
        model->vertices[i].grn = 255;
        model->vertices[i].blu = 0;
    }

    material->colour = BR_COLOUR_RGB(0, 255, 0);
    material->opacity = 255;
    material->flags = BR_MATF_TWO_SIDED;


    texture = BrPixelmapAllocate(
        BR_PMT_RGB_565, 64, 64, NULL, 0);

    if (!texture || !texture->pixels)
        goto cleanup;

    texture->identifier = "RSX_TEST_TEXTURE_64";

    for (int y = 0; y < 64; ++y) {

        br_uint_16* row = (br_uint_16*)(
            (char*)texture->pixels +
            y * texture->row_bytes);

        for (int x = 0; x < 64; ++x) {

            if (y < 32)
                row[x] = x < 32 ? 0xF800 : 0x07E0;
            else
                row[x] = x < 32 ? 0x001F : 0xFFE0;
        }
    }

    BrMapAdd(texture);
    texture_registered = 1;

    PS3_UDP_Log(
        "TEST09B: Texture created stored=%p\n",
        texture->stored);

    if (!texture->stored)
        goto cleanup;

    material->colour_map = texture;
    material->colour = BR_COLOUR_RGB(255, 255, 255);

    model->vertices[0].map.v[0] = BR_SCALAR(0.0);
    model->vertices[0].map.v[1] = BR_SCALAR(1.0);

    model->vertices[1].map.v[0] = BR_SCALAR(1.0);
    model->vertices[1].map.v[1] = BR_SCALAR(1.0);

    model->vertices[2].map.v[0] = BR_SCALAR(0.5);
    model->vertices[2].map.v[1] = BR_SCALAR(0.0);

    BrMaterialAdd(material);
    material_registered = 1;


    model->faces[0].vertices[0] = 0;
    model->faces[0].vertices[1] = 1;
    model->faces[0].vertices[2] = 2;
    model->faces[0].smoothing = 1;
    model->faces[0].material = material;

    model->flags = BR_MODF_FACES_ONLY;

    PS3_UDP_Log("TEST09B: Model created\n");

    BrModelAdd(model);
    model_registered = 1;

    PS3_UDP_Log(
        "TEST09C: Model prepared=%p stored=%p\n",
        model->prepared, model->stored);

    object->model = model;
    object->material = material;
    object->render_style = BR_RSTYLE_FACES;

    BrPixelmapFill(back, 0x0000);
    BrPixelmapFill(depth, 0xFFFF);

    PS3_UDP_Log("TEST09D: Rendering scene\n");

    int old_origin_x = back->origin_x;
    int old_origin_y = back->origin_y;

    back->origin_x = back->width / 2;
    back->origin_y = back->height / 2;

    PS3_UDP_Log(
        "TEST09D: Render origin=%d,%d\n",
        back->origin_x, back->origin_y);

    BrRendererFrameBegin();
    BrZbSceneRender(world, camera, back, depth);
    BrRendererFrameEnd();

    back->origin_x = old_origin_x;
    back->origin_y = old_origin_y;

    PS3_UDP_Log("TEST09D: Scene render returned\n");

    BrPixelmapDoubleBuffer(screen, back);

    readback = BrPixelmapAllocate(
        BR_PMT_RGB_565, 640, 480, NULL, 0);

    if (!readback || !readback->pixels)
        goto cleanup;

    BrPixelmapCopy(readback, back);


    unsigned int red = 0;
    unsigned int green = 0;
    unsigned int blue = 0;
    unsigned int yellow = 0;
    unsigned int black = 0;
    unsigned int other = 0;

    for (int y = 0; y < 480; ++y) {

        br_uint_16* row = (br_uint_16*)(
            (char*)readback->pixels +
            y * readback->row_bytes);

        for (int x = 0; x < 640; ++x) {

            switch (row[x]) {
            case 0xF800: ++red; break;
            case 0x07E0: ++green; break;
            case 0x001F: ++blue; break;
            case 0xFFE0: ++yellow; break;
            case 0x0000: ++black; break;
            default: ++other; break;
            }
        }
    }

    unsigned int textured =
        red + green + blue + yellow;

    PS3_UDP_Log(
        "TEST09E: RED=%u GREEN=%u BLUE=%u YELLOW=%u\n",
        red, green, blue, yellow);

    PS3_UDP_Log(
        "TEST09E: TEXTURED=%u BLACK=%u OTHER=%u\n",
        textured, black, other);

    const int sample_x[] = {300, 340, 260, 380};
    const int sample_y[] = {180, 180, 300, 300};

    const br_uint_16 expected[] = {
        0xF800, 0x07E0, 0x001F, 0xFFE0
    };

    unsigned int uv_errors = 0;

    for (int i = 0; i < 4; ++i) {

        br_uint_16* row = (br_uint_16*)(
            (char*)readback->pixels +
            sample_y[i] * readback->row_bytes);

        br_uint_16 pixel = row[sample_x[i]];

        PS3_UDP_Log(
            "TEST09E: UV sample %d (%d,%d)=%04x expected=%04x\n",
            i, sample_x[i], sample_y[i],
            (unsigned int)pixel,
            (unsigned int)expected[i]);

        if (pixel != expected[i])
            ++uv_errors;
    }

    if (red > 1000 &&
        green > 1000 &&
        blue > 1000 &&
        yellow > 1000 &&
        textured >= 30000 &&
        textured <= 40000 &&
        black == 307200 - textured &&
        other == 0 &&
        uv_errors == 0) {

        PS3_UDP_Log("TEST09E: PASSED\n");
        result = 0;

    } else {
        PS3_UDP_Log(
            "TEST09E: FAILED UV_ERRORS=%u\n",
            uv_errors);
    }

    sysSleep(10);

cleanup:


    PS3_UDP_Log("TEST09F: Cleanup started\n");

    if (readback) {
        PS3_UDP_Log("TEST09F: Free readback BEGIN\n");
        BrPixelmapFree(readback);
        PS3_UDP_Log("TEST09F: Free readback OK\n");
    }

    if (object) {
        PS3_UDP_Log("TEST09F: Free object BEGIN\n");
        if (object->parent)
            BrActorRemove(object);
        BrActorFree(object);
        PS3_UDP_Log("TEST09F: Free object OK\n");
    }

    if (camera) {
        PS3_UDP_Log("TEST09F: Free camera BEGIN\n");
        if (camera->parent)
            BrActorRemove(camera);
        BrActorFree(camera);
        PS3_UDP_Log("TEST09F: Free camera OK\n");
    }

    if (world) {
        PS3_UDP_Log("TEST09F: Free world BEGIN\n");
        BrActorFree(world);
        PS3_UDP_Log("TEST09F: Free world OK\n");
    }

    if (model) {
        PS3_UDP_Log("TEST09F: ModelRemove BEGIN\n");
        if (model_registered)
            BrModelRemove(model);
        PS3_UDP_Log("TEST09F: ModelRemove OK\n");

        PS3_UDP_Log("TEST09F: ModelFree BEGIN\n");
        BrModelFree(model);
        PS3_UDP_Log("TEST09F: ModelFree OK\n");
    }

    if (material) {
        PS3_UDP_Log("TEST09F: MaterialRemove BEGIN\n");
        if (material_registered)
            BrMaterialRemove(material);
        PS3_UDP_Log("TEST09F: MaterialRemove OK\n");

        PS3_UDP_Log("TEST09F: MaterialFree BEGIN\n");
        BrMaterialFree(material);
        PS3_UDP_Log("TEST09F: MaterialFree OK\n");
    }


    if (texture) {

        PS3_UDP_Log("TEST09F: Texture cleanup BEGIN\n");

        if (texture_registered)
            BrMapRemove(texture);

        BrPixelmapFree(texture);

        PS3_UDP_Log("TEST09F: Texture cleanup OK\n");
    }

    if (renderer_started) {
        PS3_UDP_Log("TEST09F: RendererEnd BEGIN\n");
        BrRendererEnd();
        PS3_UDP_Log("TEST09F: RendererEnd OK\n");
    }

    PS3_UDP_Log("TEST09F: Finished result=%d\n", result);

    return result;
}




static int PS3_RSX_Modulation_Test(
    br_pixelmap* screen,
    br_pixelmap* back,
    br_pixelmap* depth)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_actor* world = NULL;
    br_actor* camera = NULL;
    br_actor* object = NULL;
    br_model* model = NULL;
    br_material* material = NULL;
    br_pixelmap* readback = NULL;
    br_pixelmap* texture = NULL;
    int texture_registered = 0;
    int material_registered = 0;
    int model_registered = 0;

    int result = 1;
    int renderer_started = 0;

    PS3_UDP_Log("TEST11: Starting native RSX texture test\n");

    BrRendererBegin(back, NULL, NULL, NULL, 0);
    renderer_started = 1;

    PS3_UDP_Log("TEST11A: Renderer initialized\n");

    world = BrActorAllocate(BR_ACTOR_NONE, NULL);
    camera = BrActorAllocate(BR_ACTOR_CAMERA, NULL);
    object = BrActorAllocate(BR_ACTOR_MODEL, NULL);

    model = BrModelAllocate("RSX_TEST_MODULATION_TRIANGLE", 3, 1);
    material = BrMaterialAllocate("RSX_TEST_MODULATION_MATERIAL");

    if (!world || !camera || !object ||
        !model || !material)
        goto cleanup;

    BrActorAdd(world, camera);
    BrActorAdd(world, object);

    br_camera* cam = camera->type_data;

    cam->type = BR_CAMERA_PERSPECTIVE_FOV;
    cam->field_of_view = BR_ANGLE_DEG(60);
    cam->hither_z = BR_SCALAR(0.1);
    cam->yon_z = BR_SCALAR(100.0);
    cam->aspect = BR_SCALAR(640.0 / 480.0);

    BrVector3Set(&model->vertices[0].p,
        BR_SCALAR(-1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[1].p,
        BR_SCALAR(1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[2].p,
        BR_SCALAR(0.0),
        BR_SCALAR(1.0),
        BR_SCALAR(-3.0));

    for (int i = 0; i < 3; ++i) {
        model->vertices[i].red = 0;
        model->vertices[i].grn = 255;
        model->vertices[i].blu = 0;
    }

    material->colour = BR_COLOUR_RGB(0, 255, 0);
    material->opacity = 255;
    material->flags = BR_MATF_TWO_SIDED;


    texture = BrPixelmapAllocate(
        BR_PMT_RGB_565, 64, 64, NULL, 0);

    if (!texture || !texture->pixels)
        goto cleanup;

    texture->identifier = "RSX_TEST_MODULATION_TEXTURE";

    for (int y = 0; y < 64; ++y) {

        br_uint_16* row = (br_uint_16*)(
            (char*)texture->pixels +
            y * texture->row_bytes);

        for (int x = 0; x < 64; ++x) {

            if (y < 32)
                row[x] = x < 32 ? 0xF800 : 0x07E0;
            else
                row[x] = x < 32 ? 0x001F : 0xFFE0;
        }
    }

    BrMapAdd(texture);
    texture_registered = 1;

    PS3_UDP_Log(
        "TEST11B: Texture created stored=%p\n",
        texture->stored);

    if (!texture->stored)
        goto cleanup;

    material->colour_map = texture;
    material->colour = BR_COLOUR_RGB(255, 255, 255);

    model->vertices[0].map.v[0] = BR_SCALAR(0.0);
    model->vertices[0].map.v[1] = BR_SCALAR(1.0);

    model->vertices[1].map.v[0] = BR_SCALAR(1.0);
    model->vertices[1].map.v[1] = BR_SCALAR(1.0);

    model->vertices[2].map.v[0] = BR_SCALAR(0.5);
    model->vertices[2].map.v[1] = BR_SCALAR(0.0);

    BrMaterialAdd(material);
    material_registered = 1;


    model->faces[0].vertices[0] = 0;
    model->faces[0].vertices[1] = 1;
    model->faces[0].vertices[2] = 2;
    model->faces[0].smoothing = 1;
    model->faces[0].material = material;

    model->flags = BR_MODF_FACES_ONLY |
                   BR_MODF_UPDATEABLE;

    PS3_UDP_Log("TEST11B: Model created\n");

    BrModelAdd(model);
    model_registered = 1;

    PS3_UDP_Log(
        "TEST11C: Model prepared=%p stored=%p\n",
        model->prepared, model->stored);

    object->model = model;
    object->material = material;
    object->render_style = BR_RSTYLE_FACES;


    readback = BrPixelmapAllocate(
        BR_PMT_RGB_565, 640, 480, NULL, 0);

    if (!readback || !readback->pixels ||
        !model->stored || !model->vertices)
        goto cleanup;

    const char* names[5] = {
        "11A", "11B", "11C", "11D", "11E"
    };

    const br_uint_16 texture_colours[5] = {
        0xFFFF, 0xF800, 0xFFFF, 0xFFFF, 0xF800
    };

    const br_uint_16 expected[5] = {
        0x07E0, 0x0000, 0x8410, 0x0000, 0xF800
    };

    const br_uint_16 background = 0xF81F;

    int failures = 0;

    for (int pass = 0; pass < 5; ++pass) {

        PS3_UDP_Log(
            "TEST%s: Starting\n", names[pass]);

        /*
         * Update texture contents.
         */
        for (int y = 0; y < 64; ++y) {

            br_uint_16* row = (br_uint_16*)(
                (char*)texture->pixels +
                y * texture->row_bytes);

            for (int x = 0; x < 64; ++x)
                row[x] = texture_colours[pass];
        }

        BrMapUpdate(texture, BR_MAPU_ALL);

        /*
         * Configure material.
         */
        material->flags = BR_MATF_TWO_SIDED;
        material->colour =
            BR_COLOUR_RGB(255, 255, 255);

        if (pass == 0 || pass == 1 || pass == 3)
            material->flags |= BR_MATF_PRELIT;

        if (pass == 3)
            material->flags |= BR_MATF_SMOOTH;

        if (pass == 2)
            material->colour =
                BR_COLOUR_RGB(128, 128, 128);

        BrMaterialUpdate(material, BR_MATU_ALL);

        /*
         * Uniform green vertex colour.
         */
        for (int i = 0; i < 3; ++i) {
            model->vertices[i].red = 0;
            model->vertices[i].grn = 255;
            model->vertices[i].blu = 0;
        }

        /*
         * RGB gradient:
         * bottom left = red
         * bottom right = green
         * top = blue
         */
        if (pass == 3) {

            model->vertices[0].red = 255;
            model->vertices[0].grn = 0;

            model->vertices[2].grn = 0;
            model->vertices[2].blu = 255;
        }

        BrModelUpdate(model, BR_MODU_VERTEX_COLOURS);

        if (!model->stored) {
            PS3_UDP_Log(
                "TEST%s: Geometry update FAILED\n",
                names[pass]);
            goto cleanup;
        }

        BrPixelmapFill(back, background);
        BrPixelmapFill(depth, 0xFFFF);

        int old_origin_x = back->origin_x;
        int old_origin_y = back->origin_y;

        back->origin_x = back->width / 2;
        back->origin_y = back->height / 2;

        BrRendererFrameBegin();
        BrZbSceneRender(world, camera, back, depth);
        BrRendererFrameEnd();

        back->origin_x = old_origin_x;
        back->origin_y = old_origin_y;

        BrPixelmapDoubleBuffer(screen, back);
        BrPixelmapCopy(readback, back);

        unsigned int covered = 0;
        unsigned int errors = 0;
        unsigned int mixed = 0;

        for (int y = 0; y < 480; ++y) {

            br_uint_16* row = (br_uint_16*)(
                (char*)readback->pixels +
                y * readback->row_bytes);

            for (int x = 0; x < 640; ++x) {

                br_uint_16 pixel = row[x];

                if (pixel == background)
                    continue;

                ++covered;

                if (pass != 3) {

                    if (pixel != expected[pass])
                        ++errors;

                } else {

                    unsigned r = (pixel >> 11) & 31;
                    unsigned g = (pixel >> 5) & 63;
                    unsigned b = pixel & 31;

                    if (r > 0 && g > 0 && b > 0)
                        ++mixed;
                }
            }
        }

        if (covered != 34638)
            ++errors;

        if (pass == 3) {

            const int sx[3] = {220, 420, 320};
            const int sy[3] = {330, 330, 120};

            for (int i = 0; i < 3; ++i) {

                br_uint_16* row = (br_uint_16*)(
                    (char*)readback->pixels +
                    sy[i] * readback->row_bytes);

                br_uint_16 pixel = row[sx[i]];

                unsigned r = ((pixel >> 11) & 31) * 2;
                unsigned g = (pixel >> 5) & 63;
                unsigned b = (pixel & 31) * 2;

                PS3_UDP_Log(
                    "TEST11D: SAMPLE%d=%04x R=%u G=%u B=%u\n",
                    i, (unsigned)pixel, r, g, b);

                if (pixel == background)
                    ++errors;

                else if (i == 0 && !(r > g && r > b))
                    ++errors;

                else if (i == 1 && !(g > r && g > b))
                    ++errors;

                else if (i == 2 && !(b > r && b > g))
                    ++errors;
            }

            if (mixed < 20000)
                ++errors;
        }

        br_uint_16* centre_row = (br_uint_16*)(
            (char*)readback->pixels +
            240 * readback->row_bytes);

        PS3_UDP_Log(
            "TEST%s: COVERED=%u CENTRE=%04x MIXED=%u ERRORS=%u %s\n",
            names[pass],
            covered,
            (unsigned)centre_row[320],
            mixed,
            errors,
            errors ? "FAILED" : "PASSED");

        if (errors)
            ++failures;

        sysSleep(3);
    }

    result = failures ? 1 : 0;

    PS3_UDP_Log(
        "TEST11: Total tests=5 failed=%d\n",
        failures);

cleanup:


    PS3_UDP_Log("TEST11F: Cleanup started\n");

    if (readback) {
        PS3_UDP_Log("TEST11F: Free readback BEGIN\n");
        BrPixelmapFree(readback);
        PS3_UDP_Log("TEST11F: Free readback OK\n");
    }

    if (object) {
        PS3_UDP_Log("TEST11F: Free object BEGIN\n");
        if (object->parent)
            BrActorRemove(object);
        BrActorFree(object);
        PS3_UDP_Log("TEST11F: Free object OK\n");
    }

    if (camera) {
        PS3_UDP_Log("TEST11F: Free camera BEGIN\n");
        if (camera->parent)
            BrActorRemove(camera);
        BrActorFree(camera);
        PS3_UDP_Log("TEST11F: Free camera OK\n");
    }

    if (world) {
        PS3_UDP_Log("TEST11F: Free world BEGIN\n");
        BrActorFree(world);
        PS3_UDP_Log("TEST11F: Free world OK\n");
    }

    if (model) {
        PS3_UDP_Log("TEST11F: ModelRemove BEGIN\n");
        if (model_registered)
            BrModelRemove(model);
        PS3_UDP_Log("TEST11F: ModelRemove OK\n");

        PS3_UDP_Log("TEST11F: ModelFree BEGIN\n");
        BrModelFree(model);
        PS3_UDP_Log("TEST11F: ModelFree OK\n");
    }

    if (material) {
        PS3_UDP_Log("TEST11F: MaterialRemove BEGIN\n");
        if (material_registered)
            BrMaterialRemove(material);
        PS3_UDP_Log("TEST11F: MaterialRemove OK\n");

        PS3_UDP_Log("TEST11F: MaterialFree BEGIN\n");
        BrMaterialFree(material);
        PS3_UDP_Log("TEST11F: MaterialFree OK\n");
    }


    if (texture) {

        PS3_UDP_Log("TEST11F: Texture cleanup BEGIN\n");

        if (texture_registered)
            BrMapRemove(texture);

        BrPixelmapFree(texture);

        PS3_UDP_Log("TEST11F: Texture cleanup OK\n");
    }

    if (renderer_started) {
        PS3_UDP_Log("TEST11F: RendererEnd BEGIN\n");
        BrRendererEnd();
        PS3_UDP_Log("TEST11F: RendererEnd OK\n");
    }

    PS3_UDP_Log("TEST11F: Finished result=%d\n", result);

    return result;
}



static int PS3_RSX_Test10_Check(
    const char* name,
    br_pixelmap* screen,
    br_pixelmap* back,
    br_pixelmap* depth,
    br_pixelmap* readback,
    br_actor* world,
    br_actor* camera,
    const br_uint_16 expected[4])
{
    extern void PS3_UDP_Log(const char*, ...);

    PS3_UDP_Log("TEST10: Starting %s\n", name);

    BrPixelmapFill(back, 0x0000);
    BrPixelmapFill(depth, 0xFFFF);

    int old_origin_x = back->origin_x;
    int old_origin_y = back->origin_y;

    back->origin_x = back->width / 2;
    back->origin_y = back->height / 2;

    BrRendererFrameBegin();
    BrZbSceneRender(world, camera, back, depth);
    BrRendererFrameEnd();

    back->origin_x = old_origin_x;
    back->origin_y = old_origin_y;

    BrPixelmapDoubleBuffer(screen, back);
    BrPixelmapCopy(readback, back);

    unsigned int counts[4] = {0, 0, 0, 0};
    unsigned int black = 0;
    unsigned int other = 0;

    for (int y = 0; y < 480; ++y) {

        const br_uint_16* row =
            (const br_uint_16*)(
                (const char*)readback->pixels +
                y * readback->row_bytes);

        for (int x = 0; x < 640; ++x) {

            br_uint_16 pixel = row[x];

            if (pixel == 0) {
                ++black;
                continue;
            }

            int found = 0;

            for (int i = 0; i < 4; ++i) {

                if (pixel == expected[i]) {
                    ++counts[i];
                    found = 1;
                    break;
                }
            }

            if (!found)
                ++other;
        }
    }

    const unsigned int expected_counts[4] = {
        4319, 4319, 13000, 13000
    };

    const int sample_x[4] = {
        300, 340, 260, 380
    };

    const int sample_y[4] = {
        180, 180, 300, 300
    };

    unsigned int errors = 0;

    for (int i = 0; i < 4; ++i) {

        const br_uint_16* row =
            (const br_uint_16*)(
                (const char*)readback->pixels +
                sample_y[i] * readback->row_bytes);

        br_uint_16 pixel = row[sample_x[i]];

        PS3_UDP_Log(
            "TEST10 %s: UV%d=%04x expected=%04x "
            "count=%u expected_count=%u\n",
            name, i,
            (unsigned int)pixel,
            (unsigned int)expected[i],
            counts[i],
            expected_counts[i]);

        if (pixel != expected[i])
            ++errors;

        if (counts[i] != expected_counts[i])
            ++errors;
    }

    if (black != 272562)
        ++errors;

    if (other != 0)
        ++errors;

    PS3_UDP_Log(
        "TEST10 %s: BLACK=%u OTHER=%u ERRORS=%u %s\n",
        name, black, other, errors,
        errors ? "FAILED" : "PASSED");

    sysSleep(3);

    return errors ? 1 : 0;
}



static void PS3_RSX_Test10_SetPalette(
    br_pixelmap* palette,
    const br_uint_16 colours[4])
{
    for (int i = 0; i < 4; ++i) {

        br_uint_16 c = colours[i];

        unsigned int r = (c >> 11) & 31;
        unsigned int g = (c >> 5) & 63;
        unsigned int b = c & 31;

        r = (r << 3) | (r >> 2);
        g = (g << 2) | (g >> 4);
        b = (b << 3) | (b >> 2);

        br_colour entry = BR_COLOUR_RGB(r, g, b);

        memcpy(
            (char*)palette->pixels +
            (i + 1) * palette->row_bytes,
            &entry, sizeof(entry));
    }
}


static int PS3_RSX_Indexed_Texture_Test(
    br_pixelmap* screen,
    br_pixelmap* back,
    br_pixelmap* depth)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_actor* world = NULL;
    br_actor* camera = NULL;
    br_actor* object = NULL;
    br_model* model = NULL;
    br_material* material = NULL;
    br_pixelmap* readback = NULL;
    br_pixelmap* texture = NULL;
    br_pixelmap* palette = NULL;

    int texture_registered = 0;
    int material_registered = 0;
    int model_registered = 0;

    int result = 1;
    int renderer_started = 0;

    PS3_UDP_Log("TEST10: Starting native RSX texture test\n");

    BrRendererBegin(back, NULL, NULL, NULL, 0);
    renderer_started = 1;

    PS3_UDP_Log("TEST10A: Renderer initialized\n");

    world = BrActorAllocate(BR_ACTOR_NONE, NULL);
    camera = BrActorAllocate(BR_ACTOR_CAMERA, NULL);
    object = BrActorAllocate(BR_ACTOR_MODEL, NULL);

    model = BrModelAllocate("RSX_TEST_TEXTURED_TRIANGLE", 3, 1);
    material = BrMaterialAllocate("RSX_TEST_TEXTURE_MATERIAL");

    if (!world || !camera || !object ||
        !model || !material)
        goto cleanup;

    BrActorAdd(world, camera);
    BrActorAdd(world, object);

    br_camera* cam = camera->type_data;

    cam->type = BR_CAMERA_PERSPECTIVE_FOV;
    cam->field_of_view = BR_ANGLE_DEG(60);
    cam->hither_z = BR_SCALAR(0.1);
    cam->yon_z = BR_SCALAR(100.0);
    cam->aspect = BR_SCALAR(640.0 / 480.0);

    BrVector3Set(&model->vertices[0].p,
        BR_SCALAR(-1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[1].p,
        BR_SCALAR(1.0),
        BR_SCALAR(-0.8),
        BR_SCALAR(-3.0));

    BrVector3Set(&model->vertices[2].p,
        BR_SCALAR(0.0),
        BR_SCALAR(1.0),
        BR_SCALAR(-3.0));

    for (int i = 0; i < 3; ++i) {
        model->vertices[i].red = 0;
        model->vertices[i].grn = 255;
        model->vertices[i].blu = 0;
    }

    material->colour = BR_COLOUR_RGB(0, 255, 0);
    material->opacity = 255;
    material->flags = BR_MATF_TWO_SIDED;



    texture = BrPixelmapAllocate(
        BR_PMT_INDEX_8, 64, 64, NULL, 0);

    palette = BrPixelmapAllocate(
        BR_PMT_RGBX_888, 1, 256, NULL, 0);

    if (!texture || !texture->pixels ||
        !palette || !palette->pixels)
        goto cleanup;

    texture->identifier = "RSX_TEST_INDEX8_64";
    texture->map = NULL;

    for (int i = 0; i < 256; ++i) {

        br_colour c = BR_COLOUR_RGB(0, 0, 0);

        memcpy(
            (char*)palette->pixels +
            i * palette->row_bytes,
            &c, sizeof(c));
    }

    for (int y = 0; y < 64; ++y) {

        unsigned char* row =
            (unsigned char*)texture->pixels +
            y * texture->row_bytes;

        for (int x = 0; x < 64; ++x)
            row[x] = 1 + (x >= 32) + 2 * (y >= 32);
    }

    BrPixelmapPaletteEntrySet(
        screen, 1, BR_COLOUR_RGB(255, 0, 0));

    BrPixelmapPaletteEntrySet(
        screen, 2, BR_COLOUR_RGB(0, 255, 0));

    BrPixelmapPaletteEntrySet(
        screen, 3, BR_COLOUR_RGB(0, 0, 255));

    BrPixelmapPaletteEntrySet(
        screen, 4, BR_COLOUR_RGB(255, 255, 0));

    BrMapAdd(texture);
    texture_registered = 1;

    PS3_UDP_Log(
        "TEST10B: Texture created stored=%p\n",
        texture->stored);

    if (!texture->stored)
        goto cleanup;

    material->colour_map = texture;
    material->colour = BR_COLOUR_RGB(255, 255, 255);

    model->vertices[0].map.v[0] = BR_SCALAR(0.0);
    model->vertices[0].map.v[1] = BR_SCALAR(1.0);

    model->vertices[1].map.v[0] = BR_SCALAR(1.0);
    model->vertices[1].map.v[1] = BR_SCALAR(1.0);

    model->vertices[2].map.v[0] = BR_SCALAR(0.5);
    model->vertices[2].map.v[1] = BR_SCALAR(0.0);

    BrMaterialAdd(material);
    material_registered = 1;


    model->faces[0].vertices[0] = 0;
    model->faces[0].vertices[1] = 1;
    model->faces[0].vertices[2] = 2;
    model->faces[0].smoothing = 1;
    model->faces[0].material = material;

    model->flags = BR_MODF_FACES_ONLY;

    PS3_UDP_Log("TEST10B: Model created\n");

    BrModelAdd(model);
    model_registered = 1;

    PS3_UDP_Log(
        "TEST10C: Model prepared=%p stored=%p\n",
        model->prepared, model->stored);

    object->model = model;
    object->material = material;
    object->render_style = BR_RSTYLE_FACES;


    readback = BrPixelmapAllocate(
        BR_PMT_RGB_565, 640, 480, NULL, 0);

    if (!readback || !readback->pixels)
        goto cleanup;

    const br_uint_16 colours_a[4] = {
        0xF800, 0x07E0, 0x001F, 0xFFE0
    };

    const br_uint_16 colours_b[4] = {
        0x07FF, 0xF81F, 0xFFFF, 0xF800
    };

    const br_uint_16 colours_c[4] = {
        0xFFE0, 0x001F, 0x07E0, 0xF800
    };

    const br_uint_16 colours_d[4] = {
        0x001F, 0xFFE0, 0xF800, 0x07E0
    };

    const br_uint_16 colours_e[4] = {
        0xFFFF, 0x07FF, 0xF800, 0xF81F
    };

    int failures = 0;

    /*
     * TEST10A: Global CLUT.
     */
    failures += PS3_RSX_Test10_Check(
        "10A GLOBAL CLUT",
        screen, back, depth, readback,
        world, camera, colours_a);

    /*
     * TEST10B: Individual texture palette.
     */
    PS3_RSX_Test10_SetPalette(palette, colours_b);

    texture->map = palette;

    BrMapUpdate(texture, BR_MAPU_ALL);

    failures += PS3_RSX_Test10_Check(
        "10B PRIVATE PALETTE",
        screen, back, depth, readback,
        world, camera, colours_b);

    /*
     * TEST10C: Return to global CLUT.
     *
     * Update once to select the global palette,
     * then change CLUT without BrMapUpdate.
     */
    texture->map = NULL;

    BrMapUpdate(texture, BR_MAPU_ALL);

    BrPixelmapPaletteEntrySet(
        screen, 1, BR_COLOUR_RGB(255, 255, 0));

    BrPixelmapPaletteEntrySet(
        screen, 2, BR_COLOUR_RGB(0, 0, 255));

    BrPixelmapPaletteEntrySet(
        screen, 3, BR_COLOUR_RGB(0, 255, 0));

    BrPixelmapPaletteEntrySet(
        screen, 4, BR_COLOUR_RGB(255, 0, 0));

    failures += PS3_RSX_Test10_Check(
        "10C CLUT REVISION",
        screen, back, depth, readback,
        world, camera, colours_c);

    /*
     * TEST10D: Modify texture indices.
     */
    for (int y = 0; y < 64; ++y) {

        unsigned char* row =
            (unsigned char*)texture->pixels +
            y * texture->row_bytes;

        for (int x = 0; x < 64; ++x)
            row[x] = 1 + (x < 32) + 2 * (y >= 32);
    }

    BrMapUpdate(texture, BR_MAPU_ALL);

    failures += PS3_RSX_Test10_Check(
        "10D INDEX UPDATE",
        screen, back, depth, readback,
        world, camera, colours_d);

    /*
     * Restore original index layout.
     */
    for (int y = 0; y < 64; ++y) {

        unsigned char* row =
            (unsigned char*)texture->pixels +
            y * texture->row_bytes;

        for (int x = 0; x < 64; ++x)
            row[x] = 1 + (x >= 32) + 2 * (y >= 32);
    }

    /*
     * TEST10E: Modify existing private palette.
     */
    texture->map = palette;

    PS3_RSX_Test10_SetPalette(palette, colours_b);
    BrMapUpdate(texture, BR_MAPU_ALL);

    PS3_RSX_Test10_SetPalette(palette, colours_e);
    BrMapUpdate(texture, BR_MAPU_ALL);

    failures += PS3_RSX_Test10_Check(
        "10E PALETTE UPDATE",
        screen, back, depth, readback,
        world, camera, colours_e);

    /*
     * TEST10 CLEANUP: Release and recreate stored texture.
     *
     * Detach material before freeing stored buffer.
     */
    material->colour_map = NULL;
    BrMaterialUpdate(material, BR_MATU_ALL);

    BrMapRemove(texture);
    texture_registered = 0;

    PS3_RSX_Test10_SetPalette(palette, colours_a);

    BrMapAdd(texture);
    texture_registered = 1;

    if (!texture->stored) {

        PS3_UDP_Log(
            "TEST10 10F: Reallocation FAILED\n");

        goto cleanup;
    }

    material->colour_map = texture;

    BrMaterialUpdate(material, BR_MATU_ALL);

    failures += PS3_RSX_Test10_Check(
        "10F REALLOCATION",
        screen, back, depth, readback,
        world, camera, colours_a);

    PS3_UDP_Log(
        "TEST10: Total tests=6 failed=%d\n",
        failures);

    result = failures ? 1 : 0;


cleanup:


    PS3_UDP_Log("TEST10 CLEANUP: Cleanup started\n");

    if (readback) {
        PS3_UDP_Log("TEST10 CLEANUP: Free readback BEGIN\n");
        BrPixelmapFree(readback);
        PS3_UDP_Log("TEST10 CLEANUP: Free readback OK\n");
    }

    if (object) {
        PS3_UDP_Log("TEST10 CLEANUP: Free object BEGIN\n");
        if (object->parent)
            BrActorRemove(object);
        BrActorFree(object);
        PS3_UDP_Log("TEST10 CLEANUP: Free object OK\n");
    }

    if (camera) {
        PS3_UDP_Log("TEST10 CLEANUP: Free camera BEGIN\n");
        if (camera->parent)
            BrActorRemove(camera);
        BrActorFree(camera);
        PS3_UDP_Log("TEST10 CLEANUP: Free camera OK\n");
    }

    if (world) {
        PS3_UDP_Log("TEST10 CLEANUP: Free world BEGIN\n");
        BrActorFree(world);
        PS3_UDP_Log("TEST10 CLEANUP: Free world OK\n");
    }

    if (model) {
        PS3_UDP_Log("TEST10 CLEANUP: ModelRemove BEGIN\n");
        if (model_registered)
            BrModelRemove(model);
        PS3_UDP_Log("TEST10 CLEANUP: ModelRemove OK\n");

        PS3_UDP_Log("TEST10 CLEANUP: ModelFree BEGIN\n");
        BrModelFree(model);
        PS3_UDP_Log("TEST10 CLEANUP: ModelFree OK\n");
    }

    if (material) {
        PS3_UDP_Log("TEST10 CLEANUP: MaterialRemove BEGIN\n");
        if (material_registered)
            BrMaterialRemove(material);
        PS3_UDP_Log("TEST10 CLEANUP: MaterialRemove OK\n");

        PS3_UDP_Log("TEST10 CLEANUP: MaterialFree BEGIN\n");
        BrMaterialFree(material);
        PS3_UDP_Log("TEST10 CLEANUP: MaterialFree OK\n");
    }


    if (texture) {

        PS3_UDP_Log("TEST10 CLEANUP: Texture cleanup BEGIN\n");

        if (texture_registered)
            BrMapRemove(texture);

        BrPixelmapFree(texture);

        PS3_UDP_Log("TEST10 CLEANUP: Texture cleanup OK\n");
    }

    if (palette) {
        BrPixelmapFree(palette);
        palette = NULL;
    }

    if (renderer_started) {
        PS3_UDP_Log("TEST10 CLEANUP: RendererEnd BEGIN\n");
        BrRendererEnd();
        PS3_UDP_Log("TEST10 CLEANUP: RendererEnd OK\n");
    }

    PS3_UDP_Log("TEST10 CLEANUP: Finished result=%d\n", result);

    return result;
}



static int PS3_RSX_Depth_Test(
    br_pixelmap* screen,
    br_pixelmap* back,
    br_pixelmap* depth)
{
    extern void PS3_UDP_Log(const char*, ...);

    br_actor* world = NULL;
    br_actor* camera = NULL;
    br_actor* objects[2] = {NULL, NULL};
    br_model* models[2] = {NULL, NULL};
    br_material* materials[2] = {NULL, NULL};
    br_pixelmap* images[3] = {NULL, NULL, NULL};

    int model_added[2] = {0, 0};
    int material_added[2] = {0, 0};

    int result = 1;
    int renderer_started = 0;

    int old_origin_x = back->origin_x;
    int old_origin_y = back->origin_y;

    PS3_UDP_Log("TEST08: Hardware Z-buffer test started\n");

    BrRendererBegin(back, NULL, NULL, NULL, 0);
    renderer_started = 1;

    world = BrActorAllocate(BR_ACTOR_NONE, NULL);
    camera = BrActorAllocate(BR_ACTOR_CAMERA, NULL);

    if (!world || !camera)
        goto cleanup;

    BrActorAdd(world, camera);

    br_camera* cam = camera->type_data;

    cam->type = BR_CAMERA_PERSPECTIVE_FOV;
    cam->field_of_view = BR_ANGLE_DEG(60);
    cam->hither_z = BR_SCALAR(0.1);
    cam->yon_z = BR_SCALAR(100.0);
    cam->aspect = BR_SCALAR(640.0 / 480.0);

    for (int i = 0; i < 2; ++i) {

        objects[i] = BrActorAllocate(
            BR_ACTOR_MODEL, NULL);

        models[i] = BrModelAllocate(
            i == 0 ? "RSX_DEPTH_FAR" : "RSX_DEPTH_NEAR",
            3, 1);

        materials[i] = BrMaterialAllocate(
            i == 0 ? "RSX_DEPTH_RED" : "RSX_DEPTH_GREEN");

        if (!objects[i] || !models[i] || !materials[i])
            goto cleanup;

        float z = i == 0 ? -5.0f : -3.0f;
        float cx = i == 0 ? -0.65f : 0.35f;

        BrVector3Set(&models[i]->vertices[0].p,
            BR_SCALAR(cx - 1.0f),
            BR_SCALAR(-0.8f),
            BR_SCALAR(z));

        BrVector3Set(&models[i]->vertices[1].p,
            BR_SCALAR(cx + 1.0f),
            BR_SCALAR(-0.8f),
            BR_SCALAR(z));

        BrVector3Set(&models[i]->vertices[2].p,
            BR_SCALAR(cx),
            BR_SCALAR(1.0f),
            BR_SCALAR(z));

        for (int v = 0; v < 3; ++v) {
            models[i]->vertices[v].red =
                i == 0 ? 255 : 0;

            models[i]->vertices[v].grn =
                i == 0 ? 0 : 255;

            models[i]->vertices[v].blu = 0;
        }

        materials[i]->colour =
            i == 0
            ? BR_COLOUR_RGB(255, 0, 0)
            : BR_COLOUR_RGB(0, 255, 0);

        materials[i]->opacity = 255;

        materials[i]->flags =
            BR_MATF_PRELIT | BR_MATF_TWO_SIDED;

        BrMaterialAdd(materials[i]);
        material_added[i] = 1;

        models[i]->faces[0].vertices[0] = 0;
        models[i]->faces[0].vertices[1] = 1;
        models[i]->faces[0].vertices[2] = 2;
        models[i]->faces[0].smoothing = 1;
        models[i]->faces[0].material = materials[i];

        models[i]->flags = BR_MODF_FACES_ONLY;

        BrModelAdd(models[i]);
        model_added[i] = 1;

        objects[i]->model = models[i];
        objects[i]->material = materials[i];
        objects[i]->render_style = BR_RSTYLE_FACES;

        BrActorAdd(world, objects[i]);

        PS3_UDP_Log(
            "TEST08: Model %d prepared=%p stored=%p\n",
            i, models[i]->prepared, models[i]->stored);

        if (!models[i]->prepared || !models[i]->stored)
            goto cleanup;
    }

    for (int i = 0; i < 3; ++i) {

        images[i] = BrPixelmapAllocate(
            BR_PMT_RGB_565, 640, 480, NULL, 0);

        if (!images[i] || !images[i]->pixels)
            goto cleanup;
    }

    for (int pass = 0; pass < 3; ++pass) {

        back->origin_x = old_origin_x;
        back->origin_y = old_origin_y;

        BrPixelmapFill(back, 0x0000);
        BrPixelmapFill(depth, 0xFFFF);

        back->origin_x = back->width / 2;
        back->origin_y = back->height / 2;

        BrRendererFrameBegin();

        BrZbSceneRenderBegin(
            world, camera, back, depth);

        if (pass == 0) {

            PS3_UDP_Log("TEST08A: FAR -> NEAR\n");

            BrZbSceneRenderAdd(objects[0]);
            BrZbSceneRenderAdd(objects[1]);

        } else if (pass == 1) {

            PS3_UDP_Log("TEST08B: NEAR -> FAR\n");

            BrZbSceneRenderAdd(objects[1]);
            BrZbSceneRenderAdd(objects[0]);

        } else {

            PS3_UDP_Log("TEST08C: CLEAR -> FAR ONLY\n");

            BrZbSceneRenderAdd(objects[0]);
        }

        BrZbSceneRenderEnd();
        BrRendererFrameEnd();

        back->origin_x = old_origin_x;
        back->origin_y = old_origin_y;

        BrPixelmapDoubleBuffer(screen, back);
        BrPixelmapCopy(images[pass], back);

        PS3_UDP_Log(
            "TEST08: Pass %d readback completed\n",
            pass);

        sysSleep(5);
    }

    unsigned red[3] = {0, 0, 0};
    unsigned green[3] = {0, 0, 0};
    unsigned black[3] = {0, 0, 0};
    unsigned other[3] = {0, 0, 0};

    unsigned differences = 0;
    unsigned overlap = 0;
    unsigned overlap_errors = 0;
    unsigned far_errors = 0;

    for (int y = 0; y < 480; ++y) {

        br_uint_16* rows[3];

        for (int i = 0; i < 3; ++i) {

            rows[i] = (br_uint_16*)(
                (char*)images[i]->pixels +
                y * images[i]->row_bytes);
        }

        for (int x = 0; x < 640; ++x) {

            for (int i = 0; i < 3; ++i) {

                br_uint_16 c = rows[i][x];

                if (c == 0xF800)
                    ++red[i];
                else if (c == 0x07E0)
                    ++green[i];
                else if (c == 0x0000)
                    ++black[i];
                else
                    ++other[i];
            }

            if (rows[0][x] != rows[1][x])
                ++differences;

            if (rows[2][x] == 0xF800) {

                if (rows[0][x] == 0x07E0) {

                    ++overlap;

                    if (rows[1][x] != 0x07E0)
                        ++overlap_errors;

                } else if (rows[0][x] != 0xF800) {

                    ++far_errors;
                }

            } else if (rows[0][x] == 0xF800 ||
                       rows[1][x] == 0xF800) {

                ++far_errors;
            }
        }
    }

    for (int i = 0; i < 3; ++i) {

        PS3_UDP_Log(
            "TEST08%c: RED=%u GREEN=%u BLACK=%u OTHER=%u\n",
            'A' + i,
            red[i], green[i], black[i], other[i]);
    }

    PS3_UDP_Log(
        "TEST08: Compared=307200 differences=%u\n",
        differences);

    PS3_UDP_Log(
        "TEST08: Overlap=%u overlap_errors=%u far_errors=%u\n",
        overlap, overlap_errors, far_errors);

    int pass_a =
        red[0] > 1000 &&
        green[0] >= 30000 &&
        green[0] <= 40000 &&
        other[0] == 0 &&
        overlap > 1000;

    int pass_b =
        differences == 0 &&
        overlap_errors == 0 &&
        other[1] == 0;

    int pass_c =
        red[2] >= 11000 &&
        red[2] <= 14000 &&
        green[2] == 0 &&
        other[2] == 0 &&
        far_errors == 0 &&
        red[2] == red[0] + overlap;

    PS3_UDP_Log("TEST08A: %s\n",
        pass_a ? "PASSED" : "FAILED");

    PS3_UDP_Log("TEST08B: %s\n",
        pass_b ? "PASSED" : "FAILED");

    PS3_UDP_Log("TEST08C: %s\n",
        pass_c ? "PASSED" : "FAILED");

    result = !(pass_a && pass_b && pass_c);

cleanup:

    back->origin_x = old_origin_x;
    back->origin_y = old_origin_y;

    PS3_UDP_Log("TEST08: Cleanup started\n");

    for (int i = 0; i < 3; ++i) {
        if (images[i])
            BrPixelmapFree(images[i]);
    }

    for (int i = 0; i < 2; ++i) {

        if (objects[i]) {

            if (objects[i]->parent)
                BrActorRemove(objects[i]);

            BrActorFree(objects[i]);
        }
    }

    if (camera) {

        if (camera->parent)
            BrActorRemove(camera);

        BrActorFree(camera);
    }

    if (world)
        BrActorFree(world);

    for (int i = 0; i < 2; ++i) {

        if (models[i]) {

            if (model_added[i])
                BrModelRemove(models[i]);

            BrModelFree(models[i]);
        }

        if (materials[i]) {

            if (material_added[i])
                BrMaterialRemove(materials[i]);

            BrMaterialFree(materials[i]);
        }
    }

    if (renderer_started)
        BrRendererEnd();

    PS3_UDP_Log(
        "TEST08: Finished result=%d\n", result);

    return result;
}

static int PS3_RSX_2D_Test(void)
{
    extern void PS3_UDP_Log(const char*, ...);

    struct br_device* BR_EXPORT BrDrv1RSXBegin(char* arguments);

    br_pixelmap* screen = NULL;
    br_pixelmap* back = NULL;
    br_pixelmap* depth = NULL;

    int result = 1;
    br_error err;

    PS3_UDP_Log("RSXTEST: Starting BRender 2D test\n");

    err = BrV1dbBeginWrapper_Float();

    PS3_UDP_Log("RSXTEST: BRender init = %d\n", (int)err);

    if (err != BRE_OK)
        return 1;

    err = BrDevAddStatic(NULL, BrDrv1RSXBegin, NULL);

    PS3_UDP_Log("RSXTEST: Register driver = %d\n", (int)err);

    if (err != BRE_OK)
        goto cleanup;

    err = BrDevBeginVar(
        &screen,
        "rsxrend",
        BRT_WIDTH_I32, 640,
        BRT_HEIGHT_I32, 480,
        BRT_PIXEL_TYPE_U8, BR_PMT_RGB_565,
        BR_NULL_TOKEN);

    PS3_UDP_Log("RSXTEST: Create screen = %d\n", (int)err);

    if (err != BRE_OK || !screen)
        goto cleanup;

    back = BrPixelmapMatch(screen, BR_PMMATCH_OFFSCREEN);

    if (!back) {
        PS3_UDP_Log("RSXTEST: Backbuffer FAILED\n");
        goto cleanup;
    }

    PS3_UDP_Log("RSXTEST: Backbuffer OK\n");

    depth = BrPixelmapMatch(back, BR_PMMATCH_DEPTH_16);

    if (!depth) {
        PS3_UDP_Log("RSXTEST: Depth buffer FAILED\n");
        goto cleanup;
    }

    PS3_UDP_Log("RSXTEST: Depth buffer OK\n");

    BrPixelmapFill(depth, 0xFFFF);
    BrPixelmapFill(back, 0x0000);

    BrPixelmapRectangleFill(back, 20, 20, 180, 200, 0xF800);
    BrPixelmapRectangleFill(back, 230, 20, 180, 200, 0x07E0);
    BrPixelmapRectangleFill(back, 440, 20, 180, 200, 0x001F);

    BrPixelmapRectangleFill(back, 20, 260, 180, 200, 0xFFE0);
    BrPixelmapRectangleFill(back, 230, 260, 180, 200, 0x07FF);
    BrPixelmapRectangleFill(back, 440, 260, 180, 200, 0xF81F);

    PS3_UDP_Log("RSXTEST: RectangleFill completed\n");

    int transfer_result = PS3_RSX_Transfer_Test(back);
    int gpu_copy_result = PS3_RSX_GPU_Copy_Test(screen, back);
    int palette_result = PS3_RSX_Palette_Test(screen, back);
    int hud_result = PS3_RSX_HUD_Test(screen, back);
    int sub_result = PS3_RSX_Subpixelmap_Test(screen, back);

    BrPixelmapFill(back, 0x0000);

    BrPixelmapRectangleFill(back, 20, 20, 180, 200, 0xF800);
    BrPixelmapRectangleFill(back, 230, 20, 180, 200, 0x07E0);
    BrPixelmapRectangleFill(back, 440, 20, 180, 200, 0x001F);

    BrPixelmapRectangleFill(back, 20, 260, 180, 200, 0xFFE0);
    BrPixelmapRectangleFill(back, 230, 260, 180, 200, 0x07FF);
    BrPixelmapRectangleFill(back, 440, 260, 180, 200, 0xF81F);

    BrPixelmapDoubleBuffer(screen, back);

    PS3_UDP_Log("RSXTEST: DoubleBuffer completed\n");
    PS3_UDP_Log("RSXTEST: Displaying test for 30 seconds\n");

    sysSleep(30);

    result = transfer_result ||
             gpu_copy_result ||
             palette_result ||
             hud_result ||
             sub_result;

    int native_3d_result =
        PS3_RSX_3D_Test(screen, back, depth);

    result = result || native_3d_result;

    if (native_3d_result == 0) {

        int depth_result =
            PS3_RSX_Depth_Test(screen, back, depth);

        result = result || depth_result;

        if (depth_result == 0) {

            int texture_result =
                PS3_RSX_Texture_Test(screen, back, depth);

            result = result || texture_result;

            if (texture_result == 0) {

                int indexed_result =
                    PS3_RSX_Indexed_Texture_Test(
                        screen, back, depth);

                result = result || indexed_result;

                if (indexed_result == 0) {

                    int modulation_result =
                        PS3_RSX_Modulation_Test(
                            screen, back, depth);

                    result = result || modulation_result;
                }
            }
        }
    }

cleanup:

    PS3_UDP_Log("RSXTEST: Cleanup started\n");

    if (depth)
        BrPixelmapFree(depth);

    if (back)
        BrPixelmapFree(back);

    if (screen) {
        BrDevEndOld();
    }

    BrV1dbEndWrapper();

    PS3_UDP_Log("RSXTEST: Finished, result = %d\n", result);

    return result;
}

#endif

#ifdef DETHRACE_PLATFORM_PS3
#include <sys/stat.h>
#include <errno.h>
#define P47_ROOT "/dev_hdd0/game/DTHR00001/USRDIR/"
static void P47EnsureGameFolders(void) {
    static const char *const paths[] = {
        P47_ROOT "CARMAGEDDON", P47_ROOT "CARMAGEDDON/DATA", P47_ROOT "CARMAGEDDON/MUSIC",
        P47_ROOT "SPLATPACK", P47_ROOT "SPLATPACK/DATA", P47_ROOT "SPLATPACK/MUSIC"
    };
    unsigned int made = 0, kept = 0, failed = 0;
#ifdef DETHRACE_PS3_DIAGNOSTICS
    extern void PS3_UDP_Log(const char*, ...);
#endif
    for (unsigned int i = 0; i < sizeof(paths)/sizeof(paths[0]); ++i) {
        struct stat st;
        const char *path = paths[i];
        if (stat(path, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                ++kept;
                continue;
            }
        } else if (errno == ENOENT) {
            if (mkdir(path, 0755) == 0) {
                ++made;
                continue;
            }
            if (errno == EEXIST && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
                ++kept;
                continue;
            }
        }
        ++failed;
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("DIR47 unavailable or not a directory: %s\n", path);
#endif
    }
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("DIR47 created=%u existing=%u errors=%u\n", made, kept, failed);
#else
    (void)made; (void)kept; (void)failed;
#endif
}
#undef P47_ROOT
#endif

int main(int argc, char* argv[]) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
    extern void PS3_UDP_Init(void);
    extern void PS3_UDP_Log(const char*, ...);
    FILE* marker = fopen("/dev_hdd0/game/DTHR00001/USRDIR/MAIN_REACHED.TXT", "w");
    if (marker) {
        fputs("MAIN reached before UDP\n", marker);
        fclose(marker);
    }
    PS3_UDP_Init();
    PS3_UDP_Log("Dethrace: MAIN reached P45\n");
#endif
    int result;
#ifdef DETHRACE_PLATFORM_PS3
    P47EnsureGameFolders();
#endif

#ifdef _WIN32
#if _MSC_VER != 1020
    /* Attach to the console that started us if any */
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        /* We attached successfully, lets redirect IO to the consoles handles if not already redirected */
        if (_fileno(stdout) == -2 || _get_osfhandle(_fileno(stdout)) == -2) {
            freopen("CONOUT$", "w", stdout);
        }

        if (_fileno(stderr) == -2 || _get_osfhandle(_fileno(stderr)) == -2) {
            freopen("CONOUT$", "w", stderr);
        }

        if (_fileno(stdin) == -2 || _get_osfhandle(_fileno(stdin)) == -2) {
            freopen("CONIN$", "r", stdin);
        }
    }
#endif
#endif

    result = Harness_Init(&argc, argv);
    if (result != 0) {
        return result;
    }

#if defined(DETHRACE_PLATFORM_PS3) && defined(DETHRACE_PS3_DIAGNOSTICS)
    FILE* game_marker = fopen("/dev_hdd0/game/DTHR00001/USRDIR/RSX_GAME.TXT", "r");
    if (game_marker) {
        fclose(game_marker);
        ps3_run_game = 1;
        PS3_UDP_Log("RSXGAME: entering original_main\n");
        result = original_main(argc, argv);
        PS3_UDP_Log("RSXGAME: original_main returned %d\n", result);
    } else {
        result = PS3_RSX_2D_Test();
    }
#elif defined(DETHRACE_PLATFORM_PS3)
    ps3_run_game = 1;
    result = original_main(argc, argv);
#else
    result = original_main(argc, argv);
#endif

    Harness_Quit();

    return result;
}
