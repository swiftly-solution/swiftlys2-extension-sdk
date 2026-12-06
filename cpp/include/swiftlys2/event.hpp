#pragma once

#include "result.hpp"
#include "types.hpp"

#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace sw {

class Event;

/**
 * @brief Result returned by an interceptable event or hook callback.
 * @see sw_hook_result
 */
enum class HookResult : sw_hook_result {
    /** @brief Continue invoking remaining listeners and execute the original action. */
    Continue = SW_HOOK_CONTINUE,
    /** @brief Stop invoking remaining listeners and cancel the original action. */
    Stop = SW_HOOK_STOP,
    /** @brief Stop invoking remaining listeners, but allow the original action to proceed. */
    Handled = SW_HOOK_HANDLED,
    /** @brief Continue invoking remaining listeners, then cancel the original action. */
    CancelOriginal = SW_HOOK_CANCEL_ORIGINAL,
};

/**
 * @brief Execution phase for pre/post event hooks.
 * @see sw_hook_mode
 */
enum class HookMode : sw_hook_mode {
    /** @brief Invoke before the underlying engine action executes. */
    Pre = SW_HOOK_MODE_PRE,
    /** @brief Invoke after the underlying engine action has executed. */
    Post = SW_HOOK_MODE_POST,
};

/**
 * @brief Kind of client entering the server.
 * @see sw_client_kind
 */
enum class ClientKind : sw_client_kind {
    /** @brief Regular human player. */
    Player = SW_CLIENT_PLAYER,
    /** @brief Fake client or bot. */
    Bot = SW_CLIENT_BOT,
    /** @brief HLTV / SourceTV spectator client. */
    HLTV = SW_CLIENT_HLTV,
};

/**
 * @brief Abstracted player input key identifier insulated from engine button bit shifts.
 * @see sw_key_kind
 */
enum class KeyKind : sw_key_kind {
    /** @brief Unmapped engine button bit; inspect raw_button for the exact bit index. */
    Unknown = SW_KEY_UNKNOWN,
    Mouse1 = SW_KEY_MOUSE1,
    Mouse2 = SW_KEY_MOUSE2,
    Space = SW_KEY_SPACE,
    Ctrl = SW_KEY_CTRL,
    W = SW_KEY_W,
    A = SW_KEY_A,
    S = SW_KEY_S,
    D = SW_KEY_D,
    E = SW_KEY_E,
    Esc = SW_KEY_ESC,
    R = SW_KEY_R,
    Alt = SW_KEY_ALT,
    Shift = SW_KEY_SHIFT,
    Weapon1 = SW_KEY_WEAPON1,
    Weapon2 = SW_KEY_WEAPON2,
    Grenade1 = SW_KEY_GRENADE1,
    Grenade2 = SW_KEY_GRENADE2,
    Tab = SW_KEY_TAB,
    F = SW_KEY_F,
};

namespace detail {

[[nodiscard]] inline std::string_view to_string_view(const char* text) noexcept
{
    return text ? std::string_view{text} : std::string_view{};
}

[[nodiscard]] inline std::span<const char* const> to_argv_span(
    std::int32_t argc, const char* const* argv) noexcept
{
    if (argc <= 0 || !argv)
        return {};
    return {argv, static_cast<std::size_t>(argc)};
}

struct event_state_base {
    void (*destroy)(event_state_base*) noexcept = nullptr;
    std::atomic<bool> destroy_pending{false};
    std::atomic<std::uint32_t> refs{1};

    void release() noexcept
    {
        destroy_pending.store(true, std::memory_order_release);
        if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            destroy(this);
    }
};

struct event_call_guard {
    event_state_base* state;

    explicit event_call_guard(event_state_base* s) noexcept : state(s)
    {
        state->refs.fetch_add(1, std::memory_order_relaxed);
    }

    ~event_call_guard() noexcept
    {
        if (state->refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            state->destroy(state);
    }

    event_call_guard(const event_call_guard&) = delete;
    event_call_guard& operator=(const event_call_guard&) = delete;
};

template<class F>
struct event_state final : event_state_base {
    F callback;

    template<class Fn>
    explicit event_state(Fn&& fn)
        : callback(std::forward<Fn>(fn))
    {
        destroy = [](event_state_base* base) noexcept {
            delete static_cast<event_state*>(base);
        };
    }
};

template<class... Args>
struct event_arg_list {};

template<class First, class List>
struct prepend_event_arg;

template<class First, class... Rest>
struct prepend_event_arg<First, event_arg_list<Rest...>> {
    using type = event_arg_list<First, Rest...>;
};

template<bool IsHook, class Fn, class ArgList>
struct is_valid_event_callable : std::false_type {};

template<bool IsHook, class Fn, class... Args>
struct is_valid_event_callable<IsHook, Fn, event_arg_list<Args...>> {
private:
    static consteval bool check() noexcept
    {
        if constexpr (!std::invocable<Fn, Args...>) {
            return false;
        } else {
            using result_t = std::invoke_result_t<Fn, Args...>;
            if constexpr (IsHook)
                return std::same_as<result_t, HookResult> || std::same_as<result_t, void>;
            else
                return std::same_as<result_t, void>;
        }
    }

public:
    static constexpr bool value = check();
};

template<class F>
inline constexpr bool is_stateless_event_functor =
    std::is_empty_v<F> &&
    std::is_trivially_default_constructible_v<F> &&
    std::is_trivially_destructible_v<F>;

template<class Tag, class Callback>
concept event_callable =
    is_valid_event_callable<Tag::kIsHook, std::decay_t<Callback>&, typename Tag::cpp_args>::value &&
    (is_stateless_event_functor<std::decay_t<Callback>> ||
     std::constructible_from<std::decay_t<Callback>, Callback>);

template<class Tag, auto MemberFn, class Obj>
concept event_member_callable =
    std::is_member_function_pointer_v<decltype(MemberFn)> &&
    is_valid_event_callable<
        Tag::kIsHook,
        decltype(MemberFn),
        typename prepend_event_arg<Obj*, typename Tag::cpp_args>::type>::value;

template<class Tag, class Fn, class... Args>
auto invoke_event_callback(Fn&& fn, Args&&... args) noexcept
    -> std::conditional_t<Tag::kIsHook, sw_hook_result, void>
{
    using result_t = std::invoke_result_t<Fn, Args...>;
    if constexpr (Tag::kIsHook) {
        if constexpr (std::is_nothrow_invocable_v<Fn, Args...>) {
            if constexpr (std::is_void_v<result_t>) {
                std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...);
                return SW_HOOK_CONTINUE;
            } else {
                return static_cast<sw_hook_result>(
                    std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...));
            }
        } else {
            try {
                if constexpr (std::is_void_v<result_t>) {
                    std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...);
                    return SW_HOOK_CONTINUE;
                } else {
                    return static_cast<sw_hook_result>(
                        std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...));
                }
            } catch (const std::exception& exception) {
                report_exception(Tag::kName, exception.what());
                return SW_HOOK_CONTINUE;
            } catch (...) {
                report_exception(Tag::kName, "unknown exception");
                return SW_HOOK_CONTINUE;
            }
        }
    } else {
        if constexpr (std::is_nothrow_invocable_v<Fn, Args...>) {
            std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...);
        } else {
            try {
                std::invoke(std::forward<Fn>(fn), std::forward<Args>(args)...);
            } catch (const std::exception& exception) {
                report_exception(Tag::kName, exception.what());
            } catch (...) {
                report_exception(Tag::kName, "unknown exception");
            }
        }
    }
}

template<class Tag, class F>
struct stateless_event_invoker {
    template<class... Args>
    static auto call(void*, Args&&... args) noexcept
        -> std::conditional_t<Tag::kIsHook, sw_hook_result, void>
    {
        F fn{};
        return invoke_event_callback<Tag>(fn, std::forward<Args>(args)...);
    }
};

template<class Tag, auto MemberFn, class Obj>
struct member_event_invoker {
    template<class... Args>
    static auto call(void* user_data, Args&&... args) noexcept
        -> std::conditional_t<Tag::kIsHook, sw_hook_result, void>
    {
        auto* object = static_cast<Obj*>(user_data);
        return invoke_event_callback<Tag>(MemberFn, object, std::forward<Args>(args)...);
    }
};

template<class Tag, class F>
struct stateful_event_invoker {
    template<class... Args>
    static auto call(void* user_data, Args&&... args) noexcept
        -> std::conditional_t<Tag::kIsHook, sw_hook_result, void>
    {
        auto* state = static_cast<event_state<F>*>(user_data);
        event_call_guard guard(state);
        if (state->destroy_pending.load(std::memory_order_acquire)) {
            if constexpr (Tag::kIsHook)
                return SW_HOOK_CONTINUE;
            else
                return;
        }
        return invoke_event_callback<Tag>(state->callback, std::forward<Args>(args)...);
    }
};

struct tick_event_tag {
    static constexpr const char* kName = "event.on_tick";
    static constexpr const char* kMethod = "on_tick";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_tick;
    using cpp_args = event_arg_list<bool, bool, bool>;

    template<class Invoker>
    static void trampoline(
        std::int32_t simulating, std::int32_t first_tick,
        std::int32_t last_tick, void* user_data) noexcept
    {
        Invoker::call(user_data, simulating != 0, first_tick != 0, last_tick != 0);
    }
};

struct world_update_event_tag {
    static constexpr const char* kName = "event.on_world_update";
    static constexpr const char* kMethod = "on_world_update";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_world_update;
    using cpp_args = event_arg_list<bool>;

    template<class Invoker>
    static void trampoline(std::int32_t simulating, void* user_data) noexcept
    {
        Invoker::call(user_data, simulating != 0);
    }
};

struct startup_server_event_tag {
    static constexpr const char* kName = "event.on_startup_server";
    static constexpr const char* kMethod = "on_startup_server";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_startup_server;
    using cpp_args = event_arg_list<>;

    template<class Invoker>
    static void trampoline(void* user_data) noexcept
    {
        Invoker::call(user_data);
    }
};

struct map_load_event_tag {
    static constexpr const char* kName = "event.on_map_load";
    static constexpr const char* kMethod = "on_map_load";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_map_load;
    using cpp_args = event_arg_list<std::string_view>;

    template<class Invoker>
    static void trampoline(const char* map_name, void* user_data) noexcept
    {
        Invoker::call(user_data, to_string_view(map_name));
    }
};

struct map_unload_event_tag {
    static constexpr const char* kName = "event.on_map_unload";
    static constexpr const char* kMethod = "on_map_unload";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_map_unload;
    using cpp_args = event_arg_list<std::string_view>;

    template<class Invoker>
    static void trampoline(const char* map_name, void* user_data) noexcept
    {
        Invoker::call(user_data, to_string_view(map_name));
    }
};

struct steam_api_activated_event_tag {
    static constexpr const char* kName = "event.on_steam_api_activated";
    static constexpr const char* kMethod = "on_steam_api_activated";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_steam_api_activated;
    using cpp_args = event_arg_list<>;

    template<class Invoker>
    static void trampoline(void* user_data) noexcept
    {
        Invoker::call(user_data);
    }
};

struct precache_resource_event_tag {
    static constexpr const char* kName = "event.on_precache_resource";
    static constexpr const char* kMethod = "on_precache_resource";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_precache_resource;
    using cpp_args = event_arg_list<EntityResourceManifest*>;

    template<class Invoker>
    static void trampoline(void* resource_manifest, void* user_data) noexcept
    {
        Invoker::call(user_data, static_cast<EntityResourceManifest*>(resource_manifest));
    }
};

struct client_connected_event_tag {
    static constexpr const char* kName = "event.on_client_connected";
    static constexpr const char* kMethod = "on_client_connected";
    static constexpr bool kIsHook = true;
    static constexpr auto kRegistrar = &sw_event::on_client_connected;
    using cpp_args = event_arg_list<PlayerSlot, SteamID, std::string_view, std::string_view>;

    template<class Invoker>
    static sw_hook_result trampoline(
        std::int32_t player_id, std::uint64_t steam_id,
        const char* name, const char* network_id, void* user_data) noexcept
    {
        return Invoker::call(
            user_data,
            from_raw_player_slot(player_id),
            from_raw_steam_id(steam_id),
            to_string_view(name),
            to_string_view(network_id));
    }
};

struct client_connection_established_event_tag {
    static constexpr const char* kName = "event.on_client_connection_established";
    static constexpr const char* kMethod = "on_client_connection_established";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_connection_established;
    using cpp_args = event_arg_list<PlayerSlot, SteamID, bool>;

    template<class Invoker>
    static void trampoline(
        std::int32_t player_id, std::uint64_t steam_id,
        std::int32_t is_fake_player, void* user_data) noexcept
    {
        Invoker::call(
            user_data,
            from_raw_player_slot(player_id),
            from_raw_steam_id(steam_id),
            is_fake_player != 0);
    }
};

struct client_put_in_server_event_tag {
    static constexpr const char* kName = "event.on_client_put_in_server";
    static constexpr const char* kMethod = "on_client_put_in_server";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_put_in_server;
    using cpp_args = event_arg_list<PlayerSlot, ClientKind>;

    template<class Invoker>
    static void trampoline(
        std::int32_t player_id, sw_client_kind client_kind, void* user_data) noexcept
    {
        Invoker::call(
            user_data,
            from_raw_player_slot(player_id),
            static_cast<ClientKind>(client_kind));
    }
};

struct client_disconnected_event_tag {
    static constexpr const char* kName = "event.on_client_disconnected";
    static constexpr const char* kMethod = "on_client_disconnected";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_disconnected;
    using cpp_args = event_arg_list<PlayerSlot, std::int32_t>;

    template<class Invoker>
    static void trampoline(
        std::int32_t player_id, std::int32_t reason, void* user_data) noexcept
    {
        Invoker::call(user_data, from_raw_player_slot(player_id), reason);
    }
};

struct client_key_state_changed_event_tag {
    static constexpr const char* kName = "event.on_client_key_state_changed";
    static constexpr const char* kMethod = "on_client_key_state_changed";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_key_state_changed;
    using cpp_args = event_arg_list<PlayerSlot, KeyKind, std::uint32_t, bool>;

    template<class Invoker>
    static void trampoline(
        std::int32_t player_id, sw_key_kind key, std::uint32_t raw_button,
        std::int32_t pressed, void* user_data) noexcept
    {
        Invoker::call(
            user_data,
            from_raw_player_slot(player_id),
            static_cast<KeyKind>(key),
            raw_button,
            pressed != 0);
    }
};

struct client_voice_event_tag {
    static constexpr const char* kName = "event.on_client_voice";
    static constexpr const char* kMethod = "on_client_voice";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_voice;
    using cpp_args = event_arg_list<PlayerSlot>;

    template<class Invoker>
    static void trampoline(std::int32_t player_id, void* user_data) noexcept
    {
        Invoker::call(user_data, from_raw_player_slot(player_id));
    }
};

struct client_settings_changed_event_tag {
    static constexpr const char* kName = "event.on_client_settings_changed";
    static constexpr const char* kMethod = "on_client_settings_changed";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_settings_changed;
    using cpp_args = event_arg_list<PlayerSlot>;

    template<class Invoker>
    static void trampoline(std::int32_t player_id, void* user_data) noexcept
    {
        Invoker::call(user_data, from_raw_player_slot(player_id));
    }
};

struct client_steam_authorize_event_tag {
    static constexpr const char* kName = "event.on_client_steam_authorize";
    static constexpr const char* kMethod = "on_client_steam_authorize";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_steam_authorize;
    using cpp_args = event_arg_list<PlayerSlot, SteamID>;

    template<class Invoker>
    static void trampoline(
        std::int32_t player_id, std::uint64_t steam_id, void* user_data) noexcept
    {
        Invoker::call(user_data, from_raw_player_slot(player_id), from_raw_steam_id(steam_id));
    }
};

struct client_steam_authorize_fail_event_tag {
    static constexpr const char* kName = "event.on_client_steam_authorize_fail";
    static constexpr const char* kMethod = "on_client_steam_authorize_fail";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_client_steam_authorize_fail;
    using cpp_args = event_arg_list<PlayerSlot, SteamID, AuthSessionResponse>;

    template<class Invoker>
    static void trampoline(
        std::int32_t player_id, std::uint64_t steam_id,
        std::int32_t auth_session_response, void* user_data) noexcept
    {
        Invoker::call(
            user_data,
            from_raw_player_slot(player_id),
            from_raw_steam_id(steam_id),
            from_raw_auth_session_response(auth_session_response));
    }
};

struct entity_created_event_tag {
    static constexpr const char* kName = "event.on_entity_created";
    static constexpr const char* kMethod = "on_entity_created";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_entity_created;
    using cpp_args = event_arg_list<EntityInstance*>;

    template<class Invoker>
    static void trampoline(void* entity, void* user_data) noexcept
    {
        Invoker::call(user_data, static_cast<EntityInstance*>(entity));
    }
};

struct entity_spawned_event_tag {
    static constexpr const char* kName = "event.on_entity_spawned";
    static constexpr const char* kMethod = "on_entity_spawned";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_entity_spawned;
    using cpp_args = event_arg_list<EntityInstance*>;

    template<class Invoker>
    static void trampoline(void* entity, void* user_data) noexcept
    {
        Invoker::call(user_data, static_cast<EntityInstance*>(entity));
    }
};

struct entity_deleted_event_tag {
    static constexpr const char* kName = "event.on_entity_deleted";
    static constexpr const char* kMethod = "on_entity_deleted";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_entity_deleted;
    using cpp_args = event_arg_list<EntityInstance*>;

    template<class Invoker>
    static void trampoline(void* entity, void* user_data) noexcept
    {
        Invoker::call(user_data, static_cast<EntityInstance*>(entity));
    }
};

struct entity_parent_changed_event_tag {
    static constexpr const char* kName = "event.on_entity_parent_changed";
    static constexpr const char* kMethod = "on_entity_parent_changed";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_entity_parent_changed;
    using cpp_args = event_arg_list<EntityInstance*, EntityInstance*>;

    template<class Invoker>
    static void trampoline(void* entity, void* new_parent, void* user_data) noexcept
    {
        Invoker::call(
            user_data,
            static_cast<EntityInstance*>(entity),
            static_cast<EntityInstance*>(new_parent));
    }
};

struct command_execute_event_tag {
    static constexpr const char* kName = "event.on_command_execute";
    static constexpr const char* kMethod = "on_command_execute";
    static constexpr bool kIsHook = true;
    static constexpr auto kRegistrar = &sw_event::on_command_execute;
    using cpp_args = event_arg_list<std::span<const char* const>, std::string_view, Command*, HookMode>;

    template<class Invoker>
    static sw_hook_result trampoline(
        std::int32_t argc, const char* const* argv, const char* command_string,
        void* command, sw_hook_mode mode, void* user_data) noexcept
    {
        return Invoker::call(
            user_data,
            to_argv_span(argc, argv),
            to_string_view(command_string),
            static_cast<Command*>(command),
            static_cast<HookMode>(mode));
    }
};

struct convar_value_changed_event_tag {
    static constexpr const char* kName = "event.on_convar_value_changed";
    static constexpr const char* kMethod = "on_convar_value_changed";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_convar_value_changed;
    using cpp_args = event_arg_list<std::string_view, PlayerSlot, std::string_view, std::string_view>;

    template<class Invoker>
    static void trampoline(
        const char* convar_name, std::int32_t player_id,
        const char* new_value, const char* old_value, void* user_data) noexcept
    {
        Invoker::call(
            user_data,
            to_string_view(convar_name),
            from_raw_player_slot(player_id),
            to_string_view(new_value),
            to_string_view(old_value));
    }
};

struct convar_created_event_tag {
    static constexpr const char* kName = "event.on_convar_created";
    static constexpr const char* kMethod = "on_convar_created";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_convar_created;
    using cpp_args = event_arg_list<std::string_view>;

    template<class Invoker>
    static void trampoline(const char* convar_name, void* user_data) noexcept
    {
        Invoker::call(user_data, to_string_view(convar_name));
    }
};

struct concommand_created_event_tag {
    static constexpr const char* kName = "event.on_concommand_created";
    static constexpr const char* kMethod = "on_concommand_created";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_concommand_created;
    using cpp_args = event_arg_list<std::string_view>;

    template<class Invoker>
    static void trampoline(const char* command_name, void* user_data) noexcept
    {
        Invoker::call(user_data, to_string_view(command_name));
    }
};

struct console_output_event_tag {
    static constexpr const char* kName = "event.on_console_output";
    static constexpr const char* kMethod = "on_console_output";
    static constexpr bool kIsHook = false;
    static constexpr auto kRegistrar = &sw_event::on_console_output;
    using cpp_args = event_arg_list<std::string_view>;

    template<class Invoker>
    static void trampoline(const char* message, void* user_data) noexcept
    {
        Invoker::call(user_data, to_string_view(message));
    }
};

} // namespace detail

/**
 * @brief Move-only RAII owner of a registered core event listener.
 * @note Automatically unregisters the listener on destruction or Reset().
 * Re-entrant self-Reset() from inside an active callback defers destruction of
 * any owned heap callback state until the outermost invocation unwinds.
 * Release listeners while the underlying event interface is still alive.
 * @see sw_event_listener
 */
class EventListener {
public:
    /** @brief Construct an empty listener with no active registration. */
    EventListener() noexcept = default;
    /** @brief Unregister an active listener and release any owned callback state. */
    ~EventListener() noexcept { reset_noexcept(); }

    EventListener(const EventListener&) = delete;
    EventListener& operator=(const EventListener&) = delete;

    /** @brief Transfer ownership and leave the source empty. */
    EventListener(EventListener&& other) noexcept
        : api_(std::exchange(other.api_, nullptr)),
          handle_(std::exchange(other.handle_, SW_INVALID_LISTENER)),
          state_(std::exchange(other.state_, nullptr)) {}

    /** @brief Release the current listener, then transfer ownership from the source. */
    EventListener& operator=(EventListener&& other) noexcept
    {
        if (this != &other) {
            reset_noexcept();
            api_ = std::exchange(other.api_, nullptr);
            handle_ = std::exchange(other.handle_, SW_INVALID_LISTENER);
            state_ = std::exchange(other.state_, nullptr);
        }
        return *this;
    }

    /** @brief Whether this object owns a live event listener handle. */
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return api_ != nullptr && handle_ != SW_INVALID_LISTENER;
    }

    /** @brief Raw host listener handle, or SW_INVALID_LISTENER when empty. */
    [[nodiscard]] sw_event_listener Handle() const noexcept { return handle_; }

    /**
     * @brief Unregister the active listener; do nothing if already empty.
     * @return Success, or a detailed error from sw_event::unregister.
     * @note On failure, this object retains its handle and state so cleanup can
     * be retried. On success, any heap-owned callback state is destroyed
     * immediately or deferred until an active re-entrant invocation finishes.
     * @see sw_event::unregister
     */
    [[nodiscard]] Result<void> Reset()
    {
        if (handle_ == SW_INVALID_LISTENER) {
            api_ = nullptr;
            if (auto* state = std::exchange(state_, nullptr))
                state->release();
            return {};
        }
        if (!api_ || !api_->unregister)
            return detail::fail(SW_E_FAILED,
                "event.unregister: event interface or unregister callback is unavailable");
        try {
            const auto status = api_->unregister(api_, handle_);
            if (status != SW_OK)
                return detail::fail(status, "event.unregister",
                    "event interface is null, or listener handle is invalid, already unregistered, or owned by another extension");
            api_ = nullptr;
            handle_ = SW_INVALID_LISTENER;
            if (auto* state = std::exchange(state_, nullptr))
                state->release();
            return {};
        } catch (const std::exception& exception) {
            return detail::fail(SW_E_FAILED,
                std::string("event.unregister: host callback threw: ") + exception.what());
        } catch (...) {
            return detail::fail(SW_E_FAILED,
                "event.unregister: host callback threw an unknown exception");
        }
    }

    /**
     * @brief Detach RAII ownership of a zero-allocation listener and return its handle.
     * @return The raw sw_event_listener handle, or SW_E_INVALID_OPERATION if this
     * listener is empty or owns heap-allocated callback state.
     * @note Detaching is permitted only for stateless lambdas and compile-time
     * member-function bindings (`OnXxx<&MyExt::Method>(this)`) so callback state
     * can never leak. Detached listeners remain active until passed to
     * Event::Unregister() or automatically purged by the host on extension unload.
     */
    [[nodiscard]] Result<sw_event_listener> Detach()
    {
        if (!*this)
            return detail::fail(SW_E_INVALID_OPERATION,
                "event.detach: listener is empty");
        if (state_ != nullptr)
            return detail::fail(SW_E_INVALID_OPERATION,
                "event.detach: cannot detach a listener owning heap callback state; "
                "use a stateless lambda or member-function binding for fire-and-forget registration");
        api_ = nullptr;
        return std::exchange(handle_, SW_INVALID_LISTENER);
    }

private:
    void reset_noexcept() noexcept
    {
        try { (void)Reset(); } catch (...) {}
    }

    friend class Event;

    EventListener(const sw_event* api, sw_event_listener handle, detail::event_state_base* state) noexcept
        : api_(api), handle_(handle), state_(state) {}

    const sw_event* api_ = nullptr;
    sw_event_listener handle_ = SW_INVALID_LISTENER;
    detail::event_state_base* state_ = nullptr;
};

/**
 * @brief Core engine, player, entity, and console event subscription APIs.
 * @note Lightweight copyable view of the host sw_event interface. The underlying
 * interface belongs to the host and remains valid until extension unload.
 * Every event subscription supports three binding styles:
 * - Stateless lambdas / trivial empty functors (0 heap allocations, detachable).
 * - Compile-time member-function bindings `OnXxx<&MyExt::Method>(this)` (0 heap
 *   allocations, zero indirection, detachable; ideal for hot paths).
 * - Capturing lambdas, stateful functors, and function pointers (single heap
 *   control block with safe re-entrant self-Reset()).
 * @see sw_event
 */
class Event {
public:
    /** @param api Borrowed host event interface, valid until extension unload. */
    explicit Event(const sw_event* api = nullptr) noexcept : api_(api) {}

    /**
     * @brief Unregister an event listener handle directly.
     * @param listener Live listener handle returned by this extension's Event interface.
     * @return Success, or an error if the handle is invalid or the interface is unavailable.
     * @see sw_event::unregister
     */
    [[nodiscard]] Result<void> Unregister(sw_event_listener listener) const
    {
        if (!api_ || !api_->unregister)
            return detail::fail(SW_E_FAILED,
                "event.unregister: event interface or unregister callback is unavailable");
        if (listener == SW_INVALID_LISTENER)
            return detail::fail(SW_E_INVALID_ARG,
                "event.unregister: listener handle is invalid (SW_INVALID_LISTENER)");
        const auto status = api_->unregister(api_, listener);
        if (status != SW_OK)
            return detail::fail(status, "event.unregister",
                "event interface is null, or listener handle is invalid, already unregistered, or owned by another extension");
        return {};
    }

    /**
     * @brief Add a resource path to a manifest supplied by OnPrecacheResource.
     * @param resource_manifest Manifest pointer from OnPrecacheResource, must not be nullptr.
     * @param path Non-empty asset path to precache.
     * @return Success, or an error if an argument is invalid, the path contains an
     * embedded NUL, or the required engine offset or interface is unavailable.
     * @see sw_event::add_precache_resource
     */
    [[nodiscard]] Result<void> AddPrecacheResource(
        EntityResourceManifest* resource_manifest, std::string_view path) const
    {
        if (!api_ || !api_->add_precache_resource)
            return detail::fail(SW_E_FAILED,
                "event.add_precache_resource: event interface or add_precache_resource callback is unavailable");
        if (!resource_manifest)
            return detail::fail(SW_E_INVALID_ARG,
                "event.add_precache_resource: resource_manifest is null");
        if (path.empty())
            return detail::fail(SW_E_INVALID_ARG,
                "event.add_precache_resource: path must not be empty");
        auto text = detail::c_string(path, "event.add_precache_resource: path");
        if (!text)
            return std::unexpected(text.error());
        const auto status = api_->add_precache_resource(api_, resource_manifest, text->c_str());
        if (status != SW_OK)
            return detail::fail(status, "event.add_precache_resource('" + *text + "')",
                "event interface, resource manifest or path is null, or path is empty",
                "required engine gamedata offset is unavailable");
        return {};
    }

    /**
     * @brief Subscribe to server game ticks (hot path; not invoked during hibernation).
     * @param callback Callable with signature `void(bool simulating, bool first_tick, bool last_tick)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_tick
     */
    template<class Callback>
        requires detail::event_callable<detail::tick_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnTick(Callback&& callback) const
    {
        return register_callable<detail::tick_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to server game ticks with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(bool simulating, bool first_tick, bool last_tick) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_tick
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::tick_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnTick(Obj* obj) const
    {
        return register_member<detail::tick_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to pre-world update frames (hot path; includes hibernation).
     * @param callback Callable with signature `void(bool simulating)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_world_update
     */
    template<class Callback>
        requires detail::event_callable<detail::world_update_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnWorldUpdate(Callback&& callback) const
    {
        return register_callable<detail::world_update_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to pre-world update frames with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(bool simulating) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_world_update
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::world_update_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnWorldUpdate(Obj* obj) const
    {
        return register_member<detail::world_update_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to network game server startup notifications.
     * @param callback Callable with signature `void()`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_startup_server
     */
    template<class Callback>
        requires detail::event_callable<detail::startup_server_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnStartupServer(Callback&& callback) const
    {
        return register_callable<detail::startup_server_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to server startup notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `() -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_startup_server
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::startup_server_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnStartupServer(Obj* obj) const
    {
        return register_member<detail::startup_server_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to map load notifications.
     * @param callback Callable with signature `void(std::string_view map_name)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_map_load
     */
    template<class Callback>
        requires detail::event_callable<detail::map_load_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnMapLoad(Callback&& callback) const
    {
        return register_callable<detail::map_load_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to map load notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(std::string_view map_name) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_map_load
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::map_load_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnMapLoad(Obj* obj) const
    {
        return register_member<detail::map_load_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to map unload notifications.
     * @param callback Callable with signature `void(std::string_view map_name)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_map_unload
     */
    template<class Callback>
        requires detail::event_callable<detail::map_unload_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnMapUnload(Callback&& callback) const
    {
        return register_callable<detail::map_unload_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to map unload notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(std::string_view map_name) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_map_unload
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::map_unload_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnMapUnload(Obj* obj) const
    {
        return register_member<detail::map_unload_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to game server Steamworks API activation notifications.
     * @param callback Callable with signature `void()`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_steam_api_activated
     */
    template<class Callback>
        requires detail::event_callable<detail::steam_api_activated_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnSteamAPIActivated(Callback&& callback) const
    {
        return register_callable<detail::steam_api_activated_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to Steamworks API activation with zero heap allocation.
     * @tparam MemberFn Pointer to member function `() -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_steam_api_activated
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::steam_api_activated_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnSteamAPIActivated(Obj* obj) const
    {
        return register_member<detail::steam_api_activated_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to resource manifest precache callbacks.
     * @param callback Callable with signature `void(EntityResourceManifest* resource_manifest)`.
     * @return An owning EventListener, or a detailed error.
     * @see AddPrecacheResource
     * @see sw_event::on_precache_resource
     */
    template<class Callback>
        requires detail::event_callable<detail::precache_resource_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnPrecacheResource(Callback&& callback) const
    {
        return register_callable<detail::precache_resource_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to precache callbacks with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(EntityResourceManifest* resource_manifest) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see AddPrecacheResource
     * @see sw_event::on_precache_resource
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::precache_resource_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnPrecacheResource(Obj* obj) const
    {
        return register_member<detail::precache_resource_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client connection attempts (interceptable).
     * @param callback Callable with signature
     * `(PlayerSlot player_slot, SteamID steam_id, std::string_view name, std::string_view network_id)`
     * returning either `HookResult` or `void` (treated as `HookResult::Continue`).
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_connected
     */
    template<class Callback>
        requires detail::event_callable<detail::client_connected_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientConnected(Callback&& callback) const
    {
        return register_callable<detail::client_connected_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to client connection attempts with zero heap allocation.
     * @tparam MemberFn Pointer to member function accepting
     * `(PlayerSlot, SteamID, std::string_view, std::string_view)` and returning `HookResult` or `void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_connected
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_connected_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientConnected(Obj* obj) const
    {
        return register_member<detail::client_connected_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client connection established notifications.
     * @param callback Callable with signature `void(PlayerSlot player_slot, SteamID steam_id, bool is_fake_player)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_connection_established
     */
    template<class Callback>
        requires detail::event_callable<detail::client_connection_established_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientConnectionEstablished(Callback&& callback) const
    {
        return register_callable<detail::client_connection_established_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to client connection established notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot, SteamID, bool) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_connection_established
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_connection_established_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientConnectionEstablished(Obj* obj) const
    {
        return register_member<detail::client_connection_established_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client put-in-server notifications.
     * @param callback Callable with signature `void(PlayerSlot player_slot, ClientKind client_kind)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_put_in_server
     */
    template<class Callback>
        requires detail::event_callable<detail::client_put_in_server_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientPutInServer(Callback&& callback) const
    {
        return register_callable<detail::client_put_in_server_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to client put-in-server notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot, ClientKind) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_put_in_server
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_put_in_server_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientPutInServer(Obj* obj) const
    {
        return register_member<detail::client_put_in_server_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client disconnection notifications.
     * @param callback Callable with signature `void(PlayerSlot player_slot, std::int32_t reason)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_disconnected
     */
    template<class Callback>
        requires detail::event_callable<detail::client_disconnected_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientDisconnected(Callback&& callback) const
    {
        return register_callable<detail::client_disconnected_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to client disconnection notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot, std::int32_t) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_disconnected
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_disconnected_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientDisconnected(Obj* obj) const
    {
        return register_member<detail::client_disconnected_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to player button press and release transitions.
     * @param callback Callable with signature
     * `void(PlayerSlot player_slot, KeyKind key, std::uint32_t raw_button, bool pressed)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_key_state_changed
     */
    template<class Callback>
        requires detail::event_callable<detail::client_key_state_changed_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientKeyStateChanged(Callback&& callback) const
    {
        return register_callable<detail::client_key_state_changed_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to player button transitions with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot, KeyKind, std::uint32_t, bool) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_key_state_changed
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_key_state_changed_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientKeyStateChanged(Obj* obj) const
    {
        return register_member<detail::client_key_state_changed_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client voice packet notifications.
     * @param callback Callable with signature `void(PlayerSlot player_slot)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_voice
     */
    template<class Callback>
        requires detail::event_callable<detail::client_voice_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientVoice(Callback&& callback) const
    {
        return register_callable<detail::client_voice_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to client voice notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_voice
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_voice_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientVoice(Obj* obj) const
    {
        return register_member<detail::client_voice_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client userinfo settings change notifications.
     * @param callback Callable with signature `void(PlayerSlot player_slot)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_settings_changed
     */
    template<class Callback>
        requires detail::event_callable<detail::client_settings_changed_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientSettingsChanged(Callback&& callback) const
    {
        return register_callable<detail::client_settings_changed_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to client settings change notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_settings_changed
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_settings_changed_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientSettingsChanged(Obj* obj) const
    {
        return register_member<detail::client_settings_changed_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client Steam authentication success notifications.
     * @param callback Callable with signature `void(PlayerSlot player_slot, SteamID steam_id)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_steam_authorize
     */
    template<class Callback>
        requires detail::event_callable<detail::client_steam_authorize_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientSteamAuthorize(Callback&& callback) const
    {
        return register_callable<detail::client_steam_authorize_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to Steam authentication success with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot, SteamID) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_steam_authorize
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_steam_authorize_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientSteamAuthorize(Obj* obj) const
    {
        return register_member<detail::client_steam_authorize_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to client Steam authentication failure notifications.
     * @param callback Callable with signature
     * `void(PlayerSlot player_slot, SteamID steam_id, AuthSessionResponse response)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_steam_authorize_fail
     */
    template<class Callback>
        requires detail::event_callable<detail::client_steam_authorize_fail_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnClientSteamAuthorizeFail(Callback&& callback) const
    {
        return register_callable<detail::client_steam_authorize_fail_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to Steam authentication failure with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(PlayerSlot, SteamID, AuthSessionResponse) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_client_steam_authorize_fail
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::client_steam_authorize_fail_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnClientSteamAuthorizeFail(Obj* obj) const
    {
        return register_member<detail::client_steam_authorize_fail_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to entity allocation notifications.
     * @param callback Callable with signature `void(EntityInstance* entity)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_created
     */
    template<class Callback>
        requires detail::event_callable<detail::entity_created_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnEntityCreated(Callback&& callback) const
    {
        return register_callable<detail::entity_created_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to entity allocation notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(EntityInstance*) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_created
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::entity_created_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnEntityCreated(Obj* obj) const
    {
        return register_member<detail::entity_created_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to entity spawn notifications.
     * @param callback Callable with signature `void(EntityInstance* entity)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_spawned
     */
    template<class Callback>
        requires detail::event_callable<detail::entity_spawned_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnEntitySpawned(Callback&& callback) const
    {
        return register_callable<detail::entity_spawned_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to entity spawn notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(EntityInstance*) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_spawned
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::entity_spawned_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnEntitySpawned(Obj* obj) const
    {
        return register_member<detail::entity_spawned_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to entity deletion notifications.
     * @param callback Callable with signature `void(EntityInstance* entity)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_deleted
     */
    template<class Callback>
        requires detail::event_callable<detail::entity_deleted_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnEntityDeleted(Callback&& callback) const
    {
        return register_callable<detail::entity_deleted_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to entity deletion notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(EntityInstance*) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_deleted
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::entity_deleted_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnEntityDeleted(Obj* obj) const
    {
        return register_member<detail::entity_deleted_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to entity hierarchy parent change notifications.
     * @param callback Callable with signature `void(EntityInstance* entity, EntityInstance* new_parent)`.
     * @note `new_parent` is nullptr when the entity is detached from its parent.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_parent_changed
     */
    template<class Callback>
        requires detail::event_callable<detail::entity_parent_changed_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnEntityParentChanged(Callback&& callback) const
    {
        return register_callable<detail::entity_parent_changed_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to entity parent changes with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(EntityInstance*, EntityInstance*) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_entity_parent_changed
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::entity_parent_changed_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnEntityParentChanged(Obj* obj) const
    {
        return register_member<detail::entity_parent_changed_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to pre or post ConCommand execution hooks.
     * @param mode Execution phase (`HookMode::Pre` or `HookMode::Post`).
     * @param callback Callable with signature
     * `(std::span<const char* const> argv, std::string_view command_string, Command* command, HookMode mode)`
     * returning either `HookResult` or `void` (treated as `HookResult::Continue`).
     * @note Return values are ignored by the host in `HookMode::Post`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_command_execute
     */
    template<class Callback>
        requires detail::event_callable<detail::command_execute_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnCommandExecute(
        HookMode mode, Callback&& callback) const
    {
        return register_command_callable(mode, std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to ConCommand execution hooks with zero heap allocation.
     * @tparam MemberFn Pointer to member function accepting
     * `(std::span<const char* const>, std::string_view, Command*, HookMode)` and returning `HookResult` or `void`.
     * @param mode Execution phase (`HookMode::Pre` or `HookMode::Post`).
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_command_execute
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::command_execute_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnCommandExecute(HookMode mode, Obj* obj) const
    {
        return register_command_member<MemberFn>(mode, obj);
    }

    /**
     * @brief Subscribe to ConVar value change notifications.
     * @param callback Callable with signature
     * `void(std::string_view convar_name, PlayerSlot player_slot, std::string_view new_value, std::string_view old_value)`.
     * @note `player_slot` equals `AllPlayers` (-1) for server-side ConVar changes.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_convar_value_changed
     */
    template<class Callback>
        requires detail::event_callable<detail::convar_value_changed_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnConVarValueChanged(Callback&& callback) const
    {
        return register_callable<detail::convar_value_changed_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to ConVar value changes with zero heap allocation.
     * @tparam MemberFn Pointer to member function
     * `(std::string_view, PlayerSlot, std::string_view, std::string_view) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_convar_value_changed
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::convar_value_changed_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnConVarValueChanged(Obj* obj) const
    {
        return register_member<detail::convar_value_changed_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to ConVar creation notifications.
     * @param callback Callable with signature `void(std::string_view convar_name)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_convar_created
     */
    template<class Callback>
        requires detail::event_callable<detail::convar_created_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnConVarCreated(Callback&& callback) const
    {
        return register_callable<detail::convar_created_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to ConVar creation notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(std::string_view) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_convar_created
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::convar_created_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnConVarCreated(Obj* obj) const
    {
        return register_member<detail::convar_created_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to ConCommand creation notifications.
     * @param callback Callable with signature `void(std::string_view command_name)`.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_concommand_created
     */
    template<class Callback>
        requires detail::event_callable<detail::concommand_created_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnConCommandCreated(Callback&& callback) const
    {
        return register_callable<detail::concommand_created_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to ConCommand creation notifications with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(std::string_view) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @see sw_event::on_concommand_created
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::concommand_created_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnConCommandCreated(Obj* obj) const
    {
        return register_member<detail::concommand_created_event_tag, MemberFn>(obj);
    }

    /**
     * @brief Subscribe to asynchronous engine console output messages.
     * @param callback Callable with signature `void(std::string_view message)`.
     * @return An owning EventListener, or a detailed error.
     * @warning Callbacks execute asynchronously on the host's dedicated console output
     * worker thread, not the game thread. Synchronize before accessing game-thread-only
     * state. Because `sw_event::unregister` does not block waiting for an in-flight
     * console dispatch, prefer a stateless lambda or a long-lived member-function
     * binding (`OnConsoleOutput<&MyExt::OnConsole>(this)`) over short-lived capturing
     * lambdas whose heap state would be destroyed immediately on manual Reset().
     * @see sw_event::on_console_output
     */
    template<class Callback>
        requires detail::event_callable<detail::console_output_event_tag, Callback>
    [[nodiscard]] Result<EventListener> OnConsoleOutput(Callback&& callback) const
    {
        return register_callable<detail::console_output_event_tag>(std::forward<Callback>(callback));
    }

    /**
     * @brief Subscribe a member function to console output messages with zero heap allocation.
     * @tparam MemberFn Pointer to member function `(std::string_view) -> void`.
     * @param obj Target instance pointer, must not be nullptr and must outlive the listener.
     * @return An owning EventListener, or a detailed error.
     * @warning Callbacks execute asynchronously on the host's dedicated console output
     * worker thread, not the game thread. Synchronize before accessing game-thread-only
     * state, and note that `sw_event::unregister` does not block waiting for an
     * in-flight console dispatch.
     * @see sw_event::on_console_output
     */
    template<auto MemberFn, class Obj>
        requires detail::event_member_callable<detail::console_output_event_tag, MemberFn, Obj>
    [[nodiscard]] Result<EventListener> OnConsoleOutput(Obj* obj) const
    {
        return register_member<detail::console_output_event_tag, MemberFn>(obj);
    }

private:
    template<class Tag, class InvokeRegistrar>
    [[nodiscard]] Result<EventListener> finish_register(
        InvokeRegistrar&& invoke_registrar,
        detail::event_state_base* state,
        std::string_view invalid_arg_reason) const
    {
        sw_event_listener handle = SW_INVALID_LISTENER;
        const auto status = invoke_registrar(&handle);
        if (status != SW_OK) {
            if (state)
                state->release();
            return detail::fail(status, Tag::kName, invalid_arg_reason);
        }
        if (handle == SW_INVALID_LISTENER) {
            if (state)
                state->release();
            return detail::fail(SW_E_FAILED,
                std::string(Tag::kName) + ": host returned success with an invalid listener handle");
        }
        return EventListener(api_, handle, state);
    }

    template<class Tag, class Callback>
    [[nodiscard]] Result<EventListener> register_callable(Callback&& callback) const
    {
        if (!api_ || !(api_->*Tag::kRegistrar) || !api_->unregister)
            return detail::fail(SW_E_FAILED,
                std::string(Tag::kName) + ": event interface, " + Tag::kMethod + " or unregister callback is unavailable");

        using decayed_t = std::decay_t<Callback>;
        if constexpr (detail::is_stateless_event_functor<decayed_t>) {
            (void)callback;
            auto* fn = &Tag::template trampoline<detail::stateless_event_invoker<Tag, decayed_t>>;
            return finish_register<Tag>(
                [this, fn](sw_event_listener* out) {
                    return (api_->*Tag::kRegistrar)(api_, fn, nullptr, out);
                },
                nullptr,
                "event interface or callback is null");
        } else {
            using raw_t = std::remove_cvref_t<Callback>;
            if constexpr (std::is_pointer_v<raw_t> && std::is_function_v<std::remove_pointer_t<raw_t>>) {
                if (callback == nullptr)
                    return detail::fail(SW_E_INVALID_ARG,
                        std::string(Tag::kName) + ": callback function pointer is null");
            }
            detail::event_state<decayed_t>* state = nullptr;
            try {
                state = new (std::nothrow) detail::event_state<decayed_t>(std::forward<Callback>(callback));
            } catch (const std::exception& exception) {
                return detail::fail(SW_E_FAILED,
                    std::string(Tag::kName) + ": callback construction threw: " + exception.what());
            } catch (...) {
                return detail::fail(SW_E_FAILED,
                    std::string(Tag::kName) + ": callback construction threw an unknown exception");
            }
            if (!state)
                return detail::fail(SW_E_FAILED,
                    std::string(Tag::kName) + ": out of memory allocating event callback state");

            auto* fn = &Tag::template trampoline<detail::stateful_event_invoker<Tag, decayed_t>>;
            return finish_register<Tag>(
                [this, fn, state](sw_event_listener* out) {
                    return (api_->*Tag::kRegistrar)(api_, fn, state, out);
                },
                state,
                "event interface or callback is null");
        }
    }

    template<class Tag, auto MemberFn, class Obj>
    [[nodiscard]] Result<EventListener> register_member(Obj* obj) const
    {
        if (!api_ || !(api_->*Tag::kRegistrar) || !api_->unregister)
            return detail::fail(SW_E_FAILED,
                std::string(Tag::kName) + ": event interface, " + Tag::kMethod + " or unregister callback is unavailable");
        if (!obj)
            return detail::fail(SW_E_INVALID_ARG,
                std::string(Tag::kName) + ": target object is null");

        auto* fn = &Tag::template trampoline<detail::member_event_invoker<Tag, MemberFn, Obj>>;
        void* user_data = const_cast<void*>(static_cast<const void*>(obj));
        return finish_register<Tag>(
            [this, fn, user_data](sw_event_listener* out) {
                return (api_->*Tag::kRegistrar)(api_, fn, user_data, out);
            },
            nullptr,
            "event interface or callback is null");
    }

    template<class Callback>
    [[nodiscard]] Result<EventListener> register_command_callable(
        HookMode mode, Callback&& callback) const
    {
        using tag_t = detail::command_execute_event_tag;
        if (!api_ || !api_->on_command_execute || !api_->unregister)
            return detail::fail(SW_E_FAILED,
                "event.on_command_execute: event interface, on_command_execute or unregister callback is unavailable");

        const auto raw_mode = static_cast<sw_hook_mode>(mode);
        using decayed_t = std::decay_t<Callback>;
        if constexpr (detail::is_stateless_event_functor<decayed_t>) {
            (void)callback;
            auto* fn = &tag_t::template trampoline<detail::stateless_event_invoker<tag_t, decayed_t>>;
            return finish_register<tag_t>(
                [this, raw_mode, fn](sw_event_listener* out) {
                    return api_->on_command_execute(api_, raw_mode, fn, nullptr, out);
                },
                nullptr,
                "event interface or callback is null, or hook mode is invalid");
        } else {
            using raw_t = std::remove_cvref_t<Callback>;
            if constexpr (std::is_pointer_v<raw_t> && std::is_function_v<std::remove_pointer_t<raw_t>>) {
                if (callback == nullptr)
                    return detail::fail(SW_E_INVALID_ARG,
                        "event.on_command_execute: callback function pointer is null");
            }
            detail::event_state<decayed_t>* state = nullptr;
            try {
                state = new (std::nothrow) detail::event_state<decayed_t>(std::forward<Callback>(callback));
            } catch (const std::exception& exception) {
                return detail::fail(SW_E_FAILED,
                    std::string("event.on_command_execute: callback construction threw: ") + exception.what());
            } catch (...) {
                return detail::fail(SW_E_FAILED,
                    "event.on_command_execute: callback construction threw an unknown exception");
            }
            if (!state)
                return detail::fail(SW_E_FAILED,
                    "event.on_command_execute: out of memory allocating event callback state");

            auto* fn = &tag_t::template trampoline<detail::stateful_event_invoker<tag_t, decayed_t>>;
            return finish_register<tag_t>(
                [this, raw_mode, fn, state](sw_event_listener* out) {
                    return api_->on_command_execute(api_, raw_mode, fn, state, out);
                },
                state,
                "event interface or callback is null, or hook mode is invalid");
        }
    }

    template<auto MemberFn, class Obj>
    [[nodiscard]] Result<EventListener> register_command_member(
        HookMode mode, Obj* obj) const
    {
        using tag_t = detail::command_execute_event_tag;
        if (!api_ || !api_->on_command_execute || !api_->unregister)
            return detail::fail(SW_E_FAILED,
                "event.on_command_execute: event interface, on_command_execute or unregister callback is unavailable");
        if (!obj)
            return detail::fail(SW_E_INVALID_ARG,
                "event.on_command_execute: target object is null");

        const auto raw_mode = static_cast<sw_hook_mode>(mode);
        auto* fn = &tag_t::template trampoline<detail::member_event_invoker<tag_t, MemberFn, Obj>>;
        void* user_data = const_cast<void*>(static_cast<const void*>(obj));
        return finish_register<tag_t>(
            [this, raw_mode, fn, user_data](sw_event_listener* out) {
                return api_->on_command_execute(api_, raw_mode, fn, user_data, out);
            },
            nullptr,
            "event interface or callback is null, or hook mode is invalid");
    }

    const sw_event* api_ = nullptr;
};

} // namespace sw
