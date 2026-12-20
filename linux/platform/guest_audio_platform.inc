// SPDX-License-Identifier: MIT
// Linux SDL3 backend for the DirectSound HLE (included by guest_audio.inc).
std::atomic<bool> soundStreamRestartPending{false};
std::atomic<bool> guestAudioMuted{false};
extern "C" bool nfsu2_linux_audio_start(PcmMixer*) __attribute__((weak));
extern "C" void nfsu2_linux_audio_stop() __attribute__((weak));
[[maybe_unused]] void serviceGuestSound(){}
bool startSoundStream(){
    // Desktop players render the mixer from SDL3. When the host does not provide
    // an output (headless tests, haldx-console) fall back to the synthetic clock
    // so DirectSound buffer positions still advance.
    if(nfsu2_linux_audio_start&&nfsu2_linux_audio_start(&soundMixer))return true;
    nfs_audio_watchdog::startWatchdogThread(soundMixer);
    return true;
}
inline void closeSoundStreamOnly(){}
inline bool restartSoundStreamOnly(){return true;}

inline void platformAudioShutdown(){
    if(nfsu2_linux_audio_stop)nfsu2_linux_audio_stop();
}
inline void platformAudioOnPauseChanged(bool /*previous*/, bool /*paused*/) {}
inline void platformAudioStallTick(bool /*paused*/) {}
inline void platformAudioRequestRestart() {}
