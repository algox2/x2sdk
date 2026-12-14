// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2012 AlgoEngineering LLC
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: amc_vis (exe) -- Draw access path diagrams
// Exceptions: yes
// Source: cpp/amc/amc_vis.cpp
//
// Visualize ctype graph

#include "include/algo.h"
#include "include/gen/amc_vis_gen.h"
#include "include/gen/amc_vis_gen.inl.h"
#include <sys/ioctl.h>
#include <unistd.h>

FILE *_pager=NULL;
static void StartPager() {
    if (!_pager) {
        _pager = popen("less -n -S -R -P '%lb lines, %pb%% done.'", "w");
        if (_pager) {
            dup2(fileno(_pager),STDOUT_FILENO);
        }
    }
}
static void StopPager() {
    if (_pager) {
        close(STDOUT_FILENO);// without this, pager hangs
        pclose(_pager);
        _pager=NULL;
    }
}

// -----------------------------------------------------------------------------

// schedule a before b
static void MakeABeforeB(amc_vis::FLink &a, amc_vis::FLink &b) {
    amc_vis::FLinkdep &linkdep = amc_vis::linkdep_Alloc();
    linkdep.p_link_from     = &a;
    linkdep.p_link_to       = &b;
    vrfy(amc_vis::linkdep_XrefMaybe(linkdep), algo_lib::_db.errtext);
}

// -----------------------------------------------------------------------------

// Give each access path 1 row: set FLink.outrow for all existing links.
static void Main_RowLayout() {
    // count # incoming links for each link
    ind_beg(amc_vis::_db_link_curs, link, amc_vis::_db) {
        // The more incoming links a column has, the sooner to schedule its rows, to clear it out
        // of the way.
        link.linkkey.colweight = -(zd_link_out_N(*link.p_node2) + zd_link_in_N(*link.p_node2));
        ind_beg(amc_vis::link_zd_linkdep_out_curs, linkdep, link) {
            linkdep.p_link_to->linkkey.n_link_in++;
        }ind_end;
    }ind_end;

    ind_beg(amc_vis::_db_link_curs, link, amc_vis::_db) {
        amc_vis::bh_link_Reheap(link);
    }ind_end;

    // topologically sort fields! create final sorted list of links
    int nextrow = 0;
    while (amc_vis::FLink *link = amc_vis::bh_link_RemoveFirst()) {
        link->outrow = nextrow++;
        amc_vis::c_linklist_Insert(*link);
        // schedule rest sooner
        // Reheap inserts a link the heap lacks, so each reheap below is of a link still in it:
        // a link placed already comes back on a cycle (OTLP AnyValue through ArrayValue), and
        // the loop would never end
        if (link == link->p_node2->c_top) {
            if (bh_link_InBheapQ(*link->p_node2->c_bottom)) {
                amc_vis::bh_link_Reheap(*link->p_node2->c_bottom);
            }
            ind_beg(amc_vis::node_zd_link_out_curs, out, *link->p_node2) if (bh_link_InBheapQ(out)) {
                out.linkkey.samecol --;
                amc_vis::bh_link_Reheap(out);
            }ind_end;
            ind_beg(amc_vis::node_zd_link_in_curs, prior, *link->p_node2) if (bh_link_InBheapQ(prior)) {
                prior.linkkey.samecol--;
                amc_vis::bh_link_Reheap(prior);
            }ind_end;
        }
        // reduce dependency count for target columns
        ind_beg(amc_vis::link_zd_linkdep_out_curs, from, *link) if (bh_link_InBheapQ(*from.p_link_to)) {
            from.p_link_to->linkkey.n_link_in--;
            amc_vis::bh_link_Reheap(*from.p_link_to);
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Compute the X position (column) for node NODE, whose rows (top, bottom) are already
// computed, so that it overlaps no existing label.
static i32 ComputeXpos(amc_vis::FNode *node) {
    i32 xpos = 0;
    if (amc_vis::_db.cmdline.render) {// save time if not rendering...
        ind_beg(amc_vis::node_zd_link_in_curs, link, *node) if (link.p_node1 != node) {
            int newpos = i32_Max(xpos, link.p_node1->xpos + i32_Max(ch_N(link.label1), ch_N(link.label2)) + 4);
            xpos = newpos;
        }ind_end;
        ind_beg(amc_vis::_db_node_curs, prior, amc_vis::_db) if (&prior != node && !bh_node_InBheapQ(prior)) {
            // place this column to the right of any column which overlaps it
            if (i32_Max(prior.c_top->outrow, node->c_top->outrow) < i32_Min(prior.c_bottom->outrow, node->c_bottom->outrow)) {
                i32 nodewid=ch_N(prior.label);
                ind_beg(amc_vis::node_zd_link_out_curs, link, prior) {
                    nodewid = i32_Max(nodewid, ch_N(link.label1));
                }ind_end;
                int newpos = i32_Max(xpos, prior.xpos + nodewid + 4);
                xpos = newpos;
            }
        }ind_end;
    }
    return xpos;
}

// -----------------------------------------------------------------------------

static void ShowCircular(amc_vis::FNode *node, int level) {
    ind_beg(amc_vis::node_zd_nodedep_in_curs,nodedep,*node) if (nodedep.p_node1->nodekey.n_ct_in>0){
        amc_vis::FNode *left = nodedep.p_node1;
        amc_vis::FNode *right = nodedep.p_node2;// node itself
        tempstr msg;
        char_PrintNTimes(' ',msg,level*4);
        msg << "amc_vis.circdep"
            <<Keyval("level", level)
            <<Keyval("left",left->node)
            <<Keyval("right",node->node)
            <<Keyval("field",tempstr()<<(nodedep.up ? right:left)->node<<"."<<nodedep.name)
            <<Keyval("reftype",nodedep.reftype)
            <<Keyval("left_nodekey", left->nodekey);
        prlog(msg);
        if (level<3) {
            ShowCircular(left,level+1);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Check whether the dependency NODEDEP orders its types under -check: a Tary holds its
// elements by pointer, so a cycle through one is legal C++, as amc's CopyPrivQ accepts it.
static bool CheckDepQ(amc_vis::FNodedep &nodedep) {
    return !amc_vis::_db.cmdline.check || nodedep.reftype != dmmeta_Reftype_reftype_Tary;
}

// Check whether the reference indicates a dependency between types for column layout.
static bool DepRefQ(amc_vis::FField &field) {
    return field.p_arg != field.p_ctype
        && field.reftype != dmmeta_Reftype_reftype_Regx
        && field.reftype != dmmeta_Reftype_reftype_Base
        && field.reftype != dmmeta_Reftype_reftype_RegxSql
        && field.reftype != dmmeta_Reftype_reftype_Hook;
}

// -----------------------------------------------------------------------------

static void Main_ColLayout() {
    // Column layout phase: create an edge from source ctype to target ctype for each field.
    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        ind_beg(amc_vis::ctype_c_field_curs, field, *node.p_ctype) {
            amc_vis::FNode *node_to = amc_vis::ind_node_Find(field.arg);
            if (node_to != NULL && DepRefQ(field)) {
                amc_vis::FNodedep &nodedep = amc_vis::nodedep_Alloc();
                nodedep.name       = name_Get(field);
                nodedep.reftype    = field.reftype;
                nodedep.up         = field.p_reftype->up;
                nodedep.p_node1    = nodedep.up ? node_to : &node;
                nodedep.p_node2    = nodedep.up ? &node : node_to;
                verblog("amc_vis.nodedep"
                        <<Keyval("nodedep",tempstr()<<nodedep.p_node1->node<<"/"<<nodedep.p_node2->node)
                        <<Keyval("sourcefield",field.field));
                vrfy(amc_vis::nodedep_XrefMaybe(nodedep), algo_lib::_db.errtext);
            }
        }ind_end;
    }ind_end;

    // Construct a heap of entities keyed by the number of incoming edges.  Do not assign
    // the count to the link list, because the count changes while the list stays.
    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        ind_beg(amc_vis::node_zd_nodedep_out_curs, nodedep, node) if (CheckDepQ(nodedep)) {
            nodedep.p_node2->nodekey.n_ct_in++;
        }ind_end;
    }ind_end;

    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        amc_vis::bh_node_Reheap(node);
    }ind_end;

    // Allocate a column for each node: try columns from left to right and take one with no
    // overlap, starting at the rightmost column of one of the referrers.
    int nerr=0;
    while (amc_vis::FNode *node = amc_vis::bh_node_RemoveFirst()) {
        if (node->nodekey.n_ct_in > 0 && amc_vis::_db.cmdline.check) {
            ShowCircular(node,0);
            nerr++;
            prlog("");
        }
        node->xpos = ComputeXpos(node);
        // Reduce the dependency count for target columns.
        ind_beg(amc_vis::node_zd_nodedep_out_curs, nodedep, *node) if (amc_vis::bh_node_InBheapQ(*nodedep.p_node2) && CheckDepQ(nodedep)) {
            nodedep.p_node2->nodekey.n_ct_in--;
            amc_vis::bh_node_Reheap(*nodedep.p_node2);
        }ind_end;
    }

    if (nerr) {
        algo_lib::_db.exit_code=1;
        prlog("amc_vis.circular_dependency"
              <<Keyval("comment","Please examine above text and resolve circular dependencies (renaming Upptr->Ptr, etc)"));
    }
}

// -----------------------------------------------------------------------------

static void Main_Render() {
    // compute max # rows
    int max_rows = 0;
    int screen_wid = 0;
    ind_beg(amc_vis::_db_c_linklist_curs, link, amc_vis::_db) {
        max_rows = u32_Max(max_rows, link.outrow+1);
        screen_wid = i32_Max(screen_wid, link.p_node1->xpos + ch_N(link.label1) + 2);
        screen_wid = i32_Max(screen_wid, link.p_node2->xpos + ch_N(link.label2) + 2);
    }ind_end;

    // Create rows; each row is an array of chars.
    while (amc_vis::outrow_N() < max_rows) {
        amc_vis::FOutrow &outrow = amc_vis::outrow_Alloc();
        vrfy(amc_vis::outrow_XrefMaybe(outrow), algo_lib::_db.errtext);
        amc_vis::text_Reserve(outrow, screen_wid);
        outrow.text_n = screen_wid;
        Fill(text_Getary(outrow), u16(' '));
    }

    // Draw arrows, which go left or right between columns.
    ind_beg(amc_vis::_db_c_linklist_curs, link, amc_vis::_db) if (link.p_node2 != link.p_node1) {
        algo::aryptr<u16> line = text_Getary(amc_vis::outrow_qFind(link.outrow));

        bool rtol = link.p_node1->xpos > link.p_node2->xpos;
        u16 arrow = (rtol ? '<' : '>') | link.p_node2->p_ctype->color;
        int left = link.p_node1->xpos;
        int right = link.p_node2->xpos;
        if (rtol) {
            left = link.p_node2->xpos+1;
            right = link.p_node1->xpos;
        }
        for (int i = left; i < right; i++) {
            line[i] = ('-') | link.p_node2->p_ctype->color;
        }
        if (rtol) {
            line[left] = arrow;
        } else {
            line[right-1] = arrow;
        }
    }ind_end;

    // render boxes -- for each node, extending from opener to bottom fields
    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        amc_vis::FLink &top = *node.c_top;
        amc_vis::FLink &bot = *node.c_bottom;
        int left = node.xpos;
        // draw the box
        for (int y = top.outrow; y <= bot.outrow; y++) {
            amc_vis::FOutrow &outrow = amc_vis::outrow_qFind(y);
            text_qFind(outrow, left) = node.p_ctype->color | (y == top.outrow ? '/' : y == bot.outrow ? '-' : '|');
        }
    }ind_end;

    ind_beg(amc_vis::_db_c_linklist_curs, link, amc_vis::_db) {
        algo::aryptr<u16> line = text_Getary(amc_vis::outrow_qFind(link.outrow));

        // render left label
        if (link.p_node1 && link.p_node1 != link.p_node2) {
            int xleft = link.p_node1->xpos;
            strptr s = link.label1;
            frep_(i,elems_N(s)) {
                line[xleft + 1 + i] = s[i];
            }
        }
        // render right label
        if (link.p_node2) {
            int xleft = link.p_node2->xpos;
            strptr s = link.label2;
            frep_(i,elems_N(s)) {
                line[xleft + 2 + i] = link.p_node2->p_ctype->color | s[i];
            }
        }
    }ind_end;

    // automatically use pager if the output is too big
    if (amc_vis::_db.hastty && (amc_vis::outrow_N() > amc_vis::_db.term_hei || screen_wid > amc_vis::_db.term_wid)) {
        StartPager();
    }

    ind_beg(amc_vis::_db_outrow_curs, outrow, amc_vis::_db) {
        // Translate outrow to string, applying color
        tempstr str;
        algo::aryptr<u16> line = text_Getary(outrow);
        int last_color=0;
        for (int i=0; i<line.n_elems; i++) {
            int color=amc_vis::_db.usecolor ? (line.elems[i]>>8) : 0;
            char ch=line.elems[i]&0xff;
            if (color != last_color) {
                str << "\033["<<color<<"m";
                last_color=color;
            }
            str << ch;
        }
        if (last_color!=0) {
            str << "\033[0m";
        }
        prlog(str);
    }ind_end;
}


// Generate the dot file: each node becomes a dot graph node.
static void Main_GenerateDot() {
    cstring out;
    out << "digraph { \n";
    out << " rankdir=LR;\n";
    out << " ranksep=\"2.0\";\n";
    out << " splines=\"true\";\n";
    out << " size=\"50,30\";\n";
    out << " node [fontname=\"Courier\", fontcolor=\"#333388\"];\n";
    out << " edge [color=\"#333388\"];\n";

    ind_beg(amc_vis::_db_node_curs, node,amc_vis::_db) {
        out << "  \"" << node.node << "\" [\n";
        out << "   shape=plaintext, \n";
        out << "   label=<\n";
        out << "    <TABLE BORDER=\"0\" CELLBORDER=\"1\" CELLSPACING=\"0\" COLOR=\"#bbbbbb\">\n";

        // header -- name of the node
        out << "     <TR><TD PORT=";
        strptr_PrintDot(node.node, out);
        out << ">";
        strptr_PrintXml(node.node, out, false);
        out << "</TD></TR>\n";

        ind_beg(amc_vis::node_zd_link_out_curs, link, node) if (ch_N(link.label1) > 0) {
            strptr label = link.label1;//link.p_node1 == &node ? strptr(link.label1) : strptr(link.label2);
            out << "     <TR><TD PORT=";
            strptr_PrintDot(label, out);
            out << ">";
            strptr_PrintXml(label, out, false);
            out << "</TD></TR>\n";
        }ind_end;
        out << "    </TABLE>\n";
        out << "   >\n";
        out << " ];\n";
    }ind_end;

    ind_beg(amc_vis::_db_link_curs, link, amc_vis::_db) if (link.p_node1 != link.p_node2) {
        amc_vis::FNode *node1 = link.p_node1;
        amc_vis::FNode *node2 = link.p_node2;
        strptr label1 = link.label1;
        strptr label2 = link.label2;
        if (link.upptr) {
            algo::TSwap(node1,node2);
            algo::TSwap(label1,label2);
        }
        out << " ";
        strptr_PrintDot(node1->node, out);
        out << ":";
        strptr_PrintDot(label1, out);
        out << " -> ";
        strptr_PrintDot(node2->node, out);
        if (elems_N(label2) > 0 && node2->c_top != &link) {
            out << ":";
            strptr_PrintDot(label2, out);
        }
        out << "[";
        algo::ListSep ls(";");
        if (link.upptr) {
            out << "dir=back";
        }
        out << "]";
        // if (elems_N(link.label)) {
        //     out << "[label=";
        //     strptr_PrintDot(link.label, out);
        //     out << "]";
        // }
        out << ";";
        out << eol;
    }ind_end;

    out << "}\n";
    verblog(out);
    StringToFile(out, amc_vis::_db.cmdline.dot, algo_FileFlags__throw);
    tempstr svg;
    svg << StripExt(amc_vis::_db.cmdline.dot) << ".svg";
    SysCmd(tempstr() << "dot -Tsvg -o "<<svg<<" "<<amc_vis::_db.cmdline.dot, FailokQ(true), DryrunQ(false));
    prerr("amc_vis.dot"
          <<Keyval("out_dot",amc_vis::_db.cmdline.dot)
          <<Keyval("out_svg",svg));
}

// -----------------------------------------------------------------------------

void amc_vis::Main() {
    // determine terminal size
    _db.hastty = isatty(1);
    if (_db.hastty) {
        struct winsize w;
        ioctl(1, TIOCGWINSZ, &w);
        _db.term_wid = w.ws_col;
        _db.term_hei = w.ws_row;
        _db.usecolor = true;
    } else {
        _db.term_wid = INT_MAX;
        _db.term_hei = INT_MAX;
    }

    // mark ctypes as selected
    ind_beg(amc_vis::_db_ctype_curs, ctype, amc_vis::_db) if (Regx_Match(amc_vis::_db.cmdline.ctype, strptr(ctype.ctype))) {
        ctype.userselect=true;
        if (_db.usecolor) {
            // 30:black 31:red 32:green 33:yellow 34:blue 35:magenta 36:cyan 37:white reset:0
            ctype.color=35<<8;
        }
        zd_select_Insert(ctype);
    }ind_end;

    // only a single ctype passed? make ourselves useful and extend the selection
    if (zd_select_N()==1) {
        _db.cmdline.xref=true;
    }

    // select all reachable ctypes
    if (amc_vis::_db.cmdline.xref) {
        ind_beg(amc_vis::_db_ctype_curs, ctype, amc_vis::_db) if (Regx_Match(amc_vis::_db.cmdline.ctype, strptr(ctype.ctype))) {
            ind_beg(amc_vis::ctype_c_field_curs, field, ctype) {
                bool select  = amc_vis::_db.cmdline.xns ? ns_Get(*field.p_arg)!="" : ns_Get(*field.p_arg) == ns_Get(ctype);
                if (select) {
                    zd_select_Insert(*field.p_arg);
                }
            }ind_end;
            // add the global object
            if (amc_vis::FCtype *db=ind_ctype_Find(dmmeta::Ctype_Concat_ns_name(ns_Get(ctype),"FDb"))) {
                zd_select_Insert(*db);
            }
        }ind_end;
    }

    // determine which ctypes are inputs
    ind_beg(amc_vis::_db_field_curs, field, amc_vis::_db) if (field.c_finput) {
        field.p_arg->isinput = true;
    }ind_end;

    // select all reachable ctypes
    if (amc_vis::_db.cmdline.noinput) {
        ind_beg(amc_vis::_db_ctype_curs, ctype, amc_vis::_db) if (zd_select_InLlistQ(ctype) && ctype.isinput) {
            zd_select_Remove(ctype);
        }ind_end;
    }

    // create a node for each ctype in this namespace.
    ind_beg(amc_vis::_db_zd_select_curs, ctype, amc_vis::_db) {
        amc_vis::FNode &node = amc_vis::node_Alloc();
        node.node       = ctype.ctype;
        node.nodekey.idx = -node.rowid;
        node.label      = ctype.ctype;
        node.p_ctype    = &ctype;
        vrfy(amc_vis::node_XrefMaybe(node), algo_lib::_db.errtext);
    }ind_end;

    // Find creation paths; there can be more than one.
    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        ind_beg(amc_vis::ctype_c_field_curs, field, *node.p_ctype) {
            amc_vis::FNode *thatnode = amc_vis::ind_node_Find(field.arg);
            if (thatnode && &node != thatnode && !thatnode->c_top && field.p_reftype->isval) {
                amc_vis::FLink &link = amc_vis::link_Alloc();
                link.p_node1 = &node;
                link.p_node2 = thatnode;
                link.link    = thatnode->node;
                link.label1  = tempstr() << field.reftype << " "<<name_Get(field);
                link.label2  = thatnode->node;
                vrfy(amc_vis::link_XrefMaybe(link), algo_lib::_db.errtext);
                thatnode->c_top = &link;
            }
        }ind_end;
    }ind_end;

    // create top and bottom fields for each node (if not already there).
    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        if (!node.c_top) {
            amc_vis::FLink &link = amc_vis::link_Alloc();
            link.p_node1 = &node;
            link.p_node2 = &node;
            link.link    = node.node;
            link.label2  = node.node;
            vrfy(amc_vis::link_XrefMaybe(link), algo_lib::_db.errtext);
            node.c_top = &link;
        }
        if (!node.c_bottom) {
            amc_vis::FLink &link = amc_vis::link_Alloc();
            link.p_node1 = &node;
            link.p_node2 = &node;
            link.link    = tempstr() << node.node << ".<bottom>";
            vrfy(amc_vis::link_XrefMaybe(link), algo_lib::_db.errtext);
            node.c_bottom = &link;
        }
    }ind_end;

    // Find access paths: create a link for each field that is an x-reference.
    ind_beg(amc_vis::_db_node_curs, node, amc_vis::_db) {
        ind_beg(amc_vis::ctype_c_field_curs, field, *node.p_ctype) {
            amc_vis::FNode *thatnode = amc_vis::ind_node_Find(field.arg);
            if (DepRefQ(field) && thatnode && !field.p_reftype->isval) {
                amc_vis::FLink *link = &amc_vis::link_Alloc();
                link->link           = field.field;
                link->upptr          = field.p_reftype->up;
                link->label1         = tempstr() << field.reftype << " "<<name_Get(field);
                link->p_node1        = &node;
                link->p_node2        = thatnode;
                amc_vis::link_XrefMaybe(*link);
            }
        }ind_end;
    }ind_end;

    // constrain all links to their nodes.
    ind_beg(amc_vis::_db_link_curs, link, amc_vis::_db) {
        if (&link != link.p_node1->c_top) {
            MakeABeforeB(*link.p_node1->c_top, link);
        }
        if (&link != link.p_node1->c_bottom) {
            MakeABeforeB(link, *link.p_node1->c_bottom);
        }
        if (&link != link.p_node2->c_top) {
            MakeABeforeB(*link.p_node2->c_top, link);
        }
        if (&link != link.p_node2->c_bottom) {
            MakeABeforeB(link, *link.p_node2->c_bottom);
        }
    }ind_end;

    if (amc_vis::_db.cmdline.check) {
        amc_vis::_db.cmdline.render=false;
    }

    if (amc_vis::_db.cmdline.check || amc_vis::_db.cmdline.render) {
        Main_RowLayout();
        Main_ColLayout();
    }

    if (ch_N(amc_vis::_db.cmdline.dot) > 0) {
        Main_GenerateDot();
    }

    if (amc_vis::_db.cmdline.render) {
        Main_Render();
    }

    StopPager();
}
