// Manual integration probe: creates two silent sessions owned by this executable.
// Never selects another program or changes endpoint master volume.
#include "shell/taskbar_audio.h"
#include "win32_path.h"

#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>

#include <cmath>
#include <iostream>

using namespace atrium;

int main()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    winrt::com_ptr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(enumerator.put()))) ||
        FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put()))) {
        std::cout << "SKIP: no default render device\n";
        return 77;
    }
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::cout << (ok ? "PASS: " : "FAIL: ") << name << '\n';
        if (!ok)
            ++failures;
    };
    winrt::com_ptr<IAudioClient> clients[2];
    winrt::com_ptr<ISimpleAudioVolume> volumes[2];
    for (int i = 0; i < 2; ++i) {
        winrt::check_hresult(device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, clients[i].put_void()));
        WAVEFORMATEX* format = nullptr;
        winrt::check_hresult(clients[i]->GetMixFormat(&format));
        GUID session{};
        winrt::check_hresult(CoCreateGuid(&session));
        const HRESULT hr = clients[i]->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, format, &session);
        CoTaskMemFree(format);
        winrt::check_hresult(hr);
        winrt::check_hresult(clients[i]->GetService(IID_PPV_ARGS(volumes[i].put())));
        winrt::check_hresult(volumes[i]->SetMasterVolume(i ? 0.7f : 0.3f, nullptr));
        winrt::check_hresult(volumes[i]->SetMute(FALSE, nullptr));
    }
    winrt::com_ptr<IAudioEndpointVolume> master;
    winrt::check_hresult(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, master.put_void()));
    float before = 0, after = 0;
    BOOL muteBefore = FALSE, muteAfter = FALSE;
    winrt::check_hresult(master->GetMasterVolumeLevelScalar(&before));
    winrt::check_hresult(master->GetMute(&muteBefore));
    const std::vector<AppProcessIdentity> target{{ModulePath(), {}}};
    auto change = [&](int delta, bool toggle = false) { return ChangeTaskbarAudio(target, delta, toggle); };
    auto result = change(10);
    float low = 0;
    winrt::check_hresult(volumes[0]->GetMasterVolume(&low));
    check(result.state == TaskbarAudioResult::State::Ready && result.volume == 80 && std::abs(low - 0.4f) < 0.001f,
          "both real sessions adjusted, relative balance preserved");
    result = change(0, true);
    check(result.muted && result.volume == 80, "mute all sessions without losing volume");
    result = change(0, true);
    check(!result.muted && result.volume == 80, "unmute all sessions");
    result = change(-100);
    check(result.muted && result.volume == 0, "lower clamp and automatic mute");
    result = change(10);
    check(!result.muted && result.volume == 10, "scroll from zero unmutes");
    result = change(200);
    check(!result.muted && result.volume == 100, "upper clamp");
    const std::vector<AppProcessIdentity> missing{{L"Z:\\AtriumMissingAudioProbe.exe", {}}};
    result = ChangeTaskbarAudio(missing, -10, false);
    check(result.state == TaskbarAudioResult::State::NoSession && change(0).volume == 100, "missing target never falls back to other audio");
    const HWND notify = CreateWindowExW(0, L"STATIC", L"Atrium Audio Probe", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    winrt::check_bool(notify != nullptr);
    {
        TaskbarAudio worker(notify, WM_APP);
        worker.Submit(L"probe", target, -10, false);
        const auto id = worker.Submit(L"probe", target, -10, false);
        const ULONGLONG deadline = GetTickCount64() + 5000;
        bool received = false;
        while (GetTickCount64() < deadline) {
            const auto value = worker.TakeResult();
            if (value && value->request == id) {
                received = value->state == TaskbarAudioResult::State::Ready && value->volume == 80;
                break;
            }
            const auto now = GetTickCount64();
            if (now >= deadline)
                break;
            MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(deadline - now), QS_POSTMESSAGE, MWMO_INPUTAVAILABLE);
            MSG message{};
            while (PeekMessageW(&message, notify, WM_APP, WM_APP, PM_REMOVE)) {
                // Completion data lives in the worker mailbox, not in window-message pointers.
            }
        }
        check(received, "worker serializes consecutive wheel requests");
    }
    DestroyWindow(notify);
    winrt::check_hresult(master->GetMasterVolumeLevelScalar(&after));
    winrt::check_hresult(master->GetMute(&muteAfter));
    check(before == after && muteBefore == muteAfter, "system master volume and mute unchanged");
    return failures ? 1 : 0;
}
