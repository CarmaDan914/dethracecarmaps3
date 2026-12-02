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

FILE* OS_fopen(const char* pathname, const char* mode) {
    FILE* f = fopen(pathname, mode);
    char buffer[512];
    char buffer2[512];
    char* pDirName;
    char* pBaseName;
    DIR* pDir;
    struct dirent* pDirent;

    if (f != NULL) {
        return f;
    }

    if (strlen(pathname) >= sizeof(buffer)) {
        return NULL;
    }

    strcpy(buffer, pathname);
    strcpy(buffer2, pathname);

    pDirName = ps3_dirname(buffer);
    pBaseName = ps3_basename(buffer2);

    pDir = opendir(pDirName);

    if (pDir == NULL) {
        return NULL;
    }

    while ((pDirent = readdir(pDir)) != NULL) {
        if (strcasecmp(pBaseName, pDirent->d_name) == 0) {
            char full_path[1024];

            if (snprintf(full_path, sizeof(full_path), "%s/%s",
                    pDirName, pDirent->d_name) < (int)sizeof(full_path)) {
                f = fopen(full_path, mode);
            }
            break;
        }
    }

    closedir(pDir);

    if (harness_game_config.verbose && f == NULL) {
        fprintf(stderr, "Failed to open \"%s\"\n", pathname);
    }

    return f;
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
