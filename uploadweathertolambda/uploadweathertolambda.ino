#include <WiFi.h>
#include <Wire.h>
#include <BME280I2C.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <DS18B20.h>
#include <vars.h>

//Define sensors
BME280I2C bme;
DS18B20 ds(15);
constexpr uint8_t SHT40_ADDR = 0x44;  // some variants use 0x45 or 0x46

// Battery divider: battery+ -> R_TOP -> BATTERY_PIN -> R_BOTTOM -> GND
constexpr int BATTERY_PIN = 34;  // must be an ADC1 pin (GPIO32-39) to work with Wi-Fi
constexpr float R_TOP = 100000.0f;
constexpr float R_BOTTOM = 100000.0f;
constexpr float BATTERY_CAL = 1.0f;  // multimeter voltage / printed voltage

#define uS_TO_S_FACTOR 1000000ULL /* Conversion factor for micro seconds to seconds */
#define TIME_TO_SLEEP 300         /* Time ESP32 will go to sleep (in seconds) */
#define WIFI_TIMEOUT_MS 20000     /* Give up on Wi-Fi after this long and go back to sleep */
#define WIFI_FAST_TIMEOUT_MS 4000 /* Give up on the remembered router after this long and scan instead */

// Router details kept through deep sleep so most wake-ups can skip the scan
RTC_DATA_ATTR uint8_t wifiChannel = 0;  // 0 = nothing remembered
RTC_DATA_ATTR uint8_t wifiBssid[6];

int LED_BUILTIN = 2;

const char* ssid = WIFI_SSID;
const char* password = WIFI_PASSWORD;
String hostname = "ESP32WeatherStation";

bool metric = false;
int live = 2;     //Live flag - if 0, does not post to AWS. If 1, posts to AWS only. If 2, sends to wunderground

const char* lambdaurl = LAMBDA_URL;

/*
Method to print the reason by which ESP32
has been awaken from sleep
*/
void print_wakeup_reason() {
  esp_sleep_wakeup_cause_t wakeup_reason;

  wakeup_reason = esp_sleep_get_wakeup_cause();

  switch (wakeup_reason) {
    case ESP_SLEEP_WAKEUP_EXT0:     Serial.println("Wakeup caused by external signal using RTC_IO"); break;
    case ESP_SLEEP_WAKEUP_EXT1:     Serial.println("Wakeup caused by external signal using RTC_CNTL"); break;
    case ESP_SLEEP_WAKEUP_TIMER:    Serial.println("Wakeup caused by timer"); break;
    case ESP_SLEEP_WAKEUP_TOUCHPAD: Serial.println("Wakeup caused by touchpad"); break;
    case ESP_SLEEP_WAKEUP_ULP:      Serial.println("Wakeup caused by ULP program"); break;
    default:                        Serial.printf("Wakeup was not caused by deep sleep: %d\n", wakeup_reason); break;
  }

  pinMode (LED_BUILTIN, OUTPUT);
}

// Sensirion CRC-8: polynomial 0x31, init 0xFF
uint8_t crc8(const uint8_t *data, int len) {
  uint8_t crc = 0xFF;
  while (len--) {
    crc ^= *data++;
    for (int i = 0; i < 8; i++)
      crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1;
  }
  return crc;
}

bool readSHT40(float &tempC, float &humidity) {
  Wire.beginTransmission(SHT40_ADDR);
  Wire.write(0xFD);  // high-precision measurement, heater off
  if (Wire.endTransmission() != 0) return false;

  delay(10);  // measurement takes up to 8.3 ms

  uint8_t buf[6];
  if (Wire.requestFrom(SHT40_ADDR, (uint8_t)6) != 6) return false;
  for (uint8_t &b : buf) b = Wire.read();

  if (crc8(buf, 2) != buf[2] || crc8(buf + 3, 2) != buf[5]) return false;

  uint16_t rawT = (buf[0] << 8) | buf[1];
  uint16_t rawH = (buf[3] << 8) | buf[4];
  tempC = -45.0f + 175.0f * rawT / 65535.0f;
  humidity = constrain(-6.0f + 125.0f * rawH / 65535.0f, 0.0f, 100.0f);
  return true;
}

float readBatteryVoltage() {
  uint32_t sum = 0;
  for (int i = 0; i < 32; i++) sum += analogReadMilliVolts(BATTERY_PIN);
  return sum / 32.0f / 1000.0f * (R_TOP + R_BOTTOM) / R_BOTTOM * BATTERY_CAL;
}

bool waitForWiFi(unsigned long timeoutMs) {
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > timeoutMs) return false;
    delay(10);
  }
  Serial.printf("WiFi connected in %lu ms\n", millis() - start);
  return true;
}

bool connectWiFi() {
  WiFi.persistent(false);  // don't write the credentials to flash on every wake-up
  WiFi.mode(WIFI_STA);
#ifdef STATIC_IP
  IPAddress ip, gateway, subnet, dns;
  ip.fromString(STATIC_IP);
  gateway.fromString(STATIC_GATEWAY);
  subnet.fromString(STATIC_SUBNET);
  dns.fromString(STATIC_DNS);
  WiFi.config(ip, gateway, subnet, dns);
#else
  WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);
#endif
  WiFi.setHostname(hostname.c_str());

  if (wifiChannel != 0) {
    Serial.println("Connecting to remembered router");
    WiFi.begin(ssid, password, wifiChannel, wifiBssid);
    if (waitForWiFi(WIFI_FAST_TIMEOUT_MS)) return true;
    Serial.println("Remembered router failed");
    wifiChannel = 0;
    WiFi.disconnect();
    delay(100);
  }

  Serial.println("Scanning for WiFi");
  WiFi.begin(ssid, password);
  if (!waitForWiFi(WIFI_TIMEOUT_MS)) return false;

  wifiChannel = WiFi.channel();
  memcpy(wifiBssid, WiFi.BSSID(), sizeof(wifiBssid));
  return true;
}

void doWeather()
{
  // Read before Wi-Fi starts, because its current draw pulls the voltage down
  float battery = readBatteryVoltage();

  analogWrite(LED_BUILTIN, 5);
  if (!connectWiFi()) {
    Serial.println("WiFi timed out, trying again after sleep");
    analogWrite(LED_BUILTIN, LOW);
    return;
  }
  Serial.println(WiFi.localIP());
  Serial.print(WiFi.SSID());
  Serial.print(" RSSI ");
  Serial.print(WiFi.RSSI());
  Serial.println("");

  //Do weather stuff here and upload
  Wire.begin();
  bme.begin();
  switch(bme.chipModel())
  {
     case BME280::ChipModel_BME280:
       Serial.println("Found BME280 sensor! Success.");
       break;
     case BME280::ChipModel_BMP280:
       Serial.println("Found BMP280 sensor! No Humidity available.");
       break;
     default:
       Serial.println("Found UNKNOWN sensor! Error!");
  }

  float tempBME(NAN), hum(NAN), pres(NAN), tempDS(NAN);  
  BME280::TempUnit tempUnit(BME280::TempUnit_Celsius);
  BME280::PresUnit presUnit(BME280::PresUnit_inHg);
  bme.read(pres, tempBME, hum, tempUnit, presUnit);

  Serial.println("-- Default Test --");


  Serial.println();

  Serial.print("Temperature = ");
  Serial.print(tempBME);
  Serial.println(" *C");
  
  // Convert temperature to Fahrenheit
  Serial.print("Temperature = ");
  Serial.print(1.8 * tempBME + 32);
  Serial.println(" *F");
  
  Serial.print("Pressure = ");
  Serial.print(pres);
  Serial.println(" inHG");

  Serial.print("Humidity = ");
  Serial.print(hum);
  Serial.println(" %");

  float tempSHT(NAN), humSHT(NAN);
  if (readSHT40(tempSHT, humSHT))
    Serial.printf("SHT40: %.2f *C  %.1f %%RH\n", tempSHT, humSHT);
  else
    Serial.println("SHT40 read failed");

  Serial.printf("Battery: %.2f V\n", battery);

  while (ds.selectNext()) {
    uint8_t address[8];
    ds.getAddress(address);

    Serial.print("DS18B20 Address:");
    for (uint8_t i = 0; i < 8; i++) {
      Serial.print(" ");
      Serial.print(address[i]);
    }
    Serial.print(" ");
    tempDS = ds.getTempC();
    Serial.print(tempDS);
    
    Serial.println();
  }

  JsonDocument doc;

  doc["auth"]["ApiKey"] = LAMBDA_APIKEY;

  JsonObject data = doc["data"].to<JsonObject>();
  data["TemperatureBME"] = tempBME;
  data["TemperatureDS"] = tempDS;
  data["Pressure"] = pres;
  data["Humidity"] = hum;
  data["TemperatureSHT"] = tempSHT;
  data["HumiditySHT"] = humSHT;
  data["BatteryVoltage"] = battery;
  data["isLive"] = live;


  // Serialize the JSON document to a String
  String jsonPayload;
  serializeJson(doc, jsonPayload);

  Serial.println("Generated JSON Payload:");
  Serial.println(jsonPayload);

  if(live > 0)
  {
    NetworkClientSecure client;
    client.setInsecure(); 
    HTTPClient http;
    http.begin(client, lambdaurl);
    http.addHeader("Content-Type", "application/json");
    int httpResponseCode = http.POST(jsonPayload);
    Serial.print("HTTP Response code: ");
    Serial.println(httpResponseCode);
    String resp = http.getString();
    Serial.println("Payload:");
    Serial.println(resp);
    // Free resources
    http.end();
  }

  WiFi.disconnect();
  analogWrite(LED_BUILTIN, LOW);
}

void setup() {
  Serial.begin(115200);
  
  pinMode(15, INPUT_PULLUP);
  
  delay(50);  //Take some time to open up the Serial Monitor
    
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH,   ESP_PD_OPTION_OFF);
    // RTC memory stays on because it holds the remembered router
    esp_sleep_pd_config(ESP_PD_DOMAIN_XTAL,         ESP_PD_OPTION_OFF);


  //Print the wakeup reason for ESP32
  print_wakeup_reason();


  //Do work here
  doWeather();

  esp_sleep_enable_timer_wakeup(TIME_TO_SLEEP * uS_TO_S_FACTOR);
  Serial.println("Setup ESP32 to sleep for every " + String(TIME_TO_SLEEP) + " Seconds");

  Serial.println("Going to sleep now");
  Serial.flush();
  esp_deep_sleep_start();
  Serial.println("This will never be printed");
}

void loop() {
  //This is not going to be called
}
