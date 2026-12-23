/*
 * VitaSurf - NetSurf for the PS Vita
 *
 * This file is part of VitaSurf, licensed under the GNU GPL version 2.
 */

/**
 * \file
 * XML documents for script: DOMParser's and XMLHttpRequest's.
 *
 * Expat reads the text and this makes libdom's nodes of what it reports. The
 * namespaces are worked out here, as expat's own do not report the xmlns
 * attributes, which the DOM keeps.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dom/dom.h>
#include <expat.h>

#include "xmldoc.h"

/** deepest nesting: the DOM is walked by recursion in places */
#define DEPTH_MAX 512
/** most nodes one document is made of */
#define NODES_MAX 200000
/** most text one document holds, its entities put in: a few hundred bytes
 * of them can stand for gigabytes */
#define TEXT_MAX_BYTES (16u << 20)

static const char html_ns[] = "http://www.w3.org/1999/xhtml";
static const char xml_ns[] = "http://www.w3.org/XML/1998/namespace";
static const char xmlns_ns[] = "http://www.w3.org/2000/xmlns/";

/** a prefix in scope, and the namespace it stands for */
struct scope {
	char *prefix;		/**< "" for the default namespace */
	dom_string *ns;		/**< "" where it was taken back */
	int depth;		/**< of the element that has it */
};

struct build {
	XML_Parser parser;
	struct dom_document *doc;
	struct dom_node *at;	/**< where the next node goes; a reference */
	int depth;
	unsigned int nodes;
	size_t text_total;
	struct scope *scopes;
	unsigned int nscopes, scopes_size;
	char *text;		/**< text not yet made a node */
	size_t text_len, text_size;
	bool cdata;
	bool failed;		/**< no memory, or past a cap above */
	char error[200];	/**< an error of ours, not of expat's */
	struct vita_doc_info *info;
};

static dom_string *str_of(const char *s, size_t n)
{
	dom_string *d = NULL;

	if (dom_string_create((const uint8_t *)s, n, &d) != DOM_NO_ERR) {
		return NULL;
	}
	return d;
}

static dom_string *str(const char *s)
{
	return str_of(s, strlen(s));
}

/* ---- what a document is ---- */

static dom_string *info_key(void)
{
	static dom_string *key;

	if (key == NULL) {
		key = str("vitasurf-doc-info");
	}
	return key;
}

static void info_gone(dom_node_operation op, dom_string *key, void *data,
		      struct dom_node *src, struct dom_node *dst)
{
	(void)key;
	(void)src;
	(void)dst;
	if (op == DOM_NODE_DELETED) {
		free(data);
	}
}

const struct vita_doc_info *vita_doc_info(struct dom_document *doc)
{
	void *data = NULL;

	if (doc == NULL || info_key() == NULL ||
	    dom_node_get_user_data(doc, info_key(), &data) != DOM_NO_ERR) {
		return NULL;
	}
	return data;
}

bool vita_doc_set_info(struct dom_document *doc, enum vita_doc_type type,
		       bool parsed)
{
	struct vita_doc_info *info;
	void *was = NULL;

	if (doc == NULL || info_key() == NULL) {
		return false;
	}
	if (dom_node_get_user_data(doc, info_key(), &was) != DOM_NO_ERR) {
		was = NULL;
	}
	info = was;
	if (info == NULL) {
		info = calloc(1, sizeof(*info));
		if (info == NULL) {
			return false;
		}
		if (dom_node_set_user_data(doc, info_key(), info, info_gone,
					   &was) != DOM_NO_ERR) {
			free(info);
			return false;
		}
	}
	info->type = type;
	info->parsed = parsed;
	return true;
}

/* ---- building ---- */

static void stop(struct build *b, const char *why)
{
	if (b->error[0] == '\0') {
		snprintf(b->error, sizeof(b->error), "%.*s",
			 (int)sizeof(b->error) - 1, why);
	}
	XML_StopParser(b->parser, XML_FALSE);
}

static void no_memory(struct build *b)
{
	b->failed = true;
	XML_StopParser(b->parser, XML_FALSE);
}

/** Put a node where the parser is, and give up its reference. */
static bool put(struct build *b, struct dom_node *n)
{
	struct dom_node *ref = NULL;
	bool ok;

	if (n == NULL) {
		no_memory(b);
		return false;
	}
	ok = dom_node_append_child(b->at, n, &ref) == DOM_NO_ERR;
	if (ref != NULL) {
		dom_node_unref(ref);
	}
	dom_node_unref(n);
	if (++b->nodes > NODES_MAX) {
		stop(b, "Too many nodes");
		return false;
	}
	return ok;
}

/** Make a node of the text there is. */
static void text_end(struct build *b, bool cdata)
{
	struct dom_node *n = NULL;
	dom_string *d;

	if (b->text_len == 0 && !cdata) {
		return;
	}
	d = str_of(b->text != NULL ? b->text : "", b->text_len);
	b->text_len = 0;
	if (d == NULL) {
		no_memory(b);
		return;
	}
	/* outside the root element there is only white space, which is not
	 * in the DOM */
	if (b->depth > 0) {
		if (cdata) {
			dom_document_create_cdata_section(b->doc, d,
				(struct dom_cdata_section **)&n);
		} else {
			dom_document_create_text_node(b->doc, d,
				(struct dom_text **)&n);
		}
		put(b, n);
	}
	dom_string_unref(d);
}

static void XMLCALL on_text(void *pw, const XML_Char *s, int len)
{
	struct build *b = pw;
	size_t want = b->text_len + (size_t)len;

	b->text_total += (size_t)len;
	if (b->text_total > TEXT_MAX_BYTES) {
		stop(b, "Too much text");
		return;
	}
	if (want > b->text_size) {
		size_t size = b->text_size == 0 ? 256 : b->text_size;
		char *p;

		while (size < want) {
			size *= 2;
		}
		p = realloc(b->text, size);
		if (p == NULL) {
			no_memory(b);
			return;
		}
		b->text = p;
		b->text_size = size;
	}
	memcpy(b->text + b->text_len, s, (size_t)len);
	b->text_len = want;
}

/** The namespace a prefix stands for here, or NULL; not a reference. */
static dom_string *scope_find(struct build *b, const char *prefix, size_t len)
{
	unsigned int i;

	for (i = b->nscopes; i-- > 0;) {
		if (strncmp(b->scopes[i].prefix, prefix, len) == 0 &&
		    b->scopes[i].prefix[len] == '\0') {
			return b->scopes[i].ns;
		}
	}
	return NULL;
}

static bool scope_add(struct build *b, const char *prefix, const char *ns,
		      int depth)
{
	struct scope *s;

	if (b->nscopes == b->scopes_size) {
		unsigned int n = b->scopes_size == 0 ? 16 : b->scopes_size * 2;

		s = realloc(b->scopes, n * sizeof(*s));
		if (s == NULL) {
			return false;
		}
		b->scopes = s;
		b->scopes_size = n;
	}
	s = &b->scopes[b->nscopes];
	s->prefix = strdup(prefix);
	s->ns = str(ns);
	s->depth = depth;
	if (s->prefix == NULL || s->ns == NULL) {
		free(s->prefix);
		if (s->ns != NULL) {
			dom_string_unref(s->ns);
		}
		return false;
	}
	b->nscopes++;
	return true;
}

static void scopes_leave(struct build *b, int depth)
{
	while (b->nscopes > 0 && b->scopes[b->nscopes - 1].depth >= depth) {
		b->nscopes--;
		free(b->scopes[b->nscopes].prefix);
		dom_string_unref(b->scopes[b->nscopes].ns);
	}
}

/** Say that a prefix stands for nothing, as Chrome says it. */
static void unbound(struct build *b, const char *what, const char *name)
{
	char why[160];

	snprintf(why, sizeof(why), "%s %.100s prefix is unbound", what, name);
	stop(b, why);
}

static bool attr_set(struct build *b, struct dom_element *el,
		     const char *name, const char *value)
{
	const char *colon = strchr(name, ':');
	dom_string *n = str(name), *v = str(value), *ns = NULL;
	bool ok = false;

	if (n == NULL || v == NULL) {
		goto out;
	}
	if (strcmp(name, "xmlns") == 0 || strncmp(name, "xmlns:", 6) == 0) {
		ns = str(xmlns_ns);
	} else if (strncmp(name, "xml:", 4) == 0) {
		ns = str(xml_ns);
	} else if (colon != NULL) {
		ns = scope_find(b, name, (size_t)(colon - name));
		if (ns == NULL || dom_string_byte_length(ns) == 0) {
			unbound(b, "Attribute", name);
			ok = true;
			ns = NULL;
			goto out;
		}
		dom_string_ref(ns);
	} else {
		ok = dom_element_set_attribute(el, n, v) == DOM_NO_ERR;
		goto out;
	}
	ok = ns != NULL &&
		dom_element_set_attribute_ns(el, ns, n, v) == DOM_NO_ERR;
out:
	if (ns != NULL) {
		dom_string_unref(ns);
	}
	if (n != NULL) {
		dom_string_unref(n);
	}
	if (v != NULL) {
		dom_string_unref(v);
	}
	return ok;
}

static void XMLCALL on_start(void *pw, const XML_Char *name,
			     const XML_Char **atts)
{
	struct build *b = pw;
	struct dom_element *el = NULL;
	const char *colon = strchr(name, ':');
	dom_string *ns, *qname, *none = NULL;
	int i;

	text_end(b, false);
	if (b->failed || b->error[0] != '\0') {
		return;
	}
	if (b->depth >= DEPTH_MAX) {
		stop(b, "Elements are nested too deeply");
		return;
	}
	for (i = 0; atts[i] != NULL; i += 2) {
		const char *p;

		if (strcmp(atts[i], "xmlns") == 0) {
			p = "";
		} else if (strncmp(atts[i], "xmlns:", 6) == 0) {
			p = atts[i] + 6;
		} else {
			continue;
		}
		b->text_total += strlen(atts[i + 1]);
		if (!scope_add(b, p, atts[i + 1], b->depth + 1)) {
			no_memory(b);
			return;
		}
	}
	if (strncmp(name, "xml:", 4) == 0) {
		ns = none = str(xml_ns);
	} else {
		ns = scope_find(b, colon != NULL ? name : "",
				colon != NULL ? (size_t)(colon - name) : 0);
		if (ns == NULL) {
			ns = none = str("");
		}
	}
	if (colon != NULL && ns != NULL && dom_string_byte_length(ns) == 0) {
		unbound(b, "Element", name);
		if (none != NULL) {
			dom_string_unref(none);
		}
		return;
	}
	qname = str(name);
	if (ns != NULL && qname != NULL) {
		dom_document_create_element_ns(b->doc, ns, qname, &el);
	}
	if (qname != NULL) {
		dom_string_unref(qname);
	}
	if (none != NULL) {
		dom_string_unref(none);
	}
	if (el == NULL) {
		no_memory(b);
		return;
	}
	for (i = 0; atts[i] != NULL; i += 2) {
		b->text_total += strlen(atts[i + 1]);
		if (!attr_set(b, el, atts[i], atts[i + 1])) {
			no_memory(b);
		}
		if (b->failed || b->error[0] != '\0') {
			dom_node_unref(el);
			return;
		}
	}
	if (b->text_total > TEXT_MAX_BYTES) {
		stop(b, "Too much text");
	}
	dom_node_ref(el);
	if (!put(b, (struct dom_node *)el) || b->error[0] != '\0') {
		dom_node_unref(el);
		return;
	}
	dom_node_unref(b->at);
	b->at = (struct dom_node *)el;
	b->depth++;
}

static void XMLCALL on_end(void *pw, const XML_Char *name)
{
	struct build *b = pw;
	struct dom_node *up = NULL;

	(void)name;
	text_end(b, false);
	scopes_leave(b, b->depth);
	if (b->depth > 0 &&
	    dom_node_get_parent_node(b->at, &up) == DOM_NO_ERR && up != NULL) {
		dom_node_unref(b->at);
		b->at = up;
		b->depth--;
	}
}

static void XMLCALL on_comment(void *pw, const XML_Char *s)
{
	struct build *b = pw;
	struct dom_node *n = NULL;
	dom_string *d;

	text_end(b, false);
	d = str(s);
	if (d != NULL) {
		dom_document_create_comment(b->doc, d,
					    (struct dom_comment **)&n);
		dom_string_unref(d);
	}
	put(b, n);
}

static void XMLCALL on_pi(void *pw, const XML_Char *target,
			  const XML_Char *data)
{
	struct build *b = pw;
	struct dom_node *n = NULL;
	dom_string *t, *d;

	text_end(b, false);
	t = str(target);
	d = str(data);
	if (t != NULL && d != NULL) {
		dom_document_create_processing_instruction(b->doc, t, d,
			(struct dom_processing_instruction **)&n);
	}
	if (t != NULL) {
		dom_string_unref(t);
	}
	if (d != NULL) {
		dom_string_unref(d);
	}
	put(b, n);
}

static void XMLCALL on_cdata_start(void *pw)
{
	struct build *b = pw;

	text_end(b, false);
	b->cdata = true;
}

static void XMLCALL on_cdata_end(void *pw)
{
	struct build *b = pw;

	text_end(b, true);
	b->cdata = false;
}

static void XMLCALL on_doctype(void *pw, const XML_Char *name,
			       const XML_Char *sys, const XML_Char *pub,
			       int internal)
{
	struct build *b = pw;
	struct dom_document_type *dt = NULL;

	(void)internal;
	if (dom_implementation_create_document_type(name,
			pub != NULL ? pub : "", sys != NULL ? sys : "",
			&dt) == DOM_NO_ERR && dt != NULL) {
		put(b, (struct dom_node *)dt);
	}
}

static void XMLCALL on_decl(void *pw, const XML_Char *version,
			    const XML_Char *encoding, int standalone)
{
	struct build *b = pw;

	/* a text declaration, in an entity, has no version */
	if (version == NULL || b->info == NULL) {
		return;
	}
	snprintf(b->info->decl, sizeof(b->info->decl),
		 "<?xml version=\"1.0\"%s%.40s%s%s?>",
		 encoding != NULL ? " encoding=\"" : "",
		 encoding != NULL ? encoding : "",
		 encoding != NULL ? "\"" : "",
		 standalone < 0 ? "" : standalone > 0 ?
		 " standalone=\"yes\"" : " standalone=\"no\"");
}

/* A name whose declaration would be in a DTD that is not read, as no
 * browser reads one. Of those, XHTML's are known. */
static void XMLCALL on_skipped(void *pw, const XML_Char *name, int param)
{
	static const struct {
		const char *name, *is;
	} known[] = {
		{ "nbsp", "\302\240" }, { "copy", "\302\251" },
		{ "reg", "\302\256" }, { "laquo", "\302\253" },
		{ "raquo", "\302\273" }, { "middot", "\302\267" },
		{ "times", "\303\227" }, { "eacute", "\303\251" },
		{ "egrave", "\303\250" }, { "agrave", "\303\240" },
		{ "ccedil", "\303\247" }, { "ouml", "\303\266" },
		{ "uuml", "\303\274" }, { "auml", "\303\244" },
		{ "szlig", "\303\237" }, { "shy", "\302\255" },
		{ "deg", "\302\260" }, { "sect", "\302\247" },
		{ "ndash", "\342\200\223" }, { "mdash", "\342\200\224" },
		{ "lsquo", "\342\200\230" }, { "rsquo", "\342\200\231" },
		{ "ldquo", "\342\200\234" }, { "rdquo", "\342\200\235" },
		{ "bull", "\342\200\242" }, { "hellip", "\342\200\246" },
		{ "trade", "\342\204\242" }, { "euro", "\342\202\254" },
	};
	struct build *b = pw;
	char why[120];
	unsigned int i;

	if (param) {
		return;
	}
	for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
		if (strcmp(known[i].name, name) == 0) {
			on_text(pw, known[i].is, (int)strlen(known[i].is));
			return;
		}
	}
	snprintf(why, sizeof(why), "Unexpected entity: %.80s", name);
	stop(b, why);
}

/* ---- the error, as browsers put it in the document ---- */

static struct dom_element *html_el(struct dom_document *doc, const char *name,
				   const char *text, const char *style)
{
	struct dom_element *el = NULL;
	struct dom_node *t = NULL, *ref = NULL;
	dom_string *ns = str(html_ns), *q = str(name), *d;

	if (ns != NULL && q != NULL) {
		dom_document_create_element_ns(doc, ns, q, &el);
	}
	if (ns != NULL) {
		dom_string_unref(ns);
	}
	if (q != NULL) {
		dom_string_unref(q);
	}
	if (el != NULL && text != NULL && (d = str(text)) != NULL) {
		dom_document_create_text_node(doc, d, (struct dom_text **)&t);
		dom_string_unref(d);
		if (t != NULL) {
			dom_node_append_child(el, t, &ref);
			if (ref != NULL) {
				dom_node_unref(ref);
			}
			dom_node_unref(t);
		}
	}
	if (el != NULL && style != NULL) {
		dom_string *k = str("style"), *v = str(style);

		if (k != NULL && v != NULL) {
			dom_element_set_attribute(el, k, v);
		}
		if (k != NULL) {
			dom_string_unref(k);
		}
		if (v != NULL) {
			dom_string_unref(v);
		}
	}
	return el;
}

/** Put a child in, first or last, and give up its reference. */
static void adopt(void *parent, struct dom_element *child, bool first)
{
	struct dom_node *ref = NULL, *before = NULL;

	if (child == NULL) {
		return;
	}
	if (parent != NULL) {
		if (first) {
			dom_node_get_first_child((struct dom_node *)parent,
						 &before);
		}
		if (before != NULL) {
			dom_node_insert_before((struct dom_node *)parent,
					       (struct dom_node *)child,
					       before, &ref);
			dom_node_unref(before);
		} else {
			dom_node_append_child((struct dom_node *)parent,
					      (struct dom_node *)child, &ref);
		}
		if (ref != NULL) {
			dom_node_unref(ref);
		}
	}
	dom_node_unref(child);
}

static void error_put(struct dom_document *doc, const char *why,
		      unsigned long line, unsigned long column)
{
	struct dom_element *root = NULL, *pe, *body = NULL;
	char text[300];

	snprintf(text, sizeof(text), "error on line %u at column %u: %.200s",
		 (unsigned int)line, (unsigned int)column, why);
	pe = html_el(doc, "parsererror", NULL, "display: block; white-space: "
		     "pre; border: 2px solid #c77; padding: 0 1em 0 1em; "
		     "margin: 1em; background-color: #fdd; color: black");
	if (pe == NULL) {
		return;
	}
	adopt(pe, html_el(doc, "h3",
			  "This page contains the following errors:", NULL),
	      false);
	adopt(pe, html_el(doc, "div", text,
			  "font-family:monospace;font-size:12px"), false);
	adopt(pe, html_el(doc, "h3", "Below is a rendering of the page up to "
			  "the first error.", NULL), false);
	dom_document_get_document_element(doc, &root);
	if (root != NULL) {
		adopt(root, pe, true);
		dom_node_unref(root);
		return;
	}
	root = html_el(doc, "html", NULL, NULL);
	body = html_el(doc, "body", NULL, NULL);
	adopt(body, pe, false);
	adopt(root, body, false);
	adopt(doc, root, false);
}

/* exported interface documented in xmldoc.h */
struct dom_document *vita_xml_parse(const char *text, size_t len,
				    enum vita_doc_type type, bool *well)
{
	struct dom_document *doc = NULL;
	struct build b;
	enum XML_Status st;

	*well = false;
	memset(&b, 0, sizeof(b));
	/* of libdom's HTML kind: its elements may be moved into the page,
	 * whose styles and boxes take each for a dom_html_element, larger than
	 * the core's. An HTML element's name is held in capitals for it, which
	 * is put right where script reads it (xml_html_name in qjs.c) */
	if (dom_implementation_create_document(DOM_IMPLEMENTATION_HTML, NULL,
			NULL, NULL, NULL, NULL, &doc) != DOM_NO_ERR ||
	    doc == NULL) {
		return NULL;
	}
	b.parser = XML_ParserCreate("UTF-8");
	if (b.parser == NULL || len > TEXT_MAX_BYTES ||
	    !vita_doc_set_info(doc, type, true)) {
		if (b.parser != NULL) {
			XML_ParserFree(b.parser);
		}
		dom_node_unref(doc);
		return NULL;
	}
	b.doc = doc;
	b.info = (struct vita_doc_info *)vita_doc_info(doc);
	b.at = (struct dom_node *)doc;
	dom_node_ref(b.at);
	XML_SetUserData(b.parser, &b);
	XML_SetElementHandler(b.parser, on_start, on_end);
	XML_SetCharacterDataHandler(b.parser, on_text);
	XML_SetCommentHandler(b.parser, on_comment);
	XML_SetProcessingInstructionHandler(b.parser, on_pi);
	XML_SetCdataSectionHandler(b.parser, on_cdata_start, on_cdata_end);
	XML_SetStartDoctypeDeclHandler(b.parser, on_doctype);
	XML_SetXmlDeclHandler(b.parser, on_decl);
	XML_SetSkippedEntityHandler(b.parser, on_skipped);
	st = XML_Parse(b.parser, text, (int)len, 1);
	if (!b.failed) {
		if (st == XML_STATUS_OK && b.error[0] == '\0') {
			*well = true;
		} else {
			/* what text there was before it is in the document */
			b.cdata = false;
			text_end(&b, false);
			error_put(doc, b.error[0] != '\0' ? b.error :
				  XML_ErrorString(XML_GetErrorCode(b.parser)),
				  (unsigned long)
				  XML_GetCurrentLineNumber(b.parser),
				  (unsigned long)
				  XML_GetCurrentColumnNumber(b.parser) + 1);
		}
	}
	scopes_leave(&b, 0);
	free(b.scopes);
	free(b.text);
	dom_node_unref(b.at);
	XML_ParserFree(b.parser);
	if (b.failed) {
		dom_node_unref(doc);
		return NULL;
	}
	return doc;
}
