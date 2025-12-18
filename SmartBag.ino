#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <TinyGPS++.h>
#include <Wire.h> 
#include <U8g2lib.h> 
#include <time.h> 
#include <HardwareSerial.h> 

// ++ [MQTT] 1. เพิ่ม Library MQTT ++
#include <PubSubClient.h>

// ** --- [ 1. FIREBASE SETUP ] --- **
#include <Firebase_ESP_Client.h>
#include <addons/TokenHelper.h>
#include <addons/RTDBHelper.h>

// ** ตั้งค่า WiFi **
const char SSID[] = "vivoV50";        
const char PASS[] = "11223344";       

// ** --- [ ตั้งค่า FIREBASE ] --- **
#define API_KEY "AIzaSyB0-_1YZihd8lpjsNMEaP8Jg-FAkcfMF8I"           
#define DATABASE_URL "smartbagproject-10842-default-rtdb.firebaseio.com"

// ตัวแปร Firebase
FirebaseData fbdo;
FirebaseData findMeData; 
FirebaseAuth auth;
FirebaseConfig configF; 
bool firebaseReady = false;

// ++ [MQTT] 2. ตั้งค่าตัวแปร MQTT ++
const char* mqtt_server = "broker.hivemq.com"; // Server ฟรี
const int mqtt_port = 1883;
const char* mqtt_topic = "smartbag/command";   // หัวข้อรับคำสั่ง

// ++ [MQTT] 7. ตั้งค่า URL รูปภาพสำหรับ Image Panel (แก้ไขตรงนี้) ++
// ✅ [แก้ไขจุดที่ 1] เปลี่ยนเป็นรูป 3D ที่สวยที่สุด
const char* LOGO_IMAGE_URL = "https://img.icons8.com/3d-fluency/512/backpack.png"; 
const char* LOGO_TOPIC = "smartbag/logo"; // Topic สำหรับส่ง URL รูปภาพ

WiFiClient espClient;           
PubSubClient mqttClient(espClient);

// *** [ส่วนจัดการเวลา] ***
unsigned long lastFirebaseTime = 0;
const unsigned long firebaseInterval = 30000;     // ✅ Firebase: ส่งทุก 30 วินาที

unsigned long lastLineTime = 0;
const unsigned long lineInterval = 7200000;      // ✅ LINE: ส่งทุก 2 ชั่วโมง 

// ตัวแปรสำหรับสถานะ
bool isSafe = true; 
bool findMe = false; 
unsigned long lastFindMeCheck = 0;
const unsigned long findMeCheckInterval = 5000; // เช็ค Find Me ทุก 5 วินาที

// ** ------------------ [ A7670X GSM/LTE Setup ] ------------------ **
#define MODEM_RX 18 
#define MODEM_TX 19 
#define MODEM_PWR_EN 5 
HardwareSerial SerialModem(2); 

// ** ------------------ [ PIN DEFINITIONS ] ------------------ **
#define LED_PIN 2
#define BUZZER_PIN 23 

// ---------------- U8G2 OLED Setup ----------------
U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE); 
#define FONT_SMALL u8g2_font_profont10_tr
#define FONT_MEDIUM u8g2_font_profont12_tr
#define FONT_LARGE u8g2_font_profont17_tr
#define FONT_ICON  u8g2_font_open_iconic_check_4x_t 

// ---------------- NTP Time Setup ----------------
const char* ntpServer = "asia.pool.ntp.org"; 
const long gmtOffset_sec = 7 * 3600; 
const int daylightOffset_sec = 0;
char timeString[10]; 
char dateString[12]; 
char dateTimeCompact[20]; 

// ---------------- DISPLAY CONTROL ----------------
unsigned long lastPageSwitchTime = 0;
const unsigned long pageSwitchInterval = 4000; 
int currentPage = 1; 

// ---------------- LINE (Using LINE BOT API) ----------------
const String userId = "U05a1994ac36df31ff5abf037b9291c82"; 
String accessToken = "EAbmFQxIyBJOeO9PS1G029QB3Z5N7YLnkCjFD32XcCgR7JEiuqNzXx7mJQI4TCL0Cn31PA50CMbRyneFYX7NeXfqLWJxgaq7X1vw0dpXpznntlp8C0h5+BPqN0uHkXZv0Xvk3vq0oaNoZgyLCMlNcwdB04t89/1O/w1cDnyilFU="; 
bool tokenReady = true;
const String fallbackPhoneNumber = "0973541561"; 

// ---------------- GPS ----------------
HardwareSerial gpsSerial(1);
TinyGPSPlus gps;
#define GPS_RX 26
#define GPS_TX 27
double fakeLat = 7.8806;
double fakeLng = 98.3923;

// ---------------- Sound Functions ----------------
void beepBoot() {
    tone(BUZZER_PIN, 450, 100);
    delay(100);
    noTone(BUZZER_PIN);
}

// ** ------------------ [ A7670X Helper Functions ] ------------------ **
void modemPowerOn() {
    Serial.println("A7670X: Powering ON...");
    pinMode(MODEM_PWR_EN, OUTPUT); 
    digitalWrite(MODEM_PWR_EN, LOW);
    delay(2000); 
    digitalWrite(MODEM_PWR_EN, HIGH);
    delay(3000); 
    Serial.println("A7670X: Should be ready.");
    SerialModem.println("AT");
    delay(100);
}

void sendSMS(String phoneNumber, String message) {
    if(SerialModem.available()) SerialModem.readString(); 
    Serial.println("A7670X: Sending SMS fallback...");
    SerialModem.println("AT+CMGF=1"); 
    delay(500);
    SerialModem.print("AT+CMGS=\"");
    SerialModem.print(phoneNumber);
    SerialModem.println("\"");
    delay(500);
    SerialModem.print(message);
    SerialModem.write(0x1A); 
    delay(5000); 
    Serial.println("A7670X: SMS command sent.");
}

// ** ------------------ [ LINE Message Function ] ------------------ **
void sendMessage(String message) {
    if (!tokenReady) return;
    
    if (WiFi.status() == WL_CONNECTED) {
        WiFiClientSecure client;
        client.setInsecure(); 
        HTTPClient https;
        
        if (client.connect("api.line.me", 443)) {
            if (https.begin(client, "https://api.line.me/v2/bot/message/push")) {
                https.addHeader("Content-Type", "application/json");
                https.addHeader("Authorization", "Bearer " + accessToken);
                String payload = "{\"to\":\"" + userId + "\",\"messages\":[{\"type\":\"text\",\"text\":\"" + message + "\"}]}";
                int httpCode = https.POST(payload);
                if (httpCode == 200) {
                    Serial.printf("[LINE] Sent OK.\n");
                    https.end();
                    return; 
                }
                Serial.printf("[LINE] Failed: %d\n", httpCode);
                https.end();
            }
        }
    }

    // Fallback A7670X
    if (message.indexOf("Alert") != -1 || message.indexOf("❗️") != -1) { 
        sendSMS(fallbackPhoneNumber, "[SmartBag Alert] " + message);
    }
}

// ---------------- ฟังก์ชันดึงเวลา ----------------
void getLocalTimeStrings() {
    struct tm timeinfo;
    if(!getLocalTime(&timeinfo)){
        strcpy(timeString, "--:--:--");
        strcpy(dateString, "--/--/----");
        strcpy(dateTimeCompact, "01/01 - 00:00");
        return;
    }
    strftime(timeString, sizeof(timeString), "%H:%M:%S", &timeinfo);
    strftime(dateString, sizeof(dateString), "%d/%m/%Y", &timeinfo);
    strftime(dateTimeCompact, sizeof(dateTimeCompact), "%d/%m - %H:%M", &timeinfo);
}

// ++ [MQTT] 3. ฟังก์ชัน Callback เมื่อได้รับคำสั่ง ++
void mqttCallback(char* topic, byte* payload, unsigned int length) {
    Serial.print("MQTT Received: ");
    String message = "";
    for (int i = 0; i < length; i++) {
        message += (char)payload[i];
    }
    Serial.println(message);

    // ตรวจสอบคำสั่ง
    if (message == "STOP") {
        Serial.println(">>> MQTT COMMAND: STOP ALARM <<<");
        noTone(BUZZER_PIN);
        findMe = false; // อัปเดตสถานะหลักด้วย
    } 
    else if (message == "FIND") {
        Serial.println(">>> MQTT COMMAND: FIND ME <<<");
        tone(BUZZER_PIN, 1500);
        findMe = true;
    }
}

// ++ [MQTT] 4. ฟังก์ชันเชื่อมต่อ MQTT ++
void reconnectMQTT() {
    if (!mqttClient.connected()) {
        Serial.print("Connecting to MQTT...");
        String clientId = "ESP32SmartBag-";
        clientId += String(random(0xffff), HEX);
        
        if (mqttClient.connect(clientId.c_str())) {
            Serial.println("connected");
            mqttClient.subscribe(mqtt_topic); // รอรับคำสั่ง
            // ส่งรูปภาพซ้ำเมื่อต่อใหม่ เพื่อความชัวร์
            mqttClient.publish(LOGO_TOPIC, LOGO_IMAGE_URL, true);
        } else {
            Serial.print("failed, rc=");
            Serial.print(mqttClient.state());
        }
    }
}

// =================================================================================
// ----------------------- [ UI DISPLAY FUNCTION ] ------------------------
// =================================================================================
void updateDisplay(double lat, double lng) {
    u8g2.clearBuffer();
    
    // --- ส่วน HEADER ---
    u8g2.setFont(FONT_SMALL);
    u8g2.setCursor(2, 8); 
    u8g2.print("["); u8g2.print(dateTimeCompact); u8g2.print("]");
    
    // Status Icon
    u8g2.setCursor(95, 8); 
    if(Firebase.ready()) u8g2.print("[FB]"); 
    else if(WiFi.status() == WL_CONNECTED) u8g2.print("[WF]");
    else u8g2.print("[4G]");
    
    u8g2.drawHLine(0, 10, 128); 

    // --- PAGE 1: SYSTEM STATUS ---
    if (currentPage == 1) {
        u8g2.drawFrame(0, 12, 128, 52); 
        u8g2.drawFrame(2, 14, 124, 48); 
        
        u8g2.setFont(FONT_MEDIUM);
        u8g2.setCursor(15, 30); u8g2.print("SYSTEM ACTIVE");
        
        u8g2.setFont(FONT_SMALL);
        u8g2.setCursor(10, 50); 
        if(findMe) {
             u8g2.print(">> FIND ME ON <<");
        } else {
             u8g2.print("GPS TRACKING ON");
        }

    // --- PAGE 2: SYSTEM LOGS ---
    } else if (currentPage == 2) {
        u8g2.setFont(FONT_SMALL);
        int y = 22;
        int h = 9;
        
        u8g2.setCursor(0, y); u8g2.print("[SYS] FB:"); u8g2.print(firebaseReady ? "OK" : "NO");
        u8g2.print(" MQ:"); u8g2.print(mqttClient.connected() ? "OK" : "NO"); // โชว์สถานะ MQTT
        y += h;
        u8g2.setCursor(0, y); u8g2.print("> GPS: ");
        if(gps.location.isValid()) { u8g2.print("LOCKED"); }
        else { u8g2.print("SEARCH..."); }
        y += h;
        u8g2.setCursor(0, y); 
        u8g2.print("Lat: "); u8g2.print(gps.location.isValid() ? lat : fakeLat);
        y += h;
        u8g2.setCursor(0, y); 
        u8g2.print("Lng: "); u8g2.print(gps.location.isValid() ? lng : fakeLng);
    }
    u8g2.sendBuffer();
}

// ** ------------------ [ Firebase Read Command ] ------------------ **
void checkFirebaseCommands() {
    if (Firebase.ready() && (millis() - lastFindMeCheck > findMeCheckInterval)) {
        lastFindMeCheck = millis();

        if (Firebase.RTDB.getBool(&findMeData, "/SmartBag/Commands/findMe")) {
            bool newFindMe = findMeData.boolData();
            
            // แก้ไข: ถ้ามีการเปลี่ยนแปลงจาก Firebase ให้ยึดตามนั้น
            if (newFindMe != findMe) {
                findMe = newFindMe;
                if (findMe) {
                    Serial.println("FIREBASE: Find Me Activated!");
                    tone(BUZZER_PIN, 1500); 
                } else {
                    Serial.println("FIREBASE: Find Me Stopped");
                    noTone(BUZZER_PIN);       
                }
            }
        }
    }
}

// ** ------------------ [ Firebase Send Function (ยิงสด 30 วิ) ] ------------------ **
void sendToFirebase(double lat, double lng, bool safeStatus) {
    if (Firebase.ready()) {
        FirebaseJson json;
        json.set("lat", lat);
        json.set("lng", lng);
        json.set("isSafe", safeStatus); 
        json.set("battery", 85); 
        json.set("speed", gps.speed.kmph()); 
        json.set("timestamp", timeString); 
        json.set("dateString", dateString); 

        // [ A ] Status
        Serial.printf("FIREBASE: Status... ");
        if (Firebase.RTDB.setJSON(&fbdo, "/SmartBag/Status", &json)) {
              Serial.println("OK");
              firebaseReady = true;
        } else {
              Serial.printf("FAIL: %s\n", fbdo.errorReason().c_str());
              firebaseReady = false;
        }

        // [ B ] History
        Serial.printf("FIREBASE: History... ");
        if (Firebase.RTDB.pushJSON(&fbdo, "/SmartBag/History", &json)) { 
              Serial.println("HISTORY OK");
        } else {
              Serial.printf("HISTORY FAIL: %s\n", fbdo.errorReason().c_str());
        }
    }

    // -------------------------------------------------------------
    // ++ [MQTT] ส่งข้อมูลเข้าแอป (Real-Time + เพิ่มข้อมูลใหม่) ++
    // -------------------------------------------------------------
    if (mqttClient.connected()) {
        Serial.print(">> MQTT: Publishing data... ");

        // 1. ส่งค่าแบตเตอรี่
        mqttClient.publish("smartbag/battery", "85");

        // ✅ [แก้ไขจุดที่ 2] รวม Status + Speed + Network ไว้ใน Topic เดียว
        String combinedStatus = "";

        // ส่วนที่ 1: ความปลอดภัย
        if (findMe) {
            combinedStatus += "🚨 ALARM! ";
        } else {
            combinedStatus += "✅ Safe ";
        }

        // ส่วนที่ 2: ความเร็ว
        combinedStatus += "| 🚀 " + String(gps.speed.kmph(), 1) + " km/h ";

        // ส่วนที่ 3: เครือข่าย
        if (WiFi.status() == WL_CONNECTED) {
            combinedStatus += "| 📶 WiFi";
        } else {
            combinedStatus += "| 📡 4G";
        }

        // ส่งข้อความรวมไปที่ Topic เดิม (smartbag/status)
        mqttClient.publish("smartbag/status", combinedStatus.c_str());


        // 3. ส่งพิกัด Lat/Lng (Text Output)
        String latStr = String(lat, 6);
        String lngStr = String(lng, 6);
        mqttClient.publish("smartbag/lat", latStr.c_str());
        mqttClient.publish("smartbag/lng", lngStr.c_str());

        // 4. ส่ง URL แผนที่ (URI Launcher)
        String mapUrl = "https://www.google.com/maps/search/?api=1&query=";
        mapUrl += String(lat, 6) + "," + String(lng, 6);
        mqttClient.publish("smartbag/map_link", mapUrl.c_str());
        
        Serial.println("Done!");
    }
}

// ---------------- setup ----------------
void setup() {
    Serial.begin(115200);
    SerialModem.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);

    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);
    pinMode(BUZZER_PIN, OUTPUT); 
    beepBoot(); 
    
    Wire.begin(21, 22); 
    u8g2.begin(); 
    u8g2.setContrast(150); 
    
    // Boot Screen
    u8g2.clearBuffer();
    u8g2.setFont(FONT_MEDIUM); 
    u8g2.setCursor(0, 20); u8g2.print("> SYSTEM BOOT...");
    u8g2.sendBuffer();
    
    // ** Init WiFi **
    WiFi.begin(SSID, PASS);
    unsigned long startAttempt = millis();
    while((WiFi.status() != WL_CONNECTED) && (millis() - startAttempt < 15000)) {
       delay(500);
       Serial.print(".");
    }
    
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("\nWiFi Connected!");
        configTime(gmtOffset_sec, daylightOffset_sec, ntpServer); 
        
        // ++ [MQTT] 5. เริ่มต้น MQTT ++
        mqttClient.setServer(mqtt_server, mqtt_port);
        mqttClient.setCallback(mqttCallback);

        Serial.println("Initializing Firebase...");
        configF.api_key = API_KEY;
        configF.database_url = DATABASE_URL;
        configF.signer.test_mode = true;
        
        Firebase.begin(&configF, &auth);
        Firebase.reconnectWiFi(true);
        firebaseReady = true;
        
        // ++ [MQTT] 8. ส่ง URL โลโก้เมื่อเชื่อมต่อสำเร็จ ++
        if (mqttClient.connect("ESP32_Logo_Sender")) { // เชื่อมต่อ MQTT ชั่วคราว
            mqttClient.publish(LOGO_TOPIC, LOGO_IMAGE_URL, true); // ส่ง URL โลโก้ที่เปลี่ยนใหม่
            mqttClient.disconnect();
            Serial.println("Logo URL sent via MQTT.");
        } else {
            Serial.println("Failed to connect MQTT for logo.");
        }
        
        Serial.println("Firebase Initialized!");
    }

    modemPowerOn(); 
    gpsSerial.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);
    
    sendMessage("✅ System Started (FB:30s / LINE:2hr / MQTT)");
    
    lastPageSwitchTime = millis(); 
}

// ---------------- loop (หัวใจหลัก แยกการทำงาน) ----------------
void loop() {
    // ++ [MQTT] 6. รักษาการเชื่อมต่อและรับค่าตลอดเวลา ++
    if (!mqttClient.connected()) {
        reconnectMQTT();
    }
    mqttClient.loop(); 

    // 1. งาน Routine (อ่านค่า, เช็คคำสั่ง)
    checkFirebaseCommands(); 
    getLocalTimeStrings(); 
    while(gpsSerial.available() > 0) {
        gps.encode(gpsSerial.read());
    }

    // เตรียมพิกัด
    double lat = fakeLat, lng = fakeLng;
    if(gps.location.isValid()) {
        lat = gps.location.lat();
        lng = gps.location.lng();
    }
    
    unsigned long currentMillis = millis();

    // ============================================================
    // งานที่ 1: ส่ง Firebase + MQTT (ทุก 30 วินาที)
    // ============================================================
    if (currentMillis - lastFirebaseTime >= firebaseInterval) {
        if (WiFi.status() == WL_CONNECTED) {
            sendToFirebase(lat, lng, isSafe); 
        }
        lastFirebaseTime = currentMillis;
    }

    // ============================================================
    // งานที่ 2: ส่ง LINE (ทุก 2 ชั่วโมง)
    // ============================================================
    if (currentMillis - lastLineTime >= lineInterval) {
        if (WiFi.status() == WL_CONNECTED) {
            String mapLink = "https://maps.google.com/?q=" + String(lat, 6) + "," + String(lng, 6);
            String lineMsg = "📍 รายงานพิกัดประจำรอบ 2 ชม.\n(" + String(timeString) + ")\nLat: " + String(lat, 6) + "\nLng: " + String(lng, 6) + "\n" + mapLink;
            
            sendMessage(lineMsg);
            Serial.println(">>> LINE Sent (Next in 2 Hours)");
        }
        lastLineTime = currentMillis;
    }

    // ส่วนแสดงผลและ Modem
    while (SerialModem.available()) {
        String response = SerialModem.readStringUntil('\n');
        Serial.println(response);
    }
    
    if (millis() - lastPageSwitchTime >= pageSwitchInterval) {
        lastPageSwitchTime = millis();
        currentPage++;
        if (currentPage > 2) currentPage = 1;
    }
    
    updateDisplay(lat, lng); 
}