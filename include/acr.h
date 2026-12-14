// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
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
// Header: include/acr.h -- Header file
//
// ACR: Algo Cross-Reference
// ACR Interface

#include "include/algo.h"
#include "include/gen/acr_gen.h"
#include "include/gen/acr_gen.inl.h"

namespace acr { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/acr/check.cpp -- Check constraints & referential integrity
    //

    // Fill replscope R from tuple TUPLE using the schema of record REC, and return the
    // child record pkey from SSIMREQ.
    tempstr GetChildKey(acr::FRec &rec, acr::FSsimreq &ssimreq, algo::Tuple &tuple, algo_lib::Replscope &R);

    // Fill R with wildcards for every variable that might be required by GetChildKey
    void FillWildcardKey(acr::FSsimreq &ssimreq, algo_lib::Regx &regx_child);

    // Check the ssimreq table: scan the parent records of each row and check that the child
    // records it names are found.  Then, for each bidirectional row, require each child record
    // whose primary key matches the row's pattern (variables replaced by %) to be one that some
    // row found: two rows' patterns may match one record, and a record any rule asks for has
    // its reason to exist.
    void CheckSsimreq();
    void Main_Check();

    // -------------------------------------------------------------------
    // cpp/acr/createrec.cpp -- Create record
    //

    // Insert a record in ACR's database.  The first access of an ssimfile loads it from
    // disk.  With -trunc, mark all records for deletion.
    acr::FRec* ReadTuple(Tuple &tuple, acr::FFile &file, acr::ReadMode read_mode);

    // Calculate the SORTKEY of record REC from the value of its SSIMSORT attribute and
    // the new ROWID.  A file orders by four parts compared in turn: the ctype, a number, a
    // string and an arrival counter.  The string is the record's dmmeta.ssimsort sort field,
    // empty without an ssimsort row, so such a table sorts by arrival and a new row lands at
    // the end.  A sort field of a builtin type reads into the number and clears the string,
    // so 10 follows 9.  The arrival counter is per distinct key, so equal sort fields keep
    // read order.
    void UpdateSortkey(acr::FRec &rec, float rowid);

    // Create a record from TUPLE with PKEY_ATTR and CTYPE; INSERT inserts, else deletes.
    // CMDLINE.REPLACE allows replacing a record; CMDLINE.MERGE merges attributes.
    acr::FRec *CreateRec(acr::FFile &file, acr::FCtype *ctype, algo::Tuple &tuple, algo::Attr *pkey_attr, acr::ReadMode read_mode);

    // -------------------------------------------------------------------
    // cpp/acr/err.cpp -- Show errors / suggestions
    //
    void NoteErr(acr::FCtype* ctype, acr::FRec* rec, acr::FField *fld, strptr text);

    // -------------------------------------------------------------------
    // cpp/acr/eval.cpp -- Evaluate attributes
    //
    void Evalattr_Step(acr::FEvalattr &evalattr, algo::Tuple &tuple);

    // Retrieve the attribute of TUPLE for FIELD into RET, supporting SUBSTR expressions.
    void EvalAttrDflt(Tuple &tuple, acr::FField &field, cstring &ret);

    // Locate the attribute in TUPLE whose name is FIELD.NAME.  If FIELD is a fldfunc,
    // locate the source attribute and apply the substring expression.  Return a tempstr.
    // TODO: three places implement this; share one function.
    tempstr EvalAttr(Tuple &tuple, acr::FField &field);

    // -------------------------------------------------------------------
    // cpp/acr/git.cpp -- Git triggers
    //

    // Emit the git commands that make the worktree match the selected dev.gitfile rows:
    // remove a deleted row's file, move a renamed row's file, and create and stage a new
    // row's file.  A moved or created file gets its directory first, because an ssimfile
    // renamed into a new namespace lands under a data directory that does not exist yet.
    // WRITE_OK says the ssimfile write-back went through, and then the script runs;
    // otherwise the script is printed.
    // A nonzero script status fails the run.  acr_ed's rename arrives as an acr run that
    // renames the dev.gitfile row under -write and -g, and the ssimfiles already name the
    // destination when the script runs.  A git mv refused because the source is untracked
    // leaves the old path in the worktree while the database names the new one, and the
    // next amc or abt compiles against a missing file.  So the script's status travels in
    // the exit code, and the diagnostic names the failed script.
    void Main_GitTriggers(bool write_ok);

    // -------------------------------------------------------------------
    // cpp/acr/load.cpp -- Load files
    //

    // Report input line TEXT (at FILE's current lineno) that cannot be loaded, for REASON:
    // a parse failure or a ctype acr does not know.  A dropped line would vanish on a
    // -write, since the file is rewritten from the loaded rows, possibly weeks later via an
    // -insert into an unrelated row of the same file.  Recording the load failure and a
    // nonzero exit blocks the rewrite (main.cpp gates -write on exit_code==0, and editor
    // mode on !load_failed), so the file keeps every line.  Blank and comment-only lines
    // parse into an empty tuple and never reach this path.
    void ReportBadLine(acr::FFile &file, algo::strptr text, algo::strptr reason);

    // Load the records of CTYPE from its ssimfile under -in; in file mode do nothing.
    // While -meta is selecting, a table that -in left empty is also read from -schema, the
    // directory that the schema came from, because the ctype and field rows that -meta
    // answers with are schema, and a dataset carries none.  A table that -in does hold is
    // taken as read, so nothing is inserted twice.  The schema file is read once, for
    // answering only: it carries no filename, so a -write never rewrites it, and it is
    // sticky, so a -write never copies its rows into the -in file.  An edit that lands on
    // one of its rows is refused at write time (WriteFiles), since the row has no file to
    // go to.
    void LoadRecords(acr::FCtype &ctype);

    // Return default read mode as specified on the command line
    acr::ReadMode DefaultReadMode();

    // Read lines from fd IN, associating them with file FILE, in read mode READ_MODE.
    void ReadLines(acr::FFile &file, algo::Fildes in, acr::ReadMode read_mode);
    void Main_ReadIn();

    // True if acr input comes from a named file
    bool FileInputQ();

    // -------------------------------------------------------------------
    // cpp/acr/main.cpp -- Main file
    //
    algo::UnTime FdModTime(algo::Fildes fd);
    strptr Typetag(acr::FCtype &ctype);

    // Cached lookup.
    // ignore:ptr_byref
    void LookupField(acr::FRec &rec, strptr fieldname, acr::FCtype *&prev_ctype, acr::FField *&prev_field);

    // Run the command-line query <ns>.<ssimfile>.<field>:<value> and select the records it matches.
    // The key is split at its dots before any part is read as a pattern, so an alternation
    // spans no dot.  A % in a part spans separators: ns:acr% also matches acr_ed.
    void Main_CmdQuery();
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:acr

    // -------------------------------------------------------------------
    // cpp/acr/print.cpp -- Code for output
    //

    // Print the selected records using the formatting options of the command line.
    void Print(acr::FPrint &print);
    void FlushStdout(acr::FPrint &print);

    // Print selected records to fd
    void PrintToFd(acr::FPrint &print, algo::Fildes fd);

    // -------------------------------------------------------------------
    // cpp/acr/query.cpp -- Run query
    //

    // Visit all records matching QUERY and perform its actions: rename, delete, select,
    // and so on.  Selection follows cross-reference links up and down across all ssimfile
    // types, adds matching records to the zd_all_selrec index, and adds matching ssimfiles
    // to the db.c_sel_ctype index.
    void RunQuery(acr::FQuery &query);
    void RunAllQueries();

    // -------------------------------------------------------------------
    // cpp/acr/select.cpp -- Selection of records
    //

    // Remove REC from the per-ctype selected set and the global selected set.  If it was
    // the last selected record of its ctype, remove the ctype from the selected list.
    void Rec_Deselect(acr::FRec& rec);

    // De-select all records: clear zd_all_selrec, zd_ctype_selrec of each ctype, and
    // zd_sel_ctype.
    void Rec_DeselectAll();

    // Select all records from all files
    void Rec_SelectAll();

    // Select all records that were modified or deleted, including those both inserted and
    // deleted during this run.
    void SelectModified();

    // Insert REC into the selection set if it is not in it: add it to zd_ctype_selrec of
    // its ctype and to the global zd_all_selrec, and add its ctype to zd_sel_ctype.
    bool Rec_Select(acr::FRec& rec);

    // -------------------------------------------------------------------
    // cpp/acr/verb.cpp -- Command-line verbs
    //
    void Main_Cmd();

    // Print fields in a column
    void Main_Field();

    // Print fields in a column
    void Main_Regxof();
    void Main_Mysql();

    // Add CTYPE and its transitive closure to the selected records by scheduling a new
    // query, without running it.
    void ScheduleSelectCtype(acr::FCtype &ctype_ctype, acr::FCtype &ctype);

    // Select the ctypes of selected records and deselect the records themselves.  The
    // ctype and field rows come from -schema, the directory that the schema was read from,
    // so a dataset queried through -in answers -meta from the schema it was checked
    // against.
    void Main_SelectMeta();
    void Main_SelectUp();

    // Check whether FIELD of type CHILD is the pkey of CHILD or its leftmost prefix.
    bool LeftCheck(acr::FCtype &child, acr::FField &field);

    // Extend the selected front down by one iteration of the downward transitive closure,
    // and return the number of records added.  Loop until it returns 0 to find all downward
    // references.  Start with all selected records, clearing their visit flag, create a list
    // C_CTYPE_FRONT of the ctypes that might reference them, scan those ctypes' records,
    // and add the new ones to the selected list.
    int Main_SelectDown(bool unused);
    void Main_AcrEdit();

    // Mark SSIMREQ child records for deletion
    void DelChildRecords(acr::FRec &rec);

    // Mark deleted, and select, every record that refers to a selected deleted record,
    // recursively.  A record inserted earlier in the same run takes its children with it as
    // a record read from the dataset does, so inserting a namespace with its ctypes and
    // then deleting the namespace leaves no ctype behind.  With -x the cascade also reaches
    // records that ssimreq rules tie to a deleted record.  At the end, de-select records
    // that were both inserted and deleted.
    void CascadeDelete();

    // -------------------------------------------------------------------
    // cpp/acr/write.cpp -- Write files
    //

    // Write all modified files back to disk, in single-file and dataset modes.
    void WriteFiles();
}
