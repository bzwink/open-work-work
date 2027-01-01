/*
 * casc.c - reads single files out of a local Warcraft III: Reforged install (CASC storage), read only.
 *
 * .build.info names the build's configuration, which names the root of the TVFS path table. A path leads to one or
 * more encoding keys, the .idx files say where each key lies in Data/data/data.NNN, and a BLTE container holds the
 * bytes. Files the player's own install lacks are simply absent; nothing is downloaded, written or cached on disk.
 */
#include "casc.h"
#include "common.h"
#include <dirent.h>
#include <zlib.h>
#include <stdlib.h>
#undef far

enum {
    CASC_KEY = 9,           // bytes of an encoding key that the indices keep
    CASC_BUCKETS = 16,      // .idx files, one per bucket
    CASC_SPAN_HEAD = 30,    // bytes before the BLTE container in data.NNN
    CASC_IDX_ENTRY = 18,    // bytes of an .idx record
    CASC_MAX_VFS = 1024,    // nested path tables
    CASC_MAX_DEPTH = 64,    // folders inside folders, so that a broken table ends
    CASC_MAX_CHUNKS = 65536,
};
#define CASC_MAX_FILE (256u << 20) // bytes; larger files are films, which nothing here reads

typedef struct { uint8_t key[CASC_KEY]; uint8_t used; uint16_t archive; uint32_t offset, size; } cascSpot_t;
typedef struct { uint64_t name; uint32_t first, count; } cascName_t;
typedef struct { uint8_t key[CASC_KEY]; } cascKey_t;

struct casc_s {
    char dir[1024];
    cascSpot_t *spots;
    cascName_t *names;
    cascKey_t *keys, vfs[CASC_MAX_VFS];
    uint32_t spot_mask, name_mask, num_names, num_keys, max_keys, num_vfs;
};

typedef struct { uint8_t *data; uint32_t size; } cascBytes_t;

/* One path table while it is read. */
typedef struct {
    casc_t *casc;
    uint8_t const *data;
    uint32_t size, key_size, offset_size;
    uint32_t path, path_end, files, files_end, keys, keys_end;
    char *name; /* the path so far, shared by every level */
    uint32_t name_size;
} cascTable_t;

static uint32_t Casc_Big(uint8_t const *p, uint32_t bytes) {
    uint32_t v = 0;
    while (bytes--) v = v << 8 | *p++;
    return v;
}

/* Whether `length` bytes at `at` lie inside `size`, without a sum that a damaged file could make wrap. */
static bool Casc_Inside(uint32_t size, uint32_t at, uint32_t length) { return at <= size && length <= size - at; }

static uint32_t Casc_Little(uint8_t const *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static cascBytes_t Casc_Slurp(cstring_t path) {
    cascBytes_t out = { 0 };
    FILE *fp = fopen(path, "rb");
    long size;
    if (!fp) return out;
    if (!fseek(fp, 0, SEEK_END) && (size = ftell(fp)) > 0 && size < (long)CASC_MAX_FILE && !fseek(fp, 0, SEEK_SET) &&
        (out.data = malloc((size_t)size + 1))) {
        if (fread(out.data, 1, (size_t)size, fp) == (size_t)size) out.data[out.size = (uint32_t)size] = 0;
        else free(out.data), out.data = NULL;
    }
    fclose(fp);
    return out;
}

static uint64_t Casc_HashName(cstring_t name) {
    uint64_t h = 14695981039346656037ull;
    for (; *name; name++) {
        char const c = *name == '\\' ? '/' : (char)(*name >= 'A' && *name <= 'Z' ? *name + 32 : *name);
        h = (h ^ (uint8_t)c) * 1099511628211ull;
    }
    return h ? h : 1;
}

static uint32_t Casc_HashKey(uint8_t const *key) { return Casc_Little(key) * 2654435761u ^ Casc_Little(key + 4); }

static cascSpot_t *Casc_Spot(casc_t const *casc, uint8_t const *key) {
    uint32_t i = Casc_HashKey(key) & casc->spot_mask;
    while (casc->spots[i].used && memcmp(casc->spots[i].key, key, CASC_KEY)) i = (i + 1) & casc->spot_mask;
    return casc->spots + i;
}

static cascName_t *Casc_Name(casc_t const *casc, uint64_t name) {
    uint32_t i = (uint32_t)(name ^ name >> 32) & casc->name_mask;
    while (casc->names[i].name && casc->names[i].name != name) i = (i + 1) & casc->name_mask;
    return casc->names + i;
}

/* The bytes of one BLTE container, or none when it is broken or encrypted. */
static cascBytes_t Casc_Unpack(uint8_t const *in, uint32_t size, uint32_t want) {
    cascBytes_t out = { 0 };
    uint32_t head, count = 1, at, room;
    if (size < 9 || memcmp(in, "BLTE", 4)) return out;
    head = Casc_Big(in + 4, 4);
    if (head) {
        if (size < 12 || head > size || (count = Casc_Big(in + 9, 3)) > CASC_MAX_CHUNKS || 12 + count * 24 > head) return out;
        room = 0;
        FOR_LOOP(i, count) {
            uint32_t const plain = Casc_Big(in + 16 + i * 24, 4);
            if (plain > CASC_MAX_FILE - room) return out;
            room += plain;
        }
    } else {
        room = want;
    }
    if (!room || !(out.data = malloc((size_t)room + 1))) return out;
    at = head ? head : 8;
    FOR_LOOP(i, count) {
        uint32_t const packed = head ? Casc_Big(in + 12 + i * 24, 4) : size - at;
        uLongf plain = room - out.size;
        bool ok = packed > 1 && packed <= size - at;
        if (ok && in[at] == 'N') {
            if ((ok = packed - 1 <= plain)) memcpy(out.data + out.size, in + at + 1, plain = packed - 1);
        } else {
            ok = ok && in[at] == 'Z' && uncompress(out.data + out.size, &plain, in + at + 1, packed - 1) == Z_OK;
        }
        if (!ok) { free(out.data); return (cascBytes_t){ 0 }; }
        out.size += (uint32_t)plain, at += packed;
    }
    out.data[out.size] = 0;
    return out;
}

static cascBytes_t Casc_ReadKey(casc_t const *casc, uint8_t const *key) {
    cascSpot_t const *spot = Casc_Spot(casc, key);
    cascBytes_t out = { 0 };
    char path[1100];
    uint8_t *raw;
    FILE *fp;
    if (!spot->used || spot->size <= CASC_SPAN_HEAD || spot->size > CASC_MAX_FILE) return out;
    snprintf(path, sizeof(path), "%s/Data/data/data.%03u", casc->dir, spot->archive);
    if (!(fp = fopen(path, "rb"))) return out;
    uint32_t const size = spot->size - CASC_SPAN_HEAD;
    /* A container without a chunk table does not tell its plain size; the only ones are small tables. */
    if ((raw = malloc(size)) && !fseek(fp, (long)spot->offset + CASC_SPAN_HEAD, SEEK_SET) && fread(raw, 1, size, fp) == size)
        out = Casc_Unpack(raw, size, MIN(CASC_MAX_FILE, size * 16u + 65536u));
    free(raw);
    fclose(fp);
    return out;
}

static void Casc_ReadTable(casc_t *casc, uint8_t const *key, string_t name, uint32_t name_size);

static void Casc_AddName(cascTable_t const *t, uint32_t at) {
    casc_t *casc = t->casc;
    uint32_t count, first = casc->num_keys;
    if (at >= t->files_end - t->files) return;
    at += t->files;
    count = t->data[at++];
    if (!count || count > 224 || at + count * (8 + t->offset_size) > t->files_end) return;
    if (casc->num_keys + count > casc->max_keys) return;
    FOR_LOOP(i, count) {
        uint32_t const ofs = Casc_Big(t->data + at + 8, t->offset_size);
        at += 8 + t->offset_size;
        if (!Casc_Inside(t->keys_end - t->keys, ofs, CASC_KEY)) { casc->num_keys = first; return; }
        memcpy(casc->keys[casc->num_keys++].key, t->data + t->keys + ofs, CASC_KEY);
    }
    if (count == 1) FOR_LOOP(i, casc->num_vfs) {
        size_t const len = strlen(t->name);
        if (memcmp(casc->vfs[i].key, casc->keys[first].key, CASC_KEY) || len + 2 > t->name_size) continue;
        cascKey_t const nested = casc->keys[first];
        t->name[len] = ':', t->name[len + 1] = 0;
        casc->num_keys = first;
        Casc_ReadTable(casc, nested.key, t->name, t->name_size);
        t->name[len] = 0;
        return;
    }
    if (casc->num_names * 2 > casc->name_mask) return;
    cascName_t *slot = Casc_Name(casc, Casc_HashName(t->name));
    if (!slot->name) casc->num_names++;
    *slot = (cascName_t){ Casc_HashName(t->name), first, count };
}

static void Casc_WalkTable(cascTable_t const *t, uint32_t at, uint32_t end, uint32_t depth) {
    size_t const base = strlen(t->name);
    size_t len = base;
    if (depth > CASC_MAX_DEPTH) return;
#define PUT(c) do { if (len + 1 < t->name_size) t->name[len++] = (char)(c), t->name[len] = 0; } while (0)
    while (at < end) {
        bool slash = false;
        if (!t->data[at]) { PUT('/'); at++; }
        if (at < end && t->data[at] != 0xff) {
            uint32_t const n = t->data[at++];
            if (n > end - at) break;
            FOR_LOOP(i, n) PUT(t->data[at + i]);
            at += n;
        }
        if (at < end && !t->data[at]) slash = true, at++;
        if (at < end && t->data[at] == 0xff && end - at >= 5) {
            uint32_t const value = Casc_Big(t->data + at + 1, 4);
            if (slash) PUT('/');
            at += 5;
            if (value & 0x80000000u) {
                uint32_t const size = value & 0x7fffffffu;
                if (size < 4 || size - 4 > end - at) break;
                Casc_WalkTable(t, at, at + size - 4, depth + 1);
                at += size - 4;
            } else {
                Casc_AddName(t, value);
            }
            t->name[len = base] = 0;
            continue;
        }
        if (at < end || slash) PUT('/');
    }
#undef PUT
    t->name[base] = 0;
}

static void Casc_ReadTable(casc_t *casc, uint8_t const *key, string_t name, uint32_t name_size) {
    cascBytes_t const file = Casc_ReadKey(casc, key);
    uint8_t const *d = file.data;
    if (file.size >= 38 && !memcmp(d, "TVFS", 4)) {
        cascTable_t t = { .casc = casc, .data = d, .size = file.size, .key_size = d[6], .name = name, .name_size = name_size };
        uint32_t const ps = Casc_Big(d + 16, 4), fs = Casc_Big(d + 24, 4), ks = Casc_Big(d + 32, 4);
        t.path = Casc_Big(d + 12, 4), t.path_end = t.path + ps;
        t.files = Casc_Big(d + 20, 4), t.files_end = t.files + fs;
        t.keys = Casc_Big(d + 28, 4), t.keys_end = t.keys + ks;
        t.offset_size = ks > 0xffffff ? 4 : ks > 0xffff ? 3 : ks > 0xff ? 2 : 1;
        if (t.key_size >= CASC_KEY && ps && Casc_Inside(file.size, t.path, ps) && Casc_Inside(file.size, t.files, fs) &&
            Casc_Inside(file.size, t.keys, ks)) {
            if (d[t.path] == 0xff) t.path += 5;
            Casc_WalkTable(&t, t.path, t.path_end, 0);
        }
    }
    free(file.data);
}

/* The newest .idx of each bucket: its name is the bucket and a version that counts up with every change of the install,
 * both in hex. */
static void Casc_FindIndices(casc_t const *casc, uint32_t newest[CASC_BUCKETS]) {
    char path[1100];
    snprintf(path, sizeof(path), "%s/Data/data", casc->dir);
    DIR *dir = opendir(path);
    if (!dir) return;
    for (struct dirent *file; (file = readdir(dir));) {
        unsigned bucket, version;
        int end = 0;
        if (sscanf(file->d_name, "%2x%8x.idx%n", &bucket, &version, &end) == 2 && end == 14 && !file->d_name[end] &&
            bucket < CASC_BUCKETS)
            newest[bucket] = MAX(newest[bucket], version);
    }
    closedir(dir);
}

static bool Casc_ReadIndices(casc_t *casc) {
    cascBytes_t files[CASC_BUCKETS] = { 0 };
    uint32_t newest[CASC_BUCKETS] = { 0 }, total = 0, slots = 1024;
    Casc_FindIndices(casc, newest);
    FOR_LOOP(bucket, CASC_BUCKETS) {
        char path[1100];
        if (!newest[bucket]) continue;
        snprintf(path, sizeof(path), "%s/Data/data/%02x%08x.idx", casc->dir, bucket, newest[bucket]);
        files[bucket] = Casc_Slurp(path);
        total += files[bucket].size / CASC_IDX_ENTRY;
    }
    while (slots < total * 2) slots *= 2;
    casc->spot_mask = slots - 1;
    casc->spots = calloc(slots, sizeof(*casc->spots));
    FOR_LOOP(bucket, CASC_BUCKETS) {
        uint8_t const *d = files[bucket].data;
        if (casc->spots && files[bucket].size > 48) {
            uint32_t at = (8 + Casc_Little(d) + 15) & ~15u;
            uint32_t const bytes = at + 8 <= files[bucket].size ? Casc_Little(d + at) : 0;
            at += 8;
            for (uint32_t p = at; p + CASC_IDX_ENTRY <= files[bucket].size && p - at + CASC_IDX_ENTRY <= bytes; p += CASC_IDX_ENTRY) {
                cascSpot_t *spot = Casc_Spot(casc, d + p);
                if (spot->used) continue;
                memcpy(spot->key, d + p, CASC_KEY);
                uint32_t const low = Casc_Big(d + p + 10, 4);
                spot->used = 1;
                spot->archive = (uint16_t)((uint32_t)d[p + 9] << 2 | low >> 30);
                spot->offset = low & 0x3fffffffu;
                spot->size = Casc_Little(d + p + 14);
            }
        }
        free(files[bucket].data);
    }
    return casc->spots && total;
}

static bool Casc_Hex(cstring_t text, uint8_t *key) {
    FOR_LOOP(i, CASC_KEY) {
        unsigned v;
        if (sscanf(text + i * 2, "%2x", &v) != 1) return false;
        key[i] = (uint8_t)v;
    }
    return true;
}

/* The build's configuration key: the column "Build Key" of the active w3 row in .build.info. */
static bool Casc_BuildKey(cstring_t dir, char key[33]) {
    char path[1100];
    snprintf(path, sizeof(path), "%s/.build.info", dir);
    cascBytes_t const info = Casc_Slurp(path);
    int want = -1, active = -1;
    char *line = (char *)info.data;
    bool found = false;
    for (bool head = true; line && *line && !found; head = false) {
        char *next = strchr(line, '\n'), *field = line, value[64] = { 0 };
        bool is_active = active < 0;
        if (next) *next++ = 0;
        for (int column = 0; field; column++) {
            char *bar = strchr(field, '|');
            if (bar) *bar++ = 0;
            if (head && !strncmp(field, "Build Key!", 10)) want = column;
            if (head && !strncmp(field, "Active!", 7)) active = column;
            if (!head && column == want) snprintf(value, sizeof(value), "%s", field);
            if (!head && column == active) is_active = field[0] == '1';
            field = bar;
        }
        if (!head && is_active && strlen(value) == 32) memcpy(key, value, 33), found = true;
        line = next;
    }
    free(info.data);
    return found;
}

static bool Casc_ReadConfig(casc_t *casc, uint8_t root[CASC_KEY]) {
    char key[33], path[1100];
    bool found = false;
    if (!Casc_BuildKey(casc->dir, key)) return false;
    snprintf(path, sizeof(path), "%s/Data/config/%.2s/%.2s/%s", casc->dir, key, key + 2, key);
    cascBytes_t const config = Casc_Slurp(path);
    for (char *line = (char *)config.data; line && *line;) {
        char *next = strchr(line, '\n'), name[32], content[65], encoded[65];
        if (next) *next++ = 0;
        if (sscanf(line, "%31s = %64s %64s", name, content, encoded) == 3 && !strncmp(name, "vfs-", 4) &&
            !strstr(name, "size") && strlen(encoded) == 32) {
            if (!strcmp(name, "vfs-root")) found = Casc_Hex(encoded, root);
            else if (casc->num_vfs < CASC_MAX_VFS && Casc_Hex(encoded, casc->vfs[casc->num_vfs].key)) casc->num_vfs++;
        }
        line = next;
    }
    free(config.data);
    return found;
}

casc_t *Casc_Open(cstring_t dir) {
    enum { NAME_SLOTS = 1 << 19, KEYS = 1 << 19 };
    casc_t *casc = calloc(1, sizeof(*casc));
    uint8_t root[CASC_KEY];
    char name[1024] = { 0 };
    if (!casc) return NULL;
    snprintf(casc->dir, sizeof(casc->dir), "%s", dir);
    if (Casc_ReadConfig(casc, root) && Casc_ReadIndices(casc)) {
        casc->names = calloc(NAME_SLOTS, sizeof(*casc->names));
        casc->keys = malloc(KEYS * sizeof(*casc->keys));
        casc->name_mask = NAME_SLOTS - 1, casc->max_keys = KEYS;
        if (casc->names && casc->keys) Casc_ReadTable(casc, root, name, sizeof(name));
    }
    if (casc->num_names) return casc;
    Casc_Close(casc);
    return NULL;
}

void Casc_Close(casc_t *casc) {
    if (!casc) return;
    free(casc->spots), free(casc->names), free(casc->keys);
    free(casc);
}

uint32_t Casc_Count(casc_t const *casc) { return casc ? casc->num_names : 0; }

bool Casc_Has(casc_t const *casc, cstring_t name) { return casc && Casc_Name(casc, Casc_HashName(name))->name; }

void *Casc_Read(casc_t const *casc, cstring_t name, uint32_t *size) {
    cascName_t const *slot = casc ? Casc_Name(casc, Casc_HashName(name)) : NULL;
    cascBytes_t out = { 0 };
    *size = 0;
    if (!slot || !slot->name) return NULL;
    FOR_LOOP(i, slot->count) {
        cascBytes_t const part = Casc_ReadKey(casc, casc->keys[slot->first + i].key);
        if (!part.data) { free(out.data); return NULL; }
        if (!i) { out = part; continue; }
        uint8_t *grown = part.size <= CASC_MAX_FILE - out.size ? realloc(out.data, (size_t)out.size + part.size + 1) : NULL;
        if (!grown) { free(out.data), free(part.data); return NULL; }
        memcpy(grown + out.size, part.data, (size_t)part.size + 1);
        out.data = grown, out.size += part.size;
        free(part.data);
    }
    *size = out.size;
    return out.data;
}
