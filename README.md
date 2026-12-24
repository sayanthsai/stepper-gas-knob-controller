# Stepper Gas Knob Controller

Turns a stove knob with a stepper motor to follow timed cooking steps, and shuts the gas if it detects a leak.

**Board:** ESP32 Dev Module

## Photos

![Stepper Gas Knob Controller photo](images/photo.png)

## Circuit diagram

![Stepper Gas Knob Controller circuit diagram](images/circuit.png)

## How it works

- Dishes with high and low flame times are saved from a web page.
- Three position sensors tell the motor where high, low and closed are.
- When it is not cooking, a gas reading above the limit sounds the buzzer and closes the knob.

## Wiring

| Part | Part pin | GPIO |
|---|---|---|
| DRV8825 stepper driver | STEP | 19 |
| DRV8825 stepper driver | DIR | 21 |
| DRV8825 stepper driver | EN | 23 |
| High flame position sensor | OUT | 4 |
| Low flame position sensor | OUT | 16 |
| Closed position sensor | OUT | 17 |
| MQ135 gas sensor | Analog out | 33 |
| Flame sensor | DO | 13 |
| Buzzer | + | 22 |

Also connect power and ground for every part.

## Libraries

Use the esp32 board package by Espressif, version 3.x.

Install these from the Arduino Library Manager:

- ESP Async WebServer (ESP32Async)
- Async TCP (ESP32Async)

## Setup

1. Open [`stepper-gas-knob-controller.ino`](stepper-gas-knob-controller.ino) in the Arduino IDE and choose the board.
2. Replace these values in the code with your own:
   - `YOUR_WIFI_NAME`
   - `YOUR_WIFI_PASSWORD`
   - `YOUR_API_KEY`
   - `http://YOUR_SERVER/post-esp-data.php`
   - `YOUR_LOCATION`
3. Upload the sketch and open the Serial Monitor to check that it starts.

## Notes

- This is a prototype. Never leave a real flame unattended.
- The leak check pauses while a dish is cooking.
