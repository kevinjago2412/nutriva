/*
  ============================================================
  NUTRIVA V1.5 - ENHANCED UI, CONSISTENT LEFT/RIGHT NAV,
                 MULTI-ITEM STAGE & NUTRITION + AI PROMPT
  ============================================================
  Hardware:
  - ESP32 DevKit V1
  - TFT ILI9341 (TFT_eSPI)  -> VSPI (18/19/23), CS=5
  - HX711 + Load Cell       -> DT=32, SCK=33
  - MicroSD                 -> SHARE VSPI dengan TFT (CS=13)
  - 3 Push Buttons:
      BTN_LEFT   = Pin 27 (Navigasi Kiri / Sebelumnya)
      BTN_RIGHT  = Pin 26 (Navigasi Kanan / Berikutnya)
      BTN_SELECT = Pin 25 (Pilih / Konfirmasi)

  Pastikan di User_Setup.h TFT_eSPI:
    TFT_MOSI 23, TFT_SCLK 18, TFT_CS 5
    TFT_MISO 19 (disarankan sama dengan SD MISO)
    JANGAN aktifkan USE_HSPI_PORT
  ============================================================
*/

#include <Arduino.h>
#include <strings.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <TFT_eSPI.h>
#include <SPI.h>
#include <SD.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include "HX711.h"

// ============================================================
// HARDWARE CONFIGURATION
// ============================================================

TFT_eSPI tft = TFT_eSPI();

#define TFT_CS      5

#define SD_CS       13
#define SD_SCK      18
#define SD_MISO     19
#define SD_MOSI     23

#define HX711_DOUT  32
#define HX711_SCK   33

HX711 scale;

#define BTN_LEFT    27
#define BTN_RIGHT   26
#define BTN_SELECT  25

// ============================================================
// UI COLOR PALETTE (RGB565)
// ============================================================

#define C_BG        0x0862  // Dark Navy/Slate (#080D14)
#define C_HEADER    0x1125  // Header Bar (#10242A)
#define C_CARD      0x1104  // Card Surface (#122024)
#define C_CARD_ALT  0x19A6  // Highlighted Card (#183436)
#define C_BORDER    0x2B49  // Subtle Border (#2C694A)
#define C_ACCENT    0x268E  // Emerald Green (#24D173)
#define C_CYAN      0x367F  // Bright Cyan (#34CEFF)
#define C_YELLOW    0xFE66  // Warm Amber (#FFCC33)
#define C_ORANGE    0xFD04  // Coral Orange (#FF6220)
#define C_RED       0xF986  // Danger Red (#F83030)
#define C_TEXT      0xF7BE  // Crisp White (#F7FDF7)
#define C_MUTED     0x8C92  // Muted Grey-Blue (#8C9294)

// ============================================================
// APPLICATION CONFIGURATION
// ============================================================

#define DATABASE_PATH "/database/foods.json"
#define DATABASE_CAPACITY (48 * 1024)

#define CALIBRATION_DUMMY_G 200.0f

#define EMPTY_THRESHOLD_G 5.0f
#define STABLE_TOLERANCE_G 2.0f
#define STABLE_SAMPLES 5

#define MAX_STAGE_FOODS 24
#define MAX_RESULTS 24

#define PROFILE_PATH "/user/profile.json"
#define PROFILE_TEMP_PATH "/user/profile.tmp"
#define PROFILE_BACKUP_PATH "/user/profile.bak"
#define PROFILE_DOC_CAPACITY (12 * 1024)
#define MAX_USERS 20

#define AP_SSID "NUTRIVA-SETUP"
#define AP_PASSWORD "CHANGE_ME_AP_PASSWORD"

// ============================================================
// NUTRIVA AI PROXY CONFIGURATION
// ============================================================
const char* WIFI_STA_SSID = "YOUR_WIFI_SSID";
const char* WIFI_STA_PASSWORD = "YOUR_WIFI_PASSWORD";

const char* LLM_API_URL = "https://api.example.com/v1/chat/completions";
const char* LLM_API_KEY = "YOUR_LLM_API_KEY";
const char* LLM_MODEL = "glm-5.2";

#define LLM_HTTP_TIMEOUT_MS 60000
#define LLM_REQUEST_DOC_CAPACITY (10 * 1024)
#define LLM_RESPONSE_DOC_CAPACITY (16 * 1024)
#define LLM_CONTENT_MAX_CHARS 5000

// ============================================================
// DATA STRUCTURES (DECLARED FIRST FOR ARDUINO PREPROCESSOR)
// ============================================================

enum Button {
  NO_BUTTON,
  LEFT_BUTTON,
  RIGHT_BUTTON,
  SELECT_BUTTON
};

struct MacroTotals {
  float weightG = 0;
  float kcal = 0;
  float carbs = 0;
  float protein = 0;
  float fat = 0;
  float fiber = 0;

  bool kcalKnown = true;
  bool carbsKnown = true;
  bool proteinKnown = true;
  bool fatKnown = true;
  bool fiberKnown = true;
};

struct NutritionAnalysis {
  float bmi = 0.0f;
  String bmiCategory = "N/A";
  float targetDailyKcal = 2150.0f;
  float targetDailyProtein = 60.0f;
  float targetDailyCarbs = 300.0f;
  float targetDailyFat = 67.0f;
  float targetDailyFiber = 30.0f;

  float pctDailyKcal = 0.0f;
  float pctDailyProtein = 0.0f;
  float pctDailyCarbs = 0.0f;
  float pctDailyFat = 0.0f;
  float pctDailyFiber = 0.0f;

  float carbCalShare = 0.0f;
  float protCalShare = 0.0f;
  float fatCalShare = 0.0f;
  float energyDensity = 0.0f;
  String mealVerdict = "BALANCED";
};

struct Stage {
  const char* title;
  const char* hint;
  uint8_t type;
};

struct SavedItem {
  String name;
  String stage;
  float weight = 0;
  MacroTotals macros;
};

struct AiVerdict {
  String headline;
  String assessment;
  String goodPoints[2];
  uint8_t goodCount = 0;
  String recommendations[3];
  uint8_t recommendationCount = 0;
  String caution;
};

// ============================================================
// GLOBAL VARIABLES
// ============================================================

DynamicJsonDocument db(DATABASE_CAPACITY);
DynamicJsonDocument usersDoc(PROFILE_DOC_CAPACITY);
WebServer server(80);

bool profileStorageReady = false;
bool registrationDone = false;
bool serverStarted = false;
bool webRoutesConfigured = false;
bool menuNeedsRedraw = true;
bool stationConnectAttempted = false;
bool ntpConfigured = false;
uint8_t mainMenuSelected = 0;

String activeUserId = "";
String activeUserName = "";
String activeBirthDate = "";
String activeSex = "not_set";
String activeActivity = "unknown";
String activeGoal = "maintain";
float activeHeightCm = 0.0f;
float activeWeightKg = 0.0f;

bool sdReady = false;
bool hxReady = false;
bool databaseReady = false;

float calibrationFactor = 1.0f;

Stage stages[] = {
  {"CARBOHYDRATES", "Choose a carbohydrate source", 0},
  {"PROTEIN", "Choose protein dishes (can be >1)", 1},
  {"FIBER / VEGETABLES", "Choose vegetables (can be >1)", 2},
  {"FRUIT", "Choose fruits", 3},
  {"OTHERS", "Extras / drinks / sides", 4}
};

const uint8_t STAGE_COUNT = sizeof(stages) / sizeof(stages[0]);

SavedItem saved[MAX_RESULTS];
uint8_t savedCount = 0;

AiVerdict currentAiVerdict;
NutritionAnalysis currentNutritionAnalysis;

// ============================================================
// SERIAL DEBUG
// ============================================================

void logMsg(const char* module, const char* message) {
  Serial.print("[");
  Serial.print(module);
  Serial.print("] ");
  Serial.println(message);
}

void logError(const char* module, const char* message) {
  Serial.print("[ERROR:");
  Serial.print(module);
  Serial.print("] ");
  Serial.println(message);
}

void separator() {
  Serial.println("----------------------------------------");
}

// ============================================================
// BUTTON HANDLING (PIN 27=LEFT, 26=RIGHT, 25=SELECT)
// ============================================================

uint8_t readButtonEvent() {
  static uint32_t lastChange = 0;

  static bool lastLeft = HIGH;
  static bool lastRight = HIGH;
  static bool lastSelect = HIGH;

  static bool stableLeft = HIGH;
  static bool stableRight = HIGH;
  static bool stableSelect = HIGH;

  bool rawLeft = digitalRead(BTN_LEFT);
  bool rawRight = digitalRead(BTN_RIGHT);
  bool rawSelect = digitalRead(BTN_SELECT);

  if (rawLeft != lastLeft || rawRight != lastRight || rawSelect != lastSelect) {
    lastChange = millis();
    lastLeft = rawLeft;
    lastRight = rawRight;
    lastSelect = rawSelect;
  }

  if (millis() - lastChange < 35) {
    return NO_BUTTON;
  }

  uint8_t event = NO_BUTTON;

  if (stableLeft == HIGH && rawLeft == LOW) {
    event = LEFT_BUTTON;
  } else if (stableRight == HIGH && rawRight == LOW) {
    event = RIGHT_BUTTON;
  } else if (stableSelect == HIGH && rawSelect == LOW) {
    event = SELECT_BUTTON;
  }

  stableLeft = rawLeft;
  stableRight = rawRight;
  stableSelect = rawSelect;

  return event;
}

void waitButtonRelease() {
  while (
    digitalRead(BTN_LEFT) == LOW ||
    digitalRead(BTN_RIGHT) == LOW ||
    digitalRead(BTN_SELECT) == LOW
  ) {
    delay(10);
  }
  delay(40);
}

uint8_t waitForButton() {
  while (true) {
    uint8_t b = readButtonEvent();
    if (b != NO_BUTTON) {
      waitButtonRelease();
      return b;
    }
    delay(5);
  }
}

// ============================================================
// TFT MODERN UI HELPERS
// ============================================================

void drawCard(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t fillColor = C_CARD, uint16_t borderColor = C_BORDER) {
  tft.fillRoundRect(x, y, w, h, 6, fillColor);
  tft.drawRoundRect(x, y, w, h, 6, borderColor);
}

void drawFooterNav(const char* leftLabel, const char* selectLabel, const char* rightLabel) {
  const int16_t y = 214;
  const int16_t h = 22;

  tft.fillRect(0, 212, 320, 28, C_HEADER);
  tft.drawFastHLine(0, 212, 320, C_BORDER);

  // Left Button Hint (Pin 27)
  if (leftLabel && strlen(leftLabel) > 0) {
    tft.fillRoundRect(6, y, 96, h, 4, C_CARD);
    tft.drawRoundRect(6, y, 96, h, 4, C_BORDER);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(C_CYAN, C_CARD);
    tft.setTextSize(1);
    tft.drawString(String("< ") + leftLabel, 54, y + 11);
  }

  // Center Select Button Hint (Pin 25)
  if (selectLabel && strlen(selectLabel) > 0) {
    tft.fillRoundRect(108, y, 104, h, 4, C_ACCENT);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(C_BG, C_ACCENT);
    tft.setTextSize(1);
    tft.drawString(selectLabel, 160, y + 11);
  }

  // Right Button Hint (Pin 26)
  if (rightLabel && strlen(rightLabel) > 0) {
    tft.fillRoundRect(218, y, 96, h, 4, C_CARD);
    tft.drawRoundRect(218, y, 96, h, 4, C_BORDER);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(C_CYAN, C_CARD);
    tft.setTextSize(1);
    tft.drawString(String(rightLabel) + " >", 266, y + 11);
  }

  tft.setTextDatum(TL_DATUM);
}

void screenBase(const char* title, const char* subtitle = nullptr) {
  digitalWrite(SD_CS, HIGH);

  tft.fillScreen(C_BG);
  tft.setTextDatum(TL_DATUM);

  // Top Header Bar
  tft.fillRect(0, 0, 320, 32, C_HEADER);
  tft.drawFastHLine(0, 32, 320, C_BORDER);

  // Brand pill
  tft.fillRoundRect(8, 5, 88, 22, 4, C_ACCENT);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_BG, C_ACCENT);
  tft.setTextSize(1);
  tft.drawString("NUTRIVA V1.5", 52, 16);

  // Right status badge (User / WiFi)
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(C_MUTED, C_HEADER);
  String userBadge = activeUserName.length() ? activeUserName.substring(0, 12) : "Guest";
  if (WiFi.status() == WL_CONNECTED) {
    userBadge += " [WiFi]";
  }
  tft.drawString(userBadge, 312, 16);

  // Section Title & Subtitle
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.setTextSize(2);
  tft.drawString(title, 10, 40);

  if (subtitle != nullptr && strlen(subtitle) > 0) {
    tft.setTextColor(C_CYAN, C_BG);
    tft.setTextSize(1);
    tft.drawString(subtitle, 10, 62);
  }
}

void drawMessageFull(
  const char* title,
  const char* line1,
  const char* line2,
  const char* line3,
  uint16_t accentColor
) {
  screenBase(title);
  drawCard(10, 76, 300, 122, C_CARD, accentColor);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, C_CARD);
  tft.setTextSize(2);

  if (line1) tft.drawString(line1, 160, 106);
  if (line2) {
    tft.setTextColor(C_YELLOW, C_CARD);
    tft.setTextSize(1);
    tft.drawString(line2, 160, 138);
  }
  if (line3) {
    tft.setTextColor(C_MUTED, C_CARD);
    tft.setTextSize(1);
    tft.drawString(line3, 160, 162);
  }
  tft.setTextDatum(TL_DATUM);
}

void drawMessage(const char* title, const char* line1) {
  drawMessageFull(title, line1, nullptr, nullptr, C_ACCENT);
}

void drawMessage(const char* title, const char* line1, uint16_t accentColor) {
  drawMessageFull(title, line1, nullptr, nullptr, accentColor);
}

void drawMessage(const char* title, const char* line1, const char* line2) {
  drawMessageFull(title, line1, line2, nullptr, C_ACCENT);
}

void drawMessage(const char* title, const char* line1, const char* line2, uint16_t accentColor) {
  drawMessageFull(title, line1, line2, nullptr, accentColor);
}

void drawMessage(const char* title, const char* line1, const char* line2, const char* line3) {
  drawMessageFull(title, line1, line2, line3, C_ACCENT);
}

void drawMessage(const char* title, const char* line1, const char* line2, const char* line3, uint16_t accentColor) {
  drawMessageFull(title, line1, line2, line3, accentColor);
}

// Dialog Konfirmasi Horizontal 2 Pilihan (Konsisten Kiri/Kanan/Select)
bool askBinaryChoice(
  const char* title,
  const char* subtitle,
  const char* promptLine1,
  const char* promptLine2,
  const char* leftOption,
  const char* rightOption,
  bool defaultLeft = true
) {
  bool chooseLeft = defaultLeft;
  bool redraw = true;

  while (true) {
    if (redraw) {
      screenBase(title, subtitle);
      drawCard(10, 76, 300, 76, C_CARD, C_BORDER);

      tft.setTextDatum(MC_DATUM);
      tft.setTextColor(C_TEXT, C_CARD);
      tft.setTextSize(1);
      if (promptLine1) tft.drawString(promptLine1, 160, 100);
      if (promptLine2) {
        tft.setTextColor(C_YELLOW, C_CARD);
        tft.drawString(promptLine2, 160, 124);
      }

      // Option Left Box
      uint16_t leftFill = chooseLeft ? C_ACCENT : C_CARD;
      uint16_t leftText = chooseLeft ? C_BG : C_MUTED;
      uint16_t leftBorder = chooseLeft ? C_TEXT : C_BORDER;
      tft.fillRoundRect(10, 162, 145, 40, 6, leftFill);
      tft.drawRoundRect(10, 162, 145, 40, 6, leftBorder);
      tft.setTextColor(leftText, leftFill);
      tft.drawString(leftOption, 82, 182);

      // Option Right Box
      uint16_t rightFill = !chooseLeft ? C_CYAN : C_CARD;
      uint16_t rightText = !chooseLeft ? C_BG : C_MUTED;
      uint16_t rightBorder = !chooseLeft ? C_TEXT : C_BORDER;
      tft.fillRoundRect(165, 162, 145, 40, 6, rightFill);
      tft.drawRoundRect(165, 162, 145, 40, 6, rightBorder);
      tft.setTextColor(rightText, rightFill);
      tft.drawString(rightOption, 237, 182);

      tft.setTextDatum(TL_DATUM);
      drawFooterNav("LEFT", "CONFIRM", "RIGHT");
      redraw = false;
    }

    uint8_t b = waitForButton();
    if (b == LEFT_BUTTON) {
      chooseLeft = true;
      redraw = true;
    } else if (b == RIGHT_BUTTON) {
      chooseLeft = false;
      redraw = true;
    } else if (b == SELECT_BUTTON) {
      return chooseLeft;
    }
  }
}

void drawCalibrationPrompt(bool dummyStep) {
  screenBase(
    dummyStep ? "CALIBRATION (2/2)" : "CALIBRATION (1/2)",
    "Load Cell Sensor Setup"
  );

  drawCard(10, 78, 300, 122, C_CARD, C_CYAN);
  tft.setTextDatum(MC_DATUM);

  if (!dummyStep) {
    tft.setTextColor(C_TEXT, C_CARD);
    tft.setTextSize(2);
    tft.drawString("Empty the Scale", 160, 112);
    tft.setTextColor(C_MUTED, C_CARD);
    tft.setTextSize(1);
    tft.drawString("Make sure nothing is on the plate", 160, 145);
    tft.setTextColor(C_YELLOW, C_CARD);
    tft.drawString("Press the middle button (SELECT) to Tare", 160, 170);
  } else {
    tft.setTextColor(C_TEXT, C_CARD);
    tft.setTextSize(2);
    tft.drawString("Place Dummy Weight", 160, 105);
    tft.setTextColor(C_ACCENT, C_CARD);
    tft.drawString(String(CALIBRATION_DUMMY_G, 0) + " Grams", 160, 135);
    tft.setTextColor(C_YELLOW, C_CARD);
    tft.setTextSize(1);
    tft.drawString("Wait until steady, then press SELECT", 160, 170);
  }

  tft.setTextDatum(TL_DATUM);
  drawFooterNav("", "CONTINUE", "");
}

void drawStageScreen(
  uint8_t stageIndex,
  uint8_t itemIndex,
  uint8_t foodTotal,
  const char* itemName,
  bool isFinishOption,
  uint8_t stageSavedCount,
  float liveWeight
) {
  String subtitle = "Stage " + String(stageIndex + 1) + "/" + String(STAGE_COUNT) +
                    " | Saved in this stage: " + String(stageSavedCount);

  screenBase(stages[stageIndex].title, subtitle.c_str());

  // Carousel Food Selection Card
  uint16_t cardColor = isFinishOption ? C_HEADER : C_CARD_ALT;
  uint16_t borderColor = isFinishOption ? C_YELLOW : C_ACCENT;
  drawCard(10, 76, 300, 62, cardColor, borderColor);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_MUTED, cardColor);
  tft.setTextSize(1);
  if (isFinishOption) {
    tft.drawString("STAGE NAVIGATION:", 18, 84);
  } else {
    String posStr = "FOOD CHOICE (" + String(itemIndex + 1) + "/" + String(foodTotal) + "):";
    tft.drawString(posStr, 18, 84);
  }

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(isFinishOption ? C_YELLOW : C_TEXT, cardColor);
  tft.setTextSize(2);
  tft.drawString(itemName, 160, 114);

  // Live Weight Card
  drawCard(10, 144, 300, 60, C_CARD, C_BORDER);
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(C_MUTED, C_CARD);
  tft.setTextSize(1);
  tft.drawString(isFinishOption ? "Action:" : "Live Weight:", 20, 162);
  tft.drawString("Total Item: " + String(savedCount) + "/" + String(MAX_RESULTS), 20, 184);

  tft.setTextDatum(MR_DATUM);
  if (isFinishOption) {
    tft.setTextColor(C_YELLOW, C_CARD);
    tft.setTextSize(1);
    tft.drawString(stageSavedCount > 0 ? "Press SELECT -> Next Stage" : "Press SELECT -> Skip Stage", 298, 174);
  } else {
    tft.setTextColor(C_CYAN, C_CARD);
    tft.setTextSize(2);
    tft.drawString(String(liveWeight, 1) + " g", 298, 174);
  }

  tft.setTextDatum(TL_DATUM);
  drawFooterNav("PREVIOUS", isFinishOption ? "CONTINUE >>" : "WEIGH", "NEXT");
}

void updateWeightDisplay(float weight, bool isFinishOption) {
  if (isFinishOption) return;

  tft.fillRect(145, 152, 158, 44, C_CARD);
  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(C_CYAN, C_CARD);
  tft.setTextSize(2);
  tft.drawString(String(weight, 1) + " g", 298, 174);
  tft.setTextDatum(TL_DATUM);
}

// ============================================================
// MICROSD (SHARED VSPI DENGAN TFT)
// ============================================================

bool initSD() {
  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);

  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);

  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, -1);

  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  for (uint8_t i = 0; i < 20; i++) {
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();
  delay(50);

  const uint32_t speeds[] = {1000000, 400000, 4000000};
  bool ok = false;

  for (uint8_t i = 0; i < 3 && !ok; i++) {
    Serial.print("[SD] Coba SD.begin @ ");
    Serial.print(speeds[i]);
    Serial.println(" Hz");

    SD.end();
    digitalWrite(SD_CS, HIGH);
    delay(100);

    ok = SD.begin(SD_CS, SPI, speeds[i]);
  }

  if (!ok) {
    logError("SD", "SD.begin failed");
    return false;
  }

  digitalWrite(SD_CS, HIGH);

  if (SD.cardType() == CARD_NONE) {
    logError("SD", "No card detected");
    return false;
  }

  logMsg("SD", "MicroSD ready");
  return true;
}

// ============================================================
// DATABASE
// ============================================================

bool loadAndValidateDatabase() {
  digitalWrite(SD_CS, HIGH);

  if (!SD.exists(DATABASE_PATH)) {
    logError("DATABASE", "foods.json tidak ditemukan");
    return false;
  }

  File file = SD.open(DATABASE_PATH, FILE_READ);
  if (!file) {
    logError("DATABASE", "Gagal membuka foods.json");
    return false;
  }

  DeserializationError err = deserializeJson(db, file);
  file.close();
  digitalWrite(SD_CS, HIGH);

  if (err) {
    Serial.print("[DATABASE] JSON error: ");
    Serial.println(err.c_str());
    return false;
  }

  if (!db.is<JsonObject>() || !db["foods"].is<JsonArray>()) {
    logError("DATABASE", "Root harus object dan memiliki foods[]");
    return false;
  }

  JsonArray foods = db["foods"].as<JsonArray>();
  if (foods.size() == 0) {
    logError("DATABASE", "foods[] kosong");
    return false;
  }

  uint16_t valid = 0;
  for (JsonVariant item : foods) {
    if (!item.is<JsonObject>()) continue;
    JsonObject food = item.as<JsonObject>();

    bool hasName = food["name"].is<const char*>();
    bool hasBasis = food["basis_g"].is<float>() || food["basis_g"].is<int>() || food["basis_g"].is<double>();
    bool hasMacros =
      food.containsKey("energy_kcal") &&
      food.containsKey("carbohydrate_g") &&
      food.containsKey("protein_g") &&
      food.containsKey("fat_g") &&
      food.containsKey("fiber_g");

    if (hasName && hasBasis && hasMacros) {
      valid++;
    }
  }

  if (valid != foods.size()) {
    logError("DATABASE", "Ada record makanan tidak valid");
    return false;
  }

  logMsg("DATABASE", "JSON parsed and validated");
  return true;
}

// ============================================================
// FOOD CATEGORY
// ============================================================

bool categoryMatches(const char* category, uint8_t stageType) {
  if (category == nullptr) return false;

  if (stageType == 0) {
    return !strcmp(category, "carbohydrate") || !strcmp(category, "karbohidrat") || !strcmp(category, "umbi");
  }
  if (stageType == 1) {
    return !strcmp(category, "protein") || !strcmp(category, "protein_hewani") ||
           !strcmp(category, "protein_nabati") || !strcmp(category, "kacang_kacangan") || !strcmp(category, "susu");
  }
  if (stageType == 2) {
    return !strcmp(category, "vegetable") || !strcmp(category, "sayuran");
  }
  if (stageType == 3) {
    return !strcmp(category, "fruit") || !strcmp(category, "buah");
  }
  if (!strcmp(category, "other") || !strcmp(category, "lainnya")) {
    return true;
  }

  return !categoryMatches(category, 0) &&
         !categoryMatches(category, 1) &&
         !categoryMatches(category, 2) &&
         !categoryMatches(category, 3);
}

uint8_t collectStageFoods(uint8_t stageType, JsonObject out[]) {
  JsonArray foods = db["foods"].as<JsonArray>();
  uint8_t count = 0;

  for (JsonVariant item : foods) {
    if (!item.is<JsonObject>()) continue;
    JsonObject food = item.as<JsonObject>();
    const char* category = food["category"] | "";

    if (categoryMatches(category, stageType) && count < MAX_STAGE_FOODS) {
      out[count++] = food;
    }
  }
  return count;
}

// ============================================================
// HX711
// ============================================================

bool initHX711() {
  scale.begin(HX711_DOUT, HX711_SCK);
  uint32_t start = millis();

  while (!scale.is_ready()) {
    if (millis() - start > 8000UL) {
      logError("HX711", "Timeout: periksa wiring");
      return false;
    }
    delay(50);
  }

  logMsg("HX711", "Sensor ready");
  return true;
}

float readWeight(uint8_t samples = 5) {
  if (!scale.is_ready()) return NAN;
  return scale.get_units(samples);
}

float medianOf(float *values, uint8_t count) {
  if (count == 0) return NAN;

  float sorted[9];
  if (count > 9) count = 9;

  for (uint8_t i = 0; i < count; i++) {
    sorted[i] = values[i];
  }

  for (uint8_t i = 1; i < count; i++) {
    float key = sorted[i];
    int8_t j = (int8_t)i - 1;
    while (j >= 0 && sorted[j] > key) {
      sorted[j + 1] = sorted[j];
      j--;
    }
    sorted[j + 1] = key;
  }

  if (count % 2 == 1) return sorted[count / 2];
  return (sorted[count / 2 - 1] + sorted[count / 2]) / 2.0f;
}

bool captureStableWeight(float &measured) {
  const uint8_t REQUIRED_SAMPLES = 9;
  const uint8_t REQUIRED_MATCHES = 7;
  const uint32_t CAPTURE_TIMEOUT_MS = 3500;

  float readings[REQUIRED_SAMPLES];
  uint8_t count = 0;
  uint32_t started = millis();

  while (count < REQUIRED_SAMPLES && millis() - started < CAPTURE_TIMEOUT_MS) {
    if (scale.is_ready()) {
      float value = scale.get_units(1);
      if (!isnan(value) && isfinite(value)) {
        readings[count++] = value;
      }
    }
    delay(10);
  }

  if (count < REQUIRED_SAMPLES) return false;

  float median = medianOf(readings, count);
  uint8_t matching = 0;

  for (uint8_t i = 0; i < count; i++) {
    if (fabs(readings[i] - median) <= STABLE_TOLERANCE_G) {
      matching++;
    }
  }

  if (matching < REQUIRED_MATCHES || median < 1.0f) {
    return false;
  }

  measured = median;
  return true;
}

// ============================================================
// CALIBRATION
// ============================================================

bool runCalibration() {
  drawCalibrationPrompt(false);
  Serial.println("[CAL] Kosongkan timbangan, tekan SELECT.");

  while (waitForButton() != SELECT_BUTTON) {}

  if (!scale.is_ready()) {
    logError("CAL", "HX711 tidak ready");
    return false;
  }

  scale.set_scale(1.0f);
  scale.tare(20);
  logMsg("CAL", "Tare awal selesai");

  drawCalibrationPrompt(true);
  Serial.println("[CAL] Letakkan dummy lalu tekan SELECT.");

  while (waitForButton() != SELECT_BUTTON) {}
  delay(300);

  long rawValue = scale.get_value(20);
  if (labs(rawValue) < 100) {
    logError("CAL", "Raw calibration value terlalu kecil");
    return false;
  }

  calibrationFactor = (float)rawValue / CALIBRATION_DUMMY_G;
  if (fabs(calibrationFactor) < 0.001f) {
    logError("CAL", "Calibration factor tidak valid");
    return false;
  }

  scale.set_scale(calibrationFactor);
  logMsg("CAL", "Auto calibration complete");

  drawMessage("CALIBRATION DONE", "Remove Dummy Weight", "Waiting for empty scale (0g)...");

  uint32_t emptyStart = millis();
  while (millis() - emptyStart < 30000UL) {
    float w = scale.get_units(3);
    if (!isnan(w) && fabs(w) <= EMPTY_THRESHOLD_G) {
      delay(400);
      float w2 = scale.get_units(3);
      if (!isnan(w2) && fabs(w2) <= EMPTY_THRESHOLD_G) {
        scale.tare(15);
        return true;
      }
    }
    delay(150);
  }

  drawMessage("WARNING", "Scale Not Empty", "Please retry from the menu", C_RED);
  return false;
}

// ============================================================
// NUTRITION CALCULATION & COMPREHENSIVE ANALYSIS
// ============================================================

bool nutrientValue(JsonVariant value, float multiplier, float &out) {
  if (value.isNull()) {
    out = 0;
    return false;
  }
  if (!(value.is<float>() || value.is<double>() || value.is<int>() ||
        value.is<long>() || value.is<unsigned int>() || value.is<unsigned long>())) {
    out = 0;
    return false;
  }
  out = value.as<float>() * multiplier;
  return true;
}

MacroTotals calculateMacros(JsonObject food, float weightG) {
  MacroTotals m;
  m.weightG = weightG;

  float basis = food["basis_g"] | 0.0f;
  if (basis <= 0 || weightG < 0) {
    m.kcalKnown = false;
    m.carbsKnown = false;
    m.proteinKnown = false;
    m.fatKnown = false;
    m.fiberKnown = false;
    return m;
  }

  float factor = weightG / basis;
  m.kcalKnown    = nutrientValue(food["energy_kcal"], factor, m.kcal);
  m.carbsKnown   = nutrientValue(food["carbohydrate_g"], factor, m.carbs);
  m.proteinKnown = nutrientValue(food["protein_g"], factor, m.protein);
  m.fatKnown     = nutrientValue(food["fat_g"], factor, m.fat);
  m.fiberKnown   = nutrientValue(food["fiber_g"], factor, m.fiber);

  return m;
}

void addMacros(MacroTotals &total, const MacroTotals &item) {
  total.weightG += item.weightG;
  total.kcal    += item.kcal;
  total.carbs   += item.carbs;
  total.protein += item.protein;
  total.fat     += item.fat;
  total.fiber   += item.fiber;

  total.kcalKnown    &= item.kcalKnown;
  total.carbsKnown   &= item.carbsKnown;
  total.proteinKnown &= item.proteinKnown;
  total.fatKnown     &= item.fatKnown;
  total.fiberKnown   &= item.fiberKnown;
}

void evaluateNutrition(const MacroTotals &total, int ageYears) {
  NutritionAnalysis &na = currentNutritionAnalysis;
  na = NutritionAnalysis();

  // 1. BMI (IMT) Calculation
  if (activeHeightCm >= 50.0f && activeWeightKg >= 10.0f) {
    float hMeter = activeHeightCm / 100.0f;
    na.bmi = activeWeightKg / (hMeter * hMeter);
    if (na.bmi < 18.5f) na.bmiCategory = "Underweight";
    else if (na.bmi < 25.0f) na.bmiCategory = "Normal (Ideal)";
    else if (na.bmi < 30.0f) na.bmiCategory = "Overweight";
    else na.bmiCategory = "Obese";
  }

  // 2. Daily Calorie & Macro Target (Mifflin-St Jeor atau Default AKG 2150 kkal)
  if (activeHeightCm >= 50.0f && activeWeightKg >= 10.0f) {
    int assumedAge = (ageYears > 0 && ageYears < 110) ? ageYears : 25;
    float bmr = 10.0f * activeWeightKg + 6.25f * activeHeightCm - 5.0f * assumedAge;
    if (activeSex == "female") bmr -= 161.0f;
    else bmr += 5.0f;

    float actFactor = 1.375f;
    if (activeActivity == "sedentary") actFactor = 1.2f;
    else if (activeActivity == "light") actFactor = 1.375f;
    else if (activeActivity == "moderate") actFactor = 1.55f;
    else if (activeActivity == "active") actFactor = 1.725f;
    else if (activeActivity == "very_active") actFactor = 1.9f;

    na.targetDailyKcal = bmr * actFactor;

    if (activeGoal == "lose" && assumedAge >= 18) na.targetDailyKcal *= 0.85f;
    else if (activeGoal == "gain") na.targetDailyKcal *= 1.15f;

    if (na.targetDailyKcal < 1200.0f) na.targetDailyKcal = 1200.0f;

    float protPerKg = (activeGoal == "gain" || activeGoal == "lose") ? 1.6f : 1.2f;
    na.targetDailyProtein = activeWeightKg * protPerKg;
    na.targetDailyFat = (na.targetDailyKcal * 0.28f) / 9.0f;
    float remKcal = na.targetDailyKcal - (na.targetDailyProtein * 4.0f) - (na.targetDailyFat * 9.0f);
    na.targetDailyCarbs = (remKcal > 400.0f) ? (remKcal / 4.0f) : 150.0f;
    na.targetDailyFiber = 28.0f;
  }

  // 3. Persentase Pemenuhan Harian (%AKG)
  if (na.targetDailyKcal > 0) na.pctDailyKcal = (total.kcal / na.targetDailyKcal) * 100.0f;
  if (na.targetDailyProtein > 0) na.pctDailyProtein = (total.protein / na.targetDailyProtein) * 100.0f;
  if (na.targetDailyCarbs > 0) na.pctDailyCarbs = (total.carbs / na.targetDailyCarbs) * 100.0f;
  if (na.targetDailyFat > 0) na.pctDailyFat = (total.fat / na.targetDailyFat) * 100.0f;
  if (na.targetDailyFiber > 0) na.pctDailyFiber = (total.fiber / na.targetDailyFiber) * 100.0f;

  // 4. Distribusi Kalori Makro (%) & Densitas Energi
  float macroKcalSum = (total.carbs * 4.0f) + (total.protein * 4.0f) + (total.fat * 9.0f);
  if (macroKcalSum > 0.1f) {
    na.carbCalShare = ((total.carbs * 4.0f) / macroKcalSum) * 100.0f;
    na.protCalShare = ((total.protein * 4.0f) / macroKcalSum) * 100.0f;
    na.fatCalShare  = ((total.fat * 9.0f) / macroKcalSum) * 100.0f;
  }

  if (total.weightG > 0.1f) {
    na.energyDensity = total.kcal / total.weightG;
  }

  // 5. Evaluasi Gizi Lokal Otomatis
  if (savedCount == 0 || total.kcal < 5.0f) {
    na.mealVerdict = "NO DATA YET";
  } else if (na.protCalShare >= 22.0f && total.fiber >= 4.0f) {
    na.mealVerdict = "HIGH PROTEIN & FIBER";
  } else if (na.protCalShare >= 22.0f) {
    na.mealVerdict = "HIGH PROTEIN";
  } else if (na.fatCalShare > 45.0f) {
    na.mealVerdict = "HIGH FAT";
  } else if (na.carbCalShare > 70.0f && total.fiber < 3.0f) {
    na.mealVerdict = "CARB-DOMINANT & LOW FIBER";
  } else {
    na.mealVerdict = "FAIRLY BALANCED COMPOSITION";
  }
}

// ============================================================
// MULTI-PAGE NUTRITION REPORT SCREEN
// ============================================================

void drawProgressBar(int16_t x, int16_t y, int16_t w, int16_t h, float pct, uint16_t fillCol) {
  if (pct < 0.0f) pct = 0.0f;
  if (pct > 100.0f) pct = 100.0f;
  tft.fillRoundRect(x, y, w, h, 3, C_BG);
  tft.drawRoundRect(x, y, w, h, 3, C_BORDER);
  int16_t fillW = (int16_t)((w - 2) * (pct / 100.0f));
  if (fillW > 2) {
    tft.fillRoundRect(x + 1, y + 1, fillW, h - 2, 2, fillCol);
  }
}

void showNutritionDashboard(const MacroTotals &total, int ageYears, bool assistantMode) {
  evaluateNutrition(total, ageYears);
  const NutritionAnalysis &na = currentNutritionAnalysis;
  const uint8_t TOTAL_PAGES = 3;
  uint8_t page = 0;
  bool redraw = true;

  while (true) {
    if (redraw) {
      String pageSub = "Page " + String(page + 1) + "/3 | Status: " + na.mealVerdict;
      screenBase("NUTRITION INFORMATION", pageSub.c_str());

      if (page == 0) {
        // HALAMAN 1: MAKRONUTRISI UTAMA
        drawCard(10, 76, 145, 58, C_CARD_ALT, C_ACCENT);
        tft.setTextColor(C_MUTED, C_CARD_ALT);
        tft.setTextSize(1);
        tft.drawString("TOTAL ENERGY", 18, 84);
        tft.setTextColor(C_ACCENT, C_CARD_ALT);
        tft.setTextSize(2);
        tft.drawString(String(total.kcal, 0) + " kcal", 18, 102);

        drawCard(165, 76, 145, 58, C_CARD, C_BORDER);
        tft.setTextColor(C_MUTED, C_CARD);
        tft.setTextSize(1);
        tft.drawString("TOTAL WEIGHT (" + String(savedCount) + " item)", 173, 84);
        tft.setTextColor(C_CYAN, C_CARD);
        tft.setTextSize(2);
        tft.drawString(String(total.weightG, 1) + " g", 173, 102);

        drawCard(10, 140, 300, 66, C_CARD, C_BORDER);
        tft.setTextSize(1);
        tft.setTextColor(C_TEXT, C_CARD);
        tft.drawString("Protein : " + String(total.protein, 1) + " g (" + String(na.protCalShare, 0) + "%)", 18, 148);
        tft.drawString("Carbs   : " + String(total.carbs, 1) + " g (" + String(na.carbCalShare, 0) + "%)", 18, 166);
        tft.drawString("Fat     : " + String(total.fat, 1) + " g (" + String(na.fatCalShare, 0) + "%)", 172, 148);
        tft.drawString("Fiber   : " + String(total.fiber, 1) + " g", 172, 166);

        // Bar visual proporsi Karbo / Protein / Lemak
        tft.setTextColor(C_MUTED, C_CARD);
        tft.drawString("Energy Split:", 18, 186);
        int16_t barX = 115, barW = 185, barY = 186;
        int16_t wCarb = (int16_t)(barW * (na.carbCalShare / 100.0f));
        int16_t wProt = (int16_t)(barW * (na.protCalShare / 100.0f));
        int16_t wFat  = barW - wCarb - wProt;
        if (wCarb > 0) tft.fillRect(barX, barY, wCarb, 10, C_CYAN);
        if (wProt > 0) tft.fillRect(barX + wCarb, barY, wProt, 10, C_ACCENT);
        if (wFat > 0)  tft.fillRect(barX + wCarb + wProt, barY, wFat, 10, C_YELLOW);
      }
      else if (page == 1) {
        // HALAMAN 2: ANALISIS PROFIL, %AKG HARIAN & DENSITAS
        drawCard(10, 76, 300, 130, C_CARD, C_BORDER);
        tft.setTextSize(1);
        tft.setTextColor(C_YELLOW, C_CARD);
        String profLine = "BMI: " + (na.bmi > 0 ? String(na.bmi, 1) + " (" + na.bmiCategory + ")" : "Guest") +
                          " | Target: " + String(na.targetDailyKcal, 0) + " kcal/day";
        tft.drawString(profLine, 18, 84);

        tft.setTextColor(C_TEXT, C_CARD);
        tft.drawString("Calories (" + String(na.pctDailyKcal, 0) + "% Daily)", 18, 104);
        drawProgressBar(160, 104, 140, 10, na.pctDailyKcal, C_ACCENT);

        tft.drawString("Protein (" + String(na.pctDailyProtein, 0) + "% Daily)", 18, 124);
        drawProgressBar(160, 124, 140, 10, na.pctDailyProtein, C_CYAN);

        tft.drawString("Carbs (" + String(na.pctDailyCarbs, 0) + "% Daily)", 18, 144);
        drawProgressBar(160, 144, 140, 10, na.pctDailyCarbs, C_YELLOW);

        tft.drawString("Fiber (" + String(na.pctDailyFiber, 0) + "% Daily)", 18, 164);
        drawProgressBar(160, 164, 140, 10, na.pctDailyFiber, C_ORANGE);

        tft.setTextColor(C_MUTED, C_CARD);
        String densStr = "Energy Density: " + String(na.energyDensity, 2) + " kcal/g";
        tft.drawString(densStr, 18, 186);
      }
      else {
        // HALAMAN 3: RINCIAN ITEM YANG DITIMBANG
        drawCard(10, 76, 300, 130, C_CARD, C_BORDER);
        tft.setTextSize(1);
        tft.setTextColor(C_CYAN, C_CARD);
        tft.drawString("FOOD BREAKDOWN (" + String(savedCount) + " Items):", 18, 84);

        if (savedCount == 0) {
          tft.setTextColor(C_MUTED, C_CARD);
          tft.drawString("No food has been weighed.", 18, 110);
        } else {
          uint8_t maxShow = (savedCount > 6) ? 6 : savedCount;
          for (uint8_t i = 0; i < maxShow; i++) {
            int16_t y = 102 + i * 16;
            tft.setTextColor(C_TEXT, C_CARD);
            String rowLeft = String(i + 1) + ". " + saved[i].name.substring(0, 18);
            tft.drawString(rowLeft, 18, y);

            tft.setTextDatum(TR_DATUM);
            tft.setTextColor(C_ACCENT, C_CARD);
            String rowRight = String(saved[i].weight, 0) + "g | " + String(saved[i].macros.kcal, 0) + " kcal";
            tft.drawString(rowRight, 300, y);
            tft.setTextDatum(TL_DATUM);
          }
          if (savedCount > 6) {
            tft.setTextColor(C_MUTED, C_CARD);
            tft.drawString("+ " + String(savedCount - 6) + " more items (see Serial)", 18, 194);
          }
        }
      }

      drawFooterNav("PREV PAGE", assistantMode ? "CONTINUE >>" : "DONE", "NEXT PAGE");
      redraw = false;
    }

    uint8_t b = waitForButton();
    if (b == LEFT_BUTTON) {
      page = (page + TOTAL_PAGES - 1) % TOTAL_PAGES;
      redraw = true;
    } else if (b == RIGHT_BUTTON) {
      page = (page + 1) % TOTAL_PAGES;
      redraw = true;
    } else if (b == SELECT_BUTTON) {
      break;
    }
  }
}

// ============================================================
// SERIAL REPORT
// ============================================================

void printNutrient(const char* label, float value, bool known, const char* unit) {
  Serial.print(label);
  Serial.print(": ");
  if (!known) {
    Serial.println("DATA TIDAK TERSEDIA");
  } else {
    Serial.print(value, 2);
    Serial.print(" ");
    Serial.println(unit);
  }
}

void printFinalReport(const MacroTotals &total) {
  separator();
  Serial.println("========== NUTRIVA HASIL AKHIR ==========");
  Serial.println("ITEM YANG DITIMBANG:");

  if (savedCount == 0) {
    Serial.println("Tidak ada item tersimpan.");
  }

  for (uint8_t i = 0; i < savedCount; i++) {
    Serial.print(i + 1);
    Serial.print(". ");
    Serial.print(saved[i].stage);
    Serial.print(" | ");
    Serial.print(saved[i].name);
    Serial.print(" | ");
    Serial.print(saved[i].weight, 1);
    Serial.println(" g");

    printNutrient("  Energi", saved[i].macros.kcal, saved[i].macros.kcalKnown, "kcal");
    printNutrient("  Karbohidrat", saved[i].macros.carbs, saved[i].macros.carbsKnown, "g");
    printNutrient("  Protein", saved[i].macros.protein, saved[i].macros.proteinKnown, "g");
    printNutrient("  Lemak", saved[i].macros.fat, saved[i].macros.fatKnown, "g");
    printNutrient("  Serat", saved[i].macros.fiber, saved[i].macros.fiberKnown, "g");
    separator();
  }

  Serial.println("TOTAL NUTRISI:");
  printNutrient("Total Berat", total.weightG, true, "g");
  printNutrient("Kalori", total.kcal, total.kcalKnown, "kcal");
  printNutrient("Karbohidrat", total.carbs, total.carbsKnown, "g");
  printNutrient("Protein", total.protein, total.proteinKnown, "g");
  printNutrient("Lemak", total.fat, total.fatKnown, "g");
  printNutrient("Serat", total.fiber, total.fiberKnown, "g");
  separator();
}

// ============================================================
// WIFI STATION + NTP
// ============================================================

bool wifiCredentialsConfigured() {
  return strlen(WIFI_STA_SSID) > 0 && strcmp(WIFI_STA_SSID, "ISI_NAMA_WIFI_ROUTER") != 0;
}

bool llmKeyConfigured() {
  return strlen(LLM_API_KEY) > 10 && strcmp(LLM_API_KEY, "ISI_API_KEY_PROXY") != 0;
}

bool connectWiFiStation(uint32_t timeoutMs = 12000) {
  if (!wifiCredentialsConfigured()) {
    logError("WIFI", "SSID/password router belum diisi");
    return false;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);

  if (WiFi.status() != WL_CONNECTED) {
    Serial.print("[WIFI] Connecting to: ");
    Serial.println(WIFI_STA_SSID);
    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASSWORD);
  }

  uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < timeoutMs) {
    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[WIFI] Connected. IP: ");
    Serial.println(WiFi.localIP());
    stationConnectAttempted = true;
    return true;
  }

  logError("WIFI", "Gagal terhubung ke router; mode lokal tetap tersedia");
  stationConnectAttempted = true;
  return false;
}

bool ensureWiFiConnected(uint32_t timeoutMs = 12000) {
  if (!wifiCredentialsConfigured()) return false;
  if (WiFi.status() == WL_CONNECTED) return true;

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);

  if (stationConnectAttempted) WiFi.reconnect();
  else WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASSWORD);

  uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < timeoutMs) {
    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {
    stationConnectAttempted = true;
    return true;
  }
  return false;
}

bool getCurrentDate(String &dateOut, int &ageOut) {
  dateOut = "";
  ageOut = -1;

  if (WiFi.status() != WL_CONNECTED) return false;

  if (!ntpConfigured) {
    configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com");
    ntpConfigured = true;
  }

  struct tm timeInfo;
  if (!getLocalTime(&timeInfo, 4500)) {
    logError("NTP", "Waktu internet belum tersedia");
    return false;
  }

  char dateBuffer[11];
  snprintf(dateBuffer, sizeof(dateBuffer), "%04d-%02d-%02d",
           timeInfo.tm_year + 1900, timeInfo.tm_mon + 1, timeInfo.tm_mday);
  dateOut = String(dateBuffer);

  if (activeBirthDate.length() == 10) {
    int birthYear = 0, birthMonth = 0, birthDay = 0;
    if (sscanf(activeBirthDate.c_str(), "%d-%d-%d", &birthYear, &birthMonth, &birthDay) == 3 &&
        birthYear >= 1900 && birthMonth >= 1 && birthMonth <= 12 &&
        birthDay >= 1 && birthDay <= 31) {
      int currentYear = timeInfo.tm_year + 1900;
      int currentMonth = timeInfo.tm_mon + 1;
      int currentDay = timeInfo.tm_mday;
      ageOut = currentYear - birthYear;
      if (currentMonth < birthMonth || (currentMonth == birthMonth && currentDay < birthDay)) {
        ageOut--;
      }
      if (ageOut < 0 || ageOut > 120) ageOut = -1;
    }
  }
  return true;
}

// ============================================================
// NUTRIVA AI REQUEST / RESPONSE
// ============================================================

void addKnownNumber(JsonObject target, const char* key, float value, bool known) {
  if (known && isfinite(value)) target[key] = value;
  else target[key] = nullptr;
}

String buildNutritionPayload(const MacroTotals &total, const String &currentDate, int ageYears) {
  DynamicJsonDocument requestDoc(LLM_REQUEST_DOC_CAPACITY);

  requestDoc["model"] = LLM_MODEL;
  requestDoc["stream"] = false;
  requestDoc["temperature"] = 0.35;
  requestDoc["max_tokens"] = 700;

  JsonArray messages = requestDoc.createNestedArray("messages");
  JsonObject systemMessage = messages.createNestedObject();
  systemMessage["role"] = "system";
  systemMessage["content"] =
    "You are NUTRIVA, an English-language food nutrition assistant. "
    "Analyze ONLY the single meal and user data provided. Do not claim this meal represents a full day. "
    "Do not invent nutrient values, medical diagnoses, allergies, or daily intake history. "
    "If data is null or unknown, say it is unavailable. Give practical, balanced-food suggestions. "
    "Do not prescribe calorie restriction or weight-loss advice to users under 18; give general healthy eating guidance and suggest a qualified health professional for personal targets. "
    "Do not infer energy requirements from one meal alone. Be cautious and concise. "
    "Return ONLY one valid JSON object, no markdown fences, using exactly these keys: "
    "headline (string), assessment (string), good_points (array of up to 2 short strings), "
    "recommendations (array of up to 3 short strings), caution (string). "
    "Write all user-facing text in English.";

  JsonObject userMessage = messages.createNestedObject();
  userMessage["role"] = "user";

  DynamicJsonDocument dataDoc(LLM_REQUEST_DOC_CAPACITY);
  JsonObject user = dataDoc.createNestedObject("user");
  user["user_id"] = activeUserId;
  user["name"] = activeUserName;
  user["birth_date"] = activeBirthDate.length() ? activeBirthDate : String("unknown");
  if (ageYears >= 0) user["age_years"] = ageYears;
  else user["age_years"] = nullptr;
  user["sex"] = activeSex;
  if (activeHeightCm > 0) user["height_cm"] = activeHeightCm;
  else user["height_cm"] = nullptr;
  if (activeWeightKg > 0) user["registered_weight_kg"] = activeWeightKg;
  else user["registered_weight_kg"] = nullptr;
  user["activity_level"] = activeActivity;
  user["goal"] = activeGoal;

  dataDoc["current_date"] = currentDate.length() ? currentDate : String("unknown");
  dataDoc["scope"] = "single_meal_only";

  JsonObject meal = dataDoc.createNestedObject("meal_totals");
  addKnownNumber(meal, "total_weight_g", total.weightG, true);
  addKnownNumber(meal, "energy_kcal", total.kcal, total.kcalKnown);
  addKnownNumber(meal, "carbohydrate_g", total.carbs, total.carbsKnown);
  addKnownNumber(meal, "protein_g", total.protein, total.proteinKnown);
  addKnownNumber(meal, "fat_g", total.fat, total.fatKnown);
  addKnownNumber(meal, "fiber_g", total.fiber, total.fiberKnown);

  JsonArray items = dataDoc.createNestedArray("foods");
  for (uint8_t i = 0; i < savedCount; i++) {
    JsonObject item = items.createNestedObject();
    item["name"] = saved[i].name;
    item["category_stage"] = saved[i].stage;
    item["weight_g"] = saved[i].weight;
    JsonObject macros = item.createNestedObject("nutrients");
    addKnownNumber(macros, "energy_kcal", saved[i].macros.kcal, saved[i].macros.kcalKnown);
    addKnownNumber(macros, "carbohydrate_g", saved[i].macros.carbs, saved[i].macros.carbsKnown);
    addKnownNumber(macros, "protein_g", saved[i].macros.protein, saved[i].macros.proteinKnown);
    addKnownNumber(macros, "fat_g", saved[i].macros.fat, saved[i].macros.fatKnown);
    addKnownNumber(macros, "fiber_g", saved[i].macros.fiber, saved[i].macros.fiberKnown);
  }

  String userContent;
  serializeJson(dataDoc, userContent);
  userMessage["content"] = userContent;

  String requestBody;
  serializeJson(requestDoc, requestBody);

  if (requestDoc.overflowed() || dataDoc.overflowed()) {
    logError("AI", "JSON request overflow; payload tidak dikirim");
    return "";
  }
  return requestBody;
}

String stripCodeFence(String value) {
  value.trim();
  if (value.startsWith("```")) {
    int firstNewline = value.indexOf('\n');
    if (firstNewline >= 0) value = value.substring(firstNewline + 1);
    int lastFence = value.lastIndexOf("```");
    if (lastFence >= 0) value = value.substring(0, lastFence);
  }
  value.trim();
  return value;
}

bool parseAiVerdict(const String &content) {
  AiVerdict &verdict = currentAiVerdict;
  verdict = AiVerdict();

  String clean = stripCodeFence(content);
  DynamicJsonDocument verdictDoc(8192);
  DeserializationError err = deserializeJson(verdictDoc, clean);
  if (err || !verdictDoc.is<JsonObject>()) {
    Serial.print("[AI] Verdict JSON parse gagal: ");
    if (err) Serial.println(err.c_str());
    return false;
  }

  verdict.headline = verdictDoc["headline"] | "AI ANALYSIS RESULT";
  verdict.assessment = verdictDoc["assessment"] | "Analysis finished, but no summary is available.";
  verdict.caution = verdictDoc["caution"] | "Analysis is based on a single meal session.";

  JsonArray good = verdictDoc["good_points"].as<JsonArray>();
  for (JsonVariant v : good) {
    if (verdict.goodCount >= 2) break;
    if (v.is<const char*>()) verdict.goodPoints[verdict.goodCount++] = v.as<String>();
  }

  JsonArray recs = verdictDoc["recommendations"].as<JsonArray>();
  for (JsonVariant v : recs) {
    if (verdict.recommendationCount >= 3) break;
    if (v.is<const char*>()) verdict.recommendations[verdict.recommendationCount++] = v.as<String>();
  }

  return true;
}

void drawWrappedText(const String &text, int16_t x, int16_t y, uint8_t maxChars,
                     uint8_t maxLines, int16_t lineHeight, uint16_t color, uint16_t bgColor = C_CARD) {
  tft.setTextColor(color, bgColor);
  tft.setTextSize(1);

  String remaining = text;
  remaining.trim();
  uint8_t line = 0;

  while (remaining.length() > 0 && line < maxLines) {
    String current;
    if (remaining.length() <= maxChars) {
      current = remaining;
      remaining = "";
    } else {
      int cut = maxChars;
      while (cut > 0 && remaining.charAt(cut) != ' ') cut--;
      if (cut <= 0) cut = maxChars;
      current = remaining.substring(0, cut);
      remaining = remaining.substring(cut);
      remaining.trim();
    }
    tft.drawString(current, x, y + line * lineHeight);
    line++;
  }

  if (remaining.length() > 0 && line > 0) {
    tft.drawString("...", x, y + (line - 1) * lineHeight + 10);
  }
}

void showAiVerdict() {
  const AiVerdict &v = currentAiVerdict;
  const uint8_t PAGE_COUNT = 4;
  uint8_t page = 0;

  while (true) {
    String title = "AI VERDICT (" + String(page + 1) + "/" + String(PAGE_COUNT) + ")";
    screenBase(title.c_str(), v.headline.c_str());
    drawCard(10, 76, 300, 130, C_CARD, C_ACCENT);

    if (page == 0) {
      tft.setTextColor(C_ACCENT, C_CARD);
      tft.setTextSize(1);
      tft.drawString("EVALUATION SUMMARY:", 18, 84);
      drawWrappedText(v.assessment, 18, 102, 46, 6, 15, C_TEXT, C_CARD);
    } else if (page == 1) {
      tft.setTextColor(C_ACCENT, C_CARD);
      tft.setTextSize(1);
      tft.drawString("STRENGTHS:", 18, 84);
      int16_t y = 104;
      for (uint8_t i = 0; i < v.goodCount; i++) {
        drawWrappedText(String("+ ") + v.goodPoints[i], 18, y, 46, 2, 15, C_TEXT, C_CARD);
        y += 40;
      }
      if (v.goodCount == 0) drawWrappedText("No specific points yet.", 18, 106, 46, 3, 15, C_MUTED, C_CARD);
    } else if (page == 2) {
      tft.setTextColor(C_CYAN, C_CARD);
      tft.setTextSize(1);
      tft.drawString("RECOMMENDATIONS:", 18, 84);
      int16_t y = 102;
      for (uint8_t i = 0; i < v.recommendationCount; i++) {
        drawWrappedText(String("> ") + v.recommendations[i], 18, y, 46, 2, 14, C_TEXT, C_CARD);
        y += 32;
      }
      if (v.recommendationCount == 0) drawWrappedText("No additional recommendations.", 18, 106, 46, 3, 15, C_MUTED, C_CARD);
    } else {
      tft.setTextColor(C_YELLOW, C_CARD);
      tft.setTextSize(1);
      tft.drawString("IMPORTANT NOTE:", 18, 84);
      drawWrappedText(v.caution, 18, 104, 46, 6, 15, C_TEXT, C_CARD);
    }

    drawFooterNav("PREV PAGE", "DONE", "NEXT PAGE");

    uint8_t b = waitForButton();
    if (b == LEFT_BUTTON) page = (page + PAGE_COUNT - 1) % PAGE_COUNT;
    else if (b == RIGHT_BUTTON) page = (page + 1) % PAGE_COUNT;
    else if (b == SELECT_BUTTON) break;
  }
}

bool runNutrivaAiAnalysis(const MacroTotals &total) {
  drawMessage("NUTRIVA AI", "Preparing Analysis...", "Nutrition data calculated");

  if (savedCount == 0) {
    drawMessage("NO DATA", "No food yet", "was weighed", C_RED);
    delay(1800);
    return false;
  }

  if (!llmKeyConfigured()) {
    drawMessage("API KEY EMPTY", "Set LLM_API_KEY", "in the firmware config", C_RED);
    delay(2200);
    return false;
  }

  drawMessage("WIFI CONNECTION", "Connecting to Router...", WIFI_STA_SSID, C_CYAN);
  if (!ensureWiFiConnected()) {
    drawMessage("WIFI FAILED", "No internet", "Check router / hotspot", C_RED);
    delay(2500);
    return false;
  }

  String currentDate;
  int ageYears = -1;
  getCurrentDate(currentDate, ageYears);

  String requestBody = buildNutritionPayload(total, currentDate, ageYears);
  if (requestBody.length() == 0) {
    drawMessage("PAYLOAD ERROR", "Failed to build JSON", "Check Serial Monitor", C_RED);
    delay(2000);
    return false;
  }

  drawMessage("NUTRIVA AI", "Sending to AI...", "Waiting for LLM response", C_CYAN);

  WiFiClientSecure secureClient;
  secureClient.setInsecure();
  secureClient.setTimeout(LLM_HTTP_TIMEOUT_MS);

  HTTPClient http;
  http.setTimeout(LLM_HTTP_TIMEOUT_MS);
  http.setReuse(false);

  if (!http.begin(secureClient, LLM_API_URL)) {
    drawMessage("HTTPS ERROR", "Cannot open endpoint", "Check the proxy URL", C_RED);
    delay(2200);
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", String("Bearer ") + LLM_API_KEY);
  http.addHeader("Accept", "application/json");

  int httpCode = http.POST(requestBody);

  if (httpCode < 200 || httpCode >= 300) {
    http.end();
    String statusLine = "HTTP Error " + String(httpCode);
    drawMessage("API FAILED", statusLine.c_str(), "Check Serial Monitor", C_RED);
    delay(2800);
    return false;
  }

  String responseBody = http.getString();
  http.end();

  if (responseBody.length() == 0 || responseBody.length() > 14000) {
    drawMessage("INVALID RESPONSE", "Empty / too large", "Check Serial Monitor", C_RED);
    delay(2200);
    return false;
  }

  DynamicJsonDocument responseDoc(LLM_RESPONSE_DOC_CAPACITY);
  DeserializationError responseError = deserializeJson(responseDoc, responseBody);
  if (responseError) {
    drawMessage("PARSE ERROR", "Invalid JSON format", "Check Serial Monitor", C_RED);
    delay(2200);
    return false;
  }

  const char* contentPtr = responseDoc["choices"][0]["message"]["content"] | "";
  String content = String(contentPtr);
  if (content.length() == 0) {
    drawMessage("EMPTY RESPONSE", "Content field empty", "Check Serial Monitor", C_RED);
    delay(2200);
    return false;
  }

  if (content.length() > LLM_CONTENT_MAX_CHARS) {
    content = content.substring(0, LLM_CONTENT_MAX_CHARS);
  }

  if (!parseAiVerdict(content)) {
    drawMessage("VERDICT ERROR", "AI did not send JSON", "Check Serial Monitor", C_RED);
    delay(2200);
    return false;
  }

  showAiVerdict();
  return true;
}

// ============================================================
// CLEAR OR TARE SCALE BETWEEN ITEMS
// ============================================================

void waitScaleReadyForNextItem() {
  screenBase("PREPARE SCALE", "Preparing next item");
  drawCard(10, 78, 300, 120, C_CARD, C_CYAN);

  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, C_CARD);
  tft.setTextSize(2);
  tft.drawString("Remove Food", 160, 108);
  tft.setTextColor(C_MUTED, C_CARD);
  tft.setTextSize(1);
  tft.drawString("Empty the scale to 0g, OR", 160, 140);
  tft.setTextColor(C_YELLOW, C_CARD);
  tft.drawString("Press SELECT to Tare (Zero the Plate)", 160, 165);
  tft.setTextDatum(TL_DATUM);

  drawFooterNav("", "TARE (ZERO)", "");

  uint32_t emptySince = 0;

  while (true) {
    uint8_t b = readButtonEvent();
    if (b == SELECT_BUTTON) {
      waitButtonRelease();
      drawMessage("TARE PLATE", "Zeroing plate weight...", "Do not touch the scale", C_CYAN);
      scale.tare(12);
      delay(400);
      break;
    }

    float w = readWeight(3);
    if (!isnan(w) && fabs(w) <= EMPTY_THRESHOLD_G) {
      if (emptySince == 0) emptySince = millis();
      if (millis() - emptySince >= 900UL) {
        break;
      }
    } else {
      emptySince = 0;
    }
    delay(80);
  }
}

// ============================================================
// FOOD STAGE (MULTI-ITEM PER CATEGORY + CONSISTENT LEFT/RIGHT)
// ============================================================

void runFoodStage(uint8_t stageIndex, MacroTotals &grandTotal) {
  JsonObject choices[MAX_STAGE_FOODS];
  uint8_t choiceCount = collectStageFoods(stages[stageIndex].type, choices);

  if (choiceCount == 0) {
    drawMessage("EMPTY STAGE", "No food data", "Continuing...", C_YELLOW);
    delay(1000);
    return;
  }

  // Total item di carousel = choiceCount makanan + 1 opsi "[ LANJUT / LEWATI TAHAP ]"
  uint8_t totalCarousel = choiceCount + 1;
  uint8_t selected = 0;
  uint8_t stageSavedCount = 0;
  bool stageFinished = false;
  bool redraw = true;

  float lastShown = -9999.0f;
  uint32_t lastWeightUpdate = 0;
  uint32_t lastSampleAt = 0;

  float liveSamples[5] = {0};
  uint8_t liveSampleCount = 0;
  uint8_t liveSampleIndex = 0;

  while (!stageFinished) {
    bool isFinishOption = (selected == choiceCount);
    const char* itemName = isFinishOption
      ? (stageSavedCount > 0 ? "[ FINISH THIS STAGE >> ]" : "[ SKIP THIS STAGE >> ]")
      : (choices[selected]["name"] | "Food");

    if (redraw) {
      drawStageScreen(
        stageIndex,
        selected,
        choiceCount,
        itemName,
        isFinishOption,
        stageSavedCount,
        0.0f
      );
      redraw = false;
      lastShown = -9999.0f;
      lastWeightUpdate = 0;
    }

    // Ambil sampel berat tiap 80 ms
    if (millis() - lastSampleAt >= 80) {
      lastSampleAt = millis();
      float sample = readWeight(1);
      if (!isnan(sample) && isfinite(sample)) {
        liveSamples[liveSampleIndex] = sample;
        liveSampleIndex = (liveSampleIndex + 1) % 5;
        if (liveSampleCount < 5) liveSampleCount++;
      }
    }

    // Update angka berat di layar tiap 200 ms
    if (!isFinishOption && millis() - lastWeightUpdate >= 200) {
      lastWeightUpdate = millis();
      if (liveSampleCount > 0) {
        float live = medianOf(liveSamples, liveSampleCount);
        if (fabs(live) < 0.5f) live = 0;
        if (fabs(live - lastShown) >= 0.1f) {
          updateWeightDisplay(live, false);
          lastShown = live;
        }
      }
    }

    uint8_t b = readButtonEvent();

    // KIRI (Pin 27) -> Item Sebelumnya
    if (b == LEFT_BUTTON) {
      selected = (selected + totalCarousel - 1) % totalCarousel;
      waitButtonRelease();
      redraw = true;
    }
    // KANAN (Pin 26) -> Item Berikutnya
    else if (b == RIGHT_BUTTON) {
      selected = (selected + 1) % totalCarousel;
      waitButtonRelease();
      redraw = true;
    }
    // SELECT (Pin 25) -> Eksekusi pilihan
    else if (b == SELECT_BUTTON) {
      waitButtonRelease();

      if (isFinishOption) {
        drawMessage(
          stageSavedCount > 0 ? "STAGE DONE" : "STAGE SKIPPED",
          stages[stageIndex].title,
          (String(stageSavedCount) + " item(s) saved in this category").c_str()
        );
        delay(700);
        return;
      }

      if (savedCount >= MAX_RESULTS) {
        drawMessage("MEMORY FULL", "Item limit reached", "Proceeding to results", C_YELLOW);
        delay(1200);
        return;
      }

      float measured = NAN;
      bool stable = captureStableWeight(measured);

      if (!stable) {
        drawMessage("NOT STABLE", "Place food (>1g)", "Hold still, then press SELECT", C_YELLOW);
        delay(1000);
        redraw = true;
      } else {
        JsonObject food = choices[selected];
        MacroTotals m = calculateMacros(food, measured);

        saved[savedCount].name = String(itemName);
        saved[savedCount].stage = String(stages[stageIndex].title);
        saved[savedCount].weight = measured;
        saved[savedCount].macros = m;
        savedCount++;
        stageSavedCount++;

        addMacros(grandTotal, m);

        String weightInfo = String(measured, 1) + " g (" + String(m.kcal, 0) + " kcal)";
        drawMessage("ITEM SAVED!", itemName, weightInfo.c_str(), "Data added successfully");
        delay(900);

        // Kosongkan / Tare timbangan untuk penimbangan berikutnya
        waitScaleReadyForNextItem();
        liveSampleCount = 0;

        if (savedCount >= MAX_RESULTS) {
          stageFinished = true;
        } else {
          // Tanya user apakah mau tambah lauk lagi di kategori ini atau lanjut tahap berikutnya
          bool addMore = askBinaryChoice(
            stages[stageIndex].title,
            (String(stageSavedCount) + " item(s) in this stage so far").c_str(),
            ("Last added: " + String(itemName)).c_str(),
            "Add another item in this category?",
            "+ ADD ITEM",
            "NEXT STAGE >>",
            true
          );

          if (addMore) {
            redraw = true;
          } else {
            stageFinished = true;
          }
        }
      }
    }

    delay(20);
  }
}

// ============================================================
// SESSION
// ============================================================

void runSession(bool assistantMode) {
  MacroTotals grandTotal;
  savedCount = 0;

  if (!runCalibration()) {
    drawFooterNav("", "MAIN MENU", "");
    while (waitForButton() != SELECT_BUTTON) {}
    return;
  }

  drawMessage(
    "READY TO WEIGH",
    "Use < LEFT & RIGHT >",
    "to choose foods in each stage",
    "Press SELECT to weigh"
  );
  delay(1400);

  for (uint8_t i = 0; i < STAGE_COUNT; i++) {
    runFoodStage(i, grandTotal);
  }

  printFinalReport(grandTotal);

  String currentDate;
  int ageYears = -1;
  if (WiFi.status() == WL_CONNECTED) {
    getCurrentDate(currentDate, ageYears);
  }

  // Tampilkan informasi nilai gizi lengkap terlebih dahulu (3 halaman interaktif)
  showNutritionDashboard(grandTotal, ageYears, assistantMode);

  // Jika di mode Nutriva Assistant, beri user pilihan lanjut ke AI Assistant atau tidak
  if (assistantMode) {
    if (savedCount == 0) {
      drawMessage("SESSION DONE", "No food", "was weighed", C_YELLOW);
      delay(1400);
      return;
    }

    bool proceedToAi = askBinaryChoice(
      "NUTRIVA AI ASSISTANT",
      ("User: " + activeUserName).c_str(),
      "Nutrition calculated.",
      "Continue to AI analysis (LLM)?",
      "YES, AI ANALYSIS",
      "NO, FINISH",
      true
    );

    if (proceedToAi) {
      bool aiSuccess = runNutrivaAiAnalysis(grandTotal);
      if (!aiSuccess) {
        drawMessage("AI UNAVAILABLE", "Local nutrition data is safe", "Press SELECT for Main Menu", C_YELLOW);
        drawFooterNav("", "MAIN MENU", "");
        while (waitForButton() != SELECT_BUTTON) {}
      }
    }
  }
}

// ============================================================
// USER PROFILE STORAGE (MicroSD /user/profile.json)
// ============================================================

void setAllChipSelectsHigh() {
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(SD_CS, HIGH);
}

bool saveUsersToSD() {
  setAllChipSelectsHigh();

  if (SD.exists(PROFILE_TEMP_PATH)) {
    SD.remove(PROFILE_TEMP_PATH);
  }

  File tempFile = SD.open(PROFILE_TEMP_PATH, FILE_WRITE);
  if (!tempFile) {
    logError("USER", "Gagal membuat profile.tmp");
    return false;
  }

  size_t expectedBytes = measureJsonPretty(usersDoc);
  size_t written = serializeJsonPretty(usersDoc, tempFile);
  tempFile.flush();
  tempFile.close();
  setAllChipSelectsHigh();

  if (written == 0 || written != expectedBytes || usersDoc.overflowed()) {
    logError("USER", "Gagal serialize profile");
    SD.remove(PROFILE_TEMP_PATH);
    return false;
  }

  if (SD.exists(PROFILE_BACKUP_PATH)) {
    SD.remove(PROFILE_BACKUP_PATH);
  }

  bool hadOriginal = SD.exists(PROFILE_PATH);
  if (hadOriginal && !SD.rename(PROFILE_PATH, PROFILE_BACKUP_PATH)) {
    SD.remove(PROFILE_TEMP_PATH);
    return false;
  }

  if (!SD.rename(PROFILE_TEMP_PATH, PROFILE_PATH)) {
    if (hadOriginal) SD.rename(PROFILE_BACKUP_PATH, PROFILE_PATH);
    return false;
  }

  if (hadOriginal && SD.exists(PROFILE_BACKUP_PATH)) {
    SD.remove(PROFILE_BACKUP_PATH);
  }

  setAllChipSelectsHigh();
  return true;
}

bool loadUsersFromSD() {
  setAllChipSelectsHigh();

  if (!SD.exists(PROFILE_PATH)) {
    usersDoc.clear();
    usersDoc.createNestedArray("users");
    return saveUsersToSD();
  }

  File file = SD.open(PROFILE_PATH, FILE_READ);
  if (!file) return false;

  usersDoc.clear();
  DeserializationError error = deserializeJson(usersDoc, file);
  file.close();
  setAllChipSelectsHigh();

  if (error || !usersDoc["users"].is<JsonArray>()) {
    return false;
  }
  return true;
}

bool initUserStorage() {
  if (!SD.exists("/user")) {
    if (!SD.mkdir("/user")) return false;
  }

  if (!SD.exists(PROFILE_PATH)) {
    usersDoc.clear();
    usersDoc.createNestedArray("users");
    if (!saveUsersToSD()) return false;
  }
  return true;
}

String nextUserId(uint16_t currentCount) {
  char idBuffer[16];
  snprintf(idBuffer, sizeof(idBuffer), "USR%03u", currentCount + 1);
  return String(idBuffer);
}

bool addUserProfile(
  const String &name,
  float heightCm,
  float weightKg,
  const String &birthDate,
  const String &sex,
  const String &activity,
  const String &goal
) {
  if (!loadUsersFromSD()) return false;

  JsonArray users = usersDoc["users"].as<JsonArray>();
  if (users.size() >= MAX_USERS) return false;

  JsonObject user = users.createNestedObject();
  user["user_id"] = nextUserId(users.size() - 1);
  user["name"] = name;
  user["birth_date"] = birthDate;
  user["height_cm"] = heightCm;
  user["weight_kg"] = weightKg;
  user["sex"] = sex;
  user["activity_level"] = activity;
  user["goal"] = goal;

  if (usersDoc.overflowed()) return false;
  return saveUsersToSD();
}

// ============================================================
// REGISTRATION WEB SERVER (ENHANCED UI)
// ============================================================

const char REGISTRATION_PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1">
<title>NUTRIVA | Nutrition Profile Portal</title>
<style>
:root {
  color-scheme: dark;
  --bg: #080d14;
  --card: #101b24;
  --card-border: #1f3a47;
  --input-bg: #0b131a;
  --accent: #24d173;
  --accent-dim: rgba(36, 209, 115, 0.14);
  --cyan: #34ceff;
  --text: #f2f7fa;
  --muted: #8a9ea8;
}
* { box-sizing: border-box; margin: 0; padding: 0; }
body {
  background: radial-gradient(circle at top, #122836 0%, var(--bg) 70%);
  color: var(--text);
  font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
  min-height: 100vh;
  padding: 20px 14px;
}
.container {
  max-width: 460px;
  margin: 0 auto;
  background: var(--card);
  border: 1px solid var(--card-border);
  border-radius: 20px;
  padding: 24px 20px;
  box-shadow: 0 16px 40px rgba(0,0,0,0.55);
}
.header {
  display: flex;
  align-items: center;
  justify-content: space-between;
  margin-bottom: 14px;
  padding-bottom: 14px;
  border-bottom: 1px solid #1a2f3b;
}
.brand {
  font-size: 24px;
  font-weight: 800;
  letter-spacing: 0.8px;
  color: var(--accent);
}
.badge {
  background: var(--accent-dim);
  color: var(--accent);
  border: 1px solid var(--accent);
  font-size: 11px;
  font-weight: 700;
  padding: 4px 10px;
  border-radius: 999px;
}
.subtitle {
  color: var(--muted);
  font-size: 13.5px;
  line-height: 1.5;
  margin-bottom: 18px;
}
.grid-2 {
  display: grid;
  grid-template-columns: 1fr 1fr;
  gap: 12px;
}
.field { margin-bottom: 14px; }
label {
  display: block;
  font-size: 12.5px;
  font-weight: 600;
  color: #c7d7df;
  margin-bottom: 6px;
}
input, select {
  width: 100%;
  padding: 12px 13px;
  border: 1px solid #294452;
  border-radius: 11px;
  background: var(--input-bg);
  color: var(--text);
  font-size: 15px;
  outline: none;
  transition: border-color 0.2s, box-shadow 0.2s;
}
input:focus, select:focus {
  border-color: var(--cyan);
  box-shadow: 0 0 0 3px rgba(52, 206, 255, 0.15);
}
button {
  width: 100%;
  margin-top: 10px;
  padding: 14px;
  border: none;
  border-radius: 12px;
  background: linear-gradient(135deg, #24d173 0%, #17a858 100%);
  color: #041c0f;
  font-size: 15.5px;
  font-weight: 800;
  letter-spacing: 0.5px;
  cursor: pointer;
}
button:active { transform: scale(0.99); }
.footer-note {
  margin-top: 16px;
  text-align: center;
  font-size: 11.5px;
  color: var(--muted);
}
</style>
</head>
<body>
<div class="container">
  <div class="header">
    <div class="brand">NUTRIVA</div>
    <div class="badge">SMART SCALE V1.5</div>
  </div>
  <p class="subtitle">Register your body profile so the daily calorie needs (TDEE), BMI, and AI recommendations match your condition.</p>
  <form method="POST" action="/register">
    <div class="field">
      <label>Username *</label>
      <input name="name" maxlength="40" required autocomplete="name" placeholder="Example: Kevin">
    </div>
    <div class="grid-2">
      <div class="field">
        <label>Height (cm) *</label>
        <input name="height" type="number" min="50" max="250" step="0.1" required placeholder="170">
      </div>
      <div class="field">
        <label>Weight (kg) *</label>
        <input name="weight" type="number" min="5" max="300" step="0.1" required placeholder="65">
      </div>
    </div>
    <div class="grid-2">
      <div class="field">
        <label>Date of Birth</label>
        <input name="birth_date" type="date">
      </div>
      <div class="field">
        <label>Sex</label>
        <select name="sex">
          <option value="not_set">Not specified</option>
          <option value="male">Male</option>
          <option value="female">Female</option>
        </select>
      </div>
    </div>
    <div class="field">
      <label>Daily Activity Level</label>
      <select name="activity">
        <option value="unknown">Not specified</option>
        <option value="sedentary">Sedentary (Little exercise / mostly sitting)</option>
        <option value="light">Light (Exercise 1-3x a week)</option>
        <option value="moderate">Moderate (Exercise 3-5x a week)</option>
        <option value="active">Active (Exercise 6-7x a week)</option>
        <option value="very_active">Very Active (Physical job / athlete)</option>
      </select>
    </div>
    <div class="field">
      <label>Nutrition / Weight Goal</label>
      <select name="goal">
        <option value="maintain">Maintain weight</option>
        <option value="gain">Gain mass / weight (Surplus)</option>
        <option value="lose">Lose weight (Healthy Deficit)</option>
      </select>
    </div>
    <button type="submit">SAVE PROFILE TO NUTRIVA</button>
    <p class="footer-note">Stored locally on the NUTRIVA device MicroSD card.</p>
  </form>
</div>
</body>
</html>
)rawliteral";

const char REGISTRATION_SUCCESS_PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>NUTRIVA | Success</title>
<style>
body {
  background: #080d14;
  color: #f2f7fa;
  font-family: -apple-system, BlinkMacSystemFont, Roboto, sans-serif;
  display: flex;
  align-items: center;
  justify-content: center;
  min-height: 100vh;
  margin: 0;
  padding: 20px;
}
.card {
  max-width: 400px;
  background: #101b24;
  border: 1px solid #24d173;
  border-radius: 20px;
  padding: 32px 24px;
  text-align: center;
}
.icon {
  width: 56px;
  height: 56px;
  border-radius: 50%;
  background: rgba(36, 209, 115, 0.18);
  color: #24d173;
  font-size: 30px;
  line-height: 56px;
  margin: 0 auto 16px;
}
h2 { color: #24d173; margin: 0 0 10px; }
p { color: #9fb0ba; font-size: 14px; line-height: 1.5; }
.btn {
  display: inline-block;
  margin-top: 18px;
  padding: 10px 18px;
  border-radius: 10px;
  background: #1d313d;
  color: #34ceff;
  text-decoration: none;
  font-size: 13px;
  font-weight: 600;
}
</style>
</head>
<body>
<div class="card">
  <div class="icon">&#10003;</div>
  <h2>Profile Saved!</h2>
  <p>User data was saved to the NUTRIVA MicroSD card. Please look at the device screen and press the <b>SELECT</b> button.</p>
  <a class="btn" href="/">+ Add Another User</a>
</div>
</body>
</html>
)rawliteral";

void handleRegistrationPage() {
  server.send_P(200, "text/html; charset=utf-8", REGISTRATION_PAGE);
}

void handleRegistrationSubmit() {
  String name = server.arg("name");
  name.trim();

  float heightCm = server.arg("height").toFloat();
  float weightKg = server.arg("weight").toFloat();
  String birthDate = server.arg("birth_date");
  String sex = server.arg("sex");
  String activity = server.arg("activity");
  String goal = server.arg("goal");

  bool valid = name.length() > 0 && name.length() <= 40 &&
               heightCm >= 50.0f && heightCm <= 250.0f &&
               weightKg >= 5.0f && weightKg <= 300.0f;

  if (!valid) {
    server.send(400, "text/plain; charset=utf-8",
                "Invalid data. Check name, height, and weight.");
    return;
  }

  if (birthDate.length() != 10) birthDate = "";
  if (sex != "male" && sex != "female") sex = "not_set";
  if (activity != "sedentary" && activity != "light" &&
      activity != "moderate" && activity != "active" &&
      activity != "very_active") activity = "unknown";
  if (goal != "gain" && goal != "lose") goal = "maintain";

  bool savedOk = addUserProfile(name, heightCm, weightKg, birthDate, sex, activity, goal);

  if (!savedOk) {
    server.send(500, "text/plain; charset=utf-8",
                "Failed to save profile. Check the MicroSD card and profile.json capacity.");
    return;
  }

  registrationDone = true;
  server.send_P(200, "text/html; charset=utf-8", REGISTRATION_SUCCESS_PAGE);
}

void stopRegistrationServer() {
  if (serverStarted) {
    server.stop();
    serverStarted = false;
  }
  WiFi.softAPdisconnect(true);
  if (wifiCredentialsConfigured()) WiFi.mode(WIFI_STA);
  else WiFi.mode(WIFI_OFF);
  registrationDone = false;
}

void runRegistrationPortal() {
  registrationDone = false;
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  if (wifiCredentialsConfigured() && WiFi.status() != WL_CONNECTED) {
    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASSWORD);
  }

  bool apOk = WiFi.softAP(AP_SSID, AP_PASSWORD);
  if (!apOk) {
    drawMessage("WIFI ERROR", "Failed to create Hotspot", "Please try again", C_RED);
    delay(1800);
    WiFi.mode(WIFI_OFF);
    return;
  }

  if (!webRoutesConfigured) {
    server.on("/", HTTP_GET, handleRegistrationPage);
    server.on("/register", HTTP_POST, handleRegistrationSubmit);
    server.onNotFound([]() {
      server.sendHeader("Location", "/", true);
      server.send(302, "text/plain", "Redirect");
    });
    webRoutesConfigured = true;
  }
  server.begin();
  serverStarted = true;

  screenBase("WEB REGISTRATION PORTAL", "Connect phone to NUTRIVA Hotspot");
  drawCard(10, 76, 300, 128, C_CARD, C_CYAN);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_CARD);
  tft.drawString("1. Connect phone WiFi to:", 20, 88);
  tft.setTextColor(C_ACCENT, C_CARD);
  tft.setTextSize(2);
  tft.drawString(AP_SSID, 20, 104);

  tft.setTextSize(1);
  tft.setTextColor(C_TEXT, C_CARD);
  tft.drawString("WiFi Password : " + String(AP_PASSWORD), 20, 134);
  tft.drawString("2. Open Browser : http://192.168.4.1", 20, 154);
  tft.setTextColor(C_YELLOW, C_CARD);
  tft.drawString("Waiting for form on phone...", 20, 180);

  drawFooterNav("", "CANCEL / CLOSE", "");

  bool finished = false;
  while (!finished) {
    server.handleClient();

    if (registrationDone) {
      drawMessage("REGISTRATION SUCCESS", "Profile Saved!", "Press SELECT to go back");
      drawFooterNav("", "DONE", "");

      while (true) {
        server.handleClient();
        uint8_t button = readButtonEvent();
        if (button == SELECT_BUTTON) {
          waitButtonRelease();
          finished = true;
          break;
        }
        delay(10);
      }
    }

    uint8_t button = readButtonEvent();
    if (button == SELECT_BUTTON) {
      waitButtonRelease();
      finished = true;
    }

    delay(5);
  }

  stopRegistrationServer();
  menuNeedsRedraw = true;
}

// ============================================================
// USER LOGIN / PICKER (CONSISTENT LEFT/RIGHT/SELECT)
// ============================================================

void clearActiveUser() {
  activeUserId = "";
  activeUserName = "";
  activeBirthDate = "";
  activeSex = "not_set";
  activeActivity = "unknown";
  activeGoal = "maintain";
  activeHeightCm = 0.0f;
  activeWeightKg = 0.0f;
}

void drawUserPicker(uint16_t selected, uint16_t userCount) {
  bool isBackOption = (selected == userCount);

  String sub = isBackOption
    ? "Navigation Option"
    : ("User " + String(selected + 1) + " of " + String(userCount));

  screenBase("SELECT USER", sub.c_str());

  if (isBackOption) {
    drawCard(10, 78, 300, 120, C_HEADER, C_YELLOW);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(C_YELLOW, C_HEADER);
    tft.setTextSize(2);
    tft.drawString("[ << BACK TO MENU ]", 160, 125);
    tft.setTextColor(C_MUTED, C_HEADER);
    tft.setTextSize(1);
    tft.drawString("Press SELECT to cancel user selection", 160, 160);
    tft.setTextDatum(TL_DATUM);
  } else {
    JsonArray users = usersDoc["users"].as<JsonArray>();
    JsonObject user = users[selected].as<JsonObject>();

    String name = user["name"] | "No name";
    float height = user["height_cm"] | 0.0f;
    float weight = user["weight_kg"] | 0.0f;
    String id = user["user_id"] | "-";
    String goal = user["goal"] | "maintain";

    drawCard(10, 78, 300, 120, C_CARD, C_ACCENT);
    tft.setTextColor(C_ACCENT, C_CARD);
    tft.setTextSize(2);
    tft.drawString(name.substring(0, 18), 20, 90);

    tft.setTextColor(C_TEXT, C_CARD);
    tft.setTextSize(1);
    tft.drawString("ID User : " + id + "  |  Target: " + goal, 20, 122);
    tft.drawString("Height  : " + String(height, 1) + " cm", 20, 144);
    tft.drawString("Weight  : " + String(weight, 1) + " kg", 20, 164);
  }

  drawFooterNav("PREVIOUS", isBackOption ? "BACK" : "LOGIN USER", "NEXT");
}

bool chooseExistingUser() {
  if (!loadUsersFromSD()) {
    drawMessage("USER ERROR", "Failed to read", "profile.json", C_RED);
    delay(1800);
    return false;
  }

  JsonArray users = usersDoc["users"].as<JsonArray>();
  uint16_t userCount = users.size();

  if (userCount == 0) {
    drawMessage("NO USERS YET", "Choose Register New", "to create a profile", C_YELLOW);
    delay(1800);
    return false;
  }

  // Tambahkan 1 item ekstra di akhir untuk "[ << KEMBALI ]"
  uint16_t totalOptions = userCount + 1;
  uint16_t selected = 0;
  drawUserPicker(selected, userCount);

  while (true) {
    uint8_t button = waitForButton();

    if (button == LEFT_BUTTON) {
      selected = (selected + totalOptions - 1) % totalOptions;
      drawUserPicker(selected, userCount);
    } else if (button == RIGHT_BUTTON) {
      selected = (selected + 1) % totalOptions;
      drawUserPicker(selected, userCount);
    } else if (button == SELECT_BUTTON) {
      if (selected == userCount) {
        return false;
      }

      JsonObject user = users[selected].as<JsonObject>();
      activeUserId = user["user_id"] | "";
      activeUserName = user["name"] | "";
      activeBirthDate = user["birth_date"] | "";
      activeSex = user["sex"] | "not_set";
      activeActivity = user["activity_level"] | "unknown";
      activeGoal = user["goal"] | "maintain";
      activeHeightCm = user["height_cm"] | 0.0f;
      activeWeightKg = user["weight_kg"] | 0.0f;

      drawMessage("LOGIN SUCCESS", activeUserName.c_str(), ("ID: " + activeUserId).c_str());
      delay(1100);
      return true;
    }
  }
}

// ============================================================
// TFT MAIN MENU + USER MENU (CONSISTENT LEFT/RIGHT/SELECT)
// ============================================================

void drawSelectableMenu(
  const char* title,
  const char* subtitle,
  const char* items[],
  uint8_t count,
  uint8_t selected
) {
  screenBase(title, subtitle);

  const int16_t startY = 80;
  const int16_t rowH = 31;

  for (uint8_t i = 0; i < count; i++) {
    int16_t y = startY + (int16_t)i * rowH;
    bool isSel = (i == selected);

    if (isSel) {
      tft.fillRoundRect(10, y, 300, 27, 6, C_CARD_ALT);
      tft.drawRoundRect(10, y, 300, 27, 6, C_ACCENT);
      tft.fillRoundRect(14, y + 4, 6, 19, 2, C_ACCENT);
      tft.setTextColor(C_TEXT, C_CARD_ALT);
    } else {
      tft.fillRoundRect(10, y, 300, 27, 6, C_CARD);
      tft.setTextColor(C_MUTED, C_CARD);
    }

    tft.setTextSize(2);
    tft.drawString(items[i], 28, y + 6);
  }

  drawFooterNav("PREVIOUS", "OPEN MENU", "NEXT");
}

void drawMainMenu() {
  const char* items[] = {
    "1. QUICK WEIGH",
    "2. NUTRIVA ASSISTANT",
    "3. MANAGE USERS"
  };

  String subtitle = activeUserName.length()
    ? ("Active User: " + activeUserName + " (" + activeUserId + ")")
    : "Guest Mode | Please log in for AI";

  drawSelectableMenu("MAIN MENU", subtitle.c_str(), items, 3, mainMenuSelected);
}

void runUserMenu() {
  const char* items[] = {
    "1. REGISTER NEW (WEB)",
    "2. SELECT / LOGIN USER",
    "3. LOGOUT USER",
    "4. << BACK"
  };

  uint8_t selected = 0;
  bool exitMenu = false;

  while (!exitMenu) {
    String subtitle = activeUserName.length()
      ? ("Active: " + activeUserName)
      : "No active user";

    drawSelectableMenu("USER MANAGEMENT", subtitle.c_str(), items, 4, selected);

    uint8_t button = waitForButton();

    // KIRI (Pin 27) -> Sebelumnya (-1)
    if (button == LEFT_BUTTON) {
      selected = (selected + 4 - 1) % 4;
    }
    // KANAN (Pin 26) -> Berikutnya (+1)
    else if (button == RIGHT_BUTTON) {
      selected = (selected + 1) % 4;
    }
    // SELECT (Pin 25) -> Pilih
    else if (button == SELECT_BUTTON) {
      if (selected == 0) {
        runRegistrationPortal();
      } else if (selected == 1) {
        chooseExistingUser();
      } else if (selected == 2) {
        clearActiveUser();
        drawMessage("LOGOUT SUCCESS", "Guest Mode Active", "Profile removed from session");
        delay(1000);
      } else {
        exitMenu = true;
      }
    }
  }

  menuNeedsRedraw = true;
}

// ============================================================
// SETUP
// ============================================================

void setup() {
  Serial.begin(115200);
  delay(700);

  pinMode(BTN_LEFT, INPUT_PULLUP);
  pinMode(BTN_RIGHT, INPUT_PULLUP);
  pinMode(BTN_SELECT, INPUT_PULLUP);

  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);

  Serial.println();
  Serial.println("========== NUTRIVA V1.5 BOOT ==========");

  sdReady = initSD();
  if (sdReady) {
    databaseReady = loadAndValidateDatabase();
    profileStorageReady = initUserStorage();
  }

  digitalWrite(SD_CS, HIGH);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(C_BG);

  drawMessage("NUTRIVA V1.5", "Loading System...", "Please wait a moment");

  if (!sdReady) {
    drawMessage("MICROSD ERROR", "Card not readable", "Check SD slot / wiring", C_RED);
    while (true) delay(1000);
  }

  if (!databaseReady) {
    drawMessage("DATABASE ERROR", "foods.json has a problem", "Check the SD card contents", C_RED);
    while (true) delay(1000);
  }

  if (!profileStorageReady) {
    drawMessage("PROFILE ERROR", "Cannot access /user", "Check the MicroSD card", C_RED);
    while (true) delay(1000);
  }

  hxReady = initHX711();
  if (!hxReady) {
    drawMessage("HX711 ERROR", "Sensor not responding", "Check pins DT=32 & SCK=33", C_RED);
    while (true) delay(1000);
  }

  if (wifiCredentialsConfigured()) {
    drawMessage("WIFI CONNECTION", "Connecting Router...", WIFI_STA_SSID, C_CYAN);
    connectWiFiStation(10000);
  } else {
    WiFi.mode(WIFI_OFF);
  }

  drawMessage("SYSTEM READY", "All Modules Active", "Entering Main Menu...");
  delay(900);
  menuNeedsRedraw = true;
}

// ============================================================
// LOOP - MENU UTAMA
// ============================================================

void loop() {
  if (menuNeedsRedraw) {
    drawMainMenu();
    menuNeedsRedraw = false;
  }

  uint8_t button = readButtonEvent();

  // KIRI (Pin 27) -> Geser ke atas / item sebelumnya (-1)
  if (button == LEFT_BUTTON) {
    mainMenuSelected = (mainMenuSelected + 3 - 1) % 3;
    waitButtonRelease();
    menuNeedsRedraw = true;
  }
  // KANAN (Pin 26) -> Geser ke bawah / item berikutnya (+1)
  else if (button == RIGHT_BUTTON) {
    mainMenuSelected = (mainMenuSelected + 1) % 3;
    waitButtonRelease();
    menuNeedsRedraw = true;
  }
  // SELECT (Pin 25) -> Buka menu yang dipilih
  else if (button == SELECT_BUTTON) {
    waitButtonRelease();

    if (mainMenuSelected == 0) {
      runSession(false);
    } else if (mainMenuSelected == 1) {
      if (activeUserId.length() == 0) {
        drawMessage("NOT LOGGED IN", "Open MANAGE USERS menu", "Select a user before AI", C_YELLOW);
        delay(1600);
      } else {
        runSession(true);
      }
    } else if (mainMenuSelected == 2) {
      runUserMenu();
    }

    menuNeedsRedraw = true;
  }

  delay(10);
}
