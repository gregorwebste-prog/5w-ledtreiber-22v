/*
 * 5W LED-Treiber 22V  -  ATtiny402 Firmware
 *
 * Hardware (laut Schaltplan):
 *   PA6 (Pin 2) = Taster gegen GND (interner Pull-up)
 *   PA7 (Pin 3) = LED_PWM -> LM3410 DIM (TCA0 WO0, alternativer Pin)
 *   PA1 (Pin 4) = USB-Erkennung: 100k/100k-Teiler von der USB-5-V-Schiene (ab Platine 2)
 *                 (Akku wird intern gemessen, VDD = VCC_Batt)
 *   PA2 (Pin 5) = tmp       -> NTC 100k gegen GND, R8 100k gegen VCC_Batt
 *   PA3 (Pin 7) = taster_led (aktiv high, D4 + R13)
 *   PA0 (Pin 6) = UPDI
 *
 *   LED-Strom: Rsense = 0.25 + 0.56 = 0.81 Ohm -> I = 190 mV / 0.81 = 235 mA
 *              (COB max. 300 mA -> passt). Stufe 5 = 96.5 % PWM -> zusammen
 *              ca. 10 % weniger Leistung als die alte Version (250 mA, 100 %).
 *
 * Zwei Programme (gespeichert im EEPROM):
 *
 * PROGRAMM 1 "Normal":
 *   AUS:
 *     Doppelklick        : beim 2. Klick sofort ein, immer normal, mit letzter Stufe
 *     Dreifachklick      : beim 2. Klick ein, beim 3. Klick direkt Strobe
 *   AN (Dauerlicht):
 *     Doppelklick        : beim 2. Klick sofort aus
 *     Dreifachklick      : beim 2. Klick aus, beim 3. Klick wieder ein in Strobe
 *     kurzer Klick       : heller   (5 Stufen)
 *     halten             : dunkler, alle 0.7 s eine Stufe, ohne loszulassen
 *     15 min auf voller Stufe -> automatisch 1 Stufe runter (manuell wieder hoch moeglich)
 *   STROBE:
 *     Doppelklick        : beim 2. Klick sofort aus, ein 3. Klick wird ignoriert
 *     Klick / halten     : zurueck auf Dauerlicht
 *
 * PROGRAMM 2 "Einfach":
 *     Klick              : ein / aus (sofort), Einschalten immer auf "Standard"
 *     halten             : 3 Stufen im Kreis (Standard -> Max -> Klein -> Standard ...),
 *                          alle 0.7 s eine Stufe, solange gedrueckt.  Kein Strobe.
 *     Stufen: Klein = 20 %, Standard = 45 % (wie Stufe 4), Max = Stufe 5
 *
 * PROGRAMMWECHSEL (nur im Aus-Zustand):
 *     5 s halten, bis die Taster-LED dauerhaft leuchtet -> loslassen ->
 *     innerhalb 3 s dreimal schnell klicken -> Taster-LED blinkt 1x (Normal) bzw. 2x (Einfach)
 *
 *   Beim Einschalten wird der Akkustand automatisch auf der Taster-LED angezeigt.
 *
 * Schutz:
 *   Akku < 3.3 / 3.15 / 3.0 V (je 2 s) -> Helligkeit drosseln + Haupt-LED Doppelblink
 *   Akku < 2.8 V              -> jede Sekunde 1 Stufe runter, bis es reicht;
 *                                erst auf Stufe 1 (2 s lang) -> Licht aus
 *   Stufe 5 unter Last < 2.7 V -> ebenso Stufe fuer Stufe runter (Kaelte)
 *   Temperatur               -> Taster-LED blinkt umso schneller je heisser,
 *                               ab 75 C runter auf Stufe 4, ab 80 C auf Stufe 3
 *                               (sehr schnelles Blinken = gesperrt, frei unter 65 / 70 C);
 *                               wieder hoch nur von Hand (gesperrt bis abgekuehlt)
 *
 * Wenn aus: Power-Down-Sleep, Aufwachen per Pin-Interrupt am Taster.
 */

#include <Arduino.h>
#include <avr/sleep.h>
#include <util/atomic.h>
#include <EEPROM.h>

// ============================================================================
//  Konfiguration
// ============================================================================

// ---- Pins (alle auf PORTA) ----
#define BTN_bm   PIN6_bm
#define PWM_bm   PIN7_bm
#define TLED_bm  PIN3_bm

// ---- PWM fuer DIM: 5 MHz / 8 / (999+1) = 625 Hz (Datenblatt: 200 Hz..1 kHz ideal) ----
static const uint16_t PWM_TOP = 999;

// ---- Helligkeitsstufen in Promille (5 Stufen, grob logarithmisch) ----
// Stufe 5 = 965: mit Rsense 0.81 Ohm (235 mA statt 250 mA) zusammen ca. -10 % Leistung.
// Die Aus-Phase (56 us) ist zu kurz zum Messen -> Stufe 5 gilt als "unter Last" gemessen.
static const uint8_t  NUM_LEVELS  = 5;
static const uint16_t LEVELS[NUM_LEVELS] = { 30, 80, 200, 450, 965 };
static const uint8_t  START_LEVEL = 2;          // Stufe beim ersten Einschalten (0..4)

// Programm 2 "Einfach": nur die Stufen-Indizes 2, 3, 4 (20 %, 45 %, Max)
static const uint8_t  SIMPLE_LOW  = 2;
static const uint8_t  SIMPLE_STD  = 3;          // Einschalten immer hier

// ---- Taster-Timing [ms] ----
static const uint16_t DEBOUNCE_MS       = 25;
static const uint16_t CLICK_MAX_MS      = 400;   // kuerzer = Klick, laenger = halten
static const uint16_t HOLD_REPEAT_MS    = 700;   // beim Halten alle 0.7 s eine Stufe
static const uint16_t MULTICLICK_GAP_MS = 350;   // Pause, nach der ein Klick-Paket ausgewertet wird
static const uint16_t PROG_HOLD_MS      = 5000;  // Programmwechsel: im Aus-Zustand so lange halten ...
static const uint16_t PROG_ARM_MS       = 3000;  // ... dann innerhalb dieser Zeit 3x klicken

// ---- Sicherheit: nach so vielen Sekunden auf voller Stufe 1 Stufe runter ----
static const uint16_t FULL_TIMEOUT_S = 15 * 60;

// ---- Strobe [ms] ----
static const uint16_t STROBE_ON_MS  = 30;
static const uint16_t STROBE_OFF_MS = 50;

// ---- Akku [mV] ----
// Interne Referenz 1.1 V (Toleranz ein paar %). Wenn der angezeigte Wert nicht
// stimmt: VREF_MV = 1100 * U_echt / U_gemessen anpassen.
static const uint32_t VREF_MV          = 1094;  // kalibriert 2026-12-22: Anzeige 3,48 V, echt 3,46 V
// Drosselung in Schritten (jeder Schritt mit Doppelblink der Haupt-LED).
// Schritt i wird aktiv, wenn der Akku 2 s unter LOWBAT_MV[i] liegt -> max. Stufe LOWBAT_MAX[i].
// Drossel aufheben: nur im Aus-Zustand (ohne Last), ab LOWBAT_RESET_MV[i] faellt
// Schritt i wieder weg. Ohne diese Hysterese wuerde die Lampe dauernd zwischen
// gedrosselt und voll hin und her springen (Akku erholt sich beim Drosseln).
static const uint8_t  LOWBAT_STEPS = 3;
static const uint16_t LOWBAT_MV[LOWBAT_STEPS]       = { 3300, 3150, 3000 };
static const uint8_t  LOWBAT_MAX[LOWBAT_STEPS]      = {    3,    2,    0 };  // Index -> Stufe 4, 3, 1
static const uint16_t LOWBAT_RESET_MV[LOWBAT_STEPS] = { 3400, 3250, 3100 };
static const uint16_t CRITBAT_MV        = 2800;  // abschalten (Zelle bis 2,8 V nutzbar)
static const uint16_t BAT_FILTER_MS     = 2000;  // so lange muss die Schwelle unterschritten sein
// Unter CRITBAT_MV (oder Stufe 5 unter Last unter LOAD_MIN_MV) wird NICHT sofort
// abgeschaltet, sondern alle UV_STEP_MS eine Stufe runter, bis die Spannung reicht.
// Erst wenn Stufe 1 auch nicht reicht -> nach BAT_FILTER_MS aus.
static const uint16_t UV_STEP_MS        = 1000;
static const uint16_t LOAD_MIN_MV       = 2700;  // VDD unter Last auf Stufe 5 (LM3410: VIN min. 2,7 V)

// Akkuanzeige: Anzahl Blinker = 1 + Anzahl ueberschrittener Schwellen (1..6)
// Bereich 3.0 V (leer) .. 4.2 V (voll):
//   1: < 3.3 V | 2: 3.3-3.5 | 3: 3.5-3.65 | 4: 3.65-3.8 | 5: 3.8-4.0 | 6: >= 4.0 V
static const uint16_t BATT_STEPS_MV[5] = { 3300, 3500, 3650, 3800, 4000 };

// ---- Temperatur ----
// NTC 100k, B = 3950 (ANNAHME!), R8 = 100k nach VCC.  ADC-Wert (10 bit) bei 0,10,...,100 C
// berechnet mit: R = 100k*exp(B*(1/T - 1/298.15)), ADC = 1023 * R/(R+100k)
static const uint16_t NTC_TAB[11] = { 788, 684, 569, 456, 354, 270, 204, 153, 115, 87, 67 };

// Thermische Drosselung (mit Hysterese)
// Der NTC sitzt auf dem GND-Pad direkt neben dem LM3410, misst also die Platine beim
// Treiber. Der Chip selbst ist bei ~0.5 W Verlust und ~60 K/W rund 30 K waermer
// -> bei 80 C Platine ca. 110 C Sperrschicht (max. 125 C). Die COB wird NICHT gemessen.
// Beim Drosseln wird die eingestellte Stufe selbst runtergesetzt -> nach dem Abkuehlen
// springt die Lampe NICHT von selbst zurueck, man muss wieder hochschalten (gesperrt,
// solange es zu heiss ist: Freigabe erst THERM_HYST_C unter der Schwelle).
static const int8_t THERM_WARN_C  = 75;  // ab hier max. Stufe 4 (Index 3) - Einfach: Standard
static const int8_t THERM_HOT_C   = 80;  // ab hier max. Stufe 3 (Index 2) - Einfach: Klein
static const int8_t THERM_HYST_C  = 10;  // Freigabe: Stufe 5 unter 65 C, Stufe 4 unter 70 C

// Taster-LED Blinkperiode je nach Temperatur
//   < 40 C: Dauerlicht, 40..49: langsam, 50..59, ab 60 C: mittel
//   sehr schnell = Hitze-Sperre aktiv. Hoert das schnelle Blinken auf -> wieder hochschaltbar.
static const uint16_t TEMP_BLINK_PERIOD[4] = { 1600, 800, 400, 150 };

// ---- Laden (nur im Aus-Zustand) ----
// USB-5V ueber 100k/100k-Teiler an PA1, gemessen 1x pro Sekunde (RTC-PIT weckt aus dem
// Sleep). Laden/fertig zeigt der TP4056 selbst (rot/gruen), die blaue Taster-LED zeigt
// waehrend USB steckt den Akkustand (1..6 Blinker, wiederholt).
// "Fertig" fuer die blaue LED: Spannung steigt lange nicht mehr -> Anzeige aus.
static const uint16_t USB_ON_MV       = 4000;      // USB erkannt (Teiler -> 2,0 V an PA1)
static const uint16_t USB_OFF_MV      = 3000;      // USB weg (Hysterese)
static const uint16_t CHG_FULL_MIN_MV = 4050;      // "voll" erst ab dieser Spannung moeglich
static const uint16_t CHG_FLAT_MV     = 5;         // Anstieg kleiner als das gilt als "steigt nicht mehr"
static const uint16_t CHG_FLAT_S      = 20 * 60;   // so lange kein Anstieg -> voll
static const uint16_t CHG_MAX_S       = 10 * 3600; // Sicherheit: spaetestens dann Anzeige beenden
static const uint16_t CHG_GAP_MS      = 2000;      // Pause zwischen den Blink-Gruppen
// Beim Laden fliesst der Ladestrom durch Zelle, Kabel und Schutz-FETs -> gemessene Spannung
// ist um I_lade * R zu hoch. Fuer die Anzeige wird das abgezogen. (In der CV-Phase am Ende
// sinkt der Strom, da steht die Anzeige aber ohnehin schon auf 6.)
static const uint16_t CHG_I_MA        = 1000;      // TP4056-Ladestrom (R_PROG 1,2k -> 1 A, ANNAHME)
static const uint16_t BAT_R_MOHM      = 150;       // 100 mOhm Zelle+Kabel gemessen + ~50 Schutz-FETs/Platine
static const uint16_t CHG_COMP_MV     = (uint32_t)CHG_I_MA * BAT_R_MOHM / 1000;

// ============================================================================
//  Zeitbasis: TCB0, 1 ms Interrupt
// ============================================================================
static volatile uint16_t g_ms = 0;

ISR(TCB0_INT_vect) {
    TCB0.INTFLAGS = TCB_CAPT_bm;
    g_ms++;
}

static inline uint16_t now_ms() {
    uint16_t t;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { t = g_ms; }
    return t;
}

static inline uint16_t since(uint16_t t0, uint16_t now) { return (uint16_t)(now - t0); }

// RTC-PIT: 1-s-Takt, laeuft auch im Power-Down (Ladeerkennung)
static volatile bool g_pitTick = false;

ISR(RTC_PIT_vect) {
    RTC.PITINTFLAGS = RTC_PI_bm;
    g_pitTick = true;
}

// Pin-Change am Taster: nur zum Aufwachen
ISR(PORTA_PORT_vect) {
    PORTA.INTFLAGS = PORTA.INTFLAGS;
}

// ============================================================================
//  Hardware-Init
// ============================================================================
static void initTimers() {
    // 1-ms-Tick
    TCB0.CTRLA   = 0;
    TCB0.CCMP    = (F_CPU / 1000UL) - 1;
    TCB0.CTRLB   = TCB_CNTMODE_INT_gc;
    TCB0.INTCTRL = TCB_CAPT_bm;
    TCB0.CTRLA   = TCB_CLKSEL_CLKDIV1_gc | TCB_ENABLE_bm;

    // TCA0: Core-Konfiguration (Split-Mode) verwerfen, Single-Slope-PWM auf WO0 -> PA7
    TCA0.SINGLE.CTRLA   = 0;
    TCA0.SINGLE.CTRLESET = TCA_SINGLE_CMD_RESET_gc;
    TCA0.SINGLE.CTRLD   = 0;                       // kein Split-Mode
    PORTMUX.CTRLC       = PORTMUX_TCA00_bm;        // WO0 auf alternativen Pin PA7
    TCA0.SINGLE.PER     = PWM_TOP;
    TCA0.SINGLE.CMP0    = 0;
    TCA0.SINGLE.CTRLB   = TCA_SINGLE_WGMODE_SINGLESLOPE_gc;   // CMP0EN erst bei duty > 0
    TCA0.SINGLE.CTRLA   = TCA_SINGLE_CLKSEL_DIV8_gc | TCA_SINGLE_ENABLE_bm;

    // RTC-PIT: interner 1,024-kHz-Takt (OSCULP32K), Interrupt jede Sekunde
    while (RTC.STATUS > 0) {}
    RTC.CLKSEL = RTC_CLKSEL_INT1K_gc;
    while (RTC.PITSTATUS > 0) {}
    RTC.PITINTCTRL = RTC_PI_bm;
    RTC.PITCTRLA   = RTC_PERIOD_CYC1024_gc | RTC_PITEN_bm;
}

static void initAdc() {
    VREF.CTRLA   = VREF_ADC0REFSEL_1V1_gc;
    VREF.CTRLB   = VREF_ADC0REFEN_bm;
    ADC0.CTRLA   = 0;
    ADC0.CTRLB   = ADC_SAMPNUM_ACC16_gc;                                  // 16 Samples aufsummieren
    ADC0.CTRLC   = ADC_SAMPCAP_bm | ADC_REFSEL_VDDREF_gc | ADC_PRESC_DIV8_gc; // 625 kHz
    ADC0.CTRLD   = ADC_INITDLY_DLY32_gc;
    ADC0.SAMPCTRL = 10;                                                   // NTC-Teiler ist hochohmig
    ADC0.CTRLA   = ADC_ENABLE_bm;
}

static void initPins() {
    PORTA.DIRSET = PWM_bm | TLED_bm;
    PORTA.OUTCLR = PWM_bm | TLED_bm;
    PORTA.PIN6CTRL = PORT_PULLUPEN_bm | PORT_ISC_BOTHEDGES_gc;   // Taster, Wake-up
    PORTA.PIN2CTRL = PORT_ISC_INPUT_DISABLE_gc;                  // NTC (analog)
    PORTA.PIN1CTRL = PORT_ISC_INPUT_DISABLE_gc;                  // USB-Teiler (analog)
}

// ============================================================================
//  PWM / Ausgaenge
// ============================================================================
static uint16_t currentDuty = 0xFFFF;

static void setDuty(uint16_t permille) {
    if (permille == currentDuty) return;
    currentDuty = permille;
    if (permille == 0) {
        TCA0.SINGLE.CTRLB &= ~TCA_SINGLE_CMP0EN_bm;   // Pin wieder vom PORT gesteuert -> low
        PORTA.OUTCLR = PWM_bm;
    } else {
        // permille >= 1000 -> CMP0 > PER -> dauerhaft high
        TCA0.SINGLE.CMP0BUF = permille;
        TCA0.SINGLE.CTRLB |= TCA_SINGLE_CMP0EN_bm;
    }
}

static inline void setTasterLed(bool on) {
    if (on) PORTA.OUTSET = TLED_bm; else PORTA.OUTCLR = TLED_bm;
}

// ============================================================================
//  Messungen
// ============================================================================
static uint16_t adcConvert() {
    ADC0.INTFLAGS = ADC_RESRDY_bm;
    ADC0.COMMAND  = ADC_STCONV_bm;
    while (!(ADC0.INTFLAGS & ADC_RESRDY_bm)) {}
    return ADC0.RES;
}

static uint16_t adcRead(uint8_t muxpos) {
    ADC0.MUXPOS = muxpos;
    adcConvert();                               // erste Wandlung nach Mux-Wechsel verwerfen
    return adcConvert();                        // Summe von 16 Samples
}

// VDD = Vref * 1023 / ADC  (gemessen wird die interne 1.1 V gegen VDD als Referenz)
//
// Waehrend die LED-PWM laeuft, zieht der Booster im PWM-Puls ~2 A aus dem Akku und
// macht Rippel auf VDD -> Messung im Puls ist zu niedrig. Deshalb wird in der
// Aus-Phase der PWM gemessen (kurz nach dem Abschalten, Akku hat sich erholt).
// Auf Stufe 5 ist die Aus-Phase zu kurz -> Messung unter Last (vbatLoaded = true).
// Den Einbruch rechnet monitorUpdate() mit dem tatsaechlich gemessenen Wert zurueck.
static const uint16_t VBAT_SETTLE_TICKS = 60;    // ~100 us nach LED-aus warten (1 Tick = 1.6 us)
static const uint16_t VBAT_WIN_TICKS    = 40;    // Startfenster fuer die Messung
static const uint16_t VBAT_CONV_TICKS   = 120;   // ~190 us fuer 4 Samples

static bool vbatLoaded = false;   // letzte Messung war unter Last (Stufe 5)

static uint16_t readVbatMv() {
    ADC0.MUXPOS = ADC_MUXPOS_INTREF_gc;
    adcConvert();                               // verwerfen (Mux/Referenz einschwingen)

    uint16_t acc;
    bool     sag   = false;
    bool     pwmOn = TCA0.SINGLE.CTRLB & TCA_SINGLE_CMP0EN_bm;
    uint16_t cmp   = TCA0.SINGLE.CMP0;

    if (pwmOn && cmp + VBAT_SETTLE_TICKS + VBAT_WIN_TICKS + VBAT_CONV_TICKS <= PWM_TOP) {
        uint16_t lo = cmp + VBAT_SETTLE_TICKS;
        uint16_t hi = lo + VBAT_WIN_TICKS;
        uint16_t c;
        ADC0.CTRLB = ADC_SAMPNUM_ACC4_gc;       // kurz genug fuer die Aus-Phase
        do { c = TCA0.SINGLE.CNT; } while (c < lo || c >= hi);
        acc = adcConvert() * 4;                 // auf 16er-Summe skalieren
        ADC0.CTRLB = ADC_SAMPNUM_ACC16_gc;
    } else {
        acc = adcConvert();
        sag = pwmOn;                            // keine nutzbare Aus-Phase -> unter Last gemessen
    }

    vbatLoaded = sag;
    if (acc == 0) return 0xFFFF;
    return (uint16_t)((VREF_MV * 1023UL * 16UL) / acc);
}

static int8_t ntcToCelsius(uint16_t adc) {
    if (adc >= NTC_TAB[0]) return 0;            // <= 0 C (oder NTC offen)
    for (uint8_t i = 1; i < 11; i++) {
        if (adc >= NTC_TAB[i]) {
            uint16_t hi = NTC_TAB[i - 1], lo = NTC_TAB[i];
            return (int8_t)((i - 1) * 10 + ((hi - adc) * 10) / (hi - lo));
        }
    }
    return 100;                                 // >= 100 C (oder NTC Kurzschluss)
}

static int8_t readTempC() {
    return ntcToCelsius(adcRead(ADC_MUXPOS_AIN2_gc) / 16);
}

// ============================================================================
//  Zustand
// ============================================================================
enum Mode : uint8_t { MODE_OFF, MODE_ON, MODE_STROBE };

static Mode     mode      = MODE_OFF;
static uint8_t  level     = START_LEVEL;
static uint16_t strobeT0  = 0;

static uint16_t vbatMv    = 4000;   // gefiltert
static int8_t   tempC     = 25;     // gefiltert
static uint8_t  lowStage  = 0;      // Akku-Drossel: 0 = keine, 1..3 = Schritt (max. Stufe 4 / 3 / 1)
static uint8_t  thermMax  = NUM_LEVELS - 1;
static uint8_t  uvMax     = NUM_LEVELS - 1;  // Unterspannung: max. Stufe (bis zum Ausschalten)
static bool     vbatFresh = false;  // naechste Akkumessung ungefiltert uebernehmen

// Einbruch auf Stufe 5: wird jedes Mal gemessen, wenn Stufe 5 startet
// (Spannung kurz vorher ohne Last minus Spannung nach SAG_SETTLE_MS unter Last).
// Damit ist Kaelte / Innenwiderstand automatisch drin - ohne Temperatur-Annahme.
static const uint16_t SAG_SETTLE_MS = 300;
static const uint16_t SAG_MAX_MV    = 1000;
static uint16_t sagMv;              // gemessener Einbruch
static uint16_t sagRefMv;           // Akkuspannung ohne Last beim Start von Stufe 5
static uint16_t fullOnT;            // Start von Stufe 5
static bool     sagPending = false; // Einbruch noch nicht gemessen -> Last-Messungen verwerfen
static bool     wasFull    = false;
static uint16_t vloadMv    = 0xFFFF;  // VDD unter Last (nur Stufe 5, sonst 0xFFFF)
static uint16_t lowSince, critSince;
static uint16_t lastMeasT = 0;
static uint16_t secT;               // 1-s-Raster fuer den Vollgas-Timer
static uint16_t fullSec = 0;        // Sekunden ununterbrochen auf voller Stufe
static bool     measToggle = false;

// Doppelblink der Haupt-LED
static bool     blinkActive = false;
static uint16_t blinkT0;

// Akkuanzeige auf Taster-LED
static bool     battShowActive = false;
static uint16_t battShowT0;
static uint8_t  battShowCount;

// Kurze, knackige Blitzer (an deutlich kuerzer als aus) -> unterscheidbar von der
// Temperaturanzeige, die immer 50:50 blinkt. Die Dunkelpause davor/danach trennt zusaetzlich.
static const uint16_t BATT_PAUSE_MS = 1000;  // Pause davor und danach
static const uint16_t BATT_ON_MS    = 120;
static const uint16_t BATT_OFF_MS   = 180;

// Laden
//   CHG_NONE:   kein USB
//   CHG_ACTIVE: USB steckt, Akkustand wird angezeigt
//   CHG_DONE:   USB steckt, Akku voll -> blaue LED aus (gruene TP4056-LED zeigt "fertig")
enum ChgState : uint8_t { CHG_NONE, CHG_ACTIVE, CHG_DONE };
static ChgState chgState  = CHG_NONE;
static bool     usbPresent = false;
static uint16_t chgMaxMv;           // hoechster Wert waehrend der Ladung
static uint16_t chgS, chgFlatS;     // Ladedauer / Sekunden ohne Anstieg
static uint8_t  chgLevel;           // Akkustand 1..6 fuer die Anzeige
static uint16_t chgT0;              // Start der aktuellen Blink-Gruppe

// Nur im Aus-Zustand (Messung ohne Last): Drossel schrittweise aufheben
static void releaseLowStage() {
    while (lowStage && vbatMv >= LOWBAT_RESET_MV[lowStage - 1]) lowStage--;
}

static uint8_t maxLevel() {
    uint8_t m = thermMax < uvMax ? thermMax : uvMax;
    if (lowStage && LOWBAT_MAX[lowStage - 1] < m) m = LOWBAT_MAX[lowStage - 1];
    return m;
}

static void startDoubleBlink(uint16_t now) {
    blinkActive = true;
    blinkT0 = now;
}

static void setMode(Mode m, uint16_t now) {
    mode = m;
    blinkActive = false;
    strobeT0 = now;
    lowSince = critSince = now;
    secT = now;
    fullSec = 0;
    chgState = CHG_NONE;            // Ladeanzeige nur im Aus-Zustand (startet nach dem Ausschalten neu)
    if (m != MODE_OFF && lowStage) startDoubleBlink(now);  // Erinnerung: Akku schwach
}

static uint8_t battLevel(uint16_t mv) {
    uint8_t n = 1;
    for (uint8_t i = 0; i < 5; i++)
        if (mv >= BATT_STEPS_MV[i]) n++;
    return n;
}

// n kurze Blitzer auf der Taster-LED (Akkustand bzw. Programmnummer)
static void startBlinkCount(uint8_t n, uint16_t now) {
    battShowCount  = n;
    battShowT0     = now;
    battShowActive = true;
}

static void startBatteryDisplay(uint16_t now) {
    startBlinkCount(battLevel(vbatMv), now);
}

// Programm: 0 = Normal, 1 = Einfach (EEPROM-Adresse 0; leer/0xFF = Normal)
static uint8_t  prog = 0;
static bool     progArm = false;    // 5 s gehalten -> wartet auf 3 Klicks
static uint16_t progArmT;

// ============================================================================
//  Taster-Aktionen
// ============================================================================
static void turnOn(Mode m, uint16_t now) {
    // vbatMv ist hier frisch und ohne Last gemessen (nach dem Aufwachen bzw. im Aus-Zustand)
    if (vbatMv < CRITBAT_MV) {
        startBatteryDisplay(now);   // Akku leer: gar nicht einschalten, nur 1 Blinker
        return;
    }
    // Drossel-Schritt gleich passend zur Spannung setzen (nicht erst nach 2 s je Schritt)
    while (lowStage < LOWBAT_STEPS && vbatMv < LOWBAT_MV[lowStage]) lowStage++;
    uvMax   = NUM_LEVELS - 1;           // Unterspannungs-Drossel neu probieren (z.B. wieder warm)
    vloadMv = 0xFFFF;
    setMode(m, now);
    startBatteryDisplay(now);       // Akkustand auf der Taster-LED (Messung noch ohne Last)
}

// Modus beim ersten Klick eines Klick-Pakets
static Mode seqMode;

// Wird SOFORT bei jedem Klick aufgerufen (n = wievielter Klick im Paket)
static void onClickImmediate(uint8_t n, uint16_t now) {
    if (progArm) {                                  // Programmwechsel: 3 Klicks zaehlen
        seqMode  = MODE_OFF;                        //   -> onClicksDone tut nichts
        progArmT = now;
        if (n >= 3) {
            progArm = false;
            prog ^= 1;
            EEPROM.update(0, prog);
            startBlinkCount(prog + 1, now);         // 1 Blinker = Normal, 2 = Einfach
        }
        return;
    }

    if (prog) {                                     // Einfach: jeder Klick ein / aus
        seqMode = MODE_OFF;
        if (mode == MODE_OFF) { level = SIMPLE_STD; turnOn(MODE_ON, now); }
        else                  setMode(MODE_OFF, now);
        return;
    }

    if (n == 1) seqMode = mode;

    switch (seqMode) {
    case MODE_OFF:
        if (n == 2)      turnOn(MODE_ON, now);      // 2. Klick: sofort ein, normal, letzte Stufe
        else if (n == 3 && mode != MODE_OFF)        // 3. Klick gleich hinterher: Strobe
                         setMode(MODE_STROBE, now); //   (nicht, wenn Einschalten verweigert wurde)
        break;                                      // 1. und ab 4. Klick: nichts
    case MODE_STROBE:
        if (n == 2)      setMode(MODE_OFF, now);    // 2. Klick: sofort aus, 3. wird ignoriert
        break;
    case MODE_ON:
        if (n == 2)      setMode(MODE_OFF, now);    // 2. Klick: sofort aus
        else if (n == 3 && vbatMv >= CRITBAT_MV)    // 3. Klick gleich hinterher: wieder ein, Strobe
                         setMode(MODE_STROBE, now);
        break;
    }
}

// Wird aufgerufen, wenn das Klick-Paket fertig ist (Pause nach dem letzten Klick)
static void onClicksDone(uint8_t n, uint16_t now) {
    if (seqMode == MODE_ON) {
        if (n == 1) {
            if (level < maxLevel())  level++;       // heller
            else if (maxLevel() < NUM_LEVELS - 1)
                                     startDoubleBlink(now);  // gesperrt (Akku/Hitze) -> Doppelblink
        }                                           // 2 und 3 Klicks: schon sofort erledigt
    } else if (seqMode == MODE_STROBE && n == 1) {
        setMode(MODE_ON, now);                      // Strobe -> normal
    }
}

// Beim Halten: nach CLICK_MAX_MS und dann alle HOLD_REPEAT_MS aufgerufen.
// pressMode = Modus beim Druecken, held = Dauer seit dem Druecken
static void onHoldStep(Mode pressMode, uint16_t held, uint16_t now) {
    if (pressMode == MODE_OFF) {                    // aus: nur Programmwechsel
        if (mode == MODE_OFF && held >= PROG_HOLD_MS) {
            progArm  = true;                        // Taster-LED leuchtet -> loslassen, 3x klicken
            progArmT = now;
        }
        return;
    }
    if (pressMode == MODE_STROBE) {                 // Strobe -> normal (einmal, nicht weiter dimmen)
        if (mode == MODE_STROBE) setMode(MODE_ON, now);
        return;
    }
    if (mode != MODE_ON) return;
    uint8_t m = maxLevel();
    if (prog) {                                     // Einfach: Standard -> Max -> Klein -> Standard
        uint8_t next = level + 1;
        level = (next > m || next >= NUM_LEVELS) ? SIMPLE_LOW : next;
    } else {                                        // Normal: dunkler
        if (level > m) level = m;
        if (level > 0) level--;
    }
}

// ============================================================================
//  Taster-Auswertung
// ============================================================================
static bool     btnRaw = false, btnStable = false, holdFired = false;
static uint16_t btnChangeT, pressT0, holdT, releaseT;
static uint8_t  clicks = 0;
static Mode     pressMode;

static void buttonUpdate(uint16_t now) {
    bool raw = !(PORTA.IN & BTN_bm);   // gedrueckt = low
    if (raw != btnRaw) { btnRaw = raw; btnChangeT = now; }

    if (raw != btnStable && since(btnChangeT, now) >= DEBOUNCE_MS) {
        btnStable = raw;
        if (btnStable) {                          // gedrueckt
            pressT0 = holdT = now;
            holdFired = false;
            pressMode = mode;
        } else if (holdFired) {                   // losgelassen nach Halten
            if (progArm) progArmT = now;          //   3-s-Fenster fuer die Klicks ab jetzt
        } else {                                  // losgelassen: Klick
            if (clicks < 255) clicks++;
            releaseT = now;
            onClickImmediate(clicks, now);
        }
    }

    // Halten: erster Schritt nach CLICK_MAX_MS, dann alle HOLD_REPEAT_MS
    if (btnStable && since(holdT, now) >= (holdFired ? HOLD_REPEAT_MS : CLICK_MAX_MS)) {
        holdT = now;
        holdFired = true;
        clicks = 0;
        onHoldStep(pressMode, since(pressT0, now), now);
    }

    // Programmwechsel nicht abgeschlossen -> abbrechen
    if (progArm && !btnStable && since(progArmT, now) >= PROG_ARM_MS) progArm = false;

    if (!btnStable && clicks && since(releaseT, now) >= MULTICLICK_GAP_MS) {
        uint8_t n = clicks;
        clicks = 0;
        onClicksDone(n, now);
    }
}

// ============================================================================
//  Ueberwachung Akku / Temperatur
// ============================================================================
static void updateThermalLimit() {
    uint8_t m = thermMax;
    if (tempC >= THERM_HOT_C)                         m = 2;   // max. Stufe 3
    else if (tempC >= THERM_WARN_C && m > 3)          m = 3;   // max. Stufe 4
    if (m == 2 && tempC < THERM_HOT_C - THERM_HYST_C)  m = 3;  // Freigabe mit Hysterese
    if (m == 3 && tempC < THERM_WARN_C - THERM_HYST_C) m = NUM_LEVELS - 1;
    thermMax = m;
    if (level > m) level = m;   // Stufe selbst runter -> nach dem Abkuehlen kein Zurueckspringen
}

static void monitorUpdate(uint16_t now) {
    // alle 125 ms abwechselnd Akku und Temperatur messen
    if (since(lastMeasT, now) >= 125) {
        lastMeasT = now;
        measToggle = !measToggle;
        if (measToggle) {
            uint16_t v   = readVbatMv();
            bool     use = true;
            if (vbatLoaded) {                   // Stufe 5: unter Last gemessen
                if (sagPending) {
                    if (since(fullOnT, now) >= SAG_SETTLE_MS) {
                        sagPending = false;     // Einbruch jetzt messen
                        uint16_t s = sagRefMv > v ? sagRefMv - v : 0;
                        sagMv = s < SAG_MAX_MV ? s : SAG_MAX_MV;
                    } else {
                        use = false;            // noch nicht eingeschwungen -> verwerfen
                    }
                }
                if (use) { vloadMv = v; v += sagMv; }
            } else {
                vloadMv = 0xFFFF;
            }
            if (use) {
                if (vbatFresh) { vbatMv = v; vbatFresh = false; }
                else           vbatMv = (uint16_t)(((uint32_t)vbatMv * 3 + v) / 4);
            }
        } else {
            int8_t t = readTempC();
            tempC = (int8_t)(((int16_t)tempC * 3 + t + 2) / 4);
            updateThermalLimit();
        }
    }

    // Vollgas-Timer: nur Dauerlicht und nur wenn wirklich die volle Stufe leuchtet
    if (since(secT, now) >= 1000) {
        secT += 1000;
        if (mode == MODE_ON && level >= NUM_LEVELS - 1 && maxLevel() >= NUM_LEVELS - 1) {
            if (++fullSec >= FULL_TIMEOUT_S) {
                level = NUM_LEVELS - 2;     // 1 Stufe runter, manuell wieder hoch moeglich
                fullSec = 0;
            }
        } else {
            fullSec = 0;
        }
    }

    if (mode != MODE_OFF) {
        // Akku schwach -> naechsten Drossel-Schritt + Doppelblink
        if (lowStage < LOWBAT_STEPS && vbatMv < LOWBAT_MV[lowStage]) {
            if (since(lowSince, now) >= BAT_FILTER_MS) {
                lowStage++;
                lowSince = now;
                startDoubleBlink(now);
            }
        } else {
            lowSince = now;
        }
        // Unterspannung: Stufe fuer Stufe runter, bis es reicht; erst auf Stufe 1 -> aus
        uint8_t lim  = maxLevel();
        uint8_t eff  = (mode == MODE_ON && level < lim) ? level : lim;
        bool    crit = vbatMv < CRITBAT_MV;
        if (eff > 0 && (crit || vloadMv < LOAD_MIN_MV)) {
            if (since(critSince, now) >= UV_STEP_MS) {
                uvMax     = eff - 1;
                critSince = now;
                vbatFresh = true;           // neue Stufe: naechste Messung direkt uebernehmen
                vloadMv   = 0xFFFF;
                startDoubleBlink(now);
            }
        } else if (crit && eff == 0) {
            if (since(critSince, now) >= BAT_FILTER_MS) {
                setMode(MODE_OFF, now);
            }
        } else {
            critSince = now;
        }
    } else {
        lowSince = critSince = now;
        releaseLowStage();
    }
}

// ============================================================================
//  Ladeerkennung: 1x pro Sekunde im Aus-Zustand aufrufen
// ============================================================================
// USB-Spannung: Teiler 1:2 an PA1, ADC-Referenz ist VDD (= Akku, vbat in mV)
static uint16_t readUsbMv(uint16_t vbat) {
    uint32_t acc = adcRead(ADC_MUXPOS_AIN1_gc);            // Summe von 16 Samples
    return (uint16_t)(acc * vbat * 2UL / (1023UL * 16UL));
}

static void chargeTick(uint16_t now) {
    if (mode != MODE_OFF) return;
    uint16_t v = readVbatMv();                  // ungefiltert, PWM ist aus -> ohne Last
    uint16_t u = readUsbMv(v);

    if (usbPresent) { if (u < USB_OFF_MV) usbPresent = false; }
    else            { if (u > USB_ON_MV)  usbPresent = true;  }

    if (!usbPresent) {                          // abgesteckt
        chgState = CHG_NONE;
        return;
    }
    chgLevel = battLevel(v - CHG_COMP_MV);      // Ladestrom x Innenwiderstand abziehen

    switch (chgState) {
    case CHG_NONE:                              // gerade angesteckt (oder Lampe ausgeschaltet)
        chgState = CHG_ACTIVE;
        chgS = chgFlatS = 0;
        chgMaxMv = v;
        chgT0 = now;
        break;

    case CHG_ACTIVE:
        if (v > chgMaxMv + CHG_FLAT_MV) { chgMaxMv = v; chgFlatS = 0; }
        else                              chgFlatS++;
        if ((chgMaxMv >= CHG_FULL_MIN_MV && chgFlatS >= CHG_FLAT_S) || ++chgS >= CHG_MAX_S)
            chgState = CHG_DONE;                // voll (bzw. Notbremse) -> blaue LED aus
        break;

    case CHG_DONE:                              // bleibt so, bis USB abgesteckt wird
        break;
    }
}

// ============================================================================
//  Ausgaenge berechnen
// ============================================================================
static void outputUpdate(uint16_t now) {
    uint8_t  lim  = maxLevel();
    uint8_t  lvl  = level < lim ? level : lim;
    uint16_t duty = 0;

    if (mode == MODE_ON) {
        duty = LEVELS[lvl];
    } else if (mode == MODE_STROBE) {
        uint16_t ph = since(strobeT0, now) % (STROBE_ON_MS + STROBE_OFF_MS);
        // Strobe blitzt mit der hoechsten erlaubten Stufe: normal 100 %, bei schwachem
        // Akku dieselben Drossel-Stufen wie im Normalbetrieb (45 % -> 20 % -> 3 %)
        duty = (ph < STROBE_ON_MS) ? LEVELS[lim] : 0;
    }

    // Doppelblink: aus-an-aus-an-aus, je 120 ms
    if (blinkActive) {
        uint16_t e = since(blinkT0, now);
        if (e >= 600) blinkActive = false;
        else          duty = ((e / 120) & 1) ? LEVELS[lvl] : 0;
    }

    // Start von Stufe 5: Spannung ohne Last merken, Einbruch nach SAG_SETTLE_MS messen
    bool full = duty >= LEVELS[NUM_LEVELS - 1];
    if (full && !wasFull) {
        sagRefMv   = vbatMv;
        fullOnT    = now;
        sagPending = true;
    }
    wasFull = full;
    setDuty(duty);

    // Taster-LED
    bool tled = false;
    if (progArm) {
        tled = true;                                              // Programmwechsel bereit
    } else if (battShowActive) {
        uint16_t e = since(battShowT0, now);
        uint16_t blinkLen = battShowCount * (BATT_ON_MS + BATT_OFF_MS);
        if (e < BATT_PAUSE_MS) {
            tled = false;                                         // Pause davor
        } else if (e < BATT_PAUSE_MS + blinkLen) {
            tled = ((e - BATT_PAUSE_MS) % (BATT_ON_MS + BATT_OFF_MS)) < BATT_ON_MS;
        } else if (e < BATT_PAUSE_MS + blinkLen + BATT_PAUSE_MS) {
            tled = false;                                         // Pause danach
        } else {
            battShowActive = false;
        }
    } else if (mode == MODE_OFF && chgState == CHG_ACTIVE) {
        // Laden: Akkustand als 1..6 kurze Blitzer (wie die normale Akkuanzeige), Pause, wiederholen
        uint16_t shortP = BATT_ON_MS + BATT_OFF_MS;
        uint16_t blinks = (uint16_t)chgLevel * shortP;
        uint16_t e      = since(chgT0, now);
        if (e >= blinks + CHG_GAP_MS) { chgT0 = now; e = 0; }  // neue Gruppe, aktueller Akkustand
        tled = (e < blinks) && ((e % shortP) < BATT_ON_MS);
    } else if (mode != MODE_OFF) {
        // Temperaturanzeige
        if (tempC < 40 && thermMax == NUM_LEVELS - 1) {
            tled = true;
        } else {
            uint8_t idx = (thermMax < NUM_LEVELS - 1) ? 3                       // gesperrt
                        : (tempC >= 60) ? 2 : (uint8_t)((tempC - 40) / 10);
            uint16_t p = TEMP_BLINK_PERIOD[idx];
            tled = (now % p) < (p / 2);
        }
    }
    setTasterLed(tled);
}

// ============================================================================
//  Sleep
// ============================================================================
static bool canSleep() {
    return mode == MODE_OFF && !btnRaw && !btnStable && clicks == 0 &&
           !battShowActive && !blinkActive && chgState != CHG_ACTIVE && !progArm;
}

static void goToSleep() {
    setDuty(0);
    setTasterLed(false);
    ADC0.CTRLA = 0;
    VREF.CTRLB = 0;
    TCB0.CTRLA = 0;

    set_sleep_mode(SLEEP_MODE_PWR_DOWN);
    cli();
    if (PORTA.IN & BTN_bm) {          // Taster nicht gedrueckt -> schlafen
        sleep_enable();
        sei();
        sleep_cpu();                  // ... wacht per PORTA-Interrupt auf
        sleep_disable();
    }
    sei();

    TCB0.CTRLA = TCB_CLKSEL_CLKDIV1_gc | TCB_ENABLE_bm;
    initAdc();
    if (g_pitTick && (PORTA.IN & BTN_bm)) return;   // nur RTC-Wecker: chargeTick misst selbst

    vbatMv = readVbatMv();            // frischer Wert (z.B. fuer Akkuanzeige aus dem Aus-Zustand)
    tempC  = readTempC();
    updateThermalLimit();
    releaseLowStage();
}

// ============================================================================
//  Arduino
// ============================================================================
void setup() {
    initPins();
    initTimers();
    initAdc();
    sei();

    prog = (EEPROM.read(0) == 1);       // leer (0xFF, z.B. nach dem Flashen) = Normal

    vbatMv = readVbatMv();
    tempC  = readTempC();
    updateThermalLimit();

    uint16_t t = now_ms();
    lowSince = critSince = lastMeasT = btnChangeT = t;
}

void loop() {
    uint16_t now = now_ms();
    buttonUpdate(now);
    monitorUpdate(now);
    if (g_pitTick) {                  // 1-s-Takt der RTC
        g_pitTick = false;
        chargeTick(now);
    }
    outputUpdate(now);

    if (canSleep()) goToSleep();
}
