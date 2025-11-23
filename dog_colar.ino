#include "LoRaWan_APP.h"
#include "Arduino.h"
#include "RFReceiver.cpp"
#include <WiFi.h>
#include <Wire.h>
#include <Adafruit_ADXL345_U.h>
#include "FS.h"
#include <LittleFS.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <DNSServer.h>

WebServer server(80);

Adafruit_ADXL345_Unified accel = Adafruit_ADXL345_Unified(12345);
volatile bool motionDetected = false;

void IRAM_ATTR handleInterrupt() {
    motionDetected = true;
}

int soundPin = 5;
RFReceiver receiver(2);
int int1Pin = 36;
int SDAPin = 34;
int SCLPin = 33;

File dataFile;
const char* dataFilePath = "/mydir/adxl_data.txt";
unsigned long lastFlushTime = 0;
const unsigned long FLUSH_INTERVAL = 5000;

void setup() {
    Serial.begin(921600);
    receiver.begin();
    Mcu.begin(HELTEC_BOARD, SLOW_CLK_TPYE);
    btStop();
    
    WiFi.mode(WIFI_AP);
    WiFi.softAP("HeltecLogger", "12345678");

   server.on("/", HTTP_GET, []() {
        File f = LittleFS.open(dataFilePath);
        size_t fileSize = f ? f.size() : 0;
        if (f) f.close();

        String html = "<h1>Heltec ADXL Logger</h1>";
        html += "<p>File Size: " + String(fileSize) + " bites</p>";
        html += "<p><a href=\"/data\"><button style=\"padding:15px 30px; font-size:18px; background:#007bff; color:white; border:none; border-radius:8px; cursor:pointer;\">Download (CSV)</button></a></p>";
        html += "<br>";
        html += "<p><a href=\"/delete\" onclick=\"return confirm('Are you sure you want to delete the file?')\"><button style=\"padding:15px 30px; font-size:18px; background:#dc3545; color:white; border:none; border-radius:8px; cursor:pointer;\">Delete the file!</button></a></p>";

        server.send(200, "text/html", html);
    });

   server.on("/delete", HTTP_GET, []() {
        if (dataFile) {
            dataFile.close();
            dataFile = File();               
            Serial.println("The file is closed and can't be deleted");
        }

        // 2. Сега вече можем спокойно да трием
        if (LittleFS.exists(dataFilePath)) {
            if (LittleFS.remove(dataFilePath)) {
                server.send(200, "text/html", 
                    "<h1>The file was deleted successfully!</h1>"
                    "<p>Creating a new empty file...</p>"
                    "<meta http-equiv=\"refresh\" content=\"2;url=/\">");
                writeFile(LittleFS, dataFilePath, "x,y,z\n");
            } else {
                server.send(200, "text/html", 
                    "<h1>Error deleting!</h1><a href=\"/\">Back</a>");
            }
        } else {
            server.send(200, "text/html", 
                "<h1>No File for deleting</h1><a href=\"/\">Back</a>");
        }
    });

    server.on("/data", HTTP_GET, []() {
        File f = LittleFS.open(dataFilePath, "r");
        if (!f) {
            server.send(404, "text/plain", "The file doesn't exists!");
            return;
        }
        server.streamFile(f, "text/csv");
        f.close();
    });

    server.begin();

    pinMode(soundPin, OUTPUT);
    Wire.begin(SDAPin, SCLPin);

    if (!accel.begin()) {
        Serial.println("ADXL345 not found!");
    }
    setupADXL();

    if (!LittleFS.begin(true)) {
        Serial.println("LittleFS error – formatting...");
        LittleFS.format();
        LittleFS.begin();
    }

    createDir(LittleFS, "/mydir");

    if (!LittleFS.exists(dataFilePath)) {
        writeFile(LittleFS, dataFilePath, "x,y,z\n");
        Serial.println("New file for data created with header");
    }

    listDir(LittleFS, "/", 1);
}

void setupADXL() {
    accel.setRange(ADXL345_RANGE_16_G);
    accel.setDataRate(ADXL345_DATARATE_3200_HZ);

    accel.writeRegister(ADXL345_REG_THRESH_ACT, 2);
    accel.writeRegister(ADXL345_REG_ACT_INACT_CTL, 0xFF);
    accel.writeRegister(ADXL345_REG_INT_MAP, 0x00);
    accel.writeRegister(ADXL345_REG_INT_ENABLE, 0x10);
    accel.writeRegister(ADXL345_REG_POWER_CTL, 0x08 | 0x10);
    accel.readRegister(ADXL345_REG_INT_SOURCE);

    pinMode(int1Pin, INPUT);
    attachInterrupt(digitalPinToInterrupt(int1Pin), handleInterrupt, RISING);
}

void isRunningSound() {
    for (int i = 0; i < 3; i++) {
        digitalWrite(soundPin, HIGH); delay(100);
        digitalWrite(soundPin, LOW);  delay(100);
    }
}

void isNotRunningSound() {
    digitalWrite(soundPin, HIGH); delay(400);
    digitalWrite(soundPin, LOW);
}

void loop() {
    server.handleClient();

    if (receiver.alarmStateChanged()) {
        if (receiver.isAlarmRunning()) {
            isRunningSound();
            Serial.println("ALARM IS STARTING");
            delay(500);
        } else {
            isNotRunningSound();
            Serial.println("THE ALARM STOPPED");
            delay(50);
            setupADXL();
        }
    }

    if (receiver.isAlarmRunning()) {
        sensors_event_t event;
        accel.getEvent(&event);

        int x = (int)(event.acceleration.x * 1000 / 9.81);
        int y = (int)(event.acceleration.y * 1000 / 9.81);
        int z = (int)(event.acceleration.z * 1000 / 9.81);

        Serial.printf("%d,%d,%d\n", x, y, z);

        if (!dataFile) {
            dataFile = LittleFS.open(dataFilePath, FILE_APPEND);
            if (dataFile) {
                lastFlushTime = millis();
                Serial.println("File is opened");
            } else {
                Serial.println("Error: Cant open the file");
            }
        }

        if (dataFile) {
            char buffer[64];
            snprintf(buffer, sizeof(buffer), "%d,%d,%d\n", x, y, z);
            dataFile.print(buffer);

            if (millis() - lastFlushTime >= FLUSH_INTERVAL) {
                dataFile.close();
                dataFile = LittleFS.open(dataFilePath, FILE_APPEND);
                lastFlushTime = millis();
                Serial.printf("Flush the data (%.1f сек)\n", FLUSH_INTERVAL / 1000.0);
            }
        }
    } 
    else {
        if (dataFile) {
            dataFile.close();
            dataFile = File();
            Serial.println("Alarm stopped - false is closed, data is saved");
        }
    }

    if (motionDetected) {
        Serial.println("motionDetected");
        motionDetected = false;
        accel.readRegister(ADXL345_REG_INT_SOURCE);
    }

    delay(1);
}

void listDir(fs::FS &fs, const char * dirname, uint8_t levels) {
    Serial.printf("Listing directory: %s\r\n", dirname);
    File root = fs.open(dirname);
    if (!root) { Serial.println("- failed to open directory"); return; }
    if (!root.isDirectory()) { Serial.println(" - not a directory"); return; }
    File file = root.openNextFile();
    while (file) {
        if (file.isDirectory()) {
            Serial.print("  DIR : ");
            Serial.println(file.name());
            if (levels) listDir(fs, file.path(), levels - 1);
        } else {
            Serial.print("  FILE: ");
            Serial.print(file.name());
            Serial.print("\tSIZE: ");
            Serial.println(file.size());
        }
        file = root.openNextFile();
    }
}

void createDir(fs::FS &fs, const char * path) {
    Serial.printf("Creating Dir: %s\n", path);
    if (fs.mkdir(path)) Serial.println("Dir created");
    else Serial.println("mkdir failed");
}

void readFile(fs::FS &fs, const char * path) {
    Serial.printf("Reading file: %s\r\n", path);
    File file = fs.open(path);
    if (!file || file.isDirectory()) { Serial.println("- failed to open file"); return; }
    Serial.println("- read from file:");
    while (file.available()) Serial.write(file.read());
    file.close();
}

void writeFile(fs::FS &fs, const char * path, const char * message) {
    Serial.printf("Writing file: %s\r\n", path);
    File file = fs.open(path, FILE_WRITE);
    if (!file) { Serial.println("- failed to open file"); return; }
    if (file.print(message)) Serial.println("- file written");
    else Serial.println("- write failed");
    file.close();
}