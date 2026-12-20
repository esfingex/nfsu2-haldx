// SPDX-License-Identifier: MIT
// Android AAudio backend for the DirectSound HLE (included by guest_audio.inc).
AAudioStream* soundStream=nullptr;
int32_t soundLastXruns=0;
std::atomic<uint32_t> soundCallbackPeakUs{0};
std::atomic<bool> soundStreamRestartPending{false};
std::atomic<bool> guestAudioMuted{false};

void soundErrorCallback(AAudioStream*,void*,aaudio_result_t error){
    NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","AAudio error callback: %d (%s)",int(error),AAudio_convertResultToText(error));
    if(error==AAUDIO_ERROR_DISCONNECTED||error==AAUDIO_ERROR_TIMEOUT||
       error==AAUDIO_ERROR_INTERNAL||error==AAUDIO_ERROR_INVALID_STATE){
        soundStreamRestartPending.store(true,std::memory_order_release);
    }
}

aaudio_data_callback_result_t soundCallback(AAudioStream*,void*,void* data,int32_t frames){
    if(guestPaused.load(std::memory_order_relaxed) || guestAudioMuted.load(std::memory_order_relaxed)){
        std::memset(data,0,sizeof(float)*2*frames);
        nfs_audio_watchdog::notifyCallbackRendered();
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    auto start=std::chrono::steady_clock::now();
    soundMixer.render(static_cast<float*>(data),unsigned(frames));
    nfs_audio_watchdog::notifyCallbackRendered();
    uint32_t us=uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count());
    auto peak=soundCallbackPeakUs.load(std::memory_order_relaxed);
    while(us>peak&&!soundCallbackPeakUs.compare_exchange_weak(peak,us,std::memory_order_relaxed)){}
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
// Output buffer: 50 ms target, grown up to 120 ms after reported underruns.
// Two bursts (4-10 ms on MediaTek, Exynos and Unisoc low-latency streams) were all a
// render or guest-lock hiccup needed to break the sound on busy phones.
constexpr int32_t soundTargetMs=50,soundMaximumMs=120;
AAudioStream* openSoundStream(aaudio_performance_mode_t mode){
    AAudioStreamBuilder* builder=nullptr;
    if(AAudio_createStreamBuilder(&builder)!=AAUDIO_OK)return nullptr;
    AAudioStreamBuilder_setDirection(builder,AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(builder,AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(builder,2);
    AAudioStreamBuilder_setSharingMode(builder,AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder,mode);
    AAudioStreamBuilder_setUsage(builder,AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setContentType(builder,AAUDIO_CONTENT_TYPE_GAME);
    AAudioStreamBuilder_setBufferCapacityInFrames(builder,48000*soundMaximumMs/1000);
    AAudioStreamBuilder_setDataCallback(builder,soundCallback,nullptr);
    AAudioStreamBuilder_setErrorCallback(builder,soundErrorCallback,nullptr);
    AAudioStream* stream=nullptr;
    auto status=AAudioStreamBuilder_openStream(builder,&stream);AAudioStreamBuilder_delete(builder);
    return status==AAUDIO_OK?stream:nullptr;
}
int32_t soundFrames(int32_t milliseconds){
    int32_t frames=int32_t(soundMixer.rate)*milliseconds/1000,burst=AAudioStream_getFramesPerBurst(soundStream);
    if(burst>0)frames=(frames+burst-1)/burst*burst;
    return std::min(frames,AAudioStream_getBufferCapacityInFrames(soundStream));
}
bool startSoundStream(){
    if(soundStream)return true;
    soundStream=openSoundStream(AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    // Some MediaTek low-latency streams cap the buffer at two bursts (512 frames).
    if(soundStream&&AAudioStream_getBufferCapacityInFrames(soundStream)<AAudioStream_getSampleRate(soundStream)*soundTargetMs/1000){
        if(AAudioStream* fallback=openSoundStream(AAUDIO_PERFORMANCE_MODE_NONE)){AAudioStream_close(soundStream);soundStream=fallback;}
    }
    if(!soundStream)soundStream=openSoundStream(AAUDIO_PERFORMANCE_MODE_NONE);
    if(!soundStream)return false;
    soundMixer.rate=unsigned(AAudioStream_getSampleRate(soundStream));
    AAudioStream_setBufferSizeInFrames(soundStream,soundFrames(soundTargetMs));
    soundLastXruns=0;soundCallbackPeakUs=0;
    auto status=AAudioStream_requestStart(soundStream);
    if(status!=AAUDIO_OK){AAudioStream_close(soundStream);soundStream=nullptr;return false;}
    nfs_audio_watchdog::startWatchdogThread(soundMixer);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","AAudio stereo float stream started: %u Hz",soundMixer.rate);return true;
}

void closeSoundStreamOnly(){
    if(soundStream){
        AAudioStream* s=soundStream;
        soundStream=nullptr;
        aaudio_stream_state_t st = AAudioStream_getState(s);
        if(st != AAUDIO_STREAM_STATE_DISCONNECTED &&
           st != AAUDIO_STREAM_STATE_CLOSING &&
           st != AAUDIO_STREAM_STATE_CLOSED &&
           st != AAUDIO_STREAM_STATE_UNINITIALIZED){
            AAudioStream_requestStop(s);
        }
        AAudioStream_close(s);
    }
}

bool restartSoundStreamOnly(){
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Recreating AAudio stream on route change (preserving all voices & DirectSound buffers)");
    closeSoundStreamOnly();
    soundStreamRestartPending.store(false,std::memory_order_release);
    nfs_audio_watchdog::recordReconnectAttempt();
    return startSoundStream();
}

// Called on the guest thread after Present, never from the real-time callback.
// Grow only after an actual underrun, one burst at a time, bounded by capacity.
void serviceGuestSound(){
    nfs_audio_watchdog::serviceSyntheticClock(soundMixer);
    if(!soundStream){
        if(!guestPaused.load(std::memory_order_relaxed)&&nfs_audio_watchdog::canAttemptReconnect()){
            nfs_audio_watchdog::recordReconnectAttempt();
            startSoundStream();
        }
        return;
    }
    bool pending=soundStreamRestartPending.exchange(false,std::memory_order_acq_rel);
    aaudio_stream_state_t state=AAudioStream_getState(soundStream);
    bool stalled=nfs_audio_watchdog::isCallbackStalled();
    if(pending||stalled||state==AAUDIO_STREAM_STATE_DISCONNECTED||state==AAUDIO_STREAM_STATE_CLOSING||state==AAUDIO_STREAM_STATE_CLOSED){
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","AAudio stream disconnected or stalled (state=%d, pending=%d, stalled=%d), restarting stream...",int(state),int(pending),int(stalled));
        if(!guestPaused.load(std::memory_order_relaxed)){
            if(nfs_audio_watchdog::canAttemptReconnect()){
                restartSoundStreamOnly();
            }
        }else{
            closeSoundStreamOnly();
        }
        return;
    }
    int32_t xruns=AAudioStream_getXRunCount(soundStream),burst=AAudioStream_getFramesPerBurst(soundStream);
    int32_t size=AAudioStream_getBufferSizeInFrames(soundStream),capacity=AAudioStream_getBufferCapacityInFrames(soundStream);
    if(xruns>soundLastXruns&&burst>0&&size<soundFrames(soundMaximumMs))
        AAudioStream_setBufferSizeInFrames(soundStream,std::min(size+burst,soundFrames(soundMaximumMs)));
    if(xruns>=0)soundLastXruns=xruns;
    uint64_t clipped=0;float peak=0;unsigned active=0;double publishGapMs=0,ringMs=0;
    {
        std::unique_lock<std::mutex> lock(soundMixer.mutex, std::try_to_lock);
        if(lock.owns_lock()){
            clipped=soundMixer.clippedSamples;peak=soundMixer.peakAmplitude;
            soundMixer.clippedSamples=0;soundMixer.peakAmplitude=0;
            for(const auto& voice:soundMixer.voices)if(voice&&voice->playing.load(std::memory_order_relaxed))++active;
            for(auto& item:soundObjects){auto& object=item.second;auto& voice=object.voice;
                if(voice&&voice->playing.load(std::memory_order_relaxed)&&voice->loop.load(std::memory_order_relaxed)){
                    publishGapMs=std::max(publishGapMs,double(object.maxPublishGap.count())/1000);
                    ringMs=std::max(ringMs,1000.0*voice->samples.size()/voice->block()/voice->frequency.load(std::memory_order_relaxed));
                }
                object.maxPublishGap={};
            }
        }
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSMW","Audio producer: maxPublishGap=%.2f ms ring=%.2f ms",publishGapMs,ringMs);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSMW","Audio mix: active=%u peak=%.4f clipped=%llu",active,double(peak),static_cast<unsigned long long>(clipped));
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSMW","Audio health: xruns=%d buffer=%d/%d burst=%d rate=%u callbackPeak=%u us mode=%d",
        xruns,AAudioStream_getBufferSizeInFrames(soundStream),capacity,burst,soundMixer.rate,
        soundCallbackPeakUs.exchange(0,std::memory_order_relaxed),int(AAudioStream_getPerformanceMode(soundStream)));
}

inline void platformAudioShutdown(){
    closeSoundStreamOnly();
}
inline void platformAudioOnPauseChanged(bool previous, bool paused){
    if (previous != paused && soundStream && !paused) {
        aaudio_stream_state_t state = AAudioStream_getState(soundStream);
        if (state == AAUDIO_STREAM_STATE_DISCONNECTED || state == AAUDIO_STREAM_STATE_CLOSING ||
            state == AAUDIO_STREAM_STATE_CLOSED) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2",
                            "AAudio stream disconnected while paused, recreating stream...");
            restartSoundStreamOnly();
        } else {
            aaudio_result_t status = AAudioStream_requestStart(soundStream);
            if (status != AAUDIO_OK && status != AAUDIO_ERROR_INVALID_STATE) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "NFSU2",
                                "AAudio resume failed: %d, recreating stream", int(status));
                restartSoundStreamOnly();
            }
        }
    }
}
inline void platformAudioStallTick(bool paused){
    if(!paused && nfs_audio_watchdog::isCallbackStalled() && nfs_audio_watchdog::canAttemptReconnect())
        soundStreamRestartPending.store(true,std::memory_order_release);
}
inline void platformAudioRequestRestart(){
    soundStreamRestartPending.store(true,std::memory_order_release);
}
