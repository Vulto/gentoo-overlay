/* See LICENSE file for copyright and license details. */

#define FONT "TerminessNerdFont"
#define FONT_DMENU FONT ":size=12"
#define FONT_FA "Font Awesome 8 Free:style=Solid:size=10"
#define FONT_FA_BRANDS "Font Awesome 6 Brands:style=Regular:size=10"

#define BARW 50    /* menu width, percent of monitor */
#define BARPADV 10 /* vertical padding */
#define BAR_ALPHA 0xc0

/* Default settings; can be overriden by command line. */

static int instant = 0; /* -n  option; if 1, select single entry automatically */
static int topbar = 0;  /* -b  option; if 0, dmenu appears at bottom     */
static const unsigned int alpha = BAR_ALPHA;

static unsigned int barw = BARW;
static unsigned int barpadv = BARPADV;
static unsigned int barheight = 0;
static unsigned int barborder = 0;

/* -fn option overrides fonts[0]; default X11 font or font set */
static const char *fonts[] = {FONT_DMENU, FONT_FA, FONT_FA_BRANDS};
static const char *prompt = NULL; /* -p  option; prompt to the left of input field */
/* fallback hex; applytheme() overwrites from the current theme */
static const char *colors[SchemeLast][2] = {
	/*     fg         bg       */
	[SchemeNorm] = {"#bbbbbb", "#2B303B"},   [SchemeSel] = {"#eeeeee", "#005577"},
	[SchemeHp] = {"#bbbbbb", "#333333"},     [SchemeOut] = {"#000000", "#00ffff"},
	[SchemeBorder] = {"#005577", "#005577"}, [SchemePrompt] = {"#444444", "#222222"},
};

static const unsigned int alphas[SchemeLast][2] = {
	[SchemeNorm] = {OPAQUE, alpha},    [SchemeSel] = {OPAQUE, alpha},
	[SchemeHp] = {OPAQUE, alpha},      [SchemeOut] = {OPAQUE, alpha},
	[SchemeBorder] = {OPAQUE, OPAQUE}, [SchemePrompt] = {OPAQUE, alpha},
};
/* -l option; if nonzero, dmenu uses vertical list with given number of lines */
static unsigned int lines = 0;

/*
 * Characters not considered part of a word while deleting words
 * for example: " /?\"&[]"
 */
static const char worddelimiters[] = " ";
