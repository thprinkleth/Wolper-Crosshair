#include "CrosshairState.h"

#include <algorithm>
#include <bit>
#include <mutex>
#include <utility>

#include "src/Game/ChampionNames.h"

namespace {
    std::mutex g_configurationMutex;
    CrosshairProduct::Configuration g_configuration;

    // Call with the mutex held.
    void UpdateEnabled() {
        using CrosshairProduct::state;
        const char* champion = state.activeChampion.load(std::memory_order_acquire);
        const auto own = g_configuration.champions.find(champion ? champion : "");
        const bool useGame = own != g_configuration.champions.end() && own->second.useGame;
        state.enabled.store(g_configuration.enabled && !useGame, std::memory_order_release);
    }
} // namespace

namespace CrosshairProduct {
    State state;

    const std::vector<std::string>& Champions() {
        static const std::vector<std::string> champions = [] {
            std::vector<std::string> result;
            for (const auto& entry : ChampionNames::kPawnChampions)
                result.emplace_back(entry.champion);
            std::sort(result.begin(), result.end());
            result.erase(std::unique(result.begin(), result.end()), result.end());
            return result;
        }();
        return champions;
    }

    Configuration GetConfiguration() {
        const std::lock_guard lock(g_configurationMutex);
        return g_configuration;
    }

    void SetConfiguration(Configuration configuration) {
        const std::lock_guard lock(g_configurationMutex);
        g_configuration = std::move(configuration);
        UpdateEnabled();
        state.chargeIndicator.store(g_configuration.charge.enabled, std::memory_order_release);
    }

    void SetActiveChampion(const char* const champion) {
        if (state.activeChampion.load(std::memory_order_relaxed) == champion) return;
        const std::lock_guard lock(g_configurationMutex);
        state.activeChampion.store(champion, std::memory_order_release);
        UpdateEnabled();
    }

    Profile ResolveProfile(const Configuration& configuration, const std::string_view champion) {
        const auto found = configuration.champions.find(champion);
        return found == configuration.champions.end() ? configuration.general : found->second.profile;
    }

    Profile ActiveProfile() {
        const char* champion = state.activeChampion.load(std::memory_order_acquire);
        const std::lock_guard lock(g_configurationMutex);
        return ResolveProfile(g_configuration, champion ? champion : "");
    }

    ActiveRenderState ActiveRender() {
        const char* champion = state.activeChampion.load(std::memory_order_acquire);
        const std::lock_guard lock(g_configurationMutex);
        return {ResolveProfile(g_configuration, champion ? champion : ""), g_configuration.charge};
    }

    void SetCharge(const ChargeReading reading) {
        const std::uint64_t packed = reading.style == ChargeStyle::None || reading.progress <= 0.0f ? 0 : (static_cast<std::uint64_t>(static_cast<std::uint8_t>(reading.style) | (reading.releasing ? 0x100u : 0u)) << 32) | std::bit_cast<std::uint32_t>(std::clamp(reading.progress, 0.0f, 1.0f));
        if (state.charge.load(std::memory_order_relaxed) != packed) {
            state.charge.store(packed, std::memory_order_release);
        }
    }

    ChargeReading ActiveCharge() {
        const std::uint64_t packed = state.charge.load(std::memory_order_acquire);
        if (packed == 0) return {};
        const auto meta = static_cast<std::uint32_t>(packed >> 32);
        return {
            static_cast<ChargeStyle>(meta & 0xFFu),
            std::bit_cast<float>(static_cast<std::uint32_t>(packed & 0xFFFFFFFFu)),
            (meta & 0x100u) != 0,
        };
    }
} // namespace CrosshairProduct
