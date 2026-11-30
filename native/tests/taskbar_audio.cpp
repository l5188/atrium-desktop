#include "shell/taskbar_audio.h"
#include "taskbar_volume_gesture.h"
#include "settings.h"

#include <iostream>
#include <limits>
#include <vector>

using namespace atrium;

int main()
{
    int failures = 0;
    auto check = [&](bool ok, const char* message) {
        if (!ok) {
            std::cerr << "FAIL: " << message << '\n';
            ++failures;
        }
    };
    Settings settings;
    check(settings.taskbarAppVolumeStep == 2, "default wheel step is two percentage points");
    settings.taskbarAppVolumeStep = 7;
    settings.Clamp();
    check(settings.taskbarAppVolumeStep == 7, "custom wheel step is retained");
    settings.taskbarAppVolumeStep = 0;
    settings.Clamp();
    check(settings.taskbarAppVolumeStep == 1, "wheel step has a one-point minimum");
    settings.taskbarAppVolumeStep = 99;
    settings.Clamp();
    check(settings.taskbarAppVolumeStep == 20, "wheel step has a twenty-point maximum");
    settings.taskbarAppVolumeStep = 2.5;
    settings.Clamp();
    check(settings.taskbarAppVolumeStep == 3, "fractional wheel step rounds to a whole percentage point");
    settings.taskbarAppVolumeStep = std::numeric_limits<double>::quiet_NaN();
    settings.Clamp();
    check(settings.taskbarAppVolumeStep == 2, "non-number wheel step falls back to two");
    const std::vector<AppProcessIdentity> desktop{{L"C:\\Apps\\player.exe", L"Player.Desktop"}};
    check(AudioIdentityMatches({L"c:\\apps\\PLAYER.EXE", {}}, desktop), "browser/helper processes match the full executable path");
    check(!AudioIdentityMatches({L"D:\\Other\\player.exe", {}}, desktop), "same filename in another folder must not match");
    check(!AudioIdentityMatches({{}, {}}, desktop), "unknown process must not match");
    check(!AudioIdentityMatches({L"C:\\Apps\\player.exe", {}}, {}), "empty target must not match");
    const std::vector<AppProcessIdentity> packaged{{L"C:\\Apps\\host.exe", L"Package_123!Music"}};
    check(AudioIdentityMatches({L"C:\\Apps\\helper.exe", L"package_123!music"}, packaged), "exact AUMID can match another executable");
    check(!AudioIdentityMatches({L"C:\\Apps\\host.exe", L"Package_123!Video"}, packaged), "sibling packaged app must not match");
    check(!AudioIdentityMatches({L"C:\\Apps\\host.exe", {}}, packaged), "missing packaged identity must not fall back to a shared executable");
    TaskbarVolumeWheel wheel;
    check(wheel.Add(L"a", 40) == 0 && wheel.Add(L"a", 40) == 0 && wheel.Add(L"a", 40) == 1, "partial notches accumulate");
    check(wheel.Add(L"a", -60) == 0 && wheel.Add(L"a", -60) == -1, "negative notches accumulate");
    check(wheel.Add(L"a", 360) == 3, "multiple notches stay intact");
    check(wheel.Add(L"a", 90) == 0 && wheel.Add(L"b", 30) == 0, "switching apps resets the remainder");
    wheel.Reset();
    check(wheel.Add(L"b", 90) == 0, "leaving the bar resets the remainder");
    check(wheel.Add(L"", 120) == 0 && wheel.Add(L"b", 30) == 0, "empty space does not carry wheel motion into an app");
    return failures ? 1 : 0;
}
