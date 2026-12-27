#ifndef CALLSOUND_HPP
#define CALLSOUND_HPP

#include <QString>

#include <audio/audio_manager_routing.h>
#include <string.h>
#include <sys/asoundlib.h>

// The microphone or the speaker during a call, in pieces of 20 ms. The phone has a device for
// calls, with echo cancelling; the usual ones are only for when that doesn't open.
static const int CALL_RATE = 16000;                 // enough for speech
static const int CALL_FRAME = CALL_RATE / 50;       // samples in a piece
static const int CALL_FRAME_BYTES = CALL_FRAME * 2;

struct CallSound {
    snd_pcm_t *pcm;
    unsigned int manager;
    int channel, fragment;
    int breaks; // times it ran empty or full
    QString how;

    CallSound() : pcm(0), manager(0), channel(0), fragment(0), breaks(0) {}
    ~CallSound() { close(); }

    void close()
    {
        if (!pcm) return;
        snd_pcm_plugin_flush(pcm, channel);
        snd_pcm_close(pcm);
        audio_manager_free_handle(manager);
        pcm = 0;
    }

    bool open(bool capture, QString &problems)
    {
        channel = capture ? SND_PCM_CHANNEL_CAPTURE : SND_PCM_CHANNEL_PLAYBACK;
        int mode = capture ? SND_PCM_OPEN_CAPTURE : SND_PCM_OPEN_PLAYBACK;
        for (int way = 0; way < 3; way++) {
            int card = 0, device = 0, error;
            if (way == 0) {
                // Meant for calls: with echo cancelling
                char name[] = "voice";
                how = "voice device";
                error = audio_manager_snd_pcm_open_name(AUDIO_TYPE_VIDEO_CHAT, &pcm, &manager, name, mode);
            } else {
                how = way == 1 ? "usual device, for calls" : "usual device, for media";
                error = audio_manager_snd_pcm_open_preferred(way == 1 ? AUDIO_TYPE_VIDEO_CHAT : AUDIO_TYPE_MULTIMEDIA,
                                                             &pcm, &manager, &card, &device, mode);
            }
            if (error < 0) {
                problems += how + " did not open: " + snd_strerror(error) + "\n";
                pcm = 0;
                continue;
            }
            if (setUp(problems)) return true;
            close();
        }
        return false;
    }

    bool setUp(QString &problems)
    {
        snd_pcm_plugin_set_disable(pcm, PLUGIN_DISABLE_MMAP);
        snd_pcm_channel_info_t info;
        memset(&info, 0, sizeof info);
        info.channel = channel;
        int error = snd_pcm_plugin_info(pcm, &info);
        if (error < 0) {
            problems += how + " gave no information: " + snd_strerror(error) + "\n";
            return false;
        }
        snd_pcm_channel_params_t params;
        memset(&params, 0, sizeof params);
        params.channel = channel;
        params.mode = SND_PCM_MODE_BLOCK;
        params.start_mode = channel == SND_PCM_CHANNEL_CAPTURE ? SND_PCM_START_DATA : SND_PCM_START_FULL;
        params.stop_mode = SND_PCM_STOP_STOP;
        params.buf.block.frag_size = CALL_FRAME_BYTES;
        params.buf.block.frags_min = 1;
        params.buf.block.frags_max = channel == SND_PCM_CHANNEL_CAPTURE ? -1 : 4;
        params.format.interleave = 1;
        params.format.rate = CALL_RATE;
        params.format.voices = 1;
        params.format.format = SND_PCM_SFMT_S16_LE;
        error = snd_pcm_plugin_params(pcm, &params);
        if (error < 0) {
            problems += how + " did not take the settings: " + snd_strerror(error) + ", " +
                        QString::number(params.why_failed) + "\n";
            return false;
        }
        snd_pcm_channel_setup_t setup;
        memset(&setup, 0, sizeof setup);
        setup.channel = channel;
        setup.mode = SND_PCM_MODE_BLOCK;
        error = snd_pcm_plugin_setup(pcm, &setup);
        if (error >= 0) error = snd_pcm_plugin_prepare(pcm, channel);
        if (error < 0) {
            problems += how + " did not start: " + snd_strerror(error) + "\n";
            return false;
        }
        fragment = setup.buf.block.frag_size > 0 ? setup.buf.block.frag_size : CALL_FRAME_BYTES;
        how += ", " + QString::number(setup.format.rate) + " Hz, pieces of " +
               QString::number(fragment / 2 * 1000 / CALL_RATE) + " ms";
        return true;
    }

    // From the loudspeaker, or the earpiece. With a headset it goes there either way. This
    // works while the stream plays, but only if no other handle of the type "voice" is
    // active: see Notifier::letGo().
    bool route(bool loud)
    {
        if (audio_manager_set_handle_type(manager, loud ? AUDIO_TYPE_VIDEO_CHAT : AUDIO_TYPE_VOICE,
                                          AUDIO_DEVICE_DEFAULT, AUDIO_DEVICE_DEFAULT) >= 0) return true;
        return audio_manager_set_handle_type(manager, AUDIO_TYPE_UNCHANGED, loud ? AUDIO_DEVICE_SPEAKER : AUDIO_DEVICE_HANDSET,
                                             AUDIO_DEVICE_UNCHANGED) >= 0;
    }

    // Where the phone's sound goes now, for the log
    static QString wayOut()
    {
        audio_manager_device_t device = AUDIO_DEVICE_DEFAULT;
        if (audio_manager_get_default_device(&device) < 0) return "unknown";
        return audio_manager_get_device_name(device);
    }

    // After it ran empty or full
    bool recover()
    {
        snd_pcm_channel_status_t status;
        memset(&status, 0, sizeof status);
        status.channel = channel;
        if (snd_pcm_plugin_status(pcm, &status) < 0) return false;
        if (status.status == SND_PCM_STATUS_READY || status.status == SND_PCM_STATUS_UNDERRUN ||
            status.status == SND_PCM_STATUS_OVERRUN || status.status == SND_PCM_STATUS_CHANGE) {
            breaks++;
            return snd_pcm_plugin_prepare(pcm, channel) >= 0;
        }
        return true;
    }
};

#endif
