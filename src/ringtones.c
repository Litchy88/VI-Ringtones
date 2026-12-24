// VI Ringtones 1.0.0 : ajoute « Sonnerie personnalisée » au menu Sonnerie et joue alors le MP3 du joueur.
// Écriture dans le mélangeur : d'après GTA-VI-Spotify-Radio 0.3.3 (MIT, c4k3ss). Listes du téléphone : VISE 0.9.1 (MIT).
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vise.h"
#include "atlas_link.h"

#define VIEW(s) (vise_str_view_t){s, sizeof(s) - 1}
#define GAME_STAMP 0x6AF783D4u // jeu 1.0.2.1
#define FRAMES 256
#define GAP 30 // blocs de 5,3 ms sans son au-delà desquels une sonnerie recommence
#define RELAUNCH 190 // une seconde : trou toléré quand le jeu relance la sonnerie à notre demande
#define MAX_FRAMES (48000u * 60) // shortcut: 60 s de MP3 au plus, à augmenter si un appel sonne plus longtemps
#define BED 0xc990c3a7 // nom haché de « Bed Channels », groupe de mixage de sortie du jeu
#define PAD 0x4a0cad48 // nom haché de « Pad », groupe mono que VODKA 0.9.2 crée pour le haut-parleur de la DualSense
#define ORDER_MAX 8440 // 45 s : un ordre « joue » jamais suivi d'un arrêt ne sonne pas sans fin
#define TAPE 940 // blocs retenus par sonnerie du jeu : 5 s, un aperçu en dure 4
#define HALF 94 // une demi-seconde, durée minimale à rejouer
#define PATIENCE 64 // 0,34 s : une sonnerie du jeu démarre d'habitude en 0,2 s
#define WHOLE 32767.0f // son plein en 16 bits
#define DIRECT 0.5f // niveau dans la sortie générale, à régler à l'oreille

// Relevé en jeu le 22/12/2026 (docs/essai-sonde-2026-12-22.log) ; noms déduits de l'ordre du menu.
// part : volume du MP3 sur chacun des deux lecteurs. Mesuré en jeu à part égale : 0,55 pour Carillons, Bips et Mystique, 0,95 pour Samba, 0,24 pour Pluie numérique.
// Rêve, Rétro, Éclat, Bourdonnement et Écho ne sont pas mesurés.
static const struct { uint32_t samples; float db[2]; float part; const char *name; } RINGS[] = {
    {432000, {-2.00f, -0.95f}, 0.5f, "Carillons"},      {1885090, {10.66f, -2.00f}, 0.5f, "Reve"},
    {768000, {9.30f, -1.67f}, 0.5f, "Bips"},            {1728000, {-2.00f, -0.86f}, 0.5f, "Retro"},
    {637350, {0.54f, 17.93f}, 0.5f, "Eclat"},           {1472040, {-2.00f, 8.82f}, 0.5f, "Bourdonnement"},
    {1536000, {6.39f, 6.39f}, 0.5f, "Echo"},            {1152000, {2.50f, 2.50f}, 0.3f, "Soirees samba"},
    {384000, {2.18f, 6.42f}, 1.15f, "Pluie numerique"},  {720992, {8.73f, 8.10f}, 0.5f, "Mystique"},
};
#define NRINGS (int)(sizeof RINGS / sizeof *RINGS)

typedef uint64_t (*generate_fn)(uint8_t *wp);
typedef void (*native_fn)(void *cell, void *extra);
typedef uint8_t (*peek_fn)(void *queue, uint32_t channel, uint32_t *record);
typedef struct { uint64_t *args, *result; int32_t flags; } native_cell;

static const vise_host_api_v1 *api;
static uint8_t *image;
static generate_fn generate;
static const char *const NAMES[2] = {"Jason", "Lucia"};
static int16_t *volatile pcm[2]; // 16 bits : deux fois moins de mémoire ; jamais libérés : le fil audio peut encore les lire
static uint32_t frames[2];
static int16_t *volatile note_pcm; // son des messages ; comme pcm, jamais libéré
static uint32_t note_frames;
static volatile float note_volume; // comme volume : lu par le fil audio, sans attente
static volatile LONG notes;
static volatile float volume;
static volatile LONG turned; // heure du dernier volume changé par Atlas Menu, 0 = rien à enregistrer
static volatile LONG chosen[2], who, spotted, stopping; // choix de chaque personnage, personnage joué
static volatile LONG known[NRINGS], relaunched, heard, owner, started[NRINGS], tune[NRINGS], last[NRINGS];
static volatile LONG order, order_tick, orders, ringing, rang, bed_tick, bed_channels, starts, order_ring, alive[NRINGS], taken, broken, rescues; // ordre du jeu en cours (numéro du son + 1), sortie générale
static HANDLE worker, keyboard;
static wchar_t folder[1100], config[1200];

// --- Son : fil audio du jeu, ni attente ni allocation.
static uint32_t r32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t r16(const void *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint8_t *rptr(const void *p) { uint8_t *v; memcpy(&v, p, 8); return v; }

static int which(const uint8_t *wp, float db, uint32_t tick) {
    if (r16(wp + 0x34) != 0xffff || r16(wp + 0x78) != 2) return -1;
    uint32_t n = r32(wp + 0xd8);
    for (int i = 0; i < NRINGS; i++)
        if (RINGS[i].samples == n && (fabsf(RINGS[i].db[0] - db) < 0.02f || fabsf(RINGS[i].db[1] - db) < 0.02f)) {
            InterlockedExchange(&known[i], (LONG)tick);
            return i;
        }
    // La sonde n'a vu qu'un lecteur de Soirées samba : l'autre se reconnaît à sa durée, pendant que le premier sonne.
    for (int i = 0; i < NRINGS; i++)
        if (RINGS[i].samples == n && tick - (uint32_t)known[i] <= GAP) return i;
    return -1;
}

// Sonneries du jeu retenues en mémoire, jamais sur disque, pour les rejouer quand le jeu reste muet. Deux lecteurs par sonnerie, une piste chacun.
typedef struct { const uint8_t *volatile wp; float *volatile pcm; float db, sum, loud; uint32_t from, seen; LONG serial; int ordered, valid; volatile LONG have; } lane;
static lane tapes[NRINGS][2];
static void record(const uint8_t *wp, int id, float db, uint32_t tick, const uint8_t *buffers) {
    lane *t = NULL;
    for (int l = 0; l < 2 && !t; l++) if (tapes[id][l].wp == wp && tick - tapes[id][l].seen <= GAP) t = &tapes[id][l];
    for (int l = 0; l < 2 && !t; l++) {
        lane *f = &tapes[id][l];
        const uint8_t *old = f->wp;
        if (!f->pcm || (old && tick - f->seen <= GAP) || (f->have && fabsf(f->db - db) >= 0.02f)) continue;
        f->seen = tick;
        if (InterlockedCompareExchangePointer((void *volatile *)&f->wp, (void *)wp, (void *)old) != old) continue;
        t = f;
        t->db = db; t->from = tick; t->serial = orders; t->ordered = order != 0; t->valid = 1;
    }
    if (!t) return;
    t->seen = tick;
    uint32_t k = tick - t->from;
    LONG have = t->have;
    if (t->serial != orders || t->ordered != (order != 0) || k > (uint32_t)have) t->valid = 0; // arrêtée, relancée ou bloc manqué
    if (!t->valid || k < (uint32_t)have || k >= TAPE) return;
    float *dst = t->pcm + 2 * FRAMES * k, level = powf(10, -db / 20), sum = 0;
    for (int c = 0; c < 2; c++) {
        uint16_t slot = r16(wp + 8 + 2 * c);
        const float *src = (const float *)(buffers + slot * (size_t)0x400);
        for (uint32_t i = 0; i < FRAMES; i++) { float v = slot == 0xffff ? 0 : src[i] * level; dst[2 * i + c] = v; sum += v * v; }
    }
    t->sum = k % HALF ? t->sum + sum : sum;
    if (k % HALF == HALF - 1) t->loud = fmaxf(t->loud, t->sum / (2 * FRAMES * HALF)); // même mesure que pour les MP3
    InterlockedExchange(&t->have, (LONG)k + 1);
}
static LONG taped(int id) { return max(tapes[id][0].have, tapes[id][1].have); }

static void replace(uint8_t *wp) {
    if (!pcm[0] && !pcm[1]) return;
    float db;
    memcpy(&db, wp + 0xec, 4);
    uint8_t *g = rptr(image + 0xa923120), *a = rptr(image + 0xa924088);
    uint8_t *buffers = g ? rptr(g + 0x28) : NULL;
    if (!buffers || !a) return;
    // La position vient de l'horloge du jeu : les deux lecteurs d'une sonnerie restent synchrones sans verrou.
    uint32_t tick = r32(a + 0x1548);
    int id = which(wp, db, tick);
    if (id < 0) return;
    InterlockedExchange(&heard, (LONG)tick); // y compris une sonnerie d'origine, pour prendre sa place sans attendre
    InterlockedExchange(&alive[id], (LONG)tick);
    record(wp, id, db, tick, buffers);
    int me = (int)who;
    if (!chosen[me]) {
        if (order && taken == orders && order_ring == id) // le mod la rejoue déjà
            for (int c = 0; c < 2; c++) if (r16(wp + 8 + 2 * c) != 0xffff) memset(buffers + r16(wp + 8 + 2 * c) * (size_t)0x400, 0, 0x400);
        return;
    }
    InterlockedExchange(&ringing, (LONG)tick);
    InterlockedExchange(&rang, 1);
    if (tick - (uint32_t)last[id] > (tick - (uint32_t)relaunched <= RELAUNCH ? RELAUNCH : GAP)) {
        InterlockedExchange(&started[id], (LONG)tick);
        InterlockedExchange(&tune[id], pcm[me] ? me : !me); // un seul fichier lisible sert aux deux
        InterlockedExchange(&owner, id);
    } else if (owner != id && tick - (uint32_t)last[owner] > GAP) InterlockedExchange(&owner, id);
    InterlockedExchange(&last[id], (LONG)tick);
    int mine = owner == id && !(bed_channels && tick - (uint32_t)bed_tick <= GAP); // sinon mix() le joue déjà
    const int16_t *src = pcm[tune[id]];
    uint32_t length = frames[tune[id]];
    float gain = volume * RINGS[id].part * powf(10, db / 20) / WHOLE; // le jeu réappliquera -db
    uint32_t at = (uint32_t)((uint64_t)(tick - (uint32_t)started[id]) * FRAMES % length);
    for (int c = 0; c < 2; c++) {
        uint16_t slot = r16(wp + 8 + 2 * c);
        if (slot == 0xffff) continue;
        float *dst = (float *)(buffers + slot * (size_t)0x400);
        for (uint32_t k = 0, i = at; k < FRAMES; k++, i = i + 1 == length ? 0 : i + 1) dst[k] = mine ? src[2 * i + c] * gain : 0;
    }
}

// Le MP3 s'ajoute à la sortie générale du jeu, juste avant ses derniers effets : il ne dépend plus du lecteur de sonnerie, que le jeu ne crée pas toujours.
typedef uint64_t (*group_fn)(uint8_t *g);
static group_fn process_group;
// Sonnerie du jeu à rejouer dans ce bloc, ou -1.
static int missing(uint32_t tick) {
    uint32_t since = tick - (uint32_t)order_tick;
    int id = (int)order_ring;
    if (!order || since >= ORDER_MAX) return -1;
    if (taken == orders) return id;
    LONG have = taped(id);
    if (have < HALF || since < (broken && have >= 7 * HALF ? 0 : PATIENCE) || tick - (uint32_t)alive[id] <= 2) return -1;
    InterlockedExchange(&taken, orders);
    InterlockedExchange(&broken, 1);
    InterlockedIncrement(&rescues);
    return id;
}
static void mix_note(float *const dst[2]) {
    static LONG played;
    static uint32_t at = ~0u;
    if (played != notes) { played = notes; at = 0; }
    for (uint32_t k = 0; k < FRAMES && at < note_frames; k++, at++)
        for (int c = 0; c < 2; c++) dst[c][k] += note_pcm[2 * at + c] * (note_volume * DIRECT / WHOLE);
}
static void mix(uint8_t *g) {
    static uint32_t begun;
    static LONG served;
    static float level;
    static int song; // 0 et 1 : MP3 ; ensuite, sonneries du jeu
    const uint8_t *a = rptr(image + 0xa924088);
    if (!a || r32(g + 0x810) != BED) return;
    float *dst[2] = {(float *)rptr(g + 0x670), (float *)rptr(g + 0x678)};
    LONG channels = (LONG)r32(g + 0x7d0);
    if (channels < 2 || !dst[0] || !dst[1]) return;
    uint32_t tick = r32(a + 0x1548);
    InterlockedExchange(&bed_tick, (LONG)tick);
    InterlockedExchange(&bed_channels, channels);
    if (notes) mix_note(dst); // même sans MP3 de sonnerie
    if (!pcm[0] && !pcm[1]) return;
    int me = (int)who, ring = chosen[me] ? -1 : missing(tick), want = ring >= 0 ? 2 + ring : pcm[me] ? me : !me; // un seul fichier lisible sert aux deux
    int on = ring >= 0 || (chosen[me] && ((order && tick - (uint32_t)order_tick < ORDER_MAX) || (rang && tick - (uint32_t)ringing <= GAP)));
    if (!on && level == 0) return;
    if (on && (level == 0 || song != want || (served != orders && tick - begun > GAP))) {
        begun = tick;
        song = want;
        if (ring < 0) InterlockedIncrement(&starts);
    }
    served = orders;
    if (song >= 2) {
        const lane *t = tapes[song - 2];
        uint32_t k = tick - begun;
        if (taped(song - 2) == TAPE) k %= TAPE; // assez long pour boucler ; sinon une seule fois
        float to = on ? DIRECT * fminf(0.1f / sqrtf(t[0].loud + t[1].loud + 1e-9f), 8) : 0, ramp = (to - level) / FRAMES;
        for (int l = 0; l < 2; l++) {
            if (k >= (uint32_t)t[l].have) continue;
            const float *src = t[l].pcm + 2 * FRAMES * k;
            for (uint32_t i = 0; i < FRAMES; i++) for (int c = 0; c < 2; c++) dst[c][i] += src[2 * i + c] * (level + ramp * (float)(i + 1));
        }
        level = to;
        return;
    }
    const int16_t *src = pcm[song];
    uint32_t length = frames[song], i = (uint32_t)((uint64_t)(tick - begun) * FRAMES % length);
    float step = ((on ? volume * DIRECT : 0) - level) / FRAMES; // un bloc de fondu, sinon la coupure claque
    for (uint32_t k = 0; k < FRAMES; k++, i = i + 1 == length ? 0 : i + 1) {
        level += step;
        dst[0][k] += src[2 * i] * (level / WHOLE);
        dst[1][k] += src[2 * i + 1] * (level / WHOLE);
    }
    level = on ? volume * DIRECT : 0;
}
// Le jeu envoie ses sonneries dans « Pad » avant la sortie générale : ce que le mod ajoute à celle-ci doit y aller aussi.
static volatile LONG pad_seen; // sans ce groupe, aucun travail en plus
static void mix_pad(uint8_t *g) {
    static float before[2][FRAMES], extra[FRAMES];
    static int ready;
    uint32_t name = r32(g + 0x810), channels = r32(g + 0x7d0);
    float *left = (float *)rptr(g + 0x670), *right = (float *)rptr(g + 0x678);
    if (name == PAD) {
        if (!pad_seen) pad_seen = 1;
        if (ready && channels && left) for (int k = 0; k < FRAMES; k++) left[k] += extra[k];
        ready = 0;
    } else if (name == BED && pad_seen && (int32_t)channels >= 2 && left && right) {
        memcpy(before[0], left, sizeof before[0]);
        memcpy(before[1], right, sizeof before[1]);
        mix(g);
        for (int k = 0; k < FRAMES; k++) extra[k] = left[k] - before[0][k] + right[k] - before[1][k]; // le jeu y joue aussi deux fois plus fort
        ready = 1;
    } else mix(g);
}
static uint64_t group_hook(uint8_t *g) {
    if (g) mix_pad(g);
    return process_group(g);
}

// Ordres des scripts du jeu : créer un son de banque, le jouer, l'arrêter. Pas « libérer » : le jeu libère en retard d'anciens sons qui portent déjà le numéro du nouveau. Mêmes sonneries que RINGS, dans l'ordre (docs/essai-blocage-2026-12-22.log).
static const uint32_t BANK_SOUND[NRINGS] = {0x5f82227d, 0x1aac98d3, 0x40cce513, 0xa8503420, 0x969790af, 0x55960ea5, 0x843aebee, 0xc53dedf7, 0xb3064988, 0x21752790};
static native_fn bank_make, bank_play, bank_stop;
static volatile LONG is_ring[100]; // rang + 1 de la sonnerie, -1 pour les messages, 0 pour un autre son ; le jeu n'a que 100 sons de banque
static uint32_t first_arg(const native_cell *c, int i) { return c->flags < 0 ? ~0u : (uint32_t)c->args[i]; }
#define NOTIFICATION 0x175d347a // joaat("notification"), banque du téléphone
static void make_hook(void *cell, void *extra) {
    uint32_t sound = first_arg(cell, 1); // la réponse peut recouvrir les arguments
    bank_make(cell, extra);
    uint32_t id = (uint32_t)((native_cell *)cell)->result[0];
    if (id >= 100) return;
    LONG ring = 0;
    for (int i = 0; i < NRINGS; i++) if (BANK_SOUND[i] == sound) ring = i + 1;
    if (sound == NOTIFICATION) ring = -1;
    InterlockedExchange(&is_ring[id], ring);
}
static void play_hook(void *cell, void *extra) {
    uint32_t id = first_arg(cell, 0);
    const uint8_t *a = rptr(image + 0xa924088);
    if (a && id < 100 && is_ring[id] < 0 && note_pcm && bed_channels && r32(a + 0x1548) - (uint32_t)bed_tick <= GAP) {
        InterlockedIncrement(&notes); // le son du jeu n'est pas lancé : ce gestionnaire ne rend rien au script
        return;
    }
    bank_play(cell, extra);
    if (!a || !bank_stop || id >= 100 || is_ring[id] <= 0) return; // sans l'ordre d'arrêt, le MP3 continuerait après l'appel
    InterlockedExchange(&order_tick, (LONG)r32(a + 0x1548));
    InterlockedExchange(&order_ring, is_ring[id] - 1);
    InterlockedIncrement(&orders);
    InterlockedExchange(&order, (LONG)id + 1); // en dernier : le fil audio lit le reste après
}
static void stop_hook(void *cell, void *extra) {
    uint32_t id = first_arg(cell, 0);
    if (id < 100) InterlockedCompareExchange(&order, 0, (LONG)id + 1);
    bank_stop(cell, extra);
}

static uint64_t generate_hook(uint8_t *wp) {
    uint64_t r = generate(wp);
    if ((r & 0xff) && wp) replace(wp);
    return r;
}

// --- Décodage par Windows (Media Foundation), en stéréo 48 kHz.
// Même niveau que les sonneries du jeu (mesuré sur une vidéo du 22/12/2026), y compris une introduction trop douce.
#define BLOCK 24000 // une demi-seconde
static void level(float *d, uint32_t n) {
    float gain[MAX_FRAMES / BLOCK + 1], safe[MAX_FRAMES / BLOCK + 1];
    int blocks = (int)((n + BLOCK - 1) / BLOCK);
    for (int b = 0; b < blocks; b++) {
        uint32_t from = (uint32_t)b * BLOCK * 2, to = from + BLOCK * 2 < n * 2 ? from + BLOCK * 2 : n * 2;
        double sum = 0;
        float top = 0;
        for (uint32_t i = from; i < to; i++) { sum += d[i] * d[i]; top = fmaxf(top, fabsf(d[i])); }
        float rms = (float)sqrt(sum / (to - from));
        gain[b] = fminf(rms > 0.0125f ? 0.1f / rms : 8, top > 0.01f ? 0.95f / top : 8); // amplifie 8 fois au plus, sans saturer
    }
    // Le plus petit gain des voisins : la transition progressive ne peut pas saturer non plus.
    for (int b = 0; b < blocks; b++) safe[b] = fminf(gain[b], fminf(gain[b ? b - 1 : b], gain[b + 1 < blocks ? b + 1 : b]));
    for (uint32_t i = 0; i < n; i++) {
        float at = (float)i / BLOCK - 0.5f, part = at - floorf(at);
        int a = (int)floorf(at), b = a + 1 < blocks ? a + 1 : blocks - 1;
        float g = safe[a < 0 ? 0 : a] * (1 - part) + safe[b] * part;
        d[2 * i] *= g;
        d[2 * i + 1] *= g;
    }
}

static HRESULT decode(const wchar_t *path, int16_t **out, uint32_t *count) {
    IMFSourceReader *reader = NULL;
    IMFMediaType *type = NULL;
    float *data = NULL;
    size_t used = 0;
    const size_t max = MAX_FRAMES * 2 * sizeof(float);
    DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    HRESULT hr = MFCreateSourceReaderFromURL(path, NULL, &reader);
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&type);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &MFAudioFormat_Float);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, 2);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 8);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 384000);
    if (SUCCEEDED(hr)) hr = IMFSourceReader_SetCurrentMediaType(reader, stream, NULL, type);
    if (SUCCEEDED(hr) && !(data = malloc(max))) hr = E_OUTOFMEMORY;
    while (SUCCEEDED(hr) && used < max && !stopping) {
        DWORD flags = 0, n = 0;
        IMFSample *sample = NULL;
        IMFMediaBuffer *buffer = NULL;
        BYTE *bytes;
        hr = IMFSourceReader_ReadSample(reader, stream, 0, NULL, &flags, NULL, &sample);
        if (SUCCEEDED(hr) && sample && SUCCEEDED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer))) {
            if (SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &bytes, NULL, &n))) {
                size_t take = n < max - used ? n : max - used;
                memcpy((uint8_t *)data + used, bytes, take);
                used += take;
                IMFMediaBuffer_Unlock(buffer);
            }
            IMFMediaBuffer_Release(buffer);
        }
        if (sample) IMFSample_Release(sample);
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    if (type) IMFMediaType_Release(type);
    if (reader) IMFSourceReader_Release(reader);
    if (SUCCEEDED(hr) && used < 4800 * 8) hr = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    if (FAILED(hr)) { free(data); return hr; }
    // Le silence du début retarderait chaque sonnerie.
    size_t skip = 0, n = used / 8;
    while (n - skip > 4800 && fabsf(data[2 * skip]) < 0.003f && fabsf(data[2 * skip + 1]) < 0.003f) skip++;
    memmove(data, data + 2 * skip, (n - skip) * 8);
    n -= skip;
    level(data, (uint32_t)n);
    int16_t *small = malloc(n * 2 * sizeof *small);
    if (small) for (size_t i = 0; i < 2 * n; i++) small[i] = (int16_t)lroundf(fmaxf(-1, fminf(1, data[i])) * WHOLE);
    free(data);
    if (!small) return E_OUTOFMEMORY;
    *out = small;
    *count = (uint32_t)n;
    return S_OK;
}

static void say(vise_log_level_t level, const char *text) { api->log(api->ctx, level, (vise_str_view_t){text, strlen(text)}); }

#define NOTE_MAX (5 * 48000)
static void load_mp3(void) {
    wchar_t path[1200];
    char text[160];
    int16_t *data = NULL;
    UINT v = GetPrivateProfileIntW(L"Audio", L"Volume", 55, config);
    volume = (v > 100 ? 100 : v) / 100.0f;
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED), mf = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    for (int p = 0; p < 2; p++) {
        _snwprintf(path, 1200, L"%ls\\VI_Ringtones\\Audio\\%hs.mp3", folder, NAMES[p]);
        HRESULT hr = FAILED(mf) ? mf : decode(path, &data, &frames[p]);
        if (SUCCEEDED(hr)) {
            InterlockedExchangePointer((void *volatile *)&pcm[p], data);
            snprintf(text, sizeof text, "[VI Ringtones] %s.mp3 charge : %.1f s, volume %u", NAMES[p], frames[p] / 48000.0, v > 100 ? 100 : v);
            say(VISE_LOG_INFO, text);
        } else {
            snprintf(text, sizeof text, "[VI Ringtones] %s.mp3 illisible (0x%08lx), remplace par l'autre fichier s'il existe", NAMES[p], (unsigned long)hr);
            say(VISE_LOG_WARN, text);
        }
    }
    if (GetPrivateProfileIntW(L"Audio", L"CustomNotifications", 1, config)) {
        UINT nv = GetPrivateProfileIntW(L"Audio", L"NotificationVolume", (INT)v, config);
        note_volume = (nv > 100 ? 100 : nv) / 100.0f;
        _snwprintf(path, 1200, L"%ls\\VI_Ringtones\\Audio\\Notification.mp3", folder);
        HRESULT hr = FAILED(mf) ? mf : decode(path, &data, &note_frames);
        if (SUCCEEDED(hr)) {
            if (note_frames > NOTE_MAX) { // un morceau entier : 5 s, avec une fin en fondu
                note_frames = NOTE_MAX;
                for (uint32_t i = 0; i < 24000; i++) for (int c = 0; c < 2; c++) data[2 * (NOTE_MAX - 1 - i) + c] = (int16_t)(data[2 * (NOTE_MAX - 1 - i) + c] * (int)i / 24000);
            }
            InterlockedExchangePointer((void *volatile *)&note_pcm, data);
            snprintf(text, sizeof text, "[VI Ringtones] Notification.mp3 charge : %.1f s, volume %u", note_frames / 48000.0, nv > 100 ? 100 : nv);
            say(VISE_LOG_INFO, text);
        } else {
            snprintf(text, sizeof text, "[VI Ringtones] Notification.mp3 illisible (0x%08lx), les messages gardent le son du jeu", (unsigned long)hr);
            say(VISE_LOG_WARN, text);
        }
    }
    if (SUCCEEDED(mf)) MFShutdown();
    if (SUCCEEDED(co)) CoUninitialize();
}

// --- Menu du téléphone.
// Lecture qui échoue proprement si l'objet n'existe pas.
static int peek(uint64_t at, void *out, size_t n) {
    SIZE_T got = 0;
    return at > 0x10000 && at < 0x7fff00000000ull && !(at & 7) &&
        ReadProcessMemory(GetCurrentProcess(), (const void *)(uintptr_t)at, out, n, &got) && got == n;
}

// --- 12e ligne : seulement sur le fil de script du jeu, quand il lit les événements du téléphone.
// VISE ajoute ses contacts au même moment (append_phone_contact) : le moteur de script peut alors créer des objets.
#define SELECT 0xB841988Cu
#define FOCUS 0x984750E7u
#define PHONE 0xC44A10D7u
#define RINGTONE_SCREEN 0x9493EF99u
#define ROW_TYPE 0xDBAE6B0Fu
#define NATIVE 11     // Mode silencieux + 10 sonneries
#define DEFAULT_RING 2 // Rêve, sonnerie par défaut du jeu
#define MARKS 0x20    // 8 octets d'état de la ligne, dont la coche

typedef struct { uint64_t list, store, wrap[NATIVE + 1], row[NATIVE + 1]; uint32_t count, room; } ring_menu;
static native_fn appended;
static int on_screen, added, tries, mark = -1, carrier = DEFAULT_RING;
static uint64_t field; // champ de la liste affichée, 0 si l'écran n'est pas prêt
static uint32_t text;  // identifiant du texte dans VISE
static DWORD script;   // fil qui remplit la liste
static int focus = -1, held[8]; // recherche de la coche
static uint64_t moved; // dernier déplacement
static int lent = -1; // sonnerie d'origine cochée par nous
static unsigned moving;

static void put32(uint64_t at, uint32_t v) { memcpy((void *)(uintptr_t)at, &v, 4); }
static void put64(uint64_t at, uint64_t v) { memcpy((void *)(uintptr_t)at, &v, 8); }

static int old_space(uint64_t at) { uint64_t old = (uint64_t)(uintptr_t)rptr(image + 0xabce1e8); return old && at >= old && at - old < 0x1000000; }

// Écrit une référence et la signale au ramasse-miettes du script, comme store_phone_reference de VISE.
static void put_ref(uint64_t at, uint64_t v) {
    uint64_t young = (uint64_t)(uintptr_t)rptr(image + 0xabce178), old = (uint64_t)(uintptr_t)rptr(image + 0xabce1e8);
    put64(at, v);
    if (v >= young && v - young < 0x200000 && old_space(at)) rptr(image + 0xabce1f8)[(at - old) >> 9] = 1;
}

// Vrai seulement si la liste a exactement la forme relevée en jeu.
static int read_menu(ring_menu *m) {
    uint64_t head[3], item[3], id;
    uint32_t shape[4];
    if (!old_space(field) || !peek(field, &m->list, 8) || !peek(m->list, head, sizeof head) || !peek(head[1], shape, sizeof shape)) return 0;
    m->store = head[1]; m->count = (uint32_t)head[2]; m->room = shape[3];
    if (m->count < NATIVE || m->count > NATIVE + 1 || m->room < m->count) return 0;
    for (uint32_t i = 0; i < m->count; i++) {
        if (!peek(m->store + 0x28 + 8 * i, &m->wrap[i], 8) || !peek(m->wrap[i], item, sizeof item)) return 0;
        m->row[i] = item[1];
        if ((uint32_t)item[2] != ROW_TYPE || !peek(m->row[i] + 8, &id, 8) || id != ((uint64_t)ROW_TYPE << 32 | i)) return 0;
    }
    return 1;
}

static void call_native(uint32_t rva, uint64_t *args, uint64_t *result) {
    native_cell c = {args, result, 0};
    ((native_fn)(void *)(image + rva))(&c, NULL);
}

static uint64_t new_object(uint64_t klass) {
    void *o = NULL;
    ((void (*)(void **, void *))(void *)(image + 0x7cd470))(&o, (void *)(uintptr_t)klass);
    return (uint64_t)(uintptr_t)o;
}

static void store_item(uint64_t store, uint64_t v) {
    ((void (*)(void *, uint32_t, void *))(void *)(image + 0x3dfdbb0))((void *)(uintptr_t)store, NATIVE, (void *)(uintptr_t)v);
}

// Début de vise_gameui_api_v1 de VISE 0.9.1, jusqu'à text_key.
typedef struct { uint32_t size, version, available, reserved; void *ctx, *skipped[55]; vise_status_t (VISE_CALL *text_key)(void *, const char *, uint32_t *); } text_api;
_Static_assert(offsetof(text_api, text_key) == 464, "text_key");

static int get_text(void) {
    if (text) return 1;
    HMODULE core = GetModuleHandleW(L"vise_core.dll");
    int (VISE_CALL *get)(void *, uint32_t) = core ? (int (VISE_CALL *)(void *, uint32_t))(void *)GetProcAddress(core, "vise_core_get_gameui_api") : NULL;
    text_api ui = {0};
    return get && get(&ui, sizeof ui) && ui.size == sizeof ui && ui.text_key &&
        ui.text_key(ui.ctx, "Sonnerie personnalis\xc3\xa9" "e", &text) == VISE_OK && text;
}

// Chaque création d'objet peut déplacer les autres : tout relire ensuite. La ligne ne devient visible qu'à la fin.
static const char *add_row(void) {
    ring_menu m;
    uint64_t wclass, rclass, tclass, tptr, made = 0;
    uint32_t flags[2];
    if (!read_menu(&m) || m.count != NATIVE || m.room <= NATIVE) return "liste inattendue";
    uint64_t store = m.store;
    if (!peek(m.wrap[1], &wclass, 8) || !peek(m.row[1], &rclass, 8) || !peek(m.row[1] + 0x18, &tptr, 8) || !peek(tptr, &tclass, 8) ||
        !peek(wclass + 0x68, flags, 8) || (flags[1] & 0x405c)) return "ligne inattendue";
    if (!peek(rclass + 0x68, flags, 8) || (flags[1] & 0x405c)) return "ligne inattendue";
    uint64_t wrap = new_object(wclass);
    if (!wrap || !read_menu(&m) || m.count != NATIVE || m.store != store) return "enveloppe refusee";
    store_item(store, wrap);
    put32(store + 8, NATIVE + 1); // le ramasse-miettes voit l'enveloppe, le menu pas encore
    const char *why = NULL;
    uint64_t row = new_object(rclass), state, other;
    if (!row || !read_menu(&m) || m.count != NATIVE || m.store != store || !peek(store + 0x28 + 8 * NATIVE, &wrap, 8) || !peek(m.row[1] + MARKS, &state, 8) || !peek(m.row[2] + MARKS, &other, 8)) why = "ligne refusee";
    else {
        put64(row + 8, (uint64_t)ROW_TYPE << 32 | NATIVE);
        put64(row + 0x18, 0);
        put64(row + MARKS, state & other); // sans la coche ni le survol, propres à une seule ligne
        put32(wrap + 0x10, ROW_TYPE);
        put_ref(wrap + 8, row);
        uint64_t args[3] = {0, text, 0};
        call_native(0x37589b0, args, &made);
        if (!read_menu(&m) || m.count != NATIVE || m.store != store || !peek(store + 0x28 + 8 * NATIVE, &wrap, 8) || !peek(wrap + 8, &row, 8)) why = "liste deplacee";
        else if (!peek(made, &tptr, 8) || tptr != tclass) why = "type de texte different";
    }
    if (why) {
        if (read_menu(&m) && m.count == NATIVE && m.store == store) { store_item(store, 0); put32(store + 8, NATIVE); }
        return why;
    }
    put_ref(row + 0x18, made);
    uint32_t changes;
    memcpy(&changes, (void *)(uintptr_t)(m.list + 0x14), 4);
    put32(m.list + 0x10, NATIVE + 1);
    put32(m.list + 0x14, changes + 1);
    uint64_t arg = field, none;
    native_cell c = {&arg, &none, 0};
    appended(&c, NULL);
    return NULL;
}

static void set_mark(uint64_t row, uint8_t v) {
    uint64_t arg = row + MARKS + mark, none;
    *(uint8_t *)(uintptr_t)arg = v;
    call_native(0x44cc9a0, &arg, &none); // prévient l'écran
}

// La coche est l'octet vrai pour une seule sonnerie, et qui n'est pas celle survolée : un autre octet suit la
// ligne survolée. Tant qu'elle n'est pas prouvée, on n'écrit rien. Le jeu survole la ligne 0 dès l'ouverture.
static void find_mark(uint8_t state[][8]) {
    for (int b = 0; b < 8 && mark < 0; b++) {
        int at = -1, n = 0, odd = 0;
        for (int i = 0; i < NATIVE; i++) { if (state[i][b] == 1) { n++; at = i; } odd |= state[i][b] > 1; }
        if (n != 1 || odd) { held[b] = -1; continue; }
        if (held[b] >= 0 && held[b] != at) moving |= 1u << b;
        held[b] = at;
        if (!(moving >> b & 1) && focus >= 0 && focus != at) {
            mark = b;
            char line[64];
            snprintf(line, sizeof line, "[VI Ringtones] coche du menu reperee (octet %d)", b);
            say(VISE_LOG_INFO, line);
        }
    }
}

static void sync_marks(void) {
    ring_menu m;
    uint8_t state[NATIVE + 1][8];
    if (!read_menu(&m) || m.count != NATIVE + 1) { added = 0; field = 0; return; }
    for (int i = 0; i <= NATIVE; i++) if (!peek(m.row[i] + MARKS, state[i], 8)) return;
    if (mark < 0 && GetTickCount64() - moved >= 150) find_mark(state); // une durée, pas un nombre : le menu est parfois lu peu souvent
    if (mark < 0) return;
    int on = -1, mine = chosen[who] != 0;
    for (int i = 0; i < NATIVE; i++) if (state[i][mark] && (on < 0 || on == lent)) on = i; // celle du jeu passe avant la nôtre
    if (on >= 0) carrier = on;
    for (int i = 0; i < NATIVE; i++) if (state[i][mark] && (mine || i != on)) set_mark(m.row[i], 0);
    if (!mine && on < 0) { lent = carrier; set_mark(m.row[carrier], 1); }
    if (state[NATIVE][mark] != mine) set_mark(m.row[NATIVE], (uint8_t)mine);
}

// Sans attendre la prochaine lecture vide : en appuyant vite, deux lignes restaient cochées jusqu'à 0,5 s.
static void clear_ours(void) {
    ring_menu m;
    uint8_t v;
    if (mark < 0 || GetCurrentThreadId() != script || !read_menu(&m) || m.count != NATIVE + 1) return;
    if (peek(m.row[NATIVE] + MARKS + (uint64_t)mark, &v, 1) && v) set_mark(m.row[NATIVE], 0);
}

static void forget_marks(void) { for (int b = 0; b < 8; b++) held[b] = -1; }

static int sounding(void) {
    const uint8_t *a = rptr(image + 0xa924088);
    return (pcm[0] || pcm[1]) && a && r32(a + 0x1548) - (uint32_t)heard <= GAP;
}

static uint32_t handled[3]; // dernier événement lu : le script le relit avant de le retirer
static void idle(void) {
    memset(handled, 0, sizeof handled);
    if (!field || GetCurrentThreadId() != script) return;
    if (added) { sync_marks(); return; }
    if (!get_text() && ++tries < 200) return;
    const char *why = text ? add_row() : "texte VISE indisponible";
    char line[128];
    snprintf(line, sizeof line, "[VI Ringtones] ligne « Sonnerie personnalisee » %s%s", why ? "non ajoutee : " : "ajoutee", why ? why : "");
    say(why ? VISE_LOG_WARN : VISE_LOG_INFO, line);
    if (why) field = 0; else added = 1;
}

// Sonnerie d'origine que le MP3 remplace : celle qui est cochée. Le mode silencieux ne jouerait rien à remplacer.
static int support(void) { return carrier > 0 ? carrier : DEFAULT_RING; }

// Le script ne connaît que 11 lignes : il ne doit jamais recevoir la position de la nôtre.
// Il choisit la dernière ligne survolée, pas celle du choix (constaté en jeu) : corriger les deux.
static void phone_event(uint32_t *e) {
    int fresh = memcmp(handled, e, sizeof handled) != 0;
    memcpy(handled, e, sizeof handled);
    // Le script a traité le précédent : remettre la coche sans attendre une pause dans les touches.
    if (fresh && on_screen && added && field && GetCurrentThreadId() == script) sync_marks();
    if (e[0] == SELECT && e[2] == RINGTONE_SCREEN) { on_screen = 1; tries = 0; } // peut être relu après le remplissage
    // Sur l'écran Sonnerie, parcourir donne position = numéro et choisir donne 0 : le reste vient d'un autre écran.
    else if ((e[0] != SELECT || e[2]) && (e[0] != FOCUS || e[1] != e[2])) { on_screen = 0; added = 0; field = 0; }
    else if (on_screen && e[0] == FOCUS) { // parfois avant l'ajout de notre ligne
        if (added && e[1] == NATIVE) e[1] = e[2] = (uint32_t)support();
        focus = (int)e[1]; // la ligne que le script croit survolée
        if (fresh) moved = GetTickCount64();
    } else if (on_screen && added && e[0] == SELECT) {
        forget_marks(); // la coche a le droit de bouger ici
        if (e[1] == NATIVE) {
            carrier = support();
            // Le MP3 prend tout de suite la place d'un aperçu en cours et continue pendant la relance.
            if (sounding()) InterlockedExchange(&relaunched, heard);
            if (!chosen[who]) for (int i = 0; i < NRINGS; i++) InterlockedExchange(&last[i], heard - 2 * RELAUNCH); // nouveau choix : depuis le début
            InterlockedExchange(&chosen[who], 1);
            e[1] = (uint32_t)carrier; // le jeu garde une vraie sonnerie, que le MP3 remplace, et relance ses 4,2 s d'aperçu
        } else if (e[1] < NATIVE) { carrier = (int)e[1]; InterlockedExchange(&chosen[who], 0); clear_ours(); }
    }
}

static void list_filled(uint64_t at) {
    uint64_t list, head[3];
    if (!on_screen) return;
    script = GetCurrentThreadId();
    added = 0;
    focus = lent = -1;
    moved = GetTickCount64();
    forget_marks();
    field = peek(at, &list, 8) && peek(list, head, sizeof head) && (uint32_t)head[2] == NATIVE ? at : 0;
}

static void appended_hook(void *cell, void *extra) {
    const native_cell *c = cell;
    uint64_t at = c->flags >= 0 ? c->args[0] : 0; // la réponse peut recouvrir les arguments
    appended(cell, extra);
    if (at) list_filled(at);
}

static peek_fn read_event;
static uint8_t read_event_hook(void *queue, uint32_t channel, uint32_t *record) {
    uint8_t r = read_event(queue, channel, record);
    if (channel == PHONE) { if (!r) idle(); else if (record) phone_event(record); }
    return r;
}

// --- Touches et journal.
// VISE ne transmet pas les touches aux plugins quand la génération d'images est active : lecture directe.
static int pressed(int vk, int *held) {
    DWORD pid = 0;
    SHORT s = GetAsyncKeyState(vk);
    int down = (s & 0x8000) != 0, hit = (s & 0x8001) && !*held;
    *held = down;
    if (!hit) return 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

static DWORD WINAPI watch_keys(void *unused) {
    (void)unused;
    int held9 = 0;
    while (!stopping) {
        if (pressed(VK_NUMPAD9, &held9)) {
            LONG me = who, on = !chosen[me];
            InterlockedExchange(&chosen[me], on);
            Beep(on ? 1500 : 400, 150);
        }
        Sleep(15);
    }
    return 0;
}

static const wchar_t *const CHOICE[2] = {L"PersonnaliseeJason", L"PersonnaliseeLucia"};

// Fil de script de VISE, le seul où les fonctions du jeu s'appellent. Pendant un chargement, garde le dernier connu.
static void VISE_CALL find_person(void *unused, double dt) {
    (void)unused;
    static double wait;
    if ((wait -= dt) > 0) return;
    wait = 0.25;
    vise_native_ctx_v1 c = {.size = sizeof c, .arg_count = 1}; // PLAYER::_GET_PLAYER_CHARACTER_HASH, joueur 0
    if (api->invoke_native(api->ctx, 0x6BB683FC651CCE47ULL, &c) != VISE_OK) return;
    uint32_t person = (uint32_t)c.returns[0];
    if (person == 0x072B3FF4u) InterlockedExchange(&who, 0);
    else if (person == 0xD058819Fu) InterlockedExchange(&who, 1);
    else return;
    InterlockedExchange(&spotted, 1);
}

// Atlas Menu : les deux volumes. Sans son chargé, rien à régler : le jeu joue le sien.
static int link_row(int i, int language, wchar_t label[48], wchar_t value[32]) {
    static const wchar_t *const LABEL[2][2] = {{L"Volume de la sonnerie", L"Ringtone volume"}, {L"Volume des messages", L"Message volume"}};
    label[0] = value[0] = 0;
    if (i < 0 || i > 1) return 0;
    wcscpy(label, LABEL[i][!!language]);
    if (i ? !!note_pcm : pcm[0] || pcm[1]) _snwprintf(value, 32, L"%d %%", (int)lroundf((i ? note_volume : volume) * 100));
    else wcscpy(value, language ? L"game sound" : L"son du jeu");
    return 0;
}
static int link_turn(int i, int way, int repeat) {
    (void)repeat;
    if (i < 0 || i > 1 || !way || !(i ? !!note_pcm : pcm[0] || pcm[1])) return 0;
    volatile float *v = i ? &note_volume : &volume;
    int percent = (int)lroundf(*v * 100) + (way < 0 ? -5 : 5);
    *v = (percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100.0f;
    InterlockedExchange(&turned, (LONG)(GetTickCount() | 1));
    return 0;
}
static int link_busy(void) { return 0; }
__declspec(dllexport) const atlas_link *atlas_link_v1(void) {
    static const atlas_link link = {sizeof link, {L"Sonneries", L"Ringtones"}, 2, link_row, link_turn, link_busy};
    return worker ? &link : NULL;
}
static void save_volumes(void) {
    wchar_t text[16];
    InterlockedExchange(&turned, 0);
    _snwprintf(text, 16, L"%d", (int)lroundf(volume * 100));
    BOOL ok = WritePrivateProfileStringW(L"Audio", L"Volume", text, config);
    if (note_pcm) { // sans cette clé, les messages suivraient le volume de la sonnerie au prochain lancement
        _snwprintf(text, 16, L"%d", (int)lroundf(note_volume * 100));
        ok = WritePrivateProfileStringW(L"Audio", L"NotificationVolume", text, config) && ok;
    }
    say(ok ? VISE_LOG_INFO : VISE_LOG_WARN, ok ? "[VI Ringtones] volumes enregistres" : "[VI Ringtones] volumes non enregistres dans config.ini");
}

static DWORD WINAPI run(void *unused) {
    (void)unused;
    LONG saved[2] = {chosen[0], chosen[1]}, played = -1, seen_notes = 0, shown = 0, begun = 0, saved_rings = 0;
    char text[160];
    load_mp3();
    for (int i = 0; i < 2 * NRINGS; i++) tapes[i / 2][i % 2].pcm = calloc(TAPE * FRAMES * 2, sizeof(float)); // 38 Mo en tout, jamais libérés
    while (!stopping) {
        for (; seen_notes != notes; seen_notes++) say(VISE_LOG_INFO, "[VI Ringtones] notification du jeu remplacee");
        if (pad_seen == 1) { // 2 : déjà dit
            pad_seen = 2;
            say(VISE_LOG_INFO, "[VI Ringtones] haut-parleur de la manette : canal trouve");
        }
        if (rescues != saved_rings) {
            saved_rings = rescues;
            int id = (int)order_ring;
            snprintf(text, sizeof text, "[VI Ringtones] %.2f %s muette dans le jeu, rejouee par le mod (%.1f s retenues)", GetTickCount64() / 1000.0, RINGS[id].name, (double)taped(id) * FRAMES / 48000);
            say(VISE_LOG_INFO, text);
        }
        if (bed_channels != shown) {
            shown = bed_channels;
            snprintf(text, sizeof text, "[VI Ringtones] sortie generale du jeu : %ld canaux", shown);
            say(VISE_LOG_INFO, text);
        }
        if (starts != begun) {
            begun = starts;
            snprintf(text, sizeof text, "[VI Ringtones] %.2f MP3 melange au son du jeu (%s)", GetTickCount64() / 1000.0, order ? "ordre du menu" : "lecteur du jeu");
            say(VISE_LOG_INFO, text);
        }
        if (spotted && who != played) {
            played = who;
            snprintf(text, sizeof text, "[VI Ringtones] personnage : %s", NAMES[played]);
            say(VISE_LOG_INFO, text);
        }
        for (int p = 0; p < 2; p++) {
            LONG on = chosen[p];
            if (on == saved[p]) continue;
            saved[p] = on;
            snprintf(text, sizeof text, "[VI Ringtones] sonnerie personnalisee %s (%s)", on ? "activee" : "desactivee", NAMES[p]);
            say(VISE_LOG_INFO, text);
            if (!WritePrivateProfileStringW(L"Audio", CHOICE[p], on ? L"1" : L"0", config))
                say(VISE_LOG_WARN, "[VI Ringtones] choix non enregistre dans config.ini");
        }
        if (turned && (int)(GetTickCount() - (DWORD)turned) > 1000) save_volumes(); // pas une écriture par appui
        Sleep(20);
    }
    if (turned) save_volumes();
    return 0;
}

static void stop_threads(void) {
    InterlockedExchange(&stopping, 1);
    if (keyboard) { WaitForSingleObject(keyboard, INFINITE); CloseHandle(keyboard); keyboard = NULL; }
    if (worker) { WaitForSingleObject(worker, INFINITE); CloseHandle(worker); worker = NULL; }
}

static vise_status_t hook(uint32_t rva, void *detour, void *original, const uint8_t *bytes, uint32_t n, vise_handle_t *handle) {
    vise_hook_desc_v1 d = {sizeof d, 0, rva, detour, original, bytes, n, 0};
    return api->register_hook(api->ctx, &d, handle);
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1 *h, vise_plugin_info_v1 *info) {
    static const uint8_t AUDIO[] = {0x55,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xec,0x78,0x01,0x00,0x00};
    static const uint8_t NOTIFY[] = {0x56,0x57,0x48,0x83,0xec,0x28,0x83,0x79,0x10,0x00,0x48,0x89,0xce,0x78};
    static const uint8_t WIDE[] = {0x56,0x48,0x83,0xec,0x30,0x83,0x79,0x10,0x00,0x48,0x89,0xce};
    static const uint8_t GROUP[] = {0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x53,0x48,0x81,0xec,0x98,0x01,0x00,0x00};
    static const uint8_t EVENT[] = {0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xec,0x28,0x48,0x8d,0x71,0x08,0x49,0x89,0xce};
    if (!h || !info || h->abi_major != VISE_ABI_MAJOR || h->size < sizeof *h || !h->register_hook || !h->target_image)
        return VISE_ERR_ABI_MISMATCH;
    *info = (vise_plugin_info_v1){sizeof *info, VISE_ABI_MAJOR, VISE_ABI_MINOR, VIEW("VI Ringtones"), VIEW("1.1.2"), VIEW("Litchy")};
    api = h;
    vise_target_image_info_v1 game = {.size = sizeof game};
    if (h->target_image(h->ctx, &game) != VISE_OK || game.coff_timestamp != GAME_STAMP) {
        say(VISE_LOG_WARN, "[VI Ringtones] version du jeu non prise en charge, mod inactif");
        return VISE_ERR_NOT_SUPPORTED;
    }
    image = (uint8_t *)(uintptr_t)game.base_address;
    HMODULE self = NULL;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&api, &self))
        return VISE_ERR_INTERNAL;
    DWORD n = GetModuleFileNameW(self, folder, 1000);
    wchar_t *slash = n && n < 1000 ? wcsrchr(folder, L'\\') : NULL;
    if (!slash) return VISE_ERR_INTERNAL;
    *slash = 0;
    _snwprintf(config, 1200, L"%ls\\VI_Ringtones\\config.ini", folder);
    UINT both = GetPrivateProfileIntW(L"Audio", L"Personnalisee", 0, config); // réglage commun d'avant la 0.8
    for (int p = 0; p < 2; p++) chosen[p] = GetPrivateProfileIntW(L"Audio", CHOICE[p], (INT)both, config) == 1;

    vise_handle_t handle, menu;
    vise_status_t s = hook(0x34eb0, (void *)generate_hook, (void *)&generate, AUDIO, sizeof AUDIO, &handle);
    if (s != VISE_OK) {
        say(VISE_LOG_WARN, "[VI Ringtones] fonction audio non reconnue ou deja prise (sonde encore installee ?), mod inactif");
        return s;
    }
    // Le menu est facultatif : un refus ne coupe pas la sonnerie (pavé 9 reste disponible).
    const struct { uint32_t rva; void *detour, *original; const uint8_t *bytes; uint32_t n; } probes[] = {
        {0x44cc7c0, (void *)appended_hook, (void *)&appended, NOTIFY, sizeof NOTIFY},
        {0x4035e90, (void *)read_event_hook, (void *)&read_event, EVENT, sizeof EVENT},
        {0x4bf1fc0, (void *)make_hook, (void *)&bank_make, WIDE, sizeof WIDE},
        {0x4bf2140, (void *)play_hook, (void *)&bank_play, WIDE, sizeof WIDE},
        {0x4bf2340, (void *)stop_hook, (void *)&bank_stop, NOTIFY, sizeof NOTIFY},
        {0x4e59a10, (void *)group_hook, (void *)&process_group, GROUP, sizeof GROUP},
    };
    for (unsigned i = 0; i < sizeof probes / sizeof *probes; i++) {
        vise_status_t p = hook(probes[i].rva, probes[i].detour, probes[i].original, probes[i].bytes, probes[i].n, &menu);
        if (p == VISE_OK) continue;
        char text[96];
        snprintf(text, sizeof text, "[VI Ringtones] fonction %x deja prise ou differente (%d)", probes[i].rva, (int)p);
        say(VISE_LOG_WARN, text);
    }
    if (!h->register_tick || !h->invoke_native || h->register_tick(h->ctx, find_person, NULL, &menu) != VISE_OK)
        say(VISE_LOG_WARN, "[VI Ringtones] personnage non detecte : Jason.mp3 pour les deux");
    worker = CreateThread(NULL, 0, run, NULL, 0, NULL);
    keyboard = CreateThread(NULL, 0, watch_keys, NULL, 0, NULL);
    if (!worker || !keyboard) { stop_threads(); return VISE_ERR_INTERNAL; } // VISE retire les hooks d'un plugin refusé
    SetThreadPriority(worker, THREAD_PRIORITY_BELOW_NORMAL);
    say(VISE_LOG_INFO, "[VI Ringtones] 1.1.2 prete : pave 9 = sonnerie personnalisee oui/non");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1 *h) {
    (void)h;
    stop_threads();
}
