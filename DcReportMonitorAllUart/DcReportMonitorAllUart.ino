/*
 * DcReportMonitorAllUart
 * QZSS L1S DC Report / DCX all-message monitor for Spresense,
 * with a Serial2 (UART) mirror of all monitor output.
 * Version 1.2 (2026-11-29).
 *
 * v1.2: QZQSM 1.4.0 is vendored into this sketch folder with a
 * local patch: decode_dc4() never assigned Is (Information
 * Serial Code), so a Nankai Trough report could print a stale
 * value. Fixed per IS-QZSS-DCR-017 (get_val(53, 4)).
 * See PATCH-NOTES.md. The installed QZQSM library is not used
 * by this sketch anymore.
 * First-compile fix: the Serial2 mirror block (Out) moved above
 * the print helpers that use it ('Out' was not declared).
 * On-device check fix: 'show' did not list the qzqsm item
 * (the item itself worked); added its group line.
 *
 * v1.1: duplicate suppression rebuilt on raw-message keys
 * (the same rework as DcReportMonitorAll v1.2).
 * A retransmission of the same report is bit-identical
 * except for the preamble byte and the CRC, so the key is
 * the full content range and ANY content change - even in
 * a field the printed text omits - counts as a new report.
 * The old MT43 check compared the formatted text
 * (QZQSM::operator==), which cannot see Rc, the Dc5/Dc6
 * arrival-date class, or Dc6 heights of 5-507 (printed as
 * an empty string), and could silently swallow an update.
 * The old MT44 key (bytes 1..25) missed the tail of the
 * Extended Message and included the SD field, whose
 * SDMT=1 status form made the same alert print twice;
 * the new MT44 key follows the duplication-check method
 * of IS-QZSS-DCX-004 (MT and CAMF..EM must match).
 *
 * Based on DcReportMonitor (QZQSM library sample), extended to
 * receive ALL messages (filtering is a downstream decision):
 *   MT43 -> QZQSM library (JMA disaster prevention information,
 *           all 12 categories; enabled by default in QZQSM.h)
 *   MT44 -> QZSSDCX library (DCX: J-ALERT / L-ALERT / local
 *           government / overseas organizations)
 *   other MT -> raw hex dump (nothing is dropped at reception)
 * Portions derived from the DcReportMonitor sample sketch of the
 * QZQSM library:
 *   Copyright (c) 2019, baggio63446333
 *   Licensed under the BSD 3-Clause License (see the LICENSE file
 *   in the QZQSM library). Redistribution must retain that notice.
 * The QZSSDCX library (MIT License, Copyright (c) 2024 Switch
 * Science) is used via its API; no code is copied from it.
 * Dedupe: raw-content keys over a 20-entry history for both
 *         MT43 and MT44 (see makeMt43Key / makeMt44Key below).
 *         Only a bit-identical retransmission is suppressed.
 * Reception and dedupe recording always run for everything.
 * Every display item below can be switched individually; the
 * switches gate only what is printed.
 * Serial2 mirror: everything printed to the USB monitor
 * is also sent to Serial2 (D0/D1, 115200 bps), so an external
 * receiver (XIAO ESP32S3 via a level shifter) sees the same
 * report stream. Command input stays on the USB Serial only;
 * the mirror is switched with the "serial2" command.
 *
 * ---------------- Serial commands ----------------
 * (Serial Monitor, newline ending; upper case is accepted)
 *   help                     this command list
 *   show                     list the mode and all item values
 *   status                   print the satellite / position
 *                            block once, on demand
 *   serial2                  show the Serial2 mirror state
 *   serial2 on | off         mirror all output to Serial2
 *                            (default on)
 *   satellites period        show the periodic block interval
 *   satellites period 300    set the interval (seconds)
 *   satellites period off    stop the periodic block
 *   mode <name>              apply a mode (table below)
 *   set <item> on | off      switch one item
 *   set report.format full | first | off
 *   set dcx.format summary | full | off
 *   categories all           all MT43 categories (default)
 *   categories only 1,5      only these MT43 categories
 *   categories add 5         add one category
 *   categories remove 5      remove one category
 *   priority all             all MT43 report classifications
 *   priority only regular    only these (maximum, priority,
 *                            regular, training; or 1,2,3,7)
 *   priority add training    add one classification
 *   priority remove training remove one classification
 *   dcxclass all             all DCX classes (default)
 *   dcxclass only jalert     only these DCX classes (lalert,
 *                            jalert, local, outside)
 *   dcxclass add lalert      add one class
 *   dcxclass remove lalert   remove one class
 *   <item>                   show one item's current value
 *
 * ---------------- Display items and modes ----------------
 * R=recommended D=disaster G=gnss J=jalert E=eew F=full M=min
 * (o = on, - = off; modes are applied with "mode <name>")
 *   item                  meaning                    R D G J E F M
 *   header                report header line         o o o o o o o
 *   raw                   raw hex (MT44, other MT)   - - o - - o -
 *   qzqsm                 $QZQSM sentence (v1.2)     - - - - - o -
 *   report.format         MT43: full/first/off       F F F - F F f
 *   report.categories     MT43 categories (above)    a a a a 1 a a
 *   report.priority       MT43 classifications       a a a a a a a
 *   dcx.format            MT44: summary/full/off     S S S S - F S
 *   dcx.classes           DCX classes (above)        a a a L a a a
 *   dcx.empty             print empty DCX messages   - - - - - o -
 *   dcx.emptycount        DCX empty count (periodic) o o o - - o -
 *   dcx.library           DCX A9-A11 guidance        - - - - - o -
 *   dcx.area              DCX A12-A16, Ex3-Ex7 area  - - - - - o -
 *   dcx.target            DCX Ex1, Ex8/Ex9 targets   - o - o - o -
 *   dcx.settings          DCX A17/A18, Ex2           - - - - - o -
 *   dcx.meta              DCX class, SD, Vn, raw A1-A8 - - - - - o -
 *   satellites.count      visible / used count       o o o - - o -
 *   satellites.systems    per-system counts          o - o - - o -
 *   satellites.list       per-satellite lines        o - o - - o -
 *   satellites.elevation  elevation in the list      o - o - - o -
 *   satellites.azimuth    azimuth in the list        o - o - - o -
 *   satellites.signal     C/N in the list            o - o - - o -
 *   position.time         time (JST, periodic block) - - o - - o -
 *   position.fix          fix mode and type          - - o - - o -
 *   position.used         satellites used            - - o - - o -
 *   position.latitude     latitude                   - - o - - o -
 *   position.longitude    longitude                  - - o - - o -
 *   position.altitude     altitude                   - - o - - o -
 *   position.velocity     velocity                   - - o - - o -
 *   position.direction    direction                  - - o - - o -
 *   position.dop          DOP values                 - - o - - o -
 *   position.data         position data exists       - - o - - o -
 * (F = full, f = first line, S = summary, a = all categories,
 *  1 = category 1 only, L = lalert + jalert only. The satellite
 *  and position blocks print at the mode's period
 *  (recommended and disaster 600 s, gnss and full 60 s) when
 *  at least one of their items is on; the period is changed
 *  with "satellites period", and "status" prints the block
 *  once on demand.
 *  dcx.library to dcx.meta add detail groups to the summary;
 *  with dcx.format full, printAll includes every field except
 *  SD, which only dcx.meta prints. Changing any item or the
 *  categories after a mode makes the mode "custom".)
 *
 * Modes: recommended = AI-recommended general set (default),
 *        disaster = reports first, target areas shown, quiet,
 *        gnss = satellite / position diagnostics,
 *        jalert = DCX only (J-ALERT / L-ALERT), no MT43,
 *        eew = Earthquake Early Warning only (category 1),
 *        full = everything on (complete output, for JPEQ),
 *        min = minimal (report first lines + DCX summary).
 * Aliases: rec, dis, gnss, jal, eew, full, min.
 *
 * MT43 categories (Dc codes, IS-QZSS-DCR-017): 1 EEW,
 *   2 Hypocenter, 3 Seismic Intensity, 4 Nankai Trough,
 *   5 Tsunami, 6 NW Pacific Tsunami, 8 Volcano, 9 Ash Fall,
 *   10 Weather, 11 Flood, 12 Typhoon, 14 Maritime
 *   (7 and 13 are unused).
 *
 * Required hardware:
 *   Sony SPRESENSE main board (CXD5602PWBMAIN1), built-in GNSS
 *   antenna; a data-capable micro-USB cable.
 * Required driver (Windows):
 *   Silicon Labs CP210x USB to UART Bridge driver
 *   (board appears as a COM port; COM13 on the dev PC).
 * Required Arduino environment:
 *   Board package: SPRESENSE (sonydevworld) 3.4.7
 *     Tools > Board > Spresense Boards > Spresense
 *     Bootloader must be written once via Spresense Firmware
 *     Updater before the first upload.
 *   Libraries (install via Library Manager):
 *     QZQSM   - QZSS DC Report decode library (by baggio63446333)
 *     QZSSDCX - QZSS DCX decode library (by Switch Science)
 *     GNSS, GNSSPositionData, RTC - bundled with the board package
 * Serial monitor: 115200 bps.
 * References: IS-QZSS-DCR-017 (MT43), IS-QZSS-DCX-004 (MT44/CAMF),
 *             IS-QZSS-L1S-009 (signal and common section).
 */

#include <Arduino.h>
#include <GNSS.h>
#include <GNSSPositionData.h>
#include "QZQSM.h"  // vendored + patched copy in this sketch folder (see PATCH-NOTES.md)
#include <QZSSDCX.h>
#include <RTC.h>

const int HISTORY_COUNT = 20;

/* Duplicate-suppression keys, built from the raw subframe
 * (v1.2). The 250-bit L1S message is: preamble (8 bits,
 * sf[0], cycles through three patterns), MT (6 bits), a
 * 212-bit data field, and a 24-bit CRC (IS-QZSS-L1S-009).
 * The key covers MT + data field and nothing else, so a
 * retransmission matches bit for bit while any content
 * change is a new report. */
const int MT43_KEY_LEN = 28;  /* sf[1..27] + top 2 bits of sf[28] */
const int MT44_KEY_LEN = 27;  /* sf[1..27], masked (see below) */
uint8_t s_mt43_history[HISTORY_COUNT][MT43_KEY_LEN];
int s_mt43_index = 0;
uint8_t s_mt44_history[HISTORY_COUNT][MT44_KEY_LEN];
int s_mt44_index = 0;
/* Reception time (millis()/1000) of each history entry */
uint32_t s_mt43_histSec[HISTORY_COUNT];
uint32_t s_mt44_histSec[HISTORY_COUNT];

/* How long a recorded MT43 report stays a duplicate, per
 * category (seconds from reception). Follows the
 * distribution-end conditions of the DC Report
 * application note: after the window, even bit-identical
 * bits are treated as a new report. */
static uint32_t mt43ExpirySec(int dc)
{
  switch (dc) {
    case 1: return 300;      /* EEW: 5 min */
    case 2:                  /* hypocenter */
    case 3: return 7200;     /* seismic intensity: 2 h */
    case 12: return 10800;   /* typhoon: 3 h */
    default: return 86400;   /* tsunami / maritime / others: 24 h */
  }
}

/* millis()/1000 of the last L1S frame of any type
 * (0 = none yet). MT63 null frames count: they prove the
 * satellite link is alive. */
static uint32_t s_lastFrameSec = 0;

/* ---------------- Serial2 output mirror ----------------
 * All monitor output goes through "Out", a tee stream that
 * writes to the USB Serial and, while s_serial2On is set, also
 * to Serial2 (D0 = RX, D1 = TX, 115200 bps). Serial2 is wired
 * to an external receiver (XIAO ESP32S3) through a level
 * shifter, because the Spresense main board UART is 1.8 V.
 * Command input stays on the USB Serial only.
 * (Defined before the print helpers below: they write to
 * Out, and C++ needs the declaration before first use.) */
static bool s_serial2On = true;

class TeeStream : public Stream {
public:
  virtual size_t write(uint8_t c)
  {
    Serial.write(c);
    if (s_serial2On) Serial2.write(c);
    return 1;
  }
  virtual int available() { return Serial.available(); }
  virtual int read() { return Serial.read(); }
  virtual int peek() { return Serial.peek(); }
  virtual void flush() { Serial.flush(); }
};
static TeeStream Out;

/* $QZQSM sentence (IS-QZSS-DCR-017 4.3), the standard
 * receiver output: "$QZQSM,<satellite id>,<63 hex>*<cs>".
 * The satellite ID is the low 6 bits of the PRN; only the
 * IDs in service (55, 56, 57, 58, 61) are emitted - any
 * other svid is not a PRN and the sentence is skipped
 * rather than faked. The 250-bit message plus two "00"
 * bits makes 252 bits = 63 hex digits; the checksum is
 * the XOR of everything between '$' and '*'. */
static void printQzqsmSentence(const uint8_t *sf, unsigned int svid)
{
  int id = svid & 0x3F;
  if (id != 55 && id != 56 && id != 57 && id != 58 && id != 61) return;
  static const char HEXD[] = "0123456789ABCDEF";
  char line[80];
  int n = snprintf(line, sizeof(line), "$QZQSM,%d,", id);
  int i;
  for (i = 0; i < 31; i++) {
    line[n++] = HEXD[(sf[i] >> 4) & 0xF];
    line[n++] = HEXD[sf[i] & 0xF];
  }
  line[n++] = HEXD[(sf[31] >> 4) & 0xC];  /* last 2 message bits + "00" */
  line[n] = 0;
  uint8_t cs = 0;
  for (i = 1; line[i]; i++) cs ^= (uint8_t)line[i];
  Out.print(line);
  Out.print('*');
  if (cs < 16) Out.print('0');
  Out.println(cs, HEX);
}

/* Reception-silence warning (v1.2): with any L1S satellite
 * tracked, some frame (MT63 at worst) arrives every few
 * seconds, so a long silence means the link is lost, not
 * that nothing is happening. Printed with the periodic /
 * on-demand blocks. */
static void printFrameWarning()
{
  if (s_lastFrameSec == 0) return;
  uint32_t silent = millis() / 1000 - s_lastFrameSec;
  if (silent > 900) {
    Out.print(">> WARNING: no L1S frame for ");
    Out.print(silent / 60);
    Out.println(" min (check antenna / sky view)");
  }
}

/* MT43: the data field holds no per-transmission values
 * (Vn in the report body is the format version, fixed at
 * 1), so the content range is used as it is. */
static void makeMt43Key(const uint8_t *sf, uint8_t *key)
{
  memcpy(key, sf + 1, 27);
  key[27] = sf[28] & 0xC0;   /* last 2 data bits; rest is CRC */
}

/* MT44: IS-QZSS-DCX-004 defines the duplication check as
 * "MT and CAMF..EM match". SD (satellite identification)
 * is excluded: about once a minute an SDMT=1 transmission
 * status replaces it for the very same alert. Reserved
 * bits and the CRC are not content. */
static void makeMt44Key(const uint8_t *sf, uint8_t *key)
{
  memcpy(key, sf + 1, 27);
  key[0] &= 0xFC;   /* sf[1]: keep MT, drop the top of SD */
  key[1] = 0;       /* sf[2]: the rest of SD */
  key[26] &= 0xF0;  /* sf[27]: keep the EM tail, drop Reserved */
}

/* Number of empty DCX messages received */
static unsigned long s_dcxEmptyCount = 0;

/* ---------------- Display items ---------------- */
enum ItemId {
  IT_HEADER, IT_RAW,
  IT_DCX_EMPTY, IT_DCX_EMPTYCOUNT, IT_DCX_LIBRARY, IT_DCX_AREA,
  IT_DCX_TARGET, IT_DCX_SETTINGS, IT_DCX_META,
  IT_SAT_COUNT, IT_SAT_SYSTEMS, IT_SAT_LIST, IT_SAT_ELEVATION,
  IT_SAT_AZIMUTH, IT_SAT_SIGNAL,
  IT_POS_TIME, IT_POS_FIX, IT_POS_USED, IT_POS_LATITUDE,
  IT_POS_LONGITUDE, IT_POS_ALTITUDE, IT_POS_VELOCITY,
  IT_POS_DIRECTION, IT_POS_DOP, IT_POS_DATA,
  IT_QZQSM,
  IT_COUNT
};
static const char *ITEM_NAME[IT_COUNT] = {
  "header", "raw",
  "dcx.empty", "dcx.emptycount", "dcx.library", "dcx.area",
  "dcx.target", "dcx.settings", "dcx.meta",
  "satellites.count", "satellites.systems", "satellites.list",
  "satellites.elevation", "satellites.azimuth", "satellites.signal",
  "position.time", "position.fix", "position.used",
  "position.latitude", "position.longitude", "position.altitude",
  "position.velocity", "position.direction", "position.dop",
  "position.data",
  "qzqsm"
};
/* Boot state = recommended mode */
static bool s_item[IT_COUNT] = {
  1, 0,
  0, 1, 0, 0,
  0, 0, 0,
  1, 1, 1, 1,
  1, 1,
  0, 0, 0, 0,
  0, 0, 0,
  0, 0, 0,
  0
};
/* Format items: report 0=off 1=first 2=full; dcx 0=off 1=summary 2=full */
static int s_reportFormat = 2;
static int s_dcxFormat = 1;

/* Periodic satellite / position block interval, in seconds.
 * 0 = periodic block off (on demand only, "status" command).
 * Set by modes; changed with "satellites period". */
static int s_periodSec = 600;
static int s_tickCounter = 0;

/* Set by the "status" command; consumed in loop() once fresh
 * NavData is available */
static bool s_statusRequested = false;

/* MT43 category filter: bit (1 << Dc) set = print that category.
 * Dc is read from the raw message bits 18-21 (IS-QZSS-DCR-017):
 * PAB 8 + MT 6 + Rc 3, then Dc 4 -> (sf[2] >> 3) & 0x0F. */
static const uint16_t CAT_ALL = 0x7FFE; /* Dc 1..14 */
static uint16_t s_catMask = CAT_ALL;

/* MT43 report classification (Rc) filter: bits by Rc value.
 * Rc is read from the raw message bits 15-17:
 * ((sf[1] & 0x03) << 1) | (sf[2] >> 7).
 * Values (IS-QZSS-DCR-017): 1 maximum, 2 priority, 3 regular,
 * 7 training/test. */
static const uint8_t RC_ALL = 0x8E; /* bits 1, 2, 3, 7 */
static uint8_t s_rcMask = RC_ALL;

/* DCX class filter: bits by dcx_msg_type (QZSSDCX):
 * 1 lalert, 2 jalert, 3 local (municipality), 4 outside. */
static const uint8_t DCX_CLASS_ALL = 0x1E; /* bits 1..4 */
static uint8_t s_dcxClassMask = DCX_CLASS_ALL;

static char s_mode[16] = "recommended";

struct ModeDef {
  const char *name;
  const char *alias;
  bool v[IT_COUNT];
  int reportFormat;
  int dcxFormat;
  uint16_t cat;
  uint8_t rc;
  uint8_t dcxClass;
  int period;
};
static const ModeDef MODES[] = {
  /* name          alias   header raw | dcx: empty emptycount library area target settings meta | sat: count systems list elevation azimuth signal | pos: time fix used latitude longitude altitude velocity direction dop | qzqsm | rf df cat rc dcx period */
  { "recommended", "rec",
    { 1, 0,   0, 1, 0, 0, 0, 0, 0,   1, 1, 1, 1, 1, 1,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0,   0 }, 2, 1, CAT_ALL, RC_ALL, DCX_CLASS_ALL, 600 },
  { "disaster", "dis",
    { 1, 0,   0, 1, 0, 0, 1, 0, 0,   1, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0,   0 }, 2, 1, CAT_ALL, RC_ALL, DCX_CLASS_ALL, 600 },
  { "gnss", "gnss",
    { 1, 1,   0, 1, 0, 0, 0, 0, 0,   1, 1, 1, 1, 1, 1,   1, 1, 1, 1, 1, 1, 1, 1, 1, 1,   0 }, 2, 1, CAT_ALL, RC_ALL, DCX_CLASS_ALL, 60 },
  { "jalert", "jal",
    { 1, 0,   0, 0, 0, 0, 1, 0, 0,   0, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0,   0 }, 0, 1, CAT_ALL, RC_ALL, (uint8_t)((1u << DCX_MSG_L_ALERT) | (1u << DCX_MSG_J_ALERT)), 60 },
  { "eew", "eew",
    { 1, 0,   0, 0, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0,   0 }, 2, 0, (uint16_t)(1u << 1), RC_ALL, DCX_CLASS_ALL, 60 },
  { "full", "full",
    { 1, 1,   1, 1, 1, 1, 1, 1, 1,   1, 1, 1, 1, 1, 1,   1, 1, 1, 1, 1, 1, 1, 1, 1, 1,   1 }, 2, 2, CAT_ALL, RC_ALL, DCX_CLASS_ALL, 60 },
  { "min", "min",
    { 1, 0,   0, 0, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0,   0 }, 1, 1, CAT_ALL, RC_ALL, DCX_CLASS_ALL, 60 },
};
static const int MODE_COUNT = sizeof(MODES) / sizeof(MODES[0]);

static const char *reportFormatName(int f)
{
  return f == 2 ? "full" : (f == 1 ? "first" : "off");
}
static const char *dcxFormatName(int f)
{
  return f == 2 ? "full" : (f == 1 ? "summary" : "off");
}

static void printPeriodValue()
{
  Out.print(">> satellites.period = ");
  if (s_periodSec == 0) {
    Out.println("off");
  } else {
    Out.print(s_periodSec);
    Out.println(" s");
  }
}

static void printCatMask()
{
  if (s_catMask == CAT_ALL) {
    Out.print("all");
    return;
  }
  int dc;
  bool first = true;
  for (dc = 1; dc <= 14; dc++) {
    if (s_catMask & (1u << dc)) {
      if (!first) Out.print(",");
      first = false;
      Out.print(dc);
    }
  }
}

static void printItemGroup(const char *label, int first, int last)
{
  Out.print(">> [");
  Out.print(label);
  Out.print("] ");
  int i;
  for (i = first; i <= last; i++) {
    const char *n = ITEM_NAME[i];
    const char *dot = strchr(n, '.');
    Out.print(dot ? dot + 1 : n);
    Out.print(s_item[i] ? "=on " : "=off ");
  }
  Out.println();
}

static void showStatus()
{
  Out.print(">> Mode: ");
  Out.println(s_mode);
  Out.print(">> [report] format=");
  Out.print(reportFormatName(s_reportFormat));
  Out.print(" categories=");
  printCatMask();
  Out.print(" priority=");
  printRcMask();
  Out.println();
  Out.print(">> [dcx] format=");
  Out.print(dcxFormatName(s_dcxFormat));
  Out.print(" classes=");
  printDcxClassMask();
  Out.print(" ");
  int i;
  for (i = IT_DCX_EMPTY; i <= IT_DCX_META; i++) {
    const char *n = ITEM_NAME[i];
    Out.print(strchr(n, '.') + 1);
    Out.print(s_item[i] ? "=on " : "=off ");
  }
  Out.println();
  printItemGroup("common", IT_HEADER, IT_RAW);
  printItemGroup("satellites", IT_SAT_COUNT, IT_SAT_SIGNAL);
  printPeriodValue();
  Out.print(">> serial2 output = ");
  Out.println(s_serial2On ? "on" : "off");
  printItemGroup("position", IT_POS_TIME, IT_POS_DATA);
  printItemGroup("qzss", IT_QZQSM, IT_QZQSM);
}

static void printHelp()
{
  Out.println(">> Commands:");
  Out.println(">>   show                list the mode and all item values");
  Out.println(">>   status              print the satellite/position block once");
  Out.println(">>   serial2 on|off      mirror all output to Serial2 (XIAO)");
  Out.println(">>   satellites period [sec|off]  periodic block interval");
  Out.println(">>   mode <name>         recommended|disaster|gnss|jalert|eew|full|min");
  Out.println(">>   set <item> on|off   switch one item (names: see header)");
  Out.println(">>   set report.format full|first|off");
  Out.println(">>   set dcx.format summary|full|off");
  Out.println(">>   categories all | only 1,5 | add 5 | remove 5");
  Out.println(">>   priority all | only regular | add training | remove training");
  Out.println(">>   dcxclass all | only jalert | add lalert | remove lalert");
  Out.println(">>   <item>              show one item's current value");
}

static bool applyMode(const char *name)
{
  int i;
  for (i = 0; i < MODE_COUNT; i++) {
    if (strcmp(MODES[i].name, name) == 0 ||
        strcmp(MODES[i].alias, name) == 0) {
      int j;
      for (j = 0; j < IT_COUNT; j++) s_item[j] = MODES[i].v[j];
      s_reportFormat = MODES[i].reportFormat;
      s_dcxFormat = MODES[i].dcxFormat;
      s_catMask = MODES[i].cat;
      s_rcMask = MODES[i].rc;
      s_dcxClassMask = MODES[i].dcxClass;
      s_periodSec = MODES[i].period;
      s_tickCounter = 0;
      strncpy(s_mode, MODES[i].name, sizeof(s_mode) - 1);
      s_mode[sizeof(s_mode) - 1] = '\0';
      Out.print(">> Mode: ");
      Out.println(s_mode);
      return true;
    }
  }
  return false;
}

static void markCustom()
{
  strcpy(s_mode, "custom");
}

static int findItem(const char *name)
{
  int i;
  for (i = 0; i < IT_COUNT; i++) {
    if (strcmp(ITEM_NAME[i], name) == 0) return i;
  }
  return -1;
}

static const char *rcName(int v)
{
  switch (v) {
    case 1: return "maximum";
    case 2: return "priority";
    case 3: return "regular";
    case 7: return "training";
    default: return "unknown";
  }
}

static int rcValueOf(const char *s)
{
  if (strcmp(s, "maximum") == 0) return 1;
  if (strcmp(s, "priority") == 0) return 2;
  if (strcmp(s, "regular") == 0) return 3;
  if (strcmp(s, "training") == 0) return 7;
  int v = atoi(s);
  if (v == 1 || v == 2 || v == 3 || v == 7) return v;
  return -1;
}

static void printRcMask()
{
  if ((s_rcMask & RC_ALL) == RC_ALL) {
    Out.print("all");
    return;
  }
  static const int vals[4] = { 1, 2, 3, 7 };
  bool first = true;
  int i;
  for (i = 0; i < 4; i++) {
    if (s_rcMask & (1u << vals[i])) {
      if (!first) Out.print(",");
      first = false;
      Out.print(rcName(vals[i]));
    }
  }
  if (first) Out.print("none");
}

static const char *dcxClassName(int t)
{
  switch (t) {
    case DCX_MSG_L_ALERT: return "lalert";
    case DCX_MSG_J_ALERT: return "jalert";
    case DCX_MSG_MT_INFO: return "local";
    case DCX_MSG_OUTSIDE_JAPAN: return "outside";
    default: return "unknown";
  }
}

static int dcxClassOf(const char *s)
{
  if (strcmp(s, "lalert") == 0) return DCX_MSG_L_ALERT;
  if (strcmp(s, "jalert") == 0) return DCX_MSG_J_ALERT;
  if (strcmp(s, "local") == 0) return DCX_MSG_MT_INFO;
  if (strcmp(s, "outside") == 0) return DCX_MSG_OUTSIDE_JAPAN;
  return -1;
}

static void printDcxClassMask()
{
  if (s_dcxClassMask == DCX_CLASS_ALL) {
    Out.print("all");
    return;
  }
  bool first = true;
  int t;
  for (t = 1; t <= 4; t++) {
    if (s_dcxClassMask & (1u << t)) {
      if (!first) Out.print(",");
      first = false;
      Out.print(dcxClassName(t));
    }
  }
  if (first) Out.print("none");
}

static void printItemValue(const char *name)
{
  if (strcmp(name, "report.format") == 0) {
    Out.print(">> report.format = ");
    Out.println(reportFormatName(s_reportFormat));
    return;
  }
  if (strcmp(name, "report.priority") == 0) {
    Out.print(">> report.priority = ");
    printRcMask();
    Out.println();
    return;
  }
  if (strcmp(name, "dcx.classes") == 0) {
    Out.print(">> dcx.classes = ");
    printDcxClassMask();
    Out.println();
    return;
  }
  if (strcmp(name, "dcx.format") == 0) {
    Out.print(">> dcx.format = ");
    Out.println(dcxFormatName(s_dcxFormat));
    return;
  }
  if (strcmp(name, "satellites.period") == 0) {
    printPeriodValue();
    return;
  }
  if (strcmp(name, "report.categories") == 0) {
    Out.print(">> report.categories = ");
    printCatMask();
    Out.println();
    return;
  }
  int id = findItem(name);
  if (id >= 0) {
    Out.print(">> ");
    Out.print(ITEM_NAME[id]);
    Out.println(s_item[id] ? " = on" : " = off");
    return;
  }
  Out.print(">> Unknown item: ");
  Out.println(name);
}

/* Parse a comma-separated category list into a mask */
static uint16_t parseCatList(const char *arg)
{
  uint16_t m = 0;
  const char *p = arg;
  while (p && *p) {
    int v = atoi(p);
    if (v >= 1 && v <= 14) m |= (uint16_t)(1u << v);
    p = strchr(p, ',');
    if (p) p++;
  }
  return m;
}

/* Serial command parser: up to 3 space-separated words */
static void execCommand(char *line)
{
  char *tok[3];
  int ntok = 0;
  char *p = line;
  while (*p && ntok < 3) {
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) break;
    tok[ntok++] = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (*p) {
      *p = '\0';
      p++;
    }
  }
  if (ntok == 0) return;

  if (strcmp(tok[0], "help") == 0) {
    printHelp();
    return;
  }
  if (strcmp(tok[0], "show") == 0) {
    showStatus();
    return;
  }
  if (strcmp(tok[0], "status") == 0) {
    /* Printed in loop() with the next fresh NavData */
    s_statusRequested = true;
    return;
  }
  if (strcmp(tok[0], "serial2") == 0) {
    if (ntok >= 2) {
      if (strcmp(tok[1], "on") == 0) {
        s_serial2On = true;
      } else if (strcmp(tok[1], "off") == 0) {
        s_serial2On = false;
      } else {
        Out.println(">> Use: serial2 on | off");
        return;
      }
      markCustom();
    }
    Out.print(">> serial2 = ");
    Out.println(s_serial2On ? "on" : "off");
    return;
  }
  if (strcmp(tok[0], "satellites") == 0) {
    if (ntok >= 2 && strcmp(tok[1], "period") == 0) {
      if (ntok == 2) {
        printPeriodValue();
        return;
      }
      const char *a = tok[2];
      if (strcmp(a, "off") == 0) {
        s_periodSec = 0;
      } else if (a[0] >= '0' && a[0] <= '9') {
        int v = atoi(a);
        if (v != 0 && (v < 10 || v > 3600)) {
          Out.println(">> satellites period: off | 0 | 10-3600 (seconds)");
          return;
        }
        s_periodSec = v;
      } else {
        Out.println(">> satellites period: off | 0 | 10-3600 (seconds)");
        return;
      }
      s_tickCounter = 0;
      markCustom();
      printPeriodValue();
      return;
    }
    Out.println(">> Use: satellites period [seconds | off]");
    return;
  }
  if (strcmp(tok[0], "mode") == 0) {
    if (ntok == 1) {
      Out.print(">> Mode: ");
      Out.println(s_mode);
    } else if (!applyMode(tok[1])) {
      Out.print(">> Unknown mode: ");
      Out.println(tok[1]);
      Out.println(">> Modes: recommended | disaster | gnss | jalert | eew | full | min");
    }
    return;
  }
  if (strcmp(tok[0], "categories") == 0) {
    if (ntok == 1) {
      Out.print(">> report.categories = ");
      printCatMask();
      Out.println();
      return;
    }
    if (strcmp(tok[1], "all") == 0) {
      s_catMask = CAT_ALL;
      markCustom();
    } else if (strcmp(tok[1], "only") == 0 && ntok == 3) {
      uint16_t m = parseCatList(tok[2]);
      if (m == 0) {
        Out.println(">> No valid category (1-14)");
        return;
      }
      s_catMask = m;
      markCustom();
    } else if (strcmp(tok[1], "add") == 0 && ntok == 3) {
      int v = atoi(tok[2]);
      if (v < 1 || v > 14) {
        Out.println(">> Category must be 1-14");
        return;
      }
      s_catMask |= (uint16_t)(1u << v);
      markCustom();
    } else if (strcmp(tok[1], "remove") == 0 && ntok == 3) {
      int v = atoi(tok[2]);
      if (v < 1 || v > 14) {
        Out.println(">> Category must be 1-14");
        return;
      }
      s_catMask &= (uint16_t)~(1u << v);
      markCustom();
    } else {
      Out.println(">> Use: categories all | only 1,5 | add 5 | remove 5");
      return;
    }
    Out.print(">> report.categories = ");
    printCatMask();
    Out.println();
    return;
  }
  if (strcmp(tok[0], "priority") == 0) {
    if (ntok == 1) {
      printItemValue("report.priority");
      return;
    }
    if (strcmp(tok[1], "all") == 0) {
      s_rcMask = RC_ALL;
      markCustom();
    } else if (strcmp(tok[1], "only") == 0 && ntok == 3) {
      uint8_t m = 0;
      char *p = tok[2];
      bool ok = true;
      while (p && *p) {
        /* split one token at a time on commas */
        char word[16];
        int wi = 0;
        while (*p && *p != ',' && wi < 15) word[wi++] = *p++;
        word[wi] = '\0';
        if (*p == ',') p++;
        int v = rcValueOf(word);
        if (v < 0) ok = false;
        else m |= (uint8_t)(1u << v);
      }
      if (!ok || m == 0) {
        Out.println(">> Use names: maximum, priority, regular, training");
        return;
      }
      s_rcMask = m;
      markCustom();
    } else if ((strcmp(tok[1], "add") == 0 || strcmp(tok[1], "remove") == 0) && ntok == 3) {
      int v = rcValueOf(tok[2]);
      if (v < 0) {
        Out.println(">> Use names: maximum, priority, regular, training");
        return;
      }
      if (tok[1][0] == 'a') s_rcMask |= (uint8_t)(1u << v);
      else s_rcMask &= (uint8_t)~(1u << v);
      markCustom();
    } else {
      Out.println(">> Use: priority all | only regular | add training | remove training");
      return;
    }
    printItemValue("report.priority");
    return;
  }
  if (strcmp(tok[0], "dcxclass") == 0) {
    if (ntok == 1) {
      printItemValue("dcx.classes");
      return;
    }
    if (strcmp(tok[1], "all") == 0) {
      s_dcxClassMask = DCX_CLASS_ALL;
      markCustom();
    } else if (strcmp(tok[1], "only") == 0 && ntok == 3) {
      uint8_t m = 0;
      char *p = tok[2];
      bool ok = true;
      while (p && *p) {
        char word[16];
        int wi = 0;
        while (*p && *p != ',' && wi < 15) word[wi++] = *p++;
        word[wi] = '\0';
        if (*p == ',') p++;
        int v = dcxClassOf(word);
        if (v < 0) ok = false;
        else m |= (uint8_t)(1u << v);
      }
      if (!ok || m == 0) {
        Out.println(">> Use names: lalert, jalert, local, outside");
        return;
      }
      s_dcxClassMask = m;
      markCustom();
    } else if ((strcmp(tok[1], "add") == 0 || strcmp(tok[1], "remove") == 0) && ntok == 3) {
      int v = dcxClassOf(tok[2]);
      if (v < 0) {
        Out.println(">> Use names: lalert, jalert, local, outside");
        return;
      }
      if (tok[1][0] == 'a') s_dcxClassMask |= (uint8_t)(1u << v);
      else s_dcxClassMask &= (uint8_t)~(1u << v);
      markCustom();
    } else {
      Out.println(">> Use: dcxclass all | only jalert | add lalert | remove lalert");
      return;
    }
    printItemValue("dcx.classes");
    return;
  }
  if (strcmp(tok[0], "set") == 0) {
    if (ntok < 3) {
      Out.println(">> Use: set <item> on|off (or a format value)");
      return;
    }
    if (strcmp(tok[1], "report.format") == 0) {
      if (strcmp(tok[2], "full") == 0) s_reportFormat = 2;
      else if (strcmp(tok[2], "first") == 0) s_reportFormat = 1;
      else if (strcmp(tok[2], "off") == 0) s_reportFormat = 0;
      else {
        Out.println(">> report.format: full | first | off");
        return;
      }
      markCustom();
      printItemValue("report.format");
      return;
    }
    if (strcmp(tok[1], "dcx.format") == 0) {
      if (strcmp(tok[2], "full") == 0) s_dcxFormat = 2;
      else if (strcmp(tok[2], "summary") == 0) s_dcxFormat = 1;
      else if (strcmp(tok[2], "off") == 0) s_dcxFormat = 0;
      else {
        Out.println(">> dcx.format: summary | full | off");
        return;
      }
      markCustom();
      printItemValue("dcx.format");
      return;
    }
    int id = findItem(tok[1]);
    if (id < 0) {
      Out.print(">> Unknown item: ");
      Out.println(tok[1]);
      return;
    }
    if (strcmp(tok[2], "on") == 0) {
      s_item[id] = true;
    } else if (strcmp(tok[2], "off") == 0) {
      s_item[id] = false;
    } else {
      Out.println(">> Use: set <item> on | off");
      return;
    }
    markCustom();
    printItemValue(tok[1]);
    return;
  }
  if (ntok == 1) {
    /* A bare item name shows its current value */
    printItemValue(tok[0]);
    return;
  }
  Out.print(">> Unknown command: ");
  Out.println(tok[0]);
  Out.println(">> Type 'help' for the command list");
}

static void pollSerialCommand()
{
  static char buf[64];
  static int len = 0;
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      buf[len] = '\0';
      if (len > 0) execCommand(buf);
      len = 0;
    } else if (len < (int)sizeof(buf) - 1) {
      if (c >= 'A' && c <= 'Z') c = c + ('a' - 'A');
      buf[len++] = c;
    }
  }
}

/* ---------------- Output helpers ---------------- */
SpGnss Gnss;

static void printHex(const uint8_t *data, unsigned int len)
{
  for (unsigned int i = 0; i < len; i++) {
    if (data[i] < 16) Out.print("0");
    Out.print(data[i], HEX);
  }
  Out.println();
}

/* Print only the first line of a multi-line report text */
static void printFirstLine(const char *text)
{
  char buf[200];
  int i = 0;
  while (text[i] && text[i] != '\n' && i < (int)sizeof(buf) - 1) {
    buf[i] = text[i];
    i++;
  }
  buf[i] = '\0';
  Out.println(buf);
}

/* DCX detail groups, added to the summary display.
 * Each group is gated by its own item (dcx.library, dcx.area,
 * dcx.target, dcx.settings, dcx.meta). Labels and conversions
 * follow the library's printAll. */
static void printDcxDetail(DCXMessage &r)
{
  bool isL = (r.dcx_msg_type == DCX_MSG_L_ALERT);
  bool isMT = (r.dcx_msg_type == DCX_MSG_MT_INFO);
  bool isJ = (r.dcx_msg_type == DCX_MSG_J_ALERT);

  if (s_item[IT_DCX_META]) {
    Out.print("Class: ");
    Out.print((int)r.dcx_msg_type);
    Out.print(" (");
    if (isL) Out.print("L-Alert");
    else if (isJ) Out.print("J-Alert");
    else if (isMT) Out.print("Municipality");
    else if (r.dcx_msg_type == DCX_MSG_OUTSIDE_JAPAN) Out.print("Outside Japan");
    else if (r.dcx_msg_type == DCX_MSG_NULL) Out.print("Null");
    else Out.print("Unknown");
    Out.println(")");
    Out.print("SD: sdmt=");
    Out.print((int)r.sdmt);
    Out.print(" sdm=");
    Out.println((int)r.sdm);
    Out.print("Vn - Version number: ");
    Out.println((int)r.vn_version_number);
    Out.print("A1-A8 raw: A1=");
    Out.print((int)r.a1_message_type);
    Out.print(" A2=");
    Out.print((int)r.a2_country_region_name);
    Out.print(" A3=");
    Out.print((int)r.a3_provider_identifier);
    Out.print(" A4=");
    Out.print((int)r.a4_hazard_category_type);
    Out.print(" A5=");
    Out.print((int)r.a5_severity);
    Out.print(" A6=");
    Out.print((int)r.a6_hazard_onset_week_number);
    Out.print(" A7=");
    Out.print((int)r.a7_hazard_onset_ToW);
    Out.print(" A8=");
    Out.println((int)r.a8_hazard_duration);
  }

  if (s_item[IT_DCX_LIBRARY]) {
    Out.print("A9 - Selection of library: ");
    Out.println((int)r.a9_selection_of_Library);
    Out.print("A10 - Version of library: ");
    Out.println((int)r.a10_version_of_library);
    Out.print("A11 - Guidance to react library: ");
    Out.print((int)r.a11_guidance_to_react_library);
    if (isL || isMT || isJ) {
      Out.print(" --> ");
      Out.print(DCXDecoder::get_guidance_instruction_library_ja(
          r.a11_guidance_to_react_library));
    }
    Out.println();
  }

  if (s_item[IT_DCX_AREA]) {
    Out.print("A12 - Ellipse centre latitude: ");
    Out.print((int)r.a12_ellipse_centre_latitude);
    Out.print(" --> ");
    Out.println(DCXDecoder::calc_latitude_deg(
        r.a12_ellipse_centre_latitude));
    Out.print("A13 - Ellipse centre longitude: ");
    Out.print((int)r.a13_ellipse_centre_longitude);
    Out.print(" --> ");
    Out.println(DCXDecoder::calc_longitude_deg(
        r.a13_ellipse_centre_longitude));
    Out.print("A14 - Ellipse semi major axis: ");
    Out.print((int)r.a14_ellipse_semi_major_axis);
    Out.print(" --> ");
    Out.println(DCXDecoder::calc_radius(
        r.a14_ellipse_semi_major_axis));
    Out.print("A15 - Ellipse semi minor axis: ");
    Out.print((int)r.a15_ellipse_semi_minor_axis);
    Out.print(" --> ");
    Out.println(DCXDecoder::calc_radius(
        r.a15_ellipse_semi_minor_axis));
    Out.print("A16 - Ellipse azimuth angle: ");
    Out.print((int)r.a16_ellipse_azimuth_angle);
    Out.print(" --> ");
    Out.println(DCXDecoder::calc_azimuth_angle(
        r.a16_ellipse_azimuth_angle));
    if (isL || isMT) {
      Out.print("EX3 - Additional Ellipse Centre Latitude: ");
      Out.print((int)r.ex3_additional_ellipse_centre_latitude);
      Out.print(" --> ");
      Out.println(DCXDecoder::calc_additional_latitude_deg(
          r.ex3_additional_ellipse_centre_latitude));
      Out.print("EX4 - Additional Ellipse Centre Longitude: ");
      Out.print((int)r.ex4_additional_ellipse_centre_longitude);
      Out.print(" --> ");
      Out.println(DCXDecoder::calc_additional_longitude_deg(
          r.ex4_additional_ellipse_centre_longitude));
      Out.print("EX5 - Additional Ellipse Semi-Major Axis: ");
      Out.print((int)r.ex5_additional_ellipse_semi_major_axis);
      Out.print(" --> ");
      Out.println(DCXDecoder::calc_radius(
          r.ex5_additional_ellipse_semi_major_axis));
      Out.print("EX6 - Additional Ellipse Semi-Minor Axis: ");
      Out.print((int)r.ex6_additional_ellipse_semi_minor_axis);
      Out.print(" --> ");
      Out.println(DCXDecoder::calc_radius(
          r.ex6_additional_ellipse_semi_minor_axis));
      Out.print("EX7 - Additional Ellipse Azimuth: ");
      Out.print((int)r.ex7_additional_ellipse_azimuth);
      Out.print(" --> ");
      Out.println(DCXDecoder::calc_additional_azimuth_angle(
          r.ex7_additional_ellipse_azimuth));
    }
  }

  if (s_item[IT_DCX_TARGET]) {
    if (isL || isMT) {
      Out.print("Ex1 - Target area code: ");
      Out.print((int)r.ex1_target_area_code);
      Out.print(" --> ");
      Out.println(DCXDecoder::get_municipality_code_japan(
          r.ex1_target_area_code));
    }
    if (isJ) {
      Out.print("Ex8 - Target area code list type: ");
      Out.println((int)r.ex8_target_area_code_list_type);
      Out.print("Ex9 - Target area code list: ");
      if (r.ex8_target_area_code_list_type == 0) {
        /* Prefecture code: two 32-bit masks, MSB first */
        uint32_t code1 = r.ex9_target_area_code_list[0];
        uint32_t code2 = r.ex9_target_area_code_list[1];
        bool sepa = false;
        DCXDecoder::binary_print(Out, code1, 32);
        DCXDecoder::binary_print(Out, code2, 32);
        Out.print(" --> ");
        int i;
        for (i = 0; i < 32; i++) {
          if (code1 & 0x80000000) {
            if (sepa) Out.print(" ");
            sepa = true;
            Out.print(DCXDecoder::get_prefecture_name_ja(i));
          }
          code1 <<= 1;
        }
        for (i = 0; i < 32; i++) {
          if (code2 & 0x80000000) {
            if (sepa) Out.print(" ");
            sepa = true;
            Out.print(DCXDecoder::get_prefecture_name_ja(i + 32));
          }
          code2 <<= 1;
        }
        Out.println();
      } else {
        /* Municipality codes: four 16-bit codes */
        uint32_t mcodes[4] = {
          r.ex9_target_area_code_list[0] >> 16,
          r.ex9_target_area_code_list[0] & 0xffff,
          r.ex9_target_area_code_list[1] >> 16,
          r.ex9_target_area_code_list[1] & 0xffff
        };
        bool sepa = false;
        int i;
        for (i = 0; i < 4; i++) {
          if (mcodes[i]) {
            if (sepa) Out.print(" ");
            sepa = true;
            Out.print(DCXDecoder::get_municipality_code_japan(mcodes[i]));
          }
        }
        Out.println();
      }
    }
  }

  if (s_item[IT_DCX_SETTINGS]) {
    Out.print("A17 - Main subject for specific settings: ");
    Out.println((int)r.a17_main_subject_for_specific_settings);
    Out.print("A18 - Specific settings: ");
    Out.println((int)r.a18_specific_settings);
    if (isL || isMT) {
      Out.print("EX2 - Evacuate Direction Type: ");
      Out.print((int)r.ex2_evacuate_direction_type);
      Out.print(" --> ");
      Out.println(DCXDecoder::get_evacuate_direction_type_ja(
          r.ex2_evacuate_direction_type));
    }
  }
}

static const char *satTypeName(SpNavData *nav, int i)
{
  if (nav->isSatelliteType(i, QZ_L1S)) return "QZSS-L1S";
  if (nav->isSatelliteType(i, QZ_L1CA)) return "QZSS-L1CA";
  if (nav->isSatelliteType(i, GPS)) return "GPS";
  if (nav->isSatelliteType(i, GLONASS)) return "GLONASS";
  if (nav->isSatelliteType(i, SBAS)) return "SBAS";
  if (nav->isSatelliteType(i, BEIDOU)) return "BeiDou";
  if (nav->isSatelliteType(i, GALILEO)) return "Galileo";
  return "UNKNOWN";
}

static bool anySatItem()
{
  return s_item[IT_SAT_COUNT] || s_item[IT_SAT_SYSTEMS] ||
         s_item[IT_SAT_LIST] || s_item[IT_DCX_EMPTYCOUNT];
}

static void printSatelliteStatus(SpNavData *nav)
{
  Out.println("-------- Satellite status --------");
  if (s_item[IT_SAT_COUNT]) {
    Out.print("Visible: ");
    Out.print((int)nav->numSatellites);
    Out.print("  Used for position: ");
    Out.println((int)nav->numSatellitesCalcPos);
  }
  int n = nav->numSatellites;
  if (n > 24) n = 24;
  if (s_item[IT_SAT_SYSTEMS]) {
    int cGps = 0, cGlo = 0, cSbas = 0, cL1ca = 0, cL1s = 0, cBds = 0, cGal = 0;
    int i;
    for (i = 0; i < n; i++) {
      if (nav->isSatelliteType(i, GPS)) cGps++;
      if (nav->isSatelliteType(i, GLONASS)) cGlo++;
      if (nav->isSatelliteType(i, SBAS)) cSbas++;
      if (nav->isSatelliteType(i, QZ_L1CA)) cL1ca++;
      if (nav->isSatelliteType(i, QZ_L1S)) cL1s++;
      if (nav->isSatelliteType(i, BEIDOU)) cBds++;
      if (nav->isSatelliteType(i, GALILEO)) cGal++;
    }
    Out.print("GPS=");
    Out.print(cGps);
    Out.print(" GLONASS=");
    Out.print(cGlo);
    Out.print(" SBAS=");
    Out.print(cSbas);
    Out.print(" QZSS-L1CA=");
    Out.print(cL1ca);
    Out.print(" QZSS-L1S=");
    Out.print(cL1s);
    Out.print(" BeiDou=");
    Out.print(cBds);
    Out.print(" Galileo=");
    Out.println(cGal);
    Out.print("Used systems:");
    unsigned short pst = nav->posSatelliteType;
    bool anyU = false;
    if (pst & GPS) { Out.print(" GPS"); anyU = true; }
    if (pst & GLONASS) { Out.print(" GLONASS"); anyU = true; }
    if (pst & SBAS) { Out.print(" SBAS"); anyU = true; }
    if (pst & QZ_L1CA) { Out.print(" QZSS-L1CA"); anyU = true; }
    if (pst & QZ_L1S) { Out.print(" QZSS-L1S"); anyU = true; }
    if (pst & BEIDOU) { Out.print(" BeiDou"); anyU = true; }
    if (pst & GALILEO) { Out.print(" Galileo"); anyU = true; }
    if (!anyU) Out.print(" none");
    Out.println();
  }
  if (s_item[IT_SAT_LIST]) {
    int i;
    for (i = 0; i < n; i++) {
      SpSatellite *s = &nav->satellite[i];
      Out.print("  ");
      Out.print(satTypeName(nav, i));
      Out.print(" ID=");
      Out.print((int)s->svid);
      if (s_item[IT_SAT_ELEVATION]) {
        Out.print(" EL=");
        Out.print((int)s->elevation);
      }
      if (s_item[IT_SAT_AZIMUTH]) {
        Out.print(" AZ=");
        Out.print((int)s->azimuth);
      }
      if (s_item[IT_SAT_SIGNAL]) {
        Out.print(" C/N=");
        Out.print(s->sigLevel, 1);
        Out.print(" dBHz");
      }
      Out.println();
    }
  }
  if (s_item[IT_DCX_EMPTYCOUNT]) {
    Out.print("DCX empty messages received: ");
    Out.println(s_dcxEmptyCount);
  }
}

static bool anyPosItem()
{
  int i;
  for (i = IT_POS_TIME; i <= IT_POS_DATA; i++) {
    if (s_item[i]) return true;
  }
  return false;
}

static void printPosition(SpNavData *nav)
{
  Out.println("-------- Position --------");
  if (s_item[IT_POS_TIME]) {
    RtcTime t = RTC.getTime();
    char buf[40];
    snprintf(buf, sizeof(buf), "Time: %04d/%02d/%02d %02d:%02d:%02d JST",
             t.year(), t.month(), t.day(),
             t.hour(), t.minute(), t.second());
    Out.println(buf);
  }
  if (s_item[IT_POS_DATA]) {
    Out.print("Position data: ");
    Out.println(nav->posDataExist ? "yes" : "no");
  }
  if (nav->posDataExist && nav->posFixMode >= 2) {
    if (s_item[IT_POS_FIX]) {
      static const char *typeName[5] = {
        "Invalid", "GNSS", "Reserved", "User set", "Previous"
      };
      Out.print("Fix: ");
      Out.print(nav->posFixMode == 3 ? "3D" : "2D");
      Out.print("  Type: ");
      Out.println(typeName[nav->type <= 4 ? nav->type : 0]);
    }
    if (s_item[IT_POS_USED]) {
      Out.print("Used: ");
      Out.println((int)nav->numSatellitesCalcPos);
    }
    if (s_item[IT_POS_LATITUDE]) {
      Out.print("Lat: ");
      Out.println(nav->latitude, 6);
    }
    if (s_item[IT_POS_LONGITUDE]) {
      Out.print("Lon: ");
      Out.println(nav->longitude, 6);
    }
    if (s_item[IT_POS_ALTITUDE]) {
      Out.print("Alt: ");
      Out.print(nav->altitude, 1);
      Out.println(" m");
    }
    if (s_item[IT_POS_VELOCITY]) {
      Out.print("Vel: ");
      Out.print(nav->velocity, 1);
      Out.println(" m/s");
    }
    if (s_item[IT_POS_DIRECTION]) {
      Out.print("Dir: ");
      Out.print(nav->direction, 1);
      Out.println(" deg");
    }
    if (s_item[IT_POS_DOP]) {
      Out.print("PDOP: ");
      Out.print(nav->pdop, 2);
      Out.print("  HDOP: ");
      Out.print(nav->hdop, 2);
      Out.print("  VDOP: ");
      Out.print(nav->vdop, 2);
      Out.print("  TDOP: ");
      Out.println(nav->tdop, 2);
    }
  } else {
    Out.print("No fix (visible satellites: ");
    Out.print((int)nav->numSatellites);
    Out.println(")");
  }
}

void setup()
{
  /* Initialize Serial (USB monitor) and Serial2 (mirror out) */
  Serial.begin(115200);
  Serial2.begin(115200);

  Out.println("DcReportMonitorAllUart (DC Report / DCX Receiver)");
  Out.println("Display mode: recommended - 'help' for commands, 'show' for settings");

  /* Initialize GNSS */
  if (Gnss.begin()) {
    Out.println("begin error!");
  }

  /* select satellite system */
  Gnss.select(GPS);
  Gnss.select(QZ_L1CA);
  Gnss.select(QZ_L1S);

  /* set interval */
  Gnss.setInterval(1);

  /* Start GNSS */
  if (Gnss.start(COLD_START)) {
    Out.println("start error!");
  }
}

void loop()
{
  /* Display commands from the Serial Monitor */
  pollSerialCommand();

  /* Check update. */
  if (Gnss.waitUpdate(1000)) {
    RtcTime now;

    // LED Heartbeat
    static int toggle = 0;
    if (toggle++ % 2) {
      ledOn(LED0);
    } else {
      ledOff(LED0);
    }

    // Get time and position data with QZQSM
    SpNavData NavData;
    Gnss.getNavData(&NavData);

    // Periodic blocks at the satellites period (0 = off),
    // each item gated
    if (s_periodSec > 0 && ++s_tickCounter >= s_periodSec) {
      s_tickCounter = 0;
      if (anySatItem()) printSatelliteStatus(&NavData);
      if (anyPosItem()) printPosition(&NavData);
      if (anySatItem() || anyPosItem()) printFrameWarning();
    }

    // On-demand block ("status" command), same gating
    if (s_statusRequested) {
      s_statusRequested = false;
      bool printed = false;
      if (anySatItem()) { printSatelliteStatus(&NavData); printed = true; }
      if (anyPosItem()) { printPosition(&NavData); printed = true; }
      if (!printed) {
        Out.println(">> status: no satellite/position items are on (see 'show')");
      } else {
        printFrameWarning();
      }
    }

    // Check if UTC time is acquired
    SpGnssTime *time = &NavData.time;
    if (time->year >= 2000) {

      // Time fix
      ledOn(LED1);

      // Convert SpGnssTime to RtcTime
      RtcTime gps(time->year, time->month, time->day,
                  time->hour, time->minute, time->sec, time->usec * 1000);
      // Convert UTC to JST time
      gps += 9 * 60 * 60;

      // Compare with the current time
      now = RTC.getTime();
      int diff = now - gps;
      if (abs(diff) >= 1) {
        RTC.setTime(gps);
      }
    }

    // Get DC report
    void *handle = Gnss.getDCReport();
    if (handle) {

      // begin DC report
      ledOn(LED3);

      struct cxd56_gnss_dcreport_data_s *dcr =
          (struct cxd56_gnss_dcreport_data_s *)handle;
      uint8_t *sf = dcr->sf;
      unsigned int sfLen = sizeof(dcr->sf);

      /* Message type: bits 9-14 of the 250-bit message
         (byte 0 = preamble 8 bits, byte 1 upper 6 bits = MT) */
      int mt = (sf[1] >> 2) & 0x3F;

      /* Count QZSS L1S satellites currently visible */
      int qzL1s = 0;
      int si;
      int snum = NavData.numSatellites;
      if (snum > 24) snum = 24;
      for (si = 0; si < snum; si++) {
        if (NavData.isSatelliteType(si, QZ_L1S)) qzL1s++;
      }

      now = RTC.getTime();
      char datetime[96];
      snprintf(datetime, sizeof(datetime),
               "================================ %04d/%02d/%02d %02d:%02d:%02d MT=%d SAT=%d QZ_L1S=%d",
               now.year(), now.month(), now.day(),
               now.hour(), now.minute(), now.second(), mt,
               (int)NavData.numSatellites, qzL1s);

      /* Every frame proves the L1S link is alive */
      s_lastFrameSec = millis() / 1000;

      /* Standard receiver output, per frame (v1.2) */
      if (s_item[IT_QZQSM]) printQzqsmSentence(sf, dcr->svid);

      if (mt == 43) {
        /* JMA-DC Report: original QZQSM path */
        QZQSM report;
        report.SetYear(now.year());
        report.Decode(sf);

        /* Dc = message bits 18-21, Rc = bits 15-17 */
        int dc = (sf[2] >> 3) & 0x0F;
        int rc = ((sf[1] & 0x03) << 1) | (sf[2] >> 7);

        /* Duplicate check on the raw content key (v1.2):
           only a bit-identical retransmission inside its
           validity window is suppressed. The formatted-text
           comparison used before could not see fields the
           text omits (Rc, arrival-date class, most Dc6
           heights) and silently swallowed updates. */
        uint8_t key[MT43_KEY_LEN];
        makeMt43Key(sf, key);
        uint32_t nowSec = millis() / 1000;
        int reported = 0;
        int i;
        for (i = 0; i < HISTORY_COUNT; i++) {
          if (memcmp(s_mt43_history[i], key, MT43_KEY_LEN) == 0 &&
              nowSec - s_mt43_histSec[i] <= mt43ExpirySec(dc)) {
            reported = 1;
            break;
          }
        }

        if (!reported) {
          /* New report: print per format, category filter and
             classification filter; always record. */
          if (s_reportFormat != 0 && (s_catMask & (1u << dc)) &&
              (s_rcMask & (1u << rc))) {
            if (s_item[IT_HEADER]) {
              Out.print(datetime);
              Out.print(" RC=");
              Out.print(rc);
              Out.print(" DC=");
              Out.println(dc);
            }
            if (s_reportFormat == 2) {
              Out.println(report.GetReport());
            } else {
              printFirstLine(report.GetReport());
            }
          }
          memcpy(s_mt43_history[s_mt43_index], key, MT43_KEY_LEN);
          s_mt43_histSec[s_mt43_index] = nowSec;
          s_mt43_index++;
          s_mt43_index %= HISTORY_COUNT;
        }
      } else if (mt == 44) {
        /* DCX */
        DCXDecoder dec;
        dec.decode(sf);

        if (dec.r.dcx_msg_type == DCX_MSG_NULL) {
          /* Empty message: always counted, printed only if set */
          s_dcxEmptyCount++;
          if (s_item[IT_DCX_EMPTY] && s_dcxFormat != 0) {
            if (s_item[IT_HEADER]) Out.println(datetime);
            dec.printSummary(Out, dec.r);
          }
        } else {
          /* Real alert: dedupe on the raw content key
             (IS-QZSS-DCX-004 duplication check: MT and
             CAMF..EM; see makeMt44Key), valid for 24 h */
          uint8_t key[MT44_KEY_LEN];
          makeMt44Key(sf, key);
          uint32_t nowSec = millis() / 1000;
          int reported = 0;
          int i;
          for (i = 0; i < HISTORY_COUNT; i++) {
            if (memcmp(s_mt44_history[i], key, MT44_KEY_LEN) == 0 &&
                nowSec - s_mt44_histSec[i] <= 86400) {
              reported = 1;
              break;
            }
          }

          if (!reported) {
            /* New DCX alert: print per format and class filter,
               always record */
            if (s_dcxFormat != 0 &&
                (s_dcxClassMask & (1u << dec.r.dcx_msg_type))) {
              if (s_item[IT_HEADER]) Out.println(datetime);
              if (s_item[IT_RAW]) {
                Out.print("RAW: ");
                printHex(sf, sfLen);
              }
              if (s_dcxFormat == 2) {
                dec.printAll(Out, dec.r);
              } else {
                dec.printSummary(Out, dec.r);
                printDcxDetail(dec.r);
              }
            }
            memcpy(s_mt44_history[s_mt44_index], key, MT44_KEY_LEN);
            s_mt44_histSec[s_mt44_index] = nowSec;
            s_mt44_index++;
            s_mt44_index %= HISTORY_COUNT;
          }
        }
      } else {
        /* Any other message type: raw dump only, gated by raw */
        if (s_item[IT_RAW]) {
          if (s_item[IT_HEADER]) Out.println(datetime);
          Out.print("RAW: ");
          printHex(sf, sfLen);
        }
      }

      // end DC report
      ledOff(LED3);
    }
  }
}
