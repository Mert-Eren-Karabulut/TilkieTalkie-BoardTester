#include "NightLamp.h"
#include "FactoryTest.h"
#include "SystemState.h"
#include <atomic>
#include <esp_log.h>
#include <esp_system.h>

namespace
{
const char *TAG = "lamp";

// Read from other tasks (VoicePrompts::say() runs on the WiFi event task too).
std::atomic<bool> sLampOn{false};
std::atomic<bool> sNight{false};
std::atomic<uint32_t> sFigureAt{0}; // millis() of the last figure put on, 0 = none yet

// Loop task only.
uint32_t sRgb = 0xFFB46E;
uint8_t sBrightness = 30;
unsigned long sLampStartedAt = 0;
uint32_t sLampDurationMs = 0;
unsigned long sNightStartedAt = 0; // when the lamp went off
uint32_t sNightMaxS = NightLamp::NIGHT_MAX_S;
bool sSilentSleep = false;
bool sRestored = false;
bool sPogoWas = false;
unsigned long sLowBatterySince = 0;
unsigned long sLastSnapshotAt = 0;

// The copy that survives a restart (not a power loss, and it is wiped before a deep sleep).
struct Snapshot
{
    uint32_t magic;
    uint32_t rgb;
    uint32_t lampRemainingS;
    uint32_t nightRemainingS;
    uint8_t brightness;
    uint8_t lampOn;
    uint8_t night;
    uint8_t silentSleep;
    uint32_t check;
};
constexpr uint32_t SNAPSHOT_MAGIC = 0x4C4D5031; // "LMP1"
RTC_NOINIT_ATTR Snapshot sSnapshot;

uint32_t snapshotCheck(const Snapshot &s)
{
    return s.magic ^ s.rgb ^ (s.lampRemainingS * 2654435761UL) ^ (s.nightRemainingS * 40503UL) ^
           ((uint32_t)s.brightness << 24) ^ ((uint32_t)s.lampOn << 16) ^ ((uint32_t)s.night << 8) ^ s.silentSleep ^ 0xA5A5A5A5UL;
}

uint32_t lampRemainingS()
{
    if (!sLampOn.load())
    {
        return 0;
    }
    const unsigned long elapsed = millis() - sLampStartedAt;
    return elapsed >= sLampDurationMs ? 0 : (sLampDurationMs - elapsed + 999UL) / 1000UL;
}

uint32_t nightRemainingS()
{
    if (!sNight.load() || sLampOn.load())
    {
        return 0;
    }
    const unsigned long elapsedS = (millis() - sNightStartedAt) / 1000UL;
    return elapsedS >= sNightMaxS ? 0 : sNightMaxS - elapsedS;
}

void writeSnapshot()
{
    sLastSnapshotAt = millis();
    if (!sNight.load())
    {
        sSnapshot.magic = 0; // nothing to continue after a restart
        return;
    }
    sSnapshot.magic = SNAPSHOT_MAGIC;
    sSnapshot.rgb = sRgb;
    sSnapshot.brightness = sBrightness;
    sSnapshot.lampOn = sLampOn.load() ? 1 : 0;
    sSnapshot.night = sNight.load() ? 1 : 0;
    sSnapshot.silentSleep = sSilentSleep ? 1 : 0;
    sSnapshot.lampRemainingS = lampRemainingS();
    sSnapshot.nightRemainingS = nightRemainingS();
    sSnapshot.check = snapshotCheck(sSnapshot);
}

// The light an event effect may use while the lamp or the night is on (0-255 per LED).
void applyEffectCap()
{
    if (!sNight.load())
    {
        ledController.setEffectCap(0);
    }
    else if (sLampOn.load())
    {
        ledController.setEffectCap(max(16, (int)LedController::lampLevel(sBrightness)));
    }
    else
    {
        ledController.setEffectCap(16);
    }
}

bool onBattery()
{
    return !battery.isVbusPresent() && !battery.getChargingStatus();
}
} // namespace

void NightLamp::begin()
{
    const esp_reset_reason_t why = esp_reset_reason();
    const bool restart = why == ESP_RST_SW || why == ESP_RST_PANIC || why == ESP_RST_INT_WDT ||
                         why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    const bool valid = sSnapshot.magic == SNAPSHOT_MAGIC && sSnapshot.check == snapshotCheck(sSnapshot) &&
                       sSnapshot.brightness >= 1 && sSnapshot.brightness <= 100 &&
                       sSnapshot.lampRemainingS <= MAX_MINUTES * 60UL && sSnapshot.nightRemainingS <= NIGHT_MAX_S;
    if (!restart || !valid)
    {
        sSnapshot.magic = 0; // power-on, brownout, wake from deep sleep: a normal boot
        return;
    }
    sRgb = sSnapshot.rgb & 0xFFFFFF;
    sBrightness = sSnapshot.brightness;
    sSilentSleep = sSnapshot.silentSleep != 0;
    const unsigned long now = millis();
    if (sSnapshot.lampOn && sSnapshot.lampRemainingS > 0)
    {
        sLampStartedAt = now;
        sLampDurationMs = sSnapshot.lampRemainingS * 1000UL;
        sLampOn = true;
        sNight = true;
    }
    else if (sSnapshot.night && sSnapshot.nightRemainingS > 0)
    {
        // the remaining part of the night: count it from "now" against the full length
        sNightStartedAt = now - (sNightMaxS - sSnapshot.nightRemainingS) * 1000UL;
        sNight = true;
    }
    sRestored = sNight.load();
    if (sRestored)
    {
        ESP_LOGW(TAG, "night continues after a restart: lamp %s, %lu s left (reset reason %d) - silent boot",
                 sLampOn.load() ? "on" : "off", (unsigned long)(sLampOn.load() ? lampRemainingS() : nightRemainingS()), (int)why);
        if (sLampOn.load())
        {
            ledController.showLamp(sRgb, sBrightness);
        }
        applyEffectCap();
    }
    writeSnapshot();
}

bool NightLamp::start(uint32_t rgb, int brightnessPercent, uint32_t seconds, const char **whyNot)
{
    const char *refused = nullptr;
    if (FactoryTest::active())
    {
        refused = "factory session";
    }
    else if (gSystemPhase != PHASE_RUNNING)
    {
        refused = "system not started";
    }
    else if (brightnessPercent < 1 || brightnessPercent > 100)
    {
        refused = "brightness must be 1-100";
    }
    else if (seconds > MAX_MINUTES * 60UL)
    {
        refused = "longer than 8 hours";
    }
    else if (seconds == 0 && !sLampOn.load())
    {
        refused = "no duration";
    }
    else if (onBattery() && battery.hasStateOfCharge() && battery.getBatteryPercentage() <= (float)BATTERY_RESERVE_PERCENT)
    {
        refused = "battery at the reserve";
    }
    if (refused)
    {
        if (whyNot)
        {
            *whyNot = refused;
        }
        ESP_LOGW(TAG, "lamp not started: %s", refused);
        return false;
    }

    sRgb = rgb & 0xFFFFFF;
    sBrightness = (uint8_t)brightnessPercent;
    if (seconds > 0)
    {
        sLampStartedAt = millis();
        sLampDurationMs = seconds * 1000UL;
    }
    const bool wasOn = sLampOn.exchange(true);
    sNight = true;
    sSilentSleep = true;
    sLowBatterySince = 0;
    ledController.showLamp(sRgb, sBrightness);
    applyEffectCap();
    writeSnapshot();
    ESP_LOGI(TAG, "lamp %s: #%06lX at %u %%, %lu s left", wasOn ? "changed" : "on", (unsigned long)sRgb,
             (unsigned)sBrightness, (unsigned long)lampRemainingS());
    return true;
}

void NightLamp::off(const char *why)
{
    if (!sLampOn.exchange(false))
    {
        return;
    }
    sNightStartedAt = millis();
    sNight = true; // dark and silent until someone uses the toy
    ledController.lampOff();
    applyEffectCap();
    writeSnapshot();
    ESP_LOGI(TAG, "lamp off (%s) - night mode: dark and silent until the toy is used, at most %lu h",
             why ? why : "?", (unsigned long)(sNightMaxS / 3600UL));
}

void NightLamp::clear(const char *why)
{
    const bool was = sNight.exchange(false);
    if (sLampOn.exchange(false))
    {
        ledController.lampOff();
    }
    if (was)
    {
        ESP_LOGI(TAG, "night mode over (%s)", why ? why : "?");
    }
    applyEffectCap();
    writeSnapshot();
}

void NightLamp::noteUserActivity()
{
    if (sNight.load() && !sLampOn.load())
    {
        clear("button");
    }
}

void NightLamp::prepareForSleep()
{
    sSnapshot.magic = 0; // the wake is a normal boot
}

void NightLamp::update()
{
    if (gSystemPhase != PHASE_RUNNING)
    {
        return;
    }
    const unsigned long now = millis();

    // A figure put on: its error may be spoken for a while, and after the lamp it ends the night.
    const bool pogo = nfcController.isPogoSwitchActive();
    if (pogo && !sPogoWas)
    {
        sFigureAt = now ? now : 1;
        if (sNight.load() && !sLampOn.load())
        {
            clear("figure");
        }
    }
    sPogoWas = pogo;

    if (sLampOn.load())
    {
        if (now - sLampStartedAt >= sLampDurationMs)
        {
            off("timer");
        }
        else if (onBattery() && battery.hasStateOfCharge() && battery.getBatteryPercentage() <= (float)BATTERY_RESERVE_PERCENT)
        {
            // 10 s of it: one odd gauge reading must not end the lamp
            if (sLowBatterySince == 0)
            {
                sLowBatterySince = now ? now : 1;
            }
            else if (now - sLowBatterySince > 10000UL)
            {
                off("battery reserve");
            }
        }
        else
        {
            sLowBatterySince = 0;
        }
    }
    else if (sNight.load() && (now - sNightStartedAt) / 1000UL >= sNightMaxS)
    {
        clear("12 hours after the lamp");
    }

    if (sNight.load() && now - sLastSnapshotAt > 5000UL)
    {
        writeSnapshot();
    }
}

bool NightLamp::lampOn() { return sLampOn.load(); }
bool NightLamp::nightMode() { return sNight.load(); }
bool NightLamp::silentSleep() { return sSilentSleep; }
bool NightLamp::restoredAtBoot() { return sRestored; }
uint32_t NightLamp::color() { return sRgb; }
uint8_t NightLamp::brightness() { return sBrightness; }
uint32_t NightLamp::remainingSeconds() { return lampRemainingS(); }

// In night mode the toy says nothing by itself. The exception is the answer to a figure that
// was just put on and cannot play: someone is awake and waiting for it.
bool NightLamp::allows(Prompt p)
{
    if (!sNight.load())
    {
        return true;
    }
    switch (p)
    {
    case Prompt::FIGURE_NO_CONTENT:
    case Prompt::FIGURE_OFFLINE:
    case Prompt::DOWNLOAD_FAILED:
    case Prompt::NFC_READ_TROUBLE:
    case Prompt::PORTAL_FAULT:
    case Prompt::STORAGE_FULL:
    case Prompt::AUDIO_FAULT:
    case Prompt::ACCOUNT_FAULT:
    {
        const uint32_t at = sFigureAt.load();
        return at != 0 && (uint32_t)millis() - at < FIGURE_WINDOW_MS;
    }
    default:
        return false;
    }
}

const char *NightLamp::reportSignature(char *buf, size_t cap)
{
    snprintf(buf, cap, "%d%d%06lX%u", sLampOn.load() ? 1 : 0, sNight.load() ? 1 : 0, (unsigned long)sRgb, (unsigned)sBrightness);
    return buf;
}

String NightLamp::reportJson()
{
    char buf[112];
    snprintf(buf, sizeof(buf), "{\"on\":%s,\"night\":%s,\"color\":\"%06lX\",\"brightness\":%u,\"remaining_s\":%lu}",
             sLampOn.load() ? "true" : "false", sNight.load() ? "true" : "false", (unsigned long)sRgb,
             (unsigned)sBrightness, (unsigned long)lampRemainingS());
    return String(buf);
}

void NightLamp::printStatus()
{
    ESP_LOGI(TAG, "lamp %s, night mode %s, colour #%06lX at %u %%, lamp %lu s left, night %lu s left, next sleep %s%s",
             sLampOn.load() ? "ON" : "off", sNight.load() ? "ON" : "off", (unsigned long)sRgb, (unsigned)sBrightness,
             (unsigned long)lampRemainingS(), (unsigned long)nightRemainingS(), sSilentSleep ? "silent" : "with its tone",
             sRestored ? ", continued after a restart" : "");
}

#ifdef TT_BENCH
void NightLamp::setNightMaxSecondsForTest(uint32_t seconds)
{
    sNightMaxS = seconds ? seconds : NIGHT_MAX_S;
    ESP_LOGI(TAG, "night mode now ends %lu s after the lamp (bench)", (unsigned long)sNightMaxS);
}
#endif
