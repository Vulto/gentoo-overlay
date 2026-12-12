/* See LICENSE file for copyright and license details.
 * Bar block settings. Fonts and popup geometry live here.
 * Per-block logic lives in blocks/<name>/<name>.h (single-header libraries).
 */

#define FONT "TerminessNerdFont"
#define FONT_DWM FONT ":size=12"
#define FONT_FA "Font Awesome 6 Free:style=Solid:size=10"
#define FONT_FA_BRANDS "Font Awesome 6 Brands:style=Regular:size=10"
#define FONT_FA_LG "Font Awesome 6 Free:style=Solid:size=32"
#define FONT_NF_LG "Symbols Nerd Font:size=34"

#define BAR_ALPHA 0xe9 /* popup windows */
#define STRIP_ALPHA 0xc0 /* match dwm baralpha */
#define BARW 50 /* bar width, percent of monitor; keep in sync with dwm */
#define BARPADV 10
#define POPUP_BARH 30 /* keep in sync with dwm user_bh */
#define POPUP_GAP 6
#define POPUP_BORDER 0
#define DOT_W_SEL 10   /* focused window dot width */
#define DOT_W_UNFOC 5 /* unfocused window dot width (same tag as focused) */
#define DOT_W_OTHER 3 /* window dot width on other tags */
#define TASK_SIGNAL 5 /* same number as dwm's tasks block */
#define USB_SIGNAL 7  /* same number as dwm's usb block */
#define BT_SIGNAL 8  /* bluetooth block */

/* Command blocks, in bar order. Tray glyphs are drawn before these. */
typedef struct {
	char *command;
	unsigned int interval;
	unsigned int signal;
} Block;

static const Block blocks[] = {
	/* command   interval  signal */
	{ "wifi",    0, 2},
	{ "eth",     0, 6},
	{ "usb",     0, USB_SIGNAL},
//	{ "bluetooth", 10, BT_SIGNAL},
	{ "battery", 0, 3},
	{ "clock",   1, 4},
};

/* Floating window indicator drawn on the bar. */
static const char bar_floatindicator[] = "󱂬";

/* Status cells use the widest battery glyph's measured width. */
#define BLOCKSEG_FALLBACK_W 20
#define BLOCKSEG_GAP 5
/* Keep tray glyphs visually separate from the status block group. */
#define TRAY_STATUS_GAP 10

/* Docked tray apps, shown as glyphs. klass matches WM_CLASS, either field. */
typedef struct {
	const char *klass;
	const char *glyph;
} TrayGlyph;

static const TrayGlyph trayglyphs[] = {
	{ "steam",           "" },
	{ "discord",         "" },
	{ "spotify",         "" },
	{ "spotify-client",  "" },
	{ "recomplauncher",  "" },
	{ "ffs-tray",        "" },
	{ "FFmpeg Studio",   "" },
};

static const char tray_fallback[] = "";
