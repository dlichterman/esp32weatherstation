# esp32weatherstation

ESP32 weather station that posts to aws lambda

Fill out variables in the vars.h file for arduino, and in the Lambda function set the wunderground credentials and API key.

## Sensors

| Sensor | Connection |
|---|---|
| BME280 or BMP280 | I2C: SDA GPIO21, SCL GPIO22 |
| SHT40 | Same I2C pins, address 0x44 |
| DS18B20 | GPIO15 |
| Battery voltage | GPIO34, through a [voltage divider](#battery-voltage-divider) |

Set the Lambda's `tempSensor` environment variable to choose the temperature sent to Weather Underground: `BME`, `DS` or `SHT`. `SHT` also uses the SHT40's humidity, and falls back to the BME280 if the SHT40 can't be read.

## Battery voltage divider

A full 18650 is 4.2V, but the ESP32's pins can only take 3.3V. Two equal resistors halve the voltage so GPIO34 can read it safely, and the sketch doubles the result.

![TP4056 OUT+ through a switch to the ESP32 5V pin, and through R1 to the midpoint, then R2 to ground. The midpoint goes to GPIO34, with C1 from the midpoint to ground.](docs/voltage-divider.svg)

You need two 100k resistors (1% if possible) and one 100nF ceramic capacitor. None of them has a polarity.

### Wiring it

Disconnect the battery, solar panel and USB first.

1. Connect the TP4056's `OUT-` to the ESP32's GND. Do not use `B-` as ground, because that bypasses the low-battery cutoff.
2. Connect the TP4056's `OUT+` to the ESP32's 5V pin (also labelled VBUS or VIN) through a switch or a plug you can disconnect. This powers the ESP32.
3. Connect **R2** from the midpoint to GND.
4. Connect **R1** from the ESP32 side of the switch to the midpoint, so GPIO34 gets no voltage while the ESP32 is off.
5. Connect **C1** from the midpoint to GND, close to the ESP32. It steadies the reading.
6. **Before connecting GPIO34**, connect the battery, turn the switch on and measure from the midpoint to GND. It should be half the battery voltage, and never more than 2.1V. If it's close to the full battery voltage, R2 isn't connected properly.
7. Disconnect the battery, then connect the midpoint to GPIO34.

> **Warning:** turn the switch off, or unplug `OUT+`, before connecting USB to the ESP32. The 5V pin is connected to the USB port, so USB could push 5V into the battery.

### Calibrating it

The Serial Monitor prints `Battery: x.xx V` at each reading. If it doesn't match a multimeter across `OUT+` and `OUT-`, change `BATTERY_CAL` in the sketch:

```
BATTERY_CAL = multimeter voltage / printed voltage
```

For example, if the meter shows 4.05V and the sketch prints 3.95V, use `4.05 / 3.95 = 1.025f`. Measure with `BATTERY_CAL` set to `1.0f`.

### Using different resistors

Set `R_TOP` (R1) and `R_BOTTOM` (R2) in the sketch to match. The voltage at the pin is:

```
pin voltage = battery voltage x R2 / (R1 + R2)
```

Keep it below about 2.4V at the highest battery voltage, as the ESP32 reads less accurately above that. If you change the pin, use GPIO32 to GPIO39, because the others can't be read while Wi-Fi is on.

The divider draws about 0.02mA all the time, or roughly 0.5mAh a day, which is very little next to the Wi-Fi.

### Reading the result

| Resting voltage | Charge |
|---|---|
| 4.2V | Full |
| 3.7V | About half or a bit less |
| 3.5V | Nearly empty |
| 3.0V | Empty |

It reads higher while the battery is charging.

## Turning off Weather Underground

Set the Lambda's `wuEnabled` environment variable to `false` to save readings to DynamoDB without sending them to Weather Underground, even when the ESP32 sends `live = 2`. Set it to `true` or remove it to start publishing.

## Faster Wi-Fi connection (optional)

The board remembers the router's channel between readings, so most connections skip the scan. A fixed IP address also skips DHCP. To use one, reserve an address in your router and add these to `vars.h`:

```cpp
#define STATIC_IP "192.168.1.50"
#define STATIC_GATEWAY "192.168.1.1"
#define STATIC_SUBNET "255.255.255.0"
#define STATIC_DNS "192.168.1.1"
```
