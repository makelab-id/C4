<img src="assets/logo.svg" alt="Make Lab Indonesia logo" width="300">

# C4 — Keypad Bomb-Defusal Prop

An Arduino-based "bomb defusal" prop for escape rooms, LARPs, or party games. A 4x4 keypad and
16x2 I2C LCD drive a countdown timer that the player must disarm before it reaches zero, using one
of three configurable disarm modes. All settings persist across power loss via EEPROM.

Full **[User Manual & Documentation](docs/USER_MANUAL.md)** ([PDF](docs/USER_MANUAL.pdf)) covers wiring, operation, and the complete Configuration Mode field reference.

## Features

- **Three disarm modes**, selectable in Config mode:
  - **PIN** — type the correct PIN and press `#`
  - **PRESS** — hold `#` down for a configured duration
  - **MATH** — solve N random equations (+, −, ×, ÷) in a row
- **Configurable alert output** — LED only, buzzer only, both, or silent
- **Failed-attempt penalty** — shaves seconds off the countdown on a wrong PIN/equation or an
  early `#` release, adding pressure
- **LED blink speeds up** as the countdown approaches zero (slow blink right after arming, solid
  near-continuous near zero)
- **On-device Config mode** (hold `C` on the PIN screen for 3s) to set the disarm mode, default
  PIN/press-duration/equation-count, default timer, penalty, alert output, and whether the player
  is allowed to override the defaults each round — all persisted to EEPROM, with a factory-reset
  escape hatch (hold `D` from the config intro screen)
- Non-blocking timing throughout (`millis()`-based), so the keypad and LCD stay responsive while
  the countdown runs

## Hardware

| Component               | Notes                                   |
|--------------------------|------------------------------------------|
| Arduino Uno (or compatible ATmega328 board) | |
| 4x4 matrix keypad        | |
| 16x2 I2C LCD (PCF8574, address `0x27`) | |
| LED (+ resistor)         | wired to `LED2_PIN`, in parallel with the onboard `LED_BUILTIN` |
| Buzzer (active or via transistor/relay) | wired to `BUZZER_PIN` |

### Pin map

| Signal              | Arduino pin |
|---------------------|:-----------:|
| Keypad rows         | 9, 8, 7, 6  |
| Keypad columns      | 5, 4, 3, 2  |
| LCD SDA / SCL       | A4 / A5 (I2C) |
| LED2                | 10          |
| Buzzer              | 11          |
| Onboard LED         | 13 (`LED_BUILTIN`) |
| RNG seed (unused, floating) | A0 |

`LED2_PIN` and `BUZZER_PIN` are driven with plain `digitalWrite(HIGH/LOW)` — no PWM/`tone()` is
used on either pin, so they can drive an LED/buzzer directly, a transistor, or a relay module's
control input without any code changes, **as long as the relay is active-HIGH** (energizes on
`HIGH`). Active-LOW relay boards would need the polarity in `setAlertOutputs()` inverted.

## Dependencies

Install these via the Arduino Library Manager:

- [Keypad](https://github.com/Chris--A/Keypad)
- [LiquidCrystal_I2C](https://github.com/johnrickman/LiquidCrystal_I2C)

`Wire`, `EEPROM`, and `stdlib.h` ship with the Arduino core.

## Building / flashing

```bash
arduino-cli compile --fqbn arduino:avr:uno .
arduino-cli upload -p <PORT> --fqbn arduino:avr:uno .
```

Or open `C4.ino` in the Arduino IDE, select an Uno-compatible board, and upload.

## Usage

1. On boot, the LCD prompts for a PIN (or press duration / equation count, depending on the
   configured mode). Defaults are pre-filled from the stored config; press `#` to accept the
   default, or type digits to override it (if overriding is allowed — see Config mode).
2. Enter a countdown time (`HH:MM:SS`) the same way, then press `#` to arm.
3. Disarm before the countdown hits zero, according to the active mode (PIN, hold `#`, or solve
   equations). A wrong attempt costs a configurable time penalty.
4. `*` resets the current entry field; `*` on the exploded/disarmed end screen starts a new round.

### Config mode

Hold `C` for 3 seconds on the initial PIN-entry screen. `#`/`*` step forward/back through fields;
digits and `A`/`B` (previous/next) edit the current field. At the end, `#` saves, `*` goes back to
edit, `0` discards. From the Config intro screen, holding `D` opens a factory-reset confirmation
(`#` to confirm, anything else to cancel).

## License

Copyright © Make Lab Indonesia. All rights reserved.
