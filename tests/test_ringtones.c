// Charge le vrai mod compilé avec un faux VISE, un faux mélangeur et un faux menu de téléphone.
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/vise.h"
#include "../src/atlas_link.h"
#define CHECK(c) do { if (!(c)) { printf("ECHEC ligne %d: %s\n", __LINE__, #c); return 1; } } while (0)
#define STOCK 0.125f
#define TEXT_KEY 464
typedef uint64_t (*gen)(uint8_t *);
typedef void (*native)(void *, void *);
typedef uint8_t (*peekfn)(void *, uint32_t, uint32_t *);
static gen audio; static native appended; static peekfn peek_event;
static volatile SHORT keys[256];
static uint8_t *image, *mixer, *out;
static uint32_t stamp = 0x6AF783D4; static int refuse_menu, refuse_stop, unknown_audio; static uint8_t pending; static uint64_t produced = 1;
static char said[1 << 16];

static void p64(void *at, uint64_t v) { memcpy(at, &v, 8); }
static void p32(void *at, uint32_t v) { memcpy(at, &v, 4); }
static int rising; static uint32_t rise_from; // son qui monte bloc après bloc : on reconnaît quel moment est rejoué
static uint64_t stock_audio(uint8_t *wp) { // le jeu remplit ses tampons, comme le vrai
    uint16_t slot; uint32_t at; memcpy(&at, mixer + 0x1548, 4); float v = rising ? STOCK * (1 + (float)(at - rise_from) / 500) : STOCK;
    for (int c = 0; c < 2; c++) {
        memcpy(&slot, wp + 8 + 2 * c, 2);
        if (slot != 0xffff) for (int i = 0; i < 256; i++) ((float *)(out + slot * 0x400))[i] = v;
    }
    return produced;
}
// Faux moteur de script : tas « ancien » (listes) et « récent » (objets créés), texte et notifications.
static uint8_t *old_heap, *young, cards[0x8000]; static size_t used; static int notified, marked, wrong_text;
static uint64_t row_class[32], wrap_class[32], text_class[32];
static uint64_t q(const void *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t d32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint8_t *obj(void *klass) { uint8_t *o = young + used; used += 0x40; memset(o, 0, 0x40); memcpy(o, &klass, 8); return o; }
static void game_new(void **o, void *klass) { *o = obj(klass); }
static void game_store(uint8_t *a, uint32_t i, void *v) { memcpy(a + 0x28 + 8 * i, &v, 8); }
typedef struct { uint64_t *args, *res; int32_t flags; } fcell;
static void game_text(fcell *c, void *x) {
    (void)x;
    uint8_t *t = obj(wrong_text ? (void *)row_class : (void *)text_class);
    memcpy(t + 8, &c->args[1], 4); c->res[0] = (uintptr_t)t;
}
static void game_field(fcell *c, void *x) { (void)c; (void)x; marked++; }
static vise_status_t VISE_CALL text_key(void *c, const char *t, uint32_t *h) { (void)c; if (strcmp(t, "Sonnerie personnalis\xc3\xa9" "e")) return VISE_ERR_INVALID_ARG; *h = 0x7e87; return VISE_OK; }
static int VISE_CALL ui_api(void *o, uint32_t n) { if (n < TEXT_KEY + 8) return 0; memset(o, 0, n); memcpy(o, &n, 4); void *f = (void *)text_key; memcpy((uint8_t *)o + TEXT_KEY, &f, 8); return 1; }
static HMODULE WINAPI fake_module(LPCWSTR n) { (void)n; return (HMODULE)(intptr_t)1; }
static FARPROC WINAPI fake_proc(HMODULE m, LPCSTR n) { (void)m; return strcmp(n, "vise_core_get_gameui_api") ? NULL : (FARPROC)(void *)ui_api; }
static int stub(uint32_t rva, void *fn) { // jmp vers la fausse fonction
    uint8_t *p = image + rva, j[14] = {0xff, 0x25};
    memcpy(j + 6, &fn, 8);
    return VirtualAlloc(p, 14, MEM_COMMIT, PAGE_EXECUTE_READWRITE) && memcpy(p, j, 14);
}
static void stock_native(void *c, void *x) { (void)c; (void)x; notified++; }
static uint32_t event[6];
static void stock_native(void *, void *);
static gen run_group; static native bank_make, bank_play, bank_stop, bank_free = stock_native; static uint64_t group_runs;
static uint64_t stock_group(uint8_t *g) { (void)g; return ++group_runs; }
static int bank_plays; static void stock_play(void *c, void *x) { (void)c; (void)x; bank_plays++; }
static void stock_make(void *c, void *x) { (void)x; ((fcell *)c)->res[0] = 7; }
static void order(native fn, uint64_t a0, uint64_t a1) { uint64_t a[4] = {a0 | 1ull << 33, a1 | 1ull << 33}; fcell c = {a, a, 4}; fn(&c, NULL); } // la réponse recouvre les arguments
static uint8_t stock_peek(void *u, uint32_t ch, uint32_t *r) { (void)u; (void)ch; if (pending && r) memcpy(r, event, 24); return pending; }
// Le script lit l'événement deux fois avant de le retirer, puis trouve la file vide.
static uint32_t *emit(uint32_t type, uint32_t index, uint32_t param) {
    static uint32_t r[6];
    event[0] = type; event[1] = index; event[2] = param; pending = 1;
    peek_event(NULL, 0xC44A10D7, r); peek_event(NULL, 0xC44A10D7, r); pending = 0;
    return r;
}
static void idle(void) { uint32_t r[6]; for (int i = 0; i < 12; i++) peek_event(NULL, 0xC44A10D7, r); }
// L'écran Sonnerie : le script ajoute ses 11 lignes, puis coche la sonnerie actuelle.
static uint8_t *screen, *ring_list, *store;
static uint8_t *line(int i) { return (uint8_t *)(uintptr_t)q((uint8_t *)(uintptr_t)q(store + 0x28 + 8 * i) + 8); }
static void poll(void) { uint32_t r[6]; peek_event(NULL, 0xC44A10D7, r); }
static void hover(int i) { // parcourir : l'octet 33 suit la ligne survolée, l'octet 32 est la vraie coche
    emit(0x984750E7, (uint32_t)i, (uint32_t)i);
    if (i < 11) for (int k = 0; k < 11; k++) line(k)[33] = k == i;
    Sleep(180); poll(); poll(); // en jeu, le menu est lu peu souvent
}
static void fill(int rows, int current) {
    used = 0;
    p32(ring_list + 16, 0);
    uint64_t args[2] = {(uintptr_t)screen, 0}; fcell c = {args, args, 0};
    for (int i = 0; i < rows; i++) {
        uint8_t *w = obj(wrap_class), *r = obj(row_class), *t = obj(text_class);
        p64(w + 8, (uintptr_t)r); p32(w + 16, 0xdbae6b0f); p32(r + 8, (uint32_t)i); p32(r + 12, 0xdbae6b0f); p64(r + 24, (uintptr_t)t); r[34] = 1;
        p64(store + 0x28 + 8 * i, (uintptr_t)w); p32(store + 8, (uint32_t)i + 1); p32(ring_list + 16, (uint32_t)i + 1);
        args[0] = (uintptr_t)screen; appended(&c, NULL);
    }
    if (current >= 0 && current < rows) line(current)[32] = 1;
}
static void VISE_CALL logger(void *c, vise_log_level_t l, vise_str_view_t m) {
    (void)c; (void)l; printf("  %.*s\n", (int)m.len, m.data);
    strncat(said, m.data, m.len);
}
static vise_status_t VISE_CALL unreg(void *c, vise_handle_t h) { (void)c; (void)h; return VISE_OK; }
static vise_status_t VISE_CALL target(void *c, vise_target_image_info_v1 *i) {
    (void)c;
    if (i->size != sizeof *i) return VISE_ERR_INVALID_ARG;
    i->coff_timestamp = stamp; i->base_address = (uintptr_t)image; i->image_size = 0xb000000; return VISE_OK;
}
static vise_status_t VISE_CALL reg_hook(void *c, const vise_hook_desc_v1 *d, vise_handle_t *h) {
    (void)c; (void)h;
    if (d->size != sizeof *d || d->flags || d->reserved || d->expected_len < 11) return VISE_ERR_INVALID_ARG;
    if (d->target_rva == 0x34eb0) {
        if (unknown_audio) return VISE_ERR_NOT_FOUND;
        *d->original = (void *)stock_audio; audio = (gen)d->detour; return VISE_OK;
    }
    if (refuse_menu) return VISE_ERR_ALREADY_REGISTERED;
    if (d->target_rva == 0x4e59a10) { *d->original = (void *)stock_group; run_group = (gen)d->detour; return VISE_OK; }
    if (d->target_rva == 0x4bf1fc0) { *d->original = (void *)stock_make; bank_make = (native)d->detour; return VISE_OK; }
    if (d->target_rva == 0x4bf2140) { *d->original = (void *)stock_play; bank_play = (native)d->detour; return VISE_OK; }
    if (d->target_rva == 0x4bf2340 && refuse_stop) return VISE_ERR_ALREADY_REGISTERED;
    if (d->target_rva == 0x4bf2340) bank_stop = (native)d->detour;
    if (d->target_rva == 0x4bf1f70) bank_free = (native)d->detour;
    if (d->target_rva == 0x4035e90) { *d->original = (void *)stock_peek; peek_event = (peekfn)d->detour; return VISE_OK; }
    *d->original = (void *)stock_native;
    if (d->target_rva == 0x44cc7c0) appended = (native)d->detour;
    return VISE_OK;
}
// Personnage joué, comme la fonction du jeu : Jason, Lucia, 0 pendant un chargement.
enum { JASON = 0x072B3FF4, LUCIA = (int)0xD058819F };
static uint32_t person = JASON; static int native_down, asked; static vise_tick_fn on_tick;
static vise_status_t VISE_CALL reg_tick(void *c, vise_tick_fn fn, void *u, vise_handle_t *h) { (void)c; (void)u; (void)h; on_tick = fn; return VISE_OK; }
static vise_status_t VISE_CALL call_game(void *c, uint64_t hash, vise_native_ctx_v1 *x) {
    (void)c; asked++;
    if (hash != 0x6BB683FC651CCE47ULL || x->size != sizeof *x || x->arg_count != 1 || x->args[0] || x->flags) return VISE_ERR_INVALID_ARG;
    if (native_down) return VISE_ERR_UNAVAILABLE;
    x->return_count = 1; x->returns[0] = person; return VISE_OK;
}
static void play_as(uint32_t p) { person = p; on_tick(NULL, 1.0); }
static SHORT WINAPI fake_key(int vk) { return keys[vk & 255]; }
static HWND WINAPI fake_window(void) { return (HWND)(intptr_t)1; }
static DWORD WINAPI fake_owner(HWND w, DWORD *pid) { (void)w; *pid = GetCurrentProcessId(); return 1; }
static BOOL WINAPI fake_beep(DWORD a, DWORD b) { (void)a; (void)b; return TRUE; }
static int patch(HMODULE m, const char *name, void *fn) {
    uint8_t *b = (uint8_t *)m;
    IMAGE_NT_HEADERS *nt = (void *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *d = (void *)(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    for (; d->Name; d++) {
        IMAGE_THUNK_DATA *n = (void *)(b + d->OriginalFirstThunk), *a = (void *)(b + d->FirstThunk);
        for (; n->u1.AddressOfData; n++, a++) {
            if (IMAGE_SNAP_BY_ORDINAL(n->u1.Ordinal) || strcmp((char *)b + n->u1.AddressOfData + 2, name)) continue;
            DWORD old;
            if (!VirtualProtect(a, sizeof *a, PAGE_READWRITE, &old)) return 0;
            a->u1.Function = (uintptr_t)fn;
            return VirtualProtect(a, sizeof *a, old, &old);
        }
    }
    return 0;
}
static void press(int vk) { keys[vk] = (SHORT)0x8001; Sleep(120); keys[vk] = 0; Sleep(150); }
static void player(uint8_t *wp, uint16_t slot, uint32_t len, float db) {
    uint16_t s[2] = {slot, (uint16_t)(slot + 1)};
    memset(wp, 0, 0x200); memcpy(wp + 8, s, 4); wp[0x34] = wp[0x35] = 0xff; wp[0x78] = 2;
    p32(wp + 0xd8, len); memcpy(wp + 0xec, &db, 4);
}
static float *slot(int n) { return (float *)(out + n * 0x400); }
static float peak(int n) { float m = 0; for (int i = 0; i < 256; i++) m = fmaxf(m, fabsf(slot(n)[i])); return m; }
static void tick(int n) { uint32_t t; memcpy(&t, mixer + 0x1548, 4); p32(mixer + 0x1548, t + (uint32_t)n); }
static int tone(uint8_t *wp, int at) { // passages par zéro en 5 s : 4410 pour 441 Hz
    int n = 0; float last = 0;
    for (int i = 0; i < 938; i++) { audio(wp); for (int k = 0; k < 256; k++) { float v = slot(at)[k]; if ((v < 0) != (last < 0)) n++; last = v; } tick(1); }
    return n;
}
// 0,5 s de silence, puis 2 s, 44,1 kHz, stéréo : 441 Hz à gauche (dix fois plus faible la première seconde), silence à droite.
static uint32_t wav_frames = 88200;
static int write_wav(const char *path, int hz) {
    uint32_t n = wav_frames, quiet = 22050, v; FILE *f = fopen(path, "wb"); if (!f) return 0;
    uint8_t h[44] = "RIFF....WAVEfmt "; v = 36 + (n + quiet) * 4; p32(h + 4, v); p32(h + 16, 16);
    p32(h + 20, 1 | 2 << 16); p32(h + 24, 44100); p32(h + 28, 176400); p32(h + 32, 4 | 16 << 16); memcpy(h + 36, "data", 4); p32(h + 40, (n + quiet) * 4);
    fwrite(h, 1, 44, f);
    for (uint32_t i = 0; i < quiet; i++) fwrite("\0\0\0", 4, 1, f);
    for (uint32_t i = 0; i < n; i++) { int16_t s[2] = {(int16_t)((i < 44100 ? 1638.4 : 16384) * sin(6.283185307 * hz * i / 44100)), 0}; fwrite(s, 4, 1, f); }
    return !fclose(f);
}

int main(int argc, char **argv) {
    static _Alignas(16) uint8_t a[512], b[512], c[512], d[512], other[512];
    CHECK(argc == 3); // mod, dossier où il est installé
    char p[600], mp3[600], ini[600];
    snprintf(p, sizeof p, "%s\\VI_Ringtones", argv[2]); CreateDirectoryA(p, NULL);
    snprintf(ini, sizeof ini, "%s\\config.ini", p);
    snprintf(mp3, sizeof mp3, "%s\\Audio", p); CreateDirectoryA(mp3, NULL); strcat(mp3, "\\Jason.mp3");
    DeleteFileA(mp3); { char l[MAX_PATH]; strcpy(l, mp3); strcpy(strrchr(l, '\\'), "\\Lucia.mp3"); DeleteFileA(l); strcpy(strrchr(l, '\\'), "\\Notification.mp3"); DeleteFileA(l); }
    FILE *f = fopen(ini, "w"); CHECK(f); fputs("[Audio]\nVolume=50\nFadeMs=3000\n", f); fclose(f);
    image = VirtualAlloc(NULL, 0xb000000, MEM_RESERVE, PAGE_READWRITE); CHECK(image);
    old_heap = VirtualAlloc(NULL, 0x1000000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); young = VirtualAlloc(NULL, 0x200000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); CHECK(old_heap && young);
    CHECK(VirtualAlloc(image + 0xabce000, 0x1000, MEM_COMMIT, PAGE_READWRITE));
    p64(image + 0xabce178, (uintptr_t)young); p64(image + 0xabce1e8, (uintptr_t)old_heap); p64(image + 0xabce1f8, (uintptr_t)cards);
    CHECK(stub(0x7cd470, (void *)game_new) && stub(0x3dfdbb0, (void *)game_store) && stub(0x37589b0, (void *)game_text) && stub(0x44cc9a0, (void *)game_field));
    screen = old_heap + 0x1000; ring_list = old_heap + 0x2000; store = old_heap + 0x3000;
    p64(screen, (uintptr_t)ring_list); p64(ring_list + 8, (uintptr_t)store); p32(store + 12, 16);
    CHECK(VirtualAlloc(image + 0xa923000, 0x2000, MEM_COMMIT, PAGE_READWRITE));
    mixer = calloc(1, 0x2000); out = calloc(64, 0x400); static uint64_t group[8]; CHECK(mixer && out);
    group[5] = (uintptr_t)out; p64(image + 0xa923120, (uintptr_t)group); p64(image + 0xa924088, (uintptr_t)mixer);
    p32(mixer + 0x1548, 0xffffff00u); // l'horloge repasse par zéro pendant le test

    HMODULE m = LoadLibraryA(argv[1]); CHECK(m);
    vise_status_t (VISE_CALL *init)(const vise_host_api_v1 *, vise_plugin_info_v1 *) = (void *)GetProcAddress(m, "vise_plugin_init");
    void (VISE_CALL *down)(const vise_host_api_v1 *) = (void *)GetProcAddress(m, "vise_plugin_shutdown"); CHECK(init && down);
    CHECK(patch(m, "GetAsyncKeyState", fake_key) && patch(m, "GetForegroundWindow", fake_window) && patch(m, "GetWindowThreadProcessId", fake_owner) && patch(m, "Beep", fake_beep) && patch(m, "GetModuleHandleW", fake_module) && patch(m, "GetProcAddress", fake_proc));
    vise_host_api_v1 h; memset(&h, 0, sizeof h); vise_plugin_info_v1 info;
    h.size = sizeof h; h.abi_major = VISE_ABI_MAJOR; h.abi_minor = VISE_ABI_MINOR; h.log = logger;
    h.register_hook = reg_hook; h.unregister_hook = unreg; h.target_image = target; h.register_tick = reg_tick; h.invoke_native = call_game;
    stamp = 1; CHECK(init(&h, &info) != VISE_OK && !audio); stamp = 0x6AF783D4; // autre version du jeu
    unknown_audio = 1; CHECK(init(&h, &info) == VISE_ERR_NOT_FOUND); unknown_audio = 0;

    // Sans fichier audio, la sonnerie d'origine reste intacte.
    refuse_menu = 1; CHECK(init(&h, &info) == VISE_OK); refuse_menu = 0; Sleep(500);
    player(a, 0, 1885090, 10.66f); player(b, 2, 1885090, -2.0f);
    audio(a); CHECK(slot(0)[9] == STOCK && slot(1)[9] == STOCK);
    down(&h);
    FreeLibrary(m); CHECK(write_wav(mp3, 441));
    m = LoadLibraryA(argv[1]); CHECK(m); init = (void *)GetProcAddress(m, "vise_plugin_init"); down = (void *)GetProcAddress(m, "vise_plugin_shutdown");
    CHECK(patch(m, "GetAsyncKeyState", fake_key) && patch(m, "GetForegroundWindow", fake_window) && patch(m, "GetWindowThreadProcessId", fake_owner) && patch(m, "Beep", fake_beep) && patch(m, "GetModuleHandleW", fake_module) && patch(m, "GetProcAddress", fake_proc));
    said[0] = 0; CHECK(init(&h, &info) == VISE_OK);
    for (int i = 0; i < 100 && !strstr(said, "Jason.mp3 charge"); i++) Sleep(50);
    for (int i = 0; i < 100 && !strstr(said, "Notification.mp3 illisible"); i++) Sleep(50);
    CHECK(strstr(said, "Notification.mp3 illisible")); // absent : son du jeu
    CHECK(strstr(said, "Jason.mp3 charge : 2.0 s")); // silence du début retiré

    // 12e ligne : seulement sur l'écran Sonnerie complet.
    const uint32_t SELECT = 0xB841988C, FOCUS = 0x984750E7, RINGTONE = 0x9493EF99; uint32_t *r;
    fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 11); // autre écran
    emit(SELECT, 1, RINGTONE); fill(5, 2); idle(); CHECK(d32(ring_list + 16) == 5); // liste incomplète
    fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 12 && d32(store + 8) == 12 && d32(ring_list + 20) == 1);
    CHECK(d32(line(11) + 8) == 11 && d32(line(11) + 12) == 0xdbae6b0f && line(11)[34] == 1 && !line(11)[32]);
    CHECK(q((void *)(uintptr_t)q(line(11) + 24)) == (uintptr_t)text_class && d32((uint8_t *)(uintptr_t)q(line(11) + 24) + 8) == 0x7e87);
    CHECK(cards[0x3028 >> 9] == 0); // le tableau est géré par la fonction du jeu
    int before = notified; idle(); CHECK(d32(ring_list + 16) == 12 && notified == before); // une seule fois
    // Réglage par défaut : sonnerie d'origine.
    player(a, 0, 1885090, 10.66f); audio(a); CHECK(slot(0)[9] == STOCK); tick(100);
    // La ligne survolée n'est pas la coche : rien n'est écrit tant que la vraie coche n'est pas prouvée.
    hover(0); CHECK(!marked); hover(1); hover(10); marked = 0;
    CHECK(line(10)[33] == 1 && line(2)[32] == 1);
    // Parcourir notre ligne : le script croit survoler la sonnerie cochée. La choisir : il la rechoisit.
    r = emit(FOCUS, 11, 11); CHECK(r[0] == FOCUS && r[1] == 2 && r[2] == 2); // le jeu choisit la dernière ligne survolée
    r = emit(SELECT, 11, 0); CHECK(r[0] == SELECT && r[1] == 2);
    idle(); CHECK(line(11)[32] == 1 && line(2)[32] == 0 && marked == 2 && line(10)[33] == 1 && !line(11)[33]);
    tick(100); audio(a); tick(3); audio(a); CHECK(slot(1)[9] != STOCK); tick(100);
    // La coche change dès la lecture suivante, même en parcourant sans arrêt : jamais deux à la fois.
    emit(SELECT, 5, 0); CHECK(!line(11)[32]); // effacée dès l'appui, sans attendre une pause
    line(5)[32] = 1; poll(); CHECK(line(5)[32] == 1 && !line(11)[32]);
    emit(FOCUS, 6, 6); emit(SELECT, 6, 0); line(5)[32] = 0; line(6)[32] = 1; emit(FOCUS, 7, 7); poll(); CHECK(line(6)[32] == 1 && !line(11)[32]);
    r = emit(FOCUS, 11, 11); CHECK(r[1] == 6); emit(SELECT, 11, 0); poll(); CHECK(line(11)[32] == 1 && !line(6)[32]);
    // Réouverture : la coche revient sur notre ligne.
    emit(SELECT, 2, 0x728e4b44); emit(SELECT, 1, RINGTONE); fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 12 && line(11)[32] == 1 && !line(2)[32]);
    // Choisir la même sonnerie d'origine : le script ne change rien, sa coche doit revenir.
    r = emit(SELECT, 2, 0); CHECK(r[0] == SELECT && r[1] == 2); idle(); CHECK(line(11)[32] == 0 && line(2)[32] == 1);
    audio(a); CHECK(slot(0)[9] == STOCK);
    // L'aperçu du jeu sonne déjà : le MP3 prend sa place aussitôt, et le jeu relance la même sonnerie,
    // sinon il couperait tout 4,2 s après l'ancien choix (vidéo du 22/12/2026).
    r = emit(SELECT, 11, 0); CHECK(r[0] == SELECT && r[1] == 2);
    tick(1); audio(a); float hot = peak(0), head[256]; memcpy(head, slot(0), 1024); tick(1); audio(a); CHECK(hot > 0.05f && slot(0)[9] != STOCK);
    // Un trou pendant la relance ne fait pas repartir le MP3 du début ; plus tard, un nouvel appel si.
    tick(100); audio(a); CHECK(memcmp(head, slot(0), 1024));
    tick(200); audio(a); CHECK(!memcmp(head, slot(0), 1024));
    tick(100); audio(a); CHECK(!memcmp(head, slot(0), 1024));
    emit(SELECT, 2, 0); tick(100);
    // Mode silencieux actif : notre choix prend une vraie sonnerie comme support.
    line(2)[32] = 0; line(0)[32] = 1; idle(); r = emit(FOCUS, 11, 11); CHECK(r[1] == 2); r = emit(SELECT, 11, 0); CHECK(r[1] == 2);
    line(0)[32] = 0; line(2)[32] = 1; idle(); CHECK(line(11)[32] == 1 && !line(2)[32]);
    r = emit(SELECT, 0, 0); CHECK(r[1] == 0); line(2)[32] = 0; line(0)[32] = 1; idle(); CHECK(!line(11)[32] && line(0)[32] == 1);
    // Aucune ligne cochée : le choix marche quand même.
    fill(11, -1); idle(); emit(SELECT, 11, 0); idle(); emit(SELECT, 3, 0); idle();
    CHECK(d32(ring_list + 16) == 12);
    // Texte d'un type inconnu, tableau plein ou liste hors du tas ancien : rien n'est ajouté.
    wrong_text = 1; fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 11 && d32(store + 8) == 11 && !q(store + 0x28 + 88)); wrong_text = 0;
    r = emit(SELECT, 11, 0); CHECK(r[1] == 11); // sans notre ligne, on ne touche pas aux événements
    p32(store + 12, 11); fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 11); p32(store + 12, 16);
    p64(image + 0xabce1e8, (uintptr_t)old_heap + 0x800000); fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 11); p64(image + 0xabce1e8, (uintptr_t)old_heap);
    // L'événement d'ouverture relu après le remplissage n'empêche pas l'ajout.
    emit(SELECT, 1, RINGTONE); fill(11, 2); emit(SELECT, 1, RINGTONE); idle(); CHECK(d32(ring_list + 16) == 12);
    // Téléphone fermé sans « Retour » : un autre écran prend la main, la liste reste en mémoire.
    emit(FOCUS, 1, 0); CHECK(emit(SELECT, 11, 0)[1] == 11);
    emit(SELECT, 1, RINGTONE); fill(11, 2); idle(); emit(0xda4d50f6, 0, 0x761a130a); CHECK(emit(SELECT, 11, 0)[1] == 11);
    emit(SELECT, 1, RINGTONE);
    // Autre écran : notre ligne n'est plus concernée.
    fill(11, 2); idle(); CHECK(d32(ring_list + 16) == 12); emit(SELECT, 11, 0); Sleep(100);
    CHECK(GetPrivateProfileIntA("Audio", "PersonnaliseeJason", 9, ini) == 1 && GetPrivateProfileIntA("Audio", "PersonnaliseeLucia", 9, ini) == 9); // choix retenu
    emit(SELECT, 3, 0xe4985cc2); r = emit(SELECT, 11, 0); CHECK(r[1] == 11); emit(SELECT, 2, 0); tick(100);

    // Les deux lecteurs jouent le MP3 : gauche sonore, droite muette, volume et marge appliqués.
    int same = 1; float top[4] = {0};
    for (int i = 0; i < 40; i++) {
        CHECK(audio(a) == 1); audio(b);
        for (int k = 0; k < 256; k++) same &= fabsf(slot(0)[k] / powf(10, 10.66f / 20) - slot(2)[k] / powf(10, -0.1f)) < 1e-5f;
        for (int s = 0; s < 4; s++) top[s] = fmaxf(top[s], peak(s));
        tick(1);
    }
    CHECK(same); // parfaitement synchrones
    // Niveau visé 0,1 : la sinusoïde sur un seul côté sort à 0,2, au début faible comme dans la suite forte.
    CHECK(fabsf(top[0] - 0.2f * 0.5f * 0.5f * powf(10, 10.66f / 20)) < 0.01f);
    tick(240); audio(a); tick(1); // nouveau départ
    float late = 0; for (int i = 0; i < 330; i++) { audio(a); if (i > 250) late = fmaxf(late, peak(0)); tick(1); }
    CHECK(fabsf(late - 0.2f * 0.5f * 0.5f * powf(10, 10.66f / 20)) < 0.01f);
    CHECK(top[1] < 0.001f && top[3] < 0.001f);

    // Fréquence et boucle : 441 Hz donnent environ 882 passages par zéro par seconde, sur 5 s d'un son de 2 s.
    int cross = 0; float last = 0;
    for (int i = 0; i < 938; i++) { audio(a); for (int k = 0; k < 256; k++) { float v = slot(0)[k]; if ((v < 0) != (last < 0)) cross++; last = v; } tick(1); }
    CHECK(cross > 4390 && cross < 4430);

    // Après un silence, la sonnerie repart du début.
    float first[256]; tick(100); audio(a); memcpy(first, slot(0), 1024); tick(1); audio(a); CHECK(memcmp(first, slot(0), 1024));
    tick(100); audio(a); CHECK(!memcmp(first, slot(0), 1024));

    // Autre sonnerie lancée pendant la fin de la première : la nouvelle joue, l'ancienne se tait.
    // Soirées samba : le second lecteur a une marge inconnue, on le reconnaît à sa durée pendant que le premier sonne.
    { static uint8_t twin[0x200]; tick(100); player(twin, 4, 1152000, -1.23f); audio(twin); CHECK(slot(4)[9] == STOCK);
      player(c, 0, 1152000, 2.5f); audio(c); audio(twin); tick(1); audio(c); audio(twin); CHECK(slot(4)[9] != STOCK && slot(0)[9] != STOCK);
      // Le jeu joue Samba plus fort que les autres (0,95 contre 0,57 mesuré en jeu) : le MP3 y est réduit à 0,6.
      { float loud = 0, ref = 0; for (int i = 0; i < 300; i++) { tick(1); audio(c); if (i > 250) loud = fmaxf(loud, peak(0)); }
        tick(100); for (int i = 0; i < 300; i++) { tick(1); audio(a); if (i > 250) ref = fmaxf(ref, peak(0)); }
        CHECK(fabsf(loud / powf(10, 2.5f / 20) / (ref / powf(10, 10.66f / 20)) - 0.6f) < 0.02f);
        // Pluie numérique : 0,24 contre 0,55 mesuré en jeu, donc MP3 monté de 2,3.
        tick(100); player(d, 0, 384000, 2.18f); loud = 0; for (int i = 0; i < 300; i++) { tick(1); audio(d); if (i > 250) loud = fmaxf(loud, peak(0)); }
        CHECK(fabsf(loud / powf(10, 2.18f / 20) / (ref / powf(10, 10.66f / 20)) - 2.3f) < 0.05f); tick(100); audio(c); }
      player(twin, 4, 1152001, -1.23f); audio(twin); CHECK(slot(4)[9] == STOCK); tick(100); audio(a); }
    player(c, 4, 1152000, 2.5f); tick(1); audio(c); audio(a); tick(1); audio(a); audio(c);
    CHECK(peak(4) > 0.03f && peak(0) == 0);
    tick(1); for (int i = 0; i < 40; i++) { audio(a); tick(1); } audio(a); CHECK(peak(0) > 0.1f); // l'ancienne continue seule

    // Tout autre son reste intact : longueur proche, marge différente, son numéroté, mono, rien de produit.
    #define KEPT(w) do { audio(w); CHECK(slot(6)[9] == STOCK); } while (0)
    player(other, 6, 1885092, 10.66f); KEPT(other);
    player(other, 6, 432000, 3.0f); KEPT(other);
    player(other, 6, 1885090, 10.66f); other[0x34] = 0x5d; other[0x35] = 0; KEPT(other);
    player(other, 6, 1885090, 10.66f); other[0x78] = 1; KEPT(other);
    player(other, 6, 1885090, 10.66f); produced = 0x1200; CHECK(audio(other) == 0x1200 && slot(6)[9] == STOCK); produced = 1;
    player(d, 0xffff, 1885090, 10.66f); d[10] = d[11] = 0xff; audio(d); // aucun tampon attribué : pas d'écriture

    // Pavé 9 coupe puis rétablit le remplacement.
    player(other, 6, 1885090, 10.66f); press(VK_NUMPAD9); KEPT(other);
    press(VK_NUMPAD9); float s = 0; for (int i = 0; i < 9; i++) { tick(1); audio(other); s = fmaxf(s, peak(6)); } CHECK(s > 0.1f && slot(7)[9] != STOCK);

    // Lucia a son propre choix, désactivé au départ. Sans Lucia.mp3, elle utilise celui de Jason.
    CHECK(on_tick && !strstr(said, "personnage : ")); asked = 0; for (int i = 0; i < 60; i++) on_tick(NULL, 1 / 60.0);
    CHECK(asked >= 2 && asked <= 6); // pas à chaque image
    tick(300); play_as(LUCIA); KEPT(other); tick(300);
    press(VK_NUMPAD9); int n = tone(other, 6); CHECK(n > 4390 && n < 4430);
    CHECK(GetPrivateProfileIntA("Audio", "PersonnaliseeLucia", 9, ini) == 1 && strstr(said, "personnage : Lucia"));
    press(VK_NUMPAD9); KEPT(other); tick(300); play_as(JASON); audio(other); tick(3); audio(other); CHECK(slot(6)[9] != STOCK); // Jason garde le sien
    // Chargement ou lecture refusée : on garde le dernier personnage connu.
    play_as(0); audio(other); CHECK(slot(6)[9] != STOCK); native_down = 1; play_as(LUCIA); audio(other); CHECK(slot(6)[9] != STOCK); native_down = 0;
    play_as(JASON); tick(300);
    emit(SELECT, 1, RINGTONE); fill(11, 2); idle(); tick(300);
    emit(SELECT, 11, 0); idle(); tick(300);

    { fcell version = {NULL, NULL, (int32_t)0x80000000}; appended(&version, NULL); } // simple demande de version : ignorée
    down(&h);
    CHECK(GetPrivateProfileIntA("Audio", "Volume", 0, ini) == 50 && GetPrivateProfileIntA("Audio", "FadeMs", 0, ini) == 3000);
    tick(100); audio(a); // appel tardif après l'arrêt : pas de plantage

    // Un MP3 par personnage. Ancien réglage commun repris pour les deux.
    FreeLibrary(m); char other_mp3[MAX_PATH]; strcpy(other_mp3, mp3); strcpy(strrchr(other_mp3, '\\'), "\\Lucia.mp3"); CHECK(write_wav(other_mp3, 882));
    { char l[MAX_PATH]; strcpy(l, mp3); strcpy(strrchr(l, '\\'), "\\Notification.mp3"); wav_frames = 352800; CHECK(write_wav(l, 1764)); wav_frames = 88200; } // 8 s
    CHECK(WritePrivateProfileStringA("Audio", "PersonnaliseeJason", NULL, ini) && WritePrivateProfileStringA("Audio", "PersonnaliseeLucia", NULL, ini) && WritePrivateProfileStringA("Audio", "Personnalisee", "0", ini));
    m = LoadLibraryA(argv[1]); CHECK(m); init = (void *)GetProcAddress(m, "vise_plugin_init"); down = (void *)GetProcAddress(m, "vise_plugin_shutdown");
    CHECK(patch(m, "GetAsyncKeyState", fake_key) && patch(m, "GetForegroundWindow", fake_window) && patch(m, "GetWindowThreadProcessId", fake_owner) && patch(m, "Beep", fake_beep) && patch(m, "GetModuleHandleW", fake_module) && patch(m, "GetProcAddress", fake_proc));
    said[0] = 0; CHECK(init(&h, &info) == VISE_OK);
    for (int i = 0; i < 100 && !(strstr(said, "Jason.mp3 charge") && strstr(said, "Lucia.mp3 charge") && strstr(said, "Notification.mp3 charge")); i++) Sleep(50);
    CHECK(strstr(said, "Notification.mp3 charge : 5.0 s"));
    play_as(JASON);
    // Première ouverture : la ligne 0 est survolée d'office, puis on remonte directement sur la nôtre. La coche doit suivre.
    emit(SELECT, 1, RINGTONE); idle(); fill(11, -1); hover(0); emit(FOCUS, 3, 3); poll(); hover(3); // rien de coché : la ligne survolée n'est pas prise pour la coche
    // Session du 22/12/2026 : choisir en descendant, chaque choix lu avant que le jeu déplace sa coche.
    emit(SELECT, 1, RINGTONE); fill(11, 1); idle(); emit(FOCUS, 1, 1); line(1)[33] = 1; Sleep(180); poll();
    for (int i = 2; i < 5; i++) {
        emit(FOCUS, (uint32_t)i, (uint32_t)i); line(i - 1)[33] = 0; line(i)[33] = 1; poll(); if (i > 2) { Sleep(180); poll(); }
        emit(SELECT, (uint32_t)i, 0); poll(); for (int k = 0; k < 11; k++) line(k)[32] = k == i; Sleep(180); poll();
    }
    CHECK(emit(FOCUS, 11, 11)[1] == 4); emit(SELECT, 11, 0); poll(); CHECK(line(11)[32] == 1 && !line(4)[32]);
    emit(SELECT, 4, 0); poll();
    emit(SELECT, 1, RINGTONE); fill(11, 5); hover(0); CHECK(!line(11)[32] && line(5)[32]);
    r = emit(FOCUS, 11, 11); CHECK(r[1] == 5); line(0)[33] = 0; line(5)[33] = 1; idle();
    r = emit(SELECT, 11, 0); CHECK(r[1] == 5); idle(); CHECK(line(11)[32] == 1 && !line(5)[32] && line(5)[33] == 1);
    // Touches sans pause : la double coche part à l'événement suivant.
    line(5)[32] = 1; emit(FOCUS, 6, 6); CHECK(line(11)[32] == 1 && !line(5)[32]);
    // Bouger juste après un choix : le jeu prend la dernière ligne survolée, sa coche l'emporte sur la nôtre.
    emit(SELECT, 10, 0); poll(); line(9)[32] = 1; poll(); int marks = 0; for (int i = 0; i < 12; i++) marks += line(i)[32]; CHECK(marks == 1 && line(9)[32] == 1);
    r = emit(FOCUS, 11, 11); CHECK(r[1] == 9); emit(SELECT, 11, 0); idle(); CHECK(line(11)[32] == 1 && !line(9)[32]);
    // Le MP3 est mélangé à la sortie générale du jeu sur son ordre « joue », même si aucun lecteur ne démarre (silence du 22/12/2026).
    { static uint8_t bed[0x820], sfx[0x820]; static float mixed[2][256]; const uint32_t CARILLONS = 0x5f82227d; int zero = 0; float prev = 0;
      CHECK(run_group && bank_make && bank_play && bank_stop);
      p32(bed + 0x810, 0xc990c3a7); p32(bed + 0x7d0, 2); p64(bed + 0x670, (uintptr_t)mixed[0]); p64(bed + 0x678, (uintptr_t)mixed[1]);
      memcpy(sfx, bed, sizeof sfx); p32(sfx + 0x810, 0x1234);
      #define BLOCK(g) do { for (int k = 0; k < 256; k++) mixed[0][k] = mixed[1][k] = STOCK; tick(1); CHECK(run_group(g) == group_runs); } while (0)
      // Notification du téléphone : le MP3 remplace le son du jeu, une seule fois, 5 s au plus, sans toucher aux sonneries.
      #define LOUD() ({ float top = 0; for (int k = 0; k < 256; k++) top = fmaxf(top, fabsf(mixed[0][k] - STOCK)); top; })
      emit(SELECT, 11, 0); idle(); tick(300);
      BLOCK(bed); CHECK(LOUD() == 0);
      { const uint32_t NOTE = 0x175d347a; int had = bank_plays, sounding = 0;
        order(bank_make, 3, NOTE); BLOCK(bed); CHECK(LOUD() == 0);
        order(bank_play, 7, 0); CHECK(bank_plays == had);
        for (int i = 0; i < 1200; i++) { BLOCK(bed); if (LOUD() > 0) sounding++; if (i == 300) CHECK(LOUD() > 0.02f && LOUD() < 0.5f); if (i == 936) CHECK(LOUD() < 0.01f); }
        CHECK(sounding > 930 && sounding <= 938);
        order(bank_play, 7, 0); order(bank_stop, 7, 0); BLOCK(bed); BLOCK(bed); CHECK(LOUD() > 0 && bank_plays == had); // le script n'attend pas la fin
        for (int i = 0; i < 300; i++) BLOCK(bed);
        order(bank_play, 7, 0); sounding = 0; for (int i = 0; i < 1000; i++) { BLOCK(bed); if (LOUD() > 0) sounding++; }
        CHECK(sounding > 930 && sounding <= 938 && LOUD() == 0); // un nouveau message repart du début
        order(bank_make, 7, 0x8a478f77); order(bank_play, 7, 0); BLOCK(bed); CHECK(bank_plays == had + 1 && LOUD() == 0); // bulle de conversation : son du jeu
        order(bank_make, 3, NOTE); tick(40); order(bank_play, 7, 0); CHECK(bank_plays == had + 2); BLOCK(bed); CHECK(LOUD() == 0); // sortie générale à l'arrêt : le jeu joue le sien
        Sleep(100); CHECK(strstr(said, "notification du jeu remplacee")); order(bank_make, 4, 0x1234); }
      order(bank_play, 7, 0); BLOCK(bed); CHECK(LOUD() == 0); // son d'un autre script
      order(bank_make, 4, 0x1234); order(bank_play, 7, 0); BLOCK(bed); CHECK(LOUD() == 0);
      order(bank_make, 4, CARILLONS); BLOCK(bed); CHECK(LOUD() == 0); // créé, pas encore joué
      order(bank_play, 7, 0); BLOCK(sfx); CHECK(LOUD() == 0); // autre groupe
      for (int i = 0; i < 375; i++) { BLOCK(bed); for (int k = 0; k < 256; k++) { float v = mixed[0][k] - STOCK; if ((v < 0) != (prev < 0)) zero++; prev = v; CHECK(mixed[1][k] == STOCK); } if (i == 200) CHECK(LOUD() > 0.02f && LOUD() < 0.5f); }
      CHECK(zero > 1740 && zero < 1790); // 441 Hz pendant 2 s, ajouté au son du jeu
      order(bank_stop, 3, 0); BLOCK(bed); CHECK(LOUD() > 0.01f); // arrêt d'un autre son
      // Manette (VODKA 0.9.2) : ce que le mod ajoute à la sortie générale va aussi dans le groupe mono « Pad », une seule fois par bloc.
      { static uint8_t pad[0x820]; static float small[256], both[2][256]; p32(pad + 0x810, 0x4a0cad48); p32(pad + 0x7d0, 1); p64(pad + 0x670, (uintptr_t)small);
        for (int i = 0; i < 4; i++) { BLOCK(bed); memcpy(both, mixed, sizeof both); for (int k = 0; k < 256; k++) small[k] = 0.25f; CHECK(run_group(pad) == group_runs);
          if (i) for (int k = 0; k < 256; k++) CHECK(fabsf(small[k] - 0.25f - (both[0][k] - STOCK) - (both[1][k] - STOCK)) < 1e-5f); }
        CHECK(LOUD() > 0.01f); memset(small, 0, sizeof small); run_group(pad); for (int k = 0; k < 256; k++) CHECK(small[k] == 0);
        Sleep(100); CHECK(strstr(said, "canal trouve"));
        BLOCK(bed); p64(pad + 0x670, 0); run_group(pad); p64(pad + 0x670, (uintptr_t)small); p32(pad + 0x7d0, 0); run_group(pad); for (int k = 0; k < 256; k++) CHECK(small[k] == 0); }
      order(bank_stop, 7, 0); BLOCK(bed); CHECK(fabsf(mixed[0][255] - STOCK) < 0.002f); BLOCK(bed); CHECK(LOUD() == 0); // coupe sans claquer
      // Appel sans ces ordres : le lecteur du jeu suffit ; il est rendu muet pour ne pas jouer deux fois.
      player(a, 0, 432000, -2.0f); audio(a); BLOCK(bed); BLOCK(bed); CHECK(LOUD() > 0); audio(a); CHECK(peak(0) == 0); tick(40); BLOCK(bed); BLOCK(bed); CHECK(LOUD() == 0);
      // Le jeu libère un ancien son qui porte le même numéro, puis son lecteur arrive en retard : le MP3 continue sans repartir du début (0.10.0, 22/12/2026).
      { static float want[60][256]; for (int pass = 0; pass < 2; pass++) {
          order(bank_play, 7, 0);
          for (int i = 0; i < 60; i++) {
              if (pass && i == 5) order(bank_free, 7, 0);
              if (pass && i > 50) audio(a);
              BLOCK(bed); if (!pass) memcpy(want[i], mixed[0], 1024); else CHECK(!memcmp(want[i], mixed[0], 1024));
          }
          order(bank_stop, 7, 0); tick(40); BLOCK(bed); BLOCK(bed); CHECK(LOUD() == 0); } }
      // Un ordre jamais arrêté finit seul.
      order(bank_make, 4, CARILLONS); order(bank_play, 7, 0); BLOCK(bed); BLOCK(bed); CHECK(LOUD() > 0); tick(9000); BLOCK(bed); BLOCK(bed); CHECK(LOUD() == 0); order(bank_stop, 7, 0);
      // Tampon absent ou groupe mono : rien. Sonnerie d'origine choisie : rien.
      order(bank_play, 7, 0); p32(bed + 0x7d0, 1); BLOCK(bed); CHECK(LOUD() == 0); p32(bed + 0x7d0, 2); p64(bed + 0x678, 0); BLOCK(bed); CHECK(LOUD() == 0); p64(bed + 0x678, (uintptr_t)mixed[1]);
      order(bank_play, 7, 0); emit(SELECT, 1, 0); BLOCK(bed); BLOCK(bed); CHECK(LOUD() == 0); order(bank_stop, 7, 0);
      // Sonneries du jeu : le mod retient ce qu'il a entendu et le rejoue quand le jeu reste muet (essai du 22/12/2026).
      { const uint32_t REVE = 0x1aac98d3, BIPS = 0x40cce513, RETRO = 0xa8503420; float early = 0, late = 0; int n = 0;
        #define NOW() ({ uint32_t t; memcpy(&t, mixer + 0x1548, 4); t; })
        #define LISTEN(blocks) do { rising = 1; rise_from = NOW(); for (int i = 0; i < (blocks); i++) { audio(a); CHECK(peak(0) > 0); BLOCK(bed); CHECK(LOUD() == 0); } rising = 0; } while (0)
        #define HUSH() do { order(bank_stop, 7, 0); tick(40); BLOCK(bed); BLOCK(bed); CHECK(LOUD() == 0); } while (0)
        emit(SELECT, 1, 0); tick(300);
        order(bank_make, 4, CARILLONS); order(bank_play, 7, 0); player(a, 0, 432000, -2.0f); LISTEN(712); HUSH(); // le jeu sonne : le mod se tait
        order(bank_play, 7, 0); for (int i = 0; i < 40; i++) { BLOCK(bed); CHECK(LOUD() == 0); } // il laisse sa chance au jeu
        for (int i = 0; i < 40; i++) BLOCK(bed);
        for (int i = 0; i < 300; i++) { BLOCK(bed); if (i == 50) early = LOUD(); if (i == 250) late = LOUD(); }
        CHECK(early > 0.01f && early < 0.2f && late > early * 1.25f && late < early * 1.45f && mixed[1][9] > STOCK);
        audio(a); CHECK(peak(0) == 0); Sleep(100); CHECK(strstr(said, "Carillons muette dans le jeu, rejouee par le mod")); HUSH(); // le lecteur en retard ne s'ajoute pas
        order(bank_play, 7, 0); BLOCK(bed); BLOCK(bed); CHECK(LOUD() > 0.01f); HUSH(); // panne connue : plus d'attente
        order(bank_play, 7, 0); BLOCK(bed); emit(SELECT, 0, 0); order(bank_stop, 7, 0); BLOCK(bed); BLOCK(bed); CHECK(LOUD() == 0); emit(SELECT, 1, 0);
        order(bank_make, 4, REVE); order(bank_play, 7, 0); for (int i = 0; i < 100; i++) { BLOCK(bed); CHECK(LOUD() == 0); } // jamais entendue : rien à rejouer
        player(a, 0, 1885090, 10.66f); audio(a); CHECK(slot(0)[9] == STOCK); HUSH();
        order(bank_make, 4, BIPS); order(bank_play, 7, 0); player(a, 0, 768000, 9.30f); LISTEN(200); HUSH(); // écoute courte : rejouée une fois, sans boucler
        order(bank_play, 7, 0); n = 0; for (int i = 0; i < 700; i++) { BLOCK(bed); n += LOUD() > 0; } CHECK(n >= 198 && n <= 203); HUSH();
        order(bank_make, 4, RETRO); order(bank_play, 7, 0); player(a, 0, 1728000, -2.0f); LISTEN(120); order(bank_play, 7, 0); LISTEN(60); HUSH(); // rechoisie pendant qu'elle sonne : la fin de l'ancienne n'est pas retenue
        order(bank_play, 7, 0); n = 0; for (int i = 0; i < 700; i++) { BLOCK(bed); n += LOUD() > 0; } CHECK(n >= 118 && n <= 123); HUSH(); }
      Sleep(100); CHECK(strstr(said, "sortie generale du jeu : 2 canaux") && strstr(said, "MP3 melange au son du jeu"));
      emit(SELECT, 11, 0); idle(); tick(300); }
    play_as(LUCIA); emit(SELECT, 11, 0); idle();
    tick(300); play_as(JASON); n = tone(a, 0); CHECK(n > 4390 && n < 4430);
    // Changer de personnage pendant une sonnerie ne coupe pas le morceau en cours ; la suivante prend le bon.
    play_as(LUCIA); n = tone(a, 0); CHECK(n > 4390 && n < 4430);
    tick(300); n = tone(a, 0); CHECK(n > 8780 && n < 8860);
    down(&h);
    // Ordre d'arrêt déjà pris par un autre mod : pas de MP3 sur ordre du jeu, il ne s'arrêterait plus. Le lecteur du jeu reste remplacé.
    #define RESTART() do { FreeLibrary(m); m = LoadLibraryA(argv[1]); CHECK(m); init = (void *)GetProcAddress(m, "vise_plugin_init"); down = (void *)GetProcAddress(m, "vise_plugin_shutdown"); said[0] = 0; CHECK(init(&h, &info) == VISE_OK); \
        for (int i = 0; i < 100 && !strstr(said, "Notification.mp3 charge"); i++) Sleep(50); CHECK(strstr(said, "Notification.mp3 charge")); play_as(JASON); } while (0)
    { static uint8_t bed[0x820]; static float mixed[2][256];
      p32(bed + 0x810, 0xc990c3a7); p32(bed + 0x7d0, 2); p64(bed + 0x670, (uintptr_t)mixed[0]); p64(bed + 0x678, (uintptr_t)mixed[1]);
      CHECK(WritePrivateProfileStringA("Audio", "PersonnaliseeJason", "1", ini));
      refuse_stop = 1; RESTART(); refuse_stop = 0;
      BLOCK(bed); order(bank_make, 4, 0x5f82227d); order(bank_play, 7, 0); for (int i = 0; i < 10; i++) { BLOCK(bed); CHECK(LOUD() == 0); }
      player(a, 0, 432000, -2.0f); audio(a); BLOCK(bed); BLOCK(bed); CHECK(LOUD() > 0);
      down(&h);
      // Sans MP3 de sonnerie, le son des messages marche quand même.
      CHECK(DeleteFileA(mp3) && DeleteFileA(other_mp3)); RESTART();
      int had = bank_plays; BLOCK(bed); order(bank_make, 3, 0x175d347a); order(bank_play, 7, 0); BLOCK(bed); CHECK(LOUD() > 0 && bank_plays == had);
      order(bank_make, 4, 0x5f82227d); order(bank_play, 7, 0); for (int i = 0; i < 1000; i++) BLOCK(bed); CHECK(LOUD() == 0 && bank_plays == had + 1);
      // Atlas Menu : les deux volumes, appliqués tout de suite et enregistrés sans rien perdre d'autre.
      wchar_t label[48], v[32]; const atlas_link *k;
      #define LINK() do { atlas_link_fn get = (atlas_link_fn)(void *)GetProcAddress(m, "atlas_link_v1"); k = get ? get() : NULL; CHECK(k && k->size == sizeof *k && k->rows == 2 && !k->busy()); } while (0)
      #define SAYS(i, en, text) (!k->row(i, en, label, v) && !wcscmp(v, text))
      LINK(); CHECK(!wcscmp(k->name[0], L"Sonneries") && !wcscmp(k->name[1], L"Ringtones"));
      CHECK(SAYS(0, 0, L"son du jeu") && !wcscmp(label, L"Volume de la sonnerie") && SAYS(0, 1, L"game sound") && !wcscmp(label, L"Ringtone volume")); // aucun MP3 de sonnerie
      CHECK(!k->turn(0, 1, 0) && SAYS(0, 0, L"son du jeu") && SAYS(1, 1, L"50 %") && !wcscmp(label, L"Message volume"));
      CHECK(!k->turn(1, -1, 0) && SAYS(1, 0, L"45 %") && !wcscmp(label, L"Volume des messages")); k->turn(1, 0, 0); k->turn(2, 1, 0); k->turn(-1, 1, 0); CHECK(SAYS(1, 0, L"45 %"));
      Sleep(1300); CHECK(GetPrivateProfileIntA("Audio", "NotificationVolume", 9, ini) == 45);
      down(&h); { atlas_link_fn get = (atlas_link_fn)(void *)GetProcAddress(m, "atlas_link_v1"); CHECK(!get()); }
      // Fichier du joueur : Volume=100, pas de NotificationVolume. Baisser la sonnerie ne doit pas baisser les messages au prochain lancement.
      CHECK(write_wav(mp3, 441) && WritePrivateProfileStringA("Audio", "Volume", "100", ini) && WritePrivateProfileStringA("Audio", "NotificationVolume", NULL, ini) && WritePrivateProfileStringA("Audio", "PersonnaliseeLucia", "1", ini));
      RESTART(); LINK(); CHECK(SAYS(0, 0, L"100 %") && SAYS(1, 0, L"100 %")); k->turn(0, 1, 0); CHECK(SAYS(0, 0, L"100 %"));
      float before = 0, after = 0; BLOCK(bed); order(bank_make, 3, 0x175d347a); order(bank_play, 7, 0);
      for (int i = 0; i < 900; i++) { if (i == 450) for (int n = 0; n < 10; n++) k->turn(1, -1, 1); BLOCK(bed); if (i > 380 && i < 450) before = fmaxf(before, LOUD()); if (i > 500 && i < 600) after = fmaxf(after, LOUD()); }
      CHECK(SAYS(1, 0, L"50 %") && before > 0.02f && fabsf(after / before - 0.5f) < 0.03f); for (int n = 0; n < 10; n++) k->turn(1, 1, 1);
      for (int n = 0; n < 8; n++) k->turn(0, -1, 1);
      CHECK(SAYS(0, 0, L"60 %") && SAYS(1, 0, L"100 %")); Sleep(1300);
      #define KEY(name) (int)GetPrivateProfileIntA("Audio", name, 999, ini)
      CHECK(KEY("Volume") == 60 && KEY("NotificationVolume") == 100 && KEY("FadeMs") == 3000 && KEY("Personnalisee") == 0 && KEY("PersonnaliseeJason") == 1 && KEY("PersonnaliseeLucia") == 1);
      for (int n = 0; n < 30; n++) k->turn(0, -1, 1);
      CHECK(SAYS(0, 0, L"0 %")); k->turn(0, 1, 0); down(&h); CHECK(KEY("Volume") == 5); // arrêt avant la seconde : enregistré quand même
      // Son des messages coupé par le joueur : ne rien écrire à sa place.
      CHECK(WritePrivateProfileStringA("Audio", "NotificationVolume", NULL, ini) && WritePrivateProfileStringA("Audio", "CustomNotifications", "0", ini));
      FreeLibrary(m); m = LoadLibraryA(argv[1]); CHECK(m); init = (void *)GetProcAddress(m, "vise_plugin_init"); down = (void *)GetProcAddress(m, "vise_plugin_shutdown"); said[0] = 0; CHECK(init(&h, &info) == VISE_OK);
      for (int i = 0; i < 100 && !strstr(said, "Jason.mp3 charge"); i++) Sleep(50);
      Sleep(100); LINK(); CHECK(SAYS(1, 0, L"son du jeu")); k->turn(1, 1, 0); k->turn(0, 1, 0); Sleep(1300); CHECK(KEY("Volume") == 10 && KEY("NotificationVolume") == 999); }
    down(&h);
    puts("OK"); return 0;
}
