#include <swiftlys2/sdk.hpp>

#include <cstring>
#include <expected>
#include <limits>
#include <numeric>
#include <print>
#include <string>
#include <string_view>

#define CHECK(condition) do { if (!(condition)) return 1; } while (false)

namespace {

struct probe_entity {
    const char* designer_name;
};

struct probe_iter {
    std::uint32_t cursor;
    std::uint32_t magic;
};

probe_entity g_probe_entities[2] = {
    {"weapon_ak47"},
    {"cs_gamerules"},
};

sw_on_tick_00001_fn g_tick_cb = nullptr;
void* g_tick_ud = nullptr;
sw_event_listener g_tick_handle = SW_INVALID_LISTENER;
int g_tick_unregistered = 0;

sw_status probe_unregister(const sw_event*, sw_event_listener h)
{
    if (h == SW_INVALID_LISTENER || h != g_tick_handle)
        return SW_E_INVALID_ARG;
    g_tick_handle = SW_INVALID_LISTENER;
    g_tick_cb = nullptr;
    g_tick_ud = nullptr;
    ++g_tick_unregistered;
    return SW_OK;
}

sw_status probe_on_tick(const sw_event*, sw_on_tick_00001_fn cb, void* ud, sw_event_listener* out)
{
    if (!cb) return SW_E_INVALID_ARG;
    g_tick_cb = cb;
    g_tick_ud = ud;
    g_tick_handle = 1;
    if (out) *out = g_tick_handle;
    return SW_OK;
}

sw_status probe_iter_init(const sw_entity*, sw_entity_iter* iter, const char*)
{
    if (!iter) return SW_E_INVALID_ARG;
    std::memset(iter, 0, sizeof(*iter));
    auto* it = reinterpret_cast<probe_iter*>(iter);
    it->cursor = 0;
    it->magic = 0x50524F42u;
    return SW_OK;
}

void* probe_iter_next(const sw_entity*, sw_entity_iter* iter)
{
    auto* it = reinterpret_cast<probe_iter*>(iter);
    if (!iter || it->magic != 0x50524F42u || it->cursor >= 2u)
        return nullptr;
    return &g_probe_entities[it->cursor++];
}

std::uint32_t probe_iter_next_batch(const sw_entity* self, sw_entity_iter* iter,
                                    sw_ptr_out out, std::uint32_t capacity)
{
    auto** ptrs = static_cast<void**>(out);
    std::uint32_t count = 0;
    while (count < capacity) {
        void* next = probe_iter_next(self, iter);
        if (!next) break;
        ptrs[count++] = next;
    }
    return count;
}

const char* probe_get_designer_name(const sw_entity*, const void* ent)
{
    if (ent == &g_probe_entities[0]) return g_probe_entities[0].designer_name;
    if (ent == &g_probe_entities[1]) return g_probe_entities[1].designer_name;
    return nullptr;
}

int g_custom_iface = 42;
sw_event g_probe_event{};
sw_entity g_probe_entity{};

sw_status probe_query_interface(const sw_core*, const char* iface, sw_ptr_out out)
{
    if (!iface || !out) return SW_E_INVALID_ARG;
    *static_cast<void**>(out) = nullptr;
    if (std::strcmp(iface, "SwProbe00001") == 0) {
        *static_cast<void**>(out) = &g_custom_iface;
        return SW_OK;
    }
    return SW_E_FAILED;
}

} // namespace

int main(int argc, char**)
{
    // Runtime input prevents the entire probe from becoming a constant expression.
    std::expected<int, std::string> value(argc);
    auto doubled = value.transform([](int n) { return n * 2; });
    CHECK(doubled && *doubled == argc * 2);
    std::expected<int, std::string> error = std::unexpected(std::string(128, 'x'));
    bool caught = false;
    try {
        (void)error.value();
    } catch (const std::bad_expected_access<std::string>& exception) {
        caught = exception.error() == std::string(128, 'x');
    }
    CHECK(caught);

    // Exercise Core v2 QueryInterface, Event, and Entity APIs under static libstdc++.
    g_probe_event.unregister = probe_unregister;
    g_probe_event.on_tick = probe_on_tick;
    g_probe_entity.iter_init = probe_iter_init;
    g_probe_entity.iter_next = probe_iter_next;
    g_probe_entity.iter_next_batch = probe_iter_next_batch;
    g_probe_entity.get_designer_name = probe_get_designer_name;

    sw_core raw_core{nullptr, probe_query_interface};
    sw::Core core(&raw_core, nullptr, nullptr, nullptr, &g_probe_event, &g_probe_entity, sw::Misc(false));

    auto custom = core.QueryInterface<int>("SwProbe00001");
    CHECK(custom && *custom == &g_custom_iface && **custom == 42);

    int ticks = 0;
    {
        auto listener = core.Event().OnTick([&ticks](bool sim, bool first, bool last) {
            if (sim && first && !last) ++ticks;
        });
        CHECK(listener && g_tick_cb != nullptr);
        g_tick_cb(1, 1, 0, g_tick_ud);
        CHECK(ticks == 1);
    }
    CHECK(g_tick_unregistered == 1);

    int iterated = 0;
    auto iter = core.Entity().Iter();
    CHECK(iter);
    for (auto* ent : *iter) {
        auto des = core.Entity().GetDesignerName(ent);
        CHECK(des.has_value() && !des->empty());
        ++iterated;
    }
    CHECK(iterated == 2);

    int batched = 0;
    CHECK(core.Entity().ForEach([&batched](sw::EntityInstance*) { ++batched; }));
    CHECK(batched == 2);

    std::print("C++23 expected, exception, print, Core v2, Event and Entity probes passed: {}\n", *doubled);

#ifdef TEST_CPP26
#if !defined(__cpp_lib_saturation_arithmetic) || __cpp_lib_saturation_arithmetic < 202311L
#error "The C++26 probe requires saturation arithmetic support."
#endif
    CHECK(std::add_sat(std::numeric_limits<int>::max(), argc) == std::numeric_limits<int>::max());
    CHECK(std::sub_sat(std::numeric_limits<int>::min(), argc) == std::numeric_limits<int>::min());
    std::print("C++26 saturation arithmetic probes passed.\n");
#endif
}
