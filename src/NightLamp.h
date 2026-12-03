#pragma once

#include <Arduino.h>
#include "VoicePrompts.h"

// Night lamp (docs/NIGHT-LAMP.md): the five LEDs as a steady light in a colour and brightness
// chosen in the app, for a duration the app sends in minutes (the toy only counts).
//
// Three states:
//   off    - a normal toy.
//   lamp   - the lamp owns the LEDs. Stories play; the toy itself says nothing (no prompts,
//            tones or beeps), except the error sentence right after a figure was put on.
//            No sleep, no firmware update.
//   night  - the lamp went off by itself (its timer, low battery): dark and silent, no charge
//            bar, no update. Ends when someone uses the toy (a button, a figure), when the app
//            switches the lamp off, after NIGHT_MAX_S, or with the deep sleep, which makes no
//            sound and shows no fade.
// Switching the lamp off in the app goes straight back to "off": the parent is there and is
// done with it (the charge bar and the voice are back at once). Only the next sleep stays silent.
//
// The state survives a restart (crash, watchdog, a restart command, an update that was already
// running): it is kept in RTC memory and the boot that follows is silent and dark.
// Loop task only, except lampOn(), nightMode() and allows(), which any task may call.
namespace NightLamp
{
constexpr uint32_t MAX_MINUTES = 8UL * 60UL;          // the longest lamp the toy accepts
constexpr uint8_t BATTERY_RESERVE_PERCENT = 10;       // on battery the lamp switches itself off here
constexpr uint32_t NIGHT_MAX_S = 12UL * 60UL * 60UL;  // dark and silent after the lamp, at most
constexpr uint32_t FIGURE_WINDOW_MS = 120000UL;       // "a figure was just put on": its errors are spoken

void begin();   // setup(), right after the LED controller: continues a night after a restart
void update();  // loop(): timer, battery reserve, end of the night, RTC copy

// The app's command. seconds = 0 keeps the running timer (only while the lamp is on).
// False when refused; *whyNot then says why (log and console).
bool start(uint32_t rgb, int brightnessPercent, uint32_t seconds, const char **whyNot = nullptr);
void off(const char *why);    // the lamp ended by itself: the night goes on (dark and silent)
void clear(const char *why);  // a normal toy again (the app's "off", a button, a figure, resets)
void noteUserActivity();      // a button was pressed: ends the night once the lamp is off
void prepareForSleep();       // the sleep callback: nothing survives a deep sleep

bool lampOn();
bool nightMode();       // lamp on, or the dark and silent time after it
bool silentSleep();     // a lamp ran since the boot: the next deep sleep is silent and dark
bool restoredAtBoot();  // this boot continues a night: no boot light, no green blink, no hello
bool allows(Prompt p);  // false for what must not be spoken now

uint32_t color();
uint8_t brightness();
uint32_t remainingSeconds();  // of the lamp; 0 when it is off
String reportJson();          // {"on":..,"night":..,"color":"RRGGBB","brightness":..,"remaining_s":..}
const char *reportSignature(char *buf, size_t cap); // changes when the app should hear about it
void printStatus();

#ifdef TT_BENCH
void setNightMaxSecondsForTest(uint32_t seconds); // bench: shorten the 12 h
#endif
} // namespace NightLamp
