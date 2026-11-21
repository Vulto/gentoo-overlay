/* See LICENSE file for copyright and license details. */

#define FONT "TerminessNerdFont"
#define FONT_HERBE FONT ":size=12"

static const char *font_pattern = FONT_HERBE;
static const unsigned line_spacing = 5;
static const unsigned int padding = 15;

static const unsigned int width = 160;
static const unsigned int border_size = 0;
static const unsigned int pos_x = 30;
static const unsigned int pos_y = 60;

enum corners { TOP_LEFT, TOP_RIGHT, BOTTOM_LEFT, BOTTOM_RIGHT };
enum corners corner = TOP_RIGHT;

static const unsigned int duration = 8; /* default seconds; override with -d */

#define DISMISS_BUTTON Button1
#define ACTION_BUTTON Button3
