/*
 * Zeichenhelfer fuer die Remote-Play-Oberflaeche.
 *
 * Die UI zeichnet gegen eine abstrakte Canvas-
 * Schnittstelle. Auf der PS4 ist das der VideoOut-Framebuffer, wodurch sich
 * dieselben Funktionen auch auf dem PC testen lassen.
 */

#pragma once

#include "app.h"
#include "stb_easy_font.h"

/* Farbpalette: dunkles Blau wie das Konzept, mit klaren Signaltoenen. */
static const RpColor RP_BG = { 9, 15, 27 };
static const RpColor RP_CARD = { 19, 29, 48 };
static const RpColor RP_CARD_SOFT = { 26, 39, 64 };
static const RpColor RP_ACCENT = { 43, 112, 224 };
static const RpColor RP_ACCENT_SOFT = { 25, 55, 105 };
static const RpColor RP_WHITE = { 233, 239, 252 };
static const RpColor RP_MUTED = { 132, 148, 181 };
static const RpColor RP_GREEN = { 104, 235, 165 };
static const RpColor RP_RED = { 248, 126, 126 };
static const RpColor RP_YELLOW = { 246, 202, 106 };
static const RpColor RP_BLACK = { 0, 0, 0 };

struct RpCanvas
{
    virtual ~RpCanvas() {}
    virtual void fill(const RpColor &color) = 0;
    virtual void rect(int x, int y, int width, int height, const RpColor &color) = 0;
};

static void rp_text(RpCanvas &canvas, int x, int y, float scale, const RpColor &color, const char *text)
{
    static unsigned char vertices[128 * 1024];
    unsigned char white[4] = { 255, 255, 255, 255 };
    if (!text)
        return;

    int quads = stb_easy_font_print(0.0f, 0.0f, (char *)text, white, vertices, sizeof(vertices));
    struct Vertex { float x; float y; float z; unsigned char color[4]; };
    Vertex *vertex = (Vertex *)vertices;

    for (int index = 0; index < quads; index++)
    {
        Vertex *corner = vertex + index * 4;
        float min_x = corner[0].x, max_x = corner[0].x;
        float min_y = corner[0].y, max_y = corner[0].y;
        for (int point = 1; point < 4; point++)
        {
            if (corner[point].x < min_x) min_x = corner[point].x;
            if (corner[point].x > max_x) max_x = corner[point].x;
            if (corner[point].y < min_y) min_y = corner[point].y;
            if (corner[point].y > max_y) max_y = corner[point].y;
        }
        int left = x + (int)(min_x * scale);
        int top = y + (int)(min_y * scale);
        int width = (int)((max_x - min_x) * scale) + 1;
        int height = (int)((max_y - min_y) * scale) + 1;
        if (width > 0 && height > 0)
            canvas.rect(left, top, width, height, color);
    }
}

static int rp_text_width(const char *text, float scale)
{
    return (int)(stb_easy_font_width((char *)(text ? text : "")) * scale);
}

static inline void rp_text_centered(RpCanvas &canvas, int center_x, int y, float scale, const RpColor &color, const char *text)
{
    rp_text(canvas, center_x - rp_text_width(text, scale) / 2, y, scale, color, text);
}

static void rp_text_right(RpCanvas &canvas, int right_x, int y, float scale, const RpColor &color, const char *text)
{
    rp_text(canvas, right_x - rp_text_width(text, scale), y, scale, color, text);
}

/* Text auf eine Pixelbreite kuerzen; der Rest wird mit "..." markiert. */
static void rp_text_clip(RpCanvas &canvas, int x, int y, int max_width, float scale,
                         const RpColor &color, const char *text)
{
    if (!text)
        return;
    if (rp_text_width(text, scale) <= max_width)
    {
        rp_text(canvas, x, y, scale, color, text);
        return;
    }

    char buffer[256];
    rp_copy(buffer, sizeof(buffer), text);
    int length = (int)strlen(buffer);
    const char *dots = "...";
    while (length > 3 &&
           rp_text_width(buffer, scale) + rp_text_width(dots, scale) > max_width)
        buffer[--length] = 0;
    rp_append(buffer, sizeof(buffer), dots);
    rp_text(canvas, x, y, scale, color, buffer);
}

/* Wie rp_text_clip, zeigt aber das Ende des Textes. Fuer lange Join-Links
 * bleiben so Host-Pfad und Invite-Key sichtbar. */
static void rp_text_tail(RpCanvas &canvas, int x, int y, int max_width, float scale,
                         const RpColor &color, const char *text)
{
    if (!text)
        return;
    if (rp_text_width(text, scale) <= max_width)
    {
        rp_text(canvas, x, y, scale, color, text);
        return;
    }

    const char *cursor = text;
    while (*cursor &&
           rp_text_width(cursor, scale) + rp_text_width("...", scale) > max_width)
        cursor++;
    char buffer[256];
    snprintf(buffer, sizeof(buffer), "...%s", cursor);
    rp_text(canvas, x, y, scale, color, buffer);
}

/* Einfacher Wortumbruch fuer Fehlermeldungen und Hinweiskaesten. */
static void rp_text_wrapped(RpCanvas &canvas, int x, int y, int max_width, float scale,
                            const RpColor &color, const char *text, int line_height,
                            int max_lines)
{
    if (!text || max_lines <= 0)
        return;

    char line[256] = "";
    const char *cursor = text;
    int lines = 0;

    while (*cursor && lines < max_lines)
    {
        while (*cursor == ' ')
            cursor++;
        if (!*cursor)
            break;

        const char *word_end = cursor;
        while (*word_end && *word_end != ' ')
            word_end++;
        int word_length = (int)(word_end - cursor);

        char candidate[512];
        if (line[0])
            snprintf(candidate, sizeof(candidate), "%s %.*s", line, word_length, cursor);
        else
            snprintf(candidate, sizeof(candidate), "%.*s", word_length, cursor);

        if (line[0] && rp_text_width(candidate, scale) > max_width)
        {
            rp_text(canvas, x, y, scale, color, line);
            y += line_height;
            lines++;
            line[0] = 0;
            continue;
        }

        rp_copy(line, sizeof(line), candidate);
        cursor = word_end;
    }

    if (line[0] && lines < max_lines)
        rp_text(canvas, x, y, scale, color, line);
}

/* Der Name ist Teil des Markenauftritts: ein wandernder Lichtstreifen und
 * ein langsames Atmen halten den Startbildschirm lebendig, ohne teure
 * Effekte oder zusaetzliche Texturen. */
static void rp_draw_brand(RpCanvas &canvas, int x, int y, float scale, uint32_t time_ms)
{
    static const char *brand = "PLAY TOGETHER";
    int length = (int)strlen(brand);
    float sweep = ((float)(time_ms % 2800) / 2800.0f) * 1.5f - 0.25f;
    float breathe = 0.5f + 0.5f * sinf((float)(time_ms % 3600) / 3600.0f * 6.2831853f);

    int cursor = x;
    for (int index = 0; index < length; index++)
    {
        char glyph[2] = { brand[index], 0 };
        float distance = fabsf(sweep - (float)index / (float)(length - 1));
        float shine = distance < 0.22f ? 1.0f - distance / 0.22f : 0.0f;
        float glow = shine * shine;

        RpColor color = RP_WHITE;
        /* Grundton atmet leicht ins Blau, der Streifen laeuft cyan-weiss durch. */
        int red = (int)RP_WHITE.r - (int)(28.0f * breathe) + (int)(20.0f * glow);
        int green = (int)RP_WHITE.g - (int)(10.0f * breathe) + (int)(12.0f * glow);
        int blue = 233 + (int)(22.0f * glow);
        color.r = (unsigned char)(red < 0 ? 0 : (red > 255 ? 255 : red));
        color.g = (unsigned char)(green < 0 ? 0 : (green > 255 ? 255 : green));
        color.b = (unsigned char)(blue > 255 ? 255 : blue);

        rp_text(canvas, cursor, y - (int)(glow * 2.0f), scale, color, glyph);
        cursor += rp_text_width(glyph, scale);
    }
}

static void rp_draw_background(RpCanvas &canvas)
{
    canvas.fill(RP_BG);
    canvas.rect(0, 0, RP_UI_WIDTH, 6, RP_ACCENT);
}

static void rp_draw_header(RpCanvas &canvas, const char *title, const char *subtitle)
{
    rp_draw_brand(canvas, 90, 52, 5.0f, rp_now_ms());
    if (subtitle)
        rp_text_clip(canvas, 92, 118, 1180, 2.2f, RP_MUTED, subtitle);
    if (title)
        rp_text_right(canvas, 1830, 68, 3.2f, RP_ACCENT, title);
    canvas.rect(90, 168, 1740, 1, RP_CARD_SOFT);
}

static void rp_draw_footer(RpCanvas &canvas, const char *controls)
{
    canvas.rect(90, 1010, 1740, 1, RP_CARD_SOFT);
    rp_text(canvas, 90, 1036, 2.1f, RP_MUTED, controls ? controls : "");
    char version[64];
    snprintf(version, sizeof(version), "%s - %s", RP_VERSION, RP_TITLE_ID);
    rp_text_right(canvas, 1830, 1036, 2.0f, RP_MUTED, version);
}

static inline void rp_draw_message(RpCanvas &canvas, const char *title, const char *line1,
                            const char *line2, const char *hint, bool error)
{
    rp_draw_background(canvas);
    rp_draw_header(canvas, 0, 0);

    canvas.rect(210, 300, 1500, 470, RP_CARD);
    canvas.rect(210, 300, 8, 470, error ? RP_RED : RP_ACCENT);

    rp_text(canvas, 270, 360, 4.2f, error ? RP_RED : RP_WHITE, title);
    if (line1)
        rp_text(canvas, 270, 470, 2.8f, RP_WHITE, line1);
    if (line2)
        rp_text(canvas, 270, 530, 2.4f, RP_MUTED, line2);
    if (hint)
        rp_text(canvas, 270, 650, 2.4f, RP_MUTED, hint);

    rp_draw_footer(canvas, "X WEITER        O ZURUECK");
}
