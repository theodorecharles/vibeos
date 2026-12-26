#include "platform.h"
#include "../audio.h"
#include "runtime.h"
#include "i_sound.h"
#include "mus2mid.h"

#define TML_STATIC
#define TML_NO_STDIO
#define TML_IMPLEMENTATION
#include "../../third_party/tinymidiloader/tml.h"

/* Read and merge tracks on the game thread. Only integer synthesis over
 * already-decoded events runs on the audio IRQ. No file I/O or allocation
 * there, and no use of the interrupted code's floating point registers. */
#define POLYPHONY 18
struct Note {
    unsigned phase, step, age;
    int key, channel, strength, timbre, release;
};
struct Synth {
    struct Note notes[POLYPHONY];
    unsigned char programs[16], levels[16];
    tml_message *song, *next;
    unsigned elapsed_frames, noise;
    int looping, music_level;
};
static struct Synth game = {.music_level = 80, .noise = 1};
static struct Synth player = {.music_level = 100, .noise = 1};
static tml_message *player_allocation;
static int paused, suspended;

/* Equal temperament with A4=440 Hz, phase advances one uint32 per cycle. */
static const unsigned pitch[128] = {
    731558, 775059, 821146, 869974, 921705, 976513, 1034579, 1096099,
    1161276, 1230329, 1303488, 1380998, 1463116, 1550118, 1642292, 1739948,
    1843411, 1953026, 2069159, 2192197, 2322552, 2460658, 2606977, 2761996,
    2926232, 3100235, 3284585, 3479896, 3686822, 3906052, 4138318, 4384395,
    4645104, 4921317, 5213953, 5523991, 5852465, 6200470, 6569170, 6959793,
    7373644, 7812103, 8276635, 8768789, 9290209, 9842633, 10427907, 11047982,
    11704930, 12400941, 13138339, 13919586, 14747287, 15624207, 16553270, 17537579,
    18580418, 19685267, 20855814, 22095965, 23409859, 24801882, 26276679, 27839171,
    29494575, 31248413, 33106541, 35075158, 37160835, 39370534, 41711627, 44191930,
    46819719, 49603764, 52553357, 55678342, 58989149, 62496826, 66213081, 70150316,
    74321671, 78741067, 83423255, 88383859, 93639437, 99207528, 105106715, 111356685,
    117978298, 124993653, 132426162, 140300631, 148643341, 157482134, 166846509, 176767719,
    187278874, 198415056, 210213429, 222713370, 235956596, 249987305, 264852324, 280601263,
    297286682, 314964268, 333693018, 353535438, 374557749, 396830112, 420426858, 445426740,
    471913192, 499974611, 529704648, 561202526, 594573365, 629928537, 667386037, 707070876,
    749115498, 793660223, 840853716, 890853480, 943826385, 999949222, 1059409297, 1122405052,
};
static void start_score(struct Synth *s)
{
    memset(s->notes, 0, sizeof(s->notes));
    memset(s->programs, 0, sizeof(s->programs));
    memset(s->levels, 100, sizeof(s->levels));
    s->elapsed_frames = 0;
    s->next = s->song;
}

static void note_event(struct Synth *s, tml_message *m)
{
    unsigned ch = m->channel & 15;
    if (m->type == TML_PROGRAM_CHANGE) { s->programs[ch] = m->program; return; }
    if (m->type == TML_CONTROL_CHANGE) {
        if (m->control == TML_VOLUME_MSB) s->levels[ch] = m->control_value;
        if ((unsigned char)m->control == TML_ALL_NOTES_OFF || (unsigned char)m->control == TML_ALL_SOUND_OFF)
            for (unsigned n = 0; n < POLYPHONY; n++)
                if (s->notes[n].channel == (int)ch && !s->notes[n].release) s->notes[n].release = 240;
        return;
    }
    if (m->type != TML_NOTE_ON && m->type != TML_NOTE_OFF) return;
    if (m->type == TML_NOTE_OFF || !m->velocity) {
        for (unsigned n = 0; n < POLYPHONY; n++)
            if (s->notes[n].channel == (int)ch && s->notes[n].key == m->key && !s->notes[n].release)
                s->notes[n].release = 240;
        return;
    }
    struct Note *v = &s->notes[0];
    for (unsigned n = 0; n < POLYPHONY; n++) {
        if (!s->notes[n].step) { v = &s->notes[n]; break; }
        if (s->notes[n].age > v->age) v = &s->notes[n];
    }
    *v = (struct Note){0, pitch[(unsigned char)m->key & 127], 0, m->key,
        (int)ch, m->velocity, s->programs[ch] / 8, 0};
    if (ch == 9 && m->key < 38) v->step = pitch[38];
}

static int triangle(unsigned phase)
{
    int p = phase >> 23;
    return (p < 256 ? p : 511 - p) - 128;
}

static void synthesize(struct Synth *s, int *out, unsigned frames)
{
    /* Each callback covers 5.3 ms. Limit instantaneous MIDI density to
     * keep malformed or unusual scores from monopolizing the timer IRQ. */
    for (unsigned events = 0; s->next && s->next->time <= s->elapsed_frames / 48 && events < 96; events++) {
        note_event(s, s->next); s->next = s->next->next;
    }
    for (unsigned n = 0; n < POLYPHONY; n++) {
        struct Note *v = &s->notes[n];
        if (!v->step) continue;
        int gain = v->strength * s->music_level * s->levels[v->channel] / (127 * 127);
        for (unsigned i = 0; i < frames; i++) {
            int wave = triangle(v->phase);
            if (v->channel == 9) {
                unsigned duration = v->key < 38 ? 7600 : 4200;
                if (v->age >= duration) { v->step = 0; break; }
                if (v->key >= 38) {
                    s->noise = s->noise * 1664525u + 1013904223u;
                    wave = (int)(s->noise >> 24) - 128;
                }
                wave = wave * (int)(duration - v->age) / (int)duration;
            } else if (v->timbre < 5) {
                wave = (wave * 3 + triangle(v->phase * 2)) / 4;
            } else if (v->timbre < 9) {
                wave = (wave * 3 + triangle(v->phase * 3)) / 4;
            }
            if (v->age < 96) wave = wave * (int)v->age / 96;
            if (v->release) {
                wave = wave * v->release / 240;
                if (!--v->release) { v->step = 0; break; }
            }
            out[i] += wave * gain / 4;
            v->age++;
            v->phase += v->step;
        }
    }
    s->elapsed_frames += frames;
    if (!s->next) {
        if (s->looping) start_score(s);
        else s->song = NULL;
    }
}

static void render_music(int *out, unsigned frames)
{
    if (game.song && !paused && !suspended) synthesize(&game, out, frames);
    if (player.song) synthesize(&player, out, frames);
    if (!player.song && (!game.song || paused || suspended)) audio_music_renderer(NULL);
}

static void refresh_renderer(void)
{
    audio_music_renderer(player.song || (game.song && !paused && !suspended) ? render_music : NULL);
}

void doom_audio_suspend(int value)
{
    unsigned flags = audio_lock();
    suspended = value;
    if (value) audio_stop_effects();
    refresh_renderer();
    audio_unlock(flags);
}

static void stop_music(void)
{
    unsigned flags = audio_lock();
    game.song = game.next = NULL;
    refresh_renderer();
    audio_unlock(flags);
}

static void *load_score(void *data, int size)
{
    if (!audio_available() || !data || size < 14 || size > 1024*1024) return NULL;
    if (!memcmp(data, "MUS\x1a", 4)) {
        MEMFILE *in = mem_fopen_read(data, size), *out = mem_fopen_write();
        tml_message *score = NULL;
        if (!mus2mid(in, out)) {
            void *midi; size_t length;
            mem_get_buf(out, &midi, &length);
            score = tml_load_memory(midi, (int)length);
        }
        mem_fclose(out); mem_fclose(in);
        return score;
    }
    return tml_load_memory(data, size);
}

static void unload_score(void *handle)
{
    if (handle == game.song) stop_music();
    if (handle) tml_free(handle);
}

static void play_music(void *score, boolean loop)
{
    unsigned flags = audio_lock();
    game.song = score; game.looping = loop; paused = 0;
    start_score(&game);
    refresh_renderer();
    audio_unlock(flags);
}

static void pause_music(void) { paused = 1; refresh_renderer(); }
static void resume_music(void) { paused = 0; refresh_renderer(); }
static boolean music_playing(void) { return game.song != NULL; }
static boolean init_music(void) { return audio_available(); }
static void set_music_volume(int value) { game.music_level = value < 0 ? 0 : value > 127 ? 127 : value; }
static snddevice_t devices[] = {SNDDEVICE_SB, SNDDEVICE_GENMIDI};
music_module_t DG_music_module = {
    devices, 2, init_music, stop_music, set_music_volume, pause_music, resume_music,
    load_score, unload_score, play_music, stop_music, music_playing, NULL
};

void desktop_midi_stop(void)
{
    unsigned flags = audio_lock();
    player.song = player.next = NULL;
    refresh_renderer();
    audio_unlock(flags);
    if (player_allocation) { tml_free(player_allocation); player_allocation = NULL; }
}

int desktop_midi_active(void) { return player.song != NULL; }

int desktop_midi_play(const unsigned char *data, unsigned length)
{
    if (!audio_available() || length < 14 || length > 65536 || memcmp(data, "MThd", 4)) return 0;
    /* Initialize this port's reserved allocator even on disks without an IWAD. */
    (void)doom_has_wad();
    desktop_midi_stop();
    tml_message *score = tml_load_memory(data, (int)length);
    if (!score) return 0;
    unsigned flags = audio_lock();
    player_allocation = player.song = score;
    player.looping = 0;
    start_score(&player);
    refresh_renderer();
    audio_unlock(flags);
    return 1;
}
