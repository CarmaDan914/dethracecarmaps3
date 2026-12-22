#include "harness.h"
#include "../DETHRACE/constants.h"
#include "ascii_tables.h"
#include "include/harness/config.h"
#include "include/harness/hooks.h"
#include "include/harness/os.h"
#include "ini.h"
#include "version.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef DETHRACE_PLATFORM_PS3
#include <fcntl.h>
#include <unistd.h>
static int p49_auto_3dfx, p49_auto_hires;
static const char p49_defaults[] =
    "; Dethrace PS3 - shared by Carmageddon and Splat Pack\n"
    "; Edit while the game is closed. Restart to apply changes.\n"
    "; Keep the Games section absent to use the PS3 edition selector.\n"
    "[General]\n"
    "; auto checks the selected edition at launch. 1 forces on, 0 turns off.\n"
    "; RSX 3DFX mode needs SMOKE.PIX and high-resolution game data.\n"
    "Emulate3DFX=auto\n"
    "Hires=auto\n"
    "; Game frame limit and original physics timing.\n"
    "FPSLimit=60\n"
    "PhysicsPerFrame=0\n"
    "CdCheck=0\n"
    "GoreCheck=0\n"
    "\n[Sound]\n"
    "; Master audio switch and volume multiplier.\n"
    "Enabled=1\n"
    "VolumeMultiplier=1.0\n"
    "; Optional in-game sound options screen.\n"
    "SoundOptionsScreen=0\n";

/* Exclusive creation only. Never open an existing user's file for writing. */
static int P49EnsureIni(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) return S_ISREG(st.st_mode) ? 0 : -1;
    if (errno != ENOENT) return -1;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) return errno == EEXIST ? 0 : -1;
    size_t off = 0;
    while (off < sizeof(p49_defaults)-1) {
        ssize_t n = write(fd, p49_defaults+off, sizeof(p49_defaults)-1-off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        off += (size_t)n;
    }
    if (close(fd) != 0 || off != sizeof(p49_defaults)-1) {
        unlink(path);
        return -1;
    }
    return 1;
}
#endif

extern br_uint_32 gI_am_cheating;
extern int gSound_override;
extern int gSausage_override;
extern int gGraf_spec_index;

extern void Harness_Platform_Init(tHarness_platform* platform);

extern const tPlatform_bootstrap SDL1_bootstrap;
extern const tPlatform_bootstrap SDL2_bootstrap;
extern const tPlatform_bootstrap SDL3_bootstrap;
extern const tPlatform_bootstrap PS3_bootstrap;

static const tPlatform_bootstrap* platform_bootstraps[] = {
#if defined(DETHRACE_PLATFORM_PS3)
    &PS3_bootstrap,
#define HAS_PLATFORM_BOOTSTRAP
#endif
#if defined(DETHRACE_PLATFORM_SDL3)
    &SDL3_bootstrap,
#define HAS_PLATFORM_BOOTSTRAP
#endif
#if defined(DETHRACE_PLATFORM_SDL2)
    &SDL2_bootstrap,
#define HAS_PLATFORM_BOOTSTRAP
#endif
#if defined(DETHRACE_PLATFORM_SDL1)
    &SDL1_bootstrap,
#define HAS_PLATFORM_BOOTSTRAP
#endif
#ifndef HAS_PLATFORM_BOOTSTRAP
    // This is the case for MSVC 4.20 builds
    NULL
#endif
};

#define safe_strcpy(DEST, SRC)                \
    do {                                      \
        strncpy((DEST), (SRC), sizeof(DEST)); \
        (DEST)[sizeof(DEST) - 1] = '\0';      \
    } while (0)

// SplatPack or Carmageddon. This is where we represent the code differences between the two. For example, the intro smack file.
tHarness_game_info harness_game_info;

// Configuration options
tHarness_game_config harness_game_config;

// Platform hooks
tHarness_platform gHarness_platform;

static int Harness_ProcessCommandLine(int* argc, char* argv[]);
static int Harness_ProcessIniFile(void);

static int Harness_InitPlatform(void) {
    int required_caps = 0;

    const tPlatform_bootstrap* selected_bootstrap = NULL;

    if (harness_game_config.opengl_3dfx_mode) {
        required_caps &= ~ePlatform_cap_video_mask;
#ifdef DETHRACE_PLATFORM_PS3
        required_caps |= ePlatform_cap_software; /* native RSX, not GL */
#else
        required_caps |= ePlatform_cap_opengl;
#endif
    }

    if (strlen(harness_game_config.platform_name) != 0) {
        size_t i;
        for (i = 0; i < BR_ASIZE(platform_bootstraps); i++) {
            if (strcasecmp(platform_bootstraps[i]->name, harness_game_config.platform_name) == 0) {
                if ((platform_bootstraps[i]->capabilities & required_caps) != required_caps) {
                    fprintf(stderr, "Platform \"%s\" does not support required capabilities. Try another video driver and/or add/remove --opengl\n", platform_bootstraps[i]->name);
                    return 1;
                }
                selected_bootstrap = platform_bootstraps[i];
                break;
            }
        }
        if (selected_bootstrap == NULL) {
            fprintf(stderr, "Could not find a platform named \"%s\"\n", harness_game_config.platform_name);
            return 1;
        }
        if (selected_bootstrap->init(&gHarness_platform) != 0) {
            fprintf(stderr, "%s initialization failed\n", selected_bootstrap->name);
            return 1;
        }
    } else {
        size_t i;
        for (i = 0; i < BR_ASIZE(platform_bootstraps); i++) {
            LOG_DEBUG2("Attempting video driver \"%s\"", platform_bootstraps[i]->name);
            if ((platform_bootstraps[i]->capabilities & required_caps) != required_caps) {
                fprintf(stderr, "Skipping platform \"%s\". Does not support required capabilities.\n", platform_bootstraps[i]->name);
                continue;
            }
            LOG_DEBUG2("Try platform \"%s\"...", platform_bootstraps[i]->name);
            if (platform_bootstraps[i]->init(&gHarness_platform) == 0) {
                selected_bootstrap = platform_bootstraps[i];
                break;
            }
        }
        if (selected_bootstrap == NULL) {
            fprintf(stderr, "Could not find a supported platform\n");
            return 1;
        }
    }
    LOG_INFO3("Platform: %s (%s)", selected_bootstrap->name, selected_bootstrap->description);

    return 0;
}

static void Harness_DetectGameMode(void) {
    FILE* f;
    int filesize;
    char* buffer;
    int nb;

    if (access("DATA/RACES/CASTLE.TXT", F_OK) != -1) {
        // All splatpack edition have the castle track
        if (access("DATA/RACES/CASTLE2.TXT", F_OK) != -1) {
            // Only the full splat release has the castle2 track
            harness_game_info.defines.INTRO_SMK_FILE = "MIX_INTR.SMK";
            harness_game_info.defines.GERMAN_LOADSCRN = "LOADSCRN.PIX";
            harness_game_info.mode = eGame_splatpack;
            printf("Game mode: Splat Pack\n");
        } else if (access("DATA/RACES/TINSEL.TXT", F_OK) != -1) {
            // Only the the splat x-mas demo has the tinsel track
            harness_game_info.defines.INTRO_SMK_FILE = "MIX_INTR.SMK";
            harness_game_info.defines.GERMAN_LOADSCRN = "";
            harness_game_info.mode = eGame_splatpack_xmas_demo;
            printf("Game mode: Splat Pack X-mas demo\n");
        } else {
            // Assume we're using the splatpack demo
            harness_game_info.defines.INTRO_SMK_FILE = "MIX_INTR.SMK";
            harness_game_info.defines.GERMAN_LOADSCRN = "";
            harness_game_info.mode = eGame_splatpack_demo;
            printf("Game mode: Splat Pack demo\n");
        }
    } else if (access("DATA/RACES/CITYB3.TXT", F_OK) != -1) {
        // All non-splatpack edition have the cityb3 track
        if (access("DATA/RACES/CITYA1.TXT", F_OK) == -1) {
            // The demo does not have the citya1 track
            harness_game_info.defines.INTRO_SMK_FILE = "";
            harness_game_info.defines.GERMAN_LOADSCRN = "COWLESS.PIX";
            harness_game_info.mode = eGame_carmageddon_demo;
            printf("Game mode: Carmageddon demo\n");
        } else {
            goto carmageddon;
        }
    } else {
    carmageddon:
        if (access("DATA/CUTSCENE/Mix_intr.smk", F_OK) == -1) {
            harness_game_info.defines.INTRO_SMK_FILE = "Mix_intr.smk";
        } else {
            harness_game_info.defines.INTRO_SMK_FILE = "MIX_INTR.SMK";
        }
        harness_game_info.defines.GERMAN_LOADSCRN = "LOADSCRN.PIX";
        harness_game_info.mode = eGame_carmageddon;
        printf("Game mode: Carmageddon\n");
    }

    harness_game_info.localization = eGameLocalization_none;
    if (access("DATA/TRNSLATE.TXT", F_OK) != -1) {
        f = fopen("DATA/TRNSLATE.TXT", "rb");
        fseek(f, 0, SEEK_END);
        filesize = ftell(f);
        fseek(f, 0, SEEK_SET);
        buffer = malloc(filesize + 1);
        nb = fread(buffer, 1, filesize, f);
        if (nb != filesize) {
            LOG_PANIC("Unable to read DATA/TRNSLATE.TXT");
        }
        buffer[filesize] = '\0';
        fclose(f);
        if (strstr(buffer, "NEUES SPIEL") != NULL) {
            harness_game_info.localization = eGameLocalization_german;
            LOG_INFO2("Language: \"%s\"", "German");
        } else if (strstr(buffer, "NOWA GRA") != NULL) {
            harness_game_info.localization = eGameLocalization_polish;
            LOG_INFO2("Language: \"%s\"", "Polish");
        } else if (strstr(buffer, "NOUVELLE PARTIE") != NULL) {
            harness_game_info.localization = eGameLocalization_french;
            LOG_INFO2("Language: \"%s\"", "French");
        } else {
            LOG_INFO("Language: unrecognized");
        }
        free(buffer);
    }

    switch (harness_game_info.mode) {
    case eGame_carmageddon:
        switch (harness_game_info.localization) {
        case eGameLocalization_german:
            harness_game_info.defines.requires_ascii_table = 1;
            harness_game_info.defines.ascii_table = carmageddon_german_ascii_tables.ascii;
            harness_game_info.defines.ascii_shift_table = carmageddon_german_ascii_tables.ascii_shift;
            break;
        default:
            harness_game_info.defines.ascii_table = carmageddon_ascii_tables.ascii;
            harness_game_info.defines.ascii_shift_table = carmageddon_ascii_tables.ascii_shift;
            break;
        }
        break;
    case eGame_carmageddon_demo:
        harness_game_info.defines.ascii_table = demo_ascii_tables.ascii;
        harness_game_info.defines.ascii_shift_table = demo_ascii_tables.ascii_shift;
        break;
    case eGame_splatpack_demo:
    case eGame_splatpack_xmas_demo:
        harness_game_info.defines.ascii_table = xmas_ascii_tables.ascii;
        harness_game_info.defines.ascii_shift_table = xmas_ascii_tables.ascii_shift;
        break;
    default:
        break;
    }

    // 3dfx code paths require at least smoke.pix which is used instead of writing smoke directly to framebuffer
    if (access("DATA/PIXELMAP/SMOKE.PIX", F_OK) != -1) {
        harness_game_info.data_dir_has_3dfx_assets = 1;
    }
}

void Harness_DetectAndSetWorkingDirectory(char* argv0) {
    char* path;
    char* env_var;
    char pref_path[MAX_PATH];

    extern void PS3_UDP_Log(const char*, ...);
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("Dethrace: WD entered, argv0=%s\n", argv0 ? argv0 : "(null)");
#endif

    env_var = getenv("DETHRACE_ROOT_DIR");
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("Dethrace: WD environment checked\n");
#endif

    if (strlen(harness_game_config.selected_dir) > 0) {
        path = harness_game_config.selected_dir;
    } else if (env_var != NULL) {
        path = env_var;
    } else {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: before OS_GetWorkingDirectory\n");
#endif
        path = OS_GetWorkingDirectory(argv0);
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: OS_GetWorkingDirectory returned: %s\n",
                    path ? path : "(null)");
#endif

        if (path != NULL && *path != 0) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
            PS3_UDP_Log("Dethrace: before first chdir: %s\n", path);
#endif
            if (chdir(path) != 0) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
                PS3_UDP_Log("Dethrace: first chdir FAILED\n");
#endif
                LOG_PANIC2("Failed to chdir. Error is %s", strerror(errno));
            }
#ifdef DETHRACE_PS3_DIAGNOSTICS
            PS3_UDP_Log("Dethrace: first chdir OK\n");
#endif
        }

#ifdef DETHRACE_PS3_DIAGNOSTICS
        char cwd[4096];
        FILE* relative_file;
        FILE* absolute_file;

        if (getcwd(cwd, sizeof(cwd)) != NULL) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
            PS3_UDP_Log("Dethrace: getcwd=%s\n", cwd);
#endif
        } else {
#ifdef DETHRACE_PS3_DIAGNOSTICS
            PS3_UDP_Log("Dethrace: getcwd FAILED errno=%d\n", errno);
#endif
        }

        relative_file = fopen("DATA/GENERAL.TXT", "rb");
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: relative fopen=%s errno=%d\n",
                    relative_file ? "OK" : "FAILED", errno);
#endif
        if (relative_file) fclose(relative_file);

        absolute_file = fopen(
            "/dev_hdd0/game/DTHR00001/USRDIR/DATA/GENERAL.TXT", "rb");
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: absolute fopen=%s errno=%d\n",
                    absolute_file ? "OK" : "FAILED", errno);
#endif
        if (absolute_file) fclose(absolute_file);
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS


        PS3_UDP_Log("Dethrace: checking DATA/GENERAL.TXT\n");
#endif

        int relative_result = access("DATA/GENERAL.TXT", F_OK);
#ifdef DETHRACE_PS3_DIAGNOSTICS
        int relative_errno = errno;
        int absolute_result = access(
            "/dev_hdd0/game/DTHR00001/USRDIR/DATA/GENERAL.TXT", F_OK);
        int absolute_errno = errno;
#ifdef DETHRACE_PS3_DIAGNOSTICS

        PS3_UDP_Log("Dethrace: relative access=%d errno=%d\n",
                    relative_result, relative_errno);
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: absolute access=%d errno=%d\n",
                    absolute_result, absolute_errno);
#endif
#endif


        if (relative_result != 0) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
            PS3_UDP_Log("Dethrace: DATA/GENERAL.TXT NOT FOUND\n");
#endif
            if (OS_GetPrefPath(pref_path, "dethrace") == 0) {
                path = pref_path;
#ifdef DETHRACE_PS3_DIAGNOSTICS
                PS3_UDP_Log("Dethrace: before pref path chdir: %s\n", path);
#endif
                if (chdir(path) != 0) {
                    LOG_PANIC2("Failed to chdir. Error is %s", strerror(errno));
                }
            } else {
#ifdef DETHRACE_PS3_DIAGNOSTICS
                PS3_UDP_Log("Dethrace: OS_GetPrefPath FAILED\n");
#endif
                LOG_PANIC("Nie znaleziono DATA/GENERAL.TXT w katalogu gry");
            }
        }
        path = NULL;
    }

    if (path != NULL && path[0] != '\0') {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: before final chdir: %s\n", path);
#endif
        if (chdir(path) != 0) {
            LOG_PANIC2("Failed to chdir. Error is %s", strerror(errno));
        }
    }
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("Dethrace: working directory detection COMPLETE\n");
#endif
}

int Harness_Init(int* argc, char* argv[]) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
    FILE* startup_log = fopen("/dev_hdd0/game/DTHR00001/USRDIR/dethrace-startup.log", "a");
    if (startup_log != NULL) {
        fprintf(startup_log, "Dethrace: entered Harness_Init\n");
        fclose(startup_log);
    }
#endif


    printf("Dethrace version: %s\n", DETHRACE_VERSION);

    memset(&harness_game_info, 0, sizeof(harness_game_info));

    // disable the original CD check code
    harness_game_config.enable_cd_check = 0;
    // original physics updates every 40ms, causing noticable camera juddering when cornering at slow speed
    // this setting runs physics every frame, smoothing movement out.
    // disabled by default for now until we are happy it doesn't cause other issues
    harness_game_config.physics_per_frame = 0;
    // limit to 60 fps by default
    harness_game_config.fps = 60;
    // do not freeze timer
    harness_game_config.freeze_timer = 0;
    // default demo time out is 240s
    harness_game_config.demo_timeout = 240000;
    // disable developer diagnostics by default
    harness_game_config.enable_diagnostics = 0;
    // no volume multiplier
    harness_game_config.volume_multiplier = 1.0f;
    // start window in windowed mode
    harness_game_config.start_full_screen = 1;
    // Disable gore check emulation
    harness_game_config.gore_check = 0;
    // Disable "Sound Options" menu
    harness_game_config.sound_options = 0;
    // Skip binding socket to allow local network testing
    harness_game_config.no_bind = 0;
    // Disable verbose logging
    harness_game_config.verbose = 0;

    // install signal handler
    harness_game_config.install_signalhandler = 1;

    // first load ini file if exists
    Harness_ProcessIniFile();

    // then override any config options with command line args
    if (Harness_ProcessCommandLine(argc, argv) != 0) {
        fprintf(stderr, "Failed to parse harness command line\n");
        return 1;
    }

#ifdef DETHRACE_PS3_DIAGNOSTICS
    startup_log = fopen("/dev_hdd0/game/DTHR00001/USRDIR/dethrace-startup.log", "a");
    if (startup_log != NULL) {
        fprintf(startup_log, "Dethrace: before Harness_InitPlatform\n");
        fclose(startup_log);
    }
#endif


    // now resolve the platform
    if (Harness_InitPlatform() != 0) {
        return 1;
    }

#ifdef DETHRACE_PLATFORM_PS3
    if (!harness_game_config.selected_dir[0]) {
        extern int PS3_SelectGame(void);
        if (PS3_SelectGame() != 0)
            return 1;
    }
#endif

    if (harness_game_config.install_signalhandler) {
        OS_InstallSignalHandler(argv[0]);
    }

    extern void PS3_UDP_Log(const char*, ...);
#ifdef DETHRACE_PS3_DIAGNOSTICS

    PS3_UDP_Log("Dethrace: before working directory detection\n");
#endif
    Harness_DetectAndSetWorkingDirectory(argv[0]);
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("Dethrace: working directory detection COMPLETE\n");
#endif

#ifdef DETHRACE_PS3_DIAGNOSTICS
    {
        const char* paths[] = {
            "DATA/GENERAL.TXT", "DATA/RACES/CASTLE.TXT",
            "DATA/RACES/CASTLE2.TXT", "DATA/PIXELMAP/SMOKE.PIX",
            "DATA/RACES/VOODOO.TXT", "DATA/64X48X8/HEADUP.TXT"
        };
        unsigned int i;
        for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
            int a, ae, se, fe, oe;
            struct stat st;
            FILE* f;
            errno = 0; a = access(paths[i], F_OK); ae = errno;
            errno = 0; se = stat(paths[i], &st);
            errno = 0; f = fopen(paths[i], "rb"); fe = errno;
            PS3_UDP_Log("SPLAT02 %s access=%d errno=%d stat=%d fopen=%d errno=%d\n",
                        paths[i], a, ae, se, f != NULL, fe);
            if (f != NULL) fclose(f);
            errno = 0; f = OS_fopen(paths[i], "rb"); oe = errno;
            PS3_UDP_Log("SPLAT02 OS_fopen=%d errno=%d\n", f != NULL, oe);
            if (f != NULL) fclose(f);
        }
    }
#endif

    if (harness_game_info.mode == eGame_none) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: before game mode detection\n");
#endif
        Harness_DetectGameMode();
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("Dethrace: game mode detection COMPLETE, mode=%d\n",
                    (int)harness_game_info.mode);
#endif
    }

#ifdef DETHRACE_PLATFORM_PS3
    if (p49_auto_hires) {
        gGraf_spec_index = access("DATA/64X48X8/HEADUP.TXT", F_OK) == 0;
    }
    if (p49_auto_3dfx) {
        harness_game_config.opengl_3dfx_mode =
            gGraf_spec_index && harness_game_info.data_dir_has_3dfx_assets;
    }
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("INI49 3dfx=%d hires=%d auto3dfx=%d autohires=%d\n",
        (int)harness_game_config.opengl_3dfx_mode, (int)gGraf_spec_index,
        p49_auto_3dfx, p49_auto_hires);
#endif
#endif
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("SPLAT02 mode=%d opengl=%d assets3dfx=%d\n",
                (int)harness_game_info.mode, (int)harness_game_config.opengl_3dfx_mode,
                (int)harness_game_info.data_dir_has_3dfx_assets);
#endif
    if (harness_game_config.opengl_3dfx_mode && !harness_game_info.data_dir_has_3dfx_assets) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
        PS3_UDP_Log("SPLAT02 EXIT: missing 3dfx assets\n");
#endif
        printf("Error: data directory does not contain 3dfx assets so opengl mode cannot be used\n");
        exit(1);
    }

    return 0;
}

void Harness_Quit(void) {

    if (harness_game_config.install_signalhandler) {
        OS_RemoveSignalHandler();
    }
}

int Harness_ProcessCommandLine(int* argc, char* argv[]) {
    int i, j;
    char* val;
    for (i = 1; i < *argc;) {
        int consumed = -1;

        if (strcasecmp(argv[i], "--game") == 0) {
            if (i < *argc + 1) {
                val = argv[i + 1];
                for (i = 0; i < harness_game_config.game_dirs_count; i++) {
                    if (strcmp(harness_game_config.game_dirs[i].name, val) == 0) {
                        safe_strcpy(harness_game_config.selected_dir, harness_game_config.game_dirs[i].directory);
                        break;
                    }
                }
                if (i == harness_game_config.game_dirs_count) {
                    LOG_PANIC2("Failed to find game %s", val);
                }
                consumed = 2;
            }
        } else if (strcasecmp(argv[i], "--dir") == 0) {
            if (i < *argc + 1) {
                safe_strcpy(harness_game_config.selected_dir, argv[i + 1]);
                consumed = 2;
            }
        } else if (strcasecmp(argv[i], "--cdcheck") == 0) {
            harness_game_config.enable_cd_check = 1;
            consumed = 1;
        } else if (strstr(argv[i], "--debug=") != NULL) {
            char* s = strstr(argv[i], "=");
            harness_debug_level = atoi(s + 1);
            LOG_INFO2("debug level set to %d", harness_debug_level);
            consumed = 1;
        } else if (strstr(argv[i], "--physics-step-time=") != NULL) {
            // backwards compat, see `physics-per-frame`
            int val;
            char* s = strstr(argv[i], "=");
            val = atoi(s + 1);
            harness_game_config.physics_per_frame = val < PHYSICS_STEP_TIME;
            if (harness_game_config.physics_per_frame) {
                LOG_INFO("Physics per frame enabled");
            }
            consumed = 1;
#ifdef DETHRACE_FIX_BUGS
        } else if (strcasecmp(argv[i], "--physics-per-frame") == 0) {
            harness_game_config.physics_per_frame = 1;
            LOG_INFO("Physics per frame enabled");
            consumed = 1;
#endif
        } else if (strstr(argv[i], "--fps=") != NULL) {
            char* s = strstr(argv[i], "=");
            harness_game_config.fps = atoi(s + 1);
            LOG_INFO2("FPS limiter set to %f", harness_game_config.fps);
            consumed = 1;
        } else if (strcasecmp(argv[i], "--freeze-timer") == 0) {
            LOG_INFO("Timer frozen");
            harness_game_config.freeze_timer = 1;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--no-signal-handler") == 0) {
            LOG_INFO("Don't install the signal handler");
            harness_game_config.install_signalhandler = 0;
            consumed = 1;
        } else if (strstr(argv[i], "--demo-timeout=") != NULL) {
            char* s = strstr(argv[i], "=");
            harness_game_config.demo_timeout = atoi(s + 1) * 1000;
            LOG_INFO2("Demo timeout set to %d milliseconds", harness_game_config.demo_timeout);
            consumed = 1;
        } else if (strcasecmp(argv[i], "--i-am-cheating") == 0) {
            gI_am_cheating = 0xa11ee75d;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--enable-diagnostics") == 0) {
            harness_game_config.enable_diagnostics = 1;
            consumed = 1;
        } else if (strstr(argv[i], "--volume-multiplier=") != NULL) {
            char* s = strstr(argv[i], "=");
            harness_game_config.volume_multiplier = atof(s + 1);
            LOG_INFO2("Volume multiplier set to %f", harness_game_config.volume_multiplier);
            consumed = 1;
        } else if (strcasecmp(argv[i], "--full-screen") == 0) {
            // option left for backwards compatibility
            harness_game_config.start_full_screen = 1;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--window") == 0) {
            harness_game_config.start_full_screen = 0;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--gore-check") == 0) {
            harness_game_config.gore_check = 1;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--sound-options") == 0) {
            harness_game_config.sound_options = 1;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--opengl") == 0) {
            harness_game_config.opengl_3dfx_mode = 1;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--game-completed") == 0) {
            harness_game_config.game_completed = 1;
            consumed = 1;
        } else if (strcasecmp(argv[i], "--no-bind") == 0) {
            harness_game_config.no_bind = 1;
            consumed = 1;
        } else if (strstr(argv[i], "--network-adapter-name") != NULL) {
            if (i < *argc + 1) {
                safe_strcpy(harness_game_config.network_adapter_name, argv[i + 1]);
                consumed = 2;
            }
        } else if (strcasecmp(argv[i], "--platform") == 0) {
            if (i < *argc + 1) {
                safe_strcpy(harness_game_config.platform_name, argv[i + 1]);
                consumed = 2;
            }
        }

        if (consumed > 0) {
            // shift args downwards
            for (j = i; j < *argc - consumed; j++) {
                argv[j] = argv[j + consumed];
            }
            *argc -= consumed;
        } else {
            i += 1;
        }
    }

    return 0;
}

static int Harness_Ini_Callback(void* user, const char* section, const char* name, const char* value) {
    int i;
    float f;

#define MATCH(s, n) strcmp(section, s) == 0 && strcmp(name, n) == 0
#define MATCH_NAME(s, n) strcmp(name, s) == 0

    if (strcmp(section, "Games") == 0) {
        safe_strcpy(harness_game_config.game_dirs[harness_game_config.game_dirs_count].name, name);
        safe_strcpy(harness_game_config.game_dirs[harness_game_config.game_dirs_count].directory, value);
        harness_game_config.game_dirs_count++;
    }

    else if (MATCH("General", "CdCheck")) {
        harness_game_config.enable_cd_check = (value[0] == '1');
    } else if (MATCH("General", "GoreCheck")) {
        harness_game_config.gore_check = (value[0] == '1');
    } else if (MATCH("General", "FPSLimit")) {
        i = atoi(value);
        harness_game_config.fps = i;
    } else if (MATCH("General", "DemoTimeout")) {
        i = atoi(value);
        harness_game_config.demo_timeout = i * 1000;
    } else if (MATCH("General", "Windowed")) {
        harness_game_config.start_full_screen = (value[0] == '0');
    } else if (MATCH("General", "Emulate3DFX")) {
#ifdef DETHRACE_PLATFORM_PS3
        p49_auto_3dfx = strcmp(value, "auto") == 0;
#endif
        harness_game_config.opengl_3dfx_mode = (value[0] == '1');
    } else if (MATCH("General", "DefaultGame")) {
        safe_strcpy(harness_game_config.default_game, value);
    } else if (MATCH("General", "BoringMode")) {
        gSausage_override = (value[0] == '1');
    } else if (MATCH("General", "Hires")) {
#ifdef DETHRACE_PLATFORM_PS3
        p49_auto_hires = strcmp(value, "auto") == 0;
#endif
        gGraf_spec_index = (value[0] == '1');
    } else if (MATCH("General", "PhysicsPerFrame")) {
        harness_game_config.physics_per_frame = (value[0] == '1');
    }

    else if (MATCH("Cheats", "EditMode")) {
        if (value[0] == '1') {
            gI_am_cheating = 0xa11ee75d;
        }
    } else if (MATCH("Cheats", "FreezeTimer")) {
        harness_game_config.freeze_timer = (value[0] == '1');
    } else if (MATCH("Cheats", "GameCompleted")) {
        harness_game_config.game_completed = (value[0] == '1');
    }

    else if (MATCH("Sound", "Enabled")) {
        // gSound_override=1 means sound is disabled
        gSound_override = (value[0] == '0');
    } else if (MATCH("Sound", "SoundOptionsScreen")) {
        harness_game_config.sound_options = (value[0] == '1');
    } else if (MATCH("Sound", "VolumeMultiplier")) {
        f = atof(value);
        harness_game_config.volume_multiplier = f;
    }

    else if (MATCH("Network", "AdapterName")) {
        safe_strcpy(harness_game_config.network_adapter_name, value);
    }

    else if (MATCH("Developers", "Diagnostics")) {
        harness_game_config.enable_diagnostics = (value[0] == '1');
    } else if (MATCH("Developers", "PhysicsStepTime")) {
        // backwards compat, see `PhysicsPerFrame`
        i = atoi(value);
        harness_game_config.physics_per_frame = i < PHYSICS_STEP_TIME;
    } else if (MATCH("Developers", "InstallSignalHandler")) {
        harness_game_config.install_signalhandler = (value[0] == '1');
    }

    else {
        // unknown section/name
    }

    return 1;
}

int Harness_ProcessIniFile(void) {
    int i;
    char path[1024];

#ifdef DETHRACE_PLATFORM_PS3
    strcpy(path, "/dev_hdd0/game/DTHR00001/USRDIR/dethrace.ini");
    int p49_state = P49EnsureIni(path);
#ifdef DETHRACE_PS3_DIAGNOSTICS
    extern void PS3_UDP_Log(const char*, ...);
    PS3_UDP_Log("INI49 %s %s\n", p49_state > 0 ? "created" :
        (p49_state == 0 ? "existing" : "create_failed"), path);
#endif
    p49_auto_hires = p49_auto_3dfx = (p49_state < 0);
#else
    if (OS_GetPrefPath(path, "dethrace")) {
        strcpy(path, "./");
    }
    strcat(path, "dethrace.ini");
#endif
    LOG_INFO2("Loading ini file %s", path);

    if (ini_parse(path, Harness_Ini_Callback, NULL) < 0) {
        LOG_DEBUG2("Failed to load config file %s", path);
        return 1;
    }

    // set default game dir
    if (harness_game_config.game_dirs_count > 0) {
        if (strlen(harness_game_config.default_game) > 0) {
            for (i = 0; i < harness_game_config.game_dirs_count; i++) {
                if (strcmp(harness_game_config.game_dirs[i].name, harness_game_config.default_game) == 0) {
                    safe_strcpy(harness_game_config.selected_dir, harness_game_config.game_dirs[i].directory);
                    break;
                }
            }
            // if no default found, and we have some game dirs, default to first one
            if (i == harness_game_config.game_dirs_count) {
                safe_strcpy(harness_game_config.selected_dir, harness_game_config.game_dirs[i].directory);
            }
        }
    }

    return 0;
}

// Filesystem hooks
FILE* Harness_Hook_fopen(const char* pathname, const char* mode) {
    return OS_fopen(pathname, mode);
}

// Localization
int Harness_Hook_isalnum(int c) {
    int i;
    if (harness_game_info.localization == eGameLocalization_polish) {
        // Polish diacritic letters in Windows-1250
        unsigned char letters[] = { 140, 143, 156, 159, 163, 165, 175, 179, 185, 191, 198, 202, 209, 211, 230, 234, 241, 243 };
        for (i = 0; i < (int)sizeof(letters); i++) {
            if ((unsigned char)c == letters[i]) {
                return 1;
            }
        }
    }
    if (harness_game_info.localization == eGameLocalization_french) {
        // French diacritic letters in Windows-1252
        unsigned char letters[] = { 140, 156, 159, 192, 194, 198, 199, 200, 201, 202, 203, 206, 207, 212, 217, 219, 220, 224, 226, 230, 231, 232, 233, 234, 235, 238, 239, 244, 249, 251, 252, 255 };
        for (i = 0; i < (int)sizeof(letters); i++) {
            if ((unsigned char)c == letters[i]) {
                return 1;
            }
        }
    }

    return isalnum(c);
}

// For physics-per-frame. We are calling some functions more often (like SkidNoise), so need to reduce the probability
// that each call does something to end up with visually similar behavior
int Harness_Hook_ScaleProbabilityWithDt(int min_inclusive, int max_inclusive, br_scalar dt_seconds) {
    br_scalar scaled_probability;
    br_scalar step_seconds;
    br_scalar step_ratio;
    int range;

    range = max_inclusive - min_inclusive + 1;
    if (range <= 0) {
        return 0;
    }
    step_seconds = PHYSICS_STEP_TIME / 1000.0f;
    step_ratio = 1.0f;
    if (dt_seconds > 0.0f && dt_seconds < step_seconds) {
        step_ratio = dt_seconds / step_seconds;
    }
    scaled_probability = step_ratio / range;
    return (rand() / (float)RAND_MAX) < scaled_probability;
}

// For physics-per-frame. We are calling some functions more often (like CreateSparks), so need to reduce
// the number of things that each call emits to end up with visually similar behavior
int Harness_Hook_ScaleEmissionCountWithDt(float count, float dt_seconds) {
    float step_ratio;
    float scaled_count;
    float random_unit;
    int emission_count;

    step_ratio = 1.0f;
    if (dt_seconds > 0.0f) {
        step_ratio = dt_seconds / (PHYSICS_STEP_TIME / 1000.0f);
    }
    if (step_ratio < 0.0f) {
        step_ratio = 0.0f;
    } else if (step_ratio > 1.0f) {
        step_ratio = 1.0f;
    }

    scaled_count = count * step_ratio;
    emission_count = (int)scaled_count;
    random_unit = rand() / (float)RAND_MAX;
    if (random_unit < scaled_count - emission_count) {
        emission_count++;
    }
    return emission_count;
}
