/*
 * QuickJS JavaScript engine for NetSurf, hand-written DOM bindings.
 *
 * This implements the engine-facing interface in
 * deps/netsurf/content/handlers/javascript/js.h with quickjs-ng instead
 * of Duktape. It is an alternative engine for phase 6: the build selects
 * one or the other with VITASURF_JS_ENGINE, and both are kept so their
 * memory use and page-load time can be compared (see the log lines the
 * input layer writes).
 *
 * The binding surface is the part of the DOM that ordinary pages use:
 * window (timers, location, navigator, console), document (lookups,
 * creation, body, title, cookie), a generic node/element wrapper
 * (properties, attributes, innerHTML, tree edits, form values,
 * addEventListener), and events. It is not the whole DOM that nsgenbind
 * produces for Duktape; unknown properties simply read as undefined.
 *
 * This file is compiled and linked by CMake, not built into libnetsurf.a,
 * so it provides the js_* symbols the NetSurf core leaves undefined when
 * built with the quickjs engine branch (patch 0011).
 *
 * This file is part of VitaSurf, a PS Vita port of NetSurf.
 * Licensed under the GNU General Public License version 2.
 */

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <quickjs.h>
#include <libcss/libcss.h>

#include "utils/errors.h"
#include "utils/utils.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"
#include "utils/corestrings.h"
#include "netsurf/browser_window.h"
#include "netsurf/misc.h"
#include "netsurf/mouse.h"
#include "netsurf/window.h"
#include "content/urldb.h"
#include "content/fetch.h"
#include "content/hlcache.h"
#include "content/handlers/javascript/js.h"
#include "content/handlers/javascript/content.h"
#include "desktop/browser_private.h"
#include "desktop/frames.h"
#include "content/fetchers/curl.h"

#include <dom/dom.h>
#include <dom/bindings/hubbub/parser.h>
#include <nsutils/time.h>

#include "utils/useragent.h"

#include "vita_platform.h"
#include "vita_input.h"
#include "vita_sitetest.h"
#include "canvas.h"
#include "qjs_alloc.h"
#include "subtle.h"
#include "intl.h"
#include "wasm.h"
#include "websocket.h"
#include "player.h"
/* video drawn by the GPU over the page (VitaSurf): the Vita's surface, or
 * in the harness a stand-in (tests/media/fake-gpu-surface.c) built with
 * VITASURF_GPU_VIDEO */
#if defined(__vita__) && !defined(VITASURF_GPU_VIDEO)
#define VITASURF_GPU_VIDEO 1
#endif
#ifdef VITASURF_GPU_VIDEO
#include "vita_surface.h"
#endif
#include "mse.h"
#include "webaudio.h"
#include "worklet.h"
#include "bytestore.h"
#include "media_fetch.h"
#include "codec.h"
#include "url.h"
#include "ifaces.h"
#include "precompile.h"

/* JavaScript's share of the C stack: see js_newheap. */
#define JS_STACK_DEFAULT (1024 * 1024)
#define JS_STACK_MAX     (2 * 1024 * 1024)
#define JS_STACK_MIN     (96 * 1024)

/* guit->misc->schedule lives behind the core's gui table. */
#include "desktop/gui_internal.h"
#include "netsurf/clipboard.h"
#include "netsurf/misc.h"

/* html_content, for the document node and browser window. */
#include "content/handlers/html/private.h"
/* struct html_script, to find a module the page already fetched. */
#include "content/handlers/html/html.h"
#include "netsurf/content.h"
#include "content/handlers/html/box.h"
#include "content/handlers/html/object.h"
#include "content/handlers/html/box_construct.h"
#include "content/handlers/html/box_inspect.h"
#include "content/handlers/html/layout.h"
#include "content/handlers/html/box_manipulate.h"
#include "content/handlers/html/css.h"
#include "content/handlers/html/frame_doc.h"
#include "content/handlers/html/image_source.h"
#include "desktop/browser_private.h"
#include "desktop/scrollbar.h"

/* ------------------------------------------------------------------------ */
/* Heap and thread                                                          */

/* the prelude and its five units */
#define HEAP_TEMPLATES 8	/* checked beside prelude_units */

/* a script compiled in one of a runtime's realms, kept for the others */
struct heap_script {
	char *url;
	uint64_t hash;
	uint32_t len;
	uint32_t stamp;		/* when last taken, for the oldest to go */
	JSValue tmpl;
};
/* a page of chunks, as a Next.js site's is, run again when its
 * elements are made again or by its frames: 16 had all gone by the
 * time the first came round again */
#define HEAP_SCRIPTS 64
/* smaller ones compile in a few ms; as the compile thread's least,
 * which the text is hashed from */
#define HEAP_SCRIPT_MIN (8u * 1024)
/* a script's text is hashed from here, for the compile thread
   (precompile.c, PC_MIN_BYTES) and the shared compiles */
#define PRECOMPILE_MIN_HASH (8u * 1024)
/* the source the kept scripts may hold, which is most of their size:
 * a lazily compiled script's functions are only what making them needs
 * until each is called */
#define HEAP_SCRIPT_BUDGET (6u * 1024 * 1024)

struct jsheap {
	JSRuntime *rt;
	struct qjs_pool *pool;  /**< the runtime's small-block allocator */
	int timeout;          /**< script time budget, seconds */
	bool pending_destroy;
	int live_threads;
	/*
	 * The thread the runtime's interrupt handler was last pointed at.
	 * The runtime outlives any one page, and the handler reads the
	 * thread's deadline on every call, so a thread that is freed
	 * without clearing this leaves the handler reading freed memory
	 * until the next page installs its own.
	 */
	struct jsthread *interrupt_thread;
	/* pages closed since the runtime was last collected (VitaSurf):
	 * heap_collect_cb runs once for all of them */
	unsigned int closed_uncollected;
	/* said once that it waits for the next page (heap_collect_cb) */
	bool collect_left_said;
	/* when the first of them closed, and how many collections the
	 * runtime had run then (VitaSurf) */
	uint64_t closed_at;
	uint32_t closed_gc_runs;
	/* the runtime's memory limit, in KB */
	unsigned int limit_kb;
	/*
	 * The prelude's function tree, and each unit's once one has run,
	 * as templates for this runtime's realms (VitaSurf): see
	 * heap_function.
	 */
	JSValue tmpl[HEAP_TEMPLATES];
	bool has_tmpl[HEAP_TEMPLATES];
	/* the large scripts its realms have compiled, as templates for
	 * the next realm to run the same one (VitaSurf): see
	 * heap_script_take */
	struct heap_script scripts[HEAP_SCRIPTS];
	unsigned n_scripts;
	size_t script_bytes;	/* their source */
	uint32_t script_stamp;
	/*
	 * The top page whose realms, and its frames', this runtime holds
	 * (VitaSurf): a later top page is given a runtime of its own
	 * (heap_for_page) and this one is retired, to be freed whole once
	 * its last thread goes. One runtime had served the window for the
	 * session, and the collection after a page closed walked the next
	 * page's objects with what the closed one left: 1 to 3 s each,
	 * some 27 s over build 819's 27 sites, while the next page loaded.
	 */
	void *top_doc;
	struct jsheap *all_next;	/* all_heaps */
	bool retired;
	uint64_t free_from;	/* when its last thread went */
	struct jsheap *retired_next;
	/* being freed a slice at a time (heap_free_slice_cb) */
	uint64_t free_began, free_due;
	unsigned int free_kb, free_ms, free_slices;
};

struct js_listener;
struct js_xhr;

/*
 * A module script that named an import nothing had yet. The import
 * starts a fetch; the script waits here and is compiled again once it
 * arrives, which is what a browser does with a module graph. Without
 * this the first miss was fatal and the page never started: a bundler
 * that splits its code imports a chunk the document never declared.
 */
struct js_deferred {
	struct js_deferred *next;
	char *src;
	size_t len;
	char *name;
	int tries;
	unsigned progress;  /**< the progress count when it last failed */
};

/*
 * One JS object per DOM node, so that a node fetched twice compares equal
 * and expando properties (el.style, el.dataset, handlers) survive. The
 * cache holds a reference; wrappers are released when the thread dies.
 */
/*
 * One chain per 128 nodes was one chain per hundred (VitaSurf). Every
 * crossing that hands JavaScript a node looks it up here, and a page of
 * six thousand elements and seven thousand text nodes left about a
 * hundred entries in each chain: a synthetic document of 13000 nodes
 * walked 31,569,372 chain steps over 523,562 look-ups, sixty a look-up,
 * and that was 294 ms on a host that is a dozen times quicker than the
 * device. 4096 chains is 16 KB a thread and takes the same document to
 * about three.
 */
#define WRAPPER_BUCKETS 4096
/* named access: forms whose names are kept, names a control keeps past a
 * change of its own, and names the window was asked for in vain */
#define FORM_SETS 16
#define FORM_PAST 8
#define WIN_MISSES 64
/*
 * The prototypes a node is given by what it is (VitaSurf): an element
 * by its namespace and name, any other node by its type. The prelude
 * makes them and hands them over (__vitaNodeProtos); until it does,
 * every node has the class's.
 */
enum {
	NP_ELEMENT,	/* an element in no namespace this knows */
	NP_HTML,	/* an HTML element without an interface of its own */
	NP_UNKNOWN,	/* an HTML element of a name HTML does not have */
	NP_SVG,		/* an SVG element without an interface of its own */
	NP_TEXT, NP_CDATA, NP_COMMENT, NP_PI,
	NP_FRAGMENT, NP_SHADOW, NP_DOCTYPE,
	NP_DOCUMENT,	/* a document other than the window's */
	NP_BYNAME,	/* "DIV", "svg:svg": the ones with their own */
	NP_COUNT
};
struct js_wrapper {
	struct dom_node *node;
	JSValue obj;
	JSValue dataset;	/**< its el.dataset once asked for, or undefined */
	struct js_wrapper *next;
};

/*
 * The binding running now, for the profile (VitaSurf): every binding
 * notes its own name on entry, one store, and the interrupt check clears
 * it whenever script runs. Time the profile finds spent outside the
 * interpreter is put down to the binding named here, or to a QuickJS
 * built-in or a compile when none is.
 */
#define c_where vita_c_where
/*
 * And how long each binding took, from its entry to its return
 * (VitaSurf): the profile names the binding that ran before a stretch
 * outside the interpreter, but not whether the time was in it or in
 * what followed, and a reddit.com log has a fifth of its script put
 * down to promise jobs that "ended in" one binding or another with
 * nothing to say which. The time includes any script the binding ran.
 */
static const char *c_where_enter(const char *name);
static void c_where_leave(const char *const *mark);
#define C_WHERE const char *c_where_mark_ \
	__attribute__((unused, cleanup(c_where_leave))) = \
	c_where_enter(__func__)

/* selector strings remembered by address; a power of two */
#define SEL_RECENT 256

/*
 * Which of a shadow host's own children go into which of its slots
 * (VitaSurf). The prelude works it out; box construction reads it
 * through vitasurf_composed, so a child is drawn where its slot is
 * rather than after everything the component rendered.
 */
struct slot_entry {
	struct dom_node *node;	/**< a host's own child */
	struct dom_node *host;	/**< its parent when this was recorded */
	struct dom_node *slot;	/**< where it is drawn, NULL for nowhere */
	int next;		/**< the next entry in the same slot, or -1 */
};
struct slot_head {
	struct dom_node *slot;
	int first;		/**< its first entry */
};
struct slot_map {
	struct slot_entry *e;
	unsigned n;
	struct slot_head *h;
	unsigned nh;
	int *etab;		/**< node to entry, open addressing, -1 free */
	int *htab;		/**< slot to head */
	unsigned mask;		/**< both tables have mask + 1 buckets */
};

/* events being dispatched at once, nested, whose objects are kept */
#define NATIVE_EVENTS 4

struct jsthread {
	/** the busy sampling's phase when script was entered (VitaSurf) */
	const char *phase_was;
	/** the log has said this Home Assistant page gets a current
	 * browser's user agent (VitaSurf) */
	bool told_modern_ua;
	jsheap *heap;
	JSContext *ctx;
	struct browser_window *win;
	html_content *htmlc;
	unsigned frames_logged;   /**< frame pages this page made, logged */
	unsigned throws_logged;   /**< engine errors logged, caught or not */
	unsigned warns_explained; /**< warnings logged with where they came from */
	/*
	 * Dedicated workers (VitaSurf). A worker is a realm of its own on
	 * the page's runtime, run by the same scheduler: it shares the
	 * page's window and content for fetching and base URLs, and has no
	 * document. The page owns its workers and takes them down with it.
	 */
	bool is_worker;
	bool worker_closing;      /**< its close is scheduled */
	/*
	 * The natives the prelude calls and the functions it leaves for C
	 * (VitaSurf): every __vita* the bindings made, taken off the global
	 * before the prelude runs and handed to it as N, so a page sees
	 * none of them on window -- which no browser has, and which said
	 * at once to a page looking that this is not one.
	 */
	JSValue natives;
	/** what window.location and document.location give (VitaSurf);
	 * kept here rather than under a property a page could see */
	JSValue location_obj;
	/** location.href as last read, and the page address it was made
	 * from, held (VitaSurf): document.baseURI reads it at every href
	 * and src a page reads, and each read made the string again */
	JSValue href_val;
	nsurl *href_url;
	/* the fragment href_val was made with, held (VitaSurf) */
	lwc_string *href_frag;
	/** what each kind of node inherits from, or JS_UNDEFINED */
	JSValue node_protos[NP_COUNT];
	struct jsthread *owner;   /**< the page's thread, for a worker */
	struct jsthread *workers; /**< a page's workers */
	struct jsthread *worker_next;
	/* The window's load, held until the page's frames have loaded */
	bool load_deferred;
	/* elements whose boxes scrolled, waiting for their scroll event
	 * (js_box_scrolled), each held by a reference */
	struct dom_node *scroll_pending[32];
	int n_scroll_pending;
	bool scroll_scheduled;
	bool resize_scheduled;	/* the window's resize is on its way */
	/* CSS transitions and animations a restyle started, waiting for the
	 * prelude to time their events (js_css_transition), each element
	 * held by a reference (VitaSurf) */
	struct css_motion {
		struct dom_node *node;
		char name[48];
		int duration, delay;
		int iterations;		/**< -1 an animation without end, 0 a
					 * transition */
	} motion_pending[32];
	int n_motion_pending;
	bool motion_scheduled;
	bool motion_seen;	/**< a transition has run: a cancel may matter */
	/* the page's requests ended since a playing video last said how
	 * it plays (VitaSurf): build 1015's YouTube video ran out of what
	 * it had while its player asked every few seconds, answered fast,
	 * and nothing said whether those answers held any bytes */
	unsigned net_done, net_small, net_failed;
	uint64_t net_rx, net_tx;
	bool load_releasing;      /**< firing the held load: do not hold it */
	uint64_t load_deferred_ms;
	struct dom_document *load_doc;
	bool frame_cap_said;      /**< the frame cap has been logged */
	uint64_t deadline_ms;     /**< when the running script must stop */
	/*
	 * How the running script's overrun has been reported. QuickJS
	 * raises an ordinary exception when the interrupt handler says
	 * stop, and a page wrapped in try/catch swallows it and carries
	 * on, so the handler fires again a moment later and keeps firing.
	 * YouTube did that for eighteen minutes and wrote eighteen
	 * thousand identical lines, each one flushed to the memory card.
	 */
	unsigned script_depth;    /**< nested entries from C into script */
	bool draining;            /**< end_script is running promise jobs */
	bool atomics_poll;        /**< atomics_poll_cb is scheduled */
	/** this entry came from another realm's running script: a frame's
	 * listener the page dispatched to (see begin_script) */
	bool entered_inside;
	struct jsthread *entered_over; /**< that realm, while it lives */
	struct jsthread *all_next; /**< every live thread, for window events */
	bool aborting;            /**< the budget is unwinding a script */
	unsigned scripts_killed;  /**< scripts the budget stopped, this page */
	unsigned overrun_count;   /**< interrupts past the deadline */
	uint64_t overrun_said_ms; /**< when that was last logged */
	const char *current_script; /**< URL of the script js_exec is running */
	struct js_listener *listeners; /**< event listeners, freed on close */
	/* the object each event NetSurf is dispatching reaches its
	 * listeners as, one per event as in a browser (VitaSurf) */
	struct dom_event *native_evt[NATIVE_EVENTS];
	JSValue native_obj[NATIVE_EVENTS];
	unsigned native_next;
	/*
	 * The window's listeners again, on a list of their own (VitaSurf).
	 * libdom calls window_hook twice for every event it dispatches,
	 * the mutation events every setAttribute and insertBefore make
	 * among them, and walking all the page's listeners there for the
	 * few on the window made each DOM edit cost more the more
	 * listeners the page had: Home Assistant's dashboard spent most
	 * of its setAttribute time in that walk.
	 */
	struct js_listener *win_listeners;
	unsigned win_mutation;	/**< of them, those for a DOM mutation event */
	/*
	 * The listeners of one node, found without walking all of them
	 * (VitaSurf). Adding a listener has to know whether the same one
	 * is already there, and a page of any size registers thousands:
	 * Audiobookshelf's library view hung the browser scanning the
	 * whole list once per registration.
	 */
	struct js_listener **node_hash;
	size_t node_hash_size;	/**< a power of two, or zero for none */
	size_t listener_count;
	size_t dead_listeners;	/**< marked inert, waiting for a sweep */
	/**
	 * document.readyState. It was the fixed string "interactive", and
	 * the usual guard is
	 *   if (document.readyState === 'loading') wait for DOMContentLoaded
	 *   else run now
	 * so a page's setup ran against a document still being parsed.
	 */
	const char *ready_state;
	/**
	 * Whether a MutationObserver is watching. Reporting every mutation
	 * to JavaScript costs a call per change, so nothing is reported
	 * until a page asks for it, and a page that never uses one pays
	 * nothing at all.
	 */
	bool watch_mutations;
	/*
	 * What each MutationObserver watches, mirrored from the prelude
	 * (VitaSurf): the node, what kinds of change, whether below it
	 * too, and the attribute names it filters on. With it the C side
	 * can tell whether any observer wants a change before calling
	 * into JavaScript at all; see mo_wanted.
	 */
	struct mo_watch *mo;
	unsigned mo_n, mo_alloc;
	/* the watches by node: open addressing, each slot the head of a
	 * chain through mo[].next (see mo_slot_find) */
	struct mo_slot *mo_slots;
	unsigned mo_slot_n, mo_slot_used;
	struct js_timer *timers;       /**< live timers, cancelled on close */
	struct js_wrapper *wrappers[WRAPPER_BUCKETS];
	/* named access (VitaSurf): see named_gained */
	struct name_set {
		void *key;        /**< the form or document, by address */
		uint32_t gain;    /**< the counter when it was gathered */
		JSAtom *tab;      /**< open addressing, cap a power of two */
		unsigned cap, n;
		JSAtom past[FORM_PAST];   /**< names asked for, kept past a change */
		unsigned n_past;
	} doc_names, form_names[FORM_SETS];
	unsigned form_names_at;
	struct win_miss {
		JSAtom atom;
		uint32_t id_gain, doc_gain;
	} win_miss[WIN_MISSES];           /**< what the window had no name of */
	JSValue doc_val;          /**< the document object, held */
	bool doc_exotic;          /**< it answers to names */
	void *winprops_obj;       /**< by address */
	struct js_xhr *xhrs;           /**< requests in flight */
	/*
	 * Frozen while the page replacing it loads (VitaSurf): see
	 * browser_window_scripts_frozen. Socket messages are held in
	 * order, and what waited is counted for the log.
	 */
	struct ws_held *ws_held, **ws_held_tail;
	size_t ws_held_bytes;
	bool ws_held_sched;
	bool ws_held_dropped;
	uint64_t frozen_ms;            /**< when it was first found frozen */
	unsigned frozen_timers, frozen_msgs, frozen_xhrs;
	int next_xhr_id;
	bool closed;
	bool activated;		/* the user has activated it, ever */
	/* a top page reached from one of its origin the user had activated
	 * (VitaSurf): Chrome's "sticky activation before navigation" */
	bool activated_before;
	bool dom_dirty;           /**< scripts changed the DOM since the last layout */
	/** the outermost entry into script came from the scheduler, where no
	 * NetSurf code holds box pointers, so a geometry read may lay the
	 * page out there and then (VitaSurf) */
	bool entry_safe;
	bool flushing;            /**< a forced layout is running */
	unsigned flush_ms;        /**< forced layout time in this entry */
	unsigned flushes;         /**< forced layouts on this page */
	unsigned early_layouts;   /**< of them, before the first (VitaSurf) */
	unsigned parse_layouts;   /**< laid out during the parse (VitaSurf) */
	unsigned parse_layout_ms; /**< and their time (VitaSurf) */
	uint32_t parse_layout_gen; /**< the document's generation at the last */
	unsigned parse_layout_css; /**< and the sheets' (css_generation) */
	/* how many changes script has made to the page, how many the last
	 * layout of what was parsed so far had seen, and what the layouts
	 * made only for later ones took (VitaSurf) */
	uint32_t page_changes;
	uint32_t parse_layout_changes;
	unsigned int parse_layout_change_ms;
	unsigned int parse_layout_took;
	unsigned parse_layout_refused; /**< reads that found the limits spent */
	unsigned flush_total_ms;  /**< and what they cost */
	unsigned flush_waited;    /**< ones that found the page still loading */
	unsigned flush_refused;   /**< geometry reads answered stale */
	/*
	 * What the changes since the last layout were (VitaSurf): if only
	 * attributes, the elements are restyled in place rather than the
	 * box tree being built again (html_restyle_attrs). tree_dirty is
	 * set by anything else, and by a journal that has filled.
	 */
	bool tree_dirty;
	char tree_why[96];        /**< the first such change, for the log */
	struct html_attr_change *attr_changes;
	unsigned attr_n, attr_alloc;
	bool attr_slots;          /**< children changed where slots take them */
	unsigned attr_restyles;   /**< batches applied in place, for the log */
	bool relayout_pending;    /**< relayout_callback is scheduled */
	nsurl *nav_pending;       /**< where nav_callback will go, or NULL */
	/** that navigation was asked for from the user's input, not from a
	 * timer, a fetch or a script element (Fetch Metadata's -User) */
	bool nav_user;
	/** that navigation's POST body, which a form submitted from script
	 * built, or NULL for a GET; with its length and Content-Type */
	char *nav_body;
	size_t nav_body_len;
	char *nav_type;
	bool relayout_off;        /**< document too large to rebuild */
	unsigned relayout_waits;  /**< retries spent waiting on fetches */
	unsigned dom_elements;    /**< elements in the document, 0 if not counted */
	unsigned relayout_ms;     /**< how long the last rebuild took */
	uint32_t relayout_due;    /**< now_ms() the pending rebuild runs at, low 32 bits */
	struct slot_map slots;    /**< the composed tree's slots (VitaSurf) */
	void *doc_obj;            /**< the document object, compared by address */
	unsigned js_scripts;      /**< scripts executed for this page */
	unsigned js_bytes;        /**< their total size */
	unsigned js_compile_ms;   /**< time spent compiling them */
	unsigned js_run_ms;       /**< time spent running them */
	unsigned js_modules;      /**< of those, compiled as ES modules */
	unsigned js_imports_missed; /**< imports that resolved to nothing */
	/** scripts taken from a compile another realm of the runtime made
	 * (heap_script_take), and their size (VitaSurf) */
	unsigned js_shared, js_shared_bytes;
	/** the runtime's functions compiled on their first call, and the
	 * ms that took, when this page began (QJS_LAZY) */
	uint32_t lazy_count0, lazy_ms0;
	unsigned js_import_fetches; /**< chunks the loader went and fetched */
	unsigned retry_delay_ms;  /**< how long before the next retry round */
	struct js_deferred *deferred; /**< module scripts waiting on imports */
	struct mod_deps *mod_deps[64]; /**< each module's imports, by URL */
	struct sel_compiled *sel_cache[128]; /**< selectors answered in C */
	/** queries of a root that found nothing, kept while the document is
	 * as it was (VitaSurf): see sel_native */
	struct sel_miss {
		struct dom_node *root;
		const struct sel_compiled *s;
		uint32_t gen;
	} sel_miss[16];
	/** the last answers of queries, kept while the tree has its shape
	 * and no attribute they read has changed (VitaSurf): see sel_native */
	struct sel_kept {
		struct dom_node *root;	/**< a reference */
		const struct sel_compiled *s;
		int magic;
		uint32_t gen, tree_gen;
		struct dom_node **nodes;	/**< references, in tree order */
		uint32_t n;
	} sel_kept[16];
	unsigned int sel_cache_n;
	/*
	 * The selectors last asked for, by the script's string itself
	 * (VitaSurf). A lazy loader asks the same few hundred strings
	 * over and over, and each call copied the string out of the
	 * engine and hashed it before it could look it up. Each entry
	 * holds a reference to its string, so its address cannot be
	 * reused for another while it is here.
	 */
	struct sel_recent {
		const void *key;
		JSValue str;
		struct sel_compiled *s;
	} sel_recent[SEL_RECENT];
	/*
	 * The tag names under one element, for a bare tag query to be
	 * refused at once when no element of that name is there
	 * (VitaSurf). GitHub's lazy loader asks each element it scans
	 * for each of the tags it may load, and nearly all are not on
	 * the page, so each walked the whole subtree to find nothing.
	 * Built on the second such query of the same element while the
	 * tree keeps its shape, so a query asked once still stops at
	 * the first match; the names are ASCII-lowercased hashes, and
	 * a hash that is there only means the walk goes ahead.
	 */
	struct dom_node *tags_root;
	uint32_t tags_gen;
	uint32_t tags_asks;
	uint32_t *tags_set;       /**< open addressing, 0 is empty */
	uint32_t tags_cap, tags_n;
	bool tags_built;
	struct id_entry **id_idx;  /**< getElementById answers, by id */
	uint32_t id_idx_nb, id_idx_n; /**< buckets (a power of two), entries */
	uint32_t id_idx_gen;      /**< vita_id_gen the index is exact for */
	uint32_t id_idx_gain;     /**< vita_id_gain when it was built */
	/*
	 * Styles selected for elements without a box, kept while nothing
	 * that selection reads has changed (VitaSurf); see
	 * select_without_box.
	 */
	struct style_memo *style_memo;
	uint16_t *style_memo_slots; /**< open addressing, 0 is empty */
	uint32_t style_memo_n;
	uint32_t style_memo_dom_gen, style_memo_css_gen, style_memo_entry_gen;
	uint32_t style_memo_sheets, style_memo_done;
	const void *style_memo_ctx, *style_memo_layout;
	uint32_t style_memo_hits, style_memo_selected, style_memo_ms;
	bool id_idx_built;
	bool deferred_scheduled;
	JSValue import_map;       /**< parsed <script type="importmap">, or
				   *   JS_UNINITIALIZED before it is looked
				   *   up and JS_UNDEFINED if there is none */
	int event_depth;          /**< DOM event dispatches in progress */
	unsigned slow_style_notes; /**< slow computed style reads logged */
	unsigned shadow_notes;    /**< shadow root lines logged for this
				       page, which stop at SHADOW_NOTES */
	unsigned message_notes;   /**< and postMessage lines */
	int window_phase;         /**< eventPhase for window listeners run
				   *   at target, 0 when libdom says */
	bool stop_now_seen;       /**< stopImmediatePropagation was called */
	int js_dispatch_depth;    /**< of which were started by dispatchEvent */
	struct js_dispatch *dispatches; /**< events dispatchEvent is delivering */
};

/* A JS-created event being dispatched through libdom (dispatchEvent). */
struct js_dispatch {
	struct js_dispatch *next;
	struct dom_event *evt;
	JSValue obj;
};

/* A DOM event listener that calls a JS function. */
struct js_listener {
	struct js_listener *next;
	struct js_listener *node_next;	/**< next listener on the same node */
	struct js_listener *win_next;	/**< next of the window's listeners */
	struct jsthread *thread;
	struct dom_node *node;
	struct dom_event_listener *dom_listener;
	JSValue func;
	dom_string *type;	/**< kept, to match a remove against */
	bool capture;
	bool once;
	bool passive;		/**< preventDefault from it is ignored */
	bool dead;		/**< removed while its own call was running */
	bool on_window;		/**< the window's: in no libdom list */
};

/* A scheduled setTimeout/setInterval callback. */
struct js_timer {
	struct js_timer *next;
	struct jsthread *thread;
	JSValue func;         /**< a function, or a string of code */
	JSValue args;         /**< array of extra arguments, or undefined */
	bool repeat;          /**< setInterval: set again after each run */
	int asked_ms;         /**< the delay asked for, before any clamp */
	int handle;
	int level;            /**< the HTML standard's timer nesting level */
	bool task;            /**< a task of the prelude's: no clamp, no level */
	bool running;         /**< its callback is on the stack */
	bool dead;
};

static JSClassID node_class_id;
static int next_timer_handle = 1;

#define RELAYOUT_DELAY_MS 40    /**< coalesce a burst of handlers into one */
#define RELAYOUT_RETRY_MS 500   /**< page busy (dragging, typing): try later */
#define RELAYOUT_MAX_DELAY_MS 8000 /**< longest wait a slow page earns */
/*
 * A rebuild costs a full box construction and style selection for the
 * whole document, and it runs in one go. On a Wikipedia article, which
 * is about five and a half thousand elements, that is tens of seconds on
 * the Vita and the browser is frozen for all of it, which is a far worse
 * page than the one the rebuild would have improved. Documents above
 * this size therefore keep the layout they were parsed with.
 */
#define RELAYOUT_MAX_ELEMENTS 6000
/* elements a cost estimate must have been measured over (VitaSurf) */
#define RELAYOUT_MIN_SAMPLE 200

/*
 * And what it is expected to cost (VitaSurf).
 *
 * The element count is a proxy for the work, and it does not hold. A
 * GitHub profile came in at 6270 elements -- under the limit above --
 * and rebuilt in 55621 ms, because the cost of an element is not the
 * element, it is the element against every rule that might style it.
 * That page loads 398 stylesheets whose universal chain alone offers
 * 2738 candidates to each element, and one element costs 11.7 ms
 * against a Wikipedia element's 1.1 ms.
 *
 * So estimate instead. Laying the page out the first time measured
 * exactly this, per element, on this page with this CSS; multiply it
 * by what the document now holds. Over this budget the page keeps the
 * layout it was parsed with, as it does over the element limit.
 */
#define RELAYOUT_MAX_MS 8000

/* ------------------------------------------------------------------------ */
/* Small helpers                                                            */

/** One of the prelude's private functions (see jsthread.natives), or
 * undefined. A new reference. */
static JSValue natives_get(JSContext *ctx, const char *name)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	if (thread == NULL || !JS_IsObject(thread->natives)) {
		return JS_UNDEFINED;
	}
	return JS_GetPropertyStr(ctx, thread->natives, name);
}

/*
 * __vitaNativesOf(win) -> another window's or a worker's private object,
 * for the prelude's work across realms: navigating a frame, its blob
 * URLs, a worker's start. undefined for anything that is not a global
 * of this runtime. (VitaSurf)
 */
static JSValue win_vita_natives_of(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv);

static uint64_t now_ms(void)
{
	uint64_t ms = 0;
	nsu_getmonotonic_ms(&ms);
	return ms;
}

/* time in each binding, for the page report (VitaSurf); see C_WHERE */
#define BIND_DEPTH_MAX 32
#define BIND_SLOTS 128
static struct {
	const char *name;
	uint64_t us;
	/* of us, what laying the page out for a geometry read took */
	uint64_t layout_us;
	unsigned int calls;
} bind_time[BIND_SLOTS];
static uint64_t bind_start[BIND_DEPTH_MAX];
/* the time geometry reads have spent laying the page out, and where it
 * stood as each binding on the stack began, so that a read which built
 * the page's boxes is not taken for script (VitaSurf) */
static uint64_t bind_layout_us;
static uint64_t bind_layout_start[BIND_DEPTH_MAX];
static unsigned int bind_depth;

static uint64_t bind_now_us(void)
{
#ifdef __vita__
	return vita_now_us();
#else
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

static const char *c_where_enter(const char *name)
{
	c_where = name;
	if (bind_depth < BIND_DEPTH_MAX) {
		bind_start[bind_depth] = bind_now_us();
		bind_layout_start[bind_depth] = bind_layout_us;
	}
	bind_depth++;
	return name;
}

/*
 * The last outermost binding that ran 100 ms or more, and whether most of
 * it was laying the page out, for the end of a script (prof_tail): a
 * binding gone by the time the script ends left the silence it made put
 * down to "a built-in or a compile", 17.6 s over build 913's site test, of
 * which Wikipedia's geometry reads laying its page out were 2.8 s
 * (VitaSurf).
 */
static const char *bind_long_name;
static bool bind_long_layout;

static void c_where_leave(const char *const *mark)
{
	const char *name = *mark;
	uint64_t took;
	unsigned int h, k;

	if (bind_depth == 0) {
		return;
	}
	bind_depth--;
	if (bind_depth >= BIND_DEPTH_MAX) {
		return;
	}
	took = bind_now_us() - bind_start[bind_depth];
	if (bind_depth == 0 && took >= 100000) {
		bind_long_name = name;
		bind_long_layout = (bind_layout_us -
				    bind_layout_start[0]) * 2 > took;
	}
	/* by the name's address, which is a constant string */
	h = (unsigned int)(((uintptr_t)name >> 3) * 2654435761u) % BIND_SLOTS;
	for (k = 0; k < BIND_SLOTS; k++) {
		unsigned int i = (h + k) % BIND_SLOTS;

		if (bind_time[i].name == name || bind_time[i].name == NULL) {
			bind_time[i].name = name;
			bind_time[i].us += took;
			bind_time[i].layout_us += bind_layout_us -
				bind_layout_start[bind_depth];
			bind_time[i].calls++;
			return;
		}
	}
}

/** The bindings that took longest since the last report, and clear. */
static void bind_time_report(void)
{
	char line[700];
	size_t at = 0;
	unsigned int n, i;

	line[0] = '\0';
	for (n = 0; n < 12; n++) {
		int best = -1;
		int w;

		for (i = 0; i < BIND_SLOTS; i++) {
			if (bind_time[i].name != NULL &&
			    (best < 0 || bind_time[i].us > bind_time[best].us)) {
				best = (int)i;
			}
		}
		if (best < 0 || bind_time[best].us < 50000) {
			break;
		}
		if (bind_time[best].layout_us >= 1000) {
			w = snprintf(line + at, sizeof(line) - at,
				     "%s%s %u ms in %u (%u of them laying "
				     "the page out)",
				     at == 0 ? "" : ", ", bind_time[best].name,
				     (unsigned int)(bind_time[best].us / 1000),
				     bind_time[best].calls,
				     (unsigned int)(bind_time[best].layout_us /
						    1000));
		} else {
			w = snprintf(line + at, sizeof(line) - at,
				     "%s%s %u ms in %u",
				     at == 0 ? "" : ", ", bind_time[best].name,
				     (unsigned int)(bind_time[best].us / 1000),
				     bind_time[best].calls);
		}
		bind_time[best].us = 0;
		if (w < 0 || (size_t)w >= sizeof(line) - at) {
			break;
		}
		at += (size_t)w;
	}
	if (line[0] != '\0') {
		vita_log("profile: time in bindings, with any script they ran: "
			 "%s", line);
	}
	memset(bind_time, 0, sizeof(bind_time));
}

/** Interrupt handler: stop a script that has run past its deadline. */
/**
 * The live JavaScript stack, as the text Error.stack would hold, or
 * NULL. A malloc'd copy for the caller to free.
 *
 * Read from the engine's frames, running no script (VitaSurf). It made
 * an Error and called the page's Error.captureStackTrace, which ran the
 * page's Error.prepareStackTrace, converted its Error.stackTraceLimit
 * and read stack through any getter it had put there -- every profile
 * sample, so a page could count our samples. A browser's profiler, off
 * or on, leaves no trace a page can see.
 */
static char *capture_stack(JSContext *c)
{
	char buf[4096];

	if (JS_GetBacktraceText(c, buf, (int)sizeof(buf), 16) <= 0) {
		return NULL;
	}
	return strdup(buf);
}

/*
 * A sampling profile of the page's JavaScript (VitaSurf). The counters
 * say how often the page called into us and what that cost, but a
 * GitHub promise job of 11.6 s had 9 s that none of them covered: plain
 * script, somewhere. Every PROF_INTERVAL_MS while script runs, the
 * interrupt check notes the two innermost frames, and the page report
 * names the places most often found running. Only script is sampled;
 * time inside our bindings is not interruptible and is counted there.
 */
#define PROF_INTERVAL_MS 100
#define PROF_SLOTS 128

static struct {
	char where[300];
	/* the page's own code there, as QuickJS kept its source: a
	   position in minified script says nothing by itself */
	char code[100];
	unsigned int hits;
	/* what it took over from the place it displaced: hits less this
	   are certainly its own */
	unsigned int err;
} prof[PROF_SLOTS];
static unsigned int prof_n, prof_samples, prof_other;

/*
 * The same samples by script (VitaSurf): the innermost frame of the
 * page's own code, its file. A page whose time is spread thin over a
 * large bundle has no one place that stands out, and still has the
 * script it is in.
 */
#define PROF_SCRIPTS 16
static struct {
	char file[100];
	unsigned int hits, err;
} prof_script[PROF_SCRIPTS];
static unsigned int prof_script_n;
static uint64_t prof_last_ms;
static uint64_t prof_last_call_ms;	/* the interrupt check's last visit */
static bool prof_busy;

/* One frame of a stack text: "name (file:line:col)", the file's path cut
 * to its last part. */
static size_t prof_frame(const char *line, char *out, size_t outsz)
{
	const char *end = strchr(line, '\n'), *open, *slash;
	size_t n, used = 0;

	if (end == NULL) end = line + strlen(line);
	while (line < end && (*line == ' ' || *line == '\t')) line++;
	if (end - line >= 3 && memcmp(line, "at ", 3) == 0) line += 3;
	open = memchr(line, '(', (size_t)(end - line));
	if (open != NULL) {
		/* the name, then the location's last path component */
		n = (size_t)(open - line) + 1;
		if (n >= outsz) n = outsz - 1;
		memcpy(out, line, n);
		used = n;
		slash = open + 1;
		{
			const char *p;

			for (p = open + 1; p < end; p++) {
				if (*p == '/') slash = p + 1;
			}
		}
		n = (size_t)(end - slash);
		if (used + n >= outsz) n = outsz - 1 - used;
		memcpy(out + used, slash, n);
		used += n;
	} else {
		n = (size_t)(end - line);
		if (n >= outsz) n = outsz - 1;
		memcpy(out, line, n);
		used = n;
	}
	out[used] = '\0';
	return used;
}

/* Whether s[0..n) contains needle (newlib has no memmem). */
static bool prof_has(const char *s, size_t n, const char *needle)
{
	size_t k = strlen(needle), i;

	for (i = 0; i + k <= n; i++) {
		if (memcmp(s + i, needle, k) == 0) return true;
	}
	return false;
}

/*
 * weight is how many PROF_INTERVAL_MS slices have passed since the last
 * sample. The interrupt check comes round every few microseconds while
 * the interpreter runs, and not at all inside a binding or while code
 * made by new Function() compiles: a long silence before this visit was
 * time in C, and the frame on top now is the script that called there.
 * Those are marked [after time in C] and weighted by the time they took:
 * the frame named is the script that was running when the check came
 * round again, just after the call into C.
 */
static int prof_find(const char *key)
{
	unsigned int i;

	for (i = 0; i < prof_n; i++) {
		if (strcmp(prof[i].where, key) == 0) {
			return (int)i;
		}
	}
	return -1;
}

/*
 * A place not kept yet takes the slot of the least seen once the table
 * is full, and that one's count with it (the Space-Saving count):
 * the first 128 places were kept for good, so a page whose busiest code
 * ran after another script had filled the table -- reddit.com's own
 * bundle, after reCAPTCHA -- had its time counted nowhere.
 */
static void prof_add(const char *key, unsigned int weight, const char *code)
{
	int i = prof_find(key);
	unsigned int least, j;

	if (i >= 0) {
		prof[i].hits += weight;
		return;
	}
	if (prof_n < PROF_SLOTS) {
		least = prof_n++;
		prof[least].hits = prof[least].err = 0;
	} else {
		least = 0;
		for (j = 1; j < PROF_SLOTS; j++) {
			if (prof[j].hits < prof[least].hits) least = j;
		}
		prof[least].err = prof[least].hits;
		prof_other++;
	}
	snprintf(prof[least].where, sizeof(prof[0].where), "%s", key);
	snprintf(prof[least].code, sizeof(prof[0].code), "%s",
		 code != NULL ? code : "");
	prof[least].hits += weight;
}

/* The same count by script file. */
static void prof_add_script(const char *file, size_t len, unsigned int weight)
{
	unsigned int i, least = 0;

	if (len >= sizeof(prof_script[0].file))
		len = sizeof(prof_script[0].file) - 1;
	for (i = 0; i < prof_script_n; i++) {
		if (strncmp(prof_script[i].file, file, len) == 0 &&
		    prof_script[i].file[len] == '\0') {
			prof_script[i].hits += weight;
			return;
		}
		if (prof_script[i].hits < prof_script[least].hits) least = i;
	}
	if (prof_script_n < PROF_SCRIPTS) {
		least = prof_script_n++;
		prof_script[least].hits = prof_script[least].err = 0;
	} else {
		prof_script[least].err = prof_script[least].hits;
	}
	memcpy(prof_script[least].file, file, len);
	prof_script[least].file[len] = '\0';
	prof_script[least].hits += weight;
}

/* The file of the innermost frame that is the page's own code, from a
 * stack text: "at name (file:line:col)" lines. */
static void prof_note_script(const char *st, unsigned int weight)
{
	const char *l = st;

	while (l != NULL && *l != '\0') {
		const char *e = strchr(l, '\n');
		size_t n = e != NULL ? (size_t)(e - l) : strlen(l);
		const char *open = memchr(l, '(', n);

		if (open != NULL && !prof_has(l, n, "<prelude") &&
		    !prof_has(l, n, "(native)") &&
		    !prof_has(l, n, "(missing)")) {
			const char *end = l + n, *colon;
			int colons = 0;

			/* drop ":line:col)" from the end */
			for (colon = end; colon > open && colons < 2; colon--) {
				if (colon[-1] == ':') colons++;
			}
			if (colons == 2 && colon > open + 1) {
				prof_add_script(open + 1,
						(size_t)(colon - open - 1),
						weight);
				return;
			}
		}
		l = e != NULL ? e + 1 : NULL;
	}
	prof_add_script("(no page script on the stack)", 29, weight);
}

/*
 * The collector's time since the last sample, in whole slices (VitaSurf).
 * A collection runs inside an allocation, where no interrupt check comes
 * round, so its pause was weighted onto whatever line allocated, marked
 * [after] the binding called last: build 876's log had 1.6 s of the
 * Guardian's script "after node_get_tag_name" in a two-line test of a
 * node's name. Such slices are counted as a collection of their own.
 */
static JSRuntime *prof_gc_rt;
static uint64_t prof_gc_ns;

static unsigned int prof_gc_slices(JSContext *ctx)
{
	JSRuntime *rt = JS_GetRuntime(ctx);
	uint32_t runs = 0;
	uint64_t ns = 0, d;

	JS_GetGCStats(rt, &runs, &ns);
	if (rt != prof_gc_rt || ns < prof_gc_ns) {
		prof_gc_rt = rt;
		prof_gc_ns = ns;
		return 0;
	}
	d = (ns - prof_gc_ns) / ((uint64_t)PROF_INTERVAL_MS * 1000000u);
	/* the slices counted; what is left of a slice waits for the next */
	prof_gc_ns += d * (uint64_t)PROF_INTERVAL_MS * 1000000u;
	return d > 600 ? 600u : (unsigned int)d;
}

static void prof_sample(JSContext *ctx, unsigned int weight, bool in_c)
{
	char *st, key[300], f2[100], code[100];
	const char *l2;
	unsigned int gc;

	if (prof_busy) return;
	gc = prof_gc_slices(ctx);
	if (gc > 0) {
		if (gc > weight)
			gc = weight;
		prof_samples += gc;
		prof_add("a garbage collection", gc, NULL);
		weight -= gc;
		if (weight == 0)
			return;
	}
	prof_busy = true;
	st = capture_stack(ctx);
	prof_busy = false;
	if (st == NULL) return;
	prof_samples += weight;
	prof_note_script(st, weight);
	prof_frame(st, key, 100);
	l2 = strchr(st, '\n');
	if (l2 != NULL && l2[1] != '\0') {
		prof_frame(l2 + 1, f2, sizeof(f2));
		snprintf(key + strlen(key), sizeof(key) - strlen(key),
			 " < %s", f2);
		/* two frames of our own code: which page call led there */
		if (strstr(key, "<prelude") != NULL &&
		    strstr(f2, "<prelude") != NULL) {
			const char *l = strchr(l2 + 1, '\n');

			while (l != NULL && l[1] != '\0') {
				const char *e = strchr(l + 1, '\n');
				size_t n = e != NULL ? (size_t)(e - l) :
					strlen(l);

				if (!prof_has(l, n, "<prelude") &&
				    !prof_has(l, n, "(native)")) {
					prof_frame(l + 1, f2, sizeof(f2));
					snprintf(key + strlen(key),
						 sizeof(key) - strlen(key),
						 " from %s", f2);
					break;
				}
				l = e;
			}
		}
	}
	free(st);
	if (in_c) {
		const char *w = c_where;

		/* a binding of 100 ms or more since the interrupt last came
		   round, rather than the last one entered (VitaSurf): build
		   975's log put Wikipedia's 2.3 s geometry read laying its
		   page out down to "win_vita_connected", a test of whether a
		   node is in the document that ran after it, at the first
		   line of script the interrupt reached */
		if (bind_long_name != NULL) {
			snprintf(key + strlen(key), sizeof(key) - strlen(key),
				 " [after %s%s]", bind_long_name,
				 bind_long_layout ?
				 ", laying the page out" : "");
		} else {
			snprintf(key + strlen(key), sizeof(key) - strlen(key),
				 " [after %s]", w != NULL ? w :
				 "a built-in or a compile");
		}
	}
	/* the code at a place seen for the first time */
	code[0] = '\0';
	if (prof_find(key) < 0) {
		JS_GetSourceExcerpt(ctx, code, sizeof(code), 30);
	}
	prof_add(key, weight, code);
}

/*
 * The end of a script or a promise job: a silence since the interrupt
 * check last came round was time in C with no script after it to be
 * found in -- one long binding call, or a compile, at the very end.
 */
static void prof_tail(const char *what)
{
	uint64_t t = now_ms();

	if (t - prof_last_call_ms >= PROF_INTERVAL_MS &&
	    t - prof_last_ms >= PROF_INTERVAL_MS) {
		char key[160];
		uint64_t slices = (t - prof_last_ms) / PROF_INTERVAL_MS;

		if (c_where == NULL && bind_long_name != NULL) {
			snprintf(key, sizeof(key), "%s [ended in %s%s]", what,
				 bind_long_name, bind_long_layout ?
					", laying the page out" : "");
		} else {
			snprintf(key, sizeof(key), "%s [ended in %s]", what,
				 c_where != NULL ? c_where :
					"a built-in or a compile");
		}
		prof_samples += slices > 600 ? 600u : (unsigned int)slices;
		prof_add(key, slices > 600 ? 600u : (unsigned int)slices, NULL);
	}
	prof_last_ms = prof_last_call_ms = t;
	c_where = NULL;
	bind_long_name = NULL;
}

/* exported for the page report in vita/input/vita_input.c */
/* getElementById, for the page report */
static unsigned int id_calls, id_hits, id_exact, id_builds, id_build_ms;
static unsigned int id_misses_kept;
static void motion_events_cb(void *p);
static void resize_event_cb(void *p);
/* the realm whose editing host last asked for text (VitaSurf) */
static jsthread *edit_thread;
/* every live thread, newest first; see vita_js_scrolled */
static struct jsthread *all_threads;
/* image sources scripts set, for the scroll log line */
static unsigned int img_src_sets;
/* entries into script from C made while promise jobs were running */
static unsigned int jobs_reentered;

/*
 * Which queries walk the most of the tree (VitaSurf). A build 507 log of
 * a Home Assistant dashboard counts 21202 queries answered in C visiting
 * 40 million elements, without saying which; this keeps the dearest few
 * by what was asked, and the profile report names them.
 */
#define WALK_COST_SLOTS 24
static struct walk_cost {
	const char *kind;		/* a static string */
	char what[48];
	uint32_t calls, visits, from_top;
} walk_costs[WALK_COST_SLOTS];
static uint32_t find_visits;	/* elements find_in_subtree looked at */

static void walk_cost_note(const char *kind, const char *what, size_t len,
			   uint32_t visits, bool from_top)
{
	struct walk_cost *e = NULL, *least = NULL;
	unsigned i;

	if (len >= sizeof(e->what)) len = sizeof(e->what) - 1;
	for (i = 0; i < WALK_COST_SLOTS; i++) {
		struct walk_cost *c = &walk_costs[i];

		if (c->kind == kind && strncmp(c->what, what, len) == 0 &&
		    c->what[len] == '\0') {
			e = c;
			break;
		}
		if (least == NULL || c->visits < least->visits) least = c;
	}
	if (e == NULL) {
		/* a new one displaces the cheapest only if it cost more */
		if (least->kind != NULL && least->visits >= visits) return;
		e = least;
		e->kind = kind;
		memcpy(e->what, what, len);
		e->what[len] = '\0';
		e->calls = e->visits = e->from_top = 0;
	}
	e->calls++;
	e->visits += visits;
	if (from_top) e->from_top++;
}

/*
 * Selectors the C engine could not take and the prelude's answered
 * (VitaSurf), dearest first by time: Wikipedia's profile showed the
 * prelude's matcher under querySelector and matches, and nothing said
 * which selectors those were.
 */
#define SCRIPT_SEL_SLOTS 16
static struct script_sel {
	char what[64];
	uint32_t calls, us;
	bool used;
} script_sels[SCRIPT_SEL_SLOTS];

static void script_sel_note(const char *what, size_t len, uint32_t us)
{
	struct script_sel *e = NULL, *least = NULL;
	unsigned i;

	if (len >= sizeof(e->what)) len = sizeof(e->what) - 1;
	for (i = 0; i < SCRIPT_SEL_SLOTS; i++) {
		struct script_sel *c = &script_sels[i];

		if (c->used && strncmp(c->what, what, len) == 0 &&
		    c->what[len] == '\0') {
			e = c;
			break;
		}
		if (least == NULL || !c->used ||
		    (least->used && c->us < least->us)) least = c;
	}
	if (e == NULL) {
		if (least->used && least->us >= us) return;
		e = least;
		memcpy(e->what, what, len);
		e->what[len] = '\0';
		e->calls = e->us = 0;
		e->used = true;
	}
	e->calls++;
	e->us += us;
}

static int script_sel_cmp(const void *a, const void *b)
{
	const struct script_sel *x = a, *y = b;

	return x->us < y->us ? 1 : x->us > y->us ? -1 : 0;
}

static void script_sel_report(void)
{
	unsigned i;

	qsort(script_sels, SCRIPT_SEL_SLOTS, sizeof(script_sels[0]),
	      script_sel_cmp);
	for (i = 0; i < 6 && script_sels[i].used &&
		    script_sels[i].us >= 50000; i++) {
		vita_log("qjs: selector '%s' answered in script, %u calls, "
			 "%u ms", script_sels[i].what, script_sels[i].calls,
			 script_sels[i].us / 1000);
	}
	memset(script_sels, 0, sizeof(script_sels));
}

static struct dom_document *thread_document(jsthread *thread);
static void ws_report(void);
/* what a frozen page held back, for the log (VitaSurf) */
enum frozen_what { FROZEN_TIMER, FROZEN_MSG, FROZEN_XHR, FROZEN_ASK };
static bool thread_frozen(jsthread *thread, enum frozen_what what);
static const char *thread_url(jsthread *thread);
/* how often a frozen page looks again */
#define FROZEN_POLL_MS 250
/* the first runtime made, the page's, for the memory report (VitaSurf) */
static JSRuntime *qjs_memory_rt;
static unsigned runtime_kb(JSRuntime *rt);
static void heap_collect_cb(void *p);
static void heap_retired_squeeze(struct jsheap *except);
static void heap_collect_now(jsheap *heap, const char *why);

/** Whether a walk began at the document or its root element. */
static bool walk_from_top(jsthread *thread, struct dom_node *root)
{
	struct dom_node *doc = (struct dom_node *) thread_document(thread);
	struct dom_node *up = NULL;
	bool top;

	if (root == doc) return true;
	if (dom_node_get_parent_node(root, &up) != DOM_NO_ERR) return false;
	top = up != NULL && up == doc;
	if (up != NULL) dom_node_unref(up);
	return top;
}

static int walk_cost_cmp(const void *a, const void *b)
{
	const struct walk_cost *x = a, *y = b;

	return x->visits < y->visits ? 1 : x->visits > y->visits ? -1 : 0;
}

/* queries answered from a kept answer, and the nodes kept (VitaSurf) */
static unsigned int sel_kept_hits, sel_kept_nodes;

static void walk_cost_report(void)
{
	unsigned i;

	script_sel_report();
	qsort(walk_costs, WALK_COST_SLOTS, sizeof(walk_costs[0]),
	      walk_cost_cmp);
	for (i = 0; i < 8 && walk_costs[i].kind != NULL &&
		    walk_costs[i].visits >= 10000; i++) {
		vita_log("qjs: %s('%s') walked %u elements in %u calls, %u of "
			 "them from the document or its root",
			 walk_costs[i].kind, walk_costs[i].what,
			 walk_costs[i].visits, walk_costs[i].calls,
			 walk_costs[i].from_top);
	}
	memset(walk_costs, 0, sizeof(walk_costs));
	if (sel_kept_hits > 0) {
		vita_log("qjs: %u queries were answered from their last "
			 "answer, the tree and the attributes they read as "
			 "they were; %u nodes were kept for them",
			 sel_kept_hits, sel_kept_nodes);
	}
	sel_kept_hits = sel_kept_nodes = 0;
}

void vita_js_report_profile(void);
void vita_js_profile_before_load(void);

/*
 * A load begins (VitaSurf): what script ran since the last report was
 * the page before's, after its own report, and is said to be so, or let
 * go if it was little, so the new page's profile is its own. It had been
 * kept until the next report: Stack Overflow's Cloudflare script ran on
 * for 6.4 s after its page had loaded, in the site test's watch, and
 * build 881's log put it at 28% of Amazon's script.
 */
void vita_js_profile_before_load(void)
{
	if (prof_samples >= 5) {
		vita_log("profile: the page before ran on after its last "
			 "report, before this load began:");
		vita_js_report_profile();
		return;
	}
	prof_script_n = 0;
	prof_n = 0;
	prof_samples = 0;
	prof_other = 0;
	memset(bind_time, 0, sizeof(bind_time));
	memset(walk_costs, 0, sizeof(walk_costs));
}

void vita_js_report_profile(void)
{
	unsigned int shown;

	walk_cost_report();
	ws_report();
	bind_time_report();

	/* what script's own allocator did since the last report (VitaSurf) */
	{
		struct qjs_pool_stats ps;

		qjs_pool_stats(&ps);
		if (ps.allocs + ps.large > 0) {
			vita_log("qjs: script allocated %u small blocks from its "
				 "pools and %u larger ones from malloc, freed %u "
				 "and grew %u in place; the pools hold %u "
				 "batches of 128 KB (%u at most) and gave %u back",
				 ps.allocs, ps.large, ps.frees, ps.reallocs,
				 ps.batches, ps.batches_peak, ps.batches_freed);
			if (qjs_memory_rt != NULL)
				vita_log("memory: script uses %u KB, and its "
					 "pools hold %u KB",
					 runtime_kb(qjs_memory_rt),
					 ps.batches * 128);
		}
		qjs_pool_stats_reset();
	}

	/* and how much of the time was the cycle collector's (VitaSurf):
	   script that makes cyclic garbage fast pays for it in full
	   collections of everything live */
	if (qjs_memory_rt != NULL) {
		static uint32_t gc_runs_seen;
		static uint64_t gc_ns_seen;
		static JSRuntime *gc_rt_seen;
		uint32_t runs;
		uint64_t ns;

		/* a page's own runtime counts from its start */
		if (gc_rt_seen != qjs_memory_rt) {
			gc_rt_seen = qjs_memory_rt;
			gc_runs_seen = 0;
			gc_ns_seen = 0;
		}
		JS_GetGCStats(qjs_memory_rt, &runs, &ns);
		if (runs >= gc_runs_seen && runs != gc_runs_seen) {
			vita_log("qjs: %u garbage collections took %u ms",
				 (unsigned int)(runs - gc_runs_seen),
				 (unsigned int)((ns - gc_ns_seen) / 1000000u));
		}
		gc_runs_seen = runs;
		gc_ns_seen = ns;
	}

	if (id_calls > 0) {
		vita_log("getElementById: %u calls, %u answered from the index, "
			 "%u by it being current, %u misses by no id having "
			 "come since, %u walks of the document in %u ms",
			 id_calls, id_hits, id_exact, id_misses_kept,
			 id_builds, id_build_ms);
		id_calls = id_hits = id_exact = id_builds = id_build_ms = 0;
		id_misses_kept = 0;
	}
	if (jobs_reentered > 0) {
		vita_log("qjs: promise jobs called back into script from C %u "
			 "times (an event dispatched, a listener run), all "
			 "under the drain's one budget", jobs_reentered);
		jobs_reentered = 0;
	}
	if (prof_samples == 0) {
		return;
	}
	vita_log("profile: %u slices of %u ms of script; where it was most "
		 "often ([after X]: binding X, or a built-in or a compile, ran "
		 "long just before this point):", prof_samples,
		 (unsigned int)PROF_INTERVAL_MS);
	for (shown = 0; shown < 12; shown++) {
		unsigned int i, best = 0;
		bool any = false;

		for (i = 0; i < prof_n; i++) {
			if (prof[i].hits > 0 &&
			    (!any || prof[i].hits > prof[best].hits)) {
				best = i;
				any = true;
			}
		}
		if (!any) break;
		if (prof[best].err > 0) {
			vita_log("profile: %3u%%-%u%% %s",
				 (prof[best].hits - prof[best].err) * 100u /
				 prof_samples,
				 prof[best].hits * 100u / prof_samples,
				 prof[best].where);
		} else {
			vita_log("profile: %3u%% %s",
				 prof[best].hits * 100u / prof_samples,
				 prof[best].where);
		}
		if (prof[best].code[0] != '\0') {
			vita_log("profile:       here: %s", prof[best].code);
		}
		prof[best].hits = 0;
	}
	if (prof_other > 0) {
		vita_log("profile: %u places were seen after the %u kept were "
			 "full, each taking the least seen one's slot and count "
			 "(a range is what is certainly its own, and at most)",
			 prof_other, (unsigned int)PROF_SLOTS);
	}
	/* and by script */
	for (shown = 0; shown < 6; shown++) {
		unsigned int i, best = 0;
		bool any = false;

		for (i = 0; i < prof_script_n; i++) {
			if (prof_script[i].hits > 0 &&
			    (!any || prof_script[i].hits >
					prof_script[best].hits)) {
				best = i;
				any = true;
			}
		}
		if (!any) break;
		vita_log("profile: by script %3u%%%s %.100s",
			 (prof_script[best].hits - prof_script[best].err) *
				 100u / prof_samples,
			 prof_script[best].err > 0 ? " or more" : "",
			 prof_script[best].file);
		prof_script[best].hits = 0;
	}
	prof_script_n = 0;
	prof_n = 0;
	prof_samples = 0;
	prof_other = 0;
}

static int qjs_interrupt_body(jsthread *thread);

/* the binding script called most recently, for the overrun line */
static const char *last_binding;

static int qjs_interrupt(JSRuntime *rt, void *opaque)
{
	jsthread *thread = opaque;
	static bool inside;
	int r;

	(void)rt;
	if (thread == NULL || thread->deadline_ms == 0) {
		return 0;
	}
	/*
	 * Not re-entered (VitaSurf). Taking a stack, for the profile or
	 * for the overrun line, runs script, and that script reaches the
	 * interrupt check too: the abort then fell inside our own stack
	 * capture, which swallowed it, and what reached the page was a
	 * plain null its catch could take. tests/budget/mutate.html left
	 * its loop that way.
	 */
	if (inside) {
		return 0;
	}
	inside = true;
	r = qjs_interrupt_body(thread);
	inside = false;
	return r;
}

/*
 * Every few thousand tokens of a compile or a JSON.parse (VitaSurf).
 * The interrupt handler only runs while bytecode does, so a bundle of a
 * few megabytes, three or four seconds to compile on the Vita, held
 * every transfer still for all of that time: handshakes stalled half
 * way and the files the page would ask for next did not arrive. This
 * keeps them moving as the interrupt does; nothing else is safe here.
 */
static void qjs_compile_tick(JSRuntime *rt, void *opaque)
{
	(void)rt;
	(void)opaque;
	fetch_pump();
}

static int qjs_interrupt_body(jsthread *thread)
{
	/*
	 * Keep transfers moving while script runs (VitaSurf). Nothing is
	 * handed to the rest of NetSurf from here: see fetch_pump.
	 */
	fetch_pump();
	/*
	 * Circle, pressed over the busy overlay, stops the script the same
	 * way the budget does (VitaSurf): the screen had stayed as it was
	 * for as long as the page's script cared to run.
	 */
	{
		uint64_t t = now_ms();
		bool in_c = t - prof_last_call_ms >= PROF_INTERVAL_MS;

		prof_last_call_ms = t;
		if (t - prof_last_ms >= PROF_INTERVAL_MS && thread->ctx != NULL &&
		    !thread->aborting) {
			uint64_t slices = (t - prof_last_ms) / PROF_INTERVAL_MS;

			prof_last_ms = t;
			prof_sample(thread->ctx, slices > 600 ? 600u :
				    (unsigned int)slices, in_c);
		}
		/* script is running again: no binding is */
		if (c_where != NULL) {
			last_binding = c_where;
		}
		c_where = NULL;
		bind_long_name = NULL;
	}
	if (vita_busy_take_cancel()) {
		vita_log("qjs: the cancel button stopped the running script: %s",
			 thread->current_script != NULL ?
			 thread->current_script : "?");
		thread->deadline_ms = 1;
	} else if (thread->deadline_ms > 1 && vita_sitetest_overdue()) {
		/* the site test, past its time, presses Circle */
		vita_log("qjs: the site test stopped the running script: %s",
			 thread->current_script != NULL ?
			 thread->current_script : "?");
		thread->deadline_ms = 1;
	}
	if (now_ms() > thread->deadline_ms) {
		uint64_t now = now_ms();

		thread->overrun_count++;
		/* The first one, then at most one line every 30 seconds.
		 * The abort is uncatchable, so a second interrupt means
		 * the script resumed some other way -- a fresh call in
		 * from C, or a callback whose exception was dropped --
		 * and that is worth saying out loud, but only as often
		 * as it takes to see it. */
		if (thread->overrun_count == 1) {
			int level;

			vita_log("qjs: script exceeded its time budget: %s",
				 thread->current_script != NULL ?
				 thread->current_script : "?");
			/*
			 * And where it was when the axe fell (VitaSurf). The
			 * abort itself throws null, which carries no stack,
			 * and build 410 could name only the script: both
			 * levels said <prelude>, which is our own code and
			 * eleven thousand lines of it.
			 *
			 * Throwing an Error from C does not help: when the
			 * current frame is bytecode the engine leaves the
			 * backtrace to be added as the exception unwinds,
			 * and taking it straight back means it never is.
			 * Error.captureStackTrace builds the trace on the
			 * spot from the live frames, so call that.
			 */
			{
				char *st = capture_stack(thread->ctx);

				/* no stack means no script frame to take it
				   from: say which binding it last called */
				if (st == NULL || st[0] == '\0') {
					vita_log("qjs:   no stack; the last binding "
						 "it called was %s",
						 last_binding != NULL ?
						 last_binding : "none");
				}
				if (st != NULL) {
					vita_log("qjs:   %s", st);
					free(st);
				}
			}
			thread->overrun_said_ms = now;
		} else if (now - thread->overrun_said_ms >= 30000) {
			vita_log("qjs: script still over budget, aborted %u "
				 "times and resumed every time",
				 thread->overrun_count);
			thread->overrun_said_ms = now;
		}
		thread->aborting = true;
		return 1; /* abort */
	}
	return 0;
}

/*
 * True while the time budget is unwinding a script on this context.
 *
 * The value QuickJS throws for an interrupt is null, not an Error, so
 * there is nothing in the exception itself to recognise it by -- and
 * merely fetching it with JS_GetException clears the flag that makes it
 * uncatchable. C code asks here instead, and leaves the exception alone.
 */
static bool qjs_budget_abort(JSContext *ctx)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	return thread != NULL && thread->aborting;
}

/** QuickJS's own allocation total for the runtime, in KB. */
/*
 * What the runtime has allocated (VitaSurf). This walked every object
 * in the runtime through JS_ComputeMemoryUsage to add the figure up, and
 * a build 511 log has it doing that 17 times on one visit for 6880 ms,
 * 640 ms at the worst, for a number in the log. QuickJS keeps the same
 * figure as it allocates.
 */
static unsigned runtime_kb(JSRuntime *rt)
{
	return (unsigned)(JS_GetMallocSize(rt) / 1024);
}

/**
 * Log the source around the position the stack trace names, so a log from
 * hardware shows which call failed without the page source at hand.
 */
static void log_source_excerpt(const char *stack, const char *name,
			       const char *src, size_t len)
{
	const char *p;
	size_t nlen = strlen(name);
	unsigned long line = 0, col = 0;
	size_t i, line_start, pos, from, to;
	char buf[160];
	size_t n = 0;

	/* first frame that names this script: "(name:line:col)" */
	for (p = strstr(stack, name); p != NULL; p = strstr(p + 1, name)) {
		if (p[nlen] == ':' &&
		    sscanf(p + nlen, ":%lu:%lu", &line, &col) == 2) {
			break;
		}
	}
	if (p == NULL || line == 0) {
		return;
	}
	line_start = 0;
	for (i = 0; i < len && line > 1; i++) {
		if (src[i] == '\n') {
			line--;
			line_start = i + 1;
		}
	}
	if (line > 1) {
		return;
	}
	pos = line_start + (col > 0 ? col - 1 : 0);
	if (pos > len) pos = len;
	from = pos > 90 ? pos - 90 : 0;
	if (from < line_start) from = line_start;
	to = pos + 30 < len ? pos + 30 : len;
	for (i = from; i < to && n < sizeof(buf) - 1; i++) {
		char c = src[i];
		if (c == '\n') break;
		buf[n++] = (c == '\t') ? ' ' : c;
	}
	buf[n] = 0;
	vita_log("qjs:   source: %s", buf);
	vita_log("qjs:   %*s^ column %lu", (int)(pos - from) + 8, "", col);
}

/**
 * Log a pending exception and clear it. When the script source that ran
 * is known (name, src, len), the offending source line is logged too.
 */
static void js_free_deferred(jsthread *thread);
static void style_memo_free(jsthread *thread);
/* Persistent storage, defined with the rest of the on-disk code below. */
static void store_flush_thread(jsthread *t);
static JSValue win_vita_store_load(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv);
static JSValue win_vita_store_save(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv);
static JSValue win_vita_source_excerpt(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv);
static bool is_budget_interrupt(JSContext *ctx, JSValueConst v);

static void qjs_report_exception_src(JSContext *ctx, const char *name,
				     const char *src, size_t len)
{
	JSValue exc;
	const char *msg;

	/*
	 * The time-budget abort is not the page's error to hear about. It
	 * is already logged where it was raised, and fetching it here to
	 * report it would clear it -- which is how a script that overran
	 * inside a callback used to carry on. Leave it pending and let it
	 * keep unwinding; end_script drops it once the outermost call into
	 * script is over.
	 */
	if (qjs_budget_abort(ctx)) {
		return;
	}
	exc = JS_GetException(ctx);
	if (is_budget_interrupt(ctx, exc)) {
		static unsigned hidden;

		if ((hidden++ % 100) == 0) {
			vita_log("qjs: a script stopped by the time budget "
				 "surfaced again (%u so far), not reported "
				 "to the page", hidden);
		}
		JS_FreeValue(ctx, exc);
		return;
	}
	msg = JS_ToCString(ctx, exc);

	vita_log("qjs: uncaught %s", msg != NULL ? msg : "(error)");
	if (msg != NULL) {
		JS_FreeCString(ctx, msg);
	}
	if (JS_IsObject(exc)) {
		JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
		if (!JS_IsUndefined(stack)) {
			const char *s = JS_ToCString(ctx, stack);
			if (s != NULL) {
				vita_log("qjs:   %s", s);
				if (name != NULL && src != NULL) {
					log_source_excerpt(s, name, src, len);
				}
				JS_FreeCString(ctx, s);
			}
		}
		JS_FreeValue(ctx, stack);
	}
	/*
	 * Tell the page. window.onerror and the error event never fired
	 * here, so a script that installs a handler to fall back when
	 * something throws -- which is what onerror is for -- never heard
	 * about it, and neither did anything reporting errors.
	 */
	{
		JSValue global = JS_GetGlobalObject(ctx);
		JSValue fn = natives_get(ctx, "__vitaReportError");

		if (JS_IsFunction(ctx, fn)) {
			JSValue args[2], r;

			args[0] = JS_DupValue(ctx, exc);
			args[1] = name != NULL ? JS_NewString(ctx, name)
					       : JS_NULL;
			r = JS_Call(ctx, fn, global, 2, args);
			/* A throwing handler must not re-enter this. */
			if (JS_IsException(r)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
			}
			JS_FreeValue(ctx, r);
			JS_FreeValue(ctx, args[0]);
			JS_FreeValue(ctx, args[1]);
		}
		JS_FreeValue(ctx, fn);
		JS_FreeValue(ctx, global);
	}
	JS_FreeValue(ctx, exc);
}

static void qjs_report_exception(JSContext *ctx)
{
	qjs_report_exception_src(ctx, NULL, NULL, 0);
}

/*
 * Whether a value is the error the time budget stops a script with
 * (VitaSurf). It reaches script after all when an interrupted async
 * function's promise is rejected with it, and a page that reports its
 * errors then does its reporting -- Home Assistant parses the stack with
 * regular expressions -- which overran the budget in turn: 4554 of them
 * on one dashboard, and the job queue grew until memory ran out. It is
 * not the page's error, so it is not reported to the page.
 */
static bool is_budget_interrupt(JSContext *ctx, JSValueConst v)
{
	JSValue name, msg;
	const char *n = NULL, *m = NULL;
	bool yes = false;

	if (!JS_IsObject(v)) {
		return false;
	}
	name = JS_GetPropertyStr(ctx, v, "name");
	msg = JS_GetPropertyStr(ctx, v, "message");
	if (JS_IsString(name) && JS_IsString(msg)) {
		n = JS_ToCString(ctx, name);
		m = JS_ToCString(ctx, msg);
		yes = n != NULL && m != NULL &&
		      strcmp(n, "InternalError") == 0 &&
		      strcmp(m, "interrupted") == 0;
	}
	if (n != NULL) JS_FreeCString(ctx, n);
	if (m != NULL) JS_FreeCString(ctx, m);
	JS_FreeValue(ctx, name);
	JS_FreeValue(ctx, msg);
	if (JS_HasException(ctx)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
	}
	return yes;
}

/** True if err stringifies to something containing needle. */
static bool qjs_error_mentions(JSContext *ctx, JSValueConst err,
			       const char *needle)
{
	const char *msg = JS_ToCString(ctx, err);
	bool found;

	if (msg == NULL) {
		return false;
	}
	found = strstr(msg, needle) != NULL;
	JS_FreeCString(ctx, msg);
	return found;
}

/**
 * Deal with an exception from a JS call made under a running script.
 *
 * QuickJS marks the time-budget abort uncatchable on purpose, so that
 * nothing can swallow it and let a runaway script carry on. C code that
 * clears the pending exception defeats exactly that. A mutation
 * notification is called from inside whatever script did the mutating,
 * so clearing there meant the budget could never stop a script that
 * touches the DOM: YouTube's bootstrap ran four minutes past its
 * twenty seconds, aborted thirty-three times a second and resumed every
 * time, because each abort landed on a mutation callback and stopped
 * here.
 *
 * An ordinary error in a callback is still contained. Only the abort
 * goes back up, to reach the script it was meant for.
 */
static void qjs_absorb_or_rethrow(JSContext *ctx)
{
	if (qjs_budget_abort(ctx)) {
		return;		/* leave it pending, and uncatchable */
	}
	JS_FreeValue(ctx, JS_GetException(ctx));
}

/*
 * What a binding that called back into script returns (VitaSurf). When
 * the budget abort landed inside that call -- the page's mutation hook
 * behind setAttribute, say -- qjs_absorb_or_rethrow leaves it pending,
 * but a binding that then returns a value lets the script carry on with
 * the exception still set, and it later surfaced as a plain null the
 * page's own catch took: the runaway in tests/budget/mutate.html left
 * its loop and kept going.
 */
static JSValue ret_or_abort(JSContext *ctx, JSValue r)
{
	if (qjs_budget_abort(ctx) && JS_HasException(ctx)) {
		JS_FreeValue(ctx, r);
		return JS_EXCEPTION;
	}
	return r;
}

/** A dom_string from a NUL-terminated C string, or NULL. */
static dom_string *to_dom_string(const char *s)
{
	dom_string *out = NULL;

	if (s == NULL) {
		return NULL;
	}
	if (dom_string_create((const uint8_t *)s, strlen(s), &out) != DOM_NO_ERR) {
		return NULL;
	}
	return out;
}

/* The same, for text whose length is known: a page may put a NUL in the
 * middle of a string and strlen would cut it there. */
static dom_string *to_dom_string_len(const char *s, size_t len)
{
	dom_string *out = NULL;

	if (s == NULL) {
		return NULL;
	}
	if (dom_string_create((const uint8_t *)s, len, &out) != DOM_NO_ERR) {
		return NULL;
	}
	return out;
}

/* ------------------------------------------------------------------------ */
/* Node wrapper                                                             */

/*
 * Each wrapper owns a reference on its dom_node, dropped in the finalizer,
 * and the thread's cache keeps one wrapper per node so a node fetched
 * twice compares equal. Custom elements depend on that: upgrading swaps an
 * element's prototype, and the swap has to be visible to every later
 * reference to the same node.
 */

static const char *shown_url(const char *url);
static void deferred_load_check(void *p);
static void scroll_events_cb(void *p);
static bool fire_event(jsthread *thread, const char *type,
		       struct dom_document *doc, struct dom_node *target,
		       bool catch_up);
static jsthread *thread_make(jsheap *heap, void *win_priv, void *doc_priv,
			     bool whole);
static bool realm_room(const char *what);

static struct dom_node *shadow_host_of(struct dom_node *n);
static bool dom_string_is(dom_string *d, const char *s, size_t len);

/* An ASCII copy of a dom_string, upper-cased if asked; false if it
   does not fit */
static bool name_copy(dom_string *d, char *out, size_t size, bool upper)
{
	size_t n, i;
	const char *p;

	if (d == NULL) {
		return false;
	}
	n = dom_string_byte_length(d);
	if (n + 1 > size) {
		return false;
	}
	p = dom_string_data(d);
	for (i = 0; i < n; i++) {
		char c = p[i];

		if (upper && c >= 'a' && c <= 'z') {
			c = (char)(c - 32);
		}
		out[i] = c;
	}
	out[n] = '\0';
	return true;
}

/*
 * What a node inherits from (VitaSurf), referenced, or JS_UNDEFINED for
 * the class's own. Every node shared one prototype that carried every
 * member of every interface, so a text node had a value and a href, an
 * anchor was the same object's instance as an input, and an element's
 * prototype was not HTMLAnchorElement.prototype, as a page that walks
 * the chain, or patches one interface, expects.
 */
static JSValue node_proto_for(JSContext *ctx, jsthread *thread,
			      struct dom_node *node)
{
	static const char html_ns[] = "http://www.w3.org/1999/xhtml";
	static const char svg_ns[] = "http://www.w3.org/2000/svg";
	dom_node_type type;
	dom_string *ns = NULL, *local = NULL;
	struct dom_node *host;
	char name[48];
	int which = -1;
	JSValue v;

	if (thread == NULL || JS_IsUndefined(thread->node_protos[NP_ELEMENT]) ||
	    dom_node_get_node_type(node, &type) != DOM_NO_ERR) {
		return JS_UNDEFINED;
	}
	switch (type) {
	case DOM_TEXT_NODE: which = NP_TEXT; break;
	case DOM_CDATA_SECTION_NODE: which = NP_CDATA; break;
	case DOM_COMMENT_NODE: which = NP_COMMENT; break;
	case DOM_PROCESSING_INSTRUCTION_NODE: which = NP_PI; break;
	case DOM_DOCUMENT_TYPE_NODE: which = NP_DOCTYPE; break;
	case DOM_DOCUMENT_NODE: which = NP_DOCUMENT; break;
	case DOM_DOCUMENT_FRAGMENT_NODE:
		host = shadow_host_of(node);
		which = host != NULL ? NP_SHADOW : NP_FRAGMENT;
		if (host != NULL) {
			dom_node_unref(host);
		}
		break;
	case DOM_ELEMENT_NODE:
		break;
	default:
		return JS_UNDEFINED;
	}
	if (which >= 0) {
		return JS_DupValue(ctx, thread->node_protos[which]);
	}
	dom_node_get_namespace(node, &ns);
	dom_node_get_local_name(node, &local);
	which = NP_ELEMENT;
	v = JS_UNDEFINED;
	if (ns == NULL || dom_string_is(ns, html_ns, sizeof(html_ns) - 1)) {
		which = NP_UNKNOWN;
		if (name_copy(local, name, sizeof(name), true)) {
			v = JS_GetPropertyStr(ctx, thread->node_protos[NP_BYNAME],
					      name);
			/* a custom element's name, defined or not */
			if (!JS_IsObject(v) && strchr(name, '-') != NULL) {
				which = NP_HTML;
			}
		} else if (local != NULL &&
			   memchr(dom_string_data(local), '-',
				  dom_string_byte_length(local)) != NULL) {
			which = NP_HTML;
		}
	} else if (dom_string_is(ns, svg_ns, sizeof(svg_ns) - 1)) {
		which = NP_SVG;
		name[0] = 's'; name[1] = 'v'; name[2] = 'g'; name[3] = ':';
		if (name_copy(local, name + 4, sizeof(name) - 4, false)) {
			v = JS_GetPropertyStr(ctx, thread->node_protos[NP_BYNAME],
					      name);
		}
	}
	if (ns != NULL) dom_string_unref(ns);
	if (local != NULL) dom_string_unref(local);
	if (JS_IsObject(v)) {
		return v;
	}
	if (JS_IsException(v)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
	} else {
		JS_FreeValue(ctx, v);
	}
	return JS_DupValue(ctx, thread->node_protos[which]);
}

static void node_protos_free(jsthread *thread)
{
	int i;

	for (i = 0; i < NP_COUNT; i++) {
		JS_FreeValue(thread->ctx, thread->node_protos[i]);
		thread->node_protos[i] = JS_UNDEFINED;
	}
}

/* A node's wrapper in a thread's cache, or NULL. */
static struct js_wrapper *wrapper_of(jsthread *t, struct dom_node *node,
				     unsigned h)
{
	struct js_wrapper *w;

	for (w = t->wrappers[h]; w != NULL; w = w->next) {
		vitasurf_js_wrap_steps++;
		if (w->node == node) {
			return w;
		}
	}
	return NULL;
}

/*
 * The window a node belongs to (VitaSurf): its node document's, when
 * that is another window's on the same runtime, else the one asking. A
 * browser makes a node in its node document's realm, so a frame's
 * createTextNode applied to the top document makes a node of the top
 * window, with that window's prototypes.
 */
static jsthread *node_home(jsthread *thread, struct dom_node *node)
{
	struct dom_document *doc = NULL;
	dom_node_type type = DOM_ELEMENT_NODE;
	jsthread *t, *home = thread;

	if (dom_node_get_node_type(node, &type) != DOM_NO_ERR) {
		return thread;
	}
	if (type == DOM_DOCUMENT_NODE) {
		doc = (struct dom_document *) node;
	} else if (dom_node_get_owner_document(node, &doc) != DOM_NO_ERR ||
		   doc == NULL) {
		return thread;
	} else {
		dom_node_unref(doc);	/* the node still holds it */
	}
	if (doc == thread_document(thread)) {
		return thread;
	}
	for (t = all_threads; t != NULL; t = t->all_next) {
		if (t != thread && t->ctx != NULL && !t->closed &&
		    !t->is_worker && t->heap == thread->heap &&
		    thread_document(t) == doc) {
			home = t;
			break;
		}
	}
	return home;
}

static bool node_is_tag(struct dom_node *node, const char *name, size_t len)
{
	dom_string *tag = dom_node_vita_local_name(node);

	return tag != NULL && dom_string_byte_length(tag) == len &&
		strncasecmp(dom_string_data(tag), name, len) == 0;
}

static bool node_is_form(struct dom_node *node)
{
	return node_is_tag(node, "form", 4);
}

static bool node_is_select(struct dom_node *node)
{
	return node_is_tag(node, "select", 6);
}

static JSValue wrap_node(JSContext *ctx, struct dom_node *node)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct js_wrapper *w;
	unsigned h;
	JSValue obj, proto;

	if (node == NULL) {
		return JS_NULL;
	}
	/*
	 * The document node is the document object (VitaSurf). It had a
	 * wrapper of its own, so documentElement.parentNode was not
	 * document, and a loop walking up until it reached document never
	 * did; ownerDocument already answered with the real one.
	 */
	if (thread != NULL &&
	    node == (struct dom_node *) thread_document(thread)) {
		JSValue global = JS_GetGlobalObject(ctx);
		JSValue d = JS_GetPropertyStr(ctx, global, "document");

		JS_FreeValue(ctx, global);
		if (JS_IsObject(d)) {
			return d;
		}
		JS_FreeValue(ctx, d);
	}
	/*
	 * How long the chain is, and what the lookup costs (VitaSurf).
	 * Every crossing that hands JavaScript a node comes through here.
	 */
	vitasurf_js_node_wraps++;
	{
		uint64_t w0 = now_ms();

		h = (unsigned)(((uintptr_t)node) >> 4) % WRAPPER_BUCKETS;
		w = thread != NULL ? wrapper_of(thread, node, h) : NULL;
		/*
		 * With another window on the runtime (a frame), a node has
		 * one wrapper among all of them, made in its node
		 * document's window (VitaSurf). Without, nothing changes.
		 */
		if (w == NULL && thread != NULL && all_threads != NULL &&
		    all_threads->all_next != NULL) {
			jsthread *t;

			for (t = all_threads; t != NULL && w == NULL;
			     t = t->all_next) {
				if (t != thread && t->ctx != NULL &&
				    !t->closed && t->heap == thread->heap) {
					w = wrapper_of(t, node, h);
				}
			}
			if (w == NULL) {
				t = node_home(thread, node);
				if (t != thread && node == (struct dom_node *)
				    thread_document(t)) {
					/* another window's document is
					   that window's document object */
					JSValue g = JS_GetGlobalObject(t->ctx);
					JSValue d = JS_GetPropertyStr(t->ctx,
							g, "document");

					JS_FreeValue(t->ctx, g);
					vitasurf_ms_js_wrap +=
						(unsigned)(now_ms() - w0);
					return d;
				}
				if (t != thread) {
					thread = t;
					ctx = t->ctx;
				}
			}
		}
		if (w != NULL) {
			vitasurf_js_wrap_hits++;
			vitasurf_ms_js_wrap += (unsigned)(now_ms() - w0);
			return JS_DupValue(ctx, w->obj);
		}
		vitasurf_ms_js_wrap += (unsigned)(now_ms() - w0);
	}
	proto = node_proto_for(ctx, thread, node);
	if (JS_IsObject(proto)) {
		obj = JS_NewObjectProtoClass(ctx, proto, node_class_id);
	} else {
		obj = JS_NewObjectClass(ctx, node_class_id);
	}
	JS_FreeValue(ctx, proto);
	if (JS_IsException(obj)) {
		return obj;
	}
	dom_node_ref(node);
	JS_SetOpaque(obj, node);
	/* a form alone answers to names, and it and a select to indices
	 * (node_exotic) */
	JS_SetExoticObject(obj, node_is_form(node) || node_is_select(node));
	if (thread != NULL) {
		w = malloc(sizeof(*w));
		if (w != NULL) {
			w->node = node;
			w->obj = JS_DupValue(ctx, obj);
			w->dataset = JS_UNDEFINED;
			w->next = thread->wrappers[h];
			thread->wrappers[h] = w;
		}
	}
	return obj;
}

static void free_wrappers(jsthread *thread)
{
	unsigned h;

	for (h = 0; h < WRAPPER_BUCKETS; h++) {
		struct js_wrapper *w = thread->wrappers[h];
		while (w != NULL) {
			struct js_wrapper *next = w->next;
			JS_FreeValue(thread->ctx, w->obj);
			JS_FreeValue(thread->ctx, w->dataset);
			free(w);
			w = next;
		}
		thread->wrappers[h] = NULL;
	}
}

static void node_finalizer(JSRuntime *rt, JSValue val)
{
	struct dom_node *node = JS_GetOpaque(val, node_class_id);

	(void)rt;
	if (node != NULL) {
		dom_node_unref(node);
	}
}

static JSClassExoticMethods node_exotic;

static JSClassDef node_class = {
	"Node",
	.finalizer = node_finalizer,
	.exotic = &node_exotic,
};

static struct dom_node *this_node(JSContext *ctx, JSValueConst this_val)
{
	struct dom_node *node;
	jsthread *thread;

	vitasurf_js_binding_calls++;
	node = JS_GetOpaque(this_val, node_class_id);
	if (node != NULL) {
		return node;
	}
	/*
	 * The page's document object is a plain object with methods of
	 * its own, not a wrapped node, so the node bindings refused it
	 * and document had no childNodes, firstChild or appendChild
	 * (VitaSurf). It stands for the document node here.
	 */
	thread = JS_GetContextOpaque(ctx);
	if (thread != NULL && !thread->closed && JS_IsObject(this_val) &&
	    thread->doc_obj != NULL &&
	    JS_VALUE_GET_PTR(this_val) == thread->doc_obj) {
		return (struct dom_node *)thread_document(thread);
	}
	return JS_GetOpaque2(ctx, this_val, node_class_id);
}

/**
 * Whether a node is an element.
 *
 * libdom dispatches the element methods through a vtable that only
 * element nodes carry. Calling one on a text node, a comment or a
 * document fragment reads past the end of that node's smaller vtable and
 * jumps through whatever follows it, so every binding that uses an
 * element method checks first (VitaSurf).
 */
static bool node_is_element(struct dom_node *node)
{
	dom_node_type type = DOM_TEXT_NODE;

	return node != NULL &&
		dom_node_get_node_type(node, &type) == DOM_NO_ERR &&
		type == DOM_ELEMENT_NODE;
}

/** The element this is called on, or NULL when it is not an element. */
static struct dom_node *this_element(JSContext *ctx, JSValueConst this_val)
{
	struct dom_node *node = JS_GetOpaque2(ctx, this_val, node_class_id);

	vitasurf_js_binding_calls++;
	return node_is_element(node) ? node : NULL;
}

/*
 * The right-hand simple selector of a group in a selector list, as
 * prelude.js compiled it. find_in_subtree() below returns the elements
 * under a node that match at least one of them.
 */
struct find_key {
	char *tag;        /**< upper case element name, or NULL for any */
	char *id;         /**< id attribute to match, or NULL */
	char **classes;   /**< class names that must all be present */
	int nclasses;
	/* the same, interned, as the element keeps its class list, or NULL
	 * if they could not all be (VitaSurf) */
	lwc_string **classes_lwc;
	/*
	 * Attribute names that must be present (VitaSurf). A selector of
	 * nothing but [data-action] used to hand JavaScript every element
	 * under the root to test one by one, and GitHub's component
	 * framework asks exactly that of every element it binds. Only a
	 * necessary condition: the prelude still checks the value.
	 */
	dom_string **attrs;
	dom_string **attrs_lc;	/* the same, lower cased, or NULL */
	int nattrs;
};

static JSValue find_in_subtree(JSContext *ctx, struct dom_node *root,
			       const struct find_key *keys, int nkeys);

/*
 * NetSurf builds its box tree once, after parsing; nothing scripts do to
 * the DOM afterwards reaches the screen on its own. Every binding that
 * changes the document marks the layout stale, and once the running
 * script (or handler, or timer) is done the box tree is rebuilt from the
 * DOM and laid out again (html_relayout, VitaSurf patch).
 */
/*
 * A count of the times the tree has changed, for the live collections
 * in prelude.js. getElementsByTagName and its relatives are live, and
 * the prelude made them so by running the query again on every read --
 * each .length, each [i] -- so a loop over one was a whole-document walk
 * per step, and one getElementsByClassName over Wikipedia's seven
 * thousand elements was fourteen thousand walks. A collection now keeps
 * its answer until this changes. Every C entry point that alters the
 * tree or an attribute bumps it, and so does the start of each script,
 * since the parser adds nodes between scripts.
 */
static uint32_t vita_gens[2];
#define vita_dom_gen (vita_gens[0])
/*
 * The same for the tree's shape alone (VitaSurf): nodes in, out or
 * moved, and the parser between scripts, but no attribute writes. A
 * collection that only a node moving can change, el.children or
 * getElementsByTagName, keeps its answer across attribute writes: a
 * loop that read el.children[i] and set an attribute each step had
 * the whole list built again every step.
 */
#define vita_tree_gen (vita_gens[1])
/*
 * Bumped by whatever can change which element an id names: a node going
 * in or out, an id attribute set or removed, the parser adding nodes
 * between scripts. Other attribute writes leave it, so a page setting
 * classes between lookups keeps its id index.
 */
static uint32_t vita_id_gen;
/* moved by libdom only when an element with an id may have entered a
 * tree or an id was set (dom_vita_set_id_gain_generation, VitaSurf) */
static uint32_t vita_id_gain;

/*
 * The script entries so far (VitaSurf). The tree's counters above move
 * only when the tree does, libdom counting the parser's additions as it
 * makes them; a selected style can also change with a layout or :hover
 * between scripts, so the style memo is let go at each entry too.
 */
static uint32_t vita_entry_gen;

/*
 * When each element's attributes last changed (VitaSurf). The prelude
 * keeps an element's attributes map and used to throw it away whenever
 * anything anywhere in the document changed: Alpine writes attributes
 * as it walks the page, so every map went stale at once and every read
 * of el.attributes built it again from here, 101 of the 152 frames of
 * Yamtrack's seven-second start. A map now stays until its own
 * element's attributes change.
 *
 * A small table by node; an entry pushed out raises the floor, so an
 * element without an entry reads as changed at the floor, which is
 * never earlier than its last real change.
 */
#define ATTR_STAMP_SLOTS 4096
#define ATTR_STAMP_PROBE 8
static struct attr_stamp {
	struct dom_node *node;
	uint32_t stamp;
} attr_stamps[ATTR_STAMP_SLOTS];
static uint32_t attr_stamp_clock = 1;
static uint32_t attr_stamp_floor = 1;

static unsigned int attr_stamp_slot(const struct dom_node *node)
{
	return (unsigned int)(((uintptr_t)node >> 3) * 2654435761u) >> 20;
}

/* An element's attributes have just changed. */
static void attr_stamp_touch(struct dom_node *node)
{
	unsigned int h, i, free_i = ATTR_STAMP_SLOTS;

	if (node == NULL) {
		return;
	}
	attr_stamp_clock++;
	h = attr_stamp_slot(node);
	for (i = 0; i < ATTR_STAMP_PROBE; i++) {
		struct attr_stamp *e = &attr_stamps[(h + i) % ATTR_STAMP_SLOTS];

		if (e->node == node) {
			e->stamp = attr_stamp_clock;
			return;
		}
		if (e->node == NULL && free_i == ATTR_STAMP_SLOTS) {
			free_i = (h + i) % ATTR_STAMP_SLOTS;
		}
	}
	if (free_i == ATTR_STAMP_SLOTS) {
		/* full here: the one pushed out moves the floor up */
		free_i = h % ATTR_STAMP_SLOTS;
		if (attr_stamps[free_i].stamp > attr_stamp_floor) {
			attr_stamp_floor = attr_stamps[free_i].stamp;
		}
	}
	attr_stamps[free_i].node = node;
	attr_stamps[free_i].stamp = attr_stamp_clock;
}

/* When an element's attributes last changed, as far as can be told. */
static uint32_t attr_stamp_of(const struct dom_node *node)
{
	unsigned int h = attr_stamp_slot(node), i;

	for (i = 0; i < ATTR_STAMP_PROBE; i++) {
		const struct attr_stamp *e =
			&attr_stamps[(h + i) % ATTR_STAMP_SLOTS];

		if (e->node == node) {
			return e->stamp > attr_stamp_floor ?
				e->stamp : attr_stamp_floor;
		}
	}
	return attr_stamp_floor;
}

static JSValue node_attr_stamp(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	struct dom_node *node = JS_GetOpaque2(ctx, this_val, node_class_id);

	(void)argc;
	(void)argv;
	if (node == NULL || !node_is_element(node)) {
		return JS_NewInt32(ctx, -1);
	}
	return JS_NewUint32(ctx, attr_stamp_of(node) & 0x3fffffffu);
}

static void mark_dirty(JSContext *ctx)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	vita_dom_gen++;
	vita_tree_gen++;
	vita_id_gen++;
	if (thread != NULL) {
		/* what made the tree need building again, for the log */
		if (!thread->tree_dirty && thread->tree_why[0] == '\0') {
			snprintf(thread->tree_why, sizeof(thread->tree_why),
				 "%s", c_where != NULL ? c_where : "?");
		}
		thread->dom_dirty = true;
		thread->page_changes++;
		thread->tree_dirty = true;
	}
}

/* The name of a node for the log: its tag and first class. */
static void tree_name(struct dom_node *n, char *out, size_t size)
{
	dom_string *s = NULL;
	dom_node_type type = DOM_ELEMENT_NODE;
	size_t used;

	out[0] = '\0';
	if (n == NULL) {
		return;
	}
	dom_node_get_node_type(n, &type);
	if (type != DOM_ELEMENT_NODE) {
		snprintf(out, size, "%s", type == DOM_TEXT_NODE ? "#text" :
			 type == DOM_COMMENT_NODE ? "#comment" :
			 type == DOM_DOCUMENT_FRAGMENT_NODE ? "#fragment" :
			 "#node");
		return;
	}
	if (dom_node_get_node_name(n, &s) == DOM_NO_ERR && s != NULL) {
		snprintf(out, size, "%s", dom_string_data(s));
		dom_string_unref(s);
	}
	used = strlen(out);
	s = NULL;
	if (used + 2 < size &&
	    dom_element_get_attribute(n, corestring_dom_class, &s) ==
	    DOM_NO_ERR && s != NULL) {
		const char *c = dom_string_data(s);
		size_t k = 0;

		while (c[k] == ' ') k++;
		if (c[k] != '\0') {
			size_t e = k;

			while (c[e] != '\0' && c[e] != ' ') e++;
			snprintf(out + used, size - used, ".%.*s",
				 (int)(e - k), c + k);
		}
		dom_string_unref(s);
	}
}

static void attr_journal_add(jsthread *thread, struct dom_node *node,
			     dom_string *name, dom_string *old, bool slots,
			     struct dom_node *child, struct dom_node *after,
			     bool out);

/* Whether a node is in the thread's document. */
/* A shadow root's host, referenced, or NULL (VitaSurf). */
static struct dom_node *shadow_host_of(struct dom_node *n)
{
	dom_node_type type = DOM_ELEMENT_NODE;
	struct dom_element *host = NULL;

	if (n == NULL || dom_node_get_node_type(n, &type) != DOM_NO_ERR ||
	    type != DOM_DOCUMENT_FRAGMENT_NODE ||
	    dom_document_fragment_get_host((dom_document_fragment *) n,
					   &host) != DOM_NO_ERR) {
		return NULL;
	}
	return (struct dom_node *) host;
}

/* An element's shadow root, open or closed, referenced, or NULL. */
static struct dom_node *shadow_root_of(struct dom_node *n)
{
	dom_node_type type = DOM_TEXT_NODE;
	dom_document_fragment *root = NULL;

	if (n == NULL || dom_node_get_node_type(n, &type) != DOM_NO_ERR ||
	    type != DOM_ELEMENT_NODE ||
	    dom_element_get_shadow_root((struct dom_element *) n, &root) !=
	    DOM_NO_ERR) {
		return NULL;
	}
	return (struct dom_node *) root;
}

/*
 * A node's parent, referenced, or for a shadow root its host (VitaSurf):
 * a shadow tree is in the page when its host is.
 */
static struct dom_node *tree_up(struct dom_node *n)
{
	struct dom_node *up = NULL;

	if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR) {
		up = NULL;
	}
	if (up == NULL) {
		up = shadow_host_of(n);
	}
	return up;
}

static bool node_in_page(jsthread *thread, struct dom_node *node)
{
	struct dom_node *doc = (struct dom_node *) thread_document(thread);
	struct dom_node *cur, *up = NULL;
	unsigned depth = 0;

	if (doc == NULL || node == NULL) {
		return false;
	}
	cur = dom_node_ref(node);
	while (cur != NULL && cur != doc && depth++ < 4096) {
		up = tree_up(cur);
		dom_node_unref(cur);
		cur = up;
	}
	if (cur == NULL) {
		return false;
	}
	dom_node_unref(cur);
	return cur == doc;
}

/* Whether a subtree is or holds a <slot>; a very big one is taken to. */
static bool subtree_has_slot(struct dom_node *root)
{
	struct dom_node *n, *next;
	unsigned count = 0;

	/* none can hold one before a <slot> has been made at all
	 * (VitaSurf): every child moved or taken out had its subtree
	 * walked and each element's name compared, a fifth of a remove
	 * and insert of a subtree natively */
	if (!dom_vita_slot_made()) {
		return false;
	}
	n = dom_node_ref(root);

	while (n != NULL) {
		dom_node_type type = DOM_TEXT_NODE;

		if (++count > 4000) {
			dom_node_unref(n);
			return true;
		}
		dom_node_get_node_type(n, &type);
		if (type == DOM_ELEMENT_NODE) {
			dom_string *name = NULL;
			bool slot = false;

			if (dom_node_get_node_name(n, &name) == DOM_NO_ERR &&
			    name != NULL) {
				slot = strcasecmp(dom_string_data(name),
						  "SLOT") == 0;
				dom_string_unref(name);
			}
			if (slot) {
				dom_node_unref(n);
				return true;
			}
		}
		next = NULL;
		if (type == DOM_ELEMENT_NODE ||
		    type == DOM_DOCUMENT_FRAGMENT_NODE) {
			dom_node_get_first_child(n, &next);
		}
		while (next == NULL && n != root) {
			struct dom_node *up = NULL;

			if (dom_node_get_next_sibling(n, &next) != DOM_NO_ERR) {
				next = NULL;
			}
			if (next != NULL) {
				break;
			}
			if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR ||
			    up == NULL) {
				break;
			}
			dom_node_unref(n);
			n = up;
		}
		dom_node_unref(n);
		n = next;
	}
	return false;
}

/* Whether an element is a shadow host: its children are then what its
   slots take. */
static bool node_is_host(JSContext *ctx, struct dom_node *node)
{
	struct dom_node *root = shadow_root_of(node);

	(void)ctx;
	if (root == NULL) {
		return false;
	}
	dom_node_unref(root);
	return true;
}

/* A document fragment about to go into parent: its children noted as
   going in, each a change of its own; false if child is no fragment, or
   has more children than are noted one by one, for the caller to note
   it whole (VitaSurf). */
static bool fragment_children_journal(jsthread *thread,
				      struct dom_node *parent,
				      struct dom_node *child, bool slots)
{
	struct dom_node *fc = NULL, *next;
	dom_node_type type;
	unsigned count = 0;

	if (child == NULL ||
	    dom_node_get_node_type(child, &type) != DOM_NO_ERR ||
	    type != DOM_DOCUMENT_FRAGMENT_NODE ||
	    dom_node_get_first_child(child, &fc) != DOM_NO_ERR) {
		return false;
	}
	while (fc != NULL) {
		if (++count > 16) {
			dom_node_unref(fc);
			return false;
		}
		next = NULL;
		if (dom_node_get_next_sibling(fc, &next) != DOM_NO_ERR) {
			next = NULL;
		}
		dom_node_unref(fc);
		fc = next;
	}
	if (count == 0) {
		return true;	/* nothing goes in */
	}
	if (dom_node_get_first_child(child, &fc) != DOM_NO_ERR) {
		return false;
	}
	while (fc != NULL) {
		attr_journal_add(thread, parent, NULL, NULL, slots, fc, NULL,
				 false);
		next = NULL;
		if (dom_node_get_next_sibling(fc, &next) != DOM_NO_ERR) {
			next = NULL;
		}
		dom_node_unref(fc);
		fc = next;
	}
	return true;
}

/*
 * mark_dirty for the children of parent about to change (VitaSurf):
 * child going in or out, or, with child NULL, all of them replaced. When
 * that is all that changed, the boxes around parent, and around where
 * child comes from, are built again on their own (html_restyle_attrs).
 * new_slots says the new children hold a <slot>.
 */
static void mark_tree_dirty(JSContext *ctx, const char *what,
			    struct dom_node *parent, struct dom_node *child,
			    bool new_slots)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *from = NULL, *after = NULL;

	if (thread != NULL && !thread->tree_dirty && !thread->closed &&
	    parent != NULL) {
		bool in = node_in_page(thread, parent), from_in = false;
		bool slots = new_slots;

		if (child != NULL &&
		    dom_node_get_parent_node(child, &from) == DOM_NO_ERR &&
		    from != NULL) {
			from_in = from != parent &&
				  node_in_page(thread, from);
			/* where it is taken from, for the siblings a selector
			 * reads there */
			if (dom_node_get_next_sibling(child, &after) !=
			    DOM_NO_ERR) {
				after = NULL;
			}
		}
		if (in || from_in) {
			/* slots may take other children now */
			slots = slots || subtree_has_slot(child != NULL ?
							  child : parent) ||
				(in && node_is_host(ctx, parent)) ||
				(from_in && node_is_host(ctx, from));
		}
		vita_dom_gen++;
		vita_tree_gen++;
		vita_id_gen++;
		thread->dom_dirty = true;
		/* where it is taken from first (VitaSurf): that change takes
		 * its boxes out as a child taken out, with the siblings a
		 * selector reads there settled after, and then it is built
		 * where it went. Noted the other way round, it came to its
		 * new place with its boxes, which could not be taken out
		 * where a selector read its old siblings: Apple's page was
		 * built again for a div moved into <html>, 1.45 s on the
		 * Vita in build 841's log */
		if (from_in) {
			attr_journal_add(thread, from, NULL, NULL, slots,
					 child, after, true);
		}
		if (in && fragment_children_journal(thread, parent, child,
				slots)) {
			/* each of a fragment's children, which are what go in
			 * (VitaSurf): the fragment itself, empty once they
			 * have, was no child to build, and Wikipedia's page
			 * was built again for one put into its references */
		} else if (in) {
			attr_journal_add(thread, parent, NULL, NULL, slots,
					 child, after, from == parent);
		}
		if (after != NULL) {
			dom_node_unref(after);
		}
		if (from != NULL) {
			dom_node_unref(from);
		}
		if (thread->tree_dirty) {
			/* the journal filled */
			mark_dirty(ctx);
		}
		return;
	}
	if (thread != NULL && !thread->tree_dirty &&
	    thread->tree_why[0] == '\0') {
		char a[40], b[40];

		tree_name(child, a, sizeof(a));
		tree_name(parent, b, sizeof(b));
		if (child == NULL) {
			snprintf(thread->tree_why, sizeof(thread->tree_why),
				 "%s of <%s>", what, b);
		} else {
			snprintf(thread->tree_why, sizeof(thread->tree_why),
				 "%s %s %s <%s>", what, a,
				 strcmp(what, "removeChild") == 0 ?
				 "from" : "into", b);
		}
	}
	mark_dirty(ctx);
}

/* A change of children that is no longer of one child (VitaSurf). */
static void attr_change_drop_child(struct html_attr_change *c)
{
	if (c->child != NULL) {
		dom_node_unref(c->child);
		c->child = NULL;
	}
	if (c->after != NULL) {
		dom_node_unref(c->after);
		c->after = NULL;
	}
	c->out = false;
}

/* the most attribute changes kept for one layout; past it, a rebuild */
#define ATTR_JOURNAL_MAX 2048

static void attr_journal_clear(jsthread *thread)
{
	unsigned i;

	for (i = 0; i < thread->attr_n; i++) {
		struct html_attr_change *c = &thread->attr_changes[i];

		dom_node_unref(c->node);
		attr_change_drop_child(c);
		if (c->name != NULL) {
			dom_string_unref(c->name);
		}
		if (c->old != NULL) {
			dom_string_unref(c->old);
		}
	}
	thread->attr_n = 0;
	thread->attr_slots = false;
}

/* Note an attribute change for html_restyle_attrs (VitaSurf). The first
   change to an element's attribute since the last layout keeps the value
   it had then, which is what a changed class list is worked out from.
   A NULL name notes new text in the text node node, or new children of
   the element node: child, when it is one child put in or taken out,
   and NULL when more than one has changed (VitaSurf). */
static void attr_journal_add(jsthread *thread, struct dom_node *node,
			     dom_string *name, dom_string *old, bool slots,
			     struct dom_node *child, struct dom_node *after,
			     bool out)
{
	struct html_attr_change *c;
	unsigned i;

	/* one that styles nothing in most pages does not have what is
	 * parsed so far laid out again for a read (VitaSurf) */
	if (name == NULL ||
	    (strncasecmp(dom_string_data(name), "data-", 5) != 0 &&
	     strncasecmp(dom_string_data(name), "aria-", 5) != 0)) {
		thread->page_changes++;
	}
	if (thread->tree_dirty || thread->closed || node == NULL) {
		return;
	}
	unsigned kids = 0;
	struct html_attr_change *first_kid = NULL;

	for (i = thread->attr_n; i-- > 0 && i + 64 >= thread->attr_n; ) {
		c = &thread->attr_changes[i];
		if (c->node == node && (name == NULL ? c->name == NULL :
		    c->name != NULL && dom_string_isequal(c->name, name))) {
			thread->attr_slots = thread->attr_slots || slots;
			/*
			 * Each child put in or taken out is a change of its
			 * own, up to a few for an element, so that each can be
			 * built on its own (VitaSurf): two put into the body
			 * together had been one change with no child, and the
			 * whole page was built again for it.
			 */
			if (name == NULL && c->child != NULL &&
			    child != NULL && c->child != child && !slots) {
				kids++;
				first_kid = c;
				continue;
			}
			if (c->child != NULL && c->child != child) {
				/* more than one */
				attr_change_drop_child(c);
			}
			return;
		}
	}
	if (kids >= 16 && first_kid != NULL) {
		/* so many that they are one change of the element's */
		attr_change_drop_child(first_kid);
		return;
	}
	if (thread->attr_n == ATTR_JOURNAL_MAX) {
		snprintf(thread->tree_why, sizeof(thread->tree_why),
			 "more than %u changes", (unsigned)ATTR_JOURNAL_MAX);
		thread->tree_dirty = true;
		return;
	}
	if (thread->attr_n == thread->attr_alloc) {
		unsigned want = thread->attr_alloc ? thread->attr_alloc * 2 : 32;
		struct html_attr_change *grown = realloc(thread->attr_changes,
				want * sizeof(*grown));

		if (grown == NULL) {
			thread->tree_dirty = true;
			return;
		}
		thread->attr_changes = grown;
		thread->attr_alloc = want;
	}
	c = &thread->attr_changes[thread->attr_n++];
	c->node = dom_node_ref(node);
	c->name = name != NULL ? dom_string_ref(name) : NULL;
	c->old = old != NULL ? dom_string_ref(old) : NULL;
	c->child = child != NULL && !slots ? dom_node_ref(child) : NULL;
	c->out = c->child != NULL && out;
	c->after = c->out && after != NULL ? dom_node_ref(after) : NULL;
	thread->attr_slots = thread->attr_slots || slots;
}

/* mark_dirty for an attribute write, which moves an id only when it is
   the id attribute that changed. old is the value before, or NULL. */
static void mark_attr_dirty(JSContext *ctx, struct dom_node *node,
			    dom_string *key, dom_string *old)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *name = key != NULL ? dom_string_data(key) : NULL;

	vita_dom_gen++;
	if (name == NULL || strcasecmp(name, "id") == 0) {
		vita_id_gen++;
	}
	/* an element out of the page has no boxes, and is noted as new
	   content when it goes in: a loader setting a new iframe's srcdoc
	   before putting it in had the page built again (VitaSurf) */
	if (thread != NULL) {
		thread->dom_dirty = true;
		if (node_in_page(thread, node)) {
			attr_journal_add(thread, node, key, old, false, NULL,
					 NULL, false);
		}
	}
}

static void schedule_relayout(jsthread *thread, int ms);

/* exported interface documented in js.h */
void js_control_state_changed(jsthread *thread, struct dom_node *node,
			      struct dom_string *attr)
{
	if (thread == NULL || thread->closed || thread->ctx == NULL) {
		return;
	}
	mark_attr_dirty(thread->ctx, node, attr, NULL);
	if (thread->script_depth == 0) {
		/* the user's: no script's end is coming to see to it */
		schedule_relayout(thread, 0);
	}
}

/* mark_dirty for setAttributeNS and removeAttributeNS (VitaSurf): an
   attribute in no namespace is journalled as setAttribute's is, and so is
   any attribute of an element out of the page, which has no boxes; one in
   a namespace on an element in the page still has the page built again,
   as the journal reads an attribute by its name alone. An icon library
   making an SVG <use> with xlink:href before putting it in had the whole
   page built for each icon. */
static void mark_attr_ns_dirty(JSContext *ctx, struct dom_node *node,
			       dom_string *ns, const char *local,
			       dom_string *old)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	dom_string *lk;

	if (ns != NULL && thread != NULL && node_in_page(thread, node)) {
		mark_dirty(ctx);
		return;
	}
	lk = to_dom_string(local != NULL ? local : "");
	mark_attr_dirty(ctx, node, lk, old);
	if (lk != NULL) dom_string_unref(lk);
}

/* mark_dirty for new text in a text node (VitaSurf): the boxes around it
   are built again on their own (html_restyle_attrs). Text that goes from
   blank to not, or back, changes what :empty matches, which can reach
   anywhere, and has the whole tree built again. */
static void mark_text_dirty(JSContext *ctx, struct dom_node *node,
			    bool blank_changed)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	/* text that becomes or stops being blank, and so makes boxes or
	 * none, is new content as any text is: the block around it is
	 * built again (box_rebuild_content), where the whole page had
	 * been, three times on cnn.com in the harness for a text set
	 * every ten seconds (VitaSurf) */
	(void)blank_changed;
	vita_dom_gen++;
	if (thread != NULL) {
		thread->dom_dirty = true;
		if (node_in_page(thread, node)) {
			attr_journal_add(thread, node, NULL, NULL, false,
					 NULL, NULL, false);
		}
	}
}

/* Whether a string is empty or white space alone. */
static bool text_blank(const char *s, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++) {
		if (s[i] != ' ' && s[i] != '\t' && s[i] != '\n' &&
		    s[i] != '\r' && s[i] != '\f') {
			return false;
		}
	}
	return true;
}

static JSValue win_vita_module_state(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv);

static JSValue win_vita_dom_gen(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)this_val; (void)argc; (void)argv;
	return JS_NewUint32(ctx, vita_dom_gen);
}

/** Return a dom_string property as a JS string, or "" . */
static JSValue str_result(JSContext *ctx, dom_string *s)
{
	JSValue v;

	if (s == NULL) {
		return JS_NewString(ctx, "");
	}
	v = JS_NewStringLen(ctx, dom_string_data(s), dom_string_byte_length(s));
	dom_string_unref(s);
	return v;
}

/* --- node getters --- */

static JSValue node_get_node_name(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_node_name(node, &s);
	return str_result(ctx, s);
}

static JSValue node_get_tag_name(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	dom_string *s = NULL;

	/* only elements have a tag name */
	if (node == NULL) return JS_UNDEFINED;
	if (dom_element_get_tag_name(node, &s) != DOM_NO_ERR) {
		return JS_UNDEFINED;
	}
	return str_result(ctx, s);
}

static JSValue node_get_node_type(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_node_type type = 0;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_node_type(node, &type);
	return JS_NewInt32(ctx, (int)type);
}

static JSValue node_get_text_content(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	vitasurf_js_text_reads++;
	{ uint64_t y0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_text_content(node, &s);
	vitasurf_ms_js_text_reads += (unsigned)(now_ms() - y0);
	return str_result(ctx, s);
	}

}

/*
 * Tell the page's MutationObservers what just changed. kind is
 * "childList", "attributes" or "characterData"; the two extra values
 * mean different things per kind and the prelude sorts them out.
 */

/*
 * The MutationObserver watch list, kept in C (VitaSurf).
 *
 * Every mutation used to call __vitaMutation, which walked from the
 * target to the root through parentNode -- a crossing into C and a
 * wrapper for each of some thirty ancestors on GitHub -- only to find,
 * mostly, that no observer wanted it: GitHub's observers filter on a
 * few attribute names, and hydration sets class and aria-* thousands of
 * times. 5000 attribute sets on a node thirty deep cost 3.7 s in the
 * native harness, 87% of it in that call. The prelude now registers
 * each watch here as well, and a change nobody wants never reaches
 * JavaScript. One that does is handed the watched nodes found above it
 * and their depths, instead of the whole chain.
 */
#define MO_SUBTREE	(1u << 0)
#define MO_ATTRIBUTES	(1u << 1)
#define MO_CHILDLIST	(1u << 2)
#define MO_CHARDATA	(1u << 3)

struct mo_watch {
	uint32_t id;
	struct dom_node *node;		/* a reference */
	uint32_t flags;
	char **filter;			/* lower case names, or NULL */
	uint32_t n_filter;
	uint32_t next;			/* next watch on the same node */
};

/*
 * The watches indexed by node (VitaSurf). mo_wanted looked through every
 * watch at every ancestor of a change, and a Home Assistant dashboard
 * has card-mod put an observer on each card: build 507 spent 52 s in
 * 24747 setAttribute calls, 2.1 ms each, most of it here. With 1200
 * observers the native harness took 35 times as long per change as with
 * two. Now each ancestor is one probe of a table keyed by node, and only
 * the watches on that node are looked at.
 */
#define MO_NONE		UINT32_MAX
#define MO_TOMB		((struct dom_node *) 1)

struct mo_slot {
	struct dom_node *node;		/* NULL empty, MO_TOMB removed */
	uint32_t head;			/* first watch on it */
};

static unsigned mo_hash(const struct dom_node *node, unsigned mask)
{
	return ((unsigned) ((uintptr_t) node >> 3) * 2654435761u) & mask;
}

/** The slot holding node's watches, or NULL. */
static struct mo_slot *mo_slot_find(jsthread *thread,
				    const struct dom_node *node)
{
	unsigned mask, i;

	if (thread->mo_slot_n == 0) return NULL;
	mask = thread->mo_slot_n - 1;
	for (i = mo_hash(node, mask); thread->mo_slots[i].node != NULL;
	     i = (i + 1) & mask) {
		if (thread->mo_slots[i].node == node) {
			return &thread->mo_slots[i];
		}
	}
	return NULL;
}

/** Rebuild the table from mo[], at a size fit for mo_n watches. */
static bool mo_slots_rebuild(jsthread *thread)
{
	unsigned want = 16, i;
	struct mo_slot *slots;

	while (want < thread->mo_n * 2 + 2) want *= 2;
	slots = calloc(want, sizeof(*slots));
	if (slots == NULL) return false;
	free(thread->mo_slots);
	thread->mo_slots = slots;
	thread->mo_slot_n = want;
	thread->mo_slot_used = 0;
	for (i = thread->mo_n; i-- > 0; ) {
		struct mo_watch *w = &thread->mo[i];
		unsigned mask = want - 1, j = mo_hash(w->node, mask);

		while (slots[j].node != NULL && slots[j].node != w->node) {
			j = (j + 1) & mask;
		}
		if (slots[j].node == NULL) {
			slots[j].node = w->node;
			slots[j].head = MO_NONE;
			thread->mo_slot_used++;
		}
		w->next = slots[j].head;
		slots[j].head = i;
	}
	return true;
}

/** File watch mo[i] under its node. */
static bool mo_slot_add(jsthread *thread, uint32_t i)
{
	struct mo_watch *w = &thread->mo[i];
	struct mo_slot *s;
	unsigned mask, j;

	if ((thread->mo_slot_used + 1) * 4 >= thread->mo_slot_n * 3) {
		/* mo[i] is counted in mo_n already, so this files it */
		return mo_slots_rebuild(thread);
	}
	s = mo_slot_find(thread, w->node);
	if (s == NULL) {
		mask = thread->mo_slot_n - 1;
		for (j = mo_hash(w->node, mask);
		     thread->mo_slots[j].node != NULL &&
		     thread->mo_slots[j].node != MO_TOMB;
		     j = (j + 1) & mask) {
		}
		if (thread->mo_slots[j].node == NULL) {
			thread->mo_slot_used++;
		}
		s = &thread->mo_slots[j];
		s->node = w->node;
		s->head = MO_NONE;
	}
	w->next = s->head;
	s->head = i;
	return true;
}

/** Point whatever links to watch from at watch to instead. */
static void mo_slot_relink(jsthread *thread, uint32_t from, uint32_t to,
			   bool drop)
{
	struct mo_slot *s = mo_slot_find(thread, thread->mo[from].node);
	uint32_t *link;

	if (s == NULL) return;
	for (link = &s->head; *link != MO_NONE; link = &thread->mo[*link].next) {
		if (*link == from) {
			*link = drop ? thread->mo[from].next : to;
			break;
		}
	}
	if (s->head == MO_NONE) {
		/* the node has no watches left */
		s->node = MO_TOMB;
	}
}

static void mo_watch_free(struct mo_watch *w)
{
	uint32_t i;

	if (w->node != NULL) {
		dom_node_unref(w->node);
	}
	for (i = 0; i < w->n_filter; i++) {
		free(w->filter[i]);
	}
	free(w->filter);
}

static uint32_t mo_kind_flag(const char *kind)
{
	if (strcmp(kind, "attributes") == 0) return MO_ATTRIBUTES;
	if (strcmp(kind, "childList") == 0) return MO_CHILDLIST;
	if (strcmp(kind, "characterData") == 0) return MO_CHARDATA;
	return 0;
}

/** Whether watch w wants this kind of change at this depth. */
static bool mo_watch_wants(const struct mo_watch *w, uint32_t kind,
			   unsigned depth, const char *attr)
{
	uint32_t i;

	if (depth > 0 && (w->flags & MO_SUBTREE) == 0) return false;
	if ((w->flags & kind) == 0) return false;
	if (kind == MO_ATTRIBUTES && w->filter != NULL) {
		if (attr == NULL) return false;
		for (i = 0; i < w->n_filter; i++) {
			if (strcasecmp(w->filter[i], attr) == 0) return true;
		}
		return false;
	}
	return true;
}

/**
 * Whether any observer wants a change of this kind to target.
 *
 * \param matches  if not NULL, receives the ids of the watches that
 *                 want it, the nearest to target first, for the
 *                 prelude's __vitaMutation
 */
static bool mo_wanted(JSContext *ctx, jsthread *thread, uint32_t kind,
		      struct dom_node *target, const char *attr,
		      JSValue *matches)
{
	struct dom_node *n = target;
	unsigned depth = 0;
	bool any = false;
	uint32_t out = 0;

	if (thread == NULL || thread->mo_n == 0 || target == NULL) {
		return false;
	}
	if (matches != NULL) {
		*matches = JS_UNDEFINED;
	}
	dom_node_ref(n);
	while (n != NULL) {
		struct dom_node *up = NULL;
		const struct mo_slot *s;
		uint32_t i;

		s = mo_slot_find(thread, n);
		for (i = s != NULL ? s->head : MO_NONE; i != MO_NONE;
		     i = thread->mo[i].next) {
			const struct mo_watch *w = &thread->mo[i];

			if (!mo_watch_wants(w, kind, depth, attr)) continue;
			any = true;
			if (matches == NULL) break;
			if (JS_IsUndefined(*matches)) {
				*matches = JS_NewArray(ctx);
			}
			JS_SetPropertyUint32(ctx, *matches, out++,
					     JS_NewUint32(ctx, w->id));
		}
		if (any && matches == NULL) {
			dom_node_unref(n);
			return true;
		}
		if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR) {
			up = NULL;
		}
		dom_node_unref(n);
		n = up;
		depth++;
	}
	return any;
}

/** A snapshot of target's children, only if an observer could want it. */
static JSValue children_snapshot(JSContext *ctx, struct dom_node *node);
static JSValue target_snapshot(JSContext *ctx, struct dom_node *node)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	if (!mo_wanted(ctx, thread, MO_CHILDLIST, node, NULL, NULL)) {
		return JS_UNDEFINED;
	}
	return children_snapshot(ctx, node);
}


/*
 * __vitaTreeRoot(node): the node at the top of node's tree, the one with
 * no parentNode, as the prelude's treeRoot climbed it, or undefined for
 * what is not a node wrapper (VitaSurf). document.activeElement asks it
 * of the focused element at every read, a crossing into C and a wrapper
 * per ancestor: reddit.com's script spent 3% of itself there in build
 * 882's log.
 */
static JSValue win_vita_tree_root(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *n;
	JSValue r;

	(void)this_val;
	if (argc < 1 || !JS_IsObject(argv[0]) ||
	    (n = JS_GetOpaque(argv[0], node_class_id)) == NULL) {
		return JS_UNDEFINED;
	}
	dom_node_ref(n);
	for (;;) {
		struct dom_node *up = NULL;

		if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR ||
		    up == NULL) {
			break;
		}
		dom_node_unref(n);
		n = up;
	}
	r = wrap_node(ctx, n);
	dom_node_unref(n);
	return r;
}

/*
 * __vitaConnected(node): whether a node is in this page's document
 * (VitaSurf). The prelude's inDocument climbed parentNode in JavaScript,
 * a crossing into C and a wrapper per ancestor, on every querySelector
 * call; GitHub's component framework makes 160,000 of those binding what
 * it finds, and a build 419 log has one timer spend 20 s there.
 */
static JSValue win_vita_connected(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *n, *doc;

	(void)this_val;
	if (thread == NULL || argc < 1 || !JS_IsObject(argv[0])) {
		return JS_FALSE;
	}
	doc = (struct dom_node *) thread_document(thread);
	n = JS_GetOpaque(argv[0], node_class_id);
	if (n == NULL) {
		/* the document object is not a node wrapper */
		JSValue global = JS_GetGlobalObject(ctx);
		JSValue d = JS_GetPropertyStr(ctx, global, "document");
		bool same = JS_IsObject(d) &&
			JS_VALUE_GET_PTR(d) == JS_VALUE_GET_PTR(argv[0]);

		JS_FreeValue(ctx, d);
		JS_FreeValue(ctx, global);
		return JS_NewBool(ctx, same && doc != NULL);
	}
	if (doc == NULL) {
		return JS_FALSE;
	}
	dom_node_ref(n);
	while (n != NULL) {
		struct dom_node *up = NULL;

		if (n == doc) {
			dom_node_unref(n);
			return JS_TRUE;
		}
		/* through a shadow root to its host: a shadow tree is
		   connected when its host is */
		up = tree_up(n);
		dom_node_unref(n);
		n = up;
	}
	return JS_FALSE;
}

/*
 * __vitaIsAncestor(a, n): whether a is n or one of its ancestors, true or
 * false, or undefined when either is not a node (VitaSurf). Node.contains
 * and the insertion checks climbed parentNode in JavaScript, a crossing
 * into C and a wrapper per ancestor; card-mod inserts its styles into
 * every card on every update, and that climb was a third of Home
 * Assistant's script time.
 */
static struct dom_node *anc_node(JSContext *ctx, jsthread *thread,
				 JSValueConst v)
{
	struct dom_node *n;
	JSValue global, d;
	bool same;

	if (!JS_IsObject(v)) {
		return NULL;
	}
	n = JS_GetOpaque(v, node_class_id);
	if (n != NULL) {
		return n;
	}
	/* the document object stands for the document node */
	global = JS_GetGlobalObject(ctx);
	d = JS_GetPropertyStr(ctx, global, "document");
	same = JS_IsObject(d) && JS_VALUE_GET_PTR(d) == JS_VALUE_GET_PTR(v);
	JS_FreeValue(ctx, d);
	JS_FreeValue(ctx, global);
	return same ? (struct dom_node *) thread_document(thread) : NULL;
}

static JSValue win_vita_is_ancestor(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *a, *n;
	unsigned depth = 0;

	(void)this_val;
	if (thread == NULL || argc < 2) {
		return JS_UNDEFINED;
	}
	a = anc_node(ctx, thread, argv[0]);
	n = anc_node(ctx, thread, argv[1]);
	if (a == NULL || n == NULL) {
		return JS_UNDEFINED;
	}
	dom_node_ref(n);
	while (n != NULL && depth++ < 100000) {
		struct dom_node *up = NULL;

		if (n == a) {
			dom_node_unref(n);
			return JS_TRUE;
		}
		if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR) {
			up = NULL;
		}
		dom_node_unref(n);
		n = up;
	}
	if (n != NULL) {
		dom_node_unref(n);
	}
	return JS_FALSE;
}

/* __vitaMOWatch(id, node, flags, filter): register one watch entry */
static JSValue win_vita_mo_watch(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct mo_watch *w;
	uint32_t id = 0, flags = 0, len = 0, i;

	(void)this_val;
	if (thread == NULL || argc < 3) return JS_UNDEFINED;
	node = JS_GetOpaque(argv[1], node_class_id);
	if (node == NULL) {
		/* the document object is not a node wrapper */
		JSValue global = JS_GetGlobalObject(ctx);
		JSValue d = JS_GetPropertyStr(ctx, global, "document");

		if (JS_IsObject(d) &&
		    JS_VALUE_GET_PTR(d) == JS_VALUE_GET_PTR(argv[1])) {
			node = (struct dom_node *) thread_document(thread);
		}
		JS_FreeValue(ctx, d);
		JS_FreeValue(ctx, global);
		if (node == NULL) {
			return JS_UNDEFINED;
		}
	}
	JS_ToUint32(ctx, &id, argv[0]);
	JS_ToUint32(ctx, &flags, argv[2]);
	if (thread->mo_n == thread->mo_alloc) {
		unsigned want = thread->mo_alloc ? thread->mo_alloc * 2 : 8;
		struct mo_watch *grown = realloc(thread->mo,
						 want * sizeof(*grown));
		if (grown == NULL) return JS_UNDEFINED;
		thread->mo = grown;
		thread->mo_alloc = want;
	}
	w = &thread->mo[thread->mo_n];
	memset(w, 0, sizeof(*w));
	w->id = id;
	w->flags = flags;
	w->node = node;
	dom_node_ref(node);
	if (argc > 3 && JS_IsArray(argv[3])) {
		JSValue l = JS_GetPropertyStr(ctx, argv[3], "length");

		JS_ToUint32(ctx, &len, l);
		JS_FreeValue(ctx, l);
		w->filter = calloc(len > 0 ? len : 1, sizeof(char *));
		if (w->filter == NULL) {
			/* no filter list: be told of every attribute */
			len = 0;
		}
		for (i = 0; i < len; i++) {
			JSValue v = JS_GetPropertyUint32(ctx, argv[3], i);
			const char *c = JS_ToCString(ctx, v);

			w->filter[w->n_filter++] = strdup(c != NULL ? c : "");
			if (c != NULL) JS_FreeCString(ctx, c);
			JS_FreeValue(ctx, v);
		}
	}
	thread->mo_n++;
	if (!mo_slot_add(thread, thread->mo_n - 1)) {
		/* not filed, so never found: drop it again */
		mo_watch_free(&thread->mo[--thread->mo_n]);
	}
	return JS_UNDEFINED;
}

/* __vitaMOUnwatch(id): drop one watch entry */
static JSValue win_vita_mo_unwatch(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	uint32_t id = 0;
	unsigned i;

	(void)this_val;
	if (thread == NULL || argc < 1) return JS_UNDEFINED;
	JS_ToUint32(ctx, &id, argv[0]);
	for (i = 0; i < thread->mo_n; i++) {
		unsigned last = thread->mo_n - 1;

		if (thread->mo[i].id != id) continue;
		mo_slot_relink(thread, i, MO_NONE, true);
		mo_watch_free(&thread->mo[i]);
		if (i != last) {
			/* the last watch moves into the hole */
			mo_slot_relink(thread, last, i, false);
			thread->mo[i] = thread->mo[last];
		}
		thread->mo_n--;
		break;
	}
	return JS_UNDEFINED;
}

static void notify_mutation_ns(JSContext *ctx, const char *kind,
			       struct dom_node *target,
			       JSValue a, JSValue b, JSValue extra)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue global, fn, matches = JS_UNDEFINED;

	if (thread == NULL || thread->watch_mutations == false ||
	    thread->closed) {
		JS_FreeValue(ctx, a);
		JS_FreeValue(ctx, b);
		JS_FreeValue(ctx, extra);
		return;
	}
	/* nobody wants it: nothing to tell JavaScript (VitaSurf) */
	{
		uint32_t k = mo_kind_flag(kind);
		const char *attr = NULL;
		bool wanted;

		if (k == MO_ATTRIBUTES && JS_IsString(a)) {
			attr = JS_ToCString(ctx, a);
		}
		wanted = mo_wanted(ctx, thread, k, target, attr, &matches);
		if (attr != NULL) JS_FreeCString(ctx, attr);
		if (!wanted) {
			vitasurf_js_mutations_skipped++;
			JS_FreeValue(ctx, a);
			JS_FreeValue(ctx, b);
			JS_FreeValue(ctx, extra);
			return;
		}
	}
	vitasurf_js_mutations_told++;
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaMutation");
	if (JS_IsFunction(ctx, fn)) {
		JSValue args[6], r;

		args[0] = JS_NewString(ctx, kind);
		args[1] = wrap_node(ctx, target);
		args[2] = a;
		args[3] = b;
		args[4] = extra;
		args[5] = matches;
		r = JS_Call(ctx, fn, global, 6, args);
		if (JS_IsException(r)) {
			qjs_absorb_or_rethrow(ctx);
		}
		JS_FreeValue(ctx, r);
		/*
		 * The record's values are this function's to release, as on
		 * the path that tells nobody (VitaSurf). They were kept, so
		 * every change an observer was told of leaked its name, old
		 * value and the arrays of added and removed nodes, and those
		 * held the nodes' wrappers: closing a Home Assistant
		 * dashboard left 65 MB of its script heap alive, and every
		 * later page close spent a second and a half collecting
		 * over it.
		 */
		JS_FreeValue(ctx, args[0]);
		JS_FreeValue(ctx, args[1]);
		JS_FreeValue(ctx, args[2]);
		JS_FreeValue(ctx, args[3]);
		JS_FreeValue(ctx, args[4]);
		JS_FreeValue(ctx, matches);
	} else {
		JS_FreeValue(ctx, matches);
		JS_FreeValue(ctx, a);
		JS_FreeValue(ctx, b);
		JS_FreeValue(ctx, extra);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
}

static void notify_mutation(JSContext *ctx, const char *kind,
			    struct dom_node *target, JSValue a, JSValue b)
{
	notify_mutation_ns(ctx, kind, target, a, b, JS_NULL);
}

/*
 * A node that moves leaves its old parent, and an observer watching
 * that parent has to see it go. Only the arrival was reported, so a
 * move looked like an addition out of nowhere.
 */
static void notify_left_parent(JSContext *ctx, struct dom_node *node,
			       struct dom_node *newparent)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *old = NULL;
	JSValue gone;

	if (thread == NULL || thread->watch_mutations == false || node == NULL) {
		return;
	}
	if (dom_node_get_parent_node(node, &old) != DOM_NO_ERR || old == NULL) {
		return;
	}
	/* a move within the same parent is a removal too, as in a
	 * browser, told while the node still sits where it was */
	gone = JS_NewArray(ctx);
	JS_SetPropertyUint32(ctx, gone, 0, wrap_node(ctx, node));
	notify_mutation(ctx, "childList", old, JS_NULL, gone);
	dom_node_unref(old);
}

/** The node's children as a JS array, for a before-and-after record. */
static JSValue children_snapshot(JSContext *ctx, struct dom_node *node)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue arr;
	struct dom_node *child = NULL;
	uint32_t i = 0;

	if (thread == NULL || thread->watch_mutations == false) {
		return JS_UNDEFINED;
	}
	arr = JS_NewArray(ctx);
	if (dom_node_get_first_child(node, &child) != DOM_NO_ERR) {
		return arr;
	}
	while (child != NULL) {
		struct dom_node *next = NULL;

		JS_SetPropertyUint32(ctx, arr, i++, wrap_node(ctx, child));
		dom_node_get_next_sibling(child, &next);
		dom_node_unref(child);
		child = next;
	}
	return arr;
}

/** Turn on mutation reporting; the prelude calls this from observe(). */
static JSValue win_vita_watch_mutations(JSContext *ctx, JSValueConst this_val,
					int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	if (thread != NULL && argc > 0) {
		thread->watch_mutations = JS_ToBool(ctx, argv[0]) == 1;
	}
	return JS_UNDEFINED;
}

static JSValue node_set_text_content(JSContext *ctx, JSValueConst this_val,
				     JSValueConst val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	/* textContent is a nullable string, so null and undefined both mean
	 * "no text", which empties the node rather than writing "null". */
	bool empty = JS_IsNull(val) || JS_IsUndefined(val);
	size_t len = 0;
	const char *s = empty ? NULL : JS_ToCStringLen(ctx, &len, val);
	dom_string *d;

	if (node == NULL) return JS_EXCEPTION;
	if (s != NULL && len == 0) empty = true;
	d = empty ? to_dom_string("") : to_dom_string_len(s, len);
	if (d != NULL) {
		dom_node_type type = DOM_ELEMENT_NODE;
		JSValue olddata = JS_NULL;

		JSValue before = target_snapshot(ctx, node);
		bool was_blank = true;

		dom_node_get_node_type(node, &type);
		if (type == DOM_TEXT_NODE || type == DOM_CDATA_SECTION_NODE) {
			dom_string *was = NULL;

			if (dom_characterdata_get_data(
				    (dom_characterdata *)node, &was) ==
			    DOM_NO_ERR && was != NULL) {
				was_blank = text_blank(dom_string_data(was),
					dom_string_byte_length(was));
				dom_string_unref(was);
			}
		}
		/* what the text said before, which a characterData record
		 * carries when the observer asked for it */
		if (type == DOM_TEXT_NODE || type == DOM_COMMENT_NODE ||
		    type == DOM_CDATA_SECTION_NODE) {
			jsthread *th = JS_GetContextOpaque(ctx);
			dom_string *was = NULL;

			if (th != NULL && th->watch_mutations &&
			    dom_characterdata_get_data((dom_characterdata *)node,
						       &was) == DOM_NO_ERR &&
			    was != NULL) {
				olddata = JS_NewStringLen(ctx,
					dom_string_data(was),
					dom_string_byte_length(was));
				dom_string_unref(was);
			}
		}
		/*
		 * libdom's generic setter empties the node and appends a
		 * text node as a child, and a text node cannot have one:
		 * textContent = x on one aborted the browser outright.
		 * Character data takes its value directly.
		 */
		if (type != DOM_TEXT_NODE && type != DOM_COMMENT_NODE &&
		    type != DOM_CDATA_SECTION_NODE) {
			mark_tree_dirty(ctx, "textContent", node, NULL, false);
		}
		if (type == DOM_TEXT_NODE || type == DOM_COMMENT_NODE ||
		    type == DOM_CDATA_SECTION_NODE) {
			dom_characterdata_set_data((dom_characterdata *)node, d);
		} else if (empty) {
			/* An empty string leaves the node with no children at
			 * all; libdom's setter would leave an empty text node
			 * behind, which childNodes and firstChild then see. */
			struct dom_node *child = NULL, *gone = NULL;

			while (dom_node_get_first_child(node, &child) ==
			       DOM_NO_ERR && child != NULL) {
				if (dom_node_remove_child(node, child,
							  &gone) != DOM_NO_ERR) {
					dom_node_unref(child);
					break;
				}
				if (gone != NULL) dom_node_unref(gone);
				dom_node_unref(child);
				child = NULL;
				gone = NULL;
			}
		} else {
			dom_node_set_text_content(node, d);
		}
		dom_string_unref(d);
		if (type == DOM_TEXT_NODE || type == DOM_CDATA_SECTION_NODE) {
			/* only the boxes around it, in place (VitaSurf) */
			mark_text_dirty(ctx, node, was_blank !=
					text_blank(s != NULL ? s : "",
						   s != NULL ? len : 0));
		} else if (type == DOM_COMMENT_NODE) {
			/* nothing drawn changes */
			vita_dom_gen++;
		}
		if (type == DOM_TEXT_NODE || type == DOM_COMMENT_NODE ||
		    type == DOM_CDATA_SECTION_NODE) {
			JS_FreeValue(ctx, before);
			notify_mutation(ctx, "characterData", node,
					JS_NULL, olddata);
			olddata = JS_NULL;
		} else {
			notify_mutation(ctx, "childList", node,
					target_snapshot(ctx, node), before);
		}
		if (!JS_IsNull(olddata)) JS_FreeValue(ctx, olddata);
	}
	if (s != NULL) JS_FreeCString(ctx, s);
	return ret_or_abort(ctx, JS_UNDEFINED);
}

static JSValue node_get_attr_prop(JSContext *ctx, JSValueConst this_val,
				  const char *name)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	dom_string *key = to_dom_string(name);
	dom_string *val = NULL;

	if (node == NULL || key == NULL) {
		if (key != NULL) dom_string_unref(key);
		return JS_NewString(ctx, "");
	}
	dom_element_get_attribute(node, key, &val);
	dom_string_unref(key);
	return str_result(ctx, val);
}

static JSValue node_get_id(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	return node_get_attr_prop(ctx, this_val, "id");
}

static JSValue node_get_class_name(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	return node_get_attr_prop(ctx, this_val, "class");
}

static JSValue node_set_attr_prop(JSContext *ctx, JSValueConst this_val,
				  const char *name, JSValueConst val)
{
	C_WHERE;
	vita_dom_gen++;
	struct dom_node *node = this_element(ctx, this_val);
	const char *s = JS_ToCString(ctx, val);
	dom_string *key = to_dom_string(name);
	dom_string *dv = to_dom_string(s != NULL ? s : "");

	if (node != NULL && key != NULL && dv != NULL) {
		dom_string *old = NULL;
		jsthread *th = JS_GetContextOpaque(ctx);
		bool same;

		dom_element_get_attribute(node, key, &old);
		same = old != NULL && dom_string_isequal(old, dv);
		dom_element_set_attribute(node, key, dv);
		if (!same) {
			attr_stamp_touch(node);
			mark_attr_dirty(ctx, node, key, old);
		}
		if (th == NULL || !th->watch_mutations) {
			if (old != NULL) dom_string_unref(old);
			old = NULL;
		}
		/* className and id are the same attribute write as
		 * setAttribute, and an observer watching class has to see
		 * one: this path reported nothing at all, so a component
		 * that sets className missed every change. */
		notify_mutation(ctx, "attributes", node,
				JS_NewString(ctx, name),
				old != NULL ?
				JS_NewStringLen(ctx, dom_string_data(old),
						dom_string_byte_length(old)) :
				JS_NULL);
		if (old != NULL) dom_string_unref(old);
	}
	if (key != NULL) dom_string_unref(key);
	if (dv != NULL) dom_string_unref(dv);
	if (s != NULL) JS_FreeCString(ctx, s);
	return ret_or_abort(ctx, JS_UNDEFINED);
}

static JSValue node_set_id(JSContext *ctx, JSValueConst this_val, JSValueConst v)
{
	C_WHERE;
	return node_set_attr_prop(ctx, this_val, "id", v);
}

static JSValue node_set_class_name(JSContext *ctx, JSValueConst this_val,
				   JSValueConst v)
{
	C_WHERE;
	return node_set_attr_prop(ctx, this_val, "class", v);
}

static JSValue node_get_parent(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	vitasurf_js_tree_reads++;
	{ uint64_t w0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *p = NULL;
	JSValue r;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_parent_node(node, &p);
	r = wrap_node(ctx, p);
	if (p != NULL) dom_node_unref(p);
	vitasurf_ms_js_tree_reads += (unsigned)(now_ms() - w0);
	return r;
	}

}

static JSValue node_get_first_child(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	vitasurf_js_tree_reads++;
	{ uint64_t w0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *c = NULL;
	JSValue r;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_first_child(node, &c);
	r = wrap_node(ctx, c);
	if (c != NULL) dom_node_unref(c);
	vitasurf_ms_js_tree_reads += (unsigned)(now_ms() - w0);
	return r;
	}

}

static JSValue node_get_next_sibling(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	vitasurf_js_tree_reads++;
	{ uint64_t w0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *c = NULL;
	JSValue r;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_next_sibling(node, &c);
	r = wrap_node(ctx, c);
	if (c != NULL) dom_node_unref(c);
	vitasurf_ms_js_tree_reads += (unsigned)(now_ms() - w0);
	return r;
	}

}

static JSValue node_get_last_child(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	vitasurf_js_tree_reads++;
	{ uint64_t w0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *c = NULL;
	JSValue r;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_last_child(node, &c);
	r = wrap_node(ctx, c);
	if (c != NULL) dom_node_unref(c);
	vitasurf_ms_js_tree_reads += (unsigned)(now_ms() - w0);
	return r;
	}

}

static JSValue node_get_previous_sibling(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	vitasurf_js_tree_reads++;
	{ uint64_t w0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *c = NULL;
	JSValue r;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_previous_sibling(node, &c);
	r = wrap_node(ctx, c);
	if (c != NULL) dom_node_unref(c);
	vitasurf_ms_js_tree_reads += (unsigned)(now_ms() - w0);
	return r;
	}

}

/*
 * libdom's NodeList is a query, not an array: item(i) walks from the
 * root counting matches until it reaches i, and length() walks the whole
 * thing, so reading a list of n nodes one item at a time costs n*n node
 * visits. Wikipedia's mobile page has seven thousand elements and jQuery
 * reaches for getElementsByTagName on every selector, and one such read
 * was minutes on the Vita. The lists are walked once here instead.
 */
static JSValue node_get_child_nodes(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *c = NULL;
	JSValue arr;
	uint32_t i = 0;

	uint64_t t0;

	if (node == NULL) return JS_EXCEPTION;
	/* rebuilt on every read, so count what that costs (VitaSurf) */
	vitasurf_js_childnodes++;
	t0 = now_ms();
	arr = JS_NewArray(ctx);
	if (dom_node_get_first_child(node, &c) != DOM_NO_ERR) {
		c = NULL;
	}
	while (c != NULL) {
		struct dom_node *next = NULL;

		JS_SetPropertyUint32(ctx, arr, i++, wrap_node(ctx, c));
		if (dom_node_get_next_sibling(c, &next) != DOM_NO_ERR) {
			next = NULL;
		}
		dom_node_unref(c);
		c = next;
	}
	vitasurf_js_childnodes_items += i;
	vitasurf_ms_js_childnodes += (unsigned)(now_ms() - t0);
	return arr;
}

static JSValue node_get_node_value(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_node_value(node, &s);
	if (s == NULL) return JS_NULL;
	return str_result(ctx, s);
}

/*
 * nodeValue = x on a text or comment node is the same as data = x; on
 * anything else it does nothing. There was no setter at all, so the
 * value went into a plain property that shadowed the getter and the
 * node kept its old text: Svelte 5 writes every text node this way,
 * and Immich's login page came up with no words on it.
 */
static JSValue node_set_node_value(JSContext *ctx, JSValueConst this_val,
				   JSValueConst val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_node_type type = DOM_ELEMENT_NODE;

	if (node == NULL) return JS_EXCEPTION;
	dom_node_get_node_type(node, &type);
	if (type == DOM_TEXT_NODE || type == DOM_COMMENT_NODE ||
	    type == DOM_CDATA_SECTION_NODE ||
	    type == DOM_PROCESSING_INSTRUCTION_NODE) {
		return node_set_text_content(ctx, this_val, val);
	}
	return JS_UNDEFINED;
}

/* --- node methods --- */

static JSValue node_get_attribute(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_attr_gets++;
	{ uint64_t g0 = now_ms();
	struct dom_node *node = this_element(ctx, this_val);
	const char *name;
	dom_string *key, *val = NULL;
	JSValue r;

	if (node == NULL || argc < 1) return JS_NULL;
	name = JS_ToCString(ctx, argv[0]);
	key = to_dom_string(name);
	if (key == NULL) {
		if (name) JS_FreeCString(ctx, name);
		return JS_NULL;
	}
	dom_element_get_attribute(node, key, &val);
	dom_string_unref(key);
	JS_FreeCString(ctx, name);
	if (val == NULL) {
		return JS_NULL;
	}
	r = JS_NewStringLen(ctx, dom_string_data(val), dom_string_byte_length(val));
	dom_string_unref(val);
	vitasurf_ms_js_attr_get_time += (unsigned)(now_ms() - g0);
	return r;
	}

}

/*
 * element.attributes, as an array of {name, value} with the item() and
 * getNamedItem() a NamedNodeMap answers to. Pages read it to copy an
 * element's attributes, and polyfills walk the name looking for a
 * descriptor, so its absence threw where they patch.
 */
static JSValue node_get_attributes(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	struct dom_namednodemap *map = NULL;
	JSValue arr = JS_NewArray(ctx);
	uint32_t len = 0, i, out = 0;

	if (node == NULL) {
		return arr;
	}
	if (dom_node_get_attributes(node, &map) != DOM_NO_ERR || map == NULL) {
		return arr;
	}
	dom_namednodemap_get_length(map, &len);
	vitasurf_js_attr_maps++;
	vitasurf_js_attr_map_items += len;
	for (i = 0; i < len; i++) {
		struct dom_node *attr = NULL;
		dom_string *name = NULL, *val = NULL, *ns = NULL;
		JSValue entry, jname;

		if (dom_namednodemap_item(map, i, &attr) != DOM_NO_ERR ||
		    attr == NULL) {
			continue;
		}
		dom_node_get_node_name(attr, &name);
		dom_node_get_node_value(attr, &val);
		dom_node_get_namespace(attr, &ns);
		entry = JS_NewObject(ctx);
		jname = name != NULL ?
			JS_NewStringLen(ctx, dom_string_data(name),
					dom_string_byte_length(name)) :
			JS_NewString(ctx, "");
		/* defined, not set: a fresh object has no setters to find,
		 * and Alpine asks for every element's attributes */
		JS_DefinePropertyValueStr(ctx, entry, "name",
					  JS_DupValue(ctx, jname), JS_PROP_C_W_E);
		JS_DefinePropertyValueStr(ctx, entry, "value",
				  val != NULL ?
				  JS_NewStringLen(ctx, dom_string_data(val),
						  dom_string_byte_length(val)) :
				  JS_NewString(ctx, ""), JS_PROP_C_W_E);
		JS_DefinePropertyValueStr(ctx, entry, "specified", JS_TRUE,
					  JS_PROP_C_W_E);
		if (ns == NULL) {
			/* An attribute in no namespace has no prefix and is
			 * its own local name: two libdom calls and a string
			 * spared on nearly every attribute of a page. */
			JS_DefinePropertyValueStr(ctx, entry, "namespace",
						  JS_NULL, JS_PROP_C_W_E);
			JS_DefinePropertyValueStr(ctx, entry, "localName",
						  jname, JS_PROP_C_W_E);
			JS_DefinePropertyValueStr(ctx, entry, "prefix",
						  JS_NULL, JS_PROP_C_W_E);
		} else {
			dom_string *local = NULL, *prefix = NULL;

			JS_FreeValue(ctx, jname);
			dom_node_get_local_name(attr, &local);
			dom_node_get_prefix(attr, &prefix);
			JS_DefinePropertyValueStr(ctx, entry, "namespace",
					  JS_NewStringLen(ctx, dom_string_data(ns),
							  dom_string_byte_length(ns)),
					  JS_PROP_C_W_E);
			JS_DefinePropertyValueStr(ctx, entry, "localName",
					  local != NULL ?
					  JS_NewStringLen(ctx, dom_string_data(local),
							  dom_string_byte_length(local)) :
					  JS_NULL, JS_PROP_C_W_E);
			JS_DefinePropertyValueStr(ctx, entry, "prefix",
					  prefix != NULL ?
					  JS_NewStringLen(ctx, dom_string_data(prefix),
							  dom_string_byte_length(prefix)) :
					  JS_NULL, JS_PROP_C_W_E);
			dom_string_unref(ns);
			if (local != NULL) dom_string_unref(local);
			if (prefix != NULL) dom_string_unref(prefix);
		}
		if (name != NULL) dom_string_unref(name);
		if (val != NULL) dom_string_unref(val);
		dom_node_unref(attr);
		JS_SetPropertyUint32(ctx, arr, out++, entry);
	}
	dom_namednodemap_unref(map);
	return arr;
}

static JSValue node_set_attribute(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_attr_sets++;
	{ uint64_t t0 = now_ms();
	struct dom_node *node = this_element(ctx, this_val);
	const char *name, *value;
	dom_string *key, *val;

	if (node == NULL || argc < 2) return JS_UNDEFINED;
	name = JS_ToCString(ctx, argv[0]);
	value = JS_ToCString(ctx, argv[1]);
	key = to_dom_string(name);
	val = to_dom_string(value != NULL ? value : "");
	if (node != NULL && key != NULL && val != NULL) {
		dom_string *old = NULL;
		jsthread *th = JS_GetContextOpaque(ctx);
		bool same;

		/*
		 * Writing the value an attribute already has changes
		 * nothing on screen, so it asks for no rebuild (VitaSurf).
		 * Observers still get a record, as the DOM says they do.
		 * Bubble Card, on Home Assistant, puts the same classes
		 * and icon back on every card each time any entity
		 * changes, and each of those rebuilt the page's layout,
		 * which on a dashboard takes the Vita a second.
		 */
		dom_element_get_attribute(node, key, &old);
		same = old != NULL && dom_string_isequal(old, val);
		dom_element_set_attribute(node, key, val);
		if (!same) {
			attr_stamp_touch(node);
			mark_attr_dirty(ctx, node, key, old);
		}
		if (th == NULL || !th->watch_mutations) {
			if (old != NULL) dom_string_unref(old);
			old = NULL;
		}
		if (name != NULL && (strcasecmp(name, "src") == 0 ||
				     strcasecmp(name, "srcset") == 0)) {
			img_src_sets++;
		}
		notify_mutation(ctx, "attributes", node,
				JS_NewString(ctx, name != NULL ? name : ""),
				old != NULL ?
				JS_NewStringLen(ctx, dom_string_data(old),
						dom_string_byte_length(old)) :
				JS_NULL);
		if (old != NULL) dom_string_unref(old);
	}
	if (key) dom_string_unref(key);
	if (val) dom_string_unref(val);
	if (name) JS_FreeCString(ctx, name);
	if (value) JS_FreeCString(ctx, value);
	vitasurf_ms_js_attr_time += (unsigned)(now_ms() - t0);
	return ret_or_abort(ctx, JS_UNDEFINED);
	}

}

static JSValue node_has_attribute(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	const char *name;
	dom_string *key;
	bool has = false;

	if (node == NULL || argc < 1) return JS_NewBool(ctx, false);
	name = JS_ToCString(ctx, argv[0]);
	key = to_dom_string(name);
	if (key != NULL) {
		dom_element_has_attribute(node, key, &has);
		dom_string_unref(key);
	}
	if (name) JS_FreeCString(ctx, name);
	return JS_NewBool(ctx, has);
}

static JSValue node_remove_attribute(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	const char *name;
	dom_string *key;

	if (node == NULL || argc < 1) return JS_UNDEFINED;
	name = JS_ToCString(ctx, argv[0]);
	key = to_dom_string(name);
	if (key != NULL) {
		dom_string *old = NULL;
		bool had = false;

		dom_element_has_attribute(node, key, &had);
		if (had) {
			dom_element_get_attribute(node, key, &old);
		}
		dom_element_remove_attribute(node, key);
		if (had) {
			attr_stamp_touch(node);
			mark_attr_dirty(ctx, node, key, old);
		}
		/* removing an attribute that was not there changes nothing,
		 * and nothing is what an observer should see */
		if (had) {
			notify_mutation(ctx, "attributes", node,
					JS_NewString(ctx, name != NULL ? name : ""),
					old != NULL ?
					JS_NewStringLen(ctx, dom_string_data(old),
							dom_string_byte_length(old)) :
					JS_NULL);
		}
		if (old != NULL) dom_string_unref(old);
		dom_string_unref(key);
	}
	if (name) JS_FreeCString(ctx, name);
	return ret_or_abort(ctx, JS_UNDEFINED);
}

/*
 * The namespaced half of the attribute interface. Without it every
 * setAttributeNS landed in the null namespace, so an SVG use element's
 * xlink:href and a document's xmlns were indistinguishable from any
 * other attribute, and removing one removed the wrong one.
 *
 * An empty namespace argument means the null namespace, which is what
 * the specification says and not what an empty dom_string would mean.
 */
static dom_string *ns_arg(JSContext *ctx, JSValueConst v, const char **held)
{
	const char *s;

	*held = NULL;
	if (JS_IsNull(v) || JS_IsUndefined(v)) {
		return NULL;
	}
	s = JS_ToCString(ctx, v);
	if (s == NULL) {
		return NULL;
	}
	if (s[0] == '\0') {
		JS_FreeCString(ctx, s);
		return NULL;
	}
	*held = s;
	return to_dom_string(s);
}

static JSValue node_get_attribute_ns(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	const char *nsheld = NULL, *local;
	dom_string *ns, *key, *val = NULL;
	JSValue r;

	if (node == NULL || argc < 2) return JS_NULL;
	ns = ns_arg(ctx, argv[0], &nsheld);
	local = JS_ToCString(ctx, argv[1]);
	key = to_dom_string(local);
	if (key != NULL) {
		dom_element_get_attribute_ns(node, ns, key, &val);
		dom_string_unref(key);
	}
	if (ns != NULL) dom_string_unref(ns);
	if (nsheld) JS_FreeCString(ctx, nsheld);
	if (local) JS_FreeCString(ctx, local);
	if (val == NULL) return JS_NULL;
	r = JS_NewStringLen(ctx, dom_string_data(val), dom_string_byte_length(val));
	dom_string_unref(val);
	return r;
}

static JSValue node_set_attribute_ns(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	const char *nsheld = NULL, *qname, *value;
	dom_string *ns, *key, *val;

	if (node == NULL || argc < 3) return JS_UNDEFINED;
	ns = ns_arg(ctx, argv[0], &nsheld);
	qname = JS_ToCString(ctx, argv[1]);
	value = JS_ToCString(ctx, argv[2]);
	key = to_dom_string(qname);
	val = to_dom_string(value != NULL ? value : "");
	if (key != NULL && val != NULL) {
		dom_string *old = NULL, *lk;
		const char *local = qname != NULL ? strchr(qname, ':') : NULL;

		local = local != NULL ? local + 1 : qname;
		lk = to_dom_string(local);
		if (lk != NULL) {
			dom_element_get_attribute_ns(node, ns, lk, &old);
			dom_string_unref(lk);
		}
		dom_element_set_attribute_ns(node, ns, key, val);
		/* the value it had changes nothing, as for setAttribute */
		if (old == NULL || !dom_string_isequal(old, val)) {
			attr_stamp_touch(node);
			mark_attr_ns_dirty(ctx, node, ns, local, old);
		}
		notify_mutation_ns(ctx, "attributes", node,
				   JS_NewString(ctx, local != NULL ? local : ""),
				   old != NULL ?
				   JS_NewStringLen(ctx, dom_string_data(old),
						   dom_string_byte_length(old)) :
				   JS_NULL,
				   nsheld != NULL ? JS_NewString(ctx, nsheld)
						  : JS_NULL);
		if (old != NULL) dom_string_unref(old);
	}
	if (key) dom_string_unref(key);
	if (val) dom_string_unref(val);
	if (ns != NULL) dom_string_unref(ns);
	if (nsheld) JS_FreeCString(ctx, nsheld);
	if (qname) JS_FreeCString(ctx, qname);
	if (value) JS_FreeCString(ctx, value);
	return ret_or_abort(ctx, JS_UNDEFINED);
}

static JSValue node_has_attribute_ns(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	const char *nsheld = NULL, *local;
	dom_string *ns, *key;
	bool has = false;

	if (node == NULL || argc < 2) return JS_NewBool(ctx, false);
	ns = ns_arg(ctx, argv[0], &nsheld);
	local = JS_ToCString(ctx, argv[1]);
	key = to_dom_string(local);
	if (key != NULL) {
		dom_element_has_attribute_ns(node, ns, key, &has);
		dom_string_unref(key);
	}
	if (ns != NULL) dom_string_unref(ns);
	if (nsheld) JS_FreeCString(ctx, nsheld);
	if (local) JS_FreeCString(ctx, local);
	return JS_NewBool(ctx, has);
}

static JSValue node_remove_attribute_ns(JSContext *ctx, JSValueConst this_val,
					int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_element(ctx, this_val);
	const char *nsheld = NULL, *local;
	dom_string *ns, *key;

	if (node == NULL || argc < 2) return JS_UNDEFINED;
	ns = ns_arg(ctx, argv[0], &nsheld);
	local = JS_ToCString(ctx, argv[1]);
	key = to_dom_string(local);
	if (key != NULL) {
		dom_string *old = NULL;
		bool had = false;

		dom_element_has_attribute_ns(node, ns, key, &had);
		dom_element_get_attribute_ns(node, ns, key, &old);
		dom_element_remove_attribute_ns(node, ns, key);
		attr_stamp_touch(node);
		if (had)
			mark_attr_ns_dirty(ctx, node, ns, local, old);
		if (had) {
			notify_mutation_ns(ctx, "attributes", node,
					   JS_NewString(ctx, local != NULL ? local : ""),
					   old != NULL ?
					   JS_NewStringLen(ctx, dom_string_data(old),
							   dom_string_byte_length(old)) :
					   JS_NULL,
					   nsheld != NULL ? JS_NewString(ctx, nsheld)
							  : JS_NULL);
		}
		if (old != NULL) dom_string_unref(old);
		dom_string_unref(key);
	}
	if (ns != NULL) dom_string_unref(ns);
	if (nsheld) JS_FreeCString(ctx, nsheld);
	if (local) JS_FreeCString(ctx, local);
	return ret_or_abort(ctx, JS_UNDEFINED);
}

/*
 * A whole document of its own, parsed from markup.
 *
 * DOMParser used to hand back a div with the markup inside it, so
 * documentElement, head, body and every document method were missing on
 * something a page had every reason to treat as a document -- and
 * createHTMLDocument had the same stub behind it. This parses into a
 * real libdom document with the same parser the browser uses for a
 * page, scripting off, and wraps the document node.
 */
/*
 * Make a node inside another document. libdom ties every node to the
 * document it was created in and refuses to insert one that belongs
 * somewhere else, so a document parsed by DOMParser needs its own
 * createElement rather than the page's.
 *
 * __vitaCreateIn(doc, kind, name): kind is the node type wanted.
 */
/* A doctype's publicId and systemId, which libdom holds on the node. */
static JSValue node_get_public_id(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;
	dom_node_type t = DOM_ELEMENT_NODE;

	if (node == NULL) return JS_UNDEFINED;
	if (dom_node_get_node_type(node, &t) != DOM_NO_ERR ||
	    t != DOM_DOCUMENT_TYPE_NODE) {
		return JS_UNDEFINED;
	}
	if (dom_document_type_get_public_id((dom_document_type *)node, &s) !=
	    DOM_NO_ERR || s == NULL) {
		return JS_NewString(ctx, "");
	}
	return str_result(ctx, s);
}

static JSValue node_get_system_id(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;
	dom_node_type t = DOM_ELEMENT_NODE;

	if (node == NULL) return JS_UNDEFINED;
	if (dom_node_get_node_type(node, &t) != DOM_NO_ERR ||
	    t != DOM_DOCUMENT_TYPE_NODE) {
		return JS_UNDEFINED;
	}
	if (dom_document_type_get_system_id((dom_document_type *)node, &s) !=
	    DOM_NO_ERR || s == NULL) {
		return JS_NewString(ctx, "");
	}
	return str_result(ctx, s);
}

/* A node's local name and prefix as libdom holds them, rather than
 * guessed from the tag name: an SVG clipPath keeps its capital P, and
 * an element made with a prefix keeps it. */
static JSValue node_get_local_name(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;

	if (node == NULL) return JS_UNDEFINED;
	if (dom_node_get_local_name(node, &s) != DOM_NO_ERR || s == NULL) {
		return JS_NULL;
	}
	return str_result(ctx, s);
}

static JSValue node_get_prefix(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;

	if (node == NULL) return JS_NULL;
	if (dom_node_get_prefix(node, &s) != DOM_NO_ERR || s == NULL) {
		return JS_NULL;
	}
	return str_result(ctx, s);
}

static JSValue node_get_namespace_uri(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	dom_string *s = NULL;

	if (node == NULL) return JS_NULL;
	if (dom_node_get_namespace(node, &s) != DOM_NO_ERR || s == NULL) {
		return JS_NULL;
	}
	return str_result(ctx, s);
}

static JSValue win_vita_create_in(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *host, *made = NULL;
	struct dom_document *doc;
	const char *name = NULL;
	dom_string *d = NULL;
	int kind = 1;
	JSValue r;

	if (argc < 2) return JS_NULL;
	host = JS_GetOpaque(argv[0], node_class_id);
	if (host == NULL) return JS_NULL;
	if (JS_ToInt32(ctx, &kind, argv[1]) != 0) return JS_NULL;
	if (argc > 2 && !JS_IsUndefined(argv[2]) && !JS_IsNull(argv[2])) {
		name = JS_ToCString(ctx, argv[2]);
	}
	d = to_dom_string(name != NULL ? name : "");
	/* the document a node belongs to, which for a document is itself */
	{
		dom_node_type t = DOM_ELEMENT_NODE;

		dom_node_get_node_type(host, &t);
		if (t == DOM_DOCUMENT_NODE) {
			doc = (struct dom_document *)host;
		} else if (dom_node_get_owner_document(host, &doc) !=
			   DOM_NO_ERR || doc == NULL) {
			if (d != NULL) dom_string_unref(d);
			if (name != NULL) JS_FreeCString(ctx, name);
			return JS_NULL;
		}
	}
	switch (kind) {
	case 1:
		if (d != NULL)
			dom_document_create_element(doc, d,
						    (struct dom_element **)&made);
		break;
	case 3:
		if (d != NULL)
			dom_document_create_text_node(doc, d,
						      (struct dom_text **)&made);
		break;
	case 8:
		if (d != NULL)
			dom_document_create_comment(doc, d,
						    (struct dom_comment **)&made);
		break;
	case 11:
		dom_document_create_document_fragment(doc,
			(struct dom_document_fragment **)&made);
		break;
	default:
		break;
	}
	if (d != NULL) dom_string_unref(d);
	if (name != NULL) JS_FreeCString(ctx, name);
	if (made == NULL) return JS_NULL;
	r = wrap_node(ctx, made);
	dom_node_unref(made);
	return r;
}

static JSValue win_vita_parse_document(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	C_WHERE;
	dom_hubbub_parser_params params;
	dom_hubbub_parser *parser = NULL;
	struct dom_document *doc = NULL;
	const char *html;
	size_t len = 0;
	dom_hubbub_error err;
	JSValue r;

	if (argc < 1) return JS_NULL;
	html = JS_ToCStringLen(ctx, &len, argv[0]);
	if (html == NULL) return JS_NULL;

	memset(&params, 0, sizeof(params));
	params.enc = "UTF-8";
	params.fix_enc = true;
	params.enable_script = false;
	params.msg = NULL;
	params.script = NULL;
	params.ctx = NULL;
	params.daf = NULL;

	err = dom_hubbub_parser_create(&params, &parser, &doc);
	if (err != DOM_HUBBUB_OK) {
		JS_FreeCString(ctx, html);
		return JS_NULL;
	}
	if (len > 0) {
		err = dom_hubbub_parser_parse_chunk(parser,
						    (const uint8_t *)html, len);
	}
	JS_FreeCString(ctx, html);
	if (err == DOM_HUBBUB_OK) {
		err = dom_hubbub_parser_completed(parser);
	}
	dom_hubbub_parser_destroy(parser);
	if (err != DOM_HUBBUB_OK && err != DOM_HUBBUB_HUBBUB_ERR) {
		if (doc != NULL) dom_node_unref(doc);
		return JS_NULL;
	}
	if (doc == NULL) return JS_NULL;
	r = wrap_node(ctx, (struct dom_node *)doc);
	/* wrap_node takes its own reference */
	dom_node_unref(doc);
	return r;
}

/*
 * What an insertion actually adds. Inserting a DocumentFragment inserts
 * its children and leaves the fragment empty, so a record naming the
 * fragment tells an observer nothing: take the children first.
 */
static JSValue inserted_nodes(JSContext *ctx, struct dom_node *child,
			      JSValueConst asgiven)
{
	dom_node_type t = DOM_ELEMENT_NODE;

	if (child != NULL &&
	    dom_node_get_node_type(child, &t) == DOM_NO_ERR &&
	    t == DOM_DOCUMENT_FRAGMENT_NODE) {
		return children_snapshot(ctx, child);
	}
	return JS_DupValue(ctx, asgiven);
}

static JSValue node_insert_before(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_dom_edits++;
	{ uint64_t t0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *child, *before = NULL, *ref = NULL;
	JSValue added;

	if (node == NULL || argc < 1) return JS_UNDEFINED;
	child = JS_GetOpaque(argv[0], node_class_id);
	if (child == NULL) return JS_UNDEFINED;
	mark_tree_dirty(ctx, "insertBefore", node, child, false);
	notify_left_parent(ctx, child, node);
	added = inserted_nodes(ctx, child, argv[0]);
	if (argc >= 2) {
		before = JS_GetOpaque(argv[1], node_class_id);
	}
	if (before == NULL) {
		if (dom_node_append_child(node, child, &ref) == DOM_NO_ERR &&
		    ref != NULL) {
			dom_node_unref(ref);
		}
	} else if (dom_node_insert_before(node, child, before, &ref) == DOM_NO_ERR &&
		   ref != NULL) {
		dom_node_unref(ref);
	}
	notify_mutation(ctx, "childList", node, added, JS_NULL);
	vitasurf_ms_js_edit_time += (unsigned)(now_ms() - t0);
	return ret_or_abort(ctx, JS_DupValue(ctx, argv[0]));
	}

}

static JSValue node_replace_child(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *child, *old, *ref = NULL;
	JSValue added;

	if (node == NULL || argc < 2) return JS_UNDEFINED;
	child = JS_GetOpaque(argv[0], node_class_id);
	old = JS_GetOpaque(argv[1], node_class_id);
	if (child == NULL || old == NULL) return JS_UNDEFINED;
	/* the child it replaces is taken out (VitaSurf): only the new one
	 * had been noted, and the old one's boxes stayed on the page */
	mark_tree_dirty(ctx, "replaceChild", node, old,
			subtree_has_slot(old));
	mark_tree_dirty(ctx, "replaceChild", node, child,
			subtree_has_slot(old));
	notify_left_parent(ctx, child, node);
	added = inserted_nodes(ctx, child, argv[0]);
	if (dom_node_replace_child(node, child, old, &ref) == DOM_NO_ERR &&
	    ref != NULL) {
		dom_node_unref(ref);
	}
	notify_mutation(ctx, "childList", node, added,
			JS_DupValue(ctx, argv[1]));
	return ret_or_abort(ctx, JS_DupValue(ctx, argv[1]));
}

static unsigned count_elements(struct dom_node *root);

/*
 * A clone that is worth a line of its own (VitaSurf). One cloneNode on
 * a GitHub load took 879 ms and nothing said what it copied, so a slow
 * one names the node and counts what came out of it: a single enormous
 * subtree and a clone that is slow per node look the same in a total.
 */
#define CLONE_SLOW_MS 50

static void clone_was_slow(struct dom_node *node, struct dom_node *copy,
			   bool deep, unsigned took)
{
	dom_string *name = NULL;

	if (dom_node_get_node_name(node, &name) != DOM_NO_ERR ||
	    name == NULL) {
		vita_log("qjs: a %s clone took %u ms for %u elements",
			 deep ? "deep" : "shallow", took,
			 count_elements(copy));
		return;
	}
	vita_log("qjs: a %s clone of <%s> took %u ms for %u elements",
		 deep ? "deep" : "shallow", dom_string_data(name), took,
		 count_elements(copy));
	dom_string_unref(name);
}

/*
 * The prelude says whether a selector it was asked to use came out of
 * its cache (VitaSurf), so the page report can put a number on the
 * parser a GitHub hydration job spent 7.8 seconds in.
 */
static JSValue win_vita_selector(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	int kind = 0, steps = 0;

	(void)this_val;
	if (argc >= 1) {
		JS_ToInt32(ctx, &kind, argv[0]);
	}
	if (argc >= 2) {
		JS_ToInt32(ctx, &steps, argv[1]);
	}
	/* 0 parsed, 1 from the cache, then one per API: the page
	 * report says which call a page leans on */
	switch (kind) {
	case 0: vitasurf_js_selector_compiles++; break;
	case 1:
		/* the prelude batches its cache hits: steps is how many */
		vitasurf_js_selector_hits += steps > 0 ? (unsigned int)steps : 1;
		break;
	case 2: vitasurf_js_sel_all++; break;
	case 3: vitasurf_js_sel_one++; break;
	case 4: vitasurf_js_sel_matches++; break;
	case 5:
		vitasurf_js_sel_closest++;
		if (steps > 0) {
			vitasurf_js_sel_closest_steps += (unsigned int)steps;
		}
		break;
	case 6:
		/* a selector the general path has now matched this often */
		if (argc >= 3) {
			const char *t = JS_ToCString(ctx, argv[2]);

			if (t != NULL) {
				vita_log("qjs: selector '%.120s' has taken "
					 "the general path %d times", t,
					 steps);
				JS_FreeCString(ctx, t);
			}
		}
		break;
	default: break;
	}
	return JS_UNDEFINED;
}

/** Whether a dom_string holds exactly len bytes of s. */
static bool dom_string_is(dom_string *d, const char *s, size_t len)
{
	return d != NULL && dom_string_byte_length(d) == len &&
		memcmp(dom_string_data(d), s, len) == 0;
}

/*
 * Whether element n is what a selector of one bare tag names: the name
 * in any ASCII case for an element in the HTML namespace or none, the
 * name exactly as written for any other -- the prelude's matchSimple.
 * local is n's local name, already fetched by the caller.
 */
static bool tag_is(struct dom_node *n, dom_string *local,
		   const char *tag, size_t tag_len)
{
	static const char html_ns[] = "http://www.w3.org/1999/xhtml";
	dom_string *ns = NULL, *name = NULL;
	bool html, hit;

	if (local == NULL || dom_string_byte_length(local) != tag_len ||
	    strncasecmp(dom_string_data(local), tag, tag_len) != 0) {
		return false;	/* the common case: a different name */
	}
	dom_node_get_namespace(n, &ns);
	html = ns == NULL || dom_string_is(ns, html_ns, sizeof(html_ns) - 1);
	if (ns != NULL) dom_string_unref(ns);
	if (html) {
		return true;
	}
	if (dom_element_get_tag_name(n, &name) != DOM_NO_ERR) {
		return false;
	}
	hit = dom_string_is(name, tag, tag_len);
	if (name != NULL) dom_string_unref(name);
	return hit;
}

/* A tag name's hash with ASCII folded to lower case; 0 is never one. */
static uint32_t tag_hash_lower(const char *p, size_t n)
{
	uint32_t h = 2166136261u;
	size_t i;

	for (i = 0; i < n; i++) {
		unsigned char c = (unsigned char) p[i];

		if (c >= 'A' && c <= 'Z') c = (unsigned char) (c + 32);
		h = (h ^ c) * 16777619u;
	}
	return h | 1u;
}

static void tags_free(jsthread *thread)
{
	if (thread->tags_root != NULL) dom_node_unref(thread->tags_root);
	thread->tags_root = NULL;
	free(thread->tags_set);
	thread->tags_set = NULL;
	thread->tags_cap = thread->tags_n = 0;
	thread->tags_built = false;
}

static bool tags_has(const jsthread *thread, uint32_t h)
{
	uint32_t mask = thread->tags_cap - 1, i;

	if (thread->tags_cap == 0) return false;
	for (i = h & mask; thread->tags_set[i] != 0; i = (i + 1) & mask) {
		if (thread->tags_set[i] == h) return true;
	}
	return false;
}

static bool tags_add(jsthread *thread, uint32_t h)
{
	uint32_t mask, i;

	if ((thread->tags_n + 1) * 2 > thread->tags_cap) {
		uint32_t cap = thread->tags_cap ? thread->tags_cap * 2 : 128;
		uint32_t *set = calloc(cap, sizeof(*set)), j;

		if (set == NULL) return false;
		for (j = 0; j < thread->tags_cap; j++) {
			uint32_t v = thread->tags_set[j];

			if (v == 0) continue;
			for (i = v & (cap - 1); set[i] != 0;
			     i = (i + 1) & (cap - 1)) {
			}
			set[i] = v;
		}
		free(thread->tags_set);
		thread->tags_set = set;
		thread->tags_cap = cap;
	}
	mask = thread->tags_cap - 1;
	for (i = h & mask; thread->tags_set[i] != 0; i = (i + 1) & mask) {
		if (thread->tags_set[i] == h) return true;
	}
	thread->tags_set[i] = h;
	thread->tags_n++;
	return true;
}

/* Every element name under root, root itself left out as a query
 * leaves it out. False if there was no memory for them. */
static bool tags_build(jsthread *thread, struct dom_node *root)
{
	struct dom_node *n = NULL;

	vitasurf_js_sel_tag_sets++;
	/* borrowed nodes and names: nothing here runs script */
	while ((n = dom_node_vita_next_element(root, n)) != NULL) {
		dom_string *local = dom_node_vita_local_name(n);

		vitasurf_js_sel_tag_set_visits++;
		if (local != NULL &&
		    !tags_add(thread, tag_hash_lower(dom_string_data(local),
					dom_string_byte_length(local)))) {
			return false;
		}
	}
	return true;
}

/*
 * Whether no element under root can have the name tag_hash_lower gave
 * tag_hash, so that a bare tag query of root finds nothing without
 * walking it (VitaSurf); see jsthread's tags_root. False means only
 * that the walk must decide.
 */
static bool tags_absent(jsthread *thread, struct dom_node *root,
			uint32_t tag_hash)
{
	if (thread->tags_root != root || thread->tags_gen != vita_tree_gen) {
		if (thread->tags_root != NULL) {
			dom_node_unref(thread->tags_root);
		}
		thread->tags_root = dom_node_ref(root);
		thread->tags_gen = vita_tree_gen;
		thread->tags_asks = 0;
		thread->tags_built = false;
		thread->tags_n = 0;
		if (thread->tags_set != NULL) {
			memset(thread->tags_set, 0,
			       thread->tags_cap * sizeof(*thread->tags_set));
		}
	}
	if (!thread->tags_built) {
		if (thread->tags_asks < 2) return false;
		if (!tags_build(thread, root)) {
			thread->tags_n = 0;
			if (thread->tags_set != NULL) {
				memset(thread->tags_set, 0, thread->tags_cap *
				       sizeof(*thread->tags_set));
			}
			return false;
		}
		thread->tags_built = true;
	}
	if (tags_has(thread, tag_hash)) return false;
	vitasurf_js_sel_tag_absent++;
	return true;
}

/*
 * A bare tag query of root walked and found nothing (VitaSurf). The tag
 * set answers only for names that are absent, so it is built once two
 * walks of the same element have come back empty while the tree kept
 * its shape: building it cost more than the walk it saves when the
 * name is there, as Home Assistant's every card asking the body for
 * the one <action-handler> is.
 */
static void tags_missed(jsthread *thread, struct dom_node *root)
{
	if (thread != NULL && thread->tags_root == root &&
	    thread->tags_gen == vita_tree_gen) {
		thread->tags_asks++;
	}
}

/*
 * __vitaTagQuery(node, tag, mode): a selector of one bare, ASCII tag
 * name, answered in C (VitaSurf). mode 0 is matches(), 1 querySelector,
 * 2 querySelectorAll. GitHub's lazy component loader asks each element
 * added to the page for every tag it may load -- element.matches(tag),
 * then element.querySelector(tag) -- 280,000 calls on one profile page,
 * and through the general selector path that was 20 s of a timer the
 * budget stopped. Returns undefined for anything that is not a node
 * wrapper (a document object), and the prelude takes its own path.
 */
static JSValue win_vita_tag_query(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *root, *n = NULL;
	const char *tag;
	size_t tag_len;
	int32_t mode = 0;
	JSValue out = JS_NULL;
	uint32_t out_n = 0, visits0;

	(void)this_val;
	if (argc < 3 || !JS_IsObject(argv[0])) {
		return JS_UNDEFINED;
	}
	root = JS_GetOpaque(argv[0], node_class_id);
	if (root == NULL) {
		return JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &mode, argv[2]);
	tag = JS_ToCStringLen(ctx, &tag_len, argv[1]);
	if (tag == NULL) {
		return JS_EXCEPTION;
	}
	vitasurf_js_sel_tag_fast++;
	if (mode == 0) {
		dom_node_type type = 0;
		dom_string *local = NULL;
		bool hit = false;

		vitasurf_js_sel_matches++;
		if (dom_node_get_node_type(root, &type) == DOM_NO_ERR &&
		    type == DOM_ELEMENT_NODE) {
			dom_node_get_local_name(root, &local);
			hit = tag_is(root, local, tag, tag_len);
			if (local != NULL) dom_string_unref(local);
		}
		JS_FreeCString(ctx, tag);
		return JS_NewBool(ctx, hit);
	}
	if (mode == 2) {
		vitasurf_js_sel_all++;
		out = JS_NewArray(ctx);
	} else {
		vitasurf_js_sel_one++;
	}
	{
		jsthread *thread = JS_GetContextOpaque(ctx);

		if (thread != NULL && tags_absent(thread, root,
				tag_hash_lower(tag, tag_len))) {
			JS_FreeCString(ctx, tag);
			return out;
		}
	}
	visits0 = vitasurf_js_sel_tag_visits;
	/* tree order, root itself not a candidate, the name compared
	 * interned inside libdom on borrowed nodes; see sel_native */
	{
		lwc_string *name = NULL;
		uint32_t seen = 0;

		if (lwc_intern_string(tag, tag_len, &name) == lwc_error_ok) {
			n = NULL;
			while ((n = dom_node_vita_find_tag(root, n, name,
							   &seen)) != NULL) {
				if (mode != 2) {
					out = wrap_node(ctx, n);
					break;
				}
				JS_SetPropertyUint32(ctx, out, out_n++,
						     wrap_node(ctx, n));
			}
			lwc_string_unref(name);
		}
		vitasurf_js_sel_tag_visits += seen;
		if (out_n == 0 && JS_IsNull(out) == (mode != 2)) {
			tags_missed(JS_GetContextOpaque(ctx), root);
		}
	}
	walk_cost_note(mode == 2 ? "querySelectorAll" : "querySelector",
		       tag, tag_len, vitasurf_js_sel_tag_visits - visits0,
		       walk_from_top(JS_GetContextOpaque(ctx), root));
	JS_FreeCString(ctx, tag);
	return out;
}

/*
 * __vitaClosestTag(node, tag, tagUpper): closest() for a selector that
 * is one bare tag name (VitaSurf). GitHub's component framework asks
 * closest(tagName) of every element it binds; in JavaScript that was a
 * wrapper and a matches() call per ancestor. The test is the prelude's
 * matchSimple: tagUpper for an element in the HTML namespace or none,
 * tag as written for any other.
 */
static JSValue win_vita_closest_tag(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	static const char html_ns[] = "http://www.w3.org/1999/xhtml";
	struct dom_node *n;
	const char *tag, *upper;
	size_t tag_len, upper_len;
	JSValue result = JS_NULL;
	unsigned int steps = 0;

	(void)this_val;
	if (argc < 3 || !JS_IsObject(argv[0])) {
		return JS_NULL;
	}
	n = JS_GetOpaque(argv[0], node_class_id);
	if (n == NULL) {
		return JS_NULL;
	}
	tag = JS_ToCStringLen(ctx, &tag_len, argv[1]);
	if (tag == NULL) {
		return JS_EXCEPTION;
	}
	upper = JS_ToCStringLen(ctx, &upper_len, argv[2]);
	if (upper == NULL) {
		JS_FreeCString(ctx, tag);
		return JS_EXCEPTION;
	}
	vitasurf_js_sel_closest++;
	vitasurf_js_sel_closest_native++;
	dom_node_ref(n);
	while (n != NULL) {
		dom_node_type type = 0;
		struct dom_node *up = NULL;

		if (dom_node_get_node_type(n, &type) != DOM_NO_ERR ||
		    type != DOM_ELEMENT_NODE) {
			break;
		}
		steps++;
		{
			dom_string *name = NULL, *ns = NULL;
			bool html, hit;

			dom_node_get_namespace(n, &ns);
			html = ns == NULL ||
				dom_string_is(ns, html_ns, sizeof(html_ns) - 1);
			if (dom_element_get_tag_name(n, &name) != DOM_NO_ERR) {
				name = NULL;
			}
			hit = html ? dom_string_is(name, upper, upper_len)
				: dom_string_is(name, tag, tag_len);
			if (name != NULL) dom_string_unref(name);
			if (ns != NULL) dom_string_unref(ns);
			if (hit) {
				result = wrap_node(ctx, n);
				break;
			}
		}
		if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR) {
			up = NULL;
		}
		dom_node_unref(n);
		n = up;
	}
	if (n != NULL) {
		dom_node_unref(n);
	}
	vitasurf_js_sel_closest_steps += steps;
	JS_FreeCString(ctx, upper);
	JS_FreeCString(ctx, tag);
	return result;
}

static JSValue node_clone_node(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_clones++;
	{ uint64_t y0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *copy = NULL;
	bool deep = false;
	JSValue r;

	if (node == NULL) return JS_NULL;
	if (argc >= 1) deep = JS_ToBool(ctx, argv[0]) > 0;
	if (dom_node_clone_node(node, deep, &copy) != DOM_NO_ERR || copy == NULL) {
		return JS_NULL;
	}
	r = wrap_node(ctx, copy);
	{
		unsigned took = (unsigned)(now_ms() - y0);

		if (took >= CLONE_SLOW_MS) {
			clone_was_slow(node, copy, deep, took);
		}
		vitasurf_ms_js_clones += took;
	}
	dom_node_unref(copy);
	return r;
	}

}

/*
 * getElementsByTagName for a name, walked inside libdom (VitaSurf): the
 * DOM's own rule, an HTML element's name in any ASCII case and any other
 * element's exactly, compared as interned strings, where the general
 * walk took a reference to every node and a copy of every name.
 * nytimes.com read the document's <base>, <link> and <template> elements
 * 550 times, 6 ms each. Undefined when the name could not be interned,
 * and the general walk answers.
 */
static JSValue tag_walk(JSContext *ctx, struct dom_node *root,
			const char *name, size_t len)
{
	lwc_string *tag = NULL;
	struct dom_node *n = NULL;
	uint32_t out_n = 0, seen = 0;
	JSValue out;

	if (lwc_intern_string(name, len, &tag) != lwc_error_ok) {
		return JS_UNDEFINED;
	}
	out = JS_NewArray(ctx);
	/* borrowed nodes: wrapping runs no script and changes nothing */
	while ((n = dom_node_vita_find_tag(root, n, tag, &seen)) != NULL) {
		JS_SetPropertyUint32(ctx, out, out_n++, wrap_node(ctx, n));
	}
	lwc_string_unref(tag);
	find_visits += seen;
	return out;
}

static JSValue node_get_elements_by_tag_name(JSContext *ctx, JSValueConst this_val,
					     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	const char *name;

	if (node == NULL || argc < 1) return JS_NewArray(ctx);
	name = JS_ToCString(ctx, argv[0]);
	if (name == NULL) return JS_NewArray(ctx);

	/* Walked, never read out of a libdom NodeList: see childNodes. A
	 * document fragment has no element vtable either way. */
	{
		struct find_key k;
		size_t i, len = strlen(name);
		JSValue out;

		memset(&k, 0, sizeof(k));
		out = JS_UNDEFINED;
		if (strcmp(name, "*") != 0) {
			k.tag = malloc(len + 1);
			if (k.tag == NULL) {
				JS_FreeCString(ctx, name);
				return JS_NewArray(ctx);
			}
			for (i = 0; i < len; i++) {
				k.tag[i] = (char)toupper((unsigned char)name[i]);
			}
			k.tag[len] = 0;
		}
		i = find_visits;
		if (k.tag != NULL) {
			out = tag_walk(ctx, node, name, len);
		}
		JS_FreeCString(ctx, name);
		len = i;
		if (JS_IsUndefined(out)) {
			out = find_in_subtree(ctx, node, &k, 1);
		}
		walk_cost_note("el.getElementsByTagName",
			       k.tag != NULL ? k.tag : "*",
			       strlen(k.tag != NULL ? k.tag : "*"),
			       find_visits - (uint32_t) len,
			       walk_from_top(JS_GetContextOpaque(ctx), node));
		free(k.tag);
		return out;
	}
}

/*
 * node.ownerDocument. It used to answer "the page" for every node, so a
 * node that came from DOMParser or createHTMLDocument claimed to belong
 * to a document it was not in. Anything that then built a fragment or an
 * element for it built one in the wrong document, and libdom refuses to
 * insert across documents, so the work vanished without an error: a
 * template parsed that way handed back empty content.
 *
 * The page's document is the plain object bound as the `document`
 * global, not a wrapped node, so that one is fetched by name to keep
 * node.ownerDocument === document true.
 */
static struct dom_document *thread_document(jsthread *thread);

static JSValue node_get_owner_document(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	struct dom_node *node = this_node(ctx, this_val);
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = NULL;
	JSValue r;

	if (node == NULL) return JS_NULL;
	if (dom_node_get_owner_document(node, &doc) != DOM_NO_ERR) {
		return JS_NULL;
	}
	if (doc == NULL) {
		/* a document node's own ownerDocument is null */
		return JS_NULL;
	}
	if (thread != NULL && doc == thread_document(thread)) {
		JSValue global = JS_GetGlobalObject(ctx);

		r = JS_GetPropertyStr(ctx, global, "document");
		JS_FreeValue(ctx, global);
	} else {
		r = wrap_node(ctx, (struct dom_node *)doc);
	}
	dom_node_unref(doc);
	return r;
}

static JSValue node_append_child(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_dom_edits++;
	{ uint64_t t0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *child, *ref = NULL;
	JSValue added;

	if (node == NULL || argc < 1) return JS_UNDEFINED;
	child = JS_GetOpaque(argv[0], node_class_id);
	if (child == NULL) return JS_UNDEFINED;
	mark_tree_dirty(ctx, "appendChild", node, child, false);
	notify_left_parent(ctx, child, node);
	added = inserted_nodes(ctx, child, argv[0]);
	if (dom_node_append_child(node, child, &ref) == DOM_NO_ERR && ref != NULL) {
		dom_node_unref(ref);
	}
	notify_mutation(ctx, "childList", node, added, JS_NULL);
	vitasurf_ms_js_edit_time += (unsigned)(now_ms() - t0);
	return ret_or_abort(ctx, JS_DupValue(ctx, argv[0]));
	}

}

static JSValue node_remove_child(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_dom_edits++;
	{ uint64_t t0 = now_ms();
	struct dom_node *node = this_node(ctx, this_val);
	struct dom_node *child, *ref = NULL;

	if (node == NULL || argc < 1) return JS_UNDEFINED;
	child = JS_GetOpaque(argv[0], node_class_id);
	if (child == NULL) return JS_UNDEFINED;
	/* a page's own root and doctype stay (VitaSurf): layout reads the
	 * page from its root. Any other document gives them up. */
	{
		dom_node_type ct = DOM_ELEMENT_NODE;
		jsthread *t;

		if (dom_node_get_node_type(child, &ct) == DOM_NO_ERR &&
		    (ct == DOM_ELEMENT_NODE || ct == DOM_DOCUMENT_TYPE_NODE)) {
			for (t = all_threads; t != NULL; t = t->all_next) {
				if ((struct dom_node *)thread_document(t) ==
				    node) {
					return JS_DupValue(ctx, argv[0]);
				}
			}
		}
	}
	mark_tree_dirty(ctx, "removeChild", node, child, false);
	if (dom_node_remove_child(node, child, &ref) == DOM_NO_ERR && ref != NULL) {
		dom_node_unref(ref);
	}
	notify_mutation(ctx, "childList", node,
			JS_NULL, JS_DupValue(ctx, argv[0]));
	vitasurf_ms_js_edit_time += (unsigned)(now_ms() - t0);
	return ret_or_abort(ctx, JS_DupValue(ctx, argv[0]));
	}

}

/* Take every child out of a node, or into another */
static void move_children(struct dom_node *from, struct dom_node *to)
{
	struct dom_node *child = NULL, *ref;

	for (;;) {
		child = NULL;
		dom_node_get_first_child(from, &child);
		if (child == NULL)
			break;
		ref = NULL;
		if (dom_node_remove_child(from, child, &ref) != DOM_NO_ERR) {
			dom_node_unref(child);
			break;
		}
		if (ref) dom_node_unref(ref);
		if (to != NULL) {
			ref = NULL;
			dom_node_append_child(to, child, &ref);
			if (ref) dom_node_unref(ref);
		}
		dom_node_unref(child);
	}
}

/**
 * Markup parsed as what goes inside an element, by the HTML standard's
 * fragment parsing algorithm, the element its context (VitaSurf): a tr's
 * is cells, a script's or a title's is text, an SVG element's is SVG, and
 * a <form> in a form's is no element. It had been parsed as a whole page's
 * body, with a case made for each of those but the rows and cells of a
 * table, whose tags were lost, and "<tr>" given to a tbody was its text.
 *
 * \param context  the element, or NULL or a fragment for a body's inside
 * \param doc      the document to make the nodes in
 * \param script   whether script runs in it: a noscript is text then
 * \return a fragment whose one child, an html element, holds what there
 *         was, a reference; or NULL
 */
static struct dom_document_fragment *parse_fragment(struct dom_node *context,
		struct dom_document *doc, const char *html, size_t len,
		bool script)
{
	static const char svg_ns[] = "http://www.w3.org/2000/svg";
	static const char math_ns[] = "http://www.w3.org/1998/Math/MathML";
	dom_hubbub_parser_params params;
	dom_hubbub_parser *parser = NULL;
	struct dom_document_fragment *fragment = NULL;
	struct dom_node *form = NULL;
	char name[64] = "div";
	bool ok;

	memset(&params, 0, sizeof(params));
	params.enc = "UTF-8";
	params.fix_enc = true;
	params.enable_script = script;
	params.context = name;
	params.context_ns = 'h';
	if (context != NULL && node_is_element(context)) {
		dom_string *ns = NULL, *local = NULL, *enc = NULL;
		dom_string *key;
		struct dom_node *up;

		dom_node_get_namespace(context, &ns);
		if (ns != NULL && dom_string_is(ns, svg_ns,
						sizeof(svg_ns) - 1)) {
			params.context_ns = 's';
		} else if (ns != NULL && dom_string_is(ns, math_ns,
						       sizeof(math_ns) - 1)) {
			params.context_ns = 'm';
			key = to_dom_string_len("encoding", 8);
			if (key != NULL) {
				dom_element_get_attribute(context, key, &enc);
				dom_string_unref(key);
			}
			if (enc != NULL) {
				const char *e = dom_string_data(enc);

				params.context_holds_html =
					strcasecmp(e, "text/html") == 0 ||
					strcasecmp(e,
						"application/xhtml+xml") == 0;
				dom_string_unref(enc);
			}
		}
		if (ns != NULL) dom_string_unref(ns);
		/* a name too long to hold is none the parser knows */
		dom_node_get_local_name(context, &local);
		if (!name_copy(local, name, sizeof(name), false))
			strcpy(name, "div");
		if (local != NULL) dom_string_unref(local);

		up = context;
		dom_node_ref(up);
		while (up != NULL && form == NULL) {
			struct dom_node *next = NULL;
			dom_html_element_type type;

			if (node_is_element(up) &&
			    dom_html_element_get_tag_type(up, &type) ==
					DOM_NO_ERR &&
			    type == DOM_HTML_ELEMENT_TYPE_FORM) {
				form = up;
				break;
			}
			dom_node_get_parent_node(up, &next);
			dom_node_unref(up);
			up = next;
		}
		params.context_form = form;
	}
	/* a template's contents are in a document without script */
	if (strcasecmp(name, "template") == 0 && params.context_ns == 'h')
		params.enable_script = false;
	/*
	 * Parse quietly (VitaSurf). The fragment parser is created on the
	 * page's own document, so every node it built raised two mutation
	 * events into NetSurf's default action -- image, style and script
	 * processing and the inline-handler hook -- for a subtree that is
	 * not in the page yet. 415 KB of GitHub's markup took 870 ms to
	 * parse that way. With the document quiet the nodes are marked
	 * instead, and when they are moved into the page, the insert of
	 * each top-level node settles what its descendants are owed, once.
	 */
	dom_document_quiet_mutations(doc, +1);
	ok = dom_hubbub_fragment_parser_create(&params, doc, &parser,
					       &fragment) == DOM_HUBBUB_OK &&
		(len == 0 || dom_hubbub_parser_parse_chunk(parser,
				(const uint8_t *)html, len) ==
				DOM_HUBBUB_OK) &&
		dom_hubbub_parser_completed(parser) == DOM_HUBBUB_OK;
	dom_document_quiet_mutations(doc, -1);
	if (parser != NULL) dom_hubbub_parser_destroy(parser);
	if (form != NULL) dom_node_unref(form);
	if (!ok && fragment != NULL) {
		dom_node_unref(fragment);
		fragment = NULL;
	}
	return fragment;
}

/* the document a node is in, or is: a reference, or NULL */
static struct dom_document *node_document(struct dom_node *node)
{
	struct dom_document *doc = NULL;
	dom_node_type type = DOM_NODE_TYPE_COUNT;

	if (dom_node_get_owner_document(node, &doc) != DOM_NO_ERR)
		return NULL;
	if (doc != NULL)
		return doc;
	/*
	 * libdom reports no owner document for a document node, which is
	 * what document.innerHTML would hand us. Parsing the fragment
	 * against a NULL document builds nodes with no owner, and libdom's
	 * mutation dispatch reads the owner without checking it.
	 */
	if (dom_node_get_node_type(node, &type) != DOM_NO_ERR ||
	    type != DOM_DOCUMENT_NODE)
		return NULL;
	dom_node_ref(node);
	return (struct dom_document *)node;
}

/* whether script runs in a document: the page's own */
static bool document_scripts(JSContext *ctx, const struct dom_document *doc)
{
	const jsthread *thread = JS_GetContextOpaque(ctx);

	return thread != NULL && thread->htmlc != NULL &&
		(const void *)thread->htmlc->document == (const void *)doc;
}

/* Replace the element's children with parsed HTML (innerHTML setter). */
static void set_inner_html(JSContext *ctx, struct dom_node *node,
			   const char *html, size_t len)
{
	struct dom_document *doc = node_document(node);
	struct dom_document_fragment *fragment;
	struct dom_node *root = NULL;
	uint64_t t_stage = now_ms();

	if (doc == NULL) {
		return;
	}
	fragment = len > 0 ? parse_fragment(node, doc, html, len,
			document_scripts(ctx, doc)) : NULL;
	vitasurf_ms_html_js_parse += (unsigned)(now_ms() - t_stage);
	if (fragment != NULL || len == 0) {
		t_stage = now_ms();
		move_children(node, NULL);
		vitasurf_ms_html_js_empty += (unsigned)(now_ms() - t_stage);
		t_stage = now_ms();
		if (fragment != NULL)
			dom_node_get_first_child(fragment, &root);
		if (root != NULL) {
			move_children(root, node);
			dom_node_unref(root);
		}
		vitasurf_ms_html_js_move += (unsigned)(now_ms() - t_stage);
	}
	if (fragment != NULL) dom_node_unref(fragment);
	dom_node_unref(doc);
}

/*
 * __vitaParseFragment(context, markup, document): a document fragment of
 * what the markup is inside the context element, or a body for null.
 */
static JSValue win_vita_parse_fragment(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	struct dom_node *context = NULL, *of = NULL, *root = NULL;
	struct dom_document_fragment *fragment;
	struct dom_document *doc;
	const char *html;
	size_t len = 0;
	JSValue r;

	C_WHERE;
	(void)this_val;
	if (argc < 3) return JS_NULL;
	if (JS_IsObject(argv[0])) {
		context = of = this_node(ctx, argv[0]);
		if (context == NULL) return JS_EXCEPTION;
	} else {
		of = this_node(ctx, argv[2]);
		if (of == NULL) return JS_EXCEPTION;
	}
	html = JS_ToCStringLen(ctx, &len, argv[1]);
	if (html == NULL) return JS_EXCEPTION;
	doc = node_document(of);
	if (doc == NULL) {
		JS_FreeCString(ctx, html);
		return JS_NULL;
	}
	vitasurf_js_html_sets++;
	vitasurf_js_html_bytes += (unsigned) len;
	fragment = parse_fragment(context, doc, html, len,
				  document_scripts(ctx, doc));
	JS_FreeCString(ctx, html);
	dom_node_unref(doc);
	if (fragment == NULL) return JS_NULL;
	dom_node_get_first_child(fragment, &root);
	if (root != NULL) {
		struct dom_node *gone = NULL;

		dom_node_remove_child(fragment, root, &gone);
		if (gone) dom_node_unref(gone);
		move_children(root, (struct dom_node *)fragment);
		dom_node_unref(root);
	}
	r = wrap_node(ctx, (struct dom_node *)fragment);
	dom_node_unref(fragment);
	return r;
}

/* Whether markup holds a <slot tag, in any case: each '<' found with
   memchr, where strcasestr compared at every byte: 2% of the
   instructions of Wikipedia's fundraising banner's text replacements,
   which set innerHTML 98 times, natively (VitaSurf). */
static bool markup_has_slot(const char *s, size_t len)
{
	const char *p = s, *end = s + len;

	while ((p = memchr(p, '<', (size_t)(end - p))) != NULL) {
		if (end - p >= 5 && strncasecmp(p + 1, "slot", 4) == 0)
			return true;
		p++;
	}
	return false;
}

static JSValue node_set_inner_html(JSContext *ctx, JSValueConst this_val,
				   JSValueConst val)
{
	C_WHERE;
	vitasurf_js_html_sets++;
	struct dom_node *node = this_node(ctx, this_val);
	size_t len = 0;
	const char *s;

	JSValue before;

	if (node == NULL) return JS_EXCEPTION;
	before = target_snapshot(ctx, node);
	/* innerHTML is [LegacyNullToEmptyString]: null empties the element
	 * rather than writing the four letters of "null" into it. */
	if (JS_IsNull(val)) {
		s = JS_ToCStringLen(ctx, &len, JS_NewString(ctx, ""));
	} else {
		s = JS_ToCStringLen(ctx, &len, val);
	}
	if (s != NULL) {
		vitasurf_js_html_bytes += (unsigned) len;
		mark_tree_dirty(ctx, "innerHTML", node, NULL,
				markup_has_slot(s, len));
		set_inner_html(ctx, node, s, len);
		JS_FreeCString(ctx, s);
		notify_mutation(ctx, "childList", node,
				target_snapshot(ctx, node), before);
		before = JS_UNDEFINED;
	}
	JS_FreeValue(ctx, before);
	return ret_or_abort(ctx, JS_UNDEFINED);
}

/*
 * The HTML fragment serialisation algorithm, in C (VitaSurf): innerHTML
 * and outerHTML had been written out by the prelude, a node at a time
 * through childNodes and an Attr object for every attribute, each text
 * escaped by three regular expressions; MediaWiki's code and an
 * analytics script on eBay read the markup of large subtrees, 10 s in
 * one of Wikipedia's timers in build 826's log. A template's contents
 * are its content fragment's, which the prelude keeps on its wrapper
 * (__content). Shadow roots are written out only by getHTML(), which
 * the prelude still does.
 */
struct ser_buf {
	char *p;
	size_t len, size;
	bool failed;
};

static void ser_put(struct ser_buf *b, const char *s, size_t n)
{
	if (b->failed || n == 0)
		return;
	if (b->len + n > b->size) {
		size_t ns = b->size ? b->size * 2 : 1024;
		char *np;

		while (ns < b->len + n)
			ns *= 2;
		np = realloc(b->p, ns);
		if (np == NULL) {
			b->failed = true;
			return;
		}
		b->p = np;
		b->size = ns;
	}
	memcpy(b->p + b->len, s, n);
	b->len += n;
}

#define SER_LIT(b, s) ser_put((b), (s), sizeof(s) - 1)

/* text escaped as the standard has it: & and no-break space always, <
   and > in text, " in an attribute value (and < and > there too, as
   Chrome writes them since the standard's 2025 change) */
static void ser_escape(struct ser_buf *b, dom_string *d, bool attr)
{
	const char *p, *run;
	size_t n, i;

	if (d == NULL)
		return;
	p = dom_string_data(d);
	n = dom_string_byte_length(d);
	run = p;
	for (i = 0; i < n; i++) {
		const char *rep = NULL;
		size_t skip = 1;
		unsigned char c = (unsigned char)p[i];

		if (c == '&')
			rep = "&amp;";
		else if (c == '<')
			rep = "&lt;";
		else if (c == '>')
			rep = "&gt;";
		else if (c == '"' && attr)
			rep = "&quot;";
		else if (c == 0xc2 && i + 1 < n &&
			 (unsigned char)p[i + 1] == 0xa0) {
			rep = "&nbsp;";
			skip = 2;
		}
		if (rep != NULL) {
			ser_put(b, run, (size_t)(p + i - run));
			ser_put(b, rep, strlen(rep));
			i += skip - 1;
			run = p + i + 1;
		}
	}
	ser_put(b, run, (size_t)(p + n - run));
}

static const char ser_html_ns[] = "http://www.w3.org/1999/xhtml";

/* an element the standard treats as HTML here: in its namespace, or
   made by createElement, which gives none in this libdom */
static bool ser_is_html(dom_string *ns)
{
	return ns == NULL ||
		dom_string_is(ns, ser_html_ns, sizeof(ser_html_ns) - 1);
}

static bool ser_name_in(const char *name, const char *const *list)
{
	for (; *list != NULL; list++)
		if (strcmp(name, *list) == 0)
			return true;
	return false;
}

static const char *const ser_void[] = { "area", "base", "basefont",
	"bgsound", "br", "col", "embed", "frame", "hr", "img", "input",
	"keygen", "link", "meta", "param", "source", "track", "wbr", NULL };
static const char *const ser_raw[] = { "style", "script", "xmp",
	"iframe", "noembed", "noframes", "plaintext", "noscript", NULL };

static bool ser_children(JSContext *ctx, struct ser_buf *b,
			 struct dom_node *parent, bool raw, int depth);

/* an attribute's serialised name, as the standard derives it */
static void ser_attr_name(struct ser_buf *b, struct dom_node *a)
{
	static const char xml_ns[] = "http://www.w3.org/XML/1998/namespace";
	static const char xmlns_ns[] = "http://www.w3.org/2000/xmlns/";
	static const char xlink_ns[] = "http://www.w3.org/1999/xlink";
	dom_string *ns = NULL, *local = NULL, *name = NULL;

	dom_node_get_namespace(a, &ns);
	if (ns == NULL) {
		dom_node_get_node_name(a, &name);
	} else {
		dom_node_get_local_name(a, &local);
		if (dom_string_is(ns, xml_ns, sizeof(xml_ns) - 1)) {
			SER_LIT(b, "xml:");
		} else if (dom_string_is(ns, xmlns_ns, sizeof(xmlns_ns) - 1)) {
			if (!(local != NULL && dom_string_is(local, "xmlns", 5)))
				SER_LIT(b, "xmlns:");
		} else if (dom_string_is(ns, xlink_ns, sizeof(xlink_ns) - 1)) {
			SER_LIT(b, "xlink:");
		} else {
			dom_node_get_node_name(a, &name);
		}
	}
	if (name != NULL) {
		ser_put(b, dom_string_data(name), dom_string_byte_length(name));
	} else if (local != NULL) {
		ser_put(b, dom_string_data(local), dom_string_byte_length(local));
	}
	if (name != NULL) dom_string_unref(name);
	if (local != NULL) dom_string_unref(local);
	if (ns != NULL) dom_string_unref(ns);
}

/* the node a template's contents are in: its content fragment, once the
   prelude has made one, else the template itself */
static struct dom_node *ser_template_content(JSContext *ctx,
					     struct dom_node *el)
{
	JSValue w = wrap_node(ctx, el), f = JS_UNDEFINED;
	struct dom_node *n = NULL;
	JSPropertyDescriptor desc;
	JSAtom at;
	int has;

	if (!JS_IsObject(w)) {
		JS_FreeValue(ctx, w);
		return NULL;
	}
	at = JS_NewAtom(ctx, "__content");
	has = JS_GetOwnProperty(ctx, &desc, w, at);
	JS_FreeAtom(ctx, at);
	if (has > 0) {
		f = desc.value;
		JS_FreeValue(ctx, desc.getter);
		JS_FreeValue(ctx, desc.setter);
		if (JS_IsObject(f))
			n = this_node(ctx, f);
		JS_FreeValue(ctx, f);
	} else if (has < 0) {
		JS_FreeValue(ctx, JS_GetException(ctx));
	}
	JS_FreeValue(ctx, w);
	return n;
}

/* one node, the element's tags with its contents between */
static bool ser_node(JSContext *ctx, struct ser_buf *b, struct dom_node *n,
		     bool raw, int depth)
{
	dom_node_type type;

	if (depth > 1500 || dom_node_get_node_type(n, &type) != DOM_NO_ERR)
		return false;
	switch (type) {
	case DOM_TEXT_NODE:
	case DOM_CDATA_SECTION_NODE: {
		dom_string *d = NULL;

		dom_characterdata_get_data((struct dom_characterdata *)n, &d);
		if (raw) {
			if (d != NULL)
				ser_put(b, dom_string_data(d),
					dom_string_byte_length(d));
		} else {
			ser_escape(b, d, false);
		}
		if (d != NULL) dom_string_unref(d);
		return true;
	}
	case DOM_COMMENT_NODE: {
		dom_string *d = NULL;

		dom_characterdata_get_data((struct dom_characterdata *)n, &d);
		SER_LIT(b, "<!--");
		if (d != NULL)
			ser_put(b, dom_string_data(d), dom_string_byte_length(d));
		SER_LIT(b, "-->");
		if (d != NULL) dom_string_unref(d);
		return true;
	}
	case DOM_PROCESSING_INSTRUCTION_NODE: {
		dom_string *t = NULL, *d = NULL;

		dom_node_get_node_name(n, &t);
		dom_node_get_node_value(n, &d);
		SER_LIT(b, "<?");
		if (t != NULL)
			ser_put(b, dom_string_data(t), dom_string_byte_length(t));
		SER_LIT(b, " ");
		if (d != NULL)
			ser_put(b, dom_string_data(d), dom_string_byte_length(d));
		SER_LIT(b, ">");
		if (t != NULL) dom_string_unref(t);
		if (d != NULL) dom_string_unref(d);
		return true;
	}
	case DOM_DOCUMENT_TYPE_NODE: {
		dom_string *t = NULL;

		dom_node_get_node_name(n, &t);
		SER_LIT(b, "<!DOCTYPE ");
		if (t != NULL)
			ser_put(b, dom_string_data(t), dom_string_byte_length(t));
		SER_LIT(b, ">");
		if (t != NULL) dom_string_unref(t);
		return true;
	}
	case DOM_ELEMENT_NODE:
		break;
	default:
		/* a document or fragment: its children */
		return ser_children(ctx, b, n, false, depth + 1);
	}
	{
		dom_string *ns = NULL, *local = NULL, *qname = NULL;
		struct dom_namednodemap *map = NULL;
		char name[64];
		bool html, ok = true, is_void = false, is_raw = false;
		bool is_template = false;
		uint32_t len = 0, i;
		const char *tag;
		size_t tag_len, k;

		dom_node_get_namespace(n, &ns);
		html = ser_is_html(ns);
		if (html || dom_string_is(ns, "http://www.w3.org/2000/svg", 26) ||
		    dom_string_is(ns, "http://www.w3.org/1998/Math/MathML", 34))
			dom_node_get_local_name(n, &qname);
		else
			dom_node_get_node_name(n, &qname);
		if (qname == NULL) {
			if (ns != NULL) dom_string_unref(ns);
			return false;
		}
		tag = dom_string_data(qname);
		tag_len = dom_string_byte_length(qname);
		/* an HTML name in lower case, as the parser gives it */
		name[0] = '\0';
		if (html && tag_len < sizeof(name)) {
			for (k = 0; k < tag_len; k++) {
				char c = tag[k];
				name[k] = (c >= 'A' && c <= 'Z') ?
					(char)(c + 32) : c;
			}
			name[tag_len] = '\0';
			tag = name;
			is_void = ser_name_in(name, ser_void);
			is_raw = ser_name_in(name, ser_raw);
			is_template = strcmp(name, "template") == 0;
		}
		SER_LIT(b, "<");
		ser_put(b, tag, tag_len);
		if (dom_node_get_attributes(n, &map) == DOM_NO_ERR &&
		    map != NULL) {
			dom_namednodemap_get_length(map, &len);
			for (i = 0; i < len; i++) {
				struct dom_node *a = NULL;
				dom_string *v = NULL;

				if (dom_namednodemap_item(map, i, &a) !=
				    DOM_NO_ERR || a == NULL)
					continue;
				SER_LIT(b, " ");
				ser_attr_name(b, a);
				SER_LIT(b, "=\"");
				dom_node_get_node_value(a, &v);
				ser_escape(b, v, true);
				SER_LIT(b, "\"");
				if (v != NULL) dom_string_unref(v);
				dom_node_unref(a);
			}
			dom_namednodemap_unref(map);
		}
		SER_LIT(b, ">");
		if (!is_void) {
			struct dom_node *c = is_template ?
				ser_template_content(ctx, n) : NULL;

			ok = ser_children(ctx, b, c != NULL ? c : n, is_raw,
					  depth + 1);
			SER_LIT(b, "</");
			ser_put(b, tag, tag_len);
			SER_LIT(b, ">");
		}
		dom_string_unref(qname);
		if (ns != NULL) dom_string_unref(ns);
		return ok;
	}
}

static bool ser_children(JSContext *ctx, struct ser_buf *b,
			 struct dom_node *parent, bool raw, int depth)
{
	struct dom_node *c = NULL, *next;
	bool ok = true;

	if (dom_node_get_first_child(parent, &c) != DOM_NO_ERR)
		return false;
	while (c != NULL && ok) {
		ok = ser_node(ctx, b, c, raw, depth);
		next = NULL;
		dom_node_get_next_sibling(c, &next);
		dom_node_unref(c);
		c = next;
	}
	if (c != NULL)
		dom_node_unref(c);
	return ok && !b->failed;
}

/*
 * __vitaSerialize(node, outer): the node's markup, or its children's,
 * as innerHTML and outerHTML give it; undefined where this cannot (a
 * tree too deep, or no memory), for the prelude's own serialiser.
 */
static JSValue win_vita_serialize(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node;
	struct ser_buf b = { NULL, 0, 0, false };
	bool ok, outer;
	JSValue r;

	(void)this_val;
	if (argc < 1 || !JS_IsObject(argv[0]))
		return JS_UNDEFINED;
	node = this_node(ctx, argv[0]);
	if (node == NULL)
		return JS_UNDEFINED;
	outer = argc > 1 && JS_ToBool(ctx, argv[1]);
	if (outer) {
		ok = ser_node(ctx, &b, node, false, 0);
	} else {
		bool raw = false;
		dom_node_type type;

		if (dom_node_get_node_type(node, &type) == DOM_NO_ERR &&
		    type == DOM_ELEMENT_NODE) {
			dom_string *ns = NULL, *local = NULL;
			char name[16];

			dom_node_get_namespace(node, &ns);
			if (ser_is_html(ns)) {
				dom_node_get_local_name(node, &local);
				if (name_copy(local, name, sizeof(name), false)) {
					size_t k;

					for (k = 0; name[k]; k++)
						if (name[k] >= 'A' && name[k] <= 'Z')
							name[k] += 32;
					raw = ser_name_in(name, ser_raw);
				}
				if (local != NULL) dom_string_unref(local);
			}
			if (ns != NULL) dom_string_unref(ns);
		}
		ok = ser_children(ctx, &b, node, raw, 0);
	}
	if (!ok || b.failed) {
		free(b.p);
		return JS_UNDEFINED;
	}
	r = JS_NewStringLen(ctx, b.p != NULL ? b.p : "", b.len);
	free(b.p);
	return r;
}

static JSValue node_get_inner_html(JSContext *ctx, JSValueConst this_val)
{
	JSValueConst arg[1];

	arg[0] = this_val;
	return win_vita_serialize(ctx, JS_UNDEFINED, 1, arg);
}

/* --- addEventListener --- */

static void listener_trampoline(struct dom_event *evt, void *pw);

static struct dom_document *thread_document(jsthread *thread)
{
	/* a worker has no document, though it shares its page's content */
	if (thread == NULL || thread->is_worker || thread->htmlc == NULL) {
		return NULL;
	}
	return thread->htmlc->document;
}

/*
 * The third argument of addEventListener and removeEventListener: a
 * boolean is the capture flag, an object carries capture and once.
 */
/*
 * The scroll-blocking event types. A listener for one of these added to
 * the window, the document, the root element or the body is passive
 * unless the page says otherwise, so preventDefault from inside it does
 * nothing -- which is what lets the page keep scrolling while the
 * listener runs.
 */
static bool scroll_blocking(const char *type)
{
	return type != NULL &&
		(strcmp(type, "touchstart") == 0 ||
		 strcmp(type, "touchmove") == 0 ||
		 strcmp(type, "wheel") == 0 ||
		 strcmp(type, "mousewheel") == 0);
}

static bool passive_by_default(JSContext *ctx, struct dom_node *node,
			       const char *type)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc;
	dom_node_type t = DOM_ELEMENT_NODE;
	dom_string *name = NULL;
	bool root = false;

	if (!scroll_blocking(type)) return false;
	if (node == NULL) return true;	/* the window */
	doc = thread_document(thread);
	if ((struct dom_node *)doc == node) return true;
	if (dom_node_get_node_type(node, &t) != DOM_NO_ERR ||
	    t != DOM_ELEMENT_NODE) {
		return false;
	}
	if (dom_node_get_node_name(node, &name) == DOM_NO_ERR && name != NULL) {
		const char *n = dom_string_data(name);
		size_t len = dom_string_byte_length(name);

		root = (len == 4 && strncasecmp(n, "HTML", 4) == 0) ||
		       (len == 4 && strncasecmp(n, "BODY", 4) == 0);
		dom_string_unref(name);
	}
	return root;
}

static void listener_options(JSContext *ctx, JSValueConst opts,
			     bool *capture, bool *once, bool *passive,
			     bool dflt)
{
	*capture = false;
	if (once != NULL) {
		*once = false;
	}
	if (passive != NULL) {
		*passive = dflt;
	}
	if (JS_IsUndefined(opts) || JS_IsNull(opts)) {
		return;
	}
	if (JS_IsObject(opts)) {
		JSValue v = JS_GetPropertyStr(ctx, opts, "capture");
		*capture = JS_ToBool(ctx, v) == 1;
		JS_FreeValue(ctx, v);
		if (once != NULL) {
			v = JS_GetPropertyStr(ctx, opts, "once");
			*once = JS_ToBool(ctx, v) == 1;
			JS_FreeValue(ctx, v);
		}
		if (passive != NULL) {
			v = JS_GetPropertyStr(ctx, opts, "passive");
			/* absent leaves the default; present decides */
			if (!JS_IsUndefined(v)) {
				*passive = JS_ToBool(ctx, v) == 1;
			}
			JS_FreeValue(ctx, v);
		}
		return;
	}
	*capture = JS_ToBool(ctx, opts) == 1;
}

/* Which chain of the index a node's listeners are on. */
static size_t listener_bucket(size_t size, const struct dom_node *node)
{
	uintptr_t h = (uintptr_t) node;

	h ^= h >> 12;
	h *= (uintptr_t) 0x9e3779b1u;
	h ^= h >> 15;

	return (size_t) h & (size - 1);
}

/*
 * Build or grow the index, threading every listener onto it again.
 *
 * Returns true when it did, which tells the caller its own listener is
 * already on a chain and must not be linked a second time -- doing that
 * makes a chain that points back into itself, and the scan never ends.
 */
static bool listener_hash_resize(jsthread *thread, size_t want)
{
	struct js_listener **fresh;
	struct js_listener *l;
	size_t size = thread->node_hash_size != 0 ?
			thread->node_hash_size * 2 : 64;

	while (size < want) {
		size *= 2;
	}
	fresh = calloc(size, sizeof(*fresh));
	if (fresh == NULL) {
		return false;	/* the old index, or none, still serves */
	}
	free(thread->node_hash);
	thread->node_hash = fresh;
	thread->node_hash_size = size;

	for (l = thread->listeners; l != NULL; l = l->next) {
		size_t b = listener_bucket(size, l->node);

		l->node_next = fresh[b];
		fresh[b] = l;
	}

	return true;
}

static void listener_hash_add(jsthread *thread, struct js_listener *l)
{
	size_t b;

	if (thread->node_hash_size == 0 ||
	    thread->listener_count > thread->node_hash_size * 4) {
		if (listener_hash_resize(thread,
					 thread->listener_count * 2 + 64)) {
			return;
		}
		if (thread->node_hash_size == 0) {
			return;	/* no index; the whole list is scanned */
		}
	}
	b = listener_bucket(thread->node_hash_size, l->node);
	l->node_next = thread->node_hash[b];
	thread->node_hash[b] = l;
}

static void listener_hash_remove(jsthread *thread, struct js_listener *l)
{
	struct js_listener **pp;
	size_t b;

	if (thread->node_hash_size == 0) {
		return;
	}
	b = listener_bucket(thread->node_hash_size, l->node);
	for (pp = &thread->node_hash[b]; *pp != NULL; pp = &(*pp)->node_next) {
		if (*pp == l) {
			*pp = l->node_next;
			break;
		}
	}
	l->node_next = NULL;
}

/** Whether l is the listener (type, func, capture) on node. */
static bool listener_matches(JSContext *ctx, struct js_listener *l,
			     struct dom_node *node, dom_string *type,
			     JSValueConst func, bool capture)
{
	return l->dead == false &&
		l->node == node &&
		l->capture == capture &&
		l->type != NULL &&
		dom_string_isequal(l->type, type) &&
		JS_IsStrictEqual(ctx, l->func, func);
}

/* Whether an event type is one of the DOM mutation events, which libdom
   dispatches for every edit and which almost no page listens for on the
   window: the ones named DOM..., less DOMContentLoaded. */
static bool type_is_mutation(dom_string *type)
{
	const char *d = dom_string_data(type);
	size_t len = dom_string_byte_length(type);

	return len > 3 && memcmp(d, "DOM", 3) == 0 &&
		!(len == 16 && memcmp(d, "DOMContentLoaded", 16) == 0);
}

/** Take l out of the thread's list, off the node, and free it. */
static void drop_listener(jsthread *thread, struct js_listener *l)
{
	struct js_listener **pp;

	if (l->node != NULL && l->type != NULL && l->dom_listener != NULL) {
		dom_event_target_remove_event_listener(l->node, l->type,
						       l->dom_listener,
						       l->capture);
	}
	for (pp = &thread->listeners; *pp != NULL; pp = &(*pp)->next) {
		if (*pp == l) {
			*pp = l->next;
			if (thread->listener_count > 0) {
				thread->listener_count--;
			}
			break;
		}
	}
	if (l->on_window) {
		for (pp = &thread->win_listeners; *pp != NULL;
		     pp = &(*pp)->win_next) {
			if (*pp == l) {
				*pp = l->win_next;
				break;
			}
		}
		if (l->type != NULL && type_is_mutation(l->type) &&
		    thread->win_mutation > 0) {
			thread->win_mutation--;
		}
	}
	listener_hash_remove(thread, l);
	if (l->dead && thread->dead_listeners > 0) {
		thread->dead_listeners--;
	}
	if (l->dom_listener != NULL) dom_event_listener_unref(l->dom_listener);
	if (l->type != NULL) dom_string_unref(l->type);
	if (l->node != NULL) dom_node_unref(l->node);
	JS_FreeValue(thread->ctx, l->func);
	free(l);
}

/*
 * Free the listeners marked inert during a dispatch. Only safe with no
 * dispatch running, which is why they were only marked.
 */
static void sweep_dead_listeners(jsthread *thread)
{
	struct js_listener *l, *next;

	if (thread->event_depth > 0 || thread->closed ||
	    thread->dead_listeners == 0) {
		return;
	}
	for (l = thread->listeners; l != NULL; l = next) {
		next = l->next;
		if (l->dead) {
			drop_listener(thread, l);
		}
	}
}

/** Register func as a listener for event type on node. */
static JSValue add_listener_to(JSContext *ctx, struct dom_node *node,
			       bool on_window, JSValueConst type_v,
			       JSValueConst func, JSValueConst opts);

/** Register func as a listener for event type on node. */
static JSValue add_listener(JSContext *ctx, struct dom_node *node,
			    JSValueConst type_v, JSValueConst func,
			    JSValueConst opts)
{
	return add_listener_to(ctx, node, false, type_v, func, opts);
}

static JSValue add_listener_to(JSContext *ctx, struct dom_node *node,
			       bool on_window, JSValueConst type_v,
			       JSValueConst func, JSValueConst opts)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *type;
	dom_string *type_dom;
	struct js_listener *l;
	struct dom_event_listener *dl = NULL;
	bool capture = false, once = false, passive = false;

	/* a function, or an object with handleEvent (VitaSurf): Lit binds
	 * every @event in its templates with the object form, and those
	 * were dropped, so no Lit component heard its own clicks */
	if ((node == NULL && !on_window) || thread == NULL ||
	    !(JS_IsFunction(ctx, func) || JS_IsObject(func))) {
		return JS_UNDEFINED;
	}
	sweep_dead_listeners(thread);
	type = JS_ToCString(ctx, type_v);
	listener_options(ctx, opts, &capture, &once, &passive,
			 passive_by_default(ctx, node, type));
	type_dom = to_dom_string(type);
	if (type_dom == NULL) {
		if (type) JS_FreeCString(ctx, type);
		return JS_UNDEFINED;
	}

	/*
	 * The same function added twice for the same type and phase is one
	 * listener, not two. Pages re-register on every render, and without
	 * this each one ran as many times as it had been added.
	 */
	if (thread->node_hash_size != 0) {
		l = thread->node_hash[listener_bucket(thread->node_hash_size,
						      node)];
		for (; l != NULL; l = l->node_next) {
			if (listener_matches(ctx, l, node, type_dom, func,
					     capture)) {
				dom_string_unref(type_dom);
				JS_FreeCString(ctx, type);
				return JS_UNDEFINED;
			}
		}
	} else {
		for (l = thread->listeners; l != NULL; l = l->next) {
			if (listener_matches(ctx, l, node, type_dom, func,
					     capture)) {
				dom_string_unref(type_dom);
				JS_FreeCString(ctx, type);
				return JS_UNDEFINED;
			}
		}
	}

	l = calloc(1, sizeof(*l));
	if (l == NULL) {
		dom_string_unref(type_dom);
		JS_FreeCString(ctx, type);
		return JS_UNDEFINED;
	}
	/* the window's listeners are run by window_hook, not libdom */
	if (!on_window &&
	    dom_event_listener_create(listener_trampoline, l, &dl) != DOM_NO_ERR) {
		free(l);
		dom_string_unref(type_dom);
		JS_FreeCString(ctx, type);
		return JS_UNDEFINED;
	}
	l->thread = thread;
	l->node = node;
	if (node != NULL) dom_node_ref(node);
	l->on_window = on_window;
	l->dom_listener = dl;
	l->func = JS_DupValue(ctx, func);
	l->type = dom_string_ref(type_dom);
	l->capture = capture;
	l->once = once;
	l->passive = passive;
	l->next = thread->listeners;
	thread->listeners = l;
	thread->listener_count++;
	if (on_window) {
		l->win_next = thread->win_listeners;
		thread->win_listeners = l;
		if (type_is_mutation(type_dom)) {
			thread->win_mutation++;
			/* libdom sends some of these only once asked */
			dom_event_vita_note_listener_type(type_dom);
		}
	}
	listener_hash_add(thread, l);

	if (!on_window) {
		dom_event_target_add_event_listener(node, type_dom, dl,
						    capture);
	}
	dom_string_unref(type_dom);
	JS_FreeCString(ctx, type);
	return JS_UNDEFINED;
}

/** removeEventListener: take off the one that matches, if it is there. */
static JSValue remove_listener_from(JSContext *ctx, struct dom_node *node,
				    bool on_window, JSValueConst type_v,
				    JSValueConst func, JSValueConst opts);

static JSValue remove_listener(JSContext *ctx, struct dom_node *node,
			       JSValueConst type_v, JSValueConst func,
			       JSValueConst opts)
{
	return remove_listener_from(ctx, node, false, type_v, func, opts);
}

static JSValue remove_listener_from(JSContext *ctx, struct dom_node *node,
				    bool on_window, JSValueConst type_v,
				    JSValueConst func, JSValueConst opts)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *type;
	dom_string *type_dom;
	struct js_listener *l;
	bool capture = false;

	if ((node == NULL && !on_window) || thread == NULL ||
	    !(JS_IsFunction(ctx, func) || JS_IsObject(func))) {
		return JS_UNDEFINED;
	}
	sweep_dead_listeners(thread);
	listener_options(ctx, opts, &capture, NULL, NULL, false);
	type = JS_ToCString(ctx, type_v);
	type_dom = to_dom_string(type);
	if (type_dom == NULL) {
		if (type) JS_FreeCString(ctx, type);
		return JS_UNDEFINED;
	}
	l = thread->node_hash_size != 0 ?
		thread->node_hash[listener_bucket(thread->node_hash_size,
						  node)] :
		thread->listeners;
	for (; l != NULL; l = thread->node_hash_size != 0 ?
			l->node_next : l->next) {
		if (listener_matches(ctx, l, node, type_dom, func, capture)) {
			/*
			 * A listener can remove itself from inside its own
			 * call, and libdom is walking the list it is in, so
			 * mark it and let the trampoline free it.
			 */
			if (thread->event_depth > 0) {
				l->dead = true;
				thread->dead_listeners++;
			} else {
				drop_listener(thread, l);
			}
			break;
		}
	}
	dom_string_unref(type_dom);
	JS_FreeCString(ctx, type);
	return JS_UNDEFINED;
}

static JSValue node_add_event_listener(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	C_WHERE;
	if (argc < 2) return JS_UNDEFINED;
	return add_listener(ctx, this_node(ctx, this_val), argv[0], argv[1],
			    argc > 2 ? argv[2] : JS_UNDEFINED);
}

static JSValue node_remove_event_listener(JSContext *ctx, JSValueConst this_val,
					  int argc, JSValueConst *argv)
{
	C_WHERE;
	if (argc < 2) return JS_UNDEFINED;
	return remove_listener(ctx, this_node(ctx, this_val), argv[0], argv[1],
			       argc > 2 ? argv[2] : JS_UNDEFINED);
}

/*
 * window and document listeners live on the document node: DOMContentLoaded
 * is dispatched there by NetSurf and load bubbles up to it from the body.
 */
/* ------------------------------------------------------------------------ */
/* Frames (VitaSurf)                                                        */

/*
 * An iframe's window runs its scripts in the runtime of the window at the
 * top of its tree (js_newthread), so script in a frame and in the page
 * around it can hold each other's objects. These hand prelude.js the raw
 * global objects; it decides what a page may see of them, by origin.
 */

static jsthread *content_thread(struct hlcache_handle *h)
{
	struct content *c;
	jsthread *t;

	if (h == NULL || content_get_type(h) != CONTENT_HTML) {
		return NULL;
	}
	c = hlcache_handle_get_content(h);
	if (c == NULL) {
		return NULL;
	}
	t = ((html_content *)c)->jsthread;
	if (t == NULL || t->closed || t->ctx == NULL) {
		return NULL;
	}
	return t;
}

/*
 * The thread of the page a window shows, while its scripts are running:
 * the page it is loading once that page has scripts, which is already so
 * when the page's load event fires, before it replaces the one shown.
 */
static jsthread *window_thread(struct browser_window *bw)
{
	jsthread *t;

	if (bw == NULL) {
		return NULL;
	}
	t = content_thread(bw->loading_content);
	return t != NULL ? t : content_thread(bw->current_content);
}

/*
 * A page's thread, its realm made now if it has none (VitaSurf): a page
 * gets one when something first needs it (html_script_realm), and
 * another realm reaching its window is such a thing. Only a page that
 * has committed, its first element parsed, is given one; until then
 * the window is the page it shows.
 */
static jsthread *content_thread_make(struct hlcache_handle *h)
{
	jsthread *t = content_thread(h);
	html_content *htmlc;

	if (t != NULL || h == NULL || content_get_type(h) != CONTENT_HTML) {
		return t;
	}
	htmlc = (html_content *)hlcache_handle_get_content(h);
	if (htmlc == NULL || htmlc->jsthread != NULL ||
	    !htmlc->realm_committed || !html_script_realm(htmlc)) {
		return NULL;
	}
	return content_thread(h);
}

/* window_thread, making the page's realm if it has none */
static jsthread *window_thread_make(struct browser_window *bw)
{
	jsthread *t;

	if (bw == NULL) {
		return NULL;
	}
	t = content_thread_make(bw->loading_content);
	return t != NULL ? t : content_thread_make(bw->current_content);
}

/*
 * The page a frame's iframe element is in (VitaSurf). Its parent window
 * can hold two pages while a new one loads over the one on screen, and
 * picking by window gave a frame of either page the other as its parent:
 * claude.ai's frames and the Cloudflare page loading over it held each
 * other's objects, and a closed page's 70 MB stayed in use.
 */
/* the page a handle holds, if it is HTML and its document is doc */
static bool content_has_document(struct hlcache_handle *h,
				 struct dom_document *doc)
{
	struct content *c;

	if (h == NULL || content_get_type(h) != CONTENT_HTML) {
		return false;
	}
	c = hlcache_handle_get_content(h);
	return c != NULL && ((html_content *)c)->document == doc;
}

static jsthread *frame_parent_lookup(struct browser_window *bw, bool make)
{
	struct dom_document *doc = NULL;
	jsthread *t = NULL;

	if (bw == NULL || bw->parent == NULL) {
		return NULL;
	}
	if (bw->frame_node != NULL &&
	    dom_node_get_owner_document(bw->frame_node, &doc) == DOM_NO_ERR &&
	    doc != NULL) {
		struct hlcache_handle *a = bw->parent->loading_content;
		struct hlcache_handle *b = bw->parent->current_content;

		if (content_has_document(a, doc)) {
			t = make ? content_thread_make(a) : content_thread(a);
		} else if (content_has_document(b, doc)) {
			t = make ? content_thread_make(b) : content_thread(b);
		}
		dom_node_unref(doc);
		/* the element's page is neither: it is going */
		return t;
	}
	return make ? window_thread_make(bw->parent) : window_thread(bw->parent);
}

static jsthread *frame_parent_thread(struct browser_window *bw)
{
	return frame_parent_lookup(bw, false);
}

/* the page around a frame, its realm made if it has none: what the
   frame's script reaches as parent, top or frameElement */
static jsthread *frame_parent_thread_make(struct browser_window *bw)
{
	return frame_parent_lookup(bw, true);
}

static JSValue window_global(struct browser_window *bw)
{
	jsthread *t = window_thread_make(bw);

	return t != NULL ? JS_GetGlobalObject(t->ctx) : JS_NULL;
}

static struct browser_window *thread_window(JSContext *ctx)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	return thread != NULL ? thread->win : NULL;
}

/* __vitaFrameGlobal(iframe): the global of the page an iframe shows */
static JSValue win_vita_frame_global(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	struct browser_window *bw = thread_window(ctx);
	struct dom_node *node;
	int i;

	C_WHERE;
	(void)this_val;
	if (argc < 1 || bw == NULL) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NULL;
	}
	for (i = 0; i < bw->iframe_count; i++) {
		if (bw->iframes[i]->frame_node == node) {
			return window_global(bw->iframes[i]);
		}
	}
	return JS_NULL;
}

static bool has_frame_window(struct browser_window *bw, struct dom_node *node)
{
	int i;

	for (i = 0; i < bw->iframe_count; i++) {
		if (bw->iframes[i] != NULL &&
		    bw->iframes[i]->frame_node == node) {
			return true;
		}
	}
	return false;
}

/*
 * __vitaFrameStart(iframe): the global of an iframe's page, making the
 * frame's window if layout has not yet (VitaSurf). A frame with no src
 * has its blank document, and so its global, on return; any other has
 * only begun to load and gives null until its page has scripts.
 */
static JSValue win_vita_frame_start(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct browser_window *bw = thread_window(ctx), *frame = NULL;
	struct dom_node *node;
	uint64_t t0;
	int before;

	C_WHERE;
	(void)this_val;
	if (argc < 1 || bw == NULL || thread == NULL) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NULL;
	}
	if (!has_frame_window(bw, node)) {
		struct browser_window *root = bw;

		while (root->parent != NULL) {
			root = root->parent;
		}
		/* each frame page is a realm: see the cap in frames.h */
		if (browser_window_frame_count(root) >=
		    BROWSER_WINDOW_FRAME_CAP) {
			if (!thread->frame_cap_said) {
				thread->frame_cap_said = true;
				vita_log("qjs: %d frames already; script gets a "
					 "stand-in for more",
					 BROWSER_WINDOW_FRAME_CAP);
			}
			return JS_NULL;
		}
	}
	t0 = now_ms();
	before = bw->iframe_count;
	if (browser_window_iframe_now(bw, node, &frame) != NSERROR_OK ||
	    frame == NULL) {
		return JS_NULL;
	}
	/* A frame's page is a whole realm with the prelude run in it: say
	 * what one cost, for the first few a page makes. Counting the
	 * runtime walks the heap, so not for every one. */
	{
		JSValue g = window_global(frame);

		if (bw->iframe_count > before && !JS_IsNull(g) &&
		    thread->frames_logged < 8) {
			thread->frames_logged++;
			vita_log("qjs: an iframe's blank page, made for script "
				 "in %u ms; runtime now %u KB",
				 (unsigned)(now_ms() - t0),
				 runtime_kb(thread->heap->rt));
		}
		return g;
	}
}

/*
 * __vitaDocBase(): the document's own base, the one it has without a
 * <base> element (VitaSurf): a srcdoc or blank frame document's is its
 * parent's, which the page's own URL cannot tell it, and any other's is
 * its address, for which this gives "" and the prelude reads location,
 * as pushState leaves it. NetSurf's base_url is no use here: a <base>
 * element overwrites it, and it kept the removed element's href.
 */
/*
 * __vitaDocWrite([text]): what document.write() wrote, parsed there and
 * then in front of what the parser has not read, when a script the parser
 * waits for is running; false when none is, and nothing is done. Without
 * the text it only says which.
 */
static JSValue win_vita_doc_write(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *text;
	size_t len;

	C_WHERE;
	(void)this_val;
	if (thread == NULL || thread->closed || thread->htmlc == NULL ||
	    !html_script_in_parser(thread->htmlc)) {
		return JS_FALSE;
	}
	if (argc > 0 && JS_IsString(argv[0])) {
		text = JS_ToCStringLen(ctx, &len, argv[0]);
		if (text == NULL) {
			return JS_EXCEPTION;
		}
		html_script_write(thread->htmlc, text, len);
		JS_FreeCString(ctx, text);
	}
	return JS_TRUE;
}

static JSValue win_vita_doc_base(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	if (thread == NULL || thread->htmlc == NULL ||
	    thread->htmlc->inherited_base == NULL) {
		return JS_NewString(ctx, "");
	}
	return JS_NewString(ctx, shown_url(nsurl_access(
		thread->htmlc->inherited_base)));
}

/*
 * Dedicated workers (VitaSurf). The most a page runs at once: each is a
 * realm with the prelude in it, like a frame's page.
 */
#define WORKER_CAP 4

/*
 * __vitaWorkerNew(): a new worker's global, or null when the page has as
 * many as it may, there is no room, or its prelude did not finish. The
 * prelude's Worker then turns it into a worker's global and runs the
 * script in it.
 */
static JSValue win_vita_worker_new(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	jsthread *owner = JS_GetContextOpaque(ctx), *w;
	unsigned int n = 0;
	uint64_t t0;

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	/* a worker making a worker is not supported */
	if (owner == NULL || owner->closed || owner->is_worker) {
		return JS_NULL;
	}
	for (w = owner->workers; w != NULL; w = w->worker_next) {
		if (!w->worker_closing) {
			n++;
		}
	}
	if (n >= WORKER_CAP) {
		vita_log("qjs: %u workers already; no more", n);
		return JS_NULL;
	}
	if (!realm_room("a worker")) {
		return JS_NULL;
	}
	t0 = now_ms();
	w = thread_make(owner->heap, owner->win, owner->htmlc, true);
	if (w == NULL) {
		return JS_NULL;
	}
	/* from here on it has no document */
	w->is_worker = true;
	w->owner = owner;
	w->ready_state = "complete";
	w->worker_next = owner->workers;
	owner->workers = w;
	vita_log("qjs: a worker's realm, made in %u ms; runtime now %u KB",
		 (unsigned)(now_ms() - t0), runtime_kb(owner->heap->rt));
	return JS_GetGlobalObject(w->ctx);
}

static void worker_unlink(jsthread *w)
{
	jsthread **pp;

	if (w->owner == NULL) {
		return;
	}
	for (pp = &w->owner->workers; *pp != NULL; pp = &(*pp)->worker_next) {
		if (*pp == w) {
			*pp = w->worker_next;
			break;
		}
	}
	w->owner = NULL;
	w->worker_next = NULL;
}

static void worker_close_cb(void *p)
{
	jsthread *w = p;

	worker_unlink(w);
	js_destroythread(w);
}

/*
 * __vitaWorkerClose(global): end the worker whose global this is, from
 * its page (terminate) or from itself (close). Its realm goes at the
 * next turn of the scheduler, not under the script calling this.
 */
static JSValue win_vita_worker_close(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	jsthread *me = JS_GetContextOpaque(ctx), *owner, *w;

	C_WHERE;
	(void)this_val;
	if (me == NULL || argc < 1 || !JS_IsObject(argv[0])) {
		return JS_UNDEFINED;
	}
	owner = me->is_worker ? me->owner : me;
	for (w = owner != NULL ? owner->workers : NULL; w != NULL;
	     w = w->worker_next) {
		JSValue g;
		bool same;

		if (w->worker_closing || w->closed) {
			continue;
		}
		g = JS_GetGlobalObject(w->ctx);
		same = JS_VALUE_GET_PTR(g) == JS_VALUE_GET_PTR(argv[0]);
		JS_FreeValue(ctx, g);
		if (same) {
			w->worker_closing = true;
			/* its timers stop now; the realm goes shortly */
			guit->misc->schedule(0, worker_close_cb, w);
			break;
		}
	}
	return JS_UNDEFINED;
}

struct sync_body {
	char *data;
	size_t len;
	size_t cap;
	bool over;
};

/* A script importScripts() waits for is at most this big. */
#define SYNC_FETCH_MAX (8u * 1024u * 1024u)

static size_t sync_write(char *p, size_t size, size_t n, void *ud)
{
	struct sync_body *b = ud;
	size_t len = size * n;

	if (b->len + len > SYNC_FETCH_MAX) {
		b->over = true;
		return 0;
	}
	if (b->len + len + 1 > b->cap) {
		size_t cap = b->cap != 0 ? b->cap : 16384;
		char *d;

		while (cap < b->len + len + 1) {
			cap *= 2;
		}
		d = realloc(b->data, cap);
		if (d == NULL) {
			return 0;
		}
		b->data = d;
		b->cap = cap;
	}
	memcpy(b->data + b->len, p, len);
	b->len += len;
	b->data[b->len] = '\0';
	return len;
}

/*
 * __vitaFetchSync(url): [status, text] for a worker's importScripts(),
 * or null if it could not be fetched. importScripts() is synchronous and
 * NetSurf's fetches are not, so this is the one fetch that blocks: the
 * whole browser waits for it, as a worker thread would in a browser. It
 * starts from the same curl handle every fetch does.
 */
static JSValue win_vita_fetch_sync(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct sync_body body = { NULL, 0, 0, false };
	const char *url;
	CURL *c;
	CURLcode rc;
	long status = 0;
	uint64_t t0;
	JSValue r = JS_NULL;

	C_WHERE;
	(void)this_val;
	if (argc < 1 || thread == NULL) {
		return JS_NULL;
	}
	url = JS_ToCString(ctx, argv[0]);
	if (url == NULL) {
		return JS_EXCEPTION;
	}
	c = fetch_curl_blank_dup();
	if (c == NULL) {
		c = curl_easy_init();
	}
	if (c == NULL) {
		JS_FreeCString(ctx, url);
		return JS_NULL;
	}
	t0 = now_ms();
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(c, CURLOPT_USERAGENT, user_agent_string());
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, sync_write);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
	curl_easy_setopt(c, CURLOPT_PRIVATE, NULL);
	curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, NULL);
	curl_easy_setopt(c, CURLOPT_PROGRESSFUNCTION, NULL);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 1L);
	rc = curl_easy_perform(c);
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
	curl_easy_cleanup(c);
	vita_log("qjs: a worker's script waited %u ms for %u KB (%s, "
		 "status %d)",
		 (unsigned)(now_ms() - t0), (unsigned)(body.len / 1024),
		 rc == CURLE_OK ? "ok" : curl_easy_strerror(rc), (int)status);
	if (rc == CURLE_OK && !body.over) {
		/* a file: URL has no status; it read, so it is there */
		if (status == 0) {
			status = 200;
		}
		r = JS_NewArray(ctx);
		JS_SetPropertyUint32(ctx, r, 0, JS_NewInt32(ctx, (int32_t)status));
		JS_SetPropertyUint32(ctx, r, 1, JS_NewStringLen(ctx,
			body.data != NULL ? body.data : "", body.len));
	}
	free(body.data);
	JS_FreeCString(ctx, url);
	return r;
}

/* __vitaParentGlobal(): the global of the page around this frame */
static JSValue win_vita_parent_global(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	struct browser_window *bw = thread_window(ctx);

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	{
		jsthread *t = frame_parent_thread_make(bw);

		return t != NULL ? JS_GetGlobalObject(t->ctx) : JS_NULL;
	}
}

/* __vitaTopGlobal(): the global of the page at the top of the tree */
static JSValue win_vita_top_global(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	struct browser_window *bw = thread_window(ctx);

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	if (bw == NULL || bw->parent == NULL) {
		return JS_NULL;
	}
	{
		jsthread *t = NULL;

		/* page by page up the iframe elements, as parent does */
		while (bw->parent != NULL) {
			t = frame_parent_thread_make(bw);
			bw = bw->parent;
		}
		return t != NULL ? JS_GetGlobalObject(t->ctx) : JS_NULL;
	}
}

/*
 * __vitaFrameOf(global): the iframe element in this page whose frame
 * shows that global's page, or null (VitaSurf). A frame's window is one
 * object for as long as the frame lives, whatever page it shows, as a
 * browser's WindowProxy is; the prelude keys it by this element. It was
 * keyed by the page's global, so the window a page kept from the frame's
 * blank start was not the one its later messages came from.
 */
static JSValue win_vita_frame_of(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	jsthread *t;
	void *want;

	C_WHERE;
	(void)this_val;
	if (argc < 1 || thread == NULL || !JS_IsObject(argv[0])) {
		return JS_NULL;
	}
	want = JS_VALUE_GET_PTR(argv[0]);
	for (t = all_threads; t != NULL; t = t->all_next) {
		JSValue g;
		bool same;

		if (t->closed || t->ctx == NULL || t->win == NULL) {
			continue;
		}
		g = JS_GetGlobalObject(t->ctx);
		same = JS_VALUE_GET_PTR(g) == want;
		JS_FreeValue(ctx, g);
		if (!same) {
			continue;
		}
		if (t->win->parent == NULL || t->win->frame_node == NULL ||
		    frame_parent_thread(t->win) != thread) {
			return JS_NULL;
		}
		return wrap_node(ctx, t->win->frame_node);
	}
	return JS_NULL;
}

/*
 * __vitaLayoutState(): [whether a layout is still to catch up with the
 * document, how many layout passes there have been] (VitaSurf). The
 * IntersectionObserver reports after layout, as a browser's does in its
 * rendering update, and looks again when a pass has run.
 */
static JSValue win_vita_layout_state(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue arr;
	bool pending;

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	/* or its boxes are still being built a few elements at a time,
	 * with some of the document yet to have any (VitaSurf): a
	 * ResizeObserver read an element as having none, 0x0, and then
	 * reported its real size as a resize */
	pending = thread == NULL || thread->htmlc == NULL ||
		  thread->htmlc->layout == NULL || thread->dom_dirty ||
		  thread->htmlc->box_conversion_context != NULL;
	arr = JS_NewArray(ctx);
	JS_SetPropertyUint32(ctx, arr, 0, JS_NewBool(ctx, pending));
	JS_SetPropertyUint32(ctx, arr, 1,
			     JS_NewUint32(ctx, vitasurf_layout_runs));
	return arr;
}

/* __vitaFrameElement(): this frame's iframe element, in the parent page */
static JSValue win_vita_frame_element(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	struct browser_window *bw = thread_window(ctx);
	jsthread *t;

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	if (bw == NULL || bw->parent == NULL || bw->frame_node == NULL) {
		return JS_NULL;
	}
	t = frame_parent_thread_make(bw);
	return t != NULL ? wrap_node(t->ctx, bw->frame_node) : JS_NULL;
}

/*
 * __vitaEntryGlobal(): the global of the page whose script was entered
 * from outside, which for a message is the window that sent it.
 */
static JSValue win_vita_entry_global(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	jsthread *entry;

	C_WHERE;
	(void)this_val;
	(void)argc;
	(void)argv;
	if (thread == NULL) {
		return JS_NULL;
	}
	entry = thread->heap->interrupt_thread;
	if (entry == NULL || entry->closed || entry->ctx == NULL) {
		entry = thread;
	}
	return JS_GetGlobalObject(entry->ctx);
}

/*
 * Whether libcss holds a supports condition, for CSS.supports()
 * (VitaSurf). It was a stub that said no to everything, even to
 * "color: red", which is how a page decides this browser cannot run it.
 */
static JSValue win_vita_css_supports(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	const char *text;
	size_t len = 0;
	bool yes = false;

	(void)this_val;
	if (argc < 1) {
		return JS_FALSE;
	}
	text = JS_ToCStringLen(ctx, &len, argv[0]);
	if (text == NULL) {
		return JS_EXCEPTION;
	}
	if (css_supports(text, len, &yes) != CSS_OK) {
		yes = false;
	}
	JS_FreeCString(ctx, text);
	return JS_NewBool(ctx, yes);
}

/* The same encoding, reachable from the prelude as a global. */
static JSValue win_vita_encoding(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *enc = NULL;

	(void)this_val; (void)argc; (void)argv;
	if (thread != NULL && thread->htmlc != NULL) {
		enc = thread->htmlc->encoding;
	}
	return enc != NULL ? JS_NewString(ctx, enc) : JS_NULL;
}

static JSValue doc_get_ready_state(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	return JS_NewString(ctx, (thread != NULL && thread->ready_state != NULL)
			    ? thread->ready_state : "loading");
}

static JSValue doc_add_event_listener(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	if (argc < 2) return JS_UNDEFINED;
	return add_listener(ctx, (struct dom_node *)thread_document(thread),
			    argv[0], argv[1],
			    argc > 2 ? argv[2] : JS_UNDEFINED);
}

/* The matching remove for the document's and window's listeners. */
static JSValue doc_remove_event_listener(JSContext *ctx, JSValueConst this_val,
					 int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	if (argc < 2) return JS_UNDEFINED;
	return remove_listener(ctx, (struct dom_node *)thread_document(thread),
			       argv[0], argv[1],
			       argc > 2 ? argv[2] : JS_UNDEFINED);
}

/*
 * The window's listeners (VitaSurf). They lived on the document node, so
 * the window's bubbling listeners ran among the document's in the order
 * they were added -- before a document listener that could stop the
 * event -- and a window's own event reached document listeners too.
 */
static JSValue win_add_event_listener(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)this_val;
	if (argc < 2) return JS_UNDEFINED;
	return add_listener_to(ctx, NULL, true, argv[0], argv[1],
			       argc > 2 ? argv[2] : JS_UNDEFINED);
}

static JSValue win_remove_event_listener(JSContext *ctx,
					 JSValueConst this_val,
					 int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)this_val;
	if (argc < 2) return JS_UNDEFINED;
	return remove_listener_from(ctx, NULL, true, argv[0], argv[1],
				    argc > 2 ? argv[2] : JS_UNDEFINED);
}

static JSValue noop(JSContext *ctx, JSValueConst this_val,
		    int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)ctx; (void)this_val; (void)argc; (void)argv;
	return JS_UNDEFINED;
}

/* --- node property and method table --- */

static const JSCFunctionListEntry node_proto[] = {
	JS_CGETSET_DEF("nodeName", node_get_node_name, NULL),
	JS_CGETSET_DEF("tagName", node_get_tag_name, NULL),
	JS_CGETSET_DEF("nodeType", node_get_node_type, NULL),
	JS_CGETSET_DEF("ownerDocument", node_get_owner_document, NULL),
	JS_CGETSET_DEF("textContent", node_get_text_content, node_set_text_content),
	JS_CGETSET_DEF("innerHTML", node_get_inner_html, node_set_inner_html),
	JS_CGETSET_DEF("id", node_get_id, node_set_id),
	JS_CGETSET_DEF("className", node_get_class_name, node_set_class_name),
	JS_CGETSET_DEF("parentNode", node_get_parent, NULL),
	JS_CGETSET_DEF("firstChild", node_get_first_child, NULL),
	JS_CGETSET_DEF("nextSibling", node_get_next_sibling, NULL),
	JS_CGETSET_DEF("lastChild", node_get_last_child, NULL),
	JS_CGETSET_DEF("previousSibling", node_get_previous_sibling, NULL),
	JS_CGETSET_DEF("childNodes", node_get_child_nodes, NULL),
	JS_CGETSET_DEF("nodeValue", node_get_node_value, node_set_node_value),
	JS_CGETSET_DEF("attributes", node_get_attributes, NULL),
	JS_CFUNC_DEF("getAttribute", 1, node_get_attribute),
	JS_CFUNC_DEF("setAttribute", 2, node_set_attribute),
	JS_CFUNC_DEF("hasAttribute", 1, node_has_attribute),
	JS_CFUNC_DEF("removeAttribute", 1, node_remove_attribute),
	JS_CFUNC_DEF("getAttributeNS", 2, node_get_attribute_ns),
	JS_CFUNC_DEF("setAttributeNS", 3, node_set_attribute_ns),
	JS_CFUNC_DEF("hasAttributeNS", 2, node_has_attribute_ns),
	JS_CFUNC_DEF("removeAttributeNS", 2, node_remove_attribute_ns),
	JS_CGETSET_DEF("localName", node_get_local_name, NULL),
	JS_CGETSET_DEF("prefix", node_get_prefix, NULL),
	JS_CGETSET_DEF("namespaceURI", node_get_namespace_uri, NULL),
	JS_CGETSET_DEF("publicId", node_get_public_id, NULL),
	JS_CGETSET_DEF("systemId", node_get_system_id, NULL),
	JS_CFUNC_DEF("appendChild", 1, node_append_child),
	JS_CFUNC_DEF("removeChild", 1, node_remove_child),
	JS_CFUNC_DEF("insertBefore", 2, node_insert_before),
	JS_CFUNC_DEF("replaceChild", 2, node_replace_child),
	JS_CFUNC_DEF("cloneNode", 1, node_clone_node),
	JS_CFUNC_DEF("getElementsByTagName", 1, node_get_elements_by_tag_name),
	JS_CFUNC_DEF("addEventListener", 2, node_add_event_listener),
	JS_CFUNC_DEF("removeEventListener", 2, node_remove_event_listener),
};

/* ------------------------------------------------------------------------ */
/* document                                                                 */

/*
 * getElementById by index (VitaSurf). libdom answers it by walking the
 * document from the top, reading every element's id attribute on the
 * way, and GitHub spent 5 s of one stall in those walks. The index maps
 * each id to the first element carrying it, built by one walk. While
 * vita_id_gen has not moved it is exact, misses included. After the
 * tree has changed, an entry is still used when its element still has
 * that id and is still in the document; only a miss walks again, and
 * that walk rebuilds the whole index.
 */
struct id_entry {
	struct id_entry *next;
	dom_string *id;
	struct dom_node *el;
	uint32_t hash;
};

static void id_index_free(jsthread *thread)
{
	uint32_t b;

	for (b = 0; b < thread->id_idx_nb; b++) {
		while (thread->id_idx[b] != NULL) {
			struct id_entry *e = thread->id_idx[b];

			thread->id_idx[b] = e->next;
			dom_string_unref(e->id);
			dom_node_unref(e->el);
			free(e);
		}
	}
	free(thread->id_idx);
	thread->id_idx = NULL;
	thread->id_idx_nb = 0;
	thread->id_idx_n = 0;
	thread->id_idx_built = false;
}

static struct id_entry *id_index_find(jsthread *thread, dom_string *id,
				      uint32_t h)
{
	struct id_entry *e;

	if (thread->id_idx_nb == 0) {
		return NULL;
	}
	for (e = thread->id_idx[h & (thread->id_idx_nb - 1)]; e != NULL;
	     e = e->next) {
		if (e->hash == h && dom_string_isequal(e->id, id)) {
			return e;
		}
	}
	return NULL;
}

static void id_index_grow(jsthread *thread)
{
	uint32_t nb = thread->id_idx_nb != 0 ? thread->id_idx_nb * 2 : 256;
	struct id_entry **nt = calloc(nb, sizeof(*nt));
	uint32_t b;

	if (nt == NULL) {
		return;
	}
	for (b = 0; b < thread->id_idx_nb; b++) {
		while (thread->id_idx[b] != NULL) {
			struct id_entry *e = thread->id_idx[b];

			thread->id_idx[b] = e->next;
			e->next = nt[e->hash & (nb - 1)];
			nt[e->hash & (nb - 1)] = e;
		}
	}
	free(thread->id_idx);
	thread->id_idx = nt;
	thread->id_idx_nb = nb;
}

/* Record el under id unless an earlier element already holds it. */
static void id_index_add(jsthread *thread, dom_string *id, struct dom_node *el)
{
	uint32_t h = dom_string_hash(id);
	struct id_entry *e;

	if (id_index_find(thread, id, h) != NULL) {
		return;
	}
	if (thread->id_idx_n >= thread->id_idx_nb) {
		id_index_grow(thread);
		if (thread->id_idx_nb == 0) {
			return;
		}
	}
	e = malloc(sizeof(*e));
	if (e == NULL) {
		return;
	}
	e->id = dom_string_ref(id);
	e->el = dom_node_ref(el);
	e->hash = h;
	e->next = thread->id_idx[h & (thread->id_idx_nb - 1)];
	thread->id_idx[h & (thread->id_idx_nb - 1)] = e;
	thread->id_idx_n++;
}

/* One pre-order walk of the document, recording every id. */
static void id_index_build(jsthread *thread, struct dom_node *root)
{
	uint64_t t0 = now_ms();
	struct dom_node *n = NULL;

	id_index_free(thread);
	if (dom_node_get_first_child(root, &n) != DOM_NO_ERR) {
		n = NULL;
	}
	while (n != NULL) {
		struct dom_node *next = NULL;
		dom_node_type type = DOM_TEXT_NODE;

		if (dom_node_get_node_type(n, &type) == DOM_NO_ERR &&
		    type == DOM_ELEMENT_NODE) {
			dom_string *id = NULL;

			dom_element_get_attribute(n, corestring_dom_id, &id);
			if (id != NULL) {
				if (dom_string_byte_length(id) > 0) {
					id_index_add(thread, id, n);
				}
				dom_string_unref(id);
			}
		}
		if (dom_node_get_first_child(n, &next) != DOM_NO_ERR) {
			next = NULL;
		}
		if (next == NULL) {
			struct dom_node *cur = dom_node_ref(n);

			while (cur != NULL) {
				struct dom_node *sib = NULL, *parent = NULL;

				if (cur == root) {
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_next_sibling(cur, &sib) ==
				    DOM_NO_ERR && sib != NULL) {
					next = sib;
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_parent_node(cur, &parent) !=
				    DOM_NO_ERR) {
					parent = NULL;
				}
				dom_node_unref(cur);
				cur = parent;
			}
		}
		dom_node_unref(n);
		n = next;
	}
	thread->id_idx_built = true;
	thread->id_idx_gen = vita_id_gen;
	thread->id_idx_gain = vita_id_gain;
	id_builds++;
	id_build_ms += (unsigned int)(now_ms() - t0);
}

/* Whether el still carries id and still hangs from doc. */
static bool id_entry_holds(struct id_entry *e, struct dom_node *doc)
{
	dom_string *now = NULL;
	struct dom_node *cur;
	bool same;

	dom_element_get_attribute(e->el, corestring_dom_id, &now);
	if (now == NULL) {
		return false;
	}
	same = dom_string_isequal(now, e->id);
	dom_string_unref(now);
	if (!same) {
		return false;
	}
	cur = dom_node_ref(e->el);
	while (cur != NULL) {
		struct dom_node *parent = NULL;

		if (cur == doc) {
			dom_node_unref(cur);
			return true;
		}
		if (dom_node_get_parent_node(cur, &parent) != DOM_NO_ERR) {
			parent = NULL;
		}
		dom_node_unref(cur);
		cur = parent;
	}
	return false;
}

/* The first element with an id that is not empty, or NULL. */
static struct id_entry *id_lookup(jsthread *thread, dom_string *key)
{
	struct dom_node *doc = (struct dom_node *)thread_document(thread);
	uint32_t h = dom_string_hash(key);
	struct id_entry *e;

	if (doc == NULL) {
		return NULL;
	}
	e = thread->id_idx_built ? id_index_find(thread, key, h) : NULL;
	if (thread->id_idx_built && thread->id_idx_gen == vita_id_gen) {
		id_exact++;
	} else if (e != NULL && id_entry_holds(e, doc)) {
		id_hits++;
	} else if (e == NULL && thread->id_idx_built &&
		   thread->id_idx_gain == vita_id_gain) {
		/* no element had it, and none with an id has come in nor
		 * been given one since (VitaSurf): a page asking for one
		 * that is not there yet walked the document each time,
		 * 22 walks and 256 ms of nytimes.com's load in build 867's
		 * log */
		id_misses_kept++;
	} else {
		id_index_build(thread, doc);
		e = id_index_find(thread, key, h);
	}
	return e;
}

static JSValue doc_get_element_by_id(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	const char *id;
	dom_string *key;
	struct id_entry *e;
	JSValue r = JS_NULL;

	(void)this_val;
	if (doc == NULL || argc < 1) return JS_NULL;
	id = JS_ToCString(ctx, argv[0]);
	key = to_dom_string(id);
	if (id) JS_FreeCString(ctx, id);
	if (key == NULL) {
		return JS_NULL;
	}
	id_calls++;
	if (dom_string_byte_length(key) == 0) {
		dom_string_unref(key);
		return JS_NULL;
	}
	e = id_lookup(thread, key);
	if (e != NULL) {
		r = wrap_node(ctx, e->el);
	}
	dom_string_unref(key);
	return r;
}

static JSValue doc_get_elements_by_tag_name(JSContext *ctx, JSValueConst this_val,
					    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	const char *name;
	struct find_key k;
	size_t i, len;
	JSValue out;

	(void)this_val;
	if (doc == NULL || argc < 1) return JS_NewArray(ctx);
	name = JS_ToCString(ctx, argv[0]);
	if (name == NULL) return JS_NewArray(ctx);

	/* Walked, never read out of a libdom NodeList: see childNodes. */
	memset(&k, 0, sizeof(k));
	len = strlen(name);
	out = JS_UNDEFINED;
	if (strcmp(name, "*") != 0) {
		k.tag = malloc(len + 1);
		if (k.tag == NULL) {
			JS_FreeCString(ctx, name);
			return JS_NewArray(ctx);
		}
		for (i = 0; i < len; i++) {
			k.tag[i] = (char)toupper((unsigned char)name[i]);
		}
		k.tag[len] = 0;
	}
	i = find_visits;
	if (k.tag != NULL) {
		out = tag_walk(ctx, (struct dom_node *)doc, name, len);
	}
	JS_FreeCString(ctx, name);
	len = i;
	if (JS_IsUndefined(out)) {
		out = find_in_subtree(ctx, (struct dom_node *)doc, &k, 1);
	}
	walk_cost_note("document.getElementsByTagName",
		       k.tag != NULL ? k.tag : "*",
		       strlen(k.tag != NULL ? k.tag : "*"),
		       find_visits - (uint32_t) len, true);
	free(k.tag);
	return out;
}

/*
 * The document a document method was called on (VitaSurf): this
 * window's document object, another window's, or a document node. The
 * methods took this window's document whatever they were called on, so
 * a frame's createTextNode applied to the top document made a node of
 * the frame's. Anything else is this window's document, as before.
 */
static struct dom_document *this_document(JSContext *ctx, JSValueConst this_val)
{
	jsthread *thread = JS_GetContextOpaque(ctx), *t;
	struct dom_node *n;
	dom_node_type type = DOM_ELEMENT_NODE;
	void *p;

	if (thread == NULL || !JS_IsObject(this_val)) {
		return thread_document(thread);
	}
	p = JS_VALUE_GET_PTR(this_val);
	if (p == thread->doc_obj) {
		return thread_document(thread);
	}
	for (t = all_threads; t != NULL; t = t->all_next) {
		if (t != thread && t->ctx != NULL && !t->closed &&
		    t->heap == thread->heap && t->doc_obj == p) {
			return thread_document(t);
		}
	}
	n = JS_GetOpaque(this_val, node_class_id);
	if (n != NULL && dom_node_get_node_type(n, &type) == DOM_NO_ERR &&
	    type == DOM_DOCUMENT_NODE) {
		return (struct dom_document *) n;
	}
	return thread_document(thread);
}

static JSValue doc_create_element(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_document *doc = this_document(ctx, this_val);
	const char *name;
	dom_string *key;
	struct dom_element *el = NULL;
	JSValue r;

	if (doc == NULL || argc < 1) return JS_NULL;
	name = JS_ToCString(ctx, argv[0]);
	key = to_dom_string(name);
	if (key == NULL) {
		if (name) JS_FreeCString(ctx, name);
		return JS_NULL;
	}
	dom_document_create_element(doc, key, &el);
	dom_string_unref(key);
	JS_FreeCString(ctx, name);
	r = wrap_node(ctx, (struct dom_node *)el);
	if (el != NULL) dom_node_unref((struct dom_node *)el);
	return r;
}

static JSValue doc_create_text_node(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_document *doc = this_document(ctx, this_val);
	const char *text;
	size_t len = 0;
	dom_string *d;
	struct dom_text *node = NULL;
	JSValue r;

	if (doc == NULL || argc < 1) return JS_NULL;
	/* by length: a page may put a NUL inside the text, and strlen
	 * would cut the node short there */
	text = JS_ToCStringLen(ctx, &len, argv[0]);
	d = to_dom_string_len(text != NULL ? text : "", text != NULL ? len : 0);
	if (d == NULL) {
		if (text) JS_FreeCString(ctx, text);
		return JS_NULL;
	}
	dom_document_create_text_node(doc, d, &node);
	dom_string_unref(d);
	if (text) JS_FreeCString(ctx, text);
	r = wrap_node(ctx, (struct dom_node *)node);
	if (node != NULL) dom_node_unref((struct dom_node *)node);
	return r;
}

/*
 * An element in a namespace, keeping its prefix and the case of its
 * local name. createElementNS used to drop to createElement, which
 * lowercases and has no namespace, so createElementNS(svg, "clipPath")
 * became a clippath element in the HTML namespace.
 */
static JSValue doc_create_element_ns(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_document *doc = this_document(ctx, this_val);
	const char *nsheld = NULL, *qname;
	dom_string *ns, *q;
	struct dom_element *el = NULL;
	JSValue r;

	if (doc == NULL || argc < 2) return JS_NULL;
	ns = ns_arg(ctx, argv[0], &nsheld);
	qname = JS_ToCString(ctx, argv[1]);
	q = to_dom_string(qname);
	if (q != NULL) {
		dom_document_create_element_ns(doc, ns, q, &el);
		dom_string_unref(q);
	}
	if (ns != NULL) dom_string_unref(ns);
	if (nsheld) JS_FreeCString(ctx, nsheld);
	if (qname) JS_FreeCString(ctx, qname);
	if (el == NULL) return JS_NULL;
	r = wrap_node(ctx, (struct dom_node *)el);
	dom_node_unref((struct dom_node *)el);
	return r;
}

/*
 * An empty document, the way createDocument means it: no html, head or
 * body, with only the doctype and root element the caller asked for.
 * Parsing an empty string and taking the children out again does not
 * work -- libdom will not remove a document's own element.
 */
static JSValue doc_create_document(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	const char *ns = NULL, *qname = NULL;
	struct dom_document_type *dt = NULL;
	struct dom_document *doc = NULL;
	JSValue r;

	(void)this_val;
	if (argc > 0 && !JS_IsUndefined(argv[0]) && !JS_IsNull(argv[0])) {
		ns = JS_ToCString(ctx, argv[0]);
		if (ns != NULL && ns[0] == '\0') {
			JS_FreeCString(ctx, ns);
			ns = NULL;
		}
	}
	if (argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1])) {
		qname = JS_ToCString(ctx, argv[1]);
		if (qname != NULL && qname[0] == '\0') {
			JS_FreeCString(ctx, qname);
			qname = NULL;
		}
	}
	if (argc > 2) {
		dt = JS_GetOpaque(argv[2], node_class_id);
	}
	if (dom_implementation_create_document(DOM_IMPLEMENTATION_CORE, ns,
					       qname, dt, NULL, NULL,
					       &doc) != DOM_NO_ERR) {
		doc = NULL;
	}
	if (ns) JS_FreeCString(ctx, ns);
	if (qname) JS_FreeCString(ctx, qname);
	if (doc == NULL) return JS_NULL;
	r = wrap_node(ctx, (struct dom_node *)doc);
	dom_node_unref((struct dom_node *)doc);
	return r;
}

/*
 * A real doctype node. createDocumentType used to hand back a plain
 * object with a nodeType on it, so it had no tree methods at all and a
 * document could not actually hold one: inserting it threw a TypeError
 * rather than doing the insertion or refusing it properly.
 */
static JSValue doc_create_doctype(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	const char *qname = NULL, *pub = NULL, *sys = NULL;
	struct dom_document_type *dt = NULL;
	JSValue r;

	(void)this_val;
	if (argc < 1) return JS_NULL;
	qname = JS_ToCString(ctx, argv[0]);
	if (argc > 1 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1])) {
		pub = JS_ToCString(ctx, argv[1]);
	}
	if (argc > 2 && !JS_IsUndefined(argv[2]) && !JS_IsNull(argv[2])) {
		sys = JS_ToCString(ctx, argv[2]);
	}
	if (dom_implementation_create_document_type(qname,
						    pub != NULL ? pub : "",
						    sys != NULL ? sys : "",
						    &dt) != DOM_NO_ERR) {
		dt = NULL;
	}
	if (qname) JS_FreeCString(ctx, qname);
	if (pub) JS_FreeCString(ctx, pub);
	if (sys) JS_FreeCString(ctx, sys);
	if (dt == NULL) return JS_NULL;
	r = wrap_node(ctx, (struct dom_node *)dt);
	dom_node_unref((struct dom_node *)dt);
	return r;
}

/*
 * A real comment node. The prelude used to hand back an empty text node,
 * and every framework that marks an insertion point with a comment --
 * React, Vue and lit all do -- was writing its markers into the text of
 * the page instead of into a node it could find again.
 */
static JSValue doc_create_comment(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_document *doc = this_document(ctx, this_val);
	const char *text;
	size_t len = 0;
	dom_string *d;
	struct dom_comment *node = NULL;
	JSValue r;

	if (doc == NULL) return JS_NULL;
	text = argc > 0 ? JS_ToCStringLen(ctx, &len, argv[0]) : NULL;
	d = to_dom_string_len(text != NULL ? text : "", text != NULL ? len : 0);
	if (d == NULL) {
		if (text) JS_FreeCString(ctx, text);
		return JS_NULL;
	}
	dom_document_create_comment(doc, d, &node);
	dom_string_unref(d);
	if (text) JS_FreeCString(ctx, text);
	r = wrap_node(ctx, (struct dom_node *)node);
	if (node != NULL) dom_node_unref((struct dom_node *)node);
	return r;
}

static JSValue doc_create_document_fragment(JSContext *ctx, JSValueConst this_val,
					    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_document *doc = this_document(ctx, this_val);
	struct dom_document_fragment *frag = NULL;
	JSValue r;

	(void)argc; (void)argv;
	if (doc == NULL) return JS_NULL;
	dom_document_create_document_fragment(doc, &frag);
	r = wrap_node(ctx, (struct dom_node *)frag);
	if (frag != NULL) dom_node_unref((struct dom_node *)frag);
	return r;
}

/*
 * document.currentScript: the script element NetSurf is running, inline
 * or external, when it is this document's; else the <script src> whose
 * URL matches the script being executed, for a script run some other
 * way. SvelteKit's bootstrap reads its parent element from it.
 */
static JSValue doc_get_current_script(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	struct dom_nodelist *list = NULL;
	uint32_t len = 0, i;
	JSValue r = JS_NULL;

	(void)this_val;
	/* NetSurf keeps the element while it runs */
	if (html_script_running() != NULL) {
		struct dom_document *owner = NULL;

		dom_node_get_owner_document(html_script_running(), &owner);
		if (owner != NULL)
			dom_node_unref(owner);
		if (owner == doc || doc == NULL)
			return wrap_node(ctx, html_script_running());
	}
	if (doc == NULL || thread->current_script == NULL ||
	    thread->htmlc->base_url == NULL ||
	    strchr(thread->current_script, ':') == NULL) {
		return JS_NULL;
	}
	dom_document_get_elements_by_tag_name(doc, corestring_dom_SCRIPT, &list);
	if (list == NULL) {
		return JS_NULL;
	}
	dom_nodelist_get_length(list, &len);
	for (i = 0; i < len && JS_IsNull(r); i++) {
		struct dom_node *n = NULL;
		dom_string *src = NULL;
		nsurl *url = NULL;

		dom_nodelist_item(list, i, &n);
		if (n == NULL) continue;
		dom_element_get_attribute(n, corestring_dom_src, &src);
		if (src != NULL) {
			if (nsurl_join(thread->htmlc->base_url,
				       dom_string_data(src), &url) == NSERROR_OK) {
				if (strcmp(nsurl_access(url),
					   thread->current_script) == 0) {
					r = wrap_node(ctx, n);
				}
				nsurl_unref(url);
			}
			dom_string_unref(src);
		}
		dom_node_unref(n);
	}
	dom_nodelist_unref(list);
	return r;
}

/*
 * The body element, as the spec has it: the first child of the root
 * html element that is a body or a frameset, with a reference the caller
 * drops (VitaSurf). libdom's answer is the first body anywhere in the
 * document, found by counting every body there: a walk of the whole
 * tree on each read of document.body, which Home Assistant's
 * components make often enough that it was 1% of a dashboard's load.
 */
static struct dom_node *body_of(struct dom_document *doc)
{
	struct dom_element *root = NULL;
	struct dom_node *n = NULL, *next;
	dom_string *local = NULL;
	bool html;

	if (dom_document_get_document_element(doc, &root) != DOM_NO_ERR ||
	    root == NULL) {
		return NULL;
	}
	dom_node_get_local_name(root, &local);
	html = tag_is((struct dom_node *)root, local, "html", 4);
	if (local != NULL) dom_string_unref(local);
	if (html) {
		dom_node_get_first_child(root, &n);
	}
	dom_node_unref(root);
	while (n != NULL) {
		dom_node_type type = DOM_NODE_TYPE_COUNT;

		dom_node_get_node_type(n, &type);
		if (type == DOM_ELEMENT_NODE) {
			bool hit;

			local = NULL;
			dom_node_get_local_name(n, &local);
			hit = tag_is(n, local, "body", 4) ||
			      tag_is(n, local, "frameset", 8);
			if (local != NULL) dom_string_unref(local);
			if (hit) {
				return n;
			}
		}
		next = NULL;
		dom_node_get_next_sibling(n, &next);
		dom_node_unref(n);
		n = next;
	}
	return NULL;
}

static JSValue doc_get_body(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	struct dom_html_element *body = NULL;
	JSValue r;

	(void)this_val;
	if (doc == NULL) return JS_NULL;
	body = (struct dom_html_element *)body_of(doc);
	r = wrap_node(ctx, (struct dom_node *)body);
	if (body != NULL) dom_node_unref((struct dom_node *)body);
	return r;
}

static JSValue doc_get_title(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	dom_string *s = NULL;

	(void)this_val;
	if (doc == NULL) return JS_NewString(ctx, "");
	dom_html_document_get_title(doc, &s);
	return str_result(ctx, s);
}

static JSValue doc_set_title(JSContext *ctx, JSValueConst this_val, JSValueConst v)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	const char *s = JS_ToCString(ctx, v);
	dom_string *d;

	(void)this_val;
	if (doc != NULL && s != NULL) {
		d = to_dom_string(s);
		if (d != NULL) {
			dom_html_document_set_title(doc, d);
			dom_string_unref(d);
		}
	}
	if (s) JS_FreeCString(ctx, s);
	return JS_UNDEFINED;
}

static nsurl *script_page_url(jsthread *thread);

/*
 * The SameSite context of what a document's script does with cookies of
 * target: same-site when target's site is the document's site for
 * cookies, which a frame of another site than its top window has none
 * of (RFC 6265bis 5.2), so it sees only SameSite=None cookies there.
 */
static void js_cookie_context(nsurl *doc, nsurl *target,
			      struct urldb_cookie_context *cc)
{
	char sfc[256], site[256];

	cc->top_level = false;
	cc->safe_method = true;
	cc->strict_ok = true;
	cc->same_site = !fetch_cookie_site(doc, sfc, sizeof(sfc)) ? false :
		(urldb_site(target, site, sizeof(site)) &&
		 strcmp(sfc, site) == 0);
}

static JSValue doc_get_cookie(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	nsurl *url = NULL;
	char *cookies;
	JSValue r;

	(void)this_val;
	if (thread == NULL || thread->win == NULL) return JS_NewString(ctx, "");
	/* the page the script is in, which while it loads is not yet the
	 * window's (script_page_url) */
	url = script_page_url(thread);
	if (url != NULL) {
		url = nsurl_ref(url);
	} else if (browser_window_get_url(thread->win, false, &url) !=
		   NSERROR_OK || url == NULL) {
		return JS_NewString(ctx, "");
	}
	{
		struct urldb_cookie_context cc;

		js_cookie_context(url, url, &cc);
		cookies = urldb_get_cookie_for(url, false, &cc);
	}
	nsurl_unref(url);
	if (cookies == NULL) {
		return JS_NewString(ctx, "");
	}
	r = JS_NewString(ctx, cookies);
	free(cookies);
	return r;
}

static JSValue doc_set_cookie(JSContext *ctx, JSValueConst this_val, JSValueConst v)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	nsurl *url = NULL;
	const char *s = JS_ToCString(ctx, v);

	(void)this_val;
	if (thread != NULL && thread->win != NULL && s != NULL &&
	    script_page_url(thread) != NULL) {
		url = nsurl_ref(script_page_url(thread));
	} else if (thread != NULL && thread->win != NULL && s != NULL &&
		   browser_window_get_url(thread->win, false, &url) !=
		   NSERROR_OK) {
		url = NULL;
	}
	if (url != NULL) {
		struct urldb_cookie_context cc;

		js_cookie_context(url, url, &cc);
		urldb_set_cookie_from_script(s, url, &cc);
		nsurl_unref(url);
	}
	if (s) JS_FreeCString(ctx, s);
	return JS_UNDEFINED;
}

static JSValue doc_get_document_element(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_document *doc = thread_document(thread);
	struct dom_element *el = NULL;
	JSValue r;

	(void)this_val;
	if (doc == NULL) return JS_NULL;
	dom_document_get_document_element(doc, &el);
	r = wrap_node(ctx, (struct dom_node *)el);
	if (el != NULL) dom_node_unref((struct dom_node *)el);
	return r;
}

static const JSCFunctionListEntry document_proto[] = {
	JS_CGETSET_DEF("body", doc_get_body, NULL),
	JS_CGETSET_DEF("documentElement", doc_get_document_element, NULL),
	JS_CGETSET_DEF("title", doc_get_title, doc_set_title),
	JS_CGETSET_DEF("cookie", doc_get_cookie, doc_set_cookie),
	JS_CGETSET_DEF("currentScript", doc_get_current_script, NULL),
	JS_CFUNC_DEF("getElementById", 1, doc_get_element_by_id),
	JS_CFUNC_DEF("getElementsByTagName", 1, doc_get_elements_by_tag_name),
	JS_CFUNC_DEF("createElement", 1, doc_create_element),
	JS_CFUNC_DEF("createElementNS", 2, doc_create_element_ns),
	JS_CFUNC_DEF("createTextNode", 1, doc_create_text_node),
	JS_CFUNC_DEF("createComment", 1, doc_create_comment),
	JS_CFUNC_DEF("createDocumentFragment", 0, doc_create_document_fragment),
	JS_CFUNC_DEF("addEventListener", 2, doc_add_event_listener),
	JS_CFUNC_DEF("removeEventListener", 2, doc_remove_event_listener),
	JS_CGETSET_DEF("readyState", doc_get_ready_state, NULL),
};

/* ------------------------------------------------------------------------ */
/* window: console, navigator, location, timers                            */

static char *inspect_text(JSContext *ctx, JSValueConst v);

/*
 * Print what a console method was given (VitaSurf). A string is printed
 * as it is and anything else as inspect_text describes it, so nothing of
 * the page's runs: JS_ToCString called an object's toString.
 */
static void console_say(JSContext *ctx, const char *prefix, int argc,
			JSValueConst *argv)
{
	int i;
	char line[512];
	size_t pos = 0;

	/* console.log() with nothing to say still reaches vita_log, which
	 * read whatever was on the stack. */
	line[0] = 0;
	if (prefix != NULL) {
		int n = snprintf(line, sizeof(line), "%s", prefix);
		if (n > 0) pos = (size_t)n;
	}
	for (i = 0; i < argc && pos < sizeof(line); i++) {
		const char *s = NULL;
		char *own = NULL;
		int n;

		if (JS_IsString(argv[i])) {
			s = JS_ToCString(ctx, argv[i]);
		} else {
			own = inspect_text(ctx, argv[i]);
		}
		n = snprintf(line + pos, sizeof(line) - pos, "%s%s",
			     pos > 0 && (i > 0 || prefix != NULL) ? " " : "",
			     s != NULL ? s : own != NULL ? own : "");
		if (n > 0) pos += (size_t)n;
		if (s != NULL) JS_FreeCString(ctx, s);
		free(own);
	}
	vita_log("console: %s", line);
}

static JSValue console_log(JSContext *ctx, JSValueConst this_val,
			   int argc, JSValueConst *argv)
{
	C_WHERE;

	(void)this_val;
	console_say(ctx, NULL, argc, argv);
	return JS_UNDEFINED;
}

/* console.assert, trace, group, groupCollapsed, dir, dirxml and table:
 * native, as a browser's are, so that none of them runs page code */
enum { CONSOLE_ASSERT, CONSOLE_TRACE, CONSOLE_PRINT };
static JSValue console_misc(JSContext *ctx, JSValueConst this_val,
			    int argc, JSValueConst *argv, int magic)
{
	char stack[2048];

	(void)this_val;
	switch (magic) {
	case CONSOLE_ASSERT:
		if (argc > 0 && JS_ToBool(ctx, argv[0]) > 0) {
			return JS_UNDEFINED;
		}
		console_say(ctx, "Assertion failed:", argc > 0 ? argc - 1 : 0,
			    argv + 1);
		break;
	case CONSOLE_TRACE:
		console_say(ctx, "console.trace", argc, argv);
		stack[0] = '\0';
		JS_GetBacktraceText(ctx, stack, (int)sizeof(stack), 10);
		vita_log("console: %s", stack);
		break;
	default:
		console_say(ctx, NULL, argc, argv);
		break;
	}
	return JS_UNDEFINED;
}

/**
 * The URL of the document a script belongs to (VitaSurf).
 *
 * The browser window's URL is the page the window is showing, which
 * during a load is still the previous one: the window commits the new
 * address when the load finishes, long after the page's own scripts
 * have run. So a script reading location while its page was parsing
 * was told where the browser had been, not where it is.
 *
 * Home Assistant reads it that early to work out its own address, and
 * so decided it was served from file:, sending the login to
 * file:///authorize with a hassUrl of "file:/" in its state.
 */
static nsurl *script_page_url(jsthread *thread)
{
	nsurl *url;

	if (thread == NULL) {
		return NULL;
	}
	if (thread->htmlc != NULL) {
		url = content_get_url((struct content *) thread->htmlc);
		if (url != NULL) {
			return url;
		}
	}
	return NULL;
}


/*
 * Go where a script asked, once it has returned (VitaSurf). Navigating
 * from inside the script stopped the page there and then when it was
 * still loading -- a stylesheet outstanding is enough -- which freed
 * the context the script was running in and crashed on the way back
 * out. A browser queues the navigation too; the last one asked wins.
 */
/* Forget a pending navigation's POST body. */
static void nav_clear_body(jsthread *thread)
{
	free(thread->nav_body);
	free(thread->nav_type);
	thread->nav_body = NULL;
	thread->nav_type = NULL;
	thread->nav_body_len = 0;
}

/*
 * Whether the window is loading a page the browser itself went to --
 * typed, chosen from a menu or bookmark, or reached through history, so
 * made by no page and sent with no referrer -- and the page asking is
 * not that one (VitaSurf). A page's script navigating without the
 * user's gesture does not cancel such a load, as Chrome has it: the
 * page being left kept running its timers while the next one loaded,
 * and a login page that sent itself somewhere every few seconds took
 * the window back from the address the user gave. The page being
 * loaded may still send itself on, from its own scripts as they parse.
 */
static bool browser_started_load(jsthread *thread)
{
	struct browser_window *bw = thread->win;

	return bw->loading_content != NULL &&
	       bw->loading_parameters.url != NULL &&
	       bw->loading_parameters.referrer == NULL &&
	       (bw->loading_parameters.flags & BW_NAVIGATE_SCRIPT) == 0 &&
	       hlcache_handle_get_content(bw->loading_content) !=
			(struct content *)thread->htmlc;
}

static void nav_callback(void *p)
{
	jsthread *thread = p;
	nsurl *url = thread->nav_pending;
	char *body = thread->nav_body, *type = thread->nav_type;
	size_t body_len = thread->nav_body_len;

	thread->nav_pending = NULL;
	thread->nav_body = NULL;
	thread->nav_type = NULL;
	thread->nav_body_len = 0;
	if (url == NULL) {
		free(body);
		free(type);
		return;
	}
	if (thread->win != NULL && !thread->closed &&
	    !thread->nav_user && browser_started_load(thread)) {
		vita_log("navigate: %.120s ignored: the page asked for it "
			 "while the browser was loading %.120s",
			 nsurl_access(url),
			 nsurl_access(thread->win->loading_parameters.url));
	} else if (thread->win != NULL && !thread->closed) {
		/* the page navigating is the referrer, as browsers send it,
		 * and what decides whether SameSite=Strict cookies go */
		nsurl *from = script_page_url(thread);

		if (from != NULL) {
			from = nsurl_ref(from);
		}
		enum browser_window_nav_flags flags = BW_NAVIGATE_HISTORY |
			(thread->nav_user ? 0 : BW_NAVIGATE_SCRIPT);

		/* may destroy this thread; do not touch it after */
		if (body != NULL) {
			browser_window_navigate_post(thread->win, url, from,
						     flags, body, body_len,
						     type);
		} else {
			browser_window_navigate(thread->win, url, from, flags,
						NULL, NULL, NULL);
		}
		if (from != NULL) {
			nsurl_unref(from);
		}
	}
	nsurl_unref(url);
	free(body);
	free(type);
}

/* whether a URL is the browser's file browser, about:files */
static bool is_file_browser(nsurl *url)
{
	lwc_string *scheme = nsurl_get_component(url, NSURL_SCHEME);
	lwc_string *path = nsurl_get_component(url, NSURL_PATH);
	bool about = false, files = false;

	if (scheme != NULL) {
		if (lwc_string_caseless_isequal(scheme, corestring_lwc_about,
						&about) != lwc_error_ok) {
			about = false;
		}
		lwc_string_unref(scheme);
	}
	if (path != NULL) {
		files = lwc_string_length(path) == 5 &&
			strncasecmp(lwc_string_data(path), "files", 5) == 0;
		lwc_string_unref(path);
	}
	return about && files;
}

static JSValue win_navigate(JSContext *ctx, jsthread *thread, const char *href)
{
	nsurl *cur = NULL, *url = NULL;

	/* a worker shares its page's window but cannot take it anywhere */
	if (thread == NULL || thread->win == NULL || href == NULL ||
	    thread->is_worker) {
		return JS_UNDEFINED;
	}
	/*
	 * Relative to the page's own base, not the window's address: a
	 * script that navigates before its page has finished loading
	 * would otherwise be resolved against the page before it.
	 */
	if (thread->htmlc != NULL && thread->htmlc->base_url != NULL) {
		nsurl_join(thread->htmlc->base_url, href, &url);
	} else if (browser_window_get_url(thread->win, false, &cur) ==
			NSERROR_OK && cur != NULL) {
		nsurl_join(cur, href, &url);
		nsurl_unref(cur);
	} else {
		nsurl_create(href, &url);
	}
	/*
	 * The file browser (about:files) is the browser's own page: the
	 * about: fetcher refuses a fetch a page made, but a script's
	 * navigation carries no referer, so it is refused here (VitaSurf).
	 */
	if (url != NULL && is_file_browser(url)) {
		vita_log("qjs: script may not navigate to %s",
			 nsurl_access(url));
		nsurl_unref(url);
		url = NULL;
	}
	if (url != NULL) {
		vita_log("qjs: script navigates to %s", nsurl_access(url));
		/* and from where: a page that sends itself somewhere
		 * unexpected is otherwise a mystery in the log (VitaSurf) */
		if (ctx != NULL) {
			JSValue st = JS_Eval(ctx, "new Error().stack", 17,
					     "<nav>", JS_EVAL_TYPE_GLOBAL);

			if (JS_IsString(st)) {
				const char *str = JS_ToCString(ctx, st);

				if (str != NULL) {
					vita_log("qjs: navigation from %.600s", str);
					JS_FreeCString(ctx, str);
				}
			} else if (JS_IsException(st)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
			}
			JS_FreeValue(ctx, st);
		}
		if (thread->nav_pending != NULL) {
			nsurl_unref(thread->nav_pending);
		}
		/* the last navigation asked for wins, with its own body */
		nav_clear_body(thread);
		thread->nav_pending = url;
		thread->nav_user = !thread->entry_safe;
		guit->misc->schedule(0, nav_callback, thread);
	}
	(void)ctx;
	return JS_UNDEFINED;
}

/*
 * __vitaNavigatePost(url, body, type): a form submitted from script with
 * method POST (prelude.js). The body is the form's data as the HTML
 * standard encodes it -- an ArrayBuffer of multipart or text/plain, or a
 * urlencoded string -- and goes as it is, with its Content-Type, or the
 * urlencoded one when type is null.
 */
static JSValue win_vita_navigate_post(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *href, *type = NULL, *str = NULL;
	const uint8_t *bytes = NULL;
	size_t len = 0;
	char *copy;

	(void)this_val;
	if (argc < 3 || thread == NULL) {
		return JS_UNDEFINED;
	}
	href = JS_ToCString(ctx, argv[0]);
	if (href == NULL) {
		return JS_EXCEPTION;
	}
	win_navigate(ctx, thread, href);
	JS_FreeCString(ctx, href);
	if (thread->nav_pending == NULL) {
		/* refused, or nowhere to go */
		return JS_UNDEFINED;
	}

	if (JS_IsArrayBuffer(argv[1])) {
		bytes = JS_GetArrayBuffer(ctx, &len, argv[1]);
		if (bytes == NULL) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			len = 0;
		}
	} else {
		str = JS_ToCStringLen(ctx, &len, argv[1]);
		if (str == NULL) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			len = 0;
		}
		bytes = (const uint8_t *)str;
	}
	copy = malloc(len + 1);
	if (copy != NULL) {
		if (len > 0) {
			memcpy(copy, bytes, len);
		}
		copy[len] = '\0';
	}
	if (str != NULL) {
		JS_FreeCString(ctx, str);
	}
	if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2])) {
		type = JS_ToCString(ctx, argv[2]);
	}
	thread->nav_body = copy;
	thread->nav_body_len = len;
	thread->nav_type = type != NULL ? strdup(type) : NULL;
	if (type != NULL) {
		JS_FreeCString(ctx, type);
	}
	vita_log("qjs: the navigation is a POST of %u bytes (%s)",
		 (unsigned int)len, thread->nav_type != NULL ?
		 thread->nav_type : "urlencoded");
	return JS_UNDEFINED;
}


/*
 * The URL a page is told it has (VitaSurf). An iframe's srcdoc and blank
 * documents load from about: URLs that name the frame, and carry a token
 * other pages must not learn; the page sees about:srcdoc or about:blank,
 * as in a browser.
 */
static const char *shown_url(const char *url)
{
	if (strncmp(url, "about:srcdoc?vitasurf-frame=",
		    SLEN("about:srcdoc?vitasurf-frame=")) == 0) {
		return "about:srcdoc";
	}
	if (strncmp(url, "about:blank?vitasurf-frame=",
		    SLEN("about:blank?vitasurf-frame=")) == 0) {
		return "about:blank";
	}
	return url;
}

/*
 * The fragment the page was loaded with (VitaSurf). NetSurf fetches and
 * keeps a page by its address without one, and holds the fragment on
 * the window, for the page loading in it if there is one, else for the
 * one it shows: location.href had none, so a page opened at #section, or
 * a hash router's first route, read an empty location.hash.
 */
static lwc_string *page_fragment(jsthread *thread)
{
	struct browser_window *bw = thread->win;
	struct hlcache_handle *h;

	if (bw == NULL || bw->frag_id == NULL || thread->htmlc == NULL) {
		return NULL;
	}
	h = bw->loading_content != NULL ? bw->loading_content :
		bw->current_content;
	if (h == NULL || hlcache_handle_get_content(h) !=
	    (struct content *) thread->htmlc) {
		return NULL;
	}
	return bw->frag_id;
}

static JSValue loc_get_href(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	nsurl *page = script_page_url(thread);
	nsurl *url = NULL;
	JSValue r;

	(void)this_val;
	if (page != NULL) {
		lwc_string *frag = page_fragment(thread);
		nsurl *with = NULL;

		/* the same address gives the same string (VitaSurf) */
		if (page == thread->href_url && frag == thread->href_frag &&
		    !JS_IsUndefined(thread->href_val))
			return JS_DupValue(ctx, thread->href_val);
		if (frag != NULL &&
		    nsurl_refragment(page, frag, &with) != NSERROR_OK) {
			with = NULL;
		}
		r = JS_NewString(ctx, shown_url(nsurl_access(
			with != NULL ? with : page)));
		if (with != NULL) {
			nsurl_unref(with);
		}
		if (!JS_IsException(r)) {
			JS_FreeValue(ctx, thread->href_val);
			if (thread->href_url != NULL)
				nsurl_unref(thread->href_url);
			if (thread->href_frag != NULL)
				lwc_string_unref(thread->href_frag);
			thread->href_val = JS_DupValue(ctx, r);
			thread->href_url = nsurl_ref(page);
			thread->href_frag = frag != NULL ?
				lwc_string_ref(frag) : NULL;
		}
		return r;
	}

	if (thread == NULL || thread->win == NULL) return JS_NewString(ctx, "");
	if (browser_window_get_url(thread->win, false, &url) != NSERROR_OK ||
	    url == NULL) {
		return JS_NewString(ctx, "");
	}
	r = JS_NewString(ctx, shown_url(nsurl_access(url)));
	nsurl_unref(url);
	return r;
}

static JSValue loc_set_href(JSContext *ctx, JSValueConst this_val, JSValueConst v)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *s = JS_ToCString(ctx, v);
	JSValue r;

	(void)this_val;
	r = win_navigate(ctx, thread, s);
	if (s) JS_FreeCString(ctx, s);
	return r;
}

/*
 * Assigning to window.location or document.location itself, which is
 * how a great many pages redirect (VitaSurf).
 *
 * It used to be a plain property holding the location object, so
 * "window.location = url" replaced the object with a string and went
 * nowhere: a PHP page titled REDIR sat there having done nothing, with
 * no error and no line in the log to say why. The property is an
 * accessor now, so the assignment navigates like location.href does.
 * The getter hands back the object kept under a hidden name, so
 * location.href and the rest are unchanged.
 */
static JSValue win_get_location(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	if (thread == NULL) {
		return JS_UNDEFINED;
	}
	return JS_DupValue(ctx, thread->location_obj);
}

static JSValue win_vita_natives_of(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	jsthread *t;

	(void)this_val;
	if (argc < 1 || !JS_IsObject(argv[0])) {
		return JS_UNDEFINED;
	}
	for (t = all_threads; t != NULL; t = t->all_next) {
		JSValue g;
		bool same;

		if (t->ctx == NULL || t->closed) {
			continue;
		}
		g = JS_GetGlobalObject(t->ctx);
		same = JS_VALUE_GET_PTR(g) == JS_VALUE_GET_PTR(argv[0]);
		JS_FreeValue(t->ctx, g);
		if (same) {
			return JS_DupValue(ctx, t->natives);
		}
	}
	return JS_UNDEFINED;
}

/* --- URL (VitaSurf): the URL Standard's parser, url.c ------------------ */

/* a JS string as UTF-8; a lone surrogate comes out as WTF-8, which url.c
   reads as U+FFFD */
static const char *url_arg(JSContext *ctx, JSValueConst v, size_t *len)
{
	return JS_ToCStringLen(ctx, len, v);
}

static JSValue url_str(JSContext *ctx, const struct url_buf *b)
{
	return JS_NewStringLen(ctx, b->p != NULL ? b->p : "", b->n);
}

/*
 * What a URL object reads, as an array: href, scheme, username,
 * password, host (null for none), port ("" for none), pathname, query
 * (null for none), fragment (null for none).
 */
static JSValue url_parts(JSContext *ctx, const struct url *u)
{
	struct url_buf b = { NULL, 0, 0 };
	JSValue a = JS_NewArray(ctx);
	char port[12];

	if (JS_IsException(a)) return a;
	if (!url_serialize(u, &b, false)) {
		url_buf_free(&b);
		JS_FreeValue(ctx, a);
		return JS_ThrowOutOfMemory(ctx);
	}
	JS_SetPropertyUint32(ctx, a, 0, url_str(ctx, &b));
	JS_SetPropertyUint32(ctx, a, 1, url_str(ctx, &u->scheme));
	JS_SetPropertyUint32(ctx, a, 2, url_str(ctx, &u->username));
	JS_SetPropertyUint32(ctx, a, 3, url_str(ctx, &u->password));
	JS_SetPropertyUint32(ctx, a, 4, u->host_null ? JS_NULL :
			     url_str(ctx, &u->host));
	port[0] = '\0';
	if (u->port >= 0) snprintf(port, sizeof(port), "%d", u->port);
	JS_SetPropertyUint32(ctx, a, 5, JS_NewString(ctx, port));
	if (!url_pathname(u, &b)) {
		url_buf_free(&b);
		JS_FreeValue(ctx, a);
		return JS_ThrowOutOfMemory(ctx);
	}
	JS_SetPropertyUint32(ctx, a, 6, url_str(ctx, &b));
	JS_SetPropertyUint32(ctx, a, 7, u->query_null ? JS_NULL :
			     url_str(ctx, &u->query));
	JS_SetPropertyUint32(ctx, a, 8, u->fragment_null ? JS_NULL :
			     url_str(ctx, &u->fragment));
	url_buf_free(&b);
	return a;
}

/* __vitaURLParse(input, base): the parts, or null when it is no URL */
static JSValue win_vita_url_parse(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	struct url base, u;
	const char *in, *bs;
	size_t n, bn;
	int rc = URL_OK;
	bool has_base = argc > 1 && !JS_IsUndefined(argv[1]);
	JSValue r;

	(void)this_val;
	if (argc < 1) return JS_NULL;
	url_init(&base);
	url_init(&u);
	if (has_base) {
		bs = url_arg(ctx, argv[1], &bn);
		if (bs == NULL) return JS_EXCEPTION;
		rc = url_parse(bs, bn, NULL, &base);
		JS_FreeCString(ctx, bs);
	}
	if (rc == URL_OK) {
		in = url_arg(ctx, argv[0], &n);
		if (in == NULL) {
			url_free(&base);
			return JS_EXCEPTION;
		}
		rc = url_parse(in, n, has_base ? &base : NULL, &u);
		JS_FreeCString(ctx, in);
	}
	url_free(&base);
	if (rc == URL_NOMEM) {
		url_free(&u);
		return JS_ThrowOutOfMemory(ctx);
	}
	r = rc == URL_OK ? url_parts(ctx, &u) : JS_NULL;
	url_free(&u);
	return r;
}

/* __vitaURLSet(href, part, value): the parts after that part's setter */
static JSValue win_vita_url_set(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct url u;
	const char *h, *v;
	size_t hn, vn;
	int32_t part = 0;
	int rc;
	JSValue r;

	(void)this_val;
	if (argc < 3 || JS_ToInt32(ctx, &part, argv[1]) < 0) return JS_EXCEPTION;
	h = url_arg(ctx, argv[0], &hn);
	if (h == NULL) return JS_EXCEPTION;
	url_init(&u);
	rc = url_parse(h, hn, NULL, &u);
	JS_FreeCString(ctx, h);
	if (rc != URL_OK) {
		url_free(&u);
		return JS_NULL;
	}
	v = url_arg(ctx, argv[2], &vn);
	if (v == NULL) {
		url_free(&u);
		return JS_EXCEPTION;
	}
	rc = url_set(&u, (enum url_part)part, v, vn);
	JS_FreeCString(ctx, v);
	if (rc == URL_NOMEM) {
		url_free(&u);
		return JS_ThrowOutOfMemory(ctx);
	}
	r = url_parts(ctx, &u);
	url_free(&u);
	return r;
}

/*
 * __vitaURLForm(query): the name-value pairs of an
 * application/x-www-form-urlencoded string, as one flat array.
 */
static JSValue win_vita_url_form(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	const char *s, *p, *end, *amp, *eq;
	size_t n;
	uint32_t k = 0;
	struct url_buf b = { NULL, 0, 0 };
	JSValue a;

	(void)this_val;
	if (argc < 1) return JS_NewArray(ctx);
	s = url_arg(ctx, argv[0], &n);
	if (s == NULL) return JS_EXCEPTION;
	a = JS_NewArray(ctx);
	for (p = s, end = s + n; p < end && !JS_IsException(a); p = amp + 1) {
		amp = memchr(p, '&', (size_t)(end - p));
		if (amp == NULL) amp = end;
		if (amp == p) continue;
		eq = memchr(p, '=', (size_t)(amp - p));
		if (eq == NULL) eq = amp;
		if (!url_form_decode(p, (size_t)(eq - p), &b)) break;
		JS_SetPropertyUint32(ctx, a, k++, url_str(ctx, &b));
		if (!url_form_decode(eq < amp ? eq + 1 : amp,
				     eq < amp ? (size_t)(amp - eq - 1) : 0, &b)) break;
		JS_SetPropertyUint32(ctx, a, k++, url_str(ctx, &b));
	}
	url_buf_free(&b);
	JS_FreeCString(ctx, s);
	return a;
}

/* __vitaURLFormString(list): the serialisation of a flat name-value array */
static JSValue win_vita_url_form_string(JSContext *ctx, JSValueConst this_val,
					int argc, JSValueConst *argv)
{
	struct url_buf b = { NULL, 0, 0 };
	int64_t len = 0, i;
	JSValue r;

	(void)this_val;
	if (argc < 1 || JS_GetLength(ctx, argv[0], &len) < 0) return JS_EXCEPTION;
	for (i = 0; i < len; i++) {
		JSValue v = JS_GetPropertyInt64(ctx, argv[0], i);
		const char *s;
		size_t n;
		bool ok;

		if (JS_IsException(v)) { url_buf_free(&b); return v; }
		s = JS_ToCStringLen(ctx, &n, v);
		JS_FreeValue(ctx, v);
		if (s == NULL) { url_buf_free(&b); return JS_EXCEPTION; }
		ok = (i == 0 || url_buf_append(&b, i % 2 ? "=" : "&", 1)) &&
			url_form_encode(s, n, &b);
		JS_FreeCString(ctx, s);
		if (!ok) { url_buf_free(&b); return JS_ThrowOutOfMemory(ctx); }
	}
	r = url_str(ctx, &b);
	url_buf_free(&b);
	return r;
}

/*
 * __vitaHTMLDDA(obj): marks obj as document.all is (VitaSurf): typeof
 * gives "undefined", it is false as a condition and == null, as the HTML
 * standard's [[IsHTMLDDA]] has it, so a page's "if (document.all)" does
 * not take a path written for Internet Explorer. Returns obj.
 */
static JSValue win_vita_html_dda(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	(void)this_val;
	if (argc < 1 || !JS_IsObject(argv[0])) {
		return JS_UNDEFINED;
	}
	JS_SetIsHTMLDDA(ctx, argv[0]);
	return JS_DupValue(ctx, argv[0]);
}

/*
 * el.dataset, a DOMStringMap (VitaSurf): its named properties are the
 * element's data-* attributes, as the HTML standard has them, answered
 * here from libdom. It had been a Proxy whose traps ran in script, a
 * call into the prelude and a getAttribute for every read, and
 * Object.keys() walked the attributes in script and took a descriptor
 * of each through another trap: cnn.com's analytics read every
 * element's dataset so, 18% of its profile in build 787's log. Writes
 * and deletes go through the prelude's own setAttribute and
 * removeAttribute (__vitaDatasetWrite, __vitaDatasetRemove), which
 * keep what attribute changes owe custom elements and observers.
 */
static JSClassID dataset_class_id;

static void dataset_finalizer(JSRuntime *rt, JSValue val)
{
	JSValue *el = JS_GetOpaque(val, dataset_class_id);

	if (el != NULL) {
		JS_FreeValueRT(rt, *el);
		js_free_rt(rt, el);
	}
}

static void dataset_mark(JSRuntime *rt, JSValueConst val,
			 JS_MarkFunc *mark_func)
{
	JSValue *el = JS_GetOpaque(val, dataset_class_id);

	if (el != NULL) {
		JS_MarkValue(rt, *el, mark_func);
	}
}

/*
 * A property name's attribute, "fooBar" to "data-foo-bar", in buf
 * (a new allocation when it does not fit, which the caller frees), or
 * NULL when no data attribute gives that name: a hyphen before an
 * ASCII lower-case letter is not in one.
 */
static char *dataset_attr_name(const char *name, size_t len, char *buf,
			       size_t size)
{
	size_t i, n = 5, need = 6;
	char *out = buf;

	for (i = 0; i < len; i++) {
		char c = name[i];

		if (c == '-' && i + 1 < len &&
		    name[i + 1] >= 'a' && name[i + 1] <= 'z') {
			return NULL;
		}
		need += (c >= 'A' && c <= 'Z') ? 2 : 1;
	}
	if (need > size) {
		out = malloc(need);
		if (out == NULL) {
			return NULL;
		}
	}
	memcpy(out, "data-", 5);
	for (i = 0; i < len; i++) {
		char c = name[i];

		if (c >= 'A' && c <= 'Z') {
			out[n++] = '-';
			out[n++] = (char)(c + 32);
		} else {
			out[n++] = c;
		}
	}
	out[n] = '\0';
	return out;
}

/* The element and the attribute a string-keyed property names. Returns
   the attribute's name (free with dataset_name_free), or NULL for a
   symbol, a name no data attribute gives, or no element. */
static char *dataset_lookup(JSContext *ctx, JSValueConst obj, JSAtom atom,
			    char *buf, size_t size, struct dom_node **node)
{
	JSValue *el = JS_GetOpaque(obj, dataset_class_id);
	JSValue key;
	const char *s;
	size_t len = 0;
	char *attr;

	*node = NULL;
	if (el == NULL) {
		return NULL;
	}
	key = JS_AtomToValue(ctx, atom);
	if (!JS_IsString(key)) {
		JS_FreeValue(ctx, key);
		return NULL;
	}
	s = JS_ToCStringLen(ctx, &len, key);
	JS_FreeValue(ctx, key);
	if (s == NULL) {
		return NULL;
	}
	attr = dataset_attr_name(s, len, buf, size);
	JS_FreeCString(ctx, s);
	if (attr == NULL) {
		return NULL;
	}
	*node = JS_GetOpaque(*el, node_class_id);
	if (!node_is_element(*node)) {
		*node = NULL;
		if (attr != buf) free(attr);
		return NULL;
	}
	return attr;
}

static void dataset_name_free(char *attr, char *buf)
{
	if (attr != NULL && attr != buf) {
		free(attr);
	}
}

static int dataset_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc,
				    JSValueConst obj, JSAtom atom)
{
	char buf[128], *attr;
	struct dom_node *node;
	dom_string *key, *val = NULL;

	attr = dataset_lookup(ctx, obj, atom, buf, sizeof(buf), &node);
	if (attr == NULL) {
		return 0;
	}
	vitasurf_js_attr_gets++;
	key = to_dom_string(attr);
	dataset_name_free(attr, buf);
	if (key == NULL) {
		return 0;
	}
	dom_element_get_attribute(node, key, &val);
	dom_string_unref(key);
	if (val == NULL) {
		return 0;
	}
	if (desc != NULL) {
		desc->flags = JS_PROP_C_W_E;
		desc->getter = JS_UNDEFINED;
		desc->setter = JS_UNDEFINED;
		desc->value = JS_NewStringLen(ctx, dom_string_data(val),
					      dom_string_byte_length(val));
	}
	dom_string_unref(val);
	return 1;
}

/* The supported property names: each data-* attribute in order whose
   name past "data-" has no ASCII capital, a hyphen and the lower-case
   letter after it made that letter's capital. */
static int dataset_get_own_property_names(JSContext *ctx,
					  JSPropertyEnum **ptab,
					  uint32_t *plen, JSValueConst obj)
{
	JSValue *el = JS_GetOpaque(obj, dataset_class_id);
	struct dom_node *node = el != NULL ?
		JS_GetOpaque(*el, node_class_id) : NULL;
	struct dom_namednodemap *map = NULL;
	JSPropertyEnum *tab;
	uint32_t len = 0, i, n = 0;

	*ptab = NULL;
	*plen = 0;
	if (!node_is_element(node) ||
	    dom_node_get_attributes(node, &map) != DOM_NO_ERR || map == NULL) {
		return 0;
	}
	dom_namednodemap_get_length(map, &len);
	tab = js_malloc(ctx, sizeof(*tab) * (len > 0 ? len : 1));
	if (tab == NULL) {
		dom_namednodemap_unref(map);
		return -1;
	}
	for (i = 0; i < len; i++) {
		struct dom_node *a = NULL;
		dom_string *name = NULL;
		const char *s;
		size_t sl, j, k;
		char sbuf[128], *out;
		bool ok = true;

		if (dom_namednodemap_item(map, i, &a) != DOM_NO_ERR ||
		    a == NULL) {
			continue;
		}
		dom_node_get_node_name(a, &name);
		dom_node_unref(a);
		if (name == NULL) {
			continue;
		}
		s = dom_string_data(name);
		sl = dom_string_byte_length(name);
		if (sl < 5 || memcmp(s, "data-", 5) != 0) {
			dom_string_unref(name);
			continue;
		}
		for (j = 5; j < sl; j++) {
			if (s[j] >= 'A' && s[j] <= 'Z') {
				ok = false;
				break;
			}
		}
		out = sl - 5 < sizeof(sbuf) ? sbuf : malloc(sl - 4);
		if (!ok || out == NULL) {
			if (out != NULL && out != sbuf) free(out);
			dom_string_unref(name);
			continue;
		}
		for (j = 5, k = 0; j < sl; j++) {
			if (s[j] == '-' && j + 1 < sl &&
			    s[j + 1] >= 'a' && s[j + 1] <= 'z') {
				out[k++] = (char)(s[++j] - 32);
			} else {
				out[k++] = s[j];
			}
		}
		tab[n].atom = JS_NewAtomLen(ctx, out, k);
		tab[n].is_enumerable = true;
		if (out != sbuf) free(out);
		dom_string_unref(name);
		if (tab[n].atom == JS_ATOM_NULL) {
			break;
		}
		n++;
	}
	dom_namednodemap_unref(map);
	*ptab = tab;
	*plen = n;
	return 0;
}

/* calls the prelude's writer or remover with the element, the property
   name and, for a write, the value */
static int dataset_call(JSContext *ctx, const char *fn, JSValueConst obj,
			JSAtom atom, JSValueConst val, int argc)
{
	JSValue *el = JS_GetOpaque(obj, dataset_class_id);
	JSValue f, r, argv[3];

	if (el == NULL) {
		return 0;
	}
	f = natives_get(ctx, fn);
	if (!JS_IsFunction(ctx, f)) {
		JS_FreeValue(ctx, f);
		return 0;
	}
	argv[0] = *el;
	argv[1] = JS_AtomToString(ctx, atom);
	argv[2] = val;
	r = JS_Call(ctx, f, JS_UNDEFINED, argc, argv);
	JS_FreeValue(ctx, argv[1]);
	JS_FreeValue(ctx, f);
	if (JS_IsException(r)) {
		return -1;
	}
	JS_FreeValue(ctx, r);
	return 1;
}

static bool atom_is_string(JSContext *ctx, JSAtom atom)
{
	JSValue v = JS_AtomToValue(ctx, atom);
	bool s = JS_IsString(v);

	JS_FreeValue(ctx, v);
	return s;
}

/* WebIDL's [[DefineOwnProperty]] for a named setter: a data descriptor
   sets the attribute, an accessor is refused; a symbol is ordinary */
static int dataset_define_own_property(JSContext *ctx, JSValueConst obj,
				       JSAtom atom, JSValueConst val,
				       JSValueConst getter, JSValueConst setter,
				       int flags)
{
	if (!atom_is_string(ctx, atom)) {
		return JS_DefineProperty(ctx, obj, atom, val, getter, setter,
					 flags | JS_PROP_NO_EXOTIC);
	}
	if ((flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) ||
	    !(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE))) {
		if (flags & JS_PROP_THROW) {
			JS_ThrowTypeError(ctx, "Failed to set a named property "
					  "on 'DOMStringMap': not a data "
					  "descriptor");
			return -1;
		}
		return 0;
	}
	return dataset_call(ctx, "__vitaDatasetWrite", obj, atom,
			    (flags & JS_PROP_HAS_VALUE) ? val : JS_UNDEFINED,
			    3) < 0 ? -1 : 1;
}

/* [[Set]]: the named setter for any string when the map is the
   receiver; otherwise, and for a symbol, a property of the receiver */
static int dataset_set_property(JSContext *ctx, JSValueConst obj, JSAtom atom,
				JSValueConst value, JSValueConst receiver,
				int flags)
{
	(void)flags;
	if (atom_is_string(ctx, atom) && JS_IsObject(receiver) &&
	    JS_VALUE_GET_PTR(receiver) == JS_VALUE_GET_PTR(obj)) {
		return dataset_call(ctx, "__vitaDatasetWrite", obj, atom,
				    value, 3) < 0 ? -1 : 1;
	}
	if (!JS_IsObject(receiver)) {
		return 0;
	}
	return JS_DefinePropertyValue(ctx, receiver, atom,
				      JS_DupValue(ctx, value),
				      JS_PROP_C_W_E | JS_PROP_THROW);
}

static int dataset_delete_property(JSContext *ctx, JSValueConst obj,
				   JSAtom atom)
{
	if (dataset_get_own_property(ctx, NULL, obj, atom) <= 0) {
		return 1;
	}
	return dataset_call(ctx, "__vitaDatasetRemove", obj, atom,
			    JS_UNDEFINED, 2) < 0 ? -1 : 1;
}

static JSClassExoticMethods dataset_exotic = {
	.get_own_property = dataset_get_own_property,
	.get_own_property_names = dataset_get_own_property_names,
	.delete_property = dataset_delete_property,
	.define_own_property = dataset_define_own_property,
	.set_property = dataset_set_property,
};

static JSClassDef dataset_class = {
	"DOMStringMap",
	.finalizer = dataset_finalizer,
	.gc_mark = dataset_mark,
	.exotic = &dataset_exotic,
};

/*
 * el.dataset's getter (VitaSurf): one DOMStringMap an element, kept
 * with its wrapper, made with the prototype interfaces.js leaves in
 * __vitaDatasetProto. The script getter it replaced made a closure and
 * looked the map up in a property of the element at every read, a
 * microsecond natively, twice what reading the map then cost.
 */
static JSValue node_get_dataset(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node = this_element(ctx, this_val);
	struct js_wrapper *w = NULL;
	JSValue obj, proto, *el;
	unsigned h;

	(void)argc;
	(void)argv;
	if (node == NULL) {
		return JS_ThrowTypeError(ctx, "Illegal invocation");
	}
	h = (unsigned)(((uintptr_t)node) >> 4) % WRAPPER_BUCKETS;
	if (thread != NULL) {
		jsthread *t;

		w = wrapper_of(thread, node, h);
		for (t = all_threads; w == NULL && t != NULL; t = t->all_next) {
			if (t != thread && t->ctx != NULL && !t->closed &&
			    t->heap == thread->heap) {
				w = wrapper_of(t, node, h);
			}
		}
	}
	if (w != NULL && JS_IsObject(w->dataset)) {
		return JS_DupValue(ctx, w->dataset);
	}
	proto = natives_get(ctx, "__vitaDatasetProto");
	obj = JS_IsObject(proto) ?
		JS_NewObjectProtoClass(ctx, proto, dataset_class_id) :
		JS_NewObjectClass(ctx, dataset_class_id);
	JS_FreeValue(ctx, proto);
	if (JS_IsException(obj)) {
		return obj;
	}
	el = js_malloc(ctx, sizeof(*el));
	if (el == NULL) {
		JS_FreeValue(ctx, obj);
		return JS_EXCEPTION;
	}
	*el = JS_DupValue(ctx, this_val);
	JS_SetOpaque(obj, el);
	if (w != NULL) {
		w->dataset = JS_DupValue(ctx, obj);
	}
	return obj;
}

/*
 * A live collection, an HTMLCollection or NodeList (VitaSurf): its
 * indexed properties are the items the prelude's function for it gives,
 * kept until the tree changes (the counters the prelude reads as
 * domGen() and treeGen()), and read here; a name the prototype chain
 * does not have is the collection's namedItem(), as WebIDL's named
 * properties are. It had been a Proxy whose get trap ran in script for
 * every read, with the index made a string and read back: a loop over
 * one read 13 times slower than over a static list, and Amazon's
 * jQuery cleanData, walking every element of a subtree so, had it a
 * tenth of its profile in build 793's log.
 */
static JSClassID live_coll_class_id;
static JSClassID doc_class_id, winprops_class_id;

struct live_coll {
	JSValue items;		/**< the prelude's function giving the items */
	JSValue cache;		/**< what it last gave, or undefined */
	JSValue getter;		/**< __vitaItems, for the prelude's own use */
	JSAtom getter_atom;	/**< its name */
	JSValue set;		/**< a select's options: the prelude's
				 * indexed setter, else undefined */
	uint32_t gen;		/**< the counter when it gave them */
	bool shape;		/**< kept by the tree's shape alone */
};

static void live_coll_finalizer(JSRuntime *rt, JSValue val)
{
	struct live_coll *lc = JS_GetOpaque(val, live_coll_class_id);

	if (lc != NULL) {
		JS_FreeValueRT(rt, lc->items);
		JS_FreeValueRT(rt, lc->cache);
		JS_FreeValueRT(rt, lc->getter);
		JS_FreeValueRT(rt, lc->set);
		JS_FreeAtomRT(rt, lc->getter_atom);
		js_free_rt(rt, lc);
	}
}

static void live_coll_mark(JSRuntime *rt, JSValueConst val,
			   JS_MarkFunc *mark_func)
{
	struct live_coll *lc = JS_GetOpaque(val, live_coll_class_id);

	if (lc != NULL) {
		JS_MarkValue(rt, lc->items, mark_func);
		JS_MarkValue(rt, lc->cache, mark_func);
		JS_MarkValue(rt, lc->getter, mark_func);
		JS_MarkValue(rt, lc->set, mark_func);
	}
}

/* the items as they are now, a new reference, or an exception */
static JSValue live_coll_items(JSContext *ctx, struct live_coll *lc)
{
	uint32_t g = lc->shape ? vita_tree_gen : vita_dom_gen;
	JSValue v;

	if (JS_IsUndefined(lc->cache) || lc->gen != g) {
		v = JS_Call(ctx, lc->items, JS_UNDEFINED, 0, NULL);
		if (JS_IsException(v)) {
			return v;
		}
		JS_FreeValue(ctx, lc->cache);
		lc->cache = v;
		lc->gen = g;
	}
	return JS_DupValue(ctx, lc->cache);
}

/* how QuickJS marks an atom that is an integer below 2^31
   (JS_ATOM_TAG_INT in quickjs.c) */
#define LIVE_ATOM_TAG_INT (1U << 31)

/*
 * Whether a property key is an array index, and which: 1, 0, or -1 for
 * an exception. An index below 2^31 is an integer atom, read from the
 * atom itself (JS_AtomToValue would make it a string); a larger one,
 * to 2^32 - 2, is its canonical decimal string, ten digits.
 */
static int live_coll_index(JSContext *ctx, JSAtom atom, uint32_t *idx)
{
	JSValue v;
	const char *s;
	size_t len = 0, i;
	uint64_t n = 0;
	int ret = 0;

	if (atom & LIVE_ATOM_TAG_INT) {
		*idx = atom & ~LIVE_ATOM_TAG_INT;
		return 1;
	}
	v = JS_AtomToValue(ctx, atom);
	if (!JS_IsString(v)) {
		JS_FreeValue(ctx, v);
		return JS_IsException(v) ? -1 : 0;
	}
	s = JS_ToCStringLen(ctx, &len, v);
	JS_FreeValue(ctx, v);
	if (s == NULL) {
		return -1;
	}
	if (len == 10 && s[0] >= '1' && s[0] <= '9') {
		for (i = 0; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
			n = n * 10 + (uint64_t)(s[i] - '0');
		}
		if (i == len && n <= 0xfffffffeu) {
			*idx = (uint32_t)n;
			ret = 1;
		}
	}
	JS_FreeCString(ctx, s);
	return ret;
}

/* the item at an index, a new reference, or undefined past the end */
static JSValue live_coll_item(JSContext *ctx, struct live_coll *lc,
			      uint32_t idx)
{
	JSValue a = live_coll_items(ctx, lc), v;

	if (JS_IsException(a)) {
		return a;
	}
	v = JS_GetPropertyUint32(ctx, a, idx);
	JS_FreeValue(ctx, a);
	return v;
}

/* namedItem(name) for a name the prototype chain does not have: a new
   reference to the element, or null when the collection has none */
static JSValue live_coll_named(JSContext *ctx, JSValueConst obj, JSAtom atom)
{
	JSValue proto, f, name, r;
	int has;

	if (!atom_is_string(ctx, atom)) {
		return JS_NULL;
	}
	proto = JS_GetPrototype(ctx, obj);
	if (JS_IsException(proto)) {
		return proto;
	}
	has = JS_IsObject(proto) ? JS_HasProperty(ctx, proto, atom) : 0;
	if (has != 0) {
		JS_FreeValue(ctx, proto);
		return has < 0 ? JS_EXCEPTION : JS_NULL;
	}
	f = JS_IsObject(proto) ? JS_GetPropertyStr(ctx, proto, "namedItem") :
		JS_UNDEFINED;
	JS_FreeValue(ctx, proto);
	if (JS_IsException(f)) {
		return f;
	}
	if (!JS_IsFunction(ctx, f)) {
		JS_FreeValue(ctx, f);
		return JS_NULL;
	}
	name = JS_AtomToString(ctx, atom);
	r = JS_Call(ctx, f, obj, 1, &name);
	JS_FreeValue(ctx, name);
	JS_FreeValue(ctx, f);
	if (!JS_IsException(r) && !JS_IsObject(r)) {
		JS_FreeValue(ctx, r);
		return JS_NULL;
	}
	return r;
}

static int indexed_set(JSContext *ctx, JSValueConst f, JSValueConst self,
		       uint32_t index, JSValueConst val);

static int live_coll_get_own_property(JSContext *ctx,
				      JSPropertyDescriptor *desc,
				      JSValueConst obj, JSAtom atom)
{
	struct live_coll *lc = JS_GetOpaque(obj, live_coll_class_id);
	uint32_t idx;
	JSValue v;
	int k;

	if (lc == NULL) {
		return 0;
	}
	k = live_coll_index(ctx, atom, &idx);
	if (k < 0) {
		return -1;
	}
	if (k > 0) {
		v = live_coll_item(ctx, lc, idx);
		if (JS_IsException(v)) {
			return -1;
		}
		if (JS_IsUndefined(v)) {
			return 0;
		}
		if (desc != NULL) {
			desc->flags = JS_PROP_ENUMERABLE |
				JS_PROP_CONFIGURABLE |
				(JS_IsUndefined(lc->set) ? 0 :
				 JS_PROP_WRITABLE);
			desc->value = v;
			desc->getter = JS_UNDEFINED;
			desc->setter = JS_UNDEFINED;
		} else {
			JS_FreeValue(ctx, v);
		}
		return 1;
	}
	/* the prelude's own way in, which a key listing leaves out */
	if (atom == lc->getter_atom) {
		if (desc != NULL) {
			desc->flags = JS_PROP_CONFIGURABLE;
			desc->value = JS_DupValue(ctx, lc->getter);
			desc->getter = JS_UNDEFINED;
			desc->setter = JS_UNDEFINED;
		}
		return 1;
	}
	v = live_coll_named(ctx, obj, atom);
	if (JS_IsException(v)) {
		return -1;
	}
	if (JS_IsNull(v)) {
		return 0;
	}
	if (desc != NULL) {
		desc->flags = JS_PROP_CONFIGURABLE |
			(JS_IsUndefined(lc->set) ? 0 : JS_PROP_ENUMERABLE);
		desc->value = v;
		desc->getter = JS_UNDEFINED;
		desc->setter = JS_UNDEFINED;
	} else {
		JS_FreeValue(ctx, v);
	}
	return 1;
}

/* the indices, then the names (the prelude's __vitaCollectionNames
   lists the ids and names the items answer to) */
static int live_coll_get_own_property_names(JSContext *ctx,
					    JSPropertyEnum **ptab,
					    uint32_t *plen, JSValueConst obj)
{
	struct live_coll *lc = JS_GetOpaque(obj, live_coll_class_id);
	JSPropertyEnum *tab;
	JSValue a, f, names = JS_UNDEFINED;
	int64_t n = 0, m = 0;
	uint32_t i, k = 0;

	*ptab = NULL;
	*plen = 0;
	if (lc == NULL) {
		return 0;
	}
	a = live_coll_items(ctx, lc);
	if (JS_IsException(a) || JS_GetLength(ctx, a, &n) < 0) {
		JS_FreeValue(ctx, a);
		return -1;
	}
	f = natives_get(ctx, "__vitaCollectionNames");
	if (JS_IsFunction(ctx, f)) {
		names = JS_Call(ctx, f, JS_UNDEFINED, 1, (JSValueConst *)&a);
		if (JS_IsException(names) ||
		    JS_GetLength(ctx, names, &m) < 0) {
			JS_FreeValue(ctx, f);
			JS_FreeValue(ctx, a);
			JS_FreeValue(ctx, names);
			return -1;
		}
	}
	JS_FreeValue(ctx, f);
	JS_FreeValue(ctx, a);
	tab = js_malloc(ctx, sizeof(*tab) * (size_t)(n + m > 0 ? n + m : 1));
	if (tab == NULL) {
		JS_FreeValue(ctx, names);
		return -1;
	}
	for (i = 0; i < (uint32_t)n; i++) {
		tab[k].atom = JS_NewAtomUInt32(ctx, i);
		tab[k].is_enumerable = true;
		if (tab[k].atom == JS_ATOM_NULL) {
			break;
		}
		k++;
	}
	for (i = 0; i < (uint32_t)m && k == (uint32_t)n + i; i++) {
		JSValue s = JS_GetPropertyUint32(ctx, names, i);

		tab[k].atom = JS_ValueToAtom(ctx, s);
		tab[k].is_enumerable = !JS_IsUndefined(lc->set);
		JS_FreeValue(ctx, s);
		if (tab[k].atom == JS_ATOM_NULL) {
			break;
		}
		k++;
	}
	JS_FreeValue(ctx, names);
	*ptab = tab;
	*plen = k;
	return 0;
}

/* an index is not defined on it; anything else is an ordinary
   property, as the Proxy's defineProperty trap had it */
static int live_coll_define_own_property(JSContext *ctx, JSValueConst obj,
					 JSAtom atom, JSValueConst val,
					 JSValueConst getter,
					 JSValueConst setter, int flags)
{
	struct live_coll *lc = JS_GetOpaque(obj, live_coll_class_id);
	uint32_t idx;
	int k = live_coll_index(ctx, atom, &idx);

	if (k < 0) {
		return -1;
	}
	if (k > 0 && lc != NULL && !JS_IsUndefined(lc->set) &&
	    (flags & JS_PROP_HAS_VALUE)) {
		return indexed_set(ctx, lc->set, obj, idx, val);
	}
	if (k > 0) {
		if (flags & JS_PROP_THROW) {
			JS_ThrowTypeError(ctx, "Failed to set an indexed "
					  "property on a collection: Indexed "
					  "property setter is not supported.");
			return -1;
		}
		return 0;
	}
	return JS_DefineProperty(ctx, obj, atom, val, getter, setter,
				 flags | JS_PROP_NO_EXOTIC);
}

/* [[Delete]]: an index or name it has is not deleted */
static int live_coll_delete_property(JSContext *ctx, JSValueConst obj,
				     JSAtom atom)
{
	int k = live_coll_get_own_property(ctx, NULL, obj, atom);

	return k < 0 ? -1 : !k;
}

static JSClassExoticMethods live_coll_exotic = {
	.get_own_property = live_coll_get_own_property,
	.get_own_property_names = live_coll_get_own_property_names,
	.delete_property = live_coll_delete_property,
	.define_own_property = live_coll_define_own_property,
};

static JSClassDef live_coll_class = {
	"LiveCollection",
	.finalizer = live_coll_finalizer,
	.gc_mark = live_coll_mark,
	.exotic = &live_coll_exotic,
};

/* ------------------------------------------------------------------------ */
/* Named access (VitaSurf): what WebIDL calls supported property names.
 *
 * form.email is the form's control of that name and form[0] its first,
 * document.login the form of that name, and window.menu the element whose
 * id is menu: older scripts, and inline handlers above all, reach the page
 * so. A form and the document answer before their prototypes do
 * ([LegacyOverrideBuiltIns]: a control named action hides form.action),
 * the window's named properties object after everything else the window
 * has.
 *
 * Nearly every property asked of them is no such name, so the names are
 * kept: each form's, and the document's, in a set gathered again only when
 * libdom says an element that may add one has come (dom_vita_set_named_gain).
 * A name in a set may have gone since; the prelude's function is asked for
 * what it is now, and says undefined. The prelude's own reads are not
 * answered with an element, since form.action there means the attribute.
 */
static uint32_t vita_doc_gain = 1, vita_ctl_gain = 1;
/* a control with a form attribute may belong to a form it is not in */
static bool vita_form_attr_seen;

static void named_gained(unsigned kinds)
{
	if (kinds & DOM_VITA_NAMED_DOCUMENT) {
		jsthread *t;

		vita_doc_gain++;
		/* a document no element of which has a name is an ordinary
		 * object, whose methods the interpreter finds at once */
		for (t = all_threads; t != NULL; t = t->all_next) {
			if (t->ctx != NULL && !t->doc_exotic &&
			    JS_IsObject(t->doc_val)) {
				t->doc_exotic = true;
				JS_SetExoticObject(t->doc_val, true);
			}
		}
	}
	if (kinds & DOM_VITA_NAMED_CONTROL) {
		vita_ctl_gain++;
	}
	if (kinds & DOM_VITA_NAMED_FORM_ATTR) {
		vita_form_attr_seen = true;
	}
}

static void name_set_clear(JSContext *ctx, struct name_set *s)
{
	unsigned i;

	for (i = 0; i < s->cap; i++) {
		if (s->tab[i] != JS_ATOM_NULL) {
			JS_FreeAtom(ctx, s->tab[i]);
			s->tab[i] = JS_ATOM_NULL;
		}
	}
	s->n = 0;
}

static void name_set_free(JSContext *ctx, struct name_set *s)
{
	unsigned i;

	name_set_clear(ctx, s);
	free(s->tab);
	for (i = 0; i < s->n_past; i++) {
		JS_FreeAtom(ctx, s->past[i]);
	}
	memset(s, 0, sizeof(*s));
}

static bool name_set_has(const struct name_set *s, JSAtom atom)
{
	unsigned i;

	if (s->n == 0) {
		return false;
	}
	for (i = (atom * 2654435761u) >> 7; ; i++) {
		JSAtom a = s->tab[i & (s->cap - 1)];

		if (a == atom) return true;
		if (a == JS_ATOM_NULL) return false;
	}
}

/* takes the atom */
static void name_set_add(JSContext *ctx, struct name_set *s, JSAtom atom)
{
	uint32_t index;
	unsigned i;

	if (atom == JS_ATOM_NULL || JS_AtomIsIndex(atom, &index) ||
	    name_set_has(s, atom)) {
		JS_FreeAtom(ctx, atom);
		return;
	}
	if (s->n * 2 >= s->cap) {
		unsigned cap = s->cap != 0 ? s->cap * 2 : 16, k;
		JSAtom *tab = calloc(cap, sizeof(*tab));

		if (tab == NULL) {
			JS_FreeAtom(ctx, atom);
			return;
		}
		for (k = 0; k < s->cap; k++) {
			if (s->tab[k] == JS_ATOM_NULL) continue;
			for (i = (s->tab[k] * 2654435761u) >> 7;
			     tab[i & (cap - 1)] != JS_ATOM_NULL; i++) {
			}
			tab[i & (cap - 1)] = s->tab[k];
		}
		free(s->tab);
		s->tab = tab;
		s->cap = cap;
	}
	for (i = (atom * 2654435761u) >> 7;
	     s->tab[i & (s->cap - 1)] != JS_ATOM_NULL; i++) {
	}
	s->tab[i & (s->cap - 1)] = atom;
	s->n++;
}

static void name_set_add_attr(JSContext *ctx, struct name_set *s,
			      struct dom_node *n, dom_string *attr)
{
	dom_string *v = NULL;

	if (dom_element_get_attribute(n, attr, &v) == DOM_NO_ERR &&
	    v != NULL) {
		if (dom_string_byte_length(v) > 0) {
			name_set_add(ctx, s, JS_NewAtomLen(ctx,
				dom_string_data(v), dom_string_byte_length(v)));
		}
		dom_string_unref(v);
	}
}

/* The names of the elements of a kind under root. */
static void name_set_walk(JSContext *ctx, struct name_set *s,
			  struct dom_node *root, unsigned kind)
{
	struct dom_node *n = NULL;

	while ((n = dom_node_vita_next_element(root, n)) != NULL) {
		if (dom_vita_named_kind(n) & kind) {
			dom_string *tag = dom_node_vita_local_name(n);

			name_set_add_attr(ctx, s, n, corestring_dom_name);
			/* the document answers to the ids of its images and
			 * objects alone */
			if (kind != DOM_VITA_NAMED_DOCUMENT ||
			    dom_string_byte_length(tag) == 3 ||
			    (dom_string_data(tag)[0] | 32) == 'o') {
				name_set_add_attr(ctx, s, n, corestring_dom_id);
			}
		}
	}
}

/* The document's names, gathered again if some may have come. */
static struct name_set *doc_names(jsthread *thread)
{
	struct name_set *s = &thread->doc_names;
	struct dom_node *doc = (struct dom_node *)thread_document(thread);

	if (doc == NULL) {
		return NULL;
	}
	if (s->key != doc || s->gain != vita_doc_gain) {
		name_set_clear(thread->ctx, s);
		s->key = doc;
		s->gain = vita_doc_gain;
		name_set_walk(thread->ctx, s, doc, DOM_VITA_NAMED_DOCUMENT);
		if (s->n == 0 && thread->doc_exotic) {
			thread->doc_exotic = false;
			JS_SetExoticObject(thread->doc_val, false);
		}
	}
	return s;
}

/* A form's names. */
static struct name_set *form_names(jsthread *thread, struct dom_node *form)
{
	struct name_set *s = NULL;
	struct dom_node *root = form, *up = NULL;
	unsigned i;

	for (i = 0; i < FORM_SETS; i++) {
		if (thread->form_names[i].key == form) {
			s = &thread->form_names[i];
			break;
		}
	}
	if (s == NULL) {
		s = &thread->form_names[thread->form_names_at++ % FORM_SETS];
		name_set_free(thread->ctx, s);
	} else if (s->gain == vita_ctl_gain) {
		return s;
	}
	name_set_clear(thread->ctx, s);
	s->key = form;
	s->gain = vita_ctl_gain;
	if (vita_form_attr_seen) {
		/* and what is outside it and names it */
		dom_node_ref(root);
		while (dom_node_get_parent_node(root, &up) == DOM_NO_ERR &&
		       up != NULL) {
			dom_node_unref(root);
			root = up;
			up = NULL;
		}
		dom_node_unref(root);
	}
	name_set_walk(thread->ctx, s, root, DOM_VITA_NAMED_CONTROL);
	/* a name a control had when it was asked for by it stays its */
	for (i = 0; i < s->n_past; i++) {
		name_set_add(thread->ctx, s,
			     JS_DupAtom(thread->ctx, s->past[i]));
	}
	return s;
}

/* Whether the script asking is the browser's own (the prelude's). */
static bool caller_is_prelude(JSContext *ctx)
{
	const char *f = JS_GetCallerFile(ctx);
	bool own = f != NULL && (strncmp(f, "<prelude", 8) == 0 ||
				 strcmp(f, "<intl>") == 0);

	JS_FreeCString(ctx, f);
	return own;
}

/* Ask the prelude what a name is now: NV[fn](self, name). */
static JSValue named_ask(JSContext *ctx, const char *fn, JSValueConst self,
			 JSAtom atom)
{
	JSValue f = natives_get(ctx, fn), argv[2], r;

	if (!JS_IsFunction(ctx, f)) {
		JS_FreeValue(ctx, f);
		return JS_UNDEFINED;
	}
	argv[0] = self;
	argv[1] = JS_AtomToValue(ctx, atom);
	r = JS_Call(ctx, f, JS_UNDEFINED, 2, argv);
	JS_FreeValue(ctx, argv[1]);
	JS_FreeValue(ctx, f);
	return r;
}

/* r, and what descriptor it makes: 1, or 0 for undefined. */
static int named_answer(JSContext *ctx, JSPropertyDescriptor *desc, JSValue r,
			int flags)
{
	if (JS_IsException(r)) {
		return -1;
	}
	if (JS_IsUndefined(r)) {
		return 0;
	}
	if (desc != NULL) {
		desc->flags = flags;
		desc->value = r;
		desc->getter = JS_UNDEFINED;
		desc->setter = JS_UNDEFINED;
	} else {
		JS_FreeValue(ctx, r);
	}
	return 1;
}

/* A FORM's own properties, and a SELECT's options by their index; the
 * other nodes are not exotic objects (wrap_node). */
static int node_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc,
				 JSValueConst obj, JSAtom atom)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *form = JS_GetOpaque(obj, node_class_id);
	struct name_set *s;
	uint32_t index;
	JSValue r;
	int got;

	if (thread == NULL || thread->ctx == NULL || form == NULL) {
		return 0;
	}
	if (JS_AtomIsIndex(atom, &index)) {
		return named_answer(ctx, desc,
				    named_ask(ctx, "__vitaFormAt", obj, atom),
				    JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE |
				    (node_is_select(form) ?
				     JS_PROP_WRITABLE : 0));
	}
	if (!node_is_form(form)) {
		return 0;
	}
	s = form_names(thread, form);
	if (!name_set_has(s, atom) || caller_is_prelude(ctx)) {
		return 0;
	}
	r = named_ask(ctx, "__vitaFormNamed", obj, atom);
	if (JS_IsObject(r) && JS_GetOpaque(r, node_class_id) != NULL) {
		unsigned i;

		/* the set again: the call may have had others take its place */
		s = form_names(thread, form);
		for (i = 0; i < s->n_past && s->past[i] != atom; i++) {
		}
		if (i == s->n_past) {
			if (i == FORM_PAST) {
				JS_FreeAtom(ctx, s->past[0]);
				memmove(s->past, s->past + 1,
					sizeof(s->past[0]) * (FORM_PAST - 1));
				i--;
				s->n_past--;
			}
			s->past[i] = JS_DupAtom(ctx, atom);
			s->n_past++;
		}
	}
	got = named_answer(ctx, desc, r, JS_PROP_CONFIGURABLE);
	return got;
}

/* A form lists its indices, as Chrome has it, and not its names. */
static int node_get_own_property_names(JSContext *ctx, JSPropertyEnum **ptab,
				       uint32_t *plen, JSValueConst obj)
{
	JSValue r = named_ask(ctx, "__vitaFormLength", obj, JS_ATOM_NULL);
	uint32_t n = 0, i;

	*ptab = NULL;
	*plen = 0;
	if (JS_IsException(r) || JS_ToUint32(ctx, &n, r) < 0) {
		JS_FreeValue(ctx, r);
		return -1;
	}
	JS_FreeValue(ctx, r);
	*ptab = js_malloc(ctx, sizeof(**ptab) * (n > 0 ? n : 1));
	if (*ptab == NULL) {
		return -1;
	}
	for (i = 0; i < n; i++) {
		(*ptab)[i].atom = JS_NewAtomUInt32(ctx, i);
		(*ptab)[i].is_enumerable = true;
	}
	*plen = n;
	return 0;
}

/* None of these has a setter: a name or an index they answer to is
 * refused, and anything else is an ordinary property. */
static int named_refused(JSContext *ctx, int flags)
{
	if (flags & JS_PROP_THROW) {
		JS_ThrowTypeError(ctx, "Failed to set a named property: Named "
				  "property setter is not supported.");
		return -1;
	}
	return 0;
}

/* NV[fn](self, index, value): a select's indexed setter */
static int indexed_set(JSContext *ctx, JSValueConst f, JSValueConst self,
		       uint32_t index, JSValueConst val)
{
	JSValue argv[3], r;

	argv[0] = self;
	argv[1] = JS_NewUint32(ctx, index);
	argv[2] = val;
	r = JS_Call(ctx, f, JS_UNDEFINED, 3, argv);
	if (JS_IsException(r)) {
		return -1;
	}
	JS_FreeValue(ctx, r);
	return 1;
}

static int node_define_own_property(JSContext *ctx, JSValueConst obj,
				    JSAtom atom, JSValueConst val,
				    JSValueConst getter, JSValueConst setter,
				    int flags)
{
	struct dom_node *node = JS_GetOpaque(obj, node_class_id);
	uint32_t index;
	int got = JS_AtomIsIndex(atom, &index) ? 1 :
		node_get_own_property(ctx, NULL, obj, atom);

	if (got == 1 && JS_AtomIsIndex(atom, &index) && node != NULL &&
	    node_is_select(node) && (flags & JS_PROP_HAS_VALUE)) {
		JSValue f = natives_get(ctx, "__vitaOptionSet");

		got = JS_IsFunction(ctx, f) ?
			indexed_set(ctx, f, obj, index, val) : 0;
		JS_FreeValue(ctx, f);
		return got;
	}
	if (got != 0) {
		return got < 0 ? -1 : named_refused(ctx, flags);
	}
	return JS_DefineProperty(ctx, obj, atom, val, getter, setter,
				 flags | JS_PROP_NO_EXOTIC);
}

static JSClassExoticMethods node_exotic = {
	.get_own_property = node_get_own_property,
	.get_own_property_names = node_get_own_property_names,
	.define_own_property = node_define_own_property,
};

/* The thread whose document or named properties object this is. */
static jsthread *named_owner(JSContext *ctx, JSValueConst obj, bool window)
{
	jsthread *t = JS_GetContextOpaque(ctx);
	void *p = JS_VALUE_GET_PTR(obj);

	if (t == NULL || (window ? t->winprops_obj : t->doc_obj) != p) {
		for (t = all_threads; t != NULL; t = t->all_next) {
			if ((window ? t->winprops_obj : t->doc_obj) == p) {
				break;
			}
		}
	}
	return t != NULL && t->ctx != NULL && !t->closed &&
		thread_document(t) != NULL ? t : NULL;
}

static int doc_get_own_property(JSContext *ctx, JSPropertyDescriptor *desc,
				JSValueConst obj, JSAtom atom)
{
	jsthread *thread = named_owner(ctx, obj, false);
	struct name_set *s = thread != NULL ? doc_names(thread) : NULL;

	if (s == NULL || !name_set_has(s, atom) || caller_is_prelude(ctx)) {
		return 0;
	}
	return named_answer(ctx, desc, named_ask(thread->ctx,
			"__vitaDocumentNamed", obj, atom),
			JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE);
}

static int doc_get_own_property_names(JSContext *ctx, JSPropertyEnum **ptab,
				      uint32_t *plen, JSValueConst obj)
{
	jsthread *thread = named_owner(ctx, obj, false);
	struct name_set *s = thread != NULL ? doc_names(thread) : NULL;
	JSAtom *names;
	unsigned i, k = 0, n = 0;

	*plen = 0;
	*ptab = js_malloc(ctx, sizeof(**ptab) * (s != NULL ? s->n + 1 : 1));
	if (*ptab == NULL) {
		return -1;
	}
	if (s == NULL || s->n == 0 || caller_is_prelude(ctx)) {
		return 0;
	}
	/* asked of a copy, as each question may gather the set again */
	names = malloc(sizeof(*names) * s->n);
	if (names == NULL) {
		return 0;
	}
	for (i = 0; i < s->cap; i++) {
		if (s->tab[i] != JS_ATOM_NULL) {
			names[k++] = JS_DupAtom(ctx, s->tab[i]);
		}
	}
	for (i = 0; i < k; i++) {
		if (doc_get_own_property(ctx, NULL, obj, names[i]) > 0) {
			(*ptab)[n].atom = names[i];
			(*ptab)[n++].is_enumerable = true;
		} else {
			JS_FreeAtom(ctx, names[i]);
		}
	}
	free(names);
	*plen = n;
	return 0;
}

static int doc_define_own_property(JSContext *ctx, JSValueConst obj,
				   JSAtom atom, JSValueConst val,
				   JSValueConst getter, JSValueConst setter,
				   int flags)
{
	int got = doc_get_own_property(ctx, NULL, obj, atom);

	if (got != 0) {
		return got < 0 ? -1 : named_refused(ctx, flags);
	}
	return JS_DefineProperty(ctx, obj, atom, val, getter, setter,
				 flags | JS_PROP_NO_EXOTIC);
}

static JSClassExoticMethods doc_exotic = {
	.get_own_property = doc_get_own_property,
	.get_own_property_names = doc_get_own_property_names,
	.define_own_property = doc_define_own_property,
};

static JSClassDef doc_class = {
	"HTMLDocument",
	.exotic = &doc_exotic,
};

/* The window's named properties object (WindowProperties), between
 * Window.prototype and EventTarget.prototype: asked only for what the
 * window has nothing of. */
static int winprops_get_own_property(JSContext *ctx,
				     JSPropertyDescriptor *desc,
				     JSValueConst obj, JSAtom atom)
{
	jsthread *thread = named_owner(ctx, obj, true);
	struct win_miss *m;
	struct name_set *s;
	uint32_t index;
	JSValue r;

	if (thread == NULL || JS_AtomIsIndex(atom, &index)) {
		return 0;
	}
	m = &thread->win_miss[atom % WIN_MISSES];
	if (m->atom == atom && m->id_gain == vita_id_gain &&
	    m->doc_gain == vita_doc_gain) {
		return 0;
	}
	s = doc_names(thread);
	if (s == NULL || !name_set_has(s, atom)) {
		JSValue v = JS_AtomToValue(ctx, atom);
		bool has = false;

		if (JS_IsString(v)) {
			const char *c = JS_ToCString(ctx, v);
			dom_string *key = to_dom_string(c);

			JS_FreeCString(ctx, c);
			if (key != NULL) {
				has = dom_string_byte_length(key) > 0 &&
					id_lookup(thread, key) != NULL;
				dom_string_unref(key);
			}
		}
		JS_FreeValue(ctx, v);
		if (!has) {
			JS_FreeAtom(thread->ctx, m->atom);
			m->atom = JS_DupAtom(thread->ctx, atom);
			m->id_gain = vita_id_gain;
			m->doc_gain = vita_doc_gain;
			return 0;
		}
	}
	if (caller_is_prelude(ctx)) {
		return 0;
	}
	r = named_ask(thread->ctx, "__vitaWindowNamed", obj, atom);
	return named_answer(ctx, desc, r,
			    JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
}

static int winprops_define_own_property(JSContext *ctx, JSValueConst obj,
					JSAtom atom, JSValueConst val,
					JSValueConst getter,
					JSValueConst setter, int flags)
{
	(void)obj; (void)atom; (void)val; (void)getter; (void)setter;
	return named_refused(ctx, flags);
}

static JSClassExoticMethods winprops_exotic = {
	.get_own_property = winprops_get_own_property,
	.define_own_property = winprops_define_own_property,
};

static JSClassDef winprops_class = {
	"WindowProperties",
	.exotic = &winprops_exotic,
};

/* __vitaWindowProperties(proto) -> this window's, made once */
static JSValue win_vita_window_properties(JSContext *ctx,
					  JSValueConst this_val, int argc,
					  JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue obj, tag, sym;
	JSAtom a;

	(void)this_val;
	if (thread == NULL || thread->winprops_obj != NULL || argc < 1) {
		return JS_UNDEFINED;
	}
	obj = JS_NewObjectProtoClass(ctx, argv[0], winprops_class_id);
	if (JS_IsException(obj)) {
		return obj;
	}
	JS_SetExoticObject(obj, false);
	sym = JS_GetGlobalObject(ctx);
	tag = JS_GetPropertyStr(ctx, sym, "Symbol");
	JS_FreeValue(ctx, sym);
	sym = JS_GetPropertyStr(ctx, tag, "toStringTag");
	JS_FreeValue(ctx, tag);
	a = JS_ValueToAtom(ctx, sym);
	JS_FreeValue(ctx, sym);
	JS_DefinePropertyValue(ctx, obj, a,
			       JS_NewString(ctx, "WindowProperties"),
			       JS_PROP_CONFIGURABLE);
	JS_FreeAtom(ctx, a);
	JS_SetExoticObject(obj, true);
	thread->winprops_obj = JS_VALUE_GET_PTR(obj);
	return obj;
}

/* A thread going lets go of the names it kept. */
static void named_free(jsthread *thread)
{
	unsigned i;

	name_set_free(thread->ctx, &thread->doc_names);
	for (i = 0; i < FORM_SETS; i++) {
		name_set_free(thread->ctx, &thread->form_names[i]);
	}
	for (i = 0; i < WIN_MISSES; i++) {
		JS_FreeAtom(thread->ctx, thread->win_miss[i].atom);
		thread->win_miss[i].atom = JS_ATOM_NULL;
	}
	JS_FreeValue(thread->ctx, thread->doc_val);
	thread->doc_val = JS_UNDEFINED;
	thread->winprops_obj = NULL;
}

/*
 * this.__vitaItems(): the collection's items as they are now. this can
 * be a Proxy over the collection (document.all is one) or an object
 * made from it, as the closure this was found it for either.
 */
static JSValue win_vita_live_items(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	struct live_coll *lc = JS_GetOpaque(this_val, live_coll_class_id);
	JSValue o = JS_DupValue(ctx, this_val), next;
	int steps;

	(void)argc;
	(void)argv;
	for (steps = 0; lc == NULL && steps < 32 && JS_IsObject(o); steps++) {
		next = JS_IsProxy(o) ? JS_GetProxyTarget(ctx, o) :
			JS_GetPrototype(ctx, o);
		JS_FreeValue(ctx, o);
		if (JS_IsException(next)) {
			return next;
		}
		o = next;
		lc = JS_GetOpaque(o, live_coll_class_id);
	}
	JS_FreeValue(ctx, o);
	if (lc == NULL) {
		return JS_ThrowTypeError(ctx, "Illegal invocation");
	}
	return live_coll_items(ctx, lc);
}

/* __vitaLiveCollection(proto, items, shapeOnly) */
static JSValue win_vita_live_collection(JSContext *ctx, JSValueConst this_val,
					int argc, JSValueConst *argv)
{
	struct live_coll *lc;
	JSValue obj;

	(void)this_val;
	if (argc < 2 || !JS_IsObject(argv[0]) ||
	    !JS_IsFunction(ctx, argv[1])) {
		return JS_ThrowTypeError(ctx, "a prototype and a function "
					 "expected");
	}
	obj = JS_NewObjectProtoClass(ctx, argv[0], live_coll_class_id);
	if (JS_IsException(obj)) {
		return obj;
	}
	lc = js_malloc(ctx, sizeof(*lc));
	if (lc == NULL) {
		JS_FreeValue(ctx, obj);
		return JS_EXCEPTION;
	}
	lc->items = JS_DupValue(ctx, argv[1]);
	lc->cache = JS_UNDEFINED;
	lc->getter = natives_get(ctx, "__vitaLiveItems");
	lc->getter_atom = JS_NewAtom(ctx, "__vitaItems");
	lc->gen = 0;
	lc->shape = argc > 2 && JS_ToBool(ctx, argv[2]);
	lc->set = argc > 3 ? JS_DupValue(ctx, argv[3]) : JS_UNDEFINED;
	JS_SetOpaque(obj, lc);
	return obj;
}

/*
 * __vitaOwnKeyCount(a): how many own enumerable string-keyed properties
 * an Array has, indices included, or -1 for anything but an Array
 * (VitaSurf). The structured clone copies an array's indices in a loop
 * and its other properties only when this says it has more than the
 * indices it found: for-in made a string of every index and read the
 * element back by it, three times as long, and was 6% of the Guardian's
 * script in build 835's log. The engine's index keys are numbers, not
 * strings, so counting them makes none.
 */
static JSValue win_vita_own_key_count(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	JSPropertyEnum *tab = NULL;
	uint32_t len = 0;

	(void)this_val;
	if (argc < 1 || !JS_IsArray(argv[0]))
		return JS_NewInt32(ctx, -1);
	if (JS_GetOwnPropertyNames(ctx, &tab, &len, argv[0],
			JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
		return JS_EXCEPTION;
	JS_FreePropertyEnum(ctx, tab, len);
	return JS_NewUint32(ctx, len);
}

/*
 * __vitaPlainObject(v): whether v is an ordinary object (no proxy, array,
 * function or platform object) whose prototype is null or an object whose
 * own prototype is null, a realm's Object.prototype (VitaSurf). The
 * structured clone copies such an object's own enumerable properties
 * without asking what it is: it had made the object's toString tag a
 * string and compared it with thirty names, then tested it against every
 * interface, for each object of an ad library's messages. An interface's
 * instance has a longer chain, its interface's prototype first.
 */
#define VITA_CLASS_OBJECT 1	/* JS_CLASS_OBJECT in quickjs.c */
static JSValue win_vita_plain_object(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	JSValue p, pp;
	bool plain;

	(void)this_val;
	if (argc < 1 || JS_GetClassID(argv[0]) != VITA_CLASS_OBJECT)
		return JS_FALSE;
	p = JS_GetPrototype(ctx, argv[0]);
	if (JS_IsException(p))
		return p;
	if (JS_IsNull(p))
		return JS_TRUE;
	plain = false;
	if (JS_GetClassID(p) == VITA_CLASS_OBJECT) {
		pp = JS_GetPrototype(ctx, p);
		plain = JS_IsNull(pp);
		JS_FreeValue(ctx, pp);
	}
	JS_FreeValue(ctx, p);
	return JS_NewBool(ctx, plain);
}

/*
 * __vitaScriptForceAsync(el[, false]): a script element's force async, as
 * the HTML standard calls it (libdom's NON_BLOCKING flag), and with
 * false, cleared, as the async IDL attribute's setter clears it
 * (VitaSurf): a script a page inserts with async set to false runs in
 * the order it was inserted, with the others so inserted, where every
 * inserted script had run as soon as it came, and YouTube's module
 * loader, which inserts its modules so, ran one before the module its
 * class extends (build 1027's log, "parent class must be constructor").
 */
static JSValue win_vita_script_force_async(JSContext *ctx,
		JSValueConst this_val, int argc, JSValueConst *argv)
{
	struct dom_node *node;
	dom_html_element_type tag;
	dom_html_script_element_flags flags;

	(void)this_val;
	if (argc < 1)
		return JS_FALSE;
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL ||
	    dom_html_element_get_tag_type(node, &tag) != DOM_NO_ERR ||
	    tag != DOM_HTML_ELEMENT_TYPE_SCRIPT ||
	    dom_html_script_element_get_flags(
		    (dom_html_script_element *) node, &flags) != DOM_NO_ERR)
		return JS_FALSE;
	if (argc > 1 && !JS_ToBool(ctx, argv[1])) {
		flags &= ~DOM_HTML_SCRIPT_ELEMENT_FLAG_NON_BLOCKING;
		(void) dom_html_script_element_set_flags(
			(dom_html_script_element *) node, flags);
	}
	return JS_NewBool(ctx,
			(flags & DOM_HTML_SCRIPT_ELEMENT_FLAG_NON_BLOCKING) != 0);
}

/* the time to the scheduler's next callback, in ms, at most 50, which
 * each frontend's scheduler gives (VitaSurf) */
int vitasurf_schedule_free_ms(void) __attribute__((weak));

/* __vitaIdleMs(): how long the event loop has nothing due, for
 * requestIdleCallback's idle periods (VitaSurf) */
static JSValue win_vita_idle_ms(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	(void)this_val;
	(void)argc;
	(void)argv;
	return JS_NewInt32(ctx, vitasurf_schedule_free_ms != NULL ?
			vitasurf_schedule_free_ms() : 50);
}

/* __vitaIsNode(v): whether v is a node wrapper (VitaSurf) */
static JSValue win_vita_is_node(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	(void)ctx;
	(void)this_val;
	return JS_NewBool(ctx, argc > 0 &&
			  JS_GetOpaque(argv[0], node_class_id) != NULL);
}

/*
 * __vitaNodeProtos(table): the prototypes each kind of node is given
 * (VitaSurf; see node_proto_for), from vita/js/nodes.js. The nodes the
 * prelude had already been handed still have the class's prototype, and
 * take theirs now; one a script has given another (an upgraded custom
 * element) keeps it.
 */
static JSValue win_vita_node_protos(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	static const char *const keys[NP_COUNT] = {
		"element", "html", "unknown", "svg", "text", "cdata",
		"comment", "pi", "fragment", "shadow", "doctype", "document",
		"byName"
	};
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue v, cls, cur, p;
	unsigned h;
	int i;
	struct js_wrapper *w;

	(void)this_val;
	if (thread == NULL || argc < 1 || !JS_IsObject(argv[0])) {
		return JS_FALSE;
	}
	for (i = 0; i < NP_COUNT; i++) {
		v = JS_GetPropertyStr(ctx, argv[0], keys[i]);
		if (JS_IsException(v)) {
			return v;
		}
		if (!JS_IsObject(v)) {
			JS_FreeValue(ctx, v);
			node_protos_free(thread);
			return JS_ThrowTypeError(ctx, "node prototype %s missing",
						 keys[i]);
		}
		JS_FreeValue(ctx, thread->node_protos[i]);
		thread->node_protos[i] = v;
	}
	cls = JS_GetClassProto(ctx, node_class_id);
	for (h = 0; h < WRAPPER_BUCKETS; h++) {
		for (w = thread->wrappers[h]; w != NULL; w = w->next) {
			cur = JS_GetPrototype(ctx, w->obj);
			if (JS_IsObject(cur) &&
			    JS_VALUE_GET_PTR(cur) == JS_VALUE_GET_PTR(cls)) {
				p = node_proto_for(ctx, thread, w->node);
				if (JS_IsObject(p)) {
					JS_SetPrototype(ctx, w->obj, p);
				}
				JS_FreeValue(ctx, p);
			}
			JS_FreeValue(ctx, cur);
		}
	}
	JS_FreeValue(ctx, cls);
	return JS_TRUE;
}

/* __vitaSetLocation(loc): what location gives from now on, for a worker,
 * whose location is a WorkerLocation */
static JSValue win_vita_set_location(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	if (thread == NULL || argc < 1 || !JS_IsObject(argv[0])) {
		return JS_UNDEFINED;
	}
	JS_FreeValue(ctx, thread->location_obj);
	thread->location_obj = JS_DupValue(ctx, argv[0]);
	return JS_UNDEFINED;
}

static JSValue win_set_location(JSContext *ctx, JSValueConst this_val,
				JSValueConst v)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *s;
	JSValue r;

	(void)this_val;
	/*
	 * An object is what the page gets back from the getter, so
	 * "location = location" must not be read as a URL.
	 */
	if (JS_IsObject(v)) {
		return JS_UNDEFINED;
	}
	s = JS_ToCString(ctx, v);
	r = win_navigate(ctx, thread, s);
	if (s) JS_FreeCString(ctx, s);
	return r;
}

/** Put the location object on an object under an accessor, so that
 * assigning to it navigates. */
static void install_location(JSContext *ctx, JSValueConst on, JSValue loc)
{
	JSAtom name = JS_NewAtom(ctx, "location");
	jsthread *thread = JS_GetContextOpaque(ctx);

	if (thread != NULL && JS_IsUndefined(thread->location_obj)) {
		thread->location_obj = loc;
	} else {
		JS_FreeValue(ctx, loc);
	}
	JS_DefinePropertyGetSet(ctx, on, name,
		JS_NewCFunction2(ctx, (JSCFunction *)win_get_location,
				 "get location", 0, JS_CFUNC_getter, 0),
		JS_NewCFunction2(ctx, (JSCFunction *)win_set_location,
				 "set location", 1, JS_CFUNC_setter, 0),
		JS_PROP_ENUMERABLE);
	JS_FreeAtom(ctx, name);
}

static JSValue loc_assign(JSContext *ctx, JSValueConst this_val,
			  int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *s;
	JSValue r;

	(void)this_val;
	if (argc < 1) return JS_UNDEFINED;
	s = JS_ToCString(ctx, argv[0]);
	r = win_navigate(ctx, thread, s);
	if (s) JS_FreeCString(ctx, s);
	return r;
}

static const JSCFunctionListEntry location_proto[] = {
	JS_CGETSET_DEF("href", loc_get_href, loc_set_href),
	JS_CFUNC_DEF("assign", 1, loc_assign),
	JS_CFUNC_DEF("replace", 1, loc_assign),
};

/*
 * Home Assistant chooses its build in page script, from navigator.userAgent:
 * Chrome 129 or later and the like get frontend_latest, and anything else,
 * this device's own string included, gets frontend_es5, which is bigger and
 * transpiled for engines older than QuickJS. A page that preloads
 * /frontend_latest/ is Home Assistant's, and script on it is told a current
 * Chrome. Requests keep the device's string (VitaSurf).
 */
static const char ha_modern_ua[] =
	"Mozilla/5.0 (X11; Linux armv7l) AppleWebKit/537.36 "
	"(KHTML, like Gecko) Chrome/140.0.0.0 Safari/537.36";

static bool page_is_home_assistant(jsthread *thread)
{
	unsigned int i;

	if (thread == NULL || thread->htmlc == NULL) {
		return false;
	}
	for (i = 0; i < thread->htmlc->scripts_count; i++) {
		struct html_script *sc = &thread->htmlc->scripts[i];

		if (sc->type == HTML_SCRIPT_PRELOAD && sc->asked != NULL &&
		    strstr(nsurl_access(sc->asked), "/frontend_latest/") !=
				NULL) {
			return true;
		}
	}
	return false;
}

static JSValue nav_get_user_agent(JSContext *ctx, JSValueConst this_val)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);

	(void)this_val;
	if (nsoption_bool(ha_latest) && page_is_home_assistant(thread)) {
		if (!thread->told_modern_ua) {
			thread->told_modern_ua = true;
			vita_log("qjs: a Home Assistant page: script is told "
				 "Chrome 140, so it loads frontend_latest");
		}
		return JS_NewString(ctx, ha_modern_ua);
	}
	return JS_NewString(ctx, user_agent_string());
}

/* the platform the user agent names: Chrome for Android's while the
 * request_mobile_sites option sends its string (VitaSurf) */
static JSValue nav_get_platform(JSContext *ctx, JSValueConst this_val)
{
	(void)this_val;
	return JS_NewString(ctx, nsoption_bool(request_mobile_sites) ?
			    "Linux armv8l" : "PlayStation Vita");
}

static const JSCFunctionListEntry navigator_proto[] = {
	JS_CGETSET_DEF("userAgent", nav_get_user_agent, NULL),
	/* configurable, so vita/js/singletons.js can move them to
	   Navigator.prototype, where a browser has them */
	JS_PROP_STRING_DEF("appName", "Netscape", JS_PROP_CONFIGURABLE),
	JS_PROP_STRING_DEF("appCodeName", "Mozilla", JS_PROP_CONFIGURABLE),
	JS_CGETSET_DEF("platform", nav_get_platform, NULL),
	JS_PROP_STRING_DEF("product", "Gecko", JS_PROP_CONFIGURABLE),
};

/* --- timers --- */

static void timer_callback(void *p);

/*
 * The nesting level of the timer whose callback is running, 0 when none
 * is (VitaSurf). The HTML standard waits at least 4 ms only for a timer
 * set more than five timers deep; every timer had waited at least 10 ms,
 * so a chain of zero timers, or of the MessageChannel messages React's
 * scheduler yields with, idled 10 ms a step, and one set for 1 ms ran
 * after one set for 3 ms before it. tests/js/timers.html.
 */
static int timer_level_now;

/* how long a timer of this level, asked for this delay, waits */
static int timer_wait(int asked_ms, int level)
{
	if (asked_ms < 0) {
		asked_ms = 0;
	}
	if (level > 5 && asked_ms < 4) {
		asked_ms = 4;
	}
	return asked_ms;
}

/*
 * Let a timer go once it is spent or cleared (VitaSurf). They stayed on
 * the thread's list with their callbacks and arguments, and so whatever
 * those closed over, until the page closed: a page that sets a timer a
 * frame held every one it had ever set, and clearTimeout walked them all.
 */
static void timer_free(jsthread *thread, struct js_timer *t)
{
	struct js_timer **pp;

	for (pp = &thread->timers; *pp != NULL; pp = &(*pp)->next) {
		if (*pp == t) {
			*pp = t->next;
			break;
		}
	}
	guit->misc->schedule(-1, timer_callback, t);
	JS_FreeValue(thread->ctx, t->func);
	JS_FreeValue(thread->ctx, t->args);
	free(t);
}

static JSValue win_set_timer(JSContext *ctx, JSValueConst this_val,
			     int argc, JSValueConst *argv, int repeat)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct js_timer *t;
	int32_t ms = 0;

	JSValue code = JS_UNDEFINED;

	(void)this_val;
	if (thread == NULL || argc < 1) {
		return JS_NewInt32(ctx, 0);
	}
	/* the delay as WebIDL's long has it: a NaN is 0, and a valueOf
	   that throws throws here */
	if (argc >= 2 && JS_ToInt32(ctx, &ms, argv[1]) < 0) {
		return JS_EXCEPTION;
	}
	/*
	 * A string is code to run when the timer fires (VitaSurf). Old
	 * pages write setTimeout("go()", 500); a captive portal's
	 * "Please wait" page redirected that way and sat there, because
	 * anything but a function was dropped.
	 */
	if (!JS_IsFunction(ctx, argv[0])) {
		const char *s;

		code = JS_ToString(ctx, argv[0]);
		if (JS_IsException(code)) {
			return JS_EXCEPTION;
		}
		/* rare, and usually the redirect a stuck page wanted */
		s = JS_ToCString(ctx, code);
		if (s != NULL) {
			vita_log("qjs: %s given code as a string: '%.100s'",
				 repeat ? "setInterval" : "setTimeout", s);
			JS_FreeCString(ctx, s);
		}
	}
	t = calloc(1, sizeof(*t));
	if (t == NULL) {
		JS_FreeValue(ctx, code);
		return JS_NewInt32(ctx, 0);
	}
	t->thread = thread;
	t->func = JS_IsUndefined(code) ? JS_DupValue(ctx, argv[0]) : code;
	t->args = JS_UNDEFINED;
	/* setTimeout(fn, ms, a, b) calls fn(a, b) */
	if (argc > 2 && JS_IsUndefined(code)) {
		t->args = JS_NewArray(ctx);
		if (!JS_IsException(t->args)) {
			int i;

			for (i = 2; i < argc; i++) {
				JS_SetPropertyUint32(ctx, t->args, i - 2,
						     JS_DupValue(ctx, argv[i]));
			}
		} else {
			t->args = JS_UNDEFINED;
		}
	}
	t->asked_ms = ms;
	t->level = timer_level_now + 1;
	ms = timer_wait(ms, timer_level_now);
	t->repeat = repeat != 0;
	t->handle = next_timer_handle++;
	t->next = thread->timers;
	thread->timers = t;

	guit->misc->schedule(ms, timer_callback, t);
	return JS_NewInt32(ctx, t->handle);
}

/*
 * __vitaQueueTask(fn): run fn as a task of its own, as soon as the
 * browser is free (VitaSurf). The prelude delivers MessageChannel and
 * postMessage messages this way: a browser queues them as tasks, with no
 * timer's wait and no timer nesting, and through the page's setTimeout
 * they went through whatever the page had put in its place.
 */
static JSValue win_vita_queue_task(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct js_timer *t;

	(void)this_val;
	if (thread == NULL || argc < 1 || !JS_IsFunction(ctx, argv[0])) {
		return JS_UNDEFINED;
	}
	t = calloc(1, sizeof(*t));
	if (t == NULL) {
		return JS_ThrowOutOfMemory(ctx);
	}
	t->thread = thread;
	t->func = JS_DupValue(ctx, argv[0]);
	t->args = JS_UNDEFINED;
	t->task = true;
	t->handle = -1;
	t->next = thread->timers;
	thread->timers = t;
	guit->misc->schedule(0, timer_callback, t);
	return JS_UNDEFINED;
}

static JSValue win_set_timeout(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	C_WHERE;
	return win_set_timer(ctx, this_val, argc, argv, 0);
}

static JSValue win_set_interval(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	C_WHERE;
	return win_set_timer(ctx, this_val, argc, argv, 1);
}

static JSValue win_clear_timer(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct js_timer *t;
	int32_t handle = 0;

	(void)this_val;
	if (thread == NULL || argc < 1) return JS_UNDEFINED;
	if (JS_ToInt32(ctx, &handle, argv[0]) < 0) {
		return JS_EXCEPTION;
	}
	if (handle <= 0) {
		return JS_UNDEFINED;
	}
	for (t = thread->timers; t != NULL; t = t->next) {
		if (t->handle == handle && !t->dead) {
			t->dead = true;
			if (t->running) {
				/* its callback lets it go when it returns */
				guit->misc->schedule(-1, timer_callback, t);
			} else {
				timer_free(thread, t);
			}
			break;
		}
	}
	return JS_UNDEFINED;
}

/* ------------------------------------------------------------------------ */
/* Deadline management around calls into script                             */

/*
 * The deadline of a script with no time limit (VitaSurf): one that never
 * comes, rather than none, so that the interrupt still keeps transfers
 * moving, takes profile samples and lets Circle stop the script. A
 * deadline of zero means no script is running and skips all of that.
 */
#define DEADLINE_NEVER UINT64_MAX

/*
 * Arm the deadline afresh without opening a nesting level. Compiling is
 * not interruptible -- QuickJS's parser never calls the interrupt
 * handler -- so a bundle that takes longer to compile than the whole
 * budget must not have that time charged against its run.
 */
/*
 * How many seconds the next piece of work gets. Less each time this
 * page has had a script stopped.
 *
 * Twenty seconds is a long time to let a script run, and it is meant to
 * be generous enough that a page doing real work on a slow processor is
 * never cut off. A page that has already had a script stopped is not
 * that page: on YouTube two scripts each ran the full twenty seconds
 * and were killed, forty seconds of a hundred-and-six second load that
 * produced nothing, and the page rendered anyway. So halve it after
 * each one, down to five seconds, which bounds what a runaway costs
 * without touching a page that never overruns -- and almost none do.
 */
static unsigned budget_secs(jsthread *thread)
{
	unsigned secs, halvings;

	if (thread->heap->timeout <= 0) {
		return 0;
	}
	secs = (unsigned)thread->heap->timeout;
	halvings = thread->scripts_killed;
	if (halvings > 2) {
		halvings = 2;
	}
	secs >>= halvings;
#ifdef __vita__
	/* never below five seconds on the device, however many scripts
	 * have been stopped; the native harness keeps what it was given
	 * so a test can drive a budget of one second (VitaSurf) */
	if (secs < 5) {
		secs = 5;
	}
#endif
	if (secs == 0) {
		secs = 1;
	}
	return secs;
}

static void rearm_deadline(jsthread *thread)
{
	unsigned secs = budget_secs(thread);


	thread->aborting = false;
	thread->overrun_count = 0;
	thread->overrun_said_ms = 0;
	/* The handler belongs to the heap, and whichever thread was made
	 * last took it; a page's scripts run under their own (VitaSurf). */
	if (thread->heap->interrupt_thread != thread) {
		JS_SetInterruptHandler(thread->heap->rt, qjs_interrupt, thread);
		thread->heap->interrupt_thread = thread;
	}
	/* the profile's clock starts with the script, not the idle before */
	prof_last_ms = prof_last_call_ms = now_ms();
	if (secs != 0) {
		thread->deadline_ms = now_ms() + (uint64_t)secs * 1000;
	} else {
		thread->deadline_ms = DEADLINE_NEVER;
	}
}

/*
 * These nest. Script reaches back into C and C calls into script again
 * all the time -- a listener run from dispatchEvent(), a module settled
 * inside the script that imported it -- and each of those is part of the
 * work the outer script is doing, not a new piece of work with a budget
 * of its own. Without the depth count an inner call re-armed the
 * deadline, handing the outer script another twenty seconds every time
 * it fired an event, and its end_script then cleared the deadline
 * outright, leaving the rest of that script with no budget at all.
 * Draining microtasks belongs to the outermost call for the same
 * reason: that is where a script actually finishes.
 */
/*
 * Wall time inside script, from the outermost entry only, so that a
 * listener called from a script is not counted twice. The page profile
 * reads it: without this the only script time recorded was what a
 * <script> element ran during the parse, and a page that does its work
 * from timers and events -- which is most of them now -- showed a load
 * of a minute and a half with five hundred milliseconds accounted for.
 */
static uint64_t script_entered_ms;

/*
 * Why we are in JavaScript (VitaSurf), so that the script bucket can be
 * split by it. A build 369 log puts 4618 ms of a 7878 ms YouTube load
 * in that bucket while the load event accounts for 1906 ms of it in
 * script elements; the remaining 2.7 s is entered some other way and
 * there is no way to aim at it without knowing which.
 */
enum script_why {
	SCRIPT_PAGE,		/**< a <script> element */
	SCRIPT_TIMER,
	SCRIPT_EVENT,
	SCRIPT_XHR		/**< a fetch or XHR settling */
};
static enum script_why script_why;
/* the next event entry comes from a callback of our own scheduling, with
   nothing of NetSurf's under it (VitaSurf) */
static bool next_event_safe;

/*
 * When script last ran, for the compiled script cache to write its
 * entries out while nothing is (VitaSurf); see bc_flush_callback.
 */
static uint64_t bc_last_activity_ms;

/*
 * Atomics.waitAsync (VitaSurf): a promise a notify from another thread
 * (an AudioWorklet's) or a timeout settles is settled by the runtime's
 * next JS_ExecutePendingJob, so while one waits a poll runs the jobs
 * again, when the earliest is due and at least every 50 ms.
 */
static void begin_script(jsthread *thread, enum script_why why);
static void end_script(jsthread *thread);

static void atomics_poll_cb(void *p)
{
	jsthread *thread = p;

	thread->atomics_poll = false;
	if (thread->closed) {
		return;
	}
	if (thread_frozen(thread, FROZEN_TIMER)) {
		thread->atomics_poll = true;
		guit->misc->schedule(FROZEN_POLL_MS, atomics_poll_cb, thread);
		return;
	}
	begin_script(thread, SCRIPT_TIMER);
	end_script(thread);
}

static void atomics_poll_arm(jsthread *thread)
{
	int ms;

	if (thread->atomics_poll || thread->closed) {
		return;
	}
	ms = JS_AtomicsAsyncWaiting(thread->heap->rt);
	if (ms < 0) {
		return;
	}
	thread->atomics_poll = true;
	guit->misc->schedule(ms < 50 ? ms : 50, atomics_poll_cb, thread);
}

static void begin_script(jsthread *thread, enum script_why why)
{
	jsthread *outer;

	if (thread->script_depth++ > 0) {
		if (thread->draining) {
			jobs_reentered++;
		}
		return;
	}
	/*
	 * Entered from another realm's script, which is still running:
	 * the page dispatched an event its frame listens for, or put a
	 * script into the frame's document (VitaSurf). That is part of
	 * the outer script's work, as a nested entry into the same realm
	 * is: it runs to the outer deadline, and its end is not where
	 * script finishes. As an outermost entry its end_script drained
	 * the promise jobs in the middle of the page's script, which the
	 * HTML standard does only once the stack is empty, and left the
	 * interrupt handler with the frame, its deadline cleared, so the
	 * rest of the page's script ran with no budget, no profile and
	 * no transfers moving: reddit.com ran 40 s of a 90 s load that
	 * way. tests/js/frame-entry.html, tests/budget/frame-entry.html.
	 */
	outer = thread->heap->interrupt_thread;
	if (outer != NULL && outer != thread && !outer->closed &&
	    outer->script_depth > 0) {
		thread->entered_inside = true;
		thread->entered_over = outer;
		thread->entry_safe = outer->entry_safe;
		thread->flush_ms = outer->flush_ms;
		thread->aborting = false;
		thread->overrun_count = 0;
		thread->overrun_said_ms = 0;
		thread->deadline_ms = outer->deadline_ms;
		/* the handler follows the innermost realm, as the entry
		   global and the profile's stack want */
		JS_SetInterruptHandler(thread->heap->rt, qjs_interrupt, thread);
		thread->heap->interrupt_thread = thread;
		return;
	}
	script_why = why;
	thread->entry_safe = why != SCRIPT_EVENT || next_event_safe;
	thread->flush_ms = 0;
	/* for the busy sampling: what the frames are spent in (VitaSurf) */
	thread->phase_was = vitasurf_phase;
	vitasurf_phase = why == SCRIPT_TIMER ? "script: a timer" :
			 why == SCRIPT_EVENT ? "script: an event" :
			 why == SCRIPT_XHR ? "script: a fetch callback" :
			 "script: a script element";
	/* what the parser added since is counted by libdom as it adds
	   it (dom_vita_set_generations); only what is not the tree, a
	   layout or :hover, is counted here, for the style memo (VitaSurf) */
	vita_entry_gen++;
	script_entered_ms = now_ms();
	bc_last_activity_ms = script_entered_ms;
	rearm_deadline(thread);
}

static void schedule_relayout(jsthread *thread, int ms);
/* below: a fixed piece of script timed in its parts (VitaSurf) */
void vita_js_interpreter_check(void);

/* a count since a job began, where the page's report may have set the
 * counter back to 0 while the job ran: then what it counted since, not
 * an unsigned difference of some four billion (VitaSurf) */
static unsigned count_since(unsigned now, unsigned before)
{
	return now >= before ? now - before : now;
}

/** What the longest job did, so a job of twenty seconds names its own
 * work rather than the work of whichever job ran before it. */
static void job_max_deltas(unsigned b_finds, unsigned b_edits,
			   unsigned b_html, unsigned b_attrs,
			   unsigned b_styles, unsigned b_wraps,
			   unsigned b_agets, unsigned b_cn, unsigned b_tr,
			   unsigned b_bc, unsigned b_txt)
{
	vitasurf_job_max_finds = count_since(vitasurf_js_finds, b_finds);
	vitasurf_job_max_edits = count_since(vitasurf_js_dom_edits, b_edits);
	vitasurf_job_max_html = count_since(vitasurf_js_html_bytes, b_html);
	vitasurf_job_max_attrs = count_since(vitasurf_js_attr_sets, b_attrs);
	vitasurf_job_max_styles = count_since(vitasurf_js_style_reads, b_styles);
	vitasurf_job_max_wraps = count_since(vitasurf_js_node_wraps, b_wraps);
	vitasurf_job_max_attr_gets = count_since(vitasurf_js_attr_gets, b_agets);
	vitasurf_job_max_childnodes = count_since(vitasurf_js_childnodes, b_cn);
	vitasurf_job_max_tree_reads = count_since(vitasurf_js_tree_reads, b_tr);
	vitasurf_job_max_bindings = count_since(vitasurf_js_binding_calls, b_bc);
	vitasurf_job_max_text_reads = count_since(vitasurf_js_text_reads, b_txt);
}

/** Say what the budget stopped, since a job that is killed leaves no
 * other trace of what it was doing (VitaSurf). */
static void drain_job_killed(unsigned took, unsigned nth, unsigned drain_ms,
			     unsigned b_edits, unsigned b_attrs,
			     unsigned b_wraps, unsigned b_html)
{
	vita_log("qjs: the budget stopped job %u of this drain after %u ms, "
		 "%u ms into the drain; it had made %u tree edits and %u "
		 "attribute sets, was handed a node %u times and parsed %u "
		 "bytes of HTML",
		 nth, took, drain_ms,
		 count_since(vitasurf_js_dom_edits, b_edits),
		 count_since(vitasurf_js_attr_sets, b_attrs),
		 count_since(vitasurf_js_node_wraps, b_wraps),
		 count_since(vitasurf_js_html_bytes, b_html));
}

static void end_script(jsthread *thread)
{
	if (thread->script_depth > 0 && --thread->script_depth > 0) {
		return;
	}
	thread->script_depth = 0;
	if (thread->entered_inside) {
		/* back to the realm whose script entered this one */
		jsthread *outer = thread->entered_over;
		bool aborting = thread->aborting;

		thread->entered_inside = false;
		thread->entered_over = NULL;
		if (thread->overrun_count > 0) {
			thread->scripts_killed++;
		}
		thread->overrun_count = 0;
		thread->deadline_ms = 0;
		thread->aborting = false;
		if (outer != NULL) {
			JS_SetInterruptHandler(thread->heap->rt,
					       qjs_interrupt, outer);
			thread->heap->interrupt_thread = outer;
			outer->flush_ms = thread->flush_ms;
			/* the budget's abort unwinds into the outer script */
			if (aborting) {
				outer->aborting = true;
			}
		} else if (thread->heap->interrupt_thread == thread) {
			JS_SetInterruptHandler(thread->heap->rt, NULL, NULL);
			thread->heap->interrupt_thread = NULL;
		}
		return;
	}
	/* back out to NetSurf: no binding is running now, and the phase
	 * is whatever called into script (VitaSurf) */
	vitasurf_phase = thread->phase_was;
	c_where = NULL;
	prof_tail(script_why == SCRIPT_TIMER ? "a timer" :
		  script_why == SCRIPT_EVENT ? "an event handler" :
		  script_why == SCRIPT_XHR ? "a fetch callback" :
		  "a script element");
	if (script_entered_ms != 0) {
		unsigned took = (unsigned)(now_ms() - script_entered_ms);

		vitasurf_ms_script += took;
		switch (script_why) {
		case SCRIPT_TIMER:
			vitasurf_ms_js_timer += took;
			vitasurf_js_timers++;
			break;
		case SCRIPT_EVENT:
			vitasurf_ms_js_event += took;
			vitasurf_js_events++;
			break;
		case SCRIPT_XHR:
			vitasurf_ms_js_xhr += took;
			vitasurf_js_xhrs++;
			break;
		case SCRIPT_PAGE:
		default:
			vitasurf_ms_js_page += took;
			break;
		}
		script_entered_ms = 0;
	}
	if (thread->overrun_count > 0) {
		thread->scripts_killed++;
		if (budget_secs(thread) != 0) {
			vita_log("qjs: that script was stopped by the budget "
				 "(%u on this page; the next gets %u seconds)",
				 thread->scripts_killed, budget_secs(thread));
		} else {
			vita_log("qjs: that script was stopped (%u on this "
				 "page)", thread->scripts_killed);
		}
	}
	/* The outermost call is over, so nothing is still unwinding. An
	 * exception left pending here is one that was reported already, or
	 * the budget abort on its way out; either way the jobs below must
	 * not start with it hanging over them. */
	thread->overrun_count = 0;
	thread->aborting = false;
	if (JS_HasException(thread->ctx)) {
		JS_FreeValue(thread->ctx, JS_GetException(thread->ctx));
	}

	/*
	 * Microtasks are the same piece of work as the script that queued
	 * them, so they answer to the same budget -- and a page does most
	 * of its work in promise chains now, so this is where the time
	 * goes. The deadline used to be cleared before this loop, which
	 * left every promise job on every page running with no budget at
	 * all: a chain that re-queues itself, Promise.resolve().then(again),
	 * drained here forever with nothing able to stop it, and the only
	 * mark it leaves on a log is a long gap with no lines in it.
	 *
	 * The deadline is armed afresh rather than carried over, because
	 * the script's own run has already been accounted for above and a
	 * deadline that has passed would stop the first job on a page that
	 * did nothing wrong.
	 *
	 * One deadline for the whole drain, not one per job. Build 405
	 * tried a budget per job on the grounds that a page should not be
	 * punished for doing its work in several pieces rather than one,
	 * and the device said that was the wrong reading: the job the old
	 * budget cut off after 6844 ms was handed a full twenty seconds,
	 * spent all of them, and was cut off anyway. It is a runaway. The
	 * page cost 65642 ms instead of 59708 for exactly the same end
	 * state, so the drain answers to one budget again.
	 */
	rearm_deadline(thread);
	/*
	 * The drain is still inside the script (VitaSurf). With the depth
	 * at zero, a job that dispatched an event or ran a listener from C
	 * entered script as a new outermost call: begin_script handed it a
	 * fresh deadline, and its end_script drained the queue again and
	 * then cleared the deadline, so the rest of the outer job ran with
	 * no budget, no profile samples and no Circle. Yamtrack's Alpine
	 * start-up ran 9242 ms that way and the profile could say only
	 * "a promise job". Holding the depth at one makes those calls the
	 * nested entries they are.
	 */
	thread->script_depth = 1;
	thread->draining = true;
	{
		/*
		 * What the microtask queue costs (VitaSurf). This runs
		 * after the script bucket above has been closed, so until
		 * now it was in no bucket at all -- and it is where async,
		 * await and every .then() continuation on the page
		 * actually run.
		 */
		uint64_t j0 = now_ms(), jlast = j0;
		unsigned in_drain = 0;
		unsigned b_finds = vitasurf_js_finds;
		unsigned b_edits = vitasurf_js_dom_edits;
		unsigned b_html = vitasurf_js_html_bytes;
		unsigned b_attrs = vitasurf_js_attr_sets;
		unsigned b_styles = vitasurf_js_style_reads;
		unsigned b_wraps = vitasurf_js_node_wraps;
		unsigned b_agets = vitasurf_js_attr_gets;
		unsigned b_cn = vitasurf_js_childnodes;
		unsigned b_tr = vitasurf_js_tree_reads;
		unsigned b_bc = vitasurf_js_binding_calls;
		unsigned b_txt = vitasurf_js_text_reads;
		uint32_t b_sel = thread->style_memo_selected;
		uint32_t b_hits = thread->style_memo_hits;
		uint32_t b_sel_ms = thread->style_memo_ms;

		/* put back after the drain: left set, every frame of
		 * the parse that went on after a parser's script was put
		 * down to "promise jobs", 643 of the 658 in a 33 s stall
		 * of the Guardian's in build 913's log (VitaSurf) */
		const char *phase_was = vitasurf_phase;

		vitasurf_js_drains++;
		vitasurf_phase = "promise jobs";
		for (;;) {
			JSContext *c = NULL;
			int r;
			uint64_t d0 = now_ms();

			r = JS_ExecutePendingJob(thread->heap->rt, &c);
			bc_last_activity_ms = now_ms();
			if (r != 0) {
				prof_tail("a promise job");
			}
			if (r <= 0) {
				unsigned took = (unsigned)(now_ms() - d0);

				/*
				 * A negative return is a job that ran and
				 * threw, not an empty queue, and its time
				 * is a job's time (VitaSurf). Counting the
				 * two together reported 7205 ms across 68
				 * drains for a call that does nothing.
				 */
				if (r < 0) {
					if (thread->overrun_count > 0) {
						vitasurf_js_jobs_budget++;
						vitasurf_ms_js_jobs_budget +=
							took;
						drain_job_killed(took,
							in_drain + 1,
							(unsigned)(now_ms() -
								   j0),
							b_edits, b_attrs,
							b_wraps, b_html);
					} else {
						vitasurf_js_jobs_threw++;
						vitasurf_ms_js_jobs_threw +=
							took;
					}
					vitasurf_ms_js_jobs_sum += took;
					/*
					 * and its own deltas if it is the
					 * longest (VitaSurf). Build 405
					 * set the time here and the
					 * deltas only where a job
					 * finishes, so a killed job of
					 * 20047 ms was described by the
					 * work of a shorter one.
					 */
					if (took > vitasurf_ms_js_job_max) {
						vitasurf_ms_js_job_max = took;
						job_max_deltas(b_finds,
							b_edits, b_html,
							b_attrs, b_styles,
							b_wraps, b_agets,
							b_cn, b_tr, b_bc,
							b_txt);
					}
					if (c != NULL) {
						qjs_report_exception(c);
					}
				} else {
					vitasurf_ms_js_drain_tail += took;
				}
				break;
			}
			{
				uint64_t j1 = now_ms();
				unsigned took = (unsigned)(j1 - jlast);

				if (took > vitasurf_ms_js_job_max) {
					vitasurf_ms_js_job_max = took;
					job_max_deltas(b_finds, b_edits,
						b_html, b_attrs, b_styles,
						b_wraps, b_agets, b_cn,
						b_tr, b_bc, b_txt);
				}
				if (took >= 5) {
					vitasurf_js_jobs_slow++;
					vitasurf_ms_js_jobs_slow += took;
				}
				/*
				 * Every job, so the drain total minus this
				 * is what the loop itself costs: a GitHub
				 * load reports 20440 ms of jobs where the
				 * ones counted come to 15680, and nothing
				 * says where the other 4760 went.
				 */
				vitasurf_ms_js_jobs_sum += took;
				jlast = j1;
				b_finds = vitasurf_js_finds;
				b_edits = vitasurf_js_dom_edits;
				b_html = vitasurf_js_html_bytes;
				b_attrs = vitasurf_js_attr_sets;
				b_styles = vitasurf_js_style_reads;
				b_wraps = vitasurf_js_node_wraps;
				b_agets = vitasurf_js_attr_gets;
				b_cn = vitasurf_js_childnodes;
				b_tr = vitasurf_js_tree_reads;
				b_bc = vitasurf_js_binding_calls;
				b_txt = vitasurf_js_text_reads;
			}
			vitasurf_js_jobs++;
			in_drain++;
		}
		{
			unsigned drain_ms = (unsigned)(now_ms() - j0);

			vitasurf_ms_js_jobs += drain_ms;
			/* what styles for elements without a box cost a
			 * long drain (VitaSurf) */
			if (drain_ms >= 1000 &&
			    thread->style_memo_selected != b_sel) {
				vita_log("qjs: a drain of %u ms selected %u "
					 "styles for elements without a box "
					 "in %u ms, and answered %u reads "
					 "from ones already selected",
					 drain_ms,
					 (unsigned)(thread->style_memo_selected
						    - b_sel),
					 (unsigned)(thread->style_memo_ms -
						    b_sel_ms),
					 (unsigned)(thread->style_memo_hits -
						    b_hits));
			}
			if (drain_ms > vitasurf_ms_js_drain_max) {
				vitasurf_ms_js_drain_max = drain_ms;
				vitasurf_js_drain_max_jobs = in_drain;
			}
		}
		vitasurf_phase = phase_was;
	}
	thread->script_depth = 0;
	thread->draining = false;
	atomics_poll_arm(thread);
	if (thread->overrun_count > 0) {
		thread->scripts_killed++;
		if (budget_secs(thread) != 0) {
			vita_log("qjs: promise jobs stopped by the budget "
				 "(%u on this page; the next gets %u seconds)",
				 thread->scripts_killed, budget_secs(thread));
		} else {
			vita_log("qjs: promise jobs stopped (%u on this page)",
				 thread->scripts_killed);
		}
	}
	thread->overrun_count = 0;
	thread->deadline_ms = 0;
	thread->aborting = false;
	/* the next script starts with a new count, so what was selected
	 * for this one is only memory now */
	style_memo_free(thread);
	if (thread->dom_dirty) {
		schedule_relayout(thread, RELAYOUT_DELAY_MS);
	}
}

/* ------------------------------------------------------------------------ */
/* Layout after DOM changes                                                 */

/** Number of element nodes under root, for the rebuild size budget. */
static unsigned count_elements(struct dom_node *root)
{
	struct dom_node *n = NULL;
	unsigned count = 0;

	if (dom_node_get_first_child(root, &n) != DOM_NO_ERR) {
		return 0;
	}
	while (n != NULL) {
		struct dom_node *next = NULL;
		dom_node_type type = DOM_TEXT_NODE;

		if (dom_node_get_node_type(n, &type) == DOM_NO_ERR &&
		    type == DOM_ELEMENT_NODE) {
			count++;
		}
		if (dom_node_get_first_child(n, &next) != DOM_NO_ERR) {
			next = NULL;
		}
		if (next == NULL) {
			struct dom_node *cur = dom_node_ref(n);

			while (cur != NULL) {
				struct dom_node *sib = NULL, *parent = NULL;

				if (cur == root) {
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_next_sibling(cur, &sib) == DOM_NO_ERR &&
				    sib != NULL) {
					next = sib;
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_parent_node(cur, &parent) != DOM_NO_ERR) {
					parent = NULL;
				}
				dom_node_unref(cur);
				cur = parent;
			}
		}
		dom_node_unref(n);
		n = next;
	}
	return count;
}

/* The layout has caught up with the document, or never will. */
static void relayout_forget(jsthread *thread)
{
	thread->dom_dirty = false;
	thread->tree_dirty = false;
	thread->tree_why[0] = '\0';
	attr_journal_clear(thread);
}

static void slot_pass(jsthread *thread);

/*
 * How long a batch of changes may be restyled in place before it is
 * given up for a rebuild of the tree (VitaSurf): what this page's last
 * rebuild took, or what its first build would make one, at least
 * 250 ms. An element selected again alone costs some four times what a
 * rebuild pays for it, and CNN's batch of 90 changes ran 12.4 s on the
 * Vita in build 936's log before its element budget ran out and the
 * page was built again in 2.7 s. No limit where the page will not be
 * built again, as the restyle is then all it gets.
 */
/*
 * What building this page's boxes again would take, in ms, or 0 if
 * nothing says (VitaSurf): its own last full build, else the browser's
 * average an element over what it has built since a page last
 * started. The average takes in every frame's small documents, and on
 * nytimes.com in build 964's log it put the page's build, with its
 * longest layout, at 272 ms where its first build had taken 2.6 s: a
 * batch was stopped there for a rebuild that took 3049 ms.
 */
static unsigned page_build_estimate(jsthread *thread)
{
	html_content *htmlc = thread->htmlc;

	if (htmlc != NULL && htmlc->build_ms_last > 0 &&
	    htmlc->budget_known &&
	    htmlc->budget_count >= RELAYOUT_MIN_SAMPLE) {
		/* not scaled by the elements the document has now, which
		 * counts what the build never selects (what is not
		 * displayed), and an estimate past RELAYOUT_MAX_MS keeps
		 * the page from being built again at all */
		return htmlc->build_ms_last;
	}
	if (vitasurf_box_elements >= RELAYOUT_MIN_SAMPLE) {
		unsigned per_element_us = (vitasurf_ms_boxes * 1000u) /
					  vitasurf_box_elements;

		return (per_element_us * thread->dom_elements) / 1000u;
	}
	return 0;
}

static unsigned restyle_cap_ms(jsthread *thread)
{
	unsigned cap = 0;

	/* off for the harness's profiles, where the clock runs slow */
	if (getenv("VITASURF_NO_RESTYLE_CAP") != NULL)
		return 0;
	/* set, for the harness, whose restyles run under the floor the
	 * Vita's reach (VitaSurf) */
	if (getenv("VITASURF_RESTYLE_CAP_MS") != NULL)
		return (unsigned) atoi(getenv("VITASURF_RESTYLE_CAP_MS"));
	if (thread->relayout_off ||
	    thread->dom_elements > RELAYOUT_MAX_ELEMENTS)
		return 0;
	if (thread->relayout_ms != 0) {
		cap = thread->relayout_ms;
	} else if ((cap = page_build_estimate(thread)) != 0) {
		if (cap > RELAYOUT_MAX_MS)
			return 0;
		/* a rebuild lays the page out too: CNN's batch was stopped
		 * at the 250 ms floor, the boxes alone being estimated
		 * under it, and the rebuild then took 2523 ms */
		cap += vitasurf_ms_layout_max;
	} else {
		return 0;
	}
	return cap < 250 ? 250 : cap;
}

static void relayout_callback(void *p)
{
	jsthread *thread = p;
	html_content *htmlc;
	nserror err;
	uint64_t t0;
	char why_now[sizeof(thread->tree_why)];

	thread->relayout_pending = false;
	if (thread->closed || !thread->dom_dirty) {
		return;
	}
	htmlc = thread->htmlc;
	if (htmlc == NULL) {
		relayout_forget(thread);
		return;
	}
	/* boxes laid out during the parse: the page's own, built when it
	 * ends, see the changes (VitaSurf) */
	if (htmlc->layout_provisional) {
		relayout_forget(thread);
		return;
	}
	if (htmlc->layout == NULL) {
		if (htmlc->box_conversion_context != NULL) {
			/* being built from a document that just changed */
			guit->misc->schedule(RELAYOUT_RETRY_MS, relayout_callback, thread);
			thread->relayout_pending = true;
			thread->relayout_due = (uint32_t)now_ms() + RELAYOUT_RETRY_MS;
		} else {
			/* the first conversion has not run yet; it will see the changes */
			relayout_forget(thread);
		}
		return;
	}
	/*
	 * Only the page on screen is worth rebuilding. NetSurf keeps a
	 * content and its scripts alive for a while after the user has
	 * moved on, and rebuilding one of those spends the freeze on a
	 * page nobody is looking at, while the page they are waiting for
	 * loads behind it.
	 */
	if (thread->win != NULL) {
		struct hlcache_handle *h = browser_window_get_content(thread->win);
		struct hlcache_handle *l = thread->win->loading_content;

		/*
		 * The page still on its way to the screen keeps its changes
		 * (VitaSurf): a geometry read lays a loading page out before
		 * the window takes it, and what its script changed after
		 * that and before the window did had been forgotten, so its
		 * boxes kept their old styles for good. On the Vita that is
		 * most of a second; tests/layout/abs-relayout.html run under
		 * valgrind lost a font-size so.
		 */
		if (l != NULL &&
		    hlcache_handle_get_content(l) == (struct content *)htmlc) {
			guit->misc->schedule(RELAYOUT_RETRY_MS,
					     relayout_callback, thread);
			thread->relayout_pending = true;
			thread->relayout_due = (uint32_t)now_ms() +
					       RELAYOUT_RETRY_MS;
			return;
		}
		if (h == NULL ||
		    hlcache_handle_get_content(h) != (struct content *)htmlc) {
			relayout_forget(thread);
			return;
		}
	}
	/*
	 * Nor is a page the next one is replacing (VitaSurf): it waits as
	 * its timers do, and is laid out if it stays. BBC, left for
	 * lite.cnn.com, rebuilt its 1421 elements twice, 1 s, while the
	 * new page's boxes waited behind it.
	 */
	if (thread_frozen(thread, FROZEN_ASK)) {
		guit->misc->schedule(FROZEN_POLL_MS, relayout_callback, thread);
		thread->relayout_pending = true;
		thread->relayout_due = (uint32_t)now_ms() + FROZEN_POLL_MS;
		return;
	}

	/*
	 * Only attributes changed: restyle what they touch in place, which
	 * needs neither the page to have finished loading nor a document
	 * small enough to rebuild (VitaSurf).
	 */
	if (!thread->tree_dirty) {
		int res = BOX_RESTYLE_SAME;
		char why[320];
		unsigned n = thread->attr_n, ms;

		if (n == 0) {
			thread->dom_dirty = false;
			return;
		}
		t0 = now_ms();
		/* which children slots take, as a rebuild of the tree asks
		 * first; the pass is script, which may change more */
		if (thread->attr_slots) {
			slot_pass(thread);
			thread->attr_slots = false;
			n = thread->attr_n;
			if (thread->closed) {
				return;
			}
			if (thread->tree_dirty) {
				goto rebuild;
			}
		}
		if (!html_restyle_attrs(htmlc, thread->attr_changes, n, &res,
					why, sizeof(why),
					restyle_cap_ms(thread))) {
			/* busy: being laid out, dragged or still built */
			guit->misc->schedule(RELAYOUT_RETRY_MS,
					     relayout_callback, thread);
			thread->relayout_pending = true;
			thread->relayout_due = (uint32_t)now_ms() +
					       RELAYOUT_RETRY_MS;
			return;
		}
		ms = (unsigned)(now_ms() - t0);
		if (res != BOX_RESTYLE_LAYOUT) {
			relayout_forget(thread);
			thread->attr_restyles++;
			if (thread->attr_restyles <= 10 || ms >= 100) {
				vita_log("qjs: %u attribute and text changes "
					 "put on the page in %u ms without "
					 "rebuilding it (%s): %s", n, ms,
					 res == BOX_RESTYLE_REFLOW ?
					 "laid out again" :
					 res == BOX_RESTYLE_PAINT ?
					 "drawn again" : "nothing to draw",
					 why);
			}
			return;
		}
		vita_log("qjs: %u attribute and text changes need the "
			 "layout rebuilt after %u ms restyling: %s", n, ms,
			 why);
		snprintf(thread->tree_why, sizeof(thread->tree_why), "%.90s",
			 why);
		thread->tree_dirty = true;
	}
rebuild:
	if (thread->relayout_off) {
		relayout_forget(thread);
		return;
	}

	/*
	 * Wait for the page to finish loading. A rebuild in the middle of
	 * one throws away work still arriving and holds up everything the
	 * user is waiting for.
	 */
	/* a geometry read wants the layout its changes make now, as a
	 * browser lays out for it, once the page has its boxes (VitaSurf):
	 * one made while an image or an API call was still out read the
	 * last layout, and Audiobookshelf's log view, scrolling its list
	 * to the end as it fills, read the empty list's height and stayed
	 * at the top; the read's budget and the rebuild cap still hold */
	if ((htmlc->base.status != CONTENT_STATUS_DONE ||
	     htmlc->base.active > 0) &&
	    !(thread->flushing &&
	      (htmlc->base.status == CONTENT_STATUS_READY ||
	       htmlc->base.status == CONTENT_STATUS_DONE))) {
		/* a fetch that never ends would hold the rebuild off for
		 * good, and the page would look blank with nothing said */
		if (++thread->relayout_waits == 20) {
			vita_log("qjs: layout rebuild waiting on the page: "
				 "status %d, %d fetches active",
				 (int)htmlc->base.status,
				 (int)htmlc->base.active);
		}
		guit->misc->schedule(RELAYOUT_RETRY_MS, relayout_callback, thread);
		thread->relayout_pending = true;
		thread->relayout_due = (uint32_t)now_ms() + RELAYOUT_RETRY_MS;
		return;
	}
	thread->relayout_waits = 0;

	/*
	 * Count them again every time. The count was taken once and kept,
	 * so it was whatever the document held when the first rebuild ran
	 * -- on openmediavault the 124 elements of the shell, logged over
	 * and over while the dashboard the page went on to build was many
	 * times that. The limit below is meant to catch a document that
	 * has grown too big to rebuild, and it cannot do that from a
	 * number taken before it grew.
	 */
	{
		struct dom_document *doc = thread_document(thread);

		if (doc != NULL) {
			thread->dom_elements =
				count_elements((struct dom_node *)doc);
		}
	}
	if (thread->dom_elements > RELAYOUT_MAX_ELEMENTS) {
		vita_log("qjs: not rebuilding the layout, %u elements is over "
			 "the %u the Vita can rebuild in reasonable time",
			 thread->dom_elements,
			 (unsigned)RELAYOUT_MAX_ELEMENTS);
		thread->relayout_off = true;
		relayout_forget(thread);
		return;
	}
	/*
	 * What this page's own elements cost, measured while it was first
	 * laid out (VitaSurf). No measurement yet means no reason to
	 * refuse.
	 */
	/* a rebuild this page already had is a better measure than
	 * anything estimated from its first load (VitaSurf) */
	/*
	 * Only from a sample big enough to mean something (VitaSurf). The
	 * counts are the browser's, reset when any page starts, so on
	 * Speedtest, just after two small frames had loaded, a few
	 * elements against a long time made 409 ms an element, the
	 * estimate came to 345 s, and the page was never laid out again:
	 * nothing it did after that reached the screen.
	 */
	if (thread->relayout_ms == 0) {
		unsigned estimate = page_build_estimate(thread);

		if (estimate > RELAYOUT_MAX_MS) {
			vita_log("qjs: not rebuilding the layout, %u "
				 "elements are about %u ms to build "
				 "and the browser is stopped for all of it",
				 thread->dom_elements, estimate);
			thread->relayout_off = true;
			relayout_forget(thread);
			return;
		}
	}

	t0 = now_ms();
	err = html_relayout(htmlc);
	if (err == NSERROR_INVALID) {
		/* busy, or a rebuild is already running */
		guit->misc->schedule(RELAYOUT_RETRY_MS, relayout_callback, thread);
		thread->relayout_pending = true;
		thread->relayout_due = (uint32_t)now_ms() + RELAYOUT_RETRY_MS;
		return;
	}
	snprintf(why_now, sizeof(why_now), "%s",
		 thread->tree_why[0] != '\0' ? thread->tree_why : "?");
	relayout_forget(thread);
	/* the rebuild runs to completion here, so this is also how long
	 * the page was frozen for */
	thread->relayout_ms = (unsigned)(now_ms() - t0);
	vita_log("qjs: layout rebuilt after script changes in %u ms "
		 "(%u elements), %u images taken back and %u asked for "
		 "again%s; the first change: %s",
		 thread->relayout_ms, thread->dom_elements,
		 htmlc->relayout_reused, htmlc->relayout_fetched,
		 err == NSERROR_OK ? "" : " (failed)", why_now);
	/* what the page looks like once its scripts have built it, when
	 * the flag file asks for it (VitaSurf) */
	vita_input_dump_layout();
}

/*
 * Lay the page out now, for a geometry read (VitaSurf). A browser answers
 * offsetWidth or getBoundingClientRect after a change with the layout the
 * change makes, and code that measures what it has just built -- a menu
 * placing itself, a list sizing its rows -- got the layout from before.
 * The scheduled relayout runs here instead, when it is safe: the
 * outermost entry into script came from a timer, a fetch or a script
 * element, so nothing of NetSurf's up the stack holds a box, a form
 * control or a layout it would use after the script returns. An event
 * NetSurf dispatches from input keeps the old answer, as the click
 * handler's form submission reads the control it found. What a script
 * spends here is bounded per entry, so one that alternates writing and
 * measuring does not freeze the page: past the budget it reads the
 * last layout, as before.
 */
#define FLUSH_BUDGET_MS 400
#define FLUSH_LOGGED 3
/* a rebuild of the whole tree is forced only on a page whose last one
   cost no more than this; past it the read answers from the last layout
   and the rebuild keeps its place in the scheduler, where changes are
   coalesced (Home Assistant's take hundreds of ms on the Vita) */
#define FLUSH_REBUILD_MAX_MS 60

/*
 * Laying the document out during its parse (VitaSurf): at most this many
 * times a page, and this long in all, as each builds every box of what
 * is parsed so far; past them a read answers from the last such layout.
 */
#define layout_flush(t) layout_flush_node((t), NULL)
#define PARSE_LAYOUT_MAX 32
#define PARSE_LAYOUT_BUDGET_MS 2000
/* and for a change alone, an element read having its box: less, so that a
   script that writes and measures in turn leaves the rest for elements
   that have none */
#define PARSE_LAYOUT_CHANGE_MS 600

static void layout_flush_node(jsthread *thread, struct dom_node *node)
{
	uint64_t t0, u0;
	unsigned took;
	html_content *pc = thread->htmlc;
	bool changed;

	/* a script that sets a style and measures again during the parse is
	 * answered from the page as it is now, where it had the layout
	 * before its change (VitaSurf) */
	changed = pc != NULL && pc->layout_provisional &&
		thread->parse_layout_changes != thread->page_changes &&
		thread->parse_layouts < PARSE_LAYOUT_MAX / 2 &&
		thread->parse_layout_change_ms + thread->parse_layout_took <=
			PARSE_LAYOUT_CHANGE_MS;

	/*
	 * A geometry read during the parse (VitaSurf): what is parsed so
	 * far is laid out, as a browser does, where it had read 0 for
	 * every element; built again when an element is read that has no
	 * box in that layout and the document has changed since.
	 * html_layout_during_parse.
	 */
	if (pc != NULL && !thread->closed && !thread->flushing &&
	    !pc->conversion_begun && pc->parser != NULL && !pc->aborted &&
	    (pc->layout == NULL ||
	     (pc->layout_provisional &&
	      (changed || (node != NULL && box_for_node(node) == NULL &&
		thread->parse_layout_gen != vita_dom_gen) ||
	       thread->parse_layout_css != pc->css_generation)))) {
		bool built;

		/* their own limits, not an entry's: YouTube's app, a
		 * deferred script, builds its player and measures it in
		 * one entry after laying out what was parsed several
		 * times, and an entry's 400 ms left the player's read the
		 * layout before it, where it had no box */
		if (thread->parse_layouts >= PARSE_LAYOUT_MAX ||
		    thread->parse_layout_ms >= PARSE_LAYOUT_BUDGET_MS) {
			if (thread->parse_layout_refused++ == 0) {
				vita_log("qjs: a geometry read during the "
					 "parse was answered from the layout "
					 "before it, as %u layouts of what "
					 "was parsed so far had taken %u ms",
					 thread->parse_layouts,
					 thread->parse_layout_ms);
			}
			return;
		}
		t0 = now_ms();
		u0 = bind_now_us();
		thread->flushing = true;
		built = html_layout_during_parse(pc);
		thread->flushing = false;
		took = (unsigned)(now_ms() - t0);
		bind_layout_us += bind_now_us() - u0;
		thread->flush_total_ms += took;
		thread->parse_layout_ms += took;
		if (changed)
			thread->parse_layout_change_ms += took;
		thread->parse_layout_took = took;
		thread->parse_layout_changes = thread->page_changes;
		thread->parse_layout_gen = vita_dom_gen;
		thread->parse_layout_css = pc->css_generation;
		if (built && thread->parse_layouts++ < 3) {
			vita_log("qjs: a geometry read during the parse laid "
				 "out what was parsed so far, in %u ms", took);
		}
		return;
	}
	/* boxes of the document as it was parsed are not restyled; the
	 * page's own are built when the parse ends */
	if (pc != NULL && pc->layout_provisional)
		return;

	/*
	 * No boxes yet (VitaSurf): the page is read from DOMContentLoaded,
	 * or a timer before the first layout, and every element measured 0
	 * by 0, where a browser lays the document out there and then. Once
	 * the parse is over and the style sheets are in, the boxes are
	 * built now and the page laid out; nothing can hold a box when
	 * there are none, so any entry may. Still parsing, the document
	 * as parsed so far is laid out above. tests/js/geometry-early.html.
	 */
	if (thread->htmlc != NULL && thread->htmlc->layout == NULL &&
	    !thread->closed && !thread->flushing &&
	    thread->htmlc->conversion_begun) {
		bool built;

		t0 = now_ms();
		u0 = bind_now_us();
		thread->flushing = true;
		built = html_layout_early(thread->htmlc);
		thread->flushing = false;
		took = (unsigned)(now_ms() - t0);
		bind_layout_us += bind_now_us() - u0;
		thread->flush_ms += took;
		thread->flush_total_ms += took;
		if (built && thread->early_layouts++ == 0) {
			vita_log("qjs: a geometry read before the first layout "
				 "built the boxes and laid the page out, in "
				 "%u ms", took);
		}
		return;
	}
	if (!thread->dom_dirty && !thread->closed && !thread->flushing &&
	    thread->htmlc != NULL && thread->htmlc->layout != NULL &&
	    thread->htmlc->container_restyle_pending && thread->entry_safe &&
	    thread->flush_ms < FLUSH_BUDGET_MS) {
		/* what is inside a container that came out another size,
		 * selected again with it, as a browser's style recalc does
		 * before it measures */
		t0 = now_ms();
		u0 = bind_now_us();
		thread->flushing = true;
		html_containers_flush(thread->htmlc);
		thread->flushing = false;
		took = (unsigned)(now_ms() - t0);
		bind_layout_us += bind_now_us() - u0;
		thread->flush_ms += took;
		thread->flush_total_ms += took;
		return;
	}
	if (!thread->dom_dirty || thread->closed || thread->flushing ||
	    thread->htmlc == NULL || thread->htmlc->layout == NULL) {
		return;
	}
	if (!thread->entry_safe || thread->flush_ms >= FLUSH_BUDGET_MS ||
	    (thread->tree_dirty &&
	     thread->relayout_ms > FLUSH_REBUILD_MAX_MS)) {
		thread->flush_refused++;
		return;
	}
	t0 = now_ms();
	u0 = bind_now_us();
	thread->flushing = true;
	guit->misc->schedule(-1, relayout_callback, thread);
	thread->relayout_pending = false;
	relayout_callback(thread);
	if (thread->htmlc != NULL && thread->htmlc->layout != NULL)
		html_containers_flush(thread->htmlc);
	thread->flushing = false;
	took = (unsigned)(now_ms() - t0);
	bind_layout_us += bind_now_us() - u0;
	thread->flush_ms += took;
	thread->flush_total_ms += took;
	if (thread->dom_dirty) {
		/* a rebuild waits for the page to finish loading, as it
		 * does from the scheduler; what could be restyled in place
		 * was */
		thread->flush_waited++;
		return;
	}
	thread->flushes++;
	if (thread->flushes <= FLUSH_LOGGED) {
		vita_log("qjs: a geometry read laid the page out first, in "
			 "%u ms", took);
	}
}

/*
 * A rebuild costs the whole box tree, so changes are coalesced. While the
 * page is still loading more are certain to come, and a rebuild already
 * running makes html_relayout() ask to be called back later, so at most
 * one runs at a time.
 */
/* whether a node is still in a document */
static bool node_in_document(struct dom_node *node)
{
	struct dom_node *n = dom_node_ref(node), *p = NULL;
	dom_node_type type = DOM_ELEMENT_NODE;

	while (n != NULL) {
		if (dom_node_get_node_type(n, &type) != DOM_NO_ERR ||
		    type == DOM_DOCUMENT_NODE) {
			break;
		}
		p = tree_up(n);
		dom_node_unref(n);
		n = p;
	}
	if (n != NULL) {
		dom_node_unref(n);
		return type == DOM_DOCUMENT_NODE;
	}
	return false;
}

/*
 * An iframe taken out of the document ends its page there and then, as a
 * browser does, rather than when the next layout rebuild gets round to
 * dropping its window, which a busy page puts off for seconds (VitaSurf).
 * From the scheduler, so that no script of the frame is running.
 */
static void close_removed_frames(void *p)
{
	jsthread *thread = p;
	struct browser_window *bw = thread->win;
	int i;

	if (bw == NULL) {
		return;
	}
	for (i = 0; i < bw->iframe_count; i++) {
		struct browser_window *f = bw->iframes[i];
		jsthread *t;

		if (f->frame_node == NULL || node_in_document(f->frame_node)) {
			continue;
		}
		t = window_thread(f);
		if (t != NULL) {
			vita_log("qjs: an iframe left the document, and its "
				 "page's scripts stop");
			js_closethread(t);
		}
	}
}

static void schedule_relayout(jsthread *thread, int ms)
{
	uint32_t due;

	if (thread->win != NULL && thread->win->iframe_count > 0 &&
	    !thread->closed) {
		guit->misc->schedule(0, close_removed_frames, thread);
	}
	if (thread->closed) {
		return;
	}
	/* changes of attributes alone are restyled in place, which costs
	 * little and does not wait for the page (VitaSurf) */
	if (thread->tree_dirty && thread->htmlc != NULL &&
	    thread->htmlc->base.active > 0 &&
	    ms < RELAYOUT_MAX_DELAY_MS) {
		ms = RELAYOUT_MAX_DELAY_MS;
	}
	/*
	 * Earn quiet in proportion to what the last rebuild cost. A page
	 * that keeps touching the DOM would otherwise spend most of its
	 * time frozen, and one measured at four and a half seconds should
	 * not be asked again a moment later.
	 */
	if (thread->tree_dirty && thread->relayout_ms > 0) {
		unsigned floor_ms = thread->relayout_ms * 4;

		if (floor_ms > RELAYOUT_MAX_DELAY_MS) {
			floor_ms = RELAYOUT_MAX_DELAY_MS;
		}
		if ((unsigned)ms < floor_ms) {
			ms = (int)floor_ms;
		}
	}
	/*
	 * One already waiting stays unless this one is due sooner
	 * (VitaSurf). A change made while the page was still fetching
	 * waits the longest delay, and a change a script made once the
	 * page had loaded waited with it: a component that marked what
	 * it hides a quarter of a second after the load event was drawn
	 * unhidden for eight seconds.
	 */
	due = (uint32_t)now_ms() + (uint32_t)ms;
	if (thread->relayout_pending &&
	    (int32_t)(due - thread->relayout_due) >= 0) {
		return;
	}
	if (guit->misc->schedule(ms, relayout_callback, thread) == NSERROR_OK) {
		thread->relayout_pending = true;
		thread->relayout_due = due;
	}
}

/* ------------------------------------------------------------------------ */
/* Slots: the composed tree box construction is built from (VitaSurf)      */

static void slot_map_free(struct slot_map *m)
{
	unsigned i;

	for (i = 0; i < m->n; i++) {
		dom_node_unref(m->e[i].node);
		dom_node_unref(m->e[i].host);
		if (m->e[i].slot != NULL) {
			dom_node_unref(m->e[i].slot);
		}
	}
	for (i = 0; i < m->nh; i++) {
		dom_node_unref(m->h[i].slot);
	}
	free(m->e);
	free(m->h);
	free(m->etab);
	free(m->htab);
	memset(m, 0, sizeof(*m));
}

static unsigned slot_hash(const struct dom_node *n, unsigned mask)
{
	uintptr_t v = (uintptr_t)n >> 3;

	return (unsigned)((v * 2654435761u) & mask);
}

static int slot_find_entry(const struct slot_map *m, const struct dom_node *n)
{
	unsigned i;

	if (m->etab == NULL) {
		return -1;
	}
	for (i = slot_hash(n, m->mask); m->etab[i] >= 0; i = (i + 1) & m->mask) {
		if (m->e[m->etab[i]].node == n) {
			return m->etab[i];
		}
	}
	return -1;
}

static int slot_find_head(const struct slot_map *m, const struct dom_node *n)
{
	unsigned i;

	if (m->htab == NULL) {
		return -1;
	}
	for (i = slot_hash(n, m->mask); m->htab[i] >= 0; i = (i + 1) & m->mask) {
		if (m->h[m->htab[i]].slot == n) {
			return m->htab[i];
		}
	}
	return -1;
}

/** Whether anc is n or one of its ancestors in the DOM. */
static bool slot_dom_contains(struct dom_node *anc, struct dom_node *n)
{
	struct dom_node *cur = dom_node_ref(n), *up = NULL;
	unsigned depth = 0;

	while (cur != NULL && depth++ < 4096) {
		if (cur == anc) {
			dom_node_unref(cur);
			return true;
		}
		if (dom_node_get_parent_node(cur, &up) != DOM_NO_ERR) {
			up = NULL;
		}
		dom_node_unref(cur);
		cur = up;
	}
	if (cur != NULL) {
		dom_node_unref(cur);
	}
	return false;
}

/*
 * Whether an entry still describes the tree. Scripts can move nodes
 * between the prelude's pass and the boxes being built, and the three
 * questions below must agree with each other or the walk would lose
 * its way; so each asks this, and an entry that no longer holds is
 * treated as an ordinary child where the DOM has it.
 */
static bool slot_entry_holds(const struct slot_entry *e)
{
	struct dom_node *parent = NULL;
	bool same;

	if (dom_node_get_parent_node(e->node, &parent) != DOM_NO_ERR) {
		return false;
	}
	same = (parent == e->host);
	if (parent != NULL) {
		dom_node_unref(parent);
	}
	if (!same) {
		return false;
	}
	if (e->slot == NULL) {
		return true;
	}
	/* the slot is still in the host's shadow tree */
	{
		struct dom_node *root = shadow_root_of(e->host);
		bool in = root != NULL && slot_dom_contains(root, e->slot);

		if (root != NULL) {
			dom_node_unref(root);
		}
		return in;
	}
}

/** Whether a node is a host's own child that a slot draws, or nothing. */
static bool slot_is_moved(const struct slot_map *m, struct dom_node *n)
{
	int i = slot_find_entry(m, n);

	return i >= 0 && slot_entry_holds(&m->e[i]);
}

/** Step *p forward past the children that are drawn somewhere else. */
static void slot_skip_moved(const struct slot_map *m, struct dom_node **p)
{
	struct dom_node *next = NULL;

	while (*p != NULL && slot_is_moved(m, *p)) {
		if (dom_node_get_next_sibling(*p, &next) != DOM_NO_ERR) {
			next = NULL;
		}
		dom_node_unref(*p);
		*p = next;
	}
}

/** The first entry from i on that still holds, or -1. */
static int slot_next_holding(const struct slot_map *m, int i)
{
	while (i >= 0 && !slot_entry_holds(&m->e[i])) {
		i = m->e[i].next;
	}
	return i;
}

/** Ask the prelude which children go where; it calls __vitaSlots. */
static void slot_pass(jsthread *thread)
{
	JSContext *ctx = thread->ctx;
	JSValue global, fn, r;

	if (ctx == NULL || thread->closed || thread->is_worker) {
		return;
	}
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaSlotPass");
	if (JS_IsFunction(ctx, fn)) {
		r = JS_Call(ctx, fn, global, 0, NULL);
		if (JS_IsException(r)) {
			qjs_absorb_or_rethrow(ctx);
		}
		JS_FreeValue(ctx, r);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
}

static bool composed_hook(struct html_content *c, enum vitasurf_composed_op op,
			  struct dom_node *n, struct dom_node **out)
{
	jsthread *thread = (c != NULL) ? c->jsthread : NULL;
	struct slot_map *m;
	struct dom_node *d = NULL;
	int i;

	if (thread == NULL || thread->closed) {
		return false;
	}
	if (op == VITASURF_COMPOSED_PREPARE) {
		slot_pass(thread);
		return true;
	}
	m = &thread->slots;
	if (n == NULL || out == NULL) {
		return false;
	}
	switch (op) {
	case VITASURF_COMPOSED_PARENT:
		if (m->n > 0) {
			i = slot_find_entry(m, n);
			if (i >= 0 && m->e[i].slot != NULL &&
			    slot_entry_holds(&m->e[i])) {
				*out = dom_node_ref(m->e[i].slot);
				return true;
			}
		}
		/* the top of a shadow tree is drawn in its host */
		if (dom_node_get_parent_node(n, &d) == DOM_NO_ERR &&
		    d != NULL) {
			struct dom_node *host = shadow_host_of(d);

			dom_node_unref(d);
			if (host != NULL) {
				*out = host;
				return true;
			}
		}
		return false;

	case VITASURF_COMPOSED_FIRST_CHILD: {
		/* a host draws its shadow tree, and its own children only
		   where a slot takes them */
		struct dom_node *root = shadow_root_of(n);

		if (root != NULL) {
			if (dom_node_get_first_child(root, &d) !=
			    DOM_NO_ERR) {
				d = NULL;
			}
			dom_node_unref(root);
			if (m->n > 0) {
				slot_skip_moved(m, &d);
			}
			*out = d;
			return true;
		}
		if (m->n == 0) {
			return false;
		}
		i = slot_find_head(m, n);
		if (i >= 0) {
			i = slot_next_holding(m, m->h[i].first);
			if (i >= 0) {
				*out = dom_node_ref(m->e[i].node);
				return true;
			}
			/* nothing assigned now: the slot's own content */
		}
		if (dom_node_get_first_child(n, &d) != DOM_NO_ERR) {
			return false;
		}
		slot_skip_moved(m, &d);
		*out = d;
		return true;
	}

	case VITASURF_COMPOSED_NEXT_SIBLING:
		if (m->n == 0) {
			return false;
		}
		i = slot_find_entry(m, n);
		if (i >= 0 && m->e[i].slot != NULL &&
		    slot_entry_holds(&m->e[i])) {
			i = slot_next_holding(m, m->e[i].next);
			*out = (i >= 0) ? dom_node_ref(m->e[i].node) : NULL;
			return true;
		}
		if (dom_node_get_next_sibling(n, &d) != DOM_NO_ERR) {
			return false;
		}
		slot_skip_moved(m, &d);
		*out = d;
		return true;

	default:
		return false;
	}
}

/* ------------------------------------------------------------------------ */
/* WebSocket (VitaSurf): vita/js/websocket.c does the connections           */

/*
 * What the page's WebSocket messages cost (VitaSurf). Home Assistant
 * sends its whole state over one connection -- every entity when it
 * subscribes, then a message per change -- and a log could not say how
 * big those were or how long the page took over them. Counted per
 * page and reported with the profile; a message whose handling takes
 * WS_SLOW_MS or more is named as it happens, by its type and size
 * only, never its contents.
 */
#define WS_SLOW_MS 200
static unsigned ws_msgs, ws_kb, ws_max_bytes, ws_max_ms;
static unsigned ws_ms_handler, ws_ms_jobs, ws_slow;
static unsigned ws_first_bytes, ws_first_handler, ws_first_jobs;

/** The value of "type" near the start of a JSON message, for the log. */
static void ws_msg_type(const char *data, size_t len, char *out, size_t n)
{
	size_t i, k = 0, lim = len < 96 ? len : 96;

	out[0] = '\0';
	for (i = 0; i + 8 < lim; i++) {
		if (memcmp(data + i, "\"type\":\"", 8) == 0) {
			for (i += 8; i < len && data[i] != '"' && k + 1 < n; i++) {
				char c = data[i];

				out[k++] = (isalnum((unsigned char) c) ||
					    c == '_' || c == '/') ? c : '?';
			}
			out[k] = '\0';
			return;
		}
	}
}

static void ws_note(size_t len, const char *data, bool text,
		    unsigned handler_ms, unsigned jobs_ms)
{
	unsigned total = handler_ms + jobs_ms;

	if (ws_msgs == 0) {
		ws_first_bytes = (unsigned) len;
		ws_first_handler = handler_ms;
		ws_first_jobs = jobs_ms;
	}
	ws_msgs++;
	ws_kb += (unsigned) (len / 1024);
	ws_ms_handler += handler_ms;
	ws_ms_jobs += jobs_ms;
	if (len > ws_max_bytes) ws_max_bytes = (unsigned) len;
	if (total > ws_max_ms) ws_max_ms = total;
	if (total >= WS_SLOW_MS) {
		char type[32];

		ws_slow++;
		type[0] = '\0';
		if (text) ws_msg_type(data, len, type, sizeof(type));
		vita_log("websocket: a %u KB message%s%s%s took %u ms in the "
			 "page's handler and %u ms in the promise jobs after "
			 "it", (unsigned) (len / 1024),
			 type[0] ? " of type '" : "", type,
			 type[0] ? "'" : "", handler_ms, jobs_ms);
	}
}

static void ws_report(void)
{
	if (ws_msgs == 0) return;
	vita_log("websocket: %u messages received, %u KB; the page's handlers "
		 "took %u ms and the promise jobs after them %u ms; the "
		 "largest was %u KB and the dearest %u ms, %u took %u ms or "
		 "more", ws_msgs, ws_kb, ws_ms_handler, ws_ms_jobs,
		 ws_max_bytes / 1024, ws_max_ms, ws_slow, WS_SLOW_MS);
	vita_log("websocket: the first was %u KB, %u ms in its handler and "
		 "%u ms in the jobs after it", ws_first_bytes / 1024,
		 ws_first_handler, ws_first_jobs);
	ws_msgs = ws_kb = ws_max_bytes = ws_max_ms = 0;
	ws_ms_handler = ws_ms_jobs = ws_slow = 0;
}

/* An event on one of a page's connections, to the prelude's
 * __vitaWsEvent(id, kind, data, code), run as script so the promise
 * jobs a message handler queues run after it. */
static void ws_deliver(void *owner, int id, enum vws_event ev,
		       const char *data, size_t len, int code)
{
	jsthread *thread = owner;
	JSContext *ctx;
	JSValue global, fn, args[4], r;
	int i;
	uint64_t t0, t1 = 0;
	bool message = (ev == VWS_TEXT || ev == VWS_BINARY);

	if (thread == NULL || thread->closed || thread->ctx == NULL) {
		return;
	}
	ctx = thread->ctx;
	t0 = now_ms();
	begin_script(thread, SCRIPT_XHR);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaWsEvent");
	if (JS_IsFunction(ctx, fn)) {
		args[0] = JS_NewInt32(ctx, id);
		args[1] = JS_NewInt32(ctx, (int)ev);
		args[2] = (ev == VWS_BINARY) ?
			JS_NewArrayBufferCopy(ctx, (const uint8_t *)data, len) :
			JS_NewStringLen(ctx, data != NULL ? data : "", len);
		args[3] = JS_NewInt32(ctx, code);
		r = JS_Call(ctx, fn, global, 4, args);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, r);
		for (i = 0; i < 4; i++) {
			JS_FreeValue(ctx, args[i]);
		}
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	t1 = now_ms();
	end_script(thread);
	if (message && thread->script_depth == 0) {
		ws_note(len, data, ev == VWS_TEXT, (unsigned) (t1 - t0),
			(unsigned) (now_ms() - t1));
	}
}

/*
 * A socket event for a frozen page (VitaSurf), kept in order until it
 * may run again. Past WS_HELD_MAX of messages the rest are let go: a
 * page frozen that long is almost always one that will be closed.
 */
#define WS_HELD_MAX (4u * 1024u * 1024u)

struct ws_held {
	struct ws_held *next;
	int id;
	enum vws_event ev;
	int code;
	size_t len;
	char data[];
};

static void ws_held_cb(void *p);

static void ws_hold(jsthread *thread, int id, enum vws_event ev,
		    const char *data, size_t len, int code)
{
	struct ws_held *h;
	bool message = (ev == VWS_TEXT || ev == VWS_BINARY);

	if (message && thread->ws_held_bytes + len > WS_HELD_MAX) {
		if (!thread->ws_held_dropped) {
			thread->ws_held_dropped = true;
			vita_log("websocket: %.80s is frozen with %u KB of "
				 "messages held: the rest are let go",
				 thread_url(thread),
				 (unsigned int)(thread->ws_held_bytes / 1024));
		}
		return;
	}
	h = malloc(sizeof(*h) + len + 1);
	if (h == NULL) return;
	h->next = NULL;
	h->id = id;
	h->ev = ev;
	h->code = code;
	h->len = len;
	if (len > 0 && data != NULL) memcpy(h->data, data, len);
	h->data[len] = '\0';
	if (thread->ws_held == NULL) thread->ws_held_tail = &thread->ws_held;
	*thread->ws_held_tail = h;
	thread->ws_held_tail = &h->next;
	thread->ws_held_bytes += len;
	if (!thread->ws_held_sched) {
		thread->ws_held_sched = true;
		guit->misc->schedule(FROZEN_POLL_MS, ws_held_cb, thread);
	}
}

static void ws_held_cb(void *p)
{
	jsthread *thread = p;
	struct ws_held *h;

	thread->ws_held_sched = false;
	while ((h = thread->ws_held) != NULL) {
		if (thread->closed) return;
		if (thread_frozen(thread, FROZEN_ASK)) {
			thread->ws_held_sched = true;
			guit->misc->schedule(FROZEN_POLL_MS, ws_held_cb, thread);
			return;
		}
		thread->ws_held = h->next;
		thread->ws_held_bytes -= h->len;
		ws_deliver(thread, h->id, h->ev, h->data, h->len, h->code);
		free(h);
	}
	thread->ws_held_dropped = false;
}

/* what is held goes with the page */
static void ws_held_free(jsthread *thread)
{
	struct ws_held *h;

	if (thread->ws_held_sched) {
		guit->misc->schedule(-1, ws_held_cb, thread);
		thread->ws_held_sched = false;
	}
	while ((h = thread->ws_held) != NULL) {
		thread->ws_held = h->next;
		free(h);
	}
	thread->ws_held_bytes = 0;
}

/* The connection's events, held while the page is frozen and while
 * anything held is still to be handed on, so they keep their order. */
static void ws_event(void *owner, int id, enum vws_event ev,
		     const char *data, size_t len, int code)
{
	jsthread *thread = owner;

	if (thread == NULL || thread->closed || thread->ctx == NULL) {
		return;
	}
	if (thread->ws_held != NULL ||
	    thread_frozen(thread, FROZEN_MSG)) {
		ws_hold(thread, id, ev, data, len, code);
		return;
	}
	ws_deliver(owner, id, ev, data, len, code);
}

/* The cookies the page's http(s) URL of the same host would send, as
 * a request from the page's document (SameSite). */
static char *ws_cookie(jsthread *thread, const char *url)
{
	char *http;
	nsurl *u = NULL;
	char *cookie = NULL;
	size_t n = strlen(url);

	if (n < 5) {
		return NULL;
	}
	http = malloc(n + 2);
	if (http == NULL) {
		return NULL;
	}
	if (strncasecmp(url, "wss:", 4) == 0) {
		snprintf(http, n + 2, "https:%s", url + 4);
	} else if (strncasecmp(url, "ws:", 3) == 0) {
		snprintf(http, n + 2, "http:%s", url + 3);
	} else {
		free(http);
		return NULL;
	}
	if (nsurl_create(http, &u) == NSERROR_OK) {
		nsurl *doc = NULL;
		struct urldb_cookie_context cc;

		if (thread != NULL && script_page_url(thread) != NULL) {
			doc = nsurl_ref(script_page_url(thread));
		} else if (thread != NULL && thread->win != NULL &&
			   browser_window_get_url(thread->win, false, &doc) !=
			   NSERROR_OK) {
			doc = NULL;
		}
		if (doc != NULL) {
			js_cookie_context(doc, u, &cc);
			cookie = urldb_get_cookie_for(u, true, &cc);
			nsurl_unref(doc);
		} else {
			cookie = urldb_get_cookie(u, true);
		}
		nsurl_unref(u);
	}
	free(http);
	return cookie;
}

/* __vitaWsOpen(url, protocols, origin): an id, or -1. */
static JSValue win_vita_ws_open(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *url, *protocols = NULL, *origin = NULL;
	char *cookie;
	int id;

	(void)this_val;
	if (thread == NULL || thread->closed || argc < 1) {
		return JS_NewInt32(ctx, -1);
	}
	url = JS_ToCString(ctx, argv[0]);
	if (url == NULL) {
		return JS_EXCEPTION;
	}
	if (argc > 1 && JS_IsString(argv[1])) {
		protocols = JS_ToCString(ctx, argv[1]);
	}
	if (argc > 2 && JS_IsString(argv[2])) {
		origin = JS_ToCString(ctx, argv[2]);
	}
	cookie = ws_cookie(thread, url);
	id = vws_open(url, origin, protocols, cookie, ws_event, thread);
	free(cookie);
	JS_FreeCString(ctx, url);
	if (protocols != NULL) {
		JS_FreeCString(ctx, protocols);
	}
	if (origin != NULL) {
		JS_FreeCString(ctx, origin);
	}
	return JS_NewInt32(ctx, id);
}

/* __vitaWsSend(id, data): data a string, or an ArrayBuffer or a view. */
static JSValue win_vita_ws_send(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	C_WHERE;
	int32_t id = 0;
	bool ok = false;

	(void)this_val;
	if (argc < 2 || JS_ToInt32(ctx, &id, argv[0]) < 0) {
		return JS_FALSE;
	}
	if (JS_IsString(argv[1])) {
		size_t len = 0;
		const char *str = JS_ToCStringLen(ctx, &len, argv[1]);

		if (str == NULL) {
			return JS_EXCEPTION;
		}
		ok = vws_send(id, str, len, false);
		JS_FreeCString(ctx, str);
	} else {
		size_t len = 0, off = 0, bpe = 0;
		uint8_t *buf = JS_GetArrayBuffer(ctx, &len, argv[1]);

		if (buf == NULL) {
			JSValue ab;

			JS_FreeValue(ctx, JS_GetException(ctx));
			ab = JS_GetTypedArrayBuffer(ctx, argv[1], &off, &len,
						    &bpe);
			if (JS_IsException(ab)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
				return JS_FALSE;
			}
			{
				size_t total = 0;
				uint8_t *base = JS_GetArrayBuffer(ctx, &total, ab);

				if (base != NULL && off + len <= total) {
					ok = vws_send(id, base + off, len, true);
				}
			}
			JS_FreeValue(ctx, ab);
		} else {
			ok = vws_send(id, buf, len, true);
		}
	}
	return JS_NewBool(ctx, ok);
}

/* __vitaWsClose(id, code, reason) */
static JSValue win_vita_ws_close(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	int32_t id = 0, code = 0;
	size_t len = 0;
	const char *reason = NULL;

	(void)this_val;
	if (argc < 1 || JS_ToInt32(ctx, &id, argv[0]) < 0) {
		return JS_UNDEFINED;
	}
	if (argc > 1 && !JS_IsUndefined(argv[1]) &&
	    JS_ToInt32(ctx, &code, argv[1]) < 0) {
		return JS_EXCEPTION;
	}
	if (argc > 2 && JS_IsString(argv[2])) {
		reason = JS_ToCStringLen(ctx, &len, argv[2]);
	}
	vws_close(id, code, reason, len);
	if (reason != NULL) {
		JS_FreeCString(ctx, reason);
	}
	return JS_UNDEFINED;
}

/* __vitaWsBuffered(id) */
static JSValue win_vita_ws_buffered(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	int32_t id = 0;

	(void)this_val;
	if (argc < 1 || JS_ToInt32(ctx, &id, argv[0]) < 0) {
		return JS_NewInt32(ctx, 0);
	}
	return JS_NewFloat64(ctx, (double)vws_buffered(id));
}

/*
 * __vitaScriptURL(url, replace): the page gave itself a new address with
 * history.pushState or replaceState (VitaSurf). The browser shows it,
 * records it in the history and reloads it; see
 * browser_window_set_script_url.
 */
static JSValue win_vita_script_url(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *s;
	nsurl *url = NULL;
	struct hlcache_handle *h;

	(void)this_val;
	if (thread == NULL || thread->closed || thread->is_worker ||
	    thread->win == NULL || thread->win->parent != NULL || argc < 1) {
		return JS_UNDEFINED;
	}
	/* only the page on screen names the window's address */
	h = browser_window_get_content(thread->win);
	if (h == NULL || hlcache_handle_get_content(h) !=
	    (struct content *)thread->htmlc) {
		return JS_UNDEFINED;
	}
	s = JS_ToCString(ctx, argv[0]);
	if (s == NULL) {
		return JS_EXCEPTION;
	}
	if (nsurl_create(s, &url) == NSERROR_OK) {
		browser_window_set_script_url(thread->win, url,
			argc > 1 && JS_ToBool(ctx, argv[1]));
		nsurl_unref(url);
	}
	JS_FreeCString(ctx, s);
	return JS_UNDEFINED;
}

/*
 * __vitaSlots(nodes, slots): a host's own children, and for each the
 * slot that draws it or null. Replaces what was known before.
 */
static JSValue win_vita_slots(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct slot_map m;
	int64_t len64 = 0;
	unsigned len, i, buckets;

	(void)this_val;
	if (thread == NULL || argc < 2) {
		return JS_UNDEFINED;
	}
	slot_map_free(&thread->slots);
	if (JS_GetLength(ctx, argv[0], &len64) < 0 || len64 <= 0) {
		return JS_UNDEFINED;
	}
	len = (len64 > 200000) ? 200000u : (unsigned)len64;
	memset(&m, 0, sizeof(m));
	for (buckets = 16; buckets < len * 2; buckets <<= 1)
		;
	m.mask = buckets - 1;
	m.e = calloc(len, sizeof(*m.e));
	m.h = calloc(len, sizeof(*m.h));
	m.etab = malloc(buckets * sizeof(int));
	m.htab = malloc(buckets * sizeof(int));
	if (m.e == NULL || m.h == NULL || m.etab == NULL || m.htab == NULL) {
		slot_map_free(&m);
		return JS_UNDEFINED;
	}
	memset(m.etab, 0xff, buckets * sizeof(int));
	memset(m.htab, 0xff, buckets * sizeof(int));
	for (i = 0; i < len; i++) {
		JSValue nv = JS_GetPropertyUint32(ctx, argv[0], i);
		JSValue sv = JS_GetPropertyUint32(ctx, argv[1], i);
		struct dom_node *node = JS_GetOpaque(nv, node_class_id);
		struct dom_node *slot = JS_GetOpaque(sv, node_class_id);
		struct dom_node *host = NULL;
		struct slot_entry *e;
		unsigned b;
		int hi;

		JS_FreeValue(ctx, nv);
		JS_FreeValue(ctx, sv);
		if (node == NULL || slot_find_entry(&m, node) >= 0 ||
		    dom_node_get_parent_node(node, &host) != DOM_NO_ERR ||
		    host == NULL) {
			continue;
		}
		e = &m.e[m.n];
		e->node = dom_node_ref(node);
		e->host = host;
		e->slot = (slot != NULL) ? dom_node_ref(slot) : NULL;
		e->next = -1;
		for (b = slot_hash(node, m.mask); m.etab[b] >= 0;
		     b = (b + 1) & m.mask)
			;
		m.etab[b] = (int)m.n;
		if (slot != NULL) {
			/* entries arrive in order; append to the slot's list */
			hi = slot_find_head(&m, slot);
			if (hi < 0) {
				hi = (int)m.nh++;
				m.h[hi].slot = dom_node_ref(slot);
				m.h[hi].first = (int)m.n;
				for (b = slot_hash(slot, m.mask);
				     m.htab[b] >= 0; b = (b + 1) & m.mask)
					;
				m.htab[b] = hi;
			} else {
				int k = m.h[hi].first;

				while (m.e[k].next >= 0) {
					k = m.e[k].next;
				}
				m.e[k].next = (int)m.n;
			}
		}
		m.n++;
	}
	thread->slots = m;
	return JS_UNDEFINED;
}

/*
 * Whether there is a layout to read geometry from. A rebuild after a DOM
 * change runs from the scheduler, not from here: NetSurf's conversion
 * yields as it goes and code holding box pointers can be on the stack, so
 * a script that measures right after changing the document reads the
 * previous layout rather than forcing one.
 */
static bool layout_current(jsthread *thread)
{
	html_content *htmlc = thread->htmlc;

	return htmlc != NULL && htmlc->layout != NULL;
}

/*
 * Whether the boxes' styles may be behind the document (VitaSurf): it
 * changed since they were made, or a sheet did. The restyle runs from
 * the scheduler, and until it has, a style read selects again from the
 * document and the sheets as they are, as a browser's style recalc
 * would. Reading the boxes said a class just set had changed nothing.
 */
static bool style_stale(jsthread *thread)
{
	html_content *htmlc = thread->htmlc;

	if (htmlc == NULL)
		return false;
	/* boxes of what was parsed so far, laid out for a read, keep no
	 * selection context: behind once script or a sheet has changed the
	 * page since (VitaSurf) */
	if (htmlc->layout_provisional)
		return thread->parse_layout_changes != thread->page_changes ||
			thread->parse_layout_css != htmlc->css_generation;
	if (htmlc->select_ctx == NULL)
		return false;
	/* or a container came out another size, and what is inside it is
	 * yet to be selected again with it */
	return thread->dom_dirty || !html_select_ctx_current(htmlc) ||
		htmlc->container_restyle_pending;
}

static const char *thread_url(jsthread *thread)
{
	nsurl *u = thread->htmlc != NULL ?
		content_get_url(&thread->htmlc->base) : NULL;

	return u != NULL ? nsurl_access(u) : "?";
}

/*
 * Whether this page's script is to wait (VitaSurf), a worker's as its
 * page's: the navigation away from it has committed and the next page
 * is loading. The first time says so in the log, and the first time it
 * may run again says how long it waited and what for.
 */
static bool thread_frozen(jsthread *thread, enum frozen_what what)
{
	jsthread *t = thread;
	bool frozen;

	if (t->is_worker && t->owner != NULL) t = t->owner;
	if (t->closed || t->win == NULL || t->htmlc == NULL) return false;
	frozen = browser_window_scripts_frozen(t->win, &t->htmlc->base);
	if (frozen) {
		if (t->frozen_ms == 0) {
			t->frozen_ms = now_ms();
			vita_log("qjs: %.80s waits while the page replacing it "
				 "loads: its timers, sockets and requests are "
				 "held", thread_url(t));
		}
		if (what == FROZEN_TIMER) t->frozen_timers++;
		else if (what == FROZEN_MSG) t->frozen_msgs++;
		else if (what == FROZEN_XHR) t->frozen_xhrs++;
	} else if (t->frozen_ms != 0) {
		vita_log("qjs: %.80s carries on after %u ms frozen: the page "
			 "replacing it did not; %u timer runs, %u socket "
			 "messages and %u answers waited", thread_url(t),
			 (unsigned int)(now_ms() - t->frozen_ms),
			 t->frozen_timers, t->frozen_msgs, t->frozen_xhrs);
		t->frozen_ms = 0;
		t->frozen_timers = t->frozen_msgs = t->frozen_xhrs = 0;
	}
	return frozen;
}

static void timer_callback(void *p)
{
	struct js_timer *t = p;
	jsthread *thread;
	JSContext *ctx;
	JSValue global, ret;
	int level_was;

	if (t->dead) {
		return;
	}
	thread = t->thread;
	if (thread == NULL || thread->closed) {
		return;
	}
	if (thread_frozen(thread, FROZEN_TIMER)) {
		guit->misc->schedule(FROZEN_POLL_MS, timer_callback, t);
		return;
	}
	ctx = thread->ctx;
	t->running = true;
	level_was = timer_level_now;
	/* a timer set from here is one deeper; one set from a task is not
	   nested in a timer at all */
	timer_level_now = t->task ? 0 : t->level;
	begin_script(thread, SCRIPT_TIMER);
	global = JS_GetGlobalObject(ctx);
	{
		/*
		 * How long this one took, and what it was (VitaSurf).
		 * Wikipedia's 89 timers come to 23103 ms with almost no
		 * DOM work in them, and an average cannot say whether
		 * that is one enormous callback or a crowd of middling
		 * ones; the name says which part of the page it is.
		 */
		uint64_t t0 = now_ms();
		unsigned took;

		if (JS_IsString(t->func)) {
			size_t len = 0;
			const char *src = JS_ToCStringLen(ctx, &len, t->func);

			ret = src != NULL ?
				JS_Eval(ctx, src, len, "<timer string>",
					JS_EVAL_TYPE_GLOBAL) :
				JS_EXCEPTION;
			if (src != NULL) {
				JS_FreeCString(ctx, src);
			}
		} else if (JS_IsObject(t->args)) {
			JSValue few[8], *av = few;
			int64_t n = 0;
			int i;

			JS_GetLength(ctx, t->args, &n);
			if (n > 65535) n = 65535;
			if (n > 8) {
				av = malloc(sizeof(JSValue) * (size_t)n);
				if (av == NULL) {
					av = few;
					n = 8;
				}
			}
			for (i = 0; i < (int)n; i++) {
				av[i] = JS_GetPropertyUint32(ctx, t->args,
							     (uint32_t)i);
			}
			ret = JS_Call(ctx, t->func, global, (int)n, av);
			for (i = 0; i < (int)n; i++) {
				JS_FreeValue(ctx, av[i]);
			}
			if (av != few) {
				free(av);
			}
		} else {
			ret = JS_Call(ctx, t->func, global, 0, NULL);
		}
		took = (unsigned)(now_ms() - t0);

		if (took >= 50) {
			vitasurf_js_timers_slow++;
			vitasurf_ms_js_timers_slow += took;
		}
		if (took > vitasurf_ms_js_timer_max) {
			JSValue nm = JS_GetPropertyStr(ctx, t->func, "name");
			const char *ns = JS_ToCString(ctx, nm);

			vitasurf_ms_js_timer_max = took;
			if (ns != NULL && ns[0] != '\0') {
				strncpy(vitasurf_js_timer_max_name, ns,
					sizeof(vitasurf_js_timer_max_name) - 1);
				vitasurf_js_timer_max_name[
					sizeof(vitasurf_js_timer_max_name)
						- 1] = '\0';
			} else {
				strcpy(vitasurf_js_timer_max_name,
				       "(anonymous)");
			}
			if (ns != NULL) {
				JS_FreeCString(ctx, ns);
			}
			JS_FreeValue(ctx, nm);
		}
	}
	if (JS_IsException(ret)) {
		qjs_report_exception(ctx);
	}
	JS_FreeValue(ctx, ret);
	JS_FreeValue(ctx, global);
	end_script(thread);
	timer_level_now = level_was;
	t->running = false;

	/* closed while it ran: js_closethread has its list */
	if (thread->closed) {
		t->dead = true;
		return;
	}
	if (t->repeat && !t->dead) {
		/* set again from inside itself, so one level deeper */
		guit->misc->schedule(timer_wait(t->asked_ms, t->level),
				     timer_callback, t);
		t->level++;
	} else {
		t->dead = true;
		timer_free(thread, t);
	}
}


/* ------------------------------------------------------------------------ */
/* XMLHttpRequest transport                                                 */

/*
 * The JS side (prelude.js) implements XMLHttpRequest and fetch() on top of
 * __vitaFetch(url, method, headers, body, timeoutMs, callback), which runs
 * one request through NetSurf's fetch layer (so cookies, the CA bundle and
 * the user agent are the browser's) and calls back once with
 * (status, headersText, bodyText, errorOrNull, finalUrl). Cross-origin
 * responses are only handed over when Access-Control-Allow-Origin allows
 * the page's origin; redirects are followed up to a limit.
 */

#define XHR_MAX_BODY      (8 * 1024 * 1024)
#define XHR_MAX_HEADERS   (64 * 1024)
#define XHR_MAX_REDIRECTS 5

struct js_xhr {
	jsthread *thread;
	int id;
	JSValue callback;
	struct fetch *fetch;
	nsurl *url;
	nsurl *referer;      /**< the page; also the origin for CORS */
	char *post;          /**< request body, NULL for GET */
	size_t post_len;     /**< its bytes, any of which may be zero */
	char **headers;      /**< NULL-terminated "Name: value" strings */
	int status;
	char *rheaders;
	size_t rheaders_len;
	char *body;
	size_t body_len;
	char *acao;          /**< Access-Control-Allow-Origin, if any */
	bool cross_origin;
	int redirects;
	int timeout_ms;
	bool timer_set;
	/*
	 * Where the timeout stands (VitaSurf). A browser's network runs
	 * beside its script, so a request made from a script that then
	 * runs on for thirty seconds is sent and answered meanwhile and
	 * only delivered late. Here nothing reaches the network until the
	 * main loop is free again, and the timer had counted all of that
	 * script: Cloudflare's check sent chl_api_m from inside a 33 second
	 * run and it timed out 0.2 s after the run ended, never having had
	 * its time. So the clock starts when the loop is first free after
	 * send(), and when it runs out one more short turn lets the
	 * fetcher hand over an answer that has come but not been read.
	 */
	enum { XHR_TIMER_ARM, XHR_TIMER_WAIT, XHR_TIMER_GRACE } timer_stage;
	uint64_t sent_ms;     /**< when send() was called */
	uint64_t armed_ms;    /**< when the loop was first free after it */
	/*
	 * A streamed request (VitaSurf), for EventSource: progress is
	 * called with (status, headersText, bytes) once the headers are in
	 * and again with what has come since, from the scheduler rather
	 * than from inside the fetcher's callback, and the body is not
	 * kept. callback still ends it, with what was not yet handed on.
	 */
	JSValue progress;
	bool stream;
	bool stream_sched;    /**< xhr_stream_cb is scheduled */
	bool headers_done;    /**< a 2xx response's headers have all come */
	size_t streamed;      /**< bytes already handed on as progress */
	int busy;             /**< calls into script under way with it */
	bool doomed;          /**< freed while busy: free when they end */
	bool release_pending; /**< its script values, likewise */
	/* its page is frozen: the answer is handed over when it is not
	   (VitaSurf), with the error it came with */
	bool frozen_wait;
	char *frozen_err;
	struct js_xhr *next;
};

static void xhr_timeout_cb(void *p);
static void xhr_stream_cb(void *p);
static void xhr_frozen_cb(void *p);

/** scheme://host:port of a URL, malloc'd, or NULL. */
static char *url_origin(nsurl *url)
{
	char *s = NULL;
	size_t l;

	if (url == NULL ||
	    nsurl_get(url, NSURL_SCHEME | NSURL_HOST | NSURL_PORT, &s, &l) != NSERROR_OK) {
		return NULL;
	}
	return s;
}

static bool same_origin(nsurl *a, nsurl *b)
{
	char *oa = url_origin(a), *ob = url_origin(b);
	bool same = (oa != NULL && ob != NULL && strcasecmp(oa, ob) == 0);

	free(oa);
	free(ob);
	return same;
}

static void xhr_unlink(struct js_xhr *x)
{
	struct js_xhr **pp;

	if (x->thread == NULL) return;
	for (pp = &x->thread->xhrs; *pp != NULL; pp = &(*pp)->next) {
		if (*pp == x) {
			*pp = x->next;
			break;
		}
	}
}

/* what a request holds in script, given back when it ends */
static void xhr_release_values(JSContext *ctx, struct js_xhr *x)
{
	/* not under a call to one of them: the function being run would
	 * be freed while it ran */
	if (x->busy > 0) {
		x->release_pending = true;
		return;
	}
	x->release_pending = false;
	JS_FreeValue(ctx, x->callback);
	x->callback = JS_UNDEFINED;
	JS_FreeValue(ctx, x->progress);
	x->progress = JS_UNDEFINED;
}

static void xhr_free(struct js_xhr *x)
{
	int i;

	if (x->timer_set) {
		guit->misc->schedule(-1, xhr_timeout_cb, x);
		x->timer_set = false;
	}
	if (x->stream_sched) {
		guit->misc->schedule(-1, xhr_stream_cb, x);
		x->stream_sched = false;
	}
	if (x->frozen_wait) {
		guit->misc->schedule(-1, xhr_frozen_cb, x);
		x->frozen_wait = false;
	}
	free(x->frozen_err);
	x->frozen_err = NULL;
	if (x->fetch != NULL) {
		fetch_abort(x->fetch);
		x->fetch = NULL;
	}
	/* script it called is still running: the rest when it returns */
	if (x->busy > 0) {
		x->doomed = true;
		return;
	}
	if (x->headers != NULL) {
		for (i = 0; x->headers[i] != NULL; i++) free(x->headers[i]);
		free(x->headers);
	}
	if (x->url) nsurl_unref(x->url);
	if (x->referer) nsurl_unref(x->referer);
	free(x->post);
	free(x->rheaders);
	free(x->body);
	free(x->acao);
	free(x);
}

/** Whether a response may be handed to the page: same origin, or one
 * Access-Control-Allow-Origin lets it have. */
static bool xhr_origin_allowed(struct js_xhr *x)
{
	char *origin;
	bool ok;

	if (!x->cross_origin) {
		return true;
	}
	origin = url_origin(x->referer);
	ok = x->acao != NULL &&
	     (strcmp(x->acao, "*") == 0 ||
	      (origin != NULL && strcasecmp(x->acao, origin) == 0));
	free(origin);
	return ok;
}

/** Deliver the result to the JS callback and free the request. */
static void xhr_complete(struct js_xhr *x, const char *err)
{
	jsthread *thread = x->thread;

	x->fetch = NULL; /* the fetcher frees it after the final message */
	if (x->timer_set) {
		guit->misc->schedule(-1, xhr_timeout_cb, x);
		x->timer_set = false;
	}
	if (x->stream_sched) {
		guit->misc->schedule(-1, xhr_stream_cb, x);
		x->stream_sched = false;
	}
	/* the page is frozen: the answer waits, the fetch being done */
	if (thread != NULL && !thread->closed &&
	    thread_frozen(thread, x->frozen_wait ? FROZEN_ASK : FROZEN_XHR)) {
		if (!x->frozen_wait) {
			x->frozen_wait = true;
			x->frozen_err = err != NULL ? strdup(err) : NULL;
		}
		guit->misc->schedule(FROZEN_POLL_MS, xhr_frozen_cb, x);
		return;
	}
	if (err == NULL && !xhr_origin_allowed(x)) {
		err = "cross-origin response not allowed by the server";
	}
	xhr_unlink(x);
	if (thread != NULL && !thread->closed) {
		JSContext *ctx = thread->ctx;
		JSValue args[5], ret;
		int i;

		if (err != NULL) {
			vita_log("xhr: %s: %s", nsurl_access(x->url), err);
		}
		begin_script(thread, SCRIPT_XHR);
		args[0] = JS_NewInt32(ctx, x->status);
		args[1] = JS_NewStringLen(ctx, x->rheaders != NULL ? x->rheaders : "",
					  x->rheaders_len);
		/*
		 * The body as bytes, not as a string. JS_NewStringLen takes
		 * UTF-8 and rewrites anything that is not, so a response that
		 * is not text -- a font, a wasm module, a glTF model -- came
		 * across shorter than it went in and with its bytes changed.
		 * The caller decodes it when it wants text.
		 */
		args[2] = err != NULL ?
			JS_NewArrayBufferCopy(ctx, (const uint8_t *)"", 0) :
			JS_NewArrayBufferCopy(ctx,
				(const uint8_t *)(x->body != NULL ? x->body : ""),
				x->body != NULL ? x->body_len : 0);
		args[3] = err != NULL ? JS_NewString(ctx, err) : JS_NULL;
		args[4] = JS_NewString(ctx, nsurl_access(x->url));
		thread->net_done++;
		thread->net_tx += x->post_len;
		if (err != NULL) {
			thread->net_failed++;
		} else {
			size_t got = x->body != NULL ? x->body_len : 0;

			thread->net_rx += got;
			if (got + x->streamed < 1024) {
				thread->net_small++;
			}
		}
		x->busy++;
		ret = JS_Call(ctx, x->callback, JS_UNDEFINED, 5, args);
		x->busy--;
		if (JS_IsException(ret)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, ret);
		for (i = 0; i < 5; i++) JS_FreeValue(ctx, args[i]);
		xhr_release_values(ctx, x);
		end_script(thread);
	}
	x->thread = NULL;
	x->doomed = false;
	xhr_free(x);
}

/* An answer that waited for its page to thaw (VitaSurf). */
static void xhr_frozen_cb(void *p)
{
	struct js_xhr *x = p;
	char *err;

	if (x->thread != NULL && !x->thread->closed &&
	    thread_frozen(x->thread, FROZEN_ASK)) {
		guit->misc->schedule(FROZEN_POLL_MS, xhr_frozen_cb, x);
		return;
	}
	err = x->frozen_err;
	x->frozen_err = NULL;
	x->frozen_wait = false;
	xhr_complete(x, err);
	free(err);
}

/* a streamed request has something to hand on: see js_xhr.progress */
static void xhr_stream_soon(struct js_xhr *x)
{
	if (x->stream && x->headers_done && !x->stream_sched) {
		x->stream_sched = true;
		guit->misc->schedule(0, xhr_stream_cb, x);
	}
}

static void xhr_stream_cb(void *p)
{
	struct js_xhr *x = p;
	jsthread *thread = x->thread;
	JSContext *ctx;
	JSValue args[3], ret;
	int i;

	x->stream_sched = false;
	if (thread == NULL || thread->closed) {
		return;
	}
	if (thread_frozen(thread, FROZEN_ASK)) {
		x->stream_sched = true;
		guit->misc->schedule(FROZEN_POLL_MS, xhr_stream_cb, x);
		return;
	}
	if (!xhr_origin_allowed(x)) {
		/* nothing of it reaches the page */
		if (x->fetch != NULL) {
			fetch_abort(x->fetch);
			x->fetch = NULL;
		}
		x->body_len = 0;
		xhr_complete(x, "cross-origin response not allowed by the "
			     "server");
		return;
	}
	ctx = thread->ctx;
	begin_script(thread, SCRIPT_XHR);
	args[0] = JS_NewInt32(ctx, x->status);
	args[1] = JS_NewStringLen(ctx, x->rheaders != NULL ? x->rheaders : "",
				  x->rheaders_len);
	args[2] = JS_NewArrayBufferCopy(ctx,
			(const uint8_t *)(x->body != NULL ? x->body : ""),
			x->body != NULL ? x->body_len : 0);
	/* a streamed answer's bytes count as they are handed on */
	thread->net_rx += x->body != NULL ? x->body_len : 0;
	x->streamed += x->body != NULL ? x->body_len : 0;
	x->body_len = 0;
	x->busy++;
	ret = JS_Call(ctx, x->progress, JS_UNDEFINED, 3, args);
	x->busy--;
	if (JS_IsException(ret)) {
		qjs_report_exception(ctx);
	}
	JS_FreeValue(ctx, ret);
	for (i = 0; i < 3; i++) JS_FreeValue(ctx, args[i]);
	if (x->release_pending && x->busy == 0) {
		xhr_release_values(ctx, x);
	}
	end_script(thread);
	/* aborted from inside the call */
	if (x->doomed && x->busy == 0) {
		x->doomed = false;
		xhr_free(x);
	}
}

static bool xhr_start(struct js_xhr *x);

/*
 * A request's end, handed on from a task of its own (VitaSurf), as the
 * HTML standard queues one for a fetch's and an XHR's end. The fetcher
 * calls back from inside curl's poll, and the page's callback and the
 * promise jobs after it had run there, where the pump that lets
 * transfers read their sockets while script runs is refused: in build
 * 901's log Twitch's fetch callback ran 8.1 s of promise jobs so, no
 * transfer moving or ending meanwhile, and 23 fetches waited up to
 * 6.5 s for slots that were free. The frozen page's wait is the same
 * hand-over, so it goes through xhr_frozen_cb.
 */
static void xhr_complete_soon(struct js_xhr *x, const char *err)
{
	/* the fetcher frees its fetch after the final message */
	x->fetch = NULL;
	if (x->timer_set) {
		guit->misc->schedule(-1, xhr_timeout_cb, x);
		x->timer_set = false;
	}
	if (x->stream_sched) {
		guit->misc->schedule(-1, xhr_stream_cb, x);
		x->stream_sched = false;
	}
	if (x->frozen_wait) {
		return;
	}
	/* counted among what waited for a frozen page, as it was */
	if (x->thread != NULL && !x->thread->closed) {
		(void)thread_frozen(x->thread, FROZEN_XHR);
	}
	x->frozen_wait = true;
	x->frozen_err = err != NULL ? strdup(err) : NULL;
	guit->misc->schedule(0, xhr_frozen_cb, x);
}

static void xhr_fetch_callback(const fetch_msg *msg, void *p)
{
	struct js_xhr *x = p;

	switch (msg->type) {
	case FETCH_HEADER: {
		const char *h = (const char *)msg->data.header_or_data.buf;
		size_t len = msg->data.header_or_data.len;

		while (len > 0 && (h[len - 1] == '\r' || h[len - 1] == '\n')) len--;
		if (len == 0 && x->status >= 200 && x->status < 300) {
			/* the blank line after a final answer's headers */
			x->headers_done = true;
			xhr_stream_soon(x);
		}
		if (len >= 5 && strncasecmp(h, "HTTP/", 5) == 0) {
			/* the status line, with an end of its own: a
			 * fetcher's buffer need not have one */
			char line[64];
			size_t n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
			int code = 0;

			memcpy(line, h, n);
			line[n] = '\0';
			if (sscanf(line, "HTTP/%*[0-9.] %d", &code) == 1) {
				x->status = code;
			}
			/* a new status line (100 Continue, retries) restarts the headers */
			x->rheaders_len = 0;
			x->headers_done = false;
			free(x->acao);
			x->acao = NULL;
		} else if (len > 0 && x->rheaders_len + len + 2 <= XHR_MAX_HEADERS) {
			char *grown = realloc(x->rheaders, x->rheaders_len + len + 2);
			if (grown != NULL) {
				x->rheaders = grown;
				memcpy(x->rheaders + x->rheaders_len, h, len);
				x->rheaders_len += len;
				x->rheaders[x->rheaders_len++] = '\n';
				x->rheaders[x->rheaders_len] = '\0';
			}
			if (len > 28 && strncasecmp(h, "Access-Control-Allow-Origin:", 28) == 0) {
				const char *v = h + 28;
				size_t vl = len - 28;
				while (vl > 0 && (*v == ' ' || *v == '\t')) { v++; vl--; }
				free(x->acao);
				x->acao = malloc(vl + 1);
				if (x->acao != NULL) {
					memcpy(x->acao, v, vl);
					x->acao[vl] = '\0';
				}
			}
		}
		break;
	}
	case FETCH_DATA: {
		size_t len = msg->data.header_or_data.len;
		char *grown;

		if (x->body_len + len > XHR_MAX_BODY) {
			fetch_abort(x->fetch);
			x->fetch = NULL;
			xhr_complete_soon(x, "response larger than 8 MB");
			break;
		}
		grown = realloc(x->body, x->body_len + len + 1);
		if (grown == NULL) {
			fetch_abort(x->fetch);
			x->fetch = NULL;
			xhr_complete_soon(x, "out of memory");
			break;
		}
		x->body = grown;
		memcpy(x->body + x->body_len, msg->data.header_or_data.buf, len);
		x->body_len += len;
		x->body[x->body_len] = '\0';
		if (x->stream && x->status >= 200 && x->status < 300) {
			x->headers_done = true;
			xhr_stream_soon(x);
		}
		break;
	}
	case FETCH_REDIRECT: {
		nsurl *next = NULL;

		x->fetch = NULL;
		if (++x->redirects > XHR_MAX_REDIRECTS) {
			xhr_complete_soon(x, "too many redirects");
			break;
		}
		if (msg->data.redirect == NULL ||
		    nsurl_join(x->url, msg->data.redirect, &next) != NSERROR_OK) {
			xhr_complete_soon(x, "bad redirect");
			break;
		}
		nsurl_unref(x->url);
		x->url = next;
		/* redirected requests are re-issued as GET, as browsers do for 30x */
		free(x->post);
		x->post = NULL;
		x->post_len = 0;
		x->status = 0;
		x->rheaders_len = 0;
		x->body_len = 0;
		x->headers_done = false;
		free(x->acao);
		x->acao = NULL;
		x->cross_origin = !same_origin(x->url, x->referer);
		if (!xhr_start(x)) {
			xhr_complete_soon(x, "cannot start fetch");
		}
		break;
	}
	case FETCH_FINISHED:
	case FETCH_NOTMODIFIED:
	case FETCH_AUTH:
		xhr_complete_soon(x, NULL);
		break;
	case FETCH_TIMEDOUT:
		xhr_complete_soon(x, "timeout");
		break;
	case FETCH_CERT_ERR:
		xhr_complete_soon(x, "certificate error");
		break;
	case FETCH_ERROR:
		xhr_complete_soon(x, msg->data.error != NULL ? msg->data.error : "fetch error");
		break;
	default:
		break;
	}
}

static void xhr_timeout_cb(void *p)
{
	struct js_xhr *x = p;

	switch (x->timer_stage) {
	case XHR_TIMER_ARM:
		x->timer_stage = XHR_TIMER_WAIT;
		x->armed_ms = now_ms();
		guit->misc->schedule(x->timeout_ms, xhr_timeout_cb, x);
		return;
	case XHR_TIMER_WAIT:
		/* after the fetcher's next poll, which runs every 10 ms
		   while a transfer is active */
		x->timer_stage = XHR_TIMER_GRACE;
		guit->misc->schedule(30, xhr_timeout_cb, x);
		return;
	default:
		break;
	}
	/* a frozen page's request does not time out while it is frozen */
	if (x->thread != NULL && !x->thread->closed &&
	    thread_frozen(x->thread, FROZEN_ASK)) {
		guit->misc->schedule(FROZEN_POLL_MS, xhr_timeout_cb, x);
		return;
	}
	vita_log("xhr: %s timed out: %u ms after the loop was first free "
		 "to send it (%u after send(), %u of it waiting on script); "
		 "the timeout is %d ms", nsurl_access(x->url),
		 (unsigned int)(now_ms() - x->armed_ms),
		 (unsigned int)(now_ms() - x->sent_ms),
		 (unsigned int)(x->armed_ms - x->sent_ms), x->timeout_ms);
	x->timer_set = false;
	if (x->fetch != NULL) {
		fetch_abort(x->fetch);
		x->fetch = NULL;
	}
	xhr_complete(x, "timeout");
}

static bool xhr_start(struct js_xhr *x)
{
	const char **hdrs;
	char *origin_hdr = NULL, *referer_hdr = NULL;
	int n = 0, i;
	nserror err;

	while (x->headers != NULL && x->headers[n] != NULL) n++;
	hdrs = calloc((size_t)n + 3, sizeof(*hdrs));
	if (hdrs == NULL) {
		return false;
	}
	for (i = 0; i < n; i++) hdrs[i] = x->headers[i];
	/* the page's address, as the default referrer policy gives it, and
	 * Origin on a request across origins or one that is not a GET, as
	 * browsers send them */
	if (nsoption_bool(send_referer)) {
		referer_hdr = fetch_referer_header(x->url, x->referer);
		if (referer_hdr != NULL) {
			hdrs[n++] = referer_hdr;
		}
	}
	if (x->cross_origin || x->post != NULL) {
		char *origin = url_origin(x->referer);
		if (origin != NULL) {
			size_t l = strlen(origin) + 9;
			origin_hdr = malloc(l);
			if (origin_hdr != NULL) {
				snprintf(origin_hdr, l, "Origin: %s", origin);
				hdrs[n++] = origin_hdr;
			}
			free(origin);
		}
	}
	hdrs[n] = NULL;
	err = fetch_start(x->url, x->referer, xhr_fetch_callback, x, false,
			  x->post, x->post_len, NULL, true, false,
			  FETCH_DEST_EMPTY << FETCH_META_DEST, hdrs, &x->fetch);
	free(origin_hdr);
	free(referer_hdr);
	free(hdrs);
	if (err != NSERROR_OK) {
		x->fetch = NULL;
		return false;
	}
	if (x->timeout_ms > 0 && !x->timer_set) {
		/* the clock starts when the loop is next free: see
		   timer_stage */
		x->timer_stage = XHR_TIMER_ARM;
		x->sent_ms = x->armed_ms = now_ms();
		guit->misc->schedule(0, xhr_timeout_cb, x);
		x->timer_set = true;
	}
	return true;
}

/*
 * __vitaClipboardWrite(text): put text on the browser's clipboard, the
 * one selecting and copying in a page uses (VitaSurf), for the Async
 * Clipboard API's write and writeText. A page may write to it, as a
 * focused page may in Chrome; reading it back is refused in the prelude,
 * since that is asked of the user and there is no asking here.
 */
static JSValue win_vita_clipboard_write(JSContext *ctx, JSValueConst this_val,
					int argc, JSValueConst *argv)
{
	const char *text;
	size_t len = 0;

	(void)this_val;
	if (argc < 1 || guit == NULL || guit->clipboard == NULL ||
	    guit->clipboard->set == NULL) {
		return JS_FALSE;
	}
	text = JS_ToCStringLen(ctx, &len, argv[0]);
	if (text == NULL) {
		return JS_EXCEPTION;
	}
	guit->clipboard->set(text, len, NULL, 0);
	JS_FreeCString(ctx, text);
	return JS_TRUE;
}

/* __vitaLanguages() -> "fr-FR,fr": the languages Accept-Language names,
 * for navigator.languages and so Intl's default locale */
static JSValue win_vita_languages(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	const char *list = NULL;

	(void)this_val;
	(void)argc;
	(void)argv;
	if (nsoption_charp(accept_language) != NULL &&
	    nsoption_charp(accept_language)[0] != '\0') {
		list = nsoption_charp(accept_language);
	} else if (vitasurf_languages != NULL) {
		list = vitasurf_languages();
	}
	return JS_NewString(ctx, list != NULL && list[0] != '\0' ?
			    list : "en-US,en");
}

/* __vitaFetch(url, method, headers[], body, timeoutMs, callback
 * [, progress]) -> id; with progress, the response is streamed */
static JSValue win_vita_fetch(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct js_xhr *x;
	nsurl *page = NULL, *url = NULL;
	const char *url_s, *method = NULL, *body = NULL;
	uint8_t *bytes = NULL;
	size_t body_len = 0;
	bool is_bytes = false;
	int32_t timeout = 0;
	const char *scheme;

	(void)this_val;
	if (argc < 6 || thread == NULL || thread->closed || thread->win == NULL ||
	    !JS_IsFunction(ctx, argv[5])) {
		return JS_NewInt32(ctx, 0);
	}
	/*
	 * Resolve against the document's own base, not the window's URL.
	 * While a page is loading the window still reports the previous
	 * one, so a relative request went to whatever was on screen
	 * before, which for the first page of a session is a file: URL.
	 */
	if (thread->htmlc != NULL && thread->htmlc->base_url != NULL) {
		page = nsurl_ref(thread->htmlc->base_url);
	} else if (browser_window_get_url(thread->win, false, &page) != NSERROR_OK) {
		page = NULL;
	}
	if (page == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	url_s = JS_ToCString(ctx, argv[0]);
	if (url_s == NULL || nsurl_join(page, url_s, &url) != NSERROR_OK) {
		if (url_s) JS_FreeCString(ctx, url_s);
		nsurl_unref(page);
		return JS_NewInt32(ctx, 0);
	}
	JS_FreeCString(ctx, url_s);
	scheme = nsurl_access(url);
	if (strncasecmp(scheme, "http:", 5) != 0 && strncasecmp(scheme, "https:", 6) != 0) {
		vita_log("xhr: refusing %s (only http and https)", scheme);
		nsurl_unref(url);
		nsurl_unref(page);
		return JS_NewInt32(ctx, 0);
	}

	x = calloc(1, sizeof(*x));
	if (x == NULL) {
		nsurl_unref(url);
		nsurl_unref(page);
		return JS_NewInt32(ctx, 0);
	}
	x->thread = thread;
	x->id = ++thread->next_xhr_id;
	x->url = url;
	x->referer = page;
	x->callback = JS_DupValue(ctx, argv[5]);
	x->progress = JS_UNDEFINED;
	if (argc >= 7 && JS_IsFunction(ctx, argv[6])) {
		x->progress = JS_DupValue(ctx, argv[6]);
		x->stream = true;
	}
	JS_ToInt32(ctx, &timeout, argv[4]);
	x->timeout_ms = timeout > 0 ? timeout : 0;
	x->cross_origin = !same_origin(url, page);

	method = JS_ToCString(ctx, argv[1]);
	/* the body: an ArrayBuffer is its bytes as they are, a string its
	 * UTF-8, each with its length, so a zero byte does not end it */
	if (JS_IsArrayBuffer(argv[3])) {
		bytes = JS_GetArrayBuffer(ctx, &body_len, argv[3]);
		if (bytes == NULL) {
			/* detached, or empty */
			JS_FreeValue(ctx, JS_GetException(ctx));
			body_len = 0;
		}
		is_bytes = true;
	} else if (!JS_IsNull(argv[3]) && !JS_IsUndefined(argv[3])) {
		body = JS_ToCStringLen(ctx, &body_len, argv[3]);
	}
	if (method != NULL && strcasecmp(method, "GET") != 0 &&
	    strcasecmp(method, "HEAD") != 0) {
		/* the fetch layer knows GET and POST; other verbs go as POST */
		const void *from = is_bytes ? (const void *)bytes :
			(const void *)body;

		if (from == NULL) {
			body_len = 0;
		}
		x->post = malloc(body_len + 1);
		if (x->post != NULL) {
			if (body_len > 0) {
				memcpy(x->post, from, body_len);
			}
			x->post[body_len] = '\0';
			x->post_len = body_len;
		}
		if (strcasecmp(method, "POST") != 0) {
			vita_log("xhr: %s sent as POST (fetch layer limit)", method);
		}
	}
	if (method) JS_FreeCString(ctx, method);
	if (body) JS_FreeCString(ctx, body);

	if (JS_IsArray(argv[2])) {
		JSValue lenv = JS_GetPropertyStr(ctx, argv[2], "length");
		int32_t n = 0, i, k = 0;

		JS_ToInt32(ctx, &n, lenv);
		JS_FreeValue(ctx, lenv);
		if (n > 32) n = 32;
		x->headers = calloc((size_t)n + 1, sizeof(char *));
		for (i = 0; x->headers != NULL && i < n; i++) {
			JSValue hv = JS_GetPropertyUint32(ctx, argv[2], (uint32_t)i);
			const char *hs = JS_ToCString(ctx, hv);
			if (hs != NULL && strchr(hs, ':') != NULL &&
			    strchr(hs, '\n') == NULL && strchr(hs, '\r') == NULL) {
				x->headers[k++] = strdup(hs);
			}
			if (hs) JS_FreeCString(ctx, hs);
			JS_FreeValue(ctx, hv);
		}
	}

	x->next = thread->xhrs;
	thread->xhrs = x;
	if (!xhr_start(x)) {
		xhr_unlink(x);
		xhr_release_values(ctx, x);
		x->thread = NULL;
		xhr_free(x);
		return JS_NewInt32(ctx, 0);
	}
	return JS_NewInt32(ctx, x->id);
}

static JSValue win_vita_fetch_abort(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct js_xhr *x;
	int32_t id = 0;

	(void)this_val;
	if (argc < 1 || thread == NULL) return JS_UNDEFINED;
	JS_ToInt32(ctx, &id, argv[0]);
	for (x = thread->xhrs; x != NULL; x = x->next) {
		if (x->id == id) {
			xhr_unlink(x);
			xhr_release_values(ctx, x);
			x->thread = NULL;
			xhr_free(x); /* aborts the fetch; no callback follows */
			break;
		}
	}
	return JS_UNDEFINED;
}

/** Abort every request of a closing page. */
static void xhr_close_all(jsthread *thread)
{
	struct js_xhr *x = thread->xhrs;

	thread->xhrs = NULL;
	while (x != NULL) {
		struct js_xhr *next = x->next;
		xhr_release_values(thread->ctx, x);
		x->thread = NULL;
		xhr_free(x);
		x = next;
	}
}

/* ------------------------------------------------------------------------ */
/* Event dispatch                                                           */

static JSValue ev_prevent_default(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)argc; (void)argv;
	JS_SetPropertyStr(ctx, this_val, "defaultPrevented", JS_NewBool(ctx, true));
	return JS_UNDEFINED;
}

static JSValue ev_stop_propagation(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)argc; (void)argv;
	JS_SetPropertyStr(ctx, this_val, "cancelBubble", JS_NewBool(ctx, true));
	return JS_UNDEFINED;
}

/**
 * Whether an event is one of the keyboard events.
 *
 * libdom has no way to ask an event what kind it is, so this goes by
 * the name, which is what decides the shape of the object a page
 * expects anyway.
 */
static bool event_is_keyboard(struct dom_event *evt)
{
	dom_string *type = NULL;
	bool is_key = false;

	if (dom_event_get_type(evt, &type) != DOM_NO_ERR || type == NULL) {
		return false;
	}
	is_key = dom_string_isequal(type, corestring_dom_keydown) ||
		 dom_string_isequal(type, corestring_dom_keypress) ||
		 dom_string_isequal(type, corestring_dom_keyup);
	dom_string_unref(type);
	return is_key;
}


/* A mutation event's own fields (VitaSurf): relatedNode, prevValue,
   newValue, attrName and attrChange, as DOM Level 3 Events gives them,
   which __vitaNativeEvent puts on the page's event. */
static void wrap_mutation_fields(JSContext *ctx, JSValue obj,
				 struct dom_event *evt)
{
	static const char *const names[] = {
		"DOMNodeInserted", "DOMNodeRemoved",
		"DOMNodeInsertedIntoDocument", "DOMNodeRemovedFromDocument",
		"DOMAttrModified", "DOMCharacterDataModified",
		"DOMSubtreeModified"
	};
	dom_string *type = NULL, *str = NULL;
	struct dom_node *related = NULL;
	dom_mutation_type change;
	JSValue m;
	size_t i, len;
	bool found = false;

	if (dom_event_get_type(evt, &type) != DOM_NO_ERR || type == NULL)
		return;
	len = dom_string_byte_length(type);
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (strlen(names[i]) == len &&
		    memcmp(names[i], dom_string_data(type), len) == 0) {
			found = true;
			break;
		}
	}
	dom_string_unref(type);
	if (!found)
		return;
	m = JS_NewObject(ctx);
	if (dom_mutation_event_get_related_node(evt, &related) ==
	    DOM_NO_ERR && related != NULL) {
		JS_SetPropertyStr(ctx, m, "relatedNode",
				  wrap_node(ctx, related));
		dom_node_unref(related);
	} else {
		JS_SetPropertyStr(ctx, m, "relatedNode", JS_NULL);
	}
#define MUT_STR(getter, name) \
	str = NULL; \
	JS_SetPropertyStr(ctx, m, name, \
		getter(evt, &str) == DOM_NO_ERR && str != NULL ? \
		JS_NewStringLen(ctx, dom_string_data(str), \
				dom_string_byte_length(str)) : \
		JS_NewString(ctx, "")); \
	if (str != NULL) dom_string_unref(str);
	MUT_STR(dom_mutation_event_get_prev_value, "prevValue")
	MUT_STR(dom_mutation_event_get_new_value, "newValue")
	MUT_STR(dom_mutation_event_get_attr_name, "attrName")
#undef MUT_STR
	if (dom_mutation_event_get_attr_change(evt, &change) != DOM_NO_ERR)
		change = 0;
	/* the kind of change, for an attribute's event alone */
	JS_SetPropertyStr(ctx, m, "attrChange", JS_NewInt32(ctx,
		i != 4 ? 0 :
		change == DOM_MUTATION_MODIFICATION ? 1 :
		change == DOM_MUTATION_ADDITION ? 2 :
		change == DOM_MUTATION_REMOVAL ? 3 : 0));
	JS_SetPropertyStr(ctx, obj, "__vsMutation", m);
}

static JSValue wrap_event(JSContext *ctx, struct dom_event *evt)
{
	JSValue obj = JS_NewObject(ctx);
	dom_string *type = NULL;
	struct dom_event_target *target = NULL;

	/* an event this browser made and sent, not one a page made: those
	 * reach listeners as the page's own objects (VitaSurf) */
	JS_SetPropertyStr(ctx, obj, "isTrusted", JS_TRUE);

	if (dom_event_get_type(evt, &type) == DOM_NO_ERR && type != NULL) {
		JS_SetPropertyStr(ctx, obj, "type",
			JS_NewStringLen(ctx, dom_string_data(type),
					dom_string_byte_length(type)));
		dom_string_unref(type);
	}
	if (dom_event_get_target(evt, &target) == DOM_NO_ERR &&
	    target != NULL) {
		JS_SetPropertyStr(ctx, obj, "target",
				  wrap_node(ctx, (struct dom_node *)target));
		dom_node_unref((struct dom_node *)target);
	}
	target = NULL;
	if (dom_event_get_current_target(evt, &target) == DOM_NO_ERR &&
	    target != NULL) {
		JS_SetPropertyStr(ctx, obj, "currentTarget",
				  wrap_node(ctx, (struct dom_node *)target));
		dom_node_unref((struct dom_node *)target);
	}
	/*
	 * A key event carries which key it was, which is how a page
	 * tells Enter from Escape from a letter. Without these a
	 * listener saw undefined and every "if (e.key === 'Enter')"
	 * was false, so a form never submitted and a dialog never
	 * closed.
	 */
	if (event_is_keyboard(evt)) {
		dom_keyboard_event *kevt = (dom_keyboard_event *) evt;
		dom_string *key = NULL;
		bool flag = false;
		uint32_t code = 0;

		if (dom_keyboard_event_get_key(kevt, &key) == DOM_NO_ERR &&
		    key != NULL) {
			const char *data = dom_string_data(key);
			size_t len = dom_string_byte_length(key);

			JS_SetPropertyStr(ctx, obj, "key",
					  JS_NewStringLen(ctx, data, len));
			/* the legacy numbers a page may still read */
			if (len == 1) {
				code = (uint32_t) (unsigned char) data[0];
				if (code >= 'a' && code <= 'z') {
					code -= 32;
				}
			}
			dom_string_unref(key);
			key = NULL;
		}
		if (dom_keyboard_event_get_code(kevt, &key) == DOM_NO_ERR &&
		    key != NULL) {
			JS_SetPropertyStr(ctx, obj, "code",
					  JS_NewStringLen(ctx,
						dom_string_data(key),
						dom_string_byte_length(key)));
			dom_string_unref(key);
		}
		JS_SetPropertyStr(ctx, obj, "keyCode", JS_NewInt32(ctx, (int) code));
		JS_SetPropertyStr(ctx, obj, "which", JS_NewInt32(ctx, (int) code));
		JS_SetPropertyStr(ctx, obj, "charCode", JS_NewInt32(ctx, 0));
		if (dom_keyboard_event_get_ctrl_key(kevt, &flag) != DOM_NO_ERR) {
			flag = false;
		}
		JS_SetPropertyStr(ctx, obj, "ctrlKey", JS_NewBool(ctx, flag));
		if (dom_keyboard_event_get_shift_key(kevt, &flag) != DOM_NO_ERR) {
			flag = false;
		}
		JS_SetPropertyStr(ctx, obj, "shiftKey", JS_NewBool(ctx, flag));
		if (dom_keyboard_event_get_alt_key(kevt, &flag) != DOM_NO_ERR) {
			flag = false;
		}
		JS_SetPropertyStr(ctx, obj, "altKey", JS_NewBool(ctx, flag));
		JS_SetPropertyStr(ctx, obj, "metaKey", JS_NewBool(ctx, false));
		JS_SetPropertyStr(ctx, obj, "repeat", JS_NewBool(ctx, false));
		JS_SetPropertyStr(ctx, obj, "isComposing", JS_NewBool(ctx, false));
	}

	/* what the event is, for the prelude to make the object a
	 * browser would hand over (VitaSurf) */
	{
		bool flag = false;

		if (dom_event_get_bubbles(evt, &flag) != DOM_NO_ERR) {
			flag = false;
		}
		JS_SetPropertyStr(ctx, obj, "bubbles", JS_NewBool(ctx, flag));
		if (dom_event_get_cancelable(evt, &flag) != DOM_NO_ERR) {
			flag = false;
		}
		JS_SetPropertyStr(ctx, obj, "cancelable", JS_NewBool(ctx, flag));
	}
	/* and where the pointer was, when it was the pointer */
	if (html_pointer_current.evt == evt) {
		JSValue p = JS_NewObject(ctx);

		JS_SetPropertyStr(ctx, p, "x",
				  JS_NewInt32(ctx, html_pointer_current.x));
		JS_SetPropertyStr(ctx, p, "y",
				  JS_NewInt32(ctx, html_pointer_current.y));
		JS_SetPropertyStr(ctx, p, "button",
				  JS_NewInt32(ctx, html_pointer_current.button));
		JS_SetPropertyStr(ctx, p, "buttons",
				  JS_NewInt32(ctx, html_pointer_current.buttons));
		JS_SetPropertyStr(ctx, p, "detail",
				  JS_NewInt32(ctx, html_pointer_current.detail));
		JS_SetPropertyStr(ctx, p, "touch",
				  JS_NewBool(ctx, html_pointer_current.touch));
		JS_SetPropertyStr(ctx, obj, "__vsPointer", p);
	}
	wrap_mutation_fields(ctx, obj, evt);
	JS_SetPropertyStr(ctx, obj, "defaultPrevented", JS_NewBool(ctx, false));
	JS_SetPropertyStr(ctx, obj, "cancelBubble", JS_NewBool(ctx, false));
	JS_SetPropertyStr(ctx, obj, "preventDefault",
			  JS_NewCFunction(ctx, ev_prevent_default, "preventDefault", 0));
	JS_SetPropertyStr(ctx, obj, "stopPropagation",
			  JS_NewCFunction(ctx, ev_stop_propagation, "stopPropagation", 0));
	JS_SetPropertyStr(ctx, obj, "stopImmediatePropagation",
			  JS_NewCFunction(ctx, ev_stop_propagation, "stopImmediatePropagation", 0));
	return obj;
}

/*
 * The object a native event reaches script as (VitaSurf). NetSurf's own
 * events -- a click, a key, focus -- were a plain object made afresh for
 * each listener: not an Event, no position, and what one listener set
 * on it the next did not see. A browser hands every listener the same
 * MouseEvent, PointerEvent or KeyboardEvent, so the prelude makes one of
 * those from what wrap_event read, and it is kept until the dispatch is
 * over (js_event_cleanup), holding a reference so the address cannot
 * come back as another event meanwhile.
 */
/*
 * When the user last did something that counts as activation, as the
 * HTML standard lists them (VitaSurf): a key, a press, a tap. Media with
 * sound, and an AudioContext, may start on a page the user has activated
 * at any time, or on one a navigation reached from a page of its origin
 * the user had activated, as Chrome's autoplay policy has it (sticky
 * activation, and "had sticky activation before navigation"); and within
 * five seconds of any activation, as one in a frame counts for the page
 * around it. A media element had been allowed sound only within five
 * seconds of one, so YouTube's watch page, reached by tapping a
 * thumbnail and asking to play some eight seconds later in build 975's
 * log, was refused and played muted.
 */
static uint64_t user_activation_ms;
/* the origin of the last top page the user activated, and its window */
static char activated_origin[256];
static struct browser_window *activated_win;

/* a top page's origin, as scheme://host:port */
static bool thread_origin(jsthread *thread, char *buf, size_t len)
{
	nsurl *u = thread->htmlc != NULL ?
		content_get_url(&thread->htmlc->base) : NULL;
	char *o = NULL;
	size_t n = 0;

	if (u == NULL || nsurl_get(u, NSURL_SCHEME | NSURL_HOST | NSURL_PORT,
				   &o, &n) != NSERROR_OK) {
		return false;
	}
	snprintf(buf, len, "%s", o);
	free(o);
	return true;
}

static void note_activation(jsthread *thread, struct dom_event *evt)
{
	dom_string *type = NULL;

	if (dom_event_get_type(evt, &type) != DOM_NO_ERR || type == NULL) {
		return;
	}
	if (dom_string_isequal(type, corestring_dom_keydown) ||
	    dom_string_isequal(type, corestring_dom_mousedown) ||
	    dom_string_isequal(type, corestring_dom_click) ||
	    dom_string_isequal(type, corestring_dom_touchend)) {
		user_activation_ms = now_ms();
		thread->activated = true;
		if (thread->win != NULL && thread->win->parent == NULL &&
		    thread_origin(thread, activated_origin,
				  sizeof(activated_origin))) {
			activated_win = thread->win;
		}
	}
	dom_string_unref(type);
}

/* a new top page's realm: had the page before it, of its origin, been
 * activated (VitaSurf) */
static void activation_before(jsthread *thread)
{
	char o[256];

	if (thread->win == NULL || thread->win->parent != NULL) {
		return;
	}
	if (activated_win == thread->win && activated_origin[0] != '\0' &&
	    thread_origin(thread, o, sizeof(o)) &&
	    strcmp(o, activated_origin) == 0) {
		thread->activated_before = true;
	}
	/* it is the page before this one that counts, not one further back */
	activated_origin[0] = '\0';
	activated_win = NULL;
}

/* __vitaUserActive(sticky) -> whether media may start with sound on this
 * page: the user activated it, or the page of its origin before it, or
 * anything in the last five seconds; with sticky, the first two alone
 * (an AudioContext starts running only so, as Chrome's autoplay policy
 * has it) */
static JSValue win_vita_user_active(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	/* a video or sound opened by itself was asked for */
	bool sticky = thread != NULL &&
		(thread->activated || thread->activated_before ||
		 (thread->htmlc != NULL && thread->htmlc->media_document));

	(void)this_val;
	if (argc > 0 && JS_IsString(argv[0])) {
		/* "transient": the last five seconds alone, as copying to
		 * the clipboard asks (VitaSurf) */
		return JS_NewBool(ctx, user_activation_ms != 0 &&
				  now_ms() - user_activation_ms < 5000);
	}
	if (argc > 0 && JS_ToBool(ctx, argv[0])) {
		return JS_NewBool(ctx, sticky);
	}
	return JS_NewBool(ctx, sticky || (user_activation_ms != 0 &&
			  now_ms() - user_activation_ms < 5000));
}

static JSValue native_event(jsthread *thread, struct dom_event *evt)
{
	JSContext *ctx = thread->ctx;
	JSValue obj, global, fn, r;
	unsigned i;

	note_activation(thread, evt);

	for (i = 0; i < NATIVE_EVENTS; i++) {
		if (thread->native_evt[i] == evt) {
			return JS_DupValue(ctx, thread->native_obj[i]);
		}
	}
	obj = wrap_event(ctx, evt);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaNativeEvent");
	if (JS_IsFunction(ctx, fn)) {
		r = JS_Call(ctx, fn, global, 1, &obj);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		} else if (JS_IsObject(r)) {
			JS_FreeValue(ctx, obj);
			obj = r;
			r = JS_UNDEFINED;
		}
		JS_FreeValue(ctx, r);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	i = thread->native_next++ % NATIVE_EVENTS;
	if (thread->native_evt[i] != NULL) {
		dom_event_unref(thread->native_evt[i]);
		JS_FreeValue(ctx, thread->native_obj[i]);
	}
	dom_event_ref(evt);
	thread->native_evt[i] = evt;
	thread->native_obj[i] = JS_DupValue(ctx, obj);
	return obj;
}

/* Let a dispatched event's object go. */
static void native_event_drop(jsthread *thread, struct dom_event *evt)
{
	unsigned i;

	for (i = 0; i < NATIVE_EVENTS; i++) {
		if (thread->native_evt[i] == evt) {
			dom_event_unref(evt);
			JS_FreeValue(thread->ctx, thread->native_obj[i]);
			thread->native_evt[i] = NULL;
			thread->native_obj[i] = JS_UNDEFINED;
		}
	}
}

static void native_events_free(jsthread *thread)
{
	unsigned i;

	for (i = 0; i < NATIVE_EVENTS; i++) {
		if (thread->native_evt[i] != NULL) {
			native_event_drop(thread, thread->native_evt[i]);
		}
	}
}

/*
 * The listeners of a destroyed thread, still registered with libdom,
 * until no dispatch is walking a node's list (VitaSurf). Their nodes can
 * outlive the thread: the page kept a frame's document, or a frame's
 * script listened on the page's nodes. Freeing them with the thread left
 * libdom calling freed memory, and build 478 crashed on claude.ai.
 */
static struct js_listener *orphan_listeners;
static int trampoline_depth;
static bool orphan_sweep_due;

static void orphan_listener_free(struct js_listener *l)
{
	if (l->node != NULL && l->type != NULL && l->dom_listener != NULL) {
		dom_event_target_remove_event_listener(l->node, l->type,
						       l->dom_listener,
						       l->capture);
	}
	if (l->dom_listener != NULL) dom_event_listener_unref(l->dom_listener);
	if (l->type != NULL) dom_string_unref(l->type);
	if (l->node != NULL) dom_node_unref(l->node);
	free(l);
}

static void orphan_sweep_cb(void *p)
{
	(void)p;
	orphan_sweep_due = false;
	if (trampoline_depth > 0) {
		orphan_sweep_due = true;
		guit->misc->schedule(10, orphan_sweep_cb, NULL);
		return;
	}
	while (orphan_listeners != NULL) {
		struct js_listener *l = orphan_listeners;

		orphan_listeners = l->next;
		orphan_listener_free(l);
	}
}

/** Unregister and free a destroyed thread's listener, now or later. */
static void orphan_listener(struct js_listener *l)
{
	l->thread = NULL;
	l->dead = true;
	if (trampoline_depth == 0) {
		orphan_listener_free(l);
		return;
	}
	/* a dispatch is walking some node's list: taking l off it now
	 * could corrupt that walk */
	l->next = orphan_listeners;
	orphan_listeners = l;
	if (!orphan_sweep_due) {
		orphan_sweep_due = true;
		guit->misc->schedule(0, orphan_sweep_cb, NULL);
	}
}

static void listener_trampoline(struct dom_event *evt, void *pw)
{
	struct js_listener *l = pw;
	jsthread *thread = l->thread;
	JSContext *ctx;
	JSValue global, event_obj, ret, args[1], flag;
	struct js_dispatch *d;

	if (thread == NULL || thread->closed) {
		return;
	}
	/* spent, or removed while a dispatch was walking the list */
	if (l->dead) {
		return;
	}
	ctx = thread->ctx;
	trampoline_depth++;
	thread->event_depth++;
	begin_script(thread, SCRIPT_EVENT);
	/* this is the element the listener was added to, or the window */
	global = l->on_window ? JS_GetGlobalObject(ctx) :
		wrap_node(ctx, l->node);
	/* an event dispatchEvent created keeps its JS object (detail etc) */
	for (d = thread->dispatches; d != NULL; d = d->next) {
		if (d->evt == evt) {
			break;
		}
	}
	if (d != NULL) {
		struct dom_event_target *target = NULL;

		event_obj = JS_DupValue(ctx, d->obj);
		if (dom_event_get_target(evt, &target) == DOM_NO_ERR &&
		    target != NULL) {
			JS_SetPropertyStr(ctx, event_obj, "target",
					  wrap_node(ctx, (struct dom_node *)target));
			dom_node_unref((struct dom_node *)target);
		}
	} else {
		event_obj = native_event(thread, evt);
	}
	/* the node or window whose listener this is (VitaSurf): an event
	 * the browser sends is one object for all its listeners, and
	 * kept the currentTarget it was made with, null, at every one */
	JS_SetPropertyStr(ctx, event_obj, "currentTarget",
			  JS_DupValue(ctx, global));
	/* the node it was sent to, which composedPath starts from when the
	 * target this listener sees is a shadow host */
	{
		struct dom_event_target *origin = NULL;

		if (dom_event_get_origin(evt, &origin) == DOM_NO_ERR &&
		    origin != NULL) {
			JS_SetPropertyStr(ctx, event_obj, "__vsOrigin",
					  wrap_node(ctx,
						(struct dom_node *)origin));
		}
	}
	/* which phase the listener is being called in, which an event out
	 * of dispatch does not have at all */
	if (l->on_window && thread->window_phase != 0) {
		JS_SetPropertyStr(ctx, event_obj, "eventPhase",
				  JS_NewInt32(ctx, thread->window_phase));
	} else {
		dom_event_flow_phase phase = DOM_AT_TARGET;

		if (dom_event_get_event_phase(evt, &phase) == DOM_NO_ERR) {
			JS_SetPropertyStr(ctx, event_obj, "eventPhase",
					  JS_NewInt32(ctx, (int)phase));
		}
	}
	args[0] = event_obj;
	/* while a passive listener runs, the event refuses to be cancelled */
	if (l->passive) {
		JS_SetPropertyStr(ctx, event_obj, "__vitaPassive", JS_TRUE);
	}
	/* window.event is the event while a listener has it (VitaSurf):
	 * older code reads it instead of taking the argument */
	{
		JSValue win = JS_GetGlobalObject(ctx);
		JSValue prev = JS_GetPropertyStr(ctx, win, "event");

		JS_SetPropertyStr(ctx, win, "event",
				  JS_DupValue(ctx, event_obj));
		if (JS_IsFunction(ctx, l->func)) {
			ret = JS_Call(ctx, l->func, global, 1, args);
		} else {
			/* an EventListener object: its handleEvent, with
			 * the object as this, looked up at each call */
			JSValue he = JS_GetPropertyStr(ctx, l->func,
						       "handleEvent");

			ret = JS_IsFunction(ctx, he) ?
				JS_Call(ctx, he, l->func, 1, args) :
				JS_UNDEFINED;
			JS_FreeValue(ctx, he);
		}
		JS_SetPropertyStr(ctx, win, "event", prev);
		JS_FreeValue(ctx, win);
	}
	if (l->passive) {
		JS_SetPropertyStr(ctx, event_obj, "__vitaPassive", JS_FALSE);
	}
	/* and none once the listener is done, as after a dispatch */
	if (d == NULL) {
		JS_SetPropertyStr(ctx, event_obj, "currentTarget", JS_NULL);
	}
	if (JS_IsException(ret)) {
		qjs_report_exception(ctx);
	}
	JS_FreeValue(ctx, ret);
	/* carry the listener's decisions back into the DOM dispatch */
	flag = JS_GetPropertyStr(ctx, event_obj, "defaultPrevented");
	if (JS_ToBool(ctx, flag) == 1) {
		if (l->passive) {
			/* a passive listener does not get to cancel: put
			 * the flag back so the page keeps scrolling */
			JS_SetPropertyStr(ctx, event_obj, "defaultPrevented",
					  JS_FALSE);
		} else {
			dom_event_prevent_default(evt);
		}
	}
	JS_FreeValue(ctx, flag);
	flag = JS_GetPropertyStr(ctx, event_obj, "cancelBubble");
	if (JS_ToBool(ctx, flag) == 1) {
		dom_event_stop_propagation(evt);
	}
	JS_FreeValue(ctx, flag);
	/* stopImmediatePropagation: the rest on this target as well
	 * (VitaSurf), which went on being called */
	flag = JS_GetPropertyStr(ctx, event_obj, "__stopNow");
	if (JS_ToBool(ctx, flag) == 1) {
		dom_event_stop_immediate_propagation(evt);
		thread->stop_now_seen = true;
	}
	JS_FreeValue(ctx, flag);
	JS_FreeValue(ctx, event_obj);
	JS_FreeValue(ctx, global);
	end_script(thread);
	thread->event_depth--;
	trampoline_depth--;
	/*
	 * A once listener is spent. It cannot be freed here: libdom is
	 * still inside the dispatch that is walking the list it is in, and
	 * taking it off underneath that walk corrupts it. Mark it inert
	 * and let the next add or remove, outside any dispatch, free it.
	 */
	if (l->once) {
		l->dead = true;
		if (l->thread != NULL) {
			l->thread->dead_listeners++;
		}
	}
}

/*
 * Run the window's listeners for evt (VitaSurf): which is 1 for the
 * capturing ones, 3 for the bubbling ones and 2 for all of them, when
 * the window is the target. They are collected first, as a listener may
 * add or remove others.
 */
static void run_window_listeners(jsthread *thread, struct dom_event *evt,
				 int which)
{
	struct js_listener *l, **run = NULL;
	dom_string *type = NULL;
	unsigned n = 0, cap = 0, i;

	if (thread == NULL || thread->closed || thread->win_listeners == NULL ||
	    dom_event_get_type(evt, &type) != DOM_NO_ERR || type == NULL) {
		return;
	}
	if (thread->win_mutation == 0 && type_is_mutation(type)) {
		/* each edit dispatches some; none is wanted here */
		dom_string_unref(type);
		return;
	}
	for (l = thread->win_listeners; l != NULL; l = l->win_next) {
		if (!l->on_window || l->dead || l->type == NULL ||
		    (which == 1 && !l->capture) ||
		    (which == 3 && l->capture) ||
		    !dom_string_isequal(l->type, type)) {
			continue;
		}
		if (n == cap) {
			struct js_listener **g;

			cap = cap ? cap * 2 : 8;
			g = realloc(run, cap * sizeof(*run));
			if (g == NULL) break;
			run = g;
		}
		run[n++] = l;
	}
	dom_string_unref(type);
	/* registration order: the thread's list is newest first */
	thread->stop_now_seen = false;
	thread->event_depth++;
	for (i = n; i > 0; i--) {
		listener_trampoline(evt, run[i - 1]);
		if (thread->closed || thread->stop_now_seen) break;
	}
	thread->event_depth--;
	free(run);
}

/* libdom's window step: a dispatch in a page's document reaches here
 * before its capture phase and after its bubbling phase */
static void window_hook(struct dom_event *evt, struct dom_document *doc,
			bool capture, void *pw)
{
	jsthread *t;

	(void)pw;
	for (t = all_threads; t != NULL; t = t->all_next) {
		if (!t->closed && !t->is_worker && thread_document(t) == doc) {
			break;
		}
	}
	if (t != NULL) {
		run_window_listeners(t, evt, capture ? 1 : 3);
	}
}

/* ------------------------------------------------------------------------ */
/* Selector candidate search                                                */

static void free_keys(struct find_key *keys, int n)
{
	int i, j;

	for (i = 0; i < n; i++) {
		free(keys[i].tag);
		free(keys[i].id);
		for (j = 0; j < keys[i].nclasses; j++) {
			free(keys[i].classes[j]);
		}
		free(keys[i].classes);
		if (keys[i].classes_lwc != NULL) {
			for (j = 0; j < keys[i].nclasses; j++)
				lwc_string_unref(keys[i].classes_lwc[j]);
			free(keys[i].classes_lwc);
		}
		for (j = 0; j < keys[i].nattrs; j++) {
			if (keys[i].attrs[j] != NULL)
				dom_string_unref(keys[i].attrs[j]);
			if (keys[i].attrs_lc[j] != NULL)
				dom_string_unref(keys[i].attrs_lc[j]);
		}
		free(keys[i].attrs);
		free(keys[i].attrs_lc);
	}
	free(keys);
}

/** strdup of a JS string property, or NULL when absent. */
static char *key_string(JSContext *ctx, JSValueConst obj, const char *name)
{
	JSValue v = JS_GetPropertyStr(ctx, obj, name);
	const char *cs;
	char *out = NULL;

	if (!JS_IsString(v)) {
		JS_FreeValue(ctx, v);
		return NULL;
	}
	cs = JS_ToCString(ctx, v);
	if (cs != NULL) {
		out = strdup(cs);
		JS_FreeCString(ctx, cs);
	}
	JS_FreeValue(ctx, v);
	return out;
}

static struct find_key *build_keys(JSContext *ctx, JSValueConst arr, int *count)
{
	struct find_key *keys;
	uint32_t n = 0, i;
	JSValue len = JS_GetPropertyStr(ctx, arr, "length");

	JS_ToUint32(ctx, &n, len);
	JS_FreeValue(ctx, len);
	if (n == 0 || n > 64) {
		return NULL;
	}
	keys = calloc(n, sizeof(*keys));
	if (keys == NULL) {
		return NULL;
	}
	for (i = 0; i < n; i++) {
		JSValue k = JS_GetPropertyUint32(ctx, arr, i);
		JSValue cls, clen;
		uint32_t c = 0, j;

		/* a key need not have every part, and reading length from
		 * one that is missing would throw and leave the exception
		 * pending behind a value returned as if all were well:
		 * getElementsByClassName's key has only classes */
		if (!JS_IsObject(k)) {
			JS_FreeValue(ctx, k);
			continue;
		}
		keys[i].tag = key_string(ctx, k, "tag");
		keys[i].id = key_string(ctx, k, "id");
		cls = JS_GetPropertyStr(ctx, k, "classes");
		clen = JS_IsObject(cls) ?
			JS_GetPropertyStr(ctx, cls, "length") : JS_UNDEFINED;
		JS_ToUint32(ctx, &c, clen);
		JS_FreeValue(ctx, clen);
		if (c > 0 && c <= 16) {
			keys[i].classes = calloc(c, sizeof(char *));
			if (keys[i].classes != NULL) {
				for (j = 0; j < c; j++) {
					JSValue cv = JS_GetPropertyUint32(ctx, cls, j);
					const char *cs = JS_ToCString(ctx, cv);

					if (cs != NULL) {
						keys[i].classes[keys[i].nclasses++] = strdup(cs);
						JS_FreeCString(ctx, cs);
					}
					JS_FreeValue(ctx, cv);
				}
			}
		}
		JS_FreeValue(ctx, cls);
		/* interned, to be found in the element's own list by address
		 * (VitaSurf) */
		if (keys[i].nclasses > 0) {
			lwc_string **l = calloc(keys[i].nclasses, sizeof(*l));

			for (j = 0; l != NULL && j < (uint32_t)keys[i].nclasses;
			     j++) {
				if (lwc_intern_string(keys[i].classes[j],
						strlen(keys[i].classes[j]),
						&l[j]) != lwc_error_ok) {
					while (j-- > 0) lwc_string_unref(l[j]);
					free(l);
					l = NULL;
				}
			}
			keys[i].classes_lwc = l;
		}
		/* the attribute names the compound needs (VitaSurf) */
		{
			JSValue at = JS_GetPropertyStr(ctx, k, "attrs");
			JSValue alen = JS_IsObject(at) ?
				JS_GetPropertyStr(ctx, at, "length") : JS_UNDEFINED;
			uint32_t na = 0;

			JS_ToUint32(ctx, &na, alen);
			JS_FreeValue(ctx, alen);
			if (na > 0 && na <= 16) {
				keys[i].attrs = calloc(na, sizeof(dom_string *));
				keys[i].attrs_lc = calloc(na, sizeof(dom_string *));
			}
			if (keys[i].attrs != NULL && keys[i].attrs_lc != NULL) {
				for (j = 0; j < na; j++) {
					JSValue av = JS_GetPropertyUint32(ctx, at, j);
					char *nm = key_string(ctx, av, "name");

					JS_FreeValue(ctx, av);
					if (nm == NULL || nm[0] == '\0') {
						free(nm);
						continue;
					}
					keys[i].attrs[keys[i].nattrs] =
						to_dom_string(nm);
					{
						char *c;

						for (c = nm; *c; c++) {
							if (*c >= 'A' && *c <= 'Z')
								*c = (char) (*c + 32);
						}
					}
					keys[i].attrs_lc[keys[i].nattrs] =
						to_dom_string(nm);
					free(nm);
					if (keys[i].attrs[keys[i].nattrs] == NULL)
						continue;
					keys[i].nattrs++;
				}
			}
			JS_FreeValue(ctx, at);
		}
		JS_FreeValue(ctx, k);
	}
	*count = (int)n;
	return keys;
}

/** Whether a class attribute contains name as a whole word. */
static bool class_present(const char *list, size_t len, const char *name)
{
	size_t nlen = strlen(name);
	size_t i = 0;

	while (i < len) {
		size_t start;

		while (i < len && (list[i] == ' ' || list[i] == '\t' ||
				   list[i] == '\n' || list[i] == '\r' ||
				   list[i] == '\f')) {
			i++;
		}
		start = i;
		while (i < len && !(list[i] == ' ' || list[i] == '\t' ||
				    list[i] == '\n' || list[i] == '\r' ||
				    list[i] == '\f')) {
			i++;
		}
		if (i - start == nlen && memcmp(list + start, name, nlen) == 0) {
			return true;
		}
	}
	return false;
}

static bool key_matches(struct dom_node *n, const struct find_key *k,
			dom_string *tag, dom_string *id, dom_string *cls,
			lwc_string **cl, uint32_t ncl)
{
	int i;

	(void)n;
	if (k->tag != NULL) {
		size_t tl = strlen(k->tag);

		if (tag == NULL || dom_string_byte_length(tag) != tl ||
		    strncasecmp(dom_string_data(tag), k->tag, tl) != 0) {
			return false;
		}
	}
	if (k->id != NULL) {
		size_t il = strlen(k->id);

		if (id == NULL || dom_string_byte_length(id) != il ||
		    memcmp(dom_string_data(id), k->id, il) != 0) {
			return false;
		}
	}
	for (i = 0; i < k->nclasses; i++) {
		if (k->classes_lwc != NULL) {
			uint32_t j;

			for (j = 0; j < ncl; j++) {
				if (cl[j] == k->classes_lwc[i]) break;
			}
			if (j == ncl) return false;
			continue;
		}
		if (cls == NULL ||
		    !class_present(dom_string_data(cls),
				   dom_string_byte_length(cls),
				   k->classes[i])) {
			return false;
		}
	}
	for (i = 0; i < k->nattrs; i++) {
		bool has = false;

		dom_element_has_attribute(n, k->attrs[i], &has);
		if (!has && k->attrs_lc[i] != NULL) {
			dom_element_has_attribute(n, k->attrs_lc[i], &has);
		}
		if (!has) {
			return false;
		}
	}
	return true;
}

/*
 * __vitaFind(root, keys): every element under root matching at least one
 * key, in document order. root may be a node or null for the document.
 */
static JSValue vita_find_impl(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv);

/*
 * The same, counted and timed (VitaSurf). This walks the tree, and a
 * page whose promise jobs cost a millisecond each may simply be asking
 * it to do so a great many times. It has several exits, so the timing
 * wraps it rather than being threaded through each one.
 */
static JSValue win_vita_find(JSContext *ctx, JSValueConst this_val,
			     int argc, JSValueConst *argv)
{
	C_WHERE;
	uint64_t t0 = now_ms();
	JSValue r = vita_find_impl(ctx, this_val, argc, argv);

	vitasurf_js_finds++;
	vitasurf_ms_js_finds += (unsigned)(now_ms() - t0);
	return r;
}

static JSValue vita_find_impl(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *root = NULL;
	struct find_key *keys;
	int nkeys = 0;
	JSValue out;

	(void)this_val;
	if (argc < 2 || thread == NULL) {
		return JS_NewArray(ctx);
	}
	if (JS_IsObject(argv[0])) {
		root = JS_GetOpaque(argv[0], node_class_id);
	}
	if (root == NULL) {
		root = (struct dom_node *)thread_document(thread);
	}
	if (root == NULL) {
		return JS_NewArray(ctx);
	}
	keys = build_keys(ctx, argv[1], &nkeys);
	if (keys == NULL) {
		return JS_NewArray(ctx);
	}
	out = find_in_subtree(ctx, root, keys, nkeys);
	free_keys(keys, nkeys);
	return out;
}

/*
 * Every element under root matching at least one key, in document order.
 * Matching in C keeps the selector engine from wrapping every node in the
 * document: a class lookup over a long article cost hundreds of
 * milliseconds per query when the walk was in JavaScript.
 */
static JSValue find_in_subtree(JSContext *ctx, struct dom_node *root,
			       const struct find_key *keys, int nkeys)
{
	struct dom_node *n = NULL;
	uint32_t out_n = 0;
	bool want_id = false, want_cls = false, want_tag = false;
	bool want_list = false;
	JSValue out = JS_NewArray(ctx);
	int i;

	/* what the keys read, and only that (VitaSurf): every element's
	 * name and class attribute had been fetched, and its classes read
	 * a character at a time, where the element keeps them interned;
	 * Wikipedia's fundraising banner asked getElementsByClassName of
	 * its document 78 times, 23 ms a walk on the Vita */
	for (i = 0; i < nkeys; i++) {
		if (keys[i].id != NULL) want_id = true;
		if (keys[i].tag != NULL) want_tag = true;
		if (keys[i].nclasses > 0 && keys[i].classes_lwc == NULL)
			want_cls = true;
		if (keys[i].classes_lwc != NULL) want_list = true;
	}
	/* pre-order through libdom's own links, root itself not a
	 * candidate (VitaSurf): the nodes are borrowed, as tag_walk's are,
	 * since nothing here runs script or changes the tree; each step
	 * had been four calls through the node's function table and a
	 * reference taken and given back */
	for (n = dom_node_vita_next_element(root, NULL); n != NULL;
	     n = dom_node_vita_next_element(root, n)) {
		dom_string *tag = NULL, *id = NULL, *cls = NULL;
		lwc_string **cl = NULL;
		uint32_t ncl = 0, j;

		find_visits++;
		/* The local name, as libdom's own tag lookup matched
		 * it: getElementsByTagNameNS("ns", "body") finds the
		 * element made as createElementNS("ns", "te:body"),
		 * and comparing the qualified name lost that. */
		if (want_tag) {
			dom_node_get_local_name(n, &tag);
			if (tag == NULL) {
				dom_element_get_tag_name(n, &tag);
			}
		}
		if (want_list &&
		    dom_element_get_classes((struct dom_element *) n,
					    &cl, &ncl) != DOM_NO_ERR) {
			cl = NULL;
			ncl = 0;
		}
		if (want_id) {
			dom_element_get_attribute(n, corestring_dom_id, &id);
		}
		if (want_cls) {
			dom_element_get_attribute(n, corestring_dom_class, &cls);
		}
		for (i = 0; i < nkeys; i++) {
			if (key_matches(n, &keys[i], tag, id, cls, cl,
					ncl)) {
				JS_SetPropertyUint32(ctx, out, out_n++,
						     wrap_node(ctx, n));
				break;
			}
		}
		for (j = 0; j < ncl; j++) lwc_string_unref(cl[j]);
		if (tag != NULL) dom_string_unref(tag);
		if (id != NULL) dom_string_unref(id);
		if (cls != NULL) dom_string_unref(cls);
	}
	return out;
}

/* ------------------------------------------------------------------------ */
/* Selectors answered in C (VitaSurf)                                        */

/*
 * GitHub's pages asked for about 400,000 selector matches in one load:
 * catalyst's lazy loader asks every added element for each tag it may
 * load, and selector-observer asks every added element whether it
 * matches each of hundreds of selectors. Every call went through three
 * or four JavaScript frames before any work was done, and on this CPU
 * that overhead, not the matching, filled a 20 s timer the budget
 * stopped.
 *
 * So matches, querySelector, querySelectorAll and closest are native
 * functions. They answer in C any selector made only of type, #id,
 * .class and [attribute] tests joined by descendant, >, + and ~, and
 * hand everything else -- pseudo-classes, escapes, namespaces, anything
 * this parser is unsure of -- to the prelude's engine unchanged. The
 * parser is deliberately stricter than the prelude's, and the matching
 * follows the prelude's rules (matchSimple, attrOk, matchAt) exactly, so
 * a selector gets the same answer whichever side takes it.
 */

enum sel_op {
	SOP_EXISTS, SOP_EQ, SOP_INCL, SOP_DASH, SOP_PREFIX, SOP_SUFFIX,
	SOP_SUBSTR
};

struct sel_attr {
	dom_string *name;
	enum sel_op op;
	char *val;
	size_t vlen;
};

/*
 * A structural pseudo-class (VitaSurf): :first-child, :last-child,
 * :only-child, their -of-type forms, :root and :nth-child() and its
 * relatives, which read only the tree. Each had sent its whole query to
 * the prelude's matcher: The Verge's '.duet--navigation--footer >
 * *:first-child' took 150 ms a call there in build 807's log.
 */
enum sel_pos_kind {
	SPOS_ROOT,
	SPOS_NTH,		/**< an + b counted from the start */
	SPOS_NTH_LAST,		/**< from the end */
	SPOS_NTH_TYPE,		/**< among siblings of its name */
	SPOS_NTH_LAST_TYPE,
	SPOS_ONLY,		/**< :only-child */
	SPOS_ONLY_TYPE		/**< :only-of-type */
};

struct sel_pos {
	enum sel_pos_kind kind;
	int a, b;
};

struct sel_compound {
	char *tag;		/**< type selector, NULL for none or * */
	size_t tag_len;
	uint32_t tag_hash;	/**< tag_hash_lower of tag */
	char *id;
	size_t id_len;
	char **classes;
	/* the same, interned, as the element keeps its class list, or NULL
	 * if they could not be (VitaSurf) */
	lwc_string **class_lwc;
	int nclasses;
	struct sel_attr *attrs;
	int nattrs;
	/* :not() of a compound, each of which must not match (VitaSurf) */
	struct sel_compound *nots;
	int nnots;
	/* :scope, the element the query was asked of (VitaSurf) */
	bool scope;
	/* the structural pseudo-classes, as the prelude's pseudoOk reads
	   them (VitaSurf) */
	struct sel_pos *pos;
	int npos;
	char comb;		/**< joins it to the one before: ' ' > + ~ */
};

struct sel_group {
	struct sel_compound *parts;
	int n;
};

struct sel_compiled {
	struct sel_compiled *next;
	char *text;
	struct sel_group *groups;
	int ngroups;		/**< -1: not one of ours */
	bool uses_scope;	/**< some compound is :scope */
	/* the buckets of the attribute names its answer reads, id and
	   class among them (dom_vita_attr_bucket), once worked out */
	bool deps_done, deps_many;
	unsigned char ndeps;
	unsigned char deps[8];
};

/*
 * The element :scope stands for while a query is being answered
 * (VitaSurf): the one it was asked of, or a document's root element.
 * Matching runs no script, so one query is all there is at a time.
 */
static struct dom_node *sel_scope_el;

#define SEL_CACHE_MAX 1024

static void sel_free_compound(struct sel_compound *c)
{
	int i;

	free(c->tag);
	free(c->id);
	for (i = 0; i < c->nclasses; i++) free(c->classes[i]);
	free(c->classes);
	if (c->class_lwc != NULL) {
		for (i = 0; i < c->nclasses; i++) {
			if (c->class_lwc[i] != NULL)
				lwc_string_unref(c->class_lwc[i]);
		}
		free(c->class_lwc);
	}
	for (i = 0; i < c->nattrs; i++) {
		if (c->attrs[i].name != NULL) dom_string_unref(c->attrs[i].name);
		free(c->attrs[i].val);
	}
	free(c->attrs);
	for (i = 0; i < c->nnots; i++) sel_free_compound(&c->nots[i]);
	free(c->nots);
	free(c->pos);
}

static void sel_free(struct sel_compiled *s)
{
	int g, i;

	for (g = 0; g < s->ngroups; g++) {
		for (i = 0; i < s->groups[g].n; i++) {
			sel_free_compound(&s->groups[g].parts[i]);
		}
		free(s->groups[g].parts);
	}
	free(s->groups);
	free(s->text);
	free(s);
}

/*
 * Forget the strings sel_lookup remembers (VitaSurf): before the
 * selectors they point at are freed, and before the context goes.
 */
static void sel_recent_free(jsthread *thread)
{
	unsigned i;

	for (i = 0; i < SEL_RECENT; i++) {
		struct sel_recent *r = &thread->sel_recent[i];

		if (r->key != NULL && thread->ctx != NULL) {
			JS_FreeValue(thread->ctx, r->str);
		}
		r->key = NULL;
		r->s = NULL;
	}
}

/* Let a kept answer go, with the nodes it holds. */
static void sel_kept_drop(struct sel_kept *k)
{
	uint32_t i;

	for (i = 0; i < k->n; i++) dom_node_unref(k->nodes[i]);
	free(k->nodes);
	if (k->root != NULL) dom_node_unref(k->root);
	memset(k, 0, sizeof(*k));
}

static void sel_deps_add(struct sel_compiled *s, const char *name, size_t len)
{
	unsigned char b = (unsigned char) dom_vita_attr_bucket(name, len);
	unsigned i;

	for (i = 0; i < s->ndeps; i++) {
		if (s->deps[i] == b) return;
	}
	if (s->ndeps >= sizeof(s->deps)) {
		s->deps_many = true;
		return;
	}
	s->deps[s->ndeps++] = b;
}

static void sel_deps_compound(struct sel_compiled *s,
			      const struct sel_compound *c)
{
	int i;

	if (c->id != NULL) sel_deps_add(s, "id", 2);
	if (c->nclasses > 0) sel_deps_add(s, "class", 5);
	for (i = 0; i < c->nattrs; i++) {
		if (c->attrs[i].name == NULL) {
			s->deps_many = true;
			continue;
		}
		sel_deps_add(s, dom_string_data(c->attrs[i].name),
			     dom_string_byte_length(c->attrs[i].name));
	}
	for (i = 0; i < c->nnots; i++) sel_deps_compound(s, &c->nots[i]);
}

/*
 * Whether k's answer still holds (VitaSurf). What sel_native answers
 * reads the tree, the elements' names and the attributes the selector
 * names, nothing else: so it holds while nodes have not gone in, out or
 * moved and no attribute of those names has changed since it was found.
 */
static bool sel_kept_holds(const struct sel_kept *k, struct sel_compiled *s)
{
	unsigned i;

	if (k->tree_gen != vita_tree_gen) return false;
	if (k->gen == vita_dom_gen) return true;
	if (!s->deps_done) {
		int g, j;

		for (g = 0; g < s->ngroups; g++) {
			for (j = 0; j < s->groups[g].n; j++) {
				sel_deps_compound(s, &s->groups[g].parts[j]);
			}
		}
		s->deps_done = true;
	}
	if (s->deps_many) return false;
	for (i = 0; i < s->ndeps; i++) {
		if ((int32_t) (dom_vita_attr_changed_at(s->deps[i]) -
			       k->gen) > 0) {
			return false;
		}
	}
	return true;
}

static void sel_cache_free(jsthread *thread)
{
	unsigned b;

	sel_recent_free(thread);
	/* a selector freed here could be another's address next */
	memset(thread->sel_miss, 0, sizeof(thread->sel_miss));
	for (b = 0; b < sizeof(thread->sel_kept) /
		     sizeof(thread->sel_kept[0]); b++) {
		sel_kept_drop(&thread->sel_kept[b]);
	}

	for (b = 0; b < 128; b++) {
		while (thread->sel_cache[b] != NULL) {
			struct sel_compiled *next = thread->sel_cache[b]->next;

			sel_free(thread->sel_cache[b]);
			thread->sel_cache[b] = next;
		}
	}
	thread->sel_cache_n = 0;
}

static bool sel_ident_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	       (c >= '0' && c <= '9') || c == '_' || c == '-';
}

static bool sel_ws(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static char *sel_dup(const char *s, size_t n)
{
	char *d = malloc(n + 1);

	if (d != NULL) {
		memcpy(d, s, n);
		d[n] = '\0';
	}
	return d;
}

/* An identifier run at *p; its length, 0 for none. */
static size_t sel_ident(const char *p, const char *end)
{
	const char *q = p;

	while (q < end && sel_ident_char(*q)) q++;
	return (size_t)(q - p);
}

/*
 * an + b as the prelude's nthOk reads it: odd, even, an integer, or
 * [+-]?\d*n([+-]\d+)?, spaces anywhere. false for anything else, such
 * as "of S", which is left to the prelude.
 */
static bool sel_parse_nth(const char *p, const char *end, int *pa, int *pb)
{
	char buf[40];
	size_t n = 0;
	const char *q;
	long a = 0, b = 0;
	bool digits = false;

	for (q = p; q < end; q++) {
		if (sel_ws(*q)) continue;
		if (n + 1 >= sizeof(buf)) return false;
		buf[n++] = (*q >= 'A' && *q <= 'Z') ? (char)(*q + 32) : *q;
	}
	buf[n] = '\0';
	if (strcmp(buf, "odd") == 0) {
		*pa = 2; *pb = 1;
		return true;
	}
	if (strcmp(buf, "even") == 0) {
		*pa = 2; *pb = 0;
		return true;
	}
	q = buf;
	if (strchr(buf, 'n') == NULL) {
		/* an integer, sign and all */
		if (*q == '+' || *q == '-') q++;
		if (*q == '\0') return false;
		for (; *q; q++) {
			if (*q < '0' || *q > '9') return false;
			b = b * 10 + (*q - '0');
			if (b > 1000000000L) return false;
		}
		*pa = 0;
		*pb = buf[0] == '-' ? -(int)b : (int)b;
		return true;
	}
	{
		int sign = 1;

		if (*q == '+' || *q == '-') {
			sign = *q == '-' ? -1 : 1;
			q++;
		}
		while (*q >= '0' && *q <= '9') {
			a = a * 10 + (*q - '0');
			if (a > 1000000000L) return false;
			digits = true;
			q++;
		}
		if (*q != 'n') return false;
		q++;
		*pa = sign * (digits ? (int)a : 1);
	}
	if (*q == '\0') {
		*pb = 0;
		return true;
	}
	if (*q != '+' && *q != '-') return false;
	{
		int sign = *q == '-' ? -1 : 1;

		q++;
		if (*q == '\0') return false;
		for (; *q; q++) {
			if (*q < '0' || *q > '9') return false;
			b = b * 10 + (*q - '0');
			if (b > 1000000000L) return false;
		}
		*pb = sign * (int)b;
	}
	return true;
}

/* One structural pseudo-class at *pp (VitaSurf); false if not one. */
static bool sel_parse_pos(const char **pp, const char *end,
			  struct sel_compound *c)
{
	static const struct {
		const char *name;
		enum sel_pos_kind kind;
		int a, b;	/**< for the fixed ones */
		bool arg;
	} names[] = {
		{ "first-child", SPOS_NTH, 0, 1, false },
		{ "last-child", SPOS_NTH_LAST, 0, 1, false },
		{ "only-child", SPOS_ONLY, 0, 0, false },
		{ "first-of-type", SPOS_NTH_TYPE, 0, 1, false },
		{ "last-of-type", SPOS_NTH_LAST_TYPE, 0, 1, false },
		{ "only-of-type", SPOS_ONLY_TYPE, 0, 0, false },
		{ "root", SPOS_ROOT, 0, 0, false },
		{ "nth-child", SPOS_NTH, 0, 0, true },
		{ "nth-last-child", SPOS_NTH_LAST, 0, 0, true },
		{ "nth-of-type", SPOS_NTH_TYPE, 0, 0, true },
		{ "nth-last-of-type", SPOS_NTH_LAST_TYPE, 0, 0, true },
	};
	const char *p = *pp + 1, *close = NULL;
	size_t n = sel_ident(p, end), k;
	struct sel_pos pos, *grown;

	if (n == 0) return false;
	for (k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
		if (strlen(names[k].name) == n &&
		    memcmp(names[k].name, p, n) == 0)
			break;
	}
	if (k == sizeof(names) / sizeof(names[0])) return false;
	pos.kind = names[k].kind;
	pos.a = names[k].a;
	pos.b = names[k].b;
	p += n;
	if (names[k].arg) {
		if (p >= end || *p != '(') return false;
		close = p + 1;
		while (close < end && *close != ')') {
			if (*close == '(') return false;
			close++;
		}
		if (close >= end ||
		    !sel_parse_nth(p + 1, close, &pos.a, &pos.b))
			return false;
		p = close + 1;
	} else if (p < end && *p == '(') {
		return false;
	}
	grown = realloc(c->pos, (size_t)(c->npos + 1) * sizeof(*grown));
	if (grown == NULL) return false;
	c->pos = grown;
	c->pos[c->npos++] = pos;
	*pp = p;
	return true;
}

/*
 * One compound, in the only order the prelude's SIMPLE_RE accepts:
 * type? #id? .class* [attr]*. false for anything else.
 */
static bool sel_parse_compound(const char **pp, const char *end,
			       struct sel_compound *c)
{
	const char *p = *pp;
	size_t n;

	if (p < end && *p == '*') {
		p++;
	} else if (p < end && ((*p >= 'a' && *p <= 'z') ||
			       (*p >= 'A' && *p <= 'Z'))) {
		n = sel_ident(p, end);
		c->tag = sel_dup(p, n);
		if (c->tag == NULL) return false;
		c->tag_len = n;
		c->tag_hash = tag_hash_lower(p, n);
		p += n;
	}
	if (p < end && *p == '#') {
		n = sel_ident(p + 1, end);
		if (n == 0) return false;
		c->id = sel_dup(p + 1, n);
		if (c->id == NULL) return false;
		c->id_len = n;
		p += 1 + n;
	}
	while (p < end && *p == '.') {
		char **grown;

		n = sel_ident(p + 1, end);
		if (n == 0) return false;
		grown = realloc(c->classes, (size_t)(c->nclasses + 1) *
				sizeof(*grown));
		if (grown == NULL) return false;
		c->classes = grown;
		c->classes[c->nclasses] = sel_dup(p + 1, n);
		if (c->classes[c->nclasses] == NULL) return false;
		{
			lwc_string **kept = realloc(c->class_lwc,
					(size_t)(c->nclasses + 1) *
					sizeof(*kept));

			if (kept == NULL) {
				free(c->classes[c->nclasses]);
				return false;
			}
			c->class_lwc = kept;
			if (lwc_intern_string(c->classes[c->nclasses], n,
					&kept[c->nclasses]) != lwc_error_ok) {
				kept[c->nclasses] = NULL;
			}
		}
		c->nclasses++;
		p += 1 + n;
	}
	while (p < end && *p == '[') {
		struct sel_attr a, *grown;
		const char *name;
		size_t nlen;
		char *nm;

		memset(&a, 0, sizeof(a));
		p++;
		while (p < end && sel_ws(*p)) p++;
		name = p;
		nlen = sel_ident(p, end);
		if (nlen == 0) return false;
		p += nlen;
		while (p < end && sel_ws(*p)) p++;
		if (p >= end) return false;
		if (*p == ']') {
			a.op = SOP_EXISTS;
		} else {
			if (*p == '=') {
				a.op = SOP_EQ;
				p++;
			} else if (p + 1 < end && p[1] == '=') {
				switch (*p) {
				case '~': a.op = SOP_INCL; break;
				case '|': a.op = SOP_DASH; break;
				case '^': a.op = SOP_PREFIX; break;
				case '$': a.op = SOP_SUFFIX; break;
				case '*': a.op = SOP_SUBSTR; break;
				default: return false;
				}
				p += 2;
			} else {
				return false;
			}
			while (p < end && sel_ws(*p)) p++;
			if (p < end && (*p == '"' || *p == '\'')) {
				char q = *p++;
				const char *v = p;

				while (p < end && *p != q) {
					if (*p == '\\' || *p == '"' ||
					    *p == '\'' || *p == ']' ||
					    *p == '\n')
						return false;
					p++;
				}
				if (p >= end || p == v) return false;
				a.val = sel_dup(v, (size_t)(p - v));
				a.vlen = (size_t)(p - v);
				p++;
			} else {
				n = sel_ident(p, end);
				if (n == 0) return false;
				a.val = sel_dup(p, n);
				a.vlen = n;
				p += n;
			}
			if (a.val == NULL) return false;
			/* the prelude's ~= reads spaces in the value its
			 * own way; leave those to it */
			if (a.op == SOP_INCL) {
				size_t k;

				for (k = 0; k < a.vlen; k++) {
					if (sel_ws(a.val[k])) {
						free(a.val);
						return false;
					}
				}
			}
			while (p < end && sel_ws(*p)) p++;
			if (p >= end || *p != ']') {
				free(a.val);
				return false;
			}
		}
		p++;	/* ] */
		nm = sel_dup(name, nlen);
		if (nm == NULL) {
			free(a.val);
			return false;
		}
		a.name = to_dom_string(nm);
		free(nm);
		if (a.name == NULL) {
			free(a.val);
			return false;
		}
		grown = realloc(c->attrs, (size_t)(c->nattrs + 1) *
				sizeof(*grown));
		if (grown == NULL) {
			dom_string_unref(a.name);
			free(a.val);
			return false;
		}
		c->attrs = grown;
		c->attrs[c->nattrs++] = a;
	}
	while (p < end && *p == ':') {
		/*
		 * :scope (VitaSurf). jQuery from 3.6 asks an element's own
		 * find() with ":scope " before the selector, and every such
		 * query went to the prelude's matcher: one of Wikipedia's
		 * took 3.6 s there.
		 */
		if (end - p >= 6 && strncmp(p, ":scope", 6) == 0 &&
		    (end - p == 6 || !(sel_ident_char(p[6]) || p[6] == '('))) {
			c->scope = true;
			p += 6;
			continue;
		}
		/*
		 * :not() of one compound (VitaSurf). GitHub asks
		 * '[data-deferred-details-content-url]:not([data-details-no-
		 * preload-on-hover])' of every element its selector observer
		 * sees, over 3,000 times a load, and each went through the
		 * prelude. A list, a combinator or anything else inside is
		 * left to it.
		 */
		if (end - p > 5 && strncmp(p, ":not(", 5) == 0) {
			const char *in = p + 5, *close = in, *q;
			struct sel_compound inner, *grown;

			while (close < end && *close != ')') {
				if (*close == '(' || *close == ',') return false;
				close++;
			}
			if (close >= end) return false;
			while (in < close && sel_ws(*in)) in++;
			q = close;
			while (q > in && sel_ws(q[-1])) q--;
			memset(&inner, 0, sizeof(inner));
			if (in == q || !sel_parse_compound(&in, q, &inner) ||
			    in != q) {
				sel_free_compound(&inner);
				return false;
			}
			grown = realloc(c->nots, (size_t)(c->nnots + 1) *
					sizeof(*grown));
			if (grown == NULL) {
				sel_free_compound(&inner);
				return false;
			}
			c->nots = grown;
			c->nots[c->nnots++] = inner;
			p = close + 1;
			continue;
		}
		if (!sel_parse_pos(&p, end, c)) return false;
	}
	/* a compound ends at white space, a combinator, a comma or the end */
	if (p < end && !sel_ws(*p) && *p != '>' && *p != '+' && *p != '~' &&
	    *p != ',') {
		return false;
	}
	if (p == *pp) {
		return false;	/* nothing at all */
	}
	*pp = p;
	return true;
}

/* A selector list, or NULL when any part of it is not ours. */
static struct sel_compiled *sel_parse(const char *text, size_t len)
{
	struct sel_compiled *s = calloc(1, sizeof(*s));
	const char *p = text, *end = text + len;

	if (s == NULL) return NULL;
	for (;;) {
		struct sel_group *gg;
		struct sel_group *g;
		char comb = 0;
		bool need = true;	/* a compound must come next */

		gg = realloc(s->groups, (size_t)(s->ngroups + 1) * sizeof(*gg));
		if (gg == NULL) goto fail;
		s->groups = gg;
		g = &s->groups[s->ngroups++];
		memset(g, 0, sizeof(*g));
		while (p < end && sel_ws(*p)) p++;
		for (;;) {
			struct sel_compound *pa;
			bool ws = false;

			if (need) {
				pa = realloc(g->parts, (size_t)(g->n + 1) *
					     sizeof(*pa));
				if (pa == NULL) goto fail;
				g->parts = pa;
				memset(&g->parts[g->n], 0, sizeof(*pa));
				g->n++;
				if (!sel_parse_compound(&p, end,
							&g->parts[g->n - 1]))
					goto fail;
				g->parts[g->n - 1].comb = g->n == 1 ? 0 :
					(comb != 0 ? comb : ' ');
				need = false;
				comb = 0;
			}
			while (p < end && sel_ws(*p)) {
				p++;
				ws = true;
			}
			if (p >= end || *p == ',') {
				break;
			}
			if (*p == '>' || *p == '+' || *p == '~') {
				comb = *p++;
				while (p < end && sel_ws(*p)) p++;
				if (p >= end || *p == ',' || *p == '>' ||
				    *p == '+' || *p == '~')
					goto fail;	/* dangling */
				need = true;
				continue;
			}
			if (!ws) goto fail;
			need = true;	/* descendant */
		}
		if (p >= end) break;
		p++;	/* , */
		while (p < end && sel_ws(*p)) p++;
		if (p >= end) goto fail;	/* trailing comma */
	}
	{
		int g, i, k;

		for (g = 0; g < s->ngroups; g++) {
			for (i = 0; i < s->groups[g].n; i++) {
				const struct sel_compound *c =
					&s->groups[g].parts[i];

				if (c->scope) s->uses_scope = true;
				for (k = 0; k < c->nnots; k++) {
					if (c->nots[k].scope)
						s->uses_scope = true;
				}
			}
		}
	}
	return s;
fail:
	sel_free(s);
	return NULL;
}

static unsigned sel_bucket(const char *text, size_t len)
{
	unsigned h = 5381;
	size_t i;

	for (i = 0; i < len; i++) h = h * 33u + (unsigned char)text[i];
	return h % 128u;
}

/* The compiled form of a selector, parsed once per page. */
static struct sel_compiled *sel_get(jsthread *thread, const char *text,
				    size_t len)
{
	unsigned b = sel_bucket(text, len);
	struct sel_compiled *s;

	for (s = thread->sel_cache[b]; s != NULL; s = s->next) {
		if (strlen(s->text) == len && memcmp(s->text, text, len) == 0)
			return s;
	}
	if (thread->sel_cache_n >= SEL_CACHE_MAX) {
		sel_cache_free(thread);
	}
	s = len > 0 && memchr(text, '\0', len) == NULL ?
		sel_parse(text, len) : NULL;
	if (s == NULL) {
		s = calloc(1, sizeof(*s));
		if (s == NULL) return NULL;
		s->ngroups = -1;
	}
	s->text = sel_dup(text, len);
	if (s->text == NULL) {
		sel_free(s);
		return NULL;
	}
	s->next = thread->sel_cache[b];
	thread->sel_cache[b] = s;
	thread->sel_cache_n++;
	return s;
}

static bool sel_is_element(struct dom_node *n)
{
	dom_node_type type = 0;

	return n != NULL && dom_node_get_node_type(n, &type) == DOM_NO_ERR &&
		type == DOM_ELEMENT_NODE;
}

static struct dom_node *sel_prev_element(struct dom_node *n);

static struct dom_node *sel_next_element(struct dom_node *n)
{
	struct dom_node *p = NULL;

	if (dom_node_get_next_sibling(n, &p) != DOM_NO_ERR) return NULL;
	while (p != NULL && !sel_is_element(p)) {
		struct dom_node *q = NULL;

		dom_node_get_next_sibling(p, &q);
		dom_node_unref(p);
		p = q;
	}
	return p;
}

/* Whether two elements have one name, as the prelude's sameType has it:
   their tagName */
static bool sel_same_type(struct dom_node *a, struct dom_node *b)
{
	dom_string *x = NULL, *y = NULL;
	bool same;

	dom_node_get_node_name(a, &x);
	dom_node_get_node_name(b, &y);
	same = x != NULL && y != NULL && dom_string_isequal(x, y);
	if (x != NULL) dom_string_unref(x);
	if (y != NULL) dom_string_unref(y);
	return same;
}

/*
 * n's place among its element siblings, from the start or the end, of
 * its own name or of any (VitaSurf). A query walks the document in
 * order, so the place last found, while the tree keeps its shape, is
 * usually the sibling before: counting stops there.
 */
static int sel_place(struct dom_node *n, bool from_end, bool of_type)
{
	static struct {
		struct dom_node *node;
		uint32_t gen;
		int place;
	} last[4];
	int slot = (from_end ? 1 : 0) + (of_type ? 2 : 0);
	int count = 1;
	struct dom_node *m, *next;

	for (m = from_end ? sel_next_element(n) : sel_prev_element(n);
	     m != NULL; m = next) {
		bool same = !of_type || sel_same_type(m, n);

		if (m == last[slot].node && last[slot].gen == vita_tree_gen &&
		    same) {
			count += last[slot].place;
			dom_node_unref(m);
			break;
		}
		if (same) count++;
		next = from_end ? sel_next_element(m) : sel_prev_element(m);
		dom_node_unref(m);
	}
	last[slot].node = n;
	last[slot].gen = vita_tree_gen;
	last[slot].place = count;
	return count;
}

/* the prelude's nthOk */
static bool sel_nth_ok(int a, int b, int i)
{
	if (a == 0) return i == b;
	if ((i - b) % a != 0) return false;
	return (i - b) / a >= 0;
}

static bool sel_match_pos(struct dom_node *n, const struct sel_pos *p)
{
	struct dom_node *m;

	switch (p->kind) {
	case SPOS_ROOT: {
		struct dom_document *doc = NULL;
		struct dom_element *root = NULL;
		bool hit;

		if (dom_node_get_owner_document(n, &doc) != DOM_NO_ERR ||
		    doc == NULL)
			return false;
		dom_document_get_document_element(doc, &root);
		hit = (struct dom_node *) root == n;
		if (root != NULL) dom_node_unref(root);
		dom_node_unref(doc);
		return hit;
	}
	case SPOS_ONLY:
		m = sel_prev_element(n);
		if (m != NULL) {
			dom_node_unref(m);
			return false;
		}
		m = sel_next_element(n);
		if (m != NULL) {
			dom_node_unref(m);
			return false;
		}
		return true;
	case SPOS_ONLY_TYPE:
		return sel_place(n, false, true) == 1 &&
			sel_place(n, true, true) == 1;
	case SPOS_NTH:
		if (p->a == 0 && p->b == 1) {
			/* :first-child: no element before it */
			m = sel_prev_element(n);
			if (m != NULL) dom_node_unref(m);
			return m == NULL;
		}
		return sel_nth_ok(p->a, p->b, sel_place(n, false, false));
	case SPOS_NTH_LAST:
		if (p->a == 0 && p->b == 1) {
			m = sel_next_element(n);
			if (m != NULL) dom_node_unref(m);
			return m == NULL;
		}
		return sel_nth_ok(p->a, p->b, sel_place(n, true, false));
	case SPOS_NTH_TYPE:
		return sel_nth_ok(p->a, p->b, sel_place(n, false, true));
	case SPOS_NTH_LAST_TYPE:
		return sel_nth_ok(p->a, p->b, sel_place(n, true, true));
	}
	return false;
}

/* The prelude's matchSimple, for the parts this side handles. */
/* Whether every class of a compound has its interned name. */
static bool sel_classes_interned(const struct sel_compound *c)
{
	int i;

	if (c->class_lwc == NULL) return false;
	for (i = 0; i < c->nclasses; i++) {
		if (c->class_lwc[i] == NULL) return false;
	}
	return true;
}

static bool sel_match_compound(struct dom_node *n, const struct sel_compound *c)
{
	int i;

	if (c->scope && n != sel_scope_el) return false;

	if (c->tag != NULL) {
		dom_string *local = NULL;
		bool hit;

		dom_node_get_local_name(n, &local);
		hit = tag_is(n, local, c->tag, c->tag_len);
		if (local != NULL) dom_string_unref(local);
		if (!hit) return false;
	}
	if (c->id != NULL) {
		dom_string *v = NULL;
		bool hit;

		dom_element_get_attribute(n, corestring_dom_id, &v);
		hit = dom_string_is(v, c->id, c->id_len);
		if (v != NULL) dom_string_unref(v);
		if (!hit) return false;
	}
	if (c->nclasses > 0 && sel_classes_interned(c)) {
		/*
		 * Against the element's own class list, by the interned
		 * names' addresses (VitaSurf): reading the attribute made a
		 * lower-case copy of its name and searched the value a
		 * character at a time for every element of a walk, and
		 * cnn.com's class queries of the whole document were most
		 * of 10 s.
		 */
		lwc_string **cl = NULL;
		uint32_t ncl = 0, j;
		bool hit = true;

		if (dom_element_get_classes((struct dom_element *) n, &cl,
					    &ncl) != DOM_NO_ERR) {
			return false;
		}
		for (i = 0; i < c->nclasses && hit; i++) {
			hit = false;
			for (j = 0; j < ncl; j++) {
				if (cl[j] == c->class_lwc[i]) {
					hit = true;
					break;
				}
			}
		}
		for (j = 0; j < ncl; j++) lwc_string_unref(cl[j]);
		if (!hit) return false;
	} else if (c->nclasses > 0) {
		dom_string *v = NULL;
		bool hit = true;

		dom_element_get_attribute(n, corestring_dom_class, &v);
		if (v == NULL) return false;
		for (i = 0; i < c->nclasses && hit; i++) {
			hit = class_present(dom_string_data(v),
					    dom_string_byte_length(v),
					    c->classes[i]);
		}
		dom_string_unref(v);
		if (!hit) return false;
	}
	for (i = 0; i < c->nattrs; i++) {
		const struct sel_attr *a = &c->attrs[i];
		dom_string *v = NULL;
		const char *d;
		size_t dl;
		bool hit = false;

		dom_element_get_attribute(n, a->name, &v);
		if (v == NULL) return false;
		d = dom_string_data(v);
		dl = dom_string_byte_length(v);
		switch (a->op) {
		case SOP_EXISTS:
			hit = true;
			break;
		case SOP_EQ:
			hit = dl == a->vlen && memcmp(d, a->val, dl) == 0;
			break;
		case SOP_PREFIX:
			hit = dl >= a->vlen && memcmp(d, a->val, a->vlen) == 0;
			break;
		case SOP_SUFFIX:
			hit = dl >= a->vlen &&
				memcmp(d + dl - a->vlen, a->val, a->vlen) == 0;
			break;
		case SOP_SUBSTR: {
			size_t k;

			for (k = 0; k + a->vlen <= dl && !hit; k++) {
				hit = memcmp(d + k, a->val, a->vlen) == 0;
			}
			break;
		}
		case SOP_DASH:
			hit = (dl == a->vlen && memcmp(d, a->val, dl) == 0) ||
				(dl > a->vlen && memcmp(d, a->val, a->vlen) == 0
				 && d[a->vlen] == '-');
			break;
		case SOP_INCL: {
			/* (' '+v+' ').indexOf(' '+val+' '): a run of the
			 * value between spaces or the ends */
			size_t k;

			for (k = 0; k + a->vlen <= dl && !hit; k++) {
				if ((k == 0 || d[k - 1] == ' ') &&
				    (k + a->vlen == dl || d[k + a->vlen] == ' ') &&
				    memcmp(d + k, a->val, a->vlen) == 0)
					hit = true;
			}
			break;
		}
		}
		dom_string_unref(v);
		if (!hit) return false;
	}
	for (i = 0; i < c->npos; i++) {
		if (!sel_match_pos(n, &c->pos[i])) return false;
	}
	for (i = 0; i < c->nnots; i++) {
		if (sel_match_compound(n, &c->nots[i])) return false;
	}
	return true;
}

static struct dom_node *sel_parent_element(struct dom_node *n)
{
	struct dom_node *up = NULL;

	if (dom_node_get_parent_node(n, &up) != DOM_NO_ERR) return NULL;
	if (up != NULL && !sel_is_element(up)) {
		dom_node_unref(up);
		return NULL;
	}
	return up;
}

static struct dom_node *sel_prev_element(struct dom_node *n)
{
	struct dom_node *p = NULL;

	if (dom_node_get_previous_sibling(n, &p) != DOM_NO_ERR) return NULL;
	while (p != NULL && !sel_is_element(p)) {
		struct dom_node *q = NULL;

		dom_node_get_previous_sibling(p, &q);
		dom_node_unref(p);
		p = q;
	}
	return p;
}

/* The prelude's matchAt: parts[0..i], parts[i] applying to n. */
static bool sel_match_at(struct dom_node *n, const struct sel_group *g, int i)
{
	struct dom_node *m, *next;
	bool hit = false;

	if (!sel_match_compound(n, &g->parts[i])) return false;
	if (i == 0) return true;
	switch (g->parts[i].comb) {
	case '>':
		m = sel_parent_element(n);
		if (m == NULL) return false;
		hit = sel_match_at(m, g, i - 1);
		dom_node_unref(m);
		return hit;
	case '+':
		m = sel_prev_element(n);
		if (m == NULL) return false;
		hit = sel_match_at(m, g, i - 1);
		dom_node_unref(m);
		return hit;
	case '~':
		for (m = sel_prev_element(n); m != NULL && !hit; m = next) {
			hit = sel_match_at(m, g, i - 1);
			next = hit ? NULL : sel_prev_element(m);
			dom_node_unref(m);
		}
		return hit;
	default:
		for (m = sel_parent_element(n); m != NULL && !hit; m = next) {
			hit = sel_match_at(m, g, i - 1);
			next = hit ? NULL : sel_parent_element(m);
			dom_node_unref(m);
		}
		return hit;
	}
}

static bool sel_matches(struct dom_node *n, const struct sel_compiled *s)
{
	int g;

	if (!sel_is_element(n)) return false;
	for (g = 0; g < s->ngroups; g++) {
		if (sel_match_at(n, &s->groups[g], s->groups[g].n - 1))
			return true;
	}
	return false;
}

/*
 * The compiled selector for a script's string (VitaSurf), found by the
 * string's own address when it was asked for lately; see jsthread's
 * sel_recent. NULL with *failed set if the string could not be read.
 */
static struct sel_compiled *sel_lookup(JSContext *ctx, jsthread *thread,
				       JSValueConst str, bool *failed)
{
	const void *key = JS_VALUE_GET_PTR(str);
	struct sel_recent *r =
		&thread->sel_recent[((uintptr_t) key >> 4) & (SEL_RECENT - 1)];
	struct sel_compiled *s;
	const char *text;
	size_t len;

	*failed = false;
	if (key != NULL && r->key == key) {
		vitasurf_js_sel_recent_hits++;
		return r->s;
	}
	text = JS_ToCStringLen(ctx, &len, str);
	if (text == NULL) {
		*failed = true;
		return NULL;
	}
	s = sel_get(thread, text, len);
	JS_FreeCString(ctx, text);
	if (s != NULL && key != NULL) {
		if (r->key != NULL) JS_FreeValue(ctx, r->str);
		r->key = key;
		r->str = JS_DupValue(ctx, str);
		r->s = s;
	}
	return s;
}

/* The one compound of a selector that is a bare tag and nothing else,
 * or NULL. */
static const struct sel_compound *sel_bare_tag(const struct sel_compiled *s)
{
	const struct sel_compound *c;

	if (s->ngroups != 1 || s->groups[0].n != 1) return NULL;
	c = &s->groups[0].parts[0];
	if (c->tag == NULL || c->id != NULL || c->nclasses != 0 ||
	    c->nattrs != 0 || c->nnots != 0 || c->npos != 0 || c->scope) {
		return NULL;
	}
	return c;
}

/*
 * __vitaSelectorNative(kind, fallback): the native matches (0),
 * querySelector (1), querySelectorAll (2) or closest (3), answering in C
 * what it can and calling fallback with the same this and arguments for
 * the rest.
 */
static JSValue sel_native(JSContext *ctx, JSValueConst this_val, int argc,
			  JSValueConst *argv, int magic, JSValue *data)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *root, *n = NULL;
	struct sel_compiled *s = NULL;
	const struct sel_compound *bare;
	struct sel_miss *miss;
	struct sel_kept *kept;
	struct dom_node **keep = NULL;
	uint32_t keep_n = 0, keep_cap = 0, gen0, tree_gen0;
	bool keep_ok = true;
	bool failed = false;
	JSValue out = JS_NULL;
	uint32_t out_n = 0, visits0;

	if (thread == NULL || argc < 1 || !JS_IsString(argv[0]) ||
	    (root = JS_GetOpaque(this_val, node_class_id)) == NULL) {
		return JS_Call(ctx, data[0], this_val, argc, argv);
	}
	s = sel_lookup(ctx, thread, argv[0], &failed);
	if (failed) return JS_EXCEPTION;
	/* what :scope stands for: the element asked, or a document's root
	   element; a fragment's or shadow root's virtual scope is the
	   prelude's to answer */
	sel_scope_el = NULL;
	if (s != NULL && s->ngroups >= 0 && s->uses_scope) {
		dom_node_type type = 0;

		dom_node_get_node_type(root, &type);
		if (type == DOM_ELEMENT_NODE) {
			sel_scope_el = root;
		} else if (type == DOM_DOCUMENT_NODE) {
			struct dom_element *de = NULL;

			if (dom_document_get_document_element(
				    (struct dom_document *) root, &de) ==
			    DOM_NO_ERR && de != NULL) {
				/* the document holds it while the query
				   runs, which changes nothing */
				sel_scope_el = (struct dom_node *) de;
				dom_node_unref(de);
			}
		}
		if (sel_scope_el == NULL) {
			s = NULL;
		}
	}
	if (s == NULL || s->ngroups < 0) {
		uint64_t t0 = bind_now_us();
		JSValue r = JS_Call(ctx, data[0], this_val, argc, argv);
		size_t len = 0;
		const char *text = JS_ToCStringLen(ctx, &len, argv[0]);

		if (text != NULL) {
			script_sel_note(text, len,
					(uint32_t) (bind_now_us() - t0));
			JS_FreeCString(ctx, text);
		}
		return r;
	}
	vitasurf_js_sel_tag_fast++;
	switch (magic) {
	case 0:
		vitasurf_js_sel_matches++;
		return JS_NewBool(ctx, sel_matches(root, s));
	case 3:
		vitasurf_js_sel_closest++;
		vitasurf_js_sel_closest_native++;
		n = sel_is_element(root) ? dom_node_ref(root) : NULL;
		while (n != NULL) {
			struct dom_node *up;

			vitasurf_js_sel_closest_steps++;
			if (sel_matches(n, s)) {
				out = wrap_node(ctx, n);
				dom_node_unref(n);
				return out;
			}
			up = sel_parent_element(n);
			dom_node_unref(n);
			n = up;
		}
		return JS_NULL;
	default:
		break;
	}
	if (magic == 2) {
		vitasurf_js_sel_all++;
		out = JS_NewArray(ctx);
	} else {
		vitasurf_js_sel_one++;
	}
	bare = sel_bare_tag(s);
	if (bare != NULL && tags_absent(thread, root, bare->tag_hash)) {
		return out;
	}
	/*
	 * A query of this root that found nothing, asked again with the
	 * document as it was (VitaSurf). What is answered here reads only
	 * the tree, names and attributes, never :hover or a form's state,
	 * so nothing else can change the answer. cnn.com asked the whole
	 * document for one class nothing had 132 times, 667,260 elements
	 * walked, among 4.7 s of queries.
	 */
	miss = &thread->sel_miss[(((uintptr_t) root >> 4) ^
				   ((uintptr_t) s >> 4)) &
				  (sizeof(thread->sel_miss) /
				   sizeof(thread->sel_miss[0]) - 1)];
	if (miss->root == root && miss->s == s &&
	    miss->gen == vita_dom_gen) {
		vitasurf_js_sel_tag_absent++;
		return out;
	}
	/*
	 * The last answer to this query of this root, while the tree has
	 * its shape and no attribute the selector reads has changed since
	 * (VitaSurf). cnn.com set 9333 attributes while it loaded and asked
	 * the document 230 times for [data-uri*="/container/"], 502,704
	 * elements walked: every write of any name had let the answer go.
	 */
	kept = &thread->sel_kept[(((uintptr_t) root >> 4) ^
				  ((uintptr_t) s >> 4) ^ (unsigned) magic) &
				 (sizeof(thread->sel_kept) /
				  sizeof(thread->sel_kept[0]) - 1)];
	if (kept->root == root && kept->s == s && kept->magic == magic &&
	    sel_kept_holds(kept, s)) {
		uint32_t i;

		sel_kept_hits++;
		if (magic == 1) {
			return kept->n > 0 ? wrap_node(ctx, kept->nodes[0]) :
				JS_NULL;
		}
		for (i = 0; i < kept->n; i++) {
			JS_SetPropertyUint32(ctx, out, i,
					     wrap_node(ctx, kept->nodes[i]));
		}
		return out;
	}
	gen0 = vita_dom_gen;
	tree_gen0 = vita_tree_gen;
	visits0 = vitasurf_js_sel_tag_visits;
	/*
	 * Tree order, root itself not a candidate, on borrowed nodes:
	 * neither matching nor wrapping runs script or changes the tree.
	 * A bare tag is compared by its interned name inside libdom.
	 */
	{
		lwc_string *tag = NULL;
		uint32_t seen = 0;

		if (bare != NULL &&
		    lwc_intern_string(bare->tag, bare->tag_len, &tag) !=
		    lwc_error_ok) {
			tag = NULL;
		}
		n = NULL;
		for (;;) {
			if (tag != NULL) {
				n = dom_node_vita_find_tag(root, n, tag, &seen);
			} else {
				n = dom_node_vita_next_element(root, n);
				if (n != NULL) {
					seen++;
				}
			}
			if (n == NULL) {
				break;
			}
			if (tag == NULL && !sel_matches(n, s)) {
				continue;
			}
			if (keep_ok) {
				if (keep_n == keep_cap) {
					uint32_t cap = keep_cap ? keep_cap * 2 : 16;
					struct dom_node **k2 = cap <= 4096 ?
						realloc(keep, cap * sizeof(*k2)) :
						NULL;

					if (k2 == NULL) {
						keep_ok = false;
					} else {
						keep = k2;
						keep_cap = cap;
					}
				}
				if (keep_ok) keep[keep_n++] = n;
			}
			if (magic == 1) {
				out = wrap_node(ctx, n);
				break;
			}
			JS_SetPropertyUint32(ctx, out, out_n++,
					     wrap_node(ctx, n));
		}
		if (tag != NULL) {
			lwc_string_unref(tag);
		}
		vitasurf_js_sel_tag_visits += seen;
		if (bare != NULL && out_n == 0 &&
		    JS_IsNull(out) == (magic != 2)) {
			tags_missed(thread, root);
		}
		if (out_n == 0 && JS_IsNull(out) == (magic != 2)) {
			miss->root = root;
			miss->s = s;
			miss->gen = vita_dom_gen;
		}
		if (keep_ok) {
			uint32_t i;

			sel_kept_drop(kept);
			kept->root = dom_node_ref(root);
			kept->s = s;
			kept->magic = magic;
			kept->gen = gen0;
			kept->tree_gen = tree_gen0;
			for (i = 0; i < keep_n; i++) dom_node_ref(keep[i]);
			kept->nodes = keep;
			kept->n = keep_n;
			sel_kept_nodes += keep_n;
			keep = NULL;
		}
		free(keep);
	}
	if (s->text != NULL) {
		walk_cost_note(magic == 2 ? "querySelectorAll" :
			       "querySelector", s->text, strlen(s->text),
			       vitasurf_js_sel_tag_visits - visits0,
			       walk_from_top(thread, root));
	}
	return out;
}

/*
 * __vitaUtf8Decode(u8, dropBom): the text of a Uint8Array that is strictly
 * valid UTF-8, with a leading byte order mark dropped unless dropBom is
 * false, or undefined for
 * anything else, which the prelude's own decoder then handles with its
 * replacement-character rules (VitaSurf). The prelude decoded every
 * fetched body a byte at a time in script: 5 % of GitHub's profile.
 */
static JSValue win_vita_utf8_decode(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	size_t n = 0, i = 0, start;
	uint8_t *p;

	(void)this_val;
	if (argc < 1) return JS_UNDEFINED;
	p = JS_GetUint8Array(ctx, &n, argv[0]);
	if (p == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_UNDEFINED;
	}
	/* a second argument of false keeps a byte order mark: in a stream
	   only its first chunk may begin with one */
	if (n >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF &&
	    (argc < 2 || JS_ToBool(ctx, argv[1])))
		i = 3;
	start = i;
	while (i < n) {
		uint8_t c = p[i];
		size_t need, k;
		uint8_t lo = 0x80, hi = 0xBF;

		if (c < 0x80) { i++; continue; }
		if (c >= 0xC2 && c <= 0xDF) need = 1;
		else if (c >= 0xE0 && c <= 0xEF) {
			need = 2;
			if (c == 0xE0) lo = 0xA0;
			if (c == 0xED) hi = 0x9F;
		} else if (c >= 0xF0 && c <= 0xF4) {
			need = 3;
			if (c == 0xF0) lo = 0x90;
			if (c == 0xF4) hi = 0x8F;
		} else {
			return JS_UNDEFINED;
		}
		if (i + need >= n) {
			return JS_UNDEFINED;	/* cut short */
		}
		if (p[i + 1] < lo || p[i + 1] > hi) return JS_UNDEFINED;
		for (k = 2; k <= need; k++) {
			if (p[i + k] < 0x80 || p[i + k] > 0xBF) {
				return JS_UNDEFINED;
			}
		}
		i += need + 1;
	}
	return JS_NewStringLen(ctx, (const char *)p + start, n - start);
}

/*
 * __vitaUtf8Encode(str): TextEncoder's encode, the string's UTF-8 in a
 * Uint8Array (VitaSurf). QuickJS writes a lone surrogate as its own three
 * bytes, ED A0..BF xx, where the Encoding standard writes the
 * replacement character, EF BF BD, also three; a pair it has already
 * joined into one code point. The prelude had made the bytes with
 * encodeURIComponent and copied them a byte at a time in script: half
 * of the Washington Post's script profile, its request bodies.
 */
static JSValue win_vita_utf8_encode(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	size_t len = 0, n = 0, i;
	const char *str;
	JSValue out;
	uint8_t *p;

	(void)this_val;
	if (argc < 1) return JS_NewUint8ArrayCopy(ctx, NULL, 0);
	str = JS_ToCStringLen2(ctx, &len, argv[0], false);
	if (str == NULL) return JS_EXCEPTION;
	out = JS_NewUint8ArrayCopy(ctx, (const uint8_t *)str, len);
	JS_FreeCString(ctx, str);
	if (JS_IsException(out)) return out;
	p = JS_GetUint8Array(ctx, &n, out);
	for (i = 0; p != NULL && i + 2 < n; i++) {
		if (p[i] == 0xED && p[i + 1] >= 0xA0 && p[i + 1] <= 0xBF) {
			p[i] = 0xEF;
			p[i + 1] = 0xBF;
			p[i + 2] = 0xBD;
			i += 2;
		}
	}
	return out;
}

/*
 * The Symbol.hasInstance of Node, Element, Text and the other types
 * told apart by nodeType: bit t of the mask is set for each type t
 * that counts (VitaSurf). A node wrapper's type comes straight from
 * the node; anything else is asked for its nodeType, as the prelude's
 * test did. GitHub's catalyst asks element instanceof Element of every
 * element it scans.
 */
static JSValue node_type_test(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv, int magic,
			      JSValue *data)
{
	C_WHERE;
	struct dom_node *n;
	int32_t mask = 0, t = 0;

	(void)this_val;
	(void)magic;
	if (argc < 1 || !JS_IsObject(argv[0])) return JS_FALSE;
	JS_ToInt32(ctx, &mask, data[0]);
	n = JS_GetOpaque(argv[0], node_class_id);
	if (n != NULL) {
		dom_node_type type = 0;

		if (dom_node_get_node_type(n, &type) != DOM_NO_ERR) {
			return JS_FALSE;
		}
		t = (int32_t)type;
	} else {
		JSValue v = JS_GetPropertyStr(ctx, argv[0], "nodeType");

		if (JS_IsException(v)) return JS_EXCEPTION;
		if (!JS_IsNumber(v)) {
			JS_FreeValue(ctx, v);
			return JS_FALSE;
		}
		JS_ToInt32(ctx, &t, v);
		JS_FreeValue(ctx, v);
	}
	return JS_NewBool(ctx, t > 0 && t < 31 && (mask & (1 << t)) != 0);
}

static JSValue win_vita_node_type_test(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	C_WHERE;
	(void)this_val;
	if (argc < 1) return JS_UNDEFINED;
	return JS_NewCFunctionData(ctx, node_type_test, 1, 0, 1, argv);
}

/*
 * firstElementChild, lastElementChild, nextElementSibling and
 * previousElementSibling, stepped in libdom (VitaSurf). The prelude
 * built the whole children collection to answer firstElementChild, and
 * walked nextSibling wrapping every text node on the way; Alpine starts
 * a page by walking every element with exactly these two, and checks
 * each one's ancestors through parentElement, magic 4. The magic is
 * which of the five; data[0] is the JavaScript getter kept for anything
 * that is not a libdom node.
 */
static JSValue element_step(JSContext *ctx, JSValueConst this_val,
			    int argc, JSValueConst *argv, int magic,
			    JSValue *data)
{
	C_WHERE;
	struct dom_node *n = JS_GetOpaque(this_val, node_class_id);
	struct dom_node *cur = NULL;
	bool forward = magic == 0 || magic == 2;
	JSValue r;

	(void)argc;
	(void)argv;
	if (n == NULL) {
		return JS_Call(ctx, data[0], this_val, 0, NULL);
	}
	vitasurf_js_tree_reads++;
	switch (magic) {
	case 0: dom_node_get_first_child(n, &cur); break;
	case 1: dom_node_get_last_child(n, &cur); break;
	case 2: dom_node_get_next_sibling(n, &cur); break;
	case 3: dom_node_get_previous_sibling(n, &cur); break;
	default:
		dom_node_get_parent_node(n, &cur);
		if (cur != NULL && !node_is_element(cur)) {
			dom_node_unref(cur);
			cur = NULL;
		}
		break;
	}
	while (cur != NULL) {
		struct dom_node *next = NULL;
		dom_node_type type = DOM_TEXT_NODE;

		if (dom_node_get_node_type(cur, &type) == DOM_NO_ERR &&
		    type == DOM_ELEMENT_NODE) {
			break;
		}
		if (forward) {
			dom_node_get_next_sibling(cur, &next);
		} else {
			dom_node_get_previous_sibling(cur, &next);
		}
		dom_node_unref(cur);
		cur = next;
	}
	r = wrap_node(ctx, cur);
	if (cur != NULL) dom_node_unref(cur);
	return r;
}

/*
 * __vitaCECandidates(root, withRoot): the elements under root, and root
 * itself when asked, that could be custom elements -- a hyphen in the
 * local name, or an is attribute -- in document order (VitaSurf). The
 * prelude's upgrade walk visited every node of each inserted subtree
 * for the few that are, and GitHub spent 9 % of its script there.
 */
static bool ce_candidate(struct dom_node *n)
{
	dom_string *name = NULL;
	bool yes = false;

	dom_node_get_local_name(n, &name);
	if (name == NULL) {
		dom_node_get_node_name(n, &name);
	}
	if (name != NULL) {
		yes = memchr(dom_string_data(name), '-',
			     dom_string_byte_length(name)) != NULL;
		dom_string_unref(name);
	}
	if (!yes) {
		static dom_string *is_name;

		if (is_name == NULL) {
			dom_string_create_interned((const uint8_t *)"is", 2,
						   &is_name);
		}
		if (is_name != NULL) {
			dom_element_has_attribute(n, is_name, &yes);
		}
	}
	return yes;
}

/*
 * The candidates under root, in shadow-including tree order: an element's
 * shadow tree comes after it and before its children (VitaSurf). A
 * component's own elements are in its shadow tree, and they connect and
 * disconnect with the page as the host does. depth bounds the shadow
 * trees inside shadow trees it follows.
 */
static void ce_collect(JSContext *ctx, JSValue out, uint32_t *k,
		       struct dom_node *root, unsigned depth)
{
	struct dom_node *n = NULL;

	if (dom_node_get_first_child(root, &n) != DOM_NO_ERR) {
		n = NULL;
	}
	while (n != NULL) {
		struct dom_node *next = NULL;

		if (node_is_element(n)) {
			struct dom_node *sr;

			if (ce_candidate(n)) {
				JS_SetPropertyUint32(ctx, out, (*k)++,
						     wrap_node(ctx, n));
			}
			sr = depth < 64 ? shadow_root_of(n) : NULL;
			if (sr != NULL) {
				ce_collect(ctx, out, k, sr, depth + 1);
				dom_node_unref(sr);
			}
			dom_node_get_first_child(n, &next);
		}
		if (next == NULL) {
			struct dom_node *cur = dom_node_ref(n);

			while (cur != NULL) {
				struct dom_node *sib = NULL, *parent = NULL;

				if (cur == root) {
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_next_sibling(cur, &sib) ==
				    DOM_NO_ERR && sib != NULL) {
					next = sib;
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_parent_node(cur, &parent) !=
				    DOM_NO_ERR) {
					parent = NULL;
				}
				dom_node_unref(cur);
				cur = parent;
			}
		}
		dom_node_unref(n);
		n = next;
	}
}

static JSValue win_vita_ce_candidates(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *root, *sr;
	JSValue out = JS_NewArray(ctx);
	uint32_t k = 0;

	(void)this_val;
	if (argc < 1 || !JS_IsObject(argv[0])) {
		return out;
	}
	root = JS_GetOpaque(argv[0], node_class_id);
	if (root == NULL) {
		return out;
	}
	if (argc > 1 && JS_ToBool(ctx, argv[1]) && node_is_element(root) &&
	    ce_candidate(root)) {
		JS_SetPropertyUint32(ctx, out, k++, wrap_node(ctx, root));
	}
	/* a host's own shadow tree first, as for one found inside */
	sr = shadow_root_of(root);
	if (sr != NULL) {
		ce_collect(ctx, out, &k, sr, 1);
		dom_node_unref(sr);
	}
	ce_collect(ctx, out, &k, root, 0);
	return out;
}

/*
 * __vitaFindById(root, id): the first element under root, in document
 * order, whose id is id, or null (VitaSurf). A shadow root is its host
 * here, so this.shadowRoot.getElementById walked the host's subtree in
 * the prelude, a childNodes list per element; Home Assistant asks for
 * its view that way on every state message.
 */
static JSValue win_vita_find_by_id(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *root, *n = NULL;
	dom_string *want = NULL;
	const char *s;
	size_t len = 0;
	JSValue r = JS_NULL;

	(void)this_val;
	if (argc < 2 || !JS_IsObject(argv[0])) {
		return JS_NULL;
	}
	root = JS_GetOpaque(argv[0], node_class_id);
	if (root == NULL) {
		return JS_NULL;
	}
	s = JS_ToCStringLen(ctx, &len, argv[1]);
	if (s == NULL) {
		return JS_EXCEPTION;
	}
	want = to_dom_string_len(s, len);
	JS_FreeCString(ctx, s);
	if (want == NULL) {
		return JS_NULL;
	}
	if (dom_node_get_first_child(root, &n) != DOM_NO_ERR) {
		n = NULL;
	}
	while (n != NULL) {
		struct dom_node *next = NULL;

		if (node_is_element(n)) {
			dom_string *id = NULL;
			bool hit = false;

			if (dom_element_get_attribute(n, corestring_dom_id,
						      &id) == DOM_NO_ERR &&
			    id != NULL) {
				hit = dom_string_isequal(id, want);
				dom_string_unref(id);
			}
			if (hit) {
				r = wrap_node(ctx, n);
				dom_node_unref(n);
				break;
			}
			dom_node_get_first_child(n, &next);
		}
		if (next == NULL) {
			struct dom_node *cur = dom_node_ref(n);

			while (cur != NULL) {
				struct dom_node *sib = NULL, *parent = NULL;

				if (cur == root) {
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_next_sibling(cur, &sib) ==
				    DOM_NO_ERR && sib != NULL) {
					next = sib;
					dom_node_unref(cur);
					break;
				}
				if (dom_node_get_parent_node(cur, &parent) !=
				    DOM_NO_ERR) {
					parent = NULL;
				}
				dom_node_unref(cur);
				cur = parent;
			}
		}
		dom_node_unref(n);
		n = next;
	}
	dom_string_unref(want);
	return r;
}

static JSValue win_vita_element_step(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	int32_t kind = 0;

	(void)this_val;
	if (argc < 2 || !JS_IsFunction(ctx, argv[1])) {
		return argc >= 2 ? JS_DupValue(ctx, argv[1]) : JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &kind, argv[0]);
	if (kind < 0 || kind > 4) {
		return JS_DupValue(ctx, argv[1]);
	}
	return JS_NewCFunctionData(ctx, element_step, 0, kind, 1,
				   (JSValueConst *)&argv[1]);
}

static JSValue win_vita_selector_native(JSContext *ctx, JSValueConst this_val,
					int argc, JSValueConst *argv)
{
	C_WHERE;
	int32_t kind = 0;

	(void)this_val;
	if (argc < 2 || !JS_IsFunction(ctx, argv[1])) {
		return argc >= 2 ? JS_DupValue(ctx, argv[1]) : JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &kind, argv[0]);
	if (kind < 0 || kind > 3) {
		return JS_DupValue(ctx, argv[1]);
	}
	return JS_NewCFunctionData(ctx, sel_native, 1, kind, 1,
				   (JSValueConst *)&argv[1]);
}

/* ------------------------------------------------------------------------ */
/* Geometry, scrolling and event dispatch                                   */

static void set_index(JSContext *ctx, JSValue arr, int i, int v)
{
	JS_SetPropertyUint32(ctx, arr, (uint32_t)i, JS_NewInt32(ctx, v));
}

/*
 * __vitaBox(node): the laid-out box of an element as
 * [x, y, width, height, clientWidth, clientHeight, borderLeft, borderTop,
 *  scrollWidth, scrollHeight, scrollLeft, scrollTop] in CSS px, document
 * coordinates, border box; null when the element has no box.
 */
/*
 * __vitaStyle(node): the computed values a page is most likely to read
 * back, as [fontSize px, display, visibility, colour, background
 * colour, colour alpha, background alpha, margins, padding, border
 * widths]. Everything else getComputedStyle reports comes from the
 * prelude's defaults; these are the ones that actually vary and that
 * code branches on. A page doing its own rem arithmetic reads the root
 * font size, which is what sent YouTube into "cannot read property
 * 'replace' of undefined".
 *
 * The two colours are libcss's RGB with the alpha byte carried
 * separately in slots 5 and 6, or -1 where the property is not a colour
 * (background-color's default, transparent). They are here because a
 * page that themes itself reads a colour back to decide what it is
 * showing, and answering with the stylesheet's default said every page
 * was black on transparent.
 */
static const css_select_results *select_without_box(jsthread *thread,
		struct dom_node *node);
static const css_unit_ctx *fresh_uctx(jsthread *thread,
		struct dom_node *node, css_unit_ctx *local);

/*
 * One side's margin, padding and border width from a style (VitaSurf),
 * through libcss's px accessors, which resolve calc() as layout does; a
 * percentage needs layout, and keeps what the caller had.
 */
typedef uint8_t (*bm_len_fn)(const css_computed_style *, css_fixed *,
		css_unit *);
typedef uint8_t (*bm_px_fn)(const css_computed_style *,
		const css_unit_ctx *, int, int *);

static void bm_side(const css_computed_style *style,
		const css_unit_ctx *uctx, bm_len_fn len_fn, bm_px_fn px_fn,
		uint8_t set, int *out)
{
	css_fixed len = 0;
	css_unit unit = CSS_UNIT_PX;
	int px = 0;

	if (len_fn(style, &len, &unit) != set || unit == CSS_UNIT_PCT)
		return;
	if (px_fn(style, uctx, -1, &px) == set)
		*out = px;
}

static void box_model_from_style(const css_computed_style *style,
		const css_unit_ctx *uctx, int side, int *m, int *p, int *b)
{
	static const bm_len_fn margin[4] = { css_computed_margin_top,
		css_computed_margin_right, css_computed_margin_bottom,
		css_computed_margin_left };
	static const bm_px_fn margin_px[4] = { css_computed_margin_top_px,
		css_computed_margin_right_px, css_computed_margin_bottom_px,
		css_computed_margin_left_px };
	static const bm_len_fn padding[4] = { css_computed_padding_top,
		css_computed_padding_right, css_computed_padding_bottom,
		css_computed_padding_left };
	static const bm_px_fn padding_px[4] = { css_computed_padding_top_px,
		css_computed_padding_right_px, css_computed_padding_bottom_px,
		css_computed_padding_left_px };
	static const bm_len_fn border[4] = { css_computed_border_top_width,
		css_computed_border_right_width,
		css_computed_border_bottom_width,
		css_computed_border_left_width };
	static const bm_px_fn border_px[4] = {
		css_computed_border_top_width_px,
		css_computed_border_right_width_px,
		css_computed_border_bottom_width_px,
		css_computed_border_left_width_px };
	static uint8_t (*const border_style[4])(const css_computed_style *) = {
		css_computed_border_top_style, css_computed_border_right_style,
		css_computed_border_bottom_style,
		css_computed_border_left_style };
	uint8_t bs;

	bm_side(style, uctx, margin[side], margin_px[side], CSS_MARGIN_SET, m);
	bm_side(style, uctx, padding[side], padding_px[side],
		CSS_PADDING_SET, p);
	bs = border_style[side](style);
	if (bs == CSS_BORDER_STYLE_NONE || bs == CSS_BORDER_STYLE_HIDDEN)
		*b = 0;
	else
		bm_side(style, uctx, border[side], border_px[side],
			CSS_BORDER_WIDTH_WIDTH, b);
}

static JSValue win_vita_style(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv)
{
	C_WHERE;
	vitasurf_js_style_reads++;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct box *box;
	css_fixed len = 0;
	css_unit unit = CSS_UNIT_PX;
	css_color colour = 0;
	const css_computed_style *style = NULL;
	const css_unit_ctx *uctx = &thread->htmlc->unit_len_ctx;
	css_unit_ctx local_uctx;
	bool fresh = false;
	JSValue arr;
	int px;

	(void)this_val;
	if (argc < 1 || thread == NULL || thread->htmlc == NULL) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NULL;
	}
	/* before the first layout there are no boxes, but there is a
	 * style to select (VitaSurf) */
	box = layout_current(thread) ? box_for_node(node) : NULL;
	/* changed since it was styled: what it is now, from a fresh
	 * selection (VitaSurf) */
	if (!layout_current(thread) || style_stale(thread)) {
		const css_select_results *sel = select_without_box(thread,
								   node);

		if (sel != NULL &&
		    sel->styles[CSS_PSEUDO_ELEMENT_NONE] != NULL) {
			style = sel->styles[CSS_PSEUDO_ELEMENT_NONE];
			fresh = true;
			uctx = fresh_uctx(thread, node, &local_uctx);
		}
	}
	if (style == NULL && box != NULL)
		style = box->style;
	if (style == NULL && !layout_current(thread)) {
		return JS_NULL;
	}
	if (style == NULL) {
		/*
		 * Laid out, but this element got no box. That is what
		 * display:none looks like from here, and reporting it
		 * matters: code hides things by setting display and then
		 * asks whether they are hidden.
		 */
		arr = JS_NewArray(ctx);
		set_index(ctx, arr, 0, 16);
		set_index(ctx, arr, 1, (int)CSS_DISPLAY_NONE);
		set_index(ctx, arr, 2, (int)CSS_VISIBILITY_VISIBLE);
		set_index(ctx, arr, 3, -1);
		set_index(ctx, arr, 4, -1);
		set_index(ctx, arr, 5, -1);
		set_index(ctx, arr, 6, -1);
		return arr;
	}
	css_computed_font_size(style, &len, &unit);
	px = FIXTOINT(css_unit_len2device_px(style, uctx, len, unit));
	if (px <= 0) px = 16;

	arr = JS_NewArray(ctx);
	set_index(ctx, arr, 0, px);
	set_index(ctx, arr, 1, (int)css_computed_display_static(style));
	set_index(ctx, arr, 2, (int)css_computed_visibility(style));

	/*
	 * set_index takes an int, and a colour with the alpha byte set
	 * does not fit one on a 32-bit target, so the alpha is split off
	 * and the prelude puts the two back together.
	 */
	if (css_computed_color(style, &colour) == CSS_COLOR_COLOR) {
		set_index(ctx, arr, 3, (int)(colour & 0xffffff));
		set_index(ctx, arr, 5, (int)((colour >> 24) & 0xff));
	} else {
		set_index(ctx, arr, 3, -1);
		set_index(ctx, arr, 5, -1);
	}
	colour = 0;
	if (css_computed_background_color(style, &colour) ==
			CSS_BACKGROUND_COLOR_COLOR) {
		set_index(ctx, arr, 4, (int)(colour & 0xffffff));
		set_index(ctx, arr, 6, (int)((colour >> 24) & 0xff));
	} else {
		set_index(ctx, arr, 4, -1);
		set_index(ctx, arr, 6, -1);
	}

	/*
	 * The margins, padding and border widths layout used, top, right,
	 * bottom, left each, in slots 7 to 18: what a browser reports for
	 * them, and what code measuring an element's content box reads.
	 */
	/* from a fresh selection, those of them that are lengths come
	 * from it: the box's are from before the change, and a new
	 * element has no box (VitaSurf) */
	if (box != NULL || fresh) {
		int side;

		for (side = 0; side < 4; side++) {
			int m = 0, p = 0, b = 0;

			if (box != NULL) {
				m = box->margin[side];
				if (m == INT_MIN)
					m = 0;
				p = box->padding[side];
				b = box->border[side].width;
			}
			if (fresh)
				box_model_from_style(style, uctx, side,
						     &m, &p, &b);
			set_index(ctx, arr, 7 + side, m);
			set_index(ctx, arr, 11 + side, p);
			set_index(ctx, arr, 15 + side, b);
		}
	}
	return arr;
}

/*
 * __vitaStyleMore(node, pseudo): the resolved values of the properties
 * a page reads back through getComputedStyle, beyond the handful
 * __vitaStyle gives, as an object of camel-cased names to the strings a
 * browser reports: lengths in px, colours as rgb() or rgba(), keywords
 * as written. \a pseudo, if given, is "::before", "::after",
 * "::marker", "::first-line", "::first-letter" or "::placeholder", and
 * the values are that pseudo element's. Null when the element (or the
 * pseudo element) has no style, which the prelude answers from its
 * defaults (VitaSurf).
 */
#define SM_BUF 256

static void sm_number(char *buf, size_t len, css_fixed v)
{
	uint32_t a = v < 0 ? (uint32_t) -v : (uint32_t) v;
	uint32_t ip = a >> CSS_RADIX_POINT;
	uint32_t fp = ((a & ((1u << CSS_RADIX_POINT) - 1)) * 1000u +
			(1u << (CSS_RADIX_POINT - 1))) >> CSS_RADIX_POINT;

	if (fp >= 1000) {
		ip++;
		fp -= 1000;
	}
	if (fp == 0) {
		snprintf(buf, len, "%s%u", v < 0 && ip != 0 ? "-" : "",
				(unsigned) ip);
	} else {
		char f[4];
		int n = 3;

		snprintf(f, sizeof(f), "%03u", (unsigned) fp);
		while (n > 1 && f[n - 1] == '0')
			f[--n] = '\0';
		snprintf(buf, len, "%s%u.%s", v < 0 ? "-" : "",
				(unsigned) ip, f);
	}
}

/* Collapse four side values (top/right/bottom/left order) into the CSS
 * box shorthand: one value when all are equal, two (TB LR) when top==bottom
 * and right==left, three (T LR B) when right==left, else four (VitaSurf).
 * Used for border-radius's two axes. */
static void sm_collapse4(char *buf, size_t len, char v[4][32])
{
	if (strcmp(v[0], v[1]) == 0 && strcmp(v[0], v[2]) == 0 &&
			strcmp(v[0], v[3]) == 0)
		snprintf(buf, len, "%s", v[0]);
	else if (strcmp(v[0], v[2]) == 0 && strcmp(v[1], v[3]) == 0)
		snprintf(buf, len, "%s %s", v[0], v[1]);
	else if (strcmp(v[1], v[3]) == 0)
		snprintf(buf, len, "%s %s %s", v[0], v[1], v[2]);
	else
		snprintf(buf, len, "%s %s %s %s", v[0], v[1], v[2], v[3]);
}

static void sm_colour(char *buf, size_t len, css_color c);

/* Reserialise the filter functions libcss folded into its internal spec
 * (VitaSurf; see html_paint_filter_parse): blur() from b=, drop-shadow()
 * from s=, opacity() from a=. A colour-matrix filter (m=, from brightness,
 * contrast, grayscale and the like) cannot be decomposed and is left out,
 * so a filter of those alone reads "none". */
static void sm_filter(char *buf, size_t len, const char *spec)
{
	const char *p = spec;
	size_t n = 0;

	buf[0] = '\0';
	while (p != NULL && *p != '\0') {
		char *end;

		if (p[0] == 'b' && p[1] == '=') {
			long b = strtol(p + 2, &end, 10);

			n = strlen(buf);
			snprintf(buf + n, len - n, "%sblur(%ldpx)",
					n > 0 ? " " : "", b < 0 ? 0 : b);
			p = end;
		} else if (p[0] == 's' && p[1] == '=') {
			long sx, sy, sb;
			unsigned long col;
			char cbuf[48];

			p += 2;
			sx = strtol(p, &end, 10); p = end; if (*p == ',') p++;
			sy = strtol(p, &end, 10); p = end; if (*p == ',') p++;
			sb = strtol(p, &end, 10); p = end; if (*p == ',') p++;
			col = strtoul(p, &end, 16); p = end;
			sm_colour(cbuf, sizeof(cbuf), (css_color) col);
			n = strlen(buf);
			snprintf(buf + n, len - n,
					"%sdrop-shadow(%s %ldpx %ldpx %ldpx)",
					n > 0 ? " " : "", cbuf, sx, sy,
					sb < 0 ? 0 : sb);
		} else if (p[0] == 'a' && p[1] == '=') {
			long a = strtol(p + 2, &end, 10);

			if (a < 4096) {
				char ab[32];

				sm_number(ab, sizeof(ab),
						FDIV(INTTOFIX(a), INTTOFIX(4096)));
				n = strlen(buf);
				snprintf(buf + n, len - n, "%sopacity(%s)",
						n > 0 ? " " : "", ab);
			}
			p = end;
		} else if (p[0] == 'm' && p[1] == '=') {
			/* a colour matrix we cannot name */
			p += 2;
			while (*p != '\0' && *p != ';')
				p++;
		} else {
			break;
		}
		if (*p == ';')
			p++;
		else
			break;
	}
	if (buf[0] == '\0')
		strcpy(buf, "none");
}

/* Milliseconds as a browser reports a time: seconds, as short as they go */
static void sm_secs(char *buf, size_t len, int ms)
{
	unsigned a = ms < 0 ? (unsigned) -ms : (unsigned) ms;
	char f[4];
	int n = 3;

	if (a % 1000 == 0) {
		snprintf(buf, len, "%s%u", ms < 0 ? "-" : "", a / 1000);
		return;
	}
	snprintf(f, sizeof(f), "%03u", a % 1000);
	while (n > 1 && f[n - 1] == '0')
		f[--n] = '\0';
	snprintf(buf, len, "%s%u.%s", ms < 0 ? "-" : "", a / 1000, f);
}

/*
 * A timing function as libcss's parser keeps it ("b,x1,y1,x2,y2" in
 * thousandths, "s,steps,start") written as Chrome reads it back: a named
 * curve by its name, step-start and step-end as steps() (VitaSurf).
 */
static void sm_timing(char *item, size_t size)
{
	static const struct {
		const char *name;
		int x1, y1, x2, y2;
	} named[] = {
		{ "ease", 250, 100, 250, 1000 },
		{ "linear", 0, 0, 1000, 1000 },
		{ "ease-in", 420, 0, 1000, 1000 },
		{ "ease-out", 0, 0, 580, 1000 },
		{ "ease-in-out", 420, 0, 580, 1000 },
	};
	int v[4];
	size_t i;

	if (sscanf(item, "b,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3]) == 4) {
		char a[4][32];

		for (i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
			if (named[i].x1 == v[0] && named[i].y1 == v[1] &&
					named[i].x2 == v[2] &&
					named[i].y2 == v[3]) {
				snprintf(item, size, "%s", named[i].name);
				return;
			}
		}
		for (i = 0; i < 4; i++)
			sm_secs(a[i], sizeof(a[i]), v[i]);
		snprintf(item, size, "cubic-bezier(%s, %s, %s, %s)",
				a[0], a[1], a[2], a[3]);
	} else if (sscanf(item, "s,%d,%d", &v[0], &v[1]) == 2) {
		snprintf(item, size, v[1] ? "steps(%d, start)" : "steps(%d)",
				v[0]);
	}
}

/*
 * A transition list's text as getComputedStyle gives it (VitaSurf):
 * the times in milliseconds as seconds, every item joined by ", ", or
 * the value of its initial default.
 */
static void sm_motion_list(char *buf, size_t len, lwc_string *text,
		char sep, bool times, const char *dflt)
{
	const char *p, *end;
	size_t o = 0;

	if (text == NULL) {
		snprintf(buf, len, "%s", dflt);
		return;
	}
	p = lwc_string_data(text);
	end = p + lwc_string_length(text);
	buf[0] = '\0';
	while (p < end && o + 1 < len) {
		const char *e = memchr(p, sep, (size_t) (end - p));
		char item[64];
		size_t n;

		if (e == NULL)
			e = end;
		n = (size_t) (e - p) < sizeof(item) - 1 ?
				(size_t) (e - p) : sizeof(item) - 1;
		memcpy(item, p, n);
		item[n] = '\0';
		if (times) {
			char t[32];

			sm_secs(t, sizeof(t) - 1, atoi(item));
			snprintf(item, sizeof(item), "%ss", t);
		} else if (sep == ';') {
			sm_timing(item, sizeof(item));
		}
		o += (size_t) snprintf(buf + o, len - o, "%s%s",
				o > 0 ? ", " : "", item);
		if (o >= len)
			o = len - 1;
		p = e + 1;
	}
}

/** A length as a browser reports it: px, or a percentage kept as one. */
static void sm_length(char *buf, size_t len, const css_computed_style *s,
		const css_unit_ctx *uctx, css_fixed v, css_unit unit)
{
	size_t n;

	if (unit == CSS_UNIT_PCT) {
		sm_number(buf, len, v);
		n = strlen(buf);
		snprintf(buf + n, len - n, "%%");
		return;
	}
	if (unit == CSS_UNIT_EXPR) {
		/* a held math function (VitaSurf): one of lengths alone
		 * is its length below; one with a percentage reads as
		 * calc(P% + Lpx), as browsers give a sum, its parts found
		 * by resolving it against two sizes */
		int a = 0, b = 0;
		css_fixed per = css_unit_len2device_px(s, uctx, INTTOFIX(1),
				CSS_UNIT_PX);

		if (!css_computed_expr_px(s, uctx, -1, v, &a)) {
			css_fixed pct, px;
			char ps[24], ls[24];

			if (per <= 0 ||
			    !css_computed_expr_px(s, uctx, 0, v, &a) ||
			    !css_computed_expr_px(s, uctx, 10000, v, &b)) {
				snprintf(buf, len, "0px");
				return;
			}
			pct = FDIV(INTTOFIX(b - a), INTTOFIX(100));
			px = FDIV(INTTOFIX(a), per);
			sm_number(ps, sizeof(ps), pct);
			sm_number(ls, sizeof(ls), px < 0 ? -px : px);
			if (px == 0)
				snprintf(buf, len, "%s%%", ps);
			else
				snprintf(buf, len, "calc(%s%% %c %spx)", ps,
						px < 0 ? '-' : '+', ls);
			return;
		}
	}
	sm_number(buf, len, css_unit_len2css_px(s, uctx, v, unit));
	n = strlen(buf);
	snprintf(buf + n, len - n, "px");
}

static void sm_colour(char *buf, size_t len, css_color c)
{
	unsigned r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
	unsigned a = (c >> 24) & 0xff;
	unsigned f;
	char fs[8];

	if (a == 255) {
		snprintf(buf, len, "rgb(%u, %u, %u)", r, g, b);
		return;
	}
	/* the shortest fraction that comes back to the same byte, as the
	 * prelude's cssColour() does */
	f = (a * 100 + 127) / 255;
	if ((f * 255 + 50) / 100 == a) {
		snprintf(fs, sizeof(fs), "%u.%02u", f / 100, f % 100);
	} else {
		f = (a * 1000 + 127) / 255;
		snprintf(fs, sizeof(fs), "%u.%03u", f / 1000, f % 1000);
	}
	/* trim the zeros a browser leaves off: 0.50 is 0.5, 1.00 is 1 */
	{
		size_t n = strlen(fs);

		while (n > 0 && fs[n - 1] == '0')
			fs[--n] = '\0';
		if (n > 0 && fs[n - 1] == '.')
			fs[--n] = '\0';
	}
	snprintf(buf, len, "rgba(%u, %u, %u, %s)", r, g, b, fs);
}

/*
 * One property wanted of __vitaStyleMore (VitaSurf): getComputedStyle
 * reads a property at a time, and each read had every property written
 * out as a string into an object of its own, 70 us a call natively,
 * where Amazon's script spent a fifth of its time. With a name wanted,
 * only its value is made, the last written winning as in the object.
 */
static const char *sm_want;
static JSValue sm_got;

static void sm_set(JSContext *ctx, JSValue obj, const char *name,
		const char *value)
{
	if (sm_want != NULL) {
		if (strcmp(name, sm_want) == 0) {
			JS_FreeValue(ctx, sm_got);
			sm_got = JS_NewString(ctx, value);
		}
		return;
	}
	JS_SetPropertyStr(ctx, obj, name, JS_NewString(ctx, value));
}

static void sm_enum(JSContext *ctx, JSValue obj, const char *name,
		const char *const *tbl, unsigned n, unsigned v)
{
	if (v < n && tbl[v] != NULL)
		sm_set(ctx, obj, name, tbl[v]);
}

/* the string an enum value names, or NULL */
static const char *sm_val(const char *const *tbl, unsigned n, unsigned v)
{
	return v < n ? tbl[v] : NULL;
}

/* a place-* shorthand: "align justify", one word when they are the same */
static void sm_pair(JSContext *ctx, JSValue obj, const char *name,
		const char *a, const char *b)
{
	char buf[96];

	if (a == NULL || b == NULL)
		return;
	if (strcmp(a, b) == 0)
		sm_set(ctx, obj, name, a);
	else {
		snprintf(buf, sizeof(buf), "%s %s", a, b);
		sm_set(ctx, obj, name, buf);
	}
}

#define SM_ENUM(name, tbl, v) \
	sm_enum(ctx, obj, name, tbl, sizeof(tbl) / sizeof(tbl[0]), v)

static const char *const sm_display[] = { NULL, "inline", "block",
	"list-item", "run-in", "inline-block", "table", "inline-table",
	"table-row-group", "table-header-group", "table-footer-group",
	"table-row", "table-column-group", "table-column", "table-cell",
	"table-caption", "none", "flex", "inline-flex", "grid",
	"inline-grid", "contents", "flow-root", "-webkit-box",
	"-webkit-inline-box" };
static const char *const sm_position[] = { NULL, "static", "relative",
	"absolute", "fixed", "sticky" };
static const char *const sm_float[] = { NULL, "left", "right", "none" };
static const char *const sm_clear[] = { NULL, "none", "left", "right",
	"both" };
static const char *const sm_overflow[] = { NULL, "visible", "hidden",
	"scroll", "auto", "clip" };
static const char *const sm_visibility[] = { NULL, "visible", "hidden",
	"collapse" };
static const char *const sm_font_style[] = { NULL, "normal", "italic",
	"oblique" };
static const char *const sm_font_variant[] = { NULL, "normal",
	"small-caps" };
static const char *const sm_font_weight[] = { NULL, "400", "700", "700",
	"400", "100", "200", "300", "400", "500", "600", "700", "800",
	"900" };
static const char *const sm_text_align[] = { "start", "start", "left",
	"right", "center", "justify", "start", "-webkit-left",
	"-webkit-center", "-webkit-right", "end" };
static const char *const sm_white_space[] = { NULL, "normal", "pre",
	"nowrap", "pre-wrap", "pre-line" };
static const char *const sm_box_sizing[] = { NULL, "content-box",
	"border-box" };
static const char *const sm_flex_direction[] = { NULL, "row",
	"row-reverse", "column", "column-reverse" };
static const char *const sm_flex_wrap[] = { NULL, "nowrap", "wrap",
	"wrap-reverse" };
static const char *const sm_justify_content[] = { NULL, "flex-start",
	"flex-end", "center", "space-between", "space-around",
	"space-evenly", "normal", "start", "end", "stretch" };
static const char *const sm_align_items[] = { NULL, "stretch",
	"flex-start", "flex-end", "center", "baseline", "auto",
	"anchor-center" };
static const char *const sm_background_box[] = { NULL, "padding-box",
	"border-box", "content-box" };
static const char *const sm_background_clip[] = { NULL, "border-box",
	"padding-box", "content-box", "text" };
static const char *const sm_blend_mode[] = { NULL, "normal", "multiply",
	"screen", "overlay", "darken", "lighten", "color-dodge",
	"color-burn", "hard-light", "soft-light", "difference", "exclusion",
	"hue", "saturation", "color", "luminosity", "plus-lighter" };
static const char *const sm_variant_numeric[] = { NULL, "normal",
	"tabular-nums" };
static const char *const sm_grid_auto_flow[] = { NULL, "row", "column",
	"row dense", "column dense" };
static const char *const sm_align_content[] = { NULL, "stretch",
	"flex-start", "flex-end", "center", "space-between",
	"space-around", "space-evenly", "normal", "start", "end" };
static const char *const sm_text_transform[] = { NULL, "capitalize",
	"uppercase", "lowercase", "none" };
static const char *const sm_list_style_position[] = { NULL, "inside",
	"outside" };
static const char *const sm_text_decoration_style[] = { NULL, "solid",
	"double", "dotted", "dashed", "wavy" };
/* libcss keeps only these five for justify-items; its FLEX_START and
 * FLEX_END are the start/end a grid authors most often write, and an
 * unset value is normal, as Chrome reports it */
static const char *const sm_justify_items[] = { "normal", "stretch",
	"start", "end", "center", "baseline" };
static const char *const sm_animation_direction[] = { NULL, "normal",
	"reverse", "alternate", "alternate-reverse" };
static const char *const sm_animation_fill_mode[] = { NULL, "none",
	"forwards", "backwards", "both" };
static const char *const sm_vertical_align[] = { NULL, "baseline", "sub",
	"super", "top", "text-top", "middle", "bottom", "text-bottom" };
static const char *const sm_direction[] = { NULL, "ltr", "rtl" };
static const char *const sm_border_style[] = { NULL, "none", "hidden",
	"dotted", "dashed", "solid", "double", "groove", "ridge", "inset",
	"outset" };
static const char *const sm_table_layout[] = { NULL, "auto", "fixed" };
static const char *const sm_border_collapse[] = { NULL, "separate",
	"collapse" };
static const char *const sm_writing_mode[] = { NULL, "horizontal-tb",
	"vertical-rl", "vertical-lr" };
static const char *const sm_object_fit[] = { NULL, "fill", "contain",
	"cover", "none", "scale-down" };
static const char *const sm_text_overflow[] = { NULL, "clip",
	"ellipsis" };
static const char *const sm_word_break[] = { NULL, "normal", "break-all",
	"keep-all", "break-word" };
static const char *const sm_overflow_wrap[] = { NULL, "normal",
	"break-word", "anywhere" };
static const char *const sm_pointer_events[] = { NULL, "auto", "none" };
static const char *const sm_cursor[] = { NULL, "auto", "crosshair",
	"default", "pointer", "move", "e-resize", "ne-resize", "nw-resize",
	"n-resize", "se-resize", "sw-resize", "s-resize", "w-resize",
	"text", "wait", "help", "progress", "none", "context-menu", "cell",
	"vertical-text", "alias", "copy", "no-drop", "not-allowed", "grab",
	"grabbing", "all-scroll", "col-resize", "row-resize", "ew-resize",
	"ns-resize", "nesw-resize", "nwse-resize", "zoom-in", "zoom-out" };
static const char *const sm_empty_cells[] = { NULL, "show", "hide" };
static const char *const sm_caption_side[] = { NULL, "top", "bottom" };
static const char *const sm_unicode_bidi[] = { NULL, "normal", "embed",
	"bidi-override" };
static const char *const sm_list_style_type[] = { NULL, "disc", "circle",
	"square", "decimal", "decimal-leading-zero", "lower-roman",
	"upper-roman", "lower-greek", "lower-latin", "upper-latin",
	"armenian", "georgian", "lower-alpha", "upper-alpha", "none",
	"binary", "octal", "lower-hexadecimal", "upper-hexadecimal",
	"arabic-indic", "lower-armenian", "upper-armenian", "bengali",
	"cambodian", "khmer", "cjk-decimal", "devanagari", "gujarati",
	"gurmukhi", "hebrew", "kannada", "lao", "malayalam", "mongolian",
	"myanmar", "oriya", "persian", "tamil", "telugu", "thai", "tibetan",
	"cjk-earthly-branch", "cjk-heavenly-stem", "hiragana",
	"hiragana-iroha", "katakana", "katakana-iroha", "japanese-informal",
	"japanese-formal", "korean-hangul-formal", "korean-hanja-informal",
	"korean-hanja-formal" };

typedef uint8_t (*sm_len_fn)(const css_computed_style *, css_fixed *,
		css_unit *);

/** An offset or size that is a length, or a keyword for its other
 * values: \a set is the value that means a length. */
static void sm_len_prop(JSContext *ctx, JSValue obj, const char *name,
		const css_computed_style *s, const css_unit_ctx *uctx,
		sm_len_fn fn, uint8_t set, const char *other)
{
	css_fixed v = 0;
	css_unit u = CSS_UNIT_PX;
	char buf[SM_BUF];

	if (fn(s, &v, &u) == set) {
		sm_length(buf, sizeof(buf), s, uctx, v, u);
		sm_set(ctx, obj, name, buf);
	} else if (other != NULL) {
		sm_set(ctx, obj, name, other);
	}
}

/*
 * An element's style when it has no box to read it from (VitaSurf):
 * before the page's first layout, when a script asking in its load
 * handler was told the defaults, or when it is display: none. It is
 * selected as box construction would select it, from the nearest
 * ancestor that has a style, or from the root, down to the element.
 *
 * What was selected is kept, the element's and each ancestor's, until
 * anything selection reads changes: the tree or an attribute
 * (vita_dom_gen), a script entry (vita_entry_gen, so a layout or a
 * :hover between scripts is seen), the sheets, or the box
 * tree. Home Assistant's cards read theme colours from elements their
 * script has just made, getComputedStyle and then one getPropertyValue
 * per colour, and every read selected the whole chain again from the
 * nearest box: a fifth of the 20 s promise jobs on the Vita that cost
 * the dashboard its WebSocket. A read now selects only the levels no
 * read before it has, and a sibling's read finds its ancestors here.
 *
 * The results belong to the memo; the caller must not destroy them,
 * and must not run script while it holds them.
 */
#define STYLE_MEMO_MAX 384u          /* entries, then all are dropped */
#define STYLE_MEMO_SLOTS 1024u       /* a power of two, over twice MAX */
#define STYLE_MEMO_CHAIN 64          /* the deepest chain selected */

struct style_memo {
	struct dom_node *node;            /**< a reference */
	css_select_results *res;
	const css_computed_style *root;   /**< the root style it used */
};

static void style_memo_free(jsthread *thread)
{
	uint32_t i;

	for (i = 0; i < thread->style_memo_n; i++) {
		dom_node_unref(thread->style_memo[i].node);
		css_select_results_destroy(thread->style_memo[i].res);
	}
	thread->style_memo_n = 0;
	if (thread->style_memo_slots != NULL) {
		memset(thread->style_memo_slots, 0, STYLE_MEMO_SLOTS *
		       sizeof(thread->style_memo_slots[0]));
	}
}

static uint32_t style_memo_hash(const struct dom_node *node)
{
	uint32_t h = (uint32_t)(uintptr_t)node;

	h ^= h >> 4;
	h *= 2654435761u;
	return h >> 22;	/* ten bits, STYLE_MEMO_SLOTS */
}

static struct style_memo *style_memo_find(jsthread *thread,
		const struct dom_node *node)
{
	uint32_t h = style_memo_hash(node);
	uint16_t at;

	if (thread->style_memo_n == 0)
		return NULL;
	while ((at = thread->style_memo_slots[h]) != 0) {
		if (thread->style_memo[at - 1].node == node)
			return &thread->style_memo[at - 1];
		h = (h + 1) & (STYLE_MEMO_SLOTS - 1);
	}
	return NULL;
}

/* Keep a selection; false when there is no room, and then the caller
 * still owns res. */
static bool style_memo_add(jsthread *thread, struct dom_node *node,
		css_select_results *res, const css_computed_style *root)
{
	uint32_t h = style_memo_hash(node);
	struct style_memo *e;

	if (thread->style_memo_n >= STYLE_MEMO_MAX)
		return false;
	while (thread->style_memo_slots[h] != 0)
		h = (h + 1) & (STYLE_MEMO_SLOTS - 1);
	e = &thread->style_memo[thread->style_memo_n++];
	e->node = dom_node_ref(node);
	e->res = res;
	e->root = root;
	thread->style_memo_slots[h] = (uint16_t)thread->style_memo_n;
	return true;
}

/* Drop what was kept if anything it was selected from has changed,
 * and make room for a whole chain. False when there is no memo. */
static bool style_memo_check(jsthread *thread)
{
	html_content *htmlc = thread->htmlc;
	uint32_t done = 0, i;

	if (thread->style_memo == NULL) {
		thread->style_memo = malloc(STYLE_MEMO_MAX *
					    sizeof(thread->style_memo[0]));
		thread->style_memo_slots = calloc(STYLE_MEMO_SLOTS,
				sizeof(thread->style_memo_slots[0]));
		if (thread->style_memo == NULL ||
		    thread->style_memo_slots == NULL) {
			free(thread->style_memo);
			free(thread->style_memo_slots);
			thread->style_memo = NULL;
			thread->style_memo_slots = NULL;
			return false;
		}
		thread->style_memo_n = 0;
	}
	/* a sheet that has arrived changes what an early selection uses */
	for (i = 0; i < htmlc->stylesheet_count; i++) {
		if (htmlc->stylesheets[i].sheet != NULL &&
		    content_get_status(htmlc->stylesheets[i].sheet) ==
				CONTENT_STATUS_DONE)
			done++;
	}
	if (thread->style_memo_dom_gen != vita_dom_gen ||
	    thread->style_memo_entry_gen != vita_entry_gen ||
	    thread->style_memo_css_gen != htmlc->css_generation ||
	    thread->style_memo_sheets != htmlc->stylesheet_count ||
	    thread->style_memo_done != done ||
	    thread->style_memo_ctx != (const void *)htmlc->select_ctx ||
	    thread->style_memo_layout != (const void *)htmlc->layout ||
	    thread->style_memo_n + STYLE_MEMO_CHAIN > STYLE_MEMO_MAX) {
		style_memo_free(thread);
		thread->style_memo_dom_gen = vita_dom_gen;
		thread->style_memo_entry_gen = vita_entry_gen;
		thread->style_memo_css_gen = htmlc->css_generation;
		thread->style_memo_sheets = htmlc->stylesheet_count;
		thread->style_memo_done = done;
		thread->style_memo_ctx = htmlc->select_ctx;
		thread->style_memo_layout = htmlc->layout;
	}
	return true;
}

/*
 * The shadow roots whose sheets can style node and the elements above it
 * (VitaSurf): each shadow tree on its way up to the document, and the
 * shadow root of each element on that way that is a host, whose :host
 * and ::slotted rules reach out to the host and its children. Returns
 * how many, or -1 if there are more than max: then every tree's sheets
 * are taken.
 */
#define STYLE_READ_SCOPES 32

static int style_read_scopes(struct dom_node *node, void **out, int max)
{
	struct dom_node *n = dom_node_ref(node);
	int count = 0, guard = 0;

	while (n != NULL && guard++ < 4096) {
		struct dom_node *up = NULL, *root, *host;

		root = shadow_root_of(n);
		if (root != NULL) {
			dom_node_unref(root);
			if (count == max) {
				dom_node_unref(n);
				return -1;
			}
			out[count++] = root;
		}
		dom_node_get_parent_node(n, &up);
		dom_node_unref(n);
		host = shadow_host_of(up);
		if (host != NULL) {
			if (count == max) {
				dom_node_unref(host);
				dom_node_unref(up);
				return -1;
			}
			out[count++] = up;
			dom_node_unref(up);
			up = host;
		}
		n = up;
	}
	if (n != NULL)
		dom_node_unref(n);
	return count;
}

static const css_select_results *select_without_box(jsthread *thread,
		struct dom_node *node)
{
	html_content *htmlc = thread->htmlc;
	struct dom_node *chain[STYLE_MEMO_CHAIN];
	const css_computed_style *parent = NULL, *root = NULL;
	const css_select_results *res = NULL;
	struct style_memo *kept;
	struct dom_node *n;
	int depth = 0, i;
	bool stale = style_stale(thread);
	bool have_layout = layout_current(thread) && !stale;
	css_select_ctx *now = NULL, *kept_ctx = NULL;
	bool lent = false;
	uint64_t t0, t_ctx;
	unsigned int css0, index0;
	bool parent_from_box = false;

	/* before conversion html_select_style uses the sheets loaded so
	 * far */
	if (htmlc == NULL)
		return NULL;
	if (!style_memo_check(thread))
		return NULL;
	kept = style_memo_find(thread, node);
	if (kept != NULL) {
		thread->style_memo_hits++;
		return kept->res;
	}
	/* the element and its element ancestors, nearest first, up to
	 * one already selected or with a box */
	n = dom_node_ref(node);
	while (n != NULL) {
		struct dom_node *up = NULL;
		dom_node_type type = DOM_ELEMENT_NODE;

		dom_node_get_node_type(n, &type);
		if (type != DOM_ELEMENT_NODE) {
			dom_node_unref(n);
			break;
		}
		if (depth > 0) {
			struct box *b = have_layout ? box_for_node(n) : NULL;

			if (b != NULL && b->style != NULL) {
				parent_from_box = true;
				parent = b->style;
				/* the root's style, which rem and some
				 * inheritance read, once box construction
				 * has made it */
				root = htmlc->unit_len_ctx.root_style;
				dom_node_unref(n);
				break;
			}
			kept = style_memo_find(thread, n);
			if (kept != NULL) {
				parent = kept->res->styles[
						CSS_PSEUDO_ELEMENT_NONE];
				root = kept->root;
				dom_node_unref(n);
				break;
			}
		}
		if (depth == STYLE_MEMO_CHAIN) {
			dom_node_unref(n);
			goto out;
		}
		chain[depth++] = n;
		dom_node_get_parent_node(n, &up);
		/* from the top of a shadow tree to its host, whose style
		 * the tree inherits */
		{
			struct dom_node *host = shadow_host_of(up);

			if (host != NULL) {
				dom_node_unref(up);
				up = host;
			}
		}
		n = up;
	}
	if (depth == 0)
		return NULL;
	t0 = now_ms();
	css0 = vitasurf_ms_css;
	index0 = vitasurf_ms_css_index;
	/* the sheets as they are now, when the page's context is behind
	 * them; lent to the selections below and put back after */
	if (stale || htmlc->select_ctx == NULL) {
		/* only the trees that can style these elements */
		void *scopes[STYLE_READ_SCOPES];
		int n_scopes = style_read_scopes(node, scopes,
				STYLE_READ_SCOPES);

		now = n_scopes < 0 ? html_select_ctx_now(htmlc) :
				html_select_ctx_for(htmlc, scopes,
						(unsigned int) n_scopes);
		if (now != NULL && now != htmlc->select_ctx) {
			/* before conversion there is none to keep, and
			 * html_select_style lends itself this one */
			kept_ctx = htmlc->select_ctx;
			htmlc->select_ctx = now;
			lent = true;
		}
	}
	t_ctx = now_ms();
	for (i = depth - 1; i >= 0; i--) {
		css_select_results *got;

		got = html_select_style(htmlc, parent, root, chain[i]);
		thread->style_memo_selected++;
		if (got == NULL) {
			res = NULL;
			break;
		}
		if (got->styles[CSS_PSEUDO_ELEMENT_NONE] == NULL) {
			css_select_results_destroy(got);
			res = NULL;
			break;
		}
		/* the outermost one selected is the root when no ancestor
		 * had a style */
		if (root == NULL)
			root = got->styles[CSS_PSEUDO_ELEMENT_NONE];
		if (!style_memo_add(thread, chain[i], got, root)) {
			/* style_memo_check left room for a whole chain */
			css_select_results_destroy(got);
			res = NULL;
			break;
		}
		res = got;
		parent = got->styles[CSS_PSEUDO_ELEMENT_NONE];
	}
	if (lent)
		htmlc->select_ctx = kept_ctx;
	{
		uint64_t t1 = now_ms();

		thread->style_memo_ms += (uint32_t)(t1 - t0);
		/*
		 * Which part of a slow read it was (VitaSurf): reddit.com's
		 * ten reads before its first layout took 11 s, and nothing
		 * said whether that was the sheets, their index or the
		 * selection of every ancestor.
		 */
		if (t1 - t0 >= 200 && thread->slow_style_notes < 20) {
			thread->slow_style_notes++;
			vita_log("qjs: a computed style read took %u ms: the "
				 "context %u ms (%s, sheets parsed %u ms, "
				 "index %u ms), then %d elements selected "
				 "in %u ms, %s; %u sheets",
				 (unsigned)(t1 - t0), (unsigned)(t_ctx - t0),
				 htmlc->layout == NULL ? "an early one" :
				 !stale ? "the page's" : "the sheets now",
				 vitasurf_ms_css - css0,
				 vitasurf_ms_css_index - index0,
				 depth, (unsigned)(t1 - t_ctx),
				 parent_from_box ? "up to an element with a box" :
				 depth == STYLE_MEMO_CHAIN ? "the most it takes" :
				 "up to one already selected or the root",
				 htmlc->stylesheet_count);
		}
	}
out:
	for (i = 0; i < depth; i++)
		dom_node_unref(chain[i]);
	return res;
}

/*
 * The unit context a selected style's lengths resolve in (VitaSurf): the
 * page's, with the root style the selection itself reached. The page's
 * holds the root's style from the last box construction, so a rem read
 * after the root's font size changed came out in the old size.
 */
static const css_unit_ctx *fresh_uctx(jsthread *thread,
		struct dom_node *node, css_unit_ctx *local)
{
	struct style_memo *kept = style_memo_find(thread, node);

	memcpy(local, &thread->htmlc->unit_len_ctx, sizeof(*local));
	if (kept != NULL && kept->root != NULL)
		local->root_style = kept->root;
	return local;
}

/* ---- the rest of what libcss computes (VitaSurf) ---- */
static const char *const sm_break[] = { NULL, "auto", "avoid", "always",
	"left", "right", "page", "column", "avoid-page", "avoid-column" };
static const char *const sm_touch_action[] = { NULL, "auto", "none", "pan-x",
	"pan-y" };
static const char *const sm_mix_blend_mode[] = { NULL, "normal", "multiply",
	"screen", "overlay", "darken", "lighten", "color-dodge", "color-burn",
	"hard-light", "soft-light", "difference", "exclusion", "hue",
	"saturation", "color", "luminosity", "plus-lighter" };

/* one breadth of a grid track as it was declared */
static void sm_breadth(char *buf, size_t len, const css_computed_style *s,
		const css_unit_ctx *uctx, uint8_t type, css_fixed v,
		css_unit u, lwc_string *calc)
{
	char l[80];

	switch (type) {
	case CSS_GRID_TRACK_AUTO:
		snprintf(buf, len, "auto");
		break;
	case CSS_GRID_TRACK_MIN_CONTENT:
		snprintf(buf, len, "min-content");
		break;
	case CSS_GRID_TRACK_MAX_CONTENT:
		snprintf(buf, len, "max-content");
		break;
	case CSS_GRID_TRACK_FR:
		sm_number(l, sizeof(l), v);
		snprintf(buf, len, "%sfr", l);
		break;
	default:
		if (u == CSS_UNIT_CALC && calc != NULL)
			snprintf(l, sizeof(l), "%s", lwc_string_data(calc));
		else
			sm_length(l, sizeof(l), s, uctx, v, u);
		if (type == CSS_GRID_TRACK_FIT_CONTENT)
			snprintf(buf, len, "fit-content(%s)", l);
		else
			snprintf(buf, len, "%s", l);
		break;
	}
}

/* a list of tracks as declared, an auto-repeat as repeat() */
static void sm_tracks(JSContext *ctx, JSValue obj, const char *name,
		const css_computed_style *s, const css_unit_ctx *uctx,
		const css_computed_grid_track *t, const char *none)
{
	char buf[1024], a[96], b[96];
	size_t n = 0;
	int repeat = 0;

	if (t == NULL || (t->min_type == CSS_GRID_TRACK_NONE)) {
		sm_set(ctx, obj, name, none);
		return;
	}
	if (t->flags & CSS_GRID_TRACK_FLAG_SUBGRID) {
		sm_set(ctx, obj, name, "subgrid");
		return;
	}
	for (;; t++) {
		int rep = t->min_type == CSS_GRID_TRACK_NONE ? 0 :
				t->flags & (CSS_GRID_TRACK_FLAG_AUTO_FILL |
					CSS_GRID_TRACK_FLAG_AUTO_FIT);
		uint32_t names[2] = { t->line_name, t->line_name2 };

		if (repeat != 0 && rep == 0 && n < sizeof(buf))
			n += snprintf(buf + n, sizeof(buf) - n, ")");
		if (names[0] != 0 && n < sizeof(buf)) {
			lwc_string *l0 = css_grid_line_name(names[0]);
			lwc_string *l1 = names[1] != 0 ?
					css_grid_line_name(names[1]) : NULL;

			if (l0 != NULL)
				n += snprintf(buf + n, sizeof(buf) - n,
						"%s[%s%s%s]", n > 0 ? " " : "",
						lwc_string_data(l0),
						l1 != NULL ? " " : "",
						l1 != NULL ?
						lwc_string_data(l1) : "");
		}
		if (t->min_type == CSS_GRID_TRACK_NONE || n >= sizeof(buf))
			break;
		if (rep != 0 && repeat == 0 && n < sizeof(buf))
			n += snprintf(buf + n, sizeof(buf) - n, "%srepeat(%s,",
					n > 0 ? " " : "",
					rep & CSS_GRID_TRACK_FLAG_AUTO_FIT ?
					"auto-fit" : "auto-fill");
		repeat = rep;
		sm_breadth(a, sizeof(a), s, uctx, t->min_type, t->min_value,
				t->min_unit, t->min_calc);
		sm_breadth(b, sizeof(b), s, uctx, t->max_type, t->max_value,
				t->max_unit, t->max_calc);
		if (n >= sizeof(buf))
			break;
		/* a flexible track is minmax(auto, Nfr) */
		if (strcmp(a, b) == 0 || (t->min_type == CSS_GRID_TRACK_AUTO &&
				t->max_type == CSS_GRID_TRACK_FR))
			n += snprintf(buf + n, sizeof(buf) - n, "%s%s",
					n > 0 ? " " : "", b);
		else
			n += snprintf(buf + n, sizeof(buf) - n,
					"%sminmax(%s, %s)", n > 0 ? " " : "",
					a, b);
	}
	sm_set(ctx, obj, name, buf);
}

/* the used sizes of a grid's tracks, as a script counts its columns by */
static void sm_used_tracks(JSContext *ctx, JSValue obj, const char *name,
		const css_unit_ctx *uctx, const int *px, int count)
{
	char *buf, num[32];
	size_t n = 0, room;
	int i;

	if (sm_want != NULL && strcmp(sm_want, name) != 0)
		return;
	if (count > 1000)
		count = 1000;
	room = (size_t) count * 24 + 1;
	buf = malloc(room);
	if (buf == NULL)
		return;
	buf[0] = '\0';
	for (i = 0; i < count; i++) {
		sm_number(num, sizeof(num), css_unit_device2css_px(
				INTTOFIX(px[i]), uctx->device_dpi));
		n += (size_t) snprintf(buf + n, room - n, "%s%spx",
				i > 0 ? " " : "", num);
	}
	sm_set(ctx, obj, name, buf);
	free(buf);
}

static void sm_grid_line(JSContext *ctx, JSValue obj, const char *name,
		uint8_t type, int32_t v)
{
	char buf[SM_BUF];

	if (type == CSS_GRID_LINE_SET && v >= CSS_GRID_LINE_NAME_BASE) {
		lwc_string *l = css_grid_line_name(
				(uint32_t) (v - CSS_GRID_LINE_NAME_BASE));

		snprintf(buf, sizeof(buf), "%s",
				l != NULL ? lwc_string_data(l) : "auto");
	} else if (type == CSS_GRID_LINE_SET) {
		snprintf(buf, sizeof(buf), "%d", (int) v);
	} else if (type == CSS_GRID_LINE_SPAN) {
		snprintf(buf, sizeof(buf), "span %d", (int) v);
	} else {
		snprintf(buf, sizeof(buf), "auto");
	}
	sm_set(ctx, obj, name, buf);
}

static void sm_counters(JSContext *ctx, JSValue obj, const char *name,
		const css_computed_counter *c)
{
	char buf[SM_BUF];
	size_t n = 0;

	buf[0] = '\0';
	for (; c != NULL && c->name != NULL && n < sizeof(buf); c++)
		n += (size_t) snprintf(buf + n, sizeof(buf) - n, "%s%s %d",
				n > 0 ? " " : "", lwc_string_data(c->name),
				(int) FIXTOINT(c->value));
	sm_set(ctx, obj, name, buf[0] != '\0' ? buf : "none");
}

static void sm_url(JSContext *ctx, JSValue obj, const char *name,
		lwc_string *url)
{
	size_t len;
	char *buf;

	if (sm_want != NULL && strcmp(sm_want, name) != 0)
		return;
	if (url == NULL) {
		sm_set(ctx, obj, name, "none");
		return;
	}
	/* a gradient is kept as its function's text */
	if (strstr(lwc_string_data(url), "gradient(") != NULL &&
			strncmp(lwc_string_data(url), "data:", 5) != 0) {
		sm_set(ctx, obj, name, lwc_string_data(url));
		return;
	}
	len = lwc_string_length(url) + 8;
	buf = malloc(len);
	if (buf == NULL)
		return;
	snprintf(buf, len, "url(\"%s\")", lwc_string_data(url));
	sm_set(ctx, obj, name, buf);
	free(buf);
}

static void sm_text(JSContext *ctx, JSValue obj, const char *name,
		bool set, lwc_string *text, const char *other)
{
	sm_set(ctx, obj, name, set && text != NULL ? lwc_string_data(text) :
			other);
}

static void sm_rest(JSContext *ctx, JSValue obj, const css_computed_style *s,
		const css_unit_ctx *uctx, const struct box *box)
{
	char buf[SM_BUF], a[48], b[48];
	css_fixed h = 0, v = 0;
	css_unit hu = CSS_UNIT_PX, vu = CSS_UNIT_PX;
	css_color colour = 0, c = 0;
	int32_t i32 = 0;
	lwc_string *str = NULL;
	const css_computed_grid_track *t = NULL;
	const css_computed_counter *cn = NULL;
	uint8_t e;

	css_computed_color(s, &colour);
	e = css_computed_accent_color(s, &c);
	if (e == CSS_ACCENT_COLOR_COLOR || e == CSS_ACCENT_COLOR_CURRENT_COLOR) {
		sm_colour(buf, sizeof(buf), e == CSS_ACCENT_COLOR_COLOR ? c :
				colour);
		sm_set(ctx, obj, "accentColor", buf);
	} else {
		sm_set(ctx, obj, "accentColor", "auto");
	}
	e = css_computed_webkit_text_fill_color(s, &c);
	sm_colour(buf, sizeof(buf), e == CSS_WEBKIT_TEXT_FILL_COLOR_COLOR ? c :
			colour);
	sm_set(ctx, obj, "webkitTextFillColor", buf);
	sm_set(ctx, obj, "backgroundAttachment",
			css_computed_background_attachment(s) ==
			CSS_BACKGROUND_ATTACHMENT_FIXED ? "fixed" : "scroll");
	SM_ENUM("touchAction", sm_touch_action, css_computed_touch_action(s));
	SM_ENUM("mixBlendMode", sm_mix_blend_mode,
			css_computed_mix_blend_mode(s));
	/* page-break-after is another name for the one property, kept apart */
	e = css_computed_break_after(s);
	if (e == CSS_BREAK_AFTER_AUTO) {
		e = css_computed_page_break_after(s);
		e = e == CSS_PAGE_BREAK_AFTER_ALWAYS ? CSS_BREAK_AFTER_PAGE :
				e == CSS_PAGE_BREAK_AFTER_AVOID ?
				CSS_BREAK_AFTER_AVOID : CSS_BREAK_AFTER_AUTO;
	}
	SM_ENUM("breakAfter", sm_break, e);
	e = css_computed_break_before(s);
	if (e == CSS_BREAK_BEFORE_AUTO) {
		e = css_computed_page_break_before(s);
		e = e == CSS_PAGE_BREAK_BEFORE_ALWAYS ? CSS_BREAK_AFTER_PAGE :
				e == CSS_PAGE_BREAK_BEFORE_AVOID ?
				CSS_BREAK_AFTER_AVOID : CSS_BREAK_AFTER_AUTO;
	}
	SM_ENUM("breakBefore", sm_break, e);
	e = css_computed_break_inside(s);
	if (e == CSS_BREAK_INSIDE_AUTO && css_computed_page_break_inside(s) ==
			CSS_PAGE_BREAK_INSIDE_AVOID)
		e = CSS_BREAK_INSIDE_AVOID;
	SM_ENUM("breakInside", sm_break, e);
	sm_number(buf, sizeof(buf), css_computed_zoom(s));
	sm_set(ctx, obj, "zoom", buf);

	/* columns */
	sm_set(ctx, obj, "columnFill", css_computed_column_fill(s) ==
			CSS_COLUMN_FILL_AUTO ? "auto" : "balance");
	sm_set(ctx, obj, "columnSpan", css_computed_column_span(s) ==
			CSS_COLUMN_SPAN_ALL ? "all" : "none");
	sm_len_prop(ctx, obj, "columnWidth", s, uctx, css_computed_column_width,
			CSS_COLUMN_WIDTH_SET, "auto");
	SM_ENUM("columnRuleStyle", sm_border_style,
			css_computed_column_rule_style(s));
	e = css_computed_column_rule_width(s, &h, &hu);
	if (e == CSS_COLUMN_RULE_WIDTH_WIDTH)
		sm_length(buf, sizeof(buf), s, uctx, h, hu);
	else
		snprintf(buf, sizeof(buf), "%s",
				e == CSS_COLUMN_RULE_WIDTH_THIN ? "1px" :
				e == CSS_COLUMN_RULE_WIDTH_THICK ? "5px" :
				"3px");
	sm_set(ctx, obj, "columnRuleWidth", buf);
	e = css_computed_column_rule_color(s, &c);
	sm_colour(buf, sizeof(buf), e == CSS_COLUMN_RULE_COLOR_COLOR ? c :
			colour);
	sm_set(ctx, obj, "columnRuleColor", buf);

	i32 = 2;
	css_computed_orphans(s, &i32);
	snprintf(buf, sizeof(buf), "%d", (int) i32);
	sm_set(ctx, obj, "orphans", buf);
	i32 = 2;
	css_computed_widows(s, &i32);
	snprintf(buf, sizeof(buf), "%d", (int) i32);
	sm_set(ctx, obj, "widows", buf);
	if (css_computed_line_clamp(s, &i32) == CSS_LINE_CLAMP_SET) {
		snprintf(buf, sizeof(buf), "%d", (int) FIXTOINT(i32));
		sm_set(ctx, obj, "webkitLineClamp", buf);
	} else {
		sm_set(ctx, obj, "webkitLineClamp", "none");
	}

	/* clip, whose sides are of the old rect() */
	{
		css_computed_clip_rect r;

		memset(&r, 0, sizeof(r));
		if (css_computed_clip(s, &r) == CSS_CLIP_RECT) {
			const bool autos[4] = { r.top_auto, r.right_auto,
					r.bottom_auto, r.left_auto };
			const css_fixed vs[4] = { r.top, r.right, r.bottom,
					r.left };
			const css_unit us[4] = { r.tunit, r.runit, r.bunit,
					r.lunit };
			size_t n = 0;
			int k;

			for (k = 0; k < 4; k++) {
				if (autos[k])
					snprintf(a, sizeof(a), "auto");
				else
					sm_length(a, sizeof(a), s, uctx, vs[k],
							us[k]);
				n += (size_t) snprintf(buf + n, sizeof(buf) - n,
						"%s%s", k > 0 ? ", " : "rect(",
						a);
			}
			snprintf(buf + n, sizeof(buf) - n, ")");
			sm_set(ctx, obj, "clip", buf);
		} else {
			sm_set(ctx, obj, "clip", "auto");
		}
	}

	/* containers, counters, quotes */
	str = NULL;
	e = css_computed_container_name(s, &str);
	sm_text(ctx, obj, "containerName", str != NULL, str, "none");
	e = css_computed_container_type(s);
	sm_set(ctx, obj, "containerType", e == CSS_CONTAINER_TYPE_SIZE ?
			"size" : e == CSS_CONTAINER_TYPE_INLINE_SIZE ?
			"inline-size" : "normal");
	css_computed_counter_increment(s, &cn);
	sm_counters(ctx, obj, "counterIncrement", cn);
	cn = NULL;
	css_computed_counter_reset(s, &cn);
	sm_counters(ctx, obj, "counterReset", cn);
	cn = NULL;
	css_computed_counter_set(s, &cn);
	sm_counters(ctx, obj, "counterSet", cn);
	str = NULL;
	css_computed_list_style_image(s, &str);
	sm_url(ctx, obj, "listStyleImage", str);

	/* masks and border images */
	str = NULL;
	css_computed_mask_image(s, &str);
	sm_url(ctx, obj, "maskImage", str);
	e = css_computed_mask_size(s, &h, &hu, &v, &vu);
	if (e == CSS_MASK_SIZE_SET) {
		if (h == 0)
			snprintf(a, sizeof(a), "auto");
		else
			sm_length(a, sizeof(a), s, uctx, h, hu);
		sm_length(b, sizeof(b), s, uctx, v, vu);
		if (v == 0)
			snprintf(buf, sizeof(buf), "%s", a);
		else
			snprintf(buf, sizeof(buf), "%s %s", a, b);
		sm_set(ctx, obj, "maskSize", buf);
	} else {
		sm_set(ctx, obj, "maskSize", e == CSS_MASK_SIZE_COVER ?
				"cover" : e == CSS_MASK_SIZE_CONTAIN ?
				"contain" : "auto");
	}
	h = v = 0;
	hu = vu = CSS_UNIT_PCT;
	if (css_computed_mask_position(s, &h, &hu, &v, &vu) ==
			CSS_MASK_POSITION_SET) {
		sm_length(a, sizeof(a), s, uctx, h, hu);
		sm_length(b, sizeof(b), s, uctx, v, vu);
		snprintf(buf, sizeof(buf), "%s %s", a, b);
		sm_set(ctx, obj, "maskPosition", buf);
	} else {
		sm_set(ctx, obj, "maskPosition", "0% 0%");
	}
	str = NULL;
	css_computed_border_image_source(s, &str);
	sm_url(ctx, obj, "borderImageSource", str);
	str = NULL;
	css_computed_border_image_slice(s, &str);
	sm_text(ctx, obj, "borderImageSlice", str != NULL, str, "100%");
	str = NULL;
	css_computed_border_image_width(s, &str);
	sm_text(ctx, obj, "borderImageWidth", str != NULL, str, "1");
	str = NULL;
	css_computed_border_image_outset(s, &str);
	sm_text(ctx, obj, "borderImageOutset", str != NULL, str, "0");
	sm_set(ctx, obj, "borderImageRepeat", "stretch");
	str = NULL;
	e = css_computed_stroke_dasharray(s, &str);
	sm_text(ctx, obj, "strokeDasharray", e == CSS_STROKE_DASHARRAY_SET,
			str, "none");
	str = NULL;
	e = css_computed_position_try(s, &str);
	sm_text(ctx, obj, "positionTryFallbacks", e == CSS_POSITION_TRY_SET,
			str, "none");

	/* the point a transform is about, in pixels once there is a box */
	h = v = INTTOFIX(50);
	hu = vu = CSS_UNIT_PCT;
	css_computed_transform_origin(s, &h, &hu, &v, &vu);
	if (box != NULL && box->width >= 0 && box->height >= 0) {
		int w = box->border[LEFT].width + box->padding[LEFT] +
				box->width + box->padding[RIGHT] +
				box->border[RIGHT].width;
		int hh = box->border[TOP].width + box->padding[TOP] +
				box->height + box->padding[BOTTOM] +
				box->border[BOTTOM].width;

		if (hu == CSS_UNIT_PCT) {
			h = css_unit_device2css_px((css_fixed) ((int64_t) h *
					w / 100), uctx->device_dpi);
			hu = CSS_UNIT_PX;
		}
		if (vu == CSS_UNIT_PCT) {
			v = css_unit_device2css_px((css_fixed) ((int64_t) v *
					hh / 100), uctx->device_dpi);
			vu = CSS_UNIT_PX;
		}
	}
	sm_length(a, sizeof(a), s, uctx, h, hu);
	sm_length(b, sizeof(b), s, uctx, v, vu);
	snprintf(buf, sizeof(buf), "%s %s", a, b);
	sm_set(ctx, obj, "transformOrigin", buf);

	/* grids: a grid that is laid out gives its tracks' used sizes */
	if (box != NULL && box->grid_used != NULL &&
			(css_computed_display_static(s) == CSS_DISPLAY_GRID ||
			 css_computed_display_static(s) ==
				CSS_DISPLAY_INLINE_GRID)) {
		sm_used_tracks(ctx, obj, "gridTemplateColumns", uctx,
				box->grid_used + 2, box->grid_used[0]);
		sm_used_tracks(ctx, obj, "gridTemplateRows", uctx,
				box->grid_used + 2 + box->grid_used[0],
				box->grid_used[1]);
	} else {
		css_computed_grid_template_columns(s, &t);
		sm_tracks(ctx, obj, "gridTemplateColumns", s, uctx, t, "none");
		t = NULL;
		css_computed_grid_template_rows(s, &t);
		sm_tracks(ctx, obj, "gridTemplateRows", s, uctx, t, "none");
	}
	t = NULL;
	css_computed_grid_auto_columns(s, &t);
	sm_tracks(ctx, obj, "gridAutoColumns", s, uctx, t, "auto");
	t = NULL;
	css_computed_grid_auto_rows(s, &t);
	sm_tracks(ctx, obj, "gridAutoRows", s, uctx, t, "auto");
	str = NULL;
	e = css_computed_grid_template_areas(s, &str);
	sm_text(ctx, obj, "gridTemplateAreas",
			e == CSS_GRID_TEMPLATE_AREAS_SET, str, "none");
	e = css_computed_grid_column_start(s, &i32);
	sm_grid_line(ctx, obj, "gridColumnStart", e, i32);
	e = css_computed_grid_column_end(s, &i32);
	sm_grid_line(ctx, obj, "gridColumnEnd", e, i32);
	e = css_computed_grid_row_start(s, &i32);
	sm_grid_line(ctx, obj, "gridRowStart", e, i32);
	e = css_computed_grid_row_end(s, &i32);
	sm_grid_line(ctx, obj, "gridRowEnd", e, i32);
}

/* the property a camel-cased name is, as a sheet writes it */
static size_t sm_dashed(const char *name, char *out, size_t size)
{
	size_t n = 0;

	if (strncmp(name, "webkit", 6) == 0 && n + 1 < size)
		out[n++] = '-';
	for (; *name != '\0' && n + 2 < size; name++) {
		if (*name >= 'A' && *name <= 'Z') {
			out[n++] = '-';
			out[n++] = (char) (*name - 'A' + 'a');
		} else {
			out[n++] = *name;
		}
	}
	out[n] = '\0';
	return n;
}

static JSValue win_vita_style_more(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct box *box;
	const css_computed_style *s;
	const css_unit_ctx *uctx;
	JSValue obj;
	char buf[SM_BUF];
	css_fixed v = 0, fs_px;
	css_unit u = CSS_UNIT_PX;
	css_color c = 0, colour = 0;
	int32_t i32 = 0;
	uint8_t t;
	const css_select_results *owned = NULL;
	css_unit_ctx local_uctx;
	const char *want = NULL;

	(void)this_val;
	if (argc < 1 || thread == NULL || thread->htmlc == NULL)
		return JS_NULL;
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL)
		return JS_NULL;
	box = layout_current(thread) ? box_for_node(node) : NULL;
	if (box != NULL && box->style != NULL && !style_stale(thread)) {
		s = box->style;
	} else {
		/* no box yet, or none at all, or the document has changed
		 * since it was styled: select it (VitaSurf) */
		box = NULL;
		owned = select_without_box(thread, node);
		if (owned == NULL)
			return JS_NULL;
		s = owned->styles[CSS_PSEUDO_ELEMENT_NONE];
	}
	if (argc > 1 && JS_IsString(argv[1])) {
		const char *p = JS_ToCString(ctx, argv[1]);
		int which = -1;

		if (p != NULL) {
			const char *q = p;

			while (*q == ':')
				q++;
			if (*q == '\0')
				which = CSS_PSEUDO_ELEMENT_NONE;
			else if (strcasecmp(q, "before") == 0)
				which = CSS_PSEUDO_ELEMENT_BEFORE;
			else if (strcasecmp(q, "after") == 0)
				which = CSS_PSEUDO_ELEMENT_AFTER;
			else if (strcasecmp(q, "marker") == 0)
				which = CSS_PSEUDO_ELEMENT_MARKER;
			else if (strcasecmp(q, "first-line") == 0)
				which = CSS_PSEUDO_ELEMENT_FIRST_LINE;
			else if (strcasecmp(q, "first-letter") == 0)
				which = CSS_PSEUDO_ELEMENT_FIRST_LETTER;
			else if (strcasecmp(q, "placeholder") == 0)
				which = CSS_PSEUDO_ELEMENT_PLACEHOLDER;
			JS_FreeCString(ctx, p);
		}
		if (which < 0) {
			return JS_NULL;
		}
		if (which != CSS_PSEUDO_ELEMENT_NONE) {
			const css_select_results *r = box != NULL ?
					box->styles : owned;

			/* a ::before or ::after with no content is left out
			 * of what boxes are built from, and selected here
			 * with the rest (VitaSurf) */
			if (r != NULL && r == (box != NULL ? box->styles :
					NULL) && r->styles[which] == NULL &&
					(which == CSS_PSEUDO_ELEMENT_BEFORE ||
					 which == CSS_PSEUDO_ELEMENT_AFTER)) {
				owned = select_without_box(thread, node);
				r = owned;
			}
			if (r == NULL || r->styles[which] == NULL) {
				return JS_NULL;
			}
			s = r->styles[which];
		}
	}
	uctx = owned != NULL ? fresh_uctx(thread, node, &local_uctx) :
			&thread->htmlc->unit_len_ctx;
	if (argc > 2 && JS_IsString(argv[2])) {
		want = JS_ToCString(ctx, argv[2]);
	}
	if (want != NULL) {
		sm_want = want;
		sm_got = JS_UNDEFINED;
		obj = JS_UNDEFINED;
	} else {
		obj = JS_NewObject(ctx);
	}

	/* the font, which em and line-height resolve against */
	css_computed_font_size(s, &v, &u);
	fs_px = css_unit_len2css_px(s, uctx, v, u);
	sm_number(buf, sizeof(buf), fs_px);
	strncat(buf, "px", sizeof(buf) - strlen(buf) - 1);
	sm_set(ctx, obj, "fontSize", buf);
	SM_ENUM("fontStyle", sm_font_style, css_computed_font_style(s));
	SM_ENUM("fontVariant", sm_font_variant, css_computed_font_variant(s));
	SM_ENUM("fontWeight", sm_font_weight, css_computed_font_weight(s));
	{
		lwc_string **names = NULL;
		size_t n = 0;

		t = css_computed_font_family(s, &names);
		buf[0] = '\0';
		for (; names != NULL && *names != NULL; names++) {
			const char *d = lwc_string_data(*names);
			bool q = strchr(d, ' ') != NULL;

			n = strlen(buf);
			snprintf(buf + n, sizeof(buf) - n, "%s%s%s%s",
					n > 0 ? ", " : "", q ? "\"" : "", d,
					q ? "\"" : "");
		}
		if (t == CSS_FONT_FAMILY_SERIF || t == CSS_FONT_FAMILY_SANS_SERIF ||
				t == CSS_FONT_FAMILY_CURSIVE ||
				t == CSS_FONT_FAMILY_FANTASY ||
				t == CSS_FONT_FAMILY_MONOSPACE) {
			const char *g = t == CSS_FONT_FAMILY_SERIF ? "serif" :
				t == CSS_FONT_FAMILY_SANS_SERIF ? "sans-serif" :
				t == CSS_FONT_FAMILY_CURSIVE ? "cursive" :
				t == CSS_FONT_FAMILY_FANTASY ? "fantasy" :
				"monospace";

			n = strlen(buf);
			snprintf(buf + n, sizeof(buf) - n, "%s%s",
					n > 0 ? ", " : "", g);
		}
		if (buf[0] != '\0')
			sm_set(ctx, obj, "fontFamily", buf);
	}
	t = css_computed_line_height(s, &v, &u);
	if (t == CSS_LINE_HEIGHT_NUMBER) {
		sm_number(buf, sizeof(buf), FMUL(v, fs_px));
		strncat(buf, "px", sizeof(buf) - strlen(buf) - 1);
		sm_set(ctx, obj, "lineHeight", buf);
	} else if (t == CSS_LINE_HEIGHT_DIMENSION) {
		if (u == CSS_UNIT_PCT) {
			sm_number(buf, sizeof(buf),
					FDIV(FMUL(v, fs_px), INTTOFIX(100)));
			strncat(buf, "px", sizeof(buf) - strlen(buf) - 1);
		} else {
			sm_length(buf, sizeof(buf), s, uctx, v, u);
		}
		sm_set(ctx, obj, "lineHeight", buf);
	} else {
		sm_set(ctx, obj, "lineHeight", "normal");
	}

	/* where the box is and how it lays out */
	SM_ENUM("display", sm_display, css_computed_display_static(s));
	SM_ENUM("position", sm_position, css_computed_position(s));
	SM_ENUM("float", sm_float, css_computed_float(s));
	SM_ENUM("cssFloat", sm_float, css_computed_float(s));
	SM_ENUM("clear", sm_clear, css_computed_clear(s));
	SM_ENUM("visibility", sm_visibility, css_computed_visibility(s));
	SM_ENUM("overflowX", sm_overflow, css_computed_overflow_x(s));
	SM_ENUM("overflowY", sm_overflow, css_computed_overflow_y(s));
	if (css_computed_overflow_x(s) == css_computed_overflow_y(s)) {
		SM_ENUM("overflow", sm_overflow, css_computed_overflow_x(s));
	} else {
		unsigned ox = css_computed_overflow_x(s);
		unsigned oy = css_computed_overflow_y(s);

		if (ox < 6 && oy < 6 && sm_overflow[ox] != NULL &&
				sm_overflow[oy] != NULL) {
			snprintf(buf, sizeof(buf), "%s %s", sm_overflow[ox],
					sm_overflow[oy]);
			sm_set(ctx, obj, "overflow", buf);
		}
	}
	if (css_computed_z_index(s, &i32) == CSS_Z_INDEX_SET) {
		/* libcss keeps the integer in fixed point */
		snprintf(buf, sizeof(buf), "%d", (int) FIXTOINT(i32));
		sm_set(ctx, obj, "zIndex", buf);
	} else {
		sm_set(ctx, obj, "zIndex", "auto");
	}
	/* animations and transitions (VitaSurf): the first animation of a
	 * list is the one kept */
	{
		lwc_string *an = NULL, *tt = NULL;
		css_fixed t = 0;
		char ts[32];

		if (css_computed_animation_name(s, &an) ==
				CSS_ANIMATION_NAME_SET && an != NULL)
			sm_set(ctx, obj, "animationName", lwc_string_data(an));
		else
			sm_set(ctx, obj, "animationName", "none");
		if (css_computed_animation_duration(s, &t) !=
				CSS_ANIMATION_DURATION_SET)
			t = 0;
		sm_secs(ts, sizeof(ts) - 1, FIXTOINT(t + (1 << 9)));
		snprintf(buf, sizeof(buf), "%ss", ts);
		sm_set(ctx, obj, "animationDuration", buf);
		if (css_computed_animation_delay(s, &t) !=
				CSS_ANIMATION_DELAY_SET)
			t = 0;
		sm_secs(ts, sizeof(ts) - 1, t < 0 ? -FIXTOINT(-t + (1 << 9)) :
				FIXTOINT(t + (1 << 9)));
		snprintf(buf, sizeof(buf), "%ss", ts);
		sm_set(ctx, obj, "animationDelay", buf);
		t = INTTOFIX(1);
		if (css_computed_animation_iteration_count(s, &t) ==
				CSS_ANIMATION_ITERATION_COUNT_INFINITE) {
			sm_set(ctx, obj, "animationIterationCount",
					"infinite");
		} else {
			sm_number(buf, sizeof(buf), t);
			sm_set(ctx, obj, "animationIterationCount", buf);
		}
		SM_ENUM("animationDirection", sm_animation_direction,
				css_computed_animation_direction(s));
		SM_ENUM("animationFillMode", sm_animation_fill_mode,
				css_computed_animation_fill_mode(s));
		tt = NULL;
		if (css_computed_animation_timing_function(s, &tt) !=
				CSS_ANIMATION_TIMING_FUNCTION_SET)
			tt = NULL;
		sm_motion_list(buf, sizeof(buf), tt, ';', false, "ease");
		sm_set(ctx, obj, "animationTimingFunction", buf);
		tt = NULL;
		if (css_computed_transition_property(s, &tt) ==
				CSS_TRANSITION_PROPERTY_NONE)
			sm_set(ctx, obj, "transitionProperty", "none");
		else {
			sm_motion_list(buf, sizeof(buf), tt, ',', false,
					"all");
			sm_set(ctx, obj, "transitionProperty", buf);
		}
		tt = NULL;
		if (css_computed_transition_duration(s, &tt) !=
				CSS_TRANSITION_DURATION_SET)
			tt = NULL;
		sm_motion_list(buf, sizeof(buf), tt, ',', true, "0s");
		sm_set(ctx, obj, "transitionDuration", buf);
		tt = NULL;
		if (css_computed_transition_delay(s, &tt) !=
				CSS_TRANSITION_DELAY_SET)
			tt = NULL;
		sm_motion_list(buf, sizeof(buf), tt, ',', true, "0s");
		sm_set(ctx, obj, "transitionDelay", buf);
		tt = NULL;
		if (css_computed_transition_timing_function(s, &tt) !=
				CSS_TRANSITION_TIMING_FUNCTION_SET)
			tt = NULL;
		sm_motion_list(buf, sizeof(buf), tt, ';', false, "ease");
		sm_set(ctx, obj, "transitionTimingFunction", buf);
	}
	v = INTTOFIX(1);
	if (css_computed_opacity(s, &v) == CSS_OPACITY_SET) {
		sm_number(buf, sizeof(buf), v);
		sm_set(ctx, obj, "opacity", buf);
	}
	sm_len_prop(ctx, obj, "top", s, uctx, css_computed_top,
			CSS_TOP_SET, "auto");
	sm_len_prop(ctx, obj, "right", s, uctx, css_computed_right,
			CSS_RIGHT_SET, "auto");
	sm_len_prop(ctx, obj, "bottom", s, uctx, css_computed_bottom,
			CSS_BOTTOM_SET, "auto");
	sm_len_prop(ctx, obj, "left", s, uctx, css_computed_left,
			CSS_LEFT_SET, "auto");
	/*
	 * width and height when there is no up to date box to measure
	 * (VitaSurf): no box at all, or one from before the style changed.
	 * A length is its own answer, in px; a percentage or auto needs
	 * layout, and the prelude answers from the box or with auto.
	 */
	if (box == NULL) {
		css_fixed lv = 0;
		css_unit lu = CSS_UNIT_PX;

		if (css_computed_width(s, &lv, &lu) == CSS_WIDTH_SET &&
		    lu != CSS_UNIT_PCT && lu != CSS_UNIT_CALC) {
			sm_length(buf, sizeof(buf), s, uctx, lv, lu);
			sm_set(ctx, obj, "width", buf);
		}
		lv = 0;
		lu = CSS_UNIT_PX;
		if (css_computed_height(s, &lv, &lu) == CSS_HEIGHT_SET &&
		    lu != CSS_UNIT_PCT && lu != CSS_UNIT_CALC) {
			sm_length(buf, sizeof(buf), s, uctx, lv, lu);
			sm_set(ctx, obj, "height", buf);
		}
	}
	sm_len_prop(ctx, obj, "minWidth", s, uctx, css_computed_min_width,
			CSS_MIN_WIDTH_SET, "auto");
	sm_len_prop(ctx, obj, "minHeight", s, uctx, css_computed_min_height,
			CSS_MIN_HEIGHT_SET, "auto");
	sm_len_prop(ctx, obj, "maxWidth", s, uctx, css_computed_max_width,
			CSS_MAX_WIDTH_SET, "none");
	sm_len_prop(ctx, obj, "maxHeight", s, uctx, css_computed_max_height,
			CSS_MAX_HEIGHT_SET, "none");
	SM_ENUM("boxSizing", sm_box_sizing, css_computed_box_sizing(s));

	/* flex */
	SM_ENUM("flexDirection", sm_flex_direction,
			css_computed_flex_direction(s));
	SM_ENUM("flexWrap", sm_flex_wrap, css_computed_flex_wrap(s));
	SM_ENUM("justifyContent", sm_justify_content,
			css_computed_justify_content(s));
	SM_ENUM("alignItems", sm_align_items, css_computed_align_items(s));
	SM_ENUM("alignSelf", sm_align_items, css_computed_align_self(s));
	SM_ENUM("justifySelf", sm_align_items, css_computed_justify_self(s));
	SM_ENUM("gridAutoFlow", sm_grid_auto_flow,
			css_computed_grid_auto_flow(s));
	SM_ENUM("alignContent", sm_align_content,
			css_computed_align_content(s));
	v = 0;
	css_computed_flex_grow(s, &v);
	sm_number(buf, sizeof(buf), v);
	sm_set(ctx, obj, "flexGrow", buf);
	v = INTTOFIX(1);
	css_computed_flex_shrink(s, &v);
	sm_number(buf, sizeof(buf), v);
	sm_set(ctx, obj, "flexShrink", buf);
	t = css_computed_flex_basis(s, &v, &u);
	if (t == CSS_FLEX_BASIS_SET) {
		sm_length(buf, sizeof(buf), s, uctx, v, u);
		sm_set(ctx, obj, "flexBasis", buf);
	} else {
		sm_set(ctx, obj, "flexBasis", t == CSS_FLEX_BASIS_CONTENT ?
				"content" : "auto");
	}
	i32 = 0;
	css_computed_order(s, &i32);
	snprintf(buf, sizeof(buf), "%d", (int) i32);
	sm_set(ctx, obj, "order", buf);
	sm_len_prop(ctx, obj, "rowGap", s, uctx, css_computed_row_gap,
			CSS_ROW_GAP_SET, "normal");
	sm_len_prop(ctx, obj, "columnGap", s, uctx, css_computed_column_gap,
			CSS_COLUMN_GAP_SET, "normal");
	SM_ENUM("justifyItems", sm_justify_items, css_computed_justify_items(s));
	/* gap shorthand: row then column, one value when they are the same */
	{
		css_fixed rg = 0, cg = 0;
		css_unit ru = CSS_UNIT_PX, cu = CSS_UNIT_PX;
		char rb[32], cb[32];

		if (css_computed_row_gap(s, &rg, &ru) == CSS_ROW_GAP_SET)
			sm_length(rb, sizeof(rb), s, uctx, rg, ru);
		else
			strcpy(rb, "normal");
		if (css_computed_column_gap(s, &cg, &cu) == CSS_COLUMN_GAP_SET)
			sm_length(cb, sizeof(cb), s, uctx, cg, cu);
		else
			strcpy(cb, "normal");
		if (strcmp(rb, cb) == 0)
			sm_set(ctx, obj, "gap", rb);
		else {
			snprintf(buf, sizeof(buf), "%s %s", rb, cb);
			sm_set(ctx, obj, "gap", buf);
		}
	}
	/* place-* shorthands: align then justify, one word when both match */
	{
		const char *ai, *ji, *ac, *jc, *as, *js;

		ai = sm_val(sm_align_items, sizeof(sm_align_items) /
			sizeof(sm_align_items[0]), css_computed_align_items(s));
		ji = sm_val(sm_justify_items, sizeof(sm_justify_items) /
			sizeof(sm_justify_items[0]), css_computed_justify_items(s));
		ac = sm_val(sm_align_content, sizeof(sm_align_content) /
			sizeof(sm_align_content[0]), css_computed_align_content(s));
		jc = sm_val(sm_justify_content, sizeof(sm_justify_content) /
			sizeof(sm_justify_content[0]),
			css_computed_justify_content(s));
		as = sm_val(sm_align_items, sizeof(sm_align_items) /
			sizeof(sm_align_items[0]), css_computed_align_self(s));
		js = sm_val(sm_align_items, sizeof(sm_align_items) /
			sizeof(sm_align_items[0]), css_computed_justify_self(s));
		sm_pair(ctx, obj, "placeItems", ai, ji);
		sm_pair(ctx, obj, "placeContent", ac, jc);
		sm_pair(ctx, obj, "placeSelf", as, js);
	}
	/* transform: the 2D matrix() Chrome reports, identity's "none" apart */
	{
		css_fixed hl = 0, vl = 0;
		css_unit hu = CSS_UNIT_PX, vu = CSS_UNIT_PX;

		if (css_computed_transform(s, &hl, &hu, &vl, &vu) ==
				CSS_TRANSFORM_SET) {
			css_fixed a = INTTOFIX(1), b = 0, cc = 0, d = INTTOFIX(1);
			char ab[32], bb[32], cbf[32], db[32], txb[32], tyb[32];
			css_fixed tx, ty;

			css_computed_transform_matrix(s, &a, &b, &cc, &d);
			tx = (hu == CSS_UNIT_PCT) ? (box != NULL ?
				FDIV(FMUL(hl, INTTOFIX(box->width)), INTTOFIX(100))
				: 0) : css_unit_len2css_px(s, uctx, hl, hu);
			ty = (vu == CSS_UNIT_PCT) ? (box != NULL ?
				FDIV(FMUL(vl, INTTOFIX(box->height)), INTTOFIX(100))
				: 0) : css_unit_len2css_px(s, uctx, vl, vu);
			sm_number(ab, sizeof(ab), a);
			sm_number(bb, sizeof(bb), b);
			sm_number(cbf, sizeof(cbf), cc);
			sm_number(db, sizeof(db), d);
			sm_number(txb, sizeof(txb), tx);
			sm_number(tyb, sizeof(tyb), ty);
			snprintf(buf, sizeof(buf),
				"matrix(%s, %s, %s, %s, %s, %s)",
				ab, bb, cbf, db, txb, tyb);
			sm_set(ctx, obj, "transform", buf);
		} else {
			sm_set(ctx, obj, "transform", "none");
		}
	}
	/* aspect-ratio: "W / H", or auto */
	{
		css_fixed arw = 0, arh = 0;
		uint8_t ar = css_computed_aspect_ratio(s, &arw, &arh);

		if (ar == CSS_ASPECT_RATIO_SET && arh != 0) {
			char wb[32], hb[32];

			sm_number(wb, sizeof(wb), arw);
			sm_number(hb, sizeof(hb), arh);
			snprintf(buf, sizeof(buf), "%s / %s", wb, hb);
			sm_set(ctx, obj, "aspectRatio", buf);
		} else {
			sm_set(ctx, obj, "aspectRatio", "auto");
		}
	}
	/* background-size */
	{
		css_fixed bw = 0, bh = 0;
		css_unit bwu = CSS_UNIT_PX, bhu = CSS_UNIT_PX;
		uint8_t bs2 = css_computed_background_size(s, &bw, &bwu,
				&bh, &bhu);

		if (bs2 == CSS_BACKGROUND_SIZE_COVER)
			sm_set(ctx, obj, "backgroundSize", "cover");
		else if (bs2 == CSS_BACKGROUND_SIZE_CONTAIN)
			sm_set(ctx, obj, "backgroundSize", "contain");
		else if (bs2 == CSS_BACKGROUND_SIZE_SET) {
			char wb[32], hb[32];

			/* libcss encodes a per-axis auto as a length of 0 */
			if (bw == 0)
				strcpy(wb, "auto");
			else
				sm_length(wb, sizeof(wb), s, uctx, bw, bwu);
			if (bh == 0)
				strcpy(hb, "auto");
			else
				sm_length(hb, sizeof(hb), s, uctx, bh, bhu);
			/* Chrome drops a trailing auto */
			if (strcmp(hb, "auto") == 0)
				sm_set(ctx, obj, "backgroundSize", wb);
			else {
				snprintf(buf, sizeof(buf), "%s %s", wb, hb);
				sm_set(ctx, obj, "backgroundSize", buf);
			}
		} else {
			sm_set(ctx, obj, "backgroundSize", "auto");
		}
	}
	/* box-shadow (the first shadow libcss keeps): colour x y blur spread */
	{
		css_fixed x = 0, y = 0, blur = 0, spread = 0;
		css_unit xu = CSS_UNIT_PX, yu = CSS_UNIT_PX, blu = CSS_UNIT_PX,
			spu = CSS_UNIT_PX;
		css_color sc = 0;
		uint8_t sh = css_computed_box_shadow(s, &x, &xu, &y, &yu,
				&blur, &blu, &spread, &spu, &sc);

		if (sh == CSS_BOX_SHADOW_SET || sh == CSS_BOX_SHADOW_INSET) {
			char cbuf[48], xb[32], yb[32], bb2[32], sb[32];

			/* currentColor is kept as a sentinel */
			if (sc == 0x00000001)
				css_computed_color(s, &sc);
			sm_colour(cbuf, sizeof(cbuf), sc);
			sm_length(xb, sizeof(xb), s, uctx, x, xu);
			sm_length(yb, sizeof(yb), s, uctx, y, yu);
			sm_length(bb2, sizeof(bb2), s, uctx, blur, blu);
			sm_length(sb, sizeof(sb), s, uctx, spread, spu);
			snprintf(buf, sizeof(buf), "%s %s %s %s %s%s", cbuf, xb,
					yb, bb2, sb, sh == CSS_BOX_SHADOW_INSET ?
					" inset" : "");
			sm_set(ctx, obj, "boxShadow", buf);
		} else {
			sm_set(ctx, obj, "boxShadow", "none");
		}
	}
	/* filter / backdrop-filter: libcss folds a filter list into an
	 * internal spec (see html_paint_filter_parse); blur() and
	 * drop-shadow() can be recovered, a colour-matrix filter
	 * (brightness, contrast and the like) cannot and reads none */
	{
		lwc_string *fs = NULL;

		if (css_computed_filter(s, &fs) == CSS_FILTER_SET && fs != NULL)
			sm_filter(buf, sizeof(buf), lwc_string_data(fs));
		else
			strcpy(buf, "none");
		sm_set(ctx, obj, "filter", buf);
		fs = NULL;
		if (css_computed_backdrop_filter(s, &fs) ==
				CSS_BACKDROP_FILTER_SET && fs != NULL)
			sm_filter(buf, sizeof(buf), lwc_string_data(fs));
		else
			strcpy(buf, "none");
		sm_set(ctx, obj, "backdropFilter", buf);
	}
	/* clip-path: the inset() form Chrome reports, else none */
	{
		css_fixed ct = 0, cr = 0, cbm = 0, cl = 0;
		css_unit ctu = CSS_UNIT_PX, cru = CSS_UNIT_PX, cbu = CSS_UNIT_PX,
			clu = CSS_UNIT_PX;
		uint8_t cp = css_computed_clip_path(s, &ct, &ctu, &cr, &cru,
				&cbm, &cbu, &cl, &clu);

		if (cp == CSS_CLIP_PATH_INSET) {
			char tb[32], rb2[32], bb3[32], lb[32];

			sm_length(tb, sizeof(tb), s, uctx, ct, ctu);
			sm_length(rb2, sizeof(rb2), s, uctx, cr, cru);
			sm_length(bb3, sizeof(bb3), s, uctx, cbm, cbu);
			sm_length(lb, sizeof(lb), s, uctx, cl, clu);
			if (strcmp(tb, rb2) == 0 && strcmp(tb, bb3) == 0 &&
					strcmp(tb, lb) == 0)
				snprintf(buf, sizeof(buf), "inset(%s)", tb);
			else if (strcmp(tb, bb3) == 0 && strcmp(rb2, lb) == 0)
				snprintf(buf, sizeof(buf), "inset(%s %s)",
						tb, rb2);
			else
				snprintf(buf, sizeof(buf), "inset(%s %s %s %s)",
						tb, rb2, bb3, lb);
			sm_set(ctx, obj, "clipPath", buf);
		} else {
			sm_set(ctx, obj, "clipPath", "none");
		}
	}
	/* column-count */
	{
		int32_t cc = 0;

		if (css_computed_column_count(s, &cc) == CSS_COLUMN_COUNT_SET) {
			snprintf(buf, sizeof(buf), "%d", (int) cc);
			sm_set(ctx, obj, "columnCount", buf);
		} else {
			sm_set(ctx, obj, "columnCount", "auto");
		}
	}
	/* text-shadow: colour x y blur, as Chrome writes it */
	{
		css_fixed tx = 0, ty = 0, tbl = 0;
		css_unit txu = CSS_UNIT_PX, tyu = CSS_UNIT_PX, tbu = CSS_UNIT_PX;
		css_color tc = 0;

		if (css_computed_text_shadow(s, &tx, &txu, &ty, &tyu, &tbl,
				&tbu, &tc) == CSS_TEXT_SHADOW_SET) {
			char cbuf[48], xb[32], yb[32], blb[32];

			if (tc == 0x00000001)
				css_computed_color(s, &tc);
			sm_colour(cbuf, sizeof(cbuf), tc);
			sm_length(xb, sizeof(xb), s, uctx, tx, txu);
			sm_length(yb, sizeof(yb), s, uctx, ty, tyu);
			sm_length(blb, sizeof(blb), s, uctx, tbl, tbu);
			snprintf(buf, sizeof(buf), "%s %s %s %s", cbuf, xb, yb,
					blb);
			sm_set(ctx, obj, "textShadow", buf);
		} else {
			sm_set(ctx, obj, "textShadow", "none");
		}
	}

	/* text */
	SM_ENUM("textAlign", sm_text_align, css_computed_text_align(s));
	SM_ENUM("whiteSpace", sm_white_space, css_computed_white_space(s));
	SM_ENUM("textTransform", sm_text_transform,
			css_computed_text_transform(s));
	SM_ENUM("direction", sm_direction, css_computed_direction(s));
	SM_ENUM("unicodeBidi", sm_unicode_bidi, css_computed_unicode_bidi(s));
	SM_ENUM("writingMode", sm_writing_mode, css_computed_writing_mode(s));
	SM_ENUM("textOverflow", sm_text_overflow,
			css_computed_text_overflow(s));
	SM_ENUM("wordBreak", sm_word_break, css_computed_word_break(s));
	SM_ENUM("overflowWrap", sm_overflow_wrap,
			css_computed_overflow_wrap(s));
	SM_ENUM("wordWrap", sm_overflow_wrap, css_computed_overflow_wrap(s));
	sm_len_prop(ctx, obj, "letterSpacing", s, uctx,
			css_computed_letter_spacing, CSS_LETTER_SPACING_SET,
			"normal");
	sm_len_prop(ctx, obj, "wordSpacing", s, uctx,
			css_computed_word_spacing, CSS_WORD_SPACING_SET, "0px");
	{
		/* the length, then its hanging and each-line */
		uint8_t mode = css_computed_text_indent_mode(s);
		size_t n;

		if (css_computed_text_indent(s, &v, &u) ==
				CSS_TEXT_INDENT_SET)
			sm_length(buf, sizeof(buf), s, uctx, v, u);
		else
			snprintf(buf, sizeof(buf), "0px");
		n = strlen(buf);
		snprintf(buf + n, sizeof(buf) - n, "%s%s",
				(mode & CSS_TEXT_INDENT_HANGING) ?
				" hanging" : "",
				(mode & CSS_TEXT_INDENT_EACH_LINE) ?
				" each-line" : "");
		sm_set(ctx, obj, "textIndent", buf);
	}
	t = css_computed_vertical_align(s, &v, &u);
	if (t == CSS_VERTICAL_ALIGN_SET) {
		sm_length(buf, sizeof(buf), s, uctx, v, u);
		sm_set(ctx, obj, "verticalAlign", buf);
	} else {
		SM_ENUM("verticalAlign", sm_vertical_align, t);
	}
	colour = 0;
	css_computed_color(s, &colour);
	sm_colour(buf, sizeof(buf), colour);
	sm_set(ctx, obj, "color", buf);
	{
		uint8_t d = css_computed_text_decoration(s);
		char line[64];

		line[0] = '\0';
		if (d & CSS_TEXT_DECORATION_UNDERLINE)
			strcat(line, "underline");
		if (d & CSS_TEXT_DECORATION_OVERLINE)
			strcat(line, line[0] ? " overline" : "overline");
		if (d & CSS_TEXT_DECORATION_LINE_THROUGH)
			strcat(line, line[0] ? " line-through" :
					"line-through");
		uint8_t dstyle = css_computed_text_decoration_style(s);
		const char *dstr = (dstyle >= 1 &&
			dstyle < sizeof(sm_text_decoration_style) /
				sizeof(sm_text_decoration_style[0])) ?
			sm_text_decoration_style[dstyle] : "solid";
		css_color dc = colour;
		char dcbuf[48];

		if (line[0] == '\0')
			strcpy(line, "none");
		sm_set(ctx, obj, "textDecorationLine", line);
		SM_ENUM("textDecorationStyle", sm_text_decoration_style,
				dstyle);
		if (css_computed_text_decoration_color(s, &dc) !=
				CSS_TEXT_DECORATION_COLOR_COLOR)
			dc = colour;
		sm_colour(dcbuf, sizeof(dcbuf), dc);
		/* Chrome writes the shorthand line, style then colour */
		snprintf(buf, sizeof(buf), "%s %s %s", line, dstr, dcbuf);
		sm_set(ctx, obj, "textDecoration", buf);
	}
	SM_ENUM("listStylePosition", sm_list_style_position,
			css_computed_list_style_position(s));
	SM_ENUM("listStyleType", sm_list_style_type,
			css_computed_list_style_type(s));

	/* the box's paint */
	{
		/* one word when the axes say it in one, as Chrome writes
		 * it: repeat-x, repeat-y, or both the same */
		static const char *const axis[] = { "repeat", "no-repeat",
			"space", "round" };
		uint8_t rx = 0, ry = 0;

		css_computed_background_repeat_axes(s, &rx, &ry);
		if (rx > 3 || ry > 3)
			rx = ry = 0;
		if (rx == ry)
			snprintf(buf, sizeof(buf), "%s", axis[rx]);
		else if (rx == 0 && ry == 1)
			snprintf(buf, sizeof(buf), "repeat-x");
		else if (rx == 1 && ry == 0)
			snprintf(buf, sizeof(buf), "repeat-y");
		else
			snprintf(buf, sizeof(buf), "%s %s", axis[rx],
					axis[ry]);
		sm_set(ctx, obj, "backgroundRepeat", buf);
	}
	SM_ENUM("backgroundOrigin", sm_background_box,
			css_computed_background_origin(s));
	SM_ENUM("backgroundClip", sm_background_clip,
			css_computed_background_clip(s));
	SM_ENUM("backgroundBlendMode", sm_blend_mode,
			css_computed_background_blend_mode(s));
	SM_ENUM("fontVariantNumeric", sm_variant_numeric,
			css_computed_font_variant_numeric(s));
	c = 0;
	css_computed_caret_color(s, &c);
	sm_colour(buf, sizeof(buf), c);
	sm_set(ctx, obj, "caretColor", buf);
	{
		/* the last of what the census found dropped */
		static const char *const metric[] = { "ex-height",
			"cap-height", "ch-width", "ic-width", "ic-height" };
		static const char *const mark[] = { "dot", "circle",
			"double-circle", "triangle", "sesame" };
		static const char *const position[] = { "over", "over",
			"over left", "under", "under left" };
		static const char *const rendering[] = { "auto", "auto",
			"smooth", "high-quality", "pixelated",
			"crisp-edges" };
		lwc_string *str = NULL;
		uint8_t features = 0, m = 0;
		bool flag = false;
		css_fixed n = 0, n2 = 0;
		css_unit un = CSS_UNIT_PX;
		uint8_t k;

		if (css_computed_font_feature_settings(s, &features, &str) ==
				CSS_FONT_FEATURE_SETTINGS_SET && str != NULL)
			snprintf(buf, sizeof(buf), "%.*s",
					(int) lwc_string_length(str),
					lwc_string_data(str));
		else
			snprintf(buf, sizeof(buf), "normal");
		sm_set(ctx, obj, "fontFeatureSettings", buf);

		if (css_computed_font_size_adjust(s, &n, &m, &flag) ==
				CSS_FONT_SIZE_ADJUST_SET && m < 5) {
			char num[32];

			if (flag)
				snprintf(num, sizeof(num), "from-font");
			else
				sm_number(num, sizeof(num), n);
			snprintf(buf, sizeof(buf), "%s%s%s",
					m ? metric[m] : "", m ? " " : "", num);
		} else {
			snprintf(buf, sizeof(buf), "none");
		}
		sm_set(ctx, obj, "fontSizeAdjust", buf);

		str = NULL;
		k = css_computed_text_emphasis_style(s, &str, &flag, &m);
		if (k == CSS_TEXT_EMPHASIS_STYLE_STRING && str != NULL)
			snprintf(buf, sizeof(buf), "\"%.*s\"",
					(int) lwc_string_length(str),
					lwc_string_data(str));
		else if (k == CSS_TEXT_EMPHASIS_STYLE_MARK && m < 5)
			snprintf(buf, sizeof(buf), "%s%s",
					flag ? "open " : "", mark[m]);
		else
			snprintf(buf, sizeof(buf), "none");
		sm_set(ctx, obj, "textEmphasisStyle", buf);
		c = 0;
		css_computed_text_emphasis_color(s, &c);
		sm_colour(buf, sizeof(buf), c);
		sm_set(ctx, obj, "textEmphasisColor", buf);
		k = css_computed_text_emphasis_position(s);
		sm_set(ctx, obj, "textEmphasisPosition",
				position[k < 5 ? k : 0]);

		k = css_computed_image_rendering(s);
		sm_set(ctx, obj, "imageRendering", rendering[k < 6 ? k : 0]);

		str = NULL;
		if (css_computed_shape_outside(s, &str) ==
				CSS_SHAPE_OUTSIDE_SET && str != NULL) {
			const char *d = lwc_string_data(str);
			size_t l = lwc_string_length(str), bar = 0;

			while (bar < l && d[bar] != '|')
				bar++;
			if (strncmp(d, "image|", 6) == 0)
				snprintf(buf, sizeof(buf), "none");
			else if (bar == 0)
				snprintf(buf, sizeof(buf), "%.*s",
						(int) (l - 1), d + 1);
			else if (bar + 1 >= l)
				snprintf(buf, sizeof(buf), "%.*s",
						(int) bar, d);
			else
				snprintf(buf, sizeof(buf), "%.*s %.*s",
						(int) bar, d,
						(int) (l - bar - 1),
						d + bar + 1);
		} else {
			snprintf(buf, sizeof(buf), "none");
		}
		sm_set(ctx, obj, "shapeOutside", buf);
		n = 0;
		un = CSS_UNIT_PX;
		css_computed_shape_margin(s, &n, &un);
		sm_length(buf, sizeof(buf), s, uctx, n, un);
		sm_set(ctx, obj, "shapeMargin", buf);

		if (css_computed_initial_letter(s, &n, &n2) ==
				CSS_INITIAL_LETTER_SET) {
			char num[32];

			sm_number(num, sizeof(num), n);
			if (FIXTOINT(n2) == (FIXTOINT(n) < 1 ? 1 :
					FIXTOINT(n)))
				snprintf(buf, sizeof(buf), "%s", num);
			else if (FIXTOINT(n2) == 1)
				snprintf(buf, sizeof(buf), "%s raise", num);
			else
				snprintf(buf, sizeof(buf), "%s %d", num,
						(int) FIXTOINT(n2));
		} else {
			snprintf(buf, sizeof(buf), "normal");
		}
		sm_set(ctx, obj, "initialLetter", buf);
	}
	c = 0;
	if (css_computed_background_color(s, &c) ==
			CSS_BACKGROUND_COLOR_COLOR) {
		sm_colour(buf, sizeof(buf), c);
		sm_set(ctx, obj, "backgroundColor", buf);
	}
	{
		lwc_string *url = NULL;

		if (css_computed_background_image(s, &url) ==
				CSS_BACKGROUND_IMAGE_IMAGE && url != NULL) {
			snprintf(buf, sizeof(buf), "url(\"%s\")",
					lwc_string_data(url));
			sm_set(ctx, obj, "backgroundImage", buf);
		} else {
			sm_set(ctx, obj, "backgroundImage", "none");
		}
	}
	{
		static const char *const side[4] = { "Top", "Right", "Bottom",
			"Left" };
		uint8_t st[4];
		char cs[4][48];
		int i;

		st[0] = css_computed_border_top_style(s);
		st[1] = css_computed_border_right_style(s);
		st[2] = css_computed_border_bottom_style(s);
		st[3] = css_computed_border_left_style(s);
		for (i = 0; i < 4; i++) {
			uint8_t ct;
			char name[32];

			c = colour;
			switch (i) {
			case 0: ct = css_computed_border_top_color(s, &c);
				break;
			case 1: ct = css_computed_border_right_color(s, &c);
				break;
			case 2: ct = css_computed_border_bottom_color(s, &c);
				break;
			default: ct = css_computed_border_left_color(s, &c);
				break;
			}
			if (ct != CSS_BORDER_COLOR_COLOR)
				c = colour;
			sm_colour(cs[i], sizeof(cs[i]), c);
			snprintf(name, sizeof(name), "border%sColor", side[i]);
			sm_set(ctx, obj, name, cs[i]);
			snprintf(name, sizeof(name), "border%sStyle", side[i]);
			SM_ENUM(name, sm_border_style, st[i]);
		}
		if (st[0] == st[1] && st[0] == st[2] && st[0] == st[3])
			SM_ENUM("borderStyle", sm_border_style, st[0]);
		if (strcmp(cs[0], cs[1]) == 0 && strcmp(cs[0], cs[2]) == 0 &&
				strcmp(cs[0], cs[3]) == 0)
			sm_set(ctx, obj, "borderColor", cs[0]);
	}
	{
		static const char *const corner[4] = { "TopLeft", "TopRight",
			"BottomRight", "BottomLeft" };
		char hr[4][32], vr[4][32], hc[80], vc[80];
		int i;
		bool elliptical = false;

		for (i = 0; i < 4; i++) {
			css_fixed h = 0, vv = 0;
			css_unit hu = CSS_UNIT_PX, vu = CSS_UNIT_PX;
			uint8_t rt;
			char name[40], one[72];

			switch (i) {
			case 0: rt = css_computed_border_top_left_radius(s,
					&h, &hu, &vv, &vu);
				break;
			case 1: rt = css_computed_border_top_right_radius(s,
					&h, &hu, &vv, &vu);
				break;
			case 2: rt = css_computed_border_bottom_right_radius(s,
					&h, &hu, &vv, &vu);
				break;
			default: rt = css_computed_border_bottom_left_radius(s,
					&h, &hu, &vv, &vu);
				break;
			}
			if (rt != CSS_BORDER_RADIUS_SET) {
				strcpy(hr[i], "0px");
				strcpy(vr[i], "0px");
			} else {
				sm_length(hr[i], sizeof(hr[i]), s, uctx, h, hu);
				sm_length(vr[i], sizeof(vr[i]), s, uctx, vv, vu);
			}
			if (strcmp(hr[i], vr[i]) != 0)
				elliptical = true;
			if (strcmp(hr[i], vr[i]) == 0)
				snprintf(one, sizeof(one), "%s", hr[i]);
			else
				snprintf(one, sizeof(one), "%s %s", hr[i], vr[i]);
			snprintf(name, sizeof(name), "border%sRadius",
					corner[i]);
			sm_set(ctx, obj, name, one);
		}
		/* collapse each axis by the 1/2/3/4-value shorthand rule, as
		 * Chrome serialises border-radius, with the H / V form only
		 * when a corner is elliptical */
		sm_collapse4(hc, sizeof(hc), hr);
		sm_collapse4(vc, sizeof(vc), vr);
		if (!elliptical || strcmp(hc, vc) == 0)
			sm_set(ctx, obj, "borderRadius", hc);
		else {
			snprintf(buf, sizeof(buf), "%s / %s", hc, vc);
			sm_set(ctx, obj, "borderRadius", buf);
		}
	}
	{
		/* lengths a page reads back, each as browsers resolve it, a
		 * calc() of lengths to pixels and one with a percentage as
		 * calc(P% + Lpx) (VitaSurf) */
		css_fixed h = 0, vv = 0;
		css_unit hu = CSS_UNIT_PX, vu = CSS_UNIT_PX;
		char hb[48], vb[48];

		if (css_computed_outline_offset(s, &h, &hu) !=
				CSS_OUTLINE_OFFSET_SET)
			h = 0, hu = CSS_UNIT_PX;
		sm_length(hb, sizeof(hb), s, uctx, h, hu);
		sm_set(ctx, obj, "outlineOffset", hb);

		h = vv = 0;
		hu = vu = CSS_UNIT_PCT;
		css_computed_background_position(s, &h, &hu, &vv, &vu);
		sm_length(hb, sizeof(hb), s, uctx, h, hu);
		sm_length(vb, sizeof(vb), s, uctx, vv, vu);
		snprintf(buf, sizeof(buf), "%s %s", hb, vb);
		sm_set(ctx, obj, "backgroundPosition", buf);
		sm_set(ctx, obj, "backgroundPositionX", hb);
		sm_set(ctx, obj, "backgroundPositionY", vb);

		/* tab-size: a number of spaces or a length (VitaSurf) */
		h = INTTOFIX(8);
		hu = CSS_UNIT_PX;
		if (css_computed_tab_size(s, &h, &hu) == CSS_TAB_SIZE_SET)
			sm_length(hb, sizeof(hb), s, uctx, h, hu);
		else
			sm_number(hb, sizeof(hb), h);
		sm_set(ctx, obj, "tabSize", hb);

		h = vv = 0;
		hu = vu = CSS_UNIT_PX;
		css_computed_border_spacing(s, &h, &hu, &vv, &vu);
		sm_length(hb, sizeof(hb), s, uctx, h, hu);
		sm_length(vb, sizeof(vb), s, uctx, vv, vu);
		if (strcmp(hb, vb) == 0)
			snprintf(buf, sizeof(buf), "%s", hb);
		else
			snprintf(buf, sizeof(buf), "%s %s", hb, vb);
		sm_set(ctx, obj, "borderSpacing", buf);

		if (css_computed_object_position(s, &h, &hu, &vv, &vu) !=
				CSS_OBJECT_POSITION_SET) {
			h = vv = INTTOFIX(50);
			hu = vu = CSS_UNIT_PCT;
		}
		sm_length(hb, sizeof(hb), s, uctx, h, hu);
		sm_length(vb, sizeof(vb), s, uctx, vv, vu);
		snprintf(buf, sizeof(buf), "%s %s", hb, vb);
		sm_set(ctx, obj, "objectPosition", buf);

		if (css_computed_text_decoration_thickness(s, &h, &hu) ==
				CSS_TEXT_DECORATION_THICKNESS_SET) {
			sm_length(hb, sizeof(hb), s, uctx, h, hu);
			sm_set(ctx, obj, "textDecorationThickness", hb);
		} else {
			sm_set(ctx, obj, "textDecorationThickness", "auto");
		}
		if (css_computed_text_underline_offset(s, &h, &hu) ==
				CSS_TEXT_UNDERLINE_OFFSET_SET) {
			sm_length(hb, sizeof(hb), s, uctx, h, hu);
			sm_set(ctx, obj, "textUnderlineOffset", hb);
		} else {
			sm_set(ctx, obj, "textUnderlineOffset", "auto");
		}

		if (css_computed_stroke_width(s, &h, &hu) !=
				CSS_STROKE_WIDTH_SET)
			h = INTTOFIX(1), hu = CSS_UNIT_PX;
		sm_length(hb, sizeof(hb), s, uctx, h, hu);
		sm_set(ctx, obj, "strokeWidth", hb);
		if (css_computed_stroke_dashoffset(s, &h, &hu) !=
				CSS_STROKE_DASHOFFSET_SET)
			h = 0, hu = CSS_UNIT_PX;
		sm_length(hb, sizeof(hb), s, uctx, h, hu);
		sm_set(ctx, obj, "strokeDashoffset", hb);
	}
	/* how an SVG element is painted: its rules', else its attributes',
	 * which are hints */
	{
		static const char *const caps[] = { NULL, "butt", "round",
			"square" };
		static const char *const joins[] = { NULL, "miter", "round",
			"bevel", "miter-clip", "arcs" };
		static const char *const anchors[] = { NULL, "start",
			"middle", "end" };
		static const char *const rules[] = { NULL, "nonzero",
			"evenodd" };
		static const char *const baselines[] = { NULL, "auto",
			"alphabetic", "middle", "central", "hanging",
			"mathematical", "ideographic", "text-before-edge",
			"text-after-edge" };
		uint8_t ft;
		int side;

		for (side = 0; side < 2; side++) {
			c = side == 0 ? 0xff000000 : 0;
			ft = side == 0 ? css_computed_fill(s, &c) :
					css_computed_stroke(s, &c);
			/* the two number their values alike; neither set is
			 * a black fill and no stroke */
			if (ft == CSS_FILL_NONE ||
			    (ft != CSS_FILL_COLOR &&
			     ft != CSS_FILL_CURRENT_COLOR && side == 1)) {
				strcpy(buf, "none");
			} else {
				if (ft == CSS_FILL_CURRENT_COLOR)
					c = colour;
				else if (ft != CSS_FILL_COLOR)
					c = 0xff000000;
				sm_colour(buf, sizeof(buf), c);
			}
			sm_set(ctx, obj, side == 0 ? "fill" : "stroke", buf);
			v = INTTOFIX(1);
			if ((side == 0 ? css_computed_fill_opacity(s, &v) :
					css_computed_stroke_opacity(s, &v)) !=
					CSS_FILL_OPACITY_SET)
				v = INTTOFIX(1);
			sm_number(buf, sizeof(buf), v);
			sm_set(ctx, obj, side == 0 ? "fillOpacity" :
					"strokeOpacity", buf);
		}
		SM_ENUM("textAnchor", anchors, css_computed_text_anchor(s));
		SM_ENUM("dominantBaseline", baselines,
				css_computed_dominant_baseline(s));
		SM_ENUM("fillRule", rules, css_computed_fill_rule(s));
		SM_ENUM("strokeLinecap", caps, css_computed_stroke_linecap(s));
		SM_ENUM("strokeLinejoin", joins,
				css_computed_stroke_linejoin(s));
		v = INTTOFIX(4);
		if (css_computed_stroke_miterlimit(s, &v) !=
				CSS_STROKE_MITERLIMIT_SET)
			v = INTTOFIX(4);
		sm_number(buf, sizeof(buf), v);
		sm_set(ctx, obj, "strokeMiterlimit", buf);
	}
	{
		uint8_t os = css_computed_outline_style(s);
		uint8_t ot;
		char owid[32], ocol[48];
		const char *ostyle = sm_val(sm_border_style,
			sizeof(sm_border_style) / sizeof(sm_border_style[0]), os);

		SM_ENUM("outlineStyle", sm_border_style, os);
		ot = css_computed_outline_width(s, &v, &u);
		if (os == CSS_OUTLINE_STYLE_NONE)
			strcpy(owid, "0px");
		else if (ot == CSS_OUTLINE_WIDTH_WIDTH)
			sm_length(owid, sizeof(owid), s, uctx, v, u);
		else
			strcpy(owid, ot == CSS_OUTLINE_WIDTH_THIN ? "1px" :
					ot == CSS_OUTLINE_WIDTH_THICK ? "5px" :
					"3px");
		sm_set(ctx, obj, "outlineWidth", owid);
		c = colour;
		if (css_computed_outline_color(s, &c) !=
				CSS_OUTLINE_COLOR_COLOR)
			c = colour;
		sm_colour(ocol, sizeof(ocol), c);
		sm_set(ctx, obj, "outlineColor", ocol);
		/* the outline shorthand, colour style width as Chrome writes it */
		snprintf(buf, sizeof(buf), "%s %s %s", ocol,
				ostyle != NULL ? ostyle : "none", owid);
		sm_set(ctx, obj, "outline", buf);
		/* the underline's colour, the text's unless given one */
		c = colour;
		if (css_computed_text_decoration_color(s, &c) !=
				CSS_TEXT_DECORATION_COLOR_COLOR)
			c = colour;
		sm_colour(buf, sizeof(buf), c);
		sm_set(ctx, obj, "textDecorationColor", buf);
	}
	/* the border shorthand: Chrome reports it only when all four sides
	 * share one width, style and colour, else the empty string */
	{
		static uint8_t (*const bw[4])(const css_computed_style *,
				css_fixed *, css_unit *) = {
			css_computed_border_top_width,
			css_computed_border_right_width,
			css_computed_border_bottom_width,
			css_computed_border_left_width };
		static uint8_t (*const bsty[4])(const css_computed_style *) = {
			css_computed_border_top_style,
			css_computed_border_right_style,
			css_computed_border_bottom_style,
			css_computed_border_left_style };
		static uint8_t (*const bcol[4])(const css_computed_style *,
				css_color *) = {
			css_computed_border_top_color,
			css_computed_border_right_color,
			css_computed_border_bottom_color,
			css_computed_border_left_color };
		char wb[4][32], cb[4][48];
		uint8_t st[4];
		bool same = true;
		int i;

		for (i = 0; i < 4; i++) {
			css_fixed bv = 0;
			css_unit bu = CSS_UNIT_PX;
			uint8_t wt = bw[i](s, &bv, &bu);
			css_color bc = colour;

			st[i] = bsty[i](s);
			if (st[i] == CSS_BORDER_STYLE_NONE ||
					st[i] == CSS_BORDER_STYLE_HIDDEN)
				strcpy(wb[i], "0px");
			else if (wt == CSS_BORDER_WIDTH_WIDTH)
				sm_length(wb[i], sizeof(wb[i]), s, uctx, bv, bu);
			else
				strcpy(wb[i], wt == CSS_BORDER_WIDTH_THIN ? "1px" :
					wt == CSS_BORDER_WIDTH_THICK ? "5px" :
					"3px");
			if (bcol[i](s, &bc) != CSS_BORDER_COLOR_COLOR)
				bc = colour;
			sm_colour(cb[i], sizeof(cb[i]), bc);
			if (i > 0 && (strcmp(wb[i], wb[0]) != 0 ||
					st[i] != st[0] ||
					strcmp(cb[i], cb[0]) != 0))
				same = false;
		}
		if (same) {
			const char *bstyle = sm_val(sm_border_style,
				sizeof(sm_border_style) /
				sizeof(sm_border_style[0]), st[0]);

			snprintf(buf, sizeof(buf), "%s %s %s", wb[0],
					bstyle != NULL ? bstyle : "none", cb[0]);
			sm_set(ctx, obj, "border", buf);
		} else {
			sm_set(ctx, obj, "border", "");
		}
	}
	{
		const char *ap = css_computed_appearance(s) ==
				CSS_APPEARANCE_NONE ? "none" : "auto";
		uint8_t sw = css_computed_scrollbar_width(s);

		sm_set(ctx, obj, "appearance", ap);
		sm_set(ctx, obj, "webkitAppearance", ap);
		sm_set(ctx, obj, "scrollbarWidth",
				sw == CSS_SCROLLBAR_WIDTH_NONE ? "none" :
				sw == CSS_SCROLLBAR_WIDTH_THIN ? "thin" : "auto");
	}
	SM_ENUM("objectFit", sm_object_fit, css_computed_object_fit(s));
	{
		static const char *const bv[] = { NULL, "visible", "hidden" };

		SM_ENUM("backfaceVisibility", bv,
				css_computed_backface_visibility(s));
	}
	{
		/* anchor positioning, as written */
		lwc_string *as = NULL;

		sm_set(ctx, obj, "anchorName",
				css_computed_anchor_name(s, &as) ==
					CSS_ANCHOR_NAME_SET && as != NULL ?
				lwc_string_data(as) : "none");
		as = NULL;
		sm_set(ctx, obj, "positionAnchor",
				css_computed_position_anchor(s, &as) ==
					CSS_POSITION_ANCHOR_SET && as != NULL ?
				lwc_string_data(as) : "auto");
		as = NULL;
		sm_set(ctx, obj, "positionArea",
				css_computed_position_area(s, &as) ==
					CSS_POSITION_AREA_SET && as != NULL ?
				lwc_string_data(as) : "none");
	}
	{
		static const char *const cv[] = { NULL, "visible", "auto",
			"hidden" };

		SM_ENUM("contentVisibility", cv,
				css_computed_content_visibility(s));
	}
	{
		/* contain, as Chrome writes it: strict and content by
		 * name, any other set of kinds in this order */
		static const struct {
			uint8_t bit;
			const char *name;
		} ck[] = {
			{ CSS_CONTAIN_SIZE, "size" },
			{ CSS_CONTAIN_INLINE_SIZE, "inline-size" },
			{ CSS_CONTAIN_LAYOUT, "layout" },
			{ CSS_CONTAIN_STYLE, "style" },
			{ CSS_CONTAIN_PAINT, "paint" },
		};
		uint8_t cm = css_computed_contain(s) & ~CSS_CONTAIN_NONE;
		const uint8_t lps = CSS_CONTAIN_LAYOUT | CSS_CONTAIN_PAINT |
				CSS_CONTAIN_STYLE;
		size_t ci;

		if (cm == (lps | CSS_CONTAIN_SIZE)) {
			sm_set(ctx, obj, "contain", "strict");
		} else if (cm == lps) {
			sm_set(ctx, obj, "contain", "content");
		} else if (cm == 0) {
			sm_set(ctx, obj, "contain", "none");
		} else {
			buf[0] = '\0';
			for (ci = 0; ci < sizeof(ck) / sizeof(ck[0]); ci++) {
				if ((cm & ck[ci].bit) == 0)
					continue;
				if (buf[0] != '\0')
					strcat(buf, " ");
				strcat(buf, ck[ci].name);
			}
			sm_set(ctx, obj, "contain", buf);
		}
	}
	SM_ENUM("pointerEvents", sm_pointer_events,
			css_computed_pointer_events(s));
	{
		lwc_string **urls = NULL;

		SM_ENUM("cursor", sm_cursor, css_computed_cursor(s, &urls));
	}
	SM_ENUM("tableLayout", sm_table_layout, css_computed_table_layout(s));
	SM_ENUM("borderCollapse", sm_border_collapse,
			css_computed_border_collapse(s));
	SM_ENUM("emptyCells", sm_empty_cells, css_computed_empty_cells(s));
	SM_ENUM("captionSide", sm_caption_side, css_computed_caption_side(s));

	/* generated content, for a pseudo element */
	{
		const css_computed_content_item *item = NULL;

		t = css_computed_content(s, &item);
		if (t == CSS_CONTENT_NONE) {
			sm_set(ctx, obj, "content", "none");
		} else if (t != CSS_CONTENT_SET || item == NULL) {
			sm_set(ctx, obj, "content", "normal");
		} else {
			buf[0] = '\0';
			for (; item->type != CSS_COMPUTED_CONTENT_NONE;
					item++) {
				size_t n = strlen(buf);
				const char *sep = n > 0 ? " " : "";

				switch (item->type) {
				case CSS_COMPUTED_CONTENT_STRING:
					snprintf(buf + n, sizeof(buf) - n,
						"%s\"%s\"", sep,
						lwc_string_data(
							item->data.string));
					break;
				case CSS_COMPUTED_CONTENT_URI:
					snprintf(buf + n, sizeof(buf) - n,
						"%surl(\"%s\")", sep,
						lwc_string_data(
							item->data.uri));
					break;
				case CSS_COMPUTED_CONTENT_ATTR:
					snprintf(buf + n, sizeof(buf) - n,
						"%sattr(%s)", sep,
						lwc_string_data(
							item->data.attr));
					break;
				case CSS_COMPUTED_CONTENT_COUNTER:
					snprintf(buf + n, sizeof(buf) - n,
						"%scounter(%s)", sep,
						lwc_string_data(
						item->data.counter.name));
					break;
				case CSS_COMPUTED_CONTENT_COUNTERS:
					snprintf(buf + n, sizeof(buf) - n,
						"%scounters(%s, \"%s\")", sep,
						lwc_string_data(
						item->data.counters.name),
						lwc_string_data(
						item->data.counters.sep));
					break;
				case CSS_COMPUTED_CONTENT_OPEN_QUOTE:
					snprintf(buf + n, sizeof(buf) - n,
						"%sopen-quote", sep);
					break;
				case CSS_COMPUTED_CONTENT_CLOSE_QUOTE:
					snprintf(buf + n, sizeof(buf) - n,
						"%sclose-quote", sep);
					break;
				case CSS_COMPUTED_CONTENT_NO_OPEN_QUOTE:
					snprintf(buf + n, sizeof(buf) - n,
						"%sno-open-quote", sep);
					break;
				case CSS_COMPUTED_CONTENT_NO_CLOSE_QUOTE:
					snprintf(buf + n, sizeof(buf) - n,
						"%sno-close-quote", sep);
					break;
				default:
					break;
				}
			}
			sm_set(ctx, obj, "content", buf);
		}
	}
	/* every other property libcss computes, and then the values kept of
	 * the ones nothing does (kept.h) */
	if (want == NULL || JS_IsUndefined(sm_got)) {
		sm_rest(ctx, obj, s, uctx, box);
	}
	if (want != NULL && JS_IsUndefined(sm_got) &&
			css_computed_has_kept(s)) {
		size_t n = sm_dashed(want, buf, sizeof(buf));
		lwc_string *kept = css_computed_kept(s, buf, n);

		if (kept != NULL) {
			sm_got = JS_NewStringLen(ctx, lwc_string_data(kept),
					lwc_string_length(kept));
		}
	}
	if (want != NULL) {
		JSValue got = sm_got;

		sm_want = NULL;
		sm_got = JS_UNDEFINED;
		JS_FreeCString(ctx, want);
		return got;
	}
	return obj;
}

/*
 * __vitaQuietAttr(element, name, value): set an attribute, or remove it
 * when value is null, for the engine's own use (VitaSurf). The layout
 * sees it as any attribute change; no MutationObserver hears of it, as
 * the page did not make it. The prelude marks a shadow host with the
 * styles it holds this way, so their rules can be kept to it.
 */
static JSValue win_vita_quiet_attr(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node;
	const char *name, *value = NULL;
	dom_string *key, *val = NULL, *old = NULL;

	(void)this_val;
	if (argc < 3)
		return JS_UNDEFINED;
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL)
		return JS_UNDEFINED;
	{
		dom_node_type t = DOM_TEXT_NODE;

		if (dom_node_get_node_type(node, &t) != DOM_NO_ERR ||
		    t != DOM_ELEMENT_NODE)
			return JS_UNDEFINED;
	}
	name = JS_ToCString(ctx, argv[1]);
	if (name == NULL)
		return JS_UNDEFINED;
	if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2]))
		value = JS_ToCString(ctx, argv[2]);
	key = to_dom_string(name);
	if (value != NULL)
		val = to_dom_string(value);
	if (key != NULL) {
		dom_element_get_attribute(node, key, &old);
		if (val != NULL ? !(old != NULL &&
				    dom_string_isequal(old, val)) :
		    old != NULL) {
			if (val != NULL)
				dom_element_set_attribute(node, key, val);
			else
				dom_element_remove_attribute(node, key);
			attr_stamp_touch(node);
			mark_attr_dirty(ctx, node, key, old);
		}
		if (old != NULL)
			dom_string_unref(old);
		dom_string_unref(key);
	}
	if (val != NULL)
		dom_string_unref(val);
	if (value != NULL)
		JS_FreeCString(ctx, value);
	JS_FreeCString(ctx, name);
	return JS_UNDEFINED;
}

/*
 * __vitaCustomProp(node, name): a custom property's value on an element,
 * as getComputedStyle().getPropertyValue("--name") answers it, or ""
 * when nothing declares it (VitaSurf). Theme code reads its colours this
 * way: Home Assistant's cards ask for --primary-color and the like.
 */
static JSValue win_vita_custom_prop(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct box *box;
	const css_computed_style *style;
	const css_select_results *owned = NULL;
	const char *name;
	lwc_string *lname = NULL;
	char small[256];
	char *buf = small;
	size_t len = 0;
	JSValue ret = JS_NewString(ctx, "");

	(void)this_val;
	if (argc < 2 || thread == NULL || thread->htmlc == NULL)
		return ret;
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL)
		return ret;
	/* the name first: turning an object into a string runs the
	 * page's code, which can drop the selections kept for reads */
	name = JS_ToCString(ctx, argv[1]);
	if (name == NULL)
		return ret;
	if (lwc_intern_string(name, strlen(name), &lname) != lwc_error_ok) {
		JS_FreeCString(ctx, name);
		return ret;
	}
	JS_FreeCString(ctx, name);
	box = layout_current(thread) ? box_for_node(node) : NULL;
	if (box != NULL && box->style != NULL && !style_stale(thread)) {
		style = box->style;
	} else {
		/*
		 * No box yet, or none at all (VitaSurf): select its style
		 * as getComputedStyle's other properties do. An element made
		 * in this script, one under display: none, or any before the
		 * page's first layout read every variable as "", where a
		 * browser selects the style: Home Assistant's cards read
		 * their theme colours from elements they have just made.
		 */
		owned = select_without_box(thread, node);
		if (owned == NULL)
			goto out;
		style = owned->styles[CSS_PSEUDO_ELEMENT_NONE];
	}
	/* a pseudo-element's, which may declare its own (VitaSurf) */
	if (argc > 2 && JS_IsString(argv[2])) {
		const char *p = JS_ToCString(ctx, argv[2]);
		int which = -1;

		if (p != NULL) {
			const char *q = p;

			while (*q == ':')
				q++;
			if (strcasecmp(q, "before") == 0)
				which = CSS_PSEUDO_ELEMENT_BEFORE;
			else if (strcasecmp(q, "after") == 0)
				which = CSS_PSEUDO_ELEMENT_AFTER;
			else if (strcasecmp(q, "marker") == 0)
				which = CSS_PSEUDO_ELEMENT_MARKER;
			else if (strcasecmp(q, "first-line") == 0)
				which = CSS_PSEUDO_ELEMENT_FIRST_LINE;
			else if (strcasecmp(q, "first-letter") == 0)
				which = CSS_PSEUDO_ELEMENT_FIRST_LETTER;
			else if (strcasecmp(q, "placeholder") == 0)
				which = CSS_PSEUDO_ELEMENT_PLACEHOLDER;
			JS_FreeCString(ctx, p);
		}
		if (which >= 0) {
			const css_select_results *r = owned != NULL ? owned :
					box != NULL ? box->styles : NULL;

			/* left out of the boxes' results when it has no
			 * content: selected with the rest (VitaSurf) */
			if (owned == NULL && r != NULL &&
					r->styles[which] == NULL &&
					(which == CSS_PSEUDO_ELEMENT_BEFORE ||
					 which == CSS_PSEUDO_ELEMENT_AFTER)) {
				owned = select_without_box(thread, node);
				r = owned;
			}
			if (r != NULL && r->styles[which] != NULL)
				style = r->styles[which];
		}
	}
	if (css_computed_custom_property(style, lname, buf,
			sizeof(small), &len) == CSS_OK) {
		if (len >= sizeof(small)) {
			buf = malloc(len + 1);
			if (buf != NULL && css_computed_custom_property(
					style, lname, buf, len + 1,
					&len) != CSS_OK) {
				free(buf);
				buf = NULL;
			}
		}
		if (buf != NULL) {
			JS_FreeValue(ctx, ret);
			ret = JS_NewStringLen(ctx, buf, len);
			if (buf != small)
				free(buf);
		}
	}
out:
	lwc_string_unref(lname);
	return ret;
}

/*
 * __vitaScrollElement(node, x, y): scroll a box that scrolls its own
 * content to x and y in CSS px, either null to leave that axis
 * (VitaSurf). True when the box has a scrollbar for an axis it was
 * asked to move. The scrollbar tells the page it moved, which redraws
 * the box and places again what is anchored inside it.
 */
static JSValue win_vita_scroll_element(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct box *box;
	bool done = false;
	double v;

	(void)this_val;
	if (argc < 3 || thread == NULL || thread->htmlc == NULL)
		return JS_FALSE;
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL)
		return JS_FALSE;
	layout_flush_node(thread, node);
	if (!layout_current(thread))
		return JS_FALSE;
	box = box_for_node(node);
	if (box == NULL || box->style == NULL)
		return JS_FALSE;

	/* the scrollbars are made when the box is first drawn; one not
	 * drawn yet has them made now, as drawing would */
	if (box->scroll_x == NULL && box->scroll_y == NULL) {
		uint8_t ox = css_computed_overflow_x(box->style);
		uint8_t oy = css_computed_overflow_y(box->style);
		bool hx = ox == CSS_OVERFLOW_SCROLL ||
				(ox == CSS_OVERFLOW_AUTO &&
				 box_hscrollbar_present(box));
		bool hy = oy == CSS_OVERFLOW_SCROLL ||
				(oy == CSS_OVERFLOW_AUTO &&
				 box_vscrollbar_present(box));

		if ((hx || hy) && box_handle_scrollbars(
				(struct content *) thread->htmlc, box, hx,
				hy) != NSERROR_OK)
			return JS_FALSE;
	}
	if (!JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1]) &&
			box->scroll_x != NULL &&
			JS_ToFloat64(ctx, &v, argv[1]) == 0 && v == v) {
		scrollbar_set(box->scroll_x, v < 0 ? 0 : (int) v, false);
		done = true;
	}
	if (!JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2]) &&
			box->scroll_y != NULL &&
			JS_ToFloat64(ctx, &v, argv[2]) == 0 && v == v) {
		scrollbar_set(box->scroll_y, v < 0 ? 0 : (int) v, false);
		done = true;
	}
	return JS_NewBool(ctx, done);
}

/*
 * __vitaFocusControl(node): give the caret to a text field, for
 * element.focus() (VitaSurf). On the Vita a caret placed within a moment
 * of a tap opens the keyboard, so a component that focuses its input from
 * its own click handler opens it as a tap on the input would.
 */
static JSValue win_vita_focus_control(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;

	(void)this_val;
	if (thread == NULL || thread->htmlc == NULL || argc < 1) {
		return JS_FALSE;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_FALSE;
	}
	return JS_NewBool(ctx, html_focus_control(thread->htmlc, node));
}

/*
 * __vitaSetSheetText(styleElement, text or null): what the engine reads
 * for a <style>'s sheet in place of its text, after script changed the
 * rules with insertRule() and the like (VitaSurf). The element need not
 * be in the document; the prelude keeps one that is not for the
 * document's adoptedStyleSheets.
 */
static JSValue win_vita_set_sheet_text(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	const char *text = NULL;
	bool ok;

	(void)this_val;
	if (thread == NULL || thread->htmlc == NULL || argc < 2) {
		return JS_FALSE;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_FALSE;
	}
	if (!JS_IsNull(argv[1]) && !JS_IsUndefined(argv[1])) {
		text = JS_ToCString(ctx, argv[1]);
		if (text == NULL) {
			return JS_EXCEPTION;
		}
	}
	ok = html_css_set_style_text(thread->htmlc, node, text);
	if (text != NULL) {
		JS_FreeCString(ctx, text);
	}
	return JS_NewBool(ctx, ok);
}

/*
 * __vitaSetFocus(node or null): the element that matches :focus in the
 * style sheets (VitaSurf). focus() from script moves it as a tap does;
 * a field that takes typing also matches :focus-visible, as in Chrome.
 */
/*
 * __vitaShadowTemplates(): how many <template shadowrootmode> elements
 * the document parsers have made, which the prelude turns into shadow
 * roots when the count moves (VitaSurf).
 */
static JSValue win_vita_shadow_templates(JSContext *ctx,
					 JSValueConst this_val,
					 int argc, JSValueConst *argv)
{
	(void)this_val;
	(void)argc;
	(void)argv;
	return JS_NewUint32(ctx, dom_hubbub_shadow_templates);
}

/*
 * __vitaParsedTemplates(): how many <template> elements the parsers have
 * made (VitaSurf). The prelude empties every template into its content
 * before each script the parser runs, and walked the whole document for
 * them each time: Stack Overflow's 80 scripts walked 118,110 elements.
 */
static JSValue win_vita_parsed_templates(JSContext *ctx,
					 JSValueConst this_val,
					 int argc, JSValueConst *argv)
{
	(void)this_val;
	(void)argc;
	(void)argv;
	return JS_NewUint32(ctx, dom_hubbub_templates);
}

static JSValue win_vita_set_focus(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node = NULL;
	bool text = false;

	(void)this_val;
	if (thread == NULL || thread->htmlc == NULL) {
		return JS_UNDEFINED;
	}
	if (argc > 0 && !JS_IsNull(argv[0])) {
		node = JS_GetOpaque(argv[0], node_class_id);
		if (node == NULL) {
			return JS_UNDEFINED;
		}
	}
	if (node != NULL) {
		dom_string *name = NULL;

		if (dom_node_get_node_name(node, &name) == DOM_NO_ERR &&
		    name != NULL) {
			text = strcasecmp(dom_string_data(name),
					  "textarea") == 0 ||
			       strcasecmp(dom_string_data(name),
					  "input") == 0;
			dom_string_unref(name);
		}
	}
	html_set_dynamic(thread->htmlc, NSCSS_FOCUS, node, text);
	/* :focus matches elsewhere now, for styles kept for reads */
	vita_dom_gen++;
	return JS_UNDEFINED;
}

/*
 * Reads that found nothing on window, navigator, document and the like
 * (VitaSurf). QuickJS tells qjs_miss_hook of every read that walks a
 * whole prototype chain without finding the property; the ones on these
 * objects are kept, the last MISS_RING of them, and an uncaught error's
 * report names them, so a log says which property a page wanted that is
 * not here instead of leaving it to be guessed. A page's realm registers
 * its objects with __vitaWatchMisses; pages come and go, so the oldest
 * registration gives way to the newest.
 */
#define MISS_WATCH 48
#define MISS_RING 24
static void *miss_watch_obj[MISS_WATCH];
/* a bit for each watched object's hash, so a miss on any other object,
   nearly every one, is told so without reading the list: the list was
   read twice for every miss, some 650 instructions each, 4% of an
   Apollo cache write in the harness (VitaSurf) */
#define MISS_WATCH_BITS 1024u
static uint32_t miss_watch_map[MISS_WATCH_BITS / 32];

static unsigned miss_watch_hash(const void *p)
{
	uintptr_t v = (uintptr_t)p;

	return (unsigned)((v >> 4) ^ (v >> 14)) & (MISS_WATCH_BITS - 1);
}
static char miss_watch_label[MISS_WATCH][16];
static unsigned miss_watch_next;
static char miss_ring[MISS_RING][64];
static unsigned miss_ring_next;
/* Every read that found nothing, on any object, in the order they came:
   the last MISS_ANY, each its runtime, its property, as an atom held
   until the slot is reused or the runtime goes, and the object's class
   or its label if it is watched. When new Proxy is handed a non-object
   they are written out, and that says what the page read just before
   it, wherever it read it. */
#define MISS_ANY 32
static struct {
	JSRuntime *rt;
	JSAtom prop;
	JSClassID cls;
	int label;
} miss_any[MISS_ANY];
static unsigned miss_any_next;
/* set while this browser reads a page's globals for its own log */
static bool miss_quiet;
static char miss_seq_at_proxy[MISS_ANY * 70];

/* Let go of the atoms a runtime about to be freed holds here. */
static void qjs_miss_drop(JSRuntime *rt)
{
	unsigned i;

	for (i = 0; i < MISS_ANY; i++) {
		if (miss_any[i].rt != NULL && miss_any[i].rt == rt) {
			JS_FreeAtomRT(rt, miss_any[i].prop);
			miss_any[i].rt = NULL;
		}
	}
}

static void qjs_miss_any_add(JSContext *ctx, JSValueConst obj, JSAtom prop,
			     int label)
{
	JSRuntime *rt = JS_GetRuntime(ctx);
	JSClassID cls = JS_GetClassID(obj);
	unsigned last = (miss_any_next + MISS_ANY - 1) % MISS_ANY;
	unsigned slot;

	/* the same read again at once is one entry */
	if (miss_any_next > 0 && miss_any[last].rt == rt &&
	    miss_any[last].prop == prop && miss_any[last].cls == cls &&
	    miss_any[last].label == label) {
		return;
	}
	slot = miss_any_next++ % MISS_ANY;
	if (miss_any[slot].rt != NULL) {
		JS_FreeAtomRT(miss_any[slot].rt, miss_any[slot].prop);
	}
	miss_any[slot].rt = rt;
	miss_any[slot].prop = JS_DupAtom(ctx, prop);
	miss_any[slot].cls = cls;
	miss_any[slot].label = label;
}

/* A name this browser's own code reads, not the page's: its helpers,
   the prelude's event flags and its handler slots. */
static bool qjs_miss_ours(const char *name)
{
	return strncmp(name, "__vita", 6) == 0 ||
		strncmp(name, "__vs", 4) == 0 ||
		strcmp(name, "__shadow") == 0 ||
		strncmp(name, "__on_", 5) == 0 ||
		strncmp(name, "__onw_", 6) == 0 ||
		strcmp(name, "__stopNow") == 0 ||
		strcmp(name, "__cancelBubble") == 0;
}

/* The reads kept, oldest first, as "label.name" or "Class.name". */
static void qjs_miss_seq_copy(JSContext *ctx, char *out, size_t size)
{
	JSRuntime *rt = JS_GetRuntime(ctx);
	size_t n = 0;
	unsigned i, start;

	out[0] = '\0';
	start = miss_any_next > MISS_ANY ? miss_any_next - MISS_ANY : 0;
	for (i = start; i < miss_any_next; i++) {
		unsigned k = i % MISS_ANY;
		const char *name, *cname = NULL;
		JSAtom catom = JS_ATOM_NULL;
		int w;

		if (miss_any[k].rt != rt) {
			continue;
		}
		name = JS_AtomToCString(ctx, miss_any[k].prop);
		if (name == NULL) {
			continue;
		}
		if (qjs_miss_ours(name)) {
			JS_FreeCString(ctx, name);
			continue;
		}
		if (miss_any[k].label < 0) {
			catom = JS_GetClassName(rt, miss_any[k].cls);
			if (catom != JS_ATOM_NULL) {
				cname = JS_AtomToCString(ctx, catom);
			}
		}
		w = snprintf(out + n, size - n, "%s%s.%s", n > 0 ? ", " : "",
			     miss_any[k].label >= 0 ?
			     miss_watch_label[miss_any[k].label] :
			     (cname != NULL ? cname : "?"), name);
		JS_FreeCString(ctx, name);
		if (cname != NULL) {
			JS_FreeCString(ctx, cname);
		}
		if (catom != JS_ATOM_NULL) {
			JS_FreeAtom(ctx, catom);
		}
		if (w < 0 || (size_t)w >= size - n) {
			break;
		}
		n += (size_t)w;
	}
}

/*
 * An own data property of an object as a C string, or NULL (VitaSurf).
 * A getter is not called and a proxy is not asked: the throw hook must
 * not run script.
 */
static const char *own_data_cstring(JSContext *ctx, JSValueConst obj,
				    const char *name)
{
	JSPropertyDescriptor desc;
	JSAtom atom;
	const char *s = NULL;
	int r;

	if (!JS_IsObject(obj) || JS_IsProxy(obj)) {
		return NULL;
	}
	atom = JS_NewAtom(ctx, name);
	if (atom == JS_ATOM_NULL) {
		return NULL;
	}
	r = JS_GetOwnProperty(ctx, &desc, obj, atom);
	JS_FreeAtom(ctx, atom);
	if (r <= 0) {
		return NULL;
	}
	if (!(desc.flags & JS_PROP_GETSET) && JS_IsString(desc.value)) {
		s = JS_ToCString(ctx, desc.value);
	}
	JS_FreeValue(ctx, desc.value);
	JS_FreeValue(ctx, desc.getter);
	JS_FreeValue(ctx, desc.setter);
	return s;
}

/*
 * What the console prints for a value, found without running script
 * (VitaSurf). The prelude made it in JavaScript, with String(), getters,
 * Object.keys and toString, and a page sees all of those: logging an
 * object whose toString or whose message getter notes the call is how a
 * page tells whether developer tools are open, since a browser with
 * them closed never looks at what is logged. Cloudflare's check logs
 * just such objects. Here an own data property is read straight from
 * the object, a getter is named and not called, and a proxy is not
 * asked anything.
 */
struct inspect_buf {
	char *s;
	size_t len, cap;
};

static void ib_put(struct inspect_buf *b, const char *t, size_t n)
{
	if (b->len + n + 1 > b->cap) {
		size_t cap = b->cap ? b->cap * 2 : 256;
		char *ns;

		while (cap < b->len + n + 1) cap *= 2;
		if (cap > 64 * 1024) {
			if (b->len + 4 < b->cap) {
				memcpy(b->s + b->len, "...", 3);
				b->len += 3;
				b->s[b->len] = '\0';
			}
			return;
		}
		ns = realloc(b->s, cap);
		if (ns == NULL) return;
		b->s = ns;
		b->cap = cap;
	}
	memcpy(b->s + b->len, t, n);
	b->len += n;
	b->s[b->len] = '\0';
}

static void ib_str(struct inspect_buf *b, const char *t)
{
	ib_put(b, t, strlen(t));
}

/** An own data property, or JS_UNDEFINED; a getter is not called. */
static JSValue own_data_value(JSContext *ctx, JSValueConst obj, JSAtom atom,
			      bool *getter)
{
	JSPropertyDescriptor desc;
	int r;

	*getter = false;
	if (!JS_IsObject(obj) || JS_IsProxy(obj)) {
		return JS_UNDEFINED;
	}
	r = JS_GetOwnProperty(ctx, &desc, obj, atom);
	if (r <= 0) {
		if (r < 0) JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_UNDEFINED;
	}
	JS_FreeValue(ctx, desc.getter);
	JS_FreeValue(ctx, desc.setter);
	if (desc.flags & JS_PROP_GETSET) {
		*getter = true;
		JS_FreeValue(ctx, desc.value);
		return JS_UNDEFINED;
	}
	return desc.value;
}

/** The name of the constructor an object's prototypes name, or NULL. */
static const char *inspect_class_name(JSContext *ctx, JSValueConst obj)
{
	JSValue p = JS_DupValue(ctx, obj);
	JSAtom ca = JS_NewAtom(ctx, "constructor");
	const char *name = NULL;
	int steps;

	for (steps = 0; steps < 8 && name == NULL; steps++) {
		JSValue next, ctor;
		bool g;

		if (!JS_IsObject(p) || JS_IsProxy(p)) {
			break;
		}
		ctor = own_data_value(ctx, p, ca, &g);
		if (JS_IsFunction(ctx, ctor) && !JS_IsProxy(ctor)) {
			name = own_data_cstring(ctx, ctor, "name");
		}
		JS_FreeValue(ctx, ctor);
		next = JS_GetPrototype(ctx, p);
		JS_FreeValue(ctx, p);
		if (JS_IsException(next)) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			JS_FreeAtom(ctx, ca);
			return name;
		}
		p = next;
	}
	JS_FreeValue(ctx, p);
	JS_FreeAtom(ctx, ca);
	return name;
}

static void inspect_value(JSContext *ctx, struct inspect_buf *b,
			  JSValueConst v, int depth)
{
	const char *t;

	if (JS_IsSymbol(v)) {
		JSAtom a = JS_ValueToAtom(ctx, v);

		t = a != JS_ATOM_NULL ? JS_AtomToCString(ctx, a) : NULL;
		ib_str(b, "Symbol(");
		if (t != NULL) ib_str(b, t);
		ib_str(b, ")");
		JS_FreeCString(ctx, t);
		JS_FreeAtom(ctx, a);
		return;
	}
	if (!JS_IsObject(v)) {
		/* a primitive: converting it runs nothing */
		t = JS_ToCString(ctx, v);
		if (t != NULL) {
			ib_str(b, t);
			JS_FreeCString(ctx, t);
			if (JS_IsBigInt(v)) ib_str(b, "n");
		} else {
			JS_FreeValue(ctx, JS_GetException(ctx));
		}
		return;
	}
	if (JS_IsProxy(v)) {
		ib_str(b, "Proxy");
		return;
	}
	if (JS_IsFunction(ctx, v)) {
		t = own_data_cstring(ctx, v, "name");
		ib_str(b, "function ");
		if (t != NULL) {
			ib_str(b, t);
			JS_FreeCString(ctx, t);
		}
		return;
	}
	if (JS_IsError(v)) {
		const char *name = NULL, *msg = own_data_cstring(ctx, v,
							"message");
		const char *stack = own_data_cstring(ctx, v, "stack");
		JSValue p = JS_GetPrototype(ctx, v);

		if (!JS_IsException(p)) {
			name = own_data_cstring(ctx, p, "name");
			JS_FreeValue(ctx, p);
		} else {
			JS_FreeValue(ctx, JS_GetException(ctx));
		}
		ib_str(b, name != NULL ? name : "Error");
		ib_str(b, ": ");
		if (msg != NULL) ib_str(b, msg);
		if (stack != NULL) {
			/* the first frame, where it was made */
			const char *l = strstr(stack, "at ");
			const char *e;

			if (l != NULL) {
				e = strchr(l, '\n');
				ib_str(b, " | ");
				ib_put(b, l, e != NULL ? (size_t)(e - l) :
				       strlen(l));
			}
		}
		JS_FreeCString(ctx, name);
		JS_FreeCString(ctx, msg);
		JS_FreeCString(ctx, stack);
		return;
	}
	{
		JSPropertyEnum *tab = NULL;
		uint32_t len = 0, i, shown = 0;
		const char *cname = inspect_class_name(ctx, v);
		bool array = JS_IsArray(v) == 1, plain;

		plain = cname == NULL || strcmp(cname, "Object") == 0;
		if (depth > 2) {
			ib_str(b, array ? "[...]" : "{...}");
			JS_FreeCString(ctx, cname);
			return;
		}
		if (JS_GetOwnPropertyNames(ctx, &tab, &len, v,
					   JS_GPN_STRING_MASK |
					   JS_GPN_ENUM_ONLY) < 0) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			tab = NULL;
			len = 0;
		}
		if (!array && !plain && len == 0) {
			ib_str(b, "[object ");
			ib_str(b, cname);
			ib_str(b, "]");
		} else {
			if (!array && !plain) {
				ib_str(b, cname);
				ib_str(b, " ");
			}
			ib_str(b, array ? "[" : "{");
			for (i = 0; i < len && shown < 8; i++) {
				bool g;
				JSValue pv = own_data_value(ctx, v,
							    tab[i].atom, &g);

				if (shown > 0) ib_str(b, ", ");
				if (!array) {
					t = JS_AtomToCString(ctx, tab[i].atom);
					if (t != NULL) ib_str(b, t);
					JS_FreeCString(ctx, t);
					ib_str(b, ": ");
				}
				if (g) {
					ib_str(b, "[Getter]");
				} else {
					inspect_value(ctx, b, pv, depth + 1);
				}
				JS_FreeValue(ctx, pv);
				shown++;
			}
			if (len > shown) {
				char more[40];

				snprintf(more, sizeof(more), ", ... %u in all",
					 (unsigned)len);
				ib_str(b, more);
			}
			ib_str(b, array ? "]" : "}");
		}
		if (tab != NULL) JS_FreePropertyEnum(ctx, tab, len);
		JS_FreeCString(ctx, cname);
	}
}

static char *inspect_text(JSContext *ctx, JSValueConst v)
{
	struct inspect_buf b = { NULL, 0, 0 };

	inspect_value(ctx, &b, v, 0);
	return b.s;
}

/*
 * __vitaNow() -> a monotonic clock in milliseconds, to a tenth of one
 * (VitaSurf). performance.now() was Date.now() less the page's start,
 * so it moved in whole milliseconds, which no browser's does: they give
 * fractions, coarsened to 0.1 ms where a page is not cross-origin
 * isolated, as here.
 */
/* the monotonic clock in tenths of a millisecond */
static uint64_t now_tenths(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		return now_ms() * 10u;
	}
	return (uint64_t)ts.tv_sec * 10000u + (uint64_t)ts.tv_nsec / 100000u;
}

/*
 * What each part of the prelude cost (VitaSurf): CMake puts a call to
 * __vitaPartDone(name) after each part, and setup_globals logs the line,
 * so a log from the device says where the prelude's time goes.
 */
static char prelude_parts_line[640];
static uint64_t prelude_part_t;

static JSValue win_vita_part_done(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	uint64_t t = now_tenths(), d = t - prelude_part_t;
	size_t n = strlen(prelude_parts_line);
	const char *name;

	(void)this_val;
	if (argc < 1 || prelude_part_t == 0) {
		return JS_UNDEFINED;
	}
	name = JS_ToCString(ctx, argv[0]);
	if (name != NULL && n + 40 < sizeof(prelude_parts_line)) {
		snprintf(prelude_parts_line + n, sizeof(prelude_parts_line) - n,
			 "%s%s %u.%u", n > 0 ? ", " : "", name,
			 (unsigned int)(d / 10), (unsigned int)(d % 10));
	}
	JS_FreeCString(ctx, name);
	prelude_part_t = t;
	return JS_UNDEFINED;
}

static JSValue win_vita_now(JSContext *ctx, JSValueConst this_val,
			    int argc, JSValueConst *argv)
{
	struct timespec ts;
	uint64_t tenths;

	(void)ctx;
	(void)this_val;
	(void)argc;
	(void)argv;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		return JS_NewFloat64(ctx, (double)now_ms());
	}
	tenths = (uint64_t)ts.tv_sec * 10000u +
		(uint64_t)ts.tv_nsec / 100000u;
	return JS_NewFloat64(ctx, (double)tenths / 10.0);
}

/* __vitaInspect(value) -> what the console prints for it */
static JSValue win_vita_inspect(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct inspect_buf b = { NULL, 0, 0 };
	JSValue r;

	(void)this_val;
	if (argc < 1) {
		return JS_NewString(ctx, "undefined");
	}
	inspect_value(ctx, &b, argv[0], 0);
	r = JS_NewString(ctx, b.s != NULL ? b.s : "");
	free(b.s);
	return r;
}

/*
 * __vitaFromPrelude() -> whether the function that called the caller is
 * the prelude's own code (VitaSurf). An interface whose constructor a
 * page may not call -- "Illegal constructor" -- is still how the
 * prelude makes its objects, through the same global name, so the
 * public constructor asks before it refuses. Frames of native functions
 * between (Reflect.construct, apply) are passed over. Only a
 * construction that is about to be refused asks, so it costs nothing
 * on any other path.
 */
static JSValue win_vita_from_prelude(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	char buf[1024];
	const char *p = buf, *e;
	int line = 0;

	(void)this_val;
	(void)argc;
	(void)argv;
	JS_GetBacktraceText(ctx, buf, (int)sizeof(buf), 6);
	/* line 0 is this native, line 1 the constructor that asks */
	while (p != NULL && *p != '\0') {
		char one[256];
		size_t n;

		e = strchr(p, '\n');
		n = e != NULL ? (size_t)(e - p) : strlen(p);
		if (n >= sizeof(one)) {
			n = sizeof(one) - 1;
		}
		memcpy(one, p, n);
		one[n] = '\0';
		if (line >= 2 && strstr(one, "(native)") == NULL) {
			return JS_NewBool(ctx, strstr(one, "(<prelude") != NULL ||
					  strstr(one, "(<intl>") != NULL);
		}
		line++;
		p = e != NULL ? e + 1 : NULL;
	}
	return JS_FALSE;
}

/* __vitaStackText() -> the stack as Error.stack shows it, made without
 * running the page's Error.prepareStackTrace or any getter */
static JSValue win_vita_stack_text(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	char buf[2048];

	(void)this_val;
	(void)argc;
	(void)argv;
	JS_GetBacktraceText(ctx, buf, (int)sizeof(buf), 10);
	return JS_NewString(ctx, buf);
}

/*
 * Each error the engine raises itself, whether or not the page catches
 * it (VitaSurf). A script that catches its own failures -- a site's
 * browser check reporting to its server, say -- left no trace in the
 * log; this names the error and where it was raised, a page's first 40
 * and not the same one twice running.
 */
#define THROWS_LOGGED_MAX 40
/* A line of the log at most this long, in pieces (VitaSurf). */
static void log_in_pieces(const char *head, const char *text)
{
	size_t len = strlen(text), at = 0;

	while (at < len) {
		size_t n = len - at > 400 ? 400 : len - at;

		vita_log("%s%.*s", head, (int)n, text + at);
		at += n;
	}
}

/*
 * console.warn and console.error (VitaSurf): the message, and for a
 * page's first five, where it was said from and what was read just
 * before that found nothing. A warning a site's own code prints when
 * it gives up -- "Cannot find Widget" from claude.ai's check -- said
 * neither, so what it had looked for could not be told. The prelude's
 * own report of an uncaught error says both already.
 */
#define WARNS_EXPLAINED_MAX 5
static JSValue console_warn(JSContext *ctx, JSValueConst this_val,
			    int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue r = console_log(ctx, this_val, argc, argv);
	const char *first, *stack;
	char stack_buf[2048];
	char seq[MISS_ANY * 70];
	char where[400], at_url[4][256];
	unsigned at_line[4] = {0, 0, 0, 0}, at_col[4] = {0, 0, 0, 0};
	int k;
	size_t n = 0;
	const char *p;
	int lines = 0;
	bool ours;

	if (thread == NULL || argc < 1 ||
	    thread->warns_explained >= WARNS_EXPLAINED_MAX) {
		return r;
	}
	/* only a string: converting anything else runs the page's code */
	first = JS_IsString(argv[0]) ? JS_ToCString(ctx, argv[0]) : NULL;
	ours = first != NULL && strncmp(first, "uncaught", 8) == 0;
	if (first != NULL) JS_FreeCString(ctx, first);
	if (ours) {
		return r;
	}
	thread->warns_explained++;
	/* the page's frames, below this function and the prelude's
	   wrapper; read from the engine, so the page's
	   Error.prepareStackTrace and stack getters are not run for our
	   log */
	where[0] = '\0';
	stack_buf[0] = '\0';
	JS_GetBacktraceText(ctx, stack_buf, (int)sizeof(stack_buf), 10);
	stack = stack_buf;
	for (p = stack; p != NULL && *p != '\0' && lines < 5; ) {
		const char *e = strchr(p, '\n');
		size_t len = e != NULL ? (size_t)(e - p) : strlen(p);

		while (len > 0 && *p == ' ') {
			p++;
			len--;
		}
		if (len > 0 && !prof_has(p, len, "<prelude") &&
		    !prof_has(p, len, "(native)")) {
			/* each page frame's position, for its code: the
			   first is often a page's own logging helper */
			if (lines < 4 && len > 2 && p[len - 1] == ')') {
				const char *o = p + len - 1, *c2 = NULL,
					*c1 = NULL;

				while (o > p && *o != '(') {
					if (*o == ':') {
						if (c2 == NULL) c2 = o;
						else if (c1 == NULL) c1 = o;
					}
					o--;
				}
				if (*o == '(' && c1 != NULL &&
				    (size_t)(c1 - o - 1) < sizeof(at_url[0])) {
					memcpy(at_url[lines], o + 1,
					       (size_t)(c1 - o - 1));
					at_url[lines][c1 - o - 1] = '\0';
					at_line[lines] = (unsigned)strtoul(
						c1 + 1, NULL, 10);
					at_col[lines] = (unsigned)strtoul(
						c2 + 1, NULL, 10);
				}
			}
			if (n + len + 3 < sizeof(where)) {
				memcpy(where + n, " | ", 3);
				memcpy(where + n + 3, p, len);
				n += len + 3;
				where[n] = '\0';
			}
			lines++;
		}
		p = e != NULL ? e + 1 : NULL;
	}
	vita_log("console: that was said from%s", n > 0 ? where :
		 " nowhere script can see");
	for (k = 0; k < 4; k++) {
		JSValue args[4], code;
		const char *text;
		char head[64];

		if (at_line[k] == 0) {
			continue;
		}
		args[0] = JS_NewString(ctx, at_url[k]);
		args[1] = JS_NewUint32(ctx, at_line[k]);
		args[2] = JS_NewUint32(ctx, at_col[k]);
		/* far enough back to take in the test that led here: for a
		   page's first warning, the whole of a minified function */
		args[3] = JS_NewUint32(ctx, thread->warns_explained == 1 ?
				       1500 : 350);
		code = win_vita_source_excerpt(ctx, JS_UNDEFINED, 4, args);
		JS_FreeValue(ctx, args[0]);
		text = JS_IsString(code) ? JS_ToCString(ctx, code) : NULL;
		if (text != NULL && text[0] != '\0') {
			snprintf(head, sizeof(head),
				 "console: frame %d, the code at column %u: ",
				 k + 1, at_col[k]);
			log_in_pieces(head, text);
		}
		if (text != NULL) JS_FreeCString(ctx, text);
		JS_FreeValue(ctx, code);
	}
	qjs_miss_seq_copy(ctx, seq, sizeof(seq));
	if (seq[0] != '\0') {
		log_in_pieces("console: read just before it and not here, "
			      "oldest first: ", seq);
	}
	return r;
}

static void qjs_throw_hook(JSContext *ctx, JSValueConst error)
{
	static bool busy;
	static char last[160];
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *msg, *stack, *name = NULL;
	JSValue proto;
	char where[300], key[160];
	size_t n = 0;
	const char *p;
	int lines = 0;

	if (busy || thread == NULL ||
	    thread->throws_logged >= THROWS_LOGGED_MAX ||
	    JS_IsUncatchableError(error)) {
		return;
	}
	busy = true;
	msg = own_data_cstring(ctx, error, "message");
	stack = own_data_cstring(ctx, error, "stack");
	proto = JS_GetPrototype(ctx, error);
	if (!JS_IsException(proto)) {
		name = own_data_cstring(ctx, proto, "name");
		JS_FreeValue(ctx, proto);
	}
	/* the first three frames of the stack, on one line */
	where[0] = '\0';
	for (p = stack; p != NULL && *p != '\0' && lines < 3; lines++) {
		const char *e = strchr(p, '\n');
		size_t len = e != NULL ? (size_t)(e - p) : strlen(p);

		while (len > 0 && *p == ' ') {
			p++;
			len--;
		}
		if (len > 0 && n + len + 3 < sizeof(where)) {
			memcpy(where + n, " | ", 3);
			memcpy(where + n + 3, p, len);
			n += len + 3;
			where[n] = '\0';
		}
		p = e != NULL ? e + 1 : NULL;
	}
	snprintf(key, sizeof(key), "%s%s", msg != NULL ? msg : "",
		 where);
	/* the module loader's own, which says what it could not load on
	   lines of its own */
	if (msg != NULL && (strcmp(msg, "a module script") == 0 ||
			    strcmp(msg, "imports still arriving") == 0 ||
			    strncmp(msg, "could not load module", 21) == 0)) {
		key[0] = '\0';
	}
	if (key[0] != '\0' && strcmp(key, last) != 0) {
		memcpy(last, key, sizeof(last));
		thread->throws_logged++;
		vita_log("qjs: the engine threw %s: %s%s%s",
			 name != NULL ? name : "Error",
			 msg != NULL ? msg : "", where,
			 thread->throws_logged == THROWS_LOGGED_MAX ?
			 " (the last this page logs)" : "");
	}
	if (msg != NULL) JS_FreeCString(ctx, msg);
	if (stack != NULL) JS_FreeCString(ctx, stack);
	if (name != NULL) JS_FreeCString(ctx, name);
	busy = false;
}

static void qjs_miss_hook(JSContext *ctx, JSValueConst obj, JSAtom prop)
{
	void *p;
	unsigned i;

	if (miss_quiet) {
		return;
	}
	if (prop == JS_ATOM_NULL) {
		/* new Proxy was handed a non-object */
		qjs_miss_seq_copy(ctx, miss_seq_at_proxy,
				  sizeof(miss_seq_at_proxy));
		return;
	}
	p = JS_VALUE_GET_PTR(obj);
	i = MISS_WATCH;
	if (p != NULL) {
		unsigned h = miss_watch_hash(p);

		if ((miss_watch_map[h / 32] >> (h % 32)) & 1u) {
			for (i = 0; i < MISS_WATCH; i++) {
				if (miss_watch_obj[i] == p)
					break;
			}
		}
	}
	qjs_miss_any_add(ctx, obj, prop, i < MISS_WATCH ? (int)i : -1);

	if (i < MISS_WATCH) {
		const char *name;
		char entry[64];

		name = JS_AtomToCString(ctx, prop);
		if (name == NULL)
			return;
		/* this browser's own reads are not what a page wants */
		if (qjs_miss_ours(name)) {
			JS_FreeCString(ctx, name);
			return;
		}
		snprintf(entry, sizeof(entry), "%s.%s", miss_watch_label[i],
			 name);
		JS_FreeCString(ctx, name);
		/* each name once: a page's feature checks repeat */
		for (i = 0; i < MISS_RING; i++) {
			if (strcmp(miss_ring[i], entry) == 0)
				return;
		}
		memcpy(miss_ring[miss_ring_next % MISS_RING], entry,
		       sizeof(entry));
		miss_ring_next++;
		return;
	}
}

/* __vitaWatchMisses(obj, label): note reads on obj that find nothing */
static JSValue win_vita_watch_misses(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	const char *label;
	unsigned slot, j;

	(void)this_val;
	if (argc < 2 || !JS_IsObject(argv[0])) {
		return JS_UNDEFINED;
	}
	label = JS_ToCString(ctx, argv[1]);
	if (label == NULL) {
		return JS_EXCEPTION;
	}
	slot = miss_watch_next++ % MISS_WATCH;
	miss_watch_obj[slot] = JS_VALUE_GET_PTR(argv[0]);
	/* the oldest may have given way: the bits are made again */
	memset(miss_watch_map, 0, sizeof(miss_watch_map));
	for (j = 0; j < MISS_WATCH; j++) {
		if (miss_watch_obj[j] != NULL) {
			unsigned h = miss_watch_hash(miss_watch_obj[j]);

			miss_watch_map[h / 32] |= 1u << (h % 32);
		}
	}
	snprintf(miss_watch_label[slot], sizeof(miss_watch_label[slot]),
		 "%s", label);
	JS_FreeCString(ctx, label);
	return JS_UNDEFINED;
}

/* __vitaMisses(): the reads kept, oldest first, comma separated; and
   forget them, so the next report has only its own */
static JSValue win_vita_misses(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	char out[MISS_RING * 66 + MISS_ANY * 70 + 64];
	size_t n = 0;
	unsigned i, start;

	(void)this_val;
	(void)argc;
	(void)argv;
	out[0] = '\0';
	start = miss_ring_next > MISS_RING ? miss_ring_next - MISS_RING : 0;
	for (i = start; i < miss_ring_next; i++) {
		const char *e = miss_ring[i % MISS_RING];
		int w = snprintf(out + n, sizeof(out) - n, "%s%s",
				 n > 0 ? ", " : "", e);

		if (w < 0 || (size_t)w >= sizeof(out) - n) {
			break;
		}
		n += (size_t)w;
	}
	memset(miss_ring, 0, sizeof(miss_ring));
	miss_ring_next = 0;
	/* and the reads just before a failed new Proxy, when there was one */
	if (miss_seq_at_proxy[0] != '\0') {
		size_t n = strlen(out);

		snprintf(out + n, sizeof(out) - n,
			 "%s| read just before new Proxy failed, on anything, oldest first: %s",
			 n > 0 ? " " : "", miss_seq_at_proxy);
		miss_seq_at_proxy[0] = '\0';
	}
	return JS_NewString(ctx, out);
}

/*
 * The reads on window, navigator, document and the like that found
 * nothing, written out when a page closes (VitaSurf). They were only
 * written with an uncaught error, and a page that waits for what is not
 * here throws nothing: the claude.ai challenge's widget asked its page
 * for parameters and the page never answered, with nothing in the log
 * to say what it was looking for. Names only, the last MISS_RING, from
 * whichever pages read them since the last report.
 */
static void log_in_pieces(const char *head, const char *text);

static void miss_ring_report(void)
{
	char out[MISS_RING * 66 + 8];
	size_t n = 0;
	unsigned i, start;

	if (miss_ring_next == 0)
		return;
	out[0] = '\0';
	start = miss_ring_next > MISS_RING ? miss_ring_next - MISS_RING : 0;
	for (i = start; i < miss_ring_next; i++) {
		int w = snprintf(out + n, sizeof(out) - n, "%s%s",
				 n > 0 ? ", " : "", miss_ring[i % MISS_RING]);

		if (w < 0 || (size_t)w >= sizeof(out) - n)
			break;
		n += (size_t)w;
	}
	memset(miss_ring, 0, sizeof(miss_ring));
	miss_ring_next = 0;
	log_in_pieces("qjs: read and not found here, oldest first: ", out);
}

/* What marks a popover shown: libdom user data under this key, which
   nscss's :popover-open reads (VitaSurf). */
static int popover_mark;

static dom_string *popover_key(void)
{
	static dom_string *key;

	if (key == NULL &&
	    dom_string_create_interned((const uint8_t *)"__ns_key_popover_open",
				       21, &key) != DOM_NO_ERR) {
		key = NULL;
	}
	return key;
}

/* Whose element is shown full screen (VitaSurf), or NULL. */
static jsthread *fullscreen_thread;

void vitasurf_set_fullscreen(bool on) __attribute__((weak));

/* An element put in the top layer or taken out: the rules naming the
   state are matched again, as for a popover, whose attribute the UA
   sheet names. */
static void top_layer_journal(jsthread *thread, struct dom_node *node)
{
	dom_string *attr = NULL, *value = NULL;

	vita_dom_gen++;
	if (dom_string_create_interned((const uint8_t *)"popover", 7,
				       &attr) != DOM_NO_ERR) {
		return;
	}
	if (dom_element_get_attribute(node, attr, &value) != DOM_NO_ERR) {
		value = NULL;
	}
	thread->dom_dirty = true;
	attr_journal_add(thread, node, attr, value, false, NULL, NULL, false);
	if (value != NULL) {
		dom_string_unref(value);
	}
	dom_string_unref(attr);
}

/*
 * __vitaTopLayer(el, kind, in): put an element in the top layer, or take
 * it out (nscss_top_layer_set): kind 2 a modal dialog, 4 full screen.
 */
static JSValue win_vita_top_layer(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	int32_t kind = 0;

	(void)this_val;
	if (argc < 3 || thread == NULL) {
		return JS_FALSE;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	JS_ToInt32(ctx, &kind, argv[1]);
	if (node == NULL || !node_is_element(node) ||
	    (kind != NSCSS_TOP_MODAL && kind != NSCSS_TOP_FULLSCREEN)) {
		return JS_FALSE;
	}
	nscss_top_layer_set(node, (unsigned)kind, JS_ToBool(ctx, argv[2]));
	top_layer_journal(thread, node);
	return JS_TRUE;
}

/*
 * __vitaFullscreen(on): give the page the whole screen, or the browser
 * its toolbar back. __vitaFullscreen(): whether the page may have it,
 * which one in a frame may not.
 */
static JSValue win_vita_fullscreen(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	bool on, may;

	(void)this_val;
	may = thread != NULL && !thread->closed && thread->htmlc != NULL &&
		thread->htmlc->page == NULL && thread->win != NULL &&
		thread->win->parent == NULL;
	if (argc < 1 || !may) {
		return JS_NewBool(ctx, may);
	}
	on = JS_ToBool(ctx, argv[0]);
	fullscreen_thread = on ? thread : NULL;
	if (vitasurf_set_fullscreen != NULL) {
		vitasurf_set_fullscreen(on);
	}
	return JS_TRUE;
}

/* A page that had the whole screen is gone. */
static void fullscreen_forget(jsthread *thread)
{
	if (fullscreen_thread == thread) {
		fullscreen_thread = NULL;
		if (vitasurf_set_fullscreen != NULL) {
			vitasurf_set_fullscreen(false);
		}
	}
}

/*
 * __vitaPopover(el, open): show or hide a popover (VitaSurf), and with
 * el alone, answer whether it is shown. The state
 * is the element's own, as a browser keeps it, and not an attribute the
 * page could read or watch: :popover-open in the style sheets matches
 * it, and the UA sheet's [popover]:not(:popover-open) hides a popover
 * that is not shown. The popover attribute is noted as changed, with the
 * value it has, so the rules naming :popover-open are matched again in
 * place rather than the tree being built again.
 */
static JSValue win_vita_popover(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	dom_string *key = popover_key();
	void *prev = NULL;
	bool open;

	(void)this_val;
	if (argc < 1 || key == NULL) {
		return JS_FALSE;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL || !node_is_element(node)) {
		return JS_FALSE;
	}
	if (argc < 2) {
		if (dom_node_get_user_data(node, key, &prev) != DOM_NO_ERR) {
			prev = NULL;
		}
		return JS_NewBool(ctx, prev != NULL);
	}
	open = JS_ToBool(ctx, argv[1]);
	if (dom_node_set_user_data(node, key, open ? &popover_mark : NULL,
				   NULL, &prev) != DOM_NO_ERR ||
	    (prev != NULL) == open) {
		return JS_UNDEFINED;
	}
	nscss_top_layer_set(node, NSCSS_TOP_POPOVER, open);
	if (thread != NULL) {
		top_layer_journal(thread, node);
	} else {
		vita_dom_gen++;
	}
	return JS_UNDEFINED;
}

/*
 * Shadow roots (VitaSurf). A shadow root is a document fragment the host
 * holds: its children are a tree of their own, which the page's
 * document lookups do not enter, which is drawn in the host's place, and
 * whose events go on to the host. The prelude checks what the
 * specification asks of attachShadow before it calls this.
 *
 * __vitaAttachShadow(element, closed): the new root, or null when the
 * element has one already.
 */
/*
 * The first few shadow roots a page makes, and what became of iframes put
 * in them, in the log (VitaSurf): a widget that renders into a closed
 * shadow root says nothing when it gives up, and the log is all there is
 * to see it by on the Vita.
 */
#define SHADOW_NOTES 12

static void shadow_note(jsthread *thread, const char *text)
{
	if (thread == NULL || thread->shadow_notes >= SHADOW_NOTES) {
		return;
	}
	thread->shadow_notes++;
	vita_log("shadow: %s%s", text,
		 thread->shadow_notes == SHADOW_NOTES ?
		 " (no more of these for this page)" : "");
}

/* __vitaShadowNote(text): a line for the above, from the prelude */
static JSValue win_vita_shadow_note(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *text;

	(void)this_val;
	if (argc < 1 || thread == NULL ||
	    thread->shadow_notes >= SHADOW_NOTES) {
		return JS_UNDEFINED;
	}
	text = JS_ToCString(ctx, argv[0]);
	if (text != NULL) {
		shadow_note(thread, text);
		JS_FreeCString(ctx, text);
	}
	return JS_UNDEFINED;
}

/*
 * __vitaAtob(s) and __vitaBtoa(s): the work of atob() and btoa(), which
 * the prelude wraps to throw its DOMException when these answer null
 * (VitaSurf). In script, atob was a quarter of the six seconds Cloudflare's
 * challenge spent in script on the Vita: a loop of indexOf and string
 * appends for every character of what it decodes.
 */
static int b64_value(unsigned char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

/* forgiving-base64 decode, as the HTML standard has it */
static JSValue win_vita_atob(JSContext *ctx, JSValueConst this_val,
			     int argc, JSValueConst *argv)
{
	const char *in;
	size_t len, i, n = 0, o = 0;
	unsigned char *clean = NULL, *out = NULL;
	uint32_t bits = 0;
	int nbits = 0;
	JSValue ret = JS_NULL;

	(void)this_val;
	if (argc < 1) {
		return JS_NULL;
	}
	in = JS_ToCStringLen(ctx, &len, argv[0]);
	if (in == NULL) {
		return JS_EXCEPTION;
	}
	clean = js_malloc(ctx, len + 1);
	if (clean == NULL) {
		JS_FreeCString(ctx, in);
		return JS_EXCEPTION;
	}
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)in[i];

		if (c == ' ' || c == '\t' || c == '\n' || c == '\f' ||
		    c == '\r') {
			continue;
		}
		clean[n++] = c;
	}
	JS_FreeCString(ctx, in);
	if (n % 4 == 0 && n > 0 && clean[n - 1] == '=') {
		n--;
		if (n > 0 && clean[n - 1] == '=') {
			n--;
		}
	}
	if (n % 4 == 1) {
		goto done;
	}
	/* every byte of a non-ASCII character is refused here too */
	for (i = 0; i < n; i++) {
		if (b64_value(clean[i]) < 0) {
			goto done;
		}
	}
	/* each byte at or above 0x80 is two bytes of UTF-8 */
	out = js_malloc(ctx, (n / 4 + 1) * 6 + 1);
	if (out == NULL) {
		js_free(ctx, clean);
		return JS_EXCEPTION;
	}
	for (i = 0; i < n; i++) {
		bits = (bits << 6) | (uint32_t)b64_value(clean[i]);
		nbits += 6;
		if (nbits >= 8) {
			unsigned b;

			nbits -= 8;
			b = (bits >> nbits) & 0xffu;
			if (b < 0x80) {
				out[o++] = (unsigned char)b;
			} else {
				out[o++] = (unsigned char)(0xc0 | (b >> 6));
				out[o++] = (unsigned char)(0x80 | (b & 0x3f));
			}
		}
	}
	ret = JS_NewStringLen(ctx, (const char *)out, o);
done:
	js_free(ctx, out);
	js_free(ctx, clean);
	return ret;
}

static JSValue win_vita_btoa(JSContext *ctx, JSValueConst this_val,
			     int argc, JSValueConst *argv)
{
	static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
				"abcdefghijklmnopqrstuvwxyz0123456789+/";
	const char *in;
	size_t len, i, n = 0, o = 0;
	unsigned char *bytes;
	char *out;
	JSValue ret = JS_NULL;

	(void)this_val;
	if (argc < 1) {
		return JS_NULL;
	}
	in = JS_ToCStringLen(ctx, &len, argv[0]);
	if (in == NULL) {
		return JS_EXCEPTION;
	}
	bytes = js_malloc(ctx, len + 1);
	if (bytes == NULL) {
		JS_FreeCString(ctx, in);
		return JS_EXCEPTION;
	}
	/* back from UTF-8 to code units, each of which must be Latin-1 */
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)in[i];

		if (c < 0x80) {
			bytes[n++] = c;
		} else if ((c == 0xc2 || c == 0xc3) && i + 1 < len) {
			bytes[n++] = (unsigned char)(((c & 0x1f) << 6) |
					((unsigned char)in[i + 1] & 0x3f));
			i++;
		} else {
			JS_FreeCString(ctx, in);
			js_free(ctx, bytes);
			return JS_NULL;
		}
	}
	JS_FreeCString(ctx, in);
	out = js_malloc(ctx, (n + 2) / 3 * 4 + 1);
	if (out == NULL) {
		js_free(ctx, bytes);
		return JS_EXCEPTION;
	}
	for (i = 0; i + 2 < n; i += 3) {
		uint32_t v = ((uint32_t)bytes[i] << 16) |
			     ((uint32_t)bytes[i + 1] << 8) | bytes[i + 2];

		out[o++] = A[(v >> 18) & 63];
		out[o++] = A[(v >> 12) & 63];
		out[o++] = A[(v >> 6) & 63];
		out[o++] = A[v & 63];
	}
	if (n - i == 1) {
		uint32_t v = (uint32_t)bytes[i] << 16;

		out[o++] = A[(v >> 18) & 63];
		out[o++] = A[(v >> 12) & 63];
		out[o++] = '=';
		out[o++] = '=';
	} else if (n - i == 2) {
		uint32_t v = ((uint32_t)bytes[i] << 16) |
			     ((uint32_t)bytes[i + 1] << 8);

		out[o++] = A[(v >> 18) & 63];
		out[o++] = A[(v >> 12) & 63];
		out[o++] = A[(v >> 6) & 63];
		out[o++] = '=';
	}
	ret = JS_NewStringLen(ctx, out, o);
	js_free(ctx, out);
	js_free(ctx, bytes);
	return ret;
}

/*
 * __vitaMessageNote(text): the first messages a window is sent, and
 * what became of each (VitaSurf). A page and the frames it talks to by
 * postMessage say nothing when a message goes astray: one dropped for
 * its target origin, or sent before anyone listens, just waits forever.
 */
#define MESSAGE_NOTES 16

static JSValue win_vita_message_note(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *text;

	(void)this_val;
	if (argc < 1 || thread == NULL ||
	    thread->message_notes >= MESSAGE_NOTES) {
		return JS_UNDEFINED;
	}
	text = JS_ToCString(ctx, argv[0]);
	if (text != NULL) {
		unsigned listening = 0;
		struct js_listener *l;

		/* who on this window hears it */
		for (l = thread->win_listeners; l != NULL; l = l->win_next) {
			if (l->on_window && !l->dead && l->type != NULL &&
			    dom_string_byte_length(l->type) == 7 &&
			    memcmp(dom_string_data(l->type), "message",
				   7) == 0) {
				listening++;
			}
		}
		thread->message_notes++;
		vita_log("message: %s, %u listening%s", text, listening,
			 thread->message_notes == MESSAGE_NOTES ?
			 " (no more of these for this page)" : "");
		JS_FreeCString(ctx, text);
	}
	return JS_UNDEFINED;
}

static JSValue win_vita_attach_shadow(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node;
	dom_document_fragment *root = NULL;
	JSValue r;

	(void)this_val;
	if (argc < 1) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL || !node_is_element(node)) {
		return JS_NULL;
	}
	if (dom_element_attach_shadow((struct dom_element *) node,
				      argc > 1 && JS_ToBool(ctx, argv[1]) == 1,
				      &root) != DOM_NO_ERR || root == NULL) {
		return JS_NULL;
	}
	{
		jsthread *thread = JS_GetContextOpaque(ctx);

		if (thread != NULL && thread->shadow_notes < SHADOW_NOTES) {
			dom_string *name = NULL;
			char line[96];

			if (dom_node_get_node_name(node, &name) != DOM_NO_ERR)
				name = NULL;
			snprintf(line, sizeof(line),
				 "<%.*s> has %s shadow root, %s",
				 name != NULL ? (int) (dom_string_byte_length(
					name) < 40 ? dom_string_byte_length(
					name) : 40) : 1,
				 name != NULL ? dom_string_data(name) : "?",
				 argc > 1 && JS_ToBool(ctx, argv[1]) == 1 ?
				 "a closed" : "an open",
				 node_in_page(thread, node) ?
				 "in the page" : "not in the page yet");
			if (name != NULL)
				dom_string_unref(name);
			shadow_note(thread, line);
		}
	}
	/* the host's children are no longer what is drawn in it */
	mark_tree_dirty(ctx, "attachShadow", node, NULL, true);
	vita_dom_gen++;
	r = wrap_node(ctx, (struct dom_node *) root);
	dom_node_unref(root);
	return r;
}

/* __vitaShadowRoot(element): its shadow root, open or closed, or null */
static JSValue win_vita_shadow_root(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node, *root;
	JSValue r;

	(void)this_val;
	if (argc < 1) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	root = shadow_root_of(node);
	if (root == NULL) {
		return JS_NULL;
	}
	r = wrap_node(ctx, root);
	dom_node_unref(root);
	return r;
}

/* __vitaShadowHost(fragment): the host of a shadow root, or null; with a
   second argument true, whether its mode is "closed" instead */
static JSValue win_vita_shadow_host(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct dom_node *node, *host;
	JSValue r;

	(void)this_val;
	if (argc < 1) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	host = shadow_host_of(node);
	if (argc > 1 && JS_ToBool(ctx, argv[1]) == 1) {
		bool closed = host != NULL && dom_document_fragment_is_closed(
				(dom_document_fragment *) node);

		if (host != NULL) {
			dom_node_unref(host);
		}
		return JS_NewBool(ctx, closed);
	}
	if (host == NULL) {
		return JS_NULL;
	}
	r = wrap_node(ctx, host);
	dom_node_unref(host);
	return r;
}

/*
 * __vitaElementFromPoint(x, y): the element at a point in the page, in
 * CSS pixels from the top left of the document.
 *
 * This answered null for every point, which is not "nothing is there"
 * but "the question was never asked". It goes through the same hit
 * test as a tap, so a sheet marked pointer-events: none is seen
 * through here exactly as a finger would see through it.
 */
static JSValue win_vita_element_from_point(JSContext *ctx,
					   JSValueConst this_val,
					   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct box *box, *found;
	struct dom_node *node = NULL;
	int32_t x = 0, y = 0;
	int bx = 0, by = 0;

	(void)this_val;
	if (argc < 2 || thread == NULL || thread->htmlc == NULL) {
		return JS_NULL;
	}
	if (JS_ToInt32(ctx, &x, argv[0]) != 0 ||
	    JS_ToInt32(ctx, &y, argv[1]) != 0) {
		return JS_NULL;
	}
	layout_flush(thread);
	if (!layout_current(thread)) {
		return JS_NULL;
	}

	box = thread->htmlc->layout;
	if (box == NULL) {
		return JS_NULL;
	}

	/*
	 * Each call descends one level, so the deepest box that contains
	 * the point is the last one returned -- which is what the click
	 * path does too.
	 */
	found = box;
	/* the box painted on top, as a tap finds it (VitaSurf) */
	box_at_point_limit = html_topmost_box_at(thread->htmlc, (int) x,
						 (int) y);
	while ((box = box_at_point(&thread->htmlc->unit_len_ctx, box,
			(int) x, (int) y, &bx, &by)) != NULL) {
		/* a box with visibility: hidden is no hit, as a tap finds
		 * none there (VitaSurf) */
		if (box->style != NULL && css_computed_visibility(box->style)
				== CSS_VISIBILITY_HIDDEN)
			continue;
		found = box;
	}
	box_at_point_limit = NULL;

	/* the nearest ancestor that is an element, as the spec asks */
	while (found != NULL && found->node == NULL) {
		found = found->parent;
	}
	if (found == NULL) {
		return JS_NULL;
	}
	node = found->node;

	return wrap_node(ctx, node);
}

/*
 * The border box of an inline element, which is the union of its
 * fragments.
 *
 * NetSurf does not nest the content of an inline element inside its
 * box: the pieces sit between the BOX_INLINE box and its BOX_INLINE_END
 * as siblings of both, and the BOX_INLINE itself is zero wide. Reading
 * the box on its own therefore said every <span> and <a> was 0 px wide,
 * and a page that measures a link to place something next to it put it
 * at the left edge.
 */
static void inline_border_box(struct box *box, int *px, int *py,
			      int *pw, int *ph)
{
	struct box *b;
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	bool first = true;

	for (b = box; b != NULL; b = b->next) {
		int bx, by, l, t, r, bot;

		/* floats in the middle of an inline are not part of it,
		 * as the renderer's own walk over these boxes says */
		if (b->type == BOX_FLOAT_LEFT || b->type == BOX_FLOAT_RIGHT) {
			continue;
		}

		/*
		 * A box's position is its padding edge, so the border box
		 * is that less the border on one side and the padding plus
		 * the border on the other. This is the same arithmetic the
		 * renderer does to draw an inline's background.
		 */
		box_coords(b, &bx, &by);
		l = bx - b->border[LEFT].width;
		t = by - b->border[TOP].width;
		r = bx + b->padding[LEFT] + b->width + b->padding[RIGHT] +
				b->border[RIGHT].width;
		bot = by + b->padding[TOP] + b->height + b->padding[BOTTOM] +
				b->border[BOTTOM].width;

		if (first || l < x0) x0 = l;
		if (first || t < y0) y0 = t;
		if (first || r > x1) x1 = r;
		if (first || bot > y1) y1 = bot;
		first = false;

		if (b == box->inline_end) {
			break;
		}
	}

	*px = x0;
	*py = y0;
	*pw = x1 - x0;
	*ph = y1 - y0;
}

/*
 * Union the border boxes of an element's descendants into *x0..*y1
 * (VitaSurf). An inline element that contains a block (`<a><div></div>
 * </a>`) has its block child hoisted out of its inline fragments by box
 * normalisation, so the fragments are empty and inline_border_box reads
 * 0x0 where Chrome unions the block in. Walk the DOM subtree, take each
 * node's box, and grow the rectangle; capped so a large inline costs
 * nothing it should not.
 */
static void inline_descendant_union(struct dom_node *node, bool *first,
				    int *x0, int *y0, int *x1, int *y1)
{
	struct dom_node *child = NULL, *next;
	unsigned seen = 0;

	if (dom_node_get_first_child(node, &child) != DOM_NO_ERR)
		return;
	while (child != NULL && seen++ < 256) {
		struct box *b = box_for_node(child);

		if (b != NULL && b->type != BOX_INLINE &&
		    b->type != BOX_INLINE_END && b->type != BOX_INLINE_CONTAINER) {
			int bx, by, l, t, r, bot;

			box_coords(b, &bx, &by);
			l = bx - b->border[LEFT].width;
			t = by - b->border[TOP].width;
			r = bx + b->padding[LEFT] + b->width + b->padding[RIGHT] +
					b->border[RIGHT].width;
			bot = by + b->padding[TOP] + b->height + b->padding[BOTTOM] +
					b->border[BOTTOM].width;
			if (*first || l < *x0) *x0 = l;
			if (*first || t < *y0) *y0 = t;
			if (*first || r > *x1) *x1 = r;
			if (*first || bot > *y1) *y1 = bot;
			*first = false;
		}
		inline_descendant_union(child, first, x0, y0, x1, y1);
		if (dom_node_get_next_sibling(child, &next) != DOM_NO_ERR)
			next = NULL;
		dom_node_unref(child);
		child = next;
	}
}

/* ------------------------------------------------------------------------ */
/* What a page asked for that is not there                                   */

/*
 * A page calls something the engine only pretends to have -- a canvas
 * it cannot draw into, a codec, a storage API -- and nothing was said
 * about it, so a page that came out wrong gave no clue what it wanted
 * (VitaSurf). Each name is logged the first time a page uses it and
 * counted, and the counts are reported when the page is closed.
 */
#define GAP_MAX 64

struct js_gap {
	char name[48];
	unsigned int count;
};

static struct js_gap js_gaps[GAP_MAX];
static unsigned int js_gap_count;
static unsigned int js_gap_dropped;

static void gap_report(void);

static void gap_reset(void)
{
	memset(js_gaps, 0, sizeof(js_gaps));
	js_gap_count = 0;
	js_gap_dropped = 0;
}

/*
 * The tally is printed when the page closes, which is too late for a
 * page that is stuck: the one worth asking about cannot be navigated
 * away from without losing what it had to say. The Start menu's layout
 * dump calls this to print it where it stands (VitaSurf).
 */
void vita_js_report_gaps(void)
{
	gap_report();
}


static void gap_report(void)
{
	char line[256];
	unsigned int i, at = 0;

	if (js_gap_count == 0) {
		return;
	}

	line[0] = '\0';
	for (i = 0; i < js_gap_count; i++) {
		int n = snprintf(line + at, sizeof(line) - at, "%s%s x%u",
				 at == 0 ? "" : ", ", js_gaps[i].name,
				 js_gaps[i].count);

		if (n < 0 || (unsigned int) n >= sizeof(line) - at) {
			break;
		}
		at += (unsigned int) n;
	}
	vita_log("gap: the page used %u thing%s this build does not do%s: %s",
		 js_gap_count, js_gap_count == 1 ? "" : "s",
		 js_gap_dropped > 0 ? " (and more)" : "", line);
}

/** __vitaGap(name): the page used something that is not implemented. */
static JSValue win_vita_gap(JSContext *ctx, JSValueConst this_val,
			    int argc, JSValueConst *argv)
{
	C_WHERE;
	const char *name;
	unsigned int i;

	(void) this_val;
	if (argc < 1) {
		return JS_UNDEFINED;
	}
	name = JS_ToCString(ctx, argv[0]);
	if (name == NULL) {
		return JS_UNDEFINED;
	}

	for (i = 0; i < js_gap_count; i++) {
		if (strcmp(js_gaps[i].name, name) == 0) {
			js_gaps[i].count++;
			JS_FreeCString(ctx, name);
			return JS_UNDEFINED;
		}
	}

	if (js_gap_count < GAP_MAX) {
		snprintf(js_gaps[js_gap_count].name,
			 sizeof(js_gaps[js_gap_count].name), "%s", name);
		js_gaps[js_gap_count].count = 1;
		js_gap_count++;
		vita_log("gap: not implemented, first use: %s", name);
	} else {
		js_gap_dropped++;
	}
	JS_FreeCString(ctx, name);

	return JS_UNDEFINED;
}


/* ------------------------------------------------------------------------ */
/* Audio and video                                                           */

/*
 * A media element's player (VitaSurf): the prelude's HTMLMediaElement
 * opens one for each resource it selects, by id. A tick on the
 * scheduler, every 16 ms while one plays and every 250 ms while one
 * only loads, keeps each one's fetch going, moves its picture into the
 * element's bitmap (kept as a canvas's is, which the video box draws),
 * and hands what happened to the prelude (__vitaMediaEvent), which
 * fires the element's events.
 */

/* what the pictures of every video together may hold */
#define MEDIA_BITMAP_BYTES (24u * 1024 * 1024)
/* how far ahead of where it plays a resource is fetched */
#define MEDIA_AHEAD_PLAYING (8u * 1024 * 1024)
#define MEDIA_AHEAD_IDLE (1u * 1024 * 1024)

struct js_media {
	struct js_media *next;
	jsthread *thread;
	int id;
	struct dom_node *node;
	bool video;
	int preload;		/* 0 none, 1 metadata, 2 auto */
	nsurl *url;
	nsurl *referer;
	struct bytestore *store;
	struct media_fetch *fetch;
	struct mplayer *player;
	struct mse_source *mse;		/* a MediaSource attached */
	struct mse_buffer *bufs[4];	/* its SourceBuffers, by handle */
	bool playing;
	bool started;
	int fetch_error;
	struct mplayer_status st;
	int bw, bh;		/* the picture's size the bitmap was made for, or 0 */
	int dw, dh;		/* the size it was last drawn at, or 0 */
	int cw, ch;		/* the bitmap's own size, or 0 */
	uint64_t last_update_ms;
	uint64_t touched_ms;	/* when its controls were last wanted */
	uint64_t last_ui_ms;
	int last_ready;
	double last_buffered;
	bool loaded_all;
	struct js_wasink *sink;	/* its sound goes to a Web Audio graph */
	/* its pictures and their way to the screen, for the log */
	unsigned painted, no_layout, no_box;
	bool told_playing;
	uint64_t told_at_ms;	/* when how it plays was last logged */
	/* appends to its Media Source since then, and how they went */
	unsigned appends, append_kb, append_failed, append_full;
	bool key_waiting;	/* its player waits at a frame with no key */
	/* taken off the list while the tick was walking it, and freed
	 * once the walk is over (VitaSurf) */
	bool gone;
	struct js_media *gone_next;
	/* its picture drawn by the GPU over the page, by its id
	 * (VitaSurf): gpu_live while the picture shown is a texture */
	bool gpu_used, gpu_live;
	uint64_t gpu_place_ms;	/* when a redraw was last asked to place it */
};

static struct js_media *all_media;
/* the tick is walking all_media: a player taken off it then is freed
 * at the walk's end, as the walk and the player's own step still hold
 * it (VitaSurf: the page's media events run script, which may close a
 * player, and the walk went on through the freed one) */
static bool media_walking;
static struct js_media *media_gone;
static int media_next_id;
static bool media_tick_sched;
static unsigned media_opened, media_frames;

static void media_tick_cb(void *p);

static void media_schedule(int ms)
{
	if (!media_tick_sched) {
		media_tick_sched = true;
		guit->misc->schedule(ms, media_tick_cb, NULL);
	}
}

static struct js_media *media_by_id(jsthread *thread, int id)
{
	struct js_media *m;

	for (m = all_media; m != NULL; m = m->next) {
		if (m->id == id && m->thread == thread) {
			return m;
		}
	}
	return NULL;
}

static void media_free(struct js_media *m)
{
	int i;

	if (m->video) {
		vita_log("media: a video element painted %u pictures, %u "
			 "waiting on a layout and %u with no box",
			 m->painted, m->no_layout, m->no_box);
	}

	if (m->player != NULL && m->sink != NULL) {
		mplayer_set_sink(m->player, NULL, NULL);
	}
	free(m->sink);
#ifdef VITASURF_GPU_VIDEO
	/* the surface forgets it before its pictures go with the player */
	if (m->gpu_used) {
		vita_surface_video_close(m->id);
	}
#endif
	mplayer_free(m->player);
	for (i = 0; i < 4; i++) {
		mse_buffer_free(m->bufs[i]);
	}
	mse_source_unref(m->mse);
	media_fetch_free(m->fetch);
	bytestore_free(m->store);
	if (m->url != NULL) {
		nsurl_unref(m->url);
	}
	if (m->referer != NULL) {
		nsurl_unref(m->referer);
	}
	if (m->node != NULL) {
		dom_node_unref(m->node);
	}
	free(m);
}

static void media_unlink(struct js_media *m)
{
	struct js_media **pp;

	for (pp = &all_media; *pp != NULL; pp = &(*pp)->next) {
		if (*pp == m) {
			*pp = m->next;
			return;
		}
	}
}

/* off the list and freed, or freed once the tick's walk is over; its
 * own next is left as it was, so a walk standing on it goes on */
static void media_remove(struct js_media *m)
{
	media_unlink(m);
	if (media_walking) {
		m->gone = true;
		m->gone_next = media_gone;
		media_gone = m;
		return;
	}
	media_free(m);
}

/*
 * Media elements put into a document, for the prelude to begin their
 * resource selection (VitaSurf): the parser's do not go through the
 * prelude's insertion, so NetSurf's insertion tells it here, and the
 * prelude is called from a task of its own.
 */
#define MEDIA_NEW_MAX 64
static struct {
	jsthread *thread;
	struct dom_node *node;
} media_new[MEDIA_NEW_MAX], media_todo[MEDIA_NEW_MAX];
static int media_new_n, media_todo_n;

static void media_new_cb(void *p)
{
	int i, n = media_new_n;

	(void)p;
	/* taken off the list first: the script each one runs may put more
	 * on it, which go from the next task */
	memcpy(media_todo, media_new, (size_t)n * sizeof(media_todo[0]));
	media_todo_n = n;
	media_new_n = 0;
	for (i = 0; i < n; i++) {
		jsthread *thread = media_todo[i].thread;
		struct dom_node *node = media_todo[i].node;

		if (thread != NULL && !thread->closed && thread->ctx != NULL) {
			JSContext *ctx = thread->ctx;
			JSValue global, fn, el, r;

			begin_script(thread, SCRIPT_TIMER);
			global = JS_GetGlobalObject(ctx);
			fn = natives_get(ctx, "__vitaMediaNew");
			if (JS_IsFunction(ctx, fn)) {
				el = wrap_node(ctx, node);
				r = JS_Call(ctx, fn, global, 1, &el);
				if (JS_IsException(r)) {
					qjs_report_exception(ctx);
				}
				JS_FreeValue(ctx, r);
				JS_FreeValue(ctx, el);
			}
			JS_FreeValue(ctx, fn);
			JS_FreeValue(ctx, global);
			end_script(thread);
		}
		dom_node_unref(node);
	}
	media_todo_n = 0;
}

static void media_note_new(jsthread *thread, struct dom_node *node)
{
	int i;

	for (i = 0; i < media_new_n; i++) {
		if (media_new[i].node == node) {
			return;
		}
	}
	if (media_new_n >= MEDIA_NEW_MAX) {
		return;
	}
	dom_node_ref(node);
	media_new[media_new_n].thread = thread;
	media_new[media_new_n].node = node;
	media_new_n++;
	guit->misc->schedule(0, media_new_cb, NULL);
}

/* a page closing takes its players with it */
static void media_drop_thread(jsthread *thread)
{
	struct js_media *m = all_media, *next;
	int i;

	for (i = 0; i < media_new_n; i++) {
		if (media_new[i].thread == thread) {
			media_new[i].thread = NULL;
		}
	}
	for (i = 0; i < media_todo_n; i++) {
		if (media_todo[i].thread == thread) {
			media_todo[i].thread = NULL;
		}
	}

	for (; m != NULL; m = next) {
		next = m->next;
		if (m->thread == thread) {
			media_remove(m);
		}
	}
}

/* exported function documented in javascript/js.h */
bool js_media_ui(struct dom_node *node, struct js_media_ui *ui)
{
	struct js_media *m;

	for (m = all_media; m != NULL; m = m->next) {
		if (m->node == node && !m->thread->closed) {
			ui->paused = !m->playing;
			ui->ended = m->st.ended;
			ui->waiting = m->st.waiting;
			ui->muted = false;
			ui->started = m->started;
			ui->time = m->st.current_time;
			ui->duration = m->st.duration;
			ui->buffered = m->st.buffered_end;
			ui->video_w = m->video ? m->bw : 0;
			ui->video_h = m->video ? m->bh : 0;
			ui->gpu_id = m->video && m->gpu_live ? m->id : 0;
			ui->fullscreen = (nscss_top_layer_kinds(node) &
					  NSCSS_TOP_FULLSCREEN) != 0;
			ui->controls_hidden = ui->fullscreen && m->playing &&
				!m->st.ended && now_ms() - m->touched_ms > 3000;
			return true;
		}
	}
	return false;
}

static void media_redraw(struct js_media *m)
{
	struct box *box;

	if (m->thread->htmlc == NULL || !layout_current(m->thread)) {
		m->no_layout++;
		return;
	}
	box = box_for_node(m->node);
	if (box != NULL) {
		html__redraw_a_box(m->thread->htmlc, box);
	} else {
		m->no_box++;
	}
}

/*
 * The controls bar a media element with the controls attribute shows
 * along its foot, drawn again as its time moves (VitaSurf): 32 pixels of
 * the content box's foot (html_redraw_media), and nothing for an element
 * without it, which draws no bar. The whole box had been drawn again
 * twice a second for any video playing, youtube.com's, which draws its
 * own controls, 70 ms each with what lies over its picture painted again
 * in build 1032's log.
 */
static void media_redraw_controls(struct js_media *m)
{
	struct box *box;
	bool controls = false;
	int x, y, top;

	if (m->thread->htmlc == NULL || !layout_current(m->thread)) {
		return;
	}
	if (dom_element_has_attribute(m->node, corestring_dom_controls,
				      &controls) != DOM_NO_ERR || !controls) {
		return;
	}
	box = box_for_node(m->node);
	if (box == NULL || box->width == UNKNOWN_WIDTH) {
		return;
	}
	box_coords(box, &x, &y);
	y += box->padding[TOP];
	top = box->height > 34 ? box->height - 34 : 0;
	content__request_redraw((struct content *)m->thread->htmlc,
			x, y + top,
			box->padding[LEFT] + box->width + box->padding[RIGHT],
			box->height - top + 2);
}

/* exported interface documented in javascript/js.h */
void js_media_drawn(struct dom_node *node, int w, int h)
{
	struct js_media *m;

	for (m = all_media; m != NULL; m = m->next) {
		if (m->node == node && !m->thread->closed) {
			m->dw = w;
			m->dh = h;
			return;
		}
	}
}

/*
 * the picture into the element's bitmap, made at the size it is drawn at,
 * up to twice the picture's, else at the picture's (VitaSurf):
 * each redraw had scaled youtube.com's 640x360 pictures to its 469x264
 * box, some 19 ms a picture on the Vita and 130 to 170 ms a second of the
 * main thread in build 1004's log; stepping through the source as the
 * picture is copied out does the same work once. A size the bitmap
 * changes to waits for a new picture, as a new bitmap starts blank.
 */
#ifdef VITASURF_GPU_VIDEO
static const struct mplayer_frame_mem media_gpu_mem = {
	vita_surface_video_alloc, vita_surface_video_release
};

/* the players' pictures in memory the GPU draws from, once the surface
 * is up and the nogpuvideo flag is not there (VitaSurf) */
static void media_gpu_setup(void)
{
	static bool done;

	if (!done && vita_surface_video_on()) {
		mplayer_set_frame_mem(&media_gpu_mem);
		done = true;
	}
}

/* the picture due now, for the surface's video thread; the GPU lock is
 * held, and the surface forgets this source before the player goes */
static bool media_gpu_take(void *ctx, void **handle, int *w, int *h,
			   int *slot)
{
	return mplayer_take_due_handle(ctx, handle, w, h, slot);
}

static void media_gpu_back(void *ctx, int slot)
{
	mplayer_release_slot(ctx, slot);
}

/* the slots the GPU has done with go back to the player */
static void media_gpu_release(struct js_media *m)
{
	int slots[8], n, i;

	if (!m->gpu_used || m->player == NULL) {
		return;
	}
	n = vita_surface_video_take_released(m->id, slots, 8);
	for (i = 0; i < n; i++) {
		mplayer_release_slot(m->player, slots[i]);
	}
}

/*
 * The picture to show, handed to the surface as the texture it is
 * (VitaSurf): nothing is copied or drawn on the main thread, where each
 * of youtube.com's pictures had been copied into the page's bitmap,
 * drawn into the screen buffer and copied into the screen's texture,
 * some 50 ms each in build 1006's log. A video not yet placed has its
 * box drawn so that its redraw places it. False when the picture is in
 * ordinary memory, to be painted into the page as before.
 */
static bool media_paint_gpu(struct js_media *m)
{
	void *handle;
	int w, h, slot;
	uint64_t now;

	media_gpu_release(m);
	if (!mplayer_take_handle(m->player, &handle, &w, &h, &slot)) {
		/* nothing new, while its pictures are the GPU's */
		return m->gpu_live && !mplayer_frame_waiting(m->player);
	}
	m->gpu_used = true;
	if (!m->gpu_live) {
		/* its later pictures put up as they fall due, by the
		 * surface's own thread, while the main thread is busy */
		vita_surface_video_source(m->id, media_gpu_take,
					  media_gpu_back, m->player);
	}
	m->gpu_live = true;
	vita_surface_video_show(m->id, handle, slot, w, h);
	media_frames++;
	m->painted++;
	if (w != m->bw || h != m->bh) {
		/* its natural size is the picture's, as in media_paint */
		m->bw = w;
		m->bh = h;
		if (m->thread->htmlc != NULL) {
			struct box *b = box_for_node(m->node);

			for (; b != NULL; b = b->parent) {
				b->max_width = UNKNOWN_MAX_WIDTH;
			}
			html_object_schedule_reformat(m->thread->htmlc);
		}
		media_redraw(m);
		return true;
	}
	now = now_ms();
	if (!vita_surface_video_placed(m->id, NULL, NULL) &&
	    now - m->gpu_place_ms >= 250) {
		m->gpu_place_ms = now;
		media_redraw(m);
	}
	return true;
}
#endif

static void media_paint(struct js_media *m)
{
	struct vita_canvas *c;
	unsigned char *px;
	int stride, w = m->st.video_width, h = m->st.video_height;
	int tw = w, th = h;
	bool resized;

	if (!m->video || w <= 0 || h <= 0) {
		return;
	}
#ifdef VITASURF_GPU_VIDEO
	if (media_paint_gpu(m)) {
		return;
	}
	/* a picture in ordinary memory: the page paints it */
	if (m->gpu_live) {
		m->gpu_live = false;
		vita_surface_video_close(m->id);
	}
#endif
	resized = w != m->bw || h != m->bh;
	/* larger too, up to twice the picture: the Vita draws the page at
	 * 1.5 device pixels a CSS pixel, so youtube.com's 640x360 picture
	 * in its 469x264 box is drawn 704x396, and the framebuffer scaled
	 * it up at every picture, 19 ms each and 130 to 190 ms a second
	 * of the main thread in build 1005's log; stepped through as it
	 * is copied, it is 2 to 3 ms */
	if (!resized && m->dw > 0 && m->dh > 0 && m->dw <= 2 * w &&
			m->dh <= 2 * h && (m->dw != w || m->dh != h)) {
		tw = m->dw;
		th = m->dh;
	}
	if ((tw != m->cw || th != m->ch) && !resized &&
			!mplayer_frame_waiting(m->player)) {
		tw = m->cw;
		th = m->ch;
	}
	if (tw <= 0 || th <= 0) {
		tw = w;
		th = h;
	}
	c = vita_canvas_get_limit(m->node, tw, th, MEDIA_BITMAP_BYTES);
	if (c == NULL) {
		return;
	}
	m->cw = tw;
	m->ch = th;
	px = vita_canvas_pixels(c, &stride);
	if (mplayer_take_frame(m->player, px, stride, tw, th,
			       vita_canvas_bgra()) || resized) {
		vita_canvas_finish(c);
		media_frames++;
		m->painted++;
	}
	if (resized) {
		/* its natural size is the picture's: lay the page out, its
		 * box and those around it sized again, as a picture that
		 * comes sizes them (VitaSurf) */
		m->bw = w;
		m->bh = h;
		if (m->thread->htmlc != NULL) {
			struct box *b = box_for_node(m->node);

			for (; b != NULL; b = b->parent) {
				b->max_width = UNKNOWN_MAX_WIDTH;
			}
			html_object_schedule_reformat(m->thread->htmlc);
		}
	}
	media_redraw(m);
}

/* exported interface documented in javascript/js.h */
bool js_leave_fullscreen(void)
{
	jsthread *thread = fullscreen_thread;
	JSContext *ctx;
	JSValue global, fn, r;

	if (thread == NULL || thread->closed || thread->ctx == NULL) {
		return false;
	}
	ctx = thread->ctx;
	begin_script(thread, SCRIPT_EVENT);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaLeaveFullscreen");
	if (JS_IsFunction(ctx, fn)) {
		r = JS_Call(ctx, fn, global, 0, NULL);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, r);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	end_script(thread);
	/* the screen is given back whatever the page's script did */
	fullscreen_forget(thread);
	return true;
}

static void media_deliver(struct js_media *m, uint32_t bits)
{
	jsthread *thread = m->thread;
	JSContext *ctx = thread->ctx;
	JSValue global, fn, args[12], r;
	int i;

	if (ctx == NULL || thread->closed) {
		return;
	}
	begin_script(thread, SCRIPT_TIMER);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaMediaEvent");
	if (JS_IsFunction(ctx, fn)) {
		args[0] = JS_NewInt32(ctx, m->id);
		args[1] = JS_NewInt32(ctx, (int32_t)bits);
		args[2] = JS_NewInt32(ctx, m->st.ready_state);
		args[3] = JS_NewFloat64(ctx, m->st.current_time);
		args[4] = JS_NewFloat64(ctx, m->st.duration);
		args[5] = JS_NewInt32(ctx, m->st.video_width);
		args[6] = JS_NewInt32(ctx, m->st.video_height);
		args[7] = JS_NewBool(ctx, m->st.ended);
		args[8] = JS_NewBool(ctx, m->st.waiting);
		args[9] = JS_NewInt32(ctx, m->st.error);
		args[10] = JS_NewString(ctx, m->st.error_msg);
		args[11] = JS_NewFloat64(ctx, m->st.buffered_end);
		r = JS_Call(ctx, fn, global, 12, args);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, r);
		for (i = 0; i < 12; i++) {
			JS_FreeValue(ctx, args[i]);
		}
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	end_script(thread);
}

/* events the prelude is told of beyond the player's own */
#define MEDIA_EV_TIMEUPDATE (1 << 16)
#define MEDIA_EV_READY (1 << 17)
#define MEDIA_EV_PROGRESS (1 << 18)
#define MEDIA_EV_SUSPEND (1 << 19)
#define MEDIA_EV_KEY_WAIT (1 << 20)	/* waitingforkey */

static bool media_step(struct js_media *m, uint64_t now)
{
	uint32_t bits;
	bool active;

	if (m->thread->closed || thread_frozen(m->thread, FROZEN_ASK)) {
		return false;
	}
	active = m->playing || m->preload > 0 || m->started;
	if (active && m->fetch == NULL && m->fetch_error == 0 &&
	    m->mse == NULL && m->url != NULL) {
		m->fetch = media_fetch_new(m->url, m->referer, m->video,
					   m->store);
	}
	if (m->fetch != NULL) {
		uint32_t ahead = m->playing ? MEDIA_AHEAD_PLAYING :
			(m->preload == 2 ? MEDIA_AHEAD_PLAYING / 2 :
			 MEDIA_AHEAD_IDLE);

		media_fetch_pump(m->fetch, mplayer_read_offset(m->player),
				 mplayer_wanted_offset(m->player), ahead);
		if (m->fetch_error == 0 && media_fetch_error(m->fetch) != 0) {
			m->fetch_error = media_fetch_error(m->fetch);
		}
	}
	mplayer_status(m->player, &m->st);
	bits = m->st.events;
	if (m->fetch_error > 0 && (bits & MPE_ERROR)) {
		/* the player failed for want of the fetch's bytes: the
		 * fetch's failure is what happened */
		m->st.error = 0;
	}
	if (m->fetch_error > 0 && m->st.error == 0) {
		m->st.error = m->fetch_error;
		snprintf(m->st.error_msg, sizeof(m->st.error_msg), "%s",
			 m->fetch_error == MP_ERR_NETWORK ?
			 "the network failed while fetching the media" :
			 "the media could not be fetched");
		bits |= MPE_ERROR;
		m->fetch_error = -1;
	}
#ifdef VITASURF_GPU_VIDEO
	media_gpu_release(m);
#endif
	if (bits & (MPE_FRAME | MPE_METADATA | MPE_RESIZE)) {
		media_paint(m);
	}
	bits &= ~(uint32_t)MPE_FRAME;
	if (m->st.ended) {
		if (m->playing) {
			/* its controls come back, with the play mark */
			media_redraw(m);
		}
		m->playing = false;
	}
	if (m->st.ready_state != m->last_ready) {
		bits |= MEDIA_EV_READY;
		m->last_ready = m->st.ready_state;
	}
	if (m->video && m->playing && m->told_playing && m->player != NULL &&
	    now_ms() - m->told_at_ms >= 10000) {
		/* and every ten seconds after, how it plays (VitaSurf):
		 * build 1008's video stopped after a while with nothing in
		 * the log to say whether it was waiting, paused or out of
		 * slots */
		char how[320];

		m->told_at_ms = now_ms();
		mplayer_describe(m->player, how, sizeof(how));
		vita_log("media: a video playing: %s; %u pictures painted",
			 how, m->painted);
		/* what came for it meanwhile: its appends, and the page's
		 * requests that ended (one with under a kilobyte counted as
		 * small) */
		vita_log("media: in those ten seconds %u appends, %u KB "
			 "(%u failed, %u with no room); the page's requests: "
			 "%u ended, %u KB sent, %u KB received, %u of them "
			 "small, %u failed",
			 m->appends, m->append_kb, m->append_failed,
			 m->append_full,
			 m->thread != NULL ? m->thread->net_done : 0,
			 m->thread != NULL ? (unsigned int)
				 (m->thread->net_tx / 1024) : 0,
			 m->thread != NULL ? (unsigned int)
				 (m->thread->net_rx / 1024) : 0,
			 m->thread != NULL ? m->thread->net_small : 0,
			 m->thread != NULL ? m->thread->net_failed : 0);
		m->appends = m->append_kb = 0;
		m->append_failed = m->append_full = 0;
		if (m->mse != NULL) {
			unsigned int nf, us;

			mse_decrypt_stats(m->mse, &nf, &us);
			if (nf > 0) {
				vita_log("drm: decrypted %u frames in %u ms",
					 nf, us / 1000);
			}
		}
		if (m->thread != NULL) {
			m->thread->net_done = m->thread->net_small = 0;
			m->thread->net_failed = 0;
			m->thread->net_rx = m->thread->net_tx = 0;
		}
	}
	if (m->video && m->playing && !m->told_playing &&
	    m->st.current_time >= 5.0) {
		/* five seconds in, how its pictures are getting on, as
		 * the page may stay open long after (VitaSurf) */
		struct box *b = box_for_node(m->node);

		m->told_playing = true;
		m->told_at_ms = now_ms();
		vita_log("media: 5 s into a video, %u pictures painted, %u "
			 "redraws waiting on a layout, %u with no box; its box "
			 "%dx%d, its picture %dx%d",
			 m->painted, m->no_layout, m->no_box,
			 b != NULL ? b->width : -1, b != NULL ? b->height : -1,
			 m->st.video_width, m->st.video_height);
		if (b != NULL) {
			/* and the boxes it is in, and what the page set on
			 * it, so a box of no height says where it came from */
			char line[480], name[64];
			size_t used = 0;
			struct box *a = b;
			dom_string *st = NULL;
			int k;

			line[0] = '\0';
			for (k = 0; a != NULL && k < 6; a = a->parent) {
				if (a->node == NULL || used + 2 >= sizeof(line))
					continue;
				tree_name(a->node, name, sizeof(name));
				used += (size_t)snprintf(line + used,
						sizeof(line) - used, "%s%s %dx%d",
						k > 0 ? " < " : "", name,
						a->width, a->height +
						a->padding[TOP] +
						a->padding[BOTTOM]);
				if (used >= sizeof(line))
					used = sizeof(line) - 1;
				k++;
			}
			if (dom_element_get_attribute(m->node,
					corestring_dom_style, &st) !=
					DOM_NO_ERR)
				st = NULL;
			vita_log("media: its boxes (height with padding): %s; "
				 "its style \"%.160s\"", line,
				 st != NULL ? dom_string_data(st) : "");
			if (st != NULL)
				dom_string_unref(st);
		}
	}
	if (m->playing && !m->st.waiting && !m->st.seeking &&
	    now - m->last_update_ms >= 250) {
		bits |= MEDIA_EV_TIMEUPDATE;
		m->last_update_ms = now;
	}
	if (m->fetch != NULL && m->st.buffered_end != m->last_buffered &&
	    now - m->last_ui_ms >= 350) {
		bits |= MEDIA_EV_PROGRESS;
		m->last_buffered = m->st.buffered_end;
	}
	if (!m->loaded_all && m->fetch != NULL &&
	    media_fetch_complete(m->fetch)) {
		m->loaded_all = true;
		bits |= MEDIA_EV_SUSPEND;
	}
	if (m->mse != NULL) {
		/* the player reached a frame whose key has not come: the
		 * element hears waitingforkey once each time */
		bool w = mse_waiting_for_key(m->mse);

		if (w && !m->key_waiting) {
			bits |= MEDIA_EV_KEY_WAIT;
			vita_log("media: playback waits for a content key");
		}
		m->key_waiting = w;
	}
	if (bits != 0) {
		media_deliver(m, bits);
		if (m->gone) {
			/* its events closed it */
			return false;
		}
	}
	if (now - m->last_ui_ms >= 500) {
		/* the controls' time */
		m->last_ui_ms = now;
		if (m->playing) {
			media_redraw_controls(m);
		}
	}
	return m->playing || (m->mse != NULL && m->st.ready_state <
			       MP_HAVE_METADATA) || (active && !m->loaded_all &&
			      m->st.ready_state < MP_HAVE_ENOUGH_DATA &&
			      m->st.error == 0);
}

static void media_tick_cb(void *p)
{
	struct js_media *m, *next;
	uint64_t now = now_ms();
	bool busy = false;

	(void)p;
	media_tick_sched = false;
	media_walking = true;
	for (m = all_media; m != NULL; m = m->next) {
		if (!m->gone) {
			busy |= media_step(m, now);
		}
	}
	media_walking = false;
	while (media_gone != NULL) {
		next = media_gone->gone_next;
		media_free(media_gone);
		media_gone = next;
	}
	if (all_media != NULL) {
		media_schedule(busy ? 16 : 250);
	}
}

static jsthread *media_thread_of(JSContext *ctx)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	return thread != NULL && !thread->closed ? thread : NULL;
}

/* __vitaMediaOpen(el, url, isVideo, preload) -> id, or 0 */
static JSValue win_vita_media_open(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	struct dom_node *node;
	struct js_media *m;
	const char *url_s;
	nsurl *page = NULL, *url = NULL;
	int32_t preload = 1;
	const char *scheme;

	(void)this_val;
	if (argc < 4 || thread == NULL || thread->win == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	if (thread->htmlc != NULL && thread->htmlc->base_url != NULL) {
		page = nsurl_ref(thread->htmlc->base_url);
	} else if (browser_window_get_url(thread->win, false, &page) !=
		   NSERROR_OK) {
		page = NULL;
	}
	if (page == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	url_s = JS_ToCString(ctx, argv[1]);
	if (url_s == NULL || nsurl_join(page, url_s, &url) != NSERROR_OK) {
		if (url_s) JS_FreeCString(ctx, url_s);
		nsurl_unref(page);
		return JS_NewInt32(ctx, 0);
	}
	JS_FreeCString(ctx, url_s);
	scheme = nsurl_access(url);
	/* a file on the card is for a page that is one: by the document's own
	 * address, as a <base> is the page's to choose */
	if (strncasecmp(scheme, "http:", 5) != 0 &&
	    strncasecmp(scheme, "https:", 6) != 0 &&
	    !(strncasecmp(scheme, "file:", 5) == 0 && thread->htmlc != NULL &&
	      strncasecmp(nsurl_access(content_get_url(&thread->htmlc->base)),
			  "file:", 5) == 0)) {
		vita_log("media: %.60s is not fetched (only http and https)",
			 scheme);
		nsurl_unref(url);
		nsurl_unref(page);
		return JS_NewInt32(ctx, 0);
	}
	JS_ToInt32(ctx, &preload, argv[3]);
	m = calloc(1, sizeof(*m));
	if (m == NULL) {
		nsurl_unref(url);
		nsurl_unref(page);
		return JS_NewInt32(ctx, 0);
	}
	m->thread = thread;
	m->id = ++media_next_id;
	m->node = node;
	dom_node_ref(node);
	m->video = JS_ToBool(ctx, argv[2]);
	m->preload = preload;
	m->url = url;
	m->referer = page;
	m->store = bytestore_new(m->video ? 16u * 1024 * 1024 :
				 4u * 1024 * 1024);
#ifdef VITASURF_GPU_VIDEO
	media_gpu_setup();
#endif
	m->player = m->store != NULL ? mplayer_new(m->store) : NULL;
	if (m->player == NULL) {
		bytestore_free(m->store);
		m->store = NULL;
		media_free(m);
		return JS_NewInt32(ctx, 0);
	}
	m->last_ready = -1;
	m->next = all_media;
	all_media = m;
	media_opened++;
	vita_log("media: %s %.200s", m->video ? "video" : "audio",
		 nsurl_access(url));
	media_schedule(0);
	return JS_NewInt32(ctx, m->id);
}

static struct js_media *media_arg(JSContext *ctx, int argc,
				  JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	int32_t id = 0;

	if (thread == NULL || argc < 1 ||
	    JS_ToInt32(ctx, &id, argv[0]) != 0) {
		return NULL;
	}
	return media_by_id(thread, id);
}

/*
 * Web Audio (VitaSurf): vita/js/webaudio.js keeps the API's objects and
 * checks their arguments, and these natives drive vita/media/webaudio.c,
 * which renders each context's graph on a thread of its own. A tick
 * every 20 ms while a context runs or a decode is under way tells the
 * unit which sources ended, feeds its ScriptProcessorNodes and hands
 * over what decodeAudioData decoded.
 */
struct js_wactx {
	struct js_wactx *next;
	jsthread *thread;
	int id;
	struct wa_ctx *c;
	bool offline;
	bool running;
	float rate;
	struct wk_scope *wk;	/* its AudioWorkletGlobalScope, once used */
};

struct js_wadecode {
	struct js_wadecode *next;
	jsthread *thread;
	int id;
	struct wa_decode_job *job;
};

/* where a media element's sound goes: a node of a context */
struct js_wasink {
	struct wa_ctx *c;
	int node;
};

static struct js_wactx *all_wactx;
static struct js_wadecode *all_wadecode;
static int wa_next_id;
static bool wa_tick_sched;
static unsigned wa_made;

static void wa_tick_cb(void *p);

static void wa_schedule(int ms)
{
	if (!wa_tick_sched) {
		wa_tick_sched = true;
		guit->misc->schedule(ms, wa_tick_cb, NULL);
	}
}

static struct js_wactx *wa_arg(JSContext *ctx, int argc, JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	struct js_wactx *w;
	int32_t id = 0;

	if (thread == NULL || argc < 1 || JS_ToInt32(ctx, &id, argv[0]) != 0) {
		return NULL;
	}
	for (w = all_wactx; w != NULL; w = w->next) {
		if (w->id == id && w->thread == thread) {
			return w;
		}
	}
	return NULL;
}

static int32_t wa_int(JSContext *ctx, int argc, JSValueConst *argv, int i)
{
	int32_t v = 0;

	if (i < argc) {
		JS_ToInt32(ctx, &v, argv[i]);
	}
	return v;
}

static double wa_num(JSContext *ctx, int argc, JSValueConst *argv, int i)
{
	double v = 0;

	if (i < argc) {
		JS_ToFloat64(ctx, &v, argv[i]);
	}
	return v;
}

/* a typed array's bytes, of the type asked for (-1 any), or NULL */
static void *wa_view(JSContext *ctx, JSValueConst v, int type, uint32_t *n)
{
	size_t off = 0, len = 0, bpe = 0, total = 0;
	JSValue ab;
	uint8_t *base;
	int t = JS_GetTypedArrayType(v);

	if (t < 0 || (type >= 0 && t != type)) {
		return NULL;
	}
	ab = JS_GetTypedArrayBuffer(ctx, v, &off, &len, &bpe);
	if (JS_IsException(ab)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return NULL;
	}
	base = JS_GetArrayBuffer(ctx, &total, ab);
	JS_FreeValue(ctx, ab);
	if (base == NULL || off + len > total || bpe == 0) {
		return NULL;
	}
	*n = (uint32_t)(len / bpe);
	return base + off;
}

/* an array of Float32Arrays, at most max */
static int wa_channels(JSContext *ctx, JSValueConst arr, float **out, int max,
		       uint32_t *least)
{
	int64_t n = 0;
	int i, got = 0;

	*least = UINT32_MAX;
	if (JS_GetLength(ctx, arr, &n) != 0) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return 0;
	}
	for (i = 0; i < n && i < max; i++) {
		JSValue v = JS_GetPropertyUint32(ctx, arr, (uint32_t)i);
		uint32_t len = 0;
		float *f = wa_view(ctx, v, JS_TYPED_ARRAY_FLOAT32, &len);

		JS_FreeValue(ctx, v);
		if (f == NULL) {
			return 0;
		}
		out[got++] = f;
		if (len < *least) {
			*least = len;
		}
	}
	if (got == 0) {
		*least = 0;
	}
	return got;
}

static void wa_free(struct js_wactx *w)
{
	struct js_media *m;

	/* a media element routed into it plays out again */
	for (m = all_media; m != NULL; m = m->next) {
		if (m->sink != NULL && m->sink->c == w->c) {
			mplayer_set_sink(m->player, NULL, NULL);
			free(m->sink);
			m->sink = NULL;
		}
	}
	wk_scope_free(w->wk);
	wa_ctx_free(w->c);
	free(w);
}

static void wa_drop_thread(jsthread *thread)
{
	struct js_wactx **pp = &all_wactx, *w;
	struct js_wadecode **dp = &all_wadecode, *d;

	while ((w = *pp) != NULL) {
		if (w->thread == thread) {
			*pp = w->next;
			wa_free(w);
		} else {
			pp = &w->next;
		}
	}
	while ((d = *dp) != NULL) {
		if (d->thread == thread) {
			*dp = d->next;
			wa_decode_abandon(d->job);
			free(d);
		} else {
			dp = &d->next;
		}
	}
}

/* the unit's function name, called with args, in a script entry */
static void wa_call(jsthread *thread, const char *name, int argc,
		    JSValue *args)
{
	JSContext *ctx = thread->ctx;
	JSValue global, fn, r;
	int i;

	begin_script(thread, SCRIPT_TIMER);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, name);
	if (JS_IsFunction(ctx, fn)) {
		r = JS_Call(ctx, fn, global, argc, (JSValueConst *)args);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, r);
	}
	for (i = 0; i < argc; i++) {
		JS_FreeValue(ctx, args[i]);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	end_script(thread);
}

/*
 * A context's worklet scope at the tick: what the page posted is
 * delivered while the context does not render, and what processors sent
 * the page, messages and errors, goes to the unit
 * (NV.__vitaWkMessage). True when it called into the page.
 */
static bool wk_worklet_tick(struct js_wactx *w)
{
	jsthread *thread = w->thread;
	JSContext *ctx = thread->ctx;
	int port, kind, id = w->id, n = 0;
	JSValue v;
	char *text;
	bool called = false;

	if (!w->running || w->offline) {
		wk_pump(w->wk);
	}
	while (n++ < 256 && w->wk != NULL &&
	       (kind = wk_take(w->wk, ctx, &port, &v, &text)) >= 0) {
		JSValue args[4];

		args[0] = JS_NewInt32(ctx, id);
		args[1] = JS_NewInt32(ctx, port);
		args[2] = JS_NewInt32(ctx, kind);
		args[3] = kind == 1 ? JS_NewString(ctx, text ? text : "") : v;
		free(text);
		wa_call(thread, "__vitaWkMessage", 4, args);
		called = true;
		/* the handler may have closed the context */
		for (w = all_wactx; w != NULL && w->id != id; w = w->next) {
		}
		if (w == NULL) {
			break;
		}
	}
	return called;
}

static void wa_tick_cb(void *p)
{
	struct js_wactx *w, *wn;
	struct js_wadecode **dp, *d;
	bool busy = false;

	(void)p;
	wa_tick_sched = false;
	for (w = all_wactx; w != NULL; w = wn) {
		int ended[64], n, i;
		jsthread *thread = w->thread;

		wn = w->next;
		if (thread->closed || thread->ctx == NULL ||
		    thread_frozen(thread, FROZEN_ASK)) {
			continue;
		}
		if (w->wk != NULL) {
			busy = true;
			if (wk_worklet_tick(w)) {
				/* the list may have changed in the page's
				 * handlers */
				for (wn = all_wactx; wn != NULL && wn != w;
				     wn = wn->next) {
				}
				if (wn == NULL) {
					break;
				}
				wn = wn->next;
			}
		}
		if (w->offline) {
			continue;
		}
		busy |= w->running;
		n = wa_ended(w->c, ended, 64);
		if (n > 0 || w->running) {
			JSContext *ctx = thread->ctx;
			JSValue args[3], list = JS_NewArray(ctx);

			for (i = 0; i < n; i++) {
				JS_SetPropertyUint32(ctx, list, (uint32_t)i,
						     JS_NewInt32(ctx, ended[i]));
			}
			args[0] = JS_NewInt32(ctx, w->id);
			args[1] = list;
			args[2] = JS_NewFloat64(ctx, wa_ctx_time(w->c));
			/* the list may change in the call: wn is looked for
			 * again */
			wa_call(thread, "__vitaWaTick", 3, args);
			for (wn = all_wactx; wn != NULL && wn != w; wn = wn->next) {
			}
			wn = wn != NULL ? wn->next : NULL;
		}
	}
	for (dp = &all_wadecode; (d = *dp) != NULL;) {
		float **out = NULL;
		uint32_t frames = 0;
		char why[128] = "";
		int ch = wa_decode_poll(d->job, &out, &frames, why, sizeof(why));
		jsthread *thread = d->thread;

		if (ch < 0) {
			busy = true;
			dp = &d->next;
			continue;
		}
		*dp = d->next;
		if (!thread->closed && thread->ctx != NULL) {
			JSContext *ctx = thread->ctx;
			JSValue args[3];
			int i;

			args[0] = JS_NewInt32(ctx, d->id);
			if (ch > 0) {
				args[1] = JS_NewArray(ctx);
				for (i = 0; i < ch; i++) {
					JS_SetPropertyUint32(ctx, args[1], (uint32_t)i,
						JS_NewArrayBufferCopy(ctx,
							(const uint8_t *)out[i],
							(size_t)frames * sizeof(float)));
				}
			} else {
				args[1] = JS_NULL;
			}
			args[2] = JS_NewString(ctx, why);
			wa_call(thread, "__vitaWaDecoded", 3, args);
		}
		if (out != NULL) {
			int i;

			for (i = 0; i < ch; i++) {
				free(out[i]);
			}
			free(out);
		}
		free(d);
	}
	if (busy) {
		wa_schedule(20);
	}
}

/* __vitaWaNew(rate, offline, channels, length) -> id, or 0 */
static JSValue win_vita_wa_new(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	struct js_wactx *w;
	bool offline = argc > 1 && JS_ToBool(ctx, argv[1]);

	(void)this_val;
	if (thread == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	w = calloc(1, sizeof(*w));
	if (w == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	w->c = wa_ctx_new((float)wa_num(ctx, argc, argv, 0), offline,
			  wa_int(ctx, argc, argv, 2),
			  (uint32_t)wa_num(ctx, argc, argv, 3));
	if (w->c == NULL) {
		free(w);
		return JS_NewInt32(ctx, 0);
	}
	w->thread = thread;
	w->id = ++wa_next_id;
	w->offline = offline;
	w->rate = (float)wa_num(ctx, argc, argv, 0);
	w->next = all_wactx;
	all_wactx = w;
	if (wa_made++ == 0 || !offline) {
		vita_log("webaudio: %s context at %d Hz",
			 offline ? "an offline" : "a", (int)wa_num(ctx, argc, argv, 0));
	}
	return JS_NewInt32(ctx, w->id);
}

/* __vitaWaClose(id) */
static JSValue win_vita_wa_close(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv), **pp;

	(void)this_val;
	if (w != NULL) {
		for (pp = &all_wactx; *pp != NULL; pp = &(*pp)->next) {
			if (*pp == w) {
				*pp = w->next;
				break;
			}
		}
		wa_free(w);
	}
	return JS_UNDEFINED;
}

/* __vitaWaRun(id, running) */
static JSValue win_vita_wa_run(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w != NULL && argc > 1) {
		w->running = JS_ToBool(ctx, argv[1]);
		wa_ctx_run(w->c, w->running);
		if (w->running) {
			wa_schedule(20);
		}
	}
	return JS_UNDEFINED;
}

/* __vitaWaTime(id, what): 0 currentTime, 1 the output's latency */
static JSValue win_vita_wa_time(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w == NULL) {
		return JS_NewFloat64(ctx, 0);
	}
	return JS_NewFloat64(ctx, wa_int(ctx, argc, argv, 1) == 1 ?
			     wa_ctx_latency(w->c) : wa_ctx_time(w->c));
}

/* __vitaWaNode(id, type, inputs, outputs, channels) -> node, or 0 */
static JSValue win_vita_wa_node(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	return JS_NewInt32(ctx, wa_node_new(w->c,
		(enum wa_type)wa_int(ctx, argc, argv, 1),
		wa_int(ctx, argc, argv, 2), wa_int(ctx, argc, argv, 3),
		wa_int(ctx, argc, argv, 4)));
}

/* __vitaWaOp(id, what, a, b, c, d, e): the graph's changes, by number */
static JSValue win_vita_wa_op(JSContext *ctx, JSValueConst this_val,
			      int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	int32_t a = wa_int(ctx, argc, argv, 2), b = wa_int(ctx, argc, argv, 3);
	int32_t c = wa_int(ctx, argc, argv, 4), d = wa_int(ctx, argc, argv, 5);
	int32_t e = wa_int(ctx, argc, argv, 6);

	(void)this_val;
	if (w == NULL) {
		return JS_FALSE;
	}
	switch (wa_int(ctx, argc, argv, 1)) {
	case 1: /* release a */
		wa_node_release(w->c, a);
		break;
	case 2: /* connect a's output b to c's input d */
		return JS_NewBool(ctx, wa_connect(w->c, a, b, c, d));
	case 3: /* connect a's output b to c's parameter d */
		return JS_NewBool(ctx, wa_connect_param(w->c, a, b, c, d));
	case 4: /* disconnect a's output b from c's input d or parameter e */
		wa_disconnect(w->c, a, b, c, d, e);
		break;
	case 5: /* a's channel count b, mode c, interpretation d */
		wa_node_channels(w->c, a, b, c, d);
		break;
	case 6: /* parameter b of a is a-rate (c) */
		wa_param_rate(w->c, a, b, c != 0);
		break;
	case 8: { /* what the worklet's processors sent, as [port, kind,
		   * value]: an offline context's, before it closes */
		JSValue list = JS_NewArray(ctx), v;
		int port, kind, n = 0;
		char *text;

		while (w->wk != NULL && n < 256 &&
		       (kind = wk_take(w->wk, ctx, &port, &v, &text)) >= 0) {
			JSValue e = JS_NewArray(ctx);

			JS_SetPropertyUint32(ctx, e, 0, JS_NewInt32(ctx, port));
			JS_SetPropertyUint32(ctx, e, 1, JS_NewInt32(ctx, kind));
			JS_SetPropertyUint32(ctx, e, 2, kind == 1 ?
				JS_NewString(ctx, text ? text : "") : v);
			free(text);
			JS_SetPropertyUint32(ctx, list, (uint32_t)n++, e);
		}
		return list;
	}
	case 7: { /* the sources that ended since last asked */
		int ended[64], n = wa_ended(w->c, ended, 64), i;
		JSValue list = JS_NewArray(ctx);

		for (i = 0; i < n; i++) {
			JS_SetPropertyUint32(ctx, list, (uint32_t)i,
					     JS_NewInt32(ctx, ended[i]));
		}
		return list;
	}
	default:
		break;
	}
	return JS_TRUE;
}

/* __vitaWaParam(id, node, param, default, min, max, arate) */
static JSValue win_vita_wa_param(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w != NULL) {
		wa_param_range(w->c, wa_int(ctx, argc, argv, 1),
			       wa_int(ctx, argc, argv, 2),
			       (float)wa_num(ctx, argc, argv, 3),
			       (float)wa_num(ctx, argc, argv, 4),
			       (float)wa_num(ctx, argc, argv, 5),
			       argc > 6 && JS_ToBool(ctx, argv[6]));
	}
	return JS_UNDEFINED;
}

/* __vitaWaEvent(id, node, param, type, time, value, tau, curve) */
static JSValue win_vita_wa_event(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	const float *curve = NULL;
	uint32_t n = 0;

	(void)this_val;
	if (w == NULL) {
		return JS_UNDEFINED;
	}
	if (argc > 7) {
		curve = wa_view(ctx, argv[7], JS_TYPED_ARRAY_FLOAT32, &n);
	}
	wa_param_event(w->c, wa_int(ctx, argc, argv, 1),
		       wa_int(ctx, argc, argv, 2),
		       (enum wa_event)wa_int(ctx, argc, argv, 3),
		       wa_num(ctx, argc, argv, 4),
		       (float)wa_num(ctx, argc, argv, 5),
		       wa_num(ctx, argc, argv, 6), curve,
		       curve != NULL ? (int)n : 0);
	return JS_UNDEFINED;
}

/* __vitaWaValue(id, node, param) -> its value now */
static JSValue win_vita_wa_value(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w == NULL) {
		return JS_NewFloat64(ctx, 0);
	}
	return JS_NewFloat64(ctx, wa_param_value(w->c,
		wa_int(ctx, argc, argv, 1), wa_int(ctx, argc, argv, 2)));
}

/* __vitaWaSet(id, node, what, value) */
static JSValue win_vita_wa_set(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w != NULL) {
		wa_node_set(w->c, wa_int(ctx, argc, argv, 1),
			    wa_int(ctx, argc, argv, 2),
			    wa_num(ctx, argc, argv, 3));
	}
	return JS_UNDEFINED;
}

/* __vitaWaData(id, node, what, [Float32Array], length, rate) */
static JSValue win_vita_wa_data(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	float *chs[WA_MAX_CHANNELS];
	uint32_t least = 0, len;
	int n = 0;

	(void)this_val;
	if (w == NULL || argc < 6) {
		return JS_UNDEFINED;
	}
	if (JS_IsArray(argv[3])) {
		n = wa_channels(ctx, argv[3], chs, WA_MAX_CHANNELS, &least);
	}
	len = (uint32_t)wa_num(ctx, argc, argv, 4);
	if (n > 0 && len > least) {
		len = least;
	}
	wa_node_data(w->c, wa_int(ctx, argc, argv, 1),
		     wa_int(ctx, argc, argv, 2), (const float *const *)chs, n,
		     n > 0 ? len : 0, (float)wa_num(ctx, argc, argv, 5));
	return JS_UNDEFINED;
}

/* __vitaWaStart(id, node, when, offset, duration), duration < 0 none;
 * __vitaWaStop(id, node, when) */
static JSValue win_vita_wa_start(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w != NULL) {
		wa_node_start(w->c, wa_int(ctx, argc, argv, 1),
			      wa_num(ctx, argc, argv, 2),
			      wa_num(ctx, argc, argv, 3),
			      wa_num(ctx, argc, argv, 4));
	}
	return JS_UNDEFINED;
}

static JSValue win_vita_wa_stop(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w != NULL) {
		wa_node_stop(w->c, wa_int(ctx, argc, argv, 1),
			     wa_num(ctx, argc, argv, 2));
	}
	return JS_UNDEFINED;
}

/* __vitaWaRead(id, node, what, array) -> the values written: an
 * analyser's float or byte time domain or frequency data (0 to 3), or a
 * compressor's reduction (4, returned) */
static JSValue win_vita_wa_read(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	int32_t what = wa_int(ctx, argc, argv, 2);
	uint32_t n = 0;
	void *buf;

	(void)this_val;
	if (w == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	if (what == 4) {
		return JS_NewFloat64(ctx, wa_compressor_reduction(w->c,
					wa_int(ctx, argc, argv, 1)));
	}
	if (argc < 4) {
		return JS_NewInt32(ctx, 0);
	}
	buf = wa_view(ctx, argv[3], (what & 2) ? JS_TYPED_ARRAY_UINT8 :
		      JS_TYPED_ARRAY_FLOAT32, &n);
	if (buf == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	return JS_NewInt32(ctx, wa_analyser(w->c, wa_int(ctx, argc, argv, 1),
		/* 0 float time, 1 float frequency, 2 byte time, 3 byte
		 * frequency: wa_analyser's 0 time, 1 dB, 2 byte time, 3 bytes */
		what, buf, (int)n));
}

/* __vitaWaResponse(id, node, frequencies, magnitudes, phases) */
static JSValue win_vita_wa_response(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	uint32_t a = 0, b = 0, c = 0;
	float *f, *m, *p;

	(void)this_val;
	if (w == NULL || argc < 5) {
		return JS_UNDEFINED;
	}
	f = wa_view(ctx, argv[2], JS_TYPED_ARRAY_FLOAT32, &a);
	m = wa_view(ctx, argv[3], JS_TYPED_ARRAY_FLOAT32, &b);
	p = wa_view(ctx, argv[4], JS_TYPED_ARRAY_FLOAT32, &c);
	if (f != NULL && m != NULL && p != NULL) {
		uint32_t n = a < b ? a : b;

		n = n < c ? n : c;
		wa_frequency_response(w->c, wa_int(ctx, argc, argv, 1), f, m, p,
				      (int)n);
	}
	return JS_UNDEFINED;
}

/* __vitaWaRender(id, [Float32Array]): an offline context's next frames,
 * as many as the arrays hold */
static JSValue win_vita_wa_render(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	float *chs[WA_MAX_CHANNELS];
	uint32_t least = 0;
	int n;

	(void)this_val;
	if (w == NULL || !w->offline || argc < 2) {
		return JS_FALSE;
	}
	n = wa_channels(ctx, argv[1], chs, WA_MAX_CHANNELS, &least);
	if (n == 0) {
		return JS_FALSE;
	}
	return JS_NewBool(ctx, wa_render_offline(w->c, chs, least));
}

/* __vitaWaDecode(arraybuffer, rate) -> a job id; NV.__vitaWaDecoded(id,
 * [ArrayBuffer] or null, why) when it is done */
static JSValue win_vita_wa_decode(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	struct js_wadecode *d;
	size_t len = 0;
	uint8_t *data;

	(void)this_val;
	if (thread == NULL || argc < 2) {
		return JS_NewInt32(ctx, 0);
	}
	data = JS_GetArrayBuffer(ctx, &len, argv[0]);
	if (data == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_NewInt32(ctx, 0);
	}
	d = calloc(1, sizeof(*d));
	if (d == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	d->job = wa_decode_start(data, (uint32_t)len,
				 (float)wa_num(ctx, argc, argv, 1));
	if (d->job == NULL) {
		free(d);
		return JS_NewInt32(ctx, 0);
	}
	d->thread = thread;
	d->id = ++wa_next_id;
	d->next = all_wadecode;
	all_wadecode = d;
	wa_schedule(0);
	return JS_NewInt32(ctx, d->id);
}

/* __vitaWaScript(id, node, what, [Float32Array]): 1 takes a block of
 * what came in, if one has (true), 2 gives a block to go out */
static JSValue win_vita_wa_script(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	float *chs[WA_MAX_CHANNELS];
	uint32_t least = 0;
	int n;

	(void)this_val;
	if (w == NULL || argc < 4) {
		return JS_FALSE;
	}
	n = wa_channels(ctx, argv[3], chs, WA_MAX_CHANNELS, &least);
	if (n == 0 || least == 0) {
		return JS_FALSE;
	}
	if (wa_int(ctx, argc, argv, 2) == 1) {
		return JS_NewBool(ctx, wa_script_take(w->c,
			wa_int(ctx, argc, argv, 1), chs, n, (int)least) > 0);
	}
	wa_script_give(w->c, wa_int(ctx, argc, argv, 1),
		       (const float *const *)chs, n, (int)least);
	return JS_TRUE;
}

static int wa_sink(void *p, const int16_t *pcm, int frames, int rate,
		   double volume, bool muted)
{
	struct js_wasink *s = p;

	if (pcm == NULL) {
		return wa_media_room(s->c, s->node, rate);
	}
	wa_media_push(s->c, s->node, pcm, frames, rate,
		      muted ? 0.0f : (float)volume);
	return frames;
}

/* __vitaWaMedia(id, node, mediaId): a media element's sound to node */
static JSValue win_vita_wa_media(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	jsthread *thread = media_thread_of(ctx);
	struct js_media *m;
	struct js_wasink *s;

	(void)this_val;
	if (w == NULL || thread == NULL) {
		return JS_FALSE;
	}
	m = media_by_id(thread, wa_int(ctx, argc, argv, 2));
	if (m == NULL || m->player == NULL) {
		return JS_FALSE;
	}
	s = calloc(1, sizeof(*s));
	if (s == NULL) {
		return JS_FALSE;
	}
	s->c = w->c;
	s->node = wa_int(ctx, argc, argv, 1);
	mplayer_set_sink(m->player, wa_sink, s);
	free(m->sink);
	m->sink = s;
	return JS_TRUE;
}

static void wk_source_init(void);

/* the context's worklet scope, made at its first module */
static struct wk_scope *wk_of(struct js_wactx *w)
{
	if (w->wk == NULL) {
		wk_source_init();
		w->wk = wk_scope_new(w->c, w->rate);
		if (w->wk != NULL) {
			vita_log("webaudio: an AudioWorkletGlobalScope at %d Hz",
				 (int)w->rate);
		}
	}
	return w->wk;
}

/* __vitaWkAddModule(id, url, [[url, text]...], [[base, spec, url]...])
 * -> [null or why it failed, the JSON of what it registered] */
static JSValue win_vita_wk_add_module(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	struct wk_scope *s;
	const char *url;
	char *err = NULL, *reg = NULL;
	int64_t n = 0, i;
	JSValue out;

	(void)this_val;
	if (w == NULL || argc < 4 || (s = wk_of(w)) == NULL) {
		return JS_NULL;
	}
	if (JS_GetLength(ctx, argv[2], &n) == 0) {
		for (i = 0; i < n; i++) {
			JSValue e = JS_GetPropertyInt64(ctx, argv[2], i);
			JSValue u = JS_GetPropertyUint32(ctx, e, 0);
			JSValue t = JS_GetPropertyUint32(ctx, e, 1);
			const char *us = JS_ToCString(ctx, u);
			size_t tl = 0;
			const char *ts = JS_ToCStringLen(ctx, &tl, t);

			if (us != NULL && ts != NULL) {
				wk_add_source(s, us, ts, tl);
			}
			if (us) JS_FreeCString(ctx, us);
			if (ts) JS_FreeCString(ctx, ts);
			JS_FreeValue(ctx, u);
			JS_FreeValue(ctx, t);
			JS_FreeValue(ctx, e);
		}
	}
	if (JS_GetLength(ctx, argv[3], &n) == 0) {
		for (i = 0; i < n; i++) {
			JSValue e = JS_GetPropertyInt64(ctx, argv[3], i);
			const char *b, *sp, *u;
			JSValue vb = JS_GetPropertyUint32(ctx, e, 0);
			JSValue vs = JS_GetPropertyUint32(ctx, e, 1);
			JSValue vu = JS_GetPropertyUint32(ctx, e, 2);

			b = JS_ToCString(ctx, vb);
			sp = JS_ToCString(ctx, vs);
			u = JS_ToCString(ctx, vu);
			if (b != NULL && sp != NULL && u != NULL) {
				wk_add_link(s, b, sp, u);
			}
			if (b) JS_FreeCString(ctx, b);
			if (sp) JS_FreeCString(ctx, sp);
			if (u) JS_FreeCString(ctx, u);
			JS_FreeValue(ctx, vb);
			JS_FreeValue(ctx, vs);
			JS_FreeValue(ctx, vu);
			JS_FreeValue(ctx, e);
		}
	}
	JS_FreeValue(ctx, JS_GetException(ctx));
	url = JS_ToCString(ctx, argv[1]);
	if (url == NULL) {
		return JS_EXCEPTION;
	}
	err = wk_run_module(s, url, &reg);
	if (err != NULL) {
		vita_log("webaudio: the worklet module %.200s failed: %.300s",
			 url, err);
	}
	JS_FreeCString(ctx, url);
	out = JS_NewArray(ctx);
	JS_SetPropertyUint32(ctx, out, 0, err != NULL ?
			     JS_NewString(ctx, err) : JS_NULL);
	JS_SetPropertyUint32(ctx, out, 1, reg != NULL ?
			     JS_NewString(ctx, reg) : JS_NewString(ctx, "[]"));
	free(err);
	free(reg);
	wa_schedule(20);
	return out;
}

/* __vitaWkNode(id, node, name, options, [param names], [output channels])
 * -> null, or why the processor was not made */
static JSValue win_vita_wk_node(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);
	int32_t node = wa_int(ctx, argc, argv, 1);
	const char *name, *names[64];
	int out_ch[WA_MAX_CHANNELS], n_names = 0, n_out = 0, i;
	int64_t n = 0;
	struct wk_proc *proc;
	char *err = NULL;
	JSValue r;

	(void)this_val;
	if (w == NULL || argc < 6 || w->wk == NULL) {
		return JS_NewString(ctx, "no worklet scope");
	}
	if (JS_GetLength(ctx, argv[4], &n) == 0) {
		for (i = 0; i < n && i < 64; i++) {
			JSValue v = JS_GetPropertyUint32(ctx, argv[4], (uint32_t)i);

			names[n_names] = JS_ToCString(ctx, v);
			JS_FreeValue(ctx, v);
			if (names[n_names] != NULL) {
				n_names++;
			}
		}
	}
	if (JS_GetLength(ctx, argv[5], &n) == 0) {
		for (i = 0; i < n && i < WA_MAX_CHANNELS; i++) {
			JSValue v = JS_GetPropertyUint32(ctx, argv[5], (uint32_t)i);
			int32_t k = 0;

			JS_ToInt32(ctx, &k, v);
			JS_FreeValue(ctx, v);
			out_ch[n_out++] = k;
		}
	}
	JS_FreeValue(ctx, JS_GetException(ctx));
	name = JS_ToCString(ctx, argv[2]);
	if (name == NULL || !wa_node_worklet(w->c, node, n_names, out_ch,
					     n_out)) {
		if (name) JS_FreeCString(ctx, name);
		for (i = 0; i < n_names; i++) JS_FreeCString(ctx, names[i]);
		return JS_NewString(ctx, "the node could not be made");
	}
	proc = wk_processor_new(w->wk, ctx, argv[3], node, name, names,
				n_names, &err);
	JS_FreeCString(ctx, name);
	for (i = 0; i < n_names; i++) JS_FreeCString(ctx, names[i]);
	if (proc != NULL) {
		wa_node_processor(w->c, node, proc);
	}
	r = err != NULL ? JS_NewString(ctx, err) : JS_NULL;
	free(err);
	wa_schedule(20);
	return r;
}

/* __vitaWkPost(id, port, value) -> whether it cloned */
static JSValue win_vita_wk_post(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_wactx *w = wa_arg(ctx, argc, argv);

	(void)this_val;
	if (w == NULL || w->wk == NULL || argc < 3) {
		return JS_TRUE;
	}
	if (!wk_post(w->wk, ctx, argv[2], wa_int(ctx, argc, argv, 1))) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_FALSE;
	}
	wa_schedule(0);
	return JS_TRUE;
}

static const struct {
	const char *name;
	JSCFunction *fn;
	int len;
} wa_natives[] = {
	{ "__vitaWkAddModule", win_vita_wk_add_module, 4 },
	{ "__vitaWkNode", win_vita_wk_node, 6 },
	{ "__vitaWkPost", win_vita_wk_post, 3 },
	{ "__vitaWaNew", win_vita_wa_new, 4 },
	{ "__vitaWaClose", win_vita_wa_close, 1 },
	{ "__vitaWaRun", win_vita_wa_run, 2 },
	{ "__vitaWaTime", win_vita_wa_time, 2 },
	{ "__vitaWaNode", win_vita_wa_node, 5 },
	{ "__vitaWaOp", win_vita_wa_op, 7 },
	{ "__vitaWaParam", win_vita_wa_param, 7 },
	{ "__vitaWaEvent", win_vita_wa_event, 8 },
	{ "__vitaWaValue", win_vita_wa_value, 3 },
	{ "__vitaWaSet", win_vita_wa_set, 4 },
	{ "__vitaWaData", win_vita_wa_data, 6 },
	{ "__vitaWaStart", win_vita_wa_start, 5 },
	{ "__vitaWaStop", win_vita_wa_stop, 3 },
	{ "__vitaWaRead", win_vita_wa_read, 4 },
	{ "__vitaWaResponse", win_vita_wa_response, 5 },
	{ "__vitaWaRender", win_vita_wa_render, 2 },
	{ "__vitaWaDecode", win_vita_wa_decode, 2 },
	{ "__vitaWaScript", win_vita_wa_script, 4 },
	{ "__vitaWaMedia", win_vita_wa_media, 3 },
};

/* __vitaMseOpen(el, isVideo) -> id, or 0: a player for a MediaSource
 * the element's resource selection found at an object URL */
static JSValue win_vita_mse_open(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	struct dom_node *node;
	struct js_media *m;

	(void)this_val;
	if (argc < 2 || thread == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	m = calloc(1, sizeof(*m));
	if (m == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	m->thread = thread;
	m->id = ++media_next_id;
	m->node = node;
	dom_node_ref(node);
	m->video = JS_ToBool(ctx, argv[1]);
	m->preload = 2;
	m->mse = mse_source_new();
#ifdef VITASURF_GPU_VIDEO
	media_gpu_setup();
#endif
	m->player = m->mse != NULL ? mplayer_new_mse(m->mse) : NULL;
	if (m->player == NULL) {
		media_free(m);
		return JS_NewInt32(ctx, 0);
	}
	m->last_ready = -1;
	m->next = all_media;
	all_media = m;
	media_opened++;
	vita_log("media: a Media Source attached to a%s", m->video ?
		 " video" : "n audio element");
	media_schedule(0);
	return JS_NewInt32(ctx, m->id);
}

static struct mse_buffer *mse_buf_arg(JSContext *ctx, struct js_media *m,
				      int argc, JSValueConst *argv)
{
	int32_t h = 0;

	if (m == NULL || m->mse == NULL || argc < 2 ||
	    JS_ToInt32(ctx, &h, argv[1]) != 0 || h < 1 || h > 4) {
		return NULL;
	}
	return m->bufs[h - 1];
}

static int64_t secs_to_us(double v)
{
	if (v != v) {
		return -1;
	}
	if (v >= 9.2e12) {
		return INT64_MAX;
	}
	if (v <= -9.2e12) {
		return INT64_MIN;
	}
	return (int64_t)(v * 1e6 + (v >= 0 ? 0.5 : -0.5));
}

/* __vitaMseAddBuffer(id, type) -> handle, or 0 */
static JSValue win_vita_mse_add(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	const char *type;
	int i;

	(void)this_val;
	if (m == NULL || m->mse == NULL || argc < 2) {
		return JS_NewInt32(ctx, 0);
	}
	type = JS_ToCString(ctx, argv[1]);
	if (type == NULL) {
		return JS_EXCEPTION;
	}
	for (i = 0; i < 4; i++) {
		if (m->bufs[i] == NULL) {
			/* Chrome's quotas for a device with little memory:
			 * video 24 MB, audio 4 MB */
			bool audio = strncasecmp(type, "audio/", 6) == 0;

			m->bufs[i] = mse_buffer_new(m->mse, type, audio ?
						    4u * 1024 * 1024 :
						    24u * 1024 * 1024);
			JS_FreeCString(ctx, type);
			return JS_NewInt32(ctx, m->bufs[i] != NULL ? i + 1 : 0);
		}
	}
	JS_FreeCString(ctx, type);
	return JS_NewInt32(ctx, 0);
}

/* __vitaMseRemoveBuffer(id, handle) */
static JSValue win_vita_mse_remove_buffer(JSContext *ctx,
					  JSValueConst this_val, int argc,
					  JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	struct mse_buffer *b = mse_buf_arg(ctx, m, argc, argv);
	int i;

	(void)this_val;
	if (b != NULL) {
		for (i = 0; i < 4; i++) {
			if (m->bufs[i] == b) {
				m->bufs[i] = NULL;
			}
		}
		mse_buffer_free(b);
	}
	return JS_UNDEFINED;
}

/* __vitaMseAppend(id, handle, buffer) -> [0 ok, 1 decode error, 2 quota
 * exceeded, why] */
static JSValue win_vita_mse_append(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	struct mse_buffer *b = mse_buf_arg(ctx, m, argc, argv);
	uint8_t *data;
	size_t len = 0, off = 0, bpe = 0;
	JSValue ab = JS_UNDEFINED, r;
	char why[96] = "";
	enum mse_result res = MSE_DECODE_ERROR;

	(void)this_val;
	if (b == NULL || argc < 3) {
		return JS_NULL;
	}
	/* a view is asked for its buffer without an ArrayBuffer's read
	   throwing first, which the log reported as an error for every
	   segment YouTube appends (VitaSurf) */
	data = JS_IsArrayBuffer(argv[2]) ?
		JS_GetArrayBuffer(ctx, &len, argv[2]) : NULL;
	if (data == NULL && JS_GetTypedArrayType(argv[2]) >= 0) {
		ab = JS_GetTypedArrayBuffer(ctx, argv[2], &off, &len, &bpe);
		if (JS_IsException(ab)) {
			JS_FreeValue(ctx, JS_GetException(ctx));
			ab = JS_UNDEFINED;
		} else {
			size_t whole = 0;

			data = JS_GetArrayBuffer(ctx, &whole, ab);
			if (data != NULL) {
				data += off;
			}
		}
	}
	if (data != NULL || len == 0) {
		uint64_t t0 = now_ms();

		res = mse_append(b, data, (uint32_t)len,
				 (int64_t)(m->st.current_time * 1e6), why,
				 sizeof(why));
		m->appends++;
		m->append_kb += (unsigned int)((len + 1023) / 1024);
		if (res == MSE_DECODE_ERROR) {
			m->append_failed++;
		} else if (res == MSE_QUOTA) {
			m->append_full++;
		}
		if (now_ms() - t0 > 50) {
			vita_log("media: an append of %u KB took %u ms",
				 (unsigned int)(len / 1024),
				 (unsigned int)(now_ms() - t0));
		}
	}
	JS_FreeValue(ctx, ab);
	if (res == MSE_DECODE_ERROR) {
		vita_log("media: an append failed: %s", why);
	}
	media_schedule(0);
	r = JS_NewArray(ctx);
	JS_SetPropertyUint32(ctx, r, 0, JS_NewInt32(ctx, (int)res));
	JS_SetPropertyUint32(ctx, r, 1, JS_NewString(ctx, why));
	return r;
}

/* __vitaMseOp(id, handle, what, a, b): 1 abort, 2 remove a..b,
 * 3 timestampOffset a, 4 sequence a, 5 append window a..b, 6 duration a
 * (handle 0), 7 ended a (handle 0) */
static JSValue win_vita_mse_op(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	struct mse_buffer *b = mse_buf_arg(ctx, m, argc, argv);
	int32_t what = 0;
	double a = 0, z = 0;

	(void)this_val;
	if (m == NULL || m->mse == NULL || argc < 3) {
		return JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &what, argv[2]);
	if (argc > 3) JS_ToFloat64(ctx, &a, argv[3]);
	if (argc > 4) JS_ToFloat64(ctx, &z, argv[4]);
	switch (what) {
	case 1:
		if (b) mse_reset_parser(b);
		break;
	case 2:
		if (b) mse_remove(b, secs_to_us(a), secs_to_us(z));
		break;
	case 3:
		if (b) mse_set_offset(b, secs_to_us(a));
		break;
	case 4:
		if (b) mse_set_sequence(b, a != 0);
		break;
	case 5:
		if (b) mse_set_window(b, secs_to_us(a), secs_to_us(z));
		break;
	case 6:
		mse_set_duration(m->mse, secs_to_us(a));
		break;
	case 7:
		mse_set_ended(m->mse, a != 0);
		break;
	default:
		break;
	}
	media_schedule(0);
	return JS_UNDEFINED;
}

/* __vitaMseGet(id, handle, what): 1 timestampOffset, 2 the buffer's
 * ranges (the source's with handle 0) as [start, end, ...], 3 the
 * highest end, 4 whether it has had its first initialization segment */
static JSValue win_vita_mse_get(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	struct mse_buffer *b = mse_buf_arg(ctx, m, argc, argv);
	int32_t what = 0;

	(void)this_val;
	if (m == NULL || m->mse == NULL || argc < 3) {
		return JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &what, argv[2]);
	switch (what) {
	case 1:
		return JS_NewFloat64(ctx, b ? mse_get_offset(b) / 1e6 : 0);
	case 2: {
		int64_t r[2 * 64];
		int n = b ? mse_buffer_ranges(b, r, 64) :
			mse_source_ranges(m->mse, r, 64), i;
		JSValue arr = JS_NewArray(ctx);

		for (i = 0; i < 2 * n; i++) {
			JS_SetPropertyUint32(ctx, arr, (uint32_t)i,
					     JS_NewFloat64(ctx, r[i] / 1e6));
		}
		return arr;
	}
	case 3:
		return JS_NewFloat64(ctx, mse_highest_end(m->mse) / 1e6);
	case 4:
		return JS_NewBool(ctx, b != NULL && mse_buffer_initialised(b));
	case 5: {
		int64_t d = mse_duration(m->mse);

		if (d < 0) {
			return JS_NewFloat64(ctx, NAN);
		}
		return JS_NewFloat64(ctx, d == INT64_MAX ? INFINITY : d / 1e6);
	}
	case 6: {
		/* init data an initialization segment's pssh boxes gave,
		 * for the element's encrypted event, or null */
		uint8_t *data;
		uint32_t len;
		JSValue ab;

		if (!mse_take_init_data(m->mse, &data, &len)) {
			return JS_NULL;
		}
		ab = JS_NewArrayBufferCopy(ctx, data, len);
		free(data);
		return ab;
	}
	case 7:
		return JS_NewBool(ctx, mse_waiting_for_key(m->mse));
	default:
		return JS_UNDEFINED;
	}
}

/* __vitaMseKey(id, kid, key): a usable content key a MediaKeys has, for
 * the source attached to the element (Encrypted Media Extensions); the
 * key goes no further than the source's table */
static JSValue win_vita_mse_key(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	uint8_t *kid, *key;
	size_t kl = 0, ky = 0;

	(void)this_val;
	if (m == NULL || m->mse == NULL || argc < 3) {
		return JS_FALSE;
	}
	kid = JS_GetArrayBuffer(ctx, &kl, argv[1]);
	key = JS_GetArrayBuffer(ctx, &ky, argv[2]);
	if (kid == NULL || key == NULL || kl != 16 || ky != 16) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_FALSE;
	}
	mse_add_key(m->mse, kid, key);
	media_schedule(0);
	return JS_TRUE;
}

/* __vitaMediaOpenBytes(el, arrayBuffer, isVideo) -> id: a Blob's bytes,
 * played as a fetched resource is, with nothing to fetch */
static JSValue win_vita_media_open_bytes(JSContext *ctx, JSValueConst this_val,
					 int argc, JSValueConst *argv)
{
	jsthread *thread = media_thread_of(ctx);
	struct dom_node *node;
	struct js_media *m;
	uint8_t *data;
	size_t len = 0;

	(void)this_val;
	if (argc < 3 || thread == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	data = JS_GetArrayBuffer(ctx, &len, argv[1]);
	if (node == NULL || data == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return JS_NewInt32(ctx, 0);
	}
	m = calloc(1, sizeof(*m));
	if (m == NULL) {
		return JS_NewInt32(ctx, 0);
	}
	m->thread = thread;
	m->id = ++media_next_id;
	m->node = node;
	dom_node_ref(node);
	m->video = JS_ToBool(ctx, argv[2]);
	m->preload = 2;
	/* the whole of it, held as it is */
	m->store = bytestore_new((uint32_t)len + 2 * BYTESTORE_BLOCK);
	if (m->store != NULL) {
		bytestore_write(m->store, 0, data, (uint32_t)len);
		bytestore_set_size(m->store, (int64_t)len);
#ifdef VITASURF_GPU_VIDEO
		media_gpu_setup();
#endif
		m->player = mplayer_new(m->store);
	}
	if (m->player == NULL) {
		media_free(m);
		return JS_NewInt32(ctx, 0);
	}
	m->loaded_all = true;
	m->last_ready = -1;
	m->next = all_media;
	all_media = m;
	media_opened++;
	vita_log("media: a blob of %u KB", (unsigned int)(len / 1024));
	media_schedule(0);
	return JS_NewInt32(ctx, m->id);
}

/* __vitaMediaClose(id) */
static JSValue win_vita_media_close(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);

	(void)this_val;
	if (m != NULL) {
		media_remove(m);
	}
	return JS_UNDEFINED;
}

/* __vitaMediaControl(id, what, value[, muted]): 1 play, 2 pause, 3 seek
 * to value seconds, 4 volume value (muted), 5 rate value, 6 preload */
static JSValue win_vita_media_control(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);
	int32_t what = 0;
	double v = 0;

	(void)this_val;
	if (m == NULL || argc < 3) {
		return JS_UNDEFINED;
	}
	JS_ToInt32(ctx, &what, argv[1]);
	JS_ToFloat64(ctx, &v, argv[2]);
	switch (what) {
	case 1:
		m->playing = true;
		m->started = true;
		mplayer_play(m->player);
		m->last_update_ms = now_ms();
		break;
	case 2:
		m->playing = false;
		mplayer_pause(m->player);
		break;
	case 3:
		m->started = true;
		mplayer_seek(m->player, v);
		break;
	case 4:
		mplayer_volume(m->player, v,
			       argc > 3 && JS_ToBool(ctx, argv[3]));
		break;
	case 5:
		mplayer_rate(m->player, v);
		break;
	case 6:
		m->preload = (int)v;
		break;
	case 7: {
		/* a tap on it: whether its controls were there to take it */
		struct js_media_ui ui;
		bool hidden = js_media_ui(m->node, &ui) && ui.controls_hidden;

		m->touched_ms = now_ms();
		media_redraw(m);
		return JS_NewBool(ctx, !hidden);
	}
	default:
		break;
	}
	media_redraw(m);
	media_schedule(0);
	return JS_UNDEFINED;
}

/* __vitaMediaTime(id) -> currentTime, from the player now */
static JSValue win_vita_media_time(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	struct js_media *m = media_arg(ctx, argc, argv);

	(void)this_val;
	if (m == NULL) {
		return JS_NewFloat64(ctx, 0);
	}
	return JS_NewFloat64(ctx, m->st.current_time);
}

/* __vitaMediaCanPlay(type, mse) -> 0, 1 or 2 */
static JSValue win_vita_media_can_play(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	const char *type;
	int v;

	(void)this_val;
	if (argc < 1) {
		return JS_NewInt32(ctx, 0);
	}
	type = JS_ToCString(ctx, argv[0]);
	if (type == NULL) {
		return JS_EXCEPTION;
	}
	v = codec_can_play(type, argc > 1 && JS_ToBool(ctx, argv[1]));
	JS_FreeCString(ctx, type);
	return JS_NewInt32(ctx, v);
}


/* ------------------------------------------------------------------------ */
/* Canvas                                                                    */

/**
 * The drawing surface of the canvas element in argv[0] (VitaSurf).
 *
 * Its size is the width and height attributes, which is what the page
 * draws in, whatever size CSS gives the element on the screen.
 */
static struct vita_canvas *canvas_of(JSContext *ctx, JSValueConst v)
{
	struct dom_node *node = JS_GetOpaque(v, node_class_id);
	dom_string *attr = NULL;
	long width = 300, height = 150;

	(void) ctx;
	if (node == NULL) {
		return NULL;
	}

	if (dom_element_get_attribute(node, corestring_dom_width, &attr) ==
			DOM_NO_ERR && attr != NULL) {
		width = strtol(dom_string_data(attr), NULL, 10);
		dom_string_unref(attr);
	}
	attr = NULL;
	if (dom_element_get_attribute(node, corestring_dom_height, &attr) ==
			DOM_NO_ERR && attr != NULL) {
		height = strtol(dom_string_data(attr), NULL, 10);
		dom_string_unref(attr);
	}

	return vita_canvas_get(node, (int) width, (int) height);
}


/**
 * Read the points of a path out of a Float64Array.
 *
 * The context flattens curves and applies its transform before it gets
 * here, so a path is only ever points and the counts that say where one
 * subpath ends and the next starts.
 */
static double *canvas_points(JSContext *ctx, JSValueConst v, int *n_out)
{
	size_t byte_offset = 0, byte_length = 0, bytes_per = 0;
	JSValue buffer;
	uint8_t *bytes;
	size_t size = 0;

	buffer = JS_GetTypedArrayBuffer(ctx, v, &byte_offset, &byte_length,
					&bytes_per);
	if (JS_IsException(buffer)) {
		return NULL;
	}
	bytes = JS_GetArrayBuffer(ctx, &size, buffer);
	JS_FreeValue(ctx, buffer);
	if (bytes == NULL || bytes_per != sizeof(double)) {
		return NULL;
	}

	*n_out = (int) (byte_length / sizeof(double));

	return (double *) (bytes + byte_offset);
}


/**
 * Read what a fill or a stroke should lay down.
 *
 * A plain number is one colour. A gradient arrives as an array the
 * context has already put through its transform:
 *
 *   [kind, x0, y0, r0, x1, y1, r1, angle, offset, colour, ...]
 *
 * The stops are allocated here and belong to the caller.
 */
static bool canvas_paint_of(JSContext *ctx, JSValueConst v,
			    struct vita_canvas_paint *paint,
			    struct vita_canvas_stop **stops_out)
{
	uint32_t length = 0, i;
	int32_t kind = 0;
	struct vita_canvas_stop *stops;
	int n_stops;

	memset(paint, 0, sizeof(*paint));
	*stops_out = NULL;

	if (JS_IsArray(v) == false) {
		uint32_t colour = 0;

		if (JS_ToUint32(ctx, &colour, v) != 0) {
			return false;
		}
		paint->kind = CANVAS_PAINT_SOLID;
		paint->rgba = colour;
		return true;
	}

	{
		JSValue len = JS_GetPropertyStr(ctx, v, "length");

		if (JS_ToUint32(ctx, &length, len) != 0) {
			length = 0;
		}
		JS_FreeValue(ctx, len);
	}
	/* eight numbers of geometry, then a pair for each stop */
	if (length < 8 || (length - 8) % 2 != 0 || length > 8 + 2 * 256) {
		return false;
	}

	{
		JSValue item = JS_GetPropertyUint32(ctx, v, 0);

		JS_ToInt32(ctx, &kind, item);
		JS_FreeValue(ctx, item);
	}
	if (kind < CANVAS_PAINT_LINEAR || kind > CANVAS_PAINT_CONIC) {
		return false;
	}
	paint->kind = (enum vita_canvas_paint_kind) kind;

	{
		double *slot[7];
		int k;

		slot[0] = &paint->x0; slot[1] = &paint->y0;
		slot[2] = &paint->r0; slot[3] = &paint->x1;
		slot[4] = &paint->y1; slot[5] = &paint->r1;
		slot[6] = &paint->angle;
		for (k = 0; k < 7; k++) {
			JSValue item = JS_GetPropertyUint32(ctx, v,
							    (uint32_t) k + 1);

			JS_ToFloat64(ctx, slot[k], item);
			JS_FreeValue(ctx, item);
		}
	}

	n_stops = (int) ((length - 8) / 2);
	if (n_stops == 0) {
		/* a gradient with no stops paints nothing at all */
		paint->kind = CANVAS_PAINT_SOLID;
		paint->rgba = 0;
		return true;
	}

	stops = malloc((size_t) n_stops * sizeof(*stops));
	if (stops == NULL) {
		return false;
	}
	for (i = 0; i < (uint32_t) n_stops; i++) {
		JSValue off = JS_GetPropertyUint32(ctx, v, 8 + i * 2);
		JSValue col = JS_GetPropertyUint32(ctx, v, 9 + i * 2);
		uint32_t rgba = 0;
		double offset = 0;

		JS_ToFloat64(ctx, &offset, off);
		JS_ToUint32(ctx, &rgba, col);
		JS_FreeValue(ctx, off);
		JS_FreeValue(ctx, col);
		stops[i].offset = offset;
		stops[i].rgba = rgba;
	}

	paint->stops = stops;
	paint->n_stops = n_stops;
	*stops_out = stops;

	return true;
}


/**
 * The pixels of a node a page wants to draw from.
 *
 * A canvas gives up its own bitmap; anything else -- an image, and that
 * is what a page draws -- gives up the bitmap its layout box holds, so
 * only an image that has finished loading can be drawn.
 */
static bool canvas_image_of(JSContext *ctx, JSValueConst v,
			    struct vita_canvas_image *img)
{
	struct dom_node *node = JS_GetOpaque(v, node_class_id);
	struct vita_canvas *canvas;
	struct bitmap *bitmap;
	struct box *box;
	dom_string *name = NULL;
	bool is_canvas = false;

	if (node == NULL) {
		return false;
	}

	if (dom_node_get_node_name(node, &name) == DOM_NO_ERR &&
			name != NULL) {
		is_canvas = strcasecmp(dom_string_data(name), "canvas") == 0;
		dom_string_unref(name);
	}

	if (is_canvas) {
		canvas = canvas_of(ctx, v);
		return canvas != NULL && vita_canvas_as_image(canvas, img);
	}

	box = box_for_node(node);
	if (box == NULL || box->object == NULL) {
		return false;
	}
	bitmap = content_get_bitmap(box->object);
	if (bitmap == NULL) {
		return false;
	}

	return vita_canvas_image_of_bitmap(bitmap, img);
}



/**
 * __vitaCanvasPath(node, points, counts, colour, mode, lineWidth)
 *
 * mode 0 fills by the nonzero rule, 1 by even-odd, 2 strokes.
 */
static JSValue win_vita_canvas_path(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas *canvas;
	struct vita_canvas_paint paint;
	struct vita_canvas_stop *stops = NULL;
	double *points;
	int *counts = NULL, *owned = NULL;
	int32_t mode = 0;
	double line_width = 1;
	int n_points = 0;
	uint32_t n_sub = 0, i;
	int total = 0;

	(void) this_val;
	if (argc < 5) {
		return JS_UNDEFINED;
	}

	canvas = canvas_of(ctx, argv[0]);
	if (canvas == NULL) {
		return JS_UNDEFINED;
	}

	points = canvas_points(ctx, argv[1], &n_points);
	if (points == NULL || n_points < 4) {
		return JS_UNDEFINED;
	}

	if (canvas_paint_of(ctx, argv[3], &paint, &stops) == false ||
	    JS_ToInt32(ctx, &mode, argv[4]) != 0) {
		free(stops);
		return JS_UNDEFINED;
	}
	if (argc > 5) {
		JS_ToFloat64(ctx, &line_width, argv[5]);
	}

	if (JS_GetTypedArrayType(argv[2]) == JS_TYPED_ARRAY_INT32) {
		/* the context keeps its counts in an Int32Array, read in
		   place */
		size_t byte_offset = 0, byte_length = 0, bytes_per = 0;
		size_t size = 0;
		JSValue buffer = JS_GetTypedArrayBuffer(ctx, argv[2],
				&byte_offset, &byte_length, &bytes_per);
		uint8_t *bytes;

		if (JS_IsException(buffer)) {
			free(stops);
			return JS_EXCEPTION;
		}
		bytes = JS_GetArrayBuffer(ctx, &size, buffer);
		JS_FreeValue(ctx, buffer);
		if (bytes == NULL || bytes_per != sizeof(int32_t)) {
			free(stops);
			return JS_UNDEFINED;
		}
		counts = (int *) (void *) (bytes + byte_offset);
		n_sub = (uint32_t) (byte_length / sizeof(int32_t));
	} else {
		JSValue len = JS_GetPropertyStr(ctx, argv[2], "length");

		if (JS_ToUint32(ctx, &n_sub, len) != 0) {
			n_sub = 0;
		}
		JS_FreeValue(ctx, len);
		if (n_sub == 0 || n_sub > (uint32_t) n_points) {
			free(stops);
			return JS_UNDEFINED;
		}
		counts = owned = malloc(n_sub * sizeof(*counts));
		if (counts == NULL) {
			free(stops);
			return JS_UNDEFINED;
		}
		for (i = 0; i < n_sub; i++) {
			JSValue item = JS_GetPropertyUint32(ctx, argv[2], i);
			int32_t count = 0;

			JS_ToInt32(ctx, &count, item);
			JS_FreeValue(ctx, item);
			counts[i] = count;
		}
	}
	for (i = 0; i < n_sub; i++) {
		if (counts[i] < 0 || counts[i] > n_points) {
			total = -1;
			break;
		}
		total += counts[i];
		if (total * 2 > n_points) {
			break;
		}
	}
	if (n_sub == 0 || total < 0 || total * 2 > n_points) {
		free(owned);
		free(stops);
		return JS_UNDEFINED;
	}

	if (mode == 2) {
		vita_canvas_stroke_path(canvas, points, counts, (int) n_sub,
					&paint, line_width);
	} else {
		vita_canvas_fill_path(canvas, points, counts, (int) n_sub,
				      &paint, mode == 1);
	}
	vita_canvas_finish(canvas);
	free(owned);
	free(stops);

	return JS_UNDEFINED;
}


/**
 * __vitaCanvasText(node, x, y, text, colour, sizePx, family, weight,
 *                  italic, align, baseline)
 */
static JSValue win_vita_canvas_text(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas *canvas;
	struct vita_canvas_paint paint;
	struct vita_canvas_stop *stops = NULL;
	const char *text;
	size_t len = 0;
	double x = 0, y = 0, size_px = 10;
	int32_t family = 0, weight = 400, italic = 0, align = 0, baseline = 0;

	(void) this_val;
	if (argc < 6) {
		return JS_UNDEFINED;
	}
	canvas = canvas_of(ctx, argv[0]);
	if (canvas == NULL) {
		return JS_UNDEFINED;
	}

	JS_ToFloat64(ctx, &x, argv[1]);
	JS_ToFloat64(ctx, &y, argv[2]);
	text = JS_ToCStringLen(ctx, &len, argv[3]);
	if (text == NULL) {
		return JS_UNDEFINED;
	}
	if (canvas_paint_of(ctx, argv[4], &paint, &stops) == false) {
		JS_FreeCString(ctx, text);
		return JS_UNDEFINED;
	}
	JS_ToFloat64(ctx, &size_px, argv[5]);
	if (argc > 6) JS_ToInt32(ctx, &family, argv[6]);
	if (argc > 7) JS_ToInt32(ctx, &weight, argv[7]);
	if (argc > 8) JS_ToInt32(ctx, &italic, argv[8]);
	if (argc > 9) JS_ToInt32(ctx, &align, argv[9]);
	if (argc > 10) JS_ToInt32(ctx, &baseline, argv[10]);

	vita_canvas_text(canvas, x, y, text, (unsigned int) len, size_px,
			 family, weight, italic != 0, &paint, align, baseline);
	vita_canvas_finish(canvas);
	JS_FreeCString(ctx, text);
	free(stops);

	return JS_UNDEFINED;
}


/** __vitaCanvasMeasure(text, sizePx, family, weight, italic) */
static JSValue win_vita_canvas_measure(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	C_WHERE;
	const char *text;
	size_t len = 0;
	double size_px = 10, width;
	int32_t family = 0, weight = 400, italic = 0;

	(void) this_val;
	if (argc < 2) {
		return JS_NewFloat64(ctx, 0);
	}
	text = JS_ToCStringLen(ctx, &len, argv[0]);
	if (text == NULL) {
		return JS_NewFloat64(ctx, 0);
	}
	JS_ToFloat64(ctx, &size_px, argv[1]);
	if (argc > 2) JS_ToInt32(ctx, &family, argv[2]);
	if (argc > 3) JS_ToInt32(ctx, &weight, argv[3]);
	if (argc > 4) JS_ToInt32(ctx, &italic, argv[4]);

	width = vita_canvas_text_width(text, (unsigned int) len, size_px,
				       family, weight, italic != 0);
	JS_FreeCString(ctx, text);

	return JS_NewFloat64(ctx, width);
}


/** __vitaCanvasClear(node, x, y, w, h) */
static JSValue win_vita_canvas_clear(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas *canvas;
	double v[4] = { 0, 0, 0, 0 };
	int i;

	(void) this_val;
	if (argc < 5) {
		return JS_UNDEFINED;
	}
	canvas = canvas_of(ctx, argv[0]);
	if (canvas == NULL) {
		return JS_UNDEFINED;
	}
	for (i = 0; i < 4; i++) {
		JS_ToFloat64(ctx, &v[i], argv[i + 1]);
	}
	vita_canvas_clear_rect(canvas, v[0], v[1], v[2], v[3]);
	vita_canvas_finish(canvas);

	return JS_UNDEFINED;
}


/**
 * __vitaCanvasImageSize(node): [width, height] of what a page would
 * draw from that node, or null if there is nothing to draw yet.
 */
static JSValue win_vita_canvas_image_size(JSContext *ctx,
					  JSValueConst this_val,
					  int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas_image img;
	JSValue arr;

	(void) this_val;
	if (argc < 1 || canvas_image_of(ctx, argv[0], &img) == false) {
		return JS_NULL;
	}

	arr = JS_NewArray(ctx);
	set_index(ctx, arr, 0, img.width);
	set_index(ctx, arr, 1, img.height);

	return arr;
}


/**
 * __vitaCanvasImage(dst, src, sx, sy, sw, sh, m, alpha, smooth)
 *
 * m is the six numbers that map the unit square onto where the image
 * goes, so the context's rotation and scale come along with it.
 */
static JSValue win_vita_canvas_image(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas *canvas;
	struct vita_canvas_image img;
	double s[4] = { 0, 0, 0, 0 };
	double m[6] = { 1, 0, 0, 1, 0, 0 };
	double alpha = 1;
	int32_t smooth = 1;
	int i;

	(void) this_val;
	if (argc < 7) {
		return JS_UNDEFINED;
	}
	/*
	 * The source is read first: one canvas surface is described at a
	 * time, and asking for the destination would forget the source.
	 * The image keeps its own pointers, so it survives that.
	 */
	if (canvas_image_of(ctx, argv[1], &img) == false) {
		return JS_UNDEFINED;
	}
	canvas = canvas_of(ctx, argv[0]);
	if (canvas == NULL) {
		return JS_UNDEFINED;
	}

	for (i = 0; i < 4; i++) {
		JS_ToFloat64(ctx, &s[i], argv[i + 2]);
	}
	for (i = 0; i < 6; i++) {
		JSValue item = JS_GetPropertyUint32(ctx, argv[6],
						    (uint32_t) i);

		JS_ToFloat64(ctx, &m[i], item);
		JS_FreeValue(ctx, item);
	}
	if (argc > 7) JS_ToFloat64(ctx, &alpha, argv[7]);
	if (argc > 8) JS_ToInt32(ctx, &smooth, argv[8]);

	vita_canvas_draw_image(canvas, &img, s[0], s[1], s[2], s[3], m,
			       alpha, smooth != 0);
	vita_canvas_finish(canvas);

	return JS_UNDEFINED;
}


/**
 * __vitaCanvasRead(node, x, y, w, h): the pixels, as getImageData wants
 * them, in an ArrayBuffer the caller wraps.
 */
static JSValue win_vita_canvas_read(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas *canvas;
	unsigned char *pixels;
	int32_t v[4] = { 0, 0, 0, 0 };
	JSValue buffer;
	int i;

	(void) this_val;
	if (argc < 5) {
		return JS_NULL;
	}
	canvas = canvas_of(ctx, argv[0]);
	if (canvas == NULL) {
		return JS_NULL;
	}
	for (i = 0; i < 4; i++) {
		JS_ToInt32(ctx, &v[i], argv[i + 1]);
	}
	/*
	 * The buffer is made twice over, once here and once as the array
	 * the script gets, so a read is capped at a megapixel: four
	 * megabytes of the Vita's heap is already more than a page has
	 * any business asking for in one call.
	 */
	if (v[2] <= 0 || v[3] <= 0 ||
	    (long) v[2] * (long) v[3] > 1024L * 1024L) {
		return JS_NULL;
	}

	pixels = malloc((size_t) v[2] * (size_t) v[3] * 4);
	if (pixels == NULL) {
		return JS_NULL;
	}
	vita_canvas_read_pixels(canvas, v[0], v[1], v[2], v[3], pixels);

	buffer = JS_NewArrayBufferCopy(ctx, pixels,
				       (size_t) v[2] * (size_t) v[3] * 4);
	free(pixels);

	return buffer;
}


/**
 * __vitaCanvasWrite(node, bytes, inW, inH, sx, sy, sw, sh, dx, dy)
 */
static JSValue win_vita_canvas_write(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	struct vita_canvas *canvas;
	size_t byte_offset = 0, byte_length = 0, bytes_per = 0;
	int32_t v[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	JSValue buffer;
	uint8_t *bytes;
	size_t size = 0;
	int i;

	(void) this_val;
	if (argc < 10) {
		return JS_UNDEFINED;
	}
	canvas = canvas_of(ctx, argv[0]);
	if (canvas == NULL) {
		return JS_UNDEFINED;
	}
	for (i = 0; i < 8; i++) {
		JS_ToInt32(ctx, &v[i], argv[i + 2]);
	}

	buffer = JS_GetTypedArrayBuffer(ctx, argv[1], &byte_offset,
					&byte_length, &bytes_per);
	if (JS_IsException(buffer)) {
		return JS_UNDEFINED;
	}
	bytes = JS_GetArrayBuffer(ctx, &size, buffer);
	JS_FreeValue(ctx, buffer);
	if (bytes == NULL || bytes_per != 1 || v[0] <= 0 || v[1] <= 0 ||
	    byte_length < (size_t) v[0] * (size_t) v[1] * 4) {
		return JS_UNDEFINED;
	}

	vita_canvas_write_pixels(canvas, bytes + byte_offset, v[0], v[1],
				 v[2], v[3], v[4], v[5], v[6], v[7]);
	vita_canvas_finish(canvas);

	return JS_UNDEFINED;
}


/*
 * The address an <img> shows (VitaSurf), as its srcset, sizes and
 * <picture> choose it, for currentSrc; null for an element of another
 * document than the window's.
 */
static JSValue win_vita_current_src(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct dom_document *doc = NULL;
	nsurl *url = NULL;
	JSValue r;

	(void)this_val;
	if (argc < 1 || thread == NULL || thread->htmlc == NULL) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NULL;
	}
	if (dom_node_get_owner_document(node, &doc) != DOM_NO_ERR ||
	    doc == NULL) {
		return JS_NULL;
	}
	dom_node_unref(doc);
	if ((struct dom_node *)doc != (struct dom_node *)thread->htmlc->document) {
		return JS_NULL;
	}
	if (html_image_source(thread->htmlc, node, &url) != NSERROR_OK ||
	    url == NULL) {
		return JS_NewString(ctx, "");
	}
	r = JS_NewStringLen(ctx, nsurl_access(url), nsurl_length(url));
	nsurl_unref(url);
	return r;
}


static JSValue win_vita_box(JSContext *ctx, JSValueConst this_val,
			    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct box *box;
	int x, y, cw, ch, sw, sh;
	JSValue arr;

	(void)this_val;
	if (argc < 1 || thread == NULL) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NULL;
	}
	/* a second argument that is true reads the layout as it is: the
	 * IntersectionObserver's own polling, which must not force one */
	if (argc < 2 || !JS_ToBool(ctx, argv[1])) {
		layout_flush_node(thread, node);
	}
	if (!layout_current(thread)) {
		return JS_NULL;
	}
	box = box_for_node(node);
	if (box == NULL || (box->flags & DISPLAY_CONTENTS)) {
		/* display: contents lays out nothing of its own */
		return JS_NULL;
	}
	box_coords(box, &x, &y);
	/* in a fixed box, where layout put it against the viewport: the
	 * shifts the last redraw gave the fixed box and the sticky boxes
	 * above it are not the page's to see (VitaSurf); CNN's header
	 * ad, fixed inside a sticky header, read as far down as the page
	 * had scrolled */
	{
		const struct box *f, *a;

		for (f = box; f != NULL; f = f->parent) {
			if (f->style != NULL && !(f->flags & ANCHORED) &&
			    css_computed_position(f->style) ==
					CSS_POSITION_FIXED)
				break;
		}
		for (a = f; a != NULL; a = a->parent) {
			x -= a->sticky_dx;
			y -= a->sticky_dy;
		}
		/* nor is what a scrolling box above it is scrolled by: a
		 * fixed box stays where the viewport has it (VitaSurf) */
		for (a = f != NULL ? f->parent : NULL; a != NULL;
		     a = a->parent) {
			x += scrollbar_get_offset(a->scroll_x);
			y += scrollbar_get_offset(a->scroll_y);
		}
	}
	cw = box->padding[LEFT] + box->width + box->padding[RIGHT];
	ch = box->padding[TOP] + box->height + box->padding[BOTTOM];
	/* a fixed box below it is no part of its scrolling area
	 * (VitaSurf) */
	{
		int ex1 = box->descendant_x1, ey1 = box->descendant_y1;

		if (thread->htmlc != NULL) {
			layout_element_scroll_extent(&thread->htmlc->unit_len_ctx, box,
					     &ex1, &ey1);
		}
		sw = ex1 > cw ? ex1 : cw;
		sh = ey1 > ch ? ey1 : ch;
	}
	arr = JS_NewArray(ctx);
	if (box->type == BOX_INLINE && box->inline_end != NULL) {
		int ix, iy, iw, ih;
		bool first;

		inline_border_box(box, &ix, &iy, &iw, &ih);
		/* a block hoisted out of the inline (block-in-inline): the
		 * fragments are empty, so union the descendants' boxes in */
		first = iw == 0 && ih == 0;
		{
			int x0 = ix, y0 = iy, x1 = ix + iw, y1 = iy + ih;

			inline_descendant_union(node, &first, &x0, &y0, &x1, &y1);
			if (!first) { ix = x0; iy = y0; iw = x1 - x0; ih = y1 - y0; }
		}
		set_index(ctx, arr, 0, ix);
		set_index(ctx, arr, 1, iy);
		set_index(ctx, arr, 2, iw);
		set_index(ctx, arr, 3, ih);
		/* CSSOM View: a non-replaced inline has no client box */
		set_index(ctx, arr, 4, 0);
		set_index(ctx, arr, 5, 0);
	} else {
		set_index(ctx, arr, 0, x - box->border[LEFT].width);
		set_index(ctx, arr, 1, y - box->border[TOP].width);
		set_index(ctx, arr, 2, cw + box->border[LEFT].width + box->border[RIGHT].width);
		set_index(ctx, arr, 3, ch + box->border[TOP].width + box->border[BOTTOM].width);
		set_index(ctx, arr, 4, cw);
		set_index(ctx, arr, 5, ch);
	}
	set_index(ctx, arr, 6, box->border[LEFT].width);
	set_index(ctx, arr, 7, box->border[TOP].width);
	set_index(ctx, arr, 8, sw);
	set_index(ctx, arr, 9, sh);
	set_index(ctx, arr, 10, box->scroll_x != NULL ? scrollbar_get_offset(box->scroll_x) : 0);
	set_index(ctx, arr, 11, box->scroll_y != NULL ? scrollbar_get_offset(box->scroll_y) : 0);
	/* whether it is pinned to the viewport: it, or a box it is in, is
	 * position: fixed, so the page's scroll does not move it */
	{
		const struct box *f;
		int pinned = 0;

		for (f = box; f != NULL && !pinned; f = f->parent) {
			if (f->style != NULL && !(f->flags & ANCHORED) &&
			    css_computed_position(f->style) ==
					CSS_POSITION_FIXED)
				pinned = 1;
		}
		set_index(ctx, arr, 12, pinned);
	}
	/* the padding, for a content box (ResizeObserver, VitaSurf) */
	set_index(ctx, arr, 13, box->padding[LEFT]);
	set_index(ctx, arr, 14, box->padding[TOP]);
	set_index(ctx, arr, 15, box->padding[RIGHT]);
	set_index(ctx, arr, 16, box->padding[BOTTOM]);
	return arr;
}

/*
 * Editing (VitaSurf): an editing host the user tapped asks the frontend
 * for text, __vitaEditStart(text it holds, multiline), and the frontend
 * gives back what the keyboard brought, vita_js_edit_text(), which goes to
 * that host's realm. A frontend without a keyboard dialog (the harness)
 * leaves vita_input_edit_start undefined and the request is logged.
 */
extern void vita_input_edit_start(const char *initial, bool multiline)
	__attribute__((weak));

static JSValue win_vita_edit_start(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *s = NULL;

	(void)this_val;
	if (thread == NULL || thread->closed) {
		return JS_UNDEFINED;
	}
	edit_thread = thread;
	if (argc > 0) {
		s = JS_ToCString(ctx, argv[0]);
	}
	if (vita_input_edit_start != NULL) {
		vita_input_edit_start(s != NULL ? s : "",
				      argc > 1 && JS_ToBool(ctx, argv[1]));
	} else {
		vita_log("edit: the page asks for text (%u held)",
			 (unsigned int)(s != NULL ? strlen(s) : 0));
	}
	if (s != NULL) {
		JS_FreeCString(ctx, s);
	}
	return JS_UNDEFINED;
}

bool vita_js_edit_text(const char *text);
bool vita_js_edit_text(const char *text)
{
	jsthread *t;
	JSValue fn, arg, r;
	bool ok = false;

	for (t = all_threads; t != NULL; t = t->all_next) {
		if (t == edit_thread) {
			break;
		}
	}
	if (t == NULL || t->closed || t->ctx == NULL || text == NULL) {
		return false;
	}
	begin_script(t, SCRIPT_EVENT);
	fn = natives_get(t->ctx, "__vitaEditText");
	if (JS_IsFunction(t->ctx, fn)) {
		arg = JS_NewString(t->ctx, text);
		r = JS_Call(t->ctx, fn, JS_UNDEFINED, 1, &arg);
		JS_FreeValue(t->ctx, arg);
		if (JS_IsException(r)) {
			qjs_report_exception(t->ctx);
		} else {
			ok = JS_ToBool(t->ctx, r);
		}
		JS_FreeValue(t->ctx, r);
	}
	JS_FreeValue(t->ctx, fn);
	end_script(t);
	return ok;
}

/*
 * __vitaCssColour(text) (VitaSurf): a CSS colour as the color property
 * reads it, as 0xRRGGBB, or -1 for anything else; an input of type color
 * takes any CSS colour. With a true second argument the alpha is in the
 * top byte, 0xAARRGGBB as a positive number.
 */
static JSValue win_vita_css_colour(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	size_t len = 0;
	const char *s;
	css_color c = 0;
	bool ok = false;

	(void)this_val;
	if (argc < 1) {
		return JS_NewInt32(ctx, -1);
	}
	s = JS_ToCStringLen(ctx, &len, argv[0]);
	if (s == NULL) {
		return JS_EXCEPTION;
	}
	if (len > 4096 || css_parse_colour(s, len, &c, &ok) != CSS_OK) {
		ok = false;
	}
	JS_FreeCString(ctx, s);
	if (ok && argc > 1 && JS_ToBool(ctx, argv[1])) {
		return JS_NewFloat64(ctx, (double)c);
	}
	return JS_NewInt32(ctx, ok ? (int32_t)(c & 0xffffff) : -1);
}

/*
 * __vitaInputValue(input[, value]) (VitaSurf): an input's value, which
 * stands apart from its value attribute once set (libdom's dirty value
 * flag), or a textarea's, which stands apart from its text; or with a second argument sets it and tells the page's gadget,
 * as no attribute change carries it there; with null as the second
 * argument the value goes back to following the attribute (form
 * reset), and with undefined it says whether the value stands apart.
 * Gives the raw value, the prelude sanitizing it for its type.
 */
static JSValue win_vita_input_value(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	dom_html_element_type tt;
	dom_string *v = NULL;
	bool area;
	jsthread *home;

	(void)this_val;
	if (argc < 1 || thread == NULL) {
		return JS_UNDEFINED;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL ||
	    dom_html_element_get_tag_type(node, &tt) != DOM_NO_ERR ||
	    (tt != DOM_HTML_ELEMENT_TYPE_INPUT &&
	     tt != DOM_HTML_ELEMENT_TYPE_TEXTAREA)) {
		return JS_UNDEFINED;
	}
	area = tt == DOM_HTML_ELEMENT_TYPE_TEXTAREA;
	if (argc < 2) {
		if ((area ? dom_html_text_area_element_get_value(
				    (dom_html_text_area_element *)node, &v) :
			    dom_html_input_element_get_value(
				    (dom_html_input_element *)node, &v)) !=
		    DOM_NO_ERR) {
			v = NULL;
		}
		return str_result(ctx, v);
	}
	if (JS_IsUndefined(argv[1])) {
		bool dirty = false;

		if (area) {
			dom_html_text_area_element_vita_value_dirty(
				(dom_html_text_area_element *)node, &dirty);
		} else {
			dom_html_input_element_vita_value_dirty(
				(dom_html_input_element *)node, &dirty);
		}
		return JS_NewBool(ctx, dirty);
	}
	if (JS_IsNull(argv[1])) {
		if (area) {
			dom_html_text_area_element_vita_reset_value(
				(dom_html_text_area_element *)node);
		} else {
			dom_html_input_element_vita_reset_value(
				(dom_html_input_element *)node);
		}
	} else {
		size_t len = 0;
		const char *s = JS_ToCStringLen(ctx, &len, argv[1]);

		if (s == NULL) {
			return JS_EXCEPTION;
		}
		v = to_dom_string_len(s, len);
		JS_FreeCString(ctx, s);
		if (v == NULL) {
			return JS_ThrowOutOfMemory(ctx);
		}
		if (area) {
			dom_html_text_area_element_set_value(
				(dom_html_text_area_element *)node, v);
		} else {
			dom_html_input_element_set_value(
				(dom_html_input_element *)node, v);
		}
		dom_string_unref(v);
	}
	vita_dom_gen++;
	home = node_home(thread, node);
	if (home != NULL && home->htmlc != NULL && !home->closed) {
		html_control_value_changed(home->htmlc, node);
	}
	return JS_UNDEFINED;
}

/*
 * __vitaChecked(input) and __vitaSelected(option): the checkedness and
 * selectedness, which stand apart from the attributes once set (VitaSurf);
 * with a second argument, set to it, or for null back to what the
 * attribute says, as a form's reset does (an option not selected until
 * its attribute is given again, as new Option() leaves it).
 */
static JSValue win_vita_checked(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv, int option)
{
	struct dom_node *node = argc > 0 ?
		JS_GetOpaque(argv[0], node_class_id) : NULL;
	dom_html_element_type type = DOM_HTML_ELEMENT_TYPE__COUNT;
	bool on = false;

	(void)this_val;
	if (node == NULL || !node_is_element(node) ||
	    dom_html_element_get_tag_type(node, &type) != DOM_NO_ERR ||
	    type != (option ? DOM_HTML_ELEMENT_TYPE_OPTION :
		     DOM_HTML_ELEMENT_TYPE_INPUT)) {
		return JS_FALSE;
	}
	if (argc < 2 || JS_IsUndefined(argv[1])) {
		if (option) {
			dom_html_option_element_get_selected(
				(dom_html_option_element *)node, &on);
		} else {
			dom_html_input_element_get_checked(
				(dom_html_input_element *)node, &on);
		}
		return JS_NewBool(ctx, on);
	}
	if (JS_IsNull(argv[1])) {
		if (!option) {
			dom_html_input_element_vita_reset_checked(
				(dom_html_input_element *)node);
		} else {
			dom_html_option_element_vita_unselect(
				(dom_html_option_element *)node);
		}
		return JS_UNDEFINED;
	}
	on = JS_ToBool(ctx, argv[1]) > 0;
	if (option) {
		dom_html_option_element_set_selected(
			(dom_html_option_element *)node, on);
	} else {
		dom_html_input_element_set_checked(
			(dom_html_input_element *)node, on);
	}
	return JS_UNDEFINED;
}

/* __vitaIndeterminate(input): as a script set it, or with a second
 * argument set to it (VitaSurf) */
static JSValue win_vita_indeterminate(JSContext *ctx, JSValueConst this_val,
				      int argc, JSValueConst *argv)
{
	struct dom_node *node = argc > 0 ?
		JS_GetOpaque(argv[0], node_class_id) : NULL;
	bool on = false;

	(void)this_val;
	if (node == NULL || !node_is_tag(node, "input", 5)) {
		return JS_FALSE;
	}
	if (argc > 1) {
		dom_html_input_element_vita_set_indeterminate(
			(dom_html_input_element *)node,
			JS_ToBool(ctx, argv[1]) > 0);
	}
	dom_html_input_element_vita_get_indeterminate(
		(dom_html_input_element *)node, &on);
	return JS_NewBool(ctx, on);
}

/* __vitaSelect(select, index): that option alone selected, or none for an
 * index there is not; null for the options' own attributes (VitaSurf) */
static JSValue win_vita_select(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	struct dom_node *node = argc > 1 ?
		JS_GetOpaque(argv[0], node_class_id) : NULL;
	dom_html_element_type type = DOM_HTML_ELEMENT_TYPE__COUNT;
	int32_t index = -1;

	(void)this_val;
	if (node == NULL || !node_is_element(node) ||
	    dom_html_element_get_tag_type(node, &type) != DOM_NO_ERR ||
	    type != DOM_HTML_ELEMENT_TYPE_SELECT) {
		return JS_UNDEFINED;
	}
	if (JS_IsNull(argv[1])) {
		dom_html_select_element_vita_reset(
			(dom_html_select_element *)node);
		return JS_UNDEFINED;
	}
	if (JS_ToInt32(ctx, &index, argv[1]) < 0) {
		return JS_EXCEPTION;
	}
	dom_html_select_element_vita_select((dom_html_select_element *)node,
					    index);
	return JS_UNDEFINED;
}

/*
 * __vitaImageState(img): [natural width, natural height, complete] as the
 * HTML standard has them (VitaSurf): the picture's own size once it is
 * in, 0 by 0 until then or when it failed, and complete true once there
 * is nothing more to wait for. They had been the box's laid out size, so
 * a 400 by 600 cover drawn in a 192 pixel square read as square, and
 * Audiobookshelf, which puts a blurred backdrop behind a cover of
 * another shape, put none.
 */
static JSValue win_vita_image_state(JSContext *ctx, JSValueConst this_val,
				    int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node;
	struct box *box;
	JSValue arr;
	int w = 0, h = 0;
	bool complete = true;

	(void)this_val;
	if (argc < 1 || thread == NULL) {
		return JS_NULL;
	}
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL) {
		return JS_NULL;
	}
	box = layout_current(thread) ? box_for_node(node) : NULL;
	if (box != NULL && box->object != NULL) {
		content_status st = content_get_status(box->object);

		if (st == CONTENT_STATUS_READY || st == CONTENT_STATUS_DONE) {
			w = content_get_width(box->object);
			h = content_get_height(box->object);
		} else if (st != CONTENT_STATUS_ERROR) {
			complete = false;
		}
	} else {
		/* no picture to show: one with no address, or one that
		 * failed, is complete; a lazy one not yet asked for is not */
		static const char *const names[2] = { "src", "srcset" };
		bool has = false;
		int k;

		for (k = 0; k < 2 && !has; k++) {
			dom_string *name = to_dom_string(names[k]);
			dom_string *v = NULL;

			if (name == NULL)
				continue;
			if (dom_element_get_attribute(node, name, &v) ==
					DOM_NO_ERR && v != NULL) {
				has = dom_string_length(v) > 0;
				dom_string_unref(v);
			}
			dom_string_unref(name);
		}
		/* with a box and no picture yet, it is still coming while
		 * its fetch is (VitaSurf): NetSurf gives the box its picture
		 * only once that has arrived, and an image still loading
		 * read as complete */
		if (has && box != NULL && thread->htmlc != NULL) {
			struct content_html_object *o;

			for (o = thread->htmlc->object_list; o != NULL;
			     o = o->next) {
				content_status ost;

				if (o->box != box || o->background ||
				    o->mask || o->content == NULL)
					continue;
				/* a handle a failed fetch let go of is NULL;
				 * one with no content yet is still waiting
				 * for its answer */
				ost = hlcache_handle_get_content(o->content) ==
					NULL ? CONTENT_STATUS_LOADING :
					content_get_status(o->content);
				if (ost != CONTENT_STATUS_ERROR &&
				    ost != CONTENT_STATUS_READY &&
				    ost != CONTENT_STATUS_DONE)
					complete = false;
				break;
			}
		}
		/* with a box and no picture, it failed, or it is a lazy
		 * image not yet asked for */
		if (has && box != NULL) {
			dom_string *name = to_dom_string("loading");
			dom_string *v = NULL;

			if (name != NULL && dom_element_get_attribute(node,
					name, &v) == DOM_NO_ERR && v != NULL) {
				if (strcasecmp(dom_string_data(v), "lazy") == 0)
					complete = false;
				dom_string_unref(v);
			}
			if (name != NULL)
				dom_string_unref(name);
		}
	}
	arr = JS_NewArray(ctx);
	set_index(ctx, arr, 0, w);
	set_index(ctx, arr, 1, h);
	JS_SetPropertyUint32(ctx, arr, 2, JS_NewBool(ctx, complete));
	return arr;
}

/** Which of the names offsetParent cares about an element has: 1 body,
 * 2 html, 3 td, th or table, 0 another. */
static int offset_kind(struct dom_node *n)
{
	dom_string *name = NULL;
	const char *d;
	int kind = 0;

	if (dom_node_get_node_name(n, &name) != DOM_NO_ERR || name == NULL)
		return 0;
	d = dom_string_data(name);
	if (strcmp(d, "BODY") == 0) kind = 1;
	else if (strcmp(d, "HTML") == 0) kind = 2;
	else if (strcmp(d, "TD") == 0 || strcmp(d, "TH") == 0 ||
		 strcmp(d, "TABLE") == 0) kind = 3;
	dom_string_unref(name);
	return kind;
}

/*
 * __vitaOffset(el): [offsetParent, offsetTop, offsetLeft] as CSSOM View
 * has them, or null for an element with no box (VitaSurf). The parent
 * is the nearest ancestor that is positioned, or a td, th or table
 * while the element itself is not, or the body; none for the root, the
 * body, or a fixed element. The offsets are from its padding edge, or
 * from the document's origin when it is the body or there is none. The
 * prelude had taken the body as every element's offsetParent and read
 * two boxes in script for each offset: Apple's gallery measured its
 * items so, a quarter of its script.
 */
static JSValue win_vita_offset(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node, *cur, *up, *parent = NULL;
	struct box *box, *pbox = NULL;
	uint8_t pos;
	int x, y, ex, ey, px = 0, py = 0, kind;
	JSValue arr;

	(void)this_val;
	if (argc < 1 || thread == NULL)
		return JS_NULL;
	node = JS_GetOpaque(argv[0], node_class_id);
	if (node == NULL)
		return JS_NULL;
	layout_flush_node(thread, node);
	if (!layout_current(thread))
		return JS_NULL;
	box = box_for_node(node);
	if (box == NULL || box->style == NULL ||
	    (box->flags & DISPLAY_CONTENTS))
		return JS_NULL;

	if (box->type == BOX_INLINE && box->inline_end != NULL) {
		int iw, ih;

		inline_border_box(box, &ex, &ey, &iw, &ih);
	} else {
		box_coords(box, &x, &y);
		ex = x - box->border[LEFT].width;
		ey = y - box->border[TOP].width;
	}

	pos = css_computed_position(box->style);
	kind = offset_kind(node);
	if (kind != 1 && kind != 2 && pos != CSS_POSITION_FIXED) {
		/* each step's node is referenced, and let go once past */
		for (up = tree_up(node); up != NULL; up = cur) {
			struct box *ab;
			int ak = offset_kind(up);

			if (ak == 1) {
				parent = up;
				break;
			}
			ab = box_for_node(up);
			if ((ab != NULL && ab->style != NULL &&
			     css_computed_position(ab->style) !=
					CSS_POSITION_STATIC) ||
			    (ak == 3 && pos == CSS_POSITION_STATIC)) {
				parent = up;
				pbox = ab;
				break;
			}
			cur = tree_up(up);
			dom_node_unref(up);
		}
	}

	if (pbox != NULL) {
		box_coords(pbox, &px, &py);
	}
	arr = JS_NewArray(ctx);
	JS_SetPropertyUint32(ctx, arr, 0, parent != NULL ?
			     wrap_node(ctx, parent) : JS_NULL);
	set_index(ctx, arr, 1, ey - py);
	set_index(ctx, arr, 2, ex - px);
	if (parent != NULL)
		dom_node_unref(parent);
	return arr;
}

static struct gui_window *thread_gui_window(jsthread *thread)
{
	if (thread == NULL || thread->win == NULL) {
		return NULL;
	}
	return thread->win->window;
}

/* __vitaScroll(): [scrollX, scrollY, viewportWidth, viewportHeight] in CSS px */
static JSValue win_vita_scroll(JSContext *ctx, JSValueConst this_val,
			       int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct gui_window *gw = thread_gui_window(thread);
	int sx = 0, sy = 0, vw = 0, vh = 0;
	float scale;
	JSValue arr;

	(void)this_val; (void)argc; (void)argv;
	if (thread == NULL || thread->win == NULL) {
		return JS_NULL;
	}
	if (gw != NULL) {
		guit->window->get_scroll(gw, &sx, &sy);
		guit->window->get_dimensions(gw, &vw, &vh);
	} else {
		/* an iframe has no window of its own: its browser window
		 * carries the size and the scroll offsets instead */
		vw = thread->win->width;
		vh = thread->win->height;
		if (thread->win->scroll_x != NULL) {
			sx = scrollbar_get_offset(thread->win->scroll_x);
		}
		if (thread->win->scroll_y != NULL) {
			sy = scrollbar_get_offset(thread->win->scroll_y);
		}
	}
	/* a page being loaded is laid out at its own scale (VitaSurf) */
	scale = browser_window_get_scale_for(thread->win,
			thread->htmlc != NULL ? &thread->htmlc->base : NULL);
	if (scale <= 0.0f) {
		scale = 1.0f;
	}
	arr = JS_NewArray(ctx);
	set_index(ctx, arr, 0, (int)(sx / scale));
	set_index(ctx, arr, 1, (int)(sy / scale));
	set_index(ctx, arr, 2, (int)(vw / scale));
	set_index(ctx, arr, 3, (int)(vh / scale));
	return arr;
}

/*
 * __vitaDeviceRatio(): device pixels to a CSS pixel for this page,
 * devicePixelRatio (VitaSurf): the scale it is laid out at less the
 * user's zoom, so 1 for a page laid out at the window's width and the
 * device_scale option's ratio for one whose <meta name="viewport">
 * asked for the device's width.
 */
static JSValue win_vita_device_ratio(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	float scale, zoom;

	(void)this_val; (void)argc; (void)argv;
	if (thread == NULL || thread->win == NULL) {
		return JS_NewFloat64(ctx, 1.0);
	}
	scale = browser_window_get_scale_for(thread->win,
			thread->htmlc != NULL ? &thread->htmlc->base : NULL);
	zoom = browser_window_get_zoom(thread->win);
	if (scale <= 0.0f || zoom <= 0.0f) {
		return JS_NewFloat64(ctx, 1.0);
	}
	/* to a hundredth, as 1.5 is not to come out 1.4999 */
	return JS_NewFloat64(ctx, (double)(int)(scale / zoom * 100.0f + 0.5f)
			/ 100.0);
}

/* __vitaScrollTo(x, y): scroll the window, CSS px */
static JSValue win_vita_scroll_to(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct gui_window *gw = thread_gui_window(thread);
	double x = 0, y = 0;
	float scale;
	struct rect r;

	(void)this_val;
	if (gw == NULL || argc < 2) {
		return JS_UNDEFINED;
	}
	JS_ToFloat64(ctx, &x, argv[0]);
	JS_ToFloat64(ctx, &y, argv[1]);
	if (x < 0 || x != x) x = 0;
	if (y < 0 || y != y) y = 0;
	scale = browser_window_get_scale(thread->win);
	if (scale <= 0.0f) {
		scale = 1.0f;
	}
	/* no further than the page's scrolling area reaches, as CSSOM
	 * View clamps it, whatever the frontend does (VitaSurf) */
	if (thread->htmlc != NULL && layout_current(thread)) {
		int vw = 0, vh = 0;
		double mx, my;

		guit->window->get_dimensions(gw, &vw, &vh);
		mx = thread->htmlc->base.width - vw / scale;
		my = thread->htmlc->base.height - vh / scale;
		if (x > mx) x = mx > 0 ? mx : 0;
		if (y > my) y = my > 0 ? my : 0;
	}
	r.x0 = r.x1 = (int)(x * scale);
	r.y0 = r.y1 = (int)(y * scale);
	guit->window->set_scroll(gw, &r);
	return JS_UNDEFINED;
}

/*
 * __vitaDispatch(node or null, event): deliver a JS-created Event through
 * libdom to node (the document for null), so listeners registered from
 * NetSurf and from other scripts see it. Returns false when a listener
 * called preventDefault().
 */
static JSValue win_vita_dispatch(JSContext *ctx, JSValueConst this_val,
				 int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	struct dom_node *node = NULL;
	struct dom_event *evt = NULL;
	dom_string *type_dom;
	const char *type;
	JSValue v;
	bool bubbles, cancelable, composed, success = false, prevented;
	struct js_dispatch d;

	(void)this_val;
	if (thread == NULL || argc < 2 || !JS_IsObject(argv[1])) {
		return JS_TRUE;
	}
	if (JS_IsObject(argv[0])) {
		node = JS_GetOpaque(argv[0], node_class_id);
		/* the document object is not a node wrapper */
		if (node == NULL) {
			node = (struct dom_node *)thread_document(thread);
			if (node == NULL) {
				return JS_TRUE;
			}
		}
	}
	v = JS_GetPropertyStr(ctx, argv[1], "type");
	type = JS_ToCString(ctx, v);
	JS_FreeValue(ctx, v);
	if (type == NULL) {
		return JS_TRUE;
	}
	type_dom = to_dom_string(type);
	JS_FreeCString(ctx, type);
	if (type_dom == NULL) {
		return JS_TRUE;
	}
	v = JS_GetPropertyStr(ctx, argv[1], "bubbles");
	bubbles = JS_ToBool(ctx, v) == 1;
	JS_FreeValue(ctx, v);
	v = JS_GetPropertyStr(ctx, argv[1], "cancelable");
	cancelable = JS_ToBool(ctx, v) == 1;
	JS_FreeValue(ctx, v);
	/* whether it leaves a shadow tree: a script's event only when it
	   says so, as the browser's own say (VitaSurf) */
	v = JS_GetPropertyStr(ctx, argv[1], "composed");
	composed = JS_ToBool(ctx, v) == 1;
	JS_FreeValue(ctx, v);
	if (dom_event_create(&evt) != DOM_NO_ERR) {
		dom_string_unref(type_dom);
		return JS_TRUE;
	}
	dom_event_init(evt, type_dom, bubbles, cancelable);
	dom_event_set_composed(evt, composed);
	dom_string_unref(type_dom);

	d.evt = evt;
	d.obj = JS_DupValue(ctx, argv[1]);
	d.next = thread->dispatches;
	thread->dispatches = &d;
	thread->js_dispatch_depth++;
	if (node != NULL) {
		struct dom_node *at = dom_node_ref(node), *root, *up, *host;
		bool cleared = false;

		dom_event_target_dispatch_event(node, evt, &success);
		/* afterwards the event names its target, which only a
		 * listener's call had set: for a target in a shadow tree,
		 * the host it was retargeted to when it left the tree
		 * (composed), or nothing when it stayed in, as the DOM
		 * standard's clearTargets has it (VitaSurf) */
		for (;;) {
			root = dom_node_ref(at);
			up = NULL;
			while (dom_node_get_parent_node(root, &up) ==
			       DOM_NO_ERR && up != NULL) {
				dom_node_unref(root);
				root = up;
				up = NULL;
			}
			host = shadow_host_of(root);
			dom_node_unref(root);
			if (host == NULL) {
				break;
			}
			if (!composed) {
				dom_node_unref(host);
				cleared = true;
				break;
			}
			dom_node_unref(at);
			at = host;
		}
		if (cleared) {
			JSAtom rel = JS_NewAtom(ctx, "relatedTarget");

			JS_SetPropertyStr(ctx, argv[1], "target", JS_NULL);
			if (JS_HasProperty(ctx, argv[1], rel) > 0) {
				JS_SetProperty(ctx, argv[1], rel, JS_NULL);
			}
			JS_FreeAtom(ctx, rel);
		} else if (at == node) {
			JS_SetPropertyStr(ctx, argv[1], "target",
					  JS_DupValue(ctx, argv[0]));
		} else {
			JS_SetPropertyStr(ctx, argv[1], "target",
					  wrap_node(ctx, at));
		}
		dom_node_unref(at);
	} else {
		/* the window is the target: its listeners only (VitaSurf),
		 * where the document's used to hear it as well */
		JSValue global = JS_GetGlobalObject(ctx);
		int was = thread->window_phase;

		JS_SetPropertyStr(ctx, argv[1], "target",
				  JS_DupValue(ctx, global));
		JS_FreeValue(ctx, global);
		thread->window_phase = 2;
		run_window_listeners(thread, evt, 2);
		thread->window_phase = was;
		JS_SetPropertyStr(ctx, argv[1], "currentTarget", JS_NULL);
	}
	thread->js_dispatch_depth--;
	thread->dispatches = d.next;
	JS_FreeValue(ctx, d.obj);
	dom_event_unref(evt);

	v = JS_GetPropertyStr(ctx, argv[1], "defaultPrevented");
	prevented = JS_ToBool(ctx, v) == 1;
	JS_FreeValue(ctx, v);
	return JS_NewBool(ctx, !prevented);
}

/* ------------------------------------------------------------------------ */
/* Global object setup                                                      */

static JSValue node_ctor(JSContext *ctx, JSValueConst new_target,
			 int argc, JSValueConst *argv)
{
	(void)new_target; (void)argc; (void)argv;
	return JS_ThrowTypeError(ctx, "Illegal constructor");
}

/*
 * The JavaScript half of the bindings lives in vita/js/prelude.js; CMake
 * embeds it as a NUL-terminated byte array in prelude_js.h. It runs once
 * per page context after the C bindings are installed.
 */
#include "prelude_js.h"

/* the AudioWorkletGlobalScope's script (vita/js/worklet.js) */
static void wk_source_init(void)
{
	wk_set_source((const char *)prelude_worklet_js,
		      sizeof(prelude_worklet_js) - 1);
}

/*
 * The prelude compiled once, kept for the life of the process. Freed
 * nowhere on purpose: it is wanted until the browser exits, and the
 * runtime that produced it may be gone long before that.
 */
static uint8_t *prelude_bc;
static size_t prelude_bc_len;

/*
 * The prelude's name in the compiled script cache on the memory card
 * (VitaSurf). The cache is keyed by URL and checks the source's hash, so
 * a build whose prelude has changed misses and compiles once more. It
 * carries no '<' because the cache uses that to mean a script with no
 * URL of its own, which is what the prelude used to count as. The
 * name changed when the source text left the prelude's bytecode
 * (prelude_strip_source), so a copy that still carries it is not read.
 *
 * The browser's own entries, the prelude and its units, are kept on the
 * card whether or not the cache of pages' scripts is on (VitaSurf): they
 * are this build's code, not anything fetched, and with the cache off
 * every run's first page with script compiled the prelude, 835 ms of
 * youtube.com's load in build 1031's log, and Intl's unit 344 ms more.
 * Their names carry the build, as a source unchanged since an older
 * build would otherwise be read back as that build's compiler left it;
 * an older build's entries leave the card by the cache's own eviction.
 */
#ifndef VITASURF_BUILD_ID
#define VITASURF_BUILD_ID "local"
#endif
#ifndef VITASURF_BUILD_SHA
#define VITASURF_BUILD_SHA ""
#endif
#define BC_OWN_PREFIX "vitasurf:"
#define BC_OWN_URL(part) BC_OWN_PREFIX part "-nosrc@" VITASURF_BUILD_ID \
	"." VITASURF_BUILD_SHA
#define PRELUDE_URL BC_OWN_URL("prelude")
static bool qjs_dynamic_import_hook(JSContext *ctx, const char *base,
				    const char *spec,
				    JSValueConst *resolving_funcs,
				    void *opaque);

/*
 * A page's scripts and modules are compiled with their function bodies
 * left for each function's first call (VitaSurf; JSLazyFunc in
 * QuickJS). The whole script is still parsed, so a syntax error is
 * reported when it loads, as in a browser; most of a large bundle is
 * never called, and its bytecode was time and memory. Not the prelude,
 * which is kept without its source.
 */
#ifndef QJS_LAZY
#define QJS_LAZY JS_EVAL_FLAG_LAZY_FUNCTIONS
#endif

static JSValue bc_load(JSContext *ctx, const char *url,
		       const char *src, size_t srclen);
static void bc_store(JSContext *ctx, const char *url,
		     const char *src, size_t srclen, JSValueConst fn);
static void bc_store_now(JSContext *ctx, const char *url,
			 const char *src, size_t srclen, JSValueConst fn);
static void bc_serialise_context(JSContext *ctx);
static JSValue bc_load_module(JSContext *ctx, const char *url,
			      const char *src, size_t srclen);
static void bc_store_module(JSContext *ctx, const char *url,
			    const char *src, size_t srclen, JSValueConst fn);
static void bc_index_flush(void);

/*
 * The prelude's compiled form without its source text (VitaSurf). The
 * bytecode kept a copy of all 900 KB of it, for Function.prototype.
 * toString, and every page and frame read that copy back into its own
 * heap. Without it a prelude function prints as a built-in does in a
 * browser, "function name() { [native code] }", which is what the
 * functions it stands in for are. Line numbers stay, for the log.
 */
static JSValue prelude_strip_source(JSContext *ctx, JSValue fn)
{
	uint8_t *out;
	size_t out_len = 0;
	JSValue stripped;

	out = JS_WriteObject(ctx, &out_len, fn, JS_WRITE_OBJ_BYTECODE |
			     JS_WRITE_OBJ_STRIP_SOURCE);
	if (out == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return fn;
	}
	stripped = JS_ReadObject(ctx, out, out_len, JS_READ_OBJ_BYTECODE);
	js_free(ctx, out);
	if (JS_IsException(stripped)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return fn;
	}
	JS_FreeValue(ctx, fn);
	return stripped;
}

/*
 * Units of the prelude that run the first time a page uses them
 * (VitaSurf): vita/js/lazy.js leaves a lazy property where each would
 * install something, and the first touch of one runs the unit. Each
 * unit is compiled once a run, kept without its source like the
 * prelude, and in the card's compiled script cache between runs.
 */
struct prelude_unit {
	const char *name;	/**< what __vitaLoadUnit asks for */
	const char *url;	/**< its name in the card's cache */
	const char *file;	/**< its name in an error's stack */
	const unsigned char *src;
	size_t len;
	uint8_t *bc;		/**< compiled, for the life of the process */
	size_t bc_len;
};

static struct prelude_unit prelude_units[] = {
	{ "intl", BC_OWN_URL("intl"), "<intl>", prelude_intl_js,
	  sizeof(prelude_intl_js) - 1, NULL, 0 },
	{ "streams", BC_OWN_URL("streams"), "<prelude-streams>",
	  prelude_streams_js, sizeof(prelude_streams_js) - 1, NULL, 0 },
	{ "idb", BC_OWN_URL("idb"), "<prelude-idb>",
	  prelude_idb_js, sizeof(prelude_idb_js) - 1, NULL, 0 },
	{ "cache", BC_OWN_URL("cache"), "<prelude-cache>",
	  prelude_cache_js, sizeof(prelude_cache_js) - 1, NULL, 0 },
	{ "wasm", BC_OWN_URL("wasm"), "<prelude-wasm>",
	  prelude_wasm_js, sizeof(prelude_wasm_js) - 1, NULL, 0 },
	{ "webaudio", BC_OWN_URL("webaudio"), "<prelude-webaudio>",
	  prelude_webaudio_js, sizeof(prelude_webaudio_js) - 1, NULL, 0 },
	{ "eme", BC_OWN_URL("eme"), "<prelude-eme>",
	  prelude_eme_js, sizeof(prelude_eme_js) - 1, NULL, 0 },
};
/* the prelude's slot and one for each unit: a unit more than there were
   slots for had its template written over has_tmpl, and the runtime then
   took and freed templates it had never made */
_Static_assert(1 + sizeof(prelude_units) / sizeof(prelude_units[0]) ==
	       HEAP_TEMPLATES, "HEAP_TEMPLATES is not the units and one");

/*
 * A realm's copy of the prelude or a unit (VitaSurf). Reading the
 * prelude's bytecode back was 50 ms of every realm's 280 ms on the
 * device, for a tree that is the same in every realm of a runtime but
 * for the realm its functions run in. The first realm of a runtime
 * reads it and makes it the runtime's template, and each realm then
 * gets a clone, which shares the template's code, names and positions
 * (JS_CloneFunctionTemplate). fn is what was read or compiled, or
 * JS_UNDEFINED to ask for the template alone; a tree that cannot be a
 * template is handed back as it was.
 */
static JSValue heap_function(JSContext *ctx, int slot, JSValue fn)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	jsheap *heap = thread != NULL ? thread->heap : NULL;

	if (heap == NULL)
		return fn;
	if (heap->has_tmpl[slot]) {
		JS_FreeValue(ctx, fn);
		return JS_CloneFunctionTemplate(ctx, heap->tmpl[slot]);
	}
	if (JS_IsException(fn) || JS_IsUndefined(fn) ||
	    JS_MakeFunctionTemplate(ctx, fn) != 0)
		return fn;
	heap->tmpl[slot] = fn;
	heap->has_tmpl[slot] = true;
	return JS_CloneFunctionTemplate(ctx, fn);
}

/* whether this runtime has the template of slot */
static bool heap_has_function(JSContext *ctx, int slot)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	return thread != NULL && thread->heap != NULL &&
		thread->heap->has_tmpl[slot];
}

static void heap_drop_scripts(jsheap *heap);

/* let go of a runtime's templates, before it is freed */
static void heap_drop_functions(jsheap *heap)
{
	int i;

	heap_drop_scripts(heap);
	for (i = 0; i < HEAP_TEMPLATES; i++) {
		if (heap->has_tmpl[i]) {
			JS_FreeValueRT(heap->rt, heap->tmpl[i]);
			heap->has_tmpl[i] = false;
		}
	}
}

/* run a unit in this context; reason is what the page touched */
static bool prelude_unit_run(JSContext *ctx, struct prelude_unit *u,
			     const char *reason)
{
	const char *src = (const char *)u->src;
	const char *how = u->bc != NULL ? "bytecode" : "source";
	uint64_t t0 = now_ms(), t1;
	JSValue fn, r;
	bool ok = true;
	int slot = 1 + (int)(u - prelude_units);

	if (heap_has_function(ctx, slot)) {
		fn = heap_function(ctx, slot, JS_UNDEFINED);
		how = "template";
	} else if (u->bc != NULL) {
		fn = JS_ReadObject(ctx, u->bc, u->bc_len, JS_READ_OBJ_BYTECODE);
		fn = heap_function(ctx, slot, fn);
	} else {
		fn = bc_load(ctx, u->url, src, u->len);
		if (JS_IsUndefined(fn)) {
			fn = JS_Eval(ctx, src, u->len, u->file,
				     JS_EVAL_TYPE_GLOBAL |
				     JS_EVAL_FLAG_COMPILE_ONLY);
			if (!JS_IsException(fn)) {
				fn = prelude_strip_source(ctx, fn);
				bc_store_now(ctx, u->url, src, u->len, fn);
			}
		} else {
			how = "card";
		}
		/* in memory of its own: the runtime that wrote it, and its
		 * allocator, end with this page */
		if (!JS_IsException(fn)) {
			size_t out_len = 0;
			uint8_t *out = JS_WriteObject(ctx, &out_len, fn,
						      JS_WRITE_OBJ_BYTECODE);

			if (out != NULL) {
				u->bc = malloc(out_len);
				if (u->bc != NULL) {
					memcpy(u->bc, out, out_len);
					u->bc_len = out_len;
				}
				js_free(ctx, out);
			}
			fn = heap_function(ctx, slot, fn);
		}
	}
	if (JS_IsException(fn)) {
		qjs_report_exception_src(ctx, u->file, src, u->len);
		JS_FreeValue(ctx, fn);
		ok = false;
	} else {
		r = JS_EvalFunction(ctx, fn);
		/* a unit is one function of N, as the prelude is */
		if (!JS_IsException(r) && JS_IsFunction(ctx, r)) {
			jsthread *thread = JS_GetContextOpaque(ctx);
			JSValue f = r, nat = thread != NULL ?
				JS_DupValue(ctx, thread->natives) : JS_UNDEFINED;
			/* the global is its window, which a worker's global
			   no longer names once it is a worker's */
			JSValue global = JS_GetGlobalObject(ctx);

			r = JS_Call(ctx, f, global, 1, &nat);
			JS_FreeValue(ctx, global);
			JS_FreeValue(ctx, nat);
			JS_FreeValue(ctx, f);
		}
		if (JS_IsException(r)) {
			qjs_report_exception_src(ctx, u->file, src, u->len);
			ok = false;
		}
		JS_FreeValue(ctx, r);
	}
	t1 = now_ms();
	vitasurf_ms_prelude += (unsigned int)(t1 - t0);
	vita_log("qjs: %s %u KB ran in %u ms (%s), on first use of %s",
		 u->name, (unsigned int)(u->len / 1024),
		 (unsigned int)(t1 - t0), how, reason);
	return ok;
}

/* __vitaLoadUnit(name, reason): run a unit of the prelude */
static JSValue win_vita_load_unit(JSContext *ctx, JSValueConst this_val,
				  int argc, JSValueConst *argv)
{
	const char *name, *reason;
	bool ok = false;
	unsigned int i;

	(void)this_val;
	if (argc < 1) {
		return JS_FALSE;
	}
	name = JS_ToCString(ctx, argv[0]);
	reason = argc > 1 ? JS_ToCString(ctx, argv[1]) : NULL;
	for (i = 0; name != NULL &&
		    i < sizeof(prelude_units) / sizeof(prelude_units[0]); i++) {
		if (strcmp(name, prelude_units[i].name) == 0) {
			ok = prelude_unit_run(ctx, &prelude_units[i],
					      reason != NULL ? reason : "?");
			break;
		}
	}
	JS_FreeCString(ctx, name);
	JS_FreeCString(ctx, reason);
	return JS_NewBool(ctx, ok);
}

/* __vitaLazy(obj, name, flags, id): make obj's name a lazy property */
static JSValue win_vita_lazy(JSContext *ctx, JSValueConst this_val,
			     int argc, JSValueConst *argv)
{
	JSAtom atom;
	int32_t flags = 0;
	uint32_t id = 0;
	int r;

	(void)this_val;
	if (argc < 4 || !JS_IsObject(argv[0]) ||
	    JS_ToInt32(ctx, &flags, argv[2]) ||
	    JS_ToUint32(ctx, &id, argv[3])) {
		return JS_FALSE;
	}
	atom = JS_ValueToAtom(ctx, argv[1]);
	if (atom == JS_ATOM_NULL) {
		return JS_EXCEPTION;
	}
	r = JS_DefineLazyProperty(ctx, argv[0], atom, flags, id);
	JS_FreeAtom(ctx, atom);
	return JS_NewBool(ctx, r == 0);
}

/* __vitaIsLazy(obj, name): whether it is still waiting for its unit */
static JSValue win_vita_is_lazy(JSContext *ctx, JSValueConst this_val,
				int argc, JSValueConst *argv)
{
	JSAtom atom;
	bool r;

	(void)this_val;
	if (argc < 2 || !JS_IsObject(argv[0])) {
		return JS_FALSE;
	}
	atom = JS_ValueToAtom(ctx, argv[1]);
	if (atom == JS_ATOM_NULL) {
		return JS_EXCEPTION;
	}
	r = JS_IsLazyProperty(ctx, argv[0], atom);
	JS_FreeAtom(ctx, atom);
	return JS_NewBool(ctx, r);
}

/*
 * The runtime's handler of lazy properties: vita/js/lazy.js decides
 * what a lazy property's value is, running its unit first if need be.
 */
static JSValue qjs_lazy_handler(JSContext *ctx, JSValueConst obj,
				JSAtom prop, uint32_t id)
{
	JSValue global = JS_GetGlobalObject(ctx);
	JSValue init = natives_get(ctx, "__vitaLazyInit");
	JSValue arg = JS_NewUint32(ctx, id), r = JS_UNDEFINED;

	(void)obj; (void)prop;
	if (JS_IsException(init)) {
		r = init;
	} else if (JS_IsFunction(ctx, init)) {
		r = JS_Call(ctx, init, global, 1, &arg);
	}
	JS_FreeValue(ctx, init);
	JS_FreeValue(ctx, global);
	return r;
}

static bool setup_globals(jsthread *thread)
{
	bool ok = true;

	JSContext *ctx = thread->ctx;
	JSValue global = JS_GetGlobalObject(ctx);
	JSValue doc, console, nav, loc, node_proto_obj;

	/* window aliases */
	JS_SetPropertyStr(ctx, global, "self", JS_DupValue(ctx, global));
	JS_SetPropertyStr(ctx, global, "window", JS_DupValue(ctx, global));

	/* node prototype registered against the class */
	node_proto_obj = JS_NewObject(ctx);
	JS_SetPropertyFunctionList(ctx, node_proto_obj, node_proto,
				   (int)(sizeof(node_proto) / sizeof(node_proto[0])));
	JS_SetClassProto(ctx, node_class_id, node_proto_obj);

	/* document: an object of its own class, for its named properties */
	doc = JS_NewObject(ctx);
	{
		JSValue op = JS_GetPrototype(ctx, doc);

		JS_FreeValue(ctx, doc);
		doc = JS_NewObjectProtoClass(ctx, op, doc_class_id);
		JS_FreeValue(ctx, op);
		JS_SetExoticObject(doc, false);
	}
	JS_SetPropertyFunctionList(ctx, doc, document_proto,
				   (int)(sizeof(document_proto) / sizeof(document_proto[0])));
	thread->doc_obj = JS_VALUE_GET_PTR(doc);
	thread->doc_val = JS_DupValue(ctx, doc);
	/* what the parser made before the realm may have names */
	thread->doc_exotic = true;
	JS_SetExoticObject(doc, true);
	JS_SetPropertyStr(ctx, global, "document", doc);

	/* console */
	console = JS_NewObject(ctx);
	/* length 0, as a browser's console methods have */
	JS_SetPropertyStr(ctx, console, "log",
			  JS_NewCFunction(ctx, console_log, "log", 0));
	JS_SetPropertyStr(ctx, console, "warn",
			  JS_NewCFunction(ctx, console_warn, "warn", 0));
	JS_SetPropertyStr(ctx, console, "error",
			  JS_NewCFunction(ctx, console_warn, "error", 0));
	JS_SetPropertyStr(ctx, console, "info",
			  JS_NewCFunction(ctx, console_log, "info", 0));
	JS_SetPropertyStr(ctx, console, "debug",
			  JS_NewCFunction(ctx, console_log, "debug", 0));
	{
		static const struct { const char *name; int magic; } misc[] = {
			{ "assert", CONSOLE_ASSERT },
			{ "trace", CONSOLE_TRACE },
			{ "group", CONSOLE_PRINT },
			{ "groupCollapsed", CONSOLE_PRINT },
			{ "dir", CONSOLE_PRINT },
			{ "dirxml", CONSOLE_PRINT },
			{ "table", CONSOLE_PRINT },
		};
		size_t m;

		for (m = 0; m < sizeof(misc) / sizeof(misc[0]); m++) {
			JS_SetPropertyStr(ctx, console, misc[m].name,
					  JS_NewCFunctionMagic(ctx,
						console_misc, misc[m].name, 0,
						JS_CFUNC_generic_magic,
						misc[m].magic));
		}
	}
	JS_SetPropertyStr(ctx, global, "console", console);

	/* navigator */
	nav = JS_NewObject(ctx);
	JS_SetPropertyFunctionList(ctx, nav, navigator_proto,
				   (int)(sizeof(navigator_proto) / sizeof(navigator_proto[0])));
	JS_SetPropertyStr(ctx, global, "navigator", nav);

	/* location, on both window and document */
	loc = JS_NewObject(ctx);
	JS_SetPropertyFunctionList(ctx, loc, location_proto,
				   (int)(sizeof(location_proto) / sizeof(location_proto[0])));
	install_location(ctx, global, JS_DupValue(ctx, loc));
	install_location(ctx, doc, loc);

	/* timers and window helpers */
	JS_SetPropertyStr(ctx, global, "setTimeout",
			  JS_NewCFunction(ctx, win_set_timeout, "setTimeout", 2));
	JS_SetPropertyStr(ctx, global, "setInterval",
			  JS_NewCFunction(ctx, win_set_interval, "setInterval", 2));
	JS_SetPropertyStr(ctx, global, "clearTimeout",
			  JS_NewCFunction(ctx, win_clear_timer, "clearTimeout", 1));
	JS_SetPropertyStr(ctx, global, "clearInterval",
			  JS_NewCFunction(ctx, win_clear_timer, "clearInterval", 1));
	JS_SetPropertyStr(ctx, global, "__vitaQueueTask",
			  JS_NewCFunction(ctx, win_vita_queue_task,
					  "__vitaQueueTask", 1));
	JS_SetPropertyStr(ctx, global, "alert",
			  JS_NewCFunction(ctx, console_log, "alert", 1));

	/* the prelude's units that run on first use (vita/js/lazy.js) */
	JS_SetPropertyStr(ctx, global, "__vitaLazy",
			  JS_NewCFunction(ctx, win_vita_lazy, "__vitaLazy", 4));
	JS_SetPropertyStr(ctx, global, "__vitaIsLazy",
			  JS_NewCFunction(ctx, win_vita_is_lazy,
					  "__vitaIsLazy", 2));
	JS_SetPropertyStr(ctx, global, "__vitaLoadUnit",
			  JS_NewCFunction(ctx, win_vita_load_unit,
					  "__vitaLoadUnit", 2));

	/* transport for XMLHttpRequest and fetch (prelude.js) */
	JS_SetPropertyStr(ctx, global, "__vitaFetch",
			  JS_NewCFunction(ctx, win_vita_fetch, "__vitaFetch", 7));
	JS_SetPropertyStr(ctx, global, "__vitaClipboardWrite",
			  JS_NewCFunction(ctx, win_vita_clipboard_write,
					  "__vitaClipboardWrite", 1));
	JS_SetPropertyStr(ctx, global, "__vitaLanguages",
			  JS_NewCFunction(ctx, win_vita_languages,
					  "__vitaLanguages", 0));
	JS_SetPropertyStr(ctx, global, "__vitaNow",
			  JS_NewCFunction(ctx, win_vita_now, "__vitaNow", 0));
	JS_SetPropertyStr(ctx, global, "__vitaPartDone",
			  JS_NewCFunction(ctx, win_vita_part_done,
					  "__vitaPartDone", 1));
	/* called with a node or the document as this; they were methods
	 * a page could see on every element and on document */
	JS_SetPropertyStr(ctx, global, "__vitaAttrStamp",
			  JS_NewCFunction(ctx, node_attr_stamp,
					  "__vitaAttrStamp", 0));
	JS_SetPropertyStr(ctx, global, "__vitaCreateDoctype",
			  JS_NewCFunction(ctx, doc_create_doctype,
					  "__vitaCreateDoctype", 3));
	JS_SetPropertyStr(ctx, global, "__vitaCreateDocument",
			  JS_NewCFunction(ctx, doc_create_document,
					  "__vitaCreateDocument", 3));
	JS_SetPropertyStr(ctx, global, "__vitaSetLocation",
			  JS_NewCFunction(ctx, win_vita_set_location,
					  "__vitaSetLocation", 1));
	JS_SetPropertyStr(ctx, global, "__vitaFromPrelude",
			  JS_NewCFunction(ctx, win_vita_from_prelude,
					  "__vitaFromPrelude", 0));
	/* the interfaces' shapes, for interfaces.js and nodes.js */
	ifaces_register(ctx, global);
	JS_SetPropertyStr(ctx, global, "__vitaNativesOf",
			  JS_NewCFunction(ctx, win_vita_natives_of,
					  "__vitaNativesOf", 1));
	JS_SetPropertyStr(ctx, global, "__vitaURLParse",
			  JS_NewCFunction(ctx, win_vita_url_parse,
					  "__vitaURLParse", 2));
	JS_SetPropertyStr(ctx, global, "__vitaURLSet",
			  JS_NewCFunction(ctx, win_vita_url_set,
					  "__vitaURLSet", 3));
	JS_SetPropertyStr(ctx, global, "__vitaURLForm",
			  JS_NewCFunction(ctx, win_vita_url_form,
					  "__vitaURLForm", 1));
	JS_SetPropertyStr(ctx, global, "__vitaURLFormString",
			  JS_NewCFunction(ctx, win_vita_url_form_string,
					  "__vitaURLFormString", 1));
	JS_SetPropertyStr(ctx, global, "__vitaIsNode",
			  JS_NewCFunction(ctx, win_vita_is_node,
					  "__vitaIsNode", 1));
	JS_SetPropertyStr(ctx, global, "__vitaPlainObject",
			  JS_NewCFunction(ctx, win_vita_plain_object,
					  "__vitaPlainObject", 1));
	JS_SetPropertyStr(ctx, global, "__vitaOwnKeyCount",
			  JS_NewCFunction(ctx, win_vita_own_key_count,
					  "__vitaOwnKeyCount", 1));
	JS_SetPropertyStr(ctx, global, "__vitaHTMLDDA",
			  JS_NewCFunction(ctx, win_vita_html_dda,
					  "__vitaHTMLDDA", 1));
	/* named as a getter is, being one (prelude.js) */
	JS_SetPropertyStr(ctx, global, "__vitaLiveCollection",
			  JS_NewCFunction(ctx, win_vita_live_collection,
					  "__vitaLiveCollection", 3));
	JS_SetPropertyStr(ctx, global, "__vitaIndeterminate",
			  JS_NewCFunction(ctx, win_vita_indeterminate,
					  "__vitaIndeterminate", 2));
	JS_SetPropertyStr(ctx, global, "__vitaChecked",
			  JS_NewCFunctionMagic(ctx, win_vita_checked,
					       "__vitaChecked", 2,
					       JS_CFUNC_generic_magic, 0));
	JS_SetPropertyStr(ctx, global, "__vitaSelected",
			  JS_NewCFunctionMagic(ctx, win_vita_checked,
					       "__vitaSelected", 2,
					       JS_CFUNC_generic_magic, 1));
	JS_SetPropertyStr(ctx, global, "__vitaSelect",
			  JS_NewCFunction(ctx, win_vita_select,
					  "__vitaSelect", 2));
	JS_SetPropertyStr(ctx, global, "__vitaWindowProperties",
			  JS_NewCFunction(ctx, win_vita_window_properties,
					  "__vitaWindowProperties", 1));
	JS_SetPropertyStr(ctx, global, "__vitaLiveItems",
			  JS_NewCFunction(ctx, win_vita_live_items,
					  "__vitaItems", 0));
	JS_SetPropertyStr(ctx, global, "__vitaDatasetGet",
			  JS_NewCFunction(ctx, node_get_dataset,
					  "get dataset", 0));
	JS_SetPropertyStr(ctx, global, "__vitaNodeProtos",
			  JS_NewCFunction(ctx, win_vita_node_protos,
					  "__vitaNodeProtos", 1));
	JS_SetPropertyStr(ctx, global, "__vitaInspect",
			  JS_NewCFunction(ctx, win_vita_inspect,
					  "__vitaInspect", 1));
	JS_SetPropertyStr(ctx, global, "__vitaStackText",
			  JS_NewCFunction(ctx, win_vita_stack_text,
					  "__vitaStackText", 0));
	JS_SetPropertyStr(ctx, global, "__vitaNavigatePost",
			  JS_NewCFunction(ctx, win_vita_navigate_post,
					  "__vitaNavigatePost", 3));
	JS_SetPropertyStr(ctx, global, "__vitaFetchAbort",
			  JS_NewCFunction(ctx, win_vita_fetch_abort, "__vitaFetchAbort", 1));

	/* layout geometry, scrolling and event dispatch (prelude.js) */
	JS_SetPropertyStr(ctx, global, "__vitaFind",
			  JS_NewCFunction(ctx, win_vita_find, "__vitaFind", 2));
	JS_SetPropertyStr(ctx, global, "__vitaConnected",
			  JS_NewCFunction(ctx, win_vita_connected,
					  "__vitaConnected", 1));
	JS_SetPropertyStr(ctx, global, "__vitaTreeRoot",
			  JS_NewCFunction(ctx, win_vita_tree_root,
					  "__vitaTreeRoot", 1));
	JS_SetPropertyStr(ctx, global, "__vitaIsAncestor",
			  JS_NewCFunction(ctx, win_vita_is_ancestor,
					  "__vitaIsAncestor", 2));
	JS_SetPropertyStr(ctx, global, "__vitaMOWatch",
			  JS_NewCFunction(ctx, win_vita_mo_watch,
					  "__vitaMOWatch", 4));
	JS_SetPropertyStr(ctx, global, "__vitaMOUnwatch",
			  JS_NewCFunction(ctx, win_vita_mo_unwatch,
					  "__vitaMOUnwatch", 1));
	JS_SetPropertyStr(ctx, global, "__vitaUtf8Encode",
			  JS_NewCFunction(ctx, win_vita_utf8_encode,
					  "__vitaUtf8Encode", 1));
	JS_SetPropertyStr(ctx, global, "__vitaUtf8Decode",
			  JS_NewCFunction(ctx, win_vita_utf8_decode,
					  "__vitaUtf8Decode", 1));
	JS_SetPropertyStr(ctx, global, "__vitaNodeTypeTest",
			  JS_NewCFunction(ctx, win_vita_node_type_test,
					  "__vitaNodeTypeTest", 1));
	JS_SetPropertyStr(ctx, global, "__vitaCECandidates",
			  JS_NewCFunction(ctx, win_vita_ce_candidates,
					  "__vitaCECandidates", 2));
	/* the tree generation itself, for the prelude to read without a
	 * call: an ArrayBuffer over the static counter, never freed */
	JS_SetPropertyStr(ctx, global, "__vitaGenBuf",
			  JS_NewArrayBuffer(ctx, (uint8_t *)vita_gens,
					    sizeof(vita_gens), NULL, NULL,
					    false));
	JS_SetPropertyStr(ctx, global, "__vitaFindById",
			  JS_NewCFunction(ctx, win_vita_find_by_id,
					  "__vitaFindById", 2));
	JS_SetPropertyStr(ctx, global, "__vitaElementStep",
			  JS_NewCFunction(ctx, win_vita_element_step,
					  "__vitaElementStep", 2));
	JS_SetPropertyStr(ctx, global, "__vitaSelectorNative",
			  JS_NewCFunction(ctx, win_vita_selector_native,
					  "__vitaSelectorNative", 2));
	JS_SetPropertyStr(ctx, global, "__vitaTagQuery",
			  JS_NewCFunction(ctx, win_vita_tag_query,
					  "__vitaTagQuery", 3));
	JS_SetPropertyStr(ctx, global, "__vitaClosestTag",
			  JS_NewCFunction(ctx, win_vita_closest_tag,
					  "__vitaClosestTag", 3));
	JS_SetPropertyStr(ctx, global, "__vitaSelector",
			  JS_NewCFunction(ctx, win_vita_selector,
					  "__vitaSelector", 1));
	JS_SetPropertyStr(ctx, global, "__vitaModuleState",
			  JS_NewCFunction(ctx, win_vita_module_state,
					  "__vitaModuleState", 2));
	JS_SetPropertyStr(ctx, global, "__vitaDomGen",
			  JS_NewCFunction(ctx, win_vita_dom_gen, "__vitaDomGen", 0));
	JS_SetPropertyStr(ctx, global, "__vitaSourceExcerpt",
			  JS_NewCFunction(ctx, win_vita_source_excerpt,
					  "__vitaSourceExcerpt", 3));
	JS_SetPropertyStr(ctx, global, "__vitaSetSheetText",
			  JS_NewCFunction(ctx, win_vita_set_sheet_text,
					  "__vitaSetSheetText", 2));
	JS_SetPropertyStr(ctx, global, "__vitaMessageNote",
			  JS_NewCFunction(ctx, win_vita_message_note,
					  "__vitaMessageNote", 1));
	JS_SetPropertyStr(ctx, global, "__vitaAtob",
			  JS_NewCFunction(ctx, win_vita_atob, "__vitaAtob", 1));
	JS_SetPropertyStr(ctx, global, "__vitaBtoa",
			  JS_NewCFunction(ctx, win_vita_btoa, "__vitaBtoa", 1));
	JS_SetPropertyStr(ctx, global, "__vitaShadowNote",
			  JS_NewCFunction(ctx, win_vita_shadow_note,
					  "__vitaShadowNote", 1));
	JS_SetPropertyStr(ctx, global, "__vitaShadowTemplates",
			  JS_NewCFunction(ctx, win_vita_shadow_templates,
					  "__vitaShadowTemplates", 0));
	JS_SetPropertyStr(ctx, global, "__vitaParsedTemplates",
			  JS_NewCFunction(ctx, win_vita_parsed_templates,
					  "__vitaParsedTemplates", 0));
	JS_SetPropertyStr(ctx, global, "__vitaSetFocus",
			  JS_NewCFunction(ctx, win_vita_set_focus,
					  "__vitaSetFocus", 1));
	JS_SetPropertyStr(ctx, global, "__vitaWatchMisses",
			  JS_NewCFunction(ctx, win_vita_watch_misses,
					  "__vitaWatchMisses", 2));
	JS_SetPropertyStr(ctx, global, "__vitaMisses",
			  JS_NewCFunction(ctx, win_vita_misses,
					  "__vitaMisses", 0));
	JS_SetPropertyStr(ctx, global, "__vitaAttachShadow",
			  JS_NewCFunction(ctx, win_vita_attach_shadow,
					  "__vitaAttachShadow", 2));
	JS_SetPropertyStr(ctx, global, "__vitaShadowRoot",
			  JS_NewCFunction(ctx, win_vita_shadow_root,
					  "__vitaShadowRoot", 1));
	JS_SetPropertyStr(ctx, global, "__vitaShadowHost",
			  JS_NewCFunction(ctx, win_vita_shadow_host,
					  "__vitaShadowHost", 2));
	JS_SetPropertyStr(ctx, global, "__vitaTopLayer",
			  JS_NewCFunction(ctx, win_vita_top_layer,
					  "__vitaTopLayer", 3));
	JS_SetPropertyStr(ctx, global, "__vitaFullscreen",
			  JS_NewCFunction(ctx, win_vita_fullscreen,
					  "__vitaFullscreen", 1));
	JS_SetPropertyStr(ctx, global, "__vitaPopover",
			  JS_NewCFunction(ctx, win_vita_popover,
					  "__vitaPopover", 2));
	JS_SetPropertyStr(ctx, global, "__vitaBox",
			  JS_NewCFunction(ctx, win_vita_box, "__vitaBox", 1));
	JS_SetPropertyStr(ctx, global, "__vitaEditStart",
			  JS_NewCFunction(ctx, win_vita_edit_start,
					  "__vitaEditStart", 2));
	JS_SetPropertyStr(ctx, global, "__vitaCssColour",
			  JS_NewCFunction(ctx, win_vita_css_colour,
					  "__vitaCssColour", 2));
	JS_SetPropertyStr(ctx, global, "__vitaInputValue",
			  JS_NewCFunction(ctx, win_vita_input_value,
					  "__vitaInputValue", 2));
	JS_SetPropertyStr(ctx, global, "__vitaImageState",
			  JS_NewCFunction(ctx, win_vita_image_state,
					  "__vitaImageState", 1));
	JS_SetPropertyStr(ctx, global, "__vitaIdleMs",
			  JS_NewCFunction(ctx, win_vita_idle_ms,
					  "__vitaIdleMs", 0));
	JS_SetPropertyStr(ctx, global, "__vitaScriptForceAsync",
			  JS_NewCFunction(ctx, win_vita_script_force_async,
					  "__vitaScriptForceAsync", 2));
	JS_SetPropertyStr(ctx, global, "__vitaOffset",
			  JS_NewCFunction(ctx, win_vita_offset,
					  "__vitaOffset", 1));
	JS_SetPropertyStr(ctx, global, "__vitaSerialize",
			  JS_NewCFunction(ctx, win_vita_serialize,
					  "__vitaSerialize", 2));
	JS_SetPropertyStr(ctx, global, "__vitaCurrentSrc",
			  JS_NewCFunction(ctx, win_vita_current_src,
					  "__vitaCurrentSrc", 1));
	JS_SetPropertyStr(ctx, global, "__vitaUserActive",
			  JS_NewCFunction(ctx, win_vita_user_active,
					  "__vitaUserActive", 0));
	{
		size_t w;

		for (w = 0; w < sizeof(wa_natives) / sizeof(wa_natives[0]);
		     w++) {
			JS_SetPropertyStr(ctx, global, wa_natives[w].name,
				JS_NewCFunction(ctx, wa_natives[w].fn,
						wa_natives[w].name,
						wa_natives[w].len));
		}
	}
	JS_SetPropertyStr(ctx, global, "__vitaMseOpen",
			  JS_NewCFunction(ctx, win_vita_mse_open,
					  "__vitaMseOpen", 2));
	JS_SetPropertyStr(ctx, global, "__vitaMseAddBuffer",
			  JS_NewCFunction(ctx, win_vita_mse_add,
					  "__vitaMseAddBuffer", 2));
	JS_SetPropertyStr(ctx, global, "__vitaMseRemoveBuffer",
			  JS_NewCFunction(ctx, win_vita_mse_remove_buffer,
					  "__vitaMseRemoveBuffer", 2));
	JS_SetPropertyStr(ctx, global, "__vitaMseAppend",
			  JS_NewCFunction(ctx, win_vita_mse_append,
					  "__vitaMseAppend", 3));
	JS_SetPropertyStr(ctx, global, "__vitaMseOp",
			  JS_NewCFunction(ctx, win_vita_mse_op,
					  "__vitaMseOp", 5));
	JS_SetPropertyStr(ctx, global, "__vitaMseKey",
			  JS_NewCFunction(ctx, win_vita_mse_key,
					  "__vitaMseKey", 3));
	JS_SetPropertyStr(ctx, global, "__vitaMseGet",
			  JS_NewCFunction(ctx, win_vita_mse_get,
					  "__vitaMseGet", 3));
	JS_SetPropertyStr(ctx, global, "__vitaMediaOpenBytes",
			  JS_NewCFunction(ctx, win_vita_media_open_bytes,
					  "__vitaMediaOpenBytes", 3));
	JS_SetPropertyStr(ctx, global, "__vitaMediaOpen",
			  JS_NewCFunction(ctx, win_vita_media_open,
					  "__vitaMediaOpen", 4));
	JS_SetPropertyStr(ctx, global, "__vitaMediaClose",
			  JS_NewCFunction(ctx, win_vita_media_close,
					  "__vitaMediaClose", 1));
	JS_SetPropertyStr(ctx, global, "__vitaMediaControl",
			  JS_NewCFunction(ctx, win_vita_media_control,
					  "__vitaMediaControl", 4));
	JS_SetPropertyStr(ctx, global, "__vitaMediaTime",
			  JS_NewCFunction(ctx, win_vita_media_time,
					  "__vitaMediaTime", 1));
	JS_SetPropertyStr(ctx, global, "__vitaMediaCanPlay",
			  JS_NewCFunction(ctx, win_vita_media_can_play,
					  "__vitaMediaCanPlay", 2));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasPath",
			  JS_NewCFunction(ctx, win_vita_canvas_path,
					  "__vitaCanvasPath", 6));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasImage",
			  JS_NewCFunction(ctx, win_vita_canvas_image,
					  "__vitaCanvasImage", 9));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasImageSize",
			  JS_NewCFunction(ctx, win_vita_canvas_image_size,
					  "__vitaCanvasImageSize", 1));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasRead",
			  JS_NewCFunction(ctx, win_vita_canvas_read,
					  "__vitaCanvasRead", 5));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasWrite",
			  JS_NewCFunction(ctx, win_vita_canvas_write,
					  "__vitaCanvasWrite", 10));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasClear",
			  JS_NewCFunction(ctx, win_vita_canvas_clear,
					  "__vitaCanvasClear", 5));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasText",
			  JS_NewCFunction(ctx, win_vita_canvas_text,
					  "__vitaCanvasText", 11));
	JS_SetPropertyStr(ctx, global, "__vitaCanvasMeasure",
			  JS_NewCFunction(ctx, win_vita_canvas_measure,
					  "__vitaCanvasMeasure", 5));
	JS_SetPropertyStr(ctx, global, "__vitaGap",
			  JS_NewCFunction(ctx, win_vita_gap, "__vitaGap", 1));
	JS_SetPropertyStr(ctx, global, "__vitaWsOpen",
			  JS_NewCFunction(ctx, win_vita_ws_open,
					  "__vitaWsOpen", 3));
	JS_SetPropertyStr(ctx, global, "__vitaWsSend",
			  JS_NewCFunction(ctx, win_vita_ws_send,
					  "__vitaWsSend", 2));
	JS_SetPropertyStr(ctx, global, "__vitaWsClose",
			  JS_NewCFunction(ctx, win_vita_ws_close,
					  "__vitaWsClose", 3));
	JS_SetPropertyStr(ctx, global, "__vitaWsBuffered",
			  JS_NewCFunction(ctx, win_vita_ws_buffered,
					  "__vitaWsBuffered", 1));
	JS_SetPropertyStr(ctx, global, "__vitaScriptURL",
			  JS_NewCFunction(ctx, win_vita_script_url,
					  "__vitaScriptURL", 2));
	JS_SetPropertyStr(ctx, global, "__vitaSlots",
			  JS_NewCFunction(ctx, win_vita_slots,
					  "__vitaSlots", 2));
	JS_SetPropertyStr(ctx, global, "__vitaFocusControl",
			  JS_NewCFunction(ctx, win_vita_focus_control,
					  "__vitaFocusControl", 1));
	JS_SetPropertyStr(ctx, global, "__vitaElementFromPoint",
			  JS_NewCFunction(ctx, win_vita_element_from_point,
					  "__vitaElementFromPoint", 2));
	JS_SetPropertyStr(ctx, global, "__vitaStyle",
			  JS_NewCFunction(ctx, win_vita_style, "__vitaStyle", 1));
	JS_SetPropertyStr(ctx, global, "__vitaScrollElement",
			  JS_NewCFunction(ctx, win_vita_scroll_element,
					  "__vitaScrollElement", 3));
	JS_SetPropertyStr(ctx, global, "__vitaQuietAttr",
			  JS_NewCFunction(ctx, win_vita_quiet_attr,
					  "__vitaQuietAttr", 3));
	JS_SetPropertyStr(ctx, global, "__vitaCustomProp",
			  JS_NewCFunction(ctx, win_vita_custom_prop,
					  "__vitaCustomProp", 2));
	JS_SetPropertyStr(ctx, global, "__vitaStyleMore",
			  JS_NewCFunction(ctx, win_vita_style_more,
					  "__vitaStyleMore", 2));
	JS_SetPropertyStr(ctx, global, "__vitaScroll",
			  JS_NewCFunction(ctx, win_vita_scroll, "__vitaScroll", 0));
	JS_SetPropertyStr(ctx, global, "__vitaDeviceRatio",
			  JS_NewCFunction(ctx, win_vita_device_ratio,
					  "__vitaDeviceRatio", 0));
	JS_SetPropertyStr(ctx, global, "__vitaEncoding",
			  JS_NewCFunction(ctx, win_vita_encoding, "__vitaEncoding", 0));
	JS_SetPropertyStr(ctx, global, "__vitaWatchMutations",
			  JS_NewCFunction(ctx, win_vita_watch_mutations,
					  "__vitaWatchMutations", 1));
	JS_SetPropertyStr(ctx, global, "__vitaParseFragment",
			  JS_NewCFunction(ctx, win_vita_parse_fragment,
					  "__vitaParseFragment", 3));
	JS_SetPropertyStr(ctx, global, "__vitaParseDocument",
			  JS_NewCFunction(ctx, win_vita_parse_document,
					  "__vitaParseDocument", 1));
	vita_subtle_register(ctx, global);
	vita_wasm_register(ctx, global);
	vita_intl_register(ctx, global);
	JS_SetPropertyStr(ctx, global, "__vitaFrameGlobal",
			  JS_NewCFunction(ctx, win_vita_frame_global,
					  "__vitaFrameGlobal", 1));
	JS_SetPropertyStr(ctx, global, "__vitaWorkerNew",
			  JS_NewCFunction(ctx, win_vita_worker_new,
					  "__vitaWorkerNew", 0));
	JS_SetPropertyStr(ctx, global, "__vitaWorkerClose",
			  JS_NewCFunction(ctx, win_vita_worker_close,
					  "__vitaWorkerClose", 1));
	JS_SetPropertyStr(ctx, global, "__vitaFetchSync",
			  JS_NewCFunction(ctx, win_vita_fetch_sync,
					  "__vitaFetchSync", 1));
	JS_SetPropertyStr(ctx, global, "__vitaDocWrite",
			  JS_NewCFunction(ctx, win_vita_doc_write,
					  "__vitaDocWrite", 1));
	JS_SetPropertyStr(ctx, global, "__vitaDocBase",
			  JS_NewCFunction(ctx, win_vita_doc_base,
					  "__vitaDocBase", 0));
	JS_SetPropertyStr(ctx, global, "__vitaFrameStart",
			  JS_NewCFunction(ctx, win_vita_frame_start,
					  "__vitaFrameStart", 1));
	JS_SetPropertyStr(ctx, global, "__vitaParentGlobal",
			  JS_NewCFunction(ctx, win_vita_parent_global,
					  "__vitaParentGlobal", 0));
	JS_SetPropertyStr(ctx, global, "__vitaTopGlobal",
			  JS_NewCFunction(ctx, win_vita_top_global,
					  "__vitaTopGlobal", 0));
	JS_SetPropertyStr(ctx, global, "__vitaLayoutState",
			  JS_NewCFunction(ctx, win_vita_layout_state,
					  "__vitaLayoutState", 0));
	JS_SetPropertyStr(ctx, global, "__vitaFrameOf",
			  JS_NewCFunction(ctx, win_vita_frame_of,
					  "__vitaFrameOf", 1));
	JS_SetPropertyStr(ctx, global, "__vitaFrameElement",
			  JS_NewCFunction(ctx, win_vita_frame_element,
					  "__vitaFrameElement", 0));
	JS_SetPropertyStr(ctx, global, "__vitaEntryGlobal",
			  JS_NewCFunction(ctx, win_vita_entry_global,
					  "__vitaEntryGlobal", 0));
	JS_SetPropertyStr(ctx, global, "__vitaCSSSupports",
			  JS_NewCFunction(ctx, win_vita_css_supports,
					  "__vitaCSSSupports", 1));
	JS_SetPropertyStr(ctx, global, "__vitaCreateIn",
			  JS_NewCFunction(ctx, win_vita_create_in,
					  "__vitaCreateIn", 3));
	JS_SetPropertyStr(ctx, global, "__vitaScrollTo",
			  JS_NewCFunction(ctx, win_vita_scroll_to, "__vitaScrollTo", 2));
	/* what prefers-color-scheme answers, so matchMedia and the
	 * stylesheets cannot disagree */
	JS_SetPropertyStr(ctx, global, "__vitaDarkMode",
			  nsoption_bool(prefer_dark_mode) ? JS_TRUE : JS_FALSE);
	JS_SetPropertyStr(ctx, global, "__vitaStoreLoad",
			  JS_NewCFunction(ctx, win_vita_store_load,
					  "__vitaStoreLoad", 0));
	JS_SetPropertyStr(ctx, global, "__vitaStoreSave",
			  JS_NewCFunction(ctx, win_vita_store_save,
					  "__vitaStoreSave", 1));
	JS_SetPropertyStr(ctx, global, "__vitaDispatch",
			  JS_NewCFunction(ctx, win_vita_dispatch, "__vitaDispatch", 2));

	/* the window's own listeners, which window_hook runs */
	JS_SetPropertyStr(ctx, global, "addEventListener",
			  JS_NewCFunction(ctx, win_add_event_listener,
					  "addEventListener", 2));
	JS_SetPropertyStr(ctx, global, "removeEventListener",
			  JS_NewCFunction(ctx, win_remove_event_listener,
					  "removeEventListener", 2));

	/* Node, Element and HTMLElement all share the node prototype */
	{
		JSValue ctor = JS_NewCFunction2(ctx, node_ctor, "Node", 0,
						JS_CFUNC_constructor, 0);
		JS_SetConstructor(ctx, ctor, node_proto_obj);
		JS_SetPropertyStr(ctx, global, "Node", JS_DupValue(ctx, ctor));
		JS_SetPropertyStr(ctx, global, "Element", JS_DupValue(ctx, ctor));
		JS_SetPropertyStr(ctx, global, "HTMLElement", JS_DupValue(ctx, ctor));
		JS_SetPropertyStr(ctx, global, "EventTarget", ctor);
	}
	/* every __vita* off the global, for the prelude alone: see
	 * jsthread.natives */
	{
		JSPropertyEnum *tab = NULL;
		uint32_t n = 0, i;

		thread->natives = JS_NewObjectProto(ctx, JS_NULL);
		if (JS_GetOwnPropertyNames(ctx, &tab, &n, global,
					   JS_GPN_STRING_MASK) == 0) {
			for (i = 0; i < n; i++) {
				const char *name = JS_AtomToCString(ctx,
								    tab[i].atom);

				if (name != NULL &&
				    strncmp(name, "__vita", 6) == 0) {
					JSValue v = JS_GetProperty(ctx, global,
								   tab[i].atom);

					JS_DefinePropertyValue(ctx,
						thread->natives, tab[i].atom, v,
						JS_PROP_C_W_E);
					JS_DeleteProperty(ctx, global,
							  tab[i].atom, 0);
				}
				JS_FreeCString(ctx, name);
			}
			JS_FreePropertyEnum(ctx, tab, n);
		}
	}
	JS_FreeValue(ctx, global);

	{
		const char *src = (const char *)prelude_js;
		size_t len = sizeof(prelude_js) - 1;
		uint64_t t0 = 0, t1 = 0, tr = 0;
		JSValue fn, r;
		const char *how = prelude_bc != NULL ? "bytecode" : "source";

		/*
		 * The prelude runs once per page, so its own cost is part
		 * of every load, and on the device parsing it was 374 ms of
		 * every one. Parse it once for the life of the process and
		 * keep the bytecode: QuickJS bytecode is portable between
		 * runtimes, which is how qjsc precompiles a script, so each
		 * later page reads the same buffer back instead of parsing
		 * 172 KB of source again.
		 *
		 * That left the first page of every run paying the whole
		 * parse: a build 362 log reads 828 ms for 432 KB, which was
		 * four fifths of a 1039 ms load, and the first page of a run
		 * is the home page. The compiled script cache on the memory
		 * card already holds the bytecode of a page's scripts
		 * between runs, and the prelude is larger than anything it
		 * was written for; it was excluded only because it has no
		 * URL. Give it one. Compiling it now happens once per build
		 * rather than once per boot.
		 */
		nsu_getmonotonic_ms(&t0);
		if (heap_has_function(ctx, 0)) {
			fn = heap_function(ctx, 0, JS_UNDEFINED);
			how = "template";
		} else if (prelude_bc != NULL) {
			fn = JS_ReadObject(ctx, prelude_bc, prelude_bc_len,
					   JS_READ_OBJ_BYTECODE);
			fn = heap_function(ctx, 0, fn);
		} else {
			fn = bc_load(ctx, PRELUDE_URL, src, len);
			if (JS_IsUndefined(fn)) {
				fn = JS_Eval(ctx, src, len, "<prelude>",
					     JS_EVAL_TYPE_GLOBAL |
					     JS_EVAL_FLAG_COMPILE_ONLY);
				if (!JS_IsException(fn)) {
					fn = prelude_strip_source(ctx, fn);
					bc_store_now(ctx, PRELUDE_URL, src,
						     len, fn);
				}
			} else {
				how = "card";
			}
			/* and keep it in memory for this run's later pages */
			if (!JS_IsException(fn)) {
				uint8_t *out;
				size_t out_len = 0;

				out = JS_WriteObject(ctx, &out_len, fn,
						     JS_WRITE_OBJ_BYTECODE);
				if (out != NULL) {
					prelude_bc = out;
					prelude_bc_len = out_len;
				}
			}
			fn = heap_function(ctx, 0, fn);
		}
		/* reading or compiling it, apart from running it */
		nsu_getmonotonic_ms(&tr);
		prelude_parts_line[0] = '\0';
		prelude_part_t = now_tenths();
		if (JS_IsException(fn)) {
			qjs_report_exception_src(ctx, "<prelude>", src, len);
			JS_FreeValue(ctx, fn);
			ok = false;
		} else {
			/* its own reads that find nothing are not the
			   page's */
			miss_quiet = true;
			r = JS_EvalFunction(ctx, fn);
			/* the prelude is one function of N, the natives */
			if (!JS_IsException(r) && JS_IsFunction(ctx, r)) {
				JSValue f = r, g = JS_GetGlobalObject(ctx);

				/* this is the global, which is its window */
				r = JS_Call(ctx, f, g, 1, &thread->natives);
				JS_FreeValue(ctx, g);
				JS_FreeValue(ctx, f);
			}
			miss_quiet = false;
			if (JS_IsException(r)) {
				qjs_report_exception_src(ctx, "<prelude>",
							 src, len);
				ok = false;
			}
			JS_FreeValue(ctx, r);
		}
		nsu_getmonotonic_ms(&t1);
		/*
		 * Once per page, before a line of the page's own script.
		 * A quarter of a second of every load on the device, and
		 * it was in none of the buckets.
		 */
		vitasurf_ms_prelude += (unsigned int)(t1 - t0);
		vita_log("qjs: prelude %u KB ran in %u ms (%s, %u ms of it "
			 "reading)", (unsigned int)(len / 1024),
			 (unsigned int)(t1 - t0), how, (unsigned int)(tr - t0));
		if (prelude_parts_line[0] != '\0') {
			vita_log("qjs: prelude by part (ms): %s",
				 prelude_parts_line);
		}
		prelude_part_t = 0;
	}
	return ok;
}

/* ------------------------------------------------------------------------ */
/* js.h interface                                                           */

void js_initialise(void)
{
	nserror err;

	/*
	 * Register the JavaScript content type. Without this the HTML
	 * handler finds no handler for text/javascript and silently skips
	 * every script, which looks like a very fast engine in the log.
	 */
	err = javascript_init();
	/*
	 * The engine's version, and whether it is our build, because how
	 * large a compiled script is depends on both. Stock quickjs-ng
	 * keeps a copy of every function's text so that toString can
	 * return it, and a nested function's text again inside each
	 * function around it; ours (scripts/build-quickjs.sh) shares one
	 * copy of the script between its functions. (A build 362 log
	 * cached 73 KB for 221 KB of source, but that script was
	 * YouTube's page data, nearly all literals and little function
	 * text.)
	 */
	dom_event_set_window_hook(window_hook, NULL);
	vitasurf_composed = composed_hook;
	/* libdom counts its own changes into the counters the caches are
	   kept by, the parser's included (VitaSurf) */
	dom_vita_set_generations(&vita_dom_gen, &vita_tree_gen, &vita_id_gen);
	dom_vita_set_id_gain_generation(&vita_id_gain);
	dom_vita_set_named_gain(named_gained);
	/* each script fetched is compiled on another core as it arrives
	   (precompile.c) */
	vitasurf_script_fetched = precompile_offer;
	vita_log("qjs: QuickJS compiled as %s code",
		 JS_InterpreterInstructionSet());
	/* the native harness's way to the interpreter check */
	if (getenv("VITASURF_JS_CHECK") != NULL)
		vita_js_interpreter_check();
#ifdef QJS_VERSION_MAJOR
	vita_log("qjs: QuickJS engine initialised (content handler %s), "
		 "quickjs-ng %d.%d.%d%s, %s",
		 err == NSERROR_OK ? "registered" : "FAILED",
		 QJS_VERSION_MAJOR, QJS_VERSION_MINOR, QJS_VERSION_PATCH,
		 QJS_VERSION_SUFFIX,
#ifdef QJS_VITASURF_SHARED_SOURCE
		 "functions share their script's source"
#else
		 "stock build, every function keeps its own source"
#endif
		 );
#else
	vita_log("qjs: QuickJS engine initialised (content handler %s), "
		 "version not reported by the headers",
		 err == NSERROR_OK ? "registered" : "FAILED");
#endif
}

/*
 * The interpreter check (VitaSurf): a fixed piece of script, timed in its
 * parts, so that what a build does to script speed on the Vita can be
 * read off one line of the log whatever the network did. The site test
 * runs it as it begins. A fresh runtime on the pools a page's runtime
 * uses, so the allocator is the page's; the answers are logged too, so a
 * part that went wrong shows.
 */
static const char interpreter_check_js[] =
	"function fib(n){return n<2?n:fib(n-1)+fib(n-2)}"
	"function P(x,y){this.x=x;this.y=y}"
	"P.prototype.len=function(){return this.x*this.x+this.y*this.y};"
	"({calls:function(){return fib(26)},"
	"methods:function(){var s=0;for(var i=0;i<60000;i++){var p=new P(i,i+1);"
	"s+=p.len()&1023}return s},"
	"properties:function(){var o={a:1,b:2,c:3,d:4},s=0;"
	"for(var i=0;i<150000;i++){o.a=o.b+o.c;o.d=o.a^i;s+=o.d&7}return s},"
	"closures:function(){var f=[];for(var i=0;i<20000;i++)"
	"f.push((function(k){return function(){return k*2}})(i));var s=0;"
	"for(var j=0;j<f.length;j++)s+=f[j]();return s},"
	"strings:function(){var s='';for(var i=0;i<20000;i++)"
	"s+=String.fromCharCode(97+i%26);var n=0;"
	"for(var j=0;j<8000;j++)n+=s.indexOf('xyz',j);"
	"return n+s.split('a').length},"
	"arrays:function(){var a=[];for(var i=0;i<30000;i++)a.push((i*7919)%30011);"
	"a.sort(function(x,y){return x-y});"
	"return a.filter(function(v){return v&1}).map(function(v){return v*2}).length}})";

void vita_js_interpreter_check(void)
{
	static const char *const parts[] = {
		"calls", "methods", "properties", "closures", "strings",
		"arrays",
	};
	struct qjs_pool *pool = qjs_pool_create();
	JSRuntime *rt = JS_NewRuntime2(qjs_pool_functions(), pool);
	JSContext *ctx = rt != NULL ? JS_NewContext(rt) : NULL;
	JSValue set;
	char line[400];
	size_t used = 0;
	uint64_t total = 0;
	unsigned int i;

	if (ctx == NULL) {
		if (rt != NULL)
			JS_FreeRuntime(rt);
		qjs_pool_destroy(pool);
		return;
	}
	set = JS_Eval(ctx, interpreter_check_js,
		      sizeof(interpreter_check_js) - 1, "<check>",
		      JS_EVAL_TYPE_GLOBAL);
	line[0] = '\0';
	for (i = 0; i < sizeof(parts) / sizeof(parts[0]) &&
		    !JS_IsException(set); i++) {
		JSValue fn = JS_GetPropertyStr(ctx, set, parts[i]);
		uint64_t t0 = bind_now_us(), us;
		JSValue r = JS_Call(ctx, fn, JS_UNDEFINED, 0, NULL);
		int64_t v = 0;

		us = bind_now_us() - t0;
		total += us;
		if (JS_IsException(r))
			JS_FreeValue(ctx, JS_GetException(ctx));
		else
			JS_ToInt64(ctx, &v, r);
		if (used < sizeof(line))
			used += snprintf(line + used, sizeof(line) - used,
					 "%s%s %u ms (%d)", i ? ", " : "",
					 parts[i], (unsigned int)(us / 1000),
					 (int)(v & 0x7fffffff));
		JS_FreeValue(ctx, r);
		JS_FreeValue(ctx, fn);
	}
	if (JS_IsException(set))
		JS_FreeValue(ctx, JS_GetException(ctx));
	JS_FreeValue(ctx, set);
	vita_log("qjs: interpreter check, QuickJS as %s code: %s; %u ms in "
		 "all", JS_InterpreterInstructionSet(), line,
		 (unsigned int)(total / 1000));
	JS_FreeContext(ctx);
	JS_FreeRuntime(rt);
	qjs_pool_destroy(pool);
}

void js_finalise(void)
{
}

static JSModuleDef *qjs_module_loader(JSContext *ctx, const char *name,
				      void *opaque);
static char *qjs_module_normalize(JSContext *ctx, const char *base,
				  const char *name, void *opaque);

/*
 * A promise rejected with nobody to catch it. QuickJS calls this when the
 * rejection happens and again if a handler turns up late; only the first
 * is worth telling the page about.
 */
static void qjs_rejection_tracker(JSContext *ctx, JSValueConst promise,
				  JSValueConst reason, bool is_handled,
				  void *opaque)
{
	JSValue global, fn;

	(void)opaque;
	if (ctx == NULL) {
		return;
	}
	/* a job the time budget stopped, not the page's rejection */
	if (!is_handled && is_budget_interrupt(ctx, reason)) {
		return;
	}
	/*
	 * A handler attached after the rejection cancels the report: the
	 * prelude holds it for a turn so a .catch() added later in the
	 * same tick -- which is how frameworks write it -- takes it off
	 * the list rather than being called an error.
	 */
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, is_handled ? "__vitaRejectionHandled"
				       : "__vitaReportRejection");
	if (JS_IsFunction(ctx, fn)) {
		JSValue args[2], r;

		args[0] = is_handled ? JS_DupValue(ctx, promise)
				     : JS_DupValue(ctx, reason);
		args[1] = JS_DupValue(ctx, promise);
		r = JS_Call(ctx, fn, global, 2, args);
		if (JS_IsException(r)) {
			qjs_absorb_or_rethrow(ctx);
		}
		JS_FreeValue(ctx, r);
		JS_FreeValue(ctx, args[0]);
		JS_FreeValue(ctx, args[1]);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
}

/*
 * Every heap there is, so that a page going away can be taken off the one
 * that holds it as its top page (js_page_destroyed, VitaSurf).
 */
static jsheap *all_heaps;
/* the top page a heap had, once that page has gone */
static char heap_doc_gone;

/* a heap leaves the list as it is freed */
static void heap_forget(jsheap *heap)
{
	jsheap **pp;

	for (pp = &all_heaps; *pp != NULL; pp = &(*pp)->all_next) {
		if (*pp == heap) {
			*pp = heap->all_next;
			return;
		}
	}
}

/*
 * A page is being freed (html_destroy). heap_for_page finds a page's heap
 * by the page's address, and a page made later at the same address had
 * been given the heap of the one freed there: in build 922's site test
 * Medium's page was given The Verge's retired runtime, 65 MB of what The
 * Verge left still in it and waiting to be freed, and ran out of memory.
 */
void js_page_destroyed(struct html_content *htmlc)
{
	jsheap *h;

	for (h = all_heaps; h != NULL; h = h->all_next) {
		if (h->top_doc == (void *)htmlc) {
			h->top_doc = &heap_doc_gone;
		}
	}
}

nserror js_newheap(int timeout, jsheap **heap)
{
	jsheap *ret = calloc(1, sizeof(*ret));

	if (ret == NULL) {
		return NSERROR_NOMEM;
	}
	ret->all_next = all_heaps;
	all_heaps = ret;
	/*
	 * The timeout is NetSurf's script_timeout option, in seconds, and 0
	 * means no limit. On the device there is none (VitaSurf): a browser
	 * does not stop a page's script by itself, it says the page is busy
	 * and lets the user choose, and the busy overlay does that here,
	 * Circle stopping the script. A limit stopped real work: the Vita
	 * runs script some 25 times slower than a desktop, and claude.ai's
	 * Cloudflare check computed for more than the 20 s it allowed and
	 * then reported its widget crashed. A Choices file written by an
	 * earlier build carries script_timeout:20, so the option is not
	 * read. The native harness keeps it, so that a test can drive a
	 * budget of one second.
	 */
#ifdef __vita__
	timeout = 0;
#endif
	ret->timeout = timeout;
	/*
	 * The runtime itself is made when the window's first page wants a
	 * thread (heap_start): an iframe's window runs its scripts in the
	 * runtime of the window at the top of its tree, so that script in
	 * the frame and in the page around it can reach each other's
	 * objects, and a runtime of its own would go unused (VitaSurf).
	 */
	*heap = ret;
	return NSERROR_OK;
}

/* make a heap's runtime, if it has none yet */
static nserror heap_start(jsheap *ret)
{
	if (ret->rt != NULL) {
		return NSERROR_OK;
	}
	/*
	 * Script's small blocks come from pools of our own rather than
	 * newlib's malloc, which takes a lock on every call; see
	 * qjs_alloc.c (VitaSurf).
	 */
	ret->pool = qjs_pool_create();
	ret->rt = JS_NewRuntime2(qjs_pool_functions(), ret->pool);
	if (ret->rt != NULL) {
		/* a SharedArrayBuffer may be shared with an audio worklet's
		 * runtime, so all of them are counted blocks (worklet.c) */
		JS_SetSharedArrayBufferFunctions(ret->rt, wk_sab_functions());
		JS_SetPropertyMissHook(ret->rt, qjs_miss_hook);
		JS_SetEngineThrowHook(ret->rt, qjs_throw_hook);
	}
	if (ret->rt == NULL) {
		qjs_pool_destroy(ret->pool);
		ret->pool = NULL;
		return NSERROR_NOMEM;
	}
	/* the report follows the newest runtime, a page's own */
	qjs_memory_rt = ret->rt;
	/* the first touch of a lazy property runs its unit (lazy.js) */
	JS_SetLazyPropertyHandler(ret->rt, qjs_lazy_handler);
	/* transfers keep moving through a long compile */
	JS_SetCompileTickHandler(ret->rt, qjs_compile_tick, NULL);
	/*
	 * Keep a page's scripts within a sensible slice of the heap: 96 MB
	 * of the 176 MB heap there used to be, the same share of the heap
	 * there is now (it is sized at startup; see vita_heap.c), and never
	 * less than 96 MB. The rest of the heap holds the document, the box
	 * tree and the image cache. Large application bundles need most of
	 * this for their bytecode alone.
	 *
	 * The stack limit is QuickJS's own recursion guard, measured against
	 * the C stack. The main thread has 4 MB (VITASURF_STACK_KB) and
	 * script runs on it, so 1 MB still leaves room for the CSS selection
	 * and layout recursion underneath. Minified bundles nest deeply
	 * enough that 512 KB aborted them with a stack overflow.
	 */
	JS_SetModuleLoaderFunc(ret->rt, qjs_module_normalize,
			       qjs_module_loader, NULL);
	JS_SetDynamicImportHook(ret->rt, qjs_dynamic_import_hook);
	JS_SetHostPromiseRejectionTracker(ret->rt, qjs_rejection_tracker, NULL);
	{
		size_t limit = (size_t)vita_heap_size_kb() / 176 * 96 * 1024;

		if (limit < (size_t)96 * 1024 * 1024) {
			limit = (size_t)96 * 1024 * 1024;
		}
		JS_SetMemoryLimit(ret->rt, limit);
		ret->limit_kb = (unsigned int)(limit / 1024);
		/*
		 * A cycle collection walks everything live, and QuickJS
		 * ran the next once the heap was half again what the last
		 * left, from 256 KB: script that makes cyclic garbage fast,
		 * as an obfuscated virtual machine does, paid for a walk of
		 * the whole heap every few megabytes (VitaSurf). Three times
		 * what is left, at least 8 MB more and at most 32 MB more
		 * as first set, and short of the limit, which also keeps at
		 * least the old half: tests/bench/gc-churn.html?live=30000 ran 9
		 * collections in 210 ms where it ran 28 in 330, and with
		 * 150000 objects live 9 where it ran 14, in the same time.
		 * At least 24 MB more and at most 48 MB: a collection took
		 * 0.5 to 1.3 s on the Vita over script heaps of 7 to 35 MB,
		 * and in build 751's site test most pages ran two while
		 * loading, the first with nearly everything still live
		 * (GitHub 1.8 s of 14.7, Apple 1.6 s of 12.3, CNN 2.2 s).
		 */
		JS_SetGCGrowth(ret->rt, 200, (size_t)24 * 1024 * 1024,
			       (size_t)48 * 1024 * 1024);		vita_log("qjs: script memory limit %u MB of a %u MB heap",
			 (unsigned int)(limit / (1024 * 1024)),
			 vita_heap_size_kb() / 1024);
	}
	{
		/*
		 * Measured against the stack the thread actually got, never
		 * against the one that was asked for: a guard larger than
		 * the stack it guards never fires, and the overflow then
		 * arrives as a data abort rather than a catchable error.
		 * That is what happened when --gc-sections dropped the
		 * stack size request and left the runtime's 256 KB default
		 * behind while this was set to a megabyte.
		 *
		 * Half the stack, so the CSS selection and layout recursion
		 * underneath still have room, and capped so a large stack
		 * does not let a runaway script recurse for seconds before
		 * the guard notices.
		 */
		size_t js_stack = JS_STACK_DEFAULT;

		if (vita_main_stack_bytes > 0) {
			js_stack = vita_main_stack_bytes / 2;
			if (js_stack > JS_STACK_MAX) js_stack = JS_STACK_MAX;
			if (js_stack < JS_STACK_MIN) js_stack = JS_STACK_MIN;
		}
		JS_SetMaxStackSize(ret->rt, js_stack);
		vita_log("qjs: recursion guard %u KB of a %u KB stack",
			 (unsigned int)(js_stack / 1024),
			 (unsigned int)(vita_main_stack_bytes / 1024));
	}
	/* register the shared node class once per runtime */
	JS_NewClassID(ret->rt, &node_class_id);
	JS_NewClass(ret->rt, node_class_id, &node_class);
	JS_NewClassID(ret->rt, &dataset_class_id);
	JS_NewClass(ret->rt, dataset_class_id, &dataset_class);
	JS_NewClassID(ret->rt, &live_coll_class_id);
	JS_NewClass(ret->rt, live_coll_class_id, &live_coll_class);
	JS_NewClassID(ret->rt, &doc_class_id);
	JS_NewClass(ret->rt, doc_class_id, &doc_class);
	JS_NewClassID(ret->rt, &winprops_class_id);
	JS_NewClass(ret->rt, winprops_class_id, &winprops_class);
	return NSERROR_OK;
}

void js_destroyheap(jsheap *heap)
{
	if (heap == NULL) {
		return;
	}
	if (heap->live_threads > 0) {
		heap->pending_destroy = true;
		return;
	}
	if (heap->closed_uncollected > 0) {
		guit->misc->schedule(-1, heap_collect_cb, heap);
	}
	if (heap->rt != NULL) {
		if (qjs_memory_rt == heap->rt)
			qjs_memory_rt = NULL;
		qjs_miss_drop(heap->rt);
		heap_drop_functions(heap);
		JS_FreeRuntime(heap->rt);
		qjs_pool_destroy(heap->pool);
	}
	heap_forget(heap);
	free(heap);
}

/** Whether a space-separated list holds a token, ignoring ASCII case. */
static bool has_token(const char *s, size_t len, const char *token)
{
	size_t tl = strlen(token), i = 0, start;

	while (i < len) {
		while (i < len && (s[i] == ' ' || s[i] == '\t' ||
				   s[i] == '\n' || s[i] == '\r' ||
				   s[i] == '\f')) {
			i++;
		}
		start = i;
		while (i < len && s[i] != ' ' && s[i] != '\t' &&
		       s[i] != '\n' && s[i] != '\r' && s[i] != '\f') {
			i++;
		}
		if (i - start == tl && strncasecmp(s + start, token, tl) == 0) {
			return true;
		}
	}
	return false;
}

/*
 * Whether a frame's sandbox attribute keeps its page from running script
 * (VitaSurf). A sandboxed frame is meant to be its own opaque origin,
 * which is not done here, so script runs only where the sandbox would
 * not have isolated it anyway: with both allow-scripts and
 * allow-same-origin. Anything else runs none. That is what keeps the
 * scripts of an untrusted srcdoc -- an HTML mail, say -- out of the page
 * showing it.
 */
static bool frame_sandbox_blocks_scripts(struct browser_window *bw)
{
	dom_string *name, *v = NULL;
	bool blocked = false;

	if (bw == NULL || bw->frame_node == NULL) {
		return false;
	}
	if (dom_string_create((const uint8_t *)"sandbox", SLEN("sandbox"),
			      &name) != DOM_NO_ERR) {
		return true;
	}
	if (dom_element_get_attribute(bw->frame_node, name, &v) ==
	    DOM_NO_ERR && v != NULL) {
		const char *s = dom_string_data(v);
		size_t len = dom_string_byte_length(v);

		blocked = !(has_token(s, len, "allow-scripts") &&
			    has_token(s, len, "allow-same-origin"));
		dom_string_unref(v);
	}
	dom_string_unref(name);
	return blocked;
}

/*
 * The newlib heap a new realm needs left over (VitaSurf). A realm is the
 * prelude's objects and then the page's own, 2.4 MB of the runtime before
 * a line of the page runs. A build 472 log on claude.ai made the Google
 * sign-in frame's page with 2.6 MB of the heap left: its prelude ran out
 * of memory halfway, and the frame was left with half a window. A frame
 * or a worker is refused a realm below this instead.
 */
#define REALM_MIN_FREE_KB (16 * 1024)

static bool realm_room(const char *what)
{
	unsigned int free_kb = vita_heap_free_kb();

	if (free_kb >= REALM_MIN_FREE_KB) {
		return true;
	}
	vita_log("qjs: %s gets no script: %u KB of the heap left, under %u",
		 what, free_kb, (unsigned int)REALM_MIN_FREE_KB);
	return false;
}

/*
 * Make a thread: a realm on the heap's runtime with the prelude run in it.
 * whole: refuse one whose prelude did not finish, which a frame's page or
 * a worker can do without (a top page keeps what it got, as before).
 */
static jsthread *thread_make(jsheap *heap, void *win_priv, void *doc_priv,
			     bool whole)
{
	jsthread *ret, *running;
	bool ok;

	if (heap_start(heap) != NSERROR_OK) {
		return NULL;
	}
	ret = calloc(1, sizeof(*ret));
	if (ret == NULL) {
		return NULL;
	}
	/*
	 * What closed pages left is collected after the next page has
	 * loaded (heap_collect_cb), but not when it would crowd the new
	 * page out (VitaSurf): past three quarters of the runtime's limit
	 * it goes now, and a context that cannot be made for want of
	 * memory is made again after it. A page left at the limit had
	 * left the next with no room for its context, and the context
	 * QuickJS gave up on stayed on its collector's list (patch 0490).
	 * Below that QuickJS collects by itself before 7/8 of the limit.
	 */
	if (heap->closed_uncollected > 0 &&
	    runtime_kb(heap->rt) > heap->limit_kb / 4 * 3) {
		heap_collect_now(heap, "before a new page, past three "
				 "quarters of the runtime's limit");
	}
	heap_retired_squeeze(heap);
	ret->ctx = JS_NewContext(heap->rt);
	if (ret->ctx == NULL && heap->closed_uncollected > 0) {
		heap_collect_now(heap, "a new page's context did not fit");
		ret->ctx = JS_NewContext(heap->rt);
	}
	JS_GetLazyCompileStats(heap->rt, &ret->lazy_count0, &ret->lazy_ms0);
	if (ret->ctx == NULL) {
		free(ret);
		return NULL;
	}
	ret->heap = heap;
	ret->win = win_priv;
	ret->htmlc = doc_priv;
	/* calloc leaves this as a zeroed JSValue, which is not the
	 * "not looked up yet" marker import_map_of tests for. */
	ret->import_map = JS_UNINITIALIZED;
	ret->natives = JS_UNDEFINED;
	ret->location_obj = JS_UNDEFINED;
	ret->doc_val = JS_UNDEFINED;
	ret->href_val = JS_UNDEFINED;
	ret->href_url = NULL;
	ret->href_frag = NULL;
	{
		int i;

		for (i = 0; i < NP_COUNT; i++) {
			ret->node_protos[i] = JS_UNDEFINED;
		}
	}
	JS_SetContextOpaque(ret->ctx, ret);
	/*
	 * A blank iframe's page, or a worker, is made the moment a script
	 * asks for it, so this can run inside that script. Its budget is
	 * still the one that counts: the handler goes back to it once the
	 * new realm's globals are set up (VitaSurf).
	 */
	running = heap->interrupt_thread;
	if (running != NULL && (running->closed || running->deadline_ms == 0)) {
		running = NULL;
	}
	JS_SetInterruptHandler(heap->rt, qjs_interrupt, ret);
	heap->interrupt_thread = ret;
	ok = setup_globals(ret);
	if (running != NULL) {
		JS_SetInterruptHandler(heap->rt, qjs_interrupt, running);
		heap->interrupt_thread = running;
	} else if (!ok && whole) {
		JS_SetInterruptHandler(heap->rt, NULL, NULL);
		heap->interrupt_thread = NULL;
	}
	if (!ok && whole) {
		vita_log("qjs: the prelude did not finish; the realm is "
			 "thrown away");
		JS_FreeValue(ret->ctx, ret->natives);
		JS_FreeValue(ret->ctx, ret->location_obj);
		JS_FreeValue(ret->ctx, ret->href_val);
		if (ret->href_url != NULL)
			nsurl_unref(ret->href_url);
		if (ret->href_frag != NULL)
			lwc_string_unref(ret->href_frag);
		node_protos_free(ret);
		JS_DropShapeCache(JS_GetRuntime(ret->ctx));
		JS_FreeContext(ret->ctx);
		free(ret);
		return NULL;
	}
	heap->live_threads++;
	ret->all_next = all_threads;
	all_threads = ret;
	return ret;
}

/* runtimes left for a later page's, waiting for their last thread */
static jsheap *retired_heaps;

static void heap_retired_free_cb(void *p);

/* the page an iframe's window is in (VitaSurf): which of its parent
   window's two pages holds the element, as frame_parent_lookup finds */
static html_content *frame_owner(struct browser_window *bw)
{
	struct dom_document *doc = NULL;
	struct hlcache_handle *a, *b;
	html_content *r = NULL;

	if (bw == NULL || bw->parent == NULL) {
		return NULL;
	}
	a = bw->parent->loading_content;
	b = bw->parent->current_content;
	if (bw->frame_node != NULL &&
	    dom_node_get_owner_document(bw->frame_node, &doc) == DOM_NO_ERR &&
	    doc != NULL) {
		if (content_has_document(a, doc)) {
			r = (html_content *)hlcache_handle_get_content(a);
		} else if (content_has_document(b, doc)) {
			r = (html_content *)hlcache_handle_get_content(b);
		}
		dom_node_unref(doc);
		return r;
	}
	if (a != NULL && content_get_type(a) == CONTENT_HTML) {
		return (html_content *)hlcache_handle_get_content(a);
	}
	if (b != NULL && content_get_type(b) == CONTENT_HTML) {
		return (html_content *)hlcache_handle_get_content(b);
	}
	return NULL;
}

/*
 * The runtime a page's realm, or a frame's in it, goes in (VitaSurf):
 * the one its top page was given. A top page the window's runtime has
 * not served, while that runtime still holds another page's threads or
 * what closed ones left, is given a new one, and the old is retired:
 * it holds only those pages, so its collection after they close walks
 * nothing of the new page's, and once its last thread goes it is freed
 * whole (heap_retired_free_cb). A frame finds its top page through the
 * pages its iframe elements are in, so a frame of the page being left
 * stays with that page's runtime and one of the new page with the new.
 */
static jsheap *heap_for_page(struct browser_window *top, html_content *doc)
{
	jsheap *heap, *r, *n = NULL;

	if (top == NULL || top->jsheap == NULL || doc == NULL) {
		return top != NULL ? top->jsheap : NULL;
	}
	heap = top->jsheap;
	if (heap->top_doc == doc) {
		return heap;
	}
	for (r = retired_heaps; r != NULL; r = r->retired_next) {
		if (r->top_doc == doc) {
			return r;
		}
	}
	if (heap->rt == NULL || heap->top_doc == NULL ||
	    (heap->live_threads == 0 && heap->closed_uncollected == 0)) {
		heap->top_doc = doc;
		return heap;
	}
	if (js_newheap(heap->timeout, &n) != NSERROR_OK || n == NULL) {
		heap->top_doc = doc;
		return heap;
	}
	n->top_doc = doc;
	heap->retired = true;
	heap->pending_destroy = true;
	heap->retired_next = retired_heaps;
	retired_heaps = heap;
	top->jsheap = n;
	vita_log("qjs: a new page gets a runtime of its own; the last "
		 "one's, %u KB with %d threads, is freed once they go",
		 runtime_kb(heap->rt), heap->live_threads);
	if (heap->live_threads == 0) {
		heap->free_from = now_ms();
		guit->misc->schedule(0, heap_retired_free_cb, heap);
	}
	return n;
}

/* the top page a window's page or frame belongs to */
static html_content *top_page_of(struct browser_window *bw, void *doc_priv)
{
	html_content *doc = doc_priv;

	while (bw != NULL && bw->parent != NULL) {
		doc = frame_owner(bw);
		bw = bw->parent;
	}
	return doc;
}

nserror js_newthread(jsheap *heap, void *win_priv, void *doc_priv,
		     jsthread **thread)
{
	jsthread *ret;
	struct browser_window *bw = win_priv;
	bool frame = bw != NULL && bw->parent != NULL;

	if (frame_sandbox_blocks_scripts(bw) ||
	    (frame && !realm_room("an iframe's page"))) {
		/* and no asking again for every element it parses */
		if (doc_priv != NULL) {
			((html_content *)doc_priv)->enable_scripting = false;
		}
		if (frame_sandbox_blocks_scripts(bw)) {
			vita_log("qjs: a sandboxed iframe's page runs no "
				 "script");
		}
		return NSERROR_PERMISSION;
	}

	/* an iframe's scripts run in its top page's runtime, and a top
	   page's in its own (heap_for_page) */
	if (bw != NULL) {
		html_content *top_doc = top_page_of(bw, doc_priv);

		while (bw->parent != NULL) {
			bw = bw->parent;
		}
		if (bw->jsheap != NULL) {
			heap = heap_for_page(bw, top_doc);
		}
	}
	ret = thread_make(heap, win_priv, doc_priv, frame);
	if (ret == NULL) {
		if (frame && doc_priv != NULL) {
			((html_content *)doc_priv)->enable_scripting = false;
		}
		return NSERROR_NOMEM;
	}
	/* a realm made once the page was under way starts where it is
	   (VitaSurf): see html_script_realm */
	if (doc_priv != NULL) {
		html_content *htmlc = doc_priv;

		if (htmlc->load_fired) {
			ret->ready_state = "complete";
		} else if (htmlc->dcl_fired) {
			ret->ready_state = "interactive";
		}
		/* the page holds it from here, as the window's answer
		   will have it, so that what the prelude's listeners do to
		   the document finds it */
		htmlc->jsthread = ret;
		if (htmlc->dcl_fired) {
			vita_log("qjs: a realm for a page already %s",
				 ret->ready_state);
			fire_event(ret, "DOMContentLoaded", htmlc->document,
				   NULL, true);
		}
		if (htmlc->load_fired) {
			fire_event(ret, "load", htmlc->document, NULL, true);
		}
	}
	activation_before(ret);
	*thread = ret;
	vita_log("qjs: new thread win=%p doc=%p", win_priv, doc_priv);
	return NSERROR_OK;
}

/*
 * Close a page's scripts. NetSurf keeps the html content (and this thread)
 * alive in its cache for a while after navigating away, so the JS context
 * and everything it owns are released here rather than in destroy: a
 * page's scripts can hold tens of MB and the runtime's memory limit is
 * shared by every page in the window.
 */
/* How long the collection of closed pages waits for the next page */
#define HEAP_COLLECT_WAIT_MS 20000u

/** Whether a page with script in this runtime is still loading. */
static bool heap_page_loading(jsheap *heap)
{
	jsthread *t;

	for (t = all_threads; t != NULL; t = t->all_next) {
		if (t->heap == heap && !t->closed && t->htmlc != NULL &&
		    t->htmlc->base.status != CONTENT_STATUS_DONE) {
			return true;
		}
	}
	return false;
}

/**
 * Collect what the pages closed since the last collection left.
 *
 * Not while the page that replaced them is loading (VitaSurf): the
 * collection is mostly freeing the closed page's objects, one at a
 * time, and it held the main loop just as the next page's fetches and
 * parse began, 54 s over build 765's 27 sites, Medium's 3.5 s for
 * 88 MB. It waits until that page is done or 20 s have passed, and is
 * not run at all if QuickJS has collected meanwhile, as it does by
 * itself when the heap grows (JS_SetGCGrowth), which frees the same.
 */
static void heap_collect_now(jsheap *heap, const char *why)
{
	uint64_t t0 = now_ms();
	unsigned int before = runtime_kb(heap->rt), ms;

	guit->misc->schedule(-1, heap_collect_cb, heap);
	/* what the scripts kept for later realms hold goes first */
	heap_drop_scripts(heap);
	JS_RunGC(heap->rt);
	ms = (unsigned int)(now_ms() - t0);
	vitasurf_ms_teardown += ms;
	vita_log("qjs: collected what %u closed pages left in %u ms, "
		 "runtime memory %u KB, was %u KB; %s",
		 heap->closed_uncollected, ms, runtime_kb(heap->rt), before,
		 why);
	heap->closed_uncollected = 0;
}

/** Whether any page with script, in any runtime, is still loading. */
static bool any_page_loading(void)
{
	jsthread *t;

	for (t = all_threads; t != NULL; t = t->all_next) {
		if (!t->closed && t->htmlc != NULL &&
		    t->htmlc->base.status != CONTENT_STATUS_DONE) {
			return true;
		}
	}
	return false;
}

/* below this much of the heap free, a retired runtime goes at once */
#define RETIRED_FREE_MIN_KB (48 * 1024)

/* retired runtimes being freed a slice at a time (VitaSurf) */
static jsheap *freeing_heaps;

/* objects freed between looks at the clock */
#define FREE_STEP_OBJECTS 256
/* a slice when the loop came round on time, when it was late, and when
   no page is loading; and how soon the next is asked for */
#define FREE_SLICE_IDLE_MS 12
#define FREE_SLICE_BUSY_MS 2
#define FREE_SLICE_QUIET_MS 30
#define FREE_SLICE_GAP_MS 20

static void heap_free_finish(jsheap *heap)
{
	jsheap **pp;
	uint64_t t0 = now_ms();
	unsigned int ms;

	for (pp = &freeing_heaps; *pp != NULL; pp = &(*pp)->retired_next) {
		if (*pp == heap) {
			*pp = heap->retired_next;
			break;
		}
	}
#ifdef __vita__
	(void)vita_heap_check("before a runtime's last free");
#endif
	JS_FreeRuntimeFinish(heap->rt);
	qjs_pool_destroy(heap->pool);
	heap->rt = NULL;
#ifdef __vita__
	(void)vita_heap_check("after a runtime was freed");
#endif
	ms = (unsigned int)(now_ms() - t0);
	heap->free_ms += ms;
	vitasurf_ms_teardown += ms;
	vita_log("qjs: freed the runtime the last pages had, %u KB, in %u ms "
		 "over %u slices from %u ms after its last thread went to "
		 "%u ms after", heap->free_kb, heap->free_ms,
		 heap->free_slices,
		 (unsigned int)(heap->free_began - heap->free_from),
		 (unsigned int)(now_ms() - heap->free_from));
	heap_forget(heap);
	free(heap);
}

/*
 * Free some of a retired runtime's objects (VitaSurf). Its free had been
 * one call of one to three seconds on the Vita, 22 s over build 912's
 * site test, landing on whatever page was loading. A slice is long when
 * the loop came round to it on time, as it does while a page waits on
 * the network, and short when it came late, the loop being busy.
 */
static void heap_free_slice_cb(void *p)
{
	jsheap *heap = p;
	uint64_t t0 = now_ms();
	unsigned int budget, ms;
	bool done;

	if (!any_page_loading())
		budget = FREE_SLICE_QUIET_MS;
	else if (t0 <= heap->free_due + 5)
		budget = FREE_SLICE_IDLE_MS;
	else
		budget = FREE_SLICE_BUSY_MS;
	do {
		done = JS_FreeRuntimeStep(heap->rt, FREE_STEP_OBJECTS);
	} while (!done && now_ms() - t0 < budget);
	ms = (unsigned int)(now_ms() - t0);
	heap->free_ms += ms;
	heap->free_slices++;
	vitasurf_ms_teardown += ms;
	if (done) {
		heap_free_finish(heap);
		return;
	}
	heap->free_due = now_ms() + FREE_SLICE_GAP_MS;
	guit->misc->schedule(FREE_SLICE_GAP_MS, heap_free_slice_cb, heap);
}

/* Free a runtime being freed by slices at once: the heap is short. */
static void heap_free_now(jsheap *heap)
{
	uint64_t t0 = now_ms();
	unsigned int ms;

	guit->misc->schedule(-1, heap_free_slice_cb, heap);
	while (!JS_FreeRuntimeStep(heap->rt, UINT32_MAX))
		continue;
	ms = (unsigned int)(now_ms() - t0);
	heap->free_ms += ms;
	heap->free_slices++;
	vitasurf_ms_teardown += ms;
	heap_free_finish(heap);
}

/*
 * Free a retired runtime whose last thread has gone (VitaSurf): every
 * object in it is garbage, so freeing it walks only what the pages it
 * held left. Not while the page that replaced them loads, as for the
 * collection after a close, unless the heap is short or 20 s have gone;
 * then a slice at a time (heap_free_slice_cb).
 */
static void heap_retired_free_cb(void *p)
{
	jsheap *heap = p, **pp;
	uint64_t t0 = now_ms();
	unsigned int ms;

	if (heap->live_threads > 0) {
		return;
	}
	if (t0 - heap->free_from < HEAP_COLLECT_WAIT_MS &&
	    any_page_loading() && vita_heap_free_kb() >= RETIRED_FREE_MIN_KB) {
		guit->misc->schedule(250, heap_retired_free_cb, heap);
		return;
	}
	guit->misc->schedule(-1, heap_collect_cb, heap);
	/* called at once when the heap is short, with a look 250 ms on
	   still asked for, which would find the heap freed */
	guit->misc->schedule(-1, heap_retired_free_cb, heap);
	for (pp = &retired_heaps; *pp != NULL; pp = &(*pp)->retired_next) {
		if (*pp == heap) {
			*pp = heap->retired_next;
			break;
		}
	}
	if (heap->rt == NULL) {
		heap_forget(heap);
		free(heap);
		return;
	}
	heap->free_kb = runtime_kb(heap->rt);
	heap->free_began = t0;
	if (qjs_memory_rt == heap->rt)
		qjs_memory_rt = NULL;
	qjs_miss_drop(heap->rt);
	heap_drop_functions(heap);
	JS_FreeRuntimeBegin(heap->rt);
	ms = (unsigned int)(now_ms() - t0);
	heap->free_ms = ms;
	heap->free_slices = 0;
	vitasurf_ms_teardown += ms;
	heap->retired_next = freeing_heaps;
	freeing_heaps = heap;
	heap->free_due = now_ms();
	heap_free_slice_cb(heap);
}

/*
 * A new runtime's context finds the heap short while retired ones still
 * hold closed pages (VitaSurf): collect them now, freeing any whose
 * threads have all gone.
 */
static void heap_retired_squeeze(jsheap *except)
{
	jsheap *r, *next;

	if (vita_heap_free_kb() >= RETIRED_FREE_MIN_KB) {
		return;
	}
	for (r = retired_heaps; r != NULL; r = next) {
		next = r->retired_next;
		if (r == except || r->rt == NULL) {
			continue;
		}
		if (r->live_threads == 0) {
			r->free_from = 0;
			heap_retired_free_cb(r);
		} else if (r->closed_uncollected > 0) {
			heap_collect_now(r, "the heap is short and a new page "
					 "wants room");
		}
	}
	/* those being freed a slice at a time, at once */
	while (freeing_heaps != NULL) {
		heap_free_now(freeing_heaps);
	}
}

/*
 * Whether a window whose pages have realms in this runtime is loading
 * (VitaSurf): a page being left has its frames closed at the next one's
 * commit, before the next has a realm to be counted as loading, and
 * their collection had then walked the page still on screen at once,
 * 400 to 640 ms each time in build 826's log.
 */
static bool heap_window_loading(jsheap *heap)
{
	jsthread *t;

	for (t = all_threads; t != NULL; t = t->all_next) {
		struct browser_window *bw = t->win;

		/* a closed thread's window may be gone */
		if (t->heap != heap || t->closed || bw == NULL)
			continue;
		while (bw->parent != NULL)
			bw = bw->parent;
		if (bw->loading_content != NULL)
			return true;
	}
	return false;
}

/* Whether a page, frame or worker still open has its realm in the
 * runtime (VitaSurf); a closed one counts in live_threads until NetSurf
 * lets its content go */
static bool heap_has_open_thread(const jsheap *heap)
{
	const jsthread *t;

	for (t = all_threads; t != NULL; t = t->all_next) {
		if (t->heap == heap && !t->closed)
			return true;
	}
	return false;
}

static void heap_collect_cb(void *p)
{
	jsheap *heap = p;
	uint64_t t0 = now_ms();
	unsigned int before = runtime_kb(heap->rt), ms;
	uint32_t runs = 0;
	uint64_t gc_ns = 0;

	/*
	 * A retired runtime is freed whole once its last thread goes,
	 * which walks what it holds once; collecting it first walked the
	 * same twice, 6.9 s of frees after 40 s of collections in build
	 * 826's log (VitaSurf). Only a heap short of room collects it.
	 */
	if (heap->retired && vita_heap_free_kb() >= RETIRED_FREE_MIN_KB) {
		return;
	}
	/*
	 * Nor a runtime no page is left in (VitaSurf): the next page
	 * given a realm retires it (heap_for_page), and it is freed a
	 * slice at a time from there. The collection had been only so
	 * that page could have it again, and the Guardian's runtime,
	 * stopped before it was shown in build 913's log, took 993 ms
	 * to collect 25 MB down to 2 MB, all at once, as the next site
	 * began; reading the prelude afresh for a new runtime is some
	 * 60 ms. A heap short of room still collects it.
	 */
	if (!heap_has_open_thread(heap) &&
	    vita_heap_free_kb() >= RETIRED_FREE_MIN_KB) {
		if (!heap->collect_left_said) {
			heap->collect_left_said = true;
			vita_log("qjs: what %u closed pages left is not "
				 "collected, as no page is left in their "
				 "runtime (%u KB); the next page's retires it",
				 heap->closed_uncollected,
				 runtime_kb(heap->rt));
		}
		/* looked at again, in case the heap runs short while
		 * pages without script are shown */
		guit->misc->schedule(5000, heap_collect_cb, heap);
		return;
	}

	JS_GetGCStats(heap->rt, &runs, &gc_ns);
	if (runs != heap->closed_gc_runs) {
		vita_log("qjs: what %u closed pages left was collected with "
			 "the runtime's own collection, %u ms after they "
			 "closed", heap->closed_uncollected,
			 (unsigned int)(t0 - heap->closed_at));
		heap->closed_uncollected = 0;
		return;
	}
	if (t0 - heap->closed_at < HEAP_COLLECT_WAIT_MS &&
	    (heap->retired ? any_page_loading() :
	     (heap_page_loading(heap) || heap_window_loading(heap)))) {
		guit->misc->schedule(250, heap_collect_cb, heap);
		return;
	}
	JS_RunGC(heap->rt);
	ms = (unsigned int)(now_ms() - t0);
	vitasurf_ms_teardown += ms;
	vita_log("qjs: collected what %u closed pages left in %u ms, "
		 "runtime memory %u KB, was %u KB; %u ms after they closed, "
		 "%s of its pages and frames still open",
		 heap->closed_uncollected, ms, runtime_kb(heap->rt), before,
		 (unsigned int)(t0 - heap->closed_at),
		 heap_has_open_thread(heap) ? "some" : "none");
	heap->closed_uncollected = 0;
}

nserror js_closethread(jsthread *thread)
{
	struct js_timer *t;
	struct js_listener *l;
	uint64_t t0 = 0, t1 = 0;
	uint32_t lazy_n, lazy_ms;
	/* where a slow close went (VitaSurf): build 911's log had one of
	 * 5522 ms between two lines, and nothing said which step it was */
	uint64_t ph[8];
	unsigned n_timers = 0, n_listeners = 0, n_workers = 0;

	if (thread == NULL || thread->closed) {
		return NSERROR_OK;
	}
	if (edit_thread == thread) {
		edit_thread = NULL;
	}
	fullscreen_forget(thread);
	/*
	 * Freeing the last page's context and collecting what it left
	 * behind happens while the next page is loading, so the wait lands
	 * on that page. Count it against that page: one whose own work
	 * came to a third of a second still took nearly three, and this is
	 * one of the places the rest could be.
	 */
	t0 = now_ms();
	/* what its storage has waiting is saved as it goes */
	store_flush_thread(thread);
	ph[0] = now_ms();
	thread->closed = true;
	slot_map_free(&thread->slots);
	vws_drop_owner(thread);
	ws_held_free(thread);
	media_drop_thread(thread);
	wa_drop_thread(thread);
	if (thread->frozen_ms != 0) {
		vita_log("qjs: %.80s closed after %u ms frozen; %u timer runs, "
			 "%u socket messages and %u answers waited and did not "
			 "run", thread_url(thread),
			 (unsigned int)(now_ms() - thread->frozen_ms),
			 thread->frozen_timers, thread->frozen_msgs,
			 thread->frozen_xhrs);
		thread->frozen_ms = 0;
	}
	/* a navigation the page asked for goes with the page */
	if (thread->nav_pending != NULL) {
		guit->misc->schedule(-1, nav_callback, thread);
		nsurl_unref(thread->nav_pending);
		thread->nav_pending = NULL;
	}
	nav_clear_body(thread);
	if (thread->relayout_pending) {
		guit->misc->schedule(-1, relayout_callback, thread);
		thread->relayout_pending = false;
	}
	attr_journal_clear(thread);
	free(thread->attr_changes);
	thread->attr_changes = NULL;
	thread->attr_alloc = 0;
	guit->misc->schedule(-1, close_removed_frames, thread);
	guit->misc->schedule(-1, deferred_load_check, thread);
	thread->load_deferred = false;
	guit->misc->schedule(-1, scroll_events_cb, thread);
	guit->misc->schedule(-1, atomics_poll_cb, thread);
	thread->atomics_poll = false;
	thread->scroll_scheduled = false;
	while (thread->n_scroll_pending > 0) {
		dom_node_unref(
			thread->scroll_pending[--thread->n_scroll_pending]);
	}
	guit->misc->schedule(-1, motion_events_cb, thread);
	guit->misc->schedule(-1, resize_event_cb, thread);
	thread->resize_scheduled = false;
	thread->motion_scheduled = false;
	while (thread->n_motion_pending > 0) {
		dom_node_unref(thread->motion_pending[
				--thread->n_motion_pending].node);
	}
	/* a page's workers stop with it */
	{
		jsthread *w;

		for (w = thread->workers; w != NULL; w = w->worker_next) {
			js_closethread(w);
			n_workers++;
		}
	}
	ph[1] = now_ms();
	/* drop module scripts still waiting on an import, and the
	 * scheduler entry that would have retried them */
	js_free_deferred(thread);
	/* cancel timers; the scheduler holds pointers to them */
	for (t = thread->timers; t != NULL; t = t->next) {
		if (!t->dead) {
			t->dead = true;
			guit->misc->schedule(-1, timer_callback, t);
		}
		JS_FreeValue(thread->ctx, t->func);
		t->func = JS_UNDEFINED;
		JS_FreeValue(thread->ctx, t->args);
		t->args = JS_UNDEFINED;
		n_timers++;
	}
	ph[2] = now_ms();
	/*
	 * Listener structs stay allocated: libdom still holds them as the
	 * private word of registered listeners. With thread cleared the
	 * trampoline ignores any late event.
	 */
	for (l = thread->listeners; l != NULL; l = l->next) {
		JS_FreeValue(thread->ctx, l->func);
		l->func = JS_UNDEFINED;
		l->thread = NULL;
		n_listeners++;
	}
	ph[3] = now_ms();
	xhr_close_all(thread);
	ph[4] = now_ms();
	free_wrappers(thread);
	native_events_free(thread);
	ph[5] = now_ms();
	if (!JS_IsUninitialized(thread->import_map)) {
		JS_FreeValue(thread->ctx, thread->import_map);
		thread->import_map = JS_UNINITIALIZED;
	}
	JS_FreeValue(thread->ctx, thread->natives);
	thread->natives = JS_UNDEFINED;
	named_free(thread);
	JS_FreeValue(thread->ctx, thread->location_obj);
	JS_FreeValue(thread->ctx, thread->href_val);
	thread->href_val = JS_UNDEFINED;
	if (thread->href_url != NULL) {
		nsurl_unref(thread->href_url);
		thread->href_url = NULL;
	}
	if (thread->href_frag != NULL) {
		lwc_string_unref(thread->href_frag);
		thread->href_frag = NULL;
	}
	thread->location_obj = JS_UNDEFINED;
	node_protos_free(thread);
	/*
	 * Not this thread any more: a function made here can outlive the
	 * context, held by another page's listener or timer, and the
	 * natives it calls find their thread through the context. Every
	 * one of them takes NULL as "no page".
	 */
	JS_SetContextOpaque(thread->ctx, NULL);
	/* its scripts' cache entries, with what it compiled */
	bc_serialise_context(thread->ctx);
	ph[6] = now_ms();
	/* the shapes QuickJS holds for the next objects hold prototypes,
	   which may be this realm's */
	JS_DropShapeCache(JS_GetRuntime(thread->ctx));
	JS_FreeContext(thread->ctx);
	thread->ctx = NULL;
	ph[7] = now_ms();
	/*
	 * What it left is collected once every page closing with it has
	 * closed (VitaSurf). A page and its frames share the top window's
	 * runtime and close one after another when the next page is shown,
	 * and each close collected the whole runtime while the others still
	 * held what it left: BBC and its three frames were four
	 * collections, 2761 ms, the first three freeing almost nothing.
	 */
	if (thread->heap->closed_uncollected++ == 0) {
		uint64_t gc_ns = 0;

		thread->heap->collect_left_said = false;
		thread->heap->closed_at = now_ms();
		JS_GetGCStats(thread->heap->rt, &thread->heap->closed_gc_runs,
			      &gc_ns);
		guit->misc->schedule(0, heap_collect_cb, thread->heap);
	}
	t1 = now_ms();
	vitasurf_ms_teardown += (unsigned)(t1 - t0);
	gap_report();
	gap_reset();
	JS_GetLazyCompileStats(thread->heap->rt, &lazy_n, &lazy_ms);
	miss_ring_report();
	if (thread->flushes > 0 || thread->flush_refused > 0 ||
	    thread->flush_waited > 0) {
		vita_log("qjs: %u geometry reads laid the page out first "
			 "and %u found a rebuild waiting for the page to "
			 "load, %u ms in all; %u answered from the last "
			 "layout (from an input event, past the budget, or "
			 "on a page whose rebuild costs too much)",
			 thread->flushes, thread->flush_waited,
			 thread->flush_total_ms, thread->flush_refused);
	}
	if (thread->parse_layouts > 0 || thread->parse_layout_refused > 0) {
		vita_log("qjs: geometry reads during the parse laid out what "
			 "was parsed so far %u times, %u ms in all; %u found "
			 "the limits spent", thread->parse_layouts,
			 thread->parse_layout_ms,
			 thread->parse_layout_refused);
	}
	vita_log("qjs: page closed in %u ms, runtime memory %u KB before "
		 "it is collected; "
		 "%u functions compiled when first called while it was "
		 "open, in %u ms",
		 (unsigned)(t1 - t0), runtime_kb(thread->heap->rt),
		 (unsigned)(lazy_n - thread->lazy_count0),
		 (unsigned)(lazy_ms - thread->lazy_ms0));
	if (t1 - t0 >= 250) {
		vita_log("qjs: that close's %u ms went to saving its storage "
			 "%u, its %u workers %u, its %u timers %u, its %u "
			 "listeners %u, its requests %u, its node wrappers %u, "
			 "its cache entries %u, freeing its realm %u and the "
			 "rest %u", (unsigned)(t1 - t0),
			 (unsigned)(ph[0] - t0), n_workers,
			 (unsigned)(ph[1] - ph[0]), n_timers,
			 (unsigned)(ph[2] - ph[1]), n_listeners,
			 (unsigned)(ph[3] - ph[2]), (unsigned)(ph[4] - ph[3]),
			 (unsigned)(ph[5] - ph[4]), (unsigned)(ph[6] - ph[5]),
			 (unsigned)(ph[7] - ph[6]), (unsigned)(t1 - ph[7]));
	}
	return NSERROR_OK;
}

void js_destroythread(jsthread *thread)
{
	struct js_listener *l;
	struct js_timer *t;
	uint64_t t0 = 0, t1 = 0;

	if (thread == NULL) {
		return;
	}
	t0 = now_ms();		/* the rest of the teardown; see above */
	/* a page's workers go with it; a worker leaves its page's list */
	while (thread->workers != NULL) {
		jsthread *w = thread->workers;

		guit->misc->schedule(-1, worker_close_cb, w);
		worker_unlink(w);
		js_destroythread(w);
	}
	if (thread->is_worker) {
		guit->misc->schedule(-1, worker_close_cb, thread);
		worker_unlink(thread);
	}
	js_free_deferred(thread);
	js_closethread(thread); /* releases the context if still open */
	l = thread->listeners;
	thread->listeners = NULL;
	thread->win_listeners = NULL;
	thread->win_mutation = 0;
	while (l != NULL) {
		struct js_listener *next = l->next;

		/* off its node too: the node may outlive this thread */
		orphan_listener(l);
		l = next;
	}
	free(thread->node_hash);
	thread->node_hash = NULL;
	thread->node_hash_size = 0;
	/* the MutationObserver watch list (VitaSurf) */
	{
		unsigned i;

		for (i = 0; i < thread->mo_n; i++) {
			mo_watch_free(&thread->mo[i]);
		}
		free(thread->mo);
		thread->mo = NULL;
		thread->mo_n = thread->mo_alloc = 0;
		free(thread->mo_slots);
		thread->mo_slots = NULL;
		thread->mo_slot_n = thread->mo_slot_used = 0;
	}
	t = thread->timers;
	while (t != NULL) {
		struct js_timer *next = t->next;
		free(t);
		t = next;
	}
	if (thread->heap->interrupt_thread == thread) {
		JS_SetInterruptHandler(thread->heap->rt, NULL, NULL);
		thread->heap->interrupt_thread = NULL;
	}
	{
		/* a realm this one's script entered must not hand the
		   handler back to it */
		jsthread *t;

		for (t = all_threads; t != NULL; t = t->all_next) {
			if (t->entered_over == thread) {
				t->entered_over = NULL;
			}
		}
	}
	thread->heap->live_threads--;
	{
		jsthread **pp = &all_threads;

		while (*pp != NULL && *pp != thread) pp = &(*pp)->all_next;
		if (*pp != NULL) *pp = thread->all_next;
	}
	if (thread->heap->retired && thread->heap->live_threads == 0) {
		/* freed once the page loading now has loaded */
		thread->heap->free_from = now_ms();
		guit->misc->schedule(0, heap_retired_free_cb, thread->heap);
	} else if (thread->heap->pending_destroy &&
		   thread->heap->live_threads == 0) {
		jsheap *heap = thread->heap;
		if (qjs_memory_rt == heap->rt)
			qjs_memory_rt = NULL;
		qjs_miss_drop(heap->rt);
		heap_drop_functions(heap);
		JS_FreeRuntime(heap->rt);
		qjs_pool_destroy(heap->pool);
		heap_forget(heap);
		free(heap);
	}
	free(thread);
	t1 = now_ms();
	vitasurf_ms_teardown += (unsigned)(t1 - t0);
}

/*
 * Scripts above this size are skipped. Compiling costs roughly 2 ms per KB
 * on hardware, so the limit is what a page is allowed to spend before the
 * script is judged not worth waiting for. It is deliberately high enough
 * for the application bundles large sites ship: skipping one of those
 * leaves a blank page, which is worse than a slow one.
 *
 * Scripts at the top of this range take tens of seconds. SCRIPT_LOG_BYTES
 * is the size above which a script is logged whether or not verbose
 * logging is on, so a slow load says which script it waited for, and
 * above which the heap is logged either side of it, because a bundle
 * this size is the largest single allocation a page makes.
 *
 * YouTube's desktop application bundle measured 10509 KB, which is what
 * put the ceiling where it is.
 */
#define SCRIPT_MAX_BYTES (16 * 1024 * 1024)
#define SCRIPT_LOG_BYTES (256 * 1024)

/* ------------------------------------------------------------------------ */
/* Compiled script cache                                                    */

/*
 * Compiling is the single most expensive thing a page makes us do.
 * YouTube's bundle is 10.5 MB of JavaScript and took 17.6 seconds to
 * compile on the device, against 9.3 to run: most of a minute and a half
 * of page load, repeated in full every single visit.
 *
 * QuickJS can serialise a compiled function and read it back, which is
 * how qjsc precompiles a script and how the prelude avoids being parsed
 * once per page. The same thing works across runs if the bytecode is
 * kept on the memory card. Measured on a 2.5 MB bundle, reading it back
 * took 22 ms against 244 ms to compile, and evaluating the result
 * behaved identically -- same values, same errors, same peak memory.
 *
 * Only classic scripts are cached. A module's imports are resolved while
 * it is compiled, and a miss there sends the script down the deferred
 * retry path; keeping that behaviour identical matters more than the
 * saving, so modules are left alone.
 */

/*
 * How much of an entry to move at a time (VitaSurf).
 *
 * newlib's fread refills through the FILE's own buffer and never asks
 * the system for more than that buffer holds, and a stream nobody has
 * given a buffer to gets BUFSIZ, which is a kilobyte. Reading a 6063 KB
 * entry that way is six thousand reads, and a build 368 log puts 1601
 * ms of a 1991 ms read on the card at 3878 KB/s while JS_ReadObject
 * needs only 288 ms of it. glibc would have bypassed the buffer for a
 * request this size; newlib does not.
 */
#define BC_IO_BUF     (256 * 1024)

#define BC_MAGIC      0x43425356u        /* 'VSBC' */
#define BC_FORMAT     1u
/*
 * An ES module's entry (VitaSurf). Its bytecode names the modules it
 * imports rather than holding them, so it can only be used once those
 * are loaded; see bc_module_deps_ready.
 */
#define BC_FORMAT_MODULE 2u
/* Below this, compiling is quicker than finding the file on the card. */
#define BC_MIN_SRC    (128 * 1024)
/*
 * The same for a module. A build 416 log compiles GitHub's 35 imports,
 * 1077 KB of source, at about 250 KB a second, so a 16 KB module costs
 * some 60 ms to compile against a few to open a file.
 */
#define BC_MIN_MODULE_SRC (16 * 1024)
/* One entry. Bytecode runs three to five times the size of its source. */
#define BC_MAX_ENTRY  (48u * 1024 * 1024)
/* The whole directory. An unbounded cache is a bug (see CLAUDE.md). */
#define BC_BUDGET     (96u * 1024 * 1024)
/* GitHub alone is some forty modules. */
#define BC_MAX_ENTRIES 256

struct bc_header {
	uint32_t magic;
	uint32_t format;
	uint32_t src_len;
	uint32_t src_hash_lo;
	uint32_t src_hash_hi;
	uint32_t bc_len;
};

/* the browser's own code, which no page can name: no fetcher has this
 * scheme (see PRELUDE_URL) */
static bool bc_own_url(const char *url)
{
	return strncmp(url, BC_OWN_PREFIX, sizeof(BC_OWN_PREFIX) - 1) == 0;
}

/** FNV-1a over a buffer. Used to name an entry and to check its source. */
static uint64_t bc_hash(const void *p, size_t len)
{
	/* FNV-1a, as the compile thread knows a script by */
	return precompile_hash(p, len);
}

/** Path of the entry for a URL, into buf. */
static void bc_path(char *buf, size_t n, const char *url)
{
	uint64_t h = bc_hash(url, strlen(url));

	snprintf(buf, n, "%s/%08x%08x.bc", VITASURF_JSCACHE_DIR,
		 (unsigned)(h >> 32), (unsigned)(h & 0xffffffffu));
}

/*
 * The index. Eviction needs to know what is in the directory and how big
 * each entry is, and reading a directory is the one file operation whose
 * behaviour on the device I have not verified. A list the cache writes
 * itself needs nothing but fopen, and doubles as the use order.
 *
 * Losing it costs the cache, not correctness: a stale name is a file that
 * gets overwritten, and a missing one is a miss.
 */
struct bc_entry {
	char name[24];
	uint32_t bytes;
	uint32_t stamp;		/* use order; a counter, not a clock */
};

static struct bc_entry bc_index[BC_MAX_ENTRIES];
static unsigned bc_index_n;
static uint32_t bc_stamp;
static bool bc_index_read;
static bool bc_index_dirty;

static void bc_index_load(void)
{
	char path[256];
	FILE *f;

	if (bc_index_read) {
		return;
	}
	bc_index_read = true;
	snprintf(path, sizeof(path), "%s/index", VITASURF_JSCACHE_DIR);
	f = fopen(path, "rb");
	if (f == NULL) {
		return;
	}
	while (bc_index_n < BC_MAX_ENTRIES) {
		struct bc_entry *e = &bc_index[bc_index_n];
		unsigned bytes = 0, stamp = 0;

		if (fscanf(f, "%23s %u %u", e->name, &bytes, &stamp) != 3) {
			break;
		}
		e->bytes = bytes;
		e->stamp = stamp;
		if (stamp > bc_stamp) {
			bc_stamp = stamp;
		}
		bc_index_n++;
	}
	fclose(f);
}

static void bc_index_save(void)
{
	char path[256];
	FILE *f;
	unsigned i;

	snprintf(path, sizeof(path), "%s/index", VITASURF_JSCACHE_DIR);
	f = fopen(path, "wb");
	if (f == NULL) {
		return;
	}
	for (i = 0; i < bc_index_n; i++) {
		fprintf(f, "%s %u %u\n", bc_index[i].name,
			(unsigned)bc_index[i].bytes,
			(unsigned)bc_index[i].stamp);
	}
	fclose(f);
}

/** Write the index if a hit has changed its use order (VitaSurf). */
static void bc_index_flush(void)
{
	if (bc_index_dirty) {
		bc_index_dirty = false;
		bc_index_save();
	}
}

static struct bc_entry *bc_index_find(const char *name)
{
	unsigned i;

	for (i = 0; i < bc_index_n; i++) {
		if (strcmp(bc_index[i].name, name) == 0) {
			return &bc_index[i];
		}
	}
	return NULL;
}

static void bc_index_drop(unsigned i)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/%s", VITASURF_JSCACHE_DIR,
		 bc_index[i].name);
	remove(path);
	memmove(&bc_index[i], &bc_index[i + 1],
		(bc_index_n - i - 1) * sizeof(bc_index[0]));
	bc_index_n--;
}

/** Make room for one more entry of this size, oldest use first. */
static void bc_index_make_room(uint32_t bytes)
{
	for (;;) {
		uint64_t total = bytes;
		unsigned i, oldest = 0;

		for (i = 0; i < bc_index_n; i++) {
			total += bc_index[i].bytes;
			if (bc_index[i].stamp < bc_index[oldest].stamp) {
				oldest = i;
			}
		}
		if (bc_index_n == 0) {
			return;
		}
		if (total <= BC_BUDGET && bc_index_n < BC_MAX_ENTRIES) {
			return;
		}
		vita_log("qjs: cache full, dropping %s (%u KB)",
			 bc_index[oldest].name,
			 (unsigned)(bc_index[oldest].bytes / 1024));
		bc_index_drop(oldest);
	}
}

/**
 * The compiled form of this source, or JS_UNDEFINED if it is not cached.
 *
 * The file is named after the URL and carries the length and hash of the
 * source it was built from, so a bundle that changed behind the same URL
 * is a miss rather than the wrong code.
 */
static bool bc_module_deps_ready(JSContext *ctx, const char *url,
				 const char *src, size_t srclen);
static int module_graph_check(jsthread *thread, const char *root,
			      const char *src, size_t len, char *waiting,
			      size_t waiting_len);
/** Set while a graph walk resolves specifiers, to keep the log quiet. */
static bool normalize_quiet;

static JSValue bc_load_kind(JSContext *ctx, const char *url,
			    const char *src, size_t srclen, bool module)
{
	char path[256];
	struct bc_header h;
	FILE *f;
	uint8_t *buf;
	JSValue fn;
	uint64_t hash;
	uint64_t t_read0 = 0, t_read1 = 0, t_decode = 0;

	if (srclen < (module ? BC_MIN_MODULE_SRC : BC_MIN_SRC) ||
	    url == NULL || url[0] == '<' ||
	    (vitasurf_cache_disabled() && !bc_own_url(url))) {
		return JS_UNDEFINED;
	}
	bc_path(path, sizeof(path), url);
	f = fopen(path, "rb");
	if (f == NULL) {
		return JS_UNDEFINED;
	}
	/* before the first read, or it has no effect */
	setvbuf(f, NULL, _IOFBF, BC_IO_BUF);
	if (fread(&h, 1, sizeof(h), f) != sizeof(h) ||
	    h.magic != BC_MAGIC ||
	    h.format != (module ? BC_FORMAT_MODULE : BC_FORMAT) ||
	    h.src_len != (uint32_t)srclen ||
	    h.bc_len == 0 || h.bc_len > BC_MAX_ENTRY) {
		fclose(f);
		return JS_UNDEFINED;
	}
	hash = bc_hash(src, srclen);
	if (h.src_hash_lo != (uint32_t)(hash & 0xffffffffu) ||
	    h.src_hash_hi != (uint32_t)(hash >> 32)) {
		fclose(f);		/* same URL, different bundle */
		return JS_UNDEFINED;
	}
	/*
	 * A module's bytecode can only be used once everything it imports
	 * is loaded (VitaSurf). Checked before the entry is read, so a
	 * page whose chunks are still arriving pays only for the check.
	 */
	if (module && !bc_module_deps_ready(ctx, url, src, srclen)) {
		fclose(f);
		return JS_UNDEFINED;
	}
	buf = malloc(h.bc_len);
	if (buf == NULL) {
		fclose(f);
		return JS_UNDEFINED;
	}
	/*
	 * Where reading an entry back actually goes (VitaSurf). A build
	 * 362 log reads 1822 KB of script back in 1984 ms against 3947
	 * ms to compile it, barely twice as quick; the same pair of
	 * operations on a host is fifteen to eighteen times apart,
	 * measured over three real bundles. One of these two halves is
	 * out of proportion and the totals cannot say which.
	 */
	nsu_getmonotonic_ms(&t_read0);
	if (fread(buf, 1, h.bc_len, f) != h.bc_len) {
		free(buf);
		fclose(f);
		return JS_UNDEFINED;
	}
	fclose(f);
	nsu_getmonotonic_ms(&t_read1);
	/*
	 * QuickJS stamps its own bytecode version into the stream and
	 * refuses a stream it did not write, so an entry left behind by an
	 * older engine comes back as an exception here rather than as
	 * something that runs. Treat it as a miss and compile.
	 */
#ifdef QJS_VITASURF_SHARED_SOURCE
	/*
	 * Our build still reads a stock stream (version 25, without the
	 * high bit), because quickjs-ng's own built-ins are compiled in
	 * as one. An entry a stock build wrote holds every function's
	 * text over again, though, which is what the shared source build
	 * is for: compile it again and write it the new way.
	 */
	if ((buf[0] & 0x80) == 0) {
		free(buf);
		remove(path);
		vita_log("qjs: cache entry from the stock engine, compiling "
			 "it again");
		return JS_UNDEFINED;
	}
#endif
	fn = JS_ReadObject(ctx, buf, h.bc_len, JS_READ_OBJ_BYTECODE);
	nsu_getmonotonic_ms(&t_decode);
	vita_log("qjs: cache entry %u KB: %u ms off the card at %u KB/s, "
		 "%u ms decoding it",
		 (unsigned)(h.bc_len / 1024),
		 (unsigned)(t_read1 - t_read0),
		 t_read1 > t_read0 ?
			(unsigned)(h.bc_len / (t_read1 - t_read0)) : 0u,
		 (unsigned)(t_decode - t_read1));
	free(buf);
	if (JS_IsException(fn)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		remove(path);
		return JS_UNDEFINED;
	}
	/*
	 * The kind it was stored as is in the header, but what the
	 * bytes turned into is what counts (VitaSurf). A module value is
	 * never freed through JS_FreeValue, so a wrong one is left alone
	 * and compiled over: a cached module whose stream decoded as
	 * something else is only possible from a corrupt entry, and a
	 * stray function is garbage the next collection takes.
	 */
	if ((JS_VALUE_GET_TAG(fn) == JS_TAG_MODULE) != module) {
		if (JS_VALUE_GET_TAG(fn) != JS_TAG_MODULE) {
			JS_FreeValue(ctx, fn);
		}
		remove(path);
		return JS_UNDEFINED;
	}
	{
		char nm[24];
		struct bc_entry *e;

		snprintf(nm, sizeof(nm), "%s", strrchr(path, '/') + 1);
		bc_index_load();
		e = bc_index_find(nm);
		if (e != NULL) {
			/*
			 * Written out later, once: forty module hits a
			 * page each rewriting the index on the card cost
			 * more than the hits save (VitaSurf).
			 */
			e->stamp = ++bc_stamp;
			bc_index_dirty = true;
		}
	}
	return fn;
}

/** Keep the compiled form of this source for the next visit. */
/*
 * Entries waiting to be written to the card (VitaSurf).
 *
 * Writing an entry as soon as its script compiled put the card in the
 * middle of the page load: a build 418 log wrote 4730 KB of bytecode
 * for GitHub's modules and the compile figure went from 2768 ms to
 * 4626. Serialising has to happen then -- once a module has run,
 * QuickJS has swapped its bytecode for a live function that cannot be
 * written out -- but the bytes stand alone, so they wait here and go
 * to the card one entry at a time once script has been quiet for a
 * while. They outlive the page that made them. Held to a total so a
 * page of large bundles cannot eat the heap; past it an entry is
 * simply not kept, and compiles again next time.
 */
#define BC_QUEUE_BUDGET   (24u * 1024 * 1024)
#define BC_QUIET_MS       1000
#define BC_FIRST_WAIT_MS  2000

struct bc_pending {
	struct bc_pending *next;
	char path[256];
	struct bc_header h;
	uint8_t *out;		/* a plain malloc: the runtime that
				 * serialised it goes with its page */
	size_t out_len;
	/* not serialised yet (QJS_LAZY): the compiled script or module,
	 * in its page's context */
	JSContext *ctx;
	JSValue val;
};

static struct bc_pending *bc_queue, **bc_queue_tail = &bc_queue;
static size_t bc_queue_bytes;
static bool bc_flush_scheduled;

static void bc_flush_callback(void *p);
static bool bc_pending_serialise(struct bc_pending *q);

/** Write one serialised entry to the card, beside the index. */
static void bc_write_entry(const char *path, const struct bc_header *h,
			   const uint8_t *out, size_t out_len, bool module)
{
	char tmp[264], nm[24];
	FILE *f;
	struct bc_entry *e;
	uint64_t t0 = now_ms();

	snprintf(nm, sizeof(nm), "%s", strrchr(path, '/') + 1);
	bc_index_load();
	e = bc_index_find(nm);
	if (e != NULL) {			/* replacing our own entry */
		unsigned i = (unsigned)(e - bc_index);
		bc_index_drop(i);
	}
	bc_index_make_room((uint32_t)out_len);
	if (bc_index_n >= BC_MAX_ENTRIES) {
		return;
	}
	/*
	 * Written beside the entry and renamed over it, so a battery that
	 * runs out mid-write leaves the old entry or no entry, never half
	 * of one under a name that claims to be whole.
	 */
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	f = fopen(tmp, "wb");
	if (f == NULL) {
		return;
	}
	setvbuf(f, NULL, _IOFBF, BC_IO_BUF);
	if (fwrite(h, 1, sizeof(*h), f) != sizeof(*h) ||
	    fwrite(out, 1, out_len, f) != out_len) {
		fclose(f);
		remove(tmp);
		return;
	}
	fclose(f);
	remove(path);
	if (rename(tmp, path) != 0) {
		remove(tmp);
		return;
	}
	snprintf(bc_index[bc_index_n].name, sizeof(bc_index[0].name), "%s", nm);
	bc_index[bc_index_n].bytes = (uint32_t)out_len;
	bc_index[bc_index_n].stamp = ++bc_stamp;
	bc_index_n++;
	bc_index_save();
	vita_log("qjs: wrote %u KB of %s bytecode to the card in %u ms",
		 (unsigned)(out_len / 1024), module ? "module" : "script",
		 (unsigned)(now_ms() - t0));
}

/**
 * Write the next waiting entry, once script has been quiet a while.
 */
static void bc_flush_callback(void *p)
{
	struct bc_pending *q;
	uint64_t now = now_ms();

	(void)p;
	bc_flush_scheduled = false;
	if (bc_queue == NULL) {
		return;
	}
	if (now - bc_last_activity_ms < BC_QUIET_MS) {
		bc_flush_scheduled = true;
		guit->misc->schedule(BC_QUIET_MS / 2, bc_flush_callback, NULL);
		return;
	}
	q = bc_queue;
	bc_queue = q->next;
	if (bc_queue == NULL) {
		bc_queue_tail = &bc_queue;
	}
	if (q->ctx != NULL && !bc_pending_serialise(q)) {
		free(q);
		goto next;
	}
	bc_queue_bytes -= q->out_len;
	bc_write_entry(q->path, &q->h, q->out, q->out_len,
		       q->h.format == BC_FORMAT_MODULE);
	free(q->out);
	free(q);
next:
	if (bc_queue != NULL) {
		bc_flush_scheduled = true;
		guit->misc->schedule(20, bc_flush_callback, NULL);
	}
}

/**
 * Serialise an entry kept as a value (QJS_LAZY): what the page has
 * compiled by now. False if it is not to be kept after all.
 */
static bool bc_pending_serialise(struct bc_pending *q)
{
	JSContext *ctx = q->ctx;
	uint8_t *out;
	size_t out_len = 0;
	uint64_t t0 = now_ms();

	q->ctx = NULL;
	out = JS_WriteObject(ctx, &out_len, q->val, JS_WRITE_OBJ_BYTECODE);
	JS_FreeValue(ctx, q->val);
	q->val = JS_UNDEFINED;
	if (out == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return false;
	}
	if (out_len == 0 || out_len > BC_MAX_ENTRY ||
	    bc_queue_bytes + out_len > BC_QUEUE_BUDGET) {
		if (out_len != 0 && out_len <= BC_MAX_ENTRY) {
			vita_log("qjs: not keeping %u KB of bytecode: %u KB "
				 "already wait to be written",
				 (unsigned)(out_len / 1024),
				 (unsigned)(bc_queue_bytes / 1024));
		}
		js_free(ctx, out);
		return false;
	}
	q->out = malloc(out_len);
	if (q->out == NULL) {
		js_free(ctx, out);
		return false;
	}
	memcpy(q->out, out, out_len);
	js_free(ctx, out);
	q->h.bc_len = (uint32_t)out_len;
	q->out_len = out_len;
	bc_queue_bytes += out_len;
	vitasurf_js_bc_queued_kb += (unsigned)(out_len / 1024);
	vitasurf_ms_js_bc_serialise += (unsigned)(now_ms() - t0);
	return true;
}

/**
 * Serialise every entry still kept as a value in ctx, which is about
 * to go (QJS_LAZY), dropping those that are not to be kept.
 */
static void bc_serialise_context(JSContext *ctx)
{
	struct bc_pending **pq = &bc_queue, *q;

	while ((q = *pq) != NULL) {
		if (q->ctx == ctx && !bc_pending_serialise(q)) {
			*pq = q->next;
			free(q);
			continue;
		}
		pq = &q->next;
	}
	bc_queue_tail = pq;
}

/** Keep the compiled form of this source for the next visit. */
static void bc_store_kind(JSContext *ctx, const char *url,
			  const char *src, size_t srclen, JSValueConst fn,
			  bool module, bool later)
{
	struct bc_pending *q;
	uint64_t hash;

	if (srclen < (module ? BC_MIN_MODULE_SRC : BC_MIN_SRC) ||
	    url == NULL || url[0] == '<' ||
	    (vitasurf_cache_disabled() && !bc_own_url(url))) {
		return;
	}
	q = calloc(1, sizeof(*q));
	if (q == NULL) {
		return;
	}
	bc_path(q->path, sizeof(q->path), url);
	hash = bc_hash(src, srclen);
	q->h.magic = BC_MAGIC;
	q->h.format = module ? BC_FORMAT_MODULE : BC_FORMAT;
	q->h.src_len = (uint32_t)srclen;
	q->h.src_hash_lo = (uint32_t)(hash & 0xffffffffu);
	q->h.src_hash_hi = (uint32_t)(hash >> 32);
	q->val = JS_UNDEFINED;
	/*
	 * A page's script, its functions compiled when they are first
	 * called: serialised when it goes to the card, once the page has
	 * been quiet a while, or when the page closes, so the functions it
	 * called by then are kept compiled and the next visit does not
	 * compile them again.
	 */
	q->ctx = ctx;
	q->val = JS_DupValue(ctx, fn);
	if (!later && !bc_pending_serialise(q)) {
		free(q);
		return;
	}
	*bc_queue_tail = q;
	bc_queue_tail = &q->next;
	if (!bc_flush_scheduled) {
		bc_flush_scheduled = true;
		guit->misc->schedule(BC_FIRST_WAIT_MS, bc_flush_callback, NULL);
	}
}

static JSValue bc_load(JSContext *ctx, const char *url,
		       const char *src, size_t srclen)
{
	return bc_load_kind(ctx, url, src, srclen, false);
}

static void bc_store(JSContext *ctx, const char *url,
		     const char *src, size_t srclen, JSValueConst fn)
{
	bc_store_kind(ctx, url, src, srclen, fn, false, QJS_LAZY != 0);
}

/* the prelude's: it has no functions left for later */
static void bc_store_now(JSContext *ctx, const char *url,
			 const char *src, size_t srclen, JSValueConst fn)
{
	bc_store_kind(ctx, url, src, srclen, fn, false, false);
}

static JSValue bc_load_module(JSContext *ctx, const char *url,
			      const char *src, size_t srclen)
{
	return bc_load_kind(ctx, url, src, srclen, true);
}

static void bc_store_module(JSContext *ctx, const char *url,
			    const char *src, size_t srclen, JSValueConst fn)
{
	bc_store_kind(ctx, url, src, srclen, fn, true, QJS_LAZY != 0);
}

/*
 * The static imports of a module's source (VitaSurf).
 *
 * Every static form names its module in a string that directly follows
 * the keyword "from" or "import": import x from "a", import {x} from
 * "a", import * as x from "a", import "a", export {x} from "a", export
 * * from "a". Dynamic import() is followed by a parenthesis and is not
 * resolved until it runs, so it is not one.
 *
 * What matters is never missing one: a missed import is a module the
 * cached bytecode needs that was not checked for. So anything this
 * cannot read with certainty -- a comment between the keyword and the
 * string, an escape inside the string, a specifier with a space in it,
 * more of them than fit -- gives up, and the caller compiles from source
 * as it always did. A string that only looks like an import, inside a
 * comment or another string, is harmless the other way: it is one more
 * module asked for, and if nothing has it the cache is not used.
 *
 * Writes each specifier as its own import statement into out, and
 * returns how many, or -1 to give up.
 */
#define BC_DEPS_MAX 256

static bool bc_ident_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	       (c >= '0' && c <= '9') || c == '_' || c == '$' ||
	       (unsigned char)c >= 0x80;
}

static int bc_scan_imports(const char *src, size_t len, char *out,
			   size_t outsz)
{
	size_t i, used = 0;
	int n = 0;

	for (i = 0; i + 4 <= len; i++) {
		size_t kw, j, k;
		char q;

		if (src[i] == 'f' && i + 4 <= len &&
		    memcmp(src + i, "from", 4) == 0) {
			kw = 4;
		} else if (src[i] == 'i' && i + 6 <= len &&
			   memcmp(src + i, "import", 6) == 0) {
			kw = 6;
		} else {
			continue;
		}
		/* the whole word, and not a property: x.from, a.import */
		if (i > 0 && (bc_ident_char(src[i - 1]) || src[i - 1] == '.')) {
			continue;
		}
		j = i + kw;
		if (j < len && bc_ident_char(src[j])) {
			continue;
		}
		while (j < len && (src[j] == ' ' || src[j] == '\t' ||
				   src[j] == '\n' || src[j] == '\r')) {
			j++;
		}
		if (j >= len) {
			break;
		}
		if (src[j] == '/') {
			return -1;	/* a comment, or worse: cannot tell */
		}
		if (src[j] != '"' && src[j] != '\'') {
			continue;	/* import( , import{ , from= ... */
		}
		q = src[j];
		for (k = j + 1; k < len && src[k] != q; k++) {
			if (src[k] == '\\' || src[k] == '\n' ||
			    src[k] == ' ') {
				return -1;
			}
		}
		if (k >= len || k == j + 1) {
			return -1;
		}
		/*
		 * What follows the string decides whether it was an import.
		 * A static import or export-from statement ends there, so
		 * the next thing is a semicolon, a line break, the end, or
		 * an import attribute clause; anything else on the same
		 * line would be a syntax error. Prose in a string -- "moved
		 * from 'fixed' to 'sticky'", which GitHub's React bundle
		 * carries -- goes on with more words, and is not one.
		 */
		{
			size_t t = k + 1;

			while (t < len && (src[t] == ' ' || src[t] == '\t')) {
				t++;
			}
			if (t < len && src[t] == '/') {
				return -1;	/* a comment: cannot tell */
			}
			if (!(t >= len || src[t] == ';' || src[t] == '\n' ||
			      src[t] == '\r' ||
			      (t + 4 <= len && memcmp(src + t, "with", 4) == 0 &&
			       (t + 4 == len || !bc_ident_char(src[t + 4]))) ||
			      (t + 6 <= len &&
			       memcmp(src + t, "assert", 6) == 0 &&
			       (t + 6 == len || !bc_ident_char(src[t + 6]))))) {
				i = k;
				continue;
			}
		}
		/* import "<spec>";\n */
		if (n >= BC_DEPS_MAX || used + (k - j + 1) + 10 >= outsz) {
			return -1;
		}
		memcpy(out + used, "import ", 7);
		used += 7;
		memcpy(out + used, src + j, k - j + 1);
		used += k - j + 1;
		out[used++] = ';';
		out[used++] = '\n';
		out[used] = '\0';
		n++;
		i = k;
	}
	return n;
}

/*
 * Whether a cached module can be used now (VitaSurf).
 *
 * Bytecode read back from the card is a module that has not resolved its
 * imports yet; QuickJS resolves them after the loader hands it over. If
 * one of them cannot be found then, the module is left in the engine's
 * list marked resolved with an empty slot where the import should be,
 * and the next module that imports it links against the empty slot.
 * Compiling from source never gets that far: a failed compile takes its
 * module out of the list again.
 *
 * So the imports are resolved first, by compiling a module of nothing
 * but those import statements, from source, under a name beside the
 * real one so relative specifiers resolve the same. If that compiles,
 * everything the cached bytecode names is loaded and resolved, and
 * resolving the bytecode cannot fail. If it does not, the engine has
 * cleaned up after it, and the caller compiles the real module from
 * source, which fails or waits exactly as it did before there was a
 * cache. The empty module stays loaded and is never run.
 */
static bool bc_module_deps_ready(JSContext *ctx, const char *url,
				 const char *src, size_t srclen)
{
	jsthread *thread = JS_GetContextOpaque(ctx);

	/*
	 * This compiled a module of nothing but the imports, from source,
	 * which asked the loader for each of them -- and the loader read
	 * each from the cache and checked its imports the same way. Two
	 * modules that import each other went round that loop, reading
	 * both from the card at every turn, until the stack ran out: on
	 * build 422 GitHub's element registry was read 122 times in 3 s,
	 * and every turn left a copy of it in the engine's module list.
	 * The walk below reads the imports as text instead, and a module
	 * already on the walk is not visited again. Only a graph whose
	 * every module is here and readable counts (VitaSurf).
	 */
	if (thread == NULL) {
		return false;
	}
	return module_graph_check(thread, url, src, srclen, NULL, 0) == 1;
}

/* ------------------------------------------------------------------------ */
/* Persistent storage                                                       */

/*
 * One file per origin under ux0:data/VitaSurf/storage, holding everything
 * that origin has stored: localStorage and IndexedDB both sit on this.
 *
 * Neither had anywhere to go before. localStorage was a plain object that
 * went with the page, shared by every site, and IndexedDB was missing, so
 * claude.ai reported no storage for its session and read its persisted
 * state back as a rejection on every load.
 *
 * The origin is worked out here from the document's own URL, not passed
 * in from script: these functions sit on the global object where a page
 * can reach them, and a page that could name its own origin could read
 * another site's storage.
 *
 * The whole origin is read and written at once. That is the wrong shape
 * for a database and the right one for a memory card, where the cost is
 * per file rather than per byte, and the writing is deferred so a burst
 * of puts is one write.
 */

#define STORE_MAX_ORIGIN (4u * 1024 * 1024)	/* one site */
#define STORE_BUDGET     (32u * 1024 * 1024)	/* all of them */
#define STORE_MAX_FILES  64

/** scheme://host:port for a URL, or NULL for one with no host. */
static char *origin_of(nsurl *url)
{
	lwc_string *scheme = NULL, *host = NULL;
	char *out = NULL;

	if (url == NULL) {
		return NULL;
	}
	scheme = nsurl_get_component(url, NSURL_SCHEME);
	host = nsurl_get_component(url, NSURL_HOST);
	if (scheme != NULL && host != NULL) {
		lwc_string *port = nsurl_get_component(url, NSURL_PORT);
		size_t n = lwc_string_length(scheme) + lwc_string_length(host) +
			(port != NULL ? lwc_string_length(port) : 0) + 8;

		out = malloc(n);
		if (out != NULL) {
			snprintf(out, n, "%.*s://%.*s%s%.*s",
				 (int)lwc_string_length(scheme),
				 lwc_string_data(scheme),
				 (int)lwc_string_length(host),
				 lwc_string_data(host),
				 port != NULL ? ":" : "",
				 port != NULL ? (int)lwc_string_length(port) : 0,
				 port != NULL ? lwc_string_data(port) : "");
		}
		if (port != NULL) lwc_string_unref(port);
	} else if (scheme != NULL) {
		/*
		 * file: has no host. Every local page shares one store,
		 * which is what a browser does with file: URLs too.
		 */
		out = strdup("file://");
	}
	if (scheme != NULL) lwc_string_unref(scheme);
	if (host != NULL) lwc_string_unref(host);
	return out;
}

static void store_path(char *buf, size_t n, const char *origin)
{
	uint64_t h = bc_hash(origin, strlen(origin));

	snprintf(buf, n, "%s/%08x%08x.kv", VITASURF_STORAGE_DIR,
		 (unsigned)(h >> 32), (unsigned)(h & 0xffffffffu));
}

/*
 * The index, as for compiled scripts: the names and sizes of the files
 * written, so the oldest can go when the budget is reached without
 * reading the directory.
 */
static struct bc_entry store_index[STORE_MAX_FILES];
static unsigned store_index_n;
static uint32_t store_stamp;
static bool store_index_read;

static void store_index_load(void)
{
	char path[256];
	FILE *f;

	if (store_index_read) {
		return;
	}
	store_index_read = true;
	snprintf(path, sizeof(path), "%s/index", VITASURF_STORAGE_DIR);
	f = fopen(path, "rb");
	if (f == NULL) {
		return;
	}
	while (store_index_n < STORE_MAX_FILES) {
		struct bc_entry *e = &store_index[store_index_n];
		unsigned bytes = 0, stamp = 0;

		if (fscanf(f, "%23s %u %u", e->name, &bytes, &stamp) != 3) {
			break;
		}
		e->bytes = bytes;
		e->stamp = stamp;
		if (stamp > store_stamp) {
			store_stamp = stamp;
		}
		store_index_n++;
	}
	fclose(f);
}

/* what was last written for each origin, see win_vita_store_save */
#define STORE_LAST_SLOTS 8
static struct store_last {
	char origin[128];
	uint32_t len, h_lo, h_hi;
} store_last[STORE_LAST_SLOTS];
static unsigned store_last_next;

static void store_index_save(void)
{
	char path[256];
	FILE *f;
	unsigned i;

	snprintf(path, sizeof(path), "%s/index", VITASURF_STORAGE_DIR);
	f = fopen(path, "wb");
	if (f == NULL) {
		return;
	}
	for (i = 0; i < store_index_n; i++) {
		fprintf(f, "%s %u %u\n", store_index[i].name,
			(unsigned)store_index[i].bytes,
			(unsigned)store_index[i].stamp);
	}
	fclose(f);
}

/** Note this file at this size, dropping the least recently used first. */
static void store_index_note(const char *name, uint32_t bytes)
{
	unsigned i;

	store_index_load();
	for (i = 0; i < store_index_n; i++) {
		if (strcmp(store_index[i].name, name) == 0) {
			store_index[i].bytes = bytes;
			store_index[i].stamp = ++store_stamp;
			store_index_save();
			return;
		}
	}
	for (;;) {
		uint64_t total = bytes;
		unsigned oldest = 0;

		for (i = 0; i < store_index_n; i++) {
			total += store_index[i].bytes;
			if (store_index[i].stamp < store_index[oldest].stamp) {
				oldest = i;
			}
		}
		if (store_index_n == 0 ||
		    (total <= STORE_BUDGET && store_index_n < STORE_MAX_FILES)) {
			break;
		}
		{
			char path[256];

			snprintf(path, sizeof(path), "%s/%s",
				 VITASURF_STORAGE_DIR, store_index[oldest].name);
			remove(path);
			/* a file dropped is no longer what was written */
			memset(store_last, 0, sizeof(store_last));
			vita_log("storage: full, dropping %s (%u KB)",
				 store_index[oldest].name,
				 (unsigned)(store_index[oldest].bytes / 1024));
			memmove(&store_index[oldest], &store_index[oldest + 1],
				(store_index_n - oldest - 1) *
				sizeof(store_index[0]));
			store_index_n--;
		}
	}
	if (store_index_n < STORE_MAX_FILES) {
		snprintf(store_index[store_index_n].name,
			 sizeof(store_index[0].name), "%s", name);
		store_index[store_index_n].bytes = bytes;
		store_index[store_index_n].stamp = ++store_stamp;
		store_index_n++;
	}
	store_index_save();
}

/** __vitaStoreLoad(): everything this origin has stored, or null. */
/*
 * Save what a realm's storage has waiting (VitaSurf): storage.js holds a
 * document's writes while it loads, so a realm of the same origin that
 * reads the store first has each other's saved here, and a realm that
 * closes saves its own, as nothing fires its pagehide or unload.
 */
static void store_flush_thread(jsthread *t)
{
	JSValue fn, r;

	if (t == NULL || t->closed || t->ctx == NULL) {
		return;
	}
	fn = natives_get(t->ctx, "__vitaStoreFlush");
	if (JS_IsFunction(t->ctx, fn)) {
		r = JS_Call(t->ctx, fn, JS_UNDEFINED, 0, NULL);
		if (JS_IsException(r)) {
			JS_FreeValue(t->ctx, JS_GetException(t->ctx));
		}
		JS_FreeValue(t->ctx, r);
	}
	JS_FreeValue(t->ctx, fn);
}

/* every other open realm of this one's origin saves what it has waiting */
static void store_flush_origin(jsthread *thread, const char *origin)
{
	jsthread *t;

	for (t = all_threads; t != NULL; t = t->all_next) {
		char *o;

		if (t == thread || t->closed || t->ctx == NULL ||
		    t->htmlc == NULL) {
			continue;
		}
		o = origin_of(t->htmlc->base_url);
		if (o != NULL && strcmp(o, origin) == 0) {
			store_flush_thread(t);
		}
		free(o);
	}
}

static JSValue win_vita_store_load(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	char path[256], *origin, *buf;
	long len;
	FILE *f;
	JSValue out;
	uint64_t t0, t1, t2;

	(void)this_val; (void)argc; (void)argv;
	if (thread == NULL || thread->htmlc == NULL) {
		return JS_NULL;
	}
	t0 = now_ms();
	origin = origin_of(thread->htmlc->base_url);
	if (origin == NULL) {
		return JS_NULL;
	}
	store_flush_origin(thread, origin);
	store_path(path, sizeof(path), origin);
	free(origin);
	f = vita_fopen_buffered(path, "rb");
	if (f == NULL) {
		return JS_NULL;
	}
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (len <= 0 || (unsigned long)len > STORE_MAX_ORIGIN) {
		fclose(f);
		return JS_NULL;
	}
	buf = malloc((size_t)len + 1);
	if (buf == NULL) {
		fclose(f);
		return JS_NULL;
	}
	if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
		free(buf);
		fclose(f);
		return JS_NULL;
	}
	fclose(f);
	buf[len] = 0;
	/*
	 * Parsed here rather than handed over as text, so the log can say
	 * what a site's storage costs (VitaSurf): a dashboard's first
	 * promise job spent half a second inside this call and nothing
	 * said whether the card or the parse was the slow part. The file
	 * is the whole origin, localStorage and IndexedDB together.
	 */
	t1 = now_ms();
	out = JS_ParseJSON(ctx, buf, (size_t)len, "<storage>");
	free(buf);
	if (JS_IsException(out)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		out = JS_NULL;
	}
	t2 = now_ms();
	vita_log("storage: %u KB read in %u ms, parsed in %u ms",
		 (unsigned)(len / 1024), (unsigned)(t1 - t0),
		 (unsigned)(t2 - t1));
	return out;
}

/*
 * What was last written for an origin, by length and a 64-bit hash of the
 * text in two halves (VitaSurf). A save writes a new file, renames it over
 * the old and writes the index again, some 60 ms on a memory card, and a
 * page saves its whole store a few hundred milliseconds after each change
 * however little changed: Stack Overflow's nine saves came to 536 ms. One
 * that would write what is there already is skipped.
 */

static void store_text_hash(const char *text, size_t len, uint32_t *lo,
			    uint32_t *hi)
{
	uint32_t a = 2166136261u, b = 0x9747b28cu;
	size_t i;

	for (i = 0; i < len; i++) {
		a = (a ^ (unsigned char)text[i]) * 16777619u;
		b = (b ^ (unsigned char)text[i]) * 0x5bd1e995u;
		b ^= b >> 15;
	}
	*lo = a;
	*hi = b;
}

static struct store_last *store_last_find(const char *origin)
{
	unsigned i;

	for (i = 0; i < STORE_LAST_SLOTS; i++) {
		if (strcmp(store_last[i].origin, origin) == 0)
			return &store_last[i];
	}
	return NULL;
}

/** __vitaStoreSave(text): replace everything this origin has stored. */
static JSValue win_vita_store_save(JSContext *ctx, JSValueConst this_val,
				   int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	char path[256], tmp[264], *origin;
	const char *text;
	size_t len = 0;
	FILE *f;
	bool ok = false;
	uint32_t h_lo = 0, h_hi = 0;
	struct store_last *last;
	uint64_t t0;

	(void)this_val;
	if (thread == NULL || thread->htmlc == NULL || argc < 1) {
		return JS_FALSE;
	}
	origin = origin_of(thread->htmlc->base_url);
	if (origin == NULL) {
		return JS_FALSE;
	}
	text = JS_ToCStringLen(ctx, &len, argv[0]);
	if (text == NULL) {
		free(origin);
		return JS_FALSE;
	}
	if (len > STORE_MAX_ORIGIN) {
		vita_log("storage: %s wanted %u KB, over the %u KB a site gets",
			 origin, (unsigned)(len / 1024),
			 (unsigned)(STORE_MAX_ORIGIN / 1024));
		JS_FreeCString(ctx, text);
		free(origin);
		return JS_FALSE;
	}
	store_text_hash(text, len, &h_lo, &h_hi);
	last = strlen(origin) < sizeof(store_last[0].origin) ?
			store_last_find(origin) : NULL;
	if (last != NULL && last->len == (uint32_t)len &&
	    last->h_lo == h_lo && last->h_hi == h_hi) {
		/* the file holds this already */
		JS_FreeCString(ctx, text);
		free(origin);
		return JS_TRUE;
	}
	store_path(path, sizeof(path), origin);
	t0 = now_ms();
	/* beside its own name and renamed over it, as for the script cache */
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	f = vita_fopen_buffered(tmp, "wb");
	if (f != NULL) {
		ok = fwrite(text, 1, len, f) == len;
		fclose(f);
		if (ok) {
			remove(path);
			ok = rename(tmp, path) == 0;
		}
		if (!ok) {
			remove(tmp);
		}
	}
	/* how often a page saves, and what each costs (VitaSurf) */
	vita_log("storage: %u KB written in %u ms%s", (unsigned)(len / 1024),
		 (unsigned)(now_ms() - t0), ok ? "" : ", and failed");
	if (ok) {
		store_index_note(strrchr(path, '/') + 1, (uint32_t)len);
		if (strlen(origin) < sizeof(store_last[0].origin)) {
			if (last == NULL) {
				last = &store_last[store_last_next];
				store_last_next = (store_last_next + 1) %
						STORE_LAST_SLOTS;
				snprintf(last->origin, sizeof(last->origin),
					 "%s", origin);
			}
			last->len = (uint32_t)len;
			last->h_lo = h_lo;
			last->h_hi = h_hi;
		}
	} else if (last != NULL) {
		/* what is there now is not known */
		last->origin[0] = '\0';
	}
	free(origin);
	JS_FreeCString(ctx, text);
	return ok ? JS_TRUE : JS_FALSE;
}

/*
 * An import map: <script type="importmap">, whose JSON says what a bare
 * specifier such as "react" stands for. NetSurf never runs the element,
 * because importmap is not a script type it executes, so the text is
 * read from the DOM here and parsed once per page.
 */
static JSValue import_map_of(jsthread *thread)
{
	JSContext *ctx = thread->ctx;
	struct dom_document *doc = thread_document(thread);
	struct dom_nodelist *list = NULL;
	uint32_t len = 0, i;

	if (!JS_IsUninitialized(thread->import_map)) {
		return thread->import_map;
	}
	thread->import_map = JS_UNDEFINED;
	if (doc == NULL) {
		return thread->import_map;
	}
	dom_document_get_elements_by_tag_name(doc, corestring_dom_SCRIPT, &list);
	if (list == NULL) {
		return thread->import_map;
	}
	dom_nodelist_get_length(list, &len);
	for (i = 0; i < len; i++) {
		struct dom_node *n = NULL;
		dom_string *type = NULL, *text = NULL;

		dom_nodelist_item(list, i, &n);
		if (n == NULL) continue;
		dom_element_get_attribute(n, corestring_dom_type, &type);
		if (type != NULL &&
		    strcasecmp(dom_string_data(type), "importmap") == 0 &&
		    dom_node_get_text_content(n, &text) == DOM_NO_ERR &&
		    text != NULL) {
			JSValue v = JS_ParseJSON(ctx, dom_string_data(text),
						 dom_string_byte_length(text),
						 "<importmap>");
			if (JS_IsException(v)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
				vita_log("qjs: import map did not parse");
			} else {
				thread->import_map = v;
				vita_log("qjs: import map loaded (%u bytes)",
					 (unsigned)dom_string_byte_length(text));
			}
		}
		if (text != NULL) dom_string_unref(text);
		if (type != NULL) dom_string_unref(type);
		dom_node_unref(n);
		if (!JS_IsUndefined(thread->import_map)) break;
	}
	dom_nodelist_unref(list);
	return thread->import_map;
}

/** A js_malloc'd copy of s, for returning from the normalizer. */
static char *js_dup_cstr(JSContext *ctx, const char *s)
{
	size_t n = strlen(s) + 1;
	char *out = js_malloc(ctx, n);

	if (out != NULL) memcpy(out, s, n);
	return out;
}

/** Resolve rel against base, or against the document if base is not a URL. */
static char *resolve_against(JSContext *ctx, jsthread *thread,
			     const char *base, const char *rel)
{
	nsurl *nsbase = NULL, *joined = NULL;
	char *out = NULL;

	if (base != NULL && strchr(base, ':') != NULL) {
		nsurl_create(base, &nsbase);
	}
	if (nsbase == NULL && thread->htmlc != NULL &&
	    thread->htmlc->base_url != NULL) {
		nsbase = nsurl_ref(thread->htmlc->base_url);
	}
	if (nsbase == NULL) {
		return js_dup_cstr(ctx, rel);
	}
	if (nsurl_join(nsbase, rel, &joined) == NSERROR_OK && joined != NULL) {
		out = js_dup_cstr(ctx, nsurl_access(joined));
		nsurl_unref(joined);
	} else {
		out = js_dup_cstr(ctx, rel);
	}
	nsurl_unref(nsbase);
	return out;
}

/**
 * Look name up in one "imports" object: an exact key first, then the
 * longest key ending in "/" that starts it, whose remainder is appended.
 */
static char *map_lookup(JSContext *ctx, jsthread *thread, JSValueConst imports,
			const char *name, const char *doc_base)
{
	JSPropertyEnum *props = NULL;
	uint32_t count = 0, i;
	size_t namelen = strlen(name), bestlen = 0;
	char *out = NULL;
	JSValue v;

	if (!JS_IsObject(imports)) {
		return NULL;
	}
	v = JS_GetPropertyStr(ctx, imports, name);
	if (JS_IsString(v)) {
		const char *target = JS_ToCString(ctx, v);
		if (target != NULL) {
			out = resolve_against(ctx, thread, doc_base, target);
			JS_FreeCString(ctx, target);
		}
		JS_FreeValue(ctx, v);
		return out;
	}
	JS_FreeValue(ctx, v);

	if (JS_GetOwnPropertyNames(ctx, &props, &count, imports,
				   JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) != 0) {
		return NULL;
	}
	for (i = 0; i < count; i++) {
		const char *key = JS_AtomToCString(ctx, props[i].atom);
		size_t klen;

		if (key == NULL) continue;
		klen = strlen(key);
		if (klen > bestlen && klen <= namelen && klen > 0 &&
		    key[klen - 1] == '/' && strncmp(key, name, klen) == 0) {
			JSValue tv = JS_GetPropertyStr(ctx, imports, key);
			const char *target = JS_ToCString(ctx, tv);

			if (target != NULL) {
				char *joined = malloc(strlen(target) +
						      (namelen - klen) + 1);
				if (joined != NULL) {
					strcpy(joined, target);
					strcat(joined, name + klen);
					if (out != NULL) js_free(ctx, out);
					out = resolve_against(ctx, thread,
							      doc_base, joined);
					free(joined);
					bestlen = klen;
				}
				JS_FreeCString(ctx, target);
			}
			JS_FreeValue(ctx, tv);
		}
		JS_FreeCString(ctx, key);
	}
	for (i = 0; i < count; i++) {
		JS_FreeAtom(ctx, props[i].atom);
	}
	js_free(ctx, props);
	return out;
}

/*
 * Resolve an import specifier. A relative or absolute URL joins onto the
 * importing module, which is what the default normalizer would do but
 * done with nsurl so that "..", queries and fragments come out right. A
 * bare specifier goes through the import map: the scopes whose prefix
 * matches the importer first, longest first, then the top level imports.
 * Anything still unmatched is passed through for the loader to report.
 */
/**
 * A blob: or data: URL: the module is in the page already, and nothing
 * fetches it. NetSurf has no fetcher for blob:, and a modulepreload of
 * one used to leave a script entry with no handle behind (build 475).
 */
static bool url_is_local(const char *url)
{
	return url != NULL && (strncmp(url, "blob:", 5) == 0 ||
			       strncmp(url, "data:", 5) == 0);
}

static char *module_normalize_url(JSContext *ctx, const char *base,
				  const char *name, void *opaque)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue map, imports, scopes;
	const char *doc_base = NULL;
	char *out = NULL;

	(void)opaque;
	if (thread == NULL || name == NULL) {
		return js_dup_cstr(ctx, name != NULL ? name : "");
	}
	if (url_is_local(name)) {
		return js_dup_cstr(ctx, name);
	}
	if (name[0] == '.' || name[0] == '/' || strstr(name, "://") != NULL) {
		return resolve_against(ctx, thread, base, name);
	}

	map = import_map_of(thread);
	if (!JS_IsObject(map)) {
		return js_dup_cstr(ctx, name);
	}
	if (thread->htmlc != NULL && thread->htmlc->base_url != NULL) {
		doc_base = nsurl_access(thread->htmlc->base_url);
	}

	scopes = JS_GetPropertyStr(ctx, map, "scopes");
	if (JS_IsObject(scopes) && base != NULL) {
		JSPropertyEnum *props = NULL;
		uint32_t count = 0, i;
		size_t bestlen = 0;

		if (JS_GetOwnPropertyNames(ctx, &props, &count, scopes,
					   JS_GPN_STRING_MASK |
					   JS_GPN_ENUM_ONLY) == 0) {
			for (i = 0; i < count; i++) {
				const char *key = JS_AtomToCString(ctx,
								props[i].atom);
				char *scoped;
				size_t klen;
				JSValue sv;

				char *abs;

				if (key == NULL) continue;
				/*
				 * A scope key is a URL written relative to
				 * the document, so it has to be resolved
				 * before it can be compared with the URL of
				 * the module doing the importing.
				 */
				abs = resolve_against(ctx, thread, doc_base,
						      key);
				if (abs == NULL) {
					JS_FreeCString(ctx, key);
					continue;
				}
				klen = strlen(abs);
				if (klen <= bestlen ||
				    strncmp(abs, base, klen) != 0) {
					js_free(ctx, abs);
					JS_FreeCString(ctx, key);
					continue;
				}
				js_free(ctx, abs);
				sv = JS_GetPropertyStr(ctx, scopes, key);
				scoped = map_lookup(ctx, thread, sv, name,
						    doc_base);
				JS_FreeValue(ctx, sv);
				if (scoped != NULL) {
					if (out != NULL) js_free(ctx, out);
					out = scoped;
					bestlen = klen;
				}
				JS_FreeCString(ctx, key);
			}
			for (i = 0; i < count; i++) {
				JS_FreeAtom(ctx, props[i].atom);
			}
			js_free(ctx, props);
		}
	}
	JS_FreeValue(ctx, scopes);

	if (out == NULL) {
		imports = JS_GetPropertyStr(ctx, map, "imports");
		out = map_lookup(ctx, thread, imports, name, doc_base);
		JS_FreeValue(ctx, imports);
	}
	if (out == NULL) {
		return js_dup_cstr(ctx, name);
	}
	if (!normalize_quiet) {
		vita_log("qjs: import map resolved '%s' to '%s'", name, out);
	}
	return out;
}

/*
 * A module that answered with a redirect is known by where it ended up,
 * as a browser's module map knows it: its own relative imports resolve
 * against that, rather than each going through the redirect again, and
 * whichever of the two URLs a module imports it by, it is the same
 * module (VitaSurf).
 */
/* where a module fetched from url ended up, when a redirect took it
   somewhere else and it has arrived; NULL otherwise */
static const char *module_redirect_target(jsthread *thread, const char *url)
{
	unsigned int i;

	if (url == NULL || thread == NULL || thread->htmlc == NULL) {
		return NULL;
	}
	for (i = 0; i < thread->htmlc->scripts_count; i++) {
		struct html_script *sc = &thread->htmlc->scripts[i];
		const char *final;

		if (sc->type == HTML_SCRIPT_INLINE || sc->data.handle == NULL ||
		    sc->asked == NULL ||
		    strcmp(nsurl_access(sc->asked), url) != 0 ||
		    content_get_status(sc->data.handle) !=
				CONTENT_STATUS_DONE) {
			continue;
		}
		final = nsurl_access(hlcache_handle_get_url(sc->data.handle));
		return strcmp(final, url) != 0 ? final : NULL;
	}
	return NULL;
}

static char *qjs_module_normalize(JSContext *ctx, const char *base,
				  const char *name, void *opaque)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *moved = module_redirect_target(thread, base);
	char *url = module_normalize_url(ctx, moved != NULL ? moved : base,
					 name, opaque);

	moved = module_redirect_target(thread, url);
	if (moved != NULL) {
		char *out = js_dup_cstr(ctx, moved);

		if (out != NULL) {
			js_free(ctx, url);
			url = out;
		}
	}
	return url;
}

/*
 * A module's import.meta, which QuickJS creates empty and leaves to the
 * host to fill. Code reads import.meta.url to work out where it was
 * loaded from: webpack's ES module output decides its public path that
 * way and throws "Automatic publicPath is not supported in this browser"
 * when it comes back undefined.
 */
static void set_import_meta(JSContext *ctx, JSValueConst func_val,
			    const char *url)
{
	JSModuleDef *m = JS_VALUE_GET_PTR(func_val);
	JSValue meta;

	if (m == NULL || url == NULL) {
		return;
	}
	meta = JS_GetImportMeta(ctx, m);
	if (JS_IsException(meta)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return;
	}
	JS_DefinePropertyValueStr(ctx, meta, "url",
				  JS_NewString(ctx, url), JS_PROP_C_W_E);
	JS_DefinePropertyValueStr(ctx, meta, "main", JS_FALSE, JS_PROP_C_W_E);
	JS_FreeValue(ctx, meta);
}

/*
 * Import resolution. A script compiled as a module is registered under its
 * own URL, and QuickJS satisfies an import of a URL it has already
 * compiled from its own module list without asking us, so a page whose
 * modules import each other by path links without any fetching here.
 *
 * Anything else -- a bare specifier resolved through an import map, or a
 * module the page never loaded through a script element -- would need a
 * fetch, and the fetcher is asynchronous while import resolution is not.
 * Those are named in the log and the import fails, which leaves the
 * importing module unevaluated rather than the whole page dead.
 */
/*
 * The same module, without the cache-busting parameter a bundler adds
 * when it retries a chunk that failed to load. webpack appends "?&r=1",
 * then "?&r=2", to the same file, and matching those literally against
 * what the page fetched would miss every time.
 */
static const char *without_retry_suffix(const char *url, char *buf, size_t len)
{
	const char *q = strstr(url, "?&r=");
	size_t n;

	if (q == NULL) {
		return url;
	}
	n = (size_t)(q - url);
	if (n >= len) {
		return url;
	}
	memcpy(buf, url, n);
	buf[n] = 0;
	return buf;
}

/* ------------------------------------------------------------------------ */
/* Whether a module's import graph is all here (VitaSurf)                    */

/*
 * QuickJS cannot take back a module compile that fails half way. It
 * marks each module resolved as it starts on it, before its imports are
 * found, and when one import cannot be had it frees only the module it
 * was compiling. Anything else loaded on the way stays in the engine's
 * list, marked resolved. When two modules import each other, the one
 * that stays holds a pointer to the one that was freed, and the next
 * attempt runs through it: a page whose chunks import each other and
 * arrive out of order crashed when it finally had them all.
 *
 * So a module is not compiled until everything it imports, all the way
 * down, has arrived. That is worked out from the text: each module's
 * import statements are read once and kept, a walk visits every module
 * once however they cycle, and a graph found whole is remembered as
 * whole. The text is read with a heuristic (bc_scan_imports), so only
 * a module that is actually on its way holds a compile back; one that
 * cannot be found or read is left to the compile to judge, as before.
 */

struct mod_deps {
	struct mod_deps *next;
	char *url;
	char **deps;	/**< its imports, resolved to URLs */
	int n;		/**< how many, or -1 when they could not be read */
	bool scanned;	/**< its source has been read; else only asked for */
	bool asked;	/**< a fetch was started for it from here */
	bool complete;	/**< everything under it was here */
};

enum mod_src { MOD_SRC_HERE, MOD_SRC_ARRIVING, MOD_SRC_NONE, MOD_SRC_FAILED };

#define GRAPH_MAX_NODES 1024

static unsigned mod_deps_bucket(const char *url)
{
	unsigned h = 5381;

	while (*url != '\0') {
		h = h * 33u + (unsigned char)*url++;
	}
	return h % 64u;
}

static struct mod_deps *mod_deps_find(jsthread *thread, const char *url)
{
	struct mod_deps *e = thread->mod_deps[mod_deps_bucket(url)];

	while (e != NULL && strcmp(e->url, url) != 0) {
		e = e->next;
	}
	return e;
}

static void mod_deps_free(jsthread *thread)
{
	unsigned b;

	for (b = 0; b < 64; b++) {
		struct mod_deps *e = thread->mod_deps[b];

		while (e != NULL) {
			struct mod_deps *next = e->next;
			int i;

			for (i = 0; i < e->n; i++) {
				free(e->deps[i]);
			}
			free(e->deps);
			free(e->url);
			free(e);
			e = next;
		}
		thread->mod_deps[b] = NULL;
	}
}

/** Where the page stands with a module's source. */
/*
 * Whether a fetched script is the one at url: where it ended up, or where
 * it was asked for. unpkg answers lit-html@^1.1.1 with a redirect to
 * lit-html@1.4.1, and an import that only matched the second waited for
 * a module it already had, fetching it again on every retry: 640 times
 * on a Home Assistant dashboard (VitaSurf).
 */
static bool script_is(const struct html_script *sc, const char *url)
{
	if (sc->type == HTML_SCRIPT_INLINE || sc->data.handle == NULL) {
		return false;
	}
	if (strcmp(nsurl_access(hlcache_handle_get_url(sc->data.handle)),
		   url) == 0) {
		return true;
	}
	return sc->asked != NULL && strcmp(nsurl_access(sc->asked), url) == 0;
}

/*
 * The source around a position in one of the page's scripts, for the log
 * (VitaSurf): __vitaSourceExcerpt(url, line, column). An error thrown in
 * a timer or an event handler is reported with its stack alone, and the
 * frame names in a minified script say nothing; the code around the
 * column says what the failing line was doing. "" when the script is not
 * the page's or the position is not in it.
 */
static JSValue win_vita_source_excerpt(JSContext *ctx, JSValueConst this_val,
				       int argc, JSValueConst *argv)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *url;
	uint32_t line = 0, col = 0;
	const uint8_t *src = NULL;
	size_t len = 0, i, start = 0, pos, from, to, n = 0;
	uint32_t before = 100;
	char *buf;
	JSValue out;
	unsigned int k;

	(void)this_val;
	if (argc < 3 || thread == NULL || thread->htmlc == NULL) {
		return JS_NewString(ctx, "");
	}
	/* how much to show before the position: a fourth argument, for a
	   check that sits further back than an error's own expression */
	if (argc > 3 && JS_ToUint32(ctx, &before, argv[3]) == 0 &&
	    before > 1500) {
		before = 1500;
	}
	if (JS_ToUint32(ctx, &line, argv[1]) < 0 ||
	    JS_ToUint32(ctx, &col, argv[2]) < 0 || line == 0) {
		return JS_NewString(ctx, "");
	}
	url = JS_ToCString(ctx, argv[0]);
	if (url == NULL) {
		return JS_NewString(ctx, "");
	}
	for (k = 0; k < thread->htmlc->scripts_count && src == NULL; k++) {
		struct html_script *sc = &thread->htmlc->scripts[k];

		if (script_is(sc, url) &&
		    content_get_status(sc->data.handle) ==
				CONTENT_STATUS_DONE) {
			src = content_get_source_data(sc->data.handle, &len);
		}
	}
	JS_FreeCString(ctx, url);
	if (src == NULL || len == 0) {
		return JS_NewString(ctx, "");
	}
	for (i = 0; i < len && line > 1; i++) {
		if (src[i] == '\n') {
			line--;
			start = i + 1;
		}
	}
	if (line > 1) {
		return JS_NewString(ctx, "");
	}
	pos = start + (col > 0 ? col - 1 : 0);
	if (pos > len) {
		return JS_NewString(ctx, "");
	}
	from = pos > before ? pos - before : 0;
	if (from < start) from = start;
	to = pos + 60 < len ? pos + 60 : len;
	buf = malloc((size_t)before + 80);
	if (buf == NULL) {
		return JS_NewString(ctx, "");
	}
	for (i = from; i < to && n < (size_t)before + 72; i++) {
		char c = (char)src[i];

		if (c == '\n') break;
		if (i == pos) {
			/* where the column points */
			buf[n++] = '>';
			buf[n++] = '>';
		}
		buf[n++] = (c == '\t' || c == '\r') ? ' ' : c;
	}
	buf[n] = 0;
	out = JS_NewString(ctx, buf);
	free(buf);
	return out;
}

static enum mod_src module_source(jsthread *thread, const char *url,
				  const uint8_t **data, size_t *size)
{
	char stripped[1024];
	const char *want = without_retry_suffix(url, stripped,
						sizeof(stripped));
	enum mod_src best = MOD_SRC_NONE;
	unsigned int i;

	if (thread->htmlc == NULL) {
		return MOD_SRC_NONE;
	}
	for (i = 0; i < thread->htmlc->scripts_count; i++) {
		struct html_script *sc = &thread->htmlc->scripts[i];
		int st;

		if (!script_is(sc, want)) {
			continue;
		}
		st = (int)content_get_status(sc->data.handle);
		if (st == CONTENT_STATUS_DONE) {
			*data = content_get_source_data(sc->data.handle,
							size);
			if (*data != NULL && *size > 0) {
				return MOD_SRC_HERE;
			}
			if (best == MOD_SRC_NONE) best = MOD_SRC_FAILED;
		} else if (st == CONTENT_STATUS_ERROR) {
			if (best == MOD_SRC_NONE) best = MOD_SRC_FAILED;
		} else {
			best = MOD_SRC_ARRIVING;
		}
	}
	return best;
}

/** A module's imports, read from its source once and kept. */
static struct mod_deps *mod_deps_get(jsthread *thread, const char *url,
				     const char *src, size_t len)
{
	struct mod_deps *e = mod_deps_find(thread, url);
	size_t outsz = 64 * 1024;
	char *out, *p;
	int n, i;
	bool fresh = false;

	if (e != NULL && e->scanned) {
		return e;
	}
	/* read as text while a compile thread still had it: again now */
	if (e != NULL && e->deps != NULL) {
		for (i = 0; i < e->n; i++) {
			free(e->deps[i]);
		}
		free(e->deps);
		e->deps = NULL;
		e->n = -1;
	}
	if (e == NULL) {
		e = calloc(1, sizeof(*e));
		if (e == NULL) {
			return NULL;
		}
		e->url = strdup(url);
		if (e->url == NULL) {
			free(e);
			return NULL;
		}
		fresh = true;
	}
	e->scanned = true;
	out = malloc(outsz);
	/*
	 * What a compile thread found it imports, where it compiled it as
	 * a module (VitaSurf): reading the text for import statements takes
	 * a string that only looks like one for an import, and Medium's
	 * chunks (an error message's  from "react-router" , a template's
	 * ${...}) had their graphs wait on modules nothing would fetch, so
	 * none of its 60 modules compiled there were taken, in build 936's
	 * log. One still being compiled there is read as text for now and
	 * looked at again next time.
	 */
	n = -1;
	if (out != NULL && len >= PRECOMPILE_MIN_HASH) {
		n = precompile_module_imports(url, len, bc_hash(src, len),
					      out, outsz);
		if (n == -2) {
			e->scanned = false;
			n = -1;
		}
	}
	if (n < 0 && out != NULL)
		n = bc_scan_imports(src, len, out, outsz);
	e->n = -1;
	if (n > 0) {
		e->deps = calloc((size_t)n, sizeof(char *));
	}
	if (n == 0) {
		e->n = 0;
	} else if (n > 0 && e->deps != NULL) {
		/* out holds one  import "<spec>";  per line */
		e->n = 0;
		p = out;
		for (i = 0; i < n && p != NULL; i++) {
			char *q0 = strpbrk(p, "\"'"), *q1, *norm;

			if (q0 == NULL) break;
			q1 = strchr(q0 + 1, *q0);
			if (q1 == NULL) break;
			*q1 = '\0';
			normalize_quiet = true;
			norm = qjs_module_normalize(thread->ctx, url, q0 + 1,
						    NULL);
			normalize_quiet = false;
			if (norm != NULL) {
				e->deps[e->n] = strdup(norm);
				js_free(thread->ctx, norm);
				if (e->deps[e->n] != NULL) e->n++;
			}
			p = strchr(q1 + 1, '\n');
		}
	}
	free(out);
	if (fresh) {
		e->next = thread->mod_deps[mod_deps_bucket(url)];
		thread->mod_deps[mod_deps_bucket(url)] = e;
	}
	return e;
}

/** Note that a fetch was started for url, so it is not started again. */
static void mod_deps_asked(jsthread *thread, const char *url)
{
	struct mod_deps *e = mod_deps_find(thread, url);

	if (e == NULL) {
		e = calloc(1, sizeof(*e));
		if (e == NULL) {
			return;
		}
		e->url = strdup(url);
		if (e->url == NULL) {
			free(e);
			return;
		}
		e->n = -1;
		e->next = thread->mod_deps[mod_deps_bucket(url)];
		thread->mod_deps[mod_deps_bucket(url)] = e;
	}
	e->asked = true;
}

/*
 * The module root, whose source is src, and everything it imports:
 * 1 when all of it is here, 0 when some of it is still arriving (a
 * fetch is started for any that was never asked for; its URL is copied
 * to waiting), -1 when the walk cannot tell.
 */
static int module_graph_check(jsthread *thread, const char *root,
			      const char *src, size_t len, char *waiting,
			      size_t waiting_len)
{
	struct mod_deps **queue, *e;
	unsigned n = 0, i;
	bool pending = false, unknown = false;

	if (thread == NULL || thread->closed) {
		return -1;
	}
	e = mod_deps_get(thread, root, src, len);
	if (e == NULL) {
		return -1;
	}
	if (e->complete) {
		return 1;
	}
	queue = malloc(GRAPH_MAX_NODES * sizeof(*queue));
	if (queue == NULL) {
		return -1;
	}
	queue[n++] = e;
	for (i = 0; i < n; i++) {
		int j;

		e = queue[i];
		if (e->n < 0) {
			unknown = true;
			continue;
		}
		for (j = 0; j < e->n; j++) {
			const char *d = e->deps[j];
			struct mod_deps *de = mod_deps_find(thread, d);
			const uint8_t *data = NULL;
			size_t size = 0;
			enum mod_src s;
			unsigned k;

			if (de == NULL || !de->scanned) {
				bool asked = de != NULL && de->asked;

				de = NULL;
				s = module_source(thread, d, &data, &size);
				if (s == MOD_SRC_HERE) {
					de = mod_deps_get(thread, d,
							  (const char *)data,
							  size);
				} else if (s == MOD_SRC_ARRIVING) {
					if (!pending && waiting != NULL)
						snprintf(waiting, waiting_len,
							 "%s", d);
					pending = true;
					continue;
				} else if (s == MOD_SRC_NONE && !asked &&
					   thread->htmlc != NULL &&
					   !url_is_local(d) &&
					   strstr(d, "://") != NULL) {
					/* once: a fetch that failed leaves it
					 * to the compile, as before */
					dom_string *href = to_dom_string(d);
					bool started = href != NULL &&
						html_process_module_preload(
							thread->htmlc, href);

					if (href != NULL)
						dom_string_unref(href);
					if (started) {
						mod_deps_asked(thread, d);
						thread->js_import_fetches++;
						vita_log("qjs: fetching '%s', "
							 "which '%s' imports",
							 d, e->url);
						if (!pending && waiting != NULL)
							snprintf(waiting,
								 waiting_len,
								 "%s", d);
						pending = true;
						continue;
					}
				}
				if (de == NULL) {
					unknown = true;
					continue;
				}
			}
			if (de->complete) {
				continue;
			}
			for (k = 0; k < n && queue[k] != de; k++) {
			}
			if (k < n) {
				continue;	/* already on this walk */
			}
			if (n >= GRAPH_MAX_NODES) {
				unknown = true;
				continue;
			}
			queue[n++] = de;
		}
	}
	if (!pending && !unknown) {
		for (i = 0; i < n; i++) {
			queue[i]->complete = true;
		}
	}
	free(queue);
	return pending ? 0 : unknown ? -1 : 1;
}

/*
 * Every import() is offered to this before QuickJS loads the module
 * (VitaSurf). QuickJS asks its loader for a module synchronously, and
 * the loader can only hand over source the page has already received: a
 * module still on its way failed on the spot, and nothing retried it.
 * So the import goes to __vitaImport in the prelude, which waits until
 * the module and everything it imports have arrived and then imports it
 * for real; that import() is the prelude's own, which loads at once.
 *
 * This used to be done by rewriting import( in each script's source to a
 * call of the helper, which meant finding the calls in minified code by
 * scanning it. A regular expression holding a quote threw the scan off,
 * and Home Assistant's current build loads every one of its chunks with
 * an import() the scan never found.
 */
static bool qjs_dynamic_import_hook(JSContext *ctx, const char *base,
				    const char *spec,
				    JSValueConst *resolving_funcs,
				    void *opaque)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	JSValue global, helper, args[2], promise, then, ret;
	bool taken = false;

	(void)opaque;
	if (thread == NULL || thread->closed || base == NULL ||
	    strncmp(base, "<prelude", 8) == 0) {
		return false;
	}
	global = JS_GetGlobalObject(ctx);
	helper = natives_get(ctx, "__vitaImport");
	if (JS_IsFunction(ctx, helper)) {
		args[0] = JS_NewString(ctx, base);
		args[1] = JS_NewString(ctx, spec);
		promise = JS_Call(ctx, helper, global, 2, args);
		JS_FreeValue(ctx, args[0]);
		JS_FreeValue(ctx, args[1]);
		if (JS_IsException(promise)) {
			JS_FreeValue(ctx, JS_GetException(ctx));
		} else {
			then = JS_GetPropertyStr(ctx, promise, "then");
			ret = JS_Call(ctx, then, promise, 2, resolving_funcs);
			if (JS_IsException(ret)) {
				JS_FreeValue(ctx, JS_GetException(ctx));
			} else {
				taken = true;
			}
			JS_FreeValue(ctx, ret);
			JS_FreeValue(ctx, then);
		}
		JS_FreeValue(ctx, promise);
	}
	JS_FreeValue(ctx, helper);
	JS_FreeValue(ctx, global);
	return taken;
}

/*
 * __vitaModuleState(base, specifier) -> {url, state}: whether the module
 * a dynamic import names is "done" (its source is here), "arriving" (a
 * fetch is under way, started here if nothing had it), or "none" (it
 * cannot be fetched, so the import may as well fail now).
 */
static JSValue win_vita_module_state(JSContext *ctx, JSValueConst this_val,
				     int argc, JSValueConst *argv)
{
	C_WHERE;
	jsthread *thread = JS_GetContextOpaque(ctx);
	const char *base = NULL, *spec = NULL, *state = "none";
	char *url = NULL;
	JSValue r;
	unsigned int i;

	(void)this_val;
	if (argc < 2 || thread == NULL || thread->closed) {
		return JS_ThrowTypeError(ctx, "__vitaModuleState(base, spec)");
	}
	base = JS_ToCString(ctx, argv[0]);
	spec = JS_ToCString(ctx, argv[1]);
	if (base != NULL && spec != NULL) {
		url = qjs_module_normalize(ctx, base, spec, NULL);
	}
	r = JS_NewObject(ctx);
	JS_SetPropertyStr(ctx, r, "url",
			  JS_NewString(ctx, url != NULL ? url :
				       spec != NULL ? spec : ""));
	if (url != NULL && thread->htmlc != NULL) {
		bool found = false;

		for (i = 0; i < thread->htmlc->scripts_count; i++) {
			struct html_script *sc = &thread->htmlc->scripts[i];

			if (!script_is(sc, url)) {
				continue;
			}
			found = true;
			state = content_get_status(sc->data.handle) ==
				CONTENT_STATUS_DONE ? "done" : "arriving";
			break;
		}
		if (!found && !url_is_local(url) &&
		    strstr(url, "://") != NULL) {
			dom_string *href = to_dom_string(url);

			if (href != NULL) {
				if (html_process_module_preload(thread->htmlc,
								href)) {
					thread->js_import_fetches++;
					state = "arriving";
				}
				dom_string_unref(href);
			}
		}
	}
	JS_SetPropertyStr(ctx, r, "state", JS_NewString(ctx, state));
	if (url != NULL) js_free(ctx, url);
	if (base != NULL) JS_FreeCString(ctx, base);
	if (spec != NULL) JS_FreeCString(ctx, spec);
	return r;
}

/*
 * Whether a module compile must wait for its imports: true when some
 * module under it is still arriving. Counted as a missed import, which
 * is what the retry logic reads as "try again later", and logged.
 */
static bool module_graph_wait_for(jsthread *thread, const char *name,
				  const char *src, size_t len, char *waiting,
				  size_t waiting_len)
{
	waiting[0] = '\0';
	if (module_graph_check(thread, name, src, len, waiting,
			       waiting_len) != 0) {
		return false;
	}
	thread->js_imports_missed++;
	vita_log("qjs: module '%s' waits for '%s' before compiling", name,
		 waiting);
	return true;
}

static bool module_graph_wait(jsthread *thread, const char *name,
			      const char *src, size_t len)
{
	char waiting[512];

	return module_graph_wait_for(thread, name, src, len, waiting,
				     sizeof(waiting));
}

/**
 * Compile a module whose text the realm holds: an object URL made from a
 * Blob, or a data: URL. The prelude's __vitaLocalModule has it.
 */
static JSModuleDef *local_module(JSContext *ctx, jsthread *thread,
				 const char *name)
{
	JSValue global, get, text, fn;
	const char *src;
	size_t len;
	JSModuleDef *m;

	global = JS_GetGlobalObject(ctx);
	get = natives_get(ctx, "__vitaLocalModule");
	text = JS_UNDEFINED;
	if (JS_IsFunction(ctx, get)) {
		JSValue arg = JS_NewString(ctx, name);

		text = JS_Call(ctx, get, global, 1, &arg);
		JS_FreeValue(ctx, arg);
	}
	JS_FreeValue(ctx, get);
	JS_FreeValue(ctx, global);
	if (JS_IsException(text)) {
		return NULL;
	}
	if (!JS_IsString(text)) {
		JS_FreeValue(ctx, text);
		/* not "could not load module": the dynamic import helper
		 * waits for a module named that to arrive */
		JS_ThrowTypeError(ctx, "no module at '%.200s'", name);
		return NULL;
	}
	src = JS_ToCStringLen(ctx, &len, text);
	JS_FreeValue(ctx, text);
	if (src == NULL) {
		return NULL;
	}
	fn = JS_Eval(ctx, src, len, name, JS_EVAL_TYPE_MODULE |
		     JS_EVAL_FLAG_COMPILE_ONLY | QJS_LAZY);
	JS_FreeCString(ctx, src);
	if (JS_IsException(fn)) {
		vita_log("qjs: module at '%.80s' did not compile", name);
		return NULL;
	}
	set_import_meta(ctx, fn, name);
	m = JS_VALUE_GET_PTR(fn);
	JS_FreeValue(ctx, fn);
	thread->js_modules++;
	vita_log("qjs: compiled module at '%.80s' (%u KB)", name,
		 (unsigned)(len / 1024));
	return m;
}

/*
 * The module this text is, as a compile thread compiled it (VitaSurf):
 * its bytecode read back and what it imports loaded as a compile of its
 * text would load them, through the loader, or JS_UNDEFINED to compile
 * it here. Not until every module of its graph is here, as for the
 * cache's entries (bc_module_deps_ready): resolving one whose deep import
 * was still arriving failed at the bottom of every way down to it, and
 * each failure let its modules go to be read and tried again on the next
 * way, 53,450 tries of one chunk for a graph of 30 in the native harness.
 * An import that cannot be had all the same fails it as it fails a
 * compile, JS_EXCEPTION with the loader's error, only this module let go
 * (JS_ResolveModuleAlone), and the thread's bytecode kept for a retry.
 */
static JSValue precompiled_module(JSContext *ctx, const char *name,
				  const char *src, size_t len)
{
	struct precompile_took took = { 0, 0, 0, false, false, false, 0,
					false, 0, 0 };
	uint64_t t0, hash;
	JSValue m;

	while (len > 0 && src[len - 1] == '\0')
		len--;
	if (len < PRECOMPILE_MIN_HASH || name == NULL || name[0] == '<' ||
	    !bc_module_deps_ready(ctx, name, src, len))
		return JS_UNDEFINED;
	t0 = now_ms();
	hash = bc_hash(src, len);
	m = precompile_take(ctx, name, len, hash, &took, true);
	if (JS_IsUndefined(m))
		return m;
	if (JS_VALUE_GET_TAG(m) != JS_TAG_MODULE) {
		JS_FreeValue(ctx, m);
		return JS_UNDEFINED;
	}
	if (JS_ResolveModuleAlone(ctx, m) < 0) {
		/* let go of, as a compile that failed lets go of its module;
		   the exception is the caller's */
		vita_log("qjs: module '%s' from the compile thread did not "
			 "resolve, kept for a retry", name);
		return JS_EXCEPTION;
	}
	precompile_module_resolved(name, len, hash);
	vita_log("qjs: module %u KB compiled by compile thread %d in %u ms, "
		 "read here in %u ms after %u ms waiting for it, %u ms in "
		 "all with its imports: %s", (unsigned)(len / 1024),
		 took.worker, took.worker_ms, took.read_ms, took.waited_ms,
		 (unsigned)(now_ms() - t0), name);
	return m;
}

static JSModuleDef *qjs_module_loader(JSContext *ctx, const char *name,
				      void *opaque)
{
	jsthread *thread = JS_GetContextOpaque(ctx);
	unsigned int i, fetched = 0;
	bool unready = false;
	char stripped[1024];
	const char *want;

	(void)opaque;
	if (thread == NULL || name == NULL) {
		JS_ThrowReferenceError(ctx, "could not load module");
		return NULL;
	}
	if (url_is_local(name)) {
		return local_module(ctx, thread, name);
	}
	want = without_retry_suffix(name, stripped, sizeof(stripped));

	/*
	 * The page may already have the module's source: a
	 * <link rel="modulepreload"> fetches one without running it, for
	 * exactly this moment. Compile it here, which is when a module's
	 * body is meant to run anyway, rather than at whatever point in
	 * the document the link happened to sit.
	 */
	if (thread->htmlc != NULL) {
		for (i = 0; i < thread->htmlc->scripts_count; i++) {
			struct html_script *sc = &thread->htmlc->scripts[i];
			const uint8_t *data;
			size_t size = 0;
			char *src;
			JSValue fn;
			JSModuleDef *m;

			if (sc->type == HTML_SCRIPT_INLINE ||
			    sc->data.handle == NULL) {
				continue;
			}
			fetched++;
			if (!script_is(sc, want)) {
				continue;
			}
			if (content_get_status(sc->data.handle) !=
					CONTENT_STATUS_DONE) {
				/* Named by the page but still arriving. */
				unready = true;
				continue;
			}
			data = content_get_source_data(sc->data.handle, &size);
			if (data == NULL || size == 0 ||
			    size > SCRIPT_MAX_BYTES) {
				break;
			}
			src = malloc(size + 1);
			if (src == NULL) {
				break;
			}
			memcpy(src, data, size);
			src[size] = 0;
			/*
			 * The compiled module from an earlier visit, if its
			 * imports can all be had now (VitaSurf). Not under a
			 * retry name: the bytecode carries the name it was
			 * compiled under, and the engine files it by that.
			 */
			if (strcmp(name, want) == 0) {
				uint64_t t_c0 = now_ms();

				fn = bc_load_module(ctx, name, src, size);
				if (!JS_IsUndefined(fn)) {
					free(src);
					vitasurf_ms_js_import_cached +=
						(unsigned)(now_ms() - t_c0);
					vitasurf_js_import_cache_hits++;
					vitasurf_js_import_cached_kb +=
						(unsigned)(size / 1024);
					set_import_meta(ctx, fn, name);
					m = JS_VALUE_GET_PTR(fn);
					JS_FreeValue(ctx, fn);
					thread->js_modules++;
					vita_log("qjs: module for import '%s' "
						 "from the cache (%u KB) in "
						 "%u ms", name,
						 (unsigned)(size / 1024),
						 (unsigned)(now_ms() - t_c0));
					return m;
				}
			}
			{
				char waiting[512];

				/* named for the one on its way: the dynamic
				 * import helper waits for that and retries */
				if (module_graph_wait_for(thread, name, src,
							  size, waiting,
							  sizeof(waiting))) {
					free(src);
					JS_ThrowReferenceError(ctx, "could not "
						"load module '%s'", waiting);
					return NULL;
				}
			}
			/* compiled on a compile thread as it came, if it
			   was (VitaSurf) */
			if (strcmp(name, want) == 0) {
				fn = precompiled_module(ctx, name, src, size);
				if (JS_IsException(fn)) {
					free(src);
					return NULL;
				}
				if (!JS_IsUndefined(fn)) {
					bc_store_module(ctx, name, src, size,
							fn);
					free(src);
					set_import_meta(ctx, fn, name);
					m = JS_VALUE_GET_PTR(fn);
					JS_FreeValue(ctx, fn);
					thread->js_modules++;
					return m;
				}
			}
			{
				unsigned missed = thread->js_imports_missed;
				uint64_t t_c0 = now_ms();

				fn = JS_Eval(ctx, src, size, name,
					     JS_EVAL_TYPE_MODULE |
					     JS_EVAL_FLAG_COMPILE_ONLY |
					     QJS_LAZY);
				vitasurf_ms_js_import_compile +=
					(unsigned)(now_ms() - t_c0);
				vitasurf_js_import_compiles++;
				vitasurf_js_import_kb +=
					(unsigned)(size / 1024);
				if (!JS_IsException(fn) &&
				    strcmp(name, want) == 0) {
					bc_store_module(ctx, name, src, size,
							fn);
				}
				free(src);
				if (JS_IsException(fn)) {
					/* a static import of its own that is
					 * not here yet was already logged */
					if (thread->js_imports_missed == missed) {
						vita_log("qjs: module '%s' did "
							 "not compile", name);
					}
					return NULL;
				}
			}
			set_import_meta(ctx, fn, name);
			m = JS_VALUE_GET_PTR(fn);
			JS_FreeValue(ctx, fn);
			thread->js_modules++;
			vita_log("qjs: compiled module for import '%s' "
				 "(%u KB)", name, (unsigned)(size / 1024));
			return m;
		}
	}

	/*
	 * Nothing has it. Start a fetch anyway: a bundler that splits its
	 * code imports a chunk it never named in the document, and then
	 * retries the same chunk a few times a second apart when the
	 * import fails. This one fails too, but the retry can find it.
	 */
	if (!unready && thread->htmlc != NULL && !url_is_local(want) &&
	    strstr(want, "://") != NULL) {
		dom_string *href = to_dom_string(want);

		if (href != NULL) {
			if (html_process_module_preload(thread->htmlc, href)) {
				thread->js_import_fetches++;
				vita_log("qjs: fetching '%s' for a retry",
					 want);
			}
			dom_string_unref(href);
		}
	}

	thread->js_imports_missed++;
	vita_log("qjs: no module for import '%s' (%u fetched scripts%s)",
		 name, fetched, unready ? ", one still arriving" : "");
	JS_ThrowReferenceError(ctx, "could not load module '%s'", name);
	return NULL;
}


/*
 * Evaluating a module yields a promise. It settles synchronously unless
 * the module awaits at its top level, so drain the job queue and then
 * read it: otherwise a module that threw would be recorded as having run
 * cleanly, and a page whose entry module failed would look like a page
 * whose scripts all succeeded and simply drew nothing.
 */
static JSValue settle_module(jsthread *thread, JSValue ret, const char *name)
{
	JSPromiseStateEnum st;

	if (!JS_IsPromise(ret)) {
		return ret;
	}
	for (;;) {
		JSContext *c = NULL;
		int r = JS_ExecutePendingJob(thread->heap->rt, &c);

		bc_last_activity_ms = now_ms();
		if (r != 0) {
			prof_tail("a promise job");
		}

		if (r <= 0) {
			if (r < 0 && c != NULL) {
				qjs_report_exception(c);
			}
			break;
		}
	}
	st = JS_PromiseState(thread->ctx, ret);
	if (st == JS_PROMISE_REJECTED) {
		JSValue err = JS_PromiseResult(thread->ctx, ret);

		JS_FreeValue(thread->ctx, ret);
		return JS_Throw(thread->ctx, err);
	}
	if (st == JS_PROMISE_PENDING) {
		vita_log("qjs: module still pending: %s", name);
	}
	return ret;
}

#define MODULE_RETRY_MS    300
/* A round that gets nowhere waits longer before the next one. */
#define MODULE_RETRY_MAX_MS 4800
#define MODULE_RETRY_TRIES 20

static void module_retry_callback(void *p);

static void free_deferred(struct js_deferred *d)
{
	free(d->src);
	free(d->name);
	free(d);
}

static void js_free_deferred(jsthread *thread)
{
	struct js_deferred *d = thread->deferred, *next;

	while (d != NULL) {
		next = d->next;
		free_deferred(d);
		d = next;
	}
	thread->deferred = NULL;
	mod_deps_free(thread);
	sel_cache_free(thread);
	style_memo_free(thread);
	free(thread->style_memo);
	free(thread->style_memo_slots);
	thread->style_memo = NULL;
	thread->style_memo_slots = NULL;
	tags_free(thread);
	id_index_free(thread);
	if (thread->deferred_scheduled) {
		guit->misc->schedule(-1, module_retry_callback, thread);
		thread->deferred_scheduled = false;
	}
}

/* Keep a module script that is short of an import, to try again. */
static void defer_module(jsthread *thread, const char *src, size_t len,
			 const char *name)
{
	struct js_deferred *d = calloc(1, sizeof(*d));

	if (d == NULL) return;
	d->src = malloc(len + 1);
	if (d->src == NULL) { free(d); return; }
	memcpy(d->src, src, len);
	d->src[len] = 0;
	d->len = len;
	d->name = strdup(name != NULL ? name : "<script>");
	d->next = thread->deferred;
	thread->deferred = d;
	if (!thread->deferred_scheduled) {
		thread->deferred_scheduled = true;
		guit->misc->schedule(MODULE_RETRY_MS, module_retry_callback,
				     thread);
	}
	vita_log("qjs: module '%s' waits for an import", d->name);
}

/*
 * Try the waiting module scripts again. Each attempt re-runs the loader,
 * which finds anything that has arrived since; a graph several chunks
 * deep needs one pass per chunk, so this keeps going for a while before
 * giving up on one.
 */
static void module_retry_callback(void *p)
{
	jsthread *thread = p;
	struct js_deferred *d, **link;
	unsigned progress;
	bool again = false, moved = false;

	if (thread == NULL || thread->closed) return;
	thread->deferred_scheduled = false;
	link = &thread->deferred;
	while ((d = *link) != NULL) {
		unsigned missed = thread->js_imports_missed;
		JSValue fn;

		begin_script(thread, SCRIPT_TIMER);
		thread->current_script = d->name;
		/*
		 * The compiled module from an earlier visit (VitaSurf),
		 * once everything it imports is here; bc_load_module checks
		 * that, so resolving it cannot fail.
		 */
		fn = bc_load_module(thread->ctx, d->name, d->src, d->len);
		if (!JS_IsUndefined(fn) &&
		    JS_ResolveModule(thread->ctx, fn) < 0) {
			vita_log("qjs: cached module '%s' did not resolve",
				 d->name);
			fn = JS_EXCEPTION;
		} else if (JS_IsUndefined(fn) &&
			   module_graph_wait(thread, d->name, d->src,
					     d->len)) {
			fn = JS_ThrowReferenceError(thread->ctx,
						    "imports still arriving");
		} else if (JS_IsUndefined(fn)) {
			/* a compile thread's, if it compiled it (VitaSurf) */
			fn = precompiled_module(thread->ctx, d->name, d->src,
						d->len);
			if (JS_IsUndefined(fn))
				fn = JS_Eval(thread->ctx, d->src, d->len,
					     d->name, JS_EVAL_TYPE_MODULE |
					     JS_EVAL_FLAG_COMPILE_ONLY |
					     QJS_LAZY);
			if (!JS_IsException(fn)) {
				bc_store_module(thread->ctx, d->name, d->src,
						d->len, fn);
			}
		} else {
			vita_log("qjs: module '%s' from the cache", d->name);
		}
		if (!JS_IsException(fn)) {
			JSValue ret;

			set_import_meta(thread->ctx, fn, d->name);
			vita_log("qjs: module '%s' ready after %d tries",
				 d->name, d->tries + 1);
			rearm_deadline(thread);
			ret = settle_module(thread,
					    JS_EvalFunction(thread->ctx, fn),
					    d->name);
			if (JS_IsException(ret)) {
				qjs_report_exception_src(thread->ctx, d->name,
							 NULL, 0);
			}
			JS_FreeValue(thread->ctx, ret);
			thread->current_script = NULL;
			end_script(thread);
			*link = d->next;
			free_deferred(d);
			continue;
		}
		JS_FreeValue(thread->ctx, JS_GetException(thread->ctx));
		JS_FreeValue(thread->ctx, fn);
		thread->current_script = NULL;
		end_script(thread);
		/*
		 * A graph several chunks deep needs one round per chunk, so
		 * a round that got anywhere is progress however long the
		 * graph turns out to be: only stalled rounds count against
		 * the limit. GitHub reaches ninety modules. Compiling a
		 * module is not the only kind of progress -- a chain
		 * resolves one link at a time and the deepest link fails to
		 * compile every round until the last -- so reaching for a
		 * chunk that was not asked for before counts too.
		 */
		progress = thread->js_modules + thread->js_import_fetches;
		if (progress != d->progress) {
			d->progress = progress;
			d->tries = 0;
			moved = true;
		}
		d->tries++;
		if (d->tries >= MODULE_RETRY_TRIES ||
		    thread->js_imports_missed == missed) {
			/* out of patience, or it failed for some other
			 * reason than a missing import */
			vita_log("qjs: module '%s' gave up after %d tries",
				 d->name, d->tries);
			*link = d->next;
			free_deferred(d);
			continue;
		}
		again = true;
		link = &d->next;
	}
	if (again && !thread->closed) {
		/*
		 * Back off while nothing is arriving.
		 *
		 * A round recompiles every deferred module, and one of
		 * claude.ai's chunks is four hundred kilobytes, which is
		 * about a second of compiling on the device. Retrying
		 * every three hundred milliseconds started the next round
		 * long before the last had finished and recompiled the
		 * same two modules eight times over seventeen seconds, all
		 * of it failing at the same import that had not arrived
		 * yet. A round that resolves something keeps the short
		 * interval, because a chain wants one round per link.
		 */
		if (moved) {
			thread->retry_delay_ms = MODULE_RETRY_MS;
		} else if (thread->retry_delay_ms < MODULE_RETRY_MS) {
			thread->retry_delay_ms = MODULE_RETRY_MS;
		} else if (thread->retry_delay_ms < MODULE_RETRY_MAX_MS) {
			thread->retry_delay_ms *= 2;
		}
		thread->deferred_scheduled = true;
		guit->misc->schedule((int)thread->retry_delay_ms,
				     module_retry_callback, thread);
	}
}

/*
 * Large scripts compiled once for every realm of a runtime (VitaSurf).
 * A page and its frames, and the pages the window goes to next, share
 * a runtime, and the same script in two of them was compiled twice:
 * reCAPTCHA's 826 KB, which each of its two frames runs, ten times
 * over build 800's site test at a second each, Google's ad scripts and
 * OneTrust's on each site that had them. The first compile is made a
 * template (JS_MakeFunctionTemplate, which takes the realm out of it)
 * and run as a clone; a realm that runs the same text from the same
 * address runs another clone, its functions compiled in that realm
 * when first called, as the first realm's were. Only classic scripts;
 * a module's record is of its realm.
 */
static struct heap_script *heap_script_find(jsheap *heap, const char *url,
					    uint64_t hash, size_t len)
{
	unsigned i;

	for (i = 0; i < heap->n_scripts; i++) {
		struct heap_script *h = &heap->scripts[i];

		if (h->hash == hash && h->len == len &&
		    strcmp(h->url, url) == 0) {
			return h;
		}
	}
	return NULL;
}

static void heap_script_drop(jsheap *heap, unsigned i)
{
	struct heap_script *h = &heap->scripts[i];

	JS_FreeValueRT(heap->rt, h->tmpl);
	free(h->url);
	heap->script_bytes -= h->len;
	heap->scripts[i] = heap->scripts[--heap->n_scripts];
}

static void heap_drop_scripts(jsheap *heap)
{
	while (heap->n_scripts > 0) {
		heap_script_drop(heap, heap->n_scripts - 1);
	}
}

/* this script as another realm compiled it, or JS_UNDEFINED */
static JSValue heap_script_take(jsthread *thread, const char *url,
				uint64_t hash, size_t len)
{
	jsheap *heap = thread->heap;
	struct heap_script *h;
	JSValue fn;

	if (len < HEAP_SCRIPT_MIN || heap == NULL ||
	    (h = heap_script_find(heap, url, hash, len)) == NULL) {
		return JS_UNDEFINED;
	}
	fn = JS_CloneFunctionTemplate(thread->ctx, h->tmpl);
	if (JS_IsException(fn)) {
		JS_FreeValue(thread->ctx, JS_GetException(thread->ctx));
		return JS_UNDEFINED;
	}
	h->stamp = ++heap->script_stamp;
	thread->js_shared++;
	thread->js_shared_bytes += (unsigned)len;
	return fn;
}

/*
 * Keep fn, just compiled or read, for the runtime's other realms when
 * it can be a template: what this realm runs is then a clone of it.
 */
static JSValue heap_script_keep(jsthread *thread, const char *url,
				uint64_t hash, size_t len, JSValue fn)
{
	jsheap *heap = thread->heap;
	struct heap_script *h;
	JSValue run;
	char *u;

	if (len < HEAP_SCRIPT_MIN || len > HEAP_SCRIPT_BUDGET ||
	    heap == NULL || url[0] == '<' ||
	    heap_script_find(heap, url, hash, len) != NULL) {
		return fn;
	}
	u = strdup(url);
	if (u == NULL) {
		return fn;
	}
	if (JS_MakeFunctionTemplate(thread->ctx, fn) != 0) {
		free(u);
		return fn;
	}
	run = JS_CloneFunctionTemplate(thread->ctx, fn);
	if (JS_IsException(run)) {
		/* fn has no realm now: it cannot run */
		free(u);
		JS_FreeValue(thread->ctx, fn);
		return run;
	}
	/* room, the least lately taken going first */
	while (heap->n_scripts > 0 &&
	       (heap->n_scripts == HEAP_SCRIPTS ||
		heap->script_bytes + len > HEAP_SCRIPT_BUDGET)) {
		unsigned i, oldest = 0;

		for (i = 1; i < heap->n_scripts; i++) {
			if (heap->scripts[i].stamp <
			    heap->scripts[oldest].stamp) {
				oldest = i;
			}
		}
		heap_script_drop(heap, oldest);
	}
	h = &heap->scripts[heap->n_scripts++];
	h->url = u;
	h->hash = hash;
	h->len = (uint32_t)len;
	h->stamp = ++heap->script_stamp;
	h->tmpl = fn;
	heap->script_bytes += len;
	return run;
}

/* exported interface documented in js.h (VitaSurf) */
bool js_script_compiling(jsthread *thread, size_t txtlen, const char *name)
{
	if (thread == NULL || thread->closed || name == NULL)
		return false;
	return precompile_busy(name, txtlen);
}

/* exported interface documented in js.h (VitaSurf) */
bool js_exec_local(jsthread *thread, const char *url)
{
	JSContext *ctx;
	JSValue global, get, text = JS_UNDEFINED;
	const char *src;
	size_t len;

	if (thread == NULL || thread->closed || thread->ctx == NULL) {
		return false;
	}
	ctx = thread->ctx;
	global = JS_GetGlobalObject(ctx);
	get = natives_get(ctx, "__vitaLocalModule");
	if (JS_IsFunction(ctx, get)) {
		JSValue arg = JS_NewString(ctx, url);

		text = JS_Call(ctx, get, global, 1, &arg);
		JS_FreeValue(ctx, arg);
	}
	JS_FreeValue(ctx, get);
	JS_FreeValue(ctx, global);
	if (JS_IsException(text)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return false;
	}
	if (!JS_IsString(text)) {
		JS_FreeValue(ctx, text);
		return false;
	}
	src = JS_ToCStringLen(ctx, &len, text);
	JS_FreeValue(ctx, text);
	if (src == NULL) {
		JS_FreeValue(ctx, JS_GetException(ctx));
		return false;
	}
	/* it ran whatever came of it, as a fetched script that throws
	 * has; an empty Blob is a script with nothing in it */
	if (len > 0) {
		(void)js_exec(thread, (const uint8_t *)src, len, url);
	}
	JS_FreeCString(ctx, src);
	return true;
}

bool js_exec(jsthread *thread, const uint8_t *txt, size_t txtlen, const char *name)
{
	JSValue ret;
	bool ok;
	char *src;
	uint64_t t_after0 = 0;	/* when the script's run ended (VitaSurf) */

	if (thread == NULL || txt == NULL || txtlen == 0) {
		return false;
	}
	if (thread->closed) {
		/*
		 * The page's engine has already been torn down, so this
		 * script will never run and nothing said so: a bundle
		 * that mounts an app leaves the page on its loading
		 * screen for good (VitaSurf).
		 */
		vita_log("script: %s handed over after the page's "
			 "JavaScript was closed, so it did not run",
			 name != NULL ? name : "<script>");
		return false;
	}
	/*
	 * Give the prelude a moment before each script. It uses this to
	 * empty any <template> the parser has read since the last one:
	 * libdom parses a template's children into the element, and until
	 * they are moved into its content fragment they are still in the
	 * document, where a script's own querySelectorAll finds them.
	 */
	{
		JSValue global = JS_GetGlobalObject(thread->ctx);
		JSValue fn = natives_get(thread->ctx, "__vitaBeforeScript");
		if (JS_IsFunction(thread->ctx, fn)) {
			/* whether a script is running already: one a script
			 * put in the document runs from inside that call,
			 * with the tree part way through the change */
			JSValue nested = JS_NewBool(thread->ctx,
						    thread->script_depth > 0);
			JSValue r = JS_Call(thread->ctx, fn, global, 1, &nested);
			if (JS_IsException(r)) {
				qjs_report_exception(thread->ctx);
			}
			JS_FreeValue(thread->ctx, r);
		}
		JS_FreeValue(thread->ctx, fn);
		JS_FreeValue(thread->ctx, global);
	}
	/*
	 * A caller may count the terminator in the length it gives, and
	 * a NUL in the middle of the source is where QuickJS's lexer
	 * stops, so every such script failed to parse with a message
	 * about a missing semicolon. NetSurf's own javascript: URLs and
	 * the monkey harness both do this (VitaSurf).
	 */
	while (txtlen > 0 && txt[txtlen - 1] == '\0') {
		txtlen--;
	}
	if (txtlen == 0) {
		vita_log("script: %s is empty, so nothing ran",
			 name != NULL ? name : "<script>");
		return false;
	}
	if (txtlen > SCRIPT_MAX_BYTES) {
		vita_log("qjs: skipping %u KB script (limit %u KB): %s",
			 (unsigned)(txtlen / 1024),
			 (unsigned)(SCRIPT_MAX_BYTES / 1024),
			 name != NULL ? name : "<script>");
		return false;
	}
	/*
	 * QuickJS requires the source to be NUL terminated (the lexer uses
	 * the terminator as its end sentinel). NetSurf hands over fetched
	 * script data as a plain buffer, and parsing past its end produced
	 * random syntax errors that changed from one load to the next.
	 */
	src = malloc(txtlen + 1);
	if (src == NULL) {
		return false;
	}
	memcpy(src, txt, txtlen);
	src[txtlen] = 0;
	if (name == NULL) {
		name = "<script>";
	}
	begin_script(thread, SCRIPT_PAGE);
	thread->current_script = name;
	{
		/*
		 * Compiling and running are separated so a log says which
		 * of the two a slow page spends its time in; JS_Eval does
		 * the same two steps internally, so this costs nothing.
		 */
		uint64_t t_start = now_ms(), t_compiled, t_done;
		bool module = false, cached = false, shared = false;
		bool ahead = false;
		struct precompile_took ahead_took = { 0, 0, 0, false, false,
						      false };
		uint64_t src_hash;
		size_t src_len;
		/* taken now, so nothing this script runs inherits it */
		bool hinted = vitasurf_js_module_hint;
		JSValue fn;

		vitasurf_js_module_hint = false;

		/*
		 * Sites serve their own code as ES modules, which are not
		 * valid global scripts: export and import are syntax errors
		 * there, and a module's top level declarations share no
		 * scope with any other script, so a page whose modules each
		 * declare the same name also collides when they are
		 * compiled globally.
		 *
		 * NetSurf does not pass the script element's type down, and
		 * QuickJS's JS_DetectModule answers yes for ordinary
		 * scripts too, since nearly all of them also parse as
		 * modules. Compiling a classic script as a module would be
		 * the worse mistake: module code is strict, and its top
		 * level declarations never reach the global object, so
		 * anything a later script or an inline handler looks up by
		 * name would be gone.
		 *
		 * So compile as a script first and only reach for a module
		 * when that fails. A script that compiles keeps script
		 * semantics, and the retry costs a parse only on source
		 * that was not going to run at all.
		 */
		src_hash = txtlen >= PRECOMPILE_MIN_HASH ?
			bc_hash(src, txtlen) : 0;
		src_len = txtlen;
		fn = heap_script_take(thread, name, src_hash, src_len);
		if (!JS_IsUndefined(fn)) {
			shared = true;
			precompile_forget(name, txtlen, src_hash);
			goto compiled;
		}
		fn = bc_load(thread->ctx, name, src, txtlen);
		if (!JS_IsUndefined(fn)) {
			cached = true;
			precompile_forget(name, txtlen, src_hash);
			fn = heap_script_keep(thread, name, src_hash, src_len,
					      fn);
			goto compiled;
		}
		/*
		 * Or a module's (VitaSurf). Bytecode read back has not
		 * resolved its imports, which a compile does as it goes, so
		 * that is done here; bc_load_module has already made sure
		 * each of them can be found.
		 */
		fn = bc_load_module(thread->ctx, name, src, txtlen);
		if (!JS_IsUndefined(fn)) {
			if (JS_ResolveModule(thread->ctx, fn) < 0) {
				vita_log("qjs: cached module '%s' did not "
					 "resolve", name);
				fn = JS_EXCEPTION;
			} else {
				set_import_meta(thread->ctx, fn, name);
			}
			module = true;
			cached = true;
			goto compiled;
		}
		/*
		 * Unless the element said type="module" (VitaSurf): then
		 * it goes straight to the module compile below, and back
		 * to a classic one only if that fails.
		 */
		if (hinted) {
			fn = JS_ThrowSyntaxError(thread->ctx,
						 "a module script");
		} else {
			/* compiled on the other core as it arrived, when
			 * it was (precompile.c) */
			fn = precompile_take(thread->ctx, name, txtlen,
					     src_hash, &ahead_took, false);
			if (!JS_IsUndefined(fn)) {
				ahead = true;
			} else {
				uint64_t t_own = now_ms();

				fn = JS_Eval(thread->ctx, src, txtlen, name,
					     JS_EVAL_TYPE_GLOBAL |
					     JS_EVAL_FLAG_COMPILE_ONLY |
					     QJS_LAZY);
				if (!JS_IsException(fn)) {
					precompile_note_local(txtlen,
						(unsigned)(now_ms() - t_own));
				}
			}
		}
		if (!JS_IsException(fn) && txtlen == src_len) {
			fn = heap_script_keep(thread, name, src_hash, src_len,
					      fn);
		}
		if (!JS_IsException(fn)) {
			bc_store(thread->ctx, name, src, txtlen, fn);
		}
		if (JS_IsException(fn)) {
			JSValue script_err = JS_GetException(thread->ctx);
			unsigned missed = thread->js_imports_missed;
			/* the classic parse that failed, and is thrown
			 * away if this compiles as a module (VitaSurf) */
			uint64_t t_reparse = now_ms();
			unsigned wasted = (unsigned)(t_reparse - t_start);
			JSValue as_module;

			/* not while anything it imports is on its way;
			 * see module_graph_check (VitaSurf) */
			if (!module_graph_wait(thread, name, src, txtlen)) {
				/* compiled on a compile thread as it came,
				   if it was (VitaSurf) */
				as_module = precompiled_module(thread->ctx,
							       name, src,
							       txtlen);
				if (JS_IsUndefined(as_module))
					as_module = JS_Eval(thread->ctx, src,
						txtlen, name,
						JS_EVAL_TYPE_MODULE |
						JS_EVAL_FLAG_COMPILE_ONLY |
						QJS_LAZY);
			} else {
				as_module = JS_ThrowReferenceError(
					thread->ctx, "imports still arriving");
			}

			if (!JS_IsException(as_module)) {
				/* a module after all: nothing will take
				 * the compile thread's classic compile */
				precompile_forget(name, txtlen, src_hash);
				bc_store_module(thread->ctx, name, src,
						txtlen, as_module);
				if (hinted) {
					vitasurf_js_module_first++;
				} else {
					vitasurf_ms_js_reparse += wasted;
					vitasurf_js_reparses++;
					vitasurf_js_reparse_kb +=
						(unsigned)(txtlen / 1024);
				}
				JS_FreeValue(thread->ctx, script_err);
				fn = as_module;
				module = true;
				set_import_meta(thread->ctx, fn, name);
			} else if (thread->js_imports_missed != missed) {
				/*
				 * It asked for an import and nothing had it
				 * yet. The loader has started a fetch, so
				 * put the script aside and compile it again
				 * when that lands rather than failing here:
				 * a bundler that splits its code imports a
				 * chunk the document never declared, and one
				 * miss used to end the page.
				 */
				JS_FreeValue(thread->ctx, script_err);
				JS_FreeValue(thread->ctx,
					     JS_GetException(thread->ctx));
				JS_FreeValue(thread->ctx, as_module);
				/*
				 * The source as compiled, with its dynamic
				 * imports rewritten: txtlen is that text's
				 * length now, and copying that much of the
				 * original ran past its end whenever the
				 * rewrite made it longer (VitaSurf).
				 */
				/* not let go of: a compile thread's module
				   serves the retry (VitaSurf) */
				defer_module(thread, src, txtlen, name);
				free(src);
				thread->current_script = NULL;
				end_script(thread);
				return true;
			} else if (hinted) {
				/* labelled a module and not one: what it
				 * is as a classic script decides */
				JS_FreeValue(thread->ctx,
					     JS_GetException(thread->ctx));
				JS_FreeValue(thread->ctx, as_module);
				JS_FreeValue(thread->ctx, script_err);
				fn = precompile_take(thread->ctx, name, txtlen,
						     src_hash, &ahead_took,
						     false);
				if (!JS_IsUndefined(fn)) {
					ahead = true;
				} else {
					fn = JS_Eval(thread->ctx, src, txtlen,
						     name,
						     JS_EVAL_TYPE_GLOBAL |
						     JS_EVAL_FLAG_COMPILE_ONLY |
						     QJS_LAZY);
				}
				if (!JS_IsException(fn)) {
					bc_store(thread->ctx, name, src,
						 txtlen, fn);
				}
			} else {
				/* Not a module either: the first error is
				 * the one that describes the source. */
				JS_FreeValue(thread->ctx,
					     JS_GetException(thread->ctx));
				JS_FreeValue(thread->ctx, as_module);
				fn = JS_Throw(thread->ctx, script_err);
			}
		}

	compiled:
		t_compiled = now_ms();
		if (JS_IsException(fn)) {
			ret = fn;
		} else {
			/*
			 * Re-arm the deadline so the compile does not eat the
			 * run budget. QuickJS's parser never calls the
			 * interrupt handler, so the deadline could not have
			 * stopped the compile anyway; without this a bundle
			 * that took longer to compile than script_timeout was
			 * aborted at its first statement.
			 */
			rearm_deadline(thread);
			ret = JS_EvalFunction(thread->ctx, fn);
			/*
			 * QuickJS checks a global let or const against the
			 * bindings other scripts already made when the
			 * script runs, not when it compiles, so a bundle
			 * that is really a module but happens to contain no
			 * import or export reaches this far and then dies on
			 * "redeclaration of e" against the last module that
			 * declared the same minified name. Nothing has run
			 * at that point -- the declarations are instantiated
			 * before the body -- so compiling it again as a
			 * module, where its declarations are its own, costs
			 * only the parse.
			 */
			if (!module && JS_IsException(ret)) {
				JSValue err = JS_GetException(thread->ctx);

				if (qjs_error_mentions(thread->ctx, err,
						       "redeclaration")) {
					JSValue m = JS_Eval(thread->ctx, src,
							    txtlen, name,
							    JS_EVAL_TYPE_MODULE |
							    JS_EVAL_FLAG_COMPILE_ONLY |
							    QJS_LAZY);

					if (!JS_IsException(m)) {
						JS_FreeValue(thread->ctx, err);
						module = true;
						set_import_meta(thread->ctx, m, name);
						rearm_deadline(thread);
						ret = JS_EvalFunction(thread->ctx, m);
					} else {
						JS_FreeValue(thread->ctx,
							     JS_GetException(thread->ctx));
						JS_FreeValue(thread->ctx, m);
						ret = JS_Throw(thread->ctx, err);
					}
				} else {
					ret = JS_Throw(thread->ctx, err);
				}
			}
			ret = settle_module(thread, ret, name);
		}
		t_done = now_ms();
		t_after0 = t_done;

		if (module) {
			thread->js_modules++;
		}
		thread->js_scripts++;
		thread->js_bytes += (unsigned)txtlen;
		thread->js_compile_ms += (unsigned)(t_compiled - t_start);
		thread->js_run_ms += (unsigned)(t_done - t_compiled);
		/* the same two, per page, so the script bucket can be
		 * told apart from what else js_exec does (VitaSurf) */
		vitasurf_ms_js_compile += (unsigned)(t_compiled - t_start);
		vitasurf_ms_js_run += (unsigned)(t_done - t_compiled);

		/*
		 * Logged after a script big enough to move the runtime's
		 * memory, and not otherwise (VitaSurf): a line per script
		 * was 26 on a YouTube page.
		 */
		if (ahead && (txtlen > SCRIPT_LOG_BYTES ||
			      vita_verbose_requested())) {
			char deep[80];

			deep[0] = '\0';
			if (ahead_took.deep_funcs > 0)
				snprintf(deep, sizeof(deep), " with %u of its "
					 "functions",
					 ahead_took.deep_funcs);
			else if (ahead_took.deep_early)
				snprintf(deep, sizeof(deep), " before its "
					 "functions were");
			vita_log("qjs: script %u KB compiled by compile "
				 "thread %d in %u ms, begun %u ms after it "
				 "came, read here%s in %u ms after %u ms "
				 "waiting for it, ran in %u ms, runtime memory "
				 "now %u KB: %s",
				 (unsigned)(txtlen / 1024), ahead_took.worker,
				 ahead_took.worker_ms, ahead_took.queued_ms,
				 deep, ahead_took.read_ms,
				 ahead_took.waited_ms,
				 (unsigned)(t_done - t_compiled),
				 runtime_kb(thread->heap->rt), name);
			/* the memory only after one large enough to move it
			   (VitaSurf): with verbose logging every script the
			   threads compiled logged it, mallinfo's walk and a
			   thousand allocations each, 736 times and 2.9 s of
			   the probe alone over build 930's site test */
			if (txtlen > SCRIPT_LOG_BYTES)
				vita_log_memory("after a large script");
		} else if (txtlen > SCRIPT_LOG_BYTES || shared) {
			vita_log("qjs: script %u KB %s in %u ms, "
				 "ran in %u ms, runtime memory now %u KB: %s",
				 (unsigned)(txtlen / 1024),
				 shared ? "taken from an earlier compile" :
				 cached ? "read from cache" :
				 ahead_took.queued ? "compiled (the compile "
				 "thread had not begun it)" :
				 ahead_took.failed ? "compiled (the compile "
				 "thread could not)" :
				 ahead_took.raced ? "compiled (sooner than "
				 "the compile thread would have)" : "compiled",
				 (unsigned)(t_compiled - t_start),
				 (unsigned)(t_done - t_compiled),
				 runtime_kb(thread->heap->rt), name);
			/* not for each script of 8 KB taken from another
			   realm's compile */
			if (txtlen > SCRIPT_LOG_BYTES)
				vita_log_memory("after a large script");
		} else if (vita_verbose_requested()) {
			vita_log("qjs: script %u KB %s in %u ms, "
				 "ran in %u ms: %s",
				 (unsigned)(txtlen / 1024),
				 shared ? "taken from an earlier compile" :
				 cached ? "read from cache" : "compiled",
				 (unsigned)(t_compiled - t_start),
				 (unsigned)(t_done - t_compiled),
				 name);
		}
	}
	ok = !JS_IsException(ret);
	if (!ok) {
		qjs_report_exception_src(thread->ctx, name, src, txtlen);
	}
	{
		/*
		 * The tail, split (VitaSurf). Everything from the end of
		 * the run to the close of the script bucket lands here,
		 * and freeing the script's result is the one part of it
		 * that could plausibly cost anything.
		 */
		uint64_t f0 = now_ms(), f1;

		JS_FreeValue(thread->ctx, ret);
		f1 = now_ms();
		vitasurf_ms_js_free += (unsigned)(f1 - f0);
		vitasurf_ms_js_after += (unsigned)(f1 - t_after0);
	}
	thread->current_script = NULL;
	end_script(thread);
	free(src);
	return ok;
}

/*
 * The page moved (VitaSurf). NetSurf scrolls without telling script, so
 * nothing ever fired a scroll event: lazysizes, which unveils an image
 * when a scroll, resize or click makes it check, left Yamtrack's posters
 * as placeholders until something was clicked. vita/input calls this
 * when the scroll position has changed, at most every 100 ms while it
 * moves and once when it stops; the event goes to the document, where
 * document and window listeners both hear it. A NULL window means every
 * page, which is how the native harness drives it.
 */
void vita_js_scrolled(struct browser_window *bw);
void vita_js_scrolled(struct browser_window *bw)
{
	jsthread *t;

	for (t = all_threads; t != NULL; t = t->all_next) {
		if ((bw == NULL || t->win == bw) && !t->closed &&
		    t->script_depth == 0) {
			struct dom_document *doc = thread_document(t);

			if (doc != NULL) {
				static unsigned int fired;
				unsigned int before = img_src_sets;
				uint64_t t0 = now_ms();

				js_fire_event(t, "scroll", NULL,
					      (struct dom_node *)doc);
				fired++;
				/* what a scroll made the page do, when it did
				 * anything: a lazy loader setting sources */
				if (img_src_sets != before) {
					vita_log("scroll: event %u set %u image "
						 "sources, %u ms of script",
						 fired, img_src_sets - before,
						 (unsigned int)(now_ms() - t0));
				}
			}
		}
	}
}

/*
 * A page's load waits for its frames, as in a browser (VitaSurf): an
 * iframe in the page delays it until the frame's own load has fired.
 * NetSurf fires the page's load as its document is converted, before
 * layout has made the frames' windows at all, so an iframe with no
 * window yet counts as loading until the page has been laid out once;
 * after that one layout gave no window (past the frame cap, or with
 * nothing to load) never will get one, and does not hold the page.
 */
#define LOAD_WAIT_POLL_MS 50
#define LOAD_WAIT_MAX_MS 20000

/** Whether a frame window's page has fired its load event. */
/* a script page with no realm yet: whether its load has come
   (VitaSurf), or -1 for a page that is not one */
static int frame_unrealmed_loaded(struct hlcache_handle *h)
{
	html_content *htmlc;

	if (h == NULL || content_get_type(h) != CONTENT_HTML) {
		return -1;
	}
	htmlc = (html_content *)hlcache_handle_get_content(h);
	if (htmlc == NULL || htmlc->jsthread != NULL ||
	    !htmlc->enable_scripting || htmlc->aborted) {
		return -1;
	}
	return htmlc->load_fired ? 1 : 0;
}

static bool frame_loaded(struct browser_window *w)
{
	jsthread *t;
	int unrealmed;

	if (w->loading_content != NULL) {
		t = content_thread(w->loading_content);
		if (t == NULL) {
			return frame_unrealmed_loaded(w->loading_content) == 1;
		}
		return t->ready_state != NULL &&
			strcmp(t->ready_state, "complete") == 0;
	}
	t = content_thread(w->current_content);
	if (t == NULL &&
	    (unrealmed = frame_unrealmed_loaded(w->current_content)) >= 0) {
		return unrealmed == 1;
	}
	/* a page without script (sandboxed, or not HTML) is loaded once
	 * it is what the frame shows */
	return t == NULL || (t->ready_state != NULL &&
			     strcmp(t->ready_state, "complete") == 0);
}

struct frames_wait {
	jsthread *thread;
	bool laid_out;            /**< the page has had its first layout */
	bool pending;
};

static bool frame_pending_visit(struct dom_node *node, bool *stop, void *pw)
{
	struct frames_wait *wait = pw;
	struct browser_window *bw = wait->thread->win;
	int i;

	if (!node_in_document(node)) {
		return true;
	}
	for (i = 0; i < bw->iframe_count; i++) {
		if (bw->iframes[i] != NULL &&
		    bw->iframes[i]->frame_node == node) {
			if (!frame_loaded(bw->iframes[i])) {
				wait->pending = true;
				*stop = true;
			}
			return true;
		}
	}
	if (!wait->laid_out) {
		wait->pending = true;
		*stop = true;
	}
	return true;
}

/** Whether any iframe in the thread's page is still loading. */
static bool frames_pending(jsthread *thread)
{
	struct browser_window *bw = thread->win;
	struct frames_wait wait;

	if (bw == NULL || thread->htmlc == NULL) {
		return false;
	}
	wait.thread = thread;
	wait.pending = false;
	wait.laid_out = bw->current_content != NULL &&
		hlcache_handle_get_content(bw->current_content) ==
		(struct content *)thread->htmlc;
	html_frame_doc_each_iframe(thread->htmlc, frame_pending_visit, &wait);
	return wait.pending;
}

static void deferred_load_check(void *p)
{
	jsthread *thread = p;
	uint64_t waited;

	if (thread == NULL || thread->closed || !thread->load_deferred) {
		return;
	}
	/* a page frozen while another loads in its window hears its load
	 * when it thaws, as its timers do: its frames being closed for
	 * the next page is no reason to run its load handlers now */
	if (thread_frozen(thread, FROZEN_ASK)) {
		guit->misc->schedule(FROZEN_POLL_MS, deferred_load_check,
				     thread);
		return;
	}
	waited = now_ms() - thread->load_deferred_ms;
	if (frames_pending(thread) && waited < LOAD_WAIT_MAX_MS) {
		guit->misc->schedule(LOAD_WAIT_POLL_MS, deferred_load_check,
				     thread);
		return;
	}
	if (waited >= LOAD_WAIT_MAX_MS) {
		vita_log("qjs: a frame still loading after %u s; the page's "
			 "load fires anyway", LOAD_WAIT_MAX_MS / 1000);
	} else {
		vita_log("qjs: the page's frames have loaded (%u ms); its "
			 "load fires", (unsigned)waited);
	}
	thread->load_deferred = false;
	thread->load_releasing = true;
	next_event_safe = true;
	js_fire_event(thread, "load", thread->load_doc, NULL);
	next_event_safe = false;
	thread->load_releasing = false;
}

/*
 * What a page that sends its visitor's session inline says about this
 * browser (VitaSurf). Speedtest puts window.__CLIENT_CONFIG__ in the
 * page, with a userSession holding the visitor's provider and location
 * and whether access is allowed; on the Vita its provider panel never
 * filled and GO did nothing, with no error and no request. This says
 * only whether the session is there and what the flags are, never the
 * address, provider or place in it.
 */
static void log_inline_session(JSContext *ctx)
{
	JSValue global = JS_GetGlobalObject(ctx);
	JSValue cfg = JS_GetPropertyStr(ctx, global, "__CLIENT_CONFIG__");

	if (JS_IsObject(cfg)) {
		JSValue us = JS_GetPropertyStr(ctx, cfg, "userSession");

		if (JS_IsObject(us)) {
			JSValue allowed = JS_GetPropertyStr(ctx, us,
							    "accessAllowed");
			JSValue logged = JS_GetPropertyStr(ctx, us, "loggedIn");
			JSValue isp = JS_GetPropertyStr(ctx, us, "ispName");
			JSValue loc = JS_GetPropertyStr(ctx, us, "location");

			vita_log("qjs: the page's inline config has a visitor "
				 "session: access allowed %s, logged in %s, "
				 "provider %s, location %s",
				 JS_IsBool(allowed) ?
				 (JS_ToBool(ctx, allowed) ? "yes" : "no") :
				 "not said",
				 JS_IsBool(logged) ?
				 (JS_ToBool(ctx, logged) ? "yes" : "no") :
				 "not said",
				 JS_IsString(isp) ? "given" : "missing",
				 JS_IsObject(loc) ? "given" : "missing");
			JS_FreeValue(ctx, allowed);
			JS_FreeValue(ctx, logged);
			JS_FreeValue(ctx, isp);
			JS_FreeValue(ctx, loc);
		} else {
			vita_log("qjs: the page's inline config has no "
				 "visitor session");
		}
		JS_FreeValue(ctx, us);
	}
	JS_FreeValue(ctx, cfg);
	JS_FreeValue(ctx, global);
	/* a getter that threw says nothing to the page */
	if (JS_HasException(ctx)) {
		JS_FreeValue(ctx, JS_GetException(ctx));
	}
}

/*
 * catch_up is a realm made after the page's DOMContentLoaded or load
 * (VitaSurf): the prelude's own listeners hear the event, which no page
 * code can yet have heard, and nothing else happens again: no waiting
 * for frames, no report, and no load event for the iframe element.
 */
static bool fire_event(jsthread *thread, const char *type,
		       struct dom_document *doc, struct dom_node *target,
		       bool catch_up)
{
	struct dom_event *evt;
	dom_string *type_dom;
	bool success = false;

	if (thread == NULL || thread->closed) {
		return true;
	}
	if (target == NULL && strcmp(type, "load") == 0 &&
	    !thread->load_releasing && !catch_up) {
		if (thread->load_deferred) {
			return true;
		}
		if (frames_pending(thread) ||
		    thread_frozen(thread, FROZEN_ASK)) {
			thread->load_deferred = true;
			thread->load_deferred_ms = now_ms();
			thread->load_doc = doc;
			guit->misc->schedule(LOAD_WAIT_POLL_MS,
					     deferred_load_check, thread);
			return true;
		}
	}
	/* readyState moves with a readystatechange at the document, to
	 * "interactive" before the deferred scripts run (html.c fires it)
	 * and to "complete" just before load, as the HTML standard's "the
	 * end" has it (VitaSurf): it moved with DOMContentLoaded and load
	 * alone, and no readystatechange was ever sent, so a deferred
	 * script or module read "loading" */
	if (strcmp(type, "readystatechange") == 0) {
		thread->ready_state = thread->ready_state == NULL ||
				strcmp(thread->ready_state, "loading") == 0 ?
				"interactive" : "complete";
	} else if (strcmp(type, "DOMContentLoaded") == 0) {
		if (thread->ready_state == NULL ||
		    strcmp(thread->ready_state, "loading") == 0) {
			thread->ready_state = "interactive";
		}
	} else if (strcmp(type, "load") == 0) {
		if ((thread->ready_state == NULL ||
		     strcmp(thread->ready_state, "complete") != 0) &&
		    doc != NULL) {
			thread->ready_state = "complete";
			fire_event(thread, "readystatechange", doc,
				   (struct dom_node *) doc, catch_up);
		}
		thread->ready_state = "complete";
	}
	if (strcmp(type, "load") == 0 && !catch_up) {
		uint32_t lazy_n, lazy_ms;

		bc_index_flush();
		JS_GetLazyCompileStats(thread->heap->rt, &lazy_n, &lazy_ms);
		vita_log("qjs: load event, runtime memory %u KB; "
			 "%u scripts of %u KB compiled in %u ms, ran in %u ms"
			 ", %u of them, %u KB, taken from the runtime's "
			 "earlier compiles"
			 "; %u modules, %u import misses; %u functions "
			 "compiled when first called, in %u ms",
			 runtime_kb(thread->heap->rt),
			 thread->js_scripts, thread->js_bytes / 1024,
			 thread->js_compile_ms, thread->js_run_ms,
			 thread->js_shared, thread->js_shared_bytes / 1024,
			 thread->js_modules, thread->js_imports_missed,
			 (unsigned)(lazy_n - thread->lazy_count0),
			 (unsigned)(lazy_ms - thread->lazy_ms0));
		if (thread->ctx != NULL) {
			miss_quiet = true;
			log_inline_session(thread->ctx);
			miss_quiet = false;
		}
	}
	type_dom = to_dom_string(type);
	if (type_dom == NULL) {
		return true;
	}
	if (dom_event_create(&evt) != DOM_NO_ERR) {
		dom_string_unref(type_dom);
		return true;
	}
	dom_event_init(evt, type_dom, true, true);
	dom_string_unref(type_dom);

	if (target != NULL) {
		dom_event_target_dispatch_event(target, evt, &success);
	} else if (strcmp(type, "load") == 0 && thread->ctx != NULL) {
		/*
		 * The page's load is the window's (VitaSurf): its listeners
		 * hear it, with the document as the target, and the
		 * document's do not. It went to the document node, where
		 * window listeners used to live.
		 */
		JSContext *ctx = thread->ctx;
		JSValue global = JS_GetGlobalObject(ctx);
		JSValue ctor = JS_GetPropertyStr(ctx, global, "Event");
		JSValue name = JS_NewString(ctx, "load");
		JSValue obj = JS_IsFunction(ctx, ctor) ?
			JS_CallConstructor(ctx, ctor, 1, &name) : JS_UNDEFINED;
		struct js_dispatch d;
		int was = thread->window_phase;

		JS_FreeValue(ctx, name);
		JS_FreeValue(ctx, ctor);
		if (JS_IsObject(obj)) {
			JS_SetPropertyStr(ctx, obj, "target",
				JS_GetPropertyStr(ctx, global, "document"));
			d.evt = evt;
			d.obj = obj;
			d.next = thread->dispatches;
			thread->dispatches = &d;
			thread->window_phase = 2;
			run_window_listeners(thread, evt, 2);
			thread->window_phase = was;
			thread->dispatches = d.next;
		} else {
			JS_FreeValue(ctx, JS_GetException(ctx));
		}
		JS_FreeValue(ctx, obj);
		JS_FreeValue(ctx, global);
	} else if (doc != NULL) {
		/*
		 * Window-targetted events (load) go to the document node,
		 * where window and document listeners are registered. They
		 * went to the body and bubbled up, which gave the body's own
		 * listeners the window's load and every handler a target of
		 * BODY where a browser says the document; body.onload is the
		 * window's already.
		 */
		dom_event_target_dispatch_event(doc, evt, &success);
	}
	dom_event_unref(evt);
	/*
	 * A frame's window has loaded: its iframe element in the page
	 * around it gets a load event too, which is how that page learns
	 * the frame is ready (VitaSurf).
	 */
	if (target == NULL && strcmp(type, "load") == 0 && !catch_up) {
		struct browser_window *bw = thread->win;

		if (bw != NULL && bw->parent != NULL &&
		    bw->frame_node != NULL &&
		    frame_parent_thread(bw) != NULL &&
		    dom_event_create(&evt) == DOM_NO_ERR) {
			type_dom = to_dom_string("load");
			if (type_dom != NULL) {
				dom_event_init(evt, type_dom, false, false);
				dom_string_unref(type_dom);
				dom_event_target_dispatch_event(
					bw->frame_node, evt, &success);
			}
			dom_event_unref(evt);
		}
		/* the page around it may be waiting on this frame */
		if (bw != NULL && bw->parent != NULL) {
			jsthread *up = frame_parent_thread(bw);

			if (up != NULL && up->load_deferred) {
				guit->misc->schedule(0, deferred_load_check, up);
			}
		}
	}
	return true;
}

bool js_fire_event(jsthread *thread, const char *type,
		   struct dom_document *doc, struct dom_node *target)
{
	return fire_event(thread, type, doc, target, false);
}

/*
 * An element's box scrolled (VitaSurf): by a finger, the stick, a
 * scrollbar or script. CSSOM View has its element hear a scroll event in
 * the next rendering update, one for each element however often it moved,
 * not bubbling and not cancelable. NetSurf told no one, so a list that
 * mounts its rows as its box scrolls (Audiobookshelf's shelf, any virtual
 * scroller) showed empty placeholders below the first screen.
 */
void js_box_scrolled(jsthread *thread, struct dom_node *node)
{
	int i;

	if (thread == NULL || thread->closed || node == NULL) {
		return;
	}
	for (i = 0; i < thread->n_scroll_pending; i++) {
		if (thread->scroll_pending[i] == node) {
			return;
		}
	}
	if (thread->n_scroll_pending <
	    (int)(sizeof(thread->scroll_pending) /
		  sizeof(thread->scroll_pending[0]))) {
		thread->scroll_pending[thread->n_scroll_pending++] =
				dom_node_ref(node);
	}
	if (!thread->scroll_scheduled) {
		thread->scroll_scheduled = true;
		guit->misc->schedule(16, scroll_events_cb, thread);
	}
}

static void scroll_events_cb(void *p)
{
	jsthread *thread = p;
	struct dom_node *nodes[32];
	int n, i;

	thread->scroll_scheduled = false;
	if (thread->closed) {
		return;
	}
	/* a frozen page hears it once it thaws */
	if (thread_frozen(thread, FROZEN_ASK)) {
		thread->scroll_scheduled = true;
		guit->misc->schedule(250, scroll_events_cb, thread);
		return;
	}
	n = thread->n_scroll_pending;
	memcpy(nodes, thread->scroll_pending, n * sizeof(nodes[0]));
	thread->n_scroll_pending = 0;
	for (i = 0; i < n; i++) {
		struct dom_event *evt;
		dom_string *type_dom = to_dom_string("scroll");
		bool success = false;

		if (type_dom != NULL && !thread->closed &&
		    dom_event_create(&evt) == DOM_NO_ERR) {
			dom_event_init(evt, type_dom, false, false);
			dom_event_target_dispatch_event(nodes[i], evt,
							&success);
			dom_event_unref(evt);
		}
		if (type_dom != NULL) {
			dom_string_unref(type_dom);
		}
		dom_node_unref(nodes[i]);
	}
}

/*
 * A CSS transition or animation started on an element (VitaSurf): the
 * restyle that started it may be inside a script's geometry read, so it
 * waits for a task of its own, and the prelude sends the events
 * (__vitaCssMotion): transitionrun, transitionstart and transitionend, or
 * animationstart, animationiteration and animationend, each on time.
 */
static void motion_events_cb(void *p);

void js_css_motion(jsthread *thread, struct dom_node *node,
		   const char *name, int duration, int delay, int iterations)
{
	struct css_motion *m;

	if (thread == NULL || thread->closed || node == NULL || name == NULL) {
		return;
	}
	if (thread->n_motion_pending >=
	    (int)(sizeof(thread->motion_pending) /
		  sizeof(thread->motion_pending[0]))) {
		return;
	}
	/* a cancel (a duration under 0) matters only once a transition ran */
	if (duration < 0 && !thread->motion_seen)
		return;
	if (duration >= 0 && iterations == 0)
		thread->motion_seen = true;
	m = &thread->motion_pending[thread->n_motion_pending++];
	m->node = dom_node_ref(node);
	snprintf(m->name, sizeof(m->name), "%s", name);
	m->duration = duration;
	m->delay = delay;
	m->iterations = iterations;
	if (!thread->motion_scheduled) {
		thread->motion_scheduled = true;
		guit->misc->schedule(0, motion_events_cb, thread);
	}
}

static void motion_events_cb(void *p)
{
	jsthread *thread = p;
	struct css_motion list[32];
	JSValue fn;
	int n, i;

	thread->motion_scheduled = false;
	if (thread->closed) {
		return;
	}
	if (thread_frozen(thread, FROZEN_ASK)) {
		thread->motion_scheduled = true;
		guit->misc->schedule(250, motion_events_cb, thread);
		return;
	}
	n = thread->n_motion_pending;
	memcpy(list, thread->motion_pending, n * sizeof(list[0]));
	thread->n_motion_pending = 0;
	begin_script(thread, SCRIPT_TIMER);
	fn = natives_get(thread->ctx, "__vitaCssMotion");
	for (i = 0; i < n; i++) {
		if (JS_IsFunction(thread->ctx, fn) && !thread->closed) {
			JSValue argv[5], r;

			argv[0] = wrap_node(thread->ctx, list[i].node);
			argv[1] = JS_NewString(thread->ctx, list[i].name);
			argv[2] = JS_NewInt32(thread->ctx, list[i].duration);
			argv[3] = JS_NewInt32(thread->ctx, list[i].delay);
			argv[4] = JS_NewInt32(thread->ctx, list[i].iterations);
			r = JS_Call(thread->ctx, fn, JS_UNDEFINED, 5, argv);
			if (JS_IsException(r)) {
				qjs_report_exception(thread->ctx);
			}
			JS_FreeValue(thread->ctx, r);
			JS_FreeValue(thread->ctx, argv[0]);
			JS_FreeValue(thread->ctx, argv[1]);
		}
		dom_node_unref(list[i].node);
	}
	JS_FreeValue(thread->ctx, fn);
	end_script(thread);
}

/*
 * The document's viewport changed size in CSS pixels (VitaSurf): the
 * window hears resize from a task, once for any number of changes before
 * it runs, as CSSOM View's resize steps fire it once a rendering update;
 * the prelude dispatches it (__vitaWindowResized) and MediaQueryLists
 * are evaluated after it. NetSurf had never sent it.
 */
void js_viewport_resized(jsthread *thread)
{
	if (thread == NULL || thread->closed || thread->resize_scheduled) {
		return;
	}
	thread->resize_scheduled = true;
	guit->misc->schedule(16, resize_event_cb, thread);
}

static void resize_event_cb(void *p)
{
	jsthread *thread = p;
	JSValue fn, r;

	thread->resize_scheduled = false;
	if (thread->closed) {
		return;
	}
	if (thread_frozen(thread, FROZEN_ASK)) {
		thread->resize_scheduled = true;
		guit->misc->schedule(250, resize_event_cb, thread);
		return;
	}
	begin_script(thread, SCRIPT_TIMER);
	fn = natives_get(thread->ctx, "__vitaWindowResized");
	if (JS_IsFunction(thread->ctx, fn)) {
		r = JS_Call(thread->ctx, fn, JS_UNDEFINED, 0, NULL);
		if (JS_IsException(r)) {
			qjs_report_exception(thread->ctx);
		}
		JS_FreeValue(thread->ctx, r);
	}
	JS_FreeValue(thread->ctx, fn);
	end_script(thread);
}

bool js_dom_event_add_listener(jsthread *thread,
			       struct dom_document *document,
			       struct dom_node *node,
			       struct dom_string *event_type_dom,
			       void *js_funcval)
{
	/*
	 * This entry point is used by the Duktape bindings' inline handler
	 * registration (onclick attributes and the like). The QuickJS
	 * bindings register listeners through addEventListener instead, and
	 * inline on* attributes are not wired up, so there is nothing to do.
	 */
	(void)thread;
	(void)document;
	(void)node;
	(void)event_type_dom;
	(void)js_funcval;
	return false;
}

/*
 * Register inline handlers (onclick="..." and the like) on a freshly
 * inserted element: each on* attribute is the prelude's event handler of
 * that name.
 */
void js_handle_new_element(jsthread *thread, struct dom_element *node)
{
	struct dom_namednodemap *attrs = NULL;
	uint32_t n = 0, i;
	bool has = false;
	JSContext *ctx;

	if (thread == NULL || thread->closed || node == NULL) {
		return;
	}
	{
		dom_html_element_type tt;

		if (dom_html_element_get_tag_type(node, &tt) == DOM_NO_ERR &&
		    (tt == DOM_HTML_ELEMENT_TYPE_VIDEO ||
		     tt == DOM_HTML_ELEMENT_TYPE_AUDIO ||
		     tt == DOM_HTML_ELEMENT_TYPE_SOURCE)) {
			media_note_new(thread, (struct dom_node *)node);
		}
	}
	/* called for every inserted element, so leave quickly when nothing to do */
	if (dom_node_has_attributes(node, &has) != DOM_NO_ERR || !has) {
		return;
	}
	if (dom_node_get_attributes(node, &attrs) != DOM_NO_ERR || attrs == NULL) {
		return;
	}
	ctx = thread->ctx;
	dom_namednodemap_get_length(attrs, &n);
	for (i = 0; i < n; i++) {
		struct dom_node *attr = NULL;
		dom_string *name = NULL, *value = NULL;
		const char *aname;

		if (dom_namednodemap_item(attrs, i, &attr) != DOM_NO_ERR ||
		    attr == NULL) {
			continue;
		}
		dom_attr_get_name(attr, &name);
		aname = name != NULL ? dom_string_data(name) : NULL;
		if (aname != NULL && aname[0] == 'o' && aname[1] == 'n' &&
		    aname[2] != 0) {
			dom_attr_get_value(attr, &value);
			if (value != NULL) {
				/* the prelude's, compiled when it is first
				 * wanted (handlerAttr in prelude.js) */
				JSValue fn = natives_get(ctx,
						"__vitaHandlerAttr"), args[3], r;

				args[0] = wrap_node(ctx,
						(struct dom_node *)node);
				args[1] = JS_NewString(ctx, aname);
				args[2] = JS_NewStringLen(ctx,
						dom_string_data(value),
						dom_string_byte_length(value));
				if (JS_IsFunction(ctx, fn) &&
				    JS_IsObject(args[0])) {
					r = JS_Call(ctx, fn, JS_UNDEFINED, 3,
						    args);
					if (JS_IsException(r)) {
						qjs_report_exception(ctx);
					}
					JS_FreeValue(ctx, r);
				}
				JS_FreeValue(ctx, args[0]);
				JS_FreeValue(ctx, args[1]);
				JS_FreeValue(ctx, args[2]);
				JS_FreeValue(ctx, fn);
				dom_string_unref(value);
			}
		}
		if (name != NULL) dom_string_unref(name);
		dom_node_unref(attr);
	}
	dom_namednodemap_unref(attrs);
}

void js_event_cleanup(jsthread *thread, struct dom_event *evt)
{
	/* the dispatch is over: its object goes (VitaSurf) */
	if (thread != NULL && !thread->closed && thread->ctx != NULL) {
		native_event_drop(thread, evt);
	}
}

/*
 * Call a prelude function with nodes and numbers, from the user's input;
 * true when it returned true (VitaSurf).
 */
static bool js_call_input_hook(jsthread *thread, const char *name,
			       struct dom_node *a, struct dom_node *b,
			       int x, int y, int argc)
{
	JSContext *ctx;
	JSValue global, fn, args[4], r;
	bool took = false;
	int i;

	if (thread == NULL || thread->closed || thread->ctx == NULL ||
	    a == NULL) {
		return false;
	}
	ctx = thread->ctx;
	begin_script(thread, SCRIPT_EVENT);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, name);
	if (JS_IsFunction(ctx, fn)) {
		args[0] = wrap_node(ctx, a);
		args[1] = b != NULL ? wrap_node(ctx, b) : JS_NULL;
		args[2] = JS_NewInt32(ctx, x);
		args[3] = JS_NewInt32(ctx, y);
		r = JS_Call(ctx, fn, global, argc, args);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		} else {
			took = JS_ToBool(ctx, r) > 0;
		}
		JS_FreeValue(ctx, r);
		for (i = 0; i < 4; i++) {
			JS_FreeValue(ctx, args[i]);
		}
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	end_script(thread);
	return took;
}

/* exported interface documented in js.h (VitaSurf) */
bool js_submit(jsthread *thread, struct dom_node *form,
	       struct dom_node *submitter, int x, int y)
{
	return js_call_input_hook(thread, "__vitaSubmit", form, submitter,
				  x, y, 4);
}

/* exported interface documented in js.h (VitaSurf) */
bool js_implicit_submit(jsthread *thread, struct dom_node *form)
{
	return js_call_input_hook(thread, "__vitaImplicitSubmit", form, NULL,
				  0, 0, 1);
}

/* exported interface documented in js.h (VitaSurf) */
/*
 * A page with no realm has loaded (VitaSurf). Its iframe element in the
 * page around it gets the load event that a page with a realm sends
 * from its own load (js_fire_event), and that page, if its load waits
 * on its frames, looks again.
 */
void js_loaded_without_realm(struct html_content *htmlc)
{
	jsthread *t;

	if (htmlc == NULL) {
		return;
	}
	for (t = all_threads; t != NULL; t = t->all_next) {
		struct browser_window *bw = t->win;
		int i;

		if (t->closed || t->is_worker || t->ctx == NULL || bw == NULL) {
			continue;
		}
		for (i = 0; i < bw->iframe_count; i++) {
			struct browser_window *f = bw->iframes[i];
			struct dom_event *evt;
			dom_string *type_dom;
			bool success = false;

			if (f == NULL || f->frame_node == NULL ||
			    (hlcache_handle_get_content(f->current_content) !=
			     (struct content *)htmlc &&
			     hlcache_handle_get_content(f->loading_content) !=
			     (struct content *)htmlc) ||
			    frame_parent_thread(f) != t) {
				continue;
			}
			if (dom_event_create(&evt) == DOM_NO_ERR) {
				type_dom = to_dom_string("load");
				if (type_dom != NULL) {
					dom_event_init(evt, type_dom, false,
						       false);
					dom_string_unref(type_dom);
					dom_event_target_dispatch_event(
						f->frame_node, evt, &success);
				}
				dom_event_unref(evt);
			}
			if (t->load_deferred) {
				guit->misc->schedule(0, deferred_load_check, t);
			}
			return;
		}
	}
}

void js_fragment_navigated(jsthread *thread, const char *href)
{
	JSContext *ctx;
	JSValue global, fn, arg, r;

	if (thread == NULL || thread->closed || thread->ctx == NULL ||
	    href == NULL) {
		return;
	}
	ctx = thread->ctx;
	begin_script(thread, SCRIPT_EVENT);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaFragmentNavigated");
	if (JS_IsFunction(ctx, fn)) {
		arg = JS_NewString(ctx, shown_url(href));
		r = JS_Call(ctx, fn, global, 1, &arg);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, r);
		JS_FreeValue(ctx, arg);
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	end_script(thread);
}

/* exported interface documented in js.h (VitaSurf) */
void js_activate(jsthread *thread, struct dom_node *target, int x, int y)
{
	JSContext *ctx;
	JSValue global, fn, args[3], r;
	int i;

	if (thread == NULL || thread->closed || thread->ctx == NULL ||
	    target == NULL) {
		return;
	}
	ctx = thread->ctx;
	begin_script(thread, SCRIPT_EVENT);
	global = JS_GetGlobalObject(ctx);
	fn = natives_get(ctx, "__vitaActivate");
	if (JS_IsFunction(ctx, fn)) {
		args[0] = wrap_node(ctx, target);
		args[1] = JS_NewInt32(ctx, x);
		args[2] = JS_NewInt32(ctx, y);
		r = JS_Call(ctx, fn, global, 3, args);
		if (JS_IsException(r)) {
			qjs_report_exception(ctx);
		}
		JS_FreeValue(ctx, r);
		for (i = 0; i < 3; i++) {
			JS_FreeValue(ctx, args[i]);
		}
	}
	JS_FreeValue(ctx, fn);
	JS_FreeValue(ctx, global);
	end_script(thread);
}
