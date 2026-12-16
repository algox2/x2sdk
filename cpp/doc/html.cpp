// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: doc (exe) -- Render a markdown document to the terminal
// Exceptions: yes
// Source: cpp/doc/html.cpp -- The same locations, laid out for a browser
//
// The second device this tool draws on.  A terminal flattens a table into padded
// columns, while a browser wants structure: an h2, a table, an anchor.  So HTML is
// made from the same blocks as the grid and not from the finished grid, and the two
// emitters part at layout.  Key resolution, parsing, a page's records, attribute
// links and listing comments are shared.  Highlight fills cells with a doc.Color
// and this file groups adjacent cells of one color into a span, so one lexer serves
// both devices.  acr's answer stays unreformatted: it goes into a pre with an anchor
// on each attribute.  A URL is a location with a markdown document spelled .html,
// and the browser's history is the reader's Backspace.

#include "include/algo.h"
#include "include/doc.h"

// Return the URL prefix every generated link carries, without a trailing slash so
// one join rule covers every location.
static tempstr UrlBase() {
    algo::strptr server = doc::_db.cmdline.server;
    bool slash = ch_N(server) > 0 && server.elems[ch_N(server) - 1] == '/';
    tempstr ret;
    ret << (slash ? algo::strptr(server.elems, ch_N(server) - 1) : server);
    return ret;
}

// Return the URL the prefix itself names, which is where a visitor who typed the
// host and nothing else belongs.
tempstr doc::UrlRoot() {
    tempstr ret;
    ret << UrlBase() << "/";
    return ret;
}

// Return the path a request for the URL prefix carries, which the server matches an
// arriving path against.  A prefix such as http://localhost:8080/doc names a host,
// and only the path reaches the server, so the host comes off.
tempstr doc::UrlPath() {
    tempstr base(UrlBase());
    int host = algo::FindStr(base, "://");
    int slash = host >= 0 ? algo::FindChar(doc::RestFrom(base, host + 3), '/') : -1;
    tempstr ret;
    if (host < 0) {
        ret << base;
    } else if (slash >= 0) {
        ret << doc::RestFrom(base, host + 3 + slash);
    }
    return ret;
}

// Return the flags now in force, spelled as a URL query string with its leading `?`,
// or nothing when the page is the one a bare location opens.  A server keeps no
// reader between requests, so what a link opens is written into the link.  The flags
// ride in the query string because the same record under two display modes is one
// location.  A parameter names a section to open, since every section is closed by
// default, so a page with none open has no question mark.  A link carries the
// standing decisions: the access paths, the code and the data.  Each is written only
// where the page draws that fold, tested as the emitter tests it, or a fold's link
// redraws the page with the fold shut.  The tab strip spells the tabs, so meta and
// cmd stay out of other links.
static tempstr UrlFlag(algo::strptr loc) {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    bool section = !site && doc::SectionQ(loc);
    bool data = !site && ch_N(doc::Datassimfile(loc)) > 0;
    tempstr ret;
    algo::ListSep ls("&");
    if (section && doc::_db.vis) {
        ret << ls << "vis";
    }
    if (section && doc::_db.code) {
        ret << ls << "code";
    }
    if (data && doc::_db.data) {
        ret << ls << "data";
    }
    tempstr out;
    if (ch_N(ret) > 0) {
        out << "?" << ret;
    }
    return out;
}

// Return LEAF with the characters a URL path cannot carry written as percent escapes,
// and the empty string when LEAF is not being written into a site's link.  A table
// page's location carries a `%` (`atfdb.comptest:%`), which opens an escape in a path
// and made a host reject the request.  The escape belongs where the URL is built; the
// file on disk keeps the location's name.  A slash and a colon stay.
static tempstr SiteUri(algo::strptr leaf) {
    tempstr ret;
    frep_(i, ch_N(leaf)) {
        char ch = leaf.elems[i];
        bool alnum = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        bool safe = alnum || ch == '/' || ch == ':' || ch == '.' || ch == '-' || ch == '_' || ch == '~';
        if (safe) {
            ret << ch;
        } else {
            ret << "%";
            u64_PrintHex(ch & 0xff, ret, 2, false, true);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the file name the URL path PATH names, that path with its escapes read back.
// It inverts SiteUri, so the check that every link resolves is not a restatement of
// how the links were built.  ParseHex2 reads its two characters little-endian, so the
// first is the low byte; packed the other way `%25` decodes to `R`.
static tempstr SiteUnuri(algo::strptr path) {
    tempstr ret;
    int i = 0;
    while (i < ch_N(path)) {
        u8 code = 0;
        bool esc = path.elems[i] == '%' && i + 2 < ch_N(path)
            && algo::ParseHex2(u32(u8(path.elems[i + 1])) | u32(u8(path.elems[i + 2])) << 8, 2, code);
        if (esc) {
            ret << char(code);
        } else {
            ret << path.elems[i];
        }
        i += esc ? 3 : 1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the path component of the URL of location LOC: the location with a markdown
// document spelled .html.  A live server resolves a key per request, so a location
// naming no file needs no extension.  A static host answers with a file, so a site
// adds .html to the leaf unless present and makes a directory index.html.  Href and
// the site writer both reach the file name here, so a link resolves to a file that
// was written.
static tempstr UrlLeaf(algo::strptr loc) {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    bool markdown = EndsWithQ(loc, ".md");
    tempstr stem;
    if (markdown) {
        stem << algo::StripExt(loc);
    } else {
        stem << loc;
    }
    tempstr ret;
    ret << stem;
    if (site && doc::DirQ(stem)) {
        ret << "index";
    }
    if (site || markdown) {
        ret << ".html";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the URL of location LOC under the tab TAB names, which is the empty string
// for the records themselves.  A tab is the one part of a page's state that a link
// does not carry, so this joins the tab to the sticky flags the location carries.
tempstr doc::Tabhref(algo::strptr loc, algo::strptr tab) {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    tempstr flag(UrlFlag(loc));
    tempstr leaf(UrlLeaf(loc));
    tempstr ret;
    ret << UrlBase() << "/";
    if (site) {
        ret << SiteUri(leaf);
    } else {
        ret << leaf;
    }
    ret << flag;
    if (!site && ch_N(tab) > 0) {
        ret << (ch_N(flag) > 0 ? "&" : "?") << tab;
    }
    return ret;
}

// Return the URL of location LOC: UrlLeaf's path, the flags in force, and the
// fragment.  The fragment stays last because it names a heading inside the page; the
// server never sees it and the script puts it into the box.
tempstr doc::Href(algo::strptr loc) {
    algo::strptr path = Pathcomp(loc, "#LL");
    algo::strptr frag = Pathcomp(loc, "#LR");
    bool named = frag != loc && ch_N(frag) > 0;
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    tempstr leaf(UrlLeaf(path));
    tempstr ret;
    ret << UrlBase() << "/";
    if (site) {
        ret << SiteUri(leaf);
    } else {
        ret << leaf;
    }
    ret << UrlFlag(path);
    if (named) {
        ret << "#" << frag;
    }
    return ret;
}

// Return the location the URL path PATH names, the prefix already off it.
// Naming nothing is the documentation index, which the home button leads to.
tempstr doc::UrlLoc(algo::strptr path) {
    tempstr ret;
    if (ch_N(path) == 0) {
        ret << "txt/README.md";
    } else if (EndsWithQ(path, ".html")) {
        ret << algo::ReplaceExt(path, ".md");
    } else {
        ret << path;
    }
    return ret;
}

// Return true when LOC names a directory of the tree.  A breadcrumb links every
// component of a path, so each must answer, and a directory answers with what it
// holds.  The trailing slash is the test and is what a browser sends for a crumb.
bool doc::DirQ(algo::strptr loc) {
    return ch_N(loc) > 0 && loc.elems[ch_N(loc) - 1] == '/';
}

// Return the URL of location LOC, or nothing when LOC names nothing this tool can
// open.  An attribute that refers to no record gets nothing and reaches the page
// unlinked.  A site holds a closed set of pages, so a link out of it points nowhere.
// This is the one place a location becomes a link, so a location the site will not
// hold becomes the words it was written as.  A server resolves `txt/lib/algo_lib/` to
// that directory's README at request time, but a static host resolves nothing, so a
// site resolves the location here where it links it, and the link and the admitted
// page name what a server would show.  Only a directory changes; the resolver is the
// identity on every other location.
static tempstr LocHref(algo::strptr loc) {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    tempstr target(site ? doc::ResolveLoc(loc) : tempstr(loc));
    bool cite = !site || doc::SiteciteQ(target);
    tempstr ret;
    if (ch_N(target) > 0 && site) {
        doc::SiteRef(target);
    }
    if (ch_N(target) > 0 && cite) {
        ret << doc::Href(target);
    }
    return ret;
}

// Return the URL of the page at LOC with the fold option OPT the other way, or
// nothing when OPT is not a fold option.  Opening a section keeps the location and
// flips a view flag in the URL, as `doc <loc> -code` would print.  Foldflip flips and
// restores it, so the list of fold options stays in one place.
static tempstr Foldhref(algo::strptr loc, algo::strptr opt) {
    tempstr ret;
    bool fold = doc::Foldflip(opt);
    if (fold) {
        ret << doc::Tabhref(loc, doc::Curtab());
        doc::Foldflip(opt);
    }
    return ret;
}

// Return the URL a link TARGET written in the document at BASE leads to.  A target
// is a path, an anchor naming a heading inside it, or both.  A table of contents
// entry is all anchor and comes back as the fragment alone, needing no roundtrip.  A
// target with both resolves the path and keeps the fragment, one jump where the
// terminal takes two steps.  A web address comes back as itself, since the browser is
// already where the page is read.
static tempstr HtmlHref(algo::strptr base, algo::strptr target) {
    bool web = StartsWithQ(target, "http:") || StartsWithQ(target, "https:") || StartsWithQ(target, "mailto:");
    algo::strptr frag = Pathcomp(target, "#LR");
    bool named = !web && frag != target && ch_N(frag) > 0;
    tempstr fold(web ? tempstr() : Foldhref(base, Pathcomp(target, "#LL")));
    tempstr loc(web || ch_N(fold) > 0 ? tempstr() : doc::ResolveTarget(base, target));
    tempstr ret;
    if (web) {
        ret << target;
    } else if (ch_N(fold) > 0) {
        ret << fold;
    } else {
        ret << LocHref(loc);
    }
    if (named) {
        ret << "#" << frag;
    }
    return ret;
}

// Append an anchor to OUT with HREF for its target, TEXT for its text and CLASS
// for its class when one is given.  An empty href leaves the text unlinked.
static void PutHref(algo::cstring &out, algo::strptr href, algo::strptr text, algo::strptr klass) {
    if (ch_N(href) == 0) {
        algo::strptr_PrintHtml(text, out);
    } else {
        out << "<a href=\"";
        algo::strptr_PrintHtml(href, out);
        out << "\"";
        if (ch_N(klass) > 0) {
            out << " class=\"" << klass << "\"";
        }
        out << ">";
        algo::strptr_PrintHtml(text, out);
        out << "</a>";
    }
}

// Append the cells of RUN to OUT, adjacent cells of one style inside one span.  With
// LINE0 nonzero each line is wrapped in a span whose id is its line number, counting
// from LINE0.  The lexer recorded a color and style bits on each cell, so the browser
// needs no lexer.  The line ids let a function link, a chunk link and the pane's map
// of a file scroll to a line.  The style span closes and reopens at each break so the
// line wrapper stays the outer element.
static void PutRunHtml(algo::cstring &out, doc::FRun &run, int line0) {
    doc::Attr attr(doc_Attr_plain);
    doc::Color color(doc_Color_default);
    bool inspan = false;
    int link = 0;
    int line = line0;
    out << "<span class=\"ln\"";
    if (line0 > 0) {
        out << " id=\"L" << line << "\"";
    }
    out << ">";
    frep_(i, ary_N(run)) {
        doc::Cell &cell = ary_qFind(run, i);
        bool same = inspan && cell.color == color && cell.attr == attr && cell.link == link;
        tempstr klass;
        algo::ListSep ls(" ");
        if (cell.color.value != doc_Color_default) {
            klass << ls << "c-" << value_ToCstr(cell.color);
        }
        if (cell.attr.value & doc_Attr_dim) {
            klass << ls << "a-dim";
        }
        if (cell.attr.value & doc_Attr_bold) {
            klass << ls << "a-bold";
        }
        if (cell.attr.value & doc_Attr_italic) {
            klass << ls << "a-italic";
        }
        if (inspan && !same) {
            out << "</span>";
            inspan = false;
        }
        if (link > 0 && cell.link != link) {
            out << "</a>";
        }
        if (cell.link > 0 && cell.link != link) {
            doc::FLink *rec = doc::link_Find(cell.link - 1);
            out << "<a href=\"";
            algo::strptr_PrintHtml(HtmlHref(doc::_db.page, rec ? algo::strptr(rec->target) : algo::strptr()), out);
            out << "\">";
        }
        if (!inspan && ch_N(klass) > 0) {
            out << "<span class=\"" << klass << "\">";
            inspan = true;
        }
        attr = cell.attr;
        color = cell.color;
        link = cell.link;
        tempstr text;
        doc::PrintUtf8(cell.ch, text);
        algo::strptr_PrintHtml(text, out);
        if (cell.ch == '\n' && i + 1 < ary_N(run)) {
            if (inspan) {
                out << "</span>";
                inspan = false;
            }
            if (link > 0) {
                out << "</a>";
                link = 0;
            }
            line++;
            out << "</span><span class=\"ln\"";
            if (line0 > 0) {
                out << " id=\"L" << line << "\"";
            }
            out << ">";
        }
    }
    if (inspan) {
        out << "</span>";
    }
    if (link > 0) {
        out << "</a>";
    }
    out << "</span>";
}

// Append the fenced block TEXT, whose fence named the language LANG, to OUT as a
// colored listing.  LINE0 is the file line its first line came from, or zero for a
// block that is not a file.
// Append the line numbers of a box to OUT: NLINE of them, the first being LINE0.
// They are one element of their own in the left padding, marked unselectable, so
// dragging across the code takes no numbers into the paste.  The column lines up
// because lines do not wrap: a wide box scrolls sideways.
static void PutGutter(algo::cstring &out, int nline, int line0) {
    out << "<span class=\"gut\" aria-hidden=\"true\">";
    frep_(i, nline) {
        out << (i > 0 ? "\n" : "") << (line0 + i);
    }
    out << "</span>";
}

// Append TEXT to OUT as the lines of a box, each line a span so the stylesheet can
// number it in a column the mouse does not select.  A word naming a ctype becomes a
// link to its page, because amc_vis draws a graph of ctypes and a reader wants to
// open them.
static void PutTextline(algo::cstring &out, algo::strptr text) {
    out << "<pre>";
    PutGutter(out, algo::NLine(text), 1);
    out << "<code class=\"num\">";
    int nline = 0;
    ind_beg(algo::Line_curs, line, text) {
        out << (nline > 0 ? "\n" : "") << "<span class=\"ln\">";
        nline++;
        int i = 0;
        while (i < ch_N(line)) {
            int end = doc::WordEnd(line, i);
            algo::strptr word(line.elems + i, i32_Max(0, end - i));
            doc::FCtype *ctype = end > i ? doc::ind_ctype_Find(word) : NULL;
            if (ctype) {
                PutHref(out, LocHref(tempstr() << "ctype:" << ctype->ctype), word, "");
                i = end;
            } else if (end > i) {
                algo::strptr_PrintHtml(word, out);
                i = end;
            } else {
                algo::strptr_PrintHtml(algo::strptr(line.elems + i, 1), out);
                i++;
            }
        }
        out << "</span>";
    }ind_end;
    out << "</code></pre>\n";
}

// Append the header of a box to OUT: the format FMT of what is in it, then AT, what
// the box holds or where it came from, as a link to HREF when there is one, and the
// glyph that copies the box.  The format (`ssim: 14 records`,
// `c++: include/gen/dmmeta_gen.h:2052`, `shell`) tells a reader how to read the box.
// The copy glyph is an ordinary element that the page's script activates, and the
// text stays selectable without the script.
static void PutCap(algo::cstring &out, algo::strptr fmt, algo::strptr at, algo::strptr href) {
    out << "<div class=\"cap\"><span class=\"fmt\">";
    algo::strptr_PrintHtml(ch_N(fmt) > 0 ? fmt : algo::strptr("text"), out);
    if (ch_N(at) > 0) {
        out << ": ";
        if (ch_N(href) > 0) {
            PutHref(out, href, at, "");
        } else {
            algo::strptr_PrintHtml(at, out);
        }
    }
    out << "</span>";
    out << "<span class=\"copy\" title=\"copy\">"
        << "<svg viewBox=\"0 0 18 18\" width=\"16\" height=\"16\" aria-hidden=\"true\">"
        << "<rect x=\"1\" y=\"1\" width=\"11\" height=\"13\" rx=\"1.6\"/>"
        << "<rect x=\"5.6\" y=\"4\" width=\"11\" height=\"13\" rx=\"1.6\"/>"
        << "</svg></span></div>\n";
}

// Append the mermaid source TEXT to OUT as a diagram for the browser to draw.  The
// block goes out as the element mermaid looks for, and the page's script fetches
// the library only when a page carries one, which is four pages of twelve hundred.
// The source stays in the element, so a browser without the library shows what the
// terminal shows.
static void PutDiagram(algo::cstring &out, algo::strptr text) {
    out << "<div class=\"box\">\n";
    PutCap(out, "mermaid", "", "");
    out << "<pre class=\"mermaid\">";
    algo::strptr_PrintHtml(text, out);
    out << "</pre>\n</div>\n";
}

// Append the text TEXT to OUT as a colored listing in a box of its own, whose header
// says its language LANG and, when there is one, the place AT it came from, a link to
// HREF.  LINE0 is the file line its first line came from, or zero for a block that is
// not a file.
static void PutListing(algo::cstring &out, algo::strptr lang, algo::strptr text, int line0, algo::strptr at, algo::strptr href) {
    if (lang == "mermaid") {
        PutDiagram(out, text);
    } else {
        doc::run_RemoveAll();
        doc::FRun &run = doc::run_Alloc();
        doc::Highlight(lang, text, run);
        out << "<div class=\"box\">\n";
        PutCap(out, lang, at, href);
        out << "<pre>";
        PutGutter(out, algo::NLine(text), i32_Max(1, line0));
        out << "<code class=\"num\">";
        PutRunHtml(out, run, line0);
        out << "</code></pre>\n</div>\n";
        doc::run_RemoveAll();
    }
}

// Append the markdown inline markup of IN to OUT as HTML, resolving every link
// against the document at BASE.  The markup is read into spans first, so a span's
// style is the tags around its text and a link is an anchor.  The text is escaped,
// and an html tag written into the document was dropped when it was read.  A link
// whose target this tool will not open renders as its text alone.  One anchor covers
// a link however many spans its text has, and the span's own number marks a new link,
// so two adjacent links to one target stay two anchors.
void doc::HtmlInline(algo::cstring &out, algo::strptr in, algo::strptr base) {
    doc::ReadInline(in);
    int ilink = 0;
    tempstr href;
    ind_beg(doc::_db_span_curs, span, doc::_db) {
        if (span.ilink != ilink) {
            if (ch_N(href) > 0) {
                out << "</a>";
            }
            ilink = span.ilink;
            ch_RemoveAll(href);
            if (ilink > 0) {
                href << HtmlHref(base, span.target);
            }
            if (ch_N(href) > 0) {
                out << "<a href=\"";
                algo::strptr_PrintHtml(href, out);
                out << "\">";
            }
        }
        if (span.bold) {
            out << "<strong>";
        }
        if (span.italic) {
            out << "<em>";
        }
        if (span.code) {
            out << "<code>";
        }
        if (span.br) {
            out << "<br/>";
        } else {
            algo::strptr_PrintHtml(span.text, out);
        }
        if (span.code) {
            out << "</code>";
        }
        if (span.italic) {
            out << "</em>";
        }
        if (span.bold) {
            out << "</strong>";
        }
    }ind_end;
    if (ch_N(href) > 0) {
        out << "</a>";
    }
}

// Append the pipe table TEXT to OUT as an HTML table, wrapped in the box that
// scrolls sideways on a narrow screen.  The header row sets the column count, as on
// the terminal: a generated table named four columns and then gave one ctype a cell
// for each access path, and widening to the widest row would shrink the named four.
static void PutTable(algo::cstring &out, algo::strptr text, algo::strptr base) {
    int ncol = 0;
    int nrow = 0;
    out << "<div class=\"tablebox\"><table>\n";
    ind_beg(algo::Line_curs, line, text) {
        algo::strptr body = algo::Trimmed(line);
        if (!doc::SepRowQ(body)) {
            int i = doc::RowBegin(body);
            int cell = i;
            int icol = 0;
            algo::strptr tag(nrow == 0 ? "th" : "td");
            out << (nrow == 0 ? "<thead>" : (nrow == 1 ? "<tbody>" : "")) << "<tr>";
            while (i <= doc::RowEnd(body)) {
                bool split = doc::CellEndQ(body, i);
                if (split && (nrow == 0 || icol < ncol)) {
                    out << "<" << tag << ">";
                    doc::HtmlInline(out, doc::CellText(algo::strptr(body.elems + cell, i - cell)), base);
                    out << "</" << tag << ">";
                }
                icol += split ? 1 : 0;
                cell = split ? i + 1 : cell;
                i++;
            }
            while (nrow > 0 && icol < ncol) {
                out << "<td></td>";
                icol++;
            }
            out << "</tr>" << (nrow == 0 ? "</thead>\n" : "\n");
            ncol = nrow == 0 ? icol : ncol;
            nrow++;
        }
    }ind_end;
    out << (nrow > 1 ? "</tbody>" : "") << "</table></div>\n";
}

// The svg elements a scheme may hold, and the attributes they may carry, lowercased
// and each between spaces.  They cover boxes, lines, markers and words.  A script, a
// style sheet, a link, a foreign object, an image, an address and a handler are in
// neither list.
static const char *svg_element = " svg g defs marker path rect circle ellipse polyline polygon"
    " text tspan title desc ";
static const char *svg_attr = " xmlns viewbox role aria-labelledby aria-hidden class id d fill"
    " fill-opacity stroke stroke-width stroke-opacity stroke-dasharray stroke-linecap stroke-linejoin"
    " opacity x y dx dy cx cy r rx ry width height points transform font-family font-size"
    " font-style font-weight text-anchor dominant-baseline marker-start marker-end markerwidth"
    " markerheight markerunits refx refy orient ";

// Return true when NAME is one of the names of LIST, a list of names between spaces.
static bool SvgNameQ(algo::strptr list, algo::strptr name) {
    tempstr key;
    key << " " << name << " ";
    return ch_N(name) > 0 && algo::FindStr(list, key) >= 0;
}

// Return the tag or attribute name that starts at TEXT[I], and move I past it.
static algo::strptr SvgName(algo::strptr text, int &i) {
    int start = i;
    while (i < ch_N(text) && (algo_lib::AlphaCharQ(text.elems[i]) || algo_lib::DigitCharQ(text.elems[i])
                              || text.elems[i] == '-' || text.elems[i] == ':')) {
        i++;
    }
    return algo::strptr(text.elems + start, i - start);
}

// Return true when the attribute value that starts at TEXT[I] is one a scheme may
// carry, and move I past it.  The value is quoted and its quote closes inside the
// drawing.  It names no javascript: address, even with white space inside, because a
// browser drops a tab or newline inside a URL, and a url() in it points inside the
// file.  It has no backslash, because the browser reads a paint value as CSS, where
// "\75 rl(" spells "url(" and would fetch from another site.
static bool SvgValueQ(algo::strptr text, int &i) {
    char quote = i < ch_N(text) ? text.elems[i] : '>';
    bool quoted = quote == '"' || quote == '\'';
    i += quoted ? 1 : 0;
    tempstr tight;
    while (quoted && i < ch_N(text) && text.elems[i] != quote) {
        if (!algo_lib::WhiteCharQ(text.elems[i])) {
            tight << text.elems[i];
        }
        i++;
    }
    bool closed = quoted && i < ch_N(text);
    i += quoted ? 1 : 0;
    algo::strptr value(tight);
    int url = algo::FindStr(value, "url(");
    bool local = url < 0 || algo::StartsWithQ(doc::RestFrom(value, url), "url(#");
    bool one = algo::FindStr(doc::RestFrom(value, url + 1), "url(") < 0;
    bool plain = algo::FindStr(value, "\\") < 0;
    return closed && local && one && plain && algo::FindStr(value, "javascript:") < 0;
}

// Return true when the tag at LOWER[I], just past its '<', is one a scheme may carry,
// and move I past its '>': an element of svg_element whose attributes all come from
// svg_attr with values SvgValueQ accepts, and whose '>' stands inside the drawing.  A
// closing tag carries a name alone.  NAME receives the element's name, CLOSE whether
// the tag closes it, and EMPTY whether the tag opens and closes it at once, as
// <rect/> does.
static bool SvgTagQ(algo::strptr lower, int &i, algo::strptr &name, bool &close, bool &empty) {
    close = i < ch_N(lower) && lower.elems[i] == '/';
    i += close ? 1 : 0;
    name = SvgName(lower, i);
    bool ok = SvgNameQ(svg_element, name);
    empty = false;
    while (ok && i < ch_N(lower) && lower.elems[i] != '>') {
        empty = lower.elems[i] == '/';
        if (algo_lib::WhiteCharQ(lower.elems[i]) || lower.elems[i] == '/') {
            i++;
        } else {
            ok = !close && SvgNameQ(svg_attr, SvgName(lower, i));
            while (ok && i < ch_N(lower) && algo_lib::WhiteCharQ(lower.elems[i])) {
                i++;
            }
            if (ok && i < ch_N(lower) && lower.elems[i] == '=') {
                i++;
                while (i < ch_N(lower) && algo_lib::WhiteCharQ(lower.elems[i])) {
                    i++;
                }
                ok = SvgValueQ(lower, i);
            }
        }
    }
    ok = ok && i < ch_N(lower);
    i++;
    return ok;
}

// Return the name of the element that STACK, the names of the open elements each after a
// space, holds last.
static algo::strptr SvgTop(algo::strptr stack) {
    algo::i32_Range last = algo::substr_FindLast(stack, " ");
    return doc::RestFrom(stack, last.end);
}

// Return true when SVG, the text from a drawing's <svg to its last </svg>, holds
// only the elements of svg_element and the attributes of svg_attr, read lowercased
// as a browser reads them.  A control character other than a tab, newline or
// carriage return is refused, because a browser reads a form feed as a separator.  A
// character reference is refused, because the browser decodes one before it reads an
// address.  A tag is safe only where the browser reads it as svg: in
// <title><title><rect x="</title><img onerror=...>"/></title> the parser returns to
// HTML inside an svg title, the second <title> ends at the first </title> inside what
// the filter read as a quoted value, and the <img> handler runs.  A tag after the
// root's </svg> is HTML the same way.  So the filter tracks open elements as the
// browser does: a closing tag closes the element opened last, a title or desc holds
// text alone, the root's close is the last tag, and every opened element closes.
static bool SvgSafeQ(algo::strptr svg) {
    tempstr lower;
    bool plain = true;
    frep_(i, ch_N(svg)) {
        u8 c = u8(svg.elems[i]);
        plain = plain && (c >= 0x20 || c == '\t' || c == '\n' || c == '\r') && c != 0x7f;
        lower << algo::ToLower(svg.elems[i]);
    }
    algo::strptr low(lower);
    bool ok = plain && algo::FindStr(low, "&") < 0;
    tempstr stack;
    bool done = false;
    int i = 0;
    while (ok && i < ch_N(low)) {
        bool tag = low.elems[i] == '<';
        i++;
        if (tag) {
            algo::strptr name;
            bool close = false;
            bool empty = false;
            algo::strptr top = SvgTop(stack);
            bool textonly = top == "title" || top == "desc";
            ok = SvgTagQ(low, i, name, close, empty) && !done && (!textonly || close);
            if (ok && close) {
                ok = ch_N(stack) > 0 && name == top;
                while (ok && ch_N(stack) > 0 && stack.ch_elems[ch_N(stack) - 1] != ' ') {
                    algo::ch_RemoveLast(stack);
                }
                if (ok) {
                    algo::ch_RemoveLast(stack);
                }
            } else if (ok && !empty) {
                stack << " " << name;
            }
            done = ch_N(stack) == 0;
        }
    }
    return ok && done;
}

// Append the figure BLOCK of the document at BASE to OUT: its svg inline, and its
// caption under it.  The drawing is inline because only markup inside the page takes
// the page's stylesheet, where a scheme names its inks by class and one file reads on
// the light and dark themes.  An svg can carry a script or style sheet that would act
// on the page, so the page takes the text from <svg to the last </svg>, and a drawing
// holding anything SvgSafeQ rejects, or anything but white space after </svg>, is
// left out.  The caption then stands alone as a paragraph, as for a missing file.
static void PutFigure(algo::cstring &out, doc::FBlock &block, algo::strptr base) {
    tempstr path(doc::ResolveTarget(base, block.src));
    tempstr text(algo::FileToString(path, algo::FileFlags()));
    algo::strptr whole(text);
    int start = algo::FindStr(whole, "<svg");
    algo::i32_Range last = algo::substr_FindLast(whole, "</svg>");
    algo::strptr svg = start >= 0 && last.end > start ? algo::strptr(whole.elems + start, last.end - start) : algo::strptr();
    bool draw = ch_N(svg) > 0 && SvgSafeQ(svg) && ch_N(algo::Trimmed(doc::RestFrom(whole, last.end))) == 0;
    if (draw) {
        out << "<figure class=\"figure\">\n<div class=\"draw\">";
        out << svg;
        out << "</div>\n<figcaption>";
        doc::HtmlInline(out, block.text, base);
        out << "</figcaption>\n</figure>\n";
    } else {
        out << "<p>";
        doc::HtmlInline(out, block.text, base);
        out << "</p>\n";
    }
}

// Append every parsed block to OUT as HTML, resolving links against the document at
// BASE.  A heading carries abt_md's anchor as its id, so a link to a heading of this
// page needs no roundtrip.  List items gather into one list while they keep coming,
// so a wrapped item reads as one.  An item carries its nesting depth as a class,
// because the parser recorded a depth per item and not where the inner list began;
// the stylesheet indents by it, as the terminal does from the same number.
static void PutBlock(algo::cstring &out, algo::strptr base) {
    algo_lib::Regx section;
    algo_lib::Regx_ReadSql(section, doc::_db.cmdline.section, true);
    bool filter = ch_N(doc::_db.cmdline.section) > 0;
    bool show = !filter;
    algo::strptr open;
    ind_beg(doc::_db_block_curs, block, doc::_db) {
        bool heading = block.blocktype == doc_Blocktype_heading;
        bool bullet = block.blocktype == doc_Blocktype_bullet;
        bool number = block.blocktype == doc_Blocktype_number;
        algo::strptr want(bullet ? "ul" : (number ? "ol" : ""));
        if (heading && filter) {
            tempstr flat;
            doc::HtmlInline(flat, block.text, base);
            show = algo_lib::Regx_Match(section, flat);
        }
        if (show && open != want) {
            if (ch_N(open) > 0) {
                out << "</" << open << ">\n";
            }
            if (ch_N(want) > 0) {
                out << "<" << want << ">\n";
            }
            open = want;
        }
        if (show && heading) {
            int level = i32_Min(4, i32_Max(1, block.level));
            out << "<h" << level;
            if (ch_N(block.anchor) > 0) {
                out << " id=\"";
                algo::strptr_PrintHtml(block.anchor, out);
                out << "\"";
            }
            out << ">";
            doc::HtmlInline(out, block.text, base);
            out << "</h" << level << ">\n";
        } else if (show && block.blocktype == doc_Blocktype_code) {
            PutListing(out, block.lang, block.text, 0, block.cmd, "");
        } else if (show && block.blocktype == doc_Blocktype_table) {
            PutTable(out, block.text, base);
        } else if (show && block.blocktype == doc_Blocktype_rule) {
            out << "<hr/>\n";
        } else if (show && block.blocktype == doc_Blocktype_figure) {
            PutFigure(out, block, base);
        } else if (show && block.blocktype == doc_Blocktype_quote) {
            out << "<blockquote><p>";
            doc::HtmlInline(out, block.text, base);
            out << "</p></blockquote>\n";
        } else if (show && ch_N(want) > 0) {
            out << "<li class=\"l" << i32_Min(4, i32(block.level) + 1) << "\">";
            doc::HtmlInline(out, block.text, base);
            out << "</li>\n";
        } else if (show) {
            out << "<p>";
            doc::HtmlInline(out, block.text, base);
            out << "</p>\n";
        }
    }ind_end;
    if (ch_N(open) > 0) {
        out << "</" << open << ">\n";
    }
}

// Append the file at PATH to OUT: a markdown document as its blocks, anything else
// as one colored listing.
void doc::PutFile(algo::cstring &out, algo::strptr path) {
    doc::ParseFile(path);
    bool listing = doc::block_N() == 1 && doc::block_qFind(0).blocktype == doc_Blocktype_code;
    tempstr intro(doc::IntroText(path));
    if (ch_N(intro) > 0) {
        doc::ParseText(doc::Withintro(algo::FileToString(path, algo::FileFlags()), intro));
    }
    if (listing) {
        PutListing(out, doc::block_qFind(0).lang, doc::block_qFind(0).text, 1, path, "");
    } else {
        PutBlock(out, path);
    }
    if (doc::FootdirQ(path)) {
        doc::ParseText(doc::DirText(tempstr() << Pathcomp(path, "/RL") << "/", path));
        PutBlock(out, path);
    }
}

// Append the foot of the page about the document at PATH to OUT: the link to the
// internals of its namespace, and the other documents the key matched.  It follows
// the sections because both lead elsewhere.  A site draws no match list, because the
// index is written from the empty key, which matches every document, and the list
// became five hundred raw paths burying the listing of `txt/`.
static void PutFoot(algo::cstring &out, algo::strptr path) {
    tempstr foot(doc::InternalsText(path));
    if (ch_N(foot) > 0) {
        doc::ParseText(foot);
        PutBlock(out, path);
    }
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    if (!site && doc::c_match_N() > 1 && path == algo::strptr(doc::c_match_qFind(0).gitfile)) {
        int i = 0;
        out << "<h3>see also</h3>\n<ul>\n";
        ind_beg(doc::_db_c_match_curs, readmefile, doc::_db) {
            if (i > 0) {
                out << "<li>";
                PutHref(out, LocHref(readmefile.gitfile), readmefile.gitfile, "");
                out << "</li>\n";
            }
            i++;
        }ind_end;
        out << "</ul>\n";
    }
}
// Append the command line CMD to OUT, put away behind the word `query` when it is
// long.  It is a disclosure, so a browser opens it on a click with no script.  It is
// a div, because a paragraph holds only phrasing content and a details element is
// not.
static void PutQuerytext(algo::cstring &out, algo::strptr cmd) {
    if (doc::Querytext(cmd) == cmd) {
        algo::strptr_PrintHtml(cmd, out);
    } else {
        out << "<details class=\"query\"><summary>query</summary>";
        algo::strptr_PrintHtml(cmd, out);
        out << "</details>";
    }
}


// Return the tab the page is showing: the schema, the command line, or the records,
// which is the tab a location carries no parameter for.
tempstr doc::Curtab() {
    tempstr ret;
    if (doc::_db.meta) {
        ret << "meta";
    } else if (doc::_db.showcmd) {
        ret << "cmd";
    }
    return ret;
}

// Append one entry of the tab strip to OUT: the word TEXT, leading to LOC under the tab
// TAB, and marked when ON says it is the tab now showing.
static void PutTabitem(algo::cstring &out, algo::strptr loc, algo::strptr tab, algo::strptr text, bool on) {
    out << "<a class=\"tab" << (on ? " on" : "") << "\" href=\"";
    algo::strptr_PrintHtml(doc::Tabhref(loc, tab), out);
    out << "\">";
    algo::strptr_PrintHtml(text, out);
    out << "</a>\n";
}

// Append the tab strip of the page at LOC to OUT.  The tabs are alternative
// questions about one thing: for a selection its records, their schema, or the
// command line that fetched them; for a function its source or the command line.
// They are tabs and not boxes because a reader sees one at a time, and none travels
// along a link.  A site publishes one view per page, since each tab costs an acr
// run, so it draws no strip.  A table whose rows a program binds to functions has a
// fourth tab, its gist, which links to the gist location; the gist page draws the
// same strip with that tab marked and has no Query tab.
static void PutTab(algo::cstring &out, algo::strptr loc) {
    bool gist = doc::GistQ(loc);
    tempstr base(gist ? doc::LocQuery(loc) : tempstr(loc));
    tempstr gistloc(doc::Gistloc(doc::LocQuery(base)));
    tempstr tab(doc::Curtab());
    if (ch_N(doc::_db.cmdline.site) == 0) {
        out << "<nav class=\"tabs\">\n";
        if (doc::FuncsrcQ(loc)) {
            PutTabitem(out, loc, "", "Code", tab == "");
        } else {
            PutTabitem(out, base, "", "Records", !gist && tab == "");
            PutTabitem(out, base, "meta", "Meta", !gist && tab == "meta");
        }
        if (ch_N(gistloc) > 0) {
            PutTabitem(out, gistloc, "", "Gist", gist);
        }
        if (!gist) {
            PutTabitem(out, loc, "cmd", "Query", tab == "cmd");
        }
        out << "</nav>\n";
    }
}

// Append one attribute of a record to OUT: the text TEXT, colored by what it is and
// linked when it names something this tool can open.  SSIMFILE is the table the
// record belongs to, and PKEY says the attribute is the record's own key.  Color says
// what the token is (name sky blue, value amber, quoted value pale green, as on the
// terminal) and the underline says it is a link, because coloring links would make a
// page of records one wall of blue.
static void PutRecattr(algo::cstring &out, algo::strptr ssimfile, algo::strptr text, bool pkey) {
    int colon = algo::FindChar(text, ':');
    algo::strptr name = colon >= 0 ? algo::strptr(text.elems, colon) : text;
    algo::strptr shown = colon >= 0 ? doc::RestFrom(text, colon + 1) : algo::strptr();
    bool quoted = ch_N(shown) > ch_N(doc::Unquote(shown));
    tempstr href(LocHref(doc::AttrTarget(ssimfile, text, pkey)));
    bool linked = ch_N(href) > 0;
    if (linked) {
        out << "<a class=\"rec\" href=\"";
        algo::strptr_PrintHtml(href, out);
        out << "\">";
    }
    out << (colon >= 0 ? "<span class=\"c-skyblue\">" : "<span>");
    algo::strptr_PrintHtml(name, out);
    out << "</span>";
    if (colon >= 0) {
        out << ":<span class=\"" << (quoted ? "c-palegreen" : "c-amber") << "\">";
        algo::strptr_PrintHtml(shown, out);
        out << "</span>";
    }
    if (linked) {
        out << "</a>";
    }
}

// Append the answer ANSWER to OUT as records, one line each, under a header carrying
// the count.  The lines are copied as acr wrote them and go into a pre and not a
// table, because the alignment means something and a -t closure carries its depth in
// the indentation.  The walk finds each token so an anchor can hang on an attribute.
static void PutRecline(algo::cstring &out, algo::strptr answer) {
    out << "<div class=\"box\">\n";
    PutCap(out, "ssim", doc::Count(doc::NRecord(answer), "record"), "");
    out << "<pre>";
    PutGutter(out, algo::NLine(answer), 1);
    out << "<code class=\"num\">";
    int nline = 0;
    ind_beg(algo::Line_curs, line, answer) {
        tempstr ssimfile;
        out << (nline > 0 ? "\n" : "") << "<span class=\"ln\">";
        nline++;
        int i = 0;
        int itok = 0;
        while (i < ch_N(line)) {
            bool space = line.elems[i] == ' ';
            int end = space ? i + 1 : doc::TokenEnd(line, i);
            algo::strptr text(line.elems + i, end - i);
            if (space) {
                algo::strptr_PrintHtml(text, out);
            } else if (itok == 0) {
                doc::FSsimfile *file = doc::ind_ssimfile_Find(text);
                out << (file ? "<span class=\"c-paleblue\">" : "<span class=\"a-dim\">");
                algo::strptr_PrintHtml(text, out);
                out << "</span>";
                ch_RemoveAll(ssimfile);
                ssimfile << (file ? text : algo::strptr());
            } else {
                PutRecattr(out, ssimfile, text, itok == 1);
            }
            itok += space ? 0 : 1;
            i = end;
        }
        out << "</span>";
    }ind_end;
    out << "</code></pre>\n</div>\n";
}

// Append one box of records to OUT: the answer to the command line CMD.  Records and
// Meta differ by one option (acr answers about the schema of the same selection), so
// both arrive as a command line to run.  The Query tab runs nothing and shows the
// command line whole, since the reader asked to read it.  Every box follows the tab.
static void PutRecbox(algo::cstring &out, algo::strptr cmd) {
    if (doc::_db.showcmd) {
        PutListing(out, "shell", cmd, 0, "", "");
    } else {
        PutRecline(out, doc::ToolOut(cmd));
    }
}

// Append the records section of the page at LOC to OUT, CMD being the command line
// that answers it.  The tabs sit on the top edge of the box they name, and nothing
// wraps the two, because a border around a border implies a third thing.
static void PutRecsect(algo::cstring &out, algo::strptr loc, algo::strptr cmd) {
    out << "<section id=\"records\">\n";
    PutTab(out, loc);
    PutRecbox(out, cmd);
    out << "</section>\n";
}

// Append the records QUERY selects to OUT.
void doc::PutQuery(algo::cstring &out, algo::strptr query) {
    PutRecsect(out, query, doc::AcrCmdline(query));
}


// Append src_ed's answer about the subjects already recorded to OUT, the file
// position of each a link to that one function's source.  QUERY names the subjects,
// and is on the page so a page about nothing can say what it asked.
static void PutFuncset(algo::cstring &out, algo::strptr query) {
    bool have = doc::FuncregxQ(tempstr() << "func:" << query) || doc::subject_N() > 0;
    tempstr cmd(have ? doc::FuncCmdline(query) : tempstr());
    tempstr answer(have ? doc::FuncAnswer(cmd) : tempstr());
    out << "<div class=\"note\">";
    if (have) {
        PutQuerytext(out, cmd);
    } else {
        out << "<span class=\"miss\">acr ";
        algo::strptr_PrintHtml(query, out);
        out << " selects no ctype and no namespace</span>";
    }
    out << "</div>\n<div class=\"box\">\n";
    PutCap(out, "c++", doc::Count(doc::NFunc(answer), "function"), "");
    out << "<pre>";
    PutGutter(out, algo::NLine(answer), 1);
    out << "<code class=\"num\">";
    int nline = 0;
    bool keyed = false;
    ind_beg(algo::Line_curs, line, answer) {
        out << (nline > 0 ? "\n" : "") << "<span class=\"ln\">";
        nline++;
        int end = doc::LocEnd(line);
        int colon = algo::FindChar(line, ':');
        algo::strptr proto = end >= 0 ? doc::RestFrom(line, doc::SkipSpace(line, end + 1)) : algo::strptr();
        tempstr name(end >= 0 ? doc::Funcname(proto) : tempstr());
        tempstr key(end < 0 ? doc::Funckey(line) : tempstr());
        tempstr keyloc(ch_N(key) > 0 ? doc::Funckeyloc(key) : tempstr());
        if (end >= 0) {
            tempstr target;
            target << algo::strptr(line.elems, colon) << ":" << algo::strptr(line.elems + colon + 1, end - colon - 1);
            out << "<span id=\"fn-";
            algo::strptr_PrintHtml(name, out);
            out << "\">";
            if (keyed) {
                out << "<span class=\"a-dim\">";
                algo::strptr_PrintHtml(algo::strptr(line.elems, end), out);
                out << "</span>";
            } else {
                PutHref(out, LocHref(target), algo::strptr(line.elems, end), "");
            }
            out << "  ";
            doc::run_RemoveAll();
            doc::FRun &run = doc::run_Alloc();
            doc::Highlight("c++", proto, run);
            PutRunHtml(out, run, 0);
            doc::run_RemoveAll();
            out << "</span>";
            doc::_db.navfunc << name << eol;
            keyed = false;
        } else if (ch_N(keyloc) > 0) {
            out << "<span class=\"a-dim\">// --- </span>";
            PutHref(out, LocHref(keyloc), key, "");
            keyed = true;
        } else {
            out << "<span class=\"a-dim\">";
            algo::strptr_PrintHtml(line, out);
            out << "</span>";
        }
        out << "</span>";
    }ind_end;
    out << "</code></pre>\n</div>\n";
}

// Append the functions the records of QUERY are about to OUT.
void doc::PutFunc(algo::cstring &out, algo::strptr query) {
    doc::SubjectRead(doc::AcrFlat(query));
    PutFuncset(out, query);
}

// Append what amc generated for one subject to OUT: the chunk of the generated header
// that declares CTYPE, or, when the subject is a namespace, the header itself as a link.
static void PutCodeOne(algo::cstring &out, algo::strptr ctype) {
    tempstr path;
    int at = 0;
    tempstr chunk(doc::_db.subjectns ? tempstr() : doc::CodeChunk(ctype, path, at));
    if (doc::_db.subjectns) {
        tempstr file;
        file << "include/gen/" << ctype << "_gen.h";
        out << "<p class=\"note\">the generated header of ";
        algo::strptr_PrintHtml(ctype, out);
        out << ", whole: ";
        PutHref(out, LocHref(file), file, "");
        out << "</p>\n";
    } else if (ch_N(chunk) > 0) {
        PutListing(out, "c++", chunk, at, tempstr() << path << ":" << at,
                   LocHref(tempstr() << path << "#L" << at));
    } else if (ch_N(path) > 0) {
        out << "<p class=\"note\">";
        algo::strptr_PrintHtml(path, out);
        out << " declares no ";
        algo::strptr_PrintHtml(ctype, out);
        out << "</p>\n";
    } else {
        out << "<p class=\"note\">";
        algo::strptr_PrintHtml(ctype, out);
        out << " is a builtin type, and amc generates nothing for one</p>\n";
    }
}

// Append what amc generated for the ctypes the records of QUERY are about to OUT,
// one chunk of one generated header each.
void doc::PutCodeHtml(algo::cstring &out, algo::strptr query) {
    doc::SubjectRead(doc::AcrFlat(query));
    if (doc::subject_N() == 0) {
        out << "<p class=\"note\"><span class=\"miss\">acr ";
        algo::strptr_PrintHtml(query, out);
        out << " selects no ctype and no namespace</span></p>\n";
    }
    ind_beg(doc::_db_subject_curs, subject, doc::_db) {
        PutCodeOne(out, subject.subject);
    }ind_end;
}
// Append the listing of the directory DIR to OUT.  The markdown goes through the
// document parser, so the listing is the same table on both devices.
void doc::PutDir(algo::cstring &out, algo::strptr dir) {
    doc::ParseText(doc::DirText(dir, ""));
    PutBlock(out, "");
}

// Append the page of keys to OUT.  The keys belong to the terminal reader, but a
// visitor reading the manual in a browser wants them.  It is the same markdown, so
// its tables become HTML tables without a second copy.
void doc::PutHelp(algo::cstring &out) {
    doc::ParseText(doc::HelpText());
    PutBlock(out, "help");
}

// Append what the key KEY could have meant to OUT: the documents whose path carries
// it, then the tables and ctypes whose name does.  One text draws it on both devices.
static void PutMatch(algo::cstring &out, algo::strptr key) {
    doc::ParseText(doc::MatchText(key));
    PutBlock(out, key);
}

// Append the location LOC to OUT as the body of a page.  The dispatch matches the
// terminal renderer's: a location is a document, a query, a view of a query, a
// directory or the page of keys.
// Append the page about the namespace NS to OUT.  The text is markdown and goes
// through the document parser, so a table in it is a real table and a link in it is
// followed like any other.
void doc::PutNs(algo::cstring &out, algo::strptr ns) {
    tempstr text(doc::NsText(ns));
    if (ch_N(text) > 0) {
        doc::ParseText(text);
        PutBlock(out, "");
    } else {
        out << "<p class=\"note\"><span class=\"miss\">the tree holds no namespace ";
        algo::strptr_PrintHtml(ns, out);
        out << "</span></p>\n";
    }
}

// Append the gist at the location LOC to OUT: the tab strip, then the document.  The
// text goes through the document parser, so its headings are the pane's entries.
void doc::PutGist(algo::cstring &out, algo::strptr loc) {
    tempstr text(doc::GistText(doc::LocQuery(loc)));
    PutTab(out, loc);
    if (ch_N(text) > 0) {
        doc::ParseText(text);
        PutBlock(out, "");
    } else {
        out << "<p class=\"note\"><span class=\"miss\">";
        algo::strptr_PrintHtml(doc::LocQuery(loc), out);
        out << " selects rows of no table a program binds to functions</span></p>\n";
    }
}

// Append the page about the message location LOC to OUT: the roots of every protocol when
// LOC names none, and otherwise one message -- its declaration, then what begins with it
// or where it is received.
void doc::PutMsg(algo::cstring &out, algo::strptr loc) {
    algo::strptr name = Pathcomp(loc, ":LR");
    if (ch_N(name) == 0) {
        doc::ParseText(doc::MsgrootText());
        PutBlock(out, "");
    } else {
        PutRecsect(out, loc, doc::CtypeCmdline(name));
        tempstr text(doc::MsgText(name));
        if (ch_N(text) > 0) {
            doc::ParseText(text);
            PutBlock(out, "");
        }
    }
}

// Append the ctype NAME to OUT: its declaration, the prose written about the table it
// holds, and where it sits.  The access paths and code sections follow every body
// that selects records, so they are written elsewhere.
void doc::PutCtype(algo::cstring &out, algo::strptr name) {
    PutRecsect(out, tempstr() << "ctype:" << name, doc::CtypeCmdline(name));
    doc::SubjectOne(name);
    tempstr prose(doc::Ssimdoc(doc::CtypeSsimfile(name)));
    if (ch_N(prose) > 0) {
        doc::ParseText(prose);
        PutBlock(out, "");
    }
    tempstr text(doc::CtypeText(name));
    if (ch_N(text) > 0) {
        doc::ParseText(text);
        PutBlock(out, "");
    }
}

// Append the source held in _db.funcsrc to OUT, as the page at LOC shows it.
static void PutFuncsrcText(algo::cstring &out, algo::strptr loc) {
    doc::Funcsrc &funcsrc = doc::_db.funcsrc;
    tempstr at;
    at << funcsrc.src << ":" << funcsrc.line;
    out << "<section id=\"code\">\n";
    PutTab(out, loc);
    if (doc::_db.showcmd) {
        PutListing(out, "bash", funcsrc.cmd, 0, "", "");
    } else if (ch_N(funcsrc.src) > 0) {
        PutListing(out, doc::FileLang(funcsrc.src), funcsrc.text, i32(funcsrc.first), at,
                   LocHref(tempstr() << funcsrc.src << "#L" << funcsrc.line));
    } else {
        out << "<p class=\"note\"><span class=\"miss\">the tree holds no such function</span></p>\n";
    }
    out << "</section>\n";
}

// Append the source of the function LOC names to OUT, under the two tabs such a page
// carries: the source itself, and the command line that found it.  The listing keeps
// the file's line numbers, so a link naming L and a number lands as on the file's page.
void doc::PutFuncsrc(algo::cstring &out, algo::strptr loc) {
    doc::ReadFuncsrc(doc::FuncsrcName(loc), doc::FuncsrcSrc(loc));
    PutFuncsrcText(out, loc);
}

// Append the access path drawing of the ctypes REGX names to OUT.  The drawing is
// placed in columns, so it goes in a pre unreformatted, as acr's answer does.
void doc::PutAccesspath(algo::cstring &out, algo::strptr regx) {
    command::amc_vis amc_vis;
    amc_vis.in = doc::_db.cmdline.in;
    (void)command::ctype_ReadStrptrMaybe(amc_vis, regx);
    tempstr cmd(command::amc_vis_ToCmdline(amc_vis));
    out << "<div class=\"note\">";
    PutQuerytext(out, cmd);
    out << "</div>\n<div class=\"box\">\n";
    PutCap(out, "text", "", "");
    PutTextline(out, doc::ToolOut(cmd));
    out << "</div>\n";
}

// Append the access paths of the ctypes the page at LOC is about to OUT.
static void PutVis(algo::cstring &out, algo::strptr loc) {
    tempstr cmd;
    tempstr drawing(doc::VisOut(loc, cmd));
    if (ch_N(drawing) == 0) {
        out << "<p class=\"note\"><span class=\"miss\">the records on this page name no ctype"
            << " and no namespace</span></p>\n";
    } else if (doc::_db.showcmd) {
        PutListing(out, "bash", cmd, 0, "", "");
    } else {
        out << "<div class=\"box\">\n";
        PutCap(out, "text", "", "");
        PutTextline(out, drawing);
        out << "</div>\n";
    }
}

// Append a section heading that opens and closes to OUT: the name NAME, anchored at
// SLUG, leading to the page at LOC with the flag FLAG the other way.  The heading is
// a link and the triangle shows which way following it goes.  Opening is no
// navigation: the flag rides along every link below it.  The link carries the
// section's anchor, because a fresh request lands at the top, below a screenful of
// records.  A site makes no request, so it draws a plain heading with no triangle and
// no link, and only for a section it also fills.
static void PutFold(algo::cstring &out, algo::strptr loc, algo::strptr name, algo::strptr slug, algo::strptr opt, bool on) {
    if (ch_N(doc::_db.cmdline.site) > 0) {
        out << "<h3 id=\"" << slug << "\">";
        algo::strptr_PrintHtml(name, out);
        out << "</h3>\n";
    } else {
        tempstr href(Foldhref(loc, opt));
        href << "#" << slug;
        out << "<h3 id=\"" << slug << "\" class=\"fold\"><a href=\"";
        algo::strptr_PrintHtml(href, out);
        out << "\"><span class=\"tri\">" << (on ? "&#9662;" : "&#9656;") << "</span> ";
        algo::strptr_PrintHtml(name, out);
        out << "</a></h3>\n";
    }
}

// Append the two sections every page of records carries to OUT: the access paths of
// the ctypes it is about, and the code amc generated for them.  They are written once
// after every body that selects records, closed until asked for, because amc_vis and
// src_ed are the two slow questions here.  A site draws the access paths on every
// page of records and the functions on a namespace's, and never the generated code.
// The drawing says what a ctype is for and costs 27ms against a page's 209ms, where
// src_ed scans every target; the generated code is thousands of lines for a reader
// who has the source open.
static void PutSection(algo::cstring &out, algo::strptr loc) {
    tempstr query(doc::SectionQuery(loc));
    tempstr table(doc::Datassimfile(loc));
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    if (doc::SectionQ(loc)) {
        PutFold(out, loc, "Access Paths", "access-paths", "-vis", doc::_db.vis || site);
        if (doc::_db.vis || site) {
            PutVis(out, loc);
        }
        bool funcs = ch_N(doc::Sectionns(loc)) > 0;
        if (!site || funcs) {
            PutFold(out, loc, funcs ? "Functions" : "Code", "code", "-code", doc::_db.code || (site && funcs));
        }
        if (doc::_db.code || (site && funcs)) {
            doc::SubjectRead(doc::AcrFlat(query));
            ind_beg(doc::_db_subject_curs, subject, doc::_db) {
                PutCodeOne(out, subject.subject);
            }ind_end;
            PutFuncset(out, query);
        }
    }
    if (!site && ch_N(table) > 0) {
        PutFold(out, loc, "Data", "data", "-data", doc::_db.data);
        if (doc::_db.data) {
            PutRecbox(out, doc::AcrCmdline(tempstr() << table << ":%"));
        }
    }
    tempstr transcript(doc::Rectranscript(loc));
    if (ch_N(transcript) > 0) {
        out << "<h3 id=\"transcript\">Transcript</h3>\n";
        if (algo::FileQ(transcript)) {
            PutListing(out, "text", algo::FileToString(transcript, algo::FileFlags()), 0,
                       transcript, LocHref(transcript));
        } else {
            out << "<p class=\"note\"><span class=\"miss\">";
            algo::strptr_PrintHtml(transcript, out);
            out << " has not been captured</span></p>\n";
        }
    }
    if (doc::ReadRecfunc(loc)) {
        out << "<h3 id=\"" << doc::Recanchor(loc) << "\">";
        algo::strptr_PrintHtml(doc::Rechead(loc), out);
        out << "</h3>\n";
        PutFuncsrcText(out, tempstr() << "func:" << doc::Recfunc(loc));
    }
    tempstr whole(doc::Wholetable(doc::LocQuery(loc)));
    if (ch_N(whole) > 0) {
        tempstr prose(doc::Ssimdoc(whole));
        out << "<h3 id=\"ssimfile\">Ssimfile</h3>\n";
        if (ch_N(prose) > 0) {
            doc::ParseText(prose);
            PutBlock(out, loc);
        }
        PutRecbox(out, doc::AcrFlatCmdline(tempstr() << "dmmeta.ssimfile:" << whole));
    }
}


// Every branch reads a file, a table or a subprocess, so LOC must be a location
// already allowed.  Content that a visitor typed is reached through HtmlFind, which
// takes a key, so no request text is dispatched on.  Falling through to the candidate
// list served `?q=/etc/passwd` twice, once by resolution and once by a file test.
// The functions the code section named are cleared here, because -bind keeps FDb
// across requests and the next page would list them too.
void doc::HtmlBody(algo::cstring &out, algo::strptr loc) {
    doc::FDocpage *docpage = doc::Docpage(loc);
    doc::_db.page = loc;
    ch_RemoveAll(doc::_db.navfunc);
    doc::_db.p_out = &out;
    bool file = !docpage && !doc::DirQ(loc) && algo::FileQ(loc);
    if (docpage) {
        (*docpage->step)();
    } else if (doc::DirQ(loc)) {
        doc::PutDir(out, loc);
    } else if (file) {
        doc::PutFile(out, loc);
    } else {
        out << "<p class=\"note\"><span class=\"miss\">the tree holds no ";
        algo::strptr_PrintHtml(loc, out);
        out << "</span></p>\n";
    }
    doc::_db.p_out = NULL;
    if (doc::FoldQ(loc)) {
        PutSection(out, loc);
    }
    if (file) {
        PutFoot(out, loc);
    }
}

// Append the location LOC to OUT with its words linked.  A path's components are
// directories, each with a page of what it holds; the last is the page itself and has
// no link.  A directory's text ends in the separator, so every component links.  A
// query's components are the table, which leads to its whole content, and the key.  A
// view opens with the view's name, leading back to its records.
static void PutShownloc(algo::cstring &out, algo::strptr loc) {
    bool view = !doc::FuncsrcQ(loc) && doc::QueryviewQ(loc);
    if (doc::FuncsrcQ(loc)) {
        PutHref(out, LocHref(Pathcomp(loc, ":LL")), Pathcomp(loc, ":LL"), "");
        out << ":";
        algo::strptr_PrintHtml(Pathcomp(loc, ":LR"), out);
    } else if (view) {
        PutHref(out, LocHref(doc::LocQuery(loc)), Pathcomp(loc, ":LL"), "");
        out << ":";
        PutShownloc(out, doc::LocQuery(loc));
    } else if (doc::QueryQ(loc)) {
        tempstr table;
        table << Pathcomp(loc, ":LL") << ":%";
        PutHref(out, LocHref(table), Pathcomp(loc, ":LL"), "");
        out << ":";
        algo::strptr_PrintHtml(Pathcomp(loc, ":LR"), out);
    } else {
        tempstr at;
        ind_beg(algo::Sep_curs, part, loc, '/') if (ch_N(part) > 0) {
            bool last = ch_N(at) + ch_N(part) == ch_N(loc);
            at << part << "/";
            if (last) {
                algo::strptr_PrintHtml(part, out);
            } else {
                PutHref(out, LocHref(at), part, "");
                out << "/";
            }
        }ind_end;
    }
}

// Return the canonical text of the page showing LOC, with its words linked.  With the
// markup stripped it must read as exactly the text the search box holds, so a reader
// who clicks the line to edit finds what they were looking at.  The flags are the
// page's own, spelled by the one function that spells them, because a shorter list
// would make the box's two faces differ and clicking would rewrite the line.
static tempstr HtmlShown(algo::strptr loc) {
    tempstr flag(doc::PageFlag(loc));
    tempstr ret;
    if (ch_N(flag) > 0) {
        ret << "<span class=\"flag\">";
        algo::strptr_PrintHtml(algo::Trimmed(flag), ret);
        ret << "</span> ";
    }
    PutShownloc(ret, loc);
    return ret;
}



// Return the navigation pane for location LOC, as HTML.  Both devices draw one
// markdown text; the browser puts it in an aside that the stylesheet makes a
// scrolling column.  A page with no map carries no element.
static tempstr HtmlNav(algo::strptr loc) {
    tempstr text(doc::NavText(loc, true));
    tempstr ret;
    if (ch_N(text) > 0) {
        doc::ParseText(text);
        ret << "<aside class=\"side\">\n";
        PutBlock(ret, loc);
        ret << "</aside>\n";
    }
    return ret;
}

// Return the three things the page's footer says: the day of the commit this binary
// was built from, that commit's id, and the year for the copyright line.  The build
// stamps them into the binary, so the page names what the running process was built
// from, and nothing here runs git.  A tree unpacked without .git reports itself
// unversioned and the footer carries no date or id.  The id is the `dev.gitinfo` key
// minus the target, such as `2026-09-05.f105aceda`, which `git show` takes as is.
static void ReadFoot(tempstr &commit, tempstr &gitref, tempstr &year) {
    const char *month[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    dev::Gitinfo gitinfo;
    (void)dev::Gitinfo_ReadStrptrMaybe(gitinfo, algo::gitinfo_Get());
    tempstr iso;
    if (gitinfo.commitdate.value != 0) {
        algo::UnTime_Print(gitinfo.commitdate, iso);
    }
    if (ch_N(iso) >= 10) {
        int at = (iso.ch_elems[5] - '0') * 10 + (iso.ch_elems[6] - '0') - 1;
        if (at >= 0 && at < 12) {
            commit << month[at] << " " << algo::strptr(iso.ch_elems + 8, 2) << ", " << algo::strptr(iso.ch_elems, 4);
            year << algo::strptr(iso.ch_elems, 4);
        }
    }
    gitref << Pathcomp(gitinfo.gitinfo, ".RL");
}

// Return the stylesheet element of a page: the sheet itself, or a link to it.  A
// server page carries its style inline, so a saved page keeps its look.  A site links
// two sheets, because the sheet is most of every page and a browser fetches it once.
// doc.css carries the structure and reads colors from root variables, and site.css
// redefines those variables.
static tempstr Htmlstyle() {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    tempstr ret;
    if (site) {
        ret << "<link rel=\"stylesheet\" href=\"" << UrlBase() << "/doc.css\"/>\n";
        ret << "<link rel=\"stylesheet\" href=\"" << UrlBase() << "/site.css\"/>";
    } else {
        ret << "<style>\n";
        ret << algo::FileToString("www/doc/doc.css", algo::FileFlags());
        ret << "</style>";
    }
    return ret;
}

// Return the script element of a page: the script itself, or a link to it.  A site
// links one file a browser fetches once, since the script is a quarter of a page's
// weight.  A server page carries it inline so a saved page's box still works.  The
// element sits at the foot, so the script runs with the document parsed.
static tempstr Htmlscript() {
    bool site = ch_N(doc::_db.cmdline.site) > 0;
    tempstr ret;
    if (site) {
        ret << "<script src=\"" << UrlBase() << "/doc.js\"></script>";
    } else {
        ret << "<script>\n";
        ret << algo::FileToString("www/doc/doc.js", algo::FileFlags());
        ret << "</script>";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the static template filled in with TITLE, TEXT, CRUMB, NAV and BODY.  A site
// marks the search form, because a static host answers no query, so on a site the
// script spells the file the typed location names and goes there.  Every replacement
// is made in one pass, because the template is a file a reader can open through this
// tool and a second pass would substitute the stylesheet into its listing.  A site
// draws no help button, since the manual describes keys a browser lacks.
static tempstr HtmlFill(algo::strptr title, algo::strptr text, algo::strptr crumb, algo::strptr nav, algo::strptr body) {
    vrfy(algo::FileQ("www/doc/page.html") && algo::FileQ("www/doc/doc.css") && algo::FileQ("www/doc/site.css") && algo::FileQ("www/doc/doc.js"),
         "doc.notemplate  comment:'www/doc/page.html, www/doc/doc.css, www/doc/site.css and www/doc/doc.js are read"
         " from the top of the checkout; run this from there'");
    tempstr home(doc::Href("txt/README.md"));
    tempstr help(doc::Href("txt/exe/doc/README.md"));
    tempstr action(doc::UrlRoot());
    tempstr commit;
    tempstr gitref;
    tempstr year;
    ReadFoot(commit, gitref, year);
    tempstr style(Htmlstyle());
    tempstr script(Htmlscript());
    tempstr templ(algo::FileToString("www/doc/page.html", algo::FileFlags()));
    tempstr ret;
    int i = 0;
    while (i < ch_N(templ)) {
        int open = algo::FindStr(doc::RestFrom(templ, i), "{{");
        int at = open < 0 ? ch_N(templ) : i + open;
        int close = open < 0 ? -1 : algo::FindStr(doc::RestFrom(templ, at), "}}");
        algo::strptr name = close < 0 ? algo::strptr() : algo::strptr(templ.ch_elems + at + 2, close - 2);
        ret << algo::strptr(templ.ch_elems + i, at - i);
        if (name == "title") {
            algo::strptr_PrintHtml(title, ret);
        } else if (name == "style") {
            ret << style;
        } else if (name == "script") {
            ret << script;
        } else if (name == "home") {
            algo::strptr_PrintHtml(home, ret);
        } else if (name == "help") {
            algo::strptr_PrintHtml(help, ret);
        } else if (name == "helpbtn") {
            if (ch_N(doc::_db.cmdline.site) == 0) {
                ret << "<a class=\"help\" href=\"";
                algo::strptr_PrintHtml(help, ret);
                ret << "\">help</a>";
            }
        } else if (name == "action") {
            algo::strptr_PrintHtml(action, ret);
        } else if (name == "site") {
            if (ch_N(doc::_db.cmdline.site) > 0) {
                ret << " data-site=\"\"";
            }
        } else if (name == "query") {
            algo::strptr_PrintHtml(text, ret);
        } else if (name == "shown") {
            ret << crumb;
        } else if (name == "nav") {
            ret << nav;
        } else if (name == "body") {
            ret << body;
        } else if (name == "commit") {
            algo::strptr_PrintHtml(commit, ret);
        } else if (name == "gitref") {
            algo::strptr_PrintHtml(gitref, ret);
        } else if (name == "year") {
            algo::strptr_PrintHtml(year, ret);
        } else if (close >= 0) {
            ret << algo::strptr(templ.ch_elems + at, close + 2);
        }
        i = close < 0 ? ch_N(templ) : at + close + 2;
    }
    return ret;
}

// Return the page for location LOC.
tempstr doc::HtmlPage(algo::strptr loc) {
    tempstr body;
    doc::HtmlBody(body, loc);
    return HtmlFill(loc, doc::PageText(loc), HtmlShown(loc), HtmlNav(loc), body);
}

// Return the page for a location LOC this server does not answer for.  A reader
// following a stale link gets the usual header, search box and buttons, with a body
// saying this thing is not there, so the next try is a keystroke away.  The location
// is taken as text and dispatched on by nothing, like the candidate page.
tempstr doc::HtmlMiss(algo::strptr loc) {
    tempstr shown;
    tempstr body;
    algo::strptr_PrintHtml(loc, shown);
    body << "<p class=\"note\"><span class=\"miss\">404 &mdash; this page doesn't exist</span></p>\n";
    return HtmlFill(loc, loc, shown, HtmlNav("miss"), body);
}

// Return the page offering what the key KEY could have meant.  It takes a key and
// not a location, because a key is what a visitor typed and every body branch reads
// something.  The body is the candidate list and its breadcrumb is the key as text.
tempstr doc::HtmlFind(algo::strptr key) {
    tempstr shown;
    tempstr body;
    algo::strptr_PrintHtml(key, shown);
    PutMatch(body, key);
    return HtmlFill(key, key, shown, HtmlNav("find"), body);
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------

// Return the full name of the table HEAD names, which is HEAD itself when it is already
// one.  acr takes a table's short name as readily as its full one, and a document cites
// whichever it pleases.
static tempstr ExpandTableName(algo::strptr head) {
    doc::FSsimfile *ssimfile = algo::FindChar(head, '.') < 0 ? doc::ind_ssimfile_ctype_Find(head) : NULL;
    tempstr ret;
    ret << (ssimfile ? algo::strptr(ssimfile->ssimfile) : head);
    return ret;
}

// -----------------------------------------------------------------------------

// Return true when a site holds a page for location LOC.  A site holds three kinds:
// a document of the tree, a directory of documents, and a page doc writes about a
// named thing (a namespace, ctype, function or message).  Each is drawn from a table,
// so the set is finite and the walk ends.  A source file is left out on size: sixteen
// hundred of them are three hundred megabytes against a hundred and fifty for the
// documentation, so a link into a source reads as its path and `doc` opens the file.
// A site publishes tables and not rows.  `dmmeta.field:%` is one of six hundred table
// pages; admitting rows means thirty-four thousand pages, eight hundred megabytes and
// ten minutes of twenty cores, for queries a reader can ask directly.  Prose such as
// `accesspath:<regx>`, `dev.targsrc:<target>/<regex>` or a bare `code:` reads as a
// location and names none, and a server answers it with a page that says so.  So the
// spelling must hold up: no angle bracket, something after a colon, and a word before
// it that doc answers for or a table that exists.
static bool SiteAdmitQ(algo::strptr loc) {
    algo::strptr head = Pathcomp(loc, ":LL");
    algo::strptr arg = doc::RestFrom(loc, ch_N(head) + 1);
    bool spelled = ch_N(loc) > 0 && algo::FindChar(loc, '<') < 0 && algo::FindChar(loc, '>') < 0;
    bool colon = ch_N(head) < ch_N(loc) && ch_N(arg) > 0;
    bool word = colon && ch_N(doc::ViewWord(loc)) > 0;
    bool table = algo::FindChar(arg, '%') >= 0;
    bool query = colon && table && doc::ind_ssimfile_Find(ExpandTableName(head)) != NULL;
    bool dir = doc::DirQ(loc);
    bool file = EndsWithQ(loc, ".md") && doc::ind_gitfile_Find(loc) != NULL;
    return spelled && (word || query || dir || file);
}

// -----------------------------------------------------------------------------

// Return true when the site writes LOC and admits nothing LOC links to.  A page of
// records links to more records, and following them reaches every record a document
// can reach, which renders the database against itself.  So a page of records is a
// leaf: the site carries the ones the documentation points at, and `doc` answers
// anything further.  A word of the vocabulary is no leaf despite its colon, because
// `ns:acr` and `ctype:dmmeta.Ctype` are pages about one named thing.
static bool SiteLeafQ(algo::strptr loc) {
    return doc::QueryQ(loc) && ch_N(doc::ViewWord(loc)) == 0;
}


// -----------------------------------------------------------------------------

// Admit location LOC into the site being written.  Every link on every page reaches
// this, so the site holds what its pages cite.  An admitted location is left alone,
// so each page is read once and the walk ends.  A leaf's citations are refused here,
// the one place that knows which page the link is written on.
void doc::SiteRef(algo::strptr loc) {
    if (doc::SiteciteQ(loc)) {
        doc::SiteSeed(loc);
    }
}

// -----------------------------------------------------------------------------

// Put location LOC into the site whether the closure rule would have admitted it or
// not.  SiteAdmitQ decides what a site reaches, and the caller decides what it starts
// from: `doc dmmeta.ctype:doc.FSitepage -site:<dir>` asks for that page, and an empty
// directory would refuse the request.  The rule governs only what a seed leads to.
void doc::SiteSeed(algo::strptr loc) {
    if (ch_N(loc) > 0 && !doc::ind_sitepage_Find(loc)) {
        doc::FSitepage &sitepage = doc::sitepage_Alloc();
        sitepage.loc = loc;
        sitepage.leaf = SiteLeafQ(loc);
        (void)doc::sitepage_XrefMaybe(sitepage);
    }
}

// -----------------------------------------------------------------------------

// Return true when a page of the site may link to location LOC.  The site is written
// as the walk goes, so a page cites locations the walk has not reached.  The test is
// the predicate and not the set, because a location the site admits will be written
// before the run ends.  The citing page decides too: a page of records admits
// nothing, so none of its locations may be a link.  That page comes from a field the
// writer sets and not from the location being drawn, because a comptest's page draws
// its driver function's source inside itself, and a leaf would stop being one
// halfway down.
bool doc::SiteciteQ(algo::strptr loc) {
    return !doc::_db.siteleaf && SiteAdmitQ(loc);
}

// -----------------------------------------------------------------------------


// -----------------------------------------------------------------------------

// Return the file name a URL written by this run names, relative to the site root, or
// nothing when the URL leads outside the site.  The server prefix comes off first.  A
// web address, a mail address and a bare fragment lead elsewhere.  The flags and the
// fragment are no part of the file name, so they come off.
static tempstr SiteUrlfile(algo::strptr href) {
    tempstr base(UrlBase());
    bool inside = ch_N(href) >= ch_N(base) && algo::strptr(href.elems, ch_N(base)) == algo::strptr(base);
    algo::strptr rest = inside ? doc::RestFrom(href, ch_N(base)) : algo::strptr();
    algo::strptr path = Pathcomp(Pathcomp(rest, "#LL"), "?LL");
    tempstr ret;
    if (ch_N(path) > 1 && path.elems[0] == '/') {
        ret << SiteUnuri(doc::RestFrom(path, 1));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Read every page of the site under DIR back and report the links that name no file
// of it.  The walk and the link test share one predicate, so a link out of the site
// cannot be written; this check confirms the two agree, and it needs no acr run.  The
// index behind the home button and the manual behind the help button belong to the
// full site, so a site seeded from one document reports both.  A page the walk
// admitted and no file exists for must fail the run, because a child that dies writes
// no page and names no location, and the site comes out smaller with no sign.
static void SiteVerify(algo::strptr dir) {
    ind_beg(doc::_db_sitepage_curs, sitepage, doc::_db) {
        tempstr path;
        path << dir << "/" << UrlLeaf(sitepage.loc);
        if (!algo::FileQ(path)) {
            prerr("doc.sitemiss" << Keyval("loc", sitepage.loc) << Keyval("file", path)
                  << Keyval("comment", "the process drawing this page did not write it"));
            algo_lib::_db.exit_code = 1;
        }
        tempstr text(algo::FileToString(path, algo::FileFlags()));
        int i = 0;
        while (i < ch_N(text)) {
            int at = algo::FindStr(doc::RestFrom(text, i), "href=\"");
            int open = at < 0 ? ch_N(text) : i + at + 6;
            int shut = at < 0 ? -1 : algo::FindChar(doc::RestFrom(text, open), '"');
            algo::strptr href = shut < 0 ? algo::strptr() : algo::strptr(text.ch_elems + open, shut);
            tempstr file(SiteUrlfile(href));
            bool named = ch_N(file) > 0 && !algo::FileQ(tempstr() << dir << "/" << file);
            if (named && !doc::ind_loose_Find(file)) {
                doc::FLoose &loose = doc::loose_Alloc();
                loose.file = file;
                (void)doc::loose_XrefMaybe(loose);
            }
            i = shut < 0 ? ch_N(text) : open + shut;
        }
    }ind_end;
    ind_beg(doc::_db_loose_curs, loose, doc::_db) {
        prlog("doc.siteloose" << Keyval("file", loose.file));
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return the chunk of the round dealt to process AT, growing the set of them as needed.
static doc::FSitechunk &SiteChunk(int at) {
    while (doc::sitechunk_N() <= at) {
        doc::FSitechunk &fresh = doc::sitechunk_Alloc();
        (void)fresh;
    }
    return *doc::sitechunk_Find(at);
}

// -----------------------------------------------------------------------------

// Create the directories under DIR that the page LEAF of the site sits in.  A leaf is
// a URL path whose only separator is a slash, so the directories are made one slash at
// a time and a backslash stays a character of the file name.  apm's page
// `dev.tool_opt:%/\%-%.html` has a backslash, which algo's path functions read as a
// separator, so the mkdir failed and the drawing process died.  A directory that
// cannot be made is reported and the walk goes on, as for a page that cannot be saved.
static void SiteMkdir(algo::strptr dir, algo::strptr leaf) {
    frep_(i, ch_N(leaf)) {
        if (leaf.elems[i] == '/') {
            tempstr sub;
            sub << dir << "/" << algo::FirstN(leaf, i);
            bool ok = mkdir(Zeroterm(sub), 0755) == 0;
            ok |= errno == EEXIST;
            if (!ok) {
                prerr("doc.sitedir" << Keyval("dir", sub) << Keyval("err", strerror(errno))
                      << Keyval("comment", "could not make a directory of the site"));
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Draw every location named in the file LIST, and print the locations they link.  A
// site is thousands of pages, each running acr, src_ed or amc_vis, so drawing
// several at once uses the idle cores.  A child is doc drawing the page the ordinary
// way, because a page's tools are its own business, and it owes the parent the
// locations its pages named.  A child gets many locations, so the tables it resolves
// keys against load once per process.
void doc::WriteSitelist(algo::strptr dir, algo::strptr list) {
    ind_beg(algo::FileLine_curs, loc, list) {
        tempstr leaf(UrlLeaf(loc));
        tempstr path;
        path << dir << "/" << leaf;
        doc::_db.siteleaf = SiteLeafQ(loc);
        SiteMkdir(dir, leaf);
        algo::SaveFile(doc::HtmlPage(loc), path, "doc.sitepage", "could not write a page of the site");
    }ind_end;
    ind_beg(doc::_db_sitepage_curs, sitepage, doc::_db) {
        report::Siteref siteref;
        siteref.loc = sitepage.loc;
        prlog(siteref);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Draw the next NJOB pages of the walk, each in its own process, and admit what they
// linked.  Each child writes its own files and reports the locations it named, so the
// set closes as with one process.  A child that dies leaves its page and every later
// page of its chunk unwritten and names no location, and SiteVerify reports each
// missing page.  The parent prints every line a child wrote that is not a location,
// so the error that killed the child sits above the pages it explains.  A round is
// dealt round-robin, because page costs differ tenfold and consecutive blocks would
// hand one process every expensive page.
static void SiteBatch(algo::strptr dir, int njob) {
    tempstr fetch;
    fetch << dir << ".fetch";
    algo::CreateDirRecurse(fetch);
    int nchunk = 0;
    int n = 0;
    while (n < njob * 64 && !doc::zd_sitetodo_EmptyQ()) {
        doc::FSitepage &sitepage = *doc::zd_sitetodo_RemoveFirst();
        doc::FSitechunk &sitechunk = SiteChunk(n % njob);
        sitechunk.loc << sitepage.loc << "\n";
        nchunk = i32_Max(nchunk, n % njob + 1);
        n += 1;
    }
    tempstr run;
    frep_(i, nchunk) {
        tempstr listfile;
        listfile << fetch << "/list." << i;
        algo::SaveFile(SiteChunk(i).loc, listfile, "doc.sitebatch", "could not write a chunk of the round");
        command::doc child;
        child.in = doc::_db.cmdline.in;
        child.site = doc::_db.cmdline.site;
        child.server = doc::_db.cmdline.server;
        child.sitelist = listfile;
        child.pager = false;
        run << command::doc_ToCmdline(child) << " > " << fetch << "/out." << i << " 2>&1 &\n";
    }
    if (nchunk > 0) {
        run << "wait\n";
        tempstr cmdline;
        cmdline << "bash -c " << algo::strptr_ToBash(run);
        (void)algo::SysCmd(cmdline, algo::FailokQ(true), algo::DryrunQ(false));
        frep_(i, nchunk) {
            tempstr slot;
            slot << fetch << "/out." << i;
            ind_beg(algo::FileLine_curs, line, slot) {
                report::Siteref siteref;
                if (report::Siteref_ReadStrptrMaybe(siteref, line)) {
                    doc::SiteRef(siteref.loc);
                } else {
                    prerr(line);
                }
            }ind_end;
            ch_RemoveAll(SiteChunk(i).loc);
        }
    }
}

// -----------------------------------------------------------------------------

// Write the site rooted at DIR, seeded from SEED, or from every document of the tree
// when SEED is empty, with the two stylesheets its pages link.  A static host resolves
// no keys, so a site is a closed set where every link names a file that is here.  The
// set is found by reading a page and admitting the locations it links until nothing
// new turns up.  A page is written as it is read, because SiteciteQ decides from the
// location alone whether a page may link to it.  The walk keeps a list, so a citation
// chain of any length costs no stack.  A seed of one document tests the walk
// affordably, since the whole tree is thousands of pages that fork acr.  The page a
// server answers a missing location with is written as 404.html at the root, so a
// typed key the site lacks, such as a tool's bare name, lands on this tool's page with
// the box in front.
void doc::WriteSite(algo::strptr dir, algo::strptr seed) {
    algo::CreateDirRecurse(dir);
    algo::SaveFile(algo::FileToString("www/doc/doc.css", algo::FileFlags()), tempstr() << dir << "/doc.css",
                   "doc.sitecss", "could not write the stylesheet");
    algo::SaveFile(algo::FileToString("www/doc/site.css", algo::FileFlags()), tempstr() << dir << "/site.css",
                   "doc.sitecss", "could not write the stylesheet");
    algo::SaveFile(algo::FileToString("www/doc/doc.js", algo::FileFlags()), tempstr() << dir << "/doc.js",
                   "doc.sitejs", "could not write the script");
    algo::strptr root = ch_N(seed) > 0 ? seed : algo::strptr("txt/README.md");
    doc::SiteSeed(root);
    if (ch_N(seed) == 0) {
        ind_beg(doc::_db_readmefile_curs, readmefile, doc::_db) {
            doc::SiteRef(readmefile.gitfile);
        }ind_end;
    }
    int njob = doc::_db.cmdline.maxjobs;
    if (njob <= 0) {
        njob = i32_Max(4, int(sysconf(_SC_NPROCESSORS_ONLN)));
    }
    while (!doc::zd_sitetodo_EmptyQ()) {
        SiteBatch(dir, njob);
    }
    tempstr rootfile;
    rootfile << dir << "/" << UrlLeaf(root);
    algo::SaveFile(algo::FileToString(rootfile, algo::FileFlags()), tempstr() << dir << "/index.html",
                   "doc.sitepage", "could not write the site index");
    algo::SaveFile(doc::HtmlMiss(""), tempstr() << dir << "/404.html",
                   "doc.sitepage", "could not write the site's missing page");
    prlog("doc.site" << Keyval("dir", dir) << Keyval("root", root) << Keyval("n_page", doc::sitepage_N()));
    SiteVerify(dir);
}

// -----------------------------------------------------------------------------

// Append S to OUT as the body of a double-quoted TypeScript string.
static void TsEsc(algo::cstring &out, algo::strptr s) {
    frep_(i, elems_N(s)) {
        char ch = s.elems[i];
        if (ch == '\n') {
            out << "\\n";
        } else if (ch == '\r') {
            // a file written on another platform carries these before its line
            // feeds, and they would reach the reader as stray glyphs
        } else {
            if (ch == '"' || ch == '\\') {
                out << '\\';
            }
            out << ch;
        }
    }
}

// -----------------------------------------------------------------------------

// Return the rendered document BODY without the title heading it opens with.  A
// published document starts with its title as an `##` heading, which renders as an
// h2, with an id when an anchor line follows.  A catalog row carries the title beside
// the body, so drawing both would show it twice.  A body that opens another way
// returns whole.
static algo::strptr CatalogBody(algo::strptr body) {
    algo::strptr ret = body;
    bool title = algo::StartsWithQ(body, "<h2>") || algo::StartsWithQ(body, "<h2 ");
    int end = title ? algo::FindStr(body, "</h2>\n") : -1;
    if (end >= 0) {
        ret = algo::RestFrom(body, end + 6);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Write the published documents as two TypeScript modules: the path and title of
// each at PATH, and its rendered body at PATH with `.ts` replaced by `_body.ts`.
// The interface asks on every tile whether a document exists, and draws a body only
// when a reader opens one, so the bodies are a module it loads on demand.  The
// interface shows the same documents as this tool, and rendering them once here
// avoids a second parser giving a plainer page without the frame, line numbers and
// stripes.  The markup carries doc's class names and the interface's stylesheet
// supplies the color.  dev.readmefile.publish chooses the documents, since schema
// references and rule files are of no use to an operator.  A body starts after the
// title heading (CatalogBody).
void doc::WriteCatalog(algo::strptr path) {
    algo::cstring out;
    algo::cstring bodyout;
    out << "// Generated by doc -catalog from the published documents. Do not edit.\n";
    out << "\n";
    out << "export interface DocPage {\n";
    out << "  readonly path: string;\n";
    out << "  readonly title: string;\n";
    out << "}\n";
    out << "\n";
    out << "export const DocPages: { readonly [path: string]: DocPage } = {\n";
    bodyout << "// Generated by doc -catalog from the published documents. Do not edit.\n";
    bodyout << "\n";
    bodyout << "export const DocBodies: { readonly [path: string]: string } = {\n";
    ind_beg(doc::_db_readmefile_curs, readmefile, doc::_db) {
        if (readmefile.publish) {
            algo::cstring body;
            doc::HtmlBody(body, readmefile.gitfile);
            out << "  \"" << readmefile.gitfile << "\": { path: \"" << readmefile.gitfile << "\", title: \"";
            TsEsc(out, readmefile.comment);
            out << "\" },\n";
            bodyout << "  \"" << readmefile.gitfile << "\": \"";
            TsEsc(bodyout, CatalogBody(body));
            bodyout << "\",\n";
        }
    }ind_end;
    out << "};\n";
    bodyout << "};\n";
    tempstr bodypath;
    bodypath << algo::StripExt(path) << "_body" << algo::GetFileExt(path);
    algo::SaveFile(out, path, "doc.catalog", "could not write the document catalog");
    algo::SaveFile(bodyout, bodypath, "doc.catalog", "could not write the document bodies");
}
