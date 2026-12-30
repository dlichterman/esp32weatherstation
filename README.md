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
