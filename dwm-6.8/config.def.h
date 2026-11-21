/* See LICENSE file for copyright and license details.
 *
 * dwm config. Colors live in themes/; this file is fonts, geometry, keys,
 * and behaviour. Status blocks live in dwmblocks. Edit here, then `make`.
 */

/* ===== Shared ===== */

#include <stdbool.h>
#define FONT "TerminessNerdFont"
#define FONT_DWM FONT ":size=12"
#define FONT_FA "Font Awesome 8 Free:style=Solid:size=10"
#define FONT_FA_BRANDS "Font Awesome 6 Brands:style=Regular:size=10"

#define BARW 50    /* bar width, percent of monitor */
#define BARPADV 10 /* vertical padding of the bar */
#define BAR_ALPHA 0xe9
#define BORDERPX 0

#include <X11/XF86keysym.h>

// #define ACTUALFULLSCREEN /* Uncomment if the actualfullscreen patch is added */
// #define AWESOMEBAR       /* Uncommnet if the awesomebar patch is used */

/* Screenshots go to $HOME/images/screenshots (shell-expanded in SHCMD). */

/* appearance */
static const unsigned int borderpx = BORDERPX;
static const int startwithgaps[] = {
	1}; /* 1 means gaps are used by default, this can be customized for each tag */
static const unsigned int gappx[] = {
	10}; /* default gap between windows in pixels, this can be customized for each tag */
static const unsigned int snap = 20; /* snap pixel */
static const int showbar = 1;        /* 0 means no bar */
static const int topbar = 1;         /* 0 means bottom bar */
static const int user_bh =
30; /* 0 means that dwm will calculate bar height, >= 1 means dwm will user_bh as bar height */
static const double activeopacity = 1.0f; /* Window opacity when it's focused (0 <= opacity <= 1) */
static const double inactiveopacity =
0.675f;                      /* Window opacity when it's inactive (0 <= opacity <= 1) */
static bool bUseOpacity = false; /* Starts with opacity on any unfocused windows */
static const int vertpad = BARPADV;
static const unsigned int barw = BARW;
static const char *fonts[] = {FONT_DWM, FONT_FA, FONT_FA_BRANDS};
static unsigned int baralpha = BAR_ALPHA;
static unsigned int borderalpha = OPAQUE;
/* bar / dmenu / herbe colors come from themes/ (see theme.h) */

static const char *const autostart[] = {
	"xset", "r", "rate", "180", "25", "m", "0", "0", "-dpms", "s", "off", NULL,
	"setxkbmap", "-option", "caps:swapescape", NULL,
	"xhidecursor", NULL,
	"mons", "-s", NULL,
	"wall",        "--dry", NULL,
	"theme-apply",	NULL,
	"snixembed", NULL,
	"dwmblocks", NULL,
	NULL /* terminate */
};

/* tagging */
static const char *tags[] = {"⚬", "⚬", "⚬", "⚬"};
static const char *alttags[] = {"⚫", "⚫", "⚫", "⚫"};
/* U+F10AC md-dock_window; drawn by Terminess Nerd Font */
static const char floatindicator[] = "󱂬";

static const Rule rules[] = {
	/* xprop(1):
	 *	WM_CLASS(STRING) = instance, class
	 *	WM_NAME(STRING) = title
	 */
	/* class      instance  title      tags mask  isfloating  ispermanent  isfakefullscreen  monitor */
	{"Brave",     NULL,     NULL,      0,         0,          0,           0,                -1},
	{"st",        NULL,     "st",      0,         1,          0,           0,                -1},
	{"mpv",       NULL,     NULL,      0,         1,          0,           0,                -1},
	{"Nsxiv",     NULL,     NULL,      0,         1,          0,           0,                -1},
	{"bc",        NULL,     "Calc",    0,         0,          0,           0,                -1},
	{"wiremix",   NULL,     "wiremix", 0,         0,          1,           0,                -1},
};

static const float mfact = 0.50;     /* factor of master area size [0.05..0.95] */
static const int nmaster = 1;        /* number of clients in master area */
static const int lockfullscreen = 1; /* 1 will force focus on the fullscreen window */
static const int refreshrate = 60;   /* refresh rate (per second) for client move/resize */

/* key definitions */
#define MODKEY Mod4Mask
#define TAGKEYS(KEY, TAG)                                                                          \
{MODKEY, KEY, view, {.ui = 1 << TAG}},                                                     \
{MODKEY | ControlMask, KEY, toggleview, {.ui = 1 << TAG}},                             \
{MODKEY | ShiftMask, KEY, tag, {.ui = 1 << TAG}},                                      \
{MODKEY | ControlMask | ShiftMask, KEY, toggletag, {.ui = 1 << TAG}},

/* helper for spawning shell commands in the pre dwm-5.0 fashion */
#define SHCMD(cmd)                                                                                 \
{                                                                                          \
	.v = (const char *[]) {                                                            \
		"/bin/sh", "-c", cmd, NULL                                                 \
	}                                                                                  \
}

/* commands */
static char dmenumon[2] = "0"; /* component of dmenucmd, manipulated in spawn() */
static const char *dmenucmd[] = { "dmenu_run", "-m", dmenumon, NULL };
static const char *termcmd[]  = { "st", NULL };

static const Key keys[] = {
	/* modifier         key		  	      function        argument */
	{MODKEY, XK_Return, spawn, {.v = termcmd}},
	{MODKEY, XK_a, toggleopacity, {0}},
	{MODKEY, XK_b, togglebar, {0}},
	{MODKEY, XK_c, killclient, {0}},
	{MODKEY, XK_d, spawn, {.v = dmenucmd}},
	{MODKEY, XK_t, togglecolormode, {0}},
	{MODKEY, XK_f, togglefullscr, {0}},
	{MODKEY, XK_h, setmfact, {.f = -0.05}},
	{MODKEY, XK_j, focusstack, {.i = +1}},
	{MODKEY, XK_k, focusstack, {.i = -1}},
	{MODKEY, XK_l, setmfact, {.f = +0.05}},
	{MODKEY, XK_n, spawn, SHCMD("wall")},
	{MODKEY, XK_equal, incnmaster, {.i = +1}},
	{MODKEY, XK_minus, incnmaster, {.i = -1}},
	{MODKEY, XK_w, spawn, {.v = (const char *[]){"st", "-e", "wiremix", NULL}}},
	{MODKEY, XK_z, zoom, {0}},
	{MODKEY, XK_Tab, view, {0}},
	{MODKEY, XK_space, togglefloating, {0}},
	{MODKEY, XK_0, view, {.ui = ~0}},
	{MODKEY | ShiftMask, XK_0, tag, {.ui = ~0}},
	{MODKEY, XK_comma, focusmon, {.i = -1}},
	{MODKEY, XK_period, focusmon, {.i = +1}},
	{MODKEY | ShiftMask, XK_comma, tagmon, {.i = -1}},
	{MODKEY | ShiftMask, XK_period, tagmon, {.i = +1}},
	{MODKEY | ShiftMask, XK_Tab, view, {0}},
	{MODKEY, XK_Tab, previewallwin, {0}},
	{MODKEY | ShiftMask, XK_minus, setgaps, {.i = GAP_RESET}},
	{MODKEY | ShiftMask, XK_equal, setgaps, {.i = +1}},
//	{MODKEY | ShiftMask, XK_equal, setgaps, {.i = GAP_TOGGLE}},
	{0, XK_Print, spawn, SHCMD("scrot ~/images/screenshots/%a-%e-%b_%H-%M-%S.png && nsxiv -t ~/images/screenshots/")},
	{MODKEY, XK_Print, spawn, SHCMD("scrot -s ~/images/screenshots/%a-%e-%b_%H-%M-%S.png && nsxiv -t  ~/images/screenshots/")},
	{MODKEY, XK_End, spawn, SHCMD("shutdown")},
	{MODKEY, XK_Home, spawn, SHCMD("slock")},
	{0, XF86XK_AudioLowerVolume, spawn, SHCMD("pactl set-sink-volume @DEFAULT_SINK@ -1%")},
	{0, XF86XK_AudioMute, spawn, SHCMD("pactl set-sink-mute @DEFAULT_SINK@ toggle")},
	{0, XF86XK_AudioRaiseVolume, spawn, SHCMD("pactl set-sink-volume @DEFAULT_SINK@ +1%")},
	{0, XF86XK_AudioPrev, spawn, SHCMD("playerctl previous")},
	{0, XF86XK_AudioPlay, spawn, SHCMD("playerctl play-pause")},
	{0, XF86XK_AudioNext, spawn, SHCMD("playerctl next")},
	{0, XF86XK_WLAN, spawn, SHCMD("rfkill unblock wifi")},
	{0, XF86XK_MonBrightnessDown, spawn, SHCMD("light -U 5")},
	{0, XF86XK_MonBrightnessUp, spawn, SHCMD("light -A 5")},
	TAGKEYS(XK_1, 0) 
	TAGKEYS(XK_2, 1) 
	TAGKEYS(XK_3, 2) 
	TAGKEYS(XK_4, 3) 
	TAGKEYS(XK_5, 4)
	TAGKEYS(XK_6, 5) 
	TAGKEYS(XK_7, 6) 
	TAGKEYS(XK_8, 7)
	TAGKEYS(XK_9, 8){MODKEY | ShiftMask, XK_q, quit, {0}},
};

/* button definitions */
/* click can be ClkTagBar, ClkStatusText, ClkWinTitle, ClkClientWin, or ClkRootWin */
static const Button buttons[] = {
	/* click                event mask      button          function        argument */
	{ClkWinTitle, 0, Button2, zoom, {0}},
	{ClkClientWin, MODKEY, Button1, movemouse, {0}},
	{ClkClientWin, MODKEY, Button2, togglefloating, {0}},
	{ClkClientWin, MODKEY, Button3, resizemouse, {0}},
	{ClkTagBar, 0, Button1, view, {0}},
	{ClkTagBar, 0, Button3, toggleview, {0}},
	{ClkTagBar, MODKEY, Button1, tag, {0}},
	{ClkTagBar, MODKEY, Button3, toggletag, {0}},
};

