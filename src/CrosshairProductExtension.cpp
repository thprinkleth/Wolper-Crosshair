#include "CrosshairProductExtension.h"

#include <algorithm>
#include <cmath>

#include "Features/CrosshairOverlay.h"
#include "src/Game/ChampionNames.h"
#include "src/Game/GameContext.h"
#include "src/Runtime/BuildConfig.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Runtime/ProductRuntimeContext.h"
#include "src/Settings/Settings.h"
#include "src/State/OverlayState.h"
#include "src/CrosshairUi.h"
#include "src/CrosshairState.h"

namespace {
    AWorldInfo* g_championWorld = nullptr;
    ATgRepInfo_Player* g_championPlayer = nullptr;
    UClass* g_championClass = nullptr;
    int g_championClassName = 0;
    const char* g_champion = nullptr;

    void UpdateChampion(const bool inGame) {
        // Only the game thread reads engine objects. Present receives a static name.
        if (!inGame || g_championWorld != GameContext::WorldInfo || g_championPlayer != GameContext::ReplicationInfo) {
            g_championWorld = inGame ? GameContext::WorldInfo : nullptr;
            g_championPlayer = inGame ? GameContext::ReplicationInfo : nullptr;
            g_championClass = nullptr;
            g_champion = nullptr;
        }
        if (inGame && g_championPlayer) {
            // The player's pawn remains authoritative during possession and kill cams.
            APawn* pawn = g_championPlayer->r_PawnOwner;
            if (!pawn || pawn->PlayerReplicationInfo != g_championPlayer) pawn = GameContext::LocalPawn;
            if (pawn && pawn->PlayerReplicationInfo == g_championPlayer && pawn->Class) {
                UClass* type = pawn->Class;
                if (type != g_championClass || type->Name.Index != g_championClassName) {
                    g_championClass = type;
                    g_championClassName = type->Name.Index;
                    g_champion = nullptr;
                    for (int depth = 0; type && depth < 64; ++depth) {
                        const auto name = ChampionNames::FromPawnClassName(type->GetName());
                        if (!name.empty()) {
                            g_champion = name.data();
                            break;
                        }
                        type = static_cast<UClass*>(type->SuperField);
                    }
                }
            }
            // Keep the last local champion through a pawnless respawn in this match.
        }
        CrosshairProduct::state.activeChampion.store(g_champion, std::memory_order_release);
    }

    // The game draws its reticle only while the camera is on the player's own living champion: not while dead, in the
    // killer's view or the killcam, spectating a teammate or on objective cameras.
    bool ViewsOwnLivingChampion() {
        APawn* const pawn = GameContext::LocalController ? GameContext::LocalController->Pawn : nullptr;
        if (!pawn || pawn->Health <= 0) return false;
        if (pawn->IsA(ATgPawn::StaticClass()) && static_cast<ATgPawn*>(pawn)->r_DeathInfo.bDead) return false;
        const ACamera* const camera = GameContext::PlayerCamera;
        return !camera || camera->ViewTarget.Target == pawn;
    }

    ATgDevice* ActiveInhandDevice(APawn* const pawn) {
        if (!pawn) return nullptr;
        if (pawn->IsA(ATgPawn_Imani::StaticClass())) {
            auto* const imani = static_cast<ATgPawn_Imani*>(pawn);
            if (!imani->r_bUseSecondaryStance) return nullptr;
            if (imani->m_CachedImaniFire) return imani->m_CachedImaniFire;
        }
        return pawn->Weapon && pawn->Weapon->IsA(ATgDevice::StaticClass()) ? static_cast<ATgDevice*>(pawn->Weapon) : nullptr;
    }

    float ReadFireHoldPercent(const ATgDevice* const weapon) {
        if (!weapon || !weapon->m_bIsFireHoldDevice) return 0.0f;
        if (weapon->m_bFireHoldFull) return 1.0f;
        static const int32_t kFireHoldTimerName = FName("FireHoldTimer").Index;
        for (size_t index = 0; index < weapon->Timers.Num(); ++index) {
            const FTimerData& timer = weapon->Timers[index];
            if (timer.FuncName.Index == kFireHoldTimerName && timer.FuncName.Number == 0 && timer.TimerObj == weapon) {
                return timer.Rate > 0.0f && std::isfinite(timer.Count) && std::isfinite(timer.Rate) ? std::clamp(timer.Count / timer.Rate, 0.0f, 1.0f) : 0.0f;
            }
        }
        return 0.0f;
    }

    float ReadFireReleasePercent(ATgDevice* const weapon) {
        if (!weapon) return 0.0f;
        float percent = 0.0f;
        if (weapon->IsA(ATgDevice_LongbowInhand::StaticClass())) {
            percent = static_cast<ATgDevice_LongbowInhand*>(weapon)->m_fFireReleasePercent;
        } else if (weapon->IsA(ATgDevice_ImaniLMB2::StaticClass())) {
            percent = static_cast<ATgDevice_ImaniLMB2*>(weapon)->m_fFireReleasePercent;
        } else if (weapon->IsA(ATgDevice_AtlasInhand::StaticClass())) {
            percent = static_cast<ATgDevice_AtlasInhand*>(weapon)->m_fFireReleasePercent;
        }
        return std::isfinite(percent) ? std::clamp(percent, 0.0f, 1.0f) : 0.0f;
    }

    void UpdateCharge(const bool active) {
        if (!active || !CrosshairProduct::state.chargeIndicator.load(std::memory_order_acquire)) {
            CrosshairProduct::SetCharge({});
            return;
        }
        APawn* const pawn = GameContext::LocalController ? GameContext::LocalController->Pawn : nullptr;
        ATgDevice* const weapon = ActiveInhandDevice(pawn);
        if (!weapon || !weapon->m_bIsFireHoldDevice) {
            CrosshairProduct::SetCharge({});
            return;
        }
        CrosshairProduct::ChargeStyle style = CrosshairProduct::ChargeStyle::None;
        if (weapon->m_ReticuleType == EReticuleType::RETICULE_ShaLin) {
            style = CrosshairProduct::ChargeStyle::ShaLin;
        } else if (weapon->m_ReticuleType == EReticuleType::RETICULE_Atlas) {
            style = CrosshairProduct::ChargeStyle::Atlas;
        } else {
            CrosshairProduct::SetCharge({});
            return;
        }

        const float hold = ReadFireHoldPercent(weapon);
        if (hold > 0.0f) {
            CrosshairProduct::SetCharge({style, hold, false});
            return;
        }
        const float release = ReadFireReleasePercent(weapon);
        if (release > 0.0f) {
            CrosshairProduct::SetCharge({style, release, true});
            return;
        }
        CrosshairProduct::SetCharge({});
    }

    void OnFrameUpdate(const ProductFrameUpdate* frame) {
        ProductRuntimeContext::Update update;
        if (!ProductRuntimeContext::BeginUpdate(*frame, &update)) {
            return;
        }
        if (ProductRuntimeContext::ConsumeMenuClosed()) SaveSettings();
        UpdateChampion(update.inGame);
        const bool enabled = update.inGame && CrosshairProduct::state.enabled && !GameContext::IsGameReticleDisabledByConfig();
        GameContext::UpdateNativeReticle(enabled);
        const bool obscured = update.inGame && (GameContext::CountHudScenesExcludingVgs() >= 2 || !ViewsOwnLivingChampion());
        CrosshairProduct::state.obscured.store(obscured, std::memory_order_release);
        UpdateCharge(update.inGame && CrosshairProduct::state.enabled && !obscured && !ProductExtension::IsWorldViewReplaced());
    }

    bool ShouldRenderOverlay() {
        return CrosshairProduct::state.enabled && GameContext::isInGame.load(std::memory_order_acquire) && !CrosshairProduct::state.obscured.load(std::memory_order_acquire) && !ProductExtension::IsWorldViewReplaced();
    }

    const ProductExtensionApi kApi{
        .structSize = sizeof(ProductExtensionApi),
        .apiVersion = ProductExtension::ApiVersion,
        .productFlag = BuildConfig::ProductFlag,
        .tabId = BuildConfig::ProductTab,
        .tabLabel = "Crosshair",
        .drawRailGlyph = CrosshairUi::DrawGlyph,
        .isReady = ProductRuntimeContext::IsReady,
        .onFrameUpdate = OnFrameUpdate,
        .handleWndProc = CrosshairUi::HandleWndProc,
        .shouldRenderOverlay = ShouldRenderOverlay,
        .renderOverlay = CrosshairUi::RenderOverlay,
        .renderTab = CrosshairUi::RenderTab,
    };
} // namespace

namespace CrosshairProduct {
    void RegisterExtension() {
        RegisterSettings();
        ProductExtension::RegisterBuiltIn(&kApi);
    }
} // namespace CrosshairProduct
