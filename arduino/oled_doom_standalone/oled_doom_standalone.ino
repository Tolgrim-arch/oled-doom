/*
 * OLED-DOOM (1-Bit Roguelite) - Firmware Autónomo para Arduino Mega 2560
 *
 * Corre 100% autónomo en el Arduino Mega (sin PC) con alimentación por portapilas 6×AA o USB.
 * No requiere librerías externas (usa TWI por hardware, EEPROM, avr/pgmspace, math, string, stdio).
 *
 * Conexiones (Arduino Mega 2560):
 *  - OLED 0.96" 128x64 (4 pines I2C):
 *      VCC -> 5V (o 3.3V si tu módulo dice solo 3.3V)
 *      GND -> GND
 *      SDA -> D20 (SDA)
 *      SCL -> D21 (SCL)
 *  - Joystick KY-023:
 *      +5V -> 5V
 *      GND -> GND
 *      VRx -> A0
 *      VRy -> A1
 *      SW  -> D10 (INPUT_PULLUP; presionado = LOW)
 *  - Buzzer Pasivo:
 *      +   -> D8 (opcional: resistencia 100 Ohm en serie)
 *      -   -> GND
 *  - Alimentación externa:
 *      Portapilas 6xAA (9V) -> Jack DC negro del Mega (o VIN + GND)
 */

#include <EEPROM.h>
#include <avr/pgmspace.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

// ============================================================================
// CONFIGURACIÓN DEL USUARIO
// ============================================================================
#define PIN_VRX       A0
#define PIN_VRY       A1
#define PIN_SW        10
#define PIN_BUZZER    8

// Dirección I2C de la OLED (normalmente 0x3C; si falla, prueba automáticamente 0x3D)
#define OLED_I2C_ADDR 0x3C

// Velocidad del bus I2C (400 kHz estándar rápido; en cables cortos puedes probar 800000UL para más FPS)
#define OLED_I2C_CLOCK 400000UL

// Cambia a 1 si tu OLED 0.96"/1.3" de 4 pines usa controlador SH1106 (desplazada 2 px a la izquierda)
#define OLED_SH1106   0

// Cambia entre 1 y 0 si la pantalla se ve girada 180° (de cabeza)
#define OLED_ROTATE_180 1

// Zona muerta del joystick KY-023 (0..512)
#define JOY_DEADZONE  90

// Cambia entre 0 y 1 si algún eje del joystick quedó invertido (o intercambiado 90°)
#define JOY_INVERT_X  1
#define JOY_INVERT_Y  0
#define JOY_SWAP_XY   1

// ============================================================================
// CONSTANTES DE PANTALLA Y FRAMEBUFFER 128x64 (1-BIT)
// ============================================================================
#define SCREEN_W 128
#define SCREEN_H 64
#define OLED_PAGES 8

static uint8_t fb[SCREEN_W * OLED_PAGES]; // 1024 bytes (page-major, igual que SSD1306)
static uint8_t prevFb[SCREEN_W * OLED_PAGES];
static bool oledForceFull = true;
static uint8_t oledAddr = OLED_I2C_ADDR;
static int8_t drawOffX = 0;
static int8_t drawOffY = 0;

static const uint8_t BIT_LUT[8]  = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};
static const uint8_t TOP_MASK[8] = {0xFF, 0xFE, 0xFC, 0xF8, 0xF0, 0xE0, 0xC0, 0x80};
static const uint8_t BOT_MASK[8] = {0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F, 0x7F, 0xFF};

// ============================================================================
// TABLA DE INICIALIZACIÓN OLED (Page Addressing Mode para SSD1306 / SH1106)
// ============================================================================
static const uint8_t OLED_INIT_CMDS[] PROGMEM = {
  0xAE,       // Display OFF
  0xD5, 0x80, // Display clock divide ratio / oscillator freq
  0xA8, 0x3F, // Multiplex ratio (1/64)
  0xD3, 0x00, // Display offset = 0
  0x40,       // Display start line = 0
  0x8D, 0x14, // Charge pump ON
  0x20, 0x02, // Page Addressing Mode (uniforme para envíos parciales por página)
  (OLED_ROTATE_180 ? 0xA0 : 0xA1),   // Segment re-map (0xA0 = rotado 180°, 0xA1 = normal)
  (OLED_ROTATE_180 ? 0xC0 : 0xC8),   // COM output scan direction (0xC0 = rotado 180°, 0xC8 = normal)
  0xDA, 0x12, // COM pins hardware config
  0x81, 0xCF, // Contrast
  0xD9, 0xF1, // Pre-charge period
  0xDB, 0x40, // VCOMH deselect level
  0xA4,       // Entire display ON (resume RAM)
  0xA6,       // Normal display (not inverted)
  0xAF        // Display ON
};

// ============================================================================
// TABLA RECÍPROCA EN PROGMEM PARA DDA SIN DIVISIONES: INV_Q8[k] = min(30000, 65536 / k)
// ============================================================================
static const uint16_t INV_Q8[305] PROGMEM = {
  30000, 30000, 30000, 21845, 16384, 13107, 10922,  9362,  8192,  7281,  6553,  5957,
   5461,  5041,  4681,  4369,  4096,  3855,  3640,  3449,  3276,  3120,  2978,  2849,
   2730,  2621,  2520,  2427,  2340,  2259,  2184,  2114,  2048,  1985,  1927,  1872,
   1820,  1771,  1724,  1680,  1638,  1598,  1560,  1524,  1489,  1456,  1424,  1394,
   1365,  1337,  1310,  1285,  1260,  1236,  1213,  1191,  1170,  1149,  1129,  1110,
   1092,  1074,  1057,  1040,  1024,  1008,   992,   978,   963,   949,   936,   923,
    910,   897,   885,   873,   862,   851,   840,   829,   819,   809,   799,   789,
    780,   771,   762,   753,   744,   736,   728,   720,   712,   704,   697,   689,
    682,   675,   668,   661,   655,   648,   642,   636,   630,   624,   618,   612,
    606,   601,   595,   590,   585,   579,   574,   569,   564,   560,   555,   550,
    546,   541,   537,   532,   528,   524,   520,   516,   512,   508,   504,   500,
    496,   492,   489,   485,   481,   478,   474,   471,   468,   464,   461,   458,
    455,   451,   448,   445,   442,   439,   436,   434,   431,   428,   425,   422,
    420,   417,   414,   412,   409,   407,   404,   402,   399,   397,   394,   392,
    390,   387,   385,   383,   381,   378,   376,   374,   372,   370,   368,   366,
    364,   362,   360,   358,   356,   354,   352,   350,   348,   346,   344,   343,
    341,   339,   337,   336,   334,   332,   330,   329,   327,   326,   324,   322,
    321,   319,   318,   316,   315,   313,   312,   310,   309,   307,   306,   304,
    303,   302,   300,   299,   297,   296,   295,   293,   292,   291,   289,   288,
    287,   286,   284,   283,   282,   281,   280,   278,   277,   276,   275,   274,
    273,   271,   270,   269,   268,   267,   266,   265,   264,   263,   262,   261,
    260,   259,   258,   257,   256,   255,   254,   253,   252,   251,   250,   249,
    248,   247,   246,   245,   244,   243,   242,   241,   240,   240,   239,   238,
    237,   236,   235,   234,   234,   233,   232,   231,   230,   229,   229,   228,
    227,   226,   225,   225,   224,   223,   222,   222,   221,   220,   219,   219,
    218,   217,   217,   216,   215
};

// ============================================================================
// FUENTE 3x5 EN PROGMEM (43 glifos)
// Cada fila de 3 bits está en los 3 bits menos significativos (bit2=izq, bit0=der)
// ============================================================================
struct Glyph3x5 {
  char ch;
  uint8_t rows[5];
};

static const Glyph3x5 FONT_3X5[] PROGMEM = {
  {'0', {0b111, 0b101, 0b101, 0b101, 0b111}},
  {'1', {0b010, 0b110, 0b010, 0b010, 0b111}},
  {'2', {0b111, 0b001, 0b111, 0b100, 0b111}},
  {'3', {0b111, 0b001, 0b111, 0b001, 0b111}},
  {'4', {0b101, 0b101, 0b111, 0b001, 0b001}},
  {'5', {0b111, 0b100, 0b111, 0b001, 0b111}},
  {'6', {0b111, 0b100, 0b111, 0b101, 0b111}},
  {'7', {0b111, 0b001, 0b001, 0b001, 0b001}},
  {'8', {0b111, 0b101, 0b111, 0b101, 0b111}},
  {'9', {0b111, 0b101, 0b111, 0b001, 0b111}},
  {'A', {0b010, 0b101, 0b111, 0b101, 0b101}},
  {'B', {0b110, 0b101, 0b110, 0b101, 0b110}},
  {'C', {0b111, 0b100, 0b100, 0b100, 0b111}},
  {'D', {0b110, 0b101, 0b101, 0b101, 0b110}},
  {'E', {0b111, 0b100, 0b110, 0b100, 0b111}},
  {'F', {0b111, 0b100, 0b110, 0b100, 0b100}},
  {'G', {0b111, 0b100, 0b101, 0b101, 0b111}},
  {'H', {0b101, 0b101, 0b111, 0b101, 0b101}},
  {'I', {0b111, 0b010, 0b010, 0b010, 0b111}},
  {'J', {0b001, 0b001, 0b001, 0b101, 0b111}},
  {'K', {0b101, 0b101, 0b110, 0b101, 0b101}},
  {'L', {0b100, 0b100, 0b100, 0b100, 0b111}},
  {'M', {0b101, 0b111, 0b101, 0b101, 0b101}},
  {'N', {0b111, 0b101, 0b101, 0b101, 0b101}},
  {'O', {0b111, 0b101, 0b101, 0b101, 0b111}},
  {'P', {0b111, 0b101, 0b111, 0b100, 0b100}},
  {'Q', {0b111, 0b101, 0b101, 0b111, 0b001}},
  {'R', {0b111, 0b101, 0b110, 0b101, 0b101}},
  {'S', {0b111, 0b100, 0b111, 0b001, 0b111}},
  {'T', {0b111, 0b010, 0b010, 0b010, 0b010}},
  {'U', {0b101, 0b101, 0b101, 0b101, 0b111}},
  {'V', {0b101, 0b101, 0b101, 0b101, 0b010}},
  {'W', {0b101, 0b101, 0b101, 0b111, 0b101}},
  {'X', {0b101, 0b101, 0b010, 0b101, 0b101}},
  {'Y', {0b101, 0b101, 0b010, 0b010, 0b010}},
  {'Z', {0b111, 0b001, 0b010, 0b100, 0b111}},
  {':', {0b000, 0b010, 0b000, 0b010, 0b000}},
  {'/', {0b001, 0b001, 0b010, 0b100, 0b100}},
  {'+', {0b000, 0b010, 0b111, 0b010, 0b000}},
  {'-', {0b000, 0b000, 0b111, 0b000, 0b000}},
  {'!', {0b010, 0b010, 0b010, 0b000, 0b010}},
  {'.', {0b000, 0b000, 0b000, 0b000, 0b010}},
  {' ', {0b000, 0b000, 0b000, 0b000, 0b000}}
};

// ============================================================================
// SPRITES 1-BIT EN PROGMEM (derivados de game/*_spec.json)
// Convención: el bit (width - 1 - x) corresponde a la columna x (0 = izquierda)
// ============================================================================
static const uint16_t SPR_IMP_MASK[16] PROGMEM = {
  0x0801, 0x0C03, 0x0666, 0x03FC, 0x07FE, 0x07FE, 0x07FE, 0x03FC,
  0x03FC, 0x01F8, 0x07FE, 0x0DFB, 0x09F9, 0x0198, 0x030C, 0x0606
};
static const uint16_t SPR_IMP_BITS[16] PROGMEM = {
  0x0801, 0x0C03, 0x0666, 0x03FC, 0x06F6, 0x04F2, 0x07FE, 0x030C,
  0x02AC, 0x01F8, 0x07FE, 0x0DFB, 0x09F9, 0x0198, 0x030C, 0x0606
};

static const uint16_t SPR_CACO_MASK[14] PROGMEM = {
  0x08C4, 0x19E6, 0x0FFC, 0x1FFE, 0x3FFF, 0x3FFF, 0x3FFF, 0x3FFF,
  0x3FFF, 0x1FFE, 0x1FFE, 0x0FFC, 0x07F8, 0x0330
};
static const uint16_t SPR_CACO_BITS[14] PROGMEM = {
  0x08C4, 0x19E6, 0x0FFC, 0x1FFE, 0x3E1F, 0x3DEF, 0x3D2F, 0x3DEF,
  0x3E1F, 0x1FFE, 0x1AD6, 0x0C0C, 0x07F8, 0x0330
};

static const uint16_t SPR_SKULL_MASK[14] PROGMEM = {
  0x0090, 0x02F4, 0x06F6, 0x07FE, 0x03FC, 0x07FE, 0x07FE, 0x07FE,
  0x07FE, 0x03FC, 0x03FC, 0x01F8, 0x0168, 0x0090
};
static const uint16_t SPR_SKULL_BITS[14] PROGMEM = {
  0x0090, 0x02F4, 0x06F6, 0x07FE, 0x03FC, 0x07FE, 0x0666, 0x0666,
  0x079E, 0x03FC, 0x02AC, 0x01F8, 0x0168, 0x0090
};

static const uint16_t SPR_CHEST_MASK[7] PROGMEM = {
  0x07FE, 0x0FFF, 0x0FFF, 0x0FFF, 0x0FFF, 0x0FFF, 0x07FE
};
static const uint16_t SPR_CHEST_BITS[7] PROGMEM = {
  0x07FE, 0x0801, 0x0861, 0x0FFF, 0x0861, 0x0801, 0x07FE
};

struct SpriteDef {
  uint8_t width;
  uint8_t height;
  const uint16_t* mask;
  const uint16_t* bits;
};

static const SpriteDef SPRITES[4] PROGMEM = {
  {12, 16, SPR_IMP_MASK,   SPR_IMP_BITS},
  {14, 14, SPR_CACO_MASK,  SPR_CACO_BITS},
  {12, 14, SPR_SKULL_MASK, SPR_SKULL_BITS},
  {12,  7, SPR_CHEST_MASK, SPR_CHEST_BITS}
};

// ============================================================================
// MOTOR DE AUDIO PIEZO NO BLOQUEANTE (idéntico a doom_controller.ino)
// ============================================================================
struct Note {
  uint16_t freq; // 0 = silencio
  uint16_t dur;  // milisegundos
};

const Note SEQ_MENU[] PROGMEM = {
  {82, 110}, {0, 20}, {82, 110}, {0, 20}, {165, 110}, {0, 20},
  {82, 110}, {0, 20}, {82, 110}, {0, 20}, {147, 110}, {0, 20},
  {82, 110}, {0, 20}, {82, 110}, {0, 20}, {131, 110}, {0, 20},
  {82, 110}, {0, 20}, {82, 110}, {0, 20}, {117, 110}, {0, 20},
  {82, 110}, {0, 20}, {82, 110}, {0, 20}, {123, 100}, {131, 140}, {0, 80}
};

const Note SEQ_SHOOT[] PROGMEM   = { {320, 35}, {190, 40}, {95, 50} };
const Note SEQ_SHOTGUN[] PROGMEM = { {190, 45}, {125, 55}, {75, 70} };
const Note SEQ_SMG[] PROGMEM     = { {360, 25}, {150, 30} };
const Note SEQ_RAIL[] PROGMEM    = { {980, 45}, {520, 50}, {220, 65}, {110, 60} };
const Note SEQ_PLASMA[] PROGMEM  = { {720, 35}, {440, 40}, {260, 45} };
const Note SEQ_HELL[] PROGMEM    = { {165, 50}, {110, 55}, {65, 80} };
const Note SEQ_RELOAD[] PROGMEM  = { {280, 35}, {0, 25}, {460, 45} };
const Note SEQ_HIT[] PROGMEM     = { {520, 30}, {780, 40} };
const Note SEQ_DMG[] PROGMEM     = { {150, 55}, {95, 65}, {55, 85} };
const Note SEQ_SHIELD[] PROGMEM  = { {660, 45}, {880, 45}, {392, 65} };
const Note SEQ_CHEST[] PROGMEM   = { {523, 60}, {659, 60}, {784, 70}, {1047, 120} };
const Note SEQ_LVLUP[] PROGMEM   = { {440, 65}, {554, 65}, {659, 70}, {880, 85}, {1109, 140} };
const Note SEQ_MOVE[] PROGMEM    = { {420, 25} };
const Note SEQ_SELECT[] PROGMEM  = { {523, 40}, {784, 70} };
const Note SEQ_DENY[] PROGMEM    = { {180, 55}, {130, 80} };
const Note SEQ_WALL[] PROGMEM    = { {95, 35}, {60, 35} };
const Note SEQ_FLOOR[] PROGMEM   = { {330, 60}, {440, 60}, {659, 110} };
const Note SEQ_OVER[] PROGMEM    = { {392, 130}, {349, 130}, {311, 140}, {262, 260} };

#define ARR_LEN(a) (sizeof(a) / sizeof((a)[0]))

enum SoundId : uint8_t {
  SND_MENU_ON = 0,
  SND_MENU_OFF,
  SND_STOP,
  SND_SHOOT,
  SND_SHOTGUN,
  SND_SMG,
  SND_RAIL,
  SND_PLASMA,
  SND_HELL,
  SND_RELOAD,
  SND_HIT,
  SND_DMG,
  SND_SHIELD,
  SND_CHEST,
  SND_LVLUP,
  SND_MOVE,
  SND_SELECT,
  SND_DENY,
  SND_WALL,
  SND_FLOOR,
  SND_OVER
};

static const Note* activeSeq = nullptr;
static uint8_t activeLen = 0;
static uint8_t activeIdx = 0;
static unsigned long noteStartMs = 0;
static uint16_t noteDurMs = 0;
static bool activeIsLoop = false;
static bool menuMusicActive = false;

// ============================================================================
// META-PROGRESIÓN PERSISTENTE EN EEPROM
// ============================================================================
#define SAVE_MAGIC   0x4F44U // "OD"
#define SAVE_VERSION 1

struct SaveMeta {
  uint16_t magic;
  uint8_t  version;
  uint32_t coins;
  uint8_t  hpLvl;
  uint8_t  dmgLvl;
  uint8_t  spdLvl;
  uint8_t  magLvl;
  uint8_t  soundOn;
  uint8_t  checksum;
};

static SaveMeta meta;

// ============================================================================
// DEFINICIONES DEL JUEGO (ARMAS, ARQUETIPOS, TIENDA, ESTADO)
// ============================================================================
#define MAP_W 14
#define MAP_H 12
#define MAX_FLOORS 50
#define MAX_EXTRA_SHOTS 5
#define PLAYER_RADIUS 0.24f
#define FOV_RAD 1.04719755f      // PI / 3
#define HALF_FOV_RAD 0.52359878f // PI / 6
#define CAMERA_PLANE_LEN 0.57735027f // tan(FOV / 2) = tan(30 deg)
#define MAX_ENEMIES 16
#define MAX_CHESTS  2

enum WeaponId : uint8_t {
  WPN_PISTOL = 0,
  WPN_SHOTGUN,
  WPN_SMG,
  WPN_RAILGUN,
  WPN_PLASMA,
  WPN_HELLGUN
};

struct WeaponDef {
  const char* name;
  float dmgMult;
  float fireRate;
  uint8_t mag;
  float spread;
  uint8_t pellets;
  SoundId sfx;
  float shakeDur;
  uint8_t shakeMag;
};

static const WeaponDef WEAPONS[6] = {
  {"PISTOL",  1.0f, 0.28f,  8, 0.16f, 1, SND_SHOOT,   0.00f, 0},
  {"SHOTGUN", 0.8f, 0.55f,  4, 0.30f, 3, SND_SHOTGUN, 0.10f, 2},
  {"SMG",     0.6f, 0.12f, 20, 0.18f, 1, SND_SMG,     0.00f, 0},
  {"RAILGUN", 2.5f, 0.70f,  3, 0.10f, 1, SND_RAIL,    0.12f, 2},
  {"PLASMA",  1.4f, 0.20f, 12, 0.16f, 2, SND_PLASMA,  0.06f, 1},
  {"HELLGUN", 1.8f, 0.42f,  6, 0.24f, 3, SND_HELL,    0.14f, 2}
};

struct ArchetypeDef {
  float speed;
  int16_t hp;
  int16_t dmg;
  uint16_t exp;
};

static const ArchetypeDef ARCHETYPES[3] = {
  {1.10f, 2, 10, 25}, // 0 = Imp
  {0.75f, 4, 18, 45}, // 1 = Cacodemon
  {1.75f, 1,  8, 20}  // 2 = Lost Soul
};

struct ShopItemDef {
  const char* label;
  uint16_t baseCost;
};

static const ShopItemDef SHOP_ITEMS[4] = {
  {"HP+20",  100},
  {"DMG+1",  250},
  {"SPD+10", 150},
  {"MAG+2",  150}
};

struct UpgradeCardDef {
  const char* l1;
  const char* l2;
};

static const UpgradeCardDef UPGRADE_CARDS[6] = {
  {"DMG",  "+1"},
  {"HP",   "+30"},
  {"SPD",  "+15"},
  {"MAG",  "+4"},
  {"FIRE", "+20"},
  {"SHOT", "+1"}
};

enum GameState : uint8_t {
  STATE_MENU = 0,
  STATE_SHOP,
  STATE_PLAYING,
  STATE_LEVEL_UP,
  STATE_GAME_OVER
};

struct Player {
  float x, y, dir;
  float speed, rotSpeed;
  int16_t hp, maxHp;
  float invuln;
  int16_t shield;
  uint8_t hitShield;
  WeaponId weapon;
  uint8_t extraShots;
  int16_t damage;
  float fireRate;
  uint8_t mag, maxMag;
  float reloadTimer, reloadTime;
  uint16_t level;
  uint32_t exp, expToNext;
};

struct Enemy {
  float x, y;
  uint8_t type;
  bool isBoss;
  int16_t hp, maxHp;
  bool alive;
  float hitFlash;
};

struct Chest {
  float x, y;
  bool opened;
};

#define RAY_COUNT 64

struct RenderSprite {
  uint8_t kind; // 0 = enemy, 1 = chest
  uint8_t idx;
  float forward, side;
};

static uint8_t mapGrid[MAP_H][MAP_W];
static uint16_t zBuffer[RAY_COUNT]; // Q8.8: 256 = 1.0 tile (1 ray cada 2 px)
static GameState gameState = STATE_MENU;
static uint8_t floorNum = 1;
static uint32_t score = 0;
static const bool showMap = true;
static float shootFlash = 0.0f;
static float shootCooldown = 0.0f;
static float damageFlash = 0.0f;
static float shakeTimer = 0.0f;
static uint8_t shakeMag = 0;
static char bannerText[24] = "";
static float bannerTimer = 0.0f;
static float wallBumpCooldown = 0.0f;

static Player player;
static Enemy enemies[MAX_ENEMIES];
static uint8_t enemyCount = 0;
static Chest chests[MAX_CHESTS];
static uint8_t chestCount = 0;
static uint8_t levelUpCards[3];
static uint8_t selectedCard = 1;
static uint8_t menuIndex = 0;
static uint8_t shopIndex = 0;
static uint8_t gameOverIndex = 0;
static float lockTimer = 0.0f;
static float menuMoveCooldown = 0.0f;
static bool prevActionDown = false;

static int16_t joyCenterX = 512;
static int16_t joyCenterY = 512;
static unsigned long lastFrameMs = 0;

// ============================================================================
// IMPLEMENTACIÓN DE AUDIO PIEZO
// ============================================================================
void startSequence(const Note* seq, uint8_t len, bool loopSeq) {
  if (!meta.soundOn) {
    noTone(PIN_BUZZER);
    return;
  }
  activeSeq = seq;
  activeLen = len;
  activeIdx = 0;
  activeIsLoop = loopSeq;
  noteDurMs = 0;
  noteStartMs = millis();

  if (len > 0) {
    uint16_t freq = pgm_read_word(&seq[0].freq);
    noteDurMs = pgm_read_word(&seq[0].dur);
    if (freq > 0) tone(PIN_BUZZER, freq);
    else noTone(PIN_BUZZER);
  } else {
    noTone(PIN_BUZZER);
  }
}

void stopBuzzer() {
  activeSeq = nullptr;
  activeLen = 0;
  activeIdx = 0;
  activeIsLoop = false;
  noTone(PIN_BUZZER);
}

void updateBuzzer() {
  if (!meta.soundOn) {
    if (activeSeq != nullptr) stopBuzzer();
    return;
  }
  if (!activeSeq || activeLen == 0) return;

  unsigned long now = millis();
  if (now - noteStartMs < noteDurMs) return;

  activeIdx++;
  if (activeIdx >= activeLen) {
    if (activeIsLoop) {
      activeIdx = 0;
    } else if (menuMusicActive) {
      startSequence(SEQ_MENU, ARR_LEN(SEQ_MENU), true);
      return;
    } else {
      stopBuzzer();
      return;
    }
  }

  noteStartMs = now;
  uint16_t freq = pgm_read_word(&activeSeq[activeIdx].freq);
  noteDurMs = pgm_read_word(&activeSeq[activeIdx].dur);
  if (freq > 0) tone(PIN_BUZZER, freq);
  else noTone(PIN_BUZZER);
}

void playSound(SoundId id) {
  if (id == SND_STOP) {
    menuMusicActive = false;
    stopBuzzer();
    return;
  }
  if (id == SND_MENU_OFF) {
    menuMusicActive = false;
    if (activeIsLoop) stopBuzzer();
    return;
  }
  if (!meta.soundOn) return;

  switch (id) {
    case SND_MENU_ON:
      menuMusicActive = true;
      startSequence(SEQ_MENU, ARR_LEN(SEQ_MENU), true);
      break;
    case SND_SHOOT:   startSequence(SEQ_SHOOT,   ARR_LEN(SEQ_SHOOT),   false); break;
    case SND_SHOTGUN: startSequence(SEQ_SHOTGUN, ARR_LEN(SEQ_SHOTGUN), false); break;
    case SND_SMG:     startSequence(SEQ_SMG,     ARR_LEN(SEQ_SMG),     false); break;
    case SND_RAIL:    startSequence(SEQ_RAIL,    ARR_LEN(SEQ_RAIL),    false); break;
    case SND_PLASMA:  startSequence(SEQ_PLASMA,  ARR_LEN(SEQ_PLASMA),  false); break;
    case SND_HELL:    startSequence(SEQ_HELL,    ARR_LEN(SEQ_HELL),    false); break;
    case SND_RELOAD:  startSequence(SEQ_RELOAD,  ARR_LEN(SEQ_RELOAD),  false); break;
    case SND_HIT:     startSequence(SEQ_HIT,     ARR_LEN(SEQ_HIT),     false); break;
    case SND_DMG:     startSequence(SEQ_DMG,     ARR_LEN(SEQ_DMG),     false); break;
    case SND_SHIELD:  startSequence(SEQ_SHIELD,  ARR_LEN(SEQ_SHIELD),  false); break;
    case SND_CHEST:   startSequence(SEQ_CHEST,   ARR_LEN(SEQ_CHEST),   false); break;
    case SND_LVLUP:   startSequence(SEQ_LVLUP,   ARR_LEN(SEQ_LVLUP),   false); break;
    case SND_MOVE:    startSequence(SEQ_MOVE,    ARR_LEN(SEQ_MOVE),    false); break;
    case SND_SELECT:  startSequence(SEQ_SELECT,  ARR_LEN(SEQ_SELECT),  false); break;
    case SND_DENY:    startSequence(SEQ_DENY,    ARR_LEN(SEQ_DENY),    false); break;
    case SND_WALL:    startSequence(SEQ_WALL,    ARR_LEN(SEQ_WALL),    false); break;
    case SND_FLOOR:   startSequence(SEQ_FLOOR,   ARR_LEN(SEQ_FLOOR),   false); break;
    case SND_OVER:    startSequence(SEQ_OVER,    ARR_LEN(SEQ_OVER),    false); break;
    default: break;
  }
}

// ============================================================================
// DRIVER OLED TWI HARDWARE DIRECTO (SSD1306 / SH1106) Y PRIMITIVAS DE DIBUJO
// ============================================================================
static void twiInit() {
  pinMode(SDA, INPUT_PULLUP);
  pinMode(SCL, INPUT_PULLUP);
  TWSR = 0;
  int32_t br = ((int32_t)(F_CPU / OLED_I2C_CLOCK) - 16L) / 2L;
  if (br < 2L) br = 2L;
  if (br > 255L) br = 255L;
  TWBR = (uint8_t)br;
  TWCR = _BV(TWEN);
}

static bool twiWait() {
  uint16_t guard = 4000;
  while (!(TWCR & _BV(TWINT))) {
    if (--guard == 0) return false;
  }
  return true;
}

static void twiStop() {
  TWCR = _BV(TWINT) | _BV(TWSTO) | _BV(TWEN);
  uint16_t guard = 1000;
  while (TWCR & _BV(TWSTO)) {
    if (--guard == 0) break;
  }
}

static bool twiStart(uint8_t addr7) {
  TWCR = _BV(TWINT) | _BV(TWSTA) | _BV(TWEN);
  if (!twiWait()) return false;
  uint8_t st = TWSR & 0xF8;
  if (st != 0x08 && st != 0x10) {
    twiStop();
    return false;
  }

  TWDR = (uint8_t)(addr7 << 1);
  TWCR = _BV(TWINT) | _BV(TWEN);
  if (!twiWait()) return false;
  st = TWSR & 0xF8;
  if (st != 0x18) {
    twiStop();
    return false;
  }
  return true;
}

static bool twiWrite(uint8_t data) {
  TWDR = data;
  TWCR = _BV(TWINT) | _BV(TWEN);
  if (!twiWait()) return false;
  return ((TWSR & 0xF8) == 0x28);
}

static bool oledProbe(uint8_t addr) {
  bool ok = twiStart(addr);
  if (ok) twiStop();
  return ok;
}

static void oledSendCmd(uint8_t cmd) {
  if (twiStart(oledAddr)) {
    twiWrite(0x00); // Co=0, D/C#=0 (comando)
    twiWrite(cmd);
    twiStop();
  }
}

static void oledSetPageCol(uint8_t page, uint8_t col) {
  uint8_t hwCol = (uint8_t)(col + (OLED_SH1106 ? 2 : 0));
  if (twiStart(oledAddr)) {
    twiWrite(0x00);
    twiWrite((uint8_t)(0xB0 | page));
    twiWrite((uint8_t)(hwCol & 0x0F));
    twiWrite((uint8_t)(0x10 | (hwCol >> 4)));
    twiStop();
  }
}

static void oledInit() {
  twiInit();

  if (!oledProbe(oledAddr)) {
    uint8_t alt = (oledAddr == 0x3C) ? 0x3D : 0x3C;
    if (oledProbe(alt)) oledAddr = alt;
  }

  for (uint8_t i = 0; i < sizeof(OLED_INIT_CMDS); i++) {
    oledSendCmd(pgm_read_byte(&OLED_INIT_CMDS[i]));
  }
  oledForceFull = true;
}

static void oledFlush() {
  if (oledForceFull) {
    oledForceFull = false;
    for (uint8_t page = 0; page < OLED_PAGES; page++) {
      updateBuzzer();
      oledSetPageCol(page, 0);
      uint16_t base = (uint16_t)page * SCREEN_W;
      if (twiStart(oledAddr)) {
        twiWrite(0x40);
        for (uint8_t col = 0; col < SCREEN_W; col++) {
          uint8_t b = fb[base + col];
          prevFb[base + col] = b;
          twiWrite(b);
        }
        twiStop();
      }
    }
    return;
  }

  for (uint8_t page = 0; page < OLED_PAGES; page++) {
    updateBuzzer();
    uint16_t base = (uint16_t)page * SCREEN_W;
    uint8_t col = 0;
    while (col < SCREEN_W) {
      while (col < SCREEN_W && fb[base + col] == prevFb[base + col]) {
        col++;
      }
      if (col >= SCREEN_W) break;

      uint8_t spanStart = col;
      uint8_t spanEnd = col;
      uint8_t cleanRun = 0;
      col++;
      while (col < SCREEN_W) {
        if (fb[base + col] != prevFb[base + col]) {
          spanEnd = col;
          cleanRun = 0;
        } else {
          cleanRun++;
          if (cleanRun >= 10) {
            col++;
            break;
          }
        }
        col++;
      }

      oledSetPageCol(page, spanStart);
      if (twiStart(oledAddr)) {
        twiWrite(0x40);
        for (uint8_t c = spanStart; c <= spanEnd; c++) {
          uint8_t b = fb[base + c];
          prevFb[base + c] = b;
          twiWrite(b);
        }
        twiStop();
      }
    }
  }
}

static inline void fbClear() {
  memset(fb, 0, sizeof(fb));
}

static inline void fbSetPixelRaw(int16_t x, int16_t y, uint8_t col) {
  if ((uint16_t)x >= SCREEN_W || (uint16_t)y >= SCREEN_H) return;
  uint16_t idx = (uint16_t)(y >> 3) * SCREEN_W + (uint16_t)x;
  uint8_t mask = BIT_LUT[y & 7];
  if (col == 1)      fb[idx] |= mask;
  else if (col == 0) fb[idx] &= (uint8_t)~mask;
  else               fb[idx] ^= mask;
}

static inline void fbSetPixel(int16_t x, int16_t y, uint8_t col) {
  fbSetPixelRaw(x + drawOffX, y + drawOffY, col);
}

static void fbFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t col) {
  if (w <= 0 || h <= 0) return;
  int16_t x0 = x + drawOffX;
  int16_t y0 = y + drawOffY;
  int16_t x1 = x0 + w;
  int16_t y1 = y0 + h;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > SCREEN_W) x1 = SCREEN_W;
  if (y1 > SCREEN_H) y1 = SCREEN_H;
  if (x1 <= x0 || y1 <= y0) return;

  uint8_t pStart = (uint8_t)(y0 >> 3);
  uint8_t pEnd   = (uint8_t)((y1 - 1) >> 3);
  uint16_t spanW = (uint16_t)(x1 - x0);

  for (uint8_t p = pStart; p <= pEnd; p++) {
    uint8_t mask = 0xFF;
    if (p == pStart) mask &= TOP_MASK[y0 & 7];
    if (p == pEnd)   mask &= BOT_MASK[(y1 - 1) & 7];

    uint8_t* dst = &fb[(uint16_t)p * SCREEN_W + (uint16_t)x0];
    if (mask == 0xFF && col != 2) {
      memset(dst, (col == 1) ? 0xFF : 0x00, spanW);
    } else if (col == 1) {
      for (uint16_t i = 0; i < spanW; i++) dst[i] |= mask;
    } else if (col == 0) {
      uint8_t inv = (uint8_t)~mask;
      for (uint16_t i = 0; i < spanW; i++) dst[i] &= inv;
    } else {
      for (uint16_t i = 0; i < spanW; i++) dst[i] ^= mask;
    }
  }
}

static void fbDrawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t col) {
  if (w <= 0 || h <= 0) return;
  fbFillRect(x, y, w, 1, col);
  fbFillRect(x, y + h - 1, w, 1, col);
  fbFillRect(x, y, 1, h, col);
  fbFillRect(x + w - 1, y, 1, h, col);
}

static inline void fbDrawWallPair(int16_t col0, int16_t yTop, int16_t yBot, uint8_t pat0, uint8_t pat1) {
  bool draw0 = ((uint16_t)col0 < SCREEN_W);
  bool draw1 = ((uint16_t)(col0 + 1) < SCREEN_W);
  if ((!draw0 && !draw1) || yBot <= yTop) return;

  int16_t y0 = (yTop < 0) ? 0 : yTop;
  int16_t y1 = (yBot > SCREEN_H) ? SCREEN_H : yBot;
  if (y1 <= y0) return;

  uint8_t pStart = (uint8_t)(y0 >> 3);
  uint8_t pEnd   = (uint8_t)((y1 - 1) >> 3);
  bool hasTopBorder = (yTop >= 0 && yTop < SCREEN_H);
  bool hasBotBorder = ((yBot - 1) >= 0 && (yBot - 1) < SCREEN_H);
  uint8_t topBit = hasTopBorder ? BIT_LUT[yTop & 7] : 0;
  uint8_t botBit = hasBotBorder ? BIT_LUT[(yBot - 1) & 7] : 0;

  for (uint8_t p = pStart; p <= pEnd; p++) {
    uint8_t mask = 0xFF;
    uint8_t borderMask = 0;
    if (p == pStart) {
      mask &= TOP_MASK[y0 & 7];
      borderMask |= topBit;
    }
    if (p == pEnd) {
      mask &= BOT_MASK[(y1 - 1) & 7];
      borderMask |= botBit;
    }
    uint8_t invMask = (uint8_t)~mask;
    uint16_t idx = (uint16_t)p * SCREEN_W + (uint16_t)col0;
    if (draw0) fb[idx]     = (fb[idx]     & invMask) | (pat0 & mask) | borderMask;
    if (draw1) fb[idx + 1] = (fb[idx + 1] & invMask) | (pat1 & mask) | borderMask;
  }
}

static inline int8_t findGlyphIndex(char c) {
  if (c >= '0' && c <= '9') return (int8_t)(c - '0');
  if (c >= 'A' && c <= 'Z') return (int8_t)(10 + (c - 'A'));
  switch (c) {
    case ':': return 36;
    case '/': return 37;
    case '+': return 38;
    case '-': return 39;
    case '!': return 40;
    case '.': return 41;
    case ' ': return 42;
    default:  return -1;
  }
}

static void drawPixelText(const char* text, int16_t x, int16_t y, uint8_t col) {
  int16_t cx = x;
  for (uint8_t i = 0; text[i] != '\0'; i++) {
    char c = text[i];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    int8_t found = findGlyphIndex(c);
    if (found >= 0) {
      for (uint8_t r = 0; r < 5; r++) {
        uint8_t bits = pgm_read_byte(&FONT_3X5[found].rows[r]);
        if (bits & 0b100) fbSetPixel(cx + 0, y + r, col);
        if (bits & 0b010) fbSetPixel(cx + 1, y + r, col);
        if (bits & 0b001) fbSetPixel(cx + 2, y + r, col);
      }
    }
    cx += 4;
  }
}

static void drawRadialLock(int16_t cx, int16_t cy, int16_t r, float progress) {
  if (progress <= 0.0f) return;
  int16_t steps = r * 8;
  if (steps < 16) steps = 16;
  int16_t maxStep = (int16_t)(steps * progress);
  for (int16_t i = 0; i <= maxStep; i++) {
    float a = -1.5707963f + ((float)i / (float)steps) * 6.2831853f;
    int16_t px = (int16_t)lroundf((float)cx + cosf(a) * (float)r);
    int16_t py = (int16_t)lroundf((float)cy + sinf(a) * (float)r);
    fbSetPixel(px, py, 1);
  }
}

// ============================================================================
// EEPROM SAVE / LOAD
// ============================================================================
static uint8_t computeMetaChecksum(const SaveMeta& m) {
  const uint8_t* p = (const uint8_t*)&m;
  uint8_t sum = 0x5A;
  for (uint8_t i = 0; i < sizeof(SaveMeta) - 1; i++) {
    sum ^= p[i];
    sum = (uint8_t)(sum + 17U);
  }
  return sum;
}

static void loadMeta() {
  EEPROM.get(0, meta);
  if (meta.magic != SAVE_MAGIC || meta.version != SAVE_VERSION ||
      meta.checksum != computeMetaChecksum(meta)) {
    meta.magic = SAVE_MAGIC;
    meta.version = SAVE_VERSION;
    meta.coins = 0;
    meta.hpLvl = 0;
    meta.dmgLvl = 0;
    meta.spdLvl = 0;
    meta.magLvl = 0;
    meta.soundOn = 1;
    meta.checksum = computeMetaChecksum(meta);
    EEPROM.put(0, meta);
  }
}

static void saveMeta() {
  meta.magic = SAVE_MAGIC;
  meta.version = SAVE_VERSION;
  meta.checksum = computeMetaChecksum(meta);
  EEPROM.put(0, meta);
}

// ============================================================================
// LÓGICA DEL JUEGO (MAPA, COLISIONES, ARMAS, COFRES, ENEMIGOS)
// ============================================================================
static void showBanner(const char* text, float dur = 1.6f) {
  strncpy(bannerText, text, sizeof(bannerText) - 1);
  bannerText[sizeof(bannerText) - 1] = '\0';
  bannerTimer = dur;
}

static void generateFloorMap(uint8_t fNum) {
  for (uint8_t y = 0; y < MAP_H; y++) {
    for (uint8_t x = 0; x < MAP_W; x++) {
      mapGrid[y][x] = (x == 0 || y == 0 || x == MAP_W - 1 || y == MAP_H - 1) ? 1 : 0;
    }
  }
  uint8_t pillarCount = 10 + (fNum % 8);
  for (uint8_t i = 0; i < pillarCount; i++) {
    uint8_t px = (uint8_t)(2 + random(MAP_W - 4));
    uint8_t py = (uint8_t)(2 + random(MAP_H - 4));
    if (px <= 3 && py <= 3) continue;
    if (mapGrid[py - 1][px] == 0 && mapGrid[py + 1][px] == 0) {
      mapGrid[py][px] = (uint8_t)(1 + (i % 3));
    }
  }
}

static bool isWallAt(float x, float y) {
  if (x < 0.0f || y < 0.0f) return true;
  int16_t mx = (int16_t)x;
  int16_t my = (int16_t)y;
  if (mx >= MAP_W || my >= MAP_H) return true;
  return mapGrid[my][mx] > 0;
}

static bool canMoveTo(float x, float y, float r = PLAYER_RADIUS) {
  return !isWallAt(x - r, y - r) &&
         !isWallAt(x + r, y - r) &&
         !isWallAt(x - r, y + r) &&
         !isWallAt(x + r, y + r);
}

static void equipWeapon(WeaponId wId) {
  player.weapon = wId;
  const WeaponDef& w = WEAPONS[wId];
  player.fireRate = w.fireRate;
  uint16_t m = (uint16_t)w.mag + (uint16_t)meta.magLvl * 2U;
  player.maxMag = (m > 255) ? 255 : (uint8_t)m;
  player.mag = player.maxMag;
  player.reloadTimer = 0.0f;
}

static void spawnFloor(uint8_t fNum) {
  floorNum = fNum;
  generateFloorMap(floorNum);
  player.x = 1.5f;
  player.y = 1.5f;
  player.dir = 0.0f;

  bool isBossFloor = (floorNum % 5 == 0);
  char msg[24];
  if (isBossFloor) snprintf(msg, sizeof(msg), "EVIL BOSS F%u", (unsigned)floorNum);
  else             snprintf(msg, sizeof(msg), "FLOOR %u", (unsigned)floorNum);
  showBanner(msg, 1.8f);
  if (fNum > 1) playSound(SND_FLOOR);

  // Recolectar celdas abiertas lejos del spawn
  uint8_t openX[MAP_W * MAP_H];
  uint8_t openY[MAP_W * MAP_H];
  uint8_t openCount = 0;

  for (uint8_t y = 1; y < MAP_H - 1; y++) {
    for (uint8_t x = 1; x < MAP_W - 1; x++) {
      if (mapGrid[y][x] == 0) {
        float dx = ((float)x + 0.5f) - player.x;
        float dy = ((float)y + 0.5f) - player.y;
        if (hypotf(dx, dy) > 3.2f) {
          openX[openCount] = x;
          openY[openCount] = y;
          openCount++;
        }
      }
    }
  }

  // Cofres (1-2 por piso)
  chestCount = 0;
  uint8_t desiredChests = (uint8_t)(1 + (floorNum % 2));
  if (desiredChests > MAX_CHESTS) desiredChests = MAX_CHESTS;
  if (desiredChests > openCount) desiredChests = openCount;

  for (uint8_t i = 0; i < desiredChests; i++) {
    uint8_t idx = (uint8_t)random(openCount);
    chests[chestCount].x = (float)openX[idx] + 0.5f;
    chests[chestCount].y = (float)openY[idx] + 0.5f;
    chests[chestCount].opened = false;
    chestCount++;
    openCount--;
    openX[idx] = openX[openCount];
    openY[idx] = openY[openCount];
  }

  // Enemigos (escalan hasta el piso 50)
  enemyCount = 0;
  uint8_t scaled = (uint8_t)((uint16_t)floorNum * 4U / 5U); // floor(floor * 0.8)
  if (scaled > 12) scaled = 12;
  uint8_t desiredEnemies = (uint8_t)(3 + scaled);
  if (desiredEnemies > MAX_ENEMIES) desiredEnemies = MAX_ENEMIES;
  if (desiredEnemies > openCount) desiredEnemies = openCount;

  int16_t hpBonus = (int16_t)((floorNum - 1) / 2);

  for (uint8_t i = 0; i < desiredEnemies; i++) {
    uint8_t idx = (uint8_t)random(openCount);
    uint8_t type = (uint8_t)random(3);
    bool isBoss = isBossFloor && (i == 0);
    int16_t bossMult = isBoss ? 3 : 1;
    int16_t totalHp = (ARCHETYPES[type].hp + hpBonus) * bossMult;

    enemies[enemyCount].x = (float)openX[idx] + 0.5f;
    enemies[enemyCount].y = (float)openY[idx] + 0.5f;
    enemies[enemyCount].type = type;
    enemies[enemyCount].isBoss = isBoss;
    enemies[enemyCount].hp = totalHp;
    enemies[enemyCount].maxHp = totalHp;
    enemies[enemyCount].alive = true;
    enemies[enemyCount].hitFlash = 0.0f;
    enemyCount++;

    openCount--;
    openX[idx] = openX[openCount];
    openY[idx] = openY[openCount];
  }
}

static void resetGame() {
  playSound(SND_MENU_OFF);
  gameState = STATE_PLAYING;
  score = 0;
  shootFlash = 0.0f;
  shootCooldown = 0.0f;
  damageFlash = 0.0f;
  shakeTimer = 0.0f;
  wallBumpCooldown = 0.0f;
  for (uint8_t i = 0; i < RAY_COUNT; i++) zBuffer[i] = 0xFFFFU;

  player.speed = 2.8f * (1.0f + (float)meta.spdLvl * 0.10f);
  player.rotSpeed = 2.4f;
  player.maxHp = (int16_t)(100 + (int16_t)meta.hpLvl * 20);
  player.hp = player.maxHp;
  player.invuln = 0.0f;
  player.shield = 0;
  player.hitShield = 0;
  player.extraShots = 0;
  player.damage = (int16_t)(1 + (int16_t)meta.dmgLvl);
  equipWeapon(WPN_PISTOL);
  player.reloadTime = 1.2f;
  player.level = 1;
  player.exp = 0;
  player.expToNext = 50;

  spawnFloor(1);
}

static void applyUpgradeCard(uint8_t cardId) {
  switch (cardId) {
    case 0: // DMG +1
      player.damage += 1;
      break;
    case 1: // HP +30
      player.maxHp += 15;
      player.hp += 30;
      if (player.hp > player.maxHp) player.hp = player.maxHp;
      break;
    case 2: // SPD +15
      player.speed *= 1.15f;
      break;
    case 3: { // MAG +4
      uint16_t m = (uint16_t)player.maxMag + 4U;
      player.maxMag = (m > 255) ? 255 : (uint8_t)m;
      player.mag = player.maxMag;
      player.reloadTime *= 0.85f;
      if (player.reloadTime < 0.45f) player.reloadTime = 0.45f;
      break;
    }
    case 4: // FIRE +20
      player.fireRate *= 0.80f;
      if (player.fireRate < 0.10f) player.fireRate = 0.10f;
      break;
    case 5: // SHOT +1
      if (player.extraShots < MAX_EXTRA_SHOTS) player.extraShots++;
      break;
    default:
      break;
  }
}

static void triggerLevelUp() {
  gameState = STATE_LEVEL_UP;
  playSound(SND_LVLUP);
  player.level++;
  player.exp -= player.expToNext;
  player.expToNext = 50UL + (uint32_t)(player.level - 1U) * 35UL;

  uint8_t pool[6];
  uint8_t poolCount = 0;
  for (uint8_t i = 0; i < 6; i++) {
    if (i == 5 && player.extraShots >= MAX_EXTRA_SHOTS) continue;
    pool[poolCount++] = i;
  }
  for (uint8_t i = 0; i < 3; i++) {
    uint8_t idx = (uint8_t)random(poolCount);
    levelUpCards[i] = pool[idx];
    poolCount--;
    pool[idx] = pool[poolCount];
  }
  selectedCard = 1;
  lockTimer = 2.0f;
  menuMoveCooldown = 0.25f;
  prevActionDown = true;
}

static void openChest(Chest& c) {
  c.opened = true;
  playSound(SND_CHEST);
  uint16_t roll = (uint16_t)random(100);
  if (roll < 25) {
    player.hp += 25;
    if (player.hp > player.maxHp) player.hp = player.maxHp;
    showBanner("MEDKIT +25HP", 1.5f);
  } else if (roll < 55) {
    WeaponId wId = (WeaponId)(1 + random(5)); // SHOTGUN..HELLGUN
    equipWeapon(wId);
    bool gainedShot = (player.extraShots < MAX_EXTRA_SHOTS);
    if (gainedShot) player.extraShots++;
    char msg[24];
    if (gainedShot) snprintf(msg, sizeof(msg), "GOT %s +1S", WEAPONS[wId].name);
    else            snprintf(msg, sizeof(msg), "GOT %s", WEAPONS[wId].name);
    showBanner(msg, 1.5f);
  } else if (roll < 78) {
    player.hitShield++;
    showBanner("1-HIT SHIELD!", 1.5f);
  } else if (roll < 90) {
    player.damage += 1;
    showBanner("BOOST DMG+1", 1.5f);
  } else {
    player.mag = player.maxMag;
    player.reloadTimer = 0.0f;
    score += 100;
    showBanner("AMMO + 100C", 1.5f);
  }
}

static void tryShoot() {
  if (shootCooldown > 0.0f || player.reloadTimer > 0.0f) return;
  if (player.mag == 0) {
    player.reloadTimer = player.reloadTime;
    playSound(SND_RELOAD);
    return;
  }

  const WeaponDef& w = WEAPONS[player.weapon];
  player.mag--;
  shootFlash = 0.10f;
  shootCooldown = player.fireRate;
  playSound(w.sfx);
  if (w.shakeMag > 0) {
    shakeTimer = w.shakeDur;
    shakeMag = w.shakeMag;
  }

  if (player.mag == 0) {
    player.reloadTimer = player.reloadTime;
  }

  int16_t dmg = (int16_t)lroundf((float)player.damage * w.dmgMult);
  if (dmg < 1) dmg = 1;
  uint8_t totalShots = w.pellets + player.extraShots;

  float cosDir = cosf(player.dir);
  float sinDir = sinf(player.dir);
  float tanSpread = tanf(w.spread);

  uint8_t candIdx[MAX_ENEMIES];
  float candDistSq[MAX_ENEMIES];
  uint8_t candCount = 0;

  uint16_t zCenter = zBuffer[RAY_COUNT / 2];
  for (uint8_t i = 0; i < enemyCount; i++) {
    if (!enemies[i].alive) continue;
    float dx = enemies[i].x - player.x;
    float dy = enemies[i].y - player.y;
    float forward = dx * cosDir + dy * sinDir;
    if (forward <= 0.05f) continue;
    float side = -dx * sinDir + dy * cosDir;
    if (fabsf(side) >= forward * tanSpread) continue;

    int16_t enemyCol = (int16_t)(64.0f + (side / (forward * CAMERA_PLANE_LEN)) * 64.0f);
    if (enemyCol < 0) enemyCol = 0;
    if (enemyCol >= SCREEN_W) enemyCol = SCREEN_W - 1;
    uint16_t zCol = zBuffer[enemyCol >> 1];
    float wallDist = (float)((zCenter > zCol) ? zCenter : zCol) / 256.0f;
    float maxDist = wallDist + 0.25f;
    float distSq = dx * dx + dy * dy;
    if (distSq <= maxDist * maxDist) {
      candIdx[candCount] = i;
      candDistSq[candCount] = distSq;
      candCount++;
    }
  }

  for (uint8_t p = 0; p < totalShots; p++) {
    float closestDistSq = 1e12f;
    int8_t hitIdx = -1;

    for (uint8_t c = 0; c < candCount; c++) {
      uint8_t idx = candIdx[c];
      if (!enemies[idx].alive) continue;
      if (candDistSq[c] < closestDistSq) {
        closestDistSq = candDistSq[c];
        hitIdx = (int8_t)idx;
      }
    }

    if (hitIdx >= 0) {
      Enemy& target = enemies[hitIdx];
      target.hp -= dmg;
      target.hitFlash = 0.12f;
      if (target.hp <= 0) {
        target.alive = false;
        uint32_t mult = target.isBoss ? 3UL : 1UL;
        uint32_t expGain = (uint32_t)ARCHETYPES[target.type].exp * mult;
        score += expGain * 4UL;
        player.exp += expGain;
        if (player.exp >= player.expToNext) {
          triggerLevelUp();
          return;
        }
        playSound(SND_HIT);
      }
    }
  }
}

static void updateEnemies(float dt) {
  uint8_t aliveCount = 0;

  for (uint8_t i = 0; i < enemyCount; i++) {
    Enemy& e = enemies[i];
    if (!e.alive) continue;
    aliveCount++;

    if (e.hitFlash > 0.0f) e.hitFlash -= dt;

    const ArchetypeDef& arch = ARCHETYPES[e.type];
    float dx = player.x - e.x;
    float dy = player.y - e.y;
    float distSq = dx * dx + dy * dy;

    if (distSq < 0.4225f) { // dist < 0.65
      if (player.invuln <= 0.0f) {
        if (player.hitShield > 0) {
          player.hitShield--;
          player.invuln = 0.6f;
          shakeTimer = 0.12f;
          shakeMag = 1;
          playSound(SND_SHIELD);
          showBanner("SHIELD BLOCK!", 1.0f);
          continue;
        }
        int16_t incoming = arch.dmg + (int16_t)(floorNum / 5) * 2;
        if (player.shield > 0) {
          int16_t absorbed = (player.shield < incoming) ? player.shield : incoming;
          player.shield -= absorbed;
          incoming -= absorbed;
        }
        player.hp -= incoming;
        if (player.hp < 0) player.hp = 0;
        player.invuln = 0.6f;
        damageFlash = 0.22f;
        shakeTimer = 0.18f;
        shakeMag = 2;
        if (player.hp <= 0) {
          playSound(SND_OVER);
          meta.coins += score;
          saveMeta();
          gameState = STATE_GAME_OVER;
          gameOverIndex = 0;
          lockTimer = 2.0f;
          prevActionDown = true;
          return;
        }
        playSound(SND_DMG);
      }
    } else if (distSq < 56.25f) { // dist < 7.5
      float invDist = 1.0f / sqrtf(distSq);
      float vx = (dx * invDist) * arch.speed;
      float vy = (dy * invDist) * arch.speed;

      for (uint8_t j = 0; j < enemyCount; j++) {
        if (i == j || !enemies[j].alive) continue;
        float ox = e.x - enemies[j].x;
        float oy = e.y - enemies[j].y;
        if (fabsf(ox) >= 0.6f || fabsf(oy) >= 0.6f) continue;
        float odSq = ox * ox + oy * oy;
        if (odSq > 0.0001f && odSq < 0.36f) { // od in (0.01, 0.6)
          float invOd = 1.2f / sqrtf(odSq);
          vx += ox * invOd;
          vy += oy * invOd;
        }
      }

      float nx = e.x + vx * dt;
      float ny = e.y + vy * dt;
      if (canMoveTo(nx, e.y, 0.20f)) e.x = nx;
      if (canMoveTo(e.x, ny, 0.20f)) e.y = ny;
    }
  }

  if (aliveCount == 0 && gameState == STATE_PLAYING) {
    if (floorNum >= MAX_FLOORS) {
      score += 1000UL;
      meta.coins += score;
      saveMeta();
      showBanner("50 FLOORS CLEAR!", 3.0f);
      spawnFloor(1);
    } else {
      spawnFloor(floorNum + 1);
    }
  }
}

static void readJoystick(float& outTurn, float& outMove, bool& outActionDown) {
  int16_t rawX = (int16_t)analogRead(PIN_VRX);
  int16_t rawY = (int16_t)analogRead(PIN_VRY);
  int16_t dx = rawX - joyCenterX;
  int16_t dy = rawY - joyCenterY;

  if (JOY_SWAP_XY) {
    int16_t tmp = dx;
    dx = dy;
    dy = tmp;
  }

  outTurn = (abs(dx) > JOY_DEADZONE) ? ((float)dx / 512.0f) : 0.0f;
  outMove = (abs(dy) > JOY_DEADZONE) ? (-(float)dy / 512.0f) : 0.0f;
  if (outTurn >  1.0f) outTurn =  1.0f;
  if (outTurn < -1.0f) outTurn = -1.0f;
  if (outMove >  1.0f) outMove =  1.0f;
  if (outMove < -1.0f) outMove = -1.0f;

  if (JOY_INVERT_X) outTurn = -outTurn;
  if (JOY_INVERT_Y) outMove = -outMove;

  outActionDown = (digitalRead(PIN_SW) == LOW);
}

static void updateGame(float dt) {
  float turn = 0.0f;
  float move = 0.0f;
  bool actionDown = false;
  readJoystick(turn, move, actionDown);

  bool actionPressed = (actionDown && !prevActionDown);
  prevActionDown = actionDown;

  if (menuMoveCooldown > 0.0f) menuMoveCooldown -= dt;
  if (lockTimer > 0.0f) {
    lockTimer -= dt;
    if (lockTimer < 0.0f) lockTimer = 0.0f;
  }

  if (gameState == STATE_MENU) {
    if (menuMoveCooldown <= 0.0f) {
      if (move > 0.45f) {
        menuIndex = (uint8_t)((menuIndex + 2) % 3);
        menuMoveCooldown = 0.22f;
        playSound(SND_MOVE);
      } else if (move < -0.45f) {
        menuIndex = (uint8_t)((menuIndex + 1) % 3);
        menuMoveCooldown = 0.22f;
        playSound(SND_MOVE);
      }
    }
    if (actionPressed) {
      if (menuIndex == 0) {
        playSound(SND_SELECT);
        resetGame();
      } else if (menuIndex == 1) {
        playSound(SND_SELECT);
        gameState = STATE_SHOP;
        shopIndex = 0;
      } else {
        meta.soundOn = meta.soundOn ? 0 : 1;
        saveMeta();
        if (meta.soundOn) {
          playSound(SND_SELECT);
          playSound(SND_MENU_ON);
        } else {
          playSound(SND_STOP);
        }
      }
    }
    return;
  }

  if (gameState == STATE_SHOP) {
    const uint8_t totalItems = 5;
    if (menuMoveCooldown <= 0.0f) {
      if (move > 0.45f) {
        shopIndex = (uint8_t)((shopIndex + totalItems - 1) % totalItems);
        menuMoveCooldown = 0.20f;
        playSound(SND_MOVE);
      } else if (move < -0.45f) {
        shopIndex = (uint8_t)((shopIndex + 1) % totalItems);
        menuMoveCooldown = 0.20f;
        playSound(SND_MOVE);
      }
    }
    if (actionPressed) {
      if (shopIndex == 4) {
        playSound(SND_SELECT);
        gameState = STATE_MENU;
      } else {
        uint8_t* lvlPtr = nullptr;
        if (shopIndex == 0)      lvlPtr = &meta.hpLvl;
        else if (shopIndex == 1) lvlPtr = &meta.dmgLvl;
        else if (shopIndex == 2) lvlPtr = &meta.spdLvl;
        else                     lvlPtr = &meta.magLvl;

        uint32_t cost = (uint32_t)SHOP_ITEMS[shopIndex].baseCost * (uint32_t)(*lvlPtr + 1U);
        if (meta.coins >= cost && *lvlPtr < 250) {
          meta.coins -= cost;
          (*lvlPtr)++;
          saveMeta();
          playSound(SND_CHEST);
        } else {
          playSound(SND_DENY);
        }
      }
    }
    return;
  }

  if (gameState == STATE_LEVEL_UP) {
    if (menuMoveCooldown <= 0.0f) {
      if (turn < -0.45f) {
        selectedCard = (uint8_t)((selectedCard + 2) % 3);
        menuMoveCooldown = 0.22f;
        playSound(SND_MOVE);
      } else if (turn > 0.45f) {
        selectedCard = (uint8_t)((selectedCard + 1) % 3);
        menuMoveCooldown = 0.22f;
        playSound(SND_MOVE);
      }
    }
    if (actionPressed && lockTimer <= 0.0f) {
      playSound(SND_SELECT);
      applyUpgradeCard(levelUpCards[selectedCard]);
      gameState = STATE_PLAYING;
    }
    return;
  }

  if (gameState == STATE_GAME_OVER) {
    if (menuMoveCooldown <= 0.0f && fabsf(move) > 0.45f) {
      gameOverIndex = (uint8_t)((gameOverIndex + 1) % 2);
      menuMoveCooldown = 0.22f;
      playSound(SND_MOVE);
    }
    if (actionPressed && lockTimer <= 0.0f) {
      playSound(SND_SELECT);
      if (gameOverIndex == 0) {
        resetGame();
      } else {
        gameState = STATE_MENU;
        playSound(SND_MENU_ON);
      }
    }
    return;
  }

  // STATE_PLAYING
  if (shootFlash > 0.0f)       shootFlash -= dt;
  if (shootCooldown > 0.0f)    shootCooldown -= dt;
  if (damageFlash > 0.0f)      damageFlash -= dt;
  if (shakeTimer > 0.0f)       shakeTimer -= dt;
  if (bannerTimer > 0.0f)      bannerTimer -= dt;
  if (player.invuln > 0.0f)    player.invuln -= dt;
  if (wallBumpCooldown > 0.0f) wallBumpCooldown -= dt;

  if (player.reloadTimer > 0.0f) {
    player.reloadTimer -= dt;
    if (player.reloadTimer <= 0.0f) {
      player.reloadTimer = 0.0f;
      player.mag = player.maxMag;
    }
  }

  if (actionDown) tryShoot();

  player.dir += turn * player.rotSpeed * dt;
  while (player.dir >  3.14159265f) player.dir -= 6.2831853f;
  while (player.dir < -3.14159265f) player.dir += 6.2831853f;

  float stepX = cosf(player.dir) * move * player.speed * dt;
  float stepY = sinf(player.dir) * move * player.speed * dt;
  bool bumpedWall = false;

  if (stepX != 0.0f) {
    if (canMoveTo(player.x + stepX, player.y)) player.x += stepX;
    else bumpedWall = true;
  }
  if (stepY != 0.0f) {
    if (canMoveTo(player.x, player.y + stepY)) player.y += stepY;
    else bumpedWall = true;
  }

  if (bumpedWall && fabsf(move) > 0.25f && wallBumpCooldown <= 0.0f) {
    playSound(SND_WALL);
    if (shakeTimer <= 0.0f) {
      shakeTimer = 0.08f;
      shakeMag = 1;
    }
    wallBumpCooldown = 0.28f;
  }

  for (uint8_t i = 0; i < chestCount; i++) {
    if (chests[i].opened) continue;
    float cdx = chests[i].x - player.x;
    float cdy = chests[i].y - player.y;
    if (cdx * cdx + cdy * cdy < 0.5625f) {
      openChest(chests[i]);
    }
  }

  updateEnemies(dt);
}

// ============================================================================
// RENDERIZADO DEL MUNDO 3D (64 RAYOS EN PUNTO FIJO Q8.8 + BLITTER SIN DIVISIONES)
// ============================================================================
static void drawSpriteFast(
  const SpriteDef& def,
  int16_t ex, int16_t ey,
  int16_t ew, int16_t eh,
  uint16_t distQ8,
  bool invertMode
) {
  if (ew <= 0 || eh <= 0) return;
  int16_t drawW = (ew > 64) ? 64 : ew;
  int16_t drawH = (eh > 64) ? 64 : eh;

  uint8_t hSrc = (def.height > 16) ? 16 : def.height;
  uint16_t maskBuf[16];
  uint16_t bitsBuf[16];
  for (uint8_t r = 0; r < hSrc; r++) {
    maskBuf[r] = pgm_read_word(&def.mask[r]);
    bitsBuf[r] = pgm_read_word(&def.bits[r]);
  }

  uint16_t bitMaskArr[64];
  uint8_t visCol[64];
  bool anyVis = false;
  uint16_t uStep = (uint16_t)(((uint16_t)def.width << 8) / (uint16_t)ew);
  uint16_t uAcc = 0;
  int16_t scrX0 = ex + drawOffX;

  for (int16_t sx = 0; sx < drawW; sx++) {
    uint8_t srcX = (uint8_t)(uAcc >> 8);
    if (srcX >= def.width) srcX = def.width - 1;
    uAcc += uStep;
    bitMaskArr[sx] = (uint16_t)(1U << (def.width - 1 - srcX));

    int16_t ux = ex + sx;
    int16_t scrX = scrX0 + sx;
    uint8_t vis = ((uint16_t)ux < SCREEN_W && distQ8 < zBuffer[ux >> 1] && scrX >= -1 && scrX <= SCREEN_W) ? 1 : 0;
    visCol[sx] = vis;
    if (vis) anyVis = true;
  }
  if (!anyVis) return;

  uint8_t srcYArr[64];
  uint16_t vStep = (uint16_t)(((uint16_t)def.height << 8) / (uint16_t)eh);
  uint16_t vAcc = 0;
  for (int16_t sy = 0; sy < drawH; sy++) {
    uint8_t srcY = (uint8_t)(vAcc >> 8);
    if (srcY >= hSrc) srcY = hSrc - 1;
    srcYArr[sy] = srcY;
    vAcc += vStep;
  }

  int16_t scrY0 = ey + drawOffY;
  for (int16_t sy = 0; sy < drawH; sy++) {
    int16_t scrY = scrY0 + sy;
    if (scrY < -1 || scrY > SCREEN_H) continue;

    uint16_t maskRow = maskBuf[srcYArr[sy]];
    uint16_t bitsRow = bitsBuf[srcYArr[sy]];
    uint16_t prevMaskRow = (sy > 0) ? maskBuf[srcYArr[sy - 1]] : 0;
    uint16_t nextMaskRow = (sy + 1 < drawH) ? maskBuf[srcYArr[sy + 1]] : 0;
    uint16_t topEdgeMask = maskRow & (uint16_t)~prevMaskRow;
    uint16_t botEdgeMask = maskRow & (uint16_t)~nextMaskRow;

    uint8_t* rowPtr = ((uint16_t)scrY < SCREEN_H) ? &fb[(uint16_t)(scrY >> 3) * SCREEN_W] : nullptr;
    uint8_t yBit    = rowPtr ? BIT_LUT[scrY & 7] : 0;
    uint8_t invYBit = (uint8_t)~yBit;

    int16_t upY = scrY - 1;
    uint8_t* upPtr  = ((uint16_t)upY < SCREEN_H) ? &fb[(uint16_t)(upY >> 3) * SCREEN_W] : nullptr;
    uint8_t invUpBit = upPtr ? (uint8_t)~BIT_LUT[upY & 7] : 0xFF;

    int16_t dnY = scrY + 1;
    uint8_t* dnPtr  = ((uint16_t)dnY < SCREEN_H) ? &fb[(uint16_t)(dnY >> 3) * SCREEN_W] : nullptr;
    uint8_t invDnBit = dnPtr ? (uint8_t)~BIT_LUT[dnY & 7] : 0xFF;

    bool prevDrawn = false;
    for (int16_t sx = 0; sx < drawW; sx++) {
      uint16_t bitMask = bitMaskArr[sx];
      bool drawn = (visCol[sx] != 0) && ((maskRow & bitMask) != 0);
      int16_t scrX = scrX0 + sx;

      if (!drawn) {
        if (prevDrawn && rowPtr && (uint16_t)scrX < SCREEN_W) {
          rowPtr[scrX] &= invYBit;
        }
        prevDrawn = false;
        continue;
      }

      if (!prevDrawn && rowPtr && (uint16_t)(scrX - 1) < SCREEN_W) {
        rowPtr[scrX - 1] &= invYBit;
      }
      prevDrawn = true;

      if ((uint16_t)scrX < SCREEN_W) {
        if ((topEdgeMask & bitMask) && upPtr) upPtr[scrX] &= invUpBit;
        if ((botEdgeMask & bitMask) && dnPtr) dnPtr[scrX] &= invDnBit;
        if (rowPtr) {
          if (invertMode) {
            if (bitsRow & bitMask) rowPtr[scrX] ^= yBit;
            else                   rowPtr[scrX] &= invYBit;
          } else {
            if (bitsRow & bitMask) rowPtr[scrX] |= yBit;
            else                   rowPtr[scrX] &= invYBit;
          }
        }
      }
    }
    if (prevDrawn && rowPtr) {
      int16_t rx = scrX0 + drawW;
      if ((uint16_t)rx < SCREEN_W) rowPtr[rx] &= invYBit;
    }
  }
}

static void drawEvilEnemyOverlays(int16_t ex, int16_t ey, int16_t ew, int16_t eh, uint8_t tier, unsigned long now) {
  if (tier < 1 || ew < 4 || eh < 4) return;
  int16_t cx = ex + (ew >> 1);
  int16_t hornH = (int16_t)(((int16_t)eh * (14 + (int16_t)tier * 4)) / 100);
  if (hornH < 2) hornH = 2;
  if (hornH > 6) hornH = 6;

  int16_t hornW = (int16_t)((int32_t)ew * 14 / 100);
  if (hornW < 1) hornW = 1;
  if (hornW > 3) hornW = 3;

  int16_t lx = ex + ((ew * 22 / 100) > 1 ? (ew * 22 / 100) : 1);
  int16_t rx = ex + ew - ((ew * 22 / 100) > 2 ? (ew * 22 / 100) : 2) - hornW;

  fbFillRect(lx - 1, ey - hornH - 1, hornW + 2, hornH + 2, 0);
  fbFillRect(rx - 1, ey - hornH - 1, hornW + 2, hornH + 2, 0);
  for (int16_t i = 0; i < hornH; i++) {
    int16_t curve = (i > (hornH >> 1)) ? 1 : 0;
    fbFillRect(lx - curve, ey - i - 1, hornW, 1, 1);
    fbFillRect(rx + curve, ey - i - 1, hornW, 1, 1);
  }

  int16_t eyeY = ey + ((eh * 28 / 100) > 2 ? (eh * 28 / 100) : 2);
  int16_t eyeW = (ew * 18 / 100) > 2 ? (ew * 18 / 100) : 2;
  int16_t eyeL = ex + ((ew * 22 / 100) > 1 ? (ew * 22 / 100) : 1);
  int16_t eyeR = ex + ew - ((ew * 22 / 100) > 1 ? (ew * 22 / 100) : 1) - eyeW;
  fbFillRect(eyeL, eyeY, eyeW, 2, 0);
  fbFillRect(eyeR, eyeY, eyeW, 2, 0);
  if (((now >> 7) & 1UL) == 0UL) {
    fbSetPixel(eyeL + (eyeW >> 1), eyeY, 1);
    fbSetPixel(eyeR + (eyeW >> 1), eyeY, 1);
  }

  if (tier >= 2) {
    int16_t midY = ey + (eh >> 1);
    fbFillRect(ex - 2, midY - 2, 2, 5, 0);
    fbFillRect(ex + ew, midY - 2, 2, 5, 0);
    fbFillRect(ex - 2, midY - 1, 2, 1, 1);
    fbSetPixel(ex - 1, midY + 1, 1);
    fbFillRect(ex + ew, midY - 1, 2, 1, 1);
    fbSetPixel(ex + ew, midY + 1, 1);

    if (ew >= 8 && eh >= 8) {
      int16_t mouthY = ey + ((eh * 66 / 100) > 4 ? (eh * 66 / 100) : 4);
      int16_t mouthW = (ew * 48 / 100) > 4 ? (ew * 48 / 100) : 4;
      int16_t mouthX = cx - (mouthW >> 1);
      fbFillRect(mouthX, mouthY, mouthW, 2, 0);
      for (int16_t fx = 0; fx < mouthW; fx += 2) {
        fbSetPixel(mouthX + fx, mouthY + ((fx & 3) == 0 ? 0 : 1), 1);
      }
    }
  }

  if (tier >= 3) {
    uint8_t phase = (uint8_t)((now >> 7) & 3UL);
    for (uint8_t i = 0; i < 4; i++) {
      int16_t span = (eh > 4) ? eh : 4;
      int16_t fy = ey + (((int16_t)i * 5 + (int16_t)phase * 3) % span);
      int16_t fx = (i & 1) == 0 ? (ex - 2) : (ex + ew + 1);
      fbFillRect(fx, fy, 1, 2, 1);
    }
    fbFillRect(cx - 1, ey + 1, 3, 2, 0);
    fbSetPixel(cx, ey + 1, 1);
  }

  if (tier >= 4) {
    fbFillRect(cx - 2, ey - 4, 5, 4, 0);
    fbFillRect(cx - 2, ey - 2, 5, 1, 1);
    fbFillRect(cx - 2, ey - 4, 1, 2, 1);
    fbFillRect(cx,     ey - 4, 1, 2, 1);
    fbFillRect(cx + 2, ey - 4, 1, 2, 1);
  }
}

static inline uint16_t mulU16U8Shift8(uint16_t a, uint16_t b) {
  if (b >= 256U) return a;
  uint8_t alo = (uint8_t)(a & 0xFFU);
  uint8_t ahi = (uint8_t)(a >> 8);
  uint8_t bu  = (uint8_t)b;
  return (uint16_t)((((uint16_t)alo * bu) >> 8) + ((uint16_t)ahi * bu));
}

static void renderWorld() {
  fbClear();

  if (shakeTimer > 0.0f) {
    drawOffX = (int8_t)random(-((int)shakeMag), (int)shakeMag + 1);
    drawOffY = (int8_t)random(-((int)shakeMag), (int)shakeMag + 1);
  } else {
    drawOffX = 0;
    drawOffY = 0;
  }

  // Plano de cámara calculado una sola vez por cuadro (FOV = PI/3)
  float cosDir = cosf(player.dir);
  float sinDir = sinf(player.dir);
  float planeX = -sinDir * CAMERA_PLANE_LEN;
  float planeY =  cosDir * CAMERA_PLANE_LEN;

  uint16_t posX_q8 = (uint16_t)lroundf(player.x * 256.0f);
  uint16_t posY_q8 = (uint16_t)lroundf(player.y * 256.0f);
  int16_t mapStartX = (int16_t)(posX_q8 >> 8);
  int16_t mapStartY = (int16_t)(posY_q8 >> 8);
  uint16_t fracX = posX_q8 & 0xFFU;
  uint16_t fracY = posY_q8 & 0xFFU;

  int16_t dirX_q8   = (int16_t)lroundf(cosDir * 256.0f);
  int16_t dirY_q8   = (int16_t)lroundf(sinDir * 256.0f);
  int16_t planeX_q8 = (int16_t)lroundf(planeX * 256.0f);
  int16_t planeY_q8 = (int16_t)lroundf(planeY * 256.0f);

  int32_t rdxNum  = ((int32_t)dirX_q8 << 7) - (int32_t)planeX_q8 * 126L;
  int32_t rdyNum  = ((int32_t)dirY_q8 << 7) - (int32_t)planeY_q8 * 126L;
  int32_t rdxStep = (int32_t)planeX_q8 << 2;
  int32_t rdyStep = (int32_t)planeY_q8 << 2;

  int16_t prevMapKey = -1;

  for (uint8_t ray = 0; ray < RAY_COUNT; ray++) {
    int16_t rdx = (int16_t)(rdxNum >> 7);
    int16_t rdy = (int16_t)(rdyNum >> 7);
    rdxNum += rdxStep;
    rdyNum += rdyStep;

    uint16_t absRx = (rdx < 0) ? (uint16_t)(-rdx) : (uint16_t)rdx;
    uint16_t absRy = (rdy < 0) ? (uint16_t)(-rdy) : (uint16_t)rdy;
    if (absRx > 304U) absRx = 304U;
    if (absRy > 304U) absRy = 304U;

    uint16_t deltaX = pgm_read_word(&INV_Q8[absRx]);
    uint16_t deltaY = pgm_read_word(&INV_Q8[absRy]);

    int16_t mapX = mapStartX;
    int16_t mapY = mapStartY;
    int8_t stepX, stepY;
    uint16_t sideDistX, sideDistY;

    if (rdx < 0) {
      stepX = -1;
      sideDistX = mulU16U8Shift8(deltaX, fracX);
    } else {
      stepX = 1;
      sideDistX = mulU16U8Shift8(deltaX, 256U - fracX);
    }
    if (rdy < 0) {
      stepY = -1;
      sideDistY = mulU16U8Shift8(deltaY, fracY);
    } else {
      stepY = 1;
      sideDistY = mulU16U8Shift8(deltaY, 256U - fracY);
    }

    uint8_t hit = 0;
    uint8_t side = 0;
    for (uint8_t steps = 0; steps < 24 && hit == 0; steps++) {
      if (sideDistX < sideDistY) {
        sideDistX += deltaX;
        mapX += stepX;
        side = 0;
      } else {
        sideDistY += deltaY;
        mapY += stepY;
        side = 1;
      }
      if (mapX < 0 || mapY < 0 || mapX >= MAP_W || mapY >= MAP_H) {
        hit = 1;
        break;
      }
      hit = mapGrid[mapY][mapX];
    }

    uint16_t perpQ8 = (side == 0) ? (sideDistX - deltaX) : (sideDistY - deltaY);
    if (perpQ8 < 26U) perpQ8 = 26U;
    zBuffer[ray] = perpQ8;

    uint16_t wh;
    if (perpQ8 <= 128U) {
      wh = 128U;
    } else if (perpQ8 <= 304U) {
      wh = pgm_read_word(&INV_Q8[perpQ8]) >> 2;
    } else {
      uint16_t k = (perpQ8 + 8U) >> 4;
      if (k > 304U) k = 304U;
      wh = pgm_read_word(&INV_Q8[k]) >> 6;
      if (wh < 2U) wh = 2U;
    }

    int16_t wy = (SCREEN_H - (int16_t)wh) / 2;
    int16_t yTop = wy + drawOffY;
    int16_t yBot = yTop + (int16_t)wh;

    int16_t mapKey = (int16_t)(((mapY & 0x1F) << 6) | ((mapX & 0x1F) << 1) | (int16_t)side);
    bool isCorner = (mapKey != prevMapKey);
    prevMapKey = mapKey;

    uint8_t shadeTier;
    if (side == 0) {
      shadeTier = (perpQ8 < 1229U) ? 2 : ((perpQ8 < 1920U) ? 1 : 0);
    } else {
      shadeTier = (perpQ8 < 666U) ? 2 : ((perpQ8 < 1357U) ? 1 : 0);
    }

    int16_t col0 = ((int16_t)ray << 1) + drawOffX;
    int16_t col1 = col0 + 1;

    uint8_t pat0 = 0;
    if (!isCorner) {
      if (shadeTier == 2)      pat0 = (col0 & 1) ? 0xAA : 0x55;
      else if (shadeTier == 1) pat0 = ((col0 & 3) == 0) ? 0x55 : (((col0 & 3) == 2) ? 0xAA : 0x00);
      else                     pat0 = ((col0 & 3) == 0) ? 0x11 : (((col0 & 3) == 2) ? 0x44 : 0x00);
    }

    uint8_t pat1;
    if (shadeTier == 2)      pat1 = (col1 & 1) ? 0xAA : 0x55;
    else if (shadeTier == 1) pat1 = ((col1 & 3) == 0) ? 0x55 : (((col1 & 3) == 2) ? 0xAA : 0x00);
    else                     pat1 = ((col1 & 3) == 0) ? 0x11 : (((col1 & 3) == 2) ? 0x44 : 0x00);

    fbDrawWallPair(col0, yTop, yBot, pat0, pat1);
  }

  // Proyección en espacio de cámara sin atan2f/cosf/tanf/hypotf por sprite
  RenderSprite sprites[MAX_ENEMIES + MAX_CHESTS];
  uint8_t spriteCount = 0;

  for (uint8_t i = 0; i < enemyCount; i++) {
    if (!enemies[i].alive) continue;
    float dx = enemies[i].x - player.x;
    float dy = enemies[i].y - player.y;
    float forward = dx * cosDir + dy * sinDir;
    if (forward <= 0.25f) continue;
    float side = -dx * sinDir + dy * cosDir;
    if (fabsf(side) > forward * 0.85f) continue;
    sprites[spriteCount++] = {0, i, forward, side};
  }
  for (uint8_t i = 0; i < chestCount; i++) {
    if (chests[i].opened) continue;
    float dx = chests[i].x - player.x;
    float dy = chests[i].y - player.y;
    float forward = dx * cosDir + dy * sinDir;
    if (forward <= 0.25f) continue;
    float side = -dx * sinDir + dy * cosDir;
    if (fabsf(side) > forward * 0.85f) continue;
    sprites[spriteCount++] = {1, i, forward, side};
  }

  // Ordenamiento por inserción (descendente por profundidad)
  for (uint8_t i = 1; i < spriteCount; i++) {
    RenderSprite key = sprites[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && sprites[j].forward < key.forward) {
      sprites[j + 1] = sprites[j];
      j--;
    }
    sprites[j + 1] = key;
  }

  unsigned long nowMs = millis();

  for (uint8_t i = 0; i < spriteCount; i++) {
    const RenderSprite& s = sprites[i];
    float perpDist = s.forward;
    if (perpDist < 0.2f) perpDist = 0.2f;
    uint16_t distQ8 = (uint16_t)(perpDist * 256.0f + 0.5f);

    float screenX = 64.0f + (s.side / (perpDist * CAMERA_PLANE_LEN)) * 64.0f;
    float scale = (s.kind == 1) ? 0.45f : (enemies[s.idx].isBoss ? 0.95f : 0.70f);
    float size = ((float)SCREEN_H / perpDist) * scale;
    if (size > (float)SCREEN_H) size = (float)SCREEN_H;

    int16_t centerCol = (int16_t)screenX;
    if (centerCol >= 0 && centerCol < SCREEN_W && distQ8 < zBuffer[centerCol >> 1]) {
      uint8_t sprIdx = (s.kind == 1) ? 3 : (enemies[s.idx].type % 3);
      SpriteDef def;
      memcpy_P(&def, &SPRITES[sprIdx], sizeof(SpriteDef));

      int16_t eh = (int16_t)size;
      if (eh < 4) eh = 4;
      int16_t ew = (int16_t)(((int32_t)eh * def.width) / def.height);
      if (ew < 4) ew = 4;

      int16_t ex = (int16_t)(screenX - (float)ew * 0.5f);
      int16_t ey = (s.kind == 1)
        ? (int16_t)((float)(SCREEN_H / 2) + size * 0.15f)
        : (int16_t)((SCREEN_H / 2) - (eh / 2));

      uint8_t evilTier = (s.kind == 0) ? (uint8_t)(floorNum / 5) : 0;
      bool cursedInvert = (evilTier >= 4) && (((nowMs >> 7) & 7UL) == 0UL);
      bool invertMode = (s.kind == 0) && (enemies[s.idx].hitFlash > 0.0f || cursedInvert);

      drawSpriteFast(def, ex, ey, ew, eh, distQ8, invertMode);

      if (evilTier >= 1) {
        drawEvilEnemyOverlays(ex, ey, ew, eh, evilTier, nowMs);
      }
    }
  }

  // Mira (+) invertida (XOR)
  fbFillRect(SCREEN_W / 2 - 2, SCREEN_H / 2, 5, 1, 2);
  fbFillRect(SCREEN_W / 2, SCREEN_H / 2 - 2, 1, 2, 2);
  fbFillRect(SCREEN_W / 2, SCREEN_H / 2 + 1, 1, 2, 2);

  // Arma en primer plano (baja al recargar, ensancha con extraShots)
  int16_t gunOffsetY = (player.reloadTimer > 0.0f) ? 5 : 0;
  uint8_t gunExtraW = (player.extraShots > 4) ? 4 : player.extraShots;
  int16_t gunW = 8 + (int16_t)gunExtraW;
  int16_t gunX = (SCREEN_W - gunW) / 2;
  fbFillRect(gunX - 1, SCREEN_H - 19 + gunOffsetY, gunW + 2, 11, 0);
  fbFillRect(gunX,     SCREEN_H - 18 + gunOffsetY, gunW,      9, 1);
  if (player.extraShots > 0) {
    fbFillRect(gunX + 1, SCREEN_H - 16 + gunOffsetY, gunW - 2, 1, 0);
  }
  if (shootFlash > 0.0f) {
    fbFillRect(SCREEN_W / 2 - 3 - (gunExtraW >> 1), SCREEN_H - 23, 6 + gunExtraW, 5, 0);
    fbFillRect(SCREEN_W / 2 - 2 - (gunExtraW >> 1), SCREEN_H - 22, 4 + gunExtraW, 4, 1);
  }

  // Minimapa compacto 2x
  if (showMap) {
    const int16_t ms = 2;
    const int16_t ox = 2, oy = 2;
    fbFillRect(ox - 1, oy - 1, MAP_W * ms + 2, MAP_H * ms + 2, 0);

    for (uint8_t y = 0; y < MAP_H; y++) {
      int16_t by = oy + (int16_t)y * ms;
      for (uint8_t x = 0; x < MAP_W; x++) {
        if (mapGrid[y][x] == 0) continue;
        int16_t bx = ox + (int16_t)x * ms;
        fbSetPixel(bx, by, 1);
        fbSetPixel(bx + 1, by + 1, 1);
      }
    }

    bool chestBlink = ((nowMs >> 9) & 1UL) == 0UL;
    for (uint8_t i = 0; i < chestCount; i++) {
      if (chests[i].opened) continue;
      int16_t cx = (int16_t)((float)ox + chests[i].x * (float)ms + 0.5f);
      int16_t cy = (int16_t)((float)oy + chests[i].y * (float)ms + 0.5f);
      fbFillRect(cx - 1, cy - 1, 3, 3, 0);
      if (chestBlink) fbSetPixel(cx, cy, 1);
    }

    bool enemyPulse = ((nowMs >> 8) & 1UL) == 0UL;
    for (uint8_t i = 0; i < enemyCount; i++) {
      if (!enemies[i].alive) continue;
      int16_t ex = (int16_t)((float)ox + enemies[i].x * (float)ms + 0.5f);
      int16_t ey = (int16_t)((float)oy + enemies[i].y * (float)ms + 0.5f);
      if (enemies[i].isBoss) {
        fbFillRect(ex - 2, ey - 2, 5, 5, 0);
        if (enemyPulse) {
          fbFillRect(ex - 1, ey, 3, 1, 1);
          fbFillRect(ex, ey - 1, 1, 3, 1);
        } else {
          fbSetPixel(ex - 1, ey - 1, 1);
          fbSetPixel(ex + 1, ey - 1, 1);
          fbSetPixel(ex, ey, 1);
          fbSetPixel(ex - 1, ey + 1, 1);
          fbSetPixel(ex + 1, ey + 1, 1);
        }
      } else {
        fbFillRect(ex - 1, ey - 1, 3, 3, 0);
        if (enemyPulse) fbFillRect(ex - 1, ey - 1, 2, 2, 1);
        else            fbSetPixel(ex, ey, 1);
      }
    }

    int16_t px = (int16_t)((float)ox + player.x * (float)ms + 0.5f);
    int16_t py = (int16_t)((float)oy + player.y * (float)ms + 0.5f);
    fbFillRect(px - 2, py - 2, 4, 4, 0);
    for (uint8_t r = 2; r <= 3; r++) {
      int16_t tx = (int16_t)((float)px + cosDir * (float)r);
      int16_t ty = (int16_t)((float)py + sinDir * (float)r);
      fbFillRect(tx - 1, ty - 1, 3, 3, 0);
    }
    fbFillRect(px - 1, py - 1, 2, 2, 1);
    for (uint8_t r = 2; r <= 3; r++) {
      int16_t tx = (int16_t)((float)px + cosDir * (float)r);
      int16_t ty = (int16_t)((float)py + sinDir * (float)r);
      fbSetPixel(tx, ty, 1);
    }
  }

  // Borde de daño
  if (damageFlash > 0.0f) {
    fbDrawRect(0, 0, SCREEN_W, SCREEN_H - 10, 1);
    fbDrawRect(1, 1, SCREEN_W - 2, SCREEN_H - 12, 1);
  }

  // Banner superior (piso / botín)
  if (bannerTimer > 0.0f) {
    int16_t bw = (int16_t)strlen(bannerText) * 4 + 6;
    int16_t bx = (SCREEN_W - bw) / 2;
    fbFillRect(bx, 3, bw, 9, 0);
    fbDrawRect(bx, 3, bw, 9, 1);
    drawPixelText(bannerText, bx + 3, 5, 1);
  }

  // Quitar shake para HUD fijo
  drawOffX = 0;
  drawOffY = 0;

  // Barra de EXP de 1 px sobre el HUD (caché para evitar división de 32 bits cada frame)
  static uint32_t lastExp = 0xFFFFFFFFUL;
  static uint32_t lastExpNext = 0;
  static int16_t cachedExpW = 0;
  if (player.exp != lastExp || player.expToNext != lastExpNext) {
    lastExp = player.exp;
    lastExpNext = player.expToNext;
    cachedExpW = (int16_t)((player.exp * (uint32_t)SCREEN_W) / player.expToNext);
    if (cachedExpW > SCREEN_W) cachedExpW = SCREEN_W;
  }
  fbFillRect(0, SCREEN_H - 10, SCREEN_W, 1, 0);
  if (cachedExpW > 0) fbFillRect(0, SCREEN_H - 10, cachedExpW, 1, 1);

  // Barra inferior HUD (cadenas en caché para evitar snprintf cada frame)
  fbFillRect(0, SCREEN_H - 9, SCREEN_W, 9, 0);

  static int16_t lastHp = -1;
  static uint8_t lastFloor = 0, lastMag = 255, lastMaxMag = 255;
  static bool lastReload = false;
  static char hudLeft[24] = "";
  bool reloading = (player.reloadTimer > 0.0f);
  if (player.hp != lastHp || floorNum != lastFloor || player.mag != lastMag ||
      player.maxMag != lastMaxMag || reloading != lastReload) {
    lastHp = player.hp;
    lastFloor = floorNum;
    lastMag = player.mag;
    lastMaxMag = player.maxMag;
    lastReload = reloading;
    char ammoBuf[10];
    if (reloading) snprintf(ammoBuf, sizeof(ammoBuf), "RLD");
    else           snprintf(ammoBuf, sizeof(ammoBuf), "%u/%u", player.mag, player.maxMag);
    snprintf(hudLeft, sizeof(hudLeft), "HP:%d F:%u A:%s", (int)player.hp, (unsigned)floorNum, ammoBuf);
  }
  drawPixelText(hudLeft, 3, SCREEN_H - 7, 1);

  static uint8_t lastExtra = 255, lastShield = 255;
  static char badges[16] = "";
  static int16_t badgesBw = 0;
  if (player.extraShots != lastExtra || player.hitShield != lastShield) {
    lastExtra = player.extraShots;
    lastShield = player.hitShield;
    if (player.extraShots > 0 && player.hitShield > 0) {
      snprintf(badges, sizeof(badges), "+%uS SH:%u", player.extraShots, player.hitShield);
    } else if (player.extraShots > 0) {
      snprintf(badges, sizeof(badges), "+%uS", player.extraShots);
    } else if (player.hitShield > 0) {
      snprintf(badges, sizeof(badges), "SH:%u", player.hitShield);
    } else {
      badges[0] = '\0';
    }
    badgesBw = (int16_t)strlen(badges) * 4;
  }
  if (badges[0] != '\0') {
    drawPixelText(badges, SCREEN_W - 3 - badgesBw, SCREEN_H - 7, 1);
  }
}

// ============================================================================
// PANTALLAS DE MENÚ, TIENDA, LEVEL UP Y GAME OVER
// ============================================================================
static void renderMenu() {
  drawOffX = 0;
  drawOffY = 0;
  fbClear();

  drawPixelText("OLED-DOOM", 46, 4, 1);
  char coinStr[20];
  snprintf(coinStr, sizeof(coinStr), "COINS:%lu", (unsigned long)meta.coins);
  int16_t cw = (int16_t)strlen(coinStr) * 4;
  drawPixelText(coinStr, (SCREEN_W - cw) / 2, 12, 1);

  const char* opts[3];
  opts[0] = "PLAY";
  opts[1] = "SHOP";
  opts[2] = meta.soundOn ? "SFX:ON" : "SFX:OFF";

  for (uint8_t i = 0; i < 3; i++) {
    int16_t y = 21 + (int16_t)i * 11;
    bool sel = (i == menuIndex);
    fbFillRect(40, y, 48, 9, sel ? 1 : 0);
    fbDrawRect(40, y, 48, 9, 1);
    int16_t tw = (int16_t)strlen(opts[i]) * 4;
    drawPixelText(opts[i], 40 + (48 - tw) / 2, y + 2, sel ? 0 : 1);
  }
  drawPixelText("Y:SEL  SW:OK", 38, 57, 1);
}

static void renderShop() {
  drawOffX = 0;
  drawOffY = 0;
  fbClear();

  char hdr[24];
  snprintf(hdr, sizeof(hdr), "SHOP  C:%lu", (unsigned long)meta.coins);
  drawPixelText(hdr, 4, 3, 1);

  for (uint8_t i = 0; i < 4; i++) {
    uint8_t lvl = (i == 0) ? meta.hpLvl : (i == 1) ? meta.dmgLvl : (i == 2) ? meta.spdLvl : meta.magLvl;
    uint32_t cost = (uint32_t)SHOP_ITEMS[i].baseCost * (uint32_t)(lvl + 1U);
    int16_t y = 12 + (int16_t)i * 9;
    bool sel = (i == shopIndex);

    if (sel) fbFillRect(2, y, 124, 8, 1);
    uint8_t fg = sel ? 0 : 1;

    char leftStr[20];
    char costStr[12];
    snprintf(leftStr, sizeof(leftStr), "%s L%u", SHOP_ITEMS[i].label, (unsigned)lvl);
    snprintf(costStr, sizeof(costStr), "%luC", (unsigned long)cost);
    drawPixelText(leftStr, 4, y + 1, fg);
    drawPixelText(costStr, 96, y + 1, fg);
  }

  int16_t backY = 50;
  bool backSel = (shopIndex == 4);
  if (backSel) fbFillRect(42, backY, 44, 8, 1);
  drawPixelText("BACK", 56, backY + 1, backSel ? 0 : 1);
}

static void renderLevelUp() {
  drawOffX = 0;
  drawOffY = 0;
  fbClear();

  char hdr[24];
  snprintf(hdr, sizeof(hdr), "LVL %u - PICK 1", (unsigned)player.level);
  drawPixelText(hdr, 32, 3, 1);

  const int16_t cardW = 38;
  const int16_t cardH = 38;
  const int16_t gap = 4;
  const int16_t startX = 3;
  const int16_t y = 12;

  for (uint8_t i = 0; i < 3; i++) {
    int16_t x = startX + (int16_t)i * (cardW + gap);
    const UpgradeCardDef& card = UPGRADE_CARDS[levelUpCards[i]];
    bool sel = (i == selectedCard);

    fbFillRect(x, y, cardW, cardH, sel ? 1 : 0);
    fbDrawRect(x, y, cardW, cardH, 1);

    uint8_t fg = sel ? 0 : 1;
    int16_t w1 = (int16_t)strlen(card.l1) * 4;
    int16_t w2 = (int16_t)strlen(card.l2) * 4;
    drawPixelText(card.l1, x + (cardW - w1) / 2, y + 10, fg);
    drawPixelText(card.l2, x + (cardW - w2) / 2, y + 22, fg);
  }

  if (lockTimer > 0.0f) {
    drawRadialLock(64, 57, 5, lockTimer / 2.0f);
  } else {
    drawPixelText("X:MOVE  SW:OK", 36, 56, 1);
  }
}

static void renderGameOver() {
  drawOffX = 0;
  drawOffY = 0;
  fbClear();

  drawPixelText("GAME OVER", 46, 6, 1);
  char stats[28];
  snprintf(stats, sizeof(stats), "F:%u S:%lu +%luC", (unsigned)floorNum, (unsigned long)score, (unsigned long)score);
  int16_t sw = (int16_t)strlen(stats) * 4;
  drawPixelText(stats, (SCREEN_W - sw) / 2, 16, 1);

  if (lockTimer > 0.0f) {
    drawPixelText("WAIT...", 50, 32, 1);
    drawRadialLock(64, 48, 8, lockTimer / 2.0f);
  } else {
    const char* opts[2] = {"PLAY", "MENU"};
    for (uint8_t i = 0; i < 2; i++) {
      int16_t y = 28 + (int16_t)i * 13;
      bool sel = (i == gameOverIndex);
      fbFillRect(40, y, 48, 10, sel ? 1 : 0);
      fbDrawRect(40, y, 48, 10, 1);
      drawPixelText(opts[i], 56, y + 2, sel ? 0 : 1);
    }
    drawPixelText("Y:SEL  SW:OK", 38, 57, 1);
  }
}

// ============================================================================
// SETUP Y LOOP PRINCIPAL
// ============================================================================
void setup() {
  pinMode(PIN_SW, INPUT_PULLUP);
  pinMode(PIN_BUZZER, OUTPUT);
  noTone(PIN_BUZZER);

  // Semilla pseudoaleatoria usando pines analógicos flotantes
  randomSeed((unsigned long)analogRead(A7) ^ ((unsigned long)analogRead(A6) << 10) ^ micros());

  // Autocalibración del centro del joystick KY-023 en reposo
  int32_t sumX = 0, sumY = 0;
  for (uint8_t i = 0; i < 8; i++) {
    sumX += analogRead(PIN_VRX);
    sumY += analogRead(PIN_VRY);
    delay(4);
  }
  int16_t avgX = (int16_t)(sumX / 8);
  int16_t avgY = (int16_t)(sumY / 8);
  joyCenterX = (avgX >= 400 && avgX <= 624) ? avgX : 512;
  joyCenterY = (avgY >= 400 && avgY <= 624) ? avgY : 512;

  loadMeta();
  oledInit();
  fbClear();
  oledFlush();

  generateFloorMap(1);
  playSound(SND_MENU_ON);
  lastFrameMs = millis();
}

void loop() {
  unsigned long now = millis();
  float dt = (float)(now - lastFrameMs) / 1000.0f;
  lastFrameMs = now;
  if (dt > 0.10f) dt = 0.10f;
  if (dt < 0.001f) dt = 0.001f;

  updateBuzzer();
  updateGame(dt);

  if (gameState == STATE_MENU)          renderMenu();
  else if (gameState == STATE_SHOP)     renderShop();
  else if (gameState == STATE_PLAYING)  renderWorld();
  else if (gameState == STATE_LEVEL_UP) renderLevelUp();
  else                                  renderGameOver();

  oledFlush();
}
