/*
 * ESP32 Fish Feeder IoT Device
 * 
 * This code controls an automated fish feeder with:
 * - Bluetooth Low Energy (BLE) connectivity
 * - WiFi connectivity for remote monitoring
 * - Stepper motor control for food dispensing
 * - Water quality monitoring via turbidity sensor
 * - Real-time clock for scheduled feeding
 * - Persistent storage for schedules and data
 * - WiFi configuration via mobile app
 * - Over-the-air (OTA) firmware updates
 * - Device reset functionality
 * 
 * Hardware Requirements:
 * - ESP32 development board
 * - 28BYJ-48 Stepper motor with ULN2003 driver
 * - Turbidity sensor (analog)
 * - DS3231 RTC module
 * - LED status indicator
 * - 12V power supply
 * 
 * Pin Connections:
 * - Pin 14: IN1 (Stepper Motor)
 * - Pin 27: IN2 (Stepper Motor)
 * - Pin 26: IN3 (Stepper Motor)
 * - Pin 25: IN4 (Stepper Motor)
 * - Pin 34: Turbidity Sensor (Analog)
 * - Pin 2:  LED Status Indicator
 * 
 * Created for Flutter Fish Feeder App
 * Version: 1.0.0
 */

#include <BluetoothSerial.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <RTClib.h>
#include <Stepper.h>
#include <Preferences.h>
#include <Update.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>

// Hardware Configuration
const int stepsPerRevolution = 2048;  // 28BYJ-48 stepper motor
#define IN1 14
#define IN2 27
#define IN3 26
#define IN4 25
#define TURBIDITY_SENSOR_PIN 34
#define LED_STATUS_PIN 2

// Communication Configuration
#define DEVICE_NAME "ESP32_FishFeeder"
#define BLE_SERVICE_UUID "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHAR_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"

// WiFi Configuration - Will be set via mobile app
String wifiSSID = "";
String wifiPassword = "";
String serverUrl = "http://localhost:5000/api";  // Local .NET Core Web API

// BLE Configuration
BLEServer* pServer = NULL;
BLECharacteristic* pCharacteristic = NULL;
bool deviceConnected = false;
bool oldDeviceConnected = false;

// WiFi Configuration
bool wifiConnected = false;
unsigned long lastWifiCheck = 0;
const unsigned long wifiCheckInterval = 30000; // 30 seconds

// RTC Configuration
RTC_DS3231 rtc;
bool rtcAvailable = false;

// Motor Configuration
Stepper myStepper(stepsPerRevolution, IN1, IN3, IN2, IN4);
bool motorRunning = false;
bool motorLockout = false;
unsigned long lastMotorActivation = 0;
const unsigned long motorLockoutTime = 5000; // 5 seconds safety lockout

// Feeding Schedule Configuration
struct FeedingSchedule {
  String day;
  String time;
  int portion;
  bool enabled;
};

#define MAX_SCHEDULES 20
FeedingSchedule schedules[MAX_SCHEDULES];
int scheduleCount = 0;

// Water Quality Configuration
struct WaterQualityReading {
  unsigned long timestamp;
  float turbidity;
  String quality;
};

#define MAX_READINGS 100
WaterQualityReading waterQualityLog[MAX_READINGS];
int readingCount = 0;

// Preferences for persistent storage
Preferences preferences;
BluetoothSerial SerialBT;

// Timer variables
unsigned long lastAutoRunTime = 0;
const unsigned long autoInterval = 4UL * 60UL * 60UL * 1000UL; // 4 hours

// BLE Callback Classes
class MyServerCallbacks: public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) {
    deviceConnected = true;
    Serial.println("BLE Device Connected");
  }

  void onDisconnect(BLEServer* pServer) {
    deviceConnected = false;
    Serial.println("BLE Device Disconnected");
  }
};

class MyCallbacks: public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pCharacteristic) {
    std::string value = pCharacteristic->getValue();
    if (value.length() > 0) {
      String command = String(value.c_str());
      processCommand(command);
    }
  }
};

void setup() {
  Serial.begin(115200);
  Serial.println("ESP32 Fish Feeder Starting...");
  
  // Initialize preferences
  preferences.begin("fishfeeder", false);
  
  // Load saved preferences
  loadPreferences();
  
  // Initialize RTC
  if (!rtc.begin()) {
    Serial.println("RTC not found!");
    rtcAvailable = false;
  } else {
    rtcAvailable = true;
    Serial.println("RTC initialized successfully");
  }
  
  // Initialize motor pins
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);
  
  // Initialize turbidity sensor
  pinMode(TURBIDITY_SENSOR_PIN, INPUT);
  
  // Initialize Bluetooth
  SerialBT.begin("FishFeeder_" + WiFi.macAddress().substring(12));
  Serial.println("Bluetooth initialized: FishFeeder_" + WiFi.macAddress().substring(12));
  
  // Initialize WiFi only if credentials are available
  if (wifiSSID.length() > 0 && wifiPassword.length() > 0) {
    Serial.println("WiFi credentials found, attempting connection...");
    initWiFi();
  } else {
    Serial.println("No WiFi credentials found. Use Bluetooth to configure WiFi.");
    Serial.println("Device will operate in Bluetooth-only mode until WiFi is configured.");
  }
  
  // Load saved schedules
  loadSchedules();
  
  Serial.println("ESP32 Fish Feeder Ready!");
}

void loop() {
  // Handle BLE connections
  handleBLE();
  
  // Handle WiFi
  handleWiFi();
  
  // Handle Bluetooth Serial
  handleBluetoothSerial();
  
  // Check scheduled feedings
  checkScheduledFeedings();
  
  // Auto water quality check
  checkWaterQualityAuto();
  
  // Handle motor operations
  handleMotor();
  
  // Handle server API communication
  handleServerAPICommunication();
  
  delay(100);
}

void initBLE() {
  BLEDevice::init(DEVICE_NAME);
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  
  BLEService *pService = pServer->createService(BLE_SERVICE_UUID);
  pCharacteristic = pService->createCharacteristic(
    BLE_CHAR_UUID,
    BLECharacteristic::PROPERTY_READ |
    BLECharacteristic::PROPERTY_WRITE |
    BLECharacteristic::PROPERTY_NOTIFY
  );
  
  pCharacteristic->setCallbacks(new MyCallbacks());
  pCharacteristic->addDescriptor(new BLE2902());
  
  pService->start();
  
  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(BLE_SERVICE_UUID);
  pAdvertising->setScanResponse(false);
  pAdvertising->setMinPreferred(0x0);
  BLEDevice::startAdvertising();
  
  Serial.println("BLE initialized");
}

// Updated WiFi initialization function
void initWiFi() {
  if (wifiSSID.length() == 0 || wifiPassword.length() == 0) {
    Serial.println("No WiFi credentials available");
    wifiConnected = false;
    return;
  }
  
  Serial.print("Connecting to WiFi: ");
  Serial.println(wifiSSID);
  
  WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
  
  int attempts = 0;
  const int maxAttempts = 20; // 20 seconds timeout
  
  while (WiFi.status() != WL_CONNECTED && attempts < maxAttempts) {
    delay(1000);
    Serial.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
    Serial.println();
    Serial.println("WiFi connected successfully!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    
    // Send success message via Bluetooth if connected
    if (deviceConnected) {
      DynamicJsonDocument successDoc(256);
      successDoc["action"] = "wifi_connected";
      successDoc["ip_address"] = WiFi.localIP().toString();
      successDoc["ssid"] = wifiSSID;
      sendJsonResponse(successDoc);
    }
  } else {
    wifiConnected = false;
    Serial.println();
    Serial.println("WiFi connection failed!");
    
    // Send failure message via Bluetooth if connected
    if (deviceConnected) {
      DynamicJsonDocument failureDoc(256);
      failureDoc["action"] = "wifi_connection_failed";
      failureDoc["ssid"] = wifiSSID;
      failureDoc["error"] = "Connection timeout";
      sendJsonResponse(failureDoc);
    }
  }
}

void handleBLE() {
  if (deviceConnected) {
    // Send notifications if needed
    if (pCharacteristic->getValue().length() > 0) {
      pCharacteristic->notify();
    }
  }
  
  // Disconnecting
  if (!deviceConnected && oldDeviceConnected) {
    delay(500);
    pServer->startAdvertising();
    oldDeviceConnected = deviceConnected;
  }
  
  // Connecting
  if (deviceConnected && !oldDeviceConnected) {
    oldDeviceConnected = deviceConnected;
  }
}

void handleWiFi() {
  if (millis() - lastWifiCheck > wifiCheckInterval) {
    if (WiFi.status() != WL_CONNECTED) {
      wifiConnected = false;
      Serial.println("WiFi connection lost, attempting reconnection...");
      WiFi.reconnect();
    } else {
      wifiConnected = true;
    }
    lastWifiCheck = millis();
  }
}

void handleBluetoothSerial() {
  if (SerialBT.available()) {
    String command = SerialBT.readString();
    processCommand(command);
  }
}

void processCommand(String command) {
  Serial.println("Processing command: " + command);
  
  DynamicJsonDocument doc(1024);
  DeserializationError error = deserializeJson(doc, command);
  
  if (error) {
    Serial.println("JSON parsing failed");
    return;
  }
  
  String action = doc["action"];
  
  if (action == "feed_now") {
    manualFeed();
  } else if (action == "set_schedule") {
    setSchedule(doc);
  } else if (action == "delete_schedule") {
    deleteSchedule(doc);
  } else if (action == "get_schedules") {
    sendSchedules();
  } else if (action == "check_water_quality") {
    checkWaterQuality();
  } else if (action == "set_time") {
    setDeviceTime(doc);
  } else if (action == "get_status") {
    sendStatus();
  } else if (action == "set_wifi") {
    setWiFiCredentials(doc);
  } else if (action == "get_wifi_status") {
    getWiFiStatus();
  } else if (action == "check_firmware_update") {
    checkFirmwareUpdate();
  } else if (action == "update_firmware") {
    updateFirmware(doc);
  } else if (action == "reset_device") {
    resetDevice();
  }
}

void manualFeed() {
  if (motorLockout) {
    Serial.println("Motor is locked out");
    return;
  }
  
  Serial.println("Manual feeding activated");
  motorRunning = true;
  motorLockout = true;
  lastMotorActivation = millis();
  
  // Send confirmation via BLE
  sendResponse("feed_confirmation", "Manual feeding activated");
  
  // Send feeding data to server API if WiFi is available
  if (wifiConnected) {
    sendFeedingToServer("Manual", 1);
  }
}

void setSchedule(DynamicJsonDocument& doc) {
  if (scheduleCount >= MAX_SCHEDULES) {
    sendResponse("error", "Maximum schedules reached");
    return;
  }
  
  String day = doc["day"];
  String time = doc["time"];
  int portion = doc["portion"] | 1;
  
  // Validate time slot
  if (!isTimeSlotAvailable(day, time)) {
    sendResponse("error", "Time slot not available");
    return;
  }
  
  schedules[scheduleCount].day = day;
  schedules[scheduleCount].time = time;
  schedules[scheduleCount].portion = portion;
  schedules[scheduleCount].enabled = true;
  scheduleCount++;
  
  savePreferences();
  sendResponse("schedule_set", "Schedule set for " + day + " at " + time);
}

void deleteSchedule(DynamicJsonDocument& doc) {
  int index = doc["index"] | -1;
  
  if (index >= 0 && index < scheduleCount) {
    for (int i = index; i < scheduleCount - 1; i++) {
      schedules[i] = schedules[i + 1];
    }
    scheduleCount--;
    savePreferences();
    sendResponse("schedule_deleted", "Schedule deleted");
  } else {
    sendResponse("error", "Invalid schedule index");
  }
}

void checkScheduledFeedings() {
  if (!rtcAvailable) return;
  
  DateTime now = rtc.now();
  String currentDay = getDayString(now.dayOfTheWeek());
  String currentTime = formatTime(now.hour(), now.minute());
  
  for (int i = 0; i < scheduleCount; i++) {
    if (schedules[i].enabled && 
        schedules[i].day == currentDay && 
        schedules[i].time == currentTime) {
      executeScheduledFeeding(i);
    }
  }
}

void executeScheduledFeeding(int scheduleIndex) {
  Serial.println("Executing scheduled feeding: " + schedules[scheduleIndex].time);
  
  int portions = schedules[scheduleIndex].portion;
  for (int i = 0; i < portions; i++) {
    myStepper.step(stepsPerRevolution);
    delay(1000);
  }
  
  // Log feeding
  logFeeding(scheduleIndex);
  
  // Send notification if connected
  if (deviceConnected || wifiConnected) {
    sendResponse("feeding_executed", "Scheduled feeding completed");
  }
  
  // Send feeding data to server API if WiFi is available
  if (wifiConnected) {
    sendFeedingToServer("Scheduled", portions);
  }
}

// Function to send feeding data to server API
void sendFeedingToServer(String feedingType, int quantity) {
  if (!wifiConnected) {
    return; // No WiFi, skip server API communication
  }
  
  HTTPClient http;
  String feedingUrl = serverUrl + "/device/feeding";
  http.begin(feedingUrl);
  http.addHeader("Content-Type", "application/json");
  
  DynamicJsonDocument feedingDoc(512);
  feedingDoc["deviceId"] = WiFi.macAddress();
  feedingDoc["feedingType"] = feedingType;
  feedingDoc["quantity"] = quantity;
  feedingDoc["timestamp"] = millis();
  
  if (rtcAvailable) {
    DateTime now = rtc.now();
    feedingDoc["deviceTime"] = now.unixtime();
  }
  
  String feedingData;
  serializeJson(feedingDoc, feedingData);
  
  int httpResponseCode = http.POST(feedingData);
  if (httpResponseCode == 200) {
    Serial.println("Feeding data sent to server API successfully");
    
    // Send confirmation via BLE if connected
    if (deviceConnected) {
      DynamicJsonDocument confirmDoc(256);
      confirmDoc["action"] = "feeding_sent_to_server";
      confirmDoc["method"] = "server_api";
      confirmDoc["feeding_type"] = feedingType;
      confirmDoc["quantity"] = quantity;
      sendJsonResponse(confirmDoc);
    }
  } else {
    Serial.println("Failed to send feeding data to server API. HTTP: " + String(httpResponseCode));
  }
  
  http.end();
}

void checkWaterQuality() {
  int sensorValue = analogRead(TURBIDITY_SENSOR_PIN);
  float turbidity = map(sensorValue, 0, 4095, 0, 100); // Map to 0-100 scale
  
  String quality;
  if (turbidity < 30) {
    quality = "Good";
  } else if (turbidity < 70) {
    quality = "Average";
  } else {
    quality = "Poor";
  }
  
  // Store reading
  if (readingCount < MAX_READINGS) {
    waterQualityLog[readingCount].timestamp = millis();
    waterQualityLog[readingCount].turbidity = turbidity;
    waterQualityLog[readingCount].quality = quality;
    readingCount++;
  }
  
  // Send response via BLE
  DynamicJsonDocument doc(256);
  doc["action"] = "water_quality_result";
  doc["turbidity"] = turbidity;
  doc["quality"] = quality;
  doc["timestamp"] = millis();
  
  sendJsonResponse(doc);
  
  // Send to server API if WiFi is available
  if (wifiConnected) {
    sendWaterQualityToServer(turbidity, quality);
  }
  
  // Send notification if water quality is poor
  if (quality == "Poor") {
    sendResponse("water_quality_alert", "Water quality is poor - clean tank required");
  }
}

void checkWaterQualityAuto() {
  static unsigned long lastCheck = 0;
  if (millis() - lastCheck > 3600000) { // Check every hour
    checkWaterQuality();
    lastCheck = millis();
  }
}

// Function to send water quality reading to server API
void sendWaterQualityToServer(float turbidity, String quality) {
  if (!wifiConnected) {
    return; // No WiFi, skip server API communication
  }
  
  HTTPClient http;
  String waterQualityUrl = serverUrl + "/device/water-quality";
  http.begin(waterQualityUrl);
  http.addHeader("Content-Type", "application/json");
  
  DynamicJsonDocument waterQualityDoc(512);
  waterQualityDoc["deviceId"] = WiFi.macAddress();
  waterQualityDoc["turbidity"] = turbidity;
  waterQualityDoc["quality"] = quality;
  waterQualityDoc["timestamp"] = millis();
  
  String waterQualityData;
  serializeJson(waterQualityDoc, waterQualityData);
  
  int httpResponseCode = http.POST(waterQualityData);
  if (httpResponseCode == 200) {
    Serial.println("Water quality reading sent to server API successfully");
    
    // Send confirmation via BLE if connected
    if (deviceConnected) {
      DynamicJsonDocument confirmDoc(256);
      confirmDoc["action"] = "water_quality_sent_to_server";
      confirmDoc["method"] = "server_api";
      confirmDoc["turbidity"] = turbidity;
      confirmDoc["quality"] = quality;
      sendJsonResponse(confirmDoc);
    }
  } else {
    Serial.println("Failed to send water quality reading to server API. HTTP: " + String(httpResponseCode));
  }
  
  http.end();
}

void handleMotor() {
  if (motorRunning) {
    myStepper.step(stepsPerRevolution);
    motorRunning = false;
  }
  
  // Check motor lockout
  if (motorLockout && (millis() - lastMotorActivation > motorLockoutTime)) {
    motorLockout = false;
    Serial.println("Motor lockout released");
  }
}

void setDeviceTime(DynamicJsonDocument& doc) {
  if (!rtcAvailable) {
    sendResponse("error", "RTC not available");
    return;
  }
  
  int year = doc["year"];
  int month = doc["month"];
  int day = doc["day"];
  int hour = doc["hour"];
  int minute = doc["minute"];
  int second = doc["second"] | 0;
  
  rtc.adjust(DateTime(year, month, day, hour, minute, second));
  sendResponse("time_set", "Device time updated");
}

void sendSchedules() {
  DynamicJsonDocument doc(2048);
  doc["action"] = "schedules_response";
  
  JsonArray schedulesArray = doc.createNestedArray("schedules");
  for (int i = 0; i < scheduleCount; i++) {
    JsonObject schedule = schedulesArray.createNestedObject();
    schedule["index"] = i;
    schedule["day"] = schedules[i].day;
    schedule["time"] = schedules[i].time;
    schedule["portion"] = schedules[i].portion;
    schedule["enabled"] = schedules[i].enabled;
  }
  
  sendJsonResponse(doc);
}

// Function to send feeding schedules to server API
void sendSchedulesToServer() {
  if (!wifiConnected) {
    return; // No WiFi, skip server API communication
  }
  
  HTTPClient http;
  String schedulesUrl = serverUrl + "/device/schedule";
  http.begin(schedulesUrl);
  http.addHeader("Content-Type", "application/json");
  
  // Send each schedule individually
  for (int i = 0; i < scheduleCount; i++) {
    if (schedules[i].enabled) {
      DynamicJsonDocument scheduleDoc(512);
      scheduleDoc["deviceId"] = WiFi.macAddress();
      scheduleDoc["name"] = "Schedule_" + String(i + 1);
      scheduleDoc["time"] = schedules[i].time;
      scheduleDoc["quantity"] = schedules[i].portion;
      scheduleDoc["isActive"] = schedules[i].enabled;
      scheduleDoc["isRepeating"] = true;
      scheduleDoc["daysOfWeek"] = schedules[i].day;
      
      String scheduleData;
      serializeJson(scheduleDoc, scheduleData);
      
      int httpResponseCode = http.POST(scheduleData);
      if (httpResponseCode == 200) {
        Serial.println("Schedule " + String(i + 1) + " sent to server API successfully");
      } else {
        Serial.println("Failed to send schedule " + String(i + 1) + " to server API. HTTP: " + String(httpResponseCode));
      }
    }
  }
  
  http.end();
  
  // Send confirmation via BLE if connected
  if (deviceConnected) {
    DynamicJsonDocument confirmDoc(256);
    confirmDoc["action"] = "schedules_sent_to_server";
    confirmDoc["method"] = "server_api";
    confirmDoc["schedule_count"] = scheduleCount;
    sendJsonResponse(confirmDoc);
  }
}

void sendStatus() {
  DynamicJsonDocument doc(512);
  doc["action"] = "status_response";
  doc["wifi_connected"] = wifiConnected;
  doc["ble_connected"] = deviceConnected;
  doc["rtc_available"] = rtcAvailable;
  doc["motor_locked"] = motorLockout;
  doc["schedule_count"] = scheduleCount;
  doc["reading_count"] = readingCount;
  
  if (rtcAvailable) {
    DateTime now = rtc.now();
    doc["current_time"] = formatTime(now.hour(), now.minute());
    doc["current_day"] = getDayString(now.dayOfTheWeek());
  }
  
  sendJsonResponse(doc);
}

void sendResponse(String action, String message) {
  DynamicJsonDocument doc(256);
  doc["action"] = action;
  doc["message"] = message;
  doc["timestamp"] = millis();
  
  sendJsonResponse(doc);
}

void sendJsonResponse(DynamicJsonDocument& doc) {
  String jsonString;
  serializeJson(doc, jsonString);
  
  // Send via BLE if connected
  if (deviceConnected && pCharacteristic) {
    pCharacteristic->setValue(jsonString.c_str());
    pCharacteristic->notify();
  }
  
  // Send via Bluetooth Serial
  SerialBT.println(jsonString);
  
  // Send via WiFi if available
  if (wifiConnected) {
    sendToServer(jsonString);
  }
  
  Serial.println("Response sent: " + jsonString);
}

void sendToServer(String data) {
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    http.begin(serverUrl);
    http.addHeader("Content-Type", "application/json");
    
    int httpResponseCode = http.POST(data);
    if (httpResponseCode > 0) {
      Serial.println("HTTP Response code: " + String(httpResponseCode));
    } else {
      Serial.println("HTTP Error: " + http.errorToString(httpResponseCode));
    }
    
    http.end();
  }
}

bool isTimeSlotAvailable(String day, String time) {
  for (int i = 0; i < scheduleCount; i++) {
    if (schedules[i].day == day && schedules[i].time == time) {
      return false;
    }
  }
  return true;
}

String getDayString(int dayOfWeek) {
  switch (dayOfWeek) {
    case 1: return "MON";
    case 2: return "TUE";
    case 3: return "WED";
    case 4: return "THU";
    case 5: return "FRI";
    case 6: return "SAT";
    case 7: return "SUN";
    default: return "MON";
  }
}

String formatTime(int hour, int minute) {
  char timeStr[6];
  sprintf(timeStr, "%02d:%02d", hour, minute);
  return String(timeStr);
}

void logFeeding(int scheduleIndex) {
  // Log feeding event for later syncing
  DynamicJsonDocument doc(256);
  doc["type"] = "feeding_log";
  doc["schedule_index"] = scheduleIndex;
  doc["timestamp"] = millis();
  doc["portions"] = schedules[scheduleIndex].portion;
  
  String logEntry;
  serializeJson(doc, logEntry);
  
  // Store in preferences for offline operation
  String key = "feeding_log_" + String(millis());
  preferences.putString(key.c_str(), logEntry);
}

void loadPreferences() {
  // Load WiFi credentials
  wifiSSID = preferences.getString("wifi_ssid", "");
  wifiPassword = preferences.getString("wifi_password", "");
  serverUrl = preferences.getString("server_url", "http://localhost:5000/api");
  
  // Load schedules
  scheduleCount = preferences.getInt("schedule_count", 0);
  for (int i = 0; i < scheduleCount; i++) {
    String key = "schedule_" + String(i);
    String scheduleData = preferences.getString(key.c_str(), "");
    
    if (scheduleData.length() > 0) {
      DynamicJsonDocument doc(256);
      deserializeJson(doc, scheduleData);
      
      schedules[i].day = doc["day"].as<String>();
      schedules[i].time = doc["time"].as<String>();
      schedules[i].portion = doc["portion"] | 1;
      schedules[i].enabled = doc["enabled"] | true;
    }
  }
  
  // Load water quality readings
  readingCount = preferences.getInt("reading_count", 0);
  for (int i = 0; i < readingCount; i++) {
    String key = "reading_" + String(i);
    String readingData = preferences.getString(key.c_str(), "");
    
    if (readingData.length() > 0) {
      DynamicJsonDocument doc(256);
      deserializeJson(doc, readingData);
      
      waterQualityLog[i].timestamp = doc["timestamp"] | 0;
      waterQualityLog[i].turbidity = doc["turbidity"] | 0.0;
      waterQualityLog[i].quality = doc["quality"].as<String>();
    }
  }
}

void savePreferences() {
  // Save WiFi credentials
  preferences.putString("wifi_ssid", wifiSSID);
  preferences.putString("wifi_password", wifiPassword);
  preferences.putString("server_url", serverUrl);
  
  // Save schedules
  preferences.putInt("schedule_count", scheduleCount);
  for (int i = 0; i < scheduleCount; i++) {
    DynamicJsonDocument doc(256);
    doc["day"] = schedules[i].day;
    doc["time"] = schedules[i].time;
    doc["portion"] = schedules[i].portion;
    doc["enabled"] = schedules[i].enabled;
    
    String scheduleData;
    serializeJson(doc, scheduleData);
    
    String key = "schedule_" + String(i);
    preferences.putString(key.c_str(), scheduleData);
  }
  
  // Save water quality readings
  preferences.putInt("reading_count", readingCount);
  for (int i = 0; i < readingCount; i++) {
    DynamicJsonDocument doc(256);
    doc["timestamp"] = waterQualityLog[i].timestamp;
    doc["turbidity"] = waterQualityLog[i].turbidity;
    doc["quality"] = waterQualityLog[i].quality;
    
    String readingData;
    serializeJson(doc, readingData);
    
    String key = "reading_" + String(i);
    preferences.putString(key.c_str(), readingData);
  }
}

// New functions for WiFi configuration and OTA updates
// Enhanced WiFi credentials function
void setWiFiCredentials(DynamicJsonDocument& doc) {
  String newSSID = doc["ssid"].as<String>();
  String newPassword = doc["password"].as<String>();
  String newServerUrl = doc["server_url"] | serverUrl;
  
  if (newSSID.length() > 0 && newPassword.length() > 0) {
    Serial.println("Updating WiFi credentials...");
    
    // Disconnect current WiFi if connected
    if (WiFi.status() == WL_CONNECTED) {
      WiFi.disconnect();
      wifiConnected = false;
      Serial.println("Disconnected from current WiFi");
    }
    
    // Update credentials
    wifiSSID = newSSID;
    wifiPassword = newPassword;
    serverUrl = newServerUrl;
    
    // Save to preferences
    savePreferences();
    Serial.println("WiFi credentials saved to preferences");
    
    // Send confirmation via Bluetooth
    DynamicJsonDocument confirmDoc(256);
    confirmDoc["action"] = "wifi_credentials_saved";
    confirmDoc["ssid"] = wifiSSID;
    confirmDoc["server_url"] = serverUrl;
    sendJsonResponse(confirmDoc);
    
    // Attempt to connect with new credentials
    Serial.println("Attempting to connect with new credentials...");
    initWiFi();
    
  } else {
    Serial.println("Invalid WiFi credentials provided");
    sendResponse("error", "Invalid WiFi credentials provided");
  }
}

void getWiFiStatus() {
  DynamicJsonDocument doc(512);
  doc["action"] = "wifi_status_response";
  doc["ssid"] = wifiSSID;
  doc["connected"] = wifiConnected;
  doc["ip_address"] = WiFi.localIP().toString();
  doc["signal_strength"] = WiFi.RSSI();
  doc["server_url"] = serverUrl;
  
  sendJsonResponse(doc);
}

void checkFirmwareUpdate() {
  if (!wifiConnected) {
    sendResponse("error", "WiFi not connected - cannot check for updates via server API");
    return;
  }
  
  HTTPClient http;
  String checkUrl = serverUrl + "/firmware/check";
  http.begin(checkUrl);
  http.addHeader("Content-Type", "application/json");
  
  // Send current firmware version
  DynamicJsonDocument versionDoc(256);
  versionDoc["deviceId"] = WiFi.macAddress();
  versionDoc["currentVersion"] = "1.0.0";
  
  String versionData;
  serializeJson(versionDoc, versionData);
  
  int httpResponseCode = http.POST(versionData);
  
  if (httpResponseCode == 200) {
    String response = http.getString();
    DynamicJsonDocument responseDoc(512);
    deserializeJson(responseDoc, response);
    
    // Handle .NET Core API response format
    if (responseDoc["success"] == true && responseDoc["data"] != nullptr) {
      var data = responseDoc["data"];
      if (data["updateAvailable"] == true) {
        String newVersion = data["newVersion"].as<String>();
        String updateUrl = data["updateUrl"].as<String>();
        
        DynamicJsonDocument updateInfoDoc(512);
        updateInfoDoc["action"] = "firmware_update_available";
        updateInfoDoc["current_version"] = "1.0.0";
        updateInfoDoc["new_version"] = newVersion;
        updateInfoDoc["update_url"] = updateUrl;
        updateInfoDoc["update_size"] = data["updateSize"] | 0;
        updateInfoDoc["update_method"] = "server_api";
        
        sendJsonResponse(updateInfoDoc);
      } else {
        sendResponse("firmware_check", "Firmware is up to date");
      }
    } else {
      sendResponse("error", "Invalid response from server API");
    }
  } else {
    sendResponse("error", "Failed to check for firmware updates via server API. HTTP: " + String(httpResponseCode));
  }
  
  http.end();
}

void updateFirmware(DynamicJsonDocument& doc) {
  if (!wifiConnected) {
    sendResponse("error", "WiFi not connected - cannot update firmware via server API");
    return;
  }
  
  String updateUrl = doc["update_url"].as<String>();
  if (updateUrl.length() == 0) {
    sendResponse("error", "No update URL provided");
    return;
  }
  
  sendResponse("firmware_update_started", "Starting firmware update via server API...");
  
  // Perform OTA update
  HTTPClient http;
  http.begin(updateUrl);
  
  int httpResponseCode = http.GET();
  if (httpResponseCode == 200) {
    int contentLength = http.getSize();
    
    if (contentLength > 0) {
      if (Update.begin(contentLength)) {
        size_t written = Update.writeStream(http.getStream());
        if (written == contentLength) {
          if (Update.end()) {
            sendResponse("firmware_update_success", "Firmware updated successfully via server API. Device will restart.");
            delay(2000);
            ESP.restart();
          } else {
            sendResponse("error", "Firmware update failed during verification");
          }
        } else {
          sendResponse("error", "Firmware update failed - incomplete download");
          Update.abort();
        }
      } else {
        sendResponse("error", "Firmware update failed - insufficient space");
      }
    } else {
      sendResponse("error", "Firmware update failed - invalid content length");
    }
  } else {
    sendResponse("error", "Firmware update failed - HTTP error: " + String(httpResponseCode));
  }
  
  http.end();
}

// New function to sync time with server API
void syncTimeWithServer() {
  if (!wifiConnected) {
    Serial.println("WiFi not connected - cannot sync time with server API");
    return;
  }
  
  HTTPClient http;
  String timeUrl = serverUrl + "/time/sync";
  http.begin(timeUrl);
  http.addHeader("Content-Type", "application/json");
  
  // Send current device time
  DynamicJsonDocument timeDoc(256);
  if (rtcAvailable) {
    DateTime now = rtc.now();
    timeDoc["deviceId"] = WiFi.macAddress();
    timeDoc["deviceTime"] = now.unixtime();
  }
  
  String timeData;
  serializeJson(timeDoc, timeData);
  
  int httpResponseCode = http.POST(timeData);
  
  if (httpResponseCode == 200) {
    String response = http.getString();
    DynamicJsonDocument responseDoc(512);
    deserializeJson(responseDoc, response);
    
    // Handle .NET Core API response format
    if (responseDoc["success"] == true && responseDoc["data"] != nullptr) {
      var data = responseDoc["data"];
      if (data["serverTime"] != nullptr && rtcAvailable) {
        unsigned long serverTime = data["serverTime"];
        DateTime serverDateTime = DateTime(serverTime);
        
        // Update RTC with server time
        rtc.adjust(serverDateTime);
        
        Serial.println("Time synchronized with server API");
        
        // Send confirmation via BLE if connected
        if (deviceConnected) {
          DynamicJsonDocument confirmDoc(256);
          confirmDoc["action"] = "time_sync_success";
          confirmDoc["method"] = "server_api";
          confirmDoc["server_time"] = serverTime;
          sendJsonResponse(confirmDoc);
        }
      }
    } else {
      Serial.println("Invalid response from server API");
    }
  } else {
    Serial.println("Failed to sync time with server API. HTTP: " + String(httpResponseCode));
  }
  
  http.end();
}

// Updated setDeviceTime function - now only used when WiFi is not available
void setDeviceTime(DynamicJsonDocument& doc) {
  if (!rtcAvailable) {
    sendResponse("error", "RTC not available");
    return;
  }
  
  // If WiFi is available, prefer server API for time sync
  if (wifiConnected) {
    sendResponse("info", "WiFi available - time sync will be handled via server API");
    return;
  }
  
  // Only set time via Bluetooth when WiFi is not available
  int year = doc["year"];
  int month = doc["month"];
  int day = doc["day"];
  int hour = doc["hour"];
  int minute = doc["minute"];
  int second = doc["second"] | 0;
  
  rtc.adjust(DateTime(year, month, day, hour, minute, second));
  sendResponse("time_set", "Device time updated via Bluetooth (WiFi not available)");
}

void resetDevice() {
  sendResponse("device_reset", "Device will reset to factory defaults in 3 seconds...");
  delay(3000);
  
  // Clear all preferences
  preferences.clear();
  
  // Restart device
  ESP.restart();
}

// New function to handle server API communication for all operations
void handleServerAPICommunication() {
  if (!wifiConnected) {
    return; // No WiFi, skip server API communication
  }
  
  static unsigned long lastServerSync = 0;
  const unsigned long serverSyncInterval = 300000; // 5 minutes
  
  if (millis() - lastServerSync > serverSyncInterval) {
    // Sync time with server
    syncTimeWithServer();
    
    // Check for firmware updates
    checkFirmwareUpdate();
    
    // Send device status to server
    sendDeviceStatusToServer();
    
    // Send feeding schedules to server
    sendSchedulesToServer();
    
    lastServerSync = millis();
  }
}

// Function to send device status to server
void sendDeviceStatusToServer() {
  if (!wifiConnected) {
    return;
  }
  
  HTTPClient http;
  String statusUrl = serverUrl + "/device/status";
  http.begin(statusUrl);
  http.addHeader("Content-Type", "application/json");
  
  DynamicJsonDocument statusDoc(1024);
  statusDoc["deviceId"] = WiFi.macAddress();
  statusDoc["wifiConnected"] = wifiConnected;
  statusDoc["bleConnected"] = deviceConnected;
  statusDoc["rtcAvailable"] = rtcAvailable;
  statusDoc["motorLocked"] = motorLockout;
  statusDoc["scheduleCount"] = scheduleCount;
  statusDoc["readingCount"] = readingCount;
  
  if (rtcAvailable) {
    DateTime now = rtc.now();
    statusDoc["currentTime"] = now.unixtime();
    statusDoc["currentDay"] = getDayString(now.dayOfTheWeek());
  }
  
  // Add WiFi-specific information
  if (wifiConnected) {
    statusDoc["ipAddress"] = WiFi.localIP().toString();
    statusDoc["ssid"] = wifiSSID;
    statusDoc["signalStrength"] = WiFi.RSSI();
  }
  
  String statusData;
  serializeJson(statusDoc, statusData);
  
  int httpResponseCode = http.POST(statusData);
  if (httpResponseCode == 200) {
    Serial.println("Device status sent to server API successfully");
    
    // Send confirmation via BLE if connected
    if (deviceConnected) {
      DynamicJsonDocument confirmDoc(256);
      confirmDoc["action"] = "status_sent_to_server";
      confirmDoc["method"] = "server_api";
      confirmDoc["timestamp"] = millis();
      sendJsonResponse(confirmDoc);
    }
  } else {
    Serial.println("Failed to send device status to server API. HTTP: " + String(httpResponseCode));
  }
  
  http.end();
}
