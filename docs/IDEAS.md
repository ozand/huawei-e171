# Идеи развития и полезные проекты — Huawei E171 (`CD1E153M` / `MSM6290`)

Аппаратные рамки проверенного устройства: `ARM926EJ-S` (`ARMv5TE`, **без FPU**,
`2.23×` ускорение на `SMLABB`/`QADD`), `~22 MiB` свободной RAM, `Linux 6.1.119`,
`BusyBox 1.36.1` на `microSD` (`ext3`), `USB CDC ACM` (`0525:a4a7` →
`/dev/ttyACM*`, без `sudo`), плюс штатный `0:AMSS` (`AT`/`DIAG`).

## Выбор режима: штатный `0:AMSS` (RAM-boot) vs прошивка `Linux` в `0:AMSS` NAND

По дампу `05_AMSS.bin` (`14.64 MiB` из `16.75 MiB`), весь стек радио/DSP
(`QDSP4000`, `RTR6285`, `WCDMA`, `HSDPA`, `EGPRS`, `CELL`, `COPS`, `CSQ`,
`SYSINFO`) находится внутри `0:AMSS`. `MSM6290` — одноядерный SoC, поэтому
**одновременно** штатный `AMSS` и `Linux` не работают.

| Критерий | Штатный `0:AMSS` + RAM-boot `zImage-stage6` | Прошивка `Linux` в `0:AMSS` NAND |
|---|---|---|
| Автономный старт от 5 В без ПК | Нет (загрузка через `DMSS`, ~1.5 мин) | **Да** |
| `22 MiB` RAM, `microSD`, `BusyBox`, `ARMv5TE` DSP, `CDC ACM` | **Да** | **Да** |
| Штатный `2G/3G` модем, `AT`/`DIAG`, пассивный мониторинг вышек | **Да (работает сразу)** | Нет (заменяется на `Linux`) |
| Прямой доступ из `Linux` к `QDSP4000` / `RTR6285` | Нет | Нет (нужны драйверы с нуля) |
| Риск кирпича (`02_QCSBL.bin` виснет в `0x198..0x1a4` без отката) | **Нулевой** | Высокий (нужен Test Point / UART / JTAG) |

Рекомендация: **двойной режим** (оставить `0:AMSS` заводским для `AT`/`DIAG`
и загружать `zImage-stage6` в RAM для Linux-задач). Прошивать `0:AMSS` имеет
смысл только для автономной Linux-флешки без ПК.

## 1. Проекты под `ARMv5TE` DSP (внутри `Linux 6.1.119`)

Рекомендуемые флаги GCC: `-march=armv5te -mtune=arm926ej-s -mfloat-abi=soft -O3`.

- [`mborgerding/kissfft`](https://github.com/mborgerding/kissfft) — лёгкий FFT в
  фиксированной точке (`-DKISSFFT_DATATYPE=int16_t` для Q15 или `int32_t` для Q31).
  Подходит для спектрального анализа телеметрии/аудио/вибраций на E171.
- [`xiph/speexdsp`](https://github.com/xiph/speexdsp) — аудио-DSP с нативным
  `--enable-fixed-point` (ресемплер, шумоподавление, AEC, AGC, VAD).
- [`xiph/opus`](https://github.com/xiph/opus) — голосовой кодек в режиме
  `--enable-fixed-point`.
- [`ARM-software/CMSIS-DSP`](https://github.com/ARM-software/CMSIS-DSP) —
  Q7/Q15/Q31 фильтры (FIR/IIR), матрицы, FFT (скалярный fixed-point C-код
  собирается под `arm926ej-s`).
- Лёгкая криптография и скрипты: `ChaCha20-Poly1305` / `WireGuard` (в ядре,
  чистая целочисленная математика), урезанный `mbedTLS`, `MicroPython` (**проверено
  вживую 2026-12-28**: `v1.24.1` `VARIANT=minimal`, `599 KiB` static `ARMv5TE`,
  `21,484 kB` свободно — [`scripts/stage7/`](../scripts/stage7/)).

## 2. Проекты вокруг `CDC ACM` (`/dev/ttyACM*`)

- [`USBridge-Remote/esp32-acm`](https://github.com/USBridge-Remote/esp32-acm) —
  пример мультиплексирования команд и потоков данных поверх одного `CDC ACM`.
- [`epsilonrt/esp32-cdc-serial-bridge`](https://github.com/epsilonrt/esp32-cdc-serial-bridge) —
  эталонный мост `CDC ACM ↔ UART` с синхронизацией line coding и RTS/CTS.
- `pppd` / `SLIP` поверх `/dev/ttyACM*` — лёгкий TCP/IP линк между E171 и хостом
  без `root` (пользователь в группе `dialout`).
- Практическая связка с `Cardputer ADV` (`ESP32` без PSRAM): использовать E171
  как sidecar с `~22 MiB` RAM, `ext3` на `microSD` и `kissfft`-обработкой.
- [`espressif/esp-claw`](https://github.com/espressif/esp-claw) — агентный
  фреймворк Espressif (`Rust Agent Core` + `ESP-IDF C` + `Lua 5.5` + `MCP`
  Server/Client). Хороший ориентир и напарник по Wi-Fi: `ESP32` держит сеть к
  LLM API, а `E171` выступает локальным `MCP`/DSP/storage-воркером.
- [`esp-rs`](https://github.com/esp-rs) (`esp-hal`, `esp-idf`, `esp-rs/rust`
  для Xtensa, `espflash`) — разработка под `ESP32` на Rust. В паре с
  официальным Tier-2 таргетом Rust **`armv5te-unknown-linux-gnueabi`** позволяет
  делить один общий `no_std`-крейт протокола (`COBS` + `CRC16-CCITT`) между
  `ESP32`/`Cardputer ADV` и `Huawei E171` (`Linux 6.1.119`).

## 3. Пассивная `AT` / Qualcomm `DIAG` телеметрия (штатный `0:AMSS`)

Работает **без перепрошивки `0:AMSS`** через диагностический порт `/dev/ttyUSB*`
(параметры базовых станций `MCC/MNC`, `LAC`, `Cell ID`, `ARFCN/UARFCN`,
`RSSI`/`RSCP`/`Ec/Io`, SIB/RRC/NAS):

- [`P1sec/QCSuper`](https://github.com/P1sec/QCSuper) (Python) — захват 2G/3G
  радиокадров с Qualcomm `DIAG` в `PCAP`/`GSMTAP` для Wireshark.
- [`fgsect/scat`](https://github.com/fgsect/scat) (Python) — извлечение
  обслуживающей/соседних сот и сигнальных сообщений в JSON/TXT/PCAP.
- [`moiji-mobile/diag-parser`](https://github.com/moiji-mobile/diag-parser)
  (C, `libosmocore`) — лёгкий парсер `DIAG` в `GSMTAP`.
- [`osmocom/osmo-qcdiag`](https://git.osmocom.org/osmo-qcdiag/) (C) —
  компактная консольная утилита Osmocom для чтения `QCDM`/`DIAG`.
- [`Cr4sh/qc_debug_monitor`](https://github.com/Cr4sh/qc_debug_monitor)
  (Python) — мониторинг отладочных сообщений baseband в реальном времени.

> Ограничение: там, где сети 3G отключены, живой пассивный захват доступен
> только по 2G/GSM (если он работает у оператора), иначе — разбор сохранённых
> логов `DIAG`.

## 4. Речевые модели и `TinyASR` (`TelegramMessenger/TinyASR`)

Проверено 2026-12-30 по [Hugging Face](https://huggingface.co/TelegramMessenger/TinyASR)
и [dkaraush/tinyasr](https://github.com/dkaraush/tinyasr) (Rust, `zero dependencies`,
`no_std`-friendly, C API):

- **Состав и размеры (gzipped):**
  - `models/en-ru-uk.tzf.gz`: **`31.85 MiB`** (6-ступенчатый Zipformer `TZF3`,
    15 слоёв энкодера, `encoder_dim=[192..512]`, `vocab=3104`, **`~100 MiB` RAM**;
    самая маленькая пара `en-fa.tzf.gz` — `28.72 MiB`).
  - `models/tinylid.bin.gz` (LID, 78 языков, 4-bit Whisper-tiny encoder): **`3.70 MiB`**.
  - `models/silero_vad.onnx.gz` (Silero VAD): **`1.85 MiB`**.
  - `models/tinypar.tpar.gz` (разбивка текста на абзацы): **`0.68 MiB`**.
- **Почему полный `TinyASR` нельзя запустить нативно на E171 (`ARM926EJ-S`):**
  1. **RAM (`24.3 MiB` total / `14–20 MiB` free):** даже сжатый `.tzf.gz` (`31.85 MiB`) больше всей ОЗУ.
  2. **microSD (`SDCC0 ≤ 8 MB/s`):** стриминг `chunk=16` (~160 мс аудио) даст ≥4–8 с только на чтение (>25–50× медленнее realtime).
  3. **`ARMv5TE` vs `ARMv7 NEON`:** `src/kernels.rs` при `target_arch = "arm"` не проверяет `target_feature = "neon"` (`81` упоминание `neon`, `0` `smlabb`, 16 Q-регистров) — без переписывания ядер сборка упадёт или даст `SIGILL`.
  4. **Soft-float:** `fbank.rs` (`f32=24, f64=14`), `lid/gemm.rs` (`f32=56`), `tinypar.rs` (`f32=83`), `vad.rs` (`f32=17`), везде `i16=0`.
- **Идеи развития (к чему вернуться позже):**
  1. **Edge DSP (`E171`) + `TinyASR` (`host` / `ozx1nano` / `omarchy`):** E171 делает `kissfft` Q15 (`659 µs`/FFT) + Q15 VAD / `e171-fft-anomaly` (`819 µs`/кадр), вырезает тишину и шлёт по USB (`CDC ACM` / `NCM`) только речевые сегменты; хост транскрибирует в десятки раз быстрее realtime.
  2. **Командный мини-ASR / KWS прямо на E171:** использовать `TinyASR` как учителя/генератор псевдоразметки, а на модеме запускать `INT8`/`BitNet5` модель на `0.5–3M` параметров (`1–5 МБ` RAM, `SMLABB`/`T-MAC`, Q15 filterbank) под 20–100 голосовых команд.
  3. **Узкий R&D-порт компонентов:** перенос `tinypar` (`0.68 MiB`) или `tinylid` (`3.70 MiB`) с `f32/NEON` на `Q15/SMLABB` (для `silero_vad` проще нативный Q15 VAD поверх `kissfft`).

## Топ-3 первых прототипа (WSJF)

1. **Полевой `2G/3G` логгер сот** на `ozx1nano` поверх штатного `DIAG` (`QCSuper`
   или `scat`) → `PCAP`/`JSON`.
2. **`kissfft` Q15 бенчмарк и сервис** на `microSD` внутри `zImage-stage6`,
   вызываемый по `CDC ACM` (`SH`).
3. **Sidecar-протокол для `Cardputer ADV`** (замена текстового протокола в
   [`scripts/stage6/e171-hsusb-acm-s6.c`](../scripts/stage6/e171-hsusb-acm-s6.c)
   на `COBS`/JSON-строки).

## Справочные ссылки по аппаратному восстановлению

- Форумы по `E171`/`E173`/`CD1E153M`: [4pda.to](https://4pda.to/),
  [octoplusbox.com](https://octoplusbox.com/), [frpb.in](https://frpb.in/).
  Перед любым замыканием Test Point на `GND` сверять именно фото вашей ревизии
  `CD1E153M VER A RF` и прозванивать шины питания мультиметром.
