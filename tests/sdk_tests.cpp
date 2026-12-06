#include <swiftlys2/sdk.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
    std::abort(); \
} } while (false)

namespace {

struct custom_entity_tag {
    int marker = 0;
};

struct fake_game_rules {
    int round = 1;
};

struct host;
host* active = nullptr;
int original(int value) { return value + 1; }
int replacement(int value) { return value + 2; }
using function = int (*)(int);

int g_free_tick_calls = 0;
void free_tick_callback(bool sim, bool first, bool last)
{
    if (sim && first && !last)
        ++g_free_tick_calls;
}

int g_stateless_hits = 0;

struct mock_entity_record {
    std::uint32_t index = 0;
    sw_entity_handle handle = SW_INVALID_ENTITY_HANDLE;
    void* ptr = nullptr;
    std::string designer_name;
    std::string name;
    bool live = true;
    bool spawned = false;
    void* last_kv = nullptr;
    std::map<std::int32_t, bool> blocked_players;
};

struct mock_iter_state {
    const char* pattern; // Intentionally raw pointer, matching host ExtensionEntityManager!
    std::uint32_t cursor;
    std::uint32_t magic;
    std::uint64_t padding[6];
};
static_assert(sizeof(mock_iter_state) == sizeof(sw_entity_iter));
static_assert(alignof(mock_iter_state) == alignof(sw_entity_iter));
constexpr std::uint32_t kMockIterMagic = 0x53574954u;

bool mock_glob_match(std::string_view text, const char* pat)
{
    if (!pat || *pat == '\0' || (pat[0] == '*' && pat[1] == '\0'))
        return true;
    const std::string_view p(pat);
    std::size_t ti = 0;
    std::size_t pi = 0;
    std::size_t star_p = std::string_view::npos;
    std::size_t star_t = 0;
    while (ti < text.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == text[ti])) {
            ++ti;
            ++pi;
        } else if (pi < p.size() && p[pi] == '*') {
            star_p = pi++;
            star_t = ti;
        } else if (star_p != std::string_view::npos) {
            pi = star_p + 1;
            ti = ++star_t;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*')
        ++pi;
    return pi == p.size();
}

union event_fn_union {
    sw_on_tick_00001_fn on_tick;
    sw_on_world_update_00001_fn on_world_update;
    sw_on_startup_server_00001_fn on_startup_server;
    sw_on_map_load_00001_fn on_map_load;
    sw_on_map_unload_00001_fn on_map_unload;
    sw_on_steam_api_activated_00001_fn on_steam_api_activated;
    sw_on_precache_resource_00001_fn on_precache_resource;
    sw_on_client_connected_00001_fn on_client_connected;
    sw_on_client_connection_established_00001_fn on_client_connection_established;
    sw_on_client_put_in_server_00001_fn on_client_put_in_server;
    sw_on_client_disconnected_00001_fn on_client_disconnected;
    sw_on_client_key_state_changed_00001_fn on_client_key_state_changed;
    sw_on_client_voice_00001_fn on_client_voice;
    sw_on_client_settings_changed_00001_fn on_client_settings_changed;
    sw_on_client_steam_authorize_00001_fn on_client_steam_authorize;
    sw_on_client_steam_authorize_fail_00001_fn on_client_steam_authorize_fail;
    sw_on_entity_created_00001_fn on_entity_created;
    sw_on_entity_spawned_00001_fn on_entity_spawned;
    sw_on_entity_deleted_00001_fn on_entity_deleted;
    sw_on_entity_parent_changed_00001_fn on_entity_parent_changed;
    sw_on_command_execute_00001_fn on_command_execute;
    sw_on_convar_value_changed_00001_fn on_convar_value_changed;
    sw_on_convar_created_00001_fn on_convar_created;
    sw_on_concommand_created_00001_fn on_concommand_created;
    sw_on_console_output_00001_fn on_console_output;
};

struct mock_event_entry {
    sw_event_listener handle = SW_INVALID_LISTENER;
    event_fn_union fn{};
    void* user_data = nullptr;
    sw_hook_mode mode = SW_HOOK_MODE_PRE;
    bool active = true;
};

struct host {
    bool initializing = true;
    bool hot_reloaded = false;
    bool fail_resize = false;
    bool fail_alloc = false;
    bool broken_alloc = false;
    bool fail_hook = false;
    bool broken_hook = false;
    sw_status query_status = SW_OK;
    sw_status offset_status = SW_OK;
    sw_status metadata_status = SW_OK;
    sw_status unload_registration_status = SW_OK;
    sw_status all_registration_status = SW_OK;
    std::string fail_iface;
    std::string null_iface;
    sw_extension_callback_fn unload_fn = nullptr;
    sw_extension_callback_fn all_fn = nullptr;
    void* unload_data = nullptr;
    void* all_data = nullptr;
    std::string name;
    std::string version;
    bool author_absent = false;
    bool description_absent = false;
    std::map<void*, std::size_t> allocations;
    std::unordered_set<void*> address_hooks;
    std::unordered_set<void*> vtable_hooks;
    std::map<std::string, void*> registry;
    int frees = 0;
    int alloc_calls = 0;
    int resize_calls = 0;
    std::uint64_t last_alloc_size = 0;
    std::uint64_t last_resize_size = 0;
    int address_unhooks = 0;
    int vtable_unhooks = 0;
    int state_changes = 0;
    int hot_queries = 0;
    int object = 0;

    // Event mock state
    sw_event_listener next_listener_handle = 1;
    std::vector<mock_event_entry> event_entries;
    int event_unregisters = 0;
    int precache_calls = 0;
    std::string last_precache_path;
    void* last_precache_manifest = nullptr;
    sw_status event_register_status = SW_OK;
    bool event_return_invalid_handle = false;
    sw_status event_unregister_status = SW_OK;
    bool event_throw_unregister = false;
    sw_status precache_status = SW_OK;

    // Entity mock state
    bool entity_system_active = true;
    int fake_entity_system_storage = 0;
    fake_game_rules game_rules_storage{};
    bool game_rules_active = true;
    std::array<custom_entity_tag, 16> entity_pool{};
    std::vector<mock_entity_record> entities;
    bool last_iter_pattern_was_null = false;
    std::string last_iter_pattern_seen;
    int iter_init_calls = 0;
    int iter_next_batch_calls = 0;
    int iter_next_handle_batch_calls = 0;
    sw_status create_status = SW_OK;
    bool create_return_null = false;
    sw_status spawn_status = SW_OK;
    sw_status despawn_status = SW_OK;
    std::int32_t max_players = 16;

    // Core & Init callbacks
    static sw_status query(const sw_init_context* self, const char* version, sw_ptr_out out)
    {
        CHECK(self == &active->context);
        CHECK(active->initializing);
        CHECK(std::strcmp(version, SW_IFACE_CORE) == 0);
        *static_cast<void**>(out) = active->query_status == SW_OK ? &active->core : nullptr;
        return active->query_status;
    }
    static sw_status query_interface(const sw_core* self, const char* iface, sw_ptr_out out)
    {
        CHECK(self == &active->core);
        if (!iface || !out)
            return SW_E_INVALID_ARG;
        *static_cast<void**>(out) = nullptr;
        if (!active->fail_iface.empty() && active->fail_iface == iface)
            return SW_E_FAILED;
        if (!active->null_iface.empty() && active->null_iface == iface)
            return SW_OK;
        if (std::strcmp(iface, SW_IFACE_MEMORY) == 0) {
            *static_cast<void**>(out) = &active->memory;
            return SW_OK;
        }
        if (std::strcmp(iface, SW_IFACE_SCHEMA) == 0) {
            *static_cast<void**>(out) = &active->schema;
            return SW_OK;
        }
        if (std::strcmp(iface, SW_IFACE_SHARED) == 0) {
            *static_cast<void**>(out) = &active->shared;
            return SW_OK;
        }
        if (std::strcmp(iface, SW_IFACE_EVENT) == 0) {
            *static_cast<void**>(out) = &active->event;
            return SW_OK;
        }
        if (std::strcmp(iface, SW_IFACE_ENTITY) == 0) {
            *static_cast<void**>(out) = &active->entity;
            return SW_OK;
        }
        if (std::strcmp(iface, "SwCustom00001") == 0) {
            *static_cast<void**>(out) = &active->object;
            return SW_OK;
        }
        if (std::strcmp(iface, "SwNull00001") == 0) {
            *static_cast<void**>(out) = nullptr;
            return SW_OK;
        }
        return SW_E_FAILED;
    }
    static sw_status info(const sw_init* self, const char* name, const char* version,
                          const char* author, const char* description)
    {
        CHECK(self == &active->init);
        CHECK(active->initializing);
        active->name = name;
        active->version = version;
        active->author_absent = author == nullptr;
        active->description_absent = description == nullptr;
        return active->metadata_status;
    }
    static sw_status hot(const sw_init* self, std::int32_t* out)
    {
        CHECK(self == &active->init);
        CHECK(active->initializing);
        ++active->hot_queries;
        *out = active->hot_reloaded;
        return SW_OK;
    }
    static sw_status set_unload(const sw_init* self, sw_extension_callback_fn fn, void* data)
    {
        CHECK(self == &active->init);
        CHECK(active->initializing);
        if (active->unload_registration_status != SW_OK)
            return active->unload_registration_status;
        active->unload_fn = fn;
        active->unload_data = data;
        return SW_OK;
    }
    static sw_status set_all(const sw_init* self, sw_extension_callback_fn fn, void* data)
    {
        CHECK(self == &active->init);
        CHECK(active->initializing);
        if (active->all_registration_status != SW_OK)
            return active->all_registration_status;
        active->all_fn = fn;
        active->all_data = data;
        return SW_OK;
    }

    // Memory callbacks
    static sw_status alloc(const sw_memory* self, std::uint64_t size, sw_ptr_out out)
    {
        CHECK(self == &active->memory);
        ++active->alloc_calls;
        active->last_alloc_size = size;
        *static_cast<void**>(out) = nullptr;
        if (active->fail_alloc) return SW_E_FAILED;
        if (active->broken_alloc) return SW_OK;
        const std::size_t alloc_size = size > 0 ? static_cast<std::size_t>(size) : std::size_t{1};
        auto* pointer = std::malloc(alloc_size);
        *static_cast<void**>(out) = pointer;
        if (!pointer) return SW_E_FAILED;
        active->allocations.emplace(pointer, size);
        return SW_OK;
    }
    static sw_status free(const sw_memory* self, void* pointer)
    {
        CHECK(self == &active->memory);
        if (!pointer) return SW_OK;
        CHECK(active->allocations.erase(pointer) == 1);
        std::free(pointer);
        ++active->frees;
        return SW_OK;
    }
    static sw_status resize(const sw_memory* self, void* pointer, std::uint64_t size, sw_ptr_out out)
    {
        CHECK(self == &active->memory);
        ++active->resize_calls;
        active->last_resize_size = size;
        *static_cast<void**>(out) = nullptr;
        if (size == 0) return free(self, pointer);
        if (active->fail_resize) return SW_OK;
        auto* resized = std::malloc(static_cast<std::size_t>(size));
        if (!resized) return SW_OK;
        if (pointer) {
            const auto old_size = active->allocations.at(pointer);
            std::memcpy(resized, pointer, (std::min)(old_size, static_cast<std::size_t>(size)));
            active->allocations.erase(pointer);
            std::free(pointer);
        }
        active->allocations.emplace(resized, size);
        *static_cast<void**>(out) = resized;
        return SW_OK;
    }
    static sw_status hook(const sw_memory* self, void*, void*, sw_hook_handle* handle,
                          sw_ptr_out out, bool vtable)
    {
        CHECK(self == &active->memory);
        *handle = nullptr;
        *static_cast<void**>(out) = nullptr;
        if (active->fail_hook) return SW_E_FAILED;
        *handle = new int(1);
        (vtable ? active->vtable_hooks : active->address_hooks).insert(*handle);
        if (!active->broken_hook)
            *static_cast<void**>(out) = reinterpret_cast<void*>(&original);
        return SW_OK;
    }
    static sw_status hook_address(const sw_memory* self, void* address, void* callback,
                                  sw_hook_handle* handle, sw_ptr_out out)
    {
        return hook(self, address, callback, handle, out, false);
    }
    static sw_status hook_vtable(const sw_memory* self, void* address, std::uint32_t index,
                                 void* callback, sw_hook_handle* handle, sw_ptr_out out)
    {
        CHECK(index == 2);
        return hook(self, address, callback, handle, out, true);
    }
    static sw_status unhook_address(const sw_memory* self, sw_hook_handle handle)
    {
        CHECK(self == &active->memory);
        CHECK(active->address_hooks.erase(handle) == 1);
        delete static_cast<int*>(handle);
        ++active->address_unhooks;
        return SW_OK;
    }
    static sw_status unhook_vtable(const sw_memory* self, sw_hook_handle handle)
    {
        CHECK(self == &active->memory);
        CHECK(active->vtable_hooks.erase(handle) == 1);
        delete static_cast<int*>(handle);
        ++active->vtable_unhooks;
        return SW_OK;
    }
    static sw_status signature(const sw_memory* self, const char* name, sw_ptr_out out)
    {
        CHECK(self == &active->memory);
        if (std::strcmp(name, "null") == 0) {
            *static_cast<void**>(out) = nullptr;
            return SW_E_FAILED;
        }
        if (std::strcmp(name, "broken") == 0) {
            *static_cast<void**>(out) = nullptr;
            return SW_OK;
        }
        if (std::strcmp(name, "sig") != 0) return SW_E_INVALID_ARG;
        *static_cast<void**>(out) = reinterpret_cast<void*>(&original);
        return SW_OK;
    }
    static sw_status offset(const sw_memory* self, const char* name, std::uint32_t* out)
    {
        CHECK(self == &active->memory);
        if (active->offset_status != SW_OK) return active->offset_status;
        if (std::strcmp(name, "offset") != 0) return SW_E_INVALID_ARG;
        *out = 0;
        return SW_OK;
    }
    static sw_status scan(const sw_memory* self, const char* lib, const char* pattern, sw_ptr_out out)
    {
        if (std::strcmp(lib, "server") || std::strcmp(pattern, "sig"))
            return SW_E_FAILED;
        return signature(self, pattern, out);
    }
    static sw_status vtable(const sw_memory* self, const char* lib, const char* class_name, sw_ptr_out out)
    {
        CHECK(self == &active->memory);
        if (std::strcmp(lib, "server") || std::strcmp(class_name, "Entity"))
            return SW_E_FAILED;
        *static_cast<void**>(out) = &active->object;
        return SW_OK;
    }
    static sw_status valve(const sw_memory* self, const char* version, sw_ptr_out out)
    {
        CHECK(self == &active->memory);
        if (std::strcmp(version, "Example001")) return SW_E_FAILED;
        *static_cast<void**>(out) = &active->object;
        return SW_OK;
    }

    // Schema callbacks
    static sw_status schema_offset(const sw_schema* self, const char* class_name,
                                   const char* field, std::uint32_t* out)
    {
        CHECK(self == &active->schema);
        if (std::strcmp(class_name, "CBaseEntity") || std::strcmp(field, "m_iHealth"))
            return SW_E_INVALID_ARG;
        *out = 0;
        return SW_OK;
    }
    static sw_status changed(const sw_schema* self, void* object, const char* class_name, const char* field)
    {
        CHECK(object == &active->object);
        std::uint32_t out;
        const auto status = schema_offset(self, class_name, field, &out);
        if (status == SW_OK) ++active->state_changes;
        return status;
    }

    // Shared callbacks
    static sw_status get(const sw_shared* self, const char* key, sw_ptr_out out)
    {
        CHECK(self == &active->shared);
        auto found = active->registry.find(key);
        if (found == active->registry.end()) return SW_E_INVALID_ARG;
        *static_cast<void**>(out) = found->second;
        return SW_OK;
    }
    static sw_status set(const sw_shared* self, const char* key, void* pointer)
    {
        CHECK(self == &active->shared);
        active->registry.insert_or_assign(key, pointer);
        return SW_OK;
    }
    static sw_status has(const sw_shared* self, const char* key, std::int32_t* out)
    {
        CHECK(self == &active->shared);
        *out = active->registry.contains(key);
        return SW_OK;
    }
    static sw_status remove(const sw_shared* self, const char* key)
    {
        CHECK(self == &active->shared);
        return active->registry.erase(key) ? SW_OK : SW_E_INVALID_ARG;
    }

    // Event callbacks
    static sw_status ev_register(const sw_event* self, event_fn_union fn, void* user_data,
                                 sw_event_listener* out, sw_hook_mode mode = SW_HOOK_MODE_PRE)
    {
        CHECK(self == &active->event);
        if (active->event_register_status != SW_OK)
            return active->event_register_status;
        const sw_event_listener h = active->event_return_invalid_handle
            ? SW_INVALID_LISTENER
            : active->next_listener_handle++;
        if (out)
            *out = h;
        if (h != SW_INVALID_LISTENER)
            active->event_entries.push_back(mock_event_entry{h, fn, user_data, mode, true});
        return SW_OK;
    }
    static sw_status ev_unregister(const sw_event* self, sw_event_listener listener)
    {
        CHECK(self == &active->event);
        if (active->event_throw_unregister)
            throw std::runtime_error("mock unregister exception");
        if (active->event_unregister_status != SW_OK)
            return active->event_unregister_status;
        if (listener == SW_INVALID_LISTENER)
            return SW_E_INVALID_ARG;
        for (auto& e : active->event_entries) {
            if (e.handle == listener && e.active) {
                e.active = false;
                ++active->event_unregisters;
                return SW_OK;
            }
        }
        return SW_E_INVALID_ARG;
    }
    static sw_status ev_add_precache(const sw_event* self, void* manifest, const char* path)
    {
        CHECK(self == &active->event);
        if (!manifest || !path || path[0] == '\0')
            return SW_E_INVALID_ARG;
        if (active->precache_status != SW_OK)
            return active->precache_status;
        ++active->precache_calls;
        active->last_precache_manifest = manifest;
        active->last_precache_path = path;
        return SW_OK;
    }

#define MOCK_EV_REG(field, ctype) \
    static sw_status ev_##field(const sw_event* self, ctype cb, void* ud, sw_event_listener* out) \
    { \
        if (!cb) return SW_E_INVALID_ARG; \
        event_fn_union u{}; \
        u.field = cb; \
        return ev_register(self, u, ud, out); \
    }

    MOCK_EV_REG(on_tick, sw_on_tick_00001_fn)
    MOCK_EV_REG(on_world_update, sw_on_world_update_00001_fn)
    MOCK_EV_REG(on_startup_server, sw_on_startup_server_00001_fn)
    MOCK_EV_REG(on_map_load, sw_on_map_load_00001_fn)
    MOCK_EV_REG(on_map_unload, sw_on_map_unload_00001_fn)
    MOCK_EV_REG(on_steam_api_activated, sw_on_steam_api_activated_00001_fn)
    MOCK_EV_REG(on_precache_resource, sw_on_precache_resource_00001_fn)
    MOCK_EV_REG(on_client_connected, sw_on_client_connected_00001_fn)
    MOCK_EV_REG(on_client_connection_established, sw_on_client_connection_established_00001_fn)
    MOCK_EV_REG(on_client_put_in_server, sw_on_client_put_in_server_00001_fn)
    MOCK_EV_REG(on_client_disconnected, sw_on_client_disconnected_00001_fn)
    MOCK_EV_REG(on_client_key_state_changed, sw_on_client_key_state_changed_00001_fn)
    MOCK_EV_REG(on_client_voice, sw_on_client_voice_00001_fn)
    MOCK_EV_REG(on_client_settings_changed, sw_on_client_settings_changed_00001_fn)
    MOCK_EV_REG(on_client_steam_authorize, sw_on_client_steam_authorize_00001_fn)
    MOCK_EV_REG(on_client_steam_authorize_fail, sw_on_client_steam_authorize_fail_00001_fn)
    MOCK_EV_REG(on_entity_created, sw_on_entity_created_00001_fn)
    MOCK_EV_REG(on_entity_spawned, sw_on_entity_spawned_00001_fn)
    MOCK_EV_REG(on_entity_deleted, sw_on_entity_deleted_00001_fn)
    MOCK_EV_REG(on_entity_parent_changed, sw_on_entity_parent_changed_00001_fn)
    MOCK_EV_REG(on_convar_value_changed, sw_on_convar_value_changed_00001_fn)
    MOCK_EV_REG(on_convar_created, sw_on_convar_created_00001_fn)
    MOCK_EV_REG(on_concommand_created, sw_on_concommand_created_00001_fn)
    MOCK_EV_REG(on_console_output, sw_on_console_output_00001_fn)
#undef MOCK_EV_REG

    static sw_status ev_on_command_execute(const sw_event* self, sw_hook_mode mode,
                                           sw_on_command_execute_00001_fn cb, void* ud,
                                           sw_event_listener* out)
    {
        if (!cb || (mode != SW_HOOK_MODE_PRE && mode != SW_HOOK_MODE_POST))
            return SW_E_INVALID_ARG;
        event_fn_union u{};
        u.on_command_execute = cb;
        return ev_register(self, u, ud, out, mode);
    }

    // Entity callbacks
    mock_entity_record* find_entity_ptr(const void* ptr, bool require_live)
    {
        if (!entity_system_active || !ptr)
            return nullptr;
        for (auto& rec : entities) {
            if (rec.ptr == ptr) {
                if (require_live && !rec.live)
                    return nullptr;
                return &rec;
            }
        }
        return nullptr;
    }
    mock_entity_record* find_entity_handle(sw_entity_handle handle)
    {
        if (!entity_system_active || handle == SW_INVALID_ENTITY_HANDLE)
            return nullptr;
        for (auto& rec : entities) {
            if (rec.live && rec.handle == handle)
                return &rec;
        }
        return nullptr;
    }
    mock_entity_record* find_entity_index(std::uint32_t index)
    {
        if (!entity_system_active || index >= 32768u)
            return nullptr;
        for (auto& rec : entities) {
            if (rec.live && rec.index == index)
                return &rec;
        }
        return nullptr;
    }

    void populate_default_entities()
    {
        entities.clear();
        auto add = [&](std::size_t slot_idx, std::uint32_t ent_idx, std::uint32_t serial,
                       std::string des, std::string target_name) {
            entity_pool[slot_idx].marker = static_cast<int>(ent_idx);
            mock_entity_record r;
            r.index = ent_idx;
            r.handle = (ent_idx & 0x7FFFu) | ((serial & 0x1FFFFu) << 15);
            r.ptr = &entity_pool[slot_idx];
            r.designer_name = std::move(des);
            r.name = std::move(target_name);
            r.live = true;
            r.spawned = true;
            entities.push_back(std::move(r));
        };
        add(0, 10, 3, "weapon_ak47", "ak_main");
        add(1, 11, 4, "weapon_m4a1", "");
        add(2, 12, 5, "cs_gamerules", "rules");
        add(3, 13, 6, "weapon_awp", "awp_1");
        add(4, 16384, 7, "env_non_networked", "local_fx");
    }

    static sw_status ent_iter_init(const sw_entity* self, sw_entity_iter* iter, const char* pattern)
    {
        CHECK(self == &active->entity);
        if (!iter) return SW_E_INVALID_ARG;
        if (!active->entity_system_active) return SW_E_INVALID_OPERATION;
        ++active->iter_init_calls;
        active->last_iter_pattern_was_null = (pattern == nullptr);
        active->last_iter_pattern_seen = pattern ? pattern : "";
        auto* st = reinterpret_cast<mock_iter_state*>(iter);
        std::memset(st, 0, sizeof(*st));
        st->pattern = pattern; // Borrowed pointer: must remain valid across moves!
        st->cursor = 0;
        st->magic = kMockIterMagic;
        return SW_OK;
    }
    static sw_status ent_iter_reset(const sw_entity* self, sw_entity_iter* iter)
    {
        CHECK(self == &active->entity);
        if (!iter) return SW_E_INVALID_ARG;
        if (!active->entity_system_active) return SW_E_INVALID_OPERATION;
        auto* st = reinterpret_cast<mock_iter_state*>(iter);
        if (st->magic != kMockIterMagic) return SW_E_INVALID_ARG;
        st->cursor = 0;
        return SW_OK;
    }
    static void* ent_iter_next(const sw_entity* self, sw_entity_iter* iter)
    {
        CHECK(self == &active->entity);
        if (!iter || !active->entity_system_active) return nullptr;
        auto* st = reinterpret_cast<mock_iter_state*>(iter);
        if (st->magic != kMockIterMagic) return nullptr;
        while (st->cursor < active->entities.size()) {
            const auto& rec = active->entities[st->cursor++];
            if (rec.live && mock_glob_match(rec.designer_name, st->pattern))
                return rec.ptr;
        }
        return nullptr;
    }
    static sw_entity_handle ent_iter_next_handle(const sw_entity* self, sw_entity_iter* iter)
    {
        CHECK(self == &active->entity);
        if (!iter || !active->entity_system_active) return SW_INVALID_ENTITY_HANDLE;
        auto* st = reinterpret_cast<mock_iter_state*>(iter);
        if (st->magic != kMockIterMagic) return SW_INVALID_ENTITY_HANDLE;
        while (st->cursor < active->entities.size()) {
            const auto& rec = active->entities[st->cursor++];
            if (rec.live && mock_glob_match(rec.designer_name, st->pattern))
                return rec.handle;
        }
        return SW_INVALID_ENTITY_HANDLE;
    }
    static std::uint32_t ent_iter_next_batch(const sw_entity* self, sw_entity_iter* iter,
                                             sw_ptr_out out, std::uint32_t capacity)
    {
        CHECK(self == &active->entity);
        ++active->iter_next_batch_calls;
        if (!iter || (capacity > 0 && !out)) return 0;
        auto** ptrs = static_cast<void**>(out);
        std::uint32_t written = 0;
        while (written < capacity) {
            void* next = ent_iter_next(self, iter);
            if (!next) break;
            ptrs[written++] = next;
        }
        return written;
    }
    static std::uint32_t ent_iter_next_handle_batch(const sw_entity* self, sw_entity_iter* iter,
                                                    sw_entity_handle* out, std::uint32_t capacity)
    {
        CHECK(self == &active->entity);
        ++active->iter_next_handle_batch_calls;
        if (!iter || (capacity > 0 && !out)) return 0;
        std::uint32_t written = 0;
        while (written < capacity) {
            sw_entity_handle next = ent_iter_next_handle(self, iter);
            if (next == SW_INVALID_ENTITY_HANDLE) break;
            out[written++] = next;
        }
        return written;
    }
    static std::int32_t ent_is_valid(const sw_entity* self, const void* ent)
    {
        CHECK(self == &active->entity);
        return active->find_entity_ptr(ent, true) ? 1 : 0;
    }
    static std::int32_t ent_is_handle_valid(const sw_entity* self, sw_entity_handle handle)
    {
        CHECK(self == &active->entity);
        return active->find_entity_handle(handle) ? 1 : 0;
    }
    static void* ent_get_by_handle(const sw_entity* self, sw_entity_handle handle)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_handle(handle);
        return rec ? rec->ptr : nullptr;
    }
    static void* ent_get_by_index(const sw_entity* self, std::uint32_t index)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_index(index);
        return rec ? rec->ptr : nullptr;
    }
    static sw_entity_handle ent_get_handle(const sw_entity* self, const void* ent)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_ptr(ent, true);
        return rec ? rec->handle : SW_INVALID_ENTITY_HANDLE;
    }
    static sw_entity_handle ent_handle_from_packed(const sw_entity* self, std::uint32_t packed)
    {
        CHECK(self == &active->entity);
        if (!active->entity_system_active || (packed & 0x00FFFFFFu) == SW_INVALID_PACKED_ENTITY_HANDLE)
            return SW_INVALID_ENTITY_HANDLE;
        const std::uint32_t idx = packed & 0x3FFFu;
        const std::uint32_t ser10 = (packed >> 14) & 0x3FFu;
        auto* rec = active->find_entity_index(idx);
        if (!rec) return SW_INVALID_ENTITY_HANDLE;
        const std::uint32_t live_ser = (rec->handle >> 15) & 0x1FFFFu;
        if ((live_ser & 0x3FFu) != ser10) return SW_INVALID_ENTITY_HANDLE;
        return rec->handle;
    }
    static std::uint32_t ent_handle_to_packed(const sw_entity* self, sw_entity_handle handle)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_handle(handle);
        if (!rec || rec->index >= 16384u)
            return SW_INVALID_PACKED_ENTITY_HANDLE;
        const std::uint32_t ser = (handle >> 15) & 0x1FFFFu;
        return rec->index | ((ser & 0x3FFu) << 14);
    }
    static void* ent_get_entity_system(const sw_entity* self)
    {
        CHECK(self == &active->entity);
        return active->entity_system_active ? &active->fake_entity_system_storage : nullptr;
    }
    static void* ent_get_game_rules(const sw_entity* self)
    {
        CHECK(self == &active->entity);
        return (active->entity_system_active && active->game_rules_active) ? &active->game_rules_storage : nullptr;
    }
    static std::uint32_t ent_get_index(const sw_entity* self, const void* ent)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_ptr(ent, false);
        return rec ? rec->index : SW_INVALID_ENTITY_INDEX;
    }
    static const char* ent_get_designer_name(const sw_entity* self, const void* ent)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_ptr(ent, false);
        return rec ? rec->designer_name.c_str() : nullptr;
    }
    static const char* ent_get_name(const sw_entity* self, const void* ent)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_ptr(ent, false);
        return rec ? rec->name.c_str() : nullptr;
    }
    static sw_status ent_create_by_name(const sw_entity* self, const char* designer_name,
                                        std::int32_t forced_index, sw_ptr_out entity_out)
    {
        CHECK(self == &active->entity);
        if (!designer_name || designer_name[0] == '\0' || !entity_out || forced_index < -1)
            return SW_E_INVALID_ARG;
        if (!active->entity_system_active)
            return SW_E_INVALID_OPERATION;
        if (active->create_status != SW_OK) {
            *static_cast<void**>(entity_out) = nullptr;
            return active->create_status;
        }
        if (active->create_return_null) {
            *static_cast<void**>(entity_out) = nullptr;
            return SW_OK;
        }
        CHECK(active->entities.size() < active->entity_pool.size());
        const std::size_t pool_slot = active->entities.size();
        const std::uint32_t idx = forced_index >= 0 ? static_cast<std::uint32_t>(forced_index) : static_cast<std::uint32_t>(100 + pool_slot);
        active->entity_pool[pool_slot].marker = static_cast<int>(idx);
        mock_entity_record r;
        r.index = idx;
        r.handle = (idx & 0x7FFFu) | ((99u + static_cast<std::uint32_t>(pool_slot)) << 15);
        r.ptr = &active->entity_pool[pool_slot];
        r.designer_name = designer_name;
        r.live = true;
        r.spawned = false;
        active->entities.push_back(r);
        *static_cast<void**>(entity_out) = r.ptr;
        return SW_OK;
    }
    static sw_status ent_spawn(const sw_entity* self, void* ent, void* kv)
    {
        CHECK(self == &active->entity);
        if (!active->entity_system_active) return SW_E_INVALID_OPERATION;
        auto* rec = active->find_entity_ptr(ent, true);
        if (!rec) return SW_E_INVALID_ARG;
        if (active->spawn_status != SW_OK) return active->spawn_status;
        rec->spawned = true;
        rec->last_kv = kv;
        return SW_OK;
    }
    static sw_status ent_despawn(const sw_entity* self, void* ent)
    {
        CHECK(self == &active->entity);
        if (!active->entity_system_active) return SW_E_INVALID_OPERATION;
        auto* rec = active->find_entity_ptr(ent, true);
        if (!rec) return SW_E_INVALID_ARG;
        if (active->despawn_status != SW_OK) return active->despawn_status;
        rec->live = false;
        return SW_OK;
    }
    static sw_status ent_set_transmit(const sw_entity* self, const void* ent,
                                      std::int32_t player_id, std::int32_t transmitting)
    {
        CHECK(self == &active->entity);
        auto* rec = active->find_entity_ptr(ent, true);
        if (!rec) return SW_E_INVALID_ARG;
        if (rec->index >= 16384u) return SW_E_INVALID_OPERATION;
        if (player_id == SW_ALL_PLAYERS) {
            for (std::int32_t p = 0; p < active->max_players; ++p)
                rec->blocked_players[p] = (transmitting == 0);
            return SW_OK;
        }
        if (player_id < 0 || player_id >= active->max_players)
            return SW_E_INVALID_ARG;
        rec->blocked_players[player_id] = (transmitting == 0);
        return SW_OK;
    }
    static sw_status ent_is_transmitting(const sw_entity* self, const void* ent,
                                         std::int32_t player_id, std::int32_t* out)
    {
        CHECK(self == &active->entity);
        if (!out) return SW_E_INVALID_ARG;
        auto* rec = active->find_entity_ptr(ent, true);
        if (!rec) return SW_E_INVALID_ARG;
        if (rec->index >= 16384u) return SW_E_INVALID_OPERATION;
        if (player_id < 0 || player_id >= active->max_players)
            return SW_E_INVALID_ARG;
        const auto it = rec->blocked_players.find(player_id);
        *out = (it != rec->blocked_players.end() && it->second) ? 0 : 1;
        return SW_OK;
    }

    sw_init init{info, hot, set_unload, set_all};
    sw_memory memory{alloc, free, resize, hook_address, unhook_address, hook_vtable,
                     unhook_vtable, signature, offset, scan, vtable, valve};
    sw_schema schema{schema_offset, changed};
    sw_shared shared{get, set, has, remove};
    sw_event event{
        ev_unregister, ev_add_precache,
        ev_on_tick, ev_on_world_update, ev_on_startup_server, ev_on_map_load, ev_on_map_unload,
        ev_on_steam_api_activated, ev_on_precache_resource,
        ev_on_client_connected, ev_on_client_connection_established, ev_on_client_put_in_server,
        ev_on_client_disconnected, ev_on_client_key_state_changed, ev_on_client_voice,
        ev_on_client_settings_changed, ev_on_client_steam_authorize, ev_on_client_steam_authorize_fail,
        ev_on_entity_created, ev_on_entity_spawned, ev_on_entity_deleted, ev_on_entity_parent_changed,
        ev_on_command_execute, ev_on_convar_value_changed, ev_on_convar_created,
        ev_on_concommand_created, ev_on_console_output
    };
    sw_entity entity{
        ent_iter_init, ent_iter_reset, ent_iter_next, ent_iter_next_handle,
        ent_iter_next_batch, ent_iter_next_handle_batch,
        ent_is_valid, ent_is_handle_valid, ent_get_by_handle, ent_get_by_index,
        ent_get_handle, ent_handle_from_packed, ent_handle_to_packed,
        ent_get_entity_system, ent_get_game_rules, ent_get_index,
        ent_get_designer_name, ent_get_name,
        ent_create_by_name, ent_spawn, ent_despawn,
        ent_set_transmit, ent_is_transmitting
    };
    sw_core core{&init, query_interface};
    sw_init_context context{query};

    host()
    {
        CHECK(!active);
        active = this;
        populate_default_entities();
    }
    ~host()
    {
        unload();
        CHECK(allocations.empty());
        CHECK(address_hooks.empty());
        CHECK(vtable_hooks.empty());
        CHECK(active_listener_count() == 0);
        active = nullptr;
    }
    std::size_t active_listener_count() const
    {
        std::size_t count = 0;
        for (const auto& e : event_entries)
            if (e.active) ++count;
        return count;
    }
    void notify()
    {
        initializing = false;
        if (all_fn) all_fn(all_data);
    }
    void unload()
    {
        initializing = false;
        auto fn = std::exchange(unload_fn, nullptr);
        auto data = std::exchange(unload_data, nullptr);
        all_fn = nullptr;
        all_data = nullptr;
        if (fn) fn(data);
    }
};

enum class behavior { success, error, load_exception, all_exception, unload_exception, bad_name };
behavior mode;
int loads = 0;
int notifications = 0;
int unloads = 0;
int destroyed = 0;
int bound_destructions = 0;
int member_bound_destructions = 0;

void reset_counts(behavior value = behavior::success)
{
    mode = value;
    loads = notifications = unloads = destroyed = bound_destructions = member_bound_destructions = 0;
}

struct core_probe {
    sw::Core api;

    explicit core_probe(sw::Core core) noexcept : api(core) {}

    ~core_probe()
    {
        if (api.Schema().GetOffset("CBaseEntity", "m_iHealth")) {
            CHECK(api.Misc().IsHotReloaded() == active->hot_reloaded);
            CHECK(api.Entity().GetEntitySystem() != nullptr);
            ++member_bound_destructions;
        }
    }
};

class test_extension : public sw::Extension {
public:
    test_extension()
    {
        CHECK(!core_ && !core_probe_);
    }
    ~test_extension() override
    {
        if (core_) {
            CHECK(core_->Schema().GetOffset("CBaseEntity", "m_iHealth"));
            CHECK(core_->Misc().IsHotReloaded() == active->hot_reloaded);
            CHECK(core_->Entity().GetGameRules() != nullptr);
            ++bound_destructions;
        }
        ++destroyed;
    }
    std::string_view Name() const noexcept override
    {
        CHECK(!core_ && !core_probe_);
        if (mode == behavior::bad_name) return {"bad\0name", 8};
        return {"Example-not-part-of-name", 7};
    }
    std::string_view Version() const noexcept override { return "1.0.0"; }
    sw::Result<void> OnLoad(sw::Core core) override
    {
        ++loads;
        core_ = core;
        core_probe_.emplace(core);
        CHECK(core.Misc().IsHotReloaded() == active->hot_reloaded);
        CHECK(active->name == "Example");
        auto allocation = core.Memory().Alloc(32);
        CHECK(allocation);
        buffer_ = *allocation;
        auto hook = core.Memory().HookAddress(reinterpret_cast<void*>(&original), &replacement);
        CHECK(hook);
        hook_ = std::move(*hook);
        auto listener = core.Event().OnStartupServer([]() noexcept {});
        CHECK(listener);
        startup_listener_ = std::move(*listener);
        if (mode == behavior::error) return std::unexpected(sw::Error(SW_E_FAILED, "expected detailed load error"));
        if (mode == behavior::load_exception) throw std::runtime_error("expected load exception");
        return {};
    }
    void OnAllExtensionsLoaded() override
    {
        ++notifications;
        CHECK(!active->initializing);
        CHECK(core_);
        CHECK(core_->Misc().IsHotReloaded() == active->hot_reloaded);
        CHECK(core_->Shared().HasSharedPointer("absent") && !*core_->Shared().HasSharedPointer("absent"));
        CHECK(core_->QueryInterface("SwCustom00001"));
        if (mode == behavior::all_exception) throw std::runtime_error("expected notification exception");
    }
    void OnUnload() override
    {
        ++unloads;
        CHECK(!active->initializing);
        CHECK(core_);
        CHECK(core_->Misc().IsHotReloaded() == active->hot_reloaded);
        CHECK(core_->Schema().GetOffset("CBaseEntity", "m_iHealth"));
        CHECK(core_->Memory().Free(buffer_));
        buffer_ = nullptr;
        if (mode == behavior::unload_exception) throw std::runtime_error("expected unload exception");
    }
private:
    std::optional<sw::Core> core_;
    std::optional<core_probe> core_probe_;
    void* buffer_ = nullptr;
    sw::AddressHook<function> hook_;
    sw::EventListener startup_listener_;
};

class simple_extension final : public sw::Extension {
public:
    std::string_view Name() const noexcept override { return "Simple"; }
    std::string_view Version() const noexcept override { return "1.0.0"; }
    sw::Result<void> OnLoad(sw::Core core) override
    {
        auto offset = core.Schema().GetOffset("CBaseEntity", "m_iHealth");
        if (!offset)
            return std::unexpected(offset.error());
        return {};
    }
};

void check_error(const auto& result, sw_status code,
                 std::initializer_list<std::string_view> fragments)
{
    CHECK(!result);
    CHECK(result.error().code() == code);
    for (const auto fragment : fragments)
        CHECK(result.error().msg().find(fragment) != std::string::npos);
}

void resource_contracts()
{
    host host;
    sw::Memory memory(&host.memory);
    {
        auto allocation = memory.Alloc(16);
        CHECK(allocation);
        void* pointer = *allocation;
        std::memset(pointer, 42, 16);
        auto* previous = pointer;
        host.fail_resize = true;
        auto failed = memory.Resize(pointer, 128);
        check_error(failed, SW_E_FAILED, {"memory.resize", "null", "128", "original allocation remains valid"});
        CHECK(pointer == previous && host.allocations.at(pointer) == 16);
        CHECK(static_cast<unsigned char*>(pointer)[0] == 42);
        host.fail_resize = false;
        auto resized = memory.Resize(pointer, 64);
        CHECK(resized && *resized != previous);
        pointer = *resized;
        CHECK(host.allocations.at(pointer) == 64 && static_cast<unsigned char*>(pointer)[0] == 42);
        CHECK(memory.Free(pointer));
        CHECK(host.allocations.empty() && host.frees == 1);
    }
    {
        void* pointer;
        {
            auto allocation = memory.Alloc(4);
            CHECK(allocation);
            pointer = *allocation;
        }
        CHECK(host.allocations.contains(pointer));
        CHECK(memory.Free(pointer));
    }
    {
        auto zero = memory.Alloc(0);
        CHECK(zero && *zero && host.last_alloc_size == 0 && host.alloc_calls == 3);
        CHECK(memory.Free(*zero));
        auto fresh = memory.Resize(nullptr, 8);
        CHECK(fresh && *fresh);
        const auto previous_calls = host.resize_calls;
        auto empty = memory.Resize(*fresh, 0);
        CHECK(empty && *empty == nullptr);
        CHECK(host.resize_calls == previous_calls + 1 && host.last_resize_size == 0);
        CHECK(host.allocations.empty());
        CHECK(memory.Free(nullptr));
    }
    {
        auto hook = memory.HookAddress(reinterpret_cast<void*>(&original), &replacement);
        CHECK(hook && hook->Original()(3) == 4);
        auto moved = std::move(*hook);
        CHECK(!*hook && !hook->Original());
        auto target = memory.HookAddress(reinterpret_cast<void*>(&original), &replacement);
        CHECK(target);
        *target = std::move(moved);
        CHECK(!moved && !moved.Original());
        CHECK(host.address_unhooks == 1);
    }
    CHECK(host.address_unhooks == 2);
    {
        auto hook = memory.HookVTable(&host.object, 2, &replacement);
        CHECK(hook && hook->Original()(0) == 1);
        CHECK(hook->Reset());
        CHECK(!*hook && !hook->Original());
        CHECK(hook->Reset());
    }
    CHECK(host.vtable_unhooks == 1);
    host.fail_hook = true;
    CHECK(!memory.HookAddress(reinterpret_cast<void*>(&original), &replacement));
    host.fail_hook = false;
    host.broken_hook = true;
    CHECK(!memory.HookAddress(reinterpret_cast<void*>(&original), &replacement));
    CHECK(host.address_hooks.empty() && host.address_unhooks == 3);
}

void lookup_contracts()
{
    host host;
    // Explicitly verify sw_schema_00001::get_offset field name is preserved.
    CHECK(host.schema.get_offset == &host::schema_offset);
    sw::Memory memory(&host.memory);
    sw::Schema schema(&host.schema);
    sw::Shared shared(&host.shared);
    CHECK(*memory.GameDataGetOffset("offset") == 0);
    CHECK(!memory.GameDataGetOffset("absent"));
    CHECK(memory.GameDataResolveSignature("sig"));
    CHECK(memory.ResolveSignature("server", "sig"));
    CHECK(*memory.FindVTable("server", "Entity") == &host.object);
    CHECK(*memory.GetValveInterface("Example001") == &host.object);
    CHECK(*schema.GetOffset("CBaseEntity", "m_iHealth") == 0);
    CHECK(!schema.GetOffset("CBaseEntity", "absent"));
    CHECK(schema.SetStateChanged(&host.object, "CBaseEntity", "m_iHealth"));
    CHECK(host.state_changes == 1);
    CHECK(!schema.SetStateChanged(nullptr, "CBaseEntity", "m_iHealth"));
    CHECK(shared.SetSharedPointer("null", nullptr));
    CHECK(*shared.HasSharedPointer("null"));
    auto registered_null = shared.GetSharedPointer("null");
    CHECK(registered_null && *registered_null == nullptr);
    CHECK(!shared.GetSharedPointer("absent"));
    CHECK(!*shared.HasSharedPointer("absent"));
    CHECK(shared.SetSharedPointer("object", &host.object));
    CHECK(*shared.GetSharedPointer("object") == &host.object);
    CHECK(shared.RemoveSharedPointer("null"));
    CHECK(!shared.RemoveSharedPointer("null"));
    const std::string_view substring("object-suffix", 6);
    CHECK(*shared.GetSharedPointer(substring) == &host.object);
    CHECK(!shared.SetSharedPointer(std::string_view("bad\0key", 7), nullptr));
    CHECK(!memory.GameDataResolveSignature(std::string_view("sig\0suffix", 10)));
    CHECK(!schema.GetOffset("CBaseEntity", std::string_view("m_iHealth\0suffix", 16)));
    CHECK(!sw::Memory(nullptr).Alloc(1));
    CHECK(!sw::Schema(nullptr).GetOffset("Entity", "field"));
    CHECK(!sw::Shared(nullptr).GetSharedPointer("key"));
}

void result_contracts()
{
    std::string message = "custom extension failure";
    sw::Result<int> result = std::unexpected(sw::Error(-123, message));
    message.clear();
    check_error(result, -123, {"custom extension failure"});
    sw::Result<void> propagated = std::unexpected(result.error());
    check_error(propagated, -123, {"custom extension failure"});
    const sw::Error& error = propagated.error();
    CHECK(error.msg() == "custom extension failure");
}

void error_contracts()
{
    host host;
    sw::Memory memory(&host.memory);
    sw::Schema schema(&host.schema);
    sw::Shared shared(&host.shared);
    host.fail_alloc = true;
    check_error(memory.Alloc(1024), SW_E_FAILED, {"memory.alloc", "allocator returned null", "1024"});
    host.fail_alloc = false;
    host.broken_alloc = true;
    check_error(memory.Alloc(32), SW_E_FAILED, {"memory.alloc", "null", "32"});
    host.broken_alloc = false;

    const auto saved_free = std::exchange(host.memory.free, nullptr);
    auto allocated = memory.Alloc(1);
    CHECK(allocated && *allocated);
    check_error(memory.Free(*allocated), SW_E_FAILED, {"memory.free", "free callback is unavailable"});
    host.memory.free = saved_free;
    CHECK(memory.Free(*allocated));

    check_error(memory.GameDataResolveSignature("absent"), SW_E_INVALID_ARG, {"gamedata_resolve_signature", "absent", "name does not exist"});
    check_error(memory.GameDataResolveSignature("null"), SW_E_FAILED, {"gamedata_resolve_signature", "null", "stored signature address is null"});
    check_error(memory.GameDataResolveSignature("broken"), SW_E_FAILED, {"gamedata_resolve_signature", "broken", "null"});
    check_error(memory.GameDataGetOffset("absent"), SW_E_INVALID_ARG, {"gamedata_get_offset", "absent", "offset name does not exist"});
    check_error(memory.ResolveSignature("missing", "pattern"), SW_E_FAILED, {"resolve_signature", "missing", "pattern", "scan failed"});
    check_error(memory.FindVTable("server", "MissingClass"), SW_E_FAILED, {"find_vtable", "MissingClass", "lookup failed"});
    check_error(memory.GetValveInterface("Missing001"), SW_E_FAILED, {"get_valve_interface", "Missing001", "lookup failed"});
    check_error(schema.GetOffset("MissingClass", "field"), SW_E_INVALID_ARG, {"schema.get_offset", "MissingClass", "field", "class or field does not exist"});
    check_error(schema.SetStateChanged(&host.object, "CBaseEntity", "missing"), SW_E_INVALID_ARG, {"set_state_changed", "CBaseEntity", "missing", "class or field does not exist"});
    check_error(schema.SetStateChanged(nullptr, "CBaseEntity", "m_iHealth"), SW_E_INVALID_ARG, {"set_state_changed", "object is null"});
    check_error(shared.GetSharedPointer("absent"), SW_E_INVALID_ARG, {"shared.get_shared_pointer", "absent", "key does not exist"});
    check_error(shared.RemoveSharedPointer("absent"), SW_E_INVALID_ARG, {"shared.remove_shared_pointer", "absent", "key does not exist"});

    const std::string_view invalid("bad\0text", 8);
    check_error(memory.GameDataResolveSignature(invalid), SW_E_INVALID_ARG, {"gamedata_resolve_signature", "name", "embedded NUL"});
    check_error(memory.GameDataGetOffset(invalid), SW_E_INVALID_ARG, {"gamedata_get_offset", "name", "embedded NUL"});
    check_error(memory.ResolveSignature(invalid, "sig"), SW_E_INVALID_ARG, {"resolve_signature", "library", "embedded NUL"});
    check_error(memory.ResolveSignature("server", invalid), SW_E_INVALID_ARG, {"resolve_signature", "pattern", "embedded NUL"});
    check_error(memory.FindVTable(invalid, "Entity"), SW_E_INVALID_ARG, {"find_vtable", "library", "embedded NUL"});
    check_error(memory.FindVTable("server", invalid), SW_E_INVALID_ARG, {"find_vtable", "class_name", "embedded NUL"});
    check_error(memory.GetValveInterface(invalid), SW_E_INVALID_ARG, {"get_valve_interface", "version", "embedded NUL"});
    check_error(schema.GetOffset(invalid, "field"), SW_E_INVALID_ARG, {"schema.get_offset", "class_name", "embedded NUL"});
    check_error(schema.GetOffset("Entity", invalid), SW_E_INVALID_ARG, {"schema.get_offset", "field_name", "embedded NUL"});
    check_error(schema.SetStateChanged(&host.object, invalid, "field"), SW_E_INVALID_ARG, {"set_state_changed", "class_name", "embedded NUL"});
    check_error(schema.SetStateChanged(&host.object, "Entity", invalid), SW_E_INVALID_ARG, {"set_state_changed", "field_name", "embedded NUL"});
    check_error(shared.GetSharedPointer(invalid), SW_E_INVALID_ARG, {"shared.get_shared_pointer", "key", "embedded NUL"});
    check_error(shared.SetSharedPointer(invalid, nullptr), SW_E_INVALID_ARG, {"shared.set_shared_pointer", "key", "embedded NUL"});
    check_error(shared.HasSharedPointer(invalid), SW_E_INVALID_ARG, {"shared.has_shared_pointer", "key", "embedded NUL"});
    check_error(shared.RemoveSharedPointer(invalid), SW_E_INVALID_ARG, {"shared.remove_shared_pointer", "key", "embedded NUL"});

    check_error(memory.HookAddress(nullptr, &replacement), SW_E_INVALID_ARG, {"hook_address", "address is null"});
    check_error(memory.HookAddress(reinterpret_cast<void*>(&original), static_cast<function>(nullptr)), SW_E_INVALID_ARG, {"hook_address", "replacement function is null"});
    check_error(memory.HookVTable(nullptr, 2, &replacement), SW_E_INVALID_ARG, {"hook_vtable", "vtable address is null"});
    check_error(memory.HookVTable(&host.object, 2, static_cast<function>(nullptr)), SW_E_INVALID_ARG, {"hook_vtable", "replacement function is null"});
    check_error(memory.HookVTable(&host.object, UINT32_MAX, &replacement), SW_E_INVALID_ARG, {"hook_vtable", "index", "exceeds INT_MAX"});
    host.fail_hook = true;
    check_error(memory.HookAddress(reinterpret_cast<void*>(&original), &replacement), SW_E_FAILED, {"hook_address", "trampoline is null", "not enabled"});
    check_error(memory.HookVTable(&host.object, 2, &replacement), SW_E_FAILED, {"hook_vtable", "trampoline is null", "not enabled"});
    host.fail_hook = false;
    host.broken_hook = true;
    check_error(memory.HookVTable(&host.object, 2, &replacement), SW_E_FAILED, {"hook_vtable", "success", "null"});
    CHECK(host.vtable_hooks.empty() && host.vtable_unhooks == 1);
    host.broken_hook = false;

    auto hook = memory.HookAddress(reinterpret_cast<void*>(&original), &replacement);
    CHECK(hook);
    const auto saved_unhook = std::exchange(host.memory.unhook_address,
        +[](const sw_memory*, sw_hook_handle) -> sw_status { return SW_E_INVALID_ARG; });
    check_error(hook->Reset(), SW_E_INVALID_ARG, {"unhook_address", "interface or hook handle is null"});
    CHECK(*hook && hook->Original());
    host.memory.unhook_address = +[](const sw_memory*, sw_hook_handle) -> sw_status {
        throw std::runtime_error("unhook exception details");
    };
    check_error(hook->Reset(), SW_E_FAILED, {"unhook_address", "unhook exception details"});
    host.memory.unhook_address = saved_unhook;
    CHECK(hook->Reset());

    sw_memory absent_memory{};
    sw_schema absent_schema{};
    sw_shared absent_shared{};
    for (const auto* api : {static_cast<const sw_memory*>(nullptr), static_cast<const sw_memory*>(&absent_memory)}) {
        const sw::Memory absent(api);
        check_error(absent.Alloc(1), SW_E_FAILED, {"memory.alloc", "unavailable"});
        check_error(absent.Free(nullptr), SW_E_FAILED, {"memory.free", "unavailable"});
        check_error(absent.Resize(nullptr, 1), SW_E_FAILED, {"memory.resize", "unavailable"});
        check_error(absent.GameDataResolveSignature("sig"), SW_E_FAILED, {"gamedata_resolve_signature", "unavailable"});
        check_error(absent.GameDataGetOffset("offset"), SW_E_FAILED, {"gamedata_get_offset", "unavailable"});
        check_error(absent.ResolveSignature("server", "sig"), SW_E_FAILED, {"resolve_signature", "unavailable"});
        check_error(absent.FindVTable("server", "Entity"), SW_E_FAILED, {"find_vtable", "unavailable"});
        check_error(absent.GetValveInterface("Example001"), SW_E_FAILED, {"get_valve_interface", "unavailable"});
        check_error(absent.HookAddress(reinterpret_cast<void*>(&original), &replacement), SW_E_FAILED, {"hook_address", "unavailable"});
        check_error(absent.HookVTable(&host.object, 2, &replacement), SW_E_FAILED, {"hook_vtable", "unavailable"});
    }
    for (const auto* api : {static_cast<const sw_schema*>(nullptr), static_cast<const sw_schema*>(&absent_schema)}) {
        check_error(sw::Schema(api).GetOffset("Entity", "field"), SW_E_FAILED, {"schema.get_offset", "unavailable"});
        check_error(sw::Schema(api).SetStateChanged(&host.object, "Entity", "field"), SW_E_FAILED, {"set_state_changed", "unavailable"});
    }
    for (const auto* api : {static_cast<const sw_shared*>(nullptr), static_cast<const sw_shared*>(&absent_shared)}) {
        const sw::Shared absent(api);
        check_error(absent.GetSharedPointer("key"), SW_E_FAILED, {"shared.get_shared_pointer", "unavailable"});
        check_error(absent.SetSharedPointer("key", nullptr), SW_E_FAILED, {"shared.set_shared_pointer", "unavailable"});
        check_error(absent.HasSharedPointer("key"), SW_E_FAILED, {"shared.has_shared_pointer", "unavailable"});
        check_error(absent.RemoveSharedPointer("key"), SW_E_FAILED, {"shared.remove_shared_pointer", "unavailable"});
    }

    host.offset_status = SW_E_BUFFER_TOO_SMALL;
    check_error(memory.GameDataGetOffset("offset"), SW_E_BUFFER_TOO_SMALL, {"gamedata_get_offset", "buffer is too small"});
    host.offset_status = SW_E_INVALID_OPERATION;
    check_error(memory.GameDataGetOffset("offset"), SW_E_INVALID_OPERATION, {"gamedata_get_offset", "not allowed in the current state"});
    host.offset_status = -91;
    check_error(memory.GameDataGetOffset("offset"), -91, {"gamedata_get_offset", "unexpected status -91"});
}

void lifecycle_contracts()
{
    for (const bool hot_reloaded : {false, true})
    for (auto value : {behavior::success, behavior::error, behavior::load_exception,
                       behavior::all_exception, behavior::unload_exception, behavior::bad_name}) {
        reset_counts(value);
        host host;
        host.hot_reloaded = hot_reloaded;
        const auto status = sw::RunExtension<test_extension>(&host.context);
        if (value == behavior::bad_name) CHECK(status == SW_E_INVALID_ARG && loads == 0);
        else if (value == behavior::error) CHECK(status == SW_E_FAILED);
        else if (value == behavior::load_exception) CHECK(status == SW_E_FAILED);
        else CHECK(status == SW_OK);
        CHECK(destroyed == 0);
        if (status == SW_OK) {
            CHECK(host.version == "1.0.0" && host.author_absent && host.description_absent);
            host.notify();
            host.notify();
            CHECK(notifications == 2);
        }
        host.unload();
        const int saved_views = value == behavior::bad_name ? 0 : 1;
        CHECK(destroyed == 1 && bound_destructions == saved_views && member_bound_destructions == saved_views);
        CHECK(unloads == (value == behavior::bad_name ? 0 : 1));
        CHECK(host.allocations.empty() && host.address_hooks.empty());
        CHECK(host.active_listener_count() == 0);
        CHECK(host.hot_queries == 1);
        host.unload();
        CHECK(destroyed == 1);
    }
    {
        reset_counts();
        host host;
        host.unload_registration_status = SW_E_FAILED;
        CHECK(sw::RunExtension<test_extension>(&host.context) == SW_E_FAILED);
        CHECK(destroyed == 1 && bound_destructions == 0 && loads == 0 && unloads == 0);
        CHECK(member_bound_destructions == 0);
        CHECK(!host.unload_fn);
    }
    {
        reset_counts();
        host host;
        host.all_registration_status = SW_E_FAILED;
        CHECK(sw::RunExtension<test_extension>(&host.context) == SW_E_FAILED);
        CHECK(destroyed == 0 && loads == 0);
        host.unload();
        CHECK(destroyed == 1 && bound_destructions == 0 && unloads == 0);
        CHECK(member_bound_destructions == 0);
    }
    {
        reset_counts();
        host host;
        host.metadata_status = -42;
        CHECK(sw::RunExtension<test_extension>(&host.context) == -42);
        CHECK(loads == 0 && destroyed == 0);
        host.unload();
        CHECK(destroyed == 1 && bound_destructions == 0 && unloads == 0);
        CHECK(member_bound_destructions == 0);
    }
    {
        reset_counts();
        host host;
        host.query_status = SW_E_FAILED;
        CHECK(sw::RunExtension<test_extension>(&host.context) == SW_E_FAILED);
        CHECK(!host.unload_fn && loads == 0 && destroyed == 0);
        CHECK(sw::RunExtension<test_extension>(nullptr) == SW_E_INVALID_ARG);
        sw_init_context empty{};
        CHECK(sw::RunExtension<test_extension>(&empty) == SW_E_INVALID_ARG);
    }
    {
        host host;
        CHECK(sw::RunExtension<simple_extension>(&host.context) == SW_OK);
        host.notify();
        host.unload();
        CHECK(host.hot_queries == 1 && !host.unload_fn && !host.all_fn);
    }
}

void core_v2_contracts()
{
    {
        // Default-constructed Core reports unavailable for every subsystem and QueryInterface.
        sw::Core empty;
        check_error(empty.QueryInterface(SW_IFACE_MEMORY), SW_E_FAILED, {"core.query_interface", "unavailable"});
        check_error(empty.QueryInterface<const sw_memory>(SW_IFACE_MEMORY), SW_E_FAILED, {"core.query_interface", "unavailable"});
        check_error(empty.Memory().Alloc(8), SW_E_FAILED, {"memory.alloc", "unavailable"});
        check_error(empty.Schema().GetOffset("A", "b"), SW_E_FAILED, {"schema.get_offset", "unavailable"});
        check_error(empty.Shared().HasSharedPointer("k"), SW_E_FAILED, {"shared.has_shared_pointer", "unavailable"});
        check_error(empty.Event().Unregister(1), SW_E_FAILED, {"event.unregister", "unavailable"});
        check_error(empty.Entity().Iter(), SW_E_FAILED, {"entity.iter", "unavailable"});
        CHECK(!empty.Misc().IsHotReloaded());
    }
    {
        host host;
        sw::Core core(&host.core, &host.memory, &host.schema, &host.shared, &host.event, &host.entity, sw::Misc(true));
        CHECK(core.Misc().IsHotReloaded());

        auto raw_mem = core.QueryInterface(SW_IFACE_MEMORY);
        CHECK(raw_mem && *raw_mem == &host.memory);
        auto typed_ent = core.QueryInterface<const sw_entity>(SW_IFACE_ENTITY);
        CHECK(typed_ent && *typed_ent == &host.entity);
        auto custom = core.QueryInterface<int>("SwCustom00001");
        CHECK(custom && *custom == &host.object);

        const std::string_view slice("SwCustom00001-extra", 13);
        auto from_slice = core.QueryInterface(slice);
        CHECK(from_slice && *from_slice == &host.object);

        check_error(core.QueryInterface("SwMissing00001"), SW_E_FAILED,
            {"core.query_interface", "SwMissing00001", "not found"});
        check_error(core.QueryInterface("SwNull00001"), SW_E_FAILED,
            {"core.query_interface", "SwNull00001", "null interface pointer"});
        check_error(core.QueryInterface(std::string_view("bad\0iface", 9)), SW_E_INVALID_ARG,
            {"core.query_interface", "embedded NUL"});

        const auto saved_qi = std::exchange(host.core.query_interface, nullptr);
        check_error(core.QueryInterface(SW_IFACE_EVENT), SW_E_FAILED,
            {"core.query_interface", "unavailable"});
        host.core.query_interface = saved_qi;
    }
    {
        // RunExtension fails cleanly when core->query_interface is null.
        reset_counts();
        host host;
        host.core.query_interface = nullptr;
        CHECK(sw::RunExtension<test_extension>(&host.context) == SW_E_INVALID_ARG);
        CHECK(loads == 0 && destroyed == 0 && !host.unload_fn);
    }
    // RunExtension fails cleanly if ANY required subsystem query fails or returns null on SW_OK.
    for (const char* iface : {SW_IFACE_MEMORY, SW_IFACE_SCHEMA, SW_IFACE_SHARED, SW_IFACE_EVENT, SW_IFACE_ENTITY}) {
        {
            reset_counts();
            host host;
            host.fail_iface = iface;
            CHECK(sw::RunExtension<test_extension>(&host.context) == SW_E_FAILED);
            CHECK(loads == 0 && destroyed == 0 && !host.unload_fn);
        }
        {
            reset_counts();
            host host;
            host.null_iface = iface;
            CHECK(sw::RunExtension<test_extension>(&host.context) == SW_E_FAILED);
            CHECK(loads == 0 && destroyed == 0 && !host.unload_fn);
        }
    }
}

void types_and_s2sdk_contracts()
{
    CHECK(sw::InvalidEntityIndex == SW_INVALID_ENTITY_INDEX);
    CHECK(sw::InvalidPackedEntityHandle == SW_INVALID_PACKED_ENTITY_HANDLE);
    CHECK(sw::detail::to_raw_entity_handle(sw::InvalidEntityHandle) == SW_INVALID_ENTITY_HANDLE);
    CHECK(sw::detail::to_raw_player_slot(sw::AllPlayers) == SW_ALL_PLAYERS);

    const sw_entity_handle raw_h = (42u & 0x7FFFu) | (17u << 15);
    const sw::EntityHandle h = sw::detail::from_raw_entity_handle(raw_h);
    CHECK(sw::detail::to_raw_entity_handle(h) == raw_h);

    const sw::PlayerSlot slot = sw::detail::from_raw_player_slot(7);
    CHECK(sw::detail::to_raw_player_slot(slot) == 7);

    constexpr std::uint64_t raw_steam = 76561198012345678ULL;
    const sw::SteamID steam = sw::detail::from_raw_steam_id(raw_steam);
    CHECK(sw::detail::to_raw_steam_id(steam) == raw_steam);

    const sw::AuthSessionResponse resp = sw::detail::from_raw_auth_session_response(3);
    CHECK(sw::detail::to_raw_auth_session_response(resp) == 3);

#if SW_USE_AM_S2SDK
    CHECK(!sw::InvalidEntityHandle.IsValid());
    CHECK(sw::InvalidEntityHandle.ToInt() == SW_INVALID_ENTITY_HANDLE);
    CHECK(h.IsValid());
    CHECK(h.GetEntryIndex() == 42);
    CHECK(h.GetSerialNumber() == 17);
    CHECK(h.ToInt() == raw_h);
    CHECK(slot.Get() == 7);
    CHECK(slot.IsValid());
    CHECK(sw::AllPlayers.Get() == SW_ALL_PLAYERS);
    CHECK(steam.ConvertToUint64() == raw_steam);
    CHECK(resp == k_EAuthSessionResponseVACBanned);
#else
    CHECK(h == raw_h);
    CHECK(slot == 7);
    CHECK(steam == raw_steam);
    CHECK(resp == 3);
#endif
}

struct member_event_receiver {
    int calls = 0;
    int const_calls = 0;
    sw::HookResult next_result = sw::HookResult::Continue;

    void on_tick(bool sim, bool first, bool last) noexcept
    {
        if (sim && !first && last) ++calls;
    }
    void on_world_const(bool sim) const noexcept
    {
        if (sim) ++const_cast<member_event_receiver*>(this)->const_calls;
    }
    sw::HookResult on_connect(sw::PlayerSlot slot, sw::SteamID id,
                              std::string_view name, std::string_view net_id) noexcept
    {
        if (sw::detail::to_raw_player_slot(slot) == 3 &&
            sw::detail::to_raw_steam_id(id) == 76561198000000001ULL &&
            name == "Alice" && net_id == "STEAM_1:0:1") {
            ++calls;
        }
        return next_result;
    }
    void on_connect_void(sw::PlayerSlot, sw::SteamID, std::string_view, std::string_view)
    {
        ++calls;
    }
    sw::HookResult on_cmd(std::span<const char* const> argv, std::string_view full,
                          sw::Command* cmd, sw::HookMode m) noexcept
    {
        if (argv.size() == 2 && std::strcmp(argv[0], "sv_test") == 0 &&
            std::strcmp(argv[1], "1") == 0 && full == "sv_test 1" &&
            cmd != nullptr && m == sw::HookMode::Pre) {
            ++calls;
        }
        return next_result;
    }
    void on_cmd_void(std::span<const char* const>, std::string_view, sw::Command*, sw::HookMode)
    {
        ++calls;
    }
};

void event_contracts()
{
    host host;
    sw::Event ev(&host.event);
    g_free_tick_calls = 0;
    g_stateless_hits = 0;

    // 1. Stateless lambda: zero allocation (user_data == nullptr) + Detach() succeeds!
    {
        auto reg = ev.OnTick([](bool s, bool f, bool l) noexcept {
            if (s && f && l) ++g_stateless_hits;
        });
        CHECK(reg && *reg && reg->Handle() != SW_INVALID_LISTENER);
        const auto& e = host.event_entries.back();
        CHECK(e.user_data == nullptr);
        e.fn.on_tick(1, 1, 1, e.user_data);
        CHECK(g_stateless_hits == 1);

        auto detached = reg->Detach();
        CHECK(detached && *detached == e.handle);
        CHECK(!*reg && reg->Handle() == SW_INVALID_LISTENER);
        CHECK(host.active_listener_count() == 1);
        CHECK(ev.Unregister(*detached));
        CHECK(host.active_listener_count() == 0);
    }

    // 2. Compile-time NTTP member function (non-const & const): zero allocation + Detach() + null obj check.
    {
        member_event_receiver receiver;
        auto reg = ev.OnTick<&member_event_receiver::on_tick>(&receiver);
        CHECK(reg && host.event_entries.back().user_data == &receiver);
        host.event_entries.back().fn.on_tick(1, 0, 1, host.event_entries.back().user_data);
        CHECK(receiver.calls == 1);
        auto d = reg->Detach();
        CHECK(d && ev.Unregister(*d));

        const member_event_receiver& const_receiver = receiver;
        auto reg_const = ev.OnWorldUpdate<&member_event_receiver::on_world_const>(&const_receiver);
        CHECK(reg_const && host.event_entries.back().user_data == &const_receiver);
        host.event_entries.back().fn.on_world_update(1, host.event_entries.back().user_data);
        CHECK(receiver.const_calls == 1);

        check_error(ev.OnTick<&member_event_receiver::on_tick>(static_cast<member_event_receiver*>(nullptr)),
            SW_E_INVALID_ARG, {"event.on_tick", "target object is null"});
        check_error(ev.OnCommandExecute<&member_event_receiver::on_cmd>(
                sw::HookMode::Pre, static_cast<member_event_receiver*>(nullptr)),
            SW_E_INVALID_ARG, {"event.on_command_execute", "target object is null"});
    }

    // 3. Function reference, function pointer, null function pointer.
    {
        auto r_ref = ev.OnTick(free_tick_callback);
        CHECK(r_ref);
        host.event_entries.back().fn.on_tick(1, 1, 0, host.event_entries.back().user_data);
        CHECK(g_free_tick_calls == 1);

        auto r_ptr = ev.OnTick(&free_tick_callback);
        CHECK(r_ptr);
        host.event_entries.back().fn.on_tick(1, 1, 0, host.event_entries.back().user_data);
        CHECK(g_free_tick_calls == 2);

        check_error(ev.OnTick(static_cast<void (*)(bool, bool, bool)>(nullptr)),
            SW_E_INVALID_ARG, {"event.on_tick", "function pointer is null"});
        check_error(ev.OnCommandExecute(sw::HookMode::Pre,
                static_cast<void (*)(std::span<const char* const>, std::string_view, sw::Command*, sw::HookMode)>(nullptr)),
            SW_E_INVALID_ARG, {"event.on_command_execute", "function pointer is null"});
    }

    // 4. Capturing & move-only lambdas, Detach() rejection, move semantics, re-entrant self-Reset() (nested).
    {
        int dtor_count = 0;
        struct move_only_tracker {
            int* count = nullptr;
            explicit move_only_tracker(int* c) : count(c) {}
            move_only_tracker(move_only_tracker&& other) noexcept : count(std::exchange(other.count, nullptr)) {}
            move_only_tracker(const move_only_tracker&) = delete;
            ~move_only_tracker() { if (count) ++(*count); }
        };

        sw::EventListener listener;
        int captured_after_reset = 0;
        int nested_calls = 0;
        mock_event_entry saved_entry{};

        auto reg = ev.OnMapLoad(
            [&listener, &captured_after_reset, &nested_calls, &saved_entry, &dtor_count,
             tracker = move_only_tracker(&dtor_count), secret = 9876](std::string_view map) {
                ++nested_calls;
                if (map == "outer") {
                    // Trigger nested dispatch before self-resetting inside inner call!
                    saved_entry.fn.on_map_load("inner", saved_entry.user_data);
                    CHECK(dtor_count == 0); // Still inside outer frame -> must NOT be destroyed yet!
                    captured_after_reset = secret; // Must NOT be UAF!
                } else if (map == "inner") {
                    auto reset_res = listener.Reset();
                    CHECK(reset_res);
                    CHECK(!listener);
                    CHECK(dtor_count == 0); // Must be deferred until outer unwinds!
                    CHECK(secret == 9876);
                }
            });
        CHECK(reg);
        saved_entry = host.event_entries.back();
        listener = std::move(*reg);
        CHECK(!*reg && static_cast<bool>(listener));

        // Detach on stateful listener MUST fail with SW_E_INVALID_OPERATION and keep ownership!
        check_error(listener.Detach(), SW_E_INVALID_OPERATION, {"event.detach", "heap callback state"});
        CHECK(static_cast<bool>(listener));

        // Move assignment over an active listener unregisters the previous listener.
        auto extra = ev.OnStartupServer([x = 1]() { (void)x; });
        CHECK(extra);
        const int unregs_before = host.event_unregisters;
        *extra = std::move(listener);
        CHECK(host.event_unregisters == unregs_before + 1);
        listener = std::move(*extra);

        saved_entry.fn.on_map_load("outer", saved_entry.user_data);
        CHECK(nested_calls == 2);
        CHECK(captured_after_reset == 9876);
        CHECK(!listener);
        CHECK(dtor_count == 1); // Destroyed cleanly once outermost invocation unwound!
    }

    // 5. All 4 HookResult values + void return on OnClientConnected & OnCommandExecute + exception containment.
    {
        member_event_receiver r;
        auto conn = ev.OnClientConnected<&member_event_receiver::on_connect>(&r);
        CHECK(conn);
        const auto conn_entry = host.event_entries.back();
        for (const auto expected : {sw::HookResult::Continue, sw::HookResult::Stop,
                                    sw::HookResult::Handled, sw::HookResult::CancelOriginal}) {
            r.next_result = expected;
            const auto got = conn_entry.fn.on_client_connected(
                3, 76561198000000001ULL, "Alice", "STEAM_1:0:1", conn_entry.user_data);
            CHECK(got == static_cast<sw_hook_result>(expected));
        }
        CHECK(r.calls == 4);

        auto conn_void = ev.OnClientConnected<&member_event_receiver::on_connect_void>(&r);
        CHECK(conn_void);
        const auto cv_entry = host.event_entries.back();
        CHECK(cv_entry.fn.on_client_connected(0, 0, nullptr, nullptr, cv_entry.user_data) == SW_HOOK_CONTINUE);

        int fake_cmd_storage = 0;
        const char* argv[] = {"sv_test", "1"};
        auto cmd = ev.OnCommandExecute<&member_event_receiver::on_cmd>(sw::HookMode::Pre, &r);
        CHECK(cmd);
        const auto cmd_entry = host.event_entries.back();
        CHECK(cmd_entry.mode == SW_HOOK_MODE_PRE);
        for (const auto expected : {sw::HookResult::Continue, sw::HookResult::Stop,
                                    sw::HookResult::Handled, sw::HookResult::CancelOriginal}) {
            r.next_result = expected;
            const auto got = cmd_entry.fn.on_command_execute(
                2, argv, "sv_test 1", &fake_cmd_storage, SW_HOOK_MODE_PRE, cmd_entry.user_data);
            CHECK(got == static_cast<sw_hook_result>(expected));
        }
        CHECK(r.calls == 9);

        auto cmd_post_void = ev.OnCommandExecute(sw::HookMode::Post,
            [](std::span<const char* const> args, std::string_view str, sw::Command* c, sw::HookMode m) {
                CHECK(args.empty() && str.empty() && c == nullptr && m == sw::HookMode::Post);
            });
        CHECK(cmd_post_void);
        const auto cp_entry = host.event_entries.back();
        CHECK(cp_entry.mode == SW_HOOK_MODE_POST);
        CHECK(cp_entry.fn.on_command_execute(0, nullptr, nullptr, nullptr, SW_HOOK_MODE_POST, cp_entry.user_data) == SW_HOOK_CONTINUE);
        CHECK(cp_entry.fn.on_command_execute(-3, argv, nullptr, nullptr, SW_HOOK_MODE_POST, cp_entry.user_data) == SW_HOOK_CONTINUE);

        // Invalid HookMode forwarded to host -> SW_E_INVALID_ARG.
        check_error(ev.OnCommandExecute(static_cast<sw::HookMode>(99),
                [](std::span<const char* const>, std::string_view, sw::Command*, sw::HookMode) {}),
            SW_E_INVALID_ARG, {"event.on_command_execute", "hook mode is invalid"});

        // Exception containment (std::exception & unknown exception) in void and hook callbacks.
        auto throwing_void = ev.OnStartupServer([]() { throw std::runtime_error("expected void throw"); });
        CHECK(throwing_void);
        host.event_entries.back().fn.on_startup_server(host.event_entries.back().user_data);

        auto throwing_unknown = ev.OnSteamAPIActivated([]() { throw 42; });
        CHECK(throwing_unknown);
        host.event_entries.back().fn.on_steam_api_activated(host.event_entries.back().user_data);

        auto throwing_hook = ev.OnClientConnected(
            [](sw::PlayerSlot, sw::SteamID, std::string_view, std::string_view) -> sw::HookResult {
                throw std::runtime_error("expected hook throw");
            });
        CHECK(throwing_hook);
        CHECK(host.event_entries.back().fn.on_client_connected(
            0, 0, nullptr, nullptr, host.event_entries.back().user_data) == SW_HOOK_CONTINUE);

        auto throwing_hook_unknown = ev.OnCommandExecute(sw::HookMode::Pre,
            [](std::span<const char* const>, std::string_view, sw::Command*, sw::HookMode) -> sw::HookResult {
                throw 99;
            });
        CHECK(throwing_hook_unknown);
        CHECK(host.event_entries.back().fn.on_command_execute(
            0, nullptr, nullptr, nullptr, SW_HOOK_MODE_PRE, host.event_entries.back().user_data) == SW_HOOK_CONTINUE);
    }

    // 6. End-to-end dispatch verification for ALL 25 events!
    {
        int seen = 0;
        int ent_a = 0, ent_b = 0, manifest_obj = 0, cmd_obj = 0;
        auto* ent_a_ptr = reinterpret_cast<sw::EntityInstance*>(&ent_a);
        auto* ent_b_ptr = reinterpret_cast<sw::EntityInstance*>(&ent_b);
        auto* manifest_ptr = reinterpret_cast<sw::EntityResourceManifest*>(&manifest_obj);
        auto* cmd_ptr = reinterpret_cast<sw::Command*>(&cmd_obj);

        auto l1 = ev.OnTick([&](bool s, bool f, bool l) { CHECK(s && !f && l); ++seen; });
        CHECK(l1); host.event_entries.back().fn.on_tick(1, 0, 1, host.event_entries.back().user_data);

        auto l2 = ev.OnWorldUpdate([&](bool s) { CHECK(!s); ++seen; });
        CHECK(l2); host.event_entries.back().fn.on_world_update(0, host.event_entries.back().user_data);

        auto l3 = ev.OnStartupServer([&]() { ++seen; });
        CHECK(l3); host.event_entries.back().fn.on_startup_server(host.event_entries.back().user_data);

        auto l4 = ev.OnMapLoad([&](std::string_view m) { CHECK(m == "de_inferno" || m.empty()); ++seen; });
        CHECK(l4);
        host.event_entries.back().fn.on_map_load("de_inferno", host.event_entries.back().user_data);
        host.event_entries.back().fn.on_map_load(nullptr, host.event_entries.back().user_data);

        auto l5 = ev.OnMapUnload([&](std::string_view m) { CHECK(m == "de_dust2"); ++seen; });
        CHECK(l5); host.event_entries.back().fn.on_map_unload("de_dust2", host.event_entries.back().user_data);

        auto l6 = ev.OnSteamAPIActivated([&]() { ++seen; });
        CHECK(l6); host.event_entries.back().fn.on_steam_api_activated(host.event_entries.back().user_data);

        auto l7 = ev.OnPrecacheResource([&](sw::EntityResourceManifest* m) { CHECK(m == manifest_ptr); ++seen; });
        CHECK(l7); host.event_entries.back().fn.on_precache_resource(&manifest_obj, host.event_entries.back().user_data);

        auto l8 = ev.OnClientConnected([&](sw::PlayerSlot p, sw::SteamID s, std::string_view n, std::string_view net) {
            CHECK(sw::detail::to_raw_player_slot(p) == 1 && sw::detail::to_raw_steam_id(s) == 123456789ULL &&
                  n == "Bob" && net == "127.0.0.1");
            ++seen;
            return sw::HookResult::Continue;
        });
        CHECK(l8);
        CHECK(host.event_entries.back().fn.on_client_connected(1, 123456789ULL, "Bob", "127.0.0.1", host.event_entries.back().user_data) == SW_HOOK_CONTINUE);

        auto l9 = ev.OnClientConnectionEstablished([&](sw::PlayerSlot p, sw::SteamID s, bool fake) {
            CHECK(sw::detail::to_raw_player_slot(p) == 2 && sw::detail::to_raw_steam_id(s) == 0ULL && fake);
            ++seen;
        });
        CHECK(l9); host.event_entries.back().fn.on_client_connection_established(2, 0ULL, 1, host.event_entries.back().user_data);

        auto l10 = ev.OnClientPutInServer([&](sw::PlayerSlot p, sw::ClientKind k) {
            CHECK(sw::detail::to_raw_player_slot(p) == 4 && k == sw::ClientKind::Bot);
            ++seen;
        });
        CHECK(l10); host.event_entries.back().fn.on_client_put_in_server(4, SW_CLIENT_BOT, host.event_entries.back().user_data);

        auto l11 = ev.OnClientDisconnected([&](sw::PlayerSlot p, std::int32_t reason) {
            CHECK(sw::detail::to_raw_player_slot(p) == 5 && reason == 39);
            ++seen;
        });
        CHECK(l11); host.event_entries.back().fn.on_client_disconnected(5, 39, host.event_entries.back().user_data);

        auto l12 = ev.OnClientKeyStateChanged([&](sw::PlayerSlot p, sw::KeyKind k, std::uint32_t raw, bool pressed) {
            CHECK(sw::detail::to_raw_player_slot(p) == 6 && k == sw::KeyKind::Space && raw == 1u && pressed);
            ++seen;
        });
        CHECK(l12); host.event_entries.back().fn.on_client_key_state_changed(6, SW_KEY_SPACE, 1u, 1, host.event_entries.back().user_data);

        auto l13 = ev.OnClientVoice([&](sw::PlayerSlot p) { CHECK(sw::detail::to_raw_player_slot(p) == 7); ++seen; });
        CHECK(l13); host.event_entries.back().fn.on_client_voice(7, host.event_entries.back().user_data);

        auto l14 = ev.OnClientSettingsChanged([&](sw::PlayerSlot p) { CHECK(sw::detail::to_raw_player_slot(p) == 8); ++seen; });
        CHECK(l14); host.event_entries.back().fn.on_client_settings_changed(8, host.event_entries.back().user_data);

        auto l15 = ev.OnClientSteamAuthorize([&](sw::PlayerSlot p, sw::SteamID s) {
            CHECK(sw::detail::to_raw_player_slot(p) == 9 && sw::detail::to_raw_steam_id(s) == 76561198000000009ULL);
            ++seen;
        });
        CHECK(l15); host.event_entries.back().fn.on_client_steam_authorize(9, 76561198000000009ULL, host.event_entries.back().user_data);

        auto l16 = ev.OnClientSteamAuthorizeFail([&](sw::PlayerSlot p, sw::SteamID s, sw::AuthSessionResponse r) {
            CHECK(sw::detail::to_raw_player_slot(p) == 10 && sw::detail::to_raw_steam_id(s) == 76561198000000010ULL &&
                  sw::detail::to_raw_auth_session_response(r) == 3);
            ++seen;
        });
        CHECK(l16); host.event_entries.back().fn.on_client_steam_authorize_fail(10, 76561198000000010ULL, 3, host.event_entries.back().user_data);

        auto l17 = ev.OnEntityCreated([&](sw::EntityInstance* e) { CHECK(e == ent_a_ptr); ++seen; });
        CHECK(l17); host.event_entries.back().fn.on_entity_created(&ent_a, host.event_entries.back().user_data);

        auto l18 = ev.OnEntitySpawned([&](sw::EntityInstance* e) { CHECK(e == ent_a_ptr); ++seen; });
        CHECK(l18); host.event_entries.back().fn.on_entity_spawned(&ent_a, host.event_entries.back().user_data);

        auto l19 = ev.OnEntityDeleted([&](sw::EntityInstance* e) { CHECK(e == ent_a_ptr); ++seen; });
        CHECK(l19); host.event_entries.back().fn.on_entity_deleted(&ent_a, host.event_entries.back().user_data);

        auto l20 = ev.OnEntityParentChanged([&](sw::EntityInstance* e, sw::EntityInstance* parent) {
            CHECK(e == ent_a_ptr && (parent == ent_b_ptr || parent == nullptr));
            ++seen;
        });
        CHECK(l20);
        host.event_entries.back().fn.on_entity_parent_changed(&ent_a, &ent_b, host.event_entries.back().user_data);
        host.event_entries.back().fn.on_entity_parent_changed(&ent_a, nullptr, host.event_entries.back().user_data);

        const char* cmd_argv[] = {"say", "hello"};
        auto l21 = ev.OnCommandExecute(sw::HookMode::Pre,
            [&](std::span<const char* const> argv, std::string_view full, sw::Command* c, sw::HookMode m) {
                CHECK(argv.size() == 2 && std::string_view(argv[0]) == "say" && std::string_view(argv[1]) == "hello");
                CHECK(full == "say hello" && c == cmd_ptr && m == sw::HookMode::Pre);
                ++seen;
                return sw::HookResult::Stop;
            });
        CHECK(l21);
        CHECK(host.event_entries.back().fn.on_command_execute(
            2, cmd_argv, "say hello", &cmd_obj, SW_HOOK_MODE_PRE, host.event_entries.back().user_data) == SW_HOOK_STOP);

        auto l22 = ev.OnConVarValueChanged([&](std::string_view n, sw::PlayerSlot p, std::string_view nv, std::string_view ov) {
            CHECK(n == "sv_gravity" && sw::detail::to_raw_player_slot(p) == SW_ALL_PLAYERS && nv == "400" && ov == "800");
            ++seen;
        });
        CHECK(l22); host.event_entries.back().fn.on_convar_value_changed("sv_gravity", -1, "400", "800", host.event_entries.back().user_data);

        auto l23 = ev.OnConVarCreated([&](std::string_view n) { CHECK(n == "sw_test_cvar"); ++seen; });
        CHECK(l23); host.event_entries.back().fn.on_convar_created("sw_test_cvar", host.event_entries.back().user_data);

        auto l24 = ev.OnConCommandCreated([&](std::string_view n) { CHECK(n == "sw_test_cmd"); ++seen; });
        CHECK(l24); host.event_entries.back().fn.on_concommand_created("sw_test_cmd", host.event_entries.back().user_data);

        auto l25 = ev.OnConsoleOutput([&](std::string_view msg) { CHECK(msg == "server ready\n"); ++seen; });
        CHECK(l25); host.event_entries.back().fn.on_console_output("server ready\n", host.event_entries.back().user_data);

        CHECK(seen == 27);
    }

    // 7. Reset error retention, throwing unregister, registration failure cleanup, AddPrecacheResource, Unregister, absent API.
    {
        auto r = ev.OnStartupServer([x = 7]() { (void)x; });
        CHECK(r);
        host.event_unregister_status = SW_E_INVALID_ARG;
        check_error(r->Reset(), SW_E_INVALID_ARG, {"event.unregister"});
        CHECK(static_cast<bool>(*r));
        host.event_unregister_status = SW_OK;
        host.event_throw_unregister = true;
        check_error(r->Reset(), SW_E_FAILED, {"event.unregister", "mock unregister exception"});
        CHECK(static_cast<bool>(*r));
        host.event_throw_unregister = false;
        CHECK(r->Reset());
        CHECK(!*r);
        CHECK(r->Reset()); // Idempotent empty reset.

        sw::EventListener empty_listener;
        CHECK(!empty_listener && empty_listener.Handle() == SW_INVALID_LISTENER);
        CHECK(empty_listener.Reset());
        check_error(empty_listener.Detach(), SW_E_INVALID_OPERATION, {"event.detach", "empty"});

        // Host registration failure & invalid-handle-on-SW_OK must cleanly free capturing state (verified by ASan).
        int cleanup_dtors = 0;
        struct dtor_probe {
            int* c;
            explicit dtor_probe(int* p) : c(p) {}
            dtor_probe(dtor_probe&& o) noexcept : c(std::exchange(o.c, nullptr)) {}
            dtor_probe(const dtor_probe&) = delete;
            ~dtor_probe() { if (c) ++(*c); }
        };
        host.event_register_status = SW_E_FAILED;
        check_error(ev.OnStartupServer([p = dtor_probe(&cleanup_dtors)]() { (void)p; }),
            SW_E_FAILED, {"event.on_startup_server"});
        CHECK(cleanup_dtors == 1);
        host.event_register_status = SW_OK;

        host.event_return_invalid_handle = true;
        check_error(ev.OnStartupServer([p = dtor_probe(&cleanup_dtors)]() { (void)p; }),
            SW_E_FAILED, {"event.on_startup_server", "invalid listener handle"});
        CHECK(cleanup_dtors == 2);
        host.event_return_invalid_handle = false;

        // AddPrecacheResource & Unregister
        int manifest_storage = 0;
        auto* manifest = reinterpret_cast<sw::EntityResourceManifest*>(&manifest_storage);
        CHECK(ev.AddPrecacheResource(manifest, std::string_view("models/a.vmdl-tail", 13)));
        CHECK(host.precache_calls == 1 && host.last_precache_manifest == &manifest_storage &&
              host.last_precache_path == "models/a.vmdl");
        check_error(ev.AddPrecacheResource(nullptr, "models/a.vmdl"), SW_E_INVALID_ARG, {"resource_manifest is null"});
        check_error(ev.AddPrecacheResource(manifest, ""), SW_E_INVALID_ARG, {"must not be empty"});
        check_error(ev.AddPrecacheResource(manifest, std::string_view("a\0b", 3)), SW_E_INVALID_ARG, {"embedded NUL"});
        host.precache_status = SW_E_FAILED;
        check_error(ev.AddPrecacheResource(manifest, "models/b.vmdl"), SW_E_FAILED, {"gamedata offset"});
        host.precache_status = SW_OK;

        check_error(ev.Unregister(SW_INVALID_LISTENER), SW_E_INVALID_ARG, {"SW_INVALID_LISTENER"});
        check_error(ev.Unregister(999999u), SW_E_INVALID_ARG, {"event.unregister"});

        sw_event absent_event{};
        for (const auto* api : {static_cast<const sw_event*>(nullptr), static_cast<const sw_event*>(&absent_event)}) {
            sw::Event absent(api);
            check_error(absent.OnTick([](bool, bool, bool) {}), SW_E_FAILED, {"event.on_tick", "unavailable"});
            check_error(absent.OnCommandExecute(sw::HookMode::Pre,
                [](std::span<const char* const>, std::string_view, sw::Command*, sw::HookMode) {}),
                SW_E_FAILED, {"event.on_command_execute", "unavailable"});
            check_error(absent.AddPrecacheResource(manifest, "a"), SW_E_FAILED, {"unavailable"});
            check_error(absent.Unregister(1), SW_E_FAILED, {"unavailable"});
        }
    }
}

void entity_contracts()
{
    host host;
    sw::Entity entity(&host.entity);

    auto* ent0 = static_cast<sw::EntityInstance*>(host.entities[0].ptr);
    auto* ent1 = static_cast<sw::EntityInstance*>(host.entities[1].ptr); // unnamed ""
    auto* ent4 = static_cast<sw::EntityInstance*>(host.entities[4].ptr); // non-networked idx 16384
    int untracked_obj = 0;
    auto* untracked = reinterpret_cast<sw::EntityInstance*>(&untracked_obj);
    const sw::EntityHandle h0 = sw::detail::from_raw_entity_handle(host.entities[0].handle);
    const sw::EntityHandle h4 = sw::detail::from_raw_entity_handle(host.entities[4].handle);

    // 1. All 12 Tier-1 direct-return noexcept methods.
    CHECK(entity.IsValid(ent0));
    CHECK(!entity.IsValid(untracked));
    CHECK(!entity.IsValid(nullptr));
    CHECK(entity.IsHandleValid(h0));
    CHECK(!entity.IsHandleValid(sw::InvalidEntityHandle));

    CHECK(entity.GetByHandle(h0) == ent0);
    CHECK(entity.GetByHandle<custom_entity_tag>(h0) == &host.entity_pool[0]);
    CHECK(entity.GetByHandle(sw::InvalidEntityHandle) == nullptr);

    CHECK(entity.GetByIndex(10) == ent0);
    CHECK(entity.GetByIndex<custom_entity_tag>(10) == &host.entity_pool[0]);
    CHECK(entity.GetByIndex(999) == nullptr);

    CHECK(sw::detail::to_raw_entity_handle(entity.GetHandle(ent0)) == host.entities[0].handle);
    CHECK(sw::detail::to_raw_entity_handle(entity.GetHandle(untracked)) == SW_INVALID_ENTITY_HANDLE);

    const std::uint32_t packed0 = entity.HandleToPacked(h0);
    CHECK(packed0 != sw::InvalidPackedEntityHandle);
    CHECK(sw::detail::to_raw_entity_handle(entity.HandleFromPacked(packed0)) == host.entities[0].handle);
    CHECK(entity.HandleToPacked(h4) == sw::InvalidPackedEntityHandle); // non-networked index >= 16384
    CHECK(entity.HandleToPacked(sw::InvalidEntityHandle) == sw::InvalidPackedEntityHandle);
    CHECK(sw::detail::to_raw_entity_handle(entity.HandleFromPacked(sw::InvalidPackedEntityHandle)) == SW_INVALID_ENTITY_HANDLE);

    CHECK(entity.GetEntitySystem() == reinterpret_cast<sw::GameEntitySystem*>(&host.fake_entity_system_storage));
    CHECK(entity.GetGameRules() == &host.game_rules_storage);
    CHECK(entity.GetGameRules<fake_game_rules>() == &host.game_rules_storage);
    host.game_rules_active = false;
    CHECK(entity.GetGameRules() == nullptr);
    host.game_rules_active = true;

    CHECK(entity.GetIndex(ent0) == 10u);
    CHECK(entity.GetIndex(untracked) == sw::InvalidEntityIndex);

    // GetDesignerName / GetName: distinguish std::nullopt (invalid) vs "" (valid unnamed)!
    auto des0 = entity.GetDesignerName(ent0);
    CHECK(des0.has_value() && *des0 == "weapon_ak47");
    CHECK(!entity.GetDesignerName(untracked).has_value());
    CHECK(!entity.GetDesignerName(nullptr).has_value());

    auto name0 = entity.GetName(ent0);
    CHECK(name0.has_value() && *name0 == "ak_main");
    auto name1 = entity.GetName(ent1);
    CHECK(name1.has_value() && name1->empty()); // Valid entity with empty targetname!
    CHECK(!entity.GetName(untracked).has_value());

    // Null & zeroed sw_entity safety for all 12 Tier-1 methods.
    sw_entity absent_entity{};
    for (const auto* api : {static_cast<const sw_entity*>(nullptr), static_cast<const sw_entity*>(&absent_entity)}) {
        sw::Entity absent(api);
        CHECK(!absent.IsValid(ent0));
        CHECK(!absent.IsHandleValid(h0));
        CHECK(absent.GetByHandle(h0) == nullptr);
        CHECK(absent.GetByIndex(10) == nullptr);
        CHECK(sw::detail::to_raw_entity_handle(absent.GetHandle(ent0)) == SW_INVALID_ENTITY_HANDLE);
        CHECK(sw::detail::to_raw_entity_handle(absent.HandleFromPacked(packed0)) == SW_INVALID_ENTITY_HANDLE);
        CHECK(absent.HandleToPacked(h0) == sw::InvalidPackedEntityHandle);
        CHECK(absent.GetEntitySystem() == nullptr);
        CHECK(absent.GetGameRules() == nullptr);
        CHECK(absent.GetIndex(ent0) == sw::InvalidEntityIndex);
        CHECK(!absent.GetDesignerName(ent0).has_value());
        CHECK(!absent.GetName(ent0).has_value());
    }

    // 2. EntityIter<T> & EntityHandleIter: empty/"*" zero-alloc nullptr, move stability, NextBatch, range-for, Reset.
    {
        auto all = entity.Iter();
        CHECK(all && *all && host.last_iter_pattern_was_null);
        std::vector<sw::EntityInstance*> collected;
        for (auto* e : *all)
            collected.push_back(e);
        CHECK(collected.size() == 5);

        auto star = entity.Iter("*");
        CHECK(star && host.last_iter_pattern_was_null);

        // Move-stability test with SSO-sized pattern!
        std::string tmp_pattern = "weapon_*";
        auto it_res = entity.Iter<custom_entity_tag>(tmp_pattern);
        CHECK(it_res && *it_res && !host.last_iter_pattern_was_null);
        // Clobber & destroy source string contents to prove iterator owns its own move-stable buffer.
        tmp_pattern.assign("XXXXXXXX");
        tmp_pattern.clear();
        tmp_pattern.shrink_to_fit();

        sw::EntityIter<custom_entity_tag> moved_ctor(std::move(*it_res));
        CHECK(!*it_res && moved_ctor);
        CHECK(it_res->Next() == nullptr); // Moved-from returns nullptr.

        sw::EntityIter<custom_entity_tag> moved_assign;
        moved_assign = std::move(moved_ctor);
        CHECK(!moved_ctor && moved_assign);

        // Single step + NextBatch(small span) + Reset + range-for!
        custom_entity_tag* first = moved_assign.Next();
        CHECK(first == &host.entity_pool[0]);
        std::array<custom_entity_tag*, 2> batch{};
        CHECK(moved_assign.NextBatch(batch) == 2u);
        CHECK(batch[0] == &host.entity_pool[1] && batch[1] == &host.entity_pool[3]);
        CHECK(moved_assign.Next() == nullptr);
        CHECK(moved_assign.NextBatch(std::span<custom_entity_tag*>{}) == 0u);

        CHECK(moved_assign.Reset());
        std::vector<int> markers;
        for (auto* ent : moved_assign)
            markers.push_back(ent->marker);
        CHECK((markers == std::vector<int>{10, 11, 13}));

        // EntityHandleIter move-stability + NextBatch + Reset + range-for.
        std::string hpat = "weapon_*";
        auto hit = entity.IterHandles(hpat);
        CHECK(hit && *hit);
        hpat.assign("ZZZZZZZZ");
        sw::EntityHandleIter hmoved(std::move(*hit));
        CHECK(!*hit && hmoved);
        CHECK(sw::detail::to_raw_entity_handle(hit->Next()) == SW_INVALID_ENTITY_HANDLE);

        std::array<sw::EntityHandle, 2> hbatch{};
        CHECK(hmoved.NextBatch(hbatch) == 2u);
        CHECK(sw::detail::to_raw_entity_handle(hbatch[0]) == host.entities[0].handle);
        CHECK(sw::detail::to_raw_entity_handle(hbatch[1]) == host.entities[1].handle);
        CHECK(sw::detail::to_raw_entity_handle(hmoved.Next()) == host.entities[3].handle);
        CHECK(sw::detail::to_raw_entity_handle(hmoved.Next()) == SW_INVALID_ENTITY_HANDLE);

        CHECK(hmoved.Reset());
        std::vector<sw_entity_handle> raw_handles;
        for (auto h : hmoved)
            raw_handles.push_back(sw::detail::to_raw_entity_handle(h));
        CHECK((raw_handles == std::vector<sw_entity_handle>{
            host.entities[0].handle, host.entities[1].handle, host.entities[3].handle}));

        // Empty / moved-from iterator behavior & error paths.
        sw::EntityIter<> empty_iter;
        CHECK(!empty_iter && empty_iter.Next() == nullptr);
        check_error(empty_iter.Reset(), SW_E_FAILED, {"entity.iter_reset", "unavailable"});
        int empty_loop_count = 0;
        for (auto* e : empty_iter) { (void)e; ++empty_loop_count; }
        CHECK(empty_loop_count == 0);

        sw::EntityHandleIter empty_hiter;
        CHECK(!empty_hiter && sw::detail::to_raw_entity_handle(empty_hiter.Next()) == SW_INVALID_ENTITY_HANDLE);
        check_error(empty_hiter.Reset(), SW_E_FAILED, {"entity.iter_reset", "unavailable"});

        check_error(entity.Iter(std::string_view("a\0b", 3)), SW_E_INVALID_ARG, {"embedded NUL"});
        check_error(entity.IterHandles(std::string_view("a\0b", 3)), SW_E_INVALID_ARG, {"embedded NUL"});

        host.entity_system_active = false;
        check_error(entity.Iter(), SW_E_INVALID_OPERATION, {"entity.iter"});
        check_error(entity.IterHandles(), SW_E_INVALID_OPERATION, {"entity.iter_handles"});
        check_error(moved_assign.Reset(), SW_E_INVALID_OPERATION, {"entity.iter_reset"});
        host.entity_system_active = true;
    }

    // 3. ForEach & ForEachHandle: 1-arg, 2-arg, multi-batch (BatchSize=2), long pattern >= 128, bool early stop, void full walk.
    {
        std::vector<int> seen_all;
        host.iter_next_batch_calls = 0;
        auto fe_all = entity.ForEach<custom_entity_tag, 2>([&](custom_entity_tag* e) {
            seen_all.push_back(e->marker);
        });
        CHECK(fe_all);
        CHECK(host.last_iter_pattern_was_null);
        CHECK((seen_all == std::vector<int>{10, 11, 12, 13, 16384}));
        CHECK(host.iter_next_batch_calls >= 3); // 5 items with batch size 2 -> at least 3 batch calls!

        // Early stop returning bool false after 2 items.
        std::vector<int> early;
        auto fe_early = entity.ForEach<custom_entity_tag, 2>("weapon_*", [&](custom_entity_tag* e) -> bool {
            early.push_back(e->marker);
            return early.size() < 2;
        });
        CHECK(fe_early);
        CHECK((early == std::vector<int>{10, 11}));

        // Long pattern >= 128 chars exercising heap fallback.
        const std::string long_pat(160, 'x');
        int long_hits = 0;
        CHECK(entity.ForEach(long_pat, [&](sw::EntityInstance*) { ++long_hits; }));
        CHECK(long_hits == 0 && host.last_iter_pattern_seen == long_pat);

        // ForEachHandle: 1-arg full walk + 2-arg early stop + long pattern.
        std::vector<sw_entity_handle> all_h;
        host.iter_next_handle_batch_calls = 0;
        CHECK(entity.ForEachHandle<2>([&](sw::EntityHandle h) {
            all_h.push_back(sw::detail::to_raw_entity_handle(h));
        }));
        CHECK(all_h.size() == 5 && host.iter_next_handle_batch_calls >= 3);

        std::vector<sw_entity_handle> early_h;
        CHECK(entity.ForEachHandle<2>("weapon_*", [&](sw::EntityHandle h) -> bool {
            early_h.push_back(sw::detail::to_raw_entity_handle(h));
            return early_h.size() < 2;
        }));
        CHECK(early_h.size() == 2);

        CHECK(entity.ForEachHandle(long_pat, [&](sw::EntityHandle) { ++long_hits; }));
        CHECK(long_hits == 0 && host.last_iter_pattern_seen == long_pat);

        check_error(entity.ForEach(std::string_view("a\0b", 3), [](sw::EntityInstance*) {}),
            SW_E_INVALID_ARG, {"entity.for_each", "embedded NUL"});
        check_error(entity.ForEachHandle(std::string_view("a\0b", 3), [](sw::EntityHandle) {}),
            SW_E_INVALID_ARG, {"entity.for_each_handle", "embedded NUL"});
    }

    // 4. Tier-2 lifecycle & transmit filtering: CreateByName, Spawn, Despawn, SetTransmitState, SetTransmitStateForAll, IsTransmitting.
    {
        auto created = entity.CreateByName<custom_entity_tag>("weapon_deagle", 55);
        CHECK(created && *created != nullptr);
        auto* created_inst = reinterpret_cast<sw::EntityInstance*>(*created);
        CHECK(entity.GetIndex(created_inst) == 55u);
        CHECK(entity.GetDesignerName(created_inst) == std::optional<std::string_view>("weapon_deagle"));

        int kv_storage = 0;
        auto* kv = reinterpret_cast<sw::EntityKeyValues*>(&kv_storage);
        CHECK(entity.Spawn(created_inst, kv));
        CHECK(host.entities.back().spawned && host.entities.back().last_kv == &kv_storage);

        const sw::PlayerSlot p0 = sw::detail::from_raw_player_slot(0);
        const sw::PlayerSlot p1 = sw::detail::from_raw_player_slot(1);
        const sw::PlayerSlot bad_slot = sw::detail::from_raw_player_slot(99);

        auto t_init = entity.IsTransmitting(created_inst, p0);
        CHECK(t_init && *t_init);
        CHECK(entity.SetTransmitState(created_inst, p0, false));
        auto t_blocked = entity.IsTransmitting(created_inst, p0);
        CHECK(t_blocked && !*t_blocked);
        auto t_other = entity.IsTransmitting(created_inst, p1);
        CHECK(t_other && *t_other);

        CHECK(entity.SetTransmitStateForAll(created_inst, false));
        CHECK(!*entity.IsTransmitting(created_inst, p1));
        CHECK(entity.SetTransmitState(created_inst, sw::AllPlayers, true));
        CHECK(*entity.IsTransmitting(created_inst, p0) && *entity.IsTransmitting(created_inst, p1));

        // Non-networked entity -> SW_E_INVALID_OPERATION.
        check_error(entity.SetTransmitState(ent4, p0, false), SW_E_INVALID_OPERATION, {"set_transmit_state"});
        check_error(entity.SetTransmitStateForAll(ent4, false), SW_E_INVALID_OPERATION, {"set_transmit_state"});
        check_error(entity.IsTransmitting(ent4, p0), SW_E_INVALID_OPERATION, {"is_transmitting"});

        // Invalid slot / null entity.
        check_error(entity.SetTransmitState(created_inst, bad_slot, false), SW_E_INVALID_ARG, {"set_transmit_state"});
        check_error(entity.IsTransmitting(created_inst, bad_slot), SW_E_INVALID_ARG, {"is_transmitting"});
        check_error(entity.SetTransmitState(nullptr, p0, false), SW_E_INVALID_ARG, {"entity is null"});
        check_error(entity.SetTransmitStateForAll(nullptr, false), SW_E_INVALID_ARG, {"entity is null"});
        check_error(entity.IsTransmitting(nullptr, p0), SW_E_INVALID_ARG, {"entity is null"});

        // Despawn invalidates entity immediately, while metadata remains readable while tracked.
        CHECK(entity.Despawn(created_inst));
        CHECK(!entity.IsValid(created_inst));
        check_error(entity.Despawn(created_inst), SW_E_INVALID_ARG, {"entity.despawn"});
        check_error(entity.Despawn(nullptr), SW_E_INVALID_ARG, {"entity is null"});
        check_error(entity.Spawn(nullptr), SW_E_INVALID_ARG, {"entity is null"});

        // CreateByName validation & error paths.
        check_error(entity.CreateByName(""), SW_E_INVALID_ARG, {"must not be empty"});
        check_error(entity.CreateByName(std::string_view("a\0b", 3)), SW_E_INVALID_ARG, {"embedded NUL"});
        check_error(entity.CreateByName("weapon_ak47", -2), SW_E_INVALID_ARG, {"forced_index"});
        host.create_status = SW_E_FAILED;
        check_error(entity.CreateByName("weapon_unknown"), SW_E_FAILED, {"entity.create_by_name", "weapon_unknown"});
        host.create_status = SW_OK;
        host.create_return_null = true;
        check_error(entity.CreateByName("weapon_broken"), SW_E_FAILED, {"null entity pointer"});
        host.create_return_null = false;

        // Absent/zeroed sw_entity error reporting for Tier-2 methods.
        for (const auto* api : {static_cast<const sw_entity*>(nullptr), static_cast<const sw_entity*>(&absent_entity)}) {
            sw::Entity absent(api);
            check_error(absent.Iter(), SW_E_FAILED, {"entity.iter", "unavailable"});
            check_error(absent.IterHandles(), SW_E_FAILED, {"entity.iter_handles", "unavailable"});
            check_error(absent.ForEach([](sw::EntityInstance*) {}), SW_E_FAILED, {"entity.for_each", "unavailable"});
            check_error(absent.ForEachHandle([](sw::EntityHandle) {}), SW_E_FAILED, {"entity.for_each_handle", "unavailable"});
            check_error(absent.CreateByName("weapon_ak47"), SW_E_FAILED, {"entity.create_by_name", "unavailable"});
            check_error(absent.Spawn(ent0), SW_E_FAILED, {"entity.spawn", "unavailable"});
            check_error(absent.Despawn(ent0), SW_E_FAILED, {"entity.despawn", "unavailable"});
            check_error(absent.SetTransmitState(ent0, p0, true), SW_E_FAILED, {"entity.set_transmit_state", "unavailable"});
            check_error(absent.SetTransmitStateForAll(ent0, true), SW_E_FAILED, {"entity.set_transmit_state", "unavailable"});
            check_error(absent.IsTransmitting(ent0, p0), SW_E_FAILED, {"entity.is_transmitting", "unavailable"});
        }
    }
}

} // namespace

// Core & existing type trait assertions
static_assert(std::is_same_v<sw::Result<void>::error_type, sw::Error>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Error&>().code()), sw_status>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Error&>().msg()), const std::string&>);
static_assert(noexcept(std::declval<const sw::Error&>().code()));
static_assert(noexcept(std::declval<const sw::Error&>().msg()));
static_assert(std::is_same_v<decltype(std::declval<sw::Memory>().Alloc(1)), sw::Result<void*>>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Core&>().Memory()), const sw::Memory&>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Core&>().Schema()), const sw::Schema&>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Core&>().Shared()), const sw::Shared&>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Core&>().Event()), const sw::Event&>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Core&>().Entity()), const sw::Entity&>);
static_assert(std::is_same_v<decltype(std::declval<const sw::Core&>().Misc()), const sw::Misc&>);
static_assert(std::is_same_v<decltype(&sw::Extension::OnLoad), sw::Result<void> (sw::Extension::*)(sw::Core)>);
static_assert(std::is_nothrow_default_constructible_v<sw::Core>);
static_assert(std::is_nothrow_copy_constructible_v<sw::Core>);
static_assert(std::is_nothrow_copy_assignable_v<sw::Core>);
static_assert(!std::is_copy_constructible_v<simple_extension>);
static_assert(!std::is_copy_assignable_v<simple_extension>);
static_assert(!std::is_move_constructible_v<simple_extension>);
static_assert(!std::is_move_assignable_v<simple_extension>);
static_assert(!std::is_copy_constructible_v<sw::AddressHook<function>>);
static_assert(!std::is_same_v<sw::AddressHook<function>, sw::VTableHook<function>>);

// Event & EventListener traits and exact C ABI enum value assertions
static_assert(std::is_nothrow_default_constructible_v<sw::Event>);
static_assert(std::is_nothrow_copy_constructible_v<sw::Event>);
static_assert(std::is_nothrow_copy_assignable_v<sw::Event>);
static_assert(std::is_nothrow_default_constructible_v<sw::EventListener>);
static_assert(std::is_nothrow_move_constructible_v<sw::EventListener>);
static_assert(std::is_nothrow_move_assignable_v<sw::EventListener>);
static_assert(!std::is_copy_constructible_v<sw::EventListener>);
static_assert(!std::is_copy_assignable_v<sw::EventListener>);

static_assert(std::is_same_v<std::underlying_type_t<sw::HookResult>, sw_hook_result>);
static_assert(static_cast<sw_hook_result>(sw::HookResult::Continue) == SW_HOOK_CONTINUE);
static_assert(static_cast<sw_hook_result>(sw::HookResult::Stop) == SW_HOOK_STOP);
static_assert(static_cast<sw_hook_result>(sw::HookResult::Handled) == SW_HOOK_HANDLED);
static_assert(static_cast<sw_hook_result>(sw::HookResult::CancelOriginal) == SW_HOOK_CANCEL_ORIGINAL);

static_assert(std::is_same_v<std::underlying_type_t<sw::HookMode>, sw_hook_mode>);
static_assert(static_cast<sw_hook_mode>(sw::HookMode::Pre) == SW_HOOK_MODE_PRE);
static_assert(static_cast<sw_hook_mode>(sw::HookMode::Post) == SW_HOOK_MODE_POST);

static_assert(std::is_same_v<std::underlying_type_t<sw::ClientKind>, sw_client_kind>);
static_assert(static_cast<sw_client_kind>(sw::ClientKind::Player) == SW_CLIENT_PLAYER);
static_assert(static_cast<sw_client_kind>(sw::ClientKind::Bot) == SW_CLIENT_BOT);
static_assert(static_cast<sw_client_kind>(sw::ClientKind::HLTV) == SW_CLIENT_HLTV);

static_assert(std::is_same_v<std::underlying_type_t<sw::KeyKind>, sw_key_kind>);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Unknown) == SW_KEY_UNKNOWN);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Mouse1) == SW_KEY_MOUSE1);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Mouse2) == SW_KEY_MOUSE2);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Space) == SW_KEY_SPACE);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Ctrl) == SW_KEY_CTRL);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::W) == SW_KEY_W);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::A) == SW_KEY_A);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::S) == SW_KEY_S);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::D) == SW_KEY_D);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::E) == SW_KEY_E);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Esc) == SW_KEY_ESC);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::R) == SW_KEY_R);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Alt) == SW_KEY_ALT);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Shift) == SW_KEY_SHIFT);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Weapon1) == SW_KEY_WEAPON1);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Weapon2) == SW_KEY_WEAPON2);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Grenade1) == SW_KEY_GRENADE1);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Grenade2) == SW_KEY_GRENADE2);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::Tab) == SW_KEY_TAB);
static_assert(static_cast<sw_key_kind>(sw::KeyKind::F) == SW_KEY_F);

// Entity & iterator traits and C++23 ranges compliance
static_assert(std::is_nothrow_default_constructible_v<sw::Entity>);
static_assert(std::is_nothrow_copy_constructible_v<sw::Entity>);
static_assert(std::is_nothrow_copy_assignable_v<sw::Entity>);
static_assert(std::is_nothrow_default_constructible_v<sw::EntityIter<>>);
static_assert(std::is_nothrow_move_constructible_v<sw::EntityIter<>>);
static_assert(std::is_nothrow_move_assignable_v<sw::EntityIter<>>);
static_assert(!std::is_copy_constructible_v<sw::EntityIter<>>);
static_assert(!std::is_copy_assignable_v<sw::EntityIter<>>);
static_assert(std::is_nothrow_default_constructible_v<sw::EntityHandleIter>);
static_assert(std::is_nothrow_move_constructible_v<sw::EntityHandleIter>);
static_assert(std::is_nothrow_move_assignable_v<sw::EntityHandleIter>);
static_assert(!std::is_copy_constructible_v<sw::EntityHandleIter>);
static_assert(!std::is_copy_assignable_v<sw::EntityHandleIter>);
static_assert(std::input_iterator<sw::EntityIter<>::Iterator>);
static_assert(std::input_iterator<sw::EntityIter<custom_entity_tag>::Iterator>);
static_assert(std::input_iterator<sw::EntityHandleIter::Iterator>);
static_assert(std::ranges::input_range<sw::EntityIter<>>);
static_assert(std::ranges::input_range<sw::EntityIter<custom_entity_tag>>);
static_assert(std::ranges::input_range<sw::EntityHandleIter>);

// SW_USE_AM_S2SDK type-alias verification
#if SW_USE_AM_S2SDK
static_assert(std::is_same_v<sw::EntityInstance, ::CEntityInstance>);
static_assert(std::is_same_v<sw::EntityKeyValues, ::CEntityKeyValues>);
static_assert(std::is_same_v<sw::GameEntitySystem, ::CGameEntitySystem>);
static_assert(std::is_same_v<sw::EntityResourceManifest, ::IEntityResourceManifest>);
static_assert(std::is_same_v<sw::Command, ::CCommand>);
static_assert(std::is_same_v<sw::EntityHandle, ::CEntityHandle>);
static_assert(std::is_same_v<sw::PlayerSlot, ::CPlayerSlot>);
static_assert(std::is_same_v<sw::SteamID, ::CSteamID>);
static_assert(std::is_same_v<sw::AuthSessionResponse, ::EAuthSessionResponse>);
#else
static_assert(std::is_same_v<sw::EntityInstance, void>);
static_assert(std::is_same_v<sw::EntityKeyValues, void>);
static_assert(std::is_same_v<sw::GameEntitySystem, void>);
static_assert(std::is_same_v<sw::EntityResourceManifest, void>);
static_assert(std::is_same_v<sw::Command, void>);
static_assert(std::is_same_v<sw::EntityHandle, sw_entity_handle>);
static_assert(std::is_same_v<sw::PlayerSlot, std::int32_t>);
static_assert(std::is_same_v<sw::SteamID, std::uint64_t>);
static_assert(std::is_same_v<sw::AuthSessionResponse, std::int32_t>);
static_assert(sw::InvalidEntityHandle == SW_INVALID_ENTITY_HANDLE);
static_assert(sw::AllPlayers == SW_ALL_PLAYERS);
#endif
static_assert(sw::InvalidEntityIndex == SW_INVALID_ENTITY_INDEX);
static_assert(sw::InvalidPackedEntityHandle == SW_INVALID_PACKED_ENTITY_HANDLE);

int main()
{
    resource_contracts();
    lookup_contracts();
    result_contracts();
    error_contracts();
    lifecycle_contracts();
    core_v2_contracts();
    types_and_s2sdk_contracts();
    event_contracts();
    entity_contracts();
    std::puts("SDK ownership, lookup, lifecycle, core v2, event, entity and type contracts passed.");
}
