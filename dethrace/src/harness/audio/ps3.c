#define MA_NO_RUNTIME_LINKING
#define MA_NO_DEVICE_IO
// Disable miniaudio's 'null' device fallback. A proper device must be found to enable playback
#define MA_NO_NULL

#include "harness/audio.h"
#include <audio/audio.h>
#include <sys/event_queue.h>
#include <pthread.h>
#include "harness/config.h"
#include "harness/os.h"
#include "harness/trace.h"

// Must come before miniaudio.h
#define STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio/miniaudio.h"

// Must come after miniaudio.h
#undef STB_VORBIS_HEADER_ONLY
#include "stb/stb_vorbis.c"

#include <assert.h>
#include <stdio.h>
#include <string.h>

extern void PS3_UDP_Log(const char*, ...);

// duplicates DETHRACE/constants.h but is a necessary evil(?)
static int kMem_S3_DOS_SOS_channel = 234;

typedef struct tMiniaudio_sample {
    ma_audio_buffer_ref buffer_ref;
    ma_sound sound;
    int init_volume;
    int init_pan;
    int init_new_rate;
    int initialized;
} tMiniaudio_sample;

typedef struct tMiniaudio_stream {
    int frame_size_in_bytes;
    int sample_rate;
    int needs_converting;
    ma_paged_audio_buffer_data paged_audio_buffer_data;
    ma_paged_audio_buffer paged_audio_buffer;
    ma_data_converter data_converter;
    ma_sound sound;
    int paged_data_initialized;
    int paged_buffer_initialized;
    int sound_initialized;
    int converter_initialized;
} tMiniaudio_stream;

ma_engine engine;
ma_sound cda_sound;
int cda_sound_initialized;
int ma_engine_initialized;

static u32 ps3_audio_port;
static audioPortConfig ps3_audio_config;
static sys_event_queue_t ps3_audio_queue;
static sys_ipc_key_t ps3_audio_key;
static pthread_t ps3_audio_thread;
static int ps3_audio_running = 0;
static pthread_mutex_t ps3_audio_mutex = PTHREAD_MUTEX_INITIALIZER;
static int ps3_audio_initialized = 0;

static void* PS3_AudioThread(void* arg) {
    sys_event_t event;
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&ps3_audio_mutex);
        int running = ps3_audio_running;
        pthread_mutex_unlock(&ps3_audio_mutex);
        if (!running) break;
        if (sysEventQueueReceive(ps3_audio_queue, &event, 20000) != 0) continue;
        u64 current = *(volatile u64*)(uintptr_t)ps3_audio_config.readIndex;
        u32 block = (current + 1) % ps3_audio_config.numBlocks;
        float* buffer = (float*)(uintptr_t)ps3_audio_config.audioDataStart + block * AUDIO_BLOCK_SAMPLES * 2;
        memset(buffer, 0, AUDIO_BLOCK_SAMPLES * 2 * sizeof(float));
        ma_engine_read_pcm_frames(&engine, buffer, AUDIO_BLOCK_SAMPLES, NULL);
        __asm__ volatile("sync" ::: "memory");
    }
    return NULL;
}

static int PS3_AudioStart(void) {
    audioPortParam param;
    memset(&param, 0, sizeof(param));
    param.numChannels = AUDIO_PORT_2CH;
    param.numBlocks = AUDIO_BLOCK_8;
    param.attrib = AUDIO_PORT_INITLEVEL;
    param.level = 1.0f;
    if (audioInit() != 0) return -1;
    if (audioPortOpen(&param, &ps3_audio_port) != 0) goto fail_init;
    if (audioGetPortConfig(ps3_audio_port, &ps3_audio_config) != 0) goto fail_port;
    if (audioCreateNotifyEventQueue(&ps3_audio_queue, &ps3_audio_key) != 0) goto fail_port;
    if (audioSetNotifyEventQueue(ps3_audio_key) != 0) goto fail_queue;
    memset((void*)(uintptr_t)ps3_audio_config.audioDataStart, 0, ps3_audio_config.portSize);
    sysEventQueueDrain(ps3_audio_queue);
    if (audioPortStart(ps3_audio_port) != 0) goto fail_notify;
    ps3_audio_running = 1;
    if (pthread_create(&ps3_audio_thread, NULL, PS3_AudioThread, NULL) != 0) goto fail_start;
    ps3_audio_initialized = 1;
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("AUDIO: Native PS3 audio started successfully\n");
#endif
    return 0;
fail_start:
    ps3_audio_running = 0;
    audioPortStop(ps3_audio_port);
fail_notify:
    audioRemoveNotifyEventQueue(ps3_audio_key);
fail_queue:
    sysEventQueueDestroy(ps3_audio_queue, 0);
fail_port:
    audioPortClose(ps3_audio_port);
fail_init:
    audioQuit();
    return -1;
}

static void PS3_AudioStop(void) {
    if (!ps3_audio_initialized) return;
    pthread_mutex_lock(&ps3_audio_mutex);
    ps3_audio_running = 0;
    pthread_mutex_unlock(&ps3_audio_mutex);
    pthread_join(ps3_audio_thread, NULL);
    audioPortStop(ps3_audio_port);
    audioRemoveNotifyEventQueue(ps3_audio_key);
    sysEventQueueDestroy(ps3_audio_queue, 0);
    audioPortClose(ps3_audio_port);
    audioQuit();
    ps3_audio_initialized = 0;
}

tAudioBackend_error_code AudioBackend_Init(void) {
    ma_result result;
    ma_engine_config config;

    config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.channels = 2;
    config.sampleRate = 48000;
    result = ma_engine_init(&config, &engine);
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("AUDIO: ma_engine_init result=%d\n", (int)result);
#endif
    if (result != MA_SUCCESS) {
        printf("Failed to initialize audio engine.");
        return eAB_error;
    }
    LOG_INFO2("Playback device: %s", "PS3 native audio");
    ma_engine_set_volume(&engine, harness_game_config.volume_multiplier);
    if (PS3_AudioStart() != 0) {
        ma_engine_uninit(&engine);
        return eAB_error;
    }
    ma_engine_initialized = 1;

    return eAB_success;
}

tAudioBackend_error_code AudioBackend_InitCDA(void) {
    // check if music files are present or not
    if (access("MUSIC/Track02.ogg", F_OK) == -1) {
        return eAB_error;
    }
    return eAB_success;
}

void AudioBackend_UnInit(void) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("AUDIO: AudioBackend_UnInit called, initialized=%d\n", ma_engine_initialized);
#endif
    if (!ma_engine_initialized) return;
    PS3_AudioStop();
    ma_engine_uninit(&engine);
    ma_engine_initialized = 0;
}

void AudioBackend_UnInitCDA(void) {
}

tAudioBackend_error_code AudioBackend_StopCDA(void) {
    if (!cda_sound_initialized) {
        return eAB_success;
    }
    if (ma_sound_is_playing(&cda_sound)) {
        ma_sound_stop(&cda_sound);
    }
    ma_sound_uninit(&cda_sound);
    cda_sound_initialized = 0;
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_PlayCDA(int track) {
    char path[256];
    ma_result result;

    sprintf(path, "MUSIC/Track0%d.ogg", track);

    if (access(path, F_OK) == -1) {
        return eAB_error;
    }

    // ensure we are not still playing a track
    AudioBackend_StopCDA();

    result = ma_sound_init_from_file(&engine, path, 0, NULL, NULL, &cda_sound);
    if (result != MA_SUCCESS) {
        return eAB_error;
    }
    cda_sound_initialized = 1;
    result = ma_sound_start(&cda_sound);
    if (result != MA_SUCCESS) {
        return eAB_error;
    }
    return eAB_success;
}

int AudioBackend_CDAIsPlaying(void) {
    if (!cda_sound_initialized) {
        return 0;
    }
    return ma_sound_is_playing(&cda_sound);
}

tAudioBackend_error_code AudioBackend_SetCDAVolume(int volume) {
    if (!cda_sound_initialized) {
        return eAB_error;
    }
    ma_sound_set_volume(&cda_sound, volume / 255.0f);
    return eAB_success;
}

void* AudioBackend_AllocateSampleTypeStruct(void) {
    tMiniaudio_sample* sample_struct;
    sample_struct = BrMemAllocate(sizeof(tMiniaudio_sample), kMem_S3_DOS_SOS_channel);
    if (sample_struct == NULL) {
        return 0;
    }
    memset(sample_struct, 0, sizeof(tMiniaudio_sample));
    return sample_struct;
}

tAudioBackend_error_code AudioBackend_PlaySample(void* type_struct_sample, int channels, void* data, int size, int rate, int loop) {
    tMiniaudio_sample* miniaudio;
    ma_result result;
    ma_int32 flags;

    miniaudio = (tMiniaudio_sample*)type_struct_sample;
    assert(miniaudio != NULL);

    result = ma_audio_buffer_ref_init(ma_format_u8, channels, data, size / channels, &miniaudio->buffer_ref);
    miniaudio->buffer_ref.sampleRate = rate;
    if (result != MA_SUCCESS) {
        return eAB_error;
    }

    flags = MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_SPATIALIZATION;
    result = ma_sound_init_from_data_source(&engine, &miniaudio->buffer_ref, flags, NULL, &miniaudio->sound);
    if (result != MA_SUCCESS) {
        return eAB_error;
    }
    miniaudio->initialized = 1;

    if (miniaudio->init_volume > 0) {
        AudioBackend_SetVolume(type_struct_sample, miniaudio->init_volume);
        AudioBackend_SetPan(type_struct_sample, miniaudio->init_pan);
        AudioBackend_SetFrequency(type_struct_sample, rate, miniaudio->init_new_rate);
    }

    ma_sound_set_looping(&miniaudio->sound, loop);
    result = ma_sound_start(&miniaudio->sound);
    return eAB_success;
}

int AudioBackend_SoundIsPlaying(void* type_struct_sample) {
    tMiniaudio_sample* miniaudio;

    miniaudio = (tMiniaudio_sample*)type_struct_sample;
    assert(miniaudio != NULL);

    if (!miniaudio->initialized) {
        return 0;
    }

    if (ma_sound_is_playing(&miniaudio->sound)) {
        return 1;
    }
    return 0;
}

tAudioBackend_error_code AudioBackend_SetVolume(void* type_struct_sample, int volume) {
    tMiniaudio_sample* miniaudio;
    float linear_volume;

    miniaudio = (tMiniaudio_sample*)type_struct_sample;
    assert(miniaudio != NULL);

    if (!miniaudio->initialized) {
        miniaudio->init_volume = volume;
        return eAB_success;
    }

    linear_volume = volume / 510.0f;
    ma_sound_set_volume(&miniaudio->sound, linear_volume);
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_SetPan(void* type_struct_sample, int pan) {
    tMiniaudio_sample* miniaudio;

    miniaudio = (tMiniaudio_sample*)type_struct_sample;
    assert(miniaudio != NULL);

    if (!miniaudio->initialized) {
        miniaudio->init_pan = pan;
        return eAB_success;
    }

    // convert from directsound -10000 - 10000 pan scale
    ma_sound_set_pan(&miniaudio->sound, pan / 10000.0f);
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_SetFrequency(void* type_struct_sample, int original_rate, int new_rate) {
    tMiniaudio_sample* miniaudio;

    miniaudio = (tMiniaudio_sample*)type_struct_sample;
    assert(miniaudio != NULL);

    if (!miniaudio->initialized) {
        miniaudio->init_new_rate = new_rate;
        return eAB_success;
    }

    // convert from directsound frequency to linear pitch scale
    ma_sound_set_pitch(&miniaudio->sound, (new_rate / (float)original_rate));
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_SetVolumeSeparate(void* type_struct_sample, int left_volume, int right_volume) {
    return eAB_error;
}

tAudioBackend_error_code AudioBackend_StopSample(void* type_struct_sample) {
    tMiniaudio_sample* miniaudio;

    miniaudio = (tMiniaudio_sample*)type_struct_sample;
    assert(miniaudio != NULL);

    if (miniaudio->initialized) {
        ma_sound_stop(&miniaudio->sound);
        ma_sound_uninit(&miniaudio->sound);
        ma_audio_buffer_ref_uninit(&miniaudio->buffer_ref);
        miniaudio->initialized = 0;
    }
    return eAB_success;
}

tAudioBackend_stream* AudioBackend_StreamOpen(int bit_depth, int channels, unsigned int sample_rate) {
    tMiniaudio_stream* new;
    ma_data_converter_config data_converter_config;

    new = malloc(sizeof(tMiniaudio_stream));
    if (new == NULL) {
        LOG_WARN("Failed to allocate audio stream");
        return NULL;
    }
    memset(new, 0, sizeof(*new));
    new->sample_rate = sample_rate;
    ma_format format;
    switch (bit_depth) {
    case 8:
        format = ma_format_u8;
        new->frame_size_in_bytes = 1 * channels;
        break;
    case 16:
        format = ma_format_s16;
        new->frame_size_in_bytes = 2 * channels;
        break;
    case 24:
        format = ma_format_s24;
        new->frame_size_in_bytes = 3 * channels;
        break;
    case 32:
        format = ma_format_s32;
        new->frame_size_in_bytes = 4 * channels;
        break;
    default:
        goto failed;
    }

    if (new->frame_size_in_bytes == 0 || channels <= 0 || sample_rate == 0 ||
        ma_paged_audio_buffer_data_init(format, channels, &new->paged_audio_buffer_data) != MA_SUCCESS) {
        LOG_WARN("Failed to create paged audio buffer data");
        goto failed;
    }
    new->paged_data_initialized = 1;

    ma_paged_audio_buffer_config paged_audio_buffer_config = ma_paged_audio_buffer_config_init(&new->paged_audio_buffer_data);
    if (ma_paged_audio_buffer_init(&paged_audio_buffer_config, &new->paged_audio_buffer) != MA_SUCCESS) {
        LOG_WARN("Failed to create paged audio buffer for smacker audio stream");
        goto failed;
    }
    new->paged_buffer_initialized = 1;

    if (ma_sound_init_from_data_source(&engine, &new->paged_audio_buffer, MA_SOUND_FLAG_NO_PITCH | MA_SOUND_FLAG_NO_SPATIALIZATION, NULL, &new->sound) != MA_SUCCESS) {
        LOG_WARN("Failed to create sound from data source");
        goto failed;
    }
    new->sound_initialized = 1;

    // allocate and initialize data converter if miniaudio engine and Smack file soundtrack sample rates differ
    if (ma_engine_get_sample_rate(&engine) != sample_rate) {
        new->needs_converting = 1;
        data_converter_config = ma_data_converter_config_init(format, format, channels, channels, sample_rate, ma_engine_get_sample_rate(&engine));
        if (ma_data_converter_init(&data_converter_config, NULL, &new->data_converter) != MA_SUCCESS) {
            LOG_WARN("Failed to create sound data converter");
            goto failed;
        }
        new->converter_initialized = 1;
    }
    return new;

failed:
    if (new->converter_initialized)
        ma_data_converter_uninit(&new->data_converter, NULL);
    if (new->sound_initialized)
        ma_sound_uninit(&new->sound);
    if (new->paged_buffer_initialized)
        ma_paged_audio_buffer_uninit(&new->paged_audio_buffer);
    if (new->paged_data_initialized)
        ma_paged_audio_buffer_data_uninit(&new->paged_audio_buffer_data, NULL);
    free(new);
    return NULL;
}

tAudioBackend_error_code AudioBackend_StreamWrite(void* stream_handle, const unsigned char* data, unsigned long size) {
    tMiniaudio_stream* stream = stream_handle;
    ma_uint64 nb_frames_in;
    ma_uint64 nb_frames_out;
    ma_uint64 current_pos;
    ma_paged_audio_buffer_page* new_page;

    if (ma_paged_audio_buffer_get_length_in_pcm_frames(&stream->paged_audio_buffer, &current_pos) != MA_SUCCESS) {
        LOG_WARN("ma_paged_audio_buffer_get_length_in_pcm_frames failed");
        return eAB_error;
    }

    // do we need to convert the sample frequency?
    if (stream->needs_converting) {
        nb_frames_in = size / stream->frame_size_in_bytes;
        if (ma_data_converter_get_expected_output_frame_count(&stream->data_converter, nb_frames_in, &nb_frames_out) != MA_SUCCESS) {
            return eAB_error;
        }
        nb_frames_out += 1;

        if (ma_paged_audio_buffer_data_allocate_page(&stream->paged_audio_buffer_data, nb_frames_out, NULL, NULL, &new_page) != MA_SUCCESS) {
            LOG_WARN("ma_paged_audio_buffer_data_allocate_page failed");
            return eAB_error;
        }
        if (ma_data_converter_process_pcm_frames(&stream->data_converter, data, &nb_frames_in, new_page->pAudioData, &nb_frames_out) != MA_SUCCESS) {
            ma_paged_audio_buffer_data_free_page(&stream->paged_audio_buffer_data, new_page, NULL);
            LOG_WARN("ma_data_converter_process_pcm_frames failed");
            return eAB_error;
        }
        if (nb_frames_out == 0) {
            ma_paged_audio_buffer_data_free_page(&stream->paged_audio_buffer_data, new_page, NULL);
            return eAB_success;
        }
        new_page->sizeInFrames = nb_frames_out;
        if (ma_paged_audio_buffer_data_append_page(&stream->paged_audio_buffer_data, new_page) != MA_SUCCESS) {
            ma_paged_audio_buffer_data_free_page(&stream->paged_audio_buffer_data, new_page, NULL);
            LOG_WARN("ma_paged_audio_buffer_data_append_page failed");
            return eAB_error;
        }
    } else { // no sampling frequency conversion needed
        if (ma_paged_audio_buffer_data_allocate_and_append_page(&stream->paged_audio_buffer_data, (ma_uint32)(size / (ma_uint64)stream->frame_size_in_bytes), data, NULL) != MA_SUCCESS) {
            LOG_WARN("ma_paged_audio_buffer_data_allocate_and_append_page failed");
            return eAB_error;
        }
    }

    if (!ma_sound_is_playing(&stream->sound)) {
        // seek either at start, or where the accumulated value hasn't played yet
        if (ma_sound_seek_to_pcm_frame(&stream->sound, current_pos) != MA_SUCCESS) {
            LOG_WARN("ma_sound_seek_to_pcm_frame failed");
        }
        if (ma_sound_start(&stream->sound) != MA_SUCCESS) {
            LOG_WARN("ma_sound_start failed");
        }
    }
    if (ma_sound_at_end(&stream->sound)) {
        LOG_WARN("video not playing fast enough: sound starved!");
    }
    return eAB_success;
}

tAudioBackend_error_code AudioBackend_StreamClose(tAudioBackend_stream* stream_handle) {
#ifdef DETHRACE_PS3_DIAGNOSTICS
    PS3_UDP_Log("AUDIO: StreamClose called, engine=%d native=%d\n", ma_engine_initialized, ps3_audio_initialized);
#endif
    tMiniaudio_stream* stream = stream_handle;
    if (stream->needs_converting) {
        ma_data_converter_uninit(&stream->data_converter, NULL);
    }
    ma_sound_stop(&stream->sound);
    ma_sound_uninit(&stream->sound);
    ma_paged_audio_buffer_uninit(&stream->paged_audio_buffer);
    ma_paged_audio_buffer_data_uninit(&stream->paged_audio_buffer_data, NULL);

    free(stream);
    return eAB_success;
}
