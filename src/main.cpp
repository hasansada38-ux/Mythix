#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>

#if defined(_WIN32)
    #define NOMINMAX
    #include <Windows.h>
#endif

using namespace geode::prelude;

namespace {
    constexpr char const* NOCLIP_SETTING = "noclip";
    constexpr char const* NO_PARTICLES_SETTING = "no-particles";
    constexpr char const* LOW_LATENCY_SETTING = "low-latency";

#if defined(_WIN32)
    // Give GD's main game thread the strongest normal scheduling priority.
    // This cannot change keyboard firmware polling rate or bypass Windows input delivery.
    HANDLE g_gameThreadHandle = nullptr;
    int g_originalThreadPriority = THREAD_PRIORITY_ERROR_RETURN;

    void applyLowLatencyMode(bool enabled) {
        if (enabled) {
            // Keep the original thread handle so we can restore its priority
            // even if the toggle callback is later invoked from another thread.
            if (g_gameThreadHandle)
                return;

            HANDLE threadHandle = nullptr;
            if (!DuplicateHandle(
                GetCurrentProcess(),
                GetCurrentThread(),
                GetCurrentProcess(),
                &threadHandle,
                THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION,
                FALSE,
                0
            )) {
                return;
            }

            const int currentPriority = GetThreadPriority(threadHandle);
            if (currentPriority == THREAD_PRIORITY_ERROR_RETURN) {
                CloseHandle(threadHandle);
                return;
            }

            if (!SetThreadPriority(threadHandle, THREAD_PRIORITY_HIGHEST)) {
                CloseHandle(threadHandle);
                return;
            }

            g_originalThreadPriority = currentPriority;
            g_gameThreadHandle = threadHandle;
            return;
        }

        // Restore the exact priority captured when the mode was enabled.
        if (g_gameThreadHandle) {
            SetThreadPriority(g_gameThreadHandle, g_originalThreadPriority);
            CloseHandle(g_gameThreadHandle);
            g_gameThreadHandle = nullptr;
            g_originalThreadPriority = THREAD_PRIORITY_ERROR_RETURN;
        }
    }
#endif

    class WrenchIcon : public CCNode {
    public:
        static WrenchIcon* create() {
            auto ret = new WrenchIcon();
            if (ret && ret->init()) {
                ret->autorelease();
                return ret;
            }
            CC_SAFE_DELETE(ret);
            return nullptr;
        }

        bool init() override {
            if (!CCNode::init())
                return false;

            // A compact, centered wrench glyph. All strokes stay well inside
            // the 32x32 canvas; BasedButtonSprite applies an additional fit scale.
            this->setContentSize({32.f, 32.f});
            auto draw = CCDrawNode::create();
            if (!draw)
                return false;

            auto metal = ccc4f(1.f, 0.91f, 0.78f, 1.f);

            // Rounded handle and end cap.
            draw->drawSegment({9.5f, 9.5f}, {18.5f, 18.5f}, 2.2f, metal);
            draw->drawDot({9.5f, 9.5f}, 2.2f, metal);

            // Open jaw at the head of the wrench.
            draw->drawSegment({17.5f, 17.5f}, {23.5f, 23.5f}, 2.2f, metal);
            draw->drawSegment({17.5f, 17.5f}, {23.5f, 14.5f}, 2.2f, metal);

            this->addChild(draw);
            return true;
        }
    };

    CCLabelBMFont* makeToggleLabel(const char* text) {
        auto label = CCLabelBMFont::create(text, "bigFont.fnt");
        if (label) {
            label->setScale(0.48f);
            label->setColor(ccc3(255, 205, 160));
        }
        return label;
    }
}

class $modify(MythixPlayLayer, PlayLayer) {
    // Preserve the existing Mythix noclip behavior.
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (Mod::get()->getSettingValue<bool>(NOCLIP_SETTING))
            return;

        PlayLayer::destroyPlayer(player, object);
    }

#if defined(_WIN32)
    // Observe frame pacing while Low Latency Mode is enabled. This is
    // diagnostics only: it does not delay, skip, or modify game frames.
    void update(float dt) {
        PlayLayer::update(dt);

        if (!Mod::get()->getSettingValue<bool>(LOW_LATENCY_SETTING))
            return;

        static float sampleSeconds = 0.f;
        static double totalFrameTime = 0.0;
        static float longestFrame = 0.f;
        static unsigned int frameCount = 0;
        static unsigned int slowFrames = 0;

        sampleSeconds += dt;
        totalFrameTime += dt;
        ++frameCount;
        if (dt > longestFrame)
            longestFrame = dt;
        if (dt > (1.f / 60.f))
            ++slowFrames;

        if (sampleSeconds >= 5.f) {
            const double averageMs = frameCount
                ? (totalFrameTime * 1000.0 / frameCount)
                : 0.0;
            log::info(
                "[Mythix] Low Latency frame diagnostic: avg={:.2f} ms, max={:.2f} ms, frames over 16.67 ms={}/{}",
                averageMs,
                longestFrame * 1000.f,
                slowFrames,
                frameCount
            );

            sampleSeconds = 0.f;
            totalFrameTime = 0.0;
            longestFrame = 0.f;
            frameCount = 0;
            slowFrames = 0;
        }
    }
#endif
};

// Suppress Cocos particle-system rendering while a level is active.
// This catches particle systems created by level objects and player effects.
class $modify(MythixParticleSystem, CCParticleSystemQuad) {
    void draw() {
        if (PlayLayer::get() && Mod::get()->getSettingValue<bool>(NO_PARTICLES_SETTING))
            return;

        CCParticleSystemQuad::draw();
    }
};

class $modify(MythixPauseLayer, PauseLayer) {
    struct Fields {
        CCLayerColor* panel = nullptr;
        CCLabelBMFont* noclipLabel = nullptr;
        CCLabelBMFont* particlesLabel = nullptr;
#if defined(_WIN32)
        CCLabelBMFont* latencyLabel = nullptr;
#endif
    };

    void refreshNoclipLabel() {
        if (!m_fields->noclipLabel)
            return;
        bool enabled = Mod::get()->getSettingValue<bool>(NOCLIP_SETTING);
        m_fields->noclipLabel->setString(enabled ? "[X]  NOCLIP" : "[ ]  NOCLIP");
        m_fields->noclipLabel->setColor(enabled ? ccc3(255, 125, 55) : ccc3(255, 205, 160));
    }

    void refreshParticlesLabel() {
        if (!m_fields->particlesLabel)
            return;
        bool enabled = Mod::get()->getSettingValue<bool>(NO_PARTICLES_SETTING);
        m_fields->particlesLabel->setString(enabled ? "[X]  NO PARTICLES" : "[ ]  NO PARTICLES");
        m_fields->particlesLabel->setColor(enabled ? ccc3(255, 125, 55) : ccc3(255, 205, 160));
    }

    void onToggleNoclip(CCObject*) {
        bool enabled = !Mod::get()->getSettingValue<bool>(NOCLIP_SETTING);
        Mod::get()->setSettingValue<bool>(NOCLIP_SETTING, enabled);
        refreshNoclipLabel();
    }

    void onToggleParticles(CCObject*) {
        bool enabled = !Mod::get()->getSettingValue<bool>(NO_PARTICLES_SETTING);
        Mod::get()->setSettingValue<bool>(NO_PARTICLES_SETTING, enabled);
        refreshParticlesLabel();
    }

#if defined(_WIN32)
    void refreshLatencyLabel() {
        if (!m_fields->latencyLabel)
            return;
        bool enabled = Mod::get()->getSettingValue<bool>(LOW_LATENCY_SETTING);
        m_fields->latencyLabel->setString(enabled ? "[X]  LOW LATENCY" : "[ ]  LOW LATENCY");
        m_fields->latencyLabel->setColor(enabled ? ccc3(255, 125, 55) : ccc3(255, 205, 160));
    }

    void onToggleLowLatency(CCObject*) {
        bool enabled = !Mod::get()->getSettingValue<bool>(LOW_LATENCY_SETTING);
        Mod::get()->setSettingValue<bool>(LOW_LATENCY_SETTING, enabled);
        applyLowLatencyMode(enabled);
        refreshLatencyLabel();
    }
#endif

    void onCloseUtilities(CCObject*) {
        if (m_fields->panel)
            m_fields->panel->setVisible(false);
    }

    void onOpenUtilities(CCObject*) {
        if (m_fields->panel) {
            refreshNoclipLabel();
            refreshParticlesLabel();
#if defined(_WIN32)
            applyLowLatencyMode(Mod::get()->getSettingValue<bool>(LOW_LATENCY_SETTING));
            refreshLatencyLabel();
#endif
            m_fields->panel->setVisible(true);
        }
    }

    void createUtilitiesPanel() {
        if (m_fields->panel)
            return;

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto panel = CCLayerColor::create(ccc4(19, 11, 13, 248), 300.f, 210.f);
        if (!panel)
            return;

        panel->setPosition({
            (winSize.width - 300.f) / 2.f,
            (winSize.height - 210.f) / 2.f
        });
        panel->setZOrder(10000);
        this->addChild(panel);
        m_fields->panel = panel;

        auto top = CCLayerColor::create(ccc4(72, 27, 19, 255), 300.f, 38.f);
        panel->addChild(top);

        auto title = CCLabelBMFont::create("MYTHIX UTILITIES", "bigFont.fnt");
        if (title) {
            title->setScale(0.62f);
            title->setColor(ccc3(255, 145, 65));
            title->setPosition({150.f, 19.f});
            top->addChild(title);
        }

        m_fields->noclipLabel = makeToggleLabel("[ ]  NOCLIP");
        m_fields->particlesLabel = makeToggleLabel("[ ]  NO PARTICLES");
#if defined(_WIN32)
        m_fields->latencyLabel = makeToggleLabel("[ ]  LOW LATENCY");
#endif

        auto noclipButton = CCMenuItemLabel::create(
            m_fields->noclipLabel, this, menu_selector(MythixPauseLayer::onToggleNoclip)
        );
        auto particlesButton = CCMenuItemLabel::create(
            m_fields->particlesLabel, this, menu_selector(MythixPauseLayer::onToggleParticles)
        );
#if defined(_WIN32)
        auto latencyButton = CCMenuItemLabel::create(
            m_fields->latencyLabel, this, menu_selector(MythixPauseLayer::onToggleLowLatency)
        );
#endif

        if (noclipButton)
            noclipButton->setPosition({150.f, 148.f});
        if (particlesButton)
            particlesButton->setPosition({150.f, 112.f});
#if defined(_WIN32)
        if (latencyButton)
            latencyButton->setPosition({150.f, 76.f});
#endif

        auto closeLabel = CCLabelBMFont::create("CLOSE", "bigFont.fnt");
        if (closeLabel) {
            closeLabel->setScale(0.42f);
            closeLabel->setColor(ccc3(255, 174, 104));
        }
        auto closeButton = closeLabel
            ? CCMenuItemLabel::create(closeLabel, this, menu_selector(MythixPauseLayer::onCloseUtilities))
            : nullptr;
        if (closeButton)
            closeButton->setPosition({150.f, 24.f});

        auto menu = CCMenu::create();
        if (menu) {
            menu->setPosition({0.f, 0.f});
            if (noclipButton) menu->addChild(noclipButton);
            if (particlesButton) menu->addChild(particlesButton);
#if defined(_WIN32)
            if (latencyButton) menu->addChild(latencyButton);
#endif
            if (closeButton) menu->addChild(closeButton);
            panel->addChild(menu);
        }

        refreshNoclipLabel();
        refreshParticlesLabel();
#if defined(_WIN32)
        refreshLatencyLabel();
#endif
        panel->setVisible(false);
    }

    void onMythixUtilities(CCObject*) {
        createUtilitiesPanel();
        if (m_fields->panel) {
            refreshNoclipLabel();
            refreshParticlesLabel();
#if defined(_WIN32)
            applyLowLatencyMode(Mod::get()->getSettingValue<bool>(LOW_LATENCY_SETTING));
            refreshLatencyLabel();
#endif
            m_fields->panel->setVisible(true);
        }
    }

    void customSetup() {
        PauseLayer::customSetup();

        createUtilitiesPanel();

        auto icon = WrenchIcon::create();
        if (!icon)
            return;

        auto buttonSprite = CircleButtonSprite::create(
            icon, CircleBaseColor::Green, CircleBaseSize::MediumAlt
        );
        if (!buttonSprite)
            return;
        // Explicitly constrain the wrench glyph to the safe inner area of the circle.
        buttonSprite->setTopRelativeScale(0.45f);
        buttonSprite->setScale(0.6f);

        auto button = CCMenuItemSpriteExtra::create(
            buttonSprite, this, menu_selector(MythixPauseLayer::onMythixUtilities)
        );
        if (!button)
            return;
        button->setID("mythix-utilities-button");

        if (auto menu = this->getChildByID("right-button-menu")) {
            menu->addChild(button);
            menu->updateLayout();
        }
        else {
            // Fallback for layouts where the game's right-side menu ID is unavailable.
            auto fallbackMenu = CCMenu::create(button, nullptr);
            if (!fallbackMenu)
                return;
            auto winSize = CCDirector::sharedDirector()->getWinSize();
            fallbackMenu->setPosition({winSize.width - 38.f, winSize.height - 42.f});
            this->addChild(fallbackMenu, 10001);
        }
    }
};
