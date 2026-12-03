# Night lamp

Firmware 1.3.23. The five LEDs as a steady light in a colour and brightness chosen in the app,
for a time the app sends in minutes. Code: `src/NightLamp.{h,cpp}` (state), `LedController`
(`SCENE_LAMP`), hooks in `UxScenes`, `VoicePrompts`, `SleepController`, `OtaManager`,
`DeadCellRecovery`, `main.cpp`. Portal side: docs/DEVICE-COMMANDS.md "Night lamp" and
docs/MOBILE-APP-MIGRATION.md §15 in the portal repo.

## Command

`night-lamp` on `private-device.{uuid}`; the value is JSON text:

| value | effect |
|---|---|
| `{"on":true,"color":"FFB46E","brightness":40,"minutes":30}` | lamp on for 30 minutes from now |
| `{"on":true,"color":"3366FF","brightness":15}` | lamp already on: new colour and level, the running timer is kept |
| `{"on":false}` | lamp off (night mode goes on, below) |

`brightness` 1–100, `minutes` 1–480 (8 h). The toy has no wall clock for this: the app works
out "off at 21:30" as minutes. Refused (logged, the lamp stays off): no minutes while the lamp
is off, on battery at 10 % charge or less, a factory session.

## States

| state | LEDs | sound | sleep | update |
|---|---|---|---|---|
| off | as always | as always | as always | as always |
| **lamp** | the lamp, whatever else happens (stories play under it; no charge bar, no error red, no update bar) | stories play. The toy itself says nothing: no prompts, tones or volume beep. Exception: the error sentence for a figure put on in the last 2 minutes | never, also on battery | none starts |
| **night** (after the lamp) | dark, also on the charger (no charge bar, no low-battery red) | as in lamp | on battery after the usual 5 minutes, **without** the sleep tone and the fade | none starts |

Leaving the lamp: the timer, `{"on":false}`, or on battery 10 % charge (held for 10 s). The
lamp fades out over two to three seconds and the toy is in night mode.

Leaving night mode: a button press or a figure put on (someone uses the toy), 12 hours after the
lamp went off, or the deep sleep. A two-button hold (1+4 for 5 s, 2+3) and every reset end it
too, with their usual tones and sentences. After that the toy is a normal toy; the next deep
sleep stays silent anyway, so a child who pressed a button and fell asleep is not woken by it.

## What is silenced, and what is not

`NightLamp::allows(Prompt)` is asked by `VoicePrompts::say()`, `sayBlocking()` and again when a
queued prompt is taken out. In lamp and night mode it lets through only `figure_no_content`,
`figure_offline`, `download_failed`, `nfc_read_trouble`, `portal_fault`, `storage_full`,
`audio_fault` and `account_fault`, and only within 2 minutes of a figure being put on (the
pogo switch closing). Everything else is dropped, not postponed: battery low and critical,
charge full, the charger tones, WiFi lost, the reset hint, fault reminders, not linked, hello,
update sentences, download start / done / wait, story finished. The log says
`<prompt> not said, night mode`. Faults are still recorded and reported to the portal.

At the battery cut-off (3.00 V) in night mode there is no red flash and no sentence; the cell
is disconnected as always. With the 10 % rule the lamp itself never gets there.

Event effects on the LEDs (button blip, volume bar, figure blink) still play, no brighter than
the lamp (in the dark after it: a faint glow).

## Updates

`OtaManager::Conditions::night`: WAITING does nothing while it is set, also for a mandatory
release, and the mandatory hour of patience does not run meanwhile. An update that was already
downloading when the lamp was switched on finishes; its restart is silent (below). The first
update after a night starts the usual way, announced, on the charger, once the night is over.

## Restarts in the night

Lamp and night mode are kept in RTC memory (`RTC_NOINIT`, magic + check word, refreshed every
5 s). After a software restart, a crash or a watchdog reset the boot continues the night: the
lamp comes back with the time it had left (to within 5 s), no boot light, no green blink, no
hello. The lamp is dark for the four to five seconds of the boot. Power loss, brownout and a
wake from deep sleep are normal boots. The network-recovery restart does not happen while the
lamp is on.

## Brightness

The app's percent follows a square curve (40 % is about a sixth of the full light), and the
dimmest settings light fewer LEDs instead of all five at a level where 8-bit colour falls apart:
the middle LED alone up to about 17 %, the middle three up to about 22 %, all five above.
The level is absolute: the customer's LED brightness setting does not scale it.

Power (from the bench figures, not measured with the lamp yet): the toy awake draws about
90 mA from the cell, full white adds about 360 mA: a full battery lasts roughly 9 hours at
100 %, a day at 50 %, a day and a half at 25 %.

## Status report

`"lamp":{"on":true,"night":true,"color":"FFB46E","brightness":40,"remaining_s":1790}` in
`client-device-report`. on / night / colour / brightness changes are reported at once,
`remaining_s` travels with the regular reports.

## Console

`lamp` (state), `lamp <RRGGBB> <percent> [minutes]`, `lamp off`, `lamp clear` (a normal toy
again). Bench build: a duration like `90s` is taken as seconds, and `lamp night <seconds>`
shortens the 12 hours (0 restores them).

## Bench checks (2026-12-03, desk unit on the charger, bench build)

- on, change without a time (timer kept), timer expiry → night mode, 12 h (shortened) → normal;
- `fault 501` in lamp and night mode: `battery_low not said, night mode`; spoken again after;
- `restart` with the lamp on: `night continues after a restart: lamp on, 300 s left`,
  `idle_hello not said, night mode`.

Still to check by eye and ear on battery: the colours and the dimmest levels, the fade, and
the silent sleep five minutes after the lamp went off.
