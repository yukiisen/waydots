/*
 * See LICENSE file for copyright and license details.
 *
 * dwl.h - shared types, state and declarations for the whole compositor.
 *
 * A quick wlroots primer
 * ----------------------
 * wlroots is a library that implements the building blocks of a Wayland
 * compositor; it is *not* a compositor by itself.  dwl wires those building
 * blocks together.  The main objects you will see in this code base are:
 *
 *   - wl_display: the Wayland protocol server.  Clients connect to it over a
 *     Unix socket and it owns the event loop (wl_event_loop) that drives dwl.
 *
 *   - wlr_backend: abstraction over the hardware (DRM/KMS, libinput, nested
 *     Wayland/X11 backends).  It reports new outputs and input devices.
 *
 *   - wlr_renderer / wlr_allocator: turn pixels into GPU or shared-memory
 *     buffers and submit them to outputs.
 *
 *   - wlr_scene: a retained-mode scene graph.  Every visible thing (background
 *     color, windows, borders, panels, popups, drag icons) is a node in a
 *     wlr_scene_tree.  Nodes are arranged in "layers"; dwl renders the scene
 *     graph to each output when its frame event fires.  Because the scene graph
 *     is also used for hit-testing, input and rendering agree on what is on top.
 *
 *   - wlr_surface: the pixels (and input region) of one Wayland surface.  A
 *     client window is described by a protocol object such as
 *     wlr_xdg_toplevel (regular app window) or wlr_layer_surface_v1 (panel,
 *     wallpaper, lock-screen-like surface).  dwl wraps those in Client and
 *     LayerSurface structs respectively.
 *
 *   - wlr_seat: represents the user's "seat" (keyboard + pointer + focus).
 *     Input events are forwarded to the focused surface through the seat.
 *
 *   - wlr_cursor: tracks the pointer position and aggregates events from all
 *     pointer devices.  Its signals (motion, button, axis, frame) are handled
 *     in input.c.
 *
 *   - Listeners: almost all interactions with wlroots are asynchronous.  A
 *     struct wl_listener is registered on a wl_signal; when the event happens
 *     wlroots calls listener->notify(listener, data).  The LISTEN() macro below
 *     fills in a listener and registers it; wl_container_of() recovers the
 *     enclosing struct from the listener pointer inside callbacks.
 *
 * Shared mutable state lives at the bottom of this header and is defined in
 * dwl.c (configuration values are loaded at runtime by config.c).  The
 * actual implementations are grouped by topic:
 *
 *   dwl.c       entry point, compositor setup/teardown, event loop, core state
 *   client.c    xdg-shell client windows: creation, mapping, focus, geometry
 *   layout.c    tiling/floating/monocle layouts, tags, layout commands
 *   monitor.c   outputs/monitors, output layout, rendering frames, output mgmt
 *   input.c     keyboard, pointer, cursor, seat, drag-and-drop, constraints
 *   layer.c     layer-shell surfaces, idle inhibitors, session locking
 *   xwayland.c  optional XWayland support for X11 clients
 *   config.c    libconfig-based runtime configuration loader and reloader
 */
#ifndef DWL_H
#define DWL_H

#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <libinput.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/libinput.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_alpha_modifier_v1.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_drm.h>
#include <wlr/types/wlr_export_dmabuf_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_output_power_management_v1.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <xkbcommon/xkbcommon.h>
#ifdef XWAYLAND
#include <wlr/xwayland.h>
#include <xcb/xcb.h>
#include <xcb/xcb_icccm.h>
#endif

#include "util.h"

/* macros */
#define MAX(A, B)               ((A) > (B) ? (A) : (B))
#define MIN(A, B)               ((A) < (B) ? (A) : (B))
#define CLEANMASK(mask)         (mask & ~WLR_MODIFIER_CAPS)
#define VISIBLEON(C, M)         ((M) && (C)->mon == (M) && ((C)->tags & (M)->tagset[(M)->seltags]))
#define LENGTH(X)               (sizeof X / sizeof X[0])
#define END(A)                  ((A) + LENGTH(A))
/* tagmask is derived from the runtime-configured tagcount. */
#define TAGMASK                 (tagmask)
/* Fixed storage for layouts so monitor/key pointers stay stable across reloads. */
#define DWL_MAX_LAYOUTS         32
/* Register L on signal E; L is embedded in a struct and H is its callback. */
#define LISTEN(E, L, H)         wl_signal_add((E), ((L)->notify = (H), (L)))
/* Same as LISTEN() but heap-allocates a listener that its callback will free. */
#define LISTEN_STATIC(E, H)     do { struct wl_listener *_l = ecalloc(1, sizeof(*_l)); _l->notify = (H); wl_signal_add((E), _l); } while (0)

/* enums */
enum { CurNormal, CurPressed, CurMove, CurResize }; /* cursor modes */
enum { XDGShell, LayerShell, X11 }; /* client types */
/* Scene graph layers, bottom to top.  Each is a wlr_scene_tree child of scene. */
enum { LyrBg, LyrBottom, LyrTile, LyrFloat, LyrTop, LyrFS, LyrOverlay, LyrBlock, NUM_LAYERS };

/* Key/button action argument (integer, float, pointer, or tag mask). */
typedef union {
	int i;
	uint32_t ui;
	float f;
	const void *v;
} Arg;

typedef struct {
	unsigned int mod;
	unsigned int button;
	void (*func)(const Arg *);
	Arg arg;
} Button;

typedef struct Monitor Monitor;

/*
 * A managed window.  dwl supports xdg-shell windows and, when built with
 * XWayland, X11 windows; both are wrapped by this same struct so the rest of
 * the core does not have to care which protocol created the window.
 */
typedef struct {
	/* Must keep this field first: client.h/toplevel lookup relies on reading
	 * the type through a pointer returned by generic surface lookups. */
	unsigned int type; /* XDGShell or X11 */

	Monitor *mon;
	struct wlr_scene_tree *scene;       /* container for border + surface */
	struct wlr_scene_rect *border[4];   /* top, bottom, left, right */
	struct wlr_scene_tree *scene_surface;
	struct wl_list link;                /* clients list, tiling order */
	struct wl_list flink;               /* fstack list, focus order */
	struct wlr_box geom; /* layout-relative, includes border */
	struct wlr_box prev; /* layout-relative, includes border */
	struct wlr_box bounds; /* only width and height are used */
	union {
		struct wlr_xdg_surface *xdg;
		struct wlr_xwayland_surface *xwayland;
	} surface;
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wl_listener commit;
	struct wl_listener map;
	struct wl_listener maximize;
	struct wl_listener unmap;
	struct wl_listener destroy;
	struct wl_listener set_title;
	struct wl_listener fullscreen;
	struct wl_listener set_decoration_mode;
	struct wl_listener destroy_decoration;
#ifdef XWAYLAND
	struct wl_listener activate;
	struct wl_listener associate;
	struct wl_listener dissociate;
	struct wl_listener configure;
	struct wl_listener set_hints;
#endif
	unsigned int bw;
	uint32_t tags;
	int isfloating, isurgent, isfullscreen;
	float opacity;
	uint32_t resize; /* configure serial of a pending resize */
} Client;

typedef struct {
	uint32_t mod;
	xkb_keysym_t keysym;
	void (*func)(const Arg *);
	Arg arg;
} Key;

/*
 * All physical keyboards are merged into one wlr_keyboard_group so the seat
 * only ever deals with a single keyboard (a Wayland protocol limitation).
 * This struct also tracks state needed for compositor key repeat.
 */
typedef struct {
	struct wlr_keyboard_group *wlr_group;

	int nsyms;
	xkb_keysym_t keysymbuf[32]; /* owned copy for key repeat */
	const xkb_keysym_t *keysyms; /* invalid if nsyms == 0 */
	uint32_t mods; /* invalid if nsyms == 0 */
	struct wl_event_source *key_repeat_source;

	struct wl_listener modifiers;
	struct wl_listener key;
	struct wl_listener destroy;
} KeyboardGroup;

/*
 * A layer-shell surface: panels, bars, notification daemons, wallpapers and
 * similar surfaces that position themselves relative to an output edge.
 */
typedef struct {
	/* Must keep this field first */
	unsigned int type; /* LayerShell */

	Monitor *mon;
	struct wlr_scene_tree *scene;
	struct wlr_scene_tree *popups;
	struct wlr_scene_layer_surface_v1 *scene_layer;
	struct wl_list link;
	int mapped;
	struct wlr_layer_surface_v1 *layer_surface;

	struct wl_listener destroy;
	struct wl_listener unmap;
	struct wl_listener surface_commit;
} LayerSurface;

typedef struct {
	const char *symbol;
	void (*arrange)(Monitor *);
} Layout;

/* One output (a monitor/display); wlroots calls outputs "wlr_output". */
struct Monitor {
	struct wl_list link;
	struct wlr_output *wlr_output;
	struct wlr_scene_output *scene_output;
	struct wlr_scene_rect *fullscreen_bg; /* See createmon() for info */
	struct wl_listener frame;
	struct wl_listener destroy;
	struct wl_listener request_state;
	struct wl_listener destroy_lock_surface;
	struct wlr_session_lock_surface_v1 *lock_surface;
	struct wlr_box m; /* monitor area, layout-relative */
	struct wlr_box w; /* window area, layout-relative (minus exclusive layers) */
	struct wl_list layers[4]; /* LayerSurface.link, indexed by layer shell layer */
	const Layout *lt[2]; /* current and previous layout */
	int gaps;
	unsigned int seltags;
	unsigned int sellt;
	uint32_t tagset[2];
	float mfact;
	int gamma_lut_changed;
	int nmaster;
	char ltsymbol[16];
	int asleep;
};

typedef struct {
	const char *name;
	float mfact;
	int nmaster;
	float scale;
	const Layout *lt;
	enum wl_output_transform rr;
	int x, y;
} MonitorRule;

typedef struct {
	struct wlr_pointer_constraint_v1 *constraint;
	struct wl_listener destroy;
} PointerConstraint;

typedef struct {
	const char *id;
	const char *title;
	uint32_t tags;
	int isfloating;
	float opacity;
	int monitor;
} Rule;

typedef struct {
	struct wlr_scene_tree *scene;

	struct wlr_session_lock_v1 *lock;
	struct wl_listener new_surface;
	struct wl_listener unlock;
	struct wl_listener destroy;
} SessionLock;

/* -------------------------------------------------------------------------
 * Shared compositor state.  Defined in dwl.c unless noted otherwise.
 * ------------------------------------------------------------------------- */

extern pid_t child_pid;
extern int locked;
extern void *exclusive_focus;
extern struct wl_display *dpy;
extern struct wl_event_loop *event_loop;
extern struct wlr_backend *backend;
extern struct wlr_scene *scene;
extern struct wlr_scene_tree *layers[NUM_LAYERS];
extern struct wlr_scene_tree *drag_icon;
extern struct wlr_renderer *drw;
extern struct wlr_allocator *alloc;
extern struct wlr_compositor *compositor;
extern struct wlr_session *session;

extern struct wlr_xdg_shell *xdg_shell;
extern struct wlr_xdg_activation_v1 *activation;
extern struct wlr_xdg_decoration_manager_v1 *xdg_decoration_mgr;
extern struct wl_list clients; /* tiling order */
extern struct wl_list fstack;  /* focus order */
extern struct wlr_idle_notifier_v1 *idle_notifier;
extern struct wlr_idle_inhibit_manager_v1 *idle_inhibit_mgr;
extern struct wlr_layer_shell_v1 *layer_shell;
extern struct wlr_output_manager_v1 *output_mgr;
extern struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_mgr;
extern struct wlr_virtual_pointer_manager_v1 *virtual_pointer_mgr;
extern struct wlr_cursor_shape_manager_v1 *cursor_shape_mgr;
extern struct wlr_output_power_manager_v1 *power_mgr;

extern struct wlr_pointer_constraints_v1 *pointer_constraints;
extern struct wlr_relative_pointer_manager_v1 *relative_pointer_mgr;
extern struct wlr_pointer_constraint_v1 *active_constraint;

extern struct wlr_cursor *cursor;
extern struct wlr_xcursor_manager *cursor_mgr;

extern struct wlr_scene_rect *root_bg;
extern struct wlr_session_lock_manager_v1 *session_lock_mgr;
extern struct wlr_scene_rect *locked_bg;
extern struct wlr_session_lock_v1 *cur_lock;

extern struct wlr_seat *seat;
extern KeyboardGroup *kb_group;
extern unsigned int cursor_mode;
extern Client *grabc;
extern int grabcx, grabcy; /* client-relative */

extern struct wlr_output_layout *output_layout;
extern struct wlr_box sgeom;
extern struct wl_list mons;
extern Monitor *selmon;

#ifdef XWAYLAND
extern struct wlr_xwayland *xwayland;
#endif

/*
 * Runtime configuration values loaded by config.c from a libconfig file.
 * They are mutable so a successful reload can replace them in place; layouts
 * live in a fixed-capacity array so existing monitor and keybinding pointers
 * remain valid across reloads.
 */
extern int sloppyfocus;
extern int bypass_surface_visibility;
extern int smartgaps;
extern int gaps;
extern unsigned int gappx;
extern unsigned int borderpx;
extern float rootcolor[4];
extern float bordercolor[4];
extern float focuscolor[4];
extern float urgentcolor[4];
extern float fullscreen_bg[4];
extern float default_opacity;
extern int log_level;
extern Rule *rules;
extern size_t rules_count;
extern Layout layouts[DWL_MAX_LAYOUTS];
extern size_t layouts_count;
extern MonitorRule *monrules;
extern size_t monrules_count;
extern struct xkb_rule_names xkb_rules;
extern int repeat_rate;
extern int repeat_delay;
extern int tap_to_click;
extern int tap_and_drag;
extern int drag_lock;
extern int natural_scrolling;
extern int disable_while_typing;
extern int left_handed;
extern int middle_button_emulation;
extern enum libinput_config_scroll_method scroll_method;
extern enum libinput_config_click_method click_method;
extern uint32_t send_events_mode;
extern enum libinput_config_accel_profile accel_profile;
extern double accel_speed;
extern enum libinput_config_tap_button_map button_map;
extern Key *keys;
extern size_t keys_count;
extern Button *buttons;
extern size_t buttons_count;
extern uint32_t tagmask;

/* -------------------------------------------------------------------------
 * Function declarations, grouped by module.
 * ------------------------------------------------------------------------- */

/* dwl.c */
void handlesig(int signo);
void run(char *startup_cmd);
void setup(void);
void cleanup(void);
void cleanuplisteners(void);
void quit(const Arg *arg);
void spawn(const Arg *arg);
void chvt(const Arg *arg);
void printstatus(void);
void gpureset(struct wl_listener *listener, void *data);

/* client.c */
void applybounds(Client *c, struct wlr_box *bbox);
void applyrules(Client *c);
void commitnotify(struct wl_listener *listener, void *data);
void commitpopup(struct wl_listener *listener, void *data);
void createdecoration(struct wl_listener *listener, void *data);
void createnotify(struct wl_listener *listener, void *data);
void createpopup(struct wl_listener *listener, void *data);
void destroydecoration(struct wl_listener *listener, void *data);
void destroynotify(struct wl_listener *listener, void *data);
void focusclient(Client *c, int lift);
void focusstack(const Arg *arg);
Client *focustop(Monitor *m);
void fullscreennotify(struct wl_listener *listener, void *data);
void killclient(const Arg *arg);
void mapnotify(struct wl_listener *listener, void *data);
void maximizenotify(struct wl_listener *listener, void *data);
void moveresize(const Arg *arg);
void requestdecorationmode(struct wl_listener *listener, void *data);
void resize(Client *c, struct wlr_box geo, int interact);
void scenebuffersetopacity(struct wlr_scene_buffer *buffer, int sx, int sy, void *user_data);
void setfloating(Client *c, int floating);
void setfullscreen(Client *c, int fullscreen);
void setmon(Client *c, Monitor *m, uint32_t newtags);
void setopacity(const Arg *arg);
void togglefloating(const Arg *arg);
void togglefullscreen(const Arg *arg);
void unmapnotify(struct wl_listener *listener, void *data);
void updatetitle(struct wl_listener *listener, void *data);
void urgent(struct wl_listener *listener, void *data);

/* layout.c */
void arrange(Monitor *m);
void incnmaster(const Arg *arg);
void monocle(Monitor *m);
void setlayout(const Arg *arg);
void setmfact(const Arg *arg);
void tag(const Arg *arg);
void tile(Monitor *m);
void togglegaps(const Arg *arg);
void toggletag(const Arg *arg);
void toggleview(const Arg *arg);
void view(const Arg *arg);
void zoom(const Arg *arg);

/* config.c */
int config_load(const char *path, int debug);
int config_reload(void);
void config_free(void);
void reloadconfig(const Arg *arg);

/* monitor.c */
void cleanupmon(struct wl_listener *listener, void *data);
void closemon(Monitor *m);
void createmon(struct wl_listener *listener, void *data);
Monitor *dirtomon(enum wlr_direction dir);
void focusmon(const Arg *arg);
void outputmgrapply(struct wl_listener *listener, void *data);
void outputmgrapplyortest(struct wlr_output_configuration_v1 *config, int test);
void outputmgrtest(struct wl_listener *listener, void *data);
void powermgrsetmode(struct wl_listener *listener, void *data);
void rendermon(struct wl_listener *listener, void *data);
void requestmonstate(struct wl_listener *listener, void *data);
void tagmon(const Arg *arg);
void updatemons(struct wl_listener *listener, void *data);
Monitor *xytomon(double x, double y);

/* input.c */
void axisnotify(struct wl_listener *listener, void *data);
void buttonpress(struct wl_listener *listener, void *data);
void createkeyboard(struct wlr_keyboard *keyboard);
KeyboardGroup *createkeyboardgroup(void);
void createpointer(struct wlr_pointer *pointer);
void createpointerconstraint(struct wl_listener *listener, void *data);
void cursorconstrain(struct wlr_pointer_constraint_v1 *constraint);
void cursorframe(struct wl_listener *listener, void *data);
void cursorwarptohint(void);
void destroydragicon(struct wl_listener *listener, void *data);
void destroypointerconstraint(struct wl_listener *listener, void *data);
void destroykeyboardgroup(struct wl_listener *listener, void *data);
void inputdevice(struct wl_listener *listener, void *data);
int keybinding(uint32_t mods, xkb_keysym_t sym);
void keypress(struct wl_listener *listener, void *data);
void keypressmod(struct wl_listener *listener, void *data);
int keyrepeat(void *data);
void updatekeyboardgroup(void);
void motionabsolute(struct wl_listener *listener, void *data);
void motionnotify(uint32_t time, struct wlr_input_device *device, double dx, double dy,
		double dx_unaccel, double dy_unaccel);
void motionrelative(struct wl_listener *listener, void *data);
void pointerfocus(Client *c, struct wlr_surface *surface, double sx, double sy,
		uint32_t time);
void requeststartdrag(struct wl_listener *listener, void *data);
void setcursor(struct wl_listener *listener, void *data);
void setcursorshape(struct wl_listener *listener, void *data);
void setpsel(struct wl_listener *listener, void *data);
void setsel(struct wl_listener *listener, void *data);
void startdrag(struct wl_listener *listener, void *data);
void virtualkeyboard(struct wl_listener *listener, void *data);
void virtualpointer(struct wl_listener *listener, void *data);
void xytonode(double x, double y, struct wlr_surface **psurface,
		Client **pc, LayerSurface **pl, double *nx, double *ny);

/* layer.c */
void arrangelayer(Monitor *m, struct wl_list *list, struct wlr_box *usable_area, int exclusive);
void arrangelayers(Monitor *m);
void checkidleinhibitor(struct wlr_surface *exclude);
void commitlayersurfacenotify(struct wl_listener *listener, void *data);
void createidleinhibitor(struct wl_listener *listener, void *data);
void createlayersurface(struct wl_listener *listener, void *data);
void createlocksurface(struct wl_listener *listener, void *data);
void destroyidleinhibitor(struct wl_listener *listener, void *data);
void destroylayersurfacenotify(struct wl_listener *listener, void *data);
void destroylock(SessionLock *lock, int unlock);
void destroylocksurface(struct wl_listener *listener, void *data);
void destroysessionlock(struct wl_listener *listener, void *data);
void locksession(struct wl_listener *listener, void *data);
void unlocksession(struct wl_listener *listener, void *data);
void unmaplayersurfacenotify(struct wl_listener *listener, void *data);

#ifdef XWAYLAND
/* xwayland.c */
void activatex11(struct wl_listener *listener, void *data);
void associatex11(struct wl_listener *listener, void *data);
void configurex11(struct wl_listener *listener, void *data);
void createnotifyx11(struct wl_listener *listener, void *data);
void dissociatex11(struct wl_listener *listener, void *data);
void sethints(struct wl_listener *listener, void *data);
void xwaylandready(struct wl_listener *listener, void *data);
#endif

/* client.h contains small helpers that abstract xdg-shell vs X11 differences. */
#include "client.h"

#endif /* DWL_H */
