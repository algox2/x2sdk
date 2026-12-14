// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: acr_dm (exe) -- ACR Diff/Merge
// Exceptions: yes
// Source: cpp/acr_dm/acr_dm.cpp
//
// Merge the files git hands the merge driver as sets of rows keyed by key: one value
// stands, a change from the base file's value stands, two other values conflict.  A file
// that lacks an attribute, or the whole row, gives it the value "absent", which merges
// like any other value.  Row position merges as a tree, each row hanging off the row it
// follows.

#include "include/algo.h"
#include "include/acr_dm.h"

//------------------------------------------------------------------------------

// The value file SOURCE gives ATTR, or NULL, the value "absent", when the file shows the
// attribute's row without it or lacks the row.
acr_dm::FValue *acr_dm::AttrState(acr_dm::FAttr &attr, int source) {
    FValue *ret = NULL;
    ind_beg(attr_zs_value_curs,value,attr) {
        if (source_GetBit(value.source,source)) {
            ret = &value;
            break;
        }
    }ind_end;
    return ret;
}

//------------------------------------------------------------------------------

// Get or create attribute NAME of TUPLE.  Where the attribute prints is decided after
// loading, by Main_OrderAttr.
acr_dm::FAttr &acr_dm::zs_attr_GetOrCreate(FTuple &tuple, strptr name) {
    FAttr *ret = NULL;
    ind_beg(tuple_zs_attr_curs,attr,tuple) {
        if (attr.name == name) {
            ret = &attr;
            break;
        }
    }ind_end;
    if (!ret) {
        ret = &attr_Alloc();
        ret->p_tuple = &tuple;
        ret->name = name;
        attr_XrefMaybe(*ret);
    }
    return *ret;
}

//------------------------------------------------------------------------------

// The name of the place after ATTR, the empty string for the start of the row.
strptr acr_dm::PlaceName(acr_dm::FAttr *attr) {
    return attr ? strptr(attr->name) : strptr();
}

//------------------------------------------------------------------------------

// Record that file SOURCE showed ATTR at position IDX of its line, after PREV (NULL at the
// start of the row).  The base file fixes the order of its own attributes.  An attribute
// the base lacks goes after the attribute before it on the line of a file that added
// it; when files place it after two different attributes, the place whose name sorts
// first stands, so the result is the same whichever slot holds a branch.
void acr_dm::NoteAttrPlace(acr_dm::FAttr &attr, acr_dm::FAttr *prev, int source, int idx) {
    bool fresh = zs_value_N(attr) == 0;
    if (source == 0) {
        attr.baseidx = idx;
    } else if (attr.baseidx < 0 && (fresh || strptr_Cmp(PlaceName(prev),PlaceName(attr.p_after)) < 0)) {
        attr.p_after = prev;
    }
}

//------------------------------------------------------------------------------

// Get or create attribute value
acr_dm::FValue &acr_dm::zs_value_GetOrCreate(FAttr &attr, strptr val) {
    FValue *ret = NULL;
    ind_beg(attr_zs_value_curs,value,attr) {
        if (value.value == val) {
            ret = &value;
            break;
        }
    }ind_end;
    if (!ret) {
        ret = &value_Alloc();
        ret->p_attr = &attr;
        ret->value = val;
        value_XrefMaybe(*ret);
    }
    return *ret;
}

//------------------------------------------------------------------------------

// Record that file SOURCE showed ROW with TEXT above it.  A line naming no row belongs to
// the row below it and merges as the row's nameless attribute.
void acr_dm::AttachCmt(acr_dm::FTuple &row, strptr text, int source) {
    FAttr &fattr = zs_attr_GetOrCreate(row,"");
    NoteAttrPlace(fattr,NULL,source,0);
    FValue &fvalue = zs_value_GetOrCreate(fattr,text);
    source_SetBit(fvalue.source,source);
}

//------------------------------------------------------------------------------

// Attach ROW under ANCHOR as element SEQ of the run named by RUNKEY; RUNKEY orders two
// branches that insert at one anchor.  The row enters the anchor's heap later.
void acr_dm::AnchorTuple(acr_dm::FTuple &row, acr_dm::FTuple &anchor, bool basefile, strptr runkey, int seq) {
    row.p_anchor = &anchor;
    row.sortkey.base = basefile ? 1 : 0;
    row.sortkey.runkey = runkey;
    row.sortkey.seq = seq;
}

//------------------------------------------------------------------------------

// Whether ROW is CAND, or one of the rows CAND hangs off on the way to the root.
bool acr_dm::AncestorQ(acr_dm::FTuple &row, acr_dm::FTuple &cand) {
    bool ret = false;
    FTuple *cur = &cand;
    while (cur && !ret) {
        ret = cur == &row;
        cur = cur->p_anchor;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Place ROW after the run at ANCHOR as element SEQ of RUNKEY's run, for file SOURCE.  A move
// merges like an attribute; conflicts order by row key, and a cycle is refused.
void acr_dm::MoveTuple(acr_dm::FTuple &row, acr_dm::FTuple &anchor, strptr runkey, int seq, int source) {
    bool contested = source_Sum1s(row.moved) > 0 && row.p_anchor != &anchor;
    bool cyclic = AncestorQ(row,anchor);
    bool conflict = contested || cyclic;
    bool take = !cyclic && (!contested || anchor.key < row.p_anchor->key);
    FTuple *lose = take ? row.p_anchor : &anchor;
    source_SetBit(row.moved,source);
    row.moveconflict = row.moveconflict || conflict;
    if (conflict) {
        row.p_wanted = lose;
        prerr("acr_dm.moveconflict"
              <<Keyval("row",row.key)
              <<Keyval("follows",take ? strptr(anchor.key) : strptr(row.p_anchor->key))
              <<Keyval("wanted",lose->key)
              <<Keyval("cycle",cyclic ? "Y" : "N")
              <<Keyval("source",source));
    }
    if (take) {
        AnchorTuple(row,anchor,false,runkey,seq);
    }
}

//------------------------------------------------------------------------------

// Read each file of the command line, the base file first, and record what it says about
// each row: the value of each attribute and the attribute it follows (NoteAttrPlace), the
// text above the row, and the row it follows.  Each keyed line becomes an FDb.line entry
// naming its file and row, in file order, which the rename and insert tests walk, and a
// row's first line records its table (FTuple.table).
// A row whose base sequence number falls below that of the last base row this file kept
// in place is a row this file moved.  The test is greedy: one row moved up reads as the
// rows it jumped over moving down, which widens a move conflict a little, and an insert
// never reads as a move.  A missing file throws.
void acr_dm::Main_LoadFiles() {
    vrfy(arg_N(_db.cmdline)<ssizeof(Source)*8,"Too many args");
    ind_beg(command::acr_dm_arg_curs,arg,_db.cmdline) {
        int source = ind_curs(arg).index;
        bool basefile = source==0;
        // Rows that a file adds one after another form a run, hung off the last row the file shares
        // with the merge.  One anchor per run keeps the output walk shallow; moved rows join the run.
        FTuple *anchor = _db.p_root;
        cstring runkey;
        cstring cmt;
        int runseq = 0;
        int nbase = 0;
        int lastbaseseq = -1;
        // A missing file reads as no rows, which would delete every row; an empty file is valid
        // input, so test existence, not size.
        vrfy(FileQ(arg),tempstr()<<"no such file: "<<arg);
        verblog("-- reading file "<<arg);
        ind_beg(algo::FileLine_curs,line,arg) if (line != "") {
            Tuple tuple;
            bool parsed = Tuple_ReadStrptrMaybe(tuple,line);
            bool keyed = parsed && attrs_N(tuple)>=1;
            if (!keyed) {
                // A line the merge cannot key is text for the row below it.  Hold it, because a
                // comment carries the checksum of the row under it.
                if (ch_N(cmt)) {
                    cmt << eol;
                }
                cmt << line;
            } else {
                cstring tuple_key = tempstr()
                    << tuple.head.value
                    << Keyval(tuple.attrs_elems->name,tuple.attrs_elems->value);
                int nbefore=ind_tuple_N();
                FTuple &ftuple = ind_tuple_GetOrCreate(tuple_key);
                bool isnew=ind_tuple_N() > nbefore;
                source_SetBit(ftuple.source,source);
                FLine &fline = line_Alloc();
                fline.p_tuple = &ftuple;
                fline.source = source;
                line_XrefMaybe(fline);
                if (isnew) {
                    ftuple.table = tempstr() << tuple.head.value << '\x01' << tuple.attrs_elems->name;
                }
                if (isnew && !basefile) {
                    ftuple.firstline = line_N()-1;
                }
                if (basefile) {
                    ftuple.baseseq = nbase;
                    nbase++;
                }
                bool baserow = source_GetBit(ftuple.source,0);
                bool moved = !isnew && !basefile && baserow && ftuple.baseseq < lastbaseseq;
                if (isnew || moved) {
                    if (runseq == 0) {
                        runkey = tuple_key;// this row opens the run and gives it its name
                    }
                    if (isnew) {
                        AnchorTuple(ftuple, *anchor, basefile, runkey, runseq);
                    } else {
                        MoveTuple(ftuple, *anchor, runkey, runseq, source);
                    }
                    runseq++;
                    verblog("# tuple "<<tuple_key<<" follows "<<ftuple.p_anchor->key);
                } else {
                    // A row the merge already knew, in the base file's order, ends the run and becomes
                    // the anchor for the next run.
                    anchor = &ftuple;
                    runseq = 0;
                    if (baserow) {
                        lastbaseseq = ftuple.baseseq;
                    }
                }
                if (ch_N(cmt)) {
                    AttachCmt(ftuple,cmt,source);
                    cmt = "";
                }
                FAttr *prevattr = NULL;
                ind_beg(algo::Tuple_attrs_curs,attr,tuple) if (ind_curs(attr).index) {
                    FAttr &fattr = zs_attr_GetOrCreate(ftuple,attr.name);
                    NoteAttrPlace(fattr,prevattr,source,ind_curs(attr).index);
                    FValue &fvalue = zs_value_GetOrCreate(fattr,attr.value);
                    source_SetBit(fvalue.source,source);
                    prevattr = &fattr;
                }ind_end;
            }
        }ind_end;
        if (ch_N(cmt)) {
            // Lines with no row below them are the file's tail.  Attach them to the root, which is
            // never printed as a row, so its own text stands for what follows every row.
            AttachCmt(*_db.p_root,cmt,source);
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// The row nearest above line IDX, in IDX's file, that file OTHER shows too; the root
// when no row above it in that file is one OTHER shows.
acr_dm::FTuple *acr_dm::PrevShown(int idx, int other) {
    FTuple *ret = _db.p_root;
    int source = line_qFind(idx).source;
    bool found = false;
    for (int i=idx-1; i>=0 && !found && line_qFind(i).source==source; i--) {
        FTuple *cand = line_qFind(i).p_tuple;
        found = source_GetBit(cand->source,other);
        if (found) {
            ret = cand;
        }
    }
    return ret;
}

//------------------------------------------------------------------------------

// For each row that two files add, hang off it the rows that the first file to show it
// added after it in the same run.  A later file finds the row known, so the rows it adds
// after it hang off it; the first file read it as one row of a run, and its rows after it
// stayed in the run.  Hung off the row in both files, the two files' rows after it order
// by their run keys, and travel with it when it moves (Main_InsertConflict), whichever
// slot holds which branch.  The rows keep their order as a new run named by the first,
// up to the next row two files add.
void acr_dm::Main_ShareRun() {
    ind_beg(_db_tuple_curs,row,_db) if (row.firstline >= 0 && source_Sum1s(row.source) >= 2) {
        int source = line_qFind(row.firstline).source;
        FTuple *place = row.p_anchor;
        cstring oldrun(row.sortkey.runkey);
        cstring newrun;
        int seq = 0;
        // A run is consecutive lines of one file, so the walk ends with the run, or at the
        // next row two files add, which a later file shows too and which stays in the run
        // for its own turn: each line is walked once.
        bool more = true;
        for (int idx=row.firstline+1; more && idx<line_N() && line_qFind(idx).source==source; idx++) {
            FTuple &next = *line_qFind(idx).p_tuple;
            more = next.p_anchor == place && next.sortkey.runkey == oldrun && source_Sum1s(next.source) < 2;
            if (more) {
                if (seq == 0) {
                    newrun = next.key;
                }
                AnchorTuple(next,row,false,newrun,seq);
                seq++;
            }
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// Mark a move conflict on each row that two files add at two places.  A row the base file
// lacks takes its place from the first file that showed it.  Each later file that shows
// it states a place too, and the two places are one when the nearest row above it that
// both files show is one row.  Rows that only one of the two files has stay out of the
// test, so a file that adds rows around the shared one raises no conflict.
// On a conflict the row hangs alone off the place whose row key sorts first, as
// MoveTuple decides, so it lands at one place whichever slot holds a branch; a place
// that hangs off the row itself is refused for the other place, and when both are, the
// row keeps its first place.  The note names the place the row does not follow.
// The walk up skips rows only one file has, so each line is passed once per file pair.
void acr_dm::Main_InsertConflict() {
    ind_beg(_db_line_curs,line,_db) {
        FTuple &row = *line.p_tuple;
        int first = row.firstline >= 0 ? line_qFind(row.firstline).source : line.source;
        if (first != line.source) {
            FTuple *placed = PrevShown(row.firstline,line.source);
            FTuple *wanted = PrevShown(ind_curs(line).index,first);
            FTuple *least = wanted->key < placed->key ? wanted : placed;
            FTuple *other = least == wanted ? placed : wanted;
            bool cyclic = AncestorQ(row,*least);
            FTuple *place = !cyclic ? least : AncestorQ(row,*other) ? NULL : other;
            if (placed != wanted && place) {
                AnchorTuple(row,*place,false,row.key,0);
            }
            if (placed != wanted) {
                row.moveconflict = true;
                row.p_wanted = row.p_anchor == wanted ? placed : wanted;
                prerr("acr_dm.moveconflict"
                      <<Keyval("row",row.key)
                      <<Keyval("follows",row.p_anchor->key)
                      <<Keyval("wanted",row.p_wanted->key)
                      <<Keyval("cycle",cyclic ? "Y" : "N")
                      <<Keyval("source",line.source));
            }
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// Compute the key that orders ATTR within its row: the base file's position of the
// nearest base attribute up the chain of places, then the name of each added attribute
// down from it.  A base attribute's added followers sort before the next base attribute,
// and followers of one attribute sort by name.  A merge of dmmeta.field puts two runs of
// field rows added after one field row in the order of their first keys, so the merged
// row prints its attributes in the merged schema's field order (acr_dm.SchemaOrder).
// LIMIT, the row's attribute count, cuts a
// cycle of places, which then sorts at the start of the row.
void acr_dm::SetSortpath(acr_dm::FAttr &attr, int limit) {
    cstring added;
    FAttr *cur = &attr;
    int n = 0;
    while (cur && cur->baseidx < 0 && n < limit) {
        added = tempstr() << '\x02' << cur->name << '\x01' << added;
        cur = cur->p_after;
        n++;
    }
    tempstr num;
    num << (cur && cur->baseidx >= 0 ? cur->baseidx : 0);
    attr.sortpath = cur && cur->baseidx >= 0 ? "1" : "0";
    char_PrintNTimes('0',attr.sortpath,10-ch_N(num));
    attr.sortpath << num << added;
}

//------------------------------------------------------------------------------

// Order the attributes of every row by their sort key (SetSortpath), so a row prints its
// attributes where the files put them, whatever order the files were read in.
void acr_dm::Main_OrderAttr() {
    ind_beg(_db_tuple_curs,tuple,_db) {
        int nattr = zs_attr_N(tuple);
        ind_beg(tuple_zs_attr_curs,attr,tuple) {
            SetSortpath(attr,nattr);
        }ind_end;
        // Selection sort: each pass moves the least of the unsorted head to the tail.
        for (int n=nattr; n>0; n--) {
            FAttr *least = zs_attr_First(tuple);
            FAttr *cur = least;
            for (int i=0; i<n; i++) {
                if (strptr_Cmp(cur->sortpath,least->sortpath) < 0) {
                    least = cur;
                }
                cur = tuple_zs_attr_Next(*cur);
            }
            zs_attr_Remove(tuple,*least);
            zs_attr_Insert(tuple,*least);
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// Put every row into the heap of the row it follows, which fixes the printed order.
// Loading may revise where a row goes, so fill the heaps once after loading, and never
// take a row back out.
void acr_dm::Main_LinkTuple() {
    ind_beg(_db_tuple_curs,tuple,_db) if (&tuple != _db.p_root) {
        bh_child_Insert(*tuple.p_anchor,tuple);
    }ind_end;
}

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------

// Print list of sources (for dump only)
void acr_dm::PrintSource(acr_dm::Source &source, cstring &out) {
    algo::ListSep ls(",");
    out << "(";
    frep_(i,source_Nbits(source)) {
        if (source_GetBit(source,i)) {
            out << ls << i;
        }
    }
    out << ")";
}

//------------------------------------------------------------------------------

// Dump
void acr_dm::Main_Dump() {
    if (algo_lib::_db.cmdline.debug) {
        cstring out;
        ind_beg(_db_tuple_curs,tuple,_db) if (&tuple != _db.p_root) {
            out << tuple.key;
            PrintSource(tuple.source,out);
            out << Keyval("follows",tuple.p_anchor->key);
            if (source_Sum1s(tuple.moved) > 0) {
                out << Keyval("moved","");
                PrintSource(tuple.moved,out);
            }
            ind_beg(tuple_zs_attr_curs,attr,tuple) {
                ind_beg(attr_zs_value_curs,value,attr) {
                    strptr name = ch_N(attr.name) ? strptr(attr.name) : strptr("cmt");
                    out << Keyval(name,value.value);
                    PrintSource(value.source,out);
                }ind_end;
            }ind_end;
            out << eol;
        }ind_end;
        prcat(debug,out);
    }
}

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------

// whether an item has been removed in some source
inline bool acr_dm::RemovedQ(acr_dm::Source source) {
    return source_GetBit(source,0)
        && int(source_Sum1s(source))!=arg_N(_db.cmdline);
}

//------------------------------------------------------------------------------

// Decide the one value that ATTR keeps; return false on conflict.  Every file that gives
// ATTR a value other than the base file's changes it, and every file that changes it must
// agree; then the change stands, otherwise the files conflict.  Absent is a value: a file
// that adds the attribute, removes it, or drops its row changes it.  PRINT says whether a
// value stands and is printed, and VALUE receives it.
bool acr_dm::MergeAttr(acr_dm::FAttr &attr, bool &print, strptr &value) {
    FValue *base = AttrState(attr,0);
    FValue *result = base;
    bool conflict = false;
    for (int i=1; i<arg_N(_db.cmdline); ++i) {
        FValue *state = AttrState(attr,i);
        if (state != base) {
            conflict = conflict || (result != base && result != state);
            result = state;
        }
    }
    print = !conflict && result != NULL;
    if (print) {
        value = result->value;
    }
    return !conflict;
}

//------------------------------------------------------------------------------

// Print what the caller asked for beside ROW at position POS: `acr.rowid` (rising, for
// acr's ordering) and `acr_dm.follows` (the anchor).
void acr_dm::PrintPos(acr_dm::FTuple &row, int pos, cstring &out) {
    if (_db.cmdline.rowid) {
        out << Keyval("acr.rowid", pos);
    }
    if (_db.cmdline.anchor) {
        out << Keyval("acr_dm.follows", row.p_anchor->key);
    }
}

//------------------------------------------------------------------------------

// print conflict marker
void acr_dm::PrintConflictMarker(char mark, strptr source_name, cstring &out) {
    char_PrintNTimes(mark,out,_db.cmdline.msize);
    if (ch_N(source_name)) {
        out << " " << source_name;
    }
    out << eol;
}

//------------------------------------------------------------------------------

// Print tuple for given source
void acr_dm::PrintSourceTuple(FTuple &tuple, int source, int pos, cstring &out) {
    tempstr cmt;
    tempstr temp;
    if (source_GetBit(tuple.source,source)) {
        temp << tuple.key;
        ind_beg(tuple_zs_attr_curs,attr,tuple) {
            ind_beg(attr_zs_value_curs,value,attr) {
                if (source_GetBit(value.source,source)) {
                    if (ch_N(attr.name)) {
                        temp << Keyval(attr.name,value.value);
                    } else {
                        cmt << value.value << eol;
                    }
                    break;
                }
            }ind_end;
        }ind_end;
    }
    if (ch_N(temp)) {
        out << cmt;
        out << temp;
        PrintPos(tuple,pos,out);
        out << eol;
    }
}

//------------------------------------------------------------------------------

// The attribute NAME of TUPLE, or NULL when no file gave the row one.
acr_dm::FAttr *acr_dm::FindAttr(acr_dm::FTuple &tuple, strptr name) {
    FAttr *ret = NULL;
    ind_beg(tuple_zs_attr_curs,attr,tuple) {
        if (attr.name == name) {
            ret = &attr;
            break;
        }
    }ind_end;
    return ret;
}

//------------------------------------------------------------------------------

// Count, for each file and table, the rows of the table that the file shows
// (FTablesrc.nrow), and for each attribute the rows the file gives it (FColumn.nrow).
// The base file counts as file 0.  An attribute that a file gives every row of the table
// it shows, new rows and renamed rows included, and the base file gives no row, is a
// column that file added (MissingColumn).
void acr_dm::Main_FindColumn() {
    ind_beg(_db_tuple_curs,row,_db) if (&row != _db.p_root) {
        strptr table(row.table);
        for (int source=0; source<arg_N(_db.cmdline); ++source) {
            if (source_GetBit(row.source,source)) {
                FTablesrc &tablesrc = ind_tablesrc_GetOrCreate(tempstr() << source << '\x01' << table);
                tablesrc.nrow++;
                ind_beg(tuple_zs_attr_curs,attr,row) if (ch_N(attr.name) && AttrState(attr,source)) {
                    tempstr key(tempstr() << tablesrc.tablesrc << '\x02' << attr.name);
                    FColumn *column = ind_column_Find(key);
                    if (!column) {
                        column = &column_Alloc();
                        column->column = key;
                        column->p_tablesrc = &tablesrc;
                        column->attr = attr.name;
                        column_XrefMaybe(*column);
                    }
                    column->nrow++;
                }ind_end;
            }
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// The column that new row ROW lacks, or NULL: a file that lacks ROW gave the attribute
// to every row of ROW's table that it shows, the base file gave it to none, and no file
// gives ROW the attribute, nor carries it onto ROW from CARRIED, the base row ROW renames
// (NULL for none).  acr prints every field of a row, so a row without the column is one
// acr rewrites, and only the schema knows the value it takes.  Of several, the least
// attribute name.
acr_dm::FColumn *acr_dm::MissingColumn(acr_dm::FTuple &row, acr_dm::FTuple *carried) {
    FColumn *ret = NULL;
    strptr table(row.table);
    tempstr base(tempstr() << 0 << '\x01' << table);
    for (int source=1; row.baseseq < 0 && source<arg_N(_db.cmdline); ++source) {
        FTablesrc *tablesrc = source_GetBit(row.source,source) ? NULL : ind_tablesrc_Find(tempstr() << source << '\x01' << table);
        if (tablesrc) {
            ind_beg(tablesrc_zs_column_curs,column,*tablesrc) if (column.nrow == tablesrc->nrow) {
                bool inbase = ind_column_Find(tempstr() << base << '\x02' << column.attr) != NULL;
                bool given = FindAttr(row,column.attr) || (carried && FindAttr(*carried,column.attr));
                if (!inbase && !given && (!ret || strptr_Cmp(column.attr,ret->attr) < 0)) {
                    ret = &column;
                }
            }ind_end;
        }
    }
    return ret;
}

//------------------------------------------------------------------------------

// Whether file SOURCE gives ROW a nonempty value apart from the key, text above it
// included.  Rows that say nothing apart from the key share one signature, so a delete and
// an unrelated add in one file would pair as a rename; such rows take no part in the test.
bool acr_dm::SaysQ(acr_dm::FTuple &row, int source) {
    bool ret = false;
    ind_beg(tuple_zs_attr_curs,attr,row) {
        FValue *value = AttrState(attr,source);
        ret = ret || (value && ch_N(value->value) > 0);
    }ind_end;
    return ret;
}

//------------------------------------------------------------------------------

// The signature of ROW for the rename test of file OWNER, with the values file SOURCE
// gave it: OWNER, the table and key field, then each attribute SOURCE gives the row, the
// text above it included, with its value, in name order.  A row OWNER deleted, read from
// the base file, and a row OWNER added, read from OWNER, with one signature say the same
// thing apart from the key.
tempstr acr_dm::RowSig(acr_dm::FTuple &row, int owner, int source) {
    tempstr ret;
    ret << owner << '\x01' << row.table;
    // Selection by name: each pass appends the least name above the last one appended.
    cstring last;
    bool started = false;
    bool more = true;
    while (more) {
        FAttr *least = NULL;
        ind_beg(tuple_zs_attr_curs,attr,row) {
            bool above = !started || strptr_Cmp(attr.name,last) > 0;
            if (above && (!least || strptr_Cmp(attr.name,least->name) < 0)) {
                least = &attr;
            }
        }ind_end;
        more = least != NULL;
        if (more) {
            FValue *value = AttrState(*least,source);
            if (value) {
                ret << Keyval(least->name,value->value);
            }
            last = least->name;
            started = true;
        }
    }
    return ret;
}

//------------------------------------------------------------------------------

// Count new row CAND, which file SOURCE wrote after base row PLACE (the root at the start
// of the file), against each base row of its table that SOURCE deleted at that place.  A
// rename that also edits the row and stays in place leaves such a pair, and a change to
// the old row then may belong to the new one (RenameUnsureQ).
void acr_dm::MatchAtPlace(acr_dm::FTuple &cand, acr_dm::FTuple &place, int source) {
    int idx = &place == _db.p_root ? 0 : place.baseseq + 1;
    bool more = true;
    while (more) {
        FTuple *row = idx < line_N() && line_qFind(idx).source == 0 ? line_qFind(idx).p_tuple : NULL;
        more = row && !source_GetBit(row->source,source);
        if (more && row->table == cand.table) {
            row->ncand++;
        }
        idx++;
    }
}

//------------------------------------------------------------------------------

// Whether signature FSIG pairs a sure rename: one base row its file deleted, one row the
// file added, and no base row the file kept.
bool acr_dm::SureSigQ(acr_dm::FSig &fsig) {
    return fsig.ndel == 1 && fsig.nadd == 1 && fsig.nkeep == 0;
}

//------------------------------------------------------------------------------

// Find the key renames: a base row that a file deleted, where the same file added,
// anywhere, one row with the same signature (RowSig), and no other base row of that file,
// deleted or kept, has it.  acr writes a file sorted by key, so a renamed row usually
// moves.  A signature that several rows share is no sure rename: in a table whose rows say
// little apart from the key, a delete and an unrelated add would pair.  Each deleted row of
// such a signature counts as unsure, as does a deleted row with a new row of its table at its
// place (MatchAtPlace).  A row that says nothing apart from its key (SaysQ) matches none.
void acr_dm::Main_RenameMatch() {
    for (int source=1; source<arg_N(_db.cmdline); ++source) {
        FTuple *place = _db.p_root;
        ind_beg(_db_line_curs,line,_db) if (line.source == 0 && !source_GetBit(line.p_tuple->source,source) && SaysQ(*line.p_tuple,0)) {
            FSig &fsig = ind_sig_GetOrCreate(RowSig(*line.p_tuple,source,0));
            fsig.ndel++;
            fsig.p_del = line.p_tuple;
        }ind_end;
        ind_beg(_db_line_curs,line,_db) if (line.source == 0 && source_GetBit(line.p_tuple->source,source) && SaysQ(*line.p_tuple,source)) {
            ind_sig_GetOrCreate(RowSig(*line.p_tuple,source,source)).nkeep++;
        }ind_end;
        // The tables whose deleted rows at the current place were counted, each between
        // \x03 marks: one walk per place and table, since only ncand > 0 is read.
        cstring walked;
        ind_beg(_db_line_curs,line,_db) if (line.source == source) {
            FTuple &row = *line.p_tuple;
            tempstr mark(tempstr() << '\x03' << row.table << '\x03');
            if (row.baseseq >= 0) {
                place = &row;
                walked = "";
            } else if (FindStr(walked,mark) < 0) {
                MatchAtPlace(row,*place,source);
                walked << mark;
            }
            if (row.baseseq < 0 && SaysQ(row,source)) {
                FSig &fsig = ind_sig_GetOrCreate(RowSig(row,source,source));
                fsig.nadd++;
                fsig.p_add = &row;
            }
        }ind_end;
    }
    ind_beg(_db_sig_curs,fsig,_db) if (SureSigQ(fsig)) {
        fsig.p_del->nexact++;
        fsig.p_add->nexact++;
        fsig.p_del->p_renameto = fsig.p_add;
        fsig.p_add->p_renamed = fsig.p_del;
    }ind_end;
    // The deleted rows of a signature that several rows share are unsure.
    for (int source=1; source<arg_N(_db.cmdline); ++source) {
        ind_beg(_db_line_curs,line,_db) if (line.source == 0 && !source_GetBit(line.p_tuple->source,source)) {
            FSig *fsig = ind_sig_Find(RowSig(*line.p_tuple,source,0));
            bool shared = fsig && fsig->nadd > 0 && !SureSigQ(*fsig);
            if (shared) {
                line.p_tuple->ncand++;
            }
        }ind_end;
    }
}

//------------------------------------------------------------------------------

// Whether base row ROW was renamed: it and one added row share a signature no other row
// of the deleting file has (Main_RenameMatch).
bool acr_dm::RenamedQ(acr_dm::FTuple &row) {
    FTuple *to = row.p_renameto;
    return row.nexact == 1 && to && to->nexact == 1 && to->p_renamed == &row;
}

//------------------------------------------------------------------------------

// Whether every attribute that a file added to renamed row ROW can go onto the row under
// the new key: each merges, and the new row holds no other value for it.  Text added
// above the old row has no attribute to carry it, so it fails the test.
bool acr_dm::CarryQ(acr_dm::FTuple &row) {
    bool ret = true;
    ind_beg(tuple_zs_attr_curs,attr,row) if (AttrState(attr,0) == NULL) {
        bool rprint = false;
        strptr rvalue;
        bool rok = MergeAttr(attr,rprint,rvalue);
        FAttr *other = FindAttr(*row.p_renameto,attr.name);
        bool nprint = false;
        strptr nvalue;
        bool nok = other ? MergeAttr(*other,nprint,nvalue) : true;
        ret = ret && rok && nok && !(rprint && nprint && rvalue != nvalue);
        ret = ret && !(rprint && !ch_N(attr.name));
    }ind_end;
    return ret;
}

//------------------------------------------------------------------------------

// Whether a value another file added to deleted base row ROW may belong to a row under a
// new key: the deleting file renamed it, added a differing row of its table at its place,
// or gave it a signature several rows share, and no matched rename takes the value over.
// A rename whose added attributes fail CarryQ, as text added above the old row does, is
// unsure, so the value conflicts and stays.
bool acr_dm::RenameUnsureQ(acr_dm::FTuple &row) {
    bool carried = RenamedQ(row) && CarryQ(row);
    return (row.ncand > 0 || RenamedQ(row)) && !carried;
}

//------------------------------------------------------------------------------

// Print into OUT, as Keyval pairs, the attributes that other files added to FROM, the
// base row that ROW renames, which follow the attribute AFTER of ROW ("" for the start of
// the row).  An attribute follows the nearest attribute before it in FROM's order that
// ROW prints too; ROW's own value of an attribute wins.
void acr_dm::PrintCarried(acr_dm::FTuple &from, acr_dm::FTuple &row, strptr after, cstring &out) {
    cstring anchor;
    ind_beg(tuple_zs_attr_curs,attr,from) if (ch_N(attr.name)) {
        FAttr *other = FindAttr(row,attr.name);
        bool nprint = false;
        strptr nvalue;
        if (other) {
            MergeAttr(*other,nprint,nvalue);
        }
        bool rprint = false;
        strptr rvalue;
        if (AttrState(attr,0) == NULL) {
            MergeAttr(attr,rprint,rvalue);
        }
        if (rprint && !nprint && anchor == after) {
            out << Keyval(attr.name,rvalue);
        }
        if (nprint) {
            anchor = attr.name;
        }
    }ind_end;
}

//------------------------------------------------------------------------------

// The base row whose added attributes go onto ROW under its new key, or NULL: ROW renames
// it, and every attribute added to it carries (CarryQ).
acr_dm::FTuple *acr_dm::CarriedFrom(acr_dm::FTuple &row) {
    FTuple *from = row.p_renamed;
    return from && RenamedQ(*from) && CarryQ(*from) ? from : NULL;
}

//------------------------------------------------------------------------------

// Print merged TUPLE at position POS into OUT; return false on conflict.  A delete
// revokes the attributes the row had in the base file.  A value that stands on a deleted
// row for one of those is a change another file made to it, and the two conflict, as a
// key rename conflicts with a change to the old key's row.  An attribute the base row
// lacked, such as a column added to every row, goes with a delete, and with a rename onto
// the row under the new key (RenamedQ, PrintCarried).  When the deleting file added rows
// at the deleted row's place and none is a sure rename, such an attribute conflicts.  A
// move of a deleted row goes with the delete, since the move test cannot tell a moved
// row from one a move jumped over.  A new row that lacks a column another file added to
// its table conflicts (MissingColumn).
bool acr_dm::MergeTuple(FTuple &tuple, int pos, cstring &out) {
    bool present = !RemovedQ(tuple.source);
    bool unsure = !present && RenameUnsureQ(tuple);
    FTuple *from = CarriedFrom(tuple);
    bool carry = from != NULL;
    bool conflict = tuple.moveconflict || (present && MissingColumn(tuple,from));
    tempstr cmt;
    tempstr temp;
    temp << tuple.key;
    if (carry) {
        PrintCarried(*from,tuple,"",temp);
    }
    ind_beg(tuple_zs_attr_curs,attr,tuple) if (!conflict) {
        bool print = false;
        strptr value;
        conflict = !MergeAttr(attr,print,value);
        conflict = conflict || (print && !present && (AttrState(attr,0) != NULL || unsure));
        if (print && ch_N(attr.name)) {
            temp << Keyval(attr.name,value);
        }
        if (print && ch_N(attr.name) && carry) {
            PrintCarried(*from,tuple,attr.name,temp);
        }
        if (print && !ch_N(attr.name)) {
            cmt << value << eol;
        }
    } ind_end;
    if (present && !conflict) {
        out << cmt;
        out << temp;
        PrintPos(tuple,pos,out);
        out << eol;
    }
    return !conflict;
}

//------------------------------------------------------------------------------

// Say in the file why the rows between the markers disagree, when they disagree about
// where ROW goes.  Two files that place one row differently yield a conflict whose two
// sides are the same row, identical to the byte.  A reader who cannot see the
// disagreement resolves it by picking a side at random, so name the two positions
// above it.
void acr_dm::PrintMoveConflict(acr_dm::FTuple &row, cstring &out) {
    if (row.moveconflict) {
        out << "# acr_dm.moveconflict"
            << Keyval("row",row.key)
            << Keyval("follows",row.p_anchor->key)
            << Keyval("wanted",row.p_wanted ? strptr(row.p_wanted->key) : strptr())
            << eol;
    }
}

//------------------------------------------------------------------------------

// Say in the file why ROW conflicts, when it lacks a column another file added to its
// table (MissingColumn): the file that adds the row leaves the column out, and the one
// that adds the column never sees the row, so neither side of the markers holds the value.
// The note names the remedy: keep the row, and once the tree's schema holds the field, acr
// rewrites the table, which gives the row the field's default.  The remedy reads the file
// at -path, git's %P, and the table under data/ when the driver passes none; command::acr
// quotes each argument.
void acr_dm::PrintColumnConflict(acr_dm::FTuple &row, cstring &out) {
    FColumn *column = RemovedQ(row.source) ? NULL : MissingColumn(row,CarriedFrom(row));
    if (column) {
        Tuple tuple;
        (void)Tuple_ReadStrptrMaybe(tuple,row.key);
        command::acr acr;
        acr.query = tempstr() << tuple.head.value << ":%";
        if (ch_N(_db.cmdline.path)) {
            acr.in = _db.cmdline.path;
        }
        acr.write = true;
        out << "# acr_dm.missingcolumn"
            << Keyval("row",row.key)
            << Keyval("attr",column->attr)
            << Keyval("remedy",command::acr_ToCmdline(acr))
            << Keyval("comment","keep the row, then run the remedy once data/dmmeta/field.ssim holds the field")
            << eol;
    }
}

//------------------------------------------------------------------------------

// Print ROW, the POS-th row of the result, into OUT: its merged line, or its sides between
// markers under the notes that say why they disagree.
void acr_dm::PrintTuple(acr_dm::FTuple &row, int pos, cstring &out) {
    cstring merged;
    if (MergeTuple(row,pos,merged)) {
        // No conflict: print the tuple, which may be empty when deleted.
        out << merged;
    } else {
        PrintMoveConflict(row,out);
        PrintColumnConflict(row,out);
        PrintConflictMarker('<',*arg_Find(_db.cmdline,1),out);
        PrintSourceTuple(row,1,pos,out);
        PrintConflictMarker('=',"",out);
        for (int i=2; i<arg_N(_db.cmdline); ++i) {
            PrintSourceTuple(row,i,pos,out);
            PrintConflictMarker('>',*arg_Find(_db.cmdline,i),out);
        }
        algo_lib::_db.exit_code = 1;
    }
}

//------------------------------------------------------------------------------

// Push the rows that hang off TUPLE onto the walk stack c_walk, whose first TOP slots are in
// use, so that the first of them in heap order is on top.
void acr_dm::PushChildren(acr_dm::FTuple &tuple, i64 &top) {
    i64 first = top;
    ind_beg(tuple_bh_child_curs,child,tuple) {
        if (top < c_walk_N()) {
            c_walk_Getary()[top] = &child;
        } else {
            c_walk_Insert(child);
        }
        top++;
    }ind_end;
    for (i64 i=first, j=top-1; i<j; i++, j--) {
        FTuple *swap = c_walk_Getary()[i];
        c_walk_Getary()[i] = c_walk_Getary()[j];
        c_walk_Getary()[j] = swap;
    }
}

//------------------------------------------------------------------------------

// Print every row that came after TUPLE, each followed by the rows that came after it,
// into OUT; POS counts the rows printed.  The bheap orders the rows that share an anchor:
// rows a branch added come before the base file's row there; two runs of different
// branches order by the key of each run's first row; a run keeps the order its file wrote.
// So a run prints whole, and the result is the same whichever slot holds a branch.  The
// walk keeps its own stack (c_walk), since rows that conflict as moves can hang off one
// another to any depth.
void acr_dm::PrintSubtree(acr_dm::FTuple &tuple, int &pos, cstring &out) {
    i64 top = 0;
    PushChildren(tuple,top);
    while (top > 0) {
        top--;
        FTuple &row = *c_walk_Getary()[top];
        PrintTuple(row,pos,out);
        pos++;
        PushChildren(row,top);
    }
}

//------------------------------------------------------------------------------

// Write OUT where the caller asked for the result: over the ours file when git drives
// the merge, to stdout otherwise.
void acr_dm::PrintResult(algo::strptr out) {
    if (arg_N(_db.cmdline)>=3 && _db.cmdline.write_ours && FileQ(*arg_Find(_db.cmdline,1))) {
        StringToFile(out,*arg_Find(_db.cmdline,1));
    } else {
        prlog_(out);
    }
}

//------------------------------------------------------------------------------

// Print the value of the root attribute ATTR that file I gives it, with its end of line,
// and nothing when file I lacks it.
static void PrintSourceTail(acr_dm::FAttr &attr, int i, cstring &out) {
    acr_dm::FValue *state = acr_dm::AttrState(attr,i);
    if (state) {
        out << state->value << eol;
    }
}

// Print the sides of ATTR, a root attribute (a file's tail) that the files disagree on,
// between markers into OUT, as PrintTuple prints a row's (rule acr_dm.visible).
static void PrintTailConflict(acr_dm::FAttr &attr, cstring &out) {
    acr_dm::PrintConflictMarker('<',*command::arg_Find(acr_dm::_db.cmdline,1),out);
    PrintSourceTail(attr,1,out);
    acr_dm::PrintConflictMarker('=',"",out);
    for (int i=2; i<command::arg_N(acr_dm::_db.cmdline); ++i) {
        PrintSourceTail(attr,i,out);
        acr_dm::PrintConflictMarker('>',*command::arg_Find(acr_dm::_db.cmdline,i),out);
    }
}

// Merge
void acr_dm::Main_Merge() {
    cstring out;
    int pos=0;
    PrintSubtree(*_db.p_root,pos,out);
    // The tail of a file is text the root carries, and it comes after every row.
    FTuple *root = _db.p_root;
    ind_beg(tuple_zs_attr_curs,attr,*root) {
        bool print = false;
        strptr value;
        bool merged = MergeAttr(attr,print,value);
        if (print) {
            out << value << eol;
        }
        if (!merged) {
            PrintTailConflict(attr,out);
            algo_lib::_db.exit_code = 1;
        }
    }ind_end;
    PrintResult(out);
}

//------------------------------------------------------------------------------

// Print the contents of FNAME, and nothing at all when there is no such file.
void acr_dm::PrintFileMaybe(algo::strptr fname, cstring &out) {
    if (FileQ(fname)) {
        out << FileToString(fname);
    }
}

//------------------------------------------------------------------------------

// Leave a file that says the merge failed, and say why on stderr.  A driver that exits
// without writing leaves git holding the ours file as handed over, which during a
// rebase is upstream's content: well-formed, without markers, and missing the branch's
// rows.  Staging it loses the branch's work, and a resolver that reads "no markers" as
// "already merged" loses it unseen.  So write both sides whole between markers, which
// no one mistakes for a merged result, and exit 2, which a caller tells from a conflict's 1.
void acr_dm::Main_MergeFail(algo::strptr message) {
    cstring out;
    prerr("acr_dm.mergefail"<<Keyval("comment",message));
    if (arg_N(_db.cmdline)>=3) {
        PrintConflictMarker('<',*arg_Find(_db.cmdline,1),out);
        PrintFileMaybe(*arg_Find(_db.cmdline,1),out);
        PrintConflictMarker('=',"",out);
        for (int i=2; i<arg_N(_db.cmdline); ++i) {
            PrintFileMaybe(*arg_Find(_db.cmdline,i),out);
            PrintConflictMarker('>',*arg_Find(_db.cmdline,i),out);
        }
        PrintResult(out);
    }
    algo_lib::_db.exit_code = 2;
}

//------------------------------------------------------------------------------
//------------------------------------------------------------------------------

// Main routine
void acr_dm::Main() {
    // Every file's first line comes after this row, the root.  With a root, no row is a
    // special case: each has an anchor, and the result is the rows that came after the
    // root.  It is never printed.
    _db.p_root = &tuple_Alloc();
    try {
        Main_LoadFiles();
        Main_FindColumn();
        Main_ShareRun();
        Main_InsertConflict();
        Main_OrderAttr();
        Main_RenameMatch();
        Main_LinkTuple();
        Main_Dump();
        Main_Merge();
    } catch (algo_lib::ErrorX &x) {
        Main_MergeFail(x.str);
    }
}
