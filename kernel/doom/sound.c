#include "platform.h"
#include "../audio.h"
#include "runtime.h"
#include "i_sound.h"
#include "w_wad.h"
#include "z_zone.h"

static int use_prefix;
static int pinned[AUDIO_CHANNELS];  /* Lump number plus one; 0 means free. */

static boolean effects_init(boolean prefix)
{
    use_prefix = prefix;
    return audio_available();
}

static int sound_lump(sfxinfo_t *sfx)
{
    char name[9];
    if (sfx->link) sfx = sfx->link;
    snprintf(name, sizeof(name), "%s%s", use_prefix ? "ds" : "", sfx->name);
    return W_CheckNumForName(name);
}

static void release_channel(int ch)
{
    if ((unsigned)ch >= AUDIO_CHANNELS || !pinned[ch]) return;
    int lump = pinned[ch];
    pinned[ch] = 0;
    for (int i = 0; i < AUDIO_CHANNELS; i++) if (pinned[i] == lump) return;
    W_ReleaseLumpNum(lump - 1);
}

static void stop_channel(int ch)
{
    audio_stop_sample(ch);
    release_channel(ch);
}

static void update_effects(void)
{
    for (int i = 0; i < AUDIO_CHANNELS; i++)
        if (pinned[i] && !audio_sample_active(i)) release_channel(i);
}

static void shutdown_effects(void)
{
    audio_stop_effects();
    update_effects();
}

static int start_effect(sfxinfo_t *sfx, int channel, int volume, int sep)
{
    if ((unsigned)channel >= AUDIO_CHANNELS || sfx->lumpnum < 0) return -1;
    stop_channel(channel);
    int size = W_LumpLength(sfx->lumpnum);
    if (size <= 8) return -1;
    const unsigned char *data = W_CacheLumpNum(sfx->lumpnum, PU_STATIC);
    pinned[channel] = sfx->lumpnum + 1;
    unsigned rate = data[2] | (data[3] << 8);
    unsigned length = data[4] | (data[5] << 8) | (data[6] << 16) | ((unsigned)data[7] << 24);
    /* DMX digital sound, 8-bit offset PCM. DOOM sample lumps include 16
     * guard samples at each end, excluded from playback by the DMX mixer. */
    if (data[0] != 3 || data[1] || length > (unsigned)size - 8 || length <= 32 ||
        audio_start_sample(channel, data + 24, length - 32, rate, volume, sep) < 0) {
        release_channel(channel);
        return -1;
    }
    return channel;
}

static boolean is_playing(int channel) { return audio_sample_active(channel); }
static snddevice_t devices[] = {SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS};
sound_module_t DG_sound_module = {
    devices, sizeof(devices)/sizeof(devices[0]), effects_init, shutdown_effects,
    sound_lump, update_effects, audio_sample_volume, start_effect, stop_channel, is_playing, NULL
};
