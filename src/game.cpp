#include "game.h"
#include "renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

using namespace Gdiplus;

static Cxform combineCx(const Cxform* parent, const Cxform* child) {
    if (!parent) return child ? *child : Cxform{};
    if (!child) return *parent;
    Cxform r;
    for (int i = 0; i < 4; i++) {
        r.mul[i] = (int16_t)((parent->mul[i] * child->mul[i]) / 256);
        r.add[i] = (int16_t)((parent->mul[i] * child->add[i]) / 256 + parent->add[i]);
    }
    return r;
}

static void mulMat(float out[6], const float a[6], const float b[6]) {
    out[0] = a[0]*b[0] + a[2]*b[1];
    out[1] = a[1]*b[0] + a[3]*b[1];
    out[2] = a[0]*b[2] + a[2]*b[3];
    out[3] = a[1]*b[2] + a[3]*b[3];
    out[4] = a[0]*b[4] + a[2]*b[5] + a[4];
    out[5] = a[1]*b[4] + a[3]*b[5] + a[5];
}

static void applyMatPt(const float m[6], float x, float y, float& ox, float& oy) {
    ox = m[0]*x + m[2]*y + m[4];
    oy = m[1]*x + m[3]*y + m[5];
}

// =============================================================================
// SpriteInstance
// =============================================================================
SpriteInstance::SpriteInstance(const AssetPack* pack, uint16_t id) : spid(id) {
    auto it = pack->sprites.find(id);
    def = (it != pack->sprites.end()) ? &it->second : nullptr;
    playing = (def && def->fc > 1);
    SyncToFrame(pack, 1);
}

static void stepSpriteDisp(const AssetPack* pack, std::map<uint16_t, DisplayObj>& disp, const TimelineFrame& fr) {
    for (uint16_t d : fr.removes) disp.erase(d);
    for (const auto& pl : fr.places) {
        auto it = disp.find(pl.depth);
        if ((pl.flags & 2) || it == disp.end()) {
            DisplayObj obj;
            if (it != disp.end() && (pl.flags & 1)) {
                memcpy(obj.mat, it->second.mat, sizeof(obj.mat));
                obj.cx = it->second.cx;
                obj.nm = it->second.nm;
            }
            obj.cid = pl.cid;
            if (pl.flags & 4) memcpy(obj.mat, pl.mat, sizeof(obj.mat));
            if (pl.flags & 8) obj.cx = pl.cx;
            if (pl.flags & 16) obj.rat = pl.rat;
            if (pl.flags & 32) obj.nm = pl.nm;
            if (pack->sprites.count(obj.cid)) {
                obj.sprite = std::make_shared<SpriteInstance>(pack, obj.cid);
            }
            disp[pl.depth] = std::move(obj);
        } else {
            DisplayObj& obj = it->second;
            if (pl.flags & 4) memcpy(obj.mat, pl.mat, sizeof(obj.mat));
            if (pl.flags & 8) obj.cx = pl.cx;
            if (pl.flags & 16) obj.rat = pl.rat;
            if (pl.flags & 32) obj.nm = pl.nm;
        }
    }
}

void SpriteInstance::SyncToFrame(const AssetPack* pack, uint16_t target) {
    if (!def) return;
    if (target < appliedFrame || appliedFrame == 0) {
        disp.clear();
        appliedFrame = 0;
    }
    uint16_t lim = std::min(target, def->fc);
    for (uint16_t f = appliedFrame + 1; f <= lim; f++) {
        stepSpriteDisp(pack, disp, def->frames[f - 1]);
    }
    appliedFrame = lim;
}

void SpriteInstance::GotoAndStop(const AssetPack* pack, uint16_t f) {
    if (!def) return;
    frame = std::max<uint16_t>(1, std::min(def->fc, f));
    playing = false;
    SyncToFrame(pack, frame);
}

void SpriteInstance::GotoAndPlay(const AssetPack* pack, uint16_t f) {
    if (!def) return;
    frame = std::max<uint16_t>(1, std::min(def->fc, f));
    playing = true;
    SyncToFrame(pack, frame);
}

void SpriteInstance::Tick(const AssetPack* pack, AudioMixer* audio, bool, bool) {
    for (auto& kv : disp) {
        if (kv.second.sprite) kv.second.sprite->Tick(pack, audio, false, false);
    }
    if (playing && def && def->fc > 1) {
        uint16_t nxt = frame + 1;
        if (nxt > def->fc) nxt = 1;
        frame = nxt;
        SyncToFrame(pack, frame);
        if (audio && frame >= 1 && frame <= def->frames.size()) {
            for (const auto& s : def->frames[frame - 1].sounds) {
                if (!s.stop) audio->Play(s.id, s.loops, s.env);
            }
        }
    }
}

// =============================================================================
// ChickenAtorGame
// =============================================================================
void ChickenAtorGame::Init(const AssetPack* pack, AudioMixer* audio) {
    m_pack = pack;
    m_audio = audio;
    for (int i = 0; i < 3; i++) {
        m_eggs[i].sprite = std::make_shared<SpriteInstance>(m_pack, 193);
    }
    loadScores();
    GoToTitleMenu();
}

void ChickenAtorGame::stepDisplay(std::map<uint16_t, DisplayObj>& disp, const TimelineFrame& fr) {
    stepSpriteDisp(m_pack, disp, fr);
}

void ChickenAtorGame::syncMainTo(uint32_t target) {
    bool preserveGameplay = (m_mode == MODE_GAMEPLAY && target < m_appliedMain && m_appliedMain > 0);
    uint16_t savedBhFrame = 1;
    uint16_t savedBossFrame = 1;
    bool savedBossVis = true, savedBossPlay = false, hasBoss = false, hasBh = false;
    if (preserveGameplay) {
        if (DisplayObj* bh = findByName("bosshealth")) {
            if (bh->sprite) { savedBhFrame = bh->sprite->frame; hasBh = true; }
        }
        if (DisplayObj* bs = findByName("boss")) {
            if (bs->sprite) {
                savedBossFrame = bs->sprite->frame;
                savedBossVis = bs->sprite->visible;
                savedBossPlay = bs->sprite->playing;
                hasBoss = true;
            }
        }
    }

    if (target < m_appliedMain || m_appliedMain == 0) {
        m_mainDisp.clear();
        m_appliedMain = 0;
    }
    uint32_t lim = std::min<uint32_t>(target, (uint32_t)m_pack->mainFrames.size());
    for (uint32_t f = m_appliedMain + 1; f <= lim; f++) {
        stepDisplay(m_mainDisp, m_pack->mainFrames[f - 1]);
    }
    m_appliedMain = lim;

    if (preserveGameplay) {
        if (DisplayObj* h = findByName("health")) {
            if (h->sprite) h->sprite->GotoAndStop(m_pack, m_healthFrame);
        }
        if (hasBh) {
            if (DisplayObj* bh = findByName("bosshealth")) {
                if (bh->sprite) bh->sprite->GotoAndStop(m_pack, savedBhFrame);
            }
        }
        if (hasBoss) {
            if (DisplayObj* bs = findByName("boss")) {
                if (bs->sprite) {
                    bs->sprite->GotoAndStop(m_pack, savedBossFrame);
                    bs->sprite->visible = savedBossVis;
                    bs->sprite->playing = savedBossPlay;
                }
            }
        }
    }
}

void ChickenAtorGame::playFrameSounds(uint32_t fno) {
    if (fno >= 1 && fno <= m_pack->mainFrames.size()) {
        for (const auto& s : m_pack->mainFrames[fno - 1].sounds) {
            if (!s.stop) m_audio->Play(s.id, s.loops, s.env);
        }
    }
    struct StreamCue { uint32_t frame; uint16_t id; int idx; };
    static const StreamCue cues[] = {
        {31, 1001, 0}, {533, 1002, 1}, {614, 1003, 2}, {682, 1004, 3}, {3993, 1005, 4}
    };
    for (const auto& c : cues) {
        if (fno == c.frame && !m_streamPlayed[c.idx]) {
            m_streamPlayed[c.idx] = true;
            m_audio->Play(c.id, 1, {});
        }
    }
}

void ChickenAtorGame::enterPreloader() {
    m_audio->StopAll();
    memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
    m_mode = MODE_PRELOADER;
    m_mainFrame = 3;
    m_preloaderTicks = 0;
    syncMainTo(3);
    m_audio->Play(2, 999, {});
}

void ChickenAtorGame::startIntro() {
    m_audio->StopAll();
    memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
    m_paused = false;
    m_mode = MODE_TIMELINE;
    m_mainFrame = 31;
    syncMainTo(31);
    playFrameSounds(31);
}

void ChickenAtorGame::SkipIntroToMenu() {
    m_audio->StopAll();
    memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
    m_paused = false;
    m_mode = MODE_TIMELINE;
    m_mainFrame = 685;
    syncMainTo(685);
    playFrameSounds(685);
}

void ChickenAtorGame::GoToTitleMenu() {
    m_audio->StopAll();
    memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
    m_paused = false;
    m_mode = MODE_TIMELINE;
    m_mainFrame = 692;
    syncMainTo(692);
}

void ChickenAtorGame::startGameplay() {
    m_audio->StopAll();
    memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
    m_paused = false;
    m_mode = MODE_GAMEPLAY;
    m_score = 0;
    m_count = 0;
    m_count2 = 0;
    m_dead = 0;
    m_shotsOnScreen = 0;
    m_playerHitCooldown = 0;
    m_healthFrame = 1;
    m_bossEndingStarted = false;
    m_chickenX = m_mouseX;
    m_chickenY = m_mouseY;
    m_xDisplay = (int)std::lround(m_chickenX);
    m_yDisplay = (int)std::lround(m_chickenY);
    for (int i = 0; i < 3; i++) {
        m_eggs[i].active = false;
        m_eggs[i].x = -400.0f;
        m_eggs[i].y = -400.0f;
    }
    m_mainFrame = 1149;
    syncMainTo(1149);
    initGameplaySprites();
    playFrameSounds(1149);
}

void ChickenAtorGame::initGameplaySprites() {
    for (auto& kv : m_mainDisp) {
        if (!kv.second.sprite) continue;
        const std::string& nm = kv.second.nm;
        if (nm == "health" || nm == "bosshealth") {
            kv.second.sprite->GotoAndStop(m_pack, 1);
        } else if (nm == "badguy1" || nm == "badguy2" || nm == "badfish1" || nm == "boss") {
            kv.second.sprite->GotoAndStop(m_pack, 1);
            kv.second.sprite->visible = true;
        }
    }
}

DisplayObj* ChickenAtorGame::findByName(const char* nm) {
    for (auto& kv : m_mainDisp) {
        if (kv.second.nm == nm) return &kv.second;
    }
    return nullptr;
}

bool ChickenAtorGame::controlActive() const {
    return m_mode == MODE_GAMEPLAY && !m_paused && !m_bossEndingStarted &&
           (m_mainFrame < 1824 || (m_mainFrame >= 1889 && m_mainFrame <= 2050));
}

void ChickenAtorGame::fireEgg() {
    for (int i = 0; i < 3; i++) {
        if (!m_eggs[i].active) {
            m_eggs[i].active = true;
            m_eggs[i].x = m_chickenX;
            m_eggs[i].y = m_chickenY + 19.0f;
            m_eggs[i].sprite->GotoAndPlay(m_pack, 1);
            int cnt = 0;
            for (int j = 0; j < 3; j++) if (m_eggs[j].active) cnt++;
            m_shotsOnScreen = cnt;
            m_audio->Play(197, 1, {{0, 1.0f, 0.0f}, {83062, 0.0f, 1.0f}});
            return;
        }
    }
}

void ChickenAtorGame::damagePlayer() {
    if (m_playerHitCooldown > 0 || m_dead != 0) return;
    m_playerHitCooldown = 6;
    DisplayObj* h = findByName("health");
    if (m_healthFrame < 11) {
        m_healthFrame++;
        if (h && h->sprite) h->sprite->GotoAndStop(m_pack, m_healthFrame);
        m_audio->Play(104, 1, {});
        if (m_healthFrame >= 11) m_dead = 1;
    }
}

void ChickenAtorGame::handleBossFrame(SpriteInstance* sp) {
    uint16_t f = sp->frame;
    if (f <= 101 && (f % 2 == 1)) sp->Stop();
    if (f==9||f==19||f==29||f==39||f==41||f==49||f==59||f==69||f==79||f==89||f==99) {
        DisplayObj* bh = findByName("bosshealth");
        if (bh && bh->sprite && bh->sprite->frame < 12) {
            uint16_t nf = bh->sprite->frame + 1;
            bh->sprite->GotoAndStop(m_pack, nf);
            static const uint16_t sids[] = {0,0,240,241,242,242,240,242,0,245,0,0,0};
            if (nf < 13 && sids[nf]) m_audio->Play(sids[nf], 1, {});
        }
    }
    if (f == 82) {
        m_audio->StopAll();
    } else if (f == 83) {
        m_audio->Play(249, 999, {});
    } else if (f == 105) {
        m_audio->StopAll();
    } else if (f == 106) {
        m_audio->Play(250, 1, {});
    } else if (f == 108) {
        m_bossEndingStarted = true;
    } else if (f == 137) {
        sp->visible = false;
    } else if (f == 138) {
        sp->Stop();
        m_bossEndingStarted = false;
        m_mode = MODE_TIMELINE;
        m_mainFrame = 2051;
        syncMainTo(2051);
    }
}

void ChickenAtorGame::Tick12Fps() {
    m_cursorBlink = (m_cursorBlink + 1) % 12;
    if (m_paused) return;

    if (controlActive()) {
        const float spd = 16.0f;
        if (m_keys[VK_LEFT] || m_keys['A']) m_chickenX = std::max(0.0f, m_chickenX - spd);
        if (m_keys[VK_RIGHT] || m_keys['D']) m_chickenX = std::min(550.0f, m_chickenX + spd);
        if (m_keys[VK_UP] || m_keys['W']) m_chickenY = std::max(0.0f, m_chickenY - spd);
        if (m_keys[VK_DOWN] || m_keys['S']) m_chickenY = std::min(400.0f, m_chickenY + spd);
        m_xDisplay = (int)std::lround(m_chickenX);
        m_yDisplay = (int)std::lround(m_chickenY);
    }

    if (m_mode == MODE_PRELOADER) {
        for (auto& kv : m_mainDisp) if (kv.second.sprite) kv.second.sprite->Tick(m_pack, m_audio, false, false);
        if (++m_preloaderTicks >= 18) startIntro();
        return;
    }

    if (m_mode == MODE_HIGHSCORES) return;

    if (m_mode == MODE_TIMELINE) {
        for (auto& kv : m_mainDisp) if (kv.second.sprite) kv.second.sprite->Tick(m_pack, m_audio, false, false);
        if (m_mainFrame==692 || m_mainFrame==1118 || m_mainFrame==1119 || m_mainFrame==2178 ||
            m_mainFrame==2458 || m_mainFrame==2945 || m_mainFrame==2948 || m_mainFrame==4064) {
            return;
        }
        uint32_t nxt = m_mainFrame + 1;
        if (m_mainFrame == 2087) nxt = 2945;
        else if (m_mainFrame == 2198) nxt = 2051;
        else if (m_mainFrame == 3374) { m_audio->StopAll(); nxt = 3470; }
        else if (nxt > 4064) nxt = 4064;
        m_mainFrame = nxt;
        syncMainTo(nxt);
        playFrameSounds(nxt);
        return;
    }

    if (m_mode == MODE_GAMEPLAY) tickGameplay();
}

void ChickenAtorGame::tickGameplay() {
    if (m_playerHitCooldown > 0) m_playerHitCooldown--;

    if (m_dead != 0 && m_mainFrame < 2148) {
        m_audio->StopAll();
        m_mode = MODE_TIMELINE;
        m_mainFrame = 2148;
        syncMainTo(2148);
        playFrameSounds(2148);
        return;
    }

    int activeEggs = 0;
    for (int i = 0; i < 3; i++) {
        if (!m_eggs[i].active) continue;
        m_eggs[i].x += 40.0f;
        m_eggs[i].sprite->Tick(m_pack, nullptr, false, false);
        if (m_eggs[i].x > 550.0f) {
            m_eggs[i].active = false;
            m_eggs[i].x = -400.0f;
        } else {
            activeEggs++;
        }
    }
    m_shotsOnScreen = activeEggs;

    for (auto& kv : m_mainDisp) {
        if (!kv.second.sprite) continue;
        auto* sp = kv.second.sprite.get();
        bool wasPlaying = sp->playing;
        sp->Tick(m_pack, m_audio, false, false);
        if (wasPlaying) {
            if (sp->spid == 151) {
                if (sp->frame == 1) sp->visible = true;
                if (sp->frame == 1 || sp->frame == 3 || sp->frame >= 8) sp->Stop();
                if (sp->frame == 8 && sp->visible) {
                    sp->visible = false;
                    m_score += 500;
                }
            } else if (sp->spid == 162) {
                if (sp->frame == 1) sp->visible = true;
                if (sp->frame == 1 || sp->frame == 3 || sp->frame >= 6) sp->Stop();
                if (sp->frame == 5 && sp->visible) {
                    sp->visible = false;
                    m_score += 450;
                }
            } else if (sp->spid == 251) {
                handleBossFrame(sp);
            }
        }
    }

    DisplayObj* bg1 = findByName("badguy1");
    DisplayObj* bg2 = findByName("badguy2");
    DisplayObj* bf1 = findByName("badfish1");
    DisplayObj* boss = findByName("boss");

    for (int i = 0; i < 3; i++) {
        if (!m_eggs[i].active) continue;
        float ex = m_eggs[i].x, ey = m_eggs[i].y;
        for (DisplayObj* bg : {bg1, bg2}) {
            if (bg && bg->sprite && bg->sprite->visible && bg->sprite->frame < 5) {
                float gx = bg->mat[4] - ex, gy = bg->mat[5] - ey;
                if (-40.0f < gx && gx < 80.0f && -20.0f < gy && gy < 30.0f) bg->sprite->Play();
            }
        }
        if (bf1 && bf1->sprite && bf1->sprite->visible && bf1->sprite->frame < 5) {
            float fx = bf1->mat[4] - ex, fy = bf1->mat[5] - ey;
            if (0.0f < fx && fx < 60.0f && -80.0f < fy && fy < 20.0f) bf1->sprite->Play();
        }
        if (boss && boss->sprite && boss->sprite->visible && boss->sprite->frame < 106) {
            float fx = boss->mat[4] - ex, fy = boss->mat[5] - ey;
            if (0.0f < fx && fx < 60.0f && 40.0f < fy && fy < 140.0f) boss->sprite->Play();
        }
    }

    for (DisplayObj* bg : {bg1, bg2}) {
        if (bg && bg->sprite && bg->sprite->visible && bg->sprite->frame < 5) {
            float dx = bg->mat[4] - m_chickenX, dy = bg->mat[5] - m_chickenY;
            if (-40.0f < dx && dx < 80.0f && -40.0f < dy && dy < 30.0f) damagePlayer();
        }
    }
    if (bf1 && bf1->sprite && bf1->sprite->visible && bf1->sprite->frame < 5) {
        float fx = bf1->mat[4] - m_chickenX, fy = bf1->mat[5] - m_chickenY;
        if (-60.0f < fx && fx < 60.0f && -65.0f < fy && fy < 20.0f) damagePlayer();
    }
    if (boss && boss->sprite && boss->sprite->visible && boss->sprite->frame < 101) {
        float bx = boss->mat[4] - m_chickenX, by = boss->mat[5] - m_chickenY;
        if (-100.0f < bx && bx < 150.0f && -65.0f < by && by < 130.0f) damagePlayer();
    }

    if (m_bossEndingStarted) return;

    uint32_t nxt = m_mainFrame + 1;
    if (m_mainFrame == 1333) {
        m_count++;
        if (m_count < 3) nxt = 1154;
    } else if (m_mainFrame == 1578) {
        m_count2++;
        if (m_count2 < 2) nxt = 1334;
    } else if (m_mainFrame == 1658) {
        m_count++;
        if (m_count < 9) nxt = 1629;
    } else if (m_mainFrame == 1718) {
        m_count++;
        if (m_count < 14) nxt = 1659;
        else m_audio->StopAll();
    } else if (m_mainFrame == 2050) {
        nxt = 1935;
    }

    m_mainFrame = nxt;
    syncMainTo(nxt);
    playFrameSounds(nxt);

    auto resetSp = [&](const char* nm) {
        DisplayObj* o = findByName(nm);
        if (o && o->sprite) { o->sprite->visible = true; o->sprite->GotoAndStop(m_pack, 1); }
    };
    if (nxt==1207||nxt==1255||nxt==1299||nxt==1334||nxt==1404||nxt==1466||nxt==1514||nxt==1661||nxt==1691) resetSp("badguy1");
    if (nxt==1199||nxt==1255||nxt==1299||nxt==1334||nxt==1445||nxt==1501) resetSp("badguy2");
    if (nxt==1629||nxt==1644||nxt==1659||nxt==1674||nxt==1689||nxt==1704) resetSp("badfish1");
    if (nxt == 1892) resetSp("boss");
    if (nxt == 1890) resetSp("bosshealth");
}

void ChickenAtorGame::triggerButton(uint16_t bid) {
    if (bid == 81 || bid == 84 || bid == 265) {
        startGameplay();
    } else if (bid == 83) {
        m_audio->StopAll();
        memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
        m_mode = MODE_TIMELINE;
        m_mainFrame = 3470;
        syncMainTo(3470);
        playFrameSounds(3470);
    } else if (bid == 87) {
        m_mode = MODE_TIMELINE;
        m_mainFrame = 1081;
        syncMainTo(1081);
    } else if (bid == 88) {
        loadScores();
        m_hsReturnPostGame = false;
        m_hsScroll = 0;
        m_mode = MODE_HIGHSCORES;
    } else if (bid == 176) {
        m_mainFrame = 1119; syncMainTo(1119);
    } else if (bid == 183) {
        m_mainFrame = 1118; syncMainTo(1118);
    } else if (bid == 184) {
        GoToTitleMenu();
    } else if (bid == 279) {
        saveScore(m_myName, m_score);
        m_hsReturnPostGame = true;
        m_hsScroll = 0;
        m_mode = MODE_HIGHSCORES;
    } else if (bid == 281) {
        afterScoreContinue();
    } else if (bid == 316) {
        GoToTitleMenu();
    } else if (bid == 319) {
        showToast("Original 2000 Credits Link: beastywhoopass.com (Offline Mode)");
    }
}

void ChickenAtorGame::afterScoreContinue() {
    m_audio->StopAll();
    memset(m_streamPlayed, 0, sizeof(m_streamPlayed));
    m_mode = MODE_TIMELINE;
    if (m_score > 9999) {
        m_mainFrame = 2950;
        syncMainTo(2950);
        playFrameSounds(2950);
    } else {
        m_mainFrame = 2948;
        syncMainTo(2948);
    }
}

void ChickenAtorGame::handleHighScoreClick(float sx, float sy) {
    if (sx >= 190 && sx <= 360 && sy >= 352 && sy <= 386) {
        if (m_hsReturnPostGame) afterScoreContinue();
        else GoToTitleMenu();
    } else if (m_hsReturnPostGame && sx >= 40 && sx <= 165 && sy >= 352 && sy <= 386) {
        GoToTitleMenu();
    }
}

void ChickenAtorGame::updateButtonHover() {
    uint16_t hit = 0;
    for (int i = (int)m_btnBounds.size() - 1; i >= 0; i--) {
        const auto& b = m_btnBounds[i];
        if (m_mouseX >= b.x0 && m_mouseX <= b.x1 && m_mouseY >= b.y0 && m_mouseY <= b.y1) {
            hit = b.bid; break;
        }
    }
    m_hoverBid = hit;
}

void ChickenAtorGame::OnMouseMove(float sx, float sy) {
    m_mouseX = std::max(0.0f, std::min(550.0f, sx));
    m_mouseY = std::max(0.0f, std::min(400.0f, sy));
    if (controlActive()) {
        m_chickenX = m_mouseX;
        m_chickenY = m_mouseY;
        m_xDisplay = (int)std::lround(m_chickenX);
        m_yDisplay = (int)std::lround(m_chickenY);
    }
    updateButtonHover();
}

void ChickenAtorGame::OnMouseDown(float sx, float sy) {
    m_mouseX = std::max(0.0f, std::min(550.0f, sx));
    m_mouseY = std::max(0.0f, std::min(400.0f, sy));
    m_mouseDown = true;

    if (m_mode == MODE_PRELOADER) { startIntro(); return; }
    if (m_mode == MODE_HIGHSCORES) { handleHighScoreClick(m_mouseX, m_mouseY); return; }
    if (controlActive()) { fireEgg(); return; }

    updateButtonHover();
    m_downBid = m_hoverBid;
    if (m_mode == MODE_TIMELINE && m_mainFrame == 2945) {
        if (sx >= 160 && sx <= 400 && sy >= 188 && sy <= 225) m_nameFocused = true;
    }
}

void ChickenAtorGame::OnMouseUp(float sx, float sy) {
    OnMouseMove(sx, sy);
    m_mouseDown = false;
    if (m_downBid != 0 && m_downBid == m_hoverBid) {
        triggerButton(m_downBid);
    }
    m_downBid = 0;
}

void ChickenAtorGame::OnMouseWheel(int delta) {
    if (m_mode == MODE_HIGHSCORES) {
        int mx = std::max(0, (int)m_scores.size() - 10);
        m_hsScroll = std::max(0, std::min(mx, m_hsScroll - (delta > 0 ? 2 : -2)));
    }
}

void ChickenAtorGame::OnKeyDown(UINT vk) {
    if (vk < 256) m_keys[vk] = true;
    if (m_mode == MODE_TIMELINE && m_mainFrame == 2945 && m_nameFocused) {
        if (vk == VK_BACK && !m_myName.empty()) { m_myName.pop_back(); return; }
        if (vk == VK_RETURN) { triggerButton(279); return; }
    }
    if (vk == 'M') ToggleMute();
    else if (vk == VK_ESCAPE) {
        if (m_mode == MODE_HIGHSCORES || (m_mode == MODE_TIMELINE && m_mainFrame >= 3470)) GoToTitleMenu();
        else if (m_mode == MODE_GAMEPLAY || (m_mode == MODE_TIMELINE && m_mainFrame >= 1081)) TogglePause();
    } else if (vk == 'P') {
        if (m_mode == MODE_HIGHSCORES) GoToTitleMenu();
        else if (m_mode == MODE_GAMEPLAY || (m_mode == MODE_TIMELINE && m_mainFrame >= 1081)) TogglePause();
    } else if (vk == 'R') {
        if (m_mode == MODE_PRELOADER || (m_mode == MODE_TIMELINE && m_mainFrame >= 31 && m_mainFrame < 685)) {
            SkipIntroToMenu();
        }
    } else if ((vk == 'F' || vk == VK_SPACE) && controlActive()) {
        fireEgg();
    } else if (vk == VK_RETURN && m_mode == MODE_PRELOADER) {
        startIntro();
    }
}

void ChickenAtorGame::OnKeyUp(UINT vk) {
    if (vk < 256) m_keys[vk] = false;
}

void ChickenAtorGame::OnChar(wchar_t ch) {
    if (m_mode == MODE_TIMELINE && m_mainFrame == 2945 && m_nameFocused) {
        if (ch >= 32 && ch < 127 && m_myName.size() < 18) {
            m_myName.push_back((char)ch);
        }
    }
}

void ChickenAtorGame::TogglePause() {
    if (m_mode != MODE_GAMEPLAY && m_mode != MODE_TIMELINE) return;
    m_paused = !m_paused;
    showToast(m_paused ? "Paused (Press P to Resume)" : "Resumed");
}

void ChickenAtorGame::ToggleMute() {
    bool nm = !m_audio->IsMuted();
    m_audio->SetMuted(nm);
    showToast(nm ? "Sound: OFF (Press M)" : "Sound: ON");
}

void ChickenAtorGame::showToast(const std::string& msg) {
    m_toastMsg = msg;
    m_toastUntil = GetTickCount() + 2400;
}

std::string ChickenAtorGame::GetToast() const {
    if (!m_toastMsg.empty() && GetTickCount() < m_toastUntil) return m_toastMsg;
    return "";
}

// =============================================================================
// Rendering
// =============================================================================
void ChickenAtorGame::Render(Graphics& g, int viewW, int viewH) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);

    SolidBrush black(Color(255, 0, 0, 0));
    g.FillRectangle(&black, 0, 0, viewW, viewH);

    // Aspect-preserving fit of 550x400 stage
    float sc = std::min((float)viewW / 550.0f, (float)viewH / 400.0f);
    float ox = (viewW - 550.0f * sc) * 0.5f;
    float oy = (viewH - 400.0f * sc) * 0.5f;

    GraphicsState rootState = g.Save();
    g.SetClip(RectF(ox, oy, 550.0f * sc, 400.0f * sc));
    g.TranslateTransform(ox, oy);
    g.ScaleTransform(sc, sc);

    SolidBrush stageBg(Color(255, 255, 255, 255));
    g.FillRectangle(&stageBg, 0.0f, 0.0f, 550.0f, 400.0f);

    if (m_mode == MODE_HIGHSCORES) {
        renderHighScores(g);
    } else {
        m_btnBounds.clear();
        for (const auto& kv : m_mainDisp) {
            const DisplayObj& obj = kv.second;
            if (obj.sprite && !obj.sprite->visible) continue;

            float mat[6];
            memcpy(mat, obj.mat, sizeof(mat));
            if (obj.nm == "health" && m_mainFrame >= 1149 && m_mainFrame < 2222) {
                drawHealthMeter(g);
                continue;
            }
            if (m_mode == MODE_GAMEPLAY) {
                if (obj.nm == "Chicken" && (m_mainFrame < 1861 || m_mainFrame >= 1889)) {
                    if (m_playerHitCooldown > 0 && (m_playerHitCooldown % 2 == 1)) continue;
                    mat[4] = m_chickenX; mat[5] = m_chickenY;
                } else if (obj.nm == "egg" || obj.nm == "egg2" || obj.nm == "egg3") {
                    int idx = (obj.nm == "egg") ? 0 : (obj.nm == "egg2" ? 1 : 2);
                    if (!m_eggs[idx].active || (m_mainFrame >= 1824 && m_mainFrame < 1889)) continue;
                    GraphicsState es = g.Save();
                    g.TranslateTransform(m_eggs[idx].x, m_eggs[idx].y);
                    Matrix em(0.2973f, 0, 0, 0.2973f, 14.3f, 4.5f);
                    g.MultiplyTransform(&em, MatrixOrderPrepend);
                    float idm[6] = {1,0,0,1,0,0};
                    drawSprite(g, m_eggs[idx].sprite.get(), &obj.cx, idm);
                    g.Restore(es);
                    continue;
                }
            } else if (m_mode == MODE_PRELOADER && obj.nm == "chicken") {
                mat[4] = m_mouseX; mat[5] = m_mouseY;
            }

            GraphicsState cs = g.Save();
            Matrix m(mat[0], mat[1], mat[2], mat[3], mat[4], mat[5]);
            g.MultiplyTransform(&m, MatrixOrderPrepend);
            drawChar(g, obj.cid, obj.rat, &obj.cx, obj.sprite.get(), mat);
            g.Restore(cs);
        }

        if (m_paused) {
            SolidBrush ov(Color(145, 0, 0, 0));
            g.FillRectangle(&ov, 0.0f, 0.0f, 550.0f, 400.0f);
            FontFamily ff(L"Trebuchet MS");
            Font fBig(&ff, 34.0f, FontStyleBold, UnitPixel);
            Font fSub(&ff, 15.0f, FontStyleRegular, UnitPixel);
            StringFormat sf; sf.SetAlignment(StringAlignmentCenter);
            SolidBrush red(Color(255, 255, 50, 50)), grn(Color(255, 74, 222, 128));
            g.DrawString(L"PAUSED", -1, &fBig, PointF(275.0f, 165.0f), &sf, &red);
            g.DrawString(L"Press P to Resume", -1, &fSub, PointF(275.0f, 212.0f), &sf, &grn);
        }
    }

    std::string toast = GetToast();
    if (!toast.empty()) {
        std::wstring wt(toast.begin(), toast.end());
        SolidBrush tb(Color(220, 12, 12, 16));
        Pen tp(Color(255, 214, 158, 46), 1.2f);
        g.FillRectangle(&tb, 110.0f, 362.0f, 330.0f, 26.0f);
        g.DrawRectangle(&tp, 110.0f, 362.0f, 330.0f, 26.0f);
        FontFamily ff(L"Trebuchet MS");
        Font f(&ff, 12.0f, FontStyleBold, UnitPixel);
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        SolidBrush ty(Color(255, 246, 224, 94));
        g.DrawString(wt.c_str(), -1, &f, RectF(110.0f, 362.0f, 330.0f, 26.0f), &sf, &ty);
    }

    g.Restore(rootState);
}

void ChickenAtorGame::drawChar(Graphics& g, uint16_t cid, uint16_t ratio, const Cxform* cx,
                               SpriteInstance* sp, const float worldMat[6]) {
    if (m_pack->shapes.count(cid)) {
        Renderer::DrawShape(g, *m_pack, cid, cx);
    } else if (m_pack->morphs.count(cid)) {
        Renderer::DrawMorph(g, *m_pack, cid, ratio, cx);
    } else if (m_pack->texts.count(cid)) {
        Renderer::DrawTextDef(g, *m_pack, cid, cx);
    } else if (m_pack->editTexts.count(cid)) {
        drawEditText(g, cid, cx);
    } else if (m_pack->buttons.count(cid)) {
        drawButton(g, cid, cx, worldMat);
    } else if (sp) {
        drawSprite(g, sp, cx, worldMat);
    } else if (m_pack->sprites.count(cid)) {
        SpriteInstance tmp(m_pack, cid);
        drawSprite(g, &tmp, cx, worldMat);
    }
}

void ChickenAtorGame::drawSprite(Graphics& g, SpriteInstance* sp, const Cxform* cx, const float worldMat[6]) {
    if (!sp || !sp->visible) return;
    for (const auto& kv : sp->disp) {
        const DisplayObj& obj = kv.second;
        if (obj.sprite && !obj.sprite->visible) continue;
        float cm[6];
        mulMat(cm, worldMat, obj.mat);
        Cxform cc = combineCx(cx, &obj.cx);
        GraphicsState st = g.Save();
        Matrix m(obj.mat[0], obj.mat[1], obj.mat[2], obj.mat[3], obj.mat[4], obj.mat[5]);
        g.MultiplyTransform(&m, MatrixOrderPrepend);
        drawChar(g, obj.cid, obj.rat, &cc, obj.sprite.get(), cm);
        g.Restore(st);
    }
}

void ChickenAtorGame::drawButton(Graphics& g, uint16_t cid, const Cxform* cx, const float worldMat[6]) {
    auto it = m_pack->buttons.find(cid);
    if (it == m_pack->buttons.end()) return;
    const ButtonDef& bd = it->second;

    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    bool hasHit = false;
    for (const auto& r : bd.recs) {
        if (!(r.stateMask & 8)) continue;
        auto sit = m_pack->shapes.find(r.cid);
        if (sit == m_pack->shapes.end()) continue;
        const float* b = sit->second.bounds;
        float cm[6]; mulMat(cm, worldMat, r.mat);
        float pts[4][2] = {{b[0],b[2]},{b[1],b[2]},{b[0],b[3]},{b[1],b[3]}};
        for (int p = 0; p < 4; p++) {
            float wx, wy; applyMatPt(cm, pts[p][0], pts[p][1], wx, wy);
            minX = std::min(minX, wx); maxX = std::max(maxX, wx);
            minY = std::min(minY, wy); maxY = std::max(maxY, wy);
            hasHit = true;
        }
    }
    if (hasHit && cid != 21 && cid != 212 && cid != 46) {
        m_btnBounds.push_back({cid, minX, minY, maxX, maxY});
    }

    uint8_t stateBit = 1;
    if (m_hoverBid == cid) stateBit = m_mouseDown ? 4 : 2;
    std::vector<const ButtonRec*> drawList;
    for (const auto& r : bd.recs) {
        if (r.stateMask & stateBit) drawList.push_back(&r);
    }
    std::sort(drawList.begin(), drawList.end(), [](const ButtonRec* a, const ButtonRec* b){ return a->depth < b->depth; });
    for (const auto* r : drawList) {
        float cm[6]; mulMat(cm, worldMat, r->mat);
        Cxform cc = combineCx(cx, &r->cx);
        GraphicsState st = g.Save();
        Matrix m(r->mat[0], r->mat[1], r->mat[2], r->mat[3], r->mat[4], r->mat[5]);
        g.MultiplyTransform(&m, MatrixOrderPrepend);
        drawChar(g, r->cid, 0, &cc, nullptr, cm);
        g.Restore(st);
    }
}

void ChickenAtorGame::drawEditText(Gdiplus::Graphics& g, uint16_t cid, const Cxform* cx) {
    auto it = m_pack->editTexts.find(cid);
    if (it == m_pack->editTexts.end()) return;
    const EditTextDef& et = it->second;
    RectF r(et.bounds[0], et.bounds[2], et.bounds[1] - et.bounds[0], et.bounds[3] - et.bounds[2]);
    if (et.border) {
        SolidBrush wb(Color(255, 255, 255, 255));
        Pen bp(Color(255, 0, 0, 0), 1.0f);
        g.FillRectangle(&wb, r);
        g.DrawRectangle(&bp, r);
    }
    std::string text;
    if (et.varName == "score" || et.varName == "my_score") text = std::to_string(m_score);
    else if (et.varName == "XDisplay") text = std::to_string(m_xDisplay);
    else if (et.varName == "yDisplay") text = std::to_string(m_yDisplay);
    else if (et.varName == "my_name") {
        text = m_myName;
        if (m_nameFocused && m_cursorBlink < 6) text.push_back('|');
    }
    std::wstring wt(text.begin(), text.end());
    FontFamily ff(L"Times New Roman");
    Font font(&ff, et.size, FontStyleRegular, UnitPixel);
    SolidBrush sb(Renderer::ToGdipColor(et.color, cx));
    StringFormat sf;
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetAlignment(et.align == 2 ? StringAlignmentCenter : StringAlignmentNear);
    g.DrawString(wt.c_str(), -1, &font, r, &sf, &sb);
}

void ChickenAtorGame::drawHealthMeter(Graphics& g) {
    DisplayObj* h = findByName("health");
    uint16_t hf = (h && h->sprite) ? h->sprite->frame : m_healthFrame;
    int pct = std::max(0, std::min(100, (11 - (int)hf) * 10));

    // Label pill directly above bar for clear readability against river/trees
    SolidBrush lblBg(Color(190, 12, 14, 18));
    g.FillRectangle(&lblBg, 15.0f, 330.0f, 118.0f, 18.0f);
    FontFamily ffLbl(L"Trebuchet MS");
    Font fLbl(&ffLbl, 12.0f, FontStyleBold, UnitPixel);
    StringFormat sfL; sfL.SetAlignment(StringAlignmentNear); sfL.SetLineAlignment(StringAlignmentCenter);
    SolidBrush shLbl(Color(220, 0, 0, 0)), redLbl(Color(255, 255, 68, 68));
    g.DrawString(L"Health-O-Meter", -1, &fLbl, RectF(21.0f, 331.0f, 112.0f, 18.0f), &sfL, &shLbl);
    g.DrawString(L"Health-O-Meter", -1, &fLbl, RectF(20.0f, 330.0f, 112.0f, 18.0f), &sfL, &redLbl);

    // Fixed-width dark track (never shrinks or disappears)
    const float bx = 15.0f, by = 352.0f, bw = 255.0f, bh = 20.0f;
    SolidBrush track(Color(225, 18, 22, 28));
    g.FillRectangle(&track, bx, by, bw, bh);

    if (pct > 0) {
        Color fillCol = (pct >= 70) ? Color(255, 0, 238, 51)
                      : (pct >= 40) ? Color(255, 250, 204, 21)
                                    : Color(255, 239, 68, 68);
        SolidBrush barBrush(fillCol);
        g.FillRectangle(&barBrush, bx, by, bw * (pct / 100.0f), bh);
    }

    Pen border(Color(255, 10, 10, 10), 1.5f);
    g.DrawRectangle(&border, bx, by, bw, bh);

    wchar_t buf[16];
    _snwprintf(buf, 15, L"%d%%", pct); buf[15] = 0;
    FontFamily ffNum(L"Consolas");
    Font fNum(&ffNum, 13.0f, FontStyleBold, UnitPixel);
    StringFormat sfC; sfC.SetAlignment(StringAlignmentCenter); sfC.SetLineAlignment(StringAlignmentCenter);
    SolidBrush wSh(Color(235, 0, 0, 0)), wTxt(Color(255, 255, 255, 255));
    g.DrawString(buf, -1, &fNum, RectF(bx + 1.0f, by + 1.0f, bw, bh), &sfC, &wSh);
    g.DrawString(buf, -1, &fNum, RectF(bx - 1.0f, by, bw, bh), &sfC, &wSh);
    g.DrawString(buf, -1, &fNum, RectF(bx, by, bw, bh), &sfC, &wTxt);
}

void ChickenAtorGame::renderHighScores(Graphics& g) {
    SolidBrush bg(Color(255, 6, 6, 9));
    g.FillRectangle(&bg, 0.0f, 0.0f, 550.0f, 400.0f);
    Pen border(Color(255, 0, 204, 0), 3.0f);
    g.DrawRectangle(&border, 10.0f, 10.0f, 530.0f, 380.0f);

    FontFamily ffT(L"Trebuchet MS"), ffM(L"Consolas");
    Font fTitle(&ffT, 22.0f, FontStyleBold, UnitPixel);
    Font fSub(&ffM, 12.0f, FontStyleRegular, UnitPixel);
    Font fHdr(&ffM, 13.0f, FontStyleBold, UnitPixel);
    Font fRow(&ffM, 14.0f, FontStyleBold, UnitPixel);

    StringFormat sfC, sfL, sfR;
    sfC.SetAlignment(StringAlignmentCenter);
    sfL.SetAlignment(StringAlignmentNear);
    sfR.SetAlignment(StringAlignmentFar);

    SolidBrush red(Color(255, 255, 34, 34)), grn(Color(255, 51, 238, 51)), gray(Color(255, 170, 170, 170));
    g.DrawString(L"THE CHICKEN-ATOR TOP 50 WARRIORS", -1, &fTitle, PointF(275.0f, 20.0f), &sfC, &red);
    g.DrawString(L"LOCAL OFFLINE HALL OF FAME", -1, &fSub, PointF(275.0f, 46.0f), &sfC, &grn);

    g.DrawString(L"RANK", -1, &fHdr, PointF(36.0f, 72.0f), &sfL, &gray);
    g.DrawString(L"WARRIOR", -1, &fHdr, PointF(96.0f, 72.0f), &sfL, &gray);
    g.DrawString(L"SCORE", -1, &fHdr, PointF(420.0f, 72.0f), &sfR, &gray);
    g.DrawString(L"DATE", -1, &fHdr, PointF(514.0f, 72.0f), &sfR, &gray);

    Pen div(Color(255, 51, 51, 51), 1.0f);
    g.DrawLine(&div, 28.0f, 92.0f, 522.0f, 92.0f);

    int end = std::min((int)m_scores.size(), m_hsScroll + 10);
    for (int i = m_hsScroll; i < end; i++) {
        const auto& e = m_scores[i];
        float y = 100.0f + (i - m_hsScroll) * 23.0f;
        if (e.isNew) {
            SolidBrush hi(Color(45, 0, 200, 0));
            g.FillRectangle(&hi, 28.0f, y - 2.0f, 494.0f, 21.0f);
        }
        Color col = e.isNew ? Color(255, 74, 222, 128) :
                    ((i == 0) ? Color(255, 255, 215, 0) : Color(255, 240, 240, 240));
        SolidBrush rb(col), db(Color(255, 136, 136, 136));
        wchar_t rk[16], sc[32];
        _snwprintf(rk, 15, L"#%d", i + 1); rk[15] = 0;
        _snwprintf(sc, 31, L"%d", e.score); sc[31] = 0;
        std::wstring wn(e.name.begin(), e.name.end()), wd(e.date.begin(), e.date.end());
        g.DrawString(rk, -1, &fRow, PointF(36.0f, y), &sfL, &rb);
        g.DrawString(wn.c_str(), -1, &fRow, PointF(96.0f, y), &sfL, &rb);
        g.DrawString(sc, -1, &fRow, PointF(420.0f, y), &sfR, &rb);
        g.DrawString(wd.c_str(), -1, &fSub, PointF(514.0f, y + 1.0f), &sfR, &db);
    }

    auto drawBtn = [&](float x, float y, float w, float h, const wchar_t* lbl, bool hov) {
        SolidBrush bf(hov ? Color(255, 221, 51, 51) : Color(255, 170, 34, 34));
        Pen bp(Color(255, 34, 238, 34), 2.0f);
        g.FillRectangle(&bf, x, y, w, h);
        g.DrawRectangle(&bp, x, y, w, h);
        SolidBrush wf(Color(255, 255, 255, 255));
        Font fb(&ffT, 14.0f, FontStyleBold, UnitPixel);
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(lbl, -1, &fb, RectF(x, y, w, h), &sf, &wf);
    };
    bool hC = m_mouseX >= 190 && m_mouseX <= 360 && m_mouseY >= 352 && m_mouseY <= 386;
    drawBtn(190, 352, 170, 34, m_hsReturnPostGame ? L"CONTINUE" : L"BACK TO MENU", hC);
    if (m_hsReturnPostGame) {
        bool hM = m_mouseX >= 40 && m_mouseX <= 165 && m_mouseY >= 352 && m_mouseY <= 386;
        drawBtn(40, 352, 125, 34, L"MAIN MENU", hM);
    }
}

static std::string getScoresPath() {
    char buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", buf, MAX_PATH);
    std::string dir = (n > 0 && n < MAX_PATH) ? (std::string(buf) + "\\ChickenAtor") : ".";
    CreateDirectoryA(dir.c_str(), NULL);
    return dir + "\\scores.txt";
}

void ChickenAtorGame::loadScores() {
    m_scores.clear();
    FILE* f = fopen(getScoresPath().c_str(), "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            int sc = 0; char dt[32] = {}, nm[64] = {};
            if (sscanf(line, "%d|%31[^|]|%63[^\r\n]", &sc, dt, nm) == 3) {
                m_scores.push_back({nm, sc, dt, false});
            }
        }
        fclose(f);
    }
    if (m_scores.empty()) {
        m_scores = {
            {"BOB THE CHICKEN", 24500, "2000-01-01", false},
            {"CORY CHOY",       18500, "2000-01-01", false},
            {"LEAPING COW",     14200, "2000-01-01", false},
            {"CORSOFT",         10500, "2000-01-01", false},
            {"FARMER PETE",      6500, "2000-01-01", false}
        };
    }
}

void ChickenAtorGame::saveScore(const std::string& name, int sc) {
    loadScores();
    for (auto& s : m_scores) s.isNew = false;
    std::string clean;
    for (char c : name) {
        if (c != '|' && c != '\r' && c != '\n') clean.push_back((char)toupper((unsigned char)c));
    }
    if (clean.empty()) clean = "ANONYMOUS";
    time_t t = time(NULL);
    struct tm* tm_info = localtime(&t);
    char dt[16] = "2026-01-01";
    if (tm_info) strftime(dt, sizeof(dt), "%Y-%m-%d", tm_info);

    m_scores.push_back({clean, sc, dt, true});
    std::sort(m_scores.begin(), m_scores.end(), [](const HighScoreEntry& a, const HighScoreEntry& b){
        return a.score > b.score;
    });
    if (m_scores.size() > 50) m_scores.resize(50);

    FILE* f = fopen(getScoresPath().c_str(), "w");
    if (f) {
        for (const auto& s : m_scores) {
            fprintf(f, "%d|%s|%s\n", s.score, s.date.c_str(), s.name.c_str());
        }
        fclose(f);
    }
}
