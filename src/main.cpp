#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <algorithm>
#include <string>

using namespace geode::prelude;

namespace {
    constexpr int MAX_BUFFER_TICKS = 80; // limite duro

    // ---- Configuracion (se lee de los ajustes de Geode) ----
    struct Config {
        bool loaded = false;
        bool enabled = true;
        int  window = 12;     // ventana efectiva en ticks (1..80)
        int  holdTicks = 2;   // duracion del click virtual
        bool p1 = true, p2 = true;
        bool cube = true, ball = true, robot = true, spider = true;
        bool practiceOnly = false;
        bool logStats = false;
        double tps = 240.0;
    };
    Config g_cfg;

    int windowForPreset(std::string const& preset, int custom) {
        if (preset == "Suave")    return 4;
        if (preset == "Normal")   return 12;
        if (preset == "Agresivo") return 30;
        return custom;
    }

    void refreshConfig() {
        auto m = Mod::get();
        g_cfg.enabled      = m->getSettingValue<bool>("enabled");
        auto preset        = m->getSettingValue<std::string>("preset");
        int custom         = static_cast<int>(m->getSettingValue<int64_t>("buffer-ticks"));
        g_cfg.window       = std::clamp(windowForPreset(preset, custom), 1, MAX_BUFFER_TICKS);
        g_cfg.holdTicks    = std::clamp(static_cast<int>(m->getSettingValue<int64_t>("hold-ticks")), 1, 10);
        g_cfg.p1           = m->getSettingValue<bool>("buffer-p1");
        g_cfg.p2           = m->getSettingValue<bool>("buffer-p2");
        g_cfg.cube         = m->getSettingValue<bool>("mode-cube");
        g_cfg.ball         = m->getSettingValue<bool>("mode-ball");
        g_cfg.robot        = m->getSettingValue<bool>("mode-robot");
        g_cfg.spider       = m->getSettingValue<bool>("mode-spider");
        g_cfg.practiceOnly = m->getSettingValue<bool>("practice-only");
        g_cfg.logStats     = m->getSettingValue<bool>("log-stats");
        g_cfg.tps          = static_cast<double>(m->getSettingValue<int64_t>("tps"));
        g_cfg.loaded = true;
    }

    // ---- Estado por jugador ----
    struct Slot {
        bool pending = false;      // click hecho en el aire, esperando aterrizar
        bool held = false;         // el boton sigue presionado
        bool wasGrounded = true;   // estado del tick anterior
        int  clickTick = 0;        // tick en que se detecto el click
        int  releaseTick = 0;      // tick en que se suelta el click virtual (0 = ninguno)
    };

    // Solo modos de suelo; nave, ufo, wave y swing no necesitan buffer
    bool modeAllowed(PlayerObject* p) {
        if (p->m_isShip || p->m_isBird || p->m_isDart || p->m_isSwing) return false;
        if (p->m_isBall)   return g_cfg.ball;
        if (p->m_isRobot)  return g_cfg.robot;
        if (p->m_isSpider) return g_cfg.spider;
        return g_cfg.cube;
    }
}

class $modify(IBGameLayer, GJBaseGameLayer) {
    struct Fields {
        int  tick = 0;
        Slot slots[2];
    };

    bool active() {
        if (!g_cfg.loaded) refreshConfig();
        if (m_isEditor || !g_cfg.enabled) return false;
        if (g_cfg.practiceOnly && !m_isPracticeMode) return false;
        return true;
    }

    // 1) Detecta TUS clicks. El click siempre pasa al juego (asi los orbes y pads
    //    siguen funcionando); si fue en el aire, se recuerda para el aterrizaje.
    void handleButton(bool down, int button, bool isPlayer1) {
        if (button != 1 || !active()) {
            return GJBaseGameLayer::handleButton(down, button, isPlayer1);
        }

        auto f = m_fields.self();
        auto& s = f->slots[isPlayer1 ? 0 : 1];
        auto* player = isPlayer1 ? m_player1 : m_player2;
        bool playerOn = isPlayer1 ? g_cfg.p1 : g_cfg.p2;

        if (down) {
            s.held = true;
            if (playerOn && player && !player->m_isOnGround && modeAllowed(player)) {
                s.pending = true;
                s.clickTick = f->tick;
            } else {
                s.pending = false;
            }
        } else {
            s.held = false;
        }

        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    // 2) Cuenta ticks y dispara el click buffereado justo al aterrizar.
    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);

        // solo contamos ticks completos (no medios ticks)
        if (isHalfTick || !active()) return;

        auto f = m_fields.self();
        f->tick++;

        // refrescar configuracion cada ~30 ticks para no leer ajustes en cada tick
        if (f->tick % 30 == 0) refreshConfig();

        for (int i = 0; i < 2; i++) {
            auto& s = f->slots[i];
            auto* player = (i == 0) ? m_player1 : m_player2;
            if (!player) continue;
            const bool isP1 = (i == 0);

            // soltar el click virtual cuando se cumple su duracion
            if (s.releaseTick != 0 && f->tick >= s.releaseTick) {
                GJBaseGameLayer::handleButton(false, 1, isP1);
                s.releaseTick = 0;
            }

            const bool grounded = player->m_isOnGround;

            if (s.pending) {
                const int waited = f->tick - s.clickTick;

                if (waited > g_cfg.window) {
                    s.pending = false; // expiro (tope 80 ticks)
                } else if (grounded && !s.wasGrounded) {
                    // aterrizaje: si ya soltaste el click, lo reproducimos ahora
                    if (!s.held) {
                        GJBaseGameLayer::handleButton(true, 1, isP1);
                        s.releaseTick = f->tick + g_cfg.holdTicks;
                    }
                    if (g_cfg.logStats) {
                        log::debug("[InputBuffer] P{} click -> aterrizaje: {} ticks ({:.1f} ms)",
                            i + 1, waited, waited * 1000.0 / g_cfg.tps);
                    }
                    s.pending = false;
                }
            }

            s.wasGrounded = grounded;
        }
    }
};
