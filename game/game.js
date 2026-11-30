const canvas = document.getElementById('game');
const ctx = canvas.getContext('2d');
ctx.imageSmoothingEnabled = false;
const W = canvas.width;   // 128
const H = canvas.height;  // 64

const btnConnect = document.getElementById('btnConnect');
const statusEl = document.getElementById('status');
const debugEl = document.getElementById('serialDebug');

// --- RETRO WEB AUDIO SYNTH (Zero external files) ---
let audioCtx = null;
function initAudio() {
  if (!audioCtx && (window.AudioContext || window.webkitAudioContext)) {
    audioCtx = new (window.AudioContext || window.webkitAudioContext)();
  }
  if (audioCtx && audioCtx.state === 'suspended') audioCtx.resume();
}

function playBeep(freq, dur, type = 'square', vol = 0.08, slideTo = null) {
  if (!audioCtx) return;
  const osc = audioCtx.createOscillator();
  const gain = audioCtx.createGain();
  osc.type = type;
  osc.frequency.setValueAtTime(freq, audioCtx.currentTime);
  if (slideTo) osc.frequency.exponentialRampToValueAtTime(slideTo, audioCtx.currentTime + dur);
  gain.gain.setValueAtTime(vol, audioCtx.currentTime);
  gain.gain.exponentialRampToValueAtTime(0.001, audioCtx.currentTime + dur);
  osc.connect(gain);
  gain.connect(audioCtx.destination);
  osc.start();
  osc.stop(audioCtx.currentTime + dur);
}

const enemySprites = [
  Object.assign(new Image(), { src: 'enemy.png?v=23' }),
  Object.assign(new Image(), { src: 'enemy_caco.png?v=23' }),
  Object.assign(new Image(), { src: 'enemy_skull.png?v=23' })
];
const chestImg = Object.assign(new Image(), { src: 'chest.png?v=24' });

// --- PROCEDURAL FLOOR GENERATOR (50+ FLOORS) ---
const MAP_W = 14;
const MAP_H = 12;

function generateFloorMap(floorNum) {
  const m = Array.from({ length: MAP_H }, (_, y) =>
    Array.from({ length: MAP_W }, (__, x) =>
      (x === 0 || y === 0 || x === MAP_W - 1 || y === MAP_H - 1) ? 1 : 0
    )
  );

  // Deterministic-ish but varied pillars & walls per floor
  const pillarCount = 10 + (floorNum % 8);
  for (let i = 0; i < pillarCount; i++) {
    const px = 2 + Math.floor(Math.random() * (MAP_W - 4));
    const py = 2 + Math.floor(Math.random() * (MAP_H - 4));
    if (px <= 3 && py <= 3) continue; // Keep spawn area open
    // Avoid blocking corridors completely by leaving gaps
    if (m[py - 1][px] === 0 && m[py + 1][px] === 0) {
      m[py][px] = 1 + (i % 3);
    }
  }
  return m;
}

// --- WEAPONS ---
const WEAPONS = {
  PISTOL:  { name: 'PISTOL',  dmgMult: 1.0, fireRate: 0.28, mag: 8,  spread: 0.16, pellets: 1 },
  SHOTGUN: { name: 'SHOTGUN', dmgMult: 0.8, fireRate: 0.55, mag: 4,  spread: 0.30, pellets: 3 },
  SMG:     { name: 'SMG',     dmgMult: 0.6, fireRate: 0.12, mag: 20, spread: 0.18, pellets: 1 },
  RAILGUN: { name: 'RAILGUN', dmgMult: 2.5, fireRate: 0.70, mag: 3,  spread: 0.10, pellets: 1 }
};

// --- ENEMY ARCHETYPES (0=Imp, 1=Cacodemon, 2=Lost Soul) ---
const ARCHETYPES = [
  { speed: 1.10, hp: 2, dmg: 10, exp: 25 },
  { speed: 0.75, hp: 4, dmg: 18, exp: 45 },
  { speed: 1.75, hp: 1, dmg: 8,  exp: 20 }
];

// --- UPGRADE CARDS POOL ---
const UPGRADE_POOL = [
  { id: 'dmg',  l1: 'DMG',  l2: '+1',  apply: () => { player.damage += 1; } },
  { id: 'hp',   l1: 'HP',   l2: '+30', apply: () => { player.maxHp += 15; player.hp = Math.min(player.maxHp, player.hp + 30); } },
  { id: 'spd',  l1: 'SPD',  l2: '+15', apply: () => { player.speed *= 1.15; } },
  { id: 'mag',  l1: 'MAG',  l2: '+4',  apply: () => { player.maxMag += 4; player.mag = player.maxMag; player.reloadTime = Math.max(0.45, player.reloadTime * 0.85); } },
  { id: 'fire', l1: 'FIRE', l2: '+20', apply: () => { player.fireRate = Math.max(0.10, player.fireRate * 0.8); } }
];

// --- PERSISTENT META-PROGRESSION (localStorage) ---
const SAVE_KEY = 'oled_doom_meta_v1';
let meta = { coins: 0, hpLvl: 0, dmgLvl: 0, spdLvl: 0, magLvl: 0 };
try {
  const saved = JSON.parse(localStorage.getItem(SAVE_KEY));
  if (saved && typeof saved.coins === 'number') meta = { ...meta, ...saved };
} catch (_) {}

function saveMeta() {
  try { localStorage.setItem(SAVE_KEY, JSON.stringify(meta)); } catch (_) {}
}

const SHOP_ITEMS = [
  { key: 'hpLvl',  label: 'HP+20',  baseCost: 100 },
  { key: 'dmgLvl', label: 'DMG+1',  baseCost: 250 },
  { key: 'spdLvl', label: 'SPD+10', baseCost: 150 },
  { key: 'magLvl', label: 'MAG+2',  baseCost: 150 }
];

// --- GAME STATE ---
let MAP = generateFloorMap(1);
let gameState = 'MENU'; // 'MENU' | 'SHOP' | 'PLAYING' | 'LEVEL_UP' | 'GAME_OVER'
let floor = 1;
const MAX_FLOORS = 50;
let score = 0;
let showMap = true;
let shootFlash = 0;
let shootCooldown = 0;
let damageFlash = 0;
let shakeTimer = 0;
let shakeMag = 0;
let bannerText = '';
let bannerTimer = 0;

const player = {
  x: 1.5, y: 1.5, dir: 0,
  speed: 2.8, rotSpeed: 2.4,
  hp: 100, maxHp: 100, invuln: 0,
  shield: 0,
  weapon: WEAPONS.PISTOL,
  damage: 1, fireRate: 0.28,
  mag: 8, maxMag: 8, reloadTimer: 0, reloadTime: 1.2,
  level: 1, exp: 0, expToNext: 50
};

let enemies = [];
let chests = [];
let levelUpCards = [];
let selectedCard = 0;
let menuIndex = 0;
let shopIndex = 0;
let gameOverIndex = 0;
let lockTimer = 0;
let menuMoveCooldown = 0;
let prevActionDown = false;

// --- INPUT STATE ---
const keysDown = {};
const arduinoInput = { move: 0, turn: 0, shoot: false };

window.addEventListener('keydown', e => {
  initAudio();
  keysDown[e.code] = true;
  if (e.code === 'KeyM') showMap = !showMap;
  if (e.code === 'KeyR') {
    if (gameState === 'GAME_OVER') resetGame();
    else if (gameState === 'PLAYING' && player.mag < player.maxMag && player.reloadTimer <= 0) {
      player.reloadTimer = player.reloadTime;
    }
  }
});
window.addEventListener('keyup', e => { keysDown[e.code] = false; });

function showBanner(text, dur = 1.6) {
  bannerText = text;
  bannerTimer = dur;
}

function equipWeapon(w) {
  player.weapon = w;
  player.fireRate = w.fireRate;
  player.maxMag = w.mag + meta.magLvl * 2;
  player.mag = player.maxMag;
  player.reloadTimer = 0;
}

function spawnFloor(floorNum) {
  floor = floorNum;
  MAP = generateFloorMap(floor);
  player.x = 1.5;
  player.y = 1.5;
  player.dir = 0;

  const isBossFloor = (floor % 5 === 0);
  showBanner(isBossFloor ? `BOSS FLR ${floor}` : `FLOOR ${floor}`, 1.8);

  const openTiles = [];
  for (let y = 1; y < MAP_H - 1; y++) {
    for (let x = 1; x < MAP_W - 1; x++) {
      if (MAP[y][x] === 0 && Math.hypot(x + 0.5 - player.x, y + 0.5 - player.y) > 3.2) {
        openTiles.push({ x: x + 0.5, y: y + 0.5 });
      }
    }
  }

  // Spawn 1-2 Chests per floor
  chests = [];
  const chestCount = Math.min(openTiles.length, 1 + (floor % 2));
  for (let i = 0; i < chestCount; i++) {
    const idx = Math.floor(Math.random() * openTiles.length);
    const pos = openTiles.splice(idx, 1)[0];
    chests.push({ x: pos.x, y: pos.y, opened: false });
  }

  // Spawn Enemies (scaled up to Floor 50)
  enemies = [];
  const count = Math.min(openTiles.length, 3 + Math.min(12, Math.floor(floor * 0.8)));
  const hpBonus = Math.floor((floor - 1) / 2);

  for (let i = 0; i < count; i++) {
    const idx = Math.floor(Math.random() * openTiles.length);
    const pos = openTiles.splice(idx, 1)[0];
    const type = Math.floor(Math.random() * ARCHETYPES.length);
    const arch = ARCHETYPES[type];
    const isBoss = isBossFloor && i === 0;
    const bossMult = isBoss ? 3 : 1;

    enemies.push({
      x: pos.x,
      y: pos.y,
      type,
      isBoss,
      hp: (arch.hp + hpBonus) * bossMult,
      maxHp: (arch.hp + hpBonus) * bossMult,
      alive: true,
      hitFlash: 0
    });
  }
}

function resetGame() {
  gameState = 'PLAYING';
  score = 0;
  shootFlash = 0;
  shootCooldown = 0;
  damageFlash = 0;

  player.speed = 2.8 * (1 + meta.spdLvl * 0.10);
  player.hp = 100 + meta.hpLvl * 20;
  player.maxHp = player.hp;
  player.invuln = 0;
  player.shield = 0;
  player.damage = 1 + meta.dmgLvl;
  equipWeapon(WEAPONS.PISTOL);
  player.reloadTime = 1.2;
  player.level = 1;
  player.exp = 0;
  player.expToNext = 50;

  spawnFloor(1);
}

function triggerLevelUp() {
  gameState = 'LEVEL_UP';
  player.level++;
  player.exp -= player.expToNext;
  player.expToNext = 50 + (player.level - 1) * 35;

  const pool = [...UPGRADE_POOL];
  levelUpCards = [];
  for (let i = 0; i < 3; i++) {
    const idx = Math.floor(Math.random() * pool.length);
    levelUpCards.push(pool.splice(idx, 1)[0]);
  }
  selectedCard = 1;
  lockTimer = 2.0;
  menuMoveCooldown = 0.25;
  prevActionDown = true;
}

// --- WEB SERIAL API ---
let port = null;

btnConnect.addEventListener('click', async () => {
  initAudio();
  if (!('serial' in navigator)) {
    alert('Web Serial API no soportada. Usa Chrome o Edge en localhost.');
    return;
  }
  try {
    port = await navigator.serial.requestPort();
    await port.open({ baudRate: 115200 });
    statusEl.textContent = 'Estado: Conectado (115200 baud)';
    btnConnect.disabled = true;

    readSerialLoop();
  } catch (err) {
    statusEl.textContent = 'Error: ' + err.message;
  }
});

async function readSerialLoop() {
  try {
    const reader = port.readable.getReader();
    const decoder = new TextDecoder();
    let buffer = '';

    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      if (value) {
        buffer += decoder.decode(value, { stream: true });
        const lines = buffer.split('\n');
        buffer = lines.pop();

        for (const line of lines) {
          const clean = line.trim();
          if (clean) parseArduinoLine(clean);
        }
      }
    }
  } catch (err) {
    debugEl.textContent = `ERR: ${err.message}`;
  }
}

function parseArduinoLine(line) {
  const parts = line.split(',');
  if (parts.length !== 3) return;

  const rawX = parseInt(parts[0], 10);
  const rawY = parseInt(parts[1], 10);
  const sw   = parseInt(parts[2], 10);
  if (Number.isNaN(rawX) || Number.isNaN(rawY) || Number.isNaN(sw)) return;

  const dx = Math.abs(rawX - 512) > 90 ? (rawX - 512) / 512 : 0;
  const dy = Math.abs(rawY - 512) > 90 ? (rawY - 512) / 512 : 0;

  arduinoInput.turn = dx;
  arduinoInput.move = -dy;
  arduinoInput.shoot = (sw === 0);

  debugEl.textContent = `RX: X=${rawX} Y=${rawY} SW=${sw}`;
}

// --- CHESTS & LOOT ---
function openChest(c) {
  c.opened = true;
  playBeep(520, 0.14, 'square', 0.08, 880);
  const roll = Math.random();
  if (roll < 0.30) {
    player.hp = Math.min(player.maxHp, player.hp + 25);
    showBanner('MEDKIT +25HP', 1.5);
  } else if (roll < 0.55) {
    const wList = [WEAPONS.SHOTGUN, WEAPONS.SMG, WEAPONS.RAILGUN];
    const w = wList[Math.floor(Math.random() * wList.length)];
    equipWeapon(w);
    showBanner(`GOT ${w.name}`, 1.5);
  } else if (roll < 0.75) {
    player.shield += 20;
    showBanner('SHIELD +20', 1.5);
  } else if (roll < 0.90) {
    player.damage += 1;
    showBanner('BOOST DMG+1', 1.5);
  } else {
    player.mag = player.maxMag;
    player.reloadTimer = 0;
    score += 100;
    showBanner('AMMO + 100C', 1.5);
  }
}

// --- GAME LOGIC ---
function tryShoot() {
  if (shootCooldown > 0 || player.reloadTimer > 0) return;
  if (player.mag <= 0) {
    player.reloadTimer = player.reloadTime;
    return;
  }

  player.mag--;
  shootFlash = 0.10;
  shootCooldown = player.fireRate;

  // Weapon-specific retro sound + screen shake for heavy weapons
  if (player.weapon === WEAPONS.SHOTGUN) {
    playBeep(180, 0.14, 'sawtooth', 0.10, 50);
    shakeTimer = 0.10; shakeMag = 2;
  } else if (player.weapon === WEAPONS.RAILGUN) {
    playBeep(880, 0.18, 'square', 0.09, 140);
    shakeTimer = 0.12; shakeMag = 2;
  } else if (player.weapon === WEAPONS.SMG) {
    playBeep(320, 0.06, 'square', 0.06, 120);
  } else {
    playBeep(260, 0.09, 'square', 0.08, 90);
  }

  if (player.mag === 0) {
    player.reloadTimer = player.reloadTime;
  }

  const dmg = Math.max(1, Math.round(player.damage * player.weapon.dmgMult));

  // Hitscan check (supports multi-pellet for Shotgun)
  for (let p = 0; p < player.weapon.pellets; p++) {
    let closestDist = Infinity;
    let hitEnemy = null;

    for (const e of enemies) {
      if (!e.alive) continue;
      const dx = e.x - player.x;
      const dy = e.y - player.y;
      const dist = Math.hypot(dx, dy);
      let diff = Math.atan2(dy, dx) - player.dir;
      while (diff > Math.PI) diff -= Math.PI * 2;
      while (diff < -Math.PI) diff += Math.PI * 2;

      if (Math.abs(diff) < player.weapon.spread && dist < closestDist) {
        if (dist <= zBuffer[(W / 2) | 0] + 0.25) {
          closestDist = dist;
          hitEnemy = e;
        }
      }
    }

    if (hitEnemy) {
      hitEnemy.hp -= dmg;
      hitEnemy.hitFlash = 0.12;
      if (hitEnemy.hp <= 0) {
        hitEnemy.alive = false;
        const arch = ARCHETYPES[hitEnemy.type];
        const mult = hitEnemy.isBoss ? 3 : 1;
        score += arch.exp * 4 * mult;
        player.exp += arch.exp * mult;
        if (player.exp >= player.expToNext) {
          triggerLevelUp();
          return;
        }
      }
    }
  }
}

function updateEnemies(dt) {
  let aliveCount = 0;

  for (let i = 0; i < enemies.length; i++) {
    const e = enemies[i];
    if (!e.alive) continue;
    aliveCount++;

    if (e.hitFlash > 0) e.hitFlash -= dt;

    const arch = ARCHETYPES[e.type];
    const dx = player.x - e.x;
    const dy = player.y - e.y;
    const dist = Math.hypot(dx, dy);

    if (dist < 0.65) {
      if (player.invuln <= 0) {
        let incoming = arch.dmg + Math.floor(floor / 5) * 2;
        if (player.shield > 0) {
          const absorbed = Math.min(player.shield, incoming);
          player.shield -= absorbed;
          incoming -= absorbed;
        }
        player.hp = Math.max(0, player.hp - incoming);
        player.invuln = 0.6;
        damageFlash = 0.22;
        shakeTimer = 0.18;
        shakeMag = 2;
        playBeep(110, 0.16, 'sawtooth', 0.10, 45);
        if (player.hp <= 0) {
          meta.coins += score;
          saveMeta();
          gameState = 'GAME_OVER';
          gameOverIndex = 0;
          lockTimer = 2.0;
          prevActionDown = true;
          return;
        }
      }
    } else if (dist < 7.5) {
      let vx = (dx / dist) * arch.speed;
      let vy = (dy / dist) * arch.speed;

      for (let j = 0; j < enemies.length; j++) {
        if (i === j || !enemies[j].alive) continue;
        const ox = e.x - enemies[j].x;
        const oy = e.y - enemies[j].y;
        const od = Math.hypot(ox, oy);
        if (od > 0.01 && od < 0.6) {
          vx += (ox / od) * 1.2;
          vy += (oy / od) * 1.2;
        }
      }

      const nx = e.x + vx * dt;
      const ny = e.y + vy * dt;
      if (MAP[Math.floor(e.y)][Math.floor(nx)] === 0) e.x = nx;
      if (MAP[Math.floor(ny)][Math.floor(e.x)] === 0) e.y = ny;
    }
  }

  if (aliveCount === 0 && gameState === 'PLAYING') {
    if (floor >= MAX_FLOORS) {
      score += 1000;
      meta.coins += score;
      saveMeta();
      showBanner('50 FLOORS CLEAR!', 3.0);
    }
    spawnFloor(floor + 1);
  }
}

function update(dt) {
  const actionDown = Boolean(keysDown['Space'] || arduinoInput.shoot);
  const actionPressed = actionDown && !prevActionDown;
  prevActionDown = actionDown;

  let turn = arduinoInput.turn;
  if (keysDown['KeyA'] || keysDown['ArrowLeft']) turn -= 1;
  if (keysDown['KeyD'] || keysDown['ArrowRight']) turn += 1;

  let move = arduinoInput.move;
  if (keysDown['KeyW'] || keysDown['ArrowUp']) move += 1;
  if (keysDown['KeyS'] || keysDown['ArrowDown']) move -= 1;

  if (menuMoveCooldown > 0) menuMoveCooldown -= dt;
  if (lockTimer > 0) lockTimer = Math.max(0, lockTimer - dt);

  if (gameState === 'MENU') {
    if (menuMoveCooldown <= 0 && Math.abs(move) > 0.45) {
      menuIndex = (menuIndex + 1) % 2;
      menuMoveCooldown = 0.22;
    }
    if (actionPressed) {
      if (menuIndex === 0) resetGame();
      else { gameState = 'SHOP'; shopIndex = 0; }
    }
    return;
  }

  if (gameState === 'SHOP') {
    const totalItems = SHOP_ITEMS.length + 1;
    if (menuMoveCooldown <= 0) {
      if (move > 0.45) {
        shopIndex = (shopIndex + totalItems - 1) % totalItems;
        menuMoveCooldown = 0.20;
      } else if (move < -0.45) {
        shopIndex = (shopIndex + 1) % totalItems;
        menuMoveCooldown = 0.20;
      }
    }
    if (actionPressed) {
      if (shopIndex === SHOP_ITEMS.length) {
        gameState = 'MENU';
      } else {
        const item = SHOP_ITEMS[shopIndex];
        const cost = item.baseCost * (meta[item.key] + 1);
        if (meta.coins >= cost) {
          meta.coins -= cost;
          meta[item.key]++;
          saveMeta();
        }
      }
    }
    return;
  }

  if (gameState === 'LEVEL_UP') {
    if (menuMoveCooldown <= 0) {
      if (turn < -0.45) {
        selectedCard = (selectedCard + 2) % 3;
        menuMoveCooldown = 0.22;
      } else if (turn > 0.45) {
        selectedCard = (selectedCard + 1) % 3;
        menuMoveCooldown = 0.22;
      }
    }
    if (actionPressed && lockTimer <= 0) {
      levelUpCards[selectedCard].apply();
      gameState = 'PLAYING';
    }
    return;
  }

  if (gameState === 'GAME_OVER') {
    if (menuMoveCooldown <= 0 && Math.abs(move) > 0.45) {
      gameOverIndex = (gameOverIndex + 1) % 2;
      menuMoveCooldown = 0.22;
    }
    if (actionPressed && lockTimer <= 0) {
      if (gameOverIndex === 0) resetGame();
      else gameState = 'MENU';
    }
    return;
  }

  // PLAYING state
  if (shootFlash > 0) shootFlash -= dt;
  if (shootCooldown > 0) shootCooldown -= dt;
  if (damageFlash > 0) damageFlash -= dt;
  if (shakeTimer > 0) shakeTimer -= dt;
  if (bannerTimer > 0) bannerTimer -= dt;
  if (player.invuln > 0) player.invuln -= dt;

  if (player.reloadTimer > 0) {
    player.reloadTimer -= dt;
    if (player.reloadTimer <= 0) {
      player.reloadTimer = 0;
      player.mag = player.maxMag;
    }
  }

  if (actionDown) tryShoot();

  player.dir += turn * player.rotSpeed * dt;

  const nx = player.x + Math.cos(player.dir) * move * player.speed * dt;
  const ny = player.y + Math.sin(player.dir) * move * player.speed * dt;

  if (MAP[Math.floor(player.y)][Math.floor(nx)] === 0) player.x = nx;
  if (MAP[Math.floor(ny)][Math.floor(player.x)] === 0) player.y = ny;

  // Check chest pickup
  for (const c of chests) {
    if (!c.opened && Math.hypot(c.x - player.x, c.y - player.y) < 0.75) {
      openChest(c);
    }
  }

  updateEnemies(dt);
}

// --- 1-BIT DITHER PATTERNS FOR DEPTH ---
function makeDitherPattern(matrix) {
  const c = document.createElement('canvas');
  c.width = 4; c.height = 4;
  const pctx = c.getContext('2d');
  pctx.fillStyle = '#fff';
  for (let y = 0; y < 4; y++) {
    for (let x = 0; x < 4; x++) {
      if (matrix[y][x]) pctx.fillRect(x, y, 1, 1);
    }
  }
  return ctx.createPattern(c, 'repeat');
}

const PAT_50 = makeDitherPattern([[1,0,1,0],[0,1,0,1],[1,0,1,0],[0,1,0,1]]);
const PAT_25 = makeDitherPattern([[1,0,0,0],[0,0,1,0],[1,0,0,0],[0,0,1,0]]);
const PAT_12 = makeDitherPattern([[1,0,0,0],[0,0,0,0],[0,0,1,0],[0,0,0,0]]);

// --- RAYCASTER RENDER ---
const FOV = Math.PI / 3;
const zBuffer = new Float32Array(W);

function renderWorld() {
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, W, H);

  ctx.save();
  if (shakeTimer > 0) {
    const sx = Math.round((Math.random() * 2 - 1) * shakeMag);
    const sy = Math.round((Math.random() * 2 - 1) * shakeMag);
    ctx.translate(sx, sy);
  }

  let prevMapKey = -1;
  for (let col = 0; col < W; col++) {
    const rayAngle = player.dir - FOV / 2 + (col / W) * FOV;
    const rayDirX = Math.cos(rayAngle);
    const rayDirY = Math.sin(rayAngle);

    let mapX = Math.floor(player.x);
    let mapY = Math.floor(player.y);

    const deltaDistX = rayDirX === 0 ? 1e30 : Math.abs(1 / rayDirX);
    const deltaDistY = rayDirY === 0 ? 1e30 : Math.abs(1 / rayDirY);

    let stepX, stepY, sideDistX, sideDistY;
    if (rayDirX < 0) {
      stepX = -1;
      sideDistX = (player.x - mapX) * deltaDistX;
    } else {
      stepX = 1;
      sideDistX = (mapX + 1.0 - player.x) * deltaDistX;
    }
    if (rayDirY < 0) {
      stepY = -1;
      sideDistY = (player.y - mapY) * deltaDistY;
    } else {
      stepY = 1;
      sideDistY = (mapY + 1.0 - player.y) * deltaDistY;
    }

    let hit = 0;
    let side = 0;
    let steps = 0;
    while (hit === 0 && steps < 24) {
      steps++;
      if (sideDistX < sideDistY) {
        sideDistX += deltaDistX;
        mapX += stepX;
        side = 0;
      } else {
        sideDistY += deltaDistY;
        mapY += stepY;
        side = 1;
      }
      if (mapX < 0 || mapY < 0 || mapY >= MAP_H || mapX >= MAP_W) {
        hit = 1;
        break;
      }
      hit = MAP[mapY][mapX];
    }

    const rawDist = side === 0 ? sideDistX - deltaDistX : sideDistY - deltaDistY;
    const perpDist = Math.max(0.1, rawDist * Math.cos(rayAngle - player.dir));
    zBuffer[col] = perpDist;

    const wh = Math.min(H * 2, H / perpDist) | 0;
    const wy = ((H - wh) / 2) | 0;

    const mapKey = (mapY << 8) | (mapX << 1) | side;
    const isCorner = mapKey !== prevMapKey;
    prevMapKey = mapKey;

    const shade = Math.max(0, 1 - perpDist / 10) - (side === 1 ? 0.22 : 0);

    if (isCorner) {
      ctx.fillStyle = '#000';
      ctx.fillRect(col, wy, 1, wh);
    } else {
      ctx.fillStyle = shade > 0.52 ? PAT_50 : (shade > 0.25 ? PAT_25 : PAT_12);
      ctx.fillRect(col, wy, 1, wh);
    }

    ctx.fillStyle = '#fff';
    ctx.fillRect(col, wy, 1, 1);
    ctx.fillRect(col, wy + wh - 1, 1, 1);
  }

  // Collect & sort sprites (enemies + unopened chests) back-to-front
  const sprites = [];
  for (const e of enemies) {
    if (!e.alive) continue;
    const dx = e.x - player.x, dy = e.y - player.y;
    sprites.push({ kind: 'enemy', obj: e, dx, dy, dist: Math.hypot(dx, dy) });
  }
  for (const c of chests) {
    if (c.opened) continue;
    const dx = c.x - player.x, dy = c.y - player.y;
    sprites.push({ kind: 'chest', obj: c, dx, dy, dist: Math.hypot(dx, dy) });
  }
  sprites.sort((a, b) => b.dist - a.dist);

  for (const s of sprites) {
    let angle = Math.atan2(s.dy, s.dx) - player.dir;
    while (angle > Math.PI) angle -= Math.PI * 2;
    while (angle < -Math.PI) angle += Math.PI * 2;

    if (Math.abs(angle) < FOV * 0.6 && s.dist > 0.3) {
      const screenX = (0.5 + angle / FOV) * W;
      const scale = s.kind === 'chest' ? 0.45 : (s.obj.isBoss ? 0.95 : 0.7);
      const size = Math.min(H, (H / s.dist) * scale);
      const col = Math.floor(screenX);
      if (col >= 0 && col < W && s.dist < zBuffer[col]) {
        const img = s.kind === 'chest' ? chestImg : enemySprites[s.obj.type % enemySprites.length];
        if (img.complete && img.naturalWidth > 0) {
          const aspect = img.naturalWidth / img.naturalHeight;
          const eh = Math.max(4, size | 0);
          const ew = Math.max(4, (eh * aspect) | 0);
          const ex = (screenX - ew / 2) | 0;
          const ey = (s.kind === 'chest' ? (H / 2 + size * 0.15) : (H / 2 - eh / 2)) | 0;

          ctx.save();
          ctx.filter = 'brightness(0)';
          ctx.drawImage(img, ex - 1, ey, ew, eh);
          ctx.drawImage(img, ex + 1, ey, ew, eh);
          ctx.drawImage(img, ex, ey - 1, ew, eh);
          ctx.drawImage(img, ex, ey + 1, ew, eh);
          ctx.restore();

          if (s.kind === 'enemy' && s.obj.hitFlash > 0) {
            ctx.save();
            ctx.globalCompositeOperation = 'difference';
            ctx.drawImage(img, ex, ey, ew, eh);
            ctx.restore();
          } else {
            ctx.drawImage(img, ex, ey, ew, eh);
          }
        }
      }
    }
  }

  // Crosshair (+) with negative/invert filter
  ctx.save();
  ctx.globalCompositeOperation = 'difference';
  ctx.fillStyle = '#fff';
  ctx.fillRect(W / 2 - 2, H / 2, 5, 1);
  ctx.fillRect(W / 2, H / 2 - 2, 1, 2);
  ctx.fillRect(W / 2, H / 2 + 1, 1, 2);
  ctx.restore();

  // Weapon (dips down while reloading) with 1px black outline
  const gunOffsetY = player.reloadTimer > 0 ? 5 : 0;
  ctx.fillStyle = '#000';
  ctx.fillRect(W / 2 - 5, H - 19 + gunOffsetY, 10, 11);
  ctx.fillStyle = '#fff';
  ctx.fillRect(W / 2 - 4, H - 18 + gunOffsetY, 8, 9);
  if (shootFlash > 0) {
    ctx.fillStyle = '#000';
    ctx.fillRect(W / 2 - 3, H - 23, 6, 5);
    ctx.fillStyle = '#fff';
    ctx.fillRect(W / 2 - 2, H - 22, 4, 4);
  }

  // Minimap (1-bit nearest-neighbor)
  if (showMap) {
    const ms = 2;
    const ox = 2, oy = 2;
    for (let y = 0; y < MAP_H; y++) {
      for (let x = 0; x < MAP_W; x++) {
        ctx.fillStyle = MAP[y][x] > 0 ? '#fff' : '#000';
        ctx.fillRect(ox + x * ms, oy + y * ms, ms, ms);
      }
    }
    ctx.fillStyle = '#fff';
    for (const e of enemies) {
      if (!e.alive) continue;
      ctx.fillRect((ox + e.x * ms) | 0, (oy + e.y * ms) | 0, 1, 1);
    }
    if (Math.floor(performance.now() / 250) % 2 === 0) {
      for (const c of chests) {
        if (c.opened) continue;
        ctx.fillRect((ox + c.x * ms) | 0, (oy + c.y * ms) | 0, 1, 1);
      }
    }
    ctx.fillRect((ox + player.x * ms - 1) | 0, (oy + player.y * ms - 1) | 0, 2, 2);
  }

  // Damage border flash
  if (damageFlash > 0) {
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 2;
    ctx.strokeRect(1, 1, W - 2, H - 11);
  }

  // Banner (Floor / Loot)
  if (bannerTimer > 0) {
    const bw = bannerText.length * 4 + 6;
    const bx = ((W - bw) / 2) | 0;
    ctx.fillStyle = '#000';
    ctx.fillRect(bx, 3, bw, 9);
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 1;
    ctx.strokeRect(bx + 0.5, 3.5, bw - 1, 8);
    drawPixelText(bannerText, bx + 3, 5, '#fff');
  }

  ctx.restore(); // End screen shake

  // 1px EXP progress bar above HUD
  ctx.fillStyle = '#000';
  ctx.fillRect(0, H - 10, W, 1);
  const expW = Math.min(W, Math.floor((player.exp / player.expToNext) * W));
  ctx.fillStyle = '#fff';
  ctx.fillRect(0, H - 10, expW, 1);

  // HUD (HP, Floor, Ammo/Reload)
  ctx.fillStyle = '#000';
  ctx.fillRect(0, H - 9, W, 9);
  const ammoText = player.reloadTimer > 0 ? 'RLD' : `${player.mag}/${player.maxMag}`;
  drawPixelText(`HP:${player.hp} F:${floor} A:${ammoText}`, 3, H - 7, '#fff');
}

function drawRadialLock(cx, cy, r, progress) {
  if (progress <= 0) return;
  ctx.fillStyle = '#fff';
  const steps = Math.max(16, r * 8);
  const maxStep = Math.floor(steps * progress);
  for (let i = 0; i <= maxStep; i++) {
    const a = -Math.PI / 2 + (i / steps) * Math.PI * 2;
    const px = Math.round(cx + Math.cos(a) * r);
    const py = Math.round(cy + Math.sin(a) * r);
    ctx.fillRect(px, py, 1, 1);
  }
}

function renderMenu() {
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, W, H);

  drawPixelText('OLED-DOOM', 46, 6, '#fff');
  drawPixelText(`COINS:${meta.coins}`, 44, 15, '#fff');

  const opts = ['PLAY', 'SHOP'];
  for (let i = 0; i < 2; i++) {
    const y = 28 + i * 13;
    const sel = i === menuIndex;
    ctx.fillStyle = sel ? '#fff' : '#000';
    ctx.fillRect(40, y, 48, 10);
    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 1;
    ctx.strokeRect(40.5, y + 0.5, 47, 9);
    drawPixelText(opts[i], 56, y + 2, sel ? '#000' : '#fff');
  }
  drawPixelText('Y:SEL  SW:OK', 38, 57, '#fff');
}

function renderShop() {
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, W, H);

  drawPixelText(`SHOP  C:${meta.coins}`, 4, 3, '#fff');

  for (let i = 0; i < SHOP_ITEMS.length; i++) {
    const item = SHOP_ITEMS[i];
    const lvl = meta[item.key];
    const cost = item.baseCost * (lvl + 1);
    const y = 12 + i * 9;
    const sel = i === shopIndex;

    if (sel) {
      ctx.fillStyle = '#fff';
      ctx.fillRect(2, y, 124, 8);
    }
    const fg = sel ? '#000' : '#fff';
    drawPixelText(`${item.label} L${lvl}`, 4, y + 1, fg);
    drawPixelText(`${cost}C`, 96, y + 1, fg);
  }

  const backY = 12 + SHOP_ITEMS.length * 9 + 2;
  const backSel = shopIndex === SHOP_ITEMS.length;
  if (backSel) {
    ctx.fillStyle = '#fff';
    ctx.fillRect(42, backY, 44, 8);
  }
  drawPixelText('BACK', 56, backY + 1, backSel ? '#000' : '#fff');
}

function renderLevelUp() {
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, W, H);
  drawPixelText(`LVL ${player.level} - PICK 1`, 32, 3, '#fff');

  const cardW = 38;
  const cardH = 38;
  const gap = 4;
  const startX = 3;
  const y = 12;

  for (let i = 0; i < 3; i++) {
    const x = startX + i * (cardW + gap);
    const card = levelUpCards[i];
    const sel = i === selectedCard;

    ctx.fillStyle = sel ? '#fff' : '#000';
    ctx.fillRect(x, y, cardW, cardH);

    ctx.strokeStyle = '#fff';
    ctx.lineWidth = 1;
    ctx.strokeRect(x + 0.5, y + 0.5, cardW - 1, cardH - 1);

    const fg = sel ? '#000' : '#fff';
    drawPixelText(card.l1, x + ((cardW - card.l1.length * 4) / 2) | 0, y + 10, fg);
    drawPixelText(card.l2, x + ((cardW - card.l2.length * 4) / 2) | 0, y + 22, fg);
  }

  if (lockTimer > 0) {
    drawRadialLock(64, 57, 5, lockTimer / 2.0);
  } else {
    drawPixelText('X:MOVE  SW:OK', 36, 56, '#fff');
  }
}

function renderGameOver() {
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, W, H);

  drawPixelText('GAME OVER', 46, 6, '#fff');
  drawPixelText(`F:${floor} S:${score} +${score}C`, 20, 16, '#fff');

  if (lockTimer > 0) {
    drawPixelText('WAIT...', 50, 32, '#fff');
    drawRadialLock(64, 48, 8, lockTimer / 2.0);
  } else {
    const opts = ['PLAY', 'MENU'];
    for (let i = 0; i < 2; i++) {
      const y = 28 + i * 13;
      const sel = i === gameOverIndex;
      ctx.fillStyle = sel ? '#fff' : '#000';
      ctx.fillRect(40, y, 48, 10);
      ctx.strokeStyle = '#fff';
      ctx.lineWidth = 1;
      ctx.strokeRect(40.5, y + 0.5, 47, 9);
      drawPixelText(opts[i], 56, y + 2, sel ? '#000' : '#fff');
    }
    drawPixelText('Y:SEL  SW:OK', 38, 57, '#fff');
  }
}

// --- 1-BIT 3x5 PIXEL FONT ---
const FONT_3X5 = {
  '0': ['111','101','101','101','111'], '1': ['010','110','010','010','111'],
  '2': ['111','001','111','100','111'], '3': ['111','001','111','001','111'],
  '4': ['101','101','111','001','001'], '5': ['111','100','111','001','111'],
  '6': ['111','100','111','101','111'], '7': ['111','001','001','001','001'],
  '8': ['111','101','111','101','111'], '9': ['111','101','111','001','111'],
  'A': ['010','101','111','101','101'], 'B': ['110','101','110','101','110'],
  'C': ['111','100','100','100','111'], 'D': ['110','101','101','101','110'],
  'E': ['111','100','110','100','111'], 'F': ['111','100','110','100','100'],
  'G': ['111','100','101','101','111'], 'H': ['101','101','111','101','101'],
  'I': ['111','010','010','010','111'], 'J': ['001','001','001','101','111'],
  'K': ['101','101','110','101','101'], 'L': ['100','100','100','100','111'],
  'M': ['101','111','101','101','101'], 'N': ['111','101','101','101','101'],
  'O': ['111','101','101','101','111'], 'P': ['111','101','111','100','100'],
  'Q': ['111','101','101','111','001'], 'R': ['111','101','110','101','101'],
  'S': ['111','100','111','001','111'], 'T': ['111','010','010','010','010'],
  'U': ['101','101','101','101','111'], 'V': ['101','101','101','101','010'],
  'W': ['101','101','101','111','101'], 'X': ['101','101','010','101','101'],
  'Y': ['101','101','010','010','010'], 'Z': ['111','001','010','100','111'],
  ':': ['000','010','000','010','000'], '/': ['001','001','010','100','100'],
  '+': ['000','010','111','010','000'], '-': ['000','000','111','000','000'],
  '!': ['010','010','010','000','010'], ' ': ['000','000','000','000','000']
};

function drawPixelText(text, x, y, color = '#fff') {
  ctx.fillStyle = color;
  let cx = x | 0;
  const cy = y | 0;
  for (const ch of text) {
    const glyph = FONT_3X5[ch] || FONT_3X5[' '];
    for (let r = 0; r < 5; r++) {
      for (let c = 0; c < 3; c++) {
        if (glyph[r][c] === '1') ctx.fillRect(cx + c, cy + r, 1, 1);
      }
    }
    cx += 4;
  }
}

// --- MAIN LOOP ---
let lastTime = performance.now();

function loop(now) {
  const dt = Math.min(0.05, (now - lastTime) / 1000);
  lastTime = now;

  update(dt);
  if (gameState === 'MENU') renderMenu();
  else if (gameState === 'SHOP') renderShop();
  else if (gameState === 'PLAYING') renderWorld();
  else if (gameState === 'LEVEL_UP') renderLevelUp();
  else renderGameOver();

  requestAnimationFrame(loop);
}

requestAnimationFrame(loop);
