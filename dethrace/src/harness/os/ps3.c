#include "harness/config.h"
#include "harness/os.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/unistd.h>

static DIR* directory_iterator = NULL;
static char directory_path[4096];
static char name_buf[4096];

static char* ps3_dirname(char* path) {
    size_t len = strlen(path);
    char* slash;

    while (len > 1 && path[len - 1] == '/') {
        path[--len] = '\0';
    }

    slash = strrchr(path, '/');

    if (slash == NULL) {
        return ".";
    }

    if (slash == path) {
        path[1] = '\0';
        return path;
    }

    *slash = '\0';
    return path;
}

static char* ps3_basename(char* path) {
    size_t len = strlen(path);
    char* slash;

    while (len > 1 && path[len - 1] == '/') {
        path[--len] = '\0';
    }

    if (strcmp(path, "/") == 0) {
        return path;
    }

    slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

void OS_InstallSignalHandler(char* program_name) {
    (void)program_name;
}

void OS_RemoveSignalHandler(void) {
}

char* OS_GetFirstFileInDirectory(char* path) {
    snprintf(directory_path, sizeof(directory_path), "%s", path);
    directory_iterator = opendir(path);

    if (directory_iterator == NULL) {
        return NULL;
    }

    return OS_GetNextFileInDirectory();
}

char* OS_GetNextFileInDirectory(void) {
    struct dirent* entry;

    if (directory_iterator == NULL) {
        return NULL;
    }

    while ((entry = readdir(directory_iterator)) != NULL) {
        if (entry->d_type == DT_REG) {
            return entry->d_name;
        }
        if (entry->d_type == DT_UNKNOWN) {
            struct stat st;
            char full_path[8192];
            snprintf(full_path, sizeof(full_path), "%s/%s", directory_path, entry->d_name);
            if (stat(full_path, &st) == 0 && S_ISREG(st.st_mode)) {
                return entry->d_name;
            }
        }
    }

    closedir(directory_iterator);
    directory_iterator = NULL;

    return NULL;
}

/* P41: transient index for read-only case fallback during race loading. */
static struct {
    char dir[512], names[8192];
    size_t used;
} p41_dirs[8];
static unsigned int p41_next, p41_reads, p41_scans, p41_hits, p41_buffers;
static int p41_active;
void P41LoadStart(void);
void P41LoadEnd(void);
void P41LoadStart(void) {
    memset(p41_dirs, 0, sizeof(p41_dirs));
    p41_next = p41_reads = p41_scans = p41_hits = p41_buffers = 0;
    p41_active = 1;
}
void P41LoadEnd(void) {
    extern void PS3_UDP_Log(const char*, ...);
    p41_active = 0;
    PS3_UDP_Log("LOAD41 reads=%u scans=%u index_hits=%u buffered=%u\n",
        p41_reads, p41_scans, p41_hits, p41_buffers);
}
static FILE* p41_buffer(FILE *f, int loading) {
    if (f && loading && setvbuf(f, NULL, _IOFBF, 16384) == 0) ++p41_buffers;
    return f;
}

FILE* OS_fopen(const char* pathname, const char* mode) {
    FILE* f = fopen(pathname, mode);
    char buffer[512];
    char buffer2[512];
    char* pDirName;
    char* pBaseName;
    DIR* pDir;
    struct dirent* pDirent;

    int loading = p41_active && mode[0] == 'r' && !strchr(mode, '+');
    if (loading) ++p41_reads;
    if (p41_active && !loading) memset(p41_dirs, 0, sizeof(p41_dirs));
    if (f != NULL) {
        return p41_buffer(f, loading);
    }

    if (strlen(pathname) >= sizeof(buffer)) {
        return NULL;
    }

    strcpy(buffer, pathname);
    strcpy(buffer2, pathname);

    pDirName = ps3_dirname(buffer);
    pBaseName = ps3_basename(buffer2);

    if (loading && *pDirName) {
        unsigned int i;
        for (i = 0; i < 8; ++i) {
            if (strcmp(p41_dirs[i].dir, pDirName) != 0) continue;
            for (size_t j = 0; j < p41_dirs[i].used; ) {
                const char *name = p41_dirs[i].names + j;
                if (!strcasecmp(name, pBaseName)) {
                    char path[1024];
                    int n = snprintf(path, sizeof(path), "%s/%s", pDirName, name);
                    if (n >= 0 && n < (int)sizeof(path)) f = fopen(path, mode);
                    break;
                }
                j += strlen(name) + 1;
            }
            ++p41_hits;
            return p41_buffer(f, loading);
        }
        ++p41_scans;
    }
    pDir = opendir(pDirName);

    if (pDir == NULL) {
        return NULL;
    }

    unsigned int slot = loading ? (p41_next++ % 8) : 0;
    int complete = loading, matched = 0;
    if (loading) {
        p41_dirs[slot].dir[0] = 0;
        p41_dirs[slot].used = 0;
    }
    for (;;) {
        errno = 0;
        pDirent = readdir(pDir);
        if (!pDirent) {
            if (errno) complete = 0;
            break;
        }
        if (complete) {
            size_t len = strlen(pDirent->d_name) + 1;
            if (len > sizeof(p41_dirs[slot].names) - p41_dirs[slot].used) complete = 0;
            else {
                memcpy(p41_dirs[slot].names + p41_dirs[slot].used, pDirent->d_name, len);
                p41_dirs[slot].used += len;
            }
        }
        if (!matched && !strcasecmp(pBaseName, pDirent->d_name)) {
            char full_path[1024];
            int n = snprintf(full_path, sizeof(full_path), "%s/%s", pDirName, pDirent->d_name);
            if (n >= 0 && n < (int)sizeof(full_path)) f = fopen(full_path, mode);
            matched = 1;
        }
        if (matched && !complete) break;
    }
    if (complete) strcpy(p41_dirs[slot].dir, pDirName);
    closedir(pDir);

    if (harness_game_config.verbose && f == NULL) {
        fprintf(stderr, "Failed to open \"%s\"\n", pathname);
    }

    return p41_buffer(f, loading);
}

char* OS_Dirname(const char* path) {
    strncpy(name_buf, path, sizeof(name_buf) - 1);
    name_buf[sizeof(name_buf) - 1] = '\0';

    return ps3_dirname(name_buf);
}

char* OS_Basename(const char* path) {
    strncpy(name_buf, path, sizeof(name_buf) - 1);
    name_buf[sizeof(name_buf) - 1] = '\0';

    return ps3_basename(name_buf);
}

char* OS_GetWorkingDirectory(char* argv0) {
    return OS_Dirname(argv0);
}

size_t OS_ConsoleReadPassword(char* pBuffer, size_t pBufferLen) {
    (void)pBuffer;
    (void)pBufferLen;
    return 0;
}

int OS_GetPrefPath(char* dest, char* app) {
    (void)dest;
    (void)app;
    return -1;
}

int OS_GetAdapterAddress(char* name, void* pSockaddr_in) {
    (void)name;
    (void)pSockaddr_in;
    return 0;
}

int OS_InitSockets(void) {
    return 0;
}

int OS_GetLastSocketError(void) {
    return 0;
}

void OS_CleanupSockets(void) {
}

int OS_SetSocketNonBlocking(int socket) {
    (void)socket;
    return 0;
}

int OS_CloseSocket(int socket) {
    (void)socket;
    return 1;
}
