# NUTRIVA

AI Nutrition Virtual Assistant: an ESP32 smart scale that weighs each part of a meal in sequence and calculates its nutrition from a local food database, with an optional AI assessment of the result.

**1st Place, Original Best Idea, I-Rotation Malaysia 2026.** Built by Alzam and Alfar of SMP Al Azhar Syifa Budi Cibinong, mentored by Kevin Alfiqih.

![NUTRIVA prototype with TFT interface, three buttons, and meal trays](docs/images/nutriva-prototype.jpg)

## How it works

1. The user profile and food database live as JSON on a MicroSD card, no cloud account needed for the core flow.
2. Food is weighed category by category on the load cell. The firmware captures a stable median reading per item, with skip support from the physical buttons.
3. Nutrition scales linearly from the database basis: `N = W / 100 x N100`, giving calories, carbohydrate, protein, fat, and fiber per item and for the whole meal.
4. Results render on the ILI9341 TFT with left, right, and select button navigation.
5. An optional LLM endpoint can turn the numbers into a plain language assessment with good points, cautions, and recommendations.

## Firmware highlights

- Sequential auto calibration at startup: empty scale tare, then a 200 g reference dummy
- Rolling median filtering and stability validation before a weight is accepted
- Multi item weighing stages with per category flow
- Shared VSPI bus between TFT and MicroSD with separate chip selects, the classic ESP32 trap handled explicitly
- Local web server for profile and food data management
- WiFi station mode with access point fallback for setup
- Optional AI prompt over HTTPS to an OpenAI compatible endpoint

## Wiring

| Function | ESP32 pin |
| --- | --- |
| TFT ILI9341 CS | GPIO5 |
| MicroSD CS | GPIO13 |
| SPI SCK / MISO / MOSI | GPIO18 / 19 / 23 |
| HX711 DOUT / SCK | GPIO32 / 33 |
| Buttons left / right / select | GPIO27 / 26 / 25 |

Libraries: TFT_eSPI (configure `User_Setup.h` for ILI9341, MOSI 23, SCLK 18, CS 5, MISO 19, do not enable HSPI), HX711, ArduinoJson.

## Configuration

Credentials in `firmware/nutriva.ino` are placeholders. Set `WIFI_STA_SSID`, `WIFI_STA_PASSWORD`, `AP_PASSWORD`, and optionally `LLM_API_URL` plus `LLM_API_KEY` before flashing. Copy the food database to the MicroSD card at `/database/foods.json`. A starter database with 46 Indonesian school foods is in `database/foods.json`, using the exact keys the firmware parses. Values are approximate and should be verified against an official food composition table.

## Honest limitations

- Nutrition accuracy is only as good as the database values and the calibration. This is an education and awareness tool, not a medical device.
- The LLM assessment needs internet and a valid API key, and its advice should be read as general guidance.
- Load cell readings drift with temperature and off center loading, which is why startup calibration and median capture exist.

## Status

Competition prototype, presented and awarded at I-Rotation Malaysia 2026. Firmware in this repository is the V1.5 header build distributed as nutriva 1.6, with credentials replaced by placeholders.
