// Out-of-line runtime wiring for Super Mario 3D Land 3D World-style couch co-op.
#include "sm3dl_coop.h"

#include "sm3dl_coop_input.h"
#include "sm3dl_coop_probe.h"
#include "starboard_hd_rumble.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <span>
#include <string>

namespace Sm3dlSwitch {
namespace {

struct Sm3dlCoopRuntimeState {
    Sm3dlCoopRuntimeState() noexcept { Engine.SetEnabled(false); }
    sm3dl::coop::CoopHooks Engine{};
    sm3dl::coop::CoopProbe Probe{};
    bool ProbeChecked = false;
    bool ProbeEnabled = false;
    std::mutex HudLock{};
    sm3dl::coop::CoopHudSnapshot PrevHudSnapshot{};
    sm3dl::coop::CoopHudSnapshot HudSnapshot{};
    std::atomic<uint8_t> ModeMarker{0U};
};

inline void UpdateCoopModeMarker(Sm3dlCoopRuntimeState& state,
                                 bool enabled,
                                 const sm3dl::coop::CoopHudSnapshot& snap) noexcept {
    uint8_t mode = 0U;
    if (enabled) {
        if (snap.BubbledPlayer != 0U) {
            mode = 3U;
        } else if (snap.InCourse && snap.State == sm3dl::coop::P2State::Active) {
            mode = 2U;
        } else {
            mode = 1U;
        }
    }
    state.ModeMarker.store(mode, std::memory_order_relaxed);
}

inline const char* CoopModeMarkerName(uint8_t mode) noexcept {
    switch (mode) {
        case 1U: return "coop_enabled";
        case 2U: return "coop_active";
        case 3U: return "coop_bubble";
        default: return "solo";
    }
}

Sm3dlCoopRuntimeState& CoopState() noexcept {
    static Sm3dlCoopRuntimeState* state = new Sm3dlCoopRuntimeState();
    return *state;
}

bool CheckCoopProbeEnabled(Sm3dlCoopRuntimeState& state) noexcept {
    if (state.ProbeChecked) {
        return state.ProbeEnabled;
    }
    state.ProbeChecked = true;
    if (const char* env = std::getenv("SM3DL_COOP_PROBE"); env != nullptr && env[0] == '1') {
        state.ProbeEnabled = true;
        return true;
    }
#if defined(__SWITCH__)
    std::ifstream in("sdmc:/switch/sm3dl/config/coop_probe");
    if (in) {
        std::string val;
        if (std::getline(in, val) && !val.empty() && val[0] == '1') {
            state.ProbeEnabled = true;
        }
    }
#endif
    return state.ProbeEnabled;
}

void OnSm3dlCoopEvent(sm3dl::coop::CoopEvent ev, void* /*context*/) noexcept {
#if defined(__SWITCH__)
    switch (ev) {
        case sm3dl::coop::CoopEvent::ManualBubble:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::CrispSnap, 0.55F, 0.55F);
            break;
        case sm3dl::coop::CoopEvent::RescueBubble:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::WarpShimmer, 0.50F, 0.50F);
            break;
        case sm3dl::coop::CoopEvent::DeathBubble:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::DamageHit, 0.72F, 0.72F);
            break;
        case sm3dl::coop::CoopEvent::PoppedByButton:
        case sm3dl::coop::CoopEvent::PoppedByTouch:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::PowerUpSweep, 0.72F, 0.72F);
            break;
        case sm3dl::coop::CoopEvent::PlayerBounce:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::CrispSnap, 0.62F, 0.62F);
            break;
        default:
            break;
    }
#else
    (void)ev;
#endif
}

StarboardCtr::TitleCheatsProvider& CoopWrappedProvider() noexcept {
    static StarboardCtr::TitleCheatsProvider base{};
    return base;
}

struct Sm3dlCoopCombinedRows {
    std::array<StarboardCtr::TitleCheatRowSpec, 24> Rows{};
    std::size_t Count = 0;
};

Sm3dlCoopCombinedRows& CoopCombinedRows() noexcept {
    static Sm3dlCoopCombinedRows rows{};
    return rows;
}

bool WrappedWantsUpdate() noexcept {
    const auto& base = CoopWrappedProvider();
    return base.Update != nullptr && (base.ShouldUpdate == nullptr || base.ShouldUpdate());
}

} // namespace

sm3dl::coop::CoopHudSnapshot Sm3dlCoopReadHudSnapshot(float visualAlpha) noexcept {
    sm3dl::coop::CoopHudSnapshot prev{};
    sm3dl::coop::CoopHudSnapshot curr{};
    {
        auto& s = CoopState();
        const std::lock_guard<std::mutex> lock(s.HudLock);
        prev = s.PrevHudSnapshot;
        curr = s.HudSnapshot;
    }
    if (visualAlpha >= 0.999F || visualAlpha < 0.0F ||
        !prev.InCourse || !curr.InCourse || !prev.CamValid || !curr.CamValid ||
        prev.StepSeq == 0U || curr.StepSeq != prev.StepSeq + 1U) {
        return curr;
    }
    namespace sc = starboard::coop;
    const auto lerpVec = [visualAlpha](sc::Vec3 a, sc::Vec3 b) noexcept -> sc::Vec3 {
        return a + (b - a) * visualAlpha;
    };
    const auto canBlend = [](sc::Vec3 a, sc::Vec3 b, float maxJump) noexcept -> bool {
        return sc::Length(b - a) <= maxJump;
    };
    if (canBlend(prev.CamEye, curr.CamEye, 600.0F) &&
        canBlend(prev.CamTarget, curr.CamTarget, 600.0F)) {
        curr.CamEye = lerpVec(prev.CamEye, curr.CamEye);
        curr.CamTarget = lerpVec(prev.CamTarget, curr.CamTarget);
        curr.CamUp = lerpVec(prev.CamUp, curr.CamUp);
        curr.CamFovY = prev.CamFovY + (curr.CamFovY - prev.CamFovY) * visualAlpha;
    }
    if (prev.BubblePosValid && curr.BubblePosValid &&
        prev.BubbledPlayer != 0U && prev.BubbledPlayer == curr.BubbledPlayer &&
        canBlend(prev.BubblePos, curr.BubblePos, 400.0F)) {
        curr.BubblePos = lerpVec(prev.BubblePos, curr.BubblePos);
    }
    if (prev.P1PosValid && curr.P1PosValid &&
        prev.BubbledPlayer != 1U && curr.BubbledPlayer != 1U &&
        canBlend(prev.P1Pos, curr.P1Pos, 300.0F)) {
        curr.P1Pos = lerpVec(prev.P1Pos, curr.P1Pos);
    }
    if (prev.P2PosValid && curr.P2PosValid &&
        prev.State == sm3dl::coop::P2State::Active &&
        curr.State == sm3dl::coop::P2State::Active &&
        canBlend(prev.P2Pos, curr.P2Pos, 300.0F)) {
        curr.P2Pos = lerpVec(prev.P2Pos, curr.P2Pos);
    }
    return curr;
}

bool Sm3dlCoopHandlesPc(uint32_t pc) noexcept {
    return CoopState().Engine.HandlesPc(pc);
}

bool Sm3dlCoopExecuteHook(uint32_t pc, StarboardCtr::TitleCheatGuestState& state,
                          const StarboardCtr::TitleCheatMemory& memory,
                          uint32_t* nextPc) noexcept {
    auto mem = memory;
    return CoopState().Engine.ExecuteHook(pc, state.r, mem, nextPc);
}

bool Sm3dlCoopWantsUpdate() noexcept {
    return CoopState().Engine.WantsUpdate();
}

void Sm3dlCoopUpdate(const StarboardCtr::TitleCheatMemory& memory) noexcept {
    auto& s = CoopState();
    auto mem = memory;
    s.Engine.Update(mem);
    {
        const std::lock_guard<std::mutex> lock(s.HudLock);
        const auto next = s.Engine.HudSnapshot();
        if (!next.InCourse) {
            s.PrevHudSnapshot = {};
        } else if (next.StepSeq != s.HudSnapshot.StepSeq) {
            s.PrevHudSnapshot = s.HudSnapshot;
        }
        s.HudSnapshot = next;
        UpdateCoopModeMarker(s, s.Engine.Enabled(), next);
    }
    if (CheckCoopProbeEnabled(s)) {
        const auto sample = s.Probe.Sample(mem, s.Engine);
        char line[768];
        if (s.Probe.FormatLiveLine(sample, line, sizeof(line), 60U) > 0) {
            std::fprintf(stderr, "%s\n", line);
            std::fflush(stderr);
        }
    }
}

void Sm3dlCoopNoteStateRestored() noexcept {
    CoopState().Engine.NoteStateRestored(nullptr);
}

bool Sm3dlCoopOnSettingChanged(std::string_view key, int valueIndex) noexcept {
    auto& s = CoopState();
    if (key == "coop_enabled") {
        s.Engine.SetEnabled(valueIndex == 1);
        StarboardCtr::SetCoopExtraPorts(valueIndex == 1 ? 1U : 0U);
        {
            const std::lock_guard<std::mutex> lock(s.HudLock);
            s.HudSnapshot.Enabled = (valueIndex == 1);
            UpdateCoopModeMarker(s, valueIndex == 1, s.HudSnapshot);
        }
        return true;
    }
    if (key == "coop_p2_damage") {
        s.Engine.SetPlayer2TakesDamage(valueIndex == 0);
        return true;
    }
    return false;
}

void Sm3dlCoopSetPort1Source(sm3dl::coop::CoopHooks::Port1Source source,
                             void* context) noexcept {
    CoopState().Engine.SetPort1Source(source, context);
}

StarboardCtr::TitleCheatsProvider WithSm3dlCoop(
    const StarboardCtr::TitleCheatsProvider& base) noexcept {
    auto& rows = CoopCombinedRows();
    if (base.Rows.size() + kSm3dlCoopRows.size() > rows.Rows.size()) {
        return base;
    }
    CoopWrappedProvider() = base;
    Sm3dlCoopSetPort1Source(&Sm3dlCoopReadPort1, nullptr);
    CoopState().Engine.SetEventCallback(&OnSm3dlCoopEvent, nullptr);
    rows.Count = 0;
    for (const auto& row : base.Rows) {
        rows.Rows[rows.Count++] = row;
    }
    for (const auto& row : kSm3dlCoopRows) {
        rows.Rows[rows.Count++] = row;
    }
    StarboardCtr::TitleCheatsProvider p = base;
    p.Rows = std::span<const StarboardCtr::TitleCheatRowSpec>(rows.Rows.data(), rows.Count);
    p.OnSettingChanged = [](std::string_view key, int valueIndex) noexcept {
        if (Sm3dlCoopOnSettingChanged(key, valueIndex)) {
            return;
        }
        if (const auto fn = CoopWrappedProvider().OnSettingChanged) {
            fn(key, valueIndex);
        }
    };
    p.ShouldUpdate = []() noexcept { return WrappedWantsUpdate() || Sm3dlCoopWantsUpdate(); };
    p.ResetIdleState = base.ResetIdleState;
    p.Update = [](const StarboardCtr::TitleCheatMemory& memory) noexcept {
        const auto& wrapped = CoopWrappedProvider();
        if (WrappedWantsUpdate()) {
            wrapped.Update(memory);
        } else if (wrapped.ResetIdleState != nullptr) {
            wrapped.ResetIdleState();
        }
        Sm3dlCoopUpdate(memory);
    };
    p.NoteStateRestored = []() noexcept {
        if (const auto fn = CoopWrappedProvider().NoteStateRestored) {
            fn();
        }
        Sm3dlCoopNoteStateRestored();
    };
    p.HandlesPc = [](uint32_t pc) noexcept {
        const auto fn = CoopWrappedProvider().HandlesPc;
        return Sm3dlCoopHandlesPc(pc) || (fn != nullptr && fn(pc));
    };
    p.ExecuteHook = [](uint32_t pc, StarboardCtr::TitleCheatGuestState& state,
                       const StarboardCtr::TitleCheatMemory& memory, uint32_t* nextPc) noexcept {
        if (Sm3dlCoopHandlesPc(pc)) {
            return Sm3dlCoopExecuteHook(pc, state, memory, nextPc);
        }
        const auto fn = CoopWrappedProvider().ExecuteHook;
        return fn != nullptr && fn(pc, state, memory, nextPc);
    };
    p.CurrentModeMarker = []() noexcept -> const char* {
        return CoopModeMarkerName(CoopState().ModeMarker.load(std::memory_order_relaxed));
    };
    p.FormatPerfMetrics = [](char* out, size_t size) noexcept -> size_t {
        if (out == nullptr || size == 0U) {
            return 0U;
        }
        const auto& s = CoopState();
        const auto& jit = s.Engine.CameraJitter();
        if (!s.Engine.Enabled() && jit.Steps == 0U) {
            return 0U;
        }
        const int n = std::snprintf(
            out, size,
            "coop=%u coop_cam_steps=%llu coop_cam_max=%.1f coop_cam_jumps=%llu coop_cam_flips=%llu",
            s.Engine.Enabled() ? 1U : 0U,
            static_cast<unsigned long long>(jit.Steps),
            static_cast<double>(jit.MaxStepDelta),
            static_cast<unsigned long long>(jit.JumpEvents),
            static_cast<unsigned long long>(jit.JitterFlips));
        return n > 0 ? static_cast<size_t>(n) : 0U;
    };
    return p;
}

const sm3dl::coop::HookStats& Sm3dlCoopStats() noexcept {
    return CoopState().Engine.Stats();
}

sm3dl::coop::P2State Sm3dlCoopPlayer2State() noexcept {
    return CoopState().Engine.State();
}

namespace {
struct TitleUiPair { std::string_view Key; const char* Value; };
constexpr TitleUiPair kTitleUi_de[] = {
    {"Always show coins", "M\xC3\xBCnzen immer anzeigen"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Hilfsfunktion: Ohne Schaden sch\xC3\xBCtzt Spieler 2 vor Gegnern"},
    {"Boomerang", "Bumerangblume"},
    {"Fire Flower", "Feuerblume"},
    {"Freeze", "Anhalten"},
    {"Freeze + hide", "Anhalten + ausblenden"},
    {"Freeze timer", "Zeit anhalten"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Schaden durch Gegner und Stacheln ignorieren (Abgr\xC3\xBCnde und Lava bleiben t\xC3\xB6""dlich)"},
    {"Infinite lives", "Unendliche Leben"},
    {"Invincible", "Unverwundbar"},
    {"Keep the coin counter visible in courses", "M\xC3\xBCnzz\xC3\xA4hler in Kursen dauerhaft einblenden"},
    {"Keep this item continuously available in the reserve slot", "Dieses Item dauerhaft im Reservefeld bereithalten"},
    {"Keep your lives at 99", "Leben dauerhaft bei 99 halten"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Mario & Luigi lokal zusammen (L+R oder SL+SR auf Controller 2 dr\xC3\xBC""cken)"},
    {"Mushroom", "Super-Pilz"},
    {"No damage", "Ohne Schaden"},
    {"P-Wing", "P-Fl\xC3\xBCgel"},
    {"Player 2 damage", "Spieler-2-Schaden"},
    {"Propeller Box", "Propeller-Box"},
    {"Reserve item", "Reserve-Item"},
    {"Statue Leaf", "Statuenblatt"},
    {"Stop the timer from counting down, or hide it", "Countdown der Zeit anhalten oder ausblenden"},
    {"Super Leaf", "Superblatt"},
    {"Super Star", "Superstern"},
    {"Two-player co-op", "2-Spieler-Koop"},
};
constexpr TitleUiPair kTitleUi_fr[] = {
    {"Always show coins", "Toujours afficher les pi\xC3\xA8""ces"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Aide : Sans d\xC3\xA9g\xC3\xA2ts prot\xC3\xA8ge le joueur 2 des coups ennemis"},
    {"Boomerang", "Fleur boomerang"},
    {"Fire Flower", "Fleur de feu"},
    {"Freeze", "Figer"},
    {"Freeze + hide", "Figer + masquer"},
    {"Freeze timer", "Figer le chrono"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignorer les d\xC3\xA9g\xC3\xA2ts ennemis et piques (trous et lave restent mortels)"},
    {"Infinite lives", "Vies infinies"},
    {"Invincible", "Invincible"},
    {"Keep the coin counter visible in courses", "Garder le compteur de pi\xC3\xA8""ces visible dans les stages"},
    {"Keep this item continuously available in the reserve slot", "Garder cet objet disponible en permanence en r\xC3\xA9serve"},
    {"Keep your lives at 99", "Garder vos vies \xC3\xA0 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Coop locale Mario & Luigi (appuyez sur L+R ou SL+SR sur la manette 2)"},
    {"Mushroom", "Super champi"},
    {"No damage", "Sans d\xC3\xA9g\xC3\xA2ts"},
    {"P-Wing", "Aile P"},
    {"Player 2 damage", "D\xC3\xA9g\xC3\xA2ts joueur 2"},
    {"Propeller Box", "Bo\xC3\xAEte \xC3\xA0 h\xC3\xA9lice"},
    {"Reserve item", "Objet en r\xC3\xA9serve"},
    {"Statue Leaf", "Feuille statue"},
    {"Stop the timer from counting down, or hide it", "Arr\xC3\xAAter le compte \xC3\xA0 rebours ou le masquer"},
    {"Super Leaf", "Super feuille"},
    {"Super Star", "Super \xC3\xA9toile"},
    {"Two-player co-op", "Coop \xC3\xA0 2 joueurs"},
};
constexpr TitleUiPair kTitleUi_es[] = {
    {"Always show coins", "Mostrar siempre las monedas"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Ayuda: Sin da\xC3\xB1o protege al jugador 2 de los golpes enemigos"},
    {"Boomerang", "Flor bumer\xC3\xA1n"},
    {"Fire Flower", "Flor de fuego"},
    {"Freeze", "Congelar"},
    {"Freeze + hide", "Congelar + ocultar"},
    {"Freeze timer", "Congelar tiempo"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignora el da\xC3\xB1o de enemigos y pinchos (abismos y lava siguen matando)"},
    {"Infinite lives", "Vidas infinitas"},
    {"Invincible", "Invencible"},
    {"Keep the coin counter visible in courses", "Mantiene visible el contador de monedas en los niveles"},
    {"Keep this item continuously available in the reserve slot", "Mantiene este objeto siempre disponible en la reserva"},
    {"Keep your lives at 99", "Mantiene tus vidas en 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Cooperativo local Mario y Luigi (pulsa L+R o SL+SR en el mando 2)"},
    {"Mushroom", "Superchampi\xC3\xB1\xC3\xB3n"},
    {"No damage", "Sin da\xC3\xB1o"},
    {"P-Wing", "Ala P"},
    {"Player 2 damage", "Da\xC3\xB1o del jugador 2"},
    {"Propeller Box", "Caja helic\xC3\xB3ptero"},
    {"Reserve item", "Objeto de reserva"},
    {"Statue Leaf", "Hoja estatua"},
    {"Stop the timer from counting down, or hide it", "Detiene la cuenta atr\xC3\xA1s del tiempo o la oculta"},
    {"Super Leaf", "Superhoja"},
    {"Super Star", "Superestrella"},
    {"Two-player co-op", "Cooperativo (2 jugadores)"},
};
constexpr TitleUiPair kTitleUi_it[] = {
    {"Always show coins", "Mostra sempre le monete"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Aiuto: Nessun danno protegge il giocatore 2 dai nemici"},
    {"Boomerang", "Fiore boomerang"},
    {"Fire Flower", "Fiore di fuoco"},
    {"Freeze", "Blocca"},
    {"Freeze + hide", "Blocca + nascondi"},
    {"Freeze timer", "Blocca timer"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignora danni di nemici e spuntoni (dirupi e lava restano letali)"},
    {"Infinite lives", "Vite infinite"},
    {"Invincible", "Invincibile"},
    {"Keep the coin counter visible in courses", "Mantiene visibile il contatore delle monete nei livelli"},
    {"Keep this item continuously available in the reserve slot", "Mantiene questo strumento sempre pronto nello slot riserva"},
    {"Keep your lives at 99", "Mantiene le vite a 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Co-op locale Mario e Luigi (premi L+R o SL+SR sul controller 2)"},
    {"Mushroom", "Super Fungo"},
    {"No damage", "Nessun danno"},
    {"P-Wing", "Ala P"},
    {"Player 2 damage", "Danni giocatore 2"},
    {"Propeller Box", "Blocco elica"},
    {"Reserve item", "Strumento di riserva"},
    {"Statue Leaf", "Foglia statua"},
    {"Stop the timer from counting down, or hide it", "Ferma il conto alla rovescia o nascondilo"},
    {"Super Leaf", "Super Foglia"},
    {"Super Star", "Super Stella"},
    {"Two-player co-op", "Co-op 2 giocatori"},
};
constexpr TitleUiPair kTitleUi_nl[] = {
    {"Always show coins", "Munten altijd tonen"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Hulpoptie: Geen schade beschermt speler 2 tegen vijanden"},
    {"Boomerang", "Boemerangbloem"},
    {"Fire Flower", "Vuurbloem"},
    {"Freeze", "Bevriezen"},
    {"Freeze + hide", "Bevriezen + verbergen"},
    {"Freeze timer", "Timer bevriezen"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Negeer schade van vijanden en stekels (kuilen en lava blijven dodelijk)"},
    {"Infinite lives", "Oneindige levens"},
    {"Invincible", "Onkwetsbaar"},
    {"Keep the coin counter visible in courses", "Houd de muntenteller zichtbaar in levels"},
    {"Keep this item continuously available in the reserve slot", "Houd dit item altijd beschikbaar in het reservevak"},
    {"Keep your lives at 99", "Houd je levens op 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Mario & Luigi lokale co-op (druk op L+R of SL+SR op controller 2)"},
    {"Mushroom", "Superpaddenstoel"},
    {"No damage", "Geen schade"},
    {"P-Wing", "P-vleugel"},
    {"Player 2 damage", "Schade speler 2"},
    {"Propeller Box", "Propellerdoos"},
    {"Reserve item", "Reserve-item"},
    {"Statue Leaf", "Standbeeldblad"},
    {"Stop the timer from counting down, or hide it", "Stop het aftellen van de timer of verberg deze"},
    {"Super Leaf", "Superblad"},
    {"Super Star", "Superster"},
    {"Two-player co-op", "Co-op voor 2 spelers"},
};
constexpr TitleUiPair kTitleUi_pt[] = {
    {"Always show coins", "Mostrar sempre as moedas"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Ajuda: Sem dano protege o jogador 2 de golpes inimigos"},
    {"Boomerang", "Flor Bumerangue"},
    {"Fire Flower", "Flor de Fogo"},
    {"Freeze", "Congelar"},
    {"Freeze + hide", "Congelar + ocultar"},
    {"Freeze timer", "Congelar tempo"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignora dano de inimigos e espinhos (abismos e lava continuam mortais)"},
    {"Infinite lives", "Vidas infinitas"},
    {"Invincible", "Invenc\xC3\xADvel"},
    {"Keep the coin counter visible in courses", "Mant\xC3\xA9m o contador de moedas vis\xC3\xADvel nos n\xC3\xADveis"},
    {"Keep this item continuously available in the reserve slot", "Mant\xC3\xA9m este item sempre dispon\xC3\xADvel na reserva"},
    {"Keep your lives at 99", "Mant\xC3\xA9m as tuas vidas em 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Cooperativo local Mario e Luigi (prime L+R ou SL+SR no comando 2)"},
    {"Mushroom", "Super Cogumelo"},
    {"No damage", "Sem dano"},
    {"P-Wing", "Asa P"},
    {"Player 2 damage", "Dano do jogador 2"},
    {"Propeller Box", "Caixa H\xC3\xA9lice"},
    {"Reserve item", "Item de reserva"},
    {"Statue Leaf", "Folha Est\xC3\xA1tua"},
    {"Stop the timer from counting down, or hide it", "Para a contagem decrescente ou oculta o tempo"},
    {"Super Leaf", "Super Folha"},
    {"Super Star", "Super Estrela"},
    {"Two-player co-op", "Cooperativo (2 jogadores)"},
};
constexpr TitleUiPair kTitleUi_ru[] = {
    {"Always show coins", "\xD0\x92\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD0\xBF\xD0\xBE\xD0\xBA\xD0\xB0\xD0\xB7\xD1\x8B\xD0\xB2\xD0\xB0\xD1\x82\xD1\x8C \xD0\xBC\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x82\xD1\x8B"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xD0\x9F\xD0\xBE\xD0\xBC\xD0\xBE\xD1\x89\xD1\x8C: \xC2\xAB\xD0\x91\xD0\xB5\xD0\xB7 \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD\xD0\xB0\xC2\xBB \xD0\xB7\xD0\xB0\xD1\x89\xD0\xB8\xD1\x89\xD0\xB0\xD0\xB5\xD1\x82 2-\xD0\xB3\xD0\xBE \xD0\xB8\xD0\xB3\xD1\x80\xD0\xBE\xD0\xBA\xD0\xB0 \xD0\xBE\xD1\x82 \xD0\xB2\xD1\x80\xD0\xB0\xD0\xB3\xD0\xBE\xD0\xB2"},
    {"Boomerang", "\xD0\x91\xD1\x83\xD0\xBC\xD0\xB5\xD1\x80\xD0\xB0\xD0\xBD\xD0\xB3"},
    {"Fire Flower", "\xD0\x9E\xD0\xB3\xD0\xBD\xD0\xB5\xD0\xBD\xD0\xBD\xD1\x8B\xD0\xB9 \xD1\x86\xD0\xB2\xD0\xB5\xD1\x82\xD0\xBE\xD0\xBA"},
    {"Freeze", "\xD0\x97\xD0\xB0\xD0\xBC\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB7\xD0\xB8\xD1\x82\xD1\x8C"},
    {"Freeze + hide", "\xD0\x97\xD0\xB0\xD0\xBC\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB7\xD0\xB8\xD1\x82\xD1\x8C + \xD1\x81\xD0\xBA\xD1\x80\xD1\x8B\xD1\x82\xD1\x8C"},
    {"Freeze timer", "\xD0\x97\xD0\xB0\xD0\xBC\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB7\xD0\xB8\xD1\x82\xD1\x8C \xD1\x82\xD0\xB0\xD0\xB9\xD0\xBC\xD0\xB5\xD1\x80"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xD0\x98\xD0\xB3\xD0\xBD\xD0\xBE\xD1\x80\xD0\xB8\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB0\xD1\x82\xD1\x8C \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD \xD0\xBE\xD1\x82 \xD0\xB2\xD1\x80\xD0\xB0\xD0\xB3\xD0\xBE\xD0\xB2 \xD0\xB8 \xD1\x88\xD0\xB8\xD0\xBF\xD0\xBE\xD0\xB2 (\xD1\x8F\xD0\xBC\xD1\x8B \xD0\xB8 \xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB0 \xD0\xBE\xD0\xBF\xD0\xB0\xD1\x81\xD0\xBD\xD1\x8B)"},
    {"Infinite lives", "\xD0\x91\xD0\xB5\xD1\x81\xD0\xBA\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x87\xD0\xBD\xD1\x8B\xD0\xB5 \xD0\xB6\xD0\xB8\xD0\xB7\xD0\xBD\xD0\xB8"},
    {"Invincible", "\xD0\x9D\xD0\xB5\xD1\x83\xD1\x8F\xD0\xB7\xD0\xB2\xD0\xB8\xD0\xBC\xD0\xBE\xD1\x81\xD1\x82\xD1\x8C"},
    {"Keep the coin counter visible in courses", "\xD0\xA1\xD1\x87\xD1\x91\xD1\x82\xD1\x87\xD0\xB8\xD0\xBA \xD0\xBC\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x82 \xD0\xB2\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD0\xB2\xD0\xB8\xD0\xB4\xD0\xB5\xD0\xBD \xD0\xBD\xD0\xB0 \xD1\x83\xD1\x80\xD0\xBE\xD0\xB2\xD0\xBD\xD1\x8F\xD1\x85"},
    {"Keep this item continuously available in the reserve slot", "\xD0\x9F\xD0\xBE\xD1\x81\xD1\x82\xD0\xBE\xD1\x8F\xD0\xBD\xD0\xBD\xD0\xBE \xD0\xB4\xD0\xB5\xD1\x80\xD0\xB6\xD0\xB0\xD1\x82\xD1\x8C \xD1\x8D\xD1\x82\xD0\xBE\xD1\x82 \xD0\xBF\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82 \xD0\xB2 \xD0\xB7\xD0\xB0\xD0\xBF\xD0\xB0\xD1\x81\xD0\xBD\xD0\xBE\xD0\xB9 \xD1\x8F\xD1\x87\xD0\xB5\xD0\xB9\xD0\xBA\xD0\xB5"},
    {"Keep your lives at 99", "\xD0\x92\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD1\x81\xD0\xBE\xD1\x85\xD1\x80\xD0\xB0\xD0\xBD\xD1\x8F\xD1\x82\xD1\x8C 99 \xD0\xB6\xD0\xB8\xD0\xB7\xD0\xBD\xD0\xB5\xD0\xB9"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xD0\x9B\xD0\xBE\xD0\xBA\xD0\xB0\xD0\xBB\xD1\x8C\xD0\xBD\xD1\x8B\xD0\xB9 \xD0\xBA\xD0\xBE\xD0\xBE\xD0\xBF \xD0\x9C\xD0\xB0\xD1\x80\xD0\xB8\xD0\xBE \xD0\xB8 \xD0\x9B\xD1\x83\xD0\xB8\xD0\xB4\xD0\xB6\xD0\xB8 (\xD0\xBD\xD0\xB0\xD0\xB6\xD0\xBC\xD0\xB8\xD1\x82\xD0\xB5 L+R \xD0\xB8\xD0\xBB\xD0\xB8 SL+SR \xD0\xBD\xD0\xB0 2-\xD0\xBC \xD0\xBA\xD0\xBE\xD0\xBD\xD1\x82\xD1\x80\xD0\xBE\xD0\xBB\xD0\xBB\xD0\xB5\xD1\x80\xD0\xB5)"},
    {"Mushroom", "\xD0\xA1\xD1\x83\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB3\xD1\x80\xD0\xB8\xD0\xB1"},
    {"No damage", "\xD0\x91\xD0\xB5\xD0\xB7 \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD\xD0\xB0"},
    {"P-Wing", "P-\xD0\xBA\xD1\x80\xD1\x8B\xD0\xBB\xD0\xBE"},
    {"Player 2 damage", "\xD0\xA3\xD1\x80\xD0\xBE\xD0\xBD 2-\xD0\xB3\xD0\xBE \xD0\xB8\xD0\xB3\xD1\x80\xD0\xBE\xD0\xBA\xD0\xB0"},
    {"Propeller Box", "\xD0\x9A\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB1\xD0\xBA\xD0\xB0-\xD0\xBF\xD1\x80\xD0\xBE\xD0\xBF\xD0\xB5\xD0\xBB\xD0\xBB\xD0\xB5\xD1\x80"},
    {"Reserve item", "\xD0\x97\xD0\xB0\xD0\xBF\xD0\xB0\xD1\x81\xD0\xBD\xD0\xBE\xD0\xB9 \xD0\xBF\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82"},
    {"Statue Leaf", "\xD0\x9B\xD0\xB8\xD1\x81\xD1\x82-\xD1\x81\xD1\x82\xD0\xB0\xD1\x82\xD1\x83\xD1\x8F"},
    {"Stop the timer from counting down, or hide it", "\xD0\x9E\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD\xD0\xBE\xD0\xB2\xD0\xB8\xD1\x82\xD1\x8C \xD0\xB8\xD0\xBB\xD0\xB8 \xD1\x81\xD0\xBA\xD1\x80\xD1\x8B\xD1\x82\xD1\x8C \xD1\x82\xD0\xB0\xD0\xB9\xD0\xBC\xD0\xB5\xD1\x80 \xD1\x83\xD1\x80\xD0\xBE\xD0\xB2\xD0\xBD\xD1\x8F"},
    {"Super Leaf", "\xD0\xA1\xD1\x83\xD0\xBF\xD0\xB5\xD1\x80\xD0\xBB\xD0\xB8\xD1\x81\xD1\x82"},
    {"Super Star", "\xD0\xA1\xD1\x83\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB7\xD0\xB2\xD0\xB5\xD0\xB7\xD0\xB4\xD0\xB0"},
    {"Two-player co-op", "\xD0\x9A\xD0\xBE\xD0\xBE\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB0\xD1\x82\xD0\xB8\xD0\xB2 \xD0\xBD\xD0\xB0 \xD0\xB4\xD0\xB2\xD0\xBE\xD0\xB8\xD1\x85"},
};
constexpr TitleUiPair kTitleUi_ja[] = {
    {"Always show coins", "\xE3\x82\xB3\xE3\x82\xA4\xE3\x83\xB3\xE6\x95\xB0\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB\xE8\xA1\xA8\xE7\xA4\xBA"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xE3\x82\xA2\xE3\x82\xB7\xE3\x82\xB9\xE3\x83\x88\xE6\xA9\x9F\xE8\x83\xBD\xEF\xBC\x9A\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x81\xAA\xE3\x81\x97\xE3\x81\xA7""2P\xE3\x82\x92\xE6\x95\xB5\xE3\x81\xAE\xE6\x94\xBB\xE6\x92\x83\xE3\x81\x8B\xE3\x82\x89\xE4\xBF\x9D\xE8\xAD\xB7"},
    {"Boomerang", "\xE3\x83\x96\xE3\x83\xBC\xE3\x83\xA1\xE3\x83\xA9\xE3\x83\xB3\xE3\x83\x95\xE3\x83\xA9\xE3\x83\xAF\xE3\x83\xBC"},
    {"Fire Flower", "\xE3\x83\x95\xE3\x82\xA1\xE3\x82\xA4\xE3\x82\xA2\xE3\x83\x95\xE3\x83\xA9\xE3\x83\xAF\xE3\x83\xBC"},
    {"Freeze", "\xE5\x81\x9C\xE6\xAD\xA2"},
    {"Freeze + hide", "\xE5\x81\x9C\xE6\xAD\xA2\xEF\xBC\x8B\xE9\x9D\x9E\xE8\xA1\xA8\xE7\xA4\xBA"},
    {"Freeze timer", "\xE5\x88\xB6\xE9\x99\x90\xE6\x99\x82\xE9\x96\x93\xE5\x81\x9C\xE6\xAD\xA2"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xE6\x95\xB5\xE3\x82\x84\xE3\x83\x88\xE3\x82\xB2\xE3\x81\xAE\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x82\x92\xE7\x84\xA1\xE5\x8A\xB9\xE5\x8C\x96\xEF\xBC\x88\xE8\x90\xBD\xE4\xB8\x8B\xE3\x81\xA8\xE6\xBA\xB6\xE5\xB2\xA9\xE3\x81\xAF\xE9\x99\xA4\xE3\x81\x8F\xEF\xBC\x89"},
    {"Infinite lives", "\xE6\xAE\x8B\xE6\xA9\x9F\xE7\x84\xA1\xE9\x99\x90"},
    {"Invincible", "\xE7\x84\xA1\xE6\x95\xB5"},
    {"Keep the coin counter visible in courses", "\xE3\x82\xB3\xE3\x83\xBC\xE3\x82\xB9\xE4\xB8\xAD\xE3\x81\xA7\xE3\x82\xB3\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xAB\xE3\x82\xA6\xE3\x83\xB3\xE3\x82\xBF\xE3\x83\xBC\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB\xE8\xA1\xA8\xE7\xA4\xBA\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Keep this item continuously available in the reserve slot", "\xE6\x8C\x87\xE5\xAE\x9A\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0\xE3\x82\x92\xE3\x82\xB9\xE3\x83\x88\xE3\x83\x83\xE3\x82\xAF\xE6\x9E\xA0\xE3\x81\xAB\xE5\xB8\xB8\xE6\x99\x82\xE8\xA3\x9C\xE5\x85\x85\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Keep your lives at 99", "\xE6\xAE\x8B\xE6\xA9\x9F\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB""99\xE3\x81\xAB\xE4\xBF\x9D\xE3\x81\xA1\xE3\x81\xBE\xE3\x81\x99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xE3\x83\x9E\xE3\x83\xAA\xE3\x82\xAA\xEF\xBC\x86\xE3\x83\xAB\xE3\x82\xA4\xE3\x83\xBC\xE3\x82\xB8\xE5\x8D\x94\xE5\x8A\x9B\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xEF\xBC\x88""2P\xE3\x82\xB3\xE3\x83\xB3\xE3\x83\x88\xE3\x83\xAD\xE3\x83\xBC\xE3\x83\xA9\xE3\x83\xBC\xE3\x81\xA7L+R\xE3\x81\xBE\xE3\x81\x9F\xE3\x81\xAFSL+SR\xEF\xBC\x89"},
    {"Mushroom", "\xE3\x82\xB9\xE3\x83\xBC\xE3\x83\x91\xE3\x83\xBC\xE3\x82\xAD\xE3\x83\x8E\xE3\x82\xB3"},
    {"No damage", "\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x81\xAA\xE3\x81\x97"},
    {"P-Wing", "P\xE3\x82\xA6\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xB0"},
    {"Player 2 damage", "2P\xE3\x81\xAE\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8"},
    {"Propeller Box", "\xE3\x83\x97\xE3\x83\xAD\xE3\x83\x9A\xE3\x83\xA9\xE3\x83\x9C\xE3\x83\x83\xE3\x82\xAF\xE3\x82\xB9"},
    {"Reserve item", "\xE3\x82\xB9\xE3\x83\x88\xE3\x83\x83\xE3\x82\xAF\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0"},
    {"Statue Leaf", "\xE5\x9C\xB0\xE8\x94\xB5\xE3\x81\x93\xE3\x81\xAE\xE3\x81\xAF"},
    {"Stop the timer from counting down, or hide it", "\xE3\x82\xB3\xE3\x83\xBC\xE3\x82\xB9\xE3\x81\xAE\xE5\x88\xB6\xE9\x99\x90\xE6\x99\x82\xE9\x96\x93\xE3\x82\x92\xE5\x81\x9C\xE6\xAD\xA2\xE3\x81\xBE\xE3\x81\x9F\xE3\x81\xAF\xE9\x9D\x9E\xE8\xA1\xA8\xE7\xA4\xBA\xE3\x81\xAB\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Super Leaf", "\xE3\x82\xB9\xE3\x83\xBC\xE3\x83\x91\xE3\x83\xBC\xE3\x81\x93\xE3\x81\xAE\xE3\x81\xAF"},
    {"Super Star", "\xE3\x82\xB9\xE3\x83\xBC\xE3\x83\x91\xE3\x83\xBC\xE3\x82\xB9\xE3\x82\xBF\xE3\x83\xBC"},
    {"Two-player co-op", "2\xE4\xBA\xBA\xE5\x8D\x94\xE5\x8A\x9B\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4"},
};
template <size_t N>
const char* FindTitleUi(const TitleUiPair (&table)[N], std::string_view key) noexcept {
    for (const TitleUiPair& entry : table) {
        if (entry.Key == key) return entry.Value;
    }
    return nullptr;
}
} // namespace

const char* TranslateSm3dlUiText(std::string_view enText, std::string_view langCode) noexcept {
    if (enText.empty() || langCode.empty() || langCode == "en") return nullptr;
    if (langCode == "de") return FindTitleUi(kTitleUi_de, enText);
    if (langCode == "fr") return FindTitleUi(kTitleUi_fr, enText);
    if (langCode == "es") return FindTitleUi(kTitleUi_es, enText);
    if (langCode == "it") return FindTitleUi(kTitleUi_it, enText);
    if (langCode == "nl") return FindTitleUi(kTitleUi_nl, enText);
    if (langCode == "pt") return FindTitleUi(kTitleUi_pt, enText);
    if (langCode == "ru") return FindTitleUi(kTitleUi_ru, enText);
    if (langCode == "ja") return FindTitleUi(kTitleUi_ja, enText);
    return nullptr;
}

} // namespace Sm3dlSwitch
