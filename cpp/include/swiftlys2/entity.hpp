#pragma once

#include <swiftlys2/result.hpp>
#include <swiftlys2/types.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace sw {

class Entity;

namespace detail {

struct EntityIterInit {
    sw_entity_iter raw{};
    std::unique_ptr<char[]> owned_pattern;
};

/**
 * @brief Initialize a raw host entity iterator with move-stable pattern storage.
 * @note Passes nullptr for empty or "*" patterns to avoid any heap allocation.
 * For all other patterns, allocates a move-stable NUL-terminated buffer because
 * the host stores the pattern pointer inside sw_entity_iter without copying.
 */
inline Result<EntityIterInit> init_entity_iter(
    const sw_entity* api, std::string_view designer_pattern, std::string_view operation)
{
    if (!api || !api->iter_init)
        return fail(SW_E_FAILED,
            std::string(operation) + ": entity interface or iter_init callback is unavailable");

    EntityIterInit result{};
    const char* pattern_ptr = nullptr;
    if (!designer_pattern.empty() && designer_pattern != "*") {
        if (designer_pattern.find('\0') != std::string_view::npos)
            return fail(SW_E_INVALID_ARG,
                std::string(operation) + ": designer_pattern: embedded NUL is not allowed");
        result.owned_pattern.reset(new (std::nothrow) char[designer_pattern.size() + 1]);
        if (!result.owned_pattern)
            return fail(SW_E_FAILED,
                std::string(operation) + ": failed to allocate storage for designer_pattern");
        std::memcpy(result.owned_pattern.get(), designer_pattern.data(), designer_pattern.size());
        result.owned_pattern[designer_pattern.size()] = '\0';
        pattern_ptr = result.owned_pattern.get();
    }

    const auto status = api->iter_init(api, &result.raw, pattern_ptr);
    if (status != SW_OK)
        return fail(status, operation, "entity interface, iterator storage, or designer_pattern is invalid");
    return result;
}

} // namespace detail

/**
 * @brief Move-only range and cursor over live entity pointers.
 * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
 * @note Owns no host resources and may stop iterating at any point without cleanup.
 * Pattern storage, when needed, is heap-allocated at a move-stable address so moving
 * this object never invalidates the underlying sw_entity_iter state.
 * @see sw_entity_iter
 */
template<class T = EntityInstance>
class EntityIter {
    static_assert(sizeof(T*) == sizeof(void*) && alignof(T*) == alignof(void*),
                  "Entity pointer type must match void* ABI layout.");
public:
    /** @brief Single-pass C++23 input iterator yielding matching entity pointers. */
    class Iterator {
    public:
        using iterator_concept = std::input_iterator_tag;
        using value_type = T*;
        using difference_type = std::ptrdiff_t;

        /** @brief Construct an exhausted iterator. */
        Iterator() noexcept = default;

        /** @brief Return the current entity pointer. */
        [[nodiscard]] T* operator*() const noexcept { return current_; }

        /** @brief Advance to the next matching entity. */
        Iterator& operator++() noexcept
        {
            current_ = owner_ ? owner_->Next() : nullptr;
            return *this;
        }

        /** @brief Post-increment single-pass advance. */
        void operator++(int) noexcept { ++(*this); }

        /** @brief True when iteration has reached the end sentinel. */
        [[nodiscard]] friend bool operator==(const Iterator& it, std::default_sentinel_t) noexcept
        {
            return it.current_ == nullptr;
        }

    private:
        friend class EntityIter;
        Iterator(EntityIter* owner, T* current) noexcept
            : owner_(owner), current_(current) {}

        EntityIter* owner_ = nullptr;
        T* current_ = nullptr;
    };

    /** @brief Construct an empty, inactive iterator. */
    EntityIter() noexcept = default;
    ~EntityIter() noexcept = default;

    EntityIter(const EntityIter&) = delete;
    EntityIter& operator=(const EntityIter&) = delete;

    /** @brief Transfer iterator state and move-stable pattern ownership; leaves source empty. */
    EntityIter(EntityIter&& other) noexcept
        : api_(std::exchange(other.api_, nullptr)),
          raw_(other.raw_),
          owned_pattern_(std::move(other.owned_pattern_)) {}

    /** @brief Replace iterator state by moving from the source; leaves source empty. */
    EntityIter& operator=(EntityIter&& other) noexcept
    {
        if (this != &other) {
            api_ = std::exchange(other.api_, nullptr);
            raw_ = other.raw_;
            owned_pattern_ = std::move(other.owned_pattern_);
        }
        return *this;
    }

    /** @brief Whether this object holds an initialized iterator bound to a host interface. */
    [[nodiscard]] explicit operator bool() const noexcept { return api_ != nullptr; }

    /**
     * @brief Rewind this iterator back to its starting position.
     * @return Success, or a detailed error if the iterator is empty or the entity system is inactive.
     * @see sw_entity::iter_reset
     */
    [[nodiscard]] Result<void> Reset()
    {
        if (!api_ || !api_->iter_reset)
            return detail::fail(SW_E_FAILED,
                "entity.iter_reset: entity interface or iter_reset callback is unavailable");
        const auto status = api_->iter_reset(api_, &raw_);
        return detail::check(status, "entity.iter_reset",
            "entity interface or iterator storage is null, or iterator was not initialized");
    }

    /**
     * @brief Advance the iterator and return the next matching live entity pointer.
     * @return Matching entity pointer, or nullptr when exhausted or inactive.
     * @see sw_entity::iter_next
     */
    [[nodiscard]] T* Next() noexcept
    {
        if (!api_ || !api_->iter_next)
            return nullptr;
        return static_cast<T*>(api_->iter_next(api_, &raw_));
    }

    /**
     * @brief Advance the iterator and fill up to out.size() matching live entity pointers.
     * @param out Destination span for entity pointers.
     * @return Number of pointers written (0 when exhausted, empty, or inactive).
     * @see sw_entity::iter_next_batch
     */
    [[nodiscard]] std::uint32_t NextBatch(std::span<T*> out) noexcept
    {
        if (!api_ || !api_->iter_next_batch || out.empty())
            return 0;
        constexpr auto max_capacity = (std::numeric_limits<std::uint32_t>::max)();
        const auto capacity = out.size() > max_capacity
            ? max_capacity
            : static_cast<std::uint32_t>(out.size());
        return api_->iter_next_batch(
            api_, &raw_, static_cast<sw_ptr_out>(out.data()), capacity);
    }

    /** @brief Begin single-pass range iteration by advancing to the first matching entity. */
    [[nodiscard]] Iterator begin() noexcept { return Iterator(this, Next()); }
    /** @brief End sentinel for single-pass range iteration. */
    [[nodiscard]] std::default_sentinel_t end() const noexcept { return std::default_sentinel; }

private:
    friend class Entity;
    EntityIter(const sw_entity* api, sw_entity_iter raw, std::unique_ptr<char[]> owned_pattern) noexcept
        : api_(api), raw_(raw), owned_pattern_(std::move(owned_pattern)) {}

    const sw_entity* api_ = nullptr;
    sw_entity_iter raw_{};
    std::unique_ptr<char[]> owned_pattern_;
};

/**
 * @brief Move-only range and cursor over live entity handles.
 * @note Owns no host resources and may stop iterating at any point without cleanup.
 * Pattern storage, when needed, is heap-allocated at a move-stable address so moving
 * this object never invalidates the underlying sw_entity_iter state.
 * @see sw_entity_iter
 */
class EntityHandleIter {
public:
    /** @brief Single-pass C++23 input iterator yielding matching entity handles. */
    class Iterator {
    public:
        using iterator_concept = std::input_iterator_tag;
        using value_type = EntityHandle;
        using difference_type = std::ptrdiff_t;

        /** @brief Construct an exhausted iterator. */
        Iterator() noexcept = default;

        /** @brief Return the current entity handle. */
        [[nodiscard]] EntityHandle operator*() const noexcept
        {
            return detail::from_raw_entity_handle(current_raw_);
        }

        /** @brief Advance to the next matching entity handle. */
        Iterator& operator++() noexcept
        {
            current_raw_ = owner_ ? owner_->next_raw() : SW_INVALID_ENTITY_HANDLE;
            return *this;
        }

        /** @brief Post-increment single-pass advance. */
        void operator++(int) noexcept { ++(*this); }

        /** @brief True when iteration has reached the end sentinel. */
        [[nodiscard]] friend bool operator==(const Iterator& it, std::default_sentinel_t) noexcept
        {
            return it.current_raw_ == SW_INVALID_ENTITY_HANDLE;
        }

    private:
        friend class EntityHandleIter;
        Iterator(EntityHandleIter* owner, sw_entity_handle current_raw) noexcept
            : owner_(owner), current_raw_(current_raw) {}

        EntityHandleIter* owner_ = nullptr;
        sw_entity_handle current_raw_ = SW_INVALID_ENTITY_HANDLE;
    };

    /** @brief Construct an empty, inactive handle iterator. */
    EntityHandleIter() noexcept = default;
    ~EntityHandleIter() noexcept = default;

    EntityHandleIter(const EntityHandleIter&) = delete;
    EntityHandleIter& operator=(const EntityHandleIter&) = delete;

    /** @brief Transfer iterator state and move-stable pattern ownership; leaves source empty. */
    EntityHandleIter(EntityHandleIter&& other) noexcept
        : api_(std::exchange(other.api_, nullptr)),
          raw_(other.raw_),
          owned_pattern_(std::move(other.owned_pattern_)) {}

    /** @brief Replace iterator state by moving from the source; leaves source empty. */
    EntityHandleIter& operator=(EntityHandleIter&& other) noexcept
    {
        if (this != &other) {
            api_ = std::exchange(other.api_, nullptr);
            raw_ = other.raw_;
            owned_pattern_ = std::move(other.owned_pattern_);
        }
        return *this;
    }

    /** @brief Whether this object holds an initialized iterator bound to a host interface. */
    [[nodiscard]] explicit operator bool() const noexcept { return api_ != nullptr; }

    /**
     * @brief Rewind this iterator back to its starting position.
     * @return Success, or a detailed error if the iterator is empty or the entity system is inactive.
     * @see sw_entity::iter_reset
     */
    [[nodiscard]] Result<void> Reset()
    {
        if (!api_ || !api_->iter_reset)
            return detail::fail(SW_E_FAILED,
                "entity.iter_reset: entity interface or iter_reset callback is unavailable");
        const auto status = api_->iter_reset(api_, &raw_);
        return detail::check(status, "entity.iter_reset",
            "entity interface or iterator storage is null, or iterator was not initialized");
    }

    /**
     * @brief Advance the iterator and return the next matching live entity handle.
     * @return Live entity handle, or sw::InvalidEntityHandle when exhausted or inactive.
     * @see sw_entity::iter_next_handle
     */
    [[nodiscard]] EntityHandle Next() noexcept
    {
        return detail::from_raw_entity_handle(next_raw());
    }

    /**
     * @brief Advance the iterator and fill up to out.size() matching live entity handles.
     * @param out Destination span for entity handles.
     * @return Number of handles written (0 when exhausted, empty, or inactive).
     * @see sw_entity::iter_next_handle_batch
     */
    [[nodiscard]] std::uint32_t NextBatch(std::span<EntityHandle> out) noexcept
    {
        static_assert(sizeof(EntityHandle) == sizeof(sw_entity_handle) &&
                          alignof(EntityHandle) == alignof(sw_entity_handle) &&
                          std::is_trivially_copyable_v<EntityHandle> &&
                          std::is_standard_layout_v<EntityHandle>,
                      "sw::EntityHandle must match sw_entity_handle ABI layout.");
        if (!api_ || !api_->iter_next_handle_batch || out.empty())
            return 0;
        constexpr auto max_capacity = (std::numeric_limits<std::uint32_t>::max)();
        const auto capacity = out.size() > max_capacity
            ? max_capacity
            : static_cast<std::uint32_t>(out.size());
        return api_->iter_next_handle_batch(
            api_, &raw_, reinterpret_cast<sw_entity_handle*>(out.data()), capacity);
    }

    /** @brief Begin single-pass range iteration by advancing to the first matching handle. */
    [[nodiscard]] Iterator begin() noexcept { return Iterator(this, next_raw()); }
    /** @brief End sentinel for single-pass range iteration. */
    [[nodiscard]] std::default_sentinel_t end() const noexcept { return std::default_sentinel; }

private:
    friend class Entity;
    EntityHandleIter(const sw_entity* api, sw_entity_iter raw, std::unique_ptr<char[]> owned_pattern) noexcept
        : api_(api), raw_(raw), owned_pattern_(std::move(owned_pattern)) {}

    [[nodiscard]] sw_entity_handle next_raw() noexcept
    {
        if (!api_ || !api_->iter_next_handle)
            return SW_INVALID_ENTITY_HANDLE;
        return api_->iter_next_handle(api_, &raw_);
    }

    const sw_entity* api_ = nullptr;
    sw_entity_iter raw_{};
    std::unique_ptr<char[]> owned_pattern_;
};

/**
 * @brief Entity iteration, lookup, metadata, lifecycle, and transmit filtering APIs.
 * @note The underlying interface belongs to the host and must not be freed.
 * Unless noted otherwise, entity iteration, lookup, and lifecycle operations must
 * be called on the game thread after the entity system becomes active.
 * @see sw_entity
 */
class Entity {
public:
    /** @brief Construct an empty view bound to no host interface. */
    Entity() noexcept = default;
    /** @param api Borrowed host entity interface, valid until extension unload. */
    explicit Entity(const sw_entity* api) noexcept : api_(api) {}

    // ==================== Hot-path lookup, validation & metadata ====================

    /**
     * @brief Check whether a raw entity pointer refers to a currently live entity.
     * @param entity Candidate entity address; may be nullptr or stale.
     * @return True if tracked, live, and not marked for deletion; false otherwise.
     * @note Safe to call with arbitrary or freed addresses; never dereferences untracked pointers.
     * @see sw_entity::is_valid
     */
    [[nodiscard]] bool IsValid(const EntityInstance* entity) const noexcept
    {
        if (!api_ || !api_->is_valid)
            return false;
        return api_->is_valid(api_, entity) != 0;
    }

    /**
     * @brief Check whether an entity handle resolves to a currently live entity.
     * @param handle Entity handle to validate.
     * @return True if valid and live (immediately false after Despawn()); false otherwise.
     * @see sw_entity::is_handle_valid
     */
    [[nodiscard]] bool IsHandleValid(EntityHandle handle) const noexcept
    {
        if (!api_ || !api_->is_handle_valid)
            return false;
        return api_->is_handle_valid(api_, detail::to_raw_entity_handle(handle)) != 0;
    }

    /**
     * @brief Resolve an entity handle to its instance pointer in O(1).
     * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
     * @param handle Entity handle to resolve.
     * @return Live entity pointer, or nullptr if invalid or expired.
     * @see sw_entity::get_by_handle
     */
    template<class T = EntityInstance>
    [[nodiscard]] T* GetByHandle(EntityHandle handle) const noexcept
    {
        if (!api_ || !api_->get_by_handle)
            return nullptr;
        return static_cast<T*>(api_->get_by_handle(api_, detail::to_raw_entity_handle(handle)));
    }

    /**
     * @brief Look up a live entity by its slot index (0 .. 32767) in O(1).
     * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
     * @param index Entity slot index.
     * @return Live entity pointer, or nullptr if empty, pending deletion, or out of range.
     * @see sw_entity::get_by_index
     */
    template<class T = EntityInstance>
    [[nodiscard]] T* GetByIndex(std::uint32_t index) const noexcept
    {
        if (!api_ || !api_->get_by_index)
            return nullptr;
        return static_cast<T*>(api_->get_by_index(api_, index));
    }

    /**
     * @brief Obtain the 32-bit reference handle for a live entity pointer.
     * @param entity Live entity pointer.
     * @return Valid handle, or sw::InvalidEntityHandle if entity is invalid or unavailable.
     * @see sw_entity::get_handle
     */
    [[nodiscard]] EntityHandle GetHandle(const EntityInstance* entity) const noexcept
    {
        if (!api_ || !api_->get_handle)
            return InvalidEntityHandle;
        return detail::from_raw_entity_handle(api_->get_handle(api_, entity));
    }

    /**
     * @brief Unpack a 24-bit network/event packed entity handle into a full EntityHandle.
     * @param packed_handle 24-bit packed handle (sw::InvalidPackedEntityHandle denotes invalid).
     * @return Live EntityHandle if index and 10-bit serial match, or sw::InvalidEntityHandle.
     * @see sw_entity::handle_from_packed
     */
    [[nodiscard]] EntityHandle HandleFromPacked(std::uint32_t packed_handle) const noexcept
    {
        if (!api_ || !api_->handle_from_packed)
            return InvalidEntityHandle;
        return detail::from_raw_entity_handle(api_->handle_from_packed(api_, packed_handle));
    }

    /**
     * @brief Pack a live EntityHandle into Source 2's 24-bit network integer format.
     * @param handle Full 32-bit entity handle.
     * @return 24-bit packed handle, or sw::InvalidPackedEntityHandle if invalid or non-networked.
     * @see sw_entity::handle_to_packed
     */
    [[nodiscard]] std::uint32_t HandleToPacked(EntityHandle handle) const noexcept
    {
        if (!api_ || !api_->handle_to_packed)
            return InvalidPackedEntityHandle;
        return api_->handle_to_packed(api_, detail::to_raw_entity_handle(handle));
    }

    /**
     * @brief Return the active CGameEntitySystem pointer, or nullptr if not yet initialized.
     * @return Borrowed engine entity system pointer, or nullptr.
     * @see sw_entity::get_entity_system
     */
    [[nodiscard]] GameEntitySystem* GetEntitySystem() const noexcept
    {
        if (!api_ || !api_->get_entity_system)
            return nullptr;
        return static_cast<GameEntitySystem*>(api_->get_entity_system(api_));
    }

    /**
     * @brief Return the active game rules singleton, or nullptr if no game rules are active.
     * @tparam T Target game rules type (defaults to void).
     * @return Borrowed CCSGameRules pointer cast to T*, or nullptr.
     * @see sw_entity::get_game_rules
     */
    template<class T = void>
    [[nodiscard]] T* GetGameRules() const noexcept
    {
        if (!api_ || !api_->get_game_rules)
            return nullptr;
        return static_cast<T*>(api_->get_game_rules(api_));
    }

    /**
     * @brief Return the slot index (0 .. 32767) of a tracked entity.
     * @param entity Tracked entity pointer.
     * @return Entity slot index, or sw::InvalidEntityIndex if invalid or unavailable.
     * @see sw_entity::get_index
     */
    [[nodiscard]] std::uint32_t GetIndex(const EntityInstance* entity) const noexcept
    {
        if (!api_ || !api_->get_index)
            return InvalidEntityIndex;
        return api_->get_index(api_, entity);
    }

    /**
     * @brief Return the interned designer/class name (e.g. "weapon_ak47") of a tracked entity.
     * @param entity Tracked entity pointer.
     * @return Borrowed string view (empty string if unset), or std::nullopt if entity is invalid.
     * @see sw_entity::get_designer_name
     */
    [[nodiscard]] std::optional<std::string_view> GetDesignerName(const EntityInstance* entity) const noexcept
    {
        if (!api_ || !api_->get_designer_name)
            return std::nullopt;
        const char* name = api_->get_designer_name(api_, entity);
        if (!name)
            return std::nullopt;
        return std::string_view(name);
    }

    /**
     * @brief Return the targetname (m_name) of a tracked entity.
     * @param entity Tracked entity pointer.
     * @return Borrowed string view (empty string if unnamed), or std::nullopt if entity is invalid.
     * @see sw_entity::get_name
     */
    [[nodiscard]] std::optional<std::string_view> GetName(const EntityInstance* entity) const noexcept
    {
        if (!api_ || !api_->get_name)
            return std::nullopt;
        const char* name = api_->get_name(api_, entity);
        if (!name)
            return std::nullopt;
        return std::string_view(name);
    }

    // ==================== Iteration & zero-allocation batch visitors ====================

    /**
     * @brief Create a range/cursor iterating over live entities matching an optional designer pattern.
     * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
     * @param designer_pattern Optional case-sensitive filter: empty or "*" matches all live entities;
     * exact names use O(K) bucket lookup; '*' and '?' wildcards match globs.
     * @return A move-only EntityIter<T>, or a detailed error if the entity system is inactive or args are invalid.
     * @note Performs zero heap allocations when designer_pattern is empty or "*".
     * @see sw_entity::iter_init
     */
    template<class T = EntityInstance>
    [[nodiscard]] Result<EntityIter<T>> Iter(std::string_view designer_pattern = {}) const
    {
        auto initialized = detail::init_entity_iter(api_, designer_pattern, "entity.iter");
        if (!initialized)
            return std::unexpected(initialized.error());
        return EntityIter<T>(api_, initialized->raw, std::move(initialized->owned_pattern));
    }

    /**
     * @brief Create a range/cursor iterating over live entity handles matching an optional designer pattern.
     * @param designer_pattern Optional case-sensitive designer-name filter (empty or "*" matches all).
     * @return A move-only EntityHandleIter, or a detailed error if the entity system is inactive or args are invalid.
     * @note Performs zero heap allocations when designer_pattern is empty or "*".
     * @see sw_entity::iter_init
     */
    [[nodiscard]] Result<EntityHandleIter> IterHandles(std::string_view designer_pattern = {}) const
    {
        auto initialized = detail::init_entity_iter(api_, designer_pattern, "entity.iter_handles");
        if (!initialized)
            return std::unexpected(initialized.error());
        return EntityHandleIter(api_, initialized->raw, std::move(initialized->owned_pattern));
    }

    /**
     * @brief Visit all live entities matching designer_pattern using stack-batched iteration.
     * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
     * @tparam BatchSize Stack batch size passed to sw_entity::iter_next_batch (1 .. UINT32_MAX).
     * @tparam Fn Callable invoked as fn(T*), returning void or a type convertible to bool (false stops early).
     * @param designer_pattern Case-sensitive designer-name filter (empty or "*" matches all).
     * @param fn Visitor callback.
     * @return Success, or an error if the entity system is inactive, interface unavailable, or pattern invalid.
     * @note Performs zero heap allocations for patterns shorter than 128 bytes.
     * @see sw_entity::iter_next_batch
     */
    template<class T = EntityInstance, std::size_t BatchSize = 64, class Fn>
        requires std::invocable<Fn&, T*>
    [[nodiscard]] Result<void> ForEach(std::string_view designer_pattern, Fn&& fn) const
    {
        static_assert(BatchSize > 0 && BatchSize <= (std::numeric_limits<std::uint32_t>::max)(),
                      "Entity::ForEach BatchSize must be between 1 and UINT32_MAX.");
        if (!api_ || !api_->iter_init || !api_->iter_next_batch)
            return detail::fail(SW_E_FAILED,
                "entity.for_each: entity interface, iter_init or iter_next_batch callback is unavailable");

        char stack_pattern[128];
        std::string heap_pattern;
        const char* pattern_ptr = nullptr;
        if (!designer_pattern.empty() && designer_pattern != "*") {
            if (designer_pattern.find('\0') != std::string_view::npos)
                return detail::fail(SW_E_INVALID_ARG,
                    "entity.for_each: designer_pattern: embedded NUL is not allowed");
            if (designer_pattern.size() < sizeof(stack_pattern)) {
                std::memcpy(stack_pattern, designer_pattern.data(), designer_pattern.size());
                stack_pattern[designer_pattern.size()] = '\0';
                pattern_ptr = stack_pattern;
            } else {
                heap_pattern.assign(designer_pattern.data(), designer_pattern.size());
                pattern_ptr = heap_pattern.c_str();
            }
        }

        sw_entity_iter raw{};
        const auto status = api_->iter_init(api_, &raw, pattern_ptr);
        if (status != SW_OK)
            return detail::fail(status, "entity.for_each",
                "entity interface, iterator storage, or designer_pattern is invalid");

        std::array<void*, BatchSize> batch{};
        for (;;) {
            const auto count = api_->iter_next_batch(
                api_, &raw, static_cast<sw_ptr_out>(batch.data()),
                static_cast<std::uint32_t>(BatchSize));
            if (count == 0)
                break;
            const auto limit = count < BatchSize ? count : static_cast<std::uint32_t>(BatchSize);
            for (std::uint32_t i = 0; i < limit; ++i) {
                using Return = std::invoke_result_t<Fn&, T*>;
                if constexpr (std::is_void_v<Return>) {
                    std::invoke(fn, static_cast<T*>(batch[i]));
                } else {
                    static_assert(std::is_convertible_v<Return, bool>,
                                  "Entity::ForEach callback must return void or a type convertible to bool.");
                    if (!static_cast<bool>(std::invoke(fn, static_cast<T*>(batch[i]))))
                        return {};
                }
            }
        }
        return {};
    }

    /**
     * @brief Visit all live entities using stack-batched iteration with zero heap allocations.
     * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
     * @tparam BatchSize Stack batch size passed to sw_entity::iter_next_batch (1 .. UINT32_MAX).
     * @tparam Fn Callable invoked as fn(T*), returning void or bool (false stops early).
     * @param fn Visitor callback.
     * @return Success, or an error if the entity system is inactive or interface unavailable.
     */
    template<class T = EntityInstance, std::size_t BatchSize = 64, class Fn>
        requires std::invocable<Fn&, T*>
    [[nodiscard]] Result<void> ForEach(Fn&& fn) const
    {
        return ForEach<T, BatchSize>(std::string_view{}, std::forward<Fn>(fn));
    }

    /**
     * @brief Visit all live entity handles matching designer_pattern using stack-batched iteration.
     * @tparam BatchSize Stack batch size passed to sw_entity::iter_next_handle_batch (1 .. UINT32_MAX).
     * @tparam Fn Callable invoked as fn(EntityHandle), returning void or bool (false stops early).
     * @param designer_pattern Case-sensitive designer-name filter (empty or "*" matches all).
     * @param fn Visitor callback.
     * @return Success, or an error if the entity system is inactive, interface unavailable, or pattern invalid.
     * @note Performs zero heap allocations for patterns shorter than 128 bytes.
     * @see sw_entity::iter_next_handle_batch
     */
    template<std::size_t BatchSize = 64, class Fn>
        requires std::invocable<Fn&, EntityHandle>
    [[nodiscard]] Result<void> ForEachHandle(std::string_view designer_pattern, Fn&& fn) const
    {
        static_assert(BatchSize > 0 && BatchSize <= (std::numeric_limits<std::uint32_t>::max)(),
                      "Entity::ForEachHandle BatchSize must be between 1 and UINT32_MAX.");
        if (!api_ || !api_->iter_init || !api_->iter_next_handle_batch)
            return detail::fail(SW_E_FAILED,
                "entity.for_each_handle: entity interface, iter_init or iter_next_handle_batch callback is unavailable");

        char stack_pattern[128];
        std::string heap_pattern;
        const char* pattern_ptr = nullptr;
        if (!designer_pattern.empty() && designer_pattern != "*") {
            if (designer_pattern.find('\0') != std::string_view::npos)
                return detail::fail(SW_E_INVALID_ARG,
                    "entity.for_each_handle: designer_pattern: embedded NUL is not allowed");
            if (designer_pattern.size() < sizeof(stack_pattern)) {
                std::memcpy(stack_pattern, designer_pattern.data(), designer_pattern.size());
                stack_pattern[designer_pattern.size()] = '\0';
                pattern_ptr = stack_pattern;
            } else {
                heap_pattern.assign(designer_pattern.data(), designer_pattern.size());
                pattern_ptr = heap_pattern.c_str();
            }
        }

        sw_entity_iter raw{};
        const auto status = api_->iter_init(api_, &raw, pattern_ptr);
        if (status != SW_OK)
            return detail::fail(status, "entity.for_each_handle",
                "entity interface, iterator storage, or designer_pattern is invalid");

        std::array<sw_entity_handle, BatchSize> batch{};
        for (;;) {
            const auto count = api_->iter_next_handle_batch(
                api_, &raw, batch.data(), static_cast<std::uint32_t>(BatchSize));
            if (count == 0)
                break;
            const auto limit = count < BatchSize ? count : static_cast<std::uint32_t>(BatchSize);
            for (std::uint32_t i = 0; i < limit; ++i) {
                using Return = std::invoke_result_t<Fn&, EntityHandle>;
                if constexpr (std::is_void_v<Return>) {
                    std::invoke(fn, detail::from_raw_entity_handle(batch[i]));
                } else {
                    static_assert(std::is_convertible_v<Return, bool>,
                                  "Entity::ForEachHandle callback must return void or a type convertible to bool.");
                    if (!static_cast<bool>(std::invoke(fn, detail::from_raw_entity_handle(batch[i]))))
                        return {};
                }
            }
        }
        return {};
    }

    /**
     * @brief Visit all live entity handles using stack-batched iteration with zero heap allocations.
     * @tparam BatchSize Stack batch size passed to sw_entity::iter_next_handle_batch (1 .. UINT32_MAX).
     * @tparam Fn Callable invoked as fn(EntityHandle), returning void or bool (false stops early).
     * @param fn Visitor callback.
     * @return Success, or an error if the entity system is inactive or interface unavailable.
     */
    template<std::size_t BatchSize = 64, class Fn>
        requires std::invocable<Fn&, EntityHandle>
    [[nodiscard]] Result<void> ForEachHandle(Fn&& fn) const
    {
        return ForEachHandle<BatchSize>(std::string_view{}, std::forward<Fn>(fn));
    }

    // ==================== Lifecycle & network transmit filtering ====================

    /**
     * @brief Allocate an unspawned entity instance by designer name.
     * @tparam T Pointed-to entity type (defaults to sw::EntityInstance).
     * @param designer_name Non-empty designer name (e.g. "weapon_ak47").
     * @param forced_index Requested entity slot index, or -1 for automatic assignment.
     * @return A non-null allocated entity pointer, or a detailed error.
     * @note Call Spawn() to finish spawning. Must be called on the game thread.
     * @see sw_entity::create_by_name
     */
    template<class T = EntityInstance>
    [[nodiscard]] Result<T*> CreateByName(
        std::string_view designer_name, std::int32_t forced_index = -1) const
    {
        if (!api_ || !api_->create_by_name)
            return detail::fail(SW_E_FAILED,
                "entity.create_by_name: entity interface or create_by_name callback is unavailable");
        auto name = detail::c_string(designer_name, "entity.create_by_name: designer_name");
        if (!name)
            return std::unexpected(name.error());
        if (name->empty())
            return detail::fail(SW_E_INVALID_ARG,
                "entity.create_by_name: designer_name must not be empty");
        if (forced_index < -1)
            return detail::fail(SW_E_INVALID_ARG,
                "entity.create_by_name: forced_index must be -1 or non-negative");
        void* entity = nullptr;
        const auto status = api_->create_by_name(api_, name->c_str(), forced_index, &entity);
        if (status == SW_OK && entity)
            return static_cast<T*>(entity);
        const auto operation = "entity.create_by_name('" + *name + "')";
        if (status != SW_OK)
            return detail::fail(status, operation,
                "a required pointer is null, designer_name is empty, or forced_index is invalid",
                "entity creation failed");
        return detail::fail(SW_E_FAILED, operation, {}, "host returned success with a null entity pointer");
    }

    /**
     * @brief Dispatch spawn on an entity created with CreateByName().
     * @param entity Live entity pointer, must not be nullptr.
     * @param key_values Optional CEntityKeyValues spawn parameters, may be nullptr.
     * @return Success, or a detailed error.
     * @note Must be called on the game thread.
     * @see sw_entity::spawn
     */
    [[nodiscard]] Result<void> Spawn(
        EntityInstance* entity, EntityKeyValues* key_values = nullptr) const
    {
        if (!api_ || !api_->spawn)
            return detail::fail(SW_E_FAILED,
                "entity.spawn: entity interface or spawn callback is unavailable");
        if (!entity)
            return detail::fail(SW_E_INVALID_ARG, "entity.spawn: entity is null");
        return detail::check(api_->spawn(api_, entity, key_values), "entity.spawn",
            "entity interface is null, or entity is null or invalid",
            "underlying engine spawn function could not be resolved");
    }

    /**
     * @brief Mark and remove a live entity via UTIL::Remove.
     * @param entity Live entity pointer, must not be nullptr.
     * @return Success, or a detailed error.
     * @note Must be called on the game thread.
     * @see sw_entity::despawn
     */
    [[nodiscard]] Result<void> Despawn(EntityInstance* entity) const
    {
        if (!api_ || !api_->despawn)
            return detail::fail(SW_E_FAILED,
                "entity.despawn: entity interface or despawn callback is unavailable");
        if (!entity)
            return detail::fail(SW_E_INVALID_ARG, "entity.despawn: entity is null");
        return detail::check(api_->despawn(api_, entity), "entity.despawn",
            "entity interface is null, or entity is null or invalid",
            "underlying engine removal function could not be resolved");
    }

    /**
     * @brief Block or allow network transmission of a networked entity (index < 16384) to a player.
     * @param entity Live networked entity pointer, must not be nullptr.
     * @param player_slot Target player slot (0 .. max_players - 1), or sw::AllPlayers.
     * @param transmitting True to allow transmission, false to block it.
     * @return Success, or a detailed error.
     * @see sw_entity::set_transmit_state
     */
    [[nodiscard]] Result<void> SetTransmitState(
        const EntityInstance* entity, PlayerSlot player_slot, bool transmitting) const
    {
        if (!api_ || !api_->set_transmit_state)
            return detail::fail(SW_E_FAILED,
                "entity.set_transmit_state: entity interface or set_transmit_state callback is unavailable");
        if (!entity)
            return detail::fail(SW_E_INVALID_ARG, "entity.set_transmit_state: entity is null");
        return detail::check(
            api_->set_transmit_state(
                api_, entity, detail::to_raw_player_slot(player_slot), transmitting ? 1 : 0),
            "entity.set_transmit_state",
            "entity interface is null, entity is invalid, or player_slot is invalid");
    }

    /**
     * @brief Block or allow network transmission of a networked entity for all connected players.
     * @param entity Live networked entity pointer, must not be nullptr.
     * @param transmitting True to allow transmission, false to block it.
     * @return Success, or a detailed error.
     * @see sw_entity::set_transmit_state
     */
    [[nodiscard]] Result<void> SetTransmitStateForAll(
        const EntityInstance* entity, bool transmitting) const
    {
        if (!api_ || !api_->set_transmit_state)
            return detail::fail(SW_E_FAILED,
                "entity.set_transmit_state: entity interface or set_transmit_state callback is unavailable");
        if (!entity)
            return detail::fail(SW_E_INVALID_ARG, "entity.set_transmit_state: entity is null");
        return detail::check(
            api_->set_transmit_state(api_, entity, SW_ALL_PLAYERS, transmitting ? 1 : 0),
            "entity.set_transmit_state",
            "entity interface is null, entity is invalid, or player_id is invalid");
    }

    /**
     * @brief Check whether a networked entity is allowed to transmit to a specific player.
     * @param entity Live networked entity pointer, must not be nullptr.
     * @param player_slot Specific active player slot (0 .. max_players - 1).
     * @return True if transmitting, false if blocked, or a detailed error.
     * @see sw_entity::is_transmitting
     */
    [[nodiscard]] Result<bool> IsTransmitting(
        const EntityInstance* entity, PlayerSlot player_slot) const
    {
        if (!api_ || !api_->is_transmitting)
            return detail::fail(SW_E_FAILED,
                "entity.is_transmitting: entity interface or is_transmitting callback is unavailable");
        if (!entity)
            return detail::fail(SW_E_INVALID_ARG, "entity.is_transmitting: entity is null");
        std::int32_t transmitting = 0;
        const auto status = api_->is_transmitting(
            api_, entity, detail::to_raw_player_slot(player_slot), &transmitting);
        if (status != SW_OK)
            return detail::fail(status, "entity.is_transmitting",
                "entity interface or output storage is null, entity is invalid, or player_slot does not refer to an active player");
        return transmitting != 0;
    }

private:
    const sw_entity* api_ = nullptr;
};

} // namespace sw
