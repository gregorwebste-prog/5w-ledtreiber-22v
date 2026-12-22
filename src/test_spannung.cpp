/*
 * TESTPROGRAMM: Akkuspannung auf der Taster-LED anzeigen (zum Vergleichen mit dem Multimeter)
 *
 * Bauen / flashen:   pio run -e testspannung -t upload
 * Zurueck zur Lampe: pio run -e ATtiny402 -t upload
 *
 * Haupt-LED:
 *   Klick = Haupt-LED an/aus, ganz schwach (3 %, wie Stufe 1).
 *   Startet AUS (damit sie nicht schon am Programmer angeht).
 *   Geht von selbst aus, wenn der Akku unter 2,9 V faellt.
 *
 * Taster-LED zeigt die gemessene Spannung, gerundet auf 0,01 V. Die "3," wird weggelassen:
 *   1. Ziffer (Zehntel)    -> so oft blinken, Pause 1,5 s
 *   2. Ziffer (Hundertstel) -> so oft blinken, Pause 3 s, dann von vorn (neuer Messwert)
 *   Ziffer 0 = EIN langer Blinker (1 s)
 *   Beispiel 3,47 V: 4x blinken - Pause - 7x blinken - lange Pause
 *   Liegt die Spannung NICHT bei 3,xx V (also >= 4,0 oder < 3,0 V), kommt vorher
 *   ein schnelles Flackern (8 kurze Blitze).
 *
 * Gemessen wird wie in der Firmware: interne 1,1-V-Referenz gegen VDD, bei
 * eingeschalteter LED in der PWM-Pause. Weicht der Wert vom Multimeter ab:
 *   VREF_MV (hier UND in main.cpp) = 1100 * U_Multimeter / U_angezeigt
 */

#include <Arduino.h>
#include <util/atomic.h>

#define BTN_bm   PIN6_bm
#define PWM_bm   PIN7_bm
#define TLED_bm  PIN3_bm

static const uint32_t VREF_MV  = 1094;   // wie in main.cpp (kalibriert)
static const uint16_t PWM_TOP  = 999;    // 625 Hz
static const uint16_t LED_DUTY = 30;     // 3 %
static const uint16_t MIN_MV   = 2900;

// ---- 1-ms-Tick ----
static volatile uint16_t g_ms = 0;
ISR(TCB0_INT_vect) { TCB0.INTFLAGS = TCB_CAPT_bm; g_ms++; }
static uint16_t now_ms() { uint16_t t; ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { t = g_ms; } return t; }
static inline uint16_t since(uint16_t t0, uint16_t now) { return (uint16_t)(now - t0); }

// ---- ADC ----
static uint16_t adcConvert() {
    ADC0.INTFLAGS = ADC_RESRDY_bm;
    ADC0.COMMAND  = ADC_STCONV_bm;
    while (!(ADC0.INTFLAGS & ADC_RESRDY_bm)) {}
    return ADC0.RES;
}

// VDD in mV; bei laufender PWM in der Aus-Phase messen (~100 us nach LED-aus)
static uint16_t readVbatMv() {
    ADC0.MUXPOS = ADC_MUXPOS_INTREF_gc;
    adcConvert();                                   // verwerfen
    uint16_t acc;
    if (TCA0.SINGLE.CTRLB & TCA_SINGLE_CMP0EN_bm) {
        uint16_t lo = TCA0.SINGLE.CMP0 + 60, hi = lo + 40, c;
        ADC0.CTRLB = ADC_SAMPNUM_ACC4_gc;
        do { c = TCA0.SINGLE.CNT; } while (c < lo || c >= hi);
        acc = adcConvert() * 4;
        ADC0.CTRLB = ADC_SAMPNUM_ACC16_gc;
    } else {
        acc = adcConvert();
    }
    if (acc == 0) return 0xFFFF;
    return (uint16_t)((VREF_MV * 1023UL * 16UL) / acc);
}

static void setLed(bool on) {
    if (on) { TCA0.SINGLE.CMP0BUF = LED_DUTY; TCA0.SINGLE.CTRLB |= TCA_SINGLE_CMP0EN_bm; }
    else    { TCA0.SINGLE.CTRLB &= ~TCA_SINGLE_CMP0EN_bm; PORTA.OUTCLR = PWM_bm; }
}

// ---- Blinkfolge fuer die Taster-LED ----
static uint16_t segOn[30], segOff[30];
static uint8_t  nSeg = 0, seg = 0;
static uint16_t segT0;

static void addSeg(uint16_t on, uint16_t off) { segOn[nSeg] = on; segOff[nSeg] = off; nSeg++; }

static void addDigit(uint8_t d, uint16_t pauseAfter) {
    if (d == 0) addSeg(1000, 400);
    else for (uint8_t i = 0; i < d; i++) addSeg(250, 400);
    segOff[nSeg - 1] = pauseAfter;
}

static void buildDisplay(uint16_t mv) {
    nSeg = 0;
    uint16_t cv = (mv + 5) / 10;                    // Hundertstel Volt, z.B. 347
    if (cv / 100 != 3) {                            // nicht 3,xx V -> Flackern vorweg
        for (uint8_t i = 0; i < 8; i++) addSeg(60, 60);
        segOff[nSeg - 1] = 1500;
    }
    addDigit((cv / 10) % 10, 1500);
    addDigit(cv % 10, 3000);
}

// ---- Programm ----
static uint16_t vbat;
static bool     ledOn = false;
static bool     btnRaw = false, btnStable = false;
static uint16_t btnT, measT;

void setup() {
    PORTA.DIRSET = PWM_bm | TLED_bm;
    PORTA.OUTCLR = PWM_bm | TLED_bm;
    PORTA.PIN6CTRL = PORT_PULLUPEN_bm;

    TCB0.CCMP    = (F_CPU / 1000UL) - 1;
    TCB0.CTRLB   = TCB_CNTMODE_INT_gc;
    TCB0.INTCTRL = TCB_CAPT_bm;
    TCB0.CTRLA   = TCB_CLKSEL_CLKDIV1_gc | TCB_ENABLE_bm;

    TCA0.SINGLE.CTRLA    = 0;
    TCA0.SINGLE.CTRLESET = TCA_SINGLE_CMD_RESET_gc;
    TCA0.SINGLE.CTRLD    = 0;
    PORTMUX.CTRLC        = PORTMUX_TCA00_bm;        // WO0 -> PA7
    TCA0.SINGLE.PER      = PWM_TOP;
    TCA0.SINGLE.CTRLB    = TCA_SINGLE_WGMODE_SINGLESLOPE_gc;
    TCA0.SINGLE.CTRLA    = TCA_SINGLE_CLKSEL_DIV8_gc | TCA_SINGLE_ENABLE_bm;

    VREF.CTRLA    = VREF_ADC0REFSEL_1V1_gc;
    VREF.CTRLB    = VREF_ADC0REFEN_bm;
    ADC0.CTRLB    = ADC_SAMPNUM_ACC16_gc;
    ADC0.CTRLC    = ADC_SAMPCAP_bm | ADC_REFSEL_VDDREF_gc | ADC_PRESC_DIV8_gc;
    ADC0.CTRLD    = ADC_INITDLY_DLY32_gc;
    ADC0.SAMPCTRL = 10;
    ADC0.CTRLA    = ADC_ENABLE_bm;
    sei();

    vbat  = readVbatMv();
    segT0 = btnT = measT = now_ms();
    addSeg(0, 1000);                                // 1 s dunkel, dann erste Anzeige
}

void loop() {
    uint16_t now = now_ms();

    // Taster: Klick (Druecken) schaltet die Haupt-LED
    bool raw = !(PORTA.IN & BTN_bm);
    if (raw != btnRaw) { btnRaw = raw; btnT = now; }
    if (raw != btnStable && since(btnT, now) >= 25) {
        btnStable = raw;
        if (btnStable) ledOn = !ledOn && vbat >= MIN_MV;
    }

    // alle 250 ms messen, gleitender Mittelwert
    if (since(measT, now) >= 250) {
        measT = now;
        vbat = (uint16_t)(((uint32_t)vbat * 3 + readVbatMv()) / 4);
        if (vbat < MIN_MV) ledOn = false;
    }
    setLed(ledOn);

    // Taster-LED: Blinkfolge abspielen, danach mit aktuellem Wert neu aufbauen
    uint16_t e = since(segT0, now);
    if (e >= segOn[seg] + segOff[seg]) {
        segT0 = now;
        e = 0;
        if (++seg >= nSeg) { buildDisplay(vbat); seg = 0; }
    }
    if (e < segOn[seg]) PORTA.OUTSET = TLED_bm; else PORTA.OUTCLR = TLED_bm;
}
