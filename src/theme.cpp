// Color themes: the GUI's dark and light palettes, and the choice
// between them
//
// A palette holds every color the GUI draws itself: the transcript's
// text, links, code spans and code blocks with their highlight classes
// (diffs among them), message backgrounds, the selection, the colors of
// states in tool rows, ask cards, the liveness strip and the sidebar,
// and the metrics overlay's alarm. It also holds the few of ImGui's own
// colors that the stock styles get wrong here, which ui.cpp lays over
// ImGui's dark or light style: the panels' background and text, dimmed
// text (hints, disabled labels) that still reads on a field, rows
// selected, hovered and pressed, buttons, and progress bars. Selected
// text has a color of its own, since no one color of the transcript's
// reads on every background, the selection's among them. Colors are packed as ImGui packs them (IM_COL32,
// red in the low byte, alpha in the high), so this file needs no ImGui,
// and the unit tests check that every text color reads against the
// backgrounds it is drawn on, by the WCAG's measure: a contrast ratio of
// at least 4.5 (AA for normal text).
//
// The setting, [ui] theme, is dark, light, or system, the default, which
// follows the operating system's preference as the platform reports it,
// at startup and whenever it changes (gui_systheme). It may instead name
// a [theme NAME] section, a theme of the configuration's: a base, dark
// or light, whose palette it starts from, and colors laid over it by
// key (themekeys), as #rgb or #rrggbb. A button or toggle given a color
// of its own whose hover and pressed shades are left unset gets shades
// that differ from it as the base's differ from its own (themebuild), as
// do a field and a scrollbar. A tool's output, left unset, follows code.
//
// The built-in palettes are Parnote's, as parnote.org's stylesheet has
// them: paper, paper-subtle, ink, ink-muted, accent, accent-hover,
// accent-tint, border and border-strong, light (#F6F3EC, #EDE8DD,
// #1A1D1B, #565B57, #2F5D50, #244A40, #DFE8E2, #D6D0C4, #8C8A80) and
// dark (#121513, #1B1F1C, #ECE8DF, #A3A69F, #7FB3A0, #9CC7B6, #1E2D28,
// #2C322E, #5E655F). Panels are paper, text ink, hints ink-muted, bars
// and code blocks paper-subtle, rows and buttons shades of the tint,
// lines the border. What the site has no color for (states, syntax,
// the terminal) is chosen to read on them.
//
// This is free and unencumbered software released into the public domain.

enum : i32 {
    THEME_SYSTEM,
    THEME_DARK,
    THEME_LIGHT,
    THEME_COUNT,
};

static Str themenames[] = {"system", "dark", "light"};
static_assert(countof(themenames) == THEME_COUNT);

struct Palette {
    b32 dark;
    // ImGui's, over its stock style, and the window's clear color
    u32 clear;      // between docked windows
    u32 panel;      // window background
    u32 paneltext;
    u32 paneldim;   // disabled text and hints
    u32 frame;      // fields, opaque: at rest, under the mouse, active
    u32 framehover;
    u32 frameactive;
    u32 selrow;     // a selected row (the sidebar's session), opaque
    u32 rowhover;   // a row under the mouse, and pressed, opaque
    u32 rowpress;
    u32 btn;        // buttons: at rest, under the mouse, pressed
    u32 btnhover;
    u32 btnpress;
    u32 btnon;      // a toggle that is on, and it under the mouse: a toggle
    u32 btnonhover; // that is off has no fill, so on stands out from it
    u32 bar;        // progress bars, under paneltext
    u32 tabbar;     // behind panes' tabs (and floating windows' titles)
    u32 tabbaron;   // that of the pane with focus
    u32 tab;        // a pane's tab, and the one selected, under paneltext
    u32 tabsel;
    u32 accent;     // check marks, sliders, the focused tab's line, a
                    // splitter under the mouse, docking's preview
    u32 border;     // borders and separators, opaque on panel
    u32 scroll;     // scrollbars' grab: at rest, under the mouse, pressed
    u32 scrollhover;
    u32 scrollpress;
    u32 scrolltrack; // behind the grab
    u32 menubar;    // the main menu bar, under paneltext
    // The transcript, on panel
    u32 text;
    u32 dim;        // headers and secondary text
    u32 reasoning;  // reasoning and notes (STYLE_DIM)
    u32 link;
    u32 code;       // Markdown's code spans
    u32 codetext;   // plain text in code blocks, on codebg
    u32 codebg;
    u32 headerbg;   // table header rows
    u32 quote;      // a quote's bar
    u32 rule;       // rules and table grids
    u32 marker;     // list bullets and numbers
    u32 sel;        // selected text's background
    u32 seltext;    // selected text, whatever its color otherwise
    u32 userbg;     // the user's messages
    u32 toolbg;     // tool rows
    u32 askbg;      // ask cards
    u32 summary;    // a tool row's arguments, an ask's path
    u32 tooltext;   // a tool's output as plain text, on toolbg
    u32 hl[HL_COUNT];  // code highlight classes on codebg (HL_PLAIN unused)
    // States, as text on panel, toolbg, askbg and selrow
    u32 ok;
    u32 bad;
    u32 amber;      // waiting, asking, stalled
    u32 active;     // running, streaming
    u32 stale;      // the metrics overlay's alarm
    // The terminal's (term.cpp): its 16 colors, text, background, cursor
    u32 ansi[16];
    u32 termfg;
    u32 termbg;
    u32 termcursor;
};

static constexpr u32 rgb(i32 r, i32 g, i32 b)
{
    return 0xff000000u | (u32)b<<16 | (u32)g<<8 | (u32)r;
}

static Palette themedark = {
    .dark      = 1,
    .clear     = rgb( 44,  50,  46),
    .panel     = rgb( 18,  21,  19),
    .paneltext = rgb(236, 232, 223),
    .paneldim  = rgb(163, 166, 159),
    .frame     = rgb( 34,  39,  35),
    .framehover= rgb( 38,  52,  46),
    .frameactive= rgb( 46,  65,  56),
    .selrow    = rgb( 36,  55,  47),
    .rowhover  = rgb( 30,  45,  40),
    .rowpress  = rgb( 42,  63,  55),
    .btn       = rgb( 36,  55,  47),
    .btnhover  = rgb( 46,  70,  60),
    .btnpress  = rgb( 30,  45,  40),
    .btnon     = rgb( 49,  96,  82),
    .btnonhover= rgb( 56, 108,  91),
    .bar       = rgb( 49,  96,  82),
    .tabbar    = rgb( 27,  31,  28),
    .tabbaron  = rgb( 30,  45,  40),
    .tab       = rgb( 34,  39,  35),
    .tabsel    = rgb( 18,  21,  19),
    .accent    = rgb(127, 179, 160),
    .border    = rgb( 44,  50,  46),
    .scroll    = rgb( 58,  65,  60),
    .scrollhover= rgb( 94, 101,  95),
    .scrollpress= rgb(122, 129, 123),
    .scrolltrack= rgb( 21,  24,  22),
    .menubar   = rgb( 27,  31,  28),
    .text      = rgb(236, 232, 223),
    .dim       = rgb(163, 166, 159),
    .reasoning = rgb(150, 154, 147),
    .link      = rgb(127, 179, 160),
    .code      = rgb(217, 185, 138),
    .codetext  = rgb(224, 220, 211),
    .codebg    = rgb( 27,  31,  28),
    .headerbg  = rgb( 34,  39,  35),
    .quote     = rgb( 94, 101,  95),
    .rule      = rgb( 58,  65,  60),
    .marker    = rgb(163, 166, 159),
    .sel       = rgb( 47,  93,  80),
    .seltext   = rgb(255, 255, 255),
    .userbg    = rgb( 30,  45,  40),
    .toolbg    = rgb( 27,  31,  28),
    .askbg     = rgb( 43,  38,  24),
    .summary   = rgb(201, 198, 189),
    .tooltext  = rgb(217, 185, 138),
    .hl = {
        0,
        rgb(126, 156, 132),  // comment
        rgb(198, 154, 224),  // keyword
        rgb(111, 193, 196),  // type
        rgb(217, 169, 138),  // string
        rgb(181, 206, 168),  // number
        rgb(201, 138, 196),  // preprocessor
        rgb(156, 211, 238),  // variable
        rgb(220, 220, 170),  // function
        rgb(125, 201, 139),  // diff inserted
        rgb(240, 138, 138),  // diff deleted
        rgb(156, 176, 230),  // diff header
    },
    .ok        = rgb(125, 201, 139),
    .bad       = rgb(240, 138, 138),
    .amber     = rgb(227, 178,  90),
    .active    = rgb(138, 180, 232),
    .stale     = rgb(255, 102,  77),
    .ansi = {
        rgb( 44,  50,  46), rgb(205,  74,  74), rgb( 79, 181, 122), rgb(214, 194,  74),
        rgb( 74, 143, 208), rgb(188, 106, 188), rgb( 63, 176, 196), rgb(201, 198, 189),
        rgb( 94, 101,  95), rgb(240, 138, 138), rgb(125, 201, 139), rgb(235, 217, 107),
        rgb(138, 180, 232), rgb(214, 138, 214), rgb(111, 208, 224), rgb(236, 232, 223),
    },
    .termfg     = rgb(236, 232, 223),
    .termbg     = rgb( 18,  21,  19),
    .termcursor = rgb(236, 232, 223),
};

static Palette themelight = {
    .dark      = 0,
    .clear     = rgb(214, 208, 196),
    .panel     = rgb(246, 243, 236),
    .paneltext = rgb( 26,  29,  27),
    .paneldim  = rgb( 86,  91,  87),
    .frame     = rgb(237, 232, 221),
    .framehover= rgb(223, 232, 226),
    .frameactive= rgb(207, 221, 213),
    .selrow    = rgb(223, 232, 226),
    .rowhover  = rgb(232, 234, 226),
    .rowpress  = rgb(207, 221, 213),
    .btn       = rgb(223, 232, 226),
    .btnhover  = rgb(207, 221, 213),
    .btnpress  = rgb(191, 209, 199),
    .btnon     = rgb(156, 192, 177),
    .btnonhover= rgb(138, 179, 162),
    .bar       = rgb(169, 201, 187),
    .tabbar    = rgb(237, 232, 221),
    .tabbaron  = rgb(214, 208, 196),
    .tab       = rgb(228, 222, 209),
    .tabsel    = rgb(246, 243, 236),
    .accent    = rgb( 47,  93,  80),
    .border    = rgb(214, 208, 196),
    .scroll    = rgb(189, 183, 170),
    .scrollhover= rgb(140, 138, 128),
    .scrollpress= rgb(111, 110, 102),
    .scrolltrack= rgb(237, 232, 221),
    .menubar   = rgb(237, 232, 221),
    .text      = rgb( 26,  29,  27),
    .dim       = rgb( 86,  91,  87),
    .reasoning = rgb( 94,  99,  95),
    .link      = rgb( 47,  93,  80),
    .code      = rgb(122,  67,  16),
    .codetext  = rgb( 26,  29,  27),
    .codebg    = rgb(237, 232, 221),
    .headerbg  = rgb(228, 222, 209),
    .quote     = rgb(140, 138, 128),
    .rule      = rgb(214, 208, 196),
    .marker    = rgb( 86,  91,  87),
    .sel       = rgb(169, 201, 187),
    .seltext   = rgb( 26,  29,  27),
    .userbg    = rgb(223, 232, 226),
    .toolbg    = rgb(237, 232, 221),
    .askbg     = rgb(243, 231, 200),
    .summary   = rgb( 58,  63,  59),
    .tooltext  = rgb(122,  67,  16),
    .hl = {
        0,
        rgb( 90,  97,  91),  // comment
        rgb(142,  36,  48),  // keyword
        rgb(122,  67,  16),  // type
        rgb( 47,  93,  80),  // string
        rgb( 29,  85, 115),  // number
        rgb(106,  60, 156),  // preprocessor
        rgb( 26,  79,  99),  // variable
        rgb( 91,  58, 140),  // function
        rgb( 28, 100,  52),  // diff inserted
        rgb(142,  31,  43),  // diff deleted
        rgb( 29,  85, 115),  // diff header
    },
    .ok        = rgb( 28, 100,  52),
    .bad       = rgb(155,  31,  40),
    .amber     = rgb(120,  74,   0),
    .active    = rgb( 29,  85, 115),
    .stale     = rgb(168,  48,  28),
    .ansi = {
        rgb( 26,  29,  27), rgb(179,  38,  30), rgb( 28, 100,  52), rgb(122, 100,   0),
        rgb( 29,  85, 115), rgb(138,  46, 138), rgb( 14, 108, 122), rgb( 86,  91,  87),
        rgb(111, 110, 102), rgb(192,  57,  43), rgb( 47, 125,  69), rgb(140, 116,   0),
        rgb( 42, 108, 146), rgb(160,  63, 160), rgb( 20, 133, 150), rgb(140, 138, 128),
    },
    .termfg     = rgb( 26,  29,  27),
    .termbg     = rgb(246, 243, 236),
    .termcursor = rgb( 26,  29,  27),
};

// A [theme NAME] key and the palette color it sets, in config.cpp's
// order there (theme_test checks the two lists agree).
struct ThemeKey {
    Str key;
    iz  off;  // into Palette, of a u32
};

#define TK(k, f)     {k, __builtin_offsetof(Palette, f)}
#define TKA(k, f, i) {k, __builtin_offsetof(Palette, f) + (i)*(iz)sizeof(u32)}
static ThemeKey themekeys[] = {
    TK("gap", clear),
    TK("panel", panel),
    TK("panel_text", paneltext),
    TK("panel_dim", paneldim),
    TK("field", frame),
    TK("field_hover", framehover),
    TK("field_active", frameactive),
    TK("row_selected", selrow),
    TK("row_hover", rowhover),
    TK("row_pressed", rowpress),
    TK("button", btn),
    TK("button_hover", btnhover),
    TK("button_pressed", btnpress),
    TK("toggle_on", btnon),
    TK("toggle_on_hover", btnonhover),
    TK("progress", bar),
    TK("tab_bar", tabbar),
    TK("tab_bar_focused", tabbaron),
    TK("tab", tab),
    TK("tab_selected", tabsel),
    TK("accent", accent),
    TK("border", border),
    TK("scrollbar", scroll),
    TK("scrollbar_hover", scrollhover),
    TK("scrollbar_pressed", scrollpress),
    TK("scrollbar_track", scrolltrack),
    TK("menu_bar", menubar),
    TK("text", text),
    TK("text_dim", dim),
    TK("reasoning", reasoning),
    TK("link", link),
    TK("code", code),
    TK("code_block", codebg),
    TK("code_block_text", codetext),
    TK("table_header", headerbg),
    TK("quote", quote),
    TK("rule", rule),
    TK("list_marker", marker),
    TK("selection", sel),
    TK("selection_text", seltext),
    TK("user_message", userbg),
    TK("tool_row", toolbg),
    TK("ask_card", askbg),
    TK("tool_summary", summary),
    TK("tool_output", tooltext),
    TKA("syntax_comment", hl, 1),
    TKA("syntax_keyword", hl, 2),
    TKA("syntax_type", hl, 3),
    TKA("syntax_string", hl, 4),
    TKA("syntax_number", hl, 5),
    TKA("syntax_preprocessor", hl, 6),
    TKA("syntax_variable", hl, 7),
    TKA("syntax_function", hl, 8),
    TKA("diff_inserted", hl, 9),
    TKA("diff_deleted", hl, 10),
    TKA("diff_header", hl, 11),
    TK("ok", ok),
    TK("error", bad),
    TK("waiting", amber),
    TK("running", active),
    TK("alarm", stale),
    TKA("term_black", ansi, 0),
    TKA("term_red", ansi, 1),
    TKA("term_green", ansi, 2),
    TKA("term_yellow", ansi, 3),
    TKA("term_blue", ansi, 4),
    TKA("term_magenta", ansi, 5),
    TKA("term_cyan", ansi, 6),
    TKA("term_white", ansi, 7),
    TKA("term_bright_black", ansi, 8),
    TKA("term_bright_red", ansi, 9),
    TKA("term_bright_green", ansi, 10),
    TKA("term_bright_yellow", ansi, 11),
    TKA("term_bright_blue", ansi, 12),
    TKA("term_bright_magenta", ansi, 13),
    TKA("term_bright_cyan", ansi, 14),
    TKA("term_bright_white", ansi, 15),
    TK("term_text", termfg),
    TK("term_background", termbg),
    TK("term_cursor", termcursor),
};
#undef TK
#undef TKA

static u32 *themecolor(Palette *p, iz off)
{
    return (u32 *)((u8 *)p + off);
}

// Set a palette's color by its [theme NAME] key. Returns whether the key
// names one and the value is a color: else the palette is unchanged.
static b32 themeput(Palette *p, Str key, Str value)
{
    CfgColor c = cfgcolor(value);
    for (iz i = 0; c.ok && i < countof(themekeys); i++) {
        if (themekeys[i].key == key) {
            *themecolor(p, themekeys[i].off) = rgb(c.r, c.g, c.b);
            return 1;
        }
    }
    return 0;
}

// A color moved as far, channel by channel, as from base to to.
static u32 themeshift(u32 c, u32 from, u32 to)
{
    u32 r = 0xff000000u;
    for (i32 s = 0; s < 24; s += 8) {
        i32 x = (i32)(c>>s & 255) + (i32)(to>>s & 255) - (i32)(from>>s & 255);
        x = x<0 ? 0 : x>255 ? 255 : x;
        r |= (u32)x << s;
    }
    return r;
}

// A theme of the configuration's: its base (dark unless light), then
// the colors get(key) gives, each key of themekeys asked, then the
// shades of a button or toggle colored but not shaded (see the top).
template<typename F>
static Palette themebuild(Str base, F get)
{
    Palette const *b = base=="light" ? &themelight : &themedark;
    Palette        p = *b;
    b32            tooltext = 0;
    for (iz i = 0; i < countof(themekeys); i++) {
        b32 set = themeput(&p, themekeys[i].key, get(themekeys[i].key));
        tooltext |= set && themekeys[i].key=="tool_output";
    }
    // A tool's output was drawn in code's color before it had its own,
    // so a theme that sets only code keeps its look
    p.tooltext = tooltext ? p.tooltext : p.code==b->code ? b->tooltext : p.code;
    // Each color with its shades, as offsets into Palette
    static constexpr iz shades[][3] = {
        #define S(f) __builtin_offsetof(Palette, f)
        {S(btn),    S(btnhover),    S(btnpress)},
        {S(btnon),  S(btnonhover),  -1},
        {S(frame),  S(framehover),  S(frameactive)},
        {S(scroll), S(scrollhover), S(scrollpress)},
        #undef S
    };
    for (iz i = 0; i < countof(shades); i++) {
        u32 c = *themecolor(&p, shades[i][0]);
        u32 o = *themecolor((Palette *)b, shades[i][0]);
        for (iz k = 1; c!=o && k<3 && shades[i][k]>=0; k++) {
            u32 *s  = themecolor(&p, shades[i][k]);
            u32  bs = *themecolor((Palette *)b, shades[i][k]);
            *s = *s==bs ? themeshift(c, o, bs) : *s;
        }
    }
    return p;
}

// The setting's value from its name, or -1 if it names none.
static i32 themeparse(Str s)
{
    for (i32 i = 0; i < THEME_COUNT; i++) {
        if (themenames[i] == s) {
            return i;
        }
    }
    return -1;
}

// The palette in effect for a setting, given the system's preference.
static Palette *themepalette(i32 setting, b32 sysdark)
{
    switch (setting) {
    case THEME_DARK:  return &themedark;
    case THEME_LIGHT: return &themelight;
    }
    return sysdark ? &themedark : &themelight;
}
