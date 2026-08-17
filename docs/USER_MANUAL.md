<img src="data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC9zdmciIHZpZXdCb3g9IjAgMCA1MDAgMTUwIiB3aWR0aD0iNTAwIiBoZWlnaHQ9IjE1MCI+CiAgPGcgdHJhbnNmb3JtPSJ0cmFuc2xhdGUoMzAsIDIwKSBzY2FsZSgwLjkpIj4KICAgIDwhLS0gVG9wIEZhY2UgLS0+CiAgICA8cG9seWdvbiBwb2ludHM9IjUwLDAgMTAwLDI4IDUwLDU2IDAsMjgiIGZpbGw9IiMxMTExMTEiIC8+CiAgICA8IS0tIExlZnQgRmFjZSAtLT4KICAgIDxwb2x5Z29uIHBvaW50cz0iMCwyOCA1MCw1NiA1MCwxMTIgMCw4NCIgZmlsbD0iI2VlZWVlZSIvPgogICAgPCEtLSBSaWdodCBGYWNlIChMYXllcmVkKSAtLT4KICAgIDxwb2x5Z29uIHBvaW50cz0iNTAsNjAgMTAwLDMyIDEwMCw0NSA1MCw3MyIgZmlsbD0iI0U1MzkzNSIvPgogICAgPHBvbHlnb24gcG9pbnRzPSI1MCw3OCAxMDAsNTAgMTAwLDYzIDUwLDkxIiBmaWxsPSIjRTUzOTM1Ii8+CiAgICA8cG9seWdvbiBwb2ludHM9IjUwLDk2IDEwMCw2OCAxMDAsODEgNTAsMTA5IiBmaWxsPSIjRTUzOTM1Ii8+CiAgPC9nPgogIDx0ZXh0IHg9IjE2MCIgeT0iODUiIGZvbnQtZmFtaWx5PSJBcmlhbCwgSGVsdmV0aWNhLCBzYW5zLXNlcmlmIiBmb250LXdlaWdodD0iOTAwIiBmb250LXNpemU9IjUyIiBmaWxsPSIjMTExMTExIiBsZXR0ZXItc3BhY2luZz0iLTEiPk1ha2U8dHNwYW4gZmlsbD0iI0U1MzkzNSI+TGFiPC90c3Bhbj48L3RleHQ+CiAgPHRleHQgeD0iMTY1IiB5PSIxMTUiIGZvbnQtZmFtaWx5PSInQ291cmllciBOZXcnLCBDb3VyaWVyLCBtb25vc3BhY2UiIGZvbnQtd2VpZ2h0PSJib2xkIiBmb250LXNpemU9IjE0IiBmaWxsPSIjMzMzMzMzIiBsZXR0ZXItc3BhY2luZz0iMyI+REVTSUdOIHwgUFJJTlQgfCBDUkVBVEU8L3RleHQ+Cjwvc3ZnPg==" width="260" alt="Make Lab Indonesia">

# C4 — Keypad Bomb-Defusal Prop

**User Manual & Documentation**

Version 1.0 · Make Lab Indonesia

---

<div id="manual-toc">

## Table of Contents

1. Introduction
2. Hardware Requirements
3. Wiring Guide
4. Getting Started
5. Keypad Reference
6. Starting a Round
7. Disarm Modes
8. Failed Attempts & Penalty
9. Alert Outputs
10. End States
11. Configuration Mode
12. Persistent Storage
13. Troubleshooting
14. Technical Specifications

</div>

---

## 1. Introduction

C4 is an Arduino-powered "bomb defusal" prop built around a 4x4 matrix keypad and a 16x2 I2C LCD.
A game master arms the device with a countdown timer, and a player must disarm it before time runs
out using one of three configurable challenges: entering a PIN, holding a button for a set
duration, or solving a run of math equations. All settings — disarm mode, defaults, penalties,
alert behavior, and timing — are configurable on-device and are saved to EEPROM, so they survive a
power cycle.

This manual covers hardware setup, day-to-day operation, and the full Configuration Mode
reference.

## 2. Hardware Requirements

| Component | Notes |
|---|---|
| Arduino Uno (or compatible ATmega328 board) | Main controller |
| 4x4 matrix keypad | Player/operator input |
| 16x2 I2C LCD (PCF8574 backpack, address `0x27`) | Display |
| LED + current-limiting resistor | Visual alert, wired to `LED2_PIN` |
| Buzzer or piezo speaker (or a relay module driving a larger siren) | Audible alert, wired to `BUZZER_PIN` |
| USB cable / 9V supply | Power |

## 3. Wiring Guide

| Signal | Arduino Pin |
|---|:---:|
| Keypad rows | 9, 8, 7, 6 |
| Keypad columns | 5, 4, 3, 2 |
| LCD SDA | A4 |
| LCD SCL | A5 |
| LED2 (alert LED) | 10 |
| Buzzer (alert sound) | 11 |
| Onboard LED (`LED_BUILTIN`) | 13 |
| RNG seed source (leave floating/unconnected) | A0 |

> **Note — driving a relay instead of an LED/buzzer directly:** Pins 10 and 11 are driven with a
> plain `HIGH`/`LOW` digital write — no PWM or `tone()` is used on either pin — so they can control
> a relay module's input in place of a direct LED/buzzer with no firmware changes, **provided the
> relay is active-HIGH** (energizes on `HIGH`). Many low-cost relay boards are active-LOW instead;
> with one of those, the on/off logic would need to be inverted in the firmware. Mechanical relays
> also wear out faster than an LED under the fast blink pattern near zero — a solid-state relay is
> a better fit if you're switching a real siren.

## 4. Getting Started

1. Wire the hardware as described above and power on the Arduino.
2. The LCD briefly shows a Make Lab Indonesia boot splash, then moves to the PIN entry screen.
3. On first boot (or after a factory reset), the device seeds itself with sane defaults: PIN mode,
   a 5 second failed-attempt penalty, all alert outputs enabled, and an empty default PIN/timer.

## 5. Keypad Reference

```
 1   2   3   A
 4   5   6   B
 7   8   9   C
 *   0   #   D
```

| Key(s) | Role |
|---|---|
| `0`–`9` | Enter digits (PIN, duration, equation count, timer, config values) |
| `*` | Clear the current field |
| `#` | Confirm / advance to the next screen |
| `A` / `B` | Step a menu-style config field backward / forward |
| `C` (hold 3s) | From the PIN screen: enter Configuration Mode |
| `D` (hold) | From the Configuration intro screen only: open the factory-reset confirmation |

## 6. Starting a Round

1. **PIN / Press Duration / EQ Count screen** — depending on the configured disarm mode, this
   screen asks for the PIN to use this round, the hold duration required to disarm (PRESS mode),
   or the number of equations to solve in a row (MATH mode). The field is pre-filled with the
   configured default; press `#` to accept it, or type digits to replace it, then press `#`.
2. **Time entry screen** — enter the countdown as `HH:MM:SS`, digit by digit (each digit shifts
   onto the end, oldest digit drops off the front). Press `#` to arm.
3. The device arms immediately: the countdown starts, and the armed screen shows the remaining
   time plus the mode-specific prompt (PIN entry, "Hold #", or an equation).

If a field is **locked** (see `Allow Override` in Configuration Mode, §11), it is shown pre-filled
with the stored default but cannot be edited — pressing `#` accepts it as-is.

## 7. Disarm Modes

### 7.1 PIN Mode
Type the same PIN entered at the start of the round and press `#`. A wrong PIN clears the entry
and applies the failed-attempt penalty (§8).

### 7.2 PRESS Mode
Press and hold `#` for the configured duration. Releasing `#` early counts as a failed attempt and
applies the penalty. Pressing `*` cancels the current hold with no penalty.

### 7.3 MATH Mode
Solve the equation shown on the second line, type the answer, and press `#`. Solve the required
number of equations in a row to disarm — a wrong answer resets the streak to zero and applies the
penalty.

## 8. Failed Attempts & Penalty

Every failed disarm attempt (wrong PIN, wrong equation answer, or an early PRESS release) shaves
the configured **Fail Penalty** (seconds) off the remaining countdown. If the penalty brings the
countdown to zero or below, the device explodes immediately.

## 9. Alert Outputs

`LED_BUILTIN`, the LED2, and the buzzer are routed together by the configured **Notify** setting
(`NONE`, `LED`, `BUZZER`, or `ALL`). While armed, the active outputs blink: slow right after
arming, speeding up smoothly as the countdown approaches zero, then holding solid at the fastest
rate. The blink timing (slow-cycle, fast-cycle, and on-time) is fully configurable — see §11.

## 10. End States

- **Exploded** — the countdown reached zero. The alert outputs sound continuously for the
  configured explosion duration, then stop. The LCD shows `kabooom`.
- **Disarmed** — the player succeeded. The LCD shows `DISARMED`.

From either end screen, press `*` to reset the device and return to a fresh round.

## 11. Configuration Mode

**Entering:** from the PIN entry screen, hold `C` for 3 seconds.

**Navigating fields:** `#` commits the current field and moves to the next; `*` moves back to the
previous field (or back to the intro screen from the first field).

**Editing a field:** type digits to replace a pre-filled numeric/text value, or use `A`/`B` (and
the shortcut number keys shown on-screen) to step through the choices on a menu-style field.

After the last field, a confirmation screen appears: `#` saves to EEPROM, `*` goes back to edit
again, `0` discards all changes and returns to the start screen without saving.

### 11.1 Field Reference

| # | Field | On-screen prompt | Values / Range |
|---:|---|---|---|
| 1 | Mode | `Mode(1-3)` | `1`=PIN, `2`=PRESS, `3`=MATH; `A`/`B` step previous/next |
| 2 | Fail Penalty | `Fail Penalty(s)` | 0–255 seconds |
| 3 | Notify | `Notify(1-4)` | `1`=NONE, `2`=LED, `3`=BUZZER, `4`=ALL; `A`/`B` step previous/next |
| 4 | Default PIN | `Def PIN` | up to 8 digits |
| 5 | Default Press Duration | `Def Press Dur(s)` | 1–3600 seconds |
| 6 | Default EQ Count | `Def EQ Cnt` | 1–99 |
| 7 | Default Timer | `Def Timer` | `HH:MM:SS`, minutes/seconds clamped to 0–59 |
| 8 | Allow Override | `Allow Ovrd(1-4)` | `1`=ALL, `2`=ONLY TIME, `3`=ONLY PIN, `4`=NO; `A`/`B` step previous/next |
| 9 | Explosion Duration | `Explosion Dur(s)` | 0–60 seconds the alert stays on after exploding |
| 10 | Blink Slow | `Blink Slow(ms)` | 100–60000 ms between blinks, right after arming |
| 11 | Blink Fast | `Blink Fast(ms)` | 50–60000 ms between blinks, right before zero |
| 12 | Blink On | `Blink On(ms)` | 50–60000 ms the alert stays on within each blink cycle |

**Allow Override** controls whether the PIN-entry/duration screen and the time-entry screen are
editable at the start of each round, or locked to the stored defaults (useful for a game master who
wants to fix the timer/PIN and hand the device straight to a player without any setup step).

### 11.2 Factory Reset

From the Configuration intro screen (immediately after entering Configuration Mode, before
stepping into any field), hold `D` to open a "Factory reset?" confirmation. Press `#` to confirm
and restore all settings to their defaults, or press any other key to cancel. This is a
deliberately hidden gesture to avoid accidental resets.

## 12. Persistent Storage

All configuration is stored in the Arduino's internal EEPROM and survives power loss. A one-byte
magic value versions the stored layout; if the firmware is updated with a different configuration
layout, the device detects the mismatch on boot and reseeds factory defaults automatically instead
of reading corrupted data.

## 13. Troubleshooting

| Symptom | Likely cause / fix |
|---|---|
| LCD shows nothing / garbled characters | Check the I2C address (default `0x27`); confirm SDA→A4, SCL→A5 wiring and LCD contrast pot |
| Keypad presses do nothing | Verify row/column pin wiring matches §3; confirm no two key inputs are shorted |
| Alert LED/buzzer never turns on | Check `Notify` is not set to `NONE` in Configuration Mode |
| Settings reset every power cycle | EEPROM write may be failing, or the firmware's config layout changed (magic byte mismatch reseeds defaults by design) |
| Holding `C` doesn't enter Configuration Mode | Only works from the PIN entry screen; make sure the device isn't armed or on an end screen |
| Relay/siren fires backwards from the LED | The relay module is likely active-LOW; see the wiring note in §3 |

## 14. Technical Specifications

| Item | Value |
|---|---|
| Target board | `arduino:avr:uno` (ATmega328-class) |
| Libraries | Keypad, Wire, LiquidCrystal_I2C, EEPROM, stdlib.h |
| Display | 16x2 character LCD over I2C |
| Input | 4x4 matrix keypad |
| Persistent storage | Internal EEPROM, versioned by a magic byte |
| Timing | Non-blocking, `millis()`-based |

---

Copyright © Make Lab Indonesia. All rights reserved.
