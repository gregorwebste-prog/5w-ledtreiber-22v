# 5W LED-Treiber 22V – ATtiny402 Firmware

Firmware für eine akkubetriebene Lampe mit 5-W-COB-LED (Hongli **HL-LM002H384W-7B2C7**, 7s2p, ~22 V).
Der Boost-Treiber **LM3410XSD** wird vom **ATtiny402** über den DIM-Pin per PWM gedimmt.
Bedienung über einen Taster mit eigener Taster-LED.

---

## Hardware

| Baugruppe | Bauteil | Funktion |
|---|---|---|
| Akku | 1× Li-Ion 18650, EVE 3500 mAh | VCC_Batt (2,8 … 4,2 V) |
| Akkuschutz | DW01A + FS8205A | Über-/Tiefentladung, Überstrom |
| Laden | TP4056 über USB-C | 5 V → Akku, Status-LEDs D5 (grün) / D6 (rot) |
| µC | ATtiny402 | VDD = VCC_Batt direkt |
| LED-Treiber | LM3410XSD (1,6 MHz Boost) | Konstantstrom für COB |
| LED | COB 13,5 × 13,5 mm | VF 20–25 V @ 300 mA, max. 300 mA / 6,7 W, Ts max. 85 °C |

### Bauteilliste (soweit bekannt)

| Ref. | Bauteil | Wert / Typ | Bemerkung |
|---|---|---|---|
| U (µC) | ATtiny402 | SOIC-8 | megaTinyCore, 5 MHz intern |
| U (Treiber) | LM3410XSD | WSON-6, TI | Boost-LED-Treiber, VFB 190 mV, ISW-Limit min. 2,1 A, SW max. 24 V (abs. 26,5 V) |
| U (Laden) | TP4056 | SOP-8 | Li-Ion-Lader 4,2 V, über USB-C |
| U (Schutz) | DW01A + FS8205A | | Akkuschutz (Über-/Tiefentladung, Überstrom) |
| LED | Hongli HL-LM002H384W-7B2C7 | COB 7s2p, 13,5 × 13,5 mm | ~22 V, max. 300 mA |
| Rsense | 0,25 Ω + 0,56 Ω in Serie | = 0,81 Ω | → 235 mA LED-Strom (Schaltplan: 0,1 Ω; bis v1.7: 0,43 + 0,33 = 0,76 Ω) |
| R8 | 100 kΩ | | NTC-Teiler nach VCC_Batt |
| NTC | 100 kΩ | B = 3950 **angenommen** | auf GND-Pad neben LM3410 |
| R9 / R10 | 100 kΩ / 100 kΩ | ab Platine 2 | Teiler USB-5 V → PA1 (USB-Erkennung); Akku wird intern gemessen |
| R11 | 100 kΩ | | Pull-down an DIM (LED aus solange µC nicht treibt) |
| R13 | 100 Ω | | Vorwiderstand Taster-LED D4 |
| D4 | LED | | Taster-LED an PA3 |
| D5 / D6 | LED grün / rot | | Ladestatus TP4056: grün = fertig, rot = lädt (nicht am µC) |
| L1 | Speicherdrossel | Sättigungsstrom ≥ 2,5 A nötig | |
| C_out | Ausgangskondensator | 1 × 2,2 µF Keramik, 50 V | nach der Diode: LED+ (VOUT) → GND direkt (nicht über Rsense) – Standard-Anordnung laut Datenblatt |
| C (VCC_Batt) | 3 × 4,7 µF Keramik, 10 V | 2 vor dem LM3410, 1 am ATtiny | einzige Kondensatoren auf der Akkuleitung, kein Elko (siehe Hinweise) |
| Akku | Li-Ion 18650 o. ä. | 3500 mAh | nutzbar bis 2,8 V (Bereich 3,0–2,8 V nur Stufe 1, ca. 20 mAh) |

### Pinbelegung ATtiny402

| Pin | Port | Signal | Verwendung |
|---|---|---|---|
| 1 | VDD | VCC_Batt | Versorgung |
| 2 | PA6 | taster | Taster gegen GND, interner Pull-up, Wake-up-Interrupt |
| 3 | PA7 | LED_PWM | → LM3410 DIM (TCA0 WO0, per PORTMUX auf PA7 umgelegt), R11 100k Pull-down |
| 4 | PA1 | U_messen | ab Platine 2: **USB-Erkennung**, 100k/100k-Teiler von USB-5 V |
| 5 | PA2 | tmp | NTC 100k gegen GND, R8 100k gegen VCC_Batt |
| 6 | PA0 | UPDI | Programmierung |
| 7 | PA3 | taster_led | Taster-LED (aktiv high, D4 + R13 100 Ω) |
| 8 | GND | | |

### LED-Strom

Rsense = 0,25 Ω + 0,56 Ω in Serie = **0,81 Ω** (statt 0,1 Ω laut Schaltplan)

I_LED = V_FB / Rsense = 190 mV / 0,81 Ω ≈ **235 mA** (max. 300 mA erlaubt).

Stufe 5 läuft mit **96,5 % PWM**. Zusammen mit dem kleineren Strom ergibt das ca. **10 % weniger Leistung**
als bis v1.7 (0,76 Ω → 250 mA, 100 %): 235/250 × ~0,99 (VF sinkt leicht) × 0,965 ≈ 0,90 → ca. 5,0 W statt 5,5 W an der COB.
Genau nachmessen: Spannung über Rsense auf Stufe 5 → I = U / 0,81 Ω (V_FB des LM3410 hat ein paar % Toleranz).

### Akkuspannung

R9/R10 (U_messen) messen ab Platine 2 die USB-Spannung, nicht den Akku. Da VDD direkt am Akku hängt, misst der ATtiny die
**interne 1,1-V-Referenz gegen VDD** als ADC-Referenz:

```
U_Akku = 1,1 V × 1023 / ADC
```

### Temperatur

NTC 100k (angenommen B = 3950) sitzt auf dem **GND-Pad direkt neben dem LM3410**.
Er misst also die Platinentemperatur beim Treiber, **nicht** die COB.
Der Chip selbst ist bei ~0,5 W Verlust etwa 30 K wärmer als die Platine
(80 °C Platine ≈ 110 °C Sperrschicht, max. 125 °C).
Die Umrechnung ADC → °C erfolgt über eine Tabelle (0 … 100 °C in 10-°C-Schritten, linear interpoliert).

---

## Bedienung

Es gibt **zwei Programme**: **1 „Normal“** (5 Stufen, Strobe) und **2 „Einfach“** (1 Klick ein/aus, 3 Stufen).
Das gewählte Programm wird im EEPROM gespeichert und bleibt auch ohne Akku erhalten.
Nach dem Flashen ist das EEPROM leer → Programm 1.

### Programm wechseln (nur im Aus-Zustand)

1. Taster **5 s gedrückt halten**, bis die Taster-LED **dauerhaft leuchtet**
2. loslassen
3. innerhalb von 3 s **dreimal schnell klicken**
4. Die Taster-LED blinkt **1×** (jetzt Normal) oder **2×** (jetzt Einfach)

Wird nicht innerhalb von 3 s dreimal geklickt, geht die LED aus und es bleibt alles, wie es war.

### Programm 1 „Normal“

| Eingabe | Aus | An (normal) | Strobe |
|---|---|---|---|
| **Doppelklick** | beim 2. Klick sofort ein – immer normal, letzte Stufe | beim 2. Klick sofort aus | beim 2. Klick sofort aus |
| **3-fach-Klick** | beim 2. Klick ein, beim 3. Klick direkt Strobe | beim 2. Klick aus, beim 3. Klick wieder ein in Strobe | aus, 3. Klick wird ignoriert |
| **kurzer Klick** (< 0,4 s) | nichts | heller | zurück auf normal |
| **halten** (≥ 0,4 s) | nichts (5 s: Programmwechsel) | **dunkler, alle 0,7 s eine Stufe**, ohne loszulassen | zurück auf normal |

### Programm 2 „Einfach“

| Eingabe | Aus | An |
|---|---|---|
| **Klick** | sofort ein, **immer auf Standard** | sofort aus |
| **halten** (≥ 0,4 s) | nichts (5 s: Programmwechsel) | nächste Stufe im Kreis, alle 0,7 s weiter, solange gedrückt |

| Stufe | Klein | **Standard** | Max |
|---|---|---|---|
| PWM | 20 % (= Stufe 3) | 45 % (= Stufe 4) | 96,5 % (= Stufe 5) |

Reihenfolge beim Halten: Standard → Max → Klein → Standard … Kein Strobe.
Akkuanzeige beim Einschalten, Temperaturanzeige und alle Schutzfunktionen wie in Programm 1.

### Allgemein

- **Beim Einschalten** wird automatisch der Akkustand auf der Taster-LED angezeigt. (Eine eigene Akkuanzeige per langem Druck gibt es seit v1.9 nicht mehr.)
- **Die Helligkeitsstufe wird gemerkt** (solange der Akku drin ist – der µC schläft nur).
- Strobe wird nicht gemerkt: Einschalten per Doppelklick startet immer im normalen Licht.
- Alle Aktionen beim Doppel- und Dreifachklick wirken **sofort beim jeweiligen Klick** – kein Warten.

### Helligkeitsstufen

| Stufe | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| PWM | 3 % | 8 % | 20 % | 45 % | 96,5 % |

Startstufe beim ersten Einschalten nach Akkuwechsel: Stufe 3.

### Strobe

30 ms an / 50 ms aus (≈ 12,5 Hz), mit der höchsten erlaubten Stufe: normal 96,5 %, bei schwachem Akku dieselben Drosselstufen wie im Normalbetrieb (3,3 V → 45 %, 3,15 V → 20 %, 3,0 V → 3 %).

---

## Anzeigen auf der Taster-LED

### Akkustand

Ablauf: **1 s Pause → 1…6 kurze Blitzer (je 120 ms an / 180 ms aus) → 1 s Pause**,
danach wieder Temperaturanzeige. Die Blitzer sind deutlich kürzer an als aus – die Temperaturanzeige blinkt dagegen immer 50:50, so kann man beides auseinanderhalten.

| Blinker | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| Spannung | < 3,3 V | 3,3 – 3,5 V | 3,5 – 3,65 V | 3,65 – 3,8 V | 3,8 – 4,0 V | ≥ 4,0 V |

Bei eingeschaltetem Licht wird der Akku nur in der **Aus-Phase der PWM** gemessen (~100 µs nach dem
Abschalten der LED). Im PWM-Puls zieht der Booster ~2 A und macht Rippel auf VDD – eine Messung dort
wäre 0,2 – 0,3 V zu niedrig und hat in der ersten Version fälschlich die Drosselung ausgelöst.
Auf Stufe 5 ist die Aus-Phase (56 µs) zu kurz → Messung unter Last. Der Einbruch wird **jedes Mal gemessen, wenn Stufe 5 startet**:
Spannung kurz vorher (ohne Last bzw. in der PWM-Pause) minus Spannung 300 ms nach dem Start. Dieser Wert wird danach auf jede
Messung unter Last aufgeschlagen. So sind Innenwiderstand, Kabel und **Kälte** automatisch drin – ohne Temperatur-Annahme
(der NTC sitzt am Treiber und ist nach dem Betrieb noch warm, taugt also nicht als Akkutemperatur).

Gemessen (EVE 3500 mAh, Zimmertemperatur, 1,6 A Entladung): 3,42 V → 3,26 V am Kabelende = 160 mV ≈ **100 mΩ**
(davon ca. 30 mV Minus- und 20 mV Plusleitung). Auf Stufe 5 (~2,1 A) also ≈ 0,2 V, in der Kälte deutlich mehr.
Mit v1.10 direkt an den Akkupolen gemessen: **3,436 V aus → 3,31 V auf Stufe 5** (≈ 125 mV an der Zelle, ≈ 60 mΩ bei ~2,1 A);
an der Platine kommen Kabel (~30 mΩ) und Schutz-FETs dazu. Bei Zimmertemperatur reicht Stufe 5 rechnerisch bis ca. 3,05 V Ruhespannung
(dann 2,7 V unter Last an der Platine), in der Kälte (doppelter Widerstand) nur bis ca. 3,4 V – darunter schaltet die Lampe auf Stufe 4.

**Warum nur Stufe 5 korrigiert wird:** Auf Stufe 1–4 wird in der PWM-Pause gemessen, also fast ohne Last.
Im PWM-Puls zieht der Booster auf **jeder** Stufe den vollen Strom (~2 A) – der Einbruch im Puls ist überall gleich groß,
eine kleinere Stufe senkt nur den Mittelwert.

### Temperatur (während das Licht an ist)

| Temperatur | Taster-LED |
|---|---|
| < 40 °C | leuchtet dauerhaft |
| 40 – 49 °C | blinkt langsam (1,6 s Periode) |
| 50 – 59 °C | 0,8 s |
| ab 60 °C | 0,4 s |
| **Hitze-Sperre aktiv** (ab 75 °C bis wieder unter 65 °C) | **sehr schnell (0,15 s)** |

Hört das sehr schnelle Blinken auf, ist die Sperre weg und man darf wieder hochschalten.

Wenn das Licht aus ist, ist die Taster-LED aus (außer bei Akkuanzeige und Ladeanzeige).

### Laden (im ausgeschalteten Zustand)

Ab Platine 2 ist ein **100k/100k-Teiler von der USB-5-V-Schiene auf PA1** bestückt (ehem. U_messen).
Die RTC (PIT) weckt den ATtiny **jede Sekunde** kurz auf und misst PA1 (Referenz VDD, umgerechnet mit der Akkuspannung):
USB erkannt ab 4,0 V, weg unter 3,0 V.

| LED | Bedeutung |
|---|---|
| TP4056 **rot** (D6) | lädt |
| TP4056 **grün** (D5) | fertig |
| **Taster-LED (blau)** | solange USB steckt: **Akkustand 1–6 kurze Blitzer**, 2 s Pause, wiederholt |

- Die blaue Anzeige geht aus, wenn der Akku voll ist (≥ 4,05 V und 20 min kein Anstieg mehr) – dann zeigt die grüne LED „fertig“.
- Wird die Lampe beim Laden eingeschaltet, zeigt die Taster-LED wie gewohnt die Temperatur; nach dem Ausschalten startet die Ladeanzeige wieder.
- Beim Laden ist die gemessene Spannung um Ladestrom × Widerstand zu hoch (Zelle, Kabel, Schutz-FETs).
  Für die Anzeige wird deshalb `CHG_COMP_MV` = 1 A × 150 mΩ = **150 mV abgezogen**
  (100 mΩ Zelle + Kabel gemessen, ~50 mΩ Schutz-FETs/Platine geschätzt, Ladestrom 1 A **angenommen** – R_PROG am TP4056 prüfen:
  1,2 kΩ → 1 A, 2 kΩ → 580 mA, 10 kΩ → 130 mA). Am Ende (CV-Phase) sinkt der Strom, da steht die Anzeige aber schon auf 6.
  Die Voll-Erkennung (4,05 V + 20 min kein Anstieg) nutzt weiter die ungekürzte Spannung.
- Während der Ladeanzeige schläft der ATtiny nicht (≈ 1–2 mA, kommt vom Ladegerät).


---

## Schutzfunktionen

| Bedingung | Reaktion |
|---|---|
| Akku < **3,3 V** für 2 s | Drosselung auf max. **Stufe 4** + **Haupt-LED Doppelblink** |
| Akku < **3,15 V** für 2 s | Drosselung auf max. **Stufe 3** + **Haupt-LED Doppelblink** |
| Akku < **3,0 V** für 2 s | Drosselung auf max. **Stufe 1** + **Haupt-LED Doppelblink** |
| Drosselung aktiv und Einschalten | Haupt-LED Doppelblink als Erinnerung |
| Akku ≥ **3,1 V** / **3,25 V** / **3,4 V** im ausgeschalteten Zustand (ohne Last) | jeweils ein Drosselschritt fällt weg (ab 3,4 V ganz aufgehoben) |
| Hochschalten über die erlaubte Stufe (Akku- oder Hitze-Drosselung) | Haupt-LED Doppelblink, Stufe bleibt |
| Akku < **2,8 V** | **jede Sekunde 1 Stufe runter** (mit Doppelblink), bis die Spannung reicht – dann bleibt die Stufe |
| Stufe 5: Spannung **unter Last < 2,7 V** (Kälte, LM3410 VIN min.) | ebenso Stufe für Stufe runter |
| Akku < **2,8 V** auf Stufe 1 für 2 s | Licht aus |
| Einschalten nach Unterspannungs-Drossel | wieder mit der gemerkten Stufe probieren (z. B. wieder warm) |
| Einschalten bei Akku < **2,8 V** (Ruhespannung) | Lampe bleibt aus, Taster-LED zeigt 1 Blinker (leer) |
| Einschalten bei schwachem Akku | passender Drosselschritt wird **sofort** gesetzt (nicht erst nach je 2 s) |
| Platine ≥ **75 °C** | **runter auf Stufe 4** (Einfach: Max → Standard), Stufe 5 gesperrt bis unter 65 °C |
| Platine ≥ **80 °C** | **runter auf Stufe 3** (Einfach: → Klein), Stufe 4 gesperrt bis unter 70 °C |
| Strobe bei Hitze | nimmt die höchste erlaubte Stufe (45 % bzw. 20 %), nach dem Abkühlen automatisch wieder voll |
| nach dem Abkühlen | Lampe bleibt auf der niedrigeren Stufe – **wieder hoch nur von Hand** (kein ständiges Hin- und Herspringen) |
| **15 min** ununterbrochen auf Stufe 5 | automatisch 1 Stufe runter, manuell wieder hochschaltbar (Timer startet neu) |

**Warum die Drosselung erst bei 3,4 V und nur im Aus-Zustand aufgehoben wird:**
Unter Last (~1,9 A) bricht die Spannung ein. Wird gedrosselt, erholt sie sich um 0,1 – 0,2 V.
Ohne Hysterese würde die Lampe ständig zwischen gedrosselt und voll hin- und herspringen.

Einschalten ist immer möglich – die Schwellen betreffen nur die Drosselung.

---

## Stromsparen

Im ausgeschalteten Zustand geht der ATtiny in **Power-Down-Sleep**. ADC, Referenz und Timer sind aus,
Aufwachen per Pin-Interrupt am Taster (PA6). Der LM3410 ist über DIM = low (R11 Pull-down) im Shutdown (~80 nA).

Zusätzlich läuft die RTC (PIT, interner 1-kHz-Oszillator) und weckt jede Sekunde für ca. 2 ms zur Ladeerkennung (im Mittel wenige µA).

Ruhestrom ca. 25–30 µA, hauptsächlich der NTC-Teiler (R8 + NTC ≈ 20 µA) und der DW01A.

---

## Software-Aufbau

- **Takt:** 5 MHz (sicher über den gesamten Akkubereich)
- **Zeitbasis:** TCB0, 1-ms-Interrupt (Core-`millis()` ist abgeschaltet)
- **PWM:** TCA0 Single-Slope, 5 MHz / 8 / 1000 = **625 Hz** (Datenblatt LM3410 empfiehlt 200 Hz – 1 kHz)
- **ADC:** 10 bit, 16-fach aufsummiert, Referenz VDD; alle 125 ms abwechselnd Akku und NTC, gefiltert
- **Taster:** 25 ms Entprellung, Klick-Pakete mit 350 ms Pause; Aktionen teils sofort beim Klick
  (`onClickImmediate`), teils nach Paket-Ende (`onClicksDone`)
- Nicht blockierend: `loop()` ruft `buttonUpdate()`, `monitorUpdate()`, `outputUpdate()` und 1× pro Sekunde (RTC-PIT) `chargeTick()` auf

### Einstellbare Werte (oben in `src/main.cpp`)

| Konstante | Wert | Bedeutung |
|---|---|---|
| `LEVELS[]` | 30, 80, 200, 450, 965 | Helligkeitsstufen in Promille |
| `START_LEVEL` | 2 | Startstufe (Index 0..4) |
| `CLICK_MAX_MS` | 400 | max. Dauer eines Klicks, länger = halten |
| `HOLD_REPEAT_MS` | 700 | beim Halten alle 0,7 s eine Stufe |
| `PROG_HOLD_MS` / `PROG_ARM_MS` | 5000 / 3000 | Programmwechsel: so lange halten / Zeit für die 3 Klicks |
| `SIMPLE_LOW` / `SIMPLE_STD` | 2 / 3 | Programm Einfach: Stufen-Index Klein / Standard (Max = 4) |
| `CHG_I_MA` / `BAT_R_MOHM` | 1000 / 150 | Ladestrom / Widerstand für die Korrektur der Ladeanzeige |
| `MULTICLICK_GAP_MS` | 350 | Pause zwischen Klicks |
| `FULL_TIMEOUT_S` | 900 | Vollgas-Timer (15 min) |
| `STROBE_ON_MS` / `STROBE_OFF_MS` | 30 / 50 | Strobe-Timing |
| `VREF_MV` | 1094 | interne Referenz – kalibriert (Platine 2: Anzeige 3,48 V bei echt 3,46 V an VDD) |
| `LOWBAT_MV[]` / `LOWBAT_MAX[]` | 3300, 3150, 3000 / 3, 2, 0 | Drosselschritte: Schwelle → max. Stufe (Index → Stufe 4, 3, 1) |
| `LOWBAT_RESET_MV[]` | 3400, 3250, 3100 | Drosselschritt fällt im Aus-Zustand wieder weg |
| `CRITBAT_MV` | 2800 | darunter Stufe für Stufe runter, auf Stufe 1 Abschaltung |
| `UV_STEP_MS` | 1000 | Zeit pro Stufe beim Runterschalten wegen Unterspannung |
| `LOAD_MIN_MV` | 2700 | min. Spannung unter Last auf Stufe 5 |
| `SAG_SETTLE_MS` / `SAG_MAX_MV` | 300 / 1000 | Einbruch-Messung auf Stufe 5: Wartezeit / Obergrenze |
| `BATT_STEPS_MV[]` | 3300 … 4000 | Schwellen der Akkuanzeige |
| `NTC_TAB[]` | | ADC-Werte für 0 … 100 °C (B = 3950) |
| `THERM_WARN_C` / `THERM_HOT_C` / `THERM_HYST_C` | 75 / 80 / 10 | thermische Drosselung (→ Stufe 4 / Stufe 3), Freigabe 10 K darunter |
| `TEMP_BLINK_PERIOD[]` | 1600, 800, 400, 150 | Blinkperioden Temperaturanzeige (150 = Hitze-Sperre) |
| `USB_ON_MV` / `USB_OFF_MV` | 4000 / 3000 | USB-Erkennung an PA1 |
| `CHG_FULL_MIN_MV` / `CHG_FLAT_S` | 4050 / 1200 | „voll“: ab 4,05 V und 20 min kein Anstieg |

### Akkumessung kalibrieren

Akkuspannung mit Multimeter messen, Anzeige vergleichen und anpassen:

```
VREF_MV = 1100 × U_echt / U_angezeigt
```

**Testprogramm dafür:** [`src/test_spannung.cpp`](src/test_spannung.cpp), eigene Umgebung `testspannung`
(`pio run -e testspannung -t upload`, zurück zur Lampe mit `pio run -t upload`).
- Klick = Haupt-LED an/aus, ganz schwach (3 %); startet aus, geht unter 2,9 V von selbst aus.
- Taster-LED blinkt die Spannung auf 0,01 V gerundet, **ohne die „3,“**: Zehntel × blinken – 1,5 s Pause – Hundertstel × blinken – 3 s Pause – neuer Messwert.
  Ziffer 0 = ein langer Blinker (1 s). Beispiel 3,47 V → 4× … 7×.
  Bei Spannung außerhalb 3,00 – 3,99 V kommt vorher ein schnelles Flackern.
- Gleichzeitig mit dem Multimeter am Akku bzw. an VDD messen und `VREF_MV` (in beiden Dateien) anpassen.

---

## Bauen und Flashen

PlatformIO, Plattform `atmelmegaavr`, Core **megaTinyCore**.

```ini
[env:ATtiny402]
platform = atmelmegaavr
board = ATtiny402
framework = arduino
board_build.f_cpu = 5000000L
build_flags = -DMILLIS_USE_TIMERNONE

upload_protocol = serialupdi
upload_port = COM7
upload_speed = 230400
```

Programmiert wird über **UPDI** (Pin 6 / PA0, Stecker „Prog“) mit einem SerialUPDI-Adapter
(CP210x USB-UART, TX/RX über Diode/Widerstand auf UPDI). Upload: `pio run -t upload`.
Falls der Adapter eine andere COM-Nummer bekommt, `upload_port` anpassen.

Speicherbedarf: 4003 von 4096 Byte Flash (**nur noch ~100 Byte frei!**), 74 Byte RAM.

---

## Offene Punkte / Hinweise zur Hardware

1. **Überspannungsschutz fehlt** – auf Platine 1 sind dadurch **zwei LM3410** gestorben: einmal Betrieb ohne LED, einmal war das **FB-Pad abgerissen** (FB sah immer 0 V → Regler voll auf). Jede Unterbrechung im LED- oder FB-Pfad zerstört den Treiber, löst sich z. B. die COB, steigt die Ausgangsspannung bis zur Zerstörung des
   LM3410 (SW max. 26,5 V). Abhilfe: **Z-Diode von VOUT (Kathode) direkt an den FB-Pin, und R_F = 100 Ω zwischen FB-Pin und Rsense-Oberkante.** Ohne R_F müsste die Z-Diode bei offener LED die vollen 250 mA führen (≈ 6 W). Zenerspannung knapp über der kalt gemessenen VF der COB, aber ≤ 24 V (z. B. BZX84C22 bei VF ≤ 21,5 V).
   Knapp, weil COB VF 20 – 25 V und LM3410 nur bis 24 V spezifiziert → echte VF der COB bei 250 mA messen (auch kalt).
   **Vor dem ersten Einschalten eines neuen Treibers:** Durchgang FB-Pin → Rsense-Oberkante messen (≈ 0 Ω bzw. R_F),
   beim ersten Einschalten Spannung an FB messen (≈ 190 mV, wenn die LED leuchtet), Ausgangsspannung im Blick behalten.
   Mit Z-Diode direkt am FB-Pin ist auch ein abgerissener FB-Pfad abgesichert (Zenerstrom zieht FB hoch → Regler stoppt).
2. **Ausgangskondensator:** 1 × 2,2 µF / 50 V Keramik von VOUT (LED+, nach der Diode) direkt nach GND – richtig so (Standard-Boost).
   Bei ~22 V DC-Bias bleibt je nach Baugröße nur ca. 0,7 – 1,2 µF übrig (0805 eher wenig, 1206 besser). Rechnerisch ca. 0,1 V Rippel bei 1,6 MHz,
   das sind nur ca. 10 mA (≈ 5 %) Rippel im LED-Strom – unkritisch. Kleiner C_out ist fürs PWM-Dimmen sogar günstig (LED geht sauber aus).
   Wichtig ist eine **kurze Schleife Diode → C_out → GND → GND des LM3410** (sonst Spannungsspitzen am SW-Pin).
   Ohne LED lädt sich C_out ungebremst auf → siehe Punkt 1 (Z-Diode).
3. **Spule L1:** Sättigungsstrom ≥ 2,5 A (Spitzenstrom bei leerem Akku > 2 A).
4. **Eingangsstrom:** gemessen ca. **2,3 A bei 3,5 V auf Stufe 5** (inkl. Verlust am Amperemeter) → Wirkungsgrad ca. 70 %. Spitzenstrom im Schalter ca. 2,5–2,8 A, Stromgrenze LM3410 min. 2,1 / typ. 2,7 A → an der Grenze; bei niedriger Akkuspannung kann die LED auf Stufe 5 etwas dunkler werden (harmlos). Prüfen: Spannung über Rsense soll 190 mV sein.
4b. **Eingangskondensatoren:** nur 3 × 4,7 µF Keramik (10 V) auf VCC_Batt, bei 3–4 V DC-Bias effektiv ca. 6–9 µF.
   Für den Regler selbst reicht das (Schaltfrequenz-Rippel nur ein paar 10 mV). Die PWM-Pulse (~2 A, 625 Hz) kommen aber direkt aus dem Akku
   über das Kabel. Kabelinduktivität (~0,5–1 µH) + reine Keramik ergibt einen kaum gedämpften Schwingkreis (~60 kHz, Z ≈ 0,4 Ω):
   bei jeder PWM-Flanke Einbrüche / Spitzen bis zu einigen 100 mV, **beim Anstecken des Akkus** im schlimmsten Fall fast die doppelte Akkuspannung
   (ATtiny abs. max. 6 V). Die Spannungsmessung ist davon nicht betroffen (100 µs nach der Flanke, Vergleich mit Multimeter stimmt).
   **Empfehlung:** 1 Elko **100–220 µF, ≥ 10 V** (Aluminium, kein Tantal, keine Ultra-Low-ESR-Polymer) direkt an den Akkupads bzw. vor dem LM3410.
   Dessen ESR (~0,1–0,3 Ω) dämpft die Schwingung. Prüfen mit Oszi: VCC_Batt beim Akku-Anstecken und an den PWM-Flanken (Stufe 4).
5. **COB-Temperatur wird nicht gemessen:** ausreichende Kühlung nötig (Ts max. 85 °C).
6. **NTC-B-Wert** (3950) ist angenommen – bei anderem NTC `NTC_TAB[]` neu berechnen:
   `R = 100k · exp(B · (1/T − 1/298,15))`, `ADC = 1023 · R / (R + 100k)`.
7. **Unterste Stufe (3 %)**: falls der LM3410 bei so kurzen DIM-Pulsen flackert, in `LEVELS[]` anheben.
8. **Teilweise getestet:** Flashen per SerialUPDI und Einschalten funktionieren. Die erste Version hat
   unter Last fälschlich „Akku schwach“ erkannt (siehe Akkustand) – die korrigierte Messung ist noch zu prüfen.

---

## Versionen

| Tag | Inhalt |
|---|---|
| `v1.0` | Grundfunktion: Bedienung, Stufen, Strobe, Akku-/Temperaturanzeige, Schutzfunktionen, Akkumessung in der PWM-Aus-Phase |
| `v1.1` | Schnellere Akkuanzeige (120 ms an / 180 ms aus, 1 s Pause davor/danach) |
| `v1.2` | Ladeerkennung über die Akkuspannung, Ladeanzeige auf der Taster-LED im Aus-Zustand |
| `v1.3` | Akku-Drosselung in 2 Schritten (3,3 V → max. Stufe 4, 3,15 V → max. Stufe 3), Doppelblink beim Hochschalten über die erlaubte Stufe |
| `v1.4` | 3. Drosselschritt: unter 3,0 V nur noch Stufe 1, Abschaltung erst bei 2,8 V |
| `v1.5` | Kein Einschalten unter 2,8 V (nur 1 Blinker), Drosselschritt beim Einschalten sofort passend |
| `v1.6` | Platine 2: USB-Erkennung über Teiler an PA1, Taster-LED zeigt beim Laden den Akkustand (TP4056 rot/grün für lädt/fertig) |
| `v1.7` | Im Normalbetrieb: Doppelklick sofort aus, 3. Klick gleich hinterher wieder ein in Strobe |
| `v1.8` | Rsense 0,81 Ω + Stufe 5 = 96,5 % (−10 % Leistung); Unterspannung: Stufe für Stufe runter statt sofort aus; Lasteinbruch auf Stufe 5 wird gemessen statt geschätzt (Kälte) |
| `v1.9` | Zwei Programme (Normal / Einfach, Wechsel per 5 s halten + 3 Klicks, im EEPROM); Halten = dunkler mit Wiederholung, Akkuanzeige per langem Druck entfernt; Hitze-Drosselung setzt die Stufe dauerhaft runter (70 °C → 4, 80 °C → 3); Ladeanzeige korrigiert um Ladestrom × Widerstand |
| `v1.10` | Hitze: Drosseln ab 75 °C (statt 70), Freigabe 65 / 70 °C; sehr schnelles Blinken der Taster-LED = Sperre aktiv; VREF_MV = 1094 kalibriert |

Zurück auf eine Version: `git checkout v1.0` (danach `pio run -t upload`), zurück zum neuesten Stand: `git checkout main`.
