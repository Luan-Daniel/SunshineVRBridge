#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <string.h>

#include "svb/shared_pose.h"

#ifdef _WIN32
#include <windows.h>

static void object_name(const char *name, char *buf, size_t cap)
{
    snprintf(buf, cap, "Local\\%s", name);
}

svb_status svb_shm_create(svb_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    char full[256];
    object_name(name, full, sizeof full);
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                  (DWORD)sizeof(svb_shared_block), full);
    if (!h) {
        return SVB_ERR_IO;
    }
    void *p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(svb_shared_block));
    if (!p) {
        CloseHandle(h);
        return SVB_ERR_IO;
    }
    shm->handle = h;
    shm->block = p;
    shm->owner = true;
    snprintf(shm->name, sizeof shm->name, "%s", name);
    svb_shared_init(shm->block);
    return SVB_OK;
}

svb_status svb_shm_open(svb_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    char full[256];
    object_name(name, full, sizeof full);
    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, full);
    if (!h) {
        return SVB_ERR_IO;
    }
    void *p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(svb_shared_block));
    if (!p) {
        CloseHandle(h);
        return SVB_ERR_IO;
    }
    shm->handle = h;
    shm->block = p;
    return SVB_OK;
}

void svb_shm_close(svb_shm *shm)
{
    if (shm->block) {
        if (shm->owner) {
            svb_shared_mark_closed(shm->block);
        }
        UnmapViewOfFile(shm->block);
    }
    if (shm->handle) {
        CloseHandle(shm->handle);
    }
    memset(shm, 0, sizeof *shm);
}

#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static void object_name(const char *name, char *buf, size_t cap)
{
    snprintf(buf, cap, "/%s", name);
}

svb_status svb_shm_create(svb_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    shm->fd = -1;
    char full[256];
    object_name(name, full, sizeof full);
    const int fd = shm_open(full, O_CREAT | O_RDWR, 0600);
    if (fd < 0) {
        return SVB_ERR_IO;
    }
    if (ftruncate(fd, (off_t)sizeof(svb_shared_block)) != 0) {
        close(fd);
        return SVB_ERR_IO;
    }
    void *p = mmap(NULL, sizeof(svb_shared_block), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return SVB_ERR_IO;
    }
    shm->fd = fd;
    shm->block = p;
    shm->owner = true;
    snprintf(shm->name, sizeof shm->name, "%s", name);
    svb_shared_init(shm->block);
    return SVB_OK;
}

svb_status svb_shm_open(svb_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    shm->fd = -1;
    char full[256];
    object_name(name, full, sizeof full);
    const int fd = shm_open(full, O_RDONLY, 0);
    if (fd < 0) {
        return SVB_ERR_IO;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || (size_t)st.st_size < sizeof(svb_shared_block)) {
        close(fd);
        return SVB_ERR_IO;
    }
    void *p = mmap(NULL, sizeof(svb_shared_block), PROT_READ, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return SVB_ERR_IO;
    }
    shm->fd = fd;
    shm->block = p;
    return SVB_OK;
}

void svb_shm_close(svb_shm *shm)
{
    if (shm->block) {
        if (shm->owner) {
            svb_shared_mark_closed(shm->block);
        }
        munmap(shm->block, sizeof(svb_shared_block));
    }
    if (shm->fd >= 0) {
        close(shm->fd);
    }
    if (shm->owner) {
        char full[256];
        object_name(shm->name, full, sizeof full);
        shm_unlink(full);
    }
    memset(shm, 0, sizeof *shm);
    shm->fd = -1;
}
#endif
