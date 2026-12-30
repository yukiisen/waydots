/*
 * config.c - runtime configuration loaded with libconfig.
 *
 * Configuration is read from $XDG_CONFIG_HOME/dwl/dwl.cfg (or
 * ~/.config/dwl/dwl.cfg), or from the path given with -c.  Built-in defaults
 * are parsed from the same schema so a missing or partial file works without
 * recompiling.  Reloading parses into temporary storage first; on any error
 * the active configuration is left untouched.
 */
#include "dwl.h"

#include <libconfig.h>
#include <limits.h>
#include <stdarg.h>
#include <strings.h>

/* --------------------------------------------------------------------------
 * Configuration storage.
 *
 * ConfigData owns every dynamically allocated string/array belonging to one
 * parsed configuration.  The exported globals point into the active
 * ConfigData; the static layouts[] array is fixed in place so monitor and key
 * pointers remain valid when a new file is reloaded.
 * -------------------------------------------------------------------------- */
typedef struct {
	int sloppyfocus;
	int bypass_surface_visibility;
	int smartgaps;
	int gaps;
	unsigned int gappx;
	unsigned int borderpx;
	float rootcolor[4];
	float bordercolor[4];
	float focuscolor[4];
	float urgentcolor[4];
	float fullscreen_bg[4];
	float default_opacity;
	int log_level;
	uint32_t modkey;
	uint32_t tagmask;

	Rule *rule_list;
	size_t rule_count;
	Layout layout_list[DWL_MAX_LAYOUTS];
	size_t layout_count;
	MonitorRule *monitor_list;
	size_t monitor_count;
	char *xkb_rules_str;
	char *xkb_model_str;
	char *xkb_layout_str;
	char *xkb_variant_str;
	char *xkb_options_str;
	int repeat_rate;
	int repeat_delay;

	int tap_to_click;
	int tap_and_drag;
	int drag_lock;
	int natural_scrolling;
	int disable_while_typing;
	int left_handed;
	int middle_button_emulation;
	enum libinput_config_scroll_method scroll_method;
	enum libinput_config_click_method click_method;
	uint32_t send_events_mode;
	enum libinput_config_accel_profile accel_profile;
	double accel_speed;
	enum libinput_config_tap_button_map button_map;

	Key *key_list;
	size_t key_count;
	Button *button_list;
	size_t button_count;

	/* argv arrays referenced by spawn bindings and owned by this config */
	char ***spawn_list;
	size_t spawn_count;
} ConfigData;

typedef enum {
	ARG_NONE,
	ARG_INT,
	ARG_UINT,
	ARG_FLOAT,
	ARG_SPAWN,
	ARG_LAYOUT,
	ARG_DIRECTION,
	ARG_MOVERESIZE
} ArgKind;

typedef struct {
	const char *name;
	void (*func)(const Arg *);
	ArgKind arg;
} ActionSpec;

/* Live configuration values shared with the rest of the compositor. */
int sloppyfocus;
int bypass_surface_visibility;
int smartgaps;
int gaps;
unsigned int gappx;
unsigned int borderpx;
float rootcolor[4];
float bordercolor[4];
float focuscolor[4];
float urgentcolor[4];
float fullscreen_bg[4];
float default_opacity;
int log_level;
Rule *rules;
size_t rules_count;
Layout layouts[DWL_MAX_LAYOUTS];
size_t layouts_count;
MonitorRule *monrules;
size_t monrules_count;
struct xkb_rule_names xkb_rules;
int repeat_rate;
int repeat_delay;
int tap_to_click;
int tap_and_drag;
int drag_lock;
int natural_scrolling;
int disable_while_typing;
int left_handed;
int middle_button_emulation;
enum libinput_config_scroll_method scroll_method;
enum libinput_config_click_method click_method;
uint32_t send_events_mode;
enum libinput_config_accel_profile accel_profile;
double accel_speed;
enum libinput_config_tap_button_map button_map;
Key *keys;
size_t keys_count;
Button *buttons;
size_t buttons_count;
uint32_t tagmask;

static ConfigData *active_config;
static char *config_path;
static int force_debug;

/* Built-in defaults, kept in the same libconfig schema as the user file. */
static const char *const default_config_parts[] = {
	"# dwl runtime configuration file (libconfig syntax).\n"
	"#\n"
	"# Default location:\n"
	"#   $XDG_CONFIG_HOME/dwl/dwl.cfg\n"
	"#   ~/.config/dwl/dwl.cfg (when XDG_CONFIG_HOME is unset)\n"
	"# A different file can be selected with: dwl -c /path/to/dwl.cfg\n"
	"# Reload the active file at runtime with the default MODKEY|SHIFT + R binding.\n"
	"\n"
	"log_level = \"error\";       # silent, error, info, debug\n"
	"tagcount = 9;              # 1..31\n"
	"modkey = \"ALT\";            # ALT, LOGO/SUPER, CTRL, SHIFT, or combinations with |\n"
	"\n"
	"appearance = {\n"
	"    sloppyfocus = true;                # focus follows mouse\n"
	"    bypass_surface_visibility = false; # idle inhibitors work with hidden surfaces\n"
	"    smartgaps = false;                 # no outer gap when there is only one window\n"
	"    gaps = true;                       # gaps between windows\n"
	"    gappx = 10;                        # gap size in pixels\n"
	"    borderpx = 0;                      # window border size in pixels\n"
	"    rootcolor = \"#222222ff\";           # \"#rrggbb\" or \"#rrggbbaa\"\n"
	"    bordercolor = \"#444444ff\";\n"
	"    focuscolor = \"#005577ff\";\n"
	"    urgentcolor = \"#ff0000ff\";\n"
	"    fullscreen_bg = [0.0, 0.0, 0.0, 1.0]; # rgba floats\n"
	"    default_opacity = 1.0;\n"
	"};\n"
	"\n"
	"xkb = {\n"
	"    # These fields are passed to xkbcommon's xkb_rule_names.\n"
	"    layout = \"us,ara\";\n"
	"    options = \"grp:win_space_toggle,caps:escape\";\n"
	"    # rules = \"\";\n"
	"    # model = \"\";\n"
	"    # variant = \"\";\n"
	"};\n"
	"\n"
	"keyboard = {\n"
	"    repeat_rate = 50;\n"
	"    repeat_delay = 600;\n"
	"};\n"
	"\n"
	"trackpad = {\n"
	"    tap_to_click = true;\n"
	"    tap_and_drag = true;\n"
	"    drag_lock = true;\n"
	"    natural_scrolling = false;\n"
	"    disable_while_typing = true;\n"
	"    left_handed = false;\n"
	"    middle_button_emulation = false;\n"
	"    scroll_method = \"2fg\";              # no_scroll, 2fg, edge, button_down\n"
	"    click_method = \"button_areas\";      # none, button_areas, clickfinger\n"
	"    send_events_mode = \"enabled\";       # enabled, disabled, disabled_on_external_mouse\n"
	"    accel_profile = \"flat\";             # flat, adaptive\n"
	"    accel_speed = 0.0;\n"
	"    button_map = \"lrm\";                 # lrm, lmr\n"
	"};\n"
	"\n"
	"# Each layout needs a symbol and an arrange mode: tile, floating, or monocle.\n"
	"layouts = (\n"
	"    { symbol = \"[]=\"; arrange = \"tile\"; },\n"
	"    { symbol = \"><>\"; arrange = \"floating\"; },\n"
	"    { symbol = \"[M]\"; arrange = \"monocle\"; }\n"
	");\n"
	"\n"
	"# Monitor rules are matched by substring of the output name. Always include a\n"
	"# fallback rule without a name. Example HiDPI rule:\n"
	"#   { name = \"eDP-1\"; mfact = 0.5; nmaster = 1; scale = 2.0;\n"
	"#     layout = \"tile\"; transform = \"normal\"; x = -1; y = -1; },\n"
	"monitors = (\n"
	"    { mfact = 0.55; nmaster = 1; scale = 1.0;\n"
	"      layout = \"monocle\"; transform = \"normal\"; x = -1; y = -1; }\n"
	");\n"
	"\n"
	"# Rules can match appid and/or title (substring match).\n"
	"rules = (\n"
	"    { appid = \"foot\"; tags = 0; floating = false; opacity = 0.95; monitor = -1; },\n"
	"    { appid = \"zathura\"; tags = 0; floating = false; opacity = 0.95; monitor = -1; },\n"
	"    { appid = \"librewolf\"; tags = 1; floating = false; opacity = 1.0; monitor = -1; }\n"
	");\n"
	"\n",
	"# Modifier names: MODKEY, SHIFT, CTRL, ALT, LOGO (also MOD1..MOD5, CAPS, NONE).\n"
	"# Actions use the same names as the dwm/dwl command functions. Arguments:\n"
	"#   spawn        - argv list, or a string run through /bin/sh -c\n"
	"#   setlayout    - layout symbol/index, or omit to toggle layouts\n"
	"#   view/tag etc - integer tag mask, or \"all\"\n"
	"#   focusmon/tagmon - left, right, up, down\n"
	"#   moveresize   - move, resize\n"
	"keybinds = (\n"
	"    { mod = \"MODKEY\"; key = \"a\"; action = \"spawn\";\n"
	"      arg = (\"rofi\", \"-show\", \"drun\", \"-theme\", \"~/.config/rofi/theme.rasi\"); },\n"
	"    { mod = \"MODKEY\"; key = \"p\"; action = \"spawn\";\n"
	"      arg = (\"fish\", \"-c\", \"grim - | wl-copy && wl-paste > ~/Pictures/Screenshots/$(date).png\"); },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"P\"; action = \"spawn\";\n"
	"      arg = (\"fish\", \"-c\", \"grim -g \\\"$(slurp)\\\" - | wl-copy && wl-paste > ~/Pictures/Screenshots/$(date).png\"); },\n"
	"    { mod = \"MODKEY\"; key = \"Return\"; action = \"spawn\";\n"
	"      arg = (\"footclient\"); },\n"
	"\n"
	"    { mod = \"MODKEY\"; key = \"j\"; action = \"focusstack\"; arg = 1; },\n"
	"    { mod = \"MODKEY\"; key = \"k\"; action = \"focusstack\"; arg = -1; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"J\"; action = \"spawn\";\n"
	"      arg = (\"pactl\", \"set-sink-volume\", \"@DEFAULT_SINK@\", \"-5%\"); },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"K\"; action = \"spawn\";\n"
	"      arg = (\"pactl\", \"set-sink-volume\", \"@DEFAULT_SINK@\", \"+5%\"); },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"M\"; action = \"spawn\";\n"
	"      arg = (\"pactl\", \"set-sink-mute\", \"@DEFAULT_SINK@\", \"toggle\"); },\n"
	"    { mod = \"MODKEY\"; key = \"i\"; action = \"incnmaster\"; arg = 1; },\n"
	"    { mod = \"MODKEY\"; key = \"d\"; action = \"incnmaster\"; arg = -1; },\n"
	"    { mod = \"MODKEY\"; key = \"h\"; action = \"setmfact\"; arg = -0.05; },\n"
	"    { mod = \"MODKEY\"; key = \"l\"; action = \"setmfact\"; arg = 0.05; },\n"
	"    { mod = \"MODKEY\"; key = \"o\"; action = \"setopacity\"; arg = 0.05; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"O\"; action = \"setopacity\"; arg = -0.05; },\n"
	"    { mod = \"MODKEY\"; key = \"Tab\"; action = \"view\"; },\n"
	"    { mod = \"MODKEY\"; key = \"g\"; action = \"togglegaps\"; },\n"
	"    { mod = \"MODKEY\"; key = \"q\"; action = \"killclient\"; },\n"
	"    { mod = \"MODKEY\"; key = \"t\"; action = \"setlayout\"; arg = \"tile\"; },\n"
	"    { mod = \"MODKEY\"; key = \"f\"; action = \"setlayout\"; arg = \"floating\"; },\n"
	"    { mod = \"MODKEY\"; key = \"m\"; action = \"setlayout\"; arg = \"monocle\"; },\n"
	"    { mod = \"MODKEY\"; key = \"space\"; action = \"setlayout\"; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"space\"; action = \"togglefloating\"; },\n"
	"    { mod = \"MODKEY\"; key = \"e\"; action = \"togglefullscreen\"; },\n"
	"    { mod = \"MODKEY\"; key = \"0\"; action = \"view\"; arg = \"all\"; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"parenright\"; action = \"tag\"; arg = \"all\"; },\n"
	"    { mod = \"MODKEY\"; key = \"comma\"; action = \"focusmon\"; arg = \"left\"; },\n"
	"    { mod = \"MODKEY\"; key = \"period\"; action = \"focusmon\"; arg = \"right\"; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"less\"; action = \"tagmon\"; arg = \"left\"; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"greater\"; action = \"tagmon\"; arg = \"right\"; },\n"
	"\n",
	"    # Tags 1..9 (view, toggleview, tag, toggletag)\n"
	"    { mod = \"MODKEY\"; key = \"1\"; action = \"view\"; arg = 1; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"1\"; action = \"toggleview\"; arg = 1; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"exclam\"; action = \"tag\"; arg = 1; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"exclam\"; action = \"toggletag\"; arg = 1; },\n"
	"    { mod = \"MODKEY\"; key = \"2\"; action = \"view\"; arg = 2; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"2\"; action = \"toggleview\"; arg = 2; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"at\"; action = \"tag\"; arg = 2; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"at\"; action = \"toggletag\"; arg = 2; },\n"
	"    { mod = \"MODKEY\"; key = \"3\"; action = \"view\"; arg = 4; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"3\"; action = \"toggleview\"; arg = 4; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"numbersign\"; action = \"tag\"; arg = 4; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"numbersign\"; action = \"toggletag\"; arg = 4; },\n"
	"    { mod = \"MODKEY\"; key = \"4\"; action = \"view\"; arg = 8; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"4\"; action = \"toggleview\"; arg = 8; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"dollar\"; action = \"tag\"; arg = 8; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"dollar\"; action = \"toggletag\"; arg = 8; },\n"
	"    { mod = \"MODKEY\"; key = \"5\"; action = \"view\"; arg = 16; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"5\"; action = \"toggleview\"; arg = 16; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"percent\"; action = \"tag\"; arg = 16; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"percent\"; action = \"toggletag\"; arg = 16; },\n"
	"    { mod = \"MODKEY\"; key = \"6\"; action = \"view\"; arg = 32; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"6\"; action = \"toggleview\"; arg = 32; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"asciicircum\"; action = \"tag\"; arg = 32; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"asciicircum\"; action = \"toggletag\"; arg = 32; },\n"
	"    { mod = \"MODKEY\"; key = \"7\"; action = \"view\"; arg = 64; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"7\"; action = \"toggleview\"; arg = 64; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"ampersand\"; action = \"tag\"; arg = 64; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"ampersand\"; action = \"toggletag\"; arg = 64; },\n"
	"    { mod = \"MODKEY\"; key = \"8\"; action = \"view\"; arg = 128; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"8\"; action = \"toggleview\"; arg = 128; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"asterisk\"; action = \"tag\"; arg = 128; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"asterisk\"; action = \"toggletag\"; arg = 128; },\n"
	"    { mod = \"MODKEY\"; key = \"9\"; action = \"view\"; arg = 256; },\n"
	"    { mod = \"MODKEY|CTRL\"; key = \"9\"; action = \"toggleview\"; arg = 256; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"parenleft\"; action = \"tag\"; arg = 256; },\n"
	"    { mod = \"MODKEY|CTRL|SHIFT\"; key = \"parenleft\"; action = \"toggletag\"; arg = 256; },\n"
	"\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"Q\"; action = \"quit\"; },\n"
	"    { mod = \"MODKEY|SHIFT\"; key = \"R\"; action = \"reloadconfig\"; },\n"
	"\n"
	"    # Ctrl-Alt-Backspace and Ctrl-Alt-F1..F12 (VT switching)\n"
	"    { mod = \"CTRL|ALT\"; key = \"Terminate_Server\"; action = \"quit\"; },\n",
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_1\"; action = \"chvt\"; arg = 1; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_2\"; action = \"chvt\"; arg = 2; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_3\"; action = \"chvt\"; arg = 3; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_4\"; action = \"chvt\"; arg = 4; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_5\"; action = \"chvt\"; arg = 5; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_6\"; action = \"chvt\"; arg = 6; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_7\"; action = \"chvt\"; arg = 7; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_8\"; action = \"chvt\"; arg = 8; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_9\"; action = \"chvt\"; arg = 9; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_10\"; action = \"chvt\"; arg = 10; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_11\"; action = \"chvt\"; arg = 11; },\n"
	"    { mod = \"CTRL|ALT\"; key = \"XF86Switch_VT_12\"; action = \"chvt\"; arg = 12; }\n"
	");\n"
	"\n"
	"# Mouse button bindings. The button can be a name (left, middle, right) or a\n"
	"# Linux input event code.\n"
	"buttons = (\n"
	"    { mod = \"MODKEY\"; button = \"left\"; action = \"moveresize\"; arg = \"move\"; },\n"
	"    { mod = \"MODKEY\"; button = \"middle\"; action = \"togglefloating\"; },\n"
	"    { mod = \"MODKEY\"; button = \"right\"; action = \"moveresize\"; arg = \"resize\"; }\n"
	");\n"
};

static const ActionSpec action_specs[] = {
	{ "spawn",            spawn,            ARG_SPAWN },
	{ "focusstack",       focusstack,       ARG_INT },
	{ "incnmaster",       incnmaster,       ARG_INT },
	{ "setmfact",         setmfact,         ARG_FLOAT },
	{ "setopacity",       setopacity,       ARG_FLOAT },
	{ "view",             view,             ARG_UINT },
	{ "togglegaps",       togglegaps,       ARG_NONE },
	{ "killclient",       killclient,       ARG_NONE },
	{ "setlayout",        setlayout,        ARG_LAYOUT },
	{ "togglefloating",   togglefloating,   ARG_NONE },
	{ "togglefullscreen", togglefullscreen, ARG_NONE },
	{ "focusmon",         focusmon,         ARG_DIRECTION },
	{ "tagmon",           tagmon,           ARG_DIRECTION },
	{ "tag",              tag,              ARG_UINT },
	{ "toggleview",       toggleview,       ARG_UINT },
	{ "toggletag",        toggletag,        ARG_UINT },
	{ "quit",             quit,             ARG_NONE },
	{ "chvt",             chvt,             ARG_UINT },
	{ "moveresize",       moveresize,       ARG_MOVERESIZE },
	{ "zoom",             zoom,             ARG_NONE },
	{ "reloadconfig",     reloadconfig,     ARG_NONE },
};

static void config_free_data(ConfigData *cfg);

/* --------------------------------------------------------------------------
 * Small parsing utilities.
 * -------------------------------------------------------------------------- */
static void
setting_error(const config_setting_t *setting, const char *fmt, ...)
{
	va_list ap;
	const char *file = NULL;
	int line = 0;

	if (setting) {
		file = config_setting_source_file(setting);
		line = config_setting_source_line(setting);
	}
	fputs("dwl: config: ", stderr);
	if (file && *file)
		fprintf(stderr, "%s:%d: ", file, line);
	else if (line > 0)
		fprintf(stderr, "line %d: ", line);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static char *
xstrdup(const char *s)
{
	char *copy;
	size_t len;

	if (!s)
		return NULL;
	len = strlen(s) + 1;
	copy = malloc(len);
	if (!copy)
		return NULL;
	memcpy(copy, s, len);
	return copy;
}

static int
is_sequence(const config_setting_t *setting)
{
	int type = config_setting_type(setting);
	return type == CONFIG_TYPE_LIST || type == CONFIG_TYPE_ARRAY;
}

static int
lookup_group(config_setting_t *parent, const char *name,
		config_setting_t **out)
{
	config_setting_t *group;

	*out = NULL;
	group = config_setting_get_member(parent, name);
	if (!group)
		return 1;
	if (!config_setting_is_group(group)) {
		setting_error(group, "'%s' must be a group", name);
		return 0;
	}
	*out = group;
	return 1;
}

static int
lookup_sequence(config_setting_t *parent, const char *name,
		config_setting_t **out)
{
	config_setting_t *seq;

	*out = NULL;
	seq = config_setting_get_member(parent, name);
	if (!seq)
		return 1;
	if (!is_sequence(seq)) {
		setting_error(seq, "'%s' must be a list", name);
		return 0;
	}
	*out = seq;
	return 1;
}

static int
parse_bool_setting(config_setting_t *setting, int *out)
{
	int type = config_setting_type(setting);

	if (type == CONFIG_TYPE_BOOL) {
		*out = config_setting_get_bool(setting) ? 1 : 0;
		return 1;
	}
	if (type == CONFIG_TYPE_INT) {
		*out = config_setting_get_int(setting) != 0;
		return 1;
	}
	if (type == CONFIG_TYPE_INT64) {
		*out = config_setting_get_int64(setting) != 0;
		return 1;
	}
	setting_error(setting, "expected a boolean");
	return 0;
}

static int
parse_int64_setting(config_setting_t *setting, long long *out)
{
	int type = config_setting_type(setting);

	if (type == CONFIG_TYPE_INT) {
		*out = config_setting_get_int(setting);
		return 1;
	}
	if (type == CONFIG_TYPE_INT64) {
		*out = config_setting_get_int64(setting);
		return 1;
	}
	setting_error(setting, "expected an integer");
	return 0;
}

static int
parse_int_setting(config_setting_t *setting, int *out)
{
	long long value;

	if (!parse_int64_setting(setting, &value))
		return 0;
	if (value < INT_MIN || value > INT_MAX) {
		setting_error(setting, "integer out of range");
		return 0;
	}
	*out = (int)value;
	return 1;
}

static int
parse_uint_setting(config_setting_t *setting, unsigned int *out)
{
	long long value;

	if (!parse_int64_setting(setting, &value))
		return 0;
	if (value < 0 || (unsigned long long)value > UINT_MAX) {
		setting_error(setting, "expected an unsigned integer");
		return 0;
	}
	*out = (unsigned int)value;
	return 1;
}

static int
parse_float_setting(config_setting_t *setting, double *out)
{
	int type = config_setting_type(setting);

	if (type == CONFIG_TYPE_FLOAT) {
		*out = config_setting_get_float(setting);
		return 1;
	}
	if (type == CONFIG_TYPE_INT) {
		*out = (double)config_setting_get_int(setting);
		return 1;
	}
	if (type == CONFIG_TYPE_INT64) {
		*out = (double)config_setting_get_int64(setting);
		return 1;
	}
	setting_error(setting, "expected a number");
	return 0;
}

static int
parse_string_setting(config_setting_t *setting, const char **out)
{
	if (config_setting_type(setting) != CONFIG_TYPE_STRING) {
		setting_error(setting, "expected a string");
		return 0;
	}
	*out = config_setting_get_string(setting);
	if (!*out)
		*out = "";
	return 1;
}

static int
hex_digit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int
parse_color_setting(config_setting_t *setting, float out[4])
{
	int type = config_setting_type(setting);
	int len, i;
	unsigned int value = 0;

	if (type == CONFIG_TYPE_STRING) {
		const char *str = config_setting_get_string(setting);
		const char *hex;
		int digit;

		if (!str || str[0] != '#') {
			setting_error(setting, "color must be '#rrggbb' or '#rrggbbaa'");
			return 0;
		}
		hex = str + 1;
		len = (int)strlen(hex);
		if (len != 6 && len != 8) {
			setting_error(setting, "color must have 6 or 8 hex digits");
			return 0;
		}
		for (i = 0; i < len; i++) {
			digit = hex_digit(hex[i]);
			if (digit < 0) {
				setting_error(setting, "invalid hex digit in color '%s'", str);
				return 0;
			}
			value = (value << 4) | (unsigned int)digit;
		}
		if (len == 6)
			value = (value << 8) | 0xffu;
		out[0] = (float)(((value >> 24) & 0xffu) / 255.0);
		out[1] = (float)(((value >> 16) & 0xffu) / 255.0);
		out[2] = (float)(((value >> 8) & 0xffu) / 255.0);
		out[3] = (float)((value & 0xffu) / 255.0);
		return 1;
	}
	if (is_sequence(setting)) {
		if (config_setting_length(setting) != 4) {
			setting_error(setting, "color array must contain 4 numbers");
			return 0;
		}
		for (i = 0; i < 4; i++) {
			config_setting_t *elem = config_setting_get_elem(setting, (unsigned int)i);
			double number;

			if (!elem || !config_setting_is_number(elem)) {
				setting_error(setting, "color array must contain numbers");
				return 0;
			}
			if (!parse_float_setting(elem, &number))
				return 0;
			out[i] = (float)number;
		}
		return 1;
	}
	if (type == CONFIG_TYPE_INT) {
		value = (uint32_t)config_setting_get_int(setting);
	} else if (type == CONFIG_TYPE_INT64) {
		value = (uint32_t)config_setting_get_int64(setting);
	} else {
		setting_error(setting, "expected a color string, array, or integer");
		return 0;
	}
	out[0] = (float)(((value >> 24) & 0xffu) / 255.0);
	out[1] = (float)(((value >> 16) & 0xffu) / 255.0);
	out[2] = (float)(((value >> 8) & 0xffu) / 255.0);
	out[3] = (float)((value & 0xffu) / 255.0);
	return 1;
}

static int
parse_enum_setting(config_setting_t *setting, const char *what,
		const char *const *names, const int *values, int count, int *out)
{
	int type = config_setting_type(setting);
	int i;
	long long value;

	if (type == CONFIG_TYPE_STRING) {
		const char *str = config_setting_get_string(setting);

		for (i = 0; i < count; i++) {
			if (strcasecmp(str, names[i]) == 0) {
				*out = values[i];
				return 1;
			}
		}
		setting_error(setting, "invalid %s '%s'", what, str);
		return 0;
	}
	if (parse_int64_setting(setting, &value)) {
		*out = (int)value;
		return 1;
	}
	setting_error(setting, "expected %s name or integer", what);
	return 0;
}

static int
parse_modmask(const char *str, unsigned int modkey, uint32_t *out)
{
	char *copy;
	char *save = NULL;
	char *token;
	uint32_t mask = 0;

	if (!str) {
		*out = 0;
		return 1;
	}
	copy = xstrdup(str);
	if (!copy)
		return 0;
	for (token = strtok_r(copy, "|+ \t", &save); token;
			token = strtok_r(NULL, "|+ \t", &save)) {
		if (strcasecmp(token, "NONE") == 0)
			mask |= 0;
		else if (strcasecmp(token, "MODKEY") == 0)
			mask |= modkey;
		else if (strcasecmp(token, "SHIFT") == 0)
			mask |= WLR_MODIFIER_SHIFT;
		else if (strcasecmp(token, "CAPS") == 0
				|| strcasecmp(token, "CAPSLOCK") == 0)
			mask |= WLR_MODIFIER_CAPS;
		else if (strcasecmp(token, "CTRL") == 0
				|| strcasecmp(token, "CONTROL") == 0)
			mask |= WLR_MODIFIER_CTRL;
		else if (strcasecmp(token, "ALT") == 0
				|| strcasecmp(token, "MOD1") == 0)
			mask |= WLR_MODIFIER_ALT;
		else if (strcasecmp(token, "MOD2") == 0)
			mask |= WLR_MODIFIER_MOD2;
		else if (strcasecmp(token, "MOD3") == 0)
			mask |= WLR_MODIFIER_MOD3;
		else if (strcasecmp(token, "LOGO") == 0
				|| strcasecmp(token, "SUPER") == 0
				|| strcasecmp(token, "WIN") == 0
				|| strcasecmp(token, "MOD4") == 0)
			mask |= WLR_MODIFIER_LOGO;
		else if (strcasecmp(token, "MOD5") == 0)
			mask |= WLR_MODIFIER_MOD5;
		else {
			free(copy);
			return 0;
		}
	}
	free(copy);
	*out = mask;
	return 1;
}

static int
parse_keysym_setting(config_setting_t *setting, xkb_keysym_t *out)
{
	const char *name;
	xkb_keysym_t sym;

	if (!parse_string_setting(setting, &name))
		return 0;
	if (strncmp(name, "XKB_KEY_", 8) == 0)
		name += 8;
	sym = xkb_keysym_from_name(name, XKB_KEYSYM_NO_FLAGS);
	if (sym == XKB_KEY_NoSymbol) {
		setting_error(setting, "unknown key name '%s'", name);
		return 0;
	}
	*out = sym;
	return 1;
}

static int
find_layout_ref(const ConfigData *cfg, const char *name)
{
	size_t i;
	char *end = NULL;
	long index;

	for (i = 0; i < cfg->layout_count; i++) {
		if (strcmp(cfg->layout_list[i].symbol, name) == 0)
			return (int)i;
	}
	if (strcasecmp(name, "tile") == 0) {
		for (i = 0; i < cfg->layout_count; i++)
			if (cfg->layout_list[i].arrange == tile)
				return (int)i;
	} else if (strcasecmp(name, "floating") == 0
			|| strcasecmp(name, "float") == 0
			|| strcasecmp(name, "none") == 0) {
		for (i = 0; i < cfg->layout_count; i++)
			if (!cfg->layout_list[i].arrange)
				return (int)i;
	} else if (strcasecmp(name, "monocle") == 0) {
		for (i = 0; i < cfg->layout_count; i++)
			if (cfg->layout_list[i].arrange == monocle)
				return (int)i;
	}
	if (*name) {
		index = strtol(name, &end, 10);
		if (end && *end == '\0' && index >= 0
				&& (size_t)index < cfg->layout_count)
			return (int)index;
	}
	return -1;
}

static int
parse_layout_ref(const ConfigData *cfg, config_setting_t *setting, size_t *out)
{
	int type = config_setting_type(setting);
	int index;
	long long value;

	if (type == CONFIG_TYPE_STRING) {
		const char *name = config_setting_get_string(setting);

		index = find_layout_ref(cfg, name);
		if (index < 0) {
			setting_error(setting, "unknown layout '%s'", name);
			return 0;
		}
		*out = (size_t)index;
		return 1;
	}
	if (!parse_int64_setting(setting, &value))
		return 0;
	if (value < 0 || (size_t)value >= cfg->layout_count) {
		setting_error(setting, "layout index out of range");
		return 0;
	}
	*out = (size_t)value;
	return 1;
}

static int
parse_transform_setting(config_setting_t *setting, enum wl_output_transform *out)
{
	int type = config_setting_type(setting);
	int value;

	if (type == CONFIG_TYPE_STRING) {
		const char *name = config_setting_get_string(setting);

		if (strcasecmp(name, "normal") == 0)
			*out = WL_OUTPUT_TRANSFORM_NORMAL;
		else if (strcmp(name, "90") == 0)
			*out = WL_OUTPUT_TRANSFORM_90;
		else if (strcmp(name, "180") == 0)
			*out = WL_OUTPUT_TRANSFORM_180;
		else if (strcmp(name, "270") == 0)
			*out = WL_OUTPUT_TRANSFORM_270;
		else if (strcasecmp(name, "flipped") == 0)
			*out = WL_OUTPUT_TRANSFORM_FLIPPED;
		else if (strcasecmp(name, "flipped-90") == 0
				|| strcasecmp(name, "flipped_90") == 0)
			*out = WL_OUTPUT_TRANSFORM_FLIPPED_90;
		else if (strcasecmp(name, "flipped-180") == 0
				|| strcasecmp(name, "flipped_180") == 0)
			*out = WL_OUTPUT_TRANSFORM_FLIPPED_180;
		else if (strcasecmp(name, "flipped-270") == 0
				|| strcasecmp(name, "flipped_270") == 0)
			*out = WL_OUTPUT_TRANSFORM_FLIPPED_270;
		else {
			setting_error(setting, "unknown output transform '%s'", name);
			return 0;
		}
		return 1;
	}
	if (!parse_int_setting(setting, &value))
		return 0;
	if (value < WL_OUTPUT_TRANSFORM_NORMAL
			|| value > WL_OUTPUT_TRANSFORM_FLIPPED_270) {
		setting_error(setting, "output transform out of range");
		return 0;
	}
	*out = (enum wl_output_transform)value;
	return 1;
}

static int
parse_direction_setting(config_setting_t *setting, int *out)
{
	int type = config_setting_type(setting);
	int value;

	if (type == CONFIG_TYPE_STRING) {
		const char *name = config_setting_get_string(setting);

		if (strcasecmp(name, "left") == 0)
			*out = WLR_DIRECTION_LEFT;
		else if (strcasecmp(name, "right") == 0)
			*out = WLR_DIRECTION_RIGHT;
		else if (strcasecmp(name, "up") == 0)
			*out = WLR_DIRECTION_UP;
		else if (strcasecmp(name, "down") == 0)
			*out = WLR_DIRECTION_DOWN;
		else {
			setting_error(setting, "invalid direction '%s'", name);
			return 0;
		}
		return 1;
	}
	if (!parse_int_setting(setting, &value))
		return 0;
	*out = value;
	return 1;
}

static int
parse_moveresize_setting(config_setting_t *setting, uint32_t *out)
{
	int type = config_setting_type(setting);
	int value;

	if (type == CONFIG_TYPE_STRING) {
		const char *name = config_setting_get_string(setting);

		if (strcasecmp(name, "move") == 0)
			*out = CurMove;
		else if (strcasecmp(name, "resize") == 0)
			*out = CurResize;
		else if (strcasecmp(name, "normal") == 0)
			*out = CurNormal;
		else {
			setting_error(setting, "invalid moveresize mode '%s'", name);
			return 0;
		}
		return 1;
	}
	if (!parse_int_setting(setting, &value))
		return 0;
	if (value < 0) {
		setting_error(setting, "invalid moveresize mode");
		return 0;
	}
	*out = (uint32_t)value;
	return 1;
}

static int
parse_button_setting(config_setting_t *setting, unsigned int *out)
{
	int type = config_setting_type(setting);
	const char *name;
	char *end = NULL;
	long value;

	if (type == CONFIG_TYPE_STRING) {
		name = config_setting_get_string(setting);
		if (strcasecmp(name, "left") == 0
				|| strcasecmp(name, "BTN_LEFT") == 0) {
			*out = BTN_LEFT;
			return 1;
		}
		if (strcasecmp(name, "right") == 0
				|| strcasecmp(name, "BTN_RIGHT") == 0) {
			*out = BTN_RIGHT;
			return 1;
		}
		if (strcasecmp(name, "middle") == 0
				|| strcasecmp(name, "BTN_MIDDLE") == 0) {
			*out = BTN_MIDDLE;
			return 1;
		}
		if (strcasecmp(name, "side") == 0
				|| strcasecmp(name, "BTN_SIDE") == 0) {
			*out = BTN_SIDE;
			return 1;
		}
		errno = 0;
		value = strtol(name, &end, 0);
		if (errno == 0 && name[0] && end && *end == '\0'
				&& value >= 0 && (unsigned long)value <= UINT_MAX) {
			*out = (unsigned int)value;
			return 1;
		}
		setting_error(setting, "unknown mouse button '%s'", name);
		return 0;
	}
	return parse_uint_setting(setting, out);
}

/* --------------------------------------------------------------------------
 * Setting sections.
 * -------------------------------------------------------------------------- */
static int
parse_scalars(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *setting;
	int type;
	const char *str;
	uint32_t new_modkey;
	int tagcount;

	setting = config_setting_get_member(root, "log_level");
	if (setting) {
		type = config_setting_type(setting);
		if (type == CONFIG_TYPE_STRING) {
			str = config_setting_get_string(setting);
			if (strcasecmp(str, "silent") == 0)
				cfg->log_level = WLR_SILENT;
			else if (strcasecmp(str, "error") == 0)
				cfg->log_level = WLR_ERROR;
			else if (strcasecmp(str, "info") == 0)
				cfg->log_level = WLR_INFO;
			else if (strcasecmp(str, "debug") == 0)
				cfg->log_level = WLR_DEBUG;
			else {
				setting_error(setting, "unknown log level '%s'", str);
				return 0;
			}
		} else if (parse_int_setting(setting, &cfg->log_level)) {
			if (cfg->log_level < WLR_SILENT
					|| cfg->log_level >= WLR_LOG_IMPORTANCE_LAST) {
				setting_error(setting, "log level out of range");
				return 0;
			}
		} else {
			return 0;
		}
	}

	setting = config_setting_get_member(root, "tagcount");
	if (setting) {
		if (!parse_int_setting(setting, &tagcount))
			return 0;
		if (tagcount < 1 || tagcount > 31) {
			setting_error(setting, "tagcount must be between 1 and 31");
			return 0;
		}
		cfg->tagmask = (1u << tagcount) - 1u;
	}

	setting = config_setting_get_member(root, "modkey");
	if (setting) {
		if (!parse_string_setting(setting, &str))
			return 0;
		if (!parse_modmask(str, cfg->modkey, &new_modkey)) {
			setting_error(setting, "invalid modifier list '%s'", str);
			return 0;
		}
		cfg->modkey = new_modkey;
	}
	return 1;
}

static int
parse_appearance(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *group, *setting;
	double number;

	if (!lookup_group(root, "appearance", &group))
		return 0;
	if (!group)
		return 1;

	if ((setting = config_setting_get_member(group, "sloppyfocus"))
			&& !parse_bool_setting(setting, &cfg->sloppyfocus))
		return 0;
	if ((setting = config_setting_get_member(group, "bypass_surface_visibility"))
			&& !parse_bool_setting(setting, &cfg->bypass_surface_visibility))
		return 0;
	if ((setting = config_setting_get_member(group, "smartgaps"))
			&& !parse_bool_setting(setting, &cfg->smartgaps))
		return 0;
	if ((setting = config_setting_get_member(group, "gaps"))
			&& !parse_bool_setting(setting, &cfg->gaps))
		return 0;
	if ((setting = config_setting_get_member(group, "gappx"))
			&& !parse_uint_setting(setting, &cfg->gappx))
		return 0;
	if ((setting = config_setting_get_member(group, "borderpx"))
			&& !parse_uint_setting(setting, &cfg->borderpx))
		return 0;
	if ((setting = config_setting_get_member(group, "rootcolor"))
			&& !parse_color_setting(setting, cfg->rootcolor))
		return 0;
	if ((setting = config_setting_get_member(group, "bordercolor"))
			&& !parse_color_setting(setting, cfg->bordercolor))
		return 0;
	if ((setting = config_setting_get_member(group, "focuscolor"))
			&& !parse_color_setting(setting, cfg->focuscolor))
		return 0;
	if ((setting = config_setting_get_member(group, "urgentcolor"))
			&& !parse_color_setting(setting, cfg->urgentcolor))
		return 0;
	if ((setting = config_setting_get_member(group, "fullscreen_bg"))
			&& !parse_color_setting(setting, cfg->fullscreen_bg))
		return 0;
	if ((setting = config_setting_get_member(group, "default_opacity"))) {
		if (!parse_float_setting(setting, &number))
			return 0;
		cfg->default_opacity = (float)number;
	}
	return 1;
}

static int
parse_owned_string_setting(config_setting_t *setting, char **target)
{
	const char *str;
	char *copy;

	if (!parse_string_setting(setting, &str))
		return 0;
	copy = (*str) ? xstrdup(str) : NULL;
	if (*str && !copy) {
		setting_error(setting, "out of memory");
		return 0;
	}
	free(*target);
	*target = copy;
	return 1;
}

static int
parse_xkb(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *group, *setting;

	if (!lookup_group(root, "xkb", &group))
		return 0;
	if (!group)
		return 1;

	if ((setting = config_setting_get_member(group, "rules"))
			&& !parse_owned_string_setting(setting, &cfg->xkb_rules_str))
		return 0;
	if ((setting = config_setting_get_member(group, "model"))
			&& !parse_owned_string_setting(setting, &cfg->xkb_model_str))
		return 0;
	if ((setting = config_setting_get_member(group, "layout"))
			&& !parse_owned_string_setting(setting, &cfg->xkb_layout_str))
		return 0;
	if ((setting = config_setting_get_member(group, "variant"))
			&& !parse_owned_string_setting(setting, &cfg->xkb_variant_str))
		return 0;
	if ((setting = config_setting_get_member(group, "options"))
			&& !parse_owned_string_setting(setting, &cfg->xkb_options_str))
		return 0;
	return 1;
}

static int
parse_keyboard(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *group, *setting;
	int value;

	if (!lookup_group(root, "keyboard", &group))
		return 0;
	if (!group)
		return 1;
	if ((setting = config_setting_get_member(group, "repeat_rate"))) {
		if (!parse_int_setting(setting, &value))
			return 0;
		if (value < 0) {
			setting_error(setting, "repeat_rate must be non-negative");
			return 0;
		}
		cfg->repeat_rate = value;
	}
	if ((setting = config_setting_get_member(group, "repeat_delay"))) {
		if (!parse_int_setting(setting, &value))
			return 0;
		if (value < 0) {
			setting_error(setting, "repeat_delay must be non-negative");
			return 0;
		}
		cfg->repeat_delay = value;
	}
	return 1;
}

static int
parse_trackpad(ConfigData *cfg, config_setting_t *root)
{
	static const char *const scroll_names[] = {
		"no_scroll", "2fg", "edge", "button_down"
	};
	static const int scroll_values[] = {
		LIBINPUT_CONFIG_SCROLL_NO_SCROLL,
		LIBINPUT_CONFIG_SCROLL_2FG,
		LIBINPUT_CONFIG_SCROLL_EDGE,
		LIBINPUT_CONFIG_SCROLL_ON_BUTTON_DOWN
	};
	static const char *const click_names[] = {
		"none", "button_areas", "clickfinger"
	};
	static const int click_values[] = {
		LIBINPUT_CONFIG_CLICK_METHOD_NONE,
		LIBINPUT_CONFIG_CLICK_METHOD_BUTTON_AREAS,
		LIBINPUT_CONFIG_CLICK_METHOD_CLICKFINGER
	};
	static const char *const send_names[] = {
		"enabled", "disabled", "disabled_on_external_mouse"
	};
	static const int send_values[] = {
		LIBINPUT_CONFIG_SEND_EVENTS_ENABLED,
		LIBINPUT_CONFIG_SEND_EVENTS_DISABLED,
		LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE
	};
	static const char *const accel_names[] = {
		"flat", "adaptive"
	};
	static const int accel_values[] = {
		LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT,
		LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE
	};
	static const char *const button_names[] = {
		"lrm", "lmr"
	};
	static const int button_values[] = {
		LIBINPUT_CONFIG_TAP_MAP_LRM,
		LIBINPUT_CONFIG_TAP_MAP_LMR
	};
	config_setting_t *group, *setting;
	double number;
	int value;

	if (!lookup_group(root, "trackpad", &group))
		return 0;
	if (!group)
		return 1;

	if ((setting = config_setting_get_member(group, "tap_to_click"))
			&& !parse_bool_setting(setting, &cfg->tap_to_click))
		return 0;
	if ((setting = config_setting_get_member(group, "tap_and_drag"))
			&& !parse_bool_setting(setting, &cfg->tap_and_drag))
		return 0;
	if ((setting = config_setting_get_member(group, "drag_lock"))
			&& !parse_bool_setting(setting, &cfg->drag_lock))
		return 0;
	if ((setting = config_setting_get_member(group, "natural_scrolling"))
			&& !parse_bool_setting(setting, &cfg->natural_scrolling))
		return 0;
	if ((setting = config_setting_get_member(group, "disable_while_typing"))
			&& !parse_bool_setting(setting, &cfg->disable_while_typing))
		return 0;
	if ((setting = config_setting_get_member(group, "left_handed"))
			&& !parse_bool_setting(setting, &cfg->left_handed))
		return 0;
	if ((setting = config_setting_get_member(group, "middle_button_emulation"))
			&& !parse_bool_setting(setting, &cfg->middle_button_emulation))
		return 0;
	if ((setting = config_setting_get_member(group, "scroll_method"))) {
		if (!parse_enum_setting(setting, "scroll method", scroll_names,
				scroll_values, (int)LENGTH(scroll_names), &value))
			return 0;
		cfg->scroll_method = (enum libinput_config_scroll_method)value;
	}
	if ((setting = config_setting_get_member(group, "click_method"))) {
		if (!parse_enum_setting(setting, "click method", click_names,
				click_values, (int)LENGTH(click_names), &value))
			return 0;
		cfg->click_method = (enum libinput_config_click_method)value;
	}
	if ((setting = config_setting_get_member(group, "send_events_mode"))) {
		if (!parse_enum_setting(setting, "send events mode", send_names,
				send_values, (int)LENGTH(send_names), &value))
			return 0;
		cfg->send_events_mode = (uint32_t)value;
	}
	if ((setting = config_setting_get_member(group, "accel_profile"))) {
		if (!parse_enum_setting(setting, "accel profile", accel_names,
				accel_values, (int)LENGTH(accel_names), &value))
			return 0;
		cfg->accel_profile = (enum libinput_config_accel_profile)value;
	}
	if ((setting = config_setting_get_member(group, "accel_speed"))) {
		if (!parse_float_setting(setting, &number))
			return 0;
		cfg->accel_speed = number;
	}
	if ((setting = config_setting_get_member(group, "button_map"))) {
		if (!parse_enum_setting(setting, "tap button map", button_names,
				button_values, (int)LENGTH(button_names), &value))
			return 0;
		cfg->button_map = (enum libinput_config_tap_button_map)value;
	}
	return 1;
}

static int
parse_layouts(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *list, *entry, *setting;
	Layout new_layouts[DWL_MAX_LAYOUTS];
	const char *symbol;
	const char *arrange;
	char *copy;
	int count, i, j;
	size_t idx;
	ptrdiff_t old_idx;

	if (!lookup_sequence(root, "layouts", &list))
		return 0;
	if (!list)
		return 1;

	memset(new_layouts, 0, sizeof(new_layouts));
	count = config_setting_length(list);
	if (count < 1 || count > DWL_MAX_LAYOUTS) {
		setting_error(list, "layouts must contain between 1 and %d entries",
				DWL_MAX_LAYOUTS);
		return 0;
	}
	for (i = 0; i < count; i++) {
		entry = config_setting_get_elem(list, (unsigned int)i);
		if (!entry || !config_setting_is_group(entry)) {
			setting_error(entry ? entry : list,
					"layout %d must be a group", i);
			goto fail;
		}
		setting = config_setting_get_member(entry, "symbol");
		if (!setting) {
			setting_error(entry, "layout %d needs a symbol", i);
			goto fail;
		}
		if (!parse_string_setting(setting, &symbol))
			goto fail;
		if (!*symbol) {
			setting_error(setting, "layout symbol cannot be empty");
			goto fail;
		}
		copy = xstrdup(symbol);
		if (!copy) {
			setting_error(setting, "out of memory");
			goto fail;
		}
		new_layouts[i].symbol = copy;

		setting = config_setting_get_member(entry, "arrange");
		if (setting) {
			if (!parse_string_setting(setting, &arrange))
				goto fail;
			if (strcasecmp(arrange, "tile") == 0)
				new_layouts[i].arrange = tile;
			else if (strcasecmp(arrange, "monocle") == 0)
				new_layouts[i].arrange = monocle;
			else if (strcasecmp(arrange, "floating") == 0
					|| strcasecmp(arrange, "float") == 0
					|| strcasecmp(arrange, "none") == 0)
				new_layouts[i].arrange = NULL;
			else {
				setting_error(setting, "unknown layout arrange mode '%s'",
						arrange);
				goto fail;
			}
		}
	}

	for (i = 0; i < (int)cfg->layout_count; i++)
		free((void *)cfg->layout_list[i].symbol);
	memset(cfg->layout_list, 0, sizeof(cfg->layout_list));
	memcpy(cfg->layout_list, new_layouts, sizeof(new_layouts));
	cfg->layout_count = (size_t)count;

	/* Existing monitor rules point into cfg->layout_list; clamp them if the
	 * new layout list is shorter. */
	for (idx = 0; idx < cfg->monitor_count; idx++) {
		if (!cfg->monitor_list[idx].lt) {
			cfg->monitor_list[idx].lt = &cfg->layout_list[0];
			continue;
		}
		old_idx = cfg->monitor_list[idx].lt - cfg->layout_list;
		if (old_idx < 0)
			old_idx = 0;
		if ((size_t)old_idx >= cfg->layout_count)
			old_idx = (ptrdiff_t)cfg->layout_count - 1;
		cfg->monitor_list[idx].lt = &cfg->layout_list[old_idx];
	}
	return 1;

fail:
	for (j = 0; j < DWL_MAX_LAYOUTS; j++)
		free((void *)new_layouts[j].symbol);
	return 0;
}

static int
parse_monitors(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *list, *entry, *setting;
	MonitorRule *new_monitors;
	const char *str;
	char *copy;
	int count, i, fallback;
	int idx;
	size_t layout_idx;
	double number;
	enum wl_output_transform transform;

	if (!lookup_sequence(root, "monitors", &list))
		return 0;
	if (!list)
		return 1;

	count = config_setting_length(list);
	if (count < 1) {
		setting_error(list, "monitors must contain a fallback rule");
		return 0;
	}
	new_monitors = calloc((size_t)count, sizeof(*new_monitors));
	if (!new_monitors) {
		setting_error(list, "out of memory");
		return 0;
	}
	fallback = 0;
	for (i = 0; i < count; i++) {
		MonitorRule *rule = &new_monitors[i];

		rule->mfact = 0.55f;
		rule->nmaster = 1;
		rule->scale = 1.0f;
		rule->lt = NULL;
		rule->rr = WL_OUTPUT_TRANSFORM_NORMAL;
		rule->x = -1;
		rule->y = -1;

		entry = config_setting_get_elem(list, (unsigned int)i);
		if (!entry || !config_setting_is_group(entry)) {
			setting_error(entry ? entry : list,
					"monitor %d must be a group", i);
			goto fail;
		}
		setting = config_setting_get_member(entry, "name");
		if (setting) {
			if (!parse_string_setting(setting, &str))
				goto fail;
			if (*str) {
				copy = xstrdup(str);
				if (!copy) {
					setting_error(setting, "out of memory");
					goto fail;
				}
				rule->name = copy;
			}
		}
		if (!rule->name)
			fallback = 1;
		if ((setting = config_setting_get_member(entry, "mfact"))) {
			if (!parse_float_setting(setting, &number))
				goto fail;
			if (number <= 0.0 || number >= 1.0) {
				setting_error(setting, "mfact must be between 0 and 1");
				goto fail;
			}
			rule->mfact = (float)number;
		}
		if ((setting = config_setting_get_member(entry, "nmaster"))) {
			if (!parse_int_setting(setting, &rule->nmaster))
				goto fail;
			if (rule->nmaster < 0) {
				setting_error(setting, "nmaster must be non-negative");
				goto fail;
			}
		}
		if ((setting = config_setting_get_member(entry, "scale"))) {
			if (!parse_float_setting(setting, &number))
				goto fail;
			if (number <= 0.0) {
				setting_error(setting, "scale must be positive");
				goto fail;
			}
			rule->scale = (float)number;
		}
		setting = config_setting_get_member(entry, "layout");
		if (setting) {
			if (!parse_layout_ref(cfg, setting, &layout_idx))
				goto fail;
			rule->lt = &cfg->layout_list[layout_idx];
		}
		if ((setting = config_setting_get_member(entry, "transform"))) {
			if (!parse_transform_setting(setting, &transform))
				goto fail;
			rule->rr = transform;
		}
		if ((setting = config_setting_get_member(entry, "x"))
				&& !parse_int_setting(setting, &rule->x))
			goto fail;
		if ((setting = config_setting_get_member(entry, "y"))
				&& !parse_int_setting(setting, &rule->y))
			goto fail;

		if (!rule->lt) {
			idx = find_layout_ref(cfg, "monocle");
			if (idx < 0)
				idx = 0;
			rule->lt = &cfg->layout_list[idx];
		}
	}
	if (!fallback) {
		setting_error(list, "monitors must include a fallback rule without a name");
		goto fail;
	}

	for (i = 0; i < (int)cfg->monitor_count; i++)
		free((void *)cfg->monitor_list[i].name);
	free(cfg->monitor_list);
	cfg->monitor_list = new_monitors;
	cfg->monitor_count = (size_t)count;
	return 1;

fail:
	for (i = 0; i < count; i++)
		free((void *)new_monitors[i].name);
	free(new_monitors);
	return 0;
}

static int
parse_rules(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *list, *entry, *setting;
	Rule *new_rules;
	const char *str;
	char *copy;
	int count, i;
	long long number;

	if (!lookup_sequence(root, "rules", &list))
		return 0;
	if (!list)
		return 1;

	count = config_setting_length(list);
	new_rules = calloc(count > 0 ? (size_t)count : 1, sizeof(*new_rules));
	if (!new_rules) {
		setting_error(list, "out of memory");
		return 0;
	}
	for (i = 0; i < count; i++) {
		Rule *rule = &new_rules[i];

		rule->opacity = cfg->default_opacity;
		rule->monitor = -1;

		entry = config_setting_get_elem(list, (unsigned int)i);
		if (!entry || !config_setting_is_group(entry)) {
			setting_error(entry ? entry : list,
					"rule %d must be a group", i);
			goto fail;
		}
		setting = config_setting_get_member(entry, "appid");
		if (!setting)
			setting = config_setting_get_member(entry, "app_id");
		if (!setting)
			setting = config_setting_get_member(entry, "id");
		if (setting) {
			if (!parse_string_setting(setting, &str))
				goto fail;
			if (*str) {
				copy = xstrdup(str);
				if (!copy) {
					setting_error(setting, "out of memory");
					goto fail;
				}
				rule->id = copy;
			}
		}
		if ((setting = config_setting_get_member(entry, "title"))) {
			if (!parse_string_setting(setting, &str))
				goto fail;
			if (*str) {
				copy = xstrdup(str);
				if (!copy) {
					setting_error(setting, "out of memory");
					goto fail;
				}
				rule->title = copy;
			}
		}
		if ((setting = config_setting_get_member(entry, "tags"))) {
			int type = config_setting_type(setting);

			if (type == CONFIG_TYPE_STRING) {
				if (!parse_string_setting(setting, &str))
					goto fail;
				if (strcasecmp(str, "all") == 0)
					rule->tags = ~0u;
				else {
					setting_error(setting, "tags must be a mask or 'all'");
					goto fail;
				}
			} else {
				if (!parse_int64_setting(setting, &number))
					goto fail;
				rule->tags = (uint32_t)number;
			}
		}
		if ((setting = config_setting_get_member(entry, "floating"))
				&& !parse_bool_setting(setting, &rule->isfloating))
			goto fail;
		if ((setting = config_setting_get_member(entry, "opacity"))) {
			double opacity;

			if (!parse_float_setting(setting, &opacity))
				goto fail;
			rule->opacity = (float)opacity;
		}
		if ((setting = config_setting_get_member(entry, "monitor"))
				&& !parse_int_setting(setting, &rule->monitor))
			goto fail;
	}

	for (i = 0; i < (int)cfg->rule_count; i++) {
		free((void *)cfg->rule_list[i].id);
		free((void *)cfg->rule_list[i].title);
	}
	free(cfg->rule_list);
	cfg->rule_list = new_rules;
	cfg->rule_count = (size_t)count;
	return 1;

fail:
	for (i = 0; i < count; i++) {
		free((void *)new_rules[i].id);
		free((void *)new_rules[i].title);
	}
	free(new_rules);
	return 0;
}

static void
free_argv(char **argv)
{
	size_t i;

	if (!argv)
		return;
	for (i = 0; argv[i]; i++)
		free(argv[i]);
	free(argv);
}

static int
add_spawn_argv(ConfigData *cfg, char **argv)
{
	char ***new_list;

	new_list = realloc(cfg->spawn_list,
			(cfg->spawn_count + 1) * sizeof(*new_list));
	if (!new_list)
		return 0;
	cfg->spawn_list = new_list;
	cfg->spawn_list[cfg->spawn_count++] = argv;
	return 1;
}

static int
parse_spawn_setting(ConfigData *cfg, config_setting_t *setting, Arg *arg)
{
	int type = config_setting_type(setting);
	char **argv;
	const char *str;
	char *copy;
	int count, i;

	if (type == CONFIG_TYPE_STRING) {
		if (!parse_string_setting(setting, &str))
			return 0;
		argv = calloc(4, sizeof(*argv));
		if (!argv) {
			setting_error(setting, "out of memory");
			return 0;
		}
		argv[0] = xstrdup("/bin/sh");
		argv[1] = xstrdup("-c");
		argv[2] = xstrdup(str);
		if (!argv[0] || !argv[1] || !argv[2]) {
			setting_error(setting, "out of memory");
			free_argv(argv);
			return 0;
		}
	} else if (is_sequence(setting)) {
		count = config_setting_length(setting);
		if (count < 1) {
			setting_error(setting, "spawn argument list cannot be empty");
			return 0;
		}
		argv = calloc((size_t)count + 1, sizeof(*argv));
		if (!argv) {
			setting_error(setting, "out of memory");
			return 0;
		}
		for (i = 0; i < count; i++) {
			config_setting_t *elem = config_setting_get_elem(setting,
					(unsigned int)i);

			if (!elem || config_setting_type(elem) != CONFIG_TYPE_STRING) {
				setting_error(elem ? elem : setting,
						"spawn arguments must be strings");
				free_argv(argv);
				return 0;
			}
			copy = xstrdup(config_setting_get_string(elem));
			if (!copy) {
				setting_error(elem, "out of memory");
				free_argv(argv);
				return 0;
			}
			argv[i] = copy;
		}
	} else {
		setting_error(setting,
				"spawn arg must be an argv list or a shell command string");
		return 0;
	}
	if (!add_spawn_argv(cfg, argv)) {
		setting_error(setting, "out of memory");
		free_argv(argv);
		return 0;
	}
	arg->v = argv;
	return 1;
}

static const ActionSpec *
find_action(const char *name)
{
	size_t i;

	for (i = 0; i < LENGTH(action_specs); i++) {
		if (strcasecmp(action_specs[i].name, name) == 0)
			return &action_specs[i];
	}
	return NULL;
}

static int
parse_action_arg(ConfigData *cfg, config_setting_t *entry,
		const ActionSpec *spec, Arg *arg)
{
	config_setting_t *argset = config_setting_get_member(entry, "arg");
	int type;
	int value;
	uint32_t uvalue;
	double number;
	long long integer;
	const char *str;
	size_t layout_idx;

	memset(arg, 0, sizeof(*arg));
	type = argset ? config_setting_type(argset) : 0;
	switch (spec->arg) {
	case ARG_NONE:
		return 1;
	case ARG_INT:
		if (!argset) {
			setting_error(entry, "action '%s' requires an integer arg",
					spec->name);
			return 0;
		}
		if (!parse_int_setting(argset, &arg->i))
			return 0;
		return 1;
	case ARG_UINT:
		if (!argset) {
			arg->ui = 0;
			return 1;
		}
		if (type == CONFIG_TYPE_STRING) {
			if (!parse_string_setting(argset, &str))
				return 0;
			if (strcasecmp(str, "all") == 0) {
				arg->ui = ~0u;
				return 1;
			}
			setting_error(argset, "invalid tag mask '%s'", str);
			return 0;
		}
		if (!parse_int64_setting(argset, &integer))
			return 0;
		arg->ui = (uint32_t)integer;
		return 1;
	case ARG_FLOAT:
		if (!argset) {
			setting_error(entry, "action '%s' requires a numeric arg",
					spec->name);
			return 0;
		}
		if (!parse_float_setting(argset, &number))
			return 0;
		arg->f = (float)number;
		return 1;
	case ARG_SPAWN:
		if (!argset) {
			setting_error(entry, "action 'spawn' requires an arg");
			return 0;
		}
		return parse_spawn_setting(cfg, argset, arg);
	case ARG_LAYOUT:
		if (!argset)
			return 1;
		if (!parse_layout_ref(cfg, argset, &layout_idx))
			return 0;
		arg->v = &cfg->layout_list[layout_idx];
		return 1;
	case ARG_DIRECTION:
		if (!argset) {
			setting_error(entry, "action '%s' requires a direction arg",
					spec->name);
			return 0;
		}
		if (!parse_direction_setting(argset, &value))
			return 0;
		arg->i = value;
		return 1;
	case ARG_MOVERESIZE:
		if (!argset) {
			setting_error(entry, "action '%s' requires a mode arg",
					spec->name);
			return 0;
		}
		if (!parse_moveresize_setting(argset, &uvalue))
			return 0;
		arg->ui = uvalue;
		return 1;
	}
	setting_error(entry, "internal error parsing action '%s'", spec->name);
	return 0;
}

static int
parse_keybinds(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *list, *entry, *setting;
	Key *new_keys;
	const ActionSpec *spec;
	const char *str;
	Arg arg;
	uint32_t mod;
	xkb_keysym_t keysym;
	int count, i;

	if (!lookup_sequence(root, "keybinds", &list))
		return 0;
	if (!list)
		return 1;

	count = config_setting_length(list);
	new_keys = calloc(count > 0 ? (size_t)count : 1, sizeof(*new_keys));
	if (!new_keys) {
		setting_error(list, "out of memory");
		return 0;
	}
	for (i = 0; i < count; i++) {
		entry = config_setting_get_elem(list, (unsigned int)i);
		if (!entry || !config_setting_is_group(entry)) {
			setting_error(entry ? entry : list,
					"keybind %d must be a group", i);
			goto fail;
		}
		mod = 0;
		setting = config_setting_get_member(entry, "mod");
		if (setting) {
			if (!parse_string_setting(setting, &str))
				goto fail;
			if (!parse_modmask(str, cfg->modkey, &mod)) {
				setting_error(setting, "invalid modifier list '%s'", str);
				goto fail;
			}
		}
		setting = config_setting_get_member(entry, "key");
		if (!setting) {
			setting_error(entry, "keybind %d is missing 'key'", i);
			goto fail;
		}
		if (!parse_keysym_setting(setting, &keysym))
			goto fail;
		setting = config_setting_get_member(entry, "action");
		if (!setting) {
			setting_error(entry, "keybind %d is missing 'action'", i);
			goto fail;
		}
		if (!parse_string_setting(setting, &str))
			goto fail;
		spec = find_action(str);
		if (!spec) {
			setting_error(setting, "unknown action '%s'", str);
			goto fail;
		}
		if (!parse_action_arg(cfg, entry, spec, &arg))
			goto fail;
		new_keys[i].mod = mod;
		new_keys[i].keysym = keysym;
		new_keys[i].func = spec->func;
		new_keys[i].arg = arg;
	}
	free(cfg->key_list);
	cfg->key_list = new_keys;
	cfg->key_count = (size_t)count;
	return 1;

fail:
	free(new_keys);
	return 0;
}

static int
parse_buttons(ConfigData *cfg, config_setting_t *root)
{
	config_setting_t *list, *entry, *setting;
	Button *new_buttons;
	const ActionSpec *spec;
	const char *str;
	Arg arg;
	uint32_t mod;
	unsigned int button;
	int count, i;

	if (!lookup_sequence(root, "buttons", &list))
		return 0;
	if (!list)
		return 1;

	count = config_setting_length(list);
	new_buttons = calloc(count > 0 ? (size_t)count : 1, sizeof(*new_buttons));
	if (!new_buttons) {
		setting_error(list, "out of memory");
		return 0;
	}
	for (i = 0; i < count; i++) {
		entry = config_setting_get_elem(list, (unsigned int)i);
		if (!entry || !config_setting_is_group(entry)) {
			setting_error(entry ? entry : list,
					"button binding %d must be a group", i);
			goto fail;
		}
		mod = 0;
		setting = config_setting_get_member(entry, "mod");
		if (setting) {
			if (!parse_string_setting(setting, &str))
				goto fail;
			if (!parse_modmask(str, cfg->modkey, &mod)) {
				setting_error(setting, "invalid modifier list '%s'", str);
				goto fail;
			}
		}
		setting = config_setting_get_member(entry, "button");
		if (!setting) {
			setting_error(entry, "button binding %d is missing 'button'", i);
			goto fail;
		}
		if (!parse_button_setting(setting, &button))
			goto fail;
		setting = config_setting_get_member(entry, "action");
		if (!setting) {
			setting_error(entry, "button binding %d is missing 'action'", i);
			goto fail;
		}
		if (!parse_string_setting(setting, &str))
			goto fail;
		spec = find_action(str);
		if (!spec) {
			setting_error(setting, "unknown action '%s'", str);
			goto fail;
		}
		if (!parse_action_arg(cfg, entry, spec, &arg))
			goto fail;
		new_buttons[i].mod = mod;
		new_buttons[i].button = button;
		new_buttons[i].func = spec->func;
		new_buttons[i].arg = arg;
	}
	free(cfg->button_list);
	cfg->button_list = new_buttons;
	cfg->button_count = (size_t)count;
	return 1;

fail:
	free(new_buttons);
	return 0;
}

static int
parse_root(ConfigData *cfg, config_setting_t *root)
{
	if (!parse_scalars(cfg, root))
		return 0;
	if (!parse_appearance(cfg, root))
		return 0;
	if (!parse_xkb(cfg, root))
		return 0;
	if (!parse_keyboard(cfg, root))
		return 0;
	if (!parse_trackpad(cfg, root))
		return 0;
	if (!parse_layouts(cfg, root))
		return 0;
	if (!parse_monitors(cfg, root))
		return 0;
	if (!parse_rules(cfg, root))
		return 0;
	if (!parse_keybinds(cfg, root))
		return 0;
	if (!parse_buttons(cfg, root))
		return 0;
	return 1;
}

/* --------------------------------------------------------------------------
 * Loading, committing and applying configuration.
 * -------------------------------------------------------------------------- */
static void
config_free_data(ConfigData *cfg)
{
	size_t i;

	if (!cfg)
		return;
	if (cfg->rule_list) {
		for (i = 0; i < cfg->rule_count; i++) {
			free((void *)cfg->rule_list[i].id);
			free((void *)cfg->rule_list[i].title);
		}
		free(cfg->rule_list);
	}
	if (cfg->monitor_list) {
		for (i = 0; i < cfg->monitor_count; i++)
			free((void *)cfg->monitor_list[i].name);
		free(cfg->monitor_list);
	}
	for (i = 0; i < DWL_MAX_LAYOUTS; i++)
		free((void *)cfg->layout_list[i].symbol);
	free(cfg->xkb_rules_str);
	free(cfg->xkb_model_str);
	free(cfg->xkb_layout_str);
	free(cfg->xkb_variant_str);
	free(cfg->xkb_options_str);
	free(cfg->key_list);
	free(cfg->button_list);
	if (cfg->spawn_list) {
		for (i = 0; i < cfg->spawn_count; i++)
			free_argv(cfg->spawn_list[i]);
		free(cfg->spawn_list);
	}
	memset(cfg, 0, sizeof(*cfg));
}

static int
config_defaults(ConfigData *cfg)
{
	config_t config;
	char *buffer, *out;
	size_t length = 0, i, part_length;
	int ok;

	memset(cfg, 0, sizeof(*cfg));
	for (i = 0; i < LENGTH(default_config_parts); i++)
		length += strlen(default_config_parts[i]);
	buffer = malloc(length + 1);
	if (!buffer) {
		fprintf(stderr, "dwl: config: out of memory\n");
		return 0;
	}
	out = buffer;
	for (i = 0; i < LENGTH(default_config_parts); i++) {
		part_length = strlen(default_config_parts[i]);
		memcpy(out, default_config_parts[i], part_length);
		out += part_length;
	}
	*out = '\0';

	config_init(&config);
	if (!config_read_string(&config, buffer)) {
		fprintf(stderr, "dwl: config: invalid built-in configuration: %s at line %d\n",
				config_error_text(&config), config_error_line(&config));
		free(buffer);
		config_destroy(&config);
		return 0;
	}
	free(buffer);
	ok = parse_root(cfg, config_root_setting(&config));
	config_destroy(&config);
	if (!ok) {
		config_free_data(cfg);
		return 0;
	}
	return 1;
}

static int
load_file_into(ConfigData *cfg, const char *path)
{
	config_t config;
	int ok;

	config_init(&config);
	if (!config_read_file(&config, path)) {
		fprintf(stderr, "dwl: config: failed to read %s: %s at %s:%d\n",
				path, config_error_text(&config),
				config_error_file(&config) ? config_error_file(&config) : path,
				config_error_line(&config));
		config_destroy(&config);
		return 0;
	}
	ok = parse_root(cfg, config_root_setting(&config));
	config_destroy(&config);
	return ok;
}

static char *
default_path(void)
{
	const char *xdg = getenv("XDG_CONFIG_HOME");
	const char *home = getenv("HOME");
	const char *base;
	const char *suffix;
	char *path;
	size_t len;

	if (xdg && *xdg) {
		base = xdg;
		suffix = "/dwl/dwl.cfg";
	} else if (home && *home) {
		base = home;
		suffix = "/.config/dwl/dwl.cfg";
	} else {
		base = ".";
		suffix = "/.config/dwl/dwl.cfg";
	}
	len = strlen(base) + strlen(suffix) + 1;
	path = malloc(len);
	if (!path)
		return NULL;
	snprintf(path, len, "%s%s", base, suffix);
	return path;
}

static void
remap_layout_pointers(ConfigData *cfg)
{
	size_t i;
	ptrdiff_t index;
	const Layout *layout;

	for (i = 0; i < cfg->monitor_count; i++) {
		layout = cfg->monitor_list[i].lt;
		index = layout ? layout - cfg->layout_list : 0;
		if (index < 0 || (size_t)index >= cfg->layout_count)
			index = 0;
		cfg->monitor_list[i].lt = &layouts[index];
	}
	for (i = 0; i < cfg->key_count; i++) {
		if (cfg->key_list[i].func != setlayout || !cfg->key_list[i].arg.v)
			continue;
		layout = cfg->key_list[i].arg.v;
		index = layout - cfg->layout_list;
		if (index < 0 || (size_t)index >= cfg->layout_count)
			index = 0;
		cfg->key_list[i].arg.v = &layouts[index];
	}
	for (i = 0; i < cfg->button_count; i++) {
		if (cfg->button_list[i].func != setlayout
				|| !cfg->button_list[i].arg.v)
			continue;
		layout = cfg->button_list[i].arg.v;
		index = layout - cfg->layout_list;
		if (index < 0 || (size_t)index >= cfg->layout_count)
			index = 0;
		cfg->button_list[i].arg.v = &layouts[index];
	}
}

static void
apply_config_reload(void)
{
	Client *client;
	Monitor *mon;
	const Rule *rule;
	const float *color;
	const char *appid;
	const char *title;
	float opacity;
	size_t i;
	ptrdiff_t index;

	wlr_log_init(log_level, NULL);

	if (root_bg)
		wlr_scene_rect_set_color(root_bg, rootcolor);

	updatekeyboardgroup();

	wl_list_for_each(client, &clients, link) {
		if (client_is_unmanaged(client))
			continue;
		appid = client_get_appid(client);
		title = client_get_title(client);
		opacity = default_opacity;
		for (rule = rules; rule < rules + rules_count; rule++) {
			if ((!rule->title || strstr(title, rule->title))
					&& (!rule->id || strstr(appid, rule->id)))
				opacity = rule->opacity;
		}
		client->opacity = opacity;
		client->bw = client->isfullscreen ? 0 : borderpx;
		if (client->scene_surface)
			wlr_scene_node_for_each_buffer(&client->scene_surface->node,
					scenebuffersetopacity, client);
		if (client->border[0]) {
			if (client == focustop(client->mon))
				color = focuscolor;
			else if (client->isurgent)
				color = urgentcolor;
			else
				color = bordercolor;
			client_set_border_color(client, color);
		}
		if (client_surface(client)->mapped)
			resize(client, client->geom, 0);
	}

	wl_list_for_each(mon, &mons, link) {
		if (mon->fullscreen_bg)
			wlr_scene_rect_set_color(mon->fullscreen_bg, fullscreen_bg);
		mon->gaps = gaps;
		for (i = 0; i < LENGTH(mon->lt); i++) {
			index = mon->lt[i] ? mon->lt[i] - layouts : 0;
			if (index < 0 || (size_t)index >= layouts_count)
				index = 0;
			mon->lt[i] = &layouts[index];
		}
	}

	wl_list_for_each(mon, &mons, link) {
		if (!mon->wlr_output->enabled)
			continue;
		arrangelayers(mon);
		arrange(mon);
	}
	printstatus();
}

static void
commit_config(ConfigData *cfg, int apply)
{
	ConfigData *old = active_config;
	size_t i;

	remap_layout_pointers(cfg);
	for (i = 0; i < DWL_MAX_LAYOUTS; i++) {
		if (i < cfg->layout_count)
			layouts[i] = cfg->layout_list[i];
		else {
			layouts[i].symbol = NULL;
			layouts[i].arrange = NULL;
		}
	}
	layouts_count = cfg->layout_count;

	sloppyfocus = cfg->sloppyfocus;
	bypass_surface_visibility = cfg->bypass_surface_visibility;
	smartgaps = cfg->smartgaps;
	gaps = cfg->gaps;
	gappx = cfg->gappx;
	borderpx = cfg->borderpx;
	for (i = 0; i < 4; i++) {
		rootcolor[i] = cfg->rootcolor[i];
		bordercolor[i] = cfg->bordercolor[i];
		focuscolor[i] = cfg->focuscolor[i];
		urgentcolor[i] = cfg->urgentcolor[i];
		fullscreen_bg[i] = cfg->fullscreen_bg[i];
	}
	default_opacity = cfg->default_opacity;
	log_level = force_debug ? WLR_DEBUG : cfg->log_level;
	tagmask = cfg->tagmask;

	rules = cfg->rule_list;
	rules_count = cfg->rule_count;
	monrules = cfg->monitor_list;
	monrules_count = cfg->monitor_count;

	xkb_rules.rules = cfg->xkb_rules_str;
	xkb_rules.model = cfg->xkb_model_str;
	xkb_rules.layout = cfg->xkb_layout_str;
	xkb_rules.variant = cfg->xkb_variant_str;
	xkb_rules.options = cfg->xkb_options_str;

	repeat_rate = cfg->repeat_rate;
	repeat_delay = cfg->repeat_delay;
	tap_to_click = cfg->tap_to_click;
	tap_and_drag = cfg->tap_and_drag;
	drag_lock = cfg->drag_lock;
	natural_scrolling = cfg->natural_scrolling;
	disable_while_typing = cfg->disable_while_typing;
	left_handed = cfg->left_handed;
	middle_button_emulation = cfg->middle_button_emulation;
	scroll_method = cfg->scroll_method;
	click_method = cfg->click_method;
	send_events_mode = cfg->send_events_mode;
	accel_profile = cfg->accel_profile;
	accel_speed = cfg->accel_speed;
	button_map = cfg->button_map;

	keys = cfg->key_list;
	keys_count = cfg->key_count;
	buttons = cfg->button_list;
	buttons_count = cfg->button_count;

	active_config = cfg;
	if (old) {
		config_free_data(old);
		free(old);
	}
	if (apply)
		apply_config_reload();
}

int
config_load(const char *path, int debug)
{
	ConfigData *cfg;
	int explicit_path = path && *path;

	force_debug = debug;
	free(config_path);
	config_path = explicit_path ? xstrdup(path) : default_path();
	if (!config_path) {
		fprintf(stderr, "dwl: config: out of memory resolving config path\n");
		return 0;
	}
	cfg = calloc(1, sizeof(*cfg));
	if (!cfg) {
		fprintf(stderr, "dwl: config: out of memory\n");
		return 0;
	}
	if (!config_defaults(cfg)) {
		free(cfg);
		return 0;
	}
	if (access(config_path, F_OK) == 0) {
		if (!load_file_into(cfg, config_path)) {
			config_free_data(cfg);
			free(cfg);
			return 0;
		}
	} else if (explicit_path || errno != ENOENT) {
		fprintf(stderr, "dwl: config: cannot read %s: %s\n",
				config_path, strerror(errno));
		config_free_data(cfg);
		free(cfg);
		return 0;
	}
	commit_config(cfg, 0);
	return 1;
}

int
config_reload(void)
{
	ConfigData *cfg;

	if (!config_path) {
		fprintf(stderr, "dwl: config: no configuration path to reload\n");
		return 0;
	}
	cfg = calloc(1, sizeof(*cfg));
	if (!cfg) {
		fprintf(stderr, "dwl: config: out of memory\n");
		return 0;
	}
	if (!config_defaults(cfg)) {
		free(cfg);
		return 0;
	}
	if (access(config_path, F_OK) != 0) {
		fprintf(stderr, "dwl: config: cannot read %s: %s\n",
				config_path, strerror(errno));
		config_free_data(cfg);
		free(cfg);
		return 0;
	}
	if (!load_file_into(cfg, config_path)) {
		config_free_data(cfg);
		free(cfg);
		return 0;
	}
	commit_config(cfg, 1);
	wlr_log(WLR_INFO, "reloaded configuration from %s", config_path);
	return 1;
}

void
config_free(void)
{
	if (active_config) {
		config_free_data(active_config);
		free(active_config);
		active_config = NULL;
	}
	free(config_path);
	config_path = NULL;
}

void
reloadconfig(const Arg *arg)
{
	(void)arg;
	config_reload();
}
