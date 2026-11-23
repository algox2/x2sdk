// Copyright (C) 2024,2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Target: acr (exe) -- Algo Cross-Reference - ssimfile database & update tool
// Exceptions: NO
// Source: cpp/acr/print.cpp -- Code for output
//
// Print records in normalized order: dependency order of their relations, where no
// dependency exists between record keys.  If ns:abc and ctype:xyz.def are selected,
// ns:abc comes first because ctype uses ns.  In tree mode, group all items that share
// the primary key under the parent item, indented.  All "uses" of a record (references
// to its key from a non-pkey attribute) print un-indented.
// Implementation: put the records in a heap and scan it.  First compute a "rank" for
// each ctype, the only key when no other constraint exists.  Then scan all selected
// records once and build Plines (print-line-rec), each with a set of Pdeps, its
// up-links.  Build an inverse index of down-links too, so each line knows its children.
// Enter the plines into a heap keyed by (#up-links, relation rank).  Take a record off
// the top, print it, and reduce the up-link count of its down-links by 1, as in a
// topological sort.

#include "include/acr.h"

// -----------------------------------------------------------------------------

static int GetDepth(acr::PlineKey &key) {
    return -key.negdepth;
}

static void SetDepth(acr::PlineKey &key, int depth) {
    key.negdepth = -depth;
}

// -----------------------------------------------------------------------------

// Show comment for specified ctype (only one)
static void PrintCtypeComments1(acr::FPrint &, algo_lib::FTxttbl &txttbl, acr::FCtype &ctype) {
    if (bool_Update(ctype.cmt_printed,true) && ch_N(ctype.comment)) {
        AddRow(txttbl);
        AddCell(txttbl) << ctype.ctype;
        AddCell(txttbl) << ctype.comment;
    }
}

static void PrintSampleTuple(acr::FCtype &ctype, cstring &out) {
    out << "# e.g. ";
    if (ctype.c_ssimfile) {
        out << ctype.c_ssimfile->ssimfile;
    } else {
        out << ctype.ctype;
    }
    ind_beg(acr::ctype_c_field_curs, field, ctype) if (!field.c_substr) {
        out << Keyval(name_Get(field),"");
    }ind_end;
    out << eol;
}

// Show comments for all ctypes touched by the print context.
static void PrintCtypeComments(acr::FPrint &print) {
    algo_lib::FTxttbl txttbl;
    AddRow(txttbl);
    AddCol(txttbl, "Ctype");
    AddCol(txttbl, "Comment");
    ind_beg(acr::_db_ctype_curs, ctype, acr::_db) {
        ctype.cmt_printed=false;
    }ind_end;
    ind_beg(acr::_db_zd_all_selrec_curs, rec, acr::_db) {
        acr::FCtype &ctype=*rec.p_ctype;
        PrintCtypeComments1(print,txttbl,ctype);
        // recurse one level down -- print comments for fields' args.
        ind_beg(acr::ctype_c_field_curs, field, ctype) {
            PrintCtypeComments1(print, txttbl, *field.p_arg);
        }ind_end;
    }ind_end;
    tempstr out;
    FTxttbl_Print(txttbl,out);
    int nline=0;
    ind_beg(Line_curs,lineiter,out) {
        print.out << "# "<<lineiter << eol;
        nline++;
    }ind_end;
    if (nline) {
        print.out<<eol;
    }
    int nsample=0;
    // Show sample tuples for any ctype where a user may type in a tuple.
    ind_beg(acr::_db_zd_sel_ctype_curs, ctype, acr::_db) {
        if (!zd_selrec_EmptyQ(ctype) || acr::zd_all_selrec_EmptyQ()) {
            PrintSampleTuple(ctype,print.out);
            nsample++;
        }
    }ind_end;
    if (nsample) {
        print.out << eol;
    }
}

// -----------------------------------------------------------------------------

// Show comments for all fields touched by the print context.
static void PrintFieldComments(acr::FPrint &print) {
    algo_lib::FTxttbl txttbl;
    AddRow(txttbl);
    AddCol(txttbl, "Field");
    AddCol(txttbl, "Arg");
    AddCol(txttbl, "Reftype");
    AddCol(txttbl, "Comment");
    ind_beg(acr::_db_ctype_curs, ctype, acr::_db) {
        ctype.cmt_printed=false;
    }ind_end;
    ind_beg(acr::_db_zd_all_selrec_curs, rec,acr::_db) {
        acr::FCtype &ctype=*rec.p_ctype;
        if (bool_Update(ctype.cmt_printed,true)) {
            ind_beg(acr::ctype_c_field_curs, field, ctype) if (!field.c_substr) {
                AddRow(txttbl);
                AddCell(txttbl) << field.field;
                AddCell(txttbl) << field.arg;
                AddCell(txttbl) << field.reftype;
                AddCell(txttbl) << field.comment;
            }ind_end;
        }
    }ind_end;
    if (c_txtrow_N(txttbl) > 1) {
        tempstr out;
        FTxttbl_Print(txttbl,out);
        print.out << eol; // skip a line
        ind_beg(Line_curs,lineiter,out) {
            print.out << "# "<<lineiter<<eol;
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

static int GetAttrWidth(acr::FPrint &print, acr::FField &field) {
    int ret = 0;
    if (print.pretty) {
        algo::Smallstr100 name = name_Get(field);
        acr::FPrintAttr *printattr = acr::ind_printattr_Find(print, name);
        if (printattr) {
            ret = printattr->width;
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Print all attributes of record REC using the schema of REC.P_CTYPE.  Include the
// acr.rowid attribute if PRINT.ROWID is set and records are not sorted by primary key.
static void PrintFields(acr::FPrint &print, cstring &line, acr::FRec &rec)  {
    // print attrs according to schema
    ind_beg(acr::ctype_c_field_curs, field, *rec.p_ctype) {
        if (!field.isfldfunc || (field.c_substr && print.fldfunc)) {
            bool first_field = ind_curs(field).index == 0;
            if (first_field) {
                PrintAttr(line, rec.tuple.head.name, rec.tuple.head.value);
                line << "  ";
            }
            if (!first_field) {
                line << "  ";
            }
            u32 width = GetAttrWidth(print,field);
            int start_col = ch_N(line);
            tempstr attr;
            EvalAttrDflt(rec.tuple, field, attr);
            PrintAttr(line, name_Get(field), attr);
            char_PrintNTimes(' ', line,  width - (ch_N(line) - start_col));
            if (print.rowid && rec.p_ctype->show_rowid && ind_curs(field).index == 0) {
                int idx = ch_N(line);
                PrintAttrSpace(line, "acr.rowid", tempstr()<<rec.sortkey.rowid);
                char_PrintNTimes(' ', line,  18 - (ch_N(line) - idx));
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

static acr::FPdep &CreatePdep(acr::FPline &parent, acr::FPline &child, int lindex) {
    acr::FPdep& pdep = acr::pdep_Alloc();
    pdep.p_parent         = &parent;
    pdep.p_child          = &child;
    pdep.weight = 1;
    pdep.lindex = lindex;
    child.key.alldep    += pdep.weight;
    (void)acr::pdep_XrefMaybe(pdep);
    return pdep;
}

// -----------------------------------------------------------------------------

// Release the dependencies that PLINE holds on its children, which allows printing
// the records that refer to PLINE.
static void ReleaseChildren(acr::FPline &pline) {
    ind_beg(acr::pline_zd_child_curs, pdep,pline) {
        if (bh_pline_InBheapQ(*pdep.p_child)) {
            pdep.p_child->key.alldep    -= pdep.weight;
            if (pdep.lindex==0) {
                SetDepth(pdep.p_child->key, GetDepth(pline.key)+1);
            }
            bh_pline_Reheap(*pdep.p_child);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Initialize the RANK field for every known ctype.  A ctype is ranked once every ctype
// its fields refer to has been, and a field that refers to its own ctype does not
// count.  Say a table of directories names each row's parent directory, and a table of
// grants names a directory.  Counting the parent field, the directory table's count
// would stay at one, tied with the grant table that waits on it, and the tie goes by
// name: grants would print before their directories, and a reader that applies rows in
// printed order drops every grant.  Rows sorted by key come out parent first when the
// self-reference is a prefix of the key.
static void CreateCtypeRank() {
    // The sort key is the number of unresolved dependencies on other ctypes, then the rowid
    // of the ctype, so ctypes otherwise equal come out alphabetically.
    ind_beg(acr::_db_ctype_curs, ctype, acr::_db) {
        i32 alldep = 0;
        ind_beg(acr::ctype_c_field_curs, field, ctype) {
            alldep += field.p_arg != &ctype;
        }ind_end;
        ctype.topokey.alldep = alldep;
        ctype.topokey.rowid = ctype.rowid;
        bh_ctype_topo_Reheap(ctype);
    }ind_end;

    // Read them off in topological order, starting with ctypes that refer to nothing.
    int rank = 0;
    while (acr::FCtype *ctype = acr::bh_ctype_topo_RemoveFirst()) {
        ctype->rank = rank;
        rank++;
        ind_beg(acr::ctype_zd_arg_curs, field, *ctype) {
            if (field.p_ctype != ctype) {
                field.p_ctype->topokey.alldep--;
            }
            // Reheap inserts a row that the heap no longer holds, so a ctype that is already
            // ranked must stay out.
            if (bh_ctype_topo_InBheapQ(*field.p_ctype)) {
                bh_ctype_topo_Reheap(*field.p_ctype);
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Create a heap of all currently selected records
static void CreateRecPline(acr::FPrint &print) {
    ind_beg(acr::_db_zd_all_selrec_curs, rec,acr::_db) {
        // skip deleted records if showstatus==false
        if (print.showstatus || !rec.del) {
            acr::FPline& pline   = acr::pline_Alloc();
            // global rank
            pline.key.ctype_rank = rec.p_ctype->rank;
            // sort by line id
            pline.key.sortkey    = rec.sortkey;
            pline.p_rec          = &rec;
            (void)acr::pline_XrefMaybe(pline);
        }
    }ind_end;

    // Compute record dependencies for tree display only.  With -loose, order by pkey only;
    // otherwise never print a record before all its dependent records.
    if (print.tree) {
        ind_beg(acr::_db_zd_pline_curs, pline,acr::_db) {
            int lindex=0;// index of how far "left" the reference is ... aesthetic purposes
            ind_beg(acr::ctype_c_field_curs, field, *pline.p_rec->p_ctype) {
                acr::FRec *parent_rec = acr::ind_ctype_rec_Find(*field.p_arg, EvalAttr(pline.p_rec->tuple, field));
                if (parent_rec && zd_all_selrec_InLlistQ(*parent_rec)) {
                    CreatePdep(*parent_rec->c_pline, pline, lindex);
                    if (print.loose) break;
                }
                lindex += field.p_arg->c_ssimfile != NULL;
            }ind_end;
        }ind_end;
    }

    // compute heap.
    ind_beg(acr::_db_zd_pline_curs, pline,acr::_db) {
        acr::bh_pline_Reheap(pline);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Update attr width for pretty printing
static void UpdateAttrWidth(acr::FPline &pline, acr::FPrint &print) {
    acr::FRec& rec = *pline.p_rec;
    tempstr line;
    ind_beg(acr::ctype_c_field_curs, field, *rec.p_ctype) {
        if (!field.isfldfunc || (field.c_substr && print.fldfunc)) {
            ch_RemoveAll(line);
            algo::Smallstr100 name = name_Get(field);
            acr::FPrintAttr *printattr = acr::ind_printattr_Find(print, name);
            if (!printattr) {
                printattr = &acr::printattr_Alloc();
                printattr->p_print = &print;
                printattr->field = name;
                (void)printattr_XrefMaybe(*printattr);
            }
            PrintAttr(line, name, EvalAttr(rec.tuple, field));
            printattr->width = u32_Max(printattr->width, ch_N(line));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Print all lines held in c_pline and prepare for new line group.
static void EndGroup(acr::FPrint &print) {
    ind_beg(acr::print_c_pline_curs, pline, print) {
        u32 start = print.out.ch_n;
        acr::FRec& rec = *pline.p_rec;
        for(; print.skip_line>0; print.skip_line--) {
            print.out << eol;
        }
        int indent = GetDepth(rec.c_pline->key) * 2;
        bool isnew=rec.isnew;
        // indent
        char_PrintNTimes(' ', print.out,  indent);
        if (!rec.del) {
            algo::strptr oldhead = rec.oldhead ? algo::strptr(*rec.oldhead) : algo::strptr(rec.tuple.head.value);
            algo::strptr oldpkey = rec.oldpkey ? algo::strptr(*rec.oldpkey) : algo::strptr(rec.pkey);
            // When the head or primary key of a record changes, print a "delete" command for the
            // old record, because "update" no longer describes the modification.
            if (attrs_Find(rec.tuple,0) && (oldhead != rec.tuple.head.value || oldpkey != rec.pkey)) {
                print.out << "acr.delete";
                PrintAttrSpace(print.out, "", oldhead);
                PrintAttrSpace(print.out, attrs_Find(rec.tuple,0)->name, oldpkey);
                print.out << eol;
                isnew=true; // re-print as new
            }
        }
        if (print.showstatus) {
            if (rec.del) {
                print.out << "acr.delete  ";
            } else if (isnew) {// use locally computed value
                print.out << "acr.insert  ";
            } else if (rec.mod) {
                print.out << "acr.update  ";
            }
        }
        PrintFields(print,print.out,rec);
        // strip whitespace from the end of the line (but don't merge lines!)
        while (print.out.ch_n > start && ch_qLast(print.out) == ' ') {
            print.out.ch_n--;
        }
        print.out << eol;
    }ind_end;
    if (print.tree) {
        // tree mode -- add space when de-denting.
        print.skip_line = print.this_depth < print.prev_depth;
    } else {
        // block mode -- add space between groups of same type
        print.skip_line = c_pline_N(print)>0;
    }
    acr::c_pline_RemoveAll(print);
    acr::ind_printattr_Cascdel(print);
}

// -----------------------------------------------------------------------------

static bool DetectNewGroup(acr::FPrint &print, acr::FPline *pline) {
    acr::FPline *prevrec = c_pline_N(print) > 0 ? c_pline_Find(print, c_pline_N(print)-1) : NULL;
    print.this_depth = 0;
    print.prev_depth = 0;
    bool end_group = pline == NULL || c_pline_N(print) > print.maxgroup;
    // Detect group boundaries, which drive alignment: the group changes when ctype_rank
    // changes at the same depth (-pretty), or when the depth lessens and the pkey differs.
    if (prevrec && pline) {
        print.this_depth = GetDepth(pline->key);
        print.prev_depth = GetDepth(prevrec->key);
        end_group = end_group
            || (print.this_depth < print.prev_depth && pline->p_rec->pkey != prevrec->p_rec->pkey)
            || (print.this_depth == print.prev_depth && pline->key.ctype_rank != prevrec->key.ctype_rank);
    }
    return end_group;
}

// -----------------------------------------------------------------------------

// Print the selected records using the formatting options of the command line.
void acr::Print(acr::FPrint &print) {
    // Print a comment for each ctype
    if (print.cmt) {
        PrintCtypeComments(print);
    }

    if (bool_Update(acr::_db.ctype_rank_computed,true)) {
        CreateCtypeRank();
    }

    // create pline for each selected record
    CreateRecPline(print);

    // Print in groups, aligned within each group.
    acr::FPline *pline = NULL;
    int iter = 0;

    do {
        pline = acr::bh_pline_RemoveFirst();
        bool end_group = DetectNewGroup(print,pline);
        if (end_group) {
            EndGroup(print);
        }
        // update alignment -- compute width of all attributes in the tuple
        if (!end_group && print.pretty) {
            UpdateAttrWidth(*pline,print);
        }
        // add pline to c_pline list, release its children
        if (pline) {
            ReleaseChildren(*pline);
            c_pline_Insert(print, *pline);
        }
        if (iter++ % 32 == 0) {
            FlushStdout(print);
        }
    } while (pline);

    // Scan all selected records. Print something about each field.
    if (print.cmt) {
        PrintFieldComments(print);
    }
    FlushStdout(print);

    // clean up.
    acr::zd_pdep_Cascdel();
    acr::zd_pline_Cascdel();
}

// -----------------------------------------------------------------------------

void acr::FlushStdout(acr::FPrint &print) {
    if (print.fstdout) {
        algo::Prlog(&algo_lib_logcat_stdout, algo::SchedTime(),print.out);
        ch_RemoveAll(print.out);
    }
}

// -----------------------------------------------------------------------------

// Print selected records to fd
void acr::PrintToFd(acr::FPrint &print, algo::Fildes fd) {
    int old_out = dup(1);
    dup2(fd.value,1);
    lseek(fd.value,0,SEEK_SET);
    int rc = ftruncate(fd.value,0);
    (void)rc;
    fsync(fd.value);
    acr::Print(print);
    if (old_out >= 0) {// mostly for coverity. dup shouldn't fail
        dup2(old_out,1);
        close(old_out);
    }
}
