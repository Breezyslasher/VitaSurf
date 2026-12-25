/*
 * An element's variables outlive the sheet that declared them (VitaSurf): a
 * script replaces a sheet, and until the elements it styled are styled again
 * they go on with what it gave them. They pointed into the sheet, and an
 * animation's frame in between read freed memory (twitch.tv).
 *
 * It asks libcss's own functions, so it is built against its source tree.
 * Run by vars-lifetime-test.sh, with freed memory written over.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libcss/libcss.h>

#include "stylesheet.h"
#include "select/custom.h"

static int bad;

static void check(const char *name, int ok)
{
	printf("variables: %s %s\n", ok ? "PASS" : "FAIL", name);
	bad |= !ok;
}

static css_error resolve(void *pw, const char *base, lwc_string *rel,
		lwc_string **abs)
{
	(void) pw;
	(void) base;
	*abs = lwc_string_ref(rel);
	return CSS_OK;
}

static css_stylesheet *sheet_of(const char *text)
{
	css_stylesheet_params p;
	css_stylesheet *s = NULL;

	memset(&p, 0, sizeof(p));
	p.params_version = CSS_STYLESHEET_PARAMS_VERSION_1;
	p.level = CSS_LEVEL_21;
	p.charset = "UTF-8";
	p.url = "";
	p.resolve = resolve;
	css_stylesheet_create(&p, &s);
	css_stylesheet_append_data(s, (const uint8_t *) text, strlen(text));
	css_stylesheet_data_done(s);
	return s;
}

static int says(const css_custom_entry *e, unsigned at, const char *what)
{
	return e != NULL && at < e->n_tokens && e->tokens[at].idata != NULL &&
		lwc_string_length(e->tokens[at].idata) == strlen(what) &&
		memcmp(lwc_string_data(e->tokens[at].idata), what,
			strlen(what)) == 0;
}

int main(void)
{
	css_stylesheet *a = sheet_of(".p { --edge: some-colour other; }");
	css_stylesheet *b = sheet_of(".p { --edge: third; }");
	const css_rule_selector *ra = (const css_rule_selector *) a->rule_list;
	const css_rule_selector *rb = (const css_rule_selector *) b->rule_list;
	css_custom_map *map = NULL, *child;
	const css_custom_entry *e;
	lwc_string *name;
	uintptr_t key;

	name = lwc_string_ref(ra->deferred[0].custom);
	css__custom_map_set(&map, name, ra->deferred[0].tokens,
			ra->deferred[0].n_tokens, 1, 0, false, false, false);
	child = css__custom_map_ref(map);
	key = css__custom_map_get(map, name)->key;
	css_stylesheet_destroy(a);

	e = css__custom_map_get(child, name);
	check("read after their sheet has gone", says(e, 0, "some-colour") &&
			says(e, 2, "other"));

	/* another's in the place of it, by which a compiled value is known */
	css__custom_map_unref(child);
	css__custom_map_set(&map, name, rb->deferred[0].tokens,
			rb->deferred[0].n_tokens, 1, 0, false, false, false);
	e = css__custom_map_get(map, name);
	check("another sheet's in their place", says(e, 0, "third"));
	check("told from the first", e->key != key && e->key != 0);
	css_stylesheet_destroy(b);
	check("and read after its sheet", says(css__custom_map_get(map, name),
			0, "third"));
	css__custom_map_unref(map);
	lwc_string_unref(name);

	return bad;
}
