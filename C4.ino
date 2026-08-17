//Libraries
#include <Keypad.h>//https://github.com/Chris--A/Keypad
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <stdlib.h>
#include <EEPROM.h>

//Constants
#define ROWS 4
#define COLS 4
#define MAX_PIN_LEN 8
#define LCD_COLS 16
#define LCD_ROWS 2
#define BLINK_CYCLE_MAX_MS 5000      // default ms between blinks, right after arming (slow)
#define BLINK_CYCLE_MIN_MS 200       // default ms between blinks, right before zero (fast/solid)
#define BLINK_ON_MS 200              // default how long the LED/buzzer stay on within each cycle
#define BUZZER_PIN 11
#define LED2_PIN 10                  // second LED, wired in parallel with LED_BUILTIN
#define CONFIG_HOLD_MS 3000          // how long 'C' must be held on PIN_ENTRY to enter config mode
#define BOOT_SPLASH_MS 1800          // how long the MakeLab logo splash shows after power-on
#define CONFIG_FIELD_COUNT 12
#define EEPROM_ADDR 0
#define EEPROM_MAGIC 0xC8            // bump this if ConfigData's layout/field meaning ever changes
                                      // (0xC5: allowOverride became a 4-value OverrideMode, was 0/1 before)
                                      // (0xC6: notifyMode became a 4-value NONE/LED/BUZZER/ALL, was LED/BUZZER/BOTH before)
                                      // (0xC7: defaultTimerS became long (HH:MM:SS), was int (MM:SS) before)
                                      // (0xC8: added explosionS + blinkCycleMaxMs/blinkCycleMinMs/blinkOnMs as
                                      //  configurable fields; were EXPLOSION_BUZZER_MS/LED_BLINK_* constants before)

enum GameState : byte {
  PIN_ENTRY  = 0,
  TIME_ENTRY = 1,
  ARMED      = 2,
  EXPLODED   = 3,
  DISARMED   = 4,
  CONFIG     = 5
};

enum OperationMode : byte {
  MODE_PIN   = 0,  // disarm by typing the PIN and pressing #
  MODE_PRESS = 1,  // disarm by holding # for a configured duration
  MODE_MATH  = 2   // disarm by solving a configured number of equations
};

enum NotifyMode : byte {
  NOTIFY_NONE   = 0,  // no alert output at all
  NOTIFY_LED    = 1,  // LED_BUILTIN + LED2_PIN only
  NOTIFY_BUZZER = 2,  // BUZZER_PIN only
  NOTIFY_ALL    = 3   // both LEDs and buzzer
};

enum OverrideMode : byte {
  OVERRIDE_ALL   = 0,  // PIN/EQ/PressDur and Timer are both overridable each round
  OVERRIDE_TIME  = 1,  // only the Timer is overridable; PIN/EQ/PressDur is locked to the default
  OVERRIDE_PIN   = 2,  // only PIN/EQ/PressDur is overridable; Timer is locked to the default
  OVERRIDE_NONE  = 3   // neither is overridable: both screens are pre-filled and read-only
};

//Parameters
const char kp4x4Keys[ROWS][COLS] = {{'1', '4', '7', '*'}, {'2', '5', '8', '0'}, {'3', '6', '9', '#'}, {'A', 'B', 'C', 'D'}};
byte rowKp4x4Pin[4] = {9, 8, 7, 6};
byte colKp4x4Pin[4] = {5, 4, 3, 2};

//Persisted config (survives power loss via EEPROM)
struct ConfigData {
  byte magic;
  byte operationMode;
  byte penaltyS;                     // seconds shaved off the countdown per failed disarm attempt
  byte notifyMode;
  char defaultPin[MAX_PIN_LEN + 1];
  int  defaultPressS;
  byte defaultEqCount;
  long defaultTimerS;
  byte allowOverride;                // OverrideMode: which of PIN/EQ/PressDur and Timer the player may retype each round
  byte explosionS;                   // seconds the buzzer/LEDs stay on after the bomb explodes
  unsigned int blinkCycleMaxMs;      // ms between blinks, right after arming (slow)
  unsigned int blinkCycleMinMs;      // ms between blinks, right before zero (fast/solid)
  unsigned int blinkOnMs;            // how long the LED/buzzer stay on within each blink cycle
};
ConfigData cfg;

//Variables
Keypad kp4x4 = Keypad(makeKeymap(kp4x4Keys), rowKp4x4Pin, colKp4x4Pin, ROWS, COLS);
LiquidCrystal_I2C lcd(0x27, LCD_COLS, LCD_ROWS);

char pin[MAX_PIN_LEN + 1]           = "";  // confirmed PIN (string, preserves leading zeros)
char pinBuffer[MAX_PIN_LEN + 1]     = "";  // in-progress PIN entry; also reused as scratch by CONFIG fields
byte pinLen = 0;

char attemptBuffer[MAX_PIN_LEN + 1] = "";  // in-progress disarm attempt / MATH answer
byte attemptLen = 0;

byte timeDigits[6]  = {0, 0, 0, 0, 0, 0};  // rolling HHMMSS shift register; also reused by the CONFIG timer field
byte timeDigitCount = 0;             // 0..6, only used to detect "nothing typed yet"

long countdown = -1;             // seconds remaining; -1 = unset
long armedTotalSeconds = 0;      // countdown value at the moment of arming (blink-speed reference)
long displayedCountdown = -2;    // last value painted to LCD

byte gameState = PIN_ENTRY;     // drives all branching
int state = 0;                  // kept per spec: 0 normally, 1 while armed.
                                 // Duplicates (gameState == ARMED) -- every future arm/disarm
                                 // transition MUST set both, or loop()'s LED-blink gate
                                 // silently desyncs from gameState.

bool pinEntryLocked = false;    // true unless cfg.allowOverride is OVERRIDE_PIN/OVERRIDE_ALL: PIN screen shown but read-only
bool timeEntryLocked = false;   // true unless cfg.allowOverride is OVERRIDE_TIME/OVERRIDE_ALL: time screen shown but read-only
bool entryFieldTouched = false; // false = PIN/time buffer holds the pre-filled default; first digit clears it

unsigned long lastTickMillis = 0;

bool ledState = false;
unsigned long ledCycleStartMillis = 0;
unsigned long blinkCycleMs = BLINK_CYCLE_MAX_MS;  // cached by updateBlinkCycleMs(); tickLedBlink() runs every loop() so this avoids a 32-bit divide on every pass

bool explosionBuzzerActive = false;
unsigned long explosionBuzzerStartMillis = 0;

unsigned long requiredPressMs = 3000;      // MODE_PRESS: hold duration required to disarm, this round
bool disarmPressActive = false;            // MODE_PRESS: '#' currently being held for a disarm attempt
unsigned long disarmPressStartMillis = 0;

byte requiredEqCount = 1;   // MODE_MATH: equations to solve in a row to disarm, this round
byte eqSolvedCount = 0;     // MODE_MATH: equations solved so far this attempt
int eqA = 0, eqB = 0, eqAnswer = 0;
char eqOp = '+';

//CONFIG mode: uncommitted copies of every setting, edited field-by-field until saved
enum ConfigPhase : byte { CONFIG_INTRO = 0, CONFIG_FIELD = 1, CONFIG_CONFIRM = 2, CONFIG_FACTORY_CONFIRM = 3 };

// Field order shown on the CONFIG_FIELD screens; referenced by index in the four switches that
// load/draw/edit/commit a field (loadCurrentConfigFieldBuffer, drawConfigFieldScreen,
// handleConfigKey, commitCurrentConfigField). Keep all four in sync if this order ever changes.
enum ConfigField : byte {
  FIELD_MODE             = 0,
  FIELD_PENALTY_S        = 1,
  FIELD_NOTIFY           = 2,
  FIELD_DEFAULT_PIN      = 3,
  FIELD_DEFAULT_PRESS_S  = 4,
  FIELD_DEFAULT_EQ_COUNT = 5,
  FIELD_DEFAULT_TIMER_S  = 6,
  FIELD_ALLOW_OVERRIDE   = 7,
  FIELD_EXPLOSION_S      = 8,
  FIELD_BLINK_MAX_MS     = 9,
  FIELD_BLINK_MIN_MS     = 10,
  FIELD_BLINK_ON_MS      = 11
};
byte configPhase = CONFIG_INTRO;
byte configFieldIndex = 0;
bool configFieldTouched = false;  // false = buffer holds the pre-filled current value; first digit clears it
byte pendingOperationMode  = MODE_PIN;
byte pendingPenaltyS       = 5;
byte pendingNotifyMode     = NOTIFY_ALL;
char pendingDefaultPin[MAX_PIN_LEN + 1] = "";
int  pendingDefaultPressS  = 3;
byte pendingDefaultEqCount = 1;
long pendingDefaultTimerS  = 0;
byte pendingAllowOverride  = OVERRIDE_ALL;
byte pendingExplosionS         = 5;
unsigned int pendingBlinkCycleMaxMs = BLINK_CYCLE_MAX_MS;
unsigned int pendingBlinkCycleMinMs = BLINK_CYCLE_MIN_MS;
unsigned int pendingBlinkOnMs       = BLINK_ON_MS;

void setup() {
  //Init Serial USB
  Serial.begin(9600);
  Serial.println(F("Initialize System"));

  //Init LCD
  lcd.init();
  lcd.backlight();
  drawBootSplashScreen();

  //Init alert outputs
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(LED2_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  //Init keypad long-press detection (used to enter config mode by holding 'C')
  kp4x4.setHoldTime(CONFIG_HOLD_MS);

  //Seed RNG for MODE_MATH equations from an unused floating analog pin
  randomSeed(analogRead(A0));

  loadConfig();
  setAlertOutputs(false);
  resetGameToStart();
}

void loop() {
  kp4x4.getKeys();
  for (byte i = 0; i < LIST_MAX; i++) {
    if (kp4x4.key[i].kchar == NO_KEY || !kp4x4.key[i].stateChanged) continue;
    handleKeyStateChange(kp4x4.key[i].kchar, kp4x4.key[i].kstate);
  }

  if (gameState == ARMED) {
    tickCountdownIfArmed();
  }

  if (gameState == ARMED && cfg.operationMode == MODE_PRESS && disarmPressActive) {
    if (millis() - disarmPressStartMillis >= requiredPressMs) {
      disarmPressActive = false;
      enterDisarmedState();
    }
  }

  if (state == 1) {
    tickLedBlink();
  } else if (ledState) {
    ledState = false;
    setAlertOutputs(false);
  }

  if (explosionBuzzerActive) {
    tickExplosionBuzzer();
  }
}

//// Config storage (EEPROM) ////

void seedDefaultConfig() {
  cfg.magic = EEPROM_MAGIC;
  cfg.operationMode = MODE_PIN;
  cfg.penaltyS = 5;
  cfg.notifyMode = NOTIFY_ALL;
  cfg.defaultPin[0] = '\0';
  cfg.defaultPressS = 3;
  cfg.defaultEqCount = 1;
  cfg.defaultTimerS = 0;
  cfg.allowOverride = OVERRIDE_ALL;
  cfg.explosionS = 5;
  cfg.blinkCycleMaxMs = BLINK_CYCLE_MAX_MS;
  cfg.blinkCycleMinMs = BLINK_CYCLE_MIN_MS;
  cfg.blinkOnMs = BLINK_ON_MS;
  EEPROM.put(EEPROM_ADDR, cfg);
}

void loadConfig() {
  EEPROM.get(EEPROM_ADDR, cfg);
  if (cfg.magic == EEPROM_MAGIC) return;
  seedDefaultConfig();  // first boot / uninitialized EEPROM: seed sane defaults and persist them
}

void saveConfig() {
  cfg.operationMode  = pendingOperationMode;
  cfg.penaltyS       = pendingPenaltyS;
  cfg.notifyMode     = pendingNotifyMode;
  strcpy(cfg.defaultPin, pendingDefaultPin);
  cfg.defaultPressS  = pendingDefaultPressS;
  cfg.defaultEqCount = pendingDefaultEqCount;
  cfg.defaultTimerS  = pendingDefaultTimerS;
  cfg.allowOverride  = pendingAllowOverride;
  cfg.explosionS       = pendingExplosionS;
  cfg.blinkCycleMaxMs  = pendingBlinkCycleMaxMs;
  cfg.blinkCycleMinMs  = pendingBlinkCycleMinMs;
  cfg.blinkOnMs        = pendingBlinkOnMs;
  cfg.magic = EEPROM_MAGIC;
  EEPROM.put(EEPROM_ADDR, cfg);
}

//// Alert outputs (LED_BUILTIN + LED2_PIN + BUZZER_PIN, routed by cfg.notifyMode) ////

void setAlertOutputs(bool on) {
  bool ledOn    = on && (cfg.notifyMode == NOTIFY_LED    || cfg.notifyMode == NOTIFY_ALL);
  bool buzzerOn = on && (cfg.notifyMode == NOTIFY_BUZZER || cfg.notifyMode == NOTIFY_ALL);
  digitalWrite(LED_BUILTIN, ledOn ? HIGH : LOW);
  digitalWrite(LED2_PIN, ledOn ? HIGH : LOW);
  digitalWrite(BUZZER_PIN, buzzerOn ? HIGH : LOW);
}

// Recomputes blinkCycleMs from the current countdown. Only needs calling when countdown changes
// (once per second, or on a failed-disarm penalty) -- not from tickLedBlink()'s every-loop() tick,
// since the 32-bit divide below is expensive on AVR's divider-less ALU and the result is otherwise
// unchanged between ticks.
void updateBlinkCycleMs() {
  if (armedTotalSeconds <= 0) {
    blinkCycleMs = (unsigned long)cfg.blinkCycleMaxMs;
    return;
  }
  long remaining = countdown;
  if (remaining < 0) remaining = 0;
  if (remaining > armedTotalSeconds) remaining = armedTotalSeconds;
  // remaining == armedTotalSeconds (just armed) -> MAX cycle (slow); remaining == 0 (about to explode) -> MIN cycle (fast)
  long span = (long)cfg.blinkCycleMaxMs - (long)cfg.blinkCycleMinMs;
  blinkCycleMs = (unsigned long)((long)cfg.blinkCycleMinMs + span * remaining / armedTotalSeconds);
}

void tickLedBlink() {
  unsigned long now = millis();
  unsigned long elapsed = now - ledCycleStartMillis;
  if (elapsed >= blinkCycleMs) {
    ledCycleStartMillis += blinkCycleMs;
    elapsed = now - ledCycleStartMillis;
  }
  bool shouldBeOn = elapsed < cfg.blinkOnMs;
  if (shouldBeOn != ledState) {
    ledState = shouldBeOn;
    setAlertOutputs(ledState);
  }
}

void tickExplosionBuzzer() {
  if (millis() - explosionBuzzerStartMillis >= (unsigned long)cfg.explosionS * 1000UL) {
    setAlertOutputs(false);
    explosionBuzzerActive = false;
  }
}

//// Key dispatch ////

void handleKeyStateChange(char key, KeyState kstate) {
  if (kstate == HOLD) {
    handleKeyHold(key);
    return;
  }

  // 'A'/'B' are usable in CONFIG mode (see handleConfigKey); 'C' is reserved for the config-entry
  // hold gesture and 'D' is unused, so both stay dead on short-press/release.
  if (key == 'C' || key == 'D') return;

  if (kstate == PRESSED) {
    handleKey(key);
  } else if (kstate == RELEASED) {
    handleKeyRelease(key);
  }
}

void handleKeyHold(char key) {
  // 'C' is otherwise a dead key, so this works the same whether allowOverride is on or off:
  // unlike '#', it never gets consumed as a short-press confirm by the PIN/time entry screens.
  if (gameState == PIN_ENTRY && key == 'C') {
    enterConfigState();
  } else if (gameState == CONFIG && configPhase == CONFIG_INTRO && key == 'D') {
    // 'D' is otherwise a dead key too; this is a deliberately hidden, hold-gated escape hatch.
    configPhase = CONFIG_FACTORY_CONFIRM;
    drawConfigFactoryConfirmScreen();
  }
}

void handleKeyRelease(char key) {
  // MODE_PRESS: releasing '#' before the required hold duration is a failed disarm attempt
  if (gameState == ARMED && cfg.operationMode == MODE_PRESS && key == '#' && disarmPressActive) {
    disarmPressActive = false;
    applyFailedDisarmPenalty();
  }
}

void handleKey(char key) {
  switch (gameState) {
    case PIN_ENTRY:
      handlePinEntryKey(key);
      break;
    case TIME_ENTRY:
      handleTimeEntryKey(key);
      break;
    case ARMED:
      handleArmedKey(key);
      break;
    case EXPLODED:
    case DISARMED:
      handleEndScreenKey(key);
      break;
    case CONFIG:
      handleConfigKey(key);
      break;
  }
}

void handleConfigKey(char key) {
  if (configPhase == CONFIG_INTRO) {
    if (key == '#') {
      configPhase = CONFIG_FIELD;
      configFieldIndex = 0;
      loadCurrentConfigFieldBuffer();
      drawConfigFieldScreen();
    } else if (key == '*') {
      Serial.println(F("Config discarded"));
      showConfigResultSplash(F("Discarded!"));
      resetGameToStart();
    }
    return;
  }

  if (configPhase == CONFIG_CONFIRM) {
    if (key == '#') {
      saveConfig();
      Serial.println(F("Config saved"));
      showConfigResultSplash(F("Saved!"));
      resetGameToStart();
    } else if (key == '*') {
      configPhase = CONFIG_FIELD;
      configFieldIndex = CONFIG_FIELD_COUNT - 1;
      loadCurrentConfigFieldBuffer();
      drawConfigFieldScreen();
    } else if (key == '0') {
      Serial.println(F("Config discarded"));
      showConfigResultSplash(F("Discarded!"));
      resetGameToStart();
    }
    // any other key is ignored: only #/*/0 do anything on this screen
    return;
  }

  if (configPhase == CONFIG_FACTORY_CONFIRM) {
    if (key == '#') {
      seedDefaultConfig();
      Serial.println(F("Config factory reset"));
      showConfigResultSplash(F("Reset!"));
      resetGameToStart();
    } else {  // anything but '#' cancels — no accidental factory resets
      configPhase = CONFIG_INTRO;
      drawConfigIntroScreen();
    }
    return;
  }

  // configPhase == CONFIG_FIELD: short #/* navigate fields
  if (key == '*') {
    if (configFieldIndex > 0) {
      configFieldIndex--;
      loadCurrentConfigFieldBuffer();
      drawConfigFieldScreen();
    } else {
      configPhase = CONFIG_INTRO;
      drawConfigIntroScreen();
    }
    return;
  }
  if (key == '#') {
    commitCurrentConfigField();
    if (configFieldIndex < CONFIG_FIELD_COUNT - 1) {
      configFieldIndex++;
      loadCurrentConfigFieldBuffer();
      drawConfigFieldScreen();
    } else {
      configPhase = CONFIG_CONFIRM;
      drawConfigConfirmScreen();
    }
    return;
  }

  switch (configFieldIndex) {
    case FIELD_MODE:  // Mode
      if (key == '1') pendingOperationMode = MODE_PIN;
      else if (key == '2') pendingOperationMode = MODE_PRESS;
      else if (key == '3') pendingOperationMode = MODE_MATH;
      else if (key == 'A') pendingOperationMode = (pendingOperationMode + 2) % 3;  // previous
      else if (key == 'B') pendingOperationMode = (pendingOperationMode + 1) % 3;  // next
      else break;
      updateConfigFieldValueField();
      break;
    case FIELD_NOTIFY:  // Notify
      if (key == '1') pendingNotifyMode = NOTIFY_NONE;
      else if (key == '2') pendingNotifyMode = NOTIFY_LED;
      else if (key == '3') pendingNotifyMode = NOTIFY_BUZZER;
      else if (key == '4') pendingNotifyMode = NOTIFY_ALL;
      else if (key == 'A') pendingNotifyMode = (pendingNotifyMode + 3) % 4;  // previous
      else if (key == 'B') pendingNotifyMode = (pendingNotifyMode + 1) % 4;  // next
      else break;
      updateConfigFieldValueField();
      break;
    case FIELD_ALLOW_OVERRIDE:  // Allow override
      if (key == '1') pendingAllowOverride = OVERRIDE_ALL;
      else if (key == '2') pendingAllowOverride = OVERRIDE_TIME;
      else if (key == '3') pendingAllowOverride = OVERRIDE_PIN;
      else if (key == '4') pendingAllowOverride = OVERRIDE_NONE;
      else if (key == 'A') pendingAllowOverride = (pendingAllowOverride + 3) % 4;  // previous
      else if (key == 'B') pendingAllowOverride = (pendingAllowOverride + 1) % 4;  // next
      else break;
      updateConfigFieldValueField();
      break;
    case FIELD_PENALTY_S:  // Fail penalty (s)
    case FIELD_DEFAULT_PIN:  // Default PIN
    case FIELD_DEFAULT_PRESS_S:  // Default press duration (s)
    case FIELD_DEFAULT_EQ_COUNT:  // Default EQ count
    case FIELD_EXPLOSION_S:  // Explosion buzzer duration (s)
    case FIELD_BLINK_MAX_MS:  // Blink cycle, slow/just-armed (ms)
    case FIELD_BLINK_MIN_MS:  // Blink cycle, fast/about-to-explode (ms)
    case FIELD_BLINK_ON_MS:  // Blink on-time within each cycle (ms)
      if (key >= '0' && key <= '9') {
        if (!configFieldTouched) {  // first keystroke replaces the pre-filled value instead of appending to it
          configFieldTouched = true;
          pinLen = 0;
          pinBuffer[0] = '\0';
        }
        appendDigitCapped(pinBuffer, pinLen, key);
        updateConfigFieldValueField();
      }
      break;
    case FIELD_DEFAULT_TIMER_S:  // Default timer (hh:mm:ss)
      if (key >= '0' && key <= '9') {
        if (!configFieldTouched) {  // first keystroke replaces the pre-filled value instead of shifting onto it
          configFieldTouched = true;
          resetTimeDigits();
        }
        shiftInTimeDigit(key - '0');  // also repaints the value line itself
      }
      break;
  }
}

void loadCurrentConfigFieldBuffer() {
  // Pre-fill with the field's current pending value so it survives back/forward navigation and
  // re-entering config after a save; type a new value to replace it, or press # to keep it as-is.
  configFieldTouched = false;
  switch (configFieldIndex) {
    case FIELD_PENALTY_S:
      sprintf(pinBuffer, "%d", pendingPenaltyS);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_DEFAULT_PIN:
      strcpy(pinBuffer, pendingDefaultPin);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_DEFAULT_PRESS_S:
      sprintf(pinBuffer, "%d", pendingDefaultPressS);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_DEFAULT_EQ_COUNT:
      sprintf(pinBuffer, "%d", pendingDefaultEqCount);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_EXPLOSION_S:
      sprintf(pinBuffer, "%d", pendingExplosionS);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_BLINK_MAX_MS:
      sprintf(pinBuffer, "%u", pendingBlinkCycleMaxMs);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_BLINK_MIN_MS:
      sprintf(pinBuffer, "%u", pendingBlinkCycleMinMs);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_BLINK_ON_MS:
      sprintf(pinBuffer, "%u", pendingBlinkOnMs);
      pinLen = strlen(pinBuffer);
      break;
    case FIELD_DEFAULT_TIMER_S: {
      int hh = pendingDefaultTimerS / 3600;
      int mm = (pendingDefaultTimerS % 3600) / 60;
      int ss = pendingDefaultTimerS % 60;
      timeDigits[0] = hh / 10; timeDigits[1] = hh % 10;
      timeDigits[2] = mm / 10; timeDigits[3] = mm % 10;
      timeDigits[4] = ss / 10; timeDigits[5] = ss % 10;
      timeDigitCount = 6;
      break;
    }
    default:  // FIELD_MODE, FIELD_NOTIFY, FIELD_ALLOW_OVERRIDE: enum fields, displayed straight from pending*Mode/pendingAllowOverride
      pinBuffer[0] = '\0';
      pinLen = 0;
      resetTimeDigits();
      break;
  }
}

void commitCurrentConfigField() {
  switch (configFieldIndex) {
    case FIELD_PENALTY_S:
      if (pinLen > 0) pendingPenaltyS = (byte)parseClampedLong(pinBuffer, 0, 255);
      break;
    case FIELD_DEFAULT_PIN:
      if (pinLen > 0) strcpy(pendingDefaultPin, pinBuffer);
      break;
    case FIELD_DEFAULT_PRESS_S:
      if (pinLen > 0) pendingDefaultPressS = (int)parseClampedLong(pinBuffer, 1, 3600);
      break;
    case FIELD_DEFAULT_EQ_COUNT:
      if (pinLen > 0) pendingDefaultEqCount = (byte)parseClampedLong(pinBuffer, 1, 99);
      break;
    case FIELD_DEFAULT_TIMER_S:
      if (timeDigitCount > 0) pendingDefaultTimerS = computeCountdownFromTimeDigits();
      break;
    case FIELD_EXPLOSION_S:
      if (pinLen > 0) pendingExplosionS = (byte)parseClampedLong(pinBuffer, 0, 60);
      break;
    case FIELD_BLINK_MAX_MS:
      if (pinLen > 0) pendingBlinkCycleMaxMs = (unsigned int)parseClampedLong(pinBuffer, 100, 60000);
      break;
    case FIELD_BLINK_MIN_MS:
      if (pinLen > 0) pendingBlinkCycleMinMs = (unsigned int)parseClampedLong(pinBuffer, 50, 60000);
      break;
    case FIELD_BLINK_ON_MS:
      if (pinLen > 0) pendingBlinkOnMs = (unsigned int)parseClampedLong(pinBuffer, 50, 60000);
      break;
    default:
      break;  // enum fields (FIELD_MODE, FIELD_NOTIFY, FIELD_ALLOW_OVERRIDE) commit immediately on digit press
  }
}

void handlePinEntryKey(char key) {
  if (pinEntryLocked && key != '#') return;  // pre-filled with the stored default, read-only

  if (key == '*') {
    pinLen = 0;
    pinBuffer[0] = '\0';
    entryFieldTouched = true;
    updatePinEchoField();
  } else if (key == '#') {
    if (pinLen == 0) return; // ignore empty confirm
    switch (cfg.operationMode) {
      case MODE_PRESS:
        requiredPressMs = (unsigned long)parseClampedLong(pinBuffer, 1, 3600) * 1000UL;
        break;
      case MODE_MATH:
        requiredEqCount = (byte)parseClampedLong(pinBuffer, 1, 99);
        break;
      default:
        strcpy(pin, pinBuffer);
        break;
    }
    pinLen = 0;
    pinBuffer[0] = '\0';
    gameState = TIME_ENTRY;
    entryFieldTouched = false;  // time field starts fresh with its own pre-filled default
    drawTimeEntryScreen();
  } else if (key >= '0' && key <= '9') {
    if (!entryFieldTouched) {  // first keystroke replaces the pre-filled default instead of appending to it
      entryFieldTouched = true;
      pinLen = 0;
      pinBuffer[0] = '\0';
    }
    appendDigitCapped(pinBuffer, pinLen, key);
    updatePinEchoField();
  }
}

void handleTimeEntryKey(char key) {
  if (timeEntryLocked && key != '#') return;  // pre-filled with the stored default, read-only

  if (key == '*') {
    resetTimeDigits();
    entryFieldTouched = true;
    updateTimeEchoField();
  } else if (key == '#') {
    if (timeDigitCount == 0) return; // ignore empty confirm
    countdown = computeCountdownFromTimeDigits();
    resetTimeDigits();
    if (countdown <= 0) {
      enterExplodedState();
    } else {
      state = 1;
      gameState = ARMED;
      armedTotalSeconds = countdown;
      lastTickMillis = millis();
      displayedCountdown = -2;
      ledState = false;
      ledCycleStartMillis = millis();
      updateBlinkCycleMs();
      setAlertOutputs(false);
      attemptLen = 0;
      attemptBuffer[0] = '\0';
      disarmPressActive = false;
      if (cfg.operationMode == MODE_MATH) {
        eqSolvedCount = 0;
        generateNewEquation();
      }
      drawArmedScreen();
    }
  } else if (key >= '0' && key <= '9') {
    if (!entryFieldTouched) {  // first keystroke replaces the pre-filled default instead of shifting onto it
      entryFieldTouched = true;
      resetTimeDigits();
    }
    shiftInTimeDigit(key - '0');
  }
}

void handleArmedKey(char key) {
  switch (cfg.operationMode) {
    case MODE_PRESS:
      handleArmedKeyPress(key);
      break;
    case MODE_MATH:
      handleArmedKeyMath(key);
      break;
    default:
      handleArmedKeyPin(key);
      break;
  }
}

void handleArmedKeyPin(char key) {
  if (key == '*') {
    attemptLen = 0;
    attemptBuffer[0] = '\0';
    updateAttemptEchoField();
  } else if (key == '#') {
    if (strcmp(attemptBuffer, pin) == 0) {
      enterDisarmedState();
    } else {
      attemptLen = 0;
      attemptBuffer[0] = '\0';
      if (!applyFailedDisarmPenalty()) updateAttemptEchoField();
    }
  } else if (key >= '0' && key <= '9') {
    appendDigitCapped(attemptBuffer, attemptLen, key);
    updateAttemptEchoField();
  }
}

void handleArmedKeyPress(char key) {
  // digits are unused in this mode; disarm is timed via PRESSED/RELEASED on '#'
  if (key == '#') {
    if (!disarmPressActive) {
      disarmPressActive = true;
      disarmPressStartMillis = millis();
    }
  } else if (key == '*') {
    disarmPressActive = false; // cancel current hold attempt, no penalty
  }
}

void handleArmedKeyMath(char key) {
  if (key == '*') {
    attemptLen = 0;
    attemptBuffer[0] = '\0';
    updateEquationField();
  } else if (key == '#') {
    if (attemptLen == 0) return; // ignore empty confirm
    int answer = atoi(attemptBuffer);
    attemptLen = 0;
    attemptBuffer[0] = '\0';
    if (answer == eqAnswer) {
      eqSolvedCount++;
      if (eqSolvedCount >= requiredEqCount) {
        enterDisarmedState();
        return;
      }
      generateNewEquation();
      updateEquationField();
    } else {
      eqSolvedCount = 0;
      if (!applyFailedDisarmPenalty()) {
        generateNewEquation();
        updateEquationField();
      }
    }
  } else if (key >= '0' && key <= '9') {
    appendDigitCapped(attemptBuffer, attemptLen, key);
    updateEquationField();
  }
}

void handleEndScreenKey(char key) {
  if (key == '*') {
    resetGameToStart();
  }
}

//// Countdown ////

void tickCountdownIfArmed() {
  unsigned long now = millis();
  if (now - lastTickMillis >= 1000) { // unsigned subtraction: safe across millis() rollover
    lastTickMillis += 1000;
    countdown--;
    if (countdown <= 0) {
      enterExplodedState();
      return;
    }
    updateBlinkCycleMs();
    updateCountdownField();
  }
}

bool applyFailedDisarmPenalty() {
  countdown -= cfg.penaltyS;
  if (countdown <= 0) {
    enterExplodedState();
    return true;
  }
  updateBlinkCycleMs();
  updateCountdownField();
  return false;
}

void generateNewEquation() {
  const char ops[] = {'+', '-', '*', '/'};
  eqOp = ops[random(0, 4)];
  switch (eqOp) {
    case '+':
      eqA = random(1, 10);
      eqB = random(1, 10);
      eqAnswer = eqA + eqB;
      break;
    case '-':
      eqA = random(1, 10);
      eqB = random(1, eqA + 1);  // eqB <= eqA: keeps the result non-negative (no minus key on the keypad)
      eqAnswer = eqA - eqB;
      break;
    case '*':
      eqA = random(1, 10);
      eqB = random(1, 10);
      eqAnswer = eqA * eqB;
      break;
    case '/':
      eqB = random(1, 10);
      eqAnswer = random(1, 10);
      eqA = eqB * eqAnswer;  // constructed for an exact, remainder-free division
      break;
  }
}

//// State transitions ////

void resetGameToStart() {
  pin[0] = '\0';
  attemptBuffer[0] = '\0';
  attemptLen = 0;
  countdown = -1;
  displayedCountdown = -2;
  state = 0;
  gameState = PIN_ENTRY;
  explosionBuzzerActive = false;
  disarmPressActive = false;
  eqSolvedCount = 0;
  setAlertOutputs(false);

  pinEntryLocked  = !(cfg.allowOverride == OVERRIDE_ALL || cfg.allowOverride == OVERRIDE_PIN);
  timeEntryLocked = !(cfg.allowOverride == OVERRIDE_ALL || cfg.allowOverride == OVERRIDE_TIME);

  // Always pre-fill from the configured default; pinEntryLocked/timeEntryLocked (below) decide whether each is editable.
  switch (cfg.operationMode) {
    case MODE_PRESS:
      sprintf(pinBuffer, "%d", cfg.defaultPressS);
      break;
    case MODE_MATH:
      sprintf(pinBuffer, "%d", cfg.defaultEqCount);
      break;
    default:
      strcpy(pinBuffer, cfg.defaultPin);
      break;
  }
  pinLen = strlen(pinBuffer);
  int hh = cfg.defaultTimerS / 3600;
  int mm = (cfg.defaultTimerS % 3600) / 60;
  int ss = cfg.defaultTimerS % 60;
  timeDigits[0] = hh / 10; timeDigits[1] = hh % 10;
  timeDigits[2] = mm / 10; timeDigits[3] = mm % 10;
  timeDigits[4] = ss / 10; timeDigits[5] = ss % 10;
  timeDigitCount = 6;
  entryFieldTouched = false;

  drawPinEntryScreen();
}

void enterExplodedState() {
  state = 0;
  gameState = EXPLODED;
  explosionBuzzerActive = true;
  explosionBuzzerStartMillis = millis();
  setAlertOutputs(true);
  drawExplodedScreen();
}

void enterDisarmedState() {
  state = 0;
  gameState = DISARMED;
  drawDisarmedScreen();
}

void enterConfigState() {
  state = 0;
  gameState = CONFIG;
  pendingOperationMode  = cfg.operationMode;
  pendingPenaltyS       = cfg.penaltyS;
  pendingNotifyMode     = cfg.notifyMode;
  strcpy(pendingDefaultPin, cfg.defaultPin);
  pendingDefaultPressS  = cfg.defaultPressS;
  pendingDefaultEqCount = cfg.defaultEqCount;
  pendingDefaultTimerS  = cfg.defaultTimerS;
  pendingAllowOverride  = cfg.allowOverride;
  pendingExplosionS       = cfg.explosionS;
  pendingBlinkCycleMaxMs  = cfg.blinkCycleMaxMs;
  pendingBlinkCycleMinMs  = cfg.blinkCycleMinMs;
  pendingBlinkOnMs        = cfg.blinkOnMs;
  configPhase = CONFIG_INTRO;
  drawConfigIntroScreen();
}

//// Buffer helpers ////

// Parses up to MAX_PIN_LEN digits as a long and clamps to [lo, hi]. Numeric config/mode fields
// (press duration, penalty, EQ count) reuse the 8-digit pinBuffer, so a typed value like
// "99999999" must not be handed to atoi() -- atoi() returns a 16-bit int on AVR and would
// silently overflow (undefined behavior) well before the digits run out. atol() returns a
// 32-bit long, which comfortably holds any 8-digit value, so the overflow risk moves to this
// single clamp instead of being repeated -- and potentially missed -- at every call site.
long parseClampedLong(const char *buf, long lo, long hi) {
  long v = atol(buf);
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return v;
}

void appendDigitCapped(char *buf, byte &len, char digit) {
  if (len >= MAX_PIN_LEN) return; // ignore, don't rotate
  buf[len] = digit;
  len++;
  buf[len] = '\0';
}

void shiftInTimeDigit(byte digit) {
  timeDigits[0] = timeDigits[1];
  timeDigits[1] = timeDigits[2];
  timeDigits[2] = timeDigits[3];
  timeDigits[3] = timeDigits[4];
  timeDigits[4] = timeDigits[5];
  timeDigits[5] = digit;
  if (timeDigitCount < 6) timeDigitCount++;
  updateTimeEchoField();
}

void resetTimeDigits() {
  timeDigits[0] = 0;
  timeDigits[1] = 0;
  timeDigits[2] = 0;
  timeDigits[3] = 0;
  timeDigits[4] = 0;
  timeDigits[5] = 0;
  timeDigitCount = 0;
}

long computeCountdownFromTimeDigits() {
  int hours   = timeDigits[0] * 10 + timeDigits[1];
  int minutes = timeDigits[2] * 10 + timeDigits[3];
  int seconds = timeDigits[4] * 10 + timeDigits[5];
  // Each field is two freely-typed digits (0-99), so minutes/seconds must be clamped to a valid
  // 0-59 range here: an unclamped value like "99" minutes carries into hours once converted back
  // to seconds and reformatted (see formatHHMMSS), which can push hours past the 2-digit display
  // the hhmmss[] buffers are sized for. Hours has no such carry source and stays 0-99 as typed.
  if (minutes > 59) minutes = 59;
  if (seconds > 59) seconds = 59;
  return (long)hours * 3600L + (long)minutes * 60L + seconds;
}

void formatHHMMSS(long totalSeconds, char *out) {
  if (totalSeconds < 0) totalSeconds = 0;
  int hours   = totalSeconds / 3600;
  int minutes = (totalSeconds % 3600) / 60;
  int seconds = totalSeconds % 60;
  sprintf(out, "%02d:%02d:%02d", hours, minutes, seconds);
}

const char *operationModeName(byte mode) {
  switch (mode) {
    case MODE_PRESS: return "PRESS";
    case MODE_MATH:  return "MATH";
    default:         return "PIN";
  }
}

const char *notifyModeName(byte mode) {
  switch (mode) {
    case NOTIFY_LED:    return "LED";
    case NOTIFY_BUZZER: return "BUZZER";
    case NOTIFY_ALL:    return "ALL";
    default:            return "NONE";
  }
}

const char *overrideModeName(byte mode) {
  switch (mode) {
    case OVERRIDE_TIME: return "ONLY TIME";
    case OVERRIDE_PIN:  return "ONLY PIN";
    case OVERRIDE_NONE: return "NO";
    default:             return "ALL";
  }
}

//// LCD drawing ////

void printPadded(byte col, byte row, const char *text, byte width) {
  lcd.setCursor(col, row);
  byte i = 0;
  for (; text[i] != '\0' && i < width; i++) {
    lcd.print(text[i]);
  }
  for (; i < width; i++) {
    lcd.print(' ');
  }
}

void drawBootSplashScreen() {
  lcd.clear();
  lcd.setCursor(3, 0);  // (LCD_COLS - strlen("MakeLab Id")) / 2, centers the text
  lcd.print(F("MakeLab Id"));
  delay(BOOT_SPLASH_MS);
}

void drawPinEntryScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  switch (cfg.operationMode) {
    case MODE_PRESS:
      lcd.print(F("Input Press Dur:"));
      break;
    case MODE_MATH:
      lcd.print(F("Input Eq Count:"));
      break;
    default:
      lcd.print(F("Input PIN:"));
      break;
  }
  updatePinEchoField();
}

void drawTimeEntryScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("Input time:"));
  updateTimeEchoField();
}

void drawArmedScreen() {
  lcd.clear();
  updateCountdownField();
  switch (cfg.operationMode) {
    case MODE_PRESS:
      updatePressHintField();
      break;
    case MODE_MATH:
      updateEquationField();
      break;
    default:
      updateAttemptEchoField();
      break;
  }
}

void drawExplodedScreen() {
  lcd.clear();
  lcd.setCursor(4, 0);
  lcd.print(F("kabooom"));
  lcd.setCursor(4, 1);
  lcd.print(F("*=Reset"));
}

void drawDisarmedScreen() {
  lcd.clear();
  lcd.setCursor(4, 0);
  lcd.print(F("DISARMED"));
  lcd.setCursor(4, 1);
  lcd.print(F("*=Reset"));
}

void drawConfigIntroScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("Config Mode"));
  lcd.setCursor(0, 1);
  lcd.print(F("#=Next *=Back"));
}

void drawConfigConfirmScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("Save config?"));
  lcd.setCursor(0, 1);
  lcd.print(F("#Save *Edit 0Del"));
}

void drawConfigFactoryConfirmScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("Factory reset?"));
  lcd.setCursor(0, 1);
  lcd.print(F("#=Yes *=Cancel"));
}

void showConfigResultSplash(const __FlashStringHelper *line2) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("Config"));
  lcd.setCursor(0, 1);
  lcd.print(line2);
  delay(1200);
}

void drawConfigFieldScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  switch (configFieldIndex) {
    case FIELD_MODE: lcd.print(F("Mode(1-3)"));        break;
    case FIELD_PENALTY_S: lcd.print(F("Fail Penalty(s)"));  break;
    case FIELD_NOTIFY: lcd.print(F("Notify(1-4)"));      break;
    case FIELD_DEFAULT_PIN: lcd.print(F("Def PIN"));          break;
    case FIELD_DEFAULT_PRESS_S: lcd.print(F("Def Press Dur(s)")); break;
    case FIELD_DEFAULT_EQ_COUNT: lcd.print(F("Def EQ Cnt"));       break;
    case FIELD_DEFAULT_TIMER_S: lcd.print(F("Def Timer"));        break;
    case FIELD_ALLOW_OVERRIDE: lcd.print(F("Allow Ovrd(1-4)"));  break;
    case FIELD_EXPLOSION_S: lcd.print(F("Explosion Dur(s)")); break;
    case FIELD_BLINK_MAX_MS: lcd.print(F("Blink Slow(ms)")); break;
    case FIELD_BLINK_MIN_MS: lcd.print(F("Blink Fast(ms)")); break;
    case FIELD_BLINK_ON_MS: lcd.print(F("Blink On(ms)")); break;
  }
  updateConfigFieldValueField();
}

void updatePinEchoField() {
  char line[MAX_PIN_LEN + 3];
  sprintf(line, "> %s", pinBuffer);
  printPadded(0, 1, line, LCD_COLS);
}

void updateTimeEchoField() {
  char hhmmss[10];  // "%02d:%02d:%02d" can print 3-digit hours (up to 99h59m59s from the clamp above); leave headroom
  int hours   = timeDigits[0] * 10 + timeDigits[1];
  int minutes = timeDigits[2] * 10 + timeDigits[3];
  int seconds = timeDigits[4] * 10 + timeDigits[5];
  sprintf(hhmmss, "%02d:%02d:%02d", hours, minutes, seconds);
  char line[12];
  sprintf(line, "> %s", hhmmss);
  printPadded(0, 1, line, LCD_COLS);
}

void updateAttemptEchoField() {
  char line[MAX_PIN_LEN + 3];
  sprintf(line, "> %s", attemptBuffer);
  printPadded(0, 1, line, LCD_COLS);
}

void updatePressHintField() {
  char line[LCD_COLS + 1];
  sprintf(line, "Hold # %lus", requiredPressMs / 1000UL);
  printPadded(0, 1, line, LCD_COLS);
}

void updateEquationField() {
  char line[LCD_COLS + 1];
  sprintf(line, "%d%c%d=%s", eqA, eqOp, eqB, attemptBuffer);
  printPadded(0, 1, line, LCD_COLS);
}

void updateConfigFieldValueField() {
  char line[LCD_COLS + 1];
  switch (configFieldIndex) {
    case FIELD_MODE:
      sprintf(line, "%s", operationModeName(pendingOperationMode));
      break;
    case FIELD_NOTIFY:
      sprintf(line, "%s", notifyModeName(pendingNotifyMode));
      break;
    case FIELD_ALLOW_OVERRIDE:
      sprintf(line, "%s", overrideModeName(pendingAllowOverride));
      break;
    case FIELD_DEFAULT_TIMER_S:
      updateTimeEchoField();  // paints the value line itself
      return;
    default:  // FIELD_PENALTY_S, FIELD_DEFAULT_PIN, FIELD_DEFAULT_PRESS_S, FIELD_DEFAULT_EQ_COUNT: free-typed buffer fields
      sprintf(line, "> %s", pinBuffer);
      break;
  }
  printPadded(0, 1, line, LCD_COLS);
}

void updateCountdownField() {
  if (countdown == displayedCountdown) return;
  char hhmmss[10];  // "%02d:%02d:%02d" can print 3-digit hours (up to 99h59m59s from the clamp above); leave headroom
  formatHHMMSS(countdown, hhmmss);
  char line[16];
  sprintf(line, "Time %s", hhmmss);
  printPadded(0, 0, line, LCD_COLS);
  displayedCountdown = countdown;
}
