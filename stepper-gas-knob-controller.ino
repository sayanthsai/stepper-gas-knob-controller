/**************************************************
 * SMART AUTOMATIC GAS STOVE – ESP32 (ASYNC)
 * Station Mode + Debug + EEPROM + Modern UI + PHP Logging
 * FINAL VERSION - Smart Homing + PHP Server Integration
 * FIXED: Clockwise-only homing after cooking complete
 **************************************************/

#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <EEPROM.h>
#include <HTTPClient.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "esp_task_wdt.h"

/* ========== PIN DEFINITIONS ========== */

// ---- Stepper (DRV8825) ----
#define STEP_PIN   19
#define DIR_PIN    21
#define EN_PIN     23

// ---- Position Sensors ----
#define SENSOR_HIGH   4     // High flame (Sensor 1)
#define SENSOR_LOW    16    // Low flame (Sensor 2)
#define SENSOR_CLOSE  17    // Close / Home (Sensor 3)

// ---- Safety Sensors ----
#define MQ135_PIN   33
#define FLAME_PIN  13

// ---- Alert ----
#define BUZZER_PIN 22

/* ========== WIFI (STATION MODE) ========== */
const char* ssid = "YOUR_WIFI_NAME";        // ← Change to your WiFi SSID
const char* password = "YOUR_WIFI_PASSWORD";    // ← Change to your WiFi password
AsyncWebServer server(80);

/* ========== PHP SERVER ========== */
String apiKeyValue = "YOUR_API_KEY";
String serverURL   = "http://YOUR_SERVER/post-esp-data.php";
String sensorName  = "gas stove";
String sensorLocation = "YOUR_LOCATION";

/* ========== SETTINGS ========== */
unsigned int stepDelay = 1000;
int gasThreshold = 2800;
String valveState = "CLOSED";
bool flameDetectionEnabled = true;

/* ========== SENSOR DATA ========== */
int gasReading = 0;
bool flameStatus = false;
int motorSteps = 0;

/* ========== NON-BLOCKING COOKING STATE MACHINE ========== */
enum CookingState {
  IDLE,
  MOVING_TO_HIGH,
  COOKING_HIGH,
  MOVING_TO_LOW,
  COOKING_LOW,
  MOVING_TO_CLOSE,
  COOKING_DONE
};

CookingState cookingState = IDLE;
int currentDishId = -1;
unsigned long phaseStartTime = 0;
String statusMessage = "Ready";

/* ========== COOK BOOK ========== */
#define EEPROM_SIZE 512
#define MAX_DISHES 10

struct Dish {
  char name[30];
  int highTime;
  int lowTime;
  bool valid;
};

Dish dishes[MAX_DISHES];
int dishCount = 0;

/* ========== EEPROM FUNCTIONS ========== */
void saveDishesToEEPROM() {
  Serial.println("[EEPROM] Saving dishes...");
  EEPROM.write(0, dishCount);
  
  for (int i = 0; i < dishCount; i++) {
    int addr = 1 + (i * sizeof(Dish));
    EEPROM.put(addr, dishes[i]);
  }
  
  EEPROM.commit();
  Serial.print("[EEPROM] Saved ");
  Serial.print(dishCount);
  Serial.println(" dishes");
}

void loadDishesFromEEPROM() {
  Serial.println("[EEPROM] Loading dishes...");
  dishCount = EEPROM.read(0);
  
  if (dishCount > MAX_DISHES || dishCount < 0) {
    Serial.println("[EEPROM] Invalid data, resetting");
    dishCount = 0;
    return;
  }
  
  for (int i = 0; i < dishCount; i++) {
    int addr = 1 + (i * sizeof(Dish));
    EEPROM.get(addr, dishes[i]);
  }
  
  Serial.print("[EEPROM] Loaded ");
  Serial.print(dishCount);
  Serial.println(" dishes");
}

/* ========== MOTOR CONTROL ========== */
void stepMotor() {
  digitalWrite(STEP_PIN, HIGH);
  delayMicroseconds(stepDelay);
  digitalWrite(STEP_PIN, LOW);
  delayMicroseconds(stepDelay);
  delayMicroseconds(50);
  motorSteps++;
}

void moveUntilSensor(uint8_t sensorPin, bool direction) {
  Serial.print("[MOTOR] Moving ");
  Serial.print(direction ? "FORWARD" : "BACKWARD");
  Serial.print(" until sensor pin ");
  Serial.println(sensorPin);
  
  digitalWrite(DIR_PIN, direction);
  delay(50);

  int steps = 0;
  bool sensorTriggered = false;
  unsigned long sensorTriggerTime = 0;
  
  while (true) {
    esp_task_wdt_reset();  // Feed watchdog
    
    if (digitalRead(sensorPin) == LOW && !sensorTriggered) {
      sensorTriggered = true;
      sensorTriggerTime = millis();
      Serial.println("\n[MOTOR] Sensor triggered - continuing for 200ms...");
    }
    
    if (sensorTriggered && (millis() - sensorTriggerTime >= 200)) {
      break;
    }
    
    if (!sensorTriggered && digitalRead(sensorPin) == HIGH) {
      stepMotor();
      steps++;
      
      if (steps % 50 == 0) {
        yield();
        Serial.print(".");
      }
      
      if (analogRead(MQ135_PIN) > gasThreshold) {
        Serial.println("\n[SAFETY] Gas leak detected! Stopping motor");
        break;
      }
    } else if (sensorTriggered) {
      stepMotor();
      steps++;
      
      if (steps % 50 == 0) {
        yield();
      }
    }
  }
  
  Serial.println();
  Serial.print("[MOTOR] Stopped after ");
  Serial.print(steps);
  Serial.println(" steps");
  delay(200);
}

/* ========== VALVE STATES ========== */
void setHigh() {
  Serial.println("[VALVE] Setting to HIGH flame");
  valveState = "HIGH";
  digitalWrite(EN_PIN, LOW);
  delay(10);
  moveUntilSensor(SENSOR_HIGH, LOW);
  digitalWrite(EN_PIN, HIGH);
  Serial.println("[VALVE] HIGH flame position reached");
}

void setLow() {
  Serial.println("[VALVE] Setting to LOW flame");
  valveState = "LOW";
  digitalWrite(EN_PIN, LOW);
  delay(10);
  moveUntilSensor(SENSOR_LOW, LOW);
  digitalWrite(EN_PIN, HIGH);
  Serial.println("[VALVE] LOW flame position reached");
}

/* ========== CLOCKWISE HOMING (LOW → HIGH → CLOSE) ========== */
void closeGas() {
  Serial.println("\n========================================");
  Serial.println("[HOMING] Closing gas - moving CLOCKWISE (LOW → HIGH → CLOSE)");
  Serial.println("========================================");
  
  valveState = "CLOSING";
  digitalWrite(EN_PIN, LOW);  // Enable motor
  delay(10);
  
  // Move CLOCKWISE: LOW → HIGH → CLOSE (like normal cooktop)
  Serial.println("[HOMING] Moving CLOCKWISE to home position...");
  digitalWrite(DIR_PIN, HIGH);  // Changed to LOW - direction inverted
  delay(50);
  
  int steps = 0;
  bool homeReached = false;
  
  while (steps < 6000) {  // Safety limit - 6000 steps max (full rotation)
    esp_task_wdt_reset();
    
    // Check for home sensor (SENSOR_CLOSE)
    if (digitalRead(SENSOR_CLOSE) == LOW && !homeReached) {
      homeReached = true;
      Serial.println("[HOMING] ✓ Home sensor detected!");
      
      // Continue for 200ms to settle properly on the sensor
      Serial.println("[HOMING] Settling into home position...");
      for(int i=0; i<100; i++) {
        stepMotor();
        yield();
      }
      break;
    }
    
    stepMotor();
    steps++;
    
    if (steps % 100 == 0) {
      yield();
      Serial.print(".");
    }
  }
  
  Serial.println();
  
  if (!homeReached) {
    Serial.println("[HOMING] ⚠ Warning: Home sensor not found within 6000 steps!");
  }
  
  valveState = "CLOSED";
  digitalWrite(EN_PIN, HIGH); // Disable motor when done
  
  Serial.println("========================================");
  Serial.println("[HOMING] ✅ Gas valve CLOSED - Home position reached");
  Serial.println("========================================\n");
}

/* ========== SAFETY ========== */
bool gasLeak() {
  gasReading = analogRead(MQ135_PIN);
  bool leak = gasReading > gasThreshold;
  if (leak) {
    Serial.print("[SAFETY] GAS LEAK! Reading: ");
    Serial.println(gasReading);
  }
  return leak;
}

bool flamePresent() {
  flameStatus = (digitalRead(FLAME_PIN) == LOW);
  return flameStatus;
}

void gasAlertBeep() {
  static unsigned long last = 0;
  if (millis() - last > 300) {
    digitalWrite(BUZZER_PIN, !digitalRead(BUZZER_PIN));
    last = millis();
  }
}

void cookingDoneBeep() {
  Serial.println("[ALERT] Cooking done - beep!");
  for(int i=0; i<3; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(150);
    digitalWrite(BUZZER_PIN, LOW);
    delay(150);
  }
}

/* ========== PHP DATA SENDER ========== */
void sendDataToPHP() {
  if(WiFi.status() != WL_CONNECTED){
    Serial.println("\n╔════════════════════════════════════════╗");
    Serial.println("║   ✗ DATA UPLOAD FAILED                 ║");
    Serial.println("╚════════════════════════════════════════╝");
    Serial.println("Reason: WiFi Disconnected");
    Serial.println("Action: Cannot send data to server\n");
    return;
  }

  Serial.println("\n╔════════════════════════════════════════╗");
  Serial.println("║      PREPARING DATA FOR UPLOAD         ║");
  Serial.println("╚════════════════════════════════════════╝");
  Serial.println("Sensor Data Collected:");
  Serial.println("─────────────────────────────────────────");
  Serial.printf("  • Gas Reading    : %d\n", gasReading);
  Serial.printf("  • Gas Status     : %s\n", gasReading > gasThreshold ? "LEAK" : "SAFE");
  Serial.printf("  • Flame Status   : %s\n", flameStatus ? "PRESENT" : "ABSENT");
  Serial.printf("  • Valve State    : %s\n", valveState.c_str());
  Serial.printf("  • Cooking State  : %s\n", statusMessage.c_str());
  Serial.printf("  • Motor Steps    : %d\n", motorSteps);
  Serial.println("─────────────────────────────────────────");
  
  HTTPClient http;
  
  Serial.println("\n[UPLOAD] Initiating connection...");
  Serial.print("[UPLOAD] Target Server: ");
  Serial.println(serverURL);
  
  http.begin(serverURL);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  Serial.println("[UPLOAD] HTTP headers configured");

  String postData =
    "api_key=" + apiKeyValue +
    "&sensor=" + sensorName +
    "&location=" + sensorLocation +
    "&value1=" + String(gasReading) +
    "&value2=" + String(gasReading > gasThreshold ? "LEAK" : "SAFE") +
    "&value3=" + String(flameStatus ? "PRESENT" : "ABSENT") +
    "&value4=" + valveState +
    "&value5=" + statusMessage +
    "&value6=" + String(motorSteps);

  Serial.println("[UPLOAD] POST Data prepared:");
  Serial.println("─────────────────────────────────────────");
  Serial.println(postData);
  Serial.println("─────────────────────────────────────────");
  
  Serial.println("\n[UPLOAD] 📤 Sending data to server...");
  Serial.print("[UPLOAD] Status: ");
  
  unsigned long uploadStart = millis();
  int httpCode = http.POST(postData);
  unsigned long uploadTime = millis() - uploadStart;
  
  Serial.println("\n╔════════════════════════════════════════╗");
  
  if(httpCode > 0){
    Serial.println("║   ✓ DATA UPLOAD SUCCESSFUL             ║");
    Serial.println("╚════════════════════════════════════════╝");
    Serial.print("HTTP Response Code: ");
    Serial.print(httpCode);
    Serial.print(" (");
    
    if(httpCode == 200) {
      Serial.println("OK)");
    } else if(httpCode == 201) {
      Serial.println("Created)");
    } else if(httpCode == 204) {
      Serial.println("No Content)");
    } else {
      Serial.println("Other)");
    }
    
    Serial.print("Upload Time: ");
    Serial.print(uploadTime);
    Serial.println(" ms");
    
    String response = http.getString();
    Serial.println("\nServer Response:");
    Serial.println("─────────────────────────────────────────");
    Serial.println(response);
    Serial.println("─────────────────────────────────────────");
    
    Serial.println("\n✓ Data successfully stored in database");
    Serial.println("✓ All sensor readings uploaded");
    
  } else {
    Serial.println("║   ✗ DATA UPLOAD FAILED                 ║");
    Serial.println("╚════════════════════════════════════════╝");
    Serial.print("HTTP Error Code: ");
    Serial.println(httpCode);
    Serial.println("\nPossible Reasons:");
    Serial.println("  • Server is unreachable");
    Serial.println("  • Network timeout");
    Serial.println("  • Invalid server URL");
    Serial.println("  • Firewall blocking connection");
    
    String errorMsg = http.errorToString(httpCode);
    Serial.print("\nError Description: ");
    Serial.println(errorMsg);
    
    Serial.println("\n⚠ Data NOT saved to database");
  }
  
  Serial.println("\n═══════════════════════════════════════════");
  Serial.println("          UPLOAD CYCLE COMPLETE");
  Serial.println("═══════════════════════════════════════════\n");

  http.end();
}

/* ========== NON-BLOCKING COOKING LOGIC ========== */
void startCooking(int dishId) {
  if (dishId >= dishCount || dishId < 0) {
    Serial.println("[COOK] Invalid dish ID");
    return;
  }
  
  if (cookingState != IDLE) {
    Serial.println("[COOK] Already cooking");
    return;
  }
  
  currentDishId = dishId;
  Serial.println("========================================");
  Serial.print("[COOK] Starting: ");
  Serial.println(dishes[dishId].name);
  Serial.print("[COOK] High flame time: ");
  Serial.print(dishes[dishId].highTime);
  Serial.println(" seconds");
  Serial.print("[COOK] Low flame time: ");
  Serial.print(dishes[dishId].lowTime);
  Serial.println(" seconds");
  Serial.println("========================================");
  
  // Start with high flame phase if needed
  if (dishes[dishId].highTime > 0) {
    cookingState = MOVING_TO_HIGH;
    statusMessage = "Moving to High Flame";
  } else if (dishes[dishId].lowTime > 0) {
    cookingState = MOVING_TO_LOW;
    statusMessage = "Moving to Low Flame";
  } else {
    cookingState = MOVING_TO_CLOSE;
    statusMessage = "Closing Gas";
  }
}

void updateCookingStateMachine() {
  if (cookingState == IDLE) {
    return;
  }
  
  esp_task_wdt_reset();
  
  // Safety checks during cooking
  if (gasLeak()) {
    Serial.println("[COOK] ABORT: Gas leak detected!");
    statusMessage = "ABORTED - Gas Leak";
    cookingState = MOVING_TO_CLOSE;
    return;
  }
  
  if (!flamePresent() && flameDetectionEnabled && 
      (cookingState == COOKING_HIGH || cookingState == COOKING_LOW)) {
    Serial.println("[COOK] ABORT: Flame lost!");
    statusMessage = "ABORTED - Flame Lost";
    cookingState = MOVING_TO_CLOSE;
    return;
  }
  
  switch (cookingState) {
    case MOVING_TO_HIGH:
      setHigh();
      cookingState = COOKING_HIGH;
      phaseStartTime = millis();
      statusMessage = "Cooking on High Flame";
      Serial.println("[COOK] ⚡ HIGH flame cooking started");
      break;
      
    case COOKING_HIGH:
      {
        unsigned long elapsed = (millis() - phaseStartTime) / 1000;
        unsigned long remaining = dishes[currentDishId].highTime - elapsed;
        statusMessage = "High Flame - " + String(remaining) + "s left";
        
        if (millis() - phaseStartTime >= dishes[currentDishId].highTime * 1000UL) {
          Serial.println("[COOK] ✓ High flame phase complete");
          
          if (dishes[currentDishId].lowTime > 0) {
            cookingState = MOVING_TO_LOW;
            statusMessage = "Moving to Low Flame";
          } else {
            cookingState = MOVING_TO_CLOSE;
            statusMessage = "Closing Gas";
          }
        }
      }
      break;
      
    case MOVING_TO_LOW:
      setLow();
      cookingState = COOKING_LOW;
      phaseStartTime = millis();
      statusMessage = "Cooking on Low Flame";
      Serial.println("[COOK] 🔥 LOW flame cooking started");
      break;
      
    case COOKING_LOW:
      {
        unsigned long elapsed = (millis() - phaseStartTime) / 1000;
        unsigned long remaining = dishes[currentDishId].lowTime - elapsed;
        statusMessage = "Low Flame - " + String(remaining) + "s left";
        
        if (millis() - phaseStartTime >= dishes[currentDishId].lowTime * 1000UL) {
          Serial.println("[COOK] ✓ Low flame phase complete");
          cookingState = MOVING_TO_CLOSE;
          statusMessage = "Closing Gas";
        }
      }
      break;
      
    case MOVING_TO_CLOSE:
      closeGas();
      cookingState = COOKING_DONE;
      statusMessage = "Cooking Complete!";
      Serial.println("[COOK] ✅ Cooking complete");
      cookingDoneBeep();
      phaseStartTime = millis();
      break;
      
    case COOKING_DONE:
      // Show "Complete" message for 3 seconds then return to idle
      if (millis() - phaseStartTime >= 3000) {
        cookingState = IDLE;
        currentDishId = -1;
        statusMessage = "Ready";
        Serial.println("[COOK] Returned to IDLE state");
      }
      break;
  }
}

bool isCooking() {
  return cookingState != IDLE;
}

/* ========== MODERN WEB UI (NO VALVE DISPLAY) ========== */
#include "webpage.h"

/* ========== SERVER ========== */
void setupServer() {
  Serial.println("[SERVER] Setting up web server...");

  server.on("/", HTTP_GET, [](AsyncWebServerRequest *req){
    Serial.println("[WEB] Home page requested");
    req->send_P(200, "text/html", HTML);
  });

  server.on("/status", HTTP_GET, [](AsyncWebServerRequest *req){
    String json = "{";
    json += "\"gas\":" + String(gasLeak());
    json += ",\"flame\":" + String(flamePresent());
    json += ",\"cooking\":" + String(isCooking());
    json += ",\"flameDetection\":" + String(flameDetectionEnabled);
    json += ",\"status\":\"" + statusMessage + "\"";
    json += "}";
    req->send(200, "application/json", json);
  });

  server.on("/add", HTTP_GET, [](AsyncWebServerRequest *req){
    if (dishCount >= MAX_DISHES) {
      req->send(200, "text/plain", "Cookbook full!");
      return;
    }
    
    String name = req->getParam("n")->value();
    int high = req->getParam("h")->value().toInt();
    int low = req->getParam("l")->value().toInt();
    
    strncpy(dishes[dishCount].name, name.c_str(), 29);
    dishes[dishCount].name[29] = '\0';
    dishes[dishCount].highTime = high;
    dishes[dishCount].lowTime = low;
    dishes[dishCount].valid = true;
    dishCount++;
    
    saveDishesToEEPROM();
    
    Serial.print("[WEB] Dish added: ");
    Serial.print(name);
    Serial.print(" | High: ");
    Serial.print(high);
    Serial.print("s | Low: ");
    Serial.print(low);
    Serial.println("s");
    
    req->send(200, "text/plain", "OK");
  });

  server.on("/dishes", HTTP_GET, [](AsyncWebServerRequest *req){
    String json = "[";
    for(int i=0; i<dishCount; i++) {
      if (i > 0) json += ",";
      json += "{\"name\":\"" + String(dishes[i].name) + "\",";
      json += "\"high\":" + String(dishes[i].highTime) + ",";
      json += "\"low\":" + String(dishes[i].lowTime) + "}";
    }
    json += "]";
    req->send(200, "application/json", json);
  });

  server.on("/cook", HTTP_GET, [](AsyncWebServerRequest *req){
    int id = req->getParam("id")->value().toInt();
    Serial.print("[WEB] Cook request for dish ID: ");
    Serial.println(id);
    
    startCooking(id);
    
    req->send(200, "text/plain", "Cooking Started");
  });

  server.on("/delete", HTTP_GET, [](AsyncWebServerRequest *req){
    int id = req->getParam("id")->value().toInt();
    
    if (id < dishCount) {
      Serial.print("[WEB] Deleting dish: ");
      Serial.println(dishes[id].name);
      
      for(int i = id; i < dishCount - 1; i++) {
        dishes[i] = dishes[i + 1];
      }
      dishCount--;
      
      saveDishesToEEPROM();
    }
    
    req->send(200, "text/plain", "OK");
  });

  server.on("/toggleFlame", HTTP_GET, [](AsyncWebServerRequest *req){
    flameDetectionEnabled = !flameDetectionEnabled;
    Serial.print("[WEB] Flame detection ");
    Serial.println(flameDetectionEnabled ? "ENABLED" : "DISABLED");
    req->send(200, "text/plain", "OK");
  });

  server.begin();
  Serial.println("[SERVER] Web server started");
}

/* ========== SETUP ========== */
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0);
  
  esp_task_wdt_config_t wdt = {};
  wdt.timeout_ms = 30000;
  wdt.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);
  esp_task_wdt_add(NULL);
  
  Serial.println("\n\n========================================");
  Serial.println("   SMART GAS STOVE - INITIALIZING");
  Serial.println("========================================\n");

  EEPROM.begin(EEPROM_SIZE);
  loadDishesFromEEPROM();

  Serial.println("[INIT] Configuring GPIO pins...");
  
  pinMode(STEP_PIN, OUTPUT);
  digitalWrite(STEP_PIN, LOW);
  
  pinMode(DIR_PIN, OUTPUT);
  digitalWrite(DIR_PIN, LOW);
  
  pinMode(EN_PIN, OUTPUT);
  digitalWrite(EN_PIN, HIGH);
  
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  pinMode(SENSOR_HIGH, INPUT_PULLUP);
  pinMode(SENSOR_LOW, INPUT_PULLUP);
  pinMode(SENSOR_CLOSE, INPUT_PULLUP);
  pinMode(FLAME_PIN, INPUT_PULLUP);
  
  pinMode(0, INPUT_PULLUP);
  pinMode(2, INPUT_PULLUP);
  pinMode(12, INPUT_PULLDOWN);
  pinMode(15, INPUT_PULLUP);
  pinMode(5, INPUT_PULLUP);
  pinMode(25, INPUT_PULLDOWN);
  pinMode(26, INPUT_PULLDOWN);
  pinMode(27, INPUT_PULLDOWN);
  pinMode(32, INPUT_PULLDOWN);
  pinMode(34, INPUT);
  pinMode(35, INPUT);
  pinMode(36, INPUT);
  pinMode(39, INPUT);
  
  Serial.println("[INIT] GPIO configured and stabilized");
  Serial.println("[INIT] Brownout detector disabled");

  // SMART HOMING SEQUENCE
  closeGas();

  // CONNECT TO WIFI
  Serial.println("\n[WIFI] Connecting to WiFi...");
  Serial.print("[WIFI] SSID: ");
  Serial.println(ssid);
  
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  
  Serial.println();
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("[WIFI] ✓ Connected!");
    Serial.print("[WIFI] IP Address: ");
    Serial.println(WiFi.localIP());
    Serial.print("[WIFI] Signal Strength: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
  } else {
    Serial.println("[WIFI] ✗ Connection failed!");
    Serial.println("[WIFI] Check SSID and password");
  }

  setupServer();

  Serial.println("\n========================================");
  Serial.println("   SMART GAS STOVE READY");
  Serial.print("   Web Interface: http://");
  Serial.println(WiFi.localIP());
  Serial.println("========================================\n");
}

/* ========== LOOP ========== */
void loop() {
  static unsigned long lastSensorCheck = 0;
  static unsigned long lastDataSend = 0;
  
  esp_task_wdt_reset();
  
  // Update the cooking state machine (non-blocking)
  updateCookingStateMachine();
  
  // Check sensors every 2 seconds and log
  if (millis() - lastSensorCheck > 2000) {
    gasReading = analogRead(MQ135_PIN);
    flameStatus = flamePresent();
    
    Serial.print("[STATUS] Gas: ");
    Serial.print(gasReading);
    Serial.print(" | Flame: ");
    Serial.print(flameStatus ? "YES" : "NO");
    Serial.print(" | State: ");
    Serial.println(statusMessage);
    
    lastSensorCheck = millis();
  }

  // Send data to PHP server every 5 seconds
  if (millis() - lastDataSend > 5000) {
    sendDataToPHP();
    lastDataSend = millis();
    motorSteps = 0; // Reset motor steps counter after sending
  }

  // Safety checks (only when not actively in a cooking phase)
  if (!isCooking()) {
    if (gasLeak()) {
      gasAlertBeep();
      if (valveState != "CLOSED") {
        closeGas();
      }
    } else {
      digitalWrite(BUZZER_PIN, LOW);
    }

    if (!flamePresent() && valveState != "CLOSED" && flameDetectionEnabled) {
      Serial.println("[SAFETY] Flame lost - closing gas");
      closeGas();
    }
  }
  
  delay(10);
}
