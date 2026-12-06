# API

## Contents

- [C](#c)
- [C++](#c-1)
  - [Core interfaces](#core-interfaces)
  - [Events](#events)
  - [Entities](#entities)
  - [Using alliedmodders/s2sdk (`USE_AM_S2SDK`)](#using-alliedmodderss2sdk-use_am_s2sdk)
  - [Error handling](#error-handling)
  - [Lifecycle](#lifecycle)
  - [Naming](#naming)

## C

Include the C ABI header:

```c
#include <swiftlys2/sw_extension.h>
```

The C header is strict C11 and is unaffected by `USE_AM_S2SDK`. Export `sw_extension_init`
to query `SW_IFACE_CORE` (`"SwCore00002"`, typedef `sw_core` -> `sw_core_00002`), register
metadata and lifecycle callbacks on `core->init`, and acquire subsystem interfaces via
`core->query_interface`:

| Constant | Interface name | Struct / typedef | Purpose |
| --- | --- | --- | --- |
| `SW_IFACE_MEMORY` | `"SwMemory00001"` | `sw_memory_00001` (`sw_memory`) | Game allocator, address/vtable hooks, gamedata, signatures, Valve interfaces |
| `SW_IFACE_SCHEMA` | `"SwSchema00001"` | `sw_schema_00001` (`sw_schema`) | Schema field offsets (`get_offset`) and `set_state_changed` |
| `SW_IFACE_SHARED` | `"SwShared00001"` | `sw_shared_00001` (`sw_shared`) | Cross-extension shared pointer registry |
| `SW_IFACE_EVENT` | `"SwEvent00001"` | `sw_event_00001` (`sw_event`) | 25 core engine/player/entity/console events, `unregister`, `add_precache_resource` |
| `SW_IFACE_ENTITY` | `"SwEntity00001"` | `sw_entity_00001` (`sw_entity`) | 23 entity iteration, lookup, metadata, lifecycle, and transmit APIs |

Notes on the C ABI:

- Legacy `SW_IFACE_CORE_00001` (`sw_core_00001`) remains declared in `sw_extension.h`, while
  `SW_IFACE_CORE` and `sw_core` default to `SW_IFACE_CORE_00002` (`sw_core_00002`).
- `sw_schema_00001::get_offset` is preserved as slot 0 for C source compatibility.
- Event listeners use opaque `sw_event_listener` handles (`SW_INVALID_LISTENER` = `0`).
  Pass `NULL` for `listener_out` if manual unregistration is not needed; any remaining
  listeners owned by an extension are automatically purged by the host on unload.
  Interceptable callbacks return `sw_hook_result` (`SW_HOOK_CONTINUE`, `SW_HOOK_STOP`,
  `SW_HOOK_HANDLED`, `SW_HOOK_CANCEL_ORIGINAL`).
- Entity iteration uses a stack-allocated 64-byte `sw_entity_iter` initialized via
  `iter_init` with an optional designer-name filter (`NULL`/`""`/`"*"` for all, exact name
  for O(K) bucket lookup, or `*`/`?` globs). It owns no heap memory and requires no destroy
  call. If non-NULL, the pattern string passed to `iter_init` must remain valid while
  advancing the iterator.

See [the C example](examples/c/main.c).

## C++

Include the C++ SDK:

```cpp
#include <swiftlys2/sdk.hpp>
```

Derive your extension from `sw::Extension` and use `SW_DEFINE_EXTENSION` in one
`.cpp` file. See [the C++ example](examples/cpp/main.cpp).

### Core interfaces

Implement `Name()`, `Version()`, and `OnLoad(sw::Core core)`. `sw::RunExtension<T>` targets
`SW_IFACE_CORE` (`"SwCore00002"`) and queries `SW_IFACE_MEMORY`, `SW_IFACE_SCHEMA`,
`SW_IFACE_SHARED`, `SW_IFACE_EVENT`, and `SW_IFACE_ENTITY` via `core->query_interface`
before invoking `OnLoad`.

The SDK passes a copyable, default-constructible host API view (`sw::Core`) by value to
`OnLoad`. Access subsystem interfaces through:

- `Memory()` — allocation, hooks, gamedata, signatures, and Valve interfaces (e.g. `core.Memory().Alloc(1024)`).
- `Schema()` — schema offsets and state change notifications (e.g. `core.Schema().GetOffset("CBaseEntity", "m_iHealth")`).
- `Shared()` — cross-extension shared pointer registry.
- `Event()` — core engine, player, entity, and console event subscriptions.
- `Entity()` — entity iteration, lookup, metadata, lifecycle, and network transmit filtering.
- `Misc()` — cached initialization state (`Misc().IsHotReloaded()`).
- `QueryInterface(std::string_view iface)` and `QueryInterface<T>(std::string_view iface)` —
  query additional or future versioned host interfaces directly from `sw_core::query_interface`.

### Events

`core.Event()` returns `const sw::Event&`. Every `On*` subscription returns
`sw::Result<sw::EventListener>`.

#### Listener ownership (`sw::EventListener`)

`sw::EventListener` is a move-only RAII handle (matching `sw::AddressHook` / `sw::VTableHook`):

- `explicit operator bool() const noexcept` — true when holding an active listener handle.
- `Handle() const noexcept` — raw `sw_event_listener` handle (`SW_INVALID_LISTENER` when empty).
- `Reset()` — unregisters the active listener. On host error, the handle and state
  are retained so cleanup can be retried. On success, any owned heap callback state is
  released immediately, or deferred safely if `Reset()` is called re-entrantly from inside
  its own active callback.
- `Detach()` — releases RAII ownership and returns the raw `sw_event_listener`
  handle for **zero-allocation listeners only** (stateless lambdas and compile-time
  member-function bindings). Calling `Detach()` on an empty listener or a listener that owns
  heap callback state returns `SW_E_INVALID_OPERATION` and retains ownership so state can
  never leak. Detached listeners can be unregistered later via `Event::Unregister(handle)`
  or left for automatic host purge on extension unload.

#### Callback binding styles

Every `On*` method supports three binding paths:

1. **Stateless lambdas / trivially default-constructible empty functors** — zero heap
   allocations, no indirect dispatch, detachable:
   ```cpp
   auto listener = core.Event().OnStartupServer([]() noexcept {
       std::puts("Server started");
   });
   ```
2. **Compile-time member-function bindings (`OnXxx<&MyExt::Method>(this)`)** — zero heap
   allocations, direct `user_data` dispatch, detachable. Recommended for hot-path events
   (`OnTick`, `OnWorldUpdate`, `OnEntity*`):
   ```cpp
   auto listener = core.Event().OnMapLoad<&MyExt::OnMapLoad>(this);
   ```
3. **Capturing / move-only lambdas, stateful functors, and function pointers** — single heap
   control block with reference-counted re-entrant self-`Reset()` protection (not detachable).

C trampolines automatically elide `try`/`catch` at compile time when the callback is
`noexcept`. Throwing callbacks are caught and reported to `stderr` (interceptable hooks
return `SW_HOOK_CONTINUE`).

#### Scoped enums

- `sw::HookResult` (`sw_hook_result`): `Continue`, `Stop`, `Handled`, `CancelOriginal`.
- `sw::HookMode` (`sw_hook_mode`): `Pre`, `Post`.
- `sw::ClientKind` (`sw_client_kind`): `Player`, `Bot`, `HLTV`.
- `sw::KeyKind` (`sw_key_kind`): `Unknown`, `Mouse1`, `Mouse2`, `Space`, `Ctrl`, `W`, `A`,
  `S`, `D`, `E`, `Esc`, `R`, `Alt`, `Shift`, `Weapon1`, `Weapon2`, `Grenade1`, `Grenade2`,
  `Tab`, `F`.

#### Event methods

| Method | Callback signature | Notes |
| --- | --- | --- |
| `OnTick` | `void(bool simulating, bool first_tick, bool last_tick)` | Hot path; not invoked during hibernation |
| `OnWorldUpdate` | `void(bool simulating)` | Hot path; includes hibernation |
| `OnStartupServer` | `void()` | Network game server session startup |
| `OnMapLoad` | `void(std::string_view map_name)` | After level load |
| `OnMapUnload` | `void(std::string_view map_name)` | Before level unload |
| `OnSteamAPIActivated` | `void()` | Steamworks API activated |
| `OnPrecacheResource` | `void(sw::EntityResourceManifest* resource_manifest)` | Pass manifest to `AddPrecacheResource` |
| `OnClientConnected` | `sw::HookResult(sw::PlayerSlot, sw::SteamID, std::string_view name, std::string_view network_id)` | Also accepts `void` (`HookResult::Continue`); `Stop`/`CancelOriginal` rejects connection |
| `OnClientConnectionEstablished` | `void(sw::PlayerSlot, sw::SteamID, bool is_fake_player)` | Connection established |
| `OnClientPutInServer` | `void(sw::PlayerSlot, sw::ClientKind)` | Client fully put in server |
| `OnClientDisconnected` | `void(sw::PlayerSlot, std::int32_t reason)` | `reason` is engine `ENetworkDisconnectionReason` |
| `OnClientKeyStateChanged` | `void(sw::PlayerSlot, sw::KeyKind, std::uint32_t raw_button, bool pressed)` | `raw_button` is bit index `0..63` |
| `OnClientVoice` | `void(sw::PlayerSlot)` | Voice packet transmitted |
| `OnClientSettingsChanged` | `void(sw::PlayerSlot)` | Replicated userinfo changed |
| `OnClientSteamAuthorize` | `void(sw::PlayerSlot, sw::SteamID)` | Steam auth succeeded |
| `OnClientSteamAuthorizeFail` | `void(sw::PlayerSlot, sw::SteamID, sw::AuthSessionResponse)` | Steam auth failed or revoked |
| `OnEntityCreated` | `void(sw::EntityInstance* entity)` | Entity allocated |
| `OnEntitySpawned` | `void(sw::EntityInstance* entity)` | Entity finished spawning |
| `OnEntityDeleted` | `void(sw::EntityInstance* entity)` | Before entity deletion |
| `OnEntityParentChanged` | `void(sw::EntityInstance* entity, sw::EntityInstance* new_parent)` | `new_parent` is `nullptr` if detached |
| `OnCommandExecute(sw::HookMode mode, ...)` | `sw::HookResult(std::span<const char* const> argv, std::string_view command_string, sw::Command* command, sw::HookMode mode)` | Also accepts `void`; return value ignored in `HookMode::Post` |
| `OnConVarValueChanged` | `void(std::string_view convar_name, sw::PlayerSlot, std::string_view new_value, std::string_view old_value)` | `player_slot` is `sw::AllPlayers` (`-1`) for server changes |
| `OnConVarCreated` | `void(std::string_view convar_name)` | New ConVar registered |
| `OnConCommandCreated` | `void(std::string_view command_name)` | New ConCommand registered |
| `OnConsoleOutput` | `void(std::string_view message)` | **Async worker thread** — see warning below |

Additional `sw::Event` operations:

- `AddPrecacheResource(sw::EntityResourceManifest* resource_manifest, std::string_view path)` —
  adds a non-empty asset path during `OnPrecacheResource`.
- `Unregister(sw_event_listener listener)` — manually unregisters a raw/detached handle.

> **Thread-safety warning (`OnConsoleOutput`):** Callbacks execute asynchronously on the
> host's dedicated console output worker thread, not the game thread. Synchronize before
> touching game-thread state. Because `sw_event::unregister` does not block waiting for an
> in-flight console dispatch, prefer a stateless lambda or a long-lived member-function
> binding (`OnConsoleOutput<&MyExt::OnConsole>(this)`) over short-lived capturing lambdas
> whose heap state would be freed on manual `Reset()`.

### Entities

`core.Entity()` returns `const sw::Entity&`, split into two tiers:

#### Tier 1 — Hot-path `noexcept` lookups and metadata

All methods validate the host interface and callback pointers safely and return directly
without allocating:

- `IsValid(const sw::EntityInstance* entity) -> bool` (safe for `nullptr` or stale pointers)
- `IsHandleValid(sw::EntityHandle handle) -> bool`
- `GetByHandle<T = sw::EntityInstance>(sw::EntityHandle handle) -> T*`
- `GetByIndex<T = sw::EntityInstance>(std::uint32_t index) -> T*`
- `GetHandle(const sw::EntityInstance* entity) -> sw::EntityHandle` (`sw::InvalidEntityHandle` if invalid)
- `HandleFromPacked(std::uint32_t packed_handle) -> sw::EntityHandle`
- `HandleToPacked(sw::EntityHandle handle) -> std::uint32_t` (`sw::InvalidPackedEntityHandle` if invalid)
- `GetEntitySystem() -> sw::GameEntitySystem*`
- `GetGameRules<T = void>() -> T*`
- `GetIndex(const sw::EntityInstance* entity) -> std::uint32_t` (`sw::InvalidEntityIndex` if invalid)
- `GetDesignerName(const sw::EntityInstance* entity) -> std::optional<std::string_view>` (`std::nullopt` if invalid; `""` if unset)
- `GetName(const sw::EntityInstance* entity) -> std::optional<std::string_view>` (`std::nullopt` if invalid; `""` if unnamed)

#### Tier 2 — Iteration, lifecycle, and transmit filtering (`sw::Result<...>`)

- **Range iterators (`sw::EntityIter<T>`, `sw::EntityHandleIter`)**:
  - `Iter<T = sw::EntityInstance>(std::string_view designer_pattern = {}) -> Result<EntityIter<T>>`
  - `IterHandles(std::string_view designer_pattern = {}) -> Result<EntityHandleIter>`
  - Both are move-only C++23 `std::ranges::input_range`s exposing `begin()`/`end()`,
    `Next()`, `NextBatch(std::span<...>)`, `Reset()`, and `explicit operator bool()`.
  - Empty or `"*"` patterns perform **zero heap allocations**. Non-empty patterns are copied
    into a move-stable owned buffer so moving the iterator never invalidates the host cursor.
- **Zero-allocation stack-batched visitors (`ForEach`, `ForEachHandle`)**:
  - `ForEach<T = sw::EntityInstance, std::size_t BatchSize = 64>([designer_pattern,] fn)`
  - `ForEachHandle<std::size_t BatchSize = 64>([designer_pattern,] fn)`
  - Uses a stack `char[128]` pattern buffer (falling back to `std::string` only for patterns
    `>= 128` bytes), a stack `sw_entity_iter`, and a stack `std::array` batch via
    `iter_next_batch` / `iter_next_handle_batch`. Callbacks may return `void` or `bool`
    (returning `false` stops iteration early).
- **Lifecycle & transmit**:
  - `CreateByName<T = sw::EntityInstance>(std::string_view designer_name, std::int32_t forced_index = -1) -> Result<T*>`
  - `Spawn(sw::EntityInstance* entity, sw::EntityKeyValues* key_values = nullptr) -> Result<void>`
  - `Despawn(sw::EntityInstance* entity) -> Result<void>`
  - `SetTransmitState(const sw::EntityInstance* entity, sw::PlayerSlot player_slot, bool transmitting) -> Result<void>`
  - `SetTransmitStateForAll(const sw::EntityInstance* entity, bool transmitting) -> Result<void>`
  - `IsTransmitting(const sw::EntityInstance* entity, sw::PlayerSlot player_slot) -> Result<bool>`

Sentinel constants in `namespace sw`: `InvalidEntityIndex`, `InvalidPackedEntityHandle`,
`InvalidEntityHandle`, and `AllPlayers`.

### Using alliedmodders/s2sdk (`USE_AM_S2SDK`)

Define `USE_AM_S2SDK` before including `<swiftlys2/sdk.hpp>` (or via compiler flags) to
switch C++ SDK types from standalone primitives/`void*` to native types from
[`alliedmodders/s2sdk`](https://github.com/alliedmodders/s2sdk) with zero cast overhead.

- **Macro semantics**: `types.hpp` normalizes `USE_AM_S2SDK` into `SW_USE_AM_S2SDK`:
  - Undefined or defined to `0` (`-DUSE_AM_S2SDK=0`) -> `SW_USE_AM_S2SDK == 0` (standalone).
  - Defined empty (`#define USE_AM_S2SDK`) or nonzero (`-DUSE_AM_S2SDK`, `-DUSE_AM_S2SDK=1`) -> `SW_USE_AM_S2SDK == 1`.
- **Scope**: Affects C++ SDK headers (`cpp/include/swiftlys2/`) only; `sw_extension.h`
  always stays pure C11.

| C++ SDK alias (`namespace sw`) | Default (`SW_USE_AM_S2SDK == 0`) | With `USE_AM_S2SDK` (`SW_USE_AM_S2SDK == 1`) | How provided under `USE_AM_S2SDK` |
| --- | --- | --- | --- |
| `sw::EntityInstance` | `void` | `::CEntityInstance` | Forward-declared (`class CEntityInstance;`) |
| `sw::EntityKeyValues` | `void` | `::CEntityKeyValues` | Forward-declared (`class CEntityKeyValues;`) |
| `sw::GameEntitySystem` | `void` | `::CGameEntitySystem` | Forward-declared (`class CGameEntitySystem;`) |
| `sw::EntityResourceManifest` | `void` | `::IEntityResourceManifest` | Forward-declared (`class IEntityResourceManifest;`) |
| `sw::Command` | `void` | `::CCommand` | Forward-declared (`class CCommand;`) |
| `sw::EntityHandle` | `sw_entity_handle` (`std::uint32_t`) | `::CEntityHandle` | `#include <entityhandle.h>` |
| `sw::PlayerSlot` | `std::int32_t` | `::CPlayerSlot` | `#include <playerslot.h>` |
| `sw::SteamID` | `std::uint64_t` | `::CSteamID` | `#include <steam/steamclientpublic.h>` |
| `sw::AuthSessionResponse` | `std::int32_t` | `::EAuthSessionResponse` | `#include <steam/steamclientpublic.h>` |

Design details and caveats:

- **Pointer types are forward-declared, not `#include`d**: `entity2/entitysystem.h`,
  `entity2/entitykeyvalues.h`, and `gameentitysystem.h` in `alliedmodders/s2sdk` transitively
  require protobuf-generated `network_connection.pb.h`. Forward-declaring them avoids forcing
  protobuf codegen while giving you exact `::CEntityInstance*`, `::CEntityKeyValues*`,
  `::CGameEntitySystem*`, `::IEntityResourceManifest*`, and `::CCommand*` pointers that merge
  seamlessly when your translation unit includes the full `s2sdk` headers.
- **Types intentionally kept as base types**:
  - `ENetworkDisconnectionReason` (`OnClientDisconnected`'s `reason` parameter) stays
    `std::int32_t` because `alliedmodders/s2sdk` only defines it in `common/network_connection.proto`
    (`network_connection.pb.h`, generated via `protoc`).
  - `CCSGameRules` (`Entity::GetGameRules<T = void>()`) defaults to `void*` because
    `alliedmodders/s2sdk` does not define game-DLL schema classes; pass your own schema type
    explicitly via `core.Entity().GetGameRules<CCSGameRules>()`.
- **Warning guards and `_GLIBCXX_USE_CXX11_ABI=0`**: `types.hpp` wraps its three `s2sdk`
  includes in GCC/Clang/MSVC diagnostic guards so consumers compiling with
  `-Wall -Wextra -Werror` stay clean. Because `swiftlys2::cpp` is header-only and crosses
  the host boundary using C types only, compiling with `_GLIBCXX_USE_CXX11_ABI=0` on Linux
  (to match `tier0` / `libprotobuf` in `alliedmodders/s2sdk`) is ABI-safe.
- **Constants**: `sw::InvalidEntityHandle` and `sw::AllPlayers` are `inline const` under
  `USE_AM_S2SDK` (because `CEntityHandle` and `CPlayerSlot` constructors in `s2sdk` are not
  `constexpr`) and `inline constexpr` without `USE_AM_S2SDK`.

#### CMake integration with `alliedmodders/s2sdk`

```cmake
add_subdirectory(swiftlys2-extension-sdk)

add_library(my_extension MODULE src/main.cpp)
target_link_libraries(my_extension PRIVATE swiftlys2::cpp)
target_include_directories(my_extension PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/s2sdk/public"
    "${CMAKE_CURRENT_SOURCE_DIR}/s2sdk/public/tier0"
    "${CMAKE_CURRENT_SOURCE_DIR}/s2sdk/public/tier1"
    "${CMAKE_CURRENT_SOURCE_DIR}/s2sdk/public/entity2"
    "${CMAKE_CURRENT_SOURCE_DIR}/s2sdk/game/shared")
target_compile_definitions(my_extension PRIVATE USE_AM_S2SDK X64BITS PLATFORM_64BITS)
if(MSVC)
    target_compile_definitions(my_extension PRIVATE
        COMPILER_MSVC COMPILER_MSVC64 WIN32 WIN64 _ITERATOR_DEBUG_LEVEL=0)
else()
    target_compile_definitions(my_extension PRIVATE
        COMPILER_GCC _LINUX LINUX POSIX GNUC _GLIBCXX_USE_CXX11_ABI=0
        _finite=finite stricmp=strcasecmp _stricmp=strcasecmp
        strnicmp=strncasecmp _strnicmp=strncasecmp strcmpi=strcasecmp
        _vsnprintf=vsnprintf _alloca=alloca)
endif()
set_target_properties(my_extension PROPERTIES PREFIX "" CXX_EXTENSIONS OFF)
```

This repository also includes `alliedmodders/s2sdk` (`cs2` branch) as a git submodule at
`vendor/s2sdk` for building and running the standalone `USE_AM_S2SDK` test suite
(`sdk-tests-am-s2sdk`). Consumers that only link `swiftlys2::c` or `swiftlys2::cpp` with
tests disabled do not need the submodule initialized.

#### Xmake integration with `alliedmodders/s2sdk`

```lua
includes("swiftlys2-extension-sdk")

target("my_extension")
    set_kind("shared")
    set_filename("my_extension" .. (is_plat("windows") and ".dll" or ".so"))
    add_files("src/*.cpp")
    add_deps("swiftlys2-cpp")
    add_defines("USE_AM_S2SDK", "X64BITS", "PLATFORM_64BITS")
    add_includedirs("s2sdk/public", "s2sdk/public/tier0", "s2sdk/public/tier1",
                    "s2sdk/public/entity2", "s2sdk/game/shared")
    if is_plat("windows") then
        add_defines("COMPILER_MSVC", "COMPILER_MSVC64", "WIN32", "WIN64", "_ITERATOR_DEBUG_LEVEL=0")
    else
        add_defines("COMPILER_GCC", "_LINUX", "LINUX", "POSIX", "GNUC", "_GLIBCXX_USE_CXX11_ABI=0",
                    "_finite=finite", "stricmp=strcasecmp", "_stricmp=strcasecmp",
                    "strnicmp=strncasecmp", "_strnicmp=strncasecmp", "strcmpi=strcasecmp",
                    "_vsnprintf=vsnprintf", "_alloca=alloca")
    end
```

### Error handling

Fallible operations return `sw::Result<T>` (`std::expected<T, sw::Error>`).
Use `result.error().code()` for the `sw_status` and `result.error().msg()` for
the detailed diagnostic string. Host failures preserve their original status,
including unknown codes. Local argument validation uses `SW_E_INVALID_ARG`;
other local failures, including unavailable interfaces or callbacks, use
`SW_E_FAILED`. Status meanings still depend on the operation: for example,
`SW_E_INVALID_ARG` can also mean a requested key does not exist.

Propagate errors with `return std::unexpected(result.error());`, or create one:

```cpp
return std::unexpected(sw::Error(SW_E_FAILED, "Required service is unavailable"));
```

`OnLoad` errors are logged and reported as `SW_E_FAILED` by the C entry point.

### Lifecycle

`Extension` does not store or expose a core member. If `OnAllExtensionsLoaded()`,
`OnUnload()`, event callbacks, or member destructors need the APIs, save your own
`sw::Core` copy, for example in a `std::optional<sw::Core>`. Declare `core_` before RAII
handle members (`sw::AddressHook`, `sw::VTableHook`, `sw::EventListener`) so those handles
are released while `core_` is still intact. Do not retain a pointer or reference to the
`OnLoad` parameter. Copying the view does not copy or own the host interfaces or extend
their lifetime. The APIs remain valid during `OnUnload()` and extension destruction,
including after a failed or throwing `OnLoad`, and must not be used after unload. Save the
view before initialization work that may fail if cleanup will need it.

`OnAllExtensionsLoaded()` and `OnUnload()` take no arguments. If initialization
fails before `OnLoad` begins, only destruction runs and no core view has been
supplied. Host APIs are unavailable in constructors and metadata getters.
Extensions cannot be copied or moved.

### Naming

C++ types, scoped enums, enumerators, constants, and public functions use PascalCase.
Parameters and local variables use snake_case; internal members use snake_case with a
trailing underscore. `sw::Error` uses the accessors `code()` and `msg()`.
The C ABI keeps its existing names.
