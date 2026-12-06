#include <swiftlys2/sdk.hpp>

#include <cstdint>
#include <cstdio>
#include <optional>
#include <print>
#include <string_view>

namespace {

#if SW_USE_AM_S2SDK
int raw_slot(sw::PlayerSlot slot) noexcept { return slot.Get(); }
std::uint64_t raw_steam_id(sw::SteamID id) noexcept { return id.ConvertToUint64(); }
std::uint32_t raw_handle(sw::EntityHandle handle) noexcept { return handle.ToInt(); }
#else
int raw_slot(sw::PlayerSlot slot) noexcept { return slot; }
std::uint64_t raw_steam_id(sw::SteamID id) noexcept { return id; }
std::uint32_t raw_handle(sw::EntityHandle handle) noexcept { return handle; }
#endif

} // namespace

class ExampleExtension final : public sw::Extension {
public:
    std::string_view Name() const noexcept override
    { return "Example"; }

    std::string_view Version() const noexcept override
    { return "1.0.0"; }

    std::string_view Author() const noexcept override
    { return "Example author"; }

    std::string_view Description() const noexcept override
    { return "C++ SDK example"; }

    sw::Result<void> OnLoad(sw::Core core) override
    {
        // Keep our own copy for later callbacks; never keep the parameter's address.
        core_ = core;
        auto offset = core.Schema().GetOffset("CBaseEntity", "m_iHealth");
        if (!offset)
            return std::unexpected(offset.error());
        std::print("Offset {}\n", *offset);

        auto allocation = core.Memory().Alloc(1024);
        if (!allocation)
            return std::unexpected(allocation.error());
        buffer_ = *allocation;

        auto map_load = core.Event().OnMapLoad<&ExampleExtension::OnMapLoad>(this);
        if (!map_load)
            return std::unexpected(map_load.error());
        map_load_listener_ = std::move(*map_load);

        auto entity_spawned = core.Event().OnEntitySpawned<&ExampleExtension::OnEntitySpawned>(this);
        if (!entity_spawned)
            return std::unexpected(entity_spawned.error());
        entity_spawned_listener_ = std::move(*entity_spawned);

        auto client_connected = core.Event().OnClientConnected<&ExampleExtension::OnClientConnected>(this);
        if (!client_connected)
            return std::unexpected(client_connected.error());
        client_connected_listener_ = std::move(*client_connected);

        return {};
    }

    void OnAllExtensionsLoaded() override
    {
        auto available = core_->Shared().HasSharedPointer("example.service.v1");
        if (available)
            std::printf("Example service available: %d\n", static_cast<int>(*available));
    }

    void OnUnload() override
    {
        auto released = core_->Memory().Free(buffer_);
        if (!released)
            std::fprintf(stderr, "Error %d: %s\n",
                static_cast<int>(released.error().code()), released.error().msg().c_str());
        else
            buffer_ = nullptr;
    }

private:
    void OnMapLoad(std::string_view map_name)
    {
        std::uint32_t weapon_count = 0;
        (void)core_->Entity().ForEach("weapon_*", [&](sw::EntityInstance*) {
            ++weapon_count;
        });
        std::print("Map loaded: {} ({} weapon entities)\n", map_name, weapon_count);
    }

    void OnEntitySpawned(sw::EntityInstance* entity)
    {
        const auto& entities = core_->Entity();
        if (!entities.IsValid(entity))
            return;

        const auto handle = entities.GetHandle(entity);
        const auto designer_name = entities.GetDesignerName(entity).value_or("");
        std::print("Entity spawned: {} (handle=0x{:08X})\n",
            designer_name, raw_handle(handle));
    }

    sw::HookResult OnClientConnected(
        sw::PlayerSlot player_slot,
        sw::SteamID steam_id,
        std::string_view name,
        std::string_view)
    {
        std::print("Client connecting: slot={} steam_id={} name={}\n",
            raw_slot(player_slot), raw_steam_id(steam_id), name);
        return sw::HookResult::Continue;
    }

    std::optional<sw::Core> core_;
    // Released automatically before core_ during destruction.
    sw::EventListener map_load_listener_;
    sw::EventListener entity_spawned_listener_;
    sw::EventListener client_connected_listener_;
    // Released in OnUnload, including after failed initialization.
    void* buffer_ = nullptr;
};

SW_DEFINE_EXTENSION(ExampleExtension)
