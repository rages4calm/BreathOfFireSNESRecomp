/* Read dialogue aloud (M21, accessibility). Off by default.
 *
 * The text engine (docs/research/design-overlay.md §5): every character drawn passes $80:BA6E with its code in A
 * (main text, dictionary words, and names and numbers from the variable buffer), whatever the text speed; control
 * codes below $0E dispatch at $80:BA48 with X = code * 2: 02 new line, 04 wait for a button (end of a page), 01
 * end of the message. The hooks copy each page into a host buffer and never change the game. When a page is
 * complete (04 or 01) its plain text goes to a worker thread, which owns SAPI and speaks it, cutting off the page
 * before; the game thread never waits on speech.
 *
 * Characters (USA): $7F space, $81-$9A a-z, $C1-$DA A-Z, ASCII digits and punctuation, except that the font draws
 * '>' as '!', '<' as '.', ')' as an apostrophe, the apostrophe as ':' and '%' as ',' (checked against frames of
 * the prologue: "Wake up warrior>" is drawn "Wake up warrior!"). Unknown codes are left out (each is logged once).
 *
 * Translations (issue #6) draw their accented letters with codes of their own, so each has a table below, sent to
 * the voice as UTF-8. Every entry was identified from the translation's own font: the patch applied in memory, the
 * font read from VRAM (BG3 2bpp at $8000, tile pair per code from $81:8905/7) and each glyph rendered, then checked
 * against the words it spells in the patch's decoded messages and dictionary. Portuguese, Spanish and Italian keep
 * the USA letter codes and add accents; French redraws the whole lower case (its own codes, with the ligatures
 * "il", "li" and "ll" as one glyph each) and draws '.' with ','s code. In every translation '(' and '$' are the
 * opening and closing quotation marks, as in English.
 *
 * Options (files beside the game, like the other options; in-game rows too): tts.txt on/off, tts_rate.txt
 * slow/normal/fast/fastest, tts_voice.txt a voice token name or "default".
 *
 * Voices (issue #6): SAPI 5 lists only its own registry key (Speech\Voices\Tokens: the "Desktop" voices), while
 * the voices added in Windows Settings > Time & language > Speech are OneCore voices (Speech_OneCore\Voices\
 * Tokens). SAPI speaks with a OneCore token when it is given the token's full path (ISpObjectToken_SetId), so both
 * keys are listed; a token name in both (a OneCore voice copied into the SAPI key) is listed once. tts_voice.txt
 * holds the token's name, the last part of its path, so files written before both keys were listed still work.
 * With "default" and a translation running, the first voice of that translation's language is used when one is
 * installed (not written to the file).
 * Tests: BOF_TTS=on turns it on; BOF_TTS_LOG=<file> writes each page as a line; BOF_TTS_WAV=<file> sends the voice
 * to a WAV file instead of the speakers; BOF_TTS_VOICE=<token name> picks the voice for the run. Without BOF_TTS_WAV a log-only run creates no voice at all. */
#include "bof_tts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common_rtl.h"
#include "host_paths.h"
#include "snes_settings_menu.h"
#include "desktop/host_api.h"
#include "snes_overlay_draw.h"
#include "bof_hud.h"
#include "bof_lang.h"

#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sapi.h>
#endif

enum { kGlyphHook = 0x80BA6Eu, kCodeHook = 0x80BA48u, kLineCap = 1024, kQueue = 32, kMaxVoices = 64 };

static const char *const kRateNames[] = { "slow", "normal", "fast", "fastest" };
static const char *const kRateText[] = { "SLOW", "NORMAL", "FAST", "FASTEST" };
static const int kRateValue[] = { -3, 0, 3, 6 };
static const char *const kOnOff[] = { "off", "on" };
static const char *const kOnOffText[] = { "OFF", "ON" };

static int s_on, s_captions, s_rate = 1, s_voice;
static char s_caption[kLineCap];
static int s_caption_frame = -1;   /* s_voice: 0 = default, else index + 1 into s_voice_ids */
static char s_voice_ids[kMaxVoices][256];    /* full token path, for ISpObjectToken_SetId */
static const char *s_voice_names[kMaxVoices]; /* the last part of the path: what tts_voice.txt holds */
static unsigned s_voice_langs[kMaxVoices];    /* the token's first Language attribute (an LCID), 0 if none */
static char s_voice_labels[kMaxVoices + 1][64];
static const char *s_voice_choices[kMaxVoices + 1];
static int s_voice_count;
static char s_line[kLineCap];
static int s_len;
static unsigned char s_unknown_logged[256];

/* ---------------------------------------------------------------- character map */

typedef struct LangGlyph { unsigned char code; const char *text; } LangGlyph;
typedef struct LangMap {
    const char *lang;        /* BofLangCode() */
    int own_lower;           /* lower case is the translation's own: codes $41-$5A and $81-$9A not in the table are left out */
    const LangGlyph *glyphs;
    int count;
} LangMap;

static const LangGlyph kPtBr[] = {   /* Hexagon v1.1 */
    { 0x10, "\xC3\xA1" /* á */ }, { 0x11, "\xC3\xA9" /* é */ }, { 0x12, "\xC3\xAD" /* í */ }, { 0x13, "\xC3\xB3" /* ó */ },
    { 0x14, "\xC3\xBA" /* ú */ }, { 0x15, "\xC3\xAA" /* ê */ }, { 0x16, "\xC3\xA3" /* ã */ }, { 0x17, "\xC3\xB5" /* õ */ },
    { 0x18, "\xC3\xA7" /* ç */ }, { 0x19, "\xC3\x89" /* É */ }, { 0x1B, "\xC3\xB4" /* ô */ },
    { 0x24, "\"" }, { 0x28, "\"" },
};
static const LangGlyph kEs[] = {     /* Vegetal v1.3 */
    { 0x10, "\xC3\xA1" /* á */ }, { 0x11, "\xC3\xA9" /* é */ }, { 0x12, "\xC3\xAD" /* í */ }, { 0x13, "\xC3\xB3" /* ó */ },
    { 0x14, "\xC3\xBA" /* ú */ }, { 0x2B, "\xC3\xB1" /* ñ */ },
    { 0x24, "\"" }, { 0x28, "\"" },
};
static const LangGlyph kIt[] = {     /* Clomax v1.0, A and B (same font) */
    { 0x10, "\xC3\xA0" /* à */ }, { 0x11, "\xC3\xA8" /* è */ }, { 0x12, "\xC3\xA9" /* é */ }, { 0x13, "\xC3\xAC" /* ì */ },
    { 0x14, "\xC3\xB2" /* ò */ }, { 0x15, "\xC3\xB9" /* ù */ }, { 0x16, "\xC3\x88" /* È */ }, { 0x17, "..." },
    { 0x24, "\"" }, { 0x28, "\"" },
};
static const LangGlyph kFr[] = {     /* Terminus, both versions: lower case, ligatures, accents, and '.' at ','s code */
    { 0x42, "a" }, { 0x44, "e" }, { 0x4B, "\xC3\xA7" /* ç */ }, { 0x4D, "m" }, { 0x4E, "n" }, { 0x4F, "o" }, { 0x50, "p" },
    { 0x51, "q" }, { 0x52, "r" }, { 0x53, "s" }, { 0x54, "u" }, { 0x55, "v" }, { 0x56, "w" }, { 0x57, "c" }, { 0x58, "x" },
    { 0x59, "g" },
    { 0x81, "il" }, { 0x82, "b" }, { 0x83, "t" }, { 0x84, "d" }, { 0x85, "li" }, { 0x86, "f" }, { 0x87, "ll" }, { 0x88, "h" },
    { 0x89, "i" }, { 0x8A, "j" }, { 0x8B, "k" }, { 0x8C, "l" }, { 0x8D, "\xC3\xA9" /* é */ }, { 0x8E, "\xC3\xA8" /* è */ },
    { 0x8F, "\xC3\xAA" /* ê */ }, { 0x90, "\xC3\xA0" /* à */ }, { 0x91, "\xC3\xA2" /* â */ }, { 0x92, "\xC3\xB9" /* ù */ },
    { 0x93, "\xC3\xBB" /* û */ }, { 0x94, "\xC3\xAE" /* î */ }, { 0x95, "\xC3\xAF" /* ï */ }, { 0x96, "\xC3\xB4" /* ô */ },
    { 0x98, "e" }, { 0x99, "y" }, { 0x9A, "z" },
    { 0x2C, "." }, { 0x3B, "," }, { 0x24, "\"" }, { 0x28, "\"" },
};
static const LangGlyph kFrWotg[] = { /* Bad Company 2025 Rev.2: the original's letters, plus accents */
    { 0x6C, "\xC3\xA1" /* á */ }, { 0x6D, "\xC3\xA0" /* à */ }, { 0x6E, "\xC3\xA2" /* â */ }, { 0x6F, "\xC3\xA4" /* ä */ },
    { 0x70, "\xC3\xA9" /* é */ }, { 0x71, "\xC3\xA8" /* è */ }, { 0x72, "\xC3\xAA" /* ê */ }, { 0x73, "\xC3\xAB" /* ë */ },
    { 0x74, "\xC3\xAD" /* í */ }, { 0x75, "\xC3\xAC" /* ì */ }, { 0x76, "\xC3\xAE" /* î */ }, { 0x77, "\xC3\xAF" /* ï */ },
    { 0x78, "\xC3\xB3" /* ó */ }, { 0x79, "\xC3\xB2" /* ò */ }, { 0x7A, "\xC3\xB4" /* ô */ }, { 0x7B, "\xC3\xB6" /* ö */ },
    { 0x7C, "\xC3\xBA" /* ú */ }, { 0x7D, "\xC3\xB9" /* ù */ }, { 0x7E, "\xC3\xBB" /* û */ }, { 0x80, "\xC3\xBC" /* ü */ },
    { 0x9B, "\xC3\xA7" /* ç */ }, { 0xEC, "\xC3\xA1" /* á */ }, { 0xED, "\xC3\xA0" /* à */ },
};
#define LANG_MAP(code, own, t) { code, own, t, (int)(sizeof t / sizeof t[0]) }
static const LangMap kLangMaps[] = {
    LANG_MAP("pt-BR", 0, kPtBr), LANG_MAP("es", 0, kEs), LANG_MAP("fr", 1, kFr), LANG_MAP("fr-wotg", 0, kFrWotg),
    LANG_MAP("it", 0, kIt), LANG_MAP("it-b", 0, kIt),
};

static const char *s_map_lang;   /* the BofLangCode() the map was chosen for */
static const LangMap *s_map;     /* NULL: English */

static const LangMap *lang_map(void)
{
    const char *code = BofLangCode();
    if (code != s_map_lang) {
        s_map_lang = code;
        s_map = NULL;
        for (size_t i = 0; i < sizeof kLangMaps / sizeof kLangMaps[0]; i++)
            if (code && !strcmp(code, kLangMaps[i].lang)) s_map = &kLangMaps[i];
    }
    return s_map;
}

static int map_char(unsigned c)
{
    if (c == 0x7F) return ' ';
    if (c >= 0x81 && c <= 0x9A) return 'a' + (int)(c - 0x81);
    if (c >= 0xC1 && c <= 0xDA) return 'A' + (int)(c - 0xC1);
    switch (c) {
    case '>': return '!';
    case '<': return '.';
    case ')': return '\'';
    case '\'': return ':';   /* speaker labels: "Sara' No..." is drawn "Sara: No..." */
    case '%': return ',';
    case '(': case '$': return '"';   /* the opening and closing quotation marks */
    case '*': case '+': return ' ';   /* drawn as music notes (the Definitive script's songs) */
    default: break;
    }
    if (c >= 0x20 && c < 0x7F) return (int)c;
    return -1;
}

static int same_ci(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        const int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

static void put(int ch)
{
    if (ch == ' ' && (s_len == 0 || s_line[s_len - 1] == ' ')) return;
    if (s_len < kLineCap - 1) s_line[s_len++] = (char)ch;
}

static void put_text(const char *t)
{
    const size_t n = strlen(t);
    if (s_len + n < kLineCap) { memcpy(s_line + s_len, t, n); s_len += (int)n; }
}

/* One glyph: the translation's own table first, then the USA map. Returns 0 when the code is not known. */
static int put_glyph(unsigned c)
{
    const LangMap *m = lang_map();
    if (m) {
        for (int i = 0; i < m->count; i++) if (m->glyphs[i].code == c) { put_text(m->glyphs[i].text); return 1; }
        if (m->own_lower && ((c >= 0x41 && c <= 0x5A) || (c >= 0x81 && c <= 0x9A))) return 0;
    }
    const int ch = map_char(c);
    if (ch < 0) return 0;
    put(ch);
    return 1;
}

/* The caption font is ASCII: accented letters (UTF-8 C3 xx, Latin-1 U+00C0-U+00FF) are drawn as their base letter. */
static void caption_fold(char *dst, const char *src, size_t cap)
{
    static const char kBase[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && n + 1 < cap; p++) {
        if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) { dst[n++] = kBase[p[1] - 0x80]; p++; }
        else if (*p >= 0x80) { while ((p[1] & 0xC0) == 0x80) p++; dst[n++] = '?'; }
        else dst[n++] = (char)*p;
    }
    dst[n] = 0;
}

/* ---------------------------------------------------------------- worker */

#ifdef _WIN32
/* SPDFID_WaveFormatEx ({C31ADBAE-527F-4ff5-A230-F62BB61FF70C}, SpeechAudioFormatGUIDWave in sapi.h): declared by
 * sapi.h but not in sapi.lib for this toolchain. */
static const GUID kWaveFormatExId = { 0xC31ADBAE, 0x527F, 0x4FF5, { 0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C } };

static CRITICAL_SECTION s_lock;
static HANDLE s_wake, s_thread;
static char s_queue[kQueue][kLineCap];
static int s_head, s_tail;
static volatile LONG s_quit, s_settings_gen;
static char s_log_path[1024], s_wav_path[1024];

static void apply_voice(ISpVoice *v)
{
    if (s_voice <= 0 || s_voice > s_voice_count) { ISpVoice_SetVoice(v, NULL); return; }
    WCHAR id[256];
    MultiByteToWideChar(CP_UTF8, 0, s_voice_ids[s_voice - 1], -1, id, 256);
    ISpObjectToken *token = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_SpObjectToken, NULL, CLSCTX_ALL, &IID_ISpObjectToken, (void **)&token))) {
        if (SUCCEEDED(ISpObjectToken_SetId(token, NULL, id, FALSE))) ISpVoice_SetVoice(v, token);
        ISpObjectToken_Release(token);
    }
}

static DWORD WINAPI worker(LPVOID arg)
{
    (void)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    ISpVoice *voice = NULL;
    ISpStream *stream = NULL;
    const int to_wav = s_wav_path[0] != 0, log_only = s_log_path[0] && !to_wav;
    if (!log_only && SUCCEEDED(CoCreateInstance(&CLSID_SpVoice, NULL, CLSCTX_ALL, &IID_ISpVoice, (void **)&voice)) && to_wav) {
        WAVEFORMATEX wfx = { WAVE_FORMAT_PCM, 1, 22050, 44100, 2, 16, 0 };
        WCHAR wpath[1024];
        MultiByteToWideChar(CP_UTF8, 0, s_wav_path, -1, wpath, 1024);
        if (SUCCEEDED(CoCreateInstance(&CLSID_SpStream, NULL, CLSCTX_ALL, &IID_ISpStream, (void **)&stream)) &&
            SUCCEEDED(ISpStream_BindToFile(stream, wpath, SPFM_CREATE_ALWAYS, &kWaveFormatExId, &wfx, 0)))
            ISpVoice_SetOutput(voice, (IUnknown *)stream, TRUE);
        else {
            fprintf(stderr, "[tts] cannot open %s for the voice; not speaking\n", s_wav_path);
            if (stream) { ISpStream_Release(stream); stream = NULL; }
            ISpVoice_Release(voice); voice = NULL;
        }
    }
    if (!log_only && !voice) fprintf(stderr, "[tts] no SAPI voice; dialogue is not read aloud\n");
    LONG gen = -1;
    char page[kLineCap];
    while (!s_quit) {
        WaitForSingleObject(s_wake, INFINITE);
        for (;;) {
            EnterCriticalSection(&s_lock);
            const int have = s_head != s_tail;
            if (have) { memcpy(page, s_queue[s_tail], kLineCap); s_tail = (s_tail + 1) % kQueue; }
            LeaveCriticalSection(&s_lock);
            if (!have) break;
            if (s_log_path[0]) {
                FILE *f = fopen(s_log_path, "ab");
                if (f) { fprintf(f, "%s\n", page); fclose(f); }
            }
            if (!voice) continue;
            if (gen != s_settings_gen) { gen = s_settings_gen; ISpVoice_SetRate(voice, kRateValue[s_rate]); apply_voice(voice); }
            WCHAR w[kLineCap];
            MultiByteToWideChar(CP_UTF8, 0, page, -1, w, kLineCap);
            /* WAV: every page in full, one after another. Speakers: the newest page cuts off the one before. */
            ISpVoice_Speak(voice, w, to_wav ? SPF_IS_NOT_XML : SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, NULL);
        }
    }
    if (voice) {
        if (!to_wav) ISpVoice_Speak(voice, L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, NULL);
        ISpVoice_Release(voice);
    }
    if (stream) { ISpStream_Close(stream); ISpStream_Release(stream); }
    CoUninitialize();
    return 0;
}

static void start_worker(void)
{
    if (s_thread) return;
    InitializeCriticalSection(&s_lock);
    s_wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    s_thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
}

static void enqueue(const char *text)
{
    if (!s_thread) start_worker();
    EnterCriticalSection(&s_lock);
    snprintf(s_queue[s_head], kLineCap, "%s", text);
    s_head = (s_head + 1) % kQueue;
    if (s_head == s_tail) s_tail = (s_tail + 1) % kQueue;   /* full: drop the oldest */
    LeaveCriticalSection(&s_lock);
    SetEvent(s_wake);
}

/* Latin-1 letters with marks, folded to plain capitals for the menu font (A-Z, digits, punctuation). */
static char fold_upper(unsigned c)
{
    static const char kLatin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsAAAAAAACEEEEIIIIDNOOOOO/OUUUUYTY";
    if (c >= 0xC0) c = (unsigned char)kLatin1[c - 0xC0];
    if (c >= 'a' && c <= 'z') c -= 32;
    return c >= 32 && c <= 90 ? (char)c : c >= 0x80 ? '?' : ' ';
}

/* "Maria" + "Portuguese (Brazil)" -> "MARIA (PORTUGUESE, BRAZIL)". */
static void make_label(char *out, size_t cap, const WCHAR *name, const WCHAR *lang)
{
    WCHAR w[160];
    if (lang[0]) {
        WCHAR l[96];
        size_t k = 0;
        for (const WCHAR *p = lang; *p && k < 95; p++) {
            if (p[0] == ' ' && p[1] == '(') { l[k++] = ','; continue; }
            if (*p == '(' || *p == ')') continue;
            l[k++] = *p;
        }
        l[k] = 0;
        _snwprintf(w, 160, L"%ls (%ls)", name, l);
    } else
        _snwprintf(w, 160, L"%ls", name);
    w[159] = 0;
    size_t k = 0;
    for (const WCHAR *p = w; *p && k < cap - 1; p++) out[k++] = fold_upper(*p <= 0xFF ? *p : 0x80);
    out[k] = 0;
}

/* One key of voice tokens: `root` is the path SetId takes, `sub` the same key under HKEY_LOCAL_MACHINE. */
static void enumerate_key(const char *root, const char *sub)
{
    HKEY key;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, sub, 0, KEY_READ, &key) != ERROR_SUCCESS) return;
    for (DWORD i = 0; s_voice_count < kMaxVoices; i++) {
        char name[128];
        DWORD n = sizeof name;
        if (RegEnumKeyExA(key, i, name, &n, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        int seen = 0;
        for (int j = 0; j < s_voice_count && !seen; j++) seen = same_ci(s_voice_names[j], name);
        if (seen) continue;
        /* The token's description is "Microsoft Maria - Portuguese (Brazil)"; Attributes\Name is "Microsoft Maria". */
        WCHAR desc[160] = L"", attr_name[96] = L"", lang[32] = L"", wname[128];
        MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 128);
        DWORD dn = sizeof desc;
        RegGetValueW(key, wname, NULL, RRF_RT_REG_SZ, NULL, desc, &dn);
        WCHAR attrs[160];
        _snwprintf(attrs, 160, L"%ls\\Attributes", wname);
        attrs[159] = 0;
        dn = sizeof attr_name;
        RegGetValueW(key, attrs, L"Name", RRF_RT_REG_SZ, NULL, attr_name, &dn);
        dn = sizeof lang;
        RegGetValueW(key, attrs, L"Language", RRF_RT_REG_SZ, NULL, lang, &dn);   /* hex LCIDs: "416", "409;9" */
        const WCHAR *dash = wcsstr(desc, L" - ");
        WCHAR shown[96];
        if (attr_name[0]) _snwprintf(shown, 96, L"%ls", attr_name);
        else if (dash) _snwprintf(shown, 96, L"%.*ls", (int)(dash - desc), desc);
        else _snwprintf(shown, 96, L"%ls", desc[0] ? desc : wname);
        shown[95] = 0;
        const WCHAR *nm = wcsncmp(shown, L"Microsoft ", 10) ? shown : shown + 10;

        const int v = s_voice_count;
        snprintf(s_voice_ids[v], sizeof s_voice_ids[0], "%s\\%s", root, name);
        s_voice_names[v] = strrchr(s_voice_ids[v], '\\') + 1;
        s_voice_langs[v] = (unsigned)wcstoul(lang, NULL, 16);
        make_label(s_voice_labels[v + 1], sizeof s_voice_labels[0], nm, dash ? dash + 3 : L"");
        s_voice_count++;
    }
    RegCloseKey(key);
}

static void enumerate_voices(void)
{
    enumerate_key("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices\\Tokens", "SOFTWARE\\Microsoft\\Speech\\Voices\\Tokens");
    enumerate_key("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens",
                  "SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens");
}

/* With "default" and a translation running: the first voice of that language, the exact region first. */
static int voice_for_language(const char *code)
{
    static const struct { const char *code; unsigned lcid; } kLcid[] = {
        { "pt-BR", 0x416 }, { "fr", 0x40C }, { "fr-wotg", 0x40C }, { "it", 0x410 }, { "it-b", 0x410 }, { "es", 0x40A },
    };
    unsigned lcid = 0;
    for (size_t i = 0; i < sizeof kLcid / sizeof kLcid[0]; i++) if (!strcmp(code, kLcid[i].code)) lcid = kLcid[i].lcid;
    if (!lcid) return 0;
    for (int i = 0; i < s_voice_count; i++) if (s_voice_langs[i] == lcid) return i + 1;
    for (int i = 0; i < s_voice_count; i++) if ((s_voice_langs[i] & 0x3FF) == (lcid & 0x3FF)) return i + 1;
    return 0;
}
#else
static void enqueue(const char *text) { (void)text; }
static void enumerate_voices(void) {}
static int voice_for_language(const char *code) { (void)code; return 0; }
#endif

/* ---------------------------------------------------------------- hooks */

static void flush_page(void)
{
    while (s_len && s_line[s_len - 1] == ' ') s_len--;
    s_line[s_len] = 0;
    if (s_len && s_on) enqueue(s_line);
    if (s_len && s_captions) { caption_fold(s_caption, s_line, sizeof s_caption); s_caption_frame = snes_frame_counter;
        if (getenv("BOF_HUD_LOG")) fprintf(stderr, "[tts] caption at frame %d: %s\n", snes_frame_counter, s_caption); }
    s_len = 0;
}

/* The engine runs a mod_hook once per execution of its instruction, so every call is one glyph or code. */
uint32 BofTtsGlyph(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!(s_on || s_captions) || !snesrecomp_host_frame_is_live()) return 0;
    const unsigned c = cpu->A & 0xFF;
    if (!put_glyph(c) && !s_unknown_logged[c]) { s_unknown_logged[c] = 1; fprintf(stderr, "[tts] character code %02X is not mapped; left out\n", c); }
    return 0;
}

uint32 BofTtsCode(CpuState *cpu, uint32 pc24)
{
    (void)pc24;
    if (!(s_on || s_captions) || !snesrecomp_host_frame_is_live()) return 0;
    switch ((cpu->X & 0xFF) >> 1) {
    case 0x02: put(' '); break;                 /* new line */
    case 0x01: case 0x04: flush_page(); break;  /* end of message, end of page */
    default: break;
    }
    return 0;
}

/* ---------------------------------------------------------------- captions (HUD, src/bof_hud.c) */

/* The last complete page, word-wrapped at 30 characters, in a box at the top of the picture: shown for 2 s plus
 * 1/15 s a character of emulated time, or until the next page. */
int BofTtsCaptionDraw(uint32_t *px, int stride, int w, int h)
{
    if (!s_captions || s_caption_frame < 0 || !BofHudPictureVisible()) return 0;
    const int len = (int)strlen(s_caption), age = snes_frame_counter - s_caption_frame;
    if (age < 0 || age > 120 + 4 * len) return 0;
    enum { kCols = 30, kRows = 5 };
    char lines[kRows][kCols + 1];
    int n = 0;
    const char *p = s_caption;
    while (*p && n < kRows) {
        while (*p == ' ') p++;
        int take = (int)strlen(p);
        if (take > kCols) { take = kCols; while (take > 0 && p[take] != ' ') take--; if (!take) take = kCols; }
        for (int i = 0; i < take; i++) {
            char c = p[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - 32);
            if (c < 32 || c > 90) c = ' ';
            lines[n][i] = c;
        }
        lines[n][take] = 0;
        n++;
        p += take;
    }
    if (!n) return 0;
    const int bw = 16 * kCols + 16, bh = 20 * n + 12, x = (w - bw) / 2, y = 16;
    snes_ovl_fill_rect(px, stride, h, x, y, bw, bh, 0xD0000000u);
    snes_ovl_stroke_rect(px, stride, h, x, y, bw, bh, 0xFFC8D0E0u);
    for (int i = 0; i < n; i++) snes_ovl_draw_text(px, stride, h, x + 8, y + 8 + 20 * i, lines[i], 0xFFFFFFFFu, 2);
    return 1;
}

/* ---------------------------------------------------------------- options */

static void write_word(const char *file, const char *word)
{
    char path[1024];
    if (!snesrecomp_exe_dir_path(file, path, sizeof path)) return;
    FILE *f = fopen(path, "wb");
    if (f) { fprintf(f, "%s\n", word); fclose(f); }
}
static int read_word(const char *file, char *out, size_t cap)
{
    char path[1024];
    out[0] = 0;
    if (!snesrecomp_exe_dir_path(file, path, sizeof path)) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char fmt[16];
    snprintf(fmt, sizeof fmt, "%%%ds", (int)cap - 1);
    const int ok = fscanf(f, fmt, out) == 1;
    fclose(f);
    return ok;
}

static void arm(int on)
{
    if (!snes_mod_hook_arm(kGlyphHook, on != 0) || !snes_mod_hook_arm(kCodeHook, on != 0))
        fprintf(stderr, "[tts] no mod_hook at $80BA6E/$80BA48 in this build; dialogue cannot be read aloud\n");
    s_len = 0;
}

static void settings_changed(void)
{
#ifdef _WIN32
    InterlockedIncrement(&s_settings_gen);
#endif
}

static int on_get(void *ud) { (void)ud; return s_on; }
static void on_set(void *ud, int v) { (void)ud; s_on = v != 0; write_word("tts.txt", kOnOff[s_on]); arm(s_on || s_captions); }
static int cap_get(void *ud) { (void)ud; return s_captions; }
static void cap_set(void *ud, int v)
{
    (void)ud;
    s_captions = v != 0;
    write_word("tts_captions.txt", kOnOff[s_captions]);
    if (!s_captions) s_caption_frame = -1;
    arm(s_on || s_captions);
}
static int rate_get(void *ud) { (void)ud; return s_rate; }
static void rate_set(void *ud, int v) { (void)ud; if (v < 0 || v > 3) return; s_rate = v; write_word("tts_rate.txt", kRateNames[v]); settings_changed(); }
static int voice_get(void *ud) { (void)ud; return s_voice; }
static void voice_set(void *ud, int v)
{
    (void)ud;
    if (v < 0 || v > s_voice_count) return;
    s_voice = v;
    write_word("tts_voice.txt", v ? s_voice_names[v - 1] : "default");
    settings_changed();
}
static int off_dimmed(void *ud) { (void)ud; return !s_on; }

void BofTtsOnMachineReady(void)
{
    char word[256];
    if (read_word("tts.txt", word, sizeof word)) s_on = !strcmp(word, "on");
    if (read_word("tts_captions.txt", word, sizeof word)) s_captions = !strcmp(word, "on");
    if (read_word("tts_rate.txt", word, sizeof word))
        for (int i = 0; i < 4; i++) if (!strcmp(word, kRateNames[i])) s_rate = i;
    const char *e;
    enumerate_voices();
    snprintf(s_voice_labels[0], sizeof s_voice_labels[0], "DEFAULT");
    for (int i = 0; i <= s_voice_count; i++) s_voice_choices[i] = s_voice_labels[i];
    /* A token name (any file so far), or a full token path. */
    const int saved = read_word("tts_voice.txt", word, sizeof word);
    if (saved)
        for (int i = 0; i < s_voice_count && !s_voice; i++)
            if (same_ci(word, s_voice_names[i]) || same_ci(word, s_voice_ids[i])) s_voice = i + 1;
    if (!s_voice && (!saved || !strcmp(word, "default"))) s_voice = voice_for_language(BofLangCode());
    e = getenv("BOF_TTS_VOICE");   /* tests: a token name */
    if (e)
        for (int i = 0; i < s_voice_count; i++) if (same_ci(e, s_voice_names[i])) s_voice = i + 1;
    e = getenv("BOF_TTS");
    if (e) s_on = !strcmp(e, "on");
    e = getenv("BOF_TTS_RATE");
    if (e) for (int i = 0; i < 4; i++) if (!strcmp(e, kRateNames[i])) s_rate = i;
#ifdef _WIN32
    e = getenv("BOF_TTS_LOG");
    if (e) snprintf(s_log_path, sizeof s_log_path, "%s", e);
    e = getenv("BOF_TTS_WAV");
    if (e) snprintf(s_wav_path, sizeof s_wav_path, "%s", e);
#endif
    e = getenv("BOF_TTS_CAPTIONS");
    if (e) s_captions = !strcmp(e, "on");
    if (s_on || s_captions) arm(1);

    SnesSettingItem it;
#ifdef _WIN32   /* the voices are Windows' own */
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "READ DIALOGUE ALOUD";
    it.choices = kOnOffText;
    it.count = 2;
    it.get = on_get;
    it.set = on_set;
    it.help = "Reads each page of dialogue aloud with a Windows voice when the page is complete. Applies at once.";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "SPEECH RATE";
    it.choices = kRateText;
    it.count = 4;
    it.get = rate_get;
    it.set = rate_set;
    it.indent = 1;
    it.dimmed = off_dimmed;
    it.help = "How fast the voice reads.";
    snes_settings_menu_add(&it);
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "VOICE";
    it.choices = s_voice_choices;
    it.count = s_voice_count + 1;
    it.get = voice_get;
    it.set = voice_set;
    it.indent = 1;
    it.dimmed = off_dimmed;
    it.help = "The Windows voices installed on this computer, including those added in Windows Settings > Speech. "
              "Default: the one chosen in Windows' speech settings, or a voice of the translation's language.";
    snes_settings_menu_add(&it);
#else
    (void)on_get; (void)on_set; (void)rate_get; (void)rate_set; (void)voice_get; (void)voice_set; (void)off_dimmed; (void)kRateText;
#endif
    memset(&it, 0, sizeof it);
    it.kind = kSnesSetting_Choice;
    it.label = "DIALOGUE CAPTIONS";
    it.choices = kOnOffText;
    it.count = 2;
    it.get = cap_get;
    it.set = cap_set;
    it.help = "Shows each completed page of dialogue again in large plain letters at the top of the picture, with or "
              "without the voice. Applies at once.";
    snes_settings_menu_add(&it);
}

void BofTtsOnShutdown(void)
{
#ifdef _WIN32
    if (!s_thread) return;
    s_quit = 1;
    SetEvent(s_wake);
    WaitForSingleObject(s_thread, 5000);
    CloseHandle(s_thread);
    s_thread = NULL;
#endif
}
