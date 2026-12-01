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
// The first page is an overview of every agent. Then there is one page per
// agent, whose two bars at the top show how much of that
// agent's weekly and 5-hour allowance is left; both start full and drain.
//   Button A (front): step through the agent's sessions, then back to the summary.
//   Button B (side):  overview, Claude, Codex, then the status page.
//
// With no Mac sending data for 15 seconds it plays a short demo, marked "DEMO".
//
// Data arrives the same way over USB serial or Bluetooth. Bluetooth has to be
// paired once over USB: lines sent over USB carry a pairing code ("k"), which
// the device saves and then advertises as part of its Bluetooth name
// ("AgentMon-<code>") and in its advertisement. The Mac only connects to a
// device advertising its own code, and the device drops any Bluetooth line
// that does not carry the code it was paired with, so it never shows a
// stranger's sessions.
//
// Until it has been paired, the device also shows up on the Mac as a small USB
// drive called AGENTMON holding the installer (see drive/ and tools/make_drive.py).
// Hold button A while plugging in to forget the pairing and bring the drive back.

#include <Arduino.h>
#include <ArduinoJson.h>
#include <M5Unified.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <USB.h>
#include <USBMSC.h>
#include <tusb.h>
#include <freertos/stream_buffer.h>
#include "logos.h"
#include "usb_drive.h"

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
static const char *FIRMWARE_VERSION = "1.4";

static const int AGENT_COUNT = 2;
static const int PAGE_COUNT = AGENT_COUNT + 2;  // the overview, one page per agent, then the status page
static const char AGENT_IDS[AGENT_COUNT] = {'c', 'x'};
static const uint8_t *AGENT_LOGOS[AGENT_COUNT] = {LOGO_CLAUDE, LOGO_CODEX};
static const Rgb AGENT_LOGO_COLORS[AGENT_COUNT] = {{217, 119, 87}, {255, 255, 255}};
static const Rgb AGENT_ACCENTS[AGENT_COUNT] = {{217, 119, 87}, {25, 195, 160}};

static const uint32_t LINK_TIMEOUT_MS = 10000;
static const uint32_t DETAIL_TIMEOUT_MS = 10000;
static const uint32_t BATTERY_POLL_MS = 500;
static const int BATTERY_SAMPLES = 20;  // 10 seconds of readings
static const uint32_t DEMO_DELAY_MS = 15000;  // with no Mac talking to it for this long, show the demo
static const uint32_t DEMO_SCENE_MS = 4000;

// Power saving. The battery is small (250 mAh), so on battery the screen sleeps
// when nothing is changing and the device switches itself off when no Mac is around.
static const uint32_t SCREEN_DIM_MS = 60 * 1000;        // on battery: dim after this long with no change
static const uint32_t SCREEN_SLEEP_MS = 5 * 60 * 1000;  // on battery: screen off after this long with no change
static const uint32_t POWER_OFF_MS = 5 * 60 * 1000;     // never set up, on battery, for this long: switch off
static const int POWER_OFF_LEVEL = 3;                   // set up, on battery: switch off at this battery percent
// Which screen rotation is the right way up when gravity pulls along the
// motion sensor's +Y or +X axis. Found by turning a real device.
static const int ROTATION_Y_POSITIVE = 0;
static const int ROTATION_X_POSITIVE = 1;

static M5Canvas canvas(&M5.Display);
static Session sessions[MAX_SESSIONS];
static int sessionCount = 0;
static int usageWeek[AGENT_COUNT] = {-1, -1};
static int usageSession[AGENT_COUNT] = {-1, -1};
static bool hooksSeen[AGENT_COUNT] = {false, false};  // has the Mac heard from this agent's hooks lately
static uint32_t lastUsbLineAt = 0, lastBleLineAt = 0;  // when data last arrived each way (0 = never)
static uint32_t lastMessageAt = 0;
static bool everConnected = false;

static int page = 0;          // 0 = the overview, 1..AGENT_COUNT = an agent's page, then the status page
static int detailIndex = -1;  // -1 = summary view, else index within this agent's sessions
static uint32_t detailShownAt = 0;
static bool hadAttention[AGENT_COUNT] = {false, false};

// The time the current pass of loop() started. Everything that records "when"
// uses this, not a fresh reading: a stamp taken later in the same pass would be
// ahead of the time the rest of the pass compares against, and the unsigned
// subtraction would wrap round to "ages ago" (the screen then showed "lost
// connection" for a moment every time data arrived).
static uint32_t tick = 0;

static uint32_t chargeSplashUntil = 0;  // show the charging screen until this time
static bool onBattery = false;       // running without USB power
static uint32_t lastActivityAt = 0;  // last button press or change in what the screen shows
static uint32_t shownSignature = 0;  // fingerprint of the sessions on screen, to spot changes
static bool frameWanted = true;      // draw on the next pass instead of waiting for the timer

static int batteryLevel = -1;  // 0..100, or -1 if the board cannot report it
static bool batteryCharging = false;
static int batteryMv = 0;     // battery voltage in millivolts, steadied over the last readings
static int batteryMvLow = 0;  // lowest and highest single reading in that time,
static int batteryMvHigh = 0; // shown on the status page

// Demo mode: sample data shown while nothing is connected, so the device
// looks alive out of the box. Real data from the Mac always replaces it.
static bool demoActive = false;
static int demoScene = -1;
static uint32_t unlinkedSince = 0;

// Each transport assembles its own lines.
struct LineReader {
  char buf[2048];
  size_t len = 0;
  bool overflow = false;
};
static LineReader usbReader, bleReader;

// ---- Bluetooth --------------------------------------------------------------
// Nordic UART Service: the Mac writes the same JSON lines to the RX characteristic.
static const char *BLE_SERVICE_UUID = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
static const char *BLE_RX_UUID = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
static const char *BLE_NAME_PREFIX = "AgentMon-";

// USB: a serial port for data, plus the setup drive while unpaired.
static USBCDC usbSerial;
static USBMSC *setupDrive = nullptr;
static uint8_t *driveData = nullptr;  // the whole drive, held in memory

static Preferences prefs;
static char pairCode[12] = "";               // empty = never paired, so Bluetooth stays off
static StreamBufferHandle_t bleBytes = nullptr;  // bytes handed from the Bluetooth task to loop()
static volatile bool bleConnected = false;
static volatile uint16_t bleConnHandle = 0;

// ---- Screen layout ----------------------------------------------------------
// The screen is 135 x 240 upright and 240 x 135 on its side; these follow the
// way the device is being held (see watchOrientation).
static int W = 135, H = 240, CX = 67;
static bool wide = false;
static const int MARGIN = 8;
// Picks a position for the upright or the sideways layout.
static int place(int upright, int sideways) { return wide ? sideways : upright; }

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
// Which agent's page is showing, or -1 on the overview and the status page.
static int agentIndex() { return page >= 1 && page <= AGENT_COUNT ? page - 1 : -1; }
// That agent's letter, or 0 (which matches no session).
static char currentAgent() { return agentIndex() >= 0 ? AGENT_IDS[agentIndex()] : 0; }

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
// being shown is waiting too. The overview stays put: it shows who is waiting.
static void followAttention() {
  for (int i = 0; i < AGENT_COUNT; i++) {
    bool now = needsAttention(AGENT_IDS[i]);
    if (now && !hadAttention[i] && page != 0 && !needsAttention(currentAgent())) {
      page = i + 1;
      detailIndex = -1;
    }
    hadAttention[i] = now;
  }
}

// ---- Serial protocol --------------------------------------------------------
static void applyPairCode(const char *code);

// ---- Orientation ------------------------------------------------------------
static uint8_t rotation = 0;  // 0 upright, 2 upside down, 1 and 3 on its side
static float accelX = 0, accelY = 0, accelZ = 0;

static void applyRotation(uint8_t r) {
  rotation = r;
  wide = r & 1;
  W = wide ? 240 : 135;
  H = wide ? 135 : 240;
  CX = W / 2;
  M5.Display.setRotation(r);
  canvas.deleteSprite();
  canvas.createSprite(W, H);
  frameWanted = true;
}

// Follows the way the device is held, and wakes the screen when it is moved.
// Lying flat tells us nothing about which edge is up, so the last answer stays.
static void watchOrientation(uint32_t now) {
  static uint32_t lastRead = 0;
  static int candidate = -1, agreed = 0;
  if (now - lastRead < 250) return;
  lastRead = now;
  float x, y, z;
  M5.Imu.update();
  if (!M5.Imu.getAccel(&x, &y, &z)) return;

  // Being picked up or nudged counts as activity.
  bool first = accelX == 0 && accelY == 0 && accelZ == 0;
  float moved = fabsf(x - accelX) + fabsf(y - accelY) + fabsf(z - accelZ);
  if (moved > 0.18f && !first) {
    lastActivityAt = now;
    frameWanted = true;
  }
  accelX = x;
  accelY = y;
  accelZ = z;

  // Only the pull along the screen's two edges matters, so this also works
  // with the device leaning back on a desk. It has to be tilted at least a
  // little (about 17 degrees from flat), and one edge has to clearly win.
  int want = -1;
  float ax = fabsf(x), ay = fabsf(y);
  if (ax * ax + ay * ay > 0.09f) {
    if (ay > ax * 1.8f) want = y > 0 ? ROTATION_Y_POSITIVE : (ROTATION_Y_POSITIVE + 2) % 4;
    else if (ax > ay * 1.8f) want = x > 0 ? ROTATION_X_POSITIVE : (ROTATION_X_POSITIVE + 2) % 4;
  }
  if (want < 0 || want == rotation) {
    candidate = -1;
    return;
  }
  // The same answer three times running (about a second) before turning.
  agreed = want == candidate ? agreed + 1 : 1;
  candidate = want;
  if (agreed >= 3) {
    applyRotation(want);
    lastActivityAt = now;
    candidate = -1;
  }
}

// Power readings once a second over USB, for troubleshooting. Off until the
// Mac asks with {"debug":true}, since nothing normally reads what is sent.
static bool debugPower = false;
static void reportPower(uint32_t now) {
  static uint32_t last = 0;
  if (!debugPower || now - last < 1000) return;
  last = now;
  auto &pm = M5.Power.M5pm1;
  uint8_t pins = 0xFF;
  pm.getGPIOInputBits(&pins);
  usbSerial.printf("pwr t=%lu bat=%d vbus=%d out5=%d cfg=%02x pins=%02x src=%02x acc=%.2f,%.2f,%.2f rot=%d\n",
                   (unsigned long)(now / 1000), (int)pm.getBatteryVoltage(), (int)pm.getVBUSVoltage(),
                   (int)pm.get5VoutVoltage(), pm.readRegister8(0x06), pins, pm.readRegister8(0x04), accelX, accelY,
                   accelZ, rotation);
}

// fromUsb is true for lines that arrived over the cable; only those may pair.
static void handleLine(const char *line, bool fromUsb) {
  JsonDocument doc;
  if (deserializeJson(doc, line)) return;
  JsonArrayConst list = doc["s"];
  if (fromUsb && doc["debug"].is<bool>()) debugPower = doc["debug"];
  if (fromUsb && (doc["unpair"] | false)) {
    // Sent by bin/unpair.mjs to get a device ready to give away.
    prefs.remove("pair");
    delay(100);
    ESP.restart();
  }
  if (list.isNull()) return;
  if (fromUsb) {
    applyPairCode(doc["k"] | "");
  } else if (strcmp(doc["k"] | "", pairCode) != 0) {
    // A Mac this device is not paired with. Ignore it and hang up, so the
    // right Mac can connect.
    NimBLEDevice::getServer()->disconnect(bleConnHandle);
    return;
  }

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

  uint32_t signature = 2166136261u;
  for (int i = 0; i < n; i++) {
    signature = (signature ^ (uint8_t)sessions[i].agent) * 16777619u;
    signature = (signature ^ (uint8_t)sessions[i].state) * 16777619u;
    for (const char *c = sessions[i].name; *c; c++) signature = (signature ^ (uint8_t)*c) * 16777619u;
  }
  if (signature != shownSignature) {
    shownSignature = signature;
    lastActivityAt = tick;
  }
  frameWanted = true;

  for (int i = 0; i < AGENT_COUNT; i++) {
    const char key[2] = {AGENT_IDS[i], 0};
    usageWeek[i] = doc["u"][key][0] | -1;
    usageSession[i] = doc["u"][key][1] | -1;
    hooksSeen[i] = (doc["h"][i] | 0) != 0;
  }
  if (fromUsb) lastUsbLineAt = tick ? tick : 1;
  else lastBleLineAt = tick ? tick : 1;

  lastMessageAt = tick;
  everConnected = true;
  followAttention();
  if (detailIndex >= countFor(currentAgent())) detailIndex = -1;
}

static void feed(LineReader &reader, char c, bool fromUsb) {
  if (c == '\n' || c == '\r') {
    if (reader.len > 0 && !reader.overflow) {
      reader.buf[reader.len] = 0;
      handleLine(reader.buf, fromUsb);
    }
    reader.len = 0;
    reader.overflow = false;
  } else if (reader.len < sizeof(reader.buf) - 1) {
    reader.buf[reader.len++] = c;
  } else {
    reader.overflow = true;
  }
}

static void readSerial() {
  while (usbSerial.available()) feed(usbReader, (char)usbSerial.read(), true);
}

static void readBluetooth() {
  if (!bleBytes) return;
  uint8_t chunk[128];
  size_t n;
  while ((n = xStreamBufferReceive(bleBytes, chunk, sizeof(chunk), 0)) > 0) {
    for (size_t i = 0; i < n; i++) feed(bleReader, (char)chunk[i], false);
  }
}

// ---- Bluetooth setup --------------------------------------------------------
class RxCallbacks : public NimBLECharacteristicCallbacks {
  // Runs on the Bluetooth task, so only queue the bytes here.
  void onWrite(NimBLECharacteristic *characteristic, NimBLEConnInfo &) override {
    NimBLEAttValue value = characteristic->getValue();
    xStreamBufferSend(bleBytes, value.data(), value.size(), 0);
  }
};

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *server, NimBLEConnInfo &info) override {
    bleConnHandle = info.getConnHandle();
    bleConnected = true;
    // Data only arrives every couple of seconds, so ask for a relaxed link
    // (75-150 ms between radio wake-ups) to save power.
    server->updateConnParams(bleConnHandle, 60, 120, 2, 400);
  }
  void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int) override { bleConnected = false; }
};

static void advertise() {
  char name[24];
  snprintf(name, sizeof(name), "%s%s", BLE_NAME_PREFIX, pairCode);
  NimBLEDevice::setDeviceName(name);
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->stop();
  adv->reset();
  adv->enableScanResponse(true);  // the name is too long to share a packet with the service id
  adv->addServiceUUID(BLE_SERVICE_UUID);
  adv->setName(name);
  // The pairing code also goes in the main packet as manufacturer data (id FFFF,
  // then the code's four bytes). This is what the Mac matches on.
  uint8_t pairing[6] = {0xFF, 0xFF, 0, 0, 0, 0};
  for (int i = 0; i < 4; i++) {
    char byteHex[3] = {pairCode[i * 2], pairCode[i * 2 + 1], 0};
    pairing[2 + i] = (uint8_t)strtoul(byteHex, nullptr, 16);
  }
  adv->setManufacturerData(pairing, sizeof(pairing));
  adv->setMinInterval(320);  // announce every 200-400 ms, not the default ~30 ms
  adv->setMaxInterval(640);
  adv->start();
}

static void startBluetooth() {
  if (!pairCode[0] || bleBytes) return;
  bleBytes = xStreamBufferCreate(4096, 1);
  NimBLEDevice::init("AgentMonitor");
  NimBLEDevice::setMTU(247);
  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  server->advertiseOnDisconnect(true);
  NimBLEService *service = server->createService(BLE_SERVICE_UUID);
  NimBLECharacteristic *rx =
      service->createCharacteristic(BLE_RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  rx->setCallbacks(new RxCallbacks());
  service->start();
  advertise();
}

// Saves a pairing code received over USB and (re)starts advertising under it.
static void applyPairCode(const char *code) {
  if (!code[0] || strcmp(code, pairCode) == 0 || strlen(code) >= sizeof(pairCode)) return;
  strlcpy(pairCode, code, sizeof(pairCode));
  prefs.putString("pair", pairCode);
  if (bleBytes) advertise();
  else startBluetooth();
}

// ---- Buttons and battery ----------------------------------------------------
static void readButtons(uint32_t now) {
  if (M5.BtnA.wasPressed() || M5.BtnB.wasPressed()) {
    lastActivityAt = now;
    frameWanted = true;
  }
  if (M5.BtnB.wasPressed()) {
    page = (page + 1) % PAGE_COUNT;
    detailIndex = -1;
  }
  if (M5.BtnA.wasPressed()) {
    int count = countFor(currentAgent());
    if (count > 0) {
      detailIndex = detailIndex + 1 >= count ? -1 : detailIndex + 1;
      detailShownAt = now;
    }
  }
  if (detailIndex >= 0 && now - detailShownAt > DETAIL_TIMEOUT_MS) detailIndex = -1;
}

// The board reports a battery voltage that jumps about from one reading to the
// next, so the level is worked out from the middle of the last 20 readings.
static void readBattery(uint32_t now) {
  static uint32_t lastRead = 0;
  static int16_t samples[BATTERY_SAMPLES];
  static int count = 0, next = 0;
  if (lastRead != 0 && now - lastRead < BATTERY_POLL_MS) return;
  lastRead = now;
  batteryCharging = M5.Power.isCharging() == m5::Power_Class::is_charging;

  int mv = M5.Power.getBatteryVoltage();
  if (mv <= 0) {
    if (count == 0) batteryLevel = -1;
    return;
  }
  samples[next] = mv;
  next = (next + 1) % BATTERY_SAMPLES;
  if (count < BATTERY_SAMPLES) count++;

  int16_t sorted[BATTERY_SAMPLES];
  memcpy(sorted, samples, sizeof(int16_t) * count);
  std::sort(sorted, sorted + count);
  batteryMvLow = sorted[0];
  batteryMvHigh = sorted[count - 1];
  batteryMv = sorted[count / 2];
  // The same scale M5Unified uses: 3.30 V is empty, 4.10 V is full.
  batteryLevel = constrain((batteryMv - 3300) * 100 / 800, 0, 100);
}

// ---- USB setup drive --------------------------------------------------------
static int32_t driveRead(uint32_t lba, uint32_t offset, void *buffer, uint32_t size) {
  memcpy(buffer, driveData + lba * USB_DRIVE_SECTOR_SIZE + offset, size);
  return size;
}

// The Mac writes housekeeping files when it mounts a drive. They are kept in
// memory so the drive behaves normally, and vanish at the next power-up.
static int32_t driveWrite(uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t size) {
  memcpy(driveData + lba * USB_DRIVE_SECTOR_SIZE + offset, buffer, size);
  return size;
}

static bool driveStartStop(uint8_t, bool, bool) { return true; }

static void startSetupDrive() {
  size_t bytes = (size_t)USB_DRIVE_SECTOR_COUNT * USB_DRIVE_SECTOR_SIZE;
  driveData = (uint8_t *)ps_calloc(bytes, 1);
  if (!driveData) return;
  for (int i = 0; i < USB_DRIVE_USED_COUNT; i++) {
    memcpy(driveData + (size_t)USB_DRIVE_USED_SECTORS[i] * USB_DRIVE_SECTOR_SIZE, USB_DRIVE_USED_DATA[i],
           USB_DRIVE_SECTOR_SIZE);
  }
  setupDrive = new USBMSC();
  setupDrive->vendorID("AgentMon");
  setupDrive->productID("Setup");
  setupDrive->productRevision("1.0");
  setupDrive->onRead(driveRead);
  setupDrive->onWrite(driveWrite);
  setupDrive->onStartStop(driveStartStop);
  setupDrive->mediaPresent(true);
  setupDrive->begin(USB_DRIVE_SECTOR_COUNT, USB_DRIVE_SECTOR_SIZE);
}

// ---- USB plug-in detection --------------------------------------------------
// A device that is already running on its battery is not noticed by the Mac
// when the cable goes in: USB only comes up if the cable was there at start-up.
// So watch for USB power arriving, and if the Mac has not picked the device up
// shortly afterwards, re-announce it, and failing that restart (which works).
// The restart happens at most once per plug-in, so a plain charger cannot
// cause a restart loop: after it, power is already present and nothing arrives.
static void watchUsbPower(uint32_t now) {
  static uint32_t lastCheck = 0, pluggedAt = 0;
  static bool known = false, powered = false;
  static int stage = 0;  // 0 idle, 1 waiting, 2 re-announced
  if (now - lastCheck < 500) return;
  lastCheck = now;

  bool present = M5.Power.getVBUSVoltage() > 4000;
  onBattery = !present;
  if (!known) {
    known = true;
    powered = present;
    if (present) chargeSplashUntil = now + 2500;  // started up on USB power
    frameWanted = true;
    return;
  }
  if (present && !powered) {
    pluggedAt = now;
    stage = 1;
    chargeSplashUntil = now + 2500;
    lastActivityAt = tick;  // also wakes a sleeping screen
    frameWanted = true;
  }
  if (!present) stage = 0;
  powered = present;

  if (stage == 0) return;
  if (tud_mounted()) {
    stage = 0;
  } else if (stage == 1 && now - pluggedAt > 1500) {
    tud_disconnect();
    delay(250);
    tud_connect();
    stage = 2;
  } else if (stage == 2 && now - pluggedAt > 5000) {
    ESP.restart();
  }
}

// ---- Demo mode --------------------------------------------------------------
static bool demoHint = false;  // the demo's "how to set me up" screen
static uint32_t demoHoldUntil = 0;  // the demo leaves the page alone until this time
static const uint32_t DEMO_HOLD_MS = 30000;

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
// The sample sessions and usage for a scene, without touching which page shows.
static void loadDemoData(int scene) {
  usageWeek[0] = 38;
  usageSession[0] = 55;
  usageWeek[1] = 22;
  usageSession[1] = -1;
  bool waiting = scene == 2 || scene == 3;  // one Claude session asks for approval
  demoSession(0, 'c', waiting ? 'a' : 'w', "web-app", 742, 48200, 5, 23);
  demoSession(1, 'c', 'w', "api-server", 215, 12900, 2, 9);
  demoSession(2, 'x', 'd', "mobile-app", 1560, 96400, 11, 47);
  sessionCount = 3;
}

static void showDemoScene(int scene) {
  demoHint = scene == 6;
  // The demo keeps the screen awake, except on a set-up device running on its
  // battery, which would otherwise never rest while its Mac is away.
  if (!onBattery || !pairCode[0]) lastActivityAt = tick;
  frameWanted = true;
  loadDemoData(scene);
  page = scene == 0 ? 0 : scene >= 4 ? 2 : 1;      // the overview, then Claude (1-3), then Codex (4-5)
  detailIndex = (scene == 3 || scene == 5) ? 0 : -1;  // scenes 3 and 5 open a session
  detailShownAt = tick;
}

static void updateDemo(uint32_t now) {
  bool linked = everConnected && (now - lastMessageAt < LINK_TIMEOUT_MS);
  if (linked) {
    unlinkedSince = 0;
    return;
  }
  if (unlinkedSince == 0) unlinkedSince = now ? now : 1;
  // A paired device waits a little first, in case its Mac is about to answer.
  // An unpaired one has no Mac to wait for, so it starts the demo at once,
  // opening with the extra scene that says how to set it up.
  uint32_t delayMs = pairCode[0] ? DEMO_DELAY_MS : 0;
  if (now - unlinkedSince < delayMs) return;
  // After a button press the demo stops turning pages for a while, so the
  // buttons work normally on the sample data instead of being overridden
  // every few seconds.
  if (now < demoHoldUntil) {
    if (!demoActive) {
      demoActive = true;
      loadDemoData(demoScene < 0 ? 0 : demoScene);
    }
    demoHint = false;
    return;
  }

  uint32_t step = (now - unlinkedSince - delayMs) / DEMO_SCENE_MS;
  int scene = pairCode[0] ? step % 6 : (step + 6) % 7;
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
static void usageRow(const char *label, int used, int x, int width, int y, int height, uint16_t fg) {
  int left = used < 0 ? -1 : 100 - (used > 100 ? 100 : used);
  char pct[8] = "--";
  if (left >= 0) snprintf(pct, sizeof(pct), "%d%%", left);
  drawText(label, x, y, &fonts::Font2, color(C_TEXT_GREY), middle_left);
  drawText(pct, x + width, y, &fonts::Font2, color(C_LIGHT), middle_right);

  canvas.fillRoundRect(x, y + 9, width, height, 3, color(C_TRACK));
  if (left > 0) {
    int filled = width * left / 100;
    if (filled < 4) filled = 4;
    canvas.fillRoundRect(x, y + 9, filled, height, 3, left <= 10 ? color(C_RED) : fg);
  }
}

// A lightning bolt centred on (cx, cy); `size` is half its height.
static void drawBolt(int cx, int cy, float size, uint16_t fg) {
  canvas.fillTriangle(cx + 0.25f * size, cy - size, cx - 0.6f * size, cy + 0.15f * size, cx + 0.1f * size,
                      cy + 0.15f * size, fg);
  canvas.fillTriangle(cx - 0.25f * size, cy + size, cx + 0.6f * size, cy - 0.15f * size, cx - 0.1f * size,
                      cy - 0.15f * size, fg);
}

static void drawBattery() {
  // A small blue dot shows the Mac is connected over Bluetooth.
  if (bleConnected) canvas.fillCircle(W - MARGIN - 31, 18, 3, color(C_BLUE));
  if (batteryLevel < 0) return;
  int x = W - MARGIN - 22, y = 13;
  bool powered = !onBattery;
  uint16_t fg = powered ? color(C_GREEN) : batteryLevel <= 15 ? color(C_RED) : color(C_LIGHT);
  canvas.drawRect(x, y, 20, 11, fg);
  canvas.fillRect(x + 20, y + 3, 2, 5, fg);
  // On USB power the level is drawn dimmer with a white bolt over it.
  canvas.fillRect(x + 2, y + 2, 16 * batteryLevel / 100, 7, powered ? color(C_GREEN, 0.5f) : fg);
  if (powered) drawBolt(x + 10, y + 5, 5, TFT_WHITE);
}

// Shown for a moment when power is connected, so it is obvious it is charging.
static void drawChargeSplash() {
  int w = 72, h = 38, x = CX - w / 2 - 2, y = place(84, 20);
  uint16_t green = color(C_GREEN);
  canvas.drawRoundRect(x, y, w, h, 5, green);
  canvas.drawRoundRect(x + 1, y + 1, w - 2, h - 2, 4, green);
  canvas.fillRoundRect(x + w, y + 11, 5, 16, 2, green);
  if (batteryLevel > 0) canvas.fillRoundRect(x + 5, y + 5, (w - 10) * batteryLevel / 100, h - 10, 2, color(C_GREEN, 0.5f));
  drawBolt(x + w / 2, y + h / 2, 14, TFT_WHITE);

  bool full = batteryLevel >= 99 && !batteryCharging;
  drawText(full ? "CHARGED" : "CHARGING", CX, place(146, 82), &fonts::FreeSansBold9pt7b, green);
  if (batteryLevel >= 0) {
    char pct[8];
    snprintf(pct, sizeof(pct), "%d%%", batteryLevel);
    drawText(pct, CX, place(170, 106), &fonts::FreeSansBold9pt7b, TFT_WHITE);
  }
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

static void drawSetupHint() {
  drawBattery();
  drawText("SET ME UP", CX, place(64, 34), &fonts::FreeSansBold9pt7b, color(C_AMBER));
  drawText("Plug into a Mac.", CX, place(104, 62), &fonts::Font2, color(C_LIGHT));
  drawText("Open the", CX, place(132, 84), &fonts::Font2, color(C_LIGHT));
  drawText("AGENTMON drive", CX, place(150, 100), &fonts::Font2, TFT_WHITE);
  drawText("and run Install.", CX, place(168, 116), &fonts::Font2, color(C_LIGHT));
}

static void drawWaiting(uint32_t now) {
  drawBattery();
  drawText("AGENT", CX, place(100, 48), &fonts::FreeSansBold9pt7b, color({220, 220, 230}));
  drawText("MONITOR", CX, place(118, 66), &fonts::FreeSansBold9pt7b, color({220, 220, 230}));
  drawText(everConnected ? "lost connection" : "waiting for Mac", CX, place(146, 92), &fonts::Font2, color(C_TEXT_GREY));
  canvas.fillRoundRect(CX - 40, place(164, 110), 80, 4, 2,
                       color({120, 120, 140}, 0.25f + 0.5f * pulse(now, 3000)));
}

// One session: its name, state, and running totals. Upright it fills the lower
// part of the screen; sideways it takes the right half, beside the usage bars.
static void drawDetail(const Session *s, int mine) {
  char line[40];
  int cx = place(CX, 178);
  snprintf(line, sizeof(line), "%d / %d", detailIndex + 1, mine);
  if (wide) drawText(line, MARGIN, 112, &fonts::Font2, color(C_TEXT_GREY), middle_left);
  else drawText(line, cx, 116, &fonts::Font2, color(C_TEXT_GREY));
  drawText(s->name, cx, place(136, 42), &fonts::Font2, TFT_WHITE);
  drawText(stateWord(s->state), cx, place(158, 61), &fonts::FreeSansBold9pt7b, color(stateRgb(s->state)));

  int y = place(181, 82), step = place(17, 16);
  if (s->workSeconds > 0) {
    formatDuration(s->workSeconds, line, sizeof(line));
    drawText(line, cx, y, &fonts::Font2, color(C_LIGHT));
    y += step;
  }
  if (s->tokens >= 0) {
    char count[16];
    formatCount(s->tokens, count, sizeof(count));
    snprintf(line, sizeof(line), "%s tokens", count);
    drawText(line, cx, y, &fonts::Font2, color(C_LIGHT));
    y += step;
  }
  if (s->toolCalls > 0) {
    snprintf(line, sizeof(line), "%d %s  %d %s", s->filesChanged, s->filesChanged == 1 ? "file" : "files",
             s->toolCalls, s->toolCalls == 1 ? "tool" : "tools");
    drawText(line, cx, y, &fonts::Font2, color(C_LIGHT));
  }
}

// The agent's most urgent state and how many of its sessions are in it.
static void drawSummary(char agent, int mine, uint32_t now) {
  int cx = place(CX, 178);
  if (mine == 0) {
    drawText("ALL QUIET", cx, place(150, 68), &fonts::FreeSansBold9pt7b, color({150, 150, 165}));
    drawText("no sessions", cx, place(172, 90), &fonts::Font2, color({100, 100, 115}));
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
    int x = place(5, 122), y = place(108, 32), w = place(W - 10, 112), h = place(110, 88);
    canvas.drawRoundRect(x, y, w, h, 8, glow);
    canvas.drawRoundRect(x + 1, y + 1, w - 2, h - 2, 7, glow);
  }

  char number[8];
  snprintf(number, sizeof(number), "%d", matching);
  drawText(number, cx, place(140, 58), &fonts::FreeSansBold24pt7b, state == 'a' ? color(C_AMBER) : TFT_WHITE, middle_center,
           wide ? 0.9f : 1.1f);
  drawText(stateWord(state), cx, place(180, 90), &fonts::FreeSansBold9pt7b, color(stateRgb(state)));
  if (matching == 1 && first) {
    drawText(first->name, cx, place(201, 108), &fonts::Font2, color({170, 170, 185}));
  } else {
    char total[24];
    snprintf(total, sizeof(total), "%d sessions", mine);
    drawText(total, cx, place(201, 108), &fonts::Font2, color({170, 170, 185}));
  }
}

// Dots along the bottom: the overview, one per agent (amber when it is waiting
// on you), then a smaller one for the status page.
static void drawPageDots() {
  int x = CX - 7 * (PAGE_COUNT - 1);
  for (int i = 0; i < PAGE_COUNT; i++) {
    bool agent = i >= 1 && i <= AGENT_COUNT;
    bool waiting = agent && needsAttention(AGENT_IDS[i - 1]);
    uint16_t dot = waiting ? color(C_AMBER) : i == page ? TFT_WHITE : color({70, 70, 80});
    canvas.fillCircle(x + i * 14, H - place(8, 6), i <= AGENT_COUNT ? 3 : 2, dot);
  }
}

// A slim usage row for the overview: label, a bar that drains, percent left.
// It spans from `x` to `right`.
static void overviewUsage(const char *label, int used, int x, int right, int y, uint16_t fg) {
  int left = used < 0 ? -1 : 100 - (used > 100 ? 100 : used);
  char pct[8] = "--";
  if (left >= 0) snprintf(pct, sizeof(pct), "%d%%", left);
  drawText(label, x, y, &fonts::Font0, color(C_TEXT_GREY), middle_left);
  drawText(pct, right, y, &fonts::Font2, color(C_LIGHT), middle_right);
  int barX = x + 30, barWidth = right - barX - 35;
  canvas.fillRoundRect(barX, y - 3, barWidth, 6, 3, color(C_TRACK));
  if (left > 0) {
    int filled = barWidth * left / 100;
    if (filled < 4) filled = 4;
    canvas.fillRoundRect(barX, y - 3, filled, 6, 3, left <= 10 ? color(C_RED) : fg);
  }
}

// One agent's block on the overview: its logo, how many sessions are working,
// waiting on you and done, and its two usage bars. The block is `width` wide
// with its top-left corner at (x, top).
static void drawOverviewAgent(int i, int x, int top, int width, uint32_t now) {
  static const char STATES[3] = {'w', 'a', 'd'};
  static const char *LABELS[3] = {"WORK", "YOU", "DONE"};
  int counts[3] = {0, 0, 0};
  for (int n = 0; n < sessionCount; n++) {
    if (sessions[n].agent != AGENT_IDS[i]) continue;
    for (int k = 0; k < 3; k++) counts[k] += sessions[n].state == STATES[k];
  }
  // The same slow glow as an agent's own page when one of its sessions is waiting.
  if (counts[1] > 0) {
    canvas.drawRoundRect(x + 2, top - 4, width - 4, 88, 8, color(C_AMBER, 0.45f + 0.55f * pulse(now, 4000)));
  }

  int inset = width >= 130 ? MARGIN : 6;       // a narrower block keeps a smaller margin
  int firstCell = x + inset + LOGO_SIZE + 21;  // the three counts share the space right of the logo
  int cellStep = (x + width - inset - 12 - firstCell) / 2;
  drawLogo(AGENT_LOGOS[i], x + inset + LOGO_SIZE / 2, top + 20, AGENT_LOGO_COLORS[i]);
  for (int k = 0; k < 3; k++) {
    int cx = firstCell + k * cellStep;
    char number[8];
    snprintf(number, sizeof(number), "%d", counts[k]);
    Rgb rgb = counts[k] ? stateRgb(STATES[k]) : Rgb{70, 70, 80};
    drawText(number, cx, top + 14, &fonts::FreeSansBold12pt7b, color(rgb));
    drawText(LABELS[k], cx, top + 32, &fonts::Font0, color(counts[k] ? C_LIGHT : C_IDLE_GREY));
  }
  overviewUsage("WEEK", usageWeek[i], x + inset, x + width - inset, top + 52, color(AGENT_ACCENTS[i]));
  overviewUsage("5 HR", usageSession[i], x + inset, x + width - inset, top + 70, color(AGENT_ACCENTS[i], 0.65f));
}

// The first page: every agent at a glance. Upright the agents are stacked;
// sideways they sit side by side.
static void drawOverview(uint32_t now) {
  drawText("ALL", MARGIN, 19, &fonts::FreeSansBold9pt7b, TFT_WHITE, middle_left);
  drawBattery();
  for (int i = 0; i < AGENT_COUNT; i++) {
    if (wide) drawOverviewAgent(i, i * (W / 2), 40, W / 2, now);
    else drawOverviewAgent(i, 0, 42 + i * 94, W, now);
  }
}

static void statusRow(int y, const char *label, const char *value, uint16_t fg) {
  // Sideways, the ten rows are split into two columns of five.
  int row = (y - 48) / 18;
  int x = MARGIN, right = W - MARGIN;
  if (wide) {
    x = row < 5 ? MARGIN : W / 2 + 6;
    right = row < 5 ? W / 2 - 6 : W - MARGIN;
    y = 42 + (row % 5) * 17;
  }
  drawText(label, x, y, &fonts::Font2, color(C_TEXT_GREY), middle_left);
  drawText(value, right, y, &fonts::Font2, fg, middle_right);
}

// How an agent is doing: its hooks reach the Mac, and its usage is known.
static void agentStatus(int i, const char *label, int y, bool linked) {
  uint16_t grey = color(C_TEXT_GREY);
  if (!linked) return statusRow(y, label, "-", grey);
  bool usage = usageWeek[i] >= 0 || usageSession[i] >= 0;
  if (hooksSeen[i] && usage) statusRow(y, label, "OK", color(C_GREEN));
  else if (hooksSeen[i]) statusRow(y, label, "no usage", color(C_AMBER));
  else if (usage) statusRow(y, label, "no hooks", color(C_AMBER));
  else statusRow(y, label, "not set up", grey);
}

static bool isLinked(uint32_t now);

// The last page: the state of the device and its links, for troubleshooting.
static void drawStatusPage(uint32_t now) {
  uint16_t grey = color(C_TEXT_GREY), green = color(C_GREEN), amber = color(C_AMBER);
  bool linked = isLinked(now);
  bool usbData = lastUsbLineAt && now - lastUsbLineAt < LINK_TIMEOUT_MS;
  bool bleData = lastBleLineAt && now - lastBleLineAt < LINK_TIMEOUT_MS;
  char text[16];

  drawText("STATUS", MARGIN, 19, &fonts::FreeSansBold9pt7b, TFT_WHITE, middle_left);
  drawBattery();

  int y = 48;
  const int step = 18;
  if (batteryLevel >= 0) {
    snprintf(text, sizeof(text), wide ? "%d%% %d.%02dV" : "%d%%  %d.%02dV", batteryLevel, batteryMv / 1000,
             batteryMv % 1000 / 10);
    statusRow(y, wide ? "Batt" : "Battery", text, batteryLevel <= 15 ? color(C_RED) : TFT_WHITE);
  } else {
    statusRow(y, "Battery", "-", grey);
  }
  statusRow(y += step, "Power", onBattery ? "battery" : batteryCharging ? "charging" : "USB", onBattery ? TFT_WHITE : green);
  statusRow(y += step, "Mac", linked ? "connected" : "no data", linked ? green : amber);
  statusRow(y += step, "USB", usbData ? "data" : onBattery ? "-" : "power only", usbData ? green : grey);
  statusRow(y += step, wide ? "BT" : "Bluetooth", bleData ? "data" : bleConnected ? "linked" : pairCode[0] ? "waiting" : "off",
            bleData || bleConnected ? color(C_BLUE) : grey);
  statusRow(y += step, "Paired", pairCode[0] ? pairCode : "no", pairCode[0] ? TFT_WHITE : amber);
  agentStatus(0, "Claude", y += step, linked);
  agentStatus(1, "Codex", y += step, linked);
  snprintf(text, sizeof(text), "%d-%d", batteryMvLow, batteryMvHigh);
  statusRow(y += step, wide ? "mV" : "Batt mV", text, grey);
  statusRow(y += step, "Firmware", FIRMWARE_VERSION, grey);
}

static void drawPage(uint32_t now) {
  int i = agentIndex();
  if (i < 0) {
    if (page == 0) drawOverview(now);
    else drawStatusPage(now);
    drawPageDots();
    return;
  }
  char agent = AGENT_IDS[i];
  Rgb accent = AGENT_ACCENTS[i];
  int mine = countFor(agent);

  drawLogo(AGENT_LOGOS[i], MARGIN + LOGO_SIZE / 2, 19, AGENT_LOGO_COLORS[i]);
  drawBattery();
  // Sideways the bars take the left half and the sessions the right half.
  int barWidth = place(W - 2 * MARGIN, 100);
  usageRow("WEEK", usageWeek[i], MARGIN, barWidth, 48, 7, color(accent));
  if (usageSession[i] >= 0) usageRow("5 HR", usageSession[i], MARGIN, barWidth, 78, 6, color(accent, 0.65f));

  const Session *detail = detailIndex >= 0 ? sessionFor(agent, detailIndex) : nullptr;
  if (detail) drawDetail(detail, mine);
  else drawSummary(agent, mine, now);
  drawPageDots();
}

static bool isLinked(uint32_t now) { return everConnected && (now - lastMessageAt < LINK_TIMEOUT_MS); }

static bool anyAttention() {
  for (int i = 0; i < sessionCount; i++) {
    if (sessions[i].state == 'a') return true;
  }
  return false;
}

// Draws one frame. Returns false if the screen is asleep and nothing was drawn.
static bool render(uint32_t now) {
  bool linked = isLinked(now);
  bool showing = linked || demoActive;
  bool attention = showing && anyAttention();
  bool active = false;
  if (showing) {
    for (int i = 0; i < sessionCount; i++) active |= sessions[i].state != 'i';
  }

  // On battery the screen dims, then sleeps, once nothing has changed for a
  // while. A session that needs you keeps it awake; a change on screen, a
  // button press or moving the device wakes it.
  uint32_t quiet = now - lastActivityAt;
  if (onBattery && !attention && quiet > SCREEN_SLEEP_MS) {
    M5.Display.setBrightness(0);
    return false;
  }
  // Dimmer when nothing is happening, and dimmer again on battery.
  if (onBattery) M5.Display.setBrightness(attention ? 200 : quiet > SCREEN_DIM_MS ? 12 : active ? 70 : 30);
  else M5.Display.setBrightness(attention ? 255 : active ? 150 : 50);

  canvas.fillScreen(TFT_BLACK);
  if (now < chargeSplashUntil && !attention) {
    drawChargeSplash();
    canvas.pushSprite(0, 0);
    return true;
  }
  bool hint = demoActive && !linked && demoHint;
  bool status = page > AGENT_COUNT;  // works with no Mac too
  if (hint) drawSetupHint();
  else if (showing || status) drawPage(now);
  else drawWaiting(now);
  // The status page shows the real device, so it is not labelled as demo data.
  if (demoActive && !linked && !hint && page <= AGENT_COUNT) drawText("DEMO", place(70, 120), 19, &fonts::Font2, color(C_AMBER));
  canvas.pushSprite(0, 0);
  return true;
}

// A device that has been set up stays on, screen asleep and listening for its
// Mac, until the battery is nearly empty: switching off would mean pressing the
// power button and waiting to reconnect. One that was never set up switches
// off after a while on battery, so it does not run flat in its box. The power
// button turns it back on.
static void powerOffIfAbandoned(uint32_t now) {
  static uint32_t aloneSince = 0;
  if (pairCode[0]) {
    if (!onBattery || batteryLevel < 0 || batteryLevel > POWER_OFF_LEVEL) return;
    M5.Display.setBrightness(0);
    M5.Power.powerOff();
    M5.Power.deepSleep();
    return;
  }
  if (!onBattery || isLinked(now)) {
    aloneSince = 0;
    return;
  }
  if (aloneSince == 0) aloneSince = now ? now : 1;
  uint32_t quietSince = aloneSince > lastActivityAt || demoActive ? aloneSince : lastActivityAt;
  if (now - quietSince < POWER_OFF_MS) return;
  M5.Display.setBrightness(0);
  M5.Power.powerOff();
  M5.Power.deepSleep();  // only reached if the board could not switch itself off
}

// ---- Arduino entry points ---------------------------------------------------
void setup() {
  auto cfg = M5.config();
  cfg.serial_baudrate = 0;  // data uses the USB serial port below, not the UART
  // Parts of the board this firmware does not use. The motion sensor stays on:
  // it tells which way up the device is held.
  cfg.internal_mic = false;
  cfg.internal_spk = false;
  cfg.internal_rtc = false;
  M5.begin(cfg);
  M5.Power.setBatteryCharge(true);  // on by default, but make sure of it
  // M5Unified switches on the 5 V supply for add-ons by default. Nothing is
  // attached here, and while it is on the battery will not charge.
  M5.Power.setExtOutput(false);
  setCpuFrequencyMhz(80);  // plenty for this job, and the lowest speed Bluetooth allows
  M5.Display.setBrightness(150);
  canvas.setColorDepth(16);
  applyRotation(0);  // upright until the motion sensor says otherwise

  prefs.begin("agentmon", false);
  prefs.getString("pair", pairCode, sizeof(pairCode));

  // Holding button A while plugging in forgets the pairing.
  M5.update();
  if (M5.BtnA.isPressed() && pairCode[0]) {
    prefs.remove("pair");
    pairCode[0] = 0;
  }

  // The setup drive has to be registered before USB starts, so whether it is
  // shown is decided here, once per power-up.
  if (!pairCode[0]) startSetupDrive();
  usbSerial.begin();
  USB.productName("Agent Monitor");
  USB.manufacturerName("Agent Monitor");
  USB.begin();

  startBluetooth();
}

void loop() {
  static uint32_t lastFrame = 0;
  uint32_t now = millis();
  tick = now;
  M5.update();
  readSerial();
  reportPower(now);
  readBluetooth();
  readButtons(now);
  if ((M5.BtnA.wasPressed() || M5.BtnB.wasPressed()) && !isLinked(now)) demoHoldUntil = now + DEMO_HOLD_MS;
  readBattery(now);
  watchUsbPower(now);
  watchOrientation(now);
  updateDemo(now);
  powerOffIfAbandoned(now);

  // Redraw quickly only while something is animating (the "needs you" glow or
  // the waiting screen); otherwise twice a second, or at once when data changes.
  bool animating = !(isLinked(now) || demoActive) || anyAttention();
  if (frameWanted || now - lastFrame >= (animating ? 100u : 500u)) {
    lastFrame = now;
    frameWanted = false;
    render(now);
  }
  delay(10);  // lets the processor idle between passes instead of spinning
}
