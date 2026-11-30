/*
  Бегущая строка (GyverString) -> версия для ESP8266 с управлением по WiFi
  Оригинал: AlexGyver, https://alexgyver.ru/GyverString/

  Что изменилось по сравнению с оригиналом:
  - Bluetooth заменён на точку доступа WiFi и веб-страницу управления
  - вместо microLED используется Adafruit NeoPixel
  - EEPROM работает через EEPROM.begin() / commit()
  - русские буквы разбираются из UTF-8 по кодовым точкам (есть Ё и ё)

  Класс таймера встроен в этот файл. Рядом в папке скетча нужен только fonts.h.
  Остальные файлы старого проекта (в том числе timerMinim.h) нужно удалить.

  Библиотеки: Adafruit NeoPixel (менеджер библиотек), поддержка плат ESP8266.
  Подключение: DIN ленты -> D2 (GPIO4) на NodeMCU / Wemos D1 mini.
*/

// ================ НАСТРОЙКИ ================
#define AP_SSID "RunningString"   // имя WiFi сети
#define AP_PASS "12345678"        // пароль (минимум 8 символов)

#define LED_PIN 4                 // GPIO4 = D2

#define WIDTH 42                  // ширина матрицы
#define HEIGHT 8                  // высота матрицы

#define MATRIX_TYPE 0             // 0 - зигзаг, 1 - параллельная
#define CONNECTION_ANGLE 0        // 0 - левый нижний, 1 - левый верхний, 2 - правый верхний, 3 - правый нижний
#define STRIP_DIRECTION 0         // 0 - вправо, 1 - вверх, 2 - влево, 3 - вниз

#define D_TEXT_SPEED 100          // скорость по умолчанию (мс)

#define MIRR_V 0                  // отразить текст по вертикали (0 / 1)
#define MIRR_H 0                  // отразить текст по горизонтали (0 / 1)
#define TEXT_HEIGHT 0             // высота, на которой бежит текст (от низа матрицы)
#define LET_WIDTH 5               // ширина буквы
#define LET_HEIGHT 8              // высота буквы
#define SPACE 1                   // пробел между буквами

// ============ ДЛЯ РАЗРАБОТЧИКОВ ============
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <EEPROM.h>
#include <Adafruit_NeoPixel.h>

#include "fonts.h"

// мини-класс таймера (раньше был в timerMinim.h)
class timerMinim {
  public:
    timerMinim(uint32_t interval) {   // объявление таймера с указанием интервала
      _interval = interval;
      _timer = millis();
    }
    void setInterval(uint32_t interval) {   // установка интервала работы таймера
      _interval = interval;
    }
    boolean isReady() {   // true, когда пришло время; сбрасывается сам
      if (millis() - _timer >= _interval) {
        _timer = millis();
        return true;
      }
      return false;
    }
    void reset() {   // ручной сброс таймера
      _timer = millis();
    }
  private:
    uint32_t _timer = 0;
    uint32_t _interval = 0;
};

#define NUM_LEDS (WIDTH * HEIGHT)
#define EEPROM_SIZE 512
#define EEPROM_MARK_ADDR 511      // метка первого запуска
#define MAX_TEXT 250              // максимум байт текста (русская буква = 2 байта)

// EEPROM MAP
// 0 - скорость (интервал, мс), 1 - яркость, 2 - режим, 3 - цвет, 4 - длина строки
// 10.. - строка, 511 - метка первого запуска

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
ESP8266WebServer server(80);
timerMinim scrollTimer(D_TEXT_SPEED);

String runningText = "";
boolean loadingFlag = true, runningState = true, eepromFlag = false, autoFlag = true, showText = true;
byte thisSpeed = 60, thisBright = 60, thisMode = 0, thisColor = 0, thisLength = 0;
uint32_t eepromStamp = 0;
int offsetX = WIDTH;

// ---------- веб-страница ----------
const char PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="ru"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Бегущая строка</title>
<style>
body{font-family:sans-serif;max-width:480px;margin:0 auto;padding:16px;background:#111;color:#eee}
h2{margin-top:0}
label{display:block;margin:14px 0 4px}
textarea,select,button{width:100%;box-sizing:border-box;font-size:16px;padding:10px;border-radius:8px;border:0}
textarea{height:90px;background:#222;color:#eee}
select{background:#222;color:#eee}
button{background:#2a7fff;color:#fff;margin-top:8px}
input[type=range]{width:100%}
#color{height:14px;-webkit-appearance:none;border-radius:7px;background:linear-gradient(90deg,#f00,#ff0,#0f0,#0ff,#00f,#f0f,#f00)}
.row{display:flex;align-items:center;gap:10px;margin:10px 0}
.row input{width:22px;height:22px}
</style></head><body>
<h2>Бегущая строка</h2>
<textarea id="t" maxlength="120" placeholder="Текст"></textarea>
<button id="send">Отправить текст</button>
<div class="row"><input type="checkbox" id="on"><span>Включено</span></div>
<div class="row"><input type="checkbox" id="auto"><span>Повторять бесконечно</span></div>
<button id="replay">Показать ещё раз</button>
<label>Скорость</label><input type="range" id="speed" min="1" max="100">
<label>Яркость</label><input type="range" id="bright" min="1" max="255">
<label>Режим цвета</label>
<select id="mode"><option value="0">Один цвет</option><option value="1">Радуга по тексту</option><option value="2">Каждая буква своим цветом</option></select>
<label>Цвет (для режима «Один цвет»)</label><input type="range" id="color" min="0" max="255">
<script>
const $=id=>document.getElementById(id);
const set=q=>fetch('/set?'+q);
fetch('/state').then(r=>r.json()).then(s=>{
  $('t').value=s.text;$('on').checked=!!s.on;$('auto').checked=!!s.auto;
  $('speed').value=s.speed;$('bright').value=s.bright;$('mode').value=s.mode;$('color').value=s.color;
});
$('send').onclick=()=>fetch('/text',{method:'POST',headers:{'Content-Type':'text/plain;charset=utf-8'},body:$('t').value});
$('on').onchange=e=>set('on='+(e.target.checked?1:0));
$('auto').onchange=e=>set('auto='+(e.target.checked?1:0));
$('replay').onclick=()=>set('replay=1');
$('speed').onchange=e=>set('speed='+e.target.value);
$('bright').onchange=e=>set('bright='+e.target.value);
$('mode').onchange=e=>set('mode='+e.target.value);
$('color').onchange=e=>set('color='+e.target.value);
</script></body></html>)rawliteral";

// ---------- НАСТРОЙКА МАТРИЦЫ ----------
#if (CONNECTION_ANGLE == 0 && STRIP_DIRECTION == 0)
#define _WIDTH WIDTH
#define THIS_X x
#define THIS_Y y
#elif (CONNECTION_ANGLE == 0 && STRIP_DIRECTION == 1)
#define _WIDTH HEIGHT
#define THIS_X y
#define THIS_Y x
#elif (CONNECTION_ANGLE == 1 && STRIP_DIRECTION == 0)
#define _WIDTH WIDTH
#define THIS_X x
#define THIS_Y (HEIGHT - y - 1)
#elif (CONNECTION_ANGLE == 1 && STRIP_DIRECTION == 3)
#define _WIDTH HEIGHT
#define THIS_X (HEIGHT - y - 1)
#define THIS_Y x
#elif (CONNECTION_ANGLE == 2 && STRIP_DIRECTION == 2)
#define _WIDTH WIDTH
#define THIS_X (WIDTH - x - 1)
#define THIS_Y (HEIGHT - y - 1)
#elif (CONNECTION_ANGLE == 2 && STRIP_DIRECTION == 3)
#define _WIDTH HEIGHT
#define THIS_X (HEIGHT - y - 1)
#define THIS_Y (WIDTH - x - 1)
#elif (CONNECTION_ANGLE == 3 && STRIP_DIRECTION == 2)
#define _WIDTH WIDTH
#define THIS_X (WIDTH - x - 1)
#define THIS_Y y
#elif (CONNECTION_ANGLE == 3 && STRIP_DIRECTION == 1)
#define _WIDTH HEIGHT
#define THIS_X y
#define THIS_Y (WIDTH - x - 1)
#else
#define _WIDTH WIDTH
#define THIS_X x
#define THIS_Y y
#pragma message "Wrong matrix parameters! Set to default"
#endif

// номер пикселя в ленте по координатам
uint16_t getPixelNumber(int x, int y) {
  if ((THIS_Y % 2 == 0) || MATRIX_TYPE) {
    return (THIS_Y * _WIDTH + THIS_X);
  } else {
    return (THIS_Y * _WIDTH + _WIDTH - THIS_X - 1);
  }
}

// ---------- SETUP / LOOP ----------
void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println(ESP.getResetInfo());   // причина прошлой перезагрузки
  EEPROM.begin(EEPROM_SIZE);
  if (EEPROM.read(EEPROM_MARK_ADDR) != 100) {   // первый запуск
    EEPROM.write(EEPROM_MARK_ADDR, 100);
    for (int i = 10; i < 300; i++) EEPROM.write(i, 0);
    EEPROM.write(0, 60);
    EEPROM.write(1, 60);
    EEPROM.write(2, 0);
    EEPROM.write(3, 0);
    EEPROM.write(4, 0);
    EEPROM.commit();
  }
  thisSpeed = EEPROM.read(0);
  thisBright = EEPROM.read(1);
  thisMode = EEPROM.read(2);
  thisColor = EEPROM.read(3);
  thisLength = EEPROM.read(4);

  if (thisSpeed < 10 || thisSpeed > 109) thisSpeed = 60;
  if (thisBright < 1) thisBright = 1;
  if (thisMode > 2) thisMode = 0;
  if (thisLength > MAX_TEXT) thisLength = 0;

  for (byte i = 0; i < thisLength; i++) runningText += (char)EEPROM.read(10 + i);

  strip.begin();
  strip.setBrightness(thisBright);
  strip.clear();
  strip.show();
  scrollTimer.setInterval(thisSpeed);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);        // адрес страницы: http://192.168.4.1

  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html; charset=utf-8", PAGE); });
  server.on("/state", HTTP_GET, handleState);
  server.on("/set", HTTP_GET, handleSet);
  server.on("/text", HTTP_POST, handleText);
  server.begin();
}

void loop() {
  server.handleClient();
  if (runningState) fillString(runningText, thisMode);
  eepromTick();
}

// ---------- ВЕБ ----------
String jsonEscape(const String &s) {
  String o;
  for (unsigned i = 0; i < s.length(); i++) {
    uint8_t c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
    else if (c < 32) o += ' ';
    else o += (char)c;
  }
  return o;
}

void handleState() {
  String j = "{\"speed\":" + String(110 - thisSpeed);
  j += ",\"bright\":" + String(thisBright);
  j += ",\"mode\":" + String(thisMode);
  j += ",\"color\":" + String(thisColor);
  j += ",\"on\":" + String(runningState ? 1 : 0);
  j += ",\"auto\":" + String(autoFlag ? 1 : 0);
  j += ",\"text\":\"" + jsonEscape(runningText) + "\"}";
  server.send(200, "application/json", j);
}

void handleSet() {
  if (server.hasArg("speed")) {
    int v = constrain(server.arg("speed").toInt(), 1, 100);
    thisSpeed = 110 - v;
    scrollTimer.setInterval(thisSpeed);
  }
  if (server.hasArg("bright")) {
    thisBright = constrain(server.arg("bright").toInt(), 1, 255);
    strip.setBrightness(thisBright);
  }
  if (server.hasArg("mode")) thisMode = constrain(server.arg("mode").toInt(), 0, 2);
  if (server.hasArg("color")) thisColor = constrain(server.arg("color").toInt(), 0, 255);
  if (server.hasArg("on")) toggleText(server.arg("on") == "1");
  if (server.hasArg("auto")) {
    autoFlag = (server.arg("auto") == "1");
    if (autoFlag) showText = true;
  }
  if (server.hasArg("replay")) {
    loadingFlag = true;
    showText = true;
  }
  updateSettings();
  server.send(200, "text/plain", "OK");
}

void handleText() {
  String t = server.arg("plain");
  t.replace("\r", " ");
  t.replace("\n", " ");
  if (t.length() > MAX_TEXT) t = t.substring(0, MAX_TEXT);
  runningText = t;
  thisLength = runningText.length();
  runningState = true;
  showText = true;
  loadingFlag = true;
  updateSettings();
  server.send(200, "text/plain", "OK");
}

void toggleText(boolean state) {
  if (state) {
    runningState = true;
    loadingFlag = true;
  } else {
    runningState = false;
    strip.clear();
    strip.show();
  }
}

// ---------- EEPROM ----------
void updateSettings() {
  eepromFlag = true;
  eepromStamp = millis();
}

void eepromTick() {
  if (!eepromFlag || millis() - eepromStamp < 5000) return;   // пишем через 5 с после последнего изменения
  eepromFlag = false;
  EEPROM.write(0, thisSpeed);
  EEPROM.write(1, thisBright);
  EEPROM.write(2, thisMode);
  EEPROM.write(3, thisColor);
  EEPROM.write(4, thisLength);
  for (byte i = 0; i < thisLength; i++) EEPROM.write(10 + i, runningText[i]);
  EEPROM.commit();   // реально пишет во флеш, только если данные изменились
}

// ---------- БЕГУЩИЙ ТЕКСТ ----------
// следующий символ UTF-8 -> номер глифа в fontHEX (-1 если символа нет в шрифте)
int nextGlyph(const String &s, unsigned &i) {
  uint8_t c = s[i++];
  uint32_t cp;
  if (c < 0x80) {
    cp = c;
  } else if ((c & 0xE0) == 0xC0) {
    if (i >= s.length()) return -1;
    cp = ((uint32_t)(c & 0x1F) << 6) | (s[i++] & 0x3F);
  } else if ((c & 0xF0) == 0xE0) {
    i += 2;
    return -1;
  } else if ((c & 0xF8) == 0xF0) {
    i += 3;
    return -1;
  } else {
    return -1;
  }
  if (cp >= 32 && cp <= 126) return cp - 32;                 // ASCII
  if (cp >= 0x410 && cp <= 0x42F) return 95 + (cp - 0x410);  // А-Я
  if (cp >= 0x430 && cp <= 0x44F) return 127 + (cp - 0x430); // а-я
  if (cp == 0x401) return 95 + 5;                            // Ё -> Е
  if (cp == 0x451) return 127 + 5;                           // ё -> е
  return -1;
}

void fillString(String &text, byte mode) {
  if (loadingFlag) {
    offsetX = WIDTH;   // перемотка в правый край
    loadingFlag = false;
  }

  if (scrollTimer.isReady() && showText) {
    strip.clear();
    int j = 0;
    unsigned i = 0;
    while (i < text.length()) {
      int g = nextGlyph(text, i);
      if (g < 0) continue;
      drawLetter(j, g, offsetX + j * (LET_WIDTH + SPACE), mode);
      j++;
    }

    offsetX--;
    if (offsetX < -j * (LET_WIDTH + SPACE)) {    // строка убежала
      offsetX = WIDTH + 3;
      Serial.printf("pass done, heap=%u, uptime=%lus\n", ESP.getFreeHeap(), millis() / 1000);
      if (!autoFlag) {
        showText = false;
        strip.clear();
      }
    }
    strip.show();
  }
}

void drawLetter(int index, int glyph, int offset, byte mode) {
  int8_t start_pos = 0, finish_pos = LET_WIDTH;
  uint32_t letterColor;
  if (mode == 1) letterColor = strip.ColorHSV((uint16_t)(byte(offset * 10)) * 257, 255, 255);
  else if (mode == 2) letterColor = strip.ColorHSV((uint16_t)(byte(index * 30)) * 257, 255, 255);
  else letterColor = strip.ColorHSV((uint16_t)thisColor * 257, 255, 255);

  if (offset < -LET_WIDTH || offset > WIDTH) return;
  if (offset < 0) start_pos = -offset;
  if (offset > (WIDTH - LET_WIDTH)) finish_pos = WIDTH - offset;

  for (byte i = start_pos; i < finish_pos; i++) {
    uint8_t thisByte;
    if (MIRR_V) thisByte = pgm_read_byte(&(fontHEX[glyph][LET_WIDTH - 1 - i]));
    else thisByte = pgm_read_byte(&(fontHEX[glyph][i]));

    for (byte j = 0; j < LET_HEIGHT; j++) {
      boolean thisBit;
      if (MIRR_H) thisBit = thisByte & (1 << j);
      else thisBit = thisByte & (1 << (LET_HEIGHT - 1 - j));

      if (thisBit) strip.setPixelColor(getPixelNumber(offset + i, TEXT_HEIGHT + j), letterColor);
    }
  }
}