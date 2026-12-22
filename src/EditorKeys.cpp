#include "EditorKeys.h"

#include <atomic>
#include <cstdint>
#include <optional>

namespace {
    using EditorKeys::Command;

    constexpr std::uint64_t kListeningMilliseconds = 250;

    std::atomic<std::uint64_t> g_listeningUntil{0};
    std::atomic<unsigned> g_pressed{0};

    std::optional<Command> CommandFor(const WPARAM key) {
        const bool control = GetKeyState(VK_CONTROL) < 0;
        const bool shift = GetKeyState(VK_SHIFT) < 0;
        if (!control) {
            if (key >= '1' && key < static_cast<WPARAM>('1' + EditorKeys::kToolCount)) return static_cast<Command>(key - '1');
            return key == VK_DELETE ? std::optional(Command::Clear) : std::nullopt;
        }
        switch (key) {
            case 'Z':
                return shift ? Command::Redo : Command::Undo;
            case 'Y':
                return Command::Redo;
            case 'V':
                return Command::Paste;
            default:
                return std::nullopt;
        }
    }
} // namespace

namespace EditorKeys {
    void Listen(const bool listening) {
        g_listeningUntil.store(listening ? GetTickCount64() + kListeningMilliseconds : 0, std::memory_order_release);
    }

    bool HandleMessage(const UINT message, const WPARAM key) {
        if (message != WM_KEYDOWN || GetTickCount64() >= g_listeningUntil.load(std::memory_order_acquire)) return false;
        const auto command = CommandFor(key);
        if (!command) return false;
        g_pressed.fetch_or(1u << static_cast<int>(*command), std::memory_order_acq_rel);
        return true;
    }

    unsigned TakePressed() {
        return g_pressed.exchange(0, std::memory_order_acq_rel);
    }
} // namespace EditorKeys
