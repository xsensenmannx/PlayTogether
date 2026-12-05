/*
 * Play Together - Einstiegspunkt und Oberflaeche.
 *
 * Aufbau:
 *   Hostliste -> Pairing (PIN) -> Stream
 *   PSN-Geraeteliste -> PS5 fuer Internet-Remote-Play markieren
 *   Einstellungen -> Aufloesung, Bildrate, Bitrate, Lautstaerke, Account-ID
 *
 * LAN bleibt der erste Weg (Pairing und Einrichtung). Fuer Internet-
 * Verbindungen wird derselbe Host ueber PSN/Holepunch angesprochen.
 */

#include "app.h"
#include "log.h"
#include "ui.h"
#include "storage.h"
#include "video.h"
#include "audio.h"
#include "backend.h"
#include "psn.h"
#include "join.h"
#include "minion.h"
#include "camera.h"
#include "qr.h"
#include "discovery.h"

#include <pthread.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static RpVideoOut g_video;
static RpAudio g_audio;
static RpStorage g_storage;
static RpBackend g_backend;
static RpPairing g_pairing;
static RpPsnBrowser g_psn_browser;
static RpJoinClient g_join;
static RpMinion g_minion;
static RpDiscovery g_discovery;

static int g_pad = -1;
static int g_user = -1;
static OrbisPadData g_pad_data;
static uint32_t g_pad_previous = 0;
static bool g_pad_present = false;

enum Screen
{
    SCREEN_HOME = 0,
    SCREEN_HOSTS,
    SCREEN_SETTINGS,
    SCREEN_PSN,
    SCREEN_PSN_CHECK,
    SCREEN_PAIRING,
    SCREEN_LAN_FALLBACK,
    SCREEN_STREAM,
    SCREEN_MESSAGE,
    SCREEN_WAKE,
    SCREEN_JOIN_SETUP,
    SCREEN_JOIN_NEARBY,
    SCREEN_JOIN_QR,
    SCREEN_JOIN,
    SCREEN_GAMES
};

enum MessageAction
{
    MESSAGE_INFO = 0,
    MESSAGE_DELETE_HOST,
    MESSAGE_CLOSE_GAME
};

#define LAN_FALLBACK_DELAY_MS 2000

enum KeypadAction
{
    KEYPAD_NONE = 0,
    KEYPAD_HOST_ADDRESS,
    KEYPAD_PAIR_PIN,
    KEYPAD_LOGIN_PIN,
    KEYPAD_ACCOUNT,
    KEYPAD_JOIN_ADDRESS,
    KEYPAD_JOIN_NAME,
    KEYPAD_JOIN_CODE
};

struct Keypad
{
    bool active;
    int action;
    char title[64];
    const char *keys;
    int columns;
    int max_length;
    char buffer[224];
    int length;
    int selected;
};

struct Message
{
    char title[64];
    char line1[160];
    char line2[160];
    char hint[160];
    bool error;
    int action;
    int host_index;
    uint32_t app_id;
    int return_screen;
};

static Screen g_screen = SCREEN_HOME;
static bool g_running = true;
static int g_home_selected = 0;
static int g_host_selected = 0;
static int g_join_selected = 0;
static int g_nearby_selected = 0;
static int g_nearby_scroll = 0;
static char g_nearby_key[72];
static char g_join_notice[192];
static int g_psn_selected = 0;
static int g_psn_check_host = -1;
static RpPsnPreflight g_psn_check;
static bool g_stream_remote = false;
static int g_stream_host = -1;
static bool g_stream_fallback = false;
static uint32_t g_stream_fallback_time = 0;
static int g_fallback_host = -1;
static char g_fallback_reason[192];
static uint32_t g_fallback_time = 0;
static Keypad g_keypad;
static Message g_message;

static char g_pair_address[64];
static char g_pair_pin[16];
static bool g_pairing_handled = false;

static uint8_t *g_frame_buffer = 0;
static bool g_have_frame = false;
static bool g_join_leaving = false;
static uint32_t g_join_leave_time = 0;
static int g_join_light_player = -1;
static int g_wake_host = 0;
static uint32_t g_wake_time = 0;
static int g_fps = 0;
static uint32_t g_fps_time = 0;
static int g_fps_counter = 0;

static int g_games_host = -1;
static int g_games_selected = 0;
static int g_games_scroll = 0;
static int g_games_last_state = RpMinion::IDLE;
static char g_games_notice[224];
static bool g_games_notice_error = false;
static uint32_t g_games_notice_time = 0;
static uint32_t g_games_repeat_time = 0;

/* QR-Import: Vorschau, Status und die zuletzt erkannte Adresse. */
static constexpr int QR_PREVIEW_WIDTH = 48;
static constexpr int QR_PREVIEW_HEIGHT = 30;
static uint8_t g_qr_preview[QR_PREVIEW_WIDTH * QR_PREVIEW_HEIGHT];
static bool g_qr_preview_valid = false;
static bool g_qr_camera_ready = false;
static bool g_qr_status_error = false;
static char g_qr_status[192];
static char g_qr_notice[192];
static uint32_t g_qr_notice_time = 0;
static uint32_t g_qr_next_update = 0;
static uint32_t g_qr_next_scan = 0;

static void message_show(const char *title, const char *line1, const char *line2,
                         const char *hint, bool error, int action);
static void start_join();
static void open_games();

static const char *DIGITS = "0123456789";
static const char *ADDRESS_KEYS = "0123456789.:";
/* Klein- und Grossbuchstaben, damit DNS-Namen und komplette Join-Links
 * genau so eingegeben werden koennen, wie der Host sie anzeigt. */
static const char *JOIN_ADDRESS_KEYS =
    "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-:/#?=&_%@";
static const char *ACCOUNT_KEYS =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
static const char *JOIN_NAME_KEYS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static const char *JOIN_CODE_KEYS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

static void draw_spinner(RpCanvas &canvas, int center_x, int center_y, int radius, uint32_t time_ms)
{
    float angle = (float)(time_ms % 1200) / 1200.0f * 6.2831853f;
    for (int dot = 0; dot < 8; dot++)
    {
        float a = angle + dot * 0.785398f;
        int x = center_x + (int)(cosf(a) * radius) - 5;
        int y = center_y + (int)(sinf(a) * radius) - 5;
        int alpha = 40 + dot * 25;
        RpColor color = { (unsigned char)(43 + alpha / 4), (unsigned char)(112 + alpha / 2),
                          (unsigned char)(224) };
        canvas.rect(x, y, 10, 10, color);
    }
}

/* ------------------------------------------------------------------------- */
/* Controller                                                                */
/* ------------------------------------------------------------------------- */

static void pad_start()
{
    if (sceUserServiceInitialize(0) < 0)
        return;
    if (sceUserServiceGetInitialUser(&g_user) < 0)
        return;
    scePadInit();
    g_pad = scePadOpen(g_user, 0, 0, 0);
    g_pad_present = g_pad >= 0;
}

static bool pad_pressed(uint32_t button)
{
    return (g_pad_data.buttons & button) && !(g_pad_previous & button);
}

static void pad_poll()
{
    g_pad_previous = g_pad_data.buttons;
    memset(&g_pad_data, 0, sizeof(g_pad_data));
    if (g_pad < 0)
    {
        g_pad_present = false;
        return;
    }
    if (scePadReadState(g_pad, &g_pad_data) != 0)
    {
        g_pad_present = false;
        g_pad_data.buttons = 0;
        return;
    }
    g_pad_present = true;
}

/* ------------------------------------------------------------------------- */
/* Keypad                                                                    */
/* ------------------------------------------------------------------------- */

static void keypad_open(int action, const char *title, const char *keys, int columns,
                        int max_length, const char *initial)
{
    memset(&g_keypad, 0, sizeof(g_keypad));
    g_keypad.active = true;
    g_keypad.action = action;
    rp_copy(g_keypad.title, sizeof(g_keypad.title), title);
    g_keypad.keys = keys;
    g_keypad.columns = columns > 0 ? columns : 4;
    g_keypad.max_length = max_length > 0 ? max_length : 8;
    if (initial)
        rp_copy(g_keypad.buffer, sizeof(g_keypad.buffer), initial);
    g_keypad.length = (int)strlen(g_keypad.buffer);
    g_keypad.selected = 0;
}

static void keypad_close()
{
    g_keypad.active = false;
}

static void start_pairing(const char *address, const char *pin)
{
    char error[256];
    g_pairing_handled = false;
    if (!g_pairing.begin(address, pin, g_storage.settings.account_id_b64, error, sizeof(error)))
    {
        message_show("PAIRING NICHT GESTARTET", error,
                     "PSN-Account-ID und PS5-IP in den Einstellungen pruefen.",
                     "Die Account-ID ist die Base64-ID aus chiaki-ng, nicht der Online-Name.",
                     true, MESSAGE_INFO);
        return;
    }
    rp_log_write("app", "pairing started: %s", address);
    g_screen = SCREEN_PAIRING;
}

static void keypad_commit()
{
    int action = g_keypad.action;
    char value[224];
    rp_copy(value, sizeof(value), g_keypad.buffer);

    if (action == KEYPAD_HOST_ADDRESS)
    {
        if (!value[0])
            return;
        rp_copy(g_pair_address, sizeof(g_pair_address), value);
        keypad_close();
        keypad_open(KEYPAD_PAIR_PIN, "PIN VON DER PS5", DIGITS, 5, 8, 0);
        return;
    }
    if (action == KEYPAD_PAIR_PIN)
    {
        if (!value[0])
            return;
        rp_copy(g_pair_pin, sizeof(g_pair_pin), value);
        keypad_close();
        start_pairing(g_pair_address, g_pair_pin);
        return;
    }
    if (action == KEYPAD_LOGIN_PIN)
    {
        if (value[0])
            g_backend.set_login_pin(value);
        keypad_close();
        return;
    }
    if (action == KEYPAD_ACCOUNT)
    {
        rp_copy(g_storage.settings.account_id_b64, sizeof(g_storage.settings.account_id_b64), value);
        g_storage.save_settings();
        keypad_close();
        return;
    }
    if (action == KEYPAD_JOIN_ADDRESS)
    {
        rp_copy(g_storage.settings.join_address, sizeof(g_storage.settings.join_address), value);
        g_storage.save_settings();
        keypad_close();
        return;
    }
    if (action == KEYPAD_JOIN_NAME)
    {
        rp_copy(g_storage.settings.join_name, sizeof(g_storage.settings.join_name), value);
        g_storage.save_settings();
        keypad_close();
        return;
    }
    if (action == KEYPAD_JOIN_CODE)
    {
        rp_copy(g_storage.settings.join_code, sizeof(g_storage.settings.join_code), value);
        g_storage.save_settings();
        keypad_close();
        start_join();
        return;
    }
    keypad_close();
}

static void keypad_input()
{
    int key_count = (int)strlen(g_keypad.keys);
    int total = key_count + 2;

    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        keypad_close();
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_LEFT))
    {
        if (g_keypad.selected > 0)
            g_keypad.selected--;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_RIGHT))
    {
        if (g_keypad.selected + 1 < total)
            g_keypad.selected++;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_UP))
    {
        if (g_keypad.selected >= g_keypad.columns)
            g_keypad.selected -= g_keypad.columns;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_DOWN))
    {
        if (g_keypad.selected + g_keypad.columns < total)
            g_keypad.selected += g_keypad.columns;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_SQUARE))
    {
        if (g_keypad.length > 0)
            g_keypad.buffer[--g_keypad.length] = 0;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_OPTIONS))
    {
        keypad_commit();
        return;
    }
    if (!pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        return;

    if (g_keypad.selected < key_count)
    {
        if (g_keypad.length < g_keypad.max_length && g_keypad.length < (int)sizeof(g_keypad.buffer) - 1)
        {
            g_keypad.buffer[g_keypad.length++] = g_keypad.keys[g_keypad.selected];
            g_keypad.buffer[g_keypad.length] = 0;
        }
    }
    else if (g_keypad.selected == key_count)
    {
        if (g_keypad.length > 0)
            g_keypad.buffer[--g_keypad.length] = 0;
    }
    else
    {
        keypad_commit();
    }
}

static void draw_keypad(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_text(canvas, 90, 54, 4.4f, RP_WHITE, g_keypad.title);
    rp_text(canvas, 92, 118, 2.1f, RP_MUTED,
            "DPAD: AUSWAHL   X: ZEICHEN   QUADRAT: LOESCHEN   OPTIONEN: FERTIG");

    canvas.rect(120, 170, 1680, 86, RP_CARD);
    rp_text_tail(canvas, 150, 195, 1640, 3.2f, RP_WHITE,
                 g_keypad.buffer[0] ? g_keypad.buffer : "_");

    int key_count = (int)strlen(g_keypad.keys);
    int total = key_count + 2;
    int columns = g_keypad.columns;
    int cell_width = 150;
    if (columns <= 4)
        cell_width = 190;
    else if (columns <= 5)
        cell_width = 170;
    else
        cell_width = 168;
    int cell_height = columns >= 8 ? 62 : 74;
    int grid_width = columns * cell_width;
    int start_x = (RP_UI_WIDTH - grid_width) / 2;
    int start_y = 290;

    for (int index = 0; index < total; index++)
    {
        int row = index / columns;
        int column = index % columns;
        int x = start_x + column * cell_width;
        int y = start_y + row * cell_height;
        bool selected = index == g_keypad.selected;
        char label[4] = { 0, 0, 0, 0 };

        if (index < key_count)
        {
            label[0] = g_keypad.keys[index];
        }
        else if (index == key_count)
        {
            rp_copy(label, sizeof(label), "DEL");
        }
        else
        {
            rp_copy(label, sizeof(label), "OK");
        }

        canvas.rect(x + 3, y + 3, cell_width - 6, cell_height - 6,
                    selected ? RP_ACCENT : RP_CARD);
        if (selected)
            canvas.rect(x + 3, y + 3, cell_width - 6, 3, RP_WHITE);
        rp_text_centered(canvas, x + cell_width / 2, y + cell_height / 2 - 10, 2.3f,
                         selected ? RP_WHITE : RP_MUTED, label);
    }

    rp_draw_footer(canvas, "O ABBRECHEN");
}

/* ------------------------------------------------------------------------- */
/* Startbildschirm und Play Together                                         */
/* ------------------------------------------------------------------------- */

static void draw_line(RpCanvas &canvas, int x0, int y0, int x1, int y1, int thickness,
                      const RpColor &color)
{
    int dx = x1 - x0;
    int dy = y1 - y0;
    int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    if (steps <= 0)
        return;
    for (int step = 0; step <= steps; step++)
    {
        int x = x0 + dx * step / steps;
        int y = y0 + dy * step / steps;
        canvas.rect(x - thickness / 2, y - thickness / 2, thickness, thickness, color);
    }
}

static void draw_home(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    uint32_t now = rp_now_ms();

    /* Markenzeichen: das Dreieck aus dem Icon, als Lichtkante gezeichnet. */
    int mark_x = 148;
    int mark_y = 230;
    RpColor mark = { 88, 196, 255 };
    draw_line(canvas, mark_x, mark_y + 150, mark_x + 92, mark_y, 5, mark);
    draw_line(canvas, mark_x + 92, mark_y, mark_x + 184, mark_y + 150, 5, mark);
    draw_line(canvas, mark_x + 184, mark_y + 150, mark_x, mark_y + 150, 5, mark);
    canvas.rect(mark_x + 84, mark_y + 52, 16, 76, mark);

    rp_draw_brand(canvas, 380, 236, 8.4f, now);
    rp_text(canvas, 386, 358, 2.7f, RP_MUTED,
            "EINLADEN  -  MITSPIELEN  -  GEMEINSAM");
    rp_text(canvas, 386, 404, 2.0f, RP_MUTED,
            "PS4 / PS4 PRO  -  PLAY TOGETHER, REMOTE PLAY UND SPIELE");

    struct Card
    {
        const char *title;
        const char *line1;
        const char *line2;
        RpColor accent;
    };
    Card cards[] = {
        { "PLAY TOGETHER", "ALS SPIELER 2-4 BEITRETEN", "IN DER NAEHE, IP, QR", { 88, 196, 255 } },
        { "REMOTE PLAY", "PS5 DIREKT STEUERN", "PAIRING - LAN - PSN", RP_GREEN },
        { "SPIELE", "PS5-BIBLIOTHEK", "STARTEN - SCHLIESSEN", { 170, 130, 255 } },
        { "EINSTELLUNGEN", "BILD, TON UND KONTO", "AUFLOESUNG - BITRATE - PSN", RP_YELLOW },
    };

    for (int index = 0; index < 4; index++)
    {
        int x = 120 + index * 435;
        int y = 500;
        int width = 405;
        int height = 230;
        bool selected = g_home_selected == index;
        canvas.rect(x, y, width, height, selected ? RP_CARD_SOFT : RP_CARD);
        canvas.rect(x, y, selected ? 8 : 4, height, selected ? cards[index].accent : RP_ACCENT_SOFT);
        rp_text(canvas, x + 30, y + 34, 2.6f, selected ? RP_WHITE : RP_MUTED, cards[index].title);
        rp_text(canvas, x + 30, y + 98, 1.7f, cards[index].accent, cards[index].line1);
        rp_text(canvas, x + 30, y + 136, 1.6f, RP_MUTED, cards[index].line2);
        if (selected)
        {
            int pulse = 40 + (int)(35.0f + 35.0f * sinf((float)(now % 1600) / 1600.0f * 6.2831853f));
            RpColor arrow = { 88, (unsigned char)(150 + pulse / 3), 255 };
            rp_text(canvas, x + width - 54, y + height - 64, 4.0f, arrow, ">");
        }
    }

    char hint[160];
    if (g_storage.settings.join_address[0])
        snprintf(hint, sizeof(hint), "LETZTER HOST: %s", g_storage.settings.join_address);
    else
        rp_copy(hint, sizeof(hint), "NOCH KEIN HOST GESPEICHERT - PLAY TOGETHER OEFFNEN");
    rp_text_clip(canvas, 122, 800, 1600, 2.0f, RP_MUTED, hint);
    rp_text(canvas, 122, 848, 1.9f, RP_MUTED,
            "AUF DEM HOST: PLAY TOGETHER STARTEN UND EINE RUNDE OEFFNEN.");
    rp_text(canvas, 122, 884, 1.9f, RP_MUTED,
            "IN DER NAEHE FINDET DEN HOST AUTOMATISCH - ODER DIE ADRESSE EINGEBEN.");

    rp_draw_footer(canvas, "X OEFFNEN   LINKS/RECHTS AUSWAHL   OPTIONEN EINSTELLUNGEN   O BEENDEN");
}

static void home_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_running = false;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_LEFT))
    {
        if (g_home_selected > 0)
            g_home_selected--;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_RIGHT))
    {
        if (g_home_selected < 3)
            g_home_selected++;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_OPTIONS))
    {
        g_home_selected = 3;
        g_screen = SCREEN_SETTINGS;
        return;
    }
    if (!pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        return;

    if (g_home_selected == 0)
    {
        g_join_notice[0] = 0;
        g_join_selected = g_storage.settings.join_address[0] ? 5 : 1;
        g_screen = SCREEN_JOIN_SETUP;
    }
    else if (g_home_selected == 1)
    {
        g_host_selected = 0;
        g_screen = SCREEN_HOSTS;
    }
    else if (g_home_selected == 2)
    {
        open_games();
    }
    else
    {
        g_host_selected = 0;
        g_screen = SCREEN_SETTINGS;
    }
}

static void start_join()
{
    char error[192];
    error[0] = 0;

    if (!g_storage.settings.join_address[0])
    {
        message_show("PLAY TOGETHER", "Es fehlt die Adresse des Play Together Hosts.",
                     "Auf dem PC oder Handy Play Together starten und eine Runde oeffnen.",
                     "Dort steht die IP-Adresse, z.B. 192.168.1.10:19113.", true, MESSAGE_INFO);
        return;
    }
    if (!g_storage.settings.join_name[0])
        rp_copy(g_storage.settings.join_name, sizeof(g_storage.settings.join_name), "PS4");
    g_storage.save_settings();

    g_join.stop();
    g_audio.stop();

    char audio_error[160];
    audio_error[0] = 0;
    if (!g_audio.start(g_storage.settings.volume, audio_error, sizeof(audio_error)))
    {
        message_show("AUDIO NICHT GESTARTET", audio_error,
                     "Die Play-Together-Runde braucht die Audioausgabe der PS4.",
                     "App neu starten oder eine andere Audioausgabe pruefen.", true, MESSAGE_INFO);
        return;
    }

    if (!g_join.start(g_storage.settings.join_address, g_storage.settings.join_name,
                      g_storage.settings.join_code, &g_audio, error, sizeof(error)))
    {
        g_audio.stop();
        message_show("PLAY TOGETHER NICHT GESTARTET", error,
                     "Adresse, Namen und optional den Code der Runde pruefen.",
                     "Der Host muss Play Together geoeffnet haben und gerade spielen.", true, MESSAGE_INFO);
        return;
    }

    g_join_leaving = false;
    g_join_leave_time = 0;
    g_join_light_player = -1;
    g_have_frame = false;
    g_fps_counter = 0;
    g_fps = 0;
    g_fps_time = rp_now_ms();
    g_screen = SCREEN_JOIN;
}

/* ------------------------------------------------------------------------- */
/* QR-Import                                                                 */
/* ------------------------------------------------------------------------- */

static void qr_apply(const char *text)
{
    rp_copy(g_storage.settings.join_address, sizeof(g_storage.settings.join_address), text);
    /* Ein Join-Link bringt seinen Invite-Key im Fragment mit; join.cpp liest
     * ihn direkt aus der Adresse. Ein alter Code aus einer frueheren Runde
     * darf die neue Verbindung nicht ueberschreiben. */
    g_storage.settings.join_code[0] = 0;
    g_storage.save_settings();

    rp_camera_close();
    g_qr_camera_ready = false;
    g_qr_preview_valid = false;
    snprintf(g_qr_notice, sizeof(g_qr_notice), "QR-CODE UEBERNOMMEN: %s", text);
    g_qr_notice_time = rp_now_ms();
    rp_log_write("qr", "Adresse uebernommen: %s", text);

    g_join_selected = 0;
    g_screen = SCREEN_JOIN_SETUP;
}

static void qr_scan_usb()
{
    char text[192];
    char error[192];
    text[0] = 0;
    error[0] = 0;
    if (rp_qr_scan_usb(text, sizeof(text), error, sizeof(error)))
    {
        qr_apply(text);
        return;
    }
    rp_copy(g_qr_status, sizeof(g_qr_status), error);
    g_qr_status_error = true;
}

static void qr_open()
{
    g_screen = SCREEN_JOIN_QR;
    g_qr_preview_valid = false;
    g_qr_status_error = false;
    g_qr_notice[0] = 0;
    snprintf(g_qr_status, sizeof(g_qr_status), "Kamera wird gestartet...");

    uint32_t user_id = g_user > 0 ? (uint32_t)g_user : 0;
    char error[160];
    error[0] = 0;
    g_qr_camera_ready = rp_camera_open(user_id, error, sizeof(error));
    if (g_qr_camera_ready)
    {
        snprintf(g_qr_status, sizeof(g_qr_status),
                 "Kamera aktiv - QR-Code in den Rahmen halten.");
        g_qr_next_update = 0;
        g_qr_next_scan = rp_now_ms() + 300;
    }
    else
    {
        rp_copy(g_qr_status, sizeof(g_qr_status),
                error[0] ? error : "Keine Kamera gefunden.");
        g_qr_status_error = true;
    }
}

static void qr_close()
{
    rp_camera_close();
    g_qr_camera_ready = false;
    g_qr_preview_valid = false;
    g_join_selected = 4;
    g_screen = SCREEN_JOIN_SETUP;
}

static void qr_tick()
{
    if (!g_qr_camera_ready)
        return;

    uint32_t now = rp_now_ms();
    if (now < g_qr_next_update)
        return;
    g_qr_next_update = now + 100;

    RpCameraView view;
    view.yuy2 = 0;
    view.width = 0;
    view.height = 0;
    char error[160];
    error[0] = 0;
    if (!rp_camera_update(&view, error, sizeof(error)))
    {
        if (!g_qr_preview_valid)
        {
            rp_copy(g_qr_status, sizeof(g_qr_status),
                    error[0] ? error : "Kamera liefert noch kein Bild.");
            g_qr_status_error = true;
        }
        return;
    }

    g_qr_status_error = false;
    snprintf(g_qr_status, sizeof(g_qr_status),
             "Kamera aktiv - QR-Code in den Rahmen halten.");
    for (int y = 0; y < QR_PREVIEW_HEIGHT; y++)
    {
        int source_y = (y * view.height) / QR_PREVIEW_HEIGHT;
        if (source_y >= view.height)
            source_y = view.height - 1;
        for (int x = 0; x < QR_PREVIEW_WIDTH; x++)
        {
            int source_x = (x * view.width) / QR_PREVIEW_WIDTH;
            if (source_x >= view.width)
                source_x = view.width - 1;
            g_qr_preview[y * QR_PREVIEW_WIDTH + x] =
                view.yuy2[((size_t)source_y * (size_t)view.width + (size_t)source_x) * 2];
        }
    }
    g_qr_preview_valid = true;

    if (now < g_qr_next_scan)
        return;
    g_qr_next_scan = now + 500;

    char text[192];
    text[0] = 0;
    if (rp_qr_decode_yuy2(view.yuy2, view.width, view.height, text, sizeof(text)))
        qr_apply(text);
}

static void draw_join_qr(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "QR-IMPORT", "HOST-ADRESSE OHNE TIPPSEN UEBERNEHMEN");

    rp_text(canvas, 120, 170, 2.8f, RP_WHITE, "QR-CODE SCANNEN");
    rp_text(canvas, 120, 214, 1.9f, RP_MUTED,
            "Richte die PS4-Kamera auf den QR-Code im Play-Together-Host. Der Code wird automatisch uebernommen.");
    rp_text(canvas, 120, 246, 1.9f, RP_MUTED,
            "Ohne Kamera: Datei playtogether-join.png auf einen USB-Stick legen und X druecken.");

    const int preview_x = 576;
    const int preview_y = 286;
    const int preview_width = 768;
    const int preview_height = 480;
    canvas.rect(preview_x - 6, preview_y - 6, preview_width + 12, preview_height + 12,
                RP_CARD_SOFT);

    if (g_qr_preview_valid)
    {
        const int block = 16;
        for (int y = 0; y < QR_PREVIEW_HEIGHT; y++)
        {
            for (int x = 0; x < QR_PREVIEW_WIDTH; x++)
            {
                uint8_t value = g_qr_preview[y * QR_PREVIEW_WIDTH + x];
                RpColor color = { value, value, value };
                canvas.rect(preview_x + x * block, preview_y + y * block,
                            block, block, color);
            }
        }
        canvas.rect(preview_x - 6, preview_y - 6, preview_width + 12, 3, RP_GREEN);
        canvas.rect(preview_x - 6, preview_y + preview_height + 3, preview_width + 12, 3, RP_GREEN);
        canvas.rect(preview_x - 6, preview_y - 6, 3, preview_height + 12, RP_GREEN);
        canvas.rect(preview_x + preview_width + 3, preview_y - 6, 3, preview_height + 12, RP_GREEN);
    }
    else
    {
        canvas.rect(preview_x, preview_y, preview_width, preview_height, RP_CARD);
        rp_text_centered(canvas, preview_x + preview_width / 2, preview_y + 200, 2.6f,
                         RP_MUTED, "KAMERA-VORSCHAU");
        rp_text_centered(canvas, preview_x + preview_width / 2, preview_y + 250, 1.8f,
                         RP_MUTED, "NOCH KEIN BILD");
    }

    rp_text_wrapped(canvas, 180, 790, 1560, 1.9f,
                    g_qr_status_error ? RP_YELLOW : RP_GREEN,
                    g_qr_status, 28, 2);
    rp_text(canvas, 120, 900, 1.7f, RP_MUTED,
            "USB: PLAYTOGETHER-JOIN.PNG ODER .JPG IM WURZELVERZEICHNIS DES STICKS");
    rp_draw_footer(canvas, "X USB-BILD SCANNEN   O ZURUECK");
}

static void join_qr_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        qr_close();
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        qr_scan_usb();
}

/* ------------------------------------------------------------------------- */
/* Hosts in der Naehe                                                        */
/* ------------------------------------------------------------------------- */

#define NEARBY_ROWS 6
#define NEARBY_ROW_HEIGHT 96

static const char *nearby_host_key(const RpDiscoveryHost *host)
{
    return host->id[0] ? host->id : host->address;
}

/* Die Suche laeuft weiter, waehrend die Liste offen ist. Neue Antworten
 * kommen hinten dazu, beendete Hosts verschwinden. Die Auswahl bleibt dabei
 * an derselben Kennung, statt auf einen anderen Host zu springen. */
static void nearby_sync()
{
    int count = g_discovery.count();
    if (count <= 0)
    {
        g_nearby_selected = 0;
        g_nearby_scroll = 0;
        g_nearby_key[0] = 0;
        return;
    }

    if (g_nearby_key[0])
    {
        for (int index = 0; index < count; index++)
        {
            const RpDiscoveryHost *host = g_discovery.host(index);
            if (host && strcmp(nearby_host_key(host), g_nearby_key) == 0)
            {
                g_nearby_selected = index;
                break;
            }
        }
    }

    if (g_nearby_selected >= count)
        g_nearby_selected = count - 1;
    if (g_nearby_selected < 0)
        g_nearby_selected = 0;

    int max_scroll = count > NEARBY_ROWS ? count - NEARBY_ROWS : 0;
    if (g_nearby_selected < g_nearby_scroll)
        g_nearby_scroll = g_nearby_selected;
    if (g_nearby_selected >= g_nearby_scroll + NEARBY_ROWS)
        g_nearby_scroll = g_nearby_selected - NEARBY_ROWS + 1;
    if (g_nearby_scroll > max_scroll)
        g_nearby_scroll = max_scroll;
    if (g_nearby_scroll < 0)
        g_nearby_scroll = 0;

    const RpDiscoveryHost *selected = g_discovery.host(g_nearby_selected);
    if (selected)
        rp_copy(g_nearby_key, sizeof(g_nearby_key), nearby_host_key(selected));
}

static void nearby_open()
{
    g_nearby_selected = 0;
    g_nearby_scroll = 0;
    g_nearby_key[0] = 0;
    g_join_notice[0] = 0;
    g_discovery.set_hint(g_storage.settings.join_address);
    if (!g_discovery.active() && !g_discovery.start())
        rp_log_write("join E", "discovery: %s", g_discovery.error());
    g_screen = SCREEN_JOIN_NEARBY;
}

static void nearby_close()
{
    g_join_selected = 1;
    g_screen = SCREEN_JOIN_SETUP;
}

static void nearby_join()
{
    nearby_sync();
    int count = g_discovery.count();
    if (count <= 0)
        return;

    const RpDiscoveryHost *host = g_discovery.host(g_nearby_selected);
    if (!host)
        return;

    if (host->together <= 0)
    {
        char line[160];
        snprintf(line, sizeof(line), "%s hat gerade keine Runde offen.", host->name);
        message_show("KEINE RUNDE OFFEN", line,
                     "Am Host Play Together starten und eine Runde oeffnen. Danach hier QUADRAT zum erneuten Suchen.",
                     "O ZURUECK", false, MESSAGE_INFO);
        return;
    }

    rp_copy(g_storage.settings.join_address,
            sizeof(g_storage.settings.join_address), host->address);
    g_storage.settings.join_code[0] = 0;
    g_storage.save_settings();

    /* Mehrere offene Runden: ohne Code weiss der Host nicht, welche gemeint ist.
     * Dann direkt das Codefeld anbieten statt den Beitritt abzulehnen. */
    if (host->together > 1)
    {
        rp_copy(g_join_notice, sizeof(g_join_notice),
                "MEHRERE RUNDEN OFFEN - CODE EINGEBEN ODER INVITE-LINK UNTER HOST-ADRESSE.");
        g_join_selected = 3;
        g_screen = SCREEN_JOIN_SETUP;
        rp_log_write("join", "discovery: %s hat %d Runden, Code noetig",
                     host->name, host->together);
        return;
    }

    g_join_selected = 5;
    start_join();
    if (g_screen == SCREEN_JOIN)
    {
        g_discovery.stop();
        rp_log_write("join", "discovery: Beitritt zu %s", host->address);
    }
}

static void nearby_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        nearby_close();
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_SQUARE))
    {
        g_discovery.refresh();
        g_nearby_selected = 0;
        g_nearby_scroll = 0;
        g_nearby_key[0] = 0;
        return;
    }

    nearby_sync();
    int count = g_discovery.count();
    if (count <= 0)
    {
        g_nearby_selected = 0;
        g_nearby_scroll = 0;
        g_nearby_key[0] = 0;
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        {
            g_join_selected = 0;
            g_screen = SCREEN_JOIN_SETUP;
            keypad_open(KEYPAD_JOIN_ADDRESS, "HOST-ADRESSE", JOIN_ADDRESS_KEYS, 10, 191,
                        g_storage.settings.join_address);
        }
        return;
    }

    bool moved = false;
    if (pad_pressed(ORBIS_PAD_BUTTON_UP) && g_nearby_selected > 0)
    {
        g_nearby_selected--;
        moved = true;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_DOWN) && g_nearby_selected + 1 < count)
    {
        g_nearby_selected++;
        moved = true;
    }
    if (moved)
    {
        if (g_nearby_selected < g_nearby_scroll)
            g_nearby_scroll = g_nearby_selected;
        if (g_nearby_selected >= g_nearby_scroll + NEARBY_ROWS)
            g_nearby_scroll = g_nearby_selected - NEARBY_ROWS + 1;
        const RpDiscoveryHost *selected = g_discovery.host(g_nearby_selected);
        if (selected)
            rp_copy(g_nearby_key, sizeof(g_nearby_key), nearby_host_key(selected));
    }

    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        nearby_join();
}

static void draw_join_nearby(RpCanvas &canvas)
{
    nearby_sync();
    rp_draw_background(canvas);
    rp_draw_header(canvas, "PLAY TOGETHER", "HOSTS IN DEINEM NETZWERK");

    rp_text(canvas, 120, 200, 2.8f, RP_WHITE, "HOSTS IN DER NAEHE");
    if (g_discovery.scanning())
        rp_text(canvas, 120, 248, 2.0f, RP_GREEN,
                "SUCHE LAEUFT - DER HOST ANTWORTET AUTOMATISCH.");
    else
        rp_text(canvas, 120, 248, 2.0f, RP_MUTED,
                "DIE LISTE AKTUALISIERT SICH AUTOMATISCH - QUADRAT SUCHT SOFORT ERNEUT.");

    int count = g_discovery.count();
    if (count <= 0)
    {
        if (g_discovery.error()[0])
        {
            rp_text(canvas, 120, 380, 2.6f, RP_RED, "SUCHE NICHT MOEGLICH");
            rp_text(canvas, 120, 440, 2.1f, RP_WHITE, g_discovery.error());
            rp_text(canvas, 120, 510, 1.9f, RP_MUTED,
                    "WLAN/LAN VERBINDUNG PRUEFEN ODER DIE HOST-ADRESSE DIREKT EINTRAGEN.");
        }
        else if (g_discovery.scanning())
        {
            draw_spinner(canvas, RP_UI_WIDTH / 2, 500, 46, rp_now_ms());
            rp_text_centered(canvas, RP_UI_WIDTH / 2, 620, 3.0f, RP_WHITE,
                             "SUCHE PLAY TOGETHER HOSTS...");
            rp_text_centered(canvas, RP_UI_WIDTH / 2, 700, 2.0f, RP_MUTED,
                             "Der Host muss laufen und eine Runde geoeffnet haben.");
            rp_text_centered(canvas, RP_UI_WIDTH / 2, 742, 2.0f, RP_MUTED,
                             "Die Suche dauert nur wenige Sekunden.");
        }
        else
        {
            rp_text(canvas, 120, 380, 2.6f, RP_YELLOW, "KEIN HOST GEFUNDEN");
            rp_text(canvas, 120, 440, 2.1f, RP_WHITE,
                    "Play Together Host auf PC oder Handy starten und im gleichen WLAN lassen.");
            rp_text(canvas, 120, 500, 1.9f, RP_MUTED,
                    "Die Host-App muss die Netzwerksuche erlauben (Standard: an).");
            rp_text(canvas, 120, 548, 1.9f, RP_MUTED,
                    "Aeltere Hosts ohne Suche: mit O zurueck und die Adresse eintippen.");
            rp_text(canvas, 120, 620, 2.0f, RP_GREEN,
                    "DIE SUCHE LAEUFT WEITER - NEUE HOSTS ERSCHEINEN AUTOMATISCH.");
            rp_text(canvas, 120, 662, 1.9f, RP_MUTED,
                    "QUADRAT FRAGT SOFORT ERNEUT.");
        }
    }
    else
    {
        int y = 300;
        for (int row = 0; row < NEARBY_ROWS; row++)
        {
            int index = g_nearby_scroll + row;
            if (index >= count)
                break;
            const RpDiscoveryHost *host = g_discovery.host(index);
            if (!host)
                break;

            bool selected = index == g_nearby_selected;
            canvas.rect(120, y, 1680, NEARBY_ROW_HEIGHT - 8,
                        selected ? RP_CARD_SOFT : RP_CARD);
            if (selected)
                canvas.rect(120, y, 7, NEARBY_ROW_HEIGHT - 8,
                            host->together > 0 ? RP_GREEN : RP_YELLOW);

            rp_text_clip(canvas, 160, y + 14, 1020, 2.4f, RP_WHITE, host->name);

            char detail[160];
            if (host->version[0])
                snprintf(detail, sizeof(detail), "%s  -  HOST %s",
                         host->address, host->version);
            else
                rp_copy(detail, sizeof(detail), host->address);
            rp_text(canvas, 160, y + 52, 1.8f, RP_MUTED, detail);

            char status[48];
            if (host->together > 1)
                snprintf(status, sizeof(status), "%d RUNDEN OFFEN", host->together);
            else if (host->together == 1)
                rp_copy(status, sizeof(status), "RUNDE OFFEN");
            else
                rp_copy(status, sizeof(status), "KEINE RUNDE");
            rp_text_right(canvas, 1770, y + 16, 2.1f,
                          host->together > 0 ? RP_GREEN : RP_YELLOW, status);

            if (host->you_streaming)
                rp_text_right(canvas, 1770, y + 52, 1.7f, RP_ACCENT,
                              "STREAMT DIESE PS4");
            else if (host->you_known)
            {
                char known[96];
                if (host->you_name[0])
                {
                    char short_name[41];
                    rp_copy(short_name, sizeof(short_name), host->you_name);
                    snprintf(known, sizeof(known), "BEKANNT ALS %s", short_name);
                }
                else
                    rp_copy(known, sizeof(known), "AUF DIESEM HOST BEKANNT");
                rp_text_right(canvas, 1770, y + 52, 1.7f, RP_MUTED, known);
            }

            y += NEARBY_ROW_HEIGHT;
        }

        if (count > NEARBY_ROWS)
        {
            int last = g_nearby_scroll + NEARBY_ROWS;
            if (last > count)
                last = count;
            char more[80];
            snprintf(more, sizeof(more), "HOSTS %d-%d VON %d - HOCH/RUNTER",
                     g_nearby_scroll + 1, last, count);
            rp_text(canvas, 120, 910, 1.7f, RP_MUTED, more);
        }
        else if (g_discovery.scanning())
        {
            rp_text(canvas, 120, 910, 1.7f, RP_MUTED,
                    "WEITERE ANTWORTEN ERSCHEINEN AUTOMATISCH.");
        }
    }

    rp_draw_footer(canvas, count > 0
                               ? "X BEITRETEN   QUADRAT NEU SUCHEN   O ZURUECK"
                               : "X ADRESSE EINGEBEN   QUADRAT NEU SUCHEN   O ZURUECK");
}

static void draw_join_setup(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "PLAY TOGETHER", "ALS GAST AN EINER LAUFENDEN RUNDE TEILNEHMEN");

    rp_text(canvas, 120, 200, 2.8f, RP_WHITE, "MIT FREUNDEN SPIELEN");
    rp_text(canvas, 120, 248, 2.0f, RP_MUTED,
            "Host auf PC oder Handy starten und eine Runde oeffnen. IN DER NAEHE findet ihn automatisch.");
    if (g_join_notice[0])
        rp_text(canvas, 120, 286, 2.0f, RP_YELLOW, g_join_notice);
    else
        rp_text(canvas, 120, 286, 2.0f, RP_MUTED,
                "Ohne Suche die angezeigte Adresse eintragen. Der Host gibt den Beitritt frei.");

    struct Row
    {
        const char *label;
        const char *value;
        const char *hint;
    };
    char address[224];
    char name[64];
    char code[80];
    if (g_storage.settings.join_address[0])
        rp_copy(address, sizeof(address), g_storage.settings.join_address);
    else
        rp_copy(address, sizeof(address), "Z.B. 192.168.1.10:19113");
    rp_copy(name, sizeof(name), g_storage.settings.join_name[0] ? g_storage.settings.join_name : "PS4");
    if (g_storage.settings.join_code[0])
        rp_copy(code, sizeof(code), g_storage.settings.join_code);
    else
        rp_copy(code, sizeof(code), "OPTIONAL - CODE ODER INVITE-KEY");

    int nearby_count = g_discovery.count();
    int nearby_open = g_discovery.open_count();
    char nearby_label[64];
    char nearby_hint[96];
    if (nearby_count > 0)
        snprintf(nearby_label, sizeof(nearby_label), "IN DER NAEHE - %d", nearby_count);
    else
        rp_copy(nearby_label, sizeof(nearby_label), "IN DER NAEHE");
    if (g_discovery.error()[0])
        rp_copy(nearby_hint, sizeof(nearby_hint), "SUCHE NICHT MOEGLICH - X ZUM PRUEFEN");
    else if (g_discovery.scanning())
        rp_copy(nearby_hint, sizeof(nearby_hint), "SUCHE LAEUFT...");
    else if (nearby_open == 1)
        rp_copy(nearby_hint, sizeof(nearby_hint), "1 HOST MIT OFFENER RUNDE");
    else if (nearby_open > 1)
        snprintf(nearby_hint, sizeof(nearby_hint), "%d HOSTS MIT OFFENER RUNDE", nearby_open);
    else if (nearby_count > 0)
        rp_copy(nearby_hint, sizeof(nearby_hint), "HOST GEFUNDEN - KEINE RUNDE OFFEN");
    else
        rp_copy(nearby_hint, sizeof(nearby_hint), "GLEICHES WLAN/LAN - OHNE ADRESSE");

    Row rows[] = {
        { "HOST-ADRESSE", address, "IP, DNS-NAME ODER KOMPLETTER JOIN-LINK" },
        { nearby_label, "HOSTS AUTOMATISCH FINDEN", nearby_hint },
        { "GASTNAME", name, "SO ERSCHEINST DU BEIM HOST" },
        { "CODE", code,
          g_join_notice[0] ? "DIESER HOST BRAUCHT CODE ODER 32-HEX-INVITE-KEY"
                           : "6-ZEICHEN-CODE ODER 32-HEX-INVITE-KEY" },
        { "QR-IMPORT", "KAMERA ODER USB-BILD", "QR-CODE DES HOSTS SCANNEN" },
        { "BEITRETEN", "SPIELERPLATZ ANFRAGEN", "DER HOST BESTAETIGT DEN BEITRITT" },
    };

    int y = 330;
    for (int index = 0; index < 6; index++)
    {
        bool selected = index == g_join_selected;
        int height = 84;
        canvas.rect(120, y, 1680, height, selected ? RP_CARD_SOFT : RP_CARD);
        if (selected)
            canvas.rect(120, y, 7, height, index == 5 ? RP_GREEN : RP_ACCENT);
        rp_text(canvas, 160, y + 12, 2.3f, RP_WHITE, rows[index].label);
        RpColor value_color =
            index == 0 && !g_storage.settings.join_address[0]
                ? RP_YELLOW
                : (selected ? RP_GREEN : RP_MUTED);
        if (index == 0)
            rp_text_tail(canvas, 700, y + 12, 1050, 2.3f, value_color,
                         rows[index].value);
        else
            rp_text_clip(canvas, 700, y + 12, 1050, 2.3f, value_color,
                         rows[index].value);
        rp_text(canvas, 160, y + 50, 1.7f, RP_MUTED, rows[index].hint);
        y += height + 6;
    }

    if (g_qr_notice[0] && rp_now_ms() - g_qr_notice_time < 8000)
        rp_text(canvas, 120, 890, 1.7f, RP_GREEN, g_qr_notice);
    else
        rp_text(canvas, 120, 890, 1.7f, RP_MUTED,
                "TIPP: AUS DEM INTERNET HTTPS/WSS-ADRESSE DES HOSTS EINTRAGEN ODER QR-CODE SCANNEN.");
    rp_draw_footer(canvas, "X AENDERN/SCANNEN/BEITRETEN   HOCH/RUNTER AUSWAHL   O ZURUECK");
}

static void join_setup_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_screen = SCREEN_HOME;
        g_home_selected = 0;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_UP))
    {
        if (g_join_selected > 0)
            g_join_selected--;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_DOWN))
    {
        if (g_join_selected < 5)
            g_join_selected++;
    }
    if (!pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        return;

    if (g_join_selected == 0)
        keypad_open(KEYPAD_JOIN_ADDRESS, "HOST-ADRESSE", JOIN_ADDRESS_KEYS, 10, 191,
                    g_storage.settings.join_address);
    else if (g_join_selected == 1)
        nearby_open();
    else if (g_join_selected == 2)
        keypad_open(KEYPAD_JOIN_NAME, "GASTNAME", JOIN_NAME_KEYS, 7, 24,
                    g_storage.settings.join_name);
    else if (g_join_selected == 3)
        keypad_open(KEYPAD_JOIN_CODE, "EINLADUNGSCODE", JOIN_CODE_KEYS, 7, 40,
                    g_storage.settings.join_code);
    else if (g_join_selected == 4)
        qr_open();
    else
    {
        g_join_notice[0] = 0;
        start_join();
    }
}

static void leave_join()
{
    g_join.request_leave();
    g_join_leaving = true;
    g_join_leave_time = rp_now_ms();
}

static void finish_join()
{
    g_join.stop();
    g_audio.stop();
    if (g_pad >= 0)
    {
        OrbisPadVibeParam param;
        param.lgMotor = 0;
        param.smMotor = 0;
        scePadSetVibration(g_pad, &param);
        scePadResetLightBar(g_pad);
    }
    g_join_light_player = -1;
    g_join_leaving = false;
    g_have_frame = false;
}

static void draw_join(RpCanvas &canvas)
{
    bool fresh = false;
    if (g_join.copy_frame(g_frame_buffer, RP_UI_WIDTH * RP_UI_HEIGHT * 4))
    {
        g_have_frame = true;
        fresh = true;
    }

    int state = g_join.state();
    bool ended = state == RpJoinClient::ENDED || state == RpJoinClient::REFUSED;
    if (g_have_frame && !ended)
        g_video.blit_bgra(g_frame_buffer);

    char status[192];
    char reason[192];
    char seat_note[96];
    char codec_note[160];
    g_join.get_status(status, sizeof(status));
    g_join.get_reason(reason, sizeof(reason));
    g_join.get_seat_note(seat_note, sizeof(seat_note));
    g_join.get_codec_note(codec_note, sizeof(codec_note));

    if (!g_have_frame || ended)
    {
        rp_draw_background(canvas);
        rp_draw_header(canvas, "PLAY TOGETHER", "LIVE MITSPIELEN");
    }

    if (!g_have_frame && !ended)
    {
        draw_spinner(canvas, RP_UI_WIDTH / 2, 520, 46, rp_now_ms());
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 640, 3.4f, RP_WHITE, status);
        char address[256];
        g_join.get_address(address, sizeof(address));
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 710, 2.1f, RP_MUTED, address);
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 790, 1.9f, RP_MUTED,
                         "DER HOST MUSS DEN BEITRITT BESTAETIGEN - DAS BILD ERSCHEINT AUTOMATISCH.");
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 832, 1.9f, RP_YELLOW,
                         "O BRICHT DEN VERSUCH AB.");
    }

    if (ended && !g_join_leaving)
    {
        canvas.rect(210, 380, 1500, 330, RP_CARD);
        canvas.rect(210, 380, 8, 330, state == RpJoinClient::REFUSED ? RP_RED : RP_YELLOW);
        rp_text(canvas, 270, 430, 3.6f, state == RpJoinClient::REFUSED ? RP_RED : RP_YELLOW,
                state == RpJoinClient::REFUSED ? "BEITRITT ABGELEHNT" : "RUNDE BEENDET");
        rp_text(canvas, 270, 520, 2.4f, RP_WHITE, reason[0] ? reason : status);
        rp_text(canvas, 270, 610, 2.0f, RP_MUTED,
                "X ZURUECK ZUR AUSWAHL   O ZUM STARTBILDSCHIRM");
    }

    if (g_join_leaving)
    {
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 940, 2.6f, RP_YELLOW,
                         "DU VERLAESST DIE RUNDE...");
    }
    else if (!ended && (state == RpJoinClient::RECONNECTING || state == RpJoinClient::WAITING))
    {
        canvas.rect(300, 120, 1320, 100, RP_CARD);
        canvas.rect(300, 120, 8, 100, state == RpJoinClient::WAITING ? RP_YELLOW : RP_ACCENT);
        rp_text(canvas, 336, 142, 2.4f, RP_WHITE, status);
        rp_text(canvas, 336, 186, 1.9f, RP_MUTED,
                state == RpJoinClient::WAITING
                    ? "DER PLATZ BLEIBT 60 SEKUNDEN RESERVIERT."
                    : "DIE RUNDE LAEUFT WEITER - GLEICH BIST DU WIEDER DABEI.");
    }
    else if (state == RpJoinClient::JOINED && g_join.pad_refused())
    {
        canvas.rect(300, 120, 1320, 100, RP_CARD);
        canvas.rect(300, 120, 8, 100, RP_RED);
        rp_text(canvas, 336, 142, 2.2f, RP_RED,
                "PS5 NIMMT DEINEN CONTROLLER NICHT AN");
        rp_text(canvas, 336, 184, 1.8f, RP_MUTED,
                "DEINE TASTEN KOMMEN NICHT IM SPIEL AN - TRENNEN UND NEU VERSUCHEN.");
    }

    /* Das Profil konnte auf der PS5 nicht gewaehlt werden (seat_note). Das
     * Spiel laeuft weiter, aber Eingaben landen ggf. beim falschen Profil;
     * deshalb bleibt der Hinweis sichtbar, bis der Host ihn zuruecknimmt. */
    if (!ended && state == RpJoinClient::JOINED && seat_note[0])
    {
        canvas.rect(24, RP_UI_HEIGHT - 112, 1100, 38, RP_BLACK);
        rp_text_clip(canvas, 40, RP_UI_HEIGHT - 102, 1070, 1.8f, RP_YELLOW,
                     seat_note);
    }

    /* Der Host streamt einen Codec, den diese PS4 nicht dekodieren kann.
     * Der Hinweis bleibt sichtbar, auch wenn danach kein Bild ankommt. */
    if (!ended && state == RpJoinClient::JOINED && codec_note[0])
    {
        canvas.rect(24, RP_UI_HEIGHT - 156, 1500, 38, RP_BLACK);
        rp_text_clip(canvas, 40, RP_UI_HEIGHT - 146, 1470, 1.7f, RP_RED,
                     codec_note);
    }

    uint32_t now = rp_now_ms();
    if (fresh)
        g_fps_counter++;
    if (now - g_fps_time >= 1000)
    {
        g_fps = g_fps_counter;
        g_fps_counter = 0;
        g_fps_time = now;
    }

    if (!ended)
    {
        char line[192];
        int rtt = g_join.rtt_ms();
        if (rtt >= 0)
            snprintf(line, sizeof(line), "PLAY TOGETHER  -  SPIELER %d  -  %d MS  -  %d FPS",
                     g_join.player(), rtt, g_fps);
        else
            snprintf(line, sizeof(line), "PLAY TOGETHER  -  SPIELER %d  -  %d FPS",
                     g_join.player(), g_fps);
        canvas.rect(24, 24, 760, 44, RP_BLACK);
        RpColor net_color = rtt < 0 ? RP_MUTED
                                    : rtt <= 40 ? RP_GREEN
                                                : rtt <= 90 ? RP_YELLOW : RP_RED;
        rp_text(canvas, 40, 38, 2.0f, net_color, line);
        if (g_join.hevc())
        {
            canvas.rect(24, 76, 300, 38, RP_BLACK);
            rp_text(canvas, 40, 88, 1.8f, RP_YELLOW, "HEVC - SOFTWARE-DECODER");
        }

        canvas.rect(24, RP_UI_HEIGHT - 66, 900, 42, RP_BLACK);
        rp_text(canvas, 40, RP_UI_HEIGHT - 54, 1.9f,
                g_pad_present ? RP_MUTED : RP_RED,
                g_pad_present ? "L1+R1+OPTIONS: RUNDE VERLASSEN"
                              : "CONTROLLER GETRENNT - BITTE VERBINDEN");
    }
}

static void join_apply_light()
{
    if (g_pad < 0)
        return;

    int red = 0;
    int green = 0;
    int blue = 0;
    bool changed = g_join.take_light(&red, &green, &blue);
    int player = g_join.player();

    /* Ohne Farbvorgabe des Spiels traegt der Spielerplatz seine Farbe
     * (1 blau, 2 rot, 3 gruen, 4 pink) - wie bei den Referenzclients. */
    if (!changed && player > 0 && player != g_join_light_player)
    {
        switch (player)
        {
            case 1: red = 0; green = 0; blue = 255; break;
            case 2: red = 255; green = 0; blue = 0; break;
            case 3: red = 0; green = 255; blue = 0; break;
            default: red = 255; green = 0; blue = 255; break;
        }
        changed = true;
    }
    if (player > 0)
        g_join_light_player = player;
    if (!changed)
        return;

    OrbisPadColor color;
    color.r = (uint8_t)(red < 0 ? 0 : (red > 255 ? 255 : red));
    color.g = (uint8_t)(green < 0 ? 0 : (green > 255 ? 255 : green));
    color.b = (uint8_t)(blue < 0 ? 0 : (blue > 255 ? 255 : blue));
    color.a = 255;
    scePadSetLightBar(g_pad, &color);
}

static void join_input()
{
    int state = g_join.state();
    bool ended = state == RpJoinClient::ENDED || state == RpJoinClient::REFUSED;

    if (g_join_leaving)
    {
        if (ended || rp_now_ms() - g_join_leave_time >= 1500)
        {
            finish_join();
            g_join_selected = 5;
            g_screen = SCREEN_JOIN_SETUP;
        }
        return;
    }

    if (ended)
    {
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        {
            finish_join();
            g_join_selected = 5;
            g_screen = SCREEN_JOIN_SETUP;
        }
        else if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
        {
            finish_join();
            g_home_selected = 0;
            g_screen = SCREEN_HOME;
        }
        return;
    }

    /* Vor dem ersten Bild bricht O den Versuch ab. Das ist wichtig, wenn der
     * Host nicht antwortet: der Platz bleibt sonst bis zu zwei Minuten offen. */
    if (!g_have_frame && pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        leave_join();
        return;
    }

    if (g_pad_present)
    {
        uint32_t buttons = g_pad_data.buttons;
        bool combo = (buttons & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 |
                                 ORBIS_PAD_BUTTON_OPTIONS)) ==
                     (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_OPTIONS);
        if (combo && pad_pressed(ORBIS_PAD_BUTTON_OPTIONS))
        {
            leave_join();
            return;
        }
        g_join.set_controller(g_pad_data);
    }
    else
    {
        g_join.release_controller();
    }

    join_apply_light();

    int left = 0;
    int right = 0;
    if (g_join.take_rumble(&left, &right) && g_pad >= 0)
    {
        OrbisPadVibeParam param;
        param.lgMotor = (uint8_t)left;
        param.smMotor = (uint8_t)right;
        scePadSetVibration(g_pad, &param);
    }
}

/* ------------------------------------------------------------------------- */
/* Spielebibliothek (Play Together Host)                                     */
/* ------------------------------------------------------------------------- */

#define GAMES_ROWS 11
#define GAMES_ROW_HEIGHT 64
#define GAMES_NOTICE_MS 6000

static void games_notice(const char *text, bool error)
{
    rp_copy(g_games_notice, sizeof(g_games_notice), text ? text : "");
    g_games_notice_error = error;
    g_games_notice_time = rp_now_ms();
}

static bool games_host_usable(const RpHost &host)
{
    return host.valid && !host.remote && host.address[0] != 0;
}

static int games_first_host()
{
    if (g_stream_host >= 0 && g_stream_host < (int)g_storage.hosts.size() &&
        games_host_usable(g_storage.hosts[g_stream_host]))
        return g_stream_host;

    for (int index = 0; index < (int)g_storage.hosts.size(); index++)
    {
        if (games_host_usable(g_storage.hosts[index]))
            return index;
    }
    return -1;
}

static int games_other_host(int current, int direction)
{
    int count = (int)g_storage.hosts.size();
    if (count <= 0)
        return -1;

    for (int step = 1; step <= count; step++)
    {
        int index = (current + direction * step) % count;
        if (index < 0)
            index += count;
        if (games_host_usable(g_storage.hosts[index]))
            return index;
    }
    return -1;
}

static void games_begin_host(int index)
{
    g_games_host = index;
    g_games_selected = 0;
    g_games_scroll = 0;
    g_games_last_state = g_minion.state();
    g_games_notice[0] = 0;
    g_minion.begin_list(g_storage.hosts[index].address);
}

static void open_games()
{
    int index = games_first_host();
    if (index < 0)
    {
        message_show("KEINE PS5 IM LAN",
                     "Die Spielebibliothek braucht eine im LAN gepaarte PS5.",
                     "Unter REMOTE PLAY eine PS5 mit LAN-IP und PIN hinzufuegen.",
                     "PSN-/Internet-Hosts koennen keine Spiele starten.", true, MESSAGE_INFO);
        return;
    }

    games_begin_host(index);
    g_screen = SCREEN_GAMES;
}

static void games_reload()
{
    if (g_games_host < 0 || g_games_host >= (int)g_storage.hosts.size())
    {
        open_games();
        return;
    }
    g_minion.begin_list(g_storage.hosts[g_games_host].address);
}

static void games_move(int direction)
{
    int count = g_minion.game_count();
    if (count <= 0)
        return;

    int selected = g_games_selected + direction;
    if (selected < 0)
        selected = 0;
    if (selected >= count)
        selected = count - 1;
    g_games_selected = selected;

    if (g_games_selected < g_games_scroll)
        g_games_scroll = g_games_selected;
    if (g_games_selected >= g_games_scroll + GAMES_ROWS)
        g_games_scroll = g_games_selected - GAMES_ROWS + 1;
}

/* Erst nach 420 ms wiederholen, dann alle 95 ms - 500 Spiele bleiben so
 * erreichbar, ohne dass ein kurzer Druck mehrere Zeilen ueberspringt. */
static bool games_repeat(uint32_t button)
{
    uint32_t now = rp_now_ms();
    if (!(g_pad_data.buttons & button))
        return false;

    if (pad_pressed(button))
    {
        g_games_repeat_time = now + 420;
        return true;
    }
    if ((int32_t)(now - g_games_repeat_time) >= 0)
    {
        g_games_repeat_time = now + 95;
        return true;
    }
    return false;
}

static const char *games_running_name(const char *title_id)
{
    for (int index = 0; index < g_minion.game_count(); index++)
    {
        if (strcmp(g_minion.game(index).title_id, title_id) == 0)
            return g_minion.game(index).name;
    }
    return 0;
}

static void games_launch_selected()
{
    int count = g_minion.game_count();
    if (count <= 0 || g_games_selected < 0 || g_games_selected >= count)
        return;

    const RpMinionGame &game = g_minion.game(g_games_selected);
    if (!g_minion.begin_launch(game.title_id, game.app_id))
        games_notice("START KONNTE NICHT GESTARTET WERDEN", true);
}

static void games_close_confirm()
{
    char title_id[16] = "";
    uint32_t app_id = 0;
    if (!g_minion.running(title_id, sizeof(title_id), &app_id))
    {
        games_notice("KEIN LAUFENDES SPIEL ERKANNT", true);
        return;
    }
    if (app_id == 0)
    {
        games_notice("APP-ID UNBEKANNT - QUADRAT ZUM AKTUALISIEREN", true);
        return;
    }

    const char *name = games_running_name(title_id);
    char line2[160];
    snprintf(line2, sizeof(line2), "DIE PS5 BEENDET %s.", title_id);

    memset(&g_message, 0, sizeof(g_message));
    rp_copy(g_message.title, sizeof(g_message.title), "SPIEL SCHLIESSEN?");
    rp_copy(g_message.line1, sizeof(g_message.line1), name ? name : title_id);
    rp_copy(g_message.line2, sizeof(g_message.line2), line2);
    rp_copy(g_message.hint, sizeof(g_message.hint),
            "X SCHLIESST DAS SPIEL AUF DER PS5. O BRICHT AB.");
    g_message.error = true;
    g_message.action = MESSAGE_CLOSE_GAME;
    g_message.app_id = app_id;
    g_message.return_screen = SCREEN_GAMES;
    g_screen = SCREEN_MESSAGE;
}

static void games_input()
{
    int state = g_minion.state();
    if (state != g_games_last_state)
    {
        if (state == RpMinion::LAUNCHED)
            games_notice("SPIEL WURDE AUF DER PS5 GESTARTET", false);
        else if (state == RpMinion::CLOSED)
            games_notice("SPIEL WURDE AUF DER PS5 GESCHLOSSEN", false);
        else if (state == RpMinion::FAILED && g_minion.has_list())
            games_notice(g_minion.error(), true);
        g_games_last_state = state;
    }

    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_screen = SCREEN_HOME;
        return;
    }

    if (state == RpMinion::LISTING || state == RpMinion::LAUNCHING ||
        state == RpMinion::CLOSING)
        return;

    if (pad_pressed(ORBIS_PAD_BUTTON_L1) || pad_pressed(ORBIS_PAD_BUTTON_R1))
    {
        int direction = pad_pressed(ORBIS_PAD_BUTTON_R1) ? 1 : -1;
        int next = games_other_host(g_games_host, direction);
        if (next >= 0 && next != g_games_host)
        {
            games_begin_host(next);
            return;
        }
    }

    bool retry = pad_pressed(ORBIS_PAD_BUTTON_SQUARE) ||
                 (state == RpMinion::FAILED && !g_minion.has_list() &&
                  pad_pressed(ORBIS_PAD_BUTTON_CROSS));
    if (retry)
    {
        games_reload();
        return;
    }

    if (!g_minion.has_list())
        return;

    if (games_repeat(ORBIS_PAD_BUTTON_UP))
        games_move(-1);
    if (games_repeat(ORBIS_PAD_BUTTON_DOWN))
        games_move(1);

    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        games_launch_selected();
    else if (pad_pressed(ORBIS_PAD_BUTTON_TRIANGLE))
        games_close_confirm();
}

static void draw_games_busy(RpCanvas &canvas, int state)
{
    const char *title = "SPIELE WERDEN GELADEN";
    const char *line = "PLAY TOGETHER-LAN-ZUGRIFF MUSS AKTIVIERT SEIN";
    if (state == RpMinion::LAUNCHING)
    {
        title = "SPIEL WIRD GESTARTET";
        line = "DIE PS5 OEFFNET DAS AUSGEWAEHLTE SPIEL";
    }
    else if (state == RpMinion::CLOSING)
    {
        title = "SPIEL WIRD GESCHLOSSEN";
        line = "DIE PS5 BEENDET DAS LAUFENDE SPIEL";
    }

    canvas.rect(210, 300, 1500, 440, RP_CARD);
    draw_spinner(canvas, 360, 470, 46, rp_now_ms());
    rp_text(canvas, 470, 360, 3.4f, RP_WHITE, title);

    char host_line[224];
    if (g_games_host >= 0 && g_games_host < (int)g_storage.hosts.size())
    {
        const RpHost &host = g_storage.hosts[g_games_host];
        snprintf(host_line, sizeof(host_line), "PS5: %s (%s)",
                 host.name[0] ? host.name : "PS5", host.address);
    }
    else
        rp_copy(host_line, sizeof(host_line), "PS5: KEINE ADRESSE");

    rp_text(canvas, 470, 430, 2.3f, RP_MUTED, host_line);
    rp_text(canvas, 470, 490, 2.2f, RP_YELLOW, line);
    rp_text(canvas, 470, 560, 1.9f, RP_MUTED,
            "Bitte warten - die PS4 bleibt waehrenddessen bedienbar.");

    rp_draw_footer(canvas, "BITTE WARTEN");
}

static void draw_games_error(RpCanvas &canvas)
{
    const char *message = g_minion.error();
    if (!message[0])
        message = "UNBEKANNTER FEHLER BEIM LADEN DER SPIELE";

    canvas.rect(150, 215, 1620, 660, RP_CARD);
    canvas.rect(150, 215, 8, 660, RP_RED);
    rp_text(canvas, 210, 265, 3.4f, RP_RED, "SPIELE NICHT GELADEN");
    rp_text_wrapped(canvas, 210, 335, 1470, 2.2f, RP_WHITE, message, 32, 3);

    rp_text(canvas, 210, 485, 2.1f, RP_YELLOW, "BITTE PRUEFEN:");
    rp_text(canvas, 210, 525, 2.0f, RP_MUTED,
            "1. PS5 EINGESCHALTET UND MIT DEM NETZ VERBUNDEN");
    rp_text(canvas, 210, 562, 2.0f, RP_MUTED,
            "2. PLAY TOGETHER HOST AUF DER PS5 GESTARTET");
    rp_text(canvas, 210, 599, 2.0f, RP_MUTED,
            "3. LAN-ZUGRIFF IN PLAY TOGETHER AKTIVIERT");
    rp_text(canvas, 210, 636, 2.0f, RP_MUTED,
            "4. PS4 UND PS5 IM SELBEN NETZ - LAN-IP IN REMOTE PLAY PRUEFEN");

    rp_draw_footer(canvas, "QUADRAT ERNEUT   O ZURUECK");
}

static void draw_games(RpCanvas &canvas)
{
    rp_draw_background(canvas);

    char subtitle[224];
    if (g_games_host >= 0 && g_games_host < (int)g_storage.hosts.size())
    {
        const RpHost &host = g_storage.hosts[g_games_host];
        snprintf(subtitle, sizeof(subtitle), "%s - %s",
                 host.name[0] ? host.name : "PS5", host.address);
    }
    else
        rp_copy(subtitle, sizeof(subtitle), "KEINE PS5 IM LAN");
    rp_draw_header(canvas, "SPIELE", subtitle);

    int state = g_minion.state();
    if (state == RpMinion::LISTING || state == RpMinion::LAUNCHING ||
        state == RpMinion::CLOSING)
    {
        draw_games_busy(canvas, state);
        return;
    }
    if (!g_minion.has_list())
    {
        draw_games_error(canvas);
        return;
    }

    char running_title[16] = "";
    uint32_t running_app_id = 0;
    bool running = g_minion.running(running_title, sizeof(running_title), &running_app_id);

    canvas.rect(120, 188, 1680, 56, RP_CARD);
    canvas.rect(120, 188, 6, 56, running ? RP_GREEN : RP_ACCENT_SOFT);
    if (running)
    {
        const char *name = games_running_name(running_title);
        char line[224];
        snprintf(line, sizeof(line), "LAEUFT: %s  (%s)",
                 name ? name : running_title, running_title);
        rp_text_clip(canvas, 152, 202, 1240, 2.1f, RP_GREEN, line);
    }
    else
    {
        rp_text(canvas, 152, 202, 2.1f, RP_MUTED,
                "KEIN SPIEL LAEUFT - X STARTET DIE AUSWAHL");
    }

    int count = g_minion.game_count();
    char right[128];
    if (g_minion.version()[0])
        snprintf(right, sizeof(right), "PLAY TOGETHER %s", g_minion.version());
    else
        rp_copy(right, sizeof(right), "PLAY TOGETHER");
    rp_text_right(canvas, 1770, 194, 1.7f, RP_MUTED, right);

    if (count > 0)
    {
        int last = g_games_scroll + GAMES_ROWS;
        if (last > count)
            last = count;
        snprintf(right, sizeof(right), "%d-%d / %d",
                 g_games_scroll + 1, last, count);
        rp_text_right(canvas, 1770, 218, 1.7f, RP_MUTED, right);
    }

    if (count == 0)
    {
        rp_text(canvas, 152, 320, 2.8f, RP_YELLOW, "KEINE SPIELE GEFUNDEN");
        rp_text(canvas, 152, 380, 2.1f, RP_MUTED,
                "PLAY TOGETHER MELDET EINE LEERE APP-DATENBANK.");
        rp_text(canvas, 152, 420, 2.1f, RP_MUTED,
                "SPIELE AUF DER PS5 INSTALLIEREN UND QUADRAT DRUECKEN.");
    }
    else
    {
        for (int row = 0; row < GAMES_ROWS; row++)
        {
            int index = g_games_scroll + row;
            if (index >= count)
                break;

            const RpMinionGame &game = g_minion.game(index);
            bool selected = index == g_games_selected;
            bool is_running = running && strcmp(running_title, game.title_id) == 0;
            int y = 254 + row * GAMES_ROW_HEIGHT;

            canvas.rect(120, y, 1680, 58, selected ? RP_CARD_SOFT : RP_CARD);
            if (selected)
                canvas.rect(120, y, 6, 58, RP_ACCENT);

            rp_text_clip(canvas, 152, y + 8, 1230, 2.2f,
                         selected ? RP_WHITE : RP_MUTED, game.name);
            rp_text(canvas, 152, y + 33, 1.5f, RP_MUTED, game.title_id);

            const char *platform = strncmp(game.title_id, "PPSA", 4) == 0 ? "PS5" : "PS4";
            rp_text_right(canvas, 1770, y + 16, 2.0f,
                          is_running ? RP_GREEN : RP_MUTED, platform);
            if (is_running)
                rp_text_right(canvas, 1690, y + 16, 2.0f, RP_GREEN, "LAEUFT");
        }
    }

    if (g_games_notice[0] && rp_now_ms() - g_games_notice_time < GAMES_NOTICE_MS)
    {
        rp_text_clip(canvas, 152, 968, 1630, 1.9f,
                     g_games_notice_error ? RP_RED : RP_GREEN, g_games_notice);
    }

    rp_draw_footer(canvas,
                   "X STARTEN   DREIECK SCHLIESSEN   QUADRAT AKTUALISIEREN   L1/R1 HOST   O ZURUECK");
}

/* ------------------------------------------------------------------------- */
/* Hostliste                                                                 */
/* ------------------------------------------------------------------------- */

static void draw_hosts(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "HOSTS", "PS5 IM LAN ODER UEBER PSN");

    int row_y = 210;
    int row_height = 86;
    int gap = 8;
    int count = (int)g_storage.hosts.size();

    for (int index = 0; index < count; index++)
    {
        const RpHost &host = g_storage.hosts[index];
        bool selected = index == g_host_selected;
        canvas.rect(120, row_y, 1680, row_height, selected ? RP_CARD_SOFT : RP_CARD);
        if (selected)
            canvas.rect(120, row_y, 6, row_height, RP_ACCENT);

        char label[96];
        snprintf(label, sizeof(label), "%s", host.name[0] ? host.name : host.address);
        rp_text(canvas, 160, row_y + 12, 2.9f, RP_WHITE, label);
        rp_text(canvas, 160, row_y + 50, 2.0f, RP_MUTED,
                host.remote ? "PSN / INTERNET (HOLEPUNCH)" : host.address);
        rp_text_right(canvas, 1740, row_y + 28, 2.2f,
                      host.remote ? RP_YELLOW : RP_GREEN,
                      host.remote ? "PSN" : "LAN");
        row_y += row_height + gap;
    }

    bool add_selected = g_host_selected == count;
    canvas.rect(120, row_y, 1680, row_height, add_selected ? RP_ACCENT_SOFT : RP_CARD);
    if (add_selected)
        canvas.rect(120, row_y, 6, row_height, RP_ACCENT);
    rp_text(canvas, 160, row_y + 12, 2.9f, add_selected ? RP_WHITE : RP_MUTED,
            "+ PS5 IM LAN HINZUFUEGEN");
    rp_text(canvas, 160, row_y + 50, 1.9f, RP_MUTED,
            "IP-ADRESSE UND 8-STELLIGE PIN DER PS5 EINGEBEN");
    row_y += row_height + gap;

    bool psn_selected = g_host_selected == count + 1;
    canvas.rect(120, row_y, 1680, row_height, psn_selected ? RP_CARD_SOFT : RP_CARD);
    if (psn_selected)
        canvas.rect(120, row_y, 6, row_height, RP_YELLOW);
    rp_text(canvas, 160, row_y + 12, 2.9f, psn_selected ? RP_WHITE : RP_MUTED,
            "PSN-GERAETE / INTERNET");
    rp_text(canvas, 160, row_y + 50, 1.9f, RP_MUTED,
            rp_psn_token_present() ? "PSN-TOKEN GEFUNDEN - PS5 AUSWAEHLEN"
                                   : "PSN-TOKEN UNTER EINSTELLUNGEN IMPORTIEREN");

    if (count == 0)
    {
        rp_text(canvas, 160, 170, 2.1f, RP_YELLOW,
                "NOCH KEIN HOST - ZUERST IM LAN PAIREN, DANACH PSN-GERAET WAEHLEN");
    }

    rp_draw_footer(canvas, "X VERBINDEN/NEU   DREIECK PAIREN   QUADRAT LOESCHEN   OPTIONEN EINSTELLUNGEN   O BEENDEN");
}

static void open_psn_check(int index);

static bool begin_lan_fallback(int index, const char *reason)
{
    if (index < 0 || index >= (int)g_storage.hosts.size())
        return false;
    const RpHost &host = g_storage.hosts[index];
    if (!host.valid || !host.address[0])
        return false;

    g_fallback_host = index;
    rp_copy(g_fallback_reason, sizeof(g_fallback_reason),
            reason && reason[0] ? reason : "PSN-Holepunch fehlgeschlagen.");
    rp_log_write("app", "LAN fallback: host=%s address=%s reason=%s",
                 host.name, host.address, g_fallback_reason);
    g_fallback_time = rp_now_ms();
    g_screen = SCREEN_LAN_FALLBACK;
    return true;
}

static void start_stream_now(int index, bool force_lan = false,
                             const char *fallback_reason = 0)
{
    if (index < 0 || index >= (int)g_storage.hosts.size())
        return;

    RpHost host = g_storage.hosts[index];
    if (!force_lan && host.remote && g_screen != SCREEN_PSN_CHECK)
    {
        open_psn_check(index);
        return;
    }
    if (force_lan)
        host.remote = false;
    rp_log_write("app", "stream start: host=%s transport=%s address=%s",
                 host.name, force_lan ? "lan-fallback" : (host.remote ? "psn" : "lan"),
                 host.address);

    char error[256];
    g_stream_fallback = false;
    g_stream_fallback_time = 0;
    g_backend.stop();
    memset(error, 0, sizeof(error));
    if (!g_backend.start(host, g_storage.settings,
                         &g_audio, error, sizeof(error)))
    {
        if (force_lan)
        {
            char line[192];
            snprintf(line, sizeof(line), "LAN %s: %s", host.address,
                     error[0] ? error : "Unbekannter Fehler");
            message_show("LAN-FALLBACK FEHLGESCHLAGEN", line,
                         fallback_reason && fallback_reason[0]
                             ? fallback_reason : "PSN-Holepunch fehlgeschlagen.",
                         "PSN- und LAN-Verbindung pruefen. Der Host bleibt als PSN-Eintrag gespeichert.",
                         true, MESSAGE_INFO);
            g_message.return_screen = SCREEN_HOSTS;
        }
        else
        {
            message_show("STREAM NICHT GESTARTET", error[0] ? error : "Unbekannter Fehler",
                         "PS5 eingeschaltet? Remote Play aktiv? LAN oder PSN erreichbar?",
                         "Bei PSN: Token, Account-ID und Internetverbindung pruefen.",
                         true, MESSAGE_INFO);
        }
        return;
    }
    g_stream_host = index;
    g_stream_remote = host.remote;
    g_stream_fallback = force_lan;
    g_stream_fallback_time = force_lan ? rp_now_ms() : 0;
    g_backend.set_rumble_target(g_pad);
    g_have_frame = false;
    g_fps_counter = 0;
    g_fps = 0;
    g_fps_time = rp_now_ms();
    g_screen = SCREEN_STREAM;
}

static void open_psn_check(int index)
{
    if (index < 0 || index >= (int)g_storage.hosts.size())
        return;
    const RpHost &host = g_storage.hosts[index];
    rp_log_write("app", "PSN preflight opened: host=%s", host.name);
    rp_psn_preflight(g_storage.settings.account_id_b64, host.duid, &g_psn_check);
    g_psn_check_host = index;
    g_screen = SCREEN_PSN_CHECK;
}

static void send_magic_packet(const uint8_t mac[6])
{
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0)
        return;

    int enabled = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, (const char *)&enabled, sizeof(enabled));

    uint8_t packet[6 + 16 * 6];
    memset(packet, 0xFF, 6);
    for (int copy = 0; copy < 16; copy++)
        memcpy(packet + 6 + copy * 6, mac, 6);

    struct sockaddr_in target;
    memset(&target, 0, sizeof(target));
    target.sin_family = AF_INET;
    target.sin_port = htons(9);
    target.sin_addr.s_addr = inet_addr("255.255.255.255");
    sendto(sock, packet, sizeof(packet), 0, (struct sockaddr *)&target, sizeof(target));
    close(sock);
}

static void start_stream()
{
    if (g_host_selected < 0 || g_host_selected >= (int)g_storage.hosts.size())
        return;

    const RpHost &host = g_storage.hosts[g_host_selected];
    if (!host.remote)
    {
        bool has_mac = false;
        for (int index = 0; index < 6; index++)
            has_mac = has_mac || host.server_mac[index] != 0;

        if (has_mac)
        {
            send_magic_packet(host.server_mac);
            rp_log_write("app", "wake-on-lan sent: %s", host.address);
            g_wake_host = g_host_selected;
            g_wake_time = rp_now_ms();
            g_screen = SCREEN_WAKE;
            return;
        }
    }

    /* start_stream_now leitet Remote-Hosts selbst durch die PSN-Vorpruefung. */
    start_stream_now(g_host_selected);
}

static void open_psn_browser()
{
    if (g_psn_browser.state() == RpPsnBrowser::RUNNING)
    {
        g_screen = SCREEN_PSN;
        return;
    }

    char token[RP_PSN_TOKEN_MAX];
    char error[192];
    if (!rp_psn_read_token(token, sizeof(token), error, sizeof(error)))
    {
        message_show("PSN-TOKEN FEHLT", error,
                     "Datei: /data/ps4remoteplay/psn_token.txt",
                     "Token in chiaki-ng erzeugen und per FTP kopieren. Die PS5 muss im selben PSN-Konto registriert sein.",
                     true, MESSAGE_INFO);
        return;
    }
    if (!g_psn_browser.begin(token))
    {
        message_show("PSN-ABFRAGE NICHT GESTARTET", g_psn_browser.message(),
                     "Bitte warten oder die App neu starten.",
                     "O ZURUECK", true, MESSAGE_INFO);
        return;
    }
    g_psn_selected = 0;
    g_screen = SCREEN_PSN;
}

static void activate_psn_device(int index)
{
    if (index < 0 || index >= g_psn_browser.count())
        return;
    const RpPsnBrowser::Device &device = g_psn_browser.device(index);
    RpHost *host = g_storage.find_by_name(device.name);
    /* Der PSN-Anzeigename und der Name aus dem LAN-Pairing muessen nicht
     * identisch sein. Bei genau einer gespeicherten PS5 ist die Zuordnung
     * eindeutig; bei mehreren bleibt der Name der sichere Schluessel. */
    if (!host && g_storage.hosts.size() == 1)
        host = &g_storage.hosts[0];
    if (!host)
    {
        char line[192];
        snprintf(line, sizeof(line), "PSN-Name: %s", device.name);
        message_show("PS5 NICHT IM LAN GEPAIRT", line,
                     "Die PS5 muss zuerst im LAN gepairt werden; der Name muss uebereinstimmen.",
                     "Danach hier erneut auswaehlen. Nur die PSN-ID reicht fuer den Stream nicht aus.",
                     true, MESSAGE_INFO);
        return;
    }

    host->remote = true;
    rp_psn_duid_to_hex(device.uid, host->duid);
    g_storage.save_hosts();
    rp_log_write("app", "host marked for PSN: %s", host->name);

    char line[192];
    snprintf(line, sizeof(line), "%s ist jetzt fuer PSN / Internet markiert.", host->name);
    message_show("PSN-VERBINDUNG AKTIV", line,
                 "Der Host startet ab jetzt primaer ueber PSN/Holepunch; die LAN-IP bleibt als Fallback gespeichert.",
                 "LAN-Fallback: Bei einem PSN-Fehler wird automatisch die gespeicherte LAN-IP verwendet.",
                 false, MESSAGE_INFO);
}

static void draw_psn(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "PSN / INTERNET", "PS5 UEBER DAS PLAYSTATION NETWORK ERREICHEN");

    int state = g_psn_browser.state();
    int count = g_psn_browser.count();

    if (state == RpPsnBrowser::RUNNING)
    {
        draw_spinner(canvas, RP_UI_WIDTH / 2, 400, 44, rp_now_ms());
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 510, 3.2f, RP_WHITE,
                         "PSN-GERAETELISTE WIRD GELADEN");
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 570, 2.1f, RP_MUTED,
                         "HTTPS-Anfrage an das PlayStation Network. Das kann einige Sekunden dauern.");
        rp_draw_footer(canvas, "O ZURUECK (ABFRAGE LAEUFT WEITER)");
        return;
    }

    if (state == RpPsnBrowser::FAILED)
    {
        rp_text(canvas, 140, 230, 3.0f, RP_RED, "PSN-ABFRAGE FEHLGESCHLAGEN");
        rp_text(canvas, 140, 300, 2.2f, RP_WHITE, g_psn_browser.message());
        rp_text(canvas, 140, 370, 2.0f, RP_MUTED,
                "Token aus chiaki-ng muss die PSN-Scopes besitzen und aktuell sein.");
        rp_text(canvas, 140, 425, 2.0f, RP_MUTED,
                "PS5: Einstellungen -> System -> Remote Play aktivieren.");
        rp_draw_footer(canvas, "DREIECK ERNEUT LADEN   O ZURUECK");
        return;
    }

    int row_y = 215;
    int row_height = 86;
    for (int index = 0; index < count; index++)
    {
        bool selected = index == g_psn_selected;
        canvas.rect(120, row_y, 1680, row_height, selected ? RP_CARD_SOFT : RP_CARD);
        if (selected)
            canvas.rect(120, row_y, 6, row_height, RP_YELLOW);
        char name[96];
        rp_copy(name, sizeof(name), g_psn_browser.device(index).name);
        rp_text(canvas, 160, row_y + 12, 2.9f, RP_WHITE, name);
        rp_text(canvas, 160, row_y + 52, 1.9f, RP_MUTED,
                "REMOTE PLAY AKTIV - X MARKIERT DIESE PS5 FUER INTERNET");
        row_y += row_height + 8;
    }

    if (count == 0)
    {
        rp_text(canvas, 140, 270, 2.6f, RP_YELLOW, "KEINE PS5 IM PSN-KONTO GEFUNDEN");
        rp_text(canvas, 140, 330, 2.1f, RP_MUTED,
                "PS5 einschalten, mit demselben PSN-Konto anmelden und Remote Play aktivieren.");
        rp_text(canvas, 140, 385, 2.1f, RP_MUTED,
                "Danach DREIECK zum erneuten Laden druecken.");
    }
    else
    {
        rp_text(canvas, 140, row_y + 10, 2.0f, RP_MUTED,
                "Nur Geraete, die bereits im LAN gepairt wurden, koennen fuer den Stream markiert werden.");
    }

    rp_draw_footer(canvas, "X FUER PSN MARKIEREN   DREIECK NEU LADEN   O ZURUECK");
}

static void psn_input()
{
    g_psn_browser.poll();

    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_screen = SCREEN_HOSTS;
        g_host_selected = 0;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_TRIANGLE))
    {
        open_psn_browser();
        return;
    }

    int count = g_psn_browser.count();
    if (g_psn_browser.state() != RpPsnBrowser::DONE || count <= 0)
        return;
    if (pad_pressed(ORBIS_PAD_BUTTON_UP))
    {
        if (g_psn_selected > 0)
            g_psn_selected--;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_DOWN))
    {
        if (g_psn_selected + 1 < count)
            g_psn_selected++;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        activate_psn_device(g_psn_selected);
}

static void draw_psn_check(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "PSN-VORPRUEFUNG", "LOKALE VORAUSSETZUNGEN VOR DEM HOLEPUNCH");

    const char *host_name = "PS5";
    if (g_psn_check_host >= 0 && g_psn_check_host < (int)g_storage.hosts.size())
        host_name = g_storage.hosts[g_psn_check_host].name;
    char host_line[128];
    snprintf(host_line, sizeof(host_line), "HOST: %s", host_name);
    rp_text(canvas, 140, 192, 2.7f, RP_WHITE, host_line);

    struct Row
    {
        const char *label;
        bool ok;
        bool optional;
        const char *detail;
    };
    Row rows[] = {
        { "CA-BUNDLE", g_psn_check.ca_ok, false, g_psn_check.ca_detail },
        { "ACCESS-TOKEN", g_psn_check.token_ok, false, g_psn_check.token_detail },
        { "REFRESH-TOKEN", g_psn_check.refresh_ok, g_psn_check.token_ok,
          g_psn_check.refresh_detail },
        { "BASE64-ACCOUNT-ID", g_psn_check.account_ok, false, g_psn_check.account_detail },
        { "PS5-DUID", g_psn_check.duid_ok, false, g_psn_check.duid_detail },
    };

    int y = 245;
    const int row_height = 112;
    for (size_t index = 0; index < sizeof(rows) / sizeof(rows[0]); index++)
    {
        const Row &row = rows[index];
        bool optional = row.optional && !row.ok;
        RpColor status_color = row.ok ? RP_GREEN : (optional ? RP_YELLOW : RP_RED);
        const char *status = row.ok ? "OK" : (optional ? "OPTIONAL" : "FEHLT");

        canvas.rect(120, y, 1680, row_height - 8, RP_CARD);
        canvas.rect(120, y, 6, row_height - 8, status_color);
        rp_text(canvas, 160, y + 14, 2.7f, RP_WHITE, row.label);
        rp_text_right(canvas, 1740, y + 16, 2.5f, status_color, status);
        rp_text(canvas, 160, y + 58, 1.9f, RP_MUTED, row.detail);
        y += row_height;
    }

    if (g_psn_check.ready())
    {
        if (g_psn_check.refresh_ok)
        {
            rp_text(canvas, 140, y + 10, 2.8f, RP_GREEN,
                    "VORPRUEFUNG OK - X STARTET DIE PSN-VERBINDUNG");
        }
        else
        {
            rp_text(canvas, 140, y + 10, 2.6f, RP_YELLOW,
                    "START BEREIT - OHNE REFRESH-TOKEN KEINE AUTOMATISCHE ERNEUERUNG");
        }
    }
    else
    {
        rp_text(canvas, 140, y + 10, 2.8f, RP_RED,
                "VORPRUEFUNG UNVOLLSTAENDIG - X PRUEFT ERNEUT");
    }
    rp_text(canvas, 140, y + 58, 1.9f, RP_MUTED,
            "Token-Ablauf und PSN-Erreichbarkeit werden erst beim Verbindungsaufbau geprueft.");

    rp_draw_footer(canvas, g_psn_check.ready()
            ? "X STARTET PSN   DREIECK ERNEUT PRUEFEN   O ZURUECK"
            : "X ERNEUT PRUEFEN   O ZURUECK");
}

static void psn_check_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_screen = SCREEN_HOSTS;
        g_host_selected = 0;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_TRIANGLE))
    {
        open_psn_check(g_psn_check_host);
        return;
    }
    if (!pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        return;

    if (g_psn_check.ready())
        start_stream_now(g_psn_check_host);
    else
        open_psn_check(g_psn_check_host);
}

/* ------------------------------------------------------------------------- */
/* Einstellungen                                                             */
/* ------------------------------------------------------------------------- */

static const int BITRATES[] = { 5, 10, 15, 20, 25, 30, 40, 50 };
#define BITRATE_COUNT ((int)(sizeof(BITRATES) / sizeof(BITRATES[0])))

static void settings_adjust(int direction)
{
    RpSettings &settings = g_storage.settings;
    if (g_host_selected == 0)
    {
        if (settings.width == 1920)
        {
            settings.width = 1280;
            settings.height = 720;
        }
        else
        {
            settings.width = 1920;
            settings.height = 1080;
        }
    }
    else if (g_host_selected == 1)
    {
        settings.fps = settings.fps == 60 ? 30 : 60;
    }
    else if (g_host_selected == 2)
    {
        int index = 0;
        for (int candidate = 0; candidate < BITRATE_COUNT; candidate++)
        {
            if (BITRATES[candidate] == settings.bitrate_mbps)
                index = candidate;
        }
        index += direction;
        if (index < 0) index = 0;
        if (index >= BITRATE_COUNT) index = BITRATE_COUNT - 1;
        settings.bitrate_mbps = BITRATES[index];
    }
    else if (g_host_selected == 3)
    {
        settings.volume += direction * 10;
        if (settings.volume < 0) settings.volume = 0;
        if (settings.volume > 100) settings.volume = 100;
    }
    g_storage.save_settings();
}

static void draw_settings(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "EINSTELLUNGEN", "GILT FUER NEUE VERBINDUNGEN");

    static const char *labels[] = {
        "AUFLOESUNG", "BILDRATE", "BITRATE", "LAUTSTAERKE", "PSN-ACCOUNT-ID",
        "PSN-TOKEN", "ZURUECK"
    };
    char values[7][96];
    snprintf(values[0], sizeof(values[0]), "%d X %d", g_storage.settings.width, g_storage.settings.height);
    snprintf(values[1], sizeof(values[1]), "%d FPS", g_storage.settings.fps);
    snprintf(values[2], sizeof(values[2]), "%d MBIT/S", g_storage.settings.bitrate_mbps);
    snprintf(values[3], sizeof(values[3]), "%d %%", g_storage.settings.volume);
    if (g_storage.settings.account_id_b64[0])
        snprintf(values[4], sizeof(values[4]), "%.8s...", g_storage.settings.account_id_b64);
    else
        rp_copy(values[4], sizeof(values[4]), "FEHLT - X ZUM EINGEBEN");
    if (rp_psn_token_present())
        rp_copy(values[5], sizeof(values[5]), "VORHANDEN");
    else
        rp_copy(values[5], sizeof(values[5]), "FEHLT - SIEHE HINWEIS");
    rp_copy(values[6], sizeof(values[6]), "");

    int y = 190;
    for (int row = 0; row < 7; row++)
    {
        bool selected = row == g_host_selected;
        int height = 82;
        canvas.rect(120, y, 1680, height, selected ? RP_CARD_SOFT : RP_CARD);
        if (selected)
            canvas.rect(120, y, 6, height, RP_ACCENT);
        rp_text(canvas, 160, y + 18, 2.7f, RP_WHITE, labels[row]);
        if (row < 6)
            rp_text(canvas, 900, y + 18, 2.7f,
                    row == 5 && !rp_psn_token_present() ? RP_RED
                                                        : (selected ? RP_GREEN : RP_MUTED),
                    values[row]);
        if (row < 4 && selected)
            rp_text(canvas, 160, y + 52, 1.8f, RP_MUTED, "LINKS/RECHTS AENDERN");
        if (row == 4 && selected)
            rp_text(canvas, 160, y + 52, 1.8f, RP_MUTED, "X: BASE64-ACCOUNT-ID EINGEBEN");
        if (row == 5 && selected)
            rp_text(canvas, 160, y + 52, 1.8f, RP_MUTED, "X: TOKEN-DATEI UND HINWEIS ANZEIGEN");
        y += height + 8;
    }

    rp_text(canvas, 120, 885, 1.9f, RP_MUTED,
            "ACCOUNT-ID: CHIAKI-NG PSN ACCOUNT ID (BASE64)   TOKEN: /data/ps4remoteplay/psn_token.txt");
    rp_draw_footer(canvas, "X AENDERN   LINKS/RECHTS WERT   O ZURUECK");
}

static void settings_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE) || pad_pressed(ORBIS_PAD_BUTTON_OPTIONS))
    {
        g_screen = SCREEN_HOSTS;
        g_host_selected = 0;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_UP))
    {
        if (g_host_selected > 0)
            g_host_selected--;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_DOWN))
    {
        if (g_host_selected < 6)
            g_host_selected++;
    }
    if (g_host_selected == 6)
    {
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        {
            g_screen = SCREEN_HOSTS;
            g_host_selected = 0;
        }
        return;
    }
    if (g_host_selected == 5)
    {
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        {
            message_show("PSN-TOKEN",
                         rp_psn_token_present() ? "Token-Datei ist vorhanden."
                                                : "Token-Datei fehlt oder ist leer.",
                         "Pfad: /data/ps4remoteplay/psn_token.txt",
                         "Token in chiaki-ng erzeugen und per FTP kopieren. Die App erzeugt keinen PSN-Login.",
                         !rp_psn_token_present(), MESSAGE_INFO);
        }
        return;
    }
    if (g_host_selected == 4)
    {
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
            keypad_open(KEYPAD_ACCOUNT, "PSN-ACCOUNT-ID (BASE64)", ACCOUNT_KEYS, 8, 32,
                        g_storage.settings.account_id_b64);
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_LEFT))
        settings_adjust(-1);
    if (pad_pressed(ORBIS_PAD_BUTTON_RIGHT))
        settings_adjust(1);
    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        settings_adjust(1);
}

/* ------------------------------------------------------------------------- */
/* Meldungen                                                                 */
/* ------------------------------------------------------------------------- */

static void message_show(const char *title, const char *line1, const char *line2,
                         const char *hint, bool error, int action)
{
    memset(&g_message, 0, sizeof(g_message));
    rp_copy(g_message.title, sizeof(g_message.title), title);
    rp_copy(g_message.line1, sizeof(g_message.line1), line1);
    rp_copy(g_message.line2, sizeof(g_message.line2), line2);
    rp_copy(g_message.hint, sizeof(g_message.hint), hint);
    g_message.error = error;
    g_message.action = action;
    if (g_screen != SCREEN_MESSAGE)
        g_message.return_screen = g_screen;
    rp_log_write(error ? "app E" : "app", "message: %s | %s | %s | %s",
                 g_message.title, g_message.line1, g_message.line2, g_message.hint);
    g_screen = SCREEN_MESSAGE;
}

static void message_input()
{
    bool cancel = pad_pressed(ORBIS_PAD_BUTTON_CIRCLE);
    if (!cancel && !pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        return;

    if (!cancel && g_message.action == MESSAGE_DELETE_HOST)
    {
        g_storage.remove_at(g_message.host_index);
        g_storage.save_hosts();
        g_host_selected = 0;
        g_screen = SCREEN_HOSTS;
        return;
    }

    if (!cancel && g_message.action == MESSAGE_CLOSE_GAME)
    {
        uint32_t app_id = g_message.app_id;
        g_screen = SCREEN_GAMES;
        if (app_id && !g_minion.begin_close(app_id))
            games_notice("SCHLIESSEN KONNTE NICHT GESTARTET WERDEN", true);
        return;
    }

    int target = g_message.return_screen;
    if (target < SCREEN_HOME || target > SCREEN_GAMES)
        target = SCREEN_HOSTS;
    if (target == SCREEN_HOSTS)
        g_host_selected = 0;
    else if (target == SCREEN_JOIN_SETUP)
        g_join_selected = 5;
    g_screen = (Screen)target;
}

/* ------------------------------------------------------------------------- */
/* Stream                                                                    */
/* ------------------------------------------------------------------------- */

static void draw_stream(RpCanvas &canvas)
{
    bool fresh = false;
    if (g_frame_buffer && g_backend.copy_frame(g_frame_buffer, RP_UI_WIDTH * RP_UI_HEIGHT * 4))
    {
        g_have_frame = true;
        fresh = true;
    }
    if (g_have_frame)
        g_video.blit_bgra(g_frame_buffer);

    if (!g_have_frame)
    {
        rp_draw_background(canvas);
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 430, 4.2f, RP_WHITE,
                         g_stream_remote ? "VERBINDE UEBER PSN" : "VERBINDE MIT PS5");
        char status[256];
        g_backend.get_status(status, sizeof(status));
        rp_text_centered(canvas, RP_UI_WIDTH / 2, 510, 2.4f, RP_MUTED, status);
        draw_spinner(canvas, RP_UI_WIDTH / 2, 650, 40, rp_now_ms());
    }

    if (fresh)
        g_fps_counter++;

    uint32_t now = rp_now_ms();
    if (now - g_fps_time >= 1000)
    {
        g_fps = g_fps_counter;
        g_fps_counter = 0;
        g_fps_time = now;
    }

    /* Dezente Statusleiste, damit die App auch waehrend des Streams
     * erkennbar bleibt und der Nutzer weiss, wie er zurueckkommt. */
    char line[160];
    snprintf(line, sizeof(line), "LIVE  %s  %d FPS  %d MBIT/S", g_backend.host_name(),
             g_fps, g_storage.settings.bitrate_mbps);
    canvas.rect(24, 24, 560, 42, RP_BLACK);
    rp_text(canvas, 40, 36, 2.1f, RP_GREEN, line);

    if (g_stream_fallback &&
        (!g_have_frame || now - g_stream_fallback_time < 10000))
    {
        char fallback_line[192];
        snprintf(fallback_line, sizeof(fallback_line),
                 "LAN-FALLBACK AKTIV: PSN FEHLGESCHLAGEN - %s",
                 g_backend.host_address());
        canvas.rect(24, 76, 1200, 42, RP_BLACK);
        rp_text(canvas, 40, 88, 1.9f, RP_YELLOW, fallback_line);
    }

    canvas.rect(24, RP_UI_HEIGHT - 66, 820, 42, RP_BLACK);
    rp_text(canvas, 40, RP_UI_HEIGHT - 54, 2.0f,
            g_pad_present ? RP_MUTED : RP_RED,
            g_pad_present ? "L1+R1+OPTIONS: STREAM BEENDEN" : "CONTROLLER GETRENNT - BITTE VERBINDEN");

    if (g_backend.login_pin_required() && !g_keypad.active)
        keypad_open(KEYPAD_LOGIN_PIN, "PIN VOM PS5-BILDSCHIRM", DIGITS, 5, 8, 0);
}

static void stream_input()
{
    if (g_backend.start_failed())
    {
        char error[192];
        g_backend.get_start_error(error, sizeof(error));
        g_backend.stop();
        g_have_frame = false;

        /* Der PSN-Thread meldet seinen Fehler asynchron. Wenn die LAN-IP aus
         * dem Pairing noch gespeichert ist, erst die sichtbare Fallback-Seite
         * zeigen und danach denselben Host ueber LAN starten. */
        if (g_stream_remote && begin_lan_fallback(g_stream_host, error))
            return;

        if (g_stream_remote)
        {
            message_show("PSN-VERBINDUNG FEHLGESCHLAGEN", error,
                         "Keine LAN-Adresse fuer einen automatischen Fallback gespeichert.",
                         "PSN-Token, Account-ID und Internetverbindung pruefen oder den Host im LAN pairen.",
                         true, MESSAGE_INFO);
        }
        else
        {
            message_show("VERBINDUNG FEHLGESCHLAGEN", error,
                         "PS5 eingeschaltet? Remote Play aktiv? LAN erreichbar?",
                         "X ZURUECK ZUR HOSTLISTE",
                         true, MESSAGE_INFO);
        }
        g_message.return_screen = SCREEN_HOSTS;
        return;
    }

    if (g_backend.quit_pending())
    {
        char reason[128];
        rp_copy(reason, sizeof(reason), g_backend.quit_reason());
        g_backend.stop();
        g_have_frame = false;
        message_show("VERBINDUNG BEENDET", reason[0] ? reason : "Die PS5 hat die Sitzung beendet.",
                     "Remote Play auf der PS5 pruefen und erneut verbinden.",
                     "X ZURUECK ZUR HOSTLISTE", false, MESSAGE_INFO);
        g_message.return_screen = SCREEN_HOSTS;
        return;
    }

    if (g_pad_present)
    {
        uint32_t buttons = g_pad_data.buttons;
        bool combo = (buttons & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 |
                                 ORBIS_PAD_BUTTON_OPTIONS)) ==
                     (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1 | ORBIS_PAD_BUTTON_OPTIONS);
        if (combo && pad_pressed(ORBIS_PAD_BUTTON_OPTIONS))
        {
            g_backend.stop();
            g_have_frame = false;
            g_screen = SCREEN_HOSTS;
            g_host_selected = 0;
            return;
        }
        g_backend.set_controller(g_pad_data);
    }
    else
    {
        g_backend.release_controller();
    }
}

/* ------------------------------------------------------------------------- */
/* Hauptschleife                                                             */
/* ------------------------------------------------------------------------- */

static void draw_pairing(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "PAIRING", "PS5 BESTAETIGT DEN PIN");

    canvas.rect(210, 290, 1500, 410, RP_CARD);
    draw_spinner(canvas, 360, 430, 42, rp_now_ms());

    char line[192];
    rp_text(canvas, 450, 350, 3.4f, RP_WHITE, "VERBINDE MIT PS5");
    rp_text(canvas, 450, 420, 2.5f, RP_MUTED, g_pair_address);
    g_pairing.get_message(line, sizeof(line));
    rp_text(canvas, 450, 480, 2.4f, RP_YELLOW, line);
    rp_text(canvas, 450, 550, 2.1f, RP_MUTED,
            "Die PS5 zeigt einen 8-stelligen PIN. Dieser Bildschirm wartet auf die Antwort.");

    rp_draw_footer(canvas, "O ABBRECHEN");
}

static void pairing_input()
{
    g_pairing.poll();
    int state = g_pairing.state();
    if (state == RpPairing::SUCCESS && !g_pairing_handled)
    {
        g_pairing_handled = true;
        g_storage.add_or_update(g_pairing.result());
        g_storage.save_hosts();
        char text[160];
        snprintf(text, sizeof(text), "%s wurde gespeichert.", g_pairing.result().name);
        message_show("PAIRING ERFOLGREICH", text,
                     "Jetzt mit X verbinden. Die PS5 muss dafuer eingeschaltet sein.",
                     "X ZUR HOSTLISTE", false, MESSAGE_INFO);
        g_message.return_screen = SCREEN_HOSTS;
        return;
    }
    if (state == RpPairing::FAILED)
    {
        char message[192];
        g_pairing.get_message(message, sizeof(message));
        g_pairing_handled = true;
        message_show("PAIRING FEHLGESCHLAGEN", message,
                     "PIN, IP-ADRESSE und PSN-Account-ID pruefen.",
                     "Die Account-ID findest du in chiaki-ng unter Einstellungen.",
                     true, MESSAGE_INFO);
        g_message.return_screen = SCREEN_HOSTS;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_pairing.cancel();
        g_screen = SCREEN_HOSTS;
        g_host_selected = 0;
    }
}

static void hosts_input()
{
    int count = (int)g_storage.hosts.size();
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_running = false;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_UP))
    {
        if (g_host_selected > 0)
            g_host_selected--;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_DOWN))
    {
        if (g_host_selected < count + 1)
            g_host_selected++;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_OPTIONS))
    {
        g_host_selected = 0;
        g_screen = SCREEN_SETTINGS;
        return;
    }
    if (g_host_selected == count)
    {
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
        {
            g_pair_address[0] = 0;
            keypad_open(KEYPAD_HOST_ADDRESS, "PS5-IP-ADRESSE", ADDRESS_KEYS, 4, 63, 0);
        }
        return;
    }
    if (g_host_selected == count + 1)
    {
        if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
            open_psn_browser();
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS))
    {
        start_stream();
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_TRIANGLE))
    {
        rp_copy(g_pair_address, sizeof(g_pair_address), g_storage.hosts[g_host_selected].address);
        keypad_open(KEYPAD_PAIR_PIN, "PIN VON DER PS5", DIGITS, 5, 8, 0);
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_SQUARE))
    {
        memset(&g_message, 0, sizeof(g_message));
        rp_copy(g_message.title, sizeof(g_message.title), "HOST LOESCHEN?");
        rp_copy(g_message.line1, sizeof(g_message.line1), g_storage.hosts[g_host_selected].name);
        rp_copy(g_message.line2, sizeof(g_message.line2), g_storage.hosts[g_host_selected].address);
        rp_copy(g_message.hint, sizeof(g_message.hint),
                "X LOESCHT DEN EINTRAG, O BRICHT AB. DIE PS5 BLEIBT UNVERAENDERT.");
        g_message.error = true;
        g_message.action = MESSAGE_DELETE_HOST;
        g_message.host_index = g_host_selected;
        g_message.return_screen = SCREEN_HOSTS;
        g_screen = SCREEN_MESSAGE;
    }
}

static void draw_lan_fallback(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "LAN-FALLBACK", "PSN NICHT ERREICHBAR - LAN-IP WIRD VERWENDET");

    const char *host_name = "PS5";
    const char *host_address = "";
    if (g_fallback_host >= 0 && g_fallback_host < (int)g_storage.hosts.size())
    {
        const RpHost &host = g_storage.hosts[g_fallback_host];
        host_name = host.name;
        host_address = host.address;
    }

    canvas.rect(150, 255, 1620, 500, RP_CARD);
    draw_spinner(canvas, 285, 400, 40, rp_now_ms());

    rp_text(canvas, 375, 300, 3.2f, RP_WHITE, "PSN-HOLEPUNCH FEHLGESCHLAGEN");
    char reason[220];
    snprintf(reason, sizeof(reason), "PSN: %s",
             g_fallback_reason[0] ? g_fallback_reason : "Unbekannter Fehler");
    rp_text(canvas, 375, 355, 1.9f, RP_MUTED, reason);

    char address_line[128];
    snprintf(address_line, sizeof(address_line), "LAN-ADRESSE: %s",
             host_address[0] ? host_address : "(keine Adresse)");
    rp_text(canvas, 375, 415, 2.4f, RP_GREEN, address_line);
    char host_line[128];
    snprintf(host_line, sizeof(host_line), "PS5: %s", host_name);
    rp_text(canvas, 375, 460, 2.0f, RP_WHITE, host_line);
    rp_text(canvas, 375, 515, 2.2f, RP_YELLOW,
            "Der Stream wird ueber die gespeicherte LAN-Adresse gestartet.");

    uint32_t elapsed = rp_now_ms() - g_fallback_time;
    int remaining = elapsed < LAN_FALLBACK_DELAY_MS
        ? (int)((LAN_FALLBACK_DELAY_MS - elapsed + 999) / 1000) : 0;
    char auto_line[128];
    snprintf(auto_line, sizeof(auto_line),
             "AUTOMATISCHER LAN-START IN %d SEKUNDEN", remaining);
    rp_text(canvas, 375, 575, 2.1f, RP_WHITE, auto_line);
    rp_text(canvas, 375, 630, 1.9f, RP_MUTED,
            "Der PSN-Eintrag bleibt gespeichert und kann spaeter erneut verwendet werden.");

    rp_draw_footer(canvas, "X SOFORT STARTEN   O ABBRECHEN");
}

static void lan_fallback_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_fallback_host = -1;
        g_screen = SCREEN_HOSTS;
        g_host_selected = 0;
        return;
    }

    bool immediate = pad_pressed(ORBIS_PAD_BUTTON_CROSS);
    if (!immediate && rp_now_ms() - g_fallback_time < LAN_FALLBACK_DELAY_MS)
        return;

    int index = g_fallback_host;
    char reason[192];
    rp_copy(reason, sizeof(reason), g_fallback_reason);
    g_fallback_host = -1;
    start_stream_now(index, true, reason);
}

static void draw_message_screen(RpCanvas &canvas)
{
    rp_draw_message(canvas, g_message.title, g_message.line1, g_message.line2,
                    g_message.hint, g_message.error);
    rp_text(canvas, 270, 720, 2.0f, RP_MUTED, "X / O ZURUECK");
}

static void draw_wake(RpCanvas &canvas)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, "WAKE-ON-LAN", "PS5 AUS DEM RESTMODUS HOLEN");

    canvas.rect(210, 310, 1500, 380, RP_CARD);
    draw_spinner(canvas, 360, 450, 42, rp_now_ms());
    rp_text(canvas, 450, 350, 3.4f, RP_WHITE, "PS5 WIRD GEWECKT");

    if (g_wake_host >= 0 && g_wake_host < (int)g_storage.hosts.size())
    {
        rp_text(canvas, 450, 420, 2.4f, RP_MUTED, g_storage.hosts[g_wake_host].address);
    }
    rp_text(canvas, 450, 480, 2.2f, RP_YELLOW,
            "Magic Packet gesendet. Die PS5 braucht einige Sekunden.");
    rp_text(canvas, 450, 540, 2.0f, RP_MUTED,
            "Remote Play im Restmodus und 'Mit Internet verbunden bleiben' muessen aktiv sein.");

    rp_draw_footer(canvas, "X SOFORT VERBINDEN   O ABBRECHEN");
}

static void wake_input()
{
    if (pad_pressed(ORBIS_PAD_BUTTON_CIRCLE))
    {
        g_screen = SCREEN_HOSTS;
        g_host_selected = 0;
        return;
    }
    if (pad_pressed(ORBIS_PAD_BUTTON_CROSS) || rp_now_ms() - g_wake_time >= 5000)
    {
        int index = g_wake_host;
        g_screen = SCREEN_HOSTS;
        start_stream_now(index);
    }
}

int main(void)
{
    char error[256];
    memset(error, 0, sizeof(error));

    sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    sceNetInit();
    rp_log_init();
    rp_psn_curl_init();

    if (!rp_psn_prepare_ca(error, sizeof(error)))
        rp_log_write("app E", "CA-Bundle: %s", error);
    else
        rp_log_write("app", "CA-Bundle: %s", RP_CA_FILE);

    if (chiaki_lib_init() != CHIAKI_ERR_SUCCESS)
        rp_log_write("app E", "chiaki_lib_init fehlgeschlagen");

    g_storage.load();
    g_storage.save_settings();

    if (!g_video.init(error, sizeof(error)))
    {
        rp_log_write("app E", "VideoOut: %s", error);
        rp_log_close();
        return 1;
    }

    g_frame_buffer = (uint8_t *)malloc(RP_UI_WIDTH * RP_UI_HEIGHT * 4);
    if (!g_frame_buffer)
    {
        rp_log_write("app E", "Kein Speicher fuer den Framebuffer");
        g_video.shutdown();
        rp_log_close();
        return 1;
    }

    pad_start();
    if (!g_pad_present)
    {
        message_show("KEIN CONTROLLER",
                     "Die App konnte keinen DS4 oeffnen.",
                     "Controller einschalten und die App neu starten.",
                     "Ohne Controller ist keine Bedienung moeglich.", true, MESSAGE_INFO);
    }

    g_fps_time = rp_now_ms();
    uint32_t last_tick = g_fps_time;

    while (g_running)
    {
        pad_poll();
        g_pairing.poll();
        {
            /* Die Suche laeuft auch im Beitrittsbildschirm, damit die Zeile
             * IN DER NAEHE sofort die gefundenen Hosts zeigt. Nur dort und in
             * der Hostliste aktiv; ein Meldungsfenster behaelt den Rueckweg.
             * Scheitert der Socket, wird es alle drei Sekunden erneut versucht. */
            static uint32_t discovery_retry_at = 0;
            int screen = g_screen == SCREEN_MESSAGE ? g_message.return_screen : g_screen;
            bool wants = screen == SCREEN_JOIN_SETUP || screen == SCREEN_JOIN_NEARBY;
            if (wants && !g_discovery.active())
            {
                uint32_t now = rp_now_ms();
                if (discovery_retry_at == 0 ||
                    (uint32_t)(now - discovery_retry_at) >= 3000)
                {
                    g_discovery.set_hint(g_storage.settings.join_address);
                    if (g_discovery.start())
                        discovery_retry_at = 0;
                    else
                        discovery_retry_at = now + 3000;
                }
            }
            else if (!wants)
            {
                if (g_discovery.active())
                    g_discovery.stop();
                discovery_retry_at = 0;
            }
            else
            {
                discovery_retry_at = 0;
            }
        }
        if (g_discovery.active())
            g_discovery.poll();

        if (g_keypad.active)
        {
            keypad_input();
        }
        else
        {
            switch (g_screen)
            {
                case SCREEN_HOME: home_input(); break;
                case SCREEN_HOSTS: hosts_input(); break;
                case SCREEN_SETTINGS: settings_input(); break;
                case SCREEN_PSN: psn_input(); break;
                case SCREEN_PSN_CHECK: psn_check_input(); break;
                case SCREEN_PAIRING: pairing_input(); break;
                case SCREEN_LAN_FALLBACK: lan_fallback_input(); break;
                case SCREEN_STREAM: stream_input(); break;
                case SCREEN_MESSAGE: message_input(); break;
                case SCREEN_WAKE: wake_input(); break;
                case SCREEN_JOIN_SETUP: join_setup_input(); break;
                case SCREEN_JOIN_NEARBY: nearby_input(); break;
                case SCREEN_JOIN_QR: join_qr_input(); break;
                case SCREEN_JOIN: join_input(); break;
                case SCREEN_GAMES: games_input(); break;
            }
        }

        if (g_screen == SCREEN_JOIN_QR)
            qr_tick();

        g_video.begin_frame();
        switch (g_screen)
        {
            case SCREEN_HOME: draw_home(g_video); break;
            case SCREEN_HOSTS: draw_hosts(g_video); break;
            case SCREEN_SETTINGS: draw_settings(g_video); break;
            case SCREEN_PSN: draw_psn(g_video); break;
            case SCREEN_PSN_CHECK: draw_psn_check(g_video); break;
            case SCREEN_PAIRING: draw_pairing(g_video); break;
            case SCREEN_LAN_FALLBACK: draw_lan_fallback(g_video); break;
            case SCREEN_STREAM: draw_stream(g_video); break;
            case SCREEN_MESSAGE: draw_message_screen(g_video); break;
            case SCREEN_WAKE: draw_wake(g_video); break;
            case SCREEN_JOIN_SETUP: draw_join_setup(g_video); break;
            case SCREEN_JOIN_NEARBY: draw_join_nearby(g_video); break;
            case SCREEN_JOIN_QR: draw_join_qr(g_video); break;
            case SCREEN_JOIN: draw_join(g_video); break;
            case SCREEN_GAMES: draw_games(g_video); break;
        }
        if (g_keypad.active)
            draw_keypad(g_video);

        g_video.present();

        uint32_t now = rp_now_ms();
        if (now - last_tick < 16)
            sceKernelUsleep(4000);
        last_tick = rp_now_ms();
    }

    g_discovery.stop();
    g_backend.stop();
    g_audio.stop();
    rp_camera_close();
    g_video.shutdown();
    free(g_frame_buffer);
    g_frame_buffer = 0;
    if (g_pad >= 0)
        scePadClose(g_pad);
    rp_log_write("app", "exit");
    rp_log_close();
    return 0;
}
