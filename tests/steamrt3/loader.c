// A C host deliberately avoids linking against the SDK's newer C++ runtime.
#define SW_HOST
#include <swiftlys2/sw_extension.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
    exit(1); \
} } while (0)

struct mock_entity {
    uint32_t index;
    sw_entity_handle handle;
    const char* designer_name;
    const char* name;
};

static struct mock_entity mock_entities[2] = {
    {10u, (10u & 0x7FFFu) | (3u << 15), "weapon_ak47", "ak_slot"},
    {11u, (11u & 0x7FFFu) | (4u << 15), "cs_gamerules", "rules"},
};

struct mock_iter {
    const char* pattern;
    uint32_t cursor;
    uint32_t magic;
};

static struct {
    sw_extension_callback_fn unload, all;
    void *unload_data, *all_data, *allocation;
    sw_on_map_load_00001_fn map_load_cb;
    void* map_load_data;
    sw_event_listener map_load_handle;
    sw_on_entity_spawned_00001_fn entity_spawned_cb;
    void* entity_spawned_data;
    sw_event_listener entity_spawned_handle;
    sw_on_client_connected_00001_fn client_connected_cb;
    void* client_connected_data;
    sw_event_listener client_connected_handle;
    sw_event_listener next_listener;
    int info_calls, alloc_calls, free_calls, shared_calls, fail_alloc, hot;
    int event_registers, event_unregisters;
    int iter_init_calls, is_valid_calls, get_handle_calls, get_designer_name_calls;
} state;

static sw_status info(const sw_init* self, const char* name, const char* version,
                      const char* author, const char* description)
{
    (void)self; (void)author; (void)description;
    CHECK(name && *name && version && *version);
    ++state.info_calls;
    return SW_OK;
}
static sw_status hot(const sw_init* self, int32_t* out)
{
    (void)self;
    *out = state.hot;
    return SW_OK;
}
static sw_status set_unload(const sw_init* self, sw_extension_callback_fn fn, void* data)
{
    (void)self;
    state.unload = fn;
    state.unload_data = data;
    return SW_OK;
}
static sw_status set_all(const sw_init* self, sw_extension_callback_fn fn, void* data)
{
    (void)self;
    state.all = fn;
    state.all_data = data;
    return SW_OK;
}
static sw_status allocate(const sw_memory* self, uint64_t size, sw_ptr_out out)
{
    (void)self;
    ++state.alloc_calls;
    CHECK(!state.allocation && size == 1024);
    state.allocation = state.fail_alloc ? NULL : malloc((size_t)size);
    *out = state.allocation;
    return state.allocation ? SW_OK : SW_E_FAILED;
}
static sw_status release(const sw_memory* self, void* pointer)
{
    (void)self;
    CHECK(pointer == state.allocation);
    if (pointer) ++state.free_calls;
    free(pointer);
    state.allocation = NULL;
    return SW_OK;
}
static sw_status offset(const sw_schema* self, const char* name, const char* field, uint32_t* out)
{
    (void)self;
    CHECK(strcmp(name, "CBaseEntity") == 0 && strcmp(field, "m_iHealth") == 0);
    *out = 64;
    return SW_OK;
}
static sw_status has(const sw_shared* self, const char* key, int32_t* out)
{
    (void)self;
    CHECK(strcmp(key, "example.service.v1") == 0);
    ++state.shared_calls;
    *out = 0;
    return SW_OK;
}

static sw_event_listener alloc_listener(void)
{
    ++state.event_registers;
    return ++state.next_listener;
}

static sw_status ev_unregister(const sw_event* self, sw_event_listener listener)
{
    (void)self;
    if (listener == SW_INVALID_LISTENER)
        return SW_E_INVALID_ARG;
    if (listener == state.map_load_handle) {
        state.map_load_handle = SW_INVALID_LISTENER;
        state.map_load_cb = NULL;
        ++state.event_unregisters;
        return SW_OK;
    }
    if (listener == state.entity_spawned_handle) {
        state.entity_spawned_handle = SW_INVALID_LISTENER;
        state.entity_spawned_cb = NULL;
        ++state.event_unregisters;
        return SW_OK;
    }
    if (listener == state.client_connected_handle) {
        state.client_connected_handle = SW_INVALID_LISTENER;
        state.client_connected_cb = NULL;
        ++state.event_unregisters;
        return SW_OK;
    }
    return SW_E_INVALID_ARG;
}
static sw_status ev_on_map_load(const sw_event* self, sw_on_map_load_00001_fn cb,
                                void* user_data, sw_event_listener* out)
{
    (void)self;
    if (!cb) return SW_E_INVALID_ARG;
    state.map_load_cb = cb;
    state.map_load_data = user_data;
    state.map_load_handle = alloc_listener();
    if (out) *out = state.map_load_handle;
    return SW_OK;
}
static sw_status ev_on_entity_spawned(const sw_event* self, sw_on_entity_spawned_00001_fn cb,
                                      void* user_data, sw_event_listener* out)
{
    (void)self;
    if (!cb) return SW_E_INVALID_ARG;
    state.entity_spawned_cb = cb;
    state.entity_spawned_data = user_data;
    state.entity_spawned_handle = alloc_listener();
    if (out) *out = state.entity_spawned_handle;
    return SW_OK;
}
static sw_status ev_on_client_connected(const sw_event* self, sw_on_client_connected_00001_fn cb,
                                        void* user_data, sw_event_listener* out)
{
    (void)self;
    if (!cb) return SW_E_INVALID_ARG;
    state.client_connected_cb = cb;
    state.client_connected_data = user_data;
    state.client_connected_handle = alloc_listener();
    if (out) *out = state.client_connected_handle;
    return SW_OK;
}

static int pattern_matches(const char* name, const char* pattern)
{
    if (!pattern || !*pattern || strcmp(pattern, "*") == 0)
        return 1;
    if (strcmp(pattern, "weapon_*") == 0)
        return strncmp(name, "weapon_", 7) == 0;
    return strcmp(name, pattern) == 0;
}

static sw_status ent_iter_init(const sw_entity* self, sw_entity_iter* iter, const char* pattern)
{
    struct mock_iter* it = (struct mock_iter*)iter;
    (void)self;
    if (!iter) return SW_E_INVALID_ARG;
    ++state.iter_init_calls;
    memset(iter, 0, sizeof(*iter));
    it->pattern = pattern;
    it->cursor = 0;
    it->magic = 0x4C4F4144u;
    return SW_OK;
}
static sw_status ent_iter_reset(const sw_entity* self, sw_entity_iter* iter)
{
    struct mock_iter* it = (struct mock_iter*)iter;
    (void)self;
    if (!iter || it->magic != 0x4C4F4144u) return SW_E_INVALID_ARG;
    it->cursor = 0;
    return SW_OK;
}
static void* ent_iter_next(const sw_entity* self, sw_entity_iter* iter)
{
    struct mock_iter* it = (struct mock_iter*)iter;
    (void)self;
    if (!iter || it->magic != 0x4C4F4144u) return NULL;
    while (it->cursor < 2u) {
        struct mock_entity* e = &mock_entities[it->cursor++];
        if (pattern_matches(e->designer_name, it->pattern))
            return e;
    }
    return NULL;
}
static uint32_t ent_iter_next_batch(const sw_entity* self, sw_entity_iter* iter,
                                    sw_ptr_out out, uint32_t capacity)
{
    uint32_t written = 0;
    if (!iter || (capacity > 0 && !out)) return 0;
    while (written < capacity) {
        void* next = ent_iter_next(self, iter);
        if (!next) break;
        out[written++] = next;
    }
    return written;
}
static int32_t ent_is_valid(const sw_entity* self, const void* ent)
{
    (void)self;
    ++state.is_valid_calls;
    return (ent == &mock_entities[0] || ent == &mock_entities[1]) ? 1 : 0;
}
static sw_entity_handle ent_get_handle(const sw_entity* self, const void* ent)
{
    (void)self;
    ++state.get_handle_calls;
    if (ent == &mock_entities[0]) return mock_entities[0].handle;
    if (ent == &mock_entities[1]) return mock_entities[1].handle;
    return SW_INVALID_ENTITY_HANDLE;
}
static const char* ent_get_designer_name(const sw_entity* self, const void* ent)
{
    (void)self;
    ++state.get_designer_name_calls;
    if (ent == &mock_entities[0]) return mock_entities[0].designer_name;
    if (ent == &mock_entities[1]) return mock_entities[1].designer_name;
    return NULL;
}

static sw_init init = {info, hot, set_unload, set_all};
static sw_memory memory = {.alloc = allocate, .free = release};
static sw_schema schema = {.get_offset = offset};
static sw_shared shared = {.has_shared_pointer = has};
static sw_event event = {
    .unregister = ev_unregister,
    .on_map_load = ev_on_map_load,
    .on_entity_spawned = ev_on_entity_spawned,
    .on_client_connected = ev_on_client_connected,
};
static sw_entity entity = {
    .iter_init = ent_iter_init,
    .iter_reset = ent_iter_reset,
    .iter_next = ent_iter_next,
    .iter_next_batch = ent_iter_next_batch,
    .is_valid = ent_is_valid,
    .get_handle = ent_get_handle,
    .get_designer_name = ent_get_designer_name,
};

static sw_status query_interface(const sw_core* self, const char* iface, sw_ptr_out out)
{
    (void)self;
    if (!iface || !out) return SW_E_INVALID_ARG;
    *out = NULL;
    if (strcmp(iface, SW_IFACE_MEMORY) == 0) { *out = &memory; return SW_OK; }
    if (strcmp(iface, SW_IFACE_SCHEMA) == 0) { *out = &schema; return SW_OK; }
    if (strcmp(iface, SW_IFACE_SHARED) == 0) { *out = &shared; return SW_OK; }
    if (strcmp(iface, SW_IFACE_EVENT) == 0) { *out = &event; return SW_OK; }
    if (strcmp(iface, SW_IFACE_ENTITY) == 0) { *out = &entity; return SW_OK; }
    return SW_E_FAILED;
}

static sw_core core = {&init, query_interface};

static sw_status query(const sw_init_context* self, const char* iface, sw_ptr_out out)
{
    (void)self;
    CHECK(strcmp(iface, SW_IFACE_CORE) == 0);
    *out = &core;
    return SW_OK;
}

int main(int argc, char** argv)
{
    CHECK(argc == 3);
    const int cpp = strcmp(argv[2], "cpp") == 0;
    CHECK(cpp || strcmp(argv[2], "c") == 0);
    // Reproduce a process that already has the Platform's old libstdc++ loaded.
    void* runtime = dlopen("libstdc++.so.6", RTLD_NOW | RTLD_GLOBAL);
    if (!runtime) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    for (int pass = 0; pass < (cpp ? 3 : 2); ++pass) {
        memset(&state, 0, sizeof(state));
        state.hot = pass != 0;
        state.fail_alloc = pass == 2;
        void* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (!module) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 2; }
        sw_extension_init_fn entry = (sw_extension_init_fn)dlsym(module, "sw_extension_init");
        CHECK(entry);
        sw_init_context context = {query};
        CHECK(entry(&context) == (state.fail_alloc ? SW_E_FAILED : SW_OK));
        CHECK(state.info_calls == 1 && state.unload);
        if (cpp) {
            CHECK(state.all && state.alloc_calls == 1);
            if (!state.fail_alloc) {
                state.all(state.all_data);
                state.all(state.all_data);
                CHECK(state.shared_calls == 2);
            }
        }
        if (!state.fail_alloc) {
            CHECK(state.event_registers == 3);
            CHECK(state.map_load_cb && state.entity_spawned_cb && state.client_connected_cb);
            state.map_load_cb("de_dust2", state.map_load_data);
            state.entity_spawned_cb(&mock_entities[0], state.entity_spawned_data);
            CHECK(state.client_connected_cb(
                0, 76561198000000001ULL, "Player", "127.0.0.1", state.client_connected_data)
                == SW_HOOK_CONTINUE);
            CHECK(state.iter_init_calls >= 1);
            CHECK(state.is_valid_calls >= 1);
            CHECK(state.get_handle_calls >= 1);
            CHECK(state.get_designer_name_calls >= 1);
        }
        state.unload(state.unload_data);
        CHECK(!state.allocation);
        CHECK(state.free_calls == (cpp && !state.fail_alloc ? 1 : 0));
        CHECK(state.event_unregisters == state.event_registers);
        CHECK(dlclose(module) == 0);
    }
    CHECK(dlclose(runtime) == 0);
    printf("Load, initialize, callbacks, events, entities, cleanup and reload passed: %s\n", argv[1]);
    return 0;
}
