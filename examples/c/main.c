#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <swiftlys2/sw_extension.h>

struct extension_state {
    const sw_memory* memory;
    const sw_event* event;
    const sw_entity* entity;
    void* allocation;
    sw_event_listener map_load_listener;
    sw_event_listener entity_spawned_listener;
    sw_event_listener client_connected_listener;
};

static struct extension_state state;

static void on_map_load(const char* map_name, void* user_data)
{
    struct extension_state* extension = (struct extension_state*)user_data;
    sw_entity_iter iter;
    uint32_t weapon_count = 0;

    if (extension->entity->iter_init(extension->entity, &iter, "weapon_*") == SW_OK) {
        for (;;) {
            void* entity = extension->entity->iter_next(extension->entity, &iter);
            if (!entity)
                break;
            ++weapon_count;
        }
    }

    printf("Map loaded: %s (%" PRIu32 " weapon entities)\n",
        map_name ? map_name : "", weapon_count);
}

static void on_entity_spawned(void* entity, void* user_data)
{
    struct extension_state* extension = (struct extension_state*)user_data;
    const sw_entity* entities = extension->entity;
    sw_entity_handle handle;
    const char* designer_name;

    if (!entities->is_valid(entities, entity))
        return;

    handle = entities->get_handle(entities, entity);
    designer_name = entities->get_designer_name(entities, entity);
    printf("Entity spawned: %s (handle=0x%08" PRIX32 ")\n",
        designer_name ? designer_name : "", handle);
}

static sw_hook_result on_client_connected(
    int32_t player_id,
    uint64_t steam_id,
    const char* name,
    const char* network_id,
    void* user_data)
{
    (void)network_id;
    (void)user_data;
    printf("Client connecting: slot=%" PRId32 " steam_id=%" PRIu64 " name=%s\n",
        player_id, steam_id, name ? name : "");
    return SW_HOOK_CONTINUE;
}

static void on_unload(void* user_data)
{
    struct extension_state* extension = (struct extension_state*)user_data;
    if (extension->event) {
        if (extension->client_connected_listener != SW_INVALID_LISTENER) {
            extension->event->unregister(extension->event, extension->client_connected_listener);
            extension->client_connected_listener = SW_INVALID_LISTENER;
        }
        if (extension->entity_spawned_listener != SW_INVALID_LISTENER) {
            extension->event->unregister(extension->event, extension->entity_spawned_listener);
            extension->entity_spawned_listener = SW_INVALID_LISTENER;
        }
        if (extension->map_load_listener != SW_INVALID_LISTENER) {
            extension->event->unregister(extension->event, extension->map_load_listener);
            extension->map_load_listener = SW_INVALID_LISTENER;
        }
    }
    if (extension->memory && extension->allocation) {
        extension->memory->free(extension->memory, extension->allocation);
        extension->allocation = NULL;
    }
}

SW_API sw_status sw_extension_init(const sw_init_context* ctx)
{
    sw_core* core = NULL;
    sw_status status;

    if (!ctx || !ctx->core)
        return SW_E_INVALID_ARG;

    status = ctx->core(ctx, SW_IFACE_CORE, &core);
    if (status != SW_OK)
        return status;
    if (!core || !core->init || !core->query_interface)
        return SW_E_FAILED;

    memset(&state, 0, sizeof(state));

    status = core->query_interface(core, SW_IFACE_MEMORY, &state.memory);
    if (status != SW_OK)
        return status;
    status = core->query_interface(core, SW_IFACE_EVENT, &state.event);
    if (status != SW_OK)
        return status;
    status = core->query_interface(core, SW_IFACE_ENTITY, &state.entity);
    if (status != SW_OK)
        return status;
    if (!state.memory || !state.event || !state.entity)
        return SW_E_FAILED;

    status = core->init->set_unload_callback(core->init, on_unload, &state);
    if (status != SW_OK)
        return status;
    status = core->init->set_info(core->init, "C example", "1.0.0", NULL, NULL);
    if (status != SW_OK)
        return status;

    status = state.event->on_map_load(
        state.event, on_map_load, &state, &state.map_load_listener);
    if (status != SW_OK)
        return status;
    status = state.event->on_entity_spawned(
        state.event, on_entity_spawned, &state, &state.entity_spawned_listener);
    if (status != SW_OK)
        return status;
    status = state.event->on_client_connected(
        state.event, on_client_connected, &state, &state.client_connected_listener);
    if (status != SW_OK)
        return status;

    return SW_OK;
}
