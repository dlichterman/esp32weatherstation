# esp32weatherstation

ESP32 weather station that posts to aws lambda

Fill out variables in the vars.h file for arduino, and in the Lambda function set the wunderground credentials and API key.

## Sensors

| Sensor | Connection |
|---|---|
| BME280 or BMP280 | I2C: SDA GPIO21, SCL GPIO22 |
| SHT40 | Same I2C pins, address 0x44 |
| DS18B20 | GPIO15 |
| Battery voltage | GPIO34, through a divider: 100k to battery+, 100k to GND |

Set the Lambda's `tempSensor` environment variable to choose the temperature sent to Weather Underground: `BME`, `DS` or `SHT`. `SHT` also uses the SHT40's humidity, and falls back to the BME280 if the SHT40 can't be read.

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
