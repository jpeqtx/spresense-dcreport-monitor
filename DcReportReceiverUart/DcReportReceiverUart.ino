/*
 * DcReportReceiverUart
 * QZSS L1S DC Report / DCX receiver module for Spresense.
 * Version 1.0 (2026-12-01).
 *
 * Architecture (decided by YNGMT, 2026-12-01): the two
 * boards have separate roles.
 *   SPRESENSE (this sketch) = receiver module only.
 *     It outputs every received L1S frame, as-is, as a
 *     $QZQSM sentence (IS-QZSS-DCR-017 4.3) on the USB
 *     monitor and on Serial2 (UART). No decoding, no
 *     duplicate suppression, no filtering, no decisions.
 *   XIAO ESP32S3 (DcReportManagerTx) = control module.
 *     It receives the sentences and does everything
 *     else: decoding (MT43 / MT44), duplicate judgement,
 *     extraction, analysis, monitoring and transmission
 *     (Meshtastic-compatible LoRa and MQTT).
 * The previous combined monitor (DcReportMonitorAllUart
 * v1.5 + DcReportLoraTx v2.7) is preserved unchanged as
 * the field-proven set; this sketch replaces only the
 * Spresense side of the new pair.
 *
 * Output contract:
 *   - One $QZQSM sentence per received L1S frame,
 *     including MT63 null frames (they are the link's
 *     heartbeat: while any QZSS satellite is up, some
 *     frame arrives every 4 s).
 *   - Every frame is emitted, duplicates included.
 *     Whether a signal is transmitted is the XIAO's job.
 *   - The satellite status block (below) is printed
 *     periodically for the human monitor; it is receiver
 *     housekeeping, not report data.
 *
 * ---------------- Serial commands ----------------
 * (Serial Monitor, newline ending; upper case is accepted)
 *   help                     this command list
 *   show                     list the settings
 *   status                   print the satellite block once
 *   serial2                  show the Serial2 mirror state
 *   serial2 on | off         mirror all output to Serial2
 *                            (default on)
 *   satellites period        show the periodic block interval
 *   satellites period 300    set the interval (seconds)
 *   satellites period off    stop the periodic block
 *
 * Required hardware:
 *   Sony SPRESENSE main board (CXD5602PWBMAIN1), built-in GNSS
 *   antenna; a data-capable micro-USB cable.
 *   Serial2 (D0 = RX, D1 = TX) is 1.8 V logic: connect the
 *   XIAO through a bidirectional level shifter, never directly.
 * Required driver (Windows):
 *   Silicon Labs CP210x USB to UART Bridge driver
 *   (board appears as a COM port; COM13 on the dev PC).
 * Required Arduino environment:
 *   Board package: SPRESENSE (sonydevworld) 3.4.7
 *     Tools > Board > Spresense Boards > Spresense
 *   Libraries: GNSS, GNSSPositionData, RTC - bundled with
 *     the board package. No external libraries are used.
 * Serial monitor: 115200 bps.
 * References: IS-QZSS-DCR-017 (MT43), IS-QZSS-DCX-004
 *             (MT44/CAMF), IS-QZSS-L1S-009 (signal and
 *             common section).
 */

#include <Arduino.h>
#include <GNSS.h>
#include <GNSSPositionData.h>
#include <RTC.h>

/* millis()/1000 of the last L1S frame of any type
 * (0 = none yet). MT63 null frames count: they prove the
 * satellite link is alive. */
static uint32_t s_lastFrameSec = 0;

/* ---------------- Serial2 output mirror ----------------
 * All output goes through "Out", a tee stream that writes
 * to the USB Serial and, while s_serial2On is set, also
 * to Serial2 (D0 = RX, D1 = TX, 115200 bps). Serial2 is
 * wired to the XIAO ESP32S3 through a level shifter,
 * because the Spresense main board UART is 1.8 V.
 * Command input stays on the USB Serial only. */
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
 * The satellite ID is the low 6 bits of the PRN. Every
 * frame is emitted as-is: this module does not judge
 * which satellites or messages matter - extraction and
 * analysis are the XIAO's job. (DcReportMonitorAllUart
 * v1.2-v1.5 skipped IDs outside the in-service list;
 * that was a filter, and filtering has moved downstream.)
 * The 250-bit message plus two "00" bits makes 252 bits
 * = 63 hex digits; the checksum is the XOR of everything
 * between '$' and '*'. */
static void printQzqsmSentence(const uint8_t *sf, unsigned int svid)
{
  int id = svid & 0x3F;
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

/* Reception-silence warning: with any L1S satellite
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

/* ---------------- Satellite status block ---------------- */
SpGnss Gnss;

/* Periodic block interval, in seconds. 0 = off (on demand
 * only, "status" command). */
static int s_periodSec = 600;
static int s_tickCounter = 0;

/* Set by the "status" command; consumed in loop() once
 * fresh NavData is available */
static bool s_statusRequested = false;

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

static void printSatelliteStatus(SpNavData *nav)
{
  Out.println("-------- Satellite status --------");
  Out.print("Visible: ");
  Out.print((int)nav->numSatellites);
  Out.print("  Used for position: ");
  Out.println((int)nav->numSatellitesCalcPos);
  int n = nav->numSatellites;
  if (n > 24) n = 24;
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
  for (i = 0; i < n; i++) {
    SpSatellite *s = &nav->satellite[i];
    Out.print("  ");
    Out.print(satTypeName(nav, i));
    Out.print(" ID=");
    Out.print((int)s->svid);
    Out.print(" EL=");
    Out.print((int)s->elevation);
    Out.print(" AZ=");
    Out.print((int)s->azimuth);
    Out.print(" C/N=");
    Out.print(s->sigLevel, 1);
    Out.println(" dBHz");
  }
}

/* ---------------- Commands ---------------- */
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

static void showSettings()
{
  printPeriodValue();
  Out.print(">> serial2 output = ");
  Out.println(s_serial2On ? "on" : "off");
  Out.print(">> last L1S frame: ");
  if (s_lastFrameSec == 0) {
    Out.println("none yet");
  } else {
    Out.print(millis() / 1000 - s_lastFrameSec);
    Out.println(" s ago");
  }
}

static void printHelp()
{
  Out.println(">> Commands:");
  Out.println(">>   show                list the settings");
  Out.println(">>   status              print the satellite block once");
  Out.println(">>   serial2 on|off      mirror all output to Serial2 (XIAO)");
  Out.println(">>   satellites period [sec|off]  periodic block interval");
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
    showSettings();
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
      printPeriodValue();
      return;
    }
    Out.println(">> Use: satellites period [seconds | off]");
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

void setup()
{
  /* Initialize Serial (USB monitor) and Serial2 (mirror out) */
  Serial.begin(115200);
  Serial2.begin(115200);

  Out.println("DcReportReceiverUart (QZSS L1S DC Report receiver)");
  Out.println("Receiver module: every L1S frame is output as-is ($QZQSM) - 'help' for commands");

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

    // Get time and position data
    SpNavData NavData;
    Gnss.getNavData(&NavData);

    // Periodic satellite block (0 = off)
    if (s_periodSec > 0 && ++s_tickCounter >= s_periodSec) {
      s_tickCounter = 0;
      printSatelliteStatus(&NavData);
      printFrameWarning();
    }

    // On-demand block ("status" command)
    if (s_statusRequested) {
      s_statusRequested = false;
      printSatelliteStatus(&NavData);
      printFrameWarning();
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

      /* Every frame proves the L1S link is alive */
      s_lastFrameSec = millis() / 1000;

      /* The one job of this module: output the received
         frame as-is. Decoding, duplicate judgement and
         every other decision belong to the XIAO. */
      printQzqsmSentence(dcr->sf, dcr->svid);

      // end DC report
      ledOff(LED3);
    }
  }
}
