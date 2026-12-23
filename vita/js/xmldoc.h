/*
 * VitaSurf - NetSurf for the PS Vita
 *
 * This file is part of VitaSurf, licensed under the GNU GPL version 2.
 */

#ifndef VITASURF_JS_XMLDOC_H
#define VITASURF_JS_XMLDOC_H

#include <stdbool.h>
#include <stddef.h>

struct dom_document;

/** What a document script made is, by its content type. */
enum vita_doc_type {
	VITA_DOC_NONE = 0,	/**< nothing was said of it */
	VITA_DOC_HTML,
	VITA_DOC_TEXT_XML,
	VITA_DOC_XML,
	VITA_DOC_XHTML,
	VITA_DOC_SVG,
	VITA_DOC_TYPES
};

/** Kept on the document itself: a wrapper may go and be made again. */
struct vita_doc_info {
	enum vita_doc_type type;
	bool parsed;		/**< from text, so it has the page's address */
	char decl[96];		/**< its XML declaration, as written out again */
};

/** What is known of a document; NULL when nothing was said of it. */
const struct vita_doc_info *vita_doc_info(struct dom_document *doc);

/** Say what a document is; the declaration, if any, is kept. */
bool vita_doc_set_info(struct dom_document *doc, enum vita_doc_type type,
		       bool parsed);

/**
 * Parse XML into a new document.
 *
 * An element in no namespace is made in the namespace "", where one made by
 * an HTML document's createElement has none at all in libdom and is HTML's.
 *
 * \param text, len  the markup, in UTF-8 whatever its declaration says
 * \param type       what the document is to be
 * \param well       set to whether it was well formed; where it was not, the
 *                   document says why in a parsererror element, as browsers'
 * \return the document, the caller's reference, or NULL with no memory
 */
struct dom_document *vita_xml_parse(const char *text, size_t len,
				    enum vita_doc_type type, bool *well);

#endif
