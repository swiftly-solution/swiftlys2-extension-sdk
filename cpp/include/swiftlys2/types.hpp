#pragma once

#include <swiftlys2/sw_extension.h>

#include <cstdint>
#include <cstdio>
#include <type_traits>

/**
 * @brief Normalized boolean macro (`0` or `1`) reflecting `USE_AM_S2SDK`.
 *
 * Evaluates to `0` when `USE_AM_S2SDK` is undefined or defined to `0`, and `1`
 * when defined empty (`#define USE_AM_S2SDK`) or to any nonzero integer value.
 */
#if !defined(USE_AM_S2SDK)
    #define SW_USE_AM_S2SDK 0
#elif (USE_AM_S2SDK + 0) != 0
    #define SW_USE_AM_S2SDK 1
#elif (~(~USE_AM_S2SDK + 0) == 0) && (~(~USE_AM_S2SDK + 1) == 1)
    #define SW_USE_AM_S2SDK 1
#else
    #define SW_USE_AM_S2SDK 0
#endif

#if SW_USE_AM_S2SDK

class CEntityInstance;
class CEntityKeyValues;
class CGameEntitySystem;
class IEntityResourceManifest;
class CCommand;

#if defined(__clang__)
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wignored-qualifiers"
    #pragma clang diagnostic ignored "-Wunused-parameter"
    #pragma clang diagnostic ignored "-Wdeprecated-copy"
    #pragma clang diagnostic ignored "-Wpedantic"
    #pragma clang diagnostic ignored "-Wnon-virtual-dtor"
    #pragma clang diagnostic ignored "-Woverloaded-virtual"
    #pragma clang diagnostic ignored "-Wunknown-pragmas"
#elif defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wignored-qualifiers"
    #pragma GCC diagnostic ignored "-Wunused-parameter"
    #pragma GCC diagnostic ignored "-Wdeprecated-copy"
    #pragma GCC diagnostic ignored "-Wpedantic"
    #pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
    #pragma GCC diagnostic ignored "-Woverloaded-virtual"
    #pragma GCC diagnostic ignored "-Wunknown-pragmas"
#elif defined(_MSC_VER)
    #pragma warning(push, 0)
#endif

#include <entityhandle.h>
#include <playerslot.h>
#include <steam/steamclientpublic.h>

#if defined(__clang__)
    #pragma clang diagnostic pop
#elif defined(__GNUC__)
    #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
    #pragma warning(pop)
#endif

#endif // SW_USE_AM_S2SDK

namespace sw {

#if SW_USE_AM_S2SDK

/** @brief Source 2 entity instance type (`::CEntityInstance` from alliedmodders/s2sdk). */
using EntityInstance = ::CEntityInstance;
/** @brief Source 2 entity spawn key-values type (`::CEntityKeyValues` from alliedmodders/s2sdk). */
using EntityKeyValues = ::CEntityKeyValues;
/** @brief Source 2 game entity system type (`::CGameEntitySystem` from alliedmodders/s2sdk). */
using GameEntitySystem = ::CGameEntitySystem;
/** @brief Source 2 precache resource manifest interface (`::IEntityResourceManifest` from alliedmodders/s2sdk). */
using EntityResourceManifest = ::IEntityResourceManifest;
/** @brief Source 2 tokenized console command type (`::CCommand` from alliedmodders/s2sdk). */
using Command = ::CCommand;

/** @brief 32-bit entity reference handle (`::CEntityHandle` from alliedmodders/s2sdk). */
using EntityHandle = ::CEntityHandle;
/** @brief Zero-based player slot wrapper (`::CPlayerSlot` from alliedmodders/s2sdk). */
using PlayerSlot = ::CPlayerSlot;
/** @brief 64-bit Steam identifier (`::CSteamID` from alliedmodders/s2sdk). */
using SteamID = ::CSteamID;
/** @brief Steam authentication session response (`::EAuthSessionResponse` from alliedmodders/s2sdk). */
using AuthSessionResponse = ::EAuthSessionResponse;

static_assert(sizeof(EntityHandle) == sizeof(sw_entity_handle),
    "CEntityHandle size must match sw_entity_handle (4 bytes).");
static_assert(alignof(EntityHandle) == alignof(sw_entity_handle),
    "CEntityHandle alignment must match sw_entity_handle (4 bytes).");
static_assert(std::is_trivially_copyable_v<EntityHandle>,
    "CEntityHandle must be trivially copyable for C ABI interop.");
static_assert(std::is_standard_layout_v<EntityHandle>,
    "CEntityHandle must be standard-layout for C ABI interop.");

static_assert(sizeof(PlayerSlot) == sizeof(std::int32_t),
    "CPlayerSlot size must match int32_t (4 bytes).");
static_assert(alignof(PlayerSlot) == alignof(std::int32_t),
    "CPlayerSlot alignment must match int32_t (4 bytes).");
static_assert(std::is_trivially_copyable_v<PlayerSlot>,
    "CPlayerSlot must be trivially copyable for C ABI interop.");
static_assert(std::is_standard_layout_v<PlayerSlot>,
    "CPlayerSlot must be standard-layout for C ABI interop.");

static_assert(sizeof(SteamID) == sizeof(std::uint64_t),
    "CSteamID size must match uint64_t (8 bytes).");
static_assert(std::is_trivially_copyable_v<SteamID>,
    "CSteamID must be trivially copyable for C ABI interop.");
static_assert(std::is_standard_layout_v<SteamID>,
    "CSteamID must be standard-layout for C ABI interop.");

static_assert(std::is_enum_v<AuthSessionResponse>,
    "EAuthSessionResponse must be an enum type.");
static_assert(sizeof(AuthSessionResponse) == sizeof(std::int32_t),
    "EAuthSessionResponse size must match int32_t (4 bytes).");

#else // !SW_USE_AM_S2SDK

/** @brief Opaque entity instance pointee type (`void` without `USE_AM_S2SDK`). */
using EntityInstance = void;
/** @brief Opaque entity spawn key-values pointee type (`void` without `USE_AM_S2SDK`). */
using EntityKeyValues = void;
/** @brief Opaque game entity system pointee type (`void` without `USE_AM_S2SDK`). */
using GameEntitySystem = void;
/** @brief Opaque resource manifest pointee type (`void` without `USE_AM_S2SDK`). */
using EntityResourceManifest = void;
/** @brief Opaque console command pointee type (`void` without `USE_AM_S2SDK`). */
using Command = void;

/** @brief Raw 32-bit Source 2 entity reference handle (`sw_entity_handle`). */
using EntityHandle = sw_entity_handle;
/** @brief Zero-based player slot index (`std::int32_t`). */
using PlayerSlot = std::int32_t;
/** @brief 64-bit Steam identifier (`std::uint64_t`). */
using SteamID = std::uint64_t;
/** @brief Steam authentication session response code (`std::int32_t`). */
using AuthSessionResponse = std::int32_t;

#endif // SW_USE_AM_S2SDK

/** @brief Sentinel value representing an invalid entity slot index. */
inline constexpr std::uint32_t InvalidEntityIndex = SW_INVALID_ENTITY_INDEX;

/** @brief Sentinel value representing an invalid 24-bit network-packed entity handle. */
inline constexpr std::uint32_t InvalidPackedEntityHandle = SW_INVALID_PACKED_ENTITY_HANDLE;

#if SW_USE_AM_S2SDK

/** @brief Sentinel value representing an invalid `EntityHandle`. */
inline const EntityHandle InvalidEntityHandle{SW_INVALID_ENTITY_HANDLE};

/** @brief Sentinel `PlayerSlot` value targeting all connected players (e.g. transmit state). */
inline const PlayerSlot AllPlayers{SW_ALL_PLAYERS};

#else // !SW_USE_AM_S2SDK

/** @brief Sentinel value representing an invalid `EntityHandle`. */
inline constexpr EntityHandle InvalidEntityHandle = SW_INVALID_ENTITY_HANDLE;

/** @brief Sentinel `PlayerSlot` value targeting all connected players (e.g. transmit state). */
inline constexpr PlayerSlot AllPlayers = SW_ALL_PLAYERS;

#endif // SW_USE_AM_S2SDK

namespace detail {

/** @brief Report an exception or fatal SDK diagnostic to stderr without throwing. */
inline void report_exception(const char* phase, const char* message) noexcept
{
    std::fprintf(stderr, "SwiftlyS2 Extension SDK: %s: %s\n", phase, message);
}

#if SW_USE_AM_S2SDK

/** @brief Convert `sw::EntityHandle` to the C ABI `sw_entity_handle`. */
inline sw_entity_handle to_raw_entity_handle(EntityHandle handle) noexcept
{
    return static_cast<sw_entity_handle>(handle.ToInt());
}

/** @brief Convert a C ABI `sw_entity_handle` to `sw::EntityHandle`. */
inline EntityHandle from_raw_entity_handle(sw_entity_handle raw) noexcept
{
    return ::CEntityHandle(static_cast<::uint32>(raw));
}

/** @brief Convert `sw::PlayerSlot` to the C ABI `int32_t` slot index. */
inline std::int32_t to_raw_player_slot(PlayerSlot slot) noexcept
{
    return static_cast<std::int32_t>(slot.Get());
}

/** @brief Convert a C ABI `int32_t` slot index to `sw::PlayerSlot`. */
inline PlayerSlot from_raw_player_slot(std::int32_t raw) noexcept
{
    return ::CPlayerSlot(static_cast<int>(raw));
}

/** @brief Convert `sw::SteamID` to the C ABI 64-bit SteamID integer. */
inline std::uint64_t to_raw_steam_id(SteamID id) noexcept
{
    return static_cast<std::uint64_t>(id.ConvertToUint64());
}

/** @brief Convert a C ABI 64-bit SteamID integer to `sw::SteamID`. */
inline SteamID from_raw_steam_id(std::uint64_t raw) noexcept
{
    // Cast explicitly to Valve's ::uint64 (unsigned long long on LP64) to avoid
    // ambiguous overload resolution with CSteamID(uint32) / CSteamID(int32).
    return ::CSteamID(static_cast<::uint64>(raw));
}

/** @brief Convert `sw::AuthSessionResponse` to the C ABI `int32_t` code. */
inline std::int32_t to_raw_auth_session_response(AuthSessionResponse r) noexcept
{
    return static_cast<std::int32_t>(r);
}

/** @brief Convert a C ABI `int32_t` code to `sw::AuthSessionResponse`. */
inline AuthSessionResponse from_raw_auth_session_response(std::int32_t raw) noexcept
{
    return static_cast<::EAuthSessionResponse>(raw);
}

#else // !SW_USE_AM_S2SDK

/** @brief Convert `sw::EntityHandle` to the C ABI `sw_entity_handle`. */
inline constexpr sw_entity_handle to_raw_entity_handle(EntityHandle handle) noexcept
{
    return handle;
}

/** @brief Convert a C ABI `sw_entity_handle` to `sw::EntityHandle`. */
inline constexpr EntityHandle from_raw_entity_handle(sw_entity_handle raw) noexcept
{
    return raw;
}

/** @brief Convert `sw::PlayerSlot` to the C ABI `int32_t` slot index. */
inline constexpr std::int32_t to_raw_player_slot(PlayerSlot slot) noexcept
{
    return slot;
}

/** @brief Convert a C ABI `int32_t` slot index to `sw::PlayerSlot`. */
inline constexpr PlayerSlot from_raw_player_slot(std::int32_t raw) noexcept
{
    return raw;
}

/** @brief Convert `sw::SteamID` to the C ABI 64-bit SteamID integer. */
inline constexpr std::uint64_t to_raw_steam_id(SteamID id) noexcept
{
    return id;
}

/** @brief Convert a C ABI 64-bit SteamID integer to `sw::SteamID`. */
inline constexpr SteamID from_raw_steam_id(std::uint64_t raw) noexcept
{
    return raw;
}

/** @brief Convert `sw::AuthSessionResponse` to the C ABI `int32_t` code. */
inline constexpr std::int32_t to_raw_auth_session_response(AuthSessionResponse r) noexcept
{
    return r;
}

/** @brief Convert a C ABI `int32_t` code to `sw::AuthSessionResponse`. */
inline constexpr AuthSessionResponse from_raw_auth_session_response(std::int32_t raw) noexcept
{
    return raw;
}

#endif // SW_USE_AM_S2SDK

} // namespace detail
} // namespace sw
