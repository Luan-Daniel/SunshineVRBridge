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

svb_status svb_shm_region_create(svb_shm_region *r, const char *name, size_t size)
{
    memset(r, 0, sizeof *r);
    r->fd = -1;
    char full[256];
    object_name(name, full, sizeof full);
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, (DWORD)size, full);
    if (!h) {
        return SVB_ERR_IO;
    }
    void *p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (!p) {
        CloseHandle(h);
        return SVB_ERR_IO;
    }
    memset(p, 0, size); /* an older mapping may still be open somewhere */
    r->handle = h;
    r->ptr = p;
    r->size = size;
    r->owner = true;
    snprintf(r->name, sizeof r->name, "%s", name);
    return SVB_OK;
}

svb_status svb_shm_region_open(svb_shm_region *r, const char *name, size_t size, bool writable)
{
    memset(r, 0, sizeof *r);
    r->fd = -1;
    char full[256];
    object_name(name, full, sizeof full);
    const DWORD access = writable ? FILE_MAP_WRITE : FILE_MAP_READ;
    HANDLE h = OpenFileMappingA(access, FALSE, full);
    if (!h) {
        return SVB_ERR_IO;
    }
    MEMORY_BASIC_INFORMATION info;
    void *p = MapViewOfFile(h, access, 0, 0, 0);
    if (!p || VirtualQuery(p, &info, sizeof info) == 0 || info.RegionSize < size) {
        if (p) {
            UnmapViewOfFile(p);
        }
        CloseHandle(h);
        return SVB_ERR_IO;
    }
    r->handle = h;
    r->ptr = p;
    r->size = size;
    snprintf(r->name, sizeof r->name, "%s", name);
    return SVB_OK;
}

void svb_shm_region_close(svb_shm_region *r)
{
    if (r->ptr) {
        UnmapViewOfFile(r->ptr);
    }
    if (r->handle) {
        CloseHandle(r->handle);
    }
    memset(r, 0, sizeof *r);
    r->fd = -1;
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

svb_status svb_shm_region_create(svb_shm_region *r, const char *name, size_t size)
{
    memset(r, 0, sizeof *r);
    r->fd = -1;
    char full[256];
    object_name(name, full, sizeof full);
    const int fd = shm_open(full, O_CREAT | O_RDWR, 0600);
    if (fd < 0) {
        return SVB_ERR_IO;
    }
    if (ftruncate(fd, (off_t)size) != 0) {
        close(fd);
        return SVB_ERR_IO;
    }
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return SVB_ERR_IO;
    }
    memset(p, 0, size);
    r->fd = fd;
    r->ptr = p;
    r->size = size;
    r->owner = true;
    snprintf(r->name, sizeof r->name, "%s", name);
    return SVB_OK;
}

svb_status svb_shm_region_open(svb_shm_region *r, const char *name, size_t size, bool writable)
{
    memset(r, 0, sizeof *r);
    r->fd = -1;
    char full[256];
    object_name(name, full, sizeof full);
    const int fd = shm_open(full, writable ? O_RDWR : O_RDONLY, 0);
    if (fd < 0) {
        return SVB_ERR_IO;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || (size_t)st.st_size < size) {
        close(fd);
        return SVB_ERR_IO;
    }
    void *p = mmap(NULL, size, writable ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return SVB_ERR_IO;
    }
    r->fd = fd;
    r->ptr = p;
    r->size = size;
    snprintf(r->name, sizeof r->name, "%s", name);
    return SVB_OK;
}

void svb_shm_region_close(svb_shm_region *r)
{
    if (r->ptr) {
        munmap(r->ptr, r->size);
    }
    if (r->fd >= 0) {
        close(r->fd);
    }
    if (r->owner) {
        char full[256];
        object_name(r->name, full, sizeof full);
        shm_unlink(full);
    }
    memset(r, 0, sizeof *r);
    r->fd = -1;
}
#endif

/* ---- Pose block ------------------------------------------------------------ */

svb_status svb_shm_create(svb_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    const svb_status st = svb_shm_region_create(&shm->region, name, sizeof(svb_shared_block));
    if (st != SVB_OK) {
        return st;
    }
    shm->block = shm->region.ptr;
    svb_shared_init(shm->block);
    return SVB_OK;
}

svb_status svb_shm_open(svb_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    const svb_status st = svb_shm_region_open(&shm->region, name, sizeof(svb_shared_block), false);
    if (st != SVB_OK) {
        return st;
    }
    shm->block = shm->region.ptr;
    return SVB_OK;
}

void svb_shm_close(svb_shm *shm)
{
    if (shm->block && shm->region.owner) {
        svb_shared_mark_closed(shm->block);
    }
    svb_shm_region_close(&shm->region);
    shm->block = NULL;
}
