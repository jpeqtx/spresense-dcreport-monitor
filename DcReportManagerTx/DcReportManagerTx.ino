/*
 * DcReportManagerTx
 * XIAO ESP32S3 + Wio-SX1262 (B2B) control module for the
 * QZSS DC Report receiver pair: decoding, duplicate
 * judgement, monitoring and Meshtastic-compatible LoRa /
 * MQTT transmission. Version 1.3 (2026-12-03).
 *
 * v1.3: transmit ordering, grouping and emergency
 * preemption (YNGMT, 2026-12-03), on top of the two
 * v1.2 fixes below (v1.2 itself was never deployed;
 * the device goes 1.1 -> 1.3). (1) Deterministic
 * order: every job carries an enqueue sequence number
 * and a group id; the scheduler runs the highest
 * priority first, then keeps the group of the job run
 * last together, then the oldest group, then FIFO
 * inside the group - the old due-time tie-break could
 * reshuffle jobs that became due in the same
 * millisecond, and the scheduled re-send burst was
 * queued in resend-store slot order rather than
 * arrival order. The store now records each report's
 * first-seen order and category, and queueResends
 * queues in that order. (2) Grouping: MT43 reports of
 * one event - the earthquake family (DC 1-4) or the
 * tsunami family (DC 5-6) arriving within 30 s of the
 * previous family member, e.g. a hypocentre report
 * followed by its intensity report - share a group id
 * and are transmitted adjacently, the way JPEQ's
 * unified send queue keeps one event's traffic
 * together. (3) Emergency preemption: a fresh
 * priority-2 job (any MT44, i.e. J-ALERT class, or an
 * MT43 Rc=1 / DC=1 emergency-earthquake report; DC=1
 * now maps to priority 2 explicitly) arriving while a
 * lower-priority job is mid-round suspends that job
 * at the next part boundary; the emergency job runs
 * to the end of its round first, then the suspended
 * job resumes at the saved part. Priority-2 jobs are
 * never preempted themselves.
 * v1.2: two fixes. (1) The heartbeat's wall-clock
 * schedule is now armed only after configTime() has set
 * the JST timezone. The RTC keeps the epoch across an
 * OTA reboot, so before that fix the first slot after a
 * reboot was computed in UTC and a spurious heartbeat
 * fired (observed 2026-12-02: a reboot at 02:53 JST
 * produced a heartbeat at 03:00 JST, which is 18:00
 * UTC); until the timezone is set, the 3 h uptime
 * fallback runs instead. (2) The flash log no longer
 * deletes its whole history at the size cap: the full
 * file is renamed to /log.old.txt (one previous
 * generation kept, about 512 KB in total) and a fresh
 * /log.txt is started; "log" dumps the previous
 * generation first, then the current one, and
 * "log clear" removes both. Also noted, no firmware
 * change: YNGMT re-swapped the LED bodies on the
 * breadboard (2026-12-02) - green on D0 is now the
 * receive indicator, blue on D3 the normal-transmit
 * indicator, red on D4 unchanged; the pin roles in
 * firmware are unchanged.
 * v1.1: two changes. (1) The dedupe history is now
 * recorded only after a report has actually been queued:
 * if the job queue was full of unsent jobs and a new
 * block had to be dropped, the frame is judged new again
 * when the satellite repeats it - the repetition is the
 * retry (previously the history was written first, so a
 * dropped report was suppressed until its expiry). (2)
 * TX indicator LEDs (YNGMT's wiring, 2026-12-02): green
 * on D3 lit while a normal packet is transmitted; red on
 * D4 blinking at a 0.25 s period while a priority
 * (prio >= 1) packet is transmitted and for 10 s after
 * the last part. The D0 receive LED's behaviour is
 * unchanged; YNGMT swapped that LED itself to blue, the
 * green LED's resistor is 220 ohm and the red one's
 * 100 ohm (red brightest, the others about half).
 * v1.0: new architecture (decided by YNGMT, 2026-12-01).
 * The boards have separate roles: the SPRESENSE
 * (DcReportReceiverUart) is the receiver module and only
 * outputs every received L1S frame as-is, as $QZQSM
 * sentences over the UART; this XIAO is the control
 * module and does everything else. The input side of
 * DcReportLoraTx (mirrored-text block capture, reprint
 * guard) is replaced by: $QZQSM sentence parsing, MT43
 * decoding (vendored QZQSM, with the Is patch - see
 * PATCH-NOTES.md) and MT44 decoding (QZSSDCX), duplicate
 * judgement on the raw-message keys (the same keys and
 * expiry windows DcReportMonitorAllUart used), and a
 * scheduled re-send: at the heartbeat hours, the reports
 * whose duplicates are still arriving are transmitted
 * once more, marked as scheduled re-sends. ALL LoRa and
 * MQTT settings are inherited unchanged from
 * DcReportLoraTx v2.7 - wire constants, channel, key,
 * node name, broker, OTA hostname, wifi_config.h - as
 * are the packet builder, the job queue, the direct
 * MQTT uplink, the NodeInfo identity, the status
 * heartbeat schedule and the flash log. The version
 * history below is DcReportLoraTx's, kept because that
 * machinery is inherited verbatim.
 * v2.7: node identity. The station broadcasts a
 * Meshtastic NodeInfo (User) packet carrying the long
 * name YN_DCR_MICHIBIKI and the short name YDCR, so
 * receivers show a name instead of the bare node id:
 * three times after boot (10 min apart) and then every
 * 3 h, over LoRa and the direct MQTT uplink, never
 * while a report job is running. The USB command
 * "name" shows the identity and broadcasts it at once.
 * Field numbers verified against meshtastic/protobufs
 * (portnums.proto: NODEINFO_APP = 4; mesh.proto: User
 * id 1, long_name 2, short_name 3, macaddr 4,
 * hw_model 5 = SEEED_XIAO_S3, value 81).
 * v2.6: status heartbeat. At 00, 06, 09, 12, 15, 18
 * and 21 JST the station transmits one short status
 * packet (uptime, link state, last report, the
 * Spresense's suppression counters, TX / MQTT counts)
 * even when nothing has changed, so a silent station
 * can be told apart from a dead one during unattended
 * operation. Lowest priority, a single round, never
 * the alarm. Without a synced clock (no Wi-Fi) it
 * falls back to every 3 h of uptime. The USB command
 * "hb" sends one immediately.
 * v2.5: Wi-Fi settings moved out of this file into
 * wifi_config.h, which firmware updates never replace
 * (see the note at the include). No functional change
 * from v2.4 - flashing it is only needed together with
 * the one-time placement of wifi_config.h.
 * v2.4: the forwarded first line no longer carries the
 * SAT= and QZ_L1S= tokens. They are reception state, not
 * report content (the satellite count changes between
 * retransmissions of the same report); the timestamp and
 * MT / RC / DC stay, as the report's own attributes. The
 * Spresense console header is unchanged, and the
 * priority queue still reads RC from the raw line.
 * v2.3: Wi-Fi bring-up fix. v2.2 re-called WiFi.begin()
 * every 20 s while disconnected; when the driver is
 * still connecting, begin() fails inside with "sta is
 * connecting, cannot set config" and aborts the attempt
 * in progress, so one slow first attempt locked Wi-Fi
 * out forever (field log 2026-12-01: MQTT never came up,
 * the outbox filled and dropped; LoRa was unaffected).
 * An attempt is now restarted only on a definitive
 * failure status or after a full 60 s, preceded by
 * WiFi.disconnect() to reset the driver state.
 * v2.2: incident hardening, after the 2026-11-29 loop in
 * which one reprinted earthquake report flooded the mesh.
 * (1) Reprint guard: a second dedupe layer that hashes
 * the block body (everything after the first line, which
 * carries the reception timestamp) and never forwards
 * the same body twice within 30 minutes, whatever the
 * upstream does. (2) Virtual check mode ("sim on"):
 * capture, guard and queue run as usual, but nothing is
 * transmitted or published, so the whole chain can be
 * exercised on real input with zero RF congestion.
 * (3) Flash log (LittleFS): captured blocks, guard
 * trips, TX failures, drops, link changes and the
 * Spresense's ">> [diag]" lines are filed on the board
 * itself, so the station runs unattended on a USB power
 * adapter and the log is read afterwards (USB commands
 * "log" and "stat"). Log timestamps use NTP (JST) once
 * Wi-Fi is up.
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
 * Receives $QZQSM sentences from DcReportReceiverUart
 * (Spresense) on Serial1 (RX = D7 / GPIO44, TX = D6 / GPIO43,
 * 115200 bps, through a level shifter), decodes each frame,
 * judges duplicates, and transmits new reports as
 * Meshtastic text messages:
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
#include <LittleFS.h>
#include <time.h>
#include <stdarg.h>
#include "esp_random.h"
#include "QZQSM.h"   /* vendored + patched copy in this sketch folder (see PATCH-NOTES.md) */
#include <QZSSDCX.h>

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

/* TX indicator LEDs (v1.1): green on D3, lit while a
 * normal (priority 0) packet is on the air; red on D4,
 * blinking at a 0.25 s period while a priority packet
 * is transmitted and for PRIO_LED_HOLD_MS after the
 * last part. Wiring matches the D0 LED: anode to the
 * pin, cathode via a resistor to GND (green 220 ohm,
 * red 100 ohm). D8-D10 are the Wio SPI lines and stay
 * unused. */
#define PIN_LED_TX   4 /* XIAO D3 = GPIO4, green */
#define PIN_LED_PRIO 5 /* XIAO D4 = GPIO5, red */
#define PRIO_LED_HOLD_MS 10000

/* Priority of the packet currently inside sendPartP
 * (set by runJobRound; 0 for NodeInfo and ad-hoc sends),
 * the red LED's blink deadline, and its current state. */
static uint8_t s_txPrio = 0;
static uint32_t s_prioLedUntil = 0;
static bool s_prioLedLit = false;

/* Drive the red LED from the clock: on/off every 125 ms
 * (a 0.25 s period) while its window is open, off after.
 * Called from the main loop and from drainUartFor, so
 * the blinking continues between the parts of a round. */
static void prioLedService()
{
  uint32_t now = millis();
  bool want = (int32_t)(s_prioLedUntil - now) > 0 &&
              ((now / 125) % 2) == 0;
  if (want != s_prioLedLit) {
    digitalWrite(PIN_LED_PRIO, want ? HIGH : LOW);
    s_prioLedLit = want;
  }
}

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
#define PORTNUM_NODEINFO 4       /* NODEINFO_APP */
#define NODE_LONG_NAME  "YN_DCR_MICHIBIKI"
#define NODE_SHORT_NAME "YDCR"
#define NODE_HW_MODEL   81       /* SEEED_XIAO_S3 (mesh.proto) */
#define MAX_PAYLOAD     233      /* Meshtastic DATA_PAYLOAD_LEN */
#define BITFIELD_LEN    2        /* Data field 9: tag 0x48 + value */
#define MAX_TEXT        (MAX_PAYLOAD - BITFIELD_LEN) /* 231 */

/* NodeInfo broadcast state (v2.7) */
static int s_nodeInfoSent = 0;
static uint32_t s_nodeInfoDueMs = 0;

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
/* v2.5: the Wi-Fi settings live in wifi_config.h, a
 * file that belongs to the user and is NEVER replaced
 * by a firmware update. (Up to v2.4 the defines sat in
 * this file, so every update wiped the settings typed
 * into the IDE and the board came up with Wi-Fi dormant
 * - field incident 2026-12-01.) Enter the settings once
 * in wifi_config.h; later updates need no re-entry.
 * Keep a filled wifi_config.h out of GitHub. */
#include "wifi_config.h"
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
/* Link check: DcReportReceiverUart prints a status block
 * every "satellites period" seconds (600 s by default)
 * even with no satellites in view, so some data must
 * arrive at least that often.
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
 * protobuf) carrying a payload for the given portnum (text
 * messages or NodeInfo). Returns the total length, or 0 if
 * the payload is too long. */
static size_t buildPacket(const uint8_t *text, size_t textLen,
                          uint32_t portnum,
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
  plain[p++] = (uint8_t)portnum;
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

/* Transmit one payload with carrier sense and random backoff.
 * The antenna switch (GPIO38) is HIGH for RX (CAD) and LOW
 * during TX, as on the Wio-SX1262 board. */
static bool sendPartP(const uint8_t *text, size_t len, uint32_t packetId,
                      uint32_t portnum)
{
  uint8_t pkt[16 + 5 + MAX_PAYLOAD];
  size_t pktLen = buildPacket(text, len, portnum, packetId, pkt, sizeof(pkt));
  if (pktLen == 0) {
    Serial.println("[lora] buildPacket failed");
    return false;
  }
  memcpy(s_lastPkt, pkt, pktLen);
  s_lastPktLen = pktLen;

  /* v1.1 TX indicators: a priority packet (re)arms the
   * red blink window and lights the LED for the part's
   * airtime; a normal packet lights the green LED for
   * the duration of this send. */
  bool greenLit = false;
  if (s_txPrio >= 1) {
    s_prioLedUntil = millis() + PRIO_LED_HOLD_MS;
    if (!s_prioLedLit) {
      digitalWrite(PIN_LED_PRIO, HIGH);
      s_prioLedLit = true;
    }
  } else {
    digitalWrite(PIN_LED_TX, HIGH);
    greenLit = true;
  }

  digitalWrite(PIN_ANT_SW, HIGH);
  int tries;
  for (tries = 0; tries < 6; tries++) {
    if (radio.scanChannel() == RADIOLIB_CHANNEL_FREE) break;
    delay(400 + (esp_random() % 1200));
  }

  digitalWrite(PIN_ANT_SW, LOW);
  int state = radio.transmit(pkt, pktLen);
  digitalWrite(PIN_ANT_SW, HIGH);
  if (greenLit) digitalWrite(PIN_LED_TX, LOW);

  if (state == RADIOLIB_ERR_NONE) {
    Serial.printf("[lora] TX ok id=%08lx len=%u (cad tries %d)\n",
                  (unsigned long)packetId, (unsigned)pktLen, tries + 1);
    return true;
  }
  Serial.printf("[lora] TX failed, radio state = %d\n", state);
  return false;
}

/* Transmit one text part (the report path). */
static bool sendPart(const uint8_t *text, size_t len, uint32_t packetId)
{
  return sendPartP(text, len, packetId, PORTNUM_TEXT);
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

/* ---------------- flash log (v2.2) ----------------
 * A rolling log in the XIAO's internal flash (LittleFS),
 * so the station can run unattended on a USB power
 * adapter - no PC has to stay on to watch it. Filed:
 * decoded reports, duplicate summaries, re-sends, TX
 * failures, queue drops, MQTT drops and link changes.
 * Dump with the USB command
 * "log"; at LOG_MAX_BYTES the file rotates by
 * generation (v1.2): it is renamed to LOG_OLD_PATH,
 * one previous generation is kept, and a fresh file
 * is started, so the recent history survives the
 * rotation. Total on flash stays under about
 * 2 * LOG_MAX_BYTES. */
#define LOG_PATH "/log.txt"
#define LOG_OLD_PATH "/log.old.txt"
#define LOG_MAX_BYTES (256 * 1024)
static bool s_logReady = false;

static void logStamp(char *buf, size_t n)
{
  time_t t = time(nullptr);
  if (t > 1700000000) {
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(buf, n, "%Y-%m-%d %H:%M:%S", &tmv);
  } else {
    snprintf(buf, n, "up %lu s", (unsigned long)(millis() / 1000));
  }
}

static void logLine(const char *tag, const char *msg)
{
  if (!s_logReady) return;
  File f = LittleFS.open(LOG_PATH, "a");
  if (!f) return;
  char st[32];
  logStamp(st, sizeof(st));
  if (f.size() > LOG_MAX_BYTES) {
    f.close();
    /* v1.2: rotate by generation - keep the full file as
     * the previous generation instead of deleting the
     * whole history. If the rename fails, fall back to
     * deleting the current file so the size stays
     * bounded no matter what. */
    LittleFS.remove(LOG_OLD_PATH);
    if (!LittleFS.rename(LOG_PATH, LOG_OLD_PATH)) {
      LittleFS.remove(LOG_PATH);
    }
    f = LittleFS.open(LOG_PATH, "a");
    if (!f) return;
    f.printf("%s [log] rotated at %d bytes cap, "
             "previous generation kept as %s\n",
             st, LOG_MAX_BYTES, LOG_OLD_PATH);
  }
  f.printf("%s [%s] %s\n", st, tag, msg);
  f.close();
}

static void logPrintf(const char *tag, const char *fmt, ...)
{
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  logLine(tag, buf);
}

/* ---------------- transmit jobs ---------------- */

/* All-forward test mode (USB command "all on"): forward
 * every decoded MT43 / MT44 frame, duplicates included,
 * with no dedupe and a single send per frame. Default off. */
static bool s_allMode = false;

/* Virtual check mode (USB command "sim on"): capture,
 * guard and queue run as usual, but no LoRa transmission
 * and no MQTT publish happens (v2.2). */
static bool s_simMode = false;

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
  /* v1.3 ordering: seq is the global enqueue order
   * (FIFO inside a priority and a group); grp is the
   * event group id (jobs of one group run adjacently).
   * nextPart / nextPos / midRound are the resume state
   * of a job suspended by emergency preemption. */
  uint32_t seq;
  uint32_t grp;
  uint8_t nextPart;
  size_t nextPos;
  bool midRound;
};
static Job s_jobs[JOB_COUNT];
static uint32_t s_jobSeq = 0;    /* v1.3: enqueue counter */
static uint32_t s_lastGrp = 0;   /* v1.3: group of the job run last */
static int s_runningJob = -1;   /* job index inside runJobRound, else -1 */
static unsigned long s_jobsDone = 0;   /* v2.6: completed jobs */
static unsigned long s_hbSent = 0;     /* v2.6: heartbeats queued */

/* rounds > 0 fixes the round count; rounds == 0 keeps the
 * default (TX_ROUNDS, or 1 in all-forward mode). grp is
 * the v1.3 event group id; grp == 0 gives the job its
 * own group (the group id is then its sequence number). */
static bool enqueueJobR(const char *text, size_t len, uint8_t prio,
                        uint8_t rounds, uint32_t grp)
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
    job.rounds = (rounds > 0) ? rounds : (s_allMode ? 1 : TX_ROUNDS);
    job.dueAt = millis();
    job.prio = prio;
    job.seq = ++s_jobSeq;
    job.grp = (grp != 0) ? grp : job.seq;
    job.nextPart = 0;
    job.nextPos = 0;
    job.midRound = false;
    job.active = true;
    Serial.printf("[job] queued: %u bytes, %u part(s), prio %u\n",
                  (unsigned)len, (unsigned)job.parts, (unsigned)prio);
    return true;
  }
}

static bool enqueueJobG(const char *text, size_t len, uint8_t prio,
                        uint32_t grp)
{
  return enqueueJobR(text, len, prio, 0, grp);
}

static bool enqueueJob(const char *text, size_t len, uint8_t prio)
{
  return enqueueJobG(text, len, prio, 0);
}

static void feedByte(uint8_t c);   /* defined in the input section */
static void mqttQueueLastPacket(); /* defined in the MQTT section */
static void alarmOn(uint32_t ms);  /* defined in the alarm section */

/* Spend a delay window draining the UART into the input
 * processing, so sentences keep being decoded while a
 * long transmit round is running (the main loop cannot run
 * meanwhile). A report decoded by this draining is queued
 * normally; the running job itself is protected from the
 * queue-full eviction by s_runningJob. */
static void drainUartFor(uint32_t ms)
{
  uint32_t start = millis();
  while ((uint32_t)(millis() - start) < ms) {
    while (Serial1.available() > 0) {
      feedByte((uint8_t)Serial1.read());
    }
    prioLedService();
    delay(1);
  }
}

/* v1.3: is a fresh emergency job (priority 2, its
 * first round not yet run) waiting to go out? Such a
 * job preempts a lower-priority job at a part
 * boundary; a priority-2 job is never preempted. */
static bool emergencyPending(int self)
{
  uint32_t now = millis();
  for (int k = 0; k < JOB_COUNT; k++) {
    if (k == self || !s_jobs[k].active) continue;
    if (s_jobs[k].prio >= 2 && s_jobs[k].roundsDone == 0 &&
        (int32_t)(now - s_jobs[k].dueAt) >= 0) return true;
  }
  return false;
}

static void runJobRound(int j)
{
  s_runningJob = j;
  Job &job = s_jobs[j];
  s_txPrio = job.prio;
  s_lastGrp = job.grp;   /* v1.3: scheduler group preference */
  size_t len = strlen(job.text);
  size_t budget = job.prefixed ? (MAX_TEXT - PART_PREFIX_RESERVE) : MAX_TEXT;
  /* v1.3: a job suspended by emergency preemption
   * resumes at the saved part and offset. */
  size_t pos = job.midRound ? job.nextPos : 0;
  int firstPart = job.midRound ? job.nextPart : 0;
  for (int i = firstPart; i < job.parts; i++) {
    size_t end = chunkEnd(job.text, len, pos, budget);
    uint8_t buf[MAX_PAYLOAD];
    size_t bl = 0;
    if (job.prefixed) {
      bl = (size_t)snprintf((char *)buf, sizeof(buf), "(%d/%d) ",
                            i + 1, (int)job.parts);
    }
    memcpy(buf + bl, job.text + pos, end - pos);
    bl += end - pos;
    bool ok;
    if (s_simMode) {
      /* v2.2 virtual check: everything runs, nothing is
       * transmitted or published */
      Serial.printf("[sim] would TX (%d/%d) len=%u id=%08lx\n",
                    i + 1, (int)job.parts, (unsigned)bl,
                    (unsigned long)job.ids[i]);
      logPrintf("sim", "would TX part %d/%d len=%u",
                i + 1, (int)job.parts, (unsigned)bl);
      ok = true;
    } else {
      ok = sendPart(buf, bl, job.ids[i]);
      if (!ok) {
        logPrintf("lora", "TX failed part %d/%d",
                  i + 1, (int)job.parts);
      }
    }
    /* v2.0: the same bytes also go to the MQTT broker,
       once, after the first LoRa transmission */
    if (ok && job.roundsDone == 0 && !s_simMode) mqttQueueLastPacket();
    pos = end;
    if (i + 1 < job.parts) {
      drainUartFor(300 + (esp_random() % 400));
      /* v1.3: emergency preemption at the part
       * boundary. The drain above may have decoded and
       * queued a fresh emergency report (an MT44, or an
       * MT43 emergency-earthquake / Rc=1 report); if so,
       * suspend this job here - the scheduler runs the
       * emergency job next, and this job resumes at the
       * saved part when it is picked again. */
      if (job.prio < 2 && emergencyPending(j)) {
        job.nextPart = (uint8_t)(i + 1);
        job.nextPos = pos;
        job.midRound = true;
        Serial.println("[job] preempted by emergency traffic; will resume");
        logLine("job", "preempted by emergency traffic");
        s_txPrio = 0;
        s_runningJob = -1;
        return;
      }
    }
  }
  job.nextPart = 0;
  job.nextPos = 0;
  job.midRound = false;
  job.roundsDone++;
  if (job.roundsDone < job.rounds) {
    job.dueAt = millis() + REPEAT_DELAY_MS;
  } else {
    job.active = false;
    s_jobsDone++;
    Serial.println("[job] done");
    logLine("job", "done");
  }
  s_txPrio = 0;
  s_runningJob = -1;
}

/* ---------------- sentence input, decoding, dedupe ----------------
 * The peer (DcReportReceiverUart) sends one $QZQSM
 * sentence per received L1S frame, duplicates included.
 * The stream is line based; only "$QZQSM," lines carry
 * frames. Everything else (the satellite status blocks,
 * the boot banner) is peer housekeeping, counted for
 * the link check. */

static char s_line[768];
static size_t s_lineLen = 0;

/* Frame and dedupe counters */
static uint32_t s_rxFrames = 0;      /* valid sentences decoded */
static uint32_t s_badSentences = 0;  /* checksum / format rejects */
static uint32_t s_dcxEmpty = 0;      /* MT44 null messages */
static unsigned long s_dup43 = 0;    /* duplicates suppressed */
static unsigned long s_dup44 = 0;
static unsigned int s_dupSinceSummary = 0;

/* Snapshot of the last forwarded report, for the status
 * heartbeat (in DcReportLoraTx this was parsed from the
 * peer's text; it is native now that decoding lives here) */
static int s_lastMt = 0;
static int s_lastRc = 0;
static int s_lastDc = 0;
static char s_lastClock[6] = "--:--";   /* reception HH:MM */
static uint32_t s_lastRxAtMs = 0;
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

/* ---- duplicate judgement ----
 * The keys and expiry windows are the ones
 * DcReportMonitorAllUart v1.5 used; they moved here
 * with the control role. A frame whose key matches a
 * recorded one within its window is a duplicate: it is
 * counted, refreshes the re-send store, and is never
 * forwarded. Only new reports are forwarded. */
#define HISTORY_COUNT 48
#define MT43_KEY_LEN 28
#define MT44_KEY_LEN 27
static uint8_t s_mt43_history[HISTORY_COUNT][MT43_KEY_LEN];
static int s_mt43_index = 0;
static uint32_t s_mt43_histSec[HISTORY_COUNT];
static uint8_t s_mt44_history[HISTORY_COUNT][MT44_KEY_LEN];
static int s_mt44_index = 0;
static uint32_t s_mt44_histSec[HISTORY_COUNT];

/* How long a recorded MT43 report stays a duplicate, per
 * category (seconds from first reception): the windows
 * from the DC Report application note's distribution-end
 * conditions, as on the Spresense before. */
static uint32_t mt43ExpirySec(int dc)
{
  switch (dc) {
    case 1: return 300;        /* EEW: 5 min after first reception */
    case 2:
    case 3: return 7200;       /* epicentre / intensity: 2 h */
    case 12: return 10800;     /* typhoon: 3 h */
    default: return 86400;     /* everything else: 24 h */
  }
}

/* ---- scheduled re-send store ----
 * The forwarded text of each new report, kept with its
 * dedupe key. At the heartbeat hours, entries whose
 * duplicates are still arriving (last seen within
 * RESEND_ACTIVE_SEC) are transmitted once more: a
 * warning that continues to be issued is re-sent at
 * the scheduled hours for as long as its duplicate
 * judgement keeps firing (YNGMT's rule, 2026-12-01).
 * No persistence is needed across a XIAO reboot: the
 * peer keeps sending every frame, so the history and
 * the store rebuild from the stream within one
 * rotation. */
#define RESEND_COUNT 12
#define RESEND_TEXT_MAX 2176
#define RESEND_ACTIVE_SEC 900
struct ResendEntry {
  uint8_t key[MT43_KEY_LEN];
  uint8_t keyLen;              /* 0 = empty slot */
  uint8_t mt;
  uint8_t prio;
  uint8_t dc;                  /* v1.3: category (MT43) or type (MT44) */
  uint32_t firstSeq;           /* v1.3: first-seen order in the store */
  uint32_t lastSeenSec;
  char text[RESEND_TEXT_MAX];
};
static ResendEntry s_resend[RESEND_COUNT];
static uint8_t s_resendIdx = 0;
static uint32_t s_resendCtr = 0;   /* v1.3: first-seen counter */

/* ---- dedupe keys: ported verbatim from
 * DcReportMonitorAllUart v1.5 ---- */

/* MT43 key (28 bytes): the message from MT (bit 8) to
 * the end of the data part. The last 4 bits of the data
 * field (message bits 222-225) are NOT content: field
 * finding 2026-12-01 showed they are a per-transmission
 * counter (they incremented on every retransmission of
 * the same report), and with them in the key no
 * retransmission ever matched, which disabled duplicate
 * suppression in the field. They are masked out here. */
static void makeMt43Key(const uint8_t *sf, uint8_t *key)
{
  memcpy(key, sf + 1, 27);
  key[26] &= 0xFC;  /* sf[27]: keep bits 216-221, drop the
                       counter's top 2 bits (222-223) */
  key[27] = 0;      /* sf[28]: its top 2 bits (224-225)
                       are the counter's bottom 2 bits;
                       the rest of sf[28] is CRC */
}

/* MT44 key (27 bytes): "MT and CAMF through EM must
 * match" (IS-QZSS-DCX-004 p.63). SD is excluded (it
 * identifies the sending organisation, not the
 * content). */
static void makeMt44Key(const uint8_t *sf, uint8_t *key)
{
  memcpy(key, sf + 1, 27);
  key[0] &= 0xFC;   /* sf[1]: keep MT, drop the top of SD */
  key[1] = 0;       /* sf[2]: the rest of SD */
  key[26] &= 0xF0;  /* sf[27]: keep the EM tail, drop Reserved */
}

/* Capture stream for the DCX summary printer, which
 * writes to a Stream& like the Spresense monitor did. */
class CaptureStream : public Stream {
public:
  char buf[1200];
  size_t len = 0;
  bool overflow = false;
  virtual size_t write(uint8_t c)
  {
    if (len < sizeof(buf) - 1) buf[len++] = (char)c;
    else overflow = true;
    return 1;
  }
  virtual int available() { return 0; }
  virtual int read() { return -1; }
  virtual int peek() { return -1; }
  virtual void flush() {}
  void finish() { buf[len] = '\0'; }
};

/* Append a decoded body to the assembled text, dropping
 * blank lines: the old chain dropped them at capture so
 * no LoRa airtime was spent on empty lines (v2.1), and
 * the forwarded text keeps that shape. Returns the new
 * length; dst stays NUL-terminated. */
static size_t appendBodyNoBlanks(char *dst, size_t cap, size_t pos,
                                 const char *body)
{
  const char *p = body;
  while (*p) {
    const char *nl = strchr(p, '\n');
    size_t linelen = nl ? (size_t)(nl - p) : strlen(p);
    bool blank = true;
    for (size_t i = 0; i < linelen; i++) {
      if (p[i] != ' ' && p[i] != '\t' && p[i] != '\r') {
        blank = false;
        break;
      }
    }
    if (!blank) {
      if (pos + linelen + 1 >= cap) break;   /* defensive truncation */
      memcpy(dst + pos, p, linelen);
      pos += linelen;
      dst[pos++] = '\n';
    }
    if (!nl) break;
    p = nl + 1;
  }
  dst[pos] = '\0';
  return pos;
}

static void storeResend(const uint8_t *key, uint8_t keyLen, int mt,
                        uint8_t prio, const char *text, int dc)
{
  int slot = -1;
  for (int i = 0; i < RESEND_COUNT; i++) {
    if (s_resend[i].keyLen == keyLen &&
        memcmp(s_resend[i].key, key, keyLen) == 0) {
      slot = i;
      break;
    }
  }
  bool fresh = (slot < 0);
  if (fresh) {
    slot = s_resendIdx;
    s_resendIdx = (s_resendIdx + 1) % RESEND_COUNT;
  }
  ResendEntry &e = s_resend[slot];
  memcpy(e.key, key, keyLen);
  e.keyLen = keyLen;
  e.mt = (uint8_t)mt;
  e.prio = prio;
  e.dc = (uint8_t)dc;
  /* v1.3: a report keeps the first-seen order of its
   * first arrival; a revision is a new key and gets a
   * new order, as it should. */
  if (fresh) e.firstSeq = ++s_resendCtr;
  e.lastSeenSec = millis() / 1000;
  strncpy(e.text, text, sizeof(e.text) - 1);
  e.text[sizeof(e.text) - 1] = '\0';
}

static void touchResend(const uint8_t *key, uint8_t keyLen,
                        uint32_t nowSec)
{
  for (int i = 0; i < RESEND_COUNT; i++) {
    if (s_resend[i].keyLen == keyLen &&
        memcmp(s_resend[i].key, key, keyLen) == 0) {
      s_resend[i].lastSeenSec = nowSec;
      return;
    }
  }
}

/* ---- v1.3 event grouping ----
 * Reports of one event are transmitted adjacently
 * (the JPEQ unified-queue idea, applied to this
 * station's job queue). The families follow the MT43
 * categories: 1 = the earthquake family (DC 1-4:
 * emergency earthquake report, hypocentre, intensity,
 * Nankai Trough), 2 = the tsunami family (DC 5-6).
 * Anything else, and every MT44, stands alone. A new
 * report joins the open group when it has the same MT
 * and family as the previous grouped report and
 * arrives within GROUP_WINDOW_MS of it: one event's
 * reports arrive in one burst of frames seconds
 * apart, while unrelated reports of the same family
 * are normally far apart in time. A group id is the
 * enqueue sequence number of the group's first job,
 * so group ids order like arrivals. */
#define GROUP_WINDOW_MS 30000
static uint32_t s_grpCur = 0;      /* the open group, 0 = none */
static int s_grpMt = 0;
static int s_grpFam = 0;
static uint32_t s_grpAtMs = 0;

static int dcFamily(int mt, int dc)
{
  if (mt != 43) return 0;
  if (dc >= 1 && dc <= 4) return 1;
  if (dc == 5 || dc == 6) return 2;
  return 0;
}

/* The group id for a newly forwarded report (0 = the
 * job stands alone). Does not commit anything: if the
 * enqueue then fails, no group state may be left
 * behind pointing at a sequence number an unrelated
 * job is about to take. Call groupCommit after a
 * successful enqueue. */
static uint32_t groupForNew(int mt, int dc)
{
  int fam = dcFamily(mt, dc);
  if (fam == 0) return 0;
  uint32_t now = millis();
  if (s_grpCur != 0 && mt == s_grpMt && fam == s_grpFam &&
      (uint32_t)(now - s_grpAtMs) <= GROUP_WINDOW_MS) {
    return s_grpCur;
  }
  /* a new group: the job enqueued next takes sequence
   * number s_jobSeq + 1, and that names the group */
  return s_jobSeq + 1;
}

/* Open (or refresh) the group a report was just
 * queued into. */
static void groupCommit(int mt, int dc, uint32_t grp)
{
  int fam = dcFamily(mt, dc);
  if (fam == 0 || grp == 0) return;
  s_grpCur = grp;
  s_grpMt = mt;
  s_grpFam = fam;
  s_grpAtMs = millis();
}

/* Re-send the stored reports that are still being
 * broadcast. Called at the heartbeat hours and by the
 * USB command "resend". The re-sent text carries a
 * marker line after its first line, so readers can tell
 * it apart from the first transmission. */
static int queueResends()
{
  uint32_t nowSec = millis() / 1000;
  /* v1.3: queue in the order the reports were first
   * received (highest priority first), not in store
   * slot order, and keep one event's reports adjacent:
   * consecutive entries of the same family share a
   * group id. */
  int order[RESEND_COUNT];
  int n = 0;
  for (int i = 0; i < RESEND_COUNT; i++) {
    if (s_resend[i].keyLen == 0) continue;
    if (nowSec - s_resend[i].lastSeenSec > RESEND_ACTIVE_SEC) continue;
    order[n++] = i;
  }
  /* insertion sort by (prio desc, firstSeq asc) */
  for (int a = 1; a < n; a++) {
    int v = order[a];
    int b = a - 1;
    while (b >= 0 &&
           (s_resend[order[b]].prio < s_resend[v].prio ||
            (s_resend[order[b]].prio == s_resend[v].prio &&
             s_resend[order[b]].firstSeq > s_resend[v].firstSeq))) {
      order[b + 1] = order[b];
      b--;
    }
    order[b + 1] = v;
  }
  int count = 0;
  uint32_t runGrp = 0;
  int runFam = 0;
  for (int a = 0; a < n; a++) {
    ResendEntry &e = s_resend[order[a]];
    int fam = dcFamily(e.mt, e.dc);
    uint32_t grp = 0;
    if (fam != 0 && fam == runFam) {
      grp = runGrp;
    } else {
      runFam = fam;
      runGrp = 0;
      if (fam != 0) {
        /* the first job of this run is enqueued next;
         * its sequence number names the group */
        runGrp = s_jobSeq + 1;
        grp = runGrp;
      }
    }
    static char text[RESEND_TEXT_MAX + 32];   /* static: stack safety */
    const char *nl = strchr(e.text, '\n');
    size_t head = nl ? (size_t)(nl - e.text) + 1 : strlen(e.text);
    const char *marker = "（定時再送）\n";
    size_t ml = strlen(marker);
    size_t rest = strlen(e.text) - head;
    if (head + ml + rest >= sizeof(text)) continue;   /* cannot happen */
    memcpy(text, e.text, head);
    memcpy(text + head, marker, ml);
    memcpy(text + head + ml, e.text + head, rest);
    size_t total = head + ml + rest;
    text[total] = '\0';
    if (enqueueJobR(text, total, e.prio, 1, grp)) count++;
  }
  if (count > 0) {
    Serial.printf("[resend] %d report(s) re-queued\n", count);
    logPrintf("resend", "%d report(s) re-queued", count);
  }
  return count;
}

/* Forward one newly decoded report: log it, queue it,
 * snapshot it for the heartbeat, store it for the
 * scheduled re-send, and ring the alarm for priority
 * traffic (the v2.0 rules, unchanged). Returns true only
 * when the report was queued; the caller records the
 * dedupe history on true, so a queue-full drop is
 * retried when the satellite repeats the frame (v1.1). */
static bool forwardNew(int mt, uint8_t prio, const char *text,
                       size_t len, const uint8_t *key, uint8_t keyLen,
                       int rc, int dc)
{
  Serial.printf("[rx] new report mt=%d rc=%d dc=%d: %u bytes\n",
                mt, rc, dc, (unsigned)len);
  logPrintf("rx", "new mt=%d rc=%d dc=%d %u bytes",
            mt, rc, dc, (unsigned)len);
  uint32_t grp = groupForNew(mt, dc);
  if (!enqueueJobG(text, len, prio, grp)) {
    logLine("job", "dropped: queue full");
    return false;
  }
  groupCommit(mt, dc, grp);
  s_lastMt = mt;
  s_lastRc = rc;
  s_lastDc = dc;
  {
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
    snprintf(s_lastClock, sizeof(s_lastClock), "%02d:%02d",
             tmv.tm_hour, tmv.tm_min);
  }
  s_lastRxAtMs = millis();
  storeResend(key, keyLen, mt, prio, text, dc);
  if (prio >= 1) {
    alarmOn(ALARM_ON_MS);
    Serial.printf("[alarm] ON (mt=%d rc=%d)\n", mt, rc);
  }
  return true;
}

/* Count a duplicate; every 100 duplicates, one summary
 * line goes to the monitor and the flash log (the peer
 * sends a frame every 4 s, so per-duplicate lines would
 * flood both). */
static void noteDuplicate()
{
  if (++s_dupSinceSummary >= 100) {
    s_dupSinceSummary = 0;
    Serial.printf("[dup] suppressed x100 supp43=%lu supp44=%lu\n",
                  (unsigned long)s_dup43, (unsigned long)s_dup44);
    logPrintf("dup", "suppressed x100 supp43=%lu supp44=%lu",
              (unsigned long)s_dup43, (unsigned long)s_dup44);
  }
}

static void processFrame43(const uint8_t *sf)
{
  int dc = (sf[2] >> 3) & 0x0F;
  int rc = ((sf[1] & 0x03) << 1) | (sf[2] >> 7);
  uint8_t key[MT43_KEY_LEN];
  makeMt43Key(sf, key);
  uint32_t nowSec = millis() / 1000;
  if (!s_allMode) {
    for (int i = 0; i < HISTORY_COUNT; i++) {
      if (memcmp(s_mt43_history[i], key, MT43_KEY_LEN) == 0 &&
          nowSec - s_mt43_histSec[i] <= mt43ExpirySec(dc)) {
        s_dup43++;
        touchResend(key, MT43_KEY_LEN, nowSec);
        noteDuplicate();
        return;
      }
    }
  }
  /* New report: decode and assemble the forwarded text.
   * The first line is the reception time (NTP, JST) and
   * the report's own attributes - the same first line
   * the old chain forwarded. Before NTP sync the clock
   * reads 1970 + uptime, as the old chain's did before
   * its GNSS fix. */
  time_t t = time(nullptr);
  struct tm tmv;
  localtime_r(&t, &tmv);
  /* static: the decoder object and the assembly buffer
   * are several KB - too big for the loop task's stack.
   * Input processing is single-threaded, so one shared
   * instance is safe. */
  static QZQSM report;
  report.SetYear(tmv.tm_year + 1900);
  report.Decode(sf);
  const char *body = report.GetReport();
  static char text[RESEND_TEXT_MAX];
  int hl = snprintf(text, sizeof(text),
                    "%04d/%02d/%02d %02d:%02d:%02d MT=43 RC=%d DC=%d\n",
                    tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                    tmv.tm_hour, tmv.tm_min, tmv.tm_sec, rc, dc);
  if (hl < 0 || (size_t)hl >= sizeof(text)) return;   /* cannot happen */
  size_t len = appendBodyNoBlanks(text, sizeof(text),
                                  (size_t)hl, body);
  /* v1.3: DC=1 (the emergency earthquake report) is
   * priority 2 in its own right, so it preempts like
   * an MT44 alert even if its Rc were not 1. */
  uint8_t prio = (rc == 1 || dc == 1) ? 2 : (rc == 2) ? 1 : 0;
  if (forwardNew(43, prio, text, len, key, MT43_KEY_LEN, rc, dc) &&
      !s_allMode) {
    /* v1.1: the history is written only after the report
     * was queued (see forwardNew). */
    memcpy(s_mt43_history[s_mt43_index], key, MT43_KEY_LEN);
    s_mt43_histSec[s_mt43_index] = nowSec;
    s_mt43_index = (s_mt43_index + 1) % HISTORY_COUNT;
  }
}

static void processFrame44(const uint8_t *sf)
{
  static DCXDecoder dec;   /* static: see processFrame43 */
  dec.decode((uint8_t *)sf);
  int type = dec.r.dcx_msg_type;
  if (type == DCX_MSG_NULL) {
    s_dcxEmpty++;
    return;
  }
  uint8_t key[MT44_KEY_LEN];
  makeMt44Key(sf, key);
  uint32_t nowSec = millis() / 1000;
  if (!s_allMode) {
    for (int i = 0; i < HISTORY_COUNT; i++) {
      if (memcmp(s_mt44_history[i], key, MT44_KEY_LEN) == 0 &&
          nowSec - s_mt44_histSec[i] <= 86400UL) {
        s_dup44++;
        touchResend(key, MT44_KEY_LEN, nowSec);
        noteDuplicate();
        return;
      }
    }
  }
  static CaptureStream cap;   /* static: see processFrame43 */
  cap.len = 0;
  cap.overflow = false;
  dec.printSummary(cap, dec.r);
  cap.finish();
  if (cap.overflow) {
    Serial.println("[rx] DCX summary overflowed the capture buffer");
    logLine("rx", "DCX summary overflow");
  }
  time_t t = time(nullptr);
  struct tm tmv;
  localtime_r(&t, &tmv);
  static char text[RESEND_TEXT_MAX];   /* static: see processFrame43 */
  int hl = snprintf(text, sizeof(text),
                    "%04d/%02d/%02d %02d:%02d:%02d MT=44\n",
                    tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                    tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  if (hl < 0 || (size_t)hl >= sizeof(text)) return;   /* cannot happen */
  size_t len = appendBodyNoBlanks(text, sizeof(text),
                                  (size_t)hl, cap.buf);
  if (forwardNew(44, 2, text, len, key, MT44_KEY_LEN, 0, type) &&
      !s_allMode) {
    /* v1.1: history after a successful queue, as in MT43. */
    memcpy(s_mt44_history[s_mt44_index], key, MT44_KEY_LEN);
    s_mt44_histSec[s_mt44_index] = nowSec;
    s_mt44_index = (s_mt44_index + 1) % HISTORY_COUNT;
  }
}

static void processFrame(const uint8_t *sf)
{
  int mt = (sf[1] >> 2) & 0x3F;
  if (mt == 43) {
    processFrame43(sf);
  } else if (mt == 44) {
    processFrame44(sf);
  }
  /* Other MT (63 null etc.): the sentence itself is the
   * link heartbeat; there is nothing to decode or
   * forward. */
}

static int hexVal(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

/* Parse one "$QZQSM,<id>,<63 hex>*<cs>" line: verify
 * the XOR checksum, rebuild the 250-bit message
 * (sf[0..31]; the last hex digit carries message bits
 * 248-249 in its top two bits) and process the frame.
 * Bad sentences are counted, never processed: the UART
 * stream must not be able to inject a false report. */
static void parseSentence(const char *line)
{
  const char *star = strchr(line, '*');
  if (!star || star[1] == '\0' || star[2] == '\0') {
    s_badSentences++;
    return;
  }
  int csHi = hexVal(star[1]);
  int csLo = hexVal(star[2]);
  if (csHi < 0 || csLo < 0) {
    s_badSentences++;
    return;
  }
  uint8_t cs = 0;
  for (const char *p = line + 1; p < star; p++) cs ^= (uint8_t)*p;
  if (cs != (uint8_t)((csHi << 4) | csLo)) {
    s_badSentences++;
    logLine("rx", "bad $QZQSM checksum, sentence dropped");
    return;
  }
  const char *comma = strchr(line + 7, ',');
  if (!comma) {
    s_badSentences++;
    return;
  }
  const char *p = comma + 1;
  uint8_t sf[32];
  memset(sf, 0, sizeof(sf));
  for (int i = 0; i < 63; i++) {
    int v = hexVal(p[i]);
    if (v < 0) {
      s_badSentences++;
      return;
    }
    if (i < 62) {
      if (i % 2 == 0) sf[i / 2] = (uint8_t)(v << 4);
      else sf[i / 2] |= (uint8_t)v;
    } else {
      sf[31] = (uint8_t)(v << 4);
    }
  }
  s_rxFrames++;
  processFrame(sf);
}

static void handleLine(const char *line)
{
  /* link check bookkeeping: heartbeat signs in the stream */
  if (strncmp(line, "--------", 8) == 0) {
    s_statusBlocks++;
    s_lastStatusMs = millis();
  }
  if (strncmp(line, "DcReportReceiverUart", 20) == 0) {
    s_peerBoots++;
    s_lastBannerMs = millis();
  }
  if (strncmp(line, "$QZQSM,", 7) == 0) {
    parseSentence(line);
  }
  /* Everything else is peer housekeeping printed for the
   * human monitor (status block contents, command
   * replies); the control module does not act on it. */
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
    logLine("link", "UP: receiving data from Spresense");
  } else if (!up && s_linkUp) {
    s_linkUp = false;
    Serial.println("[link] DOWN: no data from Spresense for 11 min");
    logLine("link", "DOWN: no data from Spresense for 11 min");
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
static uint32_t s_wifiDeadline = 0;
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
    logLine("mqtt", "outbox full, envelope dropped");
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
/* v1.2: set once configTime() has applied the JST
 * timezone (in mqttService, right where configTime is
 * called). The heartbeat's wall-clock schedule is armed
 * only after this, because the RTC keeps the epoch
 * across reboots and a slot computed before the
 * timezone is set would be read in UTC. */
static bool s_tzReady = false;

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
    /* v2.3: let ONE attempt run to its outcome. Restart
     * only on a definitive failure status, or after a
     * full 60 s, and reset the driver first (see the
     * v2.3 header note for the lockout this fixes). */
    wl_status_t st = WiFi.status();
    bool failed = (st == WL_CONNECT_FAILED ||
                   st == WL_NO_SSID_AVAIL);
    if (!s_wifiStarted || failed ||
        (int32_t)(now - s_wifiDeadline) >= 0) {
      WiFi.disconnect();
      WiFi.mode(WIFI_STA);
      WiFi.begin(WIFI_SSID, WIFI_PASS);
      s_wifiStarted = true;
      s_wifiDeadline = now + 60000;
      Serial.println("[mqtt] WiFi connecting...");
    }
    return;
  }
  if (!s_otaStarted) {
    otaBegin();
    /* v2.2: wall clock (JST) for the flash log timestamps */
    configTime(9 * 3600, 0, "ntp.nict.jp", "pool.ntp.org");
    s_tzReady = true;   /* v1.2: heartbeat slots are JST from here on */
  }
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

/* v2.2: flash log dump and counters */
static void printLogDump()
{
  if (!s_logReady) {
    Serial.println("[log] not available");
    return;
  }
  /* v1.2: dump the previous generation first, then the
   * current file, oldest to newest. The closing
   * "[log] end" line is unchanged (the PC-side log
   * capture waits for it). */
  bool any = false;
  const char *paths[2] = { LOG_OLD_PATH, LOG_PATH };
  const char *names[2] = { "previous generation", "current" };
  for (int i = 0; i < 2; i++) {
    File f = LittleFS.open(paths[i], "r");
    if (!f) continue;
    any = true;
    Serial.printf("[log] %s: %u bytes\n", names[i],
                  (unsigned)f.size());
    uint8_t buf[256];
    while (f.available()) {
      int n = f.read(buf, sizeof(buf));
      if (n > 0) Serial.write(buf, (size_t)n);
    }
    f.close();
  }
  if (!any) {
    Serial.println("[log] empty");
    return;
  }
  Serial.println("[log] end");
}

static void printStat()
{
  Serial.printf("[stat] sim=%s all=%s rxFrames=%lu bad=%lu "
                "dup43=%lu dup44=%lu dcxEmpty=%lu\n",
                s_simMode ? "on" : "off", s_allMode ? "on" : "off",
                (unsigned long)s_rxFrames,
                (unsigned long)s_badSentences,
                (unsigned long)s_dup43,
                (unsigned long)s_dup44,
                (unsigned long)s_dcxEmpty);
  Serial.printf("[stat] mqttPub=%lu mqttDrop=%lu hbSent=%lu\n",
                (unsigned long)s_mqttPublished,
                (unsigned long)s_mqttDropped,
                (unsigned long)s_hbSent);
  Serial.printf("[stat] nodeinfo sent %d\n", s_nodeInfoSent);
  {
    uint32_t nowSec = millis() / 1000;
    int stored = 0, active = 0;
    for (int i = 0; i < RESEND_COUNT; i++) {
      if (s_resend[i].keyLen == 0) continue;
      stored++;
      if (nowSec - s_resend[i].lastSeenSec <= RESEND_ACTIVE_SEC) active++;
    }
    Serial.printf("[stat] resend store: %d report(s), %d still broadcast\n",
                  stored, active);
  }
  if (s_logReady) {
    /* v1.2: current + previous generation */
    unsigned total = 0;
    const char *paths[2] = { LOG_OLD_PATH, LOG_PATH };
    for (int i = 0; i < 2; i++) {
      File f = LittleFS.open(paths[i], "r");
      if (f) {
        total += (unsigned)f.size();
        f.close();
      }
    }
    Serial.printf("[stat] log size: %u bytes\n", total);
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

/* ---------------- status heartbeat (v2.6) ----------------
 * One short status packet at 00, 06, 09, 12, 15, 18 and
 * 21 JST, even when nothing has changed: during
 * unattended operation a quiet station and a dead one
 * look exactly alike without it. The packet goes through
 * the normal job queue at the lowest priority with a
 * single round, so it reaches both LoRa and MQTT, never
 * rings the alarm, and yields to any real report. The
 * wall-clock schedule needs the NTP-synced clock (Wi-Fi);
 * until the clock is valid and the JST timezone has been
 * set by configTime() (v1.2) - and on stations that never
 * get Wi-Fi - the fallback is every 3 h of uptime. A
 * 30-minute minimum gap keeps the two schedules from
 * piling onto each other around a mode switch. */
static const uint8_t HB_HOURS[] = { 0, 6, 9, 12, 15, 18, 21 };
static time_t s_hbNextDue = 0;
static uint32_t s_hbNextMs = 0;
static uint32_t s_hbLastSentMs = 0;

static time_t hbNextSlot(time_t now)
{
  struct tm tmv;
  localtime_r(&now, &tmv);
  for (int add = 0; add <= 1; add++) {
    for (size_t i = 0; i < sizeof(HB_HOURS); i++) {
      struct tm cand = tmv;
      cand.tm_mday += add;
      cand.tm_hour = HB_HOURS[i];
      cand.tm_min = 0;
      cand.tm_sec = 0;
      time_t ct = mktime(&cand);   /* normalises day overflow */
      if (ct > now) return ct;
    }
  }
  return now + 3 * 3600;   /* unreachable */
}

static void sendHeartbeat()
{
  char clockBuf[24];
  time_t t = time(nullptr);
  if (t > 1700000000) {
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(clockBuf, sizeof(clockBuf), "%m/%d %H:%M", &tmv);
  } else {
    snprintf(clockBuf, sizeof(clockBuf), "up %lu s",
             (unsigned long)(millis() / 1000));
  }
  unsigned long upMin = (unsigned long)(millis() / 60000UL);
  char last[64];
  if (s_lastRxAtMs != 0) {
    snprintf(last, sizeof(last), "最終通報 %s MT%d RC%d DC%d",
             s_lastClock, s_lastMt, s_lastRc, s_lastDc);
  } else {
    snprintf(last, sizeof(last), "最終通報 なし");
  }
  char msg[256];
  int n = snprintf(msg, sizeof(msg),
                   "DCR STATUS %s 稼働 %lu時間%02lu分 LINK %s %s "
                   "抑制43 %lu 抑制44 %lu 送信 %lu MQTT %lu 落 %lu",
                   clockBuf, upMin / 60, upMin % 60,
                   s_linkUp ? "UP" : "DOWN", last,
                   (unsigned long)s_dup43, (unsigned long)s_dup44,
                   s_jobsDone,
                   (unsigned long)s_mqttPublished,
                   (unsigned long)s_mqttDropped);
  if (n <= 0) return;
  if (enqueueJobR(msg, (size_t)n, 0, 1, 0)) {
    s_hbSent++;
    s_hbLastSentMs = millis();
    Serial.printf("[hb] status queued (%d bytes)\n", n);
    logLine("hb", msg);
  } else {
    Serial.println("[hb] skipped: queue full");
    logLine("hb", "skipped: queue full");
  }
  /* The scheduled hours also re-send the reports that
   * are still being broadcast (for as long as their
   * duplicates keep arriving) */
  queueResends();
}

static void heartbeatService()
{
  time_t now = time(nullptr);
  /* v1.2: the wall-clock branch also requires s_tzReady.
   * The RTC keeps the epoch across an OTA reboot, so
   * "now" can look valid while localtime_r still reads
   * it in UTC; a slot armed then fires at a wrong JST
   * hour (observed: 03:00 JST after a 02:53 reboot).
   * Until configTime() has set JST, the 3 h uptime
   * fallback below runs, as documented in the header. */
  if (now > 1700000000 && s_tzReady) {
    if (s_hbNextDue == 0) s_hbNextDue = hbNextSlot(now);
    if (now >= s_hbNextDue) {
      if (s_hbLastSentMs == 0 ||
          (uint32_t)(millis() - s_hbLastSentMs) >= 30UL * 60UL * 1000UL) {
        sendHeartbeat();
      }
      s_hbNextDue = hbNextSlot(now);
    }
  } else {
    if (s_hbNextMs == 0) s_hbNextMs = millis() + 3UL * 3600UL * 1000UL;
    if ((int32_t)(millis() - s_hbNextMs) >= 0) {
      sendHeartbeat();
      s_hbNextMs = millis() + 3UL * 3600UL * 1000UL;
    }
  }
}

/* ---------------- node identity (v2.7) ----------------
 * A real Meshtastic node announces itself with a NodeInfo
 * packet (portnum NODEINFO_APP, payload = User protobuf);
 * receivers file the name under the sender's node number.
 * This station does the same: after boot it broadcasts
 * three times (10 min apart, so late-joining receivers
 * and a late Wi-Fi connection are covered), then every
 * 3 h. Sends never collide with a report job: while any
 * job is active the send is deferred by 30 s. In sim
 * mode nothing is transmitted or published. */

static size_t buildUserProto(uint8_t *out, size_t cap)
{
  char id[12];
  int idLen = snprintf(id, sizeof(id), "!%08lx",
                       (unsigned long)s_nodeNum);
  size_t lnLen = strlen(NODE_LONG_NAME);
  size_t snLen = strlen(NODE_SHORT_NAME);
  size_t need = (2 + (size_t)idLen) + (2 + lnLen) + (2 + snLen)
              + (2 + 6) + 2;
  if (need > cap) return 0;
  size_t n = 0;
  out[n++] = 0x0A;              /* field 1: id */
  out[n++] = (uint8_t)idLen;
  memcpy(out + n, id, (size_t)idLen); n += (size_t)idLen;
  out[n++] = 0x12;              /* field 2: long_name */
  out[n++] = (uint8_t)lnLen;
  memcpy(out + n, NODE_LONG_NAME, lnLen); n += lnLen;
  out[n++] = 0x1A;              /* field 3: short_name */
  out[n++] = (uint8_t)snLen;
  memcpy(out + n, NODE_SHORT_NAME, snLen); n += snLen;
  uint64_t mac = ESP.getEfuseMac();
  out[n++] = 0x22;              /* field 4: macaddr */
  out[n++] = 6;
  for (int i = 5; i >= 0; i--) out[n++] = (uint8_t)(mac >> (i * 8));
  out[n++] = 0x28;              /* field 5: hw_model */
  out[n++] = NODE_HW_MODEL;     /* 81: one varint byte */
  return n;
}

static void sendNodeInfo()
{
  uint8_t user[64];
  size_t un = buildUserProto(user, sizeof(user));
  if (un == 0) {
    Serial.println("[node] user proto build failed");
    return;
  }
  uint32_t id = esp_random();
  bool ok;
  if (s_simMode) {
    Serial.printf("[sim] would TX nodeinfo len=%u id=%08lx\n",
                  (unsigned)un, (unsigned long)id);
    logPrintf("sim", "would TX nodeinfo len=%u", (unsigned)un);
    ok = true;
  } else {
    ok = sendPartP(user, un, id, PORTNUM_NODEINFO);
    if (ok) mqttQueueLastPacket();
  }
  if (ok) {
    s_nodeInfoSent++;
    Serial.printf("[node] nodeinfo sent: %s (%s) !%08lx\n",
                  NODE_LONG_NAME, NODE_SHORT_NAME,
                  (unsigned long)s_nodeNum);
    logLine("node", "nodeinfo sent");
  } else {
    Serial.println("[node] nodeinfo TX failed");
    logLine("node", "nodeinfo TX failed");
  }
}

static void nodeInfoService()
{
  uint32_t now = millis();
  if (s_nodeInfoDueMs == 0) {
    s_nodeInfoDueMs = now + 60000UL;   /* first send 60 s after boot */
    return;
  }
  if ((int32_t)(now - s_nodeInfoDueMs) < 0) return;
  bool busy = (s_runningJob >= 0);
  for (int j = 0; j < JOB_COUNT && !busy; j++) {
    if (s_jobs[j].active) busy = true;
  }
  if (busy) {
    s_nodeInfoDueMs = now + 30000UL;   /* retry in 30 s */
    return;
  }
  sendNodeInfo();
  if (s_nodeInfoSent < 3) {
    s_nodeInfoDueMs = now + 600000UL;              /* boot phase */
  } else {
    s_nodeInfoDueMs = now + 3UL * 3600UL * 1000UL; /* every 3 h */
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
  pinMode(PIN_LED_TX, OUTPUT);
  digitalWrite(PIN_LED_TX, LOW);
  pinMode(PIN_LED_PRIO, OUTPUT);
  digitalWrite(PIN_LED_PRIO, LOW);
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
    Serial.printf("DcReportManagerTx: radio begin FAILED, state = %d\n", state);
    Serial.println("Check the B2B connection between XIAO and Wio-SX1262.");
    return;
  }
  radio.setDio2AsRfSwitch(true);
  radio.setCurrentLimit(140.0f);

  /* v2.2: flash log. If the partition scheme has no
   * filesystem, logging is disabled and everything else
   * works as before. */
  s_logReady = LittleFS.begin(true);

  Serial.println("DcReportManagerTx (Meshtastic-compatible TX)");
  Serial.printf("node = !%08lx, freq = 923.375 MHz, LongFast, "
                "channel DCR (hash 0x57)\n", (unsigned long)s_nodeNum);
  Serial.printf("name = %s (%s)\n", NODE_LONG_NAME, NODE_SHORT_NAME);
  Serial.println("Type 'test' on this monitor to send a test message.");
  Serial.println("Type 'all on' to forward every decoded frame (test mode, no dedupe).");
  Serial.println("Type 'resend' to re-send the still-broadcast reports now.");
  Serial.println("Type 'link' to check the Spresense link.");
  Serial.println("Type 'mqtt' for the direct MQTT uplink status.");
  Serial.println("OTA: with WIFI_SSID/PASS set, updates arrive over Wi-Fi (network port 'dcr-loratx').");
  Serial.println("Type 'alarmtest' to drive the alarm output (D1) for 3 s.");
  Serial.println("Type 'sim on' for a virtual check (no LoRa TX, no MQTT publish).");
  Serial.println("Type 'log' to dump the flash log, 'stat' for the counters.");
  Serial.println("Type 'hb' to send a status heartbeat now.");
  Serial.println("Type 'name' to show this node's name and broadcast it (NodeInfo).");
  if (s_logReady) {
    Serial.println("[log] flash log ready");
    logLine("boot", "DcReportManagerTx v1.3 start");
  } else {
    Serial.println("[log] flash log NOT available");
  }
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
  prioLedService();   /* v1.1: red priority LED */
  /* USB monitor command: "test" */
  static char usbLine[64];
  static size_t usbLen = 0;
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      usbLine[usbLen] = '\0';
      if (strcmp(usbLine, "test") == 0) {
        const char *msg = "TEST DcReportManagerTx DCR";
        enqueueJob(msg, strlen(msg), 0);
      } else if (strcmp(usbLine, "mqtt") == 0) {
        printMqttStatus();
      } else if (strcmp(usbLine, "alarmtest") == 0) {
        alarmOn(3000);
        Serial.println("[alarm] test: ON for 3 s");
      } else if (strcmp(usbLine, "all on") == 0) {
        s_allMode = true;
        Serial.println("[mode] all-forward ON: every MT43/MT44 frame, single send, no dedupe");
      } else if (strcmp(usbLine, "all off") == 0) {
        s_allMode = false;
        Serial.println("[mode] all-forward OFF: reports only");
      } else if (strcmp(usbLine, "all") == 0) {
        Serial.printf("[mode] all-forward = %s\n", s_allMode ? "on" : "off");
      } else if (strcmp(usbLine, "link") == 0) {
        printLinkStatus();
      } else if (strcmp(usbLine, "sim") == 0) {
        Serial.printf("[sim] mode = %s\n", s_simMode ? "on" : "off");
      } else if (strcmp(usbLine, "sim on") == 0) {
        s_simMode = true;
        Serial.println("[sim] ON: nothing will be transmitted or published");
        logLine("sim", "sim mode on");
      } else if (strcmp(usbLine, "sim off") == 0) {
        s_simMode = false;
        Serial.println("[sim] OFF: live transmission");
        logLine("sim", "sim mode off");
      } else if (strcmp(usbLine, "log") == 0) {
        printLogDump();
      } else if (strcmp(usbLine, "log clear") == 0) {
        if (s_logReady) {
          LittleFS.remove(LOG_PATH);
          LittleFS.remove(LOG_OLD_PATH);   /* v1.2: both generations */
          logLine("log", "cleared");
        }
        Serial.println("[log] cleared");
      } else if (strcmp(usbLine, "stat") == 0) {
        printStat();
      } else if (strcmp(usbLine, "hb") == 0) {
        sendHeartbeat();
      } else if (strcmp(usbLine, "resend") == 0) {
        if (queueResends() == 0) {
          Serial.println("[resend] no report is still being broadcast");
        }
      } else if (strcmp(usbLine, "name") == 0) {
        Serial.printf("[node] long = %s, short = %s, id = !%08lx\n",
                      NODE_LONG_NAME, NODE_SHORT_NAME,
                      (unsigned long)s_nodeNum);
        sendNodeInfo();
      }
      usbLen = 0;
    } else if (usbLen < sizeof(usbLine) - 1) {
      usbLine[usbLen++] = c;
    }
  }

  alarmService();
  mqttService();
  heartbeatService();
  nodeInfoService();
  if (s_otaStarted) ArduinoOTA.handle();

  /* v1.3 scheduling (the v2.0 priority rule, with a
   * deterministic grouping order): among the jobs that
   * are due, run the highest priority first; within a
   * priority, the group of the job run last goes first
   * (so one event's reports stay adjacent), then the
   * oldest group, and inside a group the enqueue order.
   * A job suspended by emergency preemption keeps its
   * group and sequence, so it resumes in place. */
  {
    uint32_t now = millis();
    int topPrio = -1;
    for (int j = 0; j < JOB_COUNT; j++) {
      if (!s_jobs[j].active ||
          (int32_t)(now - s_jobs[j].dueAt) < 0) continue;
      if ((int)s_jobs[j].prio > topPrio) topPrio = s_jobs[j].prio;
    }
    int best = -1;
    if (topPrio >= 0) {
      for (int pass = 0; pass < 2 && best < 0; pass++) {
        for (int j = 0; j < JOB_COUNT; j++) {
          if (!s_jobs[j].active || (int)s_jobs[j].prio != topPrio ||
              (int32_t)(now - s_jobs[j].dueAt) < 0) continue;
          /* pass 0: only the group run last; pass 1: all */
          if (pass == 0 && s_jobs[j].grp != s_lastGrp) continue;
          if (best < 0 ||
              s_jobs[j].grp < s_jobs[best].grp ||
              (s_jobs[j].grp == s_jobs[best].grp &&
               s_jobs[j].seq < s_jobs[best].seq)) {
            best = j;
          }
        }
      }
    }
    if (best >= 0) runJobRound(best);
  }
}
