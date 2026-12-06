import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRATCH = r"C:\Users\pkart\.gemini\antigravity\brain\5b0bc5c3-440e-4d3c-bedd-fd8069d83c46\scratch"
BUNDLE_PATH = os.path.join(SCRATCH, "extracted", "web_bundle.json")
OUT_HTML = os.path.join(ROOT, "ChickenAtor.html")

with open(BUNDLE_PATH, "r", encoding="utf-8") as f:
    bundle_json = f.read()

HTML_TEMPLATE = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>The Chicken-ator</title>
<style>
  * { box-sizing: border-box; user-select: none; }
  html, body {
    margin: 0; padding: 0; width: 100%; height: 100%;
    background: #0a0a0c; color: #ddd;
    font-family: "Trebuchet MS", system-ui, -apple-system, sans-serif;
    display: flex; flex-direction: column; align-items: center; justify-content: center;
    overflow: hidden;
  }
  #shell {
    display: flex; flex-direction: column; align-items: center; justify-content: center;
    width: 100%; height: 100%; padding: 10px; gap: 8px;
  }
  #stage-wrap {
    position: relative;
    display: flex; align-items: center; justify-content: center;
    width: 100%; flex: 1; min-height: 0;
  }
  canvas#stage {
    background: #000;
    box-shadow: 0 0 36px rgba(0,0,0,0.85), 0 0 0 2px #2a2a32;
    border-radius: 4px;
    max-width: 100%; max-height: 100%;
    aspect-ratio: 550 / 400;
    cursor: default;
  }
  #hud-bar {
    display: flex; flex-wrap: wrap; align-items: center; justify-content: center;
    gap: 8px; font-size: 12px; color: #9aa0a6;
  }
  .btn {
    background: #1a1b22; color: #e8eaed; border: 1px solid #353846;
    border-radius: 4px; padding: 5px 10px; cursor: pointer; font-size: 12px;
    font-family: inherit; transition: background 0.15s, border-color 0.15s;
  }
  .btn:hover { background: #262936; border-color: #5f6680; }
  .btn.active { background: #3b1717; border-color: #c93b3b; color: #ffd4d4; }
  .hint { opacity: 0.78; margin-left: 6px; }
  #toast {
    position: absolute; bottom: 14px; left: 50%; transform: translateX(-50%);
    background: rgba(12, 12, 16, 0.9); color: #f6e05e; border: 1px solid #d69e2e;
    padding: 6px 14px; border-radius: 4px; font-size: 13px; pointer-events: none;
    opacity: 0; transition: opacity 0.25s;
  }
  #toast.show { opacity: 1; }
  input#mobile-name-proxy {
    position: absolute; opacity: 0; pointer-events: none; width: 1px; height: 1px;
  }
</style>
</head>
<body>
<div id="shell">
  <div id="stage-wrap">
    <canvas id="stage" width="550" height="400"></canvas>
    <div id="toast"></div>
    <input id="mobile-name-proxy" type="text" maxlength="20" autocomplete="off">
  </div>
  <div id="hud-bar">
    <button class="btn" id="btn-mute" title="Toggle Audio (M)">Sound: ON (M)</button>
    <button class="btn" id="btn-pause" title="Pause Game (P)">Pause (P)</button>
    <button class="btn" id="btn-menu" title="Title Menu">Menu</button>
    <button class="btn" id="btn-fs" title="Fullscreen (F11)">Fullscreen</button>
    <span class="hint">Move: Mouse / Arrows | Shoot: Left Click / F / Space</span>
  </div>
</div>

<script>
"use strict";
const DATA = __WEB_BUNDLE_JSON__;

// =============================================================================
// 1. OFFLINE LEADERBOARD (replaces defunct 2000 CGI score_keeper)
// =============================================================================
const SCORE_KEY = "chicken_ator_top50_v1";
const DEFAULT_SCORES = [
  { name: "BOB THE CHICKEN", score: 24500, date: "2000-01-01" },
  { name: "CORY CHOY", score: 18500, date: "2000-01-01" },
  { name: "LEAPING COW", score: 14200, date: "2000-01-01" },
  { name: "CORSOFT", score: 10500, date: "2000-01-01" },
  { name: "FARMER PETE", score: 6500, date: "2000-01-01" }
];
function loadScores() {
  try {
    const raw = localStorage.getItem(SCORE_KEY);
    if (!raw) return DEFAULT_SCORES.slice();
    const arr = JSON.parse(raw);
    return Array.isArray(arr) && arr.length ? arr : DEFAULT_SCORES.slice();
  } catch { return DEFAULT_SCORES.slice(); }
}
function saveScore(name, score) {
  const list = loadScores();
  const clean = (name || "ANONYMOUS").trim().slice(0, 20).toUpperCase() || "ANONYMOUS";
  const entry = { name: clean, score: Number(score) || 0, date: new Date().toISOString().slice(0, 10), isNew: true };
  list.forEach(x => delete x.isNew);
  list.push(entry);
  list.sort((a, b) => b.score - a.score);
  const top50 = list.slice(0, 50);
  try { localStorage.setItem(SCORE_KEY, JSON.stringify(top50)); } catch {}
  return top50;
}

// =============================================================================
// 2. WEBAUDIO ENGINE (Decodes embedded MP3/WAV offline + stereo pan envelopes)
// =============================================================================
class AudioEngine {
  constructor() {
    this.ctx = null;
    this.buffers = new Map();
    this.active = new Set();
    this.muted = false;
    this.masterGain = null;
    this.decoding = false;
    this.ready = false;
    this.pendingQueue = [];
  }

  unlock() {
    if (!this.ctx) {
      const AC = window.AudioContext || window.webkitAudioContext;
      this.ctx = new AC();
      this.masterGain = this.ctx.createGain();
      this.masterGain.gain.value = this.muted ? 0 : 0.85;
      this.masterGain.connect(this.ctx.destination);
      this._decodeAll();
    }
    if (this.ctx.state === "suspended") {
      this.ctx.resume().catch(() => {});
    }
  }

  async _decodeAll() {
    if (this.decoding) return;
    this.decoding = true;
    const entries = Object.entries(DATA.audio);
    await Promise.all(entries.map(async ([id, info]) => {
      try {
        const bin = atob(info.b64);
        const u8 = new Uint8Array(bin.length);
        for (let i = 0; i < bin.length; i++) u8[i] = bin.charCodeAt(i);
        const buf = await this.ctx.decodeAudioData(u8.buffer);
        this.buffers.set(Number(id), buf);
      } catch (e) {
        console.warn("Audio decode failed for", id, e);
      }
    }));
    this.ready = true;
    for (const req of this.pendingQueue) this.play(req.id, req.opts);
    this.pendingQueue = [];
  }

  setMuted(m) {
    this.muted = m;
    if (this.masterGain && this.ctx) {
      this.masterGain.gain.setValueAtTime(m ? 0 : 0.85, this.ctx.currentTime);
    }
  }

  stopAll() {
    for (const item of Array.from(this.active)) {
      try { item.src.stop(); } catch {}
      try { item.src.disconnect(); } catch {}
      this.active.delete(item);
    }
    this.pendingQueue = [];
  }

  play(id, opts = {}) {
    if (!this.ctx || !this.ready) {
      if (!opts.noQueue) this.pendingQueue.push({ id, opts });
      return null;
    }
    const buf = this.buffers.get(Number(id));
    if (!buf) return null;

    const now = this.ctx.currentTime;
    const src = this.ctx.createBufferSource();
    src.buffer = buf;
    const loops = opts.loops || 1;
    if (loops > 1) {
      src.loop = true;
    }

    const gainL = this.ctx.createGain();
    const gainR = this.ctx.createGain();
    const merger = this.ctx.createChannelMerger(2);

    const env = opts.env || [];
    if (env.length > 0) {
      const [p0, l0, r0] = env[0];
      gainL.gain.setValueAtTime(l0, now);
      gainR.gain.setValueAtTime(r0, now);
      for (let i = 1; i < env.length; i++) {
        const [p44, lv, rv] = env[i];
        const dt = p44 / 44100.0;
        gainL.gain.linearRampToValueAtTime(lv, now + dt);
        gainR.gain.linearRampToValueAtTime(rv, now + dt);
      }
    } else {
      gainL.gain.setValueAtTime(1.0, now);
      gainR.gain.setValueAtTime(1.0, now);
    }

    src.connect(gainL);
    src.connect(gainR);
    gainL.connect(merger, 0, 0);
    gainR.connect(merger, 0, 1);
    merger.connect(this.masterGain);

    const rec = { id, src };
    this.active.add(rec);
    src.onended = () => this.active.delete(rec);

    src.start(now);
    if (loops > 1 && loops < 1000) {
      src.stop(now + buf.duration * loops);
    }
    return rec;
  }
}

// =============================================================================
// 3. VECTOR / MORPH / FONT / SPRITE CANVAS RENDERER
// =============================================================================
const BITMAPS = {};
for (const [k, b64] of Object.entries(DATA.bitmaps)) {
  const img = new Image();
  img.src = "data:image/jpeg;base64," + b64;
  BITMAPS[k] = img;
}

function applyCx(rgba, cx) {
  if (!cx) return rgba;
  const [mul, add] = cx;
  return [
    Math.max(0, Math.min(255, Math.round((rgba[0] * mul[0]) / 256 + add[0]))),
    Math.max(0, Math.min(255, Math.round((rgba[1] * mul[1]) / 256 + add[1]))),
    Math.max(0, Math.min(255, Math.round((rgba[2] * mul[2]) / 256 + add[2]))),
    Math.max(0, Math.min(255, Math.round((rgba[3] * mul[3]) / 256 + add[3])))
  ];
}
function rgbaStr(c) {
  return `rgba(${c[0]},${c[1]},${c[2]},${(c[3]/255).toFixed(4)})`;
}
function combineCx(parent, child) {
  if (!parent) return child;
  if (!child) return parent;
  return [
    [0,1,2,3].map(i => (parent[0][i] * child[0][i]) / 256),
    [0,1,2,3].map(i => (parent[0][i] * child[1][i]) / 256 + parent[1][i])
  ];
}
function mulMat(a, b) {
  return [
    a[0]*b[0] + a[2]*b[1],
    a[1]*b[0] + a[3]*b[1],
    a[0]*b[2] + a[2]*b[3],
    a[1]*b[2] + a[3]*b[3],
    a[0]*b[4] + a[2]*b[5] + a[4],
    a[1]*b[4] + a[3]*b[5] + a[5]
  ];
}
function invertMat(m) {
  const det = m[0]*m[3] - m[1]*m[2];
  if (Math.abs(det) < 1e-9) return [1,0,0,1,0,0];
  const inv = 1 / det;
  return [
    m[3]*inv, -m[1]*inv, -m[2]*inv, m[0]*inv,
    (m[2]*m[5] - m[3]*m[4])*inv,
    (m[1]*m[4] - m[0]*m[5])*inv
  ];
}
function applyMatPt(m, x, y) {
  return [m[0]*x + m[2]*y + m[4], m[1]*x + m[3]*y + m[5]];
}

function tracePaths(ctx, paths) {
  ctx.beginPath();
  for (const p of paths) {
    ctx.moveTo(p.x, p.y);
    for (const s of p.s) {
      if (s.length === 2) ctx.lineTo(s[0], s[1]);
      else ctx.quadraticCurveTo(s[0], s[1], s[2], s[3]);
    }
  }
}

function drawFill(ctx, fitem, cx) {
  const st = fitem.st;
  tracePaths(ctx, fitem.p);
  if (st.t === "solid") {
    ctx.fillStyle = rgbaStr(applyCx(st.c, cx));
    ctx.fill("evenodd");
  } else if (st.t === "linear" || st.t === "radial") {
    ctx.save();
    ctx.transform(st.m[0], st.m[1], st.m[2], st.m[3], st.m[4], st.m[5]);
    const grad = st.t === "linear"
      ? ctx.createLinearGradient(-819.2, 0, 819.2, 0)
      : ctx.createRadialGradient(0, 0, 0, 0, 0, 819.2);
    for (const [rat, col] of st.s) grad.addColorStop(rat / 255.0, rgbaStr(applyCx(col, cx)));
    ctx.fillStyle = grad;
    ctx.fill("evenodd");
    ctx.restore();
  } else if (st.t === "bitmap") {
    const img = BITMAPS[String(st.bid)];
    if (img && img.complete && img.naturalWidth > 0) {
      ctx.save();
      ctx.transform(st.m[0], st.m[1], st.m[2], st.m[3], st.m[4], st.m[5]);
      ctx.scale(0.05, 0.05);
      ctx.fillStyle = ctx.createPattern(img, "repeat");
      ctx.fill("evenodd");
      if (cx) {
        const tint = applyCx([255,255,255,255], cx);
        if (cx[0][0] === 0 && cx[0][1] === 0 && cx[0][2] === 0) {
          ctx.fillStyle = rgbaStr(tint);
          ctx.fill("evenodd");
        }
      }
      ctx.restore();
    }
  }
}

function drawShape(ctx, cid, cx) {
  const sh = DATA.shapes[String(cid)];
  if (!sh) return;
  for (const g of sh.g) {
    for (const f of g.f) drawFill(ctx, f, cx);
    for (const l of g.l) {
      tracePaths(ctx, l.p);
      ctx.lineWidth = Math.max(0.5, l.st.w);
      ctx.lineCap = "round";
      ctx.lineJoin = "round";
      ctx.strokeStyle = rgbaStr(applyCx(l.st.c, cx));
      ctx.stroke();
    }
  }
}

function lerp(a, b, t) { return a + (b - a) * t; }
function lerpRGBA(c1, c2, t) {
  return [
    Math.round(lerp(c1[0], c2[0], t)),
    Math.round(lerp(c1[1], c2[1], t)),
    Math.round(lerp(c1[2], c2[2], t)),
    Math.round(lerp(c1[3], c2[3], t))
  ];
}

function drawMorph(ctx, cid, ratio, cx) {
  const m = DATA.morphs[String(cid)];
  if (!m) return;
  const t = Math.max(0, Math.min(1, (ratio || 0) / 65535.0));
  const edges = m.p.map(([a, b]) => [
    lerp(a[0],b[0],t), lerp(a[1],b[1],t),
    lerp(a[2],b[2],t), lerp(a[3],b[3],t),
    lerp(a[4],b[4],t), lerp(a[5],b[5],t)
  ]);
  for (const fl of m.fl) {
    const st = m.f[fl.sidx];
    ctx.beginPath();
    for (const lp of fl.loops) {
      const [firstIdx, firstRev] = lp[0];
      const fe = edges[firstIdx];
      ctx.moveTo(firstRev ? fe[4] : fe[0], firstRev ? fe[5] : fe[1]);
      for (const [eidx, rev] of lp) {
        const e = edges[eidx];
        if (rev) ctx.quadraticCurveTo(e[2], e[3], e[0], e[1]);
        else ctx.quadraticCurveTo(e[2], e[3], e[4], e[5]);
      }
    }
    if (st.t === "solid") {
      ctx.fillStyle = rgbaStr(applyCx(lerpRGBA(st.c1, st.c2, t), cx));
      ctx.fill("evenodd");
    } else if (st.t === "linear" || st.t === "radial") {
      ctx.save();
      const mat = st.m1.map((v, i) => lerp(v, st.m2[i], t));
      ctx.transform(mat[0], mat[1], mat[2], mat[3], mat[4], mat[5]);
      const grad = st.t === "linear"
        ? ctx.createLinearGradient(-819.2, 0, 819.2, 0)
        : ctx.createRadialGradient(0, 0, 0, 0, 0, 819.2);
      for (let i = 0; i < st.s1.length; i++) {
        const rat = lerp(st.s1[i][0], st.s2[i][0], t);
        const col = lerpRGBA(st.s1[i][1], st.s2[i][1], t);
        grad.addColorStop(rat / 255.0, rgbaStr(applyCx(col, cx)));
      }
      ctx.fillStyle = grad;
      ctx.fill("evenodd");
      ctx.restore();
    }
  }
  for (const ls of m.ls) {
    const st = m.l[ls.sidx];
    ctx.beginPath();
    for (const strip of ls.strips) {
      const e0 = edges[strip[0]];
      ctx.moveTo(e0[0], e0[1]);
      for (const eidx of strip) {
        const e = edges[eidx];
        ctx.quadraticCurveTo(e[2], e[3], e[4], e[5]);
      }
    }
    ctx.lineWidth = Math.max(0.5, lerp(st.w1, st.w2, t));
    ctx.lineCap = "round";
    ctx.lineJoin = "round";
    ctx.strokeStyle = rgbaStr(applyCx(lerpRGBA(st.c1, st.c2, t), cx));
    ctx.stroke();
  }
}

function drawText(ctx, cid, cx) {
  const t = DATA.texts[String(cid)];
  if (!t) return;
  ctx.save();
  ctx.transform(t.m[0], t.m[1], t.m[2], t.m[3], t.m[4], t.m[5]);
  for (const run of t.r) {
    const font = DATA.fonts[String(run.fid)];
    if (!font) continue;
    const sc = run.h / 51.2;
    let x = run.x;
    const y = run.y;
    ctx.fillStyle = rgbaStr(applyCx(run.c, cx));
    for (const [gi, adv] of run.g) {
      const paths = font.glyphs[gi];
      if (paths && paths.length) {
        ctx.save();
        ctx.translate(x, y);
        ctx.scale(sc, sc);
        tracePaths(ctx, paths);
        ctx.fill("evenodd");
        ctx.restore();
      }
      x += adv;
    }
  }
  ctx.restore();
}

// =============================================================================
// 4. TIMELINE & SPRITE INSTANCE ENGINE
// =============================================================================
function stepDisplay(disp, fr) {
  if (!fr) return;
  for (const d of fr.remove) disp.delete(d);
  for (const pl of fr.place) {
    let cur = disp.get(pl.d);
    if (pl.cid !== undefined || !cur) {
      const prev = (pl.mv && cur) ? cur : null;
      cur = {
        cid: pl.cid,
        m: pl.m ? pl.m.slice() : (prev ? prev.m.slice() : [1,0,0,1,0,0]),
        cx: pl.cx || (prev ? prev.cx : null),
        rat: pl.rat !== undefined ? pl.rat : 0,
        nm: pl.nm || (prev ? prev.nm : null),
        sprite: null
      };
      if (DATA.sprites[String(pl.cid)]) {
        cur.sprite = new SpritePlayer(pl.cid);
      }
      disp.set(pl.d, cur);
    } else {
      if (pl.m) cur.m = pl.m.slice();
      if (pl.cx) cur.cx = pl.cx;
      if (pl.rat !== undefined) cur.rat = pl.rat;
      if (pl.nm) cur.nm = pl.nm;
    }
  }
}

class SpritePlayer {
  constructor(spid) {
    this.spid = spid;
    this.def = DATA.sprites[String(spid)];
    this.fc = this.def.fc;
    this.frame = 1; // 1-based
    this.playing = this.fc > 1;
    this.disp = new Map();
    this.visible = true;
    this._appliedFrame = 0;
    this._syncToFrame(1);
  }
  _syncToFrame(target) {
    if (target < this._appliedFrame || this._appliedFrame === 0) {
      this.disp.clear();
      this._appliedFrame = 0;
    }
    const lim = Math.min(target, this.fc);
    for (let f = this._appliedFrame + 1; f <= lim; f++) {
      stepDisplay(this.disp, this.def.frames[f - 1]);
    }
    this._appliedFrame = lim;
  }
  gotoAndStop(f) {
    this.frame = Math.max(1, Math.min(this.fc, f));
    this.playing = false;
    this._syncToFrame(this.frame);
  }
  gotoAndPlay(f) {
    this.frame = Math.max(1, Math.min(this.fc, f));
    this.playing = true;
    this._syncToFrame(this.frame);
  }
  play() { this.playing = true; }
  stop() { this.playing = false; }
  tick(audio, onAction) {
    // Advance child sprites
    for (const obj of this.disp.values()) {
      if (obj.sprite) obj.sprite.tick(audio, null);
    }
    if (this.playing && this.fc > 1) {
      let nxt = this.frame + 1;
      if (nxt > this.fc) nxt = 1;
      this.frame = nxt;
      this._syncToFrame(this.frame);
      if (audio) {
        const fr = this.def.frames[this.frame - 1];
        if (fr && fr.sounds) {
          for (const s of fr.sounds) {
            if (s.stop) continue;
            audio.play(s.id, { loops: s.loops, env: s.env });
          }
        }
      }
      if (onAction) onAction(this);
    }
  }
}

// =============================================================================
// 5. RECONSTRUCTED CHICKEN-ATOR GAME ENGINE
// =============================================================================
class ChickenAtorGame {
  constructor(canvas) {
    this.canvas = canvas;
    this.ctx = canvas.getContext("2d");
    this.audio = new AudioEngine();
    this.vars = {
      score: 0,
      xDisplay: 149,
      yDisplay: 182,
      shotsonscreen: 0,
      count: 0,
      count2: 0,
      dead: 0,
      my_name: ""
    };
    this.mouseX = 149;
    this.mouseY = 182;
    this.mouseDown = false;
    this.keysDown = new Set();
    this.paused = false;
    this.nameFocused = true;
    this.cursorBlink = 0;

    // Scene/timeline state
    this.mode = "PRELOADER"; // PRELOADER, TIMELINE, GAMEPLAY, HIGHSCORES, CREDITS_LINK
    this.mainFrame = 1;
    this.mainDisp = new Map();
    this.appliedMain = 0;
    this.preloaderTicks = 0;
    this.activeButtonBounds = []; // [{bid, x0, y0, x1, y1, state}]
    this.hoverBid = null;
    this.downBid = null;

    // Gameplay entity overrides
    this.chickenX = 149;
    this.chickenY = 182;
    this.eggs = [
      { active: false, x: -400, y: -400, sprite: new SpritePlayer(193) },
      { active: false, x: -400, y: -400, sprite: new SpritePlayer(193) },
      { active: false, x: -400, y: -400, sprite: new SpritePlayer(193) }
    ];
    this.playerHitCooldown = 0;
    this.healthFrame = 1;
    this.bossEndingStarted = false;
    this.highScoreReturnMode = "TITLE";
    this.highScores = loadScores();
    this.hsScroll = 0;

    // Stream tracking
    this.streamPlayed = new Set();
    this.lastTick = performance.now();
    this.acc = 0;

    this._setupEvents();
    this.goToTitleMenu();
  }

  showToast(msg) {
    const el = document.getElementById("toast");
    el.textContent = msg;
    el.classList.add("show");
    clearTimeout(this._toastTimer);
    this._toastTimer = setTimeout(() => el.classList.remove("show"), 2600);
  }

  _stageCoords(clientX, clientY) {
    const r = this.canvas.getBoundingClientRect();
    return [
      ((clientX - r.left) / r.width) * 550,
      ((clientY - r.top) / r.height) * 400
    ];
  }

  _controlActive() {
    return this.mode === "GAMEPLAY" && !this.paused && !this.bossEndingStarted &&
      (this.mainFrame < 1824 || (this.mainFrame >= 1889 && this.mainFrame <= 2050));
  }

  _setupEvents() {
    const unlock = () => this.audio.unlock();
    this.canvas.addEventListener("mousemove", e => {
      const [sx, sy] = this._stageCoords(e.clientX, e.clientY);
      this.mouseX = Math.max(0, Math.min(550, sx));
      this.mouseY = Math.max(0, Math.min(400, sy));
      if (this._controlActive()) {
        this.chickenX = this.mouseX;
        this.chickenY = this.mouseY;
        this.vars.xDisplay = Math.round(this.chickenX);
        this.vars.yDisplay = Math.round(this.chickenY);
      }
      this._updateButtonHover();
    });

    this.canvas.addEventListener("mousedown", e => {
      unlock();
      if (e.button !== 0) return;
      const [sx, sy] = this._stageCoords(e.clientX, e.clientY);
      this.mouseX = sx; this.mouseY = sy;
      this.mouseDown = true;

      if (this.mode === "PRELOADER") {
        this.startIntro();
        return;
      }
      if (this.mode === "HIGHSCORES") {
        this._handleHighScoreClick(sx, sy);
        return;
      }
      if (this._controlActive()) {
        this.fireEgg();
        return;
      }
      this._updateButtonHover();
      this.downBid = this.hoverBid;
      // Score submit name box focus
      if (this.mode === "TIMELINE" && this.mainFrame === 2945) {
        if (sx >= 160 && sx <= 400 && sy >= 188 && sy <= 225) {
          this.nameFocused = true;
          if (window.matchMedia && window.matchMedia("(pointer: coarse)").matches) {
            const proxy = document.getElementById("mobile-name-proxy");
            proxy.value = this.vars.my_name;
            proxy.focus();
          }
        }
      }
    });

    window.addEventListener("mouseup", e => {
      if (e.button !== 0) return;
      this.mouseDown = false;
      if (this.downBid !== null && this.downBid === this.hoverBid) {
        this._triggerButton(this.downBid);
      }
      this.downBid = null;
    });

    this.canvas.addEventListener("wheel", e => {
      if (this.mode === "HIGHSCORES") {
        this.hsScroll = Math.max(0, Math.min(Math.max(0, this.highScores.length - 10), this.hsScroll + Math.sign(e.deltaY) * 2));
      }
    });

    window.addEventListener("keydown", e => {
      unlock();
      if (this.mode === "TIMELINE" && this.mainFrame === 2945 && this.nameFocused) {
        if (e.key === "Backspace") {
          this.vars.my_name = this.vars.my_name.slice(0, -1);
          e.preventDefault(); return;
        } else if (e.key === "Enter") {
          this._triggerButton(279);
          e.preventDefault(); return;
        } else if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && this.vars.my_name.length < 18) {
          this.vars.my_name += e.key;
          e.preventDefault(); return;
        }
      }
      const k = e.key.toLowerCase();
      this.keysDown.add(k);
      if (k === "m") {
        const m = !this.audio.muted;
        this.audio.setMuted(m);
        document.getElementById("btn-mute").textContent = m ? "Sound: OFF (M)" : "Sound: ON (M)";
        document.getElementById("btn-mute").classList.toggle("active", m);
      } else if (k === "p") {
        this.togglePause();
      } else if (k === "escape" && this.mode === "TIMELINE" && this.mainFrame >= 3470) {
        this.goToTitleMenu();
      } else if (k === "r") {
        if (this.mode === "PRELOADER" || (this.mode === "TIMELINE" && this.mainFrame >= 31 && this.mainFrame < 685)) {
          this.skipIntroToMenu();
        }
      } else if ((k === "f" || k === " ") && this._controlActive()) {
        if (!e.repeat) this.fireEgg();
        e.preventDefault();
      } else if (k === "enter" && this.mode === "PRELOADER") {
        this.startIntro();
      }
    });

    window.addEventListener("keyup", e => {
      this.keysDown.delete(e.key.toLowerCase());
    });

    document.getElementById("btn-mute").onclick = () => {
      unlock();
      const m = !this.audio.muted;
      this.audio.setMuted(m);
      document.getElementById("btn-mute").textContent = m ? "Sound: OFF (M)" : "Sound: ON (M)";
      document.getElementById("btn-mute").classList.toggle("active", m);
    };
    document.getElementById("btn-pause").onclick = () => { unlock(); this.togglePause(); };
    document.getElementById("btn-menu").onclick = () => { unlock(); this.goToTitleMenu(); };
    document.getElementById("btn-fs").onclick = () => {
      if (!document.fullscreenElement) document.getElementById("shell").requestFullscreen().catch(()=>{});
      else document.exitFullscreen().catch(()=>{});
    };
  }

  togglePause() {
    if (this.mode !== "GAMEPLAY" && this.mode !== "TIMELINE") return;
    this.paused = !this.paused;
    document.getElementById("btn-pause").textContent = this.paused ? "Resume (P)" : "Pause (P)";
    document.getElementById("btn-pause").classList.toggle("active", this.paused);
  }

  _syncMainTo(target) {
    const preserveGameplay = (this.mode === "GAMEPLAY" && target < this.appliedMain && this.appliedMain > 0);
    let savedBhFrame = 1, savedBossFrame = 1;
    let savedBossVis = true, savedBossPlay = false, hasBh = false, hasBoss = false;
    if (preserveGameplay) {
      const bh = this._findByName("bosshealth");
      if (bh && bh.sprite) { savedBhFrame = bh.sprite.frame; hasBh = true; }
      const bs = this._findByName("boss");
      if (bs && bs.sprite) {
        savedBossFrame = bs.sprite.frame;
        savedBossVis = bs.sprite.visible;
        savedBossPlay = bs.sprite.playing;
        hasBoss = true;
      }
    }

    if (target < this.appliedMain || this.appliedMain === 0) {
      this.mainDisp.clear();
      this.appliedMain = 0;
    }
    for (let f = this.appliedMain + 1; f <= target; f++) {
      const fr = DATA.mainFrames[f - 1];
      stepDisplay(this.mainDisp, fr);
    }
    this.appliedMain = target;

    if (preserveGameplay) {
      const h = this._findByName("health");
      if (h && h.sprite) h.sprite.gotoAndStop(this.healthFrame);
      if (hasBh) {
        const bh = this._findByName("bosshealth");
        if (bh && bh.sprite) bh.sprite.gotoAndStop(savedBhFrame);
      }
      if (hasBoss) {
        const bs = this._findByName("boss");
        if (bs && bs.sprite) {
          bs.sprite.gotoAndStop(savedBossFrame);
          bs.sprite.visible = savedBossVis;
          bs.sprite.playing = savedBossPlay;
        }
      }
    }
  }

  _playFrameSounds(fno) {
    const fr = DATA.mainFrames[fno - 1];
    if (fr && fr.sounds) {
      for (const s of fr.sounds) {
        if (s.stop) continue;
        this.audio.play(s.id, { loops: s.loops, env: s.env });
      }
    }
    // Stream segments aligned to original main timeline frames
    const streams = { 31: 1001, 533: 1002, 614: 1003, 682: 1004, 3993: 1005 };
    if (streams[fno] && !this.streamPlayed.has(fno)) {
      this.streamPlayed.add(fno);
      this.audio.play(streams[fno], { loops: 1, env: [] });
    }
  }

  enterPreloader() {
    this.audio.stopAll();
    this.streamPlayed.clear();
    this.mode = "PRELOADER";
    this.mainFrame = 3;
    this.preloaderTicks = 0;
    this._syncMainTo(3);
    this.audio.play(2, { loops: 999 });
  }

  startIntro() {
    this.audio.stopAll();
    this.streamPlayed.clear();
    this.mode = "TIMELINE";
    this.mainFrame = 31;
    this._syncMainTo(31);
    this._playFrameSounds(31);
  }

  skipIntroToMenu() {
    this.audio.stopAll();
    this.streamPlayed.clear();
    this.mode = "TIMELINE";
    this.mainFrame = 685;
    this._syncMainTo(685);
    this._playFrameSounds(685);
  }

  goToTitleMenu() {
    this.audio.stopAll();
    this.streamPlayed.clear();
    this.paused = false;
    document.getElementById("btn-pause").textContent = "Pause (P)";
    document.getElementById("btn-pause").classList.remove("active");
    this.mode = "TIMELINE";
    this.mainFrame = 692;
    this._syncMainTo(692);
  }

  startGameplay() {
    this.audio.stopAll();
    this.streamPlayed.clear();
    this.paused = false;
    this.mode = "GAMEPLAY";
    this.vars.score = 0;
    this.vars.count = 0;
    this.vars.count2 = 0;
    this.vars.dead = 0;
    this.vars.shotsonscreen = 0;
    this.playerHitCooldown = 0;
    this.healthFrame = 1;
    this.bossEndingStarted = false;
    this.chickenX = this.mouseX;
    this.chickenY = this.mouseY;
    this.vars.xDisplay = Math.round(this.chickenX);
    this.vars.yDisplay = Math.round(this.chickenY);
    for (const e of this.eggs) { e.active = false; e.x = -400; e.y = -400; }

    this.mainFrame = 1149;
    this._syncMainTo(1149);
    this._initGameplaySprites();
    this._playFrameSounds(1149);
  }

  _initGameplaySprites() {
    for (const obj of this.mainDisp.values()) {
      if (!obj.sprite) continue;
      if (obj.nm === "health" || obj.nm === "bosshealth") {
        obj.sprite.gotoAndStop(1);
      } else if (obj.nm === "badguy1" || obj.nm === "badguy2" || obj.nm === "badfish1" || obj.nm === "boss") {
        obj.sprite.gotoAndStop(1);
        obj.sprite.visible = true;
      }
    }
  }

  _findByName(nm) {
    for (const obj of this.mainDisp.values()) {
      if (obj.nm === nm) return obj;
    }
    return null;
  }

  fireEgg() {
    const slot = this.eggs.find(e => !e.active);
    if (!slot) return;
    slot.active = true;
    slot.x = this.chickenX;
    slot.y = this.chickenY + 19;
    slot.sprite.gotoAndPlay(1);
    this.vars.shotsonscreen = this.eggs.filter(e => e.active).length;
    this.audio.play(197, { env: [[0, 1.0, 0.0], [83062, 0.0, 1.0]] });
  }

  _damagePlayer() {
    if (this.playerHitCooldown > 0 || this.vars.dead !== 0) return;
    this.playerHitCooldown = 6;
    const h = this._findByName("health");
    if (this.healthFrame < 11) {
      this.healthFrame++;
      if (h && h.sprite) h.sprite.gotoAndStop(this.healthFrame);
      this.audio.play(104);
      if (this.healthFrame >= 11) {
        this.vars.dead = 1;
      }
    }
  }

  _triggerButton(bid) {
    if (bid === 81 || bid === 84 || bid === 265) {
      this.startGameplay();
    } else if (bid === 83) {
      this.audio.stopAll();
      this.streamPlayed.clear();
      this.mode = "TIMELINE";
      this.mainFrame = 3470;
      this._syncMainTo(3470);
      this._playFrameSounds(3470);
    } else if (bid === 87) {
      this.mode = "TIMELINE";
      this.mainFrame = 1081;
      this._syncMainTo(1081);
    } else if (bid === 88) {
      this.highScores = loadScores();
      this.highScoreReturnMode = "TITLE";
      this.hsScroll = 0;
      this.mode = "HIGHSCORES";
    } else if (bid === 176) {
      this.mainFrame = 1119;
      this._syncMainTo(1119);
    } else if (bid === 183) {
      this.mainFrame = 1118;
      this._syncMainTo(1118);
    } else if (bid === 184) {
      this.goToTitleMenu();
    } else if (bid === 279) {
      this.highScores = saveScore(this.vars.my_name, this.vars.score);
      this.highScoreReturnMode = "POSTGAME";
      this.hsScroll = 0;
      this.mode = "HIGHSCORES";
    } else if (bid === 281) {
      this._afterScoreContinue();
    } else if (bid === 316) {
      this.goToTitleMenu();
    } else if (bid === 319) {
      this.showToast("Original 2000 Credits Link: beastywhoopass.com (Offline Mode)");
    }
  }

  _afterScoreContinue() {
    this.audio.stopAll();
    this.streamPlayed.clear();
    this.mode = "TIMELINE";
    if (this.vars.score > 9999) {
      this.mainFrame = 2950;
      this._syncMainTo(2950);
      this._playFrameSounds(2950);
    } else {
      this.mainFrame = 2948;
      this._syncMainTo(2948);
    }
  }

  _handleHighScoreClick(sx, sy) {
    if (sx >= 190 && sx <= 360 && sy >= 352 && sy <= 386) {
      if (this.highScoreReturnMode === "POSTGAME") this._afterScoreContinue();
      else this.goToTitleMenu();
    } else if (this.highScoreReturnMode === "POSTGAME" && sx >= 40 && sx <= 165 && sy >= 352 && sy <= 386) {
      this.goToTitleMenu();
    }
  }

  _updateButtonHover() {
    let hit = null;
    for (let i = this.activeButtonBounds.length - 1; i >= 0; i--) {
      const b = this.activeButtonBounds[i];
      if (this.mouseX >= b.x0 && this.mouseX <= b.x1 && this.mouseY >= b.y0 && this.mouseY <= b.y1) {
        hit = b.bid;
        break;
      }
    }
    this.hoverBid = hit;
    this.canvas.style.cursor = (this.mode === "GAMEPLAY" && !this.paused) ? "none" : (hit ? "pointer" : "default");
  }

  tick12Fps() {
    this.cursorBlink = (this.cursorBlink + 1) % 12;
    if (this.paused) return;

    // Optional keyboard movement in gameplay
    if (this.mode === "GAMEPLAY" && this.mainFrame < 2051) {
      const spd = 16;
      if (this.keysDown.has("arrowleft") || this.keysDown.has("a")) this.chickenX = Math.max(0, this.chickenX - spd);
      if (this.keysDown.has("arrowright") || this.keysDown.has("d")) this.chickenX = Math.min(550, this.chickenX + spd);
      if (this.keysDown.has("arrowup") || this.keysDown.has("w")) this.chickenY = Math.max(0, this.chickenY - spd);
      if (this.keysDown.has("arrowdown") || this.keysDown.has("s")) this.chickenY = Math.min(400, this.chickenY + spd);
      this.vars.xDisplay = Math.round(this.chickenX);
      this.vars.yDisplay = Math.round(this.chickenY);
    }

    if (this.mode === "PRELOADER") {
      for (const obj of this.mainDisp.values()) if (obj.sprite) obj.sprite.tick(this.audio);
      this.preloaderTicks++;
      if (this.preloaderTicks >= 18) this.startIntro();
      return;
    }

    if (this.mode === "HIGHSCORES") return;

    if (this.mode === "TIMELINE") {
      for (const obj of this.mainDisp.values()) if (obj.sprite) obj.sprite.tick(this.audio);
      const stopFrames = new Set([692, 1118, 1119, 2178, 2458, 2945, 2948, 4064]);
      if (stopFrames.has(this.mainFrame)) return;

      let nxt = this.mainFrame + 1;
      if (this.mainFrame === 2087) nxt = 2945;
      else if (this.mainFrame === 2198) nxt = 2051;
      else if (this.mainFrame === 3374) { this.audio.stopAll(); nxt = 3470; }
      else if (nxt > 4064) nxt = 4064;

      this.mainFrame = nxt;
      this._syncMainTo(nxt);
      this._playFrameSounds(nxt);
      return;
    }

    if (this.mode === "GAMEPLAY") {
      this._tickGameplay();
    }
  }

  _tickGameplay() {
    if (this.playerHitCooldown > 0) this.playerHitCooldown--;

    // Check player death
    if (this.vars.dead !== 0 && this.mainFrame < 2148) {
      this.audio.stopAll();
      this.mode = "TIMELINE";
      this.mainFrame = 2148;
      this._syncMainTo(2148);
      this._playFrameSounds(2148);
      return;
    }

    // Update eggs
    for (const e of this.eggs) {
      if (!e.active) continue;
      e.x += 40;
      e.sprite.tick(null);
      if (e.x > 550) {
        e.active = false;
        e.x = -400;
      }
    }
    this.vars.shotsonscreen = this.eggs.filter(e => e.active).length;

    // Step child sprites & handle enemy/boss frame callbacks
    for (const obj of this.mainDisp.values()) {
      if (!obj.sprite) continue;
      obj.sprite.tick(this.audio, sp => {
        if (sp.spid === 151) { // Flame bird
          if (sp.frame === 1) sp.visible = true;
          if (sp.frame === 1 || sp.frame === 3 || sp.frame >= 8) sp.stop();
          if (sp.frame === 8 && sp.playing) {
            //Wait: check if just transitioned onto frame 8
          }
        } else if (sp.spid === 162) { // Spikey
          if (sp.frame === 1) sp.visible = true;
          if (sp.frame === 1 || sp.frame === 3 || sp.frame >= 6) sp.stop();
        } else if (sp.spid === 251) { // Boss
          this._handleBossSpriteFrame(sp);
        }
      });

      // Trigger on-entry effects for 151 / 162 after frame advance
      if (obj.sprite.spid === 151 && obj.sprite.frame === 8 && obj.sprite.visible) {
        obj.sprite.visible = false;
        obj.sprite.stop();
        this.vars.score += 500;
      }
      if (obj.sprite.spid === 162 && obj.sprite.frame === 5 && obj.sprite.visible) {
        obj.sprite.visible = false;
        obj.sprite.stop();
        this.vars.score += 450;
      }
    }

    // Collisions: eggs vs enemies & boss
    const bg1 = this._findByName("badguy1");
    const bg2 = this._findByName("badguy2");
    const bf1 = this._findByName("badfish1");
    const boss = this._findByName("boss");

    for (const e of this.eggs) {
      if (!e.active) continue;
      for (const bg of [bg1, bg2]) {
        if (bg && bg.sprite && bg.sprite.visible && bg.sprite.frame < 5) {
          const gx = bg.m[4] - e.x, gy = bg.m[5] - e.y;
          if (-40 < gx && gx < 80 && -20 < gy && gy < 30) bg.sprite.play();
        }
      }
      if (bf1 && bf1.sprite && bf1.sprite.visible && bf1.sprite.frame < 5) {
        const fx = bf1.m[4] - e.x, fy = bf1.m[5] - e.y;
        if (0 < fx && fx < 60 && -80 < fy && fy < 20) bf1.sprite.play();
      }
      if (boss && boss.sprite && boss.sprite.visible && boss.sprite.frame < 106) {
        const fx = boss.m[4] - e.x, fy = boss.m[5] - e.y;
        if (0 < fx && fx < 60 && 40 < fy && fy < 140) boss.sprite.play();
      }
    }

    // Collisions: enemies & boss vs Chicken
    for (const bg of [bg1, bg2]) {
      if (bg && bg.sprite && bg.sprite.visible && bg.sprite.frame < 5) {
        const dx = bg.m[4] - this.chickenX, dy = bg.m[5] - this.chickenY;
        if (-40 < dx && dx < 80 && -40 < dy && dy < 30) this._damagePlayer();
      }
    }
    if (bf1 && bf1.sprite && bf1.sprite.visible && bf1.sprite.frame < 5) {
      const fx = bf1.m[4] - this.chickenX, fy = bf1.m[5] - this.chickenY;
      if (-60 < fx && fx < 60 && -65 < fy && fy < 20) this._damagePlayer();
    }
    if (boss && boss.sprite && boss.sprite.visible && boss.sprite.frame < 101) {
      const bx = boss.m[4] - this.chickenX, by = boss.m[5] - this.chickenY;
      if (-100 < bx && bx < 150 && -65 < by && by < 130) this._damagePlayer();
    }

    // Main timeline wave & boss advancement (unless boss death paused main timeline)
    if (this.bossEndingStarted) return;

    let nxt = this.mainFrame + 1;
    // Handle exact original frame scripts
    if (this.mainFrame === 1333) {
      this.vars.count++;
      if (this.vars.count < 3) nxt = 1154;
    } else if (this.mainFrame === 1578) {
      this.vars.count2++;
      if (this.vars.count2 < 2) nxt = 1334;
    } else if (this.mainFrame === 1658) {
      this.vars.count++;
      if (this.vars.count < 9) nxt = 1629;
    } else if (this.mainFrame === 1718) {
      this.vars.count++;
      if (this.vars.count < 14) nxt = 1659;
      else this.audio.stopAll();
    } else if (this.mainFrame === 2050) {
      nxt = 1935;
    }

    this.mainFrame = nxt;
    this._syncMainTo(nxt);
    this._playFrameSounds(nxt);

    // Respawn resets matching original main frame actions
    const resetSp = (nm) => {
      const o = this._findByName(nm);
      if (o && o.sprite) { o.sprite.visible = true; o.sprite.gotoAndStop(1); }
    };
    if ([1207, 1255, 1299, 1334, 1404, 1466, 1514, 1661, 1691].includes(nxt)) resetSp("badguy1");
    if ([1199, 1255, 1299, 1334, 1445, 1501].includes(nxt)) resetSp("badguy2");
    if ([1629, 1644, 1659, 1674, 1689, 1704].includes(nxt)) resetSp("badfish1");
    if (nxt === 1892) resetSp("boss");
    if (nxt === 1890) resetSp("bosshealth");
  }

  _handleBossSpriteFrame(sp) {
    const f = sp.frame;
    const stopFrames = new Set([
      1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31,33,35,37,39,41,43,45,47,49,
      51,53,55,57,59,61,63,65,67,69,71,73,75,77,79,81,83,85,87,89,91,93,95,97,99,101
    ]);
    if (stopFrames.has(f)) sp.stop();
    if ([9,19,29,39,41,49,59,69,79,89,99].includes(f)) {
      const bh = this._findByName("bosshealth");
      if (bh && bh.sprite && bh.sprite.frame < 12) {
        const nf = bh.sprite.frame + 1;
        bh.sprite.gotoAndStop(nf);
        const sids = { 2:240, 3:241, 4:242, 5:242, 6:240, 7:242, 9:245 };
        if (sids[nf]) this.audio.play(sids[nf]);
      }
    }
    if (f === 82) {
      this.audio.stopAll();
    } else if (f === 83) {
      this.audio.play(249, { loops: 999 });
    } else if (f === 105) {
      this.audio.stopAll();
    } else if (f === 106) {
      this.audio.play(250);
    } else if (f === 108) {
      this.bossEndingStarted = true;
    } else if (f === 137) {
      sp.visible = false;
    } else if (f === 138) {
      sp.stop();
      // Cleanly transition into the F2051..2087 black fadeout -> F2945 Submit Score!
      this.bossEndingStarted = false;
      this.mode = "TIMELINE";
      this.mainFrame = 2051;
      this._syncMainTo(2051);
    }
  }

  render() {
    const dpr = Math.min(2.5, Math.max(1, window.devicePixelRatio || 1));
    const rect = this.canvas.getBoundingClientRect();
    const targetW = Math.max(550, Math.round((rect.width || 550) * dpr));
    const targetH = Math.max(400, Math.round((rect.height || 400) * dpr));
    if (this.canvas.width !== targetW || this.canvas.height !== targetH) {
      this.canvas.width = targetW;
      this.canvas.height = targetH;
    }
    const ctx = this.ctx;
    ctx.setTransform(targetW / 550, 0, 0, targetH / 400, 0, 0);
    ctx.fillStyle = "#ffffff";
    ctx.fillRect(0, 0, 550, 400);

    if (this.mode === "HIGHSCORES") {
      this._renderHighScores(ctx);
      return;
    }

    this.activeButtonBounds = [];
    const depths = Array.from(this.mainDisp.keys()).sort((a, b) => a - b);
    for (const d of depths) {
      const obj = this.mainDisp.get(d);
      if (obj.sprite && !obj.sprite.visible) continue;

      let mat = obj.m;
      if (obj.nm === "health" && this.mainFrame >= 1149 && this.mainFrame < 2222) {
        this._drawHealthMeter(ctx);
        continue;
      }
      if (this.mode === "GAMEPLAY") {
        if (obj.nm === "Chicken" && (this.mainFrame < 1861 || this.mainFrame >= 1889)) {
          if (this.playerHitCooldown > 0 && (this.playerHitCooldown % 2 === 1)) continue;
          mat = [obj.m[0], obj.m[1], obj.m[2], obj.m[3], this.chickenX, this.chickenY];
        } else if (obj.nm === "egg" || obj.nm === "egg2" || obj.nm === "egg3") {
          const idx = obj.nm === "egg" ? 0 : (obj.nm === "egg2" ? 1 : 2);
          const e = this.eggs[idx];
          if (!e.active || (this.mainFrame >= 1824 && this.mainFrame < 1889)) continue;
          ctx.save();
          ctx.translate(e.x, e.y);
          ctx.transform(0.2973, 0, 0, 0.2973, 14.3, 4.5);
          this._drawSprite(ctx, e.sprite, obj.cx, [1,0,0,1,0,0]);
          ctx.restore();
          continue;
        }
      } else if (this.mode === "PRELOADER" && obj.nm === "chicken") {
        mat = [obj.m[0], obj.m[1], obj.m[2], obj.m[3], this.mouseX, this.mouseY];
      }

      ctx.save();
      ctx.transform(mat[0], mat[1], mat[2], mat[3], mat[4], mat[5]);
      this._drawChar(ctx, obj.cid, obj.rat, obj.cx, obj.sprite, mat);
      ctx.restore();
    }

    if (this.paused) {
      ctx.save();
      ctx.setTransform(targetW / 550, 0, 0, targetH / 400, 0, 0);
      ctx.fillStyle = "rgba(0,0,0,0.55)";
      ctx.fillRect(0, 0, 550, 400);
      ctx.fillStyle = "#ff3333";
      ctx.font = "bold 38px 'Trebuchet MS', sans-serif";
      ctx.textAlign = "center";
      ctx.fillText("PAUSED", 275, 190);
      ctx.fillStyle = "#4ade80";
      ctx.font = "16px 'Trebuchet MS', sans-serif";
      ctx.fillText("Press P to Resume", 275, 225);
      ctx.restore();
    }
  }

  _drawChar(ctx, cid, ratio, cx, spriteObj, worldMat) {
    const s = String(cid);
    if (DATA.shapes[s]) drawShape(ctx, cid, cx);
    else if (DATA.morphs[s]) drawMorph(ctx, cid, ratio, cx);
    else if (DATA.texts[s]) drawText(ctx, cid, cx);
    else if (DATA.editTexts[s]) this._drawEditText(ctx, cid, cx);
    else if (DATA.buttons[s]) this._drawButton(ctx, cid, cx, worldMat);
    else if (spriteObj) this._drawSprite(ctx, spriteObj, cx, worldMat);
    else if (DATA.sprites[s]) {
      const tmp = new SpritePlayer(cid);
      this._drawSprite(ctx, tmp, cx, worldMat);
    }
  }

  _drawSprite(ctx, sp, cx, worldMat) {
    if (!sp.visible) return;
    const depths = Array.from(sp.disp.keys()).sort((a, b) => a - b);
    for (const d of depths) {
      const obj = sp.disp.get(d);
      if (obj.sprite && !obj.sprite.visible) continue;
      const cm = mulMat(worldMat, obj.m);
      ctx.save();
      ctx.transform(obj.m[0], obj.m[1], obj.m[2], obj.m[3], obj.m[4], obj.m[5]);
      this._drawChar(ctx, obj.cid, obj.rat, combineCx(cx, obj.cx), obj.sprite, cm);
      ctx.restore();
    }
  }

  _drawButton(ctx, cid, cx, worldMat) {
    const recs = DATA.buttons[String(cid)];
    if (!recs) return;
    // Register hitbox from Hit records (st & 8)
    let minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
    let hasHit = false;
    for (const r of recs) {
      if (!(r.st & 8)) continue;
      const sh = DATA.shapes[String(r.cid)];
      if (!sh) continue;
      const b = sh.b;
      const cm = mulMat(worldMat, r.m);
      for (const [px, py] of [[b[0],b[2]],[b[1],b[2]],[b[0],b[3]],[b[1],b[3]]]) {
        const [wx, wy] = applyMatPt(cm, px, py);
        minX = Math.min(minX, wx); maxX = Math.max(maxX, wx);
        minY = Math.min(minY, wy); maxY = Math.max(maxY, wy);
        hasHit = true;
      }
    }
    if (hasHit && cid !== 21 && cid !== 212 && cid !== 46) {
      this.activeButtonBounds.push({ bid: cid, x0: minX, y0: minY, x1: maxX, y1: maxY });
    }
    let stateBit = 1; // Up
    if (this.hoverBid === cid) stateBit = this.mouseDown ? 4 : 2;
    const drawRecs = recs.filter(r => (r.st & stateBit) !== 0).sort((a, b) => a.d - b.d);
    for (const r of drawRecs) {
      ctx.save();
      ctx.transform(r.m[0], r.m[1], r.m[2], r.m[3], r.m[4], r.m[5]);
      this._drawChar(ctx, r.cid, 0, combineCx(cx, r.cx), null, mulMat(worldMat, r.m));
      ctx.restore();
    }
  }

  _drawEditText(ctx, cid, cx) {
    const et = DATA.editTexts[String(cid)];
    if (!et) return;
    ctx.save();
    if (et.border) {
      ctx.fillStyle = "#ffffff";
      ctx.strokeStyle = "#000000";
      ctx.lineWidth = 1;
      ctx.fillRect(et.b[0], et.b[2], et.b[1] - et.b[0], et.b[3] - et.b[2]);
      ctx.strokeRect(et.b[0], et.b[2], et.b[1] - et.b[0], et.b[3] - et.b[2]);
    }
    let text = "";
    if (et.var === "score" || et.var === "my_score") text = String(this.vars.score);
    else if (et.var === "XDisplay") text = String(this.vars.xDisplay);
    else if (et.var === "yDisplay") text = String(this.vars.yDisplay);
    else if (et.var === "my_name") {
      text = this.vars.my_name + (this.nameFocused && this.cursorBlink < 6 ? "|" : "");
    }
    ctx.fillStyle = rgbaStr(applyCx(et.c, cx));
    ctx.font = `${et.size}px "Times New Roman", serif`;
    ctx.textBaseline = "middle";
    const midY = (et.b[2] + et.b[3]) / 2 + 1;
    if (et.align === 2) {
      ctx.textAlign = "center";
      ctx.fillText(text, (et.b[0] + et.b[1]) / 2, midY);
    } else {
      ctx.textAlign = "left";
      ctx.fillText(text, et.b[0] + 4, midY);
    }
    ctx.restore();
  }

  _drawHealthMeter(ctx) {
    const h = this._findByName("health");
    const hf = (h && h.sprite) ? h.sprite.frame : this.healthFrame;
    const pct = Math.max(0, Math.min(100, (11 - hf) * 10));

    ctx.save();
    // High-contrast label pill above meter
    ctx.fillStyle = "rgba(12, 14, 18, 0.75)";
    ctx.fillRect(15, 330, 118, 18);
    ctx.font = "bold 12px 'Trebuchet MS', sans-serif";
    ctx.textAlign = "left";
    ctx.textBaseline = "middle";
    ctx.fillStyle = "rgba(0,0,0,0.85)";
    ctx.fillText("Health-O-Meter", 21, 340);
    ctx.fillStyle = "#ff4444";
    ctx.fillText("Health-O-Meter", 20, 339);

    // Full-width dark track + proportional color fill
    const bx = 15, by = 352, bw = 255, bh = 20;
    ctx.fillStyle = "rgba(18, 22, 28, 0.88)";
    ctx.fillRect(bx, by, bw, bh);

    if (pct > 0) {
      ctx.fillStyle = pct >= 70 ? "#00ee33" : (pct >= 40 ? "#facc15" : "#ef4444");
      ctx.fillRect(bx, by, bw * (pct / 100), bh);
    }

    ctx.strokeStyle = "#0a0a0a";
    ctx.lineWidth = 1.5;
    ctx.strokeRect(bx, by, bw, bh);

    ctx.font = "bold 13px Consolas, monospace";
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    const label = pct + "%";
    ctx.lineWidth = 3;
    ctx.strokeStyle = "rgba(0,0,0,0.85)";
    ctx.strokeText(label, bx + bw / 2, by + bh / 2 + 0.5);
    ctx.fillStyle = "#ffffff";
    ctx.fillText(label, bx + bw / 2, by + bh / 2 + 0.5);
    ctx.restore();
  }

  _renderHighScores(ctx) {
    ctx.fillStyle = "#060609";
    ctx.fillRect(0, 0, 550, 400);
    // Arcade border
    ctx.strokeStyle = "#00cc00";
    ctx.lineWidth = 3;
    ctx.strokeRect(10, 10, 530, 380);

    ctx.fillStyle = "#ff2222";
    ctx.font = "bold 24px 'Trebuchet MS', sans-serif";
    ctx.textAlign = "center";
    ctx.fillText("THE CHICKEN-ATOR TOP 50 WARRIORS", 275, 42);

    ctx.fillStyle = "#33ee33";
    ctx.font = "12px monospace";
    ctx.fillText("LOCAL OFFLINE HALL OF FAME", 275, 60);

    ctx.textAlign = "left";
    ctx.font = "bold 13px monospace";
    ctx.fillStyle = "#aaa";
    ctx.fillText("RANK", 36, 86);
    ctx.fillText("WARRIOR", 96, 86);
    ctx.textAlign = "right";
    ctx.fillText("SCORE", 420, 86);
    ctx.fillText("DATE", 514, 86);

    ctx.strokeStyle = "#333";
    ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(28, 92); ctx.lineTo(522, 92); ctx.stroke();

    const start = this.hsScroll;
    const rows = this.highScores.slice(start, start + 10);
    for (let i = 0; i < rows.length; i++) {
      const r = rows[i];
      const y = 114 + i * 23;
      if (r.isNew) {
        ctx.fillStyle = "rgba(0, 200, 0, 0.16)";
        ctx.fillRect(28, y - 15, 494, 21);
      }
      ctx.fillStyle = r.isNew ? "#4ade80" : (i === 0 && start === 0 ? "#ffd700" : "#f0f0f0");
      ctx.font = "bold 14px monospace";
      ctx.textAlign = "left";
      ctx.fillText(`#${start + i + 1}`, 36, y);
      ctx.fillText(r.name, 96, y);
      ctx.textAlign = "right";
      ctx.fillText(String(r.score), 420, y);
      ctx.fillStyle = "#888";
      ctx.font = "12px monospace";
      ctx.fillText(r.date || "", 514, y);
    }

    // Bottom buttons
    const drawArcadeBtn = (x, y, w, h, label, hover) => {
      ctx.fillStyle = hover ? "#dd3333" : "#aa2222";
      ctx.strokeStyle = "#22ee22";
      ctx.lineWidth = 2;
      ctx.fillRect(x, y, w, h);
      ctx.strokeRect(x, y, w, h);
      ctx.fillStyle = "#ffffff";
      ctx.font = "bold 14px 'Trebuchet MS', sans-serif";
      ctx.textAlign = "center";
      ctx.fillText(label, x + w / 2, y + h / 2 + 5);
    };
    const isHovContinue = this.mouseX >= 190 && this.mouseX <= 360 && this.mouseY >= 352 && this.mouseY <= 386;
    drawArcadeBtn(190, 352, 170, 34, this.highScoreReturnMode === "POSTGAME" ? "CONTINUE" : "BACK TO MENU", isHovContinue);
    if (this.highScoreReturnMode === "POSTGAME") {
      const isHovMenu = this.mouseX >= 40 && this.mouseX <= 165 && this.mouseY >= 352 && this.mouseY <= 386;
      drawArcadeBtn(40, 352, 125, 34, "MAIN MENU", isHovMenu);
    }
    this.canvas.style.cursor = isHovContinue ? "pointer" : "default";
  }

  run() {
    const stepMs = 1000 / 12;
    const loop = (now) => {
      const dt = Math.min(250, now - this.lastTick);
      this.lastTick = now;
      this.acc += dt;
      while (this.acc >= stepMs) {
        this.tick12Fps();
        this.acc -= stepMs;
      }
      this.render();
      requestAnimationFrame(loop);
    };
    requestAnimationFrame(loop);
  }
}

const game = new ChickenAtorGame(document.getElementById("stage"));
game.run();
</script>
</body>
</html>
"""

out_html = HTML_TEMPLATE.replace("__WEB_BUNDLE_JSON__", bundle_json)
with open(OUT_HTML, "w", encoding="utf-8") as f:
    f.write(out_html)
print(f"Wrote {OUT_HTML} ({os.path.getsize(OUT_HTML)} bytes)!")
