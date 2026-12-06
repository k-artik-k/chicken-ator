#pragma once
#include "assets.h"
#include "audio.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

struct SpriteInstance;

struct DisplayObj {
    uint16_t cid = 0;
    float mat[6] = {1,0,0,1,0,0};
    Cxform cx;
    uint16_t rat = 0;
    std::string nm;
    std::shared_ptr<SpriteInstance> sprite;
};

struct SpriteInstance {
    uint16_t spid = 0;
    const SpriteDef* def = nullptr;
    uint16_t frame = 1;
    bool playing = false;
    bool visible = true;
    uint16_t appliedFrame = 0;
    std::map<uint16_t, DisplayObj> disp;

    SpriteInstance(const AssetPack* pack, uint16_t id);
    void SyncToFrame(const AssetPack* pack, uint16_t target);
    void GotoAndStop(const AssetPack* pack, uint16_t f);
    void GotoAndPlay(const AssetPack* pack, uint16_t f);
    void Play() { playing = true; }
    void Stop() { playing = false; }
    void Tick(const AssetPack* pack, AudioMixer* audio, bool isBoss, bool isEnemy);
};

struct EggSlot {
    bool active = false;
    float x = -400.0f, y = -400.0f;
    std::shared_ptr<SpriteInstance> sprite;
};

struct HighScoreEntry {
    std::string name;
    int score = 0;
    std::string date;
    bool isNew = false;
};

struct ButtonHitbox {
    uint16_t bid;
    float x0, y0, x1, y1;
};

class ChickenAtorGame {
public:
    enum Mode {
        MODE_PRELOADER,
        MODE_TIMELINE,
        MODE_GAMEPLAY,
        MODE_HIGHSCORES
    };

    void Init(const AssetPack* pack, AudioMixer* audio);
    void Tick12Fps();
    void Render(Gdiplus::Graphics& g, int viewW, int viewH);

    void OnMouseMove(float sx, float sy);
    void OnMouseDown(float sx, float sy);
    void OnMouseUp(float sx, float sy);
    void OnMouseWheel(int delta);
    void OnKeyDown(UINT vk);
    void OnKeyUp(UINT vk);
    void OnChar(wchar_t ch);

    void TogglePause();
    void ToggleMute();
    void SkipIntroToMenu();
    void GoToTitleMenu();
    bool IsGameplayCursorHidden() const { return m_mode == MODE_GAMEPLAY && !m_paused; }
    std::string GetToast() const;

private:
    void stepDisplay(std::map<uint16_t, DisplayObj>& disp, const TimelineFrame& fr);
    void syncMainTo(uint32_t target);
    void playFrameSounds(uint32_t fno);
    void enterPreloader();
    void startIntro();
    void startGameplay();
    void initGameplaySprites();
    DisplayObj* findByName(const char* nm);
    void fireEgg();
    void damagePlayer();
    void triggerButton(uint16_t bid);
    void afterScoreContinue();
    void handleHighScoreClick(float sx, float sy);
    void updateButtonHover();
    bool controlActive() const;
    void tickGameplay();
    void handleBossFrame(SpriteInstance* sp);
    void drawHealthMeter(Gdiplus::Graphics& g);
    void showToast(const std::string& msg);

    void drawChar(Gdiplus::Graphics& g, uint16_t cid, uint16_t ratio, const Cxform* cx,
                  SpriteInstance* sp, const float worldMat[6]);
    void drawSprite(Gdiplus::Graphics& g, SpriteInstance* sp, const Cxform* cx, const float worldMat[6]);
    void drawButton(Gdiplus::Graphics& g, uint16_t cid, const Cxform* cx, const float worldMat[6]);
    void drawEditText(Gdiplus::Graphics& g, uint16_t cid, const Cxform* cx);
    void renderHighScores(Gdiplus::Graphics& g);

    void loadScores();
    void saveScore(const std::string& name, int sc);

    const AssetPack* m_pack = nullptr;
    AudioMixer* m_audio = nullptr;

    Mode m_mode = MODE_PRELOADER;
    uint32_t m_mainFrame = 1;
    uint32_t m_appliedMain = 0;
    std::map<uint16_t, DisplayObj> m_mainDisp;

    int m_score = 0;
    int m_xDisplay = 149;
    int m_yDisplay = 182;
    int m_shotsOnScreen = 0;
    int m_count = 0;
    int m_count2 = 0;
    int m_dead = 0;
    std::string m_myName;

    float m_mouseX = 149.0f, m_mouseY = 182.0f;
    bool m_mouseDown = false;
    bool m_keys[256] = {};
    bool m_paused = false;
    bool m_nameFocused = true;
    int m_cursorBlink = 0;
    int m_preloaderTicks = 0;

    float m_chickenX = 149.0f, m_chickenY = 182.0f;
    EggSlot m_eggs[3];
    int m_playerHitCooldown = 0;
    uint16_t m_healthFrame = 1;
    bool m_bossEndingStarted = false;

    std::vector<ButtonHitbox> m_btnBounds;
    uint16_t m_hoverBid = 0;
    uint16_t m_downBid = 0;
    bool m_streamPlayed[5] = {};

    std::vector<HighScoreEntry> m_scores;
    int m_hsScroll = 0;
    bool m_hsReturnPostGame = false;

    std::string m_toastMsg;
    DWORD m_toastUntil = 0;
};
