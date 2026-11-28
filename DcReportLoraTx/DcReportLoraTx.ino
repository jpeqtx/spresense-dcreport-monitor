/*
 * DcReportLoraTx
 * XIAO ESP32S3 + Wio-SX1262 (B2B) Meshtastic-compatible LoRa
 * transmitter for QZSS DC Report texts. Version 2.1 (2026-11-29).
 * v2.1: (1) OTA firmware update over Wi-Fi (ArduinoOTA).
 * Active only when WIFI_SSID below is filled in (the same
 * gate as the MQTT uplink): the board then appears in the
 * Arduino IDE as the network port "dcr-loratx", and future
 * updates no longer need a USB trip to the window. Set
 * OTA_PASSWORD for a password. While an OTA transfer runs,
 * LoRa transmission pauses; the 16 KB UART buffer holds
 * the mirrored text meanwhile. (2) Blank lines are dropped
 * while a report block is captured, so no LoRa airtime is
 * spent on empty lines (the Spresense console keeps its
 * readable layout; only the transmitted text is compacted).
 * v2.0: three additions from a survey of commercial DC
 * Report receivers. (1) Priority queue: DCX alerts and
 * MT43 Rc=1 go first, Rc=2 next, everything else in
 * arrival order (commercial receivers and the firmware's
 * own router both send higher priorities first). (2) Alarm
 * output on XIAO D1 (GPIO2): driven HIGH for 10 s when a
 * new non-training alert is queued (DCX, or MT43 Rc 1/2),
 * for a buzzer or relay; "alarmtest" on the USB monitor
 * drives it for 3 s. Training traffic (Rc=7) never rings.
 * Note: in Spresense "full" mode an empty DCX also forms a
 * block and would ring; in the normal modes empty DCX
 * messages never reach this sketch. (3) Direct MQTT
 * uplink: with a Wi-Fi SSID configured below, the ESP also
 * publishes each part (after its first LoRa transmission)
 * to the Meshtastic broker as a ServiceEnvelope on
 * msh/JP/2/e/DCR/!<node>, like a gateway node - a second,
 * independent path that does not depend on another node's
 * uplink settings. Dormant while WIFI_SSID is empty; the
 * LoRa path is unchanged and stays primary.
 * v1.9: drop-proofing for life-safety traffic. MAX_PARTS is
 * 34 and the split budget reserves the full "(i/n) " prefix
 * width, so a whole 4096-byte captured block always fits
 * (the 6-part cap silently cut the tail of long blocks, and
 * a two-digit part count would have overflowed the old
 * 6-byte prefix reserve). The job
 * queue is 10, and when it is full a pending repeat round is
 * cancelled to make room for a new block instead of dropping
 * the new block (a new report outranks a repeat). The UART
 * RX buffer is 16 KB and the inter-part delays drain the
 * UART, so mirrored text is not lost while a long transmit
 * round is running. Any remaining truncation or drop is
 * logged on the USB monitor.
 * v1.8: the Data protobuf now carries field 9 (bitfield) with
 * the OK_TO_MQTT bit set. Without it, a gateway node displays
 * our packets but will not forward them to a public MQTT
 * server (the firmware drops other nodes' packets that lack
 * the bitfield: "DontMqttMeBro"). Genuine firmware always
 * sets this bit. The bitfield costs 2 bytes, so the text
 * limit drops from 233 to 231 bytes (MAX_TEXT).
 * v1.7: channel name changed from "JPMurmur" to "DCR"
 * (channel hash 0x38 -> 0x57). Frequency and key unchanged:
 * the frequency follows the primary channel name, not this
 * secondary channel, and AQ== still expands to defaultpsk.
 * v1.6: link check (USB command 'link'). The ESP watches the
 * mirrored stream: any received byte is a sign of life, the
 * Spresense boot banner and the periodic status block are
 * counted, and the link is reported ESTABLISHED while data
 * has arrived within LINK_TIMEOUT_MS. The D0 LED blinks
 * slowly while the link is not established. Note: the
 * Spresense does not read its Serial2, so only the
 * Spresense -> ESP direction can be checked from the ESP.
 * v1.4: all-forward test mode (USB command 'all on').
 * v1.3: activity LED on XIAO D0 (see PIN_LED below): lit
 * only while data is arriving from the Spresense.
 * v1.1: the AES-128-CTR cipher is embedded in this file,
 * because the ESP32 Arduino core 4.0.0 does not expose
 * the mbedTLS headers to sketches.
 * v1.2: runJobRound takes an index instead of a Job reference
 * (the Arduino prototype generator cannot handle the struct
 * type in a signature). Requires RadioLib 7.x: RadioLib 8.0
 * replaced the SX1262 begin() parameter list with a config
 * struct, so this sketch does not compile against 8.0.
 *
 * Receives the Serial2 mirror stream of DcReportMonitorAllUart
 * (Spresense) on Serial1 (RX = D7 / GPIO44, TX = D6 / GPIO43,
 * 115200 bps, through a level shifter), extracts each printed
 * report block, and transmits it as Meshtastic text messages:
 *   LongFast preset, 923.375 MHz (JP region, primary channel
 *   name "LongFast"), channel "DCR", PSK AQ== (which is
 *   the Meshtastic defaultpsk), channel hash 0x57,
 *   AES-128-CTR, broadcast, hop limit 3.
 * The wire format was verified against the meshtastic/firmware
 * sources; see meshtastic-wire-spec.md in the project folder.
 *
 * Wio-SX1262 B2B pin map (Seeed schematic; Meshtastic and
 * MeshCore board definitions agree):
 *   SPI SCK = GPIO7, MISO = GPIO8, MOSI = GPIO9,
 *   NSS = GPIO41, RESET = GPIO42, DIO1 = GPIO39, BUSY = GPIO40,
 *   antenna switch = GPIO38 (HIGH = RX, LOW = TX),
 *   TCXO 1.8 V on DIO3, DIO2 used as RF switch.
 *
 * Requires RadioLib 7.x (tested against 7.8.1; NOT 8.0).
 * The USB monitor (Serial) shows log lines. Type "test" on the
 * USB monitor to transmit a test message.
 */

#include <RadioLib.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ArduinoOTA.h>
#include "esp_random.h"

/* ---------------- pins ---------------- */
#define PIN_NSS   41
#define PIN_DIO1  39
#define PIN_RST   42
#define PIN_BUSY  40
#define PIN_SCK   7
#define PIN_MISO  8
#define PIN_MOSI  9
#define PIN_ANT_SW 38

#define UART_RX_PIN 44 /* D7 */
#define UART_TX_PIN 43 /* D6 */

/* Activity LED: plus (anode) on XIAO D0, minus to GND, with a
 * series resistor (4.7k ohm gives roughly the brightness the
 * LED had on the RX line). Solid while data arrives from the
 * Spresense (off 150 ms after the last byte), slow blink
 * while the link is not established (v1.6), off while the
 * link is established and idle. The LED cannot stay on D7:
 * the UART line idles HIGH, so an LED on the line itself is
 * lit exactly while nothing is being sent. */
#define PIN_LED 1 /* XIAO D0 = GPIO1 */
#define LED_HOLD_MS 150

/* Alarm output (v2.0): XIAO D1 = GPIO2. HIGH while the
 * alarm is on. Drive a buzzer or a relay module (active
 * HIGH input) from this pin; nothing needs to be connected
 * for the rest of the sketch to work. */
#define PIN_ALARM 2 /* XIAO D1 = GPIO2 */
#define ALARM_ON_MS 10000

/* ---------------- Meshtastic wire constants ---------------- */
#define LORA_FREQ_MHZ   923.375f /* JP LongFast, slot 12 */
#define LORA_BW_KHZ     250.0f
#define LORA_SF         11
#define LORA_CR         5        /* 4/5 */
#define LORA_SYNC_WORD  0x2B
#define LORA_POWER_DBM  13       /* JP region limit */
#define LORA_PREAMBLE   16
#define LORA_TCXO_V     1.8f

#define CH_HASH         0x57     /* DCR / AQ== */
#define PORTNUM_TEXT    1        /* TEXT_MESSAGE_APP */
#define MAX_PAYLOAD     233      /* Meshtastic DATA_PAYLOAD_LEN */
#define BITFIELD_LEN    2        /* Data field 9: tag 0x48 + value */
#define MAX_TEXT        (MAX_PAYLOAD - BITFIELD_LEN) /* 231 */

/* ---------------- direct MQTT uplink (v2.0) ----------------
 * Dormant until WIFI_SSID is filled in. The broker defaults
 * are the Meshtastic public broker and its published
 * community credentials (the same ones the phone app uses).
 * The shipped default is plain MQTT on port 1883: the
 * DC Report content is public information broadcast by
 * satellite, and the packet payload is additionally the
 * channel-encrypted form. Set MQTT_USE_TLS to 1 and
 * MQTT_PORT to 8883 for TLS (used without CA verification,
 * setInsecure, like most small gateways). */
#define WIFI_SSID ""
#define WIFI_PASS ""
/* v2.1 OTA: network-port name in the IDE, and an optional
 * update password (empty = no password; set one if the LAN
 * is not fully trusted). */
#define OTA_HOSTNAME "dcr-loratx"
#define OTA_PASSWORD ""
#define MQTT_HOST "mqtt.meshtastic.org"
#define MQTT_USE_TLS 0
#define MQTT_PORT 1883
#define MQTT_USER "meshdev"
#define MQTT_PASS "large4cats"

/* defaultpsk: the expanded form of the 1-byte PSK "AQ==" */
static const uint8_t kKey[16] = {
  0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
  0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01
};

/* ---------------- behaviour constants ---------------- */
#define TX_ROUNDS       2        /* 1 send + 1 repeat, same IDs */
#define REPEAT_DELAY_MS 20000
#define MAX_PARTS       34       /* worst-case chunks still cover 4096 B */
#define PART_PREFIX_RESERVE 8    /* "(34/34) " - full two-digit width */
#define JOB_COUNT       10
#define BLOCK_IDLE_MS   1500     /* gap that ends a report block */
/* Link check: DcReportMonitorAllUart prints a status block
 * every "satellites period" seconds (600 s in recommended
 * mode) even with no satellites in view, so in that mode
 * some mirrored data must arrive at least that often.
 * 660 s = 600 s period + 60 s margin. */
#define LINK_TIMEOUT_MS 660000

SX1262 radio = new Module(PIN_NSS, PIN_DIO1, PIN_RST, PIN_BUSY);
static uint32_t s_nodeNum = 0;

/* ---- AES-128 (encryption only) + CTR, self-contained ----
 * The ESP32 Arduino core 4.0.0 does not expose the mbedTLS
 * headers to sketches, so the cipher is embedded here.
 * The S-box is computed at first use (GF(2^8) inverse plus
 * the affine transform), so there is no table to mistype.
 * Verified against the FIPS-197 test vector and against
 * OpenSSL for the CTR construction used below. */
static uint8_t s_sbox[256];
static uint8_t s_roundKeys[176];
static bool s_aesReady = false;

static uint8_t gfMul(uint8_t a, uint8_t b)
{
  uint8_t p = 0;
  while (b) {
    if (b & 1) p ^= a;
    a = (uint8_t)((a << 1) ^ ((a & 0x80) ? 0x1B : 0x00));
    b >>= 1;
  }
  return p;
}

static void aesInit(const uint8_t *key)
{
  for (int i = 0; i < 256; i++) {
    uint8_t inv = 0;
    if (i != 0) {
      for (int j = 1; j < 256; j++) {
        if (gfMul((uint8_t)i, (uint8_t)j) == 1) { inv = (uint8_t)j; break; }
      }
    }
    uint8_t x = inv;
    uint8_t s = x;
    for (int r = 0; r < 4; r++) {
      x = (uint8_t)((x << 1) | (x >> 7));
      s ^= x;
    }
    s_sbox[i] = (uint8_t)(s ^ 0x63);
  }
  memcpy(s_roundKeys, key, 16);
  static const uint8_t rcon[10] = {
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36
  };
  for (int i = 4; i < 44; i++) {
    uint8_t t[4];
    memcpy(t, s_roundKeys + (i - 1) * 4, 4);
    if (i % 4 == 0) {
      uint8_t first = t[0];
      t[0] = (uint8_t)(s_sbox[t[1]] ^ rcon[i / 4 - 1]);
      t[1] = s_sbox[t[2]];
      t[2] = s_sbox[t[3]];
      t[3] = s_sbox[first];
    }
    for (int j = 0; j < 4; j++) {
      s_roundKeys[i * 4 + j] = (uint8_t)(s_roundKeys[(i - 4) * 4 + j] ^ t[j]);
    }
  }
  s_aesReady = true;
}

static void aesEncryptBlock(const uint8_t in[16], uint8_t out[16])
{
  uint8_t s[16];
  memcpy(s, in, 16);
  for (int i = 0; i < 16; i++) s[i] ^= s_roundKeys[i];
  for (int round = 1; round <= 10; round++) {
    for (int i = 0; i < 16; i++) s[i] = s_sbox[s[i]];
    uint8_t t;
    t = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
    t = s[2]; s[2] = s[10]; s[10] = t;
    t = s[6]; s[6] = s[14]; s[14] = t;
    t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
    if (round < 10) {
      for (int c = 0; c < 4; c++) {
        uint8_t *col = s + c * 4;
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = (uint8_t)(gfMul(a0, 2) ^ gfMul(a1, 3) ^ a2 ^ a3);
        col[1] = (uint8_t)(a0 ^ gfMul(a1, 2) ^ gfMul(a2, 3) ^ a3);
        col[2] = (uint8_t)(a0 ^ a1 ^ gfMul(a2, 2) ^ gfMul(a3, 3));
        col[3] = (uint8_t)(gfMul(a0, 3) ^ a1 ^ a2 ^ gfMul(a3, 2));
      }
    }
    for (int i = 0; i < 16; i++) s[i] ^= s_roundKeys[round * 16 + i];
  }
  memcpy(out, s, 16);
}

/* AES-128-CTR with Meshtastic's counter rule: the counter is
 * the last 4 bytes of the nonce block (big-endian), starting
 * from the value in the nonce (zero for our packets). */
static void aes128CtrCrypt(const uint8_t *in, uint8_t *out, size_t len,
                           const uint8_t nonce[16], const uint8_t *key)
{
  if (!s_aesReady) aesInit(key);
  uint8_t counter[16];
  memcpy(counter, nonce, 16);
  uint8_t ks[16];
  size_t pos = 0;
  while (pos < len) {
    aesEncryptBlock(counter, ks);
    size_t n = len - pos;
    if (n > 16) n = 16;
    for (size_t i = 0; i < n; i++) out[pos + i] = (uint8_t)(in[pos + i] ^ ks[i]);
    pos += n;
    for (int i = 15; i >= 12; i--) {
      if (++counter[i] != 0) break;
    }
  }
}

/* ---------------- packet building ---------------- */

/* Build one Meshtastic packet (16-byte header + encrypted Data
 * protobuf) carrying a text payload. Returns the total length,
 * or 0 if the payload is too long. */
static size_t buildPacket(const uint8_t *text, size_t textLen,
                          uint32_t packetId, uint8_t *out, size_t outCap)
{
  if (textLen > MAX_TEXT) return 0;

  /* Data protobuf: field 1 varint = portnum, field 2 bytes,
   * field 9 varint = bitfield with OK_TO_MQTT (v1.8).
   * The prefix is 5 bytes when textLen >= 128 (two-byte varint
   * length), 4 bytes below that; with the 2-byte bitfield the
   * worst case is 5 + 231 + 2 = 238 = 5 + MAX_PAYLOAD. */
  uint8_t plain[5 + MAX_PAYLOAD];
  size_t p = 0;
  plain[p++] = 0x08;
  plain[p++] = PORTNUM_TEXT;
  plain[p++] = 0x12;
  if (textLen < 128) {
    plain[p++] = (uint8_t)textLen;
  } else {
    plain[p++] = (uint8_t)((textLen & 0x7F) | 0x80);
    plain[p++] = (uint8_t)(textLen >> 7);
  }
  memcpy(plain + p, text, textLen);
  p += textLen;
  plain[p++] = 0x48;    /* field 9, varint */
  plain[p++] = 0x01;    /* bitfield: OK_TO_MQTT */

  if (16 + p > outCap) return 0;

  /* Header (little endian), plaintext */
  size_t o = 0;
  out[o++] = 0xFF; out[o++] = 0xFF; out[o++] = 0xFF; out[o++] = 0xFF; /* to: broadcast */
  out[o++] = (uint8_t)(s_nodeNum & 0xFF);
  out[o++] = (uint8_t)((s_nodeNum >> 8) & 0xFF);
  out[o++] = (uint8_t)((s_nodeNum >> 16) & 0xFF);
  out[o++] = (uint8_t)((s_nodeNum >> 24) & 0xFF);
  out[o++] = (uint8_t)(packetId & 0xFF);
  out[o++] = (uint8_t)((packetId >> 8) & 0xFF);
  out[o++] = (uint8_t)((packetId >> 16) & 0xFF);
  out[o++] = (uint8_t)((packetId >> 24) & 0xFF);
  out[o++] = 0x63;      /* flags: hop_limit 3, hop_start 3 */
  out[o++] = CH_HASH;
  out[o++] = 0;         /* next_hop */
  out[o++] = 0;         /* relay_node */

  /* AES-128-CTR. Nonce: packetId (uint64 LE) || from (LE) || 0. */
  uint8_t nonce[16] = {0};
  memcpy(nonce, &packetId, 4);
  memcpy(nonce + 8, &s_nodeNum, 4);
  aes128CtrCrypt(plain, out + o, p, nonce, kKey);
  o += p;
  return o;
}

/* The last packet built by sendPart, kept so the MQTT
 * uplink (v2.0) can wrap the identical bytes in a
 * ServiceEnvelope after a successful first transmission. */
static uint8_t s_lastPkt[16 + 5 + MAX_PAYLOAD];
static size_t s_lastPktLen = 0;

/* Transmit one text part with carrier sense and random backoff.
 * The antenna switch (GPIO38) is HIGH for RX (CAD) and LOW
 * during TX, as on the Wio-SX1262 board. */
static bool sendPart(const uint8_t *text, size_t len, uint32_t packetId)
{
  uint8_t pkt[16 + 5 + MAX_PAYLOAD];
  size_t pktLen = buildPacket(text, len, packetId, pkt, sizeof(pkt));
  if (pktLen == 0) {
    Serial.println("[lora] buildPacket failed");
    return false;
  }
  memcpy(s_lastPkt, pkt, pktLen);
  s_lastPktLen = pktLen;

  digitalWrite(PIN_ANT_SW, HIGH);
  int tries;
  for (tries = 0; tries < 6; tries++) {
    if (radio.scanChannel() == RADIOLIB_CHANNEL_FREE) break;
    delay(400 + (esp_random() % 1200));
  }

  digitalWrite(PIN_ANT_SW, LOW);
  int state = radio.transmit(pkt, pktLen);
  digitalWrite(PIN_ANT_SW, HIGH);

  if (state == RADIOLIB_ERR_NONE) {
    Serial.printf("[lora] TX ok id=%08lx len=%u (cad tries %d)\n",
                  (unsigned long)packetId, (unsigned)pktLen, tries + 1);
    return true;
  }
  Serial.printf("[lora] TX failed, radio state = %d\n", state);
  return false;
}

/* ---------------- text splitting ----------------
 * A block is sent as one message when it fits in MAX_TEXT.
 * Otherwise it is split into parts of at most 223 bytes, each
 * prefixed with "(i/n) ". Splits prefer line breaks and never
 * cut a UTF-8 sequence. */

/* End offset (exclusive) of the chunk starting at `start`. */
static size_t chunkEnd(const char *text, size_t len, size_t start, size_t budget)
{
  if (start + budget >= len) return len;
  size_t end = start + budget;
  /* do not split a UTF-8 sequence */
  while (end > start && (text[end] & 0xC0) == 0x80) end--;
  /* prefer the last line break beyond 60% of the budget */
  size_t nl = 0;
  for (size_t i = end; i > start + budget * 6 / 10; i--) {
    if (text[i - 1] == '\n') { nl = i; break; }
  }
  if (nl > start) end = nl;
  return end;
}

static uint8_t countParts(const char *text, size_t len, size_t budget)
{
  uint8_t n = 0;
  size_t pos = 0;
  while (pos < len && n < 255) {
    pos = chunkEnd(text, len, pos, budget);
    n++;
  }
  return n;
}

/* ---------------- transmit jobs ---------------- */

/* All-forward test mode (USB command "all on"): forward
 * every captured block, including MT=63 null frames, with
 * no dedupe and a single send per block. Default off. */
static bool s_allMode = false;

struct Job {
  bool active;
  char text[4096];
  uint8_t parts;
  bool prefixed;
  uint32_t ids[MAX_PARTS];
  uint8_t roundsDone;
  uint8_t rounds;
  uint32_t dueAt;
  uint8_t prio;   /* v2.0: 2 = DCX / Rc1, 1 = Rc2, 0 = other */
};
static Job s_jobs[JOB_COUNT];
static int s_runningJob = -1;   /* job index inside runJobRound, else -1 */

static bool enqueueJob(const char *text, size_t len, uint8_t prio)
{
  int slot = -1;
  for (int j = 0; j < JOB_COUNT; j++) {
    if (!s_jobs[j].active) { slot = j; break; }
  }
  if (slot < 0) {
    /* Queue full. A job that has already been transmitted
     * once and is only waiting for its repeat round is less
     * valuable than a new, never-sent report: cancel the
     * lowest-priority such job and take its slot. The
     * running job is never a candidate. Only when every job
     * is still unsent is the new block dropped. */
    for (int j = 0; j < JOB_COUNT; j++) {
      if (j == s_runningJob) continue;
      if (s_jobs[j].active && s_jobs[j].roundsDone >= 1 &&
          (slot < 0 || s_jobs[j].prio < s_jobs[slot].prio)) { slot = j; }
    }
    if (slot >= 0) {
      Serial.println("[job] queue full: cancelled a pending repeat to make room for a new block");
    }
  }
  if (slot < 0) {
    Serial.println("[job] queue full, block dropped");
    return false;
  }
  {
    Job &job = s_jobs[slot];
    if (len >= sizeof(job.text)) len = sizeof(job.text) - 1;
    memcpy(job.text, text, len);
    job.text[len] = '\0';

    bool single = (len <= MAX_TEXT);
    size_t budget = single ? MAX_TEXT : (MAX_TEXT - PART_PREFIX_RESERVE);
    job.parts = countParts(job.text, len, budget);
    if (job.parts > MAX_PARTS) {
      job.parts = MAX_PARTS;
      Serial.println("[job] WARNING: block truncated at MAX_PARTS, tail NOT sent");
    }
    job.prefixed = !single;
    for (int i = 0; i < job.parts; i++) job.ids[i] = esp_random();
    job.roundsDone = 0;
    job.rounds = s_allMode ? 1 : TX_ROUNDS;
    job.dueAt = millis();
    job.prio = prio;
    job.active = true;
    Serial.printf("[job] queued: %u bytes, %u part(s), prio %u\n",
                  (unsigned)len, (unsigned)job.parts, (unsigned)prio);
    return true;
  }
}

static void feedByte(uint8_t c);   /* defined in the capture section */
static void mqttQueueLastPacket(); /* defined in the MQTT section */
static void alarmOn(uint32_t ms);  /* defined in the alarm section */

/* Spend a delay window draining the UART into the capture
 * buffer, so mirrored text keeps being captured while a
 * long transmit round is running (the main loop cannot run
 * meanwhile). A block finished by this draining is queued
 * normally; the running job itself is protected from the
 * queue-full eviction by s_runningJob. */
static void drainUartFor(uint32_t ms)
{
  uint32_t start = millis();
  while ((uint32_t)(millis() - start) < ms) {
    while (Serial1.available() > 0) {
      feedByte((uint8_t)Serial1.read());
    }
    delay(1);
  }
}

static void runJobRound(int j)
{
  s_runningJob = j;
  Job &job = s_jobs[j];
  size_t len = strlen(job.text);
  size_t budget = job.prefixed ? (MAX_TEXT - PART_PREFIX_RESERVE) : MAX_TEXT;
  size_t pos = 0;
  for (int i = 0; i < job.parts; i++) {
    size_t end = chunkEnd(job.text, len, pos, budget);
    uint8_t buf[MAX_PAYLOAD];
    size_t bl = 0;
    if (job.prefixed) {
      bl = (size_t)snprintf((char *)buf, sizeof(buf), "(%d/%d) ",
                            i + 1, (int)job.parts);
    }
    memcpy(buf + bl, job.text + pos, end - pos);
    bl += end - pos;
    bool ok = sendPart(buf, bl, job.ids[i]);
    /* v2.0: the same bytes also go to the MQTT broker,
       once, after the first LoRa transmission */
    if (ok && job.roundsDone == 0) mqttQueueLastPacket();
    pos = end;
    if (i + 1 < job.parts) drainUartFor(300 + (esp_random() % 400));
  }
  job.roundsDone++;
  if (job.roundsDone < job.rounds) {
    job.dueAt = millis() + REPEAT_DELAY_MS;
  } else {
    job.active = false;
    Serial.println("[job] done");
  }
  s_runningJob = -1;
}

/* ---------------- report block capture ----------------
 * The mirrored stream is line based. A report block starts
 * with the "================================" header line that
 * DcReportMonitorAllUart prints for every new report, and ends
 * at a quiet gap, a command response (">>"), a status block
 * ("--------"), the boot banner, or the next header. */

static char s_line[768];
static size_t s_lineLen = 0;

static char s_block[4096];
static size_t s_blockLen = 0;
static bool s_capturing = false;
/* Header fields of the block being captured (v2.0, for
 * the priority queue and the alarm output) */
static int s_blockMt = 0;
static int s_blockRc = 0;
static uint32_t s_lastByteAt = 0;
static bool s_ledLit = false;

/* ---- link check state (see LINK_TIMEOUT_MS) ---- */
static bool s_everRx = false;        /* any byte ever received */
static bool s_linkUp = false;
static uint32_t s_rxTotalBytes = 0;
static uint32_t s_statusBlocks = 0;  /* "--------" blocks seen */
static uint32_t s_lastStatusMs = 0;
static uint32_t s_peerBoots = 0;     /* Spresense banners seen */
static uint32_t s_lastBannerMs = 0;

static uint32_t s_seen[8];
static uint8_t s_seenIdx = 0;

static uint32_t fnv1a(const char *text, size_t len)
{
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) {
    h ^= (uint8_t)text[i];
    h *= 16777619u;
  }
  return h;
}

static void finishBlock()
{
  s_capturing = false;
  if (s_blockLen == 0) return;
  /* drop trailing newlines */
  while (s_blockLen > 0 && s_block[s_blockLen - 1] == '\n') s_blockLen--;
  s_block[s_blockLen] = '\0';
  if (s_blockLen == 0) return;

  if (!s_allMode) {
    uint32_t h = fnv1a(s_block, s_blockLen);
    for (int i = 0; i < 8; i++) {
      if (s_seen[i] == h) {
        Serial.println("[cap] duplicate block skipped");
        s_blockLen = 0;
        return;
      }
    }
    s_seen[s_seenIdx] = h;
    s_seenIdx = (s_seenIdx + 1) % 8;
  }

  Serial.printf("[cap] report block: %u bytes\n", (unsigned)s_blockLen);
  /* v2.0 priority: DCX alerts and MT43 maximum-priority
   * reports first, MT43 priority reports next. Training
   * traffic (Rc=7) stays at the normal level, so it never
   * rings the alarm either. */
  uint8_t prio = 0;
  if (s_blockMt == 44 || (s_blockMt == 43 && s_blockRc == 1)) {
    prio = 2;
  } else if (s_blockMt == 43 && s_blockRc == 2) {
    prio = 1;
  }
  if (enqueueJob(s_block, s_blockLen, prio) && prio >= 1) {
    alarmOn(ALARM_ON_MS);
    Serial.printf("[alarm] ON (mt=%d rc=%d)\n", s_blockMt, s_blockRc);
  }
  s_blockLen = 0;
}

static void appendToBlock(const char *line)
{
  /* v2.1: skip blank lines so the LoRa text carries no
   * empty lines (more content per part). A line of only
   * spaces/tabs counts as blank. */
  {
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') return;
  }
  size_t n = strlen(line);
  if (s_blockLen + n + 1 >= sizeof(s_block)) {
    Serial.println("[cap] block too long, truncated");
    return;
  }
  memcpy(s_block + s_blockLen, line, n);
  s_blockLen += n;
  s_block[s_blockLen++] = '\n';
  s_block[s_blockLen] = '\0';
}

static bool isHeaderLine(const char *line)
{
  return strncmp(line, "====", 4) == 0;
}

static bool isTerminatorLine(const char *line)
{
  return strncmp(line, ">>", 2) == 0 ||
         strncmp(line, "--------", 8) == 0 ||
         strncmp(line, "DcReportMonitorAllUart", 22) == 0 ||
         strncmp(line, "Display mode:", 13) == 0;
}

static void handleLine(const char *line)
{
  /* link check bookkeeping: heartbeat signs in the stream */
  if (strncmp(line, "--------", 8) == 0) {
    s_statusBlocks++;
    s_lastStatusMs = millis();
  }
  if (strncmp(line, "DcReportMonitorAllUart", 22) == 0) {
    s_peerBoots++;
    s_lastBannerMs = millis();
  }
  if (isHeaderLine(line)) {
    if (s_capturing) finishBlock();
    /* Skip MT=63 (null) blocks, except in all-forward mode. */
    const char *mt = strstr(line, "MT=");
    if (!s_allMode && mt && atoi(mt + 3) == 63) return;
    /* Remember the header fields for the priority queue */
    const char *rcp = strstr(line, "RC=");
    s_blockMt = mt ? atoi(mt + 3) : 0;
    s_blockRc = rcp ? atoi(rcp + 3) : 0;
    /* The forwarded text starts after the "====" run: the
     * date/time and MT/RC/DC fields stay as the first line. */
    const char *p = line;
    while (*p == '=') p++;
    while (*p == ' ') p++;
    s_blockLen = 0;
    s_block[0] = '\0';
    s_capturing = true;
    appendToBlock(p);
    return;
  }
  if (!s_capturing) return;
  if (isTerminatorLine(line)) {
    finishBlock();
    return;
  }
  appendToBlock(line);
}

static void feedByte(uint8_t c)
{
  s_lastByteAt = millis();
  s_everRx = true;
  s_rxTotalBytes++;
  if (c == '\r') return;
  if (c == '\n') {
    s_line[s_lineLen] = '\0';
    handleLine(s_line);
    s_lineLen = 0;
    return;
  }
  if (s_lineLen < sizeof(s_line) - 1) s_line[s_lineLen++] = (char)c;
}

/* ---------------- link check ----------------
 * The link is ESTABLISHED while mirrored data has arrived
 * within LINK_TIMEOUT_MS. Only transitions are logged, so
 * the USB monitor stays quiet in steady state. */

static void updateLinkState()
{
  bool up = s_everRx && (millis() - s_lastByteAt <= LINK_TIMEOUT_MS);
  if (up && !s_linkUp) {
    s_linkUp = true;
    Serial.println("[link] UP: receiving data from Spresense");
  } else if (!up && s_linkUp) {
    s_linkUp = false;
    Serial.println("[link] DOWN: no data from Spresense for 11 min");
  }
}

static void printLinkStatus()
{
  uint32_t now = millis();
  if (!s_everRx) {
    Serial.printf("[link] NOT established: no data received since boot "
                  "(%lu s)\n", (unsigned long)(now / 1000));
  } else if (s_linkUp) {
    Serial.printf("[link] ESTABLISHED: last data %lu s ago\n",
                  (unsigned long)((now - s_lastByteAt) / 1000));
  } else {
    Serial.printf("[link] NOT established: no data for %lu min\n",
                  (unsigned long)((now - s_lastByteAt) / 60000));
  }
  Serial.printf("[link] bytes received: %lu, status blocks: %lu, "
                "peer boots: %lu\n",
                (unsigned long)s_rxTotalBytes,
                (unsigned long)s_statusBlocks,
                (unsigned long)s_peerBoots);
  if (s_statusBlocks > 0) {
    Serial.printf("[link] last status block: %lu s ago\n",
                  (unsigned long)((now - s_lastStatusMs) / 1000));
  }
  if (s_peerBoots > 0) {
    Serial.printf("[link] last peer boot banner: %lu s ago\n",
                  (unsigned long)((now - s_lastBannerMs) / 1000));
  }
}

/* ---------------- alarm output (v2.0) ---------------- */

static uint32_t s_alarmUntil = 0;

static void alarmOn(uint32_t ms)
{
  digitalWrite(PIN_ALARM, HIGH);
  s_alarmUntil = millis() + ms;
}

static void alarmService()
{
  if (s_alarmUntil && (int32_t)(millis() - s_alarmUntil) >= 0) {
    digitalWrite(PIN_ALARM, LOW);
    s_alarmUntil = 0;
    Serial.println("[alarm] OFF");
  }
}

/* ---------------- direct MQTT uplink (v2.0) ----------------
 * Minimal MQTT 3.1.1 publisher (CONNECT / PUBLISH QoS 0 /
 * PINGREQ), hand-rolled like the AES code: the ESP32 core
 * bundles no MQTT client. The payload is a ServiceEnvelope
 * (meshtastic mqtt.proto: packet=1, channel_id=2,
 * gateway_id=3) wrapping a MeshPacket in its encrypted
 * form (mesh.proto: from=1 fixed32, to=2 fixed32,
 * channel=3, encrypted=5, id=6 fixed32, hop_limit=9,
 * hop_start=15) - byte-identical radio payload to the
 * LoRa transmission, so broker consumers see the packet
 * exactly as if a gateway node had uplinked it. */

static WiFiClientSecure s_tlsClient;
static WiFiClient s_plainClient;
static bool s_mqttUp = false;
static bool s_wifiStarted = false;
static uint32_t s_mqttNextTry = 0;
static uint32_t s_mqttLastPing = 0;
static uint32_t s_mqttPublished = 0;
static uint32_t s_mqttDropped = 0;

#define MQTT_OUTBOX_COUNT 6
#define MQTT_ENVELOPE_MAX 300
static uint8_t s_outbox[MQTT_OUTBOX_COUNT][MQTT_ENVELOPE_MAX];
static uint16_t s_outboxLen[MQTT_OUTBOX_COUNT];
static uint8_t s_outboxHead = 0;   /* next write slot */
static uint8_t s_outboxTail = 0;   /* next read slot */
static uint8_t s_outboxCount = 0;

static Client &mqttClient()
{
#if MQTT_USE_TLS
  return s_tlsClient;
#else
  return s_plainClient;
#endif
}

static bool mqttEnabled()
{
  return WIFI_SSID[0] != '\0';
}

/* protobuf varint */
static size_t pbVarint(uint8_t *out, uint32_t v)
{
  size_t n = 0;
  do {
    uint8_t b = (uint8_t)(v & 0x7F);
    v >>= 7;
    if (v) b |= 0x80;
    out[n++] = b;
  } while (v);
  return n;
}

static size_t buildEnvelope(const uint8_t *cipher, size_t cipherLen,
                            uint32_t packetId,
                            uint8_t *out, size_t outCap)
{
  uint8_t mp[MQTT_ENVELOPE_MAX];
  size_t m = 0;
  mp[m++] = 0x0D;                       /* from, fixed32 */
  memcpy(mp + m, &s_nodeNum, 4); m += 4;
  mp[m++] = 0x15;                       /* to, fixed32 */
  mp[m++] = 0xFF; mp[m++] = 0xFF; mp[m++] = 0xFF; mp[m++] = 0xFF;
  mp[m++] = 0x18;                       /* channel, varint */
  m += pbVarint(mp + m, CH_HASH);
  mp[m++] = 0x2A;                       /* encrypted, bytes */
  m += pbVarint(mp + m, (uint32_t)cipherLen);
  if (m + cipherLen > sizeof(mp)) return 0;
  memcpy(mp + m, cipher, cipherLen); m += cipherLen;
  mp[m++] = 0x35;                       /* id, fixed32 */
  memcpy(mp + m, &packetId, 4); m += 4;
  mp[m++] = 0x48; mp[m++] = 0x03;       /* hop_limit = 3 */
  mp[m++] = 0x78; mp[m++] = 0x03;       /* hop_start = 3 */

  size_t o = 0;
  out[o++] = 0x0A;                      /* packet */
  o += pbVarint(out + o, (uint32_t)m);
  if (o + m > outCap) return 0;
  memcpy(out + o, mp, m); o += m;
  out[o++] = 0x12;                      /* channel_id */
  o += pbVarint(out + o, 3);
  memcpy(out + o, "DCR", 3); o += 3;
  char gw[12];
  int gl = snprintf(gw, sizeof(gw), "!%08lx", (unsigned long)s_nodeNum);
  out[o++] = 0x1A;                      /* gateway_id */
  o += pbVarint(out + o, (uint32_t)gl);
  if (o + gl > outCap) return 0;
  memcpy(out + o, gw, gl); o += gl;
  return o;
}

static void mqttQueueLastPacket()
{
  if (!mqttEnabled() || s_lastPktLen <= 16) return;
  /* The packet id sits in the radio header (bytes 8..11) */
  uint32_t packetId;
  memcpy(&packetId, s_lastPkt + 8, 4);
  uint8_t env[MQTT_ENVELOPE_MAX];
  size_t n = buildEnvelope(s_lastPkt + 16, s_lastPktLen - 16,
                            packetId, env, sizeof(env));
  if (n == 0) {
    s_mqttDropped++;
    Serial.println("[mqtt] envelope build failed, dropped");
    return;
  }
  if (s_outboxCount >= MQTT_OUTBOX_COUNT) {
    s_mqttDropped++;
    Serial.println("[mqtt] outbox full, envelope dropped (LoRa path unaffected)");
    return;
  }
  memcpy(s_outbox[s_outboxHead], env, n);
  s_outboxLen[s_outboxHead] = (uint16_t)n;
  s_outboxHead = (s_outboxHead + 1) % MQTT_OUTBOX_COUNT;
  s_outboxCount++;
}

static size_t mqttWriteStr(uint8_t *out, const char *s)
{
  size_t n = strlen(s);
  out[0] = (uint8_t)(n >> 8);
  out[1] = (uint8_t)(n & 0xFF);
  memcpy(out + 2, s, n);
  return 2 + n;
}

static bool mqttConnect()
{
  Client &c = mqttClient();
  c.stop();
#if MQTT_USE_TLS
  s_tlsClient.setInsecure();
#endif
  if (!c.connect(MQTT_HOST, MQTT_PORT)) return false;

  uint8_t vh[10];
  size_t v = 0;
  vh[v++] = 0x00; vh[v++] = 0x04;
  vh[v++] = 'M'; vh[v++] = 'Q'; vh[v++] = 'T'; vh[v++] = 'T';
  vh[v++] = 0x04;   /* protocol level 4 (3.1.1) */
  vh[v++] = 0xC2;   /* username + password + clean session */
  vh[v++] = 0x00; vh[v++] = 60;   /* keepalive 60 s */

  char cid[12];
  snprintf(cid, sizeof(cid), "!%08lx", (unsigned long)s_nodeNum);
  uint8_t pl[96];
  size_t q = 0;
  q += mqttWriteStr(pl + q, cid);
  q += mqttWriteStr(pl + q, MQTT_USER);
  q += mqttWriteStr(pl + q, MQTT_PASS);

  uint8_t buf[160];
  size_t n = 0;
  buf[n++] = 0x10;  /* CONNECT */
  n += pbVarint(buf + n, (uint32_t)(v + q));
  memcpy(buf + n, vh, v); n += v;
  memcpy(buf + n, pl, q); n += q;
  if (c.write(buf, n) != n) { c.stop(); return false; }

  /* CONNACK: 0x20 0x02 <flags> <return code 0> */
  uint8_t resp[4];
  size_t got = 0;
  uint32_t t0 = millis();
  while ((uint32_t)(millis() - t0) < 3000 && got < 4) {
    if (c.available() > 0) {
      int b = c.read();
      if (b >= 0) resp[got++] = (uint8_t)b;
    } else {
      delay(5);
    }
  }
  if (got == 4 && resp[0] == 0x20 && resp[3] == 0x00) return true;
  c.stop();
  return false;
}

static bool mqttPublish(const uint8_t *data, size_t len)
{
  Client &c = mqttClient();
  char topic[40];
  snprintf(topic, sizeof(topic), "msh/JP/2/e/DCR/!%08lx",
           (unsigned long)s_nodeNum);
  size_t tlen = strlen(topic);
  uint8_t hdr[8];
  size_t h = 0;
  hdr[h++] = 0x30;  /* PUBLISH, QoS 0 */
  h += pbVarint(hdr + h, (uint32_t)(2 + tlen + len));
  if (c.write(hdr, h) != h) return false;
  uint8_t tl[2] = { (uint8_t)(tlen >> 8), (uint8_t)(tlen & 0xFF) };
  if (c.write(tl, 2) != 2) return false;
  if (c.write((const uint8_t *)topic, tlen) != tlen) return false;
  if (c.write(data, len) != len) return false;
  return true;
}

/* ---- v2.1 OTA update over Wi-Fi (ArduinoOTA) ----
 * Started once, the first time Wi-Fi is up. The board then
 * appears in the Arduino IDE as a network port named
 * OTA_HOSTNAME, so later firmware updates need no USB. */
static bool s_otaStarted = false;

static void otaBegin()
{
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  if (OTA_PASSWORD[0] != '\0') ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() {
    Serial.println("[ota] update starting - LoRa TX pauses");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("[ota] update done, rebooting");
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("[ota] update FAILED, error %u\n", (unsigned)error);
  });
  ArduinoOTA.begin();
  s_otaStarted = true;
  Serial.print("[ota] ready: ");
  Serial.print(OTA_HOSTNAME);
  Serial.print(" at ");
  Serial.println(WiFi.localIP());
}

static void mqttService()
{
  if (!mqttEnabled()) return;
  uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    s_mqttUp = false;
    if (!s_wifiStarted || (int32_t)(now - s_mqttNextTry) >= 0) {
      WiFi.mode(WIFI_STA);
      WiFi.begin(WIFI_SSID, WIFI_PASS);
      s_wifiStarted = true;
      s_mqttNextTry = now + 20000;
      Serial.println("[mqtt] WiFi connecting...");
    }
    return;
  }
  if (!s_otaStarted) otaBegin();
  if (!s_mqttUp) {
    if ((int32_t)(now - s_mqttNextTry) < 0) return;
    if (mqttConnect()) {
      s_mqttUp = true;
      s_mqttLastPing = now;
      Serial.println("[mqtt] connected to broker");
    } else {
      s_mqttNextTry = now + 30000;
      Serial.println("[mqtt] broker connect failed, retry in 30 s");
    }
    return;
  }

  Client &c = mqttClient();
  while (c.available() > 0) c.read();   /* PINGRESP etc. */
  if (!c.connected()) {
    s_mqttUp = false;
    s_mqttNextTry = now + 5000;
    return;
  }
  if ((uint32_t)(now - s_mqttLastPing) > 30000) {
    const uint8_t ping[2] = { 0xC0, 0x00 };
    c.write(ping, 2);
    s_mqttLastPing = now;
  }
  if (s_outboxCount > 0) {
    if (mqttPublish(s_outbox[s_outboxTail], s_outboxLen[s_outboxTail])) {
      s_outboxTail = (s_outboxTail + 1) % MQTT_OUTBOX_COUNT;
      s_outboxCount--;
      s_mqttPublished++;
    } else {
      s_mqttUp = false;
      s_mqttNextTry = now + 5000;
    }
  }
}

static void printMqttStatus()
{
  if (!mqttEnabled()) {
    Serial.println("[mqtt] dormant (WIFI_SSID is empty)");
    return;
  }
  Serial.printf("[mqtt] WiFi %s, broker %s, published %lu, "
                "dropped %lu, outbox %u\n",
                WiFi.status() == WL_CONNECTED ? "connected" : "down",
                s_mqttUp ? "connected" : "down",
                (unsigned long)s_mqttPublished,
                (unsigned long)s_mqttDropped,
                (unsigned)s_outboxCount);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[wifi] IP ");
    Serial.print(WiFi.localIP());
    Serial.printf(", OTA %s (%s)\n",
                  s_otaStarted ? "ready" : "pending", OTA_HOSTNAME);
  }
}

/* ---------------- setup / loop ---------------- */

void setup()
{
  Serial.begin(115200);

  pinMode(PIN_ANT_SW, OUTPUT);
  digitalWrite(PIN_ANT_SW, HIGH); /* RX position */
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  pinMode(PIN_ALARM, OUTPUT);
  digitalWrite(PIN_ALARM, LOW);

  s_nodeNum = (uint32_t)(ESP.getEfuseMac() & 0xFFFFFFFFULL);

  Serial1.setRxBufferSize(16384);   /* headroom for text arriving during TX rounds */
  Serial1.begin(115200, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_NSS);
  int state = radio.begin(LORA_FREQ_MHZ, LORA_BW_KHZ, LORA_SF, LORA_CR,
                          LORA_SYNC_WORD, LORA_POWER_DBM, LORA_PREAMBLE,
                          LORA_TCXO_V);
  if (state != RADIOLIB_ERR_NONE) {
    Serial.printf("DcReportLoraTx: radio begin FAILED, state = %d\n", state);
    Serial.println("Check the B2B connection between XIAO and Wio-SX1262.");
    return;
  }
  radio.setDio2AsRfSwitch(true);
  radio.setCurrentLimit(140.0f);

  Serial.println("DcReportLoraTx (Meshtastic-compatible TX)");
  Serial.printf("node = !%08lx, freq = 923.375 MHz, LongFast, "
                "channel DCR (hash 0x57)\n", (unsigned long)s_nodeNum);
  Serial.println("Type 'test' on this monitor to send a test message.");
  Serial.println("Type 'all on' to forward every received block (test mode).");
  Serial.println("Type 'link' to check the Spresense link.");
  Serial.println("Type 'mqtt' for the direct MQTT uplink status.");
  Serial.println("OTA: with WIFI_SSID/PASS set, updates arrive over Wi-Fi (network port 'dcr-loratx').");
  Serial.println("Type 'alarmtest' to drive the alarm output (D1) for 3 s.");
  Serial.println("[link] waiting for data from Spresense...");
}

void loop()
{
  while (Serial1.available() > 0) {
    feedByte((uint8_t)Serial1.read());
  }
  updateLinkState();
  /* LED: solid while data is arriving, slow blink while the
   * link is not established, off while established and idle. */
  {
    uint32_t now = millis();
    bool wantLed;
    if (s_everRx && (now - s_lastByteAt <= LED_HOLD_MS)) {
      wantLed = true;
    } else if (!s_linkUp) {
      wantLed = (now % 2000) < 120;
    } else {
      wantLed = false;
    }
    if (wantLed != s_ledLit) {
      digitalWrite(PIN_LED, wantLed ? HIGH : LOW);
      s_ledLit = wantLed;
    }
  }
  if (s_capturing && (millis() - s_lastByteAt > BLOCK_IDLE_MS)) {
    finishBlock();
  }

  /* USB monitor command: "test" */
  static char usbLine[64];
  static size_t usbLen = 0;
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      usbLine[usbLen] = '\0';
      if (strcmp(usbLine, "test") == 0) {
        const char *msg = "TEST DcReportLoraTx DCR";
        enqueueJob(msg, strlen(msg), 0);
      } else if (strcmp(usbLine, "mqtt") == 0) {
        printMqttStatus();
      } else if (strcmp(usbLine, "alarmtest") == 0) {
        alarmOn(3000);
        Serial.println("[alarm] test: ON for 3 s");
      } else if (strcmp(usbLine, "all on") == 0) {
        s_allMode = true;
        Serial.println("[mode] all-forward ON: every block incl. MT63, single send, no dedupe");
      } else if (strcmp(usbLine, "all off") == 0) {
        s_allMode = false;
        Serial.println("[mode] all-forward OFF: reports only");
      } else if (strcmp(usbLine, "all") == 0) {
        Serial.printf("[mode] all-forward = %s\n", s_allMode ? "on" : "off");
      } else if (strcmp(usbLine, "link") == 0) {
        printLinkStatus();
      }
      usbLen = 0;
    } else if (usbLen < sizeof(usbLine) - 1) {
      usbLine[usbLen++] = c;
    }
  }

  alarmService();
  mqttService();
  if (s_otaStarted) ArduinoOTA.handle();

  /* v2.0 priority scheduling: among the jobs that are due,
   * run the highest priority first (ties: earliest due). */
  {
    int best = -1;
    for (int j = 0; j < JOB_COUNT; j++) {
      if (!s_jobs[j].active ||
          (int32_t)(millis() - s_jobs[j].dueAt) < 0) continue;
      if (best < 0 || s_jobs[j].prio > s_jobs[best].prio ||
          (s_jobs[j].prio == s_jobs[best].prio &&
           (int32_t)(s_jobs[j].dueAt - s_jobs[best].dueAt) < 0)) {
        best = j;
      }
    }
    if (best >= 0) runJobRound(best);
  }
}
