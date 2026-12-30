/*
 * layout.c - layouts, tags and the commands that manipulate them.
 *
 * dwl follows dwm's model: every window has a tag bitmask and each monitor has
 * two tag sets (selected/unselected) for quick tag switching.  The layout
 * function (tile(), monocle(), or none for floating) is called by arrange()
 * whenever visibility, geometry or layout settings change.  Layouts never
 * draw anything themselves; they only call resize(), which updates the scene
 * graph and asks the client to configure its surface at the new size.
 */
#include "dwl.h"

/* --------------------------------------------------------------------------
 * Tiling/floating/monocle layouts, tags and layout-related commands.
 * -------------------------------------------------------------------------- */

/*
 * Re-evaluate which clients are visible on monitor m, move floating/tiled
 * clients to the right scene layers, then invoke the active layout function.
 * Called after almost any change to tags, focus, monitor geometry or layout.
 */
void
arrange(Monitor *m)
{
	Client *c;

	if (!m->wlr_output->enabled)
		return;

	wl_list_for_each(c, &clients, link) {
		if (c->mon == m) {
			wlr_scene_node_set_enabled(&c->scene->node, VISIBLEON(c, m));
			client_set_suspended(c, !VISIBLEON(c, m));
		}
	}

	wlr_scene_node_set_enabled(&m->fullscreen_bg->node,
			(c = focustop(m)) && c->isfullscreen);

	strncpy(m->ltsymbol, m->lt[m->sellt]->symbol, LENGTH(m->ltsymbol));

	/* We move all clients (except fullscreen and unmanaged) to LyrTile while
	 * in floating layout to avoid "real" floating clients be always on top */
	wl_list_for_each(c, &clients, link) {
		if (c->mon != m || c->scene->node.parent == layers[LyrFS])
			continue;

		wlr_scene_node_reparent(&c->scene->node,
				(!m->lt[m->sellt]->arrange && c->isfloating)
						? layers[LyrTile]
						: (m->lt[m->sellt]->arrange && c->isfloating)
								? layers[LyrFloat]
								: c->scene->node.parent);
	}

	if (m->lt[m->sellt]->arrange)
		m->lt[m->sellt]->arrange(m);
	motionnotify(0, NULL, 0, 0, 0, 0);
	checkidleinhibitor(NULL);
}

/*
 * Change the number of tiles in the master column (nmaster) of selmon.
 */
void
incnmaster(const Arg *arg)
{
	if (!arg || !selmon)
		return;
	selmon->nmaster = MAX(selmon->nmaster + arg->i, 0);
	arrange(selmon);
}

/*
 * Monocle layout: spread all tiled clients of the monitor over the full
 * usable area and raise the focused one to the top of its layer.
 */
void
monocle(Monitor *m)
{
	Client *c;
	int n = 0;

	wl_list_for_each(c, &clients, link) {
		if (!VISIBLEON(c, m) || c->isfloating || c->isfullscreen)
			continue;
		resize(c, m->w, 0);
		n++;
	}
	if (n)
		snprintf(m->ltsymbol, LENGTH(m->ltsymbol), "[%d]", n);
	if ((c = focustop(m)))
		wlr_scene_node_raise_to_top(&c->scene->node);
}

/*
 * Switch selmon to the selected layout (or toggle between the two stored
 * layouts when no argument/layout pointer is given).
 */
void
setlayout(const Arg *arg)
{
	if (!selmon)
		return;
	if (!arg || !arg->v || arg->v != selmon->lt[selmon->sellt])
		selmon->sellt ^= 1;
	if (arg && arg->v)
		selmon->lt[selmon->sellt] = (Layout *)arg->v;
	strncpy(selmon->ltsymbol, selmon->lt[selmon->sellt]->symbol, LENGTH(selmon->ltsymbol));
	arrange(selmon);
	printstatus();
}

/* arg > 1.0 will set mfact absolutely */
void
setmfact(const Arg *arg)
{
	float f;

	if (!arg || !selmon || !selmon->lt[selmon->sellt]->arrange)
		return;
	f = arg->f < 1.0f ? arg->f + selmon->mfact : arg->f - 1.0f;
	if (f < 0.1 || f > 0.9)
		return;
	selmon->mfact = f;
	arrange(selmon);
}

/*
 * Assign the focused client to the tag mask in arg->ui (replacing its tags).
 */
void
tag(const Arg *arg)
{
	Client *sel = focustop(selmon);
	if (!sel || (arg->ui & TAGMASK) == 0)
		return;

	sel->tags = arg->ui & TAGMASK;
	focusclient(focustop(selmon), 1);
	arrange(selmon);
	printstatus();
}

/*
 * Tile layout: split the monitor into a master column (nmaster clients) and a
 * stack column, with gaps controlled by m->gaps and smartgaps.  Resizing is
 * delegated to resize(), which updates the scene graph and configures clients.
 */
void
tile(Monitor *m)
{
	unsigned int h, r, e = m->gaps, mw, my, ty;
	int i, n = 0;
	Client *c;

	wl_list_for_each(c, &clients, link)
		if (VISIBLEON(c, m) && !c->isfloating && !c->isfullscreen)
			n++;
	if (n == 0)
		return;
	if (smartgaps == n)
		e = 0;

	if (n > m->nmaster)
		mw = m->nmaster ? (int)roundf((m->w.width + gappx*e) * m->mfact) : 0;
	else
		mw = m->w.width;
	i = 0;
	my = ty = gappx*e;
	wl_list_for_each(c, &clients, link) {
		if (!VISIBLEON(c, m) || c->isfloating || c->isfullscreen)
			continue;
		if (i < m->nmaster) {
			r = MIN(n, m->nmaster) - i;
			h = (m->w.height - my - gappx*e - gappx*e * (r - 1)) / r;
			resize(c, (struct wlr_box){.x = m->w.x + gappx*e, .y = m->w.y + my,
				.width = mw - 2*gappx*e, .height = h}, 0);
			my += c->geom.height + gappx*e;
		} else {
			r = n - i;
			h = (m->w.height - ty - gappx*e - gappx*e * (r - 1)) / r;
			resize(c, (struct wlr_box){.x = m->w.x + mw, .y = m->w.y + ty,
				.width = m->w.width - mw - gappx*e, .height = h}, 0);
			ty += c->geom.height + gappx*e;
		}
		i++;
	}
}

/*
 * Toggle gaps on selmon (per-monitor rather than global).
 */
void
togglegaps(const Arg *arg)
{
	selmon->gaps = !selmon->gaps;
	arrange(selmon);
}

/*
 * Add/remove the focused client from the tag(s) specified in arg->ui.
 */
void
toggletag(const Arg *arg)
{
	uint32_t newtags;
	Client *sel = focustop(selmon);
	if (!sel || !(newtags = sel->tags ^ (arg->ui & TAGMASK)))
		return;

	sel->tags = newtags;
	focusclient(focustop(selmon), 1);
	arrange(selmon);
	printstatus();
}

/*
 * Toggle visibility of the tag(s) in arg->ui on selmon's current tag set.
 */
void
toggleview(const Arg *arg)
{
	uint32_t newtagset;
	if (!(newtagset = selmon ? selmon->tagset[selmon->seltags] ^ (arg->ui & TAGMASK) : 0))
		return;

	selmon->tagset[selmon->seltags] = newtagset;
	focusclient(focustop(selmon), 1);
	arrange(selmon);
	printstatus();
}

/*
 * Switch selmon to display the tag mask in arg->ui (or toggle to the other
 * stored view when no argument is given).
 */
void
view(const Arg *arg)
{
	if (!selmon || (arg->ui & TAGMASK) == selmon->tagset[selmon->seltags])
		return;
	selmon->seltags ^= 1; /* toggle sel tagset */
	if (arg->ui & TAGMASK)
		selmon->tagset[selmon->seltags] = arg->ui & TAGMASK;
	focusclient(focustop(selmon), 1);
	arrange(selmon);
	printstatus();
}

/*
 * Move the focused tiled client to the front of the tiling order (the master
 * position in tile layout) so it becomes the first client on the monitor.
 */
void
zoom(const Arg *arg)
{
	Client *c, *sel = focustop(selmon);

	if (!sel || !selmon || !selmon->lt[selmon->sellt]->arrange || sel->isfloating)
		return;

	/* Search for the first tiled window that is not sel, marking sel as
	 * NULL if we pass it along the way */
	wl_list_for_each(c, &clients, link) {
		if (VISIBLEON(c, selmon) && !c->isfloating) {
			if (c != sel)
				break;
			sel = NULL;
		}
	}

	/* Return if no other tiled window was found */
	if (&c->link == &clients)
		return;

	/* If we passed sel, move c to the front; otherwise, move sel to the
	 * front */
	if (!sel)
		sel = c;
	wl_list_remove(&sel->link);
	wl_list_insert(&clients, &sel->link);

	focusclient(sel, 1);
	arrange(selmon);
}
