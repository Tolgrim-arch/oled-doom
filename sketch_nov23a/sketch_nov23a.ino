/*
 * DOOM-Style Controller & Passive Piezo Buzzer for Arduino Mega 2560 / UNO / Nano
 * Hardware:
 *  - KY-023: VRx -> A0, VRy -> A1, SW -> D10, +5V -> 5V, GND -> GND
 *  - Passive Buzzer: + -> D8, - -> GND
 *
 * Protocol (115200 baud):
 *  TX: "x,y,sw\n" (e.g. "512,508,1\n" where sw=0 means pressed)
 *  RX: "SND:<CODE>\n" (MENU_ON, MENU_OFF, STOP, SHOOT, SHOTGUN, SMG, RAIL,
 *                      PLASMA, HELL, RELOAD, HIT, DMG, SHIELD, CHEST,
 *                      LVLUP, MOVE, SELECT, DENY, WALL, FLOOR, OVER)
 */

#include <avr/pgmspace.h>
#include <string.h>

const int PIN_VRX    = A0;
const int PIN_VRY    = A1;
const int PIN_SW     = 10;
const int PIN_BUZZER = 8;

struct Note {
  uint16_t freq; // 0 = rest
  uint16_t dur;  // milliseconds
};

// Dark DOOM-inspired main menu riff (E1M1 cadence adapted for piezo)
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

const Note* activeSeq = nullptr;
uint8_t activeLen = 0;
uint8_t activeIdx = 0;
unsigned long noteStartMs = 0;
uint16_t noteDurMs = 0;
bool activeIsLoop = false;
bool menuMusicActive = false;

char rxBuf[24];
uint8_t rxPos = 0;

unsigned long lastSend = 0;
const unsigned long SEND_INTERVAL_MS = 25; // 40 Hz

void startSequence(const Note* seq, uint8_t len, bool loopSeq) {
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

void handleSerialCommand(const char* cmd) {
  if (strncmp(cmd, "SND:", 4) != 0) return;
  const char* code = cmd + 4;

  if (strcmp(code, "STOP") == 0) {
    menuMusicActive = false;
    stopBuzzer();
  } else if (strcmp(code, "MENU_ON") == 0) {
    menuMusicActive = true;
    startSequence(SEQ_MENU, ARR_LEN(SEQ_MENU), true);
  } else if (strcmp(code, "MENU_OFF") == 0) {
    menuMusicActive = false;
    if (activeIsLoop) stopBuzzer();
  } else if (strcmp(code, "SHOOT") == 0) {
    startSequence(SEQ_SHOOT, ARR_LEN(SEQ_SHOOT), false);
  } else if (strcmp(code, "SHOTGUN") == 0) {
    startSequence(SEQ_SHOTGUN, ARR_LEN(SEQ_SHOTGUN), false);
  } else if (strcmp(code, "SMG") == 0) {
    startSequence(SEQ_SMG, ARR_LEN(SEQ_SMG), false);
  } else if (strcmp(code, "RAIL") == 0) {
    startSequence(SEQ_RAIL, ARR_LEN(SEQ_RAIL), false);
  } else if (strcmp(code, "PLASMA") == 0) {
    startSequence(SEQ_PLASMA, ARR_LEN(SEQ_PLASMA), false);
  } else if (strcmp(code, "HELL") == 0) {
    startSequence(SEQ_HELL, ARR_LEN(SEQ_HELL), false);
  } else if (strcmp(code, "RELOAD") == 0) {
    startSequence(SEQ_RELOAD, ARR_LEN(SEQ_RELOAD), false);
  } else if (strcmp(code, "HIT") == 0) {
    startSequence(SEQ_HIT, ARR_LEN(SEQ_HIT), false);
  } else if (strcmp(code, "DMG") == 0) {
    startSequence(SEQ_DMG, ARR_LEN(SEQ_DMG), false);
  } else if (strcmp(code, "SHIELD") == 0) {
    startSequence(SEQ_SHIELD, ARR_LEN(SEQ_SHIELD), false);
  } else if (strcmp(code, "CHEST") == 0) {
    startSequence(SEQ_CHEST, ARR_LEN(SEQ_CHEST), false);
  } else if (strcmp(code, "LVLUP") == 0) {
    startSequence(SEQ_LVLUP, ARR_LEN(SEQ_LVLUP), false);
  } else if (strcmp(code, "MOVE") == 0) {
    startSequence(SEQ_MOVE, ARR_LEN(SEQ_MOVE), false);
  } else if (strcmp(code, "SELECT") == 0) {
    startSequence(SEQ_SELECT, ARR_LEN(SEQ_SELECT), false);
  } else if (strcmp(code, "DENY") == 0) {
    startSequence(SEQ_DENY, ARR_LEN(SEQ_DENY), false);
  } else if (strcmp(code, "WALL") == 0) {
    startSequence(SEQ_WALL, ARR_LEN(SEQ_WALL), false);
  } else if (strcmp(code, "FLOOR") == 0) {
    startSequence(SEQ_FLOOR, ARR_LEN(SEQ_FLOOR), false);
  } else if (strcmp(code, "OVER") == 0) {
    startSequence(SEQ_OVER, ARR_LEN(SEQ_OVER), false);
  }
}

void pollSerialRx() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      rxBuf[rxPos] = '\0';
      if (rxPos > 0) handleSerialCommand(rxBuf);
      rxPos = 0;
    } else if (rxPos < sizeof(rxBuf) - 1) {
      rxBuf[rxPos++] = c;
    }
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_SW, INPUT_PULLUP);
  pinMode(PIN_BUZZER, OUTPUT);
  noTone(PIN_BUZZER);
}

void loop() {
  pollSerialRx();
  updateBuzzer();

  unsigned long now = millis();
  if (now - lastSend >= SEND_INTERVAL_MS) {
    lastSend = now;

    int x  = analogRead(PIN_VRX);
    int y  = analogRead(PIN_VRY);
    int sw = digitalRead(PIN_SW); // 0 = presionado, 1 = suelto

    Serial.print(x);
    Serial.print(',');
    Serial.print(y);
    Serial.print(',');
    Serial.println(sw);
  }
}
