// Minimal fsp-srv and IStorage support required to open the game's RomFS.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../compat/settings.h"
#include "../hle.h"
#include "../ipc.h"
#include "../platform.h"
#include "../romfs_image.h"
#include "fs.h"

#define FS_INVALID_ARGUMENT MAKE_RESULT(2, 6001)
#define FS_PATH_NOT_FOUND MAKE_RESULT(2, 1)
#define FS_ENTRY_EXISTS MAKE_RESULT(2, 2)
#define FS_OUT_OF_RESOURCES MAKE_RESULT(2, 3200)

#define FS_MAX_PATH 0x301
#define SAVEFS_PATH_MAX 4096

typedef struct {
    RomfsImage *image;
    uint64_t size;
} RomfsStorage;

static RomfsImage *g_romfs;

bool fs_service_init(const char *romfs_root, char *error, size_t error_size) {
    RomfsImage *image = romfs_image_open(romfs_root, error, error_size);
    if (!image) return false;
    romfs_image_close(g_romfs);
    g_romfs = image;
    return true;
}

static void storage_handler(Service *s, IpcReq *req, IpcResp *resp) {
    RomfsStorage *storage = s->state;
    switch (req->cmd) {
    case 0: {  // Read(offset, size) -> B buffer
        if (req->data_size < 16) { resp->result = FS_INVALID_ARGUMENT; break; }
        uint64_t offset, size;
        memcpy(&offset, req->data, sizeof offset);
        memcpy(&size, req->data + 8, sizeof size);
        IpcBuf *out = out_buf(req, 0);
        if (!out) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (size > out->size) size = out->size;
        if (size > SIZE_MAX) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (romfs_image_pread(storage->image, (void *)(uintptr_t)out->addr, size, offset) < 0) {
            LOG("[fs] RomFS read failed at %llx\n", (unsigned long long)offset);
            resp->result = FS_INVALID_ARGUMENT;
        }
        break;
    }
    case 4:  // GetSize
        OUT(uint64_t, 0) = storage->size;
        resp_size(resp, sizeof(uint64_t));
        break;
    default:
        LOG("[fs] IStorage cmd %u (unsupported)\n", req->cmd);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}


// ------------------------------------------------------------------ save data (IFileSystem)
// OpenSaveDataFileSystem (fsp-srv cmd 51) returns an IFileSystem rooted at a
// simple host-backed directory under a temp path. nn::fs mounts it as save
// data; commands not implemented here are logged with cmd + payload size.
typedef struct { char root[SAVEFS_PATH_MAX]; } SaveFs;

// nn::fs directory entry (FsDirectoryEntry, size 0x310).
#define FS_DIR_ENTRY_SIZE 0x310
typedef struct {
    char name[FS_MAX_PATH];
    uint8_t pad[3];
    int8_t type;          // FsDirEntryType: 0 = Dir, 1 = File
    uint8_t pad2[3];
    int64_t file_size;
} FsDirectoryEntry;

#define FS_DIR_OPEN_READ_DIRS  1u
#define FS_DIR_OPEN_READ_FILES 2u

#define FS_OPEN_READ   1u
#define FS_OPEN_WRITE  2u
#define FS_OPEN_APPEND 4u

// ------------------------------------------------------------------ IFile
typedef struct { int fd; } SaveFile;

static void save_file_handler(Service *s, IpcReq *req, IpcResp *resp) {
    SaveFile *file = s->state;
    switch (req->cmd) {
    case 0: {  // Read(u32 option, u32 pad, s64 offset, u64 size) -> B buffer + u64 bytes_read
        if (req->data_size < 24) { resp->result = FS_INVALID_ARGUMENT; break; }
        int64_t offset;
        uint64_t size;
        memcpy(&offset, req->data + 8, sizeof offset);
        memcpy(&size, req->data + 16, sizeof size);
        IpcBuf *out = out_buf(req, 0);
        if (!out) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (size > out->size) size = out->size;
        if (size > SIZE_MAX) { resp->result = FS_INVALID_ARGUMENT; break; }
        ssize_t got = size ? pread(file->fd, (void *)(uintptr_t)out->addr, (size_t)size, (off_t)offset) : 0;
        if (got < 0) {
            LOG("[fs] IFile read failed: %s\n", strerror(errno));
            resp->result = FS_INVALID_ARGUMENT;
            break;
        }
        OUT(uint64_t, 0) = (uint64_t)got;
        resp_size(resp, sizeof(uint64_t));
        break;
    }
    case 1: {  // Write(u32 option, u32 pad, s64 offset, u64 size) <- A buffer
        if (req->data_size < 24) { resp->result = FS_INVALID_ARGUMENT; break; }
        int64_t offset;
        uint64_t size;
        memcpy(&offset, req->data + 8, sizeof offset);
        memcpy(&size, req->data + 16, sizeof size);
        IpcBuf *in = in_buf(req, 0);
        if (!in) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (size > in->size) size = in->size;
        if (size > SIZE_MAX) { resp->result = FS_INVALID_ARGUMENT; break; }
        ssize_t wrote = size ? pwrite(file->fd, (const void *)(uintptr_t)in->addr, (size_t)size, (off_t)offset) : 0;
        if (wrote < 0) {
            LOG("[fs] IFile write failed: %s\n", strerror(errno));
            resp->result = FS_INVALID_ARGUMENT;
            break;
        }
        break;
    }
    case 2:  // Flush
        if (fsync(file->fd) != 0) resp->result = FS_INVALID_ARGUMENT;
        break;
    case 3: {  // SetSize(s64)
        if (req->data_size < 8) { resp->result = FS_INVALID_ARGUMENT; break; }
        int64_t sz;
        memcpy(&sz, req->data, sizeof sz);
        if (sz < 0 || ftruncate(file->fd, (off_t)sz) != 0) resp->result = FS_INVALID_ARGUMENT;
        break;
    }
    case 4: {  // GetSize -> s64
        struct stat st;
        if (fstat(file->fd, &st) != 0) { resp->result = FS_INVALID_ARGUMENT; break; }
        OUT(int64_t, 0) = (int64_t)st.st_size;
        resp_size(resp, sizeof(int64_t));
        break;
    }
    case 5: {  // OperateRange(u32 op, u32 pad, s64 off, s64 len) -> FsRangeInfo (0x38)
        // No special range support; return a zeroed FsRangeInfo on success.
        memset(resp->data, 0, 0x38);
        resp_size(resp, 0x38);
        break;
    }
    default:
        LOG("[fs] IFile cmd %u (unsupported, %u bytes)\n", req->cmd, req->data_size);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}

static void save_file_on_close(Service *s) {
    SaveFile *file = s->state;
    if (file) {
        if (file->fd >= 0) close(file->fd);
        free(file);
    }
    free((void *)s->name);
    free(s);
}

// ------------------------------------------------------------------ IDirectory
typedef struct { FsDirectoryEntry *entries; size_t count; size_t cursor; } SaveDir;

static void save_dir_handler(Service *s, IpcReq *req, IpcResp *resp) {
    SaveDir *dir = s->state;
    switch (req->cmd) {
    case 0: {  // Read -> s64 entries_read + B buffer FsDirectoryEntry[]
        IpcBuf *out = out_buf(req, 0);
        uint64_t n = 0;
        if (out) {
            uint64_t max_entries = out->size / FS_DIR_ENTRY_SIZE;
            n = dir->count - dir->cursor;
            if (n > max_entries) n = max_entries;
            if (n) memcpy((void *)(uintptr_t)out->addr, dir->entries + dir->cursor,
                          (size_t)n * FS_DIR_ENTRY_SIZE);
            dir->cursor += (size_t)n;
        }
        OUT(int64_t, 0) = (int64_t)n;
        resp_size(resp, sizeof(int64_t));
        break;
    }
    case 1:  // GetEntryCount -> s64
        OUT(int64_t, 0) = (int64_t)dir->count;
        resp_size(resp, sizeof(int64_t));
        break;
    default:
        LOG("[fs] IDirectory cmd %u (unsupported, %u bytes)\n", req->cmd, req->data_size);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}

static void save_dir_on_close(Service *s) {
    SaveDir *dir = s->state;
    if (dir) { free(dir->entries); free(dir); }
    free((void *)s->name);
    free(s);
}

// ------------------------------------------------------------------ IFileSystem helpers
static bool read_guest_path_at(IpcReq *req, int idx, char *out, size_t out_size) {
    IpcBuf *pb = in_buf(req, idx);
    if (!pb || pb->size == 0 || !pb->addr) return false;
    size_t n = (size_t)pb->size;
    if (n > out_size - 1) n = out_size - 1;
    memcpy(out, (const void *)(uintptr_t)pb->addr, n);
    out[n] = 0;
    // guest strings are NUL-terminated within the buffer; trim trailing pad.
    out[out_size - 1] = 0;
    return true;
}

static bool read_guest_path(IpcReq *req, char *out, size_t out_size) {
    return read_guest_path_at(req, 0, out, out_size);
}

// Map an nn::fs guest path ("/", "/foo/bar") onto a host path under root.
// Rejects "." / ".." / backslash traversal. Returns false on invalid input.
static bool map_path(SaveFs *fs, const char *guest, char *out, size_t out_size) {
    if (!guest) return false;
    size_t root_len = strlen(fs->root);
    if (root_len + 1 >= out_size) return false;
    memcpy(out, fs->root, root_len);
    size_t used = root_len;
    // tokenize on '/'
    const char *p = guest;
    while (*p == '/') p++;
    while (*p) {
        const char *start = p;
        while (*p && *p != '/') p++;
        size_t len = (size_t)(p - start);
        while (*p == '/') p++;
        if (len == 0) continue;
        if (len == 1 && start[0] == '.') continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') return false;
        if (memchr(start, '\\', len)) return false;
        if (used + 1 + len + 1 > out_size) return false;
        out[used++] = '/';
        memcpy(out + used, start, len);
        used += len;
        out[used] = 0;
    }
    if (used == root_len) { out[used++] = '/'; out[used] = 0; }  // root itself
    // normalize trailing
    out[used] = 0;
    return true;
}

static int host_open_path(const char *host, int flags) { return open(host, flags, 0644); }

static bool remove_tree_host(const char *path) {
    struct stat st;
#ifdef _WIN32
    if (stat(path, &st) != 0) return errno == ENOENT;
#else
    if (lstat(path, &st) != 0) return errno == ENOENT;
#endif
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return false;
        bool ok = true;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char child[SAVEFS_PATH_MAX];
            int n = snprintf(child, sizeof child, "%s/%s", path, de->d_name);
            if (n <= 0 || (size_t)n >= sizeof child || !remove_tree_host(child)) ok = false;
        }
        closedir(d);
        if (rmdir(path) != 0 && errno != ENOENT) ok = false;
        return ok;
    }
    return unlink(path) == 0 || errno == ENOENT;
}

static bool clean_dir_host(const char *path) {
    DIR *d = opendir(path);
    if (!d) return false;
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char child[SAVEFS_PATH_MAX];
        int n = snprintf(child, sizeof child, "%s/%s", path, de->d_name);
        if (n <= 0 || (size_t)n >= sizeof child || !remove_tree_host(child)) ok = false;
    }
    closedir(d);
    return ok;
}

// ------------------------------------------------------------------ IFileSystem
static void save_fs_handler(Service *s, IpcReq *req, IpcResp *resp) {
    SaveFs *fs = s->state;
    char guest[SAVEFS_PATH_MAX];
    char host[SAVEFS_PATH_MAX];
    bool have_path = read_guest_path(req, guest, sizeof guest);

    switch (req->cmd) {
    case 0: {  // CreateFile(u32 option, u64 size) + x path
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        int64_t size = 0;
        if (req->data_size >= 16) memcpy(&size, req->data + 8, sizeof size);
        else if (req->data_size >= 12) memcpy(&size, req->data + 4, sizeof size);
        if (size < 0) { resp->result = FS_INVALID_ARGUMENT; break; }
        int fd = host_open_path(host, O_CREAT | O_EXCL | O_RDWR);
        if (fd < 0) { resp->result = errno == EEXIST ? FS_ENTRY_EXISTS : FS_INVALID_ARGUMENT; break; }
        if (size > 0 && ftruncate(fd, (off_t)size) != 0) { close(fd); unlink(host); resp->result = FS_INVALID_ARGUMENT; break; }
        close(fd);
        break;
    }
    case 1:  // DeleteFile + x path
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (unlink(host) != 0) resp->result = errno == ENOENT ? FS_PATH_NOT_FOUND : FS_INVALID_ARGUMENT;
        break;
    case 2:  // CreateDirectory + x path
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (mkdir(host, 0755) != 0) resp->result = errno == EEXIST ? FS_ENTRY_EXISTS : FS_INVALID_ARGUMENT;
        break;
    case 3:  // DeleteDirectory + x path
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        if (rmdir(host) != 0) resp->result = errno == ENOENT ? FS_PATH_NOT_FOUND : FS_INVALID_ARGUMENT;
        break;
    case 4: {  // DeleteDirectoryRecursively + x path
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        struct stat st;
        if (stat(host, &st) != 0) { resp->result = FS_PATH_NOT_FOUND; break; }
        if (!remove_tree_host(host)) resp->result = FS_INVALID_ARGUMENT;
        break;
    }
    case 5: case 6: {  // RenameFile/RenameDirectory + two x paths
        char guest_dst[SAVEFS_PATH_MAX];
        char host_dst[SAVEFS_PATH_MAX];
        if (!have_path || !read_guest_path_at(req, 1, guest_dst, sizeof guest_dst) ||
            !map_path(fs, guest, host, sizeof host) ||
            !map_path(fs, guest_dst, host_dst, sizeof host_dst)) {
            resp->result = FS_INVALID_ARGUMENT;
            break;
        }
        if (rename(host, host_dst) != 0) {
            if (errno == ENOENT) resp->result = FS_PATH_NOT_FOUND;
            else if (errno == EEXIST) resp->result = FS_ENTRY_EXISTS;
            else resp->result = FS_INVALID_ARGUMENT;
        }
        break;
    }
    case 7: {  // GetEntryType + x path -> u32 FsDirEntryType
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        struct stat st;
        if (stat(host, &st) != 0) { resp->result = FS_PATH_NOT_FOUND; break; }
        OUT(uint32_t, 0) = S_ISDIR(st.st_mode) ? 0u : 1u;  // 0=Dir, 1=File
        resp_size(resp, sizeof(uint32_t));
        break;
    }
    case 8: {  // OpenFile(u32 mode) + x path -> IFile
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        uint32_t mode = req->data_size >= 4 ? IN(uint32_t, 0) : 0;
        bool want_write = (mode & FS_OPEN_WRITE) || (mode & FS_OPEN_APPEND);
        int flags = want_write ? O_RDWR : O_RDONLY;
        int fd = host_open_path(host, flags);
        if (fd < 0) { resp->result = errno == ENOENT ? FS_PATH_NOT_FOUND : FS_INVALID_ARGUMENT; break; }
        SaveFile *file = calloc(1, sizeof *file);
        if (!file) { close(fd); resp->result = FS_OUT_OF_RESOURCES; break; }
        file->fd = fd;
        Service *object = service_new("IFile", save_file_handler, file);
        if (!object) { close(fd); free(file); resp->result = FS_OUT_OF_RESOURCES; break; }
        object->on_close = save_file_on_close;
        ipc_return_object(resp, object);
        break;
    }
    case 9: {  // OpenDirectory(u32 mode) + x path -> IDirectory
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        uint32_t mode = req->data_size >= 4 ? IN(uint32_t, 0) : (FS_DIR_OPEN_READ_DIRS | FS_DIR_OPEN_READ_FILES);
        DIR *d = opendir(host);
        if (!d) { resp->result = errno == ENOENT ? FS_PATH_NOT_FOUND : FS_INVALID_ARGUMENT; break; }
        SaveDir *sd = calloc(1, sizeof *sd);
        if (!sd) { closedir(d); resp->result = FS_OUT_OF_RESOURCES; break; }
        size_t cap = 0;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            int is_dir;
            char child[SAVEFS_PATH_MAX];
            snprintf(child, sizeof child, "%s/%s", host, de->d_name);
            struct stat st;
            is_dir = stat(child, &st) == 0 && S_ISDIR(st.st_mode);
            if (is_dir && !(mode & FS_DIR_OPEN_READ_DIRS)) continue;
            if (!is_dir && !(mode & FS_DIR_OPEN_READ_FILES)) continue;
            if (sd->count == cap) {
                cap = cap ? cap * 2 : 8;
                FsDirectoryEntry *ne = realloc(sd->entries, cap * sizeof *ne);
                if (!ne) { closedir(d); free(sd->entries); free(sd); resp->result = FS_OUT_OF_RESOURCES; break; }
                sd->entries = ne;
            }
            FsDirectoryEntry *e = &sd->entries[sd->count++];
            memset(e, 0, sizeof *e);
            snprintf(e->name, sizeof e->name, "%s", de->d_name);
            e->type = is_dir ? 0 : 1;
            e->file_size = (!is_dir && stat(child, &st) == 0) ? (int64_t)st.st_size : 0;
        }
        closedir(d);
        if (resp->result != 0) break;
        Service *object = service_new("IDirectory", save_dir_handler, sd);
        if (!object) { free(sd->entries); free(sd); resp->result = FS_OUT_OF_RESOURCES; break; }
        object->on_close = save_dir_on_close;
        ipc_return_object(resp, object);
        break;
    }
    case 10:  // Commit
        break;  // host FS is already durable
    case 11: {  // GetFreeSpaceSize + x path -> s64
        OUT(int64_t, 0) = 0x40000000;  // 1 GiB pretend free
        resp_size(resp, sizeof(int64_t));
        break;
    }
    case 12: {  // GetTotalSpaceSize + x path -> s64
        OUT(int64_t, 0) = 0x40000000;
        resp_size(resp, sizeof(int64_t));
        break;
    }
    case 13: {  // CleanDirectoryRecursively + x path
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        struct stat st;
        if (stat(host, &st) != 0) { resp->result = FS_PATH_NOT_FOUND; break; }
        if (!clean_dir_host(host)) resp->result = FS_INVALID_ARGUMENT;
        break;
    }
    case 14: {  // GetFileTimeStampRaw + x path -> FsTimeStampRaw (0x20)
        if (!have_path || !map_path(fs, guest, host, sizeof host)) { resp->result = FS_INVALID_ARGUMENT; break; }
        struct stat st;
        if (stat(host, &st) != 0) { resp->result = FS_PATH_NOT_FOUND; break; }
        memset(resp->data, 0, 0x20);
        OUT(uint64_t, 0) = (uint64_t)st.st_ctime;
        OUT(uint64_t, 8) = (uint64_t)st.st_mtime;
        OUT(uint64_t, 16) = (uint64_t)st.st_atime;
        OUT(uint8_t, 24) = 1;  // is_valid
        resp_size(resp, 0x20);
        break;
    }
    case 15:  // QueryEntry
        LOG("[fs] IFileSystem cmd 15 QueryEntry (unsupported, %u bytes)\n", req->data_size);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    case 16:  // GetFileSystemAttribute -> FsFileSystemAttribute
        memset(resp->data, 0, 0x40);
        OUT(uint8_t, 0) = 1;   // dir_name_length_max_has_value
        OUT(uint8_t, 1) = 1;   // file_name_length_max_has_value
        OUT(uint32_t, 8) = 768;   // dir_name_length_max
        OUT(uint32_t, 12) = 768;  // file_name_length_max
        resp_size(resp, 0x40);
        break;
    default:
        LOG("[fs] IFileSystem cmd %u (unsupported, %u bytes)\n", req->cmd, req->data_size);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}

static void save_fs_on_close(Service *s) {
    SaveFs *fs = s->state;
    free(fs);
    free((void *)s->name);
    free(s);
}

static bool mkdir_recursive(const char *path) {
    char tmp[SAVEFS_PATH_MAX];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof tmp) return false;
    memcpy(tmp, path, len + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

static bool env_is_one(const char *name) {
    const char *v = getenv(name);
    return v && strcmp(v, "1") == 0;
}

// Deterministic runs start from an empty save; PAPERCUT_EPHEMERAL_SAVE=0 makes them use PAPERCUT_SAVE_DIR instead.
static bool save_is_ephemeral(void) {
    const char *v = getenv("PAPERCUT_EPHEMERAL_SAVE");
    if (v && *v) return strcmp(v, "1") == 0;
    return env_is_one("PAPERCUT_VIRTUAL_TIME") || env_is_one("PAPERCUT_PROBE");
}

#define MAX_CREATED_SAVE_ROOTS 16
static char g_created_save_roots[MAX_CREATED_SAVE_ROOTS][SAVEFS_PATH_MAX];
static size_t g_created_save_root_count;

static bool persistent_save_root(char *out, size_t out_size) {
    const char *dir = getenv("PAPERCUT_SAVE_DIR");
    if (!dir || !*dir) dir = g_settings.save_dir;
    if (!dir || !*dir) dir = "save";
    int n = snprintf(out, out_size, "%s", dir);
    return n > 0 && (size_t)n < out_size;
}

// fsp-srv cmd 51 OpenSaveDataFileSystem:
//   in: { u8 save_data_space_id; u8 pad[7]; FsSaveDataAttribute attr (0x40); ... }
//   out: Result + one IFileSystem object.
static uint64_t save_attr_hash(const uint8_t *data, size_t size) {
    size_t n = size < 8 + 0x40 ? size : 8 + 0x40;
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) {
        hash ^= data[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

static void copy_file_if_exists(const char *src_path, const char *dst_path) {
    FILE *in = fopen(src_path, "rb");
    if (!in) return;
    FILE *out = fopen(dst_path, "wb");
    if (!out) {
        fclose(in);
        return;
    }
    char buf[4096];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    if (ferror(in)) ok = false;
    fclose(in);
    if (fclose(out) != 0 || !ok) remove(dst_path);
}

static Service *open_save_data_file_system(const uint8_t *data, size_t data_size) {
    SaveFs *fs = calloc(1, sizeof *fs);
    if (!fs) return NULL;
    bool ephemeral = save_is_ephemeral();
    if (ephemeral) {
        const char *tmp = getenv("TMPDIR");
        if (!tmp || !*tmp) tmp = "/tmp";
        snprintf(fs->root, sizeof fs->root, "%s/papercut-save-XXXXXX", tmp);
        if (!mkdtemp(fs->root)) { free(fs); return NULL; }
    } else {
        char root[SAVEFS_PATH_MAX];
        if (!persistent_save_root(root, sizeof root)) { free(fs); return NULL; }
        bool has_attr = false;
        if (data && data_size > 0) {
            size_t n = data_size < 8 + 0x40 ? data_size : 8 + 0x40;
            for (size_t i = 0; i < n; i++) {
                if (data[i] != 0) { has_attr = true; break; }
            }
        }
        if (has_attr) {
            uint64_t hash = save_attr_hash(data, data_size);
            snprintf(fs->root, sizeof fs->root, "%s/save-%016llx", root,
                     (unsigned long long)hash);
        } else {
            snprintf(fs->root, sizeof fs->root, "%s", root);
        }
        if (!mkdir_recursive(fs->root)) { free(fs); return NULL; }
        if (has_attr) {
            char dst_save[SAVEFS_PATH_MAX];
            char src_save[SAVEFS_PATH_MAX];
            struct stat st;
            if (snprintf(dst_save, sizeof dst_save, "%s/save.bin", fs->root) < (int)sizeof dst_save &&
                snprintf(src_save, sizeof src_save, "%s/save.bin", root) < (int)sizeof src_save &&
                stat(dst_save, &st) != 0 &&
                stat(src_save, &st) == 0 && S_ISREG(st.st_mode)) {
                copy_file_if_exists(src_save, dst_save);
                char dst_ver[SAVEFS_PATH_MAX];
                char src_ver[SAVEFS_PATH_MAX];
                if (snprintf(dst_ver, sizeof dst_ver, "%s/version.bin", fs->root) < (int)sizeof dst_ver &&
                    snprintf(src_ver, sizeof src_ver, "%s/version.bin", root) < (int)sizeof src_ver) {
                    copy_file_if_exists(src_ver, dst_ver);
                }
                LOG("[fs] migrated save data from %s to %s\n", root, fs->root);
            }
        }
    }
    Service *object = service_new("IFileSystem", save_fs_handler, fs);
    if (!object) {
        if (ephemeral) rmdir(fs->root);
        free(fs);
        return NULL;
    }
    object->on_close = save_fs_on_close;
    LOG("[fs] opened save data filesystem at %s\n", fs->root);
    return object;
}

static void fsp_srv_impl(Service *s, IpcReq *req, IpcResp *resp) {
    (void)s;
    switch (req->cmd) {
    case 1:  // SetCurrentProcess
        break;
    case 22: {  // CreateSaveDataFileSystem(attr, creation_info, meta) -> Result only
        if (save_is_ephemeral()) {
            break;  // ephemeral save data is created fresh per process
        }
        char root[SAVEFS_PATH_MAX];
        if (!persistent_save_root(root, sizeof root)) {
            resp->result = FS_INVALID_ARGUMENT;
            break;
        }
        for (size_t i = 0; i < g_created_save_root_count; i++) {
            if (!strcmp(g_created_save_roots[i], root)) {
                resp->result = FS_ENTRY_EXISTS;
                break;
            }
        }
        if (resp->result == FS_ENTRY_EXISTS) break;
        if (g_created_save_root_count >= MAX_CREATED_SAVE_ROOTS) {
            resp->result = FS_OUT_OF_RESOURCES;
            break;
        }
        if (!mkdir_recursive(root)) { resp->result = FS_INVALID_ARGUMENT; break; }
        snprintf(g_created_save_roots[g_created_save_root_count++], SAVEFS_PATH_MAX, "%s", root);
        break;
    }
    case 51: {  // OpenSaveDataFileSystem(space_id, attr) -> IFileSystem
        Service *object = open_save_data_file_system(req->data, req->data_size);
        if (!object) { resp->result = FS_OUT_OF_RESOURCES; break; }
        ipc_return_object(resp, object);
        break;
    }
    case 200:  // OpenDataStorageByCurrentProcess
    case 201:  // OpenDataStorageByDataId (AOC; serve from mounted content)
    case 202: {  // OpenPatchDataStorageByCurrentProcess (v1.1.0+ update patch layer)
        if (!g_romfs) { resp->result = FS_INVALID_ARGUMENT; break; }
        RomfsStorage *storage = calloc(1, sizeof *storage);
        if (!storage) { resp->result = MAKE_RESULT(2, 2); break; }
        storage->image = g_romfs;
        storage->size = romfs_image_size(g_romfs);
        Service *object = service_new("IStorage(romfs)", storage_handler, storage);
        if (!object) { free(storage); resp->result = MAKE_RESULT(2, 2); break; }
        LOG("[fs] opened RomFS storage (%llu bytes)\n", (unsigned long long)storage->size);
        ipc_return_object(resp, object);
        break;
    }
    default:
        LOG("[fs] fsp-srv cmd %u (unsupported)\n", req->cmd);
        resp->result = FS_INVALID_ARGUMENT;
        break;
    }
}

Service *fs_service_new(void) { return service_new("fsp-srv", fsp_srv_impl, NULL); }

SERVICE("fsp-srv", fsp_srv_handler) {
    fsp_srv_impl(s, req, resp);
}
