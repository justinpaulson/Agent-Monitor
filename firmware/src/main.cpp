// Agent Monitor firmware — M5StickS3 (ESP32-S3, 1.14" 135x240 screen, two
// buttons, built-in battery). M5Unified handles the board's display, buttons
// and battery, so no pin numbers are needed here.
//
// The Mac daemon sends one JSON line over USB serial every ~2s and on every change:
//   {"s":[["c","d","my-repo",340,48200,5,23]],"u":{"c":[3,5],"x":[9,-1]}}
// s: sessions, each [agent, state, name, workSeconds, tokens, filesChanged, toolCalls]
//   agent: c = Claude, x = Codex
//   state: a = needs attention, w = working, d = done, i = idle
// u: plan usage percent per agent as [week, 5-hour session]; -1 = not available
//
// There is one page per agent. The two bars at the top show how much of that
// agent's weekly and 5-hour allowance is left; both start full and drain.
//   Button A (front): step through the agent's sessions, then back to the summary.
//   Button B (side):  switch between Claude and Codex.
//
// With no Mac sending data for 15 seconds it plays a short demo, marked "DEMO".

#include <Arduino.h>
#include <ArduinoJson.h>
#include <M5Unified.h>
#include "logos.h"

// ---- State ------------------------------------------------------------------
struct Session {
  char agent;  // 'c' or 'x'
  char state;  // 'a', 'w', 'd', 'i'
  char name[20];
  int32_t workSeconds;   // time spent working
  int32_t tokens;        // -1 = not known yet
  int16_t filesChanged;
  int16_t toolCalls;
};

struct Rgb {
  uint8_t r, g, b;
};

static const int MAX_SESSIONS = 12;
static const int AGENT_COUNT = 2;
static const char AGENT_IDS[AGENT_COUNT] = {'c', 'x'};
static const uint8_t *AGENT_LOGOS[AGENT_COUNT] = {LOGO_CLAUDE, LOGO_CODEX};
static const Rgb AGENT_LOGO_COLORS[AGENT_COUNT] = {{217, 119, 87}, {255, 255, 255}};
static const Rgb AGENT_ACCENTS[AGENT_COUNT] = {{217, 119, 87}, {25, 195, 160}};

static const uint32_t LINK_TIMEOUT_MS = 10000;
static const uint32_t DETAIL_TIMEOUT_MS = 10000;
static const uint32_t BATTERY_POLL_MS = 5000;
static const uint32_t DEMO_DELAY_MS = 15000;  // with no Mac talking to it for this long, show the demo
static const uint32_t DEMO_SCENE_MS = 4000;

static M5Canvas canvas(&M5.Display);
static Session sessions[MAX_SESSIONS];
static int sessionCount = 0;
static int usageWeek[AGENT_COUNT] = {-1, -1};
static int usageSession[AGENT_COUNT] = {-1, -1};
static uint32_t lastMessageAt = 0;
static bool everConnected = false;

static int page = 0;          // index into AGENT_IDS
static int detailIndex = -1;  // -1 = summary view, else index within this agent's sessions
static uint32_t detailShownAt = 0;
static bool hadAttention[AGENT_COUNT] = {false, false};

static int batteryLevel = -1;  // 0..100, or -1 if the board cannot report it
static bool batteryCharging = false;

// Demo mode: sample data shown while nothing is connected, so the device
// looks alive out of the box. Real data from the Mac always replaces it.
static bool demoActive = false;
static int demoScene = -1;
static uint32_t unlinkedSince = 0;

static char lineBuf[2048];
static size_t lineLen = 0;
static bool lineOverflow = false;

// ---- Screen layout ----------------------------------------------------------
static const int W = 135, H = 240, CX = 67, MARGIN = 8;

// ---- Colours ----------------------------------------------------------------
// Prefixed with C_ because the M5 graphics library already defines RED, GREEN, etc.
static const Rgb C_AMBER = {255, 176, 0};
static const Rgb C_BLUE = {70, 150, 255};
static const Rgb C_GREEN = {60, 210, 110};
static const Rgb C_IDLE_GREY = {110, 110, 122};
static const Rgb C_TEXT_GREY = {130, 130, 145};
static const Rgb C_LIGHT = {190, 190, 205};
static const Rgb C_TRACK = {38, 38, 44};
static const Rgb C_RED = {235, 70, 60};

static uint16_t color(Rgb c, float k = 1.0f) {
  return M5.Display.color565((uint8_t)(c.r * k), (uint8_t)(c.g * k), (uint8_t)(c.b * k));
}

// 0..1 smooth pulse with the given period.
static float pulse(uint32_t now, uint32_t periodMs) {
  return 0.5f + 0.5f * sinf((float)(now % periodMs) / periodMs * 6.2831853f);
}

static Rgb stateRgb(char state) {
  switch (state) {
    case 'a': return C_AMBER;
    case 'w': return C_BLUE;
    case 'd': return C_GREEN;
    default:  return C_IDLE_GREY;
  }
}

static const char *stateWord(char state) {
  switch (state) {
    case 'a': return "NEEDS YOU";
    case 'w': return "WORKING";
    case 'd': return "DONE";
    default:  return "IDLE";
  }
}

// ---- Session helpers --------------------------------------------------------
static int countFor(char agent) {
  int n = 0;
  for (int i = 0; i < sessionCount; i++) n += sessions[i].agent == agent;
  return n;
}

// The nth session belonging to an agent, or nullptr.
static const Session *sessionFor(char agent, int n) {
  for (int i = 0; i < sessionCount; i++) {
    if (sessions[i].agent == agent && n-- == 0) return &sessions[i];
  }
  return nullptr;
}

static bool needsAttention(char agent) {
  for (int i = 0; i < sessionCount; i++) {
    if (sessions[i].agent == agent && sessions[i].state == 'a') return true;
  }
  return false;
}

// Jump to an agent's page when it starts waiting on you, unless the page
// being shown is waiting too.
static void followAttention() {
  for (int i = 0; i < AGENT_COUNT; i++) {
    bool now = needsAttention(AGENT_IDS[i]);
    if (now && !hadAttention[i] && !needsAttention(AGENT_IDS[page])) {
      page = i;
      detailIndex = -1;
    }
    hadAttention[i] = now;
  }
}

// ---- Serial protocol --------------------------------------------------------
static void handleLine(const char *line) {
  JsonDocument doc;
  if (deserializeJson(doc, line)) return;
  JsonArrayConst list = doc["s"];
  if (list.isNull()) return;

  if (demoActive) {
    demoActive = false;
    page = 0;
    detailIndex = -1;
  }

  int n = 0;
  for (JsonArrayConst item : list) {
    if (n >= MAX_SESSIONS) break;
    const char *agent = item[0] | "c";
    const char *state = item[1] | "i";
    const char *name = item[2] | "";
    sessions[n].agent = agent[0];
    sessions[n].state = state[0];
    strlcpy(sessions[n].name, name, sizeof(sessions[n].name));
    sessions[n].workSeconds = item[3] | 0;
    sessions[n].tokens = item[4] | -1;
    sessions[n].filesChanged = item[5] | 0;
    sessions[n].toolCalls = item[6] | 0;
    n++;
  }
  sessionCount = n;

  for (int i = 0; i < AGENT_COUNT; i++) {
    const char key[2] = {AGENT_IDS[i], 0};
    usageWeek[i] = doc["u"][key][0] | -1;
    usageSession[i] = doc["u"][key][1] | -1;
  }

  lastMessageAt = millis();
  everConnected = true;
  followAttention();
  if (detailIndex >= countFor(AGENT_IDS[page])) detailIndex = -1;
}

static void readSerial() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineLen > 0 && !lineOverflow) {
        lineBuf[lineLen] = 0;
        handleLine(lineBuf);
      }
      lineLen = 0;
      lineOverflow = false;
    } else if (lineLen < sizeof(lineBuf) - 1) {
      lineBuf[lineLen++] = c;
    } else {
      lineOverflow = true;
    }
  }
}

// ---- Buttons and battery ----------------------------------------------------
static void readButtons(uint32_t now) {
  if (M5.BtnB.wasPressed()) {
    page = (page + 1) % AGENT_COUNT;
    detailIndex = -1;
  }
  if (M5.BtnA.wasPressed()) {
    int count = countFor(AGENT_IDS[page]);
    if (count > 0) {
      detailIndex = detailIndex + 1 >= count ? -1 : detailIndex + 1;
      detailShownAt = now;
    }
  }
  if (detailIndex >= 0 && now - detailShownAt > DETAIL_TIMEOUT_MS) detailIndex = -1;
}

static void readBattery(uint32_t now) {
  static uint32_t lastRead = 0;
  if (lastRead != 0 && now - lastRead < BATTERY_POLL_MS) return;
  lastRead = now;
  batteryLevel = M5.Power.getBatteryLevel();
  batteryCharging = M5.Power.isCharging() == m5::Power_Class::is_charging;
}

// ---- Demo mode --------------------------------------------------------------
static void demoSession(int i, char agent, char state, const char *name, int32_t seconds, int32_t tokens,
                        int16_t files, int16_t tools) {
  sessions[i].agent = agent;
  sessions[i].state = state;
  strlcpy(sessions[i].name, name, sizeof(sessions[i].name));
  sessions[i].workSeconds = seconds;
  sessions[i].tokens = tokens;
  sessions[i].filesChanged = files;
  sessions[i].toolCalls = tools;
}

// A short loop that walks through what the display can show.
static void showDemoScene(int scene) {
  usageWeek[0] = 38;
  usageSession[0] = 55;
  usageWeek[1] = 22;
  usageSession[1] = -1;
  bool waiting = scene == 1 || scene == 2;  // one Claude session asks for approval
  demoSession(0, 'c', waiting ? 'a' : 'w', "web-app", 742, 48200, 5, 23);
  demoSession(1, 'c', 'w', "api-server", 215, 12900, 2, 9);
  demoSession(2, 'x', 'd', "mobile-app", 1560, 96400, 11, 47);
  sessionCount = 3;

  page = scene >= 3 ? 1 : 0;                       // scenes 3-4 show the Codex page
  detailIndex = (scene == 2 || scene == 4) ? 0 : -1;  // scenes 2 and 4 open a session
  detailShownAt = millis();
}

static void updateDemo(uint32_t now) {
  bool linked = everConnected && (now - lastMessageAt < LINK_TIMEOUT_MS);
  if (linked) {
    unlinkedSince = 0;
    return;
  }
  if (unlinkedSince == 0) unlinkedSince = now ? now : 1;
  if (now - unlinkedSince < DEMO_DELAY_MS) return;

  int scene = ((now - unlinkedSince - DEMO_DELAY_MS) / DEMO_SCENE_MS) % 5;
  if (!demoActive || scene != demoScene) {
    demoActive = true;
    demoScene = scene;
    showDemoScene(scene);
  }
}

// ---- Drawing ----------------------------------------------------------------
static void drawText(const char *text, int x, int y, const lgfx::IFont *font, uint16_t fg,
                     textdatum_t datum = middle_center, float size = 1.0f) {
  canvas.setFont(font);
  canvas.setTextSize(size);
  canvas.setTextDatum(datum);
  canvas.setTextColor(fg);
  canvas.drawString(text, x, y);
}

// Draws a logo coverage map centred on (cx, cy). The background is always
// black, so scaling the colour by coverage gives smooth edges.
static void drawLogo(const uint8_t *logo, int cx, int cy, Rgb tint) {
  int left = cx - LOGO_SIZE / 2, top = cy - LOGO_SIZE / 2;
  for (int y = 0; y < LOGO_SIZE; y++) {
    for (int x = 0; x < LOGO_SIZE; x++) {
      uint8_t coverage = logo[y * LOGO_SIZE + x];
      if (coverage) canvas.drawPixel(left + x, top + y, color(tint, coverage / 255.0f));
    }
  }
}

// One usage row: a label, the percent left, and a bar that starts full and
// drains as the allowance is used. A negative value means "not known".
static void usageRow(const char *label, int used, int y, int height, uint16_t fg) {
  int left = used < 0 ? -1 : 100 - (used > 100 ? 100 : used);
  char pct[8] = "--";
  if (left >= 0) snprintf(pct, sizeof(pct), "%d%%", left);
  drawText(label, MARGIN, y, &fonts::Font2, color(C_TEXT_GREY), middle_left);
  drawText(pct, W - MARGIN, y, &fonts::Font2, color(C_LIGHT), middle_right);

  int barWidth = W - 2 * MARGIN;
  canvas.fillRoundRect(MARGIN, y + 9, barWidth, height, 3, color(C_TRACK));
  if (left > 0) {
    int filled = barWidth * left / 100;
    if (filled < 4) filled = 4;
    canvas.fillRoundRect(MARGIN, y + 9, filled, height, 3, left <= 10 ? color(C_RED) : fg);
  }
}

static void drawBattery() {
  if (batteryLevel < 0) return;
  int x = W - MARGIN - 22, y = 13;
  uint16_t fg = batteryCharging ? color(C_GREEN) : batteryLevel <= 15 ? color(C_RED) : color(C_LIGHT);
  canvas.drawRect(x, y, 20, 11, fg);
  canvas.fillRect(x + 20, y + 3, 2, 5, fg);
  canvas.fillRect(x + 2, y + 2, 16 * batteryLevel / 100, 7, fg);
}

static void formatDuration(int32_t seconds, char *out, size_t size) {
  if (seconds < 60) snprintf(out, size, "%ds", (int)seconds);
  else if (seconds < 3600) snprintf(out, size, "%dm %02ds", (int)(seconds / 60), (int)(seconds % 60));
  else snprintf(out, size, "%dh %02dm", (int)(seconds / 3600), (int)(seconds % 3600 / 60));
}

static void formatCount(int32_t n, char *out, size_t size) {
  if (n < 1000) snprintf(out, size, "%d", (int)n);
  else if (n < 1000000) snprintf(out, size, "%.1fk", n / 1000.0f);
  else snprintf(out, size, "%.2fM", n / 1000000.0f);
}

static void drawWaiting(uint32_t now) {
  drawBattery();
  drawText("AGENT", CX, 100, &fonts::FreeSansBold9pt7b, color({220, 220, 230}));
  drawText("MONITOR", CX, 118, &fonts::FreeSansBold9pt7b, color({220, 220, 230}));
  drawText(everConnected ? "lost connection" : "waiting for Mac", CX, 146, &fonts::Font2, color(C_TEXT_GREY));
  canvas.fillRoundRect(MARGIN + 20, 164, W - 2 * MARGIN - 40, 4, 2,
                       color({120, 120, 140}, 0.25f + 0.5f * pulse(now, 3000)));
}

// One session: its name, state, and running totals.
static void drawDetail(const Session *s, int mine) {
  char line[40];
  snprintf(line, sizeof(line), "%d / %d", detailIndex + 1, mine);
  drawText(line, CX, 116, &fonts::Font2, color(C_TEXT_GREY));
  drawText(s->name, CX, 136, &fonts::Font2, TFT_WHITE);
  drawText(stateWord(s->state), CX, 158, &fonts::FreeSansBold9pt7b, color(stateRgb(s->state)));

  int y = 181;
  if (s->workSeconds > 0) {
    formatDuration(s->workSeconds, line, sizeof(line));
    drawText(line, CX, y, &fonts::Font2, color(C_LIGHT));
    y += 17;
  }
  if (s->tokens >= 0) {
    char count[16];
    formatCount(s->tokens, count, sizeof(count));
    snprintf(line, sizeof(line), "%s tokens", count);
    drawText(line, CX, y, &fonts::Font2, color(C_LIGHT));
    y += 17;
  }
  if (s->toolCalls > 0) {
    snprintf(line, sizeof(line), "%d %s  %d %s", s->filesChanged, s->filesChanged == 1 ? "file" : "files",
             s->toolCalls, s->toolCalls == 1 ? "tool" : "tools");
    drawText(line, CX, y, &fonts::Font2, color(C_LIGHT));
  }
}

// The agent's most urgent state and how many of its sessions are in it.
static void drawSummary(char agent, int mine, uint32_t now) {
  if (mine == 0) {
    drawText("ALL QUIET", CX, 150, &fonts::FreeSansBold9pt7b, color({150, 150, 165}));
    drawText("no sessions", CX, 172, &fonts::Font2, color({100, 100, 115}));
    return;
  }

  char state = 'i';
  for (const char *p = "awd"; *p; p++) {
    bool found = false;
    for (int i = 0; i < mine; i++) found |= sessionFor(agent, i)->state == *p;
    if (found) {
      state = *p;
      break;
    }
  }
  int matching = 0;
  const Session *first = nullptr;
  for (int i = 0; i < mine; i++) {
    const Session *s = sessionFor(agent, i);
    bool same = state == 'i' ? (s->state != 'a' && s->state != 'w' && s->state != 'd') : s->state == state;
    if (same) {
      if (!first) first = s;
      matching++;
    }
  }

  // A slow, soft glow instead of a flash when something is waiting on you.
  if (state == 'a') {
    uint16_t glow = color(C_AMBER, 0.45f + 0.55f * pulse(now, 4000));
    canvas.drawRoundRect(5, 108, W - 10, 110, 8, glow);
    canvas.drawRoundRect(6, 109, W - 12, 108, 7, glow);
  }

  char number[8];
  snprintf(number, sizeof(number), "%d", matching);
  drawText(number, CX, 140, &fonts::FreeSansBold24pt7b, state == 'a' ? color(C_AMBER) : TFT_WHITE, middle_center, 1.1f);
  drawText(stateWord(state), CX, 180, &fonts::FreeSansBold9pt7b, color(stateRgb(state)));
  if (matching == 1 && first) {
    drawText(first->name, CX, 201, &fonts::Font2, color({170, 170, 185}));
  } else {
    char total[24];
    snprintf(total, sizeof(total), "%d sessions", mine);
    drawText(total, CX, 201, &fonts::Font2, color({170, 170, 185}));
  }
}

static void drawPage(uint32_t now) {
  char agent = AGENT_IDS[page];
  Rgb accent = AGENT_ACCENTS[page];
  int mine = countFor(agent);

  drawLogo(AGENT_LOGOS[page], MARGIN + LOGO_SIZE / 2, 19, AGENT_LOGO_COLORS[page]);
  drawBattery();
  usageRow("WEEK", usageWeek[page], 48, 7, color(accent));
  if (usageSession[page] >= 0) usageRow("5 HR", usageSession[page], 78, 6, color(accent, 0.65f));

  const Session *detail = detailIndex >= 0 ? sessionFor(agent, detailIndex) : nullptr;
  if (detail) drawDetail(detail, mine);
  else drawSummary(agent, mine, now);

  // Page dots; a dot turns amber when that agent is waiting on you.
  for (int i = 0; i < AGENT_COUNT; i++) {
    uint16_t dot = needsAttention(AGENT_IDS[i]) ? color(C_AMBER) : i == page ? TFT_WHITE : color({70, 70, 80});
    canvas.fillCircle(CX - 7 + i * 14, 232, 3, dot);
  }
}

static void render(uint32_t now) {
  canvas.fillScreen(TFT_BLACK);
  bool linked = everConnected && (now - lastMessageAt < LINK_TIMEOUT_MS);

  bool showing = linked || demoActive;
  bool attention = false, active = false;
  if (showing) {
    for (int i = 0; i < sessionCount; i++) {
      if (sessions[i].state == 'a') attention = true;
      if (sessions[i].state != 'i') active = true;
    }
  }
  // Dimmer when nothing is happening, which also stretches the battery.
  M5.Display.setBrightness(attention ? 255 : active ? 150 : 50);

  if (showing) drawPage(now);
  else drawWaiting(now);
  if (demoActive && !linked) drawText("DEMO", 70, 19, &fonts::Font2, color(C_AMBER));
  canvas.pushSprite(0, 0);
}

// ---- Arduino entry points ---------------------------------------------------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Display.setRotation(0);  // upright: 135 wide, 240 tall
  M5.Display.setBrightness(150);
  canvas.setColorDepth(16);
  canvas.createSprite(W, H);
}

void loop() {
  static uint32_t lastFrame = 0;
  uint32_t now = millis();
  M5.update();
  readSerial();
  readButtons(now);
  readBattery(now);
  updateDemo(now);
  if (now - lastFrame >= 50) {
    lastFrame = now;
    render(now);
  }
}
